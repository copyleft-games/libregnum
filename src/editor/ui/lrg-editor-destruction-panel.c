/* lrg-editor-destruction-panel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The Destruction panel (dock id "destruction", a tab beside Terrain).
 *
 * It follows the selection. A node without a destructible-mesh3d
 * component gets a Make Destructible chip; with one, the panel shows its
 * material chips (writing the component, undoable) and drives the
 * editor's destruction sandbox: Preview / Stop, Play, Step, Restore, the
 * Detonate tool (a left click in the viewport fires the chosen event at
 * the chunk under the cursor), the event kind and size, the exploded
 * view, the stress overlay, an anchor at the base, Clear Anchors and
 * Bake. Every chip is also an action (menus, palette, IPC action.run).
 * While Play is on the panel steps the sandbox one fixed step a frame.
 */

#include "config.h"

#define LRG_EDITOR_PANEL_INTERNAL

#include "lrg-editor-destruction-panel.h"
#include "lrg-editor-app-private.h"
#include "lrg-editor-console-panel.h"
#include "../lrg-editor.h"
#include "../lrg-editor-destruction.h"
#include "../lrg-editor-selection.h"
#include "../../level/lrg-node.h"
#include "../../level/lrg-component-desc.h"
#include "../../destruction/lrg-destruction-material.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-vbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-scroll-box.h"
#include <math.h>
#include <string.h>
#include <json-glib/json-glib.h>

#define PANEL_KEY "lrg-editor-destruction-panel"
#define N_KINDS   (3)

static const gchar *const kinds[N_KINDS] = { "explosion", "impact", "slice" };
static const gchar *const kind_labels[N_KINDS] = { "Blast", "Hammer", "Cut" };

struct _LrgEditorDestructionPanel
{
	LrgContainer  parent_instance;

	LrgEditorApp *app;          /* weak */
	LrgNode      *node;         /* the selection, weak */
	gboolean      detonate;
	guint         kind;
	gdouble       energy;       /* joules */
	gdouble       radius;       /* metres */

	LrgWidget    *top;
	LrgWidget    *header;
	LrgLabel     *node_label;
	LrgWidget    *scroll;
	LrgWidget    *content;
	LrgWidget    *empty;
	LrgWidget    *make_chip;
	LrgWidget    *settings;
	GPtrArray    *material_chips;   /* borrowed */
	LrgWidget    *preview_chip;
	LrgWidget    *play_chip;
	LrgWidget    *detonate_chip;
	LrgWidget    *kind_chips[N_KINDS];
	LrgLabel     *size_label;
	LrgLabel     *exploded_label;
	LrgWidget    *stress_chip;
	LrgLabel     *stats_label;
};

G_DEFINE_FINAL_TYPE (LrgEditorDestructionPanel, lrg_editor_destruction_panel, LRG_TYPE_CONTAINER)

static gpointer
add_to (gpointer box,
        gpointer child)
{
	lrg_container_add_child (LRG_CONTAINER (box), LRG_WIDGET (child));
	g_object_unref (child);
	return child;
}

static LrgEditor *
panel_editor (LrgEditorDestructionPanel *self)
{
	return self->app != NULL ? self->app->editor : NULL;
}

static LrgEditorDestruction *
sandbox (LrgEditorDestructionPanel *self)
{
	LrgEditorDestruction *d;

	if (panel_editor (self) == NULL)
		return NULL;
	d = lrg_editor_destruction_get (panel_editor (self));
	/* relative fracture paths are the project's */
	if (editor_app_base_dir (self->app) != NULL)
		lrg_editor_destruction_set_project_dir (d, editor_app_base_dir (self->app));
	return d;
}

static LrgHBox *
row_new (LrgWidget *box)
{
	LrgHBox *row = lrg_hbox_new ();

	lrg_container_set_spacing (LRG_CONTAINER (row), 4.0f);
	return add_to (box, row);
}

/* console:
 * A note for the Console panel (it shows the log). */
static void
console (LrgEditorDestructionPanel *self,
         const gchar               *text)
{
	g_message ("Destruction: %s", text);
}

/* ==========================================================================
 * Following the selection
 * ========================================================================== */

static void
follow (LrgEditorDestructionPanel *self)
{
	LrgEditor *editor = panel_editor (self);

	self->node = editor != NULL ? lrg_editor_selection_get_primary (lrg_editor_get_selection (editor)) : NULL;
}

