/* lrg-asset-cache.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One file per thing, <directory>/<generator>/<key>.bin, or a folder without
 * the ending.  A file is a header and the bytes.  The header repeats the key
 * and has the length and a checksum, so a file that was cut off, damaged or
 * renamed is noticed.  Everything is written under a temporary name and
 * renamed when complete: two processes that make the same thing both write
 * it, and the last one wins with the same bytes.  The time a file was last
 * changed is the time it was last used.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_CORE

#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef G_OS_UNIX
#include <unistd.h>
#include <utime.h>
#else
#include <io.h>
#include <sys/utime.h>
#endif

#include "lrg-asset-cache-private.h"
#include "../lrg-log.h"

#ifndef O_BINARY
#define O_BINARY (0)
#endif
#ifndef O_NOFOLLOW
#define O_NOFOLLOW (0)
#endif
#ifndef O_NONBLOCK
#define O_NONBLOCK (0)
#endif

#define MAGIC "LRGASET1"
#define HEADER_SIZE (64)
#define SUMS_NAME ".sums"

/* one thing may not be larger */
#define MAX_ENTRY (G_GUINT64_CONSTANT (1) << 30)
#define DEFAULT_MAX_SIZE (G_GUINT64_CONSTANT (2) << 30)
#define MEMORY_SIZE (G_GUINT64_CONSTANT (1) << 30)

/* this much of the disk stays free */
#define DISK_RESERVE (G_GUINT64_CONSTANT (256) << 20)

/* temporary files older than this belong to nobody, in seconds */
#define STALE_AGE (6 * 60 * 60)

/* files are marked as used at most this often, in seconds */
#define TOUCH_AGE (60 * 60)

/* a text that names other files is not larger, and names do not nest deeper */
#define MAX_TEXT (4 << 20)
#define MAX_NESTING (16)
#define MAX_FILES (4096)

/* ==========================================================================
 * Keys
 * ========================================================================== */

struct _LrgAssetKey
{
	gchar     *generator;
	GChecksum *sum;
	GPtrArray *files;
};

G_DEFINE_BOXED_TYPE (LrgAssetKey, lrg_asset_key, lrg_asset_key_copy, lrg_asset_key_free)

static gboolean
is_plain_name (const gchar *name)
{
	const gchar *p;

	for (p = name; *p != '\0'; p++)
		if (!g_ascii_islower (*p) && !g_ascii_isdigit (*p) && *p != '-')
			return FALSE;
	return p != name && p - name < 64;
}

LrgAssetKey *
lrg_asset_key_new (const gchar *generator,
                   guint        version)
{
	LrgAssetKey *self;

	g_return_val_if_fail (generator != NULL && is_plain_name (generator), NULL);

	self = g_new0 (LrgAssetKey, 1);
	self->generator = g_strdup (generator);
	self->sum = g_checksum_new (G_CHECKSUM_SHA256);
	self->files = g_ptr_array_new_with_free_func (g_free);
	lrg_asset_key_add_string (self, generator);
	lrg_asset_key_add_number (self, version);
	return self;
}

static gpointer
copy_name (gconstpointer name,
           gpointer      user_data)
{
	(void) user_data;
	return g_strdup ((const gchar *) name);
}

LrgAssetKey *
lrg_asset_key_copy (const LrgAssetKey *self)
{
	LrgAssetKey *copy;

	g_return_val_if_fail (self != NULL, NULL);

	copy = g_new0 (LrgAssetKey, 1);
	copy->generator = g_strdup (self->generator);
	copy->sum = g_checksum_copy (self->sum);
	copy->files = g_ptr_array_copy (self->files, copy_name, NULL);
	return copy;
}

void
lrg_asset_key_free (LrgAssetKey *self)
{
	if (self == NULL)
		return;
	g_free (self->generator);
	g_checksum_free (self->sum);
	g_ptr_array_unref (self->files);
	g_free (self);
}

void
lrg_asset_key_add_data (LrgAssetKey   *self,
                        gconstpointer  data,
                        gsize          length)
{
	guint64      le = GUINT64_TO_LE ((guint64) length);
	const guchar *p = (const guchar *) data;

	g_return_if_fail (self != NULL);
	g_return_if_fail (data != NULL || length == 0);

	/* the length first, so that "ab" + "c" is not "a" + "bc" */
	g_checksum_update (self->sum, (const guchar *) &le, sizeof le);
	while (length > 0)
	{
		gsize n = MIN (length, G_MAXINT / 2);

		g_checksum_update (self->sum, p, (gssize) n);
		p += n;
		length -= n;
	}
}

void
lrg_asset_key_add_string (LrgAssetKey *self,
                          const gchar *value)
{
	g_return_if_fail (self != NULL);

	lrg_asset_key_add_data (self, value != NULL ? "s" : "0", 1);
	if (value != NULL)
		lrg_asset_key_add_data (self, value, strlen (value));
}

