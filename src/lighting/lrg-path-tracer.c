/* lrg-path-tracer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPathTracer: photoreal stills on the CPU.  This file holds the
 * settings, the scene description, and the driver: a render freezes the
 * description into a PtScene on the calling thread (materials to numbers,
 * textures to pixels, the sky to a table), then passes of growing size run
 * over the tiles of the picture on worker threads.  Each sample of each
 * pixel has its own random numbers and a pass ends before the next begins,
 * so the sums come out the same with any number of threads.
 *
 * The light transport is in lrg-path-tracer-trace.c.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-path-tracer-private.h"
#include "../scene/lrg-material3d.h"

#include <raylib.h>
#include "../graphics/lrg-gpu-thread-private.h"

/* ==========================================================================
 * Enums
 * ========================================================================== */

GType
lrg_path_tracer_output_get_type (void)
{
	static gsize type_id = 0;
	static const GEnumValue values[] = {
		{ LRG_PATH_TRACER_OUTPUT_COLOR, "LRG_PATH_TRACER_OUTPUT_COLOR", "color" },
		{ LRG_PATH_TRACER_OUTPUT_RAW, "LRG_PATH_TRACER_OUTPUT_RAW", "raw" },
		{ LRG_PATH_TRACER_OUTPUT_ALBEDO, "LRG_PATH_TRACER_OUTPUT_ALBEDO", "albedo" },
		{ LRG_PATH_TRACER_OUTPUT_NORMAL, "LRG_PATH_TRACER_OUTPUT_NORMAL", "normal" },
		{ LRG_PATH_TRACER_OUTPUT_DEPTH, "LRG_PATH_TRACER_OUTPUT_DEPTH", "depth" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_enum_register_static (g_intern_static_string ("LrgPathTracerOutput"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType)type_id;
}

GType
lrg_path_tracer_visibility_get_type (void)
{
	static gsize type_id = 0;
	static const GFlagsValue values[] = {
		{ LRG_PATH_TRACER_VISIBLE_NONE, "LRG_PATH_TRACER_VISIBLE_NONE", "none" },
		{ LRG_PATH_TRACER_VISIBLE_CAMERA, "LRG_PATH_TRACER_VISIBLE_CAMERA", "camera" },
		{ LRG_PATH_TRACER_VISIBLE_SHADOW, "LRG_PATH_TRACER_VISIBLE_SHADOW", "shadow" },
		{ LRG_PATH_TRACER_VISIBLE_INDIRECT, "LRG_PATH_TRACER_VISIBLE_INDIRECT", "indirect" },
		{ LRG_PATH_TRACER_VISIBLE_ALL, "LRG_PATH_TRACER_VISIBLE_ALL", "all" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_flags_register_static (g_intern_static_string ("LrgPathTracerVisibility"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType)type_id;
}

GType
lrg_path_tracer_area_shape_get_type (void)
{
	static gsize type_id = 0;
	static const GEnumValue values[] = {
		{ LRG_PATH_TRACER_AREA_RECTANGLE, "LRG_PATH_TRACER_AREA_RECTANGLE", "rectangle" },
		{ LRG_PATH_TRACER_AREA_DISK, "LRG_PATH_TRACER_AREA_DISK", "disk" },
		{ LRG_PATH_TRACER_AREA_SPHERE, "LRG_PATH_TRACER_AREA_SPHERE", "sphere" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_enum_register_static (g_intern_static_string ("LrgPathTracerAreaShape"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType)type_id;
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

struct _LrgPathTracerSettings
{
	GObject  parent_instance;
	PtValues v;
};

G_DEFINE_FINAL_TYPE (LrgPathTracerSettings, lrg_path_tracer_settings, G_TYPE_OBJECT)

enum
{
	SPROP_0,
	SPROP_WIDTH,
	SPROP_HEIGHT,
	SPROP_SAMPLES,
	SPROP_TIME_LIMIT,
	SPROP_MAX_BOUNCES,
	SPROP_MAX_SPECULAR_BOUNCES,
	SPROP_SEED,
	SPROP_THREADS,
	SPROP_TILE_SIZE,
	SPROP_FILTER_RADIUS,
	SPROP_CLAMP_DIRECT,
	SPROP_CLAMP_INDIRECT,
	SPROP_LIGHT_RADIUS,
	SPROP_SUN_ANGLE,
	SPROP_ENVIRONMENT_SIZE,
	SPROP_DENOISE,
	SPROP_DENOISE_STRENGTH,
	SPROP_TRANSPARENT_BACKGROUND,
	SPROP_VISIBLE_LIGHTS,
	SPROP_INVERSE_SQUARE,
	SPROP_CAUSTICS,
	SPROP_BACKFACE_CULLING,
	N_SPROPS
};

static GParamSpec *setting_props[N_SPROPS];

/* The field of a property. */
static gpointer
settings_field (LrgPathTracerSettings *self,
                guint                  prop_id)
{
	PtValues *v = &self->v;

	switch (prop_id)
	{
	case SPROP_WIDTH:                  return &v->width;
	case SPROP_HEIGHT:                 return &v->height;
	case SPROP_SAMPLES:                return &v->samples;
	case SPROP_TIME_LIMIT:             return &v->time_limit;
	case SPROP_MAX_BOUNCES:            return &v->max_bounces;
	case SPROP_MAX_SPECULAR_BOUNCES:   return &v->max_specular_bounces;
	case SPROP_SEED:                   return &v->seed;
	case SPROP_THREADS:                return &v->threads;
	case SPROP_TILE_SIZE:              return &v->tile_size;
	case SPROP_FILTER_RADIUS:          return &v->filter_radius;
	case SPROP_CLAMP_DIRECT:           return &v->clamp_direct;
	case SPROP_CLAMP_INDIRECT:         return &v->clamp_indirect;
	case SPROP_LIGHT_RADIUS:           return &v->light_radius;
	case SPROP_SUN_ANGLE:              return &v->sun_angle;
	case SPROP_ENVIRONMENT_SIZE:       return &v->environment_size;
	case SPROP_DENOISE:                return &v->denoise;
	case SPROP_DENOISE_STRENGTH:       return &v->denoise_strength;
	case SPROP_TRANSPARENT_BACKGROUND: return &v->transparent_background;
	case SPROP_VISIBLE_LIGHTS:         return &v->visible_lights;
	case SPROP_INVERSE_SQUARE:         return &v->inverse_square;
	case SPROP_CAUSTICS:               return &v->caustics;
	case SPROP_BACKFACE_CULLING:       return &v->backface_culling;
	default:                           return NULL;
	}
}

static void
lrg_path_tracer_settings_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	gpointer field = settings_field (LRG_PATH_TRACER_SETTINGS (object), prop_id);

	if (field == NULL)
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	else if (G_VALUE_HOLDS_UINT (value))
		g_value_set_uint (value, *(guint *)field);
	else if (G_VALUE_HOLDS_FLOAT (value))
		g_value_set_float (value, *(gfloat *)field);
	else
		g_value_set_boolean (value, *(gboolean *)field);
}

static void
lrg_path_tracer_settings_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	gpointer field = settings_field (LRG_PATH_TRACER_SETTINGS (object), prop_id);

	if (field == NULL)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	if (G_VALUE_HOLDS_UINT (value))
	{
		if (*(guint *)field == g_value_get_uint (value))
			return;
		*(guint *)field = g_value_get_uint (value);
	}
	else if (G_VALUE_HOLDS_FLOAT (value))
	{
		if (*(gfloat *)field == g_value_get_float (value) || isnan (g_value_get_float (value)))
			return;
		*(gfloat *)field = g_value_get_float (value);
	}
	else
	{
		if (*(gboolean *)field == !!g_value_get_boolean (value))
			return;
		*(gboolean *)field = !!g_value_get_boolean (value);
	}
	g_object_notify_by_pspec (object, pspec);
}

#define SETTING_FLAGS (G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY)

static void
lrg_path_tracer_settings_class_init (LrgPathTracerSettingsClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_path_tracer_settings_get_property;
	object_class->set_property = lrg_path_tracer_settings_set_property;

	/**
	 * LrgPathTracerSettings:width:
	 *
	 * Picture width in pixels.
	 */
	setting_props[SPROP_WIDTH] =
		g_param_spec_uint ("width", NULL, "Picture width", 1, LRG_HDR_CANVAS_MAX_SIZE, 640, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:height:
	 *
	 * Picture height in pixels.
	 */
	setting_props[SPROP_HEIGHT] =
		g_param_spec_uint ("height", NULL, "Picture height", 1, LRG_HDR_CANVAS_MAX_SIZE, 360, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:samples:
	 *
	 * Light paths per pixel.  Noise halves with four times as many; powers
	 * of two are spread best.
	 */
	setting_props[SPROP_SAMPLES] =
		g_param_spec_uint ("samples", NULL, "Paths per pixel", 1, 1u << 24, 64, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:time-limit:
	 *
	 * Seconds after which rendering stops with the samples it has (at
	 * least one per pixel); 0 = no limit.  A picture cut by the limit is
	 * not reproducible.
	 */
	setting_props[SPROP_TIME_LIMIT] =
		g_param_spec_float ("time-limit", NULL, "Seconds, 0 = none", 0.0f, 1e9f, 0.0f, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:max-bounces:
	 *
	 * How often a path may be scattered by rough surfaces; 1 = direct
	 * light and light reflected once by other surfaces, 0 = only the light
	 * that comes straight from lights, glowing surfaces and the sky.
	 */
	setting_props[SPROP_MAX_BOUNCES] =
		g_param_spec_uint ("max-bounces", NULL, "Rough reflections", 0, 1024, 8, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:max-specular-bounces:
	 *
	 * How many clear glass and water surfaces a path may cross on top of
	 * that.
	 */
	setting_props[SPROP_MAX_SPECULAR_BOUNCES] =
		g_param_spec_uint ("max-specular-bounces", NULL, "Clear glass surfaces", 0, 1024, 24, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:seed:
	 *
	 * The seed of the noise.
	 */
	setting_props[SPROP_SEED] =
		g_param_spec_uint ("seed", NULL, "Random seed", 0, G_MAXUINT, 1, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:threads:
	 *
	 * Worker threads; 0 = one per processor.  The picture does not depend
	 * on it.
	 */
	setting_props[SPROP_THREADS] =
		g_param_spec_uint ("threads", NULL, "Worker threads, 0 = all", 0, 1024, 0, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:tile-size:
	 *
	 * Side of the squares the threads share out, in pixels.
	 */
	setting_props[SPROP_TILE_SIZE] =
		g_param_spec_uint ("tile-size", NULL, "Tile side in pixels", 4, 1024, 32, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:filter-radius:
	 *
	 * How far, in pixels, a pixel gathers light from (a tent filter); 0
	 * samples pixel centres only.
	 */
	setting_props[SPROP_FILTER_RADIUS] =
		g_param_spec_float ("filter-radius", NULL, "Pixel filter radius", 0.0f, 8.0f, 0.9f, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:clamp-direct:
	 *
	 * The most light one sample may add at the first rough surface; 0 = no
	 * limit.
	 */
	setting_props[SPROP_CLAMP_DIRECT] =
		g_param_spec_float ("clamp-direct", NULL, "Direct sample limit, 0 = none", 0.0f, G_MAXFLOAT, 0.0f,
		                    SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:clamp-indirect:
	 *
	 * The most light one sample may add later on its path; 0 = no limit.
	 * It removes fireflies at the cost of a little light.
	 */
	setting_props[SPROP_CLAMP_INDIRECT] =
		g_param_spec_float ("clamp-indirect", NULL, "Indirect sample limit, 0 = none", 0.0f, G_MAXFLOAT, 10.0f,
		                    SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:light-radius:
	 *
	 * The size of point and spot lights without their own, in world units;
	 * 0 gives hard shadows.
	 */
	setting_props[SPROP_LIGHT_RADIUS] =
		g_param_spec_float ("light-radius", NULL, "Default light radius", 0.0f, G_MAXFLOAT, 0.05f, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:sun-angle:
	 *
	 * The angular radius in degrees of directional lights without their
	 * own; the real sun has 0.27.
	 */
	setting_props[SPROP_SUN_ANGLE] =
		g_param_spec_float ("sun-angle", NULL, "Default sun radius in degrees", 0.0f, 45.0f, 0.27f, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:environment-size:
	 *
	 * The width in texels the environment is sampled with; 0 = 1024, or
	 * the width of a larger panorama up to 4096.
	 */
	setting_props[SPROP_ENVIRONMENT_SIZE] =
		g_param_spec_uint ("environment-size", NULL, "Sky table width, 0 = automatic", 0, 8192, 0, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:denoise:
	 *
	 * Whether the colour output is denoised.
	 */
	setting_props[SPROP_DENOISE] =
		g_param_spec_boolean ("denoise", NULL, "Remove noise", TRUE, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:denoise-strength:
	 *
	 * How large a difference the denoiser takes for noise: 1 suits most
	 * pictures, less keeps more detail and more noise.
	 */
	setting_props[SPROP_DENOISE_STRENGTH] =
		g_param_spec_float ("denoise-strength", NULL, "Denoiser strength", 0.0f, 8.0f, 1.0f, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:transparent-background:
	 *
	 * Whether the sky lights the scene but is left out of the picture,
	 * whose alpha then tells what is covered.
	 */
	setting_props[SPROP_TRANSPARENT_BACKGROUND] =
		g_param_spec_boolean ("transparent-background", NULL, "Leave out the sky", FALSE, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:visible-lights:
	 *
	 * Whether the camera sees point and spot lights and the sun as bright
	 * balls and discs.  Reflections always show them.
	 */
	setting_props[SPROP_VISIBLE_LIGHTS] =
		g_param_spec_boolean ("visible-lights", NULL, "Show lights", FALSE, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:inverse-square:
	 *
	 * Whether point and spot lights fall off with the square of the
	 * distance, with their colour x intensity at distance 1 and no range,
	 * instead of the engine's falloff.
	 */
	setting_props[SPROP_INVERSE_SQUARE] =
		g_param_spec_boolean ("inverse-square", NULL, "Physical light falloff", FALSE, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:caustics:
	 *
	 * Whether light bundled by clear glass and water is followed.  It is
	 * exact but needs very many samples unless the lights are large.
	 * Otherwise clear glass casts a light, tinted shadow.
	 */
	setting_props[SPROP_CAUSTICS] =
		g_param_spec_boolean ("caustics", NULL, "Follow light through glass", FALSE, SETTING_FLAGS);

	/**
	 * LrgPathTracerSettings:backface-culling:
	 *
	 * Whether single-sided materials are invisible from behind, as in
	 * real-time drawing.  Otherwise every surface is solid.
	 */
	setting_props[SPROP_BACKFACE_CULLING] =
		g_param_spec_boolean ("backface-culling", NULL, "Single-sided surfaces", FALSE, SETTING_FLAGS);

	g_object_class_install_properties (object_class, N_SPROPS, setting_props);
}

static void
lrg_path_tracer_settings_init (LrgPathTracerSettings *self)
{
}

LrgPathTracerSettings *
lrg_path_tracer_settings_new (void)
{
	return g_object_new (LRG_TYPE_PATH_TRACER_SETTINGS, NULL);
}

LrgPathTracerSettings *
lrg_path_tracer_settings_copy (LrgPathTracerSettings *self)
{
	LrgPathTracerSettings *copy;

	g_return_val_if_fail (LRG_IS_PATH_TRACER_SETTINGS (self), NULL);

	copy = lrg_path_tracer_settings_new ();
	copy->v = self->v;
	return copy;
}

void
lrg_path_tracer_settings_set_size (LrgPathTracerSettings *self,
                                   guint                  width,
                                   guint                  height)
{
	g_return_if_fail (LRG_IS_PATH_TRACER_SETTINGS (self));
	g_object_set (self, "width", CLAMP (width, 1u, (guint)LRG_HDR_CANVAS_MAX_SIZE),
	              "height", CLAMP (height, 1u, (guint)LRG_HDR_CANVAS_MAX_SIZE), NULL);
}

/* ==========================================================================
 * Meshes and textures
 * ========================================================================== */

PtMesh *
_lrg_pt_mesh_ref (PtMesh *m)
{
	g_atomic_int_inc (&m->ref_count);
	return m;
}

void
_lrg_pt_mesh_unref (PtMesh *m)
{
	if (m == NULL || !g_atomic_int_dec_and_test (&m->ref_count))
		return;
	lrg_mesh_data_free (m->data);
	g_free (m->tri_slot);
	g_clear_object (&m->bvh);
	g_free (m);
}

static PtMesh *
pt_mesh_new (const LrgMeshData *mesh)
{
	g_autoptr(GError) error = NULL;
	PtMesh           *m;
	guint             n_sub;
	guint             i;

	if (lrg_mesh_data_get_n_triangles (mesh) == 0)
		return NULL;
	if (!lrg_mesh_data_validate (mesh, &error))
	{
		g_debug ("LrgPathTracer: mesh refused: %s", error->message);
		return NULL;
	}
	m = g_new0 (PtMesh, 1);
	m->ref_count = 1;
	m->data = lrg_mesh_data_copy (mesh);
	if (!lrg_mesh_data_has_attribute (m->data, LRG_MESH_ATTRIBUTE_NORMAL) && lrg_mesh_data_get_smooth (m->data))
		lrg_mesh_data_compute_normals (m->data, 180.0f);
	m->pos = lrg_mesh_data_get_positions (m->data, NULL);
	m->nrm = lrg_mesh_data_get_normals (m->data, NULL);
	m->uv = lrg_mesh_data_get_uvs (m->data, NULL);
	m->col = lrg_mesh_data_get_colors (m->data, NULL);
	m->idx = lrg_mesh_data_get_indices (m->data, NULL);
	m->n_tris = lrg_mesh_data_get_n_triangles (m->data);
	m->n_slots = 1;
	lrg_mesh_data_get_bounds (m->data, m->bmin, m->bmax);

	n_sub = lrg_mesh_data_get_n_submeshes (m->data);
	if (n_sub > 0)
	{
		m->tri_slot = g_new0 (guint16, m->n_tris);
		for (i = 0; i < n_sub; i++)
		{
			guint slot = 0;
			gsize first = 0;
			gsize count = 0;
			gsize t;

			if (!lrg_mesh_data_get_submesh (m->data, i, NULL, &slot, &first, &count))
				continue;
			slot = MIN (slot, (guint)G_MAXUINT16);
			m->n_slots = MAX (m->n_slots, slot + 1u);
			for (t = first / 3u; t < (first + count) / 3u && t < m->n_tris; t++)
				m->tri_slot[t] = (guint16)slot;
		}
	}
	return m;
}

static void
pt_texture_unref (gpointer data)
{
	PtTexture *t = data;

	if (t == NULL || !g_atomic_int_dec_and_test (&t->ref_count))
		return;
	g_free (t->rgba);
	g_free (t);
}

static PtTexture *
pt_texture_new (GrlImage *image)
{
	g_autoptr(GrlImage) copy = NULL;
	PtTexture          *t;
	const guint8       *px;
	gsize               size = 0;
	gint                w = grl_image_get_width (image);
	gint                h = grl_image_get_height (image);

	if (w <= 0 || h <= 0)
		return NULL;
	/* asking for the pixels converts the image: not the caller's one */
	copy = grl_image_copy (image);
	px = copy != NULL ? grl_image_get_pixels (copy, &size) : NULL;
	if (px == NULL || size < (gsize)w * (gsize)h * 4u)
		return NULL;
	t = g_new0 (PtTexture, 1);
	t->ref_count = 1;
	t->w = w;
	t->h = h;
	t->rgba = g_memdup2 (px, (gsize)w * (gsize)h * 4u);
	return t;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

typedef struct
{
	PtMesh    *mesh;
	gchar     *key;             /* what it is, when meshes are kept */
	GPtrArray *materials;       /* GObject or NULL, by slot */
} MeshEntry;

typedef struct
{
	guint    mesh;
	GObject *material;          /* nullable */
	gfloat   m[16];
	gfloat   end[16];
	gboolean moves;
	gfloat   color[3];
	guint    visibility;
	guint    layer;             /* G_MAXUINT = every layer */
	gboolean light;             /* an area light */
	gfloat   radiance[3];
	gpointer tag;               /* where it came from; compared only */
} Instance;

typedef struct
{
	LrgMaterial *material;
	PtTexture   *tex[LRG_MATERIAL_N_SLOTS];
} ImageEntry;

struct _LrgPathTracer
{
	GObject                parent_instance;

	LrgPathTracerSettings *settings;
	GPtrArray             *meshes;       /* MeshEntry */
	GArray                *instances;    /* Instance */
	GArray                *lights;       /* PtLight */
	GPtrArray             *images;       /* ImageEntry */
	LrgEnvironment        *environment;
	gfloat                 sky[3];
	LrgPathTracerWater    *water;

	PtView                 view[2];
	gboolean               has_view;
	gboolean               view_moves;
	gfloat                 sensor_height;
	gfloat                 f_number;
	gfloat                 focus;
	guint                  blades;
	gfloat                 blade_rotation;
	gfloat                 squeeze;      /* the aperture is this much taller than wide */
	gfloat                 shutter[2];

	gchar                 *base_dir;     /* nullable */
	GHashTable            *kept;         /* by contents: meshes of the scene before, or NULL */

	gboolean               running;
	guint                  serial;
	gdouble                last_fraction;
	LrgHdrCanvas          *canvas[LRG_PATH_TRACER_OUTPUT_DEPTH + 1];
	guint                  samples_done;
	gdouble                render_time;
};

G_DEFINE_FINAL_TYPE (LrgPathTracer, lrg_path_tracer, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_SETTINGS,
	PROP_RUNNING,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_PROGRESS,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
unref_nullable (gpointer object)
{
	if (object != NULL)
		g_object_unref (object);
}

static void
mesh_entry_free (gpointer data)
{
	MeshEntry *e = data;

	_lrg_pt_mesh_unref (e->mesh);
	g_free (e->key);
	g_ptr_array_unref (e->materials);
	g_free (e);
}

static void
instance_clear (gpointer data)
{
	g_clear_object (&((Instance *)data)->material);
}

static void
image_entry_free (gpointer data)
{
	ImageEntry *e = data;
	guint       i;

	for (i = 0; i < LRG_MATERIAL_N_SLOTS; i++)
		pt_texture_unref (e->tex[i]);
	g_object_unref (e->material);
	g_free (e);
}

static void
lrg_path_tracer_finalize (GObject *object)
{
	LrgPathTracer *self = LRG_PATH_TRACER (object);
	guint          i;

	g_clear_object (&self->settings);
	g_ptr_array_unref (self->meshes);
	g_clear_pointer (&self->kept, g_hash_table_unref);
	g_free (self->base_dir);
	g_array_unref (self->instances);
	g_array_unref (self->lights);
	g_ptr_array_unref (self->images);
	g_clear_object (&self->environment);
	g_clear_object (&self->water);
	for (i = 0; i < G_N_ELEMENTS (self->canvas); i++)
		g_clear_object (&self->canvas[i]);
	G_OBJECT_CLASS (lrg_path_tracer_parent_class)->finalize (object);
}

static void
lrg_path_tracer_get_property (GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	LrgPathTracer *self = LRG_PATH_TRACER (object);

	switch (prop_id)
	{
	case PROP_SETTINGS:
		g_value_set_object (value, self->settings);
		break;
	case PROP_RUNNING:
		g_value_set_boolean (value, self->running);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_path_tracer_set_property (GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	switch (prop_id)
	{
	case PROP_SETTINGS:
		lrg_path_tracer_set_settings (LRG_PATH_TRACER (object), g_value_get_object (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_path_tracer_class_init (LrgPathTracerClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_path_tracer_finalize;
	object_class->get_property = lrg_path_tracer_get_property;
	object_class->set_property = lrg_path_tracer_set_property;

	/**
	 * LrgPathTracer:settings:
	 *
	 * The settings the next render uses.
	 */
	properties[PROP_SETTINGS] =
		g_param_spec_object ("settings", NULL, "Settings", LRG_TYPE_PATH_TRACER_SETTINGS,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgPathTracer:running:
	 *
	 * Whether a render is under way.
	 */
	properties[PROP_RUNNING] =
		g_param_spec_boolean ("running", NULL, "Rendering", FALSE,
		                      G_PARAM_READABLE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgPathTracer::progress:
	 * @self: the path tracer
	 * @fraction: how much is done, 0 .. 1, never falling
	 * @samples: the samples per pixel of the picture so far
	 *
	 * Emitted while a render runs, in the thread that called
	 * lrg_path_tracer_render() or the main context that called
	 * lrg_path_tracer_render_async(), and with 1 when it is done.
	 * lrg_path_tracer_get_canvas() gives the picture so far.
	 */
	signals[SIGNAL_PROGRESS] =
		g_signal_new ("progress", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 2, G_TYPE_DOUBLE, G_TYPE_UINT);
}

static void
lrg_path_tracer_init (LrgPathTracer *self)
{
	self->settings = lrg_path_tracer_settings_new ();
	self->meshes = g_ptr_array_new_with_free_func (mesh_entry_free);
	self->instances = g_array_new (FALSE, TRUE, sizeof (Instance));
	g_array_set_clear_func (self->instances, instance_clear);
	self->lights = g_array_new (FALSE, FALSE, sizeof (PtLight));
	self->images = g_ptr_array_new_with_free_func (image_entry_free);
	self->sensor_height = 0.024f;
	self->focus = 5.0f;
	self->squeeze = 1.0f;
	self->shutter[1] = 0.5f;
}

LrgPathTracer *
lrg_path_tracer_new (void)
{
	return g_object_new (LRG_TYPE_PATH_TRACER, NULL);
}

LrgPathTracerSettings *
lrg_path_tracer_get_settings (LrgPathTracer *self)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), NULL);
	return self->settings;
}

void
lrg_path_tracer_set_settings (LrgPathTracer         *self,
                              LrgPathTracerSettings *settings)
{
	g_autoptr(LrgPathTracerSettings) fresh = NULL;

	g_return_if_fail (LRG_IS_PATH_TRACER (self));
	g_return_if_fail (settings == NULL || LRG_IS_PATH_TRACER_SETTINGS (settings));

	if (settings == NULL)
		settings = fresh = lrg_path_tracer_settings_new ();
	if (g_set_object (&self->settings, settings))
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SETTINGS]);
}

void
lrg_path_tracer_clear (LrgPathTracer *self)
{
	g_return_if_fail (LRG_IS_PATH_TRACER (self));

	g_array_set_size (self->instances, 0);
	if (self->kept != NULL)
	{
		guint i;

		/* what the scene before this one had is gone for good */
		g_hash_table_remove_all (self->kept);
		for (i = 0; i < self->meshes->len; i++)
		{
			MeshEntry *e = g_ptr_array_index (self->meshes, i);

			if (e->key != NULL)
				g_hash_table_insert (self->kept, g_steal_pointer (&e->key), _lrg_pt_mesh_ref (e->mesh));
		}
	}
	g_ptr_array_set_size (self->meshes, 0);
	g_array_set_size (self->lights, 0);
	g_ptr_array_set_size (self->images, 0);
	g_clear_object (&self->environment);
	g_clear_object (&self->water);
}

/* --- camera ----------------------------------------------------------------- */

static void
view_from (PtView               *out,
           const LrgWorld3DView *view)
{
	memcpy (out->pos, view->position, sizeof out->pos);
	memcpy (out->target, view->target, sizeof out->target);
	memcpy (out->up, view->up, sizeof out->up);
	out->fovy = CLAMP (view->fovy, 0.01f, 179.0f);
	out->ortho_height = MAX (view->ortho_height, 1e-6f);
	out->ortho = view->orthographic;
	out->cull_mask = view->cull_mask;
}

static gboolean
view_is_finite (const LrgWorld3DView *v)
{
	gfloat sum = v->fovy * 0.0f + v->ortho_height * 0.0f;
	gint   k;

	/* 0 unless one of them is not finite */
	for (k = 0; k < 3; k++)
		sum += v->position[k] * 0.0f + v->target[k] * 0.0f + v->up[k] * 0.0f;
	return isfinite (sum);
}

void
lrg_path_tracer_set_view (LrgPathTracer        *self,
                          const LrgWorld3DView *view,
                          const LrgWorld3DView *end)
{
	g_return_if_fail (LRG_IS_PATH_TRACER (self));
	g_return_if_fail (view != NULL);
	g_return_if_fail (view_is_finite (view) && (end == NULL || view_is_finite (end)));

	view_from (&self->view[0], view);
	view_from (&self->view[1], end != NULL ? end : view);
	self->view_moves = end != NULL && memcmp (&self->view[0], &self->view[1], sizeof (PtView)) != 0;
	self->has_view = TRUE;
}

void
lrg_path_tracer_set_camera (LrgPathTracer *self,
                            LrgCamera3D   *camera,
                            LrgCamera3D   *end)
{
	LrgWorld3DView a;
	LrgWorld3DView b;

	g_return_if_fail (LRG_IS_PATH_TRACER (self));
	g_return_if_fail (LRG_IS_CAMERA3D (camera));
	g_return_if_fail (end == NULL || LRG_IS_CAMERA3D (end));

	lrg_world3d_view_init_from_camera (&a, camera, 16.0f, 9.0f);
	if (end != NULL)
		lrg_world3d_view_init_from_camera (&b, end, 16.0f, 9.0f);
	lrg_path_tracer_set_view (self, &a, end != NULL ? &b : NULL);
}

void
lrg_path_tracer_set_lens (LrgPathTracer *self,
                          gfloat         sensor_height,
                          gfloat         f_number,
                          gfloat         focus_distance,
                          guint          blades,
                          gfloat         blade_rotation)
{
	g_return_if_fail (LRG_IS_PATH_TRACER (self));
	g_return_if_fail (f_number <= 0.0f || (sensor_height > 0.0f && focus_distance > 0.0f));

	self->sensor_height = sensor_height;
	self->f_number = MAX (f_number, 0.0f);
	/* far enough for infinity */
	self->focus = CLAMP (focus_distance, 0.0f, 1e7f);
	self->blades = blades;
	self->blade_rotation = blade_rotation;
	self->squeeze = 1.0f;
}

gfloat
lrg_path_tracer_get_lens_radius (LrgPathTracer *self)
{
	gfloat focal;

	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), 0.0f);

	if (!self->has_view || self->view[0].ortho || self->f_number <= 0.0f)
		return 0.0f;
	focal = self->sensor_height / (2.0f * tanf (0.5f * self->view[0].fovy * BAKE_PI / 180.0f));
	return focal / (2.0f * self->f_number);
}

void
lrg_path_tracer_set_shutter (LrgPathTracer *self,
                             gfloat         open,
                             gfloat         close)
{
	g_return_if_fail (LRG_IS_PATH_TRACER (self));

	self->shutter[0] = CLAMP (open, 0.0f, 1.0f);
	self->shutter[1] = CLAMP (close, self->shutter[0], 1.0f);
}

void
lrg_path_tracer_set_shot (LrgPathTracer       *self,
                          const LrgCameraShot *shot,
                          const LrgCameraShot *end)
{
	gboolean lens;

	g_return_if_fail (LRG_IS_PATH_TRACER (self));
	g_return_if_fail (shot != NULL);

	lrg_path_tracer_set_view (self, &shot->view, end != NULL ? &end->view : NULL);
	lens = lrg_camera_shot_get_lens_radius (shot) > 0.0f && shot->picture_height > 0.0f && shot->focus_distance > 0.0f;
	if (lens)
		lrg_path_tracer_set_lens (self, shot->picture_height * 0.001f / shot->meters_per_unit, shot->f_number,
		                          shot->focus_distance, 0, 0.0f);
	else
		lrg_path_tracer_set_lens (self, 0.024f, 0.0f, 5.0f, 0, 0.0f);
	if (lens && isfinite (shot->squeeze) && shot->squeeze > 0.0f)
		self->squeeze = shot->squeeze;
	lrg_path_tracer_set_shutter (self, 0.0f, isfinite (shot->shutter_angle) ? shot->shutter_angle / 360.0f : 0.0f);
}

/* --- geometry ----------------------------------------------------------------- */

void
_lrg_path_tracer_keep_meshes (LrgPathTracer *self)
{
	if (self->kept == NULL)
		self->kept = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, (GDestroyNotify)_lrg_pt_mesh_unref);
}

/* A name for everything pt_mesh_new() takes over from @mesh. */
gchar *
_lrg_pt_mesh_key (const LrgMeshData *mesh)
{
	g_autoptr(GChecksum) sum = g_checksum_new (G_CHECKSUM_SHA1);
	const gfloat        *(*const parts[]) (const LrgMeshData *, gsize *) = {
		lrg_mesh_data_get_positions, lrg_mesh_data_get_normals, lrg_mesh_data_get_uvs, lrg_mesh_data_get_colors
	};
	const guint32       *idx;
	gsize                n = 0;
	guint                v[2];
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (parts); i++)
	{
		const gfloat *f = parts[i] (mesh, &n);

		if (f == NULL)
			n = 0;
		g_checksum_update (sum, (const guchar *)&n, sizeof n);
		if (n > 0)
			g_checksum_update (sum, (const guchar *)f, (gssize)(n * sizeof (gfloat)));
	}
	idx = lrg_mesh_data_get_indices (mesh, &n);
	g_checksum_update (sum, (const guchar *)&n, sizeof n);
	if (idx != NULL && n > 0)
		g_checksum_update (sum, (const guchar *)idx, (gssize)(n * sizeof (guint32)));
	v[0] = lrg_mesh_data_get_smooth (mesh) ? 1u : 0u;
	v[1] = lrg_mesh_data_get_n_submeshes (mesh);
	g_checksum_update (sum, (const guchar *)v, sizeof v);
	return g_strdup_printf ("data:%s", g_checksum_get_string (sum));
}

/* The same, and which triangles use which slot. */
static gchar *
kept_mesh_key (const LrgMeshData *mesh)
{
	g_autofree gchar *shape = _lrg_pt_mesh_key (mesh);
	GString          *key = g_string_new (shape);
	guint             i;

	for (i = 0; i < lrg_mesh_data_get_n_submeshes (mesh); i++)
	{
		guint slot = 0;
		gsize first = 0;
		gsize count = 0;

		lrg_mesh_data_get_submesh (mesh, i, NULL, &slot, &first, &count);
		g_string_append_printf (key, ":%u,%" G_GSIZE_FORMAT ",%" G_GSIZE_FORMAT, slot, first, count);
	}
	return g_string_free (key, FALSE);
}

guint
lrg_path_tracer_add_mesh (LrgPathTracer     *self,
                          const LrgMeshData *mesh)
{
	g_autofree gchar *key = NULL;
	MeshEntry        *e;
	PtMesh           *m = NULL;

	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), LRG_PATH_TRACER_INVALID_ID);
	g_return_val_if_fail (mesh != NULL, LRG_PATH_TRACER_INVALID_ID);

	if (self->kept != NULL)
	{
		key = kept_mesh_key (mesh);
		m = g_hash_table_lookup (self->kept, key);
		if (m != NULL)
			_lrg_pt_mesh_ref (m);
	}
	if (m == NULL)
		m = pt_mesh_new (mesh);
	if (m == NULL)
		return LRG_PATH_TRACER_INVALID_ID;
	e = g_new0 (MeshEntry, 1);
	e->mesh = m;
	e->key = g_steal_pointer (&key);
	e->materials = g_ptr_array_new_with_free_func (unref_nullable);
	g_ptr_array_add (self->meshes, e);
	return self->meshes->len - 1u;
}

static inline gboolean
is_material (GObject *material)
{
	return material == NULL || LRG_IS_MATERIAL (material) || LRG_IS_MATERIAL3D (material);
}

void
lrg_path_tracer_set_mesh_material (LrgPathTracer *self,
                                   guint          mesh,
                                   guint          slot,
                                   GObject       *material)
{
	MeshEntry *e;

	g_return_if_fail (LRG_IS_PATH_TRACER (self));
	g_return_if_fail (mesh < self->meshes->len);
	g_return_if_fail (slot <= G_MAXUINT16);
	g_return_if_fail (is_material (material));

	e = g_ptr_array_index (self->meshes, mesh);
	while (e->materials->len <= slot)
		g_ptr_array_add (e->materials, NULL);
	g_set_object ((GObject **)&g_ptr_array_index (e->materials, slot), material);
}

static void
matrix_or_identity (const gfloat *m,
                    gfloat       *out)
{
	if (m != NULL)
		memcpy (out, m, 16 * sizeof (gfloat));
	else
		lrg_math3d_identity (out);
}

/* A value that light can be multiplied by: not negative, not broken. */
static inline gfloat
sane (gfloat v)
{
	return isfinite (v) ? MAX (v, 0.0f) : 0.0f;
}

static guint
append_instance (LrgPathTracer *self,
                 guint          mesh,
                 GObject       *material,
                 const gfloat  *matrix,
                 const gfloat  *end_matrix)
{
	Instance in;
	gfloat   inv[16];

	memset (&in, 0, sizeof in);
	in.mesh = mesh;
	matrix_or_identity (matrix, in.m);
	matrix_or_identity (end_matrix != NULL ? end_matrix : matrix, in.end);
	in.moves = memcmp (in.m, in.end, sizeof in.m) != 0;
	if (!_lrg_pt_invert (in.m, inv) || (in.moves && !_lrg_pt_invert (in.end, inv)))
		return LRG_PATH_TRACER_INVALID_ID;
	in.material = material != NULL ? g_object_ref (material) : NULL;
	in.color[0] = in.color[1] = in.color[2] = 1.0f;
	in.visibility = LRG_PATH_TRACER_VISIBLE_ALL;
	in.layer = G_MAXUINT;
	g_array_append_val (self->instances, in);
	return self->instances->len - 1u;
}

guint
lrg_path_tracer_add_instance (LrgPathTracer *self,
                              guint          mesh,
                              GObject       *material,
                              const gfloat  *matrix,
                              const gfloat  *end_matrix)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), LRG_PATH_TRACER_INVALID_ID);
	g_return_val_if_fail (is_material (material), LRG_PATH_TRACER_INVALID_ID);

	if (mesh >= self->meshes->len)
		return LRG_PATH_TRACER_INVALID_ID;
	return append_instance (self, mesh, material, matrix, end_matrix);
}

guint
lrg_path_tracer_add_instances (LrgPathTracer *self,
                               guint          mesh,
                               GObject       *material,
                               const gfloat  *matrices,
                               gsize          n_floats,
                               const gfloat  *colors,
                               gsize          n_colors)
{
	guint added = 0;
	gsize i;

	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), 0);
	g_return_val_if_fail (is_material (material), 0);
	g_return_val_if_fail (matrices != NULL || n_floats == 0, 0);
	g_return_val_if_fail (n_floats % 16u == 0, 0);
	g_return_val_if_fail (colors == NULL || n_colors == n_floats / 16u * 3u, 0);

	if (mesh >= self->meshes->len)
		return 0;
	for (i = 0; i < n_floats / 16u; i++)
	{
		guint id = append_instance (self, mesh, material, matrices + i * 16u, NULL);

		if (id == LRG_PATH_TRACER_INVALID_ID)
			continue;
		if (colors != NULL)
			lrg_path_tracer_set_instance_color (self, id, colors[i * 3u], colors[i * 3u + 1u], colors[i * 3u + 2u]);
		added++;
	}
	return added;
}

guint
lrg_path_tracer_add_instance_set (LrgPathTracer  *self,
                                  LrgInstanceSet *set,
                                  GObject        *material,
                                  const gfloat   *matrix)
{
	const gfloat *matrices;
	const gfloat *colors;
	guint         count;
	guint         added = 0;
	guint         p;

	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), 0);
	g_return_val_if_fail (LRG_IS_INSTANCE_SET (set), 0);
	g_return_val_if_fail (is_material (material), 0);

	count = lrg_instance_set_get_count (set);
	matrices = lrg_instance_set_get_matrices (set, NULL);
	colors = lrg_instance_set_get_colors (set, NULL);
	for (p = 0; p < lrg_instance_set_get_n_prototypes (set); p++)
	{
		g_autoptr(GArray) at = g_array_new (FALSE, FALSE, 16 * sizeof (gfloat));
		g_autoptr(GArray) tint = g_array_new (FALSE, FALSE, 3 * sizeof (gfloat));
		guint             mesh = lrg_path_tracer_add_mesh (self, lrg_instance_set_get_prototype (set, p));
		guint             i;

		if (mesh == LRG_PATH_TRACER_INVALID_ID)
			continue;
		for (i = 0; i < count; i++)
		{
			gfloat m[16];

			if (lrg_instance_set_get_prototype_index (set, i) != p)
				continue;
			memcpy (m, matrices + (gsize)i * 16u, sizeof m);
			if (matrix != NULL)
				lrg_math3d_multiply (matrix, m, m);
			g_array_append_vals (at, m, 1);
			g_array_append_vals (tint, colors + (gsize)i * 4u, 1);
		}
		added += lrg_path_tracer_add_instances (self, mesh, material, (const gfloat *)at->data, (gsize)at->len * 16u,
		                                        (const gfloat *)tint->data, (gsize)tint->len * 3u);
	}
	return added;
}

gboolean
lrg_path_tracer_set_instance_matrix (LrgPathTracer *self,
                                     guint          instance,
                                     const gfloat  *matrix,
                                     const gfloat  *end_matrix)
{
	Instance *in;
	gfloat    inv[16];

	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), FALSE);
	g_return_val_if_fail (matrix != NULL, FALSE);

	if (instance >= self->instances->len || !_lrg_pt_invert (matrix, inv)
	    || (end_matrix != NULL && !_lrg_pt_invert (end_matrix, inv)))
		return FALSE;
	in = &g_array_index (self->instances, Instance, instance);
	memmove (in->m, matrix, sizeof in->m);
	memmove (in->end, end_matrix != NULL ? end_matrix : matrix, sizeof in->end);
	in->moves = memcmp (in->m, in->end, sizeof in->m) != 0;
	return TRUE;
}

void
lrg_path_tracer_set_instance_color (LrgPathTracer *self,
                                    guint          instance,
                                    gfloat         r,
                                    gfloat         g,
                                    gfloat         b)
{
	Instance *in;

	g_return_if_fail (LRG_IS_PATH_TRACER (self));
	g_return_if_fail (instance < self->instances->len);

	in = &g_array_index (self->instances, Instance, instance);
	in->color[0] = sane (r);
	in->color[1] = sane (g);
	in->color[2] = sane (b);
}

void
lrg_path_tracer_set_instance_visibility (LrgPathTracer           *self,
                                         guint                    instance,
                                         LrgPathTracerVisibility  visibility)
{
	g_return_if_fail (LRG_IS_PATH_TRACER (self));
	g_return_if_fail (instance < self->instances->len);

	g_array_index (self->instances, Instance, instance).visibility = (guint)visibility;
}

void
lrg_path_tracer_set_material_image (LrgPathTracer   *self,
                                    LrgMaterial     *material,
                                    LrgMaterialSlot  slot,
                                    GrlImage        *image)
{
	ImageEntry *e = NULL;
	guint       i;

	g_return_if_fail (LRG_IS_PATH_TRACER (self));
	g_return_if_fail (LRG_IS_MATERIAL (material));
	g_return_if_fail (slot < LRG_MATERIAL_N_SLOTS);
	g_return_if_fail (image == NULL || GRL_IS_IMAGE (image));

	for (i = 0; i < self->images->len; i++)
	{
		ImageEntry *c = g_ptr_array_index (self->images, i);

		if (c->material == material)
			e = c;
	}
	if (e == NULL)
	{
		e = g_new0 (ImageEntry, 1);
		e->material = g_object_ref (material);
		g_ptr_array_add (self->images, e);
	}
	pt_texture_unref (e->tex[slot]);
	e->tex[slot] = image != NULL ? pt_texture_new (image) : NULL;
}

/* --- light ---------------------------------------------------------------------- */

gboolean
lrg_path_tracer_add_light (LrgPathTracer        *self,
                           const LrgLight3DDesc *desc,
                           gfloat                radius)
{
	PtLight l;
	gint    k;

	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), FALSE);
	g_return_val_if_fail (desc != NULL, FALSE);

	if (!desc->enabled || !isfinite (radius))
		return FALSE;
	for (k = 0; k < 3; k++)
		if (!isfinite (desc->position[k]) || !isfinite (desc->direction[k]))
			return FALSE;
	if (isnan (desc->range) || !isfinite (desc->inner_angle) || !isfinite (desc->outer_angle))
		return FALSE;
	memset (&l, 0, sizeof l);
	l.kind = desc->kind;
	memcpy (l.pos, desc->position, sizeof l.pos);
	memcpy (l.dir, desc->direction, sizeof l.dir);
	if (normalize3 (l.dir) <= 1e-30f)
	{
		l.dir[0] = l.dir[2] = 0.0f;
		l.dir[1] = -1.0f;
	}
	l.range = desc->range > 0.0f ? desc->range : 10.0f;
	l.inner_deg = desc->inner_angle * 180.0f / BAKE_PI;
	l.outer_deg = desc->outer_angle * 180.0f / BAKE_PI;
	l.radius = radius;
	l.layers = desc->layer_mask;
	for (k = 0; k < 3; k++)
	{
		l.color[k] = CLAMP (desc->color[k], 0.0f, 1.0f) * MAX (desc->intensity, 0.0f);
		l.rad[k] = to_linear (l.color[k]);
	}
	if (!(luminance (l.rad) > 0.0f) || !isfinite (luminance (l.rad)))
		return FALSE;
	g_array_append_val (self->lights, l);
	return TRUE;
}

/* A unit shape for area lights: its surface faces out or along -Y. */
static LrgMeshData *
area_mesh (LrgPathTracerAreaShape shape)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        i;
	guint        j;

	if (shape == LRG_PATH_TRACER_AREA_RECTANGLE)
	{
		lrg_mesh_data_add_vertex (mesh, -0.5f, 0.0f, -0.5f);
		lrg_mesh_data_add_vertex (mesh, 0.5f, 0.0f, -0.5f);
		lrg_mesh_data_add_vertex (mesh, 0.5f, 0.0f, 0.5f);
		lrg_mesh_data_add_vertex (mesh, -0.5f, 0.0f, 0.5f);
		lrg_mesh_data_add_quad (mesh, 0, 1, 2, 3);
	}
	else if (shape == LRG_PATH_TRACER_AREA_DISK)
	{
		lrg_mesh_data_add_vertex (mesh, 0.0f, 0.0f, 0.0f);
		for (i = 0; i < 48; i++)
		{
			gfloat a = 2.0f * BAKE_PI * (gfloat)i / 48.0f;

			lrg_mesh_data_add_vertex (mesh, 0.5f * cosf (a), 0.0f, 0.5f * sinf (a));
		}
		for (i = 0; i < 48; i++)
			lrg_mesh_data_add_triangle (mesh, 0, 1 + i, 1 + (i + 1) % 48);
	}
	else
	{
		for (j = 0; j <= 16; j++)
		{
			for (i = 0; i < 32; i++)
			{
				gfloat a = 2.0f * BAKE_PI * (gfloat)i / 32.0f;
				gfloat t = BAKE_PI * (gfloat)j / 16.0f;

				lrg_mesh_data_add_vertex (mesh, 0.5f * sinf (t) * cosf (a), 0.5f * cosf (t),
				                          0.5f * sinf (t) * sinf (a));
			}
		}
		for (j = 0; j < 16; j++)
		{
			for (i = 0; i < 32; i++)
			{
				guint n = (i + 1) % 32;

				if (j > 0)
					lrg_mesh_data_add_triangle (mesh, j * 32 + i, j * 32 + n, (j + 1) * 32 + i);
				if (j < 15)
					lrg_mesh_data_add_triangle (mesh, j * 32 + n, (j + 1) * 32 + n, (j + 1) * 32 + i);
			}
		}
	}
	lrg_mesh_data_set_smooth (mesh, FALSE);
	return mesh;
}

guint
lrg_path_tracer_add_area_light (LrgPathTracer          *self,
                                LrgPathTracerAreaShape  shape,
                                const gfloat           *matrix,
                                gfloat                  width,
                                gfloat                  depth,
                                const gfloat           *radiance)
{
	g_autoptr(LrgMeshData) mesh = NULL;
	Instance *in;
	gfloat    size[16];
	gfloat    base[16];
	gfloat    m[16];
	guint     mesh_id;
	guint     id;

	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), LRG_PATH_TRACER_INVALID_ID);
	g_return_val_if_fail (radiance != NULL, LRG_PATH_TRACER_INVALID_ID);
	g_return_val_if_fail (shape <= LRG_PATH_TRACER_AREA_SPHERE, LRG_PATH_TRACER_INVALID_ID);

	if (!(width > 0.0f) || !(depth > 0.0f) || !isfinite (radiance[0]) || !isfinite (radiance[1])
	    || !isfinite (radiance[2]))
		return LRG_PATH_TRACER_INVALID_ID;
	matrix_or_identity (matrix, base);
	lrg_math3d_identity (size);
	size[0] = width;
	size[5] = 0.5f * (width + depth);
	size[10] = depth;
	lrg_math3d_multiply (base, size, m);

	mesh = area_mesh (shape);
	mesh_id = lrg_path_tracer_add_mesh (self, mesh);
	id = append_instance (self, mesh_id, NULL, m, NULL);
	if (id == LRG_PATH_TRACER_INVALID_ID)
	{
		g_ptr_array_set_size (self->meshes, (gint)mesh_id);
		return id;
	}
	in = &g_array_index (self->instances, Instance, id);
	in->light = TRUE;
	in->radiance[0] = sane (radiance[0]);
	in->radiance[1] = sane (radiance[1]);
	in->radiance[2] = sane (radiance[2]);
	return id;
}

void
lrg_path_tracer_set_environment (LrgPathTracer  *self,
                                 LrgEnvironment *environment)
{
	g_return_if_fail (LRG_IS_PATH_TRACER (self));
	g_return_if_fail (environment == NULL || LRG_IS_ENVIRONMENT (environment));

	g_set_object (&self->environment, environment);
}

void
lrg_path_tracer_set_sky_color (LrgPathTracer *self,
                               gfloat         r,
                               gfloat         g,
                               gfloat         b)
{
	g_return_if_fail (LRG_IS_PATH_TRACER (self));

	self->sky[0] = sane (r);
	self->sky[1] = sane (g);
	self->sky[2] = sane (b);
}

void
lrg_path_tracer_set_water (LrgPathTracer      *self,
                           LrgPathTracerWater *water)
{
	g_return_if_fail (LRG_IS_PATH_TRACER (self));
	g_return_if_fail (water == NULL || LRG_IS_PATH_TRACER_WATER (water));

	g_set_object (&self->water, water);
}

/* --- counts ------------------------------------------------------------------------- */

guint
lrg_path_tracer_get_n_meshes (LrgPathTracer *self)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), 0);
	return self->meshes->len;
}

guint
lrg_path_tracer_get_n_instances (LrgPathTracer *self)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), 0);
	return self->instances->len;
}

guint64
lrg_path_tracer_get_n_triangles (LrgPathTracer *self)
{
	guint64 n = 0;
	guint   i;

	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), 0);

	for (i = 0; i < self->instances->len; i++)
	{
		const Instance *in = &g_array_index (self->instances, Instance, i);

		n += ((MeshEntry *)g_ptr_array_index (self->meshes, in->mesh))->mesh->n_tris;
	}
	return n;
}

guint
lrg_path_tracer_get_n_lights (LrgPathTracer *self)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), 0);
	return self->lights->len;
}

void
lrg_path_tracer_set_base_dir (LrgPathTracer *self,
                              const gchar   *dir)
{
	g_return_if_fail (LRG_IS_PATH_TRACER (self));
	g_set_str (&self->base_dir, dir);
}

const gchar *
lrg_path_tracer_get_base_dir (LrgPathTracer *self)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), NULL);
	return self->base_dir;
}

