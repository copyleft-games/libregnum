/* lrg-ground-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ground that gives in a level.
 *
 * Wheels ask the ground itself.  All other bodies meet heightfields: the area is cut into
 * blocks, each a static body, and where a tile of the ground is another than it was its
 * heights are changed in place.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <raylib.h>

#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-physics-shape.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../automotive/lrg-vehicle-systems.h"
#include "../life/lrg-life-component.h"
#include "../life/lrg-outdoors.h"
#include "../life/lrg-world-clock.h"
#include "../landscape/lrg-landscape-component-private.h"
#include "../world3d/components/lrg-terrain-component-private.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-ground-blast.h"
#include "lrg-ground-component-private.h"
#include "lrg-ground-dirt-private.h"
#include "lrg-ground-draw-private.h"
#include "lrg-ground-private.h"
#include "lrg-ground-shape.h"
#include "lrg-ground-soles-private.h"
#include "lrg-ground-weather.h"

#define TILE        32          /* columns of a tile of LrgGround */
#define BLOCK       64          /* columns along a side of a body, at least */
#define MOST_BLOCKS 1024u
#define MOST_SIDE   4096.0f     /* m */
#define WEATHER     192u        /* columns that weather works out in a step, a tenth of a ms */
#define STRIP       64          /* columns along x whose bodies are told in a step that snow */
#define STRIP_ROWS  16          /* fell on the field, and along z */
#define OPEN        500.0       /* m above the field where nothing is in the way of the sky */

/* ==========================================================================
 * LrgGroundPatchComponent
 * ========================================================================== */

struct _LrgGroundPatchComponent
{
	LrgComponent parent_instance;

	LrgGroundSoilKind soil;
	gfloat            depth;
	gfloat            size[2];
	gfloat            blend;
};

G_DEFINE_ENUM_TYPE (LrgGroundDrawing, lrg_ground_drawing,
                    G_DEFINE_ENUM_VALUE (LRG_GROUND_DRAWING_NONE, "none"),
                    G_DEFINE_ENUM_VALUE (LRG_GROUND_DRAWING_TOUCHED, "touched"),
                    G_DEFINE_ENUM_VALUE (LRG_GROUND_DRAWING_ALL, "all"))

G_DEFINE_FINAL_TYPE (LrgGroundPatchComponent, lrg_ground_patch_component, LRG_TYPE_COMPONENT)

enum
{
	PATCH_0,
	PATCH_SOIL,
	PATCH_DEPTH,
	PATCH_SIZE_X,
	PATCH_SIZE_Z,
	PATCH_BLEND,
	PATCH_N
};

static GParamSpec *patch_props[PATCH_N];

