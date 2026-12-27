/* test-hrtf-sofa.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Heads out of SOFA files.  The files in fixtures/hrtf are 40 directions of the
 * KU100 of the SADIE II database (University of York, Apache-2.0), written with
 * the netCDF library in all the ways it can store a table.
 *
 * LRG_TEST_FUZZ_ROUNDS=10000 damages that many files; 100 without it.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

static GBytes *
read_fixture (const gchar *name)
{
	g_autofree gchar *path = g_test_build_filename (G_TEST_DIST, "fixtures", "hrtf", name, NULL);
	g_autoptr(GError) error = NULL;
	gchar            *data = NULL;
	gsize             size = 0;

	g_assert_true (g_file_get_contents (path, &data, &size, &error));
	g_assert_no_error (error);
	return g_bytes_new_take (data, size);
}

static LrgHrtf *
load (const gchar *name)
{
	g_autoptr(GBytes) bytes = read_fixture (name);
	g_autoptr(GError) error = NULL;
	LrgHrtf          *head = lrg_hrtf_new_from_bytes (bytes, &error);

	g_assert_no_error (error);
	return head;
}

/* A KU100 is 17.5 cm wide or so: time by Woodworth, and the near ear louder. */
static void
test_real (void)
{
	g_autoptr(LrgHrtf) head = load ("shuffled.sofa");
	guint              i;

	g_assert_cmpstr (lrg_hrtf_get_name (head), ==, "D1");
	g_assert_nonnull (strstr (lrg_hrtf_get_origin (head), "University of York"));
	g_assert_nonnull (strstr (lrg_hrtf_get_origin (head), "Apache"));
	g_assert_cmpuint (lrg_hrtf_get_n_directions (head), ==, 812);
	for (i = 30; i <= 150; i += 30)
	{
		const gdouble a = i * G_PI / 180.0;
		const gdouble wanted = 0.0875 / 343.0 * (sin (a) + (i <= 90 ? a : G_PI - a));
		gfloat        l, r;

		lrg_hrtf_sample (head, (gfloat) sin (a), 0.0f, (gfloat) -cos (a), NULL, NULL, &l, &r);
		/* measured from 40 directions only, 30 degrees apart */
		g_assert_cmpfloat_with_epsilon ((l - r) / 48000.0, wanted, 0.15 * wanted);
		/* 6.1 dB at least in all 8802 directions of the database */
		lrg_hrtf_get_gain (head, (gfloat) sin (a), 0.0f, (gfloat) -cos (a), 2000.0f, &l, &r);
		g_assert_cmpfloat (r, >, l + 3.0f);
	}
}

/* However the tables are stored, and however positions are told. */
static void
test_storage (void)
{
	static const gchar *const names[] = { "deflated.sofa", "chunked.sofa", "contiguous.sofa", "cartesian.sofa", "swapped.sofa" };
	g_autoptr(LrgHrtf)        head = load ("shuffled.sofa");
	guint                     n, i, k;

	for (n = 0; n < G_N_ELEMENTS (names); n++)
	{
		g_autoptr(LrgHrtf) other = load (names[n]);

		g_test_message ("%s", names[n]);
		for (i = 0; i < 812u; i++)
		{
			gfloat x, y, z, a[2][LRG_HRTF_TAPS], b[2][LRG_HRTF_TAPS], la[2], lb[2];

			lrg_hrtf_get_direction (head, i, &x, &y, &z);
			lrg_hrtf_sample (head, x, y, z, a[0], a[1], &la[0], &la[1]);
			lrg_hrtf_sample (other, x, y, z, b[0], b[1], &lb[0], &lb[1]);
			/* cartesian ones are rounded differently on the way */
			g_assert_cmpfloat_with_epsilon (la[0], lb[0], 1e-3f);
			g_assert_cmpfloat_with_epsilon (la[1], lb[1], 1e-3f);
			for (k = 0; k < LRG_HRTF_TAPS; k++)
			{
				g_assert_cmpfloat_with_epsilon (a[0][k], b[0][k], 2e-4f);
				g_assert_cmpfloat_with_epsilon (a[1][k], b[1][k], 2e-4f);
			}
		}
	}
}

