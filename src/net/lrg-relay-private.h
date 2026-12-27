/* lrg-relay-private.h - what a relay and its clients say to one another
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * The protocol is described in docs/modules/net/relay.org ("On the wire");
 * whatever changes here changes there, and LRG_RELAY_VERSION with it.
 */

#pragma once

#include "lrg-relay-ticket.h"
#include "lrg-secure-link-private.h"

G_BEGIN_DECLS

#define LRG_RELAY_CONTROL_MAGIC  (0x594c524cu)   /* "LRLY" */
#define LRG_RELAY_DATA_MAGIC     (0x4452524cu)   /* "LRRD" */
#define LRG_RELAY_STREAM_MAGIC   (0x5352524cu)   /* "LRRS" */
#define LRG_RELAY_VERSION        (1u)

#define LRG_RELAY_TICKET_SIZE    (60u)
#define LRG_RELAY_COOKIE_SIZE    (16u)
#define LRG_RELAY_KNOCK_SIZE     (6u + LRG_RELAY_TICKET_SIZE)
#define LRG_RELAY_PLACE_SIZE     (19u)
#define LRG_RELAY_MAX_PLACES     (4u)            /* a member's addresses at home */
/* u32 magic, u64 session, u32 member */
#define LRG_RELAY_DATA_HEADER    (16u)
/* u32 magic, u64 session, u32 stream, u32 sequence, u8 flags */
#define LRG_RELAY_STREAM_HEADER  (21u)
/* u32 magic, u8 version, u8 kind, u64 session, u64 counter */
#define LRG_RELAY_CONTROL_HEADER (22u)
#define LRG_RELAY_MAX_DATAGRAM   (1220u)
#define LRG_RELAY_MAX_RECORD     (LRG_RELAY_MAX_DATAGRAM - LRG_RELAY_STREAM_HEADER)

/* Records on the way at one time, on either half of the way */
#define LRG_RELAY_WINDOW         (1024u)

#define LRG_RELAY_RECORD_KEY_FIRST  (1u << 0)    /* a viewer can begin here ... */
#define LRG_RELAY_RECORD_KEY_LAST   (1u << 1)    /* ... if it has all up to this */

typedef enum
{
	/* in the clear, with a tag where it says so */
	LRG_RELAY_KIND_KNOCK = 1,  /* client: ticket */
	LRG_RELAY_KIND_COOKIE,     /* relay: cookie */
	LRG_RELAY_KIND_JOIN,       /* client: ticket, cookie, counter, session before, flags, places, tag */
	LRG_RELAY_KIND_WELCOME,    /* relay: counter, session, place, seconds left, tag */
	LRG_RELAY_KIND_REFUSED,    /* relay: code, counter, tag */
	LRG_RELAY_KIND_REJOIN,     /* relay: session it does not know, or not from there */
	/* sealed with the keys of the session */
	LRG_RELAY_KIND_KEEP,       /* client: version of the members it holds, its clock */
	LRG_RELAY_KIND_PONG,       /* relay: its clock back, place */
	LRG_RELAY_KIND_MEMBERS,    /* relay: version, part, parts, entries */
	LRG_RELAY_KIND_BYE,        /* client */
	LRG_RELAY_KIND_HELD,       /* either: which records of the stream it holds */
	LRG_RELAY_KIND_START       /* relay: stream, the record a viewer begins with */
} LrgRelayKind;

/* Flags of a JOIN and of an entry of MEMBERS */
#define LRG_RELAY_FLAG_HIDDEN   (1u << 0)        /* addresses are not told to others */

struct _LrgRelayTicket
{
	guint8 bytes[LRG_RELAY_TICKET_SIZE];         /* what travels */
	guint8 key[LRG_LINK_SECRET_SIZE];            /* what does not */
};

/* A ticket's bytes taken apart */
typedef struct
{
	LrgRelayRole role;
	guint        member;
	gint64       valid_until;
	guint        bytes_per_second;
	guint8       room[16];
	guint8       serial[8];
} LrgRelayClaim;

G_GNUC_INTERNAL void     _lrg_relay_ticket_read   (const guint8  *bytes,
                                                   LrgRelayClaim *out);
/* Whether @bytes were made with @secret; gives the part that does not travel */
G_GNUC_INTERNAL gboolean _lrg_relay_ticket_check  (GBytes        *secret,
                                                   const guint8  *bytes,
                                                   guint8        *key);

/* --- Reading and writing: bounds are checked, @bad stays set --- */

typedef struct
{
	guint8 *data;
	gsize   size;
	gsize   at;
	gboolean bad;
} LrgWire;

G_GNUC_INTERNAL void     _lrg_wire_init       (LrgWire       *wire,
                                               guint8        *data,
                                               gsize          size);
