/* lrg-editor-destruction.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorDestruction: the editor's destruction sandbox.
 *
 * The preview never touches the level: it reads the node's
 * destructible-mesh3d component description and its world matrix, and
 * builds the same fracture the component builds at play time (a box of
 * the cube's scaled size, the material's pattern and grain, the
 * component's chunk count, seed and hierarchy, or its fracture-path),
 * placed by the node's rotation and position, on a ground plane under
 * its lowest point. Edits the tools make (anchors, the baked file) go
 * to the component through LrgEditor, so they are undoable.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-editor-destruction.h"
#include "lrg-editor.h"
#include "../level/lrg-node.h"
#include "../level/lrg-node-visual.h"
#include "../level/lrg-component-desc.h"
#include "../physics/lrg-fracture.h"
#include "../physics/lrg-dynamics.h"
#include "../destruction/lrg-destruction-material.h"
#include "../destruction/lrg-stress-solver.h"

#define COMPONENT_TYPE "destructible-mesh3d"
#define STEP           (1.0 / 60.0)

struct _LrgEditorDestruction
{
	GObject              parent_instance;

	LrgEditor           *editor;      /* weak: the editor owns us */
	gchar               *guid;
	LrgDestructionWorld *world;
	LrgDynamicsWorld    *dynamics;
	LrgDestructibleMesh *mesh;
	LrgFracture         *fracture;
	gfloat               rigid[16];
	gchar               *project_dir;  /* resolves relative fracture paths */
	gboolean             stale;        /* the level changed under the preview */
	gint64               stale_since;  /* monotonic µs */
	gboolean             playing;
	gdouble              exploded;
	gboolean             stress;
	guint64              revision;
};

G_DEFINE_FINAL_TYPE (LrgEditorDestruction, lrg_editor_destruction, G_TYPE_OBJECT)

static void
clear_preview (LrgEditorDestruction *self)
{
	if (self->mesh != NULL)
		lrg_destructible_mesh_release_gpu (self->mesh);
	g_clear_object (&self->mesh);
	g_clear_object (&self->world);
	g_clear_object (&self->dynamics);
	g_clear_object (&self->fracture);
	g_clear_pointer (&self->guid, g_free);
	self->playing = FALSE;
}

static void
lrg_editor_destruction_dispose (GObject *object)
{
	LrgEditorDestruction *self = LRG_EDITOR_DESTRUCTION (object);

	clear_preview (self);
	g_clear_pointer (&self->project_dir, g_free);
	G_OBJECT_CLASS (lrg_editor_destruction_parent_class)->dispose (object);
}

static LrgNode *preview_node (LrgEditorDestruction *self);

/* the level changed: a preview whose node or component went away ends at
 * once; any other change marks it stale (lrg_editor_destruction_refresh()
 * rebuilds it) */
static void
on_editor_changed (LrgEditor *editor,
                   gpointer   user_data)
{
	LrgEditorDestruction *self = user_data;
	LrgNode              *node;

	if (self->mesh == NULL)
		return;
	node = preview_node (self);
	if (node == NULL || lrg_editor_destruction_node_component (editor, node) < 0)
	{
		lrg_editor_destruction_stop (self);
		return;
	}
	if (!self->stale)
		self->stale_since = g_get_monotonic_time ();
	self->stale = TRUE;
}

/* a new or opened level: the preview belonged to the old one */
static void
on_level_replaced (LrgEditor *editor,
                   LrgLevel  *level,
                   gpointer   user_data)
{
	LrgEditorDestruction *self = user_data;

	if (self->mesh != NULL)
		lrg_editor_destruction_stop (self);
}

static void
lrg_editor_destruction_class_init (LrgEditorDestructionClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_destruction_dispose;
}

static void
lrg_editor_destruction_init (LrgEditorDestruction *self)
{
}

LrgEditorDestruction *
lrg_editor_destruction_get (LrgEditor *editor)
{
	LrgEditorDestruction *self;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);
	self = g_object_get_data (G_OBJECT (editor), "lrg-editor-destruction");
	if (self == NULL)
	{
		self = g_object_new (LRG_TYPE_EDITOR_DESTRUCTION, NULL);
		self->editor = editor;
		/* the editor outlives us (we are its object data) and drops
		 * these handlers in its dispose */
		g_signal_connect (editor, "changed", G_CALLBACK (on_editor_changed), self);
		g_signal_connect (editor, "level-replaced", G_CALLBACK (on_level_replaced), self);
		g_object_set_data_full (G_OBJECT (editor), "lrg-editor-destruction", self, g_object_unref);
	}
	return self;
}