static void
lrg_ground_patch_component_get_property (GObject    *object,
                                         guint       prop_id,
                                         GValue     *value,
                                         GParamSpec *pspec)
{
	LrgGroundPatchComponent *self = LRG_GROUND_PATCH_COMPONENT (object);

	switch (prop_id)
	{
	case PATCH_SOIL: g_value_set_enum (value, self->soil); break;
	case PATCH_DEPTH: g_value_set_float (value, self->depth); break;
	case PATCH_SIZE_X: g_value_set_float (value, self->size[0]); break;
	case PATCH_SIZE_Z: g_value_set_float (value, self->size[1]); break;
	case PATCH_BLEND: g_value_set_float (value, self->blend); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_ground_patch_component_set_property (GObject      *object,
                                         guint         prop_id,
                                         const GValue *value,
                                         GParamSpec   *pspec)
{
	LrgGroundPatchComponent *self = LRG_GROUND_PATCH_COMPONENT (object);

	switch (prop_id)
	{
	case PATCH_SOIL: self->soil = g_value_get_enum (value); break;
	case PATCH_DEPTH: self->depth = g_value_get_float (value); break;
	case PATCH_SIZE_X: self->size[0] = g_value_get_float (value); break;
	case PATCH_SIZE_Z: self->size[1] = g_value_get_float (value); break;
	case PATCH_BLEND: self->blend = g_value_get_float (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static gboolean
lrg_ground_patch_component_get_bounds (LrgComponent     *component,
                                       LrgBoundingBox3D *out_local)
{
	LrgGroundPatchComponent *self = LRG_GROUND_PATCH_COMPONENT (component);

	out_local->min.x = -0.5f * self->size[0];
	out_local->max.x = 0.5f * self->size[0];
	out_local->min.z = -0.5f * self->size[1];
	out_local->max.z = 0.5f * self->size[1];
	out_local->min.y = -self->depth;
	out_local->max.y = 0.0f;
	return TRUE;
}

static void
lrg_ground_patch_component_class_init (LrgGroundPatchComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_ground_patch_component_get_property;
	object_class->set_property = lrg_ground_patch_component_set_property;
	LRG_COMPONENT_CLASS (klass)->get_bounds = lrg_ground_patch_component_get_bounds;

	/**
	 * LrgGroundPatchComponent:soil:
	 *
	 * What it is.
	 *
	 * Since: 0.47
	 */
	patch_props[PATCH_SOIL] = g_param_spec_enum ("soil", NULL, "What it is", LRG_TYPE_GROUND_SOIL_KIND, LRG_GROUND_SOIL_MUD, rw);

	/**
	 * LrgGroundPatchComponent:depth:
	 *
	 * How thick it lies, in metres.
	 *
	 * Since: 0.47
	 */
	patch_props[PATCH_DEPTH] = g_param_spec_float ("depth", NULL, "How thick (m)", 0.0f, 50.0f, 0.3f, rw);

	/**
	 * LrgGroundPatchComponent:size-x:
	 *
	 * Metres along the x of its entity.
	 *
	 * Since: 0.47
	 */
	patch_props[PATCH_SIZE_X] = g_param_spec_float ("size-x", NULL, "Along x (m)", 0.0f, MOST_SIDE, 10.0f, rw);

	/**
	 * LrgGroundPatchComponent:size-z:
	 *
	 * Metres along the z of its entity.
	 *
	 * Since: 0.47
	 */
	patch_props[PATCH_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Along z (m)", 0.0f, MOST_SIDE, 10.0f, rw);

	/**
	 * LrgGroundPatchComponent:blend:
	 *
	 * Metres inside its edge over which it gets as thick as it is.
	 *
	 * Since: 0.47
	 */
	patch_props[PATCH_BLEND] = g_param_spec_float ("blend", NULL, "Runs out over (m)", 0.0f, MOST_SIDE, 1.0f, rw);
	g_object_class_install_properties (object_class, PATCH_N, patch_props);
}

static void
lrg_ground_patch_component_init (LrgGroundPatchComponent *self)
{
	self->soil = LRG_GROUND_SOIL_MUD;
	self->depth = 0.3f;
	self->size[0] = self->size[1] = 10.0f;
	self->blend = 1.0f;
}

LrgGroundPatchComponent *
lrg_ground_patch_component_new (LrgGroundSoilKind soil,
                                gfloat            depth)
{
	return g_object_new (LRG_TYPE_GROUND_PATCH_COMPONENT, "soil", soil, "depth", depth, NULL);
}

/* ==========================================================================
 * LrgGroundComponent
 * ========================================================================== */

/* A patch as it lay when the level began */
typedef struct
{
	guint   soil;
	gdouble depth;
	gdouble blend;
	gdouble half[2];
	gdouble at[2];
	gdouble x[2];                /* where its x points, in the plane */
	gdouble z[2];
} Patch;

typedef struct
{
	gint     column;
	gint     row;
	guint    revision;
	gboolean seen;
} Known;

struct _LrgGroundComponent
{
	LrgComponent parent_instance;

	/* as set */
	gfloat            size[2];
	gfloat            cell;
	gfloat            sole_cell;  /* the same for feet; 0: they leave nothing */
	LrgGroundSoilKind soil;
	gfloat            depth;
	gfloat            firmness;
	gchar            *terrain_name;
	gchar            *shaped;    /* file of a LrgGroundShape */
	LrgGroundShape   *given;     /* instead of that file */
	gboolean          solid;
	LrgGroundDrawing  drawn;
	gboolean          prints;
	gfloat            spray;
	gboolean          weather;
	gboolean          outdoors;
	gfloat            weather_speed;
	gfloat            temperature; /* K */
	gfloat            humidity;
	gfloat            rain;        /* mm/h, as snowfall */
	gfloat            snowfall;
	gfloat            sun;         /* W/m2 */
	gfloat            wind;        /* m/s */
	gdouble           raining;     /* mm/h now, for who draws */

	LrgWorld3D          *world;    /* not owned */
	LrgTerrainComponent   *terrain;    /* weak: it lies in this, */
	LrgLandscapeComponent *landscape;  /* or in this (weak) */
	LrgGround           *ground;
	LrgGroundEjecta     *ejecta;   /* NULL until something blew up */
	LrgGroundDraw       *draw;     /* NULL until something is to be seen */
	LrgGroundDirt       *dirt;     /* on vehicles */
	LrgGroundSoles      *soles;    /* NULL until somebody stepped on it */
	GArray              *patches;  /* Patch */
	gdouble              height;
	gint                 low[2];   /* of its first column */
	gint                 high[2];  /* of its last */

	guint                block;    /* columns along a side of a body */
	guint                blocks[2];
	GArray              *bodies;   /* guint, row by row */
	GPtrArray           *shapes;   /* of those, or NULL */
	gfloat               scale[2]; /* 1 / that of the terrain */
	gfloat               stretch;  /* its scale upwards */
	gfloat               origin[3];
	GArray              *known;    /* Known: what the bodies have been told */
	guint                lift;     /* the height of the untouched field that they are told of */
	guint                strip;    /* which part is next, */
	guint                strips;   /* and how many are left */
	gboolean             refused;
	GBytes              *saved;
	GBytes              *saved_soles;
	gchar               *save_id;
};

static void lrg_ground_component_stateful_init (LrgSimStatefulInterface *iface);
static void lrg_ground_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgGroundComponent, lrg_ground_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_ground_component_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_ground_component_saveable_init))

enum
{
	PROP_0,
	PROP_SIZE_X,
	PROP_SIZE_Z,
	PROP_CELL,
	PROP_SOLE_CELL,
	PROP_SOIL,
	PROP_DEPTH,
	PROP_FIRMNESS,
	PROP_TERRAIN,
	PROP_SOLID,
	PROP_DRAWN,
	PROP_PRINTS,
	PROP_SPRAY,
	PROP_SHAPED,
	PROP_WEATHER,
	PROP_OUTDOORS,
	PROP_WEATHER_SPEED,
	PROP_TEMPERATURE,
	PROP_HUMIDITY,
	PROP_RAIN,
	PROP_SNOWFALL,
	PROP_SUN,
	PROP_WIND,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* What is there by nature: the soil of the component, and the patches on it. */
static void
find_cover (gdouble         x,
            gdouble         z,
            LrgGroundCover *out,
            gpointer        user_data)
{
	LrgGroundComponent *self = user_data;
	const gdouble       more = 0.5 * lrg_ground_get_cell (self->ground);
	gfloat              height = (gfloat) self->height;
	guint               n = 0;
	guint               i;

	if (self->terrain != NULL)
	{
		LrgTerrainAsset *asset = lrg_terrain_component_get_asset (self->terrain);

		/* it is not turned, or it would not have been taken: no ray is needed */
		if (asset != NULL && lrg_terrain_asset_sample_height (asset, ((gfloat) x - self->origin[0]) * self->scale[0], ((gfloat) z - self->origin[2]) * self->scale[1], &height))
			height = self->origin[1] + self->stretch * height;
		else
			height = (gfloat) self->height;
	}
	else if (self->landscape != NULL && !lrg_landscape_component_height_at (self->landscape, (gfloat) x, (gfloat) z, &height))
		height = (gfloat) self->height;
	out->surface = height;
	out->n_layers = 0;
	/* past its edge there is nothing that gives */
	if (x < self->low[0] * 2.0 * more - more || x > self->high[0] * 2.0 * more + more || z < self->low[1] * 2.0 * more - more || z > self->high[1] * 2.0 * more + more)
		return;
	if (self->depth > 0.0f)
	{
		out->soils[n] = self->soil;
		out->thickness[n++] = self->depth;
	}
	for (i = 0; i < self->patches->len; i++)
	{
		const Patch  *patch = &g_array_index (self->patches, Patch, i);
		const gdouble dx = x - patch->at[0];
		const gdouble dz = z - patch->at[1];
		const gdouble in_x = patch->half[0] - fabs (dx * patch->x[0] + dz * patch->x[1]);
		const gdouble in_z = patch->half[1] - fabs (dx * patch->z[0] + dz * patch->z[1]);
		const gdouble in = MIN (in_x, in_z);
		gdouble       thick = patch->depth;

		if (in <= 0.0)
			continue;
		if (in < patch->blend)
		{
			const gdouble u = in / patch->blend;

			thick *= u * u * (3.0 - 2.0 * u);
		}
		if (thick < 1e-3)
			continue;
		if (n > 0 && out->soils[n - 1] == patch->soil)
			out->thickness[n - 1] += thick;
		else if (n < G_N_ELEMENTS (out->soils))
		{
			out->soils[n] = patch->soil;
			out->thickness[n++] = thick;
		}
		else
		{
			/* no room for more kinds: it takes the place of the top one */
			out->soils[n - 1] = patch->soil;
			out->thickness[n - 1] += thick;
		}
	}
	out->n_layers = n;
}

static gboolean
is_wanted (LrgGroundComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	if (entity == NULL || self->refused || !lrg_component_get_enabled (LRG_COMPONENT (self)) || !lrg_entity3d_is_active_in_hierarchy (entity))
		return FALSE;
	/* it is there because it was put there: only a word against it switches it off */
	return lrg_vehicle_system_is_on (G_OBJECT (entity), LRG_VEHICLE_PRESET_UNSAID, LRG_VEHICLE_SYSTEM_GROUND);
}

static void
drop_bodies (LrgGroundComponent *self,
             LrgDynamicsWorld   *physics)
{
	guint i;

	if (physics != NULL && self->world != NULL)
		for (i = 0; i < self->bodies->len; i++)
			if (g_array_index (self->bodies, guint, i) != LRG_PHYSICS_NO_BODY)
				_lrg_physics_body_destroy (self->world, physics, g_array_index (self->bodies, guint, i));
	g_array_set_size (self->bodies, 0);
	g_ptr_array_set_size (self->shapes, 0);
	g_array_set_size (self->known, 0);
	self->strips = 0;
}

static void
stop_drawing (LrgGroundComponent *self)
{
	if (self->terrain != NULL)
		_lrg_terrain_component_set_ground_renderer (self->terrain, NULL);
	if (self->landscape != NULL)
		_lrg_landscape_component_set_ground_renderer (self->landscape, NULL);
	g_clear_pointer (&self->draw, _lrg_ground_draw_free);
}

static void
forget_ground (LrgGroundComponent *self)
{
	stop_drawing (self);
	drop_bodies (self, self->world != NULL ? lrg_world3d_get_physics (self->world) : NULL);
	if (self->terrain != NULL)
		_lrg_terrain_component_set_cut (self->terrain, NULL, NULL);
	g_clear_weak_pointer (&self->terrain);
	if (self->landscape != NULL)
		(void) _lrg_landscape_component_set_cut (self->landscape, NULL, NULL);
	g_clear_weak_pointer (&self->landscape);
	g_clear_object (&self->ejecta);
	g_clear_pointer (&self->soles, _lrg_ground_soles_free);
	g_clear_object (&self->ground);
	g_array_set_size (self->patches, 0);
}

static void
find_patches (LrgGroundComponent *self)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_GROUND_PATCH_COMPONENT);
	guint                i;

	for (i = 0; all != NULL && i < all->len; i++)
	{
		LrgGroundPatchComponent *is = g_ptr_array_index (all, i);
		LrgEntity3D             *entity = lrg_component_get_entity (LRG_COMPONENT (is));
		gfloat                   m[16];
		gdouble                  sizes[2];
		Patch                    patch;

		if (entity == NULL || !lrg_component_get_enabled (LRG_COMPONENT (is)) || !lrg_entity3d_is_active_in_hierarchy (entity))
			continue;
		lrg_entity3d_get_world_matrix (entity, m);
		sizes[0] = sqrt ((gdouble) m[0] * m[0] + (gdouble) m[2] * m[2]);
		sizes[1] = sqrt ((gdouble) m[8] * m[8] + (gdouble) m[10] * m[10]);
		if (!(sizes[0] > 1e-6) || !(sizes[1] > 1e-6))
			continue;
		patch.soil = is->soil;
		patch.depth = is->depth;
		patch.blend = is->blend;
		patch.half[0] = 0.5 * is->size[0] * sizes[0];
		patch.half[1] = 0.5 * is->size[1] * sizes[1];
		patch.at[0] = m[12];
		patch.at[1] = m[14];
		patch.x[0] = m[0] / sizes[0];
		patch.x[1] = m[2] / sizes[0];
		patch.z[0] = m[8] / sizes[1];
		patch.z[1] = m[10] / sizes[1];
		g_array_append_val (self->patches, patch);
	}
}

/* A LrgTerrainComponent or a LrgLandscapeComponent, by the name of its entity. */
static LrgComponent *
find_terrain (LrgGroundComponent *self)
{
	guint                i;
	guint                k;

	if (self->terrain_name == NULL || *self->terrain_name == '\0')
		return NULL;
	for (k = 0; k < 2u; k++)
	{
		g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (self->world, k == 0 ? LRG_TYPE_TERRAIN_COMPONENT : LRG_TYPE_LANDSCAPE_COMPONENT);

		for (i = 0; all != NULL && i < all->len; i++)
		{
			LrgComponent *is = g_ptr_array_index (all, i);
			LrgEntity3D  *entity = lrg_component_get_entity (is);

			if (entity != NULL && g_strcmp0 (lrg_entity3d_get_name (entity), self->terrain_name) == 0 &&
			    (k == 1u || lrg_terrain_component_get_asset (LRG_TERRAIN_COMPONENT (is)) != NULL))
				return is;
		}
	}
	g_warning ("ground3d: no terrain is called '%s': the ground is flat", self->terrain_name);
	return NULL;
}

/* What was shaped by hand is there before the first step, and nature for all that comes
 * after.  A file that is damaged changes nothing. */
static void
put_shape (LrgGroundComponent *self)
{
	g_autoptr(LrgGroundShape) shape = NULL;
	g_autoptr(GError)         error = NULL;

	if (self->given != NULL)
		shape = g_object_ref (self->given);
	else if (self->shaped == NULL || *self->shaped == '\0')
		return;
	else
		shape = lrg_ground_shape_new_from_file (self->shaped, &error);
	if (shape == NULL || !lrg_ground_set_shape (self->ground, shape, &error))
		g_warning ("ground3d: it is not shaped: %s", error->message);
}

static gboolean
ensure_ground (LrgGroundComponent *self)
{
	LrgComponent        *terrain;
	gfloat               place[3];
	gdouble              low[2];
	gdouble              high[2];
	guint                i;

	if (self->ground != NULL)
		return TRUE;
	if (self->world == NULL || !is_wanted (self))
		return FALSE;
	{
		/* a second one would fight with the first for every wheel */
		g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_GROUND_COMPONENT);

		for (i = 0; all != NULL && i < all->len; i++)
			if (g_ptr_array_index (all, i) != self && LRG_GROUND_COMPONENT (g_ptr_array_index (all, i))->ground != NULL)
			{
				g_warning ("ground3d: the level has one already");
				self->refused = TRUE;
				return FALSE;
			}
	}
	lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (self)), place);
	self->height = place[1];
	for (i = 0; i < 2u; i++)
	{
		low[i] = place[2u * i] - 0.5 * self->size[i];
		high[i] = place[2u * i] + 0.5 * self->size[i];
	}
	terrain = find_terrain (self);
	if (terrain != NULL && LRG_IS_LANDSCAPE_COMPONENT (terrain))
	{
		if (_lrg_landscape_component_set_cut (LRG_LANDSCAPE_COMPONENT (terrain), low, high))
			g_set_weak_pointer (&self->landscape, LRG_LANDSCAPE_COMPONENT (terrain));
		else
			g_warning ("ground3d: the landscape '%s' does not reach so far, or has no file: the ground is flat", self->terrain_name);
	}
	else if (terrain != NULL)
	{
		if (_lrg_terrain_component_set_cut (LRG_TERRAIN_COMPONENT (terrain), low, high))
		{
			gfloat m[16];

			g_set_weak_pointer (&self->terrain, LRG_TERRAIN_COMPONENT (terrain));
			lrg_entity3d_get_world_matrix (lrg_component_get_entity (terrain), m);
			self->scale[0] = 1.0f / m[0];
			self->scale[1] = 1.0f / m[10];
			self->stretch = m[5];
			memcpy (self->origin, m + 12, sizeof self->origin);
		}
		else
			g_warning ("ground3d: the terrain '%s' is turned, or not there: the ground is flat", self->terrain_name);
	}
	/* 0.1 is not 0.1 in a float */
	self->ground = lrg_ground_new (floor (self->cell * 1e6 + 0.5) * 1e-6);
	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		LrgGroundSoil soil;

		lrg_ground_soil_init (&soil, i);
		if (i == (guint) self->soil)
		{
			soil.k_c *= self->firmness;
			soil.k_phi *= self->firmness;
		}
		(void) lrg_ground_add_soil (self->ground, &soil, NULL, NULL);
		/* said also when there is no weather: a state with weather is only taken by ground
		 * that knows the same of water */
		if (i != LRG_GROUND_SOIL_SNOW)
		{
			LrgGroundWetting wetting;

			lrg_ground_wetting_init (&wetting, i);
			(void) lrg_ground_set_wetting (self->ground, i, &wetting, NULL);
		}
	}
	(void) lrg_ground_set_snow (self->ground, LRG_GROUND_SOIL_SNOW, NULL);
	lrg_ground_set_weather_budget (self->ground, WEATHER);
	for (i = 0; i < 2u; i++)
	{
		self->low[i] = (gint) floor (low[i] / lrg_ground_get_cell (self->ground) + 0.5);
		self->high[i] = MAX ((gint) floor (high[i] / lrg_ground_get_cell (self->ground) + 0.5), self->low[i] + 1);
	}
	find_patches (self);
	lrg_ground_set_cover_func (self->ground, find_cover, self, NULL);
	put_shape (self);
	return TRUE;
}

