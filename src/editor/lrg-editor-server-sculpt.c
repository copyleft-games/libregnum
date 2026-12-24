/* lrg-editor-server-sculpt.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Sculpting and what goes with it over IPC: sculpt.* works on a node of the
 * open level like the Sculpt panel does, and mesh.sculpt, mesh.boolean,
 * mesh.remesh, mesh.rig, mesh.paint and mesh.bake turn files into files on a
 * job's thread.
 */

#include "config.h"

#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-model-private.h"
#include "lrg-editor-server-private.h"
#include "lrg-editor.h"
#include "lrg-editor-sculptor.h"
#include "lrg-editor-sculptor-private.h"
#include "lrg-editor-selection.h"
#include "../animation/lrg-bone.h"
#include "../animation/lrg-skeleton.h"
#include "../core/lrg-math3d.h"
#include "../level/lrg-node-visual.h"
#include "../modelling/lrg-mesh-modify.h"
#include "../modelling/lrg-mesh-sculpt-private.h"
#include "../modelling/lrg-sculpt-settings.h"
#include "../scene/lrg-auto-rig.h"
#include "../scene/lrg-gltf-writer.h"
#include "../scene/lrg-mesh-baker.h"
#include "../scene/lrg-mesh-painter.h"
#include "../shading/lrg-procedural-texture.h"

#define MAX_STROKES (4096)
#define MAX_POINTS  (65536)

/* ==========================================================================
 * Strokes
 * ========================================================================== */

/* The members of a stroke that are not settings of the brush. */
static const gchar *const stroke_keys[] = { "points", "view", "by", "preset", "node", "strokes", NULL };

typedef struct
{
	LrgSculptSettings *settings;
	GArray            *points;     /* 4 floats: a place and the pressure */
	gint               view;       /* -1, or the axis looked along, + 3 from below 0 */
	gfloat             by[3];
	gboolean           has_by;
} Stroke;

static void
stroke_free (gpointer data)
{
	Stroke *stroke = data;

	g_clear_object (&stroke->settings);
	g_array_unref (stroke->points);
	g_free (stroke);
}

/* Sets one property of a brush from a JSON value. */
static gboolean
set_setting (LrgSculptSettings  *settings,
             JsonObject         *params,
             const gchar        *key,
             GError            **error)
{
	g_autofree gchar *name = g_strdelimit (g_strdup (key), "_", '-');
	GParamSpec       *pspec = g_object_class_find_property (G_OBJECT_GET_CLASS (settings), name);

	if (pspec == NULL)
		return sp_bad (error, key, "a setting of the brush: brush, radius, strength, falloff, symmetry, detail, ...");
	if (G_IS_PARAM_SPEC_FLOAT (pspec))
	{
		gdouble v = 0.0;

		if (!sp_num (params, key, G_PARAM_SPEC_FLOAT (pspec)->minimum, G_PARAM_SPEC_FLOAT (pspec)->maximum, &v, error))
			return FALSE;
		g_object_set (settings, name, (gfloat) v, NULL);
	}
	else if (G_IS_PARAM_SPEC_UINT (pspec))
	{
		gdouble v = 0.0;

		if (!sp_num (params, key, G_PARAM_SPEC_UINT (pspec)->minimum, G_PARAM_SPEC_UINT (pspec)->maximum, &v, error))
			return FALSE;
		g_object_set (settings, name, (guint) v, NULL);
	}
	else if (G_IS_PARAM_SPEC_BOOLEAN (pspec))
	{
		gboolean v = FALSE;

		if (!sp_bool (params, key, &v, error))
			return FALSE;
		g_object_set (settings, name, v, NULL);
	}
	else if (G_IS_PARAM_SPEC_ENUM (pspec))
	{
		gint v = 0;

		if (!sp_enum (params, key, pspec->value_type, &v, error))
			return FALSE;
		g_object_set (settings, name, v, NULL);
	}
	else if (G_IS_PARAM_SPEC_FLAGS (pspec))
	{
		const gchar *text;
		guint        v = 0;

		if (!sp_str (params, key, FALSE, &text, error))
			return FALSE;
		if (text != NULL && strcmp (text, "none") != 0)
			for (; *text != '\0'; text++)
			{
				if (*text >= 'x' && *text <= 'z')
					v |= 1u << (*text - 'x');
				else if (*text != '+')
					return sp_bad (error, key, "none or planes such as x or x+z");
			}
		g_object_set (settings, name, v, NULL);
	}
	else
	{
		const gchar *text;

		if (!sp_str (params, key, FALSE, &text, error))
			return FALSE;
		if (strcmp (name, "pressure-curve") == 0 && text != NULL)
		{
			/* checked the way a preset is */
			g_autofree gchar             *yaml = g_strdup_printf ("pressure-curve: \"%s\"", text);
			g_autoptr(LrgSculptSettings)  probe = lrg_sculpt_settings_new_from_data (yaml, -1, NULL);

			if (probe == NULL)
				return sp_bad (error, key, "2 to 32 numbers from 0 to 1 with commas");
		}
		g_object_set (settings, name, text, NULL);
	}
	return TRUE;
}

/* The brush of @params: a preset, or the defaults of a named brush, or
 * @base; then every setting that is there. */
static LrgSculptSettings *
read_settings (LrgEditorServer    *server,
               JsonObject         *params,
               LrgSculptSettings  *base,
               GError            **error)
{
	g_autoptr(LrgSculptSettings)  settings = NULL;
	g_autofree gchar             *preset = NULL;
	g_autoptr(GList)              keys = NULL;
	GList                        *l;
	gint                          brush = -1;

	if (!sp_in_file (server, params, "preset", FALSE, &preset, error) ||
	    !sp_enum (params, "brush", LRG_TYPE_SCULPT_BRUSH, &brush, error))
		return NULL;
	if (preset != NULL)
	{
		g_autoptr(GError) local = NULL;

		settings = lrg_sculpt_settings_new_from_file (preset, &local);
		if (settings == NULL)
			return sp_fail (error, local);
	}
	else if (base != NULL)
		settings = lrg_sculpt_settings_copy (base);
	else
		settings = lrg_sculpt_settings_new_for_brush (brush >= 0 ? (LrgSculptBrush) brush : LRG_SCULPT_BRUSH_DRAW);
	keys = params != NULL ? json_object_get_members (params) : NULL;
	for (l = keys; l != NULL; l = l->next)
		if (sp_has (params, l->data) && !g_strv_contains (stroke_keys, l->data) &&
		    !set_setting (settings, params, l->data, error))
			return NULL;
	/* the picture of the brush; a preset loaded its own beside itself */
	if (sp_has (params, "alpha"))
	{
		g_autoptr(GError) local = NULL;

		lrg_sculpt_settings_set_alpha (settings, NULL, 0, 0);
		if (!lrg_sculpt_settings_load_alpha (settings, lrg_editor_server_get_project_dir (server), &local))
			return sp_fail (error, local);
	}
	return g_steal_pointer (&settings);
}

