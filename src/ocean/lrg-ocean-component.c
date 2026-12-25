/* lrg-ocean-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgOceanComponent: wires an LrgOcean to a level.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-ocean-component.h"
#include "lrg-ocean-component-private.h"
#include "lrg-ocean-private.h"
#include "lrg-sea-patch-private.h"
#include "lrg-surf-private.h"
#include "../air/lrg-air-sound-private.h"
#include "../air/lrg-air-sound-component.h"
#include "../graphics/lrg-camera3d.h"
#include "../graphics/lrg-light-set.h"
#include "../graphics/lrg-water-sea-private.h"
#include "../landscape/lrg-landscape-component.h"
#include "../liquid/lrg-liquid-air-private.h"
#include "../liquid/lrg-liquid-component-private.h"
#include "../save/lrg-saveable.h"
#include "../save/lrg-save-context.h"
#include "../world3d/components/lrg-terrain-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../world3d/lrg-world3d.h"

struct _LrgOceanComponent
{
	LrgComponent       parent_instance;

	/* the properties */
	gfloat             wind_speed;
	gfloat             wind_heading;
	gboolean           follow_wind;
	gfloat             fetch;
	gfloat             hours;
	gfloat             growth;
	gchar             *spectrum;
	gfloat             peakedness;
	guint              seed;
	gfloat             swell_height;
	gfloat             swell_period;
	gfloat             swell_direction;
	gfloat             depth;
	gfloat             current[2];
	gfloat             tide_range;
	gfloat             tide_period;
	gfloat             tide_phase;
	gfloat             tide_current[2];
	gboolean           ground;
	guint              near_cells;
	gfloat             near_cell;
	guint              surf_cells;
	gfloat             surf_cell;
	gfloat             algae;
	gfloat             sediment;
	gfloat             quality;
	gboolean           floating;
	gboolean           lens_drops;

	gboolean           begun;          /* the sea has had its first waves */
	gboolean           sea_changed;
	gboolean           near_changed;
	gboolean           grounded;       /* the ocean knows of the ground */
	gfloat             blown[2];       /* the wind so far */
	LrgWorld3D        *home;           /* weak */
	LrgOcean          *ocean;
	LrgWaterSurface   *surface;
	LrgLiquidFloating *floats;
	LiquidAir         *air;
	LiquidWind         wind;
	gulong             splash;
	LrgBuoyancy       *hears;
	GPtrArray         *grounds;        /* what gives heights, looked up now and then */
	guint              turn;
	GHashTable        *tiles;          /* key -> Tile, the ground that was looked at */
	gpointer           last_tile;
	gint64             last_tile_key;
	guint              ahead;          /* the next place around the surf to look at */
	gfloat             focus[3];
	gboolean           has_focus;
	gfloat             wet;            /* of the lens */
	gdouble            seen;           /* when it was drawn last */
	gchar             *save_id;
	gchar             *saved;
	GHashTable        *dry;            /* owner -> DryPlace */
	OceanSpray        *spray;
	OceanVoice         hiss;           /* of the sea all around */
	OceanVoice         breakers;       /* on the beach */
};

typedef struct
{
	LrgOceanDryFunc func;
	gpointer        data;
} DryPlace;

static void lrg_ocean_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgOceanComponent, lrg_ocean_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_ocean_component_saveable_init))

