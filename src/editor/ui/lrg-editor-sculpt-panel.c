/* lrg-editor-sculpt-panel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorSculptPanel: brushes, their settings and masks for the selected
 * mesh, and what the viewport does with the left button meanwhile.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-sculpt-panel.h"
#include "lrg-editor-app-private.h"
#include "lrg-editor-console-panel.h"
#include "../lrg-editor-sculptor-private.h"
#include "../lrg-editor-server-params-private.h"
#include "../../core/lrg-math3d.h"
#include "../../level/lrg-node.h"
#include "../../modelling/lrg-mesh-sculpt-private.h"
#include "../../ui/lrg-hbox.h"
#include "../../ui/lrg-label.h"
#include "../../ui/lrg-property-grid.h"
#include "../../ui/lrg-property-source.h"
#include "../../ui/lrg-scroll-box.h"
#include "../../ui/lrg-vbox.h"

#define PANEL_KEY      "lrg-editor-sculpt-panel"
#define CHIPS_A_ROW    (3)   /* as many as fit a narrow dock */
#define RING_SEGMENTS  (64)

typedef enum { MASK_CLEAR, MASK_FILL, MASK_INVERT, MASK_BLUR, MASK_GROW, MASK_SHRINK, N_MASK_OPS } MaskOp;

struct _LrgEditorSculptPanel
{
	LrgContainer        parent_instance;

	LrgEditorApp       *app;          /* weak */
	LrgNode            *node;         /* the selection when it shows a mesh, borrowed */
	gboolean            active;
	gboolean            stroking;
	LrgSculptComponent *stroke_comp;  /* while stroking */
	LrgNode            *stroke_node;  /* while stroking */

	gboolean            cursor_valid;
	LrgMeshPoint        cursor;       /* in the world */

	LrgWidget          *top;
	LrgWidget          *header;
	LrgLabel           *node_label;
	LrgWidget          *sculpt_chip;
	LrgWidget          *save_chip;
	LrgWidget          *scroll;
	LrgWidget          *brush_chips[LRG_SCULPT_N_BRUSHES];
	LrgWidget          *mirror_chips[3];
	LrgLabel           *stats_label;
	LrgPropertyGrid    *grid;
	LrgWidget          *empty;
};

G_DEFINE_FINAL_TYPE (LrgEditorSculptPanel, lrg_editor_sculpt_panel, LRG_TYPE_CONTAINER)

static gpointer
add_to (gpointer box,
        gpointer child)
{
	lrg_container_add_child (LRG_CONTAINER (box), LRG_WIDGET (child));
	g_object_unref (child);
	return child;
}

static LrgEditor *
panel_editor (LrgEditorSculptPanel *self)
{
	return self->app != NULL ? self->app->editor : NULL;
}

static LrgSculptSettings *
panel_settings (LrgEditorSculptPanel *self)
{
	return panel_editor (self) != NULL ? lrg_editor_sculptor_get_settings (panel_editor (self)) : NULL;
}

/* ==========================================================================
 * Following the selection
 * ========================================================================== */

static void
follow (LrgEditorSculptPanel *self)
{
	LrgEditor *editor = panel_editor (self);
	LrgNode   *node;

	self->node = NULL;
	if (editor == NULL)
		return;
	lrg_editor_sculptor_set_base_dir (editor, editor_app_base_dir (self->app));
	node = lrg_editor_selection_get_primary (lrg_editor_get_selection (editor));
	if (node != NULL && lrg_editor_sculptor_can_open (editor, node))
		self->node = node;
	if (self->node == NULL)
		self->cursor_valid = FALSE;
}

/* Tells why nothing may be changed or saved now. */
static gboolean
is_locked (LrgEditorSculptPanel *self)
{
	if (panel_editor (self) == NULL)
		return TRUE;
	if (!editor_sculptor_get_locked (panel_editor (self)))
		return FALSE;
	editor_app_notify (self->app, EDITOR_NOTIFY_WARNING, "Sculpt: stop playing first");
	return TRUE;
}

/* The sculpt of the selection, opened when it is not. */
static LrgSculptComponent *
open_node (LrgEditorSculptPanel *self)
{
	g_autoptr(GError)   error = NULL;
	LrgSculptComponent *comp;

	follow (self);
	if (self->node == NULL)
		return NULL;
	comp = lrg_editor_sculptor_open (panel_editor (self), self->node, &error);
	if (comp == NULL)
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "Sculpt: %s", error->message);
	return comp;
}

