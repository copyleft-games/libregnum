/* lrg-clipboard-reader.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgClipboardReader: what is on the clipboard besides text.
 *
 * The window library has a clipboard of text only. Pictures and other
 * types are asked of the compositor here, on the window's own connection
 * with an event queue, a registry and a seat of our own (see
 * lrg-input-method.c). The program that owns the clipboard writes into a
 * pipe, as slowly as it likes: reading never waits, has a limit, and can be
 * cancelled.
 *
 * lrg_clipboard_reader_put() goes the other way: this program owns the
 * clipboard then, and writes into the pipe of whoever pastes, again without
 * waiting. A compositor lets a program take the clipboard only with the
 * serial of something its user did, so the seat's keyboard and pointer are
 * listened to for those numbers and for nothing else.
 */

#include "config.h"

#include <raylib.h>
#include <string.h>

#include "lrg-clipboard-reader.h"
#include "lrg-wayland-private.h"
#include "../lrg-log.h"

#ifdef LRG_HAS_WAYLAND_INPUT
#include <errno.h>
#include <fcntl.h>
#include <gio/gunixinputstream.h>
#include <gio/gunixoutputstream.h>
#include <glib-unix.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>
#include <wayland-client.h>
#endif

/* The most types kept of one offer: it is another program's list */
#define MAX_TYPES (64)
#define CHUNK     (64 * 1024)

struct _LrgClipboardReader
{
	GObject    parent_instance;

#ifdef LRG_HAS_WAYLAND_INPUT
	gboolean   of_window;
	struct wl_display             *display;
	struct wl_event_queue         *queue;
	struct wl_registry            *registry;
	struct wl_seat                *seat;
	struct wl_data_device_manager *manager;
	struct wl_data_device         *device;
	struct wl_data_offer          *coming;    /* announced, not yet the clipboard */
	GPtrArray                     *coming_types;
	struct wl_data_offer          *offer;     /* the clipboard */
	struct wl_keyboard            *keyboard;  /* for their serials */
	struct wl_pointer             *pointer;
	guint32                        serial;    /* of the user's last deed, 0 for none yet */
	struct wl_data_source         *source;    /* what we put on the clipboard */
	gchar                         *put_type;
	gboolean                       dragged;   /* something was dragged over the window */
	gdouble                        drag_x;    /* where it was last */
	gdouble                        drag_y;
	GBytes                        *put;
#endif
	GPtrArray *types;             /* the clipboard's MIME types */
	guint      changes;           /* how often it was announced */
};

G_DEFINE_FINAL_TYPE (LrgClipboardReader, lrg_clipboard_reader, G_TYPE_OBJECT)

#ifdef LRG_HAS_WAYLAND_INPUT

static void
on_offer_type (void                 *data,
               struct wl_data_offer *offer,
               const char           *mime_type)
{
	LrgClipboardReader *self = data;

	if (offer == self->coming && self->coming_types->len < MAX_TYPES && strlen (mime_type) < 256)
		g_ptr_array_add (self->coming_types, g_strdup (mime_type));
}

static void
on_offer_actions (void                 *data,
                  struct wl_data_offer *offer,
                  uint32_t              actions)
{
	(void) data;
	(void) offer;
	(void) actions;
}

static const struct wl_data_offer_listener offer_listener = {
	on_offer_type, on_offer_actions, on_offer_actions
};

/* A new offer: a drag or the clipboard, which the next event says */
static void
on_data_offer (void                  *data,
               struct wl_data_device *device,
               struct wl_data_offer  *offer)
{
	LrgClipboardReader *self = data;

	(void) device;
	if (self->coming != NULL)
		wl_data_offer_destroy (self->coming);
	self->coming = offer;
	g_ptr_array_set_size (self->coming_types, 0);
	wl_data_offer_add_listener (offer, &offer_listener, self);
}

static void
on_drag_enter (void                  *data,
               struct wl_data_device *device,
               uint32_t               serial,
               struct wl_surface     *surface,
               wl_fixed_t             x,
               wl_fixed_t             y,
               struct wl_data_offer  *offer)
{
	LrgClipboardReader *self = data;

