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
 *   lrg-path-tracer-world.c    reading an LrgWorld3D: meshes, grooms, lights
 *   lrg-path-tracer-content.c  the rest of a world: terrain, foliage, skins,
 *                              sprites, cloth, debris, voxels, decals, water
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
#include "../core/lrg-asset-manager.h"
#include "../core/lrg-math3d.h"
#include "../ecs/lrg-component.h"
#include "../graphics/lrg-light-set.h"

G_BEGIN_DECLS

/* --- textures ------------------------------------------------------------- */

typedef struct _PtTexture PtTexture;

struct _PtTexture
{
	gint       ref_count;
	gint       w;
	gint       h;
	guint8    *rgba;
	PtTexture *owner;        /* whose pixels these are, NULL = its own */
	gboolean   clamp;        /* the edge goes on outside 0 .. 1 */
};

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

/* The fine ripples the water shaders put on the normal, not on the height:
 * the two sines every water has, or the ripple picture. */
typedef struct
{
	gboolean   on;
	gfloat     time;
	gfloat     strength;      /* 0 = the sines */
	gfloat     inv_size;
	gfloat     speed;
	PtTexture *map;           /* nullable */
	gfloat     foam_width;    /* the band along the shore */
	gfloat     foam[3];       /* its linear colour */
} PtDetail;

/* The share of foam at a point: @shore falls from 1 at the edge to 0 where
 * the band ends, @crest is the height of the waves, -1 .. 1. */
G_GNUC_INTERNAL gfloat _lrg_pt_detail_foam (const PtDetail *d,
                                            gfloat          x,
                                            gfloat          z,
                                            gfloat          shore,
                                            gfloat          crest);

G_GNUC_INTERNAL void _lrg_pt_detail_slopes (const PtDetail *d,
                                            gfloat          x,
                                            gfloat          z,
                                            gfloat         *out);

/* What @surface draws at @time. */
G_GNUC_INTERNAL void _lrg_pt_detail_init   (PtDetail        *d,
                                            LrgWaterSurface *surface,
                                            gfloat           time);

/* Four numbers the processor works on at once (a vector of the compiler). */
typedef gfloat PtFour  __attribute__ ((vector_size (16)));
typedef gint32 PtFourI __attribute__ ((vector_size (16)));

/* Four waves side by side, in turns (1 = a wavelength) instead of radians. */
typedef struct
{
	PtFour x;             /* turns per unit along X and Z, and at 0 */
	PtFour z;
	PtFour p;
	PtFour height;
	PtFour slope_x;
	PtFour slope_z;
	PtFour pull_x;        /* the way a point swings sideways */
	PtFour pull_z;
	PtFour bend_xx;       /* and how that changes from point to point */
	PtFour bend_xz;
	PtFour bend_zz;
} PtWaveRun;

typedef struct
{
	gint      ref_count;
	PtDetail  detail;
	guint32   layers;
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
	PtWaveRun *runs;         /* the waves that a table could not hold */
	guint     n_runs;
	gboolean  pulled;        /* some of them pull sideways */
	gfloat    near;          /* and how exactly the place is found then */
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

/* Takes a reference on the map of @detail. */
G_GNUC_INTERNAL void      _lrg_pt_water_set_detail (LrgPathTracerWater *self,
                                                    const PtDetail     *detail);

/* The render layers the water is on (bits, all by default). */
G_GNUC_INTERNAL void      _lrg_pt_water_set_layers (LrgPathTracerWater *self,
                                                    guint32             layers);
G_GNUC_INTERNAL guint32   _lrg_pt_water_get_layers (LrgPathTracerWater *self);

/* A copy another thread may prepare, and taking what it prepared back
 * unless the original has changed since. */
G_GNUC_INTERNAL LrgPathTracerWater * _lrg_pt_water_copy  (LrgPathTracerWater *self);
G_GNUC_INTERNAL void                 _lrg_pt_water_adopt (LrgPathTracerWater *self,
                                                          LrgPathTracerWater *copy);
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

/* The share of foam on the surface at (@x, @z). */
G_GNUC_INTERNAL gfloat    _lrg_pt_water_foam  (const PtWater *w,
                                               gfloat         x,
                                               gfloat         z);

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
	gfloat         bmin[3];   /* of both shapes when it bends */
	gfloat         bmax[3];
	LrgBakeBvh    *bvh;       /* built by the first render */

	/* a mesh that changes its shape during the frame: the vertices at
	 * moment 1, and a tree over the way of each triangle */
	gfloat        *pos_end;   /* nullable */
	gfloat        *nrm_end;   /* nullable */
	BvhNode       *way;
	guint         *way_order;
	GMutex         building;   /* of the search tree */
} PtMesh;

