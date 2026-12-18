/* lrg-voxel-region-store.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Region file format (little-endian; see docs/modules/voxel/region-format.org):
 *
 *   magic     "LVRG"
 *   u32       version (1, or 2 with a block-name table)
 *   i32 x3    region coordinate (must match the file name)
 *   u32       record count (<= 4096)
 *   version 2 only:
 *   u32       name count N (0..65536; 0: no table)
 *   names     N x { u16 byte length (1..1024), UTF-8 bytes }: the name
 *             of block id 0, 1, ... N-1 when the file was written
 *   records   count x { u16 local index, u16 0, u32 offset, u32 length,
 *                       u32 raw length, u64 FNV-1a of the compressed bytes }
 *   blob      the zlib streams; offsets are relative to the blob start
 *
 * A local index is lx + 16 * (ly + 16 * lz) inside the region. Records
 * hold lrg_voxel_chunk_to_bytes() output (without light) compressed.
 *
 * Block names. Records store positional block ids, so a registry that
 * gains, loses or reorders blocks would scramble a save. With a registry
 * set (lrg_voxel_region_store_set_registry()) the store writes the
 * registry's id -> name table into every region file (version 2), and a
 * region read back under a registry whose table differs gets a map from
 * the file's ids to the registry's, by name. Its records are "foreign"
 * until remapped: a load remaps the chunk, replaces the record with the
 * remapped bytes and marks the region dirty, and writing a region
 * remaps whatever foreign records are left first, so a file always
 * holds the ids of the table at its head. Version 1 files (no table)
 * load as they are: their ids are taken to be the registry's.
 *
 * The registry is copied (names only) when it is set, so workers never
 * touch the GObject; set it again after changing the registry.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <string.h>
#include <glib/gstdio.h>
#include <gio/gio.h>

#include "lrg-voxel-region-store.h"
#include <stdio.h>
#include "lrg-voxel-private.h"
#include "../lrg-log.h"

#define REGION_MAGIC      "LVRG"
#define REGION_VERSION_1  (1)
#define REGION_VERSION    (2)
#define MAX_NAMES         (LRG_VOXEL_MAX_ID + 1)
#define MAX_NAME_BYTES    (1024)
#define REGION_CHUNKS     (4096)
#define RECORD_SIZE       (24)
#define HEADER_SIZE       (24)
#define MAX_RAW_CHUNK     (524288)

typedef struct
{
	GBytes   *compressed;
	guint32   raw_len;
	gboolean  foreign;   /* ids in the file's table: remap with region->map */
} Record;

typedef struct
{
	GHashTable *records;   /* local index -> Record */
	gboolean    dirty;
	gint        rx;
	gint        ry;
	gint        rz;
	GStrv       names;     /* the file's table without a registry, or NULL */
	guint16    *map;       /* file id -> registry id for foreign records */
	guint       n_map;
} Region;

struct _LrgVoxelRegionStore
{
	GObject     parent_instance;

	gchar      *directory;
	GMutex      lock;
	GHashTable *regions;   /* gint64* region key -> Region */

	/* the registry's names, copied at set_registry(); NULL: none */
	GStrv       names;
	guint       n_names;
	GHashTable *name_ids;  /* name (in names) -> id + 1 */
	guint16     fallback;
	gboolean    strict;
};

G_DEFINE_FINAL_TYPE (LrgVoxelRegionStore, lrg_voxel_region_store, G_TYPE_OBJECT)

static void
record_free (gpointer data)
{
	Record *r = data;

	g_bytes_unref (r->compressed);
	g_free (r);
}

static void
region_free (gpointer data)
{
	Region *region = data;

	g_hash_table_unref (region->records);
	g_strfreev (region->names);
	g_free (region->map);
	g_free (region);
}

static Region *
region_new (gint rx,
            gint ry,
            gint rz)
{
	Region *region;

	region = g_new0 (Region, 1);
	region->records = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, record_free);
	region->rx = rx;
	region->ry = ry;
	region->rz = rz;
	return region;
}

/* ==========================================================================
 * zlib through GIO
 * ========================================================================== */

/* run_converter:
 * Pushes all of @data through @conv; the output may not exceed @limit. */
