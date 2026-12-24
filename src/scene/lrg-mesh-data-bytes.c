/* lrg-mesh-data-bytes.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshData as bytes and .rmesh files.
 *
 * All numbers are little endian.  After the header come the submeshes, the
 * names of the material slots and the arrays.  An array is stored exactly:
 * XORed with that of the base mesh when there is one, indices as steps
 * otherwise, then byte 0 of every number, byte 1 and so on, which zlib can
 * shrink.  What did not change is all zeros and takes next to nothing.
 */

#include "config.h"

#include <gio/gio.h>
#include <math.h>
#include <string.h>

#include "lrg-mesh-data-bytes-private.h"
#include "lrg-mesh-data-private.h"

#define MAGIC "LRGMESH1"
#define MAGIC_SIZE (8)
#define FLAG_BASE   (1u << 0)
#define FLAG_SMOOTH (1u << 1)
#define FLAG_PLAIN  (1u << 2)   /* arrays as they are in memory, for this machine alone */
#define NO_STRING   (G_MAXUINT32)

/* zlib cannot shrink more than this, so a size that claims it is a lie */
#define MAX_RATIO (1100)

/* What all arrays together may unpack to: FAIR_RATIO times what they take in
 * the file, and beyond that VERTEX_BUDGET bytes for each vertex and triangle
 * the header declares.  Constant data shrinks much further than FAIR_RATIO,
 * but a mesh has only so much of it. */
#define FAIR_RATIO (64)
#define VERTEX_BUDGET (1024)
#define SMALL_BUDGET (1024 * 1024)
#define MAX_ARRAYS (1024)
#define MAX_SUBMESHES (65536)

typedef enum
{
	KIND_ATTRIBUTE,
	KIND_LAYER,
	KIND_INDICES,
	KIND_NUMBERS
} ArrayKind;

/* ==========================================================================
 * Writing
 * ========================================================================== */

static void
put_u32 (GByteArray *out,
         guint32     value)
{
	value = GUINT32_TO_LE (value);
	g_byte_array_append (out, (const guint8 *) &value, sizeof value);
}

static void
put_string (GByteArray  *out,
            const gchar *text)
{
	put_u32 (out, text != NULL ? (guint32) strlen (text) : NO_STRING);
	if (text != NULL)
		g_byte_array_append (out, (const guint8 *) text, (guint) strlen (text));
}

/* Runs all of @data through a converter that knows the size of the result,
 * or, with @size 0, finds it out. */
static guint8 *
convert (GConverter    *converter,
         const guint8  *data,
         gsize          length,
         gsize          size,
         gsize         *out_length,
         GError       **error)
{
	gsize              room = size > 0 ? size : length / 4 + 1024;
	g_autofree guint8 *out = (guint8 *) g_malloc (room);
	gsize              done = 0;
	gsize              taken = 0;

	for (;;)
	{
		gsize            read = 0;
		gsize            written = 0;
		GConverterResult result;

		if (done == room)
		{
			if (size > 0)
			{
				g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID, "an array is too long");
				return NULL;
			}
			room *= 2;
			out = (guint8 *) g_realloc (out, room);
		}
		result = g_converter_convert (converter, data + taken, length - taken, out + done, room - done,
		                              G_CONVERTER_INPUT_AT_END, &read, &written, error);
		if (result == G_CONVERTER_ERROR)
			return NULL;
		taken += read;
		done += written;
		if (result == G_CONVERTER_FINISHED)
			break;
		if (read == 0 && written == 0)
		{
			g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID, "an array is broken");
			return NULL;
		}
	}
	*out_length = done;
	return (guint8 *) g_steal_pointer (&out);
}

/* Byte plane @b of number @i is at b * n + i. */
static guint8 *
shuffle (const guint8 *data,
         gsize         n,
         guint         width,
         gboolean      back)
{
	guint8 *out = (guint8 *) g_malloc (MAX (n * width, 1));
	gsize   i;
	guint   b;

	for (b = 0; b < width; b++)
		for (i = 0; i < n; i++)
		{
			/* the lowest byte first, on any machine */
			gsize at = i * width + (G_BYTE_ORDER == G_LITTLE_ENDIAN ? b : width - 1 - b);

			if (back)
				out[at] = data[b * n + i];
			else
				out[b * n + i] = data[at];
		}
	return out;
}