static gint
component (LrgEditorDestructionPanel *self)
{
	return self->node != NULL ? lrg_editor_destruction_node_component (panel_editor (self), self->node) : -1;
}

static gboolean
previewing_node (LrgEditorDestructionPanel *self)
{
	LrgEditorDestruction *d = sandbox (self);

	return d != NULL && self->node != NULL && lrg_editor_destruction_is_active (d) &&
	       g_strcmp0 (lrg_editor_destruction_get_node_guid (d), lrg_node_get_guid (self->node)) == 0;
}

static gchar *
current_material (LrgEditorDestructionPanel *self)
{
	gint          index = component (self);
	const GValue *v;

	if (index < 0)
		return NULL;
	v = lrg_component_desc_get_value (g_ptr_array_index (lrg_node_get_components (self->node), index), "material");
	return (v != NULL && G_VALUE_HOLDS_STRING (v)) ? g_value_dup_string (v) : g_strdup ("concrete");
}

static void
sync_widgets (LrgEditorDestructionPanel *self)
{
	LrgEditorDestruction *d = sandbox (self);
	gboolean              has = component (self) >= 0;
	gboolean              live = previewing_node (self);
	g_autofree gchar     *mat = current_material (self);
	guint                 i;

	lrg_widget_set_visible (self->scroll, self->node != NULL);
	lrg_widget_set_visible (self->empty, self->node == NULL);
	lrg_label_set_text (self->node_label, self->node != NULL ? lrg_node_get_name (self->node) : "");
	if (self->node == NULL || d == NULL)
		return;
	lrg_widget_set_visible (self->make_chip, !has);
	lrg_widget_set_visible (self->settings, has);
	for (i = 0; i < self->material_chips->len; i++)
	{
		LrgWidget *chip = g_ptr_array_index (self->material_chips, i);

		editor_chip_set_checked (chip, g_strcmp0 (g_object_get_data (G_OBJECT (chip), "material"), mat) == 0);
	}
	editor_chip_set_label (self->preview_chip, live ? "Stop" : "Preview");
	editor_chip_set_checked (self->preview_chip, live);
	editor_chip_set_checked (self->play_chip, live && lrg_editor_destruction_get_playing (d));
	if (!live)
		self->detonate = FALSE;
	editor_chip_set_checked (self->detonate_chip, self->detonate);
	for (i = 0; i < N_KINDS; i++)
		editor_chip_set_checked (self->kind_chips[i], self->kind == i);
	{
		g_autofree gchar *size = g_strdup_printf ("%.1f m  %.2g J", self->radius, self->energy);
		g_autofree gchar *ex = g_strdup_printf ("Exploded %.0f%%", 100.0 * lrg_editor_destruction_get_exploded (d));

		lrg_label_set_text (self->size_label, size);
		lrg_label_set_text (self->exploded_label, ex);
	}
	editor_chip_set_checked (self->stress_chip, lrg_editor_destruction_get_stress_overlay (d));
	if (live)
	{
		LrgDestructibleMesh *m = lrg_editor_destruction_get_mesh (d);
		g_autofree gchar    *text = g_strdup_printf (
			"%u chunks: %u standing, %u falling, %u gone, %u clusters", lrg_destructible_mesh_get_chunk_count (m),
			lrg_destructible_mesh_count_chunks (m, LRG_DESTRUCTION_CHUNK_ATTACHED),
			lrg_destructible_mesh_count_chunks (m, LRG_DESTRUCTION_CHUNK_FALLING),
			lrg_destructible_mesh_count_chunks (m, LRG_DESTRUCTION_CHUNK_GONE),
			lrg_destructible_mesh_get_cluster_count (m));

		lrg_label_set_text (self->stats_label, text);
	}
	else
		lrg_label_set_text (self->stats_label, has ? "Preview fractures it here without touching the level." : "");
}

/* ==========================================================================
 * Commands (chips and actions share them)
 * ========================================================================== */

static void
do_make (LrgEditorDestructionPanel *self)
{
	follow (self);
	if (self->node != NULL)
		lrg_editor_destruction_make_destructible (panel_editor (self), self->node, "concrete");
	sync_widgets (self);
}

