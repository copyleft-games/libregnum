/* test-secure-link.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The sealed link that the UDP transport, the sealed transport and the
 * paths of the NAT traversal share: the key exchange against the numbers of
 * RFC 7748, HKDF against RFC 5869, what somebody with the match key can do
 * with a recording, and that nothing is left when a link is gone.  Links the static library, for these functions
 * are internal.
 */

#include <libregnum.h>
#include <string.h>
#include "../src/net/lrg-secure-link-private.h"

#define VERSION_ONE_SIZE (53u)

static GBytes *
some_key (guint8 value)
{
	guint8 key[32];

	memset (key, value, sizeof key);
	return g_bytes_new (key, sizeof key);
}

static void
read_hex (const gchar *text,
          guint8      *out,
          gsize        size)
{
	gsize i;

	g_assert_cmpuint (strlen (text), ==, size * 2);
	for (i = 0; i < size; i++)
		out[i] = (guint8) ((g_ascii_xdigit_value (text[2 * i]) << 4) | g_ascii_xdigit_value (text[2 * i + 1]));
}

/* Lets the two ends greet each other until nothing more is to be said */
static void
shake (LrgSecureLink *a,
       LrgSecureLink *b)
{
	guint8         hello[LRG_LINK_HELLO_SIZE];
	LrgSecureLink *from = a;
	LrgSecureLink *to = b;
	guint          i;

	for (i = 0; i < 8; i++)
	{
		LrgSecureLink *swap = from;

		_lrg_secure_link_make_hello (from, hello);
		if (_lrg_secure_link_receive_hello (to, hello, sizeof hello) != LRG_LINK_ANSWER)
			break;
		from = to;
		to = swap;
	}
	g_assert_true (a->ready);
	g_assert_true (b->ready);
}

static gchar *
carry (LrgSecureLink *from,
       LrgSecureLink *to,
       const gchar   *text)
{
	guint8            sealed[256];
	g_autoptr(GBytes) plain = NULL;

	g_assert_true (_lrg_secure_link_seal (from, LRG_LINK_DATA_MAGIC, text, strlen (text), sealed));
	plain = _lrg_secure_link_open (to, sealed, strlen (text) + LRG_LINK_OVERHEAD);
	return plain == NULL ? NULL : g_strndup (g_bytes_get_data (plain, NULL), g_bytes_get_size (plain));
}

/* RFC 7748, section 5.2 */
static void
test_x25519 (void)
{
	static const struct
	{
		const gchar *scalar;
		const gchar *point;
		const gchar *out;
	} known[] = {
		{ "a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4",
		  "e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c",
		  "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552" },
		{ "4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d",
		  "e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493",
		  "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957" },
	};
	guint8    scalar[32];
	guint8    point[32];
	guint8    expected[32];
	guint8    out[32];
	guint     i;

	for (i = 0; i < G_N_ELEMENTS (known); i++)
	{
		EVP_PKEY *own;

		read_hex (known[i].scalar, scalar, 32);
		read_hex (known[i].point, point, 32);
		read_hex (known[i].out, expected, 32);
		own = EVP_PKEY_new_raw_private_key (EVP_PKEY_X25519, NULL, scalar, 32);
		g_assert_nonnull (own);
		g_assert_true (_lrg_link_x25519 (own, point, out));
		g_assert_cmpmem (out, 32, expected, 32);
		EVP_PKEY_free (own);
	}
}

/* Points that give the same secret whatever the key: all are refused */
static void
test_low_order (void)
{
	static const gchar *const points[] = {
		"0000000000000000000000000000000000000000000000000000000000000000",
		"0100000000000000000000000000000000000000000000000000000000000000",
		"e0eb7a7c3b41b8ae1656e3faf19fc46ada098deb9c32b1fd866205165f49b800",
		"5f9c95bca3508c24b1d0b1559c83ef5b04445cc4581c8e86d8224eddd09f1157",
		"ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f",
		"edffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f",
		"eeffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f",
	};
	g_autoptr(GBytes) key = some_key (7);
	guint             i;

	for (i = 0; i < G_N_ELEMENTS (points); i++)
	{
		LrgSecureLink *link = _lrg_secure_link_new (0, 1, key, NULL);
		LrgSecureLink *evil = _lrg_secure_link_new (1, 0, key, NULL);
		guint8         hello[LRG_LINK_HELLO_SIZE];
		guint8         out[32];
		guint8         point[32];

		read_hex (points[i], point, 32);
		g_assert_false (_lrg_link_x25519 (link->own, point, out));

		/* one who has the key and echoes ours properly gets no further with it */
		memcpy (evil->own_public, point, 32);
		memcpy (evil->offered, link->own_public, 32);
		evil->has_offered = TRUE;
		_lrg_secure_link_make_hello (evil, hello);
		g_assert_cmpint (_lrg_secure_link_receive_hello (link, hello, sizeof hello), ==, LRG_LINK_REFUSED);
		g_assert_false (link->ready);
		_lrg_secure_link_free (link);
		_lrg_secure_link_free (evil);
	}
}

