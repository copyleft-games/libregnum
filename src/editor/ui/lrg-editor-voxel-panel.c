/* lrg-editor-voxel-panel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorVoxelPanel: the docked "Voxels" panel and the viewport's
 * voxel tools.
 *
 * Layout (top to bottom): a header (title, node name, Save), the tool
 * chips (three rows), the brush row (size - / +, mirror X / Y / Z), the
 * block chips of the world's registry (four a row, rebuilt when the
 * world changes), the statistics line; or an empty-state hint.
 *
 * Every frame (step) the panel follows the selection: a voxel-world
 * node's world becomes the brush's world, the store learns the project
 * directory, the chips mirror the brush (which IPC may have changed).
 *
 * Viewport: the panel turns a pointer position into a voxel ray cast
 * (lrg_editor_view_get_ray() then lrg_voxel_world_raycast()) and hands
 * the hit to the brush. The brush keeps the hover cell; the scene
 * renderer draws the cursor box from it.
 */

#include "config.h"

#define LRG_EDITOR_PANEL_INTERNAL

#include "lrg-editor-voxel-panel.h"
#include "lrg-editor-app-private.h"
#include "lrg-editor-console-panel.h"
#include "../lrg-editor-voxel-store.h"
#include "../lrg-editor-voxel-brush.h"
#include "../lrg-editor-play-session.h"
#include "../lrg-editor-selection.h"
#include "../../voxel/lrg-voxel-raycast.h"
#include "../../voxel/lrg-voxel-renderer.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-vbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-scroll-box.h"
#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <json-glib/json-glib.h>

#define PANEL_KEY       "lrg-editor-voxel-panel"
#define N_TOOLS         (12)
#define BLOCKS_PER_ROW  (4)
#define MAX_BLOCK_CHIPS (64)

/* the chips in tool order; index 0 is Select (no tool) */
static const struct
{
	const gchar *id;
	const gchar *label;
	LrgIcon      icon;
	gint         tool;     /* -1: select */
} tools[N_TOOLS] = {
	{ "select", "Select", LRG_ICON_ARROW_LEFT, -1 },
	{ "add", "Add", LRG_ICON_PLUS, LRG_EDITOR_VOXEL_TOOL_ADD },
	{ "remove", "Remove", LRG_ICON_MINUS, LRG_EDITOR_VOXEL_TOOL_REMOVE },
	{ "paint", "Paint", LRG_ICON_EDIT, LRG_EDITOR_VOXEL_TOOL_PAINT },
	{ "replace", "Replace", LRG_ICON_REFRESH, LRG_EDITOR_VOXEL_TOOL_REPLACE },
	{ "raise", "Raise", LRG_ICON_CHEVRON_UP, LRG_EDITOR_VOXEL_TOOL_RAISE },
	{ "lower", "Lower", LRG_ICON_CHEVRON_DOWN, LRG_EDITOR_VOXEL_TOOL_LOWER },
	{ "box", "Box", LRG_ICON_FILE, LRG_EDITOR_VOXEL_TOOL_BOX },
	{ "line", "Line", LRG_ICON_ARROW_RIGHT, LRG_EDITOR_VOXEL_TOOL_LINE },
	{ "fill", "Fill", LRG_ICON_DOWNLOAD, LRG_EDITOR_VOXEL_TOOL_FILL },
	{ "extrude", "Extrude", LRG_ICON_UPLOAD, LRG_EDITOR_VOXEL_TOOL_EXTRUDE },
	{ "pick", "Pick", LRG_ICON_SEARCH, LRG_EDITOR_VOXEL_TOOL_PICK },
};

struct _LrgEditorVoxelPanel
{
	LrgContainer          parent_instance;

	LrgEditorApp         *app;         /* weak */
	LrgNode              *node;        /* the voxel-world node shown, weak */
	LrgVoxelWorld        *world;       /* its world (owned by the store) */
	gboolean              active;      /* a tool other than Select */
	gboolean              stroking;
	guint                 block_revision;
	LrgVoxelWorld        *blocks_of;   /* world whose blocks the chips show */

	LrgWidget            *top;
	LrgWidget            *header;
	LrgLabel             *node_label;
	LrgWidget            *save_chip;
	LrgWidget            *scroll;
	LrgWidget            *content;
	LrgWidget            *tool_chips[N_TOOLS];
	LrgLabel             *size_label;
	LrgWidget            *mirror_chips[3];
	LrgWidget            *blocks_box;
	GPtrArray            *block_chips;  /* LrgWidget, borrowed (the box owns them) */
	LrgLabel             *stats_label;
	LrgWidget            *empty;
};

G_DEFINE_FINAL_TYPE (LrgEditorVoxelPanel, lrg_editor_voxel_panel, LRG_TYPE_CONTAINER)

static gpointer
add_to (gpointer box,
        gpointer child)
{
	lrg_container_add_child (LRG_CONTAINER (box), LRG_WIDGET (child));
	g_object_unref (child);
	return child;
}

static LrgEditor *
panel_editor (LrgEditorVoxelPanel *self)
{
	return (self->app != NULL) ? self->app->editor : NULL;
}

static LrgEditorVoxelBrush *
panel_brush (LrgEditorVoxelPanel *self)
{
	return (panel_editor (self) != NULL) ? lrg_editor_voxel_store_get_brush (panel_editor (self)) : NULL;
}

