/* lrg-asset-generation-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Shared by the generators; not installed.
 */

#pragma once

#include <gio/gio.h>
#include <json-glib/json-glib.h>

#include "lrg-asset-generation.h"

G_BEGIN_DECLS

/* Parses JSON that came from outside: refuses deep nesting before the
 * recursive parser sees it, and anything but an object or array. */
JsonNode *
_lrg_asset_parse_json (const gchar  *text,
                       gsize         length,
                       GError      **error);

/* One HTTP exchange, blocking, for worker threads. */
typedef struct
{
    const gchar         *method;
    const gchar         *url;
    GBytes              *body;           /* NULL: none */
    const gchar         *content_type;
    const gchar * const *headers;        /* name, value, ..., NULL; may be NULL */
    gsize                max_bytes;      /* of the answer, decoded */
    guint                timeout;        /* seconds without any traffic */
    gint64               deadline;       /* monotonic time, 0: none */
} LrgAssetHttpExchange;

/* Sends it and reads the answer, whatever its status (@status).  Only
 * http and https; GET follows redirects that stay on the same scheme, host
 * and port, every other redirect is an error.  With SOUP=0 it fails with
 * LRG_ASSET_GENERATION_ERROR_UNSUPPORTED. */
GBytes *
_lrg_asset_http_send (const LrgAssetHttpExchange  *exchange,
                      GCancellable                *cancellable,
                      guint                       *status,
                      GError                     **error);

/* An absolute http(s) URL with a host and without user info, or NULL. */
GUri *
_lrg_asset_http_parse_url (const gchar  *url,
                           GError      **error);

/* Same scheme, host and port. */
gboolean
_lrg_asset_http_same_origin (GUri *a,
                             GUri *b);

/* localhost, 127.0.0.0/8, ::1 */
gboolean
_lrg_asset_http_is_loopback (GUri *uri);

/* Whether every address of the host is one of the public internet: not this
 * machine, not the local network, no multicast.  Asks the resolver, so it
 * blocks.  TRUE for a name without an address: sending says what is wrong. */
gboolean
_lrg_asset_http_is_public (GUri         *uri,
                           GCancellable *cancellable);

G_END_DECLS