	(void) device;
	(void) serial;
	(void) surface;
	(void) offer;
	self->dragged = TRUE;
	self->drag_x = wl_fixed_to_double (x);
	self->drag_y = wl_fixed_to_double (y);
}

static void
on_drag_leave (void                  *data,
               struct wl_data_device *device)
{
	(void) data;
	(void) device;
}

static void
on_drag_motion (void                  *data,
                struct wl_data_device *device,
                uint32_t               time,
                wl_fixed_t             x,
                wl_fixed_t             y)
{
	LrgClipboardReader *self = data;

	(void) device;
	(void) time;
	self->drag_x = wl_fixed_to_double (x);
	self->drag_y = wl_fixed_to_double (y);
}

static void
on_selection (void                  *data,
              struct wl_data_device *device,
              struct wl_data_offer  *offer)
{
	LrgClipboardReader *self = data;

	(void) device;
	if (self->offer != NULL && self->offer != offer)
		wl_data_offer_destroy (self->offer);
	self->offer = offer;
	self->changes++;
	g_ptr_array_set_size (self->types, 0);
	if (offer != NULL && offer == self->coming)
	{
		GPtrArray *types = self->types;

		self->types = self->coming_types;
		self->coming_types = types;
		self->coming = NULL;
	}
}

static const struct wl_data_device_listener device_listener = {
	on_data_offer, on_drag_enter, on_drag_leave, on_drag_motion, on_drag_leave, on_selection
};

/* ==========================================================================
 * The user's last deed
 * ========================================================================== */

static void
on_keymap (void               *data,
           struct wl_keyboard *keyboard,
           uint32_t            format,
           int32_t             fd,
           uint32_t            size)
{
	(void) data;
	(void) keyboard;
	(void) format;
	(void) size;
	close (fd);
}

static void
on_key_enter (void               *data,
              struct wl_keyboard *keyboard,
              uint32_t            serial,
              struct wl_surface  *surface,
              struct wl_array    *keys)
{
	(void) keyboard;
	(void) surface;
	(void) keys;
	((LrgClipboardReader *) data)->serial = serial;
}

static void
on_key_leave (void               *data,
              struct wl_keyboard *keyboard,
              uint32_t            serial,
              struct wl_surface  *surface)
{
	(void) data;
	(void) keyboard;
	(void) serial;
	(void) surface;
}

/* Which key it was is nobody's business here */
static void
on_key (void               *data,
        struct wl_keyboard *keyboard,
        uint32_t            serial,
        uint32_t            time,
        uint32_t            key,
        uint32_t            state)
{
	(void) keyboard;
	(void) time;
	(void) key;
	(void) state;
	((LrgClipboardReader *) data)->serial = serial;
}

static void
on_modifiers (void               *data,
              struct wl_keyboard *keyboard,
              uint32_t            serial,
              uint32_t            depressed,
              uint32_t            latched,
              uint32_t            locked,
              uint32_t            group)
{
	(void) data;
	(void) keyboard;
	(void) serial;
	(void) depressed;
	(void) latched;
	(void) locked;
	(void) group;
}

static const struct wl_keyboard_listener keyboard_listener = {
	.keymap = on_keymap, .enter = on_key_enter, .leave = on_key_leave, .key = on_key, .modifiers = on_modifiers
};

static void
on_pointer_enter (void              *data,
                  struct wl_pointer *pointer,
                  uint32_t           serial,
                  struct wl_surface *surface,
                  wl_fixed_t         x,
                  wl_fixed_t         y)
{
	(void) data;
	(void) pointer;
	(void) serial;
	(void) surface;
	(void) x;
	(void) y;
}

static void
on_pointer_leave (void              *data,
                  struct wl_pointer *pointer,
                  uint32_t           serial,
                  struct wl_surface *surface)
{
	(void) data;
	(void) pointer;
	(void) serial;
	(void) surface;
}

static void
on_pointer_motion (void              *data,
                   struct wl_pointer *pointer,
                   uint32_t           time,
                   wl_fixed_t         x,
                   wl_fixed_t         y)
{
	(void) data;
	(void) pointer;
	(void) time;
	(void) x;
	(void) y;
}

