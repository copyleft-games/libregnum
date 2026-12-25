/* lrg-flow-list.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFlowList: a virtualised list whose rows have their own heights.
 *
 * #LrgListView needs equal rows so it can turn an offset into a
 * position. Here the position is an anchor instead: one item and where
 * its top edge is. Rows are measured outwards from it, so a row that
 * grows, or older items arriving above, never move what is being read.
 * Heights of rows never shown are guessed, which only the scrollbar
 * sees.
 */

#include "config.h"

#include <math.h>

#include "lrg-flow-list.h"
#include "lrg-theme.h"
#include "lrg-scrollbar-private.h"
#include "../lrg-enums.h"

/* Rows kept alive beyond the visible ones, on each side */
#define KEEP_ROWS (24)

/* Height assumed before any row was measured */
#define FIRST_GUESS (48.0f)

struct _LrgFlowList
{
	LrgContainer          parent_instance;

	GListModel           *model;
	gulong                changed_id;
	LrgFlowListCreateFunc create;
	LrgFlowListRebindFunc rebind;
	gpointer              user_data;
	GDestroyNotify        destroy;

	GPtrArray            *rows;        /* LrgWidget or NULL, per item */
	GArray               *heights;     /* gfloat, < 0 unknown */
	gfloat                known_sum;   /* of the known heights */
	guint                 known;

	guint                 top;         /* the anchor item */
	gfloat                offset;      /* its top edge in the viewport */
	gboolean              stick;       /* follow the end when there */
	gboolean              at_end;
	guint                 first;       /* visible range */
	guint                 last;
	gboolean              any;

	gfloat                spacing;
	LrgSpring             glide;       /* distance still to scroll */
	LrgSpring             slide;       /* new rows push up from here */
	LrgScrollAxis         axis;        /* only for the scrollbar */
	LrgScrollFx           fx;
	gboolean              in_layout;
	gfloat                laid_width;
};

enum
{
	PROP_0,
	PROP_MODEL,
	PROP_STICK_TO_END,
	PROP_ROW_SPACING,
	PROP_AT_END,
	N_PROPS
};

enum
{
	SIGNAL_SCROLLED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (LrgFlowList, lrg_flow_list, LRG_TYPE_CONTAINER)

/* ==========================================================================
 * Rows
 * ========================================================================== */

static gboolean
animated (LrgFlowList *self)
{
	return lrg_widget_get_motion (LRG_WIDGET (self)) != LRG_MOTION_NONE;
}

/* set_at_end: every change of it is told */
static void
set_at_end (LrgFlowList *self,
            gboolean     at_end)
{
	if (self->at_end == at_end)
		return;
	self->at_end = at_end;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_AT_END]);
}

/* drop_row: forgets the widget of an item, not its height */
static void
drop_row (LrgFlowList *self,
          guint        index)
{
	LrgWidget *row = g_ptr_array_index (self->rows, index);
	gboolean   was = self->in_layout;

	if (row == NULL)
		return;
	self->in_layout = TRUE;
	g_ptr_array_index (self->rows, index) = NULL;
	if (lrg_widget_get_parent (row) == LRG_CONTAINER (self))
		lrg_container_remove_child (LRG_CONTAINER (self), row);
	self->in_layout = was;
}

static void
set_height (LrgFlowList *self,
            guint        index,
            gfloat       height)
{
	gfloat *h = &g_array_index (self->heights, gfloat, index);

	if (*h >= 0.0f)
	{
		self->known_sum -= *h;
		self->known--;
	}
	*h = height;
	if (height >= 0.0f)
	{
		self->known_sum += height;
		self->known++;
	}
}

/* height_of: measured, or the average of those measured so far */
static gfloat
height_of (LrgFlowList *self,
           guint        index)
{
	gfloat h = g_array_index (self->heights, gfloat, index);

	if (h >= 0.0f)
		return h;
	return self->known > 0 ? self->known_sum / (gfloat) self->known : FIRST_GUESS;
}

/*
 * realize:
 *
 * Makes the row of an item if needed and measures it at the list's
 * width.
 *
 * Returns: its height
 */
static gfloat
realize (LrgFlowList *self,
         guint        index,
         gfloat       width)
{
	LrgWidget *row = g_ptr_array_index (self->rows, index);
	gfloat     h = 0.0f;

	if (row == NULL && self->create != NULL)
	{
		g_autoptr(GObject) item = g_list_model_get_item (self->model, index);

		row = self->create (self, item, self->user_data);
		if (row != NULL)
		{
			g_ptr_array_index (self->rows, index) = row;
			lrg_container_add_child (LRG_CONTAINER (self), row);

			/* The container holds the reference from here */
			g_object_unref (row);
		}
	}
	if (row == NULL)
	{
		set_height (self, index, 0.0f);
		return 0.0f;
	}
	if (lrg_widget_get_width (row) != width)
		lrg_widget_set_width (row, width);
	lrg_widget_get_preferred_size (row, NULL, &h);
	h = ceilf (MAX (0.0f, h));
	set_height (self, index, h);
	return h;
}