enum
{
	PROP_0,
	PROP_WIND_SPEED,
	PROP_WIND_HEADING,
	PROP_FOLLOW_WIND,
	PROP_FETCH,
	PROP_HOURS,
	PROP_GROWTH,
	PROP_SPECTRUM,
	PROP_PEAKEDNESS,
	PROP_SEED,
	PROP_SWELL_HEIGHT,
	PROP_SWELL_PERIOD,
	PROP_SWELL_DIRECTION,
	PROP_DEPTH,
	PROP_CURRENT_X,
	PROP_CURRENT_Z,
	PROP_TIDE_RANGE,
	PROP_TIDE_PERIOD,
	PROP_TIDE_PHASE,
	PROP_TIDE_CURRENT_X,
	PROP_TIDE_CURRENT_Z,
	PROP_GROUND,
	PROP_NEAR_CELLS,
	PROP_NEAR_CELL,
	PROP_SURF_CELLS,
	PROP_SURF_CELL,
	PROP_ALGAE,
	PROP_SEDIMENT,
	PROP_QUALITY,
	PROP_FLOATING,
	PROP_LENS_DROPS,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

/* ==========================================================================
 * The level around it
 * ========================================================================== */

/* The ground under a point: terrain and landscapes know theirs; else it is the
 * lowest thing that does not move. */
static gfloat
look_down (LrgOceanComponent *self,
           gfloat             x,
           gfloat             z)
{
	const gfloat       level = lrg_ocean_get_level (self->ocean);
	const gfloat       none = level - self->depth;
	LrgDynamicsWorld  *physics;
	gfloat             best = none;
	gboolean           found = FALSE;
	guint              i;

	for (i = 0; self->grounds != NULL && i < self->grounds->len; i++)
	{
		gpointer g = g_ptr_array_index (self->grounds, i);
		gfloat   y = 0.0f;

		if (LRG_IS_TERRAIN_COMPONENT (g) ? lrg_terrain_component_height_at (g, x, z, &y) : lrg_landscape_component_height_at (g, x, z, &y))
		{
			best = found ? MAX (best, y) : y;
			found = TRUE;
		}
	}
	if (found)
		return best;
	physics = self->home != NULL ? lrg_world3d_get_physics (self->home) : NULL;
	if (physics != NULL)
	{
		const gfloat      from[3] = { x, level + 100.0f, z };
		const gfloat      down[3] = { 0.0f, -1.0f, 0.0f };
		g_autoptr(GArray) hits = lrg_dynamics_world_raycast_all (physics, from, down, 300.0f + 2.0f * self->depth, G_MAXUINT32, G_MAXUINT);

		for (i = 0; hits != NULL && i < hits->len; i++)
		{
			const LrgRayHit    *hit = &g_array_index (hits, LrgRayHit, i);
			LrgDynamicsBodyKind kind;

			if (!lrg_dynamics_world_get_body_kind (physics, hit->body, &kind, NULL) || kind != LRG_DYNAMICS_BODY_STATIC)
				continue;
			/* under a pier it is the sand */
			best = found ? MIN (best, hit->point[1]) : hit->point[1];
			found = TRUE;
		}
	}
	return best;
}

static void forget_ground (LrgOceanComponent *self);

#define TILE      (32)          /* places a side */
#define TILE_STEP (0.5f)        /* m between them */
#define MOST_TILES (1024)

/* Heights of a square of ground, each looked up when it is first asked for. */
typedef struct
{
	guint  looked;               /* the turn it began in */
	gfloat height[TILE * TILE];  /* NAN: not yet */
} Tile;

static gfloat *
place_of (LrgOceanComponent *self,
          gint               x,
          gint               z)
{
	const gint tx = x >> 5;
	const gint tz = z >> 5;
	gint64     key = ((gint64) tx << 32) | (guint32) tz;
	Tile      *tile = self->last_tile_key == key ? self->last_tile : g_hash_table_lookup (self->tiles, &key);
	guint      i;

	/* what is built or blown away is seen some seconds later */
	if (tile == NULL || self->turn - tile->looked > 1200u)
	{
		if (tile == NULL)
		{
			if (g_hash_table_size (self->tiles) >= MOST_TILES)
				forget_ground (self);
			tile = g_new (Tile, 1);
			g_hash_table_insert (self->tiles, g_memdup2 (&key, sizeof key), tile);
		}
		tile->looked = self->turn;
		for (i = 0; i < TILE * TILE; i++)
			tile->height[i] = NAN;
	}
	self->last_tile = tile;
	self->last_tile_key = key;
	return &tile->height[(z & (TILE - 1)) * TILE + (x & (TILE - 1))];
}

static gfloat
height_of (LrgOceanComponent *self,
           gint               x,
           gint               z)
{
	gfloat *y = place_of (self, x, z);

	if (isnan (*y))
		*y = look_down (self, (gfloat) x * TILE_STEP, (gfloat) z * TILE_STEP);
	return *y;
}

#define AHEAD       (9.0f)     /* m around the surf */
#define AHEAD_SCAN  (1500)     /* places a step, most of which are known */
#define AHEAD_LOOKS (60)       /* and those that are looked at */

/* The surf's square goes with the player, eight cells at a time.  All the ground
 * of such a strip in one step would be thousands of rays: some are looked at in
 * every step before it comes there, and what is known already is looked at anew,
 * in turns. */
static void
look_ahead (LrgOceanComponent *self)
{
	LrgSurf      *surf = lrg_ocean_get_surf (self->ocean);
	const gfloat  half = surf != NULL ? 0.5f * lrg_surf_get_n_cells (surf) * lrg_surf_get_cell_size (surf) : 0.0f;
	const guint   side = (guint) (2.0f * (half + AHEAD) / TILE_STEP) + 1;
	guint         looks = 0;
	guint         i;
	gint          x0, z0;

	/* coarse and wide squares are not kept in tiles: there are too few */
	if (surf == NULL || half > 100.0f || !(fabsf (self->focus[0]) < 1e8f) || !(fabsf (self->focus[2]) < 1e8f))
		return;
	x0 = (gint) floorf (self->focus[0] / TILE_STEP) - (gint) (side / 2);
	z0 = (gint) floorf (self->focus[2] / TILE_STEP) - (gint) (side / 2);
	for (i = 0; i < AHEAD_SCAN && looks < AHEAD_LOOKS; i++)
	{
		const gint x = x0 + (gint) (self->ahead % side);
		const gint z = z0 + (gint) (self->ahead / side % side);
		gfloat    *y = place_of (self, x, z);

		((Tile *) self->last_tile)->looked = self->turn;
		/* of those that are known a 25th: all of them in some 15 seconds */
		if (isnan (*y) || (self->ahead + self->turn) % 25u == 0)
		{
			*y = look_down (self, (gfloat) x * TILE_STEP, (gfloat) z * TILE_STEP);
			looks++;
		}
		self->ahead = (self->ahead + 1) % (side * side);
	}
}

/* Between four places that were looked at: a ray for every question would cost
 * more than all of the water. */
static gfloat
ground_at (gfloat   x,
           gfloat   z,
           gpointer user_data)
{
	LrgOceanComponent *self = user_data;
	const gdouble      fx = (gdouble) x / TILE_STEP;
	const gdouble      fz = (gdouble) z / TILE_STEP;
	gint               ix, iz;
	gfloat             u, v;

	if (!(fabs (fx) < 1e9) || !(fabs (fz) < 1e9))
		return lrg_ocean_get_level (self->ocean) - self->depth;
	ix = (gint) floor (fx);
	iz = (gint) floor (fz);
	u = (gfloat) (fx - ix);
	v = (gfloat) (fz - iz);
	if (u == 0.0f && v == 0.0f)
	{
		/* One of the places itself, and one ray.  The map of the ground for
		 * drawing asks for places far apart: no tile is kept for each of them. */
		gint64      key = ((gint64) (ix >> 5) << 32) | (guint32) (iz >> 5);
		const Tile *tile = g_hash_table_lookup (self->tiles, &key);
		gfloat      y = tile != NULL ? tile->height[(iz & (TILE - 1)) * TILE + (ix & (TILE - 1))] : NAN;

		return isnan (y) ? look_down (self, x, z) : y;
	}
	return (1.0f - v) * ((1.0f - u) * height_of (self, ix, iz) + u * height_of (self, ix + 1, iz)) +
	       v * ((1.0f - u) * height_of (self, ix, iz + 1) + u * height_of (self, ix + 1, iz + 1));
}

static void
forget_ground (LrgOceanComponent *self)
{
	if (self->tiles != NULL)
		g_hash_table_remove_all (self->tiles);
	self->last_tile = NULL;
	self->last_tile_key = G_MININT64;
}

static gboolean
is_dry (const gfloat *point,
        gpointer      user_data)
{
	LrgOceanComponent *self = user_data;
	GHashTableIter     iter;
	gpointer           value;

	g_hash_table_iter_init (&iter, self->dry);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		const DryPlace *place = value;

		if (place->func (point, place->data))
			return TRUE;
	}
	return FALSE;
}

void
_lrg_ocean_component_set_dry (LrgOceanComponent *self,
                              gpointer           owner,
                              LrgOceanDryFunc    func,
                              gpointer           user_data)
{
	if (self->dry == NULL)
		return;
	if (func == NULL)
		g_hash_table_remove (self->dry, owner);
	else
	{
		DryPlace *place = g_new (DryPlace, 1);

		place->func = func;
		place->data = user_data;
		g_hash_table_insert (self->dry, owner, place);
	}
	if (self->ocean != NULL)
		lrg_ocean_set_dry_func (self->ocean, g_hash_table_size (self->dry) > 0 ? is_dry : NULL, self, NULL);
}

static void
find_grounds (LrgOceanComponent *self,
              LrgWorld3D        *world)
{
	g_autoptr(GPtrArray) terrains = lrg_world3d_get_components_of_type (world, LRG_TYPE_TERRAIN_COMPONENT);
	g_autoptr(GPtrArray) lands = lrg_world3d_get_components_of_type (world, LRG_TYPE_LANDSCAPE_COMPONENT);
	guint                i;

	if (self->grounds == NULL)
		self->grounds = g_ptr_array_new_with_free_func (g_object_unref);
	g_ptr_array_set_size (self->grounds, 0);
	for (i = 0; i < terrains->len; i++)
		g_ptr_array_add (self->grounds, g_object_ref (g_ptr_array_index (terrains, i)));
	for (i = 0; i < lands->len; i++)
		g_ptr_array_add (self->grounds, g_object_ref (g_ptr_array_index (lands, i)));
}

