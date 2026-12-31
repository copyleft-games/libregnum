/* lrg-flame-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../substance/lrg-substance-library.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-flame-component.h"
#include "lrg-flame-level-private.h"

struct _LrgFlameComponent
{
	LrgComponent parent_instance;

	LrgFlameKind kind;
	gdouble      watts;
	gfloat       burning;        /* share of it, now */
	gfloat       radius;
	gfloat       length;
	gfloat       cell;
	gfloat       brightness;
	gfloat       shine;
	gfloat       loudness;
	gfloat       embers;
	gboolean     lit;
	gchar       *material;
	gdouble      moisture;
	gchar       *salt;
	gboolean     stale;          /* fuel is to be made anew from these */
	gboolean     given;          /* fuel is what lrg_flame_component_set_fuel() said */
	gboolean     own;            /* its fuel is not that of its kind */
	LrgFlameKind own_kind;
	LrgFlameFuel fuel;
	guint        round;
};

G_DEFINE_FINAL_TYPE (LrgFlameComponent, lrg_flame_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_KIND,
	PROP_WATTS,
	PROP_BURNING,
	PROP_RADIUS,
	PROP_LENGTH,
	PROP_LIT,
	PROP_CELL,
	PROP_BRIGHTNESS,
	PROP_SHINE,
	PROP_LOUDNESS,
	PROP_EMBERS,
	PROP_MATERIAL,
	PROP_MOISTURE,
	PROP_SALT,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* The light of a salt in a flame, linear: by its name after the lines that it has in every
 * textbook of flame tests, how strong is a guess; or any colour as #rrggbb. */
static gboolean
read_salt (const gchar *text,
           gfloat      *out)
{
	static const struct { const gchar *name; gfloat color[3]; } salts[] = {
		{ "sodium", { 1.0f, 0.55f, 0.02f } }, { "calcium", { 1.0f, 0.25f, 0.04f } }, { "strontium", { 1.0f, 0.03f, 0.04f } },
		{ "lithium", { 1.0f, 0.02f, 0.12f } }, { "potassium", { 0.50f, 0.18f, 0.85f } }, { "barium", { 0.45f, 1.0f, 0.12f } },
		{ "copper", { 0.05f, 0.85f, 0.45f } }, { "boron", { 0.18f, 1.0f, 0.10f } }
	};
	guint i, k;

	if (text == NULL || *text == '\0')
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS (salts); i++)
		if (g_ascii_strcasecmp (text, salts[i].name) == 0)
		{
			memcpy (out, salts[i].color, sizeof salts[i].color);
			return TRUE;
		}
	if (text[0] == '#' && strlen (text) == 7u && strspn (text + 1, "0123456789abcdefABCDEF") == 6u)
	{
		const guint64 all = g_ascii_strtoull (text + 1, NULL, 16);

		for (k = 0; k < 3; k++)
		{
			const gfloat c = (gfloat) ((all >> (16u - 8u * k)) & 0xffu) / 255.0f;

			out[k] = c * c;
		}
		return TRUE;
	}
	g_log ("Libregnum-Flame", G_LOG_LEVEL_WARNING, "flame3d: no salt is called \"%s\"", text);
	return FALSE;
}

/* What burns, from the name of a material, its water and the salts in it. */
static void
make_fuel (LrgFlameComponent *self)
{
	g_autoptr(GError) error = NULL;
	LrgSubstance     *substance = NULL;
	gfloat            color[3];

	self->stale = FALSE;
	if (self->given)
		return;
	self->own = FALSE;
	self->own_kind = self->kind;
	lrg_flame_fuel_init (&self->fuel, self->kind);
	if (self->material != NULL && *self->material != '\0')
	{
		substance = lrg_substance_library_get (lrg_substance_library_get_default (), self->material, &error);
		if (substance == NULL)
			g_log ("Libregnum-Flame", G_LOG_LEVEL_WARNING, "flame3d: %s", error->message);
		else if (lrg_flame_fuel_init_from_substance (&self->fuel, substance, self->moisture, &self->own_kind))
			self->own = TRUE;
		else
			g_log ("Libregnum-Flame", G_LOG_LEVEL_WARNING, "flame3d: %s does not burn", self->material);
	}
	if (read_salt (self->salt, color))
	{
		guint k;

		for (k = 0; k < 3; k++)
			self->fuel.color[k] = color[k];
		self->own = TRUE;
	}
}

