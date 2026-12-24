/* test-ui-secret-entry.c - an LrgTextInput in password mode leaves nothing in the heap
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This program has a free() of its own, which looks into every block given
 * back while a password is typed. It needs glibc, and the sanitizers bring
 * a free() of theirs: skipped elsewhere.
 */

#include <libregnum.h>
#include <string.h>

#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__)
#define CAN_WATCH (1)
#include <dlfcn.h>
#include <malloc.h>

static const gchar *watched = NULL;     /* what must not be given back */
static guint        found = 0;

void free (void *block);

void
free (void *block)
{
	static void (*real_free) (void *) = NULL;

	if (real_free == NULL)
		real_free = (void (*) (void *)) dlsym (RTLD_NEXT, "free");
	if (block != NULL && watched != NULL &&
	    memmem (block, malloc_usable_size (block), watched, strlen (watched)) != NULL)
		found++;
	real_free (block);
}
#endif

/* type: @text one key at a time, the last one taken back */
static void
type (LrgCanvas   *canvas,
      const gchar *text)
{
	LrgCanvasInput input;
	const gchar   *p;

	for (p = text; *p != '\0'; p++)
	{
		lrg_canvas_input_init (&input);
		input.chars[0] = (gunichar) *p;
		input.n_chars = 1;
		lrg_canvas_process_input (canvas, &input);
	}
	lrg_canvas_input_init (&input);
	input.keys[0] = GRL_KEY_BACKSPACE;
	input.n_keys = 1;
	lrg_canvas_process_input (canvas, &input);
}

/* check: how many blocks with the typed text were given back */
static guint
check (gboolean password)
{
	LrgCanvas    *canvas = lrg_canvas_new ();
	LrgTextInput *input = lrg_text_input_new ();
	guint         leaks = 0;

	lrg_text_input_set_password_mode (input, password);
	lrg_container_add_child (LRG_CONTAINER (canvas), LRG_WIDGET (input));
	lrg_canvas_set_focused_widget (canvas, LRG_WIDGET (input));
#ifdef CAN_WATCH
	found = 0;
	watched = "hunt";
#endif
	type (canvas, "hunterr");
	g_assert_cmpuint (strlen (lrg_text_input_get_text (input)), ==, 6);
	lrg_text_input_set_text (input, "");
	type (canvas, "hunterr");
	lrg_canvas_set_focused_widget (canvas, NULL);
	lrg_container_remove_child (LRG_CONTAINER (canvas), LRG_WIDGET (input));
	g_object_unref (input);
	g_object_unref (canvas);
#ifdef CAN_WATCH
	watched = NULL;
	leaks = found;
#endif
	return leaks;
}

static void
test_password (void)
{
#ifndef CAN_WATCH
	g_test_skip ("needs a free() of its own");
	return;
#endif
	/* the watch works: an ordinary entry does leave its text */
	g_assert_cmpuint (check (FALSE), >, 0);
	g_assert_cmpuint (check (TRUE), ==, 0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ui/secret-entry/password", test_password);
	return g_test_run ();
}