static void
refuse (const gchar *name,
        gint         code,
        const gchar *word)
{
	g_autoptr(GBytes)  bytes = read_fixture (name);
	g_autoptr(GError)  error = NULL;
	g_autoptr(LrgHrtf) head = lrg_hrtf_new_from_bytes (bytes, &error);

	g_assert_null (head);
	g_assert_error (error, LRG_HRTF_ERROR, code);
	g_assert_nonnull (strstr (error->message, word));
}

static void
test_unsupported (void)
{
	refuse ("spectra.sofa", LRG_HRTF_ERROR_UNSUPPORTED, "TF");
	refuse ("turned.sofa", LRG_HRTF_ERROR_UNSUPPORTED, "x axis");
}

/* Any answer is right as long as there is one, and a head without holes when
 * there is a head. */
static gboolean
survives (const guint8 *data,
          gsize         size)
{
	g_autoptr(GBytes)  bytes = g_bytes_new (data, size);
	g_autoptr(GError)  error = NULL;
	g_autoptr(LrgHrtf) head = lrg_hrtf_new_from_bytes (bytes, &error);

	if (head == NULL)
	{
		g_assert_nonnull (error);
		g_assert_true (error->domain == LRG_HRTF_ERROR);
		g_assert_true (g_utf8_validate (error->message, -1, NULL));
		return FALSE;
	}
	g_assert_no_error (error);
	{
		gfloat left[LRG_HRTF_TAPS], late;
		guint  k;

		lrg_hrtf_sample (head, 0.3f, 0.2f, 0.1f, left, NULL, &late, NULL);
		g_assert_true (isfinite (late));
		for (k = 0; k < LRG_HRTF_TAPS; k++)
			g_assert_true (isfinite (left[k]));
	}
	return TRUE;
}

/* A file of one object that has one message, which is @start and then @times
 * times @what. */
static void
refuse_made (guint8        type,
             const guint8 *start,
             gsize         start_size,
             const guint8 *what,
             gsize         size,
             gsize         times,
             const gchar  *word)
{
	static const guint8   magic[] = { 0x89, 'H', 'D', 'F', '\r', '\n', 0x1a, '\n', 2, 8, 8, 0 };
	const gsize           inside = 4u + start_size + size * times;
	g_autoptr(GByteArray) made = g_byte_array_new ();
	g_autoptr(GBytes)     bytes = NULL;
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgHrtf)    head = NULL;
	guint64               address[4];
	guint32               chunk = GUINT32_TO_LE ((guint32) inside + 4u);
	guint8                message[4] = { type, 0, 0, 0 };
	gsize                 i;

	/* it begins at 0, has no more to it, ends there, and its object is the next thing */
	address[0] = 0;
	address[1] = G_MAXUINT64;
	address[2] = GUINT64_TO_LE ((guint64) (48u + 10u + inside + 8u));
	address[3] = GUINT64_TO_LE ((guint64) 48u);
	g_byte_array_append (made, magic, sizeof magic);
	g_byte_array_append (made, (const guint8 *) address, sizeof address);
	g_byte_array_append (made, (const guint8 *) "sum.", 4);
	g_byte_array_append (made, (const guint8 *) "OHDR\2\2", 6);
	g_byte_array_append (made, (const guint8 *) &chunk, 4);
	g_byte_array_append (made, message, 4);
	if (start_size > 0)
		g_byte_array_append (made, start, (guint) start_size);
	for (i = 0; i < times; i++)
		g_byte_array_append (made, what, (guint) size);
	g_byte_array_append (made, (const guint8 *) "\0\0\0\0sum.", 8);
	bytes = g_byte_array_free_to_bytes (g_steal_pointer (&made));

	head = lrg_hrtf_new_from_bytes (bytes, &error);
	g_assert_null (head);
	g_assert_error (error, LRG_HRTF_ERROR, LRG_HRTF_ERROR_DAMAGED);
	g_test_message ("%s", error->message);
	g_assert_nonnull (strstr (error->message, word));
}

/* A type that is made of one that is made of one... used to take all of the stack. */
static void
test_deep (void)
{
	/* one member, "a", at 0, with no dimensions */
	static const guint8 compound[48] = { 0x16, 1, 0, 0, 1, 0, 0, 0, 'a' };

	refuse_made (3, NULL, 0, compound, sizeof compound, 300000, "made of itself");
}

/* A table of a million by a million by a million by nothing: 1e18 rounds that
 * read not a byte. */