/* --- for lrg-path-tracer-world.c ------------------------------------------------------ */

void
_lrg_path_tracer_tag_instance (LrgPathTracer *self,
                               guint          instance,
                               gpointer       source,
                               guint          layer)
{
	Instance *in = &g_array_index (self->instances, Instance, instance);

	in->tag = source;
	in->layer = layer;
}

gboolean
_lrg_path_tracer_end_instance (LrgPathTracer *self,
                               guint          instance,
                               const gfloat  *end_matrix)
{
	Instance *in = &g_array_index (self->instances, Instance, instance);
	gfloat    inv[16];

	if (!_lrg_pt_invert (end_matrix, inv))
		return FALSE;
	memcpy (in->end, end_matrix, sizeof in->end);
	in->moves = memcmp (in->m, in->end, sizeof in->m) != 0;
	return in->moves;
}

gpointer
_lrg_path_tracer_get_tag (LrgPathTracer *self,
                          guint          instance)
{
	return g_array_index (self->instances, Instance, instance).tag;
}

gboolean
_lrg_path_tracer_has_view (LrgPathTracer *self)
{
	return self->has_view;
}

/* ==========================================================================
 * Freezing the scene
 * ========================================================================== */

static void
scene_free (PtScene *s)
{
	guint i;
	guint k;

	if (s == NULL)
		return;
	for (i = 0; i < s->n_mats; i++)
	{
		g_free (s->mats[i].glass_table);
		for (k = 0; k < LRG_MATERIAL_N_SLOTS; k++)
			pt_texture_unref (s->mats[i].tex[k]);
	}
	g_free (s->mats);
	for (i = 0; i < s->n_insts; i++)
		g_free (s->insts[i].motion);
	g_free (s->insts);
	g_free (s->inst_mats);
	g_clear_pointer (&s->meshes, g_ptr_array_unref);
	g_free (s->top);
	g_free (s->top_order);
	g_free (s->lights);
	g_free (s->emitters);
	g_free (s->emit_pick);
	g_free (s->emit_cdf);
	g_free (s->emit_of);
	g_free (s->env);
	g_free (s->env_rows);
	g_free (s->env_marginal);
	g_free (s->env_pdf);
	_lrg_pt_water_unref (s->water);
	g_free (s);
}

