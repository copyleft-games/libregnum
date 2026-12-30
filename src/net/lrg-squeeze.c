/* lrg-squeeze.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Bytes made shorter for a message, and back again without trusting them.
 */

#include "config.h"

#include <string.h>
#include <zlib.h>

#include "lrg-squeeze-private.h"

GByteArray *
_lrg_squeeze (const guint8 *data,
              gsize         size)
{
	GByteArray *out;
	z_stream    stream;

	memset (&stream, 0, sizeof stream);
	/* no header, and memory as usual; 9 is small and fast enough for what a message holds */
	if (deflateInit2 (&stream, 9, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK)
		g_error ("There is no memory to compress a message");
	out = g_byte_array_new ();
	g_byte_array_set_size (out, (guint) deflateBound (&stream, (uLong) size));
	stream.next_in = (Bytef *) data;
	stream.avail_in = (uInt) size;
	stream.next_out = out->data;
	stream.avail_out = out->len;
	(void) deflate (&stream, Z_FINISH);
	g_byte_array_set_size (out, (guint) stream.total_out);
	(void) deflateEnd (&stream);
	return out;
}

GByteArray *
_lrg_unsqueeze (const guint8 *data,
                gsize         n,
                gsize         size)
{
	g_autoptr(GByteArray) out = g_byte_array_new ();
	z_stream              stream;
	gint                  result;

	memset (&stream, 0, sizeof stream);
	if (inflateInit2 (&stream, -15) != Z_OK)
		return NULL;
	/* one more than there should be, to notice more */
	g_byte_array_set_size (out, (guint) size + 1u);
	stream.next_in = (Bytef *) data;
	stream.avail_in = (uInt) n;
	stream.next_out = out->data;
	stream.avail_out = out->len;
	result = inflate (&stream, Z_FINISH);
	(void) inflateEnd (&stream);
	if (result != Z_STREAM_END || stream.avail_in != 0 || stream.total_out != size)
		return NULL;
	g_byte_array_set_size (out, (guint) size);
	return g_steal_pointer (&out);
}
