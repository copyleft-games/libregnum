/* lrg-ground-core-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What ground is made of, for lrg-ground.c, lrg-ground-shape.c and lrg-ground-weather.c only.
 */

#pragma once

#include "lrg-ground.h"
#include "lrg-ground-private.h"
#include "lrg-ground-shape.h"
#include "lrg-ground-weather.h"

#include "../replay/lrg-state-buffer.h"

G_BEGIN_DECLS

#define TILE          LRG_GROUND_TILE
#define LAYERS        LRG_GROUND_LAYERS
#define SOILS         LRG_GROUND_SOILS
#define MG            (1e6)             /* milligrams in a kilogram */

typedef struct
{
	gint64 mass;                    /* mg */
	gfloat thickness;               /* m */
	gfloat borne;                   /* Pa; under weather that which presses as deep when the
	                                 * soil is as it is by nature */
} Layer;

/* Has no gaps: weather compares columns byte by byte. */
typedef struct
{
	Layer  layers[LAYERS];
	gfloat floor;
	gfloat natural;                 /* m, its height before anything touched it */
	guint8 soils[LAYERS];
	guint8 n;
	/* What weather has made of it; all 0 without weather. */
	gint8  soft;                    /* 127: full of water, 0: as by nature, -127: dry */
	guint8 crust;                   /* 5 mm of frozen ground, as if it were ice */
	guint8 skin;                    /* cm of thawed ground above that; 128: ice lies on top */
} Column;

G_STATIC_ASSERT (sizeof (Column) == 80);

typedef struct _Sky Sky;                /* what weather keeps of a tile */

typedef struct
{
	gint    x;                      /* in tiles */
	gint    z;
	guint   revision;
	guint32 touched[TILE];          /* a bit for each column that may not be natural */
	guint32 awake[TILE];            /* may slide */
	guint32 moving[TILE];           /* is sliding */
	guint32 *shown;                 /* TILE, or NULL: is drawn though nothing was done to it; not saved */
	Column  columns[TILE * TILE];
	Sky    *sky;                    /* NULL without weather */
} Tile;

typedef struct
{
	gint64 natural;
	gint64 added;
	gint64 taken;
	gint64 present;
} Books;

#define KNOWN         (256u)            /* powers that are remembered, a power of two */

/* Powers are slow, and columns that a wheel stands on ask for the same again and again */
typedef struct
{
	gdouble base;                   /* 0: nothing is known */
	gdouble exponent;
	gdouble power;
} Known;

typedef struct _Weather Weather;        /* what weather keeps of the ground */
typedef struct _Wettings Wettings;      /* what water does to each soil */

struct _LrgGround
{
	GObject             parent_instance;

	gdouble             cell;
	gdouble             area;
	gdouble             gravity;
	LrgGroundSoil       soils[SOILS];
	guint               n_soils;
	Books               books[SOILS];
	LrgGroundCoverFunc  func;
	gpointer            func_data;
	GDestroyNotify      func_destroy;
	LrgGroundShape     *shape;      /* what was shaped by hand; NULL: nothing */
	GPtrArray          *tiles;      /* in order of z, x */
	Tile               *last;       /* the one that was asked for last */
	GArray             *leaves;     /* of Flow, while it slides */
	GArray             *comes;
	guint               revision;
	guint64             work;
	Wettings           *wettings;   /* NULL: none were said */
	Weather            *weather;    /* NULL: there is none */
	guint               weather_budget;     /* columns in a call, 0: whole tiles; not saved */
	gdouble             rubs[SOILS];        /* the tangent of each soil's friction */
	gdouble             stands[SOILS];      /* and of what a cut of it stands by */
	Known               known[KNOWN];
};

/* Water at a place, in micrograms so that the books are right to the last one. */
typedef struct
{
	gint64 water;                   /* in the ground, frozen or not */
	gint64 melt;                    /* liquid, held in the snow */
	gint64 stands;                  /* liquid, on top */
	gint64 ice;                     /* on top */
	gfloat frost;                   /* m that frost has gone down */
	gfloat thaw;                    /* m of that which have thawed again, from above */
} Damp;

G_STATIC_ASSERT (sizeof (Damp) == 40);

/* ---- lrg-ground.c, for weather ---- */

G_GNUC_INTERNAL Column * _lrg_ground_core_find_column (LrgGround *self, gint x, gint z, Tile **out_tile);
G_GNUC_INTERNAL const Column * _lrg_ground_core_see_column (LrgGround *self, gint x, gint z, Column *spare);
G_GNUC_INTERNAL void _lrg_ground_core_make_column (LrgGround *self, gint x, gint z, Column *c, Damp *damp);
G_GNUC_INTERNAL gdouble _lrg_ground_core_get_top (const Column *c);
G_GNUC_INTERNAL void _lrg_ground_core_put (LrgGround *self, Column *c, guint soil, gint64 mass);
G_GNUC_INTERNAL void _lrg_ground_core_take (Column *c, guint which, gint64 mass);
G_GNUC_INTERNAL void _lrg_ground_core_thicken (Layer *layer, gint64 mass, gdouble thickness, gdouble borne);
G_GNUC_INTERNAL void _lrg_ground_core_touch (LrgGround *self, gint x, gint z);

