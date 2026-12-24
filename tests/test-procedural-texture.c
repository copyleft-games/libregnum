/* test-procedural-texture.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgProceduralTexture: the node library against LrgShaderGraph's, the
 * YAML form, errors, the kernels and their band-limiting, the presets,
 * images, material maps and meshes.  Nothing here needs a display.
 */

#include <math.h>
#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <libregnum.h>

/* a graph whose roughness is @expr's output; the text lists the nodes */
static LrgProceduralTexture *
load (const gchar *nodes)
{
	g_autofree gchar *data = g_strconcat ("nodes:\n", nodes, NULL);
	g_autoptr(GError) error = NULL;
	LrgProceduralTexture *texture = lrg_procedural_texture_new_from_data (data, -1, &error);

	g_assert_no_error (error);
	g_assert_nonnull (texture);
	lrg_procedural_texture_prepare (texture, &error);
	g_assert_no_error (error);
	return texture;
}

static LrgProceduralSample
evaluate_at (LrgProceduralTexture *texture,
             gfloat                x,
             gfloat                y,
             gfloat                z,
             gfloat                footprint)
{
	LrgProceduralPoint point;
	LrgProceduralSample sample;
	g_autoptr(GError) error = NULL;

	lrg_procedural_point_init (&point);
	point.position[0] = x;
	point.position[1] = y;
	point.position[2] = z;
	point.uv[0] = x;
	point.uv[1] = y;
	point.footprint = footprint;
	point.uv_footprint = footprint;
	g_assert_true (lrg_procedural_texture_evaluate (texture, &point, &sample, &error));
	g_assert_no_error (error);
	return sample;
}

/* the height of a graph given as nodes and the source of the height */
static gfloat
height_of (const gchar *nodes,
           const gchar *source)
{
	g_autofree gchar *text = g_strdup_printf ("%s- {id: out, type: pbr_output, inputs: {height: %s}}\n",
	                                          nodes, source);
	g_autoptr(LrgProceduralTexture) texture = load (text);

	return evaluate_at (texture, 0.25f, 0.5f, 0.75f, 0.0f).height;
}

/* ==========================================================================
 * Node library
 * ========================================================================== */

static void
test_shared_nodes (void)
{
	g_auto(GStrv) shader = lrg_shader_graph_list_node_types ();
	g_auto(GStrv) mine = lrg_procedural_texture_list_node_types ();
	guint i;
	guint k;

	for (i = 0; shader[i] != NULL; i++)
	{
		g_auto(GStrv) in = lrg_shader_node_type_get_inputs (shader[i]);
		g_auto(GStrv) out = lrg_shader_node_type_get_outputs (shader[i]);
		g_auto(GStrv) my_in = lrg_procedural_texture_node_type_get_inputs (shader[i]);
		g_auto(GStrv) my_out = lrg_procedural_texture_node_type_get_outputs (shader[i]);

		if (g_str_equal (shader[i], "texture_sample"))
			continue;
		g_test_message ("%s", shader[i]);
		g_assert_true (g_strv_contains ((const gchar *const *) mine, shader[i]));
		for (k = 0; in[k] != NULL; k++)
			g_assert_cmpstr (in[k], ==, my_in[k]);
		for (k = 0; out[k] != NULL; k++)
			g_assert_cmpstr (out[k], ==, my_out[k]);
		g_assert_null (my_out[k]);
	}
	g_assert_null (lrg_procedural_texture_node_type_get_inputs ("nothing"));
	g_assert_null (lrg_procedural_texture_node_type_get_outputs ("nothing"));
	g_assert_null (lrg_procedural_texture_node_type_get_params ("nothing"));
}

static void
test_shader_graph_document (void)
{
	g_autoptr(LrgShaderGraph) graph = lrg_shader_graph_new ();
	g_autoptr(LrgProceduralTexture) texture = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *data = NULL;
	const gfloat tint[3] = { 0.5f, 0.25f, 1.0f };
	const gfloat scale = 0.5f;
	LrgProceduralSample sample;

	g_assert_nonnull (lrg_shader_graph_add_node (graph, "uv", "uv", NULL));
	g_assert_nonnull (lrg_shader_graph_add_node (graph, "split", "part", NULL));
	g_assert_nonnull (lrg_shader_graph_add_node (graph, "constant", "tint", NULL));
	g_assert_nonnull (lrg_shader_graph_add_node (graph, "mul", "mul", NULL));
	g_assert_nonnull (lrg_shader_graph_add_node (graph, "smoothstep", "edge", NULL));
	g_assert_nonnull (lrg_shader_graph_add_node (graph, "pbr_output", "out", NULL));
	lrg_shader_graph_set_node_values (graph, "tint", "value", tint, 3);
	lrg_shader_graph_set_input_value (graph, "edge", "edge1", &scale, 1);
	lrg_shader_graph_connect (graph, "uv", "uv", "part", "in", &error);
	lrg_shader_graph_connect (graph, "part", "x", "mul", "a", &error);
	lrg_shader_graph_connect (graph, "tint", "value", "mul", "b", &error);
	lrg_shader_graph_connect (graph, "mul", "out", "out", "albedo", &error);
	lrg_shader_graph_connect (graph, "part", "x", "edge", "x", &error);
	lrg_shader_graph_connect (graph, "edge", "out", "out", "roughness", &error);
	g_assert_no_error (error);
	data = lrg_shader_graph_save_to_data (graph, NULL, &error);
	g_assert_no_error (error);

	texture = lrg_procedural_texture_new_from_data (data, -1, &error);
	g_assert_no_error (error);
	sample = evaluate_at (texture, 0.25f, 0.0f, 0.0f, 0.0f);
	g_assert_cmpfloat_with_epsilon (sample.color[0], powf (0.125f, 2.2f), 1e-5f);
	g_assert_cmpfloat_with_epsilon (sample.color[2], powf (0.25f, 2.2f), 1e-5f);
	g_assert_cmpfloat_with_epsilon (sample.roughness, 0.5f, 1e-5f);

	/* and back: shared nodes only, so the shader graph reads it too */
	{
		g_autofree gchar *again = lrg_procedural_texture_to_data (texture);
		g_autoptr(LrgShaderGraph) reread = lrg_shader_graph_new_from_data (again, -1, &error);

		g_assert_no_error (error);
		g_assert_true (lrg_shader_graph_validate (reread, &error));
		g_assert_no_error (error);
	}
}

/* ==========================================================================
 * Graph
 * ========================================================================== */

static void
assert_error (const gchar *nodes,
              gint         code)
{
	g_autofree gchar *data = g_strconcat ("nodes:\n", nodes, NULL);
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new_from_data (data, -1, &error);
	LrgProceduralPoint point;
	LrgProceduralSample sample;

	if (texture != NULL)
	{
		g_assert_false (lrg_procedural_texture_prepare (texture, &error));
		lrg_procedural_point_init (&point);
		g_assert_false (lrg_procedural_texture_evaluate (texture, &point, &sample, NULL));
		g_assert_cmpfloat (sample.color[0], ==, 0.0f);
		g_assert_null (lrg_procedural_texture_render_image (texture, LRG_PROCEDURAL_CHANNEL_COLOR, 4, 4, NULL));
	}
	g_assert_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, code);
}

static void
test_errors (void)
{
	assert_error ("- {id: a, type: uv}\n", LRG_PROCEDURAL_TEXTURE_ERROR_NO_OUTPUT);
	assert_error ("- {id: a, type: pbr_output}\n- {id: b, type: unlit_output}\n",
	              LRG_PROCEDURAL_TEXTURE_ERROR_MULTIPLE_OUTPUTS);
	assert_error ("- {id: a, type: add, inputs: {a: b.out}}\n- {id: b, type: add, inputs: {a: a.out}}\n"
	              "- {id: o, type: pbr_output, inputs: {height: a.out}}\n", LRG_PROCEDURAL_TEXTURE_ERROR_CYCLE);
	assert_error ("- {id: a, type: uv}\n- {id: o, type: pbr_output, inputs: {albedo: a.uv}}\n",
	              LRG_PROCEDURAL_TEXTURE_ERROR_TYPE_MISMATCH);
	assert_error ("- {id: a, type: swizzle, params: {mask: x}}\n- {id: o, type: pbr_output, inputs: {height: a.out}}\n",
	              LRG_PROCEDURAL_TEXTURE_ERROR_MISSING_INPUT);
	assert_error ("- {id: a, type: swizzle, params: {mask: z}, inputs: {in: [1, 2]}}\n"
	              "- {id: o, type: pbr_output, inputs: {height: a.out}}\n", LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM);
	assert_error ("- {id: a, type: layer}\n- {id: o, type: pbr_output, inputs: {height: a.value}}\n",
	              LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM);
	assert_error ("- {id: a, type: wavy}\n", LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_NODE);
	assert_error ("- {id: a, type: texture_sample}\n", LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_NODE);
	assert_error ("- {id: a, type: uv}\n- {id: a, type: uv}\n", LRG_PROCEDURAL_TEXTURE_ERROR_DUPLICATE_ID);
	assert_error ("- {id: a, type: add, inputs: {c: 1}}\n", LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_PORT);
	assert_error ("- {id: a, type: add, inputs: {a: b.out}}\n", LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_NODE);
	assert_error ("- {id: a, type: add, inputs: {a: nonsense}}\n", LRG_PROCEDURAL_TEXTURE_ERROR_PARSE);
	assert_error ("- {id: a, type: fbm, params: {octave: 3}}\n", LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM);
	assert_error ("- {id: a, type: blend, params: {mode: burn}}\n", LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM);
	assert_error ("- {id: a, type: ramp, params: {stops: [{at: 0}]}}\n", LRG_PROCEDURAL_TEXTURE_ERROR_PARSE);
	assert_error ("- {id: a, type: ramp, params: {stops: []}}\n", LRG_PROCEDURAL_TEXTURE_ERROR_LIMIT);
	assert_error ("- 3\n", LRG_PROCEDURAL_TEXTURE_ERROR_PARSE);
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_procedural_texture_new_from_data ("nodes: {", -1, &error));
		g_assert_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_PARSE);
		g_clear_error (&error);
		g_assert_null (lrg_procedural_texture_new_from_file ("/nowhere/x.yaml", &error));
		g_assert_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_IO);
	}
}

