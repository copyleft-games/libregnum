/* test-auth.c - player authentication: keys, keyrings, authorized keys, policies
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#include <string.h>
#include <sys/stat.h>

/*
 * A throwaway key made by OpenSSH's ssh-keygen (-t ed25519 -N ""), only
 * ever used by this test: reading it proves the format is OpenSSH's, and
 * its fingerprint is what `ssh-keygen -lf` printed.
 */
static const gchar openssh_private[] =
    "-----BEGIN OPENSSH PRIVATE KEY-----\n"
    "b3BlbnNzaC1rZXktdjEAAAAABG5vbmUAAAAEbm9uZQAAAAAAAAABAAAAMwAAAAtzc2gtZW\n"
    "QyNTUxOQAAACB8BwISITp6K4+/zbcPDCjuKN0sCygWVXR9whg4Qw9lHAAAAJjxdiE+8XYh\n"
    "PgAAAAtzc2gtZWQyNTUxOQAAACB8BwISITp6K4+/zbcPDCjuKN0sCygWVXR9whg4Qw9lHA\n"
    "AAAEA/pqy9FY3riULwQ5ZtxWVjdxjABMrJTyUHVs/RoRH+wnwHAhIhOnorj7/Ntw8MKO4o\n"
    "3SwLKBZVdH3CGDhDD2UcAAAAEmZpeHR1cmVAbGlicmVjcmFmdAECAw==\n"
    "-----END OPENSSH PRIVATE KEY-----\n";
static const gchar openssh_public[] =
    "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIHwHAhIhOnorj7/Ntw8MKO4o3SwLKBZVdH3CGDhDD2Uc fixture@librecraft";
static const gchar openssh_fingerprint[] = "SHA256:HLBZLbItLNclBtsxSJfjc6gABrIdwIoig/TSAWHmy8w";

/* the start of an ssh-keygen key encrypted with a passphrase (aes256-ctr, bcrypt) */
static const gchar openssh_encrypted[] =
    "-----BEGIN OPENSSH PRIVATE KEY-----\n"
    "b3BlbnNzaC1rZXktdjEAAAAACmFlczI1Ni1jdHIAAAAGYmNyeXB0AAAAGAAAABBVjlrq0X\n"
    "kh8sgvU1UAyWQaAAAAIAAAAAEAAAAzAAAAC3NzaC1lZDI1NTE5AAAAIEDNoq78FhveHK8O\n"
    "-----END OPENSSH PRIVATE KEY-----\n";

static gchar *
make_dir (void)
{
    g_autoptr(GError) error = NULL;
    gchar *dir = g_dir_make_tmp ("lrg-auth-XXXXXX", &error);

    g_assert_no_error (error);
    return dir;
}

static void
rm_tree (const gchar *dir)
{
    g_autoptr(GDir) d = g_dir_open (dir, 0, NULL);
    const gchar *name;

    while (d != NULL && (name = g_dir_read_name (d)) != NULL)
    {
        g_autofree gchar *path = g_build_filename (dir, name, NULL);

        g_remove (path);
    }
    g_rmdir (dir);
}

/* ── keys ──────────────────────────────────────────────────────────────── */

/* OpenSSH's own files read back exactly */
static void
test_auth_key_openssh (void)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(LrgAuthKey) priv = lrg_auth_key_new_from_private_data (openssh_private, &error);
    g_autoptr(LrgAuthKey) pub = NULL;
    g_autofree gchar *line = NULL;
    g_autofree gchar *fp = NULL;
    g_autoptr(GBytes) bytes = NULL;

    g_assert_no_error (error);
    g_assert_true (lrg_auth_key_has_private (priv));
    g_assert_cmpstr (lrg_auth_key_get_comment (priv), ==, "fixture@librecraft");
    line = lrg_auth_key_get_public_line (priv);
    g_assert_cmpstr (line, ==, openssh_public);
    fp = lrg_auth_key_get_fingerprint (priv);
    g_assert_cmpstr (fp, ==, openssh_fingerprint);
    bytes = lrg_auth_key_get_public_bytes (priv);
    g_assert_cmpuint (g_bytes_get_size (bytes), ==, 32);

    pub = lrg_auth_key_new_from_public_line (openssh_public, &error);
    g_assert_no_error (error);
    g_assert_false (lrg_auth_key_has_private (pub));
    g_assert_true (lrg_auth_key_equal (pub, priv));

    /* a public key cannot sign or be written as a private one */
    {
        g_autoptr(GBytes) msg = g_bytes_new_static ("x", 1);
        g_autoptr(GBytes) sig = lrg_auth_key_sign (pub, msg, &error);

        g_assert_null (sig);
        g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_NO_PRIVATE_KEY);
        g_clear_error (&error);
        g_assert_null (lrg_auth_key_to_private_data (pub, &error));
        g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_NO_PRIVATE_KEY);
        g_clear_error (&error);
    }
}

