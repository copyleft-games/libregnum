/* lrg-change-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgChangeComponent.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-flow-component.h"
#include "../liquid/lrg-liquid.h"
#include "../lrg-log.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-change-component.h"
#include "lrg-make-level-private.h"
#include "lrg-substance-parts.h"
#include "lrg-weight-component.h"
#include "../air/lrg-air-gas-private.h"

struct _LrgChangeComponent
{
	LrgComponent  parent_instance;

	gchar        *path;
	guint         shape;
	gfloat        size;
	guint         cells;
	gfloat        temperature;
	gfloat        film;
	gfloat        emissivity;
	gfloat        vapour;
	gfloat        mixing;
	gfloat        press;
	gfloat        time_scale;
	gboolean      colors;
	gfloat        below_temperature;
	gfloat        below_film;
	gboolean      to_air;
	gfloat        dry_mass;
	gboolean      grows;

	LrgChange    *rule;             /* given, or read from @path */
	gboolean      given;
	LrgChanging  *it;
	gboolean      failed;
	MakeSwitch    power;
	gdouble       told[3];          /* kg/kg of vapour and gas, J/kg: what the air has had of it */
	gdouble       tall;             /* its scale upwards at first; 0: not known yet */
	gboolean      warned;
	gdouble       waits;            /* s that have not been counted yet */
	const gchar  *was;
	gfloat        shown[4];
	gchar        *past;
	gchar        *save_id;
};

static void lrg_change_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgChangeComponent, lrg_change_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_change_component_saveable_init))

enum
{
	PROP_0,
	PROP_RULE_PATH,
	PROP_SHAPE,
	PROP_SIZE,
	PROP_CELLS,
	PROP_TEMPERATURE,
	PROP_FILM,
	PROP_EMISSIVITY,
	PROP_VAPOUR,
	PROP_MIXING,
	PROP_PRESS,
	PROP_TIME_SCALE,
	PROP_COLORS,
	PROP_BELOW_TEMPERATURE,
	PROP_BELOW_FILM,
	PROP_TO_AIR,
	PROP_DRY_MASS,
	PROP_GROWS,
	PROP_SWELL,
	PROP_SURFACE_TEMPERATURE,
	PROP_IS_NOW,
	N_PROPS
};

enum
{
	SIGNAL_BECAME,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

static void
read_past (LrgChangeComponent *self)
{
	g_autoptr(LrgStateBuffer) buffer = NULL;
	g_autoptr(GError)         error = NULL;

	if (self->it == NULL || self->past == NULL)
		return;
	buffer = _lrg_make_from_text (self->past);
	if (!lrg_changing_load_state (self->it, buffer, &error))
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a change was saved otherwise: %s", error->message);
	self->was = lrg_changing_get_name (self->it, -1.0);
	lrg_changing_get_given (self->it, &self->told[0], &self->told[1], &self->told[2], NULL);
	g_clear_pointer (&self->past, g_free);
}

static void
write_past (LrgChangeComponent *self)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	if (self->it == NULL)
		return;
	lrg_changing_save_state (self->it, buffer);
	g_free (self->past);
	self->past = _lrg_make_to_text (buffer);
}

static gboolean
make_it (LrgChangeComponent *self)
{
	g_autoptr(GError) error = NULL;

	if (self->it != NULL)
		return TRUE;
	if (self->failed)
		return FALSE;
	if (self->rule == NULL)
	{
		if (self->path == NULL || *self->path == '\0')
			return FALSE;
		self->rule = lrg_change_new_from_file (self->path, &error);
		if (self->rule == NULL)
		{
			lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "nothing changes: %s", error->message);
			self->failed = TRUE;
			return FALSE;
		}
	}
	self->it = lrg_changing_new (self->rule, (LrgChangingShape) self->shape, self->size, self->cells);
	self->was = lrg_changing_get_name (self->it, -1.0);
	read_past (self);
	return TRUE;
}

