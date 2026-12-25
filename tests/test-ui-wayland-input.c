/* test-ui-wayland-input.c - LrgInputMethod and LrgClipboardReader against a compositor in this program
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A Wayland server with a seat, text-input-v3 and a clipboard, and nothing
 * to show, on a socket pair: no display, no input method and no other
 * program is involved. Both ends run in one thread, a step at a time, which
 * also proves that the client never waits for the server.
 */

#include <libregnum.h>
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <wayland-client.h>
#include <wayland-server.h>

#include "ui/lrg-wayland-private.h"
#include "text-input-unstable-v3-server-protocol.h"
#include "text-input-unstable-v3-protocol.c"

/* ── the compositor ──────────────────────────────────────────────────── */

typedef struct
{
	struct wl_display  *display;
	struct wl_client   *client;
	struct wl_resource *input;
	struct wl_resource *device;
	struct wl_resource *surface;
	guint               enables;
	guint               disables;
	guint               commits;
	gint                rect[4];
	const gchar        *clipboard;     /* what a picture request gets */
	gsize               clipboard_size;
	gboolean            keep_open;     /* the owner never finishes */
	gint                kept;
} Server;

static void
do_destroy (struct wl_client   *client,
            struct wl_resource *resource)
{
	(void) client;
	wl_resource_destroy (resource);
}

static void
do_enable (struct wl_client   *client,
           struct wl_resource *resource)
{
	(void) client;
	((Server *) wl_resource_get_user_data (resource))->enables++;
}

static void
do_disable (struct wl_client   *client,
            struct wl_resource *resource)
{
	(void) client;
	((Server *) wl_resource_get_user_data (resource))->disables++;
}

static void
do_surrounding (struct wl_client   *client,
                struct wl_resource *resource,
                const char         *text,
                int32_t             cursor,
                int32_t             anchor)
{
	(void) client;
	(void) resource;
	(void) text;
	(void) cursor;
	(void) anchor;
	/* the draft is nobody's business */
	g_assert_not_reached ();
}

static void
do_cause (struct wl_client   *client,
          struct wl_resource *resource,
          uint32_t            cause)
{
	(void) client;
	(void) resource;
	(void) cause;
}

static void
do_content (struct wl_client   *client,
            struct wl_resource *resource,
            uint32_t            hint,
            uint32_t            purpose)
{
	(void) client;
	(void) resource;
	(void) hint;
	(void) purpose;
}

static void
do_rectangle (struct wl_client   *client,
              struct wl_resource *resource,
              int32_t             x,
              int32_t             y,
              int32_t             width,
              int32_t             height)
{
	Server *s = wl_resource_get_user_data (resource);

	(void) client;
	s->rect[0] = x;
	s->rect[1] = y;
	s->rect[2] = width;
	s->rect[3] = height;
}

static void
do_commit (struct wl_client   *client,
           struct wl_resource *resource)
{
	(void) client;
	((Server *) wl_resource_get_user_data (resource))->commits++;
}

static const struct zwp_text_input_v3_interface input_impl = {
	.destroy = do_destroy,
	.enable = do_enable,
	.disable = do_disable,
	.set_surrounding_text = do_surrounding,
	.set_text_change_cause = do_cause,
	.set_content_type = do_content,
	.set_cursor_rectangle = do_rectangle,
	.commit = do_commit
};

static void
do_get_text_input (struct wl_client   *client,
                   struct wl_resource *resource,
                   uint32_t            id,
                   struct wl_resource *seat)
{
	Server *s = wl_resource_get_user_data (resource);

	(void) seat;
	s->input = wl_resource_create (client, &zwp_text_input_v3_interface, 1, id);
	wl_resource_set_implementation (s->input, &input_impl, s, NULL);
}

static const struct zwp_text_input_manager_v3_interface manager_impl = { .destroy = do_destroy, .get_text_input = do_get_text_input };

static void
bind_manager (struct wl_client *client,
              void             *data,
              uint32_t          version,
              uint32_t          id)
{
	wl_resource_set_implementation (wl_resource_create (client, &zwp_text_input_manager_v3_interface, (int) version, id),
	                                &manager_impl, data, NULL);
}

static void
bind_seat (struct wl_client *client,
           void             *data,
           uint32_t          version,
           uint32_t          id)
{
	wl_resource_set_implementation (wl_resource_create (client, &wl_seat_interface, (int) version, id), NULL, data,
	                                NULL);
}

