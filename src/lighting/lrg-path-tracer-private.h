/* lrg-path-tracer-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Private: the frozen scene LrgPathTracer renders (PtScene) and the calls
 * between its files:
 *
 *   lrg-path-tracer.c          objects, scene description, driver
 *   lrg-path-tracer-world.c    reading an LrgWorld3D
 *   lrg-path-tracer-trace.c    rays, surfaces, reflection, light paths
 *   lrg-path-tracer-denoise.c  the denoiser
 *   lrg-path-tracer-water.c    water
 *
 * Units: radiance is linear.  A light's strength `rad` is what a white
 * matt surface facing it shows, the convention of the lit shader: the
 * irradiance is pi times that.
 */

#pragma once

#include "lrg-path-tracer.h"
#include "lrg-bake-bvh-private.h"
#include "lrg-trace-private.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-light-set.h"

G_BEGIN_DECLS

/* --- textures ------------------------------------------------------------- */

typedef struct
{
	gint    ref_count;
	gint    w;
	gint    h;
	guint8 *rgba;
} PtTexture;

/* --- water ------------------------------------------------------------------ */

typedef struct
{
	gfloat x;
	gfloat z;
	gfloat radius;
	gfloat amplitude;
	gfloat wavelength;
	gfloat k;
	gfloat fade;
} PtRipple;

typedef struct
{
	gint      ref_count;
	gfloat    level;
	gboolean  bounded;
	gfloat    bounds[4];     /* min x, min z, max x, max z */
	gfloat    ior;
	gfloat    sigma[3];      /* absorption per unit */
	gfloat    deep[3];
	gfloat    floor_depth;   /* 0 = none */
	gfloat    floor_color[3];

	gfloat   *table;         /* nx * nz x (height, slope x, slope z), or NULL */
	gint      nx;
	gint      nz;
	gfloat    origin[2];
	gfloat    scale[2];      /* cells per unit */
	PtRipple *ripples;
	guint     n_ripples;
	gfloat    amplitude;     /* bounds of the height and the slope */
	gfloat    slope;
	gfloat    reach;         /* so near the surface is as good as flat */
	gfloat    bend;          /* bound of its curvature */
} PtWater;

/* The prepared surface of @self, made on demand (borrowed). */
G_GNUC_INTERNAL PtWater * _lrg_pt_water_get   (LrgPathTracerWater *self);
G_GNUC_INTERNAL PtWater * _lrg_pt_water_ref   (PtWater *w);
G_GNUC_INTERNAL void      _lrg_pt_water_unref (PtWater *w);

/* Where the ray first crosses the surface from above (or below, @inside).
 * @out_n faces the ray. */
G_GNUC_INTERNAL gboolean  _lrg_pt_water_hit   (const PtWater *w,
                                               const gfloat  *o,
                                               const gfloat  *d,
                                               gfloat         t_max,
                                               gboolean       inside,
                                               gfloat        *out_t,
                                               gfloat        *out_n);

/* Where the ray enters and leaves the rectangle of the water, seen from
 * above; FALSE when it misses it.  Endless water has no sides. */
G_GNUC_INTERNAL gboolean  _lrg_pt_water_sides (const PtWater *w,
                                               const gfloat  *o,
                                               const gfloat  *d,
                                               gfloat        *out_enter,
                                               gfloat        *out_leave);

/* Whether @p is in the water: under the waves, above the floor. */
G_GNUC_INTERNAL gboolean  _lrg_pt_water_below (const PtWater *w,
                                               const gfloat  *p);

/* --- geometry --------------------------------------------------------------- */

/* A mesh; immutable once a render uses it, shared by reference count. */
typedef struct
{
	gint           ref_count;
	LrgMeshData   *data;
	const gfloat  *pos;
	const gfloat  *nrm;       /* nullable: flat */
	const gfloat  *uv;        /* nullable */
	const gfloat  *col;       /* nullable, linear RGBA */
	const guint32 *idx;
	guint          n_tris;
	guint16       *tri_slot;  /* nullable: all slot 0 */
	guint          n_slots;
	gfloat         bmin[3];
	gfloat         bmax[3];
	LrgBakeBvh    *bvh;       /* built by the first render */
} PtMesh;

G_GNUC_INTERNAL PtMesh * _lrg_pt_mesh_ref   (PtMesh *m);
G_GNUC_INTERNAL void     _lrg_pt_mesh_unref (PtMesh *m);

typedef enum
{
	PT_ALPHA_NONE,
	PT_ALPHA_CUTOUT,
	PT_ALPHA_BLEND
} PtAlphaMode;