/* ==========================================================================
 * The node's component
 * ========================================================================== */

gint
lrg_editor_destruction_node_component (LrgEditor *editor,
                                       LrgNode   *node)
{
	GPtrArray *list;
	guint      i;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), -1);
	g_return_val_if_fail (LRG_IS_NODE (node), -1);
	list = lrg_node_get_components (node);
	for (i = 0; list != NULL && i < list->len; i++)
		if (g_strcmp0 (lrg_component_desc_get_type_name (g_ptr_array_index (list, i)), COMPONENT_TYPE) == 0)
			return (gint) i;
	return -1;
}

gint
lrg_editor_destruction_make_destructible (LrgEditor   *editor,
                                          LrgNode     *node,
                                          const gchar *material)
{
	g_autoptr(LrgComponentDesc) desc = NULL;
	gint                        index;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), -1);
	g_return_val_if_fail (LRG_IS_NODE (node), -1);
	index = lrg_editor_destruction_node_component (editor, node);
	if (index >= 0)
		return index;
	desc = lrg_component_desc_new (COMPONENT_TYPE);
	lrg_component_desc_set_string (desc, "material", material != NULL ? material : "concrete");
	lrg_component_desc_set_int (desc, "chunk-count", 24);
	lrg_editor_add_component (editor, node, desc);
	return lrg_editor_destruction_node_component (editor, node);
}

/* desc_string / desc_number:
 * A component value as text or a number, whatever type YAML gave it. */
static gchar *
desc_string (LrgComponentDesc *desc,
             const gchar      *key)
{
	const GValue *v = lrg_component_desc_get_value (desc, key);
	GValue        s = G_VALUE_INIT;
	gchar        *out = NULL;

	if (v == NULL)
		return NULL;
	if (G_VALUE_HOLDS_STRING (v))
		return g_value_dup_string (v);
	g_value_init (&s, G_TYPE_STRING);
	if (g_value_transform (v, &s))
		out = g_value_dup_string (&s);
	g_value_unset (&s);
	return out;
}

static gdouble
desc_number (LrgComponentDesc *desc,
             const gchar      *key,
             gdouble           fallback)
{
	g_autofree gchar *s = desc_string (desc, key);
	gchar            *end = NULL;
	gdouble           d;

	if (s == NULL)
		return fallback;
	d = g_ascii_strtod (s, &end);
	return (end != s && isfinite (d)) ? d : fallback;
}

/* parse_anchors:
 * "x0 y0 z0 x1 y1 z1; ..." (node frame, metres) into boxes of 6. */
static GArray *
parse_anchors (const gchar *text)
{
	GArray       *boxes = g_array_new (FALSE, FALSE, sizeof (gdouble));
	g_auto(GStrv) parts = NULL;
	guint         i;

	if (text == NULL)
		return boxes;
	parts = g_strsplit (text, ";", -1);
	for (i = 0; parts[i] != NULL; i++)
	{
		gdouble v[6];
		gchar  *p = parts[i];
		guint   k;

		for (k = 0; k < 6; k++)
		{
			gchar *end = NULL;

			v[k] = g_ascii_strtod (p, &end);
			if (end == p || !isfinite (v[k]))
				break;
			p = end;
		}
		if (k == 6)
			g_array_append_vals (boxes, v, 6);
	}
	return boxes;
}

/* ==========================================================================
 * Preview
 * ========================================================================== */

static LrgNode *
preview_node (LrgEditorDestruction *self)
{
	return self->guid != NULL ? lrg_editor_find_node (self->editor, self->guid) : NULL;
}

