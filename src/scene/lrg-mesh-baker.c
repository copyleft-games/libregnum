/* lrg-mesh-baker.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Baking a dense mesh into the textures of a light one.
 *
 * The uvs of the low mesh are rasterised (times the supersampling), and a
 * ray per point finds the high surface.  Rays follow normals averaged by
 * position, so they stay without gaps over hard edges and uv seams, while
 * the tangent frame uses the low mesh's own normals, as a renderer does.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-mesh-baker.h"
#include "lrg-mesh-surface.h"
#include "lrg-texel-map-private.h"

#define DEFAULT_SIZE     (1024)
#define DEFAULT_PADDING  (8)
#define MAX_SIZE         (16384)
#define MAX_BACK_HITS    (16)
/* points of one bake: 16384 x 16384, or 8192 x 8192 with 2 x 2 each */
#define MAX_POINTS       (G_GUINT64_CONSTANT (0x10000000))

/* Where the ray of a point met the high mesh. */
typedef struct
{
	guint32 triangle;      /* LRG_TEXEL_NONE: missed */
	gfloat  u;
	gfloat  v;
	gfloat  height;        /* above the low surface */
} BakeHit;

typedef struct
{
	gfloat    color[4];    /* linear */
	GrlImage *image;       /* RGBA8 */
	guint8   *pixels;
	gint      width;
	gint      height;
} BakeSlot;

struct _LrgMeshBaker
{
	GObject         parent_instance;

	LrgMeshData    *low;          /* with normals and tangents */
	gfloat         *cage;         /* per vertex: unit ray normals */
	LrgMeshSurface *high;
	gfloat          low_diagonal;
	gfloat          high_diagonal;
	gfloat         *curvature;    /* per high vertex, made on demand */
	GPtrArray      *slots;        /* BakeSlot* or NULL */

	guint           width;
	guint           height;
	guint           factor;
	guint           padding;
	gfloat          ray_distance;
	gboolean        self_bake;
	gboolean        flip_green;
	guint           n_rays;
	gfloat          occlusion_distance;
	gfloat          curvature_radius;
	guint           n_threads;
	gdouble         miss_ratio;

	/* the search, kept between bakes */
	LrgTexelMap    *map;
	BakeHit        *hits;         /* per texel of the map */
};

G_DEFINE_FINAL_TYPE (LrgMeshBaker, lrg_mesh_baker, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_SUPERSAMPLING,
	PROP_PADDING,
	PROP_RAY_DISTANCE,
	PROP_FLIP_GREEN,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

GType
lrg_mesh_bake_map_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_MESH_BAKE_NORMAL, "LRG_MESH_BAKE_NORMAL", "normal" },
			{ LRG_MESH_BAKE_OCCLUSION, "LRG_MESH_BAKE_OCCLUSION", "occlusion" },
			{ LRG_MESH_BAKE_COLOR, "LRG_MESH_BAKE_COLOR", "color" },
			{ LRG_MESH_BAKE_CURVATURE, "LRG_MESH_BAKE_CURVATURE", "curvature" },
			{ LRG_MESH_BAKE_HEIGHT, "LRG_MESH_BAKE_HEIGHT", "height" },
			{ 0, NULL, NULL }
		};
		GType id = g_enum_register_static ("LrgMeshBakeMap", values);

		g_once_init_leave (&type_id, id);
	}
	return type_id;
}

/* ==========================================================================
 * Small vectors
 * ========================================================================== */