static GBytes *
run_converter (GConverter    *conv,
               const guint8  *data,
               gsize          len,
               gsize          limit,
               GError       **error)
{
	GByteArray *out;
	gsize       in_pos;
	gsize       cap;

	out = g_byte_array_new ();
	cap = MAX (len, 4096);
	in_pos = 0;
	for (;;)
	{
		GConverterResult res;
		gsize            nread = 0;
		gsize            nwritten = 0;
		guint            old_len;
		g_autoptr(GError) local = NULL;

		old_len = out->len;
		g_byte_array_set_size (out, old_len + (guint) cap);
		res = g_converter_convert (conv, data + in_pos, len - in_pos, out->data + old_len, cap,
		                           G_CONVERTER_INPUT_AT_END, &nread, &nwritten, &local);
		g_byte_array_set_size (out, old_len + (guint) nwritten);
		in_pos += nread;
		if (res == G_CONVERTER_ERROR)
		{
			if (g_error_matches (local, G_IO_ERROR, G_IO_ERROR_NO_SPACE))
			{
				cap *= 2;
				continue;
			}
			g_byte_array_unref (out);
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
			             "Voxel region record does not decompress: %s", local->message);
			return NULL;
		}
		if (out->len > limit)
		{
			g_byte_array_unref (out);
			g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
			                     "Voxel region record is larger than its stated size");
			return NULL;
		}
		if (res == G_CONVERTER_FINISHED)
			break;
		if (nread == 0 && nwritten == 0)
		{
			g_byte_array_unref (out);
			g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
			                     "Voxel region record is truncated");
			return NULL;
		}
	}
	return g_byte_array_free_to_bytes (out);
}

static GBytes *
compress_bytes (GBytes *raw)
{
	g_autoptr(GZlibCompressor) comp = NULL;
	const guint8 *data;
	gsize         len;

	comp = g_zlib_compressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB, 6);
	data = g_bytes_get_data (raw, &len);
	/* compression of valid input cannot fail */
	return run_converter (G_CONVERTER (comp), data, len, G_MAXSIZE, NULL);
}

static GBytes *
decompress_bytes (GBytes   *compressed,
                  gsize     raw_len,
                  GError  **error)
{
	g_autoptr(GZlibDecompressor) dec = NULL;
	const guint8 *data;
	gsize         len;
	GBytes       *out;

	dec = g_zlib_decompressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB);
	data = g_bytes_get_data (compressed, &len);
	out = run_converter (G_CONVERTER (dec), data, len, raw_len, error);
	if (out != NULL && g_bytes_get_size (out) != raw_len)
	{
		g_bytes_unref (out);
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
		                     "Voxel region record has the wrong decompressed size");
		return NULL;
	}
	return out;
}

/* ==========================================================================
 * Region files
 * ========================================================================== */

/* split:
 * Region coordinate and local index of a chunk. */
static void
split (gint   cx,
       gint   cy,
       gint   cz,
       gint  *r,
       guint *local)
{
	r[0] = lrg_voxel_floor_div (cx, LRG_VOXEL_REGION_SHIFT);
	r[1] = lrg_voxel_floor_div (cy, LRG_VOXEL_REGION_SHIFT);
	r[2] = lrg_voxel_floor_div (cz, LRG_VOXEL_REGION_SHIFT);
	*local = (guint) ((cx & (LRG_VOXEL_REGION_SIZE - 1)) +
	                  LRG_VOXEL_REGION_SIZE * ((cy & (LRG_VOXEL_REGION_SIZE - 1)) +
	                                           LRG_VOXEL_REGION_SIZE * (cz & (LRG_VOXEL_REGION_SIZE - 1))));
}

gchar *
lrg_voxel_region_store_region_path (LrgVoxelRegionStore *self,
                                    gint                 rx,
                                    gint                 ry,
                                    gint                 rz)
{
	g_autofree gchar *name = NULL;

	g_return_val_if_fail (LRG_IS_VOXEL_REGION_STORE (self), NULL);

	name = g_strdup_printf ("r.%d.%d.%d.rvreg", rx, ry, rz);
	return g_build_filename (self->directory, name, NULL);
}

/* corrupt_region:
 * Reports a damaged region file. */
static gboolean
corrupt_region (GError      **error,
                const gchar  *path,
                const gchar  *what)
{
	g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT,
	             "Voxel region file '%s' is corrupt: %s", path, what);
	return FALSE;
}

/* region_set_names:
 * Decides what the block-name table @names (@n entries, owned by the
 * caller) read from a region file means under the store's registry:
 * nothing without a registry (the table is kept, to be written back);
 * nothing when every file id is the registry's id for the same name
 * (the registry only gained blocks at the end); otherwise a map, and
 * every record is foreign. Missing names map to the fallback with a
 * warning, or fail in strict mode. */
static gboolean
region_set_names (LrgVoxelRegionStore  *self,
                  Region               *region,
                  const gchar          *path,
                  GStrv                 names,
                  guint                 n,
                  GError              **error)
{
	g_autofree guint16 *map = NULL;
	gboolean            identity = TRUE;
	guint               i;

	if (self->names == NULL)
	{
		region->names = g_strdupv (names);
		return TRUE;
	}
	map = g_new (guint16, MAX (n, 1));
	for (i = 0; i < n; i++)
	{
		gpointer id = g_hash_table_lookup (self->name_ids, names[i]);

		if (id != NULL)
			map[i] = (guint16) (GPOINTER_TO_UINT (id) - 1);
		else if (self->strict)
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNKNOWN_BLOCK,
			             "Voxel region file '%s' uses block '%s', which the registry does not have",
			             path, names[i]);
			return FALSE;
		}
		else
		{
			lrg_warning (LRG_LOG_DOMAIN_VOXEL,
			             "Voxel region file '%s' uses block '%s', which the registry does not have; "
			             "it becomes block %u ('%s')", path, names[i], (guint) self->fallback,
			             (self->fallback < self->n_names) ? self->names[self->fallback] : "?");
			map[i] = self->fallback;
		}
		if (map[i] != i)
			identity = FALSE;
	}
	if (identity)
		return TRUE;
	region->map = g_steal_pointer (&map);
	region->n_map = n;
	return TRUE;
}

