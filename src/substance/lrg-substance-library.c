/* lrg-substance-library.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSubstanceLibrary: folders, files, and the materials made of them.
 */

#include "config.h"

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "lrg-substance-private.h"
#include "../lrg-log.h"
#include "../lrg-portable-private.h"
#include "../physics/lrg-physics-layers.h"

#define ENDING_MATERIAL   ".material.yaml"
#define ENDING_CLASS      ".material-class.yaml"
#define ENDING_PAIRS      ".material-pairs.yaml"
#define ENDING_PROPERTIES ".material-properties.yaml"

#define MAX_DEPTH    (8u)
#define MAX_VISITED  (100000u)
#define MAX_WATCHED  (512u)
#define SETTLE_MS    (150u)      /* editors write a file in several steps */

typedef struct
{
	gchar             *path;
	LrgSubstancePlace  place;
	guint              order;
	GHashTable        *packed;       /* of a pack: name -> GBytes; nullable */
} Folder;

/* A file, and what was in it when it last made sense. */
typedef struct
{
	SubstanceDoc *doc;           /* nullable */
	gchar        *problem;       /* nullable */
	gint64        time;
	gint64        size;
	guint64       node;
} File;

typedef struct
{
	LrgSubstance *substance;
	SubstanceDoc *read;          /* the document of its file; it may have been changed since */
	gchar        *problem;       /* nullable: why it could not be made anew */
} Loaded;

struct _LrgSubstanceLibrary
{
	GObject              parent_instance;

	GRecMutex            lock;
	GPtrArray           *folders;       /* Folder, in the order of the search */
	guint                n_added;
	gboolean             scanned;
	GHashTable          *found;         /* "oak", "class/wood" -> GPtrArray of paths, best first */
	GPtrArray           *pair_paths;
	GPtrArray           *property_paths;
	GPtrArray           *property_problems;
	GPtrArray           *seen_folders;  /* to be watched */
	GHashTable          *files;         /* path -> File */
	GHashTable          *loaded;        /* name -> Loaded */
	GPtrArray           *guests;        /* GWeakRef: materials that are in no file */
	SubstanceExceptions *exceptions;    /* made when a pair is asked for */
	GPtrArray           *pair_problems;
	GHashTable          *told;          /* problems that were reported already */

	gboolean             watching;
	GMainContext        *context;
	GPtrArray           *monitors;
	GPtrArray           *watched;       /* their folders; "?" before one that is not there */
	GSource             *settle;
};

G_DEFINE_FINAL_TYPE (LrgSubstanceLibrary, lrg_substance_library, G_TYPE_OBJECT)

enum
{
	SIGNAL_CHANGED,
	SIGNAL_PAIRS_CHANGED,
	SIGNAL_PROBLEM,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void watch_again (LrgSubstanceLibrary *self);

GType
lrg_substance_place_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SUBSTANCE_PLACE_ENGINE, "LRG_SUBSTANCE_PLACE_ENGINE", "engine" },
			{ LRG_SUBSTANCE_PLACE_PROJECT, "LRG_SUBSTANCE_PLACE_PROJECT", "project" },
			{ LRG_SUBSTANCE_PLACE_MOD, "LRG_SUBSTANCE_PLACE_MOD", "mod" },
			{ LRG_SUBSTANCE_PLACE_LEVEL, "LRG_SUBSTANCE_PLACE_LEVEL", "level" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSubstancePlace", values));
	}
	return type;
}

static void
free_folder (gpointer data)
{
	Folder *self = data;

	g_free (self->path);
	g_clear_pointer (&self->packed, g_hash_table_unref);
	g_free (self);
}

static void
free_file (gpointer data)
{
	File *self = data;

	_lrg_substance_doc_unref (self->doc);
	g_free (self->problem);
	g_free (self);
}

static void
free_loaded (gpointer data)
{
	Loaded *self = data;

	g_object_unref (self->substance);
	_lrg_substance_doc_unref (self->read);
	g_free (self->problem);
	g_free (self);
}

static void
free_guest (gpointer data)
{
	g_weak_ref_clear (data);
	g_free (data);
}

static void
drop_monitors (LrgSubstanceLibrary *self)
{
	guint i;

	for (i = 0; i < self->monitors->len; i++)
	{
		g_signal_handlers_disconnect_by_data (g_ptr_array_index (self->monitors, i), self);
		g_file_monitor_cancel (g_ptr_array_index (self->monitors, i));
	}
	g_ptr_array_set_size (self->monitors, 0);
	g_ptr_array_set_size (self->watched, 0);
}

static void
stop_watching (LrgSubstanceLibrary *self)
{
	drop_monitors (self);
	if (self->settle != NULL)
	{
		g_source_destroy (self->settle);
		g_clear_pointer (&self->settle, g_source_unref);
	}
}

static void
lrg_substance_library_dispose (GObject *object)
{
	stop_watching (LRG_SUBSTANCE_LIBRARY (object));
	G_OBJECT_CLASS (lrg_substance_library_parent_class)->dispose (object);
}

static void
lrg_substance_library_finalize (GObject *object)
{
	LrgSubstanceLibrary *self = LRG_SUBSTANCE_LIBRARY (object);

	g_ptr_array_unref (self->monitors);
	g_ptr_array_unref (self->watched);
	g_clear_pointer (&self->context, g_main_context_unref);
	g_ptr_array_unref (self->folders);
	g_hash_table_unref (self->found);
	g_ptr_array_unref (self->pair_paths);
	g_ptr_array_unref (self->property_paths);
	g_ptr_array_unref (self->property_problems);
	g_ptr_array_unref (self->seen_folders);
	g_hash_table_unref (self->files);
	g_hash_table_unref (self->loaded);
	g_ptr_array_unref (self->guests);
	g_hash_table_unref (self->told);
	g_ptr_array_unref (self->pair_problems);
	_lrg_substance_exceptions_unref (self->exceptions);
	g_rec_mutex_clear (&self->lock);
	G_OBJECT_CLASS (lrg_substance_library_parent_class)->finalize (object);
}

