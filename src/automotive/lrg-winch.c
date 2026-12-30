/* lrg-winch.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A winch.
 *
 * Its motor is wound in series: the more current, the more its field, so it turns slowly
 * under a load and fast without one.  What it takes grows with its load alone; what is left
 * of the voltage behind its resistance is what it turns against, and how fast that makes it
 * turn is its field.  Both come from the table that Warn gives out for its M8000 with 12 V
 * (winchfinder.com, read 2026-12-29):
 *
 *   pull    0     2000   4000   6000   8000 lb
 *   speed   30.2  14.2   9.9    7.3    4.8  ft/min
 *   amps    80    200    285    350    435
 *
 * Beyond that the current goes on as it did in the last part.  With 0.020 ohm it stalls at
 * 1.48 times its pull; that is worked out, not measured.
 *
 * A drum has little to turn beside a car, so it has no speed of its own: it turns as its
 * motor does under the load of now.  The rope asks for that speed with a slope beside it, in
 * the same solution as its pull (lrg-tow-line.c), so nothing swings between the two.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../replay/lrg-sim-stateful.h"
#include "lrg-tow-line-private.h"
#include "lrg-winch.h"
#include "lrg-tow-gear-private.h"

#define STATE_VERSION 1u
#define POUND 4.4482216
#define INCH 0.0254
#define LAYERS 40u
/* N that draw rope off a drum that is let off its gears: a guess */
#define FREE_DRAG 60.0
/* K above the air at which a motor cuts out, and at which it runs again: guesses, below what
 * insulation of class H bears */
#define HOTTEST 130.0
#define COOL_AGAIN 80.0
/* a winch by oil: the share of its pull at which its valve lets all oil by.  A guess */
#define VALVE 1.1

struct _LrgWinch
{
	GObject           parent_instance;
	LrgWinchSpec      spec;
	LrgTowLine       *line;
	LrgDynamicsWorld *world;         /* while hooked on */
	gdouble           drive;
	gboolean          free;
	gboolean          cut_out;
	gboolean          stalled;
	gdouble           warm;          /* K above the air */
	gdouble           amps;
	gdouble           back;
};

static void lrg_winch_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgWinch, lrg_winch, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_winch_stateful_init))

/* ==== what it is ==== */

void
lrg_winch_spec_init (LrgWinchSpec *spec)
{
	g_return_if_fail (spec != NULL);

	memset (spec, 0, sizeof *spec);
	lrg_tow_line_spec_init (&spec->rope, LRG_TOW_LINE_KIND_STEEL, 30.48);
	spec->thickness = 5.0 / 16.0 * INCH;
	spec->pull = 8000.0 * POUND;
	spec->speed = 30.2 * 0.3048 / 60.0;
	spec->volts = 12.0;
	spec->amps_idle = 80.0;
	spec->amps = 435.0;
	spec->ohms = 0.020;
	spec->drum_radius = 1.25 * INCH + 0.5 * spec->thickness;
	spec->drum_width = 9.0 * INCH;
	/* what it pulls by the layer is given out as 8000, 7280, 6670 and 6230 lb: a tenth of the
	 * radius for each, nearly, less than half of a rope that lies in the grooves of another */
	spec->rise = 0.0965 * spec->drum_radius;
	/* above its stall, so that it is the motor that gives up first: a guess */
	spec->holds = 1.6 * spec->pull;
	spec->wraps = 5.0;
	/* 7 kg of steel and copper would be 3000 J/K; the windings get hot first.  A guess */
	spec->heat = 0.0;
	spec->cooling = 600.0;
}

void
lrg_winch_spec_scale (LrgWinchSpec *spec,
                      gdouble       pull)
{
	gdouble by, size;

	g_return_if_fail (spec != NULL);
	g_return_if_fail (pull > 0.0 && isfinite (pull));

	by = pull / spec->pull;
	size = sqrt (by);
	spec->pull = pull;
	spec->holds *= by;
	/* a rope bears by the square of its thickness; all of it still fits */
	spec->rope.strength *= by;
	spec->rope.mass *= by;
	spec->thickness *= size;
	spec->rise *= size;
	spec->drum_radius *= size;
	spec->drum_width *= size;
	spec->amps_idle *= by;
	spec->amps *= by;
	spec->ohms /= by;
	spec->heat *= by;
}

