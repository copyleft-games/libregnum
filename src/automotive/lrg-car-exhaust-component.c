/* lrg-car-exhaust-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * In each step it asks the engine what it burnt, gives that to the room that the pipe is in
 * and lets puffs go.  A puff keeps the colour that it had when it left: it is in the start
 * colour of its particle, as how dark, how blue, how white and how thick.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-flow-component-private.h"
#include "../air/lrg-air-gas.h"
#include "../air/lrg-air-layers.h"
#include "../core/lrg-prewarm.h"
#include "../core/lrg-prewarmable.h"
#include "../particles/lrg-particle-asset.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-car-exhaust-component.h"
#include "lrg-car-wear.h"
#include "lrg-cooling.h"
#include "lrg-smoke-draw-private.h"
#include "lrg-vehicle-part-private.h"
#include "lrg-vehicle-sound-private.h"
#include "lrg-vehicle-systems.h"

#define KELVIN  273.15
#define RATE    24.0f           /* puffs a second when it stands */
#define MOST    110.0f          /* and when it is fast */
#define APART   0.13f           /* m between them */
#define CATCHES 2.0f            /* 1/s: how fast a puff goes with the air */
#define GROWS   0.42f           /* m in the first second */
#define FAINT   0.04f           /* less than this is not seen */

struct _LrgCarExhaustComponent
{
	LrgComponent       parent_instance;

	gfloat             density;
	gfloat             share;
	gfloat             radius;
	gfloat             reach;
	gboolean           treated;

	LrgCarExhaust      now;
	gboolean           running;
	LrgParticleSystem *system;
	LrgParticleModule *wind;
	LrgParticleModule *color;
	LrgParticleModule *size;
	gfloat             due;                /* parts of a puff */
	gfloat             was[3];
	gboolean           stood;
	gboolean           seeded;
	GWeakRef           air;
	guint              wait;
	SmokeDraw         *draw;
};

static void lrg_car_exhaust_component_prewarmable_init (LrgPrewarmableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCarExhaustComponent, lrg_car_exhaust_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE, lrg_car_exhaust_component_prewarmable_init))