static void
test_build_from_code (void)
{
	g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new ();
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) nodes = NULL;
	const gfloat positions[3] = { 1.0f, 0.0f, 0.5f };
	const gfloat colors[12] = { 1, 1, 1, 1, 0, 0, 0, 1, 1, 0, 0, 1 };
	const gfloat three = 3.0f;
	const gchar *id;

	id = lrg_procedural_texture_add_node (texture, "uv", NULL, &error);
	g_assert_cmpstr (id, ==, "uv1");
	g_assert_cmpstr (lrg_procedural_texture_get_node_type (texture, id), ==, "uv");
	g_assert_nonnull (lrg_procedural_texture_add_node (texture, "split", "part", &error));
	g_assert_nonnull (lrg_procedural_texture_add_node (texture, "ramp", "ramp", &error));
	g_assert_nonnull (lrg_procedural_texture_add_node (texture, "pbr_output", "out", &error));
	g_assert_true (lrg_procedural_texture_connect (texture, "uv1", "uv", "part", "in", &error));
	g_assert_true (lrg_procedural_texture_connect (texture, "part", "x", "ramp", "t", &error));
	g_assert_true (lrg_procedural_texture_connect (texture, "ramp", "rgb", "out", "albedo", &error));
	g_assert_no_error (error);
	/* stops in any order */
	g_assert_true (lrg_procedural_texture_set_ramp (texture, "ramp", positions, colors, 3));
	g_assert_false (lrg_procedural_texture_set_ramp (texture, "part", positions, colors, 3));
	g_assert_false (lrg_procedural_texture_set_ramp (texture, "ramp", positions, colors, 0));
	g_assert_cmpfloat_with_epsilon (evaluate_at (texture, 0.5f, 0, 0, 0).color[0], 1.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (evaluate_at (texture, 0.5f, 0, 0, 0).color[1], 0.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (evaluate_at (texture, 0.75f, 0, 0, 0).color[1], powf (0.5f, 2.2f), 1e-5f);
	g_assert_cmpfloat_with_epsilon (evaluate_at (texture, 9.0f, 0, 0, 0).color[1], 1.0f, 1e-5f);

	/* changing the graph is seen by the next evaluation */
	g_assert_true (lrg_procedural_texture_set_node_param (texture, "ramp", "interpolation", "constant"));
	g_assert_cmpfloat_with_epsilon (evaluate_at (texture, 0.75f, 0, 0, 0).color[1], 0.0f, 1e-5f);
	g_assert_false (lrg_procedural_texture_set_node_param (texture, "ramp", "interpolation", "bumpy"));
	g_assert_false (lrg_procedural_texture_set_node_param (texture, "ramp", "octaves", "3"));
	g_assert_false (lrg_procedural_texture_set_node_values (texture, "ramp", "octaves", &three, 1));
	g_assert_true (lrg_procedural_texture_disconnect (texture, "ramp", "t"));
	g_assert_false (lrg_procedural_texture_disconnect (texture, "ramp", "t"));
	g_assert_true (lrg_procedural_texture_set_input_value (texture, "ramp", "t", &three, 1));
	g_assert_cmpfloat_with_epsilon (evaluate_at (texture, 0.0f, 0, 0, 0).color[1], 1.0f, 1e-5f);

	g_assert_false (lrg_procedural_texture_connect (texture, "uv1", "xy", "part", "in", &error));
	g_assert_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_PORT);
	g_clear_error (&error);
	g_assert_null (lrg_procedural_texture_add_node (texture, "uv", "2nd", &error));
	g_assert_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM);
	g_clear_error (&error);

	/* removing a node takes its links along */
	g_assert_true (lrg_procedural_texture_remove_node (texture, "ramp"));
	g_assert_false (lrg_procedural_texture_remove_node (texture, "ramp"));
	g_assert_cmpfloat_with_epsilon (evaluate_at (texture, 0.0f, 0, 0, 0).color[1], 1.0f, 1e-5f);
	nodes = lrg_procedural_texture_get_node_ids (texture);
	g_assert_cmpuint (g_strv_length (nodes), ==, 3);
}

static void
test_round_trip (void)
{
	guint preset;

	for (preset = 0; preset <= LRG_PROCEDURAL_PRESET_WOOD; preset++)
	{
		g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new_preset ((LrgProceduralPreset) preset);
		g_autoptr(LrgProceduralTexture) again = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *data = NULL;
		g_autofree gchar *second = NULL;
		guint i;

		lrg_procedural_texture_set_seed (texture, 4000000000u);
		lrg_procedural_texture_set_tileable (texture, TRUE);
		lrg_procedural_texture_set_plane_size (texture, 2.5f);
		lrg_procedural_texture_set_samples (texture, 3);
		data = lrg_procedural_texture_to_data (texture);
		again = lrg_procedural_texture_new_from_data (data, -1, &error);
		g_assert_no_error (error);
		second = lrg_procedural_texture_to_data (again);
		g_assert_cmpstr (data, ==, second);
		g_assert_cmpuint (lrg_procedural_texture_get_seed (again), ==, 4000000000u);
		g_assert_true (lrg_procedural_texture_get_tileable (again));
		g_assert_cmpfloat (lrg_procedural_texture_get_plane_size (again), ==, 2.5f);
		g_assert_cmpuint (lrg_procedural_texture_get_samples (again), ==, 3);
		for (i = 0; i < 20; i++)
		{
			LrgProceduralSample a = evaluate_at (texture, i * 0.137f, i * 0.071f, i * 0.31f, 0.001f);
			LrgProceduralSample b = evaluate_at (again, i * 0.137f, i * 0.071f, i * 0.31f, 0.001f);

			g_assert_cmpmem (&a, sizeof (a), &b, sizeof (b));
		}
	}
	/* what the format does not know stays in the file */
	{
		g_autoptr(LrgProceduralTexture) texture =
			lrg_procedural_texture_new_from_data ("nodes: []\nauthor: me\n", -1, NULL);
		g_autofree gchar *data = lrg_procedural_texture_to_data (texture);

		g_assert_nonnull (strstr (data, "author: me"));
	}
}

