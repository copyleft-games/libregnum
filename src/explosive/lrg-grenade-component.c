/* lrg-grenade-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * It has what it does beside it on its entity from the first step on (a charge, a smoke3d, a
 * flame3d), so that a saved game finds them there.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-net-private.h"
#include "../air/lrg-air-charge-component.h"
#include "../audio/lrg-audio-dsp-private.h"
#include "../core/lrg-detmath-private.h"
#include "../destruction/lrg-fire-component.h"
#include "../flame/lrg-flame-component.h"
#include "../physics/lrg-dynamics.h"
#include "../replay/lrg-replay.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-casing-private.h"
#include "lrg-grenade-component.h"
#include "lrg-color-text-private.h"
#include "lrg-save-by-state-private.h"
#include "lrg-smoke-component.h"

#define PUDDLES       7u
#define THERMITE_BURNS 35.0      /* s */
#define THERMITE_WATTS 80e3      /* of 0.7 kg with 4 MJ/kg (Cooper 1996) in that time */
/* m/s of steel under it: a fifth of its heat into a spot of 7 cm, which has to get to 1500 C and melt:
 * 1.15 MJ/kg.  That share is set by the 12 to 13 mm of plate that such things are said to burn
 * through. */
#define THERMITE_MELTS (0.2 * THERMITE_WATTS / (7850.0 * 1.15e6 * 3.85e-3))

struct _LrgGrenadeComponent
{
	LrgComponent parent_instance;

	LrgGrenadeKind kind;
	gdouble        fuse;         /* s */
	gfloat         color[3];     /* as set, 0 to 1 */
	gboolean       impact;
	gboolean       armed;
	gboolean       gone;
	gdouble        left;         /* s of its fuse */
	gdouble        age;          /* s since it went off */
	gdouble        melted;
	gfloat         was[3];       /* m/s in the step before */
	gchar         *save_id;

	LrgAirChargeComponent *charge;
	LrgSmokeComponent     *smoke;
	LrgFlameComponent     *flame;
};

static void lrg_grenade_component_stateful_init (LrgSimStatefulInterface *iface);
static void saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgGrenadeComponent, lrg_grenade_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_grenade_component_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, saveable_init))

enum
{
	PROP_0,
	PROP_KIND,
	PROP_FUSE,
	PROP_COLOR,
	PROP_IMPACT,
	PROP_ARMED,
	N_PROPS
};

