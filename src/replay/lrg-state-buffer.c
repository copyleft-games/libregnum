/* lrg-state-buffer.c - Binary buffer for simulation state and checksums
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * Since 0.6.2 the buffer is a thin layer over the io module's
 * #LrgByteWriter (little-endian) and #LrgByteReader instead of carrying
 * its own encoder: the writer owns the bytes, and reads go through a
 * reader that views them. What the state buffer adds on top is the
 * determinism layer's contract: a read past the end yields zero and
 * latches an overrun flag (checked once with lrg_state_buffer_check()
 * instead of after every field), length-prefixed strings and blobs with a
 * NULL marker, and the FNV-1a checksum.
 *
 * A buffer created from existing bytes keeps a reference to them (no
 * copy) until the first write; rollback loads a saved state every
 * re-simulation, so this saves a copy of the whole state per rollback.
 */

#include "config.h"

#include "lrg-state-buffer.h"
#include "../io/lrg-byte-reader.h"
#include "../io/lrg-byte-writer.h"

#include <gio/gio.h>
#include <string.h>

/* 64-bit FNV-1a parameters */
#define LRG_FNV64_OFFSET_BASIS (G_GUINT64_CONSTANT (14695981039346656037))
#define LRG_FNV64_PRIME        (G_GUINT64_CONSTANT (1099511628211))

/* Length marker that stands for a NULL string */
#define LRG_STATE_NULL_STRING  (G_MAXUINT32)

struct _LrgStateBuffer
{
    GObject        parent_instance;

    LrgByteWriter *writer;    /* owned bytes, little-endian (owned) */
    GBytes        *source;    /* read-only contents until the first write */
    LrgByteReader *reader;    /* view of the contents, NULL when stale */
    gsize          position;  /* read cursor */
    gboolean       overrun;   /* a read ran past the end */
};

G_DEFINE_FINAL_TYPE (LrgStateBuffer, lrg_state_buffer, G_TYPE_OBJECT)

static void
lrg_state_buffer_finalize (GObject *object)
{
    LrgStateBuffer *self = LRG_STATE_BUFFER (object);

    g_clear_pointer (&self->reader, lrg_byte_reader_unref);
    g_clear_pointer (&self->source, g_bytes_unref);
    g_clear_pointer (&self->writer, lrg_byte_writer_unref);

    G_OBJECT_CLASS (lrg_state_buffer_parent_class)->finalize (object);
}

static void
lrg_state_buffer_class_init (LrgStateBufferClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = lrg_state_buffer_finalize;
}

static void
lrg_state_buffer_init (LrgStateBuffer *self)
{
    self->writer = lrg_byte_writer_new (LRG_BYTE_ORDER_LITTLE_ENDIAN);
    self->source = NULL;
    self->reader = NULL;
    self->position = 0;
    self->overrun = FALSE;
}

/*
 * prepare_write:
 *
 * Called before every write: the reader view is about to go stale (the
 * writer may reallocate), and borrowed source bytes become owned bytes
 * the writer can append to.
 */
static void
prepare_write (LrgStateBuffer *self)
{
    g_clear_pointer (&self->reader, lrg_byte_reader_unref);
    if (self->source != NULL)
    {
        lrg_byte_writer_write_bytes (self->writer, self->source);
        g_clear_pointer (&self->source, g_bytes_unref);
    }
}

/*
 * ensure_reader:
 *
 * Returns a reader over the current contents positioned at the cursor.
 * Over source bytes it references them; over the writer's bytes it is a
 * static view, valid until the next write (which drops it).
 */
static LrgByteReader *
ensure_reader (LrgStateBuffer *self)
{
    if (self->reader == NULL)
    {
        g_autoptr(GBytes) view = NULL;

        if (self->source != NULL)
            view = g_bytes_ref (self->source);
        else
        {
            const guint8 *data;
            gsize size;

            data = lrg_byte_writer_get_data (self->writer, &size);
            view = g_bytes_new_static (data, size);
        }
        self->reader = lrg_byte_reader_new (view, LRG_BYTE_ORDER_LITTLE_ENDIAN);
    }
    if (!lrg_byte_reader_seek (self->reader, self->position, NULL))
        self->overrun = TRUE;
    return self->reader;
}