static void
test_parameters (void)
{
	g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new_preset (LRG_PROCEDURAL_PRESET_METAL);
	g_auto(GStrv) names = lrg_procedural_texture_list_parameters (texture);
	const gfloat red[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat none = 0.0f;
	gfloat value[4];
	LrgProceduralSample sample;

	g_assert_true (g_strv_contains ((const gchar *const *) names, "color"));
	g_assert_true (g_strv_contains ((const gchar *const *) names, "wear"));
	g_assert_cmpuint (lrg_procedural_texture_get_parameter (texture, "color", value), ==, 4);
	g_assert_cmpfloat (value[3], ==, 1.0f);
	g_assert_cmpuint (lrg_procedural_texture_get_parameter (texture, "colour", value), ==, 0);
	g_assert_true (lrg_procedural_texture_set_parameter (texture, "color", red, 3));
	g_assert_true (lrg_procedural_texture_set_parameter (texture, "wear", &none, 1));
	g_assert_false (lrg_procedural_texture_set_parameter (texture, "wear", red, 3));
	g_assert_false (lrg_procedural_texture_set_parameter (texture, "colour", red, 3));
	sample = evaluate_at (texture, 0.1f, 0.2f, 0.3f, 0.0f);
	g_assert_cmpfloat (sample.color[0], >, 0.5f);
	g_assert_cmpfloat (sample.color[1], <, 0.02f);
	g_assert_cmpfloat (sample.metallic, >, 0.9f);
}

/* ==========================================================================
 * Kernels
 * ========================================================================== */

static void
test_maths (void)
{
#define CHECK(nodes, source, value) \
	g_assert_cmpfloat_with_epsilon (height_of (nodes, source), value, 1e-5f)

	CHECK ("- {id: a, type: add, inputs: {a: 2, b: 3}}\n", "a.out", 5.0f);
	CHECK ("- {id: a, type: sub, inputs: {a: 2, b: 3}}\n", "a.out", -1.0f);
	CHECK ("- {id: a, type: mul, inputs: {a: 2, b: 3}}\n", "a.out", 6.0f);
	CHECK ("- {id: a, type: div, inputs: {a: 3, b: 2}}\n", "a.out", 1.5f);
	CHECK ("- {id: a, type: lerp, inputs: {a: 2, b: 4, t: 0.25}}\n", "a.out", 2.5f);
	CHECK ("- {id: a, type: dot, inputs: {a: [1, 2, 3], b: [4, 5, 6]}}\n", "a.out", 32.0f);
	CHECK ("- {id: a, type: cross, inputs: {a: [1, 0, 0], b: [0, 1, 0]}}\n- {id: s, type: split, inputs: {in: a.out}}\n",
	       "s.z", 1.0f);
	CHECK ("- {id: a, type: normalize, inputs: {in: [3, 4]}}\n- {id: s, type: split, inputs: {in: a.out}}\n",
	       "s.y", 0.8f);
	CHECK ("- {id: a, type: pow, inputs: {a: 3, b: 2}}\n", "a.out", 9.0f);
	CHECK ("- {id: a, type: clamp, inputs: {in: 9, min: 1, max: 4}}\n", "a.out", 4.0f);
	CHECK ("- {id: a, type: saturate, inputs: {in: -2}}\n", "a.out", 0.0f);
	CHECK ("- {id: a, type: one_minus, inputs: {in: 0.3}}\n", "a.out", 0.7f);
	CHECK ("- {id: a, type: step, inputs: {a: 0.5, b: 0.6}}\n", "a.out", 1.0f);
	CHECK ("- {id: a, type: smoothstep, inputs: {edge0: 1, edge1: 3, x: 2}}\n", "a.out", 0.5f);
	/* falling edge */
	CHECK ("- {id: a, type: smoothstep, inputs: {edge0: 3, edge1: 1, x: 0}}\n", "a.out", 1.0f);
	CHECK ("- {id: a, type: sin, inputs: {in: 1}}\n", "a.out", sinf (1.0f));
	CHECK ("- {id: a, type: cos, inputs: {in: 1}}\n", "a.out", cosf (1.0f));
	CHECK ("- {id: a, type: abs, inputs: {in: -4}}\n", "a.out", 4.0f);
	CHECK ("- {id: a, type: fract, inputs: {in: -0.25}}\n", "a.out", 0.75f);
	CHECK ("- {id: a, type: floor, inputs: {in: -0.25}}\n", "a.out", -1.0f);
	CHECK ("- {id: a, type: min, inputs: {a: 1, b: 2}}\n", "a.out", 1.0f);
	CHECK ("- {id: a, type: max, inputs: {a: 1, b: 2}}\n", "a.out", 2.0f);
	CHECK ("- {id: a, type: remap, inputs: {in: 5, in_min: 4, in_max: 8, out_min: 10, out_max: 20}}\n", "a.out", 12.5f);
	CHECK ("- {id: a, type: remap, inputs: {in: 9, in_min: 4, in_max: 8}}\n", "a.out", 1.0f);
	CHECK ("- {id: a, type: remap, params: {clamp: false}, inputs: {in: 12, in_min: 4, in_max: 8}}\n", "a.out", 2.0f);
	CHECK ("- {id: a, type: combine, inputs: {x: 1, y: 2}}\n- {id: s, type: swizzle, params: {mask: wy}, inputs: {in: a.xyzw}}\n"
	       "- {id: t, type: split, inputs: {in: s.out}}\n", "t.y", 2.0f);
	/* position (0.25, 0.5, 0.75), a quarter turn about z */
	CHECK ("- {id: a, type: transform, inputs: {rotate: [0, 0, 90], scale: 2, offset: [0, 1, 0]}}\n"
	       "- {id: s, type: split, inputs: {in: a.out}}\n", "s.y", 1.5f);
	CHECK ("- {id: a, type: gradient, inputs: {from: [0, 0, 0], to: [0, 2, 0]}}\n", "a.out", 0.25f);
	CHECK ("- {id: a, type: gradient, params: {kind: spherical}, inputs: {from: [0.25, 0.5, 0], to: [0.25, 0.5, 1.5]}}\n",
	       "a.out", 0.5f);
	CHECK ("- {id: a, type: gradient, params: {kind: cylindrical}}\n", "a.out", 0.790569f);
	/* once around by the right hand rule: from x towards -z about y, from z towards -y about x */
	CHECK ("- {id: a, type: gradient, params: {kind: angular}}\n", "a.out", 0.801208f);
	CHECK ("- {id: a, type: gradient, params: {kind: angular}, inputs: {to: [2, 0, 0]}}\n", "a.out", 0.906416f);
	CHECK ("- {id: a, type: blend, params: {mode: multiply}, inputs: {a: 0.5, b: 0.5}}\n", "a.out", 0.25f);
	CHECK ("- {id: a, type: blend, params: {mode: screen}, inputs: {a: 0.5, b: 0.5}}\n", "a.out", 0.75f);
	CHECK ("- {id: a, type: blend, params: {mode: difference}, inputs: {a: 0.2, b: 0.5, t: 0.5}}\n", "a.out", 0.25f);
	CHECK ("- {id: a, type: hsv_adjust, inputs: {color: [1, 0, 0], hue: 0.33333333}}\n"
	       "- {id: s, type: split, inputs: {in: a.out}}\n", "s.y", 1.0f);
	CHECK ("- {id: a, type: to_linear, inputs: {in: 0.5}}\n- {id: b, type: to_display, inputs: {in: a.out}}\n"
	       "- {id: s, type: split, inputs: {in: b.out}}\n", "s.x", 0.5f);
	/* nothing to divide by, no logarithm: still numbers */
	g_assert_true (isfinite (height_of ("- {id: a, type: div, inputs: {a: 1, b: 0}}\n", "a.out")));
	g_assert_true (isfinite (height_of ("- {id: a, type: pow, inputs: {a: -1, b: 0.5}}\n", "a.out")));
#undef CHECK
}

/* what an unlinked input reads is what the shader graph's reads */
static void
test_defaults (void)
{
	static const struct { const gchar *node; gfloat value; } cases[] = {
		{ "{id: a, type: add}", 0.0f }, { "{id: a, type: sub}", 0.0f }, { "{id: a, type: mul}", 1.0f },
		{ "{id: a, type: div}", 0.0f }, { "{id: a, type: lerp}", 0.5f }, { "{id: a, type: dot}", 0.0f },
		{ "{id: a, type: pow}", 0.0f }, { "{id: a, type: pow, inputs: {a: 0.3}}", 0.3f },
		{ "{id: a, type: clamp, inputs: {in: 4}}", 1.0f }, { "{id: a, type: clamp, inputs: {in: -4}}", 0.0f },
		{ "{id: a, type: step, inputs: {b: 0.49}}", 0.0f }, { "{id: a, type: step, inputs: {b: 0.51}}", 1.0f },
		{ "{id: a, type: smoothstep, inputs: {x: 0.5}}", 0.5f }, { "{id: a, type: min, inputs: {a: 3}}", 0.0f },
		{ "{id: a, type: max, inputs: {a: -3}}", 0.0f },
		/* 60 degrees off: (1 - 0.5)^5 */
		{ "{id: a, type: fresnel, inputs: {normal: [0, 1, 0], view_dir: [0.8660254, 0.5, 0]}}", 0.03125f }
	};
	g_autoptr(LrgProceduralTexture) empty = load ("- {id: out, type: pbr_output}\n");
	LrgProceduralSample sample = evaluate_at (empty, 0, 0, 0, 0);
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autofree gchar *nodes = g_strdup_printf ("- %s\n", cases[i].node);

		g_test_message ("%s", cases[i].node);
		g_assert_cmpfloat_with_epsilon (height_of (nodes, "a.out"), cases[i].value, 1e-5f);
	}
	g_assert_cmpfloat (sample.color[0], ==, 1.0f);
	g_assert_cmpfloat (sample.color[3], ==, 1.0f);
	g_assert_cmpfloat (sample.emission[0], ==, 0.0f);
	g_assert_cmpfloat (sample.roughness, ==, 0.5f);
	g_assert_cmpfloat (sample.metallic, ==, 0.0f);
	g_assert_cmpfloat (sample.occlusion, ==, 1.0f);
}

/* every node with absurd numbers everywhere: always a finite sample */
static void
test_extreme_numbers (void)
{
	static const gfloat values[] = { 0.0f, -1.0f, 1e-30f, 1e12f, -1e20f, 3e38f, -3e38f };
	g_auto(GStrv) types = lrg_procedural_texture_list_node_types ();
	guint i;
	guint k;
	guint v;
	guint c;

	for (i = 0; types[i] != NULL; i++)
	{
		g_auto(GStrv) in = lrg_procedural_texture_node_type_get_inputs (types[i]);
		g_auto(GStrv) out = lrg_procedural_texture_node_type_get_outputs (types[i]);

		if (out[0] == NULL)
			continue;
		g_test_message ("%s", types[i]);
		for (v = 0; v < 2 * G_N_ELEMENTS (values); v++)
		{
			g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new ();
			g_autoptr(GError) error = NULL;
			const gfloat x = values[v % G_N_ELEMENTS (values)];
			const gfloat all[4] = { x, -x, x, x };

			lrg_procedural_texture_add_node (texture, types[i], "a", &error);
			lrg_procedural_texture_add_node (texture, "pbr_output", "out", &error);
			for (k = 0; in[k] != NULL; k++)
				/* the second round leaves the first input to the point, where it may be */
				if (v < G_N_ELEMENTS (values) || k > 0 || g_str_equal (types[i], "swizzle"))
					g_assert_true (lrg_procedural_texture_set_input_value (texture, "a", in[k], all, 4));
			lrg_procedural_texture_set_node_param (texture, "a", "name", "x");
			lrg_procedural_texture_set_node_param (texture, "a", "mask", "xyz");
			lrg_procedural_texture_set_node_values (texture, "a", "value", all, 3);
			for (k = 0; out[k] != NULL; k++)
			{
				LrgProceduralPoint point;
				LrgProceduralSample s;
				guint odd;

				lrg_procedural_texture_connect (texture, "a", out[k], "out", "height", &error);
				lrg_procedural_texture_connect (texture, "a", out[k], "out", "roughness", &error);
				lrg_procedural_texture_connect (texture, "a", out[k], "out", "alpha_clip", &error);
				g_assert_no_error (error);
				/* only what is a float or three wide fits here */
				if (!g_str_equal (out[k], "uv") && !g_str_equal (out[k], "xy"))
				{
					lrg_procedural_texture_connect (texture, "a", out[k], "out", "albedo", &error);
					lrg_procedural_texture_connect (texture, "a", out[k], "out", "emission", &error);
				}
				for (odd = 0; odd < 3; odd++)
				{
					lrg_procedural_point_init (&point);
					point.position[0] = odd == 2 ? NAN : odd == 1 ? 1e30f : 0.3f;
					point.uv[0] = point.uv[1] = point.random = point.curvature = point.position[0];
					point.footprint = point.uv_footprint = odd == 1 ? 1e30f : 0.01f;
					g_assert_true (lrg_procedural_texture_evaluate (texture, &point, &s, &error));
					g_assert_no_error (error);
					for (c = 0; c < 4; c++)
						g_assert_true (isfinite (s.color[c]));
					for (c = 0; c < 3; c++)
						g_assert_true (isfinite (s.emission[c]) && isfinite (s.normal[c]));
					g_assert_true (isfinite (s.height) && isfinite (s.alpha_clip));
					g_assert_true (s.roughness >= 0.0f && s.roughness <= 1.0f);
				}
				{
					g_autoptr(GrlImage) image =
						lrg_procedural_texture_render_image (texture, LRG_PROCEDURAL_CHANNEL_NORMAL, 4, 4, &error);

					g_assert_no_error (error);
					g_assert_nonnull (image);
				}
			}
		}
	}
}

