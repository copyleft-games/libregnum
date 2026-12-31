/* test-doc-reference.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The pages of the newer modules say what is there: every property of a
 * component stands in its page as =name=, every method of the editor's server
 * in the page of the protocol, every link leads somewhere, and every block
 * headed `#+begin_src yaml :load level` is a level (or the nodes of one) that
 * loads without a warning.
 *
 * What is held to this is listed in the tables below; a module adds its own
 * rows with its first page. Each check is also shown a page with a gap.
 */

#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

/* Components and the page that describes them */
typedef struct
{
	const gchar *component;     /* its name in a level */
	const gchar *page;          /* below docs/ */
} ComponentPage;

static const ComponentPage component_pages[] =
{
	{ "vessel3d", "modules/bond/level.org" },
	{ "pipe3d",   "modules/bond/level.org" },
	{ "hatch3d",  "modules/bond/level.org" },
	{ "electric3d", "modules/electric/components.org" },
	{ "power-source3d", "modules/electric/components.org" },
	{ "battery3d", "modules/electric/components.org" },
	{ "switch3d", "modules/electric/components.org" },
	{ "breaker3d", "modules/electric/components.org" },
	{ "socket3d", "modules/electric/components.org" },
	{ "transformer3d", "modules/electric/components.org" },
	{ "circuit3d", "modules/electric/components.org" },
	{ "wire3d", "modules/electric/components.org" },
	{ "shock3d", "modules/electric/water-and-shock.org" },
	{ "control3d", "modules/electric/control.org" },
	{ "sensor3d", "modules/electric/control.org" },
	{ "appliance3d", "modules/electric/appliances.org" },
	{ "machine3d", "modules/machine/drive-train.org" },
	{ "hydraulics3d", "modules/machine/hydraulics.org" },
	{ "cylinder3d", "modules/machine/hydraulics.org" },
	{ "shaft3d", "modules/machine/drive-train.org" },
	{ "gearbox3d", "modules/machine/drive-train.org" },
	{ "winch3d", "modules/machine/drive-train.org" },
	{ "motor3d", "modules/machine/motors.org" },
	{ "generator3d", "modules/machine/motors.org" },
	{ "motor-vehicle3d", "modules/automotive/component.org" },
	{ "walker3d", "modules/foot/walker.org" },
	{ "drive-surface3d", "modules/automotive/component.org" },
	{ "ground3d", "modules/ground/index.org" },
	{ "ground-patch3d", "modules/ground/index.org" },
	{ "ground-tool3d", "modules/ground/tools.org" },
	{ "track-drive3d", "modules/automotive/tracks.org" },
	{ "gauge3d", "modules/automotive/gauges.org" },
	{ "machine-parts3d", "modules/automotive/models.org" },
	{ "vehicle-sound3d", "modules/automotive/sound.org" },
	{ "car-lamp3d", "modules/automotive/electrics.org" },
	{ "machine-sound3d", "modules/automotive/sound.org" },
	{ "car-glass3d", "modules/automotive/cabin-and-glass.org" },
	{ "tire-marks3d", "modules/automotive/marks.org" },
	{ "tow-line3d", "modules/automotive/towing.org" },
	{ "vehicle-winch3d", "modules/automotive/towing.org" },
	{ "tow-anchor3d", "modules/automotive/towing.org" },
	{ "coupling3d", "modules/automotive/towing.org" },
	{ "drive-line3d", "modules/automotive/ai.org" },
	{ "motor-driver3d", "modules/automotive/ai.org" },
	{ "machine-operator3d", "modules/automotive/ai.org" },
	{ "car-leaks3d", "modules/automotive/brakes.org" },
	{ "brake-glow3d", "modules/automotive/brakes.org" },
	{ "tire-smoke3d", "modules/automotive/marks.org" },
	{ "car-exhaust3d", "modules/automotive/exhaust.org" },
	{ "life3d", "modules/life/creature.org" },
	{ "creature3d", "modules/life/creature.org" },
	{ "place3d", "modules/life/routines.org" },
	{ "region3d", "modules/life/ecology.org" },
	{ "gait3d", "modules/life/bodies.org" },
	{ "door3d", "modules/life/routines.org" },
	{ "air-sound3d", "modules/air/sound.org" }
};

/* Files whose methods ("prefix.word") the protocol's page has to name */
typedef struct
{
	const gchar *source;        /* below src/ */
	const gchar *prefix;
	const gchar *page;          /* below docs/ */
} MethodPage;