gboolean
lrg_editor_destruction_preview (LrgEditorDestruction  *self,
                                const gchar           *node_ref,
                                GError               **error)
{
	LrgNode                          *node;
	LrgComponentDesc                 *desc;
	g_autoptr(LrgDestructionMaterial) material = NULL;
	g_autoptr(LrgFracture)            f = NULL;
	g_autoptr(LrgDestructibleMesh)    mesh = NULL;
	g_autoptr(LrgDestructionWorld)    world = NULL;
	g_autoptr(LrgDynamicsWorld)       dynamics = NULL;
	g_autofree gchar                 *mat_name = NULL;
	g_autofree gchar                 *pattern = NULL;
	g_autofree gchar                 *path = NULL;
	g_autofree gchar                 *anchors_text = NULL;
	g_autoptr(GArray)                 anchors = NULL;
	gfloat                            m[16];
	gfloat                            scale[3];
	gfloat                            half[3];
	gfloat                            grain[3];
	gdouble                           g[3];
	gfloat                            up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat                            lowest = G_MAXFLOAT;
	guint                             ground = 0;
	LrgNodeVisual                    *visual;
	gboolean                          has_file;
	gint                              index;
	guint                             k;
	guint                             i;

	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), FALSE);
	g_return_val_if_fail (node_ref != NULL, FALSE);

	node = lrg_editor_find_node (self->editor, node_ref);
	if (node == NULL)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT, "No node '%s'", node_ref);
		return FALSE;
	}
	index = lrg_editor_destruction_node_component (self->editor, node);
	if (index < 0)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		             "Node '%s' has no " COMPONENT_TYPE " component", lrg_node_get_name (node));
		return FALSE;
	}
	desc = g_ptr_array_index (lrg_node_get_components (node), index);
	path = desc_string (desc, "fracture-path");
	if (path != NULL && *path != '\0' && !g_path_is_absolute (path) && self->project_dir != NULL)
	{
		gchar *full = g_build_filename (self->project_dir, path, NULL);

		g_free (path);
		path = full;
	}
	has_file = path != NULL && *path != '\0' && g_file_test (path, G_FILE_TEST_EXISTS);
	/* without a baked file the game fractures the node's cube; anything
	 * else has nothing to fracture (as the component refuses it) */
	visual = lrg_node_get_visual (node);
	if (!has_file &&
	    (visual == NULL || lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_PRIMITIVE ||
	     lrg_node_visual_get_primitive (visual) != LRG_PRIMITIVE_CUBE))
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		             "Node '%s' is not a cube and has no baked fracture", lrg_node_get_name (node));
		return FALSE;
	}
	mat_name = desc_string (desc, "material");
	material = lrg_destruction_material_new_preset (mat_name != NULL ? mat_name : "concrete", error);
	if (material == NULL)
		return FALSE;

	/* the node's placement: rotation and position; its scale sizes the
	 * cube (a unit cube scaled, as the mesh renderer draws it) */
	lrg_node_get_world_matrix (node, m);
	for (k = 0; k < 3; k++)
	{
		scale[k] = sqrtf (m[4 * k] * m[4 * k] + m[4 * k + 1] * m[4 * k + 1] + m[4 * k + 2] * m[4 * k + 2]);
		if (!(scale[k] > 1e-6f))
		{
			g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
			                     "The node's scale is zero");
			return FALSE;
		}
		half[k] = 0.5f * scale[k];
	}
	memcpy (self->rigid, m, sizeof (m));
	for (k = 0; k < 3; k++)
	{
		self->rigid[4 * k] /= scale[k];
		self->rigid[4 * k + 1] /= scale[k];
		self->rigid[4 * k + 2] /= scale[k];
	}

	/* the fracture, as the component builds it (its defaults and
	 * ranges: chunk-count 16 in 1 .. LRG_FRACTURE_MAX_CHUNKS) */
	pattern = desc_string (desc, "pattern");
	f = lrg_fracture_new ();
	lrg_destruction_material_get_grain_axis (material, g);
	for (k = 0; k < 3; k++)
		grain[k] = (gfloat) g[k];
	lrg_fracture_set_grain_axis (f, grain);
	g_object_set (f, "chunk-count", (guint) CLAMP (desc_number (desc, "chunk-count", 16.0), 1.0,
	                                               (gdouble) LRG_FRACTURE_MAX_CHUNKS), "seed",
	              (guint) CLAMP (desc_number (desc, "seed", 1.0), 0.0, (gdouble) G_MAXUINT), "seed-mode", LRG_FRACTURE_SEED_GRID,
	              "grid-jitter", 0.35f, "pattern", lrg_destruction_material_get_pattern (material), "density",
	              (gfloat) lrg_destruction_material_get_density (material), NULL);
	if (pattern != NULL)
	{
		GEnumClass *klass = g_type_class_ref (LRG_TYPE_FRACTURE_PATTERN);
		GEnumValue *ev = g_enum_get_value_by_nick (klass, pattern);

		if (ev == NULL)
			ev = g_enum_get_value_by_name (klass, pattern);
		if (ev != NULL)
			g_object_set (f, "pattern", ev->value, NULL);
		g_type_class_unref (klass);
	}
	if (!lrg_fracture_set_box (f, half, error))
		return FALSE;
	if (has_file)
	{
		/* the baked file, as the game loads it: as it is, never rebuilt
		 * or rewritten here */
		g_clear_object (&f);
		f = lrg_fracture_new_from_file (path, error);
		if (f == NULL)
			return FALSE;
	}
	else if (!lrg_fracture_build (f, error))
		return FALSE;
	if (!has_file && desc_number (desc, "hierarchy-depth", 0.0) >= 1.0 &&
	    !lrg_fracture_build_hierarchy (f, (guint) desc_number (desc, "hierarchy-depth", 0.0), error))
		return FALSE;

	mesh = lrg_destructible_mesh_new ("editor-preview");
	g_object_set (mesh, "strength-scale", CLAMP (desc_number (desc, "strength-scale", 1.0), 1.0e-9, 1.0e9), NULL);
	if (lrg_destructible_mesh_add_part (mesh, f, material, self->rigid, error) == LRG_STRESS_SOLVER_NONE)
		return FALSE;
	/* anchors: boxes in the node's frame, as world boxes round them */
	anchors_text = desc_string (desc, "anchors");
	anchors = parse_anchors (anchors_text);
	if (anchors->len > 0)
		lrg_destructible_mesh_clear_anchors (mesh);
	for (i = 0; i + 6 <= anchors->len; i += 6)
	{
		const gdouble *b = &g_array_index (anchors, gdouble, i);
		gdouble        lo[3] = { G_MAXDOUBLE, G_MAXDOUBLE, G_MAXDOUBLE };
		gdouble        hi[3] = { -G_MAXDOUBLE, -G_MAXDOUBLE, -G_MAXDOUBLE };
		guint          c;

		for (c = 0; c < 8; c++)
		{
			gdouble p[3] = { (c & 1) ? b[3] : b[0], (c & 2) ? b[4] : b[1], (c & 4) ? b[5] : b[2] };

			for (k = 0; k < 3; k++)
			{
				gdouble w = self->rigid[k] * p[0] + self->rigid[4 + k] * p[1] + self->rigid[8 + k] * p[2] +
				            self->rigid[12 + k];

				lo[k] = MIN (lo[k], w);
				hi[k] = MAX (hi[k], w);
			}
		}
		lrg_destructible_mesh_add_anchor_box (mesh, lo, hi);
	}

	/* the ground: a plane under the box's lowest corner */
	for (i = 0; i < 8; i++)
	{
		gfloat p[3] = { (i & 1) ? half[0] : -half[0], (i & 2) ? half[1] : -half[1], (i & 4) ? half[2] : -half[2] };
		gfloat y = self->rigid[1] * p[0] + self->rigid[5] * p[1] + self->rigid[9] * p[2] + self->rigid[13];

		lowest = MIN (lowest, y);
	}
	dynamics = lrg_dynamics_world_new ();
	if (!lrg_dynamics_world_add_plane (dynamics, up, lowest, &ground, error))
		return FALSE;
	world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (world, dynamics);
	if (!lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (mesh), error))
		return FALSE;

	clear_preview (self);
	self->guid = g_strdup (lrg_node_get_guid (node));
	self->fracture = g_steal_pointer (&f);
	self->mesh = g_steal_pointer (&mesh);
	self->world = g_steal_pointer (&world);
	self->dynamics = g_steal_pointer (&dynamics);
	self->stale = FALSE;
	self->revision++;
	return TRUE;
}