static void
lrg_substance_library_class_init (LrgSubstanceLibraryClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_substance_library_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_substance_library_finalize;

	/**
	 * LrgSubstanceLibrary::changed:
	 * @self: the library
	 * @substance: which has others values now
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_CHANGED] = g_signal_new ("changed", LRG_TYPE_SUBSTANCE_LIBRARY, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                        G_TYPE_NONE, 1, LRG_TYPE_SUBSTANCE);

	/**
	 * LrgSubstanceLibrary::pairs-changed:
	 * @self: the library
	 *
	 * A file of pairs is another now; ask for pairs again.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_PAIRS_CHANGED] = g_signal_new ("pairs-changed", LRG_TYPE_SUBSTANCE_LIBRARY, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                              G_TYPE_NONE, 0);

	/**
	 * LrgSubstanceLibrary::problem:
	 * @self: the library
	 * @message: what is wrong, where and why
	 *
	 * A file makes no sense.  It is said once, also in the log.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_PROBLEM] = g_signal_new ("problem", LRG_TYPE_SUBSTANCE_LIBRARY, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                        G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lrg_substance_library_init (LrgSubstanceLibrary *self)
{
	g_rec_mutex_init (&self->lock);
	self->folders = g_ptr_array_new_with_free_func (free_folder);
	self->found = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, (GDestroyNotify) g_ptr_array_unref);
	self->pair_paths = g_ptr_array_new_with_free_func (g_free);
	self->property_paths = g_ptr_array_new_with_free_func (g_free);
	self->property_problems = g_ptr_array_new_with_free_func (g_free);
	self->seen_folders = g_ptr_array_new_with_free_func (g_free);
	self->files = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, free_file);
	self->loaded = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, free_loaded);
	self->guests = g_ptr_array_new_with_free_func (free_guest);
	self->pair_problems = g_ptr_array_new_with_free_func (g_free);
	self->told = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	self->monitors = g_ptr_array_new_with_free_func (g_object_unref);
	self->watched = g_ptr_array_new_with_free_func (g_free);
}

LrgSubstanceLibrary *
lrg_substance_library_new (void)
{
	return g_object_new (LRG_TYPE_SUBSTANCE_LIBRARY, NULL);
}

/* ==========================================================================
 * Folders
 * ========================================================================== */

static gint
by_name (gconstpointer a,
         gconstpointer b)
{
	return strcmp (*(const gchar * const *) a, *(const gchar * const *) b);
}

static void
add_found (LrgSubstanceLibrary *self,
           gchar               *key,       /* taken */
           const gchar         *path)
{
	GPtrArray *paths = g_hash_table_lookup (self->found, key);

	if (paths == NULL)
	{
		paths = g_ptr_array_new_with_free_func (g_free);
		g_hash_table_insert (self->found, key, paths);
	}
	else
		g_free (key);
	g_ptr_array_add (paths, g_strdup (path));
}

/* Takes note of @path when its name is that of a file of materials. */
static gboolean
note_file (LrgSubstanceLibrary *self,
           const gchar         *name,
           const gchar         *path)
{
	if (g_str_has_suffix (name, ENDING_MATERIAL))
		add_found (self, g_strndup (name, strlen (name) - strlen (ENDING_MATERIAL)), path);
	else if (g_str_has_suffix (name, ENDING_CLASS))
	{
		g_autofree gchar *plain = g_strndup (name, strlen (name) - strlen (ENDING_CLASS));

		add_found (self, g_strconcat ("class/", plain, NULL), path);
	}
	else if (g_str_has_suffix (name, ENDING_PAIRS))
		g_ptr_array_add (self->pair_paths, g_strdup (path));
	else if (g_str_has_suffix (name, ENDING_PROPERTIES))
		g_ptr_array_add (self->property_paths, g_strdup (path));
	else
		return FALSE;
	return TRUE;
}

static void
scan_folder (LrgSubstanceLibrary *self,
             const gchar         *folder,
             gboolean             deep,
             guint                depth,
             guint               *visited)
{
	g_autoptr(GDir)      dir = g_dir_open (folder, 0, NULL);
	g_autoptr(GPtrArray) names = NULL;
	const gchar         *name;
	guint                i;

	if (dir == NULL)
		return;
	g_ptr_array_add (self->seen_folders, g_strdup (folder));
	names = g_ptr_array_new_with_free_func (g_free);
	while ((name = g_dir_read_name (dir)) != NULL && ++*visited <= MAX_VISITED)
		if (*name != '.')
			g_ptr_array_add (names, g_strdup (name));
	/* the same order on every machine */
	g_ptr_array_sort (names, by_name);
	for (i = 0; i < names->len; i++)
	{
		g_autofree gchar *path = NULL;

		name = g_ptr_array_index (names, i);
		path = g_build_filename (folder, name, NULL);
		if (!note_file (self, name, path) && deep && depth < MAX_DEPTH && strchr (name, '.') == NULL && !g_file_test (path, G_FILE_TEST_IS_SYMLINK) &&
		         g_file_test (path, G_FILE_TEST_IS_DIR))
			scan_folder (self, path, TRUE, depth + 1, visited);
	}
}

static void
scan (LrgSubstanceLibrary *self)
{
	guint visited = 0;
	guint i;

	g_hash_table_remove_all (self->found);
	g_ptr_array_set_size (self->pair_paths, 0);
	g_ptr_array_set_size (self->property_paths, 0);
	g_ptr_array_set_size (self->seen_folders, 0);
	for (i = 0; i < self->folders->len; i++)
	{
		const Folder *folder = g_ptr_array_index (self->folders, i);

		if (folder->packed != NULL)
		{
			g_autoptr(GPtrArray) names = g_hash_table_get_keys_as_ptr_array (folder->packed);
			guint                k;

			g_ptr_array_sort (names, by_name);
			for (k = 0; k < names->len; k++)
			{
				g_autofree gchar *path = g_strconcat (folder->path, "/", g_ptr_array_index (names, k), NULL);
				g_autofree gchar *base = g_path_get_basename (path);

				note_file (self, base, path);
			}
			continue;
		}
		scan_folder (self, folder->path, folder->place != LRG_SUBSTANCE_PLACE_LEVEL, 0, &visited);
	}
	if (visited > MAX_VISITED)
		lrg_warning (LRG_LOG_DOMAIN_CORE, "Materials: more than %u files in the folders of the library; the rest is left out", MAX_VISITED);
	self->scanned = TRUE;
}

static File * file_of (LrgSubstanceLibrary *self,
                       const gchar         *name,
                       const gchar         *path,
                       gboolean             again,
                       gboolean            *out_changed);

/* Tells the registry what files say of properties, before a material is read: of two
 * that say something of the same name the first in the search counts. */
static void
declare_properties (LrgSubstanceLibrary *self,
                    gboolean             again)
{
	g_autoptr(GHashTable) done = g_hash_table_new (g_str_hash, g_str_equal);
	guint                 i;
	guint                 k;

	g_ptr_array_set_size (self->property_problems, 0);
	for (i = 0; i < self->property_paths->len; i++)
	{
		const gchar *path = g_ptr_array_index (self->property_paths, i);
		const File  *file = file_of (self, "properties", path, again, NULL);

		if (file->problem != NULL)
			g_ptr_array_add (self->property_problems, g_strdup (file->problem));
		for (k = 0; file->doc != NULL && k < file->doc->properties->len; k++)
		{
			const SubstancePropertyDoc *doc = g_ptr_array_index (file->doc->properties, k);
			g_autoptr(GError)           error = NULL;

			if (g_hash_table_add (done, doc->property->name) && _lrg_substance_property_declare_of_file (doc->property, &error) == 0)
				g_ptr_array_add (self->property_problems, g_strdup_printf ("%s:%u: %s", path, doc->line, error->message));
		}
	}
}

static void
ensure_scanned (LrgSubstanceLibrary *self)
{
	if (self->scanned)
		return;
	scan (self);
	declare_properties (self, FALSE);
}

static gint
by_place (gconstpointer a,
          gconstpointer b)
{
	const Folder *p = *(const Folder * const *) a;
	const Folder *q = *(const Folder * const *) b;

	if (p->place != q->place)
		return p->place > q->place ? -1 : 1;
	return p->order > q->order ? -1 : p->order < q->order;
}

static gboolean
drop_folder (LrgSubstanceLibrary *self,
             const gchar         *path)
{
	guint i;

	for (i = 0; i < self->folders->len; i++)
		if (strcmp (((Folder *) g_ptr_array_index (self->folders, i))->path, path) == 0)
		{
			g_ptr_array_remove_index (self->folders, i);
			return TRUE;
		}
	return FALSE;
}

/* The folders are others now. */
static void
folders_changed (LrgSubstanceLibrary *self)
{
	gboolean used;

	_lrg_substance_note_change ();
	g_rec_mutex_lock (&self->lock);
	self->scanned = FALSE;
	used = g_hash_table_size (self->loaded) > 0 || self->guests->len > 0 || self->exceptions != NULL || self->watching;
	g_rec_mutex_unlock (&self->lock);
	if (used)
		lrg_substance_library_refresh (self);
}

/* Takes @path and @packed. */
static void
add_place (LrgSubstanceLibrary *self,
           gchar               *path,
           GHashTable          *packed,
           LrgSubstancePlace    place)
{
	Folder *new_one = g_new0 (Folder, 1);

	new_one->path = path;
	new_one->packed = packed;
	new_one->place = place;
	g_rec_mutex_lock (&self->lock);
	new_one->order = ++self->n_added;
	drop_folder (self, new_one->path);
	g_ptr_array_add (self->folders, new_one);
	g_ptr_array_sort (self->folders, by_place);
	g_rec_mutex_unlock (&self->lock);
	folders_changed (self);
}

void
lrg_substance_library_add_folder (LrgSubstanceLibrary *self,
                                  const gchar         *folder,
                                  LrgSubstancePlace    place)
{
	g_return_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self) && folder != NULL && *folder != '\0');
	add_place (self, g_canonicalize_filename (folder, NULL), NULL, place);
}

/* "/games/pack.rres" as a folder; @engine: for what the exporter took along */
static gchar *
folder_of_pack (const gchar *filename,
                gboolean     engine)
{
	g_autofree gchar *path = g_canonicalize_filename (filename, NULL);

	return g_strconcat (path, engine ? "!engine" : "!", NULL);
}

guint
lrg_substance_library_add_pack (LrgSubstanceLibrary *self,
                                LrgAssetPack        *pack,
                                LrgSubstancePlace    place)
{
	/* as in the folder of a project, and at the root for a pack of nothing else */
	static const gchar *const inside[] = { "materials/", "assets/materials/" };
	GHashTable               *own;
	GHashTable               *engine;
	GList                    *names;
	GList                    *l;
	const guint               prefix = (guint) strlen (SUBSTANCE_PACK_PREFIX);
	guint                     n;
	guint                     i;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self) && LRG_IS_ASSET_PACK (pack), 0);
	own = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, (GDestroyNotify) g_bytes_unref);
	engine = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, (GDestroyNotify) g_bytes_unref);
	names = lrg_asset_pack_list_resources (pack);
	for (l = names; l != NULL; l = l->next)
	{
		const gchar       *name = l->data;
		const gboolean     of_engine = g_str_has_prefix (name, SUBSTANCE_PACK_PREFIX);
		gboolean           here = of_engine || strchr (name, '/') == NULL;
		g_autoptr(GError)  error = NULL;
		guint8            *data;
		gsize              size = 0;

		if (!_lrg_substance_is_file_name (name))
			continue;
		for (i = 0; i < G_N_ELEMENTS (inside); i++)
			here = here || g_str_has_prefix (name, inside[i]);
		if (!here)
			continue;
		data = lrg_asset_pack_load_raw (pack, name, &size, &error);
		if (data == NULL)
		{
			lrg_message (LRG_LOG_DOMAIN_CORE, "Materials: %s!/%s: %s", lrg_asset_pack_get_filename (pack), name, error->message);
			continue;
		}
		g_hash_table_replace (of_engine ? engine : own, g_strdup (of_engine ? name + prefix : name), g_bytes_new_take (data, size));
	}
	g_list_free_full (names, g_free);
	n = g_hash_table_size (own) + g_hash_table_size (engine);
	if (g_hash_table_size (engine) > 0)
		add_place (self, folder_of_pack (lrg_asset_pack_get_filename (pack), TRUE), engine, LRG_SUBSTANCE_PLACE_ENGINE);
	else
		g_hash_table_unref (engine);
	if (g_hash_table_size (own) > 0)
		add_place (self, folder_of_pack (lrg_asset_pack_get_filename (pack), FALSE), own, place);
	else
		g_hash_table_unref (own);
	return n;
}

void
lrg_substance_library_remove_pack (LrgSubstanceLibrary *self,
                                   const gchar         *filename)
{
	guint gone = 0;
	guint i;

	g_return_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self) && filename != NULL);
	for (i = 0; i < 2; i++)
	{
		g_autofree gchar *path = folder_of_pack (filename, i == 1);

		g_rec_mutex_lock (&self->lock);
		gone += drop_folder (self, path) ? 1 : 0;
		g_rec_mutex_unlock (&self->lock);
	}
	if (gone > 0)
		folders_changed (self);
}

