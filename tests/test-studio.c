/* test-studio.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The parts of the Studio epic working together: modelled meshes with
 * procedural colour, grooms in the path tracer and the sprite baker, films
 * through the path tracer, generated pictures as pixel art, and all of it
 * in a glTF file.  Set LRG_TEST_STUDIO_SHOT to a directory to keep the
 * pictures.
 */

#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#define W (48)
#define H (32)

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static LrgEntity3D *
add_entity (LrgWorld3D  *world,
            const gchar *name,
            gfloat       x,
            gfloat       y,
            gfloat       z)
{
	LrgEntity3D *e = lrg_entity3d_new_with_name (name);

	lrg_entity3d_set_guid (e, name);
	lrg_entity3d_set_position_xyz (e, x, y, z);
	lrg_world3d_add_entity (world, e);
	g_object_unref (e);
	return e;
}

static gpointer
add_component (LrgEntity3D *e,
               gpointer     c)
{
	g_assert_true (lrg_entity3d_add_component (e, LRG_COMPONENT (c)));
	g_object_unref (c);
	return c;
}

static LrgEntity3D *
add_mesh (LrgWorld3D        *world,
          const gchar       *name,
          const LrgMeshData *mesh,
          LrgMaterial       *material)
{
	LrgEntity3D              *e = add_entity (world, name, 0.0f, 0.0f, 0.0f);
	LrgMeshRendererComponent *mr = add_component (e, lrg_mesh_renderer_component_new ());

	lrg_mesh_renderer_component_set_mesh_data (mr, mesh);
	if (material != NULL)
		lrg_mesh_renderer_component_set_material (mr, G_OBJECT (material));
	return e;
}

/* A ball from a distance field, as a modeller makes it. */
static LrgMeshData *
new_ball (gfloat radius)
{
	g_autoptr(LrgSdfShape)  shape = lrg_sdf_shape_new (LRG_SDF_SHAPE_SPHERE);
	g_autoptr(LrgSdfMesher) mesher = lrg_sdf_mesher_new ();
	g_autoptr(GError)       error = NULL;
	LrgMeshData            *mesh;

	g_assert_true (lrg_sdf_shape_set_param (shape, "radius", radius));
	g_object_set (mesher, "resolution", 40u, NULL);
	mesh = lrg_sdf_mesher_build_shape (mesher, shape, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_mesh_data_validate (mesh, NULL));
	return mesh;
}

/* A vase turned on the lathe: it has uvs. */
static LrgMeshData *
new_vase (void)
{
	static const gfloat       outline[][2] = { { 0.3f, 0.0f }, { 0.6f, 0.3f }, { 0.45f, 0.8f }, { 0.55f, 1.0f } };
	g_autoptr(LrgMeshProfile) profile = lrg_mesh_profile_new (FALSE);
	g_autoptr(GError)         error = NULL;
	LrgMeshData              *mesh;
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (outline); i++)
		lrg_mesh_profile_add_point (profile, outline[i][0], outline[i][1], TRUE);
	mesh = lrg_mesh_data_new_lathe (profile, 48, 0.0f, 2.0f * (gfloat) G_PI, FALSE, &error);
	g_assert_no_error (error);
	return mesh;
}

static LrgGroomCoat *
new_coat (const LrgMeshData *skin,
          LrgGroomKind       kind,
          gint               count)
{
	g_autoptr(LrgGroom)      groom = lrg_groom_new ("studio");
	g_autoptr(LrgGroomLayer) layer = lrg_groom_layer_new ("coat", kind);
	g_autoptr(GError)        error = NULL;
	LrgGroomCoat            *coat;

	g_object_set (layer, "density", 0.0f, "count", count, NULL);
	lrg_groom_add_layer (groom, layer);
	coat = lrg_groom_grow (groom, skin, &error);
	g_assert_no_error (error);
	return coat;
}

static void
set_view (LrgPathTracer *pt,
          gfloat         distance,
          gfloat         height)
{
	LrgWorld3DView v;

	lrg_world3d_view_init (&v, W, H);
	v.position[0] = v.position[1] = 0.0f;
	v.position[2] = distance;
	v.target[0] = v.target[1] = v.target[2] = 0.0f;
	v.orthographic = TRUE;
	v.ortho_height = height;
	lrg_path_tracer_set_view (pt, &v, NULL);
}

static LrgPathTracer *
new_tracer (guint samples)
{
	LrgPathTracer         *pt = lrg_path_tracer_new ();
	LrgPathTracerSettings *s = lrg_path_tracer_get_settings (pt);

	lrg_path_tracer_settings_set_size (s, W, H);
	g_object_set (s, "samples", samples, "denoise", FALSE, "transparent-background", TRUE, "threads", 4u, NULL);
	lrg_path_tracer_set_sky_color (pt, 1.0f, 1.0f, 1.0f);
	return pt;
}

/* The mean of what is not background, and how much of the picture that is. */
static gfloat
mean_of (LrgPathTracer *pt,
         gfloat        *out)
{
	g_autoptr(GError) error = NULL;
	const gfloat     *d;
	gfloat            sum[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	guint             i;
	guint             c;

	g_assert_true (lrg_path_tracer_render (pt, NULL, &error));
	g_assert_no_error (error);
	d = lrg_hdr_canvas_get_data (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR), NULL);
	for (i = 0; i < W * H; i++)
		for (c = 0; c < 4; c++)
			sum[c] += d[i * 4 + c];
	for (c = 0; c < 3; c++)
		out[c] = sum[3] > 0.0f ? sum[c] / sum[3] : 0.0f;
	return sum[3] / (W * H);
}

static void
save_image (GrlImage    *image,
            const gchar *name)
{
	const gchar      *dir = g_getenv ("LRG_TEST_STUDIO_SHOT");
	g_autofree gchar *path = NULL;

	if (dir == NULL)
		return;
	path = g_strdup_printf ("%s/%s.png", dir, name);
	g_assert_true (grl_image_export (image, path));
}

/* ==========================================================================
 * Procedural textures on modelled meshes
 * ========================================================================== */