/* What freezing materials shares: numbers by object, pixels by name. */
typedef struct
{
	LrgPathTracer *self;
	GArray        *mats;         /* PtMat */
	GHashTable    *by_object;    /* GObject -> index + 1 */
	GHashTable    *textures;     /* name -> PtTexture (owned) */
} Freeze;

/* The pixels of a texture slot, or NULL (a new reference). */
static PtTexture *
freeze_texture (Freeze          *fr,
                LrgMaterial     *material,
                LrgMaterialSlot  slot)
{
	static const gchar * const slot_names[LRG_MATERIAL_N_SLOTS] = {
		"textures.albedo", "textures.normal", "textures.orm", "textures.emission", "textures.height",
		"textures.metallic_gloss"
	};
	LrgMaterial      *m;
	const gchar      *ref;
	g_autofree gchar *name = NULL;
	PtTexture        *t;
	guint             i;

	/* an image given for the material, or for one it inherits from unless
	 * it has its own texture */
	for (m = material; m != NULL; m = lrg_material_get_parent (m))
	{
		for (i = 0; i < fr->self->images->len; i++)
		{
			ImageEntry *e = g_ptr_array_index (fr->self->images, i);

			if (e->material == m && e->tex[slot] != NULL)
			{
				g_atomic_int_inc (&e->tex[slot]->ref_count);
				return e->tex[slot];
			}
		}
		if (lrg_material_is_overridden (m, slot_names[slot]))
			break;
	}

	/* a texture on the GPU: only its owner's window can tell what is in it */
	if (IsWindowReady ())
	{
		GrlTexture *texture = lrg_material_get_texture (material, slot);

		if (texture != NULL && grl_texture_get_handle (texture) != NULL)
		{
			const Texture2D *raw = (const Texture2D *)grl_texture_get_handle (texture);

			name = g_strdup_printf ("gpu:%u", raw->id);
			t = g_hash_table_lookup (fr->textures, name);
			if (t == NULL)
			{
				Image image = LoadImageFromTexture (*raw);

				if (image.data != NULL)
				{
					ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
					t = g_new0 (PtTexture, 1);
					t->ref_count = 1;
					t->w = image.width;
					t->h = image.height;
					t->rgba = g_memdup2 (image.data, (gsize)image.width * (gsize)image.height * 4u);
					UnloadImage (image);
					g_hash_table_insert (fr->textures, g_steal_pointer (&name), t);
				}
			}
			if (t != NULL)
			{
				g_atomic_int_inc (&t->ref_count);
				return t;
			}
			g_clear_pointer (&name, g_free);
		}
	}

	/* a file */
	ref = lrg_material_get_texture_ref (material, slot);
	if (ref == NULL)
		return NULL;
	for (m = material; m != NULL && name == NULL; m = lrg_material_get_parent (m))
		name = lrg_material_resolve_reference (m, ref);
	if (name == NULL)
	{
		g_warning ("LrgPathTracer: texture not found: %s", ref);
		return NULL;
	}
	t = g_hash_table_lookup (fr->textures, name);
	if (t == NULL)
	{
		g_autoptr(GrlImage) image = grl_image_new_from_file (name);

		t = image != NULL ? pt_texture_new (image) : NULL;
		if (t == NULL)
		{
			g_warning ("LrgPathTracer: cannot read texture %s", name);
			return NULL;
		}
		g_hash_table_insert (fr->textures, g_steal_pointer (&name), t);
	}
	g_atomic_int_inc (&t->ref_count);
	return t;
}

