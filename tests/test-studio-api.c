/* test-studio-api.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The small public functions of the asset generation, mesh, procedural
 * texture, sprite baker, backdrop, groom and voxel grid modules that the
 * modules' own suites reach only through other calls: what was set is read
 * back, copies are equal and independent, and values out of range are
 * refused as documented.  Nothing here needs a window.  The editor's part
 * is in test-studio-api-editor.c, the pictures in
 * test-studio-api-cinematic.c.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include "lrg-test-glb.h"

#define EPS (1e-5f)

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static gchar *
make_temp_dir (void)
{
	g_autoptr(GError) error = NULL;
	gchar            *dir = g_dir_make_tmp ("lrg-studio-api-XXXXXX", &error);

	g_assert_no_error (error);
	return dir;
}

/* removes a folder that holds files only */
static void
remove_dir (const gchar *path)
{
	g_autoptr(GDir)  dir = g_dir_open (path, 0, NULL);
	const gchar     *name;

	while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
	{
		g_autofree gchar *file = g_build_filename (path, name, NULL);

		g_unlink (file);
	}
	g_rmdir (path);
}

static void
assert_vector (const gfloat *v,
               gfloat        x,
               gfloat        y,
               gfloat        z)
{
	g_assert_cmpfloat_with_epsilon (v[0], x, EPS);
	g_assert_cmpfloat_with_epsilon (v[1], y, EPS);
	g_assert_cmpfloat_with_epsilon (v[2], z, EPS);
}

static void
count_notify (GObject    *object,
              GParamSpec *pspec,
              gpointer    user_data)
{
	(*(guint *) user_data)++;
}

/* ==========================================================================
 * Asset generation
 * ========================================================================== */

static GBytes *
sample_png (gint width,
            gint height)
{
	const GrlColor      red = { 200, 30, 20, 255 };
	g_autoptr(GrlImage) image = grl_image_new_color (width, height, &red);
	gsize               size = 0;
	guint8             *png = grl_image_export_to_memory (image, ".png", &size);

	g_assert_nonnull (png);
	return g_bytes_new_take (png, size);
}

/* What is set on a request is read back, and a copy does not follow it. */
static void
test_request (void)
{
	g_autoptr(LrgAssetRequest) request = lrg_asset_request_new (LRG_ASSET_KIND_TILE, "mossy stone");
	g_autoptr(LrgAssetRequest) copy = NULL;
	guint                      width = 9;
	guint                      height = 9;

	g_assert_cmpint (lrg_asset_request_get_kind (request), ==, LRG_ASSET_KIND_TILE);
	g_assert_cmpstr (lrg_asset_request_get_prompt (request), ==, "mossy stone");
	g_assert_null (lrg_asset_request_get_negative_prompt (request));
	g_assert_null (lrg_asset_request_get_style (request));
	g_assert_null (lrg_asset_request_get_model (request));
	lrg_asset_request_get_size (request, &width, &height);
	g_assert_cmpuint (width, ==, 0);
	g_assert_cmpuint (height, ==, 0);

	g_object_set (request, "negative-prompt", "text", "style", "16-bit", "model", "painter-2", "width", 32u, "height", 48u,
	              "source-width", 512u, "source-height", 768u, NULL);
	copy = lrg_asset_request_copy (request);
	g_object_set (request, "prompt", "sand", "negative-prompt", NULL, "style", "ink", "model", "other", "width", 8u,
	              "source-height", 256u, NULL);

	g_assert_cmpint (lrg_asset_request_get_kind (copy), ==, LRG_ASSET_KIND_TILE);
	g_assert_cmpstr (lrg_asset_request_get_prompt (copy), ==, "mossy stone");
	g_assert_cmpstr (lrg_asset_request_get_negative_prompt (copy), ==, "text");
	g_assert_cmpstr (lrg_asset_request_get_style (copy), ==, "16-bit");
	g_assert_cmpstr (lrg_asset_request_get_model (copy), ==, "painter-2");
	lrg_asset_request_get_size (copy, &width, &height);
	g_assert_cmpuint (width, ==, 32);
	g_assert_cmpuint (height, ==, 48);
	lrg_asset_request_get_source_size (copy, &width, &height);
	g_assert_cmpuint (width, ==, 512);
	g_assert_cmpuint (height, ==, 768);

	g_assert_cmpstr (lrg_asset_request_get_prompt (request), ==, "sand");
	g_assert_null (lrg_asset_request_get_negative_prompt (request));
	/* either number alone */
	lrg_asset_request_get_size (request, &width, NULL);
	g_assert_cmpuint (width, ==, 8);
	lrg_asset_request_get_source_size (request, NULL, &height);
	g_assert_cmpuint (height, ==, 256);
}

/* A request without a template of its own is worded by its kind's. */
static void
test_request_template (void)
{
	const LrgAssetKind kinds[] = { LRG_ASSET_KIND_SPRITE, LRG_ASSET_KIND_TILE, LRG_ASSET_KIND_TEXTURE,
	                               LRG_ASSET_KIND_MODEL };
	guint              i;

	for (i = 0; i < G_N_ELEMENTS (kinds); i++)
	{
		g_autoptr(LrgAssetRequest) plain = lrg_asset_request_new (kinds[i], "a brass key");
		g_autoptr(LrgAssetRequest) worded = lrg_asset_request_new (kinds[i], "a brass key");
		g_autoptr(GError)          error = NULL;
		g_autofree gchar          *a = NULL;
		g_autofree gchar          *b = NULL;
		const gchar               *template = lrg_asset_request_get_default_template (kinds[i]);

		g_assert_nonnull (template);
		g_assert_nonnull (strstr (template, "${prompt}"));
		g_object_set (worded, "template", template, NULL);
		a = lrg_asset_request_build_prompt (plain, &error);
		g_assert_no_error (error);
		b = lrg_asset_request_build_prompt (worded, &error);
		g_assert_no_error (error);
		g_assert_nonnull (strstr (a, "a brass key"));
		g_assert_cmpstr (a, ==, b);
	}
	g_assert_cmpstr (lrg_asset_request_get_default_template (LRG_ASSET_KIND_SPRITE), !=,
	                 lrg_asset_request_get_default_template (LRG_ASSET_KIND_TEXTURE));
}