static const MethodPage method_pages[] =
{
	{ "editor/lrg-editor-server-air.c", "air", "editor/ipc-protocol.org" },
	{ "editor/lrg-editor-server-life.c", "life", "editor/ipc-protocol.org" },
	{ "editor/ui/lrg-editor-life-panel.c", "life", "editor/ipc-protocol.org" }
};

/* Pages whose links and levels are checked; folders count for all in them */
static const gchar *const checked_pages[] =
{
	"modules/audio/binaural.org", "modules/audio/hrtf-profiles.org", "guides/headphones-and-vr.org", "examples/binaural-demo.org", "examples/crash-dummies.org", "examples/hrtf-fitting.org", "modules/bond", "modules/electric", "modules/machine", "modules/life", "modules/automotive", "modules/ground", "guides/wiring-a-building.org", "guides/power-recipes.org", "examples/power-house.org", "examples/workshop-machines.org", "editor/power.org", "editor/life.org", "editor/ground.org", "modules/net", "modules/replay", "guides/multiplayer.org", "guides/hosting-a-relay.org", "examples/relay-demo.org", "modules/air/multiplayer.org", "epics/living-world.org"
};

static gchar *
in_project (const gchar *first,
            const gchar *second)
{
	return g_build_filename (g_test_get_dir (G_TEST_DIST), "..", first, second, NULL);
}

static gchar *
read_whole (const gchar *path)
{
	g_autoptr(GError) error = NULL;
	gchar            *text = NULL;

	g_file_get_contents (path, &text, NULL, &error);
	g_assert_no_error (error);
	return text;
}

static gint
by_name (gconstpointer a,
         gconstpointer b)
{
	return strcmp (*(const gchar *const *) a, *(const gchar *const *) b);
}

/* The pages of the table, folders opened, in the order of their names */
static GPtrArray *
list_pages (void)
{
	GPtrArray *pages = g_ptr_array_new_with_free_func (g_free);
	guint      i;

	for (i = 0; i < G_N_ELEMENTS (checked_pages); i++)
	{
		g_autofree gchar *path = in_project ("docs", checked_pages[i]);
		g_autoptr(GDir)   dir = NULL;
		const gchar      *name;

		if (!g_file_test (path, G_FILE_TEST_IS_DIR))
		{
			g_assert_true (g_file_test (path, G_FILE_TEST_IS_REGULAR));
			g_ptr_array_add (pages, g_steal_pointer (&path));
			continue;
		}
		dir = g_dir_open (path, 0, NULL);
		g_assert_nonnull (dir);
		while ((name = g_dir_read_name (dir)) != NULL)
			if (g_str_has_suffix (name, ".org"))
				g_ptr_array_add (pages, g_build_filename (path, name, NULL));
	}
	g_ptr_array_sort (pages, by_name);
	return pages;
}

/* ==========================================================================
 * Properties
 * ========================================================================== */

/* Names of the properties a type adds to its parent's that the text does not
 * have as =name=. Read-only ones count too: somebody wants to read them. */
static GPtrArray *
missing_properties (GType        type,
                    const gchar *text)
{
	GPtrArray             *missing = g_ptr_array_new_with_free_func (g_free);
	GObjectClass          *klass = (GObjectClass *) g_type_class_ref (type);
	g_autofree GParamSpec **specs = NULL;
	guint                  n = 0;
	guint                  i;

	specs = g_object_class_list_properties (klass, &n);
	for (i = 0; i < n; i++)
	{
		g_autofree gchar *word = NULL;

		if (specs[i]->owner_type != type)
			continue;
		word = g_strdup_printf ("=%s=", specs[i]->name);
		if (strstr (text, word) == NULL)
			g_ptr_array_add (missing, g_strdup (specs[i]->name));
	}
	g_type_class_unref (klass);
	return missing;
}

static void
test_properties (void)
{
	g_autoptr(LrgRegistry) registry = lrg_registry_new ();
	guint                  bad = 0;
	guint                  i;
	guint                  k;

	lrg_registry_register_builtin (registry);
	for (i = 0; i < G_N_ELEMENTS (component_pages); i++)
	{
		const GType          type = lrg_registry_lookup (registry, component_pages[i].component);
		g_autofree gchar    *path = in_project ("docs", component_pages[i].page);
		g_autofree gchar    *text = read_whole (path);
		g_autofree gchar    *word = g_strdup_printf ("=%s=", component_pages[i].component);
		g_autoptr(GPtrArray) missing = NULL;

		g_assert_cmpuint (type, !=, G_TYPE_INVALID);
		if (strstr (text, word) == NULL)
		{
			g_test_message ("%s does not name %s", component_pages[i].page, component_pages[i].component);
			bad++;
		}
		missing = missing_properties (type, text);
		for (k = 0; k < missing->len; k++)
			g_test_message ("%s does not name =%s= of %s", component_pages[i].page,
			                (const gchar *) g_ptr_array_index (missing, k), component_pages[i].component);
		bad += missing->len;
	}
	g_assert_cmpuint (bad, ==, 0);
}

