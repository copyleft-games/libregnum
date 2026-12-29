/* lrg-groom-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the groom module shares between its files: vectors, hashed random
 * numbers, a point grid, the property tables of its documents, blue noise
 * placement and the insides of a grown coat.  Not installed.
 */

#pragma once

#include <glib-object.h>
#include <math.h>
#include <string.h>
#include "../scene/lrg-mesh-data.h"
#include "../scene/lrg-mesh-surface.h"
#include "../core/lrg-asset-cache.h"
#include "../shading/lrg-procedural-texture.h"
#include "../graphics/lrg-hash-noise-private.h"
#include "lrg-groom-shape.h"
#include "lrg-feather.h"
#include "lrg-instance-set.h"
#include "lrg-groom-layer.h"
#include "lrg-groom.h"
#include "lrg-groom-coat.h"

G_BEGIN_DECLS

/* ==========================================================================
 * Vectors
 * ========================================================================== */

typedef struct
{
	gfloat x;
	gfloat y;
	gfloat z;
} GroomV3;

static inline GroomV3
gv (gfloat x,
    gfloat y,
    gfloat z)
{
	GroomV3 r;

	r.x = x;
	r.y = y;
	r.z = z;
	return r;
}

static inline GroomV3
gv_load (const gfloat *p)
{
	return gv (p[0], p[1], p[2]);
}

static inline void
gv_store (gfloat  *out,
          GroomV3  v)
{
	out[0] = v.x;
	out[1] = v.y;
	out[2] = v.z;
}

static inline GroomV3
gv_add (GroomV3 a,
        GroomV3 b)
{
	return gv (a.x + b.x, a.y + b.y, a.z + b.z);
}

static inline GroomV3
gv_sub (GroomV3 a,
        GroomV3 b)
{
	return gv (a.x - b.x, a.y - b.y, a.z - b.z);
}

static inline GroomV3
gv_scale (GroomV3 a,
          gfloat  s)
{
	return gv (a.x * s, a.y * s, a.z * s);
}

/* a + b * s */
static inline GroomV3
gv_mad (GroomV3 a,
        GroomV3 b,
        gfloat  s)
{
	return gv (a.x + b.x * s, a.y + b.y * s, a.z + b.z * s);
}

static inline GroomV3
gv_mix (GroomV3 a,
        GroomV3 b,
        gfloat  t)
{
	return gv_mad (a, gv_sub (b, a), t);
}

static inline gfloat
gv_dot (GroomV3 a,
        GroomV3 b)
{
	return a.x * b.x + a.y * b.y + a.z * b.z;
}