static void
test_cleanup_key (void)
{
	g_autoptr(LrgAssetCleanup) cleanup = lrg_asset_cleanup_new ();
	g_autoptr(LrgAssetCleanup) sprite = lrg_asset_cleanup_new_for_kind (LRG_ASSET_KIND_SPRITE);
	guint8                     r = 1;
	guint8                     g = 1;
	guint8                     b = 1;

	g_assert_cmpint (lrg_asset_cleanup_get_key_mode (cleanup), ==, LRG_ASSET_KEY_MODE_NONE);
	g_assert_cmpint (lrg_asset_cleanup_get_key_mode (sprite), ==, LRG_ASSET_KEY_MODE_AUTO);
	lrg_asset_cleanup_get_key_color (cleanup, &r, &g, &b);
	g_assert_cmpuint (r, ==, 255);
	g_assert_cmpuint (g, ==, 0);
	g_assert_cmpuint (b, ==, 255);

	g_object_set (cleanup, "key-mode", LRG_ASSET_KEY_MODE_COLOR, "key-color", 0x102030u, NULL);
	g_assert_cmpint (lrg_asset_cleanup_get_key_mode (cleanup), ==, LRG_ASSET_KEY_MODE_COLOR);
	lrg_asset_cleanup_get_key_color (cleanup, &r, NULL, NULL);
	lrg_asset_cleanup_get_key_color (cleanup, NULL, &g, NULL);
	lrg_asset_cleanup_get_key_color (cleanup, NULL, NULL, &b);
	g_assert_cmpuint (r, ==, 0x10);
	g_assert_cmpuint (g, ==, 0x20);
	g_assert_cmpuint (b, ==, 0x30);
}

/* A copy of the limits is a set of limits of its own. */
static void
test_limits (void)
{
	g_autoptr(LrgAssetLimits)  limits = lrg_asset_limits_new ();
	g_autoptr(LrgAssetLimits)  copy = NULL;
	g_autoptr(GBytes)          png = sample_png (40, 20);
	g_autoptr(GrlImage)        image = NULL;
	g_autoptr(GError)          error = NULL;

	limits->max_dimension = 32;
	copy = lrg_asset_limits_copy (limits);
	g_assert_true (copy != limits);
	g_assert_cmpuint (copy->max_dimension, ==, 32);
	g_assert_cmpuint (copy->max_bytes, ==, limits->max_bytes);
	g_assert_cmpuint (copy->max_vertices, ==, limits->max_vertices);
	g_assert_cmpuint (copy->max_triangles, ==, limits->max_triangles);
	g_assert_cmpuint (copy->max_images, ==, limits->max_images);

	limits->max_dimension = 64;
	image = lrg_asset_validate_image (png, limits, &error);
	g_assert_no_error (error);
	g_assert_cmpint (grl_image_get_width (image), ==, 40);
	g_assert_null (lrg_asset_validate_image (png, copy, &error));
	g_assert_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_TOO_LARGE);

	/* the boxed type uses the same two */
	{
		LrgAssetLimits *boxed = g_boxed_copy (LRG_TYPE_ASSET_LIMITS, copy);

		g_assert_cmpuint (boxed->max_dimension, ==, 32);
		g_boxed_free (LRG_TYPE_ASSET_LIMITS, boxed);
	}
	lrg_asset_limits_free (lrg_asset_limits_copy (copy));
	lrg_asset_limits_free (NULL);
}

typedef struct
{
	guint   calls;
	gdouble fraction;
	gchar  *stage;
} ProgressLog;

static void
on_progress (LrgAssetProgress *progress,
             gdouble           fraction,
             const gchar      *stage,
             gpointer          user_data)
{
	ProgressLog *log = user_data;

	log->calls++;
	log->fraction = fraction;
	g_free (log->stage);
	log->stage = g_strdup (stage);
}

static gpointer
report_from_thread (gpointer data)
{
	LrgAssetProgress *progress = data;

	lrg_asset_progress_report (progress, 0.8, "download");
	return NULL;
}