enum
{
	SIGNAL_GOES_OFF,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

GType
lrg_grenade_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_GRENADE_KIND_FRAGMENTATION, "LRG_GRENADE_KIND_FRAGMENTATION", "fragmentation" },
			{ LRG_GRENADE_KIND_SMOKE, "LRG_GRENADE_KIND_SMOKE", "smoke" },
			{ LRG_GRENADE_KIND_FLASH, "LRG_GRENADE_KIND_FLASH", "flash" },
			{ LRG_GRENADE_KIND_THERMITE, "LRG_GRENADE_KIND_THERMITE", "thermite" },
			{ LRG_GRENADE_KIND_INCENDIARY, "LRG_GRENADE_KIND_INCENDIARY", "incendiary" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgGrenadeKind", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

void
lrg_grenade_get_flash (gdouble  distance,
                       gdouble  angle,
                       gdouble *out_blind,
                       gdouble *out_deaf)
{
	const gdouble far = isfinite (distance) ? MAX (distance, 0.3) : 1e9;
	/* beside the eye it still lights the room: a tenth of it from behind */
	const gdouble faces = 0.1 + 0.9 * MAX (lrg_det_cos (CLAMP (isfinite (angle) ? fabs (angle) : LRG_DET_PI, 0.0, LRG_DET_PI)), 0.0);
	const gdouble lux = 6e6 / (far * far) * faces;
	const gdouble decibel = 170.0 - 20.0 * lrg_det_log (far / 1.5) / lrg_det_log (10.0);

	/* some five seconds at 2 m, and nothing below what the sun does on snow */
	if (out_blind != NULL)
		*out_blind = lux > 1.2e5 ? MIN (1.4 * lrg_det_log (lux / 1.2e5) + 2.0, 8.0) : 0.0;
	if (out_deaf != NULL)
		*out_deaf = decibel > 140.0 ? MIN (0.4 * (decibel - 140.0), 15.0) : 0.0;
}

/* ==========================================================================
 * What it is made of
 * ========================================================================== */

static void
furnish (LrgGrenadeComponent *self,
         LrgEntity3D         *entity)
{
	switch (self->kind)
	{
	case LRG_GRENADE_KIND_FRAGMENTATION:
	case LRG_GRENADE_KIND_FLASH:
		if (self->charge != NULL)
			return;
		self->charge = lrg_air_charge_component_new (self->kind == LRG_GRENADE_KIND_FLASH ? 0.0045 : 0.18, self->kind == LRG_GRENADE_KIND_FLASH ? "tnt" : "comp-b");
		if (self->kind == LRG_GRENADE_KIND_FRAGMENTATION)
			g_object_set (self->charge, "casing", "hand-grenade", NULL);
		g_object_set (self->charge, "on-ground", self->kind == LRG_GRENADE_KIND_FRAGMENTATION, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (self->charge));
		return;
	case LRG_GRENADE_KIND_SMOKE:
	{
		g_autofree gchar *color = color_to_text (self->color);

		if (self->smoke != NULL)
			return;
		/* a third of a kilogram in a minute, three quarters of which are seen */
		self->smoke = lrg_smoke_component_new (5.0, 60.0);
		g_object_set (self->smoke, "smoking", FALSE, "color", color, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (self->smoke));
		return;
	}
	case LRG_GRENADE_KIND_THERMITE:
	{
		LrgFlameFuel fuel;

		if (self->flame != NULL)
			return;
		self->flame = lrg_flame_component_new (LRG_FLAME_KIND_OIL, THERMITE_WATTS);
		lrg_flame_fuel_init (&fuel, LRG_FLAME_KIND_OIL);
		fuel.heat = 4.0e6;
		fuel.glow = 2.5;
		fuel.smoke = 0.12;
		fuel.color[0] = fuel.color[1] = fuel.color[2] = 0.33f;
		fuel.smoke_color[0] = fuel.smoke_color[1] = fuel.smoke_color[2] = 0.8f;
		lrg_flame_component_set_fuel (self->flame, &fuel);
		g_object_set (self->flame, "lit", FALSE, "radius", 0.08f, "brightness", 2.5f, "shine", 3.0f, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (self->flame));
		return;
	}
	default:
		return;
	}
}

/* Burning liquid that is thrown about, and lies where it lands. */
static void
spill_fire (LrgWorld3D   *world,
            const gfloat *at,
            guint64       seed)
{
	LrgDynamicsWorld *physics = lrg_world3d_ensure_physics (world);
	guint64           rng = lrg_dsp_rng_seed (seed);
	guint             i;

	for (i = 0; i < PUDDLES; i++)
	{
		const gdouble                round = 2.0 * LRG_DET_PI * ((gdouble) i / (gdouble) (PUDDLES - 1u) + 0.1 * lrg_dsp_rng_unit (&rng));
		const gdouble                far = i == 0 ? 0.0 : 0.7 + 1.1 * lrg_dsp_rng_unit (&rng);
		g_autoptr(LrgEntity3D)       puddle = lrg_entity3d_new_with_name ("BurningPuddle");
		g_autoptr(LrgFlameComponent) flame = lrg_flame_component_new (LRG_FLAME_KIND_PETROL, 9e4 * (0.6 + 0.8 * lrg_dsp_rng_unit (&rng)));
		gfloat                       from[3] = { at[0] + (gfloat) (far * lrg_det_cos (round)), at[1] + 0.4f, at[2] + (gfloat) (far * lrg_det_sin (round)) };
		const gfloat                 down[3] = { 0.0f, -6.0f, 0.0f };
		LrgRayHit                    hit;

		if (lrg_dynamics_world_raycast (physics, from, down, 1.0f, G_MAXUINT32, G_MAXUINT, &hit))
			from[1] -= 6.0f * hit.fraction;
		else
			from[1] = at[1];
		/* a quarter of a litre each, some twenty seconds of it */
		g_object_set (flame, "radius", 0.28f, "mass", 0.12, NULL);
		lrg_entity3d_add_component (puddle, LRG_COMPONENT (flame));
		lrg_entity3d_set_position (puddle, from);
		lrg_world3d_add_entity (world, puddle);
	}
}

static void
go_off (LrgGrenadeComponent *self,
        LrgWorld3D          *world,
        LrgEntity3D         *entity,
        gdouble              time)
{
	gfloat at[3];

	self->armed = FALSE;
	self->gone = TRUE;
	self->age = 0.0;
	lrg_entity3d_get_world_position (entity, at);
	switch (self->kind)
	{
	case LRG_GRENADE_KIND_FRAGMENTATION:
	case LRG_GRENADE_KIND_FLASH:
		(void) lrg_air_charge_component_detonate (self->charge, 0.0);
		break;
	case LRG_GRENADE_KIND_SMOKE:
		lrg_smoke_component_start (self->smoke);
		break;
	case LRG_GRENADE_KIND_THERMITE:
		(void) lrg_flame_component_light (self->flame);
		break;
	case LRG_GRENADE_KIND_INCENDIARY:
		lrg_entity3d_set_visible (entity, FALSE);
		spill_fire (world, at, (guint64) (MAX (time, 0.0) * 48000.0) + 13u);
		break;
	default:
		break;
	}
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ARMED]);
	g_signal_emit (self, signals[SIGNAL_GOES_OFF], 0);
}