static void
sync_widgets (LrgEditorSculptPanel *self)
{
	LrgSculptSettings  *settings = panel_settings (self);
	LrgSculptComponent *comp;
	gboolean            shown = self->node != NULL && settings != NULL;
	g_autofree gchar   *text = NULL;
	gint                brush;
	guint               symmetry;
	guint               i;

	lrg_widget_set_visible (self->scroll, shown);
	lrg_widget_set_visible (self->empty, !shown);
	lrg_widget_set_visible (self->save_chip, shown);
	lrg_widget_set_visible (self->sculpt_chip, shown);
	lrg_label_set_text (self->node_label, self->node != NULL ? lrg_node_get_name (self->node) : "");
	if (!shown)
		return;
	g_object_get (settings, "brush", &brush, "symmetry", &symmetry, NULL);
	editor_chip_set_checked (self->sculpt_chip, self->active);
	editor_chip_set_badge (self->save_chip, lrg_editor_sculptor_is_dirty (panel_editor (self)) ? "*" : NULL);
	for (i = 0; i < LRG_SCULPT_N_BRUSHES; i++)
		editor_chip_set_checked (self->brush_chips[i], (gint) i == brush);
	for (i = 0; i < 3; i++)
		editor_chip_set_checked (self->mirror_chips[i], (symmetry & (1u << i)) != 0);
	comp = lrg_editor_sculptor_get_component (panel_editor (self), self->node);
	if (comp != NULL)
	{
		const LrgMeshData *mesh = lrg_mesh_sculpt_get_mesh (lrg_sculpt_component_get_sculpt (comp));

		text = g_strdup_printf ("%u vertices, %u triangles", lrg_mesh_data_get_n_vertices (mesh),
		                        lrg_mesh_data_get_n_triangles (mesh));
	}
	else
		text = g_strdup ("Not sculpted yet");
	lrg_label_set_text (self->stats_label, text);
}

/* ==========================================================================
 * Chips
 * ========================================================================== */

static void
on_brush (LrgWidget *chip,
          gpointer   user_data)
{
	LrgEditorSculptPanel *self = LRG_EDITOR_SCULPT_PANEL (user_data);

	if (panel_settings (self) != NULL && !self->stroking)
		g_object_set (panel_settings (self), "brush", GPOINTER_TO_INT (g_object_get_data (G_OBJECT (chip), "brush")),
		              NULL);
	sync_widgets (self);
}

static void
on_mirror (LrgWidget *chip,
           gpointer   user_data)
{
	LrgEditorSculptPanel *self = LRG_EDITOR_SCULPT_PANEL (user_data);
	guint                 symmetry;

	if (panel_settings (self) == NULL)
		return;
	g_object_get (panel_settings (self), "symmetry", &symmetry, NULL);
	symmetry ^= GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (chip), "bit"));
	g_object_set (panel_settings (self), "symmetry", symmetry, NULL);
	sync_widgets (self);
}

static void
do_mask (LrgEditorSculptPanel *self,
         MaskOp                op)
{
	LrgSculptComponent *comp;
	LrgMeshSculpt      *sculpt;

	if (self->stroking || is_locked (self) || (comp = open_node (self)) == NULL)
		return;
	sculpt = lrg_sculpt_component_get_sculpt (comp);
	switch (op)
	{
	case MASK_CLEAR:  lrg_mesh_sculpt_clear_mask (sculpt); break;
	case MASK_FILL:   lrg_mesh_sculpt_fill_mask (sculpt, 1.0f); break;
	case MASK_INVERT: lrg_mesh_sculpt_invert_mask (sculpt); break;
	case MASK_BLUR:   lrg_mesh_sculpt_blur_mask (sculpt, 1); break;
	case MASK_GROW:   lrg_mesh_sculpt_grow_mask (sculpt, 1); break;
	case MASK_SHRINK: lrg_mesh_sculpt_grow_mask (sculpt, -1); break;
	default:          break;
	}
	lrg_editor_sculptor_commit (panel_editor (self), self->node, "Sculpt Mask");
	sync_widgets (self);
}

static void
on_mask (LrgWidget *chip,
         gpointer   user_data)
{
	do_mask (LRG_EDITOR_SCULPT_PANEL (user_data), (MaskOp) GPOINTER_TO_INT (g_object_get_data (G_OBJECT (chip), "op")));
}

static void
on_sculpt (LrgWidget *chip,
           gpointer   user_data)
{
	LrgEditorSculptPanel *self = LRG_EDITOR_SCULPT_PANEL (user_data);

	lrg_editor_sculpt_panel_set_active (self, !self->active);
}

static void
do_save (LrgEditorSculptPanel *self)
{
	g_autoptr(GError) error = NULL;

	if (is_locked (self))
		return;
	follow (self);
	if (!lrg_editor_sculptor_save_all (panel_editor (self), &error))
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "Sculpt: %s", error->message);
	else
		editor_app_set_status (self->app, "Sculpts saved");
	sync_widgets (self);
}