gboolean
_lrg_substance_is_file_name (const gchar *name)
{
	return g_str_has_suffix (name, ENDING_MATERIAL) || g_str_has_suffix (name, ENDING_CLASS) || g_str_has_suffix (name, ENDING_PAIRS) ||
	       g_str_has_suffix (name, ENDING_PROPERTIES);
}

void
lrg_substance_library_remove_folder (LrgSubstanceLibrary *self,
                                     const gchar         *folder)
{
	g_autofree gchar *path = NULL;
	gboolean          gone;

	g_return_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self) && folder != NULL);
	path = g_canonicalize_filename (folder, NULL);
	g_rec_mutex_lock (&self->lock);
	gone = drop_folder (self, path);
	g_rec_mutex_unlock (&self->lock);
	if (gone)
		folders_changed (self);
}

gchar **
lrg_substance_library_get_folders (LrgSubstanceLibrary *self)
{
	g_autoptr(GStrvBuilder) builder = NULL;
	guint                   i;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self), NULL);
	builder = g_strv_builder_new ();
	g_rec_mutex_lock (&self->lock);
	for (i = 0; i < self->folders->len; i++)
		g_strv_builder_add (builder, ((Folder *) g_ptr_array_index (self->folders, i))->path);
	g_rec_mutex_unlock (&self->lock);
	return g_strv_builder_end (builder);
}

gchar **
_lrg_substance_library_list_searched (LrgSubstanceLibrary *self)
{
	g_autoptr(GStrvBuilder) builder = g_strv_builder_new ();
	guint                   i;

	g_rec_mutex_lock (&self->lock);
	ensure_scanned (self);
	for (i = 0; i < self->seen_folders->len; i++)
		g_strv_builder_add (builder, g_ptr_array_index (self->seen_folders, i));
	g_rec_mutex_unlock (&self->lock);
	return g_strv_builder_end (builder);
}

gboolean
_lrg_substance_library_is_foreign (LrgSubstanceLibrary *self,
                                   const gchar         *path)
{
	gboolean foreign = FALSE;
	guint    i;

	if (strstr (path, "!/") != NULL)
		return TRUE;
	g_rec_mutex_lock (&self->lock);
	for (i = 0; i < self->folders->len; i++)
	{
		const Folder *folder = g_ptr_array_index (self->folders, i);
		const gsize   n = strlen (folder->path);

		if (strncmp (folder->path, path, n) != 0 || path[n] != G_DIR_SEPARATOR)
			continue;
		foreign = folder->place == LRG_SUBSTANCE_PLACE_ENGINE;
		/* a project may lie in a folder of the engine's, and the other way round */
		if (!foreign)
			break;
	}
	g_rec_mutex_unlock (&self->lock);
	return foreign;
}

/* ==========================================================================
 * Files
 * ========================================================================== */

/* A rule that asks for something nobody has is never used. */
static void
hint_rule (const SubstanceDoc   *doc,
           const SubstanceEntry *entry)
{
	g_autoptr(SubstanceRule)  rule = _lrg_substance_rule_new (entry->rule, NULL);
	const guint              *inputs;
	guint                     n = 0;
	guint                     i;
	guint                     k;

	inputs = rule != NULL ? _lrg_substance_rule_get_inputs (rule, &n) : NULL;
	for (i = 0; i < n; i++)
	{
		const LrgSubstanceProperty *p = lrg_substance_property_get (inputs[i]);
		const gchar                *meant;

		if (p == NULL || p->declared)
			continue;
		for (k = 0; k < doc->entries->len; k++)
			if (strcmp (((SubstanceEntry *) g_ptr_array_index (doc->entries, k))->name, p->name) == 0)
				break;
		if (k < doc->entries->len)
			continue;
		meant = lrg_substance_property_suggest (p->name);
		lrg_message (LRG_LOG_DOMAIN_CORE, "%s:%u: %s: its rule asks for \"%s\", which this file does not say%s%s%s; without it the rule is not used",
		             doc->path, entry->line, entry->name, p->name, meant != NULL ? "; did you mean \"" : "", meant != NULL ? meant : "",
		             meant != NULL ? "\"?" : "");
	}
}

/* What people will want to know though nothing is refused. */
static void
hint (const SubstanceDoc *doc)
{
	guint i;

	for (i = 0; i < doc->entries->len; i++)
	{
		const SubstanceEntry       *entry = g_ptr_array_index (doc->entries, i);
		const guint                 property = lrg_substance_property_find (entry->name);
		const LrgSubstanceProperty *p = property != 0 ? lrg_substance_property_get (property) : NULL;
		gdouble                     v;

		if (p == NULL || !p->declared)
		{
			const gchar *meant = lrg_substance_property_suggest (entry->name);

			if (meant != NULL)
				lrg_message (LRG_LOG_DOMAIN_CORE, "%s:%u: nobody knows \"%s\"; it is kept, but did you mean \"%s\"?", doc->path, entry->line,
				             entry->name, meant);
			continue;
		}
		if (entry->rule != NULL)
			hint_rule (doc, entry);
		if (p->kind != LRG_SUBSTANCE_KIND_NUMBER || entry->value == NULL || !lrg_substance_parse_number (entry->value, p->unit, &v, NULL))
			continue;
		/* what is impossible is refused, and that says enough */
		if ((v < p->usual_minimum || v > p->usual_maximum) && v >= p->minimum && v <= p->maximum)
		{
			g_autofree gchar *least = lrg_substance_format_number (p->usual_minimum, p->unit);
			g_autofree gchar *most = lrg_substance_format_number (p->usual_maximum, p->unit);
			const gboolean    bare = entry->value[strspn (entry->value, "+-.0123456789eE ")] == '\0' && strcmp (p->unit, "1") != 0;

			lrg_message (LRG_LOG_DOMAIN_CORE, "%s:%u: %s: %s is taken, but unusual: most have %s to %s%s%s", doc->path, entry->line, entry->name,
			             entry->value, least, most, bare ? "; without a unit it is " : "", bare ? p->unit : "");
		}
	}
}

/* What @path is in a pack, NULL for a file on its own. */
static GBytes *
find_packed (LrgSubstanceLibrary *self,
             const gchar         *path)
{
	guint i;

	for (i = 0; i < self->folders->len; i++)
	{
		const Folder *folder = g_ptr_array_index (self->folders, i);
		const gsize   n = strlen (folder->path);

		if (folder->packed != NULL && strncmp (path, folder->path, n) == 0 && path[n] == '/')
			return g_hash_table_lookup (folder->packed, path + n + 1);
	}
	return NULL;
}

/* The file, read when it is not or is another now (@again).  @out_changed is
 * only ever set. */
static File *
file_of (LrgSubstanceLibrary *self,
         const gchar         *name,
         const gchar         *path,
         gboolean             again,
         gboolean            *out_changed)
{
	File         *file = g_hash_table_lookup (self->files, path);
	GStatBuf      now;
	SubstanceDoc *doc;
	GError       *error = NULL;
	gint64        when = 0;
	GBytes       *packed;

	if (file != NULL && !again)
		return file;
	packed = find_packed (self, path);
	if (packed != NULL)
	{
		/* its bytes are kept, so another pack of that name has others */
		memset (&now, 0, sizeof now);
		now.st_size = (gssize) g_bytes_get_size (packed);
		when = (gint64) g_bytes_hash (packed);
	}
	else if (g_stat (path, &now) != 0)
		memset (&now, 0, sizeof now);
	if (packed == NULL)
#ifdef __linux__
		when = (gint64) now.st_mtim.tv_sec * G_GINT64_CONSTANT (1000000000) + now.st_mtim.tv_nsec;
#else
	{
		/* stat() has whole seconds here, and two of them can be saved in one */
		g_autoptr(GFile)     asked = g_file_new_for_path (path);
		g_autoptr(GFileInfo) info = g_file_query_info (asked, G_FILE_ATTRIBUTE_TIME_MODIFIED "," G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC,
		                                               G_FILE_QUERY_INFO_NONE, NULL, NULL);

		if (info != NULL)
			when = (gint64) g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED) * G_USEC_PER_SEC +
			       (gint64) g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC);
	}
#endif
	if (file != NULL && file->time == when && file->size == (gint64) now.st_size && file->node == (guint64) now.st_ino)
		return file;
	if (file == NULL)
	{
		file = g_new0 (File, 1);
		g_hash_table_insert (self->files, g_strdup (path), file);
	}
	file->time = when;
	file->size = (gint64) now.st_size;
	file->node = (guint64) now.st_ino;
	g_clear_pointer (&file->problem, g_free);
	doc = packed != NULL ? _lrg_substance_doc_new_from_data (name, path, g_bytes_get_data (packed, NULL), g_bytes_get_size (packed), &error)
	                     : _lrg_substance_doc_new_from_file (name, path, &error);
	if (doc == NULL)
	{
		/* what it said when it last made sense goes on */
		file->problem = g_strdup (error->message);
		g_clear_error (&error);
		return file;
	}
	hint (doc);
	_lrg_substance_doc_unref (file->doc);
	file->doc = doc;
	if (out_changed != NULL)
		*out_changed = TRUE;
	return file;
}

/* The document of @key ("oak", "class/wood") that comes after @below in the
 * search, or the first. */
