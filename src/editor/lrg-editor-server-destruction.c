/* lrg-editor-server-destruction.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The destruction.* IPC methods (0.16): materials, making a node
 * destructible, and the destruction sandbox (LrgEditorDestruction) the
 * Destruction panel drives: preview, detonate, step, play, restore,
 * exploded view, stress overlay, anchors, bake.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-server-private.h"
#include "lrg-editor.h"
#include "lrg-editor-destruction.h"
#include "../level/lrg-node.h"
#include "../destruction/lrg-destruction-material.h"
#include "../destruction/lrg-stress-solver.h"
#include "../destruction/lrg-destructible-terrain2d.h"
#include <graylib.h>

/* ==========================================================================
 * Parameter helpers
 * ========================================================================== */

static gboolean
has (JsonObject  *p,
     const gchar *key)
{
	return p != NULL && json_object_has_member (p, key) && !JSON_NODE_HOLDS_NULL (json_object_get_member (p, key));
}

static gboolean
bad (GError      **error,
     const gchar  *message)
{
	g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS, message);
	return FALSE;
}

/* nbad: an invalid-params failure from a method */
static JsonNode *
nbad (GError      **error,
      const gchar  *message)
{
	bad (error, message);
	return NULL;
}

static const gchar *
p_str (JsonObject  *p,
       const gchar *key)
{
	JsonNode *n;

	if (!has (p, key))
		return NULL;
	n = json_object_get_member (p, key);
	if (!JSON_NODE_HOLDS_VALUE (n) || json_node_get_value_type (n) != G_TYPE_STRING)
		return NULL;
	return json_node_get_string (n);
}

static gboolean
p_number (JsonObject  *p,
          const gchar *key,
          gdouble     *out)
{
	JsonNode *n;

	if (!has (p, key))
		return FALSE;
	n = json_object_get_member (p, key);
	if (!JSON_NODE_HOLDS_VALUE (n) ||
	    (json_node_get_value_type (n) != G_TYPE_INT64 && json_node_get_value_type (n) != G_TYPE_DOUBLE))
		return FALSE;
	*out = json_node_get_double (n);
	return isfinite (*out);
}

static gboolean
p_bool (JsonObject  *p,
        const gchar *key,
        gboolean    *out)
{
	JsonNode *n;

	if (!has (p, key))
		return FALSE;
	n = json_object_get_member (p, key);
	if (!JSON_NODE_HOLDS_VALUE (n) || json_node_get_value_type (n) != G_TYPE_BOOLEAN)
		return FALSE;
	*out = json_node_get_boolean (n);
	return TRUE;
}

static gboolean
p_vec (JsonObject  *p,
       const gchar *key,
       gdouble     *out,
       GError     **error)
{
	JsonArray *a;
	guint      i;

	if (!has (p, key) || !JSON_NODE_HOLDS_ARRAY (json_object_get_member (p, key)) ||
	    json_array_get_length ((a = json_object_get_array_member (p, key))) != 3)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS,
		             "Missing [x, y, z] parameter '%s'", key);
		return FALSE;
	}
	for (i = 0; i < 3; i++)
	{
		JsonNode *e = json_array_get_element (a, i);
		GType     t = JSON_NODE_HOLDS_VALUE (e) ? json_node_get_value_type (e) : G_TYPE_INVALID;

		/* numbers only: a string, null or nested value is an error, not 0 */
		if (t != G_TYPE_INT64 && t != G_TYPE_DOUBLE)
			return bad (error, "Coordinates must be numbers");
		out[i] = json_node_get_double (e);
		if (!isfinite (out[i]))
			return bad (error, "Coordinates must be finite");
	}
	return TRUE;
}

static gchar *
resolve (LrgEditorServer *server,
         const gchar     *path)
{
	const gchar *dir = lrg_editor_server_get_project_dir (server);

	if (g_path_is_absolute (path) || dir == NULL)
		return g_canonicalize_filename (path, NULL);
	return g_canonicalize_filename (path, dir);
}

static JsonNode *
obj (JsonObject *o)
{
	JsonNode *n = json_node_new (JSON_NODE_OBJECT);

	json_node_take_object (n, o);
	return n;
}

/* fail:
 * A library error as an IPC failure. */
static JsonNode *
fail (GError **error,
      GError  *local)
{
	g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "%s",
	             local != NULL ? local->message : "failed");
	return NULL;
}

