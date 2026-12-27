/* lrg-canvas.c
 *
 * Copyright 2025-2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Root UI container: input dispatch (bubbling, pointer capture,
 * enter/leave, focus and gamepad navigation), the popup layer, layout,
 * animation stepping and paint-based rendering.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_UI

#include <math.h>
#include <string.h>
#include <raylib.h>

#include "lrg-canvas.h"
#include "lrg-canvas-private.h"
#include "lrg-widget-private.h"
#include "lrg-ui-actions.h"
#include "lrg-menu.h"
#include "../paint/lrg-paint-renderer.h"
#include "../paint/lrg-paint-icons.h"
#include "../tween/lrg-spring.h"
#include "../lrg-log.h"

/* Gap between an anchor and its popup */
#define POPUP_GAP (6.0f)

/* Margin popups keep from the canvas edge */
#define POPUP_EDGE (4.0f)

/* Touch: movement before a touch becomes a drag, and the hold time
 * that makes it a long press (right click) */
#define TOUCH_SLOP       (10.0f)
#define TOUCH_LONG_PRESS (0.5f)

typedef enum
{
	TOUCH_IDLE,     /* no finger down */
	TOUCH_PENDING,  /* one finger down, not moved past the slop yet */
	TOUCH_PAN,      /* a widget claimed the drag (PAN events) */
	TOUCH_MOUSE,    /* nobody claimed it: replayed as a mouse drag */
	TOUCH_PINCH,    /* two fingers: ZOOM events */
	TOUCH_DONE      /* gesture finished; wait for every finger to lift */
} TouchState;

/* A global key handler (_lrg_canvas_add_key_hook), e.g. a menu bar */
typedef struct
{
	GWeakRef          owner;
	LrgCanvasKeyHook  func;
} KeyHook;

/* A keyboard shortcut (lrg_canvas_add_shortcut) */
typedef struct
{
	GrlKey             key;
	LrgInputModifiers  mods;
	gchar             *accel;    /* as given, for get_accel_for_action */
	gchar             *action;   /* "prefix.action" */
	GVariant          *target;   /* owned, nullable */
	gint               priority; /* higher is tried first */
} Shortcut;

typedef struct
{
	LrgWidget *popup;     /* owned */
	LrgWidget *anchor;    /* owned, nullable */
	gboolean   modal;
	LrgSpring  veil;      /* modal backdrop fade, 0..1 */
	LrgSpring  close;     /* 1 while open, 0 when gone (closing ghosts) */
} PopupEntry;

/* A drag source armed by a press, waiting for its threshold */
typedef struct
{
	LrgWidget     *widget;   /* owned: the widget the source is attached to */
	LrgDragSource *source;   /* owned */
	gboolean       tried;    /* ::prepare already ran (and returned NULL) */
} PendingDrag;

/* Preview chip placement relative to the pointer */
#define DRAG_CHIP_OFFSET_X (14.0f)
#define DRAG_CHIP_OFFSET_Y (10.0f)

/* Where a cancelled press is released: far outside every widget, so
 * the pressed widget ends its press without a click */
#define DRAG_CANCEL_POS (-1.0e6f)

struct _LrgCanvas
{
	LrgContainer  parent_instance;

	gboolean      animating;        /* what the last update returned */

	/* Focus and pointer */
	LrgWidget    *focused_widget;   /* weak */
	LrgWidget    *hovered_widget;   /* weak */
	GPtrArray    *hover_path;       /* owned refs, target first */
	LrgWidget    *capture;          /* owned while a button is held */
	guint         capture_buttons;  /* LRG_CANVAS_BUTTON_MASK bits held on it */
	LrgWidget    *capture_popup;    /* owned: popup opened by the capture (it and the
	                                   popups above it get the pointer while over them) */
	LrgWidget    *context_menu;     /* owned LrgMenu for LrgWidget:context-menu */
	GPtrArray    *key_hooks;        /* KeyHook*, global keys (menu bar F10 / Alt) */
	LrgWidget    *pulse;            /* owned: activate press flash */
	gfloat        last_mouse_x;
	gfloat        last_mouse_y;
	gboolean      navigation_enabled;
	gboolean      paint_background;

	/* Popups */
	GArray       *popups;           /* PopupEntry, open */
	GArray       *closing;          /* PopupEntry, fading out */

	/* Overlay layer: above popups and their veils (toasts, HUD) */
	GPtrArray    *overlays;         /* owned refs */

	/* Rendering */
	LrgPaintList *paint;
	gdouble       clock;            /* seconds summed from update dt, drives effects */

	/* Touch gesture recogniser */
	TouchState    touch_state;
	gfloat        touch_start_x;
	gfloat        touch_start_y;
	gfloat        touch_last_x;
	gfloat        touch_last_y;
	gfloat        touch_held;
	gfloat        touch_vel_x;
	gfloat        touch_vel_y;
	gfloat        pinch_distance;
	LrgWidget    *pan_target;       /* owned while panning */

	/* Theme last laid out with, to re-layout on switches and edits */
	LrgTheme     *seen_theme;   /* weak */
	guint         seen_generation;

	/* Keyboard shortcuts and the root layout direction */
	GArray             *shortcuts;          /* Shortcut */
	LrgWidgetDirection  default_direction;

	/* Last frame's held buttons and modifiers (programmatic drags) */
	guint              buttons_down;
	LrgInputModifiers  modifiers;

	/*
	 * Drag and drop session. Pending: a press armed the drag sources of
	 * the pressed widget and its ancestors (innermost first) and waits
	 * for a threshold. Active: drag_payload is set; the pointer belongs
	 * to the session (no capture), drop_target is the accepted target
	 * under the pointer.
	 */
	GPtrArray         *drag_pending;        /* PendingDrag* */
	gfloat             drag_press_x;
	gfloat             drag_press_y;
	LrgDragPayload    *drag_payload;        /* owned while dragging */
	LrgDragSource     *drag_source;         /* owned, nullable */
	LrgWidget         *drag_source_widget;  /* owned, nullable */
	LrgDropTarget     *drop_target;         /* owned, nullable */
	LrgDragAction      drag_action;
	guint              drag_button;         /* button mask whose release drops */
	gboolean           drag_click_drop;     /* no button held: next press drops */
	gboolean           drag_ending;         /* drop / leave / end running */
	guint              drag_swallow;        /* releases to swallow after a click drop */
	gfloat             drag_x;
	gfloat             drag_y;
	LrgInputModifiers  drag_mods;
	LrgSpring          chip_x;
	LrgSpring          chip_y;
	LrgSpring          chip_appear;

	/* Phase timings for the UI inspector, measured only while enabled */
	gboolean      timing_enabled;
	gint64        step_us;
	gint64        layout_us;
	gint64        record_us;
};

G_DEFINE_FINAL_TYPE (LrgCanvas, lrg_canvas, LRG_TYPE_CONTAINER)

enum
{
	PROP_0,
	PROP_FOCUSED_WIDGET,
	PROP_HOVERED_WIDGET,
	PROP_NAVIGATION_ENABLED,
	PROP_PAINT_BACKGROUND,
	PROP_DEFAULT_DIRECTION,
	N_PROPS
};