/* One that could not be made has none. */
static void
drop_shape (gpointer shape)
{
	if (shape != NULL)
		g_object_unref (shape);
}

/* ---- its bodies ---- */

/* Only the rectangle that is another is told: that is what costs, and what sleeps beside it
 * sleeps on. */
static void
tell_block (LrgGroundComponent *self,
            LrgDynamicsWorld   *physics,
            guint               body,
            LrgPhysicsShape    *shape,
            const gint         *first,
            const gint         *a,
            const gint         *b,
            gfloat             *heights)
{
	const guint at[2] = { (guint) (a[0] - first[0]), (guint) (a[1] - first[1]) };
	const guint n[2] = { (guint) (b[0] - a[0] + 1), (guint) (b[1] - a[1] + 1) };
	guint       low[2] = { G_MAXUINT, G_MAXUINT };
	guint       high[2] = { 0, 0 };
	guint       x;
	guint       z;

	_lrg_ground_get_tops (self->ground, a[0], a[1], n[0], n[1], heights);
	for (z = 0; z < n[1]; z++)
		for (x = 0; x < n[0]; x++)
			if (heights[z * n[0] + x] != lrg_physics_shape_get_heightfield_height (shape, at[0] + x, at[1] + z))
			{
				low[0] = MIN (low[0], x);
				low[1] = MIN (low[1], z);
				high[0] = MAX (high[0], x);
				high[1] = MAX (high[1], z);
			}
	if (low[0] == G_MAXUINT)
		return;
	/* the rows of it one after the other */
	for (z = low[1]; z <= high[1]; z++)
		memmove (heights + (gsize) (z - low[1]) * (high[0] - low[0] + 1u), heights + (gsize) z * n[0] + low[0], (high[0] - low[0] + 1u) * sizeof *heights);
	(void) lrg_dynamics_world_set_heights (physics, body, at[0] + low[0], at[1] + low[1], high[0] - low[0] + 1u, high[1] - low[1] + 1u,
	                                       heights, (high[0] - low[0] + 1u) * (high[1] - low[1] + 1u), NULL);
}