static gfloat
dot3 (const gfloat *a,
      const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void
cross3 (const gfloat *a,
        const gfloat *b,
        gfloat       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

static gboolean
normalize3 (gfloat *v)
{
	gfloat length = sqrtf (dot3 (v, v));

	if (!(length > 1e-20f))
		return FALSE;
	v[0] /= length;
	v[1] /= length;
	v[2] /= length;
	return TRUE;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
drop_hits (LrgMeshBaker *self)
{
	_lrg_texel_map_free (self->map);
	self->map = NULL;
	g_clear_pointer (&self->hits, g_free);
}

static void
bake_slot_free (gpointer data)
{
	BakeSlot *slot = (BakeSlot *) data;

	if (slot == NULL)
		return;
	g_clear_object (&slot->image);
	g_free (slot);
}

static void
lrg_mesh_baker_finalize (GObject *object)
{
	LrgMeshBaker *self = LRG_MESH_BAKER (object);

	drop_hits (self);
	g_clear_pointer (&self->low, lrg_mesh_data_free);
	g_clear_object (&self->high);
	g_free (self->cage);
	g_free (self->curvature);
	g_ptr_array_unref (self->slots);

	G_OBJECT_CLASS (lrg_mesh_baker_parent_class)->finalize (object);
}

static void
lrg_mesh_baker_get_property (GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
	LrgMeshBaker *self = LRG_MESH_BAKER (object);

	switch (prop_id)
	{
	case PROP_SUPERSAMPLING:
		g_value_set_uint (value, self->factor);
		break;
	case PROP_PADDING:
		g_value_set_uint (value, self->padding);
		break;
	case PROP_RAY_DISTANCE:
		g_value_set_float (value, lrg_mesh_baker_get_ray_distance (self));
		break;
	case PROP_FLIP_GREEN:
		g_value_set_boolean (value, self->flip_green);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_mesh_baker_set_property (GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
	LrgMeshBaker *self = LRG_MESH_BAKER (object);

	switch (prop_id)
	{
	case PROP_SUPERSAMPLING:
		lrg_mesh_baker_set_supersampling (self, g_value_get_uint (value));
		break;
	case PROP_PADDING:
		lrg_mesh_baker_set_padding (self, g_value_get_uint (value));
		break;
	case PROP_RAY_DISTANCE:
		lrg_mesh_baker_set_ray_distance (self, g_value_get_float (value));
		break;
	case PROP_FLIP_GREEN:
		lrg_mesh_baker_set_flip_green (self, g_value_get_boolean (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_mesh_baker_class_init (LrgMeshBakerClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_mesh_baker_finalize;
	object_class->get_property = lrg_mesh_baker_get_property;
	object_class->set_property = lrg_mesh_baker_set_property;

	/**
	 * LrgMeshBaker:supersampling:
	 *
	 * Points per texel along each side.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SUPERSAMPLING] =
		g_param_spec_uint ("supersampling", "Supersampling", "Points per texel along each side",
		                   1, 4, 1, flags);

	/**
	 * LrgMeshBaker:padding:
	 *
	 * Texels filled around each chart.
	 *
	 * Since: 0.34
	 */
	properties[PROP_PADDING] =
		g_param_spec_uint ("padding", "Padding", "Texels filled around each chart",
		                   0, 1024, DEFAULT_PADDING, flags);

	/**
	 * LrgMeshBaker:ray-distance:
	 *
	 * Reach of the rays; setting 0 picks one from the size of the mesh.
	 *
	 * Since: 0.34
	 */
	properties[PROP_RAY_DISTANCE] =
		g_param_spec_float ("ray-distance", "Ray distance", "How far the high mesh is looked for",
		                    0.0f, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgMeshBaker:flip-green:
	 *
	 * Whether green of a normal map points to the bottom of the image.
	 *
	 * Since: 0.34
	 */
	properties[PROP_FLIP_GREEN] =
		g_param_spec_boolean ("flip-green", "Flip green", "Green points to the bottom of the image",
		                      FALSE, flags);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_mesh_baker_init (LrgMeshBaker *self)
{
	self->slots = g_ptr_array_new_with_free_func (bake_slot_free);
	self->width = DEFAULT_SIZE;
	self->height = DEFAULT_SIZE;
	self->factor = 1;
	self->padding = DEFAULT_PADDING;
	self->n_rays = 64;
}

static gfloat
diagonal (const LrgMeshData *mesh)
{
	gfloat lo[3];
	gfloat hi[3];

	lrg_mesh_data_get_bounds (mesh, lo, hi);
	hi[0] -= lo[0];
	hi[1] -= lo[1];
	hi[2] -= lo[2];
	return MAX (sqrtf (dot3 (hi, hi)), 1e-6f);
}

/* A checked copy with normals. */
static LrgMeshData *
prepare (const LrgMeshData  *mesh,
         GError            **error)
{
	LrgMeshData *copy;

	if (lrg_mesh_data_get_n_triangles (mesh) == 0)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		                     "The mesh has no triangles");
		return NULL;
	}
	if (!lrg_mesh_data_validate (mesh, error))
		return NULL;
	copy = lrg_mesh_data_copy (mesh);
	if (!lrg_mesh_data_has_attribute (copy, LRG_MESH_ATTRIBUTE_NORMAL))
		lrg_mesh_data_compute_normals (copy, lrg_mesh_data_get_smooth (copy) ? 180.0f : 0.0f);
	return copy;
}

/*
 * position_normals:
 * The mesh's own normals, averaged over the vertices at one position, so
 * that the surface they push out has no gaps.
 */
static gfloat *
position_normals (const LrgMeshData *mesh)
{
	guint               n = lrg_mesh_data_get_n_vertices (mesh);
	const gfloat       *normals = lrg_mesh_data_get_normals (mesh, NULL);
	g_autofree guint32 *group = g_new (guint32, MAX (n, 1));
	g_autofree gfloat  *sum = NULL;
	gfloat             *out = g_new (gfloat, (gsize) MAX (n, 1) * 3);
	guint               n_groups;
	guint               i;
	guint               c;

	n_groups = _lrg_position_map (lrg_mesh_data_get_positions (mesh, NULL), n, group);
	sum = g_new0 (gfloat, (gsize) MAX (n_groups, 1) * 3);
	for (i = 0; i < n; i++)
		for (c = 0; c < 3; c++)
			sum[(gsize) group[i] * 3 + c] += normals[(gsize) i * 3 + c];
	for (i = 0; i < n; i++)
	{
		gfloat *o = out + (gsize) i * 3;

		memcpy (o, sum + (gsize) group[i] * 3, 3 * sizeof (gfloat));
		if (!normalize3 (o))
			/* the two sides of a leaf: each keeps its own */
			memcpy (o, normals + (gsize) i * 3, 3 * sizeof (gfloat));
	}
	return out;
}

LrgMeshBaker *
lrg_mesh_baker_new (const LrgMeshData  *low,
                    const LrgMeshData  *high,
                    GError            **error)
{
	g_autoptr(LrgMeshBaker) self = NULL;
	g_autoptr(LrgMeshData)  dense = NULL;

	g_return_val_if_fail (low != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	self = g_object_new (LRG_TYPE_MESH_BAKER, NULL);
	self->low = prepare (low, error);
	if (self->low == NULL)
		return NULL;
	if (!lrg_mesh_data_has_attribute (self->low, LRG_MESH_ATTRIBUTE_TANGENT) &&
	    !lrg_mesh_data_compute_tangents (self->low, error))
		return NULL;
	if (!lrg_mesh_data_has_attribute (self->low, LRG_MESH_ATTRIBUTE_UV))
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
		                     "The low mesh has no texture coordinates (see lrg_mesh_data_unwrap())");
		return NULL;
	}
	self->self_bake = high == NULL;
	dense = high != NULL ? prepare (high, error) : lrg_mesh_data_copy (self->low);
	if (dense == NULL)
		return NULL;
	self->high = lrg_mesh_surface_new (dense, NULL, error);
	if (self->high == NULL)
		return NULL;
	self->cage = position_normals (self->low);
	self->low_diagonal = diagonal (self->low);
	self->high_diagonal = diagonal (dense);
	return g_steal_pointer (&self);
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

void
lrg_mesh_baker_set_size (LrgMeshBaker *self,
                         guint         width,
                         guint         height)
{
	g_return_if_fail (LRG_IS_MESH_BAKER (self));
	g_return_if_fail (width >= 1 && width <= MAX_SIZE);
	g_return_if_fail (height >= 1 && height <= MAX_SIZE);

	if (self->width == width && self->height == height)
		return;
	self->width = width;
	self->height = height;
	drop_hits (self);
}

void
lrg_mesh_baker_get_size (LrgMeshBaker *self,
                         guint        *width,
                         guint        *height)
{
	g_return_if_fail (LRG_IS_MESH_BAKER (self));

	if (width != NULL)
		*width = self->width;
	if (height != NULL)
		*height = self->height;
}

void
lrg_mesh_baker_set_supersampling (LrgMeshBaker *self,
                                  guint         factor)
{
	g_return_if_fail (LRG_IS_MESH_BAKER (self));

	factor = CLAMP (factor, 1, 4);
	if (self->factor == factor)
		return;
	self->factor = factor;
	drop_hits (self);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SUPERSAMPLING]);
}

guint
lrg_mesh_baker_get_supersampling (LrgMeshBaker *self)
{
	g_return_val_if_fail (LRG_IS_MESH_BAKER (self), 1);

	return self->factor;
}

void
lrg_mesh_baker_set_padding (LrgMeshBaker *self,
                            guint         padding)
{
	g_return_if_fail (LRG_IS_MESH_BAKER (self));

	padding = MIN (padding, 1024);
	if (self->padding == padding)
		return;
	self->padding = padding;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_PADDING]);
}

guint
lrg_mesh_baker_get_padding (LrgMeshBaker *self)
{
	g_return_val_if_fail (LRG_IS_MESH_BAKER (self), 0);

	return self->padding;
}

void
lrg_mesh_baker_set_ray_distance (LrgMeshBaker *self,
                                 gfloat        distance)
{
	g_return_if_fail (LRG_IS_MESH_BAKER (self));
	g_return_if_fail (distance >= 0.0f);

	if (self->ray_distance == distance)
		return;
	self->ray_distance = distance;
	drop_hits (self);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_RAY_DISTANCE]);
}

gfloat
lrg_mesh_baker_get_ray_distance (LrgMeshBaker *self)
{
	g_return_val_if_fail (LRG_IS_MESH_BAKER (self), 0.0f);

	return self->ray_distance > 0.0f ? self->ray_distance : 0.05f * self->low_diagonal;
}

void
lrg_mesh_baker_set_flip_green (LrgMeshBaker *self,
                               gboolean      flip)
{
	g_return_if_fail (LRG_IS_MESH_BAKER (self));

	flip = !!flip;
	if (self->flip_green == flip)
		return;
	self->flip_green = flip;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_FLIP_GREEN]);
}

gboolean
lrg_mesh_baker_get_flip_green (LrgMeshBaker *self)
{
	g_return_val_if_fail (LRG_IS_MESH_BAKER (self), FALSE);

	return self->flip_green;
}

void
lrg_mesh_baker_set_occlusion (LrgMeshBaker *self,
                              guint         n_rays,
                              gfloat        distance)
{
	g_return_if_fail (LRG_IS_MESH_BAKER (self));
	g_return_if_fail (distance >= 0.0f);

	self->n_rays = CLAMP (n_rays, 1, 65536);
	self->occlusion_distance = distance;
}

void
lrg_mesh_baker_set_curvature_radius (LrgMeshBaker *self,
                                     gfloat        radius)
{
	g_return_if_fail (LRG_IS_MESH_BAKER (self));
	g_return_if_fail (radius >= 0.0f);

	self->curvature_radius = radius;
}

void
lrg_mesh_baker_set_n_threads (LrgMeshBaker *self,
                              guint         n_threads)
{
	g_return_if_fail (LRG_IS_MESH_BAKER (self));

	self->n_threads = n_threads;
}

static BakeSlot *
ensure_slot (LrgMeshBaker *self,
             guint         slot)
{
	BakeSlot *entry;
	guint     i;

	if (self->slots->len <= slot)
		g_ptr_array_set_size (self->slots, (gint) slot + 1);
	entry = g_ptr_array_index (self->slots, slot);
	if (entry == NULL)
	{
		entry = g_new0 (BakeSlot, 1);
		for (i = 0; i < 4; i++)
			entry->color[i] = 1.0f;
		g_ptr_array_index (self->slots, slot) = entry;
	}
	return entry;
}

void
lrg_mesh_baker_set_slot_color (LrgMeshBaker *self,
                               guint         slot,
                               gfloat        r,
                               gfloat        g,
                               gfloat        b,
                               gfloat        a)
{
	gfloat color[4];

	g_return_if_fail (LRG_IS_MESH_BAKER (self));
	g_return_if_fail (slot <= G_MAXUINT16);

	color[0] = MAX (r, 0.0f);
	color[1] = MAX (g, 0.0f);
	color[2] = MAX (b, 0.0f);
	color[3] = a;
	lrg_mesh_data_color_from_srgb (color, ensure_slot (self, slot)->color);
}

void
lrg_mesh_baker_set_slot_image (LrgMeshBaker *self,
                               guint         slot,
                               GrlImage     *image)
{
	BakeSlot *entry;

	g_return_if_fail (LRG_IS_MESH_BAKER (self));
	g_return_if_fail (slot <= G_MAXUINT16);
	g_return_if_fail (image == NULL || GRL_IS_IMAGE (image));

	entry = ensure_slot (self, slot);
	g_clear_object (&entry->image);
	entry->pixels = NULL;
	if (image != NULL)
	{
		entry->image = grl_image_copy (image);
		entry->pixels = grl_image_get_pixels (entry->image, NULL);
		entry->width = grl_image_get_width (entry->image);
		entry->height = grl_image_get_height (entry->image);
	}
}

gdouble
lrg_mesh_baker_get_miss_ratio (LrgMeshBaker *self)
{
	g_return_val_if_fail (LRG_IS_MESH_BAKER (self), 0.0);

	return self->miss_ratio;
}

/* ==========================================================================
 * The search
 * ========================================================================== */

/* @values (3 per vertex) at a point of a low triangle. */
static void
blend3 (LrgMeshBaker         *self,
        const gfloat         *values,
        const LrgTexelSample *sample,
        gfloat               *out)
{
	const guint32 *corner = lrg_mesh_data_get_indices (self->low, NULL) + (gsize) sample->triangle * 3;
	gfloat         w = 1.0f - sample->u - sample->v;
	guint          i;

	for (i = 0; i < 3; i++)
		out[i] = values[(gsize) corner[0] * 3 + i] * w + values[(gsize) corner[1] * 3 + i] * sample->u +
		         values[(gsize) corner[2] * 3 + i] * sample->v;
}

/*
 * search_range:
 * From outside, a ray first meets the front of the high surface; a back
 * means it started inside another part, so it goes on.  What no ray meets
 * takes the closest point instead.
 */
static void
search_range (gsize    first,
              gsize    last,
              gpointer user_data)
{
	LrgMeshBaker *self = (LrgMeshBaker *) user_data;
	LrgBakeBvh   *bvh = lrg_mesh_surface_get_bvh (self->high);
	const gfloat *positions = lrg_mesh_data_get_positions (self->low, NULL);
	gfloat        reach = lrg_mesh_baker_get_ray_distance (self);
	gsize         i;

	for (i = first; i < last; i++)
	{
		const LrgTexelSample *sample;
		BakeHit              *out = &self->hits[i];
		LrgBakeHit            hit;
		LrgMeshPoint          closest;
		gfloat                p[3];
		gfloat                n[3];
		gfloat                origin[3];
		gfloat                direction[3];
		gfloat                from = 0.0f;
		guint                 k;

		out->triangle = LRG_TEXEL_NONE;
		out->u = out->v = out->height = 0.0f;
		if (self->map->first[i] == LRG_TEXEL_NONE)
			continue;
		sample = &self->map->samples[self->map->first[i]];
		if (self->self_bake)
		{
			out->triangle = sample->triangle;
			out->u = sample->u;
			out->v = sample->v;
			continue;
		}

		blend3 (self, positions, sample, p);
		blend3 (self, self->cage, sample, n);
		if (!normalize3 (n))
			continue;
		for (k = 0; k < 3; k++)
		{
			origin[k] = p[k] + n[k] * reach;
			direction[k] = -n[k];
		}
		for (k = 0; k < MAX_BACK_HITS; k++)
		{
			if (!lrg_bake_bvh_intersect (bvh, origin, direction, from, 2.0f * reach, &hit))
				break;
			if (!hit.backface)
			{
				out->triangle = hit.triangle;
				out->u = hit.u;
				out->v = hit.v;
				out->height = reach - hit.t;
				break;
			}
			from = hit.t + reach * 1e-4f;
		}
		if (out->triangle == LRG_TEXEL_NONE &&
		    lrg_mesh_surface_closest_point (self->high, p, reach, &closest) &&
		    dot3 (closest.face_normal, n) > 0.0f)
		{
			out->triangle = closest.triangle;
			out->u = closest.u;
			out->v = closest.v;
			out->height = closest.backface ? -closest.distance : closest.distance;
		}
	}
}

static gboolean
ensure_hits (LrgMeshBaker  *self,
             GError       **error)
{
	guint width = self->width * self->factor;
	guint height = self->height * self->factor;
	gsize n = (gsize) width * height;
	gsize n_points = 0;
	gsize n_missed = 0;
	gsize i;

	if (self->hits != NULL)
		return TRUE;
	if ((guint64) n > MAX_POINTS)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
		             "%u x %u points are too many for one bake: use less supersampling", width, height);
		return FALSE;
	}
	self->map = _lrg_texel_map_new (self->low, LRG_MESH_ATTRIBUTE_UV, width, height, TRUE, TRUE, error);
	if (self->map == NULL)
		return FALSE;
	self->hits = g_new (BakeHit, n);
	_lrg_parallel_for (n, width, self->n_threads, search_range, self);
	for (i = 0; i < n; i++)
		if (self->map->first[i] != LRG_TEXEL_NONE)
		{
			n_points++;
			if (self->hits[i].triangle == LRG_TEXEL_NONE)
				n_missed++;
		}
	self->miss_ratio = n_points > 0 ? (gdouble) n_missed / (gdouble) n_points : 0.0;
	return TRUE;
}