/* ==========================================================================
 * Following the selection
 * ========================================================================== */

/* pick_node:
 * The primary selection when it is a voxel-world node. */
static LrgNode *
pick_node (LrgEditorVoxelPanel *self)
{
	LrgEditor     *editor = panel_editor (self);
	LrgNode       *node;
	LrgNodeVisual *visual;

	if (editor == NULL)
		return NULL;
	node = lrg_editor_selection_get_primary (lrg_editor_get_selection (editor));
	if (node == NULL)
		return NULL;
	visual = lrg_node_get_visual (node);
	if (visual == NULL || lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_VOXEL_WORLD)
		return NULL;
	return node;
}

static void
on_block_chip (LrgWidget *chip,
               gpointer   user_data)
{
	LrgEditorVoxelPanel *self = LRG_EDITOR_VOXEL_PANEL (user_data);
	LrgEditorVoxelBrush *brush = panel_brush (self);
	guint                id = GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (chip), "block-id"));

	if (brush != NULL && id != 0)
		lrg_editor_voxel_brush_set_block (brush, (guint16) id);
}

/* rebuild_blocks:
 * One chip per block of the world's registry, four a row. */
static void
rebuild_blocks (LrgEditorVoxelPanel *self)
{
	LrgVoxelBlockRegistry *reg;
	LrgWidget             *row = NULL;
	guint                  n;
	guint                  i;

	lrg_container_remove_all (LRG_CONTAINER (self->blocks_box));
	g_ptr_array_set_size (self->block_chips, 0);
	self->blocks_of = self->world;
	if (self->world == NULL)
		return;
	reg = lrg_voxel_world_get_registry (self->world);
	self->block_revision = lrg_voxel_block_registry_get_revision (reg);
	n = MIN (lrg_voxel_block_registry_get_count (reg), MAX_BLOCK_CHIPS + 1);
	for (i = 1; i < n; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("voxel-block-%u", i);
		LrgWidget        *chip;

		if ((i - 1) % BLOCKS_PER_ROW == 0)
		{
			row = LRG_WIDGET (lrg_hbox_new ());
			lrg_container_set_spacing (LRG_CONTAINER (row), 4.0f);
			add_to (self->blocks_box, row);
		}
		chip = editor_chip_new (name, LRG_ICON_NONE, lrg_voxel_block_registry_get_name (reg, (guint16) i),
		                        on_block_chip, self);
		editor_chip_set_compact (chip, TRUE);
		g_object_set_data (G_OBJECT (chip), "block-id", GUINT_TO_POINTER (i));
		add_to (row, chip);
		g_ptr_array_add (self->block_chips, chip);
	}
}

/* sync_widgets:
 * Labels, checked states and visibility from the node and the brush. */
static void
sync_widgets (LrgEditorVoxelPanel *self)
{
	LrgEditorVoxelBrush *brush = panel_brush (self);
	LrgEditor           *editor = panel_editor (self);
	gboolean             shown = self->world != NULL && brush != NULL;
	guint                i;

	lrg_widget_set_visible (self->scroll, shown);
	lrg_widget_set_visible (self->empty, !shown);
	lrg_widget_set_visible (self->save_chip, shown);
	lrg_label_set_text (self->node_label, (self->node != NULL) ? lrg_node_get_name (self->node) : "");
	if (!shown)
		return;

	if (self->blocks_of != self->world ||
	    self->block_revision != lrg_voxel_block_registry_get_revision (lrg_voxel_world_get_registry (self->world)))
		rebuild_blocks (self);

	for (i = 0; i < N_TOOLS; i++)
	{
		gboolean on = (tools[i].tool < 0) ? !self->active
		              : (self->active && (gint) lrg_editor_voxel_brush_get_tool (brush) == tools[i].tool);

		editor_chip_set_checked (self->tool_chips[i], on);
	}
	{
		g_autofree gchar *size = g_strdup_printf ("Size %u", lrg_editor_voxel_brush_get_size (brush));
		LrgEditorVoxelMirror m = lrg_editor_voxel_brush_get_mirror (brush);

		lrg_label_set_text (self->size_label, size);
		editor_chip_set_checked (self->mirror_chips[0], (m & LRG_EDITOR_VOXEL_MIRROR_X) != 0);
		editor_chip_set_checked (self->mirror_chips[1], (m & LRG_EDITOR_VOXEL_MIRROR_Y) != 0);
		editor_chip_set_checked (self->mirror_chips[2], (m & LRG_EDITOR_VOXEL_MIRROR_Z) != 0);
	}
	for (i = 0; i < self->block_chips->len; i++)
	{
		LrgWidget *chip = g_ptr_array_index (self->block_chips, i);

		editor_chip_set_checked (chip, GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (chip), "block-id")) ==
		                                   lrg_editor_voxel_brush_get_block (brush));
	}
	{
		g_autoptr(GArray)     modified = lrg_voxel_world_get_modified_chunks (self->world);
		LrgVoxelWorldComponent *comp = lrg_editor_voxel_node_world (editor, self->node);
		LrgVoxelRendererStats stats;
		gint                  hover[3];
		g_autofree gchar     *text = NULL;
		g_autofree gchar     *where = NULL;

		memset (&stats, 0, sizeof stats);
		if (comp != NULL)
			lrg_voxel_renderer_get_stats (lrg_voxel_world_component_get_renderer (comp), &stats);
		if (lrg_editor_voxel_brush_get_hover (brush, hover, NULL))
			where = g_strdup_printf ("  cursor %d %d %d", hover[0], hover[1], hover[2]);
		text = g_strdup_printf ("%u chunks, %u edited, %llu triangles%s", lrg_voxel_world_get_chunk_count (self->world),
		                        modified->len / 3, (unsigned long long) stats.triangles, where != NULL ? where : "");
		lrg_label_set_text (self->stats_label, text);
		editor_chip_set_badge (self->save_chip, lrg_editor_voxel_store_is_dirty (editor, NULL) ? "*" : NULL);
	}
}