enum
{
	SIGNAL_CANCEL,
	SIGNAL_POPUP_DISMISSED,
	SIGNAL_QUIT_REQUESTED,
	SIGNAL_DRAG_BEGIN,
	SIGNAL_DRAG_END,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

/* Process-wide pointer transform (window pixels -> canvas space) */
static LrgCanvasPointerTransform default_pointer_transform = NULL;
static gpointer                  default_pointer_transform_data = NULL;

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static void
shortcut_clear (gpointer data)
{
	Shortcut *sc = data;

	g_clear_pointer (&sc->accel, g_free);
	g_clear_pointer (&sc->action, g_free);
	g_clear_pointer (&sc->target, g_variant_unref);
}

static void
key_hook_free (gpointer data)
{
	KeyHook *h = data;

	g_weak_ref_clear (&h->owner);
	g_free (h);
}

static void
pending_drag_free (gpointer data)
{
	PendingDrag *p = data;

	g_clear_object (&p->widget);
	g_clear_object (&p->source);
	g_free (p);
}

static void
popup_entry_clear (gpointer data)
{
	PopupEntry *e = data;

	g_clear_object (&e->popup);
	g_clear_object (&e->anchor);
}

/* visible_chain: the widget and every ancestor are visible */
static gboolean
visible_chain (LrgWidget *widget)
{
	LrgWidget *w;

	for (w = widget; w != NULL; w = (LrgWidget *) lrg_widget_get_parent (w))
		if (!lrg_widget_get_visible (w))
			return FALSE;
	return TRUE;
}

static LrgWidget *
find_widget_at_point_recursive (LrgWidget *widget,
                                gfloat     x,
                                gfloat     y)
{
	LrgWidget *found = NULL;

	gboolean   inside;

	if (!lrg_widget_get_visible (widget) || !lrg_widget_get_enabled (widget))
		return NULL;

	/* Outside: only containers that let children overflow are searched */
	inside = lrg_widget_contains_point (widget, x, y);
	if (!inside && !(LRG_IS_CONTAINER (widget) &&
	                 lrg_container_get_overflow_hit_test (LRG_CONTAINER (widget))))
		return NULL;

	/* Children in reverse: the last painted is on top */
	if (LRG_IS_CONTAINER (widget))
	{
		GList *l;

		for (l = g_list_last (lrg_container_get_children (LRG_CONTAINER (widget)));
		     l != NULL && found == NULL; l = l->prev)
			found = find_widget_at_point_recursive (LRG_WIDGET (l->data), x, y);
	}

	if (found == NULL && (!inside || lrg_widget_get_pointer_transparent (widget)))
		return NULL;
	return found != NULL ? found : widget;
}

/* top_modal_index: index of the highest modal popup, or -1 */
static gint
top_modal_index (LrgCanvas *self)
{
	gint i;

	for (i = (gint) self->popups->len - 1; i >= 0; i--)
		if (g_array_index (self->popups, PopupEntry, i).modal)
			return i;
	return -1;
}

/*
 * dispatch_event:
 *
 * Delivers @event to @widget, then bubbles it up the ancestors until
 * one handles it. Bubbling stops below the canvas.
 */
static gboolean
dispatch_event (LrgCanvas  *self,
                LrgWidget  *widget,
                LrgUIEvent *event)
{
	LrgWidget *w;

	if (widget == NULL)
		return FALSE;

	lrg_ui_event_set_target (event, widget);
	lrg_ui_event_set_bubbling (event, FALSE);

	for (w = widget; w != NULL && w != LRG_WIDGET (self);
	     w = (LrgWidget *) lrg_widget_get_parent (w))
	{
		if (lrg_widget_handle_event (w, event))
			return TRUE;
		lrg_ui_event_set_bubbling (event, TRUE);
	}
	return FALSE;
}

/* send_direct: deliver to one widget without bubbling */
static void
send_direct (LrgWidget  *widget,
             LrgUIEvent *event)
{
	lrg_ui_event_set_target (event, widget);
	lrg_ui_event_set_bubbling (event, FALSE);
	lrg_widget_handle_event (widget, event);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_canvas_dispose (GObject *object)
{
	LrgCanvas *self = LRG_CANVAS (object);

	g_clear_weak_pointer (&self->focused_widget);
	g_clear_weak_pointer (&self->hovered_widget);
	g_clear_weak_pointer (&self->seen_theme);
	if (self->hover_path != NULL)
	{
		GPtrArray *left = self->hover_path;

		/* see update_hover() */
		self->hover_path = g_ptr_array_new_with_free_func (g_object_unref);
		g_ptr_array_unref (left);
	}
	g_clear_object (&self->capture);
	g_clear_object (&self->capture_popup);
	g_clear_object (&self->pulse);
	g_clear_object (&self->context_menu);
	if (self->key_hooks != NULL)
		g_ptr_array_set_size (self->key_hooks, 0);
	g_clear_object (&self->pan_target);
	if (self->drag_pending != NULL)
		g_ptr_array_set_size (self->drag_pending, 0);
	g_clear_pointer (&self->drag_payload, lrg_drag_payload_unref);
	g_clear_object (&self->drag_source);
	g_clear_object (&self->drag_source_widget);
	g_clear_object (&self->drop_target);
	if (self->popups != NULL)
		g_array_set_size (self->popups, 0);
	if (self->closing != NULL)
		g_array_set_size (self->closing, 0);
	if (self->overlays != NULL)
	{
		guint i;

		for (i = 0; i < self->overlays->len; i++)
			_lrg_widget_set_parent (g_ptr_array_index (self->overlays, i), NULL);
		g_ptr_array_set_size (self->overlays, 0);
	}

	G_OBJECT_CLASS (lrg_canvas_parent_class)->dispose (object);
}

static void
lrg_canvas_finalize (GObject *object)
{
	LrgCanvas *self = LRG_CANVAS (object);

	g_clear_pointer (&self->hover_path, g_ptr_array_unref);
	g_clear_pointer (&self->popups, g_array_unref);
	g_clear_pointer (&self->closing, g_array_unref);
	g_clear_pointer (&self->overlays, g_ptr_array_unref);
	g_clear_pointer (&self->shortcuts, g_array_unref);
	g_clear_pointer (&self->key_hooks, g_ptr_array_unref);
	g_clear_pointer (&self->drag_pending, g_ptr_array_unref);
	g_clear_object (&self->paint);

	G_OBJECT_CLASS (lrg_canvas_parent_class)->finalize (object);
}

static void
lrg_canvas_get_property (GObject    *object,
                         guint       prop_id,
                         GValue     *value,
                         GParamSpec *pspec)
{
	LrgCanvas *self = LRG_CANVAS (object);

	switch (prop_id)
	{
	case PROP_FOCUSED_WIDGET:
		g_value_set_object (value, self->focused_widget);
		break;
	case PROP_HOVERED_WIDGET:
		g_value_set_object (value, self->hovered_widget);
		break;
	case PROP_NAVIGATION_ENABLED:
		g_value_set_boolean (value, self->navigation_enabled);
		break;
	case PROP_PAINT_BACKGROUND:
		g_value_set_boolean (value, self->paint_background);
		break;
	case PROP_DEFAULT_DIRECTION:
		g_value_set_enum (value, self->default_direction);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_canvas_set_property (GObject      *object,
                         guint         prop_id,
                         const GValue *value,
                         GParamSpec   *pspec)
{
	LrgCanvas *self = LRG_CANVAS (object);

	switch (prop_id)
	{
	case PROP_NAVIGATION_ENABLED:
		lrg_canvas_set_navigation_enabled (self, g_value_get_boolean (value));
		break;
	case PROP_PAINT_BACKGROUND:
		lrg_canvas_set_paint_background (self, g_value_get_boolean (value));
		break;
	case PROP_DEFAULT_DIRECTION:
		lrg_canvas_set_default_direction (self, g_value_get_enum (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

/*
 * lrg_canvas_draw:
 *
 * Legacy immediate path: lay out, record and render in one go so
 * lrg_widget_draw (canvas) still shows the whole UI.
 */
static void
lrg_canvas_draw (LrgWidget *widget)
{
	lrg_canvas_render (LRG_CANVAS (widget));
}

/* lrg_canvas_paint: a nested canvas paints its children */
static void
lrg_canvas_paint (LrgWidget    *widget,
                  LrgPaintList *list)
{
	_lrg_container_default_paint (widget, list);
}

static void
lrg_canvas_class_init (LrgCanvasClass *klass)
{
	GObjectClass   *object_class = G_OBJECT_CLASS (klass);
	LrgWidgetClass *widget_class = LRG_WIDGET_CLASS (klass);

	object_class->dispose = lrg_canvas_dispose;
	object_class->finalize = lrg_canvas_finalize;
	object_class->get_property = lrg_canvas_get_property;
	object_class->set_property = lrg_canvas_set_property;

	widget_class->draw = lrg_canvas_draw;
	widget_class->paint = lrg_canvas_paint;

	/* Canvas children are positioned freely and popups are placed at
	 * their anchors: nothing for the generic RTL mirroring to do */
	lrg_widget_class_set_handles_direction (widget_class, TRUE);

	/**
	 * LrgCanvas:focused-widget:
	 *
	 * The widget that currently has keyboard focus.
	 */
	properties[PROP_FOCUSED_WIDGET] =
		g_param_spec_object ("focused-widget", NULL, NULL, LRG_TYPE_WIDGET,
		                     G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgCanvas:hovered-widget:
	 *
	 * The widget currently under the pointer.
	 */
	properties[PROP_HOVERED_WIDGET] =
		g_param_spec_object ("hovered-widget", NULL, NULL, LRG_TYPE_WIDGET,
		                     G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgCanvas:navigation-enabled:
	 *
	 * Whether arrow keys, Tab and the gamepad move focus.
	 */
	properties[PROP_NAVIGATION_ENABLED] =
		g_param_spec_boolean ("navigation-enabled", NULL, NULL, TRUE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
		                      G_PARAM_EXPLICIT_NOTIFY);
	/**
	 * LrgCanvas:paint-background:
	 *
	 * Whether the canvas fills itself with the theme's window colour.
	 */
	properties[PROP_PAINT_BACKGROUND] =
		g_param_spec_boolean ("paint-background", NULL, NULL, FALSE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
		                      G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgCanvas:default-direction:
	 *
	 * Layout direction of widgets that inherit theirs all the way to the
	 * root. %LRG_WIDGET_DIRECTION_LTR or %LRG_WIDGET_DIRECTION_RTL.
	 */
	properties[PROP_DEFAULT_DIRECTION] =
		g_param_spec_enum ("default-direction", NULL, NULL, LRG_TYPE_WIDGET_DIRECTION,
		                   LRG_WIDGET_DIRECTION_LTR,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgCanvas::quit-requested:
	 * @canvas: the canvas
	 *
	 * Emitted by the built-in "app.quit" action (e.g. bound to
	 * "<Ctrl>q"). The canvas does not own the window: the application
	 * connects this signal and closes its window or leaves its loop.
	 */
	signals[SIGNAL_QUIT_REQUESTED] =
		g_signal_new ("quit-requested", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 0);

	/**
	 * LrgCanvas::cancel:
	 * @canvas: the canvas
	 *
	 * Emitted when Escape / gamepad B is pressed, no widget handled
	 * %LRG_UI_EVENT_CANCEL and no popup was open to close. Games use it
	 * for "back" / pause.
	 */
	signals[SIGNAL_CANCEL] =
		g_signal_new ("cancel", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 0);

	/**
	 * LrgCanvas::popup-dismissed:
	 * @canvas: the canvas
	 * @popup: the popup that closed
	 *
	 * Emitted when a popup is dismissed.
	 */
	signals[SIGNAL_POPUP_DISMISSED] =
		g_signal_new ("popup-dismissed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 1, LRG_TYPE_WIDGET);

	/**
	 * LrgCanvas::drag-begin:
	 * @canvas: the canvas
	 * @payload: the payload being dragged
	 *
	 * Emitted when a drag and drop session starts, after the source's
	 * #LrgDragSource::drag-begin. Use it to reveal drop zones that are
	 * hidden otherwise.
	 */
	signals[SIGNAL_DRAG_BEGIN] =
		g_signal_new ("drag-begin", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 1,
		              LRG_TYPE_DRAG_PAYLOAD | G_SIGNAL_TYPE_STATIC_SCOPE);

	/**
	 * LrgCanvas::drag-end:
	 * @canvas: the canvas
	 * @payload: the payload that was dragged
	 * @dropped: %TRUE when a target took the drop
	 * @action: the action performed, %LRG_DRAG_ACTION_NONE if none
	 *
	 * Emitted when a drag and drop session ends, after the source's
	 * #LrgDragSource::drag-end.
	 */
	signals[SIGNAL_DRAG_END] =
		g_signal_new ("drag-end", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 3,
		              LRG_TYPE_DRAG_PAYLOAD | G_SIGNAL_TYPE_STATIC_SCOPE,
		              G_TYPE_BOOLEAN, LRG_TYPE_DRAG_ACTION);
}

static void
lrg_canvas_init (LrgCanvas *self)
{
	self->hover_path = g_ptr_array_new_with_free_func (g_object_unref);
	self->popups = g_array_new (FALSE, TRUE, sizeof (PopupEntry));
	g_array_set_clear_func (self->popups, popup_entry_clear);
	self->closing = g_array_new (FALSE, TRUE, sizeof (PopupEntry));
	g_array_set_clear_func (self->closing, popup_entry_clear);
	self->overlays = g_ptr_array_new_with_free_func (g_object_unref);
	self->paint = lrg_paint_list_new ();
	self->navigation_enabled = TRUE;
	self->last_mouse_x = -1.0f;
	self->last_mouse_y = -1.0f;
	self->shortcuts = g_array_new (FALSE, TRUE, sizeof (Shortcut));
	g_array_set_clear_func (self->shortcuts, shortcut_clear);
	self->key_hooks = g_ptr_array_new_with_free_func (key_hook_free);
	self->default_direction = LRG_WIDGET_DIRECTION_LTR;
	self->drag_pending = g_ptr_array_new_with_free_func (pending_drag_free);
	lrg_spring_init (&self->chip_x, 0.0f, LRG_MOTION_SNAPPY);
	lrg_spring_init (&self->chip_y, 0.0f, LRG_MOTION_SNAPPY);
	lrg_spring_init (&self->chip_appear, 0.0f, LRG_MOTION_SNAPPY);

	/* Built-in actions every UI can bind to: "app.quit", "ui.show" ... */
	{
		GActionGroup *app = _lrg_ui_actions_new_app_group (self);
		GActionGroup *ui = _lrg_ui_actions_new_ui_group (self);

		lrg_widget_insert_action_group (LRG_WIDGET (self), "app", app);
		lrg_widget_insert_action_group (LRG_WIDGET (self), "ui", ui);
		g_object_unref (app);
		g_object_unref (ui);
	}
}

LrgCanvas *
lrg_canvas_new (void)
{
	return g_object_new (LRG_TYPE_CANVAS, NULL);
}

void
lrg_canvas_set_default_pointer_transform (LrgCanvasPointerTransform transform,
                                          gpointer                  user_data)
{
	default_pointer_transform = transform;
	default_pointer_transform_data = user_data;
}

void
_lrg_canvas_apply_pointer_transform (gfloat *x,
                                     gfloat *y)
{
	if (default_pointer_transform != NULL)
		default_pointer_transform (x, y, default_pointer_transform_data);
}

gboolean
lrg_canvas_get_navigation_enabled (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), FALSE);

	return self->navigation_enabled;
}

void
lrg_canvas_set_navigation_enabled (LrgCanvas *self,
                                   gboolean   enabled)
{
	g_return_if_fail (LRG_IS_CANVAS (self));

	enabled = !!enabled;
	if (self->navigation_enabled == enabled)
		return;
	self->navigation_enabled = enabled;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_NAVIGATION_ENABLED]);
}

gboolean
lrg_canvas_get_paint_background (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), FALSE);

	return self->paint_background;
}

void
lrg_canvas_set_paint_background (LrgCanvas *self,
                                 gboolean   paint_background)
{
	g_return_if_fail (LRG_IS_CANVAS (self));

	paint_background = !!paint_background;
	if (self->paint_background == paint_background)
		return;
	self->paint_background = paint_background;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_PAINT_BACKGROUND]);
}

/* ==========================================================================
 * Hit testing
 * ========================================================================== */

LrgWidget *
lrg_canvas_widget_at_point (LrgCanvas *self,
                            gfloat     x,
                            gfloat     y)
{
	LrgWidget *hit;
	gint       i;
	gint       modal;

	g_return_val_if_fail (LRG_IS_CANVAS (self), NULL);

	/* The overlay layer is above everything, newest first */
	for (i = (gint) self->overlays->len - 1; i >= 0; i--)
	{
		hit = find_widget_at_point_recursive (g_ptr_array_index (self->overlays, i), x, y);
		if (hit != NULL)
			return hit;
	}

	/* Popups are next; the newest first */
	modal = top_modal_index (self);
	for (i = (gint) self->popups->len - 1; i >= 0; i--)
	{
		PopupEntry *e = &g_array_index (self->popups, PopupEntry, i);

		hit = find_widget_at_point_recursive (e->popup, x, y);
		if (hit != NULL)
			return hit;
		if (i == modal)
			return NULL;   /* a modal popup's veil swallows the rest */
	}

	hit = find_widget_at_point_recursive (LRG_WIDGET (self), x, y);
	return hit == LRG_WIDGET (self) ? NULL : hit;
}

/* ==========================================================================
 * Focus
 * ========================================================================== */

LrgWidget *
lrg_canvas_get_focused_widget (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), NULL);

	return self->focused_widget;
}

LrgWidget *
lrg_canvas_get_hovered_widget (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), NULL);

	return self->hovered_widget;
}

/*
 * set_focus:
 *
 * Moves focus, sending FOCUS_OUT / FOCUS_IN and maintaining the
 * FOCUSED and FOCUS_VISIBLE state flags. @visible is TRUE when focus
 * moved by keyboard or gamepad (the ring shows), FALSE for clicks.
 */
static void
set_focus (LrgCanvas *self,
           LrgWidget *widget,
           gboolean   visible)
{
	if (self->focused_widget == widget)
	{
		if (widget != NULL)
		{
			if (visible)
				lrg_widget_set_state_flags (widget, LRG_WIDGET_STATE_FOCUS_VISIBLE);
			else
				lrg_widget_unset_state_flags (widget, LRG_WIDGET_STATE_FOCUS_VISIBLE);
		}
		return;
	}

	if (self->focused_widget != NULL)
	{
		g_autoptr(LrgUIEvent) ev = lrg_ui_event_new_focus_out ();
		LrgWidget            *old = self->focused_widget;

		lrg_widget_unset_state_flags (old, LRG_WIDGET_STATE_FOCUSED |
		                                   LRG_WIDGET_STATE_FOCUS_VISIBLE);
		send_direct (old, ev);
	}

	g_set_weak_pointer (&self->focused_widget, widget);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_FOCUSED_WIDGET]);

	if (widget != NULL)
	{
		g_autoptr(LrgUIEvent) ev = lrg_ui_event_new_focus_in ();

		lrg_widget_set_state_flags (widget, LRG_WIDGET_STATE_FOCUSED |
		                                    (visible ? LRG_WIDGET_STATE_FOCUS_VISIBLE : 0));
		send_direct (widget, ev);
	}
}

void
lrg_canvas_set_focused_widget (LrgCanvas *self,
                               LrgWidget *widget)
{
	g_return_if_fail (LRG_IS_CANVAS (self));
	g_return_if_fail (widget == NULL || LRG_IS_WIDGET (widget));

	set_focus (self, widget, FALSE);
}

/* can_focus: focusable, enabled, visible all the way up, non-empty */
static gboolean
can_focus (LrgWidget *w)
{
	return lrg_widget_get_focusable (w) && lrg_widget_get_enabled (w) &&
	       lrg_widget_get_width (w) > 0.0f && lrg_widget_get_height (w) > 0.0f &&
	       visible_chain (w);
}

static void
collect_focusable (LrgWidget *widget,
                   GPtrArray *out)
{
	GList *l;

	if (!lrg_widget_get_visible (widget) || !lrg_widget_get_enabled (widget))
		return;
	if (can_focus (widget))
		g_ptr_array_add (out, widget);
	if (LRG_IS_CONTAINER (widget))
		for (l = lrg_container_get_children (LRG_CONTAINER (widget)); l != NULL; l = l->next)
			collect_focusable (LRG_WIDGET (l->data), out);
}

/* focus_scope: everything focusable that navigation may reach */
static GPtrArray *
focus_scope (LrgCanvas *self)
{
	GPtrArray *out = g_ptr_array_new ();
	gint       modal = top_modal_index (self);
	guint      i;

	if (modal >= 0)
	{
		collect_focusable (g_array_index (self->popups, PopupEntry, modal).popup, out);
		return out;
	}

	collect_focusable (LRG_WIDGET (self), out);
	for (i = 0; i < self->popups->len; i++)
		collect_focusable (g_array_index (self->popups, PopupEntry, i).popup, out);

	/* The canvas itself is never a focus target */
	g_ptr_array_remove (out, self);
	return out;
}

static void
center_of (LrgWidget *w,
           gfloat    *cx,
           gfloat    *cy)
{
	*cx = lrg_widget_get_world_x (w) + lrg_widget_get_width (w) * 0.5f;
	*cy = lrg_widget_get_world_y (w) + lrg_widget_get_height (w) * 0.5f;
}

gboolean
lrg_canvas_move_focus (LrgCanvas       *self,
                       LrgNavDirection  direction)
{
	g_autoptr(GPtrArray) scope = NULL;
	LrgWidget           *current;
	LrgWidget           *best = NULL;
	guint                i;

	g_return_val_if_fail (LRG_IS_CANVAS (self), FALSE);

	if (direction == LRG_NAV_DIRECTION_NONE)
		return FALSE;

	scope = focus_scope (self);
	if (scope->len == 0)
		return FALSE;

	current = self->focused_widget;
	if (current != NULL && !g_ptr_array_find (scope, current, NULL))
		current = NULL;

	if (direction == LRG_NAV_DIRECTION_NEXT || direction == LRG_NAV_DIRECTION_PREVIOUS)
	{
		guint idx = 0;

		/* Tab order: depth-first, wrapping */
		if (current == NULL)
			best = direction == LRG_NAV_DIRECTION_NEXT
			       ? g_ptr_array_index (scope, 0)
			       : g_ptr_array_index (scope, scope->len - 1);
		else
		{
			g_ptr_array_find (scope, current, &idx);
			if (direction == LRG_NAV_DIRECTION_NEXT)
				best = g_ptr_array_index (scope, (idx + 1) % scope->len);
			else
				best = g_ptr_array_index (scope, (idx + scope->len - 1) % scope->len);
		}
	}
	else if (current == NULL)
	{
		/* Nothing focused yet: any direction starts at the first */
		best = g_ptr_array_index (scope, 0);
	}
	else
	{
		gfloat ox;
		gfloat oy;
		gfloat best_score = G_MAXFLOAT;

		/* Spatial: nearest widget in the direction, in-line ones
		 * preferred (sideways distance costs double) */
		center_of (current, &ox, &oy);
		for (i = 0; i < scope->len; i++)
		{
			LrgWidget *w = g_ptr_array_index (scope, i);
			gfloat     cx;
			gfloat     cy;
			gfloat     primary;
			gfloat     sideways;
			gfloat     score;

			if (w == current)
				continue;
			center_of (w, &cx, &cy);

			switch (direction)
			{
			case LRG_NAV_DIRECTION_UP:
				primary = oy - cy;
				sideways = fabsf (cx - ox);
				break;
			case LRG_NAV_DIRECTION_DOWN:
				primary = cy - oy;
				sideways = fabsf (cx - ox);
				break;
			case LRG_NAV_DIRECTION_LEFT:
				primary = ox - cx;
				sideways = fabsf (cy - oy);
				break;
			case LRG_NAV_DIRECTION_RIGHT:
			default:
				primary = cx - ox;
				sideways = fabsf (cy - oy);
				break;
			}

			if (primary < 1.0f)
				continue;
			score = primary + sideways * 2.0f;
			if (score < best_score)
			{
				best_score = score;
				best = w;
			}
		}
	}

	if (best == NULL || best == self->focused_widget)
	{
		/* Still show where focus is so the user sees the edge */
		if (self->focused_widget != NULL)
			lrg_widget_set_state_flags (self->focused_widget, LRG_WIDGET_STATE_FOCUS_VISIBLE);
		return FALSE;
	}

	set_focus (self, best, TRUE);
	return TRUE;
}