static Stroke *
read_stroke (LrgEditorServer    *server,
             JsonObject         *params,
             LrgSculptSettings  *base,
             GError            **error)
{
	static const gchar *const views[] = { "right", "top", "front", "left", "bottom", "back" };
	static const gchar *const want = "an array of [x, y, z], or [a, b] with a view; a last number more is the pressure";
	Stroke                   *stroke = g_new0 (Stroke, 1);
	const gchar              *view;
	JsonNode                 *node;
	JsonArray                *a;
	guint                     i;
	guint                     size;

	stroke->points = g_array_new (FALSE, FALSE, 4 * sizeof (gfloat));
	stroke->view = -1;
	stroke->settings = read_settings (server, params, base, error);
	if (stroke->settings == NULL || !sp_str (params, "view", FALSE, &view, error) ||
	    !sp_vec (params, "by", 3, stroke->by, &stroke->has_by, error))
		goto fail;
	if (view != NULL)
	{
		for (i = 0; i < G_N_ELEMENTS (views) && strcmp (views[i], view) != 0; i++)
			;
		if (i == G_N_ELEMENTS (views))
		{
			sp_bad (error, "view", "front, back, left, right, top or bottom");
			goto fail;
		}
		stroke->view = (gint) i;
	}
	size = stroke->view >= 0 ? 2 : 3;
	node = sp_has (params, "points") ? json_object_get_member (params, "points") : NULL;
	a = node != NULL && JSON_NODE_HOLDS_ARRAY (node) ? json_node_get_array (node) : NULL;
	if (a == NULL || json_array_get_length (a) == 0 || json_array_get_length (a) > MAX_POINTS)
	{
		sp_bad (error, "points", want);
		goto fail;
	}
	for (i = 0; i < json_array_get_length (a); i++)
	{
		JsonNode  *e = json_array_get_element (a, i);
		JsonArray *p = JSON_NODE_HOLDS_ARRAY (e) ? json_node_get_array (e) : NULL;
		gfloat     v[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		guint      n = p != NULL ? json_array_get_length (p) : 0;
		guint      k;

		if (n != size && n != size + 1)
			n = 0;
		for (k = 0; k < n; k++)
		{
			JsonNode *number = json_array_get_element (p, k);
			GType     type = JSON_NODE_HOLDS_VALUE (number) ? json_node_get_value_type (number) : G_TYPE_INVALID;
			gdouble   x = type == G_TYPE_INT64 || type == G_TYPE_DOUBLE ? json_node_get_double (number) : NAN;

			if (!isfinite (x) || fabs (x) > 1e9)
				n = 0;
			else
				v[k < size ? k : 3] = (gfloat) x;
		}
		if (n == 0)
		{
			sp_bad (error, "points", want);
			goto fail;
		}
		g_array_append_vals (stroke->points, v, 1);
	}
	return stroke;

fail:
	stroke_free (stroke);
	return NULL;
}

/* Whether the brush keeps what it took and wants the hand, not the
 * surface. */
static gboolean
follows_hand (LrgSculptSettings *settings)
{
	gint brush;

	g_object_get (settings, "brush", &brush, NULL);
	return brush == LRG_SCULPT_BRUSH_GRAB || brush == LRG_SCULPT_BRUSH_ELASTIC_GRAB ||
	       brush == LRG_SCULPT_BRUSH_SNAKE_HOOK || brush == LRG_SCULPT_BRUSH_THUMB || brush == LRG_SCULPT_BRUSH_TWIST;
}

/* Does a stroke as one step.  FALSE when it changed nothing. */
static gboolean
apply_stroke (LrgMeshSculpt *sculpt,
              Stroke        *stroke)
{
	g_autoptr(LrgSculptSettings) keep = g_object_ref (lrg_mesh_sculpt_get_settings (sculpt));
	gboolean                     hand = follows_hand (stroke->settings);
	guint                        axis = (guint) MAX (stroke->view, 0) % 3;
	gfloat                       sign = stroke->view >= 3 ? -1.0f : 1.0f;
	gfloat                       depth = 0.0f;
	gfloat                       at[3] = { 0.0f, 0.0f, 0.0f };
	gfloat                       pressure = 1.0f;
	guint                        n = 0;
	guint                        i;
	guint                        k;

	lrg_mesh_sculpt_set_settings (sculpt, stroke->settings);
	lrg_mesh_sculpt_begin_stroke (sculpt);
	for (i = 0; i < stroke->points->len; i++)
	{
		const gfloat *p = &((const gfloat *) (gpointer) stroke->points->data)[i * 4];

		pressure = p[3];
		if (stroke->view < 0)
			memcpy (at, p, sizeof at);
		else
		{
			/* the picture: right is +X seen from the front, -Z from the right,
			 * +X from above; up is +Y, or -Z from above */
			at[axis == 0 ? 2 : 0] = axis == 0 ? -sign * p[0] : axis == 1 ? p[0] : sign * p[0];
			at[axis == 1 ? 2 : 1] = axis == 1 ? -sign * p[1] : p[1];
			if (hand && n > 0)
				at[axis] = depth;
			else
			{
				gfloat       from[3] = { at[0], at[1], at[2] };
				gfloat       way[3] = { 0.0f, 0.0f, 0.0f };
				gfloat       min[3];
				gfloat       max[3];
				LrgMeshPoint point;

				lrg_mesh_data_get_bounds (lrg_mesh_sculpt_get_mesh (sculpt), min, max);
				from[axis] = sign > 0.0f ? max[axis] + 1.0f : min[axis] - 1.0f;
				way[axis] = -sign;
				if (!lrg_mesh_sculpt_ray_cast (sculpt, from, way, &point))
					continue;
				memcpy (at, point.position, sizeof at);
				depth = at[axis];
			}
		}
		lrg_mesh_sculpt_stroke_to (sculpt, at, pressure);
		n++;
	}
	if (stroke->has_by && n > 0)
	{
		for (k = 0; k < 3; k++)
			at[k] += stroke->by[k];
		lrg_mesh_sculpt_stroke_to (sculpt, at, pressure);
	}
	lrg_mesh_sculpt_end_stroke (sculpt);
	lrg_mesh_sculpt_set_settings (sculpt, keep);
	return lrg_mesh_sculpt_get_last_stroke (sculpt) != NULL;
}

/* ==========================================================================
 * sculpt.*
 * ========================================================================== */

/* A sculpt is not part of what Stop brings back, so nobody touches it while
 * the level plays. */
static gboolean
check_not_playing (LrgEditorServer  *server,
                   GError          **error)
{
	if (!editor_sculptor_get_locked (lrg_editor_server_get_editor (server)))
		return TRUE;
	g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
	                     "The level is playing: stop it before you sculpt or save a sculpt");
	return FALSE;
}