gboolean
lrg_editor_destruction_refresh (LrgEditorDestruction *self,
                                gdouble               settle)
{
	g_autofree gchar *guid = NULL;
	g_autoptr(GError) error = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), FALSE);
	if (self->mesh == NULL || !self->stale ||
	    (gdouble) (g_get_monotonic_time () - self->stale_since) < settle * G_USEC_PER_SEC)
		return FALSE;
	guid = g_strdup (self->guid);
	if (!lrg_editor_destruction_preview (self, guid, &error))
	{
		/* the node cannot be previewed any more (made a sphere, ...) */
		lrg_editor_destruction_stop (self);
		return FALSE;
	}
	return TRUE;
}

void
lrg_editor_destruction_set_project_dir (LrgEditorDestruction *self,
                                        const gchar          *dir)
{
	g_return_if_fail (LRG_IS_EDITOR_DESTRUCTION (self));
	if (g_strcmp0 (dir, self->project_dir) == 0)
		return;
	g_free (self->project_dir);
	self->project_dir = g_strdup (dir);
}

const gchar *
lrg_editor_destruction_get_project_dir (LrgEditorDestruction *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), NULL);
	return self->project_dir;
}

void
lrg_editor_destruction_stop (LrgEditorDestruction *self)
{
	g_return_if_fail (LRG_IS_EDITOR_DESTRUCTION (self));
	self->revision++;
	clear_preview (self);
}