static void
do_preview (LrgEditorDestructionPanel *self)
{
	LrgEditorDestruction *d = sandbox (self);
	g_autoptr(GError)     error = NULL;

	follow (self);
	if (d == NULL || self->node == NULL)
		return;
	if (previewing_node (self))
		lrg_editor_destruction_stop (d);
	else if (!lrg_editor_destruction_preview (d, lrg_node_get_guid (self->node), &error))
		console (self, error->message);
	sync_widgets (self);
}

static void
do_play (LrgEditorDestructionPanel *self)
{
	LrgEditorDestruction *d = sandbox (self);

	if (d != NULL && previewing_node (self))
		lrg_editor_destruction_set_playing (d, !lrg_editor_destruction_get_playing (d));
	sync_widgets (self);
}

static void
do_restore (LrgEditorDestructionPanel *self)
{
	if (sandbox (self) != NULL)
		lrg_editor_destruction_restore (sandbox (self));
	sync_widgets (self);
}

static void
do_stress (LrgEditorDestructionPanel *self)
{
	LrgEditorDestruction *d = sandbox (self);

	if (d != NULL)
		lrg_editor_destruction_set_stress_overlay (d, !lrg_editor_destruction_get_stress_overlay (d));
	sync_widgets (self);
}

/* an anchor box over the bottom tenth of the node's unit cube */
static void
do_anchor_base (LrgEditorDestructionPanel *self)
{
	LrgEditorDestruction *d = sandbox (self);
	g_autoptr(GError)     error = NULL;
	gfloat                m[16];
	gdouble               s[3];
	gdouble               lo[3];
	gdouble               hi[3];
	guint                 k;

	if (d == NULL || !previewing_node (self))
		return;
	/* the cube's size is its world scale (parents included), as the
	 * preview builds it */
	lrg_node_get_world_matrix (self->node, m);
	for (k = 0; k < 3; k++)
		s[k] = sqrt ((gdouble) m[4 * k] * m[4 * k] + (gdouble) m[4 * k + 1] * m[4 * k + 1] +
		             (gdouble) m[4 * k + 2] * m[4 * k + 2]);
	lo[0] = -0.5 * s[0] - 0.01;
	lo[1] = -0.5 * s[1] - 0.01;
	lo[2] = -0.5 * s[2] - 0.01;
	hi[0] = 0.5 * s[0] + 0.01;
	hi[1] = -0.4 * s[1];
	hi[2] = 0.5 * s[2] + 0.01;
	if (!lrg_editor_destruction_add_anchor (d, lo, hi, &error))
		console (self, error->message);
	sync_widgets (self);
}

static void
do_clear_anchors (LrgEditorDestructionPanel *self)
{
	LrgEditorDestruction *d = sandbox (self);
	g_autoptr(GError)     error = NULL;

	if (d != NULL && previewing_node (self) && !lrg_editor_destruction_clear_anchors (d, &error))
		console (self, error->message);
	sync_widgets (self);
}

/* bake to fractures/<node>.rfracture in the project */
static void
do_bake (LrgEditorDestructionPanel *self)
{
	LrgEditorDestruction *d = sandbox (self);
	g_autoptr(GError)     error = NULL;
	g_autofree gchar     *rel = NULL;
	g_autofree gchar     *full = NULL;

	if (d == NULL || !previewing_node (self))
		return;
	/* a file name from the node's name (anything but letters, digits,
	 * '-' and '_' becomes '_') and the start of its guid, so two nodes
	 * of one name never share a file and a name never leaves fractures/ */
	{
		g_autofree gchar *safe = g_strdup (lrg_node_get_name (self->node) != NULL ? lrg_node_get_name (self->node)
		                                                                         : "node");
		gchar            *c;

		for (c = safe; *c != '\0'; c++)
			if (!g_ascii_isalnum (*c) && *c != '-' && *c != '_')
				*c = '_';
		rel = g_strdup_printf ("fractures/%s-%.8s.rfracture", *safe != '\0' ? safe : "node",
		                       lrg_node_get_guid (self->node));
	}
	full = g_build_filename (editor_app_base_dir (self->app) != NULL ? editor_app_base_dir (self->app) : ".", rel, NULL);
	if (!lrg_editor_destruction_bake (d, full, rel, &error))
		console (self, error->message);
	else
	{
		g_autofree gchar *msg = g_strdup_printf ("Baked %s", rel);

		console (self, msg);
	}
	sync_widgets (self);
}