static void
show (LrgChangeComponent *self)
{
	LrgComponent *renderer = lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (self)), LRG_TYPE_MESH_RENDERER_COMPONENT);
	gdouble       color[3];
	gfloat        glow[3];
	gfloat        base[3];
	gfloat        loud;
	gfloat        moved;
	const gfloat  t = (gfloat) lrg_changing_get_temperature (self->it, 0.0);
	guint         k;

	if (renderer == NULL)
		return;
	lrg_changing_get_color (self->it, 0.0, color);
	for (k = 0; k < 3; k++)
		base[k] = (gfloat) color[k];
	moved = fabsf (base[0] - self->shown[0]) + fabsf (base[1] - self->shown[1]) + fabsf (base[2] - self->shown[2]) + (t > 750.0f ? 0.02f : 0.0f) * fabsf (t - self->shown[3]);
	if (moved < 0.004f)
		return;
	for (k = 0; k < 3; k++)
		self->shown[k] = base[k];
	self->shown[3] = t;
	lrg_mesh_renderer_component_set_color (LRG_MESH_RENDERER_COMPONENT (renderer), base[0], base[1], base[2], 1.0f);
	lrg_liquid_get_glow (t, glow);
	loud = MAX (glow[0], MAX (glow[1], glow[2]));
	if (loud > 0.0f)
		for (k = 0; k < 3; k++)
			glow[k] /= loud;
	lrg_mesh_renderer_component_set_emission (LRG_MESH_RENDERER_COMPONENT (renderer), glow[0], glow[1], glow[2], loud);
}

/* What it gives off goes into the room it is in.  What warms it comes from there too,
 * unless its surroundings were said by hand: then it is in an oven of its own. */
static void
tell_air (LrgChangeComponent *self,
          LrgAirFlow         *flow,
          const LrgAirSample *sample)
{
	GObject      *thing = G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self)));
	const gdouble share = make_within (lrg_substance_part_get_setting (thing, "change", "warms-air"), 0.0, 1e3);
	const gdouble surface = lrg_changing_get_temperature (self->it, 0.0);
	gdouble       species[LRG_AIR_N_SPECIES] = { 0.0 };
	gdouble       now[3];
	gdouble       joules;
	gdouble       kg = self->dry_mass;
	guint         k;

	lrg_changing_get_given (self->it, &now[0], &now[1], &now[2], NULL);
	if (kg <= 0.0)
	{
		/* what it weighs is with the water that was in it at first */
		LrgComponent *weight = lrg_entity3d_get_component (LRG_ENTITY3D (thing), LRG_TYPE_WEIGHT_COMPONENT);
		LrgMass       mass;

		if (weight != NULL && lrg_weight_component_get_weight (LRG_WEIGHT_COMPONENT (weight)) != NULL &&
		    lrg_weight_get_mass (lrg_weight_component_get_weight (LRG_WEIGHT_COMPONENT (weight)), &mass))
			kg = mass.mass / (now[0] + now[1] + lrg_changing_get_mass (self->it));
	}
	if (kg <= 0.0)
	{
		if (!self->warned)
			lrg_message (LRG_LOG_DOMAIN_WORLD3D, "change3d gives to the air, but nobody says how much there is of it: dry-mass, or a weight3d beside it");
		self->warned = TRUE;
	}
	else
	{
		species[LRG_AIR_WATER_VAPOUR] = kg * share * (now[0] - self->told[0]);
		species[LRG_AIR_CARBON_DIOXIDE] = kg * share * (now[1] - self->told[1]);
		/* The book of heat is without the warmth water took along; vapour brings into the
		 * air what it has at that temperature. */
		joules = self->temperature > 0.0f ? 0.0 : -kg * share * (now[2] - self->told[2] + (now[0] - self->told[0]) * 4186.0 * surface);
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
			if (species[k] != 0.0)
				joules += species[k] * _lrg_air_species_energy (k, surface);
		_lrg_air_gas_exchange (lrg_air_flow_get_gas (flow), sample->room, (gdouble) NAN, species, joules);
	}
	memcpy (self->told, now, sizeof now);
}

/* It grows upwards by as much as it has risen. */
static void
grow (LrgChangeComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat       scale[3];

	lrg_entity3d_get_scale (entity, scale);
	if (self->tall <= 0.0)
		self->tall = scale[1];
	scale[1] = (gfloat) (self->tall * lrg_changing_get_swell (self->it, -1.0));
	lrg_entity3d_set_scale (entity, scale);
}