static LrgEditorDestruction *
sandbox (LrgEditorServer *server)
{
	LrgEditorDestruction *d = lrg_editor_destruction_get (lrg_editor_server_get_editor (server));

	/* relative fracture paths are the project's */
	if (lrg_editor_server_get_project_dir (server) != NULL)
		lrg_editor_destruction_set_project_dir (d, lrg_editor_server_get_project_dir (server));
	return d;
}

/* stats:
 * The sandbox at a glance: the preview's chunk states, clusters, shards,
 * bonds and the worst load; the view settings. */
static JsonObject *
stats (LrgEditorDestruction *self)
{
	JsonObject          *o = json_object_new ();
	LrgDestructibleMesh *m = lrg_editor_destruction_get_mesh (self);

	json_object_set_boolean_member (o, "active", m != NULL);
	json_object_set_boolean_member (o, "playing", lrg_editor_destruction_get_playing (self));
	json_object_set_double_member (o, "exploded", lrg_editor_destruction_get_exploded (self));
	json_object_set_boolean_member (o, "stress", lrg_editor_destruction_get_stress_overlay (self));
	if (m == NULL)
		return o;
	{
		LrgStressSolver *s = lrg_destructible_mesh_get_stress_solver (m);
		guint            nb = s != NULL ? lrg_stress_solver_get_bond_count (s) : 0;
		guint            broken = 0;
		gdouble          worst = 0.0;
		guint            i;

		for (i = 0; i < nb; i++)
		{
			if (lrg_stress_solver_is_bond_broken (s, i))
				broken++;
			else
				worst = MAX (worst, lrg_stress_solver_get_bond_load (s, i));
		}
		json_object_set_string_member (o, "node", lrg_editor_destruction_get_node_guid (self));
		json_object_set_int_member (o, "chunks", lrg_destructible_mesh_get_chunk_count (m));
		json_object_set_int_member (o, "attached", lrg_destructible_mesh_count_chunks (m, LRG_DESTRUCTION_CHUNK_ATTACHED));
		json_object_set_int_member (o, "falling", lrg_destructible_mesh_count_chunks (m, LRG_DESTRUCTION_CHUNK_FALLING));
		json_object_set_int_member (o, "gone", lrg_destructible_mesh_count_chunks (m, LRG_DESTRUCTION_CHUNK_GONE));
		json_object_set_int_member (o, "clusters", lrg_destructible_mesh_get_cluster_count (m));
		json_object_set_int_member (o, "shards", lrg_destructible_mesh_get_shard_count (m));
		json_object_set_int_member (o, "bonds", nb);
		json_object_set_int_member (o, "broken", broken);
		json_object_set_double_member (o, "max_load", worst);
	}
	return o;
}

/* ==========================================================================
 * Materials
 * ========================================================================== */

static JsonObject *
material_json (LrgDestructionMaterial *m)
{
	JsonObject *o = json_object_new ();
	GEnumClass *k = g_type_class_ref (LRG_TYPE_FRACTURE_PATTERN);
	GEnumValue *ev = g_enum_get_value (k, (gint) lrg_destruction_material_get_pattern (m));

	json_object_set_string_member (o, "name", lrg_destruction_material_get_name (m));
	json_object_set_double_member (o, "density", lrg_destruction_material_get_density (m));
	json_object_set_double_member (o, "tensile", lrg_destruction_material_get_tensile_strength (m));
	json_object_set_double_member (o, "compressive", lrg_destruction_material_get_compressive_strength (m));
	json_object_set_double_member (o, "shear", lrg_destruction_material_get_shear_strength (m));
	json_object_set_double_member (o, "toughness", lrg_destruction_material_get_toughness (m));
	json_object_set_double_member (o, "hardness", lrg_destruction_material_get_hardness (m));
	json_object_set_double_member (o, "blast_resistance", lrg_destruction_material_get_blast_resistance (m));
	json_object_set_string_member (o, "pattern", ev != NULL ? ev->value_nick : "");
	json_object_set_boolean_member (o, "deformable", lrg_destruction_material_get_deformable (m));
	g_type_class_unref (k);
	return o;
}

static JsonNode *
m_materials (LrgEditorServer  *server,
             JsonObject       *params,
             gpointer          user_data,
             GError          **error)
{
	const gchar *const *names = lrg_destruction_material_list_presets ();
	JsonArray          *a = json_array_new ();
	JsonObject         *o = json_object_new ();
	guint               i;

	for (i = 0; names[i] != NULL; i++)
	{
		g_autoptr(LrgDestructionMaterial) m = lrg_destruction_material_new_preset (names[i], NULL);

		if (m != NULL)
			json_array_add_object_element (a, material_json (m));
	}
	json_object_set_array_member (o, "materials", a);
	return obj (o);
}