/* what libregnum writes, it (and OpenSSH) reads */
static void
test_auth_key_round_trip (void)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(LrgAuthKey) key = lrg_auth_key_generate ("alice@laptop", &error);
    g_autoptr(LrgAuthKey) back = NULL;
    g_autoptr(LrgAuthKey) other = NULL;
    g_autofree gchar *data = NULL;
    g_autofree gchar *line = NULL;
    g_autofree gchar *line_back = NULL;

    g_assert_no_error (error);
    g_assert_true (lrg_auth_key_has_private (key));
    data = lrg_auth_key_to_private_data (key, &error);
    g_assert_no_error (error);
    g_assert_true (g_str_has_prefix (data, "-----BEGIN OPENSSH PRIVATE KEY-----\n"));
    back = lrg_auth_key_new_from_private_data (data, &error);
    g_assert_no_error (error);
    g_assert_true (lrg_auth_key_equal (key, back));
    g_assert_cmpstr (lrg_auth_key_get_comment (back), ==, "alice@laptop");
    line = lrg_auth_key_get_public_line (key);
    line_back = lrg_auth_key_get_public_line (back);
    g_assert_cmpstr (line, ==, line_back);

    other = lrg_auth_key_generate (NULL, &error);
    g_assert_false (lrg_auth_key_equal (key, other));
    g_assert_null (lrg_auth_key_get_comment (other));
    lrg_auth_key_set_comment (other, "bob\nevil");
    g_assert_cmpstr (lrg_auth_key_get_comment (other), ==, "bobevil");
}

/* signatures verify for the key and message they are for, nothing else */
static void
test_auth_key_sign (void)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(LrgAuthKey) key = lrg_auth_key_new_from_private_data (openssh_private, &error);
    g_autoptr(LrgAuthKey) other = lrg_auth_key_generate (NULL, &error);
    g_autoptr(GBytes) nonce = lrg_auth_new_nonce ();
    g_autoptr(GBytes) nonce2 = lrg_auth_new_nonce ();
    g_autoptr(GBytes) msg = lrg_auth_build_message ("game", nonce, "alice");
    g_autoptr(GBytes) sig = NULL;
    g_autoptr(GBytes) short_sig = g_bytes_new_static ("short", 5);

    g_assert_cmpuint (g_bytes_get_size (nonce), ==, LRG_AUTH_NONCE_SIZE);
    g_assert_false (g_bytes_equal (nonce, nonce2));
    sig = lrg_auth_key_sign (key, msg, &error);
    g_assert_no_error (error);
    g_assert_cmpuint (g_bytes_get_size (sig), ==, LRG_AUTH_SIGNATURE_SIZE);
    g_assert_true (lrg_auth_key_verify (key, msg, sig));
    g_assert_false (lrg_auth_key_verify (other, msg, sig));
    g_assert_false (lrg_auth_key_verify (key, msg, short_sig));
    g_assert_false (lrg_auth_key_verify (key, msg, NULL));

    /* the message binds every field: another context, nonce or identity differs */
    {
        g_autoptr(GBytes) m1 = lrg_auth_build_message ("other", nonce, "alice");
        g_autoptr(GBytes) m2 = lrg_auth_build_message ("game", nonce2, "alice");
        g_autoptr(GBytes) m3 = lrg_auth_build_message ("game", nonce, "bob");
        g_autoptr(GBytes) m4 = lrg_auth_build_message ("gam", nonce, "ealice");

        g_assert_false (lrg_auth_key_verify (key, m1, sig));
        g_assert_false (lrg_auth_key_verify (key, m2, sig));
        g_assert_false (lrg_auth_key_verify (key, m3, sig));
        g_assert_false (g_bytes_equal (msg, m4));
    }
}