void
lrg_asset_key_add_number (LrgAssetKey *self,
                          gdouble      value)
{
	gchar text[G_ASCII_DTOSTR_BUF_SIZE];

	g_return_if_fail (self != NULL);

	/* -0 and 0 are the same number */
	lrg_asset_key_add_string (self, g_ascii_dtostr (text, sizeof text, value + 0.0));
}

static gboolean
add_file (LrgAssetKey *self,
          const gchar *path,
          guint        depth,
          GHashTable  *seen);

/* Adds the file @name beside @directory names, when there is one. */
static void
add_named_file (LrgAssetKey *self,
                const gchar *directory,
                const gchar *name,
                gsize        length,
                guint        depth,
                GHashTable  *seen)
{
	g_autofree gchar *text = NULL;
	g_autofree gchar *path = NULL;

	/* a file's name has an ending; "1.5" does not name one */
	if (length < 3 || length > 512 || memchr (name, '.', length) == NULL)
		return;
	text = g_strndup (name, length);
	if (g_ascii_isdigit (text[strlen (text) - 1]) && strspn (text, "0123456789.-+eE") == strlen (text))
		return;
	path = g_path_is_absolute (text) ? g_strdup (text) : g_build_filename (directory, text, NULL);
	if (!g_file_test (path, G_FILE_TEST_IS_REGULAR))
		return;
	add_file (self, path, depth + 1, seen);
}

static gboolean
add_file (LrgAssetKey *self,
          const gchar *path,
          guint        depth,
          GHashTable  *seen)
{
	g_autofree gchar *canonical = g_canonicalize_filename (path, NULL);
	g_autofree gchar *contents = NULL;
	g_autofree gchar *directory = NULL;
	gsize             length = 0;
	GStatBuf          info;
	const gchar      *line;

	if (g_hash_table_contains (seen, canonical))
		return TRUE;
	if (depth > MAX_NESTING || g_hash_table_size (seen) >= MAX_FILES || g_stat (path, &info) != 0 ||
	    !S_ISREG (info.st_mode))
		return FALSE;
	if ((guint64) info.st_size > MAX_ENTRY)
	{
		/* films and the like: when and how large instead of what */
		lrg_asset_key_add_number (self, (gdouble) info.st_size);
		lrg_asset_key_add_number (self, (gdouble) info.st_mtime);
		g_ptr_array_add (self->files, g_strdup (canonical));
		g_hash_table_add (seen, g_steal_pointer (&canonical));
		return TRUE;
	}
	if (!g_file_get_contents (path, &contents, &length, NULL))
		return FALSE;
	lrg_asset_key_add_data (self, contents, length);
	g_ptr_array_add (self->files, g_strdup (canonical));
	directory = g_path_get_dirname (canonical);
	g_hash_table_add (seen, g_steal_pointer (&canonical));
	if (length > MAX_TEXT || memchr (contents, '\0', length) != NULL)
		return TRUE;

	/* every word that is the name of a file, and every whole value, for
	 * names with spaces */
	for (line = contents; *line != '\0'; )
	{
		static const gchar  marks[] = " \t\r,[]{}\"'";
		const gchar        *end = strchr (line, '\n');
		const gchar        *p = line;
		const gchar        *value;

		if (end == NULL)
			end = contents + length;
		while (p < end && strchr (marks, *p) != NULL)
			p++;
		if (p < end && *p != '#')
		{
			for (value = line; value < end; )
			{
				gsize n;

				while (value < end && strchr (marks, *value) != NULL)
					value++;
				for (n = 0; value + n < end && strchr (marks, value[n]) == NULL; n++)
					;
				add_named_file (self, directory, value, n, depth, seen);
				value += n;
			}
			value = g_strstr_len (line, end - line, ": ");
			if (value != NULL)
			{
				const gchar *stop = end;

				for (value += 2; value < stop && strchr (marks, *value) != NULL; value++)
					;
				while (stop > value && strchr (marks, stop[-1]) != NULL)
					stop--;
				if (memchr (value, ' ', (gsize) (stop - value)) != NULL)
					add_named_file (self, directory, value, (gsize) (stop - value), depth, seen);
			}
		}
		line = *end == '\n' ? end + 1 : end;
	}
	return TRUE;
}

gboolean
lrg_asset_key_add_file (LrgAssetKey *self,
                        const gchar *path)
{
	g_autoptr(GHashTable) seen = NULL;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (path != NULL, FALSE);

	seen = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	return add_file (self, path, 0, seen);
}

GPtrArray *
_lrg_asset_key_get_files (const LrgAssetKey *self)
{
	return self->files;
}

const gchar *
lrg_asset_key_get_generator (const LrgAssetKey *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	return self->generator;
}

gchar *
lrg_asset_key_to_string (const LrgAssetKey *self)
{
	g_autoptr(GChecksum) sum = NULL;

	g_return_val_if_fail (self != NULL, NULL);

	/* asking for the digest closes a checksum */
	sum = g_checksum_copy (self->sum);
	return g_strdup (g_checksum_get_string (sum));
}

/* ==========================================================================
 * Checksum: finds damage, at the speed of memory.  Not a defence: whoever can
 * write the file can write its checksum.
 * ========================================================================== */

