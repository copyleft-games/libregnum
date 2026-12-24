/* lrg-asset-http.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The HTTP exchange behind LrgHttpAssetGenerator and the image downloads
 * of LrgAiAssetGenerator: bounded in size and time, never leaving the
 * host it was sent to.
 */

#include "config.h"

#include <string.h>
#include <gio/gio.h>
#ifndef LRG_WITHOUT_SOUP
#include <libsoup/soup.h>
#endif

#include "lrg-asset-generation-private.h"

GUri *
_lrg_asset_http_parse_url (const gchar  *url,
                           GError      **error)
{
    g_autoptr(GUri)   uri = NULL;
    g_autoptr(GError) local = NULL;

    /* the flags libsoup wants of a URI */
    uri = g_uri_parse (url, G_URI_FLAGS_HAS_PASSWORD | G_URI_FLAGS_ENCODED_PATH | G_URI_FLAGS_ENCODED_QUERY |
                            G_URI_FLAGS_ENCODED_FRAGMENT | G_URI_FLAGS_SCHEME_NORMALIZE, &local);
    if (uri == NULL)
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_NETWORK,
                     "not a URL: %s", local->message);
        return NULL;
    }
    if (strcmp (g_uri_get_scheme (uri), "http") != 0 && strcmp (g_uri_get_scheme (uri), "https") != 0)
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_NETWORK,
                     "only http and https are allowed, not %s", g_uri_get_scheme (uri));
        return NULL;
    }
    if (g_uri_get_host (uri) == NULL || *g_uri_get_host (uri) == '\0')
    {
        g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_NETWORK,
                             "the URL has no host");
        return NULL;
    }
    if (g_uri_get_userinfo (uri) != NULL)
    {
        g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_NETWORK,
                             "a URL may not hold a user name or password");
        return NULL;
    }
    return g_steal_pointer (&uri);
}

static gint
uri_port (GUri *uri)
{
    if (g_uri_get_port (uri) > 0)
        return g_uri_get_port (uri);
    return strcmp (g_uri_get_scheme (uri), "https") == 0 ? 443 : 80;
}

gboolean
_lrg_asset_http_same_origin (GUri *a,
                             GUri *b)
{
    return strcmp (g_uri_get_scheme (a), g_uri_get_scheme (b)) == 0 &&
           g_ascii_strcasecmp (g_uri_get_host (a), g_uri_get_host (b)) == 0 &&
           uri_port (a) == uri_port (b);
}

gboolean
_lrg_asset_http_is_loopback (GUri *uri)
{
    g_autoptr(GInetAddress) address = NULL;

    if (g_ascii_strcasecmp (g_uri_get_host (uri), "localhost") == 0)
        return TRUE;
    address = g_inet_address_new_from_string (g_uri_get_host (uri));
    return address != NULL && g_inet_address_get_is_loopback (address);
}

static gboolean
address_is_public (GInetAddress *address)
{
    static const guint8 mapped[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff };
    const guint8       *bytes = g_inet_address_to_bytes (address);

    if (g_inet_address_get_is_any (address) || g_inet_address_get_is_loopback (address) ||
        g_inet_address_get_is_link_local (address) || g_inet_address_get_is_site_local (address) ||
        g_inet_address_get_is_multicast (address))
        return FALSE;
    if (g_inet_address_get_family (address) == G_SOCKET_FAMILY_IPV4)
        /* also 0/8 (this network), 100.64/10 (a provider's NAT) and 240/4 */
        return bytes[0] != 0 && !(bytes[0] == 100 && (bytes[1] & 0xc0) == 64) && bytes[0] < 240;
    /* an IPv4 address in IPv6 clothes */
    if (memcmp (bytes, mapped, sizeof mapped) == 0)
    {
        g_autoptr(GInetAddress) inner = g_inet_address_new_from_bytes (bytes + 12, G_SOCKET_FAMILY_IPV4);

        return address_is_public (inner);
    }
    /* fc00::/7, the private networks of IPv6 */
    return (bytes[0] & 0xfe) != 0xfc;
}

gboolean
_lrg_asset_http_is_public (GUri         *uri,
                           GCancellable *cancellable)
{
    g_autoptr(GResolver) resolver = g_resolver_get_default ();
    GList               *addresses;
    GList               *l;
    gboolean             public = TRUE;

    /* takes an address as well as a name */
    addresses = g_resolver_lookup_by_name (resolver, g_uri_get_host (uri), cancellable, NULL);
    for (l = addresses; l != NULL && public; l = l->next)
        public = address_is_public (G_INET_ADDRESS (l->data));
    g_resolver_free_addresses (addresses);
    return public;
}

