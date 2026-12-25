/* lrg-voxel-weather-fx.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Rain and snow falling around the eye (0.30).
 *
 * One pool of plain values (a position in voxel space, a velocity, a
 * phase for snow's sway), living on the thread that owns the world, like
 * the renderer and the fluid effects.
 *
 * Where things stop: a lazily filled grid of columns around the eye. A
 * column's entry is the highest surface within a window around the eye
 * (from the eye minus the range up to the eye plus the range plus 24): the
 * top of the highest collidable, visible block, or the surface of a fluid
 * (a falling column lets rain through, as it does spray). A column is
 * scanned the first time something needs it and kept until the grid moves
 * (the eye crosses into another voxel) or half a second passes, so a
 * streak costs a grid lookup a frame, not a walk through the world. A
 * column is open to the sky when nothing in the window stands above the
 * point that asks; what is above the window counts as open sky (the world
 * a client holds rarely reaches higher).
 *
 * Spawning: new streaks or flakes start at random over the cylinder's
 * disc, a little above three quarters of the range over the eye, only
 * where the column is open there; at a rate that keeps max × intensity in
 * the air (the count divided by the time a fall takes). While the air
 * holds less than half that (the weather just turned, the eye arrived),
 * they start anywhere between the column's surface and the top, so a
 * shower does not take a whole fall to fill the air.
 *
 * Exposure: 25 columns in a square around the eye (three voxels apart);
 * the share of them whose surface is at or under the eye.
 *
 * Drawing: rain is a thin quad from a streak's head back along its
 * velocity, turned to the camera by the view's right vector (rain falls
 * close to straight down); snow is a camera-facing soft dot. Both go
 * through rlgl's batch, blended, without writing depth, shaded by the
 * light of their cell, in the renderer's render space.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-voxel-weather-fx.h"
#include "lrg-voxel-block-registry.h"
#include "lrg-voxel-fluid.h"
#include "../particles/lrg-particle-system.h"
#include "../graphics/lrg-wind-private.h"

/* fall speeds, voxels per second */
#define RAIN_SPEED_MIN (13.0f)
#define RAIN_SPEED_MAX (17.0f)
#define SNOW_SPEED_MIN (1.0f)
#define SNOW_SPEED_MAX (1.8f)
/* snow's sway, voxels per second at its widest */
#define SNOW_SWAY (0.45f)
/* a streak's length and width, a flake's size: voxels */
#define RAIN_LENGTH (0.8f)
#define RAIN_WIDTH (0.02f)
#define SNOW_SIZE (0.05f)
/* how high above the range the column window reaches */
#define WINDOW_EXTRA (24)
/* columns are scanned again this often, seconds */
#define COLUMN_REFRESH (0.5f)
/* a rain landing on a fluid leaves a ring this often */
#define RIPPLE_CHANCE (0.06f)
/* coordinates beyond this are ignored */
#define COORD_LIMIT (1073741824.0)
/* an entry that has not been scanned */
#define COLUMN_UNKNOWN (-1)

typedef struct
{
	gdouble p[3];
	gfloat  v[3];
	gfloat  phase;
	gfloat  size;
	guint8  kind;     /* LrgVoxelPrecipitation */
} Flake;

typedef struct
{
	gfloat  surface;  /* -INFINITY: nothing in the window */
	guint16 fluid;    /* the fluid at the surface, or air */
	gint8   state;    /* COLUMN_UNKNOWN until scanned */
} Column;

struct _LrgVoxelWeatherFx
{
	GObject                parent_instance;

	LrgVoxelWorld         *world;
	LrgVoxelFluidFx       *fluid_fx;
	LrgParticleRng        *rng;
	GArray                *flakes;      /* Flake */
	LrgVoxelPrecipitation  kind;
	gfloat                 intensity;
	gfloat                 wind[2];
	gdouble                range;
	guint                  max;
	gfloat                 daylight;
	gfloat                 budget;      /* spawns owed, fractional */
	gfloat                 time;        /* for snow's sway */
	guint64                landings;
	gfloat                 exposure;
	gboolean               sheltered;