/* ==========================================================================
 * Curvature
 * ========================================================================== */

/*
 * compute_curvature:
 * Mean curvature: 1 / r on a ball, half that on a rod, negative in a
 * hollow.  It is half the divergence of the normals, summed over the
 * triangles around each position and divided by their area; so slivers
 * weigh nothing and the direction of the edges does not matter.  Smoothed
 * once.
 */
static void
compute_curvature (LrgMeshBaker *self)
{
	const LrgMeshData  *mesh = lrg_mesh_surface_get_mesh (self->high);
	const gfloat       *positions = lrg_mesh_data_get_positions (mesh, NULL);
	const guint32      *indices = lrg_mesh_data_get_indices (mesh, NULL);
	guint               n_vertices = lrg_mesh_data_get_n_vertices (mesh);
	guint               n_triangles = lrg_mesh_data_get_n_triangles (mesh);
	g_autofree guint32 *group = g_new (guint32, MAX (n_vertices, 1));
	g_autofree gfloat  *normals = position_normals (mesh);
	g_autofree gdouble *value = NULL;
	guint               n_groups = _lrg_position_map (positions, n_vertices, group);
	guint               pass;
	guint               i;
	guint               t;

	value = g_new0 (gdouble, MAX (n_groups, 1));
	for (pass = 0; pass < 2; pass++)
	{
		g_autofree gdouble *sum = g_new0 (gdouble, MAX (n_groups, 1));
		g_autofree gdouble *area = g_new0 (gdouble, MAX (n_groups, 1));

		for (t = 0; t < n_triangles; t++)
		{
			const guint32 *corner = indices + (gsize) t * 3;
			const gfloat  *p[3];
			gfloat         e[3][3];
			gfloat         n[3];
			gdouble        size;
			gdouble        turn = 0.0;
			guint          c;

			for (i = 0; i < 3; i++)
				p[i] = positions + (gsize) corner[i] * 3;
			/* e[i]: the edge opposite corner i */
			for (i = 0; i < 3; i++)
				for (c = 0; c < 3; c++)
					e[i][c] = p[(i + 2) % 3][c] - p[(i + 1) % 3][c];
			cross3 (e[2], e[0], n);
			size = 0.5 * sqrt (dot3 (n, n));
			if (!(size > 0.0) || !normalize3 (n))
				continue;
			for (i = 0; i < 3; i++)
			{
				gfloat across[3];

				if (pass == 1)
				{
					turn += value[group[corner[i]]] * size / 3.0;
					continue;
				}
				cross3 (n, e[i], across);
				turn += 0.25 * dot3 (normals + (gsize) corner[i] * 3, across);
			}
			for (i = 0; i < 3; i++)
			{
				sum[group[corner[i]]] += turn;
				area[group[corner[i]]] += size;
			}
		}
		for (i = 0; i < n_groups; i++)
			value[i] = area[i] > 0.0 ? sum[i] / area[i] : 0.0;
	}
	self->curvature = g_new (gfloat, MAX (n_vertices, 1));
	for (i = 0; i < n_vertices; i++)
		self->curvature[i] = (gfloat) value[group[i]];
}

