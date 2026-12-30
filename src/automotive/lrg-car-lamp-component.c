/* lrg-car-lamp-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * It asks the car how well its loads work and passes that on to the lamp3d beside it, as an
 * appliance passes on its current.  How a material glows and a light shines is for that one
 * to know.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-math3d.h"
#include "../electric/lrg-powered.h"
#include "../substance/lrg-condition-component.h"
#include "../substance/lrg-surface-drops-private.h"
#include "../world3d/components/lrg-lamp-component.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-car-crumple-private.h"
#include "lrg-car-electrics.h"
#include "lrg-car-lamp-component.h"
#include "lrg-motor-vehicle-component.h"
#include "lrg-vehicle-part-private.h"
#include "lrg-vehicle-systems.h"

#define DARK      1e-3f
/* K of a filament that shines as made, and by which power of its light it gets less: T goes
 * by V^0.42 and light by V^3.4 (IES lighting handbook) */
#define FILAMENT  2856.0
#define REDDENS   (0.42 / 3.4)
/* Dirt: kg/m2 of mud and of dust that let a third of the light through, as they are drawn, and
 * what comes through the thickest crust.  Guesses.  Pictures from one look to the next. */
#define MUD_HIDES  0.15
#define DUST_HIDES 0.03
#define CRUST      0.03
#define LOOKS      15u

struct _LrgCarLampComponent
{
	LrgComponent      parent_instance;

	gchar            *loads;
	gfloat            weight[LRG_CAR_LOAD_LAST];
	gint              bulb;
	gfloat            brightness;
	gfloat            color[3];

	LrgLampComponent *lamp;        /* ref: that it rules, while it does */
	gboolean          mine;        /* it has made it */
	gboolean          lit;         /* it has switched it on */
	gfloat            own[3];      /* the colour of the lamp by itself */
	gfloat            level;
	gfloat            shown;       /* what the lamp was told, below 0: nothing yet */
	LrgConditionComponent *skin;  /* weak: what is next to it on the car and gets dirty */
	guint             cell;        /* the spot of it */
	guint             turn;
	gfloat            clear;       /* of its light that dirt lets through */
	gfloat            tint;        /* the light that its colour was last made for */
};

G_DEFINE_FINAL_TYPE (LrgCarLampComponent, lrg_car_lamp_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_LOADS,
	PROP_BULB,
	PROP_BRIGHTNESS,
	PROP_COLOR_R,
	PROP_COLOR_G,
	PROP_COLOR_B,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * The lamp
 * ========================================================================== */

/* It is as it was before. */
static void
let_go (LrgCarLampComponent *self)
{
	LrgLampComponent *lamp = g_steal_pointer (&self->lamp);

	self->shown = -1.0f;
	self->level = 0.0f;
	self->turn = 0;
	g_clear_weak_pointer (&self->skin);
	if (lamp == NULL)
		return;
	if (self->mine)
	{
		LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (lamp));

		if (entity != NULL)
			lrg_entity3d_remove_component (entity, LRG_COMPONENT (lamp));
	}
	else
	{
		(void) lrg_powered_set_power (LRG_POWERED (lamp), NULL);
		if (self->lit)
			lrg_lamp_component_set_on (lamp, FALSE);
		if (self->tint != 1.0f)
			g_object_set (lamp, "color-r", self->own[0], "color-g", self->own[1], "color-b", self->own[2], NULL);
	}
	self->mine = self->lit = FALSE;
	g_object_unref (lamp);
}

static void
take (LrgCarLampComponent *self,
      LrgEntity3D         *entity)
{
	LrgComponent *lamp;

	if (self->lamp != NULL && lrg_component_get_entity (LRG_COMPONENT (self->lamp)) == entity)
		return;
	/* somebody took it away */
	if (self->lamp != NULL)
	{
		self->mine = self->lit = FALSE;
		g_clear_object (&self->lamp);
	}
	lamp = lrg_entity3d_get_component (entity, LRG_TYPE_LAMP_COMPONENT);
	if (lamp != NULL)
		self->lamp = (LrgLampComponent *) g_object_ref (lamp);
	else
	{
		self->lamp = lrg_lamp_component_new ();
		g_object_set (self->lamp, "on", FALSE, "color-r", self->color[0], "color-g", self->color[1], "color-b", self->color[2], NULL);
		self->mine = TRUE;
		lrg_entity3d_add_component (entity, LRG_COMPONENT (self->lamp));
	}
	g_object_get (self->lamp, "color-r", &self->own[0], "color-g", &self->own[1], "color-b", &self->own[2], NULL);
	self->shown = -1.0f;
	self->tint = 1.0f;
}

