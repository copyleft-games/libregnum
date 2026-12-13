/* lrg-editor-server-voxel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The voxel.* IPC methods. They edit a voxel-world node's world through
 * the editor's shared LrgEditorVoxelBrush, so every edit is undoable
 * exactly like a viewport stroke, and they report the brush state the
 * Voxel panel shows. Cells are [x, y, z] arrays in voxel coordinates;
 * blocks are ids or names; faces are "pos-x" .. "neg-z".
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-server-private.h"
#include "lrg-editor.h"
#include "lrg-editor-voxel-store.h"
#include "lrg-node.h"
#include "lrg-node-visual.h"
#include "../voxel/lrg-voxel-raycast.h"
#include "../voxel/lrg-voxel-model.h"
#include "../voxel/lrg-voxel-palette.h"
#include "../voxel/lrg-voxel-renderer.h"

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

/* resolve:
 * A file path made absolute against the project directory (the current
 * directory without a project), like the other file methods. */
static gchar *
resolve (LrgEditorServer *server,
         const gchar     *path)
{
	const gchar *dir = lrg_editor_server_get_project_dir (server);

	if (g_path_is_absolute (path) || dir == NULL)
		return g_canonicalize_filename (path, NULL);
	return g_canonicalize_filename (path, dir);
}

/* p_cell:
 * An [x, y, z] integer array. */
static gboolean
p_cell (JsonObject  *p,
        const gchar *key,
        gint        *out,
        GError     **error)
{
	JsonArray *a;
	guint      i;

	if (!has (p, key) || !JSON_NODE_HOLDS_ARRAY (json_object_get_member (p, key)))
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS,
		             "Missing [x, y, z] parameter '%s'", key);
		return FALSE;
	}
	a = json_object_get_array_member (p, key);
	if (json_array_get_length (a) != 3)
		return bad (error, "A cell is [x, y, z]");
	for (i = 0; i < 3; i++)
	{
		gdouble v = json_array_get_double_element (a, i);

		if (!isfinite (v) || fabs (v) > 1e8)
			return bad (error, "Cell coordinates must be finite");
		out[i] = (gint) floor (v);
	}
	return TRUE;
}

/* p_vec:
 * An [x, y, z] number array. */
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
		out[i] = json_array_get_double_element (a, i);
		if (!isfinite (out[i]))
			return bad (error, "Vector components must be finite");
	}
	return TRUE;
}

/* p_face:
 * A face nick, "none" when absent. */
static gboolean
p_face (JsonObject   *p,
        LrgVoxelFace *out,
        GError      **error)
{
	const gchar *s = p_str (p, "face");
	GEnumClass  *k;
	GEnumValue  *v;

	*out = LRG_VOXEL_FACE_NONE;
	if (s == NULL)
		return TRUE;
	k = g_type_class_ref (LRG_TYPE_VOXEL_FACE);
	v = g_enum_get_value_by_nick (k, s);
	if (v != NULL)
		*out = (LrgVoxelFace) v->value;
	g_type_class_unref (k);
	return (v != NULL) ? TRUE : bad (error, "face is pos-x, neg-x, pos-y, neg-y, pos-z, neg-z or none");
}

/* p_block:
 * "block" (or @key) as an id or a name; FALSE with an error when bad,
 * *found FALSE when absent. */
static gboolean
p_block (JsonObject             *p,
         const gchar            *key,
         LrgVoxelBlockRegistry  *reg,
         guint16                *out,
         gboolean               *found,
         GError                **error)
{
	const gchar *name = p_str (p, key);
	gdouble      id;

	*found = FALSE;
	if (name != NULL)
	{
		guint16 v = lrg_voxel_block_registry_lookup (reg, name);

		if (v == LRG_VOXEL_AIR && g_strcmp0 (name, "air") != 0)
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS, "No block '%s'", name);
			return FALSE;
		}
		*out = v;
		*found = TRUE;
		return TRUE;
	}
	if (p_number (p, key, &id))
	{
		if (id < 0.0 || id >= (gdouble) lrg_voxel_block_registry_get_count (reg))
			return bad (error, "Block id out of range");
		*out = (guint16) id;
		*found = TRUE;
	}
	return TRUE;
}