/* RFC 5869, test case 1, its first 32 bytes */
static void
test_hkdf (void)
{
	guint8 secret[22];
	guint8 salt[13];
	guint8 info[10];
	guint8 expected[32];
	guint8 out[32];

	memset (secret, 0x0b, sizeof secret);
	read_hex ("000102030405060708090a0b0c", salt, sizeof salt);
	read_hex ("f0f1f2f3f4f5f6f7f8f9", info, sizeof info);
	read_hex ("3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf", expected, 32);
	_lrg_link_hkdf (secret, sizeof secret, salt, sizeof salt, info, sizeof info, out);
	g_assert_cmpmem (out, 32, expected, 32);
}

static void
test_link (void)
{
	g_autoptr(GBytes)  key = some_key (1);
	LrgSecureLink     *a = _lrg_secure_link_new (0, 1, key, NULL);
	LrgSecureLink     *b = _lrg_secure_link_new (1, 0, key, NULL);
	g_autofree gchar  *there = NULL;
	g_autofree gchar  *back = NULL;
	guint8             sealed[64];

	g_assert_false (_lrg_secure_link_seal (a, LRG_LINK_DATA_MAGIC, "x", 1, sealed));
	shake (a, b);
	there = carry (a, b, "north");
	back = carry (b, a, "south");
	g_assert_cmpstr (there, ==, "north");
	g_assert_cmpstr (back, ==, "south");
	g_assert_cmpmem (a->send_key, 32, b->receive_key, 32);
	g_assert_cmpmem (b->send_key, 32, a->receive_key, 32);
	g_assert_cmpint (memcmp (a->send_key, a->receive_key, 32), !=, 0);
	_lrg_secure_link_free (a);
	_lrg_secure_link_free (b);
}

/* The same match key twice: nothing of the secrets is the same */
static void
test_keys_differ (void)
{
	g_autoptr(GBytes)  key = some_key (2);
	g_autoptr(GHashTable) seen = g_hash_table_new_full (g_bytes_hash, g_bytes_equal, (GDestroyNotify) g_bytes_unref, NULL);
	guint              i;

	for (i = 0; i < 50; i++)
	{
		LrgSecureLink *a = _lrg_secure_link_new (0, 1, key, NULL);
		LrgSecureLink *b = _lrg_secure_link_new (1, 0, key, NULL);

		shake (a, b);
		g_assert_true (g_hash_table_add (seen, g_bytes_new (a->send_key, 32)));
		g_assert_true (g_hash_table_add (seen, g_bytes_new (b->send_key, 32)));
		_lrg_secure_link_free (a);
		_lrg_secure_link_free (b);
	}
}

/*
 * Somebody recorded a whole match, and gets the match key afterwards.  They
 * have both public keys, and everything the derivation needs but the secret
 * of the exchange.  None of what can be made of that opens the recording.
 */
static void
test_forward_secrecy (void)
{
	g_autoptr(GBytes)  key = some_key (3);
	LrgSecureLink     *a = _lrg_secure_link_new (0, 1, key, NULL);
	LrgSecureLink     *b = _lrg_secure_link_new (1, 0, key, NULL);
	EVP_CIPHER_CTX    *cipher = EVP_CIPHER_CTX_new ();
	guint8             publics[2][32];
	guint8             sealed[64];
	guint8             plain[64];
	guint              order;
	guint              kind;

	shake (a, b);
	g_assert_true (_lrg_secure_link_seal (a, LRG_LINK_DATA_MAGIC, "the plan", 8, sealed));
	memcpy (publics[0], a->own_public, 32);
	memcpy (publics[1], b->own_public, 32);
	_lrg_secure_link_free (a);

	for (order = 0; order < 2; order++)
		for (kind = 0; kind < 4; kind++)
		{
			guint8 secret[64] = { 0 };
			guint8 salt[64];
			guint8 info[24] = { 0 };
			guint8 guess[32];
			gsize  size = 64;

			/* what stands in for the secret of the exchange: nothing, zeros, either public key */
			memset (secret + 32, 3, 32);
			if (kind == 0)
			{
				memset (secret, 3, 32);
				size = 32;
			}
			else if (kind >= 2)
				memcpy (secret, publics[kind - 2], 32);
			memcpy (salt, publics[order], 32);
			memcpy (salt + 32, publics[1 - order], 32);
			memcpy (info, "lrg-link data", 13);
			_lrg_link_put_le (info + 16, 0, 4);
			_lrg_link_put_le (info + 20, 1, 4);
			_lrg_link_hkdf (secret, size, salt, sizeof salt, info, sizeof info, guess);
			g_assert_false (_lrg_link_decrypt (cipher, guess, 1, sealed, LRG_LINK_DATA_HEADER,
			                                   sealed + LRG_LINK_DATA_HEADER, 8 + LRG_LINK_TAG_SIZE, plain));
		}

	/* the one it was meant for still reads it, so the recording was good */
	{
		g_autoptr(GBytes) read = _lrg_secure_link_open (b, sealed, 8 + LRG_LINK_OVERHEAD);

		g_assert_nonnull (read);
		g_assert_cmpmem (g_bytes_get_data (read, NULL), g_bytes_get_size (read), "the plan", 8);
	}
	_lrg_secure_link_free (b);
	EVP_CIPHER_CTX_free (cipher);
}