/* Tells the bodies the heights of columns, @high too. */
static void
tell_heights (LrgGroundComponent *self,
              LrgDynamicsWorld   *physics,
              const gint         *low,
              const gint         *high)
{
	const gint           side = (gint) self->block;
	g_autofree gfloat   *heights = NULL;
	const gint           from[2] = { MAX (low[0], self->low[0]), MAX (low[1], self->low[1]) };
	const gint           to[2] = { MIN (high[0], self->high[0]), MIN (high[1], self->high[1]) };
	gint                 bx;
	gint                 bz;

	if (from[0] > to[0] || from[1] > to[1] || self->bodies->len == 0)
		return;
	heights = g_new (gfloat, (gsize) (MIN (to[0] - from[0], side) + 1) * (MIN (to[1] - from[1], side) + 1));
	/* a column on the edge of a block is in both */
	for (bz = MAX (from[1] - self->low[1] - 1, 0) / side; bz < (gint) self->blocks[1] && bz * side <= to[1] - self->low[1]; bz++)
		for (bx = MAX (from[0] - self->low[0] - 1, 0) / side; bx < (gint) self->blocks[0] && bx * side <= to[0] - self->low[0]; bx++)
		{
			const gint  first[2] = { self->low[0] + bx * side, self->low[1] + bz * side };
			const gint  a[2] = { MAX (from[0], first[0]), MAX (from[1], first[1]) };
			const gint  b[2] = { MIN (to[0], first[0] + side), MIN (to[1], first[1] + side) };
			const guint body = g_array_index (self->bodies, guint, (guint) bz * self->blocks[0] + (guint) bx);

			if (a[0] > b[0] || a[1] > b[1] || body == LRG_PHYSICS_NO_BODY)
				continue;
			tell_block (self, physics, body, g_ptr_array_index (self->shapes, (guint) bz * self->blocks[0] + (guint) bx), first, a, b, heights);
		}
}

static void
tell_tile (LrgGroundComponent *self,
           LrgDynamicsWorld   *physics,
           gint                column,
           gint                row)
{
	const gint    low[2] = { column, row };
	const gint    high[2] = { column + TILE - 1, row + TILE - 1 };
	const gdouble cell = lrg_ground_get_cell (self->ground);

	tell_heights (self, physics, low, high);
	if (self->soles != NULL)
		_lrg_ground_soles_follow (self->soles, (low[0] - 1) * cell, (low[1] - 1) * cell, (high[0] + 1) * cell, (high[1] + 1) * cell);
}

/* Finds the tiles that are others than the bodies know, or takes @all for such. */
static void
tell_changes (LrgGroundComponent *self,
              LrgDynamicsWorld   *physics,
              gboolean            all)
{
	g_autoptr(GArray) before = NULL;
	gint              column;
	gint              row;
	guint             revision;
	guint             i;
	guint             k = 0;

	if (self->bodies->len == 0)
		return;
	/* Both lists are in the order of z and then x. */
	before = g_steal_pointer (&self->known);
	self->known = g_array_new (FALSE, FALSE, sizeof (Known));
	for (i = 0; lrg_ground_get_tile (self->ground, i, &column, &row, &revision); i++)
	{
		const Known now = { column, row, revision, TRUE };
		gboolean    same = FALSE;

		while (k < before->len)
		{
			const Known *was = &g_array_index (before, Known, k);

			if (was->row > row || (was->row == row && was->column > column))
				break;
			k++;
			if (was->row == row && was->column == column)
			{
				same = was->revision == revision && !all;
				break;
			}
			/* it is natural again */
			tell_tile (self, physics, was->column, was->row);
		}
		if (!same)
			tell_tile (self, physics, column, row);
		g_array_append_val (self->known, now);
	}
	for (; k < before->len; k++)
		tell_tile (self, physics, g_array_index (before, Known, k).column, g_array_index (before, Known, k).row);
}

/* Snow lifts ground that nothing touched, and no tile says so: its bodies are told strip by
 * strip, @all of them at once after loading. */
static void
tell_lift (LrgGroundComponent *self,
           LrgDynamicsWorld   *physics,
           gboolean            all)
{
	const guint lift = _lrg_ground_get_lift_revision (self->ground);
	const guint n_x = (guint) (self->high[0] - self->low[0]) / STRIP + 1u;
	const guint n = n_x * ((guint) (self->high[1] - self->low[1]) / STRIP_ROWS + 1u);

	if (self->bodies->len == 0)
		return;
	if (lift != self->lift || all)
	{
		/* it goes on where it is, all the way round */
		self->lift = lift;
		self->strips = n;
	}
	while (self->strips > 0)
	{
		gint low[2];
		gint high[2];

		self->strip = self->strip < n ? self->strip : 0;
		low[0] = self->low[0] + (gint) (self->strip % n_x) * STRIP;
		low[1] = self->low[1] + (gint) (self->strip / n_x) * STRIP_ROWS;
		high[0] = low[0] + STRIP - 1;
		high[1] = low[1] + STRIP_ROWS - 1;
		tell_heights (self, physics, low, high);
		self->strip++;
		self->strips--;
		if (!all)
			break;
	}
}

static void
build_bodies (LrgGroundComponent *self,
              LrgDynamicsWorld   *physics)
{
	LrgEntity3D       *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const gfloat       turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	const gfloat       cell = (gfloat) lrg_ground_get_cell (self->ground);
	g_autofree gfloat *heights = NULL;
	LrgPhysicsBodyDesc desc;
	guint              i;
	guint              x;
	guint              z;

	for (self->block = BLOCK;; self->block *= 2u)
	{
		for (i = 0; i < 2u; i++)
			self->blocks[i] = ((guint) (self->high[i] - self->low[i]) + self->block - 1u) / self->block;
		if ((guint64) self->blocks[0] * self->blocks[1] <= MOST_BLOCKS)
			break;
	}
	_lrg_physics_body_desc_init (&desc);
	desc.kind = LRG_DYNAMICS_BODY_STATIC;
	desc.friction = 0.6f;
	heights = g_new (gfloat, (gsize) (self->block + 1u) * (self->block + 1u));
	for (z = 0; z < self->blocks[1]; z++)
		for (x = 0; x < self->blocks[0]; x++)
		{
			const gint                 first[2] = { self->low[0] + (gint) (x * self->block), self->low[1] + (gint) (z * self->block) };
			const guint                n[2] = { MIN (self->block, (guint) (self->high[0] - first[0])) + 1u, MIN (self->block, (guint) (self->high[1] - first[1])) + 1u };
			const gfloat               place[3] = { (gfloat) (first[0] * lrg_ground_get_cell (self->ground)), 0.0f, (gfloat) (first[1] * lrg_ground_get_cell (self->ground)) };
			g_autoptr(LrgPhysicsShape) shape = NULL;
			g_autoptr(GError)          error = NULL;
			guint                      body = LRG_PHYSICS_NO_BODY;

			_lrg_ground_get_tops (self->ground, first[0], first[1], n[0], n[1], heights);
			shape = lrg_physics_shape_new_heightfield (heights, n[0] * n[1], n[0], n[1], cell, 1.0f, cell, &error);
			if (shape != NULL)
				body = _lrg_physics_body_create (self->world, physics, entity, shape, &desc);
			else
				g_warning ("ground3d: %s", error->message);
			if (body != LRG_PHYSICS_NO_BODY)
				(void) lrg_dynamics_world_set_pose (physics, body, place, turn, NULL);
			g_array_append_val (self->bodies, body);
			g_ptr_array_add (self->shapes, g_steal_pointer (&shape));
		}
	/* they have the heights as they are: so remember those */
	self->lift = _lrg_ground_get_lift_revision (self->ground);
	for (i = 0;; i++)
	{
		Known now;

		now.seen = TRUE;
		if (!lrg_ground_get_tile (self->ground, i, &now.column, &now.row, &now.revision))
			break;
		g_array_append_val (self->known, now);
	}
}

void
_lrg_ground_component_let_through (LrgGroundComponent *self,
                                   guint               body,
                                   gboolean            through)
{
	LrgDynamicsWorld *physics = self->world != NULL ? lrg_world3d_get_physics (self->world) : NULL;
	guint             i;

	if (physics == NULL || body == LRG_PHYSICS_NO_BODY)
		return;
	for (i = 0; i < self->bodies->len; i++)
	{
		const guint block = g_array_index (self->bodies, guint, i);

		if (block != LRG_PHYSICS_NO_BODY)
			(void) lrg_dynamics_world_set_collision_between (physics, body, block, !through, NULL);
	}
}

guint
_lrg_ground_component_get_first_body (LrgGroundComponent *self)
{
	return self->bodies->len > 0 ? g_array_index (self->bodies, guint, 0) : LRG_PHYSICS_NO_BODY;
}

/* ---- steps ---- */

static void
put_saved (LrgGroundComponent *self)
{
	g_autoptr(GBytes)         bytes = g_steal_pointer (&self->saved);
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);
	g_autoptr(GError)         error = NULL;

	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self), buffer, &error))
		g_warning ("ground3d: what was saved does not fit: %s", error->message);
}

/* Prints are only seen: they go into saved games and not into the state of a match. */
static void
put_saved_soles (LrgGroundComponent *self)
{
	g_autoptr(GBytes) bytes = g_steal_pointer (&self->saved_soles);
	g_autoptr(GError) error = NULL;

	if (!(self->sole_cell > 0.0f))
		return;
	g_clear_pointer (&self->soles, _lrg_ground_soles_free);
	self->soles = _lrg_ground_soles_new (self->ground, floor (self->sole_cell * 1e6 + 0.5) * 1e-6);
	if (_lrg_ground_soles_unpack (self->soles, bytes, &error))
		return;
	g_warning ("ground3d: the footprints that were saved do not fit: %s", error->message);
	g_clear_pointer (&self->soles, _lrg_ground_soles_free);
}