static void
do_receive (struct wl_client   *client,
            struct wl_resource *resource,
            const char         *mime_type,
            int32_t             fd)
{
	Server *s = wl_resource_get_user_data (resource);

	(void) client;
	g_assert_cmpstr (mime_type, ==, "image/png");
	if (s->keep_open)
	{
		s->kept = fd;
		return;
	}
	g_assert_cmpint (write (fd, s->clipboard, s->clipboard_size), ==, (gssize) s->clipboard_size);
	close (fd);
}

static void
do_accept (struct wl_client   *client,
           struct wl_resource *resource,
           uint32_t            serial,
           const char         *mime_type)
{
	(void) client;
	(void) resource;
	(void) serial;
	(void) mime_type;
}

static const struct wl_data_offer_interface offer_impl = {
	.accept = do_accept,
	.receive = do_receive,
	.destroy = do_destroy
};

static const struct wl_data_device_interface device_impl = { .release = do_destroy };

static void
do_get_device (struct wl_client   *client,
               struct wl_resource *resource,
               uint32_t            id,
               struct wl_resource *seat)
{
	Server *s = wl_resource_get_user_data (resource);

	(void) seat;
	s->device = wl_resource_create (client, &wl_data_device_interface, 1, id);
	wl_resource_set_implementation (s->device, &device_impl, s, NULL);
}

static const struct wl_data_device_manager_interface data_impl = { .get_data_device = do_get_device };

static void
bind_data (struct wl_client *client,
           void             *data,
           uint32_t          version,
           uint32_t          id)
{
	wl_resource_set_implementation (wl_resource_create (client, &wl_data_device_manager_interface, (int) version, id),
	                                &data_impl, data, NULL);
}

static const struct wl_surface_interface surface_impl = { .destroy = do_destroy };

static void
do_create_surface (struct wl_client   *client,
                   struct wl_resource *resource,
                   uint32_t            id)
{
	Server *s = wl_resource_get_user_data (resource);

	s->surface = wl_resource_create (client, &wl_surface_interface, 1, id);
	wl_resource_set_implementation (s->surface, &surface_impl, s, NULL);
}

static const struct wl_compositor_interface compositor_impl = { .create_surface = do_create_surface };

static void
bind_compositor (struct wl_client *client,
                 void             *data,
                 uint32_t          version,
                 uint32_t          id)
{
	wl_resource_set_implementation (wl_resource_create (client, &wl_compositor_interface, (int) version, id),
	                                &compositor_impl, data, NULL);
}

/* The clipboard now has @types; NULL for an empty one */
static void
server_offer (Server             *s,
              const gchar *const *types)
{
	struct wl_resource *offer = NULL;
	guint               i;

	if (types != NULL)
	{
		offer = wl_resource_create (s->client, &wl_data_offer_interface, 1, 0);
		wl_resource_set_implementation (offer, &offer_impl, s, NULL);
		wl_data_device_send_data_offer (s->device, offer);
		for (i = 0; types[i] != NULL; i++)
			wl_data_offer_send_offer (offer, types[i]);
	}
	wl_data_device_send_selection (s->device, offer);
}

/* ── both ends ───────────────────────────────────────────────────────── */

typedef struct
{
	Server              server;
	struct wl_display  *display;
	struct wl_registry *registry;
	struct wl_compositor *compositor;
	struct wl_surface  *surface;
	LrgCanvas          *canvas;
	LrgTextArea        *area;
	LrgTextInput       *line;
	LrgTextInput       *secret;
	LrgInputMethod     *im;
	LrgClipboardReader *clip;
} World;

static void
on_global (void               *data,
           struct wl_registry *registry,
           uint32_t            name,
           const char         *interface,
           uint32_t            version)
{
	World *w = data;

	(void) version;
	if (strcmp (interface, wl_compositor_interface.name) == 0)
	{
		w->compositor = wl_registry_bind (registry, name, &wl_compositor_interface, 1);
		w->surface = wl_compositor_create_surface (w->compositor);
	}
}

static const struct wl_registry_listener registry_listener = { on_global, NULL };

/* One turn of everything: the server answers, the client reads what the
 * window library would have read, and a frame begins */
static void
turn (World *w)
{
	guint i;

	for (i = 0; i < 4; i++)
	{
		wl_display_flush (w->display);
		wl_event_loop_dispatch (wl_display_get_event_loop (w->server.display), 0);
		wl_display_flush_clients (w->server.display);
		while (wl_display_prepare_read (w->display) != 0)
			wl_display_dispatch_pending (w->display);
		wl_display_read_events (w->display);
		wl_display_dispatch_pending (w->display);
		g_assert_cmpint (wl_display_get_error (w->display), ==, 0);
		if (w->im != NULL)
			lrg_input_method_update (w->im, w->canvas, 2.0f);
		if (w->clip != NULL)
			lrg_clipboard_reader_update (w->clip);
		g_main_context_iteration (NULL, FALSE);
	}
}