/* every bad input fails with the right error, never crashes */
static void
test_auth_key_malformed (void)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *truncated = NULL;
    g_autofree gchar *flipped = NULL;

    g_assert_null (lrg_auth_key_new_from_private_data (openssh_encrypted, &error));
    g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_UNSUPPORTED);
    g_clear_error (&error);

    g_assert_null (lrg_auth_key_new_from_private_data ("-----BEGIN RSA PRIVATE KEY-----\nAAAA\n", &error));
    g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_UNSUPPORTED);
    g_clear_error (&error);

    g_assert_null (lrg_auth_key_new_from_private_data ("hello", &error));
    g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE);
    g_clear_error (&error);

    /* cut short inside the base64 */
    truncated = g_strdup (openssh_private);
    g_assert_nonnull (strstr (truncated, "/pqy9"));
    strcpy (strstr (truncated, "/pqy9") + 3, "\n-----END OPENSSH PRIVATE KEY-----\n");
    g_assert_null (lrg_auth_key_new_from_private_data (truncated, &error));
    g_assert_nonnull (error);
    g_clear_error (&error);

    /* a changed byte of the private half no longer matches the public half */
    flipped = g_strdup (openssh_private);
    {
        gchar *p = strstr (flipped, "/pqy9");

        g_assert_nonnull (p);
        p[1] = (p[1] == 'p') ? 'q' : 'p';
    }
    g_assert_null (lrg_auth_key_new_from_private_data (flipped, &error));
    g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE);
    g_clear_error (&error);

    g_assert_null (lrg_auth_key_new_from_public_line ("ssh-rsa AAAAB3NzaC1yc2E= x", &error));
    g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_UNSUPPORTED);
    g_clear_error (&error);
    g_assert_null (lrg_auth_key_new_from_public_line ("ssh-ed25519 not*base64", &error));
    g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE);
    g_clear_error (&error);
    /* an rsa blob labelled ed25519 */
    g_assert_null (lrg_auth_key_new_from_public_line ("ssh-ed25519 AAAAB3NzaC1yc2EAAAADAQAB", &error));
    g_assert_nonnull (error);
    g_clear_error (&error);
    g_assert_null (lrg_auth_key_new_from_public_line ("", &error));
    g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE);
    g_clear_error (&error);
}

/* saving: modes 0600 and 0644, never overwriting */
static void
test_auth_key_save (void)
{
    g_autofree gchar *dir = make_dir ();
    g_autofree gchar *path = g_build_filename (dir, "id_ed25519", NULL);
    g_autofree gchar *pub_path = g_strconcat (path, ".pub", NULL);
    g_autofree gchar *pub_data = NULL;
    g_autofree gchar *line = NULL;
    g_autoptr(GError) error = NULL;
    g_autoptr(LrgAuthKey) key = lrg_auth_key_generate ("me", &error);
    g_autoptr(LrgAuthKey) back = NULL;
    GStatBuf st;

    g_assert_true (lrg_auth_key_save (key, path, &error));
    g_assert_no_error (error);
    g_assert_cmpint (g_stat (path, &st), ==, 0);
#ifdef G_OS_UNIX    /* Windows has no such modes */
    g_assert_cmpuint (st.st_mode & 0777, ==, 0600);
#endif
    g_assert_cmpint (g_stat (pub_path, &st), ==, 0);
#ifdef G_OS_UNIX    /* Windows has no such modes */
    g_assert_cmpuint (st.st_mode & 0777, ==, 0644);
#endif
    g_assert_true (g_file_get_contents (pub_path, &pub_data, NULL, NULL));
    line = lrg_auth_key_get_public_line (key);
    g_assert_true (g_str_has_prefix (pub_data, line));
    back = lrg_auth_key_new_from_private_file (path, &error);
    g_assert_no_error (error);
    g_assert_true (lrg_auth_key_equal (key, back));

    g_assert_false (lrg_auth_key_save (key, path, &error));
    g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_EXISTS);
    g_clear_error (&error);
    g_assert_null (lrg_auth_key_new_from_private_file ("/nonexistent/key", &error));
    g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_IO);
    rm_tree (dir);
}

/* ── keyrings ──────────────────────────────────────────────────────────── */