static inline GroomV3
gv_cross (GroomV3 a,
          GroomV3 b)
{
	return gv (a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

static inline gfloat
gv_len (GroomV3 a)
{
	return sqrtf (gv_dot (a, a));
}

/* unit length, or @fallback for a vector too short to have a direction */
static inline GroomV3
gv_unit_or (GroomV3 a,
            GroomV3 fallback)
{
	gfloat l = gv_len (a);

	return l > 1e-12f ? gv_scale (a, 1.0f / l) : fallback;
}

/* any unit vector perpendicular to the unit vector @n */
static inline GroomV3
gv_perp (GroomV3 n)
{
	GroomV3 a = fabsf (n.y) < 0.9f ? gv (0.0f, 1.0f, 0.0f) : gv (1.0f, 0.0f, 0.0f);

	return gv_unit_or (gv_cross (a, n), gv (1.0f, 0.0f, 0.0f));
}

/* @v without its part along the unit vector @n */
static inline GroomV3
gv_reject (GroomV3 v,
           GroomV3 n)
{
	return gv_mad (v, n, -gv_dot (v, n));
}

/* @v turned @angle radians around the unit vector @k */
static inline GroomV3
gv_rotate (GroomV3 v,
           GroomV3 k,
           gfloat  angle)
{
	gfloat c = cosf (angle);
	gfloat s = sinf (angle);

	return gv_add (gv_add (gv_scale (v, c), gv_scale (gv_cross (k, v), s)),
	               gv_scale (k, gv_dot (k, v) * (1.0f - c)));
}

/* @v turned by the smallest rotation that takes unit @a to unit @b */
static inline GroomV3
gv_carry (GroomV3 v,
          GroomV3 a,
          GroomV3 b)
{
	GroomV3 w = gv_cross (a, b);
	gfloat  c = gv_dot (a, b);

	if (c < -0.9999f)
		return gv_sub (gv_scale (gv_perp (a), 2.0f * gv_dot (gv_perp (a), v)), v);
	return gv_add (gv_add (gv_scale (v, c), gv_cross (w, v)), gv_scale (w, gv_dot (w, v) / (1.0f + c)));
}

static inline gfloat
groom_smooth (gfloat a,
              gfloat b,
              gfloat x)
{
	gfloat t = CLAMP ((x - a) / (b - a), 0.0f, 1.0f);

	return t * t * (3.0f - 2.0f * t);
}

/* ==========================================================================
 * Random numbers: every value is a hash of a key and a purpose, so what one
 * strand gets never depends on the others or on the thread it grew on.
 * ========================================================================== */

/* the @what-th number of @key, 0 .. 1 */
static inline gfloat
groom_rnd (guint32 key,
           guint32 what)
{
	return lrg_hash_unit (lrg_hash_mix (key ^ lrg_hash_mix (what * 0x9e3779b9U + 0x7f4a7c15U)));
}

/* -1 .. 1 */
static inline gfloat
groom_rnd2 (guint32 key,
            guint32 what)
{
	return groom_rnd (key, what) * 2.0f - 1.0f;
}

/* a bell-shaped number, standard deviation 1, never beyond 3 */
static inline gfloat
groom_rndn (guint32 key,
            guint32 what)
{
	gfloat u = 1.0f - groom_rnd (key, what);
	gfloat v = groom_rnd (key, what + 0x5bd1U);

	return CLAMP (sqrtf (-2.0f * logf (u)) * cosf (6.2831853f * v), -3.0f, 3.0f);
}

guint32 _lrg_groom_hash_string (const gchar *text);

/* Runs @func (first, end, data) over 0 .. n in slices, on several threads. */
typedef void (*GroomRangeFunc) (guint    first,
                                guint    end,
                                gpointer data);

void _lrg_groom_parallel (guint          n,
                          guint          grain,
                          GroomRangeFunc func,
                          gpointer       data);

/* The items of a list as an array.  A GListStore caches its last place and
 * must not be read from several threads, so growing works on this. */
GPtrArray * _lrg_groom_snapshot (GListStore *list);

/* ==========================================================================
 * Point grid: a spatial hash over points that carry a normal, so the two
 * sides of a thin part (an ear, a wing) do not see each other.
 * ========================================================================== */

typedef struct _GroomGrid GroomGrid;

GroomGrid * _lrg_groom_grid_new     (gfloat         cell,
                                     guint          expected);
void        _lrg_groom_grid_free    (GroomGrid     *grid);
void        _lrg_groom_grid_add     (GroomGrid     *grid,
                                     GroomV3        point,
                                     GroomV3        normal);
gboolean    _lrg_groom_grid_near    (GroomGrid     *grid,
                                     GroomV3        point,
                                     GroomV3        normal,
                                     gfloat         radius);
guint       _lrg_groom_grid_nearest (GroomGrid     *grid,
                                     GroomV3        point,
                                     GroomV3        normal,
                                     guint          k,
                                     guint         *out_index,
                                     gfloat        *out_distance);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (GroomGrid, _lrg_groom_grid_free)

/* ==========================================================================
 * Property tables: the documents of a groom are plain settings, described
 * once in a table that gives their properties, defaults, ranges and copies.
 * ========================================================================== */

typedef enum
{
	GROOM_FIELD_FLOAT,    /* gfloat */
	GROOM_FIELD_UINT,     /* guint */
	GROOM_FIELD_BOOLEAN,  /* gboolean */
	GROOM_FIELD_STRING,   /* gchar *, NULL for "" */
	GROOM_FIELD_VEC3,     /* gfloat[3], a string property "x y z" */
	GROOM_FIELD_ENUM      /* gint; @type gives the GType */
} GroomFieldKind;

typedef struct
{
	const gchar    *name;
	GroomFieldKind  kind;
	gsize           offset;
	gdouble         min;
	gdouble         max;
	gdouble         def;      /* VEC3: x */
	gdouble         def_y;
	gdouble         def_z;
	GType         (*type) (void);
	const gchar    *blurb;
} GroomField;

void     _lrg_groom_fields_install (GObjectClass     *klass,
                                    const GroomField *fields,
                                    guint             n_fields,
                                    guint             first_id);
void     _lrg_groom_fields_init    (gpointer          object,
                                    const GroomField *fields,
                                    guint             n_fields);
void     _lrg_groom_fields_clear   (gpointer          object,
                                    const GroomField *fields,
                                    guint             n_fields);
void     _lrg_groom_fields_copy    (gpointer          to,
                                    gpointer          from,
                                    const GroomField *fields,
                                    guint             n_fields);
void     _lrg_groom_field_get      (gpointer          object,
                                    const GroomField *field,
                                    GValue           *value);
void     _lrg_groom_field_set      (gpointer          object,
                                    const GroomField *field,
                                    const GValue     *value,
                                    GParamSpec       *pspec);
gboolean _lrg_groom_field_set_vec3 (gpointer          object,
                                    const GroomField *fields,
                                    guint             n_fields,
                                    const gchar      *name,
                                    gfloat            x,
                                    gfloat            y,
                                    gfloat            z);
gboolean _lrg_groom_field_get_vec3 (gpointer          object,
                                    const GroomField *fields,
                                    guint             n_fields,
                                    const gchar      *name,
                                    gfloat           *out);

/* "x y z, x y z": the numbers of a point list, and back */
gchar *  _lrg_groom_numbers_to_text   (const gfloat     *values,
                                       guint             n);
gboolean _lrg_groom_numbers_from_text (const gchar      *text,
                                       GArray           *out);

/* the message of a value a setter could not take ("up: expected ..."), kept
 * on the object until the document is checked; NULL when all is well */
const gchar * _lrg_groom_fields_problem (gpointer object);

/* ==========================================================================
 * Settings (read by the growing code straight from the objects)
 * ========================================================================== */

struct _LrgGroomShape
{
	GObject parent_instance;

	gint    kind;
	gfloat  start[3];
	gfloat  end[3];
	gfloat  size[3];
	gfloat  radius;
	gfloat  falloff;
	gfloat  strength;
};

struct _LrgGroomTie
{
	GObject parent_instance;
	gint    kind;        /* LrgGroomTied */
	gfloat  at[3];
};

/* the same in a coat */
typedef struct
{
	gint    kind;
	gfloat  at[3];
} GroomTie;

/* the ties of @layer as a new array of GroomTie, NULL for none */
GArray * _lrg_groom_layer_copy_ties (LrgGroomLayer *layer);

struct _LrgGroomGuide
{
	GObject  parent_instance;
	GArray  *points;   /* gfloat, 3 per point */
	guint    group;
	guint    tie;
};

struct _LrgFeatherRow
{
	GObject parent_instance;
	guint    count;
	gfloat   start[3];
	gfloat   middle[3];
	gfloat   end[3];
	gboolean curved;
	gfloat   direction_start[3];
	gfloat   direction_end[3];
	gfloat   facing_start[3];
	gfloat   facing_end[3];
	gfloat   length_start;
	gfloat   length_middle;
	gfloat   length_end;
	gfloat   bend;
	gfloat   roll;
	gfloat   stack;
	gfloat   jitter;
	gfloat   width;
	gboolean snap;
	gboolean conform;
	gboolean reverse;
};

struct _LrgFeather
{
	GObject parent_instance;
	guint   barbs;
	guint   barb_segments;
	guint   card_rows;
	guint   card_columns;
	gfloat  width;
	gfloat  asymmetry;
	gfloat  base_taper;
	gfloat  tip_taper;
	gfloat  fullness;
	gfloat  barb_angle;
	gfloat  barb_curve;
	gfloat  barb_width;
	gfloat  downy;
	gfloat  looseness;
	gfloat  splits;
	gfloat  curve;
	gfloat  camber;
	gfloat  shaft_width;
	gfloat  quill;
	gfloat  base_color[3];
	gfloat  middle_color[3];
	gfloat  tip_color[3];
	gfloat  shaft_color[3];
	guint   bars;
	gfloat  bar_width;
	gfloat  bar_strength;
	gfloat  bar_color[3];
};

struct _LrgGroomLayer
{
	GObject parent_instance;

	/* where */
	gchar   *name;
	gint     kind;
	gboolean enabled;
	guint    seed;
	gfloat   density;
	guint    count;
	guint    max_count;
	gchar   *density_layer;
	gchar   *mask_layer;
	gchar   *submesh;

	/* shape of a strand */
	gfloat   length;
	gfloat   length_random;
	gchar   *length_layer;
	guint    segments;
	gfloat   width;
	gfloat   tip_width;
	gfloat   root_spread;
	gfloat   taper;
	guint    sides;
	gfloat   root_depth;

	/* styling */
	gfloat   comb_direction[3];
	gchar   *comb_layer;
	gfloat   comb;
	gfloat   comb_random;
	gfloat   lift;
	gfloat   lift_random;
	guint    children;
	gfloat   clump;
	gfloat   clump_size;
	gfloat   clump_shape;
	gfloat   curl_radius;
	gfloat   curl_turns;
	gfloat   curl_random;
	gfloat   frizz;
	gfloat   frizz_frequency;
	gfloat   gravity;
	gfloat   gravity_direction[3];
	gboolean collide;
	gfloat   skin_offset;

	gboolean guide_lengths;
	gfloat   keep_parting;
	gfloat   guide_places;

	/* large locks, of which those of clump-size are parts */
	gfloat   lock_size;
	gfloat   lock_pull;
	gfloat   lock_stray;
	gfloat   tip_random;
	gfloat   stray;
	gfloat   stray_share;

	/* when it swings */
	gfloat   hold;
	gint     tied;
	gfloat   tie_at[3];
	GListStore *ties;      /* LrgGroomTie */

	/* feathers */
	gfloat   overlap;
	gfloat   loft;
	gfloat   conform;
	gfloat   roll_random;
	guint    variants;

	/* look */
	gfloat   root_color[3];
	gfloat   tip_color[3];
	gfloat   color_random;
	gfloat   streaks;
	gfloat   streak_color[3];
	gfloat   skin_color;
	gchar   *color_layer;
	gfloat   soften;
	gfloat   body;
	gfloat   body_depth;
	gfloat   roughness;
	gfloat   flex;

	LrgFeather *feather;
	GListStore *rows;      /* LrgFeatherRow */
	GListStore *guides;    /* LrgGroomGuide */
	GListStore *exclude;   /* LrgGroomShape */
	GListStore *within;    /* LrgGroomShape */
	GListStore *trims;     /* LrgGroomShape */
	GListStore *attract;   /* LrgGroomShape */

	LrgGroomFieldFunc field_func;
	gpointer          field_data;
	GDestroyNotify    field_destroy;
};

/* ==========================================================================
 * Shapes
 * ========================================================================== */

/* How deep a point is inside a shape: 1 inside, 0 outside, between in the
 * falloff around it. */
gfloat  _lrg_groom_shape_amount  (LrgGroomShape *self,
                                  GroomV3        point);

/* Signed distance (negative inside). */
gfloat  _lrg_groom_shape_distance (LrgGroomShape *self,
                                   GroomV3        point);

/* The point of the shape's core nearest @point. */
GroomV3 _lrg_groom_shape_nearest (LrgGroomShape *self,
                                  GroomV3        point);

/* ==========================================================================
 * Placement
 * ========================================================================== */

typedef struct
{
	LrgMeshPoint point;
	gfloat       weight;   /* of the density, 1 for the full one */
	guint32      key;      /* random key of what stands here */
} GroomSite;

/* extra weight of a place (>= 0), from the layers interpolated there */
typedef gfloat (*GroomWeightFunc) (LrgMeshSurface *surface,
                                   guint           triangle,
                                   gfloat          u,
                                   gfloat          v,
                                   gpointer        data);

typedef struct
{
	gdouble          density;     /* sites per unit of area at weight 1 */
	guint            count;       /* exact number instead, 0 for by density */
	guint            max_count;
	guint            limit;       /* more than this is an error, 0 for no limit */
	guint32          seed;
	const gchar     *layers[2];   /* 1-component weights, NULL for none */
	const gchar     *submesh;
	GPtrArray       *exclude;     /* LrgGroomShape, from _lrg_groom_snapshot() */
	GPtrArray       *within;      /* the same: only there, when not empty; nullable */
	GroomWeightFunc  weight;
	gpointer         weight_data;
} GroomPlacement;

/* lrg_groom_coat_tint_skin() that begins where the coat covers @from of the
 * skin, 0 .. 1: colours at the vertices of a coarse mesh spread wide. */
gboolean _lrg_groom_coat_tint_skin_from (LrgGroomCoat *self,
                                         LrgMeshData  *skin,
                                         gfloat        from);

/* The triangles of one card of a layer, 0 for feathers. */
guint _lrg_groom_coat_get_card_triangles (LrgGroomCoat *self,
                                          guint         layer);

/* How much of the density the shapes of @p leave at a point, 0 .. 1. */
gfloat _lrg_groom_shapes_weight (const GroomPlacement *p,
                                 GroomV3               point);

/* Blue noise: the first n sites of the answer are evenly spread for every
 * n.  @out_density gets the sites per unit of area at weight 1 that came of
 * it.  NULL and @error for a missing layer or submesh, or too many sites. */
GArray * _lrg_groom_place (LrgMeshSurface        *surface,
                           const GroomPlacement  *placement,
                           gdouble               *out_density,
                           GError               **error);

/* A direction field: a base direction, a 3-component layer, attractors, a
 * callback. */
typedef struct
{
	gfloat             base[3];
	const gchar       *layer;
	GPtrArray         *attract;   /* LrgGroomShape, from _lrg_groom_snapshot() */
	LrgGroomFieldFunc  func;
	gpointer           func_data;
} GroomFlow;

GroomV3 _lrg_groom_flow_at (const GroomFlow *flow,
                            LrgMeshSurface  *surface,
                            guint            triangle,
                            gfloat           u,
                            gfloat           v,
                            GroomV3          position,
                            GroomV3          normal);

/* a uniform value from a 1-component layer, 1 without one */
gfloat _lrg_groom_layer_value (const LrgMeshData *mesh,
                               const gchar       *layer,
                               guint              triangle,
                               gfloat             u,
                               gfloat             v);

/* ==========================================================================
 * A grown coat
 * ========================================================================== */

typedef struct
{
	guint   triangle;      /* where it is rooted */
	gfloat  u;
	gfloat  v;
	GroomV3 root;          /* the point of the skin (not sunk) */
	GroomV3 normal;
	gfloat  length;
	gfloat  width;         /* hair: diameter at the root; feather: factor */
	gfloat  camber;        /* feather: extra bend across, per unit length */
	guint32 key;
	guint   variant;
	guint32 tie;           /* 1 + the tie of the layer it is in, 0 for none */
	guint32 streak;        /* 1 for one of the other colour */
	gfloat  color[3];      /* multiplies the strand's own colour */
	GroomV3 lay;           /* feather: points this way whatever the field, when set; hair: x is
	                        * how much of its guides is left of one that was cut, 0 for all,
	                        * y how much brighter its large lock is, z 1 + the strand that leads
	                        * its lock, 0 for none */
} GroomStrand;

typedef struct
{
	gchar       *name;
	gint         kind;
	guint        n_strands;
	guint        n_points;   /* per strand, >= 2 */
	GroomStrand *strands;
	GroomV3     *points;     /* n_strands * n_points */
	GroomV3     *ups;        /* feathers: facing at each point; else NULL */
	gdouble      area;       /* of skin grown on, for the lower details */
	gfloat      *cover;      /* per skin vertex: how covered, 0 .. 1 */
	guint        n_cover;
	gfloat      *looks;      /* 4 a point: the way the body of hair faces, how light it is there; or NULL */

	/* what meshing needs from the layer, so later edits do not reach it */
	LrgFeather  *feather;
	guint        variants;
	guint32      seed;
	guint        sides;
	gfloat       tip_width;
	gfloat       root_spread;
	gfloat       taper;
	gfloat       root_color[3];
	gfloat       tip_color[3];
	gfloat       soften;
	gfloat       body;
	gfloat       roughness;
	gfloat       flex;
	gfloat       hold;
	gint         tied;
	gfloat       tie_at[3];
	GArray      *ties;      /* GroomTie; NULL for none */
	LrgProceduralTexture *texture;   /* colours the strands, nullable */
} GroomCoatLayer;

void _lrg_groom_coat_layer_free (GroomCoatLayer *layer);

void _lrg_groom_look_at_body (GroomCoatLayer *layer,
                              gfloat          depth);

GroomCoatLayer * _lrg_groom_coat_peek_layer (LrgGroomCoat *coat,
                                             guint         layer);

/* (transfer none): what the coat is rooted in */
const LrgMeshData * _lrg_groom_coat_peek_skin (LrgGroomCoat *coat);

LrgGroomCoat * _lrg_groom_coat_new (const LrgMeshData *skin,
                                    GPtrArray         *layers);

/* The coat the groom file at @path grows on @skin, from the asset cache when
 * it grew there before.  Any thread may call this. */
LrgGroomCoat * _lrg_groom_grow_file (const gchar       *path,
                                     const LrgMeshData *skin,
                                     GError           **error);

/* What one layer of such a coat looks like in one detail, from the asset
 * cache when it is there: the mesh, and for cards the picture on them
 * (nullable). */
LrgMeshData * _lrg_groom_coat_prepare_layer (LrgGroomCoat    *coat,
                                             guint            layer,
                                             LrgGroomDetail   detail,
                                             GrlImage       **out_cards);

/* A name nothing that looks different has, or NULL for a coat that is not
 * from a file or was changed since. */
gchar * _lrg_groom_coat_get_layer_name (LrgGroomCoat   *coat,
                                        guint           layer,
                                        LrgGroomDetail  detail);

/* lrg_groom_coat_create_material() with the picture for the cards
 * (nullable). */
LrgMaterial * _lrg_groom_coat_make_material (LrgGroomCoat   *coat,
                                             guint           layer,
                                             LrgGroomDetail  detail,
                                             GrlImage       *cards);

/* Grows one layer (placement, guides, children, styling, or feathers). */
GroomCoatLayer * _lrg_groom_grow_layer (LrgGroomLayer   *layer,
                                        guint32          seed,
                                        LrgMeshSurface  *surface,
                                        GError         **error);

/* ==========================================================================
 * Feather internals
 * ========================================================================== */

/* Height of the vane above the shaft's straight line at (x, y). */
gfloat  _lrg_feather_height (LrgFeather *self,
                             gfloat      x,
                             gfloat      y);
GroomV3 _lrg_feather_normal (LrgFeather *self,
                             gfloat      x,
                             gfloat      y);

/* The atlas of all variants (one row each, root at the left), and the
 * rectangle of the vane each row shows: min x, max x, min y, max y. */
/* How far each vertex of a built feather is from the shaft, 0 .. 1 at the
 * edge of its vane. */
gfloat * _lrg_feather_barbs (const LrgMeshData *feather);

/* Colours a strand mesh: the layers `barb`, `shaft` and `random` a graph
 * may read are only there while it runs. @barb may be NULL (hair). */
void _lrg_groom_paint (LrgMeshData          *mesh,
                       LrgProceduralTexture *texture,
                       const gfloat         *barb,
                       const gfloat         *shaft,
                       const gfloat         *random);

/* _lrg_groom_paint() of one built feather. */
void _lrg_feather_paint (LrgMeshData          *feather,
                         LrgProceduralTexture *texture,
                         guint32               key);

GrlImage * _lrg_feather_bake_atlas (LrgFeather *self,
                                    guint32     seed,
                                    guint       variants,
                                    guint       width,
                                    guint       row_height,
                                    LrgProceduralTexture *texture,
                                    gfloat     *out_bounds);

/* Rasterizes @mesh seen from +Z into a row of @pixels (linear RGBA floats
 * with premultiplied alpha): mesh y runs along the row, mesh x up. */
void _lrg_groom_raster (const LrgMeshData *mesh,
                        const gfloat      *bounds,
                        gfloat            *pixels,
                        guint              width,
                        guint              height);

/* most vertices one mesh of a coat or of instances may get: some 15 GB */
#define GROOM_MAX_VERTICES (1U << 27)

/* widest row of a card texture; its samples take 1.3 GB while it is drawn */
#define GROOM_MAX_ROW (1024)

#define GROOM_SUPERSAMPLE (4)   /* samples per pixel along each axis */

/* Averages the samples of each pixel, spreads colour under the transparent pixels and
 * writes 8-bit display values. */
void _lrg_groom_resolve (const gfloat *samples,
                         guint         width,
                         guint         height,
                         guint8       *rgba,
                         guint         stride);

G_END_DECLS