/* content_height: known heights plus the guess for the rest */
static gfloat
content_height (LrgFlowList *self)
{
	guint  n = self->rows->len;
	gfloat guess = self->known > 0 ? self->known_sum / (gfloat) self->known : FIRST_GUESS;

	if (n == 0)
		return 0.0f;
	return self->known_sum + guess * (gfloat) (n - self->known) + self->spacing * (gfloat) (n - 1);
}

/* offset_before: distance from the content's top to an item */
static gfloat
offset_before (LrgFlowList *self,
               guint        index)
{
	gfloat y = 0.0f;
	guint  i;

	for (i = 0; i < index; i++)
		y += height_of (self, i) + self->spacing;
	return y;
}

/* ==========================================================================
 * Layout
 * ========================================================================== */

/*
 * settle:
 *
 * Measures outwards from the anchor until the viewport is full, then
 * pulls the content back when it would show past either end. The anchor
 * ends up being the first visible item.
 */
static void
settle (LrgFlowList *self,
        gfloat       width,
        gfloat       height)
{
	guint    n = self->rows->len;
	guint    i;
	gfloat   y;
	gfloat   bottom;
	gboolean end;

	self->top = MIN (self->top, n - 1);

	if (self->stick && self->at_end)
	{
		/* Build up from the end */
		y = height;
		i = n;
		while (i > 0 && y > 0.0f)
		{
			i--;
			y -= realize (self, i, width) + (i + 1 < n ? self->spacing : 0.0f);
		}
		self->top = i;
		self->offset = y;
	}

	/* 1. Upwards while there is room above the anchor */
	while (self->offset > 0.0f && self->top > 0)
	{
		self->top--;
		self->offset -= realize (self, self->top, width) + self->spacing;
	}
	if (self->top == 0 && self->offset > 0.0f)
		self->offset = 0.0f;

	/* 2. Downwards to the bottom edge */
	bottom = self->offset;
	for (i = self->top; i < n && bottom < height; i++)
		bottom += realize (self, i, width) + self->spacing;
	bottom -= self->spacing;
	end = i >= n && bottom <= height + 0.5f;

	/* 3. Past the end: move the content down again, filling above */
	if (i >= n && bottom < height)
	{
		self->offset += height - bottom;
		while (self->offset > 0.0f && self->top > 0)
		{
			self->top--;
			self->offset -= realize (self, self->top, width) + self->spacing;
		}

		/* Everything fits: at the end or at the start, as asked */
		if (self->top == 0 && self->offset > 0.0f && !self->stick)
			self->offset = 0.0f;
	}

	/* 4. Skip rows wholly above the top edge */
	while (self->top + 1 < n && self->offset + realize (self, self->top, width) + self->spacing <= 0.0f)
	{
		self->offset += height_of (self, self->top) + self->spacing;
		self->top++;
	}

	set_at_end (self, end);
}

/* place: allocates the visible rows, hides the kept ones, drops the rest */
static void
place (LrgFlowList *self,
       gfloat       width,
       gfloat       height)
{
	guint  n = self->rows->len;
	gfloat pad = lrg_container_get_padding (LRG_CONTAINER (self));
	gfloat y = self->offset + self->slide.value;
	guint  i;

	/* While sliding, rows above the anchor show too */
	while (y > 0.0f && self->slide.value > 0.0f && self->top > 0)
	{
		self->top--;
		self->offset -= realize (self, self->top, width) + self->spacing;
		y = self->offset + self->slide.value;
	}

	self->first = self->last = self->top;
	for (i = self->top; i < n && y < height; i++)
	{
		gfloat     h = realize (self, i, width);
		LrgWidget *row = g_ptr_array_index (self->rows, i);

		if (row != NULL)
		{
			lrg_widget_set_visible (row, TRUE);
			lrg_widget_allocate (row, pad, pad + roundf (y), width, h);
		}
		self->last = i;
		y += h + self->spacing;
	}
	for (i = 0; i < n; i++)
	{
		LrgWidget *row = g_ptr_array_index (self->rows, i);

		if (row == NULL || (i >= self->first && i <= self->last))
			continue;
		if (i + KEEP_ROWS < self->first || i > self->last + KEEP_ROWS)
			drop_row (self, i);
		else
			lrg_widget_set_visible (row, FALSE);
	}
	self->any = TRUE;
}

