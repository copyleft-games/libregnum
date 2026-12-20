/* lrg-auth-key.c - Ed25519 keys in OpenSSH formats, for player authentication
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * The formats, as OpenSSH defines them (PROTOCOL.key, RFC 8709):
 *
 *   string    = uint32 length (big-endian), then the bytes
 *   key blob  = string "ssh-ed25519", string public-key (32 bytes)
 *   .pub line = "ssh-ed25519 " base64(key blob) [" " comment]
 *
 *   private file = "-----BEGIN OPENSSH PRIVATE KEY-----", base64 of
 *     "openssh-key-v1\0", string cipher ("none"), string kdf ("none"),
 *     string kdf options (""), uint32 1 (keys), string key blob,
 *     string private section;
 *   private section = uint32 check, uint32 check (equal), string
 *     "ssh-ed25519", string public key, string seed || public key
 *     (64 bytes), string comment, then 1, 2, 3 ... up to a multiple of 8,
 *   wrapped at 70 columns, then "-----END OPENSSH PRIVATE KEY-----".
 *
 * Signing, verifying, generating and randomness are OpenSSL's (EVP
 * Ed25519, RAND_bytes); nothing of OpenSSL shows in the header.  Private
 * material (the seed, decoded files, serialised sections) is wiped with
 * OPENSSL_cleanse() before it is freed.
 */

#include "config.h"

#include "lrg-auth-key.h"

#include <string.h>
#include <sys/stat.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/crypto.h>

#define KEY_TYPE         "ssh-ed25519"
#define AUTH_MAGIC       "openssh-key-v1"
#define PEM_BEGIN        "-----BEGIN OPENSSH PRIVATE KEY-----"
#define PEM_END          "-----END OPENSSH PRIVATE KEY-----"
#define MESSAGE_PREFIX   "LRG-AUTH-V1"
#define KEY_BYTES        (32)
#define MAX_FILE_BYTES   (64 * 1024)
#define MAX_COMMENT      (1024)
#define MAX_PUBLIC_LINE  (16 * 1024)

struct _LrgAuthKey
{
    GObject   parent_instance;

    guint8    pub[KEY_BYTES];
    guint8    seed[KEY_BYTES];   /* the private half; zero without one */
    gboolean  has_private;
    gchar    *comment;           /* (nullable) */
};

G_DEFINE_QUARK (lrg-auth-error-quark, lrg_auth_error)

G_DEFINE_ENUM_TYPE (LrgAuthError, lrg_auth_error,
    G_DEFINE_ENUM_VALUE (LRG_AUTH_ERROR_PARSE, "parse"),
    G_DEFINE_ENUM_VALUE (LRG_AUTH_ERROR_UNSUPPORTED, "unsupported"),
    G_DEFINE_ENUM_VALUE (LRG_AUTH_ERROR_NO_PRIVATE_KEY, "no-private-key"),
    G_DEFINE_ENUM_VALUE (LRG_AUTH_ERROR_EXISTS, "exists"),
    G_DEFINE_ENUM_VALUE (LRG_AUTH_ERROR_IO, "io"),
    G_DEFINE_ENUM_VALUE (LRG_AUTH_ERROR_CRYPTO, "crypto"))

G_DEFINE_FINAL_TYPE (LrgAuthKey, lrg_auth_key, G_TYPE_OBJECT)

static void
lrg_auth_key_finalize (GObject *object)
{
    LrgAuthKey *self = LRG_AUTH_KEY (object);

    OPENSSL_cleanse (self->seed, sizeof self->seed);
    g_free (self->comment);

    G_OBJECT_CLASS (lrg_auth_key_parent_class)->finalize (object);
}

static void
lrg_auth_key_class_init (LrgAuthKeyClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = lrg_auth_key_finalize;
}

static void
lrg_auth_key_init (LrgAuthKey *self)
{
    (void)self;
}

/* ==========================================================================
 * Helpers: the SSH wire encoding
 * ========================================================================== */

