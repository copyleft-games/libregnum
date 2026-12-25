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
#include <fcntl.h>
#include <glib-unix.h>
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
	struct wl_resource *keyboard;
	struct wl_resource *source;       /* what the client put on the clipboard */
	gchar              *source_type;
	guint32             source_serial;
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
do_get_keyboard (struct wl_client   *client,
                 struct wl_resource *resource,
                 uint32_t            id)
{
	Server *s = wl_resource_get_user_data (resource);

	s->keyboard = wl_resource_create (client, &wl_keyboard_interface, 1, id);
	wl_resource_set_implementation (s->keyboard, NULL, s, NULL);
}

static const struct wl_seat_interface seat_impl = { .get_keyboard = do_get_keyboard };

static void
bind_seat (struct wl_client *client,
           void             *data,
           uint32_t          version,
           uint32_t          id)
{
	struct wl_resource *seat = wl_resource_create (client, &wl_seat_interface, (int) version, id);

	wl_resource_set_implementation (seat, &seat_impl, data, NULL);
	wl_seat_send_capabilities (seat, WL_SEAT_CAPABILITY_KEYBOARD);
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

static void
do_set_selection (struct wl_client   *client,
                  struct wl_resource *resource,
                  struct wl_resource *source,
                  uint32_t            serial)
{
	Server *s = wl_resource_get_user_data (resource);

	(void) client;
	s->source = source;
	s->source_serial = serial;
}

static const struct wl_data_device_interface device_impl = {
	.set_selection = do_set_selection, .release = do_destroy
};

static void
do_source_offer (struct wl_client   *client,
                 struct wl_resource *resource,
                 const char         *mime_type)
{
	Server *s = wl_resource_get_user_data (resource);

	(void) client;
	g_free (s->source_type);
	s->source_type = g_strdup (mime_type);
}

static const struct wl_data_source_interface source_impl = { .offer = do_source_offer, .destroy = do_destroy };

static void
on_source_gone (struct wl_resource *resource)
{
	Server *s = wl_resource_get_user_data (resource);

	if (s->source == resource)
		s->source = NULL;
}

static void
do_create_source (struct wl_client   *client,
                  struct wl_resource *resource,
                  uint32_t            id)
{
	wl_resource_set_implementation (wl_resource_create (client, &wl_data_source_interface, 1, id), &source_impl,
	                                wl_resource_get_user_data (resource), on_source_gone);
}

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

static const struct wl_data_device_manager_interface data_impl = {
	.create_data_source = do_create_source, .get_data_device = do_get_device
};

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
	gboolean            free_text;     /* lrg_input_method_update_caret() */
	gboolean            free_enabled;
	GString            *told;          /* the signals, in order */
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
		if (w->im != NULL && w->free_text)
			lrg_input_method_update_caret (w->im, w->free_enabled, 30.5f, 40.0f, 9.0f, 17.5f);
		else if (w->im != NULL)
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
	if (w->told != NULL)
		g_string_free (w->told, TRUE);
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
on_free_preedit (LrgInputMethod *im,
                 const gchar    *text,
                 gint            cursor,
                 gpointer        user_data)
{
	(void) im;
	g_string_append_printf (((World *) user_data)->told, "[%s|%d]", text != NULL ? text : "-", cursor);
}

static void
on_free_commit (LrgInputMethod *im,
                const gchar    *text,
                gpointer        user_data)
{
	(void) im;
	g_string_append_printf (((World *) user_data)->told, "+%s", text);
}

static void
on_free_delete (LrgInputMethod *im,
                guint           before,
                guint           after,
                gpointer        user_data)
{
	(void) im;
	g_string_append_printf (((World *) user_data)->told, "<%u,%u>", before, after);
}

/* What was told since the last time is @expected */
static void
assert_told (World       *w,
             const gchar *expected)
{
	turn (w);
	g_assert_cmpstr (w->told->str, ==, expected);
	g_string_truncate (w->told, 0);
}

/* A program that shows its text itself: a caret goes in, signals come out */
static void
test_free_text (void)
{
	World w;
	guint commits;

	world_up (&w);
	w.told = g_string_new (NULL);
	g_signal_connect (w.im, "preedit", G_CALLBACK (on_free_preedit), &w);
	g_signal_connect (w.im, "commit", G_CALLBACK (on_free_commit), &w);
	g_signal_connect (w.im, "delete-surrounding", G_CALLBACK (on_free_delete), &w);
	w.free_text = TRUE;

	/* no text wanted: the compositor hears nothing of it */
	zwp_text_input_v3_send_enter (w.server.input, w.server.surface);
	assert_told (&w, "");
	g_assert_cmpuint (w.server.enables, ==, 0);

	w.free_enabled = TRUE;
	assert_told (&w, "");
	g_assert_cmpuint (w.server.enables, ==, 1);
	g_assert_cmpint (w.server.rect[0], ==, 30);
	g_assert_cmpint (w.server.rect[1], ==, 40);
	g_assert_cmpint (w.server.rect[2], ==, 9);
	g_assert_cmpint (w.server.rect[3], ==, 18);
	commits = w.server.commits;
	assert_told (&w, "");
	g_assert_cmpuint (w.server.commits, ==, commits);

	/* at done, not before; the next one replaces it without a gap */
	zwp_text_input_v3_send_preedit_string (w.server.input, "\xe3\x81\xab", 3, 3);
	assert_told (&w, "");
	zwp_text_input_v3_send_done (w.server.input, 1);
	assert_told (&w, "[\xe3\x81\xab|3]");
	g_assert_true (lrg_input_method_get_composing (w.im));
	zwp_text_input_v3_send_preedit_string (w.server.input, "ni", 1, 1);
	zwp_text_input_v3_send_done (w.server.input, 2);
	assert_told (&w, "[ni|1]");

	/* all at once, in the protocol's order whatever order they came in */
	zwp_text_input_v3_send_preedit_string (w.server.input, "z", 1, 1);
	zwp_text_input_v3_send_commit_string (w.server.input, "\xe6\x97\xa5");
	zwp_text_input_v3_send_delete_surrounding_text (w.server.input, 2, 1);
	zwp_text_input_v3_send_done (w.server.input, 3);
	assert_told (&w, "[-|0]<2,1>+\xe6\x97\xa5[z|1]");

	/* a done with nothing ends the composing, once */
	zwp_text_input_v3_send_done (w.server.input, 4);
	assert_told (&w, "[-|0]");
	zwp_text_input_v3_send_done (w.server.input, 5);
	assert_told (&w, "");
	g_assert_false (lrg_input_method_get_composing (w.im));

	/* keys are commands from now on: given up, and nothing gets in late */
	zwp_text_input_v3_send_preedit_string (w.server.input, "k", 1, 1);
	zwp_text_input_v3_send_done (w.server.input, 6);
	assert_told (&w, "[k|1]");
	zwp_text_input_v3_send_commit_string (w.server.input, "k");
	zwp_text_input_v3_send_done (w.server.input, 7);
	w.free_enabled = FALSE;
	assert_told (&w, "[-|0]");
	g_assert_cmpuint (w.server.disables, ==, 1);
	zwp_text_input_v3_send_commit_string (w.server.input, "dd");
	zwp_text_input_v3_send_done (w.server.input, 8);
	assert_told (&w, "");

	/* the window loses the focus while composing */
	w.free_enabled = TRUE;
	assert_told (&w, "");
	zwp_text_input_v3_send_preedit_string (w.server.input, "k", 1, 1);
	zwp_text_input_v3_send_done (w.server.input, 9);
	assert_told (&w, "[k|1]");
	zwp_text_input_v3_send_leave (w.server.input, w.server.surface);
	assert_told (&w, "[-|0]");

	/* back to entries: no signals, and the entry gets the text */
	w.free_text = FALSE;
	zwp_text_input_v3_send_enter (w.server.input, w.server.surface);
	focus (&w, LRG_WIDGET (w.area));
	zwp_text_input_v3_send_commit_string (w.server.input, "x");
	zwp_text_input_v3_send_done (w.server.input, 10);
	assert_told (&w, "");
	g_assert_cmpstr (lrg_text_area_get_text (w.area), ==, "x");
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
	g_auto(GStrv)     types = NULL;
	guint             serial;
	World             w;

	world_up (&w);
	g_assert_false (lrg_clipboard_reader_has_type (w.clip, "image/png"));
	types = lrg_clipboard_reader_get_types (w.clip);
	g_assert_cmpuint (g_strv_length (types), ==, 0);
	g_clear_pointer (&types, g_strfreev);
	serial = lrg_clipboard_reader_get_serial (w.clip);
	server_offer (&w.server, picture);
	turn (&w);
	g_assert_true (lrg_clipboard_reader_has_type (w.clip, "image/png"));
	g_assert_false (lrg_clipboard_reader_has_type (w.clip, "image/gif"));
	types = lrg_clipboard_reader_get_types (w.clip);
	g_assert_true (g_strv_equal ((const gchar *const *) types, picture));
	g_assert_cmpuint (lrg_clipboard_reader_get_serial (w.clip), ==, serial + 1);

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
/* What we put there: whole for a slow reader, harmless for one that leaves,
 * and forgotten once somebody else has the clipboard */
static void
test_clipboard_put (void)
{
	g_autoptr(GBytes)     big = NULL;
	g_autoptr(GByteArray) got = g_byte_array_new ();
	guint8               *data = g_malloc (300000);
	guint8                chunk[4096];
	gssize                n;
	gint                  ends[2];
	guint                 i;
	World                 w;

	for (i = 0; i < 300000; i++)
		data[i] = (guint8) (i * 7 + i / 256);
	big = g_bytes_new_take (data, 300000);
	world_up (&w);

	/* nobody touched the window yet */
	g_assert_false (lrg_clipboard_reader_put (w.clip, "image/png", big));
	turn (&w);
	g_assert_null (w.server.source);

	g_assert_nonnull (w.server.keyboard);
	wl_keyboard_send_key (w.server.keyboard, 77, 0, 30, WL_KEYBOARD_KEY_STATE_PRESSED);
	turn (&w);
	g_assert_true (lrg_clipboard_reader_put (w.clip, "image/png", big));
	turn (&w);
	g_assert_nonnull (w.server.source);
	g_assert_cmpstr (w.server.source_type, ==, "image/png");
	g_assert_cmpuint (w.server.source_serial, ==, 77);

	/* more than a pipe holds, a bit at a time */
	g_assert_cmpint (pipe2 (ends, O_CLOEXEC | O_NONBLOCK), ==, 0);
	g_assert_true (g_unix_set_fd_nonblocking (ends[1], FALSE, NULL));
	wl_data_source_send_send (w.server.source, "image/png", ends[1]);
	close (ends[1]);
	for (;;)
	{
		turn (&w);
		n = read (ends[0], chunk, sizeof (chunk));
		if (n == 0)
			break;
		if (n > 0)
			g_byte_array_append (got, chunk, (guint) n);
		else
			g_assert_cmpint (errno, ==, EAGAIN);
	}
	close (ends[0]);
	g_assert_cmpmem (got->data, got->len, g_bytes_get_data (big, NULL), g_bytes_get_size (big));

	/* a type nobody offered: an end at once, nothing in it */
	g_assert_cmpint (pipe2 (ends, O_CLOEXEC), ==, 0);
	wl_data_source_send_send (w.server.source, "text/plain", ends[1]);
	close (ends[1]);
	turn (&w);
	g_assert_cmpint (read (ends[0], chunk, sizeof (chunk)), ==, 0);
	close (ends[0]);

	/* a reader that leaves in the middle does not end the program */
	g_assert_cmpint (pipe2 (ends, O_CLOEXEC), ==, 0);
	wl_data_source_send_send (w.server.source, "image/png", ends[1]);
	close (ends[1]);
	turn (&w);
	close (ends[0]);
	for (i = 0; i < 20; i++)
		turn (&w);

	/* somebody else has it */
	wl_data_source_send_cancelled (w.server.source);
	turn (&w);
	g_assert_null (w.server.source);
	g_free (w.server.source_type);
	world_down (&w);
}

/* Where something is dragged over the window, which its own pointer does not say */
static void
test_drag_position (void)
{
	gdouble x = -1.0;
	gdouble y = -1.0;
	World   w;

	world_up (&w);
	g_assert_false (lrg_clipboard_reader_get_drag_position (w.clip, &x, &y));
	g_assert_cmpfloat (x, ==, -1.0);
	wl_data_device_send_enter (w.server.device, 5, w.server.surface, wl_fixed_from_double (10.0), wl_fixed_from_double (20.5), NULL);
	turn (&w);
	g_assert_true (lrg_clipboard_reader_get_drag_position (w.clip, &x, &y));
	g_assert_cmpfloat (x, ==, 10.0);
	g_assert_cmpfloat (y, ==, 20.5);
	wl_data_device_send_motion (w.server.device, 6, wl_fixed_from_double (300.0), wl_fixed_from_double (40.0));
	wl_data_device_send_drop (w.server.device);
	wl_data_device_send_leave (w.server.device);
	turn (&w);
	g_assert_true (lrg_clipboard_reader_get_drag_position (w.clip, &x, NULL));
	g_assert_cmpfloat (x, ==, 300.0);
	world_down (&w);
}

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
	g_test_add_func ("/ui/wayland-input/free-text", test_free_text);
	g_test_add_func ("/ui/wayland-input/clipboard", test_clipboard);
	g_test_add_func ("/ui/wayland-input/clipboard-put", test_clipboard_put);
	g_test_add_func ("/ui/wayland-input/drag-position", test_drag_position);
	g_test_add_func ("/ui/wayland-input/no-window", test_no_window);
	return g_test_run ();
}