	/* the column grid */
	Column                *columns;
	gint                   grid_n;      /* columns across */
	gint                   grid_x;      /* the voxel X of column 0 */
	gint                   grid_z;
	gint                   window_low;  /* scanned voxel Y range */
	gint                   window_high;
	gfloat                 refresh;

	Texture2D              streak;
	Texture2D              dot;
	gboolean               textures;
};

G_DEFINE_FINAL_TYPE (LrgVoxelWeatherFx, lrg_voxel_weather_fx, G_TYPE_OBJECT)

GType
lrg_voxel_precipitation_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_VOXEL_PRECIPITATION_NONE, "LRG_VOXEL_PRECIPITATION_NONE", "none" },
			{ LRG_VOXEL_PRECIPITATION_RAIN, "LRG_VOXEL_PRECIPITATION_RAIN", "rain" },
			{ LRG_VOXEL_PRECIPITATION_SNOW, "LRG_VOXEL_PRECIPITATION_SNOW", "snow" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static ("LrgVoxelPrecipitation", values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

static void
lrg_voxel_weather_fx_finalize (GObject *object)
{
	LrgVoxelWeatherFx *self = LRG_VOXEL_WEATHER_FX (object);

	/* textures exist only after a draw; the window may have closed since */
	if (self->textures && IsWindowReady ())
	{
		UnloadTexture (self->streak);
		UnloadTexture (self->dot);
	}
	g_array_unref (self->flakes);
	g_free (self->columns);
	lrg_particle_rng_free (self->rng);
	g_clear_object (&self->fluid_fx);
	g_clear_object (&self->world);

	G_OBJECT_CLASS (lrg_voxel_weather_fx_parent_class)->finalize (object);
}

static void
lrg_voxel_weather_fx_class_init (LrgVoxelWeatherFxClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_voxel_weather_fx_finalize;
}

static void
lrg_voxel_weather_fx_init (LrgVoxelWeatherFx *self)
{
	self->flakes = g_array_new (FALSE, FALSE, sizeof (Flake));
	self->rng = lrg_particle_rng_new (1);
	self->range = 16.0;
	self->max = 4096;
	self->daylight = 1.0f;
	self->exposure = 1.0f;
	self->kind = LRG_VOXEL_PRECIPITATION_NONE;
}

LrgVoxelWeatherFx *
lrg_voxel_weather_fx_new (LrgVoxelWorld *world)
{
	LrgVoxelWeatherFx *self;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), NULL);

	self = g_object_new (LRG_TYPE_VOXEL_WEATHER_FX, NULL);
	self->world = g_object_ref (world);
	return self;
}

LrgVoxelWorld *
lrg_voxel_weather_fx_get_world (LrgVoxelWeatherFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WEATHER_FX (self), NULL);

	return self->world;
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

void
lrg_voxel_weather_fx_set_seed (LrgVoxelWeatherFx *self,
                               guint64            seed)
{
	g_return_if_fail (LRG_IS_VOXEL_WEATHER_FX (self));

	lrg_particle_rng_seed (self->rng, seed);
}

void
lrg_voxel_weather_fx_set_precipitation (LrgVoxelWeatherFx     *self,
                                        LrgVoxelPrecipitation  kind,
                                        gfloat                 intensity)
{
	g_return_if_fail (LRG_IS_VOXEL_WEATHER_FX (self));

	if (kind != LRG_VOXEL_PRECIPITATION_RAIN && kind != LRG_VOXEL_PRECIPITATION_SNOW)
		kind = LRG_VOXEL_PRECIPITATION_NONE;
	if (!isfinite (intensity))
		intensity = 0.0f;
	self->kind = kind;
	self->intensity = (kind == LRG_VOXEL_PRECIPITATION_NONE) ? 0.0f : CLAMP (intensity, 0.0f, 1.0f);
}