static void
put_u32 (GByteArray *out,
         guint32     v)
{
    guint8 b[4];

    b[0] = (guint8)(v >> 24);
    b[1] = (guint8)(v >> 16);
    b[2] = (guint8)(v >> 8);
    b[3] = (guint8)v;
    g_byte_array_append (out, b, 4);
}

static void
put_string (GByteArray   *out,
            const guint8 *data,
            gsize         len)
{
    put_u32 (out, (guint32)len);
    if (len > 0)
        g_byte_array_append (out, data, (guint)len);
}

/* a cursor over bytes being parsed; every read checks what is left */
typedef struct
{
    const guint8 *p;
    gsize         left;
} Reader;

static gboolean
get_u32 (Reader  *r,
         guint32 *out)
{
    if (r->left < 4)
        return FALSE;
    *out = ((guint32)r->p[0] << 24) | ((guint32)r->p[1] << 16) | ((guint32)r->p[2] << 8) | (guint32)r->p[3];
    r->p += 4;
    r->left -= 4;
    return TRUE;
}

static gboolean
get_string (Reader        *r,
            const guint8 **out,
            gsize         *out_len)
{
    guint32 len;

    if (!get_u32 (r, &len) || len > r->left)
        return FALSE;
    *out = r->p;
    *out_len = len;
    r->p += len;
    r->left -= len;
    return TRUE;
}

static gboolean
string_is (const guint8 *data,
           gsize         len,
           const gchar  *want)
{
    return len == strlen (want) && memcmp (data, want, len) == 0;
}

/* the key blob: string "ssh-ed25519", string public key */
static GByteArray *
key_blob (LrgAuthKey *self)
{
    GByteArray *blob = g_byte_array_new ();

    put_string (blob, (const guint8 *)KEY_TYPE, strlen (KEY_TYPE));
    put_string (blob, self->pub, KEY_BYTES);
    return blob;
}

/* parses a key blob into @pub; anything but Ed25519 is unsupported */
static gboolean
parse_blob (const guint8  *data,
            gsize          len,
            guint8        *pub,
            GError       **error)
{
    Reader r;
    const guint8 *type;
    const guint8 *key;
    gsize type_len;
    gsize key_len;

    r.p = data;
    r.left = len;
    if (!get_string (&r, &type, &type_len))
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "truncated key");
        return FALSE;
    }
    if (!string_is (type, type_len, KEY_TYPE))
    {
        g_set_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_UNSUPPORTED,
                     "only ssh-ed25519 keys are supported (this is %.*s)",
                     (gint)MIN (type_len, (gsize)32), (const gchar *)type);
        return FALSE;
    }
    if (!get_string (&r, &key, &key_len) || key_len != KEY_BYTES || r.left != 0)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "malformed ssh-ed25519 key");
        return FALSE;
    }
    memcpy (pub, key, KEY_BYTES);
    return TRUE;
}

/* strict base64: only the alphabet and padding (g_base64_decode skips junk) */
static guint8 *
base64_decode_strict (const gchar  *text,
                      gsize         text_len,
                      gsize        *out_len)
{
    g_autofree gchar *copy = NULL;
    gsize i;

    if (text_len == 0 || text_len % 4 != 0)
        return NULL;
    for (i = 0; i < text_len; i++)
    {
        gchar c = text[i];

        /* Fix: CWE-20 — '=' only as the final padding ("AB=C" is not base64) */
        if (!g_ascii_isalnum (c) && c != '+' && c != '/' &&
            !(c == '=' && i >= text_len - 2 && (i == text_len - 1 || text[text_len - 1] == '=')))
            return NULL;
    }
    copy = g_strndup (text, text_len);
    return g_base64_decode (copy, out_len);
}