static JsonNode *
obj (JsonObject *o)
{
	JsonNode *n = json_node_new (JSON_NODE_OBJECT);

	json_node_take_object (n, o);
	return n;
}

static JsonArray *
cell_array (const gint *c)
{
	JsonArray *a = json_array_new ();

	json_array_add_int_element (a, c[0]);
	json_array_add_int_element (a, c[1]);
	json_array_add_int_element (a, c[2]);
	return a;
}

static JsonNode *
changed_node (guint changed)
{
	JsonObject *o = json_object_new ();

	json_object_set_int_member (o, "changed", changed);
	return obj (o);
}

/* world_of:
 * The voxel-world node named by "node" and its world component. */
static LrgVoxelWorldComponent *
world_of (LrgEditorServer  *server,
          JsonObject       *p,
          GError          **error)
{
	LrgEditor              *editor = lrg_editor_server_get_editor (server);
	const gchar            *ref = p_str (p, "node");
	LrgNode                *node;
	LrgNodeVisual          *visual;
	g_autofree gchar       *path = NULL;
	LrgVoxelWorldComponent *comp;

	if (ref == NULL)
	{
		bad (error, "Missing string parameter 'node'");
		return NULL;
	}
	node = lrg_editor_find_node (editor, ref);
	if (node == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
		return NULL;
	}
	visual = lrg_node_get_visual (node);
	if (visual == NULL || lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_VOXEL_WORLD)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS,
		             "Node '%s' is not a voxel world", lrg_node_get_name (node));
		return NULL;
	}
	path = lrg_editor_voxel_node_path (editor, node);
	if (path == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
		             "Voxel world node '%s' has no .rvworld", lrg_node_get_name (node));
		return NULL;
	}
	{
		g_autoptr(GError) local = NULL;

		comp = lrg_editor_voxel_store_get_world (editor, path, &local);
		if (comp == NULL)
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "%s", local->message);
			return NULL;
		}
	}
	return comp;
}

/* brush_for:
 * The shared brush pointed at the node's world, with "block" applied. */
static LrgEditorVoxelBrush *
brush_for (LrgEditorServer         *server,
           LrgVoxelWorldComponent  *comp,
           JsonObject              *p,
           GError                 **error)
{
	LrgEditorVoxelBrush *brush = lrg_editor_voxel_store_get_brush (lrg_editor_server_get_editor (server));
	LrgVoxelWorld       *world = lrg_voxel_world_component_get_world (comp);
	guint16              block = 0;
	gboolean             found = FALSE;

	lrg_editor_voxel_brush_set_world (brush, world);
	if (!p_block (p, "block", lrg_voxel_world_get_registry (world), &block, &found, error))
		return NULL;
	if (found && block != LRG_VOXEL_AIR)
		lrg_editor_voxel_brush_set_block (brush, block);
	return brush;
}

/* write_id:
 * The id a shape writes: "block" (0 / "air" clears), else the brush's. */
static gboolean
write_id (LrgVoxelWorldComponent *comp,
          LrgEditorVoxelBrush    *brush,
          JsonObject             *p,
          guint16                *out,
          GError                **error)
{
	gboolean found = FALSE;

	if (!p_block (p, "block", lrg_voxel_world_get_registry (lrg_voxel_world_component_get_world (comp)), out, &found,
	              error))
		return FALSE;
	if (!found)
		*out = lrg_editor_voxel_brush_get_block (brush);
	return TRUE;
}

/* brush_state:
 * The brush as JSON. */