#define SUM_P1 (G_GUINT64_CONSTANT (0x9e3779b185ebca87))
#define SUM_P2 (G_GUINT64_CONSTANT (0xc2b2ae3d27d4eb4f))
#define SUM_P3 (G_GUINT64_CONSTANT (0x165667b19e3779f9))

static inline guint64
turn_left (guint64 x,
           guint   n)
{
	return (x << n) | (x >> (64 - n));
}

static guint64
checksum (const guint8 *data,
          gsize         length)
{
	guint64 lane[4] = { SUM_P1 + SUM_P2, SUM_P2, 0, (guint64) 0 - SUM_P1 };
	guint64 h = (guint64) length * SUM_P3;
	guint64 w;
	guint   i;

	for (; length >= 32; length -= 32)
		for (i = 0; i < 4; i++, data += 8)
		{
			memcpy (&w, data, 8);
			lane[i] = turn_left (lane[i] + GUINT64_FROM_LE (w) * SUM_P2, 31) * SUM_P1;
		}
	for (i = 0; i < 4; i++)
		h = (h ^ (turn_left (lane[i], 31) * SUM_P1)) * SUM_P1 + SUM_P3;
	for (; length > 0; length--, data++)
		h = turn_left (h ^ (*data * SUM_P3), 11) * SUM_P1;
	h ^= h >> 33;
	h *= SUM_P2;
	h ^= h >> 29;
	h *= SUM_P3;
	return h ^ (h >> 32);
}

/* ==========================================================================
 * The object
 * ========================================================================== */

struct _LrgAssetCache
{
	GObject     parent_instance;

	gchar      *directory;
	guint64     max_size;
	gint        enabled;      /* atomic */
	gint        hits;         /* atomic */
	gint        misses;       /* atomic */

	GMutex      lock;         /* of what follows */
	GHashTable *memory;       /* name: GBytes, while it is held */
	guint64     memory_size;
	guint       holds;
	guint64     size;         /* on the disk, as far as is known */
	gboolean    size_known;
};