static void
set_material (LrgEditorDestructionPanel *self,
              const gchar               *name)
{
	gint   index = component (self);
	GValue v = G_VALUE_INIT;

	if (index < 0)
		return;
	g_value_init (&v, G_TYPE_STRING);
	g_value_set_string (&v, name);
	lrg_editor_set_component_value (panel_editor (self), self->node, (guint) index, "material", &v, FALSE);
	g_value_unset (&v);
	/* a live preview follows */
	if (previewing_node (self))
		lrg_editor_destruction_preview (sandbox (self), lrg_node_get_guid (self->node), NULL);
	sync_widgets (self);
}

/* ==========================================================================
 * Chips
 * ========================================================================== */

#define CHIP(fn) \
	static void on_##fn (LrgWidget *chip, gpointer user_data) \
	{ \
		do_##fn (LRG_EDITOR_DESTRUCTION_PANEL (user_data)); \
	}

CHIP (make)
CHIP (preview)
CHIP (play)
CHIP (restore)
CHIP (stress)
CHIP (anchor_base)
CHIP (clear_anchors)
CHIP (bake)

static void
on_step (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorDestructionPanel *self = LRG_EDITOR_DESTRUCTION_PANEL (user_data);

	if (sandbox (self) != NULL && previewing_node (self))
		lrg_editor_destruction_step (sandbox (self), 6);
	sync_widgets (self);
}

static void
on_detonate (LrgWidget *chip,
             gpointer   user_data)
{
	LrgEditorDestructionPanel *self = LRG_EDITOR_DESTRUCTION_PANEL (user_data);

	lrg_editor_destruction_panel_set_detonate (self, !self->detonate);
}

static void
on_kind (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorDestructionPanel *self = LRG_EDITOR_DESTRUCTION_PANEL (user_data);

	self->kind = GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (chip), "kind"));
	sync_widgets (self);
}

static void
on_size (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorDestructionPanel *self = LRG_EDITOR_DESTRUCTION_PANEL (user_data);
	gint                       step = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (chip), "step"));

	/* each step doubles (or halves) the energy and grows the reach by a
	 * quarter, the way a bigger charge reaches further */
	self->energy = CLAMP (self->energy * (step > 0 ? 2.0 : 0.5), 1.0e3, 1.0e10);
	self->radius = CLAMP (self->radius * (step > 0 ? 1.25 : 0.8), 0.1, 20.0);
	sync_widgets (self);
}

static void
on_exploded (LrgWidget *chip,
             gpointer   user_data)
{
	LrgEditorDestructionPanel *self = LRG_EDITOR_DESTRUCTION_PANEL (user_data);
	LrgEditorDestruction      *d = sandbox (self);
	gint                       step = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (chip), "step"));

	if (d != NULL)
		lrg_editor_destruction_set_exploded (d, lrg_editor_destruction_get_exploded (d) + 0.25 * step);
	sync_widgets (self);
}

static void
on_material (LrgWidget *chip,
             gpointer   user_data)
{
	set_material (LRG_EDITOR_DESTRUCTION_PANEL (user_data), g_object_get_data (G_OBJECT (chip), "material"));
}

/* ==========================================================================
 * The viewport tool
 * ========================================================================== */

gboolean
lrg_editor_destruction_panel_get_detonate (LrgEditorDestructionPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION_PANEL (self), FALSE);
	return self->detonate;
}

void
lrg_editor_destruction_panel_set_detonate (LrgEditorDestructionPanel *self,
                                           gboolean                   on)
{
	g_return_if_fail (LRG_IS_EDITOR_DESTRUCTION_PANEL (self));
	follow (self);
	self->detonate = on && previewing_node (self);
	sync_widgets (self);
}

