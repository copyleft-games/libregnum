/* lrg-auth-policy.c - who may connect: anyone, listed keys, listed addresses
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 */

#include "config.h"

#include "lrg-auth-policy.h"

#include <string.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

#define MAX_LINE (16 * 1024)

G_DEFINE_FLAGS_TYPE (LrgAuthMethods, lrg_auth_methods,
    G_DEFINE_ENUM_VALUE (LRG_AUTH_METHOD_NONE, "none"),
    G_DEFINE_ENUM_VALUE (LRG_AUTH_METHOD_KEY, "key"),
    G_DEFINE_ENUM_VALUE (LRG_AUTH_METHOD_ADDRESS, "address"))

G_DEFINE_ENUM_TYPE (LrgAuthResult, lrg_auth_result,
    G_DEFINE_ENUM_VALUE (LRG_AUTH_RESULT_ACCEPTED, "accepted"),
    G_DEFINE_ENUM_VALUE (LRG_AUTH_RESULT_UNKNOWN_KEY, "unknown-key"),
    G_DEFINE_ENUM_VALUE (LRG_AUTH_RESULT_WRONG_IDENTITY, "wrong-identity"),
    G_DEFINE_ENUM_VALUE (LRG_AUTH_RESULT_BAD_SIGNATURE, "bad-signature"),
    G_DEFINE_ENUM_VALUE (LRG_AUTH_RESULT_MALFORMED, "malformed"),
    G_DEFINE_ENUM_VALUE (LRG_AUTH_RESULT_NOT_ALLOWED, "not-allowed"))

gboolean
lrg_auth_methods_from_string (const gchar     *text,
                              LrgAuthMethods  *out_methods,
                              GError         **error)
{
    g_auto(GStrv) words = NULL;
    LrgAuthMethods methods = 0;
    guint i;

    g_return_val_if_fail (out_methods != NULL, FALSE);

    words = g_strsplit_set (text != NULL ? text : "", ", \t", -1);
    for (i = 0; words[i] != NULL; i++)
    {
        if (words[i][0] == '\0')
            continue;
        if (g_ascii_strcasecmp (words[i], "none") == 0)
            methods |= LRG_AUTH_METHOD_NONE;
        else if (g_ascii_strcasecmp (words[i], "key") == 0)
            methods |= LRG_AUTH_METHOD_KEY;
        else if (g_ascii_strcasecmp (words[i], "address") == 0)
            methods |= LRG_AUTH_METHOD_ADDRESS;
        else
        {
            g_set_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE,
                         "\"%s\" is not an authentication method (none, key, address)", words[i]);
            return FALSE;
        }
    }
    if (methods == 0)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "no authentication method given");
        return FALSE;
    }
    *out_methods = methods;
    return TRUE;
}

const gchar *
lrg_auth_result_to_string (LrgAuthResult result)
{
    switch (result)
    {
    case LRG_AUTH_RESULT_ACCEPTED:
        return "accepted";
    case LRG_AUTH_RESULT_UNKNOWN_KEY:
        return "the key is not authorized";
    case LRG_AUTH_RESULT_WRONG_IDENTITY:
        return "the key is authorized for another name";
    case LRG_AUTH_RESULT_BAD_SIGNATURE:
        return "the signature does not verify";
    case LRG_AUTH_RESULT_MALFORMED:
        return "malformed key or signature";
    case LRG_AUTH_RESULT_NOT_ALLOWED:
    default:
        return "keys are not accepted";
    }
}

/* ==========================================================================
 * Authorized keys
 * ========================================================================== */

typedef struct
{
    LrgAuthKey *key;       /* (owned) public half */
    gchar      *identity;  /* (nullable) */
} Entry;

struct _LrgAuthAuthorizedKeys
{
    GObject    parent_instance;

    GPtrArray *entries;   /* Entry */
    GPtrArray *skipped;   /* gchar* */
    gchar     *path;      /* (nullable) */
    gint64     mtime;     /* of @path when read, in ns; -1 when it was missing */
    goffset    size;
    guint64    inode;
};

G_DEFINE_FINAL_TYPE (LrgAuthAuthorizedKeys, lrg_auth_authorized_keys, G_TYPE_OBJECT)

static void
entry_free (gpointer data)
{
    Entry *e = data;

    g_object_unref (e->key);
    g_free (e->identity);
    g_free (e);
}