static void
lrg_flame_component_fixed_update (LrgComponent *component,
                                  gfloat        step)
{
	LrgFlameComponent *self = LRG_FLAME_COMPONENT (component);
	LrgWorld3D        *world = lrg_component_get_world3d (component);
	LrgEntity3D       *entity = lrg_component_get_entity (component);
	FlameLevel        *level = world != NULL ? _lrg_flame_level_of (world, TRUE) : NULL;
	FlameGiver         giver;
	gfloat             m[16];
	guint              k;

	if (level == NULL || entity == NULL)
		return;
	_lrg_flame_level_turn (level, &self->round, step);
	if (!lrg_component_get_enabled (component))
		return;
	lrg_entity3d_get_world_matrix (entity, m);
	memset (&giver, 0, sizeof giver);
	giver.key = self;
	if (self->stale)
		make_fuel (self);
	giver.kind = self->own ? self->own_kind : self->kind;
	giver.radius = self->radius;
	giver.most = self->watts;
	giver.watts = self->lit ? self->watts * (gdouble) self->burning : 0.0;
	giver.cell = self->cell;
	giver.bright = self->brightness;
	giver.shine = self->shine;
	giver.loud = self->loudness;
	giver.embers = self->embers;
	giver.own = self->own;
	if (self->own)
		giver.fuel = self->fuel;
	for (k = 0; k < 3; k++)
	{
		giver.at[k] = m[12u + k];
		giver.along[k] = 0.5f * self->length * m[k];
	}
	_lrg_flame_level_give (level, &giver);
}

LrgFlame *
lrg_flame_component_get_flame (LrgFlameComponent *self)
{
	LrgWorld3D *world;
	FlameLevel *level;

	g_return_val_if_fail (LRG_IS_FLAME_COMPONENT (self), NULL);
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	level = world != NULL ? _lrg_flame_level_of (world, FALSE) : NULL;
	return level != NULL ? _lrg_flame_level_find (level, self) : NULL;
}

void
lrg_flame_component_set_fuel (LrgFlameComponent  *self,
                              const LrgFlameFuel *fuel)
{
	g_return_if_fail (LRG_IS_FLAME_COMPONENT (self));
	self->given = self->own = fuel != NULL && fuel->heat > 1e5;
	self->own_kind = self->kind;
	self->stale = !self->given;
	if (self->given)
		self->fuel = *fuel;
}

void
lrg_flame_component_set_offline (LrgWorld3D *world,
                                 gboolean    offline)
{
	g_return_if_fail (LRG_IS_WORLD3D (world));
	_lrg_flame_level_set_offline (_lrg_flame_level_of (world, TRUE), offline);
}