static gdouble
get_radius (const LrgWinchSpec *spec,
            guint               layer)
{
	return spec->drum_radius + (MAX (layer, 1u) - 1) * spec->rise;
}

/* m of rope in a layer */
static gdouble
get_capacity (const LrgWinchSpec *spec,
              guint               layer)
{
	return 2.0 * G_PI * get_radius (spec, layer) * floor (spec->drum_width / spec->thickness);
}

/* m of it that can be off the drum */
static gdouble
get_most_out (const LrgWinchSpec *spec)
{
	return spec->rope.length - 2.0 * G_PI * spec->drum_radius * spec->wraps;
}

gboolean
lrg_winch_spec_check (const LrgWinchSpec  *spec,
                      GError             **error)
{
	const struct { const gchar *name; gdouble value, least, most; } bounds[] = {
		{ "thickness", spec != NULL ? spec->thickness : -1.0, 0.001, 0.2 },
		{ "pull", spec != NULL ? spec->pull : -1.0, 10.0, 1e8 },
		{ "speed", spec != NULL ? spec->speed : -1.0, 0.001, 20.0 },
		{ "volts", spec != NULL ? spec->volts : -1.0, 0.0, 1000.0 },
		{ "idle amps", spec != NULL ? spec->amps_idle : -1.0, 0.0, 1e5 },
		{ "amps", spec != NULL ? spec->amps : -1.0, 0.0, 1e5 },
		{ "ohms", spec != NULL ? spec->ohms : -1.0, 0.0, 1e3 },
		{ "drum radius", spec != NULL ? spec->drum_radius : -1.0, 0.005, 5.0 },
		{ "drum width", spec != NULL ? spec->drum_width : -1.0, 0.01, 10.0 },
		{ "rise", spec != NULL ? spec->rise : -1.0, 0.0, 0.2 },
		{ "hold", spec != NULL ? spec->holds : -1.0, 1.0, 1e9 },
		{ "wraps", spec != NULL ? spec->wraps : -1.0, 0.0, 50.0 },
		{ "heat", spec != NULL ? spec->heat : -1.0, 0.0, 1e9 },
		{ "cooling", spec != NULL ? spec->cooling : -1.0, 1.0, 1e6 },
	};
	guint i;

	g_return_val_if_fail (spec != NULL, FALSE);

	if (!lrg_tow_line_spec_check (&spec->rope, error))
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS (bounds); i++)
		if (!(bounds[i].value >= bounds[i].least && bounds[i].value <= bounds[i].most))
		{
			g_set_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_VALUE, "%s of a winch is %g, not within %g and %g",
			             bounds[i].name, bounds[i].value, bounds[i].least, bounds[i].most);
			return FALSE;
		}
	if (spec->rope.kind == LRG_TOW_LINE_KIND_BAR || spec->rope.kind == LRG_TOW_LINE_KIND_CHAIN)
	{
		g_set_error_literal (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_VALUE, "A bar or a chain does not go on a drum");
		return FALSE;
	}
	if (spec->volts > 0.0 && (!(spec->ohms > 0.0) || !(spec->amps > spec->amps_idle) || !(spec->volts > spec->ohms * spec->amps)))
	{
		g_set_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_VALUE,
		             "A winch with %g V and %g ohm cannot take %g A idle and %g A under its load", spec->volts, spec->ohms, spec->amps_idle, spec->amps);
		return FALSE;
	}
	if (get_most_out (spec) < 1.0)
	{
		g_set_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_VALUE, "%g m of rope are too few for a winch on whose drum %g turns stay", spec->rope.length, spec->wraps);
		return FALSE;
	}
	if (spec->drum_width < spec->thickness)
	{
		g_set_error_literal (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_VALUE, "The rope is thicker than the drum is wide");
		return FALSE;
	}
	return TRUE;
}

guint
lrg_winch_spec_get_layer (const LrgWinchSpec *spec,
                          gdouble             out)
{
	gdouble on;
	guint   layer = 1;

	g_return_val_if_fail (spec != NULL, 1);

	on = MAX (spec->rope.length - out, 0.0);
	while (layer < LAYERS && on > get_capacity (spec, layer))
		on -= get_capacity (spec, layer++);
	return layer;
}

gdouble
lrg_winch_spec_get_pull (const LrgWinchSpec *spec,
                         guint               layer)
{
	g_return_val_if_fail (spec != NULL, 0.0);

	return spec->pull * spec->drum_radius / get_radius (spec, layer);
}