static void
on_button (void              *data,
           struct wl_pointer *pointer,
           uint32_t           serial,
           uint32_t           time,
           uint32_t           button,
           uint32_t           state)
{
	(void) pointer;
	(void) time;
	(void) button;
	(void) state;
	((LrgClipboardReader *) data)->serial = serial;
}

static void
on_axis (void              *data,
         struct wl_pointer *pointer,
         uint32_t           time,
         uint32_t           axis,
         wl_fixed_t         value)
{
	(void) data;
	(void) pointer;
	(void) time;
	(void) axis;
	(void) value;
}

static const struct wl_pointer_listener pointer_listener = {
	.enter = on_pointer_enter, .leave = on_pointer_leave, .motion = on_pointer_motion, .button = on_button,
	.axis = on_axis
};

/* What the seat has now; a keyboard can be unplugged */
static void
on_capabilities (void           *data,
                 struct wl_seat *seat,
                 uint32_t        capabilities)
{
	LrgClipboardReader *self = data;

	if ((capabilities & WL_SEAT_CAPABILITY_KEYBOARD) == 0)
		g_clear_pointer (&self->keyboard, wl_keyboard_destroy);
	else if (self->keyboard == NULL)
	{
		self->keyboard = wl_seat_get_keyboard (seat);
		wl_keyboard_add_listener (self->keyboard, &keyboard_listener, self);
	}
	if ((capabilities & WL_SEAT_CAPABILITY_POINTER) == 0)
		g_clear_pointer (&self->pointer, wl_pointer_destroy);
	else if (self->pointer == NULL)
	{
		self->pointer = wl_seat_get_pointer (seat);
		wl_pointer_add_listener (self->pointer, &pointer_listener, self);
	}
}

static const struct wl_seat_listener seat_listener = { .capabilities = on_capabilities };

/* ==========================================================================
 * Putting
 * ========================================================================== */

static void
drop_source (LrgClipboardReader *self)
{
	g_clear_pointer (&self->source, wl_data_source_destroy);
	g_clear_pointer (&self->put_type, g_free);
	g_clear_pointer (&self->put, g_bytes_unref);
}

static void
on_target (void                  *data,
           struct wl_data_source *source,
           const char            *mime_type)
{
	(void) data;
	(void) source;
	(void) mime_type;
}

/* @user_data is the content, kept until the pipe took it */
static void
on_written (GObject      *stream,
            GAsyncResult *result,
            gpointer      user_data)
{
	g_autoptr(GBytes) content = user_data;
	g_autoptr(GError) error = NULL;

	(void) content;
	if (!g_output_stream_write_all_finish (G_OUTPUT_STREAM (stream), result, NULL, &error))
		g_debug ("the clipboard's reader went away: %s", error->message);
	/* the last reference closes the pipe, which tells the reader it is all */
}

/* Another program pastes: it reads as slowly as it likes */
static void
on_send (void                  *data,
         struct wl_data_source *source,
         const char            *mime_type,
         int32_t                fd)
{
	LrgClipboardReader       *self = data;
	g_autoptr(GOutputStream)  stream = NULL;
	gsize                     size = 0;
	gconstpointer             bytes;

	(void) source;
	if (self->put == NULL || g_strcmp0 (mime_type, self->put_type) != 0 ||
	    !g_unix_set_fd_nonblocking (fd, TRUE, NULL))
	{
		close (fd);
		return;
	}
	stream = g_unix_output_stream_new (fd, TRUE);
	bytes = g_bytes_get_data (self->put, &size);
	g_output_stream_write_all_async (stream, bytes, size, G_PRIORITY_DEFAULT, NULL, on_written,
	                                 g_bytes_ref (self->put));
}

/* Someone else has the clipboard now */
static void
on_cancelled (void                  *data,
              struct wl_data_source *source)
{
	(void) source;
	drop_source (data);
}

static const struct wl_data_source_listener source_listener = {
	.target = on_target, .send = on_send, .cancelled = on_cancelled
};