/* XORs @data with @base, or turns indices into steps or back. */
static void
relate (guint8       *data,
        const guint8 *base,
        gsize         size,
        ArrayKind     kind,
        gboolean      back)
{
	gsize i;

	if (base != NULL)
	{
		for (i = 0; i < size; i++)
			data[i] ^= base[i];
		return;
	}
	if (kind == KIND_INDICES)
	{
		guint32 *numbers = (guint32 *) (gpointer) data;
		guint32  last = 0;

		for (i = 0; i < size / 4; i++)
		{
			guint32 now = numbers[i];

			numbers[i] = back ? now + last : now - last;
			last = back ? numbers[i] : now;
		}
	}
}

static guint64
unpack_budget (guint64 n_vertices,
               guint64 n_triangles)
{
	return SMALL_BUDGET + (n_vertices + n_triangles) * VERTEX_BUDGET;
}

/* Takes an array of @size bytes, packed into @packed, out of the budget. */
static gboolean
spend (guint64 *budget,
       gsize    size,
       gsize    packed)
{
	if (size <= (guint64) packed * FAIR_RATIO)
		return TRUE;
	if (size > *budget)
		return FALSE;
	*budget -= size;
	return TRUE;
}

static void
put_array (GByteArray    *out,
           guint64       *budget,
           ArrayKind      kind,
           const gchar   *name,
           guint          n_components,
           guint          width,
           gfloat         standard,
           gconstpointer  data,
           gconstpointer  base,
           gsize          n,
           gboolean       plain)
{
	g_autoptr(GConverter) zlib = G_CONVERTER (g_zlib_compressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB, 5));
	g_autofree guint8    *work = NULL;
	g_autofree guint8    *planes = NULL;
	g_autofree guint8    *packed = NULL;
	guint32               bits;
	gsize                 length = n * width;

	if (!plain)
	{
		work = (guint8 *) g_memdup2 (data, MAX (n * width, 1));
		relate (work, (const guint8 *) base, n * width, kind, FALSE);
		planes = shuffle (work, n, width, FALSE);
		/* cannot fail: there is always room */
		packed = convert (zlib, planes, n * width, 0, &length, NULL);
		if (!spend (budget, n * width, length))
		{
			/* a reader would refuse it: store it as it is */
			g_autoptr(GConverter) store = G_CONVERTER (g_zlib_compressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB, 0));

			g_free (packed);
			packed = convert (store, planes, n * width, 0, &length, NULL);
		}
	}
	memcpy (&bits, &standard, sizeof bits);
	put_u32 (out, kind);
	put_string (out, name);
	put_u32 (out, n_components);
	put_u32 (out, width);
	put_u32 (out, bits);
	put_u32 (out, (guint32) n);
	put_u32 (out, (guint32) length);
	if (length > 0)
		g_byte_array_append (out, plain ? (const guint8 *) data : packed, (guint) length);
}

static guint64
hash_words (guint64       hash,
            gconstpointer data,
            gsize         n_bytes)
{
	const guint32 *words = (const guint32 *) data;
	gsize          i;

	for (i = 0; i < n_bytes / 4; i++)
		hash = (hash ^ words[i]) * G_GUINT64_CONSTANT (0x100000001b3);
	return hash;
}

/* A number that is only equal for the same mesh: everything a difference is
 * taken from, since it means nothing with other numbers. */
static guint64
hash_mesh (const LrgMeshData *mesh)
{
	guint64 hash = G_GUINT64_CONSTANT (0xcbf29ce484222325);
	guint   i;

	hash = hash_words (hash, mesh->indices, mesh->n_indices * 4);
	for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
		if (mesh->attrs[i] != NULL)
			hash = hash_words (hash ^ (i + 1), mesh->attrs[i],
			                   mesh->n_vertices * _lrg_mesh_attribute_stride ((LrgMeshAttribute) i));
	for (i = 0; i < mesh->layers->len; i++)
	{
		const LrgMeshLayer *layer = (const LrgMeshLayer *) g_ptr_array_index (mesh->layers, i);

		hash = hash_words (hash ^ g_str_hash (layer->name), layer->data,
		                   (gsize) mesh->n_vertices * layer->n_components * 4);
	}
	return hash ^ mesh->n_vertices;
}