static void
lrg_auth_authorized_keys_finalize (GObject *object)
{
    LrgAuthAuthorizedKeys *self = LRG_AUTH_AUTHORIZED_KEYS (object);

    g_ptr_array_unref (self->entries);
    g_ptr_array_unref (self->skipped);
    g_free (self->path);

    G_OBJECT_CLASS (lrg_auth_authorized_keys_parent_class)->finalize (object);
}

static void
lrg_auth_authorized_keys_class_init (LrgAuthAuthorizedKeysClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = lrg_auth_authorized_keys_finalize;
}

static void
lrg_auth_authorized_keys_init (LrgAuthAuthorizedKeys *self)
{
    self->entries = g_ptr_array_new_with_free_func (entry_free);
    self->skipped = g_ptr_array_new_with_free_func (g_free);
    self->mtime = -1;
}

LrgAuthAuthorizedKeys *
lrg_auth_authorized_keys_new (void)
{
    return g_object_new (LRG_TYPE_AUTH_AUTHORIZED_KEYS, NULL);
}

/*
 * parse_options:
 *
 * The options before the key type: comma-separated, values in double
 * quotes may contain commas and spaces.  Returns where the key type
 * starts, and the name="..." value in @out_name; NULL when the options
 * are malformed (an unclosed quote).
 */
static const gchar *
parse_options (const gchar  *p,
               gchar       **out_name)
{
    GString *option = g_string_new (NULL);
    gboolean quoted = FALSE;

    *out_name = NULL;
    for (;; p++)
    {
        gboolean end = (*p == '\0') || (!quoted && (*p == ' ' || *p == '\t'));

        if (end || (!quoted && *p == ','))
        {
            if (g_ascii_strncasecmp (option->str, "name=\"", 6) == 0 && option->len >= 7 &&
                option->str[option->len - 1] == '"')
            {
                g_free (*out_name);
                *out_name = g_strndup (option->str + 6, option->len - 7);
            }
            g_string_truncate (option, 0);
            if (end)
                break;
            continue;
        }
        if (*p == '"')
            quoted = !quoted;
        g_string_append_c (option, *p);
    }
    g_string_free (option, TRUE);
    if (quoted || *p == '\0')
    {
        g_clear_pointer (out_name, g_free);
        return NULL;
    }
    while (*p == ' ' || *p == '\t')
        p++;
    return p;
}

gboolean
lrg_auth_authorized_keys_load_data (LrgAuthAuthorizedKeys  *self,
                                    const gchar            *data,
                                    GError                **error)
{
    g_auto(GStrv) lines = NULL;
    guint i;

    g_return_val_if_fail (LRG_IS_AUTH_AUTHORIZED_KEYS (self), FALSE);
    if (data == NULL)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "no data");
        return FALSE;
    }
    g_ptr_array_set_size (self->entries, 0);
    g_ptr_array_set_size (self->skipped, 0);
    lines = g_strsplit (data, "\n", -1);
    for (i = 0; lines[i] != NULL; i++)
    {
        g_autofree gchar *name = NULL;
        g_autoptr(LrgAuthKey) key = NULL;
        g_autoptr(GError) why = NULL;
        const gchar *p = lines[i];
        const gchar *keystart;
        Entry *e;

        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '\0' || *p == '#' || *p == '\r')
            continue;
        if (strlen (p) > MAX_LINE)
        {
            g_ptr_array_add (self->skipped, g_strdup_printf ("line %u: too long", i + 1));
            continue;
        }
        /* a line that does not start with a key type has options first */
        keystart = p;
        if (!g_str_has_prefix (p, "ssh-") && !g_str_has_prefix (p, "ecdsa-") && !g_str_has_prefix (p, "sk-"))
        {
            keystart = parse_options (p, &name);
            if (keystart == NULL)
            {
                g_ptr_array_add (self->skipped, g_strdup_printf ("line %u: malformed options", i + 1));
                continue;
            }
        }
        key = lrg_auth_key_new_from_public_line (keystart, &why);
        if (key == NULL)
        {
            g_ptr_array_add (self->skipped, g_strdup_printf ("line %u: %s", i + 1, why->message));
            continue;
        }
        /*
         * Fix: CWE-863 / CWE-636 — name="" must not widen the entry to "any name":
         * an option that is present but empty is a mistake, so the line is skipped
         * (fail closed) rather than listed for everyone.
         */
        if (name != NULL && name[0] == '\0')
        {
            g_ptr_array_add (self->skipped, g_strdup_printf ("line %u: empty name", i + 1));
            continue;
        }
        e = g_new0 (Entry, 1);
        e->key = g_steal_pointer (&key);
        e->identity = (name != NULL) ? g_steal_pointer (&name) : NULL;
        g_ptr_array_add (self->entries, e);
    }
    return TRUE;
}