/* A filament that gets less is redder: its own colour by how much its colours fall behind. */
static void
redden (LrgCarLampComponent *self,
        gfloat               light)
{
	LrgPower full, now;
	gfloat   a[3], b[3], most = 0.0f;
	guint    i;

	/* in steps that nobody sees */
	light = light > 0.0f ? MAX (roundf (light * 50.0f), 1.0f) / 50.0f : 1.0f;
	if (light == self->tint)
		return;
	self->tint = light;
	lrg_power_init (&full, 1.0, 1.0, 1.0, FILAMENT);
	lrg_power_init (&now, 1.0, 1.0, 1.0, FILAMENT * pow (light, REDDENS));
	lrg_power_get_tint (&full, a);
	lrg_power_get_tint (&now, b);
	for (i = 0; i < 3; i++)
	{
		b[i] /= MAX (a[i], 1e-3f);
		most = MAX (most, b[i]);
	}
	for (i = 0; i < 3; i++)
		b[i] = CLAMP (self->own[i] * b[i] / most, 0.0f, 1.0f);
	g_object_set (self->lamp, "color-r", b[0], "color-g", b[1], "color-b", b[2], NULL);
}

/* ==========================================================================
 * The car
 * ========================================================================== */

typedef struct
{
	gfloat                 at[3];
	LrgConditionComponent *skin;
	guint                  cell;
	gdouble                best;
} Nearest;

static gboolean
look_at_skin (LrgEntity3D *entity,
              gpointer     data)
{
	Nearest             *near_by = data;
	LrgComponent        *skin = lrg_entity3d_get_component (entity, LRG_TYPE_CONDITION_COMPONENT);
	LrgConditionSurface *surface = NULL;
	gfloat               world[16], back[16], local[3], spot[3];
	gdouble              away = 0.0;
	guint                cell, k;

	if (skin == NULL || _lrg_condition_component_get_place (LRG_CONDITION_COMPONENT (skin), &surface) == NULL || surface == NULL)
		return TRUE;
	lrg_entity3d_get_world_matrix (entity, world);
	if (!lrg_math3d_invert (world, back))
		return TRUE;
	lrg_math3d_transform_point (back, near_by->at, local);
	cell = lrg_condition_surface_find_cell (surface, local);
	if (!lrg_condition_surface_get_cell (surface, cell, spot, NULL))
		return TRUE;
	for (k = 0; k < 3; k++)
		away += ((gdouble) spot[k] - (gdouble) local[k]) * ((gdouble) spot[k] - (gdouble) local[k]);
	if (away < near_by->best)
	{
		near_by->best = away;
		near_by->skin = LRG_CONDITION_COMPONENT (skin);
		near_by->cell = cell;
	}
	return TRUE;
}

/* What the dirt beside it lets through.  The lens has none of its own: it is as dirty as the
 * body is where it sits. */