/* follow:
 * The node and world from the selection; the brush points at it. */
static void
follow (LrgEditorVoxelPanel *self)
{
	LrgEditor              *editor = panel_editor (self);
	LrgNode                *node;
	LrgVoxelWorldComponent *comp;

	if (editor == NULL)
		return;
	lrg_editor_voxel_store_set_base_dir (editor, editor_app_base_dir (self->app));
	node = pick_node (self);
	comp = (node != NULL) ? lrg_editor_voxel_node_world (editor, node) : NULL;
	self->node = node;
	self->world = (comp != NULL) ? lrg_voxel_world_component_get_world (comp) : NULL;
	if (self->world != NULL)
		lrg_editor_voxel_brush_set_world (panel_brush (self), self->world);
}

/* ==========================================================================
 * Chips
 * ========================================================================== */

static void
choose_tool (LrgEditorVoxelPanel *self,
             gint                 index)
{
	LrgEditorVoxelBrush *brush = panel_brush (self);

	if (brush == NULL || index < 0 || index >= N_TOOLS)
		return;
	if (tools[index].tool < 0)
		self->active = FALSE;
	else
	{
		lrg_editor_voxel_brush_set_tool (brush, (LrgEditorVoxelTool) tools[index].tool);
		self->active = TRUE;
	}
	sync_widgets (self);
}

static void
on_tool_chip (LrgWidget *chip,
              gpointer   user_data)
{
	choose_tool (LRG_EDITOR_VOXEL_PANEL (user_data), GPOINTER_TO_INT (g_object_get_data (G_OBJECT (chip), "tool")));
}

static void
on_size (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorVoxelPanel *self = LRG_EDITOR_VOXEL_PANEL (user_data);
	LrgEditorVoxelBrush *brush = panel_brush (self);
	gint                 step = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (chip), "step"));
	gint                 size;

	if (brush == NULL)
		return;
	size = (gint) lrg_editor_voxel_brush_get_size (brush) + step;
	lrg_editor_voxel_brush_set_size (brush, (guint) CLAMP (size, 0, 32));
	sync_widgets (self);
}

static void
on_mirror (LrgWidget *chip,
           gpointer   user_data)
{
	LrgEditorVoxelPanel *self = LRG_EDITOR_VOXEL_PANEL (user_data);
	LrgEditorVoxelBrush *brush = panel_brush (self);
	guint                bit = GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (chip), "bit"));
	gint                 origin[3] = { 0, 0, 0 };

	if (brush == NULL)
		return;
	/* the planes pass through the node's position, in voxels */
	if (self->node != NULL && self->world != NULL)
	{
		GrlVector3 *loc = lrg_node_get_location (self->node);
		gfloat      s = lrg_voxel_world_get_voxel_size (self->world);

		origin[0] = (gint) floorf (loc->x / s);
		origin[1] = (gint) floorf (loc->y / s);
		origin[2] = (gint) floorf (loc->z / s);
	}
	lrg_editor_voxel_brush_set_mirror (brush, lrg_editor_voxel_brush_get_mirror (brush) ^ bit, origin);
	sync_widgets (self);
}

static void
do_save (LrgEditorVoxelPanel *self)
{
	g_autoptr(GError) error = NULL;

	if (panel_editor (self) == NULL)
		return;
	if (!lrg_editor_voxel_store_save_all (panel_editor (self), &error))
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "Voxels: %s", error->message);
	else
		editor_app_set_status (self->app, "Voxel worlds saved");
	sync_widgets (self);
}

static void
on_save (LrgWidget *chip,
         gpointer   user_data)
{
	do_save (LRG_EDITOR_VOXEL_PANEL (user_data));
}

/* ==========================================================================
 * Viewport
 * ========================================================================== */

/* cast:
 * The voxel under a viewport pixel. */
static gboolean
cast (LrgEditorVoxelPanel *self,
      const LrgEditorView *view,
      gfloat               u,
      gfloat               v,
      LrgVoxelRayHit      *hit)
{
	gfloat o[3];
	gfloat d[3];

	if (self->world == NULL)
		return FALSE;
	lrg_editor_view_get_ray (view, u, v, o, d);
	return lrg_voxel_world_raycast (self->world, LRG_VOXEL_RAY_VISIBLE, o[0], o[1], o[2], d[0], d[1], d[2], 1024.0,
	                                hit);
}

gboolean
lrg_editor_voxel_panel_get_active (LrgEditorVoxelPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_PANEL (self), FALSE);

	if (!self->active || self->world == NULL || self->app == NULL)
		return FALSE;
	return self->app->play == NULL || !lrg_editor_play_session_is_playing (self->app->play);
}