gboolean
lrg_editor_destruction_is_active (LrgEditorDestruction *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), FALSE);
	return self->mesh != NULL;
}

const gchar *
lrg_editor_destruction_get_node_guid (LrgEditorDestruction *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), NULL);
	return self->guid;
}

LrgDestructibleMesh *
lrg_editor_destruction_get_mesh (LrgEditorDestruction *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), NULL);
	return self->mesh;
}

LrgDestructionWorld *
lrg_editor_destruction_get_world (LrgEditorDestruction *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), NULL);
	return self->world;
}

static gboolean
need_preview (LrgEditorDestruction  *self,
              GError               **error)
{
	if (self->mesh != NULL)
		return TRUE;
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
	                     "No destruction preview (destruction.preview first)");
	return FALSE;
}

guint
lrg_editor_destruction_detonate (LrgEditorDestruction  *self,
                                 const gchar           *kind,
                                 const gdouble         *position,
                                 const gdouble         *direction,
                                 gdouble                radius,
                                 gdouble                energy,
                                 GError               **error)
{
	g_autoptr(LrgDamageEvent) e = NULL;
	const gdouble             down[3] = { 0.0, -1.0, 0.0 };
	const gdouble            *dir = direction != NULL ? direction : down;

	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), 0);
	g_return_val_if_fail (position != NULL, 0);
	if (!need_preview (self, error))
		return 0;
	if (!(radius > 0.0) || !(energy > 0.0) || !isfinite (radius) || !isfinite (energy))
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "radius and energy must be positive");
		return 0;
	}
	if (kind == NULL || g_strcmp0 (kind, "explosion") == 0)
		e = lrg_damage_event_new_explosion (position, radius, energy);
	else if (g_strcmp0 (kind, "impact") == 0)
		/* a 10 m/s hit carrying the energy: impulse = 2 E / v */
		e = lrg_damage_event_new_impact (position, dir, 2.0 * energy / 10.0, 10.0, radius);
	else if (g_strcmp0 (kind, "slice") == 0)
		e = lrg_damage_event_new_slice (position, dir, radius, energy);
	else
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		             "Unknown event kind '%s' (explosion, impact, slice)", kind);
		return 0;
	}
	if (e == NULL)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "The event is not valid (direction must not be zero)");
		return 0;
	}
	self->revision++;
	return lrg_destruction_world_apply_damage (self->world, e, error);
}

void
lrg_editor_destruction_step (LrgEditorDestruction *self,
                             guint                 steps)
{
	guint i;

	g_return_if_fail (LRG_IS_EDITOR_DESTRUCTION (self));
	self->revision++;
	if (self->mesh == NULL)
		return;
	for (i = 0; i < steps; i++)
	{
		lrg_dynamics_world_step (self->dynamics, (gfloat) STEP, NULL, NULL);
		lrg_destruction_world_step (self->world, STEP);
	}
}

void
lrg_editor_destruction_restore (LrgEditorDestruction *self)
{
	g_return_if_fail (LRG_IS_EDITOR_DESTRUCTION (self));
	self->revision++;
	if (self->world != NULL)
		lrg_destruction_world_restore_all (self->world);
}

