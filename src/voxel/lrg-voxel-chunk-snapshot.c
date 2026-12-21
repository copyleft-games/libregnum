/* lrg-voxel-chunk-snapshot.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A chunk's content as a compact block (see the private header).
 *
 * The block, little-endian:
 *
 *   u8   format      1
 *   u8   modes       bits 0-1: how the ids are stored
 *                      0 uniform (one palette entry, nothing follows)
 *                      1 rows    the chunk row by row (32 cells along
 *                                x): a row is runs of (length byte,
 *                                palette index varint) that cover it,
 *                                followed by a varint, the number of
 *                                consecutive rows that are this row
 *                      2 packed  indices of the fewest bits that hold
 *                                the palette, lowest bit first
 *                    bits 2-3: how the density is stored
 *                      0 none    (the chunk has no channel)
 *                      1 derived (it has one and every cell is what the
 *                                 ids give: 255 solid, 0 air)
 *                      2 runs    (length varint, value byte)
 *                      3 raw     (32768 bytes)
 *                    bits 4-5: how the block states are stored
 *                      0 none    (every state is 0: nothing follows
 *                                 the density)
 *                      1 uniform, 2 rows, 3 packed: as the ids' modes
 *                                 0, 1, 2, over the state palette
 *                    bits 6-7: 0
 *   u16  palette length (1 .. 32768)
 *   u16  palette ids, in order of first use
 *   ...  the ids, then the density
 *   then, when the states are stored:
 *   u16  state palette length (1 .. 32768)
 *   u16  state palette values, in order of first use
 *   ...  the states, in the form bits 4-5 name
 *
 * The state part comes last and only when some state is not 0, so a
 * block without states is byte for byte what 0.18 wrote, and a 0.18
 * reader refuses (bits 4-5 set) a block it would read wrong. A state is
 * never stored on air.
 *
 * Cells are in lrg_voxel_chunk_index() order (x fastest, then y, then z),
 * so rows follow each other upwards. What people build repeats upwards
 * (walls, pillars, the inside of a slab of ground): a row is mostly the
 * row under it, and a chunk of a fortress is a few dozen distinct rows
 * with their counts, where plain runs over the cells spend two bytes on
 * every pillar in every row (measured on the test's fortress: 4.7 KiB a
 * chunk as cell runs, see tests/test-voxel-snapshot.c for what rows
 * give). A crater only costs the rows it cuts. A varint is LEB128 (7
 * bits a byte, low bits first), at most 3 bytes: lengths go up to 32768.
 * The writer takes rows when they are no longer than the packed form
 * (and runs or raw likewise for the density), so a chunk of noise costs
 * what bit-packing costs and no more.
 */

#include "config.h"

#include <string.h>

#include "lrg-voxel-chunk-snapshot-private.h"
#include "lrg-voxel-private.h"

#define CONTENT_FORMAT   (1u)

#define IDS_UNIFORM      (0u)
#define IDS_ROWS         (1u)
#define ROW_CELLS        (LRG_VOXEL_CHUNK_SIZE)
#define ROW_COUNT        (LRG_VOXEL_CHUNK_VOLUME / LRG_VOXEL_CHUNK_SIZE)
#define IDS_PACKED       (2u)

#define DENSITY_NONE     (0u)
#define DENSITY_DERIVED  (1u)
#define DENSITY_RUNS     (2u)
#define DENSITY_RAW      (3u)

/* ==========================================================================
 * Reading a chunk
 * ========================================================================== */

/* derived_density:
 * What a chunk without a density channel reports for a cell. */
static guint8
derived_density (guint16 id)
{
	return (id != LRG_VOXEL_AIR) ? 255 : 0;
}

void
lrg_voxel_chunk_content_read (LrgVoxelChunk        *chunk,
                              LrgVoxelChunkContent *out)
{
	const guint8 *density;
	guint         i;

	if (chunk == NULL)
	{
		memset (out, 0, sizeof (*out));
		return;
	}
	lrg_voxel_chunk_copy_ids (chunk, out->ids);
	lrg_voxel_chunk_copy_states (chunk, out->states);
	density = lrg_voxel_chunk_peek_density_data (chunk);
	out->has_density = density != NULL;
	if (density != NULL)
		memcpy (out->density, density, LRG_VOXEL_CHUNK_VOLUME);
	else
	{
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
			out->density[i] = derived_density (out->ids[i]);
	}
}

/* ==========================================================================
 * Writing
 * ========================================================================== */

/* varint_size:
 * Bytes put_varint() writes for @v (at most 32768 here). */