/* a comment is one printable line; anything else is dropped */
static gchar *
clean_comment (const gchar *comment,
               gsize        len)
{
    GString *out;
    gsize i;

    if (comment == NULL || len == 0)
        return NULL;
    out = g_string_new (NULL);
    for (i = 0; i < len && out->len < MAX_COMMENT; i++)
    {
        guchar c = (guchar)comment[i];

        if (c >= 0x20 && c != 0x7f)
            g_string_append_c (out, (gchar)c);
    }
    g_strstrip (out->str);
    if (out->str[0] == '\0')
    {
        g_string_free (out, TRUE);
        return NULL;
    }
    return g_string_free (out, FALSE);
}

static EVP_PKEY *
private_pkey (LrgAuthKey *self)
{
    return EVP_PKEY_new_raw_private_key (EVP_PKEY_ED25519, NULL, self->seed, KEY_BYTES);
}

static EVP_PKEY *
public_pkey (LrgAuthKey *self)
{
    return EVP_PKEY_new_raw_public_key (EVP_PKEY_ED25519, NULL, self->pub, KEY_BYTES);
}

/* ==========================================================================
 * Making keys
 * ========================================================================== */

LrgAuthKey *
lrg_auth_key_generate (const gchar  *comment,
                       GError      **error)
{
    g_autoptr(LrgAuthKey) self = g_object_new (LRG_TYPE_AUTH_KEY, NULL);
    EVP_PKEY_CTX *ctx;
    EVP_PKEY *pkey = NULL;
    gsize seed_len = KEY_BYTES;
    gsize pub_len = KEY_BYTES;
    gboolean ok;

    ctx = EVP_PKEY_CTX_new_id (EVP_PKEY_ED25519, NULL);
    ok = ctx != NULL && EVP_PKEY_keygen_init (ctx) > 0 && EVP_PKEY_keygen (ctx, &pkey) > 0 &&
         EVP_PKEY_get_raw_private_key (pkey, self->seed, &seed_len) > 0 &&
         EVP_PKEY_get_raw_public_key (pkey, self->pub, &pub_len) > 0 &&
         seed_len == KEY_BYTES && pub_len == KEY_BYTES;
    EVP_PKEY_free (pkey);
    EVP_PKEY_CTX_free (ctx);
    if (!ok)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_CRYPTO, "could not generate an Ed25519 key");
        return NULL;
    }
    self->has_private = TRUE;
    self->comment = (comment != NULL) ? clean_comment (comment, strlen (comment)) : NULL;
    return g_steal_pointer (&self);
}

LrgAuthKey *
lrg_auth_key_new_from_public_line (const gchar  *line,
                                   GError      **error)
{
    g_autoptr(LrgAuthKey) self = NULL;
    g_autofree guint8 *blob = NULL;
    const gchar *p;
    const gchar *type_end;
    const gchar *b64;
    const gchar *b64_end;
    gsize blob_len = 0;

    g_return_val_if_fail (line != NULL, NULL);

    /* Fix: CWE-400 — a key line is ~100 bytes (plus a comment); do not copy and decode megabytes from the network */
    if (strnlen (line, MAX_PUBLIC_LINE + 1) > MAX_PUBLIC_LINE)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "the key line is too long");
        return NULL;
    }

    /* "TYPE BASE64 [comment]", fields separated by spaces or tabs */
    p = line;
    while (*p == ' ' || *p == '\t')
        p++;
    type_end = p;
    while (*type_end != '\0' && *type_end != ' ' && *type_end != '\t')
        type_end++;
    if ((gsize)(type_end - p) != strlen (KEY_TYPE) || strncmp (p, KEY_TYPE, strlen (KEY_TYPE)) != 0)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR,
                             (type_end > p) ? LRG_AUTH_ERROR_UNSUPPORTED : LRG_AUTH_ERROR_PARSE,
                             "only ssh-ed25519 public keys are supported");
        return NULL;
    }
    b64 = type_end;
    while (*b64 == ' ' || *b64 == '\t')
        b64++;
    b64_end = b64;
    while (*b64_end != '\0' && *b64_end != ' ' && *b64_end != '\t' && *b64_end != '\r' && *b64_end != '\n')
        b64_end++;
    blob = base64_decode_strict (b64, (gsize)(b64_end - b64), &blob_len);
    if (blob == NULL)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "the key is not valid base64");
        return NULL;
    }
    self = g_object_new (LRG_TYPE_AUTH_KEY, NULL);
    if (!parse_blob (blob, blob_len, self->pub, error))
        return NULL;
    while (*b64_end == ' ' || *b64_end == '\t')
        b64_end++;
    self->comment = clean_comment (b64_end, strcspn (b64_end, "\r\n"));
    return g_steal_pointer (&self);
}