static gboolean
is_there (gpointer data)
{
	LrgEntity3D *entity = lrg_component_get_entity (data);

	return entity != NULL && lrg_component_get_enabled (data) && lrg_entity3d_is_active_in_hierarchy (entity);
}

static void
splash_at (LrgOceanComponent *self,
           const gfloat      *p,
           gfloat             radius,
           gfloat             mass,
           const gfloat      *velocity)
{
	const gfloat    speed = -velocity[1];
	LrgLiquidSample s;

	if (self->ocean == NULL || !lrg_liquid_field_sample (LRG_LIQUID_FIELD (self->ocean), p, &s) || fabsf (s.surface - p[1]) > 1.0f + radius)
		return;
	{
		const gfloat at[3] = { p[0], s.surface, p[2] };

		lrg_ocean_add_foam (self->ocean, p[0], p[2], 1.5f * radius + 0.1f * MAX (speed, 0.0f), CLAMP (0.25f * speed, 0.0f, 1.0f));
		_lrg_ocean_spray_splash (self->spray, at, radius, speed, velocity);
	}
	_lrg_ocean_strike (self->ocean, p, radius, 0.5f * mass * speed);
}

void
_lrg_ocean_component_splash (LrgWorld3D   *world,
                             const gfloat *point,
                             gfloat        radius,
                             gfloat        mass,
                             const gfloat *velocity)
{
	LrgOceanComponent *self = lrg_ocean_component_find (world);

	if (self != NULL && self->spray != NULL)
		splash_at (self, point, radius, mass, velocity);
}

static void
on_splash (LrgBuoyancy       *buoyancy,
           LrgLiquidSplash   *splash,
           LrgOceanComponent *self)
{
	(void) buoyancy;
	splash_at (self, splash->position, splash->radius, splash->mass, splash->velocity);
}

static void
stop_floating (LrgOceanComponent *self)
{
	g_clear_signal_handler (&self->splash, self->hears);
	g_clear_object (&self->hears);
	if (self->floats == NULL)
		return;
	if (self->ocean != NULL)
		lrg_buoyancy_remove_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->ocean));
	g_clear_pointer (&self->floats, _lrg_liquid_floating_leave);
}

static void
ensure_floating (LrgOceanComponent *self,
                 LrgWorld3D        *world)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);

	if (self->floats != NULL && (!self->floating || physics != self->floats->physics))
		stop_floating (self);
	if (physics == NULL || !self->floating || self->floats != NULL)
		return;
	self->floats = _lrg_liquid_floating_join (physics);
	lrg_buoyancy_add_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->ocean));
	_lrg_buoyancy_ask_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->ocean), is_there, self);
	self->hears = g_object_ref (self->floats->buoyancy);
	self->splash = g_signal_connect (self->hears, "splash", G_CALLBACK (on_splash), self);
}

/* The way a compass direction points: 0 along x, 90 along z. */
static void
way_of (gfloat  degrees,
        gfloat *out)
{
	const gfloat a = fmodf (degrees, 360.0f) * (gfloat) (G_PI / 180.0);

	out[0] = cosf (a);
	out[1] = sinf (a);
}

/* The wind over the water: that of the air when the level has some that moves,
 * and slowly, for a gust is over before the sea knows of it. */
static void
follow_wind (LrgOceanComponent *self,
             LrgWorld3D        *world,
             gfloat             step)
{
	gfloat want[2];
	gfloat speed;
	guint  k;

	way_of (self->wind_heading, want);
	want[0] *= self->wind_speed;
	want[1] *= self->wind_speed;
	if (self->follow_wind && _lrg_liquid_wind_take (&self->wind, world, &speed))
	{
		const gfloat at[3] = { self->focus[0], lrg_ocean_get_level (self->ocean) + 10.0f, self->focus[2] };
		gfloat       v[3] = { 0.0f, 0.0f, 0.0f };

		_lrg_liquid_wind_at (at, v, &self->wind);
		if (isfinite (v[0]) && isfinite (v[2]))
		{
			want[0] = v[0];
			want[1] = v[2];
		}
	}
	for (k = 0; k < 2; k++)
		self->blown[k] += (want[k] - self->blown[k]) * (self->begun ? 1.0f - expf (-step / 15.0f) : 1.0f);
	/* the sea looks at its wind anew only when it is another one */
	{
		gfloat now[2];

		lrg_sea_get_wind (lrg_ocean_get_sea (self->ocean), &now[0], &now[1]);
		if (!self->begun || hypotf (now[0] - self->blown[0], now[1] - self->blown[1]) > 0.02f * (1.0f + hypotf (self->blown[0], self->blown[1])))
			lrg_sea_set_wind (lrg_ocean_get_sea (self->ocean), self->blown[0], self->blown[1]);
	}
}

static void
apply_sea (LrgOceanComponent *self)
{
	LrgSea                *sea = lrg_ocean_get_sea (self->ocean);
	g_autoptr(GEnumClass)  klass = g_type_class_ref (LRG_TYPE_SEA_SPECTRUM);
	const GEnumValue      *kind = self->spectrum != NULL ? g_enum_get_value_by_nick (klass, self->spectrum) : NULL;
	gfloat                 way[2];

	if (kind == NULL && self->spectrum != NULL)
	{
		g_warning ("LrgOceanComponent: there is no spectrum '%s'", self->spectrum);
		g_clear_pointer (&self->spectrum, g_free);
	}
	lrg_sea_set_depth (sea, self->depth);
	lrg_sea_set_fetch (sea, self->fetch);
	lrg_sea_set_growth (sea, self->growth);
	lrg_sea_set_seed (sea, self->seed);
	lrg_sea_set_spectrum (sea, kind != NULL ? (LrgSeaSpectrum) kind->value : LRG_SEA_SPECTRUM_JONSWAP, self->peakedness);
	way_of (self->swell_direction, way);
	lrg_sea_set_swell (sea, self->swell_height, self->swell_period, way[0], way[1]);
	lrg_ocean_set_current (self->ocean, self->current[0], self->current[1], self->tide_current[0], self->tide_current[1]);
	lrg_ocean_set_murk (self->ocean, self->algae, self->sediment);
	self->sea_changed = FALSE;
}

