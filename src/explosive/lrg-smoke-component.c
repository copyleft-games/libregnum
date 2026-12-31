/* lrg-smoke-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-net-private.h"
#include "../core/lrg-prewarm.h"
#include "../core/lrg-prewarmable.h"
#include "../flame/lrg-flame-level-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "../replay/lrg-replay.h"
#include "lrg-color-text-private.h"
#include "lrg-save-by-state-private.h"
#include "lrg-smoke-component.h"

struct _LrgSmokeComponent
{
	LrgComponent parent_instance;

	gfloat   color[3];
	gdouble  rate;           /* g/s */
	gdouble  lasts;          /* s */
	gfloat   radius;
	gfloat   span[3];
	gfloat   cell;
	gboolean smoking;
	gdouble  age;            /* s since it began */
	guint    round;
	gchar   *save_id;
};

static void lrg_smoke_component_stateful_init (LrgSimStatefulInterface *iface);
static void lrg_smoke_component_prewarmable_init (LrgPrewarmableInterface *iface);
static void saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgSmokeComponent, lrg_smoke_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_smoke_component_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE, lrg_smoke_component_prewarmable_init))

enum
{
	PROP_0,
	PROP_COLOR,
	PROP_RATE,
	PROP_LASTS,
	PROP_RADIUS,
	PROP_SPAN_X,
	PROP_SPAN_Y,
	PROP_SPAN_Z,
	PROP_CELL,
	PROP_SMOKING,
	N_PROPS
};

enum
{
	SIGNAL_ENDED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

gdouble
lrg_smoke_component_get_rate (LrgSmokeComponent *self)
{
	gdouble share;

	g_return_val_if_fail (LRG_IS_SMOKE_COMPONENT (self), 0.0);
	if (!self->smoking)
		return 0.0;
	/* its fuze has lit all of it after a second and a half, and it dies down in the last tenth (after
	 * films) */
	share = MIN (0.15 + self->age / 1.8, 1.0);
	if (self->lasts > 0.0)
		share *= CLAMP ((self->lasts - self->age) / (0.1 * self->lasts), 0.0, 1.0);
	return self->rate * share;
}

/* what the host of a match said of it */
static void
hear (LrgSmokeComponent *self,
      gfloat             step)
{
	AirNetTold told;

	while (_lrg_air_net_next_thing (LRG_COMPONENT (self), step, &told))
	{
		const gboolean was = self->smoking;

		if (_lrg_air_net_load (self, told.state) && was != self->smoking)
		{
			g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SMOKING]);
			if (was)
				g_signal_emit (self, signals[SIGNAL_ENDED], 0);
		}
		_lrg_air_net_told_clear (&told);
	}
}

static void
lrg_smoke_component_fixed_update (LrgComponent *component,
                                  gfloat        step)
{
	LrgSmokeComponent *self = LRG_SMOKE_COMPONENT (component);
	LrgWorld3D        *world = lrg_component_get_world3d (component);
	LrgEntity3D       *entity = lrg_component_get_entity (component);
	FlameLevel        *level;
	FlameGiver         giver;
	gdouble            rate;

	if (world == NULL || entity == NULL)
		return;
	hear (self, step);
	/* who heard of it may have taken it away */
	if (lrg_component_get_world3d (component) != world || lrg_component_get_entity (component) != entity)
		return;
	level = _lrg_flame_level_of (world, TRUE);
	_lrg_flame_level_turn (level, &self->round, step);
	if (!lrg_component_get_enabled (component) || !self->smoking)
		return;
	rate = lrg_smoke_component_get_rate (self);
	memset (&giver, 0, sizeof giver);
	giver.key = self;
	giver.kind = LRG_FLAME_KIND_DAMP_WOOD;
	giver.own = TRUE;
	/* a fifth of what comes out is seen, the rest is gas and air that it tears along */
	lrg_flame_fuel_init_smoke (&giver.fuel, self->color, 0.2);
	giver.rate = 1e-3 * rate / 0.2;
	giver.most = 1.0;
	giver.radius = self->radius;
	giver.cell = self->cell;
	giver.bright = 1.0f;
	memcpy (giver.span, self->span, sizeof giver.span);
	lrg_entity3d_get_world_position (entity, giver.at);
	_lrg_flame_level_give (level, &giver);
	self->age += (gdouble) step;
	if (self->lasts > 0.0 && self->age >= self->lasts)
	{
		self->smoking = FALSE;
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SMOKING]);
		g_signal_emit (self, signals[SIGNAL_ENDED], 0);
	}
}