G_GNUC_INTERNAL PtMesh * _lrg_pt_mesh_ref   (PtMesh *m);
G_GNUC_INTERNAL void     _lrg_pt_mesh_unref (PtMesh *m);

/* The tree of a mesh that changes its shape. */
G_GNUC_INTERNAL void     _lrg_pt_mesh_build_way (PtMesh *m);

typedef enum
{
	PT_ALPHA_NONE,
	PT_ALPHA_CUTOUT,
	PT_ALPHA_BLEND
} PtAlphaMode;

/* How a flat picture in the world (a particle, a sprite) mixes with what
 * is behind it.  The ray goes on through it, so many layers add no noise. */
typedef enum
{
	PT_SPRITE_NONE,
	PT_SPRITE_ALPHA,
	PT_SPRITE_ADD,
	PT_SPRITE_MULTIPLY
} PtSpriteMode;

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
	PtSpriteMode sprite;
	gboolean    water;           /* the surface of a river or lake */
	gfloat      deep[3];         /* water: what bottomless water shows */
	gfloat      glow[3];         /* that times the light from above */
	PtDetail    detail;
	PtTexture  *tex[LRG_MATERIAL_N_SLOTS];
	gfloat      anisotropy;
	gfloat      turn[2];         /* cosine and sine of its direction */
	gfloat      subsurface;
	gfloat      reach[3];        /* how far each colour gets inside, in world units */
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
#define PT_INST_WATER    (8u)    /* a river or lake */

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

/* --- decals ------------------------------------------------------------------- */

/* A box that paints the surfaces inside it (LRG_DECAL_GLSL). */
typedef struct
{
	gfloat     inv[16];          /* world to box, -0.5 .. 0.5 */
	gfloat     x[3];             /* unit axes of the box in the world */
	gfloat     up[3];
	gfloat     z[3];
	gfloat     color[4];         /* display colour, alpha */
	gfloat     opacity;
	gfloat     fade_start;       /* cosines of the angle fade */
	gfloat     fade_end;
	gfloat     depth_fade;
	gint       blend;            /* LrgDecalBlend */
	guint      channels;         /* LrgDecalChannels */
	gfloat     normal_strength;
	gfloat     roughness;
	gfloat     metallic;
	gfloat     rect[4];
	gint       order;
	guint32    layers;
	PtTexture *tex[3];           /* albedo, normal, ORM; nullable */
	gfloat     box[6];
} PtDecal;

G_GNUC_INTERNAL void _lrg_pt_texture_unref (gpointer texture);

/* --- air ------------------------------------------------------------------------ */

typedef struct
{
	/* distance and height fog, as the lit shader draws it */
	gboolean   fog;
	LrgFogType type;
	gfloat     color[3];         /* linear */
	gfloat     most;             /* its largest share */
	gfloat     density;
	gfloat     start;
	gfloat     end;
	gfloat     base;
	gfloat     falloff;

	/* light scattered on the way, as LrgVolumetricFog does it */
	gboolean   scatter;
	gfloat     s_density;
	gfloat     s_g;
	gfloat     s_far;
	gfloat     s_tint[3];        /* with the intensity */
	gfloat     s_ambient[3];     /* over 4 pi */
} PtAir;

/* --- smoke: lrg-path-tracer-smoke.c --------------------------------------------- */