static GBytes *
encode (const LrgMeshData    *mesh,
        const LrgMeshData    *base,
        gboolean              normals,
        const LrgMeshNumbers *numbers,
        guint                 n_numbers,
        gboolean              plain)
{
	GByteArray *out = g_byte_array_new ();
	guint64     budget = unpack_budget (mesh->n_vertices, mesh->n_indices / 3);
	guint64     hash = base != NULL ? hash_mesh (base) : 0;
	gboolean    same_vertices = base != NULL && base->n_vertices == mesh->n_vertices;
	guint       n_arrays = n_numbers + mesh->layers->len + 1;
	guint       i;

	for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
		n_arrays += mesh->attrs[i] != NULL && mesh->n_vertices > 0 && (normals || i != LRG_MESH_ATTRIBUTE_NORMAL);
	g_byte_array_append (out, (const guint8 *) MAGIC, MAGIC_SIZE);
	put_u32 (out, (base != NULL ? FLAG_BASE : 0) | (mesh->smooth ? FLAG_SMOOTH : 0) |
	              (plain ? FLAG_PLAIN : 0));
	put_u32 (out, mesh->n_vertices);
	put_u32 (out, (guint32) (mesh->n_indices / 3));
	put_u32 (out, (guint32) hash);
	put_u32 (out, (guint32) (hash >> 32));

	put_u32 (out, mesh->submeshes != NULL ? mesh->submeshes->len : 0);
	for (i = 0; mesh->submeshes != NULL && i < mesh->submeshes->len; i++)
	{
		const LrgMeshSubmesh *submesh = &g_array_index (mesh->submeshes, LrgMeshSubmesh, i);

		put_string (out, submesh->name);
		put_u32 (out, submesh->slot);
		put_u32 (out, (guint32) (submesh->count / 3));
	}
	put_u32 (out, mesh->slots->len);
	for (i = 0; i < mesh->slots->len; i++)
		put_string (out, (const gchar *) g_ptr_array_index (mesh->slots, i));

	put_u32 (out, n_arrays);
	for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
	{
		guint             n = _lrg_mesh_attribute_components ((LrgMeshAttribute) i);
		g_autofree gchar *name = g_strdup_printf ("%u", i);

		if (mesh->attrs[i] != NULL && mesh->n_vertices > 0 && (normals || i != LRG_MESH_ATTRIBUTE_NORMAL))
			put_array (out, &budget, KIND_ATTRIBUTE, name, n,
			           (guint) (_lrg_mesh_attribute_stride ((LrgMeshAttribute) i) / n), 0.0f, mesh->attrs[i],
			           same_vertices ? base->attrs[i] : NULL, (gsize) mesh->n_vertices * n, plain);
	}
	for (i = 0; i < mesh->layers->len; i++)
	{
		const LrgMeshLayer *layer = (const LrgMeshLayer *) g_ptr_array_index (mesh->layers, i);
		const LrgMeshLayer *other = same_vertices ? _lrg_mesh_data_find_layer (base, layer->name) : NULL;

		put_array (out, &budget, KIND_LAYER, layer->name, layer->n_components, 4, layer->default_value, layer->data,
		           other != NULL && other->n_components == layer->n_components ? other->data : NULL,
		           (gsize) mesh->n_vertices * layer->n_components, plain);
	}
	put_array (out, &budget, KIND_INDICES, NULL, 3, 4, 0.0f, mesh->indices,
	           base != NULL && base->n_indices == mesh->n_indices ? base->indices : NULL, mesh->n_indices, plain);
	for (i = 0; i < n_numbers; i++)
		put_array (out, &budget, KIND_NUMBERS, numbers[i].name, 1, 4, 0.0f, numbers[i].numbers, NULL,
		           numbers[i].n, plain);
	return g_byte_array_free_to_bytes (out);
}

GBytes *
_lrg_mesh_data_encode (const LrgMeshData    *mesh,
                       const LrgMeshData    *base,
                       gboolean              normals,
                       const LrgMeshNumbers *numbers,
                       guint                 n_numbers)
{
	return encode (mesh, base, normals, numbers, n_numbers, FALSE);
}

GBytes *
_lrg_mesh_data_encode_plain (const LrgMeshData    *mesh,
                             const LrgMeshNumbers *numbers,
                             guint                 n_numbers)
{
	return encode (mesh, NULL, TRUE, numbers, n_numbers, TRUE);
}