#ifdef LRG_WITHOUT_SOUP

GBytes *
_lrg_asset_http_send (const LrgAssetHttpExchange  *exchange,
                      GCancellable                *cancellable,
                      guint                       *status,
                      GError                     **error)
{
    g_set_error_literal (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_UNSUPPORTED,
                         "this libregnum was built without HTTP (SOUP=0)");
    return NULL;
}

#else /* LRG_WITHOUT_SOUP */

#define MAX_REDIRECTS (5)
#define READ_SIZE     (65536)

/* one exchange on its private main context */
typedef struct
{
    GMainContext *context;
    GCancellable *cancellable;    /* cancelled by the caller's, or by the deadline */
    gboolean      timed_out;
    GAsyncResult *result;         /* of the operation being waited for */
} Wait;

static gboolean
deadline_passed (gpointer data)
{
    Wait *wait = data;

    wait->timed_out = TRUE;
    g_cancellable_cancel (wait->cancellable);
    return G_SOURCE_REMOVE;
}

static void
caller_cancelled (GCancellable *cancellable,
                  gpointer      data)
{
    g_cancellable_cancel (G_CANCELLABLE (data));
}

static void
operation_done (GObject      *source,
                GAsyncResult *result,
                gpointer      user_data)
{
    ((Wait *) user_data)->result = g_object_ref (result);
}

static GAsyncResult *
wait_result (Wait *wait)
{
    while (wait->result == NULL)
        g_main_context_iteration (wait->context, TRUE);
    return g_steal_pointer (&wait->result);
}

/* the answer's body, as far as @max_bytes */
static GBytes *
read_body (Wait          *wait,
           GInputStream  *stream,
           gsize          max_bytes,
           GError       **error)
{
    g_autoptr(GByteArray) body = g_byte_array_new ();

    while (TRUE)
    {
        g_autoptr(GAsyncResult) result = NULL;
        g_autoptr(GBytes)       part = NULL;
        gconstpointer           data;
        gsize                   size;

        g_input_stream_read_bytes_async (stream, READ_SIZE, G_PRIORITY_DEFAULT, wait->cancellable,
                                         operation_done, wait);
        result = wait_result (wait);
        part = g_input_stream_read_bytes_finish (stream, result, error);
        if (part == NULL)
            return NULL;
        data = g_bytes_get_data (part, &size);
        if (size == 0)
            return g_byte_array_free_to_bytes (g_steal_pointer (&body));
        if (size > max_bytes - body->len)
        {
            g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_TOO_LARGE,
                         "the answer has more than the %" G_GSIZE_FORMAT " bytes allowed", max_bytes);
            return NULL;
        }
        g_byte_array_append (body, data, (guint) size);
    }
}

/* where a redirect leads, if it may be followed */
static GUri *
follow_redirect (const LrgAssetHttpExchange  *exchange,
                 GUri                        *from,
                 SoupMessage                 *message,
                 GError                     **error)
{
    g_autoptr(GUri)   to = NULL;
    g_autofree gchar *text = NULL;
    const gchar      *location;

    location = soup_message_headers_get_one (soup_message_get_response_headers (message), "Location");
    if (location != NULL)
        text = g_uri_resolve_relative (exchange->url, location, G_URI_FLAGS_ENCODED, NULL);
    if (text != NULL)
        to = _lrg_asset_http_parse_url (text, NULL);
    if (to == NULL || !_lrg_asset_http_same_origin (from, to))
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_NETWORK,
                     "%s redirects to another host, which is not allowed", g_uri_get_host (from));
        return NULL;
    }
    if (strcmp (exchange->method, "GET") != 0)
    {
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_NETWORK,
                     "%s redirects a %s request; put the final address into the description",
                     g_uri_get_host (from), exchange->method);
        return NULL;
    }
    return g_steal_pointer (&to);
}