static void
mat_init (PtMat *m)
{
	memset (m, 0, sizeof *m);
	m->base[0] = m->base[1] = m->base[2] = 1.0f;
	m->alpha = 1.0f;
	m->cutoff = 0.5f;
	m->roughness = LRG_MATERIAL_DEFAULT_ROUGHNESS;
	m->normal_scale = 1.0f;
	m->ior = LRG_MATERIAL_DEFAULT_IOR;
	m->translucency_color[0] = m->translucency_color[1] = m->translucency_color[2] = 1.0f;
	m->clearcoat_roughness = LRG_MATERIAL_DEFAULT_CLEARCOAT_ROUGHNESS;
	m->sheen_roughness = LRG_MATERIAL_DEFAULT_SHEEN_ROUGHNESS;
}

static void
mat_from_material (Freeze      *fr,
                   LrgMaterial *src,
                   PtMat       *m)
{
	gfloat c[4];
	gfloat f;
	gint   k;

	lrg_material_get_base_color (src, c);
	for (k = 0; k < 3; k++)
		m->base[k] = to_linear (c[k]);
	m->alpha = c[3];
	switch (lrg_material_get_blend_mode (src))
	{
	case LRG_MATERIAL_BLEND_CUTOUT:
		m->alpha_mode = PT_ALPHA_CUTOUT;
		break;
	case LRG_MATERIAL_BLEND_ALPHA:
	case LRG_MATERIAL_BLEND_ADDITIVE:
	case LRG_MATERIAL_BLEND_MULTIPLY:
		m->alpha_mode = PT_ALPHA_BLEND;
		break;
	case LRG_MATERIAL_BLEND_OPAQUE:
	default:
		m->alpha_mode = PT_ALPHA_NONE;
		break;
	}
	m->cutoff = lrg_material_get_alpha_cutoff (src);
	m->metallic = lrg_material_get_metallic (src);
	m->roughness = lrg_material_get_roughness (src);
	m->normal_scale = lrg_material_get_normal_scale (src);
	lrg_material_get_emission_color (src, c);
	f = lrg_material_get_emission_strength (src);
	for (k = 0; k < 3; k++)
		m->emission[k] = to_linear (c[k] * f);
	m->ior = lrg_material_get_ior (src);
	m->transmission = lrg_material_get_transmission (src);
	m->thin = lrg_material_get_thin_walled (src);
	lrg_material_get_attenuation_color (src, c);
	f = lrg_material_get_attenuation_distance (src);
	for (k = 0; k < 3 && f > 0.0f; k++)
		m->sigma[k] = -logf (CLAMP (to_linear (c[k]), 1e-4f, 1.0f)) / f;
	m->translucency = lrg_material_get_translucency (src);
	lrg_material_get_translucency_color (src, c);
	for (k = 0; k < 3; k++)
		m->translucency_color[k] = to_linear (c[k]);
	m->clearcoat = lrg_material_get_clearcoat (src);
	m->clearcoat_roughness = lrg_material_get_clearcoat_roughness (src);
	f = lrg_material_get_sheen (src);
	lrg_material_get_sheen_color (src, c);
	for (k = 0; k < 3; k++)
		m->sheen[k] = to_linear (c[k]) * f;
	m->sheen_roughness = lrg_material_get_sheen_roughness (src);
	m->unlit = lrg_material_get_shading_model (src) == LRG_SHADING_MODEL_UNLIT;
	m->two_sided = lrg_material_get_cull_mode (src) == LRG_MATERIAL_CULL_NONE;
	m->cull_front = lrg_material_get_cull_mode (src) == LRG_MATERIAL_CULL_FRONT;
	for (k = 0; k < LRG_MATERIAL_N_SLOTS; k++)
	{
		if (k != LRG_MATERIAL_SLOT_HEIGHT)
			m->tex[k] = freeze_texture (fr, src, (LrgMaterialSlot)k);
	}
	if (m->transmission > 0.0f && !m->thin
	    && (m->roughness > 0.0f || m->tex[LRG_MATERIAL_SLOT_METALLIC_GLOSS] != NULL))
		m->glass_table = _lrg_pt_glass_table (m->ior);
}