/* the file's modification time and size, or FALSE when it is missing */
static gboolean
file_stamp (const gchar *path,
            gint64      *out_mtime,
            goffset     *out_size,
            guint64     *out_inode)
{
#ifdef G_OS_WIN32
    /* the C library's stat has whole seconds only there; GIO reads the rest */
    g_autoptr(GFile) file = g_file_new_for_path (path);
    g_autoptr(GFileInfo) info = NULL;

    info = g_file_query_info (file,
                              G_FILE_ATTRIBUTE_STANDARD_SIZE ","
                              G_FILE_ATTRIBUTE_TIME_MODIFIED ","
                              G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC,
                              G_FILE_QUERY_INFO_NONE, NULL, NULL);
    if (info == NULL)
        return FALSE;
    *out_mtime = (gint64)g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED) * 1000000000
                 + (gint64)g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC) * 1000;
    *out_size = g_file_info_get_size (info);
    *out_inode = 0;
    return TRUE;
#else
    GStatBuf st;

    if (g_stat (path, &st) != 0)
        return FALSE;
    /*
     * Fix: CWE-367 / CWE-613 — whole seconds and the size missed a same-second,
     * same-size edit (revoking a key by swapping it for another of equal
     * length), leaving the revoked key authorized.  Nanoseconds and the inode
     * (an editor that replaces the file) are compared too.
     */
    *out_mtime = (gint64)st.st_mtim.tv_sec * 1000000000 + (gint64)st.st_mtim.tv_nsec;
    *out_size = (goffset)st.st_size;
    *out_inode = (guint64)st.st_ino;
    return TRUE;
#endif
}

gboolean
lrg_auth_authorized_keys_load_file (LrgAuthAuthorizedKeys  *self,
                                    const gchar            *path,
                                    GError                **error)
{
    g_autoptr(GError) local = NULL;
    g_autofree gchar *contents = NULL;
    gint64 mtime = -1;
    goffset size = 0;
    guint64 inode = 0;

    g_return_val_if_fail (LRG_IS_AUTH_AUTHORIZED_KEYS (self), FALSE);
    g_return_val_if_fail (path != NULL, FALSE);

    if (self->path != path)
    {
        g_free (self->path);
        self->path = g_strdup (path);
    }
    if (!file_stamp (path, &mtime, &size, &inode))
    {
        /* missing: empty, and noticed once it appears */
        g_ptr_array_set_size (self->entries, 0);
        g_ptr_array_set_size (self->skipped, 0);
        self->mtime = -1;
        self->size = 0;
        return TRUE;
    }
    /*
     * Fix: CWE-613 / CWE-636 — a file that cannot be read now (too large, no
     * permission, not a file) must not leave the previous list in force: a key
     * the operator just removed would still be admitted.  Fail closed: the list
     * is emptied (and retried at the next check, as the stamp is not recorded).
     */
    if (size > 16 * 1024 * 1024)
    {
        g_ptr_array_set_size (self->entries, 0);
        self->mtime = -1;
        g_set_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_IO, "%s: too large", path);
        return FALSE;
    }
    if (!g_file_get_contents (path, &contents, NULL, &local))
    {
        g_ptr_array_set_size (self->entries, 0);
        self->mtime = -1;
        g_set_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_IO, "%s: %s", path, local->message);
        return FALSE;
    }
    self->mtime = mtime;
    self->size = size;
    self->inode = inode;
    return lrg_auth_authorized_keys_load_data (self, contents, error);
}