static LrgRigidBodyComponent *
body_of (LrgEntity3D *entity)
{
	LrgComponent *body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);

	return body != NULL ? LRG_RIGID_BODY_COMPONENT (body) : NULL;
}

/* A step that took more than 3 m/s from it was a blow. */
static gboolean
was_struck (LrgGrenadeComponent *self,
            LrgEntity3D         *entity)
{
	LrgRigidBodyComponent *body = body_of (entity);
	gfloat                 now[3], change = 0.0f;
	guint                  k;

	if (body == NULL)
		return FALSE;
	lrg_rigid_body_component_get_linear_velocity (body, now);
	for (k = 0; k < 3; k++)
		change += (now[k] - self->was[k]) * (now[k] - self->was[k]);
	memcpy (self->was, now, sizeof now);
	return change > 9.0f;
}

/* When it has melted as deep as what it lies on is thick, that has a hole.  Its place in the state
 * is the depth itself: what is through is through once, in the step that gets there. */
static void
melt_through (LrgWorld3D   *world,
              const gfloat *at,
              guint         body,
              gdouble       was,
              gdouble       now)
{
	static const gfloat  down[3] = { 0.0f, -0.25f, 0.0f };
	LrgDynamicsWorld    *physics = lrg_world3d_ensure_physics (world);
	g_autoptr(GPtrArray) panels = NULL;
	LrgRayHit            hit;
	guint                i;

	if (physics == NULL || !lrg_dynamics_world_raycast (physics, at, down, 1.0f, G_MAXUINT32, body, &hit))
		return;
	panels = lrg_world3d_get_components_of_type (world, LRG_TYPE_FAILURE_COMPONENT);
	for (i = 0; i < panels->len; i++)
	{
		LrgFailureComponent   *panel = g_ptr_array_index (panels, i);
		LrgEntity3D           *on = lrg_component_get_entity (LRG_COMPONENT (panel));
		LrgRigidBodyComponent *its = on != NULL ? body_of (on) : NULL;
		static const gfloat    way[3] = { 0.0f, -1.0f, 0.0f };
		gdouble                thick = 0.0;

		if (its == NULL || lrg_rigid_body_component_get_body_id (its) != hit.body || lrg_failure_component_get_sheet (panel) == NULL)
			continue;
		lrg_failure_sheet_get_size (lrg_failure_component_get_sheet (panel), NULL, NULL, &thick);
		if (was < thick && now >= thick)
			(void) _lrg_casing_burn_through (panel, hit.point, way, 0.07);
		return;
	}
}