/* ==========================================================================
 * Maps
 * ========================================================================== */

typedef struct
{
	LrgMeshBaker   *self;
	LrgMeshBakeMap  map;
	gfloat         *values;   /* 4 per texel of the map */
} BakeJob;

/* A well mixed number for every texel and purpose. */
static guint32
hash_u32 (guint32 value)
{
	value ^= value >> 16;
	value *= 0x7feb352du;
	value ^= value >> 15;
	value *= 0x846ca68bu;
	value ^= value >> 16;
	return value;
}

static gfloat
radical_inverse (guint32 bits)
{
	bits = (bits << 16) | (bits >> 16);
	bits = ((bits & 0x55555555u) << 1) | ((bits & 0xAAAAAAAAu) >> 1);
	bits = ((bits & 0x33333333u) << 2) | ((bits & 0xCCCCCCCCu) >> 2);
	bits = ((bits & 0x0F0F0F0Fu) << 4) | ((bits & 0xF0F0F0F0u) >> 4);
	bits = ((bits & 0x00FF00FFu) << 8) | ((bits & 0xFF00FF00u) >> 8);
	return (gfloat) (bits * 2.3283064365386963e-10);
}

/* Part of the cosine-weighted hemisphere that is open. */
static gfloat
occlusion_at (LrgMeshBaker       *self,
              const LrgMeshPoint *point,
              guint32             texel)
{
	LrgBakeBvh *bvh = lrg_mesh_surface_get_bvh (self->high);
	gfloat      limit = self->occlusion_distance > 0.0f ? self->occlusion_distance : G_MAXFLOAT;
	gfloat      lift = self->high_diagonal * 2e-5f;
	gfloat      turn = hash_u32 (texel) * 2.3283064365386963e-10f;
	gfloat      shift = hash_u32 (texel ^ 0x9e3779b9u) * 2.3283064365386963e-10f;
	gfloat      origin[3];
	gfloat      x[3];
	gfloat      y[3];
	gfloat      hint[3] = { 1.0f, 0.0f, 0.0f };
	guint       n_open = 0;
	guint       n_used = 0;
	guint       i;
	guint       c;

	if (fabsf (point->normal[0]) > 0.7f)
	{
		hint[0] = 0.0f;
		hint[1] = 1.0f;
	}
	cross3 (hint, point->normal, x);
	normalize3 (x);
	cross3 (point->normal, x, y);
	for (c = 0; c < 3; c++)
		origin[c] = point->position[c] + point->face_normal[c] * lift;
	for (i = 0; i < self->n_rays; i++)
	{
		gfloat r = radical_inverse (i) + shift;
		gfloat angle = 2.0f * (gfloat) G_PI * ((i + 0.5f) / self->n_rays + turn);
		gfloat radius;
		gfloat rise;
		gfloat direction[3];

		r -= floorf (r);
		radius = sqrtf (r);
		rise = sqrtf (MAX (1.0f - r, 0.0f));
		for (c = 0; c < 3; c++)
			direction[c] = (x[c] * cosf (angle) + y[c] * sinf (angle)) * radius + point->normal[c] * rise;
		/* smooth normals lean over the edge of a flat face */
		if (dot3 (direction, point->face_normal) <= 1e-3f)
			continue;
		n_used++;
		if (!lrg_bake_bvh_occluded (bvh, origin, direction, lift, limit))
			n_open++;
	}
	return n_used > 0 ? (gfloat) n_open / n_used : 1.0f;
}