static JsonObject *
brush_state (LrgEditorVoxelBrush *brush)
{
	JsonObject  *o = json_object_new ();
	GEnumClass  *k = g_type_class_ref (LRG_TYPE_EDITOR_VOXEL_TOOL);
	GEnumValue  *v = g_enum_get_value (k, (gint) lrg_editor_voxel_brush_get_tool (brush));
	LrgEditorVoxelMirror m = lrg_editor_voxel_brush_get_mirror (brush);
	gchar        mirror[4];
	guint        n = 0;

	json_object_set_string_member (o, "tool", v != NULL ? v->value_nick : "add");
	g_type_class_unref (k);
	json_object_set_int_member (o, "block", lrg_editor_voxel_brush_get_block (brush));
	json_object_set_int_member (o, "size", lrg_editor_voxel_brush_get_size (brush));
	if (m & LRG_EDITOR_VOXEL_MIRROR_X)
		mirror[n++] = 'x';
	if (m & LRG_EDITOR_VOXEL_MIRROR_Y)
		mirror[n++] = 'y';
	if (m & LRG_EDITOR_VOXEL_MIRROR_Z)
		mirror[n++] = 'z';
	mirror[n] = '\0';
	json_object_set_string_member (o, "mirror", mirror);
	return o;
}

/* ==========================================================================
 * Methods
 * ========================================================================== */

static JsonNode *
m_voxel_info (LrgEditorServer  *server,
              JsonObject       *params,
              gpointer          user_data,
              GError          **error)
{
	LrgVoxelWorldComponent *comp = world_of (server, params, error);
	LrgVoxelWorld          *world;
	LrgVoxelBlockRegistry  *reg;
	LrgVoxelRendererStats   stats;
	JsonObject             *o;
	JsonArray              *blocks;
	g_autoptr(GArray)       modified = NULL;
	guint                   i;

	if (comp == NULL)
		return NULL;
	world = lrg_voxel_world_component_get_world (comp);
	reg = lrg_voxel_world_get_registry (world);
	o = json_object_new ();
	json_object_set_double_member (o, "voxel_size", lrg_voxel_world_get_voxel_size (world));
	json_object_set_int_member (o, "chunks", lrg_voxel_world_get_chunk_count (world));
	modified = lrg_voxel_world_get_modified_chunks (world);
	json_object_set_int_member (o, "modified_chunks", modified->len / 3);
	json_object_set_int_member (o, "edits", (gint64) lrg_voxel_world_get_edit_count (world));
	json_object_set_boolean_member (o, "streamed", lrg_voxel_world_component_get_streamer (comp) != NULL);
	json_object_set_boolean_member (o, "dirty",
	                                lrg_editor_voxel_store_is_dirty (lrg_editor_server_get_editor (server), NULL));
	lrg_voxel_renderer_get_stats (lrg_voxel_world_component_get_renderer (comp), &stats);
	json_object_set_int_member (o, "meshed_chunks", stats.chunks);
	json_object_set_int_member (o, "triangles", (gint64) stats.triangles);
	blocks = json_array_new ();
	for (i = 1; i < lrg_voxel_block_registry_get_count (reg); i++)
	{
		JsonObject *b = json_object_new ();
		guint8      c[4];
		gchar       hex[10];

		lrg_voxel_block_registry_get_color (reg, (guint16) i, c);
		g_snprintf (hex, sizeof hex, "#%02x%02x%02x%02x", c[0], c[1], c[2], c[3]);
		json_object_set_int_member (b, "id", i);
		json_object_set_string_member (b, "name", lrg_voxel_block_registry_get_name (reg, (guint16) i));
		json_object_set_string_member (b, "color", hex);
		json_array_add_object_element (blocks, b);
	}
	json_object_set_array_member (o, "blocks", blocks);
	json_object_set_object_member (o, "brush",
	                               brush_state (lrg_editor_voxel_store_get_brush (lrg_editor_server_get_editor (server))));
	return obj (o);
}