/* Everything up to the first step of a level. */
static void
prepare (LrgOceanComponent *self,
         LrgWorld3D        *world,
         LrgEntity3D       *entity,
         gfloat             step)
{
	gfloat position[3];

	if (self->home != world)
	{
		stop_floating (self);
		g_set_weak_pointer (&self->home, world);
		self->grounded = FALSE;
		self->turn = 0;
		forget_ground (self);
	}
	lrg_entity3d_get_world_position (entity, position);
	if (isfinite (position[1]))
		lrg_ocean_set_level (self->ocean, position[1]);
	if (!self->has_focus)
	{
		LrgCamera *camera = lrg_world3d_get_active_camera (world);

		if (LRG_IS_CAMERA3D (camera))
		{
			g_autoptr(GrlVector3) at = lrg_camera3d_get_position (LRG_CAMERA3D (camera));

			self->focus[0] = at->x;
			self->focus[1] = at->y;
			self->focus[2] = at->z;
		}
	}
	if (self->sea_changed)
		apply_sea (self);
	if (self->near_changed)
	{
		lrg_ocean_set_patch (self->ocean, self->near_cells, self->near_cell);
		lrg_ocean_set_surf (self->ocean, self->ground ? self->surf_cells : 0, self->surf_cell);
		self->near_changed = FALSE;
	}
	if (self->ground && self->turn % 120u == 0)
		find_grounds (self, world);
	self->turn++;
	follow_wind (self, world, step);
	if (!self->begun)
	{
		lrg_ocean_set_tide (self->ocean, self->tide_range, self->tide_period, self->tide_phase);
		lrg_sea_settle (lrg_ocean_get_sea (self->ocean), self->hours);
		self->begun = TRUE;
	}
	if (self->saved != NULL)
	{
		/* the wind over the sea is that of the save, and goes on from there */
		if (_lrg_ocean_from_text (self->ocean, self->saved))
			lrg_sea_get_wind (lrg_ocean_get_sea (self->ocean), &self->blown[0], &self->blown[1]);
		else
			g_warning ("LrgOceanComponent: the saved sea cannot be read, so it begins anew");
		g_clear_pointer (&self->saved, g_free);
	}
	/* a step or two later the things of the level are in its physics */
	if (self->ground != self->grounded && (self->turn > 2u || !self->ground))
	{
		forget_ground (self);
		lrg_ocean_move_to (self->ocean, self->focus[0], self->focus[2]);
		lrg_ocean_set_ground (self->ocean, self->ground ? ground_at : NULL, self, NULL);
		self->grounded = self->ground;
	}
	ensure_floating (self, world);
}

void
_lrg_ocean_component_spray (LrgWorld3D   *world,
                            gboolean      bubbles,
                            const gfloat *point,
                            gfloat        radius,
                            const gfloat *velocity,
                            gfloat        spread,
                            guint         n)
{
	LrgOceanComponent *self = lrg_ocean_component_find (world);

	if (self != NULL && self->spray != NULL)
		_lrg_ocean_spray_add (self->spray, bubbles, point, radius, velocity, spread, n);
}

/* The sea around whoever listens, and the beach. */
static void
sound (LrgOceanComponent *self,
       LrgWorld3D        *world)
{
	LrgAirSoundComponent *listens = lrg_air_sound_component_find (world);
	gfloat                head[3];
	gfloat                place[3];
	LrgSurf              *surf = lrg_ocean_get_surf (self->ocean);

	if (listens == NULL || !_lrg_air_sound_component_get_head (listens, head))
	{
		_lrg_ocean_voice_stop (&self->hiss);
		_lrg_ocean_voice_stop (&self->breakers);
		return;
	}
	/* it has no place: it is as loud as it is, wherever one goes */
	place[0] = head[0] - 5.0f * (self->blown[0] >= 0.0f ? 1.0f : -1.0f);
	place[1] = MAX (head[1], lrg_ocean_get_level (self->ocean) + 0.5f);
	place[2] = head[2] - 3.0f;
	if (_lrg_ocean_voice_play (&self->hiss, world, place, 15.0f, 17u))
		lrg_ocean_sound_set_sea (self->hiss.sound, MAX (hypotf (self->blown[0], self->blown[1]), 0.0f), _lrg_air_sound_component_is_under (listens));
	if (surf != NULL && lrg_surf_is_near (surf) && lrg_surf_get_breaking (surf) > 10.0f && _lrg_surf_listen (surf, head[0], head[2], place) > 0.0f)
	{
		if (_lrg_ocean_voice_play (&self->breakers, world, place, 0.0f, 23u))
			lrg_ocean_sound_set_surf (self->breakers.sound, lrg_surf_get_breaking (surf));
	}
	else if (self->breakers.sound != NULL)
		lrg_ocean_sound_set_surf (self->breakers.sound, 0.0f);
}

static void
lrg_ocean_component_fixed_update (LrgComponent *component,
                                  gfloat        step)
{
	LrgOceanComponent *self = LRG_OCEAN_COMPONENT (component);
	LrgEntity3D       *entity = lrg_component_get_entity (component);
	LrgWorld3D        *world = lrg_component_get_world3d (component);

	if (entity == NULL || world == NULL || self->ocean == NULL || !(step > 0.0f) || !isfinite (step))
		return;
	prepare (self, world, entity, step);
	if (self->grounded)
		look_ahead (self);
	lrg_ocean_move_to (self->ocean, self->focus[0], self->focus[2]);
	lrg_ocean_advance (self->ocean, step);
	{
		const gfloat wind[3] = { 0.7f * self->blown[0], 0.0f, 0.7f * self->blown[1] };

		_lrg_ocean_spray_advance (self->spray, self->ocean, wind, step);
	}
	if (self->turn % 3u == 0)
		sound (self, world);
	_lrg_liquid_air_step (self->air, world, NULL, self->floats != NULL ? self->floats->buoyancy : NULL, NULL, step);
}

static void
leave (LrgOceanComponent *self,
       LrgWorld3D        *world)
{
	_lrg_ocean_voice_stop (&self->hiss);
	_lrg_ocean_voice_stop (&self->breakers);
	if (self->air != NULL)
		_lrg_liquid_air_leave (self->air, world);
	stop_floating (self);
	if (self->ocean != NULL && self->grounded)
		lrg_ocean_set_ground (self->ocean, NULL, NULL, NULL);
	self->grounded = FALSE;
	forget_ground (self);
	g_clear_pointer (&self->grounds, g_ptr_array_unref);
	g_clear_weak_pointer (&self->home);
	/* the next level has a sea of its own */
	self->begun = FALSE;
}

static void
lrg_ocean_component_world_exited (LrgComponent *component,
                                  LrgWorld3D   *world)
{
	leave (LRG_OCEAN_COMPONENT (component), world);
}