LrgAuthKey *
lrg_auth_key_new_from_private_data (const gchar  *data,
                                    GError      **error)
{
    g_autoptr(LrgAuthKey) self = NULL;
    const gchar *begin;
    const gchar *end;
    GString *b64;
    guint8 *raw;
    gsize raw_len = 0;
    Reader r;
    Reader s;
    const guint8 *cipher;
    const guint8 *kdf;
    const guint8 *kdfopts;
    const guint8 *pubblob;
    const guint8 *section;
    const guint8 *type;
    const guint8 *pk;
    const guint8 *sk;
    const guint8 *comment;
    gsize cipher_len;
    gsize kdf_len;
    gsize kdfopts_len;
    gsize pubblob_len;
    gsize section_len;
    gsize type_len;
    gsize pk_len;
    gsize sk_len;
    gsize comment_len;
    guint32 nkeys;
    guint32 check1;
    guint32 check2;
    guint8 blob_pub[KEY_BYTES];
    gboolean ok = FALSE;
    gsize i;

    g_return_val_if_fail (data != NULL, NULL);

    /* the armour: everything between the two lines, whitespace dropped */
    begin = strstr (data, PEM_BEGIN);
    if (begin == NULL)
    {
        if (strstr (data, "-----BEGIN") != NULL)
            g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_UNSUPPORTED,
                                 "not an OpenSSH private key (convert it: ssh-keygen -p -o)");
        else
            g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "not a private key file");
        return NULL;
    }
    begin += strlen (PEM_BEGIN);
    end = strstr (begin, PEM_END);
    if (end == NULL)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "the private key is cut short");
        return NULL;
    }
    b64 = g_string_new (NULL);
    for (; begin < end; begin++)
    {
        if (!g_ascii_isspace (*begin))
            g_string_append_c (b64, *begin);
    }
    raw = base64_decode_strict (b64->str, b64->len, &raw_len);
    OPENSSL_cleanse (b64->str, b64->len);
    g_string_free (b64, TRUE);
    if (raw == NULL)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "the private key is not valid base64");
        return NULL;
    }

    self = g_object_new (LRG_TYPE_AUTH_KEY, NULL);
    r.p = raw;
    r.left = raw_len;
    if (raw_len < sizeof AUTH_MAGIC || memcmp (raw, AUTH_MAGIC, sizeof AUTH_MAGIC) != 0)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "not an openssh-key-v1 key");
        goto out;
    }
    r.p += sizeof AUTH_MAGIC;
    r.left -= sizeof AUTH_MAGIC;
    if (!get_string (&r, &cipher, &cipher_len) || !get_string (&r, &kdf, &kdf_len) ||
        !get_string (&r, &kdfopts, &kdfopts_len) || !get_u32 (&r, &nkeys))
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "the private key is truncated");
        goto out;
    }
    if (!string_is (cipher, cipher_len, "none") || !string_is (kdf, kdf_len, "none"))
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_UNSUPPORTED,
                             "the private key is encrypted (remove its passphrase: ssh-keygen -p)");
        goto out;
    }
    if (nkeys != 1)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_UNSUPPORTED, "a file with more than one key");
        goto out;
    }
    if (!get_string (&r, &pubblob, &pubblob_len) || !parse_blob (pubblob, pubblob_len, blob_pub, error))
    {
        if (error == NULL || *error == NULL)
            g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "the private key is truncated");
        goto out;
    }
    if (!get_string (&r, &section, &section_len) || r.left != 0 || section_len % 8 != 0)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "malformed private section");
        goto out;
    }

    /* the private section */
    s.p = section;
    s.left = section_len;
    if (!get_u32 (&s, &check1) || !get_u32 (&s, &check2) || check1 != check2 ||
        !get_string (&s, &type, &type_len) || !string_is (type, type_len, KEY_TYPE) ||
        !get_string (&s, &pk, &pk_len) || pk_len != KEY_BYTES ||
        !get_string (&s, &sk, &sk_len) || sk_len != 2 * KEY_BYTES ||
        !get_string (&s, &comment, &comment_len))
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "malformed private section");
        goto out;
    }
    /* padding 1, 2, 3 ... */
    for (i = 0; i < s.left; i++)
    {
        if (s.p[i] != (guint8)(i + 1))
        {
            g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "malformed private section padding");
            goto out;
        }
    }
    if (memcmp (pk, blob_pub, KEY_BYTES) != 0 || memcmp (sk + KEY_BYTES, pk, KEY_BYTES) != 0)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "the key's halves do not match");
        goto out;
    }
    memcpy (self->pub, pk, KEY_BYTES);
    memcpy (self->seed, sk, KEY_BYTES);
    self->has_private = TRUE;
    self->comment = clean_comment ((const gchar *)comment, comment_len);

    /* the seed must give the public key stored with it */
    {
        EVP_PKEY *pkey = private_pkey (self);
        guint8 derived[KEY_BYTES];
        gsize derived_len = KEY_BYTES;

        ok = pkey != NULL && EVP_PKEY_get_raw_public_key (pkey, derived, &derived_len) > 0 &&
             derived_len == KEY_BYTES && CRYPTO_memcmp (derived, self->pub, KEY_BYTES) == 0;
        EVP_PKEY_free (pkey);
        if (!ok)
            g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE,
                                 "the private key does not match its public key");
    }