static JsonNode *
m_voxel_brush (LrgEditorServer  *server,
               JsonObject       *params,
               gpointer          user_data,
               GError          **error)
{
	LrgEditorVoxelBrush *brush = lrg_editor_voxel_store_get_brush (lrg_editor_server_get_editor (server));
	const gchar         *tool = p_str (params, "tool");
	const gchar         *mirror = p_str (params, "mirror");
	gdouble              size;

	/* the block needs a world to resolve names: a node is optional here */
	if (has (params, "node"))
	{
		LrgVoxelWorldComponent *comp = world_of (server, params, error);

		if (comp == NULL || brush_for (server, comp, params, error) == NULL)
			return NULL;
	}
	if (tool != NULL)
	{
		GEnumClass *k = g_type_class_ref (LRG_TYPE_EDITOR_VOXEL_TOOL);
		GEnumValue *v = g_enum_get_value_by_nick (k, tool);

		if (v != NULL)
			lrg_editor_voxel_brush_set_tool (brush, (LrgEditorVoxelTool) v->value);
		g_type_class_unref (k);
		if (v == NULL)
		{
			bad (error, "tool is add, remove, paint, replace, raise, lower, box, line, fill, extrude or pick");
			return NULL;
		}
	}
	if (p_number (params, "size", &size))
		lrg_editor_voxel_brush_set_size (brush, (guint) CLAMP (size, 0.0, 32.0));
	if (mirror != NULL)
	{
		LrgEditorVoxelMirror m = LRG_EDITOR_VOXEL_MIRROR_NONE;
		gint                 origin[3];
		const gchar         *c;

		for (c = mirror; *c != '\0'; c++)
		{
			if (*c == 'x')
				m |= LRG_EDITOR_VOXEL_MIRROR_X;
			else if (*c == 'y')
				m |= LRG_EDITOR_VOXEL_MIRROR_Y;
			else if (*c == 'z')
				m |= LRG_EDITOR_VOXEL_MIRROR_Z;
			else if (*c != '-')
			{
				bad (error, "mirror is a string of x, y and z (or \"\")");
				return NULL;
			}
		}
		if (has (params, "origin"))
		{
			if (!p_cell (params, "origin", origin, error))
				return NULL;
			lrg_editor_voxel_brush_set_mirror (brush, m, origin);
		}
		else
			lrg_editor_voxel_brush_set_mirror (brush, m, NULL);
	}
	return obj (brush_state (brush));
}

/* m_voxel_apply:
 * The current tool at a list of hits: "points": [[x, y, z], ...] (one
 * stroke, one undo step) with an optional "face". */
static JsonNode *
m_voxel_apply (LrgEditorServer  *server,
               JsonObject       *params,
               gpointer          user_data,
               GError          **error)
{
	LrgVoxelWorldComponent *comp = world_of (server, params, error);
	LrgEditorVoxelBrush    *brush;
	JsonArray              *pts;
	LrgVoxelFace            face;
	gboolean                stroke;
	guint                   changed = 0;
	guint                   i;

	if (comp == NULL || (brush = brush_for (server, comp, params, error)) == NULL || !p_face (params, &face, error))
		return NULL;
	if (!has (params, "points") || !JSON_NODE_HOLDS_ARRAY (json_object_get_member (params, "points")))
	{
		bad (error, "Missing \"points\": [[x, y, z], ...]");
		return NULL;
	}
	pts = json_object_get_array_member (params, "points");
	stroke = lrg_editor_voxel_brush_begin_stroke (brush);
	for (i = 0; i < json_array_get_length (pts); i++)
	{
		JsonNode *n = json_array_get_element (pts, i);
		JsonArray *a;
		gint       c[3];
		guint      k;

		if (!JSON_NODE_HOLDS_ARRAY (n) || json_array_get_length ((a = json_node_get_array (n))) != 3)
			continue;
		for (k = 0; k < 3; k++)
			c[k] = (gint) floor (json_array_get_double_element (a, k));
		changed += lrg_editor_voxel_brush_dab (brush, c, face);
	}
	if (stroke)
		changed = lrg_editor_voxel_brush_end_stroke (brush);
	return changed_node (changed);
}

static JsonNode *
m_voxel_box (LrgEditorServer  *server,
             JsonObject       *params,
             gpointer          user_data,
             GError          **error)
{
	LrgVoxelWorldComponent *comp = world_of (server, params, error);
	LrgEditorVoxelBrush    *brush;
	gint                    a[3];
	gint                    b[3];
	guint16                 id;

	if (comp == NULL || (brush = brush_for (server, comp, params, error)) == NULL ||
	    !p_cell (params, "from", a, error) || !p_cell (params, "to", b, error) ||
	    !write_id (comp, brush, params, &id, error))
		return NULL;
	return changed_node (g_strcmp0 (user_data, "line") == 0 ? lrg_editor_voxel_brush_line (brush, a, b, id)
	                                                         : lrg_editor_voxel_brush_box (brush, a, b, id));
}