/* ==========================================================================
 * Reading
 * ========================================================================== */

typedef struct
{
	const guint8  *data;
	gsize          left;
	guint64        budget;     /* what arrays may still unpack to */
	GError       **error;
	gboolean       failed;
} Reader;

static gboolean
broken (Reader      *reader,
        const gchar *what)
{
	if (!reader->failed)
		g_set_error (reader->error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID, "not mesh data: %s", what);
	reader->failed = TRUE;
	return FALSE;
}

static guint32
get_u32 (Reader *reader)
{
	guint32 value = 0;

	if (reader->left < 4)
	{
		broken (reader, "it ends too early");
		return 0;
	}
	memcpy (&value, reader->data, 4);
	reader->data += 4;
	reader->left -= 4;
	return GUINT32_FROM_LE (value);
}

static gchar *
get_string (Reader *reader)
{
	guint32 length = get_u32 (reader);
	gchar  *text;

	if (reader->failed || length == NO_STRING)
		return NULL;
	if (length > reader->left || !g_utf8_validate_len ((const gchar *) reader->data, length, NULL))
	{
		broken (reader, "a name");
		return NULL;
	}
	text = g_strndup ((const gchar *) reader->data, length);
	reader->data += length;
	reader->left -= length;
	return text;
}

/* Reads one array into the mesh, or into @numbers. */
static gboolean
get_array (Reader            *reader,
           LrgMeshData       *mesh,
           const LrgMeshData *base,
           guint              n_vertices,
           gsize              n_indices,
           GHashTable        *numbers,
           gboolean           plain)
{
	g_autoptr(GConverter) zlib = NULL;
	g_autofree guint8    *planes = NULL;
	g_autofree guint8    *data = NULL;
	guint32               kind = get_u32 (reader);
	g_autofree gchar     *name = get_string (reader);
	guint32               n_components = get_u32 (reader);
	guint32               width = get_u32 (reader);
	guint32               bits = get_u32 (reader);
	guint32               n = get_u32 (reader);
	guint32               packed = get_u32 (reader);
	gconstpointer         other = NULL;
	gsize                 length = 0;
	gsize                 size;
	guint                 attribute = 0;

	if (reader->failed)
		return FALSE;
	size = (gsize) n * width;
	if (packed > reader->left || (width != 2 && width != 4) || size > (gsize) packed * MAX_RATIO ||
	    (plain && size != packed))
		return broken (reader, "the size of an array");
	if (!plain && !spend (&reader->budget, size, packed))
		return broken (reader, "its arrays unpack to far more than its vertices and triangles need");
	switch (kind)
	{
	case KIND_ATTRIBUTE:
		attribute = name != NULL ? (guint) (name[0] - '0') : G_MAXUINT;
		if (attribute >= LRG_MESH_N_ATTRIBUTES || name[1] != '\0' ||
		    n_components != _lrg_mesh_attribute_components ((LrgMeshAttribute) attribute) ||
		    (gsize) width * n_components != _lrg_mesh_attribute_stride ((LrgMeshAttribute) attribute) ||
		    n != (guint64) n_vertices * n_components)
			return broken (reader, "an attribute");
		if (base != NULL && base->n_vertices == n_vertices)
			other = base->attrs[attribute];
		break;
	case KIND_LAYER:
	{
		const LrgMeshLayer *layer;

		if (name == NULL || n_components < 1 || n_components > 4 || width != 4 ||
		    n != (guint64) n_vertices * n_components || _lrg_mesh_data_find_layer (mesh, name) != NULL)
			return broken (reader, "a layer");
		layer = base != NULL && base->n_vertices == n_vertices ? _lrg_mesh_data_find_layer (base, name) : NULL;
		if (layer != NULL && layer->n_components == n_components)
			other = layer->data;
		break;
	}
	case KIND_INDICES:
		if (n != n_indices || width != 4)
			return broken (reader, "the triangles");
		if (base != NULL && base->n_indices == n_indices)
			other = base->indices;
		break;
	case KIND_NUMBERS:
		if (name == NULL || width != 4)
			return broken (reader, "a list of numbers");
		break;
	default:
		return broken (reader, "an unknown array");
	}

	if (plain)
	{
		data = (guint8 *) g_malloc (MAX (size, 1));
		memcpy (data, reader->data, size);
	}
	else
	{
		zlib = G_CONVERTER (g_zlib_decompressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB));
		/* one byte more, so that data that is too long shows */
		planes = convert (zlib, reader->data, packed, size + 1, &length, NULL);
		if (planes == NULL || length != size)
			return broken (reader, "the contents of an array");
		data = shuffle (planes, n, width, TRUE);
		relate (data, (const guint8 *) other, size, (ArrayKind) kind, TRUE);
	}
	reader->data += packed;
	reader->left -= packed;

	if (kind == KIND_ATTRIBUTE && n > 0)
	{
		if (width == 4)
		{
			const gfloat *values = (const gfloat *) (gconstpointer) data;
			gsize         i;

			for (i = 0; i < n; i++)
				if (!isfinite (values[i]))
					return broken (reader, "a number that is not one");
		}
		memcpy (_lrg_mesh_data_ensure_attribute (mesh, (LrgMeshAttribute) attribute), data, size);
	}
	else if (kind == KIND_LAYER)
	{
		gfloat standard;

		memcpy (&standard, &bits, sizeof standard);
		if (!isfinite (standard))
			return broken (reader, "a layer");
		lrg_mesh_data_add_layer (mesh, name, n_components, standard);
		if (n > 0)
			memcpy (lrg_mesh_data_edit_layer (mesh, name), data, size);
	}
	else if (kind == KIND_INDICES)
	{
		const guint32 *indices = (const guint32 *) (gconstpointer) data;
		gsize          i;

		for (i = 0; i < n; i++)
			if (indices[i] >= n_vertices)
				return broken (reader, "a triangle without its vertex");
		lrg_mesh_data_set_indices (mesh, indices, n);
	}
	else if (kind == KIND_NUMBERS && numbers != NULL)
	{
		GArray *array = g_array_sized_new (FALSE, FALSE, sizeof (guint32), MAX (n, 1));

		g_array_append_vals (array, data, n);
		g_hash_table_insert (numbers, g_strdup (name), array);
	}
	return TRUE;
}

