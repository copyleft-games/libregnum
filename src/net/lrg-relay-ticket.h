/* lrg-relay-ticket.h - what a lobby gives a player to use a relay
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_RELAY_ERROR:
 *
 * Error domain of relays, tickets and the traversal of routers.
 *
 * Since: 0.44
 */
#define LRG_RELAY_ERROR (lrg_relay_error_quark ())

/**
 * LrgRelayError:
 * @LRG_RELAY_ERROR_TICKET: the ticket is damaged, forged or of another relay
 * @LRG_RELAY_ERROR_EXPIRED: the ticket's time is over
 * @LRG_RELAY_ERROR_IN_USE: somebody else uses the ticket right now
 * @LRG_RELAY_ERROR_FULL: the relay has no room for more
 * @LRG_RELAY_ERROR_TOO_SLOW: a viewer that could not keep up
 * @LRG_RELAY_ERROR_VERSION: the relay speaks another version
 * @LRG_RELAY_ERROR_UNREACHABLE: the relay does not answer
 * @LRG_RELAY_ERROR_KEY: there is no key, or the wrong one
 *
 * Since: 0.44
 */
typedef enum
{
	LRG_RELAY_ERROR_TICKET,
	LRG_RELAY_ERROR_EXPIRED,
	LRG_RELAY_ERROR_IN_USE,
	LRG_RELAY_ERROR_FULL,
	LRG_RELAY_ERROR_TOO_SLOW,
	LRG_RELAY_ERROR_VERSION,
	LRG_RELAY_ERROR_UNREACHABLE,
	LRG_RELAY_ERROR_KEY
} LrgRelayError;

LRG_AVAILABLE_IN_ALL
GQuark lrg_relay_error_quark (void);

/**
 * LrgRelayRole:
 * @LRG_RELAY_ROLE_PLAYER: may find and reach the other players of the room
 * @LRG_RELAY_ROLE_BROADCAST: may send the stream that viewers get
 *   (#LrgMatchBroadcast)
 * @LRG_RELAY_ROLE_VIEWER: gets the stream, and can send nothing to anybody
 *
 * What a ticket allows.
 *
 * Since: 0.44
 */
typedef enum
{
	LRG_RELAY_ROLE_PLAYER    = 1 << 0,
	LRG_RELAY_ROLE_BROADCAST = 1 << 1,
	LRG_RELAY_ROLE_VIEWER    = 1 << 2
} LrgRelayRole;

LRG_AVAILABLE_IN_ALL
GType lrg_relay_role_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_RELAY_ROLE (lrg_relay_role_get_type ())

#define LRG_TYPE_RELAY_TICKET (lrg_relay_ticket_get_type ())

/**
 * LrgRelayTicket:
 *
 * The permission to use a relay: in which room, as whom, until when and how
 * fast. The lobby makes it with a secret it shares with the relay; the relay
 * keeps no list of them. A ticket has a part that travels and a part that
 * does not, so that nobody who reads along can use it. Give it to its player
 * only, over a private connection.
 *
 * Since: 0.44
 */
typedef struct _LrgRelayTicket LrgRelayTicket;

LRG_AVAILABLE_IN_ALL
GType lrg_relay_ticket_get_type (void) G_GNUC_CONST;

/**
 * lrg_relay_ticket_new:
 * @secret: what the lobby and the relay share, 16 bytes or more
 * @room: the match; every ticket with this name meets the others
 * @member: the number of this one in the room: the player's slot, or any
 *   number of its own among the viewers
 * @role: what it may do
 * @valid_until: when it ends, in seconds since 1970 (UTC)
 * @bytes_per_second: how much may be sent through the relay, 0 for what the
 *   relay gives everybody
 * @error: (nullable): return location for an error
 *
 * Makes a ticket. This is the lobby's part.
 *
 * Returns: (transfer full) (nullable): a new ticket, or %NULL if @secret is
 *   too short or @role is empty
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgRelayTicket *lrg_relay_ticket_new (GBytes        *secret,
                                      const gchar   *room,
                                      guint          member,
                                      LrgRelayRole   role,
                                      gint64         valid_until,
                                      guint          bytes_per_second,
                                      GError       **error);

/**
 * lrg_relay_ticket_new_from_string:
 * @text: what lrg_relay_ticket_to_string() gave
 * @error: (nullable): return location for an error
 *
 * Reads a ticket that came from the lobby. Whether it is genuine only the
 * relay can tell.
 *
 * Returns: (transfer full) (nullable): the ticket, or %NULL
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgRelayTicket *lrg_relay_ticket_new_from_string (const gchar  *text,
                                                  GError      **error);

/**
 * lrg_relay_ticket_to_string:
 * @self: an #LrgRelayTicket
 *
 * Returns: (transfer full): the ticket as text without spaces. It holds the
 *   secret part: do not log it.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gchar *lrg_relay_ticket_to_string (const LrgRelayTicket *self);

/**
 * lrg_relay_ticket_copy:
 * @self: an #LrgRelayTicket
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgRelayTicket *lrg_relay_ticket_copy (const LrgRelayTicket *self);

/**
 * lrg_relay_ticket_free:
 * @self: (nullable): an #LrgRelayTicket
 *
 * Wipes and frees it.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_relay_ticket_free (LrgRelayTicket *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgRelayTicket, lrg_relay_ticket_free)

/**
 * lrg_relay_ticket_get_member:
 * @self: an #LrgRelayTicket
 *
 * Returns: the number of its holder in the room
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
guint lrg_relay_ticket_get_member (const LrgRelayTicket *self);

/**
 * lrg_relay_ticket_get_role:
 * @self: an #LrgRelayTicket
 *
 * Returns: what it allows
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgRelayRole lrg_relay_ticket_get_role (const LrgRelayTicket *self);

/**
 * lrg_relay_ticket_get_valid_until:
 * @self: an #LrgRelayTicket
 *
 * Returns: when it ends, in seconds since 1970 (UTC)
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gint64 lrg_relay_ticket_get_valid_until (const LrgRelayTicket *self);

/**
 * lrg_relay_ticket_get_bytes_per_second:
 * @self: an #LrgRelayTicket
 *
 * Returns: how much its holder may send through the relay, 0 for the
 *   relay's own limit
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
guint lrg_relay_ticket_get_bytes_per_second (const LrgRelayTicket *self);

G_END_DECLS