static void
mat_from_material3d (LrgMaterial3D *src,
                     PtMat         *m)
{
	gfloat c[4];
	gfloat f = lrg_material3d_get_emission_strength (src);
	gint   k;

	lrg_material3d_get_color (src, &c[0], &c[1], &c[2], &c[3]);
	for (k = 0; k < 3; k++)
		m->base[k] = to_linear (c[k]);
	m->alpha = c[3];
	m->alpha_mode = c[3] < 1.0f ? PT_ALPHA_BLEND : PT_ALPHA_NONE;
	m->metallic = CLAMP (lrg_material3d_get_metallic (src), 0.0f, 1.0f);
	m->roughness = CLAMP (lrg_material3d_get_roughness (src), 0.0f, 1.0f);
	lrg_material3d_get_emission_color (src, &c[0], &c[1], &c[2], &c[3]);
	for (k = 0; k < 3; k++)
		m->emission[k] = to_linear (c[k] * f);
}

/* The number of a material (NULL = a plain white one). */
static guint
freeze_material (Freeze  *fr,
                 GObject *material)
{
	gpointer known = g_hash_table_lookup (fr->by_object, material);
	PtMat    m;

	if (known != NULL)
		return GPOINTER_TO_UINT (known) - 1u;
	mat_init (&m);
	if (material != NULL && LRG_IS_MATERIAL (material))
		mat_from_material (fr, LRG_MATERIAL (material), &m);
	else if (material != NULL && LRG_IS_MATERIAL3D (material))
		mat_from_material3d (LRG_MATERIAL3D (material), &m);
	g_array_append_val (fr->mats, m);
	g_hash_table_insert (fr->by_object, material, GUINT_TO_POINTER (fr->mats->len));
	return fr->mats->len - 1u;
}