static void
lrg_flow_list_layout_children (LrgContainer *container)
{
	LrgFlowList *self = LRG_FLOW_LIST (container);
	LrgWidget   *widget = LRG_WIDGET (container);
	gfloat       pad = lrg_container_get_padding (container);
	gfloat       w = MAX (0.0f, lrg_widget_get_width (widget) - pad * 2.0f);
	gfloat       h = MAX (0.0f, lrg_widget_get_height (widget) - pad * 2.0f);
	gfloat       zone;
	gfloat       old_offset = self->offset;
	guint        old_top = self->top;
	guint        i;

	if (self->in_layout || self->axis.bar == NULL)
		return;
	self->in_layout = TRUE;

	/* Another width wraps every row anew */
	if (w != self->laid_width)
	{
		self->laid_width = w;
		for (i = 0; i < self->heights->len; i++)
			g_array_index (self->heights, gfloat, i) = -1.0f;
		self->known = 0;
		self->known_sum = 0.0f;
	}

	if (self->rows->len == 0 || w <= 0.0f || h <= 0.0f)
	{
		self->any = FALSE;
		lrg_widget_set_visible (self->axis.bar, FALSE);
		self->in_layout = FALSE;
		return;
	}

	settle (self, w, h);
	place (self, w, h);

	/* The bar stays the last child, so it is hit before the rows */
	zone = lrg_scroll_bar_zone (widget);
	lrg_scroll_axis_set_extent (&self->axis, content_height (self), h);
	if (!self->axis.dragging)
		lrg_spring_snap (&self->axis.pos,
		                 self->at_end ? lrg_scroll_axis_get_max (&self->axis)
		                              : MIN (offset_before (self, self->top) - self->offset,
		                                     lrg_scroll_axis_get_max (&self->axis)));
	lrg_widget_set_visible (self->axis.bar, lrg_scroll_axis_get_max (&self->axis) > 0.0f);
	if (g_list_last (lrg_container_get_children (container))->data != (gpointer) self->axis.bar)
	{
		lrg_container_remove_child (container, self->axis.bar);
		lrg_container_add_child (container, self->axis.bar);
	}
	lrg_widget_allocate (self->axis.bar, pad + w - zone, pad, zone, h);
	self->in_layout = FALSE;

	if (old_top != self->top || old_offset != self->offset)
		g_signal_emit (self, signals[SIGNAL_SCROLLED], 0);
}

static void
lrg_flow_list_measure (LrgWidget *widget,
                       gfloat    *width,
                       gfloat    *height)
{
	/* A list is as big as its place, never as its content */
	*width = 120.0f;
	*height = 120.0f;
}

/* ==========================================================================
 * Model
 * ========================================================================== */

/*
 * on_items_changed:
 *
 * Keeps rows and heights in step with the model. Replaced items are
 * offered to rebind() first; the anchor moves with its item.
 */