LrgVoxelPrecipitation
lrg_voxel_weather_fx_get_precipitation (LrgVoxelWeatherFx *self,
                                        gfloat            *out_intensity)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WEATHER_FX (self), LRG_VOXEL_PRECIPITATION_NONE);

	if (out_intensity != NULL)
		*out_intensity = self->intensity;
	return self->kind;
}

void
_lrg_voxel_weather_fx_get_wind (LrgVoxelWeatherFx *self,
                                gfloat            *out)
{
	out[0] = self->wind[0];
	out[1] = self->wind[1];
}

void
lrg_voxel_weather_fx_set_wind (LrgVoxelWeatherFx *self,
                               gfloat             x,
                               gfloat             z)
{
	g_return_if_fail (LRG_IS_VOXEL_WEATHER_FX (self));

	self->wind[0] = isfinite (x) ? CLAMP (x, -40.0f, 40.0f) : 0.0f;
	self->wind[1] = isfinite (z) ? CLAMP (z, -40.0f, 40.0f) : 0.0f;
}

void
lrg_voxel_weather_fx_set_range (LrgVoxelWeatherFx *self,
                                gdouble            range)
{
	g_return_if_fail (LRG_IS_VOXEL_WEATHER_FX (self));

	self->range = isfinite (range) ? CLAMP (range, 4.0, 64.0) : 16.0;
	/* the grid is sized from the range: make it again */
	g_clear_pointer (&self->columns, g_free);
}

gdouble
lrg_voxel_weather_fx_get_range (LrgVoxelWeatherFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WEATHER_FX (self), 0.0);

	return self->range;
}

void
lrg_voxel_weather_fx_set_max_particles (LrgVoxelWeatherFx *self,
                                        guint              max)
{
	g_return_if_fail (LRG_IS_VOXEL_WEATHER_FX (self));

	self->max = max;
	if (self->flakes->len > max)
		g_array_set_size (self->flakes, max);
}

guint
lrg_voxel_weather_fx_get_max_particles (LrgVoxelWeatherFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WEATHER_FX (self), 0);

	return self->max;
}

void
lrg_voxel_weather_fx_set_daylight (LrgVoxelWeatherFx *self,
                                   gfloat             daylight)
{
	g_return_if_fail (LRG_IS_VOXEL_WEATHER_FX (self));

	self->daylight = isfinite (daylight) ? CLAMP (daylight, 0.0f, 1.0f) : 1.0f;
}

void
lrg_voxel_weather_fx_set_fluid_fx (LrgVoxelWeatherFx *self,
                                   LrgVoxelFluidFx   *fluid_fx)
{
	g_return_if_fail (LRG_IS_VOXEL_WEATHER_FX (self));
	g_return_if_fail (fluid_fx == NULL || LRG_IS_VOXEL_FLUID_FX (fluid_fx));

	if (fluid_fx != NULL)
		g_object_ref (fluid_fx);
	g_clear_object (&self->fluid_fx);
	self->fluid_fx = fluid_fx;
}

/* ==========================================================================
 * Columns
 * ========================================================================== */

/* stops:
 * Whether voxel (x, y, z) stops rain, and where its surface is: the top
 * of a collidable visible block, or a fluid's surface (a falling column
 * lets rain through). */
