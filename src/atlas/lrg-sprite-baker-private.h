/* lrg-sprite-baker-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the files of LrgSpriteBaker share: the source (a model as parts that
 * can be posed), the flat triangle soup of one pose, and the pixel stages.
 */

#pragma once

#include "lrg-sprite-baker.h"
#include "../lighting/lrg-bake-bvh.h"

G_BEGIN_DECLS

#pragma GCC visibility push(hidden)

/* --- options --------------------------------------------------------------- */

typedef struct
{
	LrgSpriteBakerView    view;
	gfloat                pitch;
	gfloat                direction_offset;
	gfloat                front;
	guint                 frame_width;
	guint                 frame_height;
	gfloat                pixels_per_unit;
	guint                 margin;
	guint                 supersample;
	gfloat                coverage;
	guint                 bands;
	gfloat                contrast;
	gfloat                hue_shift;
	gboolean              shadows;
	gfloat                dither;
	LrgPixelOutline       outline;
	GrlColor              outline_color;
	gfloat                outline_tint;
	gfloat                depth_edges;
	gfloat                normal_edges;
	gboolean              object_edges;
	guint                 palette_size;
	gboolean              pixel_lock;
	gboolean              snap_details;
	gboolean              in_place;
	gboolean              stabilize;
	gboolean              cleanup;
	gboolean              normal_map;
	gboolean              emissive_map;
	guint                 columns;
	guint                 padding;
	guint                 threads;
	gfloat                light[3];    /* unit, screen space */
} BakerOptions;

/* --- source ---------------------------------------------------------------- */

static inline gboolean
_lrg_baker_outline_is_inner (const BakerOptions *o)
{
	return o->outline == LRG_PIXEL_OUTLINE_INNER || o->outline == LRG_PIXEL_OUTLINE_SELECTIVE_INNER;
}

/* how much the silhouette's line takes the colour beside it */
static inline gfloat
_lrg_baker_outline_tint (const BakerOptions *o)
{
	return o->outline == LRG_PIXEL_OUTLINE_SELECTIVE_OUTER || o->outline == LRG_PIXEL_OUTLINE_SELECTIVE_INNER
	       ? 1.0f : o->outline_tint;
}

typedef struct _BakerTexture BakerTexture;

BakerTexture *_lrg_baker_texture_new   (GrlImage *image);
BakerTexture *_lrg_baker_texture_ref   (BakerTexture *self);
void          _lrg_baker_texture_unref (BakerTexture *self);

/* One texel (display RGBA, 0 .. 1), the nearest one of the mip level where
 * @texels of the full image are about one. */
void          _lrg_baker_texture_fetch (const BakerTexture *self,
                                        gfloat              u,
                                        gfloat              v,
                                        gfloat              texels,
                                        gfloat             *out);

/* texels per unit of uv area */
gfloat        _lrg_baker_texture_get_area (const BakerTexture *self);

typedef struct
{
	gfloat        color[4];       /* linear */
	gfloat        emission[3];    /* linear */
	gfloat        uv[6];          /* texture transform */
	gfloat        cutoff;         /* alpha below it is a hole */
	gfloat        priority;
	gboolean      unlit;
	BakerTexture *albedo;         /* owned, nullable */
	BakerTexture *glow;           /* owned, nullable */
	gchar        *no_albedo;      /* why a named texture is missing, nullable */
	gchar        *no_glow;
} BakerMaterial;

void _lrg_baker_material_init              (BakerMaterial *m);
void _lrg_baker_material_clear             (gpointer m);
void _lrg_baker_material_set_from_material (BakerMaterial *m,
                                            LrgMaterial   *material);

/* whether @material reads the file with the canonical @path */
gboolean _lrg_baker_material_uses_file     (LrgMaterial   *material,
                                            const gchar   *path);

/* the triangles of one pose */
typedef struct
{
	GArray *pos;       /* 3 gfloat per vertex */
	GArray *nrm;       /* 3 gfloat per vertex; zero: use the face's */
	GArray *uv;        /* 2 gfloat per vertex */
	GArray *col;       /* 4 gfloat per vertex, linear */
	GArray *glow;      /* 3 gfloat per vertex, linear */
	GArray *idx;       /* 3 guint32 per triangle */
	GArray *mat;       /* guint32 per triangle */
	GArray *obj;       /* guint32 per triangle */
	gboolean remade;   /* a flipbook: other poses have other vertices */
} BakerGeo;

BakerGeo *_lrg_baker_geo_new   (void);
void      _lrg_baker_geo_clear (BakerGeo *geo);
void      _lrg_baker_geo_free  (BakerGeo *geo);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (BakerGeo, _lrg_baker_geo_free)

typedef struct _BakerSource BakerSource;

/* what to pose */
typedef struct
{
	const gchar      *name;       /* source clip, NULL for rest */
	LrgAnimationClip *clip;       /* for skeletons, nullable */
	gdouble           time;
} BakerMoment;

BakerSource *_lrg_baker_source_new_gltf     (LrgGltfGeometry *geometry);
BakerSource *_lrg_baker_source_new_mesh     (const LrgMeshData *mesh,
                                             LrgSkeleton       *skeleton);