static guint
varint_size (guint v)
{
	return v < 128u ? 1u : (v < 16384u ? 2u : 3u);
}

static void
put_varint (GByteArray *out,
            guint       v)
{
	while (v >= 128u)
	{
		lrg_voxel_put_u8 (out, (guint8) ((v & 127u) | 128u));
		v >>= 7;
	}
	lrg_voxel_put_u8 (out, (guint8) v);
}

/* put_rows:
 * The "rows" form of a chunk's palette indices (see the file comment):
 * each distinct row once, as runs, with the number of rows in a row
 * that equal it. Returns the bytes it takes; with a %NULL @out nothing
 * is written (the writer asks first, to compare with the packed
 * form). */
static gsize
put_rows (GByteArray    *out,
          const guint16 *indices)
{
	gsize bytes = 0;
	guint row = 0;

	while (row < ROW_COUNT)
	{
		const guint16 *cells = indices + (gsize) row * ROW_CELLS;
		guint          same = 1;
		guint          i;

		while (row + same < ROW_COUNT &&
		       memcmp (cells, cells + (gsize) same * ROW_CELLS, sizeof (guint16) * ROW_CELLS) == 0)
			same++;
		for (i = 0; i < ROW_CELLS;)
		{
			guint start = i;

			while (i < ROW_CELLS && cells[i] == cells[start])
				i++;
			bytes += 1 + varint_size (cells[start]);
			if (out != NULL)
			{
				lrg_voxel_put_u8 (out, (guint8) (i - start));
				put_varint (out, cells[start]);
			}
		}
		bytes += varint_size (same);
		if (out != NULL)
			put_varint (out, same);
		row += same;
	}
	return bytes;
}

/* index_bits:
 * The fewest bits that hold the indices 0 .. @count - 1 (1 .. 15 for a
 * palette of 2 .. 32768 entries). */
static guint
index_bits (guint count)
{
	guint bits = 1;

	while (bits < 16 && (1u << bits) < count)
		bits++;
	return bits;
}

/* Values:
 * One dense array (ids or states) planned for writing: its palette in
 * order of first use, each cell's index in it, and the form chosen. */
typedef struct
{
	guint16 *palette;
	guint16 *indices;
	guint    palette_len;
	guint    bits;
	guint    mode;      /* IDS_UNIFORM, IDS_ROWS or IDS_PACKED */
} Values;

/* values_plan:
 * Builds @v for @values: one entry is uniform, else the shorter of rows
 * and packed. */
static void
values_plan (Values        *v,
             const guint16 *values)
{
	g_autofree guint16 *slot = g_new0 (guint16, LRG_VOXEL_MAX_ID + 1);   /* value -> palette index + 1 */
	gsize               run_bytes;
	gsize               packed_bytes;
	guint               i;

	v->palette = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	v->indices = g_new (guint16, LRG_VOXEL_CHUNK_VOLUME);
	v->palette_len = 0;
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
	{
		guint16 value = values[i];

		if (slot[value] == 0)
		{
			v->palette[v->palette_len] = value;
			v->palette_len++;
			slot[value] = (guint16) v->palette_len;
		}
		v->indices[i] = (guint16) (slot[value] - 1);
	}
	v->bits = index_bits (v->palette_len);
	packed_bytes = (gsize) LRG_VOXEL_CHUNK_VOLUME / 8 * v->bits;
	run_bytes = put_rows (NULL, v->indices);
	if (v->palette_len == 1)
		v->mode = IDS_UNIFORM;
	else
		v->mode = (run_bytes <= packed_bytes) ? IDS_ROWS : IDS_PACKED;
}

/* values_clear:
 * Frees what values_plan() allocated. */
static void
values_clear (Values *v)
{
	g_clear_pointer (&v->palette, g_free);
	g_clear_pointer (&v->indices, g_free);
}

/* values_put_palette:
 * The palette length and entries. */
static void
values_put_palette (GByteArray   *out,
                    const Values *v)
{
	guint i;

	lrg_voxel_put_u16 (out, (guint16) v->palette_len);
	for (i = 0; i < v->palette_len; i++)
		lrg_voxel_put_u16 (out, v->palette[i]);
}

/* values_put_cells:
 * The cells, in the form values_plan() chose. */
static void
values_put_cells (GByteArray   *out,
                  const Values *v)
{
	guint i;

	if (v->mode == IDS_ROWS)
		put_rows (out, v->indices);
	else if (v->mode == IDS_PACKED)
	{
		/* a stream of @bits-wide fields, the lowest bit first; 32768
		 * fields of any width end on a byte */
		guint64 acc = 0;
		guint   have = 0;

		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		{
			acc |= (guint64) v->indices[i] << have;
			have += v->bits;
			while (have >= 8)
			{
				lrg_voxel_put_u8 (out, (guint8) (acc & 0xff));
				acc >>= 8;
				have -= 8;
			}
		}
	}
}