static JsonNode *
m_voxel_sphere (LrgEditorServer  *server,
                JsonObject       *params,
                gpointer          user_data,
                GError          **error)
{
	LrgVoxelWorldComponent *comp = world_of (server, params, error);
	LrgEditorVoxelBrush    *brush;
	gint                    c[3];
	gdouble                 r;
	guint16                 id;

	if (comp == NULL || (brush = brush_for (server, comp, params, error)) == NULL ||
	    !p_cell (params, "center", c, error) || !write_id (comp, brush, params, &id, error))
		return NULL;
	if (!p_number (params, "radius", &r) || r < 0.0 || r > 64.0)
	{
		bad (error, "radius is 0..64");
		return NULL;
	}
	/* carve is a sphere of air */
	if (g_strcmp0 (user_data, "carve") == 0)
		id = LRG_VOXEL_AIR;
	return changed_node (lrg_editor_voxel_brush_sphere (brush, c, (guint) r, id));
}

static JsonNode *
m_voxel_set (LrgEditorServer  *server,
             JsonObject       *params,
             gpointer          user_data,
             GError          **error)
{
	LrgVoxelWorldComponent *comp = world_of (server, params, error);
	LrgEditor              *editor = lrg_editor_server_get_editor (server);
	LrgEditorVoxelBrush    *brush;
	JsonArray              *cells;
	guint16                 id;
	guint                   changed = 0;
	guint                   i;

	if (comp == NULL || (brush = brush_for (server, comp, params, error)) == NULL ||
	    !write_id (comp, brush, params, &id, error))
		return NULL;
	if (!has (params, "cells") || !JSON_NODE_HOLDS_ARRAY (json_object_get_member (params, "cells")))
	{
		bad (error, "Missing \"cells\": [[x, y, z], ...]");
		return NULL;
	}
	cells = json_object_get_array_member (params, "cells");
	/* every cell in one undo step */
	lrg_editor_begin_group (editor, "Set Voxels");
	for (i = 0; i < json_array_get_length (cells); i++)
	{
		JsonNode  *n = json_array_get_element (cells, i);
		JsonArray *a;
		gint       c[3];
		guint      k;

		if (!JSON_NODE_HOLDS_ARRAY (n) || json_array_get_length ((a = json_node_get_array (n))) != 3)
			continue;
		for (k = 0; k < 3; k++)
			c[k] = (gint) floor (json_array_get_double_element (a, k));
		changed += lrg_editor_voxel_brush_box (brush, c, c, id);
	}
	lrg_editor_end_group (editor);
	return changed_node (changed);
}

static JsonNode *
m_voxel_fill (LrgEditorServer  *server,
              JsonObject       *params,
              gpointer          user_data,
              GError          **error)
{
	LrgVoxelWorldComponent *comp = world_of (server, params, error);
	LrgEditorVoxelBrush    *brush;
	gint                    seed[3];
	gdouble                 max = 0.0;
	LrgVoxelFace            face;

	if (comp == NULL || (brush = brush_for (server, comp, params, error)) == NULL ||
	    !p_cell (params, "seed", seed, error) || !p_face (params, &face, error))
		return NULL;
	p_number (params, "max", &max);
	if (g_strcmp0 (user_data, "extrude") == 0)
		return changed_node (lrg_editor_voxel_brush_extrude (brush, seed, face, (guint) CLAMP (max, 0.0, 1e7)));
	return changed_node (lrg_editor_voxel_brush_fill (brush, seed, (guint) CLAMP (max, 0.0, 1e7)));
}