static void
on_items_changed (GListModel  *model,
                  guint        position,
                  guint        removed,
                  guint        added,
                  LrgFlowList *self)
{
	guint  same = MIN (removed, added);
	guint  old_n = self->rows->len;
	gfloat unknown = -1.0f;
	guint  i;

	/*
	 * A list that follows its end is read from the bottom up, and history
	 * comes in above. Hold the last row shown rather than the first: rows
	 * put in below the top one (the older messages of a day whose divider
	 * stays) would push everything down otherwise. Not at the end, which is
	 * held anyway, and not when that row is itself part of the change.
	 */
	if (self->stick && !self->at_end && self->any && self->last > self->top && self->last < old_n &&
	    self->last >= position + removed)
	{
		for (i = self->top; i < self->last; i++)
			self->offset += height_of (self, i) + self->spacing;
		self->top = self->last;
	}

	for (i = position; i < position + same; i++)
	{
		LrgWidget         *row = g_ptr_array_index (self->rows, i);
		g_autoptr(GObject) item = NULL;

		if (row == NULL)
		{
			set_height (self, i, -1.0f);
			continue;
		}
		item = g_list_model_get_item (model, i);
		if (self->rebind == NULL || !self->rebind (self, row, item, self->user_data))
			drop_row (self, i);
	}
	for (i = position + same; i < position + removed; i++)
	{
		drop_row (self, i);
		set_height (self, i, -1.0f);
	}
	if (removed > same)
	{
		g_ptr_array_remove_range (self->rows, position + same, removed - same);
		g_array_remove_range (self->heights, position + same, removed - same);
	}
	for (i = position + same; i < position + added; i++)
	{
		g_ptr_array_insert (self->rows, (gint) i, NULL);
		g_array_insert_val (self->heights, i, unknown);
	}

	/* Items above the anchor came or went: follow the anchor's item */
	if (self->top >= position + removed)
		self->top = self->top - removed + added;
	else if (self->top >= position + same)
	{
		self->top = self->rows->len > 0 ? MIN (position, self->rows->len - 1) : 0;
		self->offset = 0.0f;
	}

	/* New at the end while following it: let them slide in */
	if (self->stick && self->at_end && self->any && old_n > 0 && added > removed && position + removed == old_n &&
	    added - removed <= 3 && animated (self) && self->laid_width > 0.0f)
	{
		gfloat h = self->slide.value;

		self->in_layout = TRUE;
		for (i = old_n; i < self->rows->len; i++)
			h += realize (self, i, self->laid_width) + self->spacing;
		self->in_layout = FALSE;
		lrg_spring_snap (&self->slide, h);
		lrg_spring_set_target (&self->slide, 0.0f);
	}
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

/* ==========================================================================
 * Widget
 * ========================================================================== */

/* shift: moves the content by @distance (positive towards the end) */
static void
shift (LrgFlowList *self,
       gfloat       distance)
{
	if (distance == 0.0f || self->rows->len == 0)
		return;

	/* Leaving the end stops following it; settle() finds it again */
	if (distance < 0.0f)
		set_at_end (self, FALSE);
	self->offset -= distance;
	lrg_scroll_fx_poke (&self->fx);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

static gboolean
lrg_flow_list_step (LrgWidget *widget,
                    gfloat     delta_time)
{
	LrgFlowList *self = LRG_FLOW_LIST (widget);
	gboolean     moving;
	gboolean     keep;
	gfloat       before = self->glide.value;

	if (self->axis.bar == NULL)
		return FALSE;

	/* The glide runs from the distance left down to zero */
	moving = lrg_spring_step (&self->glide, delta_time);
	shift (self, before - self->glide.value);
	if (self->slide.value != 0.0f)
	{
		moving |= lrg_spring_step (&self->slide, delta_time);
		if (fabsf (self->slide.value) < 0.5f)
			lrg_spring_snap (&self->slide, 0.0f);
		lrg_widget_queue_layout (widget);
	}
	keep = self->axis.dragging || (lrg_widget_get_state_flags (self->axis.bar) & LRG_WIDGET_STATE_HOVERED);
	return lrg_scroll_fx_update (&self->fx, keep, delta_time) || moving;
}

static void
lrg_flow_list_style_defaults (LrgWidget      *widget,
                              LrgUIPart       part,
                              LrgWidgetState  state,
                              LrgPartLook    *look)
{
	if (lrg_scroll_style_defaults (lrg_widget_get_theme (widget), part, state, look))
		return;
	LRG_WIDGET_CLASS (lrg_flow_list_parent_class)->style_defaults (widget, part, state, look);
}

static void
lrg_flow_list_paint (LrgWidget    *widget,
                     LrgPaintList *list)
{
	LrgFlowList *self = LRG_FLOW_LIST (widget);
	LrgPartLook  box;
	gfloat       x = lrg_widget_get_world_x (widget);
	gfloat       y = lrg_widget_get_world_y (widget);
	gfloat       w = lrg_widget_get_width (widget);
	gfloat       h = lrg_widget_get_height (widget);
	guint        i;

	lrg_widget_resolve_look (widget, LRG_UI_PART_BOX, &box);
	lrg_widget_paint_box (widget, list, &box, x, y, w, h);
	lrg_paint_list_push_clip (list, x, y, w, h);
	for (i = self->first; self->any && i <= self->last && i < self->rows->len; i++)
	{
		LrgWidget *row = g_ptr_array_index (self->rows, i);

		if (row != NULL)
			lrg_widget_paint (row, list);
	}
	lrg_paint_list_pop_clip (list);
	lrg_scroll_bar_paint (widget, list, &self->axis, TRUE, self->fx.fade.value);
}

/* scroll_to_fraction: the scrollbar was dragged */
static void
scroll_to_bar (LrgFlowList *self)
{
	gfloat y = lrg_scroll_axis_clamp (&self->axis, self->axis.pos.target);
	guint  i = 0;

	if (self->rows->len == 0)
		return;
	if (y >= lrg_scroll_axis_get_max (&self->axis) - 0.5f)
	{
		lrg_flow_list_scroll_to_end (self, FALSE);
		return;
	}
	while (i + 1 < self->rows->len && y > height_of (self, i) + self->spacing)
	{
		y -= height_of (self, i) + self->spacing;
		i++;
	}
	self->top = i;
	self->offset = -y;
	set_at_end (self, FALSE);
	lrg_spring_snap (&self->glide, 0.0f);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

static gboolean
lrg_flow_list_handle_event (LrgWidget        *widget,
                            const LrgUIEvent *event)
{
	LrgFlowList *self = LRG_FLOW_LIST (widget);
	gfloat       h = lrg_widget_get_height (widget);

	switch (lrg_ui_event_get_event_type (event))
	{
	case LRG_UI_EVENT_POINTER_ENTER:
		lrg_scroll_fx_poke (&self->fx);
		return FALSE;

	case LRG_UI_EVENT_MOUSE_MOVE:
		if (!self->axis.dragging)
			return FALSE;
		lrg_scroll_bar_drag (&self->axis, TRUE, lrg_ui_event_get_y (event));
		scroll_to_bar (self);
		return TRUE;

	case LRG_UI_EVENT_MOUSE_BUTTON_DOWN:
		if (lrg_ui_event_get_button (event) != 0 || lrg_ui_event_get_target (event) != self->axis.bar)
			return FALSE;
		{
			gfloat was = self->axis.pos.target;

			lrg_scroll_bar_press (&self->axis, TRUE, lrg_ui_event_get_y (event), FALSE);
			if (!self->axis.dragging)
				lrg_flow_list_scroll_by (self, self->axis.pos.target - was, TRUE);
		}
		lrg_scroll_fx_poke (&self->fx);
		return TRUE;

	case LRG_UI_EVENT_MOUSE_BUTTON_UP:
		if (!self->axis.dragging)
			return FALSE;
		self->axis.dragging = FALSE;
		return TRUE;

	case LRG_UI_EVENT_SCROLL:
		if (lrg_scroll_axis_get_max (&self->axis) <= 0.0f)
			return FALSE;
		lrg_flow_list_scroll_by (self, -lrg_ui_event_get_scroll_y (event) * LRG_SCROLL_WHEEL_STEP * 1.5f, TRUE);
		return TRUE;

	case LRG_UI_EVENT_PAN:
		lrg_flow_list_scroll_by (self, -lrg_ui_event_get_delta_y (event), FALSE);
		return TRUE;

	case LRG_UI_EVENT_PAN_END:
		lrg_flow_list_scroll_by (self, -lrg_ui_event_get_velocity_y (event) * 0.25f, TRUE);
		return TRUE;

	case LRG_UI_EVENT_KEY_DOWN:
		switch (lrg_ui_event_get_key (event))
		{
		case GRL_KEY_PAGE_UP:
			lrg_flow_list_scroll_by (self, -h * 0.9f, TRUE);
			return TRUE;
		case GRL_KEY_PAGE_DOWN:
			lrg_flow_list_scroll_by (self, h * 0.9f, TRUE);
			return TRUE;
		case GRL_KEY_HOME:
			lrg_flow_list_scroll_to (self, 0, 0.0f, FALSE);
			return TRUE;
		case GRL_KEY_END:
			lrg_flow_list_scroll_to_end (self, FALSE);
			return TRUE;
		default:
			return FALSE;
		}

	default:
		return FALSE;
	}
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_flow_list_constructed (GObject *object)
{
	LrgFlowList *self = LRG_FLOW_LIST (object);

	G_OBJECT_CLASS (lrg_flow_list_parent_class)->constructed (object);
	self->in_layout = TRUE;
	self->axis.bar = lrg_scroll_bar_new ("vscrollbar");
	lrg_container_add_child (LRG_CONTAINER (self), self->axis.bar);
	self->in_layout = FALSE;
}

static void
lrg_flow_list_dispose (GObject *object)
{
	LrgFlowList *self = LRG_FLOW_LIST (object);

	lrg_flow_list_set_model (self, NULL);
	self->in_layout = TRUE;
	if (self->destroy != NULL)
		self->destroy (self->user_data);
	self->destroy = NULL;
	self->create = NULL;
	self->rebind = NULL;
	g_clear_object (&self->axis.bar);

	G_OBJECT_CLASS (lrg_flow_list_parent_class)->dispose (object);
}

static void
lrg_flow_list_finalize (GObject *object)
{
	LrgFlowList *self = LRG_FLOW_LIST (object);

	g_clear_pointer (&self->rows, g_ptr_array_unref);
	g_clear_pointer (&self->heights, g_array_unref);

	G_OBJECT_CLASS (lrg_flow_list_parent_class)->finalize (object);
}

static void
lrg_flow_list_get_property (GObject    *object,
                            guint       prop_id,
                            GValue     *value,
                            GParamSpec *pspec)
{
	LrgFlowList *self = LRG_FLOW_LIST (object);

	switch (prop_id)
	{
	case PROP_MODEL:
		g_value_set_object (value, self->model);
		break;
	case PROP_STICK_TO_END:
		g_value_set_boolean (value, self->stick);
		break;
	case PROP_ROW_SPACING:
		g_value_set_float (value, self->spacing);
		break;
	case PROP_AT_END:
		g_value_set_boolean (value, self->at_end);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_flow_list_set_property (GObject      *object,
                            guint         prop_id,
                            const GValue *value,
                            GParamSpec   *pspec)
{
	LrgFlowList *self = LRG_FLOW_LIST (object);

	switch (prop_id)
	{
	case PROP_MODEL:
		lrg_flow_list_set_model (self, g_value_get_object (value));
		break;
	case PROP_STICK_TO_END:
		lrg_flow_list_set_stick_to_end (self, g_value_get_boolean (value));
		break;
	case PROP_ROW_SPACING:
		lrg_flow_list_set_row_spacing (self, g_value_get_float (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_flow_list_class_init (LrgFlowListClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgWidgetClass    *widget_class = LRG_WIDGET_CLASS (klass);
	LrgContainerClass *container_class = LRG_CONTAINER_CLASS (klass);

	object_class->constructed = lrg_flow_list_constructed;
	object_class->dispose = lrg_flow_list_dispose;
	object_class->finalize = lrg_flow_list_finalize;
	object_class->get_property = lrg_flow_list_get_property;
	object_class->set_property = lrg_flow_list_set_property;

	widget_class->measure = lrg_flow_list_measure;
	widget_class->paint = lrg_flow_list_paint;
	widget_class->step = lrg_flow_list_step;
	widget_class->style_defaults = lrg_flow_list_style_defaults;
	widget_class->handle_event = lrg_flow_list_handle_event;
	container_class->layout_children = lrg_flow_list_layout_children;

	/**
	 * LrgFlowList:model:
	 *
	 * The items shown, one row each.
	 */
	properties[PROP_MODEL] =
		g_param_spec_object ("model", "Model", "The items", G_TYPE_LIST_MODEL,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgFlowList:stick-to-end:
	 *
	 * Start at the end and stay there while items are appended, as a
	 * chat does. A few rows line up at the bottom instead of the top.
	 */
	properties[PROP_STICK_TO_END] =
		g_param_spec_boolean ("stick-to-end", "Stick to end", "Follow new items at the end", FALSE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgFlowList:row-spacing:
	 *
	 * Gap between rows.
	 */
	properties[PROP_ROW_SPACING] =
		g_param_spec_float ("row-spacing", "Row spacing", "Gap between rows", 0.0f, G_MAXFLOAT, 0.0f,
		                    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgFlowList:at-end:
	 *
	 * Whether the last row is wholly shown.
	 */
	properties[PROP_AT_END] =
		g_param_spec_boolean ("at-end", "At end", "Whether the end is shown", FALSE,
		                      G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgFlowList::scrolled:
	 * @self: the list
	 *
	 * Other rows are shown than before, or at another place.
	 */
	signals[SIGNAL_SCROLLED] =
		g_signal_new ("scrolled", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 0);

	lrg_widget_class_set_handles_direction (widget_class, TRUE);
}

static void
lrg_flow_list_init (LrgFlowList *self)
{
	self->rows = g_ptr_array_new ();
	self->heights = g_array_new (FALSE, FALSE, sizeof (gfloat));
	lrg_scroll_axis_init (&self->axis);
	lrg_scroll_fx_init (&self->fx);
	lrg_spring_init_full (&self->glide, 0.0f, LRG_SCROLL_RESPONSE, LRG_SCROLL_DAMPING);
	lrg_spring_init_full (&self->slide, 0.0f, 0.32f, 0.9f);
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

/**
 * lrg_flow_list_new:
 *
 * Returns: (transfer full): a new, empty list
 */
LrgFlowList *
lrg_flow_list_new (void)
{
	return g_object_new (LRG_TYPE_FLOW_LIST, NULL);
}

/**
 * lrg_flow_list_set_funcs:
 * @self: an #LrgFlowList
 * @create: (scope notified) (closure user_data) (destroy destroy): makes a row
 * @rebind: (nullable) (scope forever): updates a row in place, or %NULL to always
 *   make a new one
 * @user_data: user data for both
 * @destroy: (nullable): frees @user_data
 *
 * How items become rows. Set this before the model.
 */
void
lrg_flow_list_set_funcs (LrgFlowList           *self,
                         LrgFlowListCreateFunc  create,
                         LrgFlowListRebindFunc  rebind,
                         gpointer               user_data,
                         GDestroyNotify         destroy)
{
	guint i;

	g_return_if_fail (LRG_IS_FLOW_LIST (self));

	if (self->destroy != NULL)
		self->destroy (self->user_data);
	self->create = create;
	self->rebind = rebind;
	self->user_data = user_data;
	self->destroy = destroy;
	for (i = 0; i < self->rows->len; i++)
	{
		drop_row (self, i);
		set_height (self, i, -1.0f);
	}
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

/**
 * lrg_flow_list_get_model:
 * @self: an #LrgFlowList
 *
 * Returns: (transfer none) (nullable): the items shown
 */
GListModel *
lrg_flow_list_get_model (LrgFlowList *self)
{
	g_return_val_if_fail (LRG_IS_FLOW_LIST (self), NULL);
	return self->model;
}

/**
 * lrg_flow_list_set_model:
 * @self: an #LrgFlowList
 * @model: (nullable): the items to show
 *
 * Shows another model, from its start, or from its end with
 * #LrgFlowList:stick-to-end.
 */
void
lrg_flow_list_set_model (LrgFlowList *self,
                         GListModel  *model)
{
	gfloat unknown = -1.0f;
	guint  n;
	guint  i;

	g_return_if_fail (LRG_IS_FLOW_LIST (self));
	g_return_if_fail (model == NULL || G_IS_LIST_MODEL (model));

	if (self->model == model)
		return;
	for (i = 0; i < self->rows->len; i++)
		drop_row (self, i);
	g_ptr_array_set_size (self->rows, 0);
	g_array_set_size (self->heights, 0);
	self->known = 0;
	self->known_sum = 0.0f;
	if (self->model != NULL)
		g_signal_handler_disconnect (self->model, self->changed_id);
	g_set_object (&self->model, model);
	if (model != NULL)
	{
		self->changed_id = g_signal_connect (model, "items-changed", G_CALLBACK (on_items_changed), self);
		n = g_list_model_get_n_items (model);
		g_ptr_array_set_size (self->rows, (gint) n);
		for (i = 0; i < n; i++)
			g_array_append_val (self->heights, unknown);
	}
	self->top = 0;
	self->offset = 0.0f;
	self->first = self->last = 0;
	self->any = FALSE;
	self->at_end = self->stick;
	lrg_spring_snap (&self->glide, 0.0f);
	lrg_spring_snap (&self->slide, 0.0f);
	lrg_widget_queue_layout (LRG_WIDGET (self));
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_MODEL]);
}

/**
 * lrg_flow_list_get_stick_to_end:
 * @self: an #LrgFlowList
 *
 * Returns: whether the list follows its end
 */
gboolean
lrg_flow_list_get_stick_to_end (LrgFlowList *self)
{
	g_return_val_if_fail (LRG_IS_FLOW_LIST (self), FALSE);
	return self->stick;
}

/**
 * lrg_flow_list_set_stick_to_end:
 * @self: an #LrgFlowList
 * @stick: whether to follow the end
 */
void
lrg_flow_list_set_stick_to_end (LrgFlowList *self,
                                gboolean     stick)
{
	g_return_if_fail (LRG_IS_FLOW_LIST (self));

	stick = !!stick;
	if (self->stick == stick)
		return;
	self->stick = stick;
	if (stick && !self->any)
		self->at_end = TRUE;
	lrg_widget_queue_layout (LRG_WIDGET (self));
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_STICK_TO_END]);
}

/**
 * lrg_flow_list_get_row_spacing:
 * @self: an #LrgFlowList
 *
 * Returns: the gap between rows
 */
gfloat
lrg_flow_list_get_row_spacing (LrgFlowList *self)
{
	g_return_val_if_fail (LRG_IS_FLOW_LIST (self), 0.0f);
	return self->spacing;
}

/**
 * lrg_flow_list_set_row_spacing:
 * @self: an #LrgFlowList
 * @spacing: the gap between rows
 */
void
lrg_flow_list_set_row_spacing (LrgFlowList *self,
                               gfloat       spacing)
{
	g_return_if_fail (LRG_IS_FLOW_LIST (self));

	spacing = MAX (0.0f, spacing);
	if (self->spacing == spacing)
		return;
	self->spacing = spacing;
	lrg_widget_queue_layout (LRG_WIDGET (self));
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ROW_SPACING]);
}

/**
 * lrg_flow_list_get_at_end:
 * @self: an #LrgFlowList
 *
 * Returns: whether the last row is wholly shown
 */
gboolean
lrg_flow_list_get_at_end (LrgFlowList *self)
{
	g_return_val_if_fail (LRG_IS_FLOW_LIST (self), FALSE);
	return self->at_end;
}

/**
 * lrg_flow_list_get_visible_range:
 * @self: an #LrgFlowList
 * @first: (out) (optional): first row on screen
 * @last: (out) (optional): last row on screen
 *
 * Returns: %FALSE while nothing is shown
 */
gboolean
lrg_flow_list_get_visible_range (LrgFlowList *self,
                                 guint       *first,
                                 guint       *last)
{
	g_return_val_if_fail (LRG_IS_FLOW_LIST (self), FALSE);

	if (first != NULL)
		*first = self->first;
	if (last != NULL)
		*last = self->last;
	return self->any && self->rows->len > 0;
}

/**
 * lrg_flow_list_get_row:
 * @self: an #LrgFlowList
 * @index: an item's position
 *
 * Returns: (transfer none) (nullable): its row, or %NULL when the item
 *   is too far from the screen to have one
 */
LrgWidget *
lrg_flow_list_get_row (LrgFlowList *self,
                       guint        index)
{
	g_return_val_if_fail (LRG_IS_FLOW_LIST (self), NULL);
	return index < self->rows->len ? g_ptr_array_index (self->rows, index) : NULL;
}

/**
 * lrg_flow_list_get_n_rows:
 * @self: an #LrgFlowList
 *
 * Returns: how many rows exist right now, on screen or kept near it
 */
guint
lrg_flow_list_get_n_rows (LrgFlowList *self)
{
	guint n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_FLOW_LIST (self), 0);

	for (i = 0; i < self->rows->len; i++)
		n += g_ptr_array_index (self->rows, i) != NULL;
	return n;
}

/**
 * lrg_flow_list_scroll_by:
 * @self: an #LrgFlowList
 * @distance: how far, positive towards the end
 * @animate: glide there instead of jumping
 */
void
lrg_flow_list_scroll_by (LrgFlowList *self,
                         gfloat       distance,
                         gboolean     animate)
{
	g_return_if_fail (LRG_IS_FLOW_LIST (self));

	if (animate && animated (self))
	{
		gfloat left = self->glide.value + distance;

		/* A turn answers at once instead of finishing the old way */
		if (left * distance < 0.0f)
			left = distance;
		if (distance > 0.0f && self->at_end)
			return;
		self->glide.value = left;
		self->glide.target = 0.0f;
		lrg_scroll_fx_poke (&self->fx);
		return;
	}
	lrg_spring_snap (&self->glide, 0.0f);
	shift (self, distance);
}

/**
 * lrg_flow_list_scroll_to:
 * @self: an #LrgFlowList
 * @index: an item's position
 * @align: where its row goes: 0 at the top, 0.5 in the middle, 1 at the
 *   bottom
 * @animate: glide there when the row is near
 */
void
lrg_flow_list_scroll_to (LrgFlowList *self,
                         guint        index,
                         gfloat       align,
                         gboolean     animate)
{
	gfloat pad;
	gfloat h;
	gfloat goal;

	g_return_if_fail (LRG_IS_FLOW_LIST (self));

	if (index >= self->rows->len)
		return;
	pad = lrg_container_get_padding (LRG_CONTAINER (self));
	h = MAX (0.0f, lrg_widget_get_height (LRG_WIDGET (self)) - pad * 2.0f);
	self->in_layout = TRUE;
	goal = CLAMP (align, 0.0f, 1.0f) *
	       (h - (self->laid_width > 0.0f ? realize (self, index, self->laid_width) : height_of (self, index)));
	self->in_layout = FALSE;
	lrg_spring_snap (&self->slide, 0.0f);

	if (animate && animated (self) && self->any && index + KEEP_ROWS >= self->first && index <= self->last + KEEP_ROWS)
	{
		gfloat y = self->offset;
		guint  i;

		/* Real heights on the way, or it would stop short */
		self->in_layout = TRUE;
		for (i = self->top; i < index; i++)
			y += realize (self, i, self->laid_width) + self->spacing;
		for (i = self->top; i > index; i--)
			y -= realize (self, i - 1, self->laid_width) + self->spacing;
		self->in_layout = FALSE;
		lrg_spring_snap (&self->glide, 0.0f);
		self->glide.value = y - goal;
		return;
	}
	lrg_spring_snap (&self->glide, 0.0f);
	self->top = index;
	self->offset = goal;
	set_at_end (self, FALSE);
	lrg_scroll_fx_poke (&self->fx);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}

/**
 * lrg_flow_list_scroll_to_end:
 * @self: an #LrgFlowList
 * @animate: glide there when the end is near
 */
void
lrg_flow_list_scroll_to_end (LrgFlowList *self,
                             gboolean     animate)
{
	g_return_if_fail (LRG_IS_FLOW_LIST (self));

	if (self->rows->len == 0)
		return;
	if (animate && self->any && self->last + KEEP_ROWS >= self->rows->len)
	{
		lrg_flow_list_scroll_to (self, self->rows->len - 1, 1.0f, TRUE);
		return;
	}
	lrg_spring_snap (&self->glide, 0.0f);

	/* Not only for lists that stick: build up from the last item */
	self->top = self->rows->len - 1;
	self->offset = 0.0f;
	set_at_end (self, TRUE);
	lrg_widget_queue_layout (LRG_WIDGET (self));
}