static SubstanceDoc *
doc_of (LrgSubstanceLibrary  *self,
        const gchar          *key,
        const gchar          *below,
        GError              **error)
{
	GPtrArray   *paths = g_hash_table_lookup (self->found, key);
	const gchar *name = g_str_has_prefix (key, "class/") ? key + 6 : key;
	File        *file;
	guint        i = 0;

	if (below != NULL && paths != NULL)
	{
		while (i < paths->len && strcmp (g_ptr_array_index (paths, i), below) != 0)
			i++;
		/* a file that is gone was the first */
		i = i < paths->len ? i + 1 : 0;
	}
	if (paths == NULL || i >= paths->len)
		return NULL;
	file = file_of (self, name, g_ptr_array_index (paths, i), FALSE, NULL);
	if (file->doc == NULL)
		g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, file->problem);
	else if ((strcmp (file->doc->type, "material-class") == 0) != (name != key))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s: its name says something else than \"type: %s\"",
		             (const gchar *) g_ptr_array_index (paths, i), file->doc->type);
		return NULL;
	}
	return file->doc;
}

/* The name most like @name, for those who mistyped it. */
static const gchar *
nearest (LrgSubstanceLibrary *self,
         const gchar         *name,
         gboolean             classes)
{
	GHashTableIter  iter;
	gpointer        key;
	const gchar    *best = NULL;
	guint           least = 3;

	g_hash_table_iter_init (&iter, self->found);
	while (g_hash_table_iter_next (&iter, &key, NULL))
	{
		const gchar *other = key;
		guint        d;

		if (g_str_has_prefix (other, "class/") != classes)
			continue;
		if (classes)
			other += 6;
		d = _lrg_substance_distance (name, other);
		if (d < least || (d == least && best != NULL && strcmp (other, best) < 0))
		{
			least = d;
			best = other;
		}
	}
	return best;
}

/* @first and all it is based on, into @out. */
static gboolean
follow (LrgSubstanceLibrary  *self,
        SubstanceDoc         *first,
        gboolean              classes,
        GPtrArray            *out,
        GError              **error)
{
	SubstanceDoc *doc = first;
	guint         i;

	for (;;)
	{
		const gchar      *where = doc->path != NULL ? doc->path : doc->name;
		const gchar      *below = NULL;
		g_autofree gchar *key = NULL;
		GError           *local = NULL;
		SubstanceDoc     *next;

		g_ptr_array_add (out, _lrg_substance_doc_ref (doc));
		if (doc->based_on == NULL)
			return TRUE;
		if (out->len == SUBSTANCE_MAX_BASES)
		{
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_CIRCLE, "%s: based-on goes over more than %u materials",
			             first->path != NULL ? first->path : first->name, SUBSTANCE_MAX_BASES);
			return FALSE;
		}
		/* the oak of a mod may be based on the oak below it */
		if (strcmp (doc->based_on, doc->name) == 0)
			below = doc->path;
		key = classes ? g_strconcat ("class/", doc->based_on, NULL) : g_strdup (doc->based_on);
		next = doc_of (self, key, below, &local);
		if (local != NULL)
		{
			g_prefix_error (&local, "%s: based-on: ", where);
			g_propagate_error (error, local);
			return FALSE;
		}
		if (next == NULL)
		{
			const gchar *meant = nearest (self, doc->based_on, classes);

			if (strcmp (doc->based_on, doc->name) == 0)
				g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_CIRCLE, "%s: based-on: %s is based on itself, and there is no other %s",
				             where, doc->name, doc->name);
			else
				g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "%s: based-on: there is no material \"%s\"%s%s%s", where,
				             doc->based_on, meant != NULL ? "; did you mean \"" : "", meant != NULL ? meant : "", meant != NULL ? "\"?" : "");
			return FALSE;
		}
		for (i = 0; i < out->len; i++)
			if (g_ptr_array_index (out, i) == next)
			{
				g_autoptr(GString) way = g_string_new (NULL);

				for (i = 0; i < out->len; i++)
					g_string_append_printf (way, "%s, ", ((SubstanceDoc *) g_ptr_array_index (out, i))->name);
				g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_CIRCLE, "%s: based-on goes in a circle: %s%s", where, way->str, next->name);
				return FALSE;
			}
		doc = next;
	}
}

SubstanceData *
_lrg_substance_library_build (LrgSubstanceLibrary  *self,
                              SubstanceDoc         *doc,
                              GError              **error)
{
	g_autoptr(GPtrArray) docs = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_substance_doc_unref);
	g_autoptr(GPtrArray) classes = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_substance_doc_unref);
	const gchar         *class_name = NULL;
	GError              *local = NULL;
	SubstanceData       *data;
	guint                i;

	ensure_scanned (self);
	if (!follow (self, doc, FALSE, docs, error))
		return NULL;
	for (i = 0; i < docs->len && class_name == NULL; i++)
		class_name = ((SubstanceDoc *) g_ptr_array_index (docs, i))->class_name;
	if (class_name != NULL)
	{
		g_autofree gchar *key = g_strconcat ("class/", class_name, NULL);
		SubstanceDoc     *first = doc_of (self, key, NULL, &local);

		if (local != NULL)
		{
			g_propagate_error (error, local);
			return NULL;
		}
		if (first != NULL && !follow (self, first, TRUE, classes, error))
			return NULL;
		if (first == NULL)
		{
			g_auto(GStrv)     all = lrg_substance_library_list_classes (self);
			g_autofree gchar *names = g_strjoinv (", ", all);

			if (all != NULL && *all != NULL)
			{
				g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "%s: class: there is no \"%s\"; there are %s; or write %s%s",
				             doc->path != NULL ? doc->path : doc->name, class_name, names, class_name, ENDING_CLASS);
				return NULL;
			}
			/* a game that left the engine's files behind: only what is given counts */
		}
	}
	data = _lrg_substance_data_new (docs, classes, &local);
	if (data == NULL)
		g_propagate_error (error, local);
	return data;
}

/* ==========================================================================
 * Materials
 * ========================================================================== */

static __thread gboolean tells_later;

void
_lrg_substance_library_tell_later (gboolean later)
{
	tells_later = later;
}

typedef struct
{
	LrgSubstanceLibrary *library;
	gchar               *problem;
} Problem;

static void
problem_free (gpointer data)
{
	Problem *self = data;

	g_object_unref (self->library);
	g_free (self->problem);
	g_free (self);
}

static gboolean
on_problem_here (gpointer data)
{
	const Problem *self = data;

	g_signal_emit (self->library, signals[SIGNAL_PROBLEM], 0, self->problem);
	return G_SOURCE_REMOVE;
}

/* Tells of @problem once.  Not with the lock held. */
static void
tell_problem (LrgSubstanceLibrary *self,
              const gchar         *problem)
{
	gboolean news;

	g_rec_mutex_lock (&self->lock);
	news = g_hash_table_add (self->told, g_strdup (problem));
	g_rec_mutex_unlock (&self->lock);
	if (!news)
		return;
	lrg_message (LRG_LOG_DOMAIN_CORE, "Materials: %s", problem);
	if (tells_later)
	{
		Problem *told = g_new0 (Problem, 1);

		told->library = g_object_ref (self);
		told->problem = g_strdup (problem);
		g_idle_add_full (G_PRIORITY_DEFAULT, on_problem_here, told, problem_free);
		return;
	}
	g_signal_emit (self, signals[SIGNAL_PROBLEM], 0, problem);
}

/* Looks into the folders when nobody has yet, and tells what is wrong with files of
 * properties. */
static void
tell_of_properties (LrgSubstanceLibrary *self)
{
	g_autoptr(GPtrArray) news = NULL;
	guint                i;

	g_rec_mutex_lock (&self->lock);
	if (!self->scanned)
	{
		ensure_scanned (self);
		news = g_ptr_array_new_with_free_func (g_free);
		for (i = 0; i < self->property_problems->len; i++)
			g_ptr_array_add (news, g_strdup (g_ptr_array_index (self->property_problems, i)));
	}
	g_rec_mutex_unlock (&self->lock);
	for (i = 0; news != NULL && i < news->len; i++)
		tell_problem (self, g_ptr_array_index (news, i));
}

LrgSubstance *
lrg_substance_library_get (LrgSubstanceLibrary  *self,
                           const gchar          *name,
                           GError              **error)
{
	GError        *local = NULL;
	Loaded        *loaded;
	SubstanceDoc  *doc = NULL;
	SubstanceData *data;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self), NULL);
	g_return_val_if_fail (name != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	tell_of_properties (self);
	g_rec_mutex_lock (&self->lock);
	ensure_scanned (self);
	loaded = g_hash_table_lookup (self->loaded, name);
	if (loaded != NULL && g_hash_table_contains (self->found, name))
	{
		g_rec_mutex_unlock (&self->lock);
		return loaded->substance;
	}
	if (_lrg_substance_name_is_good (name))
		doc = doc_of (self, name, NULL, &local);
	if (doc == NULL && local == NULL)
	{
		const gchar *meant = strlen (name) <= SUBSTANCE_MAX_NAME ? nearest (self, name, FALSE) : NULL;

		g_set_error (&local, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "there is no material \"%.80s\"%s%s%s", name,
		             meant != NULL ? "; did you mean \"" : "", meant != NULL ? meant : "", meant != NULL ? "\"?" : "");
	}
	data = doc != NULL ? _lrg_substance_library_build (self, doc, &local) : NULL;
	if (data != NULL)
	{
		loaded = g_new0 (Loaded, 1);
		loaded->substance = _lrg_substance_new (self, doc, data);
		loaded->read = _lrg_substance_doc_ref (doc);
		g_hash_table_replace (self->loaded, g_strdup (name), loaded);
	}
	g_rec_mutex_unlock (&self->lock);
	if (data != NULL)
		return loaded->substance;
	if (!g_error_matches (local, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND) || doc != NULL)
		tell_problem (self, local->message);
	g_propagate_error (error, local);
	return NULL;
}