gboolean
lrg_editor_destruction_panel_viewport_press (LrgEditorDestructionPanel *self,
                                             const LrgEditorView       *view,
                                             gfloat                     u,
                                             gfloat                     v)
{
	LrgEditorDestruction *d;
	gfloat                o[3];
	gfloat                dir[3];
	gdouble               hit[3];
	gdouble               ddir[3];
	g_autoptr(GError)     error = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_DESTRUCTION_PANEL (self), FALSE);
	g_return_val_if_fail (view != NULL, FALSE);
	d = sandbox (self);
	if (!self->detonate || d == NULL || !lrg_editor_destruction_is_active (d))
		return FALSE;
	lrg_editor_view_get_ray (view, u, v, o, dir);
	if (!lrg_editor_destruction_pick (d, o, dir, hit))
		return TRUE;   /* a miss still belongs to the tool */
	ddir[0] = dir[0];
	ddir[1] = dir[1];
	ddir[2] = dir[2];
	if (lrg_editor_destruction_detonate (d, kinds[self->kind], hit, ddir, self->radius, self->energy, &error) == 0 &&
	    error != NULL)
		console (self, error->message);
	/* the result plays out */
	lrg_editor_destruction_set_playing (d, TRUE);
	sync_widgets (self);
	return TRUE;
}

/* ==========================================================================
 * Actions
 * ========================================================================== */

static void
a_show (gpointer data)
{
	LrgEditorDestructionPanel *self = data;

	if (self->app != NULL)
		editor_app_show_panel (self->app, LRG_EDITOR_DESTRUCTION_PANEL_ID);
}

#define ACTION(fn) \
	static void a_##fn (gpointer data) \
	{ \
		do_##fn (LRG_EDITOR_DESTRUCTION_PANEL (data)); \
	}

ACTION (make)
ACTION (preview)
ACTION (play)
ACTION (restore)
ACTION (stress)
ACTION (anchor_base)
ACTION (clear_anchors)
ACTION (bake)

static void
a_detonate (gpointer data)
{
	LrgEditorDestructionPanel *self = data;

	lrg_editor_destruction_panel_set_detonate (self, !self->detonate);
	a_show (self);
}

static gboolean
en_selected (gpointer data)
{
	LrgEditorDestructionPanel *self = data;

	follow (self);
	return self->node != NULL;
}

static gboolean
en_destructible (gpointer data)
{
	LrgEditorDestructionPanel *self = data;

	follow (self);
	return component (self) >= 0;
}

static gboolean
en_previewing (gpointer data)
{
	LrgEditorDestructionPanel *self = data;

	follow (self);
	return previewing_node (self);
}

static gboolean
ck_previewing (gpointer data)
{
	return en_previewing (data);
}

static gboolean
ck_detonate (gpointer data)
{
	return ((LrgEditorDestructionPanel *) data)->detonate;
}

static gboolean
ck_stress (gpointer data)
{
	LrgEditorDestruction *d = sandbox (data);

	return d != NULL && lrg_editor_destruction_get_stress_overlay (d);
}

/* destruction.show {detonate?}: raise the panel, optionally with the
 * Detonate tool on or off; returns the panel's state */
static JsonNode *
m_show (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorApp              *app = LRG_EDITOR_APP (user_data);
	LrgEditorDestructionPanel *self = lrg_editor_destruction_panel_find (app);
	JsonObject                *o;
	JsonNode                  *n;

	if (self == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "No Destruction panel");
		return NULL;
	}
	editor_app_show_panel (app, LRG_EDITOR_DESTRUCTION_PANEL_ID);
	if (params != NULL && json_object_has_member (params, "detonate"))
	{
		JsonNode *v = json_object_get_member (params, "detonate");

		if (!JSON_NODE_HOLDS_VALUE (v) || json_node_get_value_type (v) != G_TYPE_BOOLEAN)
		{
			g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS,
			                     "detonate must be true or false");
			return NULL;
		}
		lrg_editor_destruction_panel_set_detonate (self, json_node_get_boolean (v));
	}
	follow (self);
	o = json_object_new ();
	json_object_set_string_member (o, "node", self->node != NULL ? lrg_node_get_name (self->node) : NULL);
	json_object_set_boolean_member (o, "destructible", component (self) >= 0);
	json_object_set_boolean_member (o, "previewing", previewing_node (self));
	json_object_set_boolean_member (o, "detonate", self->detonate);
	json_object_set_string_member (o, "kind", kinds[self->kind]);
	json_object_set_double_member (o, "energy", self->energy);
	json_object_set_double_member (o, "radius", self->radius);
	n = json_node_new (JSON_NODE_OBJECT);
	json_node_take_object (n, o);
	return n;
}

/* ==========================================================================
 * GObject / widget
 * ========================================================================== */

