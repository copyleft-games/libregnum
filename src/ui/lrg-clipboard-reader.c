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
 * It only reads, and only when it is asked to.
 */

#include "config.h"

#include <raylib.h>
#include <string.h>

#include "lrg-clipboard-reader.h"
#include "lrg-wayland-private.h"

#ifdef LRG_HAS_WAYLAND_INPUT
#include <errno.h>
#include <fcntl.h>
#include <gio/gunixinputstream.h>
#include <glib-unix.h>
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
#endif
	GPtrArray *types;             /* the clipboard's MIME types */
	guint      serial;            /* how often it changed */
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
	(void) data;
	(void) device;
	(void) serial;
	(void) surface;
	(void) x;
	(void) y;
	(void) offer;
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
	(void) data;
	(void) device;
	(void) time;
	(void) x;
	(void) y;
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
	self->serial++;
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
		self->seat = wl_registry_bind (registry, name, &wl_seat_interface, 1);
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
		g_clear_pointer (&self->device, wl_data_device_destroy);
		g_clear_pointer (&self->manager, wl_data_device_manager_destroy);
		g_clear_pointer (&self->seat, wl_seat_destroy);
		g_clear_pointer (&self->registry, wl_registry_destroy);
		g_clear_pointer (&self->queue, wl_event_queue_destroy);
	}
	self->display = NULL;
	self->offer = NULL;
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

/**
 * lrg_clipboard_reader_new:
 *
 * Reads the clipboard of the window that is open. Make it after the window
 * and drop it before the window closes. Text is easier had with raylib's
 * GetClipboardText().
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
 * Since: 0.36.2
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
 * Since: 0.36.2
 */
guint
lrg_clipboard_reader_get_serial (LrgClipboardReader *self)
{
	g_return_val_if_fail (LRG_IS_CLIPBOARD_READER (self), 0);

	return self->serial;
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