/* What rays must watch out for on an instance. */
static guint
instance_flags (const PtScene *s,
                const PtInst  *in)
{
	guint flags = 0;
	guint i;

	for (i = 0; i < in->n_mats; i++)
	{
		const PtMat *m = &s->mats[s->inst_mats[in->mats + i]];

		if (m->alpha_mode != PT_ALPHA_NONE
		    && (m->alpha < 1.0f || m->tex[LRG_MATERIAL_SLOT_ALBEDO] != NULL || in->mesh->col != NULL))
			flags |= PT_INST_FILTER;
		if (s->v.backface_culling && !m->two_sided)
			flags |= PT_INST_FILTER;
		if (m->transmission > 0.0f && !s->v.caustics)
			flags |= PT_INST_CLEAR;
		if (luminance (m->emission) > 0.0f && !m->unlit)
			flags |= PT_INST_EMISSIVE;
	}
	return flags;
}

/* The moving transform between two matrices. */
static PtMotion *
motion_new (const gfloat *a,
            const gfloat *b)
{
	PtMotion *mo = g_new0 (PtMotion, 1);
	gfloat    back[16];
	gfloat    big = 0.0f;
	gfloat    err = 0.0f;
	gint      k;

	memcpy (mo->ma, a, sizeof mo->ma);
	memcpy (mo->mb, b, sizeof mo->mb);
	mo->rigid = lrg_math3d_decompose_quat (a, mo->ta, mo->qa, mo->sa)
	            && lrg_math3d_decompose_quat (b, mo->tb, mo->qb, mo->sb);
	/* a sheared matrix does not survive the round trip */
	if (mo->rigid)
	{
		lrg_math3d_compose_quat (mo->ta, mo->qa, mo->sa, back);
		for (k = 0; k < 12; k++)
		{
			big = MAX (big, fabsf (a[k]));
			err = MAX (err, fabsf (a[k] - back[k]));
		}
		lrg_math3d_compose_quat (mo->tb, mo->qb, mo->sb, back);
		for (k = 0; k < 12; k++)
		{
			big = MAX (big, fabsf (b[k]));
			err = MAX (err, fabsf (b[k] - back[k]));
		}
		mo->rigid = err <= big * 1e-3f;
	}
	return mo;
}

static void
freeze_instances (Freeze  *fr,
                  PtScene *s)
{
	LrgPathTracer        *self = fr->self;
	g_autoptr(GArray)     slots = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(GArray)     light_mats = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autofree guint     *mesh_first = g_new (guint, MAX (self->meshes->len, 1u));
	guint                 i;
	guint                 n = 0;

	/* every mesh's own materials, by slot */
	s->meshes = g_ptr_array_new_with_free_func ((GDestroyNotify)_lrg_pt_mesh_unref);
	for (i = 0; i < self->meshes->len; i++)
	{
		MeshEntry *e = g_ptr_array_index (self->meshes, i);
		GObject   *first = e->materials->len > 0 ? g_ptr_array_index (e->materials, 0) : NULL;
		guint      k;

		g_ptr_array_add (s->meshes, _lrg_pt_mesh_ref (e->mesh));
		mesh_first[i] = slots->len;
		for (k = 0; k < e->mesh->n_slots; k++)
		{
			GObject *mat = k < e->materials->len ? g_ptr_array_index (e->materials, k) : NULL;
			guint    id = freeze_material (fr, mat != NULL ? mat : first);

			g_array_append_val (slots, id);
		}
	}

	s->insts = g_new0 (PtInst, MAX (self->instances->len, 1u));
	for (i = 0; i < self->instances->len; i++)
	{
		const Instance *src = &g_array_index (self->instances, Instance, i);
		PtInst         *in = &s->insts[n];
		gint            k;

		if (src->visibility == 0)
			continue;
		if (src->layer != G_MAXUINT && (s->view[0].cull_mask & LRG_RENDER_LAYERS_BIT (src->layer)) == 0)
			continue;
		in->mesh = g_ptr_array_index (s->meshes, src->mesh);
		memcpy (in->m, src->m, sizeof in->m);
		(void)_lrg_pt_invert (in->m, in->inv);
		if (src->moves && s->shutter[1] > 0.0f)
			in->motion = motion_new (src->m, src->end);
		for (k = 0; k < 3; k++)
		{
			in->scale = MAX (in->scale, sqrtf (dot3 (src->m + k * 4, src->m + k * 4)));
			in->scale = MAX (in->scale, sqrtf (dot3 (src->end + k * 4, src->end + k * 4)));
		}
		memcpy (in->color, src->color, sizeof in->color);
		in->visibility = src->visibility;
		in->layer_bit = src->layer != G_MAXUINT ? LRG_RENDER_LAYERS_BIT (src->layer) : G_MAXUINT32;
		in->n_mats = 1;
		if (src->light)
		{
			PtMat m;
			guint id = fr->mats->len;

			mat_init (&m);
			m.base[0] = m.base[1] = m.base[2] = 0.0f;
			m.roughness = 1.0f;
			memcpy (m.emission, src->radiance, sizeof m.emission);
			g_array_append_val (fr->mats, m);
			in->mats = slots->len;
			g_array_append_val (slots, id);
		}
		else if (src->material != NULL)
		{
			guint id = freeze_material (fr, src->material);

			/* one entry per material is enough */
			for (k = (gint)light_mats->len - 1; k >= 0; k--)
			{
				if (g_array_index (slots, guint, g_array_index (light_mats, guint, k)) == id)
					break;
			}
			if (k >= 0)
				in->mats = g_array_index (light_mats, guint, k);
			else
			{
				in->mats = slots->len;
				g_array_append_val (light_mats, in->mats);
				g_array_append_val (slots, id);
			}
		}
		else
		{
			in->mats = mesh_first[src->mesh];
			in->n_mats = in->mesh->n_slots;
		}
		n++;
	}
	s->n_insts = n;
	s->n_mats = fr->mats->len;
	s->mats = (PtMat *)(gpointer)g_array_free (g_steal_pointer (&fr->mats), FALSE);
	s->inst_mats = (guint *)(gpointer)g_array_free (g_steal_pointer (&slots), FALSE);
	for (i = 0; i < s->n_insts; i++)
		s->insts[i].flags = instance_flags (s, &s->insts[i]);
}

static void
freeze_sky (LrgPathTracer *self,
            PtScene       *s)
{
	guint x;
	guint y;

	if (self->environment != NULL)
	{
		guint w = s->v.environment_size;

		if (w == 0)
		{
			w = 1024;
			if (lrg_environment_get_sky_source (self->environment) == LRG_ENVIRONMENT_SKY_EQUIRECT
			    && lrg_environment_get_equirect (self->environment) != NULL)
				w = CLAMP (lrg_hdr_image_get_width (lrg_environment_get_equirect (self->environment)), 1024u, 4096u);
		}
		w = MAX (w, 16u);
		s->env_w = w;
		s->env_h = w / 2u;
		s->env = g_new (gfloat, (gsize)s->env_w * s->env_h * 3u);
		for (y = 0; y < s->env_h; y++)
		{
			gfloat theta = ((gfloat)y + 0.5f) / (gfloat)s->env_h * BAKE_PI;

			for (x = 0; x < s->env_w; x++)
			{
				gfloat  phi = (((gfloat)x + 0.5f) / (gfloat)s->env_w - 0.5f) * 2.0f * BAKE_PI;
				gfloat *c = s->env + ((gsize)y * s->env_w + x) * 3u;
				gfloat  d[3];
				gint    k;

				d[0] = sinf (theta) * cosf (phi);
				d[1] = cosf (theta);
				d[2] = sinf (theta) * sinf (phi);
				lrg_environment_sample_sky (self->environment, d, c);
				for (k = 0; k < 3; k++)
					c[k] = isfinite (c[k]) ? MAX (c[k], 0.0f) : 0.0f;
			}
		}
		return;
	}
	if (luminance (self->sky) > 0.0f)
	{
		s->env_w = 64;
		s->env_h = 32;
		s->env = g_new (gfloat, (gsize)s->env_w * s->env_h * 3u);
		for (y = 0; y < s->env_w * s->env_h; y++)
			memcpy (s->env + (gsize)y * 3u, self->sky, sizeof self->sky);
	}
}