static void
test_texture_on_mesh (void)
{
	g_autoptr(LrgProceduralTexture) felt = lrg_procedural_texture_new_preset (LRG_PROCEDURAL_PRESET_FELT);
	g_autoptr(LrgProceduralTexture) metal = lrg_procedural_texture_new_preset (LRG_PROCEDURAL_PRESET_METAL);
	g_autoptr(LrgMeshData)          vase = new_vase ();
	g_autoptr(LrgMeshData)          ball = new_ball (0.5f);
	g_autoptr(GrlImage)             color = NULL;
	g_autoptr(GrlImage)             normal = NULL;
	g_autoptr(GrlImage)             none = NULL;
	g_autoptr(GError)               error = NULL;
	const guint8                   *px;
	gdouble                         texels[3] = { 0.0, 0.0, 0.0 };
	gdouble                         vertices[3] = { 0.0, 0.0, 0.0 };
	guint                           covered = 0;
	guint                           i;
	guint                           c;

	/* at the vertices of a mesh without uvs */
	g_assert_false (lrg_mesh_data_has_attribute (ball, LRG_MESH_ATTRIBUTE_UV));
	g_assert_true (lrg_procedural_texture_apply_to_mesh (metal, ball, 0.0f, FALSE, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_mesh_data_has_attribute (ball, LRG_MESH_ATTRIBUTE_COLOR));
	none = lrg_procedural_texture_render_mesh_image (metal, ball, LRG_PROCEDURAL_CHANNEL_COLOR, 32, 32, 2, &error);
	g_assert_null (none);
	g_assert_nonnull (error);
	g_clear_error (&error);

	/* the lathe has uvs: an image for them has the colours of its vertices */
	color = lrg_procedural_texture_render_mesh_image (felt, vase, LRG_PROCEDURAL_CHANNEL_COLOR, 256, 128, 2, &error);
	g_assert_no_error (error);
	save_image (color, "vase-felt");
	px = grl_image_get_pixels (color, NULL);
	for (i = 0; i < 256 * 128; i++)
	{
		gfloat srgb[4];
		gfloat linear[4];

		if (px[i * 4 + 3] == 0)
			continue;
		for (c = 0; c < 4; c++)
			srgb[c] = px[i * 4 + c] / 255.0f;
		lrg_mesh_data_color_from_srgb (srgb, linear);
		for (c = 0; c < 3; c++)
			texels[c] += linear[c];
		covered++;
	}
	g_assert_cmpuint (covered, >, 256 * 128 / 2);
	g_assert_true (lrg_procedural_texture_apply_to_mesh (felt, vase, 0.0f, FALSE, &error));
	for (i = 0; i < lrg_mesh_data_get_n_vertices (vase); i++)
		for (c = 0; c < 3; c++)
			vertices[c] += lrg_mesh_data_get_colors (vase, NULL)[i * 4 + c];
	for (c = 0; c < 3; c++)
		g_assert_cmpfloat_with_epsilon (texels[c] / covered, vertices[c] / lrg_mesh_data_get_n_vertices (vase), 0.03);

	/* normals point out of the surface */
	normal = lrg_procedural_texture_render_mesh_image (felt, vase, LRG_PROCEDURAL_CHANNEL_NORMAL, 64, 64, 0, &error);
	g_assert_no_error (error);
	px = grl_image_get_pixels (normal, NULL);
	for (i = 0; i < 64 * 64; i++)
		if (px[i * 4 + 3] != 0)
			g_assert_cmpuint (px[i * 4 + 2], >, 127);

	/* a size nothing fits in */
	g_assert_null (lrg_procedural_texture_render_mesh_image (felt, vase, LRG_PROCEDURAL_CHANNEL_COLOR, 0, 8, 0, &error));
	g_assert_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_LIMIT);
}

/* A plane with a slope of height along u: the normal leans against it. */
static void
test_texture_normal_side (void)
{
	static const gchar              graph[] =
		"name: slope\n"
		"height_scale: 0.5\n"
		"nodes:\n"
		"  - { id: at, type: uv }\n"
		"  - { id: split, type: split, inputs: { in: at.uv } }\n"
		"  - { id: out, type: pbr_output, inputs: { height: split.AXIS } }\n";
	static const gfloat             corners[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
	g_autoptr(LrgMeshData)          quad = lrg_mesh_data_new ();
	guint                           axis;
	guint                           i;

	for (i = 0; i < 4; i++)
	{
		gfloat n[3] = { 0.0f, 0.0f, 1.0f };
		guint  v = lrg_mesh_data_add_vertex (quad, corners[i][0], -corners[i][1], 0.0f);

		lrg_mesh_data_set_vertex (quad, LRG_MESH_ATTRIBUTE_UV, v, corners[i]);
		lrg_mesh_data_set_vertex (quad, LRG_MESH_ATTRIBUTE_NORMAL, v, n);
	}
	lrg_mesh_data_add_quad (quad, 0, 3, 2, 1);
	for (axis = 0; axis < 2; axis++)
	{
		g_auto(GStrv)                   parts = g_strsplit (graph, "AXIS", 2);
		g_autofree gchar               *text = g_strjoinv (axis == 0 ? "x" : "y", parts);
		g_autoptr(GError)               error = NULL;
		g_autoptr(LrgProceduralTexture) slope = lrg_procedural_texture_new_from_data (text, -1, &error);
		g_autoptr(GrlImage)             flat = NULL;
		g_autoptr(GrlImage)             mesh = NULL;
		const guint8                   *a;
		const guint8                   *b;

		g_assert_no_error (error);
		/* the same picture as the flat texture has in its middle */
		flat = lrg_procedural_texture_render_image (slope, LRG_PROCEDURAL_CHANNEL_NORMAL, 16, 16, &error);
		g_assert_no_error (error);
		mesh = lrg_procedural_texture_render_mesh_image (slope, quad, LRG_PROCEDURAL_CHANNEL_NORMAL, 16, 16, 0, &error);
		g_assert_no_error (error);
		a = grl_image_get_pixels (flat, NULL) + (8 * 16 + 8) * 4;
		b = grl_image_get_pixels (mesh, NULL) + (8 * 16 + 8) * 4;
		g_assert_cmpuint (a[axis], <, 90);
		for (i = 0; i < 3; i++)
			g_assert_cmpint (ABS ((gint) a[i] - (gint) b[i]), <=, 2);
	}
}

/* The colours a graph gives the strands of a coat follow `shaft`, `barb`
 * and `random`. */
static void
test_texture_on_groom (void)
{
	static const gchar              graph[] =
		"name: strands\n"
		"nodes:\n"
		"  - { id: s, type: layer, params: { name: shaft } }\n"
		"  - { id: b, type: layer, params: { name: barb } }\n"
		"  - { id: r, type: layer, params: { name: random } }\n"
		"  - { id: c, type: combine, inputs: { x: s.value, y: b.value, z: r.value } }\n"
		"  - { id: out, type: pbr_output, inputs: { albedo: c.xyz } }\n";
	g_autoptr(GError)               error = NULL;
	g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new_from_data (graph, -1, &error);
	g_autoptr(LrgMeshData)          skin = new_ball (1.0f);
	g_autoptr(LrgGroomCoat)         coat = new_coat (skin, LRG_GROOM_KIND_FEATHERS, 60);
	g_autoptr(LrgGroomCoat)         posed = NULL;
	g_autoptr(LrgMeshData)          mesh = NULL;
	g_autoptr(LrgInstanceSet)       set = NULL;
	g_autoptr(GrlImage)             card = NULL;
	const gfloat                   *color;
	const gfloat                   *uv;
	const gfloat                   *uv2;
	gfloat                          barb = 0.0f;
	guint                           i;

	g_assert_no_error (error);
	lrg_groom_coat_set_layer_texture (coat, 0, texture);
	g_assert_true (lrg_groom_coat_get_layer_texture (coat, 0) == texture);
	/* a posed coat keeps it */
	posed = lrg_groom_coat_pose (coat, skin, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_groom_coat_get_layer_texture (posed, 0) == texture);

	mesh = lrg_groom_coat_layer_to_mesh (posed, 0, LRG_GROOM_DETAIL_FULL);
	color = lrg_mesh_data_get_colors (mesh, NULL);
	uv = lrg_mesh_data_get_uvs (mesh, NULL);
	uv2 = lrg_mesh_data_get_uv2 (mesh, NULL);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), >, 1000);
	/* a graph's colours are display colours, a mesh's are linear */
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
	{
		g_assert_cmpfloat_with_epsilon (color[i * 4], powf (CLAMP (uv[i * 2], 0.0f, 1.0f), 2.2f), 1e-3f);
		g_assert_cmpfloat (color[i * 4 + 1], <=, 1.0f);
		g_assert_cmpfloat_with_epsilon (color[i * 4 + 2], powf (uv2[i * 2 + 1], 2.2f), 1e-3f);
		barb = MAX (barb, color[i * 4 + 1]);
	}
	g_assert_cmpfloat (barb, >, 0.99f);
	/* the layers were only there for the graph */
	g_assert_cmpuint (lrg_mesh_data_get_n_layers (mesh), ==, 0);

	/* instances: the colour is in the prototype, none beside it */
	set = lrg_groom_coat_layer_to_instances (coat, 0, LRG_GROOM_DETAIL_SIMPLE);
	g_assert_cmpfloat (lrg_instance_set_get_colors (set, NULL)[0], ==, 1.0f);
	g_assert_cmpfloat (lrg_mesh_data_get_colors (lrg_instance_set_get_prototype (set, 0), NULL)[0], <, 0.2f);

	/* the card's root is on the left, its tip on the right */
	card = lrg_groom_coat_bake_texture (coat, 0, 128, 32);
	save_image (card, "feather-card");
	{
		const guint8 *px = grl_image_get_pixels (card, NULL);
		guint         left = 0;
		guint         right = 0;

		for (i = 0; i < 32; i++)
		{
			left = MAX (left, px[(i * 128 + 20) * 4 + 3] > 200 ? px[(i * 128 + 20) * 4] : 0);
			right = MAX (right, px[(i * 128 + 100) * 4 + 3] > 200 ? px[(i * 128 + 100) * 4] : 0);
		}
		g_assert_cmpuint (left, >, 0);
		g_assert_cmpuint (right, >, left + 40);
	}
}