gboolean
lrg_canvas_activate_focus (LrgCanvas *self)
{
	g_autoptr(LrgUIEvent) ev = NULL;
	LrgWidget            *target;

	g_return_val_if_fail (LRG_IS_CANVAS (self), FALSE);

	target = self->focused_widget;
	if (target == NULL)
		return FALSE;

	/* A one-frame press so the activation is felt (squash, colour) */
	g_clear_object (&self->pulse);
	self->pulse = g_object_ref (target);
	lrg_widget_set_state_flags (target, LRG_WIDGET_STATE_PRESSED | LRG_WIDGET_STATE_FOCUS_VISIBLE);

	ev = lrg_ui_event_new (LRG_UI_EVENT_ACTIVATE);
	return dispatch_event (self, target, ev);
}

/* cancel: Escape / gamepad B */
static void
cancel (LrgCanvas *self)
{
	g_autoptr(LrgUIEvent) ev = lrg_ui_event_new (LRG_UI_EVENT_CANCEL);
	LrgWidget            *target = self->focused_widget;

	if (target == NULL && self->popups->len > 0)
		target = lrg_canvas_get_top_popup (self);

	if (dispatch_event (self, target, ev))
		return;

	if (self->popups->len > 0)
	{
		lrg_canvas_dismiss_popup (self, lrg_canvas_get_top_popup (self));
		return;
	}

	g_signal_emit (self, signals[SIGNAL_CANCEL], 0);
}

/* ==========================================================================
 * Pointer
 * ========================================================================== */

/*
 * update_hover:
 *
 * Diffs the old and new hover paths (target and its ancestors):
 * widgets left get POINTER_LEAVE and lose HOVERED (innermost first),
 * widgets entered gain HOVERED and get POINTER_ENTER (outermost first).
 */
static void
update_hover (LrgCanvas *self,
              LrgWidget *target)
{
	g_autoptr(GPtrArray) path = g_ptr_array_new_with_free_func (g_object_unref);
	GPtrArray           *left;
	LrgWidget           *w;
	guint                i;
	gint                 k;

	for (w = target; w != NULL && w != LRG_WIDGET (self); w = (LrgWidget *) lrg_widget_get_parent (w))
		g_ptr_array_add (path, g_object_ref (w));

	for (i = 0; i < self->hover_path->len; i++)
	{
		LrgWidget *old = g_ptr_array_index (self->hover_path, i);

		if (!g_ptr_array_find (path, old, NULL))
		{
			g_autoptr(LrgUIEvent) ev = lrg_ui_event_new (LRG_UI_EVENT_POINTER_LEAVE);

			lrg_widget_unset_state_flags (old, LRG_WIDGET_STATE_HOVERED);
			send_direct (old, ev);
		}
	}

	for (k = (gint) path->len - 1; k >= 0; k--)
	{
		LrgWidget *nw = g_ptr_array_index (path, k);

		if (!g_ptr_array_find (self->hover_path, nw, NULL))
		{
			g_autoptr(LrgUIEvent) ev = lrg_ui_event_new (LRG_UI_EVENT_POINTER_ENTER);

			lrg_widget_set_state_flags (nw, LRG_WIDGET_STATE_HOVERED);
			send_direct (nw, ev);
		}
	}

	/* the new path is in place before the old one is let go: the last reference to a
	 * widget may be here, and what it does when it ends can lead back to us */
	left = self->hover_path;
	self->hover_path = g_steal_pointer (&path);
	g_ptr_array_unref (left);

	if (self->hovered_widget != target)
	{
		g_set_weak_pointer (&self->hovered_widget, target);
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_HOVERED_WIDGET]);
	}
}

/* focus_target_for: the widget a click focuses (nearest focusable) */
static LrgWidget *
focus_target_for (LrgCanvas *self,
                  LrgWidget *target)
{
	LrgWidget *w;

	for (w = target; w != NULL && w != LRG_WIDGET (self); w = (LrgWidget *) lrg_widget_get_parent (w))
		if (lrg_widget_get_focusable (w) && lrg_widget_get_enabled (w))
			return w;
	return NULL;
}

/* popup_index_of: index of the open popup containing @widget, or -1 */
static gint
popup_index_of (LrgCanvas *self,
                LrgWidget *widget)
{
	guint i;

	for (i = 0; widget != NULL && i < self->popups->len; i++)
	{
		LrgWidget *p = g_array_index (self->popups, PopupEntry, i).popup;

		if (widget == p || lrg_widget_is_ancestor (widget, p))
			return (gint) i;
	}
	return -1;
}

/* clear_capture: the pointer is free again */
static void
clear_capture (LrgCanvas *self)
{
	g_clear_object (&self->capture);
	g_clear_object (&self->capture_popup);
	self->capture_buttons = 0;
}

/*
 * pointer_target:
 *
 * Where pointer moves and releases go. Without a capture: the widget
 * under the pointer. With one: the capture, except while the capture
 * opened a popup during the press (a context menu, a menu bar title):
 * then that popup, and every popup stacked above it (submenus), get
 * the pointer while it is over them, so press-drag-release picks a
 * row in one gesture. Elsewhere the capture keeps it (a menu bar still
 * sees the drag move to another title).
 */
static LrgWidget *
pointer_target (LrgCanvas *self,
                LrgWidget *hit)
{
	if (self->capture == NULL)
		return hit;

	if (self->capture_popup != NULL)
	{
		gint base = popup_index_of (self, self->capture_popup);

		if (base < 0)
			g_clear_object (&self->capture_popup);
		else if (popup_index_of (self, hit) >= base)
			return hit;
	}
	return self->capture;
}

/* ==========================================================================
 * Drag and drop session
 *
 * A left (or the source's) press over a widget arms the drag sources
 * of that widget and its ancestors (drag_arm). Normal press delivery
 * goes on meanwhile. Once the pointer has moved past a source's
 * threshold, its ::prepare is asked for a payload (innermost source
 * first); the first payload starts the drag (start_drag): the pressed
 * widget gets a cancelled release, the session takes over the pointer,
 * every move hit-tests drop targets (drag_update) and the release
 * drops (drag_finish). Escape, the cancel flag or a lost button
 * cancel. The preview chip and target highlight are painted on top of
 * everything by paint_drag().
 * ========================================================================== */

static void drag_finish (LrgCanvas *self,
                         gboolean   try_drop);

/* drag_clear_pending: forget the sources a press armed */
static void
drag_clear_pending (LrgCanvas *self)
{
	if (self->drag_pending != NULL)
		g_ptr_array_set_size (self->drag_pending, 0);
}

/*
 * drag_arm:
 *
 * A press of the buttons in @pressed at (@x, @y) on @hit: collect the
 * drag sources of @hit and its ancestors that start drags with one of
 * those buttons, innermost first.
 */
static void
drag_arm (LrgCanvas *self,
          LrgWidget *hit,
          guint      pressed,
          gfloat     x,
          gfloat     y)
{
	LrgWidget *w;

	drag_clear_pending (self);
	for (w = hit; w != NULL && w != LRG_WIDGET (self); w = (LrgWidget *) lrg_widget_get_parent (w))
	{
		GPtrArray *sources = _lrg_widget_peek_drag_sources (w);
		guint      i;

		for (i = 0; sources != NULL && i < sources->len; i++)
		{
			LrgDragSource *src = g_ptr_array_index (sources, i);
			PendingDrag   *p;

			if ((pressed & LRG_CANVAS_BUTTON_MASK (lrg_drag_source_get_button (src))) == 0)
				continue;
			p = g_new0 (PendingDrag, 1);
			p->widget = g_object_ref (w);
			p->source = g_object_ref (src);
			g_ptr_array_add (self->drag_pending, p);
		}
	}
	self->drag_press_x = x;
	self->drag_press_y = y;
}

/*
 * cancel_press:
 *
 * The drag takes the pointer away from the pressed widget. It gets a
 * release of every captured button far outside its bounds (bubbling,
 * like the press did), which every widget treats as "pressed, then
 * dragged off": no click, no activation. lrg_canvas_is_dragging() is
 * already TRUE when it arrives, for widgets that want to tell.
 */
static void
cancel_press (LrgCanvas *self)
{
	static const GrlMouseButton buttons[] = {
		GRL_MOUSE_BUTTON_LEFT,
		GRL_MOUSE_BUTTON_RIGHT,
		GRL_MOUSE_BUTTON_MIDDLE
	};
	g_autoptr(LrgWidget) pressed = NULL;
	guint                held;
	guint                i;

	if (self->capture == NULL)
		return;

	pressed = g_object_ref (self->capture);
	held = self->capture_buttons;
	clear_capture (self);
	lrg_widget_unset_state_flags (pressed, LRG_WIDGET_STATE_PRESSED);

	for (i = 0; i < G_N_ELEMENTS (buttons); i++)
	{
		g_autoptr(LrgUIEvent) ev = NULL;

		if ((held & LRG_CANVAS_BUTTON_MASK (buttons[i])) == 0)
			continue;
		ev = lrg_ui_event_new_mouse_button (LRG_UI_EVENT_MOUSE_BUTTON_UP, (gint) buttons[i],
		                                    DRAG_CANCEL_POS, DRAG_CANCEL_POS);
		lrg_ui_event_set_modifiers (ev, self->modifiers);
		dispatch_event (self, pressed, ev);
	}
}

/*
 * find_drop_target:
 *
 * The drop target for a drop at (@x, @y): walk up from the widget
 * under the pointer (the canvas itself when nothing is there and no
 * modal popup swallows the point) and take the first target whose
 * types and actions match and whose ::accept agrees. The current
 * target is not asked again. Hidden and disabled widgets are never
 * hit, so their targets are skipped.
 */
static LrgDropTarget *
find_drop_target (LrgCanvas *self,
                  gfloat     x,
                  gfloat     y)
{
	LrgWidget *start;
	LrgWidget *w;

	start = lrg_canvas_widget_at_point (self, x, y);
	if (start == NULL)
	{
		if (top_modal_index (self) >= 0 || !lrg_widget_contains_point (LRG_WIDGET (self), x, y))
			return NULL;
		start = LRG_WIDGET (self);
	}

	for (w = start; w != NULL; w = (LrgWidget *) lrg_widget_get_parent (w))
	{
		GPtrArray *targets = _lrg_widget_peek_drop_targets (w);
		guint      i;

		for (i = 0; targets != NULL && i < targets->len; i++)
		{
			LrgDropTarget *t = g_ptr_array_index (targets, i);

			if (t == self->drop_target)
				return t;
			if (!lrg_drop_target_matches (t, self->drag_payload))
				continue;
			if (_lrg_drop_target_accept (t, self->drag_payload))
				return t;

			/* A handler may have cancelled the drag */
			if (self->drag_payload == NULL)
				return NULL;
		}
		if (w == LRG_WIDGET (self))
			break;
	}
	return NULL;
}

/*
 * drag_update:
 *
 * The pointer (or the modifiers) changed during a drag: move the chip,
 * find the target, send leave / enter on a change and motion to the
 * current one, which settles the action.
 */
static void
drag_update (LrgCanvas         *self,
             gfloat             x,
             gfloat             y,
             LrgInputModifiers  mods)
{
	g_autoptr(LrgDragPayload) payload = NULL;
	LrgDropTarget            *found;

	if (self->drag_payload == NULL || self->drag_ending)
		return;

	payload = lrg_drag_payload_ref (self->drag_payload);
	self->drag_x = x;
	self->drag_y = y;
	self->drag_mods = mods;
	lrg_spring_set_target (&self->chip_x, x);
	lrg_spring_set_target (&self->chip_y, y);

	found = find_drop_target (self, x, y);
	if (self->drag_payload != payload)
		return;   /* cancelled from ::accept */

	/* Target change: leave the old one, enter the new one */
	if (found != self->drop_target)
	{
		g_autoptr(LrgDropTarget) old = g_steal_pointer (&self->drop_target);

		self->drag_action = LRG_DRAG_ACTION_NONE;
		if (old != NULL)
			_lrg_drop_target_leave (old);
		if (self->drag_payload != payload)
			return;
		if (found != NULL)
		{
			self->drop_target = g_object_ref (found);
			_lrg_drop_target_enter (found, payload, x, y);
			if (self->drag_payload != payload)
				return;
		}
	}

	/* Motion settles the action for a drop here */
	if (self->drop_target != NULL)
	{
		g_autoptr(LrgDropTarget) t = g_object_ref (self->drop_target);
		LrgDragAction            allowed;
		LrgDragAction            proposed;
		LrgDragAction            action;

		allowed = (LrgDragAction) (lrg_drag_payload_get_actions (payload) &
		                           lrg_drop_target_get_actions (t));
		proposed = lrg_drag_action_from_modifiers (mods, allowed,
		                                           lrg_drop_target_get_preferred_action (t));
		action = (LrgDragAction) _lrg_drop_target_motion (t, payload, x, y, (guint) proposed);
		if (self->drag_payload == payload && self->drop_target == t)
			self->drag_action = action;
	}
	else
	{
		self->drag_action = LRG_DRAG_ACTION_NONE;
	}
}

/*
 * start_drag:
 * @payload: (transfer full): the payload
 *
 * Starts the session: cancel the press, take the pointer, show the
 * chip, announce the drag, then look for a target under the pointer.
 */
static void
start_drag (LrgCanvas      *self,
            LrgWidget      *source_widget,
            LrgDragSource  *source,
            LrgDragPayload *payload,
            gfloat          x,
            gfloat          y,
            guint           button_mask,
            gboolean        click_drop)
{
	g_autoptr(LrgDragPayload) keep = lrg_drag_payload_ref (payload);

	drag_clear_pending (self);

	self->drag_payload = payload;
	if (source_widget != NULL && lrg_drag_payload_get_source (payload) == NULL)
		lrg_drag_payload_set_source (payload, source_widget);
	g_set_object (&self->drag_source, source);
	g_set_object (&self->drag_source_widget, source_widget);
	self->drag_action = LRG_DRAG_ACTION_NONE;
	self->drag_button = button_mask;
	self->drag_click_drop = click_drop;
	self->drag_swallow = 0;
	self->drag_x = x;
	self->drag_y = y;
	self->drag_mods = self->modifiers;

	/* The chip appears at the pointer and follows it with a spring */
	lrg_spring_set_motion (&self->chip_x, LRG_MOTION_SNAPPY);
	lrg_spring_set_motion (&self->chip_y, LRG_MOTION_SNAPPY);
	lrg_spring_snap (&self->chip_x, x);
	lrg_spring_snap (&self->chip_y, y);
	lrg_spring_snap (&self->chip_appear, 0.0f);
	lrg_spring_set_target (&self->chip_appear, 1.0f);

	/* The pressed widget lets go without a click */
	cancel_press (self);

	g_debug ("drag of %s started at (%.1f, %.1f)",
	         lrg_drag_payload_get_content_type (payload), x, y);

	if (source != NULL)
		_lrg_drag_source_begin (source, payload);
	if (self->drag_payload == keep)
		g_signal_emit (self, signals[SIGNAL_DRAG_BEGIN], 0, payload);
	if (self->drag_payload == keep)
		drag_update (self, x, y, self->modifiers);
}

/*
 * drag_check_threshold:
 *
 * The pointer moved while sources are armed. Each source whose
 * threshold is crossed is asked for a payload, innermost first; the
 * first payload starts the drag.
 */