/* Copies everything a render reads (calling thread). */
static PtScene *
scene_freeze (LrgPathTracer *self)
{
	PtScene *s = g_new0 (PtScene, 1);
	Freeze   fr;
	guint    i;

	s->v = self->settings->v;
	if (s->v.threads == 0)
		s->v.threads = MAX ((guint)g_get_num_processors (), 1u);
	memcpy (s->view, self->view, sizeof s->view);
	s->view_moves = self->view_moves && self->shutter[1] > 0.0f;
	s->lens_radius = lrg_path_tracer_get_lens_radius (self);
	s->focus = self->focus;
	s->squeeze = self->squeeze;
	s->blades = self->blades;
	s->blade_rotation = self->blade_rotation * BAKE_PI / 180.0f;
	memcpy (s->shutter, self->shutter, sizeof s->shutter);

	fr.self = self;
	fr.mats = g_array_new (FALSE, FALSE, sizeof (PtMat));
	fr.by_object = g_hash_table_new (NULL, NULL);
	fr.textures = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, pt_texture_unref);
	freeze_instances (&fr, s);
	g_hash_table_unref (fr.by_object);
	g_hash_table_unref (fr.textures);

	s->n_lights = self->lights->len;
	s->lights = g_memdup2 (self->lights->data, MAX (self->lights->len, 1u) * sizeof (PtLight));
	for (i = 0; i < s->n_lights; i++)
	{
		PtLight *l = &s->lights[i];

		if (l->kind == LRG_LIGHT3D_DIRECTIONAL)
		{
			gdouble a;

			if (l->radius < 0.0f)
				l->radius = s->v.sun_angle;
			l->radius = MIN (l->radius, 45.0f);
			a = (gdouble)l->radius * G_PI / 180.0;
			l->sun_cos = (gfloat)cos (a);
			l->sun_sin2 = (gfloat)(sin (a) * sin (a));
		}
		else if (l->radius < 0.0f)
			l->radius = s->v.light_radius;
	}
	freeze_sky (self, s);
	if (self->water != NULL)
		s->water = _lrg_pt_water_ref (_lrg_pt_water_get (self->water));
	return s;
}

/* ==========================================================================
 * Work on several threads
 * ========================================================================== */

typedef struct
{
	gint       next;
	guint      n;
	PtWorkFunc func;
	gpointer   data;
} Parallel;

static gpointer
parallel_worker (gpointer data)
{
	Parallel *p = data;

	for (;;)
	{
		guint i = (guint)g_atomic_int_add (&p->next, 1);

		if (i >= p->n)
			return NULL;
		p->func (i, p->data);
	}
}

void
_lrg_pt_parallel (guint      n,
                  guint      threads,
                  PtWorkFunc func,
                  gpointer   data)
{
	g_autofree GThread **pool = NULL;
	Parallel             p;
	guint                i;

	p.next = 0;
	p.n = n;
	p.func = func;
	p.data = data;
	threads = MIN (threads, n);
	pool = g_new0 (GThread *, MAX (threads, 1u));
	for (i = 1; i < threads; i++)
		pool[i] = g_thread_try_new ("lrg-path-tracer", parallel_worker, &p, NULL);
	parallel_worker (&p);
	for (i = 1; i < threads; i++)
		if (pool[i] != NULL)
			g_thread_join (pool[i]);
}

/* ==========================================================================
 * A render
 * ========================================================================== */

/* The sums of a pixel. */
typedef struct
{
	gdouble c[3];
	gdouble l2;                 /* squared luminance */
	gfloat  alpha;
	gfloat  albedo[3];
	gfloat  normal[3];
	gfloat  depth;
	guint   n_depth;
	guint   n_typical;          /* samples in albedo and normal */
	guint   n;
} Pixel;

typedef struct
{
	LrgPathTracer *tracer;
	GMainContext  *context;
	gboolean       sync;
	guint          serial;
	GCancellable  *cancellable;
	PtScene       *scene;
	Pixel         *pixels;
	guint          tiles_x;
	guint          tiles_y;
	gint64         start;
	gint64         deadline;     /* 0 = none */

	/* the pass under way */
	guint          first;
	guint          count;
	gint           next_tile;
	gint           tiles_done;
	guint          workers;
	GMutex         lock;
	GCond          cond;

	/* results */
	guint          samples;
	gdouble        seconds;
	LrgHdrCanvas  *canvas[LRG_PATH_TRACER_OUTPUT_DEPTH + 1];
} Job;

static void
job_free (gpointer data)
{
	Job  *job = data;
	guint i;

	g_object_unref (job->tracer);
	g_main_context_unref (job->context);
	g_object_unref (job->cancellable);
	scene_free (job->scene);
	g_free (job->pixels);
	for (i = 0; i < G_N_ELEMENTS (job->canvas); i++)
		g_clear_object (&job->canvas[i]);
	g_mutex_clear (&job->lock);
	g_cond_clear (&job->cond);
	g_free (job);
}

static Job *
job_new (LrgPathTracer *self,
         GCancellable  *cancellable,
         gboolean       sync)
{
	Job *job = g_new0 (Job, 1);

	job->tracer = g_object_ref (self);
	job->context = g_main_context_ref_thread_default ();
	job->sync = sync;
	job->serial = ++self->serial;
	job->cancellable = cancellable != NULL ? g_object_ref (cancellable) : g_cancellable_new ();
	job->start = g_get_monotonic_time ();
	job->scene = scene_freeze (self);
	g_mutex_init (&job->lock);
	g_cond_init (&job->cond);
	self->last_fraction = 0.0;
	return job;
}

/* --- progress ------------------------------------------------------------- */

typedef struct
{
	LrgPathTracer *tracer;
	guint          serial;
	gdouble        fraction;
	guint          samples;
	LrgHdrCanvas  *canvas;      /* nullable: a new picture */
} Progress;

static gboolean
progress_emit (gpointer data)
{
	Progress      *m = data;
	LrgPathTracer *self = m->tracer;

	/* late news of an older render, or of one that has ended */
	if (m->serial != self->serial || !self->running)
		return G_SOURCE_REMOVE;
	if (m->canvas != NULL)
		g_set_object (&self->canvas[LRG_PATH_TRACER_OUTPUT_COLOR], m->canvas);
	self->last_fraction = MAX (self->last_fraction, m->fraction);
	g_signal_emit (self, signals[SIGNAL_PROGRESS], 0, self->last_fraction, m->samples);
	return G_SOURCE_REMOVE;
}

static void
progress_free (gpointer data)
{
	Progress *m = data;

	g_object_unref (m->tracer);
	g_clear_object (&m->canvas);
	g_free (m);
}

static void
report (Job          *job,
        gdouble       fraction,
        LrgHdrCanvas *canvas)
{
	Progress *m = g_new0 (Progress, 1);

	m->tracer = g_object_ref (job->tracer);
	m->serial = job->serial;
	m->fraction = CLAMP (fraction, 0.0, 0.999);
	m->samples = job->samples;
	m->canvas = canvas != NULL ? g_object_ref (canvas) : NULL;
	if (job->sync)
	{
		progress_emit (m);
		progress_free (m);
	}
	else
	{
		/* not g_main_context_invoke(): it would run the handlers in this
		 * thread whenever the caller's loop happens to be idle */
		GSource *source = g_idle_source_new ();

		g_source_set_priority (source, G_PRIORITY_DEFAULT);
		g_source_set_callback (source, progress_emit, m, progress_free);
		g_source_attach (source, job->context);
		g_source_unref (source);
	}
}

/* --- passes ------------------------------------------------------------------ */

static void
render_tile (Job  *job,
             guint tile)
{
	const PtScene *s = job->scene;
	guint          size = s->v.tile_size;
	guint          x0 = tile % job->tiles_x * size;
	guint          y0 = tile / job->tiles_x * size;
	guint          x1 = MIN (x0 + size, s->v.width);
	guint          y1 = MIN (y0 + size, s->v.height);
	guint          x;
	guint          y;
	guint          i;
	gint           k;

	for (y = y0; y < y1; y++)
	{
		if (g_cancellable_is_cancelled (job->cancellable))
			return;
		for (x = x0; x < x1; x++)
		{
			Pixel *p = &job->pixels[(gsize)y * s->v.width + x];

			for (i = 0; i < job->count; i++)
			{
				PtAux  aux;
				gfloat c[3];
				gfloat l;

				_lrg_pt_sample (s, x, y, job->first + i, c, &aux);
				l = luminance (c);
				for (k = 0; k < 3; k++)
				{
					p->c[k] += (gdouble)c[k];
					if (aux.typical)
					{
						p->albedo[k] += aux.albedo[k];
						p->normal[k] += aux.normal[k];
					}
				}
				p->n_typical += aux.typical ? 1u : 0u;
				p->l2 += (gdouble)l * (gdouble)l;
				p->alpha += aux.alpha;
				if (aux.depth > 0.0f)
				{
					p->depth += aux.depth;
					p->n_depth++;
				}
			}
			p->n += job->count;
		}
	}
}

static gpointer
pass_worker (gpointer data)
{
	Job *job = data;
	gint n = (gint)(job->tiles_x * job->tiles_y);

	while (!g_cancellable_is_cancelled (job->cancellable))
	{
		gint tile;

		/* the first pass always ends: a picture without holes */
		if (job->deadline > 0 && job->first > 0 && g_get_monotonic_time () >= job->deadline)
			break;
		tile = g_atomic_int_add (&job->next_tile, 1);
		if (tile >= n)
			break;
		render_tile (job, (guint)tile);
		g_atomic_int_inc (&job->tiles_done);
	}
	g_mutex_lock (&job->lock);
	job->workers--;
	g_cond_signal (&job->cond);
	g_mutex_unlock (&job->lock);
	return NULL;
}

static gdouble
job_fraction (Job *job)
{
	const PtScene *s = job->scene;
	gdouble tiles = (gdouble)g_atomic_int_get (&job->tiles_done) / (gdouble)(job->tiles_x * job->tiles_y);
	gdouble f = ((gdouble)job->first + tiles * (gdouble)job->count) / (gdouble)s->v.samples;

	if (job->deadline > 0)
		f = MAX (f, (gdouble)(g_get_monotonic_time () - job->start) / (gdouble)(job->deadline - job->start));
	return f;
}

static gboolean
run_pass (Job     *job,
          GError **error)
{
	guint                threads = MIN (job->scene->v.threads, job->tiles_x * job->tiles_y);
	g_autofree GThread **pool = g_new0 (GThread *, threads);
	gboolean             started = FALSE;
	guint                i;

	job->next_tile = 0;
	job->tiles_done = 0;
	job->workers = threads;
	for (i = 0; i < threads; i++)
	{
		pool[i] = g_thread_try_new ("lrg-path-tracer", pass_worker, job, started ? NULL : error);
		if (pool[i] == NULL)
		{
			g_mutex_lock (&job->lock);
			job->workers--;
			g_mutex_unlock (&job->lock);
		}
		else if (!started)
		{
			started = TRUE;
			if (error != NULL)
				g_clear_error (error);
		}
	}
	if (!started)
		return FALSE;

	g_mutex_lock (&job->lock);
	while (job->workers > 0)
	{
		gint64 until = g_get_monotonic_time () + 100 * G_TIME_SPAN_MILLISECOND;

		if (!g_cond_wait_until (&job->cond, &job->lock, until))
		{
			g_mutex_unlock (&job->lock);
			report (job, job_fraction (job), NULL);
			g_mutex_lock (&job->lock);
		}
	}
	g_mutex_unlock (&job->lock);
	for (i = 0; i < threads; i++)
		if (pool[i] != NULL)
			g_thread_join (pool[i]);
	return TRUE;
}