static void
on_save (LrgWidget *chip,
         gpointer   user_data)
{
	do_save (LRG_EDITOR_SCULPT_PANEL (user_data));
}

/* ==========================================================================
 * Viewport
 * ========================================================================== */

gboolean
lrg_editor_sculpt_panel_get_active (LrgEditorSculptPanel *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_SCULPT_PANEL (self), FALSE);

	if (!self->active || self->app == NULL)
		return FALSE;
	if (self->stroking)
		return TRUE;
	follow (self);
	return self->node != NULL &&
	       (self->app->play == NULL || !lrg_editor_play_session_is_playing (self->app->play));
}

void
lrg_editor_sculpt_panel_set_active (LrgEditorSculptPanel *self,
                                    gboolean              active)
{
	g_return_if_fail (LRG_IS_EDITOR_SCULPT_PANEL (self));

	if (!active)
		lrg_editor_sculpt_panel_viewport_release (self, TRUE);
	self->active = active && !is_locked (self) && open_node (self) != NULL;
	self->cursor_valid = FALSE;
	sync_widgets (self);
}

/* The brush for a stroke: the shared one as the modifier keys change it. */
static LrgSculptSettings *
stroke_settings (LrgSculptSettings *shared,
                 LrgInputModifiers  mods)
{
	LrgSculptSettings *settings = lrg_sculpt_settings_copy (shared);
	gint               brush;
	gfloat             strength;

	g_object_get (settings, "brush", &brush, "strength", &strength, NULL);
	if ((mods & LRG_INPUT_MODIFIER_SHIFT) && brush != LRG_SCULPT_BRUSH_SMOOTH)
		g_object_set (settings, "brush", LRG_SCULPT_BRUSH_SMOOTH, "strength", fabsf (strength), NULL);
	else if (mods & LRG_INPUT_MODIFIER_CTRL)
		g_object_set (settings, "strength", -strength, NULL);
	return settings;
}

gboolean
lrg_editor_sculpt_panel_viewport_press (LrgEditorSculptPanel *self,
                                        const LrgEditorView  *view,
                                        gfloat                u,
                                        gfloat                v,
                                        gfloat                pressure,
                                        LrgInputModifiers     mods)
{
	g_autoptr(LrgSculptSettings) settings = NULL;
	LrgSculptComponent          *comp;
	gfloat                       from[3];
	gfloat                       way[3];

	g_return_val_if_fail (LRG_IS_EDITOR_SCULPT_PANEL (self), FALSE);
	g_return_val_if_fail (view != NULL, FALSE);

	/* while the level plays the button selects as usual */
	if (self->stroking || !lrg_editor_sculpt_panel_get_active (self) || editor_sculptor_get_locked (panel_editor (self)))
		return FALSE;
	lrg_editor_view_get_ray (view, u, v, from, way);
	/* opening may make a file and a step: not for a click beside the shape */
	if (!editor_sculptor_hits (panel_editor (self), self->node, from, way) || (comp = open_node (self)) == NULL)
		return FALSE;
	settings = stroke_settings (panel_settings (self), mods);
	lrg_sculpt_component_set_settings (comp, settings);
	if (!lrg_sculpt_component_begin_stroke (comp, from, way, pressure))
	{
		lrg_sculpt_component_set_settings (comp, panel_settings (self));
		return FALSE;
	}
	self->stroking = TRUE;
	self->stroke_comp = g_object_ref (comp);
	self->stroke_node = g_object_ref (self->node);
	return TRUE;
}

gboolean
lrg_editor_sculpt_panel_viewport_move (LrgEditorSculptPanel *self,
                                       const LrgEditorView  *view,
                                       gfloat                u,
                                       gfloat                v,
                                       gfloat                pressure)
{
	LrgSculptComponent *comp;
	gfloat              from[3];
	gfloat              way[3];
	gboolean            before;

	g_return_val_if_fail (LRG_IS_EDITOR_SCULPT_PANEL (self), FALSE);
	g_return_val_if_fail (view != NULL, FALSE);

	if (!lrg_editor_sculpt_panel_get_active (self))
		return FALSE;
	lrg_editor_view_get_ray (view, u, v, from, way);
	if (self->stroking)
	{
		comp = self->stroke_comp;
		lrg_sculpt_component_continue_stroke (comp, from, way, pressure);
	}
	else
		comp = lrg_editor_sculptor_get_component (panel_editor (self), self->node);
	before = self->cursor_valid;
	self->cursor_valid = comp != NULL && lrg_sculpt_component_pick (comp, from, way, &self->cursor);
	return before || self->cursor_valid || self->stroking;
}