/* ==========================================================================
 * The path tracer
 * ========================================================================== */

static void
test_tracer_instance_set (void)
{
	g_autoptr(LrgMeshData)    skin = new_ball (1.0f);
	g_autoptr(LrgGroomCoat)   coat = new_coat (skin, LRG_GROOM_KIND_FEATHERS, 300);
	g_autoptr(LrgInstanceSet) set = lrg_groom_coat_layer_to_instances (coat, 0, LRG_GROOM_DETAIL_FULL);
	g_autoptr(LrgMeshData)    merged = lrg_instance_set_to_mesh (set);
	g_autoptr(LrgMaterial)    material = lrg_groom_coat_create_material (coat, 0, LRG_GROOM_DETAIL_FULL);
	g_autoptr(LrgPathTracer)  a = new_tracer (32);
	g_autoptr(LrgPathTracer)  b = new_tracer (32);
	gfloat                    moved[16];
	gfloat                    ca[3];
	gfloat                    cb[3];
	gfloat                    share_a;
	gfloat                    share_b;
	guint                     c;

	/* the same feathers as one mesh and as instances, half a unit up */
	lrg_math3d_identity (moved);
	moved[13] = 0.5f;
	g_assert_cmpuint (lrg_path_tracer_add_instance_set (a, set, G_OBJECT (material), moved), ==, 300);
	g_assert_cmpuint (lrg_path_tracer_get_n_instances (a), ==, 300);
	g_assert_cmpuint (lrg_path_tracer_get_n_meshes (a), ==, lrg_instance_set_get_n_prototypes (set));
	lrg_path_tracer_add_instance (b, lrg_path_tracer_add_mesh (b, merged), G_OBJECT (material), moved, NULL);
	set_view (a, 5.0f, 5.0f);
	set_view (b, 5.0f, 5.0f);
	share_a = mean_of (a, ca);
	share_b = mean_of (b, cb);
	g_assert_cmpfloat (share_a, >, 0.05f);
	g_assert_cmpfloat_with_epsilon (share_a, share_b, 0.01f);
	for (c = 0; c < 3; c++)
		g_assert_cmpfloat_with_epsilon (ca[c], cb[c], 0.03f);
}

static void
test_tracer_groom_world (void)
{
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgMeshData)   skin = new_ball (0.6f);
	g_autoptr(LrgGroomCoat)  coat = new_coat (skin, LRG_GROOM_KIND_FUR, 30000);
	g_autoptr(LrgMaterial)   green = lrg_material_new ();
	g_autoptr(LrgPathTracer) pt = new_tracer (16);
	LrgEntity3D             *body = add_mesh (world, "body", skin, NULL);
	LrgGroomComponent       *fur = add_component (body, lrg_groom_component_new (coat));
	gfloat                   bare[3];
	gfloat                   furry[3];
	gfloat                   share[2];
	guint                    i;

	/* the coat is seen, in the material it was given */
	lrg_material_set_base_color (green, 0.05f, 1.0f, 0.05f, 1.0f);
	lrg_material_set_double_sided (green, TRUE);
	lrg_groom_component_set_layer_material (fur, 0, green);
	set_view (pt, 5.0f, 2.5f);
	lrg_component_set_enabled (LRG_COMPONENT (fur), FALSE);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
	share[0] = mean_of (pt, bare);
	lrg_component_set_enabled (LRG_COMPONENT (fur), TRUE);
	lrg_path_tracer_clear (pt);
	g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 2);
	share[1] = mean_of (pt, furry);
	{
		g_autoptr(GrlImage) image = lrg_path_tracer_to_image (pt, LRG_TONEMAP_OPERATOR_NONE, 0.0f);

		save_image (image, "fur");
	}
	g_assert_cmpfloat (share[1], >, share[0]);
	g_assert_cmpfloat (bare[1] / bare[0], <, 1.1f);
	g_assert_cmpfloat (furry[1] / furry[0], >, 1.5f);

	/* the coat follows its body while the shutter is open */
	lrg_entity3d_set_position_xyz (body, 1.0f, 0.0f, 0.0f);
	g_assert_cmpuint (lrg_path_tracer_set_world_end (pt, world), ==, 2);
	lrg_entity3d_set_position_xyz (body, 0.0f, 0.0f, 0.0f);

	/* and the wind bends it */
	{
		const gfloat *d;
		gdouble       before = 0.0;
		gdouble       after = 0.0;
		guint         pass;
		guint         k;

		for (pass = 0; pass < 2; pass++)
		{
			gfloat  mean[3];
			gdouble sum = 0.0;
			gdouble at = 0.0;

			lrg_groom_component_set_wind (fur, pass == 0 ? 0.0f : 4.0f, 0.0f, 0.0f);
			for (i = 0; i < 200; i++)
				lrg_component_update (LRG_COMPONENT (fur), 1.0f / 60.0f);
			lrg_path_tracer_clear (pt);
			lrg_path_tracer_add_world (pt, world);
			mean_of (pt, mean);
			d = lrg_hdr_canvas_get_data (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR), NULL);
			for (k = 0; k < W * H; k++)
			{
				sum += d[k * 4 + 3];
				at += d[k * 4 + 3] * (k % W);
			}
			*(pass == 0 ? &before : &after) = at / sum;
		}
		g_assert_cmpfloat (after, >, before + 0.05);
	}
}

