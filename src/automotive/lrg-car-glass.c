/* lrg-car-glass.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCarGlass: up to four panes that share one cabin and one weather, each meeting the air
 * of driving in its own way.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-car-glass.h"
#include "lrg-glass-pane-private.h"

#define STATE_VERSION 1u
/* wipes after the washer */
#define AFTER         3u
/* where its jets hit: share of half of the width, and of the height; and m that they
 * spread to */
#define JETS          2u
#define JET_X         0.45
#define JET_Y         0.6
#define JET_SPREAD    0.12

struct _LrgCarGlass
{
	GObject         parent_instance;
	LrgCarGlassSpec spec;
	LrgGlassPane   *panes[LRG_CAR_PANE_LAST];
	LrgWiper       *wiper;
	gdouble         tank;        /* l in it */
	gdouble         spirit;      /* share */
	guint           until;       /* wipes: it goes on until there were so many */
};

static void lrg_car_glass_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCarGlass, lrg_car_glass, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_car_glass_stateful_init))

GType
lrg_car_pane_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_CAR_PANE_WINDSCREEN, "LRG_CAR_PANE_WINDSCREEN", "windscreen" },
			{ LRG_CAR_PANE_REAR, "LRG_CAR_PANE_REAR", "rear" },
			{ LRG_CAR_PANE_LEFT, "LRG_CAR_PANE_LEFT", "left" },
			{ LRG_CAR_PANE_RIGHT, "LRG_CAR_PANE_RIGHT", "right" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgCarPane", values));
	}
	return type;
}

gboolean
lrg_car_glass_spec_init (LrgCarGlassSpec *spec,
                         gdouble          width)
{
	LrgGlassSpec *pane;
	guint         i;

	g_return_val_if_fail (spec != NULL, FALSE);

	memset (spec, 0, sizeof *spec);
	if (!(width >= 0.4 && width <= 5.0))
		return FALSE;
	pane = &spec->panes[LRG_CAR_PANE_WINDSCREEN];
	(void) lrg_glass_spec_init (pane, width, 0.6 * width);
	pane->top = 0.8;
	pane->thickness = 0.005;
	pane->tilt = 32.0 * G_PI / 180.0;
	pane->columns = 48;
	pane->rows = 24;
	pane->vents = 2;
	/* a driver on the left */
	pane->view_x = -0.27 * width;
	pane->view_y = 0.5 * pane->height;
	pane->view_width = 0.35 * width;
	pane->view_height = 0.45 * pane->height;
	(void) lrg_wiper_spec_init (&spec->wipers, pane, FALSE);

	pane = &spec->panes[LRG_CAR_PANE_REAR];
	(void) lrg_glass_spec_init (pane, 0.8 * width, 0.36 * width);
	pane->top = 0.83;
	pane->tilt = 60.0 * G_PI / 180.0;
	pane->columns = 32;
	pane->rows = 24;
	pane->wires = 8;

	for (i = LRG_CAR_PANE_LEFT; i <= LRG_CAR_PANE_RIGHT; i++)
	{
		pane = &spec->panes[i];
		(void) lrg_glass_spec_init (pane, 1.1 * width, 0.29 * width);
		pane->top = 0.7;
		pane->tilt = 70.0 * G_PI / 180.0;
		pane->columns = 16;
		pane->rows = 12;
	}
	for (i = 0; i < LRG_CAR_PANE_LAST; i++)
		spec->has[i] = TRUE;
	spec->tank = 3.0;
	spec->washer = 0.03;
	spec->antifreeze = 0.2;
	/* 400 W for each m2 of it, as of common ones: 120 to 200 W */
	spec->wire_watts = 400.0 * 0.8 * 0.36 * 0.9 * width * width;
	return TRUE;
}

static gboolean
is_between (gdouble value,
            gdouble least,
            gdouble most)
{
	return value >= least && value <= most;
}