static gboolean
lrg_editor_destruction_panel_step (LrgWidget *widget,
                                   gfloat     delta_time)
{
	LrgEditorDestructionPanel *self = LRG_EDITOR_DESTRUCTION_PANEL (widget);
	LrgWidgetClass            *parent = LRG_WIDGET_CLASS (lrg_editor_destruction_panel_parent_class);
	gboolean                   busy = parent->step != NULL && parent->step (widget, delta_time);
	LrgEditorDestruction      *d = sandbox (self);

	follow (self);
	/* a running preview (the app steps it every frame) keeps the panel's
	 * counts live */
	if (d != NULL && lrg_editor_destruction_get_playing (d))
		busy = TRUE;
	sync_widgets (self);
	return busy;
}

static void
lrg_editor_destruction_panel_layout_children (LrgContainer *container)
{
	LrgEditorDestructionPanel *self = LRG_EDITOR_DESTRUCTION_PANEL (container);

	editor_panel_fit_toolbar (self->header, lrg_widget_get_width (LRG_WIDGET (self)) - 16.0f);
	editor_panel_place_column (container, self->top, self->scroll, NULL);
	editor_panel_place_column (container, self->top, self->empty, NULL);
}

static void
lrg_editor_destruction_panel_dispose (GObject *object)
{
	LrgEditorDestructionPanel *self = LRG_EDITOR_DESTRUCTION_PANEL (object);

	if (self->app != NULL && g_object_get_data (G_OBJECT (self->app), PANEL_KEY) == self)
		g_object_set_data (G_OBJECT (self->app), PANEL_KEY, NULL);
	g_clear_weak_pointer (&self->app);
	self->top = NULL;
	G_OBJECT_CLASS (lrg_editor_destruction_panel_parent_class)->dispose (object);
}

static void
lrg_editor_destruction_panel_finalize (GObject *object)
{
	g_ptr_array_unref (LRG_EDITOR_DESTRUCTION_PANEL (object)->material_chips);
	G_OBJECT_CLASS (lrg_editor_destruction_panel_parent_class)->finalize (object);
}

static void
lrg_editor_destruction_panel_class_init (LrgEditorDestructionPanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_destruction_panel_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_destruction_panel_finalize;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_destruction_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_destruction_panel_layout_children;
}

static void
lrg_editor_destruction_panel_init (LrgEditorDestructionPanel *self)
{
	self->material_chips = g_ptr_array_new ();
	self->energy = 2.0e7;
	self->radius = 1.5;
}

static LrgWidget *
heading (const gchar *name,
         const gchar *text)
{
	LrgWidget *label = LRG_WIDGET (lrg_label_new (text));

	lrg_widget_set_name (label, name);
	lrg_widget_add_class (label, "heading");
	return label;
}

