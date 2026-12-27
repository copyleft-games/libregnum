/* lrg-nat-traversal.c - players behind routers find one another
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * Every peer has candidates: the address the relay sees, those it gives
 * itself, and any its datagrams came from. To each of them hellos of the
 * transport's link are sent, at both ends at about the same time. The first
 * ones open the own router, the next ones get through. A hello says whose it
 * is and proves it, so one may come from an address nobody knew.
 *
 * What a hello has reached is measured with probes, sealed as all else. A
 * way that has answered a short while ago is alive; the transport's route is
 * a live one, or the relay.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_NET

#include "lrg-nat-traversal.h"
#include "lrg-relay-client-private.h"
#include "../replay/lrg-udp-transport-private.h"
#include "../lrg-log.h"

#include <string.h>

/* All in milliseconds */
#define MAX_CANDIDATES   (12u)
#define PUNCH_INTERVAL   (100)      /* hellos while a way may open any moment */
#define PUNCH_TIME       (5000)
#define SLOW_INTERVAL    (5000)     /* and after that: a router may change */
#define ROUTE_INTERVAL   (250)      /* probes on the way in use ... */
#define SPARE_INTERVAL   (1000)     /* ... and on the others */
#define ALIVE            (1500)     /* for so long after an answer a way in use is */
#define SPARE_ALIVE      (5000)
#define DOUBT            (600)      /* to answer in, when its address seems to have changed */
#define RELAY_GAIN       (0.030)    /* seconds a relay has to be faster by */

/* What a sealed probe says */
#define PROBE_ASK        (1u)
#define PROBE_ANSWER     (2u)
#define PROBE_SIZE       (9u)       /* kind, u64 the asker's clock */

#define STRANGERS_AT_ONCE  (16.0)      /* new addresses of one player that are answered ... */
#define STRANGERS_A_SECOND (1.0)       /* ... and then so many more */

typedef struct
{
	GInetSocketAddress *address;       /* NULL: the relay */
	gint64              tried;         /* a hello or a probe went there */
	gint64              answered;      /* 0: never */
	gdouble             rtt;           /* seconds */
} Way;

typedef struct
{
	guint     number;
	gboolean  present;                 /* in the relay's list */
	GArray   *ways;                    /* Way; the first is the relay */
	guint     route;                   /* which of them is in use */
	gint64    punch_from;
	LrgPeerPath path;                  /* as last told */
	gdouble   strangers;               /* new addresses it may still be heard from */
	gint64    strangers_at;
} Mate;

struct _LrgNatTraversal
{
	GObject              parent_instance;

	LrgUdpTransport     *transport;
	LrgRelayClient      *relay;
	GPtrArray           *mates;        /* Mate */
	gboolean             direct;
	gint64               now;
	GInetSocketAddress  *place;        /* where the relay saw this machine last */

	LrgRollbackTimeFunc  time_func;
	gpointer             time_data;
	GDestroyNotify       time_destroy;
};