static void
on_global (void               *data,
           struct wl_registry *registry,
           uint32_t            name,
           const char         *interface,
           uint32_t            version)
{
	LrgClipboardReader *self = data;

	(void) version;
	if (self->seat == NULL && strcmp (interface, wl_seat_interface.name) == 0)
	{
		self->seat = wl_registry_bind (registry, name, &wl_seat_interface, 1);
		wl_seat_add_listener (self->seat, &seat_listener, self);
	}
	else if (self->manager == NULL && strcmp (interface, wl_data_device_manager_interface.name) == 0)
		self->manager = wl_registry_bind (registry, name, &wl_data_device_manager_interface, 1);
	if (self->seat != NULL && self->manager != NULL && self->device == NULL)
	{
		self->device = wl_data_device_manager_get_data_device (self->manager, self->seat);
		wl_data_device_add_listener (self->device, &device_listener, self);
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
connect_to (LrgClipboardReader *self,
            gpointer            display)
{
	struct wl_display *wrapped;

	if (display == NULL)
		return;
	self->display = display;
	self->queue = wl_display_create_queue (self->display);
	wrapped = wl_proxy_create_wrapper (self->display);
	wl_proxy_set_queue ((struct wl_proxy *) wrapped, self->queue);
	self->registry = wl_display_get_registry (wrapped);
	wl_proxy_wrapper_destroy (wrapped);
	wl_registry_add_listener (self->registry, &registry_listener, self);
}

/* ==========================================================================
 * Reading
 * ========================================================================== */

typedef struct
{
	GInputStream *stream;
	GByteArray   *data;
	gsize         max;
} Reading;

static void
reading_free (gpointer data)
{
	Reading *r = data;

	g_object_unref (r->stream);
	g_byte_array_unref (r->data);
	g_free (r);
}

static void
on_read (GObject      *source,
         GAsyncResult *result,
         gpointer      user_data)
{
	g_autoptr(GTask)  task = user_data;
	g_autoptr(GBytes) chunk = NULL;
	GError           *error = NULL;
	Reading          *r = g_task_get_task_data (task);

	chunk = g_input_stream_read_bytes_finish (G_INPUT_STREAM (source), result, &error);
	if (chunk == NULL)
	{
		g_task_return_error (task, error);
		return;
	}
	if (g_bytes_get_size (chunk) == 0)
	{
		g_task_return_pointer (task, g_byte_array_free_to_bytes (g_byte_array_ref (r->data)),
		                       (GDestroyNotify) g_bytes_unref);
		return;
	}
	if (r->data->len + g_bytes_get_size (chunk) > r->max)
	{
		g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE,
		                         "what is on the clipboard is larger than %" G_GSIZE_FORMAT " bytes", r->max);
		return;
	}
	g_byte_array_append (r->data, g_bytes_get_data (chunk, NULL), (guint) g_bytes_get_size (chunk));
	g_input_stream_read_bytes_async (r->stream, CHUNK, G_PRIORITY_DEFAULT, g_task_get_cancellable (task), on_read,
	                                 g_object_ref (task));
}

#endif /* LRG_HAS_WAYLAND_INPUT */

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_clipboard_reader_dispose (GObject *object)
{
	LrgClipboardReader *self = LRG_CLIPBOARD_READER (object);

#ifdef LRG_HAS_WAYLAND_INPUT
	if (self->display != NULL && (!self->of_window || IsWindowReady ()))
	{
		g_clear_pointer (&self->coming, wl_data_offer_destroy);
		g_clear_pointer (&self->offer, wl_data_offer_destroy);
		g_clear_pointer (&self->source, wl_data_source_destroy);
		g_clear_pointer (&self->keyboard, wl_keyboard_destroy);
		g_clear_pointer (&self->pointer, wl_pointer_destroy);
		g_clear_pointer (&self->device, wl_data_device_destroy);
		g_clear_pointer (&self->manager, wl_data_device_manager_destroy);
		g_clear_pointer (&self->seat, wl_seat_destroy);
		g_clear_pointer (&self->registry, wl_registry_destroy);
		g_clear_pointer (&self->queue, wl_event_queue_destroy);
	}
	self->display = NULL;
	self->offer = NULL;
	self->source = NULL;
	g_clear_pointer (&self->put_type, g_free);
	g_clear_pointer (&self->put, g_bytes_unref);
	g_clear_pointer (&self->coming_types, g_ptr_array_unref);
#endif
	g_clear_pointer (&self->types, g_ptr_array_unref);
	G_OBJECT_CLASS (lrg_clipboard_reader_parent_class)->dispose (object);
}

static void
lrg_clipboard_reader_class_init (LrgClipboardReaderClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_clipboard_reader_dispose;
}

static void
lrg_clipboard_reader_init (LrgClipboardReader *self)
{
	self->types = g_ptr_array_new_with_free_func (g_free);
#ifdef LRG_HAS_WAYLAND_INPUT
	self->coming_types = g_ptr_array_new_with_free_func (g_free);
#endif
}

#ifdef LRG_HAS_WAYLAND_INPUT
/* The one of the window, which the text widgets paste through */
static LrgClipboardReader *window_reader = NULL;
#endif

/**
 * lrg_clipboard_reader_new:
 *
 * Reads the clipboard of the window that is open. Make it after the window
 * and drop it before the window closes. The text widgets paste through it
 * from then on: some compositors (GNOME's) tell a program with two listeners
 * for the clipboard only through one of them, which leaves raylib's
 * GetClipboardText() without an answer.
 *
 * It works on Wayland; elsewhere lrg_clipboard_reader_has_type() says no to
 * everything.
 *
 * Returns: (transfer full): a new #LrgClipboardReader
 *
 * Since: 0.35.4
 */
LrgClipboardReader *
lrg_clipboard_reader_new (void)
{
	LrgClipboardReader *self = g_object_new (LRG_TYPE_CLIPBOARD_READER, NULL);

#ifdef LRG_HAS_WAYLAND_INPUT
	self->of_window = TRUE;
	g_set_weak_pointer (&window_reader, self);
	connect_to (self, _lrg_wayland_window_display ());
#endif
	return self;
}

LrgClipboardReader *
_lrg_clipboard_reader_new_for_display (gpointer display)
{
	LrgClipboardReader *self = g_object_new (LRG_TYPE_CLIPBOARD_READER, NULL);

#ifdef LRG_HAS_WAYLAND_INPUT
	connect_to (self, display);
#else
	(void) display;
#endif
	return self;
}

/**
 * lrg_clipboard_reader_update:
 * @self: an #LrgClipboardReader
 *
 * Call it once a frame after the window's events were read: takes note of
 * what is on the clipboard now.
 *
 * Since: 0.35.4
 */
void
lrg_clipboard_reader_update (LrgClipboardReader *self)
{
	g_return_if_fail (LRG_IS_CLIPBOARD_READER (self));

#ifdef LRG_HAS_WAYLAND_INPUT
	if (self->display == NULL)
		return;
	wl_display_dispatch_queue_pending (self->display, self->queue);
	wl_display_flush (self->display);
#endif
}

/**
 * lrg_clipboard_reader_has_type:
 * @self: an #LrgClipboardReader
 * @mime_type: a MIME type, such as `image/png`
 *
 * Returns: whether the clipboard offers it
 *
 * Since: 0.35.4
 */
gboolean
lrg_clipboard_reader_has_type (LrgClipboardReader *self,
                               const gchar        *mime_type)
{
	guint i;

	g_return_val_if_fail (LRG_IS_CLIPBOARD_READER (self), FALSE);

	for (i = 0; i < self->types->len; i++)
		if (g_strcmp0 (self->types->pdata[i], mime_type) == 0)
			return TRUE;
	return FALSE;
}

/**
 * lrg_clipboard_reader_get_types:
 * @self: an #LrgClipboardReader
 *
 * Returns: (transfer full) (array zero-terminated=1): the MIME types the
 *   clipboard offers, in its owner's order; free with g_strfreev()
 *
 * Since: 0.37.1
 */
gchar **
lrg_clipboard_reader_get_types (LrgClipboardReader *self)
{
	gchar **types;
	guint   i;

	g_return_val_if_fail (LRG_IS_CLIPBOARD_READER (self), NULL);

	types = g_new0 (gchar *, (gsize) self->types->len + 1);
	for (i = 0; i < self->types->len; i++)
		types[i] = g_strdup (self->types->pdata[i]);
	return types;
}

/**
 * lrg_clipboard_reader_get_serial:
 * @self: an #LrgClipboardReader
 *
 * A number that is another one after each change of the clipboard that
 * lrg_clipboard_reader_update() saw. The compositor also announces the
 * clipboard anew when the window gets the keyboard focus, so another number
 * does not always mean other content.
 *
 * Returns: how many times the clipboard was announced
 *
 * Since: 0.37.1
 */
guint
lrg_clipboard_reader_get_serial (LrgClipboardReader *self)
{
	g_return_val_if_fail (LRG_IS_CLIPBOARD_READER (self), 0);

	return self->changes;
}

/**
 * lrg_clipboard_reader_get_drag_position:
 * @self: an #LrgClipboardReader
 * @x: (out) (optional): where it was, in the window's own units
 * @y: (out) (optional): the same, down
 *
 * Where another program's drag was last over the window. The window library
 * gives the files that were dropped but, on Wayland, not the place: its
 * pointer stays where it was before the drag. Call it when IsFileDropped()
 * says so.
 *
 * Returns: %FALSE where the pointer's own position is right, or nothing was
 *   dragged
 *
 * Since: 0.36.1
 */
gboolean
lrg_clipboard_reader_get_drag_position (LrgClipboardReader *self,
                                        gdouble            *x,
                                        gdouble            *y)
{
	g_return_val_if_fail (LRG_IS_CLIPBOARD_READER (self), FALSE);

#ifdef LRG_HAS_WAYLAND_INPUT
	if (self->dragged)
	{
		if (x != NULL)
			*x = self->drag_x;
		if (y != NULL)
			*y = self->drag_y;
		return TRUE;
	}
#endif
	return FALSE;
}

/**
 * lrg_clipboard_reader_put:
 * @self: an #LrgClipboardReader
 * @mime_type: what it is, such as `image/png`
 * @content: the content
 *
 * Puts @content on the clipboard in place of what is there. It is kept until
 * another program, or a copied text, takes the clipboard, and handed to every
 * program that pastes it. Like every program's, it is gone from the clipboard
 * when this one ends, unless the desktop keeps a copy.
 *
 * Call it as the answer to a key or a click: the compositor refuses the
 * clipboard to a program nobody uses.
 *
 * Returns: %FALSE where there is no Wayland, or when the window has had no key
 *   or click yet
 *
 * Since: 0.36.1
 */
gboolean
lrg_clipboard_reader_put (LrgClipboardReader *self,
                          const gchar        *mime_type,
                          GBytes             *content)
{
	g_return_val_if_fail (LRG_IS_CLIPBOARD_READER (self), FALSE);
	g_return_val_if_fail (mime_type != NULL && content != NULL, FALSE);

#ifdef LRG_HAS_WAYLAND_INPUT
	if (self->device != NULL && self->serial != 0)
	{
		struct sigaction was;

		/* a reader that closes its end early must be an error of ours, not
		 * the end of the program (GSocket does the same) */
		if (sigaction (SIGPIPE, NULL, &was) == 0 && (was.sa_flags & SA_SIGINFO) == 0 && was.sa_handler == SIG_DFL)
			signal (SIGPIPE, SIG_IGN);

		drop_source (self);
		self->put_type = g_strdup (mime_type);
		self->put = g_bytes_ref (content);
		self->source = wl_data_device_manager_create_data_source (self->manager);
		wl_data_source_add_listener (self->source, &source_listener, self);
		wl_data_source_offer (self->source, mime_type);
		wl_data_device_set_selection (self->device, self->source, self->serial);
		wl_display_flush (self->display);
		return TRUE;
	}
#endif
	return FALSE;
}

/**
 * lrg_clipboard_reader_read_async:
 * @self: an #LrgClipboardReader
 * @mime_type: a type lrg_clipboard_reader_has_type() agreed to
 * @max_bytes: the most to read; more is an error
 * @cancellable: (nullable): a #GCancellable
 * @callback: (scope async): called when done
 * @user_data: user data for @callback
 *
 * Asks the program that owns the clipboard for its content. The content is
 * that program's word: check it like a file from a stranger.
 *
 * Since: 0.35.4
 */
void
lrg_clipboard_reader_read_async (LrgClipboardReader  *self,
                                 const gchar         *mime_type,
                                 gsize                max_bytes,
                                 GCancellable        *cancellable,
                                 GAsyncReadyCallback  callback,
                                 gpointer             user_data)
{
	g_autoptr(GTask) task = NULL;

	g_return_if_fail (LRG_IS_CLIPBOARD_READER (self));
	g_return_if_fail (mime_type != NULL);

	task = g_task_new (self, cancellable, callback, user_data);
	g_task_set_source_tag (task, lrg_clipboard_reader_read_async);
	if (!lrg_clipboard_reader_has_type (self, mime_type))
	{
		g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "the clipboard has no %s", mime_type);
		return;
	}
#ifdef LRG_HAS_WAYLAND_INPUT
	{
		Reading *r;
		GError  *error = NULL;
		gint     ends[2];

		if (!g_unix_open_pipe (ends, O_CLOEXEC, &error))
		{
			g_task_return_error (task, error);
			return;
		}
		wl_data_offer_receive (self->offer, mime_type, ends[1]);
		/* the compositor has it once this went out */
		wl_display_flush (self->display);
		close (ends[1]);
		r = g_new0 (Reading, 1);
		r->stream = g_unix_input_stream_new (ends[0], TRUE);
		r->data = g_byte_array_new ();
		r->max = MIN (max_bytes, (gsize) G_MAXUINT / 2);
		g_task_set_task_data (task, r, reading_free);
		g_input_stream_read_bytes_async (r->stream, CHUNK, G_PRIORITY_DEFAULT, cancellable, on_read,
		                                 g_object_ref (task));
	}
#else
	(void) max_bytes;
#endif
}