/* What the host of a match said of it.  It goes off by the host's clock: where its fire falls hangs
 * on that. */
static void
hear (LrgGrenadeComponent *self,
      LrgWorld3D          *world,
      LrgEntity3D         *entity,
      gfloat               step)
{
	AirNetTold told;

	while (_lrg_air_net_next_thing (LRG_COMPONENT (self), step, &told))
	{
		const gboolean was = self->armed, went = self->gone;

		if (!_lrg_air_net_load (self, told.state))
			;
		else if (told.how == AIR_NET_THING_DOES)
		{
			if (!went)
				go_off (self, world, entity, told.host_time);
		}
		else
		{
			if (self->gone && self->kind == LRG_GRENADE_KIND_INCENDIARY)
				lrg_entity3d_set_visible (entity, FALSE);
			if (was != self->armed)
				g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ARMED]);
		}
		_lrg_air_net_told_clear (&told);
		if (lrg_component_get_world3d (LRG_COMPONENT (self)) != world || lrg_component_get_entity (LRG_COMPONENT (self)) != entity)
			return;
	}
}

static void
lrg_grenade_component_fixed_update (LrgComponent *component,
                                    gfloat        step)
{
	LrgGrenadeComponent           *self = LRG_GRENADE_COMPONENT (component);
	LrgWorld3D                    *world = lrg_component_get_world3d (component);
	LrgEntity3D                   *entity = lrg_component_get_entity (component);
	g_autoptr(LrgGrenadeComponent) keep = NULL;
	gboolean                       struck;

	if (world == NULL || entity == NULL)
		return;
	keep = g_object_ref (self);
	furnish (self, entity);
	hear (self, world, entity, step);
	if (lrg_component_get_world3d (component) != world || lrg_component_get_entity (component) != entity)
		return;
	struck = self->impact && was_struck (self, entity);
	if (self->armed)
	{
		self->left -= (gdouble) step;
		/* it needs a moment to be out of the hand */
		if ((self->left <= 1e-6 || (struck && self->fuse - self->left > 0.15)) && !_lrg_air_net_is_told (component))
		{
			const gdouble time = lrg_world3d_get_fixed_time (world);

			_lrg_air_net_tell_thing (component, time, NULL);
			go_off (self, world, entity, time);
		}
		return;
	}
	if (!self->gone)
		return;
	self->age += (gdouble) step;
	if (self->kind != LRG_GRENADE_KIND_THERMITE || self->flame == NULL || self->age > THERMITE_BURNS + 1.0)
		return;
	if (self->age > THERMITE_BURNS)
	{
		lrg_flame_component_put_out (self->flame);
		return;
	}
	{
		const gdouble          was = self->melted;
		LrgRigidBodyComponent *body = body_of (entity);
		gfloat                 at[3];

		self->melted += THERMITE_MELTS * (gdouble) step;
		lrg_entity3d_get_world_position (entity, at);
		melt_through (world, at, body != NULL ? lrg_rigid_body_component_get_body_id (body) : G_MAXUINT, was, self->melted);
	}
	/* and lights all that can burn there */
	{
		LrgFireSystem *fire = lrg_fire_component_find (world);
		gfloat         at[3];

		lrg_entity3d_get_world_position (entity, at);
		if (fire != NULL)
		{
			const gdouble there[3] = { (gdouble) at[0], (gdouble) at[1], (gdouble) at[2] };

			(void) lrg_fire_system_ignite (fire, there, 0.2, 2700.0);
		}
	}
}

gboolean
lrg_grenade_component_arm (LrgGrenadeComponent *self)
{
	g_return_val_if_fail (LRG_IS_GRENADE_COMPONENT (self), FALSE);
	if (self->armed || self->gone)
		return FALSE;
	self->armed = TRUE;
	self->left = self->fuse;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ARMED]);
	return TRUE;
}