/* destruction.material.save {preset, path}: a preset as a .rdmat file to
 * start a custom material from */
static JsonNode *
m_material_save (LrgEditorServer  *server,
                 JsonObject       *params,
                 gpointer          user_data,
                 GError          **error)
{
	const gchar                      *preset = p_str (params, "preset");
	const gchar                      *path = p_str (params, "path");
	g_autofree gchar                 *full = NULL;
	g_autoptr(LrgDestructionMaterial) m = NULL;
	g_autoptr(GError)                 local = NULL;
	JsonObject                       *o;

	if (path == NULL)
		return nbad (error, "destruction.material.save needs path");
	m = lrg_destruction_material_new_preset (preset != NULL ? preset : "concrete", &local);
	if (m == NULL)
		return fail (error, local);
	full = resolve (server, path);
	{
		g_autofree gchar *dir = g_path_get_dirname (full);

		g_mkdir_with_parents (dir, 0755);
	}
	if (!lrg_destruction_material_save_to_file (m, full, &local))
		return fail (error, local);
	o = material_json (m);
	json_object_set_string_member (o, "path", full);
	return obj (o);
}

/* ==========================================================================
 * Nodes and the sandbox
 * ========================================================================== */

/* destruction.make {node, material?}: a destructible-mesh3d component */
static JsonNode *
m_make (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditor   *editor = lrg_editor_server_get_editor (server);
	const gchar *ref = p_str (params, "node");
	LrgNode     *node = ref != NULL ? lrg_editor_find_node (editor, ref) : NULL;
	JsonObject  *o;
	gint         before;

	if (node == NULL)
		return nbad (error, "destruction.make needs an existing node");
	before = lrg_editor_destruction_node_component (editor, node);
	o = json_object_new ();
	json_object_set_int_member (o, "component",
	                            lrg_editor_destruction_make_destructible (editor, node, p_str (params, "material")));
	json_object_set_boolean_member (o, "added", before < 0);
	return obj (o);
}

static JsonNode *
m_preview (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	LrgEditorDestruction *self = sandbox (server);
	const gchar          *ref = p_str (params, "node");
	g_autoptr(GError)     local = NULL;

	if (ref == NULL)
		return nbad (error, "destruction.preview needs node");
	if (!lrg_editor_destruction_preview (self, ref, &local))
		return fail (error, local);
	return obj (stats (self));
}

static JsonNode *
m_stop (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorDestruction *self = sandbox (server);

	lrg_editor_destruction_stop (self);
	return obj (stats (self));
}

static JsonNode *
m_stats (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	return obj (stats (sandbox (server)));
}

/* destruction.detonate {kind?, position, direction?, radius?, energy?} */
static JsonNode *
m_detonate (LrgEditorServer  *server,
            JsonObject       *params,
            gpointer          user_data,
            GError          **error)
{
	LrgEditorDestruction *self = sandbox (server);
	gdouble               pos[3];
	gdouble               dir[3];
	gdouble               radius = 2.0;
	gdouble               energy = 5.0e6;
	gboolean              has_dir = has (params, "direction");
	g_autoptr(GError)     local = NULL;
	guint                 hit;
	JsonObject           *o;

	if (!p_vec (params, "position", pos, error))
		return NULL;
	if (has_dir && !p_vec (params, "direction", dir, error))
		return NULL;
	if (has (params, "radius") && !p_number (params, "radius", &radius))
		return nbad (error, "radius must be a number");
	if (has (params, "energy") && !p_number (params, "energy", &energy))
		return nbad (error, "energy must be a number");
	hit = lrg_editor_destruction_detonate (self, p_str (params, "kind"), pos, has_dir ? dir : NULL, radius, energy,
	                                       &local);
	if (local != NULL)
		return fail (error, local);
	o = stats (self);
	json_object_set_int_member (o, "hit", hit);
	return obj (o);
}

/* destruction.step {steps?}: fixed steps of the sandbox (default 60) */
static JsonNode *
m_step (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorDestruction *self = sandbox (server);
	gdouble               steps = 60.0;

	if (has (params, "steps") && (!p_number (params, "steps", &steps) || steps < 0.0 || steps > 3600.0))
		return nbad (error, "steps must be 0 .. 3600");
	if (!lrg_editor_destruction_is_active (self))
		return nbad (error, "No destruction preview (destruction.preview first)");
	lrg_editor_destruction_step (self, (guint) steps);
	return obj (stats (self));
}

