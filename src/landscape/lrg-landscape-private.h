/* lrg-landscape-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the files of the landscape module share.  Not installed.
 */

#pragma once

#include "../groom/lrg-groom-private.h"
#include "../graphics/lrg-ray-scene-private.h"
#include "../core/lrg-asset-cache.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-landscape.h"
#include "lrg-landscape-component.h"
#include "lrg-tree.h"

G_BEGIN_DECLS

/* The finished tree: every variant in every detail, and the pictures. */
typedef struct
{
	gint         ref_count;      /* atomic */
	guint        n_variants;
	LrgMeshData *mesh[4][LRG_TREE_N_DETAILS];
	guint        size;           /* of the pictures */
	guint8      *color;          /* RGBA */
	guint8      *normal;
	gchar       *name;           /* nothing that looks different has it */
	gfloat       keep[LRG_TREE_N_DETAILS];     /* the share of twigs in each detail */
	gfloat       larger[LRG_TREE_N_DETAILS];   /* and their size */
	gfloat       translucency;
	gfloat       glow[3];        /* tint of the light through a leaf */
} TreeModel;

#define TREE_MAX_VARIANTS (4)

TreeModel * _lrg_tree_model_ref   (TreeModel *model);
void        _lrg_tree_model_unref (TreeModel *model);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (TreeModel, _lrg_tree_model_unref)

/* From the asset cache, or grown and kept there.  Any thread may ask. */
TreeModel * _lrg_tree_load_model (const gchar  *path,
                                  GError      **error);

/* As the asset cache keeps them.  Reading needs a model with its number of
 * variants and the size of its pictures. */
GBytes * _lrg_tree_model_to_bytes   (const TreeModel *model);
gboolean _lrg_tree_model_from_bytes (TreeModel       *model,
                                     GBytes          *bytes);

/* A mesh with a material (nullable) as such a tree: its details are simplified
 * from it, and a mesh without texture coordinates gets those of the box around
 * it, @size units to a picture. */
TreeModel * _lrg_tree_model_from_mesh (const gchar  *mesh,
                                       const gchar  *material,
                                       gfloat        size,
                                       GError      **error);

/* ==========================================================================
 * The document
 * ========================================================================== */

struct _LrgLandscapeGround
{
	GObject parent_instance;

	gint    kind;
	gchar  *texture;
	gfloat  size;
};

struct _LrgLandscapeLine
{
	GObject parent_instance;

	gint    kind;
	gchar  *points;        /* "x z, x z" */
	gchar  *plant;
	gfloat  width;
	gfloat  shoulder;
	gfloat  ditch;
	gfloat  blend;
	gfloat  max_slope;
	gfloat  depth;
	gfloat  spacing;
};

struct _LrgLandscapePlant
{
	GObject parent_instance;

	gchar  *name;
	gchar  *tree;
	gchar  *mesh;
	gchar  *material;
	gfloat  material_size;
	gint    place;
	gfloat  share;
	gfloat  spacing;
	gfloat  scale_min;
	gfloat  scale_max;
	gchar  *points;
	gboolean follow_slope;
	gboolean cast_shadows;
};

struct _LrgLandscape
{
	GObject     parent_instance;

	gchar      *name;
	guint       seed;
	guint       cells;
	gfloat      cell_size;
	gfloat      hills;
	gfloat      hill_size;
	gfloat      rim;
	gfloat      calm;
	gfloat      calm_border;
	gfloat      clearing;
	gfloat      field_size;
	gfloat      woods;
	gfloat      wood_size;
	gfloat      grass;
	gfloat      wetness;
	GListStore *grounds;
	GListStore *lines;
	GListStore *plants;

	gchar      *directory;  /* of the file, nullable */
};

#define LAND_N_GROUNDS (6)

/* ==========================================================================
 * The finished land
 * ========================================================================== */

/* As the graphics card reads it. */
typedef struct
{
	gfloat x, y, z, scale;
	gfloat turn[2];        /* cosine and sine */
	gfloat fade;           /* 1 all, 0 .. 1 a share, below 0 the others */
	gfloat code;           /* variant + a random number 0 .. 0.99 */
} LandInstance;

/* Instances are sorted into squares of this many units. */
#define LAND_SQUARE (128.0f)

typedef struct
{
	guint         n;
	LandInstance *instances;
	guint32      *first;       /* per square, and one more */
	gfloat        low, high;   /* of their feet */
} LandPlant;

/* the finer piece in the middle: samples along a side, and units between two */
#define LAND_NEAR_N    (1024)
#define LAND_NEAR_CELL (0.25f)

/* distances from the middle of a stream or a path that fit in a byte */
#define LAND_LINE_REACH (16.0f)