typedef struct
{
	gfloat  lo[3];
	gfloat  h;
	gint    n[3];
	gfloat *cells;               /* 4 a cell: extinction in 1/m, K over 293 */
	gfloat  most;                /* the largest extinction */
	gfloat  tint[3];             /* the share of the light that it scatters */
	gboolean within;             /* in liquid, not in the air */
	gfloat   flame;              /* of an LrgFlame: how bright; 0 for smoke */
} PtSmoke;

G_GNUC_INTERNAL void     _lrg_pt_smoke_unref         (PtSmoke       *self);
G_GNUC_INTERNAL gboolean _lrg_pt_smoke_range         (const PtSmoke *self,
                                                      const gfloat  *o,
                                                      const gfloat  *d,
                                                      gfloat         t_max,
                                                      gfloat        *out_from,
                                                      gfloat        *out_to);
G_GNUC_INTERNAL gfloat   _lrg_pt_smoke_at            (const PtSmoke *self,
                                                      const gfloat  *p,
                                                      gfloat        *out_heat);
G_GNUC_INTERNAL gfloat   _lrg_pt_smoke_left          (const PtSmoke *self,
                                                      const gfloat  *o,
                                                      const gfloat  *d,
                                                      gfloat         t_max);
/* Takes the reference and adds it to what there is. */
G_GNUC_INTERNAL void     _lrg_path_tracer_take_smoke (LrgPathTracer *self,
                                                      PtSmoke       *smoke);
/* Takes that of the air away; those of liquids stay. */
G_GNUC_INTERNAL void     _lrg_path_tracer_drop_smoke (LrgPathTracer *self);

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
	guint    denoiser;          /* LrgPathTracerDenoiser */
	gboolean denoise;
	gboolean transparent_background;
	gboolean visible_lights;
	gboolean inverse_square;
	gboolean caustics;
	gboolean backface_culling;
	gboolean hdr_lighting;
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
	gboolean   background;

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

	PtWater  **waters;
	gfloat   (*water_glow)[3];  /* light scattered back by deep water */
	guint      n_waters;
	gboolean   has_streams;     /* there are rivers or lakes with a shape */
	gboolean   has_sprites;
	guint      start_in;        /* the one the camera is in, or G_MAXUINT */

	PtDecal   *decals;          /* by sort order */
	guint      n_decals;
	BvhNode   *decal_top;
	guint     *decal_order;

	PtAir      air;
	PtSmoke  **smokes;           /* that of the air, and one for each cloudy liquid */
	guint      n_smokes;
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
	gfloat front[3];            /* light of the sprites before everything else */
	gfloat fog;                 /* the share of the fog's colour over the rest */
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

/* The same from two halves of the samples (each w * h x 3), of which it
 * leaves the mean of both in @rgb.  @var is the variance of one half, by
 * channel. */
G_GNUC_INTERNAL void _lrg_pt_denoise_fine (gfloat       *rgb,
                                           const gfloat *half_a,
                                           const gfloat *half_b,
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
                                                    LrgComponent  *component,
                                                    guint          layer);

/* Calls set_instance_matrix() with only the end; returns whether it moved. */
G_GNUC_INTERNAL gboolean _lrg_path_tracer_end_instance (LrgPathTracer *self,
                                                        guint          instance,
                                                        const gfloat  *end_matrix);

/* The component of an instance (a new reference), or NULL when it is gone. */
G_GNUC_INTERNAL LrgComponent * _lrg_path_tracer_get_tag (LrgPathTracer *self,
                                                         guint          instance);

G_GNUC_INTERNAL gboolean _lrg_path_tracer_has_view (LrgPathTracer *self);

/* The view a render would start with: position, forward, right, up (unit). */
G_GNUC_INTERNAL void     _lrg_path_tracer_get_axes (LrgPathTracer *self,
                                                    gfloat        *eye,
                                                    gfloat        *forward,
                                                    gfloat        *right,
                                                    gfloat        *up);