static void
test_auth_keyring (void)
{
    g_autofree gchar *dir = make_dir ();
    g_autofree gchar *fixture = g_build_filename (dir, "a_openssh", NULL);
    g_autofree gchar *junk = g_build_filename (dir, "notes.txt", NULL);
    g_autofree gchar *enc = g_build_filename (dir, "c_encrypted", NULL);
    g_autofree gchar *sub = g_build_filename (dir, "d_dir", NULL);
    g_autoptr(GError) error = NULL;
    g_autoptr(LrgAuthKeyring) ring = lrg_auth_keyring_new ();
    g_autoptr(LrgAuthKeyring) empty = lrg_auth_keyring_new ();
    g_autoptr(LrgAuthKey) made = NULL;
    g_autoptr(LrgAuthKey) extra = NULL;
    GPtrArray *skipped;

    g_assert_true (g_file_set_contents (fixture, openssh_private, -1, NULL));
    g_assert_true (g_file_set_contents (junk, "not a key", -1, NULL));
    g_assert_true (g_file_set_contents (enc, openssh_encrypted, -1, NULL));
    g_assert_cmpint (g_mkdir (sub, 0700), ==, 0);
    made = lrg_auth_keyring_generate (dir, "b_made", "made", &error);
    g_assert_no_error (error);
    g_assert_nonnull (made);
    g_assert_null (lrg_auth_keyring_generate (dir, "b_made", NULL, &error));
    g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_EXISTS);
    g_clear_error (&error);
    g_assert_null (lrg_auth_keyring_generate (dir, "../escape", NULL, &error));
    g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE);
    g_clear_error (&error);

    /* in name order: a_openssh, b_made; the rest skipped with reasons */
    g_assert_true (lrg_auth_keyring_load_directory (ring, dir, &error));
    g_assert_no_error (error);
    g_assert_cmpuint (lrg_auth_keyring_get_n_keys (ring), ==, 2);
    g_assert_cmpstr (lrg_auth_keyring_get_key_name (ring, 0), ==, "a_openssh");
    g_assert_cmpstr (lrg_auth_keyring_get_key_name (ring, 1), ==, "b_made");
    g_assert_true (lrg_auth_key_equal (lrg_auth_keyring_get_key (ring, 1), made));
    g_assert_null (lrg_auth_keyring_get_key (ring, 2));
    g_assert_null (lrg_auth_keyring_get_key_name (ring, 2));
    skipped = lrg_auth_keyring_get_skipped (ring);
    g_assert_cmpuint (skipped->len, ==, 3);

    /* the same key twice is offered once */
    g_assert_false (lrg_auth_keyring_add (ring, made));
    extra = lrg_auth_key_generate (NULL, &error);
    g_assert_true (lrg_auth_keyring_add (ring, extra));
    g_assert_cmpuint (lrg_auth_keyring_get_n_keys (ring), ==, 3);
    g_assert_null (lrg_auth_keyring_get_key_name (ring, 2));

    /* a missing directory is just empty */
    g_assert_true (lrg_auth_keyring_load_directory (empty, "/nonexistent/keys", &error));
    g_assert_cmpuint (lrg_auth_keyring_get_n_keys (empty), ==, 0);
    {
        g_autofree gchar *pub = g_strconcat (fixture, ".pub", NULL);
        g_autofree gchar *made_path = g_build_filename (dir, "b_made", NULL);
        g_autofree gchar *made_pub = g_build_filename (dir, "b_made.pub", NULL);

        g_remove (made_path);
        g_remove (made_pub);
        g_remove (pub);
        g_rmdir (sub);
    }
    rm_tree (dir);
}

/* ── authorized keys ───────────────────────────────────────────────────── */

static void
test_auth_authorized_keys (void)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(LrgAuthAuthorizedKeys) list = lrg_auth_authorized_keys_new ();
    g_autoptr(LrgAuthKey) fixture = lrg_auth_key_new_from_public_line (openssh_public, NULL);
    g_autoptr(LrgAuthKey) anyone = lrg_auth_key_generate (NULL, NULL);
    g_autoptr(LrgAuthKey) stranger = lrg_auth_key_generate (NULL, NULL);
    g_autofree gchar *anyone_line = lrg_auth_key_get_public_line (anyone);
    g_autofree gchar *text = NULL;
    g_autofree gchar *out = NULL;
    const gchar *identity = NULL;
    GPtrArray *skipped;

    text = g_strdup_printf ("# operators\n"
                            "\n"
                            "name=\"Alice\" %s\n"
                            "no-pty,name=\"bob, the builder\",command=\"x\" %s\n"
                            "%s\n"
                            "ssh-rsa AAAAB3NzaC1yc2E= old\n"
                            "name=\"unclosed %s\n"
                            "garbage line\n",
                            openssh_public, openssh_public, anyone_line, anyone_line);
    g_assert_true (lrg_auth_authorized_keys_load_data (list, text, &error));
    g_assert_no_error (error);
    g_assert_cmpuint (lrg_auth_authorized_keys_get_n_entries (list), ==, 3);
    skipped = lrg_auth_authorized_keys_get_skipped (list);
    g_assert_cmpuint (skipped->len, ==, 3);
    g_assert_nonnull (lrg_auth_authorized_keys_get_entry (list, 0, &identity));
    g_assert_cmpstr (identity, ==, "Alice");
    lrg_auth_authorized_keys_get_entry (list, 1, &identity);
    g_assert_cmpstr (identity, ==, "bob, the builder");
    lrg_auth_authorized_keys_get_entry (list, 2, &identity);
    g_assert_null (identity);
    g_assert_null (lrg_auth_authorized_keys_get_entry (list, 3, &identity));

    /* names tie keys; case does not matter; unnamed keys may claim any name */
    g_assert_cmpint (lrg_auth_authorized_keys_check (list, fixture, "alice"), ==, LRG_AUTH_RESULT_ACCEPTED);
    g_assert_cmpint (lrg_auth_authorized_keys_check (list, fixture, "bob, the builder"), ==, LRG_AUTH_RESULT_ACCEPTED);
    g_assert_cmpint (lrg_auth_authorized_keys_check (list, fixture, "mallory"), ==, LRG_AUTH_RESULT_WRONG_IDENTITY);
    g_assert_cmpint (lrg_auth_authorized_keys_check (list, fixture, NULL), ==, LRG_AUTH_RESULT_WRONG_IDENTITY);
    g_assert_cmpint (lrg_auth_authorized_keys_check (list, anyone, "whoever"), ==, LRG_AUTH_RESULT_ACCEPTED);
    g_assert_cmpint (lrg_auth_authorized_keys_check (list, stranger, "alice"), ==, LRG_AUTH_RESULT_UNKNOWN_KEY);

    /* written back and read again: the same entries */
    lrg_auth_authorized_keys_add (list, stranger, "Carol");
    out = lrg_auth_authorized_keys_to_data (list);
    {
        g_autoptr(LrgAuthAuthorizedKeys) again = lrg_auth_authorized_keys_new ();

        g_assert_true (lrg_auth_authorized_keys_load_data (again, out, NULL));
        g_assert_cmpuint (lrg_auth_authorized_keys_get_n_entries (again), ==, 4);
        g_assert_cmpint (lrg_auth_authorized_keys_check (again, stranger, "carol"), ==, LRG_AUTH_RESULT_ACCEPTED);
        g_assert_cmpint (lrg_auth_authorized_keys_check (again, fixture, "bob, the builder"), ==,
                         LRG_AUTH_RESULT_ACCEPTED);
    }
    g_assert_false (lrg_auth_authorized_keys_load_data (list, NULL, &error));
    g_clear_error (&error);
}