/* What the weather is now, and how many seconds of it a second is.  Nothing of it is kept:
 * so there is nothing to save. */
static gdouble
find_weather (LrgGroundComponent *self,
              LrgGroundWeather   *out)
{
	LrgLifeComponent *life = self->outdoors ? lrg_life_component_find (self->world) : NULL;
	LrgOutdoors      *outdoors = life != NULL && lrg_life_component_get_life (life) != NULL ? lrg_life_get_outdoors (lrg_life_component_get_life (life)) : NULL;

	lrg_ground_weather_init (out);
	if (outdoors != NULL)
	{
		/* Over the middle, and so high that no roof there keeps the rain from all of it */
		const gdouble   half = 0.5 * lrg_ground_get_cell (self->ground);
		const gdouble   at[3] = { half * (self->low[0] + self->high[0]), self->height + OPEN, half * (self->low[1] + self->high[1]) };
		LrgWorldClock  *clock = lrg_outdoors_get_clock (outdoors);
		LrgConditions   now;
		LrgSurroundings round;

		if (lrg_world_clock_get_paused (clock))
			return 0.0;
		lrg_outdoors_sample (outdoors, at, 2.0, &now);
		lrg_surroundings_init (&round);
		round.temperature = now.temperature;
		round.humidity = CLAMP (now.humidity, 0.0, 1.0);
		round.rain = now.rain;
		round.sun = now.sun;
		lrg_ground_weather_init_from_surroundings (out, &round, MIN (sqrt (now.wind[0] * now.wind[0] + now.wind[2] * now.wind[2]), 100.0));
		return self->weather_speed * 86400.0 / lrg_world_clock_get_day_length (clock);
	}
	out->temperature = self->temperature;
	out->humidity = self->humidity;
	out->rain = self->rain / 3.6e6;
	out->snowfall = self->snowfall / 3.6e6;
	out->sun = self->sun;
	out->wind = self->wind;
	return self->weather_speed;
}

static void
step_weather (LrgGroundComponent *self,
              gdouble             dt)
{
	LrgGroundWeather weather;
	gdouble          speed;

	self->raining = 0.0;
	if (!self->weather)
	{
		/* it was switched off, or came with what was loaded */
		if (lrg_ground_has_weather (self->ground))
			lrg_ground_stop_weather (self->ground);
		return;
	}
	speed = find_weather (self, &weather);
	self->raining = weather.rain * 3.6e6;
	(void) lrg_ground_weather_step (self->ground, &weather, dt * speed);
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *before,
                        LrgDynamicsWorld *now)
{
	(void) now;
	drop_bodies (LRG_GROUND_COMPONENT (client), before);
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (client);

	(void) dt;
	if (!is_wanted (self))
	{
		if (self->ground != NULL)
			forget_ground (self);
		return;
	}
	if (!ensure_ground (self))
		return;
	if (self->saved != NULL)
		put_saved (self);
	if (self->saved_soles != NULL)
		put_saved_soles (self);
	if (self->solid && self->bodies->len == 0)
		build_bodies (self, physics);
	else if (!self->solid && self->bodies->len > 0)
		drop_bodies (self, physics);
	/* what tools and scripts did since the last step */
	tell_changes (self, physics, FALSE);
}

static void
client_post_step (GObject          *client,
                  LrgDynamicsWorld *physics,
                  gfloat            dt)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (client);

	if (self->ground == NULL)
		return;
	if (self->ejecta != NULL)
		(void) lrg_ground_ejecta_step (self->ejecta, dt);
	step_weather (self, dt);
	(void) lrg_ground_step (self->ground, dt);
	tell_changes (self, physics, FALSE);
	tell_lift (self, physics, FALSE);
}

static const LrgPhysicsClientClass ground_client = {
	client_physics_changed,
	client_pre_step,
	client_post_step,
	NULL
};

static void
lrg_ground_component_world_entered (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (component);

	self->world = world;
	self->refused = FALSE;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_COLLIDER, &ground_client);
}

static void
lrg_ground_component_world_exited (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (component);

	forget_ground (self);
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	self->world = NULL;
}

/* ---- saving ---- */

static const gchar *
lrg_ground_component_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "ground3d";
}

static void
lrg_ground_component_save_state (LrgSimStateful *stateful,
                                 LrgStateBuffer *buffer)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (stateful);
	const gboolean      there = ensure_ground (self);

	lrg_state_buffer_write_boolean (buffer, there);
	if (!there)
		return;
	/* what flies comes first: it can be read without changing anything */
	lrg_state_buffer_write_boolean (buffer, self->ejecta != NULL);
	if (self->ejecta != NULL)
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->ejecta), buffer);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->ground), buffer);
}

static gboolean
lrg_ground_component_load_state (LrgSimStateful  *stateful,
                                 LrgStateBuffer  *buffer,
                                 GError         **error)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (stateful);
	const gboolean      there = lrg_state_buffer_read_boolean (buffer);
	gboolean            lifted;
	g_autoptr(LrgGroundEjecta) ejecta = NULL;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (there != ensure_ground (self))
	{
		g_set_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE, "The ground is %s in what was saved, and here it is not so",
		             there ? "there" : "switched off");
		return FALSE;
	}
	if (!there)
		return TRUE;
	if (lrg_state_buffer_read_boolean (buffer))
	{
		ejecta = lrg_ground_ejecta_new (self->ground);
		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (ejecta), buffer, error))
			return FALSE;
	}
	lifted = lrg_ground_has_weather (self->ground);
	if (!lrg_state_buffer_check (buffer, error) || !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->ground), buffer, error))
		return FALSE;
	lifted |= lrg_ground_has_weather (self->ground);
	/* a level without weather keeps the ruts and the snow, and they stay as they are */
	if (!self->weather && lrg_ground_has_weather (self->ground))
		lrg_ground_stop_weather (self->ground);
	g_set_object (&self->ejecta, ejecta);
	if (lrg_world3d_get_physics (self->world) != NULL)
	{
		tell_changes (self, lrg_world3d_get_physics (self->world), TRUE);
		if (lifted)
			tell_lift (self, lrg_world3d_get_physics (self->world), TRUE);
	}
	return TRUE;
}

static void
lrg_ground_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_ground_component_get_state_id;
	iface->save_state = lrg_ground_component_save_state;
	iface->load_state = lrg_ground_component_load_state;
}

static const gchar *
lrg_ground_component_get_save_id (LrgSaveable *saveable)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (saveable);
	LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "ground";
	g_free (self->save_id);
	self->save_id = g_strconcat ("ground-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_ground_component_save (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (saveable);
	g_autoptr(GBytes)   bytes = NULL;
	g_autofree gchar   *text = NULL;
	gconstpointer       data;
	gsize               size;

	(void) error;
	if (self->saved != NULL)
		bytes = g_bytes_ref (self->saved);
	else
	{
		g_autoptr(LrgStateBuffer) buffer = NULL;

		if (!ensure_ground (self))
			return TRUE;
		buffer = lrg_state_buffer_new ();
		lrg_ground_component_save_state (LRG_SIM_STATEFUL (self), buffer);
		bytes = lrg_state_buffer_to_bytes (buffer);
	}
	data = g_bytes_get_data (bytes, &size);
	text = g_base64_encode (data, size);
	lrg_save_context_write_string (context, "ground", text);
	{
		g_autoptr(GBytes) soles = self->saved_soles != NULL ? g_bytes_ref (self->saved_soles) : self->soles != NULL ? _lrg_ground_soles_pack (self->soles) : NULL;

		if (soles != NULL)
		{
			g_autofree gchar *prints = NULL;

			data = g_bytes_get_data (soles, &size);
			prints = g_base64_encode (data, size);
			lrg_save_context_write_string (context, "soles", prints);
		}
	}
	return TRUE;
}

static gboolean
lrg_ground_component_load (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (saveable);
	const gchar        *text = lrg_save_context_read_string (context, "ground", NULL);
	guchar             *data;
	gsize               size;

	(void) error;
	/* a game that was saved without it finds it as it was by nature */
	if (text == NULL)
		return TRUE;
	data = g_base64_decode (text, &size);
	g_clear_pointer (&self->saved, g_bytes_unref);
	self->saved = g_bytes_new_take (data, size);
	g_clear_pointer (&self->saved_soles, g_bytes_unref);
	g_clear_pointer (&self->soles, _lrg_ground_soles_free);
	text = lrg_save_context_read_string (context, "soles", NULL);
	if (text != NULL)
	{
		data = g_base64_decode (text, &size);
		self->saved_soles = g_bytes_new_take (data, size);
	}
	return TRUE;
}

