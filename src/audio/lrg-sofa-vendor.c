/* lrg-sofa-vendor.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The one translation unit that compiles the vendored reader of libmysofa
 * 1.3.5 by Christian Hoene, Symonics GmbH (BSD-3-Clause,
 * https://github.com/hoene/libmysofa; files, checksums and license are
 * recorded in docs/modules/audio/hrtf-profiles.org and
 * src/audio/vendor/libmysofa/, with the few lines changed in libregnum.patch).  Its directory is on the -isystem path for
 * this file only (Makefile), and it is compiled as gnu99, which they are
 * written in.
 *
 * A SOFA file comes from anywhere, and the reader trusts what it reads: on
 * its error paths it leaves things half freed, and it counts as far as a file
 * tells it to.  So it runs in a cage:
 *
 *  - its memory comes from an arena.  free() gives nothing back before the end,
 *    so that nothing can be used after it, or freed twice, or leak;
 *  - what it takes and what it does is counted, and how deep it is in calls of
 *    itself.  Past a limit it is left with longjmp(), which is safe because all
 *    it holds is in the arena;
 *  - chunks are inflated with GIO, so that zlib is no dependency of ours.
 */

#include "config.h"

#include <ctype.h>
#include <errno.h>
#include <float.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <gio/gio.h>

#include "lrg-sofa-private.h"

/* ==========================================================================
 * The cage
 * ========================================================================== */

/* all measured heads known are below a tenth of it */
#define MOST_MEMORY ((gsize) 1 << 30)
/* bytes looked at; a call counts as some, for a file can ask for calls that
 * read nothing */
#define MOST_WORK   ((guint64) 1 << 32)
#define CALL_WORK   (64u)
/* bytes of stack: a type may be made of types.  Threads have as little as 512 KB */
#define MOST_STACK  ((gsize) 192 * 1024)

typedef union _Piece Piece;

union _Piece
{
	struct
	{
		Piece *next;
		gsize  size;
	} of;
	long double align;
	gpointer    align_too;
};

typedef struct
{
	Piece       *pieces;
	gsize        memory;
	guint64      work;
	const gchar *stack;      /* where it was entered */
	const gchar *problem;
	jmp_buf      out;
} Cage;

static GPrivate the_cage;

static G_NORETURN void
cage_leave (Cage        *cage,
            const gchar *problem)
{
	cage->problem = problem;
	longjmp (cage->out, 1);
}

static void
cage_work (guint64 amount)
{
	Cage        *cage = (Cage *) g_private_get (&the_cage);
	const gchar *here = (const gchar *) __builtin_frame_address (0);

	if ((gsize) ABS (cage->stack - here) > MOST_STACK)
		cage_leave (cage, "it is damaged: something in it is made of itself");
	cage->work += amount;
	if (cage->work > MOST_WORK)
		cage_leave (cage, "it is damaged: reading it would not end");
}

static void *
cage_malloc (size_t size)
{
	Cage  *cage = (Cage *) g_private_get (&the_cage);
	Piece *piece;

	if (size > MOST_MEMORY || cage->memory + size > MOST_MEMORY)
		cage_leave (cage, "it is damaged, or larger than any head: it asks for more than 1 GB");
	/* zeros: the reader does not set everything it looks at */
	piece = (Piece *) g_try_malloc0 (sizeof (Piece) + size);
	if (piece == NULL)
		cage_leave (cage, "there is not enough memory");
	cage->memory += size + sizeof (Piece);
	cage_work (size / 8u);
	piece->of.next = cage->pieces;
	piece->of.size = size;
	cage->pieces = piece;
	return piece + 1;
}

static void *
cage_calloc (size_t n,
             size_t size)
{
	if (size != 0 && n > MOST_MEMORY / size)
		return cage_malloc (MOST_MEMORY + 1u);
	return cage_malloc (n * size);
}

static void *
cage_realloc (void   *old,
              size_t  size)
{
	void *fresh;

	if (old == NULL)
		return cage_malloc (size);
	if (size <= ((Piece *) old - 1)->of.size)
		return old;
	fresh = cage_malloc (size);
	memcpy (fresh, old, ((Piece *) old - 1)->of.size);
	return fresh;
}

static void
cage_free (void *old)
{
	(void) old;
}

static void
cage_empty (Cage *cage)
{
	while (cage->pieces != NULL)
	{
		Piece *piece = cage->pieces;

		cage->pieces = piece->of.next;
		g_free (piece);
	}
}

/* ==========================================================================
 * libmysofa
 * ========================================================================== */