/* a file: missing is empty, edits are noticed */
static void
test_auth_authorized_keys_file (void)
{
    g_autofree gchar *dir = make_dir ();
    g_autofree gchar *path = g_build_filename (dir, "authorized_keys", NULL);
    g_autoptr(GError) error = NULL;
    g_autoptr(LrgAuthAuthorizedKeys) list = lrg_auth_authorized_keys_new ();
    g_autoptr(LrgAuthKey) fixture = lrg_auth_key_new_from_public_line (openssh_public, NULL);
    g_autofree gchar *two = NULL;

    g_assert_true (lrg_auth_authorized_keys_load_file (list, path, &error));
    g_assert_cmpstr (lrg_auth_authorized_keys_get_path (list), ==, path);
    g_assert_cmpuint (lrg_auth_authorized_keys_get_n_entries (list), ==, 0);
    g_assert_false (lrg_auth_authorized_keys_reload_if_changed (list, NULL));

    g_assert_true (g_file_set_contents (path, openssh_public, -1, NULL));
    g_assert_true (lrg_auth_authorized_keys_reload_if_changed (list, &error));
    g_assert_cmpuint (lrg_auth_authorized_keys_get_n_entries (list), ==, 1);
    g_assert_false (lrg_auth_authorized_keys_reload_if_changed (list, NULL));

    /* a longer file (size differs even within the same second) */
    two = g_strdup_printf ("%s\nname=\"x_y\" %s\n", openssh_public, openssh_public);
    g_assert_true (g_file_set_contents (path, two, -1, NULL));
    g_assert_true (lrg_auth_authorized_keys_reload_if_changed (list, &error));
    g_assert_cmpuint (lrg_auth_authorized_keys_get_n_entries (list), ==, 2);

    g_remove (path);
    g_assert_true (lrg_auth_authorized_keys_reload_if_changed (list, &error));
    g_assert_cmpuint (lrg_auth_authorized_keys_get_n_entries (list), ==, 0);
    g_assert_cmpint (lrg_auth_authorized_keys_check (list, fixture, "x_y"), ==, LRG_AUTH_RESULT_UNKNOWN_KEY);
    rm_tree (dir);
}

/* ── policies ──────────────────────────────────────────────────────────── */

static void
test_auth_policy_methods (void)
{
    g_autoptr(GError) error = NULL;
    LrgAuthMethods m = 0;

    g_assert_true (lrg_auth_methods_from_string ("key, address", &m, &error));
    g_assert_cmpint (m, ==, LRG_AUTH_METHOD_KEY | LRG_AUTH_METHOD_ADDRESS);
    g_assert_true (lrg_auth_methods_from_string ("NONE", &m, &error));
    g_assert_cmpint (m, ==, LRG_AUTH_METHOD_NONE);
    g_assert_false (lrg_auth_methods_from_string ("key,password", &m, &error));
    g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE);
    g_clear_error (&error);
    g_assert_false (lrg_auth_methods_from_string (" , ", &m, &error));
    g_clear_error (&error);
    g_assert_cmpstr (lrg_auth_result_to_string (LRG_AUTH_RESULT_ACCEPTED), ==, "accepted");
    g_assert_nonnull (lrg_auth_result_to_string (LRG_AUTH_RESULT_BAD_SIGNATURE));
    g_assert_true (G_TYPE_IS_FLAGS (LRG_TYPE_AUTH_METHODS));
    g_assert_true (G_TYPE_IS_ENUM (LRG_TYPE_AUTH_RESULT));
    g_assert_true (G_TYPE_IS_ENUM (LRG_TYPE_AUTH_ERROR));
}