void
lrg_smoke_component_start (LrgSmokeComponent *self)
{
	g_return_if_fail (LRG_IS_SMOKE_COMPONENT (self));
	self->age = 0.0;
	if (self->smoking)
		return;
	self->smoking = TRUE;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SMOKING]);
}

void
lrg_smoke_component_stop (LrgSmokeComponent *self)
{
	g_return_if_fail (LRG_IS_SMOKE_COMPONENT (self));
	if (!self->smoking)
		return;
	self->smoking = FALSE;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SMOKING]);
}

/* ==========================================================================
 * State
 * ========================================================================== */

#define STATE_VERSION 1u

static const gchar *
get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "smoke3d";
}

static void
save_state (LrgSimStateful *stateful,
            LrgStateBuffer *buffer)
{
	LrgSmokeComponent *self = LRG_SMOKE_COMPONENT (stateful);

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint8 (buffer, self->smoking ? 1u : 0u);
	lrg_state_buffer_write_double (buffer, self->age);
}

static gboolean
load_state (LrgSimStateful  *stateful,
            LrgStateBuffer  *buffer,
            GError         **error)
{
	LrgSmokeComponent *self = LRG_SMOKE_COMPONENT (stateful);
	const guint32      version = lrg_state_buffer_read_uint32 (buffer);
	const guint8       smoking = lrg_state_buffer_read_uint8 (buffer);
	const gdouble      age = lrg_state_buffer_read_double (buffer);

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || smoking > 1u || !(age >= 0.0) || age > 1e9)
	{
		g_set_error (error, LRG_REPLAY_ERROR, version == STATE_VERSION ? LRG_REPLAY_ERROR_PARSE : LRG_REPLAY_ERROR_VERSION, "this is no state of a smoke3d");
		return FALSE;
	}
	self->smoking = smoking != 0;
	self->age = age;
	return TRUE;
}

static void
lrg_smoke_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = get_state_id;
	iface->save_state = save_state;
	iface->load_state = load_state;
}

SAVE_BY_STATE (LrgSmokeComponent, LRG_SMOKE_COMPONENT, "smoke3d")

/* ==========================================================================
 * GObject
 * ========================================================================== */

static gboolean
prewarm (LrgPrewarmable *prewarmable)
{
	LrgWorld3D *world = lrg_component_get_world3d (LRG_COMPONENT (prewarmable));

	return world == NULL || _lrg_flame_level_prewarm (_lrg_flame_level_of (world, TRUE));
}

static void
lrg_smoke_component_prewarmable_init (LrgPrewarmableInterface *iface)
{
	iface->prewarm = prewarm;
}