typedef struct
{
	gint       ref_count;
	guint      serial;         /* what is made from it is known by that */
	guint      n;              /* samples along a side */
	gfloat     cell;
	gfloat     half;           /* the first sample is at -half */
	gfloat    *heights;
	gfloat    *fine;           /* the same for the middle, LAND_NEAR_N squared */
	guint8    *map;            /* RGBA: normal x and z, distance from a stream, height of the grass */
	guint8    *splat;          /* RGBA: hay, earth, gravel, rock; the rest is grass */
	guint8    *tint;           /* RGBA: colour / 2, distance from a path */
	gfloat    *road;           /* 2 each: distance from the middle, negative on one side, and way along */
	gfloat     low, high;
	gfloat     road_width, shoulder, stream_width, path_width;
	guint      squares;        /* along a side */
	guint      n_plants;
	LandPlant *plants;
} LandData;

LandData * _lrg_land_data_ref   (LandData *land);
void       _lrg_land_data_unref (LandData *land);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (LandData, _lrg_land_data_unref)

/* The land of a document. */
LandData * _lrg_landscape_make (LrgLandscape *self);

/* The document at @path and its land, from the asset cache or made and kept
 * there. */
LandData * _lrg_landscape_load (const gchar   *path,
                                LrgLandscape **out_document,
                                GError       **error);

/* The height of the ground, FALSE outside. */
gboolean _lrg_land_height (const LandData *land,
                           gfloat          x,
                           gfloat          z,
                           gfloat         *out_height);

/* The pictures of the grounds for a texture array, one after the other:
 * colour and height, then normal x and y, roughness, occlusion. */
typedef struct
{
	guint   size;
	guint8 *color;     /* LAND_N_GROUNDS of them */
	guint8 *detail;
	gfloat  scale[LAND_N_GROUNDS];
} LandGrounds;

LandGrounds * _lrg_landscape_load_grounds (LrgLandscape *self);
void          _lrg_land_grounds_free      (LandGrounds  *grounds);

/* The model of plant @index of the document. */
TreeModel * _lrg_landscape_load_plant (LrgLandscape  *self,
                                       guint          index,
                                       GError       **error);

/* Makes one part of it ahead, for a level that is loaded: the land, a ground
 * or a plant. */
guint _lrg_landscape_get_n_parts (LrgLandscape *self);
void  _lrg_landscape_prepare     (const gchar  *path,
                                  guint         part);

/* Compiles the programs of kind @step, so that the driver knows them when a
 * component asks for them; for a main thread that waits for the parts.
 * Returns: whether there was one */
gboolean _lrg_landscape_warm_programs (guint step);

/* ==========================================================================
 * For the path tracer (lrg-landscape-trace.c)
 * ========================================================================== */

/* the ground is this many squares, the finest first */
#define LAND_TRACE_PARTS (3)

/* One of them around @middle (x, z), without a window.  @out_images gets its
 * colours, relief and surface (occlusion, roughness, metal). */
LrgMeshData * _lrg_landscape_trace_ground (const LandData    *land,
                                           const LandGrounds *grounds,
                                           gfloat             wetness,
                                           const gfloat      *middle,
                                           guint              part,
                                           GrlImage         **out_images);

/* The blades around @middle, in their colours. */
LrgMeshData * _lrg_landscape_trace_grass (const LandData    *land,
                                          const LandGrounds *grounds,
                                          gfloat             height,
                                          const gfloat      *middle);

/* ==========================================================================
 * For ray traced reflections (lrg-landscape-rays.c)
 * ========================================================================== */

typedef struct _LandRays LandRays;

LandRays * _lrg_land_rays_new  (LandData          *land,
                                const LandGrounds *grounds);
void       _lrg_land_rays_free (LandRays *self);

/* The ground within @distance of @eye; the land stands at @origin. */
void _lrg_land_rays_add_ground (LandRays     *self,
                                LrgRayScene  *rays,
                                const gfloat *origin,
                                const gfloat *eye,
                                gfloat        distance);

/* One plant with the shape @mesh and the GL texture of its colours. */
void _lrg_land_rays_add_plant (LandRays           *self,
                               LrgRayScene        *rays,
                               LrgMeshData        *mesh,
                               guint               texture,
                               const LandInstance *one,
                               const gfloat       *origin);

/* All that rays may meet of what @self draws. */
void _lrg_landscape_component_add_to_rays (LrgLandscapeComponent *self,
                                           LrgRayScene           *rays,
                                           const gfloat          *eye,
                                           gfloat                 distance);

/* Whether @item is the one that draws the ground of a component: the one that
 * the rays' surface pass draws, too. */
gboolean _lrg_landscape_component_is_ground (const LrgRenderItem *item);

/* What a component draws; NULL without one.  Both belong to it. */
LandData * _lrg_landscape_component_get_land (LrgLandscapeComponent  *self,
                                              LrgLandscape          **out_document);

/* The wind of this moment in units a second, x, y and z as in the property, for
 * one that changes all the time.  Leaves tremble @shake times as much as
 * LrgLandscapeComponent:flutter says; setting that property leaves it alone. */
void _lrg_landscape_component_blow (LrgLandscapeComponent *self,
                                    const gfloat          *wind,
                                    gfloat                 shake);

G_END_DECLS