/* ---- lrg-ground.c, for LrgGroundNet ---- */

/* Gives a column the layers of @now, or makes it as it is by nature when that is NULL.  The books
 * stay right, and nothing begins to slide by it. */
G_GNUC_INTERNAL void _lrg_ground_core_replace (LrgGround *self, gint x, gint z, const Column *now);

/* ---- lrg-ground.c, for shapes ---- */

G_GNUC_INTERNAL void _lrg_ground_core_forget (LrgGround *self);
/* What the cover says, whatever was shaped; @deep: m from its surface to the firm floor */
G_GNUC_INTERNAL void _lrg_ground_core_make_bare (LrgGround *self, gint x, gint z, Column *c, gdouble *deep);
G_GNUC_INTERNAL Column * _lrg_ground_core_need_column (LrgGround *self, gint x, gint z);
G_GNUC_INTERNAL gint _lrg_ground_core_get_nearest (LrgGround *self, gdouble where);
G_GNUC_INTERNAL gboolean _lrg_ground_core_make_room (LrgGround *self, Column *c);
/* Reads the layers of a column.  Returns what is wrong with them, or NULL. */
G_GNUC_INTERNAL const gchar * _lrg_ground_core_load_column (LrgStateBuffer *buffer, guint n_soils, Column *c);

/* ---- lrg-ground-shape.c, for ground ---- */

/* When the column was shaped, puts its layers in the place of those of the cover, and how
 * deep they go into @deep */
G_GNUC_INTERNAL void _lrg_ground_shape_cover (LrgGroundShape *self, gint x, gint z, Column *c, gdouble *deep);

/* ---- lrg-ground-weather.c, for ground; none of it is called without weather, but for the
 *      two that free ---- */

/* Whether weather made a column another than it is by nature */
#define IS_WEATHERED(c) (((c)->soft | (c)->crust | (c)->skin) != 0)

G_GNUC_INTERNAL void _lrg_ground_weather_free (LrgGround *self);
G_GNUC_INTERNAL void _lrg_ground_weather_free_tile (gpointer tile);
/* Gives a column from the cover what the weather has done to untouched ground.  @damp: may be NULL */
G_GNUC_INTERNAL void _lrg_ground_weather_cover (LrgGround *self, Column *c, Damp *damp);
/* A tile was made; @damps is what its columns got */
G_GNUC_INTERNAL Damp * _lrg_ground_weather_add_tile (LrgGround *self, Tile *tile);
G_GNUC_INTERNAL void _lrg_ground_weather_count_tile (LrgGround *self, Tile *tile);
/* A tile goes, or all of them */
G_GNUC_INTERNAL void _lrg_ground_weather_drop_tile (LrgGround *self, Tile *tile);
G_GNUC_INTERNAL void _lrg_ground_weather_forget (LrgGround *self);
/* A column is made as it was by nature: @fresh takes the place of its water */
G_GNUC_INTERNAL void _lrg_ground_weather_reset_column (LrgGround *self, Tile *tile, guint index, const Damp *fresh);
G_GNUC_INTERNAL void _lrg_ground_weather_wake (Tile *tile, guint row, guint32 bit);
/* A blast took @gone m off the top of a column that was touched, or @shattered what is frozen there */
G_GNUC_INTERNAL void _lrg_ground_weather_break (LrgGround *self, gint x, gint z, gdouble gone, gboolean shattered);
/* m that deep soil gives at a layer of a weathered column.  @under: m of ground above the
 * layer; @area: m2 that the load has spread to */
G_GNUC_INTERNAL gdouble _lrg_ground_weather_get_sinkage (LrgGround *self, const Column *c, guint which, gdouble under,
                                                         gdouble width, gdouble area, gdouble pressure);
G_GNUC_INTERNAL gboolean _lrg_ground_weather_is_snow (LrgGround *self, guint soil);
/* What a layer of a weathered column is like now */
G_GNUC_INTERNAL void _lrg_ground_weather_get_strength (LrgGround *self, const Column *c, guint which, LrgGroundSoil *out);

G_GNUC_INTERNAL void _lrg_ground_weather_save (LrgGround *self, LrgStateBuffer *buffer);
G_GNUC_INTERNAL void _lrg_ground_weather_save_tile (LrgGround *self, const Tile *tile, LrgStateBuffer *buffer);
/* These return what is wrong, or NULL; a buffer that ended is the caller's to find. */
G_GNUC_INTERNAL const gchar * _lrg_ground_weather_load (LrgGround *self, LrgStateBuffer *buffer);
G_GNUC_INTERNAL const gchar * _lrg_ground_weather_load_tile (LrgGround *self, Tile *tile, LrgStateBuffer *buffer);
G_GNUC_INTERNAL const gchar * _lrg_ground_weather_check_books (LrgGround *self);
G_GNUC_INTERNAL void _lrg_ground_weather_share_wettings (LrgGround *to, LrgGround *from);

G_END_DECLS