static void
test_progress (void)
{
	g_autoptr(LrgAssetProgress) progress = lrg_asset_progress_new ();
	ProgressLog                 log = { 0, -1.0, NULL };
	g_autofree gchar           *stage = NULL;

	g_signal_connect (progress, "changed", G_CALLBACK (on_progress), &log);
	g_assert_cmpfloat (lrg_asset_progress_get_fraction (progress), ==, 0.0);
	g_assert_null (lrg_asset_progress_dup_stage (progress));

	/* it never goes back, and no stage keeps the last one */
	lrg_asset_progress_report (progress, 0.5, "draw");
	lrg_asset_progress_report (progress, 0.25, NULL);
	lrg_asset_progress_report (progress, (gdouble) NAN, NULL);
	g_assert_cmpfloat (lrg_asset_progress_get_fraction (progress), ==, 0.5);
	stage = lrg_asset_progress_dup_stage (progress);
	g_assert_cmpstr (stage, ==, "draw");

	/* heard in the main loop, whichever thread reports */
	g_thread_join (g_thread_new ("reporter", report_from_thread, progress));
	g_assert_cmpuint (log.calls, ==, 0);
	while (g_main_context_iteration (NULL, FALSE))
		;
	g_assert_cmpuint (log.calls, >=, 1);
	g_assert_cmpfloat (log.fraction, ==, 0.8);
	g_assert_cmpstr (log.stage, ==, "download");

	lrg_asset_progress_report (progress, 7.0, NULL);
	g_assert_cmpfloat (lrg_asset_progress_get_fraction (progress), ==, 1.0);
	g_free (log.stage);
}

/* a request that keeps the picture as it is */
static LrgAssetRequest *
untouched_request (void)
{
	LrgAssetRequest *request = lrg_asset_request_new (LRG_ASSET_KIND_SPRITE, "a brass key");

	g_object_set (lrg_asset_request_get_cleanup (request), "key-mode", LRG_ASSET_KEY_MODE_NONE, "trim", FALSE, "padding",
	              0u, NULL);
	return request;
}

/* What a generator says about its result is what the file beside it says. */
static void
test_generated_asset (void)
{
	g_autoptr(LrgAssetRequest)   request = untouched_request ();
	g_autoptr(GBytes)            png = sample_png (12, 10);
	g_autoptr(GBytes)            junk = g_bytes_new_static ("not a picture", 13);
	g_autoptr(LrgGeneratedAsset) asset = NULL;
	g_autoptr(LrgGeneratedAsset) reread = NULL;
	g_autoptr(GError)            error = NULL;
	g_autofree gchar            *dir = make_temp_dir ();
	g_autofree gchar            *path = NULL;

	g_assert_null (lrg_generated_asset_new (request, "tester", junk, NULL, &error));
	g_assert_nonnull (error);
	g_assert_true (error->domain == LRG_ASSET_GENERATION_ERROR);
	g_clear_error (&error);

	asset = lrg_generated_asset_new (request, "tester", png, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_generated_asset_get_generator (asset), ==, "tester");
	g_assert_cmpstr (lrg_generated_asset_get_prompt (asset), ==, "a brass key");
	g_assert_cmpint (grl_image_get_width (lrg_generated_asset_get_image (asset)), ==, 12);

	lrg_generated_asset_set_model (asset, "painter-2");
	lrg_generated_asset_set_sent_prompt (asset, "a brass key, pixel art");
	lrg_generated_asset_set_seed (asset, -40);
	g_assert_cmpint (lrg_generated_asset_get_seed (asset), ==, -1);
	lrg_generated_asset_set_seed (asset, G_GINT64_CONSTANT (6000000000));

	/* an unknown licence says so; the generator's does not replace one */
	g_assert_true (g_str_has_prefix (lrg_generated_asset_get_licence (asset), "unknown"));
	lrg_generated_asset_set_default_licence (asset, "CC0-1.0");
	g_assert_cmpstr (lrg_generated_asset_get_licence (asset), ==, "CC0-1.0");
	lrg_generated_asset_set_default_licence (asset, "CC-BY-4.0");
	g_assert_cmpstr (lrg_generated_asset_get_licence (asset), ==, "CC0-1.0");

	path = lrg_generated_asset_save (asset, dir, "key", &error);
	g_assert_no_error (error);
	reread = lrg_generated_asset_new_from_file (path, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_generated_asset_get_model (reread), ==, "painter-2");
	g_assert_cmpstr (lrg_generated_asset_get_sent_prompt (reread), ==, "a brass key, pixel art");
	g_assert_cmpint (lrg_generated_asset_get_seed (reread), ==, G_GINT64_CONSTANT (6000000000));
	g_assert_cmpstr (lrg_generated_asset_get_licence (reread), ==, "CC0-1.0");
	remove_dir (dir);
}

/* The licence the user asked for wins over the generator's. */
static void
test_requested_licence (void)
{
	g_autoptr(LrgAssetRequest)   request = untouched_request ();
	g_autoptr(GBytes)            png = sample_png (4, 4);
	g_autoptr(LrgGeneratedAsset) asset = NULL;
	g_autoptr(GError)            error = NULL;

	g_object_set (request, "licence", "CC-BY-SA-4.0", NULL);
	asset = lrg_generated_asset_new (request, "tester", png, NULL, &error);
	g_assert_no_error (error);
	lrg_generated_asset_set_default_licence (asset, "CC0-1.0");
	g_assert_cmpstr (lrg_generated_asset_get_licence (asset), ==, "CC-BY-SA-4.0");
}

static void
test_ai_licence (void)
{
	g_autoptr(LrgAiAssetGenerator) generator = g_object_new (LRG_TYPE_AI_ASSET_GENERATOR, NULL);

	g_assert_null (lrg_ai_asset_generator_get_licence (generator));
	lrg_ai_asset_generator_set_licence (generator, "CC0-1.0");
	g_assert_cmpstr (lrg_ai_asset_generator_get_licence (generator), ==, "CC0-1.0");
	lrg_ai_asset_generator_set_licence (generator, NULL);
	g_assert_null (lrg_ai_asset_generator_get_licence (generator));
}

/* ==========================================================================
 * Meshes
 * ========================================================================== */