static void
drag_check_threshold (LrgCanvas *self,
                      gfloat     x,
                      gfloat     y)
{
	gfloat dist;
	guint  i;
	guint  untried = 0;

	/* The press ended (or never captured): nothing to drag */
	if (self->capture == NULL)
	{
		drag_clear_pending (self);
		return;
	}

	dist = hypotf (x - self->drag_press_x, y - self->drag_press_y);
	for (i = 0; i < self->drag_pending->len; i++)
	{
		PendingDrag            *p = g_ptr_array_index (self->drag_pending, i);
		g_autoptr(LrgWidget)     widget = NULL;
		g_autoptr(LrgDragSource) source = NULL;
		LrgDragPayload          *payload;

		if (p->tried)
			continue;
		if (dist <= lrg_drag_source_get_threshold (p->source) ||
		    lrg_drag_source_get_widget (p->source) != p->widget)
		{
			untried++;
			continue;
		}

		p->tried = TRUE;
		widget = g_object_ref (p->widget);
		source = g_object_ref (p->source);
		payload = _lrg_drag_source_prepare (source, self->drag_press_x, self->drag_press_y);
		if (payload != NULL)
		{
			start_drag (self, widget, source, payload, x, y,
			            LRG_CANVAS_BUTTON_MASK (lrg_drag_source_get_button (source)), FALSE);
			return;
		}

		/* A handler may have released the press or cleared the list */
		if (self->drag_pending->len == 0 || self->capture == NULL)
		{
			drag_clear_pending (self);
			return;
		}
	}

	/* Every source declined: the press is an ordinary press */
	if (untried == 0)
		drag_clear_pending (self);
}

/*
 * drag_finish:
 *
 * Ends the session. With @try_drop and an accepted target that settled
 * on an action, ::drop runs; the target then gets ::leave, the source
 * ::drag-end and the canvas ::drag-end. Re-entrant calls (a ::drop
 * handler cancelling) are ignored.
 */
static void
drag_finish (LrgCanvas *self,
             gboolean   try_drop)
{
	g_autoptr(LrgDragPayload) payload = NULL;
	g_autoptr(LrgDragSource)  source = NULL;
	g_autoptr(LrgWidget)      source_widget = NULL;
	g_autoptr(LrgDropTarget)  target = NULL;
	gboolean                  dropped = FALSE;
	LrgDragAction             action = LRG_DRAG_ACTION_NONE;

	if (self->drag_payload == NULL || self->drag_ending)
		return;

	self->drag_ending = TRUE;
	payload = lrg_drag_payload_ref (self->drag_payload);
	target = self->drop_target != NULL ? g_object_ref (self->drop_target) : NULL;

	/* Drop, then leave, while the session still looks active */
	if (try_drop && target != NULL && self->drag_action != LRG_DRAG_ACTION_NONE)
	{
		action = self->drag_action;
		dropped = _lrg_drop_target_drop (target, payload, self->drag_x, self->drag_y);
		if (!dropped)
			action = LRG_DRAG_ACTION_NONE;
	}
	if (target != NULL)
		_lrg_drop_target_leave (target);

	g_debug ("drag of %s ended: %s", lrg_drag_payload_get_content_type (payload),
	         dropped ? "dropped" : "cancelled");

	/* Tear the session down before telling the source */
	source = g_steal_pointer (&self->drag_source);
	source_widget = g_steal_pointer (&self->drag_source_widget);
	g_clear_object (&self->drop_target);
	g_clear_pointer (&self->drag_payload, lrg_drag_payload_unref);
	self->drag_action = LRG_DRAG_ACTION_NONE;
	self->drag_button = 0;
	self->drag_click_drop = FALSE;
	lrg_spring_snap (&self->chip_appear, 0.0f);
	self->drag_ending = FALSE;

	if (source != NULL)
		_lrg_drag_source_end (source, payload, dropped, (guint) action);
	g_signal_emit (self, signals[SIGNAL_DRAG_END], 0, payload, dropped, action);
}

/*
 * drag_filter_frame:
 *
 * Runs first in every frame of a drag: Escape and the cancel flag are
 * taken out of the frame (nobody else sees them) and cancel the drag;
 * so does the drag button no longer being held without a release.
 */
static void
drag_filter_frame (LrgCanvas      *self,
                   LrgCanvasInput *frame)
{
	LrgCanvasInputEvent event;
	gboolean            escape = frame->cancel;
	guint               n = lrg_canvas_input_get_n_events (frame);
	guint               i = 0;

	while (i < n && lrg_canvas_input_get_event (frame, i, &event))
	{
		if (event.type == LRG_CANVAS_INPUT_EVENT_KEY && event.key == GRL_KEY_ESCAPE)
		{
			escape = TRUE;
			lrg_canvas_input_remove_event (frame, i);
			n--;
		}
		else
			i++;
	}
	frame->cancel = FALSE;

	if (escape)
	{
		lrg_canvas_cancel_drag (self);
		return;
	}

	if (!self->drag_click_drop &&
	    (frame->buttons_down & self->drag_button) == 0 &&
	    (frame->buttons_released & self->drag_button) == 0)
	{
		g_debug ("drag button lost without a release: cancelling the drag");
		lrg_canvas_cancel_drag (self);
	}
}

/*
 * paint_drag:
 *
 * The default target highlight (an accent wash and outline over the
 * target widget) and the preview chip: a POPUP-coloured pill with a
 * soft shadow, the payload's icon and label and an action badge (+ for
 * COPY, an arrow for LINK). The chip sits below-right of the pointer
 * (below-left in RTL), fades a little while no target would take it,
 * and pops in with the appear spring.
 */
static void
paint_drag (LrgCanvas *self)
{
	LrgWidget      *root = LRG_WIDGET (self);
	LrgTheme       *theme = lrg_widget_get_theme (root);
	GrlFont        *font;
	const GrlColor *accent;
	const gchar    *label;
	LrgIcon         icon;
	LrgIcon         badge = LRG_ICON_NONE;
	gfloat          font_size;
	gfloat          pad_x;
	gfloat          pad_y;
	gfloat          spacing;
	gfloat          radius;
	gfloat          text_w = 0.0f;
	gfloat          text_h = 0.0f;
	gfloat          icon_size;
	gfloat          chip_w;
	gfloat          chip_h;
	gfloat          cx;
	gfloat          cy;
	gfloat          appear;
	gboolean        rtl;
	guint           mark;

	if (self->drag_payload == NULL)
		return;

	accent = lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT);
	radius = lrg_theme_get_metric (theme, LRG_THEME_METRIC_CORNER_RADIUS);

	/* Target highlight, unless the target paints its own */
	if (self->drop_target != NULL && self->drag_action != LRG_DRAG_ACTION_NONE &&
	    lrg_drop_target_get_paint_highlight (self->drop_target))
	{
		LrgWidget *tw = lrg_drop_target_get_widget (self->drop_target);

		if (tw != NULL && visible_chain (tw))
		{
			gfloat   x = lrg_widget_get_world_x (tw);
			gfloat   y = lrg_widget_get_world_y (tw);
			gfloat   w = lrg_widget_get_width (tw);
			gfloat   h = lrg_widget_get_height (tw);
			GrlColor wash;

			lrg_paint_color_with_alpha (accent, 0.12f, &wash);
			lrg_paint_list_rect (self->paint, x, y, w, h, radius, &wash);
			lrg_paint_list_border (self->paint, x - 1.0f, y - 1.0f, w + 2.0f, h + 2.0f,
			                       radius + 1.0f, 2.0f, accent);
		}
	}

	/* Chip metrics from the theme */
	font = lrg_theme_get_ui_font (theme);
	font_size = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	pad_x = lrg_theme_get_metric (theme, LRG_THEME_METRIC_PADDING_X);
	pad_y = lrg_theme_get_metric (theme, LRG_THEME_METRIC_PADDING_Y) * 0.5f;
	spacing = lrg_theme_get_metric (theme, LRG_THEME_METRIC_SPACING);
	label = lrg_drag_payload_get_label (self->drag_payload);
	if (label == NULL || *label == '\0')
		label = lrg_drag_payload_get_content_type (self->drag_payload);
	icon = lrg_drag_payload_get_icon (self->drag_payload);

	lrg_paint_measure_text (font, label, font_size, 1.0f, &text_w, &text_h);
	icon_size = font_size;
	chip_h = MAX (text_h, icon_size) + pad_y * 2.0f;
	chip_w = text_w + pad_x * 2.0f + (icon != LRG_ICON_NONE ? icon_size + spacing : 0.0f);

	rtl = self->drag_source_widget != NULL ? lrg_widget_is_rtl (self->drag_source_widget)
	                                       : self->default_direction == LRG_WIDGET_DIRECTION_RTL;
	cx = rtl ? self->chip_x.value - DRAG_CHIP_OFFSET_X - chip_w : self->chip_x.value + DRAG_CHIP_OFFSET_X;
	cy = self->chip_y.value + DRAG_CHIP_OFFSET_Y;

	if (self->drag_action == LRG_DRAG_ACTION_COPY)
		badge = LRG_ICON_PLUS;
	else if (self->drag_action == LRG_DRAG_ACTION_LINK)
		badge = LRG_ICON_ARROW_RIGHT;

	appear = CLAMP (self->chip_appear.value, 0.0f, 1.0f);
	mark = lrg_paint_list_begin_group (self->paint);

	/* Shadow, body and outline */
	lrg_paint_list_shadow (self->paint, cx, cy, chip_w, chip_h, chip_h * 0.5f,
	                       lrg_theme_get_metric (theme, LRG_THEME_METRIC_SHADOW_BLUR) * 0.75f, 0.0f,
	                       0.0f, lrg_theme_get_metric (theme, LRG_THEME_METRIC_SHADOW_OFFSET_Y),
	                       lrg_theme_get_color (theme, LRG_THEME_COLOR_SHADOW));
	{
		LrgCornerRadii radii;

		radii.top_left = radii.top_right = radii.bottom_right = radii.bottom_left = chip_h * 0.5f;
		lrg_paint_list_rect_ex (self->paint, cx, cy, chip_w, chip_h, &radii,
		                        lrg_theme_get_color (theme, LRG_THEME_COLOR_POPUP), NULL,
		                        self->drag_action != LRG_DRAG_ACTION_NONE ? 1.5f : 1.0f,
		                        self->drag_action != LRG_DRAG_ACTION_NONE
		                        ? accent : lrg_theme_get_color (theme, LRG_THEME_COLOR_BORDER));
	}

	/* Icon then label (mirrored in RTL) */
	{
		gfloat x = rtl ? cx + chip_w - pad_x : cx + pad_x;

		if (icon != LRG_ICON_NONE)
		{
			gfloat ix = rtl ? x - icon_size : x;

			lrg_paint_list_icon (self->paint, icon, ix, cy + (chip_h - icon_size) * 0.5f, icon_size,
			                     0.0f, lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT));
			x = rtl ? ix - spacing : ix + icon_size + spacing;
		}
		lrg_paint_list_text (self->paint, font, label, rtl ? x - text_w : x,
		                     cy + (chip_h - text_h) * 0.5f, font_size, 1.0f,
		                     lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT));
	}

	/* Action badge on the chip's outer top corner */
	if (badge != LRG_ICON_NONE)
	{
		gfloat r = font_size * 0.55f;
		gfloat bx = rtl ? cx : cx + chip_w;
		gfloat by = cy;

		lrg_paint_list_circle (self->paint, bx, by, r, accent);
		lrg_paint_list_icon (self->paint, badge, bx - r, by - r, r * 2.0f, 0.0f,
		                     lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_ON_ACCENT));
	}

	lrg_paint_list_transform_group (self->paint, mark, 0.85f + 0.15f * appear,
	                                self->chip_x.value, self->chip_y.value, 0.0f, 0.0f,
	                                appear * (self->drop_target != NULL ? 1.0f : 0.8f));
}

/* ==========================================================================
 * Drag and drop: public API
 * ========================================================================== */

gboolean
lrg_canvas_begin_drag (LrgCanvas      *self,
                       LrgWidget      *source_widget,
                       LrgDragPayload *payload,
                       gfloat          x,
                       gfloat          y)
{
	LrgDragSource *source = NULL;
	GPtrArray     *sources;
	const guint    left = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
	gboolean       held;

	g_return_val_if_fail (LRG_IS_CANVAS (self), FALSE);
	g_return_val_if_fail (source_widget == NULL || LRG_IS_WIDGET (source_widget), FALSE);
	g_return_val_if_fail (payload != NULL, FALSE);

	if (self->drag_payload != NULL || self->drag_ending)
		return FALSE;

	/* The source widget's first drag source hears begin / end */
	if (source_widget != NULL)
	{
		sources = _lrg_widget_peek_drag_sources (source_widget);
		if (sources != NULL && sources->len > 0)
			source = g_ptr_array_index (sources, 0);
	}

	/* Held left button: release drops; otherwise click to drop */
	held = (self->capture != NULL && (self->capture_buttons & left) != 0) ||
	       (self->buttons_down & left) != 0;
	start_drag (self, source_widget, source, lrg_drag_payload_ref (payload), x, y,
	            left, !held);
	return TRUE;
}

gboolean
lrg_canvas_is_dragging (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), FALSE);

	return self->drag_payload != NULL;
}

LrgDragPayload *
lrg_canvas_get_drag_payload (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), NULL);

	return self->drag_payload;
}

LrgDropTarget *
lrg_canvas_get_drop_target (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), NULL);

	return self->drop_target;
}

LrgDragAction
lrg_canvas_get_drag_action (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), LRG_DRAG_ACTION_NONE);

	return self->drag_payload != NULL ? self->drag_action : LRG_DRAG_ACTION_NONE;
}

void
lrg_canvas_cancel_drag (LrgCanvas *self)
{
	g_return_if_fail (LRG_IS_CANVAS (self));

	drag_finish (self, FALSE);
}

/* ==========================================================================
 * Input
 * ========================================================================== */

void
lrg_canvas_handle_input (LrgCanvas *self)
{
	LrgCanvasInput input;

	g_return_if_fail (LRG_IS_CANVAS (self));

	lrg_canvas_input_poll (&input, IsWindowReady () ? GetFrameTime () : 0.0f);
	lrg_canvas_process_input (self, &input);
}

/* dispatch_button: one event per button set in @mask; returns the
 * buttons whose event nobody handled */
static guint
dispatch_button (LrgCanvas            *self,
                 LrgWidget            *target,
                 LrgUIEventType        type,
                 guint                 mask,
                 const LrgCanvasInput *input)
{
	static const GrlMouseButton buttons[] = {
		GRL_MOUSE_BUTTON_LEFT,
		GRL_MOUSE_BUTTON_RIGHT,
		GRL_MOUSE_BUTTON_MIDDLE
	};
	guint i;
	guint unhandled = 0;

	for (i = 0; i < G_N_ELEMENTS (buttons); i++)
	{
		g_autoptr(LrgUIEvent) event = NULL;

		if ((mask & LRG_CANVAS_BUTTON_MASK (buttons[i])) == 0)
			continue;

		event = lrg_ui_event_new_mouse_button (type, (gint) buttons[i],
		                                       input->pointer_x, input->pointer_y);
		lrg_ui_event_set_modifiers (event, input->modifiers);
		if (!dispatch_event (self, target, event))
			unhandled |= LRG_CANVAS_BUTTON_MASK (buttons[i]);
	}
	return unhandled;
}

/* arrow_direction: arrow key -> navigation direction */
static LrgNavDirection
arrow_direction (GrlKey key)
{
	switch (key)
	{
	case GRL_KEY_UP:
		return LRG_NAV_DIRECTION_UP;
	case GRL_KEY_DOWN:
		return LRG_NAV_DIRECTION_DOWN;
	case GRL_KEY_LEFT:
		return LRG_NAV_DIRECTION_LEFT;
	case GRL_KEY_RIGHT:
		return LRG_NAV_DIRECTION_RIGHT;
	default:
		return LRG_NAV_DIRECTION_NONE;
	}
}

/*
 * claim_pan:
 *
 * Offers the first PAN of a drag to the widget under where the finger
 * went down and its ancestors; returns the widget that claimed it.
 */
static LrgWidget *
claim_pan (LrgCanvas *self,
           gfloat     x,
           gfloat     y,
           gfloat     dx,
           gfloat     dy)
{
	g_autoptr(LrgUIEvent) ev = lrg_ui_event_new_pan (x, y, dx, dy);
	LrgWidget            *w;

	lrg_ui_event_set_target (ev, lrg_canvas_widget_at_point (self, self->touch_start_x,
	                                                         self->touch_start_y));
	lrg_ui_event_set_bubbling (ev, FALSE);
	for (w = lrg_ui_event_get_target (ev); w != NULL && w != LRG_WIDGET (self);
	     w = (LrgWidget *) lrg_widget_get_parent (w))
	{
		if (lrg_widget_handle_event (w, ev))
			return w;
		lrg_ui_event_set_bubbling (ev, TRUE);
	}
	return NULL;
}