/* names that others could have too */
#define btreeFree        _lrg_sofa_btree_free
#define btreeRead        _lrg_sofa_btree_read
#define dataobjectFree   _lrg_sofa_dataobject_free
#define dataobjectRead   _lrg_sofa_dataobject_read
#define fractalheapFree  _lrg_sofa_fractalheap_free
#define fractalheapRead  _lrg_sofa_fractalheap_read
#define gcolFree         _lrg_sofa_gcol_free
#define gcolRead         _lrg_sofa_gcol_read
#define gunzip           _lrg_sofa_gunzip
#define load             _lrg_sofa_load
#define mysofa_free      _lrg_sofa_mysofa_free
#define mysofa_getc      _lrg_sofa_mysofa_getc
#define mysofa_getversion _lrg_sofa_mysofa_getversion
#define mysofa_load      _lrg_sofa_mysofa_load
#define mysofa_load_data _lrg_sofa_mysofa_load_data
#define mysofa_read      _lrg_sofa_mysofa_read
#define mysofa_seek      _lrg_sofa_mysofa_seek
#define mysofa_strdup    _lrg_sofa_mysofa_strdup
#define mysofa_tell      _lrg_sofa_mysofa_tell
#define readData         _lrg_sofa_read_data
#define readDataDim      _lrg_sofa_read_data_dim
#define readDataVar      _lrg_sofa_read_data_var
#define readValue        _lrg_sofa_read_value
#define superblockFree   _lrg_sofa_superblock_free
#define superblockRead   _lrg_sofa_superblock_read
#define superblockRead0or1 _lrg_sofa_superblock_read_0_or_1
#define superblockRead2or3 _lrg_sofa_superblock_read_2_or_3
#define treeRead         _lrg_sofa_tree_read
#define validAddress     _lrg_sofa_valid_address

/* its portable_endian.h brings windows.h along */
#define PORTABLE_ENDIAN_H__
#undef le64toh
#define le64toh(x) GUINT64_FROM_LE (x)

#undef malloc
#undef calloc
#undef realloc
#undef free
#define malloc(size)       cage_malloc (size)
#define calloc(n, size)    cage_calloc (n, size)
#define realloc(old, size) cage_realloc (old, size)
#define free(old)          cage_free (old)

#pragma GCC visibility push(hidden)

#include <hdf/reader.h>

/* used in one file only, and not static there */
struct MYSOFA_HRTF * load              (struct READER *reader, int *err);
int                  readData          (struct READER *reader, struct DATAOBJECT *da, struct DATATYPE *dt, struct DATASPACE *ds);
int                  readDataDim       (struct READER *reader, struct DATAOBJECT *da, struct DATATYPE *dt, struct DATASPACE *ds, int dim);
int                  readDataVar       (struct READER *reader, struct DATAOBJECT *data, struct DATATYPE *dt, struct DATASPACE *ds);
int                  superblockRead0or1 (struct READER *reader, struct SUPERBLOCK *superblock, int version);
int                  superblockRead2or3 (struct READER *reader, struct SUPERBLOCK *superblock);

/* the arena gives everything back; one of these calls itself as often as a file
 * has entries */
#undef gcolFree
#undef superblockFree
#define gcolFree(list)                (void) (list)
#define superblockFree(reader, block) (void) (block)

#include <hrtf/reader.c>

#undef gcolFree
#undef superblockFree
#define gcolFree       _lrg_sofa_gcol_free
#define superblockFree _lrg_sofa_superblock_free

/* Everything but reader.c goes through these: a loop that a file made endless
 * ends here.  A macro is not expanded again within itself. */
#undef readValue
#undef mysofa_getc
#undef mysofa_read
#undef mysofa_seek
#undef mysofa_tell
#define readValue(reader, size)       (cage_work (CALL_WORK), _lrg_sofa_read_value (reader, size))
#define mysofa_getc(reader)           (cage_work (CALL_WORK), _lrg_sofa_mysofa_getc (reader))
#define mysofa_read(reader, to, size) (cage_work (CALL_WORK + (guint64) (size)), _lrg_sofa_mysofa_read (reader, to, size))
#define mysofa_seek(reader, to, from) (cage_work (CALL_WORK), _lrg_sofa_mysofa_seek (reader, to, from))
#define mysofa_tell(reader)           (cage_work (CALL_WORK), _lrg_sofa_mysofa_tell (reader))

#include <hdf/btree.c>
#include <hdf/dataobject.c>
#include <hdf/fractalhead.c>
#include <hdf/gcol.c>
#include <hdf/superblock.c>

#pragma GCC visibility pop

#undef malloc
#undef calloc
#undef realloc
#undef free

/* in one of its files that is not needed otherwise */
char *
mysofa_strdup (const char *text)
{
	const size_t size = strlen (text) + 1u;

	return (char *) memcpy (cage_malloc (size), text, size);
}