LrgMeshData *
_lrg_mesh_data_decode (GBytes             *bytes,
                       const LrgMeshData  *base,
                       GHashTable        **out_numbers,
                       GError            **error)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	g_autoptr(GHashTable)  numbers = NULL;
	g_autoptr(GArray)      counts = NULL;
	g_autoptr(GPtrArray)   names = NULL;
	Reader                 reader;
	guint32                flags;
	guint32                n_vertices;
	guint32                n_triangles;
	guint32                n;
	guint64                hash;
	guint64                total = 0;
	guint32                i;

	reader.data = (const guint8 *) g_bytes_get_data (bytes, &reader.left);
	reader.budget = 0;
	reader.error = error;
	reader.failed = FALSE;
	if (reader.left < MAGIC_SIZE || memcmp (reader.data, MAGIC, MAGIC_SIZE) != 0)
	{
		broken (&reader, "an unknown format");
		return NULL;
	}
	reader.data += MAGIC_SIZE;
	reader.left -= MAGIC_SIZE;
	flags = get_u32 (&reader);
	n_vertices = get_u32 (&reader);
	n_triangles = get_u32 (&reader);
	hash = get_u32 (&reader);
	hash |= (guint64) get_u32 (&reader) << 32;
	if (reader.failed)
		return NULL;
	/* positions and triangles must be somewhere in the rest */
	if (n_triangles > G_MAXINT / 3 || n_vertices > G_MAXINT / 3 ||
	    ((guint64) n_vertices + n_triangles) * 12 > (guint64) reader.left * MAX_RATIO)
	{
		broken (&reader, "its size");
		return NULL;
	}
	reader.budget = unpack_budget (n_vertices, n_triangles);
	if (flags & FLAG_BASE)
	{
		if (base == NULL || hash_mesh (base) != hash)
		{
			g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
			                     "this is the difference from another mesh than the one given");
			return NULL;
		}
	}
	else
		base = NULL;

	n = get_u32 (&reader);
	if (n > MAX_SUBMESHES)
	{
		broken (&reader, "too many submeshes");
		return NULL;
	}
	counts = g_array_new (FALSE, FALSE, 2 * sizeof (guint32));
	names = g_ptr_array_new_with_free_func (g_free);
	for (i = 0; i < n && !reader.failed; i++)
	{
		guint32 submesh[2];

		g_ptr_array_add (names, get_string (&reader));
		submesh[0] = get_u32 (&reader);
		submesh[1] = get_u32 (&reader);
		if (submesh[0] > LRG_MESH_MAX_MATERIAL_SLOT)
			broken (&reader, "a material slot");
		total += submesh[1];
		g_array_append_vals (counts, submesh, 1);
	}
	if (!reader.failed && n > 0 && total != n_triangles)
		broken (&reader, "the submeshes");
	n = get_u32 (&reader);
	if (n > LRG_MESH_MAX_MATERIAL_SLOT + 1)
		broken (&reader, "too many material slots");
	for (i = 0; i < n && !reader.failed; i++)
	{
		g_autofree gchar *name = get_string (&reader);

		/* a slot without a name exists too: submeshes count on it */
		lrg_mesh_data_set_material_slot_name (mesh, i, name);
	}
	for (i = 0; i < counts->len && !reader.failed; i++)
	{
		guint32 slot = ((const guint32 *) (gpointer) counts->data)[(gsize) i * 2];

		if (slot >= mesh->slots->len)
			lrg_mesh_data_set_material_slot_name (mesh, slot, NULL);
	}

	_lrg_mesh_data_resize_vertices (mesh, n_vertices);
	numbers = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, (GDestroyNotify) g_array_unref);
	n = get_u32 (&reader);
	if (n > MAX_ARRAYS)
		broken (&reader, "too many arrays");
	for (i = 0; i < n && !reader.failed; i++)
		get_array (&reader, mesh, base, n_vertices, (gsize) n_triangles * 3, numbers, (flags & FLAG_PLAIN) != 0);
	if (!reader.failed && mesh->n_indices != (gsize) n_triangles * 3)
		broken (&reader, "no triangles");
	if (reader.failed)
		return NULL;

	if (counts->len > 0)
	{
		gsize first = 0;

		mesh->submeshes = g_array_new (FALSE, TRUE, sizeof (LrgMeshSubmesh));
		g_array_set_clear_func (mesh->submeshes, _lrg_mesh_submesh_clear);
		for (i = 0; i < counts->len; i++)
		{
			const guint32 *from = &((const guint32 *) (gpointer) counts->data)[(gsize) i * 2];
			LrgMeshSubmesh submesh;

			submesh.name = g_strdup ((const gchar *) g_ptr_array_index (names, i));
			submesh.slot = from[0];
			submesh.first = first;
			submesh.count = (gsize) from[1] * 3;
			first += submesh.count;
			g_array_append_val (mesh->submeshes, submesh);
		}
	}
	lrg_mesh_data_set_smooth (mesh, (flags & FLAG_SMOOTH) != 0);
	if (out_numbers != NULL)
		*out_numbers = (GHashTable *) g_steal_pointer (&numbers);
	return (LrgMeshData *) g_steal_pointer (&mesh);
}