static JsonNode *
m_voxel_get (LrgEditorServer  *server,
             JsonObject       *params,
             gpointer          user_data,
             GError          **error)
{
	LrgVoxelWorldComponent *comp = world_of (server, params, error);
	LrgVoxelWorld          *world;
	JsonObject             *o;
	gint                    c[3];
	guint16                 id;

	if (comp == NULL || !p_cell (params, "cell", c, error))
		return NULL;
	world = lrg_voxel_world_component_get_world (comp);
	id = lrg_voxel_world_get_voxel (world, c[0], c[1], c[2]);
	o = json_object_new ();
	json_object_set_int_member (o, "id", id);
	json_object_set_string_member (o, "name", (id == LRG_VOXEL_AIR) ? "air"
	                               : lrg_voxel_block_registry_get_name (lrg_voxel_world_get_registry (world), id));
	json_object_set_int_member (o, "density", lrg_voxel_world_get_density (world, c[0], c[1], c[2]));
	/* "pick" also makes it the brush's block */
	if (g_strcmp0 (user_data, "pick") == 0 && id != LRG_VOXEL_AIR)
	{
		LrgEditorVoxelBrush *brush = lrg_editor_voxel_store_get_brush (lrg_editor_server_get_editor (server));

		lrg_editor_voxel_brush_set_world (brush, world);
		lrg_editor_voxel_brush_pick (brush, c);
	}
	return obj (o);
}

static JsonNode *
m_voxel_raycast (LrgEditorServer  *server,
                 JsonObject       *params,
                 gpointer          user_data,
                 GError          **error)
{
	LrgVoxelWorldComponent *comp = world_of (server, params, error);
	LrgVoxelWorld          *world;
	LrgVoxelRayHit          hit;
	JsonObject             *o;
	gdouble                 origin[3];
	gdouble                 dir[3];
	gdouble                 max = 256.0;

	if (comp == NULL || !p_vec (params, "origin", origin, error) || !p_vec (params, "direction", dir, error))
		return NULL;
	if (dir[0] == 0.0 && dir[1] == 0.0 && dir[2] == 0.0)
	{
		bad (error, "direction must not be zero");
		return NULL;
	}
	p_number (params, "max", &max);
	world = lrg_voxel_world_component_get_world (comp);
	o = json_object_new ();
	if (!lrg_voxel_world_raycast (world, LRG_VOXEL_RAY_VISIBLE, origin[0], origin[1], origin[2], dir[0], dir[1],
	                              dir[2], CLAMP (max, 0.0, 4096.0), &hit))
	{
		json_object_set_boolean_member (o, "hit", FALSE);
		return obj (o);
	}
	{
		gint        cell[3] = { hit.x, hit.y, hit.z };
		gint        prev[3] = { hit.prev_x, hit.prev_y, hit.prev_z };
		GEnumClass *k = g_type_class_ref (LRG_TYPE_VOXEL_FACE);
		GEnumValue *v = g_enum_get_value (k, (gint) hit.face);

		json_object_set_boolean_member (o, "hit", TRUE);
		json_object_set_array_member (o, "cell", cell_array (cell));
		json_object_set_array_member (o, "previous", cell_array (prev));
		json_object_set_string_member (o, "face", v != NULL ? v->value_nick : "none");
		g_type_class_unref (k);
		json_object_set_int_member (o, "id", hit.id);
		json_object_set_string_member (o, "name",
		                               lrg_voxel_block_registry_get_name (lrg_voxel_world_get_registry (world), hit.id));
		json_object_set_double_member (o, "distance", hit.distance);
	}
	return obj (o);
}

/* nearest_block:
 * The registry block closest in colour to @rgba (solid blocks only). */
static guint16
nearest_block (LrgVoxelBlockRegistry *reg,
               const guint8          *rgba)
{
	guint16 best = 1;
	guint   best_d = G_MAXUINT;
	guint   i;

	for (i = 1; i < lrg_voxel_block_registry_get_count (reg); i++)
	{
		guint8 c[4];
		gint   dr;
		gint   dg;
		gint   db;
		guint  d;

		lrg_voxel_block_registry_get_color (reg, (guint16) i, c);
		dr = (gint) c[0] - rgba[0];
		dg = (gint) c[1] - rgba[1];
		db = (gint) c[2] - rgba[2];
		d = (guint) (dr * dr + dg * dg + db * db);
		if (d < best_d)
		{
			best_d = d;
			best = (guint16) i;
		}
	}
	return best;
}