out:
    OPENSSL_cleanse (raw, raw_len);
    g_free (raw);
    if (!ok)
        return NULL;
    return g_steal_pointer (&self);
}

LrgAuthKey *
lrg_auth_key_new_from_private_file (const gchar  *path,
                                    GError      **error)
{
    g_autoptr(GError) local = NULL;
    gchar *contents = NULL;
    gsize len = 0;
    LrgAuthKey *key;
    GStatBuf st;

    g_return_val_if_fail (path != NULL, NULL);

    /*
     * Fix: CWE-400 / CWE-67 — a FIFO or device has st_size 0 and g_file_get_contents()
     * would block on it (or read without end); only regular files are keys.
     */
    if (g_stat (path, &st) == 0 && !S_ISREG (st.st_mode))
    {
        g_set_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "%s: not a regular file", path);
        return NULL;
    }
    if (g_stat (path, &st) == 0 && st.st_size > MAX_FILE_BYTES)
    {
        g_set_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_PARSE, "%s: too large for a key", path);
        return NULL;
    }
    if (!g_file_get_contents (path, &contents, &len, &local))
    {
        g_set_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_IO, "%s: %s", path, local->message);
        return NULL;
    }
    key = lrg_auth_key_new_from_private_data (contents, &local);
    OPENSSL_cleanse (contents, len);
    g_free (contents);
    if (key == NULL)
    {
        g_set_error (error, LRG_AUTH_ERROR, local->code, "%s: %s", path, local->message);
        return NULL;
    }
    return key;
}

/* ==========================================================================
 * Writing keys
 * ========================================================================== */

