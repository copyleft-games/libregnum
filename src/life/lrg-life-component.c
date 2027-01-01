/* lrg-life-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The life of a level.  Creatures are taken up in the order of the level, so they have
 * the same names and numbers wherever it is loaded.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../flame/lrg-smoke-veil.h"
#include "../substance/lrg-substance-parts.h"
#include "../graphics/lrg-camera3d.h"
#include "../lrg-log.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../weather/lrg-weather-field.h"
#include "../world3d/lrg-entity3d.h"
#include "../core/lrg-engine.h"
#include "../core/lrg-asset-manager.h"
#include "../level/lrg-level-instantiate.h"
#include "../level/lrg-prefab.h"
#include "lrg-creature-component-private.h"
#include "lrg-region-component-private.h"
#include "../core/lrg-data-folders-private.h"
#include "../core/lrg-detmath-private.h"
#include "lrg-life-component.h"
#include "lrg-life-private.h"
#include "lrg-life-watch-private.h"
#include "lrg-door-component.h"
#include "lrg-place-component-private.h"
#include "lrg-life-land-private.h"
#include "../landscape/lrg-landscape-component.h"

#define CELLS     16u        /* of the weather, along each side */
#define CELL      2000.0     /* m of each */
#define SKY_STEP  600.0f     /* s of the game between two steps of the weather */
#define BULB       0.3       /* m around a lamp in which nothing hides it */
#define BRIGHT     0.02      /* a guess: linear light of a lamp by which one is seen as by day */
#define LAND_LOOKS 64.0      /* places at which a look over land asks how high it is */
#define HIGHEST   2000.0f    /* m over and under a region where its ground can be */
#define LOOKS     8u         /* how many bodies of creatures it looks past */

struct _LrgLifeComponent
{
	LrgComponent parent_instance;

	LrgLife         *life;
	LrgEcology      *land;        /* NULL while the level has no region */
	GHashTable      *regions;     /* names of what region3d made there */
	GHashTable      *moulds;      /* LrgNode by species: the prefabs of bodies; NULL for one that cannot be read */
	LrgLifeWatch    *watch;       /* what of the level its creatures get to know */
	LrgWeatherField *weather;     /* NULL while it is always the same */
	LrgWorld3D      *home;        /* weak: whose creatures it has */
	LrgWorld3D      *seen;        /* the level while a step looks around in it */
	gboolean         smoke_hides; /* in that step */

	gchar           *date;
	gfloat           hour;
	gfloat           day_length;
	gchar           *climate;
	gchar           *wind;
	gchar           *species;
	gchar           *bodies;
	gchar           *eyes;
	gfloat           animals_near;
	gfloat           animals_far;
	guint            animals_most;
	gfloat           hunted_share;
	gboolean         changing;
	guint            seed;
	gboolean         deterministic;
	gboolean         was_told;     /* in the last step a server said what its creatures do */
	gboolean         ready;        /* the bodies of the level are there: from its second step on */

	gchar           *read;        /* the list of species that is in */
	gchar           *save_id;
	gboolean         from_save;   /* a saved game is being loaded, into a level that may differ */
	gchar           *saved;       /* waits for the creatures to be there */
};

static void lrg_life_component_saveable_init (LrgSaveableInterface *iface);
static void lrg_life_component_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgLifeComponent, lrg_life_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_life_component_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_life_component_stateful_init))

enum
{
	PROP_0,
	PROP_DATE,
	PROP_HOUR,
	PROP_DAY_LENGTH,
	PROP_CLIMATE,
	PROP_WIND,
	PROP_SPECIES,
	PROP_CHANGING,
	PROP_SEED,
	PROP_DETERMINISTIC,
	PROP_BODIES,
	PROP_EYES,
	PROP_ANIMALS_NEAR,
	PROP_ANIMALS_FAR,
	PROP_ANIMALS_MOST,
	PROP_HUNTED_SHARE,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

static gboolean
is_on (LrgComponent *c)
{
	LrgEntity3D *entity = lrg_component_get_entity (c);

	return lrg_component_get_enabled (c) && entity != NULL && lrg_entity3d_is_active_in_hierarchy (entity);
}

LrgLifeComponent *
lrg_life_component_find (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);

	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIFE_COMPONENT);
	for (i = 0; i < all->len; i++)
		if (is_on (g_ptr_array_index (all, i)))
			return g_ptr_array_index (all, i);
	return NULL;
}

LrgLife *
lrg_life_component_get_life (LrgLifeComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIFE_COMPONENT (self), NULL);
	return self->life;
}

LrgEcology *
lrg_life_component_get_ecology (LrgLifeComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIFE_COMPONENT (self), NULL);
	return self->land;
}

LrgWorldClock *
lrg_life_component_get_clock (LrgLifeComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIFE_COMPONENT (self), NULL);
	return lrg_outdoors_get_clock (lrg_life_get_outdoors (self->life));
}

/* Those of a life, in the order of the level. */
static GPtrArray *
list_creatures (LrgLifeComponent *self)
{
	GPtrArray *all = self->home != NULL ? lrg_world3d_get_components_of_type (self->home, LRG_TYPE_CREATURE_COMPONENT) : g_ptr_array_new ();
	guint      i = 0;

	while (i < all->len)
		if (lrg_creature_component_get_life (g_ptr_array_index (all, i)) != self->life)
			g_ptr_array_remove_index (all, i);
		else
			i++;
	return all;
}

static LrgCreatureComponent *
find_component (LrgLifeComponent *self,
                guint             id)
{
	g_autoptr(GPtrArray) all = list_creatures (self);
	guint                i;

	for (i = 0; id != 0 && i < all->len; i++)
		if (lrg_creature_component_get_id (g_ptr_array_index (all, i)) == id)
			return g_ptr_array_index (all, i);
	return NULL;
}

LrgEntity3D *
lrg_life_component_find_creature (LrgLifeComponent *self,
                                  guint             id)
{
	LrgCreatureComponent *found;

	g_return_val_if_fail (LRG_IS_LIFE_COMPONENT (self), NULL);

	found = find_component (self, id);
	return found != NULL ? lrg_component_get_entity (LRG_COMPONENT (found)) : NULL;
}

/* ==========================================================================
 * What it is made of
 * ========================================================================== */

/* The ground of the lands there; of several the highest. */
static gboolean
height_in (GPtrArray *lands,
           gfloat     x,
           gfloat     z,
           gfloat    *out_y)
{
	gboolean found = FALSE;
	guint    i;

	for (i = 0; i < lands->len; i++)
	{
		LrgLandscapeComponent *land = g_ptr_array_index (lands, i);
		gfloat                 y;

		if (!lrg_component_get_enabled (LRG_COMPONENT (land)) || !lrg_landscape_component_height_at (land, x, z, &y))
			continue;
		if (!found || y > *out_y)
			*out_y = y;
		found = TRUE;
	}
	return found;
}

gboolean
_lrg_life_land_height (LrgWorld3D *world,
                       gfloat      x,
                       gfloat      z,
                       gfloat     *out_y)
{
	g_autoptr(GPtrArray) lands = lrg_world3d_get_components_of_type (world, LRG_TYPE_LANDSCAPE_COMPONENT);

	return height_in (lands, x, z, out_y);
}

/* How far one sees before a hill is in the way: asked at some places on the way, so a
 * ridge that is narrower than the steps between them may be missed. */
static gdouble
look_over_land (LrgWorld3D    *world,
                const gdouble *from,
                const gdouble *way,
                gdouble        far)
{
	g_autoptr(GPtrArray) lands = lrg_world3d_get_components_of_type (world, LRG_TYPE_LANDSCAPE_COMPONENT);
	const gdouble        step = MAX (far / LAND_LOOKS, 1.0);
	gdouble              gone;
	gfloat               y;

	/* who is under the land already is in a cellar */
	if (lands->len == 0 || !height_in (lands, (gfloat) from[0], (gfloat) from[2], &y) || from[1] < (gdouble) y)
		return far;
	for (gone = step; gone < far; gone += step)
		if (height_in (lands, (gfloat) (from[0] + way[0] * gone), (gfloat) (from[2] + way[2] * gone), &y) && (gdouble) y > from[1] + way[1] * gone)
			return gone;
	return far;
}

/* What is in the way between two places.  Creatures are not: a herd would hide the wolf
 * from itself, and each would stand in its own light. */
static gdouble
look (const gdouble *from,
      const gdouble *way,
      gdouble        far,
      gpointer       user_data)
{
	LrgLifeComponent *self = user_data;
	LrgDynamicsWorld *physics = self->seen != NULL ? lrg_world3d_get_physics (self->seen) : NULL;
	gdouble           gone = 0.0;
	guint             own = G_MAXUINT;
	guint             round;

	if (self->seen != NULL)
		far = look_over_land (self->seen, from, way, far);
	/* a noise is judged between two steps, when nobody looks */
	if (self->smoke_hides && self->seen != NULL && far > 0.0)
	{
		const gfloat eye[3] = { (gfloat) from[0], (gfloat) from[1], (gfloat) from[2] };
		const gfloat along[3] = { (gfloat) way[0], (gfloat) way[1], (gfloat) way[2] };

		far = lrg_smoke_veil_get_reach (lrg_smoke_veil_of (self->seen), eye, along, far);
	}
	for (round = 0; physics != NULL && round < LOOKS && gone < far; round++)
	{
		const gfloat origin[3] = { (gfloat) (from[0] + way[0] * gone), (gfloat) (from[1] + way[1] * gone), (gfloat) (from[2] + way[2] * gone) };
		const gfloat ahead[3] = { (gfloat) way[0], (gfloat) way[1], (gfloat) way[2] };
		LrgRayHit    hit;
		LrgEntity3D *what;

		if (!lrg_dynamics_world_raycast (physics, origin, ahead, (gfloat) (far - gone), G_MAXUINT32, own, &hit))
			return far;
		gone += (gdouble) hit.fraction;
		what = lrg_world3d_find_body_entity (self->seen, hit.body);
		if (what == NULL || lrg_entity3d_get_component (what, LRG_TYPE_CREATURE_COMPONENT) == NULL)
			return gone;
		own = hit.body;
	}
	return far;
}