LrgSubstance *
lrg_substance_new_from_data (LrgSubstanceLibrary  *library,
                             const gchar          *name,
                             const gchar          *data,
                             gssize                length,
                             GError              **error)
{
	g_autoptr(SubstanceDoc) doc = NULL;
	SubstanceData          *made;
	LrgSubstance           *self;
	GWeakRef               *guest;
	guint                   i;

	g_return_val_if_fail (library == NULL || LRG_IS_SUBSTANCE_LIBRARY (library), NULL);
	g_return_val_if_fail (name != NULL && data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	if (library == NULL)
		library = lrg_substance_library_get_default ();
	doc = _lrg_substance_doc_new_from_data (name, NULL, data, length >= 0 ? (gsize) length : strlen (data), error);
	if (doc == NULL)
		return NULL;
	if (strcmp (doc->type, "material") != 0)
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s: a material begins with \"type: material\"", name);
		return NULL;
	}
	g_rec_mutex_lock (&library->lock);
	made = _lrg_substance_library_build (library, doc, error);
	if (made == NULL)
	{
		g_rec_mutex_unlock (&library->lock);
		return NULL;
	}
	self = _lrg_substance_new (library, doc, made);
	for (i = library->guests->len; i > 0; i--)
	{
		g_autoptr(LrgSubstance) there = g_weak_ref_get (g_ptr_array_index (library->guests, i - 1));

		if (there == NULL)
			g_ptr_array_remove_index_fast (library->guests, i - 1);
	}
	guest = g_new0 (GWeakRef, 1);
	g_weak_ref_init (guest, self);
	g_ptr_array_add (library->guests, guest);
	g_rec_mutex_unlock (&library->lock);
	return self;
}

void
_lrg_substance_library_renew (LrgSubstanceLibrary *self,
                              LrgSubstance        *substance)
{
	g_autoptr(SubstanceDoc) doc = NULL;
	g_autoptr(GError)       error = NULL;
	SubstanceData          *data;

	g_rec_mutex_lock (&self->lock);
	doc = _lrg_substance_ref_doc (substance);
	data = _lrg_substance_library_build (self, doc, &error);
	if (data != NULL)
		_lrg_substance_replace (substance, doc, data, FALSE);
	g_rec_mutex_unlock (&self->lock);
	if (data == NULL)
		tell_problem (self, error->message);
}

static gboolean
set_value (LrgSubstance  *self,
           const gchar   *property,
           const gchar   *value,
           const gchar   *source,
           gboolean       aloud,
           GError       **error)
{
	/* what a file would say goes through the reader of files */
	g_autoptr(LrgSubstanceLibrary) library = NULL;
	g_autoptr(SubstanceDoc)        old = NULL;
	g_autoptr(SubstanceDoc)        doc = NULL;
	SubstanceEntry                *entry = NULL;
	SubstanceEntry                *whole = NULL;
	SubstanceData                 *data;
	gboolean                       differs = FALSE;
	guint                          i;

	library = _lrg_substance_ref_library (self);
	if (library == NULL)
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "%s: its library is gone", lrg_substance_get_name (self));
		return FALSE;
	}
	if (!_lrg_substance_name_is_good (property) || strcmp (property, "class") == 0)
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s: \"%.80s\" is no name of a property that can be set",
		             lrg_substance_get_name (self), property);
		return FALSE;
	}
	if (value != NULL && (!g_utf8_validate (value, -1, NULL) || *value == '\0' || strlen (value) > 4096))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s: %s: this is no value", lrg_substance_get_name (self), property);
		return FALSE;
	}
	/* a value with its curves, as a file has it */
	if (value != NULL && *value == '{' && (whole = _lrg_substance_read_value (property, value, source, error)) == NULL)
		return FALSE;
	g_rec_mutex_lock (&library->lock);
	old = _lrg_substance_ref_doc (self);
	doc = _lrg_substance_doc_copy (old);
	for (i = 0; i < doc->entries->len; i++)
		if (strcmp (((SubstanceEntry *) g_ptr_array_index (doc->entries, i))->name, property) == 0)
			break;
	if (value == NULL)
	{
		if (i < doc->entries->len)
			g_ptr_array_remove_index (doc->entries, i);
	}
	else
	{
		entry = whole;
		if (entry == NULL)
		{
			entry = _lrg_substance_entry_new (property);
			if (*value == '=')
				entry->rule = g_strdup (value + strspn (value, "= "));
			else
				entry->value = g_strdup (value);
			entry->source = source != NULL && *source != '\0' && g_utf8_validate (source, -1, NULL) ? g_strdup (source) : NULL;
			entry->guess = source != NULL && g_ascii_strncasecmp (source, "guess", 5) == 0;
		}
		if (i < doc->entries->len)
		{
			SubstanceEntry *there = g_ptr_array_index (doc->entries, i);
			guint           a;

			/* a number beside curves that are shares of it moves them along */
			for (a = 0; whole == NULL && there->value != NULL && entry->value != NULL && a < SUBSTANCE_AXES; a++)
				entry->points[a] = g_steal_pointer (&there->points[a]);
			_lrg_substance_entry_free (there);
			doc->entries->pdata[i] = entry;
		}
		else
			g_ptr_array_add (doc->entries, entry);
	}
	data = _lrg_substance_library_build (library, doc, error);
	if (data != NULL)
		differs = _lrg_substance_replace (self, doc, data, !aloud);
	g_rec_mutex_unlock (&library->lock);
	if (data == NULL)
		return FALSE;
	if (differs && aloud)
	{
		_lrg_substance_emit_changed (self);
		g_signal_emit (library, signals[SIGNAL_CHANGED], 0, self);
		/* those based on it, when it is in the library, stay with its file */
	}
	return TRUE;
}

gboolean
lrg_substance_set (LrgSubstance  *self,
                   const gchar   *property,
                   const gchar   *value,
                   const gchar   *source,
                   GError       **error)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE (self) && property != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	return set_value (self, property, value, source, TRUE, error);
}

LrgSubstance *
_lrg_substance_new_with (LrgSubstance *substance,
                         const gchar  *property,
                         const gchar  *value)
{
	g_autofree gchar               *data = lrg_substance_to_data (substance);
	g_autoptr(LrgSubstanceLibrary)  library = _lrg_substance_ref_library (substance);
	g_autoptr(LrgSubstance)         copy = NULL;

	copy = library != NULL ? lrg_substance_new_from_data (library, lrg_substance_get_name (substance), data, -1, NULL) : NULL;
	/* nobody has it yet, so nobody has to be told */
	return copy != NULL && set_value (copy, property, value, "guess", FALSE, NULL) ? g_steal_pointer (&copy) : NULL;
}

static gchar **
list (LrgSubstanceLibrary *self,
      gboolean             classes)
{
	g_autoptr(GPtrArray) names = g_ptr_array_new ();
	GHashTableIter       iter;
	gpointer             key;

	g_rec_mutex_lock (&self->lock);
	ensure_scanned (self);
	g_hash_table_iter_init (&iter, self->found);
	while (g_hash_table_iter_next (&iter, &key, NULL))
		if (g_str_has_prefix (key, "class/") == classes)
			g_ptr_array_add (names, g_strdup ((const gchar *) key + (classes ? 6 : 0)));
	g_rec_mutex_unlock (&self->lock);
	g_ptr_array_sort (names, by_name);
	g_ptr_array_add (names, NULL);
	return (gchar **) g_ptr_array_free (g_steal_pointer (&names), FALSE);
}

gchar **
lrg_substance_library_list (LrgSubstanceLibrary *self)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self), NULL);
	return list (self, FALSE);
}

gchar **
lrg_substance_library_list_classes (LrgSubstanceLibrary *self)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self), NULL);
	return list (self, TRUE);
}

/* ==========================================================================
 * Reading again
 * ========================================================================== */

static gboolean
is_found (LrgSubstanceLibrary *self,
          const gchar         *path)
{
	g_autofree gchar *base = g_path_get_basename (path);
	g_autofree gchar *key = NULL;
	GPtrArray        *paths;

	if (g_str_has_suffix (base, ENDING_PAIRS))
		paths = self->pair_paths;
	else if (g_str_has_suffix (base, ENDING_PROPERTIES))
		paths = self->property_paths;
	else
	{
		if (g_str_has_suffix (base, ENDING_CLASS))
		{
			base[strlen (base) - strlen (ENDING_CLASS)] = '\0';
			key = g_strconcat ("class/", base, NULL);
		}
		else if (g_str_has_suffix (base, ENDING_MATERIAL))
			key = g_strndup (base, strlen (base) - strlen (ENDING_MATERIAL));
		paths = key != NULL ? g_hash_table_lookup (self->found, key) : NULL;
	}
	return paths != NULL && g_ptr_array_find_with_equal_func (paths, path, g_str_equal, NULL);
}

static gchar *
doc_name_of (const gchar *path)
{
	gchar *base = g_path_get_basename (path);
	gchar *end = strstr (base, ".material");

	if (end != NULL)
		*end = '\0';
	return base;
}

static gboolean
same_lists (GPtrArray *a,
            GPtrArray *b)
{
	guint i;

	if (a->len != b->len)
		return FALSE;
	for (i = 0; i < a->len; i++)
		if (strcmp (g_ptr_array_index (a, i), g_ptr_array_index (b, i)) != 0)
			return FALSE;
	return TRUE;
}