static void
test_auth_policy_addresses (void)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(LrgAuthPolicy) open = lrg_auth_policy_new (LRG_AUTH_METHOD_NONE);
    g_autoptr(LrgAuthPolicy) lan = lrg_auth_policy_new (LRG_AUTH_METHOD_ADDRESS | LRG_AUTH_METHOD_KEY);

    g_assert_true (lrg_auth_policy_allows_address (open, "203.0.113.9"));
    g_assert_true (lrg_auth_policy_allows_address (open, NULL));
    g_assert_false (lrg_auth_policy_wants_key (open, "203.0.113.9"));

    g_assert_true (lrg_auth_policy_add_address (lan, "192.168.1.0/24", &error));
    g_assert_true (lrg_auth_policy_add_address (lan, " ::1 ", &error));
    g_assert_false (lrg_auth_policy_add_address (lan, "not-an-address", &error));
    g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE);
    g_clear_error (&error);
    g_assert_cmpuint (lrg_auth_policy_get_n_addresses (lan), ==, 2);

    g_assert_true (lrg_auth_policy_allows_address (lan, "192.168.1.40"));
    g_assert_true (lrg_auth_policy_allows_address (lan, "192.168.1.40:51234"));
    g_assert_true (lrg_auth_policy_allows_address (lan, "::ffff:192.168.1.7"));
    g_assert_true (lrg_auth_policy_allows_address (lan, "[::1]"));
    g_assert_true (lrg_auth_policy_allows_address (lan, "::1"));
    g_assert_false (lrg_auth_policy_allows_address (lan, "192.168.2.1"));
    g_assert_false (lrg_auth_policy_allows_address (lan, "garbage"));
    g_assert_false (lrg_auth_policy_allows_address (lan, NULL));
    g_assert_true (lrg_auth_policy_wants_key (lan, "192.168.2.1"));
    g_assert_false (lrg_auth_policy_wants_key (lan, "192.168.1.2"));

    lrg_auth_policy_clear_addresses (lan);
    g_assert_cmpuint (lrg_auth_policy_get_n_addresses (lan), ==, 0);
    g_assert_false (lrg_auth_policy_allows_address (lan, "192.168.1.40"));
    lrg_auth_policy_set_methods (lan, LRG_AUTH_METHOD_ADDRESS);
    g_assert_cmpint (lrg_auth_policy_get_methods (lan), ==, LRG_AUTH_METHOD_ADDRESS);
    g_assert_false (lrg_auth_policy_wants_key (lan, "192.168.2.1"));
}

/* hostile input: oversize lines, FIFOs, mapped addresses, empty names, failed reloads */
static void
test_auth_hardening (void)
{
    g_autofree gchar *dir = make_dir ();
    g_autofree gchar *path = g_build_filename (dir, "authorized_keys", NULL);
#ifdef G_OS_UNIX
    g_autofree gchar *fifo = g_build_filename (dir, "pipe", NULL);
#endif
    g_autofree gchar *huge = g_strnfill (20 * 1024, 'A');
    g_autofree gchar *long_line = g_strdup_printf ("ssh-ed25519 %s", huge);
    g_autofree gchar *empty_name = g_strdup_printf ("name=\"\" %s\n", openssh_public);
    g_autofree gchar *listed = g_strdup_printf ("name=\"x_y\" %s\n", openssh_public);
    g_autoptr(GError) error = NULL;
    g_autoptr(LrgAuthKey) fixture = lrg_auth_key_new_from_public_line (openssh_public, NULL);
    g_autoptr(LrgAuthKey) key = NULL;
    g_autoptr(LrgAuthAuthorizedKeys) list = lrg_auth_authorized_keys_new ();
    g_autoptr(LrgAuthPolicy) lan = lrg_auth_policy_new (LRG_AUTH_METHOD_ADDRESS);
    gchar *interleaved = "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIHwHAhIhOnorj7/Ntw8MKO4o3SwLKBZVdH3CGDhDD2=c";

    /* an oversize key line is refused before it is decoded */
    key = lrg_auth_key_new_from_public_line (long_line, &error);
    g_assert_null (key);
    g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE);
    g_clear_error (&error);

    /* padding in the middle of base64 is not base64 */
    g_assert_null (lrg_auth_key_new_from_public_line (interleaved, NULL));