LrgEditorDestructionPanel *
lrg_editor_destruction_panel_new (LrgEditorApp *app)
{
	const LrgInsets            pad = { 8.0f, 6.0f, 8.0f, 4.0f };
	LrgEditorDestructionPanel *self;
	LrgEditorActions          *actions;
	const gchar *const        *presets = lrg_destruction_material_list_presets ();
	LrgWidget                 *row;
	LrgWidget                 *w;
	guint                      i;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);

	self = g_object_new (LRG_TYPE_EDITOR_DESTRUCTION_PANEL, NULL);
	lrg_widget_set_name (LRG_WIDGET (self), "destruction-panel");
	g_set_weak_pointer (&self->app, app);
	g_object_set_data (G_OBJECT (app), PANEL_KEY, self);

	/* header: title and the node */
	self->top = LRG_WIDGET (lrg_vbox_new ());
	lrg_widget_set_margin (self->top, &pad);
	row = LRG_WIDGET (lrg_hbox_new ());
	lrg_widget_set_name (row, "destruction-header");
	lrg_container_set_spacing (LRG_CONTAINER (row), 6.0f);
	self->header = row;
	w = add_to (row, lrg_label_new ("Destruction"));
	lrg_widget_add_class (w, "heading");
	lrg_widget_set_valign (w, LRG_ALIGN_CENTER);
	self->node_label = add_to (row, lrg_label_new (""));
	lrg_widget_set_name (LRG_WIDGET (self->node_label), "destruction-node");
	lrg_widget_add_class (LRG_WIDGET (self->node_label), "dim");
	lrg_widget_set_valign (LRG_WIDGET (self->node_label), LRG_ALIGN_CENTER);
	lrg_widget_set_fill_weight (LRG_WIDGET (self->node_label), 1.0f);
	add_to (self->top, row);
	lrg_container_add_child (LRG_CONTAINER (self), self->top);
	g_object_unref (self->top);

	self->content = LRG_WIDGET (lrg_vbox_new ());
	lrg_widget_set_name (self->content, "destruction-content");
	lrg_container_set_spacing (LRG_CONTAINER (self->content), 6.0f);
	lrg_widget_set_margin (self->content, &pad);
	self->make_chip = add_to (self->content, editor_chip_new ("destruction-make", LRG_ICON_PLUS, "Make Destructible",
	                                                          on_make, self));
	editor_chip_set_tint (self->make_chip, LRG_THEME_COLOR_ACCENT);

	self->settings = add_to (self->content, lrg_vbox_new ());
	lrg_container_set_spacing (LRG_CONTAINER (self->settings), 6.0f);

	/* materials, three to a row */
	add_to (self->settings, heading ("destruction-material-heading", "Material"));
	for (i = 0; presets[i] != NULL; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("destruction-material-%s", presets[i]);
		LrgWidget        *chip;

		if (i % 3 == 0)
			row = LRG_WIDGET (row_new (self->settings));
		chip = add_to (row, editor_chip_new (name, LRG_ICON_NONE, presets[i], on_material, self));
		g_object_set_data_full (G_OBJECT (chip), "material", g_strdup (presets[i]), g_free);
		g_ptr_array_add (self->material_chips, chip);
	}

	/* the sandbox */
	add_to (self->settings, heading ("destruction-preview-heading", "Preview"));
	row = LRG_WIDGET (row_new (self->settings));
	self->preview_chip = add_to (row, editor_chip_new ("destruction-preview", LRG_ICON_EYE, "Preview", on_preview, self));
	self->play_chip = add_to (row, editor_chip_new ("destruction-play", LRG_ICON_PLAY, "Play", on_play, self));
	add_to (row, editor_chip_new ("destruction-step", LRG_ICON_CHEVRON_RIGHT, "Step", on_step, self));
	add_to (row, editor_chip_new ("destruction-restore", LRG_ICON_REFRESH, "Restore", on_restore, self));

	/* the Detonate tool and its event */
	add_to (self->settings, heading ("destruction-detonate-heading", "Detonate"));
	row = LRG_WIDGET (row_new (self->settings));
	self->detonate_chip = add_to (row, editor_chip_new ("destruction-detonate", LRG_ICON_STAR, "Detonate Tool",
	                                                    on_detonate, self));
	editor_chip_set_tint (self->detonate_chip, LRG_THEME_COLOR_ACCENT);
	for (i = 0; i < N_KINDS; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("destruction-kind-%s", kinds[i]);

		self->kind_chips[i] = add_to (row, editor_chip_new (name, LRG_ICON_NONE, kind_labels[i], on_kind, self));
		g_object_set_data (G_OBJECT (self->kind_chips[i]), "kind", GUINT_TO_POINTER (i));
	}
	row = LRG_WIDGET (row_new (self->settings));
	w = add_to (row, editor_chip_new ("destruction-size-down", LRG_ICON_MINUS, NULL, on_size, self));
	g_object_set_data (G_OBJECT (w), "step", GINT_TO_POINTER (-1));
	self->size_label = add_to (row, lrg_label_new (""));
	lrg_widget_set_name (LRG_WIDGET (self->size_label), "destruction-size");
	lrg_widget_set_valign (LRG_WIDGET (self->size_label), LRG_ALIGN_CENTER);
	w = add_to (row, editor_chip_new ("destruction-size-up", LRG_ICON_PLUS, NULL, on_size, self));
	g_object_set_data (G_OBJECT (w), "step", GINT_TO_POINTER (1));

	/* views */
	add_to (self->settings, heading ("destruction-view-heading", "View"));
	row = LRG_WIDGET (row_new (self->settings));
	w = add_to (row, editor_chip_new ("destruction-exploded-down", LRG_ICON_MINUS, NULL, on_exploded, self));
	g_object_set_data (G_OBJECT (w), "step", GINT_TO_POINTER (-1));
	self->exploded_label = add_to (row, lrg_label_new (""));
	lrg_widget_set_valign (LRG_WIDGET (self->exploded_label), LRG_ALIGN_CENTER);
	w = add_to (row, editor_chip_new ("destruction-exploded-up", LRG_ICON_PLUS, NULL, on_exploded, self));
	g_object_set_data (G_OBJECT (w), "step", GINT_TO_POINTER (1));
	self->stress_chip = add_to (row, editor_chip_new ("destruction-stress", LRG_ICON_INFO, "Stress", on_stress, self));

	/* anchors and baking */
	add_to (self->settings, heading ("destruction-anchors-heading", "Anchors and baking"));
	row = LRG_WIDGET (row_new (self->settings));
	add_to (row, editor_chip_new ("destruction-anchor-base", LRG_ICON_LOCK, "Anchor Base", on_anchor_base, self));
	add_to (row, editor_chip_new ("destruction-anchor-clear", LRG_ICON_TRASH, "Clear Anchors", on_clear_anchors, self));
	add_to (row, editor_chip_new ("destruction-bake", LRG_ICON_DOWNLOAD, "Bake", on_bake, self));

	self->stats_label = add_to (self->settings, lrg_label_new (""));
	lrg_widget_set_name (LRG_WIDGET (self->stats_label), "destruction-stats");
	lrg_widget_add_class (LRG_WIDGET (self->stats_label), "dim");

	self->scroll = LRG_WIDGET (lrg_scroll_box_new ());
	lrg_scroll_box_set_child (LRG_SCROLL_BOX (self->scroll), self->content);
	g_object_unref (self->content);
	lrg_container_add_child (LRG_CONTAINER (self), self->scroll);
	g_object_unref (self->scroll);

	self->empty = LRG_WIDGET (lrg_vbox_new ());
	lrg_widget_set_margin (self->empty, &pad);
	add_to (self->empty, editor_panel_hint_new (
		"destruction-hint", "Select a cube node to make it destructible: pick its material, preview the fracture, "
		"blast, hammer or cut it with the Detonate tool, watch the stress, paint anchors and bake the fracture. "
		"The preview never changes the level."));
	lrg_container_add_child (LRG_CONTAINER (self), self->empty);
	g_object_unref (self->empty);

	/* every chip is an action */
	actions = lrg_editor_app_get_actions (app);
	lrg_editor_actions_add (actions, "destruction.show", "Destruction Panel", "View", NULL, a_show, NULL, NULL, self);
	lrg_editor_actions_add (actions, "destruction.make", "Make Destructible", "Destruction", NULL, a_make, en_selected,
	                        NULL, self);
	lrg_editor_actions_add (actions, "destruction.preview", "Destruction Preview", "Destruction", NULL, a_preview,
	                        en_destructible, ck_previewing, self);
	lrg_editor_actions_add (actions, "destruction.play", "Destruction Play", "Destruction", NULL, a_play, en_previewing,
	                        NULL, self);
	lrg_editor_actions_add (actions, "destruction.restore", "Destruction Restore", "Destruction", NULL, a_restore,
	                        en_previewing, NULL, self);
	lrg_editor_actions_add (actions, "destruction.detonate-tool", "Detonate Tool", "Destruction", NULL, a_detonate,
	                        en_previewing, ck_detonate, self);
	lrg_editor_actions_add (actions, "destruction.stress", "Stress Overlay", "Destruction", NULL, a_stress, NULL,
	                        ck_stress, self);
	lrg_editor_actions_add (actions, "destruction.anchor-base", "Anchor Base", "Destruction", NULL, a_anchor_base,
	                        en_previewing, NULL, self);
	lrg_editor_actions_add (actions, "destruction.clear-anchors", "Clear Anchors", "Destruction", NULL,
	                        a_clear_anchors, en_previewing, NULL, self);
	lrg_editor_actions_add (actions, "destruction.bake", "Bake Fracture", "Destruction", NULL, a_bake, en_previewing,
	                        NULL, self);

	if (app->server != NULL)
		lrg_editor_server_register_method (app->server, "destruction.show", m_show, app, NULL);

	follow (self);
	sync_widgets (self);
	return self;
}

LrgEditorDestructionPanel *
lrg_editor_destruction_panel_find (LrgEditorApp *app)
{
	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	return g_object_get_data (G_OBJECT (app), PANEL_KEY);
}