/* m_voxel_import:
 * Stamps a model file into the world at "at" (one undo step); each
 * palette colour becomes the nearest block. */
static JsonNode *
m_voxel_import (LrgEditorServer  *server,
                JsonObject       *params,
                gpointer          user_data,
                GError          **error)
{
	LrgVoxelWorldComponent   *comp = world_of (server, params, error);
	LrgEditor                *editor = lrg_editor_server_get_editor (server);
	LrgEditorVoxelBrush      *brush;
	g_autoptr(LrgVoxelModel)  model = NULL;
	g_autoptr(LrgVoxelVolume) flat = NULL;
	g_autoptr(GError)         local = NULL;
	LrgVoxelBlockRegistry    *reg;
	const gchar              *path = p_str (params, "path");
	guint16                   map[256];
	gint                      at[3];
	guint                     sx;
	guint                     sy;
	guint                     sz;
	guint                     x;
	guint                     y;
	guint                     z;
	guint                     changed = 0;
	guint                     i;

	if (comp == NULL || (brush = brush_for (server, comp, params, error)) == NULL || !p_cell (params, "at", at, error))
		return NULL;
	if (path == NULL)
	{
		bad (error, "Missing string parameter 'path'");
		return NULL;
	}
	{
		g_autofree gchar *abs = resolve (server, path);

		model = lrg_voxel_model_new_from_file (abs, &local);
	}
	if (model == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "%s", local->message);
		return NULL;
	}
	flat = lrg_voxel_model_flatten (model, 0, NULL);
	if (flat == NULL)
		return changed_node (0);
	reg = lrg_voxel_world_get_registry (lrg_voxel_world_component_get_world (comp));
	if (lrg_voxel_block_registry_get_count (reg) < 2)
	{
		bad (error, "The world has no blocks to map the model's colours to");
		return NULL;
	}
	for (i = 1; i < 256; i++)
	{
		guint8 c[4];

		lrg_voxel_palette_get_color (lrg_voxel_model_get_palette (model), i, c);
		map[i] = nearest_block (reg, c);
	}
	map[0] = LRG_VOXEL_AIR;
	lrg_voxel_volume_get_size (flat, &sx, &sy, &sz);
	/* one box per voxel inside one group: one undo step */
	lrg_editor_begin_group (editor, "Import Voxel Model");
	for (z = 0; z < sz; z++)
		for (y = 0; y < sy; y++)
			for (x = 0; x < sx; x++)
			{
				guint16 id = lrg_voxel_volume_get (flat, (gint) x, (gint) y, (gint) z);
				gint    c[3];

				if (id == LRG_VOXEL_AIR)
					continue;
				c[0] = at[0] + (gint) x;
				c[1] = at[1] + (gint) y;
				c[2] = at[2] + (gint) z;
				changed += lrg_editor_voxel_brush_box (brush, c, c, map[MIN (id, 255u)]);
			}
	lrg_editor_end_group (editor);
	return changed_node (changed);
}

/* m_voxel_export:
 * Writes a box of the world as a model (.rvoxel, .vox or .qb): block
 * colours become palette entries. */