/* The node of @params or the selected one, opened. */
static LrgSculptComponent *
get_sculpt (LrgEditorServer  *server,
            JsonObject       *params,
            LrgNode         **out_node,
            GError          **error)
{
	LrgEditor          *editor = lrg_editor_server_get_editor (server);
	const gchar        *ref;
	LrgNode            *node;
	LrgSculptComponent *comp;
	g_autoptr(GError)   local = NULL;

	if (!check_not_playing (server, error) || !sp_str (params, "node", FALSE, &ref, error))
		return NULL;
	node = ref != NULL ? lrg_editor_find_node (editor, ref)
	                   : lrg_editor_selection_get_primary (lrg_editor_get_selection (editor));
	if (node == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "%s%s",
		             ref != NULL ? "No node " : "Name a node, or select one", ref != NULL ? ref : "");
		return NULL;
	}
	lrg_editor_sculptor_set_base_dir (editor, lrg_editor_server_get_project_dir (server));
	comp = lrg_editor_sculptor_open (editor, node, &local);
	if (comp == NULL)
		return sp_fail (error, local);
	if (lrg_sculpt_component_get_sculpt (comp)->in_stroke)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
		                     "Somebody is sculpting it in the viewport at this moment");
		return NULL;
	}
	*out_node = node;
	return comp;
}

/* All settings that a preset would hold. */
static JsonNode *
settings_json (LrgSculptSettings *settings)
{
	JsonObject              *o = json_object_new ();
	guint                    n;
	g_autofree GParamSpec  **all = g_object_class_list_properties (G_OBJECT_GET_CLASS (settings), &n);
	guint                    i;

	for (i = 0; i < n; i++)
	{
		g_auto(GValue)    value = G_VALUE_INIT;
		g_autofree gchar *key = g_strdelimit (g_strdup (all[i]->name), "-", '_');

		g_value_init (&value, all[i]->value_type);
		g_object_get_property (G_OBJECT (settings), all[i]->name, &value);
		if (G_VALUE_HOLDS_FLOAT (&value))
			json_object_set_double_member (o, key, g_value_get_float (&value));
		else if (G_VALUE_HOLDS_UINT (&value))
			json_object_set_int_member (o, key, g_value_get_uint (&value));
		else if (G_VALUE_HOLDS_BOOLEAN (&value))
			json_object_set_boolean_member (o, key, g_value_get_boolean (&value));
		else if (G_VALUE_HOLDS_ENUM (&value))
			json_object_set_string_member (o, key, sp_nick (all[i]->value_type, g_value_get_enum (&value)));
		else if (G_VALUE_HOLDS_FLAGS (&value))
		{
			guint             v = g_value_get_flags (&value);
			g_autofree gchar *text = g_strconcat (v & 1 ? "x" : "", (v & 1) && (v & 6) ? "+" : "", v & 2 ? "y" : "",
			                                      (v & 3) && (v & 4) ? "+" : "", v & 4 ? "z" : "", NULL);

			if ((v & 1) && !(v & 2) && (v & 4))
			{
				g_free (text);
				text = g_strdup ("x+z");
			}
			json_object_set_string_member (o, key, v == 0 ? "none" : text);
		}
		else if (g_value_get_string (&value) != NULL)
			json_object_set_string_member (o, key, g_value_get_string (&value));
	}
	return sp_node (o);
}

static JsonNode *
sculpt_json (LrgEditorServer    *server,
             LrgNode            *node,
             LrgSculptComponent *comp)
{
	LrgEditor     *editor = lrg_editor_server_get_editor (server);
	LrgMeshSculpt *sculpt = lrg_sculpt_component_get_sculpt (comp);
	JsonObject    *o = editor_mesh_to_json (lrg_mesh_sculpt_get_mesh (sculpt));

	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "asset", lrg_node_visual_get_asset (lrg_node_get_visual (node)));
	json_object_set_int_member (o, "undo_bytes", (gint64) lrg_mesh_sculpt_get_undo_size (sculpt));
	json_object_set_boolean_member (o, "dirty", lrg_editor_sculptor_is_dirty (editor));
	json_object_set_member (o, "brush", settings_json (lrg_editor_sculptor_get_settings (editor)));
	return sp_node (o);
}

static JsonNode *
m_sculpt_open (LrgEditorServer  *server,
               JsonObject       *params,
               gpointer          user_data,
               GError          **error)
{
	LrgNode            *node;
	LrgSculptComponent *comp = get_sculpt (server, params, &node, error);

	return comp != NULL ? sculpt_json (server, node, comp) : NULL;
}

static JsonNode *
m_sculpt_brush (LrgEditorServer  *server,
                JsonObject       *params,
                gpointer          user_data,
                GError          **error)
{
	LrgEditor                   *editor = lrg_editor_server_get_editor (server);
	LrgSculptSettings           *shared = lrg_editor_sculptor_get_settings (editor);
	g_autoptr(LrgSculptSettings) fresh = NULL;
	g_autofree gchar            *save = NULL;
	static const gchar *const    exts[] = { ".yaml", NULL };
	guint                        n;
	g_autofree GParamSpec      **all = NULL;
	guint                        i;
	g_autoptr(JsonObject)        rest = json_object_new ();
	g_autoptr(GList)             keys = params != NULL ? json_object_get_members (params) : NULL;
	GList                       *l;
	const guint8                *alpha;
	gsize                        n_alpha;
	guint                        width;

	if (!sp_out_file (server, params, "save", FALSE, exts, &save, error))
		return NULL;
	for (l = keys; l != NULL; l = l->next)
		if (strcmp (l->data, "save") != 0)
			json_object_set_member (rest, l->data, json_node_copy (json_object_get_member (params, l->data)));
	fresh = read_settings (server, rest, shared, error);
	if (fresh == NULL)
		return NULL;
	/* the brush stays the same object: panels and sculpts hold it */
	all = g_object_class_list_properties (G_OBJECT_GET_CLASS (shared), &n);
	for (i = 0; i < n; i++)
	{
		g_auto(GValue) value = G_VALUE_INIT;

		g_value_init (&value, all[i]->value_type);
		g_object_get_property (G_OBJECT (fresh), all[i]->name, &value);
		g_object_set_property (G_OBJECT (shared), all[i]->name, &value);
	}
	alpha = lrg_sculpt_settings_get_alpha (fresh, &n_alpha, &width);
	lrg_sculpt_settings_set_alpha (shared, alpha, n_alpha, width);
	if (save != NULL)
	{
		g_autoptr(GError) local = NULL;

		if (!lrg_sculpt_settings_save_to_file (shared, save, &local))
			return sp_fail (error, local);
	}
	return settings_json (shared);
}