/* How bright the lamps of the level make it, as its shader has them, but from all sides.
 * The sun and the moon are the matter of the weather. */
static gdouble
shine (const gdouble *point,
       gpointer       user_data)
{
	LrgLifeComponent    *self = user_data;
	g_autoptr(GPtrArray) lights = self->seen != NULL ? lrg_world3d_get_lights (self->seen) : NULL;
	gdouble              sum = 0.0;
	guint                i;

	for (i = 0; lights != NULL && i < lights->len; i++)
	{
		const LrgLight3DDesc *light = g_ptr_array_index (lights, i);
		gdouble               way[3];
		gdouble               far;
		gdouble               share;
		guint                 k;

		if (light->kind == LRG_LIGHT3D_DIRECTIONAL || !light->enabled || !(light->intensity > 0.0f))
			continue;
		for (k = 0; k < 3; k++)
			way[k] = (gdouble) light->position[k] - point[k];
		far = sqrt (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
		if (!(far < (gdouble) light->range))
			continue;
		for (k = 0; k < 3; k++)
			way[k] = far > 1e-6 ? way[k] / far : 0.0;
		share = 1.0 - far / (gdouble) light->range;
		share *= share;
		if (light->kind == LRG_LIGHT3D_SPOT && far > 1e-6)
		{
			const gdouble along = -(way[0] * (gdouble) light->direction[0] + way[1] * (gdouble) light->direction[1] + way[2] * (gdouble) light->direction[2]);
			const gdouble in = lrg_det_cos ((gdouble) light->inner_angle);
			const gdouble out = lrg_det_cos ((gdouble) light->outer_angle);
			const gdouble t = in > out ? CLAMP ((along - out) / (in - out), 0.0, 1.0) : along >= out ? 1.0 : 0.0;

			share *= t * t * (3.0 - 2.0 * t);
		}
		/* the shade of a lamp does not hide its own light */
		if (!(share > 0.0) || (far > BULB && look (point, way, far - BULB, self) < far - BULB))
			continue;
		share *= (gdouble) light->intensity * (0.2126 * (gdouble) light->color[0] + 0.7152 * (gdouble) light->color[1] + 0.0722 * (gdouble) light->color[2]);
		sum += share * share;
	}
	return MIN (sum / BRIGHT, 1.0);
}

static gboolean
parse_date (const gchar *text,
            guint       *year,
            guint       *month,
            guint       *day)
{
	g_auto(GStrv) parts = g_strsplit (text != NULL ? text : "", "-", -1);
	guint64       numbers[3];
	guint         i;

	if (g_strv_length (parts) != 3)
		return FALSE;
	for (i = 0; i < 3; i++)
		if (!g_ascii_string_to_unsigned (parts[i], 10, 0, LRG_WORLD_CLOCK_MOST_YEARS, &numbers[i], NULL))
			return FALSE;
	*year = (guint) numbers[0];
	*month = (guint) numbers[1];
	*day = (guint) numbers[2];
	return TRUE;
}

static void
set_clock (LrgLifeComponent *self)
{
	guint year = 0;
	guint month = 0;
	guint day = 0;

	if (!parse_date (self->date, &year, &month, &day) || !lrg_world_clock_set_date (lrg_life_component_get_clock (self), year, month, day, (gdouble) self->hour))
		g_warning ("LrgLifeComponent: \"%s\" is no day; write it as 2026-06-15", self->date != NULL ? self->date : "");
}

static void
set_wind (LrgLifeComponent *self)
{
	gdouble x = 0.0;
	gdouble z = 0.0;
	gchar  *end = NULL;

	if (self->wind != NULL)
	{
		x = g_ascii_strtod (self->wind, &end);
		z = g_ascii_strtod (end, NULL);
	}
	if (!(fabs (x) <= 100.0) || !(fabs (z) <= 100.0))
	{
		g_warning ("LrgLifeComponent: \"%s\" is no wind; write it as \"3 -1\", in metres a second along x and z", self->wind);
		x = z = 0.0;
	}
	lrg_outdoors_set_wind (lrg_life_get_outdoors (self->life), x, z);
}

static void
set_weather (LrgLifeComponent *self)
{
	LrgOutdoors *outdoors = lrg_life_get_outdoors (self->life);
	gdouble      x = 0.0;
	gdouble      z = 0.0;

	g_clear_object (&self->weather);
	if (self->changing)
	{
		self->weather = lrg_weather_field_new (CELLS, CELLS, self->seed);
		lrg_weather_field_set_step (self->weather, SKY_STEP);
		lrg_outdoors_get_wind (outdoors, &x, &z);
		lrg_weather_field_set_wind (self->weather, (gfloat) (x / CELL), (gfloat) (z / CELL));
	}
	lrg_outdoors_set_weather (outdoors, self->weather, -0.5 * CELLS * CELL, -0.5 * CELLS * CELL, CELL);
}

/* ==========================================================================
 * Its creatures
 * ========================================================================== */

/* As its entity is called, and from the second of that name on with a number. */
static gchar *
name_creature (LrgLifeComponent     *self,
               LrgCreatureComponent *creature)
{
	const gchar *entity = lrg_entity3d_get_name (lrg_component_get_entity (LRG_COMPONENT (creature)));
	const gchar *want = entity != NULL && *entity != '\0' ? entity : "creature";
	const gchar *had = _lrg_creature_component_get_name (creature);
	const gsize  size = strlen (want);
	gchar       *name;
	guint        i;

	if (had != NULL && strncmp (had, want, size) == 0 && (had[size] == '\0' || had[size] == '#') && lrg_life_find (self->life, had) == 0)
		return g_strdup (had);
	name = g_strdup (want);
	for (i = 2; lrg_life_find (self->life, name) != 0; i++)
	{
		g_free (name);
		name = g_strdup_printf ("%s#%u", want, i);
	}
	return name;
}

static void
read_species (LrgLifeComponent *self)
{
	g_auto(GStrv) files = NULL;
	guint         i;

	if (self->species == NULL || g_strcmp0 (self->species, self->read) == 0)
		return;
	(void) g_set_str (&self->read, self->species);
	files = g_strsplit (self->species, ";", -1);
	for (i = 0; files[i] != NULL; i++)
	{
		g_autoptr(GError)     error = NULL;
		g_autoptr(LrgSpecies) species = NULL;

		if (*g_strstrip (files[i]) == '\0')
			continue;
		species = lrg_species_new_from_file (files[i], &error);
		if (species == NULL || (lrg_life_get_species (self->life, lrg_species_get_name (species)) == NULL && !lrg_life_add_species (self->life, species, &error)))
			g_warning ("LrgLifeComponent: %s", error->message);
	}
}

/* Those of a life, in the order of the level. */
static GPtrArray *
list_places (LrgLifeComponent *self)
{
	GPtrArray *all = self->home != NULL ? lrg_world3d_get_components_of_type (self->home, LRG_TYPE_PLACE_COMPONENT) : g_ptr_array_new ();
	guint      i = 0;

	while (i < all->len)
		if (_lrg_place_component_get_life (g_ptr_array_index (all, i)) != self->life)
			g_ptr_array_remove_index (all, i);
		else
			i++;
	return all;
}

/* Two of the same name are told apart by a number, as creatures are; one that is used up
 * keeps its name. */
static gchar *
name_place (LrgLifeComponent  *self,
            LrgPlaceComponent *place)
{
	g_autoptr(GPtrArray) all = list_places (self);
	const gchar         *entity = lrg_entity3d_get_name (lrg_component_get_entity (LRG_COMPONENT (place)));
	const gchar         *want = entity != NULL && *entity != '\0' ? entity : "place";
	gchar               *name = g_strdup (want);
	guint                n = 1;
	guint                i = 0;

	while (i < all->len || lrg_life_find_place (self->life, name) != 0)
		if (i == all->len || g_strcmp0 (_lrg_place_component_get_name (g_ptr_array_index (all, i)), name) == 0)
		{
			g_free (name);
			name = g_strdup_printf ("%s#%u", want, ++n);
			i = 0;
		}
		else
			i++;
	return name;
}

static void
gather_places (LrgLifeComponent *self,
               LrgWorld3D       *world)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_PLACE_COMPONENT);
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		LrgPlaceComponent *place = g_ptr_array_index (all, i);
		g_autofree gchar  *name = NULL;
		g_autoptr(GError)  error = NULL;

		if (!is_on (LRG_COMPONENT (place)))
		{
			if (_lrg_place_component_get_life (place) == self->life)
				_lrg_place_component_leave (place);
			continue;
		}
		if (_lrg_place_component_get_life (place) != NULL)
			continue;
		name = name_place (self, place);
		if (!_lrg_place_component_enter (place, self->life, name, &error))
			g_warning ("LrgLifeComponent: %s: %s", name, error->message);
	}
}