static void
test_properties_gap (void)
{
	g_autoptr(GPtrArray) all = missing_properties (LRG_TYPE_PIPE_COMPONENT, "");
	g_autoptr(GPtrArray) some = missing_properties (LRG_TYPE_PIPE_COMPONENT, "=pump-flow= and pump-pressure");

	g_assert_cmpuint (all->len, >, 2);
	/* a name that is only mentioned, not marked as one, does not count */
	g_assert_cmpuint (some->len, ==, all->len - 1);
	g_assert_true (g_ptr_array_find_with_equal_func (some, "pump-pressure", g_str_equal, NULL));
}

/* ==========================================================================
 * Methods of the editor's server
 * ========================================================================== */

/* "prefix.word" in quotes in a source that the text does not have */
static GPtrArray *
missing_methods (const gchar *source,
                 const gchar *prefix,
                 const gchar *text)
{
	GPtrArray             *missing = g_ptr_array_new_with_free_func (g_free);
	g_autofree gchar      *pattern = g_strdup_printf ("\\{ \"(%s\\.[a-z._-]+)\", *m_", prefix);
	g_autoptr(GRegex)      regex = g_regex_new (pattern, 0, 0, NULL);
	g_autoptr(GMatchInfo)  match = NULL;

	g_assert_nonnull (regex);
	for (g_regex_match (regex, source, 0, &match); g_match_info_matches (match); g_match_info_next (match, NULL))
	{
		g_autofree gchar *name = g_match_info_fetch (match, 1);

		if (strstr (text, name) == NULL)
			g_ptr_array_add (missing, g_steal_pointer (&name));
	}
	return missing;
}

static void
test_methods (void)
{
	guint bad = 0;
	guint i;
	guint k;

	for (i = 0; i < G_N_ELEMENTS (method_pages); i++)
	{
		g_autofree gchar    *source_path = in_project ("src", method_pages[i].source);
		g_autofree gchar    *page_path = in_project ("docs", method_pages[i].page);
		g_autofree gchar    *source = read_whole (source_path);
		g_autofree gchar    *text = read_whole (page_path);
		g_autoptr(GPtrArray) all = missing_methods (source, method_pages[i].prefix, "");
		g_autoptr(GPtrArray) missing = missing_methods (source, method_pages[i].prefix, text);

		/* a table written in another way would pass without a look */
		g_assert_cmpuint (all->len, >, 0);
		for (k = 0; k < missing->len; k++)
			g_test_message ("%s does not name %s", method_pages[i].page,
			                (const gchar *) g_ptr_array_index (missing, k));
		bad += missing->len;
	}
	g_assert_cmpuint (bad, ==, 0);
}

static void
test_methods_gap (void)
{
	g_autoptr(GPtrArray) missing = missing_methods ("{ \"x.one\", m_one }, { \"x.two\", m_two }", "x", "only =x.two=");

	g_assert_cmpuint (missing->len, ==, 1);
	g_assert_cmpstr (g_ptr_array_index (missing, 0), ==, "x.one");
}

/* ==========================================================================
 * Links
 * ========================================================================== */

/* Whether a page has a CUSTOM_ID, or a heading of that name for "*Heading" */
static gboolean
has_target (const gchar *text,
            const gchar *target)
{
	g_auto(GStrv) lines = g_strsplit (text, "\n", -1);
	guint         i;

	for (i = 0; lines[i] != NULL; i++)
	{
		const gchar *line = g_strstrip (lines[i]);

		if (target[0] == '#' && g_str_has_prefix (line, ":CUSTOM_ID:")
		    && strcmp (g_strstrip (lines[i] + strlen (":CUSTOM_ID:")), target + 1) == 0)
			return TRUE;
		if (target[0] == '*' && line[0] == '*')
		{
			while (*line == '*' || *line == ' ')
				line++;
			if (strcmp (line, target + 1) == 0)
				return TRUE;
		}
	}
	return FALSE;
}

/* Links of a page that lead nowhere: files that are not there, places that a
 * page does not have. Addresses on the network are not visited. */