void
lrg_editor_voxel_panel_set_active (LrgEditorVoxelPanel *self,
                                   gboolean             active)
{
	g_return_if_fail (LRG_IS_EDITOR_VOXEL_PANEL (self));
	if (!active)
		lrg_editor_voxel_panel_viewport_release (self, TRUE);
	self->active = active;
	sync_widgets (self);
}

gboolean
lrg_editor_voxel_panel_viewport_press (LrgEditorVoxelPanel *self,
                                       const LrgEditorView *view,
                                       gfloat               u,
                                       gfloat               v,
                                       LrgInputModifiers    mods)
{
	LrgEditorVoxelBrush *brush;
	LrgVoxelRayHit       hit;
	gint                 cell[3];
	LrgEditorVoxelTool   tool;

	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_PANEL (self), FALSE);
	g_return_val_if_fail (view != NULL, FALSE);

	follow (self);
	if (!lrg_editor_voxel_panel_get_active (self) || (brush = panel_brush (self)) == NULL)
		return FALSE;
	if (!cast (self, view, u, v, &hit))
		return TRUE;   /* a press into the sky still belongs to the tool */
	cell[0] = hit.x;
	cell[1] = hit.y;
	cell[2] = hit.z;
	lrg_editor_voxel_brush_set_hover (brush, cell, hit.face);

	/* Ctrl+click picks the block whatever the tool */
	if (mods & LRG_INPUT_MODIFIER_CTRL)
	{
		lrg_editor_voxel_brush_pick (brush, cell);
		sync_widgets (self);
		return TRUE;
	}
	tool = lrg_editor_voxel_brush_get_tool (brush);
	if (tool <= LRG_EDITOR_VOXEL_TOOL_LOWER)
	{
		self->stroking = lrg_editor_voxel_brush_begin_stroke (brush);
		lrg_editor_voxel_brush_dab (brush, cell, hit.face);
	}
	else
		lrg_editor_voxel_brush_dab (brush, cell, hit.face);
	sync_widgets (self);
	return TRUE;
}

gboolean
lrg_editor_voxel_panel_viewport_move (LrgEditorVoxelPanel *self,
                                      const LrgEditorView *view,
                                      gfloat               u,
                                      gfloat               v)
{
	LrgEditorVoxelBrush *brush;
	LrgVoxelRayHit       hit;
	gint                 cell[3];

	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_PANEL (self), FALSE);
	g_return_val_if_fail (view != NULL, FALSE);

	if (!lrg_editor_voxel_panel_get_active (self) || (brush = panel_brush (self)) == NULL)
		return FALSE;
	if (!cast (self, view, u, v, &hit))
	{
		lrg_editor_voxel_brush_set_hover (brush, NULL, LRG_VOXEL_FACE_NONE);
		return TRUE;
	}
	cell[0] = hit.x;
	cell[1] = hit.y;
	cell[2] = hit.z;
	lrg_editor_voxel_brush_set_hover (brush, cell, hit.face);
	/* a stroke keeps building on what it just added, so dab on the
	 * cell hit (the brush joins the gap from the last dab) */
	if (self->stroking)
		lrg_editor_voxel_brush_dab (brush, cell, hit.face);
	return TRUE;
}

gboolean
lrg_editor_voxel_panel_viewport_release (LrgEditorVoxelPanel *self,
                                         gboolean             commit)
{
	LrgEditorVoxelBrush *brush;
	guint                changed;

	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_PANEL (self), FALSE);

	if (!self->stroking || (brush = panel_brush (self)) == NULL)
		return FALSE;
	self->stroking = FALSE;
	changed = lrg_editor_voxel_brush_end_stroke (brush);
	/* a cancelled stroke is undone at once */
	if (!commit && changed > 0 && panel_editor (self) != NULL)
		lrg_editor_undo (panel_editor (self));
	sync_widgets (self);
	return TRUE;
}

void
lrg_editor_voxel_panel_viewport_leave (LrgEditorVoxelPanel *self)
{
	g_return_if_fail (LRG_IS_EDITOR_VOXEL_PANEL (self));
	if (panel_brush (self) != NULL)
		lrg_editor_voxel_brush_set_hover (panel_brush (self), NULL, LRG_VOXEL_FACE_NONE);
}

/* ==========================================================================
 * Creating voxel worlds
 * ========================================================================== */

static const gchar default_blocks[] =
	"# Blocks of the project's voxel worlds (created by the editor).\n"
	"# Ids follow this order: append new blocks, do not reorder.\n"
	"blocks:\n"
	"  - name: stone\n    color: \"#8a8d91\"\n    roughness: 0.95\n"
	"  - name: dirt\n    color: \"#7a5434\"\n"
	"  - name: grass\n    color: \"#5f9e3c\"\n"
	"  - name: sand\n    color: \"#d8c78c\"\n"
	"  - name: wood\n    color: \"#9c6b3c\"\n"
	"  - name: planks\n    color: \"#b58a55\"\n"
	"  - name: brick\n    color: \"#a2483a\"\n"
	"  - name: roof\n    color: \"#4b3047\"\n"
	"  - name: glass\n    color: \"#c8e6ff66\"\n    mode: transparent\n"
	"  - name: water\n    color: \"#3a6fd066\"\n    mode: liquid\n    collidable: false\n"
	"  - name: leaves\n    color: \"#3f7a2c\"\n    mode: cutout\n"
	"  - name: gold\n    color: \"#e1b23c\"\n    metallic: 1.0\n    roughness: 0.3\n"
	"  - name: lamp\n    color: \"#ffe7a0\"\n    emission: 15\n"
	"  - name: snow\n    color: \"#f2f5f8\"\n"
	"  - name: rock\n    color: \"#7d766d\"\n    smooth: true\n";