static JsonNode *
m_sculpt_stroke (LrgEditorServer  *server,
                 JsonObject       *params,
                 gpointer          user_data,
                 GError          **error)
{
	LrgEditor          *editor = lrg_editor_server_get_editor (server);
	LrgNode            *node;
	LrgSculptComponent *comp;
	Stroke             *stroke = read_stroke (server, params, lrg_editor_sculptor_get_settings (editor), error);
	JsonNode           *reply;
	gboolean            changed;

	if (stroke == NULL)
		return NULL;
	comp = get_sculpt (server, params, &node, error);
	if (comp == NULL)
	{
		stroke_free (stroke);
		return NULL;
	}
	changed = apply_stroke (lrg_sculpt_component_get_sculpt (comp), stroke);
	stroke_free (stroke);
	if (changed)
		lrg_editor_sculptor_commit (editor, node, "Sculpt");
	reply = sculpt_json (server, node, comp);
	json_object_set_boolean_member (json_node_get_object (reply), "changed", changed);
	return reply;
}

static JsonNode *
m_sculpt_mask (LrgEditorServer  *server,
               JsonObject       *params,
               gpointer          user_data,
               GError          **error)
{
	static const gchar *const extract_exts[] = { ".glb", ".gltf", ".obj", ".rmesh", NULL };
	LrgEditor                *editor = lrg_editor_server_get_editor (server);
	LrgNode                  *node;
	LrgSculptComponent       *comp;
	LrgMeshSculpt            *sculpt;
	const gchar              *op;
	gint                      steps = 1;
	gint                      set = 1;
	gdouble                   value = 1.0;
	gdouble                   thickness = 0.0;
	JsonNode                 *reply;

	if (!sp_str (params, "op", TRUE, &op, error) || !sp_int (params, "steps", 1, 1000, &steps, error) ||
	    !sp_int (params, "face_set", 0, G_MAXINT, &set, error) || !sp_num (params, "value", 0.0, 1.0, &value, error) ||
	    !sp_num (params, "thickness", 0.0, 1e6, &thickness, error))
		return NULL;
	comp = get_sculpt (server, params, &node, error);
	if (comp == NULL)
		return NULL;
	sculpt = lrg_sculpt_component_get_sculpt (comp);
	if (strcmp (op, "fill") == 0)
		lrg_mesh_sculpt_fill_mask (sculpt, (gfloat) value);
	else if (strcmp (op, "clear") == 0)
		lrg_mesh_sculpt_clear_mask (sculpt);
	else if (strcmp (op, "invert") == 0)
		lrg_mesh_sculpt_invert_mask (sculpt);
	else if (strcmp (op, "blur") == 0)
		lrg_mesh_sculpt_blur_mask (sculpt, (guint) steps);
	else if (strcmp (op, "grow") == 0)
		lrg_mesh_sculpt_grow_mask (sculpt, steps);
	else if (strcmp (op, "shrink") == 0)
		lrg_mesh_sculpt_grow_mask (sculpt, -steps);
	else if (strcmp (op, "from-face-set") == 0)
		lrg_mesh_sculpt_mask_face_set (sculpt, (guint) set, (gfloat) value);
	else if (strcmp (op, "to-face-set") == 0)
		lrg_mesh_sculpt_face_set_from_mask (sculpt, (guint) set);
	else if (strcmp (op, "extract") == 0)
	{
		g_autofree gchar       *output = NULL;
		g_autoptr(GError)       local = NULL;
		g_autoptr(EditorModel)  model = NULL;
		LrgMeshData            *mesh;
		JsonObject             *o;

		if (!sp_out_file (server, params, "output", TRUE, extract_exts, &output, error))
			return NULL;
		mesh = lrg_mesh_sculpt_extract_mask (sculpt, (gfloat) thickness, &local);
		if (mesh == NULL)
			return sp_fail (error, local);
		model = editor_model_new (mesh);
		if (!editor_model_save (model, output, FALSE, &local))
			return sp_fail (error, local);
		o = editor_mesh_to_json (mesh);
		json_object_set_string_member (o, "output", output);
		return sp_node (o);
	}
	else
	{
		sp_bad (error, "op", "fill, clear, invert, blur, grow, shrink, from-face-set, to-face-set or extract");
		return NULL;
	}
	lrg_editor_sculptor_commit (editor, node, "Sculpt Mask");
	reply = sculpt_json (server, node, comp);
	return reply;
}

static JsonNode *
m_sculpt_refine (LrgEditorServer  *server,
                 JsonObject       *params,
                 gpointer          user_data,
                 GError          **error)
{
	LrgNode            *node;
	LrgSculptComponent *comp;
	gdouble             detail = 0.0;
	gint                mode = LRG_SCULPT_DETAIL_BOTH;

	if (!sp_num (params, "detail", 1e-6, 1e6, &detail, error) ||
	    !sp_enum (params, "mode", LRG_TYPE_SCULPT_DETAIL_MODE, &mode, error))
		return NULL;
	if (!(detail > 0.0))
	{
		sp_bad (error, "detail", "given: the length of edges");
		return NULL;
	}
	comp = get_sculpt (server, params, &node, error);
	if (comp == NULL)
		return NULL;
	lrg_mesh_sculpt_refine (lrg_sculpt_component_get_sculpt (comp), (gfloat) detail, (LrgSculptDetailMode) mode);
	lrg_editor_sculptor_commit (lrg_editor_server_get_editor (server), node, "Sculpt Detail");
	return sculpt_json (server, node, comp);
}

static JsonNode *
m_sculpt_save (LrgEditorServer  *server,
               JsonObject       *params,
               gpointer          user_data,
               GError          **error)
{
	g_autoptr(GError)  local = NULL;
	JsonObject        *o;

	if (!check_not_playing (server, error))
		return NULL;
	if (!lrg_editor_sculptor_save_all (lrg_editor_server_get_editor (server), &local))
		return sp_fail (error, local);
	o = json_object_new ();
	json_object_set_boolean_member (o, "saved", TRUE);
	return sp_node (o);
}

/* ==========================================================================
 * Files: what the mesh.* jobs share
 * ========================================================================== */

typedef enum { WORK_SCULPT, WORK_BOOLEAN, WORK_REMESH, WORK_RIG, WORK_PAINT, WORK_BAKE } WorkKind;

typedef struct
{
	WorkKind              kind;
	gchar                *path;
	gchar                *other;       /* the second mesh, or the detailed one */
	gchar                *output;

	GPtrArray            *strokes;     /* Stroke */
	gint                  operation;
	gboolean              exact;
	gboolean              voxel;
	gboolean              sharp;
	gdouble               cell;
	gdouble               smooth;
	gdouble               crease;
	gint                  iterations;
	gfloat                matrix[16];
	gboolean              has_matrix;
	gint                  rig;
	LrgAutoRig           *auto_rig;
	LrgProceduralTexture *texture;
	gboolean              colors;
	gint                  width;
	gint                  height;
	gchar                *name;
	guint                 maps;        /* bits of LrgMeshBakeMap */
	gdouble               distance;
	gint                  samples;
} Work;

static void
work_free (gpointer data)
{
	Work *work = data;

	g_free (work->path);
	g_free (work->other);
	g_free (work->output);
	g_free (work->name);
	g_clear_pointer (&work->strokes, g_ptr_array_unref);
	g_clear_object (&work->auto_rig);
	g_clear_object (&work->texture);
	g_free (work);
}