/* What the physical camera says is what the tracer's lens does. */
static void
test_tracer_shot (void)
{
	g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
	g_autoptr(LrgPathTracer) pt = new_tracer (512);
	g_autoptr(LrgMeshData)   dot = lrg_mesh_data_new ();
	g_autoptr(LrgMaterial)   glow = lrg_material_new ();
	LrgEntity3D             *camera = add_entity (world, "camera", 0.0f, 0.0f, 10.0f);
	LrgPhysicalCamera       *physical;
	LrgCameraShot            shot;
	gint                     box[4];
	gint                     x;
	gint                     y;

	add_component (camera, lrg_camera_component_new ());
	physical = add_component (camera, lrg_physical_camera_new ());
	g_object_set (physical, "focal-length", 50.0f, "f-number", 0.5f, "focus-distance", 4.0f, "meters-per-unit", 0.1f, NULL);
	lrg_camera_shot_init_from_entity (&shot, camera, W, H, 0.0f);
	lrg_path_tracer_set_shot (pt, &shot, NULL);
	g_assert_cmpfloat (lrg_camera_shot_get_lens_radius (&shot), >, 0.0f);
	g_assert_cmpfloat_with_epsilon (lrg_path_tracer_get_lens_radius (pt), lrg_camera_shot_get_lens_radius (&shot), 1e-4f);

	/* an anamorphic lens: the blur of a point is twice as tall as wide */
	shot.squeeze = 2.0f;
	lrg_path_tracer_set_shot (pt, &shot, NULL);
	lrg_material_set_shading_model (glow, LRG_SHADING_MODEL_UNLIT);
	lrg_material_set_double_sided (glow, TRUE);
	lrg_mesh_data_add_vertex (dot, -0.01f, -0.01f, 0.0f);
	lrg_mesh_data_add_vertex (dot, 0.01f, -0.01f, 0.0f);
	lrg_mesh_data_add_vertex (dot, 0.01f, 0.01f, 0.0f);
	lrg_mesh_data_add_vertex (dot, -0.01f, 0.01f, 0.0f);
	lrg_mesh_data_add_quad (dot, 0, 1, 2, 3);
	lrg_path_tracer_add_instance (pt, lrg_path_tracer_add_mesh (pt, dot), G_OBJECT (glow), NULL, NULL);
	lrg_path_tracer_settings_set_size (lrg_path_tracer_get_settings (pt), 96, 64);
	g_object_set (lrg_path_tracer_get_settings (pt), "samples", 2048u, NULL);
	{
		g_autoptr(GError) error = NULL;

		g_assert_true (lrg_path_tracer_render (pt, NULL, &error));
		g_assert_no_error (error);
	}
	box[0] = box[1] = 1000;
	box[2] = box[3] = -1;
	for (y = 0; y < 64; y++)
		for (x = 0; x < 96; x++)
		{
			gfloat px[4];

			lrg_hdr_canvas_get_pixel (lrg_path_tracer_get_canvas (pt, LRG_PATH_TRACER_OUTPUT_COLOR), x, y, px);
			if (px[3] <= 0.0f)
				continue;
			box[0] = MIN (box[0], x);
			box[1] = MIN (box[1], y);
			box[2] = MAX (box[2], x);
			box[3] = MAX (box[3], y);
		}
	g_assert_cmpint (box[3] - box[1], >, 8);
	g_assert_cmpfloat ((gfloat) (box[3] - box[1]) / (box[2] - box[0]), >, 1.5f);
	g_assert_cmpfloat ((gfloat) (box[3] - box[1]) / (box[2] - box[0]), <, 2.6f);

	/* a world's camera brings its lens along; a pinhole does not */
	{
		g_autoptr(LrgPathTracer) from_world = new_tracer (1);

		lrg_world3d_set_active_camera (world, LRG_CAMERA (lrg_camera_component_get_camera (
			LRG_CAMERA_COMPONENT (lrg_entity3d_get_component (camera, LRG_TYPE_CAMERA_COMPONENT)))));
		lrg_path_tracer_add_world (from_world, world);
		g_assert_cmpfloat_with_epsilon (lrg_path_tracer_get_lens_radius (from_world),
		                                lrg_camera_shot_get_lens_radius (&shot), 1e-4f);
	}
	shot.f_number = 0.0f;
	lrg_path_tracer_set_shot (pt, &shot, NULL);
	g_assert_cmpfloat (lrg_path_tracer_get_lens_radius (pt), ==, 0.0f);
}

/* The water of the game: all its waves and what it absorbs. */
static void
test_tracer_water (void)
{
	g_autoptr(LrgWaterSurface)    surface = lrg_water_surface_new ();
	g_autoptr(LrgPathTracerWater) water = lrg_path_tracer_water_new (0.0f);
	LrgWaterWave                  extra[2];
	guint                         n = lrg_water_surface_get_wave_count (surface);

	memset (extra, 0, sizeof extra);
	extra[0].direction[0] = 1.0f;
	extra[0].amplitude = 0.2f;
	extra[0].wavelength = 4.0f;
	extra[0].speed = 1.0f;
	extra[1] = extra[0];
	extra[1].amplitude = 0.1f;
	extra[1].wavelength = 2.0f;
	lrg_water_surface_set_extra_waves (surface, extra, 2);
	g_assert_cmpuint (lrg_path_tracer_water_add_surface_waves (water, surface), ==, n + 2);
	g_assert_cmpuint (lrg_path_tracer_water_get_n_waves (water), ==, n + 2);

	/* deep clear water that keeps blue */
	{
		g_autoptr(LrgWorld3D)    world = lrg_world3d_new ();
		g_autoptr(LrgWaterBody)  body = lrg_water_body_new (LRG_WATER_BODY_PLANE);
		g_autoptr(LrgPathTracer) pt = new_tracer (64);
		g_autoptr(LrgMeshData)   floor_mesh = lrg_mesh_data_new ();
		g_autoptr(LrgMaterial)   dark = lrg_material_new ();
		LrgEntity3D             *pond = add_entity (world, "pond", 0.0f, 0.0f, 0.0f);
		LrgWaterComponent       *wc = add_component (pond, lrg_water_component_new ());
		LrgEntity3D             *ground;
		LrgWorld3DView           v;
		GrlColor                 black = { 0, 0, 0, 255 };
		gfloat                   up[3] = { 0.0f, 1.0f, 0.0f };
		gfloat                   seen[3];
		guint                    i;

		lrg_water_body_set_size (body, 40.0f, 40.0f);
		lrg_water_body_set_wave_scale (body, 0.0f);
		lrg_water_body_set_colors (body, &black, &black, &black);
		lrg_water_component_set_body (wc, body);
		g_object_set (wc, "absorption-r", 1.0f, "absorption-g", 0.2f, NULL);
		for (i = 0; i < 4; i++)
		{
			guint at = lrg_mesh_data_add_vertex (floor_mesh, i == 1 || i == 2 ? 20.0f : -20.0f, 0.0f, i > 1 ? 20.0f : -20.0f);

			lrg_mesh_data_set_vertex (floor_mesh, LRG_MESH_ATTRIBUTE_NORMAL, at, up);
		}
		lrg_mesh_data_add_quad (floor_mesh, 0, 3, 2, 1);
		/* grey: little light goes down and up twice */
		lrg_material_set_base_color (dark, 0.5f, 0.5f, 0.5f, 1.0f);
		ground = add_mesh (world, "floor", floor_mesh, dark);
		lrg_entity3d_set_position_xyz (ground, 0.0f, -1.0f, 0.0f);
		lrg_world3d_view_init (&v, W, H);
		v.position[0] = v.position[2] = 0.0f;
		v.position[1] = 5.0f;
		v.target[0] = v.target[1] = v.target[2] = 0.0f;
		v.up[0] = v.up[1] = 0.0f;
		v.up[2] = -1.0f;
		v.orthographic = TRUE;
		v.ortho_height = 2.0f;
		lrg_path_tracer_set_view (pt, &v, NULL);
		lrg_path_tracer_add_world (pt, world);
		mean_of (pt, seen);
		/* a unit down and at least a unit up again, and 2 % off the surface */
		g_assert_cmpfloat (seen[0] / seen[2], <, 0.3f);
		g_assert_cmpfloat (seen[0] / seen[2], >, 0.05f);
		g_assert_cmpfloat (seen[1] / seen[2], <, 0.75f);
		g_assert_cmpfloat (seen[1] / seen[2], >, 0.5f);
	}
}

/* ==========================================================================
 * Films
 * ========================================================================== */

typedef struct
{
	LrgWorld3D       *world;
	LrgEntity3D      *ball;
	LrgEntity3D      *camera;
	LrgSequence      *sequence;
	GPtrArray        *frames;       /* GrlImage */
} Film;

static void
on_frame (LrgCinematicRenderer *film,
          guint                 number,
          GrlImage             *image,
          gpointer              user_data)
{
	g_ptr_array_add (((Film *) user_data)->frames, grl_image_copy (image));
}