gboolean
lrg_auth_authorized_keys_reload_if_changed (LrgAuthAuthorizedKeys  *self,
                                            GError                **error)
{
    gint64 mtime = -1;
    goffset size = 0;
    guint64 inode = 0;
    gboolean exists;

    g_return_val_if_fail (LRG_IS_AUTH_AUTHORIZED_KEYS (self), FALSE);

    if (self->path == NULL)
        return FALSE;
    exists = file_stamp (self->path, &mtime, &size, &inode);
    if (exists ? (mtime == self->mtime && size == self->size && inode == self->inode) : self->mtime == -1)
        return FALSE;
    return lrg_auth_authorized_keys_load_file (self, self->path, error);
}

const gchar *
lrg_auth_authorized_keys_get_path (LrgAuthAuthorizedKeys *self)
{
    g_return_val_if_fail (LRG_IS_AUTH_AUTHORIZED_KEYS (self), NULL);
    return self->path;
}

void
lrg_auth_authorized_keys_add (LrgAuthAuthorizedKeys *self,
                              LrgAuthKey            *key,
                              const gchar           *identity)
{
    g_autofree gchar *line = NULL;
    Entry *e;

    g_return_if_fail (LRG_IS_AUTH_AUTHORIZED_KEYS (self));
    g_return_if_fail (LRG_IS_AUTH_KEY (key));

    /* keep the public half only */
    line = lrg_auth_key_get_public_line (key);
    e = g_new0 (Entry, 1);
    e->key = lrg_auth_key_new_from_public_line (line, NULL);
    e->identity = (identity != NULL && identity[0] != '\0') ? g_strdup (identity) : NULL;
    g_ptr_array_add (self->entries, e);
}

guint
lrg_auth_authorized_keys_get_n_entries (LrgAuthAuthorizedKeys *self)
{
    g_return_val_if_fail (LRG_IS_AUTH_AUTHORIZED_KEYS (self), 0);
    return self->entries->len;
}

LrgAuthKey *
lrg_auth_authorized_keys_get_entry (LrgAuthAuthorizedKeys  *self,
                                    guint                   index,
                                    const gchar           **out_identity)
{
    Entry *e;

    g_return_val_if_fail (LRG_IS_AUTH_AUTHORIZED_KEYS (self), NULL);
    if (out_identity != NULL)
        *out_identity = NULL;
    if (index >= self->entries->len)
        return NULL;
    e = g_ptr_array_index (self->entries, index);
    if (out_identity != NULL)
        *out_identity = e->identity;
    return e->key;
}

LrgAuthResult
lrg_auth_authorized_keys_check (LrgAuthAuthorizedKeys *self,
                                LrgAuthKey            *key,
                                const gchar           *identity)
{
    gboolean listed = FALSE;
    guint i;

    g_return_val_if_fail (LRG_IS_AUTH_AUTHORIZED_KEYS (self), LRG_AUTH_RESULT_UNKNOWN_KEY);
    g_return_val_if_fail (LRG_IS_AUTH_KEY (key), LRG_AUTH_RESULT_UNKNOWN_KEY);

    for (i = 0; i < self->entries->len; i++)
    {
        Entry *e = g_ptr_array_index (self->entries, i);

        if (!lrg_auth_key_equal (e->key, key))
            continue;
        listed = TRUE;
        if (e->identity == NULL ||
            (identity != NULL && g_ascii_strcasecmp (e->identity, identity) == 0))
            return LRG_AUTH_RESULT_ACCEPTED;
    }
    return listed ? LRG_AUTH_RESULT_WRONG_IDENTITY : LRG_AUTH_RESULT_UNKNOWN_KEY;
}

gchar *
lrg_auth_authorized_keys_to_data (LrgAuthAuthorizedKeys *self)
{
    GString *out;
    guint i;

    g_return_val_if_fail (LRG_IS_AUTH_AUTHORIZED_KEYS (self), NULL);

    out = g_string_new (NULL);
    for (i = 0; i < self->entries->len; i++)
    {
        Entry *e = g_ptr_array_index (self->entries, i);
        g_autofree gchar *line = lrg_auth_key_get_public_line (e->key);

        if (e->identity != NULL)
        {
            /* a quote cannot be escaped in this format: leave it out */
            g_autofree gchar *safe = g_strdup (e->identity);

            g_strdelimit (safe, "\"\n\r", '_');
            g_string_append_printf (out, "name=\"%s\" ", safe);
        }
        g_string_append_printf (out, "%s\n", line);
    }
    return g_string_free (out, FALSE);
}