LrgStateBuffer *
lrg_state_buffer_new (void)
{
    return g_object_new (LRG_TYPE_STATE_BUFFER, NULL);
}

LrgStateBuffer *
lrg_state_buffer_new_from_data (const guint8 *data,
                                gsize         size)
{
    LrgStateBuffer *self;

    g_return_val_if_fail (data != NULL || size == 0, NULL);

    self = lrg_state_buffer_new ();
    if (size > 0)
        self->source = g_bytes_new (data, size);
    return self;
}

LrgStateBuffer *
lrg_state_buffer_new_from_bytes (GBytes *bytes)
{
    LrgStateBuffer *self;

    g_return_val_if_fail (bytes != NULL, NULL);

    /* GBytes is immutable: a reference is as good as a copy */
    self = lrg_state_buffer_new ();
    self->source = g_bytes_ref (bytes);
    return self;
}

void
lrg_state_buffer_reset (LrgStateBuffer *self)
{
    g_return_if_fail (LRG_IS_STATE_BUFFER (self));

    g_clear_pointer (&self->reader, lrg_byte_reader_unref);
    g_clear_pointer (&self->source, g_bytes_unref);
    lrg_byte_writer_clear (self->writer);
    self->position = 0;
    self->overrun = FALSE;
}

void
lrg_state_buffer_rewind (LrgStateBuffer *self)
{
    g_return_if_fail (LRG_IS_STATE_BUFFER (self));

    self->position = 0;
    self->overrun = FALSE;
}

gsize
lrg_state_buffer_get_size (LrgStateBuffer *self)
{
    g_return_val_if_fail (LRG_IS_STATE_BUFFER (self), 0);

    if (self->source != NULL)
        return g_bytes_get_size (self->source);
    return lrg_byte_writer_get_size (self->writer);
}

gsize
lrg_state_buffer_get_position (LrgStateBuffer *self)
{
    g_return_val_if_fail (LRG_IS_STATE_BUFFER (self), 0);

    return self->position;
}

gsize
lrg_state_buffer_get_remaining (LrgStateBuffer *self)
{
    gsize size;

    g_return_val_if_fail (LRG_IS_STATE_BUFFER (self), 0);

    size = lrg_state_buffer_get_size (self);
    return size - MIN (self->position, size);
}

const guint8 *
lrg_state_buffer_get_data (LrgStateBuffer *self,
                           gsize          *size)
{
    g_return_val_if_fail (LRG_IS_STATE_BUFFER (self), NULL);

    if (self->source != NULL)
    {
        gsize length;
        const guint8 *data;

        data = g_bytes_get_data (self->source, &length);
        if (size != NULL)
            *size = length;
        return data;
    }
    return lrg_byte_writer_get_data (self->writer, size);
}

GBytes *
lrg_state_buffer_to_bytes (LrgStateBuffer *self)
{
    g_return_val_if_fail (LRG_IS_STATE_BUFFER (self), NULL);

    if (self->source != NULL)
        return g_bytes_ref (self->source);
    return lrg_byte_writer_to_bytes (self->writer);
}

guint64
lrg_state_hash_data (const guint8 *data,
                     gsize         size,
                     guint64       seed)
{
    guint64 hash;
    gsize i;

    /* FNV-1a: xor the byte in, then multiply; byte-at-a-time so the result
     * does not depend on alignment or endianness */
    hash = seed != 0 ? seed : LRG_FNV64_OFFSET_BASIS;
    for (i = 0; i < size; i++)
    {
        hash ^= data[i];
        hash *= LRG_FNV64_PRIME;
    }
    return hash;
}

guint64
lrg_state_buffer_checksum (LrgStateBuffer *self)
{
    const guint8 *data;
    gsize size;

    g_return_val_if_fail (LRG_IS_STATE_BUFFER (self), 0);

    data = lrg_state_buffer_get_data (self, &size);
    return lrg_state_hash_data (data, size, 0);
}