static void
on_enabled (LrgOceanComponent *self)
{
	if (lrg_component_get_enabled (LRG_COMPONENT (self)))
		return;
	_lrg_ocean_voice_stop (&self->hiss);
	_lrg_ocean_voice_stop (&self->breakers);
	if (self->air != NULL)
		_lrg_liquid_air_leave (self->air, lrg_component_get_world3d (LRG_COMPONENT (self)));
	stop_floating (self);
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

/* What the draw callback needs (the list owns it). */
typedef struct
{
	LrgOceanComponent *self;
	gfloat             eye[3];
} OceanDraw;

static void
ocean_draw_free (gpointer data)
{
	OceanDraw *d = data;

	g_object_unref (d->self);
	g_free (d);
}

static void
draw_ocean (const LrgRenderItem *item,
            LrgRenderCategory    category,
            gpointer             pass_data)
{
	OceanDraw             *d = item->user_data;
	LrgOceanComponent     *self = d->self;
	LrgWaterSurface       *surface = self->surface;
	LrgWorld3DRenderer    *renderer = LRG_IS_WORLD3D_RENDERER (pass_data) ? LRG_WORLD3D_RENDERER (pass_data) : NULL;
	LrgLightSet           *lights = renderer != NULL ? lrg_world3d_renderer_get_light_set (renderer) : NULL;
	g_autoptr(LrgLightSet) previous = NULL;
	const gdouble          now = self->ocean != NULL ? lrg_ocean_get_time (self->ocean) : 0.0;

	if (category != LRG_RENDER_CATEGORY_TRANSPARENT || self->ocean == NULL)
		return;
	if (renderer != NULL && lrg_world3d_renderer_is_depth_pass (renderer))
	{
		lrg_water_surface_draw_depth (surface, 0.0f);
		return;
	}
	rlDrawRenderBatchActive ();
	if (renderer != NULL)
	{
		gfloat   sun[3];
		GrlColor glint = { 255, 242, 217, 255 };

		lrg_world3d_renderer_get_sun_direction (renderer, sun);
		lrg_water_surface_set_sun (surface, sun, &glint);
	}
	/* water on the lens runs off in some seconds */
	{
		const gfloat above = d->eye[1] - lrg_ocean_get_height (self->ocean, d->eye[0], d->eye[2]);

		self->wet = above < 0.02f ? 1.0f : MAX (self->wet - (gfloat) CLAMP (now - self->seen, 0.0, 1.0) / 6.0f, 0.0f);
		self->seen = now;
		_lrg_ocean_set_lens (self->ocean, self->lens_drops && above > 0.0f ? self->wet : 0.0f);
	}
	lrg_ocean_update_surface (self->ocean, surface, d->eye, self->quality);
	lrg_water_surface_set_reflection (surface, self->quality >= 0.4f ? LRG_WATER_REFLECTION_MARCHED : LRG_WATER_REFLECTION_SIMPLE);
	lrg_water_surface_capture_scene (surface);
	if (lrg_light_set_get_bound () != NULL)
		previous = g_object_ref (lrg_light_set_get_bound ());
	if (lights != NULL)
		lrg_light_set_bind (lights);
	(void) _lrg_water_surface_draw_below (surface, d->eye);
	lrg_water_surface_draw (surface, d->eye, 0.0f);
	_lrg_ocean_spray_draw (self->spray, d->eye);
	if (self->wet > 0.0f && self->lens_drops)
		(void) _lrg_water_surface_draw_lens (surface);
	rlDrawRenderBatchActive ();
	if (previous != NULL)
		lrg_light_set_bind (previous);
	else
		lrg_light_set_unbind ();
}

static void
lrg_ocean_component_collect_render (LrgComponent  *component,
                                    LrgRenderList *list)
{
	LrgOceanComponent *self = LRG_OCEAN_COMPONENT (component);
	LrgEntity3D       *entity = lrg_component_get_entity (component);
	LrgWorld3D        *world = lrg_component_get_world3d (component);
	LrgRenderItem      item;
	LrgBoundingBox3D   local;
	OceanDraw         *d;
	gfloat             eye[3];

	if (entity == NULL || self->ocean == NULL)
		return;
	/* the editor draws levels that do not run */
	if ((!self->begun || self->ground != self->grounded) && world != NULL)
		prepare (self, world, entity, 1.0f / 60.0f);
	lrg_render_list_get_eye (list, eye);
	lrg_render_item_init_for_entity (&item, entity, component);
	memset (item.world_matrix, 0, sizeof item.world_matrix);
	item.world_matrix[0] = item.world_matrix[5] = item.world_matrix[10] = item.world_matrix[15] = 1.0f;
	/* it is everywhere */
	local.min.x = eye[0] - 6000.0f;
	local.min.y = MIN (lrg_ocean_get_level (self->ocean) - 40.0f, eye[1] - 1.0f);
	local.min.z = eye[2] - 6000.0f;
	local.max.x = eye[0] + 6000.0f;
	local.max.y = MAX (lrg_ocean_get_level (self->ocean) + 40.0f, eye[1] + 1.0f);
	local.max.z = eye[2] + 6000.0f;
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED | LRG_RENDER_ITEM_FLAG_DRAWS_DEPTH);
	item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | 0x1ffu;
	lrg_render_item_set_local_bounds (&item, &local);
	if (!lrg_render_list_accepts (list, &item))
		return;
	d = g_new0 (OceanDraw, 1);
	d->self = g_object_ref (self);
	memcpy (d->eye, eye, sizeof d->eye);
	item.draw_func = draw_ocean;
	item.user_data = d;
	item.user_data_destroy = ocean_draw_free;
	lrg_render_list_add (list, &item);
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_ocean_component_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgOceanComponent *self = LRG_OCEAN_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_WIND_SPEED: g_value_set_float (value, self->wind_speed); break;
	case PROP_WIND_HEADING: g_value_set_float (value, self->wind_heading); break;
	case PROP_FOLLOW_WIND: g_value_set_boolean (value, self->follow_wind); break;
	case PROP_FETCH: g_value_set_float (value, self->fetch); break;
	case PROP_HOURS: g_value_set_float (value, self->hours); break;
	case PROP_GROWTH: g_value_set_float (value, self->growth); break;
	case PROP_SPECTRUM: g_value_set_string (value, self->spectrum); break;
	case PROP_PEAKEDNESS: g_value_set_float (value, self->peakedness); break;
	case PROP_SEED: g_value_set_uint (value, self->seed); break;
	case PROP_SWELL_HEIGHT: g_value_set_float (value, self->swell_height); break;
	case PROP_SWELL_PERIOD: g_value_set_float (value, self->swell_period); break;
	case PROP_SWELL_DIRECTION: g_value_set_float (value, self->swell_direction); break;
	case PROP_DEPTH: g_value_set_float (value, self->depth); break;
	case PROP_CURRENT_X: g_value_set_float (value, self->current[0]); break;
	case PROP_CURRENT_Z: g_value_set_float (value, self->current[1]); break;
	case PROP_TIDE_RANGE: g_value_set_float (value, self->tide_range); break;
	case PROP_TIDE_PERIOD: g_value_set_float (value, self->tide_period); break;
	case PROP_TIDE_PHASE: g_value_set_float (value, self->tide_phase); break;
	case PROP_TIDE_CURRENT_X: g_value_set_float (value, self->tide_current[0]); break;
	case PROP_TIDE_CURRENT_Z: g_value_set_float (value, self->tide_current[1]); break;
	case PROP_GROUND: g_value_set_boolean (value, self->ground); break;
	case PROP_NEAR_CELLS: g_value_set_uint (value, self->near_cells); break;
	case PROP_NEAR_CELL: g_value_set_float (value, self->near_cell); break;
	case PROP_SURF_CELLS: g_value_set_uint (value, self->surf_cells); break;
	case PROP_SURF_CELL: g_value_set_float (value, self->surf_cell); break;
	case PROP_ALGAE: g_value_set_float (value, self->algae); break;
	case PROP_SEDIMENT: g_value_set_float (value, self->sediment); break;
	case PROP_QUALITY: g_value_set_float (value, self->quality); break;
	case PROP_FLOATING: g_value_set_boolean (value, self->floating); break;
	case PROP_LENS_DROPS: g_value_set_boolean (value, self->lens_drops); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_ocean_component_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgOceanComponent *self = LRG_OCEAN_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_WIND_SPEED: self->wind_speed = g_value_get_float (value); break;
	case PROP_WIND_HEADING: self->wind_heading = g_value_get_float (value); break;
	case PROP_FOLLOW_WIND: self->follow_wind = g_value_get_boolean (value); break;
	case PROP_FETCH: self->fetch = g_value_get_float (value); break;
	case PROP_HOURS: self->hours = g_value_get_float (value); break;
	case PROP_GROWTH: self->growth = g_value_get_float (value); break;
	case PROP_SPECTRUM:
		g_free (self->spectrum);
		self->spectrum = g_value_dup_string (value);
		break;
	case PROP_PEAKEDNESS: self->peakedness = g_value_get_float (value); break;
	case PROP_SEED: self->seed = g_value_get_uint (value); break;
	case PROP_SWELL_HEIGHT: self->swell_height = g_value_get_float (value); break;
	case PROP_SWELL_PERIOD: self->swell_period = g_value_get_float (value); break;
	case PROP_SWELL_DIRECTION: self->swell_direction = g_value_get_float (value); break;
	case PROP_DEPTH: self->depth = g_value_get_float (value); break;
	case PROP_CURRENT_X: self->current[0] = g_value_get_float (value); break;
	case PROP_CURRENT_Z: self->current[1] = g_value_get_float (value); break;
	case PROP_TIDE_RANGE: self->tide_range = g_value_get_float (value); break;
	case PROP_TIDE_PERIOD: self->tide_period = g_value_get_float (value); break;
	case PROP_TIDE_PHASE: self->tide_phase = g_value_get_float (value); break;
	case PROP_TIDE_CURRENT_X: self->tide_current[0] = g_value_get_float (value); break;
	case PROP_TIDE_CURRENT_Z: self->tide_current[1] = g_value_get_float (value); break;
	case PROP_GROUND: self->ground = g_value_get_boolean (value); break;
	case PROP_NEAR_CELLS: self->near_cells = g_value_get_uint (value); break;
	case PROP_NEAR_CELL: self->near_cell = g_value_get_float (value); break;
	case PROP_SURF_CELLS: self->surf_cells = g_value_get_uint (value); break;
	case PROP_SURF_CELL: self->surf_cell = g_value_get_float (value); break;
	case PROP_ALGAE: self->algae = g_value_get_float (value); break;
	case PROP_SEDIMENT: self->sediment = g_value_get_float (value); break;
	case PROP_QUALITY: self->quality = g_value_get_float (value); break;
	case PROP_FLOATING: self->floating = g_value_get_boolean (value); break;
	case PROP_LENS_DROPS: self->lens_drops = g_value_get_boolean (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	self->sea_changed = TRUE;
	if (prop_id == PROP_NEAR_CELLS || prop_id == PROP_NEAR_CELL || prop_id == PROP_SURF_CELLS || prop_id == PROP_SURF_CELL || prop_id == PROP_GROUND)
		self->near_changed = TRUE;
	/* these say what a sea begins with */
	if (prop_id == PROP_HOURS || prop_id == PROP_TIDE_RANGE || prop_id == PROP_TIDE_PERIOD || prop_id == PROP_TIDE_PHASE || prop_id == PROP_SPECTRUM)
		self->begun = FALSE;
}

static void
lrg_ocean_component_dispose (GObject *object)
{
	LrgOceanComponent *self = LRG_OCEAN_COMPONENT (object);

	leave (self, NULL);
	g_clear_pointer (&self->air, _lrg_liquid_air_free);
	g_clear_pointer (&self->dry, g_hash_table_unref);
	g_clear_pointer (&self->tiles, g_hash_table_unref);
	g_clear_pointer (&self->spray, _lrg_ocean_spray_free);
	if (self->ocean != NULL)
		lrg_ocean_set_dry_func (self->ocean, NULL, NULL, NULL);
	g_clear_object (&self->ocean);
	g_clear_object (&self->surface);
	G_OBJECT_CLASS (lrg_ocean_component_parent_class)->dispose (object);
}

static void
lrg_ocean_component_finalize (GObject *object)
{
	LrgOceanComponent *self = LRG_OCEAN_COMPONENT (object);

	_lrg_liquid_wind_clear (&self->wind);
	g_free (self->spectrum);
	g_free (self->save_id);
	g_free (self->saved);
	G_OBJECT_CLASS (lrg_ocean_component_parent_class)->finalize (object);
}

static void
lrg_ocean_component_class_init (LrgOceanComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_ocean_component_dispose;
	object_class->finalize = lrg_ocean_component_finalize;
	object_class->get_property = lrg_ocean_component_get_property;
	object_class->set_property = lrg_ocean_component_set_property;
	component_class->fixed_update = lrg_ocean_component_fixed_update;
	component_class->collect_render = lrg_ocean_component_collect_render;
	component_class->world_exited = lrg_ocean_component_world_exited;

	/**
	 * LrgOceanComponent:wind-speed:
	 *
	 * m/s, 10 m above the water, where no air-flow3d says otherwise.
	 *
	 * Since: 0.36
	 */
	props[PROP_WIND_SPEED] = g_param_spec_float ("wind-speed", NULL, "m/s at 10 m", 0.0f, 80.0f, 7.0f, rw);

	/**
	 * LrgOceanComponent:wind-heading:
	 *
	 * Where the wind blows to: 0 along x, 90 along z.
	 *
	 * Since: 0.36
	 */
	props[PROP_WIND_HEADING] = g_param_spec_float ("wind-heading", NULL, "Degrees from x to z", -36000.0f, 36000.0f, 0.0f, rw);

	/**
	 * LrgOceanComponent:follow-wind:
	 *
	 * Whether the wind of an #LrgAirFlowComponent in the level blows here too.
	 *
	 * Since: 0.36
	 */
	props[PROP_FOLLOW_WIND] = g_param_spec_boolean ("follow-wind", NULL, "Takes the wind of an air-flow3d", TRUE, rw);

	/**
	 * LrgOceanComponent:fetch:
	 *
	 * How much open water there is upwind: some thousand metres in a bay, 1e6 on
	 * an ocean.
	 *
	 * Since: 0.36
	 */
	props[PROP_FETCH] = g_param_spec_float ("fetch", NULL, "Metres of open water upwind", 1.0f, 1e8f, 1e6f, rw);

	/**
	 * LrgOceanComponent:hours:
	 *
	 * For how long the wind has blown when the level begins, in hours; below 0 for
	 * as long as it takes.
	 *
	 * Since: 0.36
	 */
	props[PROP_HOURS] = g_param_spec_float ("hours", NULL, "How long the wind has blown; below 0: for ever", -1.0f, 1e5f, -1.0f, rw);

	/**
	 * LrgOceanComponent:growth:
	 *
	 * How much faster than in nature the sea follows another wind.
	 *
	 * Since: 0.36
	 */
	props[PROP_GROWTH] = g_param_spec_float ("growth", NULL, "How much faster than in nature seas grow", 0.0f, 1e6f, 1.0f, rw);

	/**
	 * LrgOceanComponent:spectrum:
	 *
	 * An #LrgSeaSpectrum by its name.
	 *
	 * Since: 0.36
	 */
	props[PROP_SPECTRUM] = g_param_spec_string ("spectrum", NULL, "jonswap, tma or pierson-moskowitz", "jonswap", rw);

	/**
	 * LrgOceanComponent:peakedness:
	 *
	 * How much the peak stands out while the sea grows.
	 *
	 * Since: 0.36
	 */
	props[PROP_PEAKEDNESS] = g_param_spec_float ("peakedness", NULL, "Gamma of JONSWAP", 1.0f, 10.0f, 3.3f, rw);

	/**
	 * LrgOceanComponent:seed:
	 *
	 * The same number gives the same sea.
	 *
	 * Since: 0.36
	 */
	props[PROP_SEED] = g_param_spec_uint ("seed", NULL, "The same number gives the same sea", 0, G_MAXUINT, 1, rw);

	/**
	 * LrgOceanComponent:swell-height:
	 *
	 * Significant height of the swell, metres.
	 *
	 * Since: 0.36
	 */
	props[PROP_SWELL_HEIGHT] = g_param_spec_float ("swell-height", NULL, "Metres", 0.0f, 30.0f, 0.5f, rw);

	/**
	 * LrgOceanComponent:swell-period:
	 *
	 * Seconds from crest to crest of the swell.
	 *
	 * Since: 0.36
	 */
	props[PROP_SWELL_PERIOD] = g_param_spec_float ("swell-period", NULL, "Seconds", 1.0f, 60.0f, 10.0f, rw);

	/**
	 * LrgOceanComponent:swell-direction:
	 *
	 * Where the swell travels: 0 along x, 90 along z.
	 *
	 * Since: 0.36
	 */
	props[PROP_SWELL_DIRECTION] = g_param_spec_float ("swell-direction", NULL, "Where it travels, degrees", -360.0f, 360.0f, 30.0f, rw);

	/**
	 * LrgOceanComponent:depth:
	 *
	 * Metres to the ground, for the waves and where the level has none.
	 *
	 * Since: 0.36
	 */
	props[PROP_DEPTH] = g_param_spec_float ("depth", NULL, "Metres", 0.1f, 20000.0f, 50.0f, rw);

	/**
	 * LrgOceanComponent:current-x:
	 *
	 * The current, m/s.
	 *
	 * Since: 0.36
	 */
	props[PROP_CURRENT_X] = g_param_spec_float ("current-x", NULL, "m/s", -20.0f, 20.0f, 0.0f, rw);

	/**
	 * LrgOceanComponent:current-z:
	 *
	 * The current, m/s.
	 *
	 * Since: 0.36
	 */
	props[PROP_CURRENT_Z] = g_param_spec_float ("current-z", NULL, "m/s", -20.0f, 20.0f, 0.0f, rw);

	/**
	 * LrgOceanComponent:tide-range:
	 *
	 * Metres from low to high water.  The height of the entity is the mean.
	 *
	 * Since: 0.36
	 */
	props[PROP_TIDE_RANGE] = g_param_spec_float ("tide-range", NULL, "Metres from low to high water", 0.0f, 20.0f, 0.0f, rw);

	/**
	 * LrgOceanComponent:tide-period:
	 *
	 * Seconds from one high water to the next.
	 *
	 * Since: 0.36
	 */
	props[PROP_TIDE_PERIOD] = g_param_spec_float ("tide-period", NULL, "Seconds", 1.0f, 1e7f, 44714.0f, rw);

	/**
	 * LrgOceanComponent:tide-phase:
	 *
	 * What the level begins with: 0 high water, 0.5 low.
	 *
	 * Since: 0.36
	 */
	props[PROP_TIDE_PHASE] = g_param_spec_float ("tide-phase", NULL, "0 high water, 0.5 low", 0.0f, 1.0f, 0.25f, rw);

	/**
	 * LrgOceanComponent:tide-current-x:
	 *
	 * What the current has more while the tide comes in, m/s.
	 *
	 * Since: 0.36
	 */
	props[PROP_TIDE_CURRENT_X] = g_param_spec_float ("tide-current-x", NULL, "m/s when it comes in", -20.0f, 20.0f, 0.0f, rw);

	/**
	 * LrgOceanComponent:tide-current-z:
	 *
	 * What the current has more while the tide comes in, m/s.
	 *
	 * Since: 0.36
	 */
	props[PROP_TIDE_CURRENT_Z] = g_param_spec_float ("tide-current-z", NULL, "m/s when it comes in", -20.0f, 20.0f, 0.0f, rw);

	/**
	 * LrgOceanComponent:ground:
	 *
	 * Whether terrain, landscapes and static bodies of the level are the ground.
	 *
	 * Since: 0.36
	 */
	props[PROP_GROUND] = g_param_spec_boolean ("ground", NULL, "Terrain and static bodies are the ground", TRUE, rw);

	/**
	 * LrgOceanComponent:near-cells:
	 *
	 * Cells a side of the water around the player in which things make waves:
	 * 64, 128, 256 or 512; 0 for none.
	 *
	 * Since: 0.36
	 */
	props[PROP_NEAR_CELLS] = g_param_spec_uint ("near-cells", NULL, "Cells a side of the water with wakes, 0: none", 0, 512, 128, rw);

	/**
	 * LrgOceanComponent:near-cell:
	 *
	 * Metres a cell of it.
	 *
	 * Since: 0.36
	 */
	props[PROP_NEAR_CELL] = g_param_spec_float ("near-cell", NULL, "Metres", 0.02f, 32.0f, 0.5f, rw);

	/**
	 * LrgOceanComponent:surf-cells:
	 *
	 * Cells a side of the water that breaks on beaches near the player; 0 for
	 * none.
	 *
	 * Since: 0.36
	 */
	props[PROP_SURF_CELLS] = g_param_spec_uint ("surf-cells", NULL, "Cells a side of the water that breaks on beaches", 0, 512, 128, rw);

	/**
	 * LrgOceanComponent:surf-cell:
	 *
	 * Metres a cell of it.
	 *
	 * Since: 0.36
	 */
	props[PROP_SURF_CELL] = g_param_spec_float ("surf-cell", NULL, "Metres", 0.02f, 32.0f, 0.75f, rw);

	/**
	 * LrgOceanComponent:algae:
	 *
	 * Chlorophyll, mg/m3: 0.05 in the tropics, 1 off a coast, 10 in a green bay.
	 *
	 * Since: 0.36
	 */
	props[PROP_ALGAE] = g_param_spec_float ("algae", NULL, "Chlorophyll, mg/m3", 0.0f, 500.0f, 0.1f, rw);

	/**
	 * LrgOceanComponent:sediment:
	 *
	 * Sand and mud in the water, g/m3.
	 *
	 * Since: 0.36
	 */
	props[PROP_SEDIMENT] = g_param_spec_float ("sediment", NULL, "Sand and mud, g/m3", 0.0f, 1e5f, 0.0f, rw);

	/**
	 * LrgOceanComponent:quality:
	 *
	 * How fine it is drawn.
	 *
	 * Since: 0.36
	 */
	props[PROP_QUALITY] = g_param_spec_float ("quality", NULL, "0 to 1", 0.0f, 1.0f, 0.6f, rw);

	/**
	 * LrgOceanComponent:floating:
	 *
	 * Whether the bodies of the level float in it.
	 *
	 * Since: 0.36
	 */
	props[PROP_FLOATING] = g_param_spec_boolean ("floating", NULL, "Bodies float", TRUE, rw);

	/**
	 * LrgOceanComponent:lens-drops:
	 *
	 * Whether water stays on the lens when the camera comes out of it.
	 *
	 * Since: 0.36
	 */
	props[PROP_LENS_DROPS] = g_param_spec_boolean ("lens-drops", NULL, "Water on the lens", TRUE, rw);

	g_object_class_install_properties (object_class, N_PROPS, props);
}

static void
lrg_ocean_component_init (LrgOceanComponent *self)
{
	self->wind_speed = 7.0f;
	self->follow_wind = TRUE;
	self->fetch = 1e6f;
	self->hours = -1.0f;
	self->growth = 1.0f;
	self->spectrum = g_strdup ("jonswap");
	self->peakedness = 3.3f;
	self->seed = 1;
	self->swell_height = 0.5f;
	self->swell_period = 10.0f;
	self->swell_direction = 30.0f;
	self->depth = 50.0f;
	self->tide_period = 44714.0f;
	self->tide_phase = 0.25f;
	self->ground = TRUE;
	self->near_cells = 128;
	self->near_cell = 0.5f;
	self->surf_cells = 128;
	self->surf_cell = 0.75f;
	self->algae = 0.1f;
	self->quality = 0.6f;
	self->floating = TRUE;
	self->lens_drops = TRUE;
	self->sea_changed = TRUE;
	self->near_changed = TRUE;
	self->ocean = lrg_ocean_new (NULL);
	self->surface = lrg_water_surface_new ();
	self->air = _lrg_liquid_air_new ();
	self->spray = _lrg_ocean_spray_new ();
	self->tiles = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, g_free);
	self->last_tile_key = G_MININT64;
	self->dry = g_hash_table_new_full (NULL, NULL, NULL, g_free);
	_lrg_liquid_wind_init (&self->wind);
	lrg_water_surface_set_environment_reflection (self->surface, 1.0f);
	lrg_water_surface_set_optics (self->surface, 0.9f, 1.0f, 0.05f, 60.0f);
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgOceanComponent *
lrg_ocean_component_new (void)
{
	return g_object_new (LRG_TYPE_OCEAN_COMPONENT, NULL);
}

LrgOceanComponent *
lrg_ocean_component_find (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	g_return_val_if_fail (world == NULL || LRG_IS_WORLD3D (world), NULL);
	if (world == NULL)
		return NULL;
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_OCEAN_COMPONENT);
	for (i = 0; i < all->len; i++)
		if (is_there (g_ptr_array_index (all, i)))
			return g_ptr_array_index (all, i);
	return NULL;
}