/* the triangle (0,0,0) (2,0,0) (0,3,0) */
static LrgMeshData *
triangle (void)
{
	static const gfloat  positions[9] = { 0, 0, 0, 2, 0, 0, 0, 3, 0 };
	static const guint32 indices[3] = { 0, 1, 2 };
	LrgMeshData         *mesh = lrg_mesh_data_new ();

	g_assert_true (lrg_mesh_data_set_positions (mesh, positions, 9));
	g_assert_true (lrg_mesh_data_set_indices (mesh, indices, 3));
	return mesh;
}

typedef gboolean       (*SetFloats) (LrgMeshData *mesh, const gfloat *values, gsize n_values);
typedef const gfloat * (*GetFloats) (const LrgMeshData *mesh, gsize *n_values);

/* An attribute takes one value per vertex, keeps its own copy, refuses any
 * other length, and goes away with NULL. */
static void
check_attribute (SetFloats        set,
                 GetFloats        get,
                 LrgMeshAttribute attribute,
                 guint            stride)
{
	g_autoptr(LrgMeshData)  mesh = triangle ();
	gfloat                  values[12];
	const gfloat           *stored;
	gsize                   n = 99;
	gsize                   i;

	for (i = 0; i < G_N_ELEMENTS (values); i++)
		values[i] = 0.05f * (gfloat) i;
	g_assert_false (lrg_mesh_data_has_attribute (mesh, attribute));
	g_assert_null (get (mesh, &n));
	g_assert_cmpuint (n, ==, 0);

	g_assert_true (set (mesh, values, 3 * stride));
	g_assert_true (lrg_mesh_data_has_attribute (mesh, attribute));
	values[1] = 9.0f;
	stored = get (mesh, &n);
	g_assert_cmpuint (n, ==, 3 * stride);
	for (i = 0; i < n; i++)
		g_assert_cmpfloat (stored[i], ==, 0.05f * (gfloat) i);

	g_assert_false (set (mesh, values, 2 * stride));
	stored = get (mesh, &n);
	g_assert_cmpuint (n, ==, 3 * stride);
	g_assert_cmpfloat (stored[1], ==, 0.05f);

	g_assert_true (set (mesh, NULL, 0));
	g_assert_false (lrg_mesh_data_has_attribute (mesh, attribute));
}

static void
test_mesh_attributes (void)
{
	g_autoptr(LrgMeshData)  mesh = triangle ();
	guint16                 joints[12] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 700 };
	const guint16          *stored;
	gsize                   n = 99;

	check_attribute (lrg_mesh_data_set_normals, lrg_mesh_data_get_normals, LRG_MESH_ATTRIBUTE_NORMAL, 3);
	check_attribute (lrg_mesh_data_set_uv2, lrg_mesh_data_get_uv2, LRG_MESH_ATTRIBUTE_UV2, 2);
	check_attribute (lrg_mesh_data_set_colors, lrg_mesh_data_get_colors, LRG_MESH_ATTRIBUTE_COLOR, 4);
	check_attribute (lrg_mesh_data_set_tangents, lrg_mesh_data_get_tangents, LRG_MESH_ATTRIBUTE_TANGENT, 4);
	check_attribute (lrg_mesh_data_set_weights, lrg_mesh_data_get_weights, LRG_MESH_ATTRIBUTE_WEIGHTS, 4);

	/* joints are whole numbers, beyond 255 */
	g_assert_null (lrg_mesh_data_get_joints (mesh, NULL));
	g_assert_true (lrg_mesh_data_set_joints (mesh, joints, 12));
	joints[11] = 1;
	g_assert_false (lrg_mesh_data_set_joints (mesh, joints, 11));
	stored = lrg_mesh_data_get_joints (mesh, &n);
	g_assert_cmpuint (n, ==, 12);
	g_assert_cmpuint (stored[11], ==, 700);
	g_assert_true (lrg_mesh_data_set_joints (mesh, NULL, 0));
	g_assert_null (lrg_mesh_data_get_joints (mesh, NULL));
}

/* A copied point still says where on the mesh it is. */
static void
test_mesh_point (void)
{
	static const gfloat        query[3] = { 0.5f, 0.5f, 2.0f };
	g_autoptr(LrgMeshData)     mesh = triangle ();
	g_autoptr(LrgMeshSurface)  surface = NULL;
	g_autoptr(GError)          error = NULL;
	LrgMeshPoint               point;
	LrgMeshPoint              *copy;
	LrgMeshPoint              *boxed;
	gfloat                     position[4];   /* interpolating fills four */

	surface = lrg_mesh_surface_new (mesh, NULL, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_mesh_surface_closest_point (surface, query, G_MAXFLOAT, &point));
	copy = lrg_mesh_point_copy (&point);
	boxed = g_boxed_copy (LRG_TYPE_MESH_POINT, &point);
	memset (&point, 0, sizeof point);

	assert_vector (copy->position, 0.5f, 0.5f, 0.0f);
	assert_vector (copy->face_normal, 0.0f, 0.0f, 1.0f);
	g_assert_cmpfloat_with_epsilon (copy->distance, 2.0f, EPS);
	g_assert_false (copy->backface);
	g_assert_true (lrg_mesh_data_interpolate (mesh, LRG_MESH_ATTRIBUTE_POSITION, copy->triangle, copy->u, copy->v,
	                                          position));
	assert_vector (position, 0.5f, 0.5f, 0.0f);
	g_assert_cmpfloat (boxed->u, ==, copy->u);
	g_assert_cmpfloat (boxed->v, ==, copy->v);

	g_boxed_free (LRG_TYPE_MESH_POINT, boxed);
	lrg_mesh_point_free (copy);
	lrg_mesh_point_free (NULL);
}