/**
 * lrg_clipboard_reader_read_finish:
 * @self: an #LrgClipboardReader
 * @result: the result
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the content, or %NULL with
 *   %G_IO_ERROR_MESSAGE_TOO_LARGE, %G_IO_ERROR_NOT_FOUND or an error of
 *   the pipe
 *
 * Since: 0.35.4
 */
GBytes *
lrg_clipboard_reader_read_finish (LrgClipboardReader  *self,
                                  GAsyncResult        *result,
                                  GError             **error)
{
	g_return_val_if_fail (g_task_is_valid (result, self), NULL);

	return g_task_propagate_pointer (G_TASK (result), error);
}

/* ==========================================================================
 * Text
 * ========================================================================== */

/* The most a text widget pastes */
#define PASTE_MAX (16u * 1024u * 1024u)

/* How long a program may take to hand it over */
#define PASTE_WAIT_MS (1000)

/* The best of what programs call text, or NULL */
static const gchar *
text_type (LrgClipboardReader *self)
{
	static const gchar *const types[] = { "text/plain;charset=utf-8", "UTF8_STRING", "text/plain" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (types); i++)
		if (lrg_clipboard_reader_has_type (self, types[i]))
			return types[i];
	return NULL;
}

/**
 * lrg_clipboard_reader_has_text:
 * @self: an #LrgClipboardReader
 *
 * Returns: whether there is text on the clipboard, as far as the reader
 *   knows: where it does not work this is %FALSE, and GetClipboardText() the
 *   way
 *
 * Since: 0.37.1
 */