gboolean
lrg_car_glass_spec_check (const LrgCarGlassSpec  *spec,
                          GError                **error)
{
	const gchar *wrong = NULL;
	guint        i;

	g_return_val_if_fail (spec != NULL, FALSE);

	for (i = 0; i < LRG_CAR_PANE_LAST; i++)
		if (spec->has[i] && !lrg_glass_spec_check (&spec->panes[i], error))
			return FALSE;
	if (spec->wipers.n_arms > 0 && !lrg_wiper_spec_check (&spec->wipers, error))
		return FALSE;
	if (!is_between (spec->tank, 0.0, 1000.0))
		wrong = "tank";
	else if (!is_between (spec->washer, 0.0, 10.0))
		wrong = "washer";
	else if (!is_between (spec->antifreeze, 0.0, 1.0))
		wrong = "antifreeze";
	else if (!is_between (spec->wire_watts, 0.0, 1e5))
		wrong = "wire_watts";
	if (wrong == NULL)
		return TRUE;
	g_set_error (error, LRG_GLASS_ERROR, LRG_GLASS_ERROR_VALUE, "There is no glass of a car with such a \"%s\"", wrong);
	return FALSE;
}

void
lrg_car_glass_input_init (LrgCarGlassInput *input)
{
	g_return_if_fail (input != NULL);

	memset (input, 0, sizeof *input);
	lrg_glass_input_init (&input->air);
}

static void
lrg_car_glass_finalize (GObject *object)
{
	LrgCarGlass *self = LRG_CAR_GLASS (object);
	guint        i;

	for (i = 0; i < LRG_CAR_PANE_LAST; i++)
		g_clear_object (&self->panes[i]);
	g_clear_object (&self->wiper);
	G_OBJECT_CLASS (lrg_car_glass_parent_class)->finalize (object);
}

static void
lrg_car_glass_class_init (LrgCarGlassClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_car_glass_finalize;
}

static void
lrg_car_glass_init (LrgCarGlass *self)
{
}

LrgCarGlass *
lrg_car_glass_new (const LrgCarGlassSpec  *spec,
                   gdouble                 temperature,
                   GError                **error)
{
	LrgCarGlass *self;
	guint        i;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_car_glass_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_CAR_GLASS, NULL);
	self->spec = *spec;
	for (i = 0; i < LRG_CAR_PANE_LAST; i++)
		if (spec->has[i])
		{
			self->panes[i] = lrg_glass_pane_new (&spec->panes[i], temperature, NULL);
			/* not all in the same step */
			_lrg_glass_pane_set_phase (self->panes[i], i / (gdouble) LRG_CAR_PANE_LAST);
		}
	if (spec->wipers.n_arms > 0)
		self->wiper = lrg_wiper_new (&spec->wipers, NULL);
	self->tank = spec->tank;
	self->spirit = spec->antifreeze;
	return self;
}

static gdouble
sane (gdouble value,
      gdouble least,
      gdouble most)
{
	return isfinite (value) ? CLAMP (value, least, most) : least;
}

void
lrg_car_glass_step (LrgCarGlass            *self,
                    const LrgCarGlassInput *input,
                    gdouble                 seconds,
                    LrgCarGlassOutput      *out)
{
	LrgCarGlassOutput did;
	LrgGlassPane     *screen;
	gdouble           speed, washer;
	guint             i, level;

	g_return_if_fail (LRG_IS_CAR_GLASS (self));
	g_return_if_fail (input != NULL);

	memset (&did, 0, sizeof did);
	did.clearness = 1.0;
	seconds = sane (seconds, 0.0, 1.0);
	speed = isfinite (input->speed) ? CLAMP (input->speed, -150.0, 150.0) : 0.0;
	washer = sane (input->washer, 0.0, 2.0);
	screen = self->panes[LRG_CAR_PANE_WINDSCREEN];
	level = MIN (input->wipers, 3);

	if (washer > 0.0 && self->tank > 0.0 && screen != NULL)
	{
		const LrgGlassSpec *spec = &self->spec.panes[LRG_CAR_PANE_WINDSCREEN];
		const gdouble       litres = MIN (washer * self->spec.washer * seconds, self->tank);

		for (i = 0; i < JETS; i++)
			(void) lrg_glass_pane_spray (screen, litres / JETS, self->spirit, (i == 0 ? -JET_X : JET_X) * 0.5 * spec->width, JET_Y * spec->height, JET_SPREAD);
		self->tank -= litres;
		did.washed = litres;
		if (self->wiper != NULL)
		{
			LrgWiperOutput now;

			lrg_wiper_step (self->wiper, NULL, 0, 0.0, 0.0, &now);
			self->until = now.wipes + AFTER;
		}
	}
	if (self->wiper != NULL)
	{
		LrgWiperOutput now;

		lrg_wiper_step (self->wiper, NULL, 0, 0.0, 0.0, &now);
		if (now.wipes >= self->until || self->until - now.wipes > AFTER)
			self->until = 0;
		else
			level = MAX (level, 2);
		lrg_wiper_step (self->wiper, screen, level, input->wiper_power, seconds, &did.wiper);
	}
	for (i = 0; i < LRG_CAR_PANE_LAST; i++)
	{
		LrgGlassInput  in = input->air;
		LrgGlassOutput pane;

		if (self->panes[i] == NULL)
			continue;
		in.wind = fabs (speed) + 0.5 * sane (input->wind, 0.0, 150.0);
		in.drive = 0.0;
		in.vent_flow = in.wire_watts = 0.0;
		if (i == LRG_CAR_PANE_WINDSCREEN)
		{
			in.drive = speed * lrg_det_sin (self->spec.panes[i].tilt);
			in.vent_flow = input->screen_flow;
		}
		else if (i == LRG_CAR_PANE_REAR)
		{
			/* the air behind a car goes slowly round */
			in.wind = 0.3 * fabs (speed) + 0.5 * sane (input->wind, 0.0, 150.0);
			in.drive = -speed * lrg_det_sin (self->spec.panes[i].tilt);
			in.wire_watts = sane (input->rear_heater, 0.0, 2.0) * self->spec.wire_watts;
		}
		lrg_glass_pane_step (self->panes[i], &in, seconds, &pane);
		did.joules += pane.joules;
		did.vapour += pane.vapour;
		if (i == LRG_CAR_PANE_WINDSCREEN)
			did.clearness = pane.view;
	}
	if (out != NULL)
		*out = did;
}