/* by the share of its pull: current between idle and full, and how fast each volt turns it */
static void
look_up (gdouble  share,
         gdouble *current,
         gdouble *turns)
{
	static const gdouble table[5][2] = {
		{ 0.0, 1.0 }, { 0.3380, 0.6112 }, { 0.5775, 0.5411 }, { 0.7606, 0.5028 }, { 1.0, 0.5009 },
	};
	const gdouble at = MAX (share, 0.0) * 4.0;
	const guint   i = MIN ((guint) MIN (at, 3.0), 3u);

	*current = table[i][0] + (at - i) * (table[i + 1][0] - table[i][0]);
	*turns = at >= 4.0 ? table[4][1] : table[i][1] + (at - i) * (table[i + 1][1] - table[i][1]);
}

gdouble
lrg_winch_spec_get_speed (const LrgWinchSpec *spec,
                          guint               layer,
                          gdouble             tension,
                          gdouble             volts,
                          gdouble            *amps)
{
	gdouble bigger, share, current, turns, takes;

	if (amps != NULL)
		*amps = 0.0;
	g_return_val_if_fail (spec != NULL, 0.0);

	if (!(volts > 0.0) || !isfinite (volts))
		return 0.0;
	bigger = get_radius (spec, layer) / spec->drum_radius;
	share = MAX (tension, 0.0) * bigger / spec->pull;
	if (!(spec->volts > 0.0))
		return spec->speed * bigger * CLAMP ((VALVE - share) / (VALVE - 1.0), 0.0, 1.0);
	look_up (share, &current, &turns);
	takes = spec->amps_idle + current * (spec->amps - spec->amps_idle);
	if (takes * spec->ohms >= volts)
	{
		if (amps != NULL)
			*amps = volts / spec->ohms;
		return 0.0;
	}
	if (amps != NULL)
		*amps = takes;
	return spec->speed * bigger * turns * (volts - takes * spec->ohms) / (spec->volts - spec->amps_idle * spec->ohms);
}

/* ==== the object ==== */

static void
lrg_winch_dispose (GObject *object)
{
	lrg_winch_unhook (LRG_WINCH (object));
	G_OBJECT_CLASS (lrg_winch_parent_class)->dispose (object);
}

static void
lrg_winch_class_init (LrgWinchClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_winch_dispose;
}

static void
lrg_winch_init (LrgWinch *self)
{
	lrg_winch_spec_init (&self->spec);
}

LrgWinch *
lrg_winch_new (const LrgWinchSpec  *spec,
               GError             **error)
{
	LrgWinch *self;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_winch_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_WINCH, NULL);
	self->spec = *spec;
	return self;
}