/* numbers that are none are refused, not stored and lost in the file */
static void
test_refused_numbers (void)
{
	g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new_preset (LRG_PROCEDURAL_PRESET_METAL);
	const gfloat bad[4] = { 0.5f, NAN, 0.0f, 1.0f };
	const gfloat inf = INFINITY;
	const gfloat at = 0.0f;

	g_assert_false (lrg_procedural_texture_set_parameter (texture, "color", bad, 3));
	g_assert_false (lrg_procedural_texture_set_parameter (texture, "wear", &inf, 1));
	g_assert_nonnull (lrg_procedural_texture_add_node (texture, "ramp", "r", NULL));
	g_assert_false (lrg_procedural_texture_set_ramp (texture, "r", &at, bad, 1));
	g_assert_false (lrg_procedural_texture_set_input_value (texture, "r", "t", &inf, 1));
	g_assert_nonnull (lrg_procedural_texture_add_node (texture, "constant", "c", NULL));
	g_assert_false (lrg_procedural_texture_set_node_values (texture, "c", "value", bad, 4));
	/* a double, but no float */
	assert_error ("- {id: a, type: ramp, params: {stops: [{at: 1e300, color: 1}]}}\n",
	              LRG_PROCEDURAL_TEXTURE_ERROR_PARSE);
	assert_error ("- {id: a, type: pbr_output, params: {blend: glass}}\n",
	              LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM);
}

/* names that YAML could take for something else */
static void
test_names (void)
{
	static const gchar *const names[] = { "", " ", "null", "~", "true", "12", "a: b", "#fff", "[x", "two\nlines", "\"q\"" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new ();
		g_autoptr(LrgProceduralTexture) again = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *data = NULL;

		lrg_procedural_texture_set_name (texture, names[i]);
		lrg_procedural_texture_add_node (texture, "layer", "a", NULL);
		lrg_procedural_texture_set_node_param (texture, "a", "name", names[i]);
		data = lrg_procedural_texture_to_data (texture);
		again = lrg_procedural_texture_new_from_data (data, -1, &error);
		g_assert_no_error (error);
		g_assert_cmpstr (lrg_procedural_texture_get_name (again), ==, names[i]);
	}
}

/* a gain below 0 is still an average of ridges */
static void
test_negative_gain (void)
{
	g_autoptr(LrgProceduralTexture) texture =
		load ("- {id: a, type: ridged, params: {gain: -0.98, octaves: 2}}\n"
		      "- {id: out, type: pbr_output, inputs: {height: a.out}}\n");
	guint i;

	for (i = 0; i < 200; i++)
	{
		gfloat h = evaluate_at (texture, i * 0.17f, i * 0.05f, 0.3f, 0.0f).height;

		g_assert_cmpfloat (h, >=, 0.0f);
		g_assert_cmpfloat (h, <=, 1.0f);
	}
}