LrgGlassPane *
lrg_car_glass_get_pane (LrgCarGlass *self,
                        LrgCarPane   pane)
{
	g_return_val_if_fail (LRG_IS_CAR_GLASS (self), NULL);
	g_return_val_if_fail ((guint) pane < LRG_CAR_PANE_LAST, NULL);

	return self->panes[pane];
}

LrgWiper *
lrg_car_glass_get_wiper (LrgCarGlass *self)
{
	g_return_val_if_fail (LRG_IS_CAR_GLASS (self), NULL);

	return self->wiper;
}

gdouble
lrg_car_glass_get_washer (LrgCarGlass *self)
{
	g_return_val_if_fail (LRG_IS_CAR_GLASS (self), 0.0);

	return self->tank;
}

gdouble
lrg_car_glass_fill_washer (LrgCarGlass *self,
                           gdouble      litres,
                           gdouble      antifreeze)
{
	g_return_val_if_fail (LRG_IS_CAR_GLASS (self), 0.0);

	litres = CLAMP (sane (litres, 0.0, 1000.0), 0.0, MAX (self->spec.tank - self->tank, 0.0));
	if (litres > 0.0)
	{
		self->spirit = (self->tank * self->spirit + litres * sane (antifreeze, 0.0, 1.0)) / (self->tank + litres);
		self->tank += litres;
	}
	return litres;
}

gdouble
lrg_car_glass_get_antifreeze (LrgCarGlass *self)
{
	g_return_val_if_fail (LRG_IS_CAR_GLASS (self), 0.0);

	return self->spirit;
}

void
lrg_car_glass_read (LrgCarGlass       *self,
                    LrgCarGlassOutput *out)
{
	g_return_if_fail (LRG_IS_CAR_GLASS (self));
	g_return_if_fail (out != NULL);

	memset (out, 0, sizeof *out);
	out->clearness = 1.0;
	if (self->wiper != NULL)
		lrg_wiper_step (self->wiper, NULL, 0, 0.0, 0.0, &out->wiper);
	if (self->panes[LRG_CAR_PANE_WINDSCREEN] != NULL)
	{
		LrgGlassOutput pane;

		lrg_glass_pane_read (self->panes[LRG_CAR_PANE_WINDSCREEN], &pane);
		out->clearness = pane.view;
	}
}

gboolean
lrg_car_glass_is_wiping (LrgCarGlass *self)
{
	g_return_val_if_fail (LRG_IS_CAR_GLASS (self), FALSE);

	return self->wiper != NULL && (self->until > 0 || !lrg_wiper_is_parked (self->wiper));
}

/* ==========================================================================
 * State
 * ========================================================================== */