enum
{
	PROP_0,
	PROP_DENSITY,
	PROP_SHARE,
	PROP_RADIUS,
	PROP_TREATED,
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
make_system (LrgCarExhaustComponent *self)
{
	g_autoptr(LrgParticleModule) shape = lrg_particle_module_new ("shape");
	g_autoptr(LrgParticleModule) speed = lrg_particle_module_new ("velocity");
	g_autoptr(LrgParticleModule) life = lrg_particle_module_new ("lifetime");
	g_autoptr(LrgParticleModule) rises = lrg_particle_module_new ("gravity");
	g_autoptr(LrgParticleModule) swirls = lrg_particle_module_new ("turbulence");

	self->system = lrg_particle_system_new (320);
	self->wind = lrg_particle_module_new ("wind");
	self->color = lrg_particle_module_new ("color");
	self->size = lrg_particle_module_new ("size");
	g_object_set (shape, "radius", 0.01f, NULL);
	set_range (speed, "speed", 0.0f, 0.25f);
	set_range (life, "lifetime", 0.9f, 2.2f);
	/* it is warm */
	set_vector (rises, "gravity", 0.0f, 0.5f, 0.0f);
	g_object_set (swirls, "amplitude", 0.8f, "frequency", 1.1f, "scroll-speed", 0.4f, "octaves", 2u, NULL);
	set_vector (self->wind, "velocity", 0.0f, 0.0f, 0.0f);
	g_object_set (self->wind, "strength", CATCHES, NULL);
	lrg_particle_system_add_module (self->system, shape);
	lrg_particle_system_add_module (self->system, speed);
	lrg_particle_system_add_module (self->system, life);
	lrg_particle_system_add_module (self->system, self->size);
	lrg_particle_system_add_module (self->system, self->color);
	lrg_particle_system_add_module (self->system, rises);
	lrg_particle_system_add_module (self->system, swirls);
	lrg_particle_system_add_module (self->system, self->wind);
	lrg_particle_system_play (self->system);
}

/* ==========================================================================
 * What comes out
 * ========================================================================== */

/* What the engine of the car at @car does. FALSE when nothing burns. */
static gboolean
ask_engine (LrgCarExhaustComponent *self,
            LrgEntity3D            *car,
            LrgMotorVehicle        *vehicle,
            const LrgAirSample     *there,
            LrgCarExhaustInput     *in)
{
	LrgMotorVehicleComponent *is = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (car, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	LrgCombustion            *engine = lrg_motor_vehicle_get_engine (vehicle);
	LrgCombustionOutput       burns;
	LrgMotorVehicleSpec       spec;
	LrgCarReading             reading;
	GObject                  *wear, *cooling;

	if (engine == NULL)
		return FALSE;
	lrg_motor_vehicle_get_spec (vehicle, &spec);
	if (spec.power == LRG_MOTOR_POWER_ELECTRIC || !lrg_combustion_is_running (engine) || !lrg_motor_vehicle_component_read_car (is, &reading))
		return FALSE;
	lrg_combustion_read (engine, &burns);
	memset (in, 0, sizeof *in);
	in->diesel = spec.engine.kind == LRG_COMBUSTION_KIND_DIESEL;
	in->treated = self->treated;
	in->fuel = burns.fuel_rate;
	in->heat = burns.heat_exhaust;
	in->load = burns.load;
	in->coolant = reading.coolant;
	in->outside = reading.outside_temperature;
	in->humidity = reading.outside_humidity;
	if (there != NULL)
	{
		/* that of the room counts, with the water that is in it */
		const gdouble kelvin = (gdouble) there->temperature;
		const gdouble most = 611.2 * exp (17.62 * (kelvin - KELVIN) / (243.12 + kelvin - KELVIN));

		in->outside = kelvin - KELVIN;
		in->humidity = (gdouble) there->content[LRG_AIR_WATER_VAPOUR] * 461.5 * kelvin / MAX (most, 1.0);
	}
	wear = lrg_motor_vehicle_component_get_system (is, LRG_VEHICLE_SYSTEM_WEAR);
	if (wear != NULL)
		in->worn = 1.0 - lrg_car_wear_get_condition (LRG_CAR_WEAR (wear), LRG_CAR_WEAR_PART_ENGINE, 0);
	cooling = lrg_motor_vehicle_component_get_system (is, LRG_VEHICLE_SYSTEM_COOLING);
	if (cooling != NULL)
	{
		LrgCoolingOutput cools;

		lrg_cooling_read (LRG_COOLING (cooling), &cools);
		in->coolant_burnt = cools.burns;
	}
	return TRUE;
}

static void
take_share (LrgCarExhaust *of,
            gdouble        share)
{
	of->flow *= share;
	of->oxygen *= share;
	of->carbon_dioxide *= share;
	of->carbon_monoxide *= share;
	of->water *= share;
	of->soot *= share;
	of->heat *= share;
}

/* Into the room.  What the engine took is taken from the same one: most cars have both ends
 * in the same air. */
static void
give_to_room (LrgAirFlow          *flow,
              const LrgAirSample  *there,
              gdouble              height,
              const LrgCarExhaust *out,
              gdouble              seconds)
{
	const struct
	{
		LrgAirSpecies what;
		gdouble       rate;
	} gives[] = {
		{ LRG_AIR_OXYGEN, -out->oxygen },
		{ LRG_AIR_CARBON_DIOXIDE, out->carbon_dioxide },
		{ LRG_AIR_CARBON_MONOXIDE, out->carbon_monoxide },
		{ LRG_AIR_WATER_VAPOUR, out->water },
		{ LRG_AIR_SOOT, out->soot }
	};
	LrgAirLayers *layers = lrg_air_flow_get_layers (flow);
	LrgAirGas    *gas = lrg_air_flow_get_gas (flow);
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (gives); i++)
	{
		const gdouble mass = gives[i].rate * seconds;

		/* its warmth comes by itself below */
		if (layers != NULL)
			(void) lrg_air_layers_release (layers, there->room, height, gives[i].what, mass, (gdouble) there->temperature);
		else
			(void) lrg_air_gas_release (gas, there->room, gives[i].what, mass, (gdouble) there->temperature);
	}
	if (layers != NULL)
		lrg_air_layers_heat (layers, there->room, height, out->heat * seconds);
	else
		lrg_air_gas_heat (gas, there->room, out->heat * seconds);
}

static void
let_go (LrgCarExhaustComponent *self,
        const gfloat           *at,
        const gfloat           *ahead,
        gfloat                  dt)
{
	const LrgCarExhaust *now = &self->now;
	const gfloat         thick = (gfloat) MAX (0.6 * now->vapour, MAX (now->dark, 0.5 * now->blue));
	gfloat               goes[3], from[3], out, large, left, speed = 0.0f;
	guint                k;
	GrlColor             color;

	for (k = 0; k < 3; k++)
	{
		goes[k] = self->stood ? (at[k] - self->was[k]) / dt : 0.0f;
		/* put somewhere else */
		if (!(fabsf (goes[k]) < 200.0f))
			goes[k] = 0.0f;
		speed += goes[k] * goes[k];
	}
	speed = sqrtf (speed);
	if (!(thick > FAINT))
	{
		self->due = 0.0f;
		return;
	}
	/* m/s in the pipe, of gas of 101 kPa; outside it is soon slower */
	out = (gfloat) (now->flow * 287.0 * (now->temperature + KELVIN) / 101325.0) / (G_PI * self->radius * self->radius);
	out = 0.4f * MIN (out, 25.0f);
	for (k = 0; k < 3; k++)
		/* the wake of the car drags it along */
		goes[k] = 0.45f * goes[k] - out * ahead[k];
	color.r = (guint8) (255.0 * MIN (now->dark / (gdouble) thick, 1.0) + 0.5);
	color.g = (guint8) (255.0 * now->blue + 0.5);
	color.b = (guint8) (255.0 * now->vapour + 0.5);
	color.a = (guint8) (255.0f * thick + 0.5f);
	g_object_set (self->color, "color", &color, NULL);
	/* what a fast car leaves is mixed with the air behind it at once */
	large = 1.0f + 0.07f * MIN (speed, 30.0f);
	set_range (self->size, "size", 0.8f * large, 1.25f * large);
	self->due += dt * CLAMP ((speed + out) / APART, RATE, MOST);
	left = self->due;
	while (self->due >= 1.0f)
	{
		self->due -= 1.0f;
		/* along the way of this step, or they would lie in heaps */
		for (k = 0; k < 3; k++)
			from[k] = at[k] - (self->stood && speed > 0.0f ? (at[k] - self->was[k]) * MIN (self->due / left, 1.0f) : 0.0f);
		(void) lrg_particle_system_spawn (self->system, from, goes, 1);
	}
}

static void
lrg_car_exhaust_component_fixed_update (LrgComponent *component,
                                        gfloat        dt)
{
	LrgCarExhaustComponent *self = LRG_CAR_EXHAUST_COMPONENT (component);
	LrgEntity3D            *entity = lrg_component_get_entity (component);
	LrgWorld3D             *world = lrg_component_get_world3d (component);
	LrgEntity3D            *car = NULL;
	LrgMotorVehicle        *vehicle = _lrg_vehicle_part_find (component, &car);
	LrgAirFlowComponent    *air;
	LrgAirFlow             *flow = NULL;
	LrgAirSample            there;
	LrgCarExhaustInput      in;
	gfloat                  matrix[16], at[3], ahead[3], long_is;
	gboolean                known = FALSE;
	guint                   k;

	memset (&self->now, 0, sizeof self->now);
	self->running = FALSE;
	if (!(dt > 0.0f) || entity == NULL || world == NULL)
		return;
	memset (&there, 0, sizeof there);
	lrg_entity3d_get_world_matrix (entity, matrix);
	lrg_entity3d_get_world_position (entity, at);
	long_is = sqrtf (matrix[0] * matrix[0] + matrix[1] * matrix[1] + matrix[2] * matrix[2]);
	for (k = 0; k < 3; k++)
		ahead[k] = long_is > 1e-6f ? matrix[k] / long_is : (k == 0 ? 1.0f : 0.0f);
	air = _lrg_air_flow_component_seek (&self->air, &self->wait, world);
	if (air != NULL)
		flow = lrg_air_flow_component_get_flow (air);
	if (flow != NULL)
		known = lrg_air_flow_sample (flow, at, &there);
	if (vehicle != NULL && ask_engine (self, car, vehicle, known ? &there : NULL, &in))
	{
		if (!self->seeded)
			lrg_particle_system_set_seed (self->system, _lrg_vehicle_part_get_seed (car, 7));
		self->seeded = TRUE;
		self->running = TRUE;
		lrg_car_exhaust_find (&in, &self->now);
		take_share (&self->now, (gdouble) self->share);
		if (known && !there.outside && there.room > 0)
			give_to_room (flow, &there, (gdouble) at[1], &self->now, (gdouble) dt);
		let_go (self, at, ahead, dt);
	}
	else
		self->due = 0.0f;
	memcpy (self->was, at, sizeof self->was);
	self->stood = TRUE;
	if (lrg_particle_system_get_active_count (self->system) == 0)
		return;
	set_vector (self->wind, "velocity", there.velocity[0], there.velocity[1], there.velocity[2]);
	lrg_particle_system_update (self->system, dt);
}

/* ==========================================================================
 * How it looks
 * ========================================================================== */

static void
thin_out (const LrgParticle *particle,
          gpointer           user_data)
{
	LrgCarExhaustComponent *self = user_data;
	const gfloat            left = particle->max_life > 0.0f ? 1.0f - particle->age / particle->max_life : 0.0f;
	const gfloat            first = 1.6f * self->radius;
	const gfloat            thick = particle->start_color_a;
	SmokePuff               puff;

	memset (&puff, 0, sizeof puff);
	puff.place[0] = particle->position_x;
	puff.place[1] = particle->position_y;
	puff.place[2] = particle->position_z;
	puff.radius = particle->start_size * (first + GROWS * powf (MAX (particle->age, 0.0f), 0.75f));
	/* drops dry up in the air, and all of it gets thinner */
	puff.thick = self->density * 0.9f * thick * powf (0.16f / MAX (puff.radius, 0.16f), 1.1f) * sound_ease (left / 0.7f) * sound_ease (particle->age / 0.06f + 0.3f);
	puff.seed = 64.0f * particle->random + 0.5f * particle->age;
	/* oil is drops as well */
	puff.dark = CLAMP (particle->start_color_r - MAX (particle->start_color_b, 0.4f * particle->start_color_g), -1.0f, 1.0f);
	puff.blue = CLAMP (particle->start_color_g, 0.0f, 1.0f);
	_lrg_smoke_draw_add (self->draw, &puff);
}

static void
lrg_car_exhaust_component_collect_render (LrgComponent  *component,
                                          LrgRenderList *list)
{
	LrgCarExhaustComponent *self = LRG_CAR_EXHAUST_COMPONENT (component);

	if (!(self->density > 0.0f) || lrg_particle_system_get_active_count (self->system) == 0)
		return;
	_lrg_smoke_draw_begin (self->draw);
	lrg_particle_system_foreach_active (self->system, thin_out, self);
	_lrg_smoke_draw_collect (self->draw, component, list, self->reach);
}

static gboolean
lrg_car_exhaust_component_prewarm (LrgPrewarmable *prewarmable)
{
	return _lrg_smoke_draw_prewarm (LRG_CAR_EXHAUST_COMPONENT (prewarmable)->draw);
}

static void
lrg_car_exhaust_component_prewarmable_init (LrgPrewarmableInterface *iface)
{
	iface->prewarm = lrg_car_exhaust_component_prewarm;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_car_exhaust_component_world_exited (LrgComponent *component,
                                        LrgWorld3D   *world)
{
	LrgCarExhaustComponent *self = LRG_CAR_EXHAUST_COMPONENT (component);

	(void) world;
	memset (&self->now, 0, sizeof self->now);
	self->running = self->stood = FALSE;
	self->due = 0.0f;
	lrg_particle_system_clear (self->system);
	g_weak_ref_set (&self->air, NULL);
	self->wait = 0;
}

static void
lrg_car_exhaust_component_finalize (GObject *object)
{
	LrgCarExhaustComponent *self = LRG_CAR_EXHAUST_COMPONENT (object);

	g_clear_pointer (&self->draw, _lrg_smoke_draw_free);
	g_clear_object (&self->wind);
	g_clear_object (&self->color);
	g_clear_object (&self->size);
	g_clear_object (&self->system);
	g_weak_ref_clear (&self->air);
	G_OBJECT_CLASS (lrg_car_exhaust_component_parent_class)->finalize (object);
}

static void
lrg_car_exhaust_component_get_property (GObject    *object,
                                        guint       prop_id,
                                        GValue     *value,
                                        GParamSpec *pspec)
{
	LrgCarExhaustComponent *self = LRG_CAR_EXHAUST_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_DENSITY:
		g_value_set_float (value, self->density);
		break;
	case PROP_SHARE:
		g_value_set_float (value, self->share);
		break;
	case PROP_RADIUS:
		g_value_set_float (value, self->radius);
		break;
	case PROP_TREATED:
		g_value_set_boolean (value, self->treated);
		break;
	case PROP_DISTANCE:
		g_value_set_float (value, self->reach);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_car_exhaust_component_set_property (GObject      *object,
                                        guint         prop_id,
                                        const GValue *value,
                                        GParamSpec   *pspec)
{
	LrgCarExhaustComponent *self = LRG_CAR_EXHAUST_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_DENSITY:
		self->density = g_value_get_float (value);
		break;
	case PROP_SHARE:
		self->share = g_value_get_float (value);
		break;
	case PROP_RADIUS:
		self->radius = g_value_get_float (value);
		break;
	case PROP_TREATED:
		self->treated = g_value_get_boolean (value);
		break;
	case PROP_DISTANCE:
		self->reach = g_value_get_float (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_car_exhaust_component_class_init (LrgCarExhaustComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_car_exhaust_component_finalize;
	object_class->get_property = lrg_car_exhaust_component_get_property;
	object_class->set_property = lrg_car_exhaust_component_set_property;
	component_class->fixed_update = lrg_car_exhaust_component_fixed_update;
	component_class->collect_render = lrg_car_exhaust_component_collect_render;
	component_class->world_exited = lrg_car_exhaust_component_world_exited;

	/**
	 * LrgCarExhaustComponent:density:
	 *
	 * How thick it looks; 0 draws nothing. What goes into the air stays the same.
	 *
	 * Since: 0.48
	 */
	properties[PROP_DENSITY] = g_param_spec_float ("density", NULL, "How thick it looks, 0 draws nothing", 0.0f, 10.0f, 1.0f, rw);
	/**
	 * LrgCarExhaustComponent:share:
	 *
	 * How much of what the engine burns leaves by this pipe: 0.5 for each of two.
	 *
	 * Since: 0.48
	 */
	properties[PROP_SHARE] = g_param_spec_float ("share", NULL, "How much of all leaves by this pipe", 0.0f, 1.0f, 1.0f, rw);
	/**
	 * LrgCarExhaustComponent:radius:
	 *
	 * m, of the pipe.
	 *
	 * Since: 0.48
	 */
	properties[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "Metres, of the pipe", 0.005f, 1.0f, 0.027f, rw);
	/**
	 * LrgCarExhaustComponent:treated:
	 *
	 * Whether the car has a catalyst, and with a diesel engine a filter for soot. An old
	 * one without gives much more carbon monoxide, and black smoke when it has to work.
	 *
	 * Since: 0.48
	 */
	properties[PROP_TREATED] = g_param_spec_boolean ("treated", NULL, "Whether it has a catalyst and a filter", TRUE, rw);
	/**
	 * LrgCarExhaustComponent:distance:
	 *
	 * m from the eye from which on it is not drawn.
	 *
	 * Since: 0.48
	 */
	properties[PROP_DISTANCE] = g_param_spec_float ("distance", NULL, "Metres from the eye at which it is gone", 1.0f, 10000.0f, 120.0f, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_car_exhaust_component_init (LrgCarExhaustComponent *self)
{
	self->density = 1.0f;
	self->share = 1.0f;
	self->radius = 0.027f;
	self->reach = 120.0f;
	self->treated = TRUE;
	self->draw = _lrg_smoke_draw_new ();
	g_weak_ref_init (&self->air, NULL);
	make_system (self);
	lrg_prewarm_track (LRG_PREWARMABLE (self));
}

LrgCarExhaustComponent *
lrg_car_exhaust_component_new (void)
{
	return g_object_new (LRG_TYPE_CAR_EXHAUST_COMPONENT, NULL);
}

gboolean
lrg_car_exhaust_component_read (LrgCarExhaustComponent *self,
                                LrgCarExhaust          *out)
{
	g_return_val_if_fail (LRG_IS_CAR_EXHAUST_COMPONENT (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	*out = self->now;
	return self->running;
}

LrgParticleSystem *
lrg_car_exhaust_component_get_system (LrgCarExhaustComponent *self)
{
	g_return_val_if_fail (LRG_IS_CAR_EXHAUST_COMPONENT (self), NULL);

	return self->system;
}