void
lrg_editor_destruction_set_playing (LrgEditorDestruction *self,
                                    gboolean              playing)
{
	g_return_if_fail (LRG_IS_EDITOR_DESTRUCTION (self));
	self->revision++;
	self->playing = playing && self->mesh != NULL;
}

gboolean
lrg_editor_destruction_get_playing (LrgEditorDestruction *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), FALSE);
	return self->playing;
}

void
lrg_editor_destruction_set_exploded (LrgEditorDestruction *self,
                                     gdouble               amount)
{
	g_return_if_fail (LRG_IS_EDITOR_DESTRUCTION (self));
	self->revision++;
	self->exploded = isfinite (amount) ? CLAMP (amount, 0.0, 1.0) : 0.0;
}

gdouble
lrg_editor_destruction_get_exploded (LrgEditorDestruction *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), 0.0);
	return self->exploded;
}

void
lrg_editor_destruction_set_stress_overlay (LrgEditorDestruction *self,
                                           gboolean              show)
{
	g_return_if_fail (LRG_IS_EDITOR_DESTRUCTION (self));
	self->revision++;
	self->stress = show;
}

gboolean
lrg_editor_destruction_get_stress_overlay (LrgEditorDestruction *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), FALSE);
	return self->stress;
}

/* ==========================================================================
 * Edits through the component (undoable), then a fresh preview
 * ========================================================================== */

static gboolean
set_component_string (LrgEditorDestruction  *self,
                      const gchar           *key,
                      const gchar           *value,
                      GError               **error)
{
	LrgNode *node = preview_node (self);
	gint     index;
	GValue   v = G_VALUE_INIT;
	gboolean ok;

	if (!need_preview (self, error))
		return FALSE;
	index = node != NULL ? lrg_editor_destruction_node_component (self->editor, node) : -1;
	if (index < 0)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "The previewed node or its component is gone");
		return FALSE;
	}
	if (value != NULL)
	{
		g_value_init (&v, G_TYPE_STRING);
		g_value_set_string (&v, value);
	}
	ok = lrg_editor_set_component_value (self->editor, node, (guint) index, key, value != NULL ? &v : NULL, FALSE);
	if (value != NULL)
		g_value_unset (&v);
	if (!ok)
	{
		/* FALSE is also "already so": only a value that did not land
		 * is an error */
		g_autofree gchar *now = desc_string (g_ptr_array_index (lrg_node_get_components (node), (guint) index), key);

		if (g_strcmp0 (now != NULL && *now != '\0' ? now : NULL, value != NULL && *value != '\0' ? value : NULL) != 0)
		{
			g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
			             "Could not set the component's %s", key);
			return FALSE;
		}
	}
	return lrg_editor_destruction_preview (self, lrg_node_get_guid (node), error);
}

gboolean
lrg_editor_destruction_add_anchor (LrgEditorDestruction  *self,
                                   const gdouble         *min,
                                   const gdouble         *max,
                                   GError               **error)
{
	LrgNode          *node;
	g_autofree gchar *old = NULL;
	g_autofree gchar *add = NULL;
	g_autofree gchar *text = NULL;
	gchar             b[6][G_ASCII_DTOSTR_BUF_SIZE];
	guint             k;

	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), FALSE);
	g_return_val_if_fail (min != NULL && max != NULL, FALSE);
	if (!need_preview (self, error))
		return FALSE;
	for (k = 0; k < 3; k++)
		if (!isfinite (min[k]) || !isfinite (max[k]) || max[k] < min[k])
		{
			g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
			                     "An anchor box needs finite min <= max");
			return FALSE;
		}
	node = preview_node (self);
	if (node != NULL && lrg_editor_destruction_node_component (self->editor, node) >= 0)
		old = desc_string (g_ptr_array_index (lrg_node_get_components (node),
		                                      lrg_editor_destruction_node_component (self->editor, node)),
		                   "anchors");
	for (k = 0; k < 3; k++)
	{
		g_ascii_dtostr (b[k], sizeof b[k], min[k]);
		g_ascii_dtostr (b[k + 3], sizeof b[k + 3], max[k]);
	}
	add = g_strdup_printf ("%s %s %s %s %s %s", b[0], b[1], b[2], b[3], b[4], b[5]);
	text = (old != NULL && *old != '\0') ? g_strconcat (old, "; ", add, NULL) : g_strdup (add);
	return set_component_string (self, "anchors", text, error);
}

