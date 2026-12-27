/* lrg-region-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-region-component-private.h"

struct _LrgRegionComponent
{
	LrgComponent parent_instance;

	LrgEcology *land;       /* weak: whose region it is */
	gchar      *name;       /* what it is called there */

	gfloat      radius;
	gchar      *food;
	gfloat      amount;
	gfloat      most;
	gfloat      grows;
	gchar      *animals;
	gchar      *named;
};

G_DEFINE_FINAL_TYPE (LrgRegionComponent, lrg_region_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_RADIUS,
	PROP_FOOD,
	PROP_AMOUNT,
	PROP_MOST,
	PROP_GROWS,
	PROP_ANIMALS,
	PROP_NAMED,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

/* ==========================================================================
 * In a land
 * ========================================================================== */

LrgEcology *
_lrg_region_component_get_land (LrgRegionComponent *self)
{
	return self->land;
}

static gboolean
ensure_species (LrgLife      *life,
                const gchar  *name,
                GError      **error)
{
	g_autoptr(LrgSpecies) species = NULL;

	if (lrg_life_get_species (life, name) != NULL)
		return TRUE;
	species = lrg_species_new_named (name, error);
	return species != NULL && lrg_life_add_species (life, species, error);
}

/* "deer: 40; wolf: 4", or "Bambi: deer" with @named */
static void
settle (LrgRegionComponent *self,
        const gchar        *text,
        gboolean            named)
{
	LrgLife       *life = lrg_ecology_get_life (self->land);
	g_auto(GStrv)  all = g_strsplit (text != NULL ? text : "", ";", -1);
	guint          i;

	for (i = 0; all[i] != NULL; i++)
	{
		g_auto(GStrv)     parts = NULL;
		g_autoptr(GError) error = NULL;
		guint64           n = 0;

		if (*g_strstrip (all[i]) == '\0')
			continue;
		parts = g_strsplit (all[i], ":", 2);
		(void) g_strstrip (parts[0]);
		if (parts[1] != NULL)
			(void) g_strstrip (parts[1]);
		if (*parts[0] == '\0' || parts[1] == NULL || *parts[1] == '\0' || (!named && !g_ascii_string_to_unsigned (parts[1], 10, 0, LRG_ECOLOGY_MOST, &n, NULL)))
		{
			g_warning ("LrgRegionComponent: %s: \"%s\" should be as \"%s\"", self->name, all[i], named ? "Bambi: deer" : "deer: 40");
			continue;
		}
		if (!ensure_species (life, parts[named ? 1 : 0], &error) ||
		    (named ? lrg_ecology_name_animal (self->land, self->name, parts[1], parts[0], &error) == 0 : !lrg_ecology_set_animals (self->land, self->name, parts[0], (guint) n, &error)))
			g_warning ("LrgRegionComponent: %s: %s", self->name, error->message);
	}
}

void
_lrg_region_component_enter (LrgRegionComponent *self,
                             LrgEcology         *land,
                             const gchar        *name)
{
	LrgEcologyRegion  region;
	g_autoptr(GError) error = NULL;
	gfloat            here[3];
	gdouble           at[3];

	lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (self)), here);
	at[0] = (gdouble) here[0];
	at[1] = (gdouble) here[1];
	at[2] = (gdouble) here[2];
	lrg_ecology_region_init (&region, name, at, (gdouble) self->radius);
	if (self->food != NULL && *self->food != '\0')
		region.food = self->food;
	if (self->most > 0.0f)
		region.most = (gdouble) self->most;
	if (self->grows >= 0.0f)
		region.grows = (gdouble) self->grows;
	region.amount = self->amount >= 0.0f ? MIN ((gdouble) self->amount, region.most) : region.most;
	g_set_weak_pointer (&self->land, land);
	(void) g_set_str (&self->name, name);
	if (!lrg_ecology_add_region (land, &region, &error))
	{
		g_warning ("LrgRegionComponent: %s", error->message);
		return;
	}
	settle (self, self->animals, FALSE);
	settle (self, self->named, TRUE);
}

void
_lrg_region_component_leave (LrgRegionComponent *self)
{
	/* life3d takes it out of the land at its next step, not in the midst of what goes on */
	g_clear_weak_pointer (&self->land);
	g_clear_pointer (&self->name, g_free);
}

/* ==========================================================================
 * The object
 * ========================================================================== */

const gchar *
lrg_region_component_get_region (LrgRegionComponent *self)
{
	g_return_val_if_fail (LRG_IS_REGION_COMPONENT (self), NULL);

	return self->land != NULL ? self->name : NULL;
}

static void
lrg_region_component_world_exited (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	(void) world;
	_lrg_region_component_leave (LRG_REGION_COMPONENT (component));
}

static void
on_enabled (LrgRegionComponent *self)
{
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		_lrg_region_component_leave (self);
}