static gboolean
stops (LrgVoxelWeatherFx *self,
       gint               x,
       gint               y,
       gint               z,
       gfloat            *out_surface,
       guint16           *out_fluid)
{
	LrgVoxelBlockRegistry *registry = lrg_voxel_world_get_registry (self->world);
	guint16 id = lrg_voxel_world_get_voxel (self->world, x, y, z);

	*out_fluid = LRG_VOXEL_AIR;
	if (id == LRG_VOXEL_AIR || registry == NULL)
		return FALSE;
	if (lrg_voxel_block_registry_is_fluid (registry, id))
	{
		gdouble surface = (gdouble) y + 1.0;

		if (lrg_voxel_fluid_state_get_flow (lrg_voxel_world_get_state (self->world, x, y, z)) ==
		    LRG_VOXEL_FLUID_FLOW_DOWN)
			return FALSE;
		*out_fluid = lrg_voxel_fluid_at_point (self->world, (gdouble) x + 0.5, (gdouble) y + 0.5,
		                                       (gdouble) z + 0.5, &surface);
		if (*out_fluid == LRG_VOXEL_AIR)
			*out_fluid = id;
		*out_surface = (gfloat) MIN (surface, (gdouble) y + 1.0);
		return TRUE;
	}
	if (!lrg_voxel_block_registry_is_collidable (registry, id) ||
	    lrg_voxel_block_registry_get_render_mode (registry, id) == LRG_VOXEL_RENDER_INVISIBLE)
		return FALSE;
	*out_surface = (gfloat) y + 1.0f;
	return TRUE;
}

/* place_grid:
 * Centres the column grid on the eye; a grid that moved, grew or aged
 * forgets its columns. */
static void
place_grid (LrgVoxelWeatherFx *self,
            gdouble            eye_x,
            gdouble            eye_y,
            gdouble            eye_z,
            gfloat             dt)
{
	gint n = (gint) ceil (self->range * 1.2) * 2 + 3;
	gint gx = (gint) floor (eye_x) - n / 2;
	gint gz = (gint) floor (eye_z) - n / 2;
	gint low = (gint) floor (eye_y - self->range * 1.5);
	gint high = (gint) floor (eye_y + self->range) + WINDOW_EXTRA;
	gboolean reset = FALSE;

	self->refresh -= dt;
	if (self->columns == NULL || self->grid_n != n)
	{
		g_free (self->columns);
		self->columns = g_new (Column, (gsize) n * (gsize) n);
		self->grid_n = n;
		reset = TRUE;
	}
	if (gx != self->grid_x || gz != self->grid_z || low != self->window_low || high != self->window_high ||
	    self->refresh <= 0.0f)
		reset = TRUE;
	if (reset)
	{
		gint i;

		for (i = 0; i < n * n; i++)
			self->columns[i].state = COLUMN_UNKNOWN;
		self->grid_x = gx;
		self->grid_z = gz;
		self->window_low = low;
		self->window_high = high;
		self->refresh = COLUMN_REFRESH;
	}
}

/* column:
 * The column at voxel (x, z), scanning it the first time it is asked
 * for; %NULL outside the grid. */
static const Column *
column (LrgVoxelWeatherFx *self,
        gint               x,
        gint               z)
{
	gint cx = x - self->grid_x;
	gint cz = z - self->grid_z;
	Column *c;
	gint y;

	if (self->columns == NULL || cx < 0 || cz < 0 || cx >= self->grid_n || cz >= self->grid_n)
		return NULL;
	c = &self->columns[cz * self->grid_n + cx];
	if (c->state != COLUMN_UNKNOWN)
		return c;
	c->surface = -INFINITY;
	c->fluid = LRG_VOXEL_AIR;
	c->state = 0;
	for (y = self->window_high; y >= self->window_low; y--)
	{
		gfloat surface;
		guint16 fluid;

		if (stops (self, x, y, z, &surface, &fluid))
		{
			c->surface = surface;
			c->fluid = fluid;
			break;
		}
	}
	return c;
}

/* ==========================================================================
 * Update
 * ========================================================================== */

/* spawn:
 * One new streak or flake of the current kind somewhere over the disc;
 * @anywhere starts it at any height between the column's surface and the
 * top (the air is still filling). Nothing starts over a covered column. */