LrgByteReader *
lrg_state_buffer_new_reader (LrgStateBuffer *self)
{
    const guint8 *data;
    gsize size;

    g_return_val_if_fail (LRG_IS_STATE_BUFFER (self), NULL);

    if (self->source != NULL)
        return lrg_byte_reader_new (self->source, LRG_BYTE_ORDER_LITTLE_ENDIAN);
    data = lrg_byte_writer_get_data (self->writer, &size);
    return lrg_byte_reader_new_from_data (data, size, LRG_BYTE_ORDER_LITTLE_ENDIAN);
}

/* ==========================================================================
 * Writers: little-endian through the io module's byte writer
 * ========================================================================== */

void
lrg_state_buffer_write_uint8 (LrgStateBuffer *self,
                              guint8          value)
{
    g_return_if_fail (LRG_IS_STATE_BUFFER (self));

    prepare_write (self);
    lrg_byte_writer_write_u8 (self->writer, value);
}

void
lrg_state_buffer_write_boolean (LrgStateBuffer *self,
                                gboolean        value)
{
    lrg_state_buffer_write_uint8 (self, value ? 1 : 0);
}

void
lrg_state_buffer_write_uint32 (LrgStateBuffer *self,
                               guint32         value)
{
    g_return_if_fail (LRG_IS_STATE_BUFFER (self));

    prepare_write (self);
    lrg_byte_writer_write_u32 (self->writer, value);
}

void
lrg_state_buffer_write_int32 (LrgStateBuffer *self,
                              gint32          value)
{
    lrg_state_buffer_write_uint32 (self, (guint32) value);
}

void
lrg_state_buffer_write_uint64 (LrgStateBuffer *self,
                               guint64         value)
{
    g_return_if_fail (LRG_IS_STATE_BUFFER (self));

    prepare_write (self);
    lrg_byte_writer_write_u64 (self->writer, value);
}

void
lrg_state_buffer_write_int64 (LrgStateBuffer *self,
                              gint64          value)
{
    lrg_state_buffer_write_uint64 (self, (guint64) value);
}

void
lrg_state_buffer_write_float (LrgStateBuffer *self,
                              gfloat          value)
{
    g_return_if_fail (LRG_IS_STATE_BUFFER (self));

    /* The writer stores the raw IEEE-754 bit pattern */
    prepare_write (self);
    lrg_byte_writer_write_f32 (self->writer, value);
}

void
lrg_state_buffer_write_double (LrgStateBuffer *self,
                               gdouble         value)
{
    g_return_if_fail (LRG_IS_STATE_BUFFER (self));

    prepare_write (self);
    lrg_byte_writer_write_f64 (self->writer, value);
}

void
lrg_state_buffer_write_data (LrgStateBuffer *self,
                             const guint8   *data,
                             gsize           size)
{
    g_return_if_fail (LRG_IS_STATE_BUFFER (self));
    g_return_if_fail (data != NULL || size == 0);
    g_return_if_fail (size < LRG_STATE_NULL_STRING);

    prepare_write (self);
    lrg_byte_writer_write_u32 (self->writer, (guint32) size);
    lrg_byte_writer_write_data (self->writer, data, size);
}

void
lrg_state_buffer_write_string (LrgStateBuffer *self,
                               const gchar    *value)
{
    g_return_if_fail (LRG_IS_STATE_BUFFER (self));

    if (value == NULL)
    {
        prepare_write (self);
        lrg_byte_writer_write_u32 (self->writer, LRG_STATE_NULL_STRING);
        return;
    }
    lrg_state_buffer_write_data (self, (const guint8 *) value, strlen (value));
}

/* ==========================================================================
 * Readers: a read past the end yields zero and latches the overrun flag
 * ========================================================================== */

/*
 * take:
 *
 * Consumes @n_bytes through the byte reader (which bounds-checks before
 * touching memory) and advances the cursor; on a short read latches the
 * overrun flag and returns NULL.
 */