gboolean
lrg_editor_destruction_clear_anchors (LrgEditorDestruction  *self,
                                      GError               **error)
{
	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), FALSE);
	return set_component_string (self, "anchors", NULL, error);
}

gboolean
lrg_editor_destruction_bake (LrgEditorDestruction  *self,
                             const gchar           *path,
                             const gchar           *project_path,
                             GError               **error)
{
	g_autofree gchar *dir = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	if (!need_preview (self, error))
		return FALSE;
	dir = g_path_get_dirname (path);
	if (g_mkdir_with_parents (dir, 0755) != 0)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Cannot create %s", dir);
		return FALSE;
	}
	if (!lrg_fracture_save_to_file (self->fracture, path, error))
		return FALSE;
	return set_component_string (self, "fracture-path", project_path != NULL ? project_path : path, error);
}

guint64
lrg_editor_destruction_get_revision (LrgEditorDestruction *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), 0);
	return self->revision;
}

gboolean
lrg_editor_destruction_pick (LrgEditorDestruction *self,
                             const gfloat         *origin,
                             const gfloat         *direction,
                             gdouble              *out)
{
	gdouble best = G_MAXDOUBLE;
	gdouble len;
	gdouble d[3];
	guint   n;
	guint   i;
	guint   k;

	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION (self), FALSE);
	g_return_val_if_fail (origin != NULL && direction != NULL && out != NULL, FALSE);
	if (self->mesh == NULL)
		return FALSE;
	len = sqrt ((gdouble) direction[0] * direction[0] + (gdouble) direction[1] * direction[1] +
	            (gdouble) direction[2] * direction[2]);
	if (!(len > 1e-12))
		return FALSE;
	for (k = 0; k < 3; k++)
		d[k] = direction[k] / len;
	n = lrg_destructible_mesh_get_chunk_count (self->mesh);
	for (i = 0; i < n; i++)
	{
		const LrgFractureChunk *chunk = lrg_destructible_mesh_get_chunk (self->mesh, i, NULL);
		gfloat                  mm[16];
		gfloat                  lo[3];
		gfloat                  hi[3];
		gdouble                 r2 = 0.0;
		gdouble                 oc[3];
		gdouble                 b;
		gdouble                 c;
		gdouble                 disc;
		gdouble                 t;

		if (chunk == NULL || lrg_destructible_mesh_get_chunk_state (self->mesh, i) != LRG_DESTRUCTION_CHUNK_ATTACHED ||
		    !lrg_destructible_mesh_get_chunk_matrix (self->mesh, i, mm))
			continue;
		lrg_fracture_chunk_get_bounds (chunk, lo, hi);
		for (k = 0; k < 3; k++)
		{
			r2 += 0.25 * (hi[k] - lo[k]) * (hi[k] - lo[k]);
			oc[k] = origin[k] - mm[12 + k];
		}
		b = oc[0] * d[0] + oc[1] * d[1] + oc[2] * d[2];
		c = oc[0] * oc[0] + oc[1] * oc[1] + oc[2] * oc[2] - r2;
		disc = b * b - c;
		if (disc < 0.0)
			continue;
		t = -b - sqrt (disc);
		if (t < 0.0)
			t = -b + sqrt (disc);
		if (t >= 0.0 && t < best)
			best = t;
	}
	if (best == G_MAXDOUBLE)
		return FALSE;
	for (k = 0; k < 3; k++)
		out[k] = origin[k] + d[k] * best;
	return TRUE;
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