G_DEFINE_FINAL_TYPE (LrgAssetCache, lrg_asset_cache, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_DIRECTORY,
	PROP_ENABLED,
	PROP_MAX_SIZE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
lrg_asset_cache_finalize (GObject *object)
{
	LrgAssetCache *self = LRG_ASSET_CACHE (object);

	g_free (self->directory);
	g_hash_table_unref (self->memory);
	g_mutex_clear (&self->lock);
	G_OBJECT_CLASS (lrg_asset_cache_parent_class)->finalize (object);
}

static void
lrg_asset_cache_get_property (GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	LrgAssetCache *self = LRG_ASSET_CACHE (object);

	switch (prop_id)
	{
	case PROP_DIRECTORY: g_value_set_string (value, self->directory); break;
	case PROP_ENABLED:   g_value_set_boolean (value, lrg_asset_cache_get_enabled (self)); break;
	case PROP_MAX_SIZE:
		g_mutex_lock (&self->lock);
		g_value_set_uint64 (value, self->max_size);
		g_mutex_unlock (&self->lock);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_asset_cache_set_property (GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	LrgAssetCache *self = LRG_ASSET_CACHE (object);

	switch (prop_id)
	{
	case PROP_DIRECTORY:
		/* files in it keep their names when the process goes elsewhere */
		self->directory = g_canonicalize_filename (g_value_get_string (value) != NULL ? g_value_get_string (value) : ".", NULL);
		break;
	case PROP_ENABLED:   lrg_asset_cache_set_enabled (self, g_value_get_boolean (value)); break;
	case PROP_MAX_SIZE:
		g_mutex_lock (&self->lock);
		self->max_size = g_value_get_uint64 (value);
		g_mutex_unlock (&self->lock);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_asset_cache_class_init (LrgAssetCacheClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_asset_cache_finalize;
	object_class->get_property = lrg_asset_cache_get_property;
	object_class->set_property = lrg_asset_cache_set_property;

	/**
	 * LrgAssetCache:directory:
	 *
	 * Where things are kept.
	 *
	 * Since: 0.34
	 */
	properties[PROP_DIRECTORY] = g_param_spec_string ("directory", NULL, "Where things are kept", NULL,
	                                                  G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
	                                                  G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAssetCache:enabled:
	 *
	 * Whether the disk is used.
	 *
	 * Since: 0.34
	 */
	properties[PROP_ENABLED] = g_param_spec_boolean ("enabled", NULL, "Use the disk", TRUE,
	                                                 G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAssetCache:max-size:
	 *
	 * The bytes it may take on the disk.  When something new does not fit,
	 * what was not used for the longest time goes, until a fifth is free.
	 *
	 * Since: 0.34
	 */
	properties[PROP_MAX_SIZE] = g_param_spec_uint64 ("max-size", NULL, "Bytes on the disk", 0, G_MAXUINT64,
	                                                 DEFAULT_MAX_SIZE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_asset_cache_init (LrgAssetCache *self)
{
	self->enabled = TRUE;
	self->max_size = DEFAULT_MAX_SIZE;
	self->memory = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, (GDestroyNotify) g_bytes_unref);
	g_mutex_init (&self->lock);
}

LrgAssetCache *
lrg_asset_cache_new (const gchar *directory)
{
	g_return_val_if_fail (directory != NULL, NULL);
	return (LrgAssetCache *) g_object_new (LRG_TYPE_ASSET_CACHE, "directory", directory, NULL);
}

LrgAssetCache *
lrg_asset_cache_get_default (void)
{
	static LrgAssetCache *cache = NULL;

	if (g_once_init_enter_pointer (&cache))
	{
		const gchar      *asked = g_getenv ("LRG_ASSET_CACHE");
		gboolean          off = asked != NULL && g_ascii_strcasecmp (asked, "off") == 0;
		g_autofree gchar *directory = asked != NULL && !off && asked[0] != '\0'
			? g_strdup (asked) : g_build_filename (g_get_user_cache_dir (), "libregnum", "assets", NULL);
		LrgAssetCache    *made = lrg_asset_cache_new (directory);

		lrg_asset_cache_set_enabled (made, !off);
		g_once_init_leave_pointer (&cache, made);
	}
	return cache;
}

const gchar *
lrg_asset_cache_get_directory (LrgAssetCache *self)
{
	g_return_val_if_fail (LRG_IS_ASSET_CACHE (self), NULL);
	return self->directory;
}

gboolean
lrg_asset_cache_get_enabled (LrgAssetCache *self)
{
	g_return_val_if_fail (LRG_IS_ASSET_CACHE (self), FALSE);
	return g_atomic_int_get (&self->enabled) != 0;
}

void
lrg_asset_cache_set_enabled (LrgAssetCache *self,
                             gboolean       enabled)
{
	g_return_if_fail (LRG_IS_ASSET_CACHE (self));

	if (lrg_asset_cache_get_enabled (self) == !!enabled)
		return;
	g_atomic_int_set (&self->enabled, enabled ? 1 : 0);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ENABLED]);
}

guint
lrg_asset_cache_get_hits (LrgAssetCache *self)
{
	g_return_val_if_fail (LRG_IS_ASSET_CACHE (self), 0);
	return (guint) g_atomic_int_get (&self->hits);
}

guint
lrg_asset_cache_get_misses (LrgAssetCache *self)
{
	g_return_val_if_fail (LRG_IS_ASSET_CACHE (self), 0);
	return (guint) g_atomic_int_get (&self->misses);
}

/* ==========================================================================
 * Memory
 * ========================================================================== */

static void
remember (LrgAssetCache *self,
          const gchar   *name,
          GBytes        *bytes)
{
	g_mutex_lock (&self->lock);
	if (self->holds > 0 && !g_hash_table_contains (self->memory, name) &&
	    self->memory_size + g_bytes_get_size (bytes) <= MEMORY_SIZE)
	{
		self->memory_size += g_bytes_get_size (bytes);
		g_hash_table_insert (self->memory, g_strdup (name), g_bytes_ref (bytes));
	}
	g_mutex_unlock (&self->lock);
}

void
lrg_asset_cache_hold (LrgAssetCache *self)
{
	g_return_if_fail (LRG_IS_ASSET_CACHE (self));

	g_mutex_lock (&self->lock);
	self->holds++;
	g_mutex_unlock (&self->lock);
}

void
lrg_asset_cache_release (LrgAssetCache *self)
{
	g_return_if_fail (LRG_IS_ASSET_CACHE (self));

	g_mutex_lock (&self->lock);
	g_warn_if_fail (self->holds > 0);
	if (self->holds > 0 && --self->holds == 0)
	{
		g_hash_table_remove_all (self->memory);
		self->memory_size = 0;
	}
	g_mutex_unlock (&self->lock);
}

/* ==========================================================================
 * The disk
 * ========================================================================== */

/* "<generator>/<digest>" */
static gchar *
name_of (const LrgAssetKey *key)
{
	g_autofree gchar *digest = lrg_asset_key_to_string (key);

	return g_strconcat (key->generator, "/", digest, NULL);
}

static gchar *
path_of (LrgAssetCache *self,
         const gchar   *name,
         const gchar   *ending)
{
	g_autofree gchar *file = g_strconcat (name, ending, NULL);

#ifdef G_OS_WIN32
	/* trim() compares it with what it finds: spelled as g_build_filename() does */
	g_strdelimit (file, "/", G_DIR_SEPARATOR);
#endif
	return g_build_filename (self->directory, file, NULL);
}

/* Marks a file or folder as used, now and then. */
static void
touch (const gchar    *path,
       const GStatBuf *info)
{
	if ((gint64) time (NULL) - (gint64) info->st_mtime > TOUCH_AGE)
		(void) g_utime (path, NULL);
}

/* On Windows nobody can open a file in the moment it is replaced, or replace one
 * that somebody reads: that passes.  TRUE to try again, for 0.2 s at most. */
static gboolean
is_held (guint *tries)
{
#ifdef G_OS_WIN32
	if ((errno == EACCES || errno == EBUSY || errno == EEXIST || errno == EPERM) && (*tries)++ < 100u)
	{
		g_usleep (2000);
		return TRUE;
	}
#endif
	(void) tries;
	return FALSE;
}

/* All of a regular file, without following a link; NULL when it is not one,
 * is larger than @most or changes while it is read. */
static guint8 *
read_file (const gchar *path,
           guint64      most,
           gsize       *out_length,
           GStatBuf    *out_info)
{
	g_autofree guint8 *data = NULL;
	struct stat        info;
	gsize              length;
	gsize              done = 0;
	guint              tries = 0;
	gint               fd;

	do
		fd = g_open (path, O_RDONLY | O_BINARY | O_NOFOLLOW | O_NONBLOCK, 0);
	while (fd < 0 && is_held (&tries));
	if (fd < 0)
		return NULL;
	if (fstat (fd, &info) != 0 || !S_ISREG (info.st_mode) || info.st_size < 0 || (guint64) info.st_size > most)
	{
		close (fd);
		return NULL;
	}
	length = (gsize) info.st_size;
	data = (guint8 *) g_try_malloc (MAX (length, 1));
	while (data != NULL && done < length)
	{
		gssize n = read (fd, data + done, MIN (length - done, (gsize) 1 << 30));

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			break;
		done += (gsize) n;
	}
	close (fd);
	if (data == NULL || done != length)
		return NULL;
	*out_length = length;
	if (out_info != NULL && g_stat (path, out_info) != 0)
		memset (out_info, 0, sizeof *out_info);
	return g_steal_pointer (&data);
}

static void
put_u64 (guint8  *to,
         guint64  value)
{
	value = GUINT64_TO_LE (value);
	memcpy (to, &value, 8);
}

/* magic, length, checksum of the bytes, the 32 bytes of the key, checksum of
 * all that */
static void
write_header (guint8       *header,
              const gchar  *digest,
              const guint8 *data,
              gsize         length)
{
	guint i;

	memcpy (header, MAGIC, 8);
	put_u64 (header + 8, length);
	put_u64 (header + 16, checksum (data, length));
	for (i = 0; i < 32; i++)
		header[24 + i] = (guint8) (g_ascii_xdigit_value (digest[i * 2]) << 4 | g_ascii_xdigit_value (digest[i * 2 + 1]));
	put_u64 (header + 56, checksum (header, 56));
}

GBytes *
lrg_asset_cache_load (LrgAssetCache     *self,
                      const LrgAssetKey *key)
{
	g_autofree gchar  *name = NULL;
	g_autofree gchar  *path = NULL;
	g_autofree guint8 *data = NULL;
	g_autoptr(GBytes)  whole = NULL;
	GBytes            *bytes;
	GStatBuf           info;
	guint8             header[HEADER_SIZE];
	gsize              length = 0;

	g_return_val_if_fail (LRG_IS_ASSET_CACHE (self), NULL);
	g_return_val_if_fail (key != NULL, NULL);

	name = name_of (key);
	g_mutex_lock (&self->lock);
	bytes = (GBytes *) g_hash_table_lookup (self->memory, name);
	if (bytes != NULL)
		g_bytes_ref (bytes);
	g_mutex_unlock (&self->lock);
	if (bytes != NULL)
	{
		g_atomic_int_inc (&self->hits);
		return bytes;
	}
	if (!lrg_asset_cache_get_enabled (self))
	{
		g_atomic_int_inc (&self->misses);
		return NULL;
	}
	path = path_of (self, name, ".bin");
	data = read_file (path, MAX_ENTRY + HEADER_SIZE, &length, &info);
	if (data == NULL)
	{
		g_atomic_int_inc (&self->misses);
		return NULL;
	}
	if (length >= HEADER_SIZE)
		write_header (header, strchr (name, '/') + 1, data + HEADER_SIZE, length - HEADER_SIZE);
	if (length < HEADER_SIZE || memcmp (header, data, HEADER_SIZE) != 0)
	{
		lrg_debug (LRG_LOG_DOMAIN_CORE, "asset cache: %s is damaged and goes", path);
		(void) g_unlink (path);
		g_atomic_int_inc (&self->misses);
		return NULL;
	}
	touch (path, &info);
	whole = g_bytes_new_take (g_steal_pointer (&data), length);
	bytes = g_bytes_new_from_bytes (whole, HEADER_SIZE, length - HEADER_SIZE);
	remember (self, name, bytes);
	g_atomic_int_inc (&self->hits);
	return bytes;
}

/* Whether the disk has room for @size more. */
static gboolean
has_room (LrgAssetCache *self,
          guint64        size)
{
	g_autoptr(GFile)     file = g_file_new_for_path (self->directory);
	g_autoptr(GFileInfo) info = g_file_query_filesystem_info (file, G_FILE_ATTRIBUTE_FILESYSTEM_FREE, NULL, NULL);

	/* a file system that does not tell finds out when it is written to */
	if (info == NULL || !g_file_info_has_attribute (info, G_FILE_ATTRIBUTE_FILESYSTEM_FREE))
		return TRUE;
	return g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_FILESYSTEM_FREE) >= size + DISK_RESERVE;
}

static guint64
known_size (LrgAssetCache *self)
{
	guint64 size;

	g_mutex_lock (&self->lock);
	size = self->size;
	g_mutex_unlock (&self->lock);
	return size;
}

static void trim (LrgAssetCache *self,
                  guint64        max_size,
                  const gchar   *keep);

/* Counts what was written at @path, and makes room when it is too much: not
 * at the cost of @path, which the caller is about to use. */
static void
grew (LrgAssetCache *self,
      guint64        by,
      const gchar   *path)
{
	guint64  most;
	gboolean full, known;

	g_mutex_lock (&self->lock);
	most = self->max_size;
	known = self->size_known;
	self->size += by;
	/* one thread counts, the others need not wait for it */
	self->size_known = TRUE;
	full = known && self->size > most;
	g_mutex_unlock (&self->lock);
	/* the first time everything there is gets counted, which has this already,
	 * and what dead processes left goes, however small it all is */
	if (!known)
	{
		trim (self, G_MAXUINT64, path);
		full = known_size (self) > most;
	}
	if (full)
		trim (self, most / 5 * 4, path);
}

/* A new private file or folder beside where @name will be. */
static gchar *
temporary_for (LrgAssetCache *self,
               const gchar   *name)
{
	g_autofree gchar *path = path_of (self, name, "");
	g_autofree gchar *folder = g_path_get_dirname (path);

	if (g_mkdir_with_parents (folder, 0700) != 0)
		return NULL;
	return g_build_filename (folder, ".tmp-XXXXXX", NULL);
}

static gboolean
write_all (gint          fd,
           const guint8 *data,
           gsize         length)
{
	while (length > 0)
	{
		gssize n = write (fd, data, MIN (length, (gsize) 1 << 30));

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return FALSE;
		data += n;
		length -= (gsize) n;
	}
	return TRUE;
}

gboolean
lrg_asset_cache_store (LrgAssetCache     *self,
                       const LrgAssetKey *key,
                       GBytes            *bytes)
{
	g_autofree gchar *name = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *temporary = NULL;
	const guint8     *data;
	guint8            header[HEADER_SIZE];
	gsize             length = 0;
	guint             tries = 0;
	gboolean          ok;
	gint              fd;

	g_return_val_if_fail (LRG_IS_ASSET_CACHE (self), FALSE);
	g_return_val_if_fail (key != NULL, FALSE);
	g_return_val_if_fail (bytes != NULL, FALSE);

	name = name_of (key);
	remember (self, name, bytes);
	data = (const guint8 *) g_bytes_get_data (bytes, &length);
	if (!lrg_asset_cache_get_enabled (self) || length > MAX_ENTRY)
		return FALSE;
	temporary = temporary_for (self, name);
	if (temporary == NULL || !has_room (self, length))
		return FALSE;
	fd = g_mkstemp (temporary);
	if (fd < 0)
		return FALSE;
	write_header (header, strchr (name, '/') + 1, data, length);
	ok = write_all (fd, header, sizeof header) && write_all (fd, data, length);
	ok = close (fd) == 0 && ok;
	path = path_of (self, name, ".bin");
	while (ok && g_rename (temporary, path) != 0)
		ok = is_held (&tries);
	if (!ok)
	{
		lrg_debug (LRG_LOG_DOMAIN_CORE, "asset cache: %s cannot be written: %s", path, g_strerror (errno));
		(void) g_unlink (temporary);
		return FALSE;
	}
	grew (self, HEADER_SIZE + (guint64) length, path);
	return TRUE;
}

/* ==========================================================================
 * Folders
 * ========================================================================== */

/* A folder of files, without looking into folders in it. */
static void
remove_folder (const gchar *path)
{
	g_autoptr(GDir)  dir = NULL;
	const gchar     *name;

	if (g_file_test (path, G_FILE_TEST_IS_SYMLINK))
	{
		(void) g_unlink (path);
		return;
	}
	dir = g_dir_open (path, 0, NULL);
	while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
	{
		g_autofree gchar *file = g_build_filename (path, name, NULL);

		(void) g_unlink (file);
	}
	(void) g_rmdir (path);
}

static gint
compare_names (gconstpointer a,
               gconstpointer b)
{
	return strcmp (*(const gchar *const *) a, *(const gchar *const *) b);
}

void
_lrg_asset_cache_drop_folder (LrgAssetCache *self,
                              const gchar   *folder)
{
	(void) self;
	remove_folder (folder);
}

/* "<checksum> <length> <name>" for every file, in the order of the names;
 * NULL when one cannot be read. */
static gchar *
sum_folder (const gchar *path,
            guint64     *out_size)
{
	g_autoptr(GDir)      dir = g_dir_open (path, 0, NULL);
	g_autoptr(GPtrArray) names = g_ptr_array_new_with_free_func (g_free);
	g_autoptr(GString)   text = g_string_new (NULL);
	const gchar         *name;
	guint                i;

	*out_size = 0;
	if (dir == NULL)
		return NULL;
	while ((name = g_dir_read_name (dir)) != NULL)
		if (strcmp (name, SUMS_NAME) != 0)
			g_ptr_array_add (names, g_strdup (name));
	g_ptr_array_sort (names, compare_names);
	for (i = 0; i < names->len; i++)
	{
		g_autofree gchar  *file = g_build_filename (path, g_ptr_array_index (names, i), NULL);
		gsize              length = 0;
		g_autofree guint8 *data = read_file (file, MAX_ENTRY, &length, NULL);

		if (data == NULL)
			return NULL;
		*out_size += length;
		g_string_append_printf (text, "%016" G_GINT64_MODIFIER "x %" G_GSIZE_FORMAT " %s\n",
		                        checksum (data, length), length, (const gchar *) g_ptr_array_index (names, i));
	}
	return g_string_free_and_steal (g_steal_pointer (&text));
}

gchar *
lrg_asset_cache_find_folder (LrgAssetCache     *self,
                             const LrgAssetKey *key)
{
	g_autofree gchar *name = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *expected = NULL;
	g_autofree gchar *found = NULL;
	GStatBuf          info;
	guint64           size;

	g_return_val_if_fail (LRG_IS_ASSET_CACHE (self), NULL);
	g_return_val_if_fail (key != NULL, NULL);

	name = name_of (key);
	path = path_of (self, name, "");
	file = g_build_filename (path, SUMS_NAME, NULL);
	if (lrg_asset_cache_get_enabled (self) && !g_file_test (path, G_FILE_TEST_IS_SYMLINK) &&
	    g_stat (path, &info) == 0)
	{
		if (g_file_get_contents (file, &expected, NULL, NULL))
			found = sum_folder (path, &size);
		if (found != NULL && strcmp (found, expected) == 0)
		{
			touch (path, &info);
			g_atomic_int_inc (&self->hits);
			return g_steal_pointer (&path);
		}
		lrg_debug (LRG_LOG_DOMAIN_CORE, "asset cache: %s is damaged and goes", path);
		remove_folder (path);
	}
	g_atomic_int_inc (&self->misses);
	return NULL;
}

/* folders that go with the process */
G_LOCK_DEFINE_STATIC (temporaries);
static GPtrArray *temporaries = NULL;

static void
remove_temporaries (void)
{
	guint i;

	G_LOCK (temporaries);
	for (i = 0; temporaries != NULL && i < temporaries->len; i++)
		remove_folder ((const gchar *) g_ptr_array_index (temporaries, i));
	g_clear_pointer (&temporaries, g_ptr_array_unref);
	G_UNLOCK (temporaries);
}

gchar *
lrg_asset_cache_begin_folder (LrgAssetCache      *self,
                              const LrgAssetKey  *key,
                              GError            **error)
{
	g_autofree gchar *name = NULL;
	g_autofree gchar *folder = NULL;

	g_return_val_if_fail (LRG_IS_ASSET_CACHE (self), NULL);
	g_return_val_if_fail (key != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	name = name_of (key);
	if (lrg_asset_cache_get_enabled (self))
	{
		folder = temporary_for (self, name);
		if (folder != NULL && has_room (self, DISK_RESERVE) && g_mkdtemp (folder) != NULL)
			return g_steal_pointer (&folder);
		g_clear_pointer (&folder, g_free);
	}
	folder = g_dir_make_tmp ("libregnum-XXXXXX", error);
	if (folder == NULL)
		return NULL;
	G_LOCK (temporaries);
	if (temporaries == NULL)
	{
		static gboolean registered = FALSE;

		temporaries = g_ptr_array_new_with_free_func (g_free);
		if (!registered)
			atexit (remove_temporaries);
		registered = TRUE;
	}
	g_ptr_array_add (temporaries, g_strdup (folder));
	G_UNLOCK (temporaries);
	return g_steal_pointer (&folder);
}

gchar *
lrg_asset_cache_finish_folder (LrgAssetCache     *self,
                               const LrgAssetKey *key,
                               const gchar       *folder)
{
	g_autofree gchar *name = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *parent = NULL;
	g_autofree gchar *here = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *sums = NULL;
	guint64           size = 0;

	g_return_val_if_fail (LRG_IS_ASSET_CACHE (self), NULL);
	g_return_val_if_fail (key != NULL, NULL);
	g_return_val_if_fail (folder != NULL, NULL);

	name = name_of (key);
	path = path_of (self, name, "");
	parent = g_path_get_dirname (path);
	here = g_path_get_dirname (folder);
	/* a temporary one stays where it is */
	if (strcmp (here, parent) != 0)
		return g_strdup (folder);
	file = g_build_filename (folder, SUMS_NAME, NULL);
	sums = sum_folder (folder, &size);
	if (sums == NULL || !g_file_set_contents (file, sums, -1, NULL))
		return g_strdup (folder);
	if (g_rename (folder, path) != 0)
	{
		/* another process was faster; its files are the same */
		g_autofree gchar *theirs = lrg_asset_cache_find_folder (self, key);

		if (theirs == NULL)
			return g_strdup (folder);
		remove_folder (folder);
		return g_steal_pointer (&theirs);
	}
	grew (self, size, path);
	return g_steal_pointer (&path);
}

/* ==========================================================================
 * Size
 * ========================================================================== */

typedef struct
{
	gchar    *path;
	guint64   size;
	gint64    used;
	gboolean  folder;
} Entry;

static void
entry_free (gpointer data)
{
	Entry *entry = (Entry *) data;

	g_free (entry->path);
	g_free (entry);
}

static gint
compare_used (gconstpointer a,
              gconstpointer b)
{
	const Entry *x = *(const Entry *const *) a;
	const Entry *y = *(const Entry *const *) b;

	return x->used < y->used ? -1 : x->used > y->used ? 1 : strcmp (x->path, y->path);
}

/* Everything there is; with @clean, what dead processes left behind goes. */
static GPtrArray *
list_entries (LrgAssetCache *self,
              gboolean       clean,
              guint64       *out_size)
{
	GPtrArray       *entries = g_ptr_array_new_with_free_func (entry_free);
	g_autoptr(GDir)  top = g_dir_open (self->directory, 0, NULL);
	const gchar     *generator;
	const gint64     now = (gint64) time (NULL);

	*out_size = 0;
	while (top != NULL && (generator = g_dir_read_name (top)) != NULL)
	{
		g_autofree gchar *folder = g_build_filename (self->directory, generator, NULL);
		g_autoptr(GDir)   dir = NULL;
		const gchar      *name;

		if (!is_plain_name (generator) || g_file_test (folder, G_FILE_TEST_IS_SYMLINK))
			continue;
		dir = g_dir_open (folder, 0, NULL);
		while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
		{
			g_autofree gchar *path = g_build_filename (folder, name, NULL);
			GStatBuf          info;
			gboolean          temporary = g_str_has_prefix (name, ".tmp-");
			Entry            *entry;

			/* only what has a name of ours */
			if (!temporary && strspn (name, "0123456789abcdef") != 64)
				continue;
			if (g_lstat (path, &info) != 0 || !(S_ISREG (info.st_mode) || S_ISDIR (info.st_mode)))
				continue;
			if (temporary)
			{
				if (clean && now - (gint64) info.st_mtime > STALE_AGE)
				{
					if (S_ISDIR (info.st_mode))
						remove_folder (path);
					else
						(void) g_unlink (path);
				}
				continue;
			}
			entry = g_new0 (Entry, 1);
			entry->folder = S_ISDIR (info.st_mode);
			entry->used = (gint64) info.st_mtime;
			entry->size = entry->folder ? 0 : (guint64) info.st_size;
			if (entry->folder)
			{
				g_autoptr(GDir)  inside = g_dir_open (path, 0, NULL);
				const gchar     *file;

				while (inside != NULL && (file = g_dir_read_name (inside)) != NULL)
				{
					g_autofree gchar *part = g_build_filename (path, file, NULL);
					GStatBuf          one;

					if (g_lstat (part, &one) == 0 && S_ISREG (one.st_mode))
						entry->size += (guint64) one.st_size;
				}
			}
			entry->path = g_steal_pointer (&path);
			*out_size += entry->size;
			g_ptr_array_add (entries, entry);
		}
	}
	return entries;
}

static void
set_size (LrgAssetCache *self,
          guint64        size)
{
	g_mutex_lock (&self->lock);
	self->size = size;
	self->size_known = TRUE;
	g_mutex_unlock (&self->lock);
}

guint64
lrg_asset_cache_get_size (LrgAssetCache *self)
{
	g_autoptr(GPtrArray) entries = NULL;
	guint64              size;

	g_return_val_if_fail (LRG_IS_ASSET_CACHE (self), 0);

	entries = list_entries (self, FALSE, &size);
	set_size (self, size);
	return size;
}

/* Deletes the oldest until @max_size is left, but never @keep (nullable). */
static void
trim (LrgAssetCache *self,
      guint64        max_size,
      const gchar   *keep)
{
	g_autoptr(GPtrArray) entries = NULL;
	guint64              size;
	guint                i;

	entries = list_entries (self, TRUE, &size);
	g_ptr_array_sort (entries, compare_used);
	for (i = 0; i < entries->len && size > max_size; i++)
	{
		const Entry *entry = (const Entry *) g_ptr_array_index (entries, i);

		if (g_strcmp0 (entry->path, keep) == 0)
			continue;
		if (entry->folder)
			remove_folder (entry->path);
		else
			(void) g_unlink (entry->path);
		size -= entry->size;
	}
	set_size (self, size);
}

void
lrg_asset_cache_trim (LrgAssetCache *self,
                      guint64        max_size)
{
	g_return_if_fail (LRG_IS_ASSET_CACHE (self));

	trim (self, max_size, NULL);
}