static void
test_endless (void)
{
	static const guint8 attribute[] = {
		3, 0, 2, 0, 8, 0, 36, 0, 0, 'a', 0,
		0x13, 0, 0, 0, 1, 0, 0, 0,               /* text of one byte */
		2, 4, 0, 1                               /* a dataspace of four dimensions */
	};
	static const guint8 sizes[] = {
		0x40, 0x42, 0x0f, 0, 0, 0, 0, 0, 0x40, 0x42, 0x0f, 0, 0, 0, 0, 0,
		0x40, 0x42, 0x0f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
	};

	refuse_made (12, attribute, sizeof attribute, sizes, sizeof sizes, 1, "would not end");
}

static void
test_cut_off (void)
{
	g_autoptr(GBytes) bytes = read_fixture ("shuffled.sofa");
	gsize             size, n;
	const guint8     *data = (const guint8 *) g_bytes_get_data (bytes, &size);

	/* each length where the headers are, and then in steps; the head is only there
	 * once all is */
	for (n = 0; n < size - 1u; n += n < 600u ? 1u : 211u)
		(void) survives (data, n);
	g_assert_true (survives (data, size));
}

static void
test_fuzz (void)
{
	static const gchar *const names[] = { "shuffled.sofa", "chunked.sofa", "contiguous.sofa", "deflated.sofa" };
	const gchar              *wanted = g_getenv ("LRG_TEST_FUZZ_ROUNDS");
	const guint               rounds = wanted != NULL ? (guint) g_ascii_strtoull (wanted, NULL, 10) : 100u;
	const guint32             seed = g_test_rand_int () & 0xffffffu;
	g_autoptr(GRand)          rand = g_rand_new_with_seed (seed);
	GBytes                   *files[G_N_ELEMENTS (names)];
	guint                     i, k, n_heads = 0;
	gint64                    longest = 0;

	g_test_message ("seed %u, %u rounds", seed, rounds);
	for (i = 0; i < G_N_ELEMENTS (names); i++)
		files[i] = read_fixture (names[i]);
	for (i = 0; i < rounds; i++)
	{
		gsize              size;
		const guint8      *data = (const guint8 *) g_bytes_get_data (files[i % G_N_ELEMENTS (names)], &size);
		g_autofree guint8 *copy = g_memdup2 (data, size);
		const guint        n_changes = 1u + (guint) g_rand_int_range (rand, 0, 6);
		gint64             began;

		for (k = 0; k < n_changes; k++)
		{
			/* mostly in the headers, which are at both ends and small */
			const gsize  within = g_rand_int_range (rand, 0, 4) == 0 ? size : MIN (size, 24000u);
			const gsize  at = (gsize) g_rand_int_range (rand, 0, (gint32) (within - 8u));
			const guint8 extreme[] = { 0x00, 0xff, 0x7f, 0x80, 0x01 };
			guint        j;

			switch (g_rand_int_range (rand, 0, 4))
			{
			case 0:
				copy[at] ^= (guint8) (1u << g_rand_int_range (rand, 0, 8));
				break;
			case 1:
				copy[at] = (guint8) g_rand_int (rand);
				break;
			case 2:
				for (j = 0; j < 8u; j++)
					copy[at + j] = extreme[g_rand_int_range (rand, 0, 5)];
				break;
			default:
				memmove (copy + at, copy + g_rand_int_range (rand, 0, (gint32) (within - 8u)), 8u);
				break;
			}
		}
		began = g_get_monotonic_time ();
		n_heads += survives (copy, size) ? 1u : 0u;
		longest = MAX (longest, g_get_monotonic_time () - began);
	}
	g_test_message ("%u of them are still heads; the longest took %.2f s", n_heads, longest / 1e6);
	for (i = 0; i < G_N_ELEMENTS (names); i++)
		g_bytes_unref (files[i]);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/hrtf-sofa/real", test_real);
	g_test_add_func ("/hrtf-sofa/storage", test_storage);
	g_test_add_func ("/hrtf-sofa/unsupported", test_unsupported);
	g_test_add_func ("/hrtf-sofa/deep", test_deep);
	g_test_add_func ("/hrtf-sofa/endless", test_endless);
	g_test_add_func ("/hrtf-sofa/cut-off", test_cut_off);
	g_test_add_func ("/hrtf-sofa/fuzz", test_fuzz);
	return g_test_run ();
}