/* parse_region:
 * Reads a region file into @region. */
static gboolean
parse_region (LrgVoxelRegionStore  *self,
              Region               *region,
              const gchar          *path,
              const guint8         *data,
              gsize                 size,
              GError              **error)
{
	g_auto(GStrv)  names = NULL;
	LrgVoxelReader r;
	const guint8  *magic;
	guint32        version;
	gint32         rx;
	gint32         ry;
	gint32         rz;
	guint32        count;
	guint32        n_names = 0;
	gsize          blob_start;
	gsize          blob_size;
	guint32        i;

	lrg_voxel_reader_init (&r, data, size);
	magic = lrg_voxel_get_bytes (&r, 4);
	version = lrg_voxel_get_u32 (&r);
	rx = lrg_voxel_get_i32 (&r);
	ry = lrg_voxel_get_i32 (&r);
	rz = lrg_voxel_get_i32 (&r);
	count = lrg_voxel_get_u32 (&r);
	if (r.failed || memcmp (magic, REGION_MAGIC, 4) != 0)
		return corrupt_region (error, path, "bad header");
	if (version != REGION_VERSION_1 && version != REGION_VERSION)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_VERSION,
		             "Voxel region file '%s' has unsupported version %u", path, version);
		return FALSE;
	}
	if (rx != region->rx || ry != region->ry || rz != region->rz)
		return corrupt_region (error, path, "region coordinate does not match the file name");

	/* version 2: the block-name table, each name non-empty, UTF-8, once */
	if (version >= REGION_VERSION)
	{
		g_autoptr(GHashTable) seen = g_hash_table_new (g_str_hash, g_str_equal);

		n_names = lrg_voxel_get_u32 (&r);
		if (r.failed || n_names > MAX_NAMES)
			return corrupt_region (error, path, "bad block-name count");
		names = g_new0 (gchar *, n_names + 1);
		for (i = 0; i < n_names; i++)
		{
			guint16       len = lrg_voxel_get_u16 (&r);
			const guint8 *bytes;

			if (r.failed || len == 0 || len > MAX_NAME_BYTES)
				return corrupt_region (error, path, "bad block name");
			bytes = lrg_voxel_get_bytes (&r, len);
			if (bytes == NULL || memchr (bytes, '\0', len) != NULL ||
			    !g_utf8_validate ((const gchar *) bytes, len, NULL))
				return corrupt_region (error, path, "bad block name");
			names[i] = g_strndup ((const gchar *) bytes, len);
			if (!g_hash_table_add (seen, names[i]))
				return corrupt_region (error, path, "duplicate block name");
		}
	}

	if (count > REGION_CHUNKS || size - r.pos < (gsize) count * RECORD_SIZE)
		return corrupt_region (error, path, "bad record count");
	blob_start = r.pos + (gsize) count * RECORD_SIZE;
	blob_size = size - blob_start;

	for (i = 0; i < count; i++)
	{
		guint16 local = lrg_voxel_get_u16 (&r);
		guint16 pad = lrg_voxel_get_u16 (&r);
		guint32 offset = lrg_voxel_get_u32 (&r);
		guint32 length = lrg_voxel_get_u32 (&r);
		guint32 raw_len = lrg_voxel_get_u32 (&r);
		guint64 hash = lrg_voxel_get_u64 (&r);
		Record *rec;

		if (local >= REGION_CHUNKS || pad != 0 || length == 0 ||
		    (gsize) offset > blob_size || (gsize) length > blob_size - offset ||
		    raw_len == 0 || raw_len > MAX_RAW_CHUNK)
			return corrupt_region (error, path, "bad record");
		if (g_hash_table_contains (region->records, GUINT_TO_POINTER ((guint) local)))
			return corrupt_region (error, path, "duplicate record");
		if (lrg_voxel_fnv64 (LRG_VOXEL_FNV64_OFFSET, data + blob_start + offset, length) != hash)
			return corrupt_region (error, path, "record checksum mismatch");
		rec = g_new0 (Record, 1);
		rec->compressed = g_bytes_new (data + blob_start + offset, length);
		rec->raw_len = raw_len;
		g_hash_table_insert (region->records, GUINT_TO_POINTER ((guint) local), rec);
	}

	/* what the table means under the registry; records are foreign when
	 * their ids need a remap */
	if (n_names > 0)
	{
		GHashTableIter iter;
		gpointer       value;

		if (!region_set_names (self, region, path, names, n_names, error))
			return FALSE;
		g_hash_table_iter_init (&iter, region->records);
		while (g_hash_table_iter_next (&iter, NULL, &value))
			((Record *) value)->foreign = region->map != NULL;
	}
	return TRUE;
}