void
lrg_winch_get_spec (LrgWinch     *self,
                    LrgWinchSpec *out)
{
	g_return_if_fail (LRG_IS_WINCH (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

/* @anyhow: also over more than it has of rope; the state that is loaded next says how much
 * is out */
static gboolean
hook (LrgWinch          *self,
      LrgDynamicsWorld  *world,
      guint              body,
      const gfloat      *place,
      guint              other,
      const gfloat      *other_place,
      gboolean           anyhow,
      GError           **error)
{
	g_autoptr(LrgTowLine) line = NULL;

	line = lrg_tow_line_new (&self->spec.rope, body, place, other, other_place, error);
	if (line == NULL || !lrg_tow_line_tighten (line, world, 0.0, error))
		return FALSE;
	if (!anyhow && lrg_tow_line_get_length (line) > get_most_out (&self->spec))
	{
		g_set_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_REACH, "It is %.1f m to there, and the winch has %.1f m of rope to give",
		             lrg_tow_line_get_length (line) / self->spec.rope.falls, get_most_out (&self->spec) / self->spec.rope.falls);
		return FALSE;
	}
	if (!lrg_dynamics_world_add_constraint (world, LRG_PHYSICS_CONSTRAINT (line), NULL, error))
		return FALSE;
	lrg_winch_unhook (self);
	self->line = g_steal_pointer (&line);
	self->world = g_object_ref (world);
	return TRUE;
}

gboolean
lrg_winch_hook (LrgWinch          *self,
                LrgDynamicsWorld  *world,
                guint              body,
                const gfloat      *place,
                guint              other,
                const gfloat      *other_place,
                GError           **error)
{
	g_return_val_if_fail (LRG_IS_WINCH (self), FALSE);
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (world), FALSE);
	g_return_val_if_fail (place != NULL && other_place != NULL, FALSE);

	return hook (self, world, body, place, other, other_place, FALSE, error);
}

gboolean
_lrg_winch_hook_anyhow (LrgWinch          *self,
                        LrgDynamicsWorld  *world,
                        guint              body,
                        const gfloat      *place,
                        guint              other,
                        const gfloat      *other_place,
                        GError           **error)
{
	return hook (self, world, body, place, other, other_place, TRUE, error);
}

void
lrg_winch_unhook (LrgWinch *self)
{
	g_return_if_fail (LRG_IS_WINCH (self));

	if (self->line != NULL && self->world != NULL)
		(void) lrg_dynamics_world_remove_constraint (self->world, LRG_PHYSICS_CONSTRAINT (self->line));
	g_clear_object (&self->line);
	g_clear_object (&self->world);
	self->stalled = FALSE;
}

LrgTowLine *
lrg_winch_get_line (LrgWinch *self)
{
	g_return_val_if_fail (LRG_IS_WINCH (self), NULL);

	return self->line;
}

void
lrg_winch_set_drive (LrgWinch *self,
                     gdouble   drive)
{
	g_return_if_fail (LRG_IS_WINCH (self));
	g_return_if_fail (isfinite (drive));

	self->drive = CLAMP (drive, -1.0, 1.0);
}

gdouble
lrg_winch_get_drive (LrgWinch *self)
{
	g_return_val_if_fail (LRG_IS_WINCH (self), 0.0);

	return self->drive;
}

void
lrg_winch_set_free (LrgWinch *self,
                    gboolean  free)
{
	g_return_if_fail (LRG_IS_WINCH (self));

	self->free = free != FALSE;
}

gboolean
lrg_winch_get_free (LrgWinch *self)
{
	g_return_val_if_fail (LRG_IS_WINCH (self), FALSE);

	return self->free;
}

void
lrg_winch_step (LrgWinch *self,
                gdouble   volts,
                gdouble   seconds)
{
	const LrgWinchSpec *is;
	gdouble             tension, by, speed = 0.0, slope = 0.0, holds;
	guint               layer;

	g_return_if_fail (LRG_IS_WINCH (self));
	g_return_if_fail (seconds > 0.0 && isfinite (seconds) && isfinite (volts));

	is = &self->spec;
	volts = MAX (volts, 0.0);
	self->amps = self->back = 0.0;
	self->stalled = FALSE;
	layer = lrg_winch_spec_get_layer (is, lrg_winch_get_out (self));
	by = is->drum_radius / get_radius (is, layer);
	tension = self->line != NULL ? MAX (lrg_tow_line_get_tension (self->line), 0.0) : 0.0;

	/* a motor is on or off; a valve for oil opens as far as one likes */
	if (self->drive != 0.0 && volts > 0.0 && !self->cut_out)
	{
		const gdouble open = is->volts > 0.0 ? 1.0 : fabs (self->drive);

		if (self->drive > 0.0)
		{
			const gdouble more = 0.02 * is->pull * by;
			gdouble       next;

			speed = open * lrg_winch_spec_get_speed (is, layer, tension, volts, &self->amps);
			next = open * lrg_winch_spec_get_speed (is, layer, tension + more, volts, NULL);
			self->stalled = !(speed > 0.0) && !self->free;
			/* as a line beside the load of now */
			slope = (speed - next) / more;
			speed += slope * tension;
		}
		else
			/* the load helps, and the brake drags so that it does not run away */
			speed = -open * lrg_winch_spec_get_speed (is, layer, 0.0, volts, &self->amps);
		self->back = MAX (volts - self->amps * is->ohms, 0.0);
		if (is->volts <= 0.0)
			self->back = 0.0;
	}
	holds = self->free ? FREE_DRAG : is->holds * by;
	if (self->free)
		speed = slope = 0.0;
	if (self->line != NULL && (speed != 0.0 || self->free))
	{
		/* a rope that lies there slack would let the two sleep on */
		(void) lrg_dynamics_world_wake_body (self->world, lrg_physics_constraint_get_body_a (LRG_PHYSICS_CONSTRAINT (self->line)), NULL);
		if (lrg_physics_constraint_get_body_b (LRG_PHYSICS_CONSTRAINT (self->line)) != LRG_DYNAMICS_WORLD_BODY)
			(void) lrg_dynamics_world_wake_body (self->world, lrg_physics_constraint_get_body_b (LRG_PHYSICS_CONSTRAINT (self->line)), NULL);
	}
	if (self->line != NULL)
		_lrg_tow_line_reel (self->line, speed, slope, 0.5 * is->rope.falls, get_most_out (is), holds);

	if (is->heat > 0.0)
	{
		self->warm += seconds * (self->amps * self->amps * is->ohms / is->heat - self->warm / is->cooling);
		self->warm = CLAMP (self->warm, 0.0, 1000.0);
		if (self->warm >= HOTTEST)
			self->cut_out = TRUE;
		else if (self->warm <= COOL_AGAIN)
			self->cut_out = FALSE;
	}
}

gdouble
lrg_winch_get_amps (LrgWinch *self,
                    gdouble  *back_volts)
{
	if (back_volts != NULL)
		*back_volts = 0.0;
	g_return_val_if_fail (LRG_IS_WINCH (self), 0.0);

	if (back_volts != NULL)
		*back_volts = self->back;
	return self->amps;
}

gdouble
lrg_winch_get_out (LrgWinch *self)
{
	g_return_val_if_fail (LRG_IS_WINCH (self), 0.0);

	return self->line != NULL ? lrg_tow_line_get_length (self->line) : 0.0;
}

gdouble
lrg_winch_get_speed (LrgWinch *self)
{
	g_return_val_if_fail (LRG_IS_WINCH (self), 0.0);

	return self->line != NULL ? _lrg_tow_line_get_reeled (self->line) : 0.0;
}

gdouble
lrg_winch_get_temperature (LrgWinch *self)
{
	g_return_val_if_fail (LRG_IS_WINCH (self), 0.0);

	return self->warm;
}

gboolean
lrg_winch_is_stalled (LrgWinch *self)
{
	g_return_val_if_fail (LRG_IS_WINCH (self), FALSE);

	return self->stalled;
}

gboolean
lrg_winch_is_cut_out (LrgWinch *self)
{
	g_return_val_if_fail (LRG_IS_WINCH (self), FALSE);

	return self->cut_out;
}

/* ==== state ==== */

static const gchar *
lrg_winch_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "winch";
}