/* ==========================================================================
 * Its regions
 * ========================================================================== */

/* The prefab that a species is drawn by, or NULL when none is named or it cannot be read. */
static LrgNode *
find_mould (LrgLifeComponent *self,
            const gchar      *species)
{
	g_auto(GStrv) all = NULL;
	LrgNode      *node = NULL;
	guint         i;

	if (g_hash_table_lookup_extended (self->moulds, species, NULL, (gpointer *) &node))
		return node;
	all = g_strsplit (self->bodies != NULL ? self->bodies : "", ";", -1);
	for (i = 0; all[i] != NULL && node == NULL; i++)
	{
		g_auto(GStrv)     parts = g_strsplit (all[i], "=", 2);
		g_autofree gchar *path = NULL;
		g_autoptr(GError) error = NULL;
		LrgEngine        *engine = lrg_engine_get_default ();
		LrgAssetManager  *assets = engine != NULL ? lrg_engine_get_asset_manager (engine) : NULL;

		if (parts[0] == NULL || strcmp (g_strstrip (parts[0]), species) != 0)
			continue;
		if (parts[1] == NULL)
		{
			/* one of those that come with the engine */
			g_autoptr(GPtrArray) folders = _lrg_data_folders ("LRG_CREATURE_PATH", "creatures");
			g_autofree gchar    *file = g_strconcat (species, ".rprefab", NULL);
			guint                k;

			for (k = 0; k < folders->len && path == NULL && strchr (species, '/') == NULL; k++)
			{
				path = g_build_filename (g_ptr_array_index (folders, k), "bodies", file, NULL);
				if (!g_file_test (path, G_FILE_TEST_IS_REGULAR))
					g_clear_pointer (&path, g_free);
			}
		}
		else if (*g_strstrip (parts[1]) != '\0' && assets != NULL)
			path = lrg_asset_manager_resolve_path (assets, parts[1]);
		if (path == NULL && (parts[1] == NULL || *parts[1] == '\0'))
		{
			g_warning ("LrgLifeComponent: bodies: no body of a \"%s\" comes with the engine; name one as \"deer=deer.rprefab\"", species);
			break;
		}
		node = lrg_prefab_load_resolved (path != NULL ? path : parts[1], NULL, &error);
		if (node == NULL)
			g_warning ("LrgLifeComponent: the body of \"%s\": %s", species, error->message);
		break;
	}
	g_hash_table_insert (self->moulds, g_strdup (species), node);
	return node;
}

/* Gives one of the ecology an entity: that of its prefab, or one with nothing but its life. */
static void
give_body (LrgLifeComponent *self,
           guint             id)
{
	const Creature        *c = _lrg_life_find_creature (self->life, id);
	const gchar           *species;
	LrgNode               *mould;
	g_autoptr(LrgEntity3D) entity = NULL;
	LrgCreatureComponent  *creature;

	if (c == NULL || self->home == NULL)
		return;
	species = lrg_species_get_name (g_array_index (self->life->species, Kind, c->species).species);
	mould = find_mould (self, species);
	if (mould != NULL)
	{
		g_autoptr(GError) error = NULL;
		LrgEntity3D      *made = lrg_level_instantiate_node_3d (mould, NULL, self->home, NULL, &error);

		if (made != NULL)
			entity = g_object_ref (made);
		else
			g_warning ("LrgLifeComponent: the body of \"%s\": %s", species, error->message);
	}
	if (entity == NULL)
	{
		entity = lrg_entity3d_new ();
		lrg_world3d_add_entity (self->home, entity);
	}
	if (c->name != NULL)
		lrg_entity3d_set_name (entity, c->name);
	else
	{
		g_autofree gchar *name = g_strdup_printf ("%s-%u", species, id);

		lrg_entity3d_set_name (entity, name);
	}
	creature = LRG_CREATURE_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_CREATURE_COMPONENT));
	if (creature == NULL)
	{
		g_autoptr(LrgCreatureComponent) own = lrg_creature_component_new (species);

		creature = own;
		lrg_entity3d_add_component (entity, LRG_COMPONENT (own));
	}
	_lrg_creature_component_set_bred (creature);
	_lrg_creature_component_enter (creature, self->life, id);
	_lrg_creature_component_set_down (creature);
}

static void
take_body (LrgCreatureComponent *creature)
{
	LrgEntity3D           *entity = lrg_component_get_entity (LRG_COMPONENT (creature));
	LrgWorld3D            *world = lrg_component_get_world3d (LRG_COMPONENT (creature));
	g_autoptr(LrgEntity3D) held = entity != NULL ? g_object_ref (entity) : NULL;

	/* it is not the entity's to take it out of the life */
	_lrg_creature_component_join (creature, NULL, 0);
	if (held != NULL && world != NULL)
		(void) lrg_world3d_remove_entity (world, held);
}

/* Onto the ground: a region is as high as its entity, the land is not. */
static void
set_on_ground (LrgLifeComponent *self,
               guint             id)
{
	const Creature   *c = _lrg_life_find_creature (self->life, id);
	LrgDynamicsWorld *physics = self->home != NULL ? lrg_world3d_get_physics (self->home) : NULL;
	const gfloat      down[3] = { 0.0f, -1.0f, 0.0f };
	gfloat            from[3];
	gdouble           at[3];
	gfloat            ground = 0.0f;
	gboolean          land;
	LrgRayHit         hit;

	if (c == NULL || self->home == NULL)
		return;
	land = _lrg_life_land_height (self->home, (gfloat) c->at[0], (gfloat) c->at[2], &ground);
	from[0] = (gfloat) c->at[0];
	from[1] = (gfloat) c->at[1] + HIGHEST;
	from[2] = (gfloat) c->at[2];
	if (physics != NULL && lrg_dynamics_world_raycast (physics, from, down, 2.0f * HIGHEST, G_MAXUINT32, G_MAXUINT, &hit))
	{
		ground = land ? MAX (ground, from[1] - hit.fraction) : from[1] - hit.fraction;
		land = TRUE;
	}
	if (!land)
		return;
	memcpy (at, c->at, sizeof at);
	at[1] = (gdouble) ground;
	(void) lrg_life_put (self->life, id, at, NULL, NULL);
	_lrg_life_set_guided (self->life, id, FALSE);
}

static void
on_appeared (LrgEcology *land,
             guint       id,
             gpointer    user_data)
{
	(void) land;
	set_on_ground (user_data, id);
	give_body (user_data, id);
}

static void
on_vanished (LrgEcology *land,
             guint       id,
             gpointer    user_data)
{
	LrgCreatureComponent *creature = find_component (user_data, id);

	(void) land;
	if (creature != NULL)
		take_body (creature);
}

static void
set_reach (LrgLifeComponent *self)
{
	if (self->land == NULL)
		return;
	lrg_ecology_set_reach (self->land, (gdouble) self->animals_near, MAX ((gdouble) self->animals_far, (gdouble) self->animals_near + 1.0));
	lrg_ecology_set_most_near (self->land, self->animals_most);
	lrg_ecology_set_hunted_share (self->land, (gdouble) self->hunted_share);
}

static GPtrArray *
list_regions (LrgLifeComponent *self)
{
	GPtrArray *all = self->home != NULL && self->land != NULL ? lrg_world3d_get_components_of_type (self->home, LRG_TYPE_REGION_COMPONENT) : g_ptr_array_new ();
	guint      i = 0;

	while (i < all->len)
		if (_lrg_region_component_get_land (g_ptr_array_index (all, i)) != self->land)
			g_ptr_array_remove_index (all, i);
		else
			i++;
	return all;
}

static void
gather_regions (LrgLifeComponent *self,
                LrgWorld3D       *world)
{
	g_autoptr(GPtrArray)  all = lrg_world3d_get_components_of_type (world, LRG_TYPE_REGION_COMPONENT);
	g_autoptr(GHashTable) held = g_hash_table_new (g_str_hash, g_str_equal);
	g_autoptr(GList)      had_been = NULL;
	GList                *one;
	guint                 i;

	/* first those go that no component has any more; not those that a game added itself */
	for (i = 0; i < all->len; i++)
	{
		LrgRegionComponent *region = g_ptr_array_index (all, i);

		if (self->land == NULL || _lrg_region_component_get_land (region) != self->land)
			continue;
		if (is_on (LRG_COMPONENT (region)))
			(void) g_hash_table_add (held, (gpointer) lrg_region_component_get_region (region));
		else
			_lrg_region_component_leave (region);
	}
	if (g_hash_table_size (held) < g_hash_table_size (self->regions))
		had_been = g_list_sort (g_hash_table_get_keys (self->regions), (GCompareFunc) strcmp);
	for (one = had_been; one != NULL; one = one->next)
		if (!g_hash_table_contains (held, one->data))
		{
			g_autofree gchar *name = g_strdup (one->data);

			(void) g_hash_table_remove (self->regions, name);
			(void) lrg_ecology_remove_region (self->land, name);
		}
	for (i = 0; i < all->len; i++)
	{
		LrgRegionComponent *region = g_ptr_array_index (all, i);
		LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (region));
		const gchar        *want = entity != NULL ? lrg_entity3d_get_name (entity) : NULL;
		g_autofree gchar   *name = NULL;
		LrgEcologyRegion    had;
		guint               n = 1;
		guint               k;

		if (!is_on (LRG_COMPONENT (region)) || _lrg_region_component_get_land (region) != NULL)
			continue;
		if (self->land == NULL)
		{
			self->land = lrg_ecology_new (self->life);
			set_reach (self);
			g_signal_connect (self->land, "appeared", G_CALLBACK (on_appeared), self);
			g_signal_connect (self->land, "vanished", G_CALLBACK (on_vanished), self);
		}
		if (want == NULL || *want == '\0')
			want = "region";
		name = g_strdup (want);
		for (k = 0; lrg_ecology_read_region (self->land, k, &had); k++)
			if (strcmp (had.name, name) == 0)
			{
				g_free (name);
				name = g_strdup_printf ("%s#%u", want, ++n);
				k = G_MAXUINT;
			}
		_lrg_region_component_enter (region, self->land, name);
		(void) g_hash_table_add (self->regions, g_steal_pointer (&name));
	}
}