/* far past its last stop a filtered ramp is that stop */
static void
test_ramp_far_out (void)
{
	g_autoptr(LrgProceduralTexture) texture =
		load ("- {id: u, type: uv}\n- {id: p, type: split, inputs: {in: u.uv}}\n"
		      "- {id: a, type: ramp, params: {stops: [{at: 0, color: 0.25}, {at: 1, color: 0.75}]}, inputs: {t: p.x}}\n"
		      "- {id: out, type: pbr_output, inputs: {height: a.r}}\n");

	g_assert_cmpfloat_with_epsilon (evaluate_at (texture, 1e20f, 0, 0, 0.5f).height, 0.75f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (evaluate_at (texture, -1e20f, 0, 0, 0.5f).height, 0.25f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (evaluate_at (texture, 0.5f, 0, 0, 1e20f).height, 0.5f, 1e-3f);
}

/* the inputs that describe the point */
static void
test_point_inputs (void)
{
	g_autoptr(LrgProceduralTexture) texture =
		load ("- {id: heat, type: layer, params: {name: heat}, inputs: {default: 0.25}}\n"
		      "- {id: bend, type: curvature, inputs: {scale: 0.5}}\n"
		      "- {id: who, type: random}\n"
		      "- {id: dice, type: random, params: {seed: 4}}\n"
		      "- {id: paint, type: vertex_color}\n"
		      "- {id: out, type: pbr_output, inputs: {height: heat.value, roughness: bend.concave, metallic: who.out,"
		      " ao: dice.out, albedo: paint.rgb}}\n");
	g_auto(GStrv) layers = lrg_procedural_texture_list_layers (texture);
	LrgProceduralPoint point;
	LrgProceduralSample sample;
	gfloat first;
	const gfloat hot[2] = { 0.75f, 9.0f };
	guint i;

	g_assert_cmpuint (g_strv_length (layers), ==, 1);
	g_assert_cmpstr (layers[0], ==, "heat");
	g_assert_true (lrg_procedural_texture_uses_curvature (texture));
	g_assert_true (lrg_procedural_texture_uses_height (texture));

	lrg_procedural_point_init (&point);
	point.curvature = -1.0f;
	point.random = 0.375f;
	point.color[1] = 0.2f;
	g_assert_true (lrg_procedural_texture_evaluate (texture, &point, &sample, NULL));
	g_assert_cmpfloat_with_epsilon (sample.height, 0.25f, 1e-6f);
	g_assert_cmpfloat_with_epsilon (sample.roughness, 0.5f, 1e-6f);
	g_assert_cmpfloat_with_epsilon (sample.metallic, 0.375f, 1e-6f);
	/* linear in, linear out */
	g_assert_cmpfloat_with_epsilon (sample.color[1], 0.2f, 1e-5f);
	first = sample.occlusion;
	g_assert_cmpfloat (fabsf (first - 0.375f), >, 1e-4f);
	point.random = 0.376f;
	g_assert_true (lrg_procedural_point_set_layer (&point, "heat", hot, 2));
	g_assert_true (lrg_procedural_texture_evaluate (texture, &point, &sample, NULL));
	g_assert_cmpfloat (sample.occlusion, !=, first);
	g_assert_cmpfloat_with_epsilon (sample.height, 0.75f, 1e-6f);

	for (i = 1; i < LRG_PROCEDURAL_POINT_MAX_LAYERS; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("layer%u", i);

		g_assert_true (lrg_procedural_point_set_layer (&point, name, hot, 1));
	}
	g_assert_false (lrg_procedural_point_set_layer (&point, "one more", hot, 1));
	g_assert_true (lrg_procedural_point_set_layer (&point, "heat", hot, 1));
}

/*
 * A wide pixel must see the average of what a narrow one sees across it.
 */
static void
test_band_limit (void)
{
	static const struct
	{
		const gchar *name;
		const gchar *nodes;
		const gchar *source;
		gfloat       footprint;
		gfloat       tolerance;
	} cases[] = {
		{ "step", "- {id: a, type: step, inputs: {a: 0.4, b: p.x}}\n", "a.out", 0.5f, 0.02f },
		{ "smoothstep", "- {id: a, type: smoothstep, inputs: {edge0: 0.2, edge1: 0.5, x: p.x}}\n", "a.out", 0.4f, 0.02f },
		{ "stripes", "- {id: a, type: stripes, inputs: {in: p.x, scale: 7, width: 0.3}}\n", "a.out", 0.21f, 0.02f },
		{ "stripe height", "- {id: a, type: stripes, inputs: {in: p.x, scale: 7}}\n", "a.height", 0.21f, 0.02f },
		{ "ramp", "- {id: a, type: ramp, params: {interpolation: smooth, stops: [{at: 0.1, color: 0}, {at: 0.3, color: 1},"
		  " {at: 0.6, color: 0.2}]}, inputs: {t: p.x}}\n", "a.r", 0.4f, 0.02f },
		{ "constant ramp", "- {id: a, type: ramp, params: {interpolation: constant, stops: [{at: 0, color: 0.1},"
		  " {at: 0.3, color: 0.9}]}, inputs: {t: p.x}}\n", "a.r", 0.4f, 0.02f },
		{ "sine", "- {id: m, type: mul, inputs: {a: p.x, b: 30}}\n- {id: a, type: sin, inputs: {in: m.out}}\n", "a.out",
		  0.15f, 0.02f }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autofree gchar *nodes = g_strdup_printf ("- {id: u, type: uv}\n- {id: p, type: split, inputs: {in: u.uv}}\n%s"
		                                           "- {id: out, type: pbr_output, inputs: {height: %s}}\n",
		                                           cases[i].nodes, cases[i].source);
		g_autoptr(LrgProceduralTexture) texture = load (nodes);
		guint k;

		for (k = 0; k < 9; k++)
		{
			gfloat x = 0.1f + 0.08f * k;
			gfloat mean = 0.0f;
			guint s;

			for (s = 0; s < 2000; s++)
				mean += evaluate_at (texture, x + cases[i].footprint * ((s + 0.5f) / 2000 - 0.5f), 0, 0, 0).height;
			mean /= 2000;
			g_test_message ("%s at %.2f: %.4f, mean %.4f", cases[i].name, x,
			                evaluate_at (texture, x, 0, 0, cases[i].footprint).height, mean);
			g_assert_cmpfloat_with_epsilon (evaluate_at (texture, x, 0, 0, cases[i].footprint).height, mean,
			                                cases[i].tolerance);
		}
	}
}

/* far away every pattern is its average, and never flickers */
static void
test_far_average (void)
{
	static const struct
	{
		const gchar *nodes;
		const gchar *source;
		gfloat       tolerance;
	} cases[] = {
		{ "- {id: a, type: noise, inputs: {scale: 9}}\n", "a.out", 0.03f },
		{ "- {id: a, type: noise_value, inputs: {scale: 9}}\n", "a.out", 0.02f },
		{ "- {id: a, type: noise_simplex, inputs: {scale: 9}}\n", "a.out", 0.02f },
		{ "- {id: a, type: fbm, inputs: {scale: 9}}\n", "a.out", 0.02f },
		{ "- {id: a, type: ridged, inputs: {scale: 9}}\n", "a.out", 0.02f },
		{ "- {id: a, type: cellular, inputs: {scale: 9}}\n", "a.f1", 0.02f },
		{ "- {id: a, type: cellular, inputs: {scale: 9}}\n", "a.f2", 0.02f },
		{ "- {id: a, type: cellular, inputs: {scale: 9}}\n", "a.id", 0.03f },
		{ "- {id: a, type: checker, inputs: {scale: 9}}\n", "a.out", 0.02f },
		{ "- {id: a, type: bricks, inputs: {columns: 5, rows: 9}}\n", "a.out", 0.03f },
		{ "- {id: a, type: weave, inputs: {columns: 9, rows: 9}}\n", "a.out", 0.02f },
		{ "- {id: a, type: weave, inputs: {columns: 9, rows: 9}}\n", "a.height", 0.08f },
		{ "- {id: a, type: wood, inputs: {scale: 9}}\n", "a.out", 0.03f },
		{ "- {id: a, type: marble, inputs: {scale: 9}}\n", "a.out", 0.04f }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autofree gchar *nodes = g_strdup_printf ("%s- {id: out, type: pbr_output, inputs: {height: %s}}\n",
		                                           cases[i].nodes, cases[i].source);
		g_autoptr(LrgProceduralTexture) texture = load (nodes);
		g_autoptr(GRand) rand = g_rand_new_with_seed (3);
		gdouble mean = 0.0;
		gfloat far_away = evaluate_at (texture, 0.3f, 0.4f, 0.1f, 5.0f).height;
		guint s;

		for (s = 0; s < 40000; s++)
			mean += evaluate_at (texture, g_rand_double_range (rand, -20, 20), g_rand_double_range (rand, -20, 20),
			                     g_rand_double_range (rand, -20, 20), 0).height;
		mean /= 40000;
		g_test_message ("%s%s: mean %.4f, far %.4f", cases[i].nodes, cases[i].source, mean, far_away);
		g_assert_cmpfloat_with_epsilon (far_away, mean, cases[i].tolerance);
		g_assert_cmpfloat_with_epsilon (evaluate_at (texture, 7.7f, -3.1f, 2.9f, 5.0f).height, far_away, 0.01f);
	}
}

static void
test_presets (void)
{
	guint preset;

	g_assert_cmpint (LRG_PROCEDURAL_PRESET_WOOD, ==, 7);
	for (preset = 0; preset <= LRG_PROCEDURAL_PRESET_WOOD; preset++)
	{
		g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new_preset ((LrgProceduralPreset) preset);
		g_autoptr(GEnumClass) klass = g_type_class_ref (LRG_TYPE_PROCEDURAL_PRESET);
		g_autoptr(GError) error = NULL;
		g_autoptr(GRand) rand = g_rand_new_with_seed (preset);
		gfloat low = 1.0f;
		gfloat high = 0.0f;
		guint i;

		g_assert_cmpstr (lrg_procedural_texture_get_name (texture), ==,
		                 g_enum_get_value (klass, preset)->value_nick);
		lrg_procedural_texture_prepare (texture, &error);
		g_assert_no_error (error);
		g_assert_true (lrg_procedural_texture_uses_height (texture));
		for (i = 0; i < 2000; i++)
		{
			LrgProceduralSample s = evaluate_at (texture, g_rand_double (rand), g_rand_double (rand),
			                                     g_rand_double (rand), i % 2 ? 0.002f : 0.0f);
			guint c;

			for (c = 0; c < 4; c++)
			{
				g_assert_true (isfinite (s.color[c]));
				g_assert_cmpfloat (s.color[c], >=, 0.0f);
				g_assert_cmpfloat (s.color[c], <=, 1.6f);
			}
			g_assert_true (isfinite (s.height));
			g_assert_cmpfloat (s.roughness, >=, 0.05f);
			low = MIN (low, s.color[1]);
			high = MAX (high, s.color[1]);
		}
		/* none of them is flat */
		g_assert_cmpfloat (high, >, low * 1.2f);
	}
}

static void
test_feather_layers (void)
{
	g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new_preset (LRG_PROCEDURAL_PRESET_FEATHER);
	LrgProceduralPoint point;
	LrgProceduralSample middle;
	LrgProceduralSample edge;
	LrgProceduralSample other;
	const gfloat tip = 0.8f;
	gfloat at = 0.4f;
	const gfloat still = 0.0f;

	lrg_procedural_point_init (&point);
	point.uv_footprint = 0.1f;
	point.footprint = 0.1f;
	point.random = 0.2f;
	lrg_procedural_point_set_layer (&point, "shaft", &tip, 1);
	lrg_procedural_point_set_layer (&point, "barb", &at, 1);
	lrg_procedural_texture_evaluate (texture, &point, &middle, NULL);
	at = 1.0f;
	lrg_procedural_point_set_layer (&point, "barb", &at, 1);
	lrg_procedural_texture_evaluate (texture, &point, &edge, NULL);
	/* the edge is paler: more blue in the yellow */
	g_assert_cmpfloat (edge.color[2], >, middle.color[2] * 2.0f);
	point.random = 0.9f;
	lrg_procedural_texture_evaluate (texture, &point, &other, NULL);
	g_assert_cmpfloat (fabsf (other.color[0] - edge.color[0]), >, 0.005f);
	lrg_procedural_texture_set_parameter (texture, "variation", &still, 1);
	lrg_procedural_texture_evaluate (texture, &point, &other, NULL);
	point.random = 0.2f;
	lrg_procedural_texture_evaluate (texture, &point, &edge, NULL);
	g_assert_cmpfloat_with_epsilon (other.color[0], edge.color[0], 1e-6f);
}

static void
test_seed (void)
{
	g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new_preset (LRG_PROCEDURAL_PRESET_STONE);
	gfloat before = evaluate_at (texture, 0.3f, 0.4f, 0.5f, 0.0f).height;
	gfloat after;

	lrg_procedural_texture_set_seed (texture, 1);
	after = evaluate_at (texture, 0.3f, 0.4f, 0.5f, 0.0f).height;
	g_assert_cmpfloat (before, !=, after);
	lrg_procedural_texture_set_seed (texture, 0);
	g_assert_cmpfloat (evaluate_at (texture, 0.3f, 0.4f, 0.5f, 0.0f).height, ==, before);
}

/* ==========================================================================
 * Normals and images
 * ========================================================================== */

/* height 5 x along the surface: the slope is known */
static void
test_normal (void)
{
	static const gchar *const sources[2] = { "- {id: s, type: position}\n- {id: p, type: split, inputs: {in: s.position}}\n",
	                                         "- {id: s, type: uv}\n- {id: p, type: split, inputs: {in: s.uv}}\n" };
	guint i;

	for (i = 0; i < 2; i++)
	{
		g_autofree gchar *nodes = g_strconcat (sources[i], "- {id: m, type: mul, inputs: {a: p.x, b: 5}}\n"
		                                       "- {id: out, type: pbr_output, inputs: {height: m.out}}\n", NULL);
		g_autoptr(LrgProceduralTexture) texture = load (nodes);
		g_autoptr(GrlImage) image = NULL;
		LrgProceduralPoint point;
		const guint8 *pixel;
		gfloat n[3];
		gfloat expect = 0.5f / sqrtf (1.25f);
		GError *error = NULL;

		lrg_procedural_texture_set_height_scale (texture, 0.1f);
		lrg_procedural_point_init (&point);
		point.normal[1] = 0.0f;
		point.normal[2] = 1.0f;
		point.dpdu[0] = 1.0f;
		point.dpdv[1] = -1.0f;
		point.position[0] = point.uv[0] = 0.3f;
		g_assert_true (lrg_procedural_texture_evaluate_normal (texture, &point, n, NULL));
		g_assert_cmpfloat_with_epsilon (n[0], -expect, 0.01f);
		g_assert_cmpfloat_with_epsilon (n[1], 0.0f, 0.01f);
		/* the map leans the same way */
		image = lrg_procedural_texture_render_image (texture, LRG_PROCEDURAL_CHANNEL_NORMAL, 32, 32, &error);
		g_assert_no_error (error);
		pixel = grl_image_get_pixels (image, NULL) + (16 * 32 + 16) * 4;
		g_assert_cmpfloat_with_epsilon (pixel[0] / 127.5f - 1.0f, -expect, 0.02f);
		g_assert_cmpfloat_with_epsilon (pixel[1] / 127.5f - 1.0f, 0.0f, 0.02f);
	}
	/* green follows v, down the image */
	{
		g_autoptr(LrgProceduralTexture) texture =
			load ("- {id: s, type: uv}\n- {id: p, type: split, inputs: {in: s.uv}}\n"
			      "- {id: out, type: pbr_output, inputs: {height: p.y}}\n");
		g_autoptr(GrlImage) image = NULL;

		lrg_procedural_texture_set_height_scale (texture, 0.5f);
		image = lrg_procedural_texture_render_image (texture, LRG_PROCEDURAL_CHANNEL_NORMAL, 16, 16, NULL);
		g_assert_cmpuint (grl_image_get_pixels (image, NULL)[(8 * 16 + 8) * 4 + 1], <, 80);
	}
}

static void
test_images (void)
{
	g_autoptr(LrgProceduralTexture) texture =
		load ("- {id: s, type: uv}\n- {id: p, type: split, inputs: {in: s.uv}}\n"
		      "- {id: c, type: combine, inputs: {x: p.x, y: p.y, z: 0.5}}\n"
		      "- {id: out, type: pbr_output, inputs: {albedo: c.xyz, roughness: p.x, metallic: p.y, ao: 0.25,"
		      " height: p.x, emission: [0, 1, 0]}}\n");
	static const guint8 expect[][4] = {
		{ 191, 64, 128, 255 }, { 0, 0, 0, 0 }, { 191, 191, 191, 255 }, { 64, 64, 64, 255 }, { 64, 64, 64, 255 },
		{ 191, 191, 191, 255 }, { 0, 255, 0, 255 }, { 64, 191, 64, 255 }
	};
	g_autoptr(GError) error = NULL;
	guint channel;
	guint c;

	for (channel = 0; channel <= LRG_PROCEDURAL_CHANNEL_ORM; channel++)
	{
		g_autoptr(GrlImage) image = lrg_procedural_texture_render_image (texture, (LrgProceduralChannel) channel,
		                                                                 64, 32, &error);
		const guint8 *pixel;

		g_assert_no_error (error);
		g_assert_cmpint (grl_image_get_width (image), ==, 64);
		g_assert_cmpint (grl_image_get_height (image), ==, 32);
		pixel = grl_image_get_pixels (image, NULL) + (8 * 64 + 48) * 4;
		if (channel == LRG_PROCEDURAL_CHANNEL_NORMAL)
			continue;
		for (c = 0; c < 4; c++)
			g_assert_cmpint (ABS ((gint) pixel[c] - expect[channel][c]), <=, 5);
	}
	g_assert_null (lrg_procedural_texture_render_image (texture, LRG_PROCEDURAL_CHANNEL_COLOR, 0, 32, &error));
	g_assert_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_LIMIT);
	g_clear_error (&error);
	g_assert_null (lrg_procedural_texture_render_image (texture, LRG_PROCEDURAL_CHANNEL_COLOR, 99999, 32, &error));
	g_assert_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_LIMIT);
}

