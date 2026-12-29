/* lrg-secure-link-private.h - one sealed link between two ends
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * What LrgUdpTransport, LrgSealedTransport and the paths of LrgNatTraversal
 * share: a handshake and authenticated encryption for datagrams, whatever
 * carries them. It sends nothing itself; the caller moves the bytes.
 */

#pragma once

#include <glib.h>
#include <openssl/evp.h>

G_BEGIN_DECLS

#define LRG_LINK_VERSION        (2u)
#define LRG_LINK_SECRET_SIZE    (32u)
#define LRG_LINK_PUBLIC_SIZE    (32u)
#define LRG_LINK_TAG_SIZE       (16u)
#define LRG_LINK_MIN_KEY_SIZE   (16u)

#define LRG_LINK_HELLO_MAGIC    (0x4855524cu)   /* "LRUH" */
#define LRG_LINK_DATA_MAGIC     (0x4455524cu)   /* "LRUD" */
#define LRG_LINK_PROBE_MAGIC    (0x5055524cu)   /* "LRUP" */

/* u32 magic, u8 version, u8 wants an answer, u32 sender */
#define LRG_LINK_HELLO_HEADER   (10u)
#define LRG_LINK_HELLO_SIZE     (LRG_LINK_HELLO_HEADER + 2u * LRG_LINK_PUBLIC_SIZE + LRG_LINK_TAG_SIZE)
/* u32 magic, u64 counter */
#define LRG_LINK_DATA_HEADER    (12u)
#define LRG_LINK_OVERHEAD       (LRG_LINK_DATA_HEADER + LRG_LINK_TAG_SIZE)

#define LRG_LINK_REPLAY_WINDOW  (1024u)         /* datagrams a late one may lag */
#define LRG_LINK_MAX_RETIRED    (64u)           /* restarts of the other end */

typedef enum
{
	LRG_LINK_REFUSED,     /* not from the other end */
	LRG_LINK_TAKEN,
	LRG_LINK_ANSWER       /* taken, and it wants a hello back */
} LrgLinkResult;

/* Why no link comes up, as far as can be told; for people, never trusted */
typedef enum
{
	LRG_LINK_PROBLEM_NONE,
	LRG_LINK_PROBLEM_OLDER,   /* proved: it holds the key and speaks version 1 */
	LRG_LINK_PROBLEM_NEWER,
	LRG_LINK_PROBLEM_KEY
} LrgLinkProblem;

typedef struct
{
	guint           local;
	guint           remote;
	GBytes         *key;
	EVP_CIPHER_CTX *cipher;
	EVP_PKEY       *own;                               /* X25519, for this link only */
	guint8          own_public[LRG_LINK_PUBLIC_SIZE];
	guint8          peer_public[LRG_LINK_PUBLIC_SIZE];
	gboolean        ready;                             /* the other end proved to be there */
	guint8          offered[LRG_LINK_PUBLIC_SIZE];     /* a key it still has to prove */
	gboolean        has_offered;
	GArray         *retired;                           /* its earlier keys */
	guint8          hello_send[LRG_LINK_SECRET_SIZE];
	guint8          hello_receive[LRG_LINK_SECRET_SIZE];
	guint8          old_receive[LRG_LINK_SECRET_SIZE]; /* hellos of version 1, only to name them */
	guint8          send_key[LRG_LINK_SECRET_SIZE];
	guint8          receive_key[LRG_LINK_SECRET_SIZE];
	guint64         sent;                              /* counter of the last datagram */
	guint64         highest;                           /* newest counter received */
	guint8          seen[LRG_LINK_REPLAY_WINDOW / 8];
	LrgLinkProblem  problem;
} LrgSecureLink;

G_GNUC_INTERNAL gboolean       _lrg_secure_link_check_key     (GBytes         *key,
                                                               GError        **error);
G_GNUC_INTERNAL LrgSecureLink *_lrg_secure_link_new           (guint           local,
                                                               guint           remote,
                                                               GBytes         *key,
                                                               GError        **error);
/* Wipes every secret; the link is not ready afterwards and never will be */
G_GNUC_INTERNAL void           _lrg_secure_link_clear         (LrgSecureLink  *self);
G_GNUC_INTERNAL void           _lrg_secure_link_free          (LrgSecureLink  *self);
/* @out has room for LRG_LINK_HELLO_SIZE */
G_GNUC_INTERNAL void           _lrg_secure_link_make_hello    (LrgSecureLink  *self,
                                                               guint8         *out);
G_GNUC_INTERNAL LrgLinkResult  _lrg_secure_link_receive_hello (LrgSecureLink  *self,
                                                               const guint8   *data,
                                                               gsize           size);
/* @out has room for @size + LRG_LINK_OVERHEAD; FALSE before the link is ready */
G_GNUC_INTERNAL gboolean       _lrg_secure_link_seal          (LrgSecureLink  *self,
                                                               guint32         magic,
                                                               gconstpointer   data,
                                                               gsize           size,
                                                               guint8         *out);
/* NULL for what the other end did not send on this link, or not for the first time */
G_GNUC_INTERNAL GBytes        *_lrg_secure_link_open          (LrgSecureLink  *self,
                                                               const guint8   *data,
                                                               gsize           size);

/* --- The parts, for the relay and the broadcast --- */

G_GNUC_INTERNAL void     _lrg_link_put_le    (guint8        *out,
                                              guint64        value,
                                              guint          size);
G_GNUC_INTERNAL guint64  _lrg_link_get_le    (const guint8  *in,
                                              guint          size);
G_GNUC_INTERNAL void     _lrg_link_hmac      (const guint8  *key,
                                              gsize          key_size,
                                              gconstpointer  a,
                                              gsize          a_size,
                                              gconstpointer  b,
                                              gsize          b_size,
                                              guint8        *out);
/* HKDF-SHA256 (RFC 5869) with one block of output */
G_GNUC_INTERNAL void     _lrg_link_hkdf      (gconstpointer  secret,
                                              gsize          secret_size,
                                              gconstpointer  salt,
                                              gsize          salt_size,
                                              gconstpointer  info,
                                              gsize          info_size,
                                              guint8        *out);
/* X25519 (RFC 7748); FALSE if @peer_public gives nothing secret */
G_GNUC_INTERNAL gboolean _lrg_link_x25519    (EVP_PKEY      *own,
                                              const guint8  *peer_public,
                                              guint8        *out);
/* ChaCha20-Poly1305 with a counter as nonce: @out gets @size bytes and the tag */
G_GNUC_INTERNAL gboolean _lrg_link_encrypt   (EVP_CIPHER_CTX *cipher,
                                              const guint8   *key,
                                              guint64         counter,
                                              gconstpointer   header,
                                              gsize           header_size,
                                              gconstpointer   data,
                                              gsize           size,
                                              guint8         *out);
/* @size counts the tag; @out gets that much less */
G_GNUC_INTERNAL gboolean _lrg_link_decrypt   (EVP_CIPHER_CTX *cipher,
                                              const guint8   *key,
                                              guint64         counter,
                                              gconstpointer   header,
                                              gsize           header_size,
                                              gconstpointer   data,
                                              gsize           size,
                                              guint8         *out);

G_END_DECLS