static void
spawn (LrgVoxelWeatherFx *self,
       gdouble            eye_x,
       gdouble            eye_y,
       gdouble            eye_z,
       gboolean           anywhere)
{
	gfloat a = lrg_particle_rng_range (self->rng, 0.0f, (gfloat) (2.0 * G_PI));
	gfloat r = (gfloat) self->range * sqrtf (lrg_particle_rng_next_float (self->rng));
	gdouble top = eye_y + self->range * 0.75 + lrg_particle_rng_next_float (self->rng) * self->range * 0.25;
	gboolean rain = self->kind == LRG_VOXEL_PRECIPITATION_RAIN;
	const Column *c;
	Flake f;

	memset (&f, 0, sizeof (f));
	f.p[0] = eye_x + cosf (a) * r;
	f.p[2] = eye_z + sinf (a) * r;
	c = column (self, (gint) floor (f.p[0]), (gint) floor (f.p[2]));
	if (c == NULL || (gdouble) c->surface >= top)
		return;
	if (anywhere)
	{
		gdouble low = MAX ((gdouble) c->surface, eye_y - self->range);

		if (low >= top)
			return;
		f.p[1] = low + lrg_particle_rng_next_float (self->rng) * (top - low);
	}
	else
		f.p[1] = top;
	f.kind = (guint8) self->kind;
	f.v[1] = -(rain ? lrg_particle_rng_range (self->rng, RAIN_SPEED_MIN, RAIN_SPEED_MAX)
	               : lrg_particle_rng_range (self->rng, SNOW_SPEED_MIN, SNOW_SPEED_MAX));
	f.v[0] = self->wind[0] * (rain ? 1.0f : 0.8f);
	f.v[2] = self->wind[1] * (rain ? 1.0f : 0.8f);
	f.phase = lrg_particle_rng_range (self->rng, 0.0f, (gfloat) (2.0 * G_PI));
	f.size = rain ? lrg_particle_rng_range (self->rng, 0.8f, 1.2f) : lrg_particle_rng_range (self->rng, 0.6f, 1.4f);
	g_array_append_val (self->flakes, f);
}

/* measure:
 * The exposure and shelter at the eye, from the columns around it. */
static void
measure (LrgVoxelWeatherFx *self,
         gdouble            eye_x,
         gdouble            eye_y,
         gdouble            eye_z)
{
	gint ex = (gint) floor (eye_x);
	gint ez = (gint) floor (eye_z);
	guint open = 0;
	guint all = 0;
	gint dx;
	gint dz;
	const Column *c;

	for (dz = -6; dz <= 6; dz += 3)
		for (dx = -6; dx <= 6; dx += 3)
		{
			c = column (self, ex + dx, ez + dz);
			if (c == NULL)
				continue;
			all++;
			if ((gdouble) c->surface <= eye_y + 0.1)
				open++;
		}
	self->exposure = (all > 0) ? (gfloat) open / (gfloat) all : 1.0f;
	c = column (self, ex, ez);
	self->sheltered = c != NULL && (gdouble) c->surface > eye_y + 0.1;
}