static void
test_wiped (void)
{
	static const LrgSecureLink nothing;
	g_autoptr(GBytes)          key = some_key (4);
	LrgSecureLink             *a = _lrg_secure_link_new (0, 1, key, NULL);
	LrgSecureLink             *b = _lrg_secure_link_new (1, 0, key, NULL);
	guint8                     hello[LRG_LINK_HELLO_SIZE];

	shake (a, b);
	_lrg_secure_link_make_hello (b, hello);
	_lrg_secure_link_clear (a);
	g_assert_cmpmem (a, sizeof *a, &nothing, sizeof nothing);
	g_assert_false (_lrg_secure_link_seal (a, LRG_LINK_DATA_MAGIC, "x", 1, hello));
	g_assert_cmpint (_lrg_secure_link_receive_hello (a, hello, sizeof hello), ==, LRG_LINK_REFUSED);
	_lrg_secure_link_free (a);
	_lrg_secure_link_free (b);
}

/* A hello of 0.40 to 0.43, made as that version did */
static void
make_old_hello (guint8 *out,
                guint8  key_value)
{
	guint8 key[32];
	guint8 salt[32] = { 0 };
	guint8 info[24] = { 0 };
	guint8 secret[32];
	guint8 digest[32];

	memset (key, key_value, sizeof key);
	memcpy (info, "lrg-udp hello", 13);
	_lrg_link_put_le (info + 16, 1, 4);
	_lrg_link_hkdf (key, sizeof key, salt, sizeof salt, info, sizeof info, secret);
	memset (out, 0x5a, VERSION_ONE_SIZE);
	_lrg_link_put_le (out, LRG_LINK_HELLO_MAGIC, 4);
	out[4] = 1;
	_lrg_link_hmac (secret, sizeof secret, out, VERSION_ONE_SIZE - 16, NULL, 0, digest);
	memcpy (out + VERSION_ONE_SIZE - 16, digest, 16);
}

static void
test_many_restarts (void)
{
	g_autoptr(GBytes) key = some_key (7);
	LrgSecureLink    *stays = _lrg_secure_link_new (0, 1, key, NULL);
	guint8            first[LRG_LINK_HELLO_SIZE];
	guint             broken = 0;
	guint             i;

	for (i = 0; i < 3 * LRG_LINK_MAX_RETIRED; i++)
	{
		LrgSecureLink *other = _lrg_secure_link_new (1, 0, key, NULL);
		gchar         *text;

		shake (other, stays);
		if (i == 0)
			_lrg_secure_link_make_hello (other, first);
		text = carry (other, stays, "there");
		g_assert_cmpstr (text, ==, "there");
		g_free (text);
		text = carry (stays, other, "back");
		g_assert_cmpstr (text, ==, "back");
		g_free (text);
		/* a recording of the first one never gets the place */
		if (i > 0)
		{
			(void) _lrg_secure_link_receive_hello (stays, first, sizeof first);
			/* once in 64 restarts it has both agree anew, which they do by themselves */
			if (!stays->ready)
			{
				broken++;
				shake (stays, other);
			}
			text = carry (other, stays, "still there");
			g_assert_cmpstr (text, ==, "still there");
			g_free (text);
		}
		_lrg_secure_link_free (other);
	}
	g_assert_cmpuint (broken, <=, 3);
	_lrg_secure_link_free (stays);
}