/* Replaces the mesh of a model.  Takes MESH. */
static void
replace_mesh (EditorModel *model,
              LrgMeshData *mesh)
{
	lrg_mesh_data_free (model->mesh);
	model->mesh = mesh;
}

static gboolean
do_boolean (Work         *work,
            EditorModel  *model,
            LrgEditorJob *job,
            GError      **error)
{
	g_autoptr(EditorModel) other = editor_model_load (work->other, error);
	g_autoptr(GPtrArray)   added = NULL;
	LrgMeshData           *mesh = NULL;
	guint                  i;

	if (other == NULL)
		return FALSE;
	if (work->has_matrix)
		lrg_mesh_data_transform (other->mesh, work->matrix);
	/* Unnamed slots of the same number become one.  With a material of its own
	 * a slot has to stay apart, so it gets a name for as long as this takes. */
	added = g_ptr_array_new_with_free_func (g_free);
	for (i = 0; i < other->materials->len; i++)
	{
		gchar *name = NULL;

		if (g_ptr_array_index (other->materials, i) != NULL &&
		    lrg_mesh_data_get_material_slot_name (other->mesh, i) == NULL)
		{
			name = g_strdup_printf ("lrg-boolean-%u", i);
			lrg_mesh_data_set_material_slot_name (other->mesh, i, name);
		}
		g_ptr_array_add (added, name);
	}
	lrg_editor_job_report (job, 0.2, "Combining");
	if (work->exact)
		mesh = lrg_mesh_data_boolean_exact (model->mesh, other->mesh, (LrgMeshBoolean) work->operation, error);
	else
		mesh = lrg_mesh_data_boolean (model->mesh, other->mesh, (LrgMeshBoolean) work->operation, (gfloat) work->cell,
		                              (gfloat) work->smooth, error);
	if (mesh == NULL)
		return FALSE;
	replace_mesh (model, mesh);
	/* the materials of the second mesh come after those of the first, unless
	 * a slot of the same name is there */
	for (i = 0; i < other->materials->len; i++)
	{
		const gchar *name = lrg_mesh_data_get_material_slot_name (other->mesh, i);
		gint         slot = name != NULL ? lrg_mesh_data_find_material_slot (mesh, name) : -1;
		LrgMaterial *material = g_ptr_array_index (other->materials, i);

		/* nothing of it is left */
		if (slot < 0)
			continue;
		if (g_ptr_array_index (added, i) != NULL)
			lrg_mesh_data_set_material_slot_name (mesh, (guint) slot, NULL);
		while ((gint) model->materials->len <= slot)
			g_ptr_array_add (model->materials, NULL);
		if (g_ptr_array_index (model->materials, slot) == NULL && material != NULL)
			g_ptr_array_index (model->materials, slot) = g_object_ref (material);
	}
	for (i = 0; i < other->images->len; i++)
	{
		const ModelImage *image = g_ptr_array_index (other->images, i);

		editor_model_add_image (model, image->material, image->slot, image->image);
	}
	return TRUE;
}

static gboolean
do_remesh (Work         *work,
           EditorModel  *model,
           LrgEditorJob *job,
           GError      **error)
{
	LrgMeshData *mesh;

	lrg_editor_job_report (job, 0.2, "Remeshing");
	mesh = work->voxel ? lrg_mesh_data_remesh (model->mesh, (gfloat) work->cell, work->sharp, error)
	                   : lrg_mesh_data_remesh_even (model->mesh, (gfloat) work->cell, (gfloat) work->crease,
	                                                (guint) work->iterations, error);
	if (mesh == NULL)
		return FALSE;
	replace_mesh (model, mesh);
	return TRUE;
}

static gboolean
do_rig (Work         *work,
        EditorModel  *model,
        LrgEditorJob *job,
        JsonObject   *result,
        GError      **error)
{
	g_autoptr(LrgSkeleton)   skeleton = NULL;
	g_autoptr(LrgGltfWriter) writer = lrg_gltf_writer_new ();
	JsonArray               *bones = json_array_new ();
	GList                   *l;
	guint                    mesh;
	guint                    i;

	lrg_editor_job_report (job, 0.2, "Fitting the skeleton");
	skeleton = lrg_auto_rig_rig (work->auto_rig, model->mesh, error);
	if (skeleton == NULL)
	{
		json_array_unref (bones);
		return FALSE;
	}
	for (l = lrg_skeleton_get_bones (skeleton); l != NULL; l = l->next)
		json_array_add_string_element (bones, lrg_bone_get_name (l->data));
	json_object_set_array_member (result, "bones", bones);
	mesh = lrg_gltf_writer_add_mesh (writer, "body", model->mesh, NULL);
	for (i = 0; i < model->materials->len; i++)
		if (g_ptr_array_index (model->materials, i) != NULL)
			lrg_gltf_writer_set_material (writer, mesh, i, g_ptr_array_index (model->materials, i));
	for (i = 0; i < model->images->len; i++)
	{
		const ModelImage *image = g_ptr_array_index (model->images, i);

		lrg_gltf_writer_set_material_image (writer, image->material, image->slot, image->image);
	}
	lrg_gltf_writer_set_mesh_skeleton (writer, mesh, lrg_gltf_writer_add_skeleton (writer, skeleton));
	return lrg_gltf_writer_save (writer, work->output, error);
}

/* A texture for the mesh: its vertex colours or a procedural texture, then
 * the strokes. */