static GBytes *
send_one (Wait                        *wait,
          SoupSession                 *session,
          const LrgAssetHttpExchange  *exchange,
          GUri                        *uri,
          SoupMessage                **out_message,
          GError                     **error)
{
    g_autoptr(SoupMessage)  message = NULL;
    g_autoptr(GAsyncResult) result = NULL;
    g_autoptr(GInputStream) stream = NULL;
    guint                   i;

    message = soup_message_new_from_uri (exchange->method, uri);
    soup_message_add_flags (message, SOUP_MESSAGE_NO_REDIRECT);
    for (i = 0; exchange->headers != NULL && exchange->headers[i] != NULL; i += 2)
        soup_message_headers_append (soup_message_get_request_headers (message),
                                     exchange->headers[i], exchange->headers[i + 1]);
    if (exchange->body != NULL)
        soup_message_set_request_body_from_bytes (message, exchange->content_type, exchange->body);

    soup_session_send_async (session, message, G_PRIORITY_DEFAULT, wait->cancellable, operation_done, wait);
    result = wait_result (wait);
    stream = soup_session_send_finish (session, result, error);
    if (stream == NULL)
        return NULL;
    *out_message = g_steal_pointer (&message);
    return read_body (wait, stream, exchange->max_bytes, error);
}

/* the errors of the layers below as ours */
static void
translate_error (GError       **error,
                 const Wait    *wait,
                 GCancellable  *cancellable,
                 GUri          *uri)
{
    GError *from = *error;

    if (from->domain == LRG_ASSET_GENERATION_ERROR)
        return;
    *error = NULL;
    if (g_cancellable_set_error_if_cancelled (cancellable, error))
        ;
    else if (wait->timed_out || g_error_matches (from, G_IO_ERROR, G_IO_ERROR_TIMED_OUT))
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_TIMEOUT,
                     "%s took too long to answer", g_uri_get_host (uri));
    else
        g_set_error (error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_NETWORK,
                     "%s: %s", g_uri_get_host (uri), from->message);
    g_error_free (from);
}

GBytes *
_lrg_asset_http_send (const LrgAssetHttpExchange  *exchange,
                      GCancellable                *cancellable,
                      guint                       *status,
                      GError                     **error)
{
    g_autoptr(GUri)   uri = NULL;
    GBytes           *body = NULL;
    GError           *local = NULL;
    SoupSession      *session;
    GSource          *source = NULL;
    Wait              wait = { NULL, NULL, FALSE, NULL };
    gulong            handler = 0;
    guint             redirects;

    uri = _lrg_asset_http_parse_url (exchange->url, error);
    if (uri == NULL)
        return NULL;

    wait.context = g_main_context_new ();
    wait.cancellable = g_cancellable_new ();
    g_main_context_push_thread_default (wait.context);
    if (exchange->deadline != 0)
    {
        gint64 left = (exchange->deadline - g_get_monotonic_time ()) / 1000;

        source = g_timeout_source_new ((guint) CLAMP (left, 0, G_MAXINT));
        g_source_set_callback (source, deadline_passed, &wait, NULL);
        g_source_attach (source, wait.context);
    }
    if (cancellable != NULL)
        handler = g_cancellable_connect (cancellable, G_CALLBACK (caller_cancelled),
                                         g_object_ref (wait.cancellable), g_object_unref);

    /* a session per exchange: no cookies, no cache, nothing carried over */
    session = soup_session_new_with_options ("timeout", exchange->timeout, "user-agent", "libregnum", NULL);
    for (redirects = 0; ; redirects++)
    {
        g_autoptr(SoupMessage) message = NULL;
        guint                  code;

        body = send_one (&wait, session, exchange, uri, &message, &local);
        if (body == NULL)
            break;
        code = soup_message_get_status (message);
        *status = code;
        if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308)
        {
            LrgAssetHttpExchange from = *exchange;
            g_autofree gchar    *here = g_uri_to_string (uri);
            GUri                *to;

            g_clear_pointer (&body, g_bytes_unref);
            from.url = here;
            to = follow_redirect (&from, uri, message, &local);
            if (to != NULL && redirects == MAX_REDIRECTS)
            {
                g_clear_pointer (&to, g_uri_unref);
                g_set_error (&local, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_NETWORK,
                             "%s redirects too often", g_uri_get_host (uri));
            }
            if (to == NULL)
                break;
            g_uri_unref (uri);
            uri = to;
            continue;
        }
        break;
    }

    if (cancellable != NULL)
        g_cancellable_disconnect (cancellable, handler);
    soup_session_abort (session);
    g_object_unref (session);
    if (source != NULL)
    {
        g_source_destroy (source);
        g_source_unref (source);
    }
    /* what the closed connection still had to do */
    while (g_main_context_iteration (wait.context, FALSE))
        ;
    g_main_context_pop_thread_default (wait.context);
    if (body == NULL)
    {
        translate_error (&local, &wait, cancellable, uri);
        g_propagate_error (error, local);
    }
    g_object_unref (wait.cancellable);
    g_main_context_unref (wait.context);
    return body;
}

#endif /* LRG_WITHOUT_SOUP */