/*
 * recognise_touch:
 * @frame: (inout): this frame's input; pointer and button fields are
 *   rewritten to replay taps, long presses and unclaimed drags as mouse
 *   input, so every widget works with touch unchanged
 *
 * One finger: a tap is a left click, a hold is a right click, a drag is
 * offered as PAN events (scrolling widgets claim it and get a PAN_END
 * with the release velocity for flicks) or else replayed as a mouse
 * drag (sliders, splitters). Two fingers: ZOOM events with the change
 * in finger distance, at the pinch centre.
 */
static void
recognise_touch (LrgCanvas      *self,
                 LrgCanvasInput *frame)
{
	const guint left = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);
	const guint right = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_RIGHT);
	gfloat      dt = frame->delta_time;

	/* All fingers up: finish whatever was in progress */
	if (frame->n_touches == 0)
	{
		switch (self->touch_state)
		{
		case TOUCH_PENDING:
			/* A tap: press and release in one frame */
			frame->pointer_x = self->touch_start_x;
			frame->pointer_y = self->touch_start_y;
			frame->buttons_pressed |= left;
			frame->buttons_released |= left;
			break;
		case TOUCH_MOUSE:
			frame->pointer_x = self->touch_last_x;
			frame->pointer_y = self->touch_last_y;
			frame->buttons_released |= left;
			break;
		case TOUCH_PAN:
			if (self->pan_target != NULL)
			{
				g_autoptr(LrgUIEvent) ev = lrg_ui_event_new_pan_end (self->touch_last_x,
				                                                     self->touch_last_y,
				                                                     self->touch_vel_x,
				                                                     self->touch_vel_y);

				send_direct (self->pan_target, ev);
			}
			break;
		case TOUCH_IDLE:
		case TOUCH_PINCH:
		case TOUCH_DONE:
		default:
			break;
		}
		g_clear_object (&self->pan_target);
		self->touch_state = TOUCH_IDLE;
		return;
	}

	/* A second finger turns anything into a pinch */
	if (frame->n_touches >= 2 && self->touch_state != TOUCH_PINCH && self->touch_state != TOUCH_DONE)
	{
		if (self->touch_state == TOUCH_MOUSE)
		{
			frame->buttons_released |= left;
			frame->pointer_x = self->touch_last_x;
			frame->pointer_y = self->touch_last_y;
		}
		if (self->touch_state == TOUCH_PAN && self->pan_target != NULL)
		{
			g_autoptr(LrgUIEvent) ev = lrg_ui_event_new_pan_end (self->touch_last_x,
			                                                     self->touch_last_y, 0.0f, 0.0f);

			send_direct (self->pan_target, ev);
			g_clear_object (&self->pan_target);
		}
		self->touch_state = TOUCH_PINCH;
		self->pinch_distance = hypotf (frame->touches[1].x - frame->touches[0].x,
		                               frame->touches[1].y - frame->touches[0].y);
		return;
	}

	if (self->touch_state == TOUCH_PINCH)
	{
		gfloat cx;
		gfloat cy;
		gfloat d;

		if (frame->n_touches < 2)
		{
			self->touch_state = TOUCH_DONE;
			return;
		}

		cx = (frame->touches[0].x + frame->touches[1].x) * 0.5f;
		cy = (frame->touches[0].y + frame->touches[1].y) * 0.5f;
		d = hypotf (frame->touches[1].x - frame->touches[0].x,
		            frame->touches[1].y - frame->touches[0].y);
		if (self->pinch_distance > 0.5f && fabsf (d - self->pinch_distance) > 0.01f)
		{
			g_autoptr(LrgUIEvent) ev = lrg_ui_event_new_zoom (cx, cy, d / self->pinch_distance);

			dispatch_event (self, lrg_canvas_widget_at_point (self, cx, cy), ev);
		}
		self->pinch_distance = d;
		frame->pointer_x = cx;
		frame->pointer_y = cy;
		return;
	}

	if (self->touch_state == TOUCH_DONE)
		return;

	/* One finger */
	{
		gfloat tx = frame->touches[0].x;
		gfloat ty = frame->touches[0].y;
		gfloat dx = tx - self->touch_last_x;
		gfloat dy = ty - self->touch_last_y;

		if (self->touch_state == TOUCH_IDLE)
		{
			self->touch_state = TOUCH_PENDING;
			self->touch_start_x = self->touch_last_x = tx;
			self->touch_start_y = self->touch_last_y = ty;
			self->touch_held = 0.0f;
			self->touch_vel_x = self->touch_vel_y = 0.0f;
			frame->pointer_x = tx;
			frame->pointer_y = ty;
			return;
		}

		/* Smoothed finger velocity for flicks */
		if (dt > 0.0f)
		{
			self->touch_vel_x = self->touch_vel_x * 0.4f + (dx / dt) * 0.6f;
			self->touch_vel_y = self->touch_vel_y * 0.4f + (dy / dt) * 0.6f;
		}

		switch (self->touch_state)
		{
		case TOUCH_PENDING:
			self->touch_held += dt;
			frame->pointer_x = self->touch_start_x;
			frame->pointer_y = self->touch_start_y;
			if (hypotf (tx - self->touch_start_x, ty - self->touch_start_y) > TOUCH_SLOP)
			{
				LrgWidget *claimer = claim_pan (self, tx, ty, tx - self->touch_start_x,
				                                ty - self->touch_start_y);

				if (claimer != NULL)
				{
					self->pan_target = g_object_ref (claimer);
					self->touch_state = TOUCH_PAN;
				}
				else
				{
					/* Mouse replay: press where the finger went down */
					self->touch_state = TOUCH_MOUSE;
					frame->buttons_pressed |= left;
					frame->buttons_down |= left;
				}
			}
			else if (self->touch_held >= TOUCH_LONG_PRESS)
			{
				frame->buttons_pressed |= right;
				frame->buttons_released |= right;
				self->touch_state = TOUCH_DONE;
			}
			break;

		case TOUCH_PAN:
			if (self->pan_target != NULL && (dx != 0.0f || dy != 0.0f))
			{
				g_autoptr(LrgUIEvent) ev = lrg_ui_event_new_pan (tx, ty, dx, dy);

				send_direct (self->pan_target, ev);
			}
			frame->pointer_x = tx;
			frame->pointer_y = ty;
			break;

		case TOUCH_MOUSE:
			frame->pointer_x = tx;
			frame->pointer_y = ty;
			frame->buttons_down |= left;
			break;

		default:
			break;
		}

		self->touch_last_x = tx;
		self->touch_last_y = ty;
	}
}

/* ==========================================================================
 * Shortcuts
 * ========================================================================== */

/*
 * find_shortcut_from:
 *
 * Index of the next binding for exactly @key + @mods at or after
 * @from, or -1. The array is kept in dispatch order (priority, then
 * registration), so the first match is the one tried first.
 */
static gint
find_shortcut_from (LrgCanvas         *self,
                    GrlKey             key,
                    LrgInputModifiers  mods,
                    guint              from)
{
	const LrgInputModifiers relevant = LRG_INPUT_MODIFIER_SHIFT | LRG_INPUT_MODIFIER_CTRL |
	                                   LRG_INPUT_MODIFIER_ALT | LRG_INPUT_MODIFIER_SUPER;
	guint i;

	for (i = from; i < self->shortcuts->len; i++)
	{
		Shortcut *sc = &g_array_index (self->shortcuts, Shortcut, i);

		if (sc->key == key && sc->mods == (mods & relevant))
			return (gint) i;
	}
	return -1;
}

/* find_shortcut: index of the first binding for exactly @key + @mods, or -1 */
static gint
find_shortcut (LrgCanvas         *self,
               GrlKey             key,
               LrgInputModifiers  mods)
{
	return find_shortcut_from (self, key, mods, 0);
}

/*
 * shortcut_is_printable:
 *
 * A key that also types a character (letters, digits, punctuation,
 * space) without Ctrl / Alt / Super: such shortcuts must not fire while
 * the user types into a text field.
 */
static gboolean
shortcut_is_printable (const Shortcut *sc)
{
	if (sc->mods & (LRG_INPUT_MODIFIER_CTRL | LRG_INPUT_MODIFIER_ALT | LRG_INPUT_MODIFIER_SUPER))
		return FALSE;
	return sc->key == GRL_KEY_SPACE || (sc->key >= GRL_KEY_APOSTROPHE && sc->key <= GRL_KEY_GRAVE) ||
	       (sc->key >= GRL_KEY_KP_0 && sc->key <= GRL_KEY_KP_EQUAL && sc->key != GRL_KEY_KP_ENTER);
}

/*
 * fire_shortcut:
 *
 * Activates the shortcut's action from the focused widget (so groups
 * scoped to the focused subtree apply), else from the canvas.
 */
static gboolean
fire_shortcut (LrgCanvas *self,
               gint       index)
{
	Shortcut            *sc = &g_array_index (self->shortcuts, Shortcut, index);
	g_autofree gchar    *action = g_strdup (sc->action);
	g_autoptr(GVariant)  target = sc->target != NULL ? g_variant_ref (sc->target) : NULL;
	LrgWidget           *from = self->focused_widget != NULL ? self->focused_widget : LRG_WIDGET (self);

	/* Copies: the action may remove or rebind shortcuts */
	if (lrg_widget_activate_action (from, action, target))
		return TRUE;
	if (from != LRG_WIDGET (self))
		return lrg_widget_activate_action (LRG_WIDGET (self), action, target);
	return FALSE;
}

/*
 * fire_shortcuts:
 *
 * Tries every binding of @key + @mods in dispatch order (priority,
 * then registration) and stops at the first whose action resolves and
 * is enabled (lrg_widget_activate_action() refuses disabled ones), so
 * several actions can share a key and the one that applies right now
 * fires. An action may rebind shortcuts while it runs; the walk only
 * goes on while the array still holds what it saw.
 *
 * Returns: %TRUE if one fired
 */
static gboolean
fire_shortcuts (LrgCanvas         *self,
                GrlKey             key,
                LrgInputModifiers  mods)
{
	gint sc = find_shortcut (self, key, mods);

	while (sc >= 0)
	{
		guint len = self->shortcuts->len;

		if (fire_shortcut (self, sc))
			return TRUE;
		if (self->shortcuts->len != len)
			return FALSE;
		sc = find_shortcut_from (self, key, mods, (guint) sc + 1);
	}
	return FALSE;
}

/* remove_chord: drop every binding of @key + @mods; TRUE if any */
static gboolean
remove_chord (LrgCanvas         *self,
              GrlKey             key,
              LrgInputModifiers  mods)
{
	gboolean removed = FALSE;
	gint     i;

	while ((i = find_shortcut (self, key, mods)) >= 0)
	{
		g_array_remove_index (self->shortcuts, (guint) i);
		removed = TRUE;
	}
	return removed;
}

/* same_target: both NULL, or equal values */
static gboolean
same_target (GVariant *a,
             GVariant *b)
{
	if (a == NULL || b == NULL)
		return a == b;
	return g_variant_equal (a, b);
}

/*
 * insert_shortcut:
 *
 * Adds a binding (taking @accel's parsed chord, copies of the strings
 * and @target) after every binding of the same or a higher priority,
 * so the array stays in dispatch order.
 */
static void
insert_shortcut (LrgCanvas         *self,
                 GrlKey             key,
                 LrgInputModifiers  mods,
                 const gchar       *accel,
                 const gchar       *action,
                 GVariant          *target,
                 gint               priority)
{
	Shortcut sc;
	guint    at;

	memset (&sc, 0, sizeof (Shortcut));
	sc.key = key;
	sc.mods = mods;
	sc.accel = g_strdup (accel);
	sc.action = g_strdup (action);
	sc.target = target != NULL ? g_variant_ref (target) : NULL;
	sc.priority = priority;

	for (at = 0; at < self->shortcuts->len; at++)
		if (g_array_index (self->shortcuts, Shortcut, at).priority < priority)
			break;
	g_array_insert_val (self->shortcuts, at, sc);
}

gboolean
lrg_canvas_add_shortcut (LrgCanvas   *self,
                         const gchar *accel,
                         const gchar *action,
                         GVariant    *target)
{
	g_autoptr(GVariant) owned = NULL;
	GrlKey              key;
	LrgInputModifiers   mods;

	/* Own the parameter before any early return */
	if (target != NULL)
		owned = g_variant_ref_sink (target);

	g_return_val_if_fail (LRG_IS_CANVAS (self), FALSE);
	g_return_val_if_fail (accel != NULL, FALSE);
	g_return_val_if_fail (action != NULL, FALSE);

	if (!lrg_accel_parse (accel, &key, &mods))
	{
		lrg_warning (LRG_LOG_DOMAIN, "lrg_canvas_add_shortcut: cannot parse accelerator \"%s\"", accel);
		return FALSE;
	}

	/* This binding is the chord's only one: the newest wins */
	remove_chord (self, key, mods);
	insert_shortcut (self, key, mods, accel, action, owned, 0);
	return TRUE;
}

gboolean
lrg_canvas_add_shortcut_full (LrgCanvas   *self,
                              const gchar *accel,
                              const gchar *action,
                              GVariant    *target,
                              gint         priority)
{
	g_autoptr(GVariant) owned = NULL;
	GrlKey              key;
	LrgInputModifiers   mods;
	gint                i;

	if (target != NULL)
		owned = g_variant_ref_sink (target);

	g_return_val_if_fail (LRG_IS_CANVAS (self), FALSE);
	g_return_val_if_fail (accel != NULL, FALSE);
	g_return_val_if_fail (action != NULL, FALSE);

	if (!lrg_accel_parse (accel, &key, &mods))
	{
		lrg_warning (LRG_LOG_DOMAIN, "lrg_canvas_add_shortcut_full: cannot parse accelerator \"%s\"", accel);
		return FALSE;
	}

	/* Re-adding the same action and target on the chord moves it to
	 * its (possibly new) priority instead of binding it twice */
	for (i = find_shortcut (self, key, mods); i >= 0; i = find_shortcut_from (self, key, mods, (guint) i + 1))
	{
		Shortcut *sc = &g_array_index (self->shortcuts, Shortcut, i);

		if (g_strcmp0 (sc->action, action) == 0 && same_target (sc->target, owned))
		{
			g_array_remove_index (self->shortcuts, (guint) i);
			break;
		}
	}
	insert_shortcut (self, key, mods, accel, action, owned, priority);
	return TRUE;
}

gboolean
lrg_canvas_remove_shortcut_for_action (LrgCanvas   *self,
                                       const gchar *accel,
                                       const gchar *action,
                                       GVariant    *target)
{
	g_autoptr(GVariant) owned = NULL;
	GrlKey              key;
	LrgInputModifiers   mods;
	gint                i;

	if (target != NULL)
		owned = g_variant_ref_sink (target);

	g_return_val_if_fail (LRG_IS_CANVAS (self), FALSE);
	g_return_val_if_fail (accel != NULL, FALSE);
	g_return_val_if_fail (action != NULL, FALSE);

	if (!lrg_accel_parse (accel, &key, &mods))
		return FALSE;
	for (i = find_shortcut (self, key, mods); i >= 0; i = find_shortcut_from (self, key, mods, (guint) i + 1))
	{
		Shortcut *sc = &g_array_index (self->shortcuts, Shortcut, i);

		if (g_strcmp0 (sc->action, action) == 0 && same_target (sc->target, owned))
		{
			g_array_remove_index (self->shortcuts, (guint) i);
			return TRUE;
		}
	}
	return FALSE;
}