/* An RGBA8 texture that repeats, linear, weighted with alpha. */
static void
sample_repeat (const BakeSlot *slot,
               const gfloat   *uv,
               gfloat         *out)
{
	gfloat x = (uv[0] - floorf (uv[0])) * slot->width - 0.5f;
	gfloat y = (uv[1] - floorf (uv[1])) * slot->height - 0.5f;
	gint   x0 = (gint) floorf (x);
	gint   y0 = (gint) floorf (y);
	gfloat fx = x - x0;
	gfloat fy = y - y0;
	guint  i;
	guint  c;

	memset (out, 0, 4 * sizeof (gfloat));
	for (i = 0; i < 4; i++)
	{
		gint          px = (x0 + (gint) (i & 1) + slot->width) % slot->width;
		gint          py = (y0 + (gint) (i >> 1) + slot->height) % slot->height;
		gfloat        w = ((i & 1) ? fx : 1.0f - fx) * ((i >> 1) ? fy : 1.0f - fy);
		const guint8 *p = slot->pixels + ((gsize) py * slot->width + px) * 4;
		gfloat        texel[4];

		for (c = 0; c < 4; c++)
			texel[c] = p[c] / 255.0f;
		lrg_mesh_data_color_from_srgb (texel, texel);
		for (c = 0; c < 3; c++)
			out[c] += w * texel[3] * texel[c];
		out[3] += w * texel[3];
	}
	for (c = 0; c < 3; c++)
		out[c] = out[3] > 0.0f ? out[c] / out[3] : 0.0f;
}