enum
{
	SIGNAL_PEER_PATH,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_ENUM_TYPE (LrgPeerPath, lrg_peer_path,
                    G_DEFINE_ENUM_VALUE (LRG_PEER_PATH_NONE, "none"),
                    G_DEFINE_ENUM_VALUE (LRG_PEER_PATH_RELAY, "relay"),
                    G_DEFINE_ENUM_VALUE (LRG_PEER_PATH_DIRECT, "direct"))
G_DEFINE_FINAL_TYPE (LrgNatTraversal, lrg_nat_traversal, G_TYPE_OBJECT)

static void
way_clear (Way *way)
{
	g_clear_object (&way->address);
}

static void
mate_free (Mate *mate)
{
	g_clear_pointer (&mate->ways, g_array_unref);
	g_free (mate);
}

static void
lrg_nat_traversal_finalize (GObject *object)
{
	LrgNatTraversal *self = LRG_NAT_TRAVERSAL (object);

	if (self->transport != NULL)
		_lrg_udp_transport_set_hooks (self->transport, NULL, NULL);
	g_clear_pointer (&self->relay, _lrg_relay_client_free);
	g_clear_pointer (&self->mates, g_ptr_array_unref);
	g_clear_object (&self->transport);
	g_clear_object (&self->place);
	if (self->time_destroy != NULL)
		self->time_destroy (self->time_data);

	G_OBJECT_CLASS (lrg_nat_traversal_parent_class)->finalize (object);
}

static void
lrg_nat_traversal_class_init (LrgNatTraversalClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_nat_traversal_finalize;

	/**
	 * LrgNatTraversal::peer-path:
	 * @self: the traversal
	 * @peer: the number of a player
	 * @path: the #LrgPeerPath it is reached by from now on
	 *
	 * Emitted at the end of lrg_nat_traversal_update().
	 *
	 * Since: 0.44
	 */
	signals[SIGNAL_PEER_PATH] =
		g_signal_new ("peer-path", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 2, G_TYPE_UINT, LRG_TYPE_PEER_PATH);
}

static void
lrg_nat_traversal_init (LrgNatTraversal *self)
{
	self->direct = TRUE;
	self->mates = g_ptr_array_new_with_free_func ((GDestroyNotify) mate_free);
}

/* ==========================================================================
 * Ways
 * ========================================================================== */

static Mate *
find_mate (LrgNatTraversal *self,
           guint            number)
{
	guint i;

	for (i = 0; i < self->mates->len; i++)
	{
		Mate *mate = g_ptr_array_index (self->mates, i);

		if (mate->number == number)
			return mate;
	}
	return NULL;
}

static Way *
get_way (Mate  *mate,
         guint  index)
{
	return &g_array_index (mate->ways, Way, index);
}

static Way *
find_way (Mate               *mate,
          GInetSocketAddress *address)
{
	guint i;

	if (address == NULL)
		return get_way (mate, 0);
	for (i = 1; i < mate->ways->len; i++)
		if (_lrg_wire_same_place (get_way (mate, i)->address, address))
			return get_way (mate, i);
	return NULL;
}

/* A way to try; the one that was silent longest makes room */
static Way *
add_way (Mate               *mate,
         GInetSocketAddress *address)
{
	Way    way = { NULL, G_MININT64 / 2, 0, -1.0 };
	guint  oldest = 0;
	guint  i;

	if (find_way (mate, address) != NULL)
		return find_way (mate, address);
	if (mate->ways->len > MAX_CANDIDATES)
	{
		for (i = 1; i < mate->ways->len; i++)
			if (i != mate->route &&
			    (oldest == 0 || get_way (mate, i)->answered < get_way (mate, oldest)->answered))
				oldest = i;
		g_array_remove_index (mate->ways, oldest);
		if (mate->route > oldest)
			mate->route--;
	}
	way.address = g_object_ref (address);
	g_array_append_val (mate->ways, way);
	return get_way (mate, mate->ways->len - 1);
}

static void
ask (LrgNatTraversal *self,
     Mate            *mate,
     Way             *way)
{
	guint8 probe[PROBE_SIZE];

	probe[0] = PROBE_ASK;
	_lrg_link_put_le (probe + 1, (guint64) self->now, 8);
	way->tried = self->now;
	/* where nothing was heard yet a hello says who this is */
	if (way->answered == 0)
		_lrg_udp_transport_send_hello (self->transport, mate->number, way->address);
	_lrg_udp_transport_send_probe (self->transport, mate->number, way->address, probe, sizeof probe);
}

/* ==========================================================================
 * What the transport tells
 * ========================================================================== */

static gboolean
on_relay_received (GInetSocketAddress *from,
                   GBytes             *data,
                   gpointer            user_data)
{
	LrgNatTraversal *self = user_data;

	return _lrg_relay_client_receive (self->relay, from, data);
}

static void
on_relay_send (guint         peer,
               gconstpointer data,
               gsize         size,
               gpointer      user_data)
{
	LrgNatTraversal *self = user_data;

	_lrg_relay_client_send_data (self->relay, peer, data, size);
}

/* FALSE: it is not to be answered. A hello can be recorded and sent again
 * from any address, so only so many new ones are looked at. */
static gboolean
on_heard (guint               peer,
          GInetSocketAddress *from,
          gpointer            user_data)
{
	LrgNatTraversal *self = user_data;
	Mate            *mate = find_mate (self, peer);
	Way             *way;

	if (from == NULL)
		return TRUE;
	if (mate == NULL)
		return FALSE;
	way = find_way (mate, from);
	if (way == NULL)
	{
		mate->strangers = MIN (mate->strangers + (gdouble) (self->now - mate->strangers_at) * STRANGERS_A_SECOND / 1000.0,
		                       STRANGERS_AT_ONCE);
		mate->strangers_at = self->now;
		if (mate->strangers < 1.0)
			return FALSE;
		mate->strangers -= 1.0;
		if (!self->direct)
			return TRUE;
		way = add_way (mate, from);
	}
	if (!self->direct)
		return TRUE;
	/* its router lets this one's in now: do not wait for the next round */
	if (way->answered == 0 && self->now - way->tried >= PUNCH_INTERVAL / 4)
		ask (self, mate, way);
	return TRUE;
}

static void
on_probed (guint               peer,
           GInetSocketAddress *from,
           GBytes             *probe,
           gpointer            user_data)
{
	LrgNatTraversal *self = user_data;
	Mate            *mate = find_mate (self, peer);
	Way             *way = mate != NULL ? find_way (mate, from) : NULL;
	gsize            size;
	const guint8    *data = g_bytes_get_data (probe, &size);
	guint8           answer[PROBE_SIZE];
	gint64           sent;
	gdouble          rtt;

	if (mate == NULL || size != PROBE_SIZE || (from != NULL && !self->direct))
		return;
	if (data[0] == PROBE_ASK)
	{
		memcpy (answer, data, sizeof answer);
		answer[0] = PROBE_ANSWER;
		_lrg_udp_transport_send_probe (self->transport, peer, from, answer, sizeof answer);
		return;
	}
	sent = (gint64) _lrg_link_get_le (data + 1, 8);
	if (way == NULL || data[0] != PROBE_ANSWER || sent > self->now)
		return;
	rtt = (gdouble) (self->now - sent) / 1000.0;
	way->rtt = way->rtt < 0.0 ? rtt : way->rtt + (rtt - way->rtt) * 0.25;
	way->answered = MAX (self->now, 1);
}

/* ==========================================================================
 * What the relay tells
 * ========================================================================== */

/* Its address or this one's is new: the way in use has to answer soon */
static void
doubt (LrgNatTraversal *self,
       Mate            *mate)
{
	Way *used = get_way (mate, mate->route);

	if (mate->route != 0)
		used->answered = MIN (used->answered, MAX (self->now - ALIVE + DOUBT, 1));
	mate->punch_from = self->now;
}

static void
on_members (gpointer user_data)
{
	LrgNatTraversal *self = user_data;
	guint            own = _lrg_udp_transport_get_number (self->transport);
	gboolean         moved = self->place != NULL && !_lrg_wire_same_place (self->place, self->relay->place);
	guint            i;
	guint            k;

	for (i = 0; i < self->mates->len; i++)
	{
		Mate *mate = g_ptr_array_index (self->mates, i);

		mate->present = FALSE;
		if (moved)
			doubt (self, mate);
	}
	g_set_object (&self->place, self->relay->place);
	for (i = 0; i < self->relay->members->len; i++)
	{
		const LrgRelayMember *member = g_ptr_array_index (self->relay->members, i);
		g_autoptr(GError)     error = NULL;
		Mate                 *mate;
		guint                 before;

		if (member->number == own)
			continue;
		mate = find_mate (self, member->number);
		if (mate == NULL)
		{
			Way relay = { NULL, G_MININT64 / 2, 0, -1.0 };

			if (!_lrg_udp_transport_add_unplaced (self->transport, member->number, &error))
			{
				lrg_log_warning ("Player %u: %s", member->number, error->message);
				continue;
			}
			mate = g_new0 (Mate, 1);
			mate->number = member->number;
			mate->ways = g_array_new (FALSE, FALSE, sizeof (Way));
			g_array_set_clear_func (mate->ways, (GDestroyNotify) way_clear);
			g_array_append_val (mate->ways, relay);
			mate->punch_from = self->now;
			mate->strangers = STRANGERS_AT_ONCE;
			mate->strangers_at = self->now;
			_lrg_udp_transport_set_route (self->transport, mate->number, NULL);
			g_ptr_array_add (self->mates, mate);
		}
		mate->present = TRUE;
		if (!self->direct)
			continue;
		before = mate->ways->len;
		if (member->place != NULL && find_way (mate, member->place) == NULL)
		{
			add_way (mate, member->place);
			doubt (self, mate);
		}
		for (k = 0; k < member->homes->len; k++)
			add_way (mate, g_ptr_array_index (member->homes, k));
		if (mate->ways->len != before)
			mate->punch_from = self->now;
	}
}

static void
on_data (guint         member,
         const guint8 *data,
         gsize         size,
         gpointer      user_data)
{
	LrgNatTraversal *self = user_data;

	_lrg_udp_transport_take (self->transport, member, data, size);
}

/* ==========================================================================
 * Choosing
 * ========================================================================== */

static gboolean
is_alive (LrgNatTraversal *self,
          const Way       *way,
          gboolean         in_use)
{
	return way->answered != 0 && self->now - way->answered < (in_use ? ALIVE : SPARE_ALIVE);
}

static void
choose (LrgNatTraversal *self,
        Mate            *mate)
{
	const Way *used = get_way (mate, mate->route);
	gboolean   broken = mate->route != 0 && !is_alive (self, used, TRUE);
	guint      best = 0;
	guint      i;

	/* 1. The fastest of the live direct ones. The one in use is given up
	 *    only for one that is clearly better, or they would flutter. */
	if (mate->route != 0 && !broken)
		best = mate->route;
	for (i = 1; i < mate->ways->len; i++)
	{
		const Way *way = get_way (mate, i);

		/* what broke one way may have broken this one: it has to have
		 * answered since */
		if (i == mate->route || !is_alive (self, way, TRUE) || (broken && way->answered <= used->answered))
			continue;
		if (best == 0 || way->rtt < get_way (mate, best)->rtt * (best == mate->route ? 0.8 : 1.0) -
		                            (best == mate->route ? 0.002 : 0.0))
			best = i;
	}
	/* 2. The relay only if there is none, or it is a good deal faster */
	if (best != 0 && is_alive (self, get_way (mate, 0), FALSE) &&
	    get_way (mate, 0)->rtt < get_way (mate, best)->rtt - RELAY_GAIN * (mate->route == 0 ? 0.5 : 1.0))
		best = 0;
	if (best == mate->route)
		return;
	/* the direct way broke: perhaps a router was started anew */
	if (best == 0 && broken)
		mate->punch_from = self->now;
	mate->route = best;
	_lrg_udp_transport_set_route (self->transport, mate->number, get_way (mate, best)->address);
}

static void
care_for (LrgNatTraversal *self,
          Mate            *mate)
{
	guint i;

	choose (self, mate);
	for (i = 0; i < mate->ways->len; i++)
	{
		Way    *way = get_way (mate, i);
		gint64  interval;

		if (i == 0 && self->relay->state != LRG_RELAY_STATE_IN)
			continue;
		if (i == mate->route && (i != 0 || lrg_udp_transport_is_peer_ready (self->transport, mate->number)))
			/* an answer is missing: find out quickly whether that was chance */
			interval = self->now - way->answered > 2 * ROUTE_INTERVAL ? PUNCH_INTERVAL : ROUTE_INTERVAL;
		else if (is_alive (self, way, FALSE))
			interval = SPARE_INTERVAL;
		else if (i == 0 || self->now - mate->punch_from < PUNCH_TIME)
			interval = PUNCH_INTERVAL;
		else
			interval = SLOW_INTERVAL;
		if (self->now - way->tried >= interval)
		{
			/* silent for long: it has to be told again who this is */
			if (i != mate->route && !is_alive (self, way, FALSE))
				way->answered = 0;
			ask (self, mate, way);
		}
	}
}

/* The address this machine has in the network the relay is reached by */
static void
find_home (LrgNatTraversal *self)
{
	GInetSocketAddress       *local = lrg_datagram_socket_get_local_address (_lrg_udp_transport_get_socket (self->transport));
	GInetAddress             *address = g_inet_socket_address_get_address (local);
	guint16                   port = g_inet_socket_address_get_port (local);
	g_autoptr(GSocket)        socket = NULL;
	g_autoptr(GSocketAddress) found = NULL;
	g_autoptr(GSocketAddress) home = NULL;

	if (!g_inet_address_get_is_any (address))
	{
		_lrg_relay_client_add_home (self->relay, local);
		return;
	}
	/* connecting a datagram socket sends nothing, but it picks an address */
	socket = g_socket_new (g_socket_address_get_family (G_SOCKET_ADDRESS (self->relay->relay)),
	                       G_SOCKET_TYPE_DATAGRAM, G_SOCKET_PROTOCOL_UDP, NULL);
	if (socket == NULL || !g_socket_connect (socket, G_SOCKET_ADDRESS (self->relay->relay), NULL, NULL))
		return;
	found = g_socket_get_local_address (socket, NULL);
	if (found == NULL || !G_IS_INET_SOCKET_ADDRESS (found))
		return;
	home = g_inet_socket_address_new (g_inet_socket_address_get_address (G_INET_SOCKET_ADDRESS (found)), port);
	_lrg_relay_client_add_home (self->relay, G_INET_SOCKET_ADDRESS (home));
}

void
lrg_nat_traversal_update (LrgNatTraversal *self)
{
	g_autoptr(LrgNatTraversal) alive = NULL;
	guint                      i;

	g_return_if_fail (LRG_IS_NAT_TRAVERSAL (self));

	alive = g_object_ref (self);
	self->now = (self->time_func != NULL ? self->time_func (self->time_data) : g_get_monotonic_time ()) / 1000;
	self->relay->hidden = !self->direct;
	_lrg_relay_client_step (self->relay, self->now);
	_lrg_udp_transport_pump (self->transport);
	for (i = 0; i < self->mates->len; i++)
		care_for (self, g_ptr_array_index (self->mates, i));
	/* a handler may do anything but free the mates: they go with the object */
	for (i = 0; i < self->mates->len; i++)
	{
		Mate        *mate = g_ptr_array_index (self->mates, i);
		LrgPeerPath  path = lrg_nat_traversal_get_peer_path (self, mate->number);

		if (path == mate->path)
			continue;
		mate->path = path;
		g_signal_emit (self, signals[SIGNAL_PEER_PATH], 0, mate->number, path);
	}
}

/* ==========================================================================
 * Settings and questions
 * ========================================================================== */

LrgNatTraversal *
lrg_nat_traversal_new (LrgUdpTransport       *transport,
                       const gchar           *relay_host,
                       guint16                relay_port,
                       const LrgRelayTicket  *ticket,
                       GError               **error)
{
	static const LrgTransportHooks hooks = { on_relay_received, on_relay_send, on_heard, on_probed };
	static const LrgRelayEvents    events = { on_members, on_data, NULL, NULL, NULL };
	g_autoptr(GInetSocketAddress)  relay = NULL;
	LrgNatTraversal               *self;

	g_return_val_if_fail (LRG_IS_UDP_TRANSPORT (transport), NULL);
	g_return_val_if_fail (relay_host != NULL, NULL);
	g_return_val_if_fail (ticket != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!_lrg_udp_transport_has_key (transport))
	{
		g_set_error_literal (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_KEY,
		                     "Set the key of the transport first: without one nobody proves who they are");
		return NULL;
	}
	if ((lrg_relay_ticket_get_role (ticket) & LRG_RELAY_ROLE_PLAYER) == 0 ||
	    lrg_relay_ticket_get_member (ticket) != _lrg_udp_transport_get_number (transport))
	{
		g_set_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET,
		             "The ticket is not one for player %u", _lrg_udp_transport_get_number (transport));
		return NULL;
	}
	relay = _lrg_relay_parse_address (relay_host, relay_port, error);
	if (relay == NULL)
		return NULL;
	self = g_object_new (LRG_TYPE_NAT_TRAVERSAL, NULL);
	self->transport = g_object_ref (transport);
	self->relay = _lrg_relay_client_new (_lrg_udp_transport_get_socket (transport), relay, ticket, &events, self);
	_lrg_udp_transport_set_hooks (transport, &hooks, self);
	find_home (self);
	return self;
}