/* ==========================================================================
 * Public
 * ========================================================================== */

GBytes *
lrg_mesh_data_to_bytes (const LrgMeshData *self)
{
	g_return_val_if_fail (self != NULL, NULL);

	return _lrg_mesh_data_encode (self, NULL, TRUE, NULL, 0);
}

LrgMeshData *
lrg_mesh_data_new_from_bytes (GBytes  *bytes,
                              GError **error)
{
	g_return_val_if_fail (bytes != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return _lrg_mesh_data_decode (bytes, NULL, NULL, error);
}

gboolean
lrg_mesh_data_save_to_file (const LrgMeshData  *self,
                            const gchar        *path,
                            GError            **error)
{
	g_autoptr(GBytes) bytes = NULL;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	bytes = lrg_mesh_data_to_bytes (self);
	return g_file_set_contents (path, (const gchar *) g_bytes_get_data (bytes, NULL),
	                            (gssize) g_bytes_get_size (bytes), error);
}

LrgMeshData *
lrg_mesh_data_new_from_file (const gchar  *path,
                             GError      **error)
{
	g_autoptr(GBytes) bytes = NULL;
	LrgMeshData      *mesh;
	gchar            *contents = NULL;
	gsize             length = 0;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &contents, &length, error))
		return NULL;
	bytes = g_bytes_new_take (contents, length);
	mesh = lrg_mesh_data_new_from_bytes (bytes, error);
	if (mesh == NULL)
		g_prefix_error (error, "%s: ", path);
	return mesh;
}