/* get_region_locked:
 * The cached region, loading (or creating) it first. Lock held. */
static Region *
get_region_locked (LrgVoxelRegionStore  *self,
                   gint                  rx,
                   gint                  ry,
                   gint                  rz,
                   GError              **error)
{
	g_autofree gchar *path = NULL;
	g_autofree gchar *data = NULL;
	g_autoptr(GError) local = NULL;
	gint64  key;
	gint64 *heap_key;
	Region *region;
	gsize   size;

	key = lrg_voxel_chunk_key (rx, ry, rz);
	region = g_hash_table_lookup (self->regions, &key);
	if (region != NULL)
		return region;

	region = region_new (rx, ry, rz);
	path = lrg_voxel_region_store_region_path (self, rx, ry, rz);
	if (g_file_get_contents (path, &data, &size, &local))
	{
		if (!parse_region (self, region, path, (const guint8 *) data, size, error))
		{
			region_free (region);
			return NULL;
		}
	}
	else if (!g_error_matches (local, G_FILE_ERROR, G_FILE_ERROR_NOENT))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO,
		             "Cannot read voxel region '%s': %s", path, local->message);
		region_free (region);
		return NULL;
	}
	heap_key = g_new (gint64, 1);
	*heap_key = key;
	g_hash_table_insert (self->regions, heap_key, region);
	return region;
}

/* compare_locals:
 * Orders record indices (stored as pointers). */
static gint
compare_locals (gconstpointer a,
                gconstpointer b)
{
	guint ua = GPOINTER_TO_UINT (a);
	guint ub = GPOINTER_TO_UINT (b);

	return (ua < ub) ? -1 : (ua > ub) ? 1 : 0;
}

/* remap_record:
 * Decodes record @rec (raw size in it), renumbers its ids with @map and
 * encodes it again; the new record is not foreign. %NULL on a damaged
 * record. @out_chunk, when given, receives the remapped chunk. */
static Record *
remap_record (const Record   *rec,
              const guint16  *map,
              guint           n_map,
              LrgVoxelChunk **out_chunk,
              GError        **error)
{
	g_autoptr(GBytes)        raw = NULL;
	g_autoptr(GBytes)        fresh = NULL;
	g_autoptr(LrgVoxelChunk) chunk = NULL;
	Record                  *out;

	raw = decompress_bytes (rec->compressed, rec->raw_len, error);
	if (raw == NULL)
		return NULL;
	chunk = lrg_voxel_chunk_new_from_bytes (raw, error);
	if (chunk == NULL)
		return NULL;
	lrg_voxel_chunk_remap_ids (chunk, map, n_map);
	fresh = lrg_voxel_chunk_to_bytes (chunk, FALSE);
	out = g_new0 (Record, 1);
	out->compressed = compress_bytes (fresh);
	out->raw_len = (guint32) g_bytes_get_size (fresh);
	if (out_chunk != NULL)
		*out_chunk = g_steal_pointer (&chunk);
	return out;
}

/* write_region:
 * Writes one region file atomically (or removes it when empty). Foreign
 * records are remapped first, so the file's table matches its ids. */