#ifdef G_OS_UNIX
    /* a FIFO is not a key file (it would block a reader forever) */
    g_assert_cmpint (mkfifo (fifo, 0600), ==, 0);
    key = lrg_auth_key_new_from_private_file (fifo, &error);
    g_assert_null (key);
    g_assert_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE);
    g_clear_error (&error);
#endif

    /* IPv4-mapped addresses in every spelling are the IPv4 address */
    g_assert_true (lrg_auth_policy_add_address (lan, "192.168.1.0/24", NULL));
    g_assert_true (lrg_auth_policy_allows_address (lan, "::ffff:192.168.1.7"));
    g_assert_true (lrg_auth_policy_allows_address (lan, "::ffff:c0a8:107"));
    g_assert_true (lrg_auth_policy_allows_address (lan, "[0:0:0:0:0:ffff:c0a8:107]:25565"));
    g_assert_false (lrg_auth_policy_allows_address (lan, "::ffff:c0a8:207"));
    g_assert_false (lrg_auth_policy_allows_address (lan, "::192.168.1.7"));

    /* name="" does not widen an entry to every name */
    g_assert_true (lrg_auth_authorized_keys_load_data (list, empty_name, &error));
    g_assert_cmpuint (lrg_auth_authorized_keys_get_n_entries (list), ==, 0);
    g_assert_cmpuint (lrg_auth_authorized_keys_get_skipped (list)->len, ==, 1);

    /* a revoked key is gone at once, even if the file's size and second are unchanged */
    g_assert_true (g_file_set_contents (path, listed, -1, NULL));
    g_assert_true (lrg_auth_authorized_keys_load_file (list, path, &error));
    g_assert_cmpint (lrg_auth_authorized_keys_check (list, fixture, "x_y"), ==, LRG_AUTH_RESULT_ACCEPTED);
    {
        g_autofree gchar *same_size = g_strdup (listed);

        same_size[6] = 'z';    /* name="z_y" */
        g_assert_true (g_file_set_contents (path, same_size, -1, NULL));
        g_assert_true (lrg_auth_authorized_keys_reload_if_changed (list, &error));
        g_assert_cmpint (lrg_auth_authorized_keys_check (list, fixture, "x_y"), ==, LRG_AUTH_RESULT_WRONG_IDENTITY);
    }

    /* a list that cannot be read admits nobody (fail closed), and is retried */
    g_assert_true (g_file_set_contents (path, listed, -1, NULL));
    g_assert_true (lrg_auth_authorized_keys_reload_if_changed (list, &error));
    g_assert_cmpint (lrg_auth_authorized_keys_check (list, fixture, "x_y"), ==, LRG_AUTH_RESULT_ACCEPTED);
    g_remove (path);
    g_assert_cmpint (g_mkdir (path, 0700), ==, 0);    /* a directory where the file was */
    g_assert_false (lrg_auth_authorized_keys_reload_if_changed (list, NULL) &&
                    lrg_auth_authorized_keys_check (list, fixture, "x_y") == LRG_AUTH_RESULT_ACCEPTED);
    g_assert_cmpint (lrg_auth_authorized_keys_check (list, fixture, "x_y"), ==, LRG_AUTH_RESULT_UNKNOWN_KEY);
    rm_tree (dir);
}