/* guint32: whom the bodies are of that were given, in the order of the level; @living: only
 * of those that there are still. */
static GArray *
list_bodies (LrgLifeComponent *self,
             gboolean          living)
{
	g_autoptr(GPtrArray) all = list_creatures (self);
	GArray              *ids = g_array_new (FALSE, FALSE, sizeof (guint32));
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		const guint32 id = lrg_creature_component_get_id (g_ptr_array_index (all, i));

		if (_lrg_creature_component_is_bred (g_ptr_array_index (all, i)) && (!living || _lrg_life_find_creature (self->life, id) != NULL))
			g_array_append_val (ids, id);
	}
	return ids;
}

static void
save_bodies (LrgLifeComponent *self,
             LrgStateBuffer   *buffer)
{
	g_autoptr(GArray) ids = list_bodies (self, TRUE);
	guint             i;

	lrg_state_buffer_write_uint32 (buffer, ids->len);
	for (i = 0; i < ids->len; i++)
		lrg_state_buffer_write_uint32 (buffer, g_array_index (ids, guint32, i));
}

/* A number can have been a deer's here and be a wolf's in the state. */
static gboolean
fit_bodies (LrgLifeComponent *self)
{
	g_autoptr(GPtrArray) all = list_creatures (self);
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		LrgCreatureComponent *creature = g_ptr_array_index (all, i);
		const Creature       *c = _lrg_life_find_creature (self->life, lrg_creature_component_get_id (creature));
		LrgSpecies           *species;

		if (!_lrg_creature_component_is_bred (creature) || c == NULL)
			continue;
		species = _lrg_creature_component_ensure_species (creature, self->life);
		if (species == NULL || strcmp (lrg_species_get_name (species), lrg_species_get_name (g_array_index (self->life->species, Kind, c->species).species)) != 0)
			return FALSE;
	}
	return TRUE;
}

/* Gives the bodies that there were, in their order: the crowd knows its agents by it. */
static gboolean
load_bodies (LrgLifeComponent  *self,
             LrgStateBuffer    *buffer,
             GError           **error)
{
	g_autoptr(GArray)     had = list_bodies (self, FALSE);
	g_autoptr(GArray)     ids = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GHashTable) seen = g_hash_table_new (NULL, NULL);
	const guint32         n = lrg_state_buffer_read_uint32 (buffer);
	gboolean              ok = TRUE;
	guint                 i;

	for (i = 0; i < n && ok && lrg_state_buffer_check (buffer, NULL); i++)
	{
		const guint32 id = lrg_state_buffer_read_uint32 (buffer);

		ok = _lrg_life_find_creature (self->life, id) != NULL && g_hash_table_add (seen, GUINT_TO_POINTER (id));
		g_array_append_val (ids, id);
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!ok)
	{
		g_set_error_literal (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE, "a body is of nobody");
		return FALSE;
	}
	if (had->len == ids->len && (ids->len == 0 || memcmp (had->data, ids->data, ids->len * sizeof (guint32)) == 0) && fit_bodies (self))
		return TRUE;
	{
		g_autoptr(GPtrArray) all = list_creatures (self);

		for (i = 0; i < all->len; i++)
			g_object_ref (g_ptr_array_index (all, i));
		g_ptr_array_set_free_func (all, g_object_unref);
		for (i = 0; i < all->len; i++)
			if (_lrg_creature_component_is_bred (g_ptr_array_index (all, i)))
				take_body (g_ptr_array_index (all, i));
	}
	for (i = 0; i < ids->len; i++)
		give_body (self, g_array_index (ids, guint32, i));
	return TRUE;
}

static void let_go (LrgLifeComponent *self,
                    gboolean          leaving);
static void hold_all (GPtrArray *all);
static void drop_regions (LrgLifeComponent *self);

static void
gather (LrgLifeComponent *self,
        LrgWorld3D       *world)
{
	g_autoptr(GPtrArray) lives = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIFE_COMPONENT);
	g_autoptr(GPtrArray) left = g_ptr_array_new_with_free_func (g_object_unref);
	g_autoptr(GPtrArray) all = NULL;
	const gboolean       anew = self->home == NULL;
	guint                i;

	/* one whose entity went to sleep has no step in which it could let go */
	for (i = 0; i < lives->len; i++)
		(void) g_object_ref (g_ptr_array_index (lives, i));
	g_ptr_array_set_free_func (lives, g_object_unref);
	for (i = 0; i < lives->len; i++)
	{
		LrgLifeComponent *other = g_ptr_array_index (lives, i);

		if (other != self && other->home != NULL && !is_on (LRG_COMPONENT (other)))
			let_go (other, FALSE);
	}
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_CREATURE_COMPONENT);
	g_set_weak_pointer (&self->home, world);
	read_species (self);
	gather_places (self, world);
	if (_lrg_life_is_told (self->life))
		drop_regions (self);
	else
		gather_regions (self, world);
	for (i = 0; i < all->len; i++)
	{
		LrgCreatureComponent *creature = g_ptr_array_index (all, i);
		LrgSpecies           *species;
		g_autofree gchar     *name = NULL;
		g_autoptr(GError)     error = NULL;
		gdouble               at[3];
		guint                 id;

		/* off because the server has not told of it: it comes back */
		if (_lrg_creature_component_is_hidden (creature) && lrg_creature_component_get_life (creature) == self->life)
			continue;
		/* it has left meanwhile, and nobody else would show it again */
		if (_lrg_creature_component_is_hidden (creature))
			_lrg_creature_component_obey (creature, FALSE);
		if (!is_on (LRG_COMPONENT (creature)))
		{
			/* nobody sees or hunts one that is switched off */
			if (lrg_creature_component_get_life (creature) == self->life)
				_lrg_creature_component_leave (creature);
			continue;
		}
		if (lrg_creature_component_get_life (creature) != NULL)
			continue;
		if (_lrg_creature_component_is_bred (creature))
		{
			/* the body of one of a region that is counted elsewhere now */
			g_ptr_array_add (left, g_object_ref (creature));
			continue;
		}
		species = _lrg_creature_component_ensure_species (creature, self->life);
		if (species == NULL)
			continue;
		/* a guest may have made one of the same name while this one was off */
		_lrg_life_replica_make_room (self->life, lrg_entity3d_get_name (lrg_component_get_entity (LRG_COMPONENT (creature))));
		_lrg_life_replica_make_room (self->life, _lrg_creature_component_get_name (creature));
		name = name_creature (self, creature);
		_lrg_creature_component_get_feet (creature, at);
		id = lrg_life_add (self->life, lrg_species_get_name (species), name, at, &error);
		if (id == 0)
		{
			g_warning ("LrgLifeComponent: %s", error->message);
			continue;
		}
		_lrg_creature_component_set_name (creature, name);
		_lrg_creature_component_enter (creature, self->life, id);
		if (_lrg_life_is_told (self->life))
		{
			_lrg_life_hide (self->life, id);
			_lrg_life_replica_put_back (self->life, name);
		}
	}
	for (i = 0; i < left->len; i++)
		take_body (g_ptr_array_index (left, i));
	/* all were let go when it was off: the server does not tell of them again for that */
	if (anew && _lrg_life_is_told (self->life))
		_lrg_life_replica_put_back (self->life, NULL);
}

/* On a guest the server says which animals there are, each with a body here. */
static void
obey_all (LrgLifeComponent *self)
{
	g_autoptr(GHashTable) have = NULL;
	g_autoptr(GArray)     ids = NULL;
	g_autoptr(GPtrArray)  all = NULL;
	guint                 i;

	if (!_lrg_life_is_told (self->life))
		return;
	/* a body that is switched on or off is heard of, and who hears it may do anything */
	g_object_ref (self);
	self->was_told = TRUE;
	all = list_creatures (self);
	hold_all (all);
	have = g_hash_table_new (NULL, NULL);
	for (i = 0; self->home != NULL && i < all->len; i++)
	{
		LrgCreatureComponent *creature = g_ptr_array_index (all, i);
		const guint           id = lrg_creature_component_get_id (creature);

		if (lrg_creature_component_get_life (creature) != self->life)
			continue;
		if (_lrg_creature_component_is_bred (creature) && _lrg_life_find_creature (self->life, id) == NULL)
		{
			take_body (creature);
			continue;
		}
		(void) g_hash_table_add (have, GUINT_TO_POINTER (id));
		_lrg_creature_component_obey (creature, TRUE);
	}
	ids = lrg_life_list (self->life);
	for (i = 0; i < ids->len; i++)
		if (!g_hash_table_contains (have, GUINT_TO_POINTER (g_array_index (ids, guint, i))))
			give_body (self, g_array_index (ids, guint, i));
	g_object_unref (self);
}