static void
lrg_smoke_component_get_property (GObject    *object,
                                  guint       id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgSmokeComponent *self = LRG_SMOKE_COMPONENT (object);

	switch (id)
	{
	case PROP_COLOR:
	{
		const gfloat seen[3] = { sqrtf (self->color[0]), sqrtf (self->color[1]), sqrtf (self->color[2]) };

		g_value_take_string (value, color_to_text (seen));
		break;
	}
	case PROP_RATE:    g_value_set_double (value, self->rate); break;
	case PROP_LASTS:   g_value_set_double (value, self->lasts); break;
	case PROP_RADIUS:  g_value_set_float (value, self->radius); break;
	case PROP_SPAN_X:  g_value_set_float (value, self->span[0]); break;
	case PROP_SPAN_Y:  g_value_set_float (value, self->span[1]); break;
	case PROP_SPAN_Z:  g_value_set_float (value, self->span[2]); break;
	case PROP_CELL:    g_value_set_float (value, self->cell); break;
	case PROP_SMOKING: g_value_set_boolean (value, self->smoking); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_smoke_component_set_property (GObject      *object,
                                  guint         id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgSmokeComponent *self = LRG_SMOKE_COMPONENT (object);

	switch (id)
	{
	case PROP_COLOR:
	{
		gfloat seen[3];
		guint  k;

		if (color_from_text (g_value_get_string (value), seen))
			for (k = 0; k < 3; k++)
				self->color[k] = seen[k] * seen[k];
		else
			g_log ("Libregnum-Explosive", G_LOG_LEVEL_WARNING, "smoke3d: \"%s\" is no colour, write \"#rrggbb\"", g_value_get_string (value));
		break;
	}
	case PROP_RATE:    self->rate = g_value_get_double (value); break;
	case PROP_LASTS:   self->lasts = g_value_get_double (value); break;
	case PROP_RADIUS:  self->radius = g_value_get_float (value); break;
	case PROP_SPAN_X:  self->span[0] = g_value_get_float (value); break;
	case PROP_SPAN_Y:  self->span[1] = g_value_get_float (value); break;
	case PROP_SPAN_Z:  self->span[2] = g_value_get_float (value); break;
	case PROP_CELL:    self->cell = g_value_get_float (value); break;
	case PROP_SMOKING:
		if (g_value_get_boolean (value) && !self->smoking)
			self->age = 0.0;
		self->smoking = g_value_get_boolean (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_smoke_component_finalize (GObject *object)
{
	g_free (LRG_SMOKE_COMPONENT (object)->save_id);
	G_OBJECT_CLASS (lrg_smoke_component_parent_class)->finalize (object);
}

static void
lrg_smoke_component_class_init (LrgSmokeComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_smoke_component_get_property;
	object_class->set_property = lrg_smoke_component_set_property;
	object_class->finalize = lrg_smoke_component_finalize;
	LRG_COMPONENT_CLASS (klass)->fixed_update = lrg_smoke_component_fixed_update;

	/**
	 * LrgSmokeComponent:color:
	 *
	 * Of the smoke in daylight, "#rrggbb".
	 *
	 * Since: 0.55
	 */
	properties[PROP_COLOR] = g_param_spec_string ("color", NULL, "Colour of the smoke, #rrggbb", "#d8d8d8", rw);
	/**
	 * LrgSmokeComponent:rate:
	 *
	 * g/s of what is seen.  A hand grenade of coloured smoke gives some 3, one that screens 8.
	 *
	 * Since: 0.55
	 */
	properties[PROP_RATE] = g_param_spec_double ("rate", NULL, "g/s of smoke", 0.0, 1e4, 3.0, rw);
	/**
	 * LrgSmokeComponent:lasts:
	 *
	 * s that it smokes, 0 for ever.
	 *
	 * Since: 0.55
	 */
	properties[PROP_LASTS] = g_param_spec_double ("lasts", NULL, "s", 0.0, 1e6, 60.0, rw);
	/**
	 * LrgSmokeComponent:radius:
	 *
	 * m, of where it comes out.
	 *
	 * Since: 0.55
	 */
	properties[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "m", 0.01f, 10.0f, 0.15f, rw);
	/**
	 * LrgSmokeComponent:span-x:
	 *
	 * m along x that its smoke is worked out for; beyond, it goes on as a plume of puffs.
	 *
	 * Since: 0.55
	 */
	properties[PROP_SPAN_X] = g_param_spec_float ("span-x", NULL, "m along x", 0.5f, 100.0f, 10.0f, rw);
	/**
	 * LrgSmokeComponent:span-y:
	 *
	 * m up.
	 *
	 * Since: 0.55
	 */
	properties[PROP_SPAN_Y] = g_param_spec_float ("span-y", NULL, "m up", 0.5f, 100.0f, 4.0f, rw);
	/**
	 * LrgSmokeComponent:span-z:
	 *
	 * m along z.
	 *
	 * Since: 0.55
	 */
	properties[PROP_SPAN_Z] = g_param_spec_float ("span-z", NULL, "m along z", 0.5f, 100.0f, 10.0f, rw);
	/**
	 * LrgSmokeComponent:cell:
	 *
	 * m, the edge of a cell; 0 for one that the card can do.
	 *
	 * Since: 0.55
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "m", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgSmokeComponent:smoking:
	 *
	 * Whether it smokes now.
	 *
	 * Since: 0.55
	 */
	properties[PROP_SMOKING] = g_param_spec_boolean ("smoking", NULL, "Whether it smokes", TRUE, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgSmokeComponent::ended:
	 * @smoke: the component
	 *
	 * Its time was over.
	 *
	 * Since: 0.55
	 */
	signals[SIGNAL_ENDED] = g_signal_new ("ended", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_smoke_component_init (LrgSmokeComponent *self)
{
	self->color[0] = self->color[1] = self->color[2] = 0.72f;
	self->rate = 3.0;
	self->lasts = 60.0;
	self->radius = 0.15f;
	self->span[0] = self->span[2] = 10.0f;
	self->span[1] = 4.0f;
	self->smoking = TRUE;
	lrg_prewarm_track (LRG_PREWARMABLE (self));
}

LrgSmokeComponent *
lrg_smoke_component_new (gdouble rate,
                         gdouble lasts)
{
	return g_object_new (LRG_TYPE_SMOKE_COMPONENT, "rate", isfinite (rate) ? CLAMP (rate, 0.0, 1e4) : 0.0, "lasts", isfinite (lasts) ? CLAMP (lasts, 0.0, 1e6) : 0.0, NULL);
}