static gboolean
write_region (LrgVoxelRegionStore  *self,
              Region               *region,
              GError              **error)
{
	g_autofree gchar *path = NULL;
	g_autoptr(GList)  locals = NULL;
	g_autoptr(GError) local = NULL;
	const gchar * const *names;
	guint       n_names;
	GByteArray *out;
	GByteArray *blob;
	GList      *l;
	gboolean    ok;

	path = lrg_voxel_region_store_region_path (self, region->rx, region->ry, region->rz);
	if (g_hash_table_size (region->records) == 0)
	{
		if (g_remove (path) != 0 && g_file_test (path, G_FILE_TEST_EXISTS))
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO,
			             "Cannot remove empty voxel region '%s'", path);
			return FALSE;
		}
		return TRUE;
	}

	/* records in index order so equal content writes equal files */
	locals = g_hash_table_get_keys (region->records);
	locals = g_list_sort (locals, compare_locals);

	/* foreign records into the registry's ids (a damaged one fails the
	 * write and leaves the old file alone) */
	if (region->map != NULL)
	{
		for (l = locals; l != NULL; l = l->next)
		{
			Record *rec = g_hash_table_lookup (region->records, l->data);
			Record *fresh;

			if (!rec->foreign)
				continue;
			fresh = remap_record (rec, region->map, region->n_map, NULL, error);
			if (fresh == NULL)
				return FALSE;
			g_hash_table_replace (region->records, l->data, fresh);
		}
		g_clear_pointer (&region->map, g_free);
		region->n_map = 0;
	}

	/* the table: the registry's, else the one the file came with */
	names = (self->names != NULL) ? (const gchar * const *) self->names
	                              : (const gchar * const *) region->names;
	n_names = (names != NULL) ? g_strv_length ((gchar **) names) : 0;

	out = g_byte_array_new ();
	blob = g_byte_array_new ();
	g_byte_array_append (out, (const guint8 *) REGION_MAGIC, 4);
	lrg_voxel_put_u32 (out, (n_names > 0) ? REGION_VERSION : REGION_VERSION_1);
	lrg_voxel_put_i32 (out, region->rx);
	lrg_voxel_put_i32 (out, region->ry);
	lrg_voxel_put_i32 (out, region->rz);
	lrg_voxel_put_u32 (out, g_hash_table_size (region->records));
	if (n_names > 0)
	{
		guint i;

		lrg_voxel_put_u32 (out, n_names);
		for (i = 0; i < n_names; i++)
		{
			gsize len = strlen (names[i]);

			lrg_voxel_put_u16 (out, (guint16) len);
			g_byte_array_append (out, (const guint8 *) names[i], (guint) len);
		}
	}
	for (l = locals; l != NULL; l = l->next)
	{
		Record       *rec = g_hash_table_lookup (region->records, l->data);
		const guint8 *cdata;
		gsize         clen;

		cdata = g_bytes_get_data (rec->compressed, &clen);
		lrg_voxel_put_u16 (out, (guint16) GPOINTER_TO_UINT (l->data));
		lrg_voxel_put_u16 (out, 0);
		lrg_voxel_put_u32 (out, blob->len);
		lrg_voxel_put_u32 (out, (guint32) clen);
		lrg_voxel_put_u32 (out, rec->raw_len);
		lrg_voxel_put_u64 (out, lrg_voxel_fnv64 (LRG_VOXEL_FNV64_OFFSET, cdata, clen));
		g_byte_array_append (blob, cdata, (guint) clen);
	}
	g_byte_array_append (out, blob->data, blob->len);
	g_byte_array_unref (blob);

	if (g_mkdir_with_parents (self->directory, 0755) != 0)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO,
		             "Cannot create voxel region directory '%s'", self->directory);
		g_byte_array_unref (out);
		return FALSE;
	}
	ok = g_file_set_contents (path, (const gchar *) out->data, out->len, &local);
	g_byte_array_unref (out);
	if (!ok)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO,
		             "Cannot write voxel region '%s': %s", path, local->message);
		return FALSE;
	}
	return TRUE;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_voxel_region_store_finalize (GObject *object)
{
	LrgVoxelRegionStore *self = LRG_VOXEL_REGION_STORE (object);

	g_clear_pointer (&self->regions, g_hash_table_unref);
	g_clear_pointer (&self->name_ids, g_hash_table_unref);
	g_strfreev (self->names);
	g_free (self->directory);
	g_mutex_clear (&self->lock);

	G_OBJECT_CLASS (lrg_voxel_region_store_parent_class)->finalize (object);
}

static void
lrg_voxel_region_store_class_init (LrgVoxelRegionStoreClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_voxel_region_store_finalize;
}

static void
lrg_voxel_region_store_init (LrgVoxelRegionStore *self)
{
	g_mutex_init (&self->lock);
	self->regions = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, region_free);
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgVoxelRegionStore *
lrg_voxel_region_store_new (const gchar *directory)
{
	LrgVoxelRegionStore *self;

	g_return_val_if_fail (directory != NULL, NULL);

	self = g_object_new (LRG_TYPE_VOXEL_REGION_STORE, NULL);
	self->directory = g_strdup (directory);
	return self;
}

const gchar *
lrg_voxel_region_store_get_directory (LrgVoxelRegionStore *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_REGION_STORE (self), NULL);

	return self->directory;
}

