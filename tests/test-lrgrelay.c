/* test-lrgrelay.c - the relay as a program of its own
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Starts the built program and plays through it over sockets of this
 * machine. What the relay does is tested in test-relay.c.
 */

#include <libregnum.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <string.h>

/* Runs it to its end; returns its exit status */
static gint
run (const gchar *const  *args,
     gchar              **out,
     gchar              **err)
{
	g_autoptr(GPtrArray)   argv = g_ptr_array_new ();
	g_autoptr(GSubprocess) process = NULL;
	g_autoptr(GError)      error = NULL;
	guint                  i;

	g_ptr_array_add (argv, (gpointer) LRGRELAY_BIN_PATH);
	for (i = 0; args[i] != NULL; i++)
		g_ptr_array_add (argv, (gpointer) args[i]);
	g_ptr_array_add (argv, NULL);
	process = g_subprocess_newv ((const gchar *const *) argv->pdata,
	                             G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE, &error);
	g_assert_no_error (error);
	g_subprocess_communicate_utf8 (process, NULL, NULL, out, err, &error);
	g_assert_no_error (error);
	g_assert_true (g_subprocess_get_if_exited (process));
	return g_subprocess_get_exit_status (process);
}

static gchar *
write_file (const gchar *folder,
            const gchar *name,
            const gchar *text)
{
	g_autoptr(GError) error = NULL;
	gchar            *path = g_build_filename (folder, name, NULL);

	g_file_set_contents (path, text, -1, &error);
	g_assert_no_error (error);
	return path;
}

static void
remove_folder (const gchar *folder)
{
	static const gchar *const names[] = { "secret", "relay.yaml", "empty" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autofree gchar *path = g_build_filename (folder, names[i], NULL);

		g_unlink (path);
	}
	g_rmdir (folder);
}

static void
test_words (void)
{
	static const gchar *const help[] = { "--help", NULL };
	static const gchar *const license[] = { "--license", NULL };
	static const gchar *const version[] = { "--version", NULL };
	static const gchar *const secret[] = { "secret", NULL };
	static const gchar *const unknown[] = { "dance", NULL };
	static const gchar *const none[] = { "check", NULL };
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	g_autofree gchar *second = NULL;

	g_assert_cmpint (run (help, &out, NULL), ==, 0);
	g_assert_nonnull (strstr (out, "Examples:"));
	g_clear_pointer (&out, g_free);
	g_assert_cmpint (run (license, &out, NULL), ==, 0);
	g_assert_nonnull (strstr (out, "AGPL-3.0-or-later"));
	g_clear_pointer (&out, g_free);
	g_assert_cmpint (run (version, &out, NULL), ==, 0);
	g_assert_nonnull (strstr (out, LRG_VERSION_STRING));
	g_clear_pointer (&out, g_free);
	g_assert_cmpint (run (secret, &out, NULL), ==, 0);
	g_assert_cmpint (run (secret, &second, NULL), ==, 0);
	g_assert_cmpuint (strlen (out), ==, 45);
	g_assert_cmpstr (out, !=, second);
	g_assert_cmpint (run (unknown, NULL, &err), ==, 2);
	g_clear_pointer (&err, g_free);
	g_assert_cmpint (run (none, NULL, &err), ==, 1);
	g_assert_nonnull (strstr (err, "secret-file"));
}

/* Every mistake in the configuration is named, and nothing is started */
static void
test_mistakes (void)
{
	static const struct { const gchar *text; const gchar *says; } cases[] = {
		{ "port: many\n",           "port" },
		{ "port: 70000\n",          "65535" },
		{ "max-rooms: 0\n",         "max-rooms" },
		{ "max-rooms: 1.5\n",       "max-rooms" },
		{ "stream-cache: 10\n",     "2097152" },
		{ "report-interval: -1\n",  "report-interval" },
		{ "address: [ a ]\n",       "address" },
		{ "max-room: 3\n",          "max-room" },
		{ "- a\n",                  "keys" },
		{ "a: b: c\n",              "relay.yaml" },
	};
	g_autoptr(GError) error = NULL;
	g_autofree gchar *folder = g_dir_make_tmp ("lrgrelay-XXXXXX", &error);
	g_autofree gchar *secret = write_file (folder, "secret", "# the first\n\n  0123456789abcdef  \n");
	g_autofree gchar *brief = NULL;
	guint             i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autofree gchar *config = write_file (folder, "relay.yaml", cases[i].text);
		g_autofree gchar *err = NULL;
		const gchar      *args[] = { "check", "--config", NULL, "--secret-file", NULL, NULL };

		args[2] = config;
		args[4] = secret;
		g_assert_cmpint (run (args, NULL, &err), ==, 1);
		g_assert_nonnull (strstr (err, cases[i].says));
	}
	{
		g_autofree gchar *config = write_file (folder, "relay.yaml", "port: 1234\nmax-players: 5\n");
		g_autofree gchar *out = NULL;
		g_autofree gchar *err = NULL;
		const gchar      *args[] = { "check", "--config", NULL, "--secret-file", NULL, NULL };

		args[2] = config;
		args[4] = secret;
		g_assert_cmpint (run (args, &out, NULL), ==, 0);
		g_assert_nonnull (strstr (out, "port: 1234\n"));
		g_assert_nonnull (strstr (out, "max-players: 5\n"));
		g_assert_nonnull (strstr (out, "secrets: 1"));
		/* the secret itself is not said */
		g_assert_null (strstr (out, "0123456789abcdef"));
		brief = write_file (folder, "empty", "# nothing\n");
		args[4] = brief;
		g_assert_cmpint (run (args, NULL, &err), ==, 1);
		g_assert_nonnull (strstr (err, "no secret"));
		g_clear_pointer (&err, g_free);
		g_free (write_file (folder, "empty", "too short\n"));
		g_assert_cmpint (run (args, NULL, &err), ==, 1);
		g_assert_nonnull (strstr (err, "16"));
	}
	remove_folder (folder);
}