void
lrg_editor_destruction_draw (LrgEditorDestruction *self)
{
	guint  n;
	guint  i;
	gfloat centre[3] = { 0.0f, 0.0f, 0.0f };
	guint  counted = 0;

	g_return_if_fail (LRG_IS_EDITOR_DESTRUCTION (self));
	if (self->mesh == NULL || !IsWindowReady ())
		return;
	n = lrg_destructible_mesh_get_chunk_count (self->mesh);

	/* assembled: the mesh draws itself */
	if (self->exploded <= 0.0)
		lrg_destructible_mesh_draw (self->mesh);
	else
	{
		/* exploded: each chunk's triangles pushed away from the middle */
		for (i = 0; i < n; i++)
		{
			gfloat mm[16];

			if (lrg_destructible_mesh_get_chunk_state (self->mesh, i) == LRG_DESTRUCTION_CHUNK_GONE ||
			    !lrg_destructible_mesh_get_chunk_matrix (self->mesh, i, mm))
				continue;
			centre[0] += mm[12];
			centre[1] += mm[13];
			centre[2] += mm[14];
			counted++;
		}
		if (counted > 0)
		{
			centre[0] /= counted;
			centre[1] /= counted;
			centre[2] /= counted;
		}
		rlDrawRenderBatchActive ();
		rlBegin (RL_TRIANGLES);
		for (i = 0; i < n; i++)
		{
			const LrgFractureChunk *chunk = lrg_destructible_mesh_get_chunk (self->mesh, i, NULL);
			const gfloat           *pos;
			const guint32          *idx;
			guint                   nf;
			guint                   ni;
			gfloat                  mm[16];
			gfloat                  com[3];
			gfloat                  push[3];
			guint                   t;
			guint8                  shade = (guint8) (150 + (i * 37) % 90);

			if (chunk == NULL || lrg_destructible_mesh_get_chunk_state (self->mesh, i) == LRG_DESTRUCTION_CHUNK_GONE ||
			    !lrg_destructible_mesh_get_chunk_matrix (self->mesh, i, mm))
				continue;
			pos = lrg_fracture_chunk_get_positions (chunk, &nf);
			idx = lrg_fracture_chunk_get_indices (chunk, &ni);
			lrg_fracture_chunk_get_center_of_mass (chunk, com);
			push[0] = (mm[12] - centre[0]) * (gfloat) self->exploded;
			push[1] = (mm[13] - centre[1]) * (gfloat) self->exploded;
			push[2] = (mm[14] - centre[2]) * (gfloat) self->exploded;
			rlColor4ub (shade, (guint8) (shade * 0.85f), (guint8) (shade * 0.75f), 255);
			for (t = 0; t < ni; t++)
			{
				const gfloat *p = pos + 3 * idx[t];
				gfloat        l[3] = { p[0] - com[0], p[1] - com[1], p[2] - com[2] };

				rlVertex3f (mm[0] * l[0] + mm[4] * l[1] + mm[8] * l[2] + mm[12] + push[0],
				            mm[1] * l[0] + mm[5] * l[1] + mm[9] * l[2] + mm[13] + push[1],
				            mm[2] * l[0] + mm[6] * l[1] + mm[10] * l[2] + mm[14] + push[2]);
			}
		}
		rlEnd ();
		rlDrawRenderBatchActive ();
	}

	/* the stress overlay: bonds from green (idle) to red (breaking) */
	if (self->stress)
	{
		LrgStressSolver *solver = lrg_destructible_mesh_get_stress_solver (self->mesh);
		guint            nb = solver != NULL ? lrg_stress_solver_get_bond_count (solver) : 0;

		rlDrawRenderBatchActive ();
		rlDisableDepthTest ();
		rlBegin (RL_LINES);
		for (i = 0; i < nb; i++)
		{
			guint   a;
			guint   b;
			gdouble pa[3];
			gdouble pb[3];
			gfloat  t;

			if (lrg_stress_solver_is_bond_broken (solver, i) || !lrg_stress_solver_get_bond_nodes (solver, i, &a, &b) ||
			    !lrg_stress_solver_get_node_position (solver, a, pa) || !lrg_stress_solver_get_node_position (solver, b, pb))
				continue;
			t = (gfloat) CLAMP (sqrt (MAX (lrg_stress_solver_get_bond_load (solver, i), 0.0)), 0.0, 1.0);
			rlColor4ub ((guint8) (40 + 215 * t), (guint8) (230 - 190 * t), 50, 255);
			rlVertex3f ((gfloat) pa[0], (gfloat) pa[1], (gfloat) pa[2]);
			rlVertex3f ((gfloat) pb[0], (gfloat) pb[1], (gfloat) pb[2]);
		}
		rlEnd ();
		rlDrawRenderBatchActive ();
		rlEnableDepthTest ();
	}
}