static gboolean
do_paint (Work         *work,
          EditorModel  *model,
          LrgEditorJob *job,
          JsonObject   *result,
          GError      **error)
{
	g_autoptr(LrgMeshPainter) painter = NULL;
	GrlImage                 *image;   /* the painter's */
	guint                     s;
	guint                     i;

	if (!lrg_mesh_data_has_attribute (model->mesh, LRG_MESH_ATTRIBUTE_UV) &&
	    !lrg_mesh_data_unwrap (model->mesh, NULL, LRG_MESH_ATTRIBUTE_UV, error))
		return FALSE;
	lrg_editor_job_report (job, 0.2, "Painting");
	painter = lrg_mesh_painter_new (model->mesh, (guint) work->width, (guint) work->height, error);
	if (painter == NULL)
		return FALSE;
	if (work->texture != NULL)
	{
		if (!lrg_procedural_texture_apply_to_mesh (work->texture, model->mesh, 0.5f, FALSE, error))
			return FALSE;
		/* the painter has a copy of the mesh: one with the colours */
		g_clear_object (&painter);
		painter = lrg_mesh_painter_new (model->mesh, (guint) work->width, (guint) work->height, error);
		if (painter == NULL)
			return FALSE;
	}
	if (work->texture != NULL || work->colors)
		lrg_mesh_painter_paint_vertex_colors (painter);
	for (s = 0; s < work->strokes->len; s++)
	{
		const Stroke *stroke = g_ptr_array_index (work->strokes, s);
		gfloat        radius;
		gfloat        strength;
		gfloat        linear[4];
		gfloat        c[4];

		g_object_get (stroke->settings, "radius", &radius, "strength", &strength, "color-r", &linear[0], "color-g",
		              &linear[1], "color-b", &linear[2], "color-a", &linear[3], NULL);
		lrg_mesh_data_color_to_srgb (linear, c);
		lrg_mesh_painter_set_brush_radius (painter, radius);
		lrg_mesh_painter_set_brush_color (painter, c[0], c[1], c[2], fabsf (strength) * c[3]);
		if (!lrg_mesh_painter_begin_stroke (painter))
			continue;
		for (i = 0; i < stroke->points->len; i++)
		{
			const gfloat *p = &((const gfloat *) (gpointer) stroke->points->data)[i * 4];
			gfloat        from[3] = { 0.0f, 0.0f, 0.0f };
			gfloat        way[3] = { 0.0f, 0.0f, 0.0f };
			guint         axis = (guint) MAX (stroke->view, 0) % 3;
			gfloat        sign = stroke->view >= 3 ? -1.0f : 1.0f;

			if (stroke->view < 0)
			{
				lrg_mesh_painter_stroke_to (painter, p, p[3]);
				continue;
			}
			from[axis == 0 ? 2 : 0] = axis == 0 ? -sign * p[0] : axis == 1 ? p[0] : sign * p[0];
			from[axis == 1 ? 2 : 1] = axis == 1 ? -sign * p[1] : p[1];
			from[axis] = sign * 1e4f;
			way[axis] = -sign;
			lrg_mesh_painter_stroke_ray (painter, from, way, p[3]);
		}
		lrg_mesh_painter_end_stroke (painter);
	}
	image = lrg_mesh_painter_get_image (painter);
	json_object_set_double_member (result, "coverage", lrg_mesh_painter_get_coverage (painter));
	{
		g_autoptr(LrgMaterial) material = model->materials->len > 0 && g_ptr_array_index (model->materials, 0) != NULL
		                                  ? g_object_ref (g_ptr_array_index (model->materials, 0)) : lrg_material_new ();

		/* the texture has the colours now */
		lrg_material_set_base_color (material, 1.0f, 1.0f, 1.0f, 1.0f);
		lrg_mesh_data_remove_attribute (model->mesh, LRG_MESH_ATTRIBUTE_COLOR);
		g_ptr_array_set_size (model->materials, 0);
		for (i = 0; i < lrg_mesh_data_get_n_material_slots (model->mesh); i++)
			g_ptr_array_add (model->materials, g_object_ref (material));
		g_ptr_array_set_size (model->images, 0);
		editor_model_add_image (model, material, LRG_MATERIAL_SLOT_ALBEDO, image);
	}
	return TRUE;
}

static gboolean
do_bake (Work         *work,
         EditorModel  *model,
         LrgEditorJob *job,
         JsonObject   *result,
         GError      **error)
{
	g_autoptr(EditorModel)  high = editor_model_load (work->other, error);
	g_autoptr(LrgMeshBaker) baker = NULL;
	JsonObject             *files = json_object_new ();
	guint                   map;

	if (high != NULL)
		baker = lrg_mesh_baker_new (model->mesh, high->mesh, error);
	if (baker == NULL)
	{
		json_object_unref (files);
		return FALSE;
	}
	lrg_mesh_baker_set_size (baker, (guint) work->width, (guint) work->height);
	lrg_mesh_baker_set_supersampling (baker, (guint) work->samples);
	if (work->distance > 0.0)
		lrg_mesh_baker_set_ray_distance (baker, (gfloat) work->distance);
	for (map = LRG_MESH_BAKE_NORMAL; map <= LRG_MESH_BAKE_HEIGHT; map++)
	{
		g_autoptr(GrlImage)  image = NULL;
		g_autofree gchar    *file = NULL;
		g_autofree gchar    *path = NULL;

		if (!(work->maps & (1u << map)))
			continue;
		lrg_editor_job_report (job, 0.1 + 0.8 * map / 5.0, sp_nick (LRG_TYPE_MESH_BAKE_MAP, (gint) map));
		image = lrg_mesh_baker_bake (baker, (LrgMeshBakeMap) map, error);
		if (image == NULL)
		{
			json_object_unref (files);
			return FALSE;
		}
		file = g_strdup_printf ("%s-%s.png", work->name, sp_nick (LRG_TYPE_MESH_BAKE_MAP, (gint) map));
		path = g_build_filename (work->output, file, NULL);
		if (!grl_image_export (image, path))
		{
			json_object_unref (files);
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Cannot write %s", path);
			return FALSE;
		}
		json_object_set_string_member (files, sp_nick (LRG_TYPE_MESH_BAKE_MAP, (gint) map), path);
	}
	json_object_set_object_member (result, "maps", files);
	json_object_set_double_member (result, "missed", lrg_mesh_baker_get_miss_ratio (baker));
	return TRUE;
}

static gboolean
work_run (LrgEditorJob  *job,
          GCancellable  *cancellable,
          gpointer       user_data,
          GError       **error)
{
	Work                   *work = user_data;
	g_autoptr(EditorModel)  model = NULL;
	g_autoptr(JsonObject)   result = json_object_new ();
	JsonObject             *mesh;
	gboolean                ok = TRUE;
	gboolean                save = work->kind != WORK_RIG && work->kind != WORK_BAKE;
	guint                   i;

	lrg_editor_job_report (job, 0.05, "Reading");
	model = editor_model_load (work->path, error);
	if (model == NULL)
		return FALSE;
	switch (work->kind)
	{
	case WORK_SCULPT:
	{
		g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (model->mesh, error);
		guint                    changed = 0;

		if (sculpt == NULL)
			return FALSE;
		lrg_mesh_sculpt_set_undo_limit (sculpt, 0);
		for (i = 0; i < work->strokes->len; i++)
		{
			lrg_editor_job_report (job, 0.1 + 0.8 * i / work->strokes->len, "Sculpting");
			if (g_cancellable_set_error_if_cancelled (cancellable, error))
				return FALSE;
			changed += apply_stroke (sculpt, g_ptr_array_index (work->strokes, i));
		}
		json_object_set_int_member (result, "strokes", changed);
		replace_mesh (model, lrg_mesh_data_copy (lrg_mesh_sculpt_get_mesh (sculpt)));
		break;
	}
	case WORK_BOOLEAN: ok = do_boolean (work, model, job, error); break;
	case WORK_REMESH:  ok = do_remesh (work, model, job, error); break;
	case WORK_RIG:     ok = do_rig (work, model, job, result, error); break;
	case WORK_PAINT:   ok = do_paint (work, model, job, result, error); break;
	case WORK_BAKE:    ok = do_bake (work, model, job, result, error); break;
	default:           break;
	}
	if (!ok || g_cancellable_set_error_if_cancelled (cancellable, error))
		return FALSE;
	lrg_editor_job_report (job, 0.95, "Writing");
	if (save && !editor_model_save (model, work->output, FALSE, error))
		return FALSE;
	mesh = editor_mesh_to_json (model->mesh);
	{
		g_autoptr(GList)  keys = json_object_get_members (mesh);
		GList            *l;

		for (l = keys; l != NULL; l = l->next)
			json_object_set_member (result, l->data, json_node_copy (json_object_get_member (mesh, l->data)));
	}
	json_object_unref (mesh);
	json_object_set_string_member (result, "output", work->output);
	lrg_editor_job_set_result (job, sp_node (g_steal_pointer (&result)));
	return TRUE;
}