GBytes *
lrg_voxel_chunk_content_encode (const LrgVoxelChunkContent *content)
{
	GByteArray *out = g_byte_array_new ();
	Values      ids;
	Values      states;
	gboolean    any_state = FALSE;
	guint       state_mode = 0;
	guint       density_mode = DENSITY_NONE;
	guint       i;

	/* ids: one entry is uniform; else the shorter of runs and packed */
	values_plan (&ids, content->ids);

	/* states: stored only when one is not 0 (the content decides, not a
	 * flag, so equal contents keep giving equal bytes) */
	memset (&states, 0, sizeof (states));
	for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME && !any_state; i++)
		any_state = content->states[i] != 0;
	if (any_state)
	{
		values_plan (&states, content->states);
		state_mode = states.mode + 1;
	}

	/* density: nothing without a channel, nothing when it repeats the
	 * ids, else the shorter of runs and raw */
	if (content->has_density)
	{
		gsize density_run_bytes = 0;

		density_mode = DENSITY_DERIVED;
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		{
			if (content->density[i] != derived_density (content->ids[i]))
			{
				density_mode = DENSITY_RUNS;
				break;
			}
		}
		if (density_mode == DENSITY_RUNS)
		{
			for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME;)
			{
				guint start = i;

				while (i < LRG_VOXEL_CHUNK_VOLUME && content->density[i] == content->density[start])
					i++;
				density_run_bytes += varint_size (i - start) + 1;
			}
			if (density_run_bytes > LRG_VOXEL_CHUNK_VOLUME)
				density_mode = DENSITY_RAW;
		}
	}

	lrg_voxel_put_u8 (out, CONTENT_FORMAT);
	lrg_voxel_put_u8 (out, (guint8) (ids.mode | (density_mode << 2) | (state_mode << 4)));
	values_put_palette (out, &ids);
	values_put_cells (out, &ids);

	if (density_mode == DENSITY_RUNS)
	{
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME;)
		{
			guint start = i;

			while (i < LRG_VOXEL_CHUNK_VOLUME && content->density[i] == content->density[start])
				i++;
			put_varint (out, i - start);
			lrg_voxel_put_u8 (out, content->density[start]);
		}
	}
	else if (density_mode == DENSITY_RAW)
		g_byte_array_append (out, content->density, LRG_VOXEL_CHUNK_VOLUME);

	if (any_state)
	{
		values_put_palette (out, &states);
		values_put_cells (out, &states);
	}

	values_clear (&ids);
	values_clear (&states);
	return g_byte_array_free_to_bytes (out);
}

/* ==========================================================================
 * Reading untrusted bytes
 * ========================================================================== */

typedef struct
{
	const guint8 *data;
	gsize         size;
	gsize         at;
	gboolean      bad;
} Reader;

static guint
get_u8 (Reader *r)
{
	if (r->bad || r->at >= r->size)
	{
		r->bad = TRUE;
		return 0;
	}
	return r->data[r->at++];
}

static guint
get_u16 (Reader *r)
{
	guint lo = get_u8 (r);
	guint hi = get_u8 (r);

	return lo | (hi << 8);
}

/* get_varint:
 * At most 3 bytes, and the shortest form only (a value has one
 * spelling). */
static guint
get_varint (Reader *r)
{
	guint v = 0;
	guint shift = 0;
	guint n;

	for (n = 0; n < 3; n++)
	{
		guint b = get_u8 (r);

		v |= (b & 127u) << shift;
		if ((b & 128u) == 0)
		{
			if (n > 0 && b == 0)
				r->bad = TRUE;
			return v;
		}
		shift += 7;
	}
	r->bad = TRUE;
	return 0;
}

/* get_values:
 * Reads a palette (values below @bound, each once) and the cells in
 * @mode (IDS_UNIFORM, IDS_ROWS or IDS_PACKED; one palette entry and
 * IDS_UNIFORM go together) into @out. %FALSE on anything malformed. */