/* No server says anything any more: the level goes on by itself, with animals of its own. */
static void
obey_nobody (LrgLifeComponent *self)
{
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	if (!self->was_told || _lrg_life_is_told (self->life))
		return;
	g_object_ref (self);
	self->was_told = FALSE;
	all = list_creatures (self);
	hold_all (all);
	for (i = 0; self->home != NULL && i < all->len; i++)
	{
		LrgCreatureComponent *creature = g_ptr_array_index (all, i);

		if (lrg_creature_component_get_life (creature) != self->life)
			continue;
		if (_lrg_creature_component_is_bred (creature))
		{
			(void) lrg_life_remove (self->life, lrg_creature_component_get_id (creature));
			take_body (creature);
		}
		else
			_lrg_creature_component_obey (creature, FALSE);
	}
	g_object_unref (self);
}

static void
hold_all (GPtrArray *all)
{
	guint i;

	for (i = 0; i < all->len; i++)
		(void) g_object_ref (g_ptr_array_index (all, i));
	g_ptr_array_set_free_func (all, g_object_unref);
}

/* The bodies of its animals stay for the caller. */
static void
drop_land (LrgLifeComponent *self)
{
	if (self->land != NULL)
	{
		GHashTableIter iter;
		gpointer       name;

		(void) g_signal_handlers_disconnect_by_data (self->land, self);
		g_hash_table_iter_init (&iter, self->regions);
		while (g_hash_table_iter_next (&iter, &name, NULL))
			(void) lrg_ecology_remove_region (self->land, name);
	}
	g_hash_table_remove_all (self->regions);
	g_clear_object (&self->land);
}

/* The regions are the server's: here nothing is counted.  Those of its animals that the
 * server has told of by their names stay. */
static void
drop_regions (LrgLifeComponent *self)
{
	g_autoptr(GPtrArray) regions = NULL;
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	if (self->land == NULL)
		return;
	regions = list_regions (self);
	hold_all (regions);
	for (i = 0; i < regions->len; i++)
		_lrg_region_component_leave (g_ptr_array_index (regions, i));
	drop_land (self);
	all = list_creatures (self);
	hold_all (all);
	for (i = 0; i < all->len; i++)
	{
		LrgCreatureComponent *creature = g_ptr_array_index (all, i);
		const guint           id = lrg_creature_component_get_id (creature);

		if (!_lrg_creature_component_is_bred (creature) || _lrg_life_find_creature (self->life, id) != NULL)
			continue;
		(void) lrg_life_remove (self->life, id);
		take_body (creature);
	}
}

/* Its creatures live nowhere from now on. */
static void
let_go (LrgLifeComponent *self,
        gboolean          leaving)
{
	g_autoptr(GPtrArray) all = list_creatures (self);
	g_autoptr(GPtrArray) places = list_places (self);
	g_autoptr(GPtrArray) regions = list_regions (self);
	guint                i;

	/* who hears that a place or a body goes may take away others */
	hold_all (all);
	hold_all (places);
	hold_all (regions);
	for (i = 0; i < places->len; i++)
		_lrg_place_component_leave (g_ptr_array_index (places, i));
	for (i = 0; i < regions->len; i++)
		_lrg_region_component_leave (g_ptr_array_index (regions, i));
	drop_land (self);
	for (i = 0; i < all->len; i++)
	{
		if (_lrg_creature_component_is_bred (g_ptr_array_index (all, i)))
		{
			/* a level that is going takes them along */
			(void) lrg_life_remove (self->life, lrg_creature_component_get_id (g_ptr_array_index (all, i)));
			if (leaving)
				_lrg_creature_component_join (g_ptr_array_index (all, i), NULL, 0);
			else
				take_body (g_ptr_array_index (all, i));
			continue;
		}
		/* no server hides it any more, wherever it goes from here */
		_lrg_creature_component_obey (g_ptr_array_index (all, i), FALSE);
		(void) lrg_life_remove (self->life, lrg_creature_component_get_id (g_ptr_array_index (all, i)));
		_lrg_creature_component_join (g_ptr_array_index (all, i), NULL, 0);
	}
	_lrg_life_watch_let_go (self->watch);
	self->ready = FALSE;
	g_clear_weak_pointer (&self->home);
}

/* After a load: each finds itself by its name, and who was not there is gone. */
static void
find_again (LrgLifeComponent *self)
{
	g_autoptr(GPtrArray)  all = self->home != NULL ? lrg_world3d_get_components_of_type (self->home, LRG_TYPE_CREATURE_COMPONENT) : g_ptr_array_new ();
	guint                 i;

	for (i = 0; i < all->len; i++)
	{
		LrgCreatureComponent *creature = g_ptr_array_index (all, i);
		const gchar          *name = _lrg_creature_component_get_name (creature);
		LrgLife              *life = lrg_creature_component_get_life (creature);
		const guint           id = name != NULL && (life == NULL || life == self->life) ? lrg_life_find (self->life, name) : 0;

		/* those of an ecology have no name there, and are matched after it */
		if (_lrg_creature_component_is_bred (creature))
			continue;
		if (life == self->life || id != 0)
			_lrg_creature_component_join (creature, id != 0 ? self->life : NULL, id);
	}
}

static gboolean
load_text (LrgLifeComponent  *self,
           const gchar       *text,
           GError           **error)
{
	gsize                     size = 0;
	g_autofree guchar        *data = g_base64_decode (text, &size);
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_data (data, size);

	gboolean                  ok;

	self->from_save = TRUE;
	ok = lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self), buffer, error);
	self->from_save = FALSE;
	return ok;
}

/* ==========================================================================
 * What it tells
 * ========================================================================== */

static void
on_action (LrgLife       *life,
           guint          id,
           LrgLifeAction  action,
           gpointer       user_data)
{
	LrgCreatureComponent *creature = find_component (user_data, id);

	(void) life;
	if (creature != NULL)
		_lrg_creature_component_tell (creature, "action-changed", action, NULL);
}

static void
on_died (LrgLife     *life,
         guint        id,
         guint        who,
         const gchar *cause,
         gpointer     user_data)
{
	LrgCreatureComponent *creature = find_component (user_data, id);

	(void) life;
	(void) who;
	if (creature != NULL)
		_lrg_creature_component_tell (creature, "died", LRG_LIFE_ACTION_STAND, cause);
}

static void
on_called (LrgLife  *life,
           guint     id,
           gpointer  user_data)
{
	LrgCreatureComponent *creature = find_component (user_data, id);

	(void) life;
	if (creature != NULL)
		_lrg_creature_component_tell (creature, "called", LRG_LIFE_ACTION_STAND, NULL);
}

/* ==========================================================================
 * The step
 * ========================================================================== */

static void
unref_node (gpointer data)
{
	if (data != NULL)
		g_object_unref (data);
}

/* Where players look from; the camera is none in a match, where each peer has another. */
static void
set_eyes (LrgLifeComponent *self,
          LrgWorld3D       *world)
{
	LrgCamera   *camera = self->deterministic ? NULL : lrg_world3d_get_active_camera (world);
	LrgEntity3D *listener = self->deterministic ? NULL : lrg_world3d_get_audio_listener (world);
	gdouble      at[3];

	if (self->eyes != NULL && *self->eyes != '\0')
	{
		g_auto(GStrv) names = g_strsplit (self->eyes, ";", 64);
		gdouble       all[192];
		guint         n = 0;
		guint         i;
		guint         k;

		for (i = 0; names[i] != NULL; i++)
		{
			LrgEntity3D *entity = *g_strstrip (names[i]) != '\0' ? lrg_world3d_find_by_name (world, names[i]) : NULL;
			gfloat       here[3];

			if (entity == NULL)
				continue;
			lrg_entity3d_get_world_position (entity, here);
			for (k = 0; k < 3; k++)
				all[n++] = (gdouble) here[k];
		}
		lrg_life_set_eyes (self->life, n > 0 ? all : NULL, n);
		return;
	}
	if (camera != NULL && LRG_IS_CAMERA3D (camera))
	{
		g_autoptr(GrlVector3) eye = lrg_camera3d_get_position (LRG_CAMERA3D (camera));

		at[0] = (gdouble) eye->x;
		at[1] = (gdouble) eye->y;
		at[2] = (gdouble) eye->z;
	}
	else if (listener != NULL)
	{
		gfloat ear[3];

		lrg_entity3d_get_world_position (listener, ear);
		at[0] = (gdouble) ear[0];
		at[1] = (gdouble) ear[1];
		at[2] = (gdouble) ear[2];
	}
	else
	{
		lrg_life_set_eyes (self->life, NULL, 0);
		return;
	}
	lrg_life_set_eyes (self->life, at, 3);
}