void
lrg_voxel_region_store_set_registry (LrgVoxelRegionStore   *self,
                                     LrgVoxelBlockRegistry *registry)
{
	g_autoptr(GPtrArray) drop = NULL;
	GHashTableIter       iter;
	gpointer             key;
	gpointer             value;
	guint                n;
	guint                i;

	g_return_if_fail (LRG_IS_VOXEL_REGION_STORE (self));
	g_return_if_fail (registry == NULL || LRG_IS_VOXEL_BLOCK_REGISTRY (registry));

	g_mutex_lock (&self->lock);
	g_clear_pointer (&self->name_ids, g_hash_table_unref);
	g_clear_pointer (&self->names, g_strfreev);
	self->n_names = 0;
	if (registry != NULL)
	{
		/* a copy of the names: workers read it under the lock, never the
		 * registry itself */
		n = lrg_voxel_block_registry_get_count (registry);
		self->names = g_new0 (gchar *, n + 1);
		self->name_ids = g_hash_table_new (g_str_hash, g_str_equal);
		for (i = 0; i < n; i++)
		{
			self->names[i] = g_strdup (lrg_voxel_block_registry_get_name (registry, (guint16) i));
			g_hash_table_insert (self->name_ids, self->names[i], GUINT_TO_POINTER (i + 1));
		}
		self->n_names = n;
	}

	/* regions read under the old table are read again on demand; dirty
	 * ones hold unsaved records and stay as they are */
	drop = g_ptr_array_new_with_free_func (g_free);
	g_hash_table_iter_init (&iter, self->regions);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		if (!((Region *) value)->dirty)
			g_ptr_array_add (drop, g_memdup2 (key, sizeof (gint64)));
	}
	for (i = 0; i < drop->len; i++)
		g_hash_table_remove (self->regions, g_ptr_array_index (drop, i));
	g_mutex_unlock (&self->lock);
}

void
lrg_voxel_region_store_set_fallback_block (LrgVoxelRegionStore *self,
                                           guint16              id)
{
	g_return_if_fail (LRG_IS_VOXEL_REGION_STORE (self));

	g_mutex_lock (&self->lock);
	self->fallback = id;
	g_mutex_unlock (&self->lock);
}

guint16
lrg_voxel_region_store_get_fallback_block (LrgVoxelRegionStore *self)
{
	guint16 id;

	g_return_val_if_fail (LRG_IS_VOXEL_REGION_STORE (self), LRG_VOXEL_AIR);

	g_mutex_lock (&self->lock);
	id = self->fallback;
	g_mutex_unlock (&self->lock);
	return id;
}

void
lrg_voxel_region_store_set_strict_names (LrgVoxelRegionStore *self,
                                         gboolean             strict)
{
	g_return_if_fail (LRG_IS_VOXEL_REGION_STORE (self));

	g_mutex_lock (&self->lock);
	self->strict = strict;
	g_mutex_unlock (&self->lock);
}

gboolean
lrg_voxel_region_store_get_strict_names (LrgVoxelRegionStore *self)
{
	gboolean strict;

	g_return_val_if_fail (LRG_IS_VOXEL_REGION_STORE (self), FALSE);

	g_mutex_lock (&self->lock);
	strict = self->strict;
	g_mutex_unlock (&self->lock);
	return strict;
}

