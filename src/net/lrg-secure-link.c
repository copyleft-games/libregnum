/* lrg-secure-link.c - one sealed link between two ends
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * Two ends A and B share a key. Each makes an X25519 key pair (RFC 7748)
 * for this link alone when the link is made, and forgets it with the link.
 *
 *   hello   u32 "LRUH", u8 version, u8 wants an answer, u32 sender,
 *           own public key 32, echo of the other's public key 32 (zeros:
 *           not known), tag 16
 *   data    u32 "LRUD", u64 counter, ciphertext, tag 16
 *   probe   u32 "LRUP", the same
 *
 * A hello is authenticated by HMAC-SHA256 with a secret from the shared
 * key, one for each direction. The secrets for data come from the secret
 * of the key exchange and the shared key together, with both public keys
 * as salt (HKDF-SHA256, RFC 5869).
 *
 * An end accepts the other's public key only from a hello that echoes its
 * own: that proves the hello is an answer and no recording. A peer that
 * restarts comes with a new key and is accepted the same way; keys once
 * replaced are never accepted again.
 *
 * What follows: without the shared key nobody gets in. With it, but without
 * having been in the middle at the time, nobody reads what was recorded:
 * the private keys that would be needed no longer exist.
 *
 * Version 1 (0.40 to 0.43) had random salts in place of public keys and
 * hellos of 53 bytes. It is refused, but recognised, so that a game can say
 * why there is no link.
 */

#include "config.h"

#include "lrg-secure-link-private.h"

#include <gio/gio.h>
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <string.h>

#define NONCE_SIZE        (12u)
#define OLD_HELLO_SIZE    (53u)
#define OLD_SALT_SIZE     (32u)

/* ==========================================================================
 * Parts
 * ========================================================================== */

void
_lrg_link_put_le (guint8  *out,
                  guint64  value,
                  guint    size)
{
	guint i;

	for (i = 0; i < size; i++)
		out[i] = (guint8) (value >> (8 * i));
}

guint64
_lrg_link_get_le (const guint8 *in,
                  guint         size)
{
	guint64 value = 0;
	guint   i;

	for (i = 0; i < size; i++)
		value |= (guint64) in[i] << (8 * i);
	return value;
}

void
_lrg_link_hmac (const guint8  *key,
                gsize          key_size,
                gconstpointer  a,
                gsize          a_size,
                gconstpointer  b,
                gsize          b_size,
                guint8        *out)
{
	g_autoptr(GHmac) hmac = g_hmac_new (G_CHECKSUM_SHA256, key, key_size);
	gsize            size = LRG_LINK_SECRET_SIZE;

	g_hmac_update (hmac, a, (gssize) a_size);
	if (b_size > 0)
		g_hmac_update (hmac, b, (gssize) b_size);
	g_hmac_get_digest (hmac, out, &size);
}

void
_lrg_link_hkdf (gconstpointer  secret,
                gsize          secret_size,
                gconstpointer  salt,
                gsize          salt_size,
                gconstpointer  info,
                gsize          info_size,
                guint8        *out)
{
	static const guint8 one = 1;
	guint8              extracted[LRG_LINK_SECRET_SIZE];

	_lrg_link_hmac (salt, salt_size, secret, secret_size, NULL, 0, extracted);
	_lrg_link_hmac (extracted, sizeof extracted, info, info_size, &one, 1, out);
	OPENSSL_cleanse (extracted, sizeof extracted);
}

gboolean
_lrg_link_x25519 (EVP_PKEY     *own,
                  const guint8 *peer_public,
                  guint8       *out)
{
	static const guint8  nothing[LRG_LINK_SECRET_SIZE] = { 0 };
	EVP_PKEY            *peer = EVP_PKEY_new_raw_public_key (EVP_PKEY_X25519, NULL, peer_public, LRG_LINK_PUBLIC_SIZE);
	EVP_PKEY_CTX        *ctx = EVP_PKEY_CTX_new (own, NULL);
	size_t               size = LRG_LINK_SECRET_SIZE;
	gboolean             ok;

	ok = peer != NULL && ctx != NULL &&
	     EVP_PKEY_derive_init (ctx) == 1 &&
	     EVP_PKEY_derive_set_peer (ctx, peer) == 1 &&
	     EVP_PKEY_derive (ctx, out, &size) == 1 &&
	     size == LRG_LINK_SECRET_SIZE &&
	     /* a point of low order gives zero whatever our key is */
	     CRYPTO_memcmp (out, nothing, sizeof nothing) != 0;
	if (!ok)
	{
		ERR_clear_error ();
		OPENSSL_cleanse (out, LRG_LINK_SECRET_SIZE);
	}
	EVP_PKEY_CTX_free (ctx);
	EVP_PKEY_free (peer);
	return ok;
}