static void
world_up (World *w)
{
	gint ends[2];

	memset (w, 0, sizeof (*w));
	w->server.display = wl_display_create ();
	wl_global_create (w->server.display, &wl_compositor_interface, 1, &w->server, bind_compositor);
	wl_global_create (w->server.display, &wl_seat_interface, 1, &w->server, bind_seat);
	wl_global_create (w->server.display, &zwp_text_input_manager_v3_interface, 1, &w->server, bind_manager);
	wl_global_create (w->server.display, &wl_data_device_manager_interface, 1, &w->server, bind_data);
	g_assert_cmpint (socketpair (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, ends), ==, 0);
	w->server.client = wl_client_create (w->server.display, ends[0]);
	w->display = wl_display_connect_to_fd (ends[1]);
	g_assert_nonnull (w->display);
	w->registry = wl_display_get_registry (w->display);
	wl_registry_add_listener (w->registry, &registry_listener, w);
	turn (w);
	g_assert_nonnull (w->surface);

	w->canvas = lrg_canvas_new ();
	lrg_widget_set_size (LRG_WIDGET (w->canvas), 400.0f, 300.0f);
	w->area = lrg_text_area_new ();
	w->line = lrg_text_input_new ();
	w->secret = lrg_text_input_new ();
	lrg_text_input_set_password_mode (w->secret, TRUE);
	lrg_container_add_child (LRG_CONTAINER (w->canvas), LRG_WIDGET (w->area));
	lrg_container_add_child (LRG_CONTAINER (w->canvas), LRG_WIDGET (w->line));
	lrg_container_add_child (LRG_CONTAINER (w->canvas), LRG_WIDGET (w->secret));
	lrg_widget_allocate (LRG_WIDGET (w->area), 10.0f, 20.0f, 300.0f, 100.0f);
	lrg_widget_allocate (LRG_WIDGET (w->line), 10.0f, 140.0f, 300.0f, 30.0f);
	lrg_widget_allocate (LRG_WIDGET (w->secret), 10.0f, 180.0f, 300.0f, 30.0f);
	w->im = _lrg_input_method_new_for_display (w->display, w->surface);
	w->clip = _lrg_clipboard_reader_new_for_display (w->display);
	g_assert_false (lrg_input_method_get_available (w->im));
	turn (w);
	g_assert_true (lrg_input_method_get_available (w->im));
}

static void
world_down (World *w)
{
	g_clear_object (&w->im);
	g_clear_object (&w->clip);
	g_object_unref (w->area);
	g_object_unref (w->line);
	g_object_unref (w->secret);
	g_object_unref (w->canvas);
	wl_surface_destroy (w->surface);
	wl_compositor_destroy (w->compositor);
	wl_registry_destroy (w->registry);
	/* the client left cleanly: the server found nothing to complain of */
	wl_display_flush (w->display);
	wl_event_loop_dispatch (wl_display_get_event_loop (w->server.display), 0);
	g_assert_cmpint (wl_display_get_error (w->display), ==, 0);
	wl_display_disconnect (w->display);
	wl_display_destroy_clients (w->server.display);
	wl_display_destroy (w->server.display);
}

static void
focus (World     *w,
       LrgWidget *widget)
{
	lrg_canvas_set_focused_widget (w->canvas, widget);
	turn (w);
}

/* ── the cases ───────────────────────────────────────────────────────── */