/* A material as numbers. */
typedef struct
{
	gfloat      base[3];         /* linear */
	gfloat      alpha;
	PtAlphaMode alpha_mode;
	gfloat      cutoff;
	gfloat      metallic;
	gfloat      roughness;
	gfloat      normal_scale;
	gfloat      emission[3];     /* linear radiance */
	gfloat      ior;
	gfloat      transmission;
	gboolean    thin;
	gfloat      sigma[3];
	gfloat      translucency;
	gfloat      translucency_color[3];
	gfloat      clearcoat;
	gfloat      clearcoat_roughness;
	gfloat      sheen[3];
	gfloat      sheen_roughness;
	gboolean    unlit;
	gboolean    two_sided;       /* emits and draws on both sides */
	gboolean    cull_front;      /* the back is the drawn side */
	gfloat     *glass_table;     /* light rough glass keeps, NULL = not glass */
	PtTexture  *tex[LRG_MATERIAL_N_SLOTS];
} PtMat;

/* The parts of a moving transform (a: moment 0, b: moment 1). */
typedef struct
{
	gboolean rigid;              /* blend the parts, else the matrices */
	gfloat   ta[3], tb[3];
	gfloat   qa[4], qb[4];
	gfloat   sa[3], sb[3];
	gfloat   ma[16], mb[16];
} PtMotion;

#define PT_INST_FILTER   (1u)    /* a hit may be passed through (alpha, culling) */
#define PT_INST_CLEAR    (2u)    /* shadow rays may cross it (glass) */
#define PT_INST_EMISSIVE (4u)

typedef struct
{
	const PtMesh *mesh;
	PtMotion     *motion;        /* nullable */
	gfloat        m[16];         /* object to world */
	gfloat        inv[16];
	gfloat        scale;         /* largest stretch, for error bounds */
	gfloat        color[3];
	guint         mats;          /* first entry in PtScene.inst_mats */
	guint         n_mats;        /* 1 or the mesh's slots */
	guint         flags;
	guint         visibility;
	guint32       layer_bit;
	guint         emit_first;    /* first entry in PtScene.emit_of */
} PtInst;

/* --- lights ------------------------------------------------------------------- */

typedef struct
{
	LrgLight3DKind kind;
	gfloat         pos[3];
	gfloat         dir[3];       /* the way the light travels */
	gfloat         color[3];     /* display colour x intensity */
	gfloat         rad[3];       /* linear of that */
	gfloat         range;
	gfloat         inner_deg;
	gfloat         outer_deg;
	gfloat         radius;       /* world units, or degrees for the sun */
	gfloat         sun_cos;      /* cosine of the sun's angular radius */
	gfloat         sun_sin2;
	guint32        layers;
} PtLight;

typedef struct
{
	guint inst;
	guint tri;
} PtEmitter;

/* --- the scene ----------------------------------------------------------------- */

/* The values of LrgPathTracerSettings. */
typedef struct
{
	guint    width;
	guint    height;
	guint    samples;
	gfloat   time_limit;
	guint    max_bounces;
	guint    max_specular_bounces;
	guint    seed;
	guint    threads;
	guint    tile_size;
	gfloat   filter_radius;
	gfloat   clamp_direct;
	gfloat   clamp_indirect;
	gfloat   light_radius;
	gfloat   sun_angle;
	guint    environment_size;
	gfloat   denoise_strength;
	gboolean denoise;
	gboolean transparent_background;
	gboolean visible_lights;
	gboolean inverse_square;
	gboolean caustics;
	gboolean backface_culling;
} PtValues;

typedef struct
{
	gfloat   pos[3];
	gfloat   target[3];
	gfloat   up[3];
	gfloat   fovy;              /* degrees */
	gfloat   ortho_height;
	gboolean ortho;
	guint32  cull_mask;
} PtView;

typedef struct
{
	PtValues   v;

	/* camera */
	PtView     view[2];
	gboolean   view_moves;
	gfloat     lens_radius;
	gfloat     focus;
	gfloat     squeeze;         /* the aperture is this much taller than wide */
	guint      blades;
	gfloat     blade_rotation;
	gfloat     shutter[2];

	/* geometry */
	GPtrArray *meshes;          /* PtMesh */
	PtMat     *mats;
	guint      n_mats;
	guint     *inst_mats;       /* material of each instance slot */
	PtInst    *insts;
	guint      n_insts;
	BvhNode   *top;             /* tree over the instances */
	guint     *top_order;
	gfloat     extent;          /* largest coordinate */

	/* lights */
	PtLight   *lights;
	guint      n_lights;
	PtEmitter *emitters;        /* glowing triangles */
	gfloat    *emit_pick;       /* chance of each */
	gfloat    *emit_cdf;
	guint      n_emitters;
	gint32    *emit_of;         /* emitter of each triangle of glowing instances, -1 */

	/* sky */
	gfloat    *env;             /* env_w * env_h x RGB, or NULL for black */
	guint      env_w;
	guint      env_h;
	gfloat    *env_rows;        /* cumulative chance along each row (w + 1) */
	gfloat    *env_marginal;    /* cumulative chance of the rows (h + 1) */
	gfloat    *env_pdf;         /* density per unit square */

	PtWater   *water;
	gfloat     water_glow[3];   /* light scattered back by deep water */
} PtScene;