gchar **
lrg_canvas_list_shortcut_actions (LrgCanvas   *self,
                                  const gchar *accel)
{
	GPtrArray         *out;
	GrlKey             key;
	LrgInputModifiers  mods;
	gint               i;

	g_return_val_if_fail (LRG_IS_CANVAS (self), NULL);
	g_return_val_if_fail (accel != NULL, NULL);

	out = g_ptr_array_new ();
	if (lrg_accel_parse (accel, &key, &mods))
	{
		for (i = find_shortcut (self, key, mods); i >= 0; i = find_shortcut_from (self, key, mods, (guint) i + 1))
			g_ptr_array_add (out, g_strdup (g_array_index (self->shortcuts, Shortcut, i).action));
	}
	g_ptr_array_add (out, NULL);
	return (gchar **) g_ptr_array_free (out, FALSE);
}

gboolean
lrg_canvas_remove_shortcut (LrgCanvas   *self,
                            const gchar *accel)
{
	GrlKey            key;
	LrgInputModifiers mods;

	g_return_val_if_fail (LRG_IS_CANVAS (self), FALSE);
	g_return_val_if_fail (accel != NULL, FALSE);

	if (!lrg_accel_parse (accel, &key, &mods))
		return FALSE;
	return remove_chord (self, key, mods);
}

void
lrg_canvas_remove_all_shortcuts (LrgCanvas *self)
{
	g_return_if_fail (LRG_IS_CANVAS (self));

	g_array_set_size (self->shortcuts, 0);
}

guint
lrg_canvas_get_n_shortcuts (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), 0);

	return self->shortcuts->len;
}

gchar *
lrg_canvas_get_accel_for_action (LrgCanvas   *self,
                                 const gchar *action,
                                 GVariant    *target)
{
	g_autoptr(GVariant) owned = NULL;
	guint               i;

	if (target != NULL)
		owned = g_variant_ref_sink (target);

	g_return_val_if_fail (LRG_IS_CANVAS (self), NULL);
	g_return_val_if_fail (action != NULL, NULL);

	for (i = 0; i < self->shortcuts->len; i++)
	{
		Shortcut *sc = &g_array_index (self->shortcuts, Shortcut, i);

		if (g_strcmp0 (sc->action, action) != 0)
			continue;
		if ((sc->target == NULL) != (owned == NULL))
			continue;
		if (owned != NULL && !g_variant_equal (sc->target, owned))
			continue;
		return g_strdup (sc->accel);
	}
	return NULL;
}

/* ==========================================================================
 * Layout direction
 * ========================================================================== */

LrgWidgetDirection
lrg_canvas_get_default_direction (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), LRG_WIDGET_DIRECTION_LTR);

	return self->default_direction;
}

void
lrg_canvas_set_default_direction (LrgCanvas          *self,
                                  LrgWidgetDirection  direction)
{
	guint i;

	g_return_if_fail (LRG_IS_CANVAS (self));

	if (direction != LRG_WIDGET_DIRECTION_RTL)
		direction = LRG_WIDGET_DIRECTION_LTR;
	if (self->default_direction == direction)
		return;
	self->default_direction = direction;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_DEFAULT_DIRECTION]);

	/* Everything that inherits may mirror differently now */
	_lrg_widget_queue_layout_subtree (LRG_WIDGET (self));
	for (i = 0; i < self->popups->len; i++)
		_lrg_widget_queue_layout_subtree (g_array_index (self->popups, PopupEntry, i).popup);
	for (i = 0; i < self->overlays->len; i++)
		_lrg_widget_queue_layout_subtree (g_ptr_array_index (self->overlays, i));
}

/* ==========================================================================
 * Tab, context menus and global key hooks
 * ========================================================================== */

/*
 * handle_tab:
 *
 * Tab / Shift+Tab: a focused widget that accepts Tab gets it as a
 * KEY_DOWN first (an editor indents) and keeps focus if it handles
 * it; otherwise a shortcut bound to it fires, else focus moves to the
 * next / previous widget. Ctrl+Tab skips the widget, so focus can
 * always leave an editor.
 */
static void
handle_tab (LrgCanvas         *self,
            LrgInputModifiers  mods,
            gboolean           repeat)
{
	LrgWidget *focused = self->focused_widget;

	if (focused != NULL && !(mods & LRG_INPUT_MODIFIER_CTRL) && lrg_widget_get_accepts_tab (focused))
	{
		g_autoptr(LrgUIEvent) ev = lrg_ui_event_new_key (LRG_UI_EVENT_KEY_DOWN, GRL_KEY_TAB);

		lrg_ui_event_set_modifiers (ev, mods);
		lrg_ui_event_set_repeat (ev, repeat);
		if (dispatch_event (self, focused, ev))
			return;
	}

	if (fire_shortcuts (self, GRL_KEY_TAB, mods))
		return;

	if (self->navigation_enabled)
		lrg_canvas_move_focus (self, (mods & LRG_INPUT_MODIFIER_SHIFT) ? LRG_NAV_DIRECTION_PREVIOUS
		                                                                : LRG_NAV_DIRECTION_NEXT);
}

/* is_context_menu_key: Shift+F10 or the Menu key */
static gboolean
is_context_menu_key (GrlKey            key,
                     LrgInputModifiers mods)
{
	const LrgInputModifiers others = LRG_INPUT_MODIFIER_CTRL | LRG_INPUT_MODIFIER_ALT |
	                                 LRG_INPUT_MODIFIER_SUPER;

	if (mods & others)
		return FALSE;
	if (key == GRL_KEY_KB_MENU)
		return TRUE;
	return key == GRL_KEY_F10 && (mods & LRG_INPUT_MODIFIER_SHIFT);
}

/*
 * open_context_menu:
 * @from: the widget clicked (or focused, for the keyboard)
 * @keyboard: open below @from with the first row highlighted, instead
 *   of at (@x, @y)
 *
 * Finds the nearest widget from @from up that has a context-menu model
 * (LrgWidget:context-menu) and opens the canvas's shared LrgMenu with
 * it, owned by that widget so actions resolve from there.
 *
 * Returns: %TRUE if a menu opened
 */
static gboolean
open_context_menu (LrgCanvas *self,
                   LrgWidget *from,
                   gboolean   keyboard,
                   gfloat     x,
                   gfloat     y)
{
	LrgWidget  *holder;
	GMenuModel *model = NULL;
	LrgMenu    *menu;
	gfloat      cx = lrg_widget_get_world_x (LRG_WIDGET (self));
	gfloat      cy = lrg_widget_get_world_y (LRG_WIDGET (self));

	for (holder = from; holder != NULL && holder != LRG_WIDGET (self);
	     holder = (LrgWidget *) lrg_widget_get_parent (holder))
	{
		model = lrg_widget_get_context_menu (holder);
		if (model != NULL)
			break;
	}
	if (model == NULL || holder == NULL || holder == LRG_WIDGET (self))
		return FALSE;

	if (self->context_menu == NULL)
		self->context_menu = LRG_WIDGET (lrg_menu_new ());
	menu = LRG_MENU (self->context_menu);
	if (lrg_menu_get_open (menu))
		lrg_menu_close (menu);
	lrg_menu_set_model (menu, model);

	if (keyboard)
	{
		guint i;

		lrg_menu_popup_at_rect (menu, holder,
		                        lrg_widget_get_world_x (from) - cx, lrg_widget_get_world_y (from) - cy,
		                        lrg_widget_get_width (from), lrg_widget_get_height (from),
		                        LRG_POPUP_PLACEMENT_BELOW);
		for (i = 0; i < lrg_menu_get_n_entries (menu); i++)
		{
			if (lrg_menu_get_entry_enabled (menu, i))
			{
				lrg_menu_set_highlighted (menu, (gint) i);
				break;
			}
		}
	}
	else
		lrg_menu_popup_at_point (menu, holder, x - cx, y - cy);

	return lrg_menu_get_open (menu);
}

/*
 * run_key_hooks:
 *
 * Offers an unhandled key to the global key hooks, oldest first.
 * Hooks whose owner died or left this canvas are dropped; owners that
 * are hidden or disabled are skipped.
 */
static gboolean
run_key_hooks (LrgCanvas         *self,
               GrlKey             key,
               LrgInputModifiers  mods)
{
	guint i;

	for (i = 0; i < self->key_hooks->len;)
	{
		KeyHook              *h = g_ptr_array_index (self->key_hooks, i);
		g_autoptr(LrgWidget)  owner = g_weak_ref_get (&h->owner);

		if (owner == NULL || lrg_widget_get_root (owner) != LRG_WIDGET (self))
		{
			g_ptr_array_remove_index (self->key_hooks, i);
			continue;
		}
		if (visible_chain (owner) && lrg_widget_get_enabled (owner) &&
		    h->func (owner, (gint) key, (guint) mods))
			return TRUE;
		i++;
	}
	return FALSE;
}

void
_lrg_canvas_add_key_hook (LrgCanvas        *self,
                          LrgWidget        *owner,
                          LrgCanvasKeyHook  func)
{
	KeyHook *h;
	guint    i;

	g_return_if_fail (LRG_IS_CANVAS (self));
	g_return_if_fail (LRG_IS_WIDGET (owner));
	g_return_if_fail (func != NULL);

	for (i = 0; i < self->key_hooks->len; i++)
	{
		KeyHook              *e = g_ptr_array_index (self->key_hooks, i);
		g_autoptr(LrgWidget)  o = g_weak_ref_get (&e->owner);

		if (o == owner)
		{
			e->func = func;
			return;
		}
	}

	h = g_new0 (KeyHook, 1);
	g_weak_ref_init (&h->owner, owner);
	h->func = func;
	g_ptr_array_add (self->key_hooks, h);
}

void
_lrg_canvas_remove_key_hook (LrgCanvas *self,
                             LrgWidget *owner)
{
	guint i;

	g_return_if_fail (LRG_IS_CANVAS (self));

	for (i = 0; i < self->key_hooks->len; i++)
	{
		KeyHook              *e = g_ptr_array_index (self->key_hooks, i);
		g_autoptr(LrgWidget)  o = g_weak_ref_get (&e->owner);

		if (o == owner)
		{
			g_ptr_array_remove_index (self->key_hooks, i);
			return;
		}
	}
}

guint
_lrg_canvas_get_n_key_hooks (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), 0);

	return self->key_hooks->len;
}

/* What the keys of a frame leave for its characters */
typedef struct
{
	GrlKey            deferred[LRG_CANVAS_INPUT_MAX_KEYS];        /* printable shortcuts held back */
	LrgInputModifiers deferred_mods[LRG_CANVAS_INPUT_MAX_KEYS];
	guint             n_deferred;
	gboolean          typed;       /* a character was taken as text */
	gboolean          mnemonic;    /* Alt+letter opened a menu: its letter is dropped */
} KeyState;

/* finish_typing: printable shortcuts fire only when nothing took typed text */
static void
finish_typing (LrgCanvas *self,
               KeyState  *state)
{
	guint i;

	for (i = 0; i < state->n_deferred && !state->typed; i++)
		fire_shortcuts (self, state->deferred[i], state->deferred_mods[i]);
	state->n_deferred = 0;
	state->typed = FALSE;
	state->mnemonic = FALSE;
}

/*
 * process_key:
 *
 * A key press: the focused widget (or the top popup) first; then a
 * matching shortcut; then global key hooks (a menu bar's F10 and
 * Alt+mnemonic); then Shift+F10 / Menu opens a context menu,
 * unhandled arrows navigate, Enter/Space activate, Escape cancels
 * (the last two never on auto-repeat). Tab goes its own way (see
 * handle_tab()). Printable shortcuts wait for the typed characters
 * (see lrg_canvas_add_shortcut()).
 */
static void
process_key (LrgCanvas         *self,
             GrlKey             key,
             LrgInputModifiers  mods,
             gboolean           repeat,
             KeyState          *state)
{
	g_autoptr(LrgUIEvent) event = NULL;
	LrgNavDirection       dir;
	gint                  sc;

	if (key == GRL_KEY_TAB)
	{
		handle_tab (self, mods, repeat);
		return;
	}

	event = lrg_ui_event_new_key (LRG_UI_EVENT_KEY_DOWN, key);
	lrg_ui_event_set_modifiers (event, mods);
	lrg_ui_event_set_repeat (event, repeat);
	if (dispatch_event (self, self->focused_widget != NULL ? self->focused_widget : lrg_canvas_get_top_popup (self),
	                    event))
		return;

	sc = find_shortcut (self, key, mods);
	if (sc >= 0 && shortcut_is_printable (&g_array_index (self->shortcuts, Shortcut, sc)))
	{
		if (state->n_deferred < G_N_ELEMENTS (state->deferred))
		{
			state->deferred_mods[state->n_deferred] = mods;
			state->deferred[state->n_deferred++] = key;
		}
		return;
	}
	if (sc >= 0 && fire_shortcuts (self, key, mods))
		return;

	if (run_key_hooks (self, key, mods))
	{
		/* Alt+letter opened a menu: drop the letter it typed */
		if (mods & LRG_INPUT_MODIFIER_ALT)
			state->mnemonic = TRUE;
		return;
	}

	if (is_context_menu_key (key, mods) && self->focused_widget != NULL &&
	    open_context_menu (self, self->focused_widget, TRUE, 0.0f, 0.0f))
		return;

	dir = arrow_direction (key);
	if (dir != LRG_NAV_DIRECTION_NONE && self->navigation_enabled)
		lrg_canvas_move_focus (self, dir);
	else if (repeat)
		;  /* holding Enter or Escape must not fire again and again */
	else if (key == GRL_KEY_ENTER || key == GRL_KEY_KP_ENTER || key == GRL_KEY_SPACE)
		lrg_canvas_activate_focus (self);
	else if (key == GRL_KEY_ESCAPE)
		cancel (self);
}

/*
 * process_keys:
 *
 * Presses, releases and characters of a frame, in the order they came. A
 * frame filled by hand does not know it: there all presses come first,
 * then the releases, then the characters, and a printable shortcut waits
 * for all of them; in an ordered one it waits only until the next press.
 */
static void
process_keys (LrgCanvas      *self,
              LrgCanvasInput *frame)
{
	LrgCanvasInputEvent e;
	KeyState            state = { { GRL_KEY_NULL }, { LRG_INPUT_MODIFIER_NONE }, 0, FALSE, FALSE };
	guint               n = lrg_canvas_input_get_n_events (frame);
	gboolean            ordered = frame->n_events > 0;
	guint               i;

	for (i = 0; i < n && lrg_canvas_input_get_event (frame, i, &e); i++)
	{
		g_autoptr(LrgUIEvent) event = NULL;

		switch (e.type)
		{
		case LRG_CANVAS_INPUT_EVENT_KEY:
			if (ordered)
				finish_typing (self, &state);
			process_key (self, e.key, e.modifiers, e.repeat, &state);
			break;

		case LRG_CANVAS_INPUT_EVENT_KEY_RELEASE:
			/* Where presses go (focus, else the top popup), bubbling;
			 * releases never trigger shortcuts or navigation */
			event = lrg_ui_event_new_key (LRG_UI_EVENT_KEY_UP, e.key);
			lrg_ui_event_set_modifiers (event, e.modifiers);
			dispatch_event (self, self->focused_widget != NULL ? self->focused_widget
			                                                   : lrg_canvas_get_top_popup (self), event);
			break;

		case LRG_CANVAS_INPUT_EVENT_CHAR:
		default:
			if (state.mnemonic)
				break;
			event = lrg_ui_event_new_text_input (e.codepoint);
			lrg_ui_event_set_modifiers (event, e.modifiers);
			if (dispatch_event (self, self->focused_widget, event))
				state.typed = TRUE;
			break;
		}
	}
	finish_typing (self, &state);
}