static JsonNode *
work_start (LrgEditorServer  *server,
            Work             *work,
            const gchar      *method,
            const gchar      *what,
            GError          **error)
{
	g_autofree gchar  *name = g_path_get_basename (work->path);
	g_autofree gchar  *label = g_strdup_printf ("%s %s", what, name);
	g_autoptr(GError)  local = NULL;

	return editor_job_reply (lrg_editor_job_start (lrg_editor_server_get_editor (server), method, label, work_run,
	                                               work, work_free, &local), local, error);
}

/* The strokes of @params, which may be none when @optional. */
static gboolean
read_strokes (LrgEditorServer  *server,
              JsonObject       *params,
              gboolean          optional,
              Work             *work,
              GError          **error)
{
	JsonNode  *node = sp_has (params, "strokes") ? json_object_get_member (params, "strokes") : NULL;
	JsonArray *a = node != NULL && JSON_NODE_HOLDS_ARRAY (node) ? json_node_get_array (node) : NULL;
	guint      i;

	work->strokes = g_ptr_array_new_with_free_func (stroke_free);
	if (node == NULL && optional)
		return TRUE;
	if (a == NULL || json_array_get_length (a) == 0 || json_array_get_length (a) > MAX_STROKES)
		return sp_bad (error, "strokes", "an array of strokes: {brush, radius, strength, points, ...}");
	for (i = 0; i < json_array_get_length (a); i++)
	{
		JsonNode *e = json_array_get_element (a, i);
		Stroke   *stroke;

		if (!JSON_NODE_HOLDS_OBJECT (e))
			return sp_bad (error, "strokes", "an array of objects");
		stroke = read_stroke (server, json_node_get_object (e), NULL, error);
		if (stroke == NULL)
			return FALSE;
		g_ptr_array_add (work->strokes, stroke);
	}
	return TRUE;
}

static JsonNode *
m_mesh_sculpt (LrgEditorServer  *server,
               JsonObject       *params,
               gpointer          user_data,
               GError          **error)
{
	Work *work = g_new0 (Work, 1);

	work->kind = WORK_SCULPT;
	if (sp_in_file (server, params, "path", TRUE, &work->path, error) &&
	    sp_out_file (server, params, "output", TRUE, editor_model_exts, &work->output, error) &&
	    read_strokes (server, params, FALSE, work, error))
		return work_start (server, work, "mesh.sculpt", "Sculpt", error);
	work_free (work);
	return NULL;
}

static JsonNode *
m_mesh_boolean (LrgEditorServer  *server,
                JsonObject       *params,
                gpointer          user_data,
                GError          **error)
{
	Work     *work = g_new0 (Work, 1);
	gfloat    location[3] = { 0.0f, 0.0f, 0.0f };
	gfloat    rotation[3] = { 0.0f, 0.0f, 0.0f };
	gfloat    scale[3] = { 1.0f, 1.0f, 1.0f };
	gboolean  moved = FALSE;
	gboolean  turned = FALSE;
	gboolean  scaled = FALSE;

	work->kind = WORK_BOOLEAN;
	work->exact = TRUE;
	work->operation = LRG_MESH_BOOLEAN_UNION;
	if (!sp_in_file (server, params, "path", TRUE, &work->path, error) ||
	    !sp_in_file (server, params, "with", TRUE, &work->other, error) ||
	    !sp_out_file (server, params, "output", TRUE, editor_model_exts, &work->output, error) ||
	    !sp_enum (params, "operation", LRG_TYPE_MESH_BOOLEAN, &work->operation, error) ||
	    !sp_bool (params, "exact", &work->exact, error) ||
	    !sp_num (params, "cell_size", 0.0, 1e6, &work->cell, error) ||
	    !sp_num (params, "smooth", 0.0, 1e6, &work->smooth, error) ||
	    !sp_vec (params, "location", 3, location, &moved, error) ||
	    !sp_vec (params, "rotation", 3, rotation, &turned, error) ||
	    !sp_vec (params, "scale", 3, scale, &scaled, error))
	{
		work_free (work);
		return NULL;
	}
	if (work->smooth > 0.0 && work->exact)
	{
		sp_bad (error, "smooth", "used with exact=false");
		work_free (work);
		return NULL;
	}
	if (moved || turned || scaled)
	{
		gfloat euler[3];
		guint  k;

		for (k = 0; k < 3; k++)
			euler[k] = rotation[k] * (gfloat) G_PI / 180.0f;
		lrg_math3d_compose (location, euler, scale, work->matrix);
		work->has_matrix = TRUE;
	}
	return work_start (server, work, "mesh.boolean", "Combine", error);
}

static JsonNode *
m_mesh_remesh (LrgEditorServer  *server,
               JsonObject       *params,
               gpointer          user_data,
               GError          **error)
{
	Work        *work = g_new0 (Work, 1);
	const gchar *mode;

	work->kind = WORK_REMESH;
	work->crease = 40.0;
	work->iterations = 10;
	if (!sp_in_file (server, params, "path", TRUE, &work->path, error) ||
	    !sp_out_file (server, params, "output", TRUE, editor_model_exts, &work->output, error) ||
	    !sp_str (params, "mode", FALSE, &mode, error) ||
	    !sp_num (params, "size", 0.0, 1e6, &work->cell, error) ||
	    !sp_num (params, "crease_angle", 0.0, 180.0, &work->crease, error) ||
	    !sp_int (params, "iterations", 1, 100, &work->iterations, error) ||
	    !sp_bool (params, "sharp", &work->sharp, error))
	{
		work_free (work);
		return NULL;
	}
	if (mode != NULL && strcmp (mode, "even") != 0 && strcmp (mode, "voxel") != 0)
	{
		sp_bad (error, "mode", "even or voxel");
		work_free (work);
		return NULL;
	}
	work->voxel = g_strcmp0 (mode, "voxel") == 0;
	return work_start (server, work, "mesh.remesh", "Remesh", error);
}