/* Linear colour, premultiplied so that points average correctly. */
static void
color_at (LrgMeshBaker  *self,
          const BakeHit *hit,
          gfloat        *out)
{
	const LrgMeshData *mesh = lrg_mesh_surface_get_mesh (self->high);
	const BakeSlot    *slot = NULL;
	guint              index = 0;
	guint              c;

	for (c = 0; c < 4; c++)
		out[c] = 1.0f;
	if (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_COLOR))
		lrg_mesh_data_interpolate (mesh, LRG_MESH_ATTRIBUTE_COLOR, hit->triangle, hit->u, hit->v, out);
	if (self->slots->len > 0)
	{
		lrg_mesh_data_get_submesh (mesh, lrg_mesh_data_get_triangle_submesh (mesh, hit->triangle),
		                           NULL, &index, NULL, NULL);
		if (index < self->slots->len)
			slot = g_ptr_array_index (self->slots, index);
	}
	if (slot != NULL)
	{
		for (c = 0; c < 4; c++)
			out[c] *= slot->color[c];
		if (slot->pixels != NULL && lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_UV))
		{
			gfloat uv[4];
			gfloat texel[4];

			lrg_mesh_data_interpolate (mesh, LRG_MESH_ATTRIBUTE_UV, hit->triangle, hit->u, hit->v, uv);
			sample_repeat (slot, uv, texel);
			for (c = 0; c < 4; c++)
				out[c] *= texel[c];
		}
	}
	for (c = 0; c < 3; c++)
		out[c] = MAX (out[c], 0.0f) * out[3];
}