static GPtrArray *
broken_links (const gchar *path,
              const gchar *text)
{
	GPtrArray            *broken = g_ptr_array_new_with_free_func (g_free);
	g_autofree gchar     *folder = g_path_get_dirname (path);
	g_autoptr(GRegex)     regex = g_regex_new ("\\[\\[(file:[^]]+|[#*][^]]+)\\]", 0, 0, NULL);
	g_autoptr(GMatchInfo) match = NULL;

	for (g_regex_match (regex, text, 0, &match); g_match_info_matches (match); g_match_info_next (match, NULL))
	{
		g_autofree gchar *link = g_match_info_fetch (match, 1);
		g_autofree gchar *file = NULL;
		g_autofree gchar *there = NULL;
		const gchar      *place;

		if (!g_str_has_prefix (link, "file:"))
		{
			if (!has_target (text, link))
				g_ptr_array_add (broken, g_strdup (link));
			continue;
		}
		place = strstr (link, "::");
		file = place != NULL ? g_strndup (link + 5, (gsize) (place - link - 5)) : g_strdup (link + 5);
		there = g_build_filename (folder, file, NULL);
		if (!g_file_test (there, G_FILE_TEST_EXISTS))
			g_ptr_array_add (broken, g_strdup (link));
		else if (place != NULL && (place[2] == '#' || place[2] == '*'))
		{
			g_autofree gchar *other = read_whole (there);

			if (!has_target (other, place + 2))
				g_ptr_array_add (broken, g_strdup (link));
		}
	}
	return broken;
}

static void
test_links (void)
{
	g_autoptr(GPtrArray) pages = list_pages ();
	guint                bad = 0;
	guint                i;
	guint                k;

	for (i = 0; i < pages->len; i++)
	{
		const gchar         *path = (const gchar *) g_ptr_array_index (pages, i);
		g_autofree gchar    *text = read_whole (path);
		g_autoptr(GPtrArray) broken = broken_links (path, text);

		for (k = 0; k < broken->len; k++)
			g_test_message ("%s: [[%s]] leads nowhere", path, (const gchar *) g_ptr_array_index (broken, k));
		bad += broken->len;
	}
	g_assert_cmpuint (bad, ==, 0);
}

static void
test_links_gap (void)
{
	static const gchar   text[] =
		"* Here\n:PROPERTIES:\n:CUSTOM_ID: here\n:END:\n"
		"[[#here][good]] [[*Here][good]] [[file:multiplayer.org][good]] [[https://example.org/x][not asked]]\n"
		"[[#there][bad]] [[file:no-such-page.org][bad]] [[file:multiplayer.org::#no-such-place][bad]]\n";
	g_autofree gchar    *path = in_project ("docs", "guides/multiplayer.org");
	g_autoptr(GPtrArray) broken = broken_links (path, text);

	g_assert_cmpuint (broken->len, ==, 3);
}

/* ==========================================================================
 * Levels
 * ========================================================================== */

/* The blocks headed `yaml :load level`, whole levels as they are, lists of
 * nodes with a level around them */
static GPtrArray *
level_blocks (const gchar *text)
{
	GPtrArray          *blocks = g_ptr_array_new_with_free_func (g_free);
	g_auto(GStrv)       lines = g_strsplit (text, "\n", -1);
	g_autoptr(GString)  block = NULL;
	guint               i;

	for (i = 0; lines[i] != NULL; i++)
	{
		if (block == NULL)
		{
			if (g_str_has_prefix (lines[i], "#+begin_src yaml") && strstr (lines[i], ":load level") != NULL)
			{
				block = g_string_new (NULL);
				if (lines[i + 1] != NULL && lines[i + 1][0] == '-')
					g_string_append (block, "type: level\nname: block\nnodes:\n");
			}
		}
		else if (g_str_has_prefix (lines[i], "#+end_src"))
		{
			g_ptr_array_add (blocks, g_string_free (g_steal_pointer (&block), FALSE));
		}
		else
			g_string_append_printf (block, "%s\n", lines[i]);
	}
	/* a block that nobody closed */
	g_assert_null (block);
	return blocks;
}

/* The names of components of a node and all below it that nobody knows. A level
 * passes over them in silence, for a game may register its own later. */