gboolean
lrg_clipboard_reader_has_text (LrgClipboardReader *self)
{
	g_return_val_if_fail (LRG_IS_CLIPBOARD_READER (self), FALSE);
	return text_type (self) != NULL;
}

#ifdef LRG_HAS_WAYLAND_INPUT
/* Everything until the other end closes, or the time is over */
static GByteArray *
read_until (gint     fd,
            gsize    max_bytes,
            guint    timeout_ms,
            GError **error)
{
	g_autoptr(GByteArray) data = g_byte_array_new ();
	g_autofree guint8    *chunk = g_malloc (CHUNK);
	gint64                end = g_get_monotonic_time () + (gint64) timeout_ms * 1000;

	for (;;)
	{
		struct pollfd wait = { fd, POLLIN, 0 };
		gint64        left = end - g_get_monotonic_time ();
		gssize        n;

		if (left <= 0 || poll (&wait, 1, (gint) ((left + 999) / 1000)) == 0)
		{
			g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT, "the program that has the clipboard does not answer");
			return NULL;
		}
		n = read (fd, chunk, CHUNK);
		if (n == 0)
			return g_steal_pointer (&data);
		if (n < 0)
		{
			if (errno == EINTR || errno == EAGAIN)
				continue;
			g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno), "the clipboard: %s", g_strerror (errno));
			return NULL;
		}
		if (data->len + (gsize) n > max_bytes)
		{
			g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE, "the clipboard has more than is wanted");
			return NULL;
		}
		g_byte_array_append (data, chunk, (guint) n);
	}
}
#endif