LrgOcean *
lrg_ocean_component_get_ocean (LrgOceanComponent *self)
{
	g_return_val_if_fail (LRG_IS_OCEAN_COMPONENT (self), NULL);
	return self->ocean;
}

LrgWaterSurface *
lrg_ocean_component_get_surface (LrgOceanComponent *self)
{
	g_return_val_if_fail (LRG_IS_OCEAN_COMPONENT (self), NULL);
	return self->surface;
}

LrgBuoyancy *
lrg_ocean_component_get_buoyancy (LrgOceanComponent *self)
{
	g_return_val_if_fail (LRG_IS_OCEAN_COMPONENT (self), NULL);
	return self->floats != NULL ? self->floats->buoyancy : NULL;
}

void
lrg_ocean_component_set_focus (LrgOceanComponent *self,
                               const gfloat      *point)
{
	g_return_if_fail (LRG_IS_OCEAN_COMPONENT (self));
	if (point != NULL && (!isfinite (point[0]) || !isfinite (point[1]) || !isfinite (point[2])))
		return;
	self->has_focus = point != NULL;
	if (point != NULL)
		memcpy (self->focus, point, sizeof self->focus);
}

/* ==========================================================================
 * LrgSaveable
 * ========================================================================== */

void
_lrg_ocean_write_speed (LrgSaveContext *context,
                        const gchar    *name,
                        const gfloat   *speed)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		g_autofree gchar *key = g_strdup_printf ("%s-%c", name, (gchar) ('x' + k));

		lrg_save_context_write_double (context, key, speed[k]);
	}
}