static void
film_set_up (Film *f)
{
	g_autoptr(LrgMeshData)      ball = new_ball (0.6f);
	g_autoptr(LrgSequenceTrack) move = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_TRANSFORM, "move");
	LrgSequenceCurve           *x;

	f->world = lrg_world3d_new ();
	f->ball = add_mesh (f->world, "ball", ball, NULL);
	f->camera = add_entity (f->world, "camera", 0.0f, 0.0f, 6.0f);
	add_component (f->camera, lrg_camera_component_new ());
	add_component (f->camera, lrg_physical_camera_new ());
	g_object_set (lrg_physical_camera_from_entity (f->camera), "f-number", 22.0f, "focus-distance", 6.0f,
	              "focal-length", 50.0f, "shutter-angle", 180.0f, NULL);
	f->sequence = lrg_sequence_new ();
	lrg_sequence_set_length (f->sequence, 1.0f);
	lrg_sequence_set_fps (f->sequence, 4.0f);
	lrg_entity3d_add_tag (f->ball, "ball");
	lrg_sequence_track_set_binding (move, "ball");
	x = lrg_sequence_track_ensure_channel_curve (move, LRG_SEQUENCE_CHANNEL_LOCATION_X);
	lrg_sequence_curve_set_key (x, 0.0f, -1.5f, LRG_SEQUENCE_TANGENT_LINEAR);
	lrg_sequence_curve_set_key (x, 1.0f, 1.5f, LRG_SEQUENCE_TANGENT_LINEAR);
	lrg_sequence_add_track (f->sequence, move);
	f->frames = g_ptr_array_new_with_free_func (g_object_unref);
}

static void
film_tear_down (Film *f)
{
	g_ptr_array_unref (f->frames);
	g_object_unref (f->sequence);
	g_object_unref (f->world);
}

static void
film_shoot (Film                       *f,
            LrgPathTracerFrameRenderer *renderer,
            guint                       motion,
            guint                       lens)
{
	g_autoptr(LrgCinematicRenderer) film = lrg_cinematic_renderer_new (f->world, f->sequence, LRG_FRAME_RENDERER (renderer));
	g_autoptr(GError)               error = NULL;

	g_ptr_array_set_size (f->frames, 0);
	lrg_cinematic_renderer_set_size (film, W, H);
	lrg_cinematic_renderer_set_camera (film, f->camera);
	lrg_cinematic_renderer_set_samples (film, motion, lens);
	g_signal_connect (film, "frame-rendered", G_CALLBACK (on_frame), f);
	g_assert_true (lrg_cinematic_renderer_begin (film, NULL, &error));
	g_assert_no_error (error);
	while (lrg_cinematic_renderer_step (film, &error))
		;
	g_assert_no_error (error);
	g_assert_true (lrg_cinematic_renderer_finish (film, &error));
	g_assert_no_error (error);
}

/* The mean of a picture in linear light, where the light is, and how many
 * columns of the middle row are lit. */
static gdouble
picture_light (GrlImage *image,
               gdouble  *out_x,
               guint    *out_columns)
{
	const guint8 *px = grl_image_get_pixels (image, NULL);
	gdouble       sum = 0.0;
	gdouble       at = 0.0;
	guint         i;

	*out_columns = 0;
	for (i = 0; i < W * H; i++)
	{
		gdouble v = pow (px[i * 4 + 1] / 255.0, 2.2);

		sum += v;
		at += v * (i % W);
		if (i / W == H / 2 && px[i * 4 + 1] > 0)
			(*out_columns)++;
	}
	*out_x = at / MAX (sum, 1e-9);
	return sum / (W * H);
}

static void
test_film (void)
{
	g_autoptr(LrgPathTracerFrameRenderer) renderer = lrg_path_tracer_frame_renderer_new (NULL);
	LrgPathTracer                        *tracer = lrg_path_tracer_frame_renderer_get_tracer (renderer);
	Film                                  f;
	g_autoptr(GrlImage)                   first = NULL;
	gdouble                               x[4];
	gdouble                               light;
	gdouble                               other;
	gdouble                               at;
	guint                                 sharp;
	guint                                 blurred;
	guint                                 i;

	film_set_up (&f);
	add_component (add_entity (f.world, "sun", 0.0f, 0.0f, 5.0f),
	               lrg_light_component_new_with_kind (LRG_LIGHT3D_DIRECTIONAL));
	g_object_set (lrg_path_tracer_frame_renderer_get_settings (renderer), "samples", 16u, "denoise", FALSE,
	              "threads", 4u, NULL);
	g_assert_cmpint (lrg_path_tracer_frame_renderer_get_tonemap (renderer), ==, LRG_TONEMAP_OPERATOR_ACES);
	lrg_path_tracer_frame_renderer_set_tonemap (renderer, LRG_TONEMAP_OPERATOR_NONE);
	/* a world without a sky gets the one the engine draws, unless told not to */
	g_assert_nonnull (lrg_path_tracer_frame_renderer_get_environment (renderer));
	lrg_path_tracer_frame_renderer_set_environment (renderer, NULL);
	g_assert_null (lrg_path_tracer_frame_renderer_get_environment (renderer));

	/* no window; the ball crosses the picture */
	film_shoot (&f, renderer, 1, 1);
	g_assert_cmpuint (f.frames->len, ==, 4);
	for (i = 0; i < 4; i++)
	{
		light = picture_light (g_ptr_array_index (f.frames, i), &x[i], &sharp);
		g_assert_cmpfloat (light, >, 0.005);
		if (i > 0)
			g_assert_cmpfloat (x[i], >, x[i - 1] + 2.0);
	}
	light = picture_light (g_ptr_array_index (f.frames, 1), &at, &sharp);
	first = g_object_ref (g_ptr_array_index (f.frames, 1));
	save_image (first, "film-frame");
	/* nothing of the film stays behind */
	g_assert_cmpuint (lrg_path_tracer_get_n_instances (tracer), ==, 0);

	/* the same film again is the same film */
	film_shoot (&f, renderer, 1, 1);
	g_assert_cmpmem (grl_image_get_pixels (first, NULL), W * H * 4,
	                 grl_image_get_pixels (g_ptr_array_index (f.frames, 1), NULL), W * H * 4);

	/* an open shutter blurs what moves and keeps the light */
	film_shoot (&f, renderer, 8, 1);
	other = picture_light (g_ptr_array_index (f.frames, 1), &at, &blurred);
	save_image (g_ptr_array_index (f.frames, 1), "film-blurred");
	g_assert_cmpuint (blurred, >, sharp + 1);
	g_assert_cmpfloat_with_epsilon (other / light, 1.0, 0.1);

	/* a stop less is half the light */
	g_object_set (lrg_physical_camera_from_entity (f.camera), "exposure-compensation", -1.0f, NULL);
	film_shoot (&f, renderer, 1, 2);
	other = picture_light (g_ptr_array_index (f.frames, 1), &at, &blurred);
	g_assert_cmpfloat_with_epsilon (other / light, 0.5, 0.05);
	film_tear_down (&f);
}

/* An image sequence made with other settings cannot be continued. */
static void
test_film_resume_checks_settings (void)
{
	g_autoptr(LrgPathTracerFrameRenderer) renderer = lrg_path_tracer_frame_renderer_new (NULL);
	g_autoptr(LrgCinematicRenderer)       film = NULL;
	g_autoptr(GError)                     error = NULL;
	g_autofree gchar                     *dir = g_dir_make_tmp ("lrg-studio-XXXXXX", &error);
	Film                                  f;
	const gchar                          *name;
	GDir                                 *open;

	g_assert_no_error (error);
	film_set_up (&f);
	g_object_set (lrg_path_tracer_frame_renderer_get_settings (renderer), "samples", 1u, "denoise", FALSE, NULL);
	film = lrg_cinematic_renderer_new (f.world, f.sequence, LRG_FRAME_RENDERER (renderer));
	lrg_cinematic_renderer_set_size (film, W, H);
	lrg_cinematic_renderer_set_camera (film, f.camera);
	g_assert_true (lrg_cinematic_renderer_render_images (film, dir, "f%02d", LRG_REEL_IMAGE_FORMAT_PNG, FALSE, NULL,
	                                                     &error));
	g_assert_no_error (error);
	g_object_set (lrg_path_tracer_frame_renderer_get_settings (renderer), "max-bounces", 2u, NULL);
	g_assert_false (lrg_cinematic_renderer_render_images (film, dir, "f%02d", LRG_REEL_IMAGE_FORMAT_PNG, TRUE, NULL,
	                                                      &error));
	g_assert_error (error, LRG_CINEMATIC_ERROR, LRG_CINEMATIC_ERROR_RESUME);
	open = g_dir_open (dir, 0, NULL);
	while ((name = g_dir_read_name (open)) != NULL)
	{
		g_autofree gchar *path = g_build_filename (dir, name, NULL);

		g_unlink (path);
	}
	g_dir_close (open);
	g_rmdir (dir);
	g_clear_object (&film);
	film_tear_down (&f);
}