static gboolean
get_values (Reader  *r,
            guint    mode,
            guint    bound,
            guint16 *out)
{
	g_autofree guint16 *palette = NULL;
	g_autofree guint8  *seen = NULL;
	guint               palette_len;
	guint               i;

	palette_len = get_u16 (r);
	if (r->bad || palette_len == 0 || palette_len > LRG_VOXEL_CHUNK_VOLUME ||
	    (gsize) palette_len * 2 > r->size - r->at)
		return FALSE;
	/* one entry and "uniform" go together, in both directions */
	if ((palette_len == 1) != (mode == IDS_UNIFORM))
		return FALSE;

	/* the palette: values below the bound, each once */
	palette = g_new (guint16, palette_len);
	seen = g_new0 (guint8, (LRG_VOXEL_MAX_ID + 1) / 8);
	for (i = 0; i < palette_len; i++)
	{
		guint value = get_u16 (r);

		if (r->bad || value >= bound || (seen[value >> 3] & (1u << (value & 7u))) != 0)
			return FALSE;
		seen[value >> 3] |= (guint8) (1u << (value & 7u));
		palette[i] = (guint16) value;
	}

	if (mode == IDS_UNIFORM)
	{
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
			out[i] = palette[0];
	}
	else if (mode == IDS_ROWS)
	{
		guint row = 0;

		while (row < ROW_COUNT)
		{
			guint16 *cells = out + (gsize) row * ROW_CELLS;
			guint    at = 0;
			guint    same;
			guint    k;

			/* one row: runs that cover its 32 cells exactly */
			while (at < ROW_CELLS)
			{
				guint run = get_u8 (r);
				guint index = get_varint (r);

				if (r->bad || run == 0 || run > ROW_CELLS - at || index >= palette_len)
					return FALSE;
				for (k = 0; k < run; k++)
					cells[at + k] = palette[index];
				at += run;
			}
			/* ... and how many rows it stands for */
			same = get_varint (r);
			if (r->bad || same == 0 || same > ROW_COUNT - row)
				return FALSE;
			for (k = 1; k < same; k++)
				memcpy (cells + (gsize) k * ROW_CELLS, cells, sizeof (guint16) * ROW_CELLS);
			row += same;
		}
	}
	else
	{
		guint   bits = index_bits (palette_len);
		gsize   need = (gsize) LRG_VOXEL_CHUNK_VOLUME / 8 * bits;
		guint64 acc = 0;
		guint   have = 0;

		if (need > r->size - r->at)
			return FALSE;
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		{
			guint index;

			while (have < bits)
			{
				acc |= (guint64) r->data[r->at++] << have;
				have += 8;
			}
			index = (guint) (acc & ((1u << bits) - 1u));
			acc >>= bits;
			have -= bits;
			if (index >= palette_len)
				return FALSE;
			out[i] = palette[index];
		}
	}
	return !r->bad;
}

gboolean
lrg_voxel_chunk_content_decode (const guint8         *data,
                                gsize                 size,
                                guint                 block_count,
                                LrgVoxelChunkContent *out)
{
	Reader r;
	guint  format;
	guint  modes;
	guint  ids_mode;
	guint  density_mode;
	guint  state_mode;
	guint  i;

	if (data == NULL || size < 6 || size > LRG_VOXEL_CHUNK_CONTENT_MAX_BYTES)
		return FALSE;
	r.data = data;
	r.size = size;
	r.at = 0;
	r.bad = FALSE;

	format = get_u8 (&r);
	modes = get_u8 (&r);
	ids_mode = modes & 3u;
	density_mode = (modes >> 2) & 3u;
	state_mode = (modes >> 4) & 3u;
	if (format != CONTENT_FORMAT || (modes >> 6) != 0 || ids_mode > IDS_PACKED)
		return FALSE;

	/* the ids: blocks the registry knows */
	if (!get_values (&r, ids_mode, block_count, out->ids))
		return FALSE;

	out->has_density = density_mode != DENSITY_NONE;
	if (density_mode == DENSITY_NONE || density_mode == DENSITY_DERIVED)
	{
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
			out->density[i] = derived_density (out->ids[i]);
	}
	else if (density_mode == DENSITY_RUNS)
	{
		guint at = 0;

		while (at < LRG_VOXEL_CHUNK_VOLUME)
		{
			guint run = get_varint (&r);
			guint value = get_u8 (&r);

			if (r.bad || run == 0 || run > LRG_VOXEL_CHUNK_VOLUME - at)
				return FALSE;
			memset (out->density + at, (gint) value, run);
			at += run;
		}
	}
	else
	{
		if ((gsize) LRG_VOXEL_CHUNK_VOLUME > size - r.at)
			return FALSE;
		memcpy (out->density, r.data + r.at, LRG_VOXEL_CHUNK_VOLUME);
		r.at += LRG_VOXEL_CHUNK_VOLUME;
	}

	/* the states: any value, never on air, and stored only when one is
	 * not 0 (one spelling per content) */
	if (state_mode == 0)
		memset (out->states, 0, sizeof (out->states));
	else
	{
		gboolean any = FALSE;

		if (!get_values (&r, state_mode - 1, LRG_VOXEL_MAX_ID + 1, out->states))
			return FALSE;
		for (i = 0; i < LRG_VOXEL_CHUNK_VOLUME; i++)
		{
			if (out->states[i] == 0)
				continue;
			if (out->ids[i] == LRG_VOXEL_AIR)
				return FALSE;
			any = TRUE;
		}
		if (!any)
			return FALSE;
	}
	/* nothing may follow */
	return !r.bad && r.at == size;
}