static void
lrg_flame_component_get_property (GObject    *object,
                                  guint       id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgFlameComponent *self = LRG_FLAME_COMPONENT (object);

	switch (id)
	{
	case PROP_KIND:       g_value_set_enum (value, (gint) self->kind); break;
	case PROP_WATTS:      g_value_set_double (value, self->watts); break;
	case PROP_BURNING:    g_value_set_float (value, self->burning); break;
	case PROP_RADIUS:     g_value_set_float (value, self->radius); break;
	case PROP_LENGTH:     g_value_set_float (value, self->length); break;
	case PROP_LIT:        g_value_set_boolean (value, self->lit); break;
	case PROP_CELL:       g_value_set_float (value, self->cell); break;
	case PROP_BRIGHTNESS: g_value_set_float (value, self->brightness); break;
	case PROP_SHINE:      g_value_set_float (value, self->shine); break;
	case PROP_LOUDNESS:   g_value_set_float (value, self->loudness); break;
	case PROP_EMBERS:     g_value_set_float (value, self->embers); break;
	case PROP_MATERIAL:   g_value_set_string (value, self->material); break;
	case PROP_MOISTURE:   g_value_set_double (value, self->moisture); break;
	case PROP_SALT:       g_value_set_string (value, self->salt); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_flame_component_set_property (GObject      *object,
                                  guint         id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgFlameComponent *self = LRG_FLAME_COMPONENT (object);

	switch (id)
	{
	case PROP_KIND:       self->kind = (LrgFlameKind) g_value_get_enum (value); self->stale = TRUE; break;
	case PROP_WATTS:      self->watts = g_value_get_double (value); break;
	case PROP_BURNING:    self->burning = g_value_get_float (value); break;
	case PROP_RADIUS:     self->radius = g_value_get_float (value); break;
	case PROP_LENGTH:     self->length = g_value_get_float (value); break;
	case PROP_LIT:        self->lit = g_value_get_boolean (value); break;
	case PROP_CELL:       self->cell = g_value_get_float (value); break;
	case PROP_BRIGHTNESS: self->brightness = g_value_get_float (value); break;
	case PROP_SHINE:      self->shine = g_value_get_float (value); break;
	case PROP_LOUDNESS:   self->loudness = g_value_get_float (value); break;
	case PROP_EMBERS:     self->embers = g_value_get_float (value); break;
	case PROP_MATERIAL:   g_free (self->material); self->material = g_value_dup_string (value); self->stale = TRUE; break;
	case PROP_MOISTURE:   self->moisture = g_value_get_double (value); self->stale = TRUE; break;
	case PROP_SALT:       g_free (self->salt); self->salt = g_value_dup_string (value); self->stale = TRUE; break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_flame_component_finalize (GObject *object)
{
	LrgFlameComponent *self = LRG_FLAME_COMPONENT (object);

	g_free (self->material);
	g_free (self->salt);
	G_OBJECT_CLASS (lrg_flame_component_parent_class)->finalize (object);
}

static void
lrg_flame_component_class_init (LrgFlameComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_flame_component_get_property;
	object_class->set_property = lrg_flame_component_set_property;
	object_class->finalize = lrg_flame_component_finalize;
	LRG_COMPONENT_CLASS (klass)->fixed_update = lrg_flame_component_fixed_update;

	/**
	 * LrgFlameComponent:kind:
	 *
	 * What burns: colour, soot and smoke go by it.
	 *
	 * Since: 0.54
	 */
	properties[PROP_KIND] = g_param_spec_enum ("kind", NULL, "What burns", LRG_TYPE_FLAME_KIND, LRG_FLAME_KIND_WOOD, rw);
	/**
	 * LrgFlameComponent:watts:
	 *
	 * Heat that it gives when all of it burns: 80 for a candle, 20000 for a log in a fire,
	 * 2000000 for a car.  Its box is made for that.
	 *
	 * Since: 0.54
	 */
	properties[PROP_WATTS] = g_param_spec_double ("watts", NULL, "W, when all of it burns", 0.0, 1e10, 20000.0, rw);
	/**
	 * LrgFlameComponent:burning:
	 *
	 * How much of it burns now, 0 to 1: for fires that grow and die down.
	 *
	 * Since: 0.54
	 */
	properties[PROP_BURNING] = g_param_spec_float ("burning", NULL, "Share that burns now", 0.0f, 1.0f, 1.0f, rw);
	/**
	 * LrgFlameComponent:radius:
	 *
	 * m, of a round one, or half as thick as a long one is.
	 *
	 * Since: 0.54
	 */
	properties[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "m", 0.003f, 50.0f, 0.1f, rw);
	/**
	 * LrgFlameComponent:length:
	 *
	 * m along the X of its entity, for a log or a slit; 0 for a round one.
	 *
	 * Since: 0.54
	 */
	properties[PROP_LENGTH] = g_param_spec_float ("length", NULL, "m along X", 0.0f, 50.0f, 0.0f, rw);
	/**
	 * LrgFlameComponent:lit:
	 *
	 * Whether it burns.
	 *
	 * Since: 0.54
	 */
	properties[PROP_LIT] = g_param_spec_boolean ("lit", NULL, "Whether it burns", TRUE, rw);
	/**
	 * LrgFlameComponent:cell:
	 *
	 * m, how fine its flames are worked out; 0 for a twelfth of the width of the fire, or
	 * coarser where that would be too many.
	 *
	 * Since: 0.54
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "m of a cell, 0: by itself", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgFlameComponent:brightness:
	 *
	 * How bright its flames are drawn, 1 as they are.
	 *
	 * Since: 0.54
	 */
	properties[PROP_BRIGHTNESS] = g_param_spec_float ("brightness", NULL, "Of its flames", 0.0f, 100.0f, 1.0f, rw);
	/**
	 * LrgFlameComponent:shine:
	 *
	 * How much it lights the level: 1 by its heat, 0 for no light.
	 *
	 * Since: 0.54
	 */
	properties[PROP_SHINE] = g_param_spec_float ("shine", NULL, "Of its light on the level", 0.0f, 100.0f, 1.0f, rw);
	/**
	 * LrgFlameComponent:loudness:
	 *
	 * How loud it is, 1 as such a fire is, 0 for silence.  An `air-sound3d` lets it be heard.
	 *
	 * Since: 0.54
	 */
	properties[PROP_LOUDNESS] = g_param_spec_float ("loudness", NULL, "Of its sound", 0.0f, 100.0f, 1.0f, rw);
	/**
	 * LrgFlameComponent:embers:
	 *
	 * How many embers fly up, 1 for as many as such a fire has; gas and liquids have none.
	 *
	 * Since: 0.54
	 */
	properties[PROP_EMBERS] = g_param_spec_float ("embers", NULL, "How many embers", 0.0f, 20.0f, 1.0f, rw);
	/**
	 * LrgFlameComponent:material:
	 *
	 * The material that burns, by its name in the library (`pine`, `rubber`, `tallow`): heat, soot
	 * and smoke follow from it, and #LrgFlameComponent:kind does not count.  Empty for a kind.
	 *
	 * Since: 0.54
	 */
	properties[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "Name of the material that burns", NULL, rw);
	/**
	 * LrgFlameComponent:moisture:
	 *
	 * kg of water in each kg of that material when it is dry: 0.12 for seasoned wood, whose
	 * numbers have it in them already, 0.5 and more for green wood on top of that.
	 *
	 * Since: 0.54
	 */
	properties[PROP_MOISTURE] = g_param_spec_double ("moisture", NULL, "kg of water by kg, over what it has as a rule", 0.0, 3.0, 0.0, rw);
	/**
	 * LrgFlameComponent:salt:
	 *
	 * What colours the flame: `sodium`, `calcium`, `strontium`, `lithium`, `potassium`, `barium`,
	 * `copper`, `boron`, or a colour as `#rrggbb`.  Empty for none.
	 *
	 * Since: 0.54
	 */
	properties[PROP_SALT] = g_param_spec_string ("salt", NULL, "Salt that colours it, or #rrggbb", NULL, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_flame_component_init (LrgFlameComponent *self)
{
	self->watts = 20000.0;
	self->burning = 1.0f;
	self->radius = 0.1f;
	self->lit = TRUE;
	self->brightness = 1.0f;
	self->shine = 1.0f;
	self->loudness = 1.0f;
	self->embers = 1.0f;
}

LrgFlameComponent *
lrg_flame_component_new (LrgFlameKind kind,
                         gdouble      watts)
{
	return g_object_new (LRG_TYPE_FLAME_COMPONENT, "kind", kind, "watts", CLAMP (watts, 0.0, 1e10), NULL);
}