static void
lrg_ground_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_ground_component_get_save_id;
	iface->save = lrg_ground_component_save;
	iface->load = lrg_ground_component_load;
}

/* ---- the class ---- */

static void
lrg_ground_component_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SIZE_X: g_value_set_float (value, self->size[0]); break;
	case PROP_SIZE_Z: g_value_set_float (value, self->size[1]); break;
	case PROP_CELL: g_value_set_float (value, self->cell); break;
	case PROP_SOLE_CELL: g_value_set_float (value, self->sole_cell); break;
	case PROP_SOIL: g_value_set_enum (value, self->soil); break;
	case PROP_DEPTH: g_value_set_float (value, self->depth); break;
	case PROP_FIRMNESS: g_value_set_float (value, self->firmness); break;
	case PROP_TERRAIN: g_value_set_string (value, self->terrain_name); break;
	case PROP_SOLID: g_value_set_boolean (value, self->solid); break;
	case PROP_DRAWN: g_value_set_enum (value, self->drawn); break;
	case PROP_PRINTS: g_value_set_boolean (value, self->prints); break;
	case PROP_SPRAY: g_value_set_float (value, self->spray); break;
	case PROP_SHAPED: g_value_set_string (value, self->shaped); break;
	case PROP_WEATHER: g_value_set_boolean (value, self->weather); break;
	case PROP_OUTDOORS: g_value_set_boolean (value, self->outdoors); break;
	case PROP_WEATHER_SPEED: g_value_set_float (value, self->weather_speed); break;
	case PROP_TEMPERATURE: g_value_set_float (value, self->temperature); break;
	case PROP_HUMIDITY: g_value_set_float (value, self->humidity); break;
	case PROP_RAIN: g_value_set_float (value, self->rain); break;
	case PROP_SNOWFALL: g_value_set_float (value, self->snowfall); break;
	case PROP_SUN: g_value_set_float (value, self->sun); break;
	case PROP_WIND: g_value_set_float (value, self->wind); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_ground_component_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SIZE_X: self->size[0] = g_value_get_float (value); break;
	case PROP_SIZE_Z: self->size[1] = g_value_get_float (value); break;
	case PROP_CELL: self->cell = g_value_get_float (value); break;
	case PROP_SOLE_CELL: self->sole_cell = g_value_get_float (value); break;
	case PROP_SOIL: self->soil = g_value_get_enum (value); break;
	case PROP_DEPTH: self->depth = g_value_get_float (value); break;
	case PROP_FIRMNESS: self->firmness = g_value_get_float (value); break;
	case PROP_TERRAIN:
		g_free (self->terrain_name);
		self->terrain_name = g_value_dup_string (value);
		break;
	case PROP_SHAPED:
		g_free (self->shaped);
		self->shaped = g_value_dup_string (value);
		break;
	case PROP_SOLID:
		/* the ground stays, only its bodies go */
		self->solid = g_value_get_boolean (value);
		return;
	case PROP_DRAWN:
		/* what is shown changes nothing of the ground */
		self->drawn = g_value_get_enum (value);
		stop_drawing (self);
		return;
	case PROP_PRINTS:
		self->prints = g_value_get_boolean (value);
		if (!self->prints && self->draw != NULL)
			lrg_ground_renderer_clear_prints (_lrg_ground_draw_get_renderer (self->draw));
		return;
	case PROP_SPRAY:
		self->spray = g_value_get_float (value);
		if (self->spray <= 0.0f && self->draw != NULL)
			lrg_ground_spray_clear (_lrg_ground_draw_get_spray (self->draw));
		return;
	/* weather goes on with the ground that is there; the next step finds out */
	case PROP_WEATHER: self->weather = g_value_get_boolean (value); return;
	case PROP_OUTDOORS: self->outdoors = g_value_get_boolean (value); return;
	case PROP_WEATHER_SPEED: self->weather_speed = g_value_get_float (value); return;
	case PROP_TEMPERATURE: self->temperature = g_value_get_float (value); return;
	case PROP_HUMIDITY: self->humidity = g_value_get_float (value); return;
	case PROP_RAIN: self->rain = g_value_get_float (value); return;
	case PROP_SNOWFALL: self->snowfall = g_value_get_float (value); return;
	case PROP_SUN: self->sun = g_value_get_float (value); return;
	case PROP_WIND: self->wind = g_value_get_float (value); return;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	/* another ground: it is made anew */
	self->refused = FALSE;
	if (self->ground != NULL)
		forget_ground (self);
}

static gboolean
lrg_ground_component_get_bounds (LrgComponent     *component,
                                 LrgBoundingBox3D *out_local)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (component);

	out_local->min.x = -0.5f * self->size[0];
	out_local->max.x = 0.5f * self->size[0];
	out_local->min.z = -0.5f * self->size[1];
	out_local->max.z = 0.5f * self->size[1];
	out_local->min.y = -self->depth;
	out_local->max.y = 0.0f;
	return TRUE;
}

/* ==========================================================================
 * What is seen
 * ========================================================================== */

static LrgGroundDraw *
need_drawing (LrgGroundComponent *self)
{
	if (self->drawn == LRG_GROUND_DRAWING_NONE || !ensure_ground (self))
		return NULL;
	if (self->draw == NULL)
	{
		LrgGroundRenderer *renderer;

		self->draw = _lrg_ground_draw_new (self->ground);
		renderer = _lrg_ground_draw_get_renderer (self->draw);
		if (self->drawn == LRG_GROUND_DRAWING_ALL)
		{
			const gdouble half = 0.5 * lrg_ground_get_cell (self->ground);

			lrg_ground_renderer_set_field (renderer, half * (self->low[0] + self->high[0]), half * (self->low[1] + self->high[1]),
			                               half * (self->high[0] - self->low[0]), half * (self->high[1] - self->low[1]));
		}
		else if (lrg_ground_get_shape (self->ground) != NULL)
		{
			/* what was shaped does not look as the terrain does */
			gdouble low[2];
			gdouble high[2];

			if (lrg_ground_shape_get_extent (lrg_ground_get_shape (self->ground), &low[0], &low[1], &high[0], &high[1]))
				lrg_ground_renderer_set_field (renderer, 0.5 * (low[0] + high[0]), 0.5 * (low[1] + high[1]), 0.5 * (high[0] - low[0]), 0.5 * (high[1] - low[1]));
		}
		if (self->terrain != NULL)
			_lrg_terrain_component_set_ground_renderer (self->terrain, renderer);
		if (self->landscape != NULL)
			_lrg_landscape_component_set_ground_renderer (self->landscape, renderer);
	}
	return self->draw;
}

void
_lrg_ground_component_give_shape (LrgGroundComponent *self,
                                  LrgGroundShape     *shape)
{
	g_set_object (&self->given, shape);
	if (self->ground != NULL)
		forget_ground (self);
}

gdouble
_lrg_ground_component_tread (LrgGroundComponent *self,
                             gdouble             x,
                             gdouble             z,
                             gdouble             half_x,
                             gdouble             half_z,
                             gdouble             turn,
                             gdouble             tilt,
                             LrgGroundShapeFunc  func,
                             gpointer            user_data,
                             gdouble             force)
{
	if (self->ground == NULL || !(self->sole_cell > 0.0f))
		return 0.0;
	if (self->soles == NULL)
		self->soles = _lrg_ground_soles_new (self->ground, floor (self->sole_cell * 1e6 + 0.5) * 1e-6);
	return _lrg_ground_soles_press (self->soles, x, z, half_x, half_z, turn, tilt, func, user_data, force);
}

LrgGround *
lrg_ground_component_get_soles (LrgGroundComponent *self)
{
	g_return_val_if_fail (LRG_IS_GROUND_COMPONENT (self), NULL);
	return self->soles != NULL ? _lrg_ground_soles_get_ground (self->soles) : NULL;
}

LrgGroundRenderer *
_lrg_ground_component_need_renderer (LrgGroundComponent *self)
{
	LrgGroundDraw *draw = need_drawing (self);

	return draw != NULL ? _lrg_ground_draw_get_renderer (draw) : NULL;
}