/* ==========================================================================
 * Putting content into a world
 * ========================================================================== */

guint
lrg_voxel_chunk_content_apply (LrgVoxelWorld              *world,
                               gint                        cx,
                               gint                        cy,
                               gint                        cz,
                               const LrgVoxelChunkContent *want)
{
	g_autofree LrgVoxelChunkContent *have = g_new (LrgVoxelChunkContent, 1);
	LrgVoxelChunk                   *chunk = lrg_voxel_world_get_chunk (world, cx, cy, cz);
	gint                             bx = cx * LRG_VOXEL_CHUNK_SIZE;
	gint                             by = cy * LRG_VOXEL_CHUNK_SIZE;
	gint                             bz = cz * LRG_VOXEL_CHUNK_SIZE;
	guint                            changed = 0;
	guint                            x;
	guint                            y;
	guint                            z;
	guint                            i;

	lrg_voxel_chunk_content_read (chunk, have);

	/* the ids and states that differ, as edits (a missing chunk is
	 * created by the first solid voxel); an id write carries its state */
	i = 0;
	for (z = 0; z < LRG_VOXEL_CHUNK_SIZE; z++)
		for (y = 0; y < LRG_VOXEL_CHUNK_SIZE; y++)
			for (x = 0; x < LRG_VOXEL_CHUNK_SIZE; x++, i++)
			{
				if (have->ids[i] == want->ids[i] && have->states[i] == want->states[i])
					continue;
				/* 0.32: air over a waterlogged block would leave its fluid
				 * behind; the content says air, so the fluid goes first
				 * (these blocks do not carry waterlogged fluids) */
				if (want->ids[i] == LRG_VOXEL_AIR)
					lrg_voxel_world_set_fluid (world, bx + (gint) x, by + (gint) y, bz + (gint) z,
					                           LRG_VOXEL_AIR, 0);
				lrg_voxel_world_set_voxel_full (world, bx + (gint) x, by + (gint) y, bz + (gint) z,
				                                want->ids[i], want->states[i]);
				changed++;
			}

	/* the densities that differ. Setting an id does not touch a density
	 * channel, and without a channel the density follows the id: read
	 * each cell again through the chunk as it is now */
	chunk = lrg_voxel_world_get_chunk (world, cx, cy, cz);
	i = 0;
	for (z = 0; z < LRG_VOXEL_CHUNK_SIZE; z++)
		for (y = 0; y < LRG_VOXEL_CHUNK_SIZE; y++)
			for (x = 0; x < LRG_VOXEL_CHUNK_SIZE; x++, i++)
			{
				guint8 now = (chunk != NULL) ? lrg_voxel_chunk_get_density (chunk, x, y, z) : 0;

				if (now == want->density[i])
					continue;
				lrg_voxel_world_set_density (world, bx + (gint) x, by + (gint) y, bz + (gint) z, want->density[i]);
				changed++;
				if (chunk == NULL)
					chunk = lrg_voxel_world_get_chunk (world, cx, cy, cz);
			}

	/* the channel itself: there or not as in @want, so the chunk's
	 * checksum (which covers a channel when there is one) agrees too.
	 * Every cell already holds the wanted value, so neither creating the
	 * channel (it starts from the ids) nor dropping it changes a
	 * density; setting a cell to what it holds allocates the channel
	 * and reports nothing */
	chunk = lrg_voxel_world_get_chunk (world, cx, cy, cz);
	if (want->has_density && chunk != NULL && !lrg_voxel_chunk_has_density (chunk))
		lrg_voxel_world_set_density (world, bx, by, bz, lrg_voxel_chunk_get_density (chunk, 0, 0, 0));
	else if (!want->has_density && chunk != NULL && lrg_voxel_chunk_has_density (chunk))
		lrg_voxel_chunk_drop_density (chunk);
	return changed;
}