static JsonNode *
m_restore (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	LrgEditorDestruction *self = sandbox (server);

	lrg_editor_destruction_restore (self);
	return obj (stats (self));
}

/* destruction.view {playing?, exploded?, stress?}: read or change */
static JsonNode *
m_view (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorDestruction *self = sandbox (server);
	gboolean              b;
	gdouble               d;

	if (has (params, "playing"))
	{
		if (!p_bool (params, "playing", &b))
			return nbad (error, "playing must be true or false");
		lrg_editor_destruction_set_playing (self, b);
	}
	if (has (params, "exploded"))
	{
		if (!p_number (params, "exploded", &d) || d < 0.0 || d > 1.0)
			return nbad (error, "exploded must be 0 .. 1");
		lrg_editor_destruction_set_exploded (self, d);
	}
	if (has (params, "stress"))
	{
		if (!p_bool (params, "stress", &b))
			return nbad (error, "stress must be true or false");
		lrg_editor_destruction_set_stress_overlay (self, b);
	}
	return obj (stats (self));
}

/* destruction.anchor {min, max} adds a box; {clear: true} removes them */
static JsonNode *
m_anchor (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	LrgEditorDestruction *self = sandbox (server);
	g_autoptr(GError)     local = NULL;
	gboolean              clear = FALSE;
	gdouble               lo[3];
	gdouble               hi[3];

	if (p_bool (params, "clear", &clear) && clear)
	{
		if (!lrg_editor_destruction_clear_anchors (self, &local))
			return fail (error, local);
		return obj (stats (self));
	}
	if (!p_vec (params, "min", lo, error) || !p_vec (params, "max", hi, error))
		return NULL;
	if (!lrg_editor_destruction_add_anchor (self, lo, hi, &local))
		return fail (error, local);
	return obj (stats (self));
}

/* destruction.bake {path}: write the preview's fracture and point the
 * component at it (the path as given, relative to the project) */
static JsonNode *
m_bake (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorDestruction *self = sandbox (server);
	const gchar          *path = p_str (params, "path");
	g_autofree gchar     *full = NULL;
	g_autoptr(GError)     local = NULL;
	JsonObject           *o;

	if (path == NULL)
		return nbad (error, "destruction.bake needs path");
	full = resolve (server, path);
	if (!lrg_editor_destruction_bake (self, full, path, &local))
		return fail (error, local);
	o = stats (self);
	json_object_set_string_member (o, "path", full);
	return obj (o);
}

/* ==========================================================================
 * Pixel terrain images (LrgDestructibleTerrain2D assets: a PNG whose
 * opaque colours are the materials; painted in the image editor, carved
 * and filled here)
 * ========================================================================== */

/* the circle parameters of terrain2d.carve / .fill */
static gboolean
p_circle (JsonObject  *params,
          gdouble     *x,
          gdouble     *y,
          gdouble     *radius,
          GError     **error)
{
	if (!p_number (params, "x", x) || !p_number (params, "y", y) || !p_number (params, "radius", radius) ||
	    !(*radius > 0.0) || *radius > 4096.0)
	{
		bad (error, "needs x, y (pixels) and radius (0 .. 4096 pixels)");
		return FALSE;
	}
	return TRUE;
}

static JsonObject *
terrain2d_info (LrgDestructibleTerrain2D *t,
                const gchar              *full)
{
	JsonObject *o = json_object_new ();

	json_object_set_string_member (o, "path", full);
	json_object_set_int_member (o, "width", lrg_destructible_terrain2d_get_width (t));
	json_object_set_int_member (o, "height", lrg_destructible_terrain2d_get_height (t));
	json_object_set_int_member (o, "solid", lrg_destructible_terrain2d_get_solid_count (t));
	return o;
}

/* destruction.terrain2d.info {path}: the image as a terrain */
static JsonNode *
m_t2d_info (LrgEditorServer  *server,
            JsonObject       *params,
            gpointer          user_data,
            GError          **error)
{
	const gchar                        *path = p_str (params, "path");
	g_autofree gchar                   *full = NULL;
	g_autoptr(GError)                   local = NULL;
	g_autoptr(LrgDestructibleTerrain2D) t = NULL;

	if (path == NULL)
		return nbad (error, "destruction.terrain2d.info needs path");
	full = resolve (server, path);
	t = lrg_destructible_terrain2d_new_from_image ("editor", full, 1.0f, NULL, &local);
	if (t == NULL)
		return fail (error, local);
	return obj (terrain2d_info (t, full));
}