/* unique_path:
 * dir/stem.ext, or dir/stem-N.ext when taken. */
static gchar *
unique_path (const gchar *dir,
             const gchar *stem,
             const gchar *ext)
{
	guint i;

	for (i = 0; i < 1000; i++)
	{
		g_autofree gchar *name = (i == 0) ? g_strconcat (stem, ext, NULL)
		                                  : g_strdup_printf ("%s-%u%s", stem, i + 1, ext);
		g_autofree gchar *path = g_build_filename (dir, name, NULL);

		if (!g_file_test (path, G_FILE_TEST_EXISTS))
			return g_steal_pointer (&path);
	}
	return g_build_filename (dir, "voxel-world.rvworld", NULL);
}

gboolean
lrg_editor_voxel_init_node (LrgEditorApp  *app,
                            LrgNode       *node,
                            GError       **error)
{
	LrgNodeVisual          *visual;
	LrgVoxelWorldComponent *comp;
	LrgVoxelWorld          *world;
	g_autofree gchar       *dir = NULL;
	g_autofree gchar       *blocks = NULL;
	g_autofree gchar       *stem = NULL;
	g_autofree gchar       *path = NULL;
	g_autofree gchar       *text = NULL;
	g_autofree gchar       *rel = NULL;
	gchar                  *c;
	guint16                 stone;
	guint16                 grass;
	gint                    x;
	gint                    z;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), FALSE);
	g_return_val_if_fail (LRG_IS_NODE (node), FALSE);

	visual = lrg_node_get_visual (node);
	if (visual == NULL || lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_VOXEL_WORLD)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "Not a voxel-world node");
		return FALSE;
	}
	/* node assets resolve against the project (also before a frame ran) */
	lrg_editor_voxel_store_set_base_dir (app->editor, editor_app_base_dir (app));
	dir = editor_app_project_path (app, "voxels");
	if (g_mkdir_with_parents (dir, 0755) != 0)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Cannot create %s", dir);
		return FALSE;
	}
	blocks = g_build_filename (dir, "blocks.yaml", NULL);
	if (!g_file_test (blocks, G_FILE_TEST_EXISTS) && !g_file_set_contents (blocks, default_blocks, -1, error))
		return FALSE;

	/* a file name from the node name: lower case, dashes */
	stem = g_ascii_strdown (lrg_node_get_name (node), -1);
	for (c = stem; *c != '\0'; c++)
		if (!g_ascii_isalnum (*c))
			*c = '-';
	path = unique_path (dir, *stem != '\0' ? stem : "voxel-world", ".rvworld");
	{
		g_autofree gchar *base = g_path_get_basename (path);

		base[strlen (base) - strlen (".rvworld")] = '\0';
		text = g_strdup_printf ("# A voxel world (created by the editor; docs/modules/voxel/components-levels.org)\n"
		                        "rvworld: 1\nblocks: blocks.yaml\nregions: %s.regions\nvoxel-size: 1.0\n", base);
	}
	if (!g_file_set_contents (path, text, -1, error))
		return FALSE;

	/* a 64 x 64 floor around the node: stone with grass on top */
	comp = lrg_editor_voxel_store_get_world (app->editor, path, error);
	if (comp == NULL)
		return FALSE;
	world = lrg_voxel_world_component_get_world (comp);
	stone = lrg_voxel_block_registry_lookup (lrg_voxel_world_get_registry (world), "stone");
	grass = lrg_voxel_block_registry_lookup (lrg_voxel_world_get_registry (world), "grass");
	lrg_voxel_world_begin_batch (world);
	for (z = -32; z < 32; z++)
		for (x = -32; x < 32; x++)
		{
			lrg_voxel_world_set_voxel (world, x, -2, z, stone);
			lrg_voxel_world_set_voxel (world, x, -1, z, grass);
		}
	lrg_voxel_world_end_batch (world);
	if (!lrg_editor_voxel_store_save_all (app->editor, error))
		return FALSE;

	/* the world sits at the origin: the node marks it there */
	lrg_node_set_location_xyz (node, 0.0f, 0.0f, 0.0f);
	rel = editor_app_relative_path (app, path);
	lrg_node_visual_set_asset (visual, rel);
	editor_app_set_status (app, "Created %s", rel);
	return TRUE;
}

/* ==========================================================================
 * IPC: voxel.create, voxel.show, voxel.tool
 * ========================================================================== */

/* create_world:
 * A voxel-world node (with its .rvworld) or a voxel-model node on a
 * model file, under the selection's parent or at the root. */