static void
make_nonce (guint8  *nonce,
            guint64  counter)
{
	memset (nonce, 0, NONCE_SIZE);
	_lrg_link_put_le (nonce + NONCE_SIZE - 8, counter, 8);
}

gboolean
_lrg_link_encrypt (EVP_CIPHER_CTX *cipher,
                   const guint8   *key,
                   guint64         counter,
                   gconstpointer   header,
                   gsize           header_size,
                   gconstpointer   data,
                   gsize           size,
                   guint8         *out)
{
	guint8 nonce[NONCE_SIZE];
	gint   length = 0;
	gint   rest = 0;

	make_nonce (nonce, counter);
	if (EVP_EncryptInit_ex (cipher, EVP_chacha20_poly1305 (), NULL, key, nonce) == 1 &&
	    EVP_EncryptUpdate (cipher, NULL, &length, header, (gint) header_size) == 1 &&
	    EVP_EncryptUpdate (cipher, out, &length, data, (gint) size) == 1 &&
	    EVP_EncryptFinal_ex (cipher, out + length, &rest) == 1 &&
	    EVP_CIPHER_CTX_ctrl (cipher, EVP_CTRL_AEAD_GET_TAG, LRG_LINK_TAG_SIZE, out + size) == 1)
		return TRUE;
	ERR_clear_error ();
	return FALSE;
}

gboolean
_lrg_link_decrypt (EVP_CIPHER_CTX *cipher,
                   const guint8   *key,
                   guint64         counter,
                   gconstpointer   header,
                   gsize           header_size,
                   gconstpointer   data,
                   gsize           size,
                   guint8         *out)
{
	const guint8 *bytes = data;
	guint8        nonce[NONCE_SIZE];
	guint8        tag[LRG_LINK_TAG_SIZE];
	gint          length = 0;
	gint          rest = 0;

	if (size < LRG_LINK_TAG_SIZE)
		return FALSE;
	size -= LRG_LINK_TAG_SIZE;
	memcpy (tag, bytes + size, sizeof tag);
	make_nonce (nonce, counter);
	if (EVP_DecryptInit_ex (cipher, EVP_chacha20_poly1305 (), NULL, key, nonce) == 1 &&
	    EVP_DecryptUpdate (cipher, NULL, &length, header, (gint) header_size) == 1 &&
	    EVP_DecryptUpdate (cipher, out, &length, bytes, (gint) size) == 1 &&
	    EVP_CIPHER_CTX_ctrl (cipher, EVP_CTRL_AEAD_SET_TAG, LRG_LINK_TAG_SIZE, tag) == 1 &&
	    EVP_DecryptFinal_ex (cipher, out + length, &rest) == 1)
		return TRUE;
	ERR_clear_error ();
	return FALSE;
}

/* ==========================================================================
 * The link
 * ========================================================================== */

/* What a secret is for, and between whom */
static void
make_info (const gchar *purpose,
           guint        sender,
           guint        receiver,
           guint8      *info)
{
	memset (info, 0, 24);
	g_strlcpy ((gchar *) info, purpose, 16);
	_lrg_link_put_le (info + 16, sender, 4);
	_lrg_link_put_le (info + 20, receiver, 4);
}

static void
derive_hello (GBytes      *key,
              const gchar *purpose,
              guint        sender,
              guint        receiver,
              guint8      *out)
{
	static const guint8 no_salt[OLD_SALT_SIZE] = { 0 };
	guint8              info[24];
	gconstpointer       data;
	gsize               size;

	make_info (purpose, sender, receiver, info);
	data = g_bytes_get_data (key, &size);
	_lrg_link_hkdf (data, size, no_salt, sizeof no_salt, info, sizeof info, out);
}

