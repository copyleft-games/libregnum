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
	gboolean   free_text;         /* no entry: the signals carry it all */
	gboolean   free_enabled;      /* and text is wanted there now */
	gboolean   free_preedit;      /* a preedit was told and not taken back */
	gfloat     free_rect[4];      /* its caret, in window units */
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
	gboolean   enabled;
	gint       rect[4];           /* last told, in window units */

	/* what came since the last done */
	gchar     *preedit;
	gint       preedit_cursor;
	gchar     *commit;
	guint      delete_before;
	guint      delete_after;
#endif
};

G_DEFINE_FINAL_TYPE (LrgInputMethod, lrg_input_method, G_TYPE_OBJECT)

enum
{
	SIGNAL_PREEDIT,
	SIGNAL_COMMIT,
	SIGNAL_DELETE_SURROUNDING,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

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

static void
show_preedit (LrgWidget   *widget,
              const gchar *text,
              gint         cursor)
{
	if (widget == NULL)
		return;
	if (LRG_IS_TEXT_AREA (widget))
		lrg_text_area_set_preedit (LRG_TEXT_AREA (widget), text, cursor);
	else
		lrg_text_input_set_preedit (LRG_TEXT_INPUT (widget), text, cursor);
}

/* tell_preedit: to whoever shows text without an entry; nothing twice over */
static void
tell_preedit (LrgInputMethod *self,
              const gchar    *text,
              gint            cursor)
{
	if (text != NULL && *text == '\0')
		text = NULL;
	if (text == NULL && !self->free_preedit)
		return;
	self->free_preedit = text != NULL;
	g_signal_emit (self, signals[SIGNAL_PREEDIT], 0, text, text != NULL ? cursor : 0);
}

/* leave_free_text: an entry is served from now on */
static void
leave_free_text (LrgInputMethod *self)
{
	self->free_text = FALSE;
	self->free_enabled = FALSE;
	tell_preedit (self, NULL, 0);
}

static void
set_target (LrgInputMethod *self,
            LrgWidget      *widget)
{
	if (self->target == widget)
		return;
	/* what was being composed there is given up */
	show_preedit (self->target, NULL, 0);
	g_set_weak_pointer (&self->target, widget);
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
	show_preedit (self->target, NULL, 0);
	tell_preedit (self, NULL, 0);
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
	if (self->enabled && self->free_text)
	{
		g_autofree gchar *commit = g_steal_pointer (&self->commit);
		g_autofree gchar *preedit = g_steal_pointer (&self->preedit);
		gint              cursor = self->preedit_cursor;
		guint             before = self->delete_before;
		guint             after = self->delete_after;

		clear_pending (self);
		/* one that goes on being composed is only replaced: no flicker */
		if (preedit == NULL || (commit != NULL && *commit != '\0') || before > 0 || after > 0)
			tell_preedit (self, NULL, 0);
		if (before > 0 || after > 0)
			g_signal_emit (self, signals[SIGNAL_DELETE_SURROUNDING], 0, before, after);
		if (commit != NULL && *commit != '\0')
			g_signal_emit (self, signals[SIGNAL_COMMIT], 0, commit);
		if (preedit != NULL)
			tell_preedit (self, preedit, cursor);
		return;
	}
	if (self->enabled && takes_text (self->target))
	{
		show_preedit (self->target, NULL, 0);
		if (self->delete_before > 0 || self->delete_after > 0)
			delete_around (self->target, self->delete_before, self->delete_after);
		if (self->commit != NULL && *self->commit != '\0')
		{
			if (LRG_IS_TEXT_AREA (self->target))
				lrg_text_area_insert (LRG_TEXT_AREA (self->target), self->commit);
			else
				lrg_text_input_insert_text (LRG_TEXT_INPUT (self->target), self->commit);
		}
		show_preedit (self->target, self->preedit, self->preedit_cursor);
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
	gboolean wanted = self->entered && (self->free_text ? self->free_enabled : self->target != NULL);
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
	if (self->free_text)
	{
		x = self->free_rect[0];
		y = self->free_rect[1];
		h = self->free_rect[3];
	}
	else if (LRG_IS_TEXT_AREA (self->target))
		lrg_text_area_get_cursor_rect (LRG_TEXT_AREA (self->target), &x, &y, &h);
	else
		lrg_text_input_get_cursor_rect (LRG_TEXT_INPUT (self->target), &x, &y, &h);
	rect[0] = (gint) floorf (x * scale);
	rect[1] = (gint) floorf (y * scale);
	rect[2] = self->free_text ? MAX (1, (gint) ceilf (self->free_rect[2] * scale)) : 1;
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

#endif /* LRG_HAS_WAYLAND_INPUT */

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_input_method_dispose (GObject *object)
{
	LrgInputMethod *self = LRG_INPUT_METHOD (object);

	set_target (self, NULL);
#ifdef LRG_HAS_WAYLAND_INPUT
	clear_pending (self);
	/* a window that closed took the connection along */
	if (self->display != NULL && (!self->of_window || IsWindowReady ()))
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
	G_OBJECT_CLASS (klass)->dispose = lrg_input_method_dispose;

	/**
	 * LrgInputMethod::preedit:
	 * @self: the input method
	 * @text: (nullable): what is being composed, or %NULL when nothing is any more
	 * @cursor: the caret inside of it in bytes; negative for a hidden one
	 *
	 * Show @text at the caret; it is not entered yet. Only without an
	 * entry, see lrg_input_method_update_caret().
	 *
	 * Since: 0.36.4
	 */
	signals[SIGNAL_PREEDIT] =
		g_signal_new ("preedit", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_INT);

	/**
	 * LrgInputMethod::commit:
	 * @self: the input method
	 * @text: the text to enter at the caret
	 *
	 * Text was finished. Only without an entry, see
	 * lrg_input_method_update_caret().
	 *
	 * Since: 0.36.4
	 */
	signals[SIGNAL_COMMIT] =
		g_signal_new ("commit", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 1, G_TYPE_STRING);

	/**
	 * LrgInputMethod::delete-surrounding:
	 * @self: the input method
	 * @before: bytes of UTF-8 to delete before the caret
	 * @after: bytes of UTF-8 to delete after it
	 *
	 * The input method takes text back. The counts are another program's:
	 * they may exceed the text, or end inside of a character. It comes
	 * before the ::commit of the same step. Only without an entry, see
	 * lrg_input_method_update_caret().
	 *
	 * Since: 0.36.4
	 */
	signals[SIGNAL_DELETE_SURROUNDING] =
		g_signal_new ("delete-surrounding", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_UINT);
}

static void
lrg_input_method_init (LrgInputMethod *self)
{
	(void) self;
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
 * Returns: whether there is a preedit
 *
 * Since: 0.35.4
 */
gboolean
lrg_input_method_get_composing (LrgInputMethod *self)
{
	g_return_val_if_fail (LRG_IS_INPUT_METHOD (self), FALSE);

	if (self->free_text)
		return self->free_preedit;
	if (self->target == NULL || !LRG_IS_TEXT_AREA (self->target))
		return FALSE;
	return lrg_text_area_get_preedit (LRG_TEXT_AREA (self->target)) != NULL;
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
 * Since: 0.35.4
 */
void
lrg_input_method_update (LrgInputMethod *self,
                         LrgCanvas      *canvas,
                         gfloat          scale)
{
	LrgWidget *focus;

	g_return_if_fail (LRG_IS_INPUT_METHOD (self));
	g_return_if_fail (LRG_IS_CANVAS (canvas));

	focus = lrg_canvas_get_focused_widget (canvas);
	if (!takes_text (focus))
		focus = NULL;
	if (self->free_text)
		leave_free_text (self);
#ifdef LRG_HAS_WAYLAND_INPUT
	if (self->display == NULL)
		return;
	/* first what was meant for the entry that had the focus until now */
	wl_display_dispatch_queue_pending (self->display, self->queue);
	if (focus != self->target && self->enabled)
	{
		zwp_text_input_v3_disable (self->input);
		zwp_text_input_v3_commit (self->input);
		self->enabled = FALSE;
	}
	set_target (self, focus);
	if (self->input != NULL)
		tell (self, scale);
	wl_display_flush (self->display);
#else
	(void) scale;
	set_target (self, focus);
#endif
}

/**
 * lrg_input_method_update_caret:
 * @self: an #LrgInputMethod
 * @enabled: whether text is written now; %FALSE for a password, for keys
 *   that are commands, and for read-only text
 * @x: the caret's left edge in window units
 * @y: the caret's top edge in window units
 * @width: the caret's width in window units
 * @height: the caret's height in window units
 *
 * lrg_input_method_update() for a program that shows its text itself, in no
 * entry of a canvas: an editor, a terminal. Call it once a frame after the
 * window's events were read. What the input method does arrives as the
 * signals #LrgInputMethod::preedit, #LrgInputMethod::commit and
 * #LrgInputMethod::delete-surrounding, all from inside of this function.
 *
 * With @enabled %FALSE the compositor is told that no text is taken, so the
 * input method keeps its hands off the keys, and what was being composed is
 * given up.
 *
 * Use this or lrg_input_method_update() on one object, not both.
 *
 * Since: 0.36.4
 */
void
lrg_input_method_update_caret (LrgInputMethod *self,
                               gboolean        enabled,
                               gfloat          x,
                               gfloat          y,
                               gfloat          width,
                               gfloat          height)
{
	g_autoptr(LrgInputMethod) hold = NULL;

	g_return_if_fail (LRG_IS_INPUT_METHOD (self));

	/* handlers run in here: they may drop the last reference */
	hold = g_object_ref (self);
	if (!self->free_text)
	{
		set_target (self, NULL);
		self->free_text = TRUE;
	}
	self->free_rect[0] = x;
	self->free_rect[1] = y;
	self->free_rect[2] = width;
	self->free_rect[3] = height;
#ifdef LRG_HAS_WAYLAND_INPUT
	if (self->display == NULL)
		return;
	/* first what was meant for the text as it was until now; not when it
	 * takes none any more: a word in the making is no command */
	if (!enabled)
	{
		self->free_enabled = FALSE;
		if (self->enabled)
		{
			zwp_text_input_v3_disable (self->input);
			zwp_text_input_v3_commit (self->input);
			self->enabled = FALSE;
		}
		tell_preedit (self, NULL, 0);
	}
	wl_display_dispatch_queue_pending (self->display, self->queue);
	self->free_enabled = enabled;
	if (self->input != NULL)
		tell (self, 1.0f);
	wl_display_flush (self->display);
#else
	self->free_enabled = enabled;
#endif
}