/* the mean step between two columns of pixels */
static gdouble
column_step (GrlImage *image,
             guint     a,
             guint     b)
{
	const guint8 *data = grl_image_get_pixels (image, NULL);
	guint w = grl_image_get_width (image);
	guint h = grl_image_get_height (image);
	gdouble sum = 0.0;
	guint y;

	for (y = 0; y < h; y++)
		sum += ABS ((gint) data[(y * w + a) * 4 + 1] - data[(y * w + b) * 4 + 1]);
	return sum / h;
}

static void
test_tileable (void)
{
	g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new_preset (LRG_PROCEDURAL_PRESET_SKIN);
	g_autoptr(GrlImage) plain = lrg_procedural_texture_render_image (texture, LRG_PROCEDURAL_CHANNEL_COLOR, 128, 128, NULL);
	g_autoptr(GrlImage) tile = NULL;
	g_autoptr(GrlImage) again = NULL;
	gdouble inside;

	lrg_procedural_texture_set_tileable (texture, TRUE);
	tile = lrg_procedural_texture_render_image (texture, LRG_PROCEDURAL_CHANNEL_COLOR, 128, 128, NULL);
	inside = column_step (tile, 60, 61);
	g_test_message ("steps: plain edge %.2f, tile edge %.2f, inside %.2f", column_step (plain, 127, 0),
	                column_step (tile, 127, 0), inside);
	g_assert_cmpfloat (column_step (tile, 127, 0), <, 2.0 * inside + 1.0);
	g_assert_cmpfloat (column_step (plain, 127, 0), >, 2.0 * column_step (tile, 127, 0));
	/* away from the first quarter nothing changes */
	{
		guint x;
		guint y;

		for (y = 33; y < 128; y += 7)
			for (x = 33; x < 128; x += 5)
				g_assert_cmpint (grl_image_get_pixels (plain, NULL)[(y * 128 + x) * 4], ==,
				                 grl_image_get_pixels (tile, NULL)[(y * 128 + x) * 4]);
	}
	again = lrg_procedural_texture_render_image (texture, LRG_PROCEDURAL_CHANNEL_COLOR, 128, 128, NULL);
	g_assert_cmpmem (grl_image_get_pixels (tile, NULL), 128 * 128 * 4, grl_image_get_pixels (again, NULL), 128 * 128 * 4);

	/* a pattern with whole counts already repeats and stays as it was */
	{
		g_autoptr(LrgProceduralTexture) wall =
			load ("- {id: b, type: bricks, inputs: {columns: 4, rows: 8}}\n"
			      "- {id: m, type: mul, inputs: {a: b.out, b: b.id}}\n"
			      "- {id: out, type: pbr_output, inputs: {roughness: m.out}}\n");
		g_autoptr(GrlImage) a = lrg_procedural_texture_render_image (wall, LRG_PROCEDURAL_CHANNEL_ROUGHNESS, 64, 64, NULL);
		g_autoptr(GrlImage) b = NULL;
		const guint8 *pa = grl_image_get_pixels (a, NULL);
		const guint8 *pb;
		guint i;

		lrg_procedural_texture_set_tileable (wall, TRUE);
		b = lrg_procedural_texture_render_image (wall, LRG_PROCEDURAL_CHANNEL_ROUGHNESS, 64, 64, NULL);
		pb = grl_image_get_pixels (b, NULL);
		for (i = 0; i < 64 * 64 * 4; i++)
			g_assert_cmpint (ABS ((gint) pa[i] - pb[i]), <=, 1);
	}
}

static void
test_save_material (void)
{
	g_autofree gchar *dir = g_dir_make_tmp ("lrg-procedural-XXXXXX", NULL);
	g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new_preset (LRG_PROCEDURAL_PRESET_BILL);
	g_autoptr(LrgMaterial) material = NULL;
	g_autoptr(GError) error = NULL;
	static const LrgMaterialSlot slots[3] = { LRG_MATERIAL_SLOT_ALBEDO, LRG_MATERIAL_SLOT_NORMAL, LRG_MATERIAL_SLOT_ORM };
	guint i;

	lrg_procedural_texture_set_name (texture, "my bill/2");
	material = lrg_procedural_texture_save_material (texture, dir, 32, 32, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_material_get_roughness (material), ==, 1.0f);
	for (i = 0; i < 3; i++)
	{
		const gchar *ref = lrg_material_get_texture_ref (material, slots[i]);
		g_autoptr(GrlImage) image = NULL;

		g_assert_nonnull (ref);
		g_assert_true (g_str_has_prefix (ref, dir));
		g_assert_nonnull (strstr (ref, "my-bill-2-"));
		image = grl_image_new_from_file (ref);
		g_assert_nonnull (image);
		g_assert_cmpint (grl_image_get_width (image), ==, 32);
		g_unlink (ref);
	}
	g_assert_null (lrg_material_get_texture_ref (material, LRG_MATERIAL_SLOT_EMISSION));
	g_assert_null (lrg_procedural_texture_save_material (texture, "/nowhere/at/all", 8, 8, &error));
	g_assert_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_IO);
	g_clear_error (&error);
	/* the document as a file */
	{
		g_autofree gchar *path = g_build_filename (dir, "bill.yaml", NULL);
		g_autoptr(LrgProceduralTexture) again = NULL;

		g_assert_true (lrg_procedural_texture_save_to_file (texture, path, &error));
		again = lrg_procedural_texture_new_from_file (path, &error);
		g_assert_no_error (error);
		g_assert_cmpstr (lrg_procedural_texture_get_name (again), ==, "my bill/2");
		g_unlink (path);
	}
	g_rmdir (dir);
}

static void
test_material_state (void)
{
	static const struct
	{
		const gchar          *output;
		LrgShadingModel       model;
		LrgMaterialBlendMode  blend;
		LrgMaterialCullMode   cull;
		gfloat                cutoff;
	} cases[] = {
		{ "type: pbr_output", LRG_SHADING_MODEL_LIT, LRG_MATERIAL_BLEND_OPAQUE, LRG_MATERIAL_CULL_BACK, -1.0f },
		{ "type: pbr_output, params: {blend: alpha, cull: none}, inputs: {alpha: 0.5}", LRG_SHADING_MODEL_LIT,
		  LRG_MATERIAL_BLEND_ALPHA, LRG_MATERIAL_CULL_NONE, -1.0f },
		{ "type: pbr_output, inputs: {alpha_clip: 0.25}", LRG_SHADING_MODEL_LIT, LRG_MATERIAL_BLEND_CUTOUT,
		  LRG_MATERIAL_CULL_BACK, 0.25f },
		{ "type: unlit_output, params: {blend: additive, cull: front}, inputs: {color: [1, 0.5, 0], alpha: 0.5}",
		  LRG_SHADING_MODEL_UNLIT, LRG_MATERIAL_BLEND_ADDITIVE, LRG_MATERIAL_CULL_FRONT, -1.0f }
	};
	g_autofree gchar *dir = g_dir_make_tmp ("lrg-procedural-XXXXXX", NULL);
	guint i;
	guint slot;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autofree gchar *nodes = g_strdup_printf ("- {id: out, %s}\n", cases[i].output);
		g_autoptr(LrgProceduralTexture) texture = load (nodes);
		g_autoptr(GError) error = NULL;
		g_autoptr(LrgMaterial) material = lrg_procedural_texture_save_material (texture, dir, 4, 4, &error);
		static const LrgMaterialSlot slots[4] = { LRG_MATERIAL_SLOT_ALBEDO, LRG_MATERIAL_SLOT_ORM,
		                                          LRG_MATERIAL_SLOT_NORMAL, LRG_MATERIAL_SLOT_EMISSION };

		g_assert_no_error (error);
		g_assert_cmpint (lrg_material_get_shading_model (material), ==, cases[i].model);
		g_assert_cmpint (lrg_material_get_blend_mode (material), ==, cases[i].blend);
		g_assert_cmpint (lrg_material_get_cull_mode (material), ==, cases[i].cull);
		if (cases[i].cutoff >= 0.0f)
			g_assert_cmpfloat (lrg_material_get_alpha_cutoff (material), ==, cases[i].cutoff);
		if (cases[i].model == LRG_SHADING_MODEL_UNLIT)
		{
			g_autoptr(GrlImage) image =
				grl_image_new_from_file (lrg_material_get_texture_ref (material, LRG_MATERIAL_SLOT_ALBEDO));
			const guint8 *pixel = grl_image_get_pixels (image, NULL);

			g_assert_cmpint (pixel[0], ==, 255);
			g_assert_cmpint (ABS ((gint) pixel[1] - 128), <=, 1);
			g_assert_cmpint (pixel[2], ==, 0);
			g_assert_cmpint (ABS ((gint) pixel[3] - 128), <=, 1);
			g_assert_null (lrg_material_get_texture_ref (material, LRG_MATERIAL_SLOT_ORM));
			g_assert_null (lrg_material_get_texture_ref (material, LRG_MATERIAL_SLOT_EMISSION));
		}
		for (slot = 0; slot < 4; slot++)
			if (lrg_material_get_texture_ref (material, slots[slot]) != NULL)
				g_unlink (lrg_material_get_texture_ref (material, slots[slot]));
	}
	g_rmdir (dir);
}