guint
lrg_substance_library_refresh (LrgSubstanceLibrary *self)
{
	g_autoptr(GPtrArray) changed = g_ptr_array_new_with_free_func (g_object_unref);
	g_autoptr(GPtrArray) problems = g_ptr_array_new_with_free_func (g_free);
	g_autoptr(GPtrArray) pairs_before = NULL;
	GHashTableIter       iter;
	gpointer             key;
	gpointer             value;
	gboolean             pairs = FALSE;
	guint                i;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self), 0);
	g_rec_mutex_lock (&self->lock);
	pairs_before = g_steal_pointer (&self->pair_paths);
	self->pair_paths = g_ptr_array_new_with_free_func (g_free);
	scan (self);
	pairs = !same_lists (pairs_before, self->pair_paths);
	/* those that are gone, then those that are others now */
	g_hash_table_iter_init (&iter, self->files);
	while (g_hash_table_iter_next (&iter, &key, NULL))
		if (!is_found (self, key))
			g_hash_table_iter_remove (&iter);
	/* what they are measured in comes before the materials */
	declare_properties (self, TRUE);
	{
		g_autoptr(GPtrArray) paths = g_hash_table_get_keys_as_ptr_array (self->files);

		for (i = 0; i < paths->len; i++)
		{
			const gchar      *path = g_ptr_array_index (paths, i);
			g_autofree gchar *name = doc_name_of (path);
			gboolean          read = FALSE;
			const File       *file = file_of (self, name, path, TRUE, &read);

			if (file->problem != NULL && !g_str_has_suffix (path, ENDING_PROPERTIES))
				g_ptr_array_add (problems, g_strdup (file->problem));
			pairs = pairs || (read && g_str_has_suffix (path, ENDING_PAIRS));
		}
	}
	g_hash_table_iter_init (&iter, self->loaded);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		Loaded                 *loaded = value;
		GError                 *error = NULL;
		SubstanceDoc           *doc = doc_of (self, key, NULL, &error);
		g_autoptr(SubstanceDoc) now = NULL;
		SubstanceData          *data = NULL;

		g_clear_pointer (&loaded->problem, g_free);
		if (doc != NULL)
		{
			/* what was set in the game holds until the file says something new */
			now = doc == loaded->read ? _lrg_substance_ref_doc (loaded->substance) : _lrg_substance_doc_ref (doc);
			data = _lrg_substance_library_build (self, now, &error);
		}
		if (error != NULL)
		{
			loaded->problem = g_strdup (error->message);
			g_ptr_array_add (problems, g_strdup (error->message));
			g_clear_error (&error);
		}
		if (data == NULL)
			continue;
		if (doc != loaded->read)
		{
			_lrg_substance_doc_unref (loaded->read);
			loaded->read = _lrg_substance_doc_ref (doc);
		}
		if (_lrg_substance_replace (loaded->substance, now, data, FALSE))
			g_ptr_array_add (changed, g_object_ref (loaded->substance));
	}
	for (i = 0; i < self->guests->len; i++)
	{
		g_autoptr(LrgSubstance) guest = g_weak_ref_get (g_ptr_array_index (self->guests, i));
		g_autoptr(SubstanceDoc) doc = guest != NULL ? _lrg_substance_ref_doc (guest) : NULL;
		g_autoptr(GError)       error = NULL;
		SubstanceData          *data = doc != NULL ? _lrg_substance_library_build (self, doc, &error) : NULL;

		if (error != NULL)
			g_ptr_array_add (problems, g_strdup (error->message));
		if (data != NULL && _lrg_substance_replace (guest, doc, data, FALSE))
			g_ptr_array_add (changed, g_object_ref (guest));
	}
	if (pairs)
	{
		g_clear_pointer (&self->exceptions, _lrg_substance_exceptions_unref);
		g_ptr_array_set_size (self->pair_problems, 0);
	}
	for (i = 0; i < self->property_problems->len; i++)
		g_ptr_array_add (problems, g_strdup (g_ptr_array_index (self->property_problems, i)));
	/* a problem that is cured is news when it comes back */
	g_hash_table_iter_init (&iter, self->told);
	while (g_hash_table_iter_next (&iter, &key, NULL))
		if (!g_ptr_array_find_with_equal_func (problems, key, g_str_equal, NULL) &&
		    !g_ptr_array_find_with_equal_func (self->pair_problems, key, g_str_equal, NULL))
			g_hash_table_iter_remove (&iter);
	g_rec_mutex_unlock (&self->lock);

	/* also when only a name is there that was not: somebody may have asked for it */
	_lrg_substance_note_change ();
	for (i = 0; i < problems->len; i++)
		tell_problem (self, g_ptr_array_index (problems, i));
	for (i = 0; i < changed->len; i++)
	{
		_lrg_substance_emit_changed (g_ptr_array_index (changed, i));
		g_signal_emit (self, signals[SIGNAL_CHANGED], 0, g_ptr_array_index (changed, i));
	}
	if (pairs)
		g_signal_emit (self, signals[SIGNAL_PAIRS_CHANGED], 0);
	return changed->len;
}

gchar **
lrg_substance_library_get_problems (LrgSubstanceLibrary *self)
{
	g_autoptr(GPtrArray) lines = NULL;
	GHashTableIter       iter;
	gpointer             value;
	guint                i;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self), NULL);
	lines = g_ptr_array_new ();
	g_rec_mutex_lock (&self->lock);
	g_hash_table_iter_init (&iter, self->files);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		if (((File *) value)->problem != NULL)
			g_ptr_array_add (lines, g_strdup (((File *) value)->problem));
	g_hash_table_iter_init (&iter, self->loaded);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		const gchar *problem = ((Loaded *) value)->problem;

		if (problem != NULL && !g_ptr_array_find_with_equal_func (lines, problem, g_str_equal, NULL))
			g_ptr_array_add (lines, g_strdup (problem));
	}
	for (i = 0; i < self->pair_problems->len; i++)
		g_ptr_array_add (lines, g_strdup (g_ptr_array_index (self->pair_problems, i)));
	for (i = 0; i < self->property_problems->len; i++)
		if (!g_ptr_array_find_with_equal_func (lines, g_ptr_array_index (self->property_problems, i), g_str_equal, NULL))
			g_ptr_array_add (lines, g_strdup (g_ptr_array_index (self->property_problems, i)));
	g_rec_mutex_unlock (&self->lock);
	g_ptr_array_sort (lines, by_name);
	g_ptr_array_add (lines, NULL);
	return (gchar **) g_ptr_array_free (g_steal_pointer (&lines), FALSE);
}

/* ---- watching ---- */

static gboolean
on_settled (gpointer data)
{
	LrgSubstanceLibrary *self = data;

	g_clear_pointer (&self->settle, g_source_unref);
	g_object_ref (self);
	lrg_substance_library_refresh (self);
	if (self->watching)
		watch_again (self);
	g_object_unref (self);
	return G_SOURCE_REMOVE;
}

static void
on_event (GFileMonitor        *monitor,
          GFile               *file,
          GFile               *other,
          GFileMonitorEvent    event,
          LrgSubstanceLibrary *self)
{
	if (self->settle != NULL)
		g_source_destroy (self->settle);
	g_clear_pointer (&self->settle, g_source_unref);
	self->settle = g_timeout_source_new (SETTLE_MS);
	g_source_set_callback (self->settle, on_settled, self, NULL);
	g_source_attach (self->settle, self->context);
}

/* Watches the folders that there are now.  Where they are the same as before, their
 * monitors stay: what is saved while one ends and the next begins would go unseen. */
static void
watch_again (LrgSubstanceLibrary *self)
{
	g_autoptr(GPtrArray) folders = g_ptr_array_new_with_free_func (g_free);
	guint                i;

	g_rec_mutex_lock (&self->lock);
	ensure_scanned (self);
	for (i = 0; i < self->seen_folders->len && i < MAX_WATCHED; i++)
		g_ptr_array_add (folders, g_strdup (g_ptr_array_index (self->seen_folders, i)));
	/* those that are not there yet */
	for (i = 0; i < self->folders->len; i++)
	{
		const gchar *path = ((Folder *) g_ptr_array_index (self->folders, i))->path;

		if (((Folder *) g_ptr_array_index (self->folders, i))->packed == NULL && !g_file_test (path, G_FILE_TEST_IS_DIR))
			g_ptr_array_add (folders, g_strconcat ("?", path, NULL));
	}
	g_rec_mutex_unlock (&self->lock);
	if (same_lists (folders, self->watched))
		return;
	drop_monitors (self);
	for (i = 0; i < folders->len; i++)
	{
		const gchar     *path = g_ptr_array_index (folders, i);
		g_autoptr(GFile) file = g_file_new_for_path (path + (path[0] == '?' ? 1 : 0));
		GFileMonitor    *monitor = g_file_monitor_directory (file, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);

		if (monitor == NULL)
			continue;
		g_signal_connect (monitor, "changed", G_CALLBACK (on_event), self);
		g_ptr_array_add (self->monitors, monitor);
	}
	g_clear_pointer (&self->watched, g_ptr_array_unref);
	self->watched = g_steal_pointer (&folders);
}

void
lrg_substance_library_set_watching (LrgSubstanceLibrary *self,
                                    gboolean             watching)
{
	g_return_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self));
	if (self->watching == !!watching)
		return;
	self->watching = !!watching;
	if (!watching)
	{
		stop_watching (self);
		return;
	}
	g_clear_pointer (&self->context, g_main_context_unref);
	self->context = g_main_context_ref_thread_default ();
	watch_again (self);
}