void
lrg_nat_traversal_set_time_func (LrgNatTraversal     *self,
                                 LrgRollbackTimeFunc  func,
                                 gpointer             user_data,
                                 GDestroyNotify       destroy)
{
	g_return_if_fail (LRG_IS_NAT_TRAVERSAL (self));

	if (self->time_destroy != NULL)
		self->time_destroy (self->time_data);
	self->time_func = func;
	self->time_data = user_data;
	self->time_destroy = destroy;
}

void
lrg_nat_traversal_set_direct (LrgNatTraversal *self,
                              gboolean         direct)
{
	g_return_if_fail (LRG_IS_NAT_TRAVERSAL (self));

	self->direct = direct != FALSE;
}

gboolean
lrg_nat_traversal_get_direct (LrgNatTraversal *self)
{
	g_return_val_if_fail (LRG_IS_NAT_TRAVERSAL (self), FALSE);

	return self->direct;
}

gboolean
lrg_nat_traversal_add_local_address (LrgNatTraversal  *self,
                                     const gchar      *host,
                                     guint16           port,
                                     GError          **error)
{
	g_autoptr(GInetSocketAddress) home = NULL;

	g_return_val_if_fail (LRG_IS_NAT_TRAVERSAL (self), FALSE);
	g_return_val_if_fail (host != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	home = _lrg_relay_parse_address (host, port != 0 ? port : lrg_udp_transport_get_port (self->transport), error);
	if (home == NULL)
		return FALSE;
	_lrg_relay_client_add_home (self->relay, home);
	return TRUE;
}

gboolean
lrg_nat_traversal_set_ticket (LrgNatTraversal       *self,
                              const LrgRelayTicket  *ticket,
                              GError               **error)
{
	g_return_val_if_fail (LRG_IS_NAT_TRAVERSAL (self), FALSE);
	g_return_val_if_fail (ticket != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (lrg_relay_ticket_get_member (ticket) != _lrg_udp_transport_get_number (self->transport))
	{
		g_set_error (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET,
		             "The ticket is not one for player %u", _lrg_udp_transport_get_number (self->transport));
		return FALSE;
	}
	_lrg_relay_client_set_ticket (self->relay, ticket);
	return TRUE;
}

gboolean
lrg_nat_traversal_is_connected (LrgNatTraversal *self)
{
	g_return_val_if_fail (LRG_IS_NAT_TRAVERSAL (self), FALSE);

	return self->relay->state == LRG_RELAY_STATE_IN;
}

gboolean
lrg_nat_traversal_check (LrgNatTraversal  *self,
                         GError          **error)
{
	g_return_val_if_fail (LRG_IS_NAT_TRAVERSAL (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (self->relay->error == NULL)
		return TRUE;
	if (error != NULL)
		*error = g_error_copy (self->relay->error);
	return FALSE;
}

gint64
lrg_nat_traversal_get_ticket_time (LrgNatTraversal *self)
{
	g_return_val_if_fail (LRG_IS_NAT_TRAVERSAL (self), -1);

	if (self->relay->seconds_left == G_MAXINT64)
		return -1;
	return MAX (self->relay->seconds_left - (self->now - self->relay->left_at) / 1000, 0);
}

static gchar *
describe (GInetSocketAddress *address)
{
	return address == NULL ? NULL : g_socket_connectable_to_string (G_SOCKET_CONNECTABLE (address));
}

gchar *
lrg_nat_traversal_get_public_address (LrgNatTraversal *self)
{
	g_return_val_if_fail (LRG_IS_NAT_TRAVERSAL (self), NULL);

	return describe (self->relay->place);
}

LrgPeerPath
lrg_nat_traversal_get_peer_path (LrgNatTraversal *self,
                                 guint            peer)
{
	Mate *mate;

	g_return_val_if_fail (LRG_IS_NAT_TRAVERSAL (self), LRG_PEER_PATH_NONE);

	mate = find_mate (self, peer);
	if (mate == NULL)
		return LRG_PEER_PATH_NONE;
	if (mate->route != 0)
		return LRG_PEER_PATH_DIRECT;
	return mate->present && self->relay->state == LRG_RELAY_STATE_IN ? LRG_PEER_PATH_RELAY : LRG_PEER_PATH_NONE;
}

gchar *
lrg_nat_traversal_get_peer_address (LrgNatTraversal *self,
                                    guint            peer)
{
	Mate *mate;

	g_return_val_if_fail (LRG_IS_NAT_TRAVERSAL (self), NULL);

	mate = find_mate (self, peer);
	return mate == NULL ? NULL : describe (get_way (mate, mate->route)->address);
}

gdouble
lrg_nat_traversal_get_peer_ping (LrgNatTraversal *self,
                                 guint            peer)
{
	Mate *mate;

	g_return_val_if_fail (LRG_IS_NAT_TRAVERSAL (self), -1.0);

	mate = find_mate (self, peer);
	return mate == NULL ? -1.0 : get_way (mate, mate->route)->rtt;
}