static LrgNode *
create_node (LrgEditorApp  *app,
             gboolean       model,
             const gchar   *name,
             const gchar   *asset,
             GError       **error)
{
	LrgNode *node = editor_app_create_node (app, name,
	                                        model ? LRG_NODE_VISUAL_VOXEL_MODEL : LRG_NODE_VISUAL_VOXEL_WORLD, 0,
	                                        NULL);

	if (node == NULL)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Cannot create the node");
		return NULL;
	}
	if (model)
		lrg_node_visual_set_asset (lrg_node_get_visual (node), asset);
	else if (!lrg_editor_voxel_init_node (app, node, error))
		return NULL;
	if (lrg_editor_get_level (app->editor) != NULL)
		lrg_level_notify_node_changed (lrg_editor_get_level (app->editor), node);
	return node;
}

static JsonNode *
m_create (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	LrgEditorApp     *app = LRG_EDITOR_APP (user_data);
	const gchar      *name = NULL;
	const gchar      *model = NULL;
	g_autoptr(GError) local = NULL;
	LrgNode          *node;
	JsonObject       *o;
	JsonNode         *n;

	if (params != NULL && json_object_has_member (params, "name") &&
	    JSON_NODE_HOLDS_VALUE (json_object_get_member (params, "name")))
		name = json_object_get_string_member (params, "name");
	if (params != NULL && json_object_has_member (params, "model") &&
	    JSON_NODE_HOLDS_VALUE (json_object_get_member (params, "model")))
		model = json_object_get_string_member (params, "model");
	if (lrg_editor_get_level (app->editor) == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "No level open");
		return NULL;
	}
	node = create_node (app, model != NULL, name != NULL ? name : (model != NULL ? "Voxel Model" : "Voxel World"),
	                    model, &local);
	if (node == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, local->message);
		return NULL;
	}
	o = json_object_new ();
	json_object_set_string_member (o, "guid", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", lrg_node_get_name (node));
	json_object_set_string_member (o, "asset", lrg_node_visual_get_asset (lrg_node_get_visual (node)));
	n = json_node_new (JSON_NODE_OBJECT);
	json_node_take_object (n, o);
	return n;
}

/* voxel.show {tool?}: shows the panel; "tool" picks a tool chip by id
 * ("select" turns viewport editing off). */
static JsonNode *
m_show (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorApp        *app = LRG_EDITOR_APP (user_data);
	LrgEditorVoxelPanel *self = lrg_editor_voxel_panel_find (app);
	JsonObject          *o;
	JsonNode            *n;

	if (self == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "No Voxels panel");
		return NULL;
	}
	editor_app_show_panel (app, LRG_EDITOR_VOXEL_PANEL_ID);
	if (params != NULL && json_object_has_member (params, "tool") &&
	    JSON_NODE_HOLDS_VALUE (json_object_get_member (params, "tool")))
	{
		const gchar *tool = json_object_get_string_member (params, "tool");
		gint         i;

		for (i = 0; i < N_TOOLS; i++)
			if (g_strcmp0 (tools[i].id, tool) == 0)
				break;
		if (i == N_TOOLS)
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS,
			             "Unknown voxel tool '%s'", tool != NULL ? tool : "");
			return NULL;
		}
		follow (self);
		choose_tool (self, i);
	}
	follow (self);
	o = json_object_new ();
	json_object_set_string_member (o, "panel", LRG_EDITOR_VOXEL_PANEL_ID);
	json_object_set_boolean_member (o, "shown", editor_app_panel_is_shown (app, LRG_EDITOR_VOXEL_PANEL_ID));
	json_object_set_boolean_member (o, "active", lrg_editor_voxel_panel_get_active (self));
	if (self->node != NULL)
		json_object_set_string_member (o, "node", lrg_node_get_guid (self->node));
	n = json_node_new (JSON_NODE_OBJECT);
	json_node_take_object (n, o);
	return n;
}

/* ==========================================================================
 * Actions
 * ========================================================================== */

static void
a_show (gpointer data)
{
	LrgEditorVoxelPanel *self = LRG_EDITOR_VOXEL_PANEL (data);

	if (self->app != NULL)
		editor_app_show_panel (self->app, LRG_EDITOR_VOXEL_PANEL_ID);
}

static void
a_save (gpointer data)
{
	do_save (LRG_EDITOR_VOXEL_PANEL (data));
}

static gboolean
has_world (gpointer data)
{
	LrgEditorVoxelPanel *self = LRG_EDITOR_VOXEL_PANEL (data);

	follow (self);
	return self->world != NULL;
}

/* per-tool actions: one small closure struct each */
typedef struct
{
	LrgEditorVoxelPanel *panel;
	gint                 index;
} ToolAction;

static void
a_tool_activate (gpointer data)
{
	ToolAction *t = data;

	follow (t->panel);
	choose_tool (t->panel, t->index);
	a_show (t->panel);
}

static gboolean
a_tool_enabled (gpointer data)
{
	return has_world (((ToolAction *) data)->panel);
}

static gboolean
a_tool_checked (gpointer data)
{
	ToolAction          *t = data;
	LrgEditorVoxelBrush *brush = panel_brush (t->panel);

	if (tools[t->index].tool < 0)
		return !t->panel->active;
	return t->panel->active && brush != NULL && (gint) lrg_editor_voxel_brush_get_tool (brush) == tools[t->index].tool;
}

/* ==========================================================================
 * GObject / widget
 * ========================================================================== */