gboolean
lrg_grenade_component_throw (LrgGrenadeComponent *self,
                             const gfloat        *velocity)
{
	LrgEntity3D           *entity;
	LrgRigidBodyComponent *body;

	g_return_val_if_fail (LRG_IS_GRENADE_COMPONENT (self), FALSE);
	g_return_val_if_fail (velocity != NULL, FALSE);
	if (self->gone)
		return FALSE;
	(void) lrg_grenade_component_arm (self);
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	body = entity != NULL ? body_of (entity) : NULL;
	if (body != NULL)
	{
		lrg_rigid_body_component_set_linear_velocity (body, velocity);
		memcpy (self->was, velocity, sizeof self->was);
	}
	return TRUE;
}

gboolean
lrg_grenade_component_has_gone_off (LrgGrenadeComponent *self)
{
	g_return_val_if_fail (LRG_IS_GRENADE_COMPONENT (self), FALSE);
	return self->gone;
}

gdouble
lrg_grenade_component_get_melted (LrgGrenadeComponent *self)
{
	g_return_val_if_fail (LRG_IS_GRENADE_COMPONENT (self), 0.0);
	return self->melted;
}

/* ==========================================================================
 * State
 * ========================================================================== */

#define STATE_VERSION 1u

static const gchar *
get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "grenade3d";
}

static void
save_state (LrgSimStateful *stateful,
            LrgStateBuffer *buffer)
{
	LrgGrenadeComponent *self = LRG_GRENADE_COMPONENT (stateful);
	guint                k;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint8 (buffer, (guint8) ((self->armed ? 1u : 0u) | (self->gone ? 2u : 0u)));
	lrg_state_buffer_write_double (buffer, self->left);
	lrg_state_buffer_write_double (buffer, self->age);
	lrg_state_buffer_write_double (buffer, self->melted);
	for (k = 0; k < 3; k++)
		lrg_state_buffer_write_double (buffer, (gdouble) self->was[k]);
}

static gboolean
load_state (LrgSimStateful  *stateful,
            LrgStateBuffer  *buffer,
            GError         **error)
{
	LrgGrenadeComponent *self = LRG_GRENADE_COMPONENT (stateful);
	const guint32        version = lrg_state_buffer_read_uint32 (buffer);
	const guint8         flags = lrg_state_buffer_read_uint8 (buffer);
	gdouble              values[6];
	gboolean             good = version == STATE_VERSION && flags < 3u;
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (values); i++)
		good = fabs (values[i] = lrg_state_buffer_read_double (buffer)) <= 1e9 && good;
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!good || values[1] < 0.0 || values[2] < 0.0)
	{
		g_set_error (error, LRG_REPLAY_ERROR, version == STATE_VERSION ? LRG_REPLAY_ERROR_PARSE : LRG_REPLAY_ERROR_VERSION, "this is no state of a grenade3d");
		return FALSE;
	}
	self->armed = (flags & 1u) != 0;
	self->gone = (flags & 2u) != 0;
	self->left = values[0];
	self->age = values[1];
	self->melted = values[2];
	for (i = 0; i < 3; i++)
		self->was[i] = (gfloat) values[3 + i];
	return TRUE;
}

static void
lrg_grenade_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = get_state_id;
	iface->save_state = save_state;
	iface->load_state = load_state;
}