static void
lrg_life_component_fixed_update (LrgComponent *component,
                                 gfloat        step)
{
	LrgLifeComponent    *self = LRG_LIFE_COMPONENT (component);
	LrgWorld3D          *world = lrg_component_get_world3d (component);
	g_autoptr(GPtrArray) all = NULL;
	g_autoptr(GPtrArray) places = NULL;
	gint64               before;
	guint                i;

	if (world == NULL || !(step > 0.0f) || !isfinite (step))
		return;
	if (!is_on (component) || lrg_life_component_find (world) != self)
	{
		let_go (self, FALSE);
		return;
	}
	obey_nobody (self);
	gather (self, world);
	obey_all (self);
	/* a saved game does not outdo the server */
	if (_lrg_life_is_told (self->life))
		g_clear_pointer (&self->saved, g_free);
	if (self->saved != NULL)
	{
		g_autoptr(GError) error = NULL;
		g_autofree gchar *text = g_steal_pointer (&self->saved);

		if (!load_text (self, text, &error))
			g_warning ("LrgLifeComponent: %s; it stays as it is", error->message);
	}
	/* a handler may take this away, and all that lives with it */
	g_object_ref (self);
	all = list_creatures (self);
	g_ptr_array_set_free_func (all, g_object_unref);
	for (i = 0; i < all->len; i++)
		_lrg_creature_component_report (g_object_ref (g_ptr_array_index (all, i)), (gdouble) step);
	places = list_places (self);
	g_ptr_array_set_free_func (places, g_object_unref);
	for (i = 0; i < places->len; i++)
		_lrg_place_component_report (g_object_ref (g_ptr_array_index (places, i)));
	_lrg_life_watch_step (self->watch, world, all, (gdouble) step, self->deterministic);
	/* walls and ground get their bodies at the end of the first step.  Before that all
	 * would see each other through them, and remember it. */
	if (self->ready)
	{
		set_eyes (self, world);
		before = lrg_world_clock_get_ticks (lrg_life_component_get_clock (self));
		self->seen = world;
		self->smoke_hides = lrg_substance_part_get_state (G_OBJECT (world), LRG_FLAME_SYSTEM_SMOKE_HIDES) == LRG_SUBSTANCE_SWITCH_ON;
		lrg_life_step (self->life, MIN ((gdouble) step, 1.0));
		if (self->land != NULL && !_lrg_life_is_told (self->life))
			lrg_ecology_step (self->land);
		self->seen = NULL;
		if (self->weather != NULL)
			(void) lrg_weather_field_advance (self->weather, (gfloat) ((gdouble) (lrg_world_clock_get_ticks (lrg_life_component_get_clock (self)) - before) * 1e-6));
	}
	self->ready = self->home != NULL;
	for (i = 0; self->home != NULL && i < all->len; i++)
		_lrg_creature_component_follow (g_ptr_array_index (all, i), (gdouble) step, lrg_world3d_get_physics (world));
	for (i = 0; self->home != NULL && i < places->len; i++)
		_lrg_place_component_tell (g_ptr_array_index (places, i));
	g_object_unref (self);
}

static void
on_enabled (LrgLifeComponent *self)
{
	/* a disabled one has no steps in which it could let go */
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		let_go (self, FALSE);
}

static void
lrg_life_component_world_exited (LrgComponent *component,
                                 LrgWorld3D   *world)
{
	(void) world;
	let_go (LRG_LIFE_COMPONENT (component), TRUE);
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

static const gchar *
lrg_life_component_get_save_id (LrgSaveable *saveable)
{
	LrgLifeComponent *self = LRG_LIFE_COMPONENT (saveable);
	LrgEntity3D      *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "life";
	g_free (self->save_id);
	self->save_id = g_strconcat ("life-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_life_component_save (LrgSaveable     *saveable,
                         LrgSaveContext  *context,
                         GError         **error)
{
	LrgLifeComponent *self = LRG_LIFE_COMPONENT (saveable);
	g_autofree gchar *text = NULL;

	(void) error;
	/* a server has all of it: nothing here is worth being kept */
	if (_lrg_life_is_told (self->life))
		return TRUE;
	if (self->saved != NULL)
		text = g_strdup (self->saved);
	else
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		const guint8             *data;
		gsize                     size;

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self), buffer);
		data = lrg_state_buffer_get_data (buffer, &size);
		text = g_base64_encode (data, size);
	}
	lrg_save_context_write_string (context, "life", text);
	return TRUE;
}

static gboolean
lrg_life_component_load (LrgSaveable     *saveable,
                         LrgSaveContext  *context,
                         GError         **error)
{
	const gchar *text = lrg_save_context_read_string (context, "life", NULL);

	(void) error;
	/* the level may not have its creatures yet */
	if (text != NULL)
		(void) g_set_str (&LRG_LIFE_COMPONENT (saveable)->saved, text);
	return TRUE;
}

static void
lrg_life_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_life_component_get_save_id;
	iface->save = lrg_life_component_save;
	iface->load = lrg_life_component_load;
}

static const gchar *
lrg_life_component_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "life3d";
}

static gint
compare_ids (gconstpointer a,
             gconstpointer b)
{
	const guint one = lrg_creature_component_get_id (*(LrgCreatureComponent *const *) a);
	const guint other = lrg_creature_component_get_id (*(LrgCreatureComponent *const *) b);

	return one < other ? -1 : one > other;
}

/* What the creatures have in the level besides their life: where their agents go, and what
 * their trees are about. */
static void
save_level (LrgLifeComponent *self,
            LrgStateBuffer   *buffer)
{
	g_autoptr(GPtrArray) all = list_creatures (self);
	LrgNavCrowd         *crowd = self->home != NULL ? lrg_world3d_get_nav_crowd (self->home) : NULL;
	guint                i;

	g_ptr_array_sort (all, compare_ids);
	lrg_state_buffer_write_uint32 (buffer, all->len);
	for (i = 0; i < all->len; i++)
	{
		lrg_state_buffer_write_uint32 (buffer, lrg_creature_component_get_id (g_ptr_array_index (all, i)));
		_lrg_creature_component_save (g_ptr_array_index (all, i), buffer, !self->deterministic);
	}
	lrg_state_buffer_write_uint32 (buffer, crowd != NULL ? lrg_nav_crowd_get_n_agents (crowd) : 0);
	if (crowd != NULL && lrg_nav_crowd_get_n_agents (crowd) > 0)
	{
		g_autoptr(LrgStateBuffer) own = lrg_state_buffer_new ();
		const guint8             *data;
		gsize                     size;

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (crowd), own);
		data = lrg_state_buffer_get_data (own, &size);
		lrg_state_buffer_write_data (buffer, data, size);
	}
}

static GPtrArray *
list_doors (LrgLifeComponent *self)
{
	return self->home != NULL ? lrg_world3d_get_components_of_type (self->home, LRG_TYPE_DOOR_COMPONENT) : g_ptr_array_new ();
}

static void
save_places (LrgLifeComponent *self,
             LrgStateBuffer   *buffer)
{
	g_autoptr(GPtrArray) all = list_places (self);
	g_autoptr(GPtrArray) doors = list_doors (self);
	guint                i;

	lrg_state_buffer_write_uint32 (buffer, all->len);
	for (i = 0; i < all->len; i++)
	{
		LrgPlaceComponent *place = g_ptr_array_index (all, i);

		lrg_state_buffer_write_string (buffer, _lrg_place_component_get_name (place));
		lrg_state_buffer_write_uint32 (buffer, _lrg_place_component_get_users (place));
	}
	lrg_state_buffer_write_uint32 (buffer, doors->len);
	for (i = 0; i < doors->len; i++)
		lrg_sim_stateful_save_state (g_ptr_array_index (doors, i), buffer);
}

/* Each place finds itself by its name.  One that the state does not know came later, and
 * is added at the next step; one that the level has no more goes. */
static gboolean
load_places (LrgLifeComponent  *self,
             LrgStateBuffer    *buffer,
             GError           **error)
{
	g_autoptr(GPtrArray)  all = list_places (self);
	g_autoptr(GPtrArray)  doors = list_doors (self);
	g_autoptr(GHashTable) known = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	const guint32         n = lrg_state_buffer_read_uint32 (buffer);
	guint32               n_doors;
	guint                 i;

	for (i = 0; i < n && lrg_state_buffer_check (buffer, NULL); i++)
	{
		gchar      *name = lrg_state_buffer_read_string (buffer);
		const guint users = lrg_state_buffer_read_uint32 (buffer);

		if (name != NULL)
			g_hash_table_replace (known, name, GUINT_TO_POINTER (users));
	}
	n_doors = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	for (i = 0; i < all->len; i++)
	{
		LrgPlaceComponent *place = g_ptr_array_index (all, i);
		const gchar       *name = _lrg_place_component_get_name (place);
		gpointer           users = NULL;

		if (name != NULL && g_hash_table_lookup_extended (known, name, NULL, &users))
		{
			_lrg_place_component_join (place, self->life, lrg_life_find_place (self->life, name));
			_lrg_place_component_set_users (place, GPOINTER_TO_UINT (users));
			(void) g_hash_table_remove (known, name);
		}
		else
			_lrg_place_component_join (place, NULL, 0);
	}
	{
		g_autoptr(GList) rest = g_list_sort (g_hash_table_get_keys (known), (GCompareFunc) strcmp);
		GList           *one;

		for (one = rest; one != NULL; one = one->next)
			(void) lrg_life_remove_place (self->life, lrg_life_find_place (self->life, one->data));
	}
	if (n_doors != doors->len && !self->from_save)
	{
		g_set_error_literal (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE, "it is of another number of doors");
		return FALSE;
	}
	for (i = 0; i < n_doors; i++)
	{
		/* those of a game that was saved before its level changed stay as they are */
		g_autoptr(LrgDoorComponent) nobody = n_doors != doors->len ? lrg_door_component_new () : NULL;

		if (!lrg_sim_stateful_load_state (nobody != NULL ? LRG_SIM_STATEFUL (nobody) : g_ptr_array_index (doors, i), buffer, error))
			return FALSE;
	}
	return TRUE;
}