static void
lrg_region_component_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgRegionComponent *self = LRG_REGION_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_RADIUS:
		g_value_set_float (value, self->radius);
		break;
	case PROP_FOOD:
		g_value_set_string (value, self->food);
		break;
	case PROP_AMOUNT:
		g_value_set_float (value, self->amount);
		break;
	case PROP_MOST:
		g_value_set_float (value, self->most);
		break;
	case PROP_GROWS:
		g_value_set_float (value, self->grows);
		break;
	case PROP_ANIMALS:
		g_value_set_string (value, self->animals);
		break;
	case PROP_NAMED:
		g_value_set_string (value, self->named);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_region_component_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgRegionComponent *self = LRG_REGION_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_RADIUS:
		self->radius = g_value_get_float (value);
		break;
	case PROP_FOOD:
		(void) g_set_str (&self->food, g_value_get_string (value));
		break;
	case PROP_AMOUNT:
		self->amount = g_value_get_float (value);
		break;
	case PROP_MOST:
		self->most = g_value_get_float (value);
		break;
	case PROP_GROWS:
		self->grows = g_value_get_float (value);
		break;
	case PROP_ANIMALS:
		(void) g_set_str (&self->animals, g_value_get_string (value));
		break;
	case PROP_NAMED:
		(void) g_set_str (&self->named, g_value_get_string (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	/* another region from the next step on */
	_lrg_region_component_leave (self);
}

static void
lrg_region_component_dispose (GObject *object)
{
	_lrg_region_component_leave (LRG_REGION_COMPONENT (object));
	G_OBJECT_CLASS (lrg_region_component_parent_class)->dispose (object);
}

static void
lrg_region_component_finalize (GObject *object)
{
	LrgRegionComponent *self = LRG_REGION_COMPONENT (object);

	g_free (self->name);
	g_free (self->food);
	g_free (self->animals);
	g_free (self->named);
	G_OBJECT_CLASS (lrg_region_component_parent_class)->finalize (object);
}

static void
lrg_region_component_class_init (LrgRegionComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);

	object_class->get_property = lrg_region_component_get_property;
	object_class->set_property = lrg_region_component_set_property;
	object_class->dispose = lrg_region_component_dispose;
	object_class->finalize = lrg_region_component_finalize;
	component_class->world_exited = lrg_region_component_world_exited;

	/**
	 * LrgRegionComponent:radius:
	 *
	 * How large it is, m.
	 *
	 * Since: 0.43
	 */
	props[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "How large it is, m", 1.0f, 1e6f, 1000.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgRegionComponent:food:
	 *
	 * What grows there.
	 *
	 * Since: 0.43
	 */
	props[PROP_FOOD] = g_param_spec_string ("food", NULL, "What grows there", "grass", G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgRegionComponent:amount:
	 *
	 * How much of it there is at the start, kg; below 0 for as much as there can be.
	 *
	 * Since: 0.43
	 */
	props[PROP_AMOUNT] = g_param_spec_float ("amount", NULL, "How much there is, kg; below 0 for the most", -1.0f, 1e14f, -1.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgRegionComponent:most:
	 *
	 * How much there can be, kg; 0 for 30 t a square kilometre.
	 *
	 * Since: 0.43
	 */
	props[PROP_MOST] = g_param_spec_float ("most", NULL, "How much there can be, kg; 0 for that of a meadow", 0.0f, 1e14f, 0.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgRegionComponent:grows:
	 *
	 * How much grows in a day, kg; below 0 for 700 kg a square kilometre.
	 *
	 * Since: 0.43
	 */
	props[PROP_GROWS] = g_param_spec_float ("grows", NULL, "How much grows in a day, kg; below 0 for that of a meadow", -1.0f, 1e14f, -1.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgRegionComponent:animals:
	 *
	 * What lives there at the start: "deer: 40; wolf: 4".  A species that the level does
	 * not have is looked for by its name.
	 *
	 * Since: 0.43
	 */
	props[PROP_ANIMALS] = g_param_spec_string ("animals", NULL, "What lives there (deer: 40; wolf: 4)", NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgRegionComponent:named:
	 *
	 * Those that are somebody, besides the others: "Bambi: deer; Akela: wolf".
	 *
	 * Since: 0.43
	 */
	props[PROP_NAMED] = g_param_spec_string ("named", NULL, "Those with a name (Bambi: deer; Akela: wolf)", NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, props);
}

static void
lrg_region_component_init (LrgRegionComponent *self)
{
	self->radius = 1000.0f;
	self->food = g_strdup ("grass");
	self->amount = -1.0f;
	self->grows = -1.0f;
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgRegionComponent *
lrg_region_component_new (const gchar *animals)
{
	return g_object_new (LRG_TYPE_REGION_COMPONENT, "animals", animals, NULL);
}