SAVE_BY_STATE (LrgGrenadeComponent, LRG_GRENADE_COMPONENT, "grenade3d")

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_grenade_component_get_property (GObject    *object,
                                    guint       id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgGrenadeComponent *self = LRG_GRENADE_COMPONENT (object);

	switch (id)
	{
	case PROP_KIND:   g_value_set_enum (value, self->kind); break;
	case PROP_FUSE:   g_value_set_double (value, self->fuse); break;
	case PROP_COLOR:  g_value_take_string (value, color_to_text (self->color)); break;
	case PROP_IMPACT: g_value_set_boolean (value, self->impact); break;
	case PROP_ARMED:  g_value_set_boolean (value, self->armed); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_grenade_component_set_property (GObject      *object,
                                    guint         id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgGrenadeComponent *self = LRG_GRENADE_COMPONENT (object);

	switch (id)
	{
	case PROP_KIND:   self->kind = g_value_get_enum (value); break;
	case PROP_FUSE:
		/* a level may say "armed" first */
		if (self->armed && self->left == self->fuse)
			self->left = g_value_get_double (value);
		self->fuse = g_value_get_double (value);
		break;
	case PROP_COLOR:
		if (!color_from_text (g_value_get_string (value), self->color))
			g_log ("Libregnum-Explosive", G_LOG_LEVEL_WARNING, "grenade3d: \"%s\" is no colour, write \"#rrggbb\"", g_value_get_string (value));
		break;
	case PROP_IMPACT: self->impact = g_value_get_boolean (value); break;
	case PROP_ARMED:
		if (g_value_get_boolean (value))
			(void) lrg_grenade_component_arm (self);
		else
			self->armed = FALSE;
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_grenade_component_finalize (GObject *object)
{
	LrgGrenadeComponent *self = LRG_GRENADE_COMPONENT (object);

	g_clear_object (&self->charge);
	g_clear_object (&self->smoke);
	g_clear_object (&self->flame);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_grenade_component_parent_class)->finalize (object);
}

static void
lrg_grenade_component_class_init (LrgGrenadeComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_grenade_component_get_property;
	object_class->set_property = lrg_grenade_component_set_property;
	object_class->finalize = lrg_grenade_component_finalize;
	LRG_COMPONENT_CLASS (klass)->fixed_update = lrg_grenade_component_fixed_update;

	/**
	 * LrgGrenadeComponent:kind:
	 *
	 * What it does.
	 *
	 * Since: 0.55
	 */
	properties[PROP_KIND] = g_param_spec_enum ("kind", NULL, "What it does", LRG_TYPE_GRENADE_KIND, LRG_GRENADE_KIND_FRAGMENTATION, rw);
	/**
	 * LrgGrenadeComponent:fuse:
	 *
	 * s from when it is armed.
	 *
	 * Since: 0.55
	 */
	properties[PROP_FUSE] = g_param_spec_double ("fuse", NULL, "s", 0.0, 3600.0, 4.0, rw);
	/**
	 * LrgGrenadeComponent:color:
	 *
	 * Of the smoke, "#rrggbb".
	 *
	 * Since: 0.55
	 */
	properties[PROP_COLOR] = g_param_spec_string ("color", NULL, "Colour of the smoke, #rrggbb", "#dbdbdb", rw);
	/**
	 * LrgGrenadeComponent:impact:
	 *
	 * Whether it goes off where it hits, or after its fuse if it does not.
	 *
	 * Since: 0.55
	 */
	properties[PROP_IMPACT] = g_param_spec_boolean ("impact", NULL, "Whether a blow sets it off", FALSE, rw);
	/**
	 * LrgGrenadeComponent:armed:
	 *
	 * Whether its fuse burns.
	 *
	 * Since: 0.55
	 */
	properties[PROP_ARMED] = g_param_spec_boolean ("armed", NULL, "Whether its fuse burns", FALSE, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgGrenadeComponent::goes-off:
	 * @grenade: the grenade
	 *
	 * Its fuse is burnt.  For one that flashes, lrg_grenade_get_flash() says what it does to whom.
	 *
	 * Since: 0.55
	 */
	signals[SIGNAL_GOES_OFF] = g_signal_new ("goes-off", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_grenade_component_init (LrgGrenadeComponent *self)
{
	self->fuse = 4.0;
	self->color[0] = self->color[1] = self->color[2] = 0.86f;
}

LrgGrenadeComponent *
lrg_grenade_component_new (LrgGrenadeKind kind)
{
	return g_object_new (LRG_TYPE_GRENADE_COMPONENT, "kind", kind, NULL);
}
