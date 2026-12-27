/* lrg-sealed-transport.c - encryption around any transport
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 */

#include "config.h"

#include "lrg-sealed-transport.h"
#include "../net/lrg-secure-link-private.h"

/* Links made for strangers, who only said that they are somebody */
#define MAX_STRANGERS  (64u)

typedef struct
{
	LrgSecureLink *link;
	gboolean       invited;    /* this end sent to it */
} Peer;

struct _LrgSealedTransport
{
	GObject               parent_instance;

	LrgRollbackTransport *carrier;
	guint                 local_address;
	GBytes               *key;
	GHashTable           *peers;      /* GUINT_TO_POINTER (peer) -> Peer */
	guint64               n_rejected;
};

G_STATIC_ASSERT (LRG_SEALED_TRANSPORT_OVERHEAD == LRG_LINK_OVERHEAD);

static void lrg_sealed_transport_iface_init (LrgRollbackTransportInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgSealedTransport, lrg_sealed_transport, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_ROLLBACK_TRANSPORT,
                                                      lrg_sealed_transport_iface_init))

static void
peer_free (Peer *peer)
{
	_lrg_secure_link_free (peer->link);
	g_free (peer);
}

static void
lrg_sealed_transport_finalize (GObject *object)
{
	LrgSealedTransport *self = LRG_SEALED_TRANSPORT (object);

	g_clear_pointer (&self->peers, g_hash_table_unref);
	g_clear_pointer (&self->key, g_bytes_unref);
	g_clear_object (&self->carrier);

	G_OBJECT_CLASS (lrg_sealed_transport_parent_class)->finalize (object);
}

static void
lrg_sealed_transport_class_init (LrgSealedTransportClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_sealed_transport_finalize;
}

static void
lrg_sealed_transport_init (LrgSealedTransport *self)
{
	self->peers = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, (GDestroyNotify) peer_free);
}

LrgSealedTransport *
lrg_sealed_transport_new (LrgRollbackTransport  *carrier,
                          guint                  local_address,
                          GBytes                *key,
                          GError               **error)
{
	LrgSealedTransport *self;

	g_return_val_if_fail (LRG_IS_ROLLBACK_TRANSPORT (carrier), NULL);
	g_return_val_if_fail (key != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!_lrg_secure_link_check_key (key, error))
		return NULL;
	self = g_object_new (LRG_TYPE_SEALED_TRANSPORT, NULL);
	self->carrier = g_object_ref (carrier);
	self->local_address = local_address;
	self->key = g_bytes_ref (key);
	return self;
}

LrgRollbackTransport *
lrg_sealed_transport_get_carrier (LrgSealedTransport *self)
{
	g_return_val_if_fail (LRG_IS_SEALED_TRANSPORT (self), NULL);

	return self->carrier;
}

static Peer *
find_peer (LrgSealedTransport  *self,
           guint                number,
           GBytes              *key,
           GError             **error)
{
	Peer          *peer = g_hash_table_lookup (self->peers, GUINT_TO_POINTER (number));
	LrgSecureLink *link;

	if (peer != NULL && key == NULL)
		return peer;
	link = _lrg_secure_link_new (self->local_address, number, key != NULL ? key : self->key, error);
	if (link == NULL)
		return NULL;
	if (peer == NULL)
	{
		peer = g_new0 (Peer, 1);
		g_hash_table_insert (self->peers, GUINT_TO_POINTER (number), peer);
	}
	g_clear_pointer (&peer->link, _lrg_secure_link_free);
	peer->link = link;
	return peer;
}

