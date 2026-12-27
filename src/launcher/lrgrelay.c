/* lrgrelay.c - where the players of a match meet
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The program around LrgRelayServer. It is linked with that one class and
 * what it needs, not with the engine: a server has no use for a renderer.
 *
 * One thread does it all. Nothing in the main loop waits: the socket does
 * not block, and files are read before the loop starts.
 */

#define LIBREGNUM_COMPILATION 1

#include "../net/lrg-relay-server.h"

#include <glib/gstdio.h>
#include <openssl/rand.h>
#include <string.h>
#include <yaml-glib.h>

#ifdef G_OS_UNIX
#include <glib-unix.h>
#endif

#define DEFAULT_PORT   (7790)
#define STEP_INTERVAL  (10)       /* ms, while somebody is there */

static const gchar *license_text =
	"lrgrelay is part of Libregnum.\n"
	"SPDX-License-Identifier: AGPL-3.0-or-later\n"
	"Copyright 2026 Zach Podbielniak\n";

static const gchar *about =
	"Commands:\n"
	"  serve     run the relay (what it does without a command)\n"
	"  check     read the configuration, say what it means, and end\n"
	"  secret    print a new secret for the relay and the lobby\n"
	"  ticket    print a ticket, for trying things out\n"
	"\n"
	"The configuration is YAML. Every key may be left out but secret-file:\n"
	"\n"
	"  secret-file: /etc/lrgrelay/secret   # one secret a line; the lobby uses the first\n"
	"  address: \"::\"                       # all networks, IPv6 and IPv4\n"
	"  port: 7790                          # 0 for a free one, which is then told\n"
	"  max-rooms: 1000\n"
	"  max-players: 32                     # in a room\n"
	"  max-viewers: 200                    # in a room\n"
	"  bytes-per-second: 262144            # a player may send\n"
	"  viewer-bytes-per-second: 1048576    # a viewer is sent\n"
	"  stream-cache: 16777216              # bytes, a match with viewers\n"
	"  max-ticket-time: 86400              # seconds\n"
	"  report-interval: 300                # seconds between lines of numbers, 0 for none\n"
	"\n"
	"Examples:\n"
	"  lrgrelay secret > /etc/lrgrelay/secret\n"
	"  lrgrelay --config /etc/lrgrelay/relay.yaml\n"
	"  lrgrelay check --config relay.yaml\n"
	"  lrgrelay ticket --config relay.yaml --room test --member 0 --minutes 30\n";

static gchar *config_path = NULL;
static gchar *secret_path = NULL;
static gchar *room = NULL;
static gchar *role_name = NULL;
static gint member = 0;
static gint minutes = 60;
static gint port_option = -1;
static gboolean show_license = FALSE;
static gboolean show_version = FALSE;

static const GOptionEntry entries[] = {
	{ "config", 'c', 0, G_OPTION_ARG_FILENAME, &config_path, "The configuration", "FILE" },
	{ "secret-file", 's', 0, G_OPTION_ARG_FILENAME, &secret_path, "The secrets, instead of the file the configuration names", "FILE" },
	{ "port", 'p', 0, G_OPTION_ARG_INT, &port_option, "The port, instead of that in the configuration", "PORT" },
	{ "room", 'r', 0, G_OPTION_ARG_STRING, &room, "ticket: the name of the match", "NAME" },
	{ "member", 'm', 0, G_OPTION_ARG_INT, &member, "ticket: the number of the player", "NUMBER" },
	{ "role", 0, 0, G_OPTION_ARG_STRING, &role_name, "ticket: player (at first), host or viewer", "ROLE" },
	{ "minutes", 0, 0, G_OPTION_ARG_INT, &minutes, "ticket: how long it is valid (60)", "MINUTES" },
	{ "license", 0, 0, G_OPTION_ARG_NONE, &show_license, "Show the license", NULL },
	{ "version", 0, 0, G_OPTION_ARG_NONE, &show_version, "Show the version", NULL },
	{ NULL }
};