static gboolean
load_level (LrgLifeComponent  *self,
            LrgStateBuffer    *buffer,
            GError           **error)
{
	LrgNavCrowd       *crowd = self->home != NULL ? lrg_world3d_get_nav_crowd (self->home) : NULL;
	const guint32      n = lrg_state_buffer_read_uint32 (buffer);
	g_autoptr(GError)  why = NULL;
	guint32            agents;
	guint              i;

	for (i = 0; i < n && lrg_state_buffer_check (buffer, NULL); i++)
	{
		const guint           id = lrg_state_buffer_read_uint32 (buffer);
		LrgCreatureComponent *creature = find_component (self, id);

		if (_lrg_creature_component_load (creature, buffer, &why))
			continue;
		/* a game that was saved before its trees were changed: it begins them anew */
		if (creature == NULL || !self->from_save || !lrg_state_buffer_check (buffer, NULL))
		{
			g_propagate_error (error, g_steal_pointer (&why));
			return FALSE;
		}
		lrg_debug (LRG_LOG_DOMAIN_CORE, "life3d: %s", why->message);
		g_clear_error (&why);
	}
	agents = lrg_state_buffer_read_uint32 (buffer);
	if (agents > 0)
	{
		g_autoptr(GBytes) state = lrg_state_buffer_read_data (buffer);

		if (state != NULL && crowd != NULL && lrg_nav_crowd_get_n_agents (crowd) == agents)
		{
			g_autoptr(LrgStateBuffer) own = lrg_state_buffer_new_from_bytes (state);

			(void) lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (crowd), own, &why);
		}
		else if (state != NULL && self->from_save)
		{
			/* of those there were some are gone: the others ask for their way again */
			g_autoptr(GPtrArray) all = list_creatures (self);

			for (i = 0; i < all->len; i++)
				_lrg_creature_component_set_down (g_ptr_array_index (all, i));
		}
		else
			g_set_error_literal (&why, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE, "it is of another number of agents");
	}
	if (why == NULL)
		(void) lrg_state_buffer_check (buffer, &why);
	if (why != NULL)
	{
		g_set_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE, "the state of the creatures in the level: %s", why->message);
		return FALSE;
	}
	return TRUE;
}

static void
lrg_life_component_save_state (LrgSimStateful *stateful,
                               LrgStateBuffer *buffer)
{
	LrgLifeComponent   *self = LRG_LIFE_COMPONENT (stateful);
	LrgWorld3D         *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	g_autoptr(GVariant) sky = NULL;
	g_autoptr(GVariant) plain = NULL;

	if (world != NULL && lrg_life_component_find (world) == self)
		gather (self, world);
	lrg_state_buffer_write_boolean (buffer, self->ready);
	lrg_state_buffer_write_boolean (buffer, self->weather != NULL);
	if (self->weather != NULL)
	{
		sky = lrg_weather_field_save_state (self->weather);
		/* the same bytes on every machine */
		plain = G_BYTE_ORDER == G_BIG_ENDIAN ? g_variant_byteswap (sky) : g_variant_get_normal_form (sky);
		lrg_state_buffer_write_data (buffer, g_variant_get_data (plain), g_variant_get_size (plain));
	}
	_lrg_life_watch_save (self->watch, buffer);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->life), buffer);
	lrg_state_buffer_write_boolean (buffer, self->land != NULL);
	if (self->land != NULL)
	{
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->land), buffer);
		save_bodies (self, buffer);
	}
	save_places (self, buffer);
	save_level (self, buffer);
}

static gboolean
read_all (LrgLifeComponent  *self,
          LrgStateBuffer    *buffer,
          GError           **error)
{
	LrgWorld3D        *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	g_autoptr(GVariant) before = NULL;
	g_autoptr(GVariant) sky = NULL;
	g_autoptr(GArray)  fires = NULL;
	g_autoptr(GByteArray) lamps = NULL;
	gboolean           ready;
	gdouble            waited = 0.0;

	if (world != NULL && lrg_life_component_find (world) == self)
		gather (self, world);
	ready = lrg_state_buffer_read_boolean (buffer);
	if (lrg_state_buffer_read_boolean (buffer) != (self->weather != NULL))
	{
		g_set_error_literal (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE, "this is no state of a level with such weather");
		return FALSE;
	}
	if (self->weather != NULL)
	{
		g_autoptr(GBytes)   bytes = lrg_state_buffer_read_data (buffer);
		g_autoptr(GVariant) plain = NULL;

		before = lrg_weather_field_save_state (self->weather);
		if (bytes != NULL)
			plain = g_variant_ref_sink (g_variant_new_from_bytes (g_variant_get_type (before), bytes, FALSE));
		if (plain != NULL)
			sky = G_BYTE_ORDER == G_BIG_ENDIAN ? g_variant_byteswap (plain) : g_variant_get_normal_form (plain);
		if (sky == NULL || !lrg_weather_field_restore_state (self->weather, sky, error))
		{
			if (error != NULL && *error == NULL)
				g_set_error_literal (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE, "the state of the weather is damaged");
			return FALSE;
		}
	}
	fires = _lrg_life_watch_read (buffer, &waited, &lamps);
	if (fires == NULL)
		g_set_error_literal (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE, "the state of the fires and lamps is damaged");
	if (fires == NULL || !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->life), buffer, error))
	{
		if (before != NULL)
			(void) lrg_weather_field_restore_state (self->weather, before, NULL);
		return FALSE;
	}
	_lrg_life_watch_take (self->watch, fires, lamps, waited);
	self->ready = ready;
	if (lrg_state_buffer_read_boolean (buffer) != (self->land != NULL))
	{
		g_set_error_literal (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE, "it is of a level with other regions");
		return FALSE;
	}
	if (self->land != NULL && !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->land), buffer, error))
		return FALSE;
	find_again (self);
	if (self->land != NULL && !load_bodies (self, buffer, error))
		return FALSE;
	return load_places (self, buffer, error) && load_level (self, buffer, error);
}

static gboolean
lrg_life_component_load_state (LrgSimStateful  *stateful,
                               LrgStateBuffer  *buffer,
                               GError         **error)
{
	LrgLifeComponent          *self = LRG_LIFE_COMPONENT (stateful);
	g_autoptr(LrgStateBuffer)  before = lrg_state_buffer_new ();

	if (_lrg_life_is_told (self->life))
	{
		g_set_error_literal (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE, "a server says who lives here");
		return FALSE;
	}
	/* the life loads whole or not at all, but what comes after it can still be wrong */
	lrg_life_component_save_state (stateful, before);
	if (read_all (self, buffer, error))
		return TRUE;
	lrg_state_buffer_rewind (before);
	(void) read_all (self, before, NULL);
	return FALSE;
}

static void
lrg_life_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_life_component_get_state_id;
	iface->save_state = lrg_life_component_save_state;
	iface->load_state = lrg_life_component_load_state;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_life_component_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgLifeComponent *self = LRG_LIFE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_DATE:
		g_value_set_string (value, self->date);
		break;
	case PROP_HOUR:
		g_value_set_float (value, self->hour);
		break;
	case PROP_DAY_LENGTH:
		g_value_set_float (value, self->day_length);
		break;
	case PROP_CLIMATE:
		g_value_set_string (value, self->climate);
		break;
	case PROP_WIND:
		g_value_set_string (value, self->wind);
		break;
	case PROP_SPECIES:
		g_value_set_string (value, self->species);
		break;
	case PROP_CHANGING:
		g_value_set_boolean (value, self->changing);
		break;
	case PROP_SEED:
		g_value_set_uint (value, self->seed);
		break;
	case PROP_DETERMINISTIC:
		g_value_set_boolean (value, self->deterministic);
		break;
	case PROP_BODIES:
		g_value_set_string (value, self->bodies);
		break;
	case PROP_EYES:
		g_value_set_string (value, self->eyes);
		break;
	case PROP_ANIMALS_NEAR:
		g_value_set_float (value, self->animals_near);
		break;
	case PROP_ANIMALS_FAR:
		g_value_set_float (value, self->animals_far);
		break;
	case PROP_ANIMALS_MOST:
		g_value_set_uint (value, self->animals_most);
		break;
	case PROP_HUNTED_SHARE:
		g_value_set_float (value, self->hunted_share);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_life_component_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgLifeComponent *self = LRG_LIFE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_DATE:
		(void) g_set_str (&self->date, g_value_get_string (value));
		set_clock (self);
		break;
	case PROP_HOUR:
		self->hour = g_value_get_float (value);
		set_clock (self);
		break;
	case PROP_DAY_LENGTH:
		self->day_length = g_value_get_float (value);
		lrg_world_clock_set_day_length (lrg_life_component_get_clock (self), (gdouble) self->day_length);
		break;
	case PROP_CLIMATE:
	{
		const gchar          *name = g_value_get_string (value);
		g_autoptr(LrgClimate) climate = lrg_climate_new (name != NULL && *name != '\0' ? name : NULL);

		if (climate == NULL)
		{
			g_warning ("LrgLifeComponent: there is no climate \"%s\"", name);
			break;
		}
		(void) g_set_str (&self->climate, name);
		lrg_outdoors_set_climate (lrg_life_get_outdoors (self->life), climate);
		break;
	}
	case PROP_WIND:
		(void) g_set_str (&self->wind, g_value_get_string (value));
		set_wind (self);
		if (self->weather != NULL)
			set_weather (self);
		break;
	case PROP_SPECIES:
		(void) g_set_str (&self->species, g_value_get_string (value));
		break;
	case PROP_CHANGING:
		self->changing = g_value_get_boolean (value);
		set_weather (self);
		break;
	case PROP_SEED:
		self->seed = g_value_get_uint (value);
		lrg_life_set_seed (self->life, self->seed);
		if (self->weather != NULL)
			set_weather (self);
		break;
	case PROP_DETERMINISTIC:
		self->deterministic = g_value_get_boolean (value);
		break;
	case PROP_BODIES:
		(void) g_set_str (&self->bodies, g_value_get_string (value));
		g_hash_table_remove_all (self->moulds);
		break;
	case PROP_EYES:
		(void) g_set_str (&self->eyes, g_value_get_string (value));
		break;
	case PROP_ANIMALS_NEAR:
		self->animals_near = g_value_get_float (value);
		set_reach (self);
		break;
	case PROP_ANIMALS_FAR:
		self->animals_far = g_value_get_float (value);
		set_reach (self);
		break;
	case PROP_ANIMALS_MOST:
		self->animals_most = g_value_get_uint (value);
		set_reach (self);
		break;
	case PROP_HUNTED_SHARE:
		self->hunted_share = g_value_get_float (value);
		set_reach (self);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_life_component_dispose (GObject *object)
{
	LrgLifeComponent *self = LRG_LIFE_COMPONENT (object);

	let_go (self, TRUE);
	(void) g_signal_handlers_disconnect_by_data (self->life, self);
	lrg_life_set_look (self->life, NULL, NULL, NULL);
	lrg_life_set_light (self->life, NULL, NULL, NULL);
	G_OBJECT_CLASS (lrg_life_component_parent_class)->dispose (object);
}