/* ==========================================================================
 * Procedural textures
 * ========================================================================== */

/* the roughness is the x of the position */
#define TINTED \
	"nodes:\n" \
	"- {id: p, type: position}\n" \
	"- {id: s, type: split, inputs: {in: p.position}}\n" \
	"- {id: out, type: pbr_output, inputs: {roughness: s.x}}\n"

static void
test_procedural_point (void)
{
	const gfloat                    wear[2] = { 0.25f, 0.5f };
	LrgProceduralPoint             *point = lrg_procedural_point_new ();
	LrgProceduralPoint             *copy;
	LrgProceduralPoint             *boxed;

	/* a new point is ready to be evaluated */
	assert_vector (point->normal, 0.0f, 1.0f, 0.0f);
	assert_vector (point->color, 1.0f, 1.0f, 1.0f);
	g_assert_cmpfloat (point->color[3], ==, 1.0f);
	g_assert_cmpfloat (point->footprint, ==, 0.0f);
	g_assert_cmpuint (point->n_layers, ==, 0);

	point->position[0] = 0.75f;
	g_assert_true (lrg_procedural_point_set_layer (point, "wear", wear, 2));
	copy = lrg_procedural_point_copy (point);
	point->position[0] = 0.0f;
	point->layers[0].values[1] = 0.0f;
	g_assert_cmpfloat (copy->position[0], ==, 0.75f);
	g_assert_cmpuint (copy->n_layers, ==, 1);
	g_assert_cmpstr (g_quark_to_string (copy->layers[0].name), ==, "wear");
	g_assert_cmpuint (copy->layers[0].n_components, ==, 2);
	g_assert_cmpfloat (copy->layers[0].values[1], ==, 0.5f);

	g_assert_cmpstr (g_type_name (lrg_procedural_point_get_type ()), ==, "LrgProceduralPoint");
	boxed = g_boxed_copy (LRG_TYPE_PROCEDURAL_POINT, copy);
	g_assert_cmpfloat (boxed->position[0], ==, 0.75f);
	g_boxed_free (LRG_TYPE_PROCEDURAL_POINT, boxed);
	lrg_procedural_point_free (copy);
	lrg_procedural_point_free (point);
	lrg_procedural_point_free (NULL);
}

static void
test_procedural_sample (void)
{
	g_autoptr(LrgProceduralTexture)  texture = NULL;
	g_autoptr(GError)                error = NULL;
	LrgProceduralPoint              *point = lrg_procedural_point_new ();
	LrgProceduralSample              sample;
	LrgProceduralSample             *copy;
	LrgProceduralSample             *boxed;

	texture = lrg_procedural_texture_new_from_data (TINTED, -1, &error);
	g_assert_no_error (error);
	point->position[0] = 0.75f;
	g_assert_true (lrg_procedural_texture_evaluate (texture, point, &sample, &error));
	g_assert_no_error (error);
	copy = lrg_procedural_sample_copy (&sample);
	point->position[0] = 0.25f;
	g_assert_true (lrg_procedural_texture_evaluate (texture, point, &sample, &error));
	g_assert_cmpfloat_with_epsilon (sample.roughness, 0.25f, EPS);
	g_assert_cmpfloat_with_epsilon (copy->roughness, 0.75f, EPS);
	g_assert_cmpfloat (copy->occlusion, ==, sample.occlusion);

	g_assert_cmpstr (g_type_name (lrg_procedural_sample_get_type ()), ==, "LrgProceduralSample");
	boxed = g_boxed_copy (LRG_TYPE_PROCEDURAL_SAMPLE, copy);
	g_assert_cmpfloat (boxed->roughness, ==, copy->roughness);
	g_boxed_free (LRG_TYPE_PROCEDURAL_SAMPLE, boxed);
	lrg_procedural_sample_free (copy);
	lrg_procedural_sample_free (NULL);
	lrg_procedural_point_free (point);
}

static void
test_procedural_errors (void)
{
	g_autoptr(GError) error = NULL;

	g_assert_null (lrg_procedural_texture_new_from_data ("nodes: 3\n", -1, &error));
	g_assert_nonnull (error);
	g_assert_true (error->domain == lrg_procedural_texture_error_quark ());
	g_assert_cmpint (error->code, ==, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE);
	g_clear_error (&error);
	g_assert_null (lrg_procedural_texture_new_from_file ("/nowhere/moss.rproc", &error));
	g_assert_nonnull (error);
	g_assert_true (error->domain == lrg_procedural_texture_error_quark ());
	g_assert_cmpint (error->code, ==, LRG_PROCEDURAL_TEXTURE_ERROR_IO);
}