/* @normal in the low mesh's tangent frame at @sample. */
static void
tangent_space (LrgMeshBaker         *self,
               const LrgTexelSample *sample,
               const gfloat         *normal,
               gfloat               *out)
{
	const gfloat  *tangents = lrg_mesh_data_get_tangents (self->low, NULL);
	const guint32 *corner = lrg_mesh_data_get_indices (self->low, NULL) + (gsize) sample->triangle * 3;
	gfloat         weight[3];
	gfloat         t[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	gfloat         n[3];
	gfloat         b[3];
	gfloat         side[3];
	gfloat         determinant;
	guint          i;
	guint          c;

	out[0] = out[1] = 0.0f;
	out[2] = 1.0f;
	blend3 (self, lrg_mesh_data_get_normals (self->low, NULL), sample, n);
	if (tangents == NULL || !normalize3 (n))
		return;
	weight[1] = sample->u;
	weight[2] = sample->v;
	weight[0] = 1.0f - weight[1] - weight[2];
	for (i = 0; i < 3; i++)
		for (c = 0; c < 4; c++)
			t[c] += tangents[(gsize) corner[i] * 4 + c] * weight[i];
	if (!normalize3 (t))
		return;
	cross3 (n, t, b);
	if (t[3] < 0.0f)
		for (c = 0; c < 3; c++)
			b[c] = -b[c];

	/* solve t x + b y + n z = normal: what a shader will undo */
	cross3 (b, n, side);
	determinant = dot3 (t, side);
	if (fabsf (determinant) < 1e-6f)
		return;
	out[0] = dot3 (normal, side) / determinant;
	cross3 (n, t, side);
	out[1] = dot3 (normal, side) / determinant;
	cross3 (t, b, side);
	out[2] = dot3 (normal, side) / determinant;
	normalize3 (out);
}

static void
bake_range (gsize    first,
            gsize    last,
            gpointer user_data)
{
	BakeJob           *job = (BakeJob *) user_data;
	LrgMeshBaker      *self = job->self;
	const LrgMeshData *mesh = lrg_mesh_surface_get_mesh (self->high);
	gfloat             radius = self->curvature_radius > 0.0f ? self->curvature_radius
	                                                          : 0.02f * self->high_diagonal;
	gsize              i;

	for (i = first; i < last; i++)
	{
		gfloat              *out = job->values + i * 4;
		const BakeHit       *hit = &self->hits[i];
		gboolean             found = hit->triangle != LRG_TEXEL_NONE;
		const LrgTexelSample *sample;
		LrgMeshPoint         point;

		if (self->map->first[i] == LRG_TEXEL_NONE)
			continue;
		sample = &self->map->samples[self->map->first[i]];
		switch (job->map)
		{
		case LRG_MESH_BAKE_NORMAL:
			if (found)
			{
				lrg_mesh_surface_get_point (self->high, hit->triangle, hit->u, hit->v, &point);
				tangent_space (self, sample, point.normal, out);
			}
			else
				out[2] = 1.0f;
			out[3] = 1.0f;
			break;
		case LRG_MESH_BAKE_OCCLUSION:
			out[0] = 1.0f;
			if (found)
			{
				lrg_mesh_surface_get_point (self->high, hit->triangle, hit->u, hit->v, &point);
				out[0] = occlusion_at (self, &point, (guint32) i);
			}
			break;
		case LRG_MESH_BAKE_COLOR:
			if (found)
				color_at (self, hit, out);
			break;
		case LRG_MESH_BAKE_CURVATURE:
			if (found)
			{
				const guint32 *corner = lrg_mesh_data_get_indices (mesh, NULL) + (gsize) hit->triangle * 3;

				out[0] = (self->curvature[corner[0]] * (1.0f - hit->u - hit->v) +
				          self->curvature[corner[1]] * hit->u + self->curvature[corner[2]] * hit->v) * radius;
				out[0] = CLAMP (out[0], -1.0f, 1.0f);
			}
			break;
		case LRG_MESH_BAKE_HEIGHT:
		default:
			out[0] = found ? hit->height / lrg_mesh_baker_get_ray_distance (self) : 0.0f;
			break;
		}
	}
}

static guint8
to_byte (gfloat value)
{
	return (guint8) (CLAMP (value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

/* The mean of a texel's points as a pixel. */
static void
write_pixel (LrgMeshBaker   *self,
             LrgMeshBakeMap  map,
             gfloat         *mean,
             guint8         *out)
{
	guint c;

	out[3] = 255;
	switch (map)
	{
	case LRG_MESH_BAKE_NORMAL:
		if (!normalize3 (mean))
		{
			mean[0] = mean[1] = 0.0f;
			mean[2] = 1.0f;
		}
		if (self->flip_green)
			mean[1] = -mean[1];
		for (c = 0; c < 3; c++)
			out[c] = to_byte (0.5f + 0.5f * mean[c] + 0.25f / 255.0f);
		break;
	case LRG_MESH_BAKE_COLOR:
		for (c = 0; c < 3; c++)
			mean[c] = mean[3] > 0.0f ? mean[c] / mean[3] : 0.0f;
		lrg_mesh_data_color_to_srgb (mean, mean);
		for (c = 0; c < 4; c++)
			out[c] = to_byte (mean[c]);
		break;
	case LRG_MESH_BAKE_OCCLUSION:
		out[0] = out[1] = out[2] = to_byte (mean[0]);
		break;
	case LRG_MESH_BAKE_CURVATURE:
	case LRG_MESH_BAKE_HEIGHT:
	default:
		out[0] = out[1] = out[2] = to_byte (0.5f + 0.5f * mean[0]);
		break;
	}
}

GrlImage *
lrg_mesh_baker_bake (LrgMeshBaker    *self,
                     LrgMeshBakeMap   map,
                     GError         **error)
{
	static const guint8      neutral[5][4] = {
		{ 128, 128, 255, 255 }, { 255, 255, 255, 255 }, { 0, 0, 0, 0 },
		{ 128, 128, 128, 255 }, { 128, 128, 128, 255 }
	};
	g_autofree gfloat       *values = NULL;
	g_autofree guint8       *covered = NULL;
	g_autofree guint8       *pixels = NULL;
	g_autofree LrgTexelCopy *copies = NULL;
	BakeJob                  job;
	gsize                    n_copies = 0;
	gsize                    i;
	guint                    x;
	guint                    y;

	g_return_val_if_fail (LRG_IS_MESH_BAKER (self), NULL);
	g_return_val_if_fail ((guint) map <= LRG_MESH_BAKE_HEIGHT, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!ensure_hits (self, error))
		return NULL;
	if (map == LRG_MESH_BAKE_CURVATURE && self->curvature == NULL)
		compute_curvature (self);
	values = g_new0 (gfloat, (gsize) self->map->width * self->map->height * 4);
	job.self = self;
	job.map = map;
	job.values = values;
	_lrg_parallel_for ((gsize) self->map->width * self->map->height, 512, self->n_threads, bake_range, &job);

	/* average the covered points of each texel */
	pixels = g_new (guint8, (gsize) self->width * self->height * 4);
	covered = g_new0 (guint8, (gsize) self->width * self->height);
	for (y = 0; y < self->height; y++)
	{
		for (x = 0; x < self->width; x++)
		{
			gsize  at = (gsize) y * self->width + x;
			gfloat sum[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			guint  n = 0;
			guint  sx;
			guint  sy;
			guint  c;

			for (sy = 0; sy < self->factor; sy++)
				for (sx = 0; sx < self->factor; sx++)
				{
					gsize from = ((gsize) y * self->factor + sy) * self->map->width +
					             (gsize) x * self->factor + sx;

					if (self->map->first[from] == LRG_TEXEL_NONE)
						continue;
					for (c = 0; c < 4; c++)
						sum[c] += values[from * 4 + c];
					n++;
				}
			if (n == 0)
			{
				memcpy (pixels + at * 4, neutral[map], 4);
				continue;
			}
			for (c = 0; c < 4; c++)
				sum[c] /= n;
			write_pixel (self, map, sum, pixels + at * 4);
			covered[at] = 1;
		}
	}
	copies = _lrg_texel_gutter (covered, self->width, self->height, self->padding, &n_copies);
	for (i = 0; i < n_copies; i++)
		memcpy (pixels + (gsize) copies[i].texel * 4, pixels + (gsize) copies[i].source * 4, 4);
	return grl_image_new_from_pixels ((gint) self->width, (gint) self->height,
	                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
}