typedef struct
{
	gchar      *address;
	guint       port;
	gchar      *secret_file;
	guint       report_interval;
	GHashTable *numbers;       /* property of LrgRelayServer -> number */
} Config;

typedef struct
{
	GMainLoop      *loop;
	LrgRelayServer *relay;
	gboolean        busy;      /* the step interval is short */
	guint           step_id;
	guint64         last[5];   /* counters at the last report */
} Service;

/* ==========================================================================
 * Configuration
 * ========================================================================== */

static void
config_clear (Config *config)
{
	g_clear_pointer (&config->address, g_free);
	g_clear_pointer (&config->secret_file, g_free);
	g_clear_pointer (&config->numbers, g_hash_table_unref);
}

/* A whole number between two others, or an error that says so */
static gboolean
read_number (YamlNode     *node,
             const gchar  *key,
             guint64       least,
             guint64       most,
             guint        *out,
             GError      **error)
{
	const gchar *text = yaml_node_get_node_type (node) == YAML_NODE_SCALAR ? yaml_node_get_scalar (node) : NULL;
	guint64      value = 0;

	if (text == NULL || !g_ascii_string_to_unsigned (text, 10, least, most, &value, NULL))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		             "%s: a whole number from %" G_GUINT64_FORMAT " to %" G_GUINT64_FORMAT " is needed", key, least, most);
		return FALSE;
	}
	*out = (guint) value;
	return TRUE;
}

static gboolean
read_config (Config       *config,
             const gchar  *path,
             GError      **error)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	g_autoptr(GTypeClass) klass = g_type_class_ref (LRG_TYPE_RELAY_SERVER);
	YamlNode               *root;
	YamlMapping            *mapping;
	guint                   i;

	config->address = g_strdup ("::");
	config->port = DEFAULT_PORT;
	config->report_interval = 300;
	config->numbers = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	if (path == NULL)
		return TRUE;
	if (!yaml_parser_load_from_file (parser, path, error))
	{
		g_prefix_error (error, "%s: ", path);
		return FALSE;
	}
	root = yaml_parser_get_root (parser);
	if (root == NULL || yaml_node_get_node_type (root) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type (root) != YAML_NODE_MAPPING)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "%s: keys and values are needed", path);
		return FALSE;
	}
	mapping = yaml_node_get_mapping (root);
	for (i = 0; i < yaml_mapping_get_size (mapping); i++)
	{
		const gchar *key = yaml_mapping_get_key (mapping, i);
		YamlNode    *value = yaml_mapping_get_value (mapping, i);
		GParamSpec  *spec = g_object_class_find_property (G_OBJECT_CLASS (klass), key);
		gboolean     is_text = strcmp (key, "address") == 0 || strcmp (key, "secret-file") == 0;
		guint        number = 0;

		if (is_text)
		{
			const gchar *text = yaml_node_get_node_type (value) == YAML_NODE_SCALAR ? yaml_node_get_string (value) : NULL;
			gchar      **target = key[0] == 'a' ? &config->address : &config->secret_file;

			if (text == NULL)
			{
				g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "%s: %s: a text is needed", path, key);
				return FALSE;
			}
			g_free (*target);
			*target = g_strdup (text);
			continue;
		}
		if (strcmp (key, "port") == 0)
		{
			if (!read_number (value, key, 0, 65535, &config->port, error))
				goto bad;
			continue;
		}
		if (strcmp (key, "report-interval") == 0)
		{
			if (!read_number (value, key, 0, 86400, &config->report_interval, error))
				goto bad;
			continue;
		}
		if (spec == NULL)
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "%s: there is no key '%s'", path, key);
			return FALSE;
		}
		if (!read_number (value, key, G_PARAM_SPEC_UINT (spec)->minimum, G_PARAM_SPEC_UINT (spec)->maximum, &number, error))
			goto bad;
		g_hash_table_insert (config->numbers, g_strdup (key), GUINT_TO_POINTER (number));
	}
	return TRUE;