static void
lrg_change_component_fixed_update (LrgComponent *component,
                                   gfloat        delta)
{
	LrgChangeComponent *self = LRG_CHANGE_COMPONENT (component);
	LrgEntity3D        *entity = lrg_component_get_entity (component);
	LrgChangeAround     around;
	LrgAirFlow         *flow = NULL;
	LrgAirSample        sample;
	gboolean            known = FALSE;
	const gchar        *now;

	if (entity == NULL)
		return;
	_lrg_make_switch_changed (&self->power, G_OBJECT (entity), "change");
	if (!self->power.on || !make_it (self))
		return;
	/* ten times a second is enough for what is not quenched */
	self->waits += delta * self->time_scale * self->power.factor;
	if (self->waits <= 0.0 || (self->waits < 0.1 && self->film < 200.0f && self->time_scale >= 1.0f))
		return;
	lrg_change_around_init (&around);
	around.temperature = self->temperature > 0.0f ? self->temperature : 293.15;
	around.film = self->film;
	around.emissivity = self->emissivity;
	around.vapour = self->vapour;
	around.mixing = self->mixing;
	around.press = self->press;
	if (self->temperature <= 0.0f || self->to_air)
	{
		LrgWorld3D          *world = lrg_entity3d_get_world (entity);
		LrgAirFlowComponent *air = world != NULL ? lrg_air_flow_component_find (world) : NULL;
		gfloat               at[3];

		flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;

		lrg_entity3d_get_world_position (entity, at);
		known = flow != NULL && lrg_air_flow_sample (flow, at, &sample);
		if (known && sample.temperature > 0.0f && self->temperature <= 0.0f)
		{
			around.temperature = sample.temperature;
			/* as damp as that air is: 461.5 J/(kg K) */
			if (self->vapour >= 0.0f)
				around.vapour = sample.content[LRG_AIR_WATER_VAPOUR] * 461.5 * sample.temperature;
			around.pressure = sample.pressure > 0.0f ? sample.pressure : around.pressure;
		}
	}
	if (self->below_temperature > 0.0f)
	{
		LrgChangeAround below = around;

		below.temperature = self->below_temperature;
		below.film = self->below_film;
		below.emissivity = 0.0;
		lrg_changing_set_below (self->it, &below);
	}
	else
		lrg_changing_set_below (self->it, NULL);
	lrg_changing_step (self->it, &around, self->waits);
	if (self->to_air && known)
		tell_air (self, flow, &sample);
	if (self->grows)
		grow (self);
	self->waits = 0.0;
	now = lrg_changing_get_name (self->it, -1.0);
	if (now != self->was)
	{
		self->was = now;
		g_signal_emit (self, signals[SIGNAL_BECAME], 0, now);
	}
	/* whoever was told may have begun it anew */
	if (self->colors && self->it != NULL)
		show (self);
}

LrgChangeComponent *
lrg_change_component_new (LrgChange *change)
{
	LrgChangeComponent *self = g_object_new (LRG_TYPE_CHANGE_COMPONENT, NULL);

	g_set_object (&self->rule, change);
	self->given = change != NULL;
	return self;
}

LrgChanging *
lrg_change_component_get_changing (LrgChangeComponent *self)
{
	g_return_val_if_fail (LRG_IS_CHANGE_COMPONENT (self), NULL);
	make_it (self);
	return self->it;
}

void
lrg_change_component_restart (LrgChangeComponent *self)
{
	g_return_if_fail (LRG_IS_CHANGE_COMPONENT (self));
	g_clear_object (&self->it);
	if (!self->given)
		g_clear_object (&self->rule);
	g_clear_pointer (&self->past, g_free);
	self->failed = FALSE;
	self->waits = 0.0;
	self->shown[0] = -1.0f;
	memset (self->told, 0, sizeof self->told);
}

static const gchar *
lrg_change_component_get_save_id (LrgSaveable *saveable)
{
	LrgChangeComponent *self = (LrgChangeComponent *) saveable;

	return _lrg_make_save_id (LRG_COMPONENT (saveable), "change", &self->save_id);
}

