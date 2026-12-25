/* lrg-input-method.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgInputMethod: composing text (Chinese, Japanese, Korean, ...) in entries.
 *
 * An input method turns several keys into one character and shows what it is
 * about to become (the preedit) before it is entered. The window library
 * reports finished characters of a keyboard only. This speaks to the
 * compositor itself (text-input-unstable-v3) on the same connection: an
 * event queue, a registry and a seat of its own, so nothing of the window
 * library's is touched. The library reads the socket as it always does; the
 * events meant for us wait in our queue until lrg_input_method_update().
 *
 * Nothing here waits for the compositor: globals are bound when they are
 * announced, and until then there is simply no input method.
 *
 * A password entry never has one: it could learn, show or suggest what is
 * typed. For the same reason the text around the caret is not sent.
 */

#include "config.h"

#include <math.h>
#include <raylib.h>
#include <string.h>

#include "lrg-input-method.h"
#include "lrg-text-area.h"
#include "lrg-text-input.h"
#include "lrg-wayland-private.h"

#ifdef LRG_HAS_WAYLAND_INPUT
#include <wayland-client.h>
#include "text-input-unstable-v3-client-protocol.h"
/* its tables, private to this file's library */
#include "text-input-unstable-v3-protocol.c"
#endif

/* The longest text taken at once from an input method, in bytes */
#define MAX_COMMIT (64 * 1024)

struct _LrgInputMethod
{
	GObject    parent_instance;

	LrgWidget *target;            /* the entry served (weak) */
	gboolean   allowed;           /* the "enabled" property */
	gboolean   changed;           /* something was applied since the last update */

	/* the application itself, served instead of an entry */
	LrgInputMethodFunc client;
	gpointer           client_data;
	GDestroyNotify     client_destroy;
	gboolean           client_composing;
	gfloat             client_rect[3];   /* x, y, height */
#ifdef LRG_HAS_WAYLAND_INPUT
	gboolean   of_window;         /* the window's connection: gone with it */
	struct wl_display             *display;
	struct wl_surface             *surface;
	struct wl_event_queue         *queue;
	struct wl_registry            *registry;
	struct wl_seat                *seat;
	struct zwp_text_input_manager_v3 *manager;
	struct zwp_text_input_v3      *input;
	gboolean   entered;           /* our surface has the text focus */
	gboolean   enabled;           /* switched on at the compositor */
	gboolean   dispatching;
	gint       rect[4];           /* last told, in window units */

	/* what came since the last done */
	gchar     *preedit;
	gint       preedit_cursor;
	gchar     *commit;
	guint      delete_before;
	guint      delete_after;
#endif
};