static void
test_procedural_height_scale (void)
{
	g_autoptr(LrgProceduralTexture) texture = NULL;
	g_autoptr(LrgProceduralTexture) reread = NULL;
	g_autoptr(GError)               error = NULL;
	g_autofree gchar               *data = NULL;
	gfloat                          value = 0.0f;

	texture = lrg_procedural_texture_new_from_data (TINTED, -1, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat_with_epsilon (lrg_procedural_texture_get_height_scale (texture), 0.01f, 1e-7f);
	lrg_procedural_texture_set_height_scale (texture, 0.375f);
	g_assert_cmpfloat (lrg_procedural_texture_get_height_scale (texture), ==, 0.375f);
	g_object_get (texture, "height-scale", &value, NULL);
	g_assert_cmpfloat (value, ==, 0.375f);

	data = lrg_procedural_texture_to_data (texture);
	reread = lrg_procedural_texture_new_from_data (data, -1, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_procedural_texture_get_height_scale (reread), ==, 0.375f);
}

/* ==========================================================================
 * Sprite baker
 * ========================================================================== */

static LrgSpriteBaker *
small_baker (void)
{
	LrgSpriteBaker *baker = lrg_sprite_baker_new ();

	g_object_set (baker, "bands", 1u, "palette-size", 0u, "outline", LRG_PIXEL_OUTLINE_NONE, "depth-edges", 0.0f,
	              "frame-width", 32u, "frame-height", 32u, "view", LRG_SPRITE_BAKER_VIEW_SIDE, "threads", 1u, NULL);
	return baker;
}

static void
test_baker_names (void)
{
	static const gchar *const names[] = { "Slide" };
	g_autoptr(LrgSpriteBaker)  baker = small_baker ();
	g_autoptr(LrgSpriteSheet)  sheet = NULL;
	g_autoptr(LrgGltfGeometry) geometry = NULL;
	g_autoptr(GError)          error = NULL;
	g_autofree gchar          *dir = make_temp_dir ();
	g_autofree gchar          *path = g_build_filename (dir, "model.glb", NULL);
	g_autofree gchar          *pose = NULL;
	g_autofree gchar          *south = NULL;
	g_autofree gchar          *east = NULL;
	g_autofree gchar          *alone = NULL;
	g_auto(GStrv)              clips = NULL;

	/* a loaded file is a source like the file itself */
	test_glb_write_skinned_triangle (path, names, 1);
	geometry = lrg_gltf_geometry_new_from_file (path, &error);
	g_assert_no_error (error);
	lrg_sprite_baker_set_gltf (baker, geometry);
	clips = lrg_sprite_baker_get_source_clips (baker);
	g_assert_cmpuint (g_strv_length (clips), ==, 1);
	g_assert_cmpstr (clips[0], ==, "Slide");

	/* without clips there is the one pose */
	lrg_sprite_baker_set_directions (baker, 1);
	pose = lrg_sprite_baker_get_animation_name (baker, 0, 0);
	g_assert_cmpstr (pose, ==, "pose");

	lrg_sprite_baker_add_clip (baker, "go", "Slide", 2, 0.0f, FALSE);
	alone = lrg_sprite_baker_get_animation_name (baker, 0, 0);
	g_assert_cmpstr (alone, ==, "go");
	g_assert_null (lrg_sprite_baker_get_animation_name (baker, 1, 0));

	/* with directions the name says which, and the sheet has that name */
	lrg_sprite_baker_set_directions (baker, 4);
	south = lrg_sprite_baker_get_animation_name (baker, 0, 0);
	east = lrg_sprite_baker_get_animation_name (baker, 0, 1);
	g_assert_cmpstr (south, ==, "go-s");
	g_assert_cmpstr (east, ==, "go-e");
	sheet = lrg_sprite_baker_bake (baker, "triangle", NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_sprite_sheet_get_animation_frame_count (sheet, south), ==, 2);
	g_assert_cmpuint (lrg_sprite_sheet_get_animation_frame_count (sheet, east), ==, 2);
	g_assert_cmpuint (lrg_sprite_sheet_get_animation_frame_count (sheet, "go"), ==, 0);
	remove_dir (dir);
}

/* where the pivot of a one-frame bake is */
static void
bake_pivot (LrgSpriteBaker *baker,
            gint           *x,
            gint           *y)
{
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(GError)         error = NULL;

	sheet = lrg_sprite_baker_bake (baker, "shape", NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_sprite_baker_get_layout (baker, NULL, NULL, x, y), >, 0.0f);
}

static void
test_baker_pivot (void)
{
	g_autoptr(LrgSpriteBaker) baker = small_baker ();
	g_autoptr(LrgMeshData)    mesh = triangle ();
	gint                      found[2];
	gint                      set[2];
	gint                      again[2];

	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	lrg_sprite_baker_set_directions (baker, 1);
	bake_pivot (baker, &found[0], &found[1]);
	lrg_sprite_baker_set_pivot (baker, 1.0f, 2.0f, 0.0f);
	bake_pivot (baker, &set[0], &set[1]);
	/* higher on the model is higher in the frame */
	g_assert_cmpint (set[1], <, found[1]);
	lrg_sprite_baker_unset_pivot (baker);
	bake_pivot (baker, &again[0], &again[1]);
	g_assert_cmpint (again[0], ==, found[0]);
	g_assert_cmpint (again[1], ==, found[1]);
}

/* ==========================================================================
 * Backdrop and feathers
 * ========================================================================== */

/* the green light a panorama sends from all sides together: radiance times
 * solid angle over its pixels */
static gdouble
total_light (LrgBackdrop *backdrop)
{
	g_autoptr(LrgHdrImage) image = lrg_backdrop_render (backdrop, 256);
	gdouble                sum = 0.0;
	guint                  x;
	guint                  y;

	g_assert_nonnull (image);
	for (y = 0; y < 128; y++)
	{
		gdouble angle = (G_PI / 128.0) * (G_PI / 128.0) * sin (((gdouble) y + 0.5) * G_PI / 128.0);

		for (x = 0; x < 256; x++)
		{
			gfloat rgb[3];

			lrg_hdr_image_get_pixel (image, x, y, rgb);
			sum += (gdouble) rgb[1] * angle;
		}
	}
	return sum;
}

static void
test_backdrop (void)
{
	g_autoptr(LrgBackdrop) backdrop = lrg_backdrop_new (LRG_BACKDROP_SKY_CLEAR, LRG_BACKDROP_SCENERY_MEADOW);
	gfloat                 before[3];
	gfloat                 after[3];
	gfloat                 sun[3];
	gdouble                dim;
	gdouble                bright;
	guint                  notified = 0;

	g_assert_cmpfloat (lrg_backdrop_get_sun_heading (backdrop), ==, 0.0f);
	g_assert_cmpfloat (lrg_backdrop_get_exposure (backdrop), ==, 0.0f);
	g_assert_true (lrg_backdrop_get_auto_exposure (backdrop));
	g_assert_false (lrg_backdrop_get_include_sun (backdrop));

	/* the sun goes round with its heading, at the same height */
	lrg_backdrop_get_sun_direction (backdrop, before);
	g_signal_connect (backdrop, "notify::sun-heading", G_CALLBACK (count_notify), &notified);
	lrg_backdrop_set_sun_heading (backdrop, 90.0f);
	lrg_backdrop_set_sun_heading (backdrop, 90.0f);
	g_assert_cmpuint (notified, ==, 1);
	g_assert_cmpfloat (lrg_backdrop_get_sun_heading (backdrop), ==, 90.0f);
	lrg_backdrop_get_sun_direction (backdrop, after);
	g_assert_cmpfloat_with_epsilon (after[1], before[1], EPS);
	g_assert_cmpfloat_with_epsilon (after[0] * before[0] + after[2] * before[2], 0.0f, 1e-4f);

	/* one stop is twice the light */
	lrg_backdrop_set_auto_exposure (backdrop, FALSE);
	g_assert_false (lrg_backdrop_get_auto_exposure (backdrop));
	dim = total_light (backdrop);
	lrg_backdrop_set_exposure (backdrop, 1.0f);
	g_assert_cmpfloat (lrg_backdrop_get_exposure (backdrop), ==, 1.0f);
	bright = total_light (backdrop);
	g_assert_cmpfloat_with_epsilon (bright / dim, 2.0, 0.001);
	lrg_backdrop_set_exposure (backdrop, 100.0f);
	g_assert_cmpfloat (lrg_backdrop_get_exposure (backdrop), ==, 32.0f);
	lrg_backdrop_set_exposure (backdrop, 1.0f);

	/* with the sun the image holds the light of the directional light, too */
	lrg_backdrop_set_include_sun (backdrop, TRUE);
	g_assert_true (lrg_backdrop_get_include_sun (backdrop));
	lrg_backdrop_get_sun_color (backdrop, sun);
	g_test_message ("sky %g, added %g, sun %g", bright, total_light (backdrop) - bright, G_PI * (gdouble) sun[1]);
	g_assert_cmpfloat_with_epsilon ((total_light (backdrop) - bright) / (G_PI * (gdouble) sun[1]), 1.0, 0.05);
}

static void
test_feather_vectors (void)
{
	g_autoptr(LrgFeatherRow) row = lrg_feather_row_new (5);
	g_autoptr(LrgFeatherRow) other = NULL;
	gfloat                   v[3] = { 7.0f, 7.0f, 7.0f };

	g_assert_true (lrg_feather_row_get_vector (row, "end", v));
	assert_vector (v, 1.0f, 0.0f, 0.0f);
	g_assert_true (lrg_feather_row_get_vector (row, "direction-start", v));
	assert_vector (v, 0.0f, 0.0f, -1.0f);
	g_assert_true (lrg_feather_row_get_vector (row, "facing-end", v));
	assert_vector (v, 0.0f, 1.0f, 0.0f);

	g_assert_true (lrg_feather_row_set_vector (row, "end", 2.0f, 3.0f, 4.0f));
	g_assert_true (lrg_feather_row_get_vector (row, "end", v));
	assert_vector (v, 2.0f, 3.0f, 4.0f);

	/* no such vector: "count" is a property, but one number */
	g_assert_false (lrg_feather_row_get_vector (row, "count", v));
	g_assert_false (lrg_feather_row_get_vector (row, "nose", v));
	assert_vector (v, 2.0f, 3.0f, 4.0f);

	/* the other wing */
	other = lrg_feather_row_mirrored (row, 0);
	g_assert_true (lrg_feather_row_get_vector (other, "end", v));
	assert_vector (v, -2.0f, 3.0f, 4.0f);
}

/* ==========================================================================
 * Voxel grids
 * ========================================================================== */

static void
test_voxel_grid (void)
{
	g_autoptr(LrgVoxelWorld)  world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelGrid)   grid = NULL;
	LrgVoxelBlockRegistry    *registry = lrg_voxel_world_get_registry (world);
	guint16                   stone = lrg_voxel_block_registry_add (registry, "stone", NULL);
	guint                     serial;

	grid = lrg_voxel_grid_new (registry, 4, 3, 6, 0.5f);
	g_assert_nonnull (grid);
	g_assert_cmpfloat (lrg_voxel_grid_get_voxel_size (grid), ==, 0.5f);
	g_assert_cmpfloat (lrg_voxel_world_get_voxel_size (lrg_voxel_grid_get_world (grid)), ==, 0.5f);

	/* inside is 0 .. size - 1 on each axis */
	g_assert_true (lrg_voxel_grid_contains (grid, 0, 0, 0));
	g_assert_true (lrg_voxel_grid_contains (grid, 3, 2, 5));
	g_assert_false (lrg_voxel_grid_contains (grid, 4, 2, 5));
	g_assert_false (lrg_voxel_grid_contains (grid, 3, 3, 5));
	g_assert_false (lrg_voxel_grid_contains (grid, 3, 2, 6));
	g_assert_false (lrg_voxel_grid_contains (grid, -1, 0, 0));
	g_assert_false (lrg_voxel_grid_contains (grid, 0, -1, 0));
	g_assert_false (lrg_voxel_grid_contains (grid, 0, 0, -1));
	g_assert_false (lrg_voxel_grid_set_voxel (grid, 4, 0, 0, stone, 0));

	/* its world is where its voxels are */
	g_assert_true (lrg_voxel_grid_set_voxel (grid, 1, 2, 3, stone, 0));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (lrg_voxel_grid_get_world (grid), 1, 2, 3), ==, stone);
	serial = lrg_voxel_grid_get_serial (grid);
	lrg_voxel_world_set_voxel (lrg_voxel_grid_get_world (grid), 2, 0, 1, stone);
	g_assert_cmpuint (lrg_voxel_grid_get_voxel (grid, 2, 0, 1, NULL), ==, stone);
	g_assert_cmpuint (lrg_voxel_grid_get_serial (grid), !=, serial);
}