static const guint8 *
take (LrgStateBuffer *self,
      gsize           n_bytes)
{
    LrgByteReader *reader;
    const guint8 *bytes;

    if (self->overrun)
        return NULL;
    reader = ensure_reader (self);
    if (self->overrun)
        return NULL;
    if (n_bytes == 0)
        return (const guint8 *) "";
    bytes = lrg_byte_reader_read_data (reader, n_bytes, NULL);
    if (bytes == NULL)
    {
        self->overrun = TRUE;
        return NULL;
    }
    self->position = lrg_byte_reader_get_position (reader);
    return bytes;
}

static guint64
read_le (LrgStateBuffer *self,
         guint           n_bytes)
{
    const guint8 *bytes;
    guint64 value;
    guint i;

    bytes = take (self, n_bytes);
    if (bytes == NULL)
        return 0;
    value = 0;
    for (i = 0; i < n_bytes; i++)
        value |= ((guint64) bytes[i]) << (8 * i);
    return value;
}

guint8
lrg_state_buffer_read_uint8 (LrgStateBuffer *self)
{
    g_return_val_if_fail (LRG_IS_STATE_BUFFER (self), 0);

    return (guint8) read_le (self, 1);
}

gboolean
lrg_state_buffer_read_boolean (LrgStateBuffer *self)
{
    return lrg_state_buffer_read_uint8 (self) != 0;
}

guint32
lrg_state_buffer_read_uint32 (LrgStateBuffer *self)
{
    g_return_val_if_fail (LRG_IS_STATE_BUFFER (self), 0);

    return (guint32) read_le (self, 4);
}

gint32
lrg_state_buffer_read_int32 (LrgStateBuffer *self)
{
    return (gint32) lrg_state_buffer_read_uint32 (self);
}

guint64
lrg_state_buffer_read_uint64 (LrgStateBuffer *self)
{
    g_return_val_if_fail (LRG_IS_STATE_BUFFER (self), 0);

    return read_le (self, 8);
}

gint64
lrg_state_buffer_read_int64 (LrgStateBuffer *self)
{
    return (gint64) lrg_state_buffer_read_uint64 (self);
}

gfloat
lrg_state_buffer_read_float (LrgStateBuffer *self)
{
    guint32 bits;
    gfloat value;

    bits = lrg_state_buffer_read_uint32 (self);
    memcpy (&value, &bits, sizeof (value));
    return value;
}

gdouble
lrg_state_buffer_read_double (LrgStateBuffer *self)
{
    guint64 bits;
    gdouble value;

    bits = lrg_state_buffer_read_uint64 (self);
    memcpy (&value, &bits, sizeof (value));
    return value;
}

gchar *
lrg_state_buffer_read_string (LrgStateBuffer *self)
{
    const guint8 *bytes;
    guint32 length;

    g_return_val_if_fail (LRG_IS_STATE_BUFFER (self), NULL);

    length = (guint32) read_le (self, 4);
    if (self->overrun || length == LRG_STATE_NULL_STRING)
        return NULL;
    bytes = take (self, length);
    if (bytes == NULL)
        return NULL;
    return g_strndup ((const gchar *) bytes, length);
}

GBytes *
lrg_state_buffer_read_data (LrgStateBuffer *self)
{
    const guint8 *bytes;
    guint32 length;

    g_return_val_if_fail (LRG_IS_STATE_BUFFER (self), NULL);

    length = (guint32) read_le (self, 4);
    if (self->overrun || length == LRG_STATE_NULL_STRING)
        return NULL;
    bytes = take (self, length);
    if (bytes == NULL)
        return NULL;
    return g_bytes_new (bytes, length);
}

gboolean
lrg_state_buffer_check (LrgStateBuffer  *self,
                        GError         **error)
{
    g_return_val_if_fail (LRG_IS_STATE_BUFFER (self), FALSE);

    if (!self->overrun)
        return TRUE;
    g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                         "State buffer read past its end (truncated or mismatched state)");
    return FALSE;
}