void
lrg_voxel_weather_fx_update (LrgVoxelWeatherFx *self,
                             gfloat             dt,
                             gdouble            eye_x,
                             gdouble            eye_y,
                             gdouble            eye_z)
{
	gdouble reach;
	guint target;
	guint i;

	g_return_if_fail (LRG_IS_VOXEL_WEATHER_FX (self));

	if (!isfinite (dt) || dt <= 0.0f || !isfinite (eye_x) || !isfinite (eye_y) || !isfinite (eye_z) ||
	    fabs (eye_x) > COORD_LIMIT || fabs (eye_y) > COORD_LIMIT || fabs (eye_z) > COORD_LIMIT)
		return;
	dt = MIN (dt, 0.1f);
	self->time += dt;
	if (self->time > 10000.0f)
		self->time -= 10000.0f;
	place_grid (self, eye_x, eye_y, eye_z, dt);
	measure (self, eye_x, eye_y, eye_z);
	reach = self->range * 1.15;

	/* 1. everything falling moves; what lands or leaves is gone */
	for (i = 0; i < self->flakes->len; )
	{
		Flake *f = &g_array_index (self->flakes, Flake, i);
		gdouble dx;
		gdouble dz;
		const Column *c;
		gboolean gone = FALSE;

		f->p[0] += (gdouble) (f->v[0] * dt);
		f->p[1] += (gdouble) (f->v[1] * dt);
		f->p[2] += (gdouble) (f->v[2] * dt);
		if (f->kind == LRG_VOXEL_PRECIPITATION_SNOW)
		{
			f->p[0] += (gdouble) (sinf (self->time * 1.3f + f->phase) * SNOW_SWAY * dt);
			f->p[2] += (gdouble) (cosf (self->time * 1.1f + f->phase * 1.7f) * SNOW_SWAY * dt);
		}
		dx = f->p[0] - eye_x;
		dz = f->p[2] - eye_z;
		if (dx * dx + dz * dz > reach * reach || f->p[1] < eye_y - self->range * 1.5)
			gone = TRUE;
		else
		{
			c = column (self, (gint) floor (f->p[0]), (gint) floor (f->p[2]));
			if (c == NULL)
				gone = TRUE;
			else if (f->p[1] <= (gdouble) c->surface)
			{
				gone = TRUE;
				self->landings++;
				if (f->kind == LRG_VOXEL_PRECIPITATION_RAIN && c->fluid != LRG_VOXEL_AIR &&
				    self->fluid_fx != NULL && lrg_particle_rng_next_float (self->rng) < RIPPLE_CHANCE)
					lrg_voxel_fluid_fx_ripple (self->fluid_fx, f->p[0], (gdouble) c->surface, f->p[2],
					                           c->fluid, 0.3f);
			}
		}
		if (gone)
			g_array_remove_index_fast (self->flakes, i);
		else
			i++;
	}

	/* 2. new ones, at the rate that keeps the target in the air */
	target = (guint) ((gfloat) self->max * self->intensity);
	if (target == 0)
	{
		self->budget = 0.0f;
		return;
	}
	{
		gboolean rain = self->kind == LRG_VOXEL_PRECIPITATION_RAIN;
		gfloat speed = rain ? (RAIN_SPEED_MIN + RAIN_SPEED_MAX) * 0.5f : (SNOW_SPEED_MIN + SNOW_SPEED_MAX) * 0.5f;
		gfloat fall = (gfloat) self->range * 1.6f / speed;   /* seconds a fall takes, about */
		gboolean filling = self->flakes->len < target / 2;
		guint tries;

		self->budget += (gfloat) target * dt / MAX (fall, 0.05f);
		if (filling)
			self->budget = MAX (self->budget, (gfloat) (target / 2 - self->flakes->len));
		/* covered columns refuse a start: a few tries per spawn owed */
		for (tries = 0; self->budget >= 1.0f && self->flakes->len < target && tries < target * 2; tries++)
		{
			guint before = self->flakes->len;

			spawn (self, eye_x, eye_y, eye_z, filling);
			if (self->flakes->len > before || tries % 3 == 2)
				self->budget -= 1.0f;
		}
		self->budget = MIN (self->budget, (gfloat) target);
	}
}

void
lrg_voxel_weather_fx_clear (LrgVoxelWeatherFx *self)
{
	g_return_if_fail (LRG_IS_VOXEL_WEATHER_FX (self));

	g_array_set_size (self->flakes, 0);
	g_clear_pointer (&self->columns, g_free);
	self->budget = 0.0f;
	self->exposure = 1.0f;
	self->sheltered = FALSE;
}

/* ==========================================================================
 * Queries
 * ========================================================================== */

guint
lrg_voxel_weather_fx_get_particle_count (LrgVoxelWeatherFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WEATHER_FX (self), 0);

	return self->flakes->len;
}