void
_lrg_ocean_read_speed (LrgSaveContext *context,
                       const gchar    *name,
                       gfloat         *out_speed)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		g_autofree gchar *key = g_strdup_printf ("%s-%c", name, (gchar) ('x' + k));
		const gdouble     v = lrg_save_context_read_double (context, key, 0.0);

		out_speed[k] = isfinite (v) ? (gfloat) CLAMP (v, -100.0, 100.0) : 0.0f;
	}
}

static const gchar *
lrg_ocean_component_get_save_id (LrgSaveable *saveable)
{
	LrgOceanComponent *self = LRG_OCEAN_COMPONENT (saveable);
	LrgEntity3D       *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "ocean";
	g_free (self->save_id);
	self->save_id = g_strconcat ("ocean-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_ocean_component_save (LrgSaveable     *saveable,
                          LrgSaveContext  *context,
                          GError         **error)
{
	LrgOceanComponent *self = LRG_OCEAN_COMPONENT (saveable);
	g_autofree gchar  *text = self->saved != NULL ? g_strdup (self->saved) : self->begun ? _lrg_ocean_to_text (self->ocean) : NULL;

	(void) error;
	if (text != NULL)
		lrg_save_context_write_string (context, "waves", text);
	return TRUE;
}

static gboolean
lrg_ocean_component_load (LrgSaveable     *saveable,
                          LrgSaveContext  *context,
                          GError         **error)
{
	LrgOceanComponent *self = LRG_OCEAN_COMPONENT (saveable);
	const gchar       *text = lrg_save_context_read_string (context, "waves", NULL);

	(void) error;
	if (text != NULL)
	{
		g_free (self->saved);
		self->saved = g_strdup (text);
	}
	return TRUE;
}

static void
lrg_ocean_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_ocean_component_get_save_id;
	iface->save = lrg_ocean_component_save;
	iface->load = lrg_ocean_component_load;
}