static void
test_versions (void)
{
	g_autoptr(GBytes)  key = some_key (5);
	g_autoptr(GBytes)  other = some_key (6);
	LrgSecureLink     *a = _lrg_secure_link_new (0, 1, key, NULL);
	LrgSecureLink     *b = _lrg_secure_link_new (1, 0, key, NULL);
	LrgSecureLink     *stranger = _lrg_secure_link_new (1, 0, other, NULL);
	guint8             hello[LRG_LINK_HELLO_SIZE];

	/* one that only looks old says nothing */
	make_old_hello (hello, 9);
	g_assert_cmpint (_lrg_secure_link_receive_hello (a, hello, VERSION_ONE_SIZE), ==, LRG_LINK_REFUSED);
	g_assert_cmpint (a->problem, ==, LRG_LINK_PROBLEM_NONE);
	make_old_hello (hello, 5);
	g_assert_cmpint (_lrg_secure_link_receive_hello (a, hello, VERSION_ONE_SIZE), ==, LRG_LINK_REFUSED);
	g_assert_cmpint (a->problem, ==, LRG_LINK_PROBLEM_OLDER);
	g_assert_false (a->ready);

	_lrg_secure_link_make_hello (b, hello);
	hello[4] = LRG_LINK_VERSION + 1;
	g_assert_cmpint (_lrg_secure_link_receive_hello (a, hello, sizeof hello), ==, LRG_LINK_REFUSED);
	g_assert_cmpint (a->problem, ==, LRG_LINK_PROBLEM_NEWER);

	_lrg_secure_link_make_hello (stranger, hello);
	g_assert_cmpint (_lrg_secure_link_receive_hello (a, hello, sizeof hello), ==, LRG_LINK_REFUSED);
	g_assert_cmpint (a->problem, ==, LRG_LINK_PROBLEM_KEY);

	/* once it is up there is no problem, and nobody can talk one up */
	shake (a, b);
	g_assert_cmpint (a->problem, ==, LRG_LINK_PROBLEM_NONE);
	_lrg_secure_link_receive_hello (a, hello, sizeof hello);
	g_assert_cmpint (a->problem, ==, LRG_LINK_PROBLEM_NONE);
	_lrg_secure_link_free (a);
	_lrg_secure_link_free (b);
	_lrg_secure_link_free (stranger);
}

/* Every bit of a hello and each length, and 20,000 datagrams of nonsense */
static void
test_damaged (void)
{
	g_autoptr(GBytes)  key = some_key (8);
	g_autoptr(GRand)   random = g_rand_new_with_seed (44);
	LrgSecureLink     *a = _lrg_secure_link_new (0, 1, key, NULL);
	LrgSecureLink     *b = _lrg_secure_link_new (1, 0, key, NULL);
	guint8             hello[LRG_LINK_HELLO_SIZE];
	guint              i;

	_lrg_secure_link_make_hello (b, hello);
	for (i = 0; i < sizeof hello * 8; i++)
	{
		hello[i / 8] ^= (guint8) (1u << (i % 8));
		/* the magic is the caller's to look at, but it is under the tag */
		g_assert_cmpint (_lrg_secure_link_receive_hello (a, hello, sizeof hello), ==, LRG_LINK_REFUSED);
		hello[i / 8] ^= (guint8) (1u << (i % 8));
	}
	for (i = 5; i < sizeof hello; i++)
	{
		g_autofree guint8 *part = g_memdup2 (hello, i);

		g_assert_cmpint (_lrg_secure_link_receive_hello (a, part, i), ==, LRG_LINK_REFUSED);
	}
	for (i = 0; i < 20000; i++)
	{
		guint              size = (guint) g_rand_int_range (random, 5, 200);
		g_autofree guint8 *data = g_malloc (size);
		g_autoptr(GBytes)  plain = NULL;
		guint              k;

		for (k = 0; k < size; k++)
			data[k] = (guint8) g_rand_int (random);
		if (i % 2 == 0)
			data[4] = LRG_LINK_VERSION;
		g_assert_cmpint (_lrg_secure_link_receive_hello (a, data, size), ==, LRG_LINK_REFUSED);
		plain = _lrg_secure_link_open (a, data, size);
		g_assert_null (plain);
	}
	shake (a, b);
	_lrg_secure_link_free (a);
	_lrg_secure_link_free (b);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/secure-link/x25519", test_x25519);
	g_test_add_func ("/secure-link/low-order", test_low_order);
	g_test_add_func ("/secure-link/hkdf", test_hkdf);
	g_test_add_func ("/secure-link/link", test_link);
	g_test_add_func ("/secure-link/keys-differ", test_keys_differ);
	g_test_add_func ("/secure-link/forward-secrecy", test_forward_secrecy);
	g_test_add_func ("/secure-link/wiped", test_wiped);
	g_test_add_func ("/secure-link/many-restarts", test_many_restarts);
	g_test_add_func ("/secure-link/versions", test_versions);
	g_test_add_func ("/secure-link/damaged", test_damaged);
	return g_test_run ();
}