gchar *
lrg_auth_key_to_private_data (LrgAuthKey  *self,
                              GError     **error)
{
    g_autoptr(GByteArray) blob = NULL;
    GByteArray *section;
    GByteArray *file;
    g_autofree gchar *b64 = NULL;
    GString *out;
    guint8 sk[2 * KEY_BYTES];
    guint32 check;
    guint8 pad;
    gsize i;

    g_return_val_if_fail (LRG_IS_AUTH_KEY (self), NULL);

    if (!self->has_private)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_NO_PRIVATE_KEY, "this is a public key");
        return NULL;
    }
    if (RAND_bytes ((guint8 *)&check, sizeof check) != 1)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_CRYPTO, "no random bytes");
        return NULL;
    }
    blob = key_blob (self);
    memcpy (sk, self->seed, KEY_BYTES);
    memcpy (sk + KEY_BYTES, self->pub, KEY_BYTES);

    section = g_byte_array_new ();
    put_u32 (section, check);
    put_u32 (section, check);
    put_string (section, (const guint8 *)KEY_TYPE, strlen (KEY_TYPE));
    put_string (section, self->pub, KEY_BYTES);
    put_string (section, sk, sizeof sk);
    put_string (section, (const guint8 *)(self->comment != NULL ? self->comment : ""),
                self->comment != NULL ? strlen (self->comment) : 0);
    for (pad = 1; section->len % 8 != 0; pad++)
        g_byte_array_append (section, &pad, 1);
    OPENSSL_cleanse (sk, sizeof sk);

    file = g_byte_array_new ();
    g_byte_array_append (file, (const guint8 *)AUTH_MAGIC, sizeof AUTH_MAGIC);
    put_string (file, (const guint8 *)"none", 4);
    put_string (file, (const guint8 *)"none", 4);
    put_string (file, NULL, 0);
    put_u32 (file, 1);
    put_string (file, blob->data, blob->len);
    put_string (file, section->data, section->len);
    OPENSSL_cleanse (section->data, section->len);
    g_byte_array_unref (section);

    b64 = g_base64_encode (file->data, file->len);
    OPENSSL_cleanse (file->data, file->len);
    g_byte_array_unref (file);

    out = g_string_new (PEM_BEGIN "\n");
    for (i = 0; b64[i] != '\0'; i += 70)
    {
        g_string_append_len (out, b64 + i, MIN ((gsize)70, strlen (b64 + i)));
        g_string_append_c (out, '\n');
        if (strlen (b64 + i) <= 70)
            break;
    }
    g_string_append (out, PEM_END "\n");
    OPENSSL_cleanse (b64, strlen (b64));
    return g_string_free (out, FALSE);
}

/* creates @path exclusively with @mode and writes @data */
static gboolean
write_new_file (const gchar  *path,
                const gchar  *data,
                gint          mode,
                GError      **error)
{
    g_autoptr(GFile) file = g_file_new_for_path (path);
    g_autoptr(GFileOutputStream) out = NULL;
    g_autoptr(GError) local = NULL;

    out = g_file_create (file, G_FILE_CREATE_PRIVATE, NULL, &local);
    if (out == NULL)
    {
        g_set_error (error, LRG_AUTH_ERROR,
                     g_error_matches (local, G_IO_ERROR, G_IO_ERROR_EXISTS) ? LRG_AUTH_ERROR_EXISTS : LRG_AUTH_ERROR_IO,
                     "%s: %s", path, local->message);
        return FALSE;
    }
    if (!g_output_stream_write_all (G_OUTPUT_STREAM (out), data, strlen (data), NULL, NULL, &local) ||
        !g_output_stream_close (G_OUTPUT_STREAM (out), NULL, &local))
    {
        g_set_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_IO, "%s: %s", path, local->message);
        g_file_delete (file, NULL, NULL);
        return FALSE;
    }
    if (g_chmod (path, mode) != 0)
    {
        g_set_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_IO, "%s: cannot set its mode", path);
        return FALSE;
    }
    return TRUE;
}