/**
 * lrg_clipboard_reader_read_text:
 * @self: an #LrgClipboardReader
 * @max_bytes: the most to read; more is an error
 * @timeout_ms: how long the program that has it may take
 * @error: return location for a #GError
 *
 * The clipboard's text, whatever the program that has it calls it. This
 * waits for that program, so that what is typed after a paste comes after
 * it; @timeout_ms bounds the wait. It must not be this program:
 * lrg_clipboard_dup_text() looks at that first.
 *
 * Returns: (transfer full) (nullable): the text, valid UTF-8, or %NULL with
 *   %G_IO_ERROR_NOT_FOUND, %G_IO_ERROR_TIMED_OUT,
 *   %G_IO_ERROR_MESSAGE_TOO_LARGE, %G_IO_ERROR_INVALID_DATA or an error of
 *   the pipe
 *
 * Since: 0.37.1
 */
gchar *
lrg_clipboard_reader_read_text (LrgClipboardReader  *self,
                                gsize                max_bytes,
                                guint                timeout_ms,
                                GError             **error)
{
	const gchar *type;

	g_return_val_if_fail (LRG_IS_CLIPBOARD_READER (self), NULL);

	type = text_type (self);
	if (type == NULL)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "the clipboard has no text");
		return NULL;
	}
#ifdef LRG_HAS_WAYLAND_INPUT
	{
		g_autoptr(GByteArray) data = NULL;
		gsize                 size;
		gint                  ends[2];

		if (!g_unix_open_pipe (ends, O_CLOEXEC, error))
			return NULL;
		wl_data_offer_receive (self->offer, type, ends[1]);
		/* the compositor has it once this went out */
		wl_display_flush (self->display);
		close (ends[1]);
		data = read_until (ends[0], MIN (max_bytes, (gsize) G_MAXUINT / 2), timeout_ms, error);
		close (ends[0]);
		if (data == NULL)
			return NULL;
		/* some programs send the terminating zero as well */
		size = data->len;
		while (size > 0 && data->data[size - 1] == '\0')
			size--;
		if (!g_utf8_validate ((const gchar *) data->data, (gssize) size, NULL))
		{
			g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "the clipboard's text is not UTF-8");
			return NULL;
		}
		return g_strndup ((const gchar *) data->data, size);
	}