/* the whole exchange, as a game carries it */
static void
test_auth_policy_keys (void)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(LrgAuthPolicy) policy = lrg_auth_policy_new (LRG_AUTH_METHOD_KEY);
    g_autoptr(LrgAuthAuthorizedKeys) list = lrg_auth_authorized_keys_new ();
    g_autoptr(LrgAuthKeyring) ring = lrg_auth_keyring_new ();
    g_autoptr(LrgAuthKey) alice = lrg_auth_key_generate ("alice", NULL);
    g_autoptr(LrgAuthKey) spare = lrg_auth_key_generate ("spare", NULL);
    g_autoptr(GBytes) nonce = lrg_auth_new_nonce ();
    g_autoptr(GBytes) old_nonce = lrg_auth_new_nonce ();
    g_autoptr(LrgAuthKey) seen = NULL;
    g_autofree gchar *alice_line = lrg_auth_key_get_public_line (alice);
    LrgAuthResult result = LRG_AUTH_RESULT_UNKNOWN_KEY;
    guint i;

    /* no list yet: keys are not taken */
    g_assert_cmpint (lrg_auth_policy_check_key (policy, "game", nonce, "alice", alice_line, nonce, NULL), ==,
                     LRG_AUTH_RESULT_NOT_ALLOWED);
    lrg_auth_authorized_keys_add (list, alice, "alice");
    lrg_auth_policy_set_authorized_keys (policy, list);
    g_assert_true (lrg_auth_policy_get_authorized_keys (policy) == list);

    /* the client offers its keys in order: the spare is refused, alice's taken */
    lrg_auth_keyring_add (ring, spare);
    lrg_auth_keyring_add (ring, alice);
    for (i = 0; i < lrg_auth_keyring_get_n_keys (ring); i++)
    {
        LrgAuthKey *key = lrg_auth_keyring_get_key (ring, i);
        g_autoptr(GBytes) msg = lrg_auth_build_message ("game", nonce, "alice");
        g_autoptr(GBytes) sig = lrg_auth_key_sign (key, msg, &error);
        g_autofree gchar *line = lrg_auth_key_get_public_line (key);

        g_assert_no_error (error);
        g_clear_object (&seen);
        result = lrg_auth_policy_check_key (policy, "game", nonce, "alice", line, sig, &seen);
        g_assert_nonnull (seen);
        if (result == LRG_AUTH_RESULT_ACCEPTED)
            break;
        g_assert_cmpint (result, ==, LRG_AUTH_RESULT_UNKNOWN_KEY);
    }
    g_assert_cmpint (result, ==, LRG_AUTH_RESULT_ACCEPTED);
    g_assert_cmpuint (i, ==, 1);
    g_assert_true (lrg_auth_key_equal (seen, alice));

    /* replays, other names, other games and junk are refused */
    {
        g_autoptr(GBytes) old_msg = lrg_auth_build_message ("game", old_nonce, "alice");
        g_autoptr(GBytes) old_sig = lrg_auth_key_sign (alice, old_msg, NULL);
        g_autoptr(GBytes) bob_msg = lrg_auth_build_message ("game", nonce, "bob");
        g_autoptr(GBytes) bob_sig = lrg_auth_key_sign (alice, bob_msg, NULL);
        g_autoptr(GBytes) msg = lrg_auth_build_message ("game", nonce, "alice");
        g_autoptr(GBytes) sig = lrg_auth_key_sign (alice, msg, NULL);

        g_assert_cmpint (lrg_auth_policy_check_key (policy, "game", nonce, "alice", alice_line, old_sig, NULL), ==,
                         LRG_AUTH_RESULT_BAD_SIGNATURE);
        g_assert_cmpint (lrg_auth_policy_check_key (policy, "game", nonce, "bob", alice_line, bob_sig, NULL), ==,
                         LRG_AUTH_RESULT_WRONG_IDENTITY);
        g_assert_cmpint (lrg_auth_policy_check_key (policy, "other", nonce, "alice", alice_line, sig, NULL), ==,
                         LRG_AUTH_RESULT_BAD_SIGNATURE);
        g_assert_cmpint (lrg_auth_policy_check_key (policy, "game", nonce, "alice", "ssh-ed25519 !!", sig, NULL), ==,
                         LRG_AUTH_RESULT_MALFORMED);
        g_assert_cmpint (lrg_auth_policy_check_key (policy, "game", nonce, "alice", alice_line, NULL, NULL), ==,
                         LRG_AUTH_RESULT_MALFORMED);
        g_assert_cmpint (lrg_auth_policy_check_key (policy, "game", nonce, "alice", alice_line, sig, NULL), ==,
                         LRG_AUTH_RESULT_ACCEPTED);
    }

    /* a policy without the key method never takes one */
    lrg_auth_policy_set_methods (policy, LRG_AUTH_METHOD_ADDRESS);
    {
        g_autoptr(GBytes) msg = lrg_auth_build_message ("game", nonce, "alice");
        g_autoptr(GBytes) sig = lrg_auth_key_sign (alice, msg, NULL);

        g_assert_cmpint (lrg_auth_policy_check_key (policy, "game", nonce, "alice", alice_line, sig, NULL), ==,
                         LRG_AUTH_RESULT_NOT_ALLOWED);
    }
    lrg_auth_policy_set_authorized_keys (policy, NULL);
    g_assert_null (lrg_auth_policy_get_authorized_keys (policy));
}

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, NULL);

    g_test_add_func ("/auth/key/openssh", test_auth_key_openssh);
    g_test_add_func ("/auth/key/round-trip", test_auth_key_round_trip);
    g_test_add_func ("/auth/key/sign", test_auth_key_sign);
    g_test_add_func ("/auth/key/malformed", test_auth_key_malformed);
    g_test_add_func ("/auth/key/save", test_auth_key_save);
    g_test_add_func ("/auth/keyring", test_auth_keyring);
    g_test_add_func ("/auth/authorized-keys", test_auth_authorized_keys);
    g_test_add_func ("/auth/authorized-keys/file", test_auth_authorized_keys_file);
    g_test_add_func ("/auth/policy/methods", test_auth_policy_methods);
    g_test_add_func ("/auth/policy/addresses", test_auth_policy_addresses);
    g_test_add_func ("/auth/policy/keys", test_auth_policy_keys);
    g_test_add_func ("/auth/hardening", test_auth_hardening);

    return g_test_run ();
}