/* ==========================================================================
 * Sprites
 * ========================================================================== */

static void
test_bake_groomed_entity (void)
{
	g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
	g_autoptr(LrgMeshData)    skin = new_ball (0.6f);
	g_autoptr(LrgGroomCoat)   coat = new_coat (skin, LRG_GROOM_KIND_FEATHERS, 500);
	g_autoptr(LrgSpriteBaker) baker = lrg_sprite_baker_new ();
	g_autoptr(LrgPalette)     palette = NULL;
	g_autoptr(LrgPalette)     used = NULL;
	g_autoptr(LrgSpriteSheet) bald = NULL;
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(GError)         error = NULL;
	LrgEntity3D              *bird = add_mesh (world, "bird", skin, NULL);
	LrgGroomComponent        *groom = add_component (bird, lrg_groom_component_new (coat));
	guint                     filled[2] = { 0, 0 };
	guint                     pass;
	gint                      i;

	lrg_sprite_baker_set_directions (baker, 1);
	palette = lrg_palette_new_builtin ("studio16", &error);
	g_assert_no_error (error);
	g_assert_true (lrg_sprite_baker_set_palette (baker, palette, &error));
	g_object_set (baker, "pixels-per-unit", 24.0f, "outline", LRG_PIXEL_OUTLINE_SELECTIVE_OUTER, NULL);
	for (pass = 0; pass < 2; pass++)
	{
		LrgSpriteSheet **out = pass == 0 ? &bald : &sheet;
		GrlImage        *image;
		const guint8    *px;
		gint             n;

		lrg_component_set_enabled (LRG_COMPONENT (groom), pass == 1);
		g_assert_cmpuint (lrg_sprite_baker_set_entity (baker, bird), ==, pass + 1);
		*out = lrg_sprite_baker_bake (baker, "bird", NULL, &error);
		g_assert_no_error (error);
		image = lrg_sprite_baker_get_image (baker);
		save_image (image, pass == 0 ? "sprite-bald" : "sprite-feathered");
		px = grl_image_get_pixels (image, NULL);
		n = grl_image_get_width (image) * grl_image_get_height (image);
		for (i = 0; i < n; i++)
		{
			GrlColor c = { px[i * 4], px[i * 4 + 1], px[i * 4 + 2], 255 };
			GrlColor entry;
			gint     nearest;

			if (px[i * 4 + 3] == 0)
				continue;
			filled[pass]++;
			/* only colours of the palette */
			nearest = lrg_palette_find_nearest (palette, &c);
			g_assert_cmpint (nearest, >=, 0);
			g_assert_true (lrg_palette_get_color (palette, (guint) nearest, &entry));
			g_assert_true (entry.r == c.r && entry.g == c.g && entry.b == c.b);
		}
	}
	/* the feathers lie around the body */
	g_assert_cmpuint (filled[1], >, filled[0] * 21 / 20);
	used = lrg_sprite_baker_get_palette (baker);
	g_assert_cmpuint (lrg_palette_get_n_colors (used), ==, 16);
}

/* A coat on a skinned body takes the bones along, in the baker and in a
 * file. */
static void
test_groom_with_bones (void)
{
	static const guint16      joint[4] = { 0, 0, 0, 0 };
	static const gfloat       one[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgMeshData)    skin = new_ball (0.5f);
	g_autoptr(LrgGroomCoat)   coat = NULL;
	g_autoptr(LrgMeshData)    fur = NULL;
	g_autoptr(LrgMeshData)    whole = NULL;
	g_autoptr(LrgSkeleton)    skeleton = lrg_skeleton_new ();
	g_autoptr(LrgBone)        root = lrg_bone_new ("root", 0);
	g_autoptr(LrgSpriteBaker) baker = lrg_sprite_baker_new ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(LrgGltfWriter)  writer = lrg_gltf_writer_new ();
	g_autoptr(GBytes)         glb = NULL;
	g_autoptr(LrgGltfGeometry) geometry = NULL;
	g_autoptr(LrgMeshData)    read = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     index;
	guint                     i;

	for (i = 0; i < lrg_mesh_data_get_n_vertices (skin); i++)
		lrg_mesh_data_set_vertex_skin (skin, i, joint, one);
	lrg_skeleton_add_bone (skeleton, root);
	coat = new_coat (skin, LRG_GROOM_KIND_FUR, 300);
	fur = lrg_groom_coat_to_mesh (coat, LRG_GROOM_DETAIL_SIMPLE);
	g_assert_true (lrg_mesh_data_has_attribute (fur, LRG_MESH_ATTRIBUTE_JOINTS));
	whole = lrg_mesh_data_copy (skin);
	lrg_mesh_data_append (whole, fur, NULL);
	g_assert_true (lrg_mesh_data_validate (whole, &error));
	g_assert_no_error (error);

	lrg_sprite_baker_set_mesh_data (baker, whole, skeleton);
	lrg_sprite_baker_set_directions (baker, 1);
	sheet = lrg_sprite_baker_bake (baker, "ball", NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_sprite_sheet_get_frame_count (sheet), ==, 1);

	index = lrg_gltf_writer_add_mesh (writer, "ball", whole, NULL);
	lrg_gltf_writer_set_mesh_skeleton (writer, index, (gint) lrg_gltf_writer_add_skeleton (writer, skeleton));
	glb = lrg_gltf_writer_to_glb (writer, &error);
	g_assert_no_error (error);
	{
		g_autofree gchar *dir = g_dir_make_tmp ("lrg-studio-XXXXXX", &error);
		g_autofree gchar *path = g_build_filename (dir, "ball.glb", NULL);

		g_assert_true (g_file_set_contents (path, g_bytes_get_data (glb, NULL), (gssize) g_bytes_get_size (glb), &error));
		geometry = lrg_gltf_geometry_new_from_file (path, &error);
		g_unlink (path);
		g_rmdir (dir);
	}
	g_assert_no_error (error);
	read = lrg_mesh_data_new_from_gltf_geometry (geometry, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (read), ==, lrg_mesh_data_get_n_triangles (whole));
}

/* ==========================================================================
 * Generated pictures
 * ========================================================================== */

/* A small sprite as an image model draws it: large soft pixels, noise, a
 * plain background. */
static GrlImage *
fake_generation (const guint8 *art,
                 guint         size,
                 guint         scale)
{
	const guint        edge = (size + 4) * scale;
	g_autofree guint8 *px = g_malloc ((gsize) edge * edge * 4);
	g_autoptr(GRand)   random = g_rand_new_with_seed (7);
	guint              x;
	guint              y;
	guint              c;

	for (y = 0; y < edge; y++)
		for (x = 0; x < edge; x++)
		{
			guint         ax = x / scale;
			guint         ay = y / scale;
			const guint8 *from = NULL;
			guint8        magenta[4] = { 255, 0, 255, 255 };

			if (ax >= 2 && ay >= 2 && ax < size + 2 && ay < size + 2)
				from = art + ((ay - 2) * size + ax - 2) * 4;
			if (from == NULL || from[3] == 0)
				from = magenta;
			for (c = 0; c < 3; c++)
			{
				gint noisy = (gint) from[c] + g_rand_int_range (random, -6, 7);

				px[((gsize) y * edge + x) * 4 + c] = (guint8) CLAMP (noisy, 0, 255);
			}
			px[((gsize) y * edge + x) * 4 + 3] = 255;
		}
	return grl_image_new_from_pixels ((gint) edge, (gint) edge, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, px);
}