bad:
	g_prefix_error (error, "%s: ", path);
	return FALSE;
}

/* One a line; empty lines and those with # do not count */
static GPtrArray *
read_secrets (const gchar  *path,
              GError      **error)
{
	g_autoptr(GPtrArray) secrets = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	g_autofree gchar    *text = NULL;
	g_auto(GStrv)        lines = NULL;
	gsize                size = 0;
	guint                i;

	if (path == NULL)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
		                     "No secret: name a secret-file in the configuration, or use --secret-file");
		return NULL;
	}
	if (!g_file_get_contents (path, &text, &size, error))
		return NULL;
	lines = g_strsplit (text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
	{
		const gchar *line = g_strstrip (lines[i]);

		if (line[0] == '\0' || line[0] == '#')
			continue;
		if (strlen (line) < 16)
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
			             "%s:%u: a secret has 16 characters or more; 'lrgrelay secret' makes one", path, i + 1);
			return NULL;
		}
		g_ptr_array_add (secrets, g_bytes_new (line, strlen (line)));
	}
	if (secrets->len == 0)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "%s: there is no secret in it", path);
		return NULL;
	}
	return g_steal_pointer (&secrets);
}

static void
apply (LrgRelayServer *relay,
       Config         *config)
{
	GHashTableIter iter;
	gpointer       key;
	gpointer       value;

	g_hash_table_iter_init (&iter, config->numbers);
	while (g_hash_table_iter_next (&iter, &key, &value))
		g_object_set (relay, key, GPOINTER_TO_UINT (value), NULL);
}

/* ==========================================================================
 * Serving
 * ========================================================================== */

static gboolean on_step (gpointer data);

/* Often while somebody is there; else only to be sure */
static void
set_pace (Service *service)
{
	gboolean busy = lrg_relay_server_get_n_members (service->relay) > 0;

	if (service->step_id != 0 && busy == service->busy)
		return;
	if (service->step_id != 0)
		g_source_remove (service->step_id);
	service->busy = busy;
	service->step_id = g_timeout_add (busy ? STEP_INTERVAL : 1000, on_step, service);
}

static void
step (Service *service)
{
	lrg_relay_server_step (service->relay, g_get_monotonic_time () / 1000, g_get_real_time () / G_USEC_PER_SEC);
}

static gboolean
on_step (gpointer data)
{
	Service *service = data;

	step (service);
	if ((lrg_relay_server_get_n_members (service->relay) > 0) == service->busy)
		return G_SOURCE_CONTINUE;
	service->step_id = 0;
	set_pace (service);
	return G_SOURCE_REMOVE;
}

static gboolean
on_socket (GSocket      *socket,
           GIOCondition  condition,
           gpointer      data)
{
	step (data);
	set_pace (data);
	return G_SOURCE_CONTINUE;
}

/* Numbers only: who plays with whom is nobody's business */
static gboolean
on_report (gpointer data)
{
	Service *service = data;
	guint64  now[5] = { 0 };
	guint    i;

	lrg_relay_server_get_counters (service->relay, &now[0], &now[1], &now[2], &now[3], &now[4]);
	g_print ("rooms %u, members %u, carried %" G_GUINT64_FORMAT ", copied %" G_GUINT64_FORMAT
	         ", repaired %" G_GUINT64_FORMAT ", refused %" G_GUINT64_FORMAT ", dropped %" G_GUINT64_FORMAT "\n",
	         lrg_relay_server_get_n_rooms (service->relay), lrg_relay_server_get_n_members (service->relay),
	         now[0] - service->last[0], now[1] - service->last[1], now[2] - service->last[2],
	         now[3] - service->last[3], now[4] - service->last[4]);
	for (i = 0; i < G_N_ELEMENTS (now); i++)
		service->last[i] = now[i];
	return G_SOURCE_CONTINUE;
}