static const gchar *
lrg_car_glass_get_state_id (LrgSimStateful *stateful)
{
	return "car-glass";
}

static GObject *
part_of (LrgCarGlass *self,
         guint        i)
{
	return i < LRG_CAR_PANE_LAST ? (GObject *) self->panes[i] : (GObject *) self->wiper;
}

static void
lrg_car_glass_save_state (LrgSimStateful *stateful,
                          LrgStateBuffer *buffer)
{
	LrgCarGlass *self = LRG_CAR_GLASS (stateful);
	guint        i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	for (i = 0; i <= LRG_CAR_PANE_LAST; i++)
	{
		GObject *part = part_of (self, i);

		lrg_state_buffer_write_boolean (buffer, part != NULL);
		if (part != NULL)
			lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (part), buffer);
	}
	lrg_state_buffer_write_double (buffer, self->spec.tank);
	lrg_state_buffer_write_double (buffer, self->spec.washer);
	lrg_state_buffer_write_double (buffer, self->spec.antifreeze);
	lrg_state_buffer_write_double (buffer, self->spec.wire_watts);
	lrg_state_buffer_write_double (buffer, self->tank);
	lrg_state_buffer_write_double (buffer, self->spirit);
	lrg_state_buffer_write_uint32 (buffer, self->until);
}

static gboolean
lrg_car_glass_load_state (LrgSimStateful  *stateful,
                          LrgStateBuffer  *buffer,
                          GError         **error)
{
	LrgCarGlass            *self = LRG_CAR_GLASS (stateful);
	g_autoptr(LrgCarGlass)  next = g_object_new (LRG_TYPE_CAR_GLASS, NULL);
	const guint32           version = lrg_state_buffer_read_uint32 (buffer);
	guint                   i;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION)
		goto damaged;
	for (i = 0; i <= LRG_CAR_PANE_LAST; i++)
	{
		const gboolean has = lrg_state_buffer_read_boolean (buffer);
		GObject       *part;

		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
		if (!has)
			continue;
		if (i < LRG_CAR_PANE_LAST)
		{
			(void) lrg_glass_spec_init (&next->spec.panes[i], 1.0, 1.0);
			next->panes[i] = lrg_glass_pane_new (&next->spec.panes[i], 280.0, NULL);
		}
		else
			next->wiper = g_object_new (LRG_TYPE_WIPER, NULL);
		part = part_of (next, i);
		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (part), buffer, error))
			return FALSE;
		if (i < LRG_CAR_PANE_LAST)
		{
			next->spec.has[i] = TRUE;
			lrg_glass_pane_get_spec (next->panes[i], &next->spec.panes[i]);
		}
		else
			lrg_wiper_get_spec (next->wiper, &next->spec.wipers);
	}
	next->spec.tank = lrg_state_buffer_read_double (buffer);
	next->spec.washer = lrg_state_buffer_read_double (buffer);
	next->spec.antifreeze = lrg_state_buffer_read_double (buffer);
	next->spec.wire_watts = lrg_state_buffer_read_double (buffer);
	next->tank = lrg_state_buffer_read_double (buffer);
	next->spirit = lrg_state_buffer_read_double (buffer);
	next->until = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!lrg_car_glass_spec_check (&next->spec, NULL) || !is_between (next->tank, 0.0, next->spec.tank + 1e-9) || !is_between (next->spirit, 0.0, 1.0))
		goto damaged;
	/* all of it is good: it changes hands */
	self->spec = next->spec;
	for (i = 0; i < LRG_CAR_PANE_LAST; i++)
	{
		g_clear_object (&self->panes[i]);
		self->panes[i] = g_steal_pointer (&next->panes[i]);
	}
	g_clear_object (&self->wiper);
	self->wiper = g_steal_pointer (&next->wiper);
	self->tank = next->tank;
	self->spirit = next->spirit;
	self->until = next->until;
	return TRUE;

damaged:
	g_set_error (error, LRG_GLASS_ERROR, LRG_GLASS_ERROR_STATE, "The state of the glass of a car is damaged, or of version %u and not %u", version, STATE_VERSION);
	return FALSE;
}

static void
lrg_car_glass_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_car_glass_get_state_id;
	iface->save_state = lrg_car_glass_save_state;
	iface->load_state = lrg_car_glass_load_state;
}