void
lrg_canvas_process_input (LrgCanvas            *self,
                          const LrgCanvasInput *input_in)
{
	LrgCanvasInput        frame;
	const LrgCanvasInput *input = &frame;
	gfloat     mx;
	gfloat     my;
	LrgWidget *hit;
	LrgWidget *target;
	guint      unhandled;

	g_return_if_fail (LRG_IS_CANVAS (self));
	g_return_if_fail (input_in != NULL);

	/* Touch gestures rewrite a copy of the frame into mouse input */
	frame = *input_in;
	if (frame.n_touches > 0 || self->touch_state != TOUCH_IDLE)
		recognise_touch (self, &frame);

	/* Remembered for drags started from code during this frame */
	self->buttons_down = frame.buttons_down;
	self->modifiers = frame.modifiers;

	/* A drag eats Escape / cancel (and ends on them or a lost button) */
	if (self->drag_payload != NULL)
		drag_filter_frame (self, &frame);

	/* Focus on a widget that was hidden or disabled since is dropped,
	 * so keys stop reaching it (and bubbling to its ancestors) */
	if (self->focused_widget != NULL &&
	    (!visible_chain (self->focused_widget) || !lrg_widget_get_enabled (self->focused_widget)))
		set_focus (self, NULL, FALSE);

	/* End last frame's activation flash */
	if (self->pulse != NULL)
	{
		if (self->capture != self->pulse)
			lrg_widget_unset_state_flags (self->pulse, LRG_WIDGET_STATE_PRESSED);
		g_clear_object (&self->pulse);
	}

	mx = input->pointer_x;
	my = input->pointer_y;

	/* Pointer target: the captured widget wins while a button is held
	 * (or the popup it opened, while the pointer is over that) */
	hit = lrg_canvas_widget_at_point (self, mx, my);
	target = pointer_target (self, hit);

	update_hover (self, hit);

	/* Movement during a drag belongs to the session alone (modifier
	 * changes count as movement: they can change the action) */
	if (self->drag_payload != NULL)
	{
		if (mx != self->last_mouse_x || my != self->last_mouse_y || input->modifiers != self->drag_mods)
			drag_update (self, mx, my, input->modifiers);
		self->last_mouse_x = mx;
		self->last_mouse_y = my;
	}
	else if (mx != self->last_mouse_x || my != self->last_mouse_y)
	{
		g_autoptr(LrgUIEvent) event = lrg_ui_event_new_mouse_move (mx, my);

		lrg_ui_event_set_modifiers (event, input->modifiers);
		dispatch_event (self, target, event);
		self->last_mouse_x = mx;
		self->last_mouse_y = my;

		/* A captured widget looks pressed only while the pointer is on it
		 * (not once it handed the gesture to a popup it opened) */
		if (self->capture != NULL && self->capture_popup == NULL &&
		    (self->capture_buttons & LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT)))
		{
			if (lrg_widget_contains_point (self->capture, mx, my))
				lrg_widget_set_state_flags (self->capture, LRG_WIDGET_STATE_PRESSED);
			else
				lrg_widget_unset_state_flags (self->capture, LRG_WIDGET_STATE_PRESSED);
		}

		/* Armed drag sources: past a threshold the press becomes a drag */
		if (self->drag_pending->len > 0)
			drag_check_threshold (self, mx, my);
	}

	/* Presses during a drag never reach widgets; with click-to-drop
	 * the left press drops (and its release is swallowed too) */
	if (input->buttons_pressed != 0 && self->drag_payload != NULL)
	{
		const guint left = LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT);

		if (self->drag_click_drop && (input->buttons_pressed & left))
		{
			drag_finish (self, TRUE);
			if ((input->buttons_released & left) == 0)
				self->drag_swallow |= left;
		}
	}
	else if (input->buttons_pressed != 0)
	{
		gint inside_popup = popup_index_of (self, hit);

		g_debug ("canvas click at ui(%.1f, %.1f) -> %s", mx, my,
		         hit != NULL ? G_OBJECT_TYPE_NAME (hit) : "(nothing)");

		/* Clicking outside non-modal popups closes them (the click
		 * still reaches what is underneath) */
		while (self->popups->len > 0 &&
		       (gint) self->popups->len - 1 > inside_popup &&
		       !g_array_index (self->popups, PopupEntry, self->popups->len - 1).modal)
		{
			lrg_canvas_dismiss_popup (self, lrg_canvas_get_top_popup (self));
		}

		if (input->buttons_pressed & LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT))
		{
			if (hit != NULL)
				set_focus (self, focus_target_for (self, hit), FALSE);
			else if (top_modal_index (self) < 0)
				set_focus (self, NULL, FALSE);
		}

		/*
		 * Any button captures the pointer: the widget it went down on
		 * gets MOVE and BUTTON_UP even outside its bounds (drags,
		 * orbit cameras) until every captured button is released.
		 * Only the left button makes it look PRESSED.
		 */
		if (hit != NULL && self->capture == NULL)
		{
			self->capture = g_object_ref (hit);
			self->capture_buttons = 0;
		}
		if (self->capture != NULL)
		{
			self->capture_buttons |= input->buttons_pressed;
			if (input->buttons_pressed & LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT))
				lrg_widget_set_state_flags (self->capture, LRG_WIDGET_STATE_PRESSED);
		}

		target = self->capture != NULL ? self->capture : hit;
		unhandled = dispatch_button (self, target, LRG_UI_EVENT_MOUSE_BUTTON_DOWN,
		                             input->buttons_pressed, input);

		/* An unhandled right press opens the nearest context menu */
		if ((unhandled & LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_RIGHT)) && hit != NULL)
			open_context_menu (self, hit, FALSE, mx, my);

		/* Arm the drag sources of the pressed widget and its ancestors
		 * (not when a press handler started a drag itself) */
		if (self->drag_payload == NULL && self->capture != NULL)
			drag_arm (self, self->capture, input->buttons_pressed, mx, my);
	}

	/* Releases during a drag: the drag button drops, all are swallowed */
	if (input->buttons_released != 0 && self->drag_payload != NULL)
	{
		if (input->buttons_released & self->drag_button)
			drag_finish (self, TRUE);
	}
	else if ((input->buttons_released & ~self->drag_swallow) != 0)
	{
		g_autoptr(LrgWidget) released = self->capture != NULL ? g_object_ref (self->capture) : NULL;

		dispatch_button (self, pointer_target (self, hit),
		                 LRG_UI_EVENT_MOUSE_BUTTON_UP, input->buttons_released & ~self->drag_swallow,
		                 input);

		if (released != NULL && self->capture == released)
		{
			if (input->buttons_released & LRG_CANVAS_BUTTON_MASK (GRL_MOUSE_BUTTON_LEFT))
				lrg_widget_unset_state_flags (released, LRG_WIDGET_STATE_PRESSED);
			self->capture_buttons &= ~input->buttons_released;
			if (self->capture_buttons == 0)
				clear_capture (self);
		}

		/* The press is over: its armed sources go with it */
		if (self->capture == NULL)
			drag_clear_pending (self);
	}
	self->drag_swallow &= ~input->buttons_released;

	/* Wheel */
	if (input->wheel_x != 0.0f || input->wheel_y != 0.0f)
	{
		g_autoptr(LrgUIEvent) event = lrg_ui_event_new_scroll (mx, my, input->wheel_x,
		                                                       input->wheel_y);

		lrg_ui_event_set_modifiers (event, input->modifiers);
		dispatch_event (self, hit, event);
	}

	process_keys (self, &frame);

	/* Gamepad / Tab navigation. Directions are offered to the focused
	 * widget as arrow keys first (a list moves its cursor, a slider
	 * steps); only unhandled ones move focus. */
	if (input->nav == LRG_NAV_DIRECTION_NEXT || input->nav == LRG_NAV_DIRECTION_PREVIOUS)
	{
		/* A Tab request from a hand-built frame: same rules as the key */
		handle_tab (self, input->nav == LRG_NAV_DIRECTION_PREVIOUS
		                  ? (LrgInputModifiers) (input->modifiers | LRG_INPUT_MODIFIER_SHIFT)
		                  : (LrgInputModifiers) (input->modifiers & ~LRG_INPUT_MODIFIER_SHIFT),
		            FALSE);
	}
	else if (input->nav != LRG_NAV_DIRECTION_NONE && self->navigation_enabled)
	{
		static const GrlKey arrows[] = {
			GRL_KEY_NULL, GRL_KEY_UP, GRL_KEY_DOWN, GRL_KEY_LEFT, GRL_KEY_RIGHT
		};
		gboolean handled = FALSE;

		if ((guint) input->nav < G_N_ELEMENTS (arrows) && self->focused_widget != NULL)
		{
			g_autoptr(LrgUIEvent) event = lrg_ui_event_new_key (LRG_UI_EVENT_KEY_DOWN,
			                                                    arrows[input->nav]);

			handled = dispatch_event (self, self->focused_widget, event);
		}
		if (!handled)
			lrg_canvas_move_focus (self, input->nav);
	}
	if (input->activate)
		lrg_canvas_activate_focus (self);
	if (input->cancel)
		cancel (self);

	lrg_canvas_update (self, input->delta_time);
}

/* ==========================================================================
 * Popups
 * ========================================================================== */

LrgPopupPlacement
lrg_canvas_place_popup (gfloat             canvas_width,
                        gfloat             canvas_height,
                        gfloat             anchor_x,
                        gfloat             anchor_y,
                        gfloat             anchor_width,
                        gfloat             anchor_height,
                        gfloat             popup_width,
                        gfloat             popup_height,
                        LrgPopupPlacement  placement,
                        gfloat            *x,
                        gfloat            *y)
{
	LrgPopupPlacement used = placement;
	gfloat            ax = anchor_x;
	gfloat            ay = anchor_y;
	gfloat            aw = anchor_width;
	gfloat            ah = anchor_height;
	gfloat            pw = popup_width;
	gfloat            ph = popup_height;
	gfloat            px = ax;
	gfloat            py = ay;

	switch (placement)
	{
	case LRG_POPUP_PLACEMENT_BELOW:
	case LRG_POPUP_PLACEMENT_ABOVE:
		{
			gboolean below_fits = ay + ah + POPUP_GAP + ph <= canvas_height - POPUP_EDGE;
			gboolean above_fits = ay - POPUP_GAP - ph >= POPUP_EDGE;

			if (placement == LRG_POPUP_PLACEMENT_BELOW)
				used = (below_fits || !above_fits) ? LRG_POPUP_PLACEMENT_BELOW
				                                   : LRG_POPUP_PLACEMENT_ABOVE;
			else
				used = (above_fits || !below_fits) ? LRG_POPUP_PLACEMENT_ABOVE
				                                   : LRG_POPUP_PLACEMENT_BELOW;
			px = ax;
			py = used == LRG_POPUP_PLACEMENT_BELOW ? ay + ah + POPUP_GAP : ay - POPUP_GAP - ph;
		}
		break;

	case LRG_POPUP_PLACEMENT_RIGHT:
	case LRG_POPUP_PLACEMENT_LEFT:
		{
			gboolean right_fits = ax + aw + POPUP_GAP + pw <= canvas_width - POPUP_EDGE;
			gboolean left_fits = ax - POPUP_GAP - pw >= POPUP_EDGE;

			if (placement == LRG_POPUP_PLACEMENT_RIGHT)
				used = (right_fits || !left_fits) ? LRG_POPUP_PLACEMENT_RIGHT
				                                  : LRG_POPUP_PLACEMENT_LEFT;
			else
				used = (left_fits || !right_fits) ? LRG_POPUP_PLACEMENT_LEFT
				                                  : LRG_POPUP_PLACEMENT_RIGHT;
			py = ay;
			px = used == LRG_POPUP_PLACEMENT_RIGHT ? ax + aw + POPUP_GAP : ax - POPUP_GAP - pw;
		}
		break;

	case LRG_POPUP_PLACEMENT_AT_POINTER:
		px = ax;
		py = ay;
		break;

	case LRG_POPUP_PLACEMENT_CENTER:
	default:
		px = (canvas_width - pw) * 0.5f;
		py = (canvas_height - ph) * 0.45f;
		break;
	}

	/* Keep it on the canvas */
	px = CLAMP (px, POPUP_EDGE, MAX (POPUP_EDGE, canvas_width - pw - POPUP_EDGE));
	py = CLAMP (py, POPUP_EDGE, MAX (POPUP_EDGE, canvas_height - ph - POPUP_EDGE));

	*x = roundf (px);
	*y = roundf (py);
	return used;
}

void
lrg_canvas_show_popup (LrgCanvas         *self,
                       LrgWidget         *popup,
                       LrgWidget         *anchor,
                       LrgPopupPlacement  placement,
                       gboolean           modal)
{
	PopupEntry e;
	gfloat     pw;
	gfloat     ph;
	gfloat     ax;
	gfloat     ay;
	gfloat     aw = 0.0f;
	gfloat     ah = 0.0f;
	gfloat     x;
	gfloat     y;

	g_return_if_fail (LRG_IS_CANVAS (self));
	g_return_if_fail (LRG_IS_WIDGET (popup));
	g_return_if_fail (anchor == NULL || LRG_IS_WIDGET (anchor));

	/* Re-opening a popup whose close animation is still running:
	 * drop the ghost so it can be shown again right away */
	{
		guint k;

		for (k = 0; k < self->closing->len; k++)
		{
			if (g_array_index (self->closing, PopupEntry, k).popup == popup)
			{
				_lrg_widget_set_parent (popup, NULL);
				g_array_remove_index (self->closing, k);
				break;
			}
		}
	}
	g_return_if_fail (lrg_widget_get_parent (popup) == NULL);

	/* Size: keep an explicit one, otherwise the preferred size */
	pw = lrg_widget_get_width (popup);
	ph = lrg_widget_get_height (popup);
	if (pw <= 0.0f || ph <= 0.0f)
	{
		gfloat mw;
		gfloat mh;

		lrg_widget_get_preferred_size (popup, &mw, &mh);
		pw = pw > 0.0f ? pw : mw;
		ph = ph > 0.0f ? ph : mh;
	}

	if (anchor != NULL)
	{
		ax = lrg_widget_get_world_x (anchor) - lrg_widget_get_world_x (LRG_WIDGET (self));
		ay = lrg_widget_get_world_y (anchor) - lrg_widget_get_world_y (LRG_WIDGET (self));
		aw = lrg_widget_get_width (anchor);
		ah = lrg_widget_get_height (anchor);
	}
	else
	{
		ax = self->last_mouse_x;
		ay = self->last_mouse_y;
		if (placement != LRG_POPUP_PLACEMENT_AT_POINTER)
			placement = LRG_POPUP_PLACEMENT_CENTER;
	}

	lrg_canvas_place_popup (lrg_widget_get_width (LRG_WIDGET (self)),
	                        lrg_widget_get_height (LRG_WIDGET (self)),
	                        ax, ay, aw, ah, pw, ph, placement, &x, &y);

	/* Parent it to the canvas for coordinates and theme, but keep it
	 * out of the child list: the popup layer paints and hit-tests it */
	_lrg_widget_set_parent (popup, LRG_CONTAINER (self));
	lrg_widget_allocate (popup, x, y, pw, ph);

	if (lrg_widget_get_appear (popup) == LRG_APPEAR_NONE)
		lrg_widget_set_appear (popup, LRG_APPEAR_POP, 0.0f);
	lrg_widget_play_appear (popup);

	memset (&e, 0, sizeof (PopupEntry));
	e.popup = g_object_ref (popup);
	e.anchor = anchor != NULL ? g_object_ref (anchor) : NULL;
	e.modal = modal;
	lrg_spring_init (&e.veil, 0.0f, LRG_MOTION_SMOOTH);
	lrg_spring_set_target (&e.veil, 1.0f);
	lrg_spring_init (&e.close, 1.0f, LRG_MOTION_SNAPPY);
	g_array_append_val (self->popups, e);

	if (anchor != NULL)
		lrg_widget_set_state_flags (anchor, LRG_WIDGET_STATE_OPEN);

	/*
	 * Opened by the widget that holds the pointer (a press opened a
	 * context menu or a menu bar title): hand the gesture on, so the
	 * popup (and submenus above it) get moves and the release while
	 * the pointer is over them. Only the first popup of a gesture
	 * takes it; submenus are covered by being stacked above.
	 */
	if (self->capture != NULL && self->capture_popup == NULL && anchor != NULL &&
	    (self->capture == anchor || lrg_widget_is_ancestor (self->capture, anchor) ||
	     lrg_widget_is_ancestor (anchor, self->capture)))
	{
		self->capture_popup = g_object_ref (popup);
		lrg_widget_unset_state_flags (self->capture, LRG_WIDGET_STATE_PRESSED);
	}

	/* A modal popup takes focus; keep the ring if it came by keyboard */
	if (modal)
	{
		g_autoptr(GPtrArray) scope = focus_scope (self);
		gboolean             keyboard = self->focused_widget != NULL &&
		                                (lrg_widget_get_state_flags (self->focused_widget) &
		                                 LRG_WIDGET_STATE_FOCUS_VISIBLE);

		set_focus (self, scope->len > 0 ? g_ptr_array_index (scope, 0) : NULL, keyboard);
	}
}