static void
test_compose (void)
{
	World  w;
	guint  commits;

	world_up (&w);
	lrg_text_area_set_text (w.area, "ab");
	lrg_text_area_set_cursor (w.area, 1);
	focus (&w, LRG_WIDGET (w.area));
	/* not before the compositor gave the surface the text focus */
	g_assert_cmpuint (w.server.enables, ==, 0);
	zwp_text_input_v3_send_enter (w.server.input, w.server.surface);
	turn (&w);
	g_assert_cmpuint (w.server.enables, ==, 1);
	/* in window units: twice the canvas's here */
	g_assert_cmpint (w.server.rect[0], >=, 20);
	g_assert_cmpint (w.server.rect[1], >=, 40);
	g_assert_cmpint (w.server.rect[3], >, 1);

	/* nothing moved: nothing said */
	commits = w.server.commits;
	turn (&w);
	g_assert_cmpuint (w.server.commits, ==, commits);

	/* composing shows, and is not the text; it counts at done, not before */
	zwp_text_input_v3_send_preedit_string (w.server.input, "\xe3\x81\xab", 3, 3);
	turn (&w);
	g_assert_null (lrg_text_area_get_preedit (w.area));
	zwp_text_input_v3_send_done (w.server.input, 1);
	turn (&w);
	g_assert_cmpstr (lrg_text_area_get_preedit (w.area), ==, "\xe3\x81\xab");
	g_assert_true (lrg_input_method_get_composing (w.im));
	g_assert_cmpstr (lrg_text_area_get_text (w.area), ==, "ab");

	/* entered: the preedit goes, the text comes at the caret */
	zwp_text_input_v3_send_commit_string (w.server.input, "\xe6\x97\xa5\xe6\x9c\xac");
	zwp_text_input_v3_send_done (w.server.input, 2);
	turn (&w);
	g_assert_null (lrg_text_area_get_preedit (w.area));
	g_assert_false (lrg_input_method_get_composing (w.im));
	g_assert_cmpstr (lrg_text_area_get_text (w.area), ==, "a\xe6\x97\xa5\xe6\x9c\xac" "b");
	g_assert_cmpuint (lrg_text_area_get_cursor (w.area), ==, 7);

	/* taken back and replaced; a count inside of a character is a whole one */
	zwp_text_input_v3_send_delete_surrounding_text (w.server.input, 2, 0);
	zwp_text_input_v3_send_commit_string (w.server.input, "x");
	zwp_text_input_v3_send_done (w.server.input, 3);
	turn (&w);
	g_assert_cmpstr (lrg_text_area_get_text (w.area), ==, "a\xe6\x97\xa5xb");
	/* more than there is */
	zwp_text_input_v3_send_delete_surrounding_text (w.server.input, 4000000000u, 4000000000u);
	zwp_text_input_v3_send_done (w.server.input, 4);
	turn (&w);
	g_assert_cmpstr (lrg_text_area_get_text (w.area), ==, "");

	/* the window loses the focus in the middle of a word */
	zwp_text_input_v3_send_preedit_string (w.server.input, "ka", 2, 2);
	zwp_text_input_v3_send_done (w.server.input, 5);
	turn (&w);
	g_assert_nonnull (lrg_text_area_get_preedit (w.area));
	zwp_text_input_v3_send_leave (w.server.input, w.server.surface);
	turn (&w);
	g_assert_null (lrg_text_area_get_preedit (w.area));
	g_assert_cmpstr (lrg_text_area_get_text (w.area), ==, "");
	zwp_text_input_v3_send_enter (w.server.input, w.server.surface);
	turn (&w);
	g_assert_cmpuint (w.server.enables, ==, 2);
	world_down (&w);
}

/* From one entry to another, and never into a password */
static void
test_targets (void)
{
	World w;

	world_up (&w);
	zwp_text_input_v3_send_enter (w.server.input, w.server.surface);
	turn (&w);
	g_assert_cmpuint (w.server.enables, ==, 0);

	focus (&w, LRG_WIDGET (w.line));
	g_assert_cmpuint (w.server.enables, ==, 1);
	zwp_text_input_v3_send_commit_string (w.server.input, "\xc3\xa9t\xc3\xa9");
	zwp_text_input_v3_send_done (w.server.input, 1);
	turn (&w);
	g_assert_cmpstr (lrg_text_input_get_text (w.line), ==, "\xc3\xa9t\xc3\xa9");
	zwp_text_input_v3_send_delete_surrounding_text (w.server.input, 2, 0);
	zwp_text_input_v3_send_done (w.server.input, 2);
	turn (&w);
	g_assert_cmpstr (lrg_text_input_get_text (w.line), ==, "\xc3\xa9t");

	/* a word begun in one entry is not finished in the next */
	focus (&w, LRG_WIDGET (w.area));
	zwp_text_input_v3_send_preedit_string (w.server.input, "ni", 2, 2);
	zwp_text_input_v3_send_done (w.server.input, 3);
	turn (&w);
	g_assert_nonnull (lrg_text_area_get_preedit (w.area));
	focus (&w, LRG_WIDGET (w.line));
	g_assert_null (lrg_text_area_get_preedit (w.area));
	g_assert_cmpstr (lrg_text_area_get_text (w.area), ==, "");

	/* a password: switched off, and what comes all the same is dropped */
	focus (&w, LRG_WIDGET (w.secret));
	g_assert_cmpuint (w.server.disables, ==, w.server.enables);
	zwp_text_input_v3_send_preedit_string (w.server.input, "hunter", 6, 6);
	zwp_text_input_v3_send_commit_string (w.server.input, "hunter2");
	zwp_text_input_v3_send_done (w.server.input, 4);
	turn (&w);
	g_assert_cmpstr (lrg_text_input_get_text (w.secret), ==, NULL);
	lrg_text_input_set_preedit (w.secret, "hunter", 6);

	/* read-only text takes nothing either */
	lrg_text_area_set_editable (w.area, FALSE);
	focus (&w, LRG_WIDGET (w.area));
	g_assert_cmpuint (w.server.disables, ==, w.server.enables);
	world_down (&w);
}