GPtrArray *
lrg_auth_authorized_keys_get_skipped (LrgAuthAuthorizedKeys *self)
{
    g_return_val_if_fail (LRG_IS_AUTH_AUTHORIZED_KEYS (self), NULL);
    return self->skipped;
}

/* ==========================================================================
 * The policy
 * ========================================================================== */

struct _LrgAuthPolicy
{
    GObject                parent_instance;

    LrgAuthMethods         methods;
    GPtrArray             *masks;  /* GInetAddressMask */
    LrgAuthAuthorizedKeys *keys;   /* (nullable) */
};

G_DEFINE_FINAL_TYPE (LrgAuthPolicy, lrg_auth_policy, G_TYPE_OBJECT)

static void
lrg_auth_policy_finalize (GObject *object)
{
    LrgAuthPolicy *self = LRG_AUTH_POLICY (object);

    g_ptr_array_unref (self->masks);
    g_clear_object (&self->keys);

    G_OBJECT_CLASS (lrg_auth_policy_parent_class)->finalize (object);
}

static void
lrg_auth_policy_class_init (LrgAuthPolicyClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = lrg_auth_policy_finalize;
}

static void
lrg_auth_policy_init (LrgAuthPolicy *self)
{
    self->masks = g_ptr_array_new_with_free_func (g_object_unref);
}

LrgAuthPolicy *
lrg_auth_policy_new (LrgAuthMethods methods)
{
    LrgAuthPolicy *self = g_object_new (LRG_TYPE_AUTH_POLICY, NULL);

    self->methods = methods;
    return self;
}

LrgAuthMethods
lrg_auth_policy_get_methods (LrgAuthPolicy *self)
{
    g_return_val_if_fail (LRG_IS_AUTH_POLICY (self), 0);
    return self->methods;
}

void
lrg_auth_policy_set_methods (LrgAuthPolicy  *self,
                             LrgAuthMethods  methods)
{
    g_return_if_fail (LRG_IS_AUTH_POLICY (self));
    self->methods = methods;
}

gboolean
lrg_auth_policy_add_address (LrgAuthPolicy  *self,
                             const gchar    *address,
                             GError        **error)
{
    g_autoptr(GError) local = NULL;
    g_autofree gchar *copy = NULL;
    GInetAddressMask *mask;

    g_return_val_if_fail (LRG_IS_AUTH_POLICY (self), FALSE);
    g_return_val_if_fail (address != NULL, FALSE);

    copy = g_strstrip (g_strdup (address));
    mask = g_inet_address_mask_new_from_string (copy, &local);
    if (mask == NULL)
    {
        g_set_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "\"%s\" is not an address or network: %s", copy,
                     local->message);
        return FALSE;
    }
    g_ptr_array_add (self->masks, mask);
    return TRUE;
}

void
lrg_auth_policy_clear_addresses (LrgAuthPolicy *self)
{
    g_return_if_fail (LRG_IS_AUTH_POLICY (self));
    g_ptr_array_set_size (self->masks, 0);
}

guint
lrg_auth_policy_get_n_addresses (LrgAuthPolicy *self)
{
    g_return_val_if_fail (LRG_IS_AUTH_POLICY (self), 0);
    return self->masks->len;
}

void
lrg_auth_policy_set_authorized_keys (LrgAuthPolicy         *self,
                                     LrgAuthAuthorizedKeys *keys)
{
    g_return_if_fail (LRG_IS_AUTH_POLICY (self));
    g_return_if_fail (keys == NULL || LRG_IS_AUTH_AUTHORIZED_KEYS (keys));
    g_set_object (&self->keys, keys);
}

LrgAuthAuthorizedKeys *
lrg_auth_policy_get_authorized_keys (LrgAuthPolicy *self)
{
    g_return_val_if_fail (LRG_IS_AUTH_POLICY (self), NULL);
    return self->keys;
}

/*
 * parse_address:
 *
 * An address as servers see them: maybe in brackets, maybe with a port,
 * maybe an IPv4 address written as IPv6 (::ffff:a.b.c.d), which is
 * matched as the IPv4 address it is.
 */