gboolean
lrg_editor_sculpt_panel_viewport_release (LrgEditorSculptPanel *self,
                                          gboolean              commit)
{
	g_autoptr(LrgSculptComponent) comp = NULL;
	g_autoptr(LrgNode)            node = NULL;
	LrgMeshSculpt                *sculpt;
	gboolean                      running;

	g_return_val_if_fail (LRG_IS_EDITOR_SCULPT_PANEL (self), FALSE);

	if (!self->stroking)
		return FALSE;
	comp = g_steal_pointer (&self->stroke_comp);
	node = g_steal_pointer (&self->stroke_node);
	self->stroking = FALSE;
	sculpt = lrg_sculpt_component_get_sculpt (comp);
	/* undo from a menu ends a stroke too */
	running = sculpt->in_stroke;
	if (commit)
		lrg_sculpt_component_end_stroke (comp);
	else
		lrg_sculpt_component_cancel_stroke (comp);
	if (panel_settings (self) != NULL)
	{
		lrg_sculpt_component_set_settings (comp, panel_settings (self));
		if (running && commit)
			lrg_editor_sculptor_commit (panel_editor (self), node, "Sculpt");
	}
	sync_widgets (self);
	return TRUE;
}

void
lrg_editor_sculpt_panel_viewport_leave (LrgEditorSculptPanel *self)
{
	g_return_if_fail (LRG_IS_EDITOR_SCULPT_PANEL (self));

	self->cursor_valid = FALSE;
}

gboolean
lrg_editor_sculpt_panel_viewport_key (LrgEditorSculptPanel *self,
                                      GrlKey                key,
                                      LrgInputModifiers     mods)
{
	LrgSculptSettings *settings;
	const gchar       *name = (mods & LRG_INPUT_MODIFIER_SHIFT) ? "strength" : "radius";
	gfloat             value;

	g_return_val_if_fail (LRG_IS_EDITOR_SCULPT_PANEL (self), FALSE);

	if (key == GRL_KEY_ESCAPE && self->stroking)
	{
		lrg_editor_sculpt_panel_viewport_release (self, FALSE);
		editor_app_set_status (self->app, "Sculpt: stroke taken back");
		return TRUE;
	}
	if ((key != GRL_KEY_LEFT_BRACKET && key != GRL_KEY_RIGHT_BRACKET) || !lrg_editor_sculpt_panel_get_active (self))
		return FALSE;
	settings = panel_settings (self);
	g_object_get (settings, name, &value, NULL);
	value *= key == GRL_KEY_RIGHT_BRACKET ? 1.1f : 1.0f / 1.1f;
	value = mods & LRG_INPUT_MODIFIER_SHIFT ? CLAMP (value, -1.0f, 1.0f) : CLAMP (value, 1e-5f, 1e5f);
	g_object_set (settings, name, value, NULL);
	editor_app_set_status (self->app, "Brush %s %.3g", name, (gdouble) value);
	return TRUE;
}

/* A ring in the plane of the surface, in the space of the mesh so that a
 * scaled node shows what the brush reaches. */