/* The picture so far. */
static LrgHdrCanvas *
canvas_from_pixels (const Job *job)
{
	guint         w = job->scene->v.width;
	guint         h = job->scene->v.height;
	LrgHdrCanvas *canvas = lrg_hdr_canvas_new (w, h);
	gfloat       *out = lrg_hdr_canvas_get_data (canvas, NULL);
	gsize         i;
	gint          k;

	for (i = 0; i < (gsize)w * h; i++)
	{
		const Pixel *p = &job->pixels[i];
		gdouble      s = p->n > 0 ? 1.0 / (gdouble)p->n : 0.0;

		for (k = 0; k < 3; k++)
			out[i * 4u + (gsize)k] = (gfloat)(p->c[k] * s);
		out[i * 4u + 3u] = (gfloat)MIN ((gdouble)p->alpha * s, 1.0);
	}
	return canvas;
}

static void
finish_outputs (Job *job)
{
	const PtScene     *s = job->scene;
	guint              w = s->v.width;
	guint              h = s->v.height;
	gsize              n = (gsize)w * h;
	g_autofree gfloat *rgb = NULL;
	g_autofree gfloat *var = NULL;
	g_autofree gfloat *albedo = g_new (gfloat, n * 3u);
	g_autofree gfloat *normal = g_new (gfloat, n * 3u);
	g_autofree gfloat *depth = g_new (gfloat, n);
	gfloat            *out[3];
	gsize              i;
	gint               k;

	job->canvas[LRG_PATH_TRACER_OUTPUT_RAW] = canvas_from_pixels (job);
	for (k = 0; k < 3; k++)
	{
		job->canvas[LRG_PATH_TRACER_OUTPUT_ALBEDO + k] = lrg_hdr_canvas_new (w, h);
		out[k] = lrg_hdr_canvas_get_data (job->canvas[LRG_PATH_TRACER_OUTPUT_ALBEDO + k], NULL);
	}
	for (i = 0; i < n; i++)
	{
		const Pixel *p = &job->pixels[i];
		gfloat       q = p->n_typical > 0 ? 1.0f / (gfloat)p->n_typical : 0.0f;

		depth[i] = p->n_depth > 0 ? p->depth / (gfloat)p->n_depth : 0.0f;
		for (k = 0; k < 3; k++)
		{
			albedo[i * 3u + (gsize)k] = p->n_typical > 0 ? p->albedo[k] * q : 1.0f;
			normal[i * 3u + (gsize)k] = p->normal[k] * q;
			out[0][i * 4u + (gsize)k] = albedo[i * 3u + (gsize)k];
			out[1][i * 4u + (gsize)k] = normal[i * 3u + (gsize)k];
			out[2][i * 4u + (gsize)k] = depth[i];
		}
		for (k = 0; k < 3; k++)
			out[k][i * 4u + 3u] = 1.0f;
	}

	if (!s->v.denoise || s->v.denoise_strength <= 0.0f)
	{
		job->canvas[LRG_PATH_TRACER_OUTPUT_COLOR] = g_object_ref (job->canvas[LRG_PATH_TRACER_OUTPUT_RAW]);
		return;
	}
	rgb = g_new (gfloat, n * 3u);
	var = g_new (gfloat, n);
	for (i = 0; i < n; i++)
	{
		const Pixel *p = &job->pixels[i];
		gdouble      q = p->n > 0 ? 1.0 / (gdouble)p->n : 0.0;
		gdouble      mean;

		for (k = 0; k < 3; k++)
			rgb[i * 3u + (gsize)k] = (gfloat)(p->c[k] * q);
		mean = (gdouble)luminance (rgb + i * 3u);
		/* of the mean; one sample says nothing about its spread */
		if (p->n > 1)
			var[i] = (gfloat)(MAX (p->l2 * q - mean * mean, 0.0) / (gdouble)(p->n - 1u));
		else
			var[i] = (gfloat)(mean * mean);
	}
	_lrg_pt_denoise (rgb, var, albedo, normal, depth, w, h, s->v.denoise_strength, s->v.threads);
	job->canvas[LRG_PATH_TRACER_OUTPUT_COLOR] = lrg_hdr_canvas_new (w, h);
	out[0] = lrg_hdr_canvas_get_data (job->canvas[LRG_PATH_TRACER_OUTPUT_COLOR], NULL);
	for (i = 0; i < n; i++)
	{
		const Pixel *p = &job->pixels[i];

		for (k = 0; k < 3; k++)
			out[0][i * 4u + (gsize)k] = rgb[i * 3u + (gsize)k];
		out[0][i * 4u + 3u] = p->n > 0 ? MIN (p->alpha / (gfloat)p->n, 1.0f) : 0.0f;
	}
}

static void
build_mesh (guint    index,
            gpointer data)
{
	PtMesh *m = g_ptr_array_index ((GPtrArray *)data, index);
	gsize   n_floats = 0;
	gsize   n_indices = 0;

	if (m->bvh != NULL)
		return;
	(void)lrg_mesh_data_get_positions (m->data, &n_floats);
	(void)lrg_mesh_data_get_indices (m->data, &n_indices);
	m->bvh = lrg_bake_bvh_new ();
	(void)lrg_bake_bvh_build (m->bvh, m->pos, n_floats, m->idx, n_indices);
}

/* The whole render; on failure what was drawn so far is still there. */
static gboolean
run_job (Job     *job,
         GError **error)
{
	PtScene *s = job->scene;
	gsize    n = (gsize)s->v.width * s->v.height;
	guint    pass = 0;
	gsize    i;
	gint64   shown = 0;

	if (s->v.time_limit > 0.0f)
		job->deadline = job->start + (gint64)((gdouble)s->v.time_limit * G_TIME_SPAN_SECOND);
	_lrg_pt_tables_init ();
	_lrg_pt_parallel (s->meshes->len, s->v.threads, build_mesh, s->meshes);
	_lrg_pt_scene_prepare (s);

	job->pixels = g_try_new0 (Pixel, n);
	if (job->pixels == NULL)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Not enough memory for a picture of %u x %u",
		             s->v.width, s->v.height);
		return FALSE;
	}
	job->tiles_x = (s->v.width + s->v.tile_size - 1u) / s->v.tile_size;
	job->tiles_y = (s->v.height + s->v.tile_size - 1u) / s->v.tile_size;

	/* passes of 1, 1, 2, 4, 8, 16, 16, ... samples */
	while (job->first < s->v.samples && !g_cancellable_is_cancelled (job->cancellable))
	{
		guint least = G_MAXUINT;

		job->count = MIN (pass == 0 ? 1u : 1u << MIN (pass - 1u, 4u), s->v.samples - job->first);
		if (!run_pass (job, error))
			return FALSE;
		for (i = 0; i < n; i++)
			least = MIN (least, job->pixels[i].n);
		job->samples = least;
		job->first += job->count;
		job->count = 0;
		pass++;
		if (job->deadline > 0 && g_get_monotonic_time () >= job->deadline)
			break;

		/* a new picture at most twice a second */
		if (job->first < s->v.samples && g_get_monotonic_time () - shown > G_TIME_SPAN_SECOND / 2)
		{
			g_autoptr(LrgHdrCanvas) canvas = canvas_from_pixels (job);

			report (job, job_fraction (job), canvas);
			shown = g_get_monotonic_time ();
		}
	}
	finish_outputs (job);
	job->seconds = (gdouble)(g_get_monotonic_time () - job->start) / (gdouble)G_TIME_SPAN_SECOND;
	return !g_cancellable_set_error_if_cancelled (job->cancellable, error);
}

/* --- public ------------------------------------------------------------------- */

static void
set_running (LrgPathTracer *self,
             gboolean       running)
{
	if (self->running == running)
		return;
	self->running = running;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_RUNNING]);
}

/* Hands a job's pictures over (calling thread). */
static void
install_results (LrgPathTracer *self,
                 Job           *job,
                 gboolean       done)
{
	guint i;

	if (job->canvas[LRG_PATH_TRACER_OUTPUT_COLOR] == NULL)
		return;
	for (i = 0; i < G_N_ELEMENTS (self->canvas); i++)
	{
		g_clear_object (&self->canvas[i]);
		self->canvas[i] = g_steal_pointer (&job->canvas[i]);
	}
	self->samples_done = job->samples;
	self->render_time = job->seconds;
	if (done)
		g_signal_emit (self, signals[SIGNAL_PROGRESS], 0, 1.0, job->samples);
}

/* Whether a render can begin. */
static gboolean
check_ready (LrgPathTracer  *self,
             GError        **error)
{
	if (self->running)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_PENDING, "A render is already running");
		return FALSE;
	}
	if (!self->has_view)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		                     "The path tracer has no camera");
		return FALSE;
	}
	return TRUE;
}

gboolean
lrg_path_tracer_render (LrgPathTracer  *self,
                        GCancellable   *cancellable,
                        GError        **error)
{
	Job     *job;
	gboolean ok;

	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!check_ready (self, error))
		return FALSE;
	set_running (self, TRUE);
	job = job_new (self, cancellable, TRUE);
	ok = run_job (job, error);
	install_results (self, job, ok);
	job_free (job);
	set_running (self, FALSE);
	return ok;
}

static void
render_thread (GTask        *task,
               gpointer      source,
               gpointer      task_data,
               GCancellable *cancellable)
{
	GError *error = NULL;

	if (run_job (task_data, &error))
		g_task_return_boolean (task, TRUE);
	else
		g_task_return_error (task, error);
}

static void
render_done (GObject      *source,
             GAsyncResult *result,
             gpointer      user_data)
{
	LrgPathTracer *self = LRG_PATH_TRACER (source);
	GTask         *outer = user_data;
	GError        *error = NULL;
	gboolean       ok = g_task_propagate_boolean (G_TASK (result), &error);

	install_results (self, g_task_get_task_data (G_TASK (result)), ok);
	set_running (self, FALSE);
	if (ok)
		g_task_return_boolean (outer, TRUE);
	else
		g_task_return_error (outer, error);
	g_object_unref (outer);
}

void
lrg_path_tracer_render_async (LrgPathTracer       *self,
                              GCancellable        *cancellable,
                              GAsyncReadyCallback  callback,
                              gpointer             user_data)
{
	GTask  *outer;
	GTask  *inner;
	GError *error = NULL;
	Job    *job;

	g_return_if_fail (LRG_IS_PATH_TRACER (self));

	outer = g_task_new (self, NULL, callback, user_data);
	g_task_set_source_tag (outer, lrg_path_tracer_render_async);
	if (!check_ready (self, &error))
	{
		g_task_return_error (outer, error);
		g_object_unref (outer);
		return;
	}
	set_running (self, TRUE);
	job = job_new (self, cancellable, FALSE);
	/* the job reports cancellation itself, with the part it has drawn */
	inner = g_task_new (self, NULL, render_done, outer);
	g_task_set_task_data (inner, job, job_free);
	g_task_run_in_thread (inner, render_thread);
	g_object_unref (inner);
}

gboolean
lrg_path_tracer_render_finish (LrgPathTracer  *self,
                               GAsyncResult   *result,
                               GError        **error)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), FALSE);
	g_return_val_if_fail (g_task_is_valid (result, self), FALSE);

	return g_task_propagate_boolean (G_TASK (result), error);
}

gboolean
lrg_path_tracer_is_running (LrgPathTracer *self)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), FALSE);
	return self->running;
}

LrgHdrCanvas *
lrg_path_tracer_get_canvas (LrgPathTracer       *self,
                            LrgPathTracerOutput  output)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), NULL);
	g_return_val_if_fail (output <= LRG_PATH_TRACER_OUTPUT_DEPTH, NULL);
	return self->canvas[output];
}

GrlImage *
lrg_path_tracer_to_image (LrgPathTracer      *self,
                          LrgTonemapOperator  op,
                          gfloat              exposure)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), NULL);

	if (self->canvas[LRG_PATH_TRACER_OUTPUT_COLOR] == NULL)
		return NULL;
	return lrg_hdr_canvas_to_image (self->canvas[LRG_PATH_TRACER_OUTPUT_COLOR], op, exposure, TRUE);
}

guint
lrg_path_tracer_get_samples (LrgPathTracer *self)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), 0);
	return self->samples_done;
}

gdouble
lrg_path_tracer_get_render_time (LrgPathTracer *self)
{
	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), 0.0);
	return self->render_time;
}