G_GNUC_INTERNAL void     _lrg_wire_put        (LrgWire       *wire,
                                               guint64        value,
                                               guint          bytes);
G_GNUC_INTERNAL void     _lrg_wire_put_data   (LrgWire       *wire,
                                               gconstpointer  data,
                                               gsize          size);
G_GNUC_INTERNAL void     _lrg_wire_put_place  (LrgWire       *wire,
                                               GInetSocketAddress *place);
G_GNUC_INTERNAL guint64  _lrg_wire_get        (LrgWire       *wire,
                                               guint          bytes);
/* NULL when there is not so much */
G_GNUC_INTERNAL const guint8 *_lrg_wire_get_data (LrgWire    *wire,
                                               gsize          size);
/* NULL for none, and for what is no address */
G_GNUC_INTERNAL GInetSocketAddress *_lrg_wire_get_place (LrgWire *wire);
G_GNUC_INTERNAL gboolean _lrg_wire_same_place (GInetSocketAddress *a,
                                               GInetSocketAddress *b);

/* The beginning of every control datagram */
G_GNUC_INTERNAL void     _lrg_relay_begin     (LrgWire       *wire,
                                               guint8        *data,
                                               gsize          size,
                                               LrgRelayKind   kind);

/* --- A session's sealed control datagrams --- */

typedef struct
{
	EVP_CIPHER_CTX *cipher;
	guint64         session;
	guint8          send_key[LRG_LINK_SECRET_SIZE];
	guint8          receive_key[LRG_LINK_SECRET_SIZE];
	guint64         sent;
	guint64         received;    /* the newest */
	guint64         seen;        /* bit i: received - i was there */
} LrgRelaySeal;

G_GNUC_INTERNAL void     _lrg_relay_seal_init  (LrgRelaySeal  *self,
                                                const guint8  *ticket_key,
                                                guint64        session,
                                                gboolean       is_relay);
G_GNUC_INTERNAL void     _lrg_relay_seal_clear (LrgRelaySeal  *self);
/* @out has room for LRG_RELAY_CONTROL_HEADER + @size + LRG_LINK_TAG_SIZE; returns how much it is */
G_GNUC_INTERNAL gsize    _lrg_relay_seal_make  (LrgRelaySeal  *self,
                                                LrgRelayKind   kind,
                                                gconstpointer  data,
                                                gsize          size,
                                                guint8        *out);
/* Opens a control datagram in place of @out (room for @size); returns how much is in it, or -1 */
G_GNUC_INTERNAL gssize   _lrg_relay_seal_open  (LrgRelaySeal  *self,
                                                const guint8  *data,
                                                gsize          size,
                                                guint8        *out);

/* --- One half of the way of a stream: who has which record --- */

/*
 * The receiver says which record it lacks first, and of the ones after that
 * which it has. The sender sends again what is not among them and was sent
 * long enough ago.
 */
typedef struct
{
	guint32 base;                            /* all before it have arrived */
	guint8  held[LRG_RELAY_WINDOW / 8];      /* bit i: base + i has */
	gint64  sent_at[LRG_RELAY_WINDOW];       /* ms, by sequence; 0: not yet */
	guint8  again[LRG_RELAY_WINDOW / 8];     /* sent more than once */
	gint64  patience;                        /* ms until a record counts as lost */
	guint32 next;                            /* the first never sent */
} LrgStreamWindow;

#define LRG_RELAY_HELD_SIZE     (8u + LRG_RELAY_WINDOW / 8u)

G_GNUC_INTERNAL void     _lrg_stream_window_begin    (LrgStreamWindow *self,
                                                      guint32          base);
/* Takes what the receiver said; FALSE for nonsense */
G_GNUC_INTERNAL gboolean _lrg_stream_window_heard    (LrgStreamWindow *self,
                                                      gint64           now,
                                                      guint32          base,
                                                      const guint8    *held);
/* Whether @sequence is to be sent now; marks it as sent */
G_GNUC_INTERNAL gboolean _lrg_stream_window_take     (LrgStreamWindow *self,
                                                      guint32          sequence,
                                                      gint64           now);
/* The receiver's side: records one; FALSE if it was there or is out of the window */
G_GNUC_INTERNAL gboolean _lrg_stream_window_receive  (LrgStreamWindow *self,
                                                      guint32          sequence);
/* What it says about that: LRG_RELAY_WINDOW / 8 bytes, the first bit is the base's */
G_GNUC_INTERNAL void     _lrg_stream_window_describe (LrgStreamWindow *self,
                                                      guint8          *held);
/* Whether anything after the base has arrived, so that something is missing */
G_GNUC_INTERNAL gboolean _lrg_stream_window_has_gap  (LrgStreamWindow *self);

G_END_DECLS