static GInetAddress *
parse_address (const gchar *text)
{
    g_autofree gchar *copy = NULL;
    gchar *p;
    GInetAddress *addr;

    if (text == NULL)
        return NULL;
    copy = g_strstrip (g_strdup (text));
    p = copy;
    if (*p == '[')
    {
        gchar *close = strchr (p, ']');

        if (close == NULL)
            return NULL;
        *close = '\0';
        p++;
    }
    else if (strchr (p, ':') == strrchr (p, ':') && strchr (p, ':') != NULL)
    {
        /* one colon: IPv4 with a port */
        *strchr (p, ':') = '\0';
    }
    addr = g_inet_address_new_from_string (p);
    /*
     * Fix: CWE-289 — an IPv4-mapped address in any spelling (::ffff:1.2.3.4,
     * ::ffff:102:304, 0:0:0:0:0:ffff:...) is the IPv4 address it carries, so
     * an IPv4 entry in the list matches it, and an IPv4 deny-by-omission cannot
     * be sidestepped by writing the same address in the other family.
     */
    if (addr != NULL && g_inet_address_get_family (addr) == G_SOCKET_FAMILY_IPV6)
    {
        const guint8 *b = g_inet_address_to_bytes (addr);
        static const guint8 mapped[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff };

        if (memcmp (b, mapped, sizeof mapped) == 0)
        {
            GInetAddress *v4 = g_inet_address_new_from_bytes (b + 12, G_SOCKET_FAMILY_IPV4);

            g_object_unref (addr);
            addr = v4;
        }
    }
    return addr;
}

gboolean
lrg_auth_policy_allows_address (LrgAuthPolicy *self,
                                const gchar   *address)
{
    g_autoptr(GInetAddress) addr = NULL;
    guint i;

    g_return_val_if_fail (LRG_IS_AUTH_POLICY (self), FALSE);

    if (self->methods & LRG_AUTH_METHOD_NONE)
        return TRUE;
    if (!(self->methods & LRG_AUTH_METHOD_ADDRESS))
        return FALSE;
    addr = parse_address (address);
    if (addr == NULL)
        return FALSE;
    for (i = 0; i < self->masks->len; i++)
    {
        if (g_inet_address_mask_matches (g_ptr_array_index (self->masks, i), addr))
            return TRUE;
    }
    return FALSE;
}

gboolean
lrg_auth_policy_wants_key (LrgAuthPolicy *self,
                           const gchar   *address)
{
    g_return_val_if_fail (LRG_IS_AUTH_POLICY (self), FALSE);
    return (self->methods & LRG_AUTH_METHOD_KEY) && !lrg_auth_policy_allows_address (self, address);
}

LrgAuthResult
lrg_auth_policy_check_key (LrgAuthPolicy  *self,
                           const gchar    *context,
                           GBytes         *nonce,
                           const gchar    *identity,
                           const gchar    *public_line,
                           GBytes         *signature,
                           LrgAuthKey    **out_key)
{
    g_autoptr(LrgAuthKey) key = NULL;
    g_autoptr(GBytes) message = NULL;
    LrgAuthResult listed;

    g_return_val_if_fail (LRG_IS_AUTH_POLICY (self), LRG_AUTH_RESULT_NOT_ALLOWED);
    g_return_val_if_fail (context != NULL, LRG_AUTH_RESULT_MALFORMED);
    g_return_val_if_fail (nonce != NULL, LRG_AUTH_RESULT_MALFORMED);

    if (out_key != NULL)
        *out_key = NULL;
    if (!(self->methods & LRG_AUTH_METHOD_KEY) || self->keys == NULL)
        return LRG_AUTH_RESULT_NOT_ALLOWED;
    if (public_line == NULL || signature == NULL)
        return LRG_AUTH_RESULT_MALFORMED;
    key = lrg_auth_key_new_from_public_line (public_line, NULL);
    if (key == NULL)
        return LRG_AUTH_RESULT_MALFORMED;
    if (out_key != NULL)
        *out_key = g_object_ref (key);

    /* an operator's edit takes effect for the very next attempt */
    lrg_auth_authorized_keys_reload_if_changed (self->keys, NULL);
    listed = lrg_auth_authorized_keys_check (self->keys, key, identity);
    if (listed != LRG_AUTH_RESULT_ACCEPTED)
        return listed;
    message = lrg_auth_build_message (context, nonce, identity);
    if (!lrg_auth_key_verify (key, message, signature))
        return LRG_AUTH_RESULT_BAD_SIGNATURE;
    return LRG_AUTH_RESULT_ACCEPTED;
}