gboolean
lrg_substance_library_get_watching (LrgSubstanceLibrary *self)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self), FALSE);
	return self->watching;
}

/* ==========================================================================
 * New ones, and pairs
 * ========================================================================== */

gchar *
lrg_substance_library_make_like (LrgSubstanceLibrary  *self,
                                 const gchar          *name,
                                 const gchar          *like,
                                 const gchar          *folder,
                                 GError              **error)
{
	static const gchar *const first[] = { "density", "stiffness", "tensile-strength", "toughness", "conductivity", "color" };
	LrgSubstance             *base;
	g_autoptr(GString)        text = NULL;
	g_autoptr(GError)         local = NULL;
	g_autoptr(GFile)          out = NULL;
	g_autoptr(GFileOutputStream) stream = NULL;
	g_autofree gchar         *file = NULL;
	g_autofree gchar         *path = NULL;
	gpointer                  reader;
	guint                     i;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self), NULL);
	g_return_val_if_fail (name != NULL && like != NULL && folder != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	if (!_lrg_substance_name_is_good (name))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "\"%.80s\" is no name of a material: letters, digits and dashes, %u at most",
		             name, SUBSTANCE_MAX_NAME);
		return NULL;
	}
	base = lrg_substance_library_get (self, like, error);
	if (base == NULL)
		return NULL;
	text = g_string_new (NULL);
	g_string_append_printf (text, "type: material\nbased-on: %s\n# take the # away from what differs\n", like);
	reader = _lrg_substance_enter ();
	for (i = 0; i < G_N_ELEMENTS (first); i++)
	{
		const guint                 property = lrg_substance_property_find (first[i]);
		const SubstanceData        *data = _lrg_substance_get_data (base);
		const SubstanceValue       *v = data->slots[property] != 0 ? &data->values[data->slots[property] - 1] : NULL;
		g_autofree gchar           *number = NULL;

		if (v == NULL)
			continue;
		if (v->kind != LRG_SUBSTANCE_KIND_NUMBER)
		{
			g_string_append_printf (text, "#%s: \"%s\"\n", first[i], v->text);
			continue;
		}
		number = lrg_substance_format_number (v->plain, lrg_substance_property_get (property)->unit);
		g_string_append_printf (text, "#%s: %s\n", first[i], number);
	}
	_lrg_substance_leave (reader);
	file = g_strconcat (name, ENDING_MATERIAL, NULL);
	path = g_build_filename (folder, file, NULL);
	g_mkdir_with_parents (folder, 0755);
	out = g_file_new_for_path (path);
	/* made anew or not at all: nobody's file is overwritten */
	stream = g_file_create (out, G_FILE_CREATE_NONE, NULL, &local);
	if (stream == NULL)
	{
		if (g_error_matches (local, G_IO_ERROR, G_IO_ERROR_EXISTS))
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_EXISTS, "%s is there already", path);
		else
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_IO, "%s: %s", path, local->message);
		return NULL;
	}
	if (!g_output_stream_write_all (G_OUTPUT_STREAM (stream), text->str, text->len, NULL, NULL, &local) ||
	    !g_output_stream_close (G_OUTPUT_STREAM (stream), NULL, &local))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_IO, "%s: %s", path, local->message);
		return NULL;
	}
	lrg_substance_library_refresh (self);
	return g_steal_pointer (&path);
}

static SubstanceExceptions *
ref_exceptions (LrgSubstanceLibrary *self)
{
	g_autoptr(GPtrArray) news = NULL;
	SubstanceExceptions *exceptions;
	guint                i;

	g_rec_mutex_lock (&self->lock);
	ensure_scanned (self);
	if (self->exceptions == NULL)
	{
		g_autoptr(GPtrArray) docs = g_ptr_array_new ();

		news = g_ptr_array_new_with_free_func (g_free);
		g_ptr_array_set_size (self->pair_problems, 0);
		for (i = 0; i < self->pair_paths->len; i++)
		{
			const gchar      *path = g_ptr_array_index (self->pair_paths, i);
			g_autofree gchar *name = doc_name_of (path);
			const File       *file = file_of (self, name, path, FALSE, NULL);

			if (file->problem != NULL)
				g_ptr_array_add (news, g_strdup (file->problem));
			if (file->doc != NULL)
				g_ptr_array_add (docs, file->doc);
		}
		self->exceptions = _lrg_substance_exceptions_new (docs, self->pair_problems);
		for (i = 0; i < self->pair_problems->len; i++)
			g_ptr_array_add (news, g_strdup (g_ptr_array_index (self->pair_problems, i)));
	}
	exceptions = _lrg_substance_exceptions_ref (self->exceptions);
	g_rec_mutex_unlock (&self->lock);
	for (i = 0; news != NULL && i < news->len; i++)
		tell_problem (self, g_ptr_array_index (news, i));
	return exceptions;
}

LrgSubstancePair *
lrg_substance_library_get_pair (LrgSubstanceLibrary *self,
                                LrgSubstance        *first,
                                LrgSubstance        *second)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self), NULL);
	g_return_val_if_fail (LRG_IS_SUBSTANCE (first) && LRG_IS_SUBSTANCE (second), NULL);
	return _lrg_substance_pair_new (first, second, ref_exceptions (self));
}

gdouble
lrg_substance_library_get_liquid_angle (LrgSubstanceLibrary *self,
                                        LrgSubstance        *substance,
                                        const gchar         *liquid,
                                        const LrgLiquid     *properties)
{
	g_autoptr(LrgLiquid)  preset = NULL;
	SubstanceExceptions  *exceptions;
	const SubstanceValue *v;
	const gchar          *names[2] = { liquid, NULL };
	gdouble               angle;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_LIBRARY (self) && LRG_IS_SUBSTANCE (substance) && liquid != NULL, NAN);
	exceptions = ref_exceptions (self);
	v = _lrg_substance_exceptions_find (exceptions, names, lrg_substance_get_lineage (substance), lrg_substance_property_find ("water-angle"));
	angle = v != NULL ? v->plain : NAN;
	_lrg_substance_exceptions_unref (exceptions);
	if (v != NULL)
		return angle;
	if (properties == NULL)
	{
		preset = lrg_liquid_new_preset (liquid);
		if (preset == NULL)
			return NAN;
		properties = preset;
	}
	return lrg_substance_get_liquid_angle (substance, strcmp (liquid, "water") == 0 ? NULL : properties);
}

/* ==========================================================================
 * The default one
 * ========================================================================== */

/* What others told before anybody asked for a material: a few words kept, nothing
 * read. */
static GRecMutex            notes_lock;     /* handlers of "changed" may load a level */
static gchar               *noted_level;
static gchar               *followed_level;     /* that the default library has */
static gchar               *followed_project;
static gchar               *noted_project;      /* nullable; counts when project_noted */
static gboolean             project_noted;      /* an editor said it; else the one around the level */
static gboolean             followed_noted;
static GPtrArray           *noted_mods;
static GPtrArray           *noted_packs;       /* NotedPack */
static LrgSubstanceLibrary *the_default;

/* START/libregnum/materials when it is there. */
static gchar *
if_there (const gchar *start)
{
	gchar *folder = g_build_filename (start, "libregnum", "materials", NULL);

	if (g_file_test (folder, G_FILE_TEST_IS_DIR))
		return folder;
	g_free (folder);
	return NULL;
}

/* The engine's own files: where it is installed, or data/materials of the tree
 * it was built in.  What is found first is taken, for the same files may be in
 * several places. */
gchar *
_lrg_substance_library_find_engine_folder (void)
{
	const gchar * const *system = g_get_system_data_dirs ();
	g_autofree gchar    *exe = lrg_portable_exe_path ();
	gchar               *found = NULL;
	guint                i;

	if (exe != NULL)
	{
		g_autofree gchar *here = g_path_get_dirname (exe);

		/* a game that was handed out: its files lie beside it.  A folder of that name may
		 * also be the program's own, with none of the engine's in it. */
		{
			g_autofree gchar *beside = g_build_filename (here, "materials", "metal.material-class.yaml", NULL);

			if (g_file_test (beside, G_FILE_TEST_EXISTS))
				return g_path_get_dirname (beside);
		}
		/* a build tree: the program is somewhere under build/ or tests/ */
		for (i = 0; i < 5 && found == NULL; i++)
		{
			g_autofree gchar *up = g_path_get_dirname (here);
			g_autofree gchar *data = g_build_filename (here, "data", "materials", "metal.material-class.yaml", NULL);
			g_autofree gchar *shared = g_build_filename (here, "share", NULL);

			found = g_file_test (data, G_FILE_TEST_EXISTS) ? g_path_get_dirname (data) : if_there (shared);
			g_free (here);
			here = g_steal_pointer (&up);
		}
	}
#ifdef LRG_DATADIR
	if (found == NULL)
		found = if_there (LRG_DATADIR);
#endif
	for (i = 0; found == NULL && system != NULL && system[i] != NULL; i++)
		found = if_there (system[i]);
	return found;
}

/* A pack that was opened: it is opened again when somebody asks for a material, for
 * the game may have closed it by then. */
typedef struct
{
	gchar *filename;
	gchar *password;       /* nullable */
} NotedPack;

static LrgAssetPack *
open_noted (const NotedPack *noted)
{
	/* one that is gone or broken has told so when the game opened it */
	return noted->password != NULL ? lrg_asset_pack_new_encrypted (noted->filename, noted->password, NULL)
	                               : lrg_asset_pack_new (noted->filename, NULL);
}