/* Two players over a relay that runs, with tickets it made itself */
static void
test_match (void)
{
	g_autoptr(GError)           error = NULL;
	g_autofree gchar           *folder = g_dir_make_tmp ("lrgrelay-XXXXXX", &error);
	g_autofree gchar           *secret = write_file (folder, "secret", "0123456789abcdef\nfedcba9876543210\n");
	g_autofree gchar           *text = NULL;
	g_autofree gchar           *config = NULL;
	g_autoptr(GSubprocess)      process = NULL;
	g_autoptr(GDataInputStream) lines = NULL;
	g_autofree gchar           *line = NULL;
	g_autoptr(GBytes)           key = lrg_udp_transport_generate_key ();
	LrgUdpTransport            *transports[2] = { NULL, NULL };
	LrgNatTraversal            *nats[2] = { NULL, NULL };
	guint                       port = 0;
	gint64                      end;
	guint                       i;

	text = g_strdup_printf ("address: 127.0.0.1\nport: 0\nsecret-file: %s\nreport-interval: 0\n", secret);
	config = write_file (folder, "relay.yaml", text);
	process = g_subprocess_new (G_SUBPROCESS_FLAGS_STDOUT_PIPE, &error, LRGRELAY_BIN_PATH, "--config", config, NULL);
	g_assert_no_error (error);
	lines = g_data_input_stream_new (g_subprocess_get_stdout_pipe (process));
	line = g_data_input_stream_read_line (lines, NULL, NULL, &error);
	g_assert_no_error (error);
	g_assert_nonnull (strstr (line, "port "));
	port = (guint) g_ascii_strtoull (strstr (line, "port ") + 5, NULL, 10);
	g_assert_cmpuint (port, >, 0);

	for (i = 0; i < 2; i++)
	{
		const gchar              *args[] = { "ticket", "-c", NULL, "--room", "a", "--member", NULL, "--minutes", "5", NULL };
		g_autofree gchar         *out = NULL;
		g_autoptr(LrgRelayTicket) ticket = NULL;

		args[2] = config;
		args[6] = i == 0 ? "0" : "1";
		g_assert_cmpint (run (args, &out, NULL), ==, 0);
		ticket = lrg_relay_ticket_new_from_string (g_strstrip (out), &error);
		g_assert_no_error (error);
		transports[i] = lrg_udp_transport_new ("127.0.0.1", 0, &error);
		g_assert_no_error (error);
		lrg_udp_transport_set_key (transports[i], i, key, &error);
		nats[i] = lrg_nat_traversal_new (transports[i], "127.0.0.1", (guint16) port, ticket, &error);
		g_assert_no_error (error);
		lrg_nat_traversal_set_direct (nats[i], FALSE);
	}
	end = g_get_monotonic_time () + 20 * G_USEC_PER_SEC;
	while (g_get_monotonic_time () < end &&
	       (!lrg_udp_transport_is_peer_ready (transports[0], 1) || !lrg_udp_transport_is_peer_ready (transports[1], 0)))
	{
		lrg_nat_traversal_update (nats[0]);
		lrg_nat_traversal_update (nats[1]);
		g_usleep (1000);
	}
	g_assert_cmpint (lrg_nat_traversal_get_peer_path (nats[0], 1), ==, LRG_PEER_PATH_RELAY);
	g_assert_true (lrg_udp_transport_is_peer_ready (transports[0], 1));
	g_assert_true (lrg_udp_transport_is_peer_ready (transports[1], 0));
	for (i = 0; i < 2; i++)
	{
		g_object_unref (nats[i]);
		g_object_unref (transports[i]);
	}

	/* it ends when it is told to, and says what it did, but not for whom */
	g_subprocess_send_signal (process, SIGTERM);
	g_clear_pointer (&line, g_free);
	line = g_data_input_stream_read_line (lines, NULL, NULL, &error);
	g_assert_true (g_str_has_prefix (line, "rooms "));
	g_assert_null (strstr (line, "carried 0,"));
	g_assert_null (strstr (line, "127.0.0.1"));
	g_subprocess_wait (process, NULL, &error);
	g_assert_no_error (error);
	g_assert_true (g_subprocess_get_if_exited (process));
	g_assert_cmpint (g_subprocess_get_exit_status (process), ==, 0);
	remove_folder (folder);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/lrgrelay/words", test_words);
	g_test_add_func ("/lrgrelay/mistakes", test_mistakes);
	g_test_add_func ("/lrgrelay/match", test_match);

	return g_test_run ();
}