/* Remembers that something of the world is not in the picture. */
G_GNUC_INTERNAL void     _lrg_path_tracer_leave_out (LrgPathTracer *self,
                                                     const gchar   *what,
                                                     const gchar   *why);

/* The images of @material end at their edges instead of repeating. */
G_GNUC_INTERNAL void     _lrg_path_tracer_clamp_images (LrgPathTracer *self,
                                                        LrgMaterial   *material);

/* The mesh has these vertices at the end of the frame (nothing happens when
 * the count differs).  Returns whether anything moved. */
G_GNUC_INTERNAL gboolean _lrg_path_tracer_bend_mesh (LrgPathTracer *self,
                                                     guint          mesh,
                                                     const gfloat  *positions,
                                                     const gfloat  *normals,
                                                     guint          n_vertices);

G_GNUC_INTERNAL guint    _lrg_path_tracer_get_mesh_of (LrgPathTracer *self,
                                                       guint          instance);

/* What an instance is of its component: a piece (its number), or one of
 * these. */
enum
{
	PT_PART_FIXED = 0xfffffff0u,     /* made for this moment, does not move */
	PT_PART_ENTITY,                  /* moves with the entity */
	PT_PART_SHAPE,                   /* and changes its shape */
	PT_PART_SHAPE_WORLD,             /* changes its shape, in world space */
	PT_PART_SHAPE_RIGID              /* like SHAPE, without the entity's scale */
};

G_GNUC_INTERNAL void      _lrg_path_tracer_set_part          (LrgPathTracer *self,
                                                              guint          instance,
                                                              guint          part);
G_GNUC_INTERNAL guint     _lrg_path_tracer_get_part          (LrgPathTracer *self,
                                                              guint          instance);

/* The materials set on a mesh, by slot. */
G_GNUC_INTERNAL guint     _lrg_path_tracer_get_n_materials   (LrgPathTracer *self,
                                                              guint          mesh);
G_GNUC_INTERNAL GObject * _lrg_path_tracer_get_mesh_material (LrgPathTracer *self,
                                                              guint          mesh,
                                                              guint          slot);

/* Marks a material the reader made as a picture that mixes with what is
 * behind it, or as the surface of water. */
G_GNUC_INTERNAL void     _lrg_pt_material_set_sprite (LrgMaterial  *material,
                                                      PtSpriteMode  mode);
G_GNUC_INTERNAL void     _lrg_pt_material_set_water  (LrgMaterial    *material,
                                                      const gfloat   *deep,
                                                      const PtDetail *detail);

/* Takes @decal, whose textures it now owns. */
G_GNUC_INTERNAL void     _lrg_path_tracer_add_decal (LrgPathTracer *self,
                                                     const PtDecal *decal);

/* The pixels of a file or of a texture of the open window (a new
 * reference), or NULL.  Read once while one world is read. */
G_GNUC_INTERNAL PtTexture * _lrg_path_tracer_load_texture (LrgPathTracer *self,
                                                           GrlTexture    *texture,
                                                           const gchar   *file);
/* A picture that is in no file: @name tells it from others.  One without
 * pixels (%NULL) is remembered too.  recall_image() is %TRUE when @name was
 * loaded before; @out is then a new reference or %NULL. */
G_GNUC_INTERNAL gboolean    _lrg_path_tracer_recall_image (LrgPathTracer  *self,
                                                           const gchar    *name,
                                                           PtTexture     **out);
G_GNUC_INTERNAL PtTexture * _lrg_path_tracer_load_image   (LrgPathTracer *self,
                                                           const gchar   *name,
                                                           GrlImage      *image);
/* The same for a raylib Texture2D. */
G_GNUC_INTERNAL PtTexture * _lrg_path_tracer_load_raw     (LrgPathTracer *self,
                                                           gconstpointer  texture);

/* Forgets what was read: the pictures may change from now on. */
G_GNUC_INTERNAL void     _lrg_path_tracer_forget_read (LrgPathTracer *self);

/* Keeps @object until forget_read(): something the readers share, or one
 * whose address names what was made of it. */