static JsonNode *
m_voxel_export (LrgEditorServer  *server,
                JsonObject       *params,
                gpointer          user_data,
                GError          **error)
{
	LrgVoxelWorldComponent   *comp = world_of (server, params, error);
	g_autoptr(LrgVoxelModel)  model = NULL;
	g_autoptr(LrgVoxelVolume) vol = NULL;
	g_autoptr(GError)         local = NULL;
	LrgVoxelWorld            *world;
	LrgVoxelBlockRegistry    *reg;
	const gchar              *path = p_str (params, "path");
	g_autofree gchar         *abs = NULL;
	guint8                    slot[65536];
	guint                     used = 0;
	gint                      a[3];
	gint                      b[3];
	gint                      lo[3];
	gint                      size[3];
	gint                      x;
	gint                      y;
	gint                      z;
	guint                     k;
	JsonObject               *o;

	if (comp == NULL || !p_cell (params, "from", a, error) || !p_cell (params, "to", b, error))
		return NULL;
	if (path == NULL)
	{
		bad (error, "Missing string parameter 'path'");
		return NULL;
	}
	for (k = 0; k < 3; k++)
	{
		lo[k] = MIN (a[k], b[k]);
		size[k] = ABS (a[k] - b[k]) + 1;
		if (size[k] > 256)
		{
			bad (error, "An export box is at most 256 voxels on an edge");
			return NULL;
		}
	}
	world = lrg_voxel_world_component_get_world (comp);
	reg = lrg_voxel_world_get_registry (world);
	model = lrg_voxel_model_new ();
	lrg_voxel_model_set_voxel_size (model, lrg_voxel_world_get_voxel_size (world));
	vol = lrg_voxel_volume_new ((guint) size[0], (guint) size[1], (guint) size[2]);
	memset (slot, 0, sizeof slot);
	for (z = 0; z < size[2]; z++)
		for (y = 0; y < size[1]; y++)
			for (x = 0; x < size[0]; x++)
			{
				guint16 id = lrg_voxel_world_get_voxel (world, lo[0] + x, lo[1] + y, lo[2] + z);

				if (id == LRG_VOXEL_AIR)
					continue;
				/* each block id gets a palette entry (up to 255) */
				if (slot[id] == 0)
				{
					guint8 c[4];

					if (used == 255)
					{
						bad (error, "The box holds more than 255 different blocks");
						return NULL;
					}
					slot[id] = (guint8) ++used;
					lrg_voxel_block_registry_get_color (reg, id, c);
					lrg_voxel_palette_set_color (lrg_voxel_model_get_palette (model), slot[id], c[0], c[1], c[2], c[3]);
				}
				lrg_voxel_volume_set (vol, x, y, z, slot[id]);
			}
	lrg_voxel_model_add_part (model, "export", vol, lo[0], lo[1], lo[2]);
	abs = resolve (server, path);
	if (!lrg_voxel_model_save_to_file (model, abs, &local))
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "%s", local->message);
		return NULL;
	}
	o = json_object_new ();
	json_object_set_string_member (o, "path", abs);
	json_object_set_int_member (o, "voxels", (gint64) lrg_voxel_volume_count_non_air (vol));
	json_object_set_int_member (o, "colors", used);
	return obj (o);
}

static JsonNode *
m_voxel_save (LrgEditorServer  *server,
              JsonObject       *params,
              gpointer          user_data,
              GError          **error)
{
	g_autoptr(GError) local = NULL;
	JsonObject       *o;

	if (!lrg_editor_voxel_store_save_all (lrg_editor_server_get_editor (server), &local))
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "%s", local->message);
		return NULL;
	}
	o = json_object_new ();
	json_object_set_boolean_member (o, "saved", TRUE);
	return obj (o);
}

void
editor_server_register_voxel_tools (LrgEditorServer *self)
{
	static const struct
	{
		const gchar           *name;
		LrgEditorServerMethod  func;
		const gchar           *data;
	} table[] = {
		{ "voxel.info", m_voxel_info, NULL },
		{ "voxel.brush", m_voxel_brush, NULL },
		{ "voxel.apply", m_voxel_apply, NULL },
		{ "voxel.set", m_voxel_set, NULL },
		{ "voxel.box", m_voxel_box, "box" },
		{ "voxel.line", m_voxel_box, "line" },
		{ "voxel.sphere", m_voxel_sphere, "sphere" },
		{ "voxel.carve", m_voxel_sphere, "carve" },
		{ "voxel.fill", m_voxel_fill, "fill" },
		{ "voxel.extrude", m_voxel_fill, "extrude" },
		{ "voxel.get", m_voxel_get, "get" },
		{ "voxel.pick", m_voxel_get, "pick" },
		{ "voxel.raycast", m_voxel_raycast, NULL },
		{ "voxel.import", m_voxel_import, NULL },
		{ "voxel.export", m_voxel_export, NULL },
		{ "voxel.save", m_voxel_save, NULL },
	};
	gsize i;

	for (i = 0; i < G_N_ELEMENTS (table); i++)
		lrg_editor_server_register_method (self, table[i].name, table[i].func, (gpointer) table[i].data, NULL);
}