static void
lrg_winch_save_state (LrgSimStateful *stateful,
                      LrgStateBuffer *buffer)
{
	LrgWinch *self = LRG_WINCH (stateful);

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, (self->free ? 1u : 0u) | (self->cut_out ? 2u : 0u) | (self->stalled ? 4u : 0u) | (self->line != NULL ? 8u : 0u));
	lrg_state_buffer_write_double (buffer, self->drive);
	lrg_state_buffer_write_double (buffer, self->warm);
	lrg_state_buffer_write_double (buffer, self->amps);
	lrg_state_buffer_write_double (buffer, self->back);
	if (self->line != NULL)
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->line), buffer);
}

static gboolean
lrg_winch_load_state (LrgSimStateful  *stateful,
                      LrgStateBuffer  *buffer,
                      GError         **error)
{
	LrgWinch     *self = LRG_WINCH (stateful);
	const guint32 version = lrg_state_buffer_read_uint32 (buffer);
	const guint32 bits = lrg_state_buffer_read_uint32 (buffer);
	gdouble       is[4];
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (is); i++)
		is[i] = lrg_state_buffer_read_double (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || (bits & ~15u) != 0 || ((bits & 8u) != 0) != (self->line != NULL) || !(is[0] >= -1.0 && is[0] <= 1.0) ||
	    !(is[1] >= 0.0 && is[1] <= 1000.0) || !(is[2] >= 0.0 && is[2] <= 1e7) || !(is[3] >= 0.0 && is[3] <= 1e4))
	{
		g_set_error_literal (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_STATE, "This is not the state of this winch, or its rope is hooked on in one of the two only");
		return FALSE;
	}
	if (self->line != NULL && !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->line), buffer, error))
		return FALSE;
	self->free = (bits & 1u) != 0;
	self->cut_out = (bits & 2u) != 0;
	self->stalled = (bits & 4u) != 0;
	self->drive = is[0];
	self->warm = is[1];
	self->amps = is[2];
	self->back = is[3];
	return TRUE;
}

static void
lrg_winch_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_winch_get_state_id;
	iface->save_state = lrg_winch_save_state;
	iface->load_state = lrg_winch_load_state;
}