BakerSource *_lrg_baker_source_new_model    (GrlModel  *model,
                                             GError   **error);
BakerSource *_lrg_baker_source_new_voxel    (LrgVoxelModel *model,
                                             LrgSkeleton   *skeleton);
BakerSource *_lrg_baker_source_new_entity   (LrgEntity3D *entity,
                                             guint       *n_parts);
BakerSource *_lrg_baker_source_new_func     (LrgSpriteBakerPoseFunc func,
                                             gpointer               user_data,
                                             GDestroyNotify         destroy);
void         _lrg_baker_source_free         (BakerSource *self);
GArray      *_lrg_baker_source_get_materials (BakerSource *self);

/* whether the file with the canonical @path is one of the source's pictures */
gboolean     _lrg_baker_source_uses_file    (BakerSource *self,
                                             const gchar *path);
gchar      **_lrg_baker_source_list_clips   (BakerSource *self);
gboolean     _lrg_baker_source_has_skeleton (BakerSource *self);
gboolean     _lrg_baker_source_has_func     (BakerSource *self);

/* the clip's length in seconds, negative when there is no such clip */
gdouble      _lrg_baker_source_get_duration (BakerSource *self,
                                             const gchar *clip);
void         _lrg_baker_source_pose         (BakerSource       *self,
                                             const BakerMoment *moment,
                                             BakerGeo          *out);

/* --- pixels ---------------------------------------------------------------- */

enum
{
	BAKER_PX_FILLED  = 1 << 0,
	BAKER_PX_UNLIT   = 1 << 1,
	BAKER_PX_EDGE    = 1 << 2,     /* an interior line */
	BAKER_PX_OUTLINE = 1 << 3      /* the silhouette's line */
};

typedef struct
{
	gfloat  albedo[3];     /* OKLab */
	gfloat  glow[3];       /* linear */
	gfloat  normal[3];     /* screen space, unit */
	gfloat  depth;         /* away from the viewer, model units */
	gfloat  light;         /* 0 .. 1, remapped so that band = light * bands */
	guint32 object;
	guint32 material;
	gint16  band;
	guint16 flags;
} BakerPx;

typedef struct
{
	guint8  r, g, b, a;
} BakerRgba;

/* how one image looks at the model */
typedef struct
{
	const BakerOptions *options;
	const GArray       *materials;   /* BakerMaterial */
	gint                width;
	gint                height;
	gfloat              scale;       /* pixels per unit */
	gfloat              pivot[3];    /* model space */
	gint                pivot_x;     /* pixels from the left and top edge */
	gint                pivot_y;
	gfloat              right[3];
	gfloat              up[3];
	gfloat              forward[3];  /* away from the viewer */
	gfloat              shift_x;     /* whole model, pixels right and up */
	gfloat              shift_y;
	gint                lock_x;      /* whole pixels the body moved, right and down */
	gint                lock_y;
	gfloat              extent;      /* the model's size, for depth thresholds */
} BakerCamera;

void _lrg_baker_camera_orient (BakerCamera *camera,
                               gfloat       pitch,
                               gfloat       yaw);

/* what _lrg_baker_render() allocates per sample */
#define BAKER_SAMPLE_BYTES ((gsize) 16)

/* the pixels of one image: visibility, resolve, bands */
void _lrg_baker_render        (const BakerCamera *camera,
                               const BakerGeo    *geo,
                               LrgBakeBvh        *shadow,
                               BakerPx           *out);

/* removes bands that last one frame: @prev and @next are the neighbours' */
void _lrg_baker_stabilize     (const BakerCamera *camera,
                               const BakerPx     *prev,
                               const BakerCamera *prev_camera,
                               const BakerPx     *next,
                               const BakerCamera *next_camera,
                               const BakerPx     *in,
                               BakerPx           *out);

/* lines, then the colour of every pixel */
void _lrg_baker_finish        (const BakerCamera *camera,
                               BakerPx           *px,
                               BakerRgba         *out);

/* RGB triplets; @fixed ones are kept as they are.  NULL when cancelled */
GByteArray *_lrg_baker_extract_palette (const BakerRgba *pixels,
                                        gsize            n_pixels,
                                        guint            n_colors,
                                        const guint8    *fixed,
                                        guint            n_fixed,
                                        GCancellable    *cancellable);
void        _lrg_baker_apply_palette   (BakerRgba    *pixels,
                                        gsize         n_pixels,
                                        const guint8 *palette,
                                        guint         n_colors);
void        _lrg_baker_clean_colors    (const BakerCamera *camera,
                                        const BakerPx     *px,
                                        BakerRgba         *pixels);

void _lrg_baker_to_oklab   (const gfloat *linear,
                            gfloat       *lab);
void _lrg_baker_from_oklab (const gfloat *lab,
                            gfloat       *linear);
gfloat _lrg_baker_encode   (gfloat linear);
gfloat _lrg_baker_decode   (gfloat display);

#pragma GCC visibility pop

G_END_DECLS