static JsonNode *
m_mesh_rig (LrgEditorServer  *server,
            JsonObject       *params,
            gpointer          user_data,
            GError          **error)
{
	static const gchar *const exts[] = { ".glb", ".gltf", NULL };
	Work                     *work = g_new0 (Work, 1);
	gboolean                  symmetric = TRUE;
	gint                      resolution = 0;

	work->kind = WORK_RIG;
	work->rig = LRG_RIG_TEMPLATE_BIPED;
	if (!sp_in_file (server, params, "path", TRUE, &work->path, error) ||
	    !sp_out_file (server, params, "output", TRUE, exts, &work->output, error) ||
	    !sp_enum (params, "skeleton", LRG_TYPE_RIG_TEMPLATE, &work->rig, error) ||
	    !sp_bool (params, "symmetric", &symmetric, error) ||
	    !sp_int (params, "resolution", 16, 512, &resolution, error))
		goto fail;
	work->auto_rig = lrg_auto_rig_new ((LrgRigTemplate) work->rig);
	lrg_auto_rig_set_symmetric (work->auto_rig, symmetric);
	if (resolution > 0)
		lrg_auto_rig_set_resolution (work->auto_rig, (guint) resolution);
	if (sp_has (params, "markers"))
	{
		JsonNode         *n = json_object_get_member (params, "markers");
		JsonObject       *markers = JSON_NODE_HOLDS_OBJECT (n) ? json_node_get_object (n) : NULL;
		g_autoptr(GList)  names = markers != NULL ? json_object_get_members (markers) : NULL;
		GList            *l;

		if (markers == NULL)
		{
			sp_bad (error, "markers", "an object of [x, y, z] by name");
			goto fail;
		}
		for (l = names; l != NULL; l = l->next)
		{
			gfloat v[3];

			if (!sp_vec (markers, l->data, 3, v, NULL, error))
				goto fail;
			if (!lrg_auto_rig_set_marker (work->auto_rig, l->data, v[0], v[1], v[2]))
			{
				g_auto(GStrv)     known = lrg_auto_rig_list_markers (work->auto_rig);
				g_autofree gchar *list = g_strjoinv (", ", known);

				sp_bad (error, "markers", list);
				goto fail;
			}
		}
	}
	return work_start (server, work, "mesh.rig", "Rig", error);

fail:
	work_free (work);
	return NULL;
}

/* "size", or "width" and "height". */
static gboolean
read_size (JsonObject  *params,
           Work        *work,
           GError     **error)
{
	gint size = 1024;

	if (!sp_int (params, "size", 16, 8192, &size, error))
		return FALSE;
	work->width = work->height = size;
	return sp_int (params, "width", 16, 8192, &work->width, error) &&
	       sp_int (params, "height", 16, 8192, &work->height, error);
}

static JsonNode *
m_mesh_paint (LrgEditorServer  *server,
              JsonObject       *params,
              gpointer          user_data,
              GError          **error)
{
	static const gchar *const exts[] = { ".glb", ".gltf", NULL };
	Work                     *work = g_new0 (Work, 1);
	const gchar              *texture;

	work->kind = WORK_PAINT;
	work->colors = TRUE;
	if (!sp_in_file (server, params, "path", TRUE, &work->path, error) ||
	    !sp_out_file (server, params, "output", TRUE, exts, &work->output, error) ||
	    !sp_str (params, "texture", FALSE, &texture, error) || !sp_bool (params, "colors", &work->colors, error) ||
	    !read_size (params, work, error) || !read_strokes (server, params, TRUE, work, error))
		goto fail;
	if (texture != NULL)
	{
		g_autofree gchar *path = NULL;
		g_autoptr(GError) local = NULL;

		if (!sp_in_file (server, params, "texture", TRUE, &path, error))
			goto fail;
		work->texture = lrg_procedural_texture_new_from_file (path, &local);
		if (work->texture == NULL)
		{
			sp_fail (error, local);
			goto fail;
		}
	}
	return work_start (server, work, "mesh.paint", "Paint", error);

fail:
	work_free (work);
	return NULL;
}

static JsonNode *
m_mesh_bake (LrgEditorServer  *server,
             JsonObject       *params,
             gpointer          user_data,
             GError          **error)
{
	Work        *work = g_new0 (Work, 1);
	const gchar *output;
	const gchar *name;

	work->kind = WORK_BAKE;
	work->samples = 2;
	if (!sp_in_file (server, params, "path", TRUE, &work->path, error) ||
	    !sp_in_file (server, params, "from", TRUE, &work->other, error) ||
	    !sp_str (params, "output", TRUE, &output, error) || !sp_str (params, "name", FALSE, &name, error) ||
	    !read_size (params, work, error) || !sp_num (params, "distance", 0.0, 1e6, &work->distance, error) ||
	    !sp_int (params, "samples", 1, 4, &work->samples, error))
		goto fail;
	if (sp_has (params, "maps"))
	{
		JsonNode  *n = json_object_get_member (params, "maps");
		JsonArray *a = JSON_NODE_HOLDS_ARRAY (n) ? json_node_get_array (n) : NULL;
		guint      i;

		for (i = 0; a != NULL && i < json_array_get_length (a); i++)
		{
			g_autoptr(JsonObject) one = json_object_new ();
			gint                  map = 0;

			json_object_set_member (one, "maps", json_node_copy (json_array_get_element (a, i)));
			if (!sp_enum (one, "maps", LRG_TYPE_MESH_BAKE_MAP, &map, error))
				goto fail;
			work->maps |= 1u << map;
		}
		if (work->maps == 0)
		{
			sp_bad (error, "maps", "an array of normal, occlusion, color, curvature and height");
			goto fail;
		}
	}
	else
		work->maps = (1u << LRG_MESH_BAKE_NORMAL) | (1u << LRG_MESH_BAKE_OCCLUSION);
	work->output = sp_resolve (server, output);
	if (g_mkdir_with_parents (work->output, 0755) != 0)
	{
		sp_bad (error, "output", "a folder that can be made");
		goto fail;
	}
	if (name != NULL)
		work->name = g_path_get_basename (name);
	else
	{
		work->name = g_path_get_basename (work->path);
		if (strrchr (work->name, '.') != NULL)
			*strrchr (work->name, '.') = '\0';
	}
	return work_start (server, work, "mesh.bake", "Bake maps of", error);

fail:
	work_free (work);
	return NULL;
}

/* ==========================================================================
 * Registration
 * ========================================================================== */

void
editor_server_register_sculpt (LrgEditorServer *self)
{
	static const struct
	{
		const gchar           *name;
		LrgEditorServerMethod  func;
	} table[] = {
		{ "sculpt.open", m_sculpt_open },
		{ "sculpt.brush", m_sculpt_brush },
		{ "sculpt.stroke", m_sculpt_stroke },
		{ "sculpt.mask", m_sculpt_mask },
		{ "sculpt.refine", m_sculpt_refine },
		{ "sculpt.save", m_sculpt_save },
		{ "mesh.sculpt", m_mesh_sculpt },
		{ "mesh.boolean", m_mesh_boolean },
		{ "mesh.remesh", m_mesh_remesh },
		{ "mesh.rig", m_mesh_rig },
		{ "mesh.paint", m_mesh_paint },
		{ "mesh.bake", m_mesh_bake },
	};
	gsize i;

	for (i = 0; i < G_N_ELEMENTS (table); i++)
		lrg_editor_server_register_method (self, table[i].name, table[i].func, NULL, NULL);
}