static void
lrg_life_component_finalize (GObject *object)
{
	LrgLifeComponent *self = LRG_LIFE_COMPONENT (object);

	g_clear_object (&self->weather);
	_lrg_life_watch_free (self->watch);
	g_object_unref (self->life);
	g_free (self->date);
	g_free (self->climate);
	g_free (self->wind);
	g_free (self->species);
	g_free (self->read);
	g_free (self->save_id);
	g_free (self->saved);
	g_free (self->bodies);
	g_free (self->eyes);
	g_hash_table_unref (self->moulds);
	g_hash_table_unref (self->regions);
	G_OBJECT_CLASS (lrg_life_component_parent_class)->finalize (object);
}

static void
lrg_life_component_class_init (LrgLifeComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);

	object_class->get_property = lrg_life_component_get_property;
	object_class->set_property = lrg_life_component_set_property;
	object_class->dispose = lrg_life_component_dispose;
	object_class->finalize = lrg_life_component_finalize;
	component_class->fixed_update = lrg_life_component_fixed_update;
	component_class->world_exited = lrg_life_component_world_exited;

	/**
	 * LrgLifeComponent:date:
	 *
	 * The day on which the level begins, as 2026-06-15.  Setting it sets the clock.
	 *
	 * Since: 0.43
	 */
	props[PROP_DATE] = g_param_spec_string ("date", NULL, "The day it begins (2026-06-15)", "2026-06-15", G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgLifeComponent:hour:
	 *
	 * The hour at which the level begins, 13.5 for half past one.  Setting it sets the
	 * clock.
	 *
	 * Since: 0.43
	 */
	props[PROP_HOUR] = g_param_spec_float ("hour", NULL, "The hour it begins", 0.0f, 23.9999f, 8.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgLifeComponent:day-length:
	 *
	 * How many seconds a day of the level takes: 86400 for as long as ours.
	 *
	 * Since: 0.43
	 */
	props[PROP_DAY_LENGTH] = g_param_spec_float ("day-length", NULL, "Seconds that a day takes", 1.0f, 8640000.0f, 1200.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgLifeComponent:climate:
	 *
	 * How warm, wet and sunny the year is: a name that lrg_climate_new() knows.
	 *
	 * Since: 0.43
	 */
	props[PROP_CLIMATE] = g_param_spec_string ("climate", NULL, "country, town, sea, desert, jungle, arctic, ...", "country", G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgLifeComponent:wind:
	 *
	 * The wind 10 m over open land, m/s along x and z, as "3 -1".
	 *
	 * Since: 0.43
	 */
	props[PROP_WIND] = g_param_spec_string ("wind", NULL, "Metres a second along x and z", "2 0", G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgLifeComponent:species:
	 *
	 * Files of species (`.creature.yaml`) that the level has, with semicolons between
	 * them.
	 *
	 * Since: 0.43
	 */
	props[PROP_SPECIES] = g_param_spec_string ("species", NULL, "Files of species, a semicolon between two", NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgLifeComponent:changing:
	 *
	 * Whether the weather changes from hour to hour, by an #LrgWeatherField of 32 km that
	 * goes by #LrgLifeComponent:seed.  Off, clouds and rain are the mean of the climate.
	 *
	 * Since: 0.43
	 */
	props[PROP_CHANGING] = g_param_spec_boolean ("changing", NULL, "Whether the weather changes", FALSE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgLifeComponent:seed:
	 *
	 * What is left to chance goes by it.
	 *
	 * Since: 0.43
	 */
	props[PROP_SEED] = g_param_spec_uint ("seed", NULL, "What chance goes by", 0, G_MAXUINT32, 1, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgLifeComponent:deterministic:
	 *
	 * Whether the same input gives the same bytes on every machine, for rollback and
	 * replays.  All creatures then think as often as those near the camera.
	 *
	 * Since: 0.43
	 */
	props[PROP_DETERMINISTIC] = g_param_spec_boolean ("deterministic", NULL, "Whether it takes nothing from the camera, for rollback", FALSE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgLifeComponent:bodies:
	 *
	 * How the animals of `region3d` look: a prefab for each species, as
	 * "deer=prefabs/deer.rprefab; wolf=prefabs/wolf.rprefab".  "deer; wolf" takes those
	 * that come with the engine.
	 *
	 * Since: 0.43
	 */
	props[PROP_BODIES] = g_param_spec_string ("bodies", NULL, "Prefabs of animals (deer=deer.rprefab; wolf=...)", NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgLifeComponent:eyes:
	 *
	 * The names of the entities around which all is near, with ; between them.  Without
	 * any it is the camera, and in a #LrgLifeComponent:deterministic level nothing.
	 *
	 * Since: 0.43
	 */
	props[PROP_EYES] = g_param_spec_string ("eyes", NULL, "Entities that players are (names, ; between); empty for the camera", NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgLifeComponent:animals-near:
	 *
	 * How near one has to come to a `region3d` for its animals to be creatures, m.
	 *
	 * Since: 0.43
	 */
	props[PROP_ANIMALS_NEAR] = g_param_spec_float ("animals-near", NULL, "Nearer to a region its animals are there, m", 0.0f, 1e5f, 600.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgLifeComponent:animals-far:
	 *
	 * How far away they are only counted again, m; more than
	 * #LrgLifeComponent:animals-near.
	 *
	 * Since: 0.43
	 */
	props[PROP_ANIMALS_FAR] = g_param_spec_float ("animals-far", NULL, "Farther away they are only counted, m", 1.0f, 1e6f, 800.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgLifeComponent:animals-most:
	 *
	 * How many animals of regions are there at once at the most.
	 *
	 * Since: 0.43
	 */
	props[PROP_ANIMALS_MOST] = g_param_spec_uint ("animals-most", NULL, "How many animals of regions are there at once", 0, LRG_LIFE_MOST, 200, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgLifeComponent:hunted-share:
	 *
	 * How much of their food hunters take from the animals of regions; the rest is small
	 * game that nobody counts.
	 *
	 * Since: 0.43
	 */
	props[PROP_HUNTED_SHARE] = g_param_spec_float ("hunted-share", NULL, "How much of their food hunters take from counted animals", 0.0f, 1.0f, 0.5f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, props);
}

static void
lrg_life_component_init (LrgLifeComponent *self)
{
	g_autoptr(LrgClimate) climate = lrg_climate_new ("country");

	self->life = lrg_life_new (NULL);
	self->watch = _lrg_life_watch_new (self->life);
	self->date = g_strdup ("2026-06-15");
	self->hour = 8.0f;
	self->day_length = 1200.0f;
	self->climate = g_strdup ("country");
	self->wind = g_strdup ("2 0");
	self->seed = 1;
	self->regions = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	self->moulds = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, unref_node);
	self->animals_near = 600.0f;
	self->animals_far = 800.0f;
	self->animals_most = 200;
	self->hunted_share = 0.5f;
	lrg_life_set_seed (self->life, self->seed);
	lrg_outdoors_set_climate (lrg_life_get_outdoors (self->life), climate);
	lrg_world_clock_set_day_length (lrg_life_component_get_clock (self), (gdouble) self->day_length);
	set_clock (self);
	set_wind (self);
	lrg_life_set_look (self->life, look, self, NULL);
	lrg_life_set_light (self->life, shine, self, NULL);
	g_signal_connect (self->life, "action-changed", G_CALLBACK (on_action), self);
	g_signal_connect (self->life, "died", G_CALLBACK (on_died), self);
	g_signal_connect (self->life, "called", G_CALLBACK (on_called), self);
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgLifeComponent *
lrg_life_component_new (void)
{
	return g_object_new (LRG_TYPE_LIFE_COMPONENT, NULL);
}