gboolean
lrg_sealed_transport_set_peer_key (LrgSealedTransport  *self,
                                   guint                peer,
                                   GBytes              *key,
                                   GError             **error)
{
	Peer *state;

	g_return_val_if_fail (LRG_IS_SEALED_TRANSPORT (self), FALSE);
	g_return_val_if_fail (key != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	state = find_peer (self, peer, key, error);
	if (state != NULL)
		state->invited = TRUE;
	return state != NULL;
}

gboolean
lrg_sealed_transport_remove_peer (LrgSealedTransport *self,
                                  guint               peer)
{
	g_return_val_if_fail (LRG_IS_SEALED_TRANSPORT (self), FALSE);

	return g_hash_table_remove (self->peers, GUINT_TO_POINTER (peer));
}

gboolean
lrg_sealed_transport_is_peer_ready (LrgSealedTransport *self,
                                    guint               peer)
{
	const Peer *state;

	g_return_val_if_fail (LRG_IS_SEALED_TRANSPORT (self), FALSE);

	state = g_hash_table_lookup (self->peers, GUINT_TO_POINTER (peer));
	return state != NULL && state->link->ready;
}

guint64
lrg_sealed_transport_get_n_rejected (LrgSealedTransport *self)
{
	g_return_val_if_fail (LRG_IS_SEALED_TRANSPORT (self), 0);

	return self->n_rejected;
}

static void
send_hello (LrgSealedTransport *self,
            guint               number,
            Peer               *peer)
{
	guint8            hello[LRG_LINK_HELLO_SIZE];
	g_autoptr(GBytes) packet = NULL;

	_lrg_secure_link_make_hello (peer->link, hello);
	packet = g_bytes_new (hello, sizeof hello);
	lrg_rollback_transport_send (self->carrier, number, packet);
}

static void
lrg_sealed_transport_send (LrgRollbackTransport *transport,
                           guint                 number,
                           GBytes               *packet)
{
	LrgSealedTransport *self = LRG_SEALED_TRANSPORT (transport);
	Peer               *peer = find_peer (self, number, NULL, NULL);
	g_autoptr(GBytes)   sealed = NULL;
	gconstpointer       data;
	guint8             *out;
	gsize               size;

	if (peer == NULL)
		return;
	peer->invited = TRUE;
	if (!peer->link->ready)
	{
		send_hello (self, number, peer);
		return;
	}
	data = g_bytes_get_data (packet, &size);
	out = g_malloc (size + LRG_LINK_OVERHEAD);
	if (_lrg_secure_link_seal (peer->link, LRG_LINK_DATA_MAGIC, data, size, out))
	{
		sealed = g_bytes_new_take (out, size + LRG_LINK_OVERHEAD);
		lrg_rollback_transport_send (self->carrier, number, sealed);
	}
	else
		g_free (out);
}

/* The peer a packet claims to be of; makes a link for a stranger's hello, as
 * long as there are not too many of them */
static Peer *
find_sender (LrgSealedTransport *self,
             guint               number,
             gboolean            is_hello)
{
	Peer           *peer = g_hash_table_lookup (self->peers, GUINT_TO_POINTER (number));
	GHashTableIter  iter;
	gpointer        value;
	guint           strangers = 0;

	if (peer != NULL || !is_hello)
		return peer;
	g_hash_table_iter_init (&iter, self->peers);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		strangers += ((Peer *) value)->invited || ((Peer *) value)->link->ready ? 0 : 1;
	return strangers < MAX_STRANGERS ? find_peer (self, number, NULL, NULL) : NULL;
}

static GBytes *
lrg_sealed_transport_receive (LrgRollbackTransport *transport,
                              guint                *number)
{
	LrgSealedTransport *self = LRG_SEALED_TRANSPORT (transport);

	for (;;)
	{
		g_autoptr(GBytes) packet = lrg_rollback_transport_receive (self->carrier, number);
		const guint8     *data;
		guint32           magic;
		GBytes           *plain;
		gsize             size;
		Peer             *peer;

		if (packet == NULL)
			return NULL;
		data = g_bytes_get_data (packet, &size);
		magic = size >= 4 ? (guint32) _lrg_link_get_le (data, 4) : 0;
		peer = find_sender (self, *number, magic == LRG_LINK_HELLO_MAGIC && size == LRG_LINK_HELLO_SIZE);
		if (peer != NULL && magic == LRG_LINK_HELLO_MAGIC)
		{
			LrgLinkResult result = _lrg_secure_link_receive_hello (peer->link, data, size);

			if (result == LRG_LINK_ANSWER)
				send_hello (self, *number, peer);
			if (result != LRG_LINK_REFUSED)
				continue;
			if (!peer->invited && !peer->link->ready)
				g_hash_table_remove (self->peers, GUINT_TO_POINTER (*number));
		}
		else if (peer != NULL && magic == LRG_LINK_DATA_MAGIC)
		{
			plain = _lrg_secure_link_open (peer->link, data, size);
			if (plain != NULL)
				return plain;
		}
		self->n_rejected++;
	}
}

static void
lrg_sealed_transport_iface_init (LrgRollbackTransportInterface *iface)
{
	iface->send = lrg_sealed_transport_send;
	iface->receive = lrg_sealed_transport_receive;
}
