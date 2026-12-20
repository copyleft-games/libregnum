/* lrg-auth-keyring.c - a player's private keys, offered in order
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 */

#include "config.h"

#include "lrg-auth-keyring.h"

#include <string.h>
#include <glib/gstdio.h>

typedef struct
{
    LrgAuthKey *key;    /* (owned) */
    gchar      *name;   /* (nullable) the file it came from */
} Slot;

struct _LrgAuthKeyring
{
    GObject    parent_instance;

    GPtrArray *slots;    /* Slot, in the order they are offered */
    GPtrArray *skipped;  /* gchar*, one per file the last load passed over */
};

G_DEFINE_FINAL_TYPE (LrgAuthKeyring, lrg_auth_keyring, G_TYPE_OBJECT)

static void
slot_free (gpointer data)
{
    Slot *s = data;

    g_object_unref (s->key);
    g_free (s->name);
    g_free (s);
}

static void
lrg_auth_keyring_finalize (GObject *object)
{
    LrgAuthKeyring *self = LRG_AUTH_KEYRING (object);

    g_ptr_array_unref (self->slots);
    g_ptr_array_unref (self->skipped);

    G_OBJECT_CLASS (lrg_auth_keyring_parent_class)->finalize (object);
}

static void
lrg_auth_keyring_class_init (LrgAuthKeyringClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = lrg_auth_keyring_finalize;
}

static void
lrg_auth_keyring_init (LrgAuthKeyring *self)
{
    self->slots = g_ptr_array_new_with_free_func (slot_free);
    self->skipped = g_ptr_array_new_with_free_func (g_free);
}

LrgAuthKeyring *
lrg_auth_keyring_new (void)
{
    return g_object_new (LRG_TYPE_AUTH_KEYRING, NULL);
}

static gboolean
add_slot (LrgAuthKeyring *self,
          LrgAuthKey     *key,
          const gchar    *name)
{
    Slot *s;
    guint i;

    for (i = 0; i < self->slots->len; i++)
    {
        if (lrg_auth_key_equal (((Slot *)g_ptr_array_index (self->slots, i))->key, key))
            return FALSE;
    }
    s = g_new0 (Slot, 1);
    s->key = g_object_ref (key);
    s->name = g_strdup (name);
    g_ptr_array_add (self->slots, s);
    return TRUE;
}

gboolean
lrg_auth_keyring_add (LrgAuthKeyring *self,
                      LrgAuthKey     *key)
{
    g_return_val_if_fail (LRG_IS_AUTH_KEYRING (self), FALSE);
    g_return_val_if_fail (LRG_IS_AUTH_KEY (key), FALSE);
    g_return_val_if_fail (lrg_auth_key_has_private (key), FALSE);

    return add_slot (self, key, NULL);
}

static gint
compare_names (gconstpointer a,
               gconstpointer b)
{
    return g_strcmp0 (*(const gchar * const *)a, *(const gchar * const *)b);
}

gboolean
lrg_auth_keyring_load_directory (LrgAuthKeyring  *self,
                                 const gchar     *directory,
                                 GError         **error)
{
    g_autoptr(GDir) dir = NULL;
    g_autoptr(GPtrArray) names = NULL;
    g_autoptr(GError) local = NULL;
    const gchar *entry;
    guint i;

    g_return_val_if_fail (LRG_IS_AUTH_KEYRING (self), FALSE);
    g_return_val_if_fail (directory != NULL, FALSE);

    g_ptr_array_set_size (self->skipped, 0);
    if (!g_file_test (directory, G_FILE_TEST_EXISTS))
        return TRUE;
    dir = g_dir_open (directory, 0, &local);
    if (dir == NULL)
    {
        g_set_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_IO, "%s: %s", directory, local->message);
        return FALSE;
    }

    /* sorted, so the order keys are offered in is the order of their names */
    names = g_ptr_array_new_with_free_func (g_free);
    while ((entry = g_dir_read_name (dir)) != NULL)
    {
        if (entry[0] == '.' || g_str_has_suffix (entry, ".pub"))
            continue;
        g_ptr_array_add (names, g_strdup (entry));
    }
    g_ptr_array_sort (names, compare_names);

    for (i = 0; i < names->len; i++)
    {
        const gchar *name = g_ptr_array_index (names, i);
        g_autofree gchar *path = g_build_filename (directory, name, NULL);
        g_autoptr(LrgAuthKey) key = NULL;
        g_autoptr(GError) why = NULL;

        /* never follow a link out, never read a device or a directory */
        if (g_file_test (path, G_FILE_TEST_IS_SYMLINK) || !g_file_test (path, G_FILE_TEST_IS_REGULAR))
        {
            g_ptr_array_add (self->skipped, g_strdup_printf ("%s: not a regular file", name));
            continue;
        }
        key = lrg_auth_key_new_from_private_file (path, &why);
        if (key == NULL)
        {
            /* the message names the path already; keep just the reason */
            const gchar *reason = strstr (why->message, ": ");

            g_ptr_array_add (self->skipped,
                             g_strdup_printf ("%s: %s", name, reason != NULL ? reason + 2 : why->message));
            continue;
        }
        if (!add_slot (self, key, name))
            g_ptr_array_add (self->skipped, g_strdup_printf ("%s: the same key as one already loaded", name));
    }
    return TRUE;
}

guint
lrg_auth_keyring_get_n_keys (LrgAuthKeyring *self)
{
    g_return_val_if_fail (LRG_IS_AUTH_KEYRING (self), 0);
    return self->slots->len;
}

LrgAuthKey *
lrg_auth_keyring_get_key (LrgAuthKeyring *self,
                          guint           index)
{
    g_return_val_if_fail (LRG_IS_AUTH_KEYRING (self), NULL);
    if (index >= self->slots->len)
        return NULL;
    return ((Slot *)g_ptr_array_index (self->slots, index))->key;
}

const gchar *
lrg_auth_keyring_get_key_name (LrgAuthKeyring *self,
                               guint           index)
{
    g_return_val_if_fail (LRG_IS_AUTH_KEYRING (self), NULL);
    if (index >= self->slots->len)
        return NULL;
    return ((Slot *)g_ptr_array_index (self->slots, index))->name;
}

GPtrArray *
lrg_auth_keyring_get_skipped (LrgAuthKeyring *self)
{
    g_return_val_if_fail (LRG_IS_AUTH_KEYRING (self), NULL);
    return self->skipped;
}

LrgAuthKey *
lrg_auth_keyring_generate (const gchar  *directory,
                           const gchar  *name,
                           const gchar  *comment,
                           GError      **error)
{
    g_autoptr(LrgAuthKey) key = NULL;
    g_autofree gchar *path = NULL;

    g_return_val_if_fail (directory != NULL, NULL);
    g_return_val_if_fail (name != NULL, NULL);

    if (name[0] == '\0' || name[0] == '.' || strchr (name, '/') != NULL || g_str_has_suffix (name, ".pub"))
    {
        g_set_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "\"%s\" is not a plain key file name", name);
        return NULL;
    }
    if (g_mkdir_with_parents (directory, 0700) != 0)
    {
        g_set_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_IO, "%s: cannot create the directory", directory);
        return NULL;
    }
    key = lrg_auth_key_generate (comment, error);
    if (key == NULL)
        return NULL;
    path = g_build_filename (directory, name, NULL);
    if (!lrg_auth_key_save (key, path, error))
        return NULL;
    return g_steal_pointer (&key);
}