/* In place of its gunzip.c.  @out has room for *@outlen bytes. */
int
gunzip (int   inlen,
        char *in,
        int  *outlen,
        char *out)
{
	g_autoptr(GZlibDecompressor) inflate = NULL;
	gsize                        used = 0;
	gsize                        made = 0;
	gboolean                     bad = FALSE;

	if (inlen < 0 || *outlen < 0)
		return MYSOFA_INVALID_FORMAT;
	/* before there is an object that a jump would leave behind */
	cage_work ((guint64) inlen + (guint64) *outlen);
	inflate = g_zlib_decompressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB);
	while (made < (gsize) *outlen)
	{
		gsize            read = 0;
		gsize            written = 0;
		GConverterResult result;

		result = g_converter_convert (G_CONVERTER (inflate), in + used, (gsize) inlen - used, out + made, (gsize) *outlen - made,
		                              G_CONVERTER_INPUT_AT_END, &read, &written, NULL);
		used += read;
		made += written;
		if (result == G_CONVERTER_FINISHED)
			break;
		if (result == G_CONVERTER_ERROR || (read == 0 && written == 0))
		{
			bad = TRUE;
			break;
		}
	}
	*outlen = (int) made;
	return bad ? MYSOFA_INVALID_FORMAT : MYSOFA_OK;
}

/* ==========================================================================
 * Out of the cage
 * ========================================================================== */

static gchar *
attribute_of (const struct MYSOFA_ATTRIBUTE *list,
              const gchar                   *name)
{
	for (; list != NULL; list = list->next)
		if (list->name != NULL && list->value != NULL && strcmp (list->name, name) == 0)
			return g_utf8_make_valid (list->value, -1);
	return NULL;
}

static gfloat *
values_of (const struct MYSOFA_ARRAY *array,
           gsize                     *n)
{
	*n = array->values != NULL ? array->elements : 0;
	return *n != 0 ? (gfloat *) g_memdup2 (array->values, *n * sizeof (gfloat)) : NULL;
}

static gboolean
is_spherical (const struct MYSOFA_ARRAY *array,
              gboolean                   otherwise)
{
	g_autofree gchar *type = attribute_of (array->attributes, "Type");

	return type == NULL ? otherwise : g_ascii_strcasecmp (type, "spherical") == 0;
}

static LrgSofa *
copy_out (const struct MYSOFA_HRTF *head)
{
	LrgSofa *sofa = g_new0 (LrgSofa, 1);

	sofa->conventions = attribute_of (head->attributes, "SOFAConventions");
	sofa->data_type = attribute_of (head->attributes, "DataType");
	sofa->database = attribute_of (head->attributes, "DatabaseName");
	sofa->listener = attribute_of (head->attributes, "ListenerShortName");
	sofa->license = attribute_of (head->attributes, "License");
	sofa->organization = attribute_of (head->attributes, "Organization");
	sofa->n_measurements = head->M;
	sofa->n_receivers = head->R;
	sofa->n_emitters = head->E;
	sofa->n_samples = head->N;
	sofa->responses = values_of (&head->DataIR, &sofa->n_responses);
	sofa->delays = values_of (&head->DataDelay, &sofa->n_delays);
	sofa->rates = values_of (&head->DataSamplingRate, &sofa->n_rates);
	sofa->sources = values_of (&head->SourcePosition, &sofa->n_sources);
	sofa->receivers = values_of (&head->ReceiverPosition, &sofa->n_receiver_values);
	sofa->view = values_of (&head->ListenerView, &sofa->n_view);
	sofa->up = values_of (&head->ListenerUp, &sofa->n_up);
	sofa->sources_spherical = is_spherical (&head->SourcePosition, TRUE);
	sofa->receivers_spherical = is_spherical (&head->ReceiverPosition, FALSE);
	sofa->view_spherical = is_spherical (&head->ListenerView, FALSE);
	return sofa;
}

void
_lrg_sofa_free (LrgSofa *sofa)
{
	if (sofa == NULL)
		return;
	g_free (sofa->conventions);
	g_free (sofa->data_type);
	g_free (sofa->database);
	g_free (sofa->listener);
	g_free (sofa->license);
	g_free (sofa->organization);
	g_free (sofa->responses);
	g_free (sofa->delays);
	g_free (sofa->rates);
	g_free (sofa->sources);
	g_free (sofa->receivers);
	g_free (sofa->view);
	g_free (sofa->up);
	g_free (sofa);
}

LrgSofa *
_lrg_sofa_read (const guint8  *data,
                gsize          size,
                const gchar  **problem)
{
	Cage    *cage = g_new0 (Cage, 1);
	LrgSofa *sofa = NULL;

	cage->stack = (const gchar *) __builtin_frame_address (0);
	g_private_set (&the_cage, cage);
	/* what is read after a jump is in @cage, or volatile by not changing */
	if (setjmp (cage->out) == 0)
	{
		struct MYSOFA_HRTF *head;
		int                 err = 0;

		head = mysofa_load_data ((const char *) data, size, &err);
		if (head == NULL)
			cage->problem = err == MYSOFA_UNSUPPORTED_FORMAT ? "it is of a kind of HDF5 that is not read here"
			                                                 : "it is no SOFA file, or damaged";
		else
			sofa = copy_out (head);
	}
	g_private_set (&the_cage, NULL);
	cage_empty (cage);
	if (problem != NULL)
		*problem = cage->problem;
	g_free (cage);
	return sofa;
}