static gfloat
look_through (LrgCarLampComponent *self,
              LrgEntity3D         *entity)
{
	const LrgCondition *now;
	LrgConditionStore  *store;
	LrgConditionSurface *surface = NULL;
	LrgConditionKinds  *kinds;
	gdouble             thick = 0.0;
	gint                mud, dust;
	guint               i;

	if (self->turn++ % LOOKS != 0)
		return self->clear;
	if (self->skin == NULL)
	{
		Nearest      nearest = { { 0.0f, 0.0f, 0.0f }, NULL, 0, 0.5 * 0.5 };
		LrgEntity3D *car = NULL;

		(void) _lrg_vehicle_part_find (LRG_COMPONENT (self), &car);
		/* that takes a while: not often on a car that never gets dirty */
		if (car == NULL || self->turn % (LOOKS * 16u) != 1u)
			return self->clear = 1.0f;
		lrg_entity3d_get_world_position (entity, nearest.at);
		lrg_entity3d_foreach (car, look_at_skin, &nearest);
		g_set_weak_pointer (&self->skin, nearest.skin);
		self->cell = nearest.cell;
	}
	now = self->skin != NULL ? lrg_condition_component_get_condition (self->skin) : NULL;
	store = self->skin != NULL ? _lrg_condition_component_get_place (self->skin, &surface) : NULL;
	if (now == NULL || store == NULL)
		return self->clear = 1.0f;
	kinds = lrg_condition_store_get_kinds (store);
	mud = lrg_condition_kinds_find_layer (kinds, "mud");
	dust = lrg_condition_kinds_find_layer (kinds, "dust");
	for (i = 0; i < lrg_condition_get_n_layers (now); i++)
	{
		guint         kind = G_MAXUINT;
		const gdouble has = lrg_condition_get_layer (now, i, (gint) self->cell, &kind, NULL);

		if ((gint) kind == mud)
			thick += has / MUD_HIDES;
		else if ((gint) kind == dust)
			thick += has / DUST_HIDES;
	}
	self->clear = (gfloat) MAX (exp (-thick), CRUST);
	return self->clear;
}