gboolean
lrg_voxel_region_store_save_chunk (LrgVoxelRegionStore  *self,
                                   gint                  cx,
                                   gint                  cy,
                                   gint                  cz,
                                   LrgVoxelChunk        *chunk,
                                   GError              **error)
{
	g_autoptr(GBytes) raw = NULL;
	Record *rec;
	Region *region;
	gint    r[3];
	guint   local;

	g_return_val_if_fail (LRG_IS_VOXEL_REGION_STORE (self), FALSE);
	g_return_val_if_fail (LRG_IS_VOXEL_CHUNK (chunk), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	/* serialize and compress outside the lock */
	raw = lrg_voxel_chunk_to_bytes (chunk, FALSE);
	rec = g_new0 (Record, 1);
	rec->compressed = compress_bytes (raw);
	rec->raw_len = (guint32) g_bytes_get_size (raw);

	split (cx, cy, cz, r, &local);
	g_mutex_lock (&self->lock);
	region = get_region_locked (self, r[0], r[1], r[2], error);
	if (region == NULL)
	{
		g_mutex_unlock (&self->lock);
		record_free (rec);
		return FALSE;
	}
	g_hash_table_replace (region->records, GUINT_TO_POINTER (local), rec);
	region->dirty = TRUE;
	g_mutex_unlock (&self->lock);
	return TRUE;
}

gboolean
lrg_voxel_region_store_forget_chunk (LrgVoxelRegionStore  *self,
                                     gint                  cx,
                                     gint                  cy,
                                     gint                  cz,
                                     GError              **error)
{
	Region *region;
	gint    r[3];
	guint   local;

	g_return_val_if_fail (LRG_IS_VOXEL_REGION_STORE (self), FALSE);

	split (cx, cy, cz, r, &local);
	g_mutex_lock (&self->lock);
	region = get_region_locked (self, r[0], r[1], r[2], error);
	if (region == NULL)
	{
		g_mutex_unlock (&self->lock);
		return FALSE;
	}
	if (g_hash_table_remove (region->records, GUINT_TO_POINTER (local)))
		region->dirty = TRUE;
	g_mutex_unlock (&self->lock);
	return TRUE;
}

gboolean
lrg_voxel_region_store_load_chunk_full (LrgVoxelRegionStore  *self,
                                        gint                  cx,
                                        gint                  cy,
                                        gint                  cz,
                                        LrgVoxelChunk       **out_chunk,
                                        gboolean             *out_remapped,
                                        GError              **error)
{
	g_autoptr(GBytes) compressed = NULL;
	g_autoptr(GBytes) raw = NULL;
	g_autofree guint16 *map = NULL;
	Record   copy;
	Region  *region;
	Record  *rec;
	guint32  raw_len = 0;
	guint    n_map = 0;
	gint     r[3];
	guint    local;

	g_return_val_if_fail (LRG_IS_VOXEL_REGION_STORE (self), FALSE);
	g_return_val_if_fail (out_chunk != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	*out_chunk = NULL;
	if (out_remapped != NULL)
		*out_remapped = FALSE;
	split (cx, cy, cz, r, &local);
	g_mutex_lock (&self->lock);
	region = get_region_locked (self, r[0], r[1], r[2], error);
	if (region == NULL)
	{
		g_mutex_unlock (&self->lock);
		return FALSE;
	}
	rec = g_hash_table_lookup (region->records, GUINT_TO_POINTER (local));
	if (rec != NULL)
	{
		compressed = g_bytes_ref (rec->compressed);
		raw_len = rec->raw_len;
		if (rec->foreign)
		{
			map = g_memdup2 (region->map, sizeof (guint16) * region->n_map);
			n_map = region->n_map;
		}
	}
	g_mutex_unlock (&self->lock);

	if (compressed == NULL)
		return TRUE;

	/* a record in the registry's ids: decode it */
	if (map == NULL)
	{
		raw = decompress_bytes (compressed, raw_len, error);
		if (raw == NULL)
			return FALSE;
		*out_chunk = lrg_voxel_chunk_new_from_bytes (raw, error);
		return *out_chunk != NULL;
	}

	/* a foreign record: remap it outside the lock, then swap the new
	 * record in, unless a save replaced the record meanwhile. The region
	 * is dirty: the next flush writes the new ids */
	copy.compressed = compressed;
	copy.raw_len = raw_len;
	copy.foreign = TRUE;
	rec = remap_record (&copy, map, n_map, out_chunk, error);
	if (rec == NULL)
		return FALSE;
	g_mutex_lock (&self->lock);
	region = get_region_locked (self, r[0], r[1], r[2], NULL);
	if (region != NULL)
	{
		Record *now = g_hash_table_lookup (region->records, GUINT_TO_POINTER (local));

		if (now != NULL && now->compressed == compressed)
		{
			g_hash_table_replace (region->records, GUINT_TO_POINTER (local), rec);
			rec = NULL;
			region->dirty = TRUE;
		}
	}
	g_mutex_unlock (&self->lock);
	if (rec != NULL)
		record_free (rec);
	if (out_remapped != NULL)
		*out_remapped = TRUE;
	return TRUE;
}

gboolean
lrg_voxel_region_store_load_chunk (LrgVoxelRegionStore  *self,
                                   gint                  cx,
                                   gint                  cy,
                                   gint                  cz,
                                   LrgVoxelChunk       **out_chunk,
                                   GError              **error)
{
	return lrg_voxel_region_store_load_chunk_full (self, cx, cy, cz, out_chunk, NULL, error);
}

gboolean
lrg_voxel_region_store_has_chunk (LrgVoxelRegionStore *self,
                                  gint                 cx,
                                  gint                 cy,
                                  gint                 cz)
{
	Region  *region;
	gboolean has;
	gint     r[3];
	guint    local;

	g_return_val_if_fail (LRG_IS_VOXEL_REGION_STORE (self), FALSE);

	split (cx, cy, cz, r, &local);
	g_mutex_lock (&self->lock);
	region = get_region_locked (self, r[0], r[1], r[2], NULL);
	has = (region != NULL) && g_hash_table_contains (region->records, GUINT_TO_POINTER (local));
	g_mutex_unlock (&self->lock);
	return has;
}

/* compare_regions:
 * Orders regions by coordinate for deterministic flushing. */
static gint
compare_regions (gconstpointer a,
                 gconstpointer b)
{
	const Region *ra = *(Region * const *) a;
	const Region *rb = *(Region * const *) b;

	if (ra->rz != rb->rz)
		return (ra->rz < rb->rz) ? -1 : 1;
	if (ra->ry != rb->ry)
		return (ra->ry < rb->ry) ? -1 : 1;
	if (ra->rx != rb->rx)
		return (ra->rx < rb->rx) ? -1 : 1;
	return 0;
}

gboolean
lrg_voxel_region_store_flush (LrgVoxelRegionStore  *self,
                              GError              **error)
{
	g_autoptr(GPtrArray) dirty = NULL;
	GHashTableIter iter;
	gpointer       value;
	gboolean       ok;
	guint          i;

	g_return_val_if_fail (LRG_IS_VOXEL_REGION_STORE (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	g_mutex_lock (&self->lock);
	dirty = g_ptr_array_new ();
	g_hash_table_iter_init (&iter, self->regions);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		Region *region = value;

		if (region->dirty)
			g_ptr_array_add (dirty, region);
	}
	g_ptr_array_sort (dirty, compare_regions);
	ok = TRUE;
	for (i = 0; i < dirty->len && ok; i++)
	{
		Region *region = g_ptr_array_index (dirty, i);

		ok = write_region (self, region, error);
		if (ok)
			region->dirty = FALSE;
	}
	g_mutex_unlock (&self->lock);
	return ok;
}

gboolean
lrg_voxel_region_store_save_world (LrgVoxelRegionStore  *self,
                                   LrgVoxelWorld        *world,
                                   GError              **error)
{
	g_autoptr(GArray) coords = NULL;
	guint i;

	g_return_val_if_fail (LRG_IS_VOXEL_REGION_STORE (self), FALSE);
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	coords = lrg_voxel_world_get_modified_chunks (world);
	for (i = 0; i + 2 < coords->len; i += 3)
	{
		gint cx = g_array_index (coords, gint, i);
		gint cy = g_array_index (coords, gint, i + 1);
		gint cz = g_array_index (coords, gint, i + 2);
		LrgVoxelChunk *chunk = lrg_voxel_world_get_chunk (world, cx, cy, cz);

		if (chunk == NULL)
			continue;
		if (!lrg_voxel_region_store_save_chunk (self, cx, cy, cz, chunk, error))
			return FALSE;
		lrg_voxel_world_set_chunk_modified (world, cx, cy, cz, FALSE);
	}
	return lrg_voxel_region_store_flush (self, error);
}

guint
lrg_voxel_region_store_get_stored_count (LrgVoxelRegionStore *self)
{
	GHashTableIter iter;
	gpointer       value;
	guint          n;

	g_return_val_if_fail (LRG_IS_VOXEL_REGION_STORE (self), 0);

	n = 0;
	g_mutex_lock (&self->lock);
	g_hash_table_iter_init (&iter, self->regions);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		n += g_hash_table_size (((Region *) value)->records);
	g_mutex_unlock (&self->lock);
	return n;
}

static gint
compare_triples (gconstpointer a,
                 gconstpointer b)
{
	const gint *x = a;
	const gint *y = b;
	guint i;

	/* (z, y, x) like the world's own ordering */
	for (i = 3; i > 0; i--)
		if (x[i - 1] != y[i - 1])
			return (x[i - 1] > y[i - 1]) ? 1 : -1;
	return 0;
}

GArray *
lrg_voxel_region_store_list_chunks (LrgVoxelRegionStore  *self,
                                    GError              **error)
{
	g_autoptr(GDir)   dir = NULL;
	g_autoptr(GArray) triples = g_array_new (FALSE, FALSE, sizeof (gint) * 3);
	GArray           *out;
	GHashTableIter    it;
	gpointer          value;
	const gchar      *name;
	guint             i;

	g_return_val_if_fail (LRG_IS_VOXEL_REGION_STORE (self), NULL);

	g_mutex_lock (&self->lock);
	/* every region file on disk is loaded into the table */
	dir = g_dir_open (self->directory, 0, NULL);
	while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
	{
		gint  r[3];
		gchar tail[8];

		if (sscanf (name, "r.%d.%d.%d.%7s", &r[0], &r[1], &r[2], tail) != 4 || strcmp (tail, "rvreg") != 0)
			continue;
		if (get_region_locked (self, r[0], r[1], r[2], error) == NULL)
		{
			g_mutex_unlock (&self->lock);
			return NULL;
		}
	}
	/* then every record of every region, file or memory */
	g_hash_table_iter_init (&it, self->regions);
	while (g_hash_table_iter_next (&it, NULL, &value))
	{
		Region        *region = value;
		GHashTableIter rit;
		gpointer       key;

		g_hash_table_iter_init (&rit, region->records);
		while (g_hash_table_iter_next (&rit, &key, NULL))
		{
			guint local = GPOINTER_TO_UINT (key);
			gint  c[3];

			c[0] = region->rx * LRG_VOXEL_REGION_SIZE + (gint) (local % LRG_VOXEL_REGION_SIZE);
			c[1] = region->ry * LRG_VOXEL_REGION_SIZE + (gint) ((local / LRG_VOXEL_REGION_SIZE) % LRG_VOXEL_REGION_SIZE);
			c[2] = region->rz * LRG_VOXEL_REGION_SIZE + (gint) (local / (LRG_VOXEL_REGION_SIZE * LRG_VOXEL_REGION_SIZE));
			g_array_append_val (triples, c);
		}
	}
	g_mutex_unlock (&self->lock);
	g_array_sort (triples, compare_triples);
	out = g_array_sized_new (FALSE, FALSE, sizeof (gint), triples->len * 3);
	for (i = 0; i < triples->len; i++)
		g_array_append_vals (out, &g_array_index (triples, gint, i * 3), 3);
	return out;
}