/* ==========================================================================
 * Meshes
 * ========================================================================== */

static LrgMeshData *
make_ball (gfloat radius)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint x;
	guint y;

	for (y = 0; y <= 24; y++)
		for (x = 0; x <= 48; x++)
		{
			gfloat a = 2.0f * (gfloat) G_PI * (x % 48) / 48;
			gfloat b = (gfloat) G_PI * y / 24;
			gfloat r = y == 0 || y == 24 ? 0.0f : radius * sinf (b);
			gfloat uv[2];
			guint v = lrg_mesh_data_add_vertex (mesh, r * sinf (a), radius * cosf (b), r * cosf (a));

			uv[0] = x / 48.0f;
			uv[1] = y / 24.0f;
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, v, uv);
		}
	for (y = 0; y < 24; y++)
		for (x = 0; x < 48; x++)
			lrg_mesh_data_add_quad (mesh, y * 49 + x, (y + 1) * 49 + x, (y + 1) * 49 + x + 1, y * 49 + x + 1);
	return mesh;
}

static void
test_mesh_colors (void)
{
	g_autoptr(LrgMeshData) mesh = make_ball (1.0f);
	g_autoptr(LrgProceduralTexture) texture =
		load ("- {id: s, type: position}\n- {id: p, type: split, inputs: {in: s.position}}\n"
		      "- {id: up, type: step, inputs: {a: 0, b: p.y}}\n"
		      "- {id: tint, type: layer, params: {name: tint}}\n"
		      "- {id: c, type: combine, inputs: {x: 0.5, y: up.out, z: tint.value}}\n"
		      "- {id: r, type: random}\n"
		      "- {id: out, type: pbr_output, inputs: {albedo: c.xyz, roughness: 0.3, metallic: r.out}}\n");
	g_autoptr(LrgProceduralTexture) broken = lrg_procedural_texture_new ();
	g_autoptr(GError) error = NULL;
	const gfloat *colors;
	const gfloat *metal;
	const gfloat *p;
	guint n = lrg_mesh_data_get_n_vertices (mesh);
	guint width;
	guint i;

	g_assert_false (lrg_procedural_texture_apply_to_mesh (broken, mesh, 0.0f, TRUE, &error));
	g_assert_error (error, LRG_PROCEDURAL_TEXTURE_ERROR, LRG_PROCEDURAL_TEXTURE_ERROR_NO_OUTPUT);
	g_clear_error (&error);
	g_assert_false (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_COLOR));
	g_assert_cmpuint (lrg_mesh_data_get_n_layers (mesh), ==, 0);

	lrg_mesh_data_add_layer (mesh, "tint", 1, 0.25f);
	g_assert_true (lrg_procedural_texture_apply_to_mesh (texture, mesh, 0.625f, TRUE, &error));
	g_assert_no_error (error);
	colors = lrg_mesh_data_get_colors (mesh, NULL);
	metal = lrg_mesh_data_get_layer (mesh, "metallic", &width, NULL);
	p = lrg_mesh_data_get_positions (mesh, NULL);
	g_assert_nonnull (colors);
	g_assert_cmpuint (width, ==, 1);
	for (i = 0; i < n; i++)
	{
		/* the mesh holds linear colours */
		g_assert_cmpfloat_with_epsilon (colors[i * 4], powf (0.5f, 2.2f), 1e-5f);
		g_assert_cmpfloat_with_epsilon (colors[i * 4 + 2], powf (0.25f, 2.2f), 1e-5f);
		g_assert_cmpfloat_with_epsilon (metal[i], 0.625f, 1e-6f);
		if (p[i * 3 + 1] > 0.2f)
			g_assert_cmpfloat_with_epsilon (colors[i * 4 + 1], 1.0f, 1e-5f);
		else if (p[i * 3 + 1] < -0.2f)
			g_assert_cmpfloat_with_epsilon (colors[i * 4 + 1], 0.0f, 1e-5f);
	}
	g_assert_nonnull (lrg_mesh_data_get_layer (mesh, "roughness", NULL, NULL));

	/* the mesh's own random number wins */
	lrg_mesh_data_add_layer (mesh, "random", 1, 0.125f);
	g_assert_true (lrg_procedural_texture_apply_to_mesh (texture, mesh, 0.625f, TRUE, &error));
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_layer (mesh, "metallic", NULL, NULL)[5], 0.125f, 1e-6f);
}

static void
test_curvature (void)
{
	g_autoptr(LrgMeshData) mesh = make_ball (2.0f);
	g_autoptr(LrgMeshData) empty = lrg_mesh_data_new ();
	const gfloat *k;
	guint n = lrg_mesh_data_get_n_vertices (mesh);
	guint i;

	g_assert_false (lrg_procedural_texture_compute_curvature (empty, NULL));
	g_assert_true (lrg_procedural_texture_compute_curvature (mesh, NULL));
	k = lrg_mesh_data_get_layer (mesh, "curvature", NULL, NULL);
	g_assert_nonnull (k);
	for (i = 0; i < n; i++)
		g_assert_cmpfloat_with_epsilon (k[i], 0.5f, 0.03f);
	/* inside out it is hollow */
	lrg_mesh_data_flip (mesh);
	g_assert_true (lrg_procedural_texture_compute_curvature (mesh, "bend"));
	k = lrg_mesh_data_get_layer (mesh, "bend", NULL, NULL);
	g_assert_cmpfloat_with_epsilon (k[200], -0.5f, 0.03f);
}

static void
test_displace (void)
{
	g_autoptr(LrgMeshData) mesh = make_ball (1.0f);
	g_autoptr(LrgProceduralTexture) texture =
		load ("- {id: n, type: fbm, params: {seed: 2}, inputs: {scale: 2}}\n- {id: u, type: uv}\n"
		      "- {id: p, type: split, inputs: {in: u.uv}}\n"
		      /* uv.x jumps at the seam, so its two sides disagree */
		      "- {id: s, type: add, inputs: {a: n.out, b: p.x}}\n"
		      "- {id: out, type: pbr_output, inputs: {height: s.out}}\n");
	g_autoptr(GError) error = NULL;
	const gfloat *p;
	gfloat low = 9.0f;
	gfloat high = 0.0f;
	guint i;

	lrg_procedural_texture_set_height_scale (texture, 0.2f);
	g_assert_true (lrg_procedural_texture_displace_mesh (texture, mesh, 0.0f, 0.5f, &error));
	g_assert_no_error (error);
	p = lrg_mesh_data_get_positions (mesh, NULL);
	for (i = 0; i <= 24; i++)
	{
		guint a = i * 49;
		guint b = i * 49 + 48;

		g_assert_cmpfloat (p[a * 3], ==, p[b * 3]);
		g_assert_cmpfloat (p[a * 3 + 1], ==, p[b * 3 + 1]);
		g_assert_cmpfloat (p[a * 3 + 2], ==, p[b * 3 + 2]);
	}
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
	{
		gfloat r = sqrtf (p[i * 3] * p[i * 3] + p[i * 3 + 1] * p[i * 3 + 1] + p[i * 3 + 2] * p[i * 3 + 2]);

		low = MIN (low, r);
		high = MAX (high, r);
	}
	g_assert_cmpfloat (low, >, 0.8f);
	g_assert_cmpfloat (high, <, 1.35f);
	g_assert_cmpfloat (high - low, >, 0.1f);
}

/* a height nobody linked moves the surface too */
static void
test_displace_constant (void)
{
	g_autoptr(LrgMeshData) mesh = make_ball (1.0f);
	g_autoptr(LrgProceduralTexture) texture = load ("- {id: out, type: pbr_output, inputs: {height: 0.5}}\n");
	const gfloat *p;

	lrg_procedural_texture_set_height_scale (texture, 0.2f);
	g_assert_true (lrg_procedural_texture_displace_mesh (texture, mesh, 0.0f, 0.0f, NULL));
	p = lrg_mesh_data_get_positions (mesh, NULL) + 200 * 3;
	g_assert_cmpfloat_with_epsilon (sqrtf (p[0] * p[0] + p[1] * p[1] + p[2] * p[2]), 1.1f, 1e-3f);
}