gboolean
lrg_voxel_weather_fx_get_particle (LrgVoxelWeatherFx *self,
                                   guint              index,
                                   gdouble           *out_x,
                                   gdouble           *out_y,
                                   gdouble           *out_z)
{
	const Flake *f;

	g_return_val_if_fail (LRG_IS_VOXEL_WEATHER_FX (self), FALSE);

	if (index >= self->flakes->len)
		return FALSE;
	f = &g_array_index (self->flakes, Flake, index);
	if (out_x != NULL)
		*out_x = f->p[0];
	if (out_y != NULL)
		*out_y = f->p[1];
	if (out_z != NULL)
		*out_z = f->p[2];
	return TRUE;
}

guint64
lrg_voxel_weather_fx_get_landings (LrgVoxelWeatherFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WEATHER_FX (self), 0);

	return self->landings;
}

gfloat
lrg_voxel_weather_fx_get_exposure (LrgVoxelWeatherFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WEATHER_FX (self), 0.0f);

	return self->exposure;
}

gboolean
lrg_voxel_weather_fx_is_sheltered (LrgVoxelWeatherFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WEATHER_FX (self), FALSE);

	return self->sheltered;
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

/* make_texture:
 * A white texture of the given size whose alpha is @shape (u, v), both in
 * 0 .. 1. */
static Texture2D
make_texture (gint     w,
              gint     h,
              gfloat (*shape) (gfloat u, gfloat v))
{
	Image   img;
	guint8 *px;
	gint    x;
	gint    y;
	Texture2D tex;

	px = (guint8 *) MemAlloc ((unsigned int) (w * h * 4));
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			gfloat a = CLAMP (shape (((gfloat) x + 0.5f) / (gfloat) w, ((gfloat) y + 0.5f) / (gfloat) h),
			                  0.0f, 1.0f);
			guint8 *o = px + ((gsize) y * (gsize) w + (gsize) x) * 4;

			o[0] = 255;
			o[1] = 255;
			o[2] = 255;
			o[3] = (guint8) (a * 255.0f + 0.5f);
		}
	img.data = px;
	img.width = w;
	img.height = h;
	img.mipmaps = 1;
	img.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
	tex = LoadTextureFromImage (img);
	UnloadImage (img);
	SetTextureFilter (tex, TEXTURE_FILTER_BILINEAR);
	return tex;
}

/* streak_shape: bright at the head (v = 0), fading to the tail, soft at
 * the sides */
static gfloat
streak_shape (gfloat u,
              gfloat v)
{
	gfloat side = 1.0f - fabsf (u * 2.0f - 1.0f);

	return side * (1.0f - v);
}

/* dot_shape: a soft round flake */
static gfloat
dot_shape (gfloat u,
           gfloat v)
{
	gfloat dx = u * 2.0f - 1.0f;
	gfloat dy = v * 2.0f - 1.0f;
	gfloat d = sqrtf (dx * dx + dy * dy);

	return (d >= 1.0f) ? 0.0f : 1.0f - d * d;
}

/* shade:
 * The brightness (0.1 .. 1) of a voxel-space point: its cell's sky light
 * times daylight, or its block light, whichever is brighter. */
static gfloat
shade (LrgVoxelWeatherFx *self,
       const gdouble     *p)
{
	guint8 l = lrg_voxel_world_get_light (self->world, (gint) floor (p[0]), (gint) floor (p[1]),
	                                      (gint) floor (p[2]));
	gfloat sky = (gfloat) (l >> 4) / 15.0f * self->daylight;
	gfloat blk = (gfloat) (l & 15) / 15.0f;

	return MAX (MAX (sky, blk), 0.1f);
}

/* quad:
 * One textured quad through four render-space corners, @b bright. */