static void
test_voxel_grid_pose (void)
{
	g_autoptr(LrgVoxelWorld) world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelGrid)  grid = lrg_voxel_grid_new (lrg_voxel_world_get_registry (world), 4, 3, 6, 1.0f);
	const gdouble            corner[3] = { 2.0, 0.0, 1.0 };
	gdouble                  position[3] = { 9.0, 9.0, 9.0 };
	gdouble                  pivot[3];
	gdouble                  out[3];
	gdouble                  yaw = 9.0;

	lrg_voxel_grid_get_pose (grid, position, &yaw);
	g_assert_cmpfloat (position[0], ==, 0.0);
	g_assert_cmpfloat (position[1], ==, 0.0);
	g_assert_cmpfloat (position[2], ==, 0.0);
	g_assert_cmpfloat (yaw, ==, 0.0);
	/* it turns around the middle of its floor until told otherwise */
	lrg_voxel_grid_get_pivot (grid, pivot);
	g_assert_cmpfloat (pivot[0], ==, 2.0);
	g_assert_cmpfloat (pivot[1], ==, 0.0);
	g_assert_cmpfloat (pivot[2], ==, 3.0);

	lrg_voxel_grid_set_pivot (grid, 1.0, 0.0, 1.0);
	lrg_voxel_grid_get_pivot (grid, pivot);
	g_assert_cmpfloat (pivot[0], ==, 1.0);
	g_assert_cmpfloat (pivot[2], ==, 1.0);
	lrg_voxel_grid_set_pose (grid, 10.0, 20.0, 30.0, G_PI / 2.0);
	lrg_voxel_grid_get_pose (grid, position, NULL);
	g_assert_cmpfloat (position[0], ==, 10.0);
	g_assert_cmpfloat (position[1], ==, 20.0);
	g_assert_cmpfloat (position[2], ==, 30.0);
	lrg_voxel_grid_get_pose (grid, NULL, &yaw);
	g_assert_cmpfloat (yaw, ==, G_PI / 2.0);

	/* the pivot is at the position, and +X beside it has turned to -Z */
	lrg_voxel_grid_to_world (grid, pivot, out);
	g_assert_cmpfloat_with_epsilon (out[0], 10.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (out[1], 20.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (out[2], 30.0, 1e-9);
	lrg_voxel_grid_to_world (grid, corner, out);
	g_assert_cmpfloat_with_epsilon (out[0], 10.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (out[2], 29.0, 1e-9);
	lrg_voxel_grid_to_local (grid, out, out);
	g_assert_cmpfloat_with_epsilon (out[0], corner[0], 1e-9);
	g_assert_cmpfloat_with_epsilon (out[2], corner[2], 1e-9);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/studio-api/generate/request", test_request);
	g_test_add_func ("/studio-api/generate/request-template", test_request_template);
	g_test_add_func ("/studio-api/generate/cleanup-key", test_cleanup_key);
	g_test_add_func ("/studio-api/generate/limits", test_limits);
	g_test_add_func ("/studio-api/generate/progress", test_progress);
	g_test_add_func ("/studio-api/generate/asset", test_generated_asset);
	g_test_add_func ("/studio-api/generate/requested-licence", test_requested_licence);
	g_test_add_func ("/studio-api/generate/ai-licence", test_ai_licence);
	g_test_add_func ("/studio-api/mesh/attributes", test_mesh_attributes);
	g_test_add_func ("/studio-api/mesh/point", test_mesh_point);
	g_test_add_func ("/studio-api/procedural/point", test_procedural_point);
	g_test_add_func ("/studio-api/procedural/sample", test_procedural_sample);
	g_test_add_func ("/studio-api/procedural/errors", test_procedural_errors);
	g_test_add_func ("/studio-api/procedural/height-scale", test_procedural_height_scale);
	g_test_add_func ("/studio-api/baker/names", test_baker_names);
	g_test_add_func ("/studio-api/baker/pivot", test_baker_pivot);
	g_test_add_func ("/studio-api/backdrop", test_backdrop);
	g_test_add_func ("/studio-api/feather-vectors", test_feather_vectors);
	g_test_add_func ("/studio-api/voxel-grid/voxels", test_voxel_grid);
	g_test_add_func ("/studio-api/voxel-grid/pose", test_voxel_grid_pose);

	return g_test_run ();
}