static void
on_read (GObject      *source,
         GAsyncResult *result,
         gpointer      user_data)
{
	(void) source;
	*(GAsyncResult **) user_data = g_object_ref (result);
}

static void
test_clipboard (void)
{
	static const gchar *const picture[] = { "text/plain", "image/png", NULL };
	static const gchar *const text[] = { "text/plain", NULL };
	g_autoptr(GCancellable) cancellable = g_cancellable_new ();
	g_autoptr(GBytes) got = NULL;
	g_autoptr(GError) error = NULL;
	GAsyncResult     *result = NULL;
	World             w;

	world_up (&w);
	g_assert_false (lrg_clipboard_reader_has_type (w.clip, "image/png"));
	server_offer (&w.server, picture);
	turn (&w);
	g_assert_true (lrg_clipboard_reader_has_type (w.clip, "image/png"));
	g_assert_false (lrg_clipboard_reader_has_type (w.clip, "image/gif"));

	w.server.clipboard = "PNG\0data";
	w.server.clipboard_size = 8;
	lrg_clipboard_reader_read_async (w.clip, "image/png", 100, NULL, on_read, &result);
	while (result == NULL)
		turn (&w);
	got = lrg_clipboard_reader_read_finish (w.clip, result, &error);
	g_assert_no_error (error);
	g_assert_cmpmem (g_bytes_get_data (got, NULL), g_bytes_get_size (got), "PNG\0data", 8);
	g_clear_object (&result);

	/* more than wanted */
	lrg_clipboard_reader_read_async (w.clip, "image/png", 7, NULL, on_read, &result);
	while (result == NULL)
		turn (&w);
	g_assert_null (lrg_clipboard_reader_read_finish (w.clip, result, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE);
	g_clear_error (&error);
	g_clear_object (&result);

	/* an owner that never writes: nothing waits, and it can be given up */
	w.server.keep_open = TRUE;
	lrg_clipboard_reader_read_async (w.clip, "image/png", 100, cancellable, on_read, &result);
	turn (&w);
	turn (&w);
	g_assert_null (result);
	g_cancellable_cancel (cancellable);
	while (result == NULL)
		turn (&w);
	g_assert_null (lrg_clipboard_reader_read_finish (w.clip, result, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	g_clear_error (&error);
	g_clear_object (&result);
	close (w.server.kept);

	/* another thing copied, then nothing */
	server_offer (&w.server, text);
	turn (&w);
	g_assert_false (lrg_clipboard_reader_has_type (w.clip, "image/png"));
	lrg_clipboard_reader_read_async (w.clip, "image/png", 100, NULL, on_read, &result);
	while (result == NULL)
		turn (&w);
	g_assert_null (lrg_clipboard_reader_read_finish (w.clip, result, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
	g_clear_object (&result);
	server_offer (&w.server, NULL);
	turn (&w);
	g_assert_false (lrg_clipboard_reader_has_type (w.clip, "text/plain"));
	world_down (&w);
}

/* Without a window there is neither, and nothing breaks */
static void
test_no_window (void)
{
	g_autoptr(LrgInputMethod)     im = lrg_input_method_new ();
	g_autoptr(LrgClipboardReader) clip = lrg_clipboard_reader_new ();
	g_autoptr(LrgCanvas)          canvas = lrg_canvas_new ();

	lrg_input_method_update (im, canvas, 1.0f);
	lrg_clipboard_reader_update (clip);
	g_assert_false (lrg_input_method_get_available (im));
	g_assert_false (lrg_clipboard_reader_has_type (clip, "image/png"));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ui/wayland-input/compose", test_compose);
	g_test_add_func ("/ui/wayland-input/targets", test_targets);
	g_test_add_func ("/ui/wayland-input/clipboard", test_clipboard);
	g_test_add_func ("/ui/wayland-input/no-window", test_no_window);
	return g_test_run ();
}