#ifdef G_OS_UNIX
static gboolean
on_quit (gpointer data)
{
	g_main_loop_quit (((Service *) data)->loop);
	return G_SOURCE_CONTINUE;
}
#endif

static LrgRelayServer *
open_relay (Config        *config,
            LrgUdpSocket **socket,
            GError       **error)
{
	g_autoptr(GPtrArray)      secrets = read_secrets (config->secret_file, error);
	g_autoptr(LrgRelayServer) relay = NULL;
	guint                     i;

	if (secrets == NULL)
		return NULL;
	*socket = lrg_udp_socket_new (config->address, (guint16) config->port, error);
	if (*socket == NULL)
		return NULL;
	/* a burst of all matches together must fit in */
	lrg_udp_socket_set_buffer_size (*socket, 4 * 1024 * 1024);
	relay = lrg_relay_server_new (LRG_DATAGRAM_SOCKET (*socket), g_ptr_array_index (secrets, 0), error);
	for (i = 1; relay != NULL && i < secrets->len; i++)
		if (!lrg_relay_server_add_secret (relay, g_ptr_array_index (secrets, i), error))
			return NULL;
	if (relay != NULL)
		apply (relay, config);
	return g_steal_pointer (&relay);
}

static int
do_serve (Config *config)
{
	g_autoptr(LrgUdpSocket) socket = NULL;
	g_autoptr(GSource)      source = NULL;
	g_autoptr(GError)       error = NULL;
	Service                 service = { NULL, NULL, FALSE, 0, { 0, 0, 0, 0, 0 } };

	service.relay = open_relay (config, &socket, &error);
	if (service.relay == NULL)
	{
		g_printerr ("lrgrelay: %s\n", error->message);
		return 1;
	}
	service.loop = g_main_loop_new (NULL, FALSE);
	source = g_socket_create_source (lrg_udp_socket_get_socket (socket), G_IO_IN, NULL);
	g_source_set_callback (source, G_SOURCE_FUNC (on_socket), &service, NULL);
	g_source_attach (source, NULL);
	set_pace (&service);
	if (config->report_interval > 0)
		g_timeout_add_seconds (config->report_interval, on_report, &service);
#ifdef G_OS_UNIX
	g_unix_signal_add (SIGTERM, on_quit, &service);
	g_unix_signal_add (SIGINT, on_quit, &service);
#endif
	g_print ("lrgrelay %s: serving at %s, port %u\n", LRG_VERSION_STRING, config->address,
	         (guint) g_inet_socket_address_get_port (lrg_datagram_socket_get_local_address (LRG_DATAGRAM_SOCKET (socket))));
	g_main_loop_run (service.loop);
	on_report (&service);
	g_print ("lrgrelay: ended\n");
	g_source_destroy (source);
	g_object_unref (service.relay);
	g_main_loop_unref (service.loop);
	return 0;
}

/* ==========================================================================
 * The other commands
 * ========================================================================== */

static int
do_check (Config *config)
{
	static const gchar *const numbers[] = {
		"max-rooms", "max-players", "max-viewers", "bytes-per-second", "viewer-bytes-per-second",
		"stream-cache", "max-ticket-time",
	};
	g_autoptr(GPtrArray)      secrets = NULL;
	g_autoptr(LrgRelayServer) relay = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     i;

	secrets = read_secrets (config->secret_file, &error);
	if (secrets == NULL)
	{
		g_printerr ("lrgrelay: %s\n", error->message);
		return 1;
	}
	relay = g_object_new (LRG_TYPE_RELAY_SERVER, NULL);
	apply (relay, config);
	g_print ("address: \"%s\"\nport: %u\nsecret-file: %s   # secrets: %u\nreport-interval: %u\n",
	         config->address, config->port, config->secret_file, secrets->len, config->report_interval);
	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
	{
		guint value = 0;

		g_object_get (relay, numbers[i], &value, NULL);
		g_print ("%s: %u\n", numbers[i], value);
	}
	return 0;
}