static void
quad (guint          texture,
      const gfloat   c[4][3],
      const guint8  *rgba,
      gfloat         b)
{
	static const gfloat uv[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
	guint i;

	rlCheckRenderBatchLimit (4);
	rlSetTexture (texture);
	rlBegin (RL_QUADS);
	rlColor4ub ((unsigned char) ((gfloat) rgba[0] * b), (unsigned char) ((gfloat) rgba[1] * b),
	            (unsigned char) ((gfloat) rgba[2] * b), rgba[3]);
	for (i = 0; i < 4; i++)
	{
		rlTexCoord2f (uv[i][0], uv[i][1]);
		rlVertex3f (c[i][0], c[i][1], c[i][2]);
	}
	rlEnd ();
}

void
lrg_voxel_weather_fx_draw (LrgVoxelWeatherFx *self,
                           LrgVoxelRenderer  *renderer)
{
	static const guint8 rain_rgba[4] = { 180, 200, 232, 175 };
	static const guint8 snow_rgba[4] = { 250, 250, 255, 230 };
	Matrix  mv;
	gdouble origin[3] = { 0.0, 0.0, 0.0 };
	gdouble s;
	gfloat  right[3];
	gfloat  up[3];
	guint   i;

	g_return_if_fail (LRG_IS_VOXEL_WEATHER_FX (self));
	g_return_if_fail (renderer == NULL || LRG_IS_VOXEL_RENDERER (renderer));

	if (self->flakes->len == 0 || !IsWindowReady ())
		return;
	if (!self->textures)
	{
		self->streak = make_texture (8, 32, streak_shape);
		self->dot = make_texture (16, 16, dot_shape);
		self->textures = TRUE;
	}
	if (renderer != NULL)
		lrg_voxel_renderer_get_origin (renderer, &origin[0], &origin[1], &origin[2]);
	s = (gdouble) lrg_voxel_world_get_voxel_size (self->world);
	mv = rlGetMatrixModelview ();
	right[0] = mv.m0;
	right[1] = mv.m4;
	right[2] = mv.m8;
	up[0] = mv.m1;
	up[1] = mv.m5;
	up[2] = mv.m9;

	rlDrawRenderBatchActive ();
	rlDisableDepthMask ();
	rlDisableBackfaceCulling ();
	for (i = 0; i < self->flakes->len; i++)
	{
		const Flake *f = &g_array_index (self->flakes, Flake, i);
		gfloat hx = (gfloat) (f->p[0] * s - origin[0]);
		gfloat hy = (gfloat) (f->p[1] * s - origin[1]);
		gfloat hz = (gfloat) (f->p[2] * s - origin[2]);
		gfloat c[4][3];
		gfloat b = shade (self, f->p);
		guint a;

		if (f->kind == LRG_VOXEL_PRECIPITATION_RAIN)
		{
			gfloat len = sqrtf (f->v[0] * f->v[0] + f->v[1] * f->v[1] + f->v[2] * f->v[2]);
			gfloat k = (len > 0.0f) ? RAIN_LENGTH * f->size * (gfloat) s / len : 0.0f;
			gfloat w = RAIN_WIDTH * (gfloat) s;
			gfloat tail[3];

			tail[0] = hx - f->v[0] * k;
			tail[1] = hy - f->v[1] * k;
			tail[2] = hz - f->v[2] * k;
			for (a = 0; a < 3; a++)
			{
				gfloat head = (a == 0) ? hx : (a == 1) ? hy : hz;

				c[0][a] = head - right[a] * w;
				c[1][a] = tail[a] - right[a] * w;
				c[2][a] = tail[a] + right[a] * w;
				c[3][a] = head + right[a] * w;
			}
			quad (self->streak.id, c, rain_rgba, b);
		}
		else
		{
			gfloat h = SNOW_SIZE * f->size * (gfloat) s;

			for (a = 0; a < 3; a++)
			{
				gfloat m = (a == 0) ? hx : (a == 1) ? hy : hz;

				c[0][a] = m - right[a] * h + up[a] * h;
				c[1][a] = m - right[a] * h - up[a] * h;
				c[2][a] = m + right[a] * h - up[a] * h;
				c[3][a] = m + right[a] * h + up[a] * h;
			}
			quad (self->dot.id, c, snow_rgba, b);
		}
	}
	rlDrawRenderBatchActive ();
	rlSetTexture (0);
	rlEnableBackfaceCulling ();
	rlEnableDepthMask ();
}