static void
test_generated_pixel_art (void)
{
	enum { SIZE = 16 };
	static const guint8        colors[3][3] = { { 200, 60, 40 }, { 60, 160, 70 }, { 40, 60, 150 } };
	guint8                     art[SIZE * SIZE * 4];
	g_autoptr(GrlImage)        raw = NULL;
	g_autoptr(GrlImage)        native = NULL;
	g_autoptr(GrlImage)        doubled = NULL;
	g_autoptr(GrlImage)        small = NULL;
	g_autoptr(GrlImage)        grey = NULL;
	g_autoptr(LrgAssetCleanup) cleanup = lrg_asset_cleanup_new_for_kind (LRG_ASSET_KIND_SPRITE);
	g_autoptr(LrgAssetCleanup) copy = NULL;
	g_autoptr(LrgPalette)      four = NULL;
	g_autoptr(GError)          error = NULL;
	const guint8              *px;
	guint                      wrong = 0;
	guint                      x;
	guint                      y;

	/* a round creature with stripes and an eye, filling its square */
	memset (art, 0, sizeof art);
	for (y = 0; y < SIZE; y++)
		for (x = 0; x < SIZE; x++)
			if (hypot (x - 7.5, y - 7.5) < 8.0)
			{
				memcpy (art + (y * SIZE + x) * 4, colors[(x / 3 + y / 5) % 3], 3);
				art[(y * SIZE + x) * 4 + 3] = 255;
			}
	raw = fake_generation (art, SIZE, 12);
	save_image (raw, "generated");
	g_object_set (cleanup, "pixel-art", TRUE, "pixel-colors", 8u, "padding", 0u, NULL);

	/* back to the very pixels it was drawn from */
	native = lrg_asset_cleanup_apply (cleanup, raw, 0, 0, &error);
	g_assert_no_error (error);
	save_image (native, "generated-clean");
	g_assert_cmpint (grl_image_get_width (native), ==, SIZE);
	g_assert_cmpint (grl_image_get_height (native), ==, SIZE);
	px = grl_image_get_pixels (native, NULL);
	for (x = 0; x < SIZE * SIZE; x++)
	{
		if ((px[x * 4 + 3] != 0) != (art[x * 4 + 3] != 0))
			wrong++;
		else if (art[x * 4 + 3] != 0 && (ABS (px[x * 4] - art[x * 4]) > 8 || ABS (px[x * 4 + 1] - art[x * 4 + 1]) > 8 ||
		                                 ABS (px[x * 4 + 2] - art[x * 4 + 2]) > 8))
			wrong++;
	}
	g_assert_cmpuint (wrong, <=, 2);

	/* a larger size keeps square pixels of one size, with room around */
	doubled = lrg_asset_cleanup_apply (cleanup, raw, 40, 40, &error);
	g_assert_no_error (error);
	g_assert_cmpint (grl_image_get_width (doubled), ==, 40);
	px = grl_image_get_pixels (doubled, NULL);
	for (y = 0; y < 40; y += 2)
		for (x = 0; x < 40; x += 2)
			g_assert_cmpmem (px + (y * 40 + x) * 4, 4, px + ((y + 1) * 40 + x + 1) * 4, 4);
	g_assert_cmpuint (px[3], ==, 0);

	/* a smaller one is drawn with fewer pixels, not blurred */
	small = lrg_asset_cleanup_apply (cleanup, raw, 8, 8, &error);
	g_assert_no_error (error);
	g_assert_cmpint (grl_image_get_width (small), ==, 8);
	px = grl_image_get_pixels (small, NULL);
	for (x = 0; x < 64; x++)
		g_assert_true (px[x * 4 + 3] == 0 || px[x * 4 + 3] == 255);

	/* the colours of a game's palette, also from a copy of the clean-up */
	four = lrg_palette_new_builtin ("gray4", &error);
	g_assert_no_error (error);
	lrg_asset_cleanup_set_palette (cleanup, four);
	lrg_palette_clear (four);
	copy = lrg_asset_cleanup_copy (cleanup);
	grey = lrg_asset_cleanup_apply (copy, raw, 0, 0, &error);
	g_assert_no_error (error);
	px = grl_image_get_pixels (grey, NULL);
	for (x = 0; x < SIZE * SIZE; x++)
		if (px[x * 4 + 3] != 0)
			g_assert_true (px[x * 4] == px[x * 4 + 1] && px[x * 4] == px[x * 4 + 2]);
}

/* ==========================================================================
 * Files
 * ========================================================================== */

/* An OBJ is read back as it was written, and a level's shows up in the path
 * tracer without a window. */
static void
test_obj (void)
{
	static const gchar     text[] =
		"# two walls and a roof \\\n still the comment\n"
		"v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0 1\nv 0.5 2 0 1 0 0\n"
		"g wall\nusemtl brick\nf 1 2 \\\r\n 3 4\n"
		"usemtl tin\nf -3 -1 -2\nl 1 2\n";
	static const gchar    *broken[] = {
		"v 0 0\nf 1 1 1\n", "v 0 0 0\nf 1 2 3\n", "v 0 0 0\nf 1 1 -2\n", "v 0 0 0\nf 1/1 1/1 1/1\n",
		"v 0 0 nan\n", "v 0 0 0\nf 1 1\n", "v 0 0 0\nf 1 1 99999999999999999999\n", "v 0 0 0\nf 1x 1 1\n", "", "v 0 0 0"
	};
	g_autoptr(LrgMeshData) vase = new_vase ();
	g_autoptr(LrgMeshData) again = NULL;
	g_autoptr(LrgMeshData) house = NULL;
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *dir = g_dir_make_tmp ("lrg-studio-XXXXXX", &error);
	g_autofree gchar      *path = g_build_filename (dir, "thing.obj", NULL);
	g_autofree gchar      *mtl = g_build_filename (dir, "thing.mtl", NULL);
	const gchar           *name = NULL;
	guint                  slot = 0;
	gsize                  n = 0;
	guint                  i;
	guint                  c;

	g_assert_true (lrg_mesh_data_save_obj (vase, path, NULL, 0, &error));
	g_assert_no_error (error);
	again = lrg_mesh_data_new_from_obj (path, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_mesh_data_validate (again, NULL));
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (again), ==, lrg_mesh_data_get_n_triangles (vase));
	for (i = 0; i < lrg_mesh_data_get_n_triangles (vase) * 3; i++)
	{
		guint a = lrg_mesh_data_get_indices (vase, NULL)[i];
		guint b = lrg_mesh_data_get_indices (again, NULL)[i];

		for (c = 0; c < 3; c++)
		{
			g_assert_cmpfloat (lrg_mesh_data_get_positions (vase, NULL)[a * 3 + c], ==,
			                   lrg_mesh_data_get_positions (again, NULL)[b * 3 + c]);
			g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_normals (vase, NULL)[a * 3 + c],
			                                lrg_mesh_data_get_normals (again, NULL)[b * 3 + c], 1e-5f);
			if (c < 2)
				g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_uvs (vase, NULL)[a * 2 + c],
				                                lrg_mesh_data_get_uvs (again, NULL)[b * 2 + c], 1e-5f);
		}
	}

	g_assert_true (g_file_set_contents (path, text, -1, &error));
	house = lrg_mesh_data_new_from_obj (path, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (house), ==, 3);
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (house), ==, 2);
	g_assert_true (lrg_mesh_data_get_submesh (house, 1, &name, &slot, NULL, &n));
	g_assert_cmpstr (name, ==, "wall");
	g_assert_cmpuint (slot, ==, 1);
	g_assert_cmpuint (n, ==, 3);
	g_assert_cmpstr (lrg_mesh_data_get_material_slot_name (house, 1), ==, "tin");
	for (i = 0; i < G_N_ELEMENTS (broken); i++)
	{
		g_assert_true (g_file_set_contents (path, broken[i], -1, NULL));
		g_assert_null (lrg_mesh_data_new_from_obj (path, &error));
		g_assert_true (error != NULL && error->domain == LRG_MESH_DATA_ERROR);
		g_clear_error (&error);
	}

	/* the sprite baker takes it too */
	{
		g_autoptr(LrgSpriteBaker) baker = lrg_sprite_baker_new ();

		g_assert_false (lrg_sprite_baker_set_model_file (baker, path, &error));
		g_clear_error (&error);
		g_assert_true (g_file_set_contents (path, text, -1, NULL));
		g_assert_true (lrg_sprite_baker_set_model_file (baker, path, &error));
		g_assert_no_error (error);
	}

	/* a component with a path relative to the level */
	{
		g_autoptr(LrgWorld3D)     world = lrg_world3d_new ();
		g_autoptr(LrgPathTracer)  pt = new_tracer (1);
		LrgMeshRendererComponent *mr = add_component (add_entity (world, "vase", 0.0f, 0.0f, 0.0f),
		                                              lrg_mesh_renderer_component_new ());

		g_assert_true (lrg_mesh_data_save_obj (vase, path, NULL, 0, &error));
		lrg_mesh_renderer_component_set_mesh_asset (mr, "thing.obj");
		lrg_path_tracer_set_base_dir (pt, dir);
		g_assert_cmpstr (lrg_path_tracer_get_base_dir (pt), ==, dir);
		g_assert_cmpuint (lrg_path_tracer_add_world (pt, world), ==, 1);
		g_assert_cmpuint (lrg_path_tracer_get_n_triangles (pt), ==, lrg_mesh_data_get_n_triangles (vase));
	}
	g_unlink (path);
	g_unlink (mtl);
	g_rmdir (dir);
}