G_GNUC_INTERNAL void     _lrg_path_tracer_hold     (LrgPathTracer *self,
                                                    const gchar   *name,
                                                    gpointer       object);
G_GNUC_INTERNAL gpointer _lrg_path_tracer_get_held (LrgPathTracer *self,
                                                    const gchar   *name);

G_GNUC_INTERNAL void     _lrg_path_tracer_set_texture (LrgPathTracer   *self,
                                                       LrgMaterial     *material,
                                                       LrgMaterialSlot  slot,
                                                       PtTexture       *texture);

/* How many scenes a named mesh may stay out of before it is freed: a file
 * or a tree may come back soon; what was made for one place of the camera is
 * large and only good for a next picture from there. */
#define PT_KEEP_LONG (16u)
#define PT_KEEP_SPOT (1u)

/* A mesh with a name: a later scene of the same tracer finds it again, with
 * its materials and their images, when it keeps assets.  The @stamp tells
 * the state it was read in; one with another stamp takes its place. */
G_GNUC_INTERNAL guint    _lrg_path_tracer_recall_mesh (LrgPathTracer *self,
                                                       const gchar   *name,
                                                       const gchar   *stamp);
G_GNUC_INTERNAL void     _lrg_path_tracer_name_mesh   (LrgPathTracer *self,
                                                       guint          mesh,
                                                       const gchar   *name,
                                                       const gchar   *stamp,
                                                       guint          keep);

/* _lrg_pt_mesh_key() of mesh data with a number that stands for its
 * contents, reckoned once while assets are kept. */
G_GNUC_INTERNAL gchar *  _lrg_path_tracer_numbered_key (LrgPathTracer     *self,
                                                        guint64            number,
                                                        const LrgMeshData *mesh);

/* lrg_path_tracer_set_shot() with the world's own camera: the next capture
 * puts the lens and shutter of before back. */
G_GNUC_INTERNAL void     _lrg_path_tracer_borrow_shot (LrgPathTracer       *self,
                                                       const LrgCameraShot *shot);

/* What reading one world shares. */
typedef struct
{
	LrgPathTracer *tracer;
	LrgWorld3D    *world;
	GHashTable    *shared;       /* what a mesh shows -> its number */
	gfloat         eye[3];
	gfloat         forward[3];
	gfloat         right[3];
	gfloat         up[3];
} PtReader;

/* lrg-path-tracer-world.c, used by the other reader too */
G_GNUC_INTERNAL gboolean      _lrg_pt_is_shown       (LrgComponent *component);
G_GNUC_INTERNAL LrgMaterial * _lrg_pt_model_material (LrgPathTracer *self,
                                                      gconstpointer  model,
                                                      gint           mesh);
/* a loaded model or a glTF / OBJ file, one slot per mesh, in its own
 * materials; @only is one mesh or -1 */
G_GNUC_INTERNAL guint         _lrg_pt_model_mesh     (PtReader    *r,
                                                      GrlModel    *model,
                                                      gint         only);
G_GNUC_INTERNAL guint         _lrg_pt_file_mesh      (PtReader    *r,
                                                      const gchar *file,
                                                      gint         only);
G_GNUC_INTERNAL gchar *       _lrg_pt_find_file      (LrgPathTracer   *self,
                                                      LrgAssetManager *manager,
                                                      const gchar     *asset);

/* lrg-path-tracer-content.c */
G_GNUC_INTERNAL guint _lrg_pt_add_content (PtReader *r);
G_GNUC_INTERNAL guint _lrg_pt_end_content (LrgPathTracer *self,
                                           LrgWorld3D    *world);

/* A name for the shape of @mesh, equal for equal meshes. */
G_GNUC_INTERNAL gchar *  _lrg_pt_mesh_key (const LrgMeshData *mesh);

/* --- for films -------------------------------------------------------------------------- */

/* From now on clear() remembers the meshes of the scene it ends, and equal
 * ones added to the next scene bring their search tree along. */
G_GNUC_INTERNAL void _lrg_path_tracer_keep_meshes (LrgPathTracer *self);

G_END_DECLS