/* @shared comes from the key exchange; the salt is the sender's and the receiver's public key */
static void
derive_data (GBytes       *key,
             const guint8 *shared,
             const guint8 *sender_public,
             const guint8 *receiver_public,
             guint         sender,
             guint         receiver,
             guint8       *out)
{
	gconstpointer      data;
	gsize              size;
	g_autofree guint8 *secret = NULL;
	guint8             salt[2 * LRG_LINK_PUBLIC_SIZE];
	guint8             info[24];

	make_info ("lrg-link data", sender, receiver, info);
	memcpy (salt, sender_public, LRG_LINK_PUBLIC_SIZE);
	memcpy (salt + LRG_LINK_PUBLIC_SIZE, receiver_public, LRG_LINK_PUBLIC_SIZE);
	data = g_bytes_get_data (key, &size);
	secret = g_malloc (LRG_LINK_SECRET_SIZE + size);
	memcpy (secret, shared, LRG_LINK_SECRET_SIZE);
	memcpy (secret + LRG_LINK_SECRET_SIZE, data, size);
	_lrg_link_hkdf (secret, LRG_LINK_SECRET_SIZE + size, salt, sizeof salt, info, sizeof info, out);
	OPENSSL_cleanse (secret, LRG_LINK_SECRET_SIZE + size);
}

gboolean
_lrg_secure_link_check_key (GBytes  *key,
                            GError **error)
{
	if (g_bytes_get_size (key) >= LRG_LINK_MIN_KEY_SIZE)
		return TRUE;
	g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
	             "A key has %u bytes or more, this one %" G_GSIZE_FORMAT,
	             LRG_LINK_MIN_KEY_SIZE, g_bytes_get_size (key));
	return FALSE;
}

static gboolean
make_own_key (LrgSecureLink *self)
{
	EVP_PKEY *own = EVP_PKEY_Q_keygen (NULL, NULL, "X25519");
	guint8    own_public[LRG_LINK_PUBLIC_SIZE];
	size_t    size = sizeof own_public;

	if (own == NULL || EVP_PKEY_get_raw_public_key (own, own_public, &size) != 1)
	{
		ERR_clear_error ();
		g_clear_pointer (&own, EVP_PKEY_free);
		return FALSE;
	}
	g_clear_pointer (&self->own, EVP_PKEY_free);
	self->own = own;
	memcpy (self->own_public, own_public, sizeof self->own_public);
	return TRUE;
}

LrgSecureLink *
_lrg_secure_link_new (guint     local,
                      guint     remote,
                      GBytes   *key,
                      GError  **error)
{
	LrgSecureLink *self;

	if (!_lrg_secure_link_check_key (key, error))
		return NULL;
	self = g_new0 (LrgSecureLink, 1);
	self->local = local;
	self->remote = remote;
	self->key = g_bytes_ref (key);
	self->retired = g_array_new (FALSE, FALSE, LRG_LINK_PUBLIC_SIZE);
	self->cipher = EVP_CIPHER_CTX_new ();
	if (self->cipher == NULL || !make_own_key (self))
	{
		ERR_clear_error ();
		_lrg_secure_link_free (self);
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED,
		                     "No random numbers for a secure link");
		return NULL;
	}
	derive_hello (key, "lrg-link hello", local, remote, self->hello_send);
	derive_hello (key, "lrg-link hello", remote, local, self->hello_receive);
	derive_hello (key, "lrg-udp hello", remote, local, self->old_receive);
	return self;
}

void
_lrg_secure_link_clear (LrgSecureLink *self)
{
	/* OpenSSL wipes a private key when it lets go of it */
	g_clear_pointer (&self->own, EVP_PKEY_free);
	g_clear_pointer (&self->cipher, EVP_CIPHER_CTX_free);
	g_clear_pointer (&self->key, g_bytes_unref);
	g_clear_pointer (&self->retired, g_array_unref);
	OPENSSL_cleanse (self, sizeof *self);
}

void
_lrg_secure_link_free (LrgSecureLink *self)
{
	if (self == NULL)
		return;
	_lrg_secure_link_clear (self);
	g_free (self);
}

/*
 * It asks for an answer as long as the other end, or a new session of it,
 * has not proved itself to us.
 */