static void
lrg_ground_component_fixed_update (LrgComponent *component,
                                   gfloat        delta)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (component);

	if (self->world != NULL && self->ground != NULL)
		_lrg_ground_dirt_follow (self->dirt, self->world, self->ground, (gdouble) delta);
	/* nobody looks: a server */
	if (self->world != NULL && (self->draw != NULL || IsWindowReady ()) && need_drawing (self) != NULL)
		_lrg_ground_draw_follow (self->draw, self->world, self->prints, self->spray);
}

static void
lrg_ground_component_update (LrgComponent *component,
                             gfloat        delta)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (component);

	if (self->draw != NULL)
		_lrg_ground_draw_advance (self->draw, self->raining, (gdouble) delta);
}

static void
lrg_ground_component_collect_render (LrgComponent  *component,
                                     LrgRenderList *list)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (component);
	LrgEntity3D        *entity = lrg_component_get_entity (component);
	const gfloat        half = self->ground != NULL ? 0.5f * (gfloat) lrg_ground_get_cell (self->ground) : 0.0f;
	LrgBoundingBox3D    high;
	LrgRenderItem       item;

	if (entity == NULL || need_drawing (self) == NULL)
		return;
	lrg_render_item_init_for_entity (&item, entity, component);
	item.bounds.min.x = 2.0f * half * (gfloat) self->low[0];
	item.bounds.min.z = 2.0f * half * (gfloat) self->low[1];
	item.bounds.max.x = 2.0f * half * (gfloat) self->high[0];
	item.bounds.max.z = 2.0f * half * (gfloat) self->high[1];
	item.bounds.min.y = item.bounds.max.y = (gfloat) self->height;
	if (self->terrain != NULL && lrg_component_get_bounds (LRG_COMPONENT (self->terrain), &high))
	{
		item.bounds.min.y = self->origin[1] + high.min.y * self->stretch;
		item.bounds.max.y = self->origin[1] + high.max.y * self->stretch;
	}
	else if (self->landscape != NULL)
	{
		/* its hills between the corners are lower than this */
		const gfloat reach = 0.5f * (item.bounds.max.x - item.bounds.min.x + item.bounds.max.z - item.bounds.min.z);

		item.bounds.min.y -= reach;
		item.bounds.max.y += reach;
	}
	/* a hole, and a heap */
	item.bounds.min.y -= MIN (self->depth, 5.0f);
	item.bounds.max.y += 3.0f;
	_lrg_ground_draw_carry (self->draw, self->world);
	_lrg_ground_draw_set_fine (self->draw, lrg_ground_component_get_soles (self));
	_lrg_ground_draw_collect (self->draw, list, &item);
}

static void
lrg_ground_component_finalize (GObject *object)
{
	LrgGroundComponent *self = LRG_GROUND_COMPONENT (object);

	_lrg_ground_dirt_free (self->dirt);
	forget_ground (self);
	g_array_unref (self->patches);
	g_array_unref (self->bodies);
	g_ptr_array_unref (self->shapes);
	g_array_unref (self->known);
	g_clear_pointer (&self->saved, g_bytes_unref);
	g_clear_pointer (&self->saved_soles, g_bytes_unref);
	g_free (self->terrain_name);
	g_free (self->shaped);
	g_clear_object (&self->given);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_ground_component_parent_class)->finalize (object);
}