static void
add_noted_pack (LrgSubstanceLibrary *self,
                const NotedPack     *noted)
{
	g_autoptr(LrgAssetPack) pack = open_noted (noted);

	if (pack != NULL)
		lrg_substance_library_add_pack (self, pack, LRG_SUBSTANCE_PLACE_PROJECT);
}

void
_lrg_substance_library_note_pack (const gchar *filename,
                                  const gchar *password)
{
	g_autofree gchar *path = g_canonicalize_filename (filename, NULL);
	NotedPack        *noted = NULL;
	guint             i;

	g_rec_mutex_lock (&notes_lock);
	if (noted_packs == NULL)
		noted_packs = g_ptr_array_new ();
	for (i = 0; i < noted_packs->len && noted == NULL; i++)
		if (strcmp (((NotedPack *) g_ptr_array_index (noted_packs, i))->filename, path) == 0)
			noted = g_ptr_array_index (noted_packs, i);
	if (noted == NULL || (password != NULL && g_strcmp0 (noted->password, password) != 0))
	{
		if (noted == NULL)
		{
			noted = g_new0 (NotedPack, 1);
			noted->filename = g_steal_pointer (&path);
			g_ptr_array_add (noted_packs, noted);
		}
		g_set_str (&noted->password, password);
		if (the_default != NULL)
			add_noted_pack (the_default, noted);
	}
	g_rec_mutex_unlock (&notes_lock);
}

gchar *
_lrg_substance_library_read_packed (const gchar *name)
{
	gchar *text = NULL;
	guint  i;

	g_rec_mutex_lock (&notes_lock);
	for (i = noted_packs != NULL ? noted_packs->len : 0; i > 0 && text == NULL; i--)
	{
		g_autoptr(LrgAssetPack)  pack = open_noted (g_ptr_array_index (noted_packs, i - 1));
		g_autofree guint8       *data = NULL;
		gsize                    size = 0;

		if (pack == NULL || !lrg_asset_pack_contains (pack, name))
			continue;
		data = lrg_asset_pack_load_raw (pack, name, &size, NULL);
		if (data != NULL && g_utf8_validate ((const gchar *) data, (gssize) size, NULL))
			text = g_strndup ((const gchar *) data, size);
	}
	g_rec_mutex_unlock (&notes_lock);
	return text;
}

/* The folders of a project that hold its materials. */
static void
use_project (LrgSubstanceLibrary *self,
             const gchar         *root,
             gboolean             there)
{
	static const gchar *const inside[] = { "assets/materials", "materials" };
	guint                     i;

	for (i = 0; root != NULL && i < G_N_ELEMENTS (inside); i++)
	{
		g_autofree gchar *folder = g_build_filename (root, inside[i], NULL);

		if (there)
			lrg_substance_library_add_folder (self, folder, LRG_SUBSTANCE_PLACE_PROJECT);
		else
			lrg_substance_library_remove_folder (self, folder);
	}
}

/* Takes over the level and the project that were noted last.  With notes_lock held. */
static void
follow_notes (LrgSubstanceLibrary *self)
{
	g_autofree gchar *manifest = NULL;
	g_autofree gchar *project = NULL;
	g_autofree gchar *old_level = NULL;
	g_autofree gchar *old_project = NULL;

	const gboolean    same_level = g_strcmp0 (noted_level, followed_level) == 0;

	if (same_level && project_noted == followed_noted && (!project_noted || g_strcmp0 (noted_project, followed_project) == 0))
		return;
	followed_noted = project_noted;
	if (project_noted)
		project = g_strdup (noted_project);
	else
	{
		manifest = noted_level != NULL ? lrg_physics_settings_find_project (noted_level) : NULL;
		project = manifest != NULL ? g_path_get_dirname (manifest) : NULL;
	}
	if (!same_level)
	{
		old_level = g_steal_pointer (&followed_level);
		followed_level = g_strdup (noted_level);
		/* first the new ones, so that a material both have is not changed twice */
		if (noted_level != NULL)
			lrg_substance_library_add_folder (self, noted_level, LRG_SUBSTANCE_PLACE_LEVEL);
		if (old_level != NULL)
			lrg_substance_library_remove_folder (self, old_level);
	}
	if (g_strcmp0 (project, followed_project) == 0)
		return;
	old_project = g_steal_pointer (&followed_project);
	followed_project = g_steal_pointer (&project);
	use_project (self, followed_project, TRUE);
	use_project (self, old_project, FALSE);
}

LrgSubstanceLibrary *
lrg_substance_library_get_default (void)
{
	LrgSubstanceLibrary *self;
	const gchar         *path;
	guint                i;

	self = g_atomic_pointer_get (&the_default);
	if (self != NULL)
		return self;
	g_rec_mutex_lock (&notes_lock);
	if (the_default == NULL)
	{
		g_autofree gchar *engine = _lrg_substance_library_find_engine_folder ();
		g_autofree gchar *user = if_there (g_get_user_data_dir ());

		self = lrg_substance_library_new ();
		if (engine != NULL)
			lrg_substance_library_add_folder (self, engine, LRG_SUBSTANCE_PLACE_ENGINE);
		/* a game takes along what it was made with, and that counts */
		for (i = 0; noted_packs != NULL && i < noted_packs->len; i++)
			add_noted_pack (self, g_ptr_array_index (noted_packs, i));
		if (user != NULL)
			lrg_substance_library_add_folder (self, user, LRG_SUBSTANCE_PLACE_ENGINE);
		path = g_getenv ("LRG_MATERIAL_PATH");
		if (path != NULL && *path != '\0')
		{
			g_auto(GStrv) folders = g_strsplit (path, G_SEARCHPATH_SEPARATOR_S, -1);

			/* the first of them goes first */
			for (i = g_strv_length (folders); i > 0; i--)
				if (*folders[i - 1] != '\0')
					lrg_substance_library_add_folder (self, folders[i - 1], LRG_SUBSTANCE_PLACE_ENGINE);
		}
		for (i = 0; noted_mods != NULL && i < noted_mods->len; i++)
			lrg_substance_library_add_folder (self, g_ptr_array_index (noted_mods, i), LRG_SUBSTANCE_PLACE_MOD);
		follow_notes (self);
		g_atomic_pointer_set (&the_default, self);
	}
	self = the_default;
	g_rec_mutex_unlock (&notes_lock);
	return self;
}

void
_lrg_substance_library_note_level (const gchar *folder)
{
	g_rec_mutex_lock (&notes_lock);
	g_free (noted_level);
	noted_level = g_canonicalize_filename (folder, NULL);
	project_noted = FALSE;
	if (the_default != NULL)
		follow_notes (the_default);
	g_rec_mutex_unlock (&notes_lock);
}

void
_lrg_substance_library_note_project (const gchar *root)
{
	g_autofree gchar *project = root != NULL ? g_canonicalize_filename (root, NULL) : NULL;

	g_rec_mutex_lock (&notes_lock);
	/* what was played in it is over as well */
	if (project == NULL)
		g_clear_pointer (&noted_level, g_free);
	g_set_str (&noted_project, project);
	project_noted = TRUE;
	if (the_default != NULL)
		follow_notes (the_default);
	g_rec_mutex_unlock (&notes_lock);
}

void
_lrg_substance_library_keep_notes (SubstanceNotes *out)
{
	g_rec_mutex_lock (&notes_lock);
	out->level = g_strdup (noted_level);
	out->project = g_strdup (noted_project);
	out->project_noted = project_noted;
	g_rec_mutex_unlock (&notes_lock);
}

void
_lrg_substance_library_return_notes (SubstanceNotes *notes)
{
	g_rec_mutex_lock (&notes_lock);
	g_free (noted_level);
	noted_level = g_steal_pointer (&notes->level);
	g_free (noted_project);
	noted_project = g_steal_pointer (&notes->project);
	project_noted = notes->project_noted;
	if (the_default != NULL)
		follow_notes (the_default);
	g_rec_mutex_unlock (&notes_lock);
}

void
_lrg_substance_library_return_project (SubstanceNotes *notes)
{
	if (notes->project_noted && notes->project != NULL)
	{
		g_autoptr(GFile) root = g_file_new_for_path (notes->project);
		g_autoptr(GFile) level = NULL;

		g_rec_mutex_lock (&notes_lock);
		level = noted_level != NULL ? g_file_new_for_path (noted_level) : NULL;
		g_rec_mutex_unlock (&notes_lock);
		if (level == NULL || (!g_file_equal (level, root) && !g_file_has_prefix (level, root)))
		{
			_lrg_substance_library_return_notes (notes);
			return;
		}
		_lrg_substance_library_note_project (notes->project);
	}
	g_clear_pointer (&notes->level, g_free);
	g_clear_pointer (&notes->project, g_free);
}

void
_lrg_substance_library_note_mod (const gchar *folder,
                                 gboolean     there)
{
	guint i;

	g_rec_mutex_lock (&notes_lock);
	if (noted_mods == NULL)
		noted_mods = g_ptr_array_new_with_free_func (g_free);
	if (g_ptr_array_find_with_equal_func (noted_mods, folder, g_str_equal, &i))
		g_ptr_array_remove_index (noted_mods, i);
	if (there)
		g_ptr_array_add (noted_mods, g_strdup (folder));
	if (the_default != NULL && there)
		lrg_substance_library_add_folder (the_default, folder, LRG_SUBSTANCE_PLACE_MOD);
	else if (the_default != NULL)
		lrg_substance_library_remove_folder (the_default, folder);
	g_rec_mutex_unlock (&notes_lock);
}