/* destruction.terrain2d.carve {path, x, y, radius}: a round hole, the
 * game's carve, written back to the image */
static JsonNode *
m_t2d_carve (LrgEditorServer  *server,
             JsonObject       *params,
             gpointer          user_data,
             GError          **error)
{
	const gchar                        *path = p_str (params, "path");
	g_autofree gchar                   *full = NULL;
	g_autoptr(GError)                   local = NULL;
	g_autoptr(LrgDestructibleTerrain2D) t = NULL;
	gdouble                             x;
	gdouble                             y;
	gdouble                             r;
	guint                               removed;
	JsonObject                         *o;

	if (path == NULL)
		return nbad (error, "destruction.terrain2d.carve needs path");
	if (!p_circle (params, &x, &y, &r, error))
		return NULL;
	full = resolve (server, path);
	t = lrg_destructible_terrain2d_new_from_image ("editor", full, 1.0f, NULL, &local);
	if (t == NULL)
		return fail (error, local);
	removed = lrg_destructible_terrain2d_carve_circle (t, (gfloat) x, (gfloat) y, (gfloat) r);
	if (removed > 0 && !lrg_destructible_terrain2d_save_image (t, full, &local))
		return fail (error, local);
	o = terrain2d_info (t, full);
	json_object_set_int_member (o, "changed", removed);
	return obj (o);
}

/* destruction.terrain2d.fill {path, x, y, radius, color: [r, g, b]}: a
 * round patch of ground (the colour is the material) */
static JsonNode *
m_t2d_fill (LrgEditorServer  *server,
            JsonObject       *params,
            gpointer          user_data,
            GError          **error)
{
	const gchar         *path = p_str (params, "path");
	g_autofree gchar    *full = NULL;
	g_autoptr(GrlImage)  img = NULL;
	g_autoptr(GrlColor)  colour = NULL;
	gdouble              x;
	gdouble              y;
	gdouble              r;
	gdouble              c[3];
	JsonObject          *o;

	if (path == NULL)
		return nbad (error, "destruction.terrain2d.fill needs path");
	if (!p_circle (params, &x, &y, &r, error))
		return NULL;
	if (!p_vec (params, "color", c, error))
		return NULL;
	if (c[0] < 0.0 || c[0] > 255.0 || c[1] < 0.0 || c[1] > 255.0 || c[2] < 0.0 || c[2] > 255.0)
		return nbad (error, "color is [r, g, b], each 0 .. 255");
	full = resolve (server, path);
	img = g_file_test (full, G_FILE_TEST_IS_REGULAR) ? grl_image_new_from_file (full) : NULL;
	if (img == NULL || grl_image_get_width (img) <= 0)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Cannot read the image %s",
		             full);
		return NULL;
	}
	colour = grl_color_new ((guint8) c[0], (guint8) c[1], (guint8) c[2], 255);
	grl_image_draw_circle (img, (gint) floor (x), (gint) floor (y), (gint) ceil (r), colour);
	if (!grl_image_export (img, full))
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Cannot write %s", full);
		return NULL;
	}
	o = json_object_new ();
	json_object_set_string_member (o, "path", full);
	json_object_set_int_member (o, "width", grl_image_get_width (img));
	json_object_set_int_member (o, "height", grl_image_get_height (img));
	return obj (o);
}

void
editor_server_register_destruction (LrgEditorServer *self)
{
	static const struct
	{
		const gchar           *name;
		LrgEditorServerMethod  func;
	} table[] = {
		{ "destruction.materials", m_materials },
		{ "destruction.material.save", m_material_save },
		{ "destruction.make", m_make },
		{ "destruction.preview", m_preview },
		{ "destruction.stop", m_stop },
		{ "destruction.stats", m_stats },
		{ "destruction.detonate", m_detonate },
		{ "destruction.step", m_step },
		{ "destruction.restore", m_restore },
		{ "destruction.view", m_view },
		{ "destruction.anchor", m_anchor },
		{ "destruction.bake", m_bake },
		{ "destruction.terrain2d.info", m_t2d_info },
		{ "destruction.terrain2d.carve", m_t2d_carve },
		{ "destruction.terrain2d.fill", m_t2d_fill },
	};
	gsize i;

	for (i = 0; i < G_N_ELEMENTS (table); i++)
		lrg_editor_server_register_method (self, table[i].name, table[i].func, NULL, NULL);
}