static void
lrg_ground_component_class_init (LrgGroundComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_ground_component_get_property;
	object_class->set_property = lrg_ground_component_set_property;
	object_class->finalize = lrg_ground_component_finalize;
	component_class->world_entered = lrg_ground_component_world_entered;
	component_class->world_exited = lrg_ground_component_world_exited;
	component_class->get_bounds = lrg_ground_component_get_bounds;
	component_class->fixed_update = lrg_ground_component_fixed_update;
	component_class->update = lrg_ground_component_update;
	component_class->collect_render = lrg_ground_component_collect_render;
	(void) lrg_vehicle_system_list ();

	/**
	 * LrgGroundComponent:size-x:
	 *
	 * Metres along x.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "Along x (m)", 1.0f, MOST_SIDE, 50.0f, rw);

	/**
	 * LrgGroundComponent:size-z:
	 *
	 * Metres along z.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Along z (m)", 1.0f, MOST_SIDE, 50.0f, rw);

	/**
	 * LrgGroundComponent:cell:
	 *
	 * Metres between its columns: how fine ruts are.
	 *
	 * Since: 0.47
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "Between columns (m)", 0.005f, 2.0f, 0.1f, rw);

	/**
	 * LrgGroundComponent:sole-cell:
	 *
	 * Metres from one column to the next where somebody with a `walker3d` steps: finer ones,
	 * made only there.  0.005 shows the tread of a boot; 0: feet leave nothing.  Counts from
	 * the first step on.
	 *
	 * Since: 0.51
	 */
	properties[PROP_SOLE_CELL] = g_param_spec_float ("sole-cell", NULL, "Between columns where feet step (m); 0: they leave nothing", 0.0f, 0.1f, 0.005f, rw);

	/**
	 * LrgGroundComponent:soil:
	 *
	 * What lies everywhere in it, below the patches.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SOIL] = g_param_spec_enum ("soil", NULL, "What lies everywhere", LRG_TYPE_GROUND_SOIL_KIND, LRG_GROUND_SOIL_LOAM, rw);

	/**
	 * LrgGroundComponent:depth:
	 *
	 * How thick that is over the hard floor, in metres; 0: only what patches bring.
	 *
	 * Since: 0.47
	 */
	properties[PROP_DEPTH] = g_param_spec_float ("depth", NULL, "How thick (m)", 0.0f, 50.0f, 0.5f, rw);

	/**
	 * LrgGroundComponent:firmness:
	 *
	 * How well #LrgGroundComponent:soil bears beside what lrg_ground_soil_init() has for it:
	 * 0.1 lets things sink in where a tenth of the pressure would. Loose round pebbles, as in
	 * the bed that stops a truck without brakes, are gravel with some 0.2.
	 *
	 * Since: 0.48
	 */
	properties[PROP_FIRMNESS] = g_param_spec_float ("firmness", NULL, "How well the soil bears, beside what is usual", 0.001f, 1000.0f, 1.0f, rw);

	/**
	 * LrgGroundComponent:terrain:
	 *
	 * The name of the entity with the terrain that it follows, a #LrgTerrainComponent
	 * or (since 0.48) a #LrgLandscapeComponent; empty: it is flat.
	 *
	 * Since: 0.47
	 */
	properties[PROP_TERRAIN] = g_param_spec_string ("terrain", NULL, "Entity with the terrain", NULL, rw);

	/**
	 * LrgGroundComponent:solid:
	 *
	 * Whether it bears bodies.  Wheels find it by its bodies too.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SOLID] = g_param_spec_boolean ("solid", NULL, "Bears bodies", TRUE, rw);

	/**
	 * LrgGroundComponent:drawn:
	 *
	 * How much of it is drawn.
	 *
	 * Since: 0.47
	 */
	properties[PROP_DRAWN] = g_param_spec_enum ("drawn", NULL, "How much is drawn", LRG_TYPE_GROUND_DRAWING, LRG_GROUND_DRAWING_ALL, rw);

	/**
	 * LrgGroundComponent:prints:
	 *
	 * Whether treads and tracks leave their pattern.  It is only to be seen.
	 *
	 * Since: 0.47
	 */
	properties[PROP_PRINTS] = g_param_spec_boolean ("prints", NULL, "Treads leave their pattern", TRUE, rw);

	/**
	 * LrgGroundComponent:spray:
	 *
	 * How much of what a spinning wheel throws is seen to fly; 0: none.  Where it lands in
	 * the ground does not depend on it.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SPRAY] = g_param_spec_float ("spray", NULL, "Seen of what is thrown", 0.0f, 1.0f, 1.0f, rw);

	/**
	 * LrgGroundComponent:shaped:
	 *
	 * An `.rground` file with what was shaped by hand, as the Ground panel of the editor
	 * writes it, or %NULL.  It is the nature of the ground then: a reset goes back to it.
	 * A file that is damaged, or of cells of another size, is refused with a warning.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SHAPED] = g_param_spec_string ("shaped", NULL, "What was shaped by hand (.rground)", NULL, rw);

	/**
	 * LrgGroundComponent:weather:
	 *
	 * Whether rain, sun, frost and snow work on it.  Off, it is as if there were none.
	 * Switched off again, ruts and snow stay as they are; water and frost are gone.
	 *
	 * Since: 0.47
	 */
	properties[PROP_WEATHER] = g_param_spec_boolean ("weather", NULL, "Weather works on it", FALSE, rw);

	/**
	 * LrgGroundComponent:outdoors:
	 *
	 * Whether that is the weather of the level, when a life3d is in it: its hour, its
	 * season and its storms, at the pace of its clock.  If not, or without a life3d, it is
	 * what the properties from #LrgGroundComponent:temperature on say.
	 *
	 * Since: 0.47
	 */
	properties[PROP_OUTDOORS] = g_param_spec_boolean ("outdoors", NULL, "By the weather of the level", TRUE, rw);

	/**
	 * LrgGroundComponent:weather-speed:
	 *
	 * How many times faster weather works on it than it passes; 0: it stands still.
	 * Only for the ground: the clock of the level does not know.
	 *
	 * Since: 0.47
	 */
	properties[PROP_WEATHER_SPEED] = g_param_spec_float ("weather-speed", NULL, "Times faster", 0.0f, 10000.0f, 1.0f, rw);

	/**
	 * LrgGroundComponent:temperature:
	 *
	 * Of the air, in kelvin, where the level does not say.
	 *
	 * Since: 0.47
	 */
	properties[PROP_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "Of the air (K)", 150.0f, 350.0f, 283.15f, rw);

	/**
	 * LrgGroundComponent:humidity:
	 *
	 * Of the air, where the level does not say.
	 *
	 * Since: 0.47
	 */
	properties[PROP_HUMIDITY] = g_param_spec_float ("humidity", NULL, "Of the air", 0.0f, 1.0f, 0.75f, rw);

	/**
	 * LrgGroundComponent:rain:
	 *
	 * Millimetres in an hour, where the level does not say.
	 *
	 * Since: 0.47
	 */
	properties[PROP_RAIN] = g_param_spec_float ("rain", NULL, "That falls (mm/h)", 0.0f, 500.0f, 0.0f, rw);

	/**
	 * LrgGroundComponent:snowfall:
	 *
	 * Millimetres of water in an hour that come down as snow, where the level does not
	 * say; new snow lies some ten times as high.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SNOWFALL] = g_param_spec_float ("snowfall", NULL, "Snow, as water (mm/h)", 0.0f, 500.0f, 0.0f, rw);

	/**
	 * LrgGroundComponent:sun:
	 *
	 * W/m2 of sunlight on the ground, where the level does not say; 1000 at the most.
	 *
	 * Since: 0.47
	 */
	properties[PROP_SUN] = g_param_spec_float ("sun", NULL, "Sunlight (W/m2)", 0.0f, 1500.0f, 0.0f, rw);

	/**
	 * LrgGroundComponent:wind:
	 *
	 * Metres in a second, where the level does not say.  It dries and cools.
	 *
	 * Since: 0.47
	 */
	properties[PROP_WIND] = g_param_spec_float ("wind", NULL, "Wind (m/s)", 0.0f, 60.0f, 2.0f, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_ground_component_init (LrgGroundComponent *self)
{
	self->size[0] = self->size[1] = 50.0f;
	self->cell = 0.1f;
	self->sole_cell = 0.005f;
	self->soil = LRG_GROUND_SOIL_LOAM;
	self->depth = 0.5f;
	self->firmness = 1.0f;
	self->solid = TRUE;
	self->dirt = _lrg_ground_dirt_new ();
	self->drawn = LRG_GROUND_DRAWING_ALL;
	self->prints = TRUE;
	self->spray = 1.0f;
	self->outdoors = TRUE;
	self->weather_speed = 1.0f;
	self->temperature = 283.15f;
	self->humidity = 0.75f;
	self->wind = 2.0f;
	self->patches = g_array_new (FALSE, FALSE, sizeof (Patch));
	self->bodies = g_array_new (FALSE, FALSE, sizeof (guint));
	self->known = g_array_new (FALSE, FALSE, sizeof (Known));
	self->shapes = g_ptr_array_new_with_free_func (drop_shape);
}

LrgGroundRenderer *
lrg_ground_component_get_renderer (LrgGroundComponent *self)
{
	g_return_val_if_fail (LRG_IS_GROUND_COMPONENT (self), NULL);
	return need_drawing (self) != NULL ? _lrg_ground_draw_get_renderer (self->draw) : NULL;
}

LrgGroundSpray *
lrg_ground_component_get_spray (LrgGroundComponent *self)
{
	g_return_val_if_fail (LRG_IS_GROUND_COMPONENT (self), NULL);
	return need_drawing (self) != NULL ? _lrg_ground_draw_get_spray (self->draw) : NULL;
}

LrgGroundComponent *
lrg_ground_component_new (gfloat size_x,
                          gfloat size_z)
{
	return g_object_new (LRG_TYPE_GROUND_COMPONENT, "size-x", size_x, "size-z", size_z, NULL);
}

LrgGround *
lrg_ground_component_get_ground (LrgGroundComponent *self)
{
	g_return_val_if_fail (LRG_IS_GROUND_COMPONENT (self), NULL);
	return ensure_ground (self) ? self->ground : NULL;
}

gboolean
lrg_ground_component_get_area (LrgGroundComponent *self,
                               gdouble            *low_x,
                               gdouble            *low_z,
                               gdouble            *high_x,
                               gdouble            *high_z)
{
	gdouble cell;

	g_return_val_if_fail (LRG_IS_GROUND_COMPONENT (self), FALSE);
	if (!ensure_ground (self))
		return FALSE;
	cell = lrg_ground_get_cell (self->ground);
	if (low_x != NULL)
		*low_x = self->low[0] * cell;
	if (low_z != NULL)
		*low_z = self->low[1] * cell;
	if (high_x != NULL)
		*high_x = self->high[0] * cell;
	if (high_z != NULL)
		*high_z = self->high[1] * cell;
	return TRUE;
}

gboolean
lrg_ground_component_blast (LrgGroundComponent *self,
                            const gdouble      *at,
                            gdouble             charge,
                            LrgGroundCrater    *out)
{
	LrgGroundBlast  blast;
	LrgGroundCrater crater;
	guint64         bits;
	guint           i;

	g_return_val_if_fail (LRG_IS_GROUND_COMPONENT (self), FALSE);
	g_return_val_if_fail (at != NULL, FALSE);
	memset (&crater, 0, sizeof crater);
	if (out != NULL)
		*out = crater;
	if (self->world == NULL || !ensure_ground (self))
		return FALSE;
	/* the same charge at the same place throws the same clods, on every machine */
	blast.seed = 0x9e3779b97f4a7c15u;
	for (i = 0; i < 4; i++)
	{
		const gdouble value = i < 3 ? at[i] : charge;

		memcpy (&bits, &value, sizeof bits);
		blast.seed = (blast.seed ^ bits) * 0xbf58476d1ce4e5b9u;
		blast.seed ^= blast.seed >> 31;
		if (i < 3)
			blast.at[i] = value;
	}
	blast.charge = charge;
	if (self->ejecta == NULL)
		self->ejecta = lrg_ground_ejecta_new (self->ground);
	if (!lrg_ground_ejecta_fire (self->ejecta, &blast, &crater))
	{
		if (out != NULL)
			*out = crater;
		return FALSE;
	}
	if (out != NULL)
		*out = crater;
	if (self->draw != NULL && self->spray > 0.0f)
		_lrg_ground_draw_burst (self->draw, self->ejecta, &blast, &crater, self->spray);
	return TRUE;
}

LrgGroundEjecta *
lrg_ground_component_get_ejecta (LrgGroundComponent *self)
{
	g_return_val_if_fail (LRG_IS_GROUND_COMPONENT (self), NULL);
	return self->ejecta;
}

gboolean
_lrg_ground_component_is_in_landscape (LrgGroundComponent *self)
{
	return self->landscape != NULL;
}

void
lrg_ground_component_reset (LrgGroundComponent *self)
{
	g_return_if_fail (LRG_IS_GROUND_COMPONENT (self));
	/* the prints of feet are finer ground of their own */
	g_clear_pointer (&self->saved_soles, g_bytes_unref);
	if (self->draw != NULL)
		_lrg_ground_draw_set_fine (self->draw, NULL);
	g_clear_pointer (&self->soles, _lrg_ground_soles_free);
	g_clear_object (&self->ejecta);
	if (self->ground != NULL)
	{
		lrg_ground_clear (self->ground);
		/* begins anew with the next step */
		lrg_ground_stop_weather (self->ground);
	}
	/* what was thrown lies where nothing was thrown */
	if (self->draw != NULL && _lrg_ground_draw_get_spray (self->draw) != NULL)
		lrg_ground_spray_clear (_lrg_ground_draw_get_spray (self->draw));
}