static int
do_secret (void)
{
	guint8            bytes[32];
	g_autofree gchar *text = NULL;

	if (RAND_bytes (bytes, sizeof bytes) != 1)
	{
		g_printerr ("lrgrelay: no random numbers\n");
		return 1;
	}
	text = g_base64_encode (bytes, sizeof bytes);
	g_print ("%s\n", text);
	return 0;
}

static int
do_ticket (Config *config)
{
	g_autoptr(GPtrArray)      secrets = NULL;
	g_autoptr(LrgRelayTicket) ticket = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	const gchar              *name = role_name != NULL ? role_name : "player";
	LrgRelayRole              role;

	if (strcmp (name, "player") == 0)
		role = LRG_RELAY_ROLE_PLAYER;
	else if (strcmp (name, "host") == 0)
		role = LRG_RELAY_ROLE_PLAYER | LRG_RELAY_ROLE_BROADCAST;
	else if (strcmp (name, "viewer") == 0)
		role = LRG_RELAY_ROLE_VIEWER;
	else
		role = 0;
	if (role == 0 || room == NULL || member < 0 || minutes < 1)
	{
		g_printerr ("lrgrelay: %s\n", role == 0 ? "a role is player, host or viewer" :
		            room == NULL ? "a ticket needs --room" : "--member is 0 or more, --minutes 1 or more");
		return 2;
	}
	secrets = read_secrets (config->secret_file, &error);
	if (secrets != NULL)
		ticket = lrg_relay_ticket_new (g_ptr_array_index (secrets, 0), room, (guint) member, role,
		                               g_get_real_time () / G_USEC_PER_SEC + (gint64) minutes * 60, 0, &error);
	if (ticket == NULL)
	{
		g_printerr ("lrgrelay: %s\n", error->message);
		return 1;
	}
	text = lrg_relay_ticket_to_string (ticket);
	g_print ("%s\n", text);
	return 0;
}

int
main (int    argc,
      char **argv)
{
	g_autoptr(GOptionContext) context = g_option_context_new ("[COMMAND] - where the players of a match meet");
	g_autoptr(GError)         error = NULL;
	Config                    config = { NULL, 0, NULL, 0, NULL };
	const gchar              *what;
	int                       result = 2;

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context, about);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("lrgrelay: %s\n", error->message);
		return 2;
	}
	if (show_license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (show_version)
	{
		g_print ("lrgrelay %s\n", LRG_VERSION_STRING);
		return 0;
	}
	/* a service's lines are read while it runs */
	setvbuf (stdout, NULL, _IOLBF, 0);
	what = argc > 1 ? argv[1] : "serve";
	if (argc > 2 || (strcmp (what, "serve") != 0 && strcmp (what, "check") != 0 && strcmp (what, "secret") != 0 &&
	                 strcmp (what, "ticket") != 0))
	{
		g_autofree gchar *help = g_option_context_get_help (context, TRUE, NULL);

		g_printerr ("%s", help);
		return 2;
	}
	if (strcmp (what, "secret") == 0)
		return do_secret ();
	if (!read_config (&config, config_path, &error))
	{
		g_printerr ("lrgrelay: %s\n", error->message);
		config_clear (&config);
		return 1;
	}
	if (secret_path != NULL)
	{
		g_free (config.secret_file);
		config.secret_file = g_steal_pointer (&secret_path);
	}
	if (port_option >= 0 && port_option <= 65535)
		config.port = (guint) port_option;
	if (what[0] == 's')
		result = do_serve (&config);
	else
		result = what[0] == 'c' ? do_check (&config) : do_ticket (&config);
	config_clear (&config);
	g_free (config_path);
	g_free (room);
	g_free (role_name);
	return result;
}