gboolean
lrg_auth_key_save (LrgAuthKey   *self,
                   const gchar  *path,
                   GError      **error)
{
    g_autofree gchar *pub_path = NULL;
    g_autofree gchar *pub_line = NULL;
    g_autofree gchar *line_nl = NULL;
    gchar *priv;
    gboolean ok;

    g_return_val_if_fail (LRG_IS_AUTH_KEY (self), FALSE);
    g_return_val_if_fail (path != NULL, FALSE);

    pub_path = g_strconcat (path, ".pub", NULL);
    if (g_file_test (path, G_FILE_TEST_EXISTS) || g_file_test (pub_path, G_FILE_TEST_EXISTS))
    {
        g_set_error (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_EXISTS, "%s already exists", path);
        return FALSE;
    }
    priv = lrg_auth_key_to_private_data (self, error);
    if (priv == NULL)
        return FALSE;
    ok = write_new_file (path, priv, 0600, error);
    OPENSSL_cleanse (priv, strlen (priv));
    g_free (priv);
    if (!ok)
        return FALSE;
    pub_line = lrg_auth_key_get_public_line (self);
    line_nl = g_strconcat (pub_line, "\n", NULL);
    return write_new_file (pub_path, line_nl, 0644, error);
}

/* ==========================================================================
 * Reading keys
 * ========================================================================== */

gchar *
lrg_auth_key_get_public_line (LrgAuthKey *self)
{
    g_autoptr(GByteArray) blob = NULL;
    g_autofree gchar *b64 = NULL;

    g_return_val_if_fail (LRG_IS_AUTH_KEY (self), NULL);

    blob = key_blob (self);
    b64 = g_base64_encode (blob->data, blob->len);
    if (self->comment != NULL)
        return g_strdup_printf (KEY_TYPE " %s %s", b64, self->comment);
    return g_strdup_printf (KEY_TYPE " %s", b64);
}

GBytes *
lrg_auth_key_get_public_bytes (LrgAuthKey *self)
{
    g_return_val_if_fail (LRG_IS_AUTH_KEY (self), NULL);
    return g_bytes_new (self->pub, KEY_BYTES);
}

gchar *
lrg_auth_key_get_fingerprint (LrgAuthKey *self)
{
    g_autoptr(GByteArray) blob = NULL;
    g_autoptr(GChecksum) sha = NULL;
    g_autofree gchar *b64 = NULL;
    guint8 digest[32];
    gsize len = sizeof digest;
    gsize n;

    g_return_val_if_fail (LRG_IS_AUTH_KEY (self), NULL);

    blob = key_blob (self);
    sha = g_checksum_new (G_CHECKSUM_SHA256);
    g_checksum_update (sha, blob->data, blob->len);
    g_checksum_get_digest (sha, digest, &len);
    b64 = g_base64_encode (digest, len);
    /* OpenSSH leaves the padding off */
    n = strlen (b64);
    while (n > 0 && b64[n - 1] == '=')
        b64[--n] = '\0';
    return g_strconcat ("SHA256:", b64, NULL);
}

const gchar *
lrg_auth_key_get_comment (LrgAuthKey *self)
{
    g_return_val_if_fail (LRG_IS_AUTH_KEY (self), NULL);
    return self->comment;
}

void
lrg_auth_key_set_comment (LrgAuthKey  *self,
                          const gchar *comment)
{
    g_return_if_fail (LRG_IS_AUTH_KEY (self));
    g_free (self->comment);
    self->comment = (comment != NULL) ? clean_comment (comment, strlen (comment)) : NULL;
}

gboolean
lrg_auth_key_has_private (LrgAuthKey *self)
{
    g_return_val_if_fail (LRG_IS_AUTH_KEY (self), FALSE);
    return self->has_private;
}

gboolean
lrg_auth_key_equal (LrgAuthKey *self,
                    LrgAuthKey *other)
{
    g_return_val_if_fail (LRG_IS_AUTH_KEY (self), FALSE);
    g_return_val_if_fail (LRG_IS_AUTH_KEY (other), FALSE);
    return memcmp (self->pub, other->pub, KEY_BYTES) == 0;
}