/* How much light its loads give together. */
static gfloat
look (LrgCarLampComponent *self,
      gboolean            *filament)
{
	LrgEntity3D      *entity = NULL;
	LrgComponent     *car;
	LrgCarElectrics  *electrics;
	GObject          *crumple;
	LrgCarReading     now;
	guint             i, led = 0;
	gfloat            level = 0.0f;

	*filament = FALSE;
	if (_lrg_vehicle_part_find (LRG_COMPONENT (self), &entity) == NULL)
		return entity != NULL ? 0.0f : -1.0f;
	car = lrg_entity3d_get_component (entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	if (!lrg_motor_vehicle_component_read_car (LRG_MOTOR_VEHICLE_COMPONENT (car), &now))
		return 0.0f;
	electrics = (LrgCarElectrics *) lrg_motor_vehicle_component_get_system (LRG_MOTOR_VEHICLE_COMPONENT (car), LRG_VEHICLE_SYSTEM_ELECTRIC);
	if (electrics != NULL)
	{
		LrgCarElectricsSpec spec;

		lrg_car_electrics_get_spec (electrics, &spec);
		led = spec.led;
	}
	crumple = lrg_motor_vehicle_component_get_system (LRG_MOTOR_VEHICLE_COMPONENT (car), LRG_VEHICLE_SYSTEM_CRUMPLE);
	for (i = 0; i < LRG_CAR_LOAD_LAST; i++)
	{
		gdouble works = now.lit[i];

		if (!(self->weight[i] > 0.0f))
			continue;
		if (electrics != NULL && self->bulb >= 0 && (guint) self->bulb < lrg_car_electrics_count_bulbs ((LrgCarLoad) i))
			works = lrg_car_electrics_get_bulb (electrics, (LrgCarLoad) i, (guint) self->bulb);
		else if (electrics == NULL && works > 0.0 && self->bulb >= 0 && crumple != NULL && _lrg_car_crumple_is_broken (crumple))
		{
			/* nobody counts bulbs, but this one is smashed */
			g_autoptr(GTypeClass)  type = g_type_class_ref (LRG_TYPE_CAR_LOAD);
			g_autofree gchar      *name = g_strdup_printf ("electric/bulb:%s:%d", g_enum_get_value ((GEnumClass *) type, (gint) i)->value_nick, self->bulb);

			if (_lrg_car_crumple_get_broken (crumple, name) >= 0.5)
				works = 0.0;
		}
		level += self->weight[i] * (gfloat) works;
		if (works > 0.0 && electrics != NULL && (led & (1u << i)) == 0)
			*filament = TRUE;
	}
	return level;
}

static void
lrg_car_lamp_component_update (LrgComponent *component,
                               gfloat        delta)
{
	LrgCarLampComponent *self = LRG_CAR_LAMP_COMPONENT (component);
	LrgEntity3D         *entity = lrg_component_get_entity (component);
	gboolean             filament;
	gfloat               level;

	(void) delta;
	if (entity == NULL)
		return;
	level = look (self, &filament);
	/* on no vehicle at all: the lamp is its own */
	if (level < 0.0f)
	{
		let_go (self);
		return;
	}
	take (self, entity);
	self->level = level;
	level *= self->brightness * look_through (self, entity);
	if (level < DARK)
		level = 0.0f;
	/* somebody has switched it on by hand */
	if (!self->lit && lrg_lamp_component_get_on (self->lamp))
	{
		if (self->shown >= 0.0f)
			(void) lrg_powered_set_power (LRG_POWERED (self->lamp), NULL);
		self->shown = -1.0f;
		redden (self, 0.0f);
		return;
	}
	if (level == self->shown)
		return;
	self->shown = level;
	if (level > 0.0f)
	{
		LrgPower power;

		memset (&power, 0, sizeof power);
		/* no kelvin: its colour is made below */
		power.volts = power.share = power.speed = 1.0;
		power.light = (gdouble) level;
		redden (self, filament ? MIN (self->level, 1.0f) : 0.0f);
		(void) lrg_powered_set_power (LRG_POWERED (self->lamp), &power);
	}
	self->lit = level > 0.0f;
	lrg_lamp_component_set_on (self->lamp, self->lit);
}

static void
lrg_car_lamp_component_detached_entity (LrgComponent *component,
                                        LrgEntity3D  *entity)
{
	(void) entity;
	let_go (LRG_CAR_LAMP_COMPONENT (component));
}

static void
on_enabled (LrgCarLampComponent *self)
{
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		let_go (self);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

/* "low", "side: 0.3, brake" */
static gboolean
read_loads (const gchar *text,
            gfloat      *weight)
{
	g_autoptr(GTypeClass) type = g_type_class_ref (LRG_TYPE_CAR_LOAD);
	g_auto(GStrv)         words = g_strsplit (text != NULL ? text : "", ",", -1);
	guint                 i;

	memset (weight, 0, LRG_CAR_LOAD_LAST * sizeof *weight);
	for (i = 0; words[i] != NULL; i++)
	{
		g_auto(GStrv)     pair = g_strsplit (words[i], ":", 2);
		const GEnumValue *is;
		gdouble           share = 1.0;

		if (*g_strstrip (words[i]) == '\0')
			continue;
		is = g_enum_get_value_by_nick (G_ENUM_CLASS (type), g_strstrip (pair[0]));
		if (pair[1] != NULL)
		{
			gchar *end = NULL;

			g_strstrip (pair[1]);
			share = g_ascii_strtod (pair[1], &end);
			if (end == pair[1] || *end != '\0')
				return FALSE;
		}
		if (is == NULL || !(share >= 0.0 && share <= 100.0))
			return FALSE;
		weight[is->value] = (gfloat) share;
	}
	return TRUE;
}

static void
lrg_car_lamp_component_finalize (GObject *object)
{
	LrgCarLampComponent *self = LRG_CAR_LAMP_COMPONENT (object);

	g_clear_object (&self->lamp);
	g_clear_pointer (&self->loads, g_free);
	G_OBJECT_CLASS (lrg_car_lamp_component_parent_class)->finalize (object);
}

static void
lrg_car_lamp_component_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgCarLampComponent *self = LRG_CAR_LAMP_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_LOADS:
		g_value_set_string (value, self->loads);
		break;
	case PROP_BULB:
		g_value_set_int (value, self->bulb);
		break;
	case PROP_BRIGHTNESS:
		g_value_set_float (value, self->brightness);
		break;
	case PROP_COLOR_R:
	case PROP_COLOR_G:
	case PROP_COLOR_B:
		g_value_set_float (value, self->color[prop_id - PROP_COLOR_R]);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_car_lamp_component_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgCarLampComponent *self = LRG_CAR_LAMP_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_LOADS:
		g_free (self->loads);
		self->loads = g_value_dup_string (value);
		if (!read_loads (self->loads, self->weight))
		{
			g_warning ("car-lamp3d: \"%s\" is no list of loads such as side: 0.3, brake", self->loads);
			memset (self->weight, 0, sizeof self->weight);
		}
		break;
	case PROP_BULB:
		self->bulb = g_value_get_int (value);
		break;
	case PROP_BRIGHTNESS:
		self->brightness = g_value_get_float (value);
		break;
	case PROP_COLOR_R:
	case PROP_COLOR_G:
	case PROP_COLOR_B:
		self->color[prop_id - PROP_COLOR_R] = g_value_get_float (value);
		/* a lamp that it has made gets it with the next picture */
		if (self->mine)
			let_go (self);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_car_lamp_component_class_init (LrgCarLampComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_car_lamp_component_finalize;
	object_class->get_property = lrg_car_lamp_component_get_property;
	object_class->set_property = lrg_car_lamp_component_set_property;
	component_class->update = lrg_car_lamp_component_update;
	component_class->detached_entity = lrg_car_lamp_component_detached_entity;

	/**
	 * LrgCarLampComponent:loads:
	 *
	 * Which #LrgCarLoad it follows, by their nicks: "low". Several are divided by commas,
	 * and a number says how much light one of them gives: "side: 0.3, brake" is a tail lamp
	 * that gets brighter with the pedal.
	 *
	 * Since: 0.48
	 */
	properties[PROP_LOADS] = g_param_spec_string ("loads", NULL, "What it follows: low, or side: 0.3, brake", "", rw);
	/**
	 * LrgCarLampComponent:bulb:
	 *
	 * Which bulb of the load it is, as lrg_car_electrics_get_bulb() counts them, so that one
	 * can be dead and the others not; -1: all of them together.
	 *
	 * Since: 0.48
	 */
	properties[PROP_BULB] = g_param_spec_int ("bulb", NULL, "Which bulb of the load, from 0; -1: all together", -1, LRG_CAR_ELECTRICS_BULBS - 1, -1, rw);
	/**
	 * LrgCarLampComponent:brightness:
	 *
	 * Times the light of its loads, for material and lights alike.
	 *
	 * Since: 0.48
	 */
	properties[PROP_BRIGHTNESS] = g_param_spec_float ("brightness", NULL, "Times the light of its loads", 0.0f, 100.0f, 1.0f, rw);
	/**
	 * LrgCarLampComponent:color-r:
	 *
	 * Red of the lamp that it makes when there is no `lamp3d` on its entity, 0 to 1.
	 *
	 * Since: 0.48
	 */
	properties[PROP_COLOR_R] = g_param_spec_float ("color-r", NULL, "Red, where it has no lamp3d beside it", 0.0f, 1.0f, 1.0f, rw);
	/**
	 * LrgCarLampComponent:color-g:
	 *
	 * Green.
	 *
	 * Since: 0.48
	 */
	properties[PROP_COLOR_G] = g_param_spec_float ("color-g", NULL, "Green", 0.0f, 1.0f, 1.0f, rw);
	/**
	 * LrgCarLampComponent:color-b:
	 *
	 * Blue.
	 *
	 * Since: 0.48
	 */
	properties[PROP_COLOR_B] = g_param_spec_float ("color-b", NULL, "Blue", 0.0f, 1.0f, 1.0f, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_car_lamp_component_init (LrgCarLampComponent *self)
{
	self->loads = g_strdup ("");
	self->bulb = -1;
	self->brightness = 1.0f;
	self->color[0] = self->color[1] = self->color[2] = 1.0f;
	self->shown = -1.0f;
	self->tint = 1.0f;
	self->clear = 1.0f;
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgCarLampComponent *
lrg_car_lamp_component_new (const gchar *loads)
{
	return g_object_new (LRG_TYPE_CAR_LAMP_COMPONENT, "loads", loads != NULL ? loads : "", NULL);
}

gfloat
lrg_car_lamp_component_get_level (LrgCarLampComponent *self)
{
	g_return_val_if_fail (LRG_IS_CAR_LAMP_COMPONENT (self), 0.0f);

	return self->level;
}
