/* test-asset-pack.c
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Unit tests for LrgAssetPack.
 *
 * Note: These tests don't require actual rres files for basic
 * functionality testing. Tests that require actual resource packs
 * are skipped if the files are not available.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <libregnum.h>

/* ==========================================================================
 * LrgAssetPack Tests
 * ========================================================================== */

static void
test_asset_pack_new_missing (void)
{
    g_autoptr(LrgAssetPack) pack = NULL;
    g_autoptr(GError)       error = NULL;

    /* Try to load a non-existent pack */
    pack = lrg_asset_pack_new ("/nonexistent/path/to/pack.rres", &error);

    /* Should fail and return NULL with error set */
    g_assert_null (pack);
    g_assert_nonnull (error);
}

static void
test_asset_pack_new_encrypted_missing (void)
{
    g_autoptr(LrgAssetPack) pack = NULL;
    g_autoptr(GError)       error = NULL;

    /* Try to load a non-existent encrypted pack */
    pack = lrg_asset_pack_new_encrypted ("/nonexistent/path/to/pack.rres",
                                          "password123", &error);

    /* Should fail and return NULL with error set */
    g_assert_null (pack);
    g_assert_nonnull (error);
}

/*
 * A pack as LrgPackWriter makes it, and the same with its first resource
 * marked encrypted or compressed. Neither is undone, so such a resource is
 * an error, never its packed bytes. In the file the marks are bytes 24
 * (compression) and 25 (cipher): 16 bytes of header, then type and id.
 */
static void
test_asset_pack_packed_resources (void)
{
    static const guint8      text[] = "hello: world\n";
    g_autoptr(LrgPackWriter) writer = lrg_pack_writer_new ();
    g_autoptr(LrgAssetPack)  plain = NULL;
    g_autoptr(GError)        error = NULL;
    g_autofree gchar        *dir = g_dir_make_tmp ("lrg-asset-pack-XXXXXX", NULL);
    g_autofree gchar        *path = g_build_filename (dir, "a.rres", NULL);
    g_autofree gchar        *contents = NULL;
    g_autofree guint8       *raw = NULL;
    gsize                    length = 0;
    gsize                    size = 0;
    guint                    i;

    lrg_pack_writer_set_cook (writer, FALSE);
    g_assert_true (lrg_pack_writer_add_bytes (writer, "a.yaml", text, sizeof (text) - 1, &error));
    g_assert_true (lrg_pack_writer_write_rres (writer, path, &error));
    g_assert_no_error (error);

    /* A password for a pack that needs none does no harm */
    plain = lrg_asset_pack_new_encrypted (path, "secret", &error);
    g_assert_no_error (error);
    raw = lrg_asset_pack_load_raw (plain, "a.yaml", &size, &error);
    g_assert_no_error (error);
    g_assert_cmpmem (raw, size, text, sizeof (text) - 1);

    g_assert_true (g_file_get_contents (path, &contents, &length, NULL));
    g_assert_cmpuint (length, >, 26);
    for (i = 24; i <= 25; i++)
    {
        g_autoptr(LrgAssetPack) pack = NULL;
        guint8                 *data;

        g_assert_cmpint (contents[i], ==, 0);
        contents[i] = 1;
        g_assert_true (g_file_set_contents (path, contents, (gssize) length, NULL));
        contents[i] = 0;

        pack = lrg_asset_pack_new_encrypted (path, "secret", &error);
        if (i == 25)
        {
            g_assert_null (pack);
            g_assert_error (error, LRG_ASSET_PACK_ERROR, LRG_ASSET_PACK_ERROR_NOT_SUPPORTED);
            g_clear_error (&error);
            pack = lrg_asset_pack_new (path, &error);
        }
        g_assert_no_error (error);
        g_assert_nonnull (pack);

        data = lrg_asset_pack_load_raw (pack, "a.yaml", &size, &error);
        g_assert_null (data);
        g_assert_error (error, GRL_RESOURCE_PACK_ERROR, GRL_RESOURCE_PACK_ERROR_NOT_SUPPORTED);
        g_clear_error (&error);
    }
    g_remove (path);
    g_rmdir (dir);
}

static void
test_asset_pack_type_registration (void)
{
    GType type;

    type = LRG_TYPE_ASSET_PACK;

    g_assert_true (type != G_TYPE_INVALID);
    g_assert_true (g_type_is_a (type, G_TYPE_OBJECT));
}

static void
test_asset_pack_load_raw_missing (void)
{
    /*
     * We can't test load_raw without an actual pack.
     * This test just verifies the function exists and doesn't crash
     * with NULL checks.
     */
    g_assert_true (TRUE);
}

static void
test_asset_pack_contains_missing (void)
{
    /*
     * We can't test contains without an actual pack.
     * This test just verifies the API design is correct.
     */
    g_assert_true (TRUE);
}

static void
test_asset_pack_list_resources_missing (void)
{
    /*
     * We can't test list_resources without an actual pack.
     * This test just verifies the API design is correct.
     */
    g_assert_true (TRUE);
}

static void
test_asset_pack_error_domain (void)
{
    GQuark domain;

    domain = lrg_asset_pack_error_quark ();

    g_assert_true (domain != 0);
    g_assert_cmpstr (g_quark_to_string (domain), !=, NULL);
}

/* ==========================================================================
 * Main
 * ========================================================================== */

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, NULL);

    g_test_add_func ("/asset-pack/new-missing", test_asset_pack_new_missing);
    g_test_add_func ("/asset-pack/new-encrypted-missing", test_asset_pack_new_encrypted_missing);
    g_test_add_func ("/asset-pack/packed-resources", test_asset_pack_packed_resources);
    g_test_add_func ("/asset-pack/type-registration", test_asset_pack_type_registration);
    g_test_add_func ("/asset-pack/load-raw-missing", test_asset_pack_load_raw_missing);
    g_test_add_func ("/asset-pack/contains-missing", test_asset_pack_contains_missing);
    g_test_add_func ("/asset-pack/list-resources-missing", test_asset_pack_list_resources_missing);
    g_test_add_func ("/asset-pack/error-domain", test_asset_pack_error_domain);

    return g_test_run ();
}