static void
paint_ring (LrgPaintList        *list,
            const gfloat        *world,
            const LrgEditorView *view,
            const gfloat        *centre,
            const gfloat        *normal,
            gfloat               radius,
            gfloat               thickness,
            const GrlColor      *color,
            gfloat               ox,
            gfloat               oy,
            gfloat               scale)
{
	guint    least = 0;
	gfloat   side[3];
	gfloat   up[3];
	gfloat   length;
	gfloat   px = 0.0f;
	gfloat   py = 0.0f;
	gboolean before = FALSE;
	guint    i;
	guint    k;

	for (k = 1; k < 3; k++)
		if (fabsf (normal[k]) < fabsf (normal[least]))
			least = k;
	for (k = 0; k < 3; k++)
		side[k] = (k == least ? 1.0f : 0.0f) - normal[least] * normal[k];
	length = sqrtf (side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
	for (k = 0; k < 3; k++)
		side[k] /= MAX (length, 1e-6f);
	up[0] = normal[1] * side[2] - normal[2] * side[1];
	up[1] = normal[2] * side[0] - normal[0] * side[2];
	up[2] = normal[0] * side[1] - normal[1] * side[0];
	for (i = 0; i <= RING_SEGMENTS; i++)
	{
		gfloat   angle = 2.0f * (gfloat) G_PI * (gfloat) i / (gfloat) RING_SEGMENTS;
		gfloat   local[3];
		gfloat   at[3];
		gfloat   u;
		gfloat   v;
		gboolean ok;

		for (k = 0; k < 3; k++)
			local[k] = centre[k] + radius * (cosf (angle) * side[k] + sinf (angle) * up[k]);
		lrg_editor_math_transform_point (world, local, at);
		ok = lrg_editor_view_project (view, at, &u, &v, NULL);
		if (ok && before)
			lrg_paint_list_line (list, px, py, ox + u * scale, oy + v * scale, thickness, color);
		before = ok;
		px = ox + u * scale;
		py = oy + v * scale;
	}
}

guint
lrg_editor_sculpt_panel_paint_overlay (LrgEditorSculptPanel *self,
                                       LrgPaintList         *list,
                                       LrgTheme             *theme,
                                       const LrgEditorView  *view,
                                       gfloat                ox,
                                       gfloat                oy,
                                       gfloat                scale)
{
	LrgSculptComponent *comp;
	LrgNode            *node;
	GrlColor            color;
	gfloat              world[16];
	gfloat              centre[3];
	gfloat              normal[3];
	gfloat              radius;
	gfloat              strength;
	gfloat              length;
	guint               k;

	g_return_val_if_fail (LRG_IS_EDITOR_SCULPT_PANEL (self), 0);
	g_return_val_if_fail (list != NULL && view != NULL, 0);

	if (!self->cursor_valid || !lrg_editor_sculpt_panel_get_active (self))
		return 0;
	node = self->stroking ? self->stroke_node : self->node;
	comp = lrg_editor_sculptor_get_component (panel_editor (self), node);
	if (comp == NULL || !lrg_sculpt_component_world_to_local (comp, self->cursor.position, FALSE, centre) ||
	    !lrg_sculpt_component_world_to_local (comp, self->cursor.normal, TRUE, normal))
		return 0;
	length = sqrtf (normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
	if (!(length > 0.0f))
		return 0;
	for (k = 0; k < 3; k++)
		normal[k] /= length;
	g_object_get (lrg_sculpt_component_get_settings (comp), "radius", &radius, "strength", &strength, NULL);
	color = *lrg_theme_get_color (theme, strength < 0.0f ? LRG_THEME_COLOR_DANGER : LRG_THEME_COLOR_ACCENT);
	lrg_editor_node_get_world_matrix (node, world);
	paint_ring (list, world, view, centre, normal, radius, 2.0f, &color, ox, oy, scale);
	/* the inner ring shows the strength */
	color.a = (guint8) (color.a * 0.6f);
	paint_ring (list, world, view, centre, normal, radius * MIN (fabsf (strength), 1.0f), 1.0f, &color, ox, oy, scale);
	return 2;
}

/* ==========================================================================
 * IPC: sculpt.show; actions
 * ========================================================================== */

static JsonNode *
m_show (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorApp         *app = LRG_EDITOR_APP (user_data);
	LrgEditorSculptPanel *self = lrg_editor_sculpt_panel_find (app);
	JsonObject           *o;
	gboolean              active;

	if (self == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "No Sculpt panel");
		return NULL;
	}
	active = self->active;
	if (!sp_bool (params, "active", &active, error))
		return NULL;
	editor_app_show_panel (app, LRG_EDITOR_SCULPT_PANEL_ID);
	if (active != self->active)
		lrg_editor_sculpt_panel_set_active (self, active);
	follow (self);
	o = json_object_new ();
	json_object_set_string_member (o, "panel", LRG_EDITOR_SCULPT_PANEL_ID);
	json_object_set_boolean_member (o, "shown", editor_app_panel_is_shown (app, LRG_EDITOR_SCULPT_PANEL_ID));
	json_object_set_boolean_member (o, "active", lrg_editor_sculpt_panel_get_active (self));
	if (self->node != NULL)
		json_object_set_string_member (o, "node", lrg_node_get_guid (self->node));
	return sp_node (o);
}

static void
a_show (gpointer data)
{
	LrgEditorSculptPanel *self = LRG_EDITOR_SCULPT_PANEL (data);

	if (self->app != NULL)
		editor_app_show_panel (self->app, LRG_EDITOR_SCULPT_PANEL_ID);
}

static void
a_toggle (gpointer data)
{
	LrgEditorSculptPanel *self = LRG_EDITOR_SCULPT_PANEL (data);

	lrg_editor_sculpt_panel_set_active (self, !self->active);
	if (self->active)
		a_show (self);
}

static void
a_save (gpointer data)
{
	do_save (LRG_EDITOR_SCULPT_PANEL (data));
}

static gboolean
has_node (gpointer data)
{
	LrgEditorSculptPanel *self = LRG_EDITOR_SCULPT_PANEL (data);

	follow (self);
	return self->node != NULL;
}

static gboolean
is_active (gpointer data)
{
	return LRG_EDITOR_SCULPT_PANEL (data)->active;
}

/* ==========================================================================
 * GObject / widget
 * ========================================================================== */

static gboolean
lrg_editor_sculpt_panel_step (LrgWidget *widget,
                              gfloat     delta_time)
{
	LrgEditorSculptPanel *self = LRG_EDITOR_SCULPT_PANEL (widget);
	LrgWidgetClass       *parent = LRG_WIDGET_CLASS (lrg_editor_sculpt_panel_parent_class);
	gboolean              busy = parent->step != NULL && parent->step (widget, delta_time);

	follow (self);
	sync_widgets (self);
	return busy;
}

static void
lrg_editor_sculpt_panel_layout_children (LrgContainer *container)
{
	LrgEditorSculptPanel *self = LRG_EDITOR_SCULPT_PANEL (container);

	editor_panel_fit_toolbar (self->header, lrg_widget_get_width (LRG_WIDGET (self)) - 16.0f);
	editor_panel_place_column (container, self->top, self->scroll, NULL);
	editor_panel_place_column (container, self->top, self->empty, NULL);
}

static void
lrg_editor_sculpt_panel_dispose (GObject *object)
{
	LrgEditorSculptPanel *self = LRG_EDITOR_SCULPT_PANEL (object);

	if (self->app != NULL && g_object_get_data (G_OBJECT (self->app), PANEL_KEY) == self)
		g_object_set_data (G_OBJECT (self->app), PANEL_KEY, NULL);
	g_clear_weak_pointer (&self->app);
	g_clear_object (&self->stroke_comp);
	g_clear_object (&self->stroke_node);
	self->stroking = FALSE;
	self->top = NULL;

	G_OBJECT_CLASS (lrg_editor_sculpt_panel_parent_class)->dispose (object);
}

static void
lrg_editor_sculpt_panel_class_init (LrgEditorSculptPanelClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_sculpt_panel_dispose;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_sculpt_panel_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_sculpt_panel_layout_children;
}

static void
lrg_editor_sculpt_panel_init (LrgEditorSculptPanel *self)
{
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

static LrgWidget *
new_row (LrgWidget   *box,
         const gchar *name)
{
	LrgWidget *row = LRG_WIDGET (lrg_hbox_new ());

	if (name != NULL)
		lrg_widget_set_name (row, name);
	lrg_container_set_spacing (LRG_CONTAINER (row), 4.0f);
	return add_to (box, row);
}

/* "clay-strips" as a label: "Clay strips". */
static gchar *
label_of (const gchar *nick)
{
	gchar *label = g_strdelimit (g_strdup (nick), "-", ' ');

	label[0] = g_ascii_toupper (label[0]);
	return label;
}

/* The settings as the grid shows them: in groups, with the ranges a hand
 * wants rather than those the brush accepts. */
static void
describe_settings (LrgSculptSettings *settings)
{
	static const struct
	{
		const gchar *name;
		const gchar *group;
		const gchar *hint;
	} table[] = {
		{ "radius", "Brush", "range:0.001,10,0.005" },
		{ "strength", "Brush", "range:-1,1,0.01" },
		{ "falloff", "Brush", NULL },
		{ "auto-smooth", "Brush", "range:0,1,0.01" },
		{ "plane-offset", "Brush", "range:-1,1,0.01" },
		{ "height", "Brush", "range:0,10,0.005" },
		{ "front-only", "Brush", NULL },
		{ "one-set", "Brush", NULL },
		{ "face-set", "Brush", NULL },
		{ "detail", "Detail", "range:0,1,0.001" },
		{ "detail-mode", "Detail", NULL },
		{ "max-vertices", "Detail", NULL },
		{ "spacing", "Stroke", "range:0.01,2,0.01" },
		{ "stabilizer", "Stroke", "range:0,10,0.05" },
		{ "size-pressure", "Stroke", "range:0,1,0.01" },
		{ "strength-pressure", "Stroke", "range:0,1,0.01" },
		{ "pressure-curve", "Stroke", NULL },
		{ "radial-count", "Stroke", NULL },
		{ "radial-axis", "Stroke", NULL },
		{ "color-r", "Colour", "range:0,1,0.01" },
		{ "color-g", "Colour", "range:0,1,0.01" },
		{ "color-b", "Colour", "range:0,1,0.01" },
		{ "color-a", "Colour", "range:0,1,0.01" },
		{ "alpha", "Alpha", "asset:texture" },
		{ "alpha-scale", "Alpha", "range:0.01,10,0.01" },
		{ "alpha-angle", "Alpha", "range:-360,360,1" },
		{ "alpha-follow", "Alpha", NULL }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (table); i++)
	{
		GParamSpec *pspec = g_object_class_find_property (G_OBJECT_GET_CLASS (settings), table[i].name);

		g_param_spec_set_qdata (pspec, lrg_property_group_quark (), (gpointer) table[i].group);
		if (table[i].hint != NULL)
			g_param_spec_set_qdata (pspec, lrg_property_hint_quark (), (gpointer) table[i].hint);
	}
}

/* A new picture name is loaded at once. */
static void
on_alpha (LrgSculptSettings *settings,
          GParamSpec        *pspec,
          gpointer           user_data)
{
	LrgEditorSculptPanel *self = LRG_EDITOR_SCULPT_PANEL (user_data);
	g_autoptr(GError)     error = NULL;
	g_autofree gchar     *name = NULL;

	g_object_get (settings, "alpha", &name, NULL);
	if (name == NULL || *name == '\0')
		lrg_sculpt_settings_set_alpha (settings, NULL, 0, 0);
	else if (self->app != NULL && !lrg_sculpt_settings_load_alpha (settings, editor_app_base_dir (self->app), &error))
		editor_app_notify (self->app, EDITOR_NOTIFY_ERROR, "Sculpt: %s", error->message);
}

LrgEditorSculptPanel *
lrg_editor_sculpt_panel_new (LrgEditorApp *app)
{
	static const gchar *const          mask_names[N_MASK_OPS] = { "clear", "fill", "invert", "blur", "grow", "shrink" };
	const LrgInsets                    pad = { 8.0f, 6.0f, 8.0f, 4.0f };
	LrgEditorSculptPanel              *self;
	LrgEditorActions                  *actions;
	g_autoptr(LrgObjectPropertySource) source = NULL;
	LrgWidget                         *content;
	LrgWidget                         *row = NULL;
	LrgWidget                         *w;
	guint                              i;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);

	self = g_object_new (LRG_TYPE_EDITOR_SCULPT_PANEL, NULL);
	lrg_widget_set_name (LRG_WIDGET (self), "sculpt-panel");
	g_set_weak_pointer (&self->app, app);
	g_object_set_data (G_OBJECT (app), PANEL_KEY, self);

	/* Header: title, node, Sculpt, Save */
	self->top = LRG_WIDGET (lrg_vbox_new ());
	lrg_widget_set_name (self->top, "sculpt-top");
	lrg_widget_set_margin (self->top, &pad);
	self->header = new_row (self->top, "sculpt-header");
	w = add_to (self->header, lrg_label_new ("Sculpt"));
	lrg_widget_add_class (w, "heading");
	lrg_widget_set_valign (w, LRG_ALIGN_CENTER);
	self->node_label = add_to (self->header, lrg_label_new (""));
	lrg_widget_set_name (LRG_WIDGET (self->node_label), "sculpt-node");
	lrg_widget_add_class (LRG_WIDGET (self->node_label), "dim");
	lrg_widget_set_valign (LRG_WIDGET (self->node_label), LRG_ALIGN_CENTER);
	lrg_widget_set_fill_weight (LRG_WIDGET (self->node_label), 1.0f);
	self->sculpt_chip = add_to (self->header, editor_chip_new ("sculpt-active", LRG_ICON_EDIT, "Sculpt", on_sculpt, self));
	self->save_chip = add_to (self->header, editor_chip_new ("sculpt-save", LRG_ICON_DOWNLOAD, "Save", on_save, self));
	editor_chip_set_tint (self->save_chip, LRG_THEME_COLOR_ACCENT);
	lrg_container_add_child (LRG_CONTAINER (self), self->top);
	g_object_unref (self->top);

	content = LRG_WIDGET (lrg_vbox_new ());
	lrg_widget_set_name (content, "sculpt-content");
	lrg_container_set_spacing (LRG_CONTAINER (content), 6.0f);
	lrg_widget_set_margin (content, &pad);

	add_to (content, heading ("sculpt-brushes-heading", "Brushes"));
	for (i = 0; i < LRG_SCULPT_N_BRUSHES; i++)
	{
		const gchar      *nick = sp_nick (LRG_TYPE_SCULPT_BRUSH, (gint) i);
		g_autofree gchar *name = g_strdup_printf ("sculpt-brush-%s", nick);
		g_autofree gchar *label = label_of (nick);

		if (i % CHIPS_A_ROW == 0)
			row = new_row (content, NULL);
		self->brush_chips[i] = add_to (row, editor_chip_new (name, LRG_ICON_NONE, label, on_brush, self));
		editor_chip_set_compact (self->brush_chips[i], TRUE);
		g_object_set_data (G_OBJECT (self->brush_chips[i]), "brush", GINT_TO_POINTER ((gint) i));
	}

	row = new_row (content, "sculpt-mirror-row");
	w = add_to (row, lrg_label_new ("Mirror"));
	lrg_widget_add_class (w, "dim");
	lrg_widget_set_valign (w, LRG_ALIGN_CENTER);
	for (i = 0; i < 3; i++)
	{
		static const gchar *const names[] = { "sculpt-mirror-x", "sculpt-mirror-y", "sculpt-mirror-z" };
		static const gchar *const labels[] = { "X", "Y", "Z" };

		self->mirror_chips[i] = add_to (row, editor_chip_new (names[i], LRG_ICON_NONE, labels[i], on_mirror, self));
		g_object_set_data (G_OBJECT (self->mirror_chips[i]), "bit", GUINT_TO_POINTER (1u << i));
	}

	add_to (content, heading ("sculpt-mask-heading", "Mask"));
	for (i = 0; i < N_MASK_OPS; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("sculpt-mask-%s", mask_names[i]);
		g_autofree gchar *label = label_of (mask_names[i]);

		if (i % CHIPS_A_ROW == 0)
			row = new_row (content, NULL);
		w = add_to (row, editor_chip_new (name, LRG_ICON_NONE, label, on_mask, self));
		editor_chip_set_compact (w, TRUE);
		g_object_set_data (G_OBJECT (w), "op", GINT_TO_POINTER ((gint) i));
	}

	self->stats_label = add_to (content, lrg_label_new (""));
	lrg_widget_set_name (LRG_WIDGET (self->stats_label), "sculpt-stats");
	lrg_widget_add_class (LRG_WIDGET (self->stats_label), "dim");

	describe_settings (panel_settings (self));
	self->grid = lrg_property_grid_new ();
	lrg_widget_set_name (LRG_WIDGET (self->grid), "sculpt-grid");
	lrg_property_grid_set_label_width (self->grid, 120.0f);
	lrg_property_grid_set_show_filter (self->grid, FALSE);
	source = lrg_object_property_source_new (G_OBJECT (panel_settings (self)));
	/* these have buttons above */
	lrg_object_property_source_hide_property (source, "name");
	lrg_object_property_source_hide_property (source, "brush");
	lrg_object_property_source_hide_property (source, "symmetry");
	lrg_property_grid_set_source (self->grid, LRG_PROPERTY_SOURCE (source));
	add_to (content, self->grid);
	g_signal_connect_object (panel_settings (self), "notify::alpha", G_CALLBACK (on_alpha), self, 0);

	self->scroll = LRG_WIDGET (lrg_scroll_box_new ());
	lrg_widget_set_name (self->scroll, "sculpt-scroll");
	lrg_scroll_box_set_child (LRG_SCROLL_BOX (self->scroll), content);
	g_object_unref (content);
	lrg_container_add_child (LRG_CONTAINER (self), self->scroll);
	g_object_unref (self->scroll);

	self->empty = LRG_WIDGET (lrg_vbox_new ());
	lrg_widget_set_name (self->empty, "sculpt-empty");
	lrg_widget_set_margin (self->empty, &pad);
	add_to (self->empty, editor_panel_hint_new (
		"sculpt-hint", "Select a primitive or a mesh to sculpt it. The left button then works the surface, Ctrl "
		"turns the brush around, Shift smooths, [ and ] change its size. The shape is saved under sculpts/ with "
		"the level."));
	lrg_container_add_child (LRG_CONTAINER (self), self->empty);
	g_object_unref (self->empty);

	actions = lrg_editor_app_get_actions (app);
	lrg_editor_actions_add (actions, "sculpt.show", "Sculpt Panel", "View", NULL, a_show, NULL, NULL, self);
	lrg_editor_actions_add (actions, "sculpt.toggle", "Sculpt Selected Mesh", "Sculpt", NULL, a_toggle, has_node,
	                        is_active, self);
	lrg_editor_actions_add (actions, "sculpt.save", "Save Sculpts", "Sculpt", NULL, a_save, NULL, NULL, self);
	if (app->server != NULL)
		lrg_editor_server_register_method (app->server, "sculpt.show", m_show, app, NULL);

	follow (self);
	sync_widgets (self);
	return self;
}

LrgEditorSculptPanel *
lrg_editor_sculpt_panel_find (LrgEditorApp *app)
{
	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);

	return g_object_get_data (G_OBJECT (app), PANEL_KEY);
}