static void
test_point_from_mesh (void)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	LrgProceduralPoint point;
	const gfloat uvs[6] = { 0, 0, 2, 0, 0, 1 };
	const gfloat values[3] = { 0.0f, 1.0f, 2.0f };

	lrg_mesh_data_add_vertex (mesh, 0, 0, 0);
	lrg_mesh_data_add_vertex (mesh, 4, 0, 0);
	lrg_mesh_data_add_vertex (mesh, 0, 3, 0);
	lrg_mesh_data_add_triangle (mesh, 0, 1, 2);
	lrg_mesh_data_set_uvs (mesh, uvs, 6);
	lrg_mesh_data_set_layer (mesh, "random", 1, values, 3);
	lrg_procedural_point_init (&point);
	g_assert_false (lrg_procedural_point_set_from_mesh (&point, mesh, 1, 0, 0));
	g_assert_true (lrg_procedural_point_set_from_mesh (&point, mesh, 0, 0.5f, 0.25f));
	g_assert_cmpfloat_with_epsilon (point.position[0], 2.0f, 1e-6f);
	g_assert_cmpfloat_with_epsilon (point.position[1], 0.75f, 1e-6f);
	/* no normals: the face's own */
	g_assert_cmpfloat_with_epsilon (point.normal[2], 1.0f, 1e-6f);
	g_assert_cmpfloat_with_epsilon (point.uv[0], 1.0f, 1e-6f);
	g_assert_cmpfloat_with_epsilon (point.dpdu[0], 2.0f, 1e-6f);
	g_assert_cmpfloat_with_epsilon (point.dpdv[1], 3.0f, 1e-6f);
	g_assert_cmpfloat_with_epsilon (point.random, 1.0f, 1e-6f);
	g_assert_cmpfloat (point.color[1], ==, 1.0f);
	g_assert_cmpuint (point.n_layers, ==, 1);
}

/* a triangle of a vertex that is not there: refused */
static void
test_stale_indices (void)
{
	g_autoptr(LrgProceduralTexture) texture =
		load ("- {id: a, type: noise}\n"
		      "- {id: out, type: pbr_output, inputs: {height: a.out, roughness: a.out}}\n");
	g_autoptr(LrgMeshData) mesh = make_ball (1.0f);
	g_autoptr(LrgMeshData) before = NULL;
	LrgProceduralPoint point;
	GrlImage *image;
	GError *error = NULL;
	guint n = lrg_mesh_data_get_n_vertices (mesh);
	const gint faces[8] = { 3, 60, 61, 110, 3, 60, 61, 4000000 };

	lrg_mesh_data_set_faces (mesh, faces, 2, 8);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), ==, 2);
	before = lrg_mesh_data_copy (mesh);

	lrg_procedural_point_init (&point);
	g_assert_true (lrg_procedural_point_set_from_mesh (&point, mesh, 0, 0.2f, 0.2f));
	g_assert_false (lrg_procedural_point_set_from_mesh (&point, mesh, 1, 0.2f, 0.2f));

	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*uses vertex*");
	g_assert_false (lrg_procedural_texture_compute_curvature (mesh, NULL));
	g_test_assert_expected_messages ();
	g_assert_false (lrg_procedural_texture_apply_to_mesh (texture, mesh, 0.0f, TRUE, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);
	g_assert_false (lrg_procedural_texture_displace_mesh (texture, mesh, 0.0f, 0.5f, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);
	image = lrg_procedural_texture_render_mesh_image (texture, mesh, LRG_PROCEDURAL_CHANNEL_COLOR, 16, 16, 1, &error);
	g_assert_null (image);
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);

	g_assert_cmpuint (lrg_mesh_data_get_n_layers (mesh), ==, 0);
	g_assert_null (lrg_mesh_data_get_colors (mesh, NULL));
	g_assert_cmpmem (lrg_mesh_data_get_positions (mesh, NULL), n * 3 * sizeof (gfloat),
	                 lrg_mesh_data_get_positions (before, NULL), n * 3 * sizeof (gfloat));
}

/* the image has the layer the texture reads, whatever its place in the mesh;
 * so do the vertex colours */
static void
test_many_layers (void)
{
	g_autoptr(LrgProceduralTexture) texture =
		load ("- {id: a, type: layer, params: {name: mask}}\n"
		      "- {id: out, type: pbr_output, inputs: {roughness: a.value}}\n");
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	g_autoptr(GrlImage) image = NULL;
	const guint8 *pixel;
	g_autoptr(GError) error = NULL;
	const gfloat uvs[8] = { 0, 0, 1, 0, 1, 1, 0, 1 };
	const gfloat none[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	const gfloat full[4] = { 0.8f, 0.8f, 0.8f, 0.8f };
	const gfloat *rough;
	guint i;

	for (i = 0; i < 4; i++)
		lrg_mesh_data_add_vertex (mesh, uvs[i * 2], uvs[i * 2 + 1], 0.0f);
	lrg_mesh_data_add_quad (mesh, 0, 1, 2, 3);
	lrg_mesh_data_set_uvs (mesh, uvs, 8);
	for (i = 0; i < LRG_PROCEDURAL_POINT_MAX_LAYERS + 2u; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("other%u", i);

		lrg_mesh_data_set_layer (mesh, name, 1, none, 4);
	}
	lrg_mesh_data_set_layer (mesh, "mask", 1, full, 4);

	image = lrg_procedural_texture_render_mesh_image (texture, mesh, LRG_PROCEDURAL_CHANNEL_ROUGHNESS, 8, 8, 1,
	                                                  &error);
	g_assert_no_error (error);
	pixel = grl_image_get_pixels (image, NULL) + (4 * 8 + 4) * 4;
	g_assert_cmpint (ABS ((gint) pixel[0] - 204), <=, 1);

	g_assert_true (lrg_procedural_texture_apply_to_mesh (texture, mesh, 0.0f, TRUE, &error));
	rough = lrg_mesh_data_get_layer (mesh, "roughness", NULL, NULL);
	g_assert_cmpfloat_with_epsilon (rough[0], 0.8f, 1e-3f);
}

/* ==========================================================================
 * Threads
 * ========================================================================== */

static gpointer
evaluate_thread (gpointer data)
{
	LrgProceduralTexture *texture = LRG_PROCEDURAL_TEXTURE (data);
	gfloat *sum = g_new0 (gfloat, 1);
	guint i;

	for (i = 0; i < 3000; i++)
		*sum += evaluate_at (texture, i * 0.013f, i * 0.0071f, i * 0.0031f, 0.001f).height;
	return sum;
}

static void
test_threads (void)
{
	g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new_preset (LRG_PROCEDURAL_PRESET_STONE);
	GThread *threads[4];
	gfloat first = 0.0f;
	guint i;

	/* nobody prepared the graph: they all want to */
	for (i = 0; i < 4; i++)
		threads[i] = g_thread_new ("evaluate", evaluate_thread, texture);
	for (i = 0; i < 4; i++)
	{
		g_autofree gfloat *sum = g_thread_join (threads[i]);

		if (i == 0)
			first = *sum;
		g_assert_cmpfloat (*sum, ==, first);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/procedural-texture/library/shared-nodes", test_shared_nodes);
	g_test_add_func ("/procedural-texture/library/shader-graph-document", test_shader_graph_document);
	g_test_add_func ("/procedural-texture/graph/errors", test_errors);
	g_test_add_func ("/procedural-texture/graph/from-code", test_build_from_code);
	g_test_add_func ("/procedural-texture/graph/round-trip", test_round_trip);
	g_test_add_func ("/procedural-texture/graph/parameters", test_parameters);
	g_test_add_func ("/procedural-texture/kernels/maths", test_maths);
	g_test_add_func ("/procedural-texture/kernels/point-inputs", test_point_inputs);
	g_test_add_func ("/procedural-texture/kernels/band-limit", test_band_limit);
	g_test_add_func ("/procedural-texture/kernels/far-average", test_far_average);
	g_test_add_func ("/procedural-texture/presets/all", test_presets);
	g_test_add_func ("/procedural-texture/presets/feather-layers", test_feather_layers);
	g_test_add_func ("/procedural-texture/presets/seed", test_seed);
	g_test_add_func ("/procedural-texture/image/normal", test_normal);
	g_test_add_func ("/procedural-texture/image/channels", test_images);
	g_test_add_func ("/procedural-texture/image/tileable", test_tileable);
	g_test_add_func ("/procedural-texture/image/material", test_save_material);
	g_test_add_func ("/procedural-texture/mesh/colors", test_mesh_colors);
	g_test_add_func ("/procedural-texture/mesh/curvature", test_curvature);
	g_test_add_func ("/procedural-texture/mesh/displace", test_displace);
	g_test_add_func ("/procedural-texture/mesh/point", test_point_from_mesh);
	g_test_add_func ("/procedural-texture/mesh/stale-indices", test_stale_indices);
	g_test_add_func ("/procedural-texture/mesh/many-layers", test_many_layers);
	g_test_add_func ("/procedural-texture/threads", test_threads);
	g_test_add_func ("/procedural-texture/library/defaults", test_defaults);
	g_test_add_func ("/procedural-texture/graph/refused-numbers", test_refused_numbers);
	g_test_add_func ("/procedural-texture/graph/names", test_names);
	g_test_add_func ("/procedural-texture/kernels/extreme-numbers", test_extreme_numbers);
	g_test_add_func ("/procedural-texture/kernels/negative-gain", test_negative_gain);
	g_test_add_func ("/procedural-texture/kernels/ramp-far-out", test_ramp_far_out);
	g_test_add_func ("/procedural-texture/image/material-state", test_material_state);
	g_test_add_func ("/procedural-texture/mesh/displace-constant", test_displace_constant);

	return g_test_run ();
}