static gboolean
lrg_editor_voxel_panel_step (LrgWidget *widget,
                             gfloat     delta_time)
{
	LrgEditorVoxelPanel *self = LRG_EDITOR_VOXEL_PANEL (widget);
	LrgWidgetClass      *parent = LRG_WIDGET_CLASS (lrg_editor_voxel_panel_parent_class);
	gboolean             busy = parent->step != NULL && parent->step (widget, delta_time);

	follow (self);
	sync_widgets (self);
	return busy;
}

static void
lrg_editor_voxel_panel_layout_children (LrgContainer *container)
{
	LrgEditorVoxelPanel *self = LRG_EDITOR_VOXEL_PANEL (container);

	editor_panel_fit_toolbar (self->header, lrg_widget_get_width (LRG_WIDGET (self)) - 16.0f);
	editor_panel_place_column (container, self->top, self->scroll, NULL);
	editor_panel_place_column (container, self->top, self->empty, NULL);
}

static void
lrg_editor_voxel_panel_dispose (GObject *object)
{
	LrgEditorVoxelPanel *self = LRG_EDITOR_VOXEL_PANEL (object);

	if (self->app != NULL && g_object_get_data (G_OBJECT (self->app), PANEL_KEY) == self)
		g_object_set_data (G_OBJECT (self->app), PANEL_KEY, NULL);
	g_clear_weak_pointer (&self->app);
	self->top = NULL;
	G_OBJECT_CLASS (lrg_editor_voxel_panel_parent_class)->dispose (object);
}

static void
lrg_editor_voxel_panel_finalize (GObject *object)
{
	LrgEditorVoxelPanel *self = LRG_EDITOR_VOXEL_PANEL (object);

	g_ptr_array_unref (self->block_chips);
	G_OBJECT_CLASS (lrg_editor_voxel_panel_parent_class)->finalize (object);
}

static void
lrg_editor_voxel_panel_class_init (LrgEditorVoxelPanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_voxel_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_voxel_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_voxel_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_voxel_panel_layout_children;
}

static void
lrg_editor_voxel_panel_init (LrgEditorVoxelPanel *self)
{
	self->block_chips = g_ptr_array_new ();
}

/* heading:
 * A section heading label. */
static LrgWidget *
heading (const gchar *name,
         const gchar *text)
{
	LrgWidget *label = LRG_WIDGET (lrg_label_new (text));

	lrg_widget_set_name (label, name);
	lrg_widget_add_class (label, "heading");
	return label;
}