enum
{
	PROP_0,
	PROP_ENABLED,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_DELETE_SURROUNDING,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (LrgInputMethod, lrg_input_method, G_TYPE_OBJECT)

/* takes_text: an entry somebody can write in, and no password */
static gboolean
takes_text (LrgWidget *widget)
{
	if (widget == NULL || !lrg_widget_get_enabled (widget))
		return FALSE;
	if (LRG_IS_TEXT_AREA (widget))
		return lrg_text_area_get_editable (LRG_TEXT_AREA (widget));
	return LRG_IS_TEXT_INPUT (widget) && !lrg_text_input_get_password_mode (LRG_TEXT_INPUT (widget));
}

/* preedit_of: what an entry shows as being composed */
static const gchar *
preedit_of (LrgWidget *widget)
{
	if (widget == NULL)
		return NULL;
	return LRG_IS_TEXT_AREA (widget) ? lrg_text_area_get_preedit (LRG_TEXT_AREA (widget))
	                                 : lrg_text_input_get_preedit (LRG_TEXT_INPUT (widget));
}

static void
show_preedit (LrgInputMethod *self,
              const gchar    *text,
              gint            cursor)
{
	LrgWidget *widget = self->target;

	if (widget == NULL)
		return;
	/* a caret that moved in the same text has to be drawn as well */
	if (text != NULL || preedit_of (widget) != NULL)
		self->changed = TRUE;
	if (LRG_IS_TEXT_AREA (widget))
		lrg_text_area_set_preedit (LRG_TEXT_AREA (widget), text, cursor);
	else
		lrg_text_input_set_preedit (LRG_TEXT_INPUT (widget), text, cursor);
}

static void
set_target (LrgInputMethod *self,
            LrgWidget      *widget)
{
	if (self->target == widget)
		return;
	/* what was being composed there is given up */
	show_preedit (self, NULL, 0);
	g_set_weak_pointer (&self->target, widget);
}

/* tell_client: hands on what was entered and what is composed */
static void
tell_client (LrgInputMethod *self,
             const gchar    *commit,
             const gchar    *preedit,
             gint            cursor)
{
	LrgInputMethodFunc func = self->client;

	if (commit != NULL && *commit == '\0')
		commit = NULL;
	if (preedit != NULL && *preedit == '\0')
		preedit = NULL;
	/* nothing entered, nothing composed, nothing to take away */
	if (func == NULL || (commit == NULL && preedit == NULL && !self->client_composing))
		return;
	self->client_composing = preedit != NULL;
	self->changed = TRUE;
	func (self, commit, preedit, preedit != NULL ? cursor : -1, self->client_data);
}

#ifdef LRG_HAS_WAYLAND_INPUT

/* ==========================================================================
 * What the input method did
 * ========================================================================== */

/* delete_around: bytes before and after the caret, whole characters only */
static void
delete_around (LrgWidget *widget,
               guint      before,
               guint      after)
{
	if (LRG_IS_TEXT_AREA (widget))
	{
		LrgTextArea *area = LRG_TEXT_AREA (widget);
		const gchar *text = lrg_text_area_get_text (area);
		gsize        at = lrg_text_area_get_cursor (area);
		gsize        start = at - MIN (at, (gsize) before);
		gsize        end = MIN (strlen (text), at + (gsize) after);

		while (start > 0 && ((guchar) text[start] & 0xC0) == 0x80)
			start--;
		while (text[end] != '\0' && ((guchar) text[end] & 0xC0) == 0x80)
			end++;
		lrg_text_area_replace_range (area, start, end, "");
	}
	else
	{
		LrgTextInput *input = LRG_TEXT_INPUT (widget);
		const gchar  *text = lrg_text_input_get_text (input);
		gint          at = lrg_text_input_get_cursor_position (input);
		gsize         byte;
		gsize         start;
		gsize         end;
		g_autofree gchar *rest = NULL;

		if (text == NULL)
			return;
		byte = (gsize) (g_utf8_offset_to_pointer (text, at) - text);
		start = byte - MIN (byte, (gsize) before);
		end = MIN (strlen (text), byte + (gsize) after);
		while (start > 0 && ((guchar) text[start] & 0xC0) == 0x80)
			start--;
		while (text[end] != '\0' && ((guchar) text[end] & 0xC0) == 0x80)
			end++;
		at = (gint) g_utf8_pointer_to_offset (text, text + start);
		rest = g_strdup (text);
		memmove (rest + start, rest + end, strlen (rest + end) + 1);
		lrg_text_input_set_text (input, rest);
		lrg_text_input_set_cursor_position (input, at);
	}
}

static void
clear_pending (LrgInputMethod *self)
{
	g_clear_pointer (&self->preedit, g_free);
	g_clear_pointer (&self->commit, g_free);
	self->preedit_cursor = 0;
	self->delete_before = 0;
	self->delete_after = 0;
}

static void
on_enter (void                     *data,
          struct zwp_text_input_v3 *input,
          struct wl_surface        *surface)
{
	LrgInputMethod *self = data;

	(void) input;
	self->entered = surface == self->surface;
}

static void
on_leave (void                     *data,
          struct zwp_text_input_v3 *input,
          struct wl_surface        *surface)
{
	LrgInputMethod *self = data;