void
_lrg_secure_link_make_hello (LrgSecureLink *self,
                             guint8        *out)
{
	guint8 digest[LRG_LINK_SECRET_SIZE];
	gsize  body = LRG_LINK_HELLO_SIZE - LRG_LINK_TAG_SIZE;

	memset (out, 0, LRG_LINK_HELLO_SIZE);
	_lrg_link_put_le (out, LRG_LINK_HELLO_MAGIC, 4);
	out[4] = LRG_LINK_VERSION;
	out[5] = !self->ready || self->has_offered;
	_lrg_link_put_le (out + 6, self->local, 4);
	memcpy (out + LRG_LINK_HELLO_HEADER, self->own_public, LRG_LINK_PUBLIC_SIZE);
	if (self->has_offered)
		memcpy (out + LRG_LINK_HELLO_HEADER + LRG_LINK_PUBLIC_SIZE, self->offered, LRG_LINK_PUBLIC_SIZE);
	else if (self->ready)
		memcpy (out + LRG_LINK_HELLO_HEADER + LRG_LINK_PUBLIC_SIZE, self->peer_public, LRG_LINK_PUBLIC_SIZE);
	_lrg_link_hmac (self->hello_send, LRG_LINK_SECRET_SIZE, out, body, NULL, 0, digest);
	memcpy (out + body, digest, LRG_LINK_TAG_SIZE);
	/* what it answered is told; until it echoes ours the offer means nothing */
	if (self->has_offered && !self->ready)
		return;
	self->has_offered = FALSE;
}

/* Says what a hello that is not taken seems to be */
static void
look_at_stranger (LrgSecureLink *self,
                  const guint8  *data,
                  gsize          size)
{
	guint8 digest[LRG_LINK_SECRET_SIZE];

	if (self->ready)
		return;
	if (size == OLD_HELLO_SIZE)
	{
		_lrg_link_hmac (self->old_receive, LRG_LINK_SECRET_SIZE, data, size - LRG_LINK_TAG_SIZE, NULL, 0, digest);
		if (CRYPTO_memcmp (digest, data + size - LRG_LINK_TAG_SIZE, LRG_LINK_TAG_SIZE) == 0)
			self->problem = LRG_LINK_PROBLEM_OLDER;
	}
	else if (size >= LRG_LINK_HELLO_HEADER && data[4] > LRG_LINK_VERSION)
		self->problem = LRG_LINK_PROBLEM_NEWER;
	else if (size == LRG_LINK_HELLO_SIZE)
		self->problem = LRG_LINK_PROBLEM_KEY;
}

/*
 * The other end was started anew more often than keys are remembered. With a
 * new key of our own no hello of before can be taken again, for each names
 * the key it answers: so the old ones may be forgotten. The link that is
 * there ends; both ends agree again at once if it was still in use.
 */
static gboolean
start_over (LrgSecureLink *self)
{
	if (!make_own_key (self))
		return FALSE;
	g_array_set_size (self->retired, 0);
	self->ready = FALSE;
	self->has_offered = FALSE;
	OPENSSL_cleanse (self->peer_public, sizeof self->peer_public);
	OPENSSL_cleanse (self->send_key, sizeof self->send_key);
	OPENSSL_cleanse (self->receive_key, sizeof self->receive_key);
	return TRUE;
}

/* Takes the public key of the other end into use */
static gboolean
accept_peer (LrgSecureLink *self,
             const guint8  *peer_public)
{
	guint8 shared[LRG_LINK_SECRET_SIZE];

	if (!_lrg_link_x25519 (self->own, peer_public, shared))
		return FALSE;
	if (self->ready)
		g_array_append_vals (self->retired, self->peer_public, 1);
	memcpy (self->peer_public, peer_public, LRG_LINK_PUBLIC_SIZE);
	derive_data (self->key, shared, self->own_public, peer_public, self->local, self->remote, self->send_key);
	derive_data (self->key, shared, peer_public, self->own_public, self->remote, self->local, self->receive_key);
	OPENSSL_cleanse (shared, sizeof shared);
	self->ready = TRUE;
	self->has_offered = FALSE;
	self->problem = LRG_LINK_PROBLEM_NONE;
	self->highest = 0;
	memset (self->seen, 0, sizeof self->seen);
	return TRUE;
}