static gboolean
lrg_change_component_save (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	LrgChangeComponent *self = (LrgChangeComponent *) saveable;

	(void) error;
	write_past (self);
	if (self->past != NULL)
		lrg_save_context_write_string (context, "past", self->past);
	/* its entity is as high now as it has risen: saved with that, it would rise twice */
	if (self->tall > 0.0)
		lrg_save_context_write_double (context, "tall", self->tall);
	return TRUE;
}

static gboolean
lrg_change_component_load (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	LrgChangeComponent *self = (LrgChangeComponent *) saveable;
	LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));
	const gchar        *past = lrg_save_context_read_string (context, "past", NULL);
	const gdouble       tall = lrg_save_context_read_double (context, "tall", 0.0);

	(void) error;
	if (isfinite (tall) && tall > 0.0)
		self->tall = tall;
	if (past == NULL)
	{
		/* nothing had happened to it yet, and what has since is undone */
		lrg_change_component_restart (self);
		if (self->grows && self->tall > 0.0 && entity != NULL)
		{
			gfloat scale[3];

			lrg_entity3d_get_scale (entity, scale);
			scale[1] = (gfloat) self->tall;
			lrg_entity3d_set_scale (entity, scale);
		}
		return TRUE;
	}
	g_set_str (&self->past, past);
	read_past (self);
	return TRUE;
}

static void
lrg_change_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_change_component_get_save_id;
	iface->save = lrg_change_component_save;
	iface->load = lrg_change_component_load;
}

static void
lrg_change_component_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgChangeComponent *self = LRG_CHANGE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_RULE_PATH: g_value_set_string (value, self->path); break;
	case PROP_SHAPE: g_value_set_uint (value, self->shape); break;
	case PROP_SIZE: g_value_set_float (value, self->size); break;
	case PROP_CELLS: g_value_set_uint (value, self->cells); break;
	case PROP_TEMPERATURE: g_value_set_float (value, self->temperature); break;
	case PROP_FILM: g_value_set_float (value, self->film); break;
	case PROP_EMISSIVITY: g_value_set_float (value, self->emissivity); break;
	case PROP_VAPOUR: g_value_set_float (value, self->vapour); break;
	case PROP_MIXING: g_value_set_float (value, self->mixing); break;
	case PROP_PRESS: g_value_set_float (value, self->press); break;
	case PROP_TIME_SCALE: g_value_set_float (value, self->time_scale); break;
	case PROP_COLORS: g_value_set_boolean (value, self->colors); break;
	case PROP_BELOW_TEMPERATURE: g_value_set_float (value, self->below_temperature); break;
	case PROP_BELOW_FILM: g_value_set_float (value, self->below_film); break;
	case PROP_TO_AIR: g_value_set_boolean (value, self->to_air); break;
	case PROP_DRY_MASS: g_value_set_float (value, self->dry_mass); break;
	case PROP_GROWS: g_value_set_boolean (value, self->grows); break;
	case PROP_SWELL: g_value_set_float (value, self->it != NULL ? (gfloat) lrg_changing_get_swell (self->it, -1.0) : 1.0f); break;
	case PROP_SURFACE_TEMPERATURE: g_value_set_float (value, self->it != NULL ? (gfloat) lrg_changing_get_temperature (self->it, 0.0) : 0.0f); break;
	case PROP_IS_NOW: g_value_set_string (value, self->it != NULL ? lrg_changing_get_name (self->it, -1.0) : NULL); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_change_component_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgChangeComponent *self = LRG_CHANGE_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_RULE_PATH: g_free (self->path); self->path = g_value_dup_string (value); break;
	case PROP_SHAPE: self->shape = g_value_get_uint (value); break;
	case PROP_SIZE: self->size = g_value_get_float (value); break;
	case PROP_CELLS: self->cells = g_value_get_uint (value); break;
	case PROP_TEMPERATURE: self->temperature = g_value_get_float (value); break;
	case PROP_FILM: self->film = g_value_get_float (value); break;
	case PROP_EMISSIVITY: self->emissivity = g_value_get_float (value); break;
	case PROP_VAPOUR: self->vapour = g_value_get_float (value); break;
	case PROP_MIXING: self->mixing = g_value_get_float (value); break;
	case PROP_PRESS: self->press = g_value_get_float (value); break;
	case PROP_TIME_SCALE: self->time_scale = g_value_get_float (value); break;
	case PROP_COLORS: self->colors = g_value_get_boolean (value); break;
	case PROP_BELOW_TEMPERATURE: self->below_temperature = g_value_get_float (value); break;
	case PROP_BELOW_FILM: self->below_film = g_value_get_float (value); break;
	case PROP_TO_AIR: self->to_air = g_value_get_boolean (value); break;
	case PROP_DRY_MASS: self->dry_mass = g_value_get_float (value); break;
	case PROP_GROWS: self->grows = g_value_get_boolean (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	if (prop_id == PROP_RULE_PATH)
		self->given = FALSE;
	if (prop_id == PROP_RULE_PATH || prop_id == PROP_SHAPE || prop_id == PROP_SIZE || prop_id == PROP_CELLS)
	{
		/* another thing; what was loaded for it stays until it is made */
		g_autofree gchar *past = g_steal_pointer (&self->past);

		lrg_change_component_restart (self);
		self->past = g_steal_pointer (&past);
	}
}