	(void) input;
	(void) surface;
	self->entered = FALSE;
	/* the compositor forgets it with the focus: told again on return */
	self->enabled = FALSE;
	clear_pending (self);
	show_preedit (self, NULL, 0);
	tell_client (self, NULL, NULL, -1);
}

static void
on_preedit (void                     *data,
            struct zwp_text_input_v3 *input,
            const char               *text,
            int32_t                   cursor_begin,
            int32_t                   cursor_end)
{
	LrgInputMethod *self = data;

	(void) input;
	(void) cursor_end;
	g_free (self->preedit);
	self->preedit = text != NULL && strlen (text) <= MAX_COMMIT ? g_utf8_make_valid (text, -1) : NULL;
	self->preedit_cursor = cursor_begin;
}

static void
on_commit (void                     *data,
           struct zwp_text_input_v3 *input,
           const char               *text)
{
	LrgInputMethod *self = data;

	(void) input;
	g_free (self->commit);
	self->commit = text != NULL && strlen (text) <= MAX_COMMIT ? g_utf8_make_valid (text, -1) : NULL;
}

static void
on_delete (void                     *data,
           struct zwp_text_input_v3 *input,
           uint32_t                  before,
           uint32_t                  after)
{
	LrgInputMethod *self = data;

	(void) input;
	self->delete_before = before;
	self->delete_after = after;
}

/* The events before it take effect together, in the protocol's order */
static void
on_done (void                     *data,
         struct zwp_text_input_v3 *input,
         uint32_t                  serial)
{
	LrgInputMethod *self = data;

	(void) input;
	(void) serial;
	if (self->enabled && self->client != NULL)
	{
		g_autofree gchar *commit = g_steal_pointer (&self->commit);
		g_autofree gchar *preedit = g_steal_pointer (&self->preedit);
		gint              cursor = self->preedit_cursor;
		guint             before = self->delete_before;
		guint             after = self->delete_after;

		/* A handler may end the client's turn: nothing of it is kept over
		 * the calls, and tell_client() looks whether there still is one */
		clear_pending (self);
		if (before > 0 || after > 0)
			g_signal_emit (self, signals[SIGNAL_DELETE_SURROUNDING], 0, before, after);
		tell_client (self, commit, preedit, cursor);
	}
	else if (self->enabled && takes_text (self->target))
	{
		show_preedit (self, NULL, 0);
		if (self->delete_before > 0 || self->delete_after > 0)
		{
			delete_around (self->target, self->delete_before, self->delete_after);
			self->changed = TRUE;
		}
		if (self->commit != NULL && *self->commit != '\0')
		{
			self->changed = TRUE;
			if (LRG_IS_TEXT_AREA (self->target))
				lrg_text_area_insert (LRG_TEXT_AREA (self->target), self->commit);
			else
				lrg_text_input_insert_text (LRG_TEXT_INPUT (self->target), self->commit);
		}
		show_preedit (self, self->preedit, self->preedit_cursor);
	}
	clear_pending (self);
}

/* by name: later versions of the protocol have more events, which version 1,
 * the one bound, never sends */
static const struct zwp_text_input_v3_listener input_listener = {
	.enter = on_enter,
	.leave = on_leave,
	.preedit_string = on_preedit,
	.commit_string = on_commit,
	.delete_surrounding_text = on_delete,
	.done = on_done
};

/* ==========================================================================
 * The connection
 * ========================================================================== */

static void
on_global (void               *data,
           struct wl_registry *registry,
           uint32_t            name,
           const char         *interface,
           uint32_t            version)
{
	LrgInputMethod *self = data;

	(void) version;
	if (self->seat == NULL && strcmp (interface, wl_seat_interface.name) == 0)
		self->seat = wl_registry_bind (registry, name, &wl_seat_interface, 1);
	else if (self->manager == NULL && strcmp (interface, zwp_text_input_manager_v3_interface.name) == 0)
		self->manager = wl_registry_bind (registry, name, &zwp_text_input_manager_v3_interface, 1);
	if (self->seat != NULL && self->manager != NULL && self->input == NULL)
	{
		self->input = zwp_text_input_manager_v3_get_text_input (self->manager, self->seat);
		zwp_text_input_v3_add_listener (self->input, &input_listener, self);
	}
}

static void
on_global_remove (void               *data,
                  struct wl_registry *registry,
                  uint32_t            name)
{
	(void) data;
	(void) registry;
	(void) name;
}

static const struct wl_registry_listener registry_listener = { on_global, on_global_remove };

static void
connect_to (LrgInputMethod *self,
            gpointer        display,
            gpointer        surface)
{
	struct wl_display *wrapped;

	if (display == NULL)
		return;
	self->display = display;
	self->surface = surface;
	self->queue = wl_display_create_queue (self->display);
	wrapped = wl_proxy_create_wrapper (self->display);
	wl_proxy_set_queue ((struct wl_proxy *) wrapped, self->queue);
	self->registry = wl_display_get_registry (wrapped);
	wl_proxy_wrapper_destroy (wrapped);
	wl_registry_add_listener (self->registry, &registry_listener, self);
}

/* tell: the entry's place, and whether there is one, when either changed */
static void
tell (LrgInputMethod *self,
      gfloat          scale)
{
	gboolean wanted = self->entered && self->allowed && (self->target != NULL || self->client != NULL);
	gfloat   x = 0.0f;
	gfloat   y = 0.0f;
	gfloat   h = 0.0f;
	gint     rect[4];

	if (!wanted)
	{
		if (self->enabled)
		{
			zwp_text_input_v3_disable (self->input);
			zwp_text_input_v3_commit (self->input);
			self->enabled = FALSE;
		}
		return;
	}
	if (self->client != NULL)
	{
		x = self->client_rect[0];
		y = self->client_rect[1];
		h = self->client_rect[2];
	}
	else if (LRG_IS_TEXT_AREA (self->target))
		lrg_text_area_get_cursor_rect (LRG_TEXT_AREA (self->target), &x, &y, &h);
	else
		lrg_text_input_get_cursor_rect (LRG_TEXT_INPUT (self->target), &x, &y, &h);
	rect[0] = (gint) floorf (x * scale);
	rect[1] = (gint) floorf (y * scale);
	rect[2] = 1;
	rect[3] = MAX (1, (gint) ceilf (h * scale));
	if (self->enabled && memcmp (rect, self->rect, sizeof (rect)) == 0)
		return;
	if (!self->enabled)
	{
		zwp_text_input_v3_enable (self->input);
		zwp_text_input_v3_set_content_type (self->input, ZWP_TEXT_INPUT_V3_CONTENT_HINT_NONE,
		                                    ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NORMAL);
		self->enabled = TRUE;
	}
	memcpy (self->rect, rect, sizeof (rect));
	zwp_text_input_v3_set_cursor_rectangle (self->input, rect[0], rect[1], rect[2], rect[3]);
	zwp_text_input_v3_commit (self->input);
}

/* window_gone: whether the connection went with its window */
static gboolean
window_gone (LrgInputMethod *self)
{
	return self->of_window && !IsWindowReady ();
}

/* pump: applies what has arrived */
static void
pump (LrgInputMethod *self)
{
	/* not from inside a client's function */
	if (self->display == NULL || self->dispatching)
		return;
	self->dispatching = TRUE;
	g_object_ref (self);
	wl_display_dispatch_queue_pending (self->display, self->queue);
	self->dispatching = FALSE;
	g_object_unref (self);
}

/* switch_off: until tell() finds somebody to write for again */
static void
switch_off (LrgInputMethod *self)
{
	if (self->enabled && self->input != NULL)
	{
		zwp_text_input_v3_disable (self->input);
		zwp_text_input_v3_commit (self->input);
	}
	self->enabled = FALSE;
}

#endif /* LRG_HAS_WAYLAND_INPUT */

/*
 * change_hands:
 *
 * Before text goes to somebody else: what has arrived belongs to who had it
 * until now, what is half composed is given up.
 */
static void
change_hands (LrgInputMethod *self)
{
#ifdef LRG_HAS_WAYLAND_INPUT
	if (!window_gone (self))
	{
		pump (self);
		switch_off (self);
	}
#endif
	set_target (self, NULL);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

/* drop_client: the entry with the focus is served again */
static void
drop_client (LrgInputMethod *self)
{
	GDestroyNotify destroy = self->client_destroy;
	gpointer       data = self->client_data;

	self->client = NULL;
	self->client_data = NULL;
	self->client_destroy = NULL;
	if (destroy != NULL)
		destroy (data);
}

static void
lrg_input_method_get_property (GObject    *object,
                               guint       prop_id,
                               GValue     *value,
                               GParamSpec *pspec)
{
	switch (prop_id)
	{
	case PROP_ENABLED:
		g_value_set_boolean (value, LRG_INPUT_METHOD (object)->allowed);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_input_method_set_property (GObject      *object,
                               guint         prop_id,
                               const GValue *value,
                               GParamSpec   *pspec)
{
	switch (prop_id)
	{
	case PROP_ENABLED:
		lrg_input_method_set_enabled (LRG_INPUT_METHOD (object), g_value_get_boolean (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_input_method_dispose (GObject *object)
{
	LrgInputMethod *self = LRG_INPUT_METHOD (object);

	set_target (self, NULL);
	drop_client (self);
#ifdef LRG_HAS_WAYLAND_INPUT
	clear_pending (self);
	/* a window that closed took the connection along */
	if (self->display != NULL && !window_gone (self))
	{
		g_clear_pointer (&self->input, zwp_text_input_v3_destroy);
		g_clear_pointer (&self->manager, zwp_text_input_manager_v3_destroy);
		g_clear_pointer (&self->seat, wl_seat_destroy);
		g_clear_pointer (&self->registry, wl_registry_destroy);
		g_clear_pointer (&self->queue, wl_event_queue_destroy);
	}
	self->display = NULL;
	self->input = NULL;
#endif
	G_OBJECT_CLASS (lrg_input_method_parent_class)->dispose (object);
}

static void
lrg_input_method_class_init (LrgInputMethodClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = lrg_input_method_dispose;
	object_class->get_property = lrg_input_method_get_property;
	object_class->set_property = lrg_input_method_set_property;

	/**
	 * LrgInputMethod:enabled:
	 *
	 * Whether text may be composed at all. Off, the compositor is told that
	 * nobody is written for, and keys arrive as from a plain keyboard.
	 *
	 * Since: 0.37.0
	 */
	properties[PROP_ENABLED] =
		g_param_spec_boolean ("enabled", "Enabled", "Whether text may be composed", TRUE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgInputMethod::delete-surrounding:
	 * @self: the input method
	 * @before: bytes of UTF-8 to delete before the caret
	 * @after: bytes of UTF-8 to delete after it
	 *
	 * The input method takes back text of a client
	 * (lrg_input_method_set_client()), what it entered before for example.
	 * It comes before the client's function is called with the rest of the
	 * same step; a preedit is still shown then and is not counted. The
	 * counts are another program's: they may exceed the text, or end inside
	 * of a character. A client that cannot delete does not connect.
	 *
	 * Since: 0.37.1
	 */
	signals[SIGNAL_DELETE_SURROUNDING] =
		g_signal_new ("delete-surrounding", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_UINT);
}

static void
lrg_input_method_init (LrgInputMethod *self)
{
	self->allowed = TRUE;
}

/**
 * lrg_input_method_new:
 *
 * Input methods for the window that is open. Make it after the window and
 * drop it before the window closes.
 *
 * On X11, where the window library asks the input method itself, and in a
 * build without Wayland it does nothing.
 *
 * Returns: (transfer full): a new #LrgInputMethod
 *
 * Since: 0.35.4
 */
LrgInputMethod *
lrg_input_method_new (void)
{
	LrgInputMethod *self = g_object_new (LRG_TYPE_INPUT_METHOD, NULL);

#ifdef LRG_HAS_WAYLAND_INPUT
	self->of_window = TRUE;
	connect_to (self, _lrg_wayland_window_display (), _lrg_wayland_window_surface ());
#endif
	return self;
}

LrgInputMethod *
_lrg_input_method_new_for_display (gpointer display,
                                   gpointer surface)
{
	LrgInputMethod *self = g_object_new (LRG_TYPE_INPUT_METHOD, NULL);

#ifdef LRG_HAS_WAYLAND_INPUT
	connect_to (self, display, surface);
#else
	(void) display;
	(void) surface;
#endif
	return self;
}

/**
 * lrg_input_method_get_available:
 * @self: an #LrgInputMethod
 *
 * Returns: whether the compositor offers input methods; %FALSE for the
 *   first moments, until it said so
 *
 * Since: 0.35.4
 */
gboolean
lrg_input_method_get_available (LrgInputMethod *self)
{
	g_return_val_if_fail (LRG_IS_INPUT_METHOD (self), FALSE);

#ifdef LRG_HAS_WAYLAND_INPUT
	return self->input != NULL;
#else
	return FALSE;
#endif
}

/**
 * lrg_input_method_get_composing:
 * @self: an #LrgInputMethod
 *
 * Whether text is being composed. Keys with a meaning of their own
 * (Escape closing something, Enter sending) belong to the input method
 * meanwhile; the compositor keeps them, but not every one does.
 *
 * Before 0.37.0 it was %FALSE for an #LrgTextInput.
 *
 * Returns: whether there is a preedit, in the entry served or the
 *   application's own (lrg_input_method_set_client())
 *
 * Since: 0.35.4
 */
gboolean
lrg_input_method_get_composing (LrgInputMethod *self)
{
	g_return_val_if_fail (LRG_IS_INPUT_METHOD (self), FALSE);

	return self->client != NULL ? self->client_composing : preedit_of (self->target) != NULL;
}

/**
 * lrg_input_method_update:
 * @self: an #LrgInputMethod
 * @canvas: the canvas whose focused entry is written in
 * @scale: window units per canvas unit
 *
 * Call it once a frame after the window's events were read. Applies what
 * the input method entered to the entry with the focus, and tells it where
 * the caret is. Passwords (#LrgTextInput:password-mode) are left alone.
 *
 * With a client (lrg_input_method_set_client()) it is served instead of the
 * entry with the focus.
 *
 * Returns: whether anything was applied since the last call (text entered or
 *   taken back, a preedit shown, changed or removed), so that a program that
 *   draws only when something changed knows to draw. It returned nothing
 *   before 0.37.0
 *
 * Since: 0.35.4
 */
gboolean
lrg_input_method_update (LrgInputMethod *self,
                         LrgCanvas      *canvas,
                         gfloat          scale)
{
	LrgWidget *focus;
	gboolean   changed;

	g_return_val_if_fail (LRG_IS_INPUT_METHOD (self), FALSE);
	g_return_val_if_fail (LRG_IS_CANVAS (canvas), FALSE);

#ifdef LRG_HAS_WAYLAND_INPUT
	if (self->display == NULL)
		return FALSE;
	/* first what was meant for who was written for until now; it may move
	 * the focus or end the client's turn */
	pump (self);
#endif
	focus = lrg_canvas_get_focused_widget (canvas);
	if (self->client != NULL || !self->allowed || !takes_text (focus))
		focus = NULL;
#ifdef LRG_HAS_WAYLAND_INPUT
	if (focus != self->target)
		switch_off (self);
	set_target (self, focus);
	if (self->input != NULL)
		tell (self, scale);
	wl_display_flush (self->display);
#else
	(void) scale;
	set_target (self, focus);
#endif
	changed = self->changed;
	self->changed = FALSE;
	return changed;
}

/**
 * lrg_input_method_get_enabled:
 * @self: an #LrgInputMethod
 *
 * Returns: whether text may be composed
 *
 * Since: 0.37.0
 */
gboolean
lrg_input_method_get_enabled (LrgInputMethod *self)
{
	g_return_val_if_fail (LRG_IS_INPUT_METHOD (self), FALSE);

	return self->allowed;
}

/**
 * lrg_input_method_set_enabled:
 * @self: an #LrgInputMethod
 * @enabled: whether text may be composed
 *
 * Switches it off for a while, for example while keys are commands. What
 * had been entered by then is still applied, what was being composed is
 * given up, both within this call.
 *
 * Since: 0.37.0
 */
void
lrg_input_method_set_enabled (LrgInputMethod *self,
                              gboolean        enabled)
{
	g_return_if_fail (LRG_IS_INPUT_METHOD (self));

	enabled = !!enabled;
	if (self->allowed == enabled)
		return;
	if (!enabled)
	{
		/* a client stays one, and hears that its preedit is gone */
		change_hands (self);
		tell_client (self, NULL, NULL, -1);
	}
	self->allowed = enabled;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ENABLED]);
}

/**
 * lrg_input_method_set_client:
 * @self: an #LrgInputMethod
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   gets the text, or %NULL to serve entries again
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data when it is no longer needed
 *
 * Gives the text to the application instead of the entry with the focus: a
 * command line it draws itself, for example. While there is a client no
 * widget gets any of it, whatever has the focus. Tell where its caret is with
 * lrg_input_method_set_client_rect().
 *
 * @func runs inside of lrg_input_method_update(). It may call this function
 * to end its turn; @destroy runs at once then. What had been entered before
 * a change goes to who had the turn until then, within this call; what was
 * being composed is given up, and a former client is not told about it.
 *
 * Do not use it for a password: an input method could learn it. Use
 * lrg_input_method_set_enabled() there.
 *
 * Since: 0.37.0
 */
void
lrg_input_method_set_client (LrgInputMethod     *self,
                             LrgInputMethodFunc  func,
                             gpointer            user_data,
                             GDestroyNotify      destroy)
{
	g_return_if_fail (LRG_IS_INPUT_METHOD (self));

	change_hands (self);
	drop_client (self);
	self->client_composing = FALSE;
	self->client = func;
	self->client_data = user_data;
	self->client_destroy = destroy;
}

/**
 * lrg_input_method_set_client_rect:
 * @self: an #LrgInputMethod
 * @x: the caret's left edge, in canvas units
 * @y: its top edge
 * @height: its height
 *
 * Where the client's caret is, so the candidates appear beside it. Set it
 * whenever it moves; lrg_input_method_update() passes it on.
 *
 * Since: 0.37.0
 */
void
lrg_input_method_set_client_rect (LrgInputMethod *self,
                                  gfloat          x,
                                  gfloat          y,
                                  gfloat          height)
{
	g_return_if_fail (LRG_IS_INPUT_METHOD (self));

	self->client_rect[0] = x;
	self->client_rect[1] = y;
	self->client_rect[2] = height;
}