LrgLinkResult
_lrg_secure_link_receive_hello (LrgSecureLink *self,
                                const guint8  *data,
                                gsize          size)
{
	const guint8 *peer_public = data + LRG_LINK_HELLO_HEADER;
	const guint8 *echo = peer_public + LRG_LINK_PUBLIC_SIZE;
	guint8        digest[LRG_LINK_SECRET_SIZE];
	gsize         body = LRG_LINK_HELLO_SIZE - LRG_LINK_TAG_SIZE;
	gboolean      wants_answer;
	guint         i;

	if (self->own == NULL)
		return LRG_LINK_REFUSED;
	if (size != LRG_LINK_HELLO_SIZE || data[4] != LRG_LINK_VERSION)
	{
		look_at_stranger (self, data, size);
		return LRG_LINK_REFUSED;
	}
	_lrg_link_hmac (self->hello_receive, LRG_LINK_SECRET_SIZE, data, body, NULL, 0, digest);
	if (CRYPTO_memcmp (digest, data + body, LRG_LINK_TAG_SIZE) != 0)
	{
		look_at_stranger (self, data, size);
		return LRG_LINK_REFUSED;
	}

	/* 1. A key that was replaced is a recording */
	for (i = 0; i < self->retired->len; i++)
		if (memcmp (self->retired->data + (gsize) i * LRG_LINK_PUBLIC_SIZE, peer_public, LRG_LINK_PUBLIC_SIZE) == 0)
			return LRG_LINK_REFUSED;
	wants_answer = data[5] != 0;

	/* 2. A key we do not know: taken once it comes with ours */
	if (!self->ready || memcmp (self->peer_public, peer_public, LRG_LINK_PUBLIC_SIZE) != 0)
	{
		if (self->ready && self->retired->len >= LRG_LINK_MAX_RETIRED && !start_over (self))
			return LRG_LINK_REFUSED;
		if (memcmp (echo, self->own_public, LRG_LINK_PUBLIC_SIZE) == 0)
		{
			if (!accept_peer (self, peer_public))
				return LRG_LINK_REFUSED;
		}
		else
		{
			memcpy (self->offered, peer_public, LRG_LINK_PUBLIC_SIZE);
			self->has_offered = TRUE;
			wants_answer = TRUE;
		}
	}

	/* 3. One answer per hello that asks, so nothing is amplified */
	return wants_answer ? LRG_LINK_ANSWER : LRG_LINK_TAKEN;
}

gboolean
_lrg_secure_link_seal (LrgSecureLink *self,
                       guint32        magic,
                       gconstpointer  data,
                       gsize          size,
                       guint8        *out)
{
	if (!self->ready)
		return FALSE;
	_lrg_link_put_le (out, magic, 4);
	_lrg_link_put_le (out + 4, ++self->sent, 8);
	return _lrg_link_encrypt (self->cipher, self->send_key, self->sent, out, LRG_LINK_DATA_HEADER,
	                          data, size, out + LRG_LINK_DATA_HEADER);
}

/*
 * The sliding window over the counters: one bit per datagram, and nothing
 * older than the window. @mark records the counter as seen.
 */
static gboolean
is_fresh (LrgSecureLink *self,
          guint64        counter,
          gboolean       mark)
{
	guint   bit = (guint) (counter % LRG_LINK_REPLAY_WINDOW);
	guint64 c;

	if (counter == 0)
		return FALSE;
	if (counter <= self->highest &&
	    (self->highest - counter >= LRG_LINK_REPLAY_WINDOW ||
	     (self->seen[bit / 8] & (1u << (bit % 8))) != 0))
		return FALSE;
	if (!mark)
		return TRUE;

	if (counter > self->highest)
	{
		if (counter - self->highest >= LRG_LINK_REPLAY_WINDOW)
			memset (self->seen, 0, sizeof self->seen);
		else
			for (c = self->highest + 1; c < counter; c++)
				self->seen[(c % LRG_LINK_REPLAY_WINDOW) / 8] &= (guint8) ~(1u << (c % 8));
		self->highest = counter;
	}
	self->seen[bit / 8] |= (guint8) (1u << (bit % 8));
	return TRUE;
}

GBytes *
_lrg_secure_link_open (LrgSecureLink *self,
                       const guint8  *data,
                       gsize          size)
{
	g_autofree guint8 *plain = NULL;
	guint64            counter;

	if (!self->ready || size < LRG_LINK_OVERHEAD)
		return NULL;
	counter = _lrg_link_get_le (data + 4, 8);
	if (!is_fresh (self, counter, FALSE))
		return NULL;
	plain = g_malloc (size);
	if (!_lrg_link_decrypt (self->cipher, self->receive_key, counter, data, LRG_LINK_DATA_HEADER,
	                        data + LRG_LINK_DATA_HEADER, size - LRG_LINK_DATA_HEADER, plain))
		return NULL;
	is_fresh (self, counter, TRUE);
	return g_bytes_new_take (g_steal_pointer (&plain), size - LRG_LINK_OVERHEAD);
}
