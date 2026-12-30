/* lrg-tire-smoke-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Before each step it looks how hard each wheel is dragged and lets the tire get hot with
 * some delay.  Hot ones put puffs into the one particle system of the vehicle, which moves
 * them; how large and how thin a puff is follows from its age when it is drawn.
 * lrg-smoke-draw.c draws them.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-flow-component-private.h"
#include "../core/lrg-prewarm.h"
#include "../core/lrg-prewarmable.h"
#include "../particles/lrg-particle-asset.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-smoke-draw-private.h"
#include "lrg-tire-smoke-component.h"
#include "lrg-vehicle-part-private.h"
#include "lrg-vehicle-sound-private.h"

#define SIDES    2
#define DELAY    0.25f          /* s until a tire smokes, and goes on after */
#define BEGINS   8.0e3f         /* W: less than this does not smoke */
#define ALL      4.5e4f         /* W: as much as there is */
#define RATE     48.0f          /* puffs a second of one wheel */
#define CATCHES  1.4f           /* 1/s: how fast a puff goes with the air */
#define FIRST    0.20f          /* m, the radius of a new puff */
#define GROWS    0.85f          /* m in the first second */

struct _LrgTireSmokeComponent
{
	LrgComponent       parent_instance;

	gfloat             density;
	guint              max_puffs;
	gfloat             reach;

	LrgParticleSystem *system;
	LrgParticleModule *wind;
	gfloat             heat[LRG_MOTOR_VEHICLE_AXLES][SIDES];
	gfloat             due[LRG_MOTOR_VEHICLE_AXLES][SIDES];    /* parts of a puff */
	gfloat             was[LRG_MOTOR_VEHICLE_AXLES][SIDES][3];
	gboolean           stood[LRG_MOTOR_VEHICLE_AXLES][SIDES];
	gboolean           seeded;
	GWeakRef           air;
	guint              wait;

	SmokeDraw         *draw;
};

static void lrg_tire_smoke_component_prewarmable_init (LrgPrewarmableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTireSmokeComponent, lrg_tire_smoke_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE, lrg_tire_smoke_component_prewarmable_init))