static void
lrg_change_component_finalize (GObject *object)
{
	LrgChangeComponent *self = LRG_CHANGE_COMPONENT (object);

	g_clear_object (&self->it);
	g_clear_object (&self->rule);
	g_free (self->path);
	g_free (self->past);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_change_component_parent_class)->finalize (object);
}

static void
lrg_change_component_class_init (LrgChangeComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_change_component_finalize;
	object_class->get_property = lrg_change_component_get_property;
	object_class->set_property = lrg_change_component_set_property;
	LRG_COMPONENT_CLASS (klass)->fixed_update = lrg_change_component_fixed_update;

	/**
	 * LrgChangeComponent:rule-path:
	 *
	 * The file of the rule.
	 *
	 * Since: 0.38
	 */
	properties[PROP_RULE_PATH] = g_param_spec_string ("rule-path", NULL, "A .change.yaml", NULL, flags);

	/**
	 * LrgChangeComponent:shape:
	 *
	 * An #LrgChangingShape: 0 a plate, 1 a layer, 2 a bar, 3 a ball.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SHAPE] = g_param_spec_uint ("shape", NULL, "0 plate, 1 layer, 2 bar, 3 ball", 0, 3, 0, flags);

	/**
	 * LrgChangeComponent:size:
	 *
	 * Metres of its thickness or diameter.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SIZE] = g_param_spec_float ("size", NULL, "Metres", 0.000001f, 1000.0f, 0.05f, flags);

	/**
	 * LrgChangeComponent:cells:
	 *
	 * How finely it is cut from its surface to its middle.
	 *
	 * Since: 0.38
	 */
	properties[PROP_CELLS] = g_param_spec_uint ("cells", NULL, "Cells", 1, 64, 8, flags);

	/**
	 * LrgChangeComponent:temperature:
	 *
	 * Kelvin of what is round it; 0 for the air of the level where it is, or 293 K.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "Kelvin round it, 0: the air", 0.0f, 100000.0f, 0.0f, flags);

	/**
	 * LrgChangeComponent:film:
	 *
	 * How well heat gets to it, in W/(m2 K): 10 in air, 25 with a fan, 1000 in oil,
	 * 5000 in water.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FILM] = g_param_spec_float ("film", NULL, "W/(m2 K)", 0.0f, 1e7f, 10.0f, flags);

	/**
	 * LrgChangeComponent:emissivity:
	 *
	 * How well it radiates.
	 *
	 * Since: 0.38
	 */
	properties[PROP_EMISSIVITY] = g_param_spec_float ("emissivity", NULL, "Radiates", 0.0f, 1.0f, 0.9f, flags);

	/**
	 * LrgChangeComponent:vapour:
	 *
	 * Pa of water vapour in the air there; below 0 it is wrapped up.
	 *
	 * Since: 0.38
	 */
	properties[PROP_VAPOUR] = g_param_spec_float ("vapour", NULL, "Pa in the air, below 0: wrapped up", -1.0f, 1e7f, 1170.0f, flags);

	/**
	 * LrgChangeComponent:mixing:
	 *
	 * W/kg it is kneaded or stirred with.
	 *
	 * Since: 0.38
	 */
	properties[PROP_MIXING] = g_param_spec_float ("mixing", NULL, "W/kg", 0.0f, 1e6f, 0.0f, flags);

	/**
	 * LrgChangeComponent:press:
	 *
	 * Pa it is pressed with.
	 *
	 * Since: 0.38
	 */
	properties[PROP_PRESS] = g_param_spec_float ("press", NULL, "Pa", 0.0f, 1e12f, 0.0f, flags);

	/**
	 * LrgChangeComponent:time-scale:
	 *
	 * How much faster than the clock time goes for it.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TIME_SCALE] = g_param_spec_float ("time-scale", NULL, "How fast time goes for it", 0.0f, 1e9f, 1.0f, flags);

	/**
	 * LrgChangeComponent:colors:
	 *
	 * Whether it colours the mesh renderer of its entity and makes it glow; one that
	 * has a material of its own keeps the look of that.
	 *
	 * Since: 0.38
	 */
	properties[PROP_COLORS] = g_param_spec_boolean ("colors", NULL, "Shows it", TRUE, flags);

	/**
	 * LrgChangeComponent:below-temperature:
	 *
	 * Kelvin of what a layer lies on: a stone, a pan, an anvil.  0: nothing.
	 *
	 * Since: 0.38
	 */
	properties[PROP_BELOW_TEMPERATURE] = g_param_spec_float ("below-temperature", NULL, "Kelvin below it, 0: none", 0.0f, 100000.0f, 0.0f, flags);

	/**
	 * LrgChangeComponent:below-film:
	 *
	 * W/(m2 K) from there into it.
	 *
	 * Since: 0.38
	 */
	properties[PROP_BELOW_FILM] = g_param_spec_float ("below-film", NULL, "W/(m2 K) from below", 0.0f, 10000000.0f, 60.0f, flags);

	/**
	 * LrgChangeComponent:to-air:
	 *
	 * Whether the steam and gas it gives off go into the air of the level, and the heat it
	 * takes comes from there; the heat only where #LrgChangeComponent:temperature is 0, so
	 * that it is that air it lies in.  It has to be known how much there is of it.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TO_AIR] = g_param_spec_boolean ("to-air", NULL, "Shares with the air", FALSE, flags);

	/**
	 * LrgChangeComponent:dry-mass:
	 *
	 * Kilograms of it without its water; 0: by the #LrgWeightComponent beside it.
	 *
	 * Since: 0.38
	 */
	properties[PROP_DRY_MASS] = g_param_spec_float ("dry-mass", NULL, "Kilograms, 0: by its weight", 0.0f, 1000000000.0f, 0.0f, flags);

	/**
	 * LrgChangeComponent:grows:
	 *
	 * Whether its entity gets higher as it rises.
	 *
	 * Since: 0.38
	 */
	properties[PROP_GROWS] = g_param_spec_boolean ("grows", NULL, "Gets higher as it rises", FALSE, flags);

	/**
	 * LrgChangeComponent:swell:
	 *
	 * Its volume by what it was at first.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SWELL] = g_param_spec_float ("swell", NULL, "Volume by that at first", 0.0f, G_MAXFLOAT, 1.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgChangeComponent:surface-temperature:
	 *
	 * Kelvin of its surface.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SURFACE_TEMPERATURE] = g_param_spec_float ("surface-temperature", NULL, "Kelvin", 0.0f, G_MAXFLOAT, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgChangeComponent:is-now:
	 *
	 * The material most of it is by now.
	 *
	 * Since: 0.38
	 */
	properties[PROP_IS_NOW] = g_param_spec_string ("is-now", NULL, "What it is", NULL, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgChangeComponent::became:
	 * @self: an #LrgChangeComponent
	 * @name: the material most of it is now
	 *
	 * It is something else than before.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_BECAME] = g_signal_new ("became", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lrg_change_component_init (LrgChangeComponent *self)
{
	self->below_film = 60.0f;
	self->size = 0.05f;
	self->cells = 8;
	self->film = 10.0f;
	self->emissivity = 0.9f;
	self->vapour = 1170.0f;
	self->time_scale = 1.0f;
	self->colors = TRUE;
	self->shown[0] = -1.0f;
}