LrgEditorVoxelPanel *
lrg_editor_voxel_panel_new (LrgEditorApp *app)
{
	const LrgInsets      pad = { 8.0f, 6.0f, 8.0f, 4.0f };
	LrgEditorVoxelPanel *self;
	LrgWidget           *row;
	LrgWidget           *w;
	guint                i;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);

	self = g_object_new (LRG_TYPE_EDITOR_VOXEL_PANEL, NULL);
	lrg_widget_set_name (LRG_WIDGET (self), "voxel-panel");
	g_set_weak_pointer (&self->app, app);
	g_object_set_data (G_OBJECT (app), PANEL_KEY, self);

	/* Header: title, node, Save */
	self->top = LRG_WIDGET (lrg_vbox_new ());
	lrg_widget_set_name (self->top, "voxel-top");
	lrg_widget_set_margin (self->top, &pad);
	row = LRG_WIDGET (lrg_hbox_new ());
	lrg_widget_set_name (row, "voxel-header");
	lrg_container_set_spacing (LRG_CONTAINER (row), 6.0f);
	self->header = row;
	w = add_to (row, lrg_label_new ("Voxels"));
	lrg_widget_add_class (w, "heading");
	lrg_widget_set_valign (w, LRG_ALIGN_CENTER);
	self->node_label = add_to (row, lrg_label_new (""));
	lrg_widget_set_name (LRG_WIDGET (self->node_label), "voxel-node");
	lrg_widget_add_class (LRG_WIDGET (self->node_label), "dim");
	lrg_widget_set_valign (LRG_WIDGET (self->node_label), LRG_ALIGN_CENTER);
	lrg_widget_set_fill_weight (LRG_WIDGET (self->node_label), 1.0f);
	self->save_chip = add_to (row, editor_chip_new ("voxel-save", LRG_ICON_DOWNLOAD, "Save", on_save, self));
	editor_chip_set_tint (self->save_chip, LRG_THEME_COLOR_ACCENT);
	add_to (self->top, row);
	lrg_container_add_child (LRG_CONTAINER (self), self->top);
	g_object_unref (self->top);

	/* Content */
	self->content = LRG_WIDGET (lrg_vbox_new ());
	lrg_widget_set_name (self->content, "voxel-content");
	lrg_container_set_spacing (LRG_CONTAINER (self->content), 6.0f);
	lrg_widget_set_margin (self->content, &pad);

	/* Tools: three rows of four */
	add_to (self->content, heading ("voxel-tools-heading", "Tools"));
	for (i = 0; i < N_TOOLS; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("voxel-tool-%s", tools[i].id);

		if (i % 4 == 0)
		{
			row = LRG_WIDGET (lrg_hbox_new ());
			lrg_container_set_spacing (LRG_CONTAINER (row), 4.0f);
			add_to (self->content, row);
		}
		self->tool_chips[i] = add_to (row, editor_chip_new (name, tools[i].icon, tools[i].label, on_tool_chip, self));
		g_object_set_data (G_OBJECT (self->tool_chips[i]), "tool", GINT_TO_POINTER ((gint) i));
	}

	/* Brush: size and mirror planes */
	add_to (self->content, heading ("voxel-brush-heading", "Brush"));
	row = LRG_WIDGET (lrg_hbox_new ());
	lrg_widget_set_name (row, "voxel-brush-row");
	lrg_container_set_spacing (LRG_CONTAINER (row), 4.0f);
	w = add_to (row, editor_chip_new ("voxel-size-down", LRG_ICON_MINUS, NULL, on_size, self));
	g_object_set_data (G_OBJECT (w), "step", GINT_TO_POINTER (-1));
	self->size_label = add_to (row, lrg_label_new ("Size 0"));
	lrg_widget_set_name (LRG_WIDGET (self->size_label), "voxel-size");
	lrg_widget_set_valign (LRG_WIDGET (self->size_label), LRG_ALIGN_CENTER);
	w = add_to (row, editor_chip_new ("voxel-size-up", LRG_ICON_PLUS, NULL, on_size, self));
	g_object_set_data (G_OBJECT (w), "step", GINT_TO_POINTER (1));
	w = add_to (row, lrg_label_new ("Mirror"));
	lrg_widget_add_class (w, "dim");
	lrg_widget_set_valign (w, LRG_ALIGN_CENTER);
	for (i = 0; i < 3; i++)
	{
		static const gchar *const names[] = { "voxel-mirror-x", "voxel-mirror-y", "voxel-mirror-z" };
		static const gchar *const labels[] = { "X", "Y", "Z" };

		self->mirror_chips[i] = add_to (row, editor_chip_new (names[i], LRG_ICON_NONE, labels[i], on_mirror, self));
		g_object_set_data (G_OBJECT (self->mirror_chips[i]), "bit", GUINT_TO_POINTER (1u << i));
	}
	add_to (self->content, row);

	/* Blocks */
	add_to (self->content, heading ("voxel-blocks-heading", "Blocks"));
	self->blocks_box = add_to (self->content, lrg_vbox_new ());
	lrg_widget_set_name (self->blocks_box, "voxel-blocks");
	lrg_container_set_spacing (LRG_CONTAINER (self->blocks_box), 4.0f);

	/* Statistics */
	self->stats_label = add_to (self->content, lrg_label_new (""));
	lrg_widget_set_name (LRG_WIDGET (self->stats_label), "voxel-stats");
	lrg_widget_add_class (LRG_WIDGET (self->stats_label), "dim");

	self->scroll = LRG_WIDGET (lrg_scroll_box_new ());
	lrg_widget_set_name (self->scroll, "voxel-scroll");
	lrg_scroll_box_set_child (LRG_SCROLL_BOX (self->scroll), self->content);
	g_object_unref (self->content);
	lrg_container_add_child (LRG_CONTAINER (self), self->scroll);
	g_object_unref (self->scroll);

	/* Empty state */
	self->empty = LRG_WIDGET (lrg_vbox_new ());
	lrg_widget_set_name (self->empty, "voxel-empty");
	lrg_container_set_spacing (LRG_CONTAINER (self->empty), 10.0f);
	lrg_widget_set_margin (self->empty, &pad);
	add_to (self->empty, editor_panel_hint_new (
		"voxel-hint", "Select a voxel world node to build in it: add, remove and paint voxels, draw boxes and "
		"lines, fill and extrude, with mirroring. Create > Voxel World makes one; edits are saved to the "
		"world's region files with the level."));
	lrg_container_add_child (LRG_CONTAINER (self), self->empty);
	g_object_unref (self->empty);

	/* Actions: the panel, save, and one per tool */
	lrg_editor_actions_add (lrg_editor_app_get_actions (app), "voxel.show", "Voxels Panel", "View", NULL, a_show,
	                        NULL, NULL, self);
	lrg_editor_actions_add (lrg_editor_app_get_actions (app), "voxel.save", "Save Voxel Worlds", "Voxels", NULL,
	                        a_save, NULL, NULL, self);
	if (app->server != NULL)
	{
		lrg_editor_server_register_method (app->server, "voxel.create", m_create, app, NULL);
		lrg_editor_server_register_method (app->server, "voxel.show", m_show, app, NULL);
	}
	for (i = 0; i < N_TOOLS; i++)
	{
		g_autofree gchar *id = g_strdup_printf ("voxel.tool-%s", tools[i].id);
		g_autofree gchar *label = g_strdup_printf ("Voxel Tool: %s", tools[i].label);
		ToolAction       *t = g_new0 (ToolAction, 1);

		t->panel = self;
		t->index = (gint) i;
		/* the table keeps the closure for the panel's lifetime */
		g_object_set_data_full (G_OBJECT (self), id, t, g_free);
		lrg_editor_actions_add (lrg_editor_app_get_actions (app), id, label, "Voxels", NULL, a_tool_activate,
		                        a_tool_enabled, a_tool_checked, t);
	}

	follow (self);
	sync_widgets (self);
	return self;
}

LrgEditorVoxelPanel *
lrg_editor_voxel_panel_find (LrgEditorApp *app)
{
	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	return g_object_get_data (G_OBJECT (app), PANEL_KEY);
}

LrgNode *
lrg_editor_voxel_panel_get_node (LrgEditorVoxelPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_PANEL (self), NULL);
	follow (self);
	return self->node;
}