static void
collect_unknown (LrgNode     *node,
                 LrgRegistry *registry,
                 GString     *unknown)
{
	GPtrArray *components = lrg_node_get_components (node);
	GPtrArray *children = lrg_node_get_children (node);
	guint      i;

	for (i = 0; components != NULL && i < components->len; i++)
	{
		const gchar *name = lrg_component_desc_get_type_name ((LrgComponentDesc *) g_ptr_array_index (components, i));

		if (name == NULL || !lrg_registry_is_registered (registry, name))
			g_string_append_printf (unknown, " %s", name != NULL ? name : "(none)");
	}
	for (i = 0; children != NULL && i < children->len; i++)
		collect_unknown ((LrgNode *) g_ptr_array_index (children, i), registry, unknown);
}

/* Loads a block and lets it live for a few steps. A property that a component
 * does not have warns, and warnings end a test. */
static gboolean
play_level (const gchar  *text,
            GError      **error)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(LrgLevel)   level = NULL;
	g_autoptr(GString)    unknown = g_string_new (NULL);
	g_autofree gchar     *folder = NULL;
	g_autofree gchar     *path = NULL;
	LrgRegistry          *registry = lrg_engine_get_registry (lrg_engine_get_default ());
	guint                 i;

	folder = g_dir_make_tmp ("lrg-doc-XXXXXX", error);
	if (folder == NULL)
		return FALSE;
	path = g_build_filename (folder, "block.rlevel", NULL);
	if (g_file_set_contents (path, text, -1, error))
		level = lrg_level_load_world3d (path, world, error);
	(void) g_unlink (path);
	(void) g_rmdir (folder);
	if (level == NULL)
		return FALSE;
	collect_unknown (lrg_level_get_root (level), registry, unknown);
	if (unknown->len > 0)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "no component is called%s", unknown->str);
		return FALSE;
	}
	for (i = 0; i < 10; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	return TRUE;
}

static void
test_levels (void)
{
	g_autoptr(GPtrArray) pages = list_pages ();
	guint                n = 0;
	guint                i;
	guint                k;

	for (i = 0; i < pages->len; i++)
	{
		const gchar         *path = (const gchar *) g_ptr_array_index (pages, i);
		g_autofree gchar    *text = read_whole (path);
		g_autoptr(GPtrArray) blocks = level_blocks (text);

		for (k = 0; k < blocks->len; k++)
		{
			g_autoptr(GError) error = NULL;

			g_test_message ("%s, level %u", path, k + 1);
			play_level ((const gchar *) g_ptr_array_index (blocks, k), &error);
			g_assert_no_error (error);
			n++;
		}
	}
	/* a marker that is misspelt everywhere would pass without a look */
	g_assert_cmpuint (n, >, 0);
}

static void
test_levels_gap (void)
{
	g_autoptr(GPtrArray) blocks = NULL;
	g_autoptr(GError)    error = NULL;

	blocks = level_blocks ("#+begin_src yaml\n- name: Not asked\n#+end_src\n"
	                       "#+begin_src yaml :load level\n- name: A\n  components:\n"
	                       "    - {type: pipe3d, props: {no-such-thing: 1}}\n#+end_src\n"
	                       "#+begin_src yaml :load level\ntype: level\nnodes: [\n#+end_src\n"
	                       "#+begin_src yaml :load level\n- name: A\n  children:\n    - name: B\n      components:\n"
	                       "        - {type: pipe4d}\n#+end_src\n");
	g_assert_cmpuint (blocks->len, ==, 3);

	/* a property that is not there ends the process */
	if (g_test_subprocess ())
	{
		(void) play_level ((const gchar *) g_ptr_array_index (blocks, 0), NULL);
		return;
	}
	g_test_trap_subprocess (NULL, 60 * G_USEC_PER_SEC, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_failed ();
	g_test_trap_assert_stderr ("*no-such-thing*");

	g_assert_false (play_level ((const gchar *) g_ptr_array_index (blocks, 1), &error));
	g_assert_nonnull (error);
	g_clear_error (&error);

	g_assert_false (play_level ((const gchar *) g_ptr_array_index (blocks, 2), &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
	g_assert_nonnull (strstr (error->message, "pipe4d"));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	/* what levels find their components in */
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_test_add_func ("/doc-reference/properties", test_properties);
	g_test_add_func ("/doc-reference/properties/gap", test_properties_gap);
	g_test_add_func ("/doc-reference/methods", test_methods);
	g_test_add_func ("/doc-reference/methods/gap", test_methods_gap);
	g_test_add_func ("/doc-reference/links", test_links);
	g_test_add_func ("/doc-reference/links/gap", test_links_gap);
	g_test_add_func ("/doc-reference/levels", test_levels);
	g_test_add_func ("/doc-reference/levels/gap", test_levels_gap);
	return g_test_run ();
}