#else
	(void) max_bytes;
	(void) timeout_ms;
	return NULL;
#endif
}

/**
 * lrg_clipboard_dup_text:
 *
 * The text to paste: what this program copied itself, what the window's
 * #LrgClipboardReader gets from another one (within a second), or raylib's
 * GetClipboardText() where there is no reader or it knows of no text. The
 * text widgets paste this.
 *
 * Returns: (transfer full) (nullable): the text, or %NULL when there is none
 *   or no window
 *
 * Since: 0.37.1
 */
gchar *
lrg_clipboard_dup_text (void)
{
	const gchar *text;

	if (!IsWindowReady ())
		return NULL;
#ifdef LRG_HAS_WAYLAND_INPUT
	/* asked for its own text through a pipe, the window library would write
	 * into it and wait for us to read */
	text = _lrg_wayland_own_text ();
	if (text != NULL)
		return g_strdup (text);
	if (window_reader != NULL && lrg_clipboard_reader_has_text (window_reader))
	{
		g_autoptr(GError) error = NULL;
		gchar            *got = lrg_clipboard_reader_read_text (window_reader, PASTE_MAX, PASTE_WAIT_MS, &error);

		if (got == NULL)
			lrg_debug (LRG_LOG_DOMAIN_UI, "nothing pasted: %s", error->message);
		return got;
	}
#endif
	text = GetClipboardText ();
	return g_strdup (text);
}