/* What one camera sample returns besides its light. */
typedef struct
{
	gboolean typical;           /* albedo and normal are of what mostly shows there:
	                             * not the faint mirror image in a window */
	gfloat albedo[3];
	gfloat normal[3];
	gfloat depth;               /* 0 = nothing hit */
	gfloat alpha;
} PtAux;

/* Prepares lookup tables; call before the first sample. */
G_GNUC_INTERNAL void _lrg_pt_tables_init (void);

/* The share of light single scattering keeps at a rough boundary, from
 * outside and from inside, by roughness and cosine (g_free()). */
#define PT_GLASS_N (32)
G_GNUC_INTERNAL gfloat * _lrg_pt_glass_table (gfloat ior);

/* Builds sky densities, emitters and the tree over the instances. */
G_GNUC_INTERNAL void _lrg_pt_scene_prepare (PtScene *s);

/* One light path through pixel (@px, @py). */
G_GNUC_INTERNAL void _lrg_pt_sample (const PtScene *s,
                                     guint          px,
                                     guint          py,
                                     guint          index,
                                     gfloat        *out_rgb,
                                     PtAux         *aux);

G_GNUC_INTERNAL void _lrg_pt_tex_sample (const PtTexture *t,
                                         gfloat           u,
                                         gfloat           v,
                                         gboolean         color,
                                         gfloat          *out);

/* The inverse of an affine matrix of any size; FALSE when it is flat. */
G_GNUC_INTERNAL gboolean _lrg_pt_invert (const gfloat *m,
                                         gfloat       *inv);

/* The transform of a moving instance at @time and, unless NULL, its
 * inverse. */
G_GNUC_INTERNAL void _lrg_pt_motion_at (const PtMotion *mo,
                                        gfloat          time,
                                        gfloat         *m,
                                        gfloat         *inv);

/* --- helpers of the driver -------------------------------------------------------- */

/* Calls @func for 0 .. @n - 1 from @threads threads. */
typedef void (*PtWorkFunc) (guint index, gpointer data);

G_GNUC_INTERNAL void _lrg_pt_parallel (guint      n,
                                       guint      threads,
                                       PtWorkFunc func,
                                       gpointer   data);

/* Removes noise from @rgb (w * h x 3) in place.  @var is the variance of
 * each pixel's luminance. */
G_GNUC_INTERNAL void _lrg_pt_denoise (gfloat       *rgb,
                                      const gfloat *var,
                                      const gfloat *albedo,
                                      const gfloat *normal,
                                      const gfloat *depth,
                                      guint         w,
                                      guint         h,
                                      gfloat        strength,
                                      guint         threads);

/* --- for reading worlds ------------------------------------------------------------- */

G_GNUC_INTERNAL void _lrg_path_tracer_tag_instance (LrgPathTracer *self,
                                                    guint          instance,
                                                    gpointer       source,
                                                    guint          layer);

/* Calls set_instance_matrix() with only the end; returns whether it moved. */
G_GNUC_INTERNAL gboolean _lrg_path_tracer_end_instance (LrgPathTracer *self,
                                                        guint          instance,
                                                        const gfloat  *end_matrix);

G_GNUC_INTERNAL gpointer _lrg_path_tracer_get_tag (LrgPathTracer *self,
                                                   guint          instance);

G_GNUC_INTERNAL gboolean _lrg_path_tracer_has_view (LrgPathTracer *self);

/* A name for the shape of @mesh, equal for equal meshes. */
G_GNUC_INTERNAL gchar *  _lrg_pt_mesh_key (const LrgMeshData *mesh);

/* --- for films -------------------------------------------------------------------------- */

/* From now on clear() remembers the meshes of the scene it ends, and equal
 * ones added to the next scene bring their search tree along. */
G_GNUC_INTERNAL void _lrg_path_tracer_keep_meshes (LrgPathTracer *self);

G_END_DECLS