/* ==========================================================================
 * Signatures and challenges
 * ========================================================================== */

GBytes *
lrg_auth_key_sign (LrgAuthKey  *self,
                   GBytes      *message,
                   GError     **error)
{
    EVP_PKEY *pkey;
    EVP_MD_CTX *ctx;
    guint8 sig[LRG_AUTH_SIGNATURE_SIZE];
    gsize sig_len = sizeof sig;
    gsize len = 0;
    const guint8 *data;
    gboolean ok;

    g_return_val_if_fail (LRG_IS_AUTH_KEY (self), NULL);
    g_return_val_if_fail (message != NULL, NULL);

    if (!self->has_private)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_NO_PRIVATE_KEY, "this is a public key");
        return NULL;
    }
    data = g_bytes_get_data (message, &len);
    pkey = private_pkey (self);
    ctx = EVP_MD_CTX_new ();
    ok = pkey != NULL && ctx != NULL && EVP_DigestSignInit (ctx, NULL, NULL, NULL, pkey) > 0 &&
         EVP_DigestSign (ctx, sig, &sig_len, data, len) > 0 && sig_len == LRG_AUTH_SIGNATURE_SIZE;
    EVP_MD_CTX_free (ctx);
    EVP_PKEY_free (pkey);
    if (!ok)
    {
        g_set_error_literal (error, LRG_AUTH_ERROR, LRG_AUTH_ERROR_CRYPTO, "signing failed");
        return NULL;
    }
    return g_bytes_new (sig, sig_len);
}

gboolean
lrg_auth_key_verify (LrgAuthKey *self,
                     GBytes     *message,
                     GBytes     *signature)
{
    EVP_PKEY *pkey;
    EVP_MD_CTX *ctx;
    const guint8 *data;
    const guint8 *sig;
    gsize len = 0;
    gsize sig_len = 0;
    gboolean ok;

    g_return_val_if_fail (LRG_IS_AUTH_KEY (self), FALSE);
    g_return_val_if_fail (message != NULL, FALSE);

    if (signature == NULL)
        return FALSE;
    sig = g_bytes_get_data (signature, &sig_len);
    if (sig_len != LRG_AUTH_SIGNATURE_SIZE)
        return FALSE;
    data = g_bytes_get_data (message, &len);
    pkey = public_pkey (self);
    ctx = EVP_MD_CTX_new ();
    ok = pkey != NULL && ctx != NULL && EVP_DigestVerifyInit (ctx, NULL, NULL, NULL, pkey) > 0 &&
         EVP_DigestVerify (ctx, sig, sig_len, data, len) == 1;
    EVP_MD_CTX_free (ctx);
    EVP_PKEY_free (pkey);
    return ok;
}

GBytes *
lrg_auth_new_nonce (void)
{
    guint8 nonce[LRG_AUTH_NONCE_SIZE];

    /* RAND_bytes only fails when the system has no entropy at all */
    if (RAND_bytes (nonce, sizeof nonce) != 1)
        g_error ("lrg_auth_new_nonce: the system has no random source");
    return g_bytes_new (nonce, sizeof nonce);
}

GBytes *
lrg_auth_build_message (const gchar *context,
                        GBytes      *nonce,
                        const gchar *identity)
{
    GByteArray *out;
    const guint8 *n;
    gsize n_len = 0;

    g_return_val_if_fail (context != NULL, NULL);
    g_return_val_if_fail (nonce != NULL, NULL);

    n = g_bytes_get_data (nonce, &n_len);
    out = g_byte_array_new ();
    g_byte_array_append (out, (const guint8 *)MESSAGE_PREFIX, sizeof MESSAGE_PREFIX);
    put_string (out, (const guint8 *)context, strlen (context));
    put_string (out, n, n_len);
    put_string (out, (const guint8 *)(identity != NULL ? identity : ""), identity != NULL ? strlen (identity) : 0);
    return g_byte_array_free_to_bytes (out);
}
