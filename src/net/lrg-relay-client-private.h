/* lrg-relay-client-private.h - the other end of an LrgRelayServer
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * Used by LrgNatTraversal (over the transport's socket), LrgMatchBroadcast
 * and LrgMatchViewer (each over one of its own).
 */

#pragma once

#include "lrg-datagram-socket.h"
#include "lrg-relay-private.h"

G_BEGIN_DECLS

/* Another player of the room */
typedef struct
{
	guint               number;
	gboolean            is_player;
	gboolean            hidden;
	GInetSocketAddress *place;     /* as the relay sees it; NULL when hidden */
	GPtrArray          *homes;     /* GInetSocketAddress, as it says itself */
} LrgRelayMember;

/* Any may be NULL. They may not free the client. */
typedef struct
{
	/* the list of members is new */
	void (*members) (gpointer       user_data);
	/* a datagram of another player */
	void (*data)    (guint          member,
	                 const guint8  *data,
	                 gsize          size,
	                 gpointer       user_data);
	/* a viewer: the stream begins at @sequence */
	void (*start)   (guint32        stream,
	                 guint32        sequence,
	                 gpointer       user_data);
	void (*record)  (guint32        stream,
	                 guint32        sequence,
	                 const guint8  *data,
	                 gsize          size,
	                 gpointer       user_data);
	/* the host: what the relay has of the stream */
	void (*held)    (guint32        stream,
	                 guint32        base,
	                 const guint8  *held,
	                 gpointer       user_data);
} LrgRelayEvents;

typedef enum
{
	LRG_RELAY_STATE_KNOCKING,
	LRG_RELAY_STATE_JOINING,
	LRG_RELAY_STATE_IN,
	LRG_RELAY_STATE_OUT            /* for good: see the error */
} LrgRelayState;

typedef struct
{
	LrgDatagramSocket  *socket;
	GInetSocketAddress *relay;
	LrgRelayTicket     *ticket;
	LrgRelayEvents      events;
	gpointer            user_data;

	LrgRelayState       state;
	GError             *error;         /* why it is out, or does not get in */
	GPtrArray          *homes;         /* GInetSocketAddress */
	gboolean            hidden;
	gint64              now;
	gint64              began_at;      /* since when it tries to get in */
	gint64              asked_at;
	gint64              wait;          /* until it asks again */
	guint               tries;
	guint               joins;         /* with this cookie */
	guint8              cookie[LRG_RELAY_COOKIE_SIZE];
	guint64             counter;       /* of the last join */
	LrgRelaySeal        seal;
	gint64              heard;
	gint64              kept_at;
	GInetSocketAddress *place;         /* its own, as the relay sees it */
	gint64              seconds_left;  /* of the ticket */
	gint64              left_at;
	gdouble             rtt;           /* seconds; below 0: not known */

	GPtrArray          *members;       /* LrgRelayMember */
	guint32             version;
	GPtrArray          *arriving;      /* members of a version not yet whole */
	guint32             arriving_version;
	guint32             arriving_parts;
} LrgRelayClient;

/* Parses a numeric address */
G_GNUC_INTERNAL GInetSocketAddress *_lrg_relay_parse_address (const gchar  *host,
                                                              guint16       port,
                                                              GError      **error);
G_GNUC_INTERNAL LrgRelayClient *_lrg_relay_client_new  (LrgDatagramSocket    *socket,
                                                        GInetSocketAddress   *relay,
                                                        const LrgRelayTicket *ticket,
                                                        const LrgRelayEvents *events,
                                                        gpointer              user_data);
/* Says good-bye */
G_GNUC_INTERNAL void     _lrg_relay_client_free        (LrgRelayClient       *self);
/* A new ticket for the same member; it goes in with it at once */
G_GNUC_INTERNAL void     _lrg_relay_client_set_ticket  (LrgRelayClient       *self,
                                                        const LrgRelayTicket *ticket);
G_GNUC_INTERNAL void     _lrg_relay_client_add_home    (LrgRelayClient       *self,
                                                        GInetSocketAddress   *home);
/* Asks and keeps up; @now in milliseconds */
G_GNUC_INTERNAL void     _lrg_relay_client_step        (LrgRelayClient       *self,
                                                        gint64                now);
/* TRUE if it came from the relay, whatever it was */
G_GNUC_INTERNAL gboolean _lrg_relay_client_receive     (LrgRelayClient       *self,
                                                        GInetSocketAddress   *from,
                                                        GBytes               *datagram);
/* Reads all that waits in a socket of its own */
G_GNUC_INTERNAL void     _lrg_relay_client_pump        (LrgRelayClient       *self);
G_GNUC_INTERNAL gboolean _lrg_relay_client_send_data   (LrgRelayClient       *self,
                                                        guint                 member,
                                                        gconstpointer         data,
                                                        gsize                 size);
G_GNUC_INTERNAL gboolean _lrg_relay_client_send_record (LrgRelayClient       *self,
                                                        guint32               stream,
                                                        guint32               sequence,
                                                        guint8                flags,
                                                        gconstpointer         data,
                                                        gsize                 size);
G_GNUC_INTERNAL void     _lrg_relay_client_send_held   (LrgRelayClient       *self,
                                                        guint32               stream,
                                                        LrgStreamWindow      *window);

G_END_DECLS