/* ==========================================================================
 * Drawn by the engine
 * ========================================================================== */

/* A coat with a texture, seen through a lens that is focused on it: the
 * blur finds the strands in the depth of the frame. */
static void
test_gpu_groom_depth_of_field (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgMeshData)        skin = NULL;
	g_autoptr(LrgGroomCoat)       coat = NULL;
	g_autoptr(LrgPostProcessor)   post = NULL;
	g_autoptr(LrgDepthOfField)    dof = NULL;
	g_autoptr(GrlImage)           sharp = NULL;
	g_autoptr(GrlImage)           focused = NULL;
	g_autoptr(GrlImage)           away = NULL;
	LrgEntity3D                  *ball;
	LrgGroomComponent            *groom;
	LrgWorld3DView                view;
	static GrlWindow             *window = NULL;
	gdouble                       near_error = 0.0;
	gdouble                       far_error = 0.0;
	const guint8                 *a;
	const guint8                 *b;
	const guint8                 *c;
	guint                         i;

	if (g_getenv ("DISPLAY") == NULL && g_getenv ("WAYLAND_DISPLAY") == NULL)
	{
		g_test_skip ("No display available (headless environment)");
		return;
	}
	if (window == NULL)
	{
		grl_window_set_config_flags (GRL_FLAG_WINDOW_HIDDEN);
		window = grl_window_new (320, 240, "test-studio");
	}
	world = lrg_world3d_new ();
	renderer = lrg_world3d_renderer_new ();
	skin = new_ball (0.8f);
	coat = new_coat (skin, LRG_GROOM_KIND_FUR, 6000);
	ball = add_mesh (world, "ball", skin, NULL);
	groom = add_component (ball, lrg_groom_component_new (coat));
	g_object_set (groom, "best-detail", LRG_GROOM_DETAIL_FULL, "card-distance", 100.0f, "simple-distance", 200.0f, NULL);
	lrg_groom_component_set_wind (groom, 0.4f, 0.0f, 0.0f);
	for (i = 0; i < 200; i++)
		lrg_component_update (LRG_COMPONENT (groom), 1.0f / 60.0f);
	add_component (add_entity (world, "lamp", 2.0f, 4.0f, 4.0f), lrg_light_component_new ());
	lrg_world3d_view_init (&view, 320.0f, 240.0f);
	view.position[0] = view.position[1] = 0.0f;
	view.position[2] = 4.0f;
	view.target[0] = view.target[1] = view.target[2] = 0.0f;

	post = lrg_post_processor_new (320, 240);
	dof = lrg_depth_of_field_new ();
	lrg_post_processor_add_effect (post, LRG_POST_EFFECT (dof));
	lrg_world3d_renderer_set_post_processor (renderer, post);
	lrg_world3d_renderer_set_flags (renderer, lrg_world3d_renderer_get_flags (renderer) | LRG_WORLD3D_RENDER_FLAG_POST);
	g_object_set (dof, "aperture", 0.7f, "focus-distance", 3.2f, NULL);
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (dof), FALSE);
	sharp = lrg_world3d_renderer_capture_still_view (renderer, world, &view, 1, 0, NULL);
	lrg_post_effect_set_enabled (LRG_POST_EFFECT (dof), TRUE);
	focused = lrg_world3d_renderer_capture_still_view (renderer, world, &view, 1, 0, NULL);
	g_object_set (dof, "focus-distance", 1.0f, NULL);
	away = lrg_world3d_renderer_capture_still_view (renderer, world, &view, 1, 0, NULL);
	g_assert_nonnull (sharp);
	g_assert_nonnull (focused);
	g_assert_nonnull (away);
	save_image (sharp, "fur-sharp");
	save_image (focused, "fur-focused");
	save_image (away, "fur-away");
	a = grl_image_get_pixels (sharp, NULL);
	b = grl_image_get_pixels (focused, NULL);
	c = grl_image_get_pixels (away, NULL);
	/* the middle of the ball, all strands */
	for (i = 0; i < 320 * 240; i++)
	{
		guint x = i % 320;
		guint y = i / 320;

		if (x < 140 || x >= 180 || y < 100 || y >= 140)
			continue;
		near_error += ABS ((gint) a[i * 4 + 1] - (gint) b[i * 4 + 1]);
		far_error += ABS ((gint) a[i * 4 + 1] - (gint) c[i * 4 + 1]);
	}
	g_test_message ("focused on the coat: %.2f, before it: %.2f", near_error / 1600.0, far_error / 1600.0);
	g_assert_cmpfloat (far_error, >, 3.0 * near_error);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/studio/texture/mesh", test_texture_on_mesh);
	g_test_add_func ("/studio/texture/normal-side", test_texture_normal_side);
	g_test_add_func ("/studio/texture/groom", test_texture_on_groom);
	g_test_add_func ("/studio/path-tracer/instance-set", test_tracer_instance_set);
	g_test_add_func ("/studio/path-tracer/groom", test_tracer_groom_world);
	g_test_add_func ("/studio/path-tracer/shot", test_tracer_shot);
	g_test_add_func ("/studio/path-tracer/water", test_tracer_water);
	g_test_add_func ("/studio/film/path-traced", test_film);
	g_test_add_func ("/studio/film/resume", test_film_resume_checks_settings);
	g_test_add_func ("/studio/sprite/groom", test_bake_groomed_entity);
	g_test_add_func ("/studio/groom/bones", test_groom_with_bones);
	g_test_add_func ("/studio/generate/pixel-art", test_generated_pixel_art);
	g_test_add_func ("/studio/files/obj", test_obj);
	g_test_add_func ("/studio/gpu/groom-depth-of-field", test_gpu_groom_depth_of_field);

	return g_test_run ();
}