enum
{
	PROP_0,
	PROP_DENSITY,
	PROP_MAX_PUFFS,
	PROP_DISTANCE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * Making it
 * ========================================================================== */

static void
set_vector (LrgParticleModule *module,
            const gchar       *name,
            gfloat             x,
            gfloat             y,
            gfloat             z)
{
	GrlVector3 v;

	v.x = x;
	v.y = y;
	v.z = z;
	g_object_set (module, name, &v, NULL);
}

static void
set_range (LrgParticleModule *module,
           const gchar       *name,
           gfloat             low,
           gfloat             high)
{
	GrlVector2 v;

	v.x = low;
	v.y = high;
	g_object_set (module, name, &v, NULL);
}

static void
make_system (LrgTireSmokeComponent *self)
{
	g_autoptr(LrgParticleModule) shape = lrg_particle_module_new ("shape");
	g_autoptr(LrgParticleModule) speed = lrg_particle_module_new ("velocity");
	g_autoptr(LrgParticleModule) life = lrg_particle_module_new ("lifetime");
	g_autoptr(LrgParticleModule) size = lrg_particle_module_new ("size");
	g_autoptr(LrgParticleModule) rises = lrg_particle_module_new ("gravity");
	g_autoptr(LrgParticleModule) swirls = lrg_particle_module_new ("turbulence");

	g_clear_object (&self->wind);
	g_clear_object (&self->system);
	self->seeded = FALSE;
	self->system = lrg_particle_system_new (self->max_puffs);
	self->wind = lrg_particle_module_new ("wind");
	g_object_set (shape, "radius", 0.10f, NULL);
	set_range (speed, "speed", 0.1f, 0.7f);
	set_range (life, "lifetime", 1.4f, 3.2f);
	/* each a little larger or smaller than the other */
	set_range (size, "size", 0.8f, 1.25f);
	/* warm, but not by much: it ends at some 0.25 m/s */
	set_vector (rises, "gravity", 0.0f, 0.35f, 0.0f);
	g_object_set (swirls, "amplitude", 1.1f, "frequency", 0.7f, "scroll-speed", 0.35f, "octaves", 2u, NULL);
	set_vector (self->wind, "velocity", 0.0f, 0.0f, 0.0f);
	g_object_set (self->wind, "strength", CATCHES, NULL);
	lrg_particle_system_add_module (self->system, shape);
	lrg_particle_system_add_module (self->system, speed);
	lrg_particle_system_add_module (self->system, life);
	lrg_particle_system_add_module (self->system, size);
	lrg_particle_system_add_module (self->system, rises);
	lrg_particle_system_add_module (self->system, swirls);
	lrg_particle_system_add_module (self->system, self->wind);
	lrg_particle_system_play (self->system);
}

static void
forget (LrgTireSmokeComponent *self)
{
	memset (self->heat, 0, sizeof self->heat);
	memset (self->due, 0, sizeof self->due);
	memset (self->stood, 0, sizeof self->stood);
}

/* How much of a tire's heat is to be seen, 0 to 1: a guess. */
static gfloat
get_amount (gfloat heat)
{
	return sound_ease ((heat - BEGINS) / (ALL - BEGINS));
}

static void
smoke_wheel (LrgTireSmokeComponent     *self,
             LrgMotorVehicle           *vehicle,
             const LrgMotorVehicleSpec *spec,
             guint                      axle,
             guint                      side,
             gfloat                     dt)
{
	gfloat       *heat = &self->heat[axle][side];
	gfloat       *was = self->was[axle][side];
	const gfloat  keep = expf (-dt / DELAY);
	VehicleFoot   foot;
	LrgMotorWheel wheel;
	gfloat        makes, goes[3], from[3], amount, back;
	guint         k;

	if (!_lrg_vehicle_part_get_foot (vehicle, spec, axle, side, &foot))
	{
		*heat *= keep;
		self->stood[axle][side] = FALSE;
		return;
	}
	/* stones and snow roll away under it, water cools it */
	makes = foot.load * (foot.twin > 0.0f ? 2.0f : 1.0f) * foot.slide * (1.0f - foot.ground.looseness) * (1.0f - 0.9f * foot.ground.wetness);
	makes *= sound_ease (foot.ground.roughness / 0.2f);
	*heat = makes + (*heat - makes) * keep;
	for (k = 0; k < 3; k++)
	{
		goes[k] = self->stood[axle][side] ? (foot.at[k] - was[k]) / dt : 0.0f;
		/* put somewhere else */
		if (!(fabsf (goes[k]) < 200.0f))
			goes[k] = 0.0f;
		was[k] = foot.at[k];
	}
	self->stood[axle][side] = TRUE;
	amount = get_amount (*heat);
	if (!(amount > 0.0f))
	{
		self->due[axle][side] = 0.0f;
		return;
	}
	(void) lrg_motor_vehicle_get_wheel (vehicle, axle, side, &wheel);
	/* a tread that spins throws it back, one that is locked drags it along */
	back = (gfloat) CLAMP ((wheel.spin * lrg_tire_get_radius (lrg_motor_vehicle_get_tire (vehicle, axle, side)) -
	                        (gdouble) (goes[0] * foot.ahead[0] + goes[1] * foot.ahead[1] + goes[2] * foot.ahead[2])), -20.0, 20.0);
	for (k = 0; k < 3; k++)
	{
		/* behind the tire, where it leaves the ground */
		from[k] = foot.at[k] + 0.10f * foot.normal[k] - (back > 0.0f ? 0.14f : -0.05f) * foot.ahead[k];
		goes[k] = 0.35f * goes[k] - 0.13f * back * foot.ahead[k] + 0.35f * foot.normal[k];
	}
	self->due[axle][side] += dt * RATE * (0.2f + 0.8f * amount);
	while (self->due[axle][side] >= 1.0f)
	{
		self->due[axle][side] -= 1.0f;
		(void) lrg_particle_system_spawn (self->system, from, goes, 1);
	}
}

static void
lrg_tire_smoke_component_fixed_update (LrgComponent *component,
                                       gfloat        dt)
{
	LrgTireSmokeComponent *self = LRG_TIRE_SMOKE_COMPONENT (component);
	LrgEntity3D           *car = NULL;
	LrgMotorVehicle       *vehicle = _lrg_vehicle_part_find (component, &car);
	LrgWorld3D            *world = lrg_component_get_world3d (component);
	LrgMotorVehicleSpec    spec;
	guint                  axle, side;

	if (!(dt > 0.0f))
		return;
	if (vehicle == NULL)
		forget (self);
	else
	{
		if (!self->seeded)
			lrg_particle_system_set_seed (self->system, _lrg_vehicle_part_get_seed (car, 1));
		self->seeded = TRUE;
		lrg_motor_vehicle_get_spec (vehicle, &spec);
		for (axle = 0; axle < spec.n_axles; axle++)
			for (side = 0; side < SIDES; side++)
				smoke_wheel (self, vehicle, &spec, axle, side, dt);
	}
	if (lrg_particle_system_get_active_count (self->system) == 0)
		return;
	if (world != NULL && lrg_component_get_entity (component) != NULL)
	{
		LrgAirFlowComponent *air = _lrg_air_flow_component_seek (&self->air, &self->wait, world);
		LrgAirSample         there;
		gfloat               at[3];

		memset (&there, 0, sizeof there);
		lrg_entity3d_get_world_position (lrg_component_get_entity (component), at);
		at[1] += 0.5f;
		if (air != NULL)
			lrg_air_flow_sample (lrg_air_flow_component_get_flow (air), at, &there);
		set_vector (self->wind, "velocity", (gfloat) there.velocity[0], (gfloat) there.velocity[1], (gfloat) there.velocity[2]);
	}
	lrg_particle_system_update (self->system, dt);
}

/* ==========================================================================
 * How it looks
 * ========================================================================== */

static gboolean
lrg_tire_smoke_component_prewarm (LrgPrewarmable *prewarmable)
{
	return _lrg_smoke_draw_prewarm (LRG_TIRE_SMOKE_COMPONENT (prewarmable)->draw);
}

static void
lrg_tire_smoke_component_prewarmable_init (LrgPrewarmableInterface *iface)
{
	iface->prewarm = lrg_tire_smoke_component_prewarm;
}

/* The radius of a puff: it grows fast at first and then slower, as what mixes with the air
 * around it does. */
static gfloat
get_radius (const LrgParticle *particle)
{
	return particle->start_size * (FIRST + GROWS * powf (MAX (particle->age, 0.0f), 0.7f));
}

static void
thin_out (const LrgParticle *particle,
          gpointer           user_data)
{
	LrgTireSmokeComponent *self = user_data;
	const gfloat           left = particle->max_life > 0.0f ? 1.0f - particle->age / particle->max_life : 0.0f;
	const gfloat           radius = get_radius (particle);
	SmokePuff              puff;

	memset (&puff, 0, sizeof puff);
	puff.place[0] = particle->position_x;
	puff.place[1] = particle->position_y;
	puff.place[2] = particle->position_z;
	puff.radius = radius;
	/* the same smoke in a larger ball lets more light through; and it falls out of sight */
	puff.thick = self->density * 0.85f * powf (FIRST / radius, 1.0f) * sound_ease (left / 0.6f) * sound_ease (particle->age / 0.05f + 0.25f);
	puff.seed = 64.0f * particle->random + 0.35f * particle->age;
	_lrg_smoke_draw_add (self->draw, &puff);
}

static void
lrg_tire_smoke_component_collect_render (LrgComponent  *component,
                                         LrgRenderList *list)
{
	LrgTireSmokeComponent *self = LRG_TIRE_SMOKE_COMPONENT (component);

	if (!(self->density > 0.0f) || lrg_particle_system_get_active_count (self->system) == 0)
		return;
	_lrg_smoke_draw_begin (self->draw);
	lrg_particle_system_foreach_active (self->system, thin_out, self);
	_lrg_smoke_draw_collect (self->draw, component, list, self->reach);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_tire_smoke_component_world_exited (LrgComponent *component,
                                       LrgWorld3D   *world)
{
	LrgTireSmokeComponent *self = LRG_TIRE_SMOKE_COMPONENT (component);

	(void) world;
	forget (self);
	lrg_particle_system_clear (self->system);
	g_weak_ref_set (&self->air, NULL);
	self->wait = 0;
}

static void
lrg_tire_smoke_component_finalize (GObject *object)
{
	LrgTireSmokeComponent *self = LRG_TIRE_SMOKE_COMPONENT (object);

	g_clear_pointer (&self->draw, _lrg_smoke_draw_free);
	g_clear_object (&self->wind);
	g_clear_object (&self->system);
	g_weak_ref_clear (&self->air);
	G_OBJECT_CLASS (lrg_tire_smoke_component_parent_class)->finalize (object);
}

static void
lrg_tire_smoke_component_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgTireSmokeComponent *self = LRG_TIRE_SMOKE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_DENSITY:
		g_value_set_float (value, self->density);
		break;
	case PROP_MAX_PUFFS:
		g_value_set_uint (value, self->max_puffs);
		break;
	case PROP_DISTANCE:
		g_value_set_float (value, self->reach);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_tire_smoke_component_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgTireSmokeComponent *self = LRG_TIRE_SMOKE_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_DENSITY:
		self->density = g_value_get_float (value);
		break;
	case PROP_MAX_PUFFS:
		if (g_value_get_uint (value) == self->max_puffs)
			break;
		self->max_puffs = g_value_get_uint (value);
		make_system (self);
		break;
	case PROP_DISTANCE:
		self->reach = g_value_get_float (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_tire_smoke_component_class_init (LrgTireSmokeComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_tire_smoke_component_finalize;
	object_class->get_property = lrg_tire_smoke_component_get_property;
	object_class->set_property = lrg_tire_smoke_component_set_property;
	component_class->fixed_update = lrg_tire_smoke_component_fixed_update;
	component_class->collect_render = lrg_tire_smoke_component_collect_render;
	component_class->world_exited = lrg_tire_smoke_component_world_exited;

	/**
	 * LrgTireSmokeComponent:density:
	 *
	 * How thick the smoke is: 1 is a common tire on asphalt, 0 draws none.
	 *
	 * Since: 0.46
	 */
	properties[PROP_DENSITY] = g_param_spec_float ("density", NULL, "How thick the smoke is, 1: as of a common tire", 0.0f, 10.0f, 1.0f, rw);
	/**
	 * LrgTireSmokeComponent:max-puffs:
	 *
	 * The most puffs that all wheels have together. When there are as many no new ones
	 * come. Setting it takes away what is there, and gives
	 * lrg_tire_smoke_component_get_system() a new system.
	 *
	 * Since: 0.46
	 */
	properties[PROP_MAX_PUFFS] = g_param_spec_uint ("max-puffs", NULL, "The most puffs that all wheels have together", 16, 10000, 600, rw);
	/**
	 * LrgTireSmokeComponent:distance:
	 *
	 * m from the eye from which on it is not drawn.
	 *
	 * Since: 0.46
	 */
	properties[PROP_DISTANCE] = g_param_spec_float ("distance", NULL, "Metres from the eye at which it is gone", 1.0f, 10000.0f, 300.0f, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_tire_smoke_component_init (LrgTireSmokeComponent *self)
{
	self->density = 1.0f;
	self->max_puffs = 600;
	self->reach = 300.0f;
	self->draw = _lrg_smoke_draw_new ();
	g_weak_ref_init (&self->air, NULL);
	make_system (self);
	lrg_prewarm_track (LRG_PREWARMABLE (self));
}

LrgTireSmokeComponent *
lrg_tire_smoke_component_new (void)
{
	return g_object_new (LRG_TYPE_TIRE_SMOKE_COMPONENT, NULL);
}

LrgParticleSystem *
lrg_tire_smoke_component_get_system (LrgTireSmokeComponent *self)
{
	g_return_val_if_fail (LRG_IS_TIRE_SMOKE_COMPONENT (self), NULL);

	return self->system;
}

gfloat
lrg_tire_smoke_component_get_heat (LrgTireSmokeComponent *self,
                                   guint                  axle,
                                   guint                  side)
{
	g_return_val_if_fail (LRG_IS_TIRE_SMOKE_COMPONENT (self), 0.0f);

	return axle < LRG_MOTOR_VEHICLE_AXLES && side < SIDES ? self->heat[axle][side] : 0.0f;
}