void
lrg_canvas_dismiss_popup (LrgCanvas *self,
                          LrgWidget *popup)
{
	gint i;
	gint found = -1;

	g_return_if_fail (LRG_IS_CANVAS (self));
	g_return_if_fail (LRG_IS_WIDGET (popup));

	for (i = 0; i < (gint) self->popups->len; i++)
		if (g_array_index (self->popups, PopupEntry, i).popup == popup)
			found = i;
	if (found < 0)
		return;

	/* Close it and everything stacked above it, newest first */
	for (i = (gint) self->popups->len - 1; i >= found; i--)
	{
		PopupEntry e = g_array_index (self->popups, PopupEntry, i);
		LrgWidget *p = e.popup;

		/* Move the entry out without clearing its references */
		g_array_index (self->popups, PopupEntry, i).popup = NULL;
		g_array_index (self->popups, PopupEntry, i).anchor = NULL;
		g_array_remove_index (self->popups, (guint) i);

		if (e.anchor != NULL)
			lrg_widget_unset_state_flags (e.anchor, LRG_WIDGET_STATE_OPEN);

		/* Drop focus and capture inside it */
		if (self->focused_widget != NULL &&
		    (self->focused_widget == p || lrg_widget_is_ancestor (self->focused_widget, p)))
			set_focus (self, (e.anchor != NULL && lrg_widget_get_focusable (e.anchor)) ? e.anchor : NULL,
			           FALSE);
		if (self->capture != NULL &&
		    (self->capture == p || lrg_widget_is_ancestor (self->capture, p)))
			clear_capture (self);
		if (self->capture_popup == p)
			g_clear_object (&self->capture_popup);
		update_hover (self, NULL);

		/* Fade out as a ghost, then release */
		lrg_spring_set_target (&e.close, 0.0f);
		lrg_spring_set_target (&e.veil, 0.0f);
		g_array_append_val (self->closing, e);

		g_signal_emit (self, signals[SIGNAL_POPUP_DISMISSED], 0, p);
	}
}

LrgWidget *
lrg_canvas_get_top_popup (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), NULL);

	if (self->popups->len == 0)
		return NULL;
	return g_array_index (self->popups, PopupEntry, self->popups->len - 1).popup;
}

guint
lrg_canvas_get_popup_count (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), 0);

	return self->popups->len;
}

/* ==========================================================================
 * Animation, layout and rendering
 * ========================================================================== */

gboolean
lrg_canvas_update (LrgCanvas *self,
                   gfloat     delta_time)
{
	gboolean busy;
	guint    i;
	gint64   start;

	g_return_val_if_fail (LRG_IS_CANVAS (self), FALSE);

	start = self->timing_enabled ? g_get_monotonic_time () : 0;
	self->clock += (gdouble)delta_time;
	busy = lrg_widget_step (LRG_WIDGET (self), delta_time);

	for (i = 0; i < self->popups->len; i++)
	{
		g_autoptr(LrgWidget) popup = g_object_ref (g_array_index (self->popups, PopupEntry, i).popup);

		/* stepping a popup can open or close popups (a submenu timer),
		 * which moves or shrinks the array: look the entry up again */
		busy |= lrg_widget_step (popup, delta_time);
		if (i < self->popups->len && g_array_index (self->popups, PopupEntry, i).popup == popup)
			busy |= lrg_spring_step (&g_array_index (self->popups, PopupEntry, i).veil, delta_time);
	}

	for (i = 0; i < self->overlays->len; i++)
		busy |= lrg_widget_step (g_ptr_array_index (self->overlays, i), delta_time);

	/* The drag preview chip follows the pointer */
	if (self->drag_payload != NULL)
	{
		busy |= lrg_spring_step (&self->chip_x, delta_time);
		busy |= lrg_spring_step (&self->chip_y, delta_time);
		busy |= lrg_spring_step (&self->chip_appear, delta_time);
	}

	/* Closing ghosts: run down, then release */
	for (i = 0; i < self->closing->len;)
	{
		PopupEntry *e = &g_array_index (self->closing, PopupEntry, i);

		lrg_spring_step (&e->veil, delta_time);
		if (lrg_spring_step (&e->close, delta_time) && e->close.value > 0.01f)
		{
			busy = TRUE;
			i++;
			continue;
		}
		_lrg_widget_set_parent (e->popup, NULL);
		g_array_remove_index (self->closing, i);
	}

	if (self->timing_enabled)
		self->step_us = g_get_monotonic_time () - start;
	self->animating = busy;
	return busy;
}

gboolean
lrg_canvas_is_animating (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), FALSE);

	return self->animating;
}

/* paint_veil: dim the canvas under a modal popup */
static void
paint_veil (LrgCanvas  *self,
            PopupEntry *e)
{
	const GrlColor *veil;
	GrlColor        c;
	LrgWidget      *root = LRG_WIDGET (self);

	if (!e->modal || e->veil.value <= 0.0f)
		return;

	veil = lrg_theme_get_color (lrg_widget_get_theme (root), LRG_THEME_COLOR_VEIL);
	lrg_paint_color_with_alpha (veil, ((gfloat) veil->a / 255.0f) * CLAMP (e->veil.value, 0.0f, 1.0f),
	                            &c);
	lrg_paint_list_rect (self->paint, lrg_widget_get_world_x (root), lrg_widget_get_world_y (root),
	                     lrg_widget_get_width (root), lrg_widget_get_height (root), 0.0f, &c);
}

/* queue_layout_all: mark a whole subtree (theme metrics changed) */
static void
queue_layout_all (LrgWidget *widget)
{
	GList *l;

	lrg_widget_queue_layout (widget);
	if (LRG_IS_CONTAINER (widget))
		for (l = lrg_container_get_children (LRG_CONTAINER (widget)); l != NULL; l = l->next)
			queue_layout_all (LRG_WIDGET (l->data));
}

LrgPaintList *
lrg_canvas_record (LrgCanvas *self)
{
	LrgWidget *root;
	LrgTheme  *theme;
	guint      i;
	gint64     start;

	g_return_val_if_fail (LRG_IS_CANVAS (self), NULL);
	root = LRG_WIDGET (self);
	start = self->timing_enabled ? g_get_monotonic_time () : 0;

	/* A different or edited theme can change every preferred size
	 * (font sizes, control heights): lay the whole tree out again */
	theme = lrg_widget_get_theme (root);
	if (theme != self->seen_theme || lrg_theme_get_generation (theme) != self->seen_generation)
	{
		if (self->seen_theme != NULL || self->seen_generation != 0)
		{
			queue_layout_all (root);
			for (i = 0; i < self->popups->len; i++)
				queue_layout_all (g_array_index (self->popups, PopupEntry, i).popup);
			for (i = 0; i < self->overlays->len; i++)
				queue_layout_all (g_ptr_array_index (self->overlays, i));
		}
		g_set_weak_pointer (&self->seen_theme, theme);
		self->seen_generation = lrg_theme_get_generation (theme);
	}

	/* Layout what changed */
	lrg_widget_layout (root);
	for (i = 0; i < self->popups->len; i++)
		lrg_widget_layout (g_array_index (self->popups, PopupEntry, i).popup);
	for (i = 0; i < self->overlays->len; i++)
		lrg_widget_layout (g_ptr_array_index (self->overlays, i));

	/* Inspector timings: layout above, recording below */
	if (self->timing_enabled)
	{
		gint64 now = g_get_monotonic_time ();

		self->layout_us = now - start;
		self->record_us = 0;
		start = now;
	}

	lrg_paint_list_clear (self->paint);

	/*
	 * Frame inputs for effect shaders and curve pulses: the canvas clock
	 * (never a wall clock, so captures are reproducible) and the pointer
	 * in canvas units while it is over the root.
	 */
	lrg_paint_list_set_time (self->paint, self->clock);
	if (self->last_mouse_x >= 0.0f
	    && self->last_mouse_x < lrg_widget_get_world_x (root) + lrg_widget_get_width (root)
	    && self->last_mouse_y >= 0.0f
	    && self->last_mouse_y < lrg_widget_get_world_y (root) + lrg_widget_get_height (root))
		lrg_paint_list_set_pointer (self->paint, self->last_mouse_x, self->last_mouse_y);
	else
		lrg_paint_list_unset_pointer (self->paint);

	if (!lrg_widget_get_visible (root))
		return self->paint;

	if (self->paint_background)
		lrg_paint_list_rect (self->paint, lrg_widget_get_world_x (root), lrg_widget_get_world_y (root),
		                     lrg_widget_get_width (root), lrg_widget_get_height (root), 0.0f,
		                     lrg_theme_get_color (lrg_widget_get_theme (root), LRG_THEME_COLOR_WINDOW));

	/* The tree (the canvas paints its children) */
	_lrg_container_default_paint (root, self->paint);

	/* Ghosts of closing popups shrink towards their anchor */
	for (i = 0; i < self->closing->len; i++)
	{
		PopupEntry *e = &g_array_index (self->closing, PopupEntry, i);
		gfloat      p = CLAMP (e->close.value, 0.0f, 1.0f);
		LrgWidget  *pivot = e->anchor != NULL ? e->anchor : e->popup;
		gfloat      px;
		gfloat      py;
		guint       mark;

		paint_veil (self, e);
		px = lrg_widget_get_world_x (pivot) + lrg_widget_get_width (pivot) * 0.5f;
		py = lrg_widget_get_world_y (pivot) + lrg_widget_get_height (pivot) * 0.5f;
		mark = lrg_paint_list_begin_group (self->paint);
		lrg_widget_paint (e->popup, self->paint);
		lrg_paint_list_transform_group (self->paint, mark, 0.92f + 0.08f * p, px, py, 0.0f, 0.0f, p);
	}

	/* Open popups, oldest first, each modal one with its veil */
	for (i = 0; i < self->popups->len; i++)
	{
		PopupEntry *e = &g_array_index (self->popups, PopupEntry, i);

		paint_veil (self, e);
		lrg_widget_paint (e->popup, self->paint);
	}

	/* The overlay layer, above popups and veils */
	for (i = 0; i < self->overlays->len; i++)
		lrg_widget_paint (g_ptr_array_index (self->overlays, i), self->paint);

	/* Drag and drop: target highlight and preview chip, above all */
	paint_drag (self);

	if (self->timing_enabled)
		self->record_us = g_get_monotonic_time () - start;
	return self->paint;
}

void
lrg_canvas_render (LrgCanvas *self)
{
	g_return_if_fail (LRG_IS_CANVAS (self));

	lrg_canvas_record (self);
	lrg_paint_renderer_render (lrg_paint_renderer_get_default (), self->paint);
}

LrgPaintList *
lrg_canvas_get_paint_list (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), NULL);

	return self->paint;
}

/* ==========================================================================
 * Overlay layer
 * ========================================================================== */

void
lrg_canvas_add_overlay (LrgCanvas *self,
                        LrgWidget *widget)
{
	g_return_if_fail (LRG_IS_CANVAS (self));
	g_return_if_fail (LRG_IS_WIDGET (widget));
	g_return_if_fail (lrg_widget_get_parent (widget) == NULL);

	/* Parented to the canvas for coordinates and theme, but kept out of
	 * the child list: drawn and hit-tested above popups */
	g_ptr_array_add (self->overlays, g_object_ref (widget));
	_lrg_widget_set_parent (widget, LRG_CONTAINER (self));
	lrg_widget_queue_layout (widget);
}

void
lrg_canvas_remove_overlay (LrgCanvas *self,
                           LrgWidget *widget)
{
	g_return_if_fail (LRG_IS_CANVAS (self));
	g_return_if_fail (LRG_IS_WIDGET (widget));

	if (!g_ptr_array_find (self->overlays, widget, NULL))
		return;

	if (self->capture != NULL &&
	    (self->capture == widget || lrg_widget_is_ancestor (self->capture, widget)))
		clear_capture (self);
	update_hover (self, NULL);
	_lrg_widget_set_parent (widget, NULL);
	g_ptr_array_remove (self->overlays, widget);
}

guint
lrg_canvas_get_n_overlays (LrgCanvas *self)
{
	g_return_val_if_fail (LRG_IS_CANVAS (self), 0);

	return self->overlays->len;
}

/* ==========================================================================
 * Inspector hooks (lrg-canvas-private.h)
 * ========================================================================== */

void
_lrg_canvas_set_timing_enabled (LrgCanvas *self,
                                gboolean   enabled)
{
	g_return_if_fail (LRG_IS_CANVAS (self));

	self->timing_enabled = enabled;
}

void
_lrg_canvas_get_timings (LrgCanvas *self,
                         gint64    *step_us,
                         gint64    *layout_us,
                         gint64    *record_us)
{
	g_return_if_fail (LRG_IS_CANVAS (self));

	*step_us = self->step_us;
	*layout_us = self->layout_us;
	*record_us = self->record_us;
}

void
_lrg_canvas_get_layers (LrgCanvas *self,
                        GPtrArray *popups,
                        GPtrArray *overlays)
{
	guint i;

	g_return_if_fail (LRG_IS_CANVAS (self));

	for (i = 0; popups != NULL && i < self->popups->len; i++)
		g_ptr_array_add (popups, g_array_index (self->popups, PopupEntry, i).popup);
	for (i = 0; overlays != NULL && i < self->overlays->len; i++)
		g_ptr_array_add (overlays, g_ptr_array_index (self->overlays, i));
}

LrgWidget *
_lrg_canvas_get_popup_anchor (LrgCanvas *self,
                              LrgWidget *popup)
{
	guint i;

	for (i = 0; i < self->popups->len; i++)
		if (g_array_index (self->popups, PopupEntry, i).popup == popup)
			return g_array_index (self->popups, PopupEntry, i).anchor;
	for (i = 0; i < self->closing->len; i++)
		if (g_array_index (self->closing, PopupEntry, i).popup == popup)
			return g_array_index (self->closing, PopupEntry, i).anchor;
	return NULL;
}

LrgWidget *
_lrg_canvas_find_widget (LrgCanvas   *self,
                         const gchar *name)
{
	LrgWidget *found;
	guint      i;

	g_return_val_if_fail (LRG_IS_CANVAS (self), NULL);
	g_return_val_if_fail (name != NULL, NULL);

	/* The tree first, then open popups (newest first), then overlays */
	found = lrg_widget_find (LRG_WIDGET (self), name);
	for (i = self->popups->len; found == NULL && i > 0; i--)
		found = lrg_widget_find (g_array_index (self->popups, PopupEntry, i - 1).popup, name);
	for (i = 0; found == NULL && i < self->overlays->len; i++)
		found = lrg_widget_find (g_ptr_array_index (self->overlays, i), name);
	return found;
}

void
_lrg_canvas_focus_widget (LrgCanvas *self,
                          LrgWidget *widget)
{
	g_return_if_fail (LRG_IS_CANVAS (self));

	set_focus (self, widget, TRUE);
}

void
_lrg_canvas_emit_quit_requested (LrgCanvas *self)
{
	g_return_if_fail (LRG_IS_CANVAS (self));

	g_signal_emit (self, signals[SIGNAL_QUIT_REQUESTED], 0);
}
