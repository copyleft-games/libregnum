/* lrg-ground-net.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One ground on several machines.
 *
 * Wheels are not sent as events: what a wheel does to soil hangs on its place to the last bit
 * in each substep and on the ground as it was, so after a few metres two machines would have
 * two ruts, and the exact numbers take more bytes than the rut itself.  What is sent is what
 * came of it: a row of 32 columns of a tile, rounded, when it has been quiet for a moment.
 *
 * A row has a version that counts up when its rounded columns are others.  The host knows which
 * version each viewer has, from the pages that the viewer says have arrived.
 */

#include "../config.h"

#include "lrg-ground-net.h"
#include "lrg-ground-core-private.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../net/lrg-squeeze-private.h"

#define VERSION      (1u)
#define PAGE         'P'
#define REPLY        'A'
#define HEAD         (4u)

#define SETTLED      (15u)       /* updates without a change until a row is sent */
#define CHURNS       (60u)       /* but after that many of steady change it is sent anyway */
#define AGAIN        (20u)       /* updates until a page that was not heard of counts as lost */
#define QUIET        (60u)       /* updates that a tile is as it was before it is compared */
#define COMPARE      (10u)       /* updates from one comparison to the next */
#define REPAIR       (300u)      /* updates from one repair of a tile to the next */
#define KEPT_PAGES   (64u)
#define MOST_ROWS    (1024u)     /* of a page */
#define MOST_TILES   (255u)
#define MOST_WRONG   (8u)
#define MOST_BLASTS  (8u)
#define BLAST_FRESH  (120u)      /* updates; who comes later sees the crater */
#define UNKNOWN      (G_MAXUINT32)

/* rounding */
#define THICK_STEPS  (1000.0)    /* a metre */
#define DENSE_STEPS  (100.0)     /* of the density by nature */
#define BORNE_LEAST  (100.0)     /* Pa of step 1 */
#define BORNE_STEPS  (8.0)       /* a doubling */

/* A layer as it is sent */
typedef struct
{
	guint16 thickness;
	guint8  soil;
	guint8  density;
	guint8  borne;
	guint8  spare;
} Coded;

typedef struct
{
	guint32 touched;
	guint8  n[TILE];
	Coded   layers[TILE][LAYERS];
} CodedRow;

/* What the host knows of a tile; it stays when the tile goes */
typedef struct
{
	gint    x;
	gint    z;
	guint   revision;
	guint32 versions[TILE];          /* 0: as by nature */
	guint32 sums[TILE];
	guint32 changed[TILE];           /* the update of the last change */
	guint32 since[TILE];             /* and of the first one after it was quiet */
	guint32 last;                    /* the update of the last change of any */
} Track;

/* What a viewer has of it */
typedef struct
{
	gint    x;
	gint    z;
	guint32 known[TILE];
	guint32 said[TILE];
	guint32 said_at[TILE];           /* update, 0: never */
	guint32 compared;
	guint32 repaired;
} View;

typedef struct
{
	gint    x;
	gint    z;
	guint32 version;
	guint8  row;
} Said;

typedef struct
{
	guint32 number;                  /* 0: none */
	GArray *said;
	guint32 blast;                   /* the last one that it told of */
} Page;

typedef struct
{
	guint   id;
	GPtrArray *views;                /* View, by z, x */
	Page    pages[KEPT_PAGES];
	guint32 number;
	guint32 blast;                   /* the last one that has arrived */
	guint32 compared;                /* update */
	gdouble ratio;                   /* bytes of a page for each that was put in */
} Viewer;

typedef struct
{
	guint32 number;
	guint32 at_update;
	gdouble at[3];
	gdouble charge;
} Blast;

/* What a guest knows of a tile: which page its rows are of */
typedef struct
{
	gint    x;
	gint    z;
	guint32 pages[TILE];
} Got;

struct _LrgGroundNet
{
	GObject    parent_instance;
	LrgGround *ground;
	gboolean   host;

	guint32    update;
	GPtrArray *tracks;               /* Track, by z, x */
	GPtrArray *viewers;
	GArray    *blasts;
	guint32    n_blasts;

	GPtrArray *got;                  /* Got, by z, x */
	guint32    newest;
	guint32    before;
	guint32    blast;
	gboolean   answers;              /* something came since the last reply */
	GArray    *wrong;                /* gint x, z: not as the host says */

	guint64    n_pages;
	guint64    n_rows;
	guint64    n_repairs;
};

enum
{
	SIGNAL_BLAST,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (LrgGroundNet, lrg_ground_net, G_TYPE_OBJECT)

/* ------------------------------------------------------------------- lists ---- */

typedef struct
{
	gint x;
	gint z;
} Place;

G_STATIC_ASSERT (G_STRUCT_OFFSET (Track, x) == 0 && G_STRUCT_OFFSET (Track, z) == G_STRUCT_OFFSET (Place, z));
G_STATIC_ASSERT (G_STRUCT_OFFSET (View, x) == 0 && G_STRUCT_OFFSET (View, z) == G_STRUCT_OFFSET (Place, z));
G_STATIC_ASSERT (G_STRUCT_OFFSET (Got, x) == 0 && G_STRUCT_OFFSET (Got, z) == G_STRUCT_OFFSET (Place, z));

/* One of a list in order of z, x; when there is none it is made, of @size bytes, or NULL. */
static gpointer
find (GPtrArray *list,
      gint       x,
      gint       z,
      gsize      size)
{
	guint  low = 0, high = list->len;
	Place *place;

	while (low < high)
	{
		const guint  middle = (low + high) / 2u;
		const Place *is = (const Place *) g_ptr_array_index (list, middle);

		if (is->z < z || (is->z == z && is->x < x))
			low = middle + 1u;
		else
			high = middle;
	}
	if (low < list->len)
	{
		place = (Place *) g_ptr_array_index (list, low);
		if (place->x == x && place->z == z)
			return place;
	}
	if (size == 0)
		return NULL;
	place = (Place *) g_malloc0 (size);
	place->x = x;
	place->z = z;
	g_ptr_array_insert (list, (gint) low, place);
	return place;
}

static void
viewer_free (gpointer data)
{
	Viewer *self = (Viewer *) data;
	guint   i;

	g_ptr_array_unref (self->views);
	for (i = 0; i < KEPT_PAGES; i++)
		g_clear_pointer (&self->pages[i].said, g_array_unref);
	g_free (self);
}

static Viewer *
find_viewer (LrgGroundNet *self,
             guint         id,
             gboolean      make)
{
	Viewer *viewer;
	guint   i;

	for (i = 0; i < self->viewers->len; i++)
	{
		viewer = (Viewer *) g_ptr_array_index (self->viewers, i);
		if (viewer->id == id)
			return viewer;
	}
	if (!make)
		return NULL;
	viewer = g_new0 (Viewer, 1);
	viewer->id = id;
	viewer->views = g_ptr_array_new_with_free_func (g_free);
	viewer->ratio = 0.5;
	g_ptr_array_add (self->viewers, viewer);
	return viewer;
}

/* ---------------------------------------------------------------- rounding ---- */

/* A row as it is sent.  What is thinner than half a millimetre is not. */
static void
code_row (LrgGround  *ground,
          const Tile *tile,
          guint       row,
          CodedRow   *out)
{
	guint i, k;

	memset (out, 0, sizeof *out);
	if (tile == NULL)
		return;
	out->touched = tile->touched[row];
	for (i = 0; i < TILE; i++)
	{
		const Column *c = &tile->columns[row * TILE + i];

		if ((out->touched >> i & 1u) == 0)
			continue;
		for (k = 0; k < c->n; k++)
		{
			const Layer   *layer = &c->layers[k];
			const gdouble  thickness = floor ((gdouble) layer->thickness * THICK_STEPS + 0.5);
			const gdouble  density = (gdouble) layer->mass / (MG * ground->area * (gdouble) layer->thickness * ground->soils[c->soils[k]].density);
			Coded         *to = &out->layers[i][out->n[i]];
			gdouble        borne = 0.0;

			if (thickness < 1.0)
				continue;
			if (layer->borne > 0.0f)
				borne = floor (lrg_det_log ((gdouble) layer->borne / BORNE_LEAST) / G_LN2 * BORNE_STEPS + 1.5);
			to->thickness = (guint16) MIN (thickness, 65535.0);
			to->soil = c->soils[k];
			to->density = (guint8) CLAMP (floor (density * DENSE_STEPS + 0.5), 1.0, 255.0);
			to->borne = (guint8) CLAMP (borne, 0.0, 255.0);
			out->n[i]++;
		}
	}
}

/* And as it is laid down. */
static void
lay_row (LrgGround      *ground,
         gint            x,
         gint            z,
         const CodedRow *row)
{
	guint i, k;

	for (i = 0; i < TILE; i++)
	{
		Column now;

		if ((row->touched >> i & 1u) == 0)
		{
			_lrg_ground_core_replace (ground, x + (gint) i, z, NULL);
			continue;
		}
		memset (&now, 0, sizeof now);
		now.n = row->n[i];
		for (k = 0; k < now.n; k++)
		{
			const Coded *from = &row->layers[i][k];
			Layer       *layer = &now.layers[k];

			now.soils[k] = from->soil;
			layer->thickness = (gfloat) (from->thickness / THICK_STEPS);
			layer->mass = MAX ((gint64) floor (from->thickness / THICK_STEPS * ground->area * ground->soils[from->soil].density * (from->density / DENSE_STEPS) * MG + 0.5), 1);
			layer->borne = from->borne == 0 ? 0.0f : (gfloat) (BORNE_LEAST * lrg_det_exp ((from->borne - 1.0) / BORNE_STEPS * G_LN2));
		}
		_lrg_ground_core_replace (ground, x + (gint) i, z, &now);
	}
}

/* 0 for a row that is as by nature */
static guint32
sum_row (const CodedRow *row)
{
	guint64 sum = 0;
	guint   i, k;

	if (row->touched == 0)
		return 0;
	for (i = 0; i < TILE; i++)
	{
		guint8 data[2 + 5 * LAYERS];
		guint  n = 0;

		if ((row->touched >> i & 1u) == 0)
			continue;
		data[n++] = (guint8) i;
		data[n++] = row->n[i];
		for (k = 0; k < row->n[i]; k++)
		{
			const Coded *layer = &row->layers[i][k];

			data[n++] = (guint8) (layer->thickness & 0xffu);
			data[n++] = (guint8) (layer->thickness >> 8);
			data[n++] = layer->soil;
			data[n++] = layer->density;
			data[n++] = layer->borne;
		}
		sum = lrg_state_hash_data (data, n, sum);
	}
	return MAX ((guint32) (sum ^ sum >> 32), 1u);
}

static guint32
sum_tile (const guint32 *sums)
{
	guint64 sum = 0;
	guint   i;

	for (i = 0; i < TILE; i++)
	{
		const guint8 data[4] = { (guint8) sums[i], (guint8) (sums[i] >> 8), (guint8) (sums[i] >> 16), (guint8) (sums[i] >> 24) };

		sum = lrg_state_hash_data (data, sizeof data, sum);
	}
	return (guint32) (sum ^ sum >> 32);
}

static Tile *
find_tile (LrgGround *ground,
           gint       x,
           gint       z)
{
	Tile *tile = NULL;

	(void) _lrg_ground_core_find_column (ground, x * TILE, z * TILE, &tile);
	return tile;
}

/* ---------------------------------------------------------------- the host ---- */

static void
look_at (LrgGroundNet *self,
         Track        *track,
         const Tile   *tile)
{
	guint row;

	for (row = 0; row < TILE; row++)
	{
		CodedRow is;
		guint32  sum;

		if ((tile == NULL || tile->touched[row] == 0) && track->sums[row] == 0)
			continue;
		code_row (self->ground, tile, row, &is);
		sum = sum_row (&is);
		if (sum == track->sums[row])
			continue;
		if (self->update - track->changed[row] > SETTLED || track->versions[row] == 0)
			track->since[row] = self->update;
		track->sums[row] = sum;
		track->versions[row]++;
		track->changed[row] = self->update;
		track->last = self->update;
	}
}

void
lrg_ground_net_update (LrgGroundNet *self)
{
	guint i;

	g_return_if_fail (LRG_IS_GROUND_NET (self));
	g_return_if_fail (self->host);

	self->update++;
	for (i = 0; i < self->ground->tiles->len; i++)
	{
		const Tile *tile = (const Tile *) g_ptr_array_index (self->ground->tiles, i);
		Track      *track = (Track *) find (self->tracks, tile->x, tile->z, sizeof (Track));

		if (track->revision == tile->revision)
			continue;
		track->revision = tile->revision;
		look_at (self, track, tile);
	}
	/* what was put back to nature has no tile any more */
	for (i = 0; i < self->tracks->len && self->tracks->len != self->ground->tiles->len; i++)
	{
		Track *track = (Track *) g_ptr_array_index (self->tracks, i);

		if (track->revision == 0 || find_tile (self->ground, track->x, track->z) != NULL)
			continue;
		track->revision = 0;
		look_at (self, track, NULL);
	}
	while (self->blasts->len > 0 && self->update - g_array_index (self->blasts, Blast, 0).at_update > BLAST_FRESH)
		g_array_remove_index (self->blasts, 0);
}

gboolean
lrg_ground_net_tell_blast (LrgGroundNet  *self,
                           const gdouble *at,
                           gdouble        charge)
{
	Blast blast;
	guint i;

	g_return_val_if_fail (LRG_IS_GROUND_NET (self), FALSE);
	g_return_val_if_fail (self->host, FALSE);
	g_return_val_if_fail (at != NULL, FALSE);

	for (i = 0; i < 3; i++)
		if (!(fabs (at[i]) <= 1e6))
			return FALSE;
	if (!(charge > 0.0 && charge <= 1e6))
		return FALSE;
	memset (&blast, 0, sizeof blast);
	blast.number = ++self->n_blasts;
	blast.at_update = self->update;
	memcpy (blast.at, at, sizeof blast.at);
	blast.charge = charge;
	g_array_append_val (self->blasts, blast);
	return TRUE;
}

/* ------------------------------------------------------------------- bytes ---- */

static void
put (GByteArray *out,
     guint64     value,
     guint       n)
{
	guint8 bytes[8];
	guint  i;

	for (i = 0; i < n; i++)
		bytes[i] = (guint8) (value >> (8u * i));
	g_byte_array_append (out, bytes, n);
}

typedef struct
{
	const guint8 *data;
	gsize         size;
	gsize         at;
	gboolean      bad;
} Reader;

static guint64
get (Reader *in,
     guint   n)
{
	guint64 value = 0;
	guint   i;

	if (in->bad || in->size - in->at < n)
	{
		in->bad = TRUE;
		return 0;
	}
	for (i = 0; i < n; i++)
		value |= (guint64) in->data[in->at++] << (8u * i);
	return value;
}

static gint
get_place (Reader *in)
{
	return (gint) (gint32) (guint32) get (in, 4);
}

static void
put_double (GByteArray *out,
            gdouble     value)
{
	guint64 bits;

	memcpy (&bits, &value, sizeof bits);
	put (out, bits, 8);
}

static gdouble
get_double (Reader *in)
{
	const guint64 bits = get (in, 8);
	gdouble       value;

	memcpy (&value, &bits, sizeof value);
	return value;
}

static void
begin (GByteArray *out,
       guint8      kind)
{
	const guint8 head[HEAD] = { 'L', 'g', VERSION, kind };

	g_byte_array_append (out, head, sizeof head);
}

static gboolean
check_head (GBytes  *bytes,
            guint8   kind,
            Reader  *in,
            GError **error)
{
	memset (in, 0, sizeof *in);
	in->data = (const guint8 *) g_bytes_get_data (bytes, &in->size);
	if (in->size < HEAD || in->data[0] != 'L' || in->data[1] != 'g' || (in->data[2] == VERSION && in->data[3] != kind))
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "This is no message about ground");
		return FALSE;
	}
	if (in->data[2] != VERSION)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "The other side speaks version %u about ground, this one %u", in->data[2], VERSION);
		return FALSE;
	}
	in->at = HEAD;
	return TRUE;
}

static gboolean
refuse (GError **error)
{
	g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "This cannot be said about this ground");
	return FALSE;
}

/* A page of rows: numbers of a kind together, thickness as what it is more than in the column
 * before, so that they squeeze well. */
static GByteArray *
write_rows (LrgGround    *ground,
            const Said   *rows,
            guint         n)
{
	g_autoptr(GByteArray) heads = g_byte_array_new ();
	g_autoptr(GByteArray) masks = g_byte_array_new ();
	g_autoptr(GByteArray) counts = g_byte_array_new ();
	g_autoptr(GByteArray) soils = g_byte_array_new ();
	g_autoptr(GByteArray) low = g_byte_array_new ();
	g_autoptr(GByteArray) high = g_byte_array_new ();
	g_autoptr(GByteArray) density = g_byte_array_new ();
	g_autoptr(GByteArray) borne = g_byte_array_new ();
	GByteArray           *out = g_byte_array_new ();
	guint                 i, k, c, n_tiles = 0;

	/* the rows of a tile are beside each other */
	for (i = 0; i < n;)
	{
		const Tile *tile = find_tile (ground, rows[i].x, rows[i].z);
		const guint first = i;
		guint32     which = 0;

		for (; i < n && rows[i].x == rows[first].x && rows[i].z == rows[first].z; i++)
		{
			guint16  was[LAYERS] = { 0, 0, 0, 0 };
			CodedRow is;

			which |= 1u << rows[i].row;
			code_row (ground, tile, rows[i].row, &is);
			put (masks, is.touched, 4);
			for (c = 0; c < TILE; c++)
			{
				if ((is.touched >> c & 1u) == 0)
					continue;
				put (counts, is.n[c], 1);
				for (k = 0; k < is.n[c]; k++)
				{
					const Coded  *layer = &is.layers[c][k];
					const guint16 over = (guint16) (layer->thickness - was[k]);

					was[k] = layer->thickness;
					put (soils, layer->soil, 1);
					put (low, over & 0xffu, 1);
					put (high, over >> 8, 1);
					put (density, layer->density, 1);
					put (borne, layer->borne, 1);
				}
			}
		}
		put (heads, (guint32) rows[first].x, 4);
		put (heads, (guint32) rows[first].z, 4);
		put (heads, which, 4);
		n_tiles++;
	}
	put (out, n_tiles, 1);
	g_byte_array_append (out, heads->data, heads->len);
	g_byte_array_append (out, masks->data, masks->len);
	g_byte_array_append (out, counts->data, counts->len);
	g_byte_array_append (out, soils->data, soils->len);
	g_byte_array_append (out, low->data, low->len);
	g_byte_array_append (out, high->data, high->len);
	g_byte_array_append (out, density->data, density->len);
	g_byte_array_append (out, borne->data, borne->len);
	return out;
}

typedef struct
{
	gint     x;
	gint     z;
	guint    row;
	CodedRow is;
} ReadRow;

/* All of it is read, and right, or NULL. */
static GArray *
read_rows (LrgGround        *ground,
           const GByteArray *data)
{
	const gint        farthest = (gint) (1e6 / ground->cell) / TILE + 1;
	g_autoptr(GArray) rows = g_array_new (FALSE, TRUE, sizeof (ReadRow));
	Reader            in;
	guint             n_tiles, i, k, c, plane;

	memset (&in, 0, sizeof in);
	in.data = data->data;
	in.size = data->len;
	n_tiles = (guint) get (&in, 1);
	for (i = 0; i < n_tiles; i++)
	{
		const gint    x = get_place (&in);
		const gint    z = get_place (&in);
		const guint32 which = (guint32) get (&in, 4);

		if (in.bad || which == 0 || ABS ((gint64) x) > farthest || ABS ((gint64) z) > farthest)
			return NULL;
		for (k = 0; k < TILE; k++)
			if ((which >> k & 1u) != 0)
			{
				g_array_set_size (rows, rows->len + 1u);
				g_array_index (rows, ReadRow, rows->len - 1u).x = x;
				g_array_index (rows, ReadRow, rows->len - 1u).z = z;
				g_array_index (rows, ReadRow, rows->len - 1u).row = k;
			}
		if (rows->len > MOST_ROWS)
			return NULL;
	}
	for (i = 0; i < rows->len; i++)
		g_array_index (rows, ReadRow, i).is.touched = (guint32) get (&in, 4);
	/* one kind of number after the other: how many, soils, thickness low and high, density, borne */
	for (plane = 0; plane < 6 && !in.bad; plane++)
		for (i = 0; i < rows->len; i++)
		{
			CodedRow *is = &g_array_index (rows, ReadRow, i).is;
			guint16   was[LAYERS] = { 0, 0, 0, 0 };

			for (c = 0; c < TILE; c++)
			{
				if ((is->touched >> c & 1u) == 0)
					continue;
				if (plane == 0)
				{
					is->n[c] = (guint8) get (&in, 1);
					if (is->n[c] > LAYERS)
						return NULL;
					continue;
				}
				for (k = 0; k < is->n[c]; k++)
				{
					Coded       *layer = &is->layers[c][k];
					const guint8 value = (guint8) get (&in, 1);

					if (plane == 1)
						layer->soil = value;
					else if (plane == 2)
						layer->thickness = value;
					else if (plane == 3)
					{
						layer->thickness = (guint16) (was[k] + layer->thickness + ((guint) value << 8));
						was[k] = layer->thickness;
					}
					else if (plane == 4)
						layer->density = value;
					else
						layer->borne = value;
					if ((plane == 1 && value >= ground->n_soils) || (plane == 3 && layer->thickness == 0) || (plane == 4 && value == 0))
						return NULL;
				}
			}
		}
	if (in.bad || in.at != in.size)
		return NULL;
	return g_steal_pointer (&rows);
}

/* ------------------------------------------------------------------ a page ---- */

typedef struct
{
	const Track *track;
	View        *view;               /* NULL: nothing of it was ever sent */
	gdouble      away;
} Near;

static gint
by_distance (gconstpointer a,
             gconstpointer b)
{
	const Near *one = (const Near *) a, *two = (const Near *) b;

	if (one->away != two->away)
		return one->away < two->away ? -1 : 1;
	if (one->track->z != two->track->z)
		return one->track->z < two->track->z ? -1 : 1;
	return one->track->x < two->track->x ? -1 : one->track->x > two->track->x ? 1 : 0;
}

/* Whether a row is to be sent now.  @waits: it is another, but not yet to be sent */
static gboolean
is_due (LrgGroundNet *self,
        const Track  *track,
        const View   *view,
        guint         row,
        gboolean     *waits)
{
	const guint32  version = track->versions[row];
	const guint32  known = view != NULL ? view->known[row] : 0;
	const gboolean lately = view != NULL && view->said_at[row] != 0 && self->update - view->said_at[row] < AGAIN;

	if (version == known)
		return FALSE;
	*waits = TRUE;
	if (self->update - track->changed[row] >= SETTLED)
		return !lately || view->said[row] != version;
	return !lately && self->update - track->since[row] >= CHURNS;
}

/* A tile of which the viewer has all, and that is quiet: its sum, to be compared. */
static const Near *
find_compared (LrgGroundNet *self,
               Viewer       *viewer,
               const GArray *all)
{
	const Near *best = NULL;
	guint       i, row;

	if (viewer->compared != 0 && self->update - viewer->compared < COMPARE)
		return NULL;
	for (i = 0; i < all->len; i++)
	{
		const Near *near_by = &g_array_index (all, Near, i);

		if (near_by->view == NULL || self->update - near_by->track->last < QUIET || (best != NULL && near_by->view->compared >= best->view->compared))
			continue;
		for (row = 0; row < TILE && near_by->view->known[row] == near_by->track->versions[row]; row++)
			;
		if (row == TILE)
			best = near_by;
	}
	return best;
}

GBytes *
lrg_ground_net_build_page (LrgGroundNet *self,
                           guint         viewer,
                           gdouble       x,
                           gdouble       z,
                           gdouble       radius,
                           guint         budget,
                           gboolean     *more)
{
	g_autoptr(GArray)     all = NULL;
	g_autoptr(GArray)     rows = NULL;
	g_autoptr(GByteArray) raw = NULL;
	g_autoptr(GByteArray) small = NULL;
	const Near           *compared;
	Viewer               *is;
	GByteArray           *out;
	Page                 *page;
	gsize                 room;
	guint                 i, row, n, n_blasts = 0, first_blast = 0, n_tiles = 0;

	if (more != NULL)
		*more = FALSE;
	g_return_val_if_fail (LRG_IS_GROUND_NET (self), NULL);
	g_return_val_if_fail (self->host, NULL);
	g_return_val_if_fail (budget >= LRG_GROUND_NET_LEAST, NULL);

	is = find_viewer (self, viewer, TRUE);
	budget = MIN (budget, 60000u);

	/* what is near */
	all = g_array_new (FALSE, FALSE, sizeof (Near));
	for (i = 0; i < self->tracks->len; i++)
	{
		const gdouble half = 0.5 * TILE * self->ground->cell;
		const Track  *track = (const Track *) g_ptr_array_index (self->tracks, i);
		const gdouble off_x = MAX (fabs ((track->x * TILE) * self->ground->cell + half - x) - half, 0.0);
		const gdouble off_z = MAX (fabs ((track->z * TILE) * self->ground->cell + half - z) - half, 0.0);
		Near          near_by;

		near_by.away = sqrt (off_x * off_x + off_z * off_z);
		if (!(near_by.away <= radius))
			continue;
		near_by.track = track;
		near_by.view = (View *) find (is->views, track->x, track->z, 0);
		g_array_append_val (all, near_by);
	}
	g_array_sort (all, by_distance);

	rows = g_array_new (FALSE, FALSE, sizeof (Said));
	for (i = 0; i < all->len && rows->len < MOST_ROWS && n_tiles < MOST_TILES; i++)
	{
		const Near *near_by = &g_array_index (all, Near, i);
		const guint had = rows->len;

		for (row = 0; row < TILE && rows->len < MOST_ROWS; row++)
		{
			gboolean waits = FALSE;
			Said     said;

			if (!is_due (self, near_by->track, near_by->view, row, &waits))
				continue;
			memset (&said, 0, sizeof said);
			said.x = near_by->track->x;
			said.z = near_by->track->z;
			said.row = (guint8) row;
			said.version = near_by->track->versions[row];
			g_array_append_val (rows, said);
		}
		n_tiles += rows->len > had ? 1u : 0u;
	}

	/* blasts of which this one has not heard */
	for (i = 0; i < self->blasts->len; i++)
	{
		const Blast *blast = &g_array_index (self->blasts, Blast, i);

		if (blast->number <= is->blast)
			first_blast = i + 1u;
	}
	n_blasts = MIN (self->blasts->len - first_blast, MOST_BLASTS);
	compared = find_compared (self, is, all);
	if (rows->len == 0 && n_blasts == 0 && compared == NULL)
		return NULL;

	/* as many rows as fit: a guess by how the last page came out, and less until it is right */
	room = budget - HEAD - 4u - 1u - n_blasts * 36u - 1u - (compared != NULL ? 12u : 0u) - 4u;
	n = rows->len;
	if (n > 0)
	{
		guint   most = n;
		gdouble size = 0.0;

		raw = write_rows (self->ground, (const Said *) (gpointer) rows->data, n);
		size = (gdouble) raw->len / n;
		n = CLAMP ((guint) (0.95 * (gdouble) room / (is->ratio * size)), 1u, most);
		for (;;)
		{
			if (n != most || raw == NULL)
			{
				g_clear_pointer (&raw, g_byte_array_unref);
				raw = write_rows (self->ground, (const Said *) (gpointer) rows->data, n);
			}
			g_clear_pointer (&small, g_byte_array_unref);
			small = _lrg_squeeze (raw->data, raw->len);
			if (small->len <= room)
				break;
			most = 0;
			n = CLAMP ((guint) (0.9 * n * (gdouble) room / small->len), 1u, n - 1u);
		}
		is->ratio = CLAMP ((gdouble) small->len / raw->len, 0.01, 1.0);
	}

	out = g_byte_array_new ();
	begin (out, PAGE);
	page = &is->pages[++is->number % KEPT_PAGES];
	page->number = is->number;
	page->blast = is->blast;
	if (page->said == NULL)
		page->said = g_array_new (FALSE, FALSE, sizeof (Said));
	g_array_set_size (page->said, 0);
	put (out, is->number, 4);
	put (out, n_blasts, 1);
	for (i = 0; i < n_blasts; i++)
	{
		const Blast *blast = &g_array_index (self->blasts, Blast, first_blast + i);

		put (out, blast->number, 4);
		put_double (out, blast->at[0]);
		put_double (out, blast->at[1]);
		put_double (out, blast->at[2]);
		put_double (out, blast->charge);
		page->blast = blast->number;
	}
	put (out, compared != NULL ? 1 : 0, 1);
	if (compared != NULL)
	{
		put (out, (guint32) compared->track->x, 4);
		put (out, (guint32) compared->track->z, 4);
		put (out, sum_tile (compared->track->sums), 4);
		compared->view->compared = self->update;
		is->compared = self->update;
	}
	put (out, raw != NULL ? raw->len : 0, 4);
	if (small != NULL)
		g_byte_array_append (out, small->data, small->len);
	for (i = 0; i < n; i++)
	{
		const Said *said = &g_array_index (rows, Said, i);
		View       *view = (View *) find (is->views, said->x, said->z, sizeof (View));

		view->said[said->row] = said->version;
		view->said_at[said->row] = self->update;
		g_array_append_val (page->said, *said);
	}
	self->n_pages++;
	self->n_rows += n;
	if (more != NULL)
		*more = n < rows->len;
	return g_byte_array_free_to_bytes (out);
}

/* --------------------------------------------------------------- the guest ---- */

/* Whether it is the first time that this page comes. */
static gboolean
note_page (LrgGroundNet *self,
           guint32       number)
{
	if (number > self->newest)
	{
		const guint32 over = number - self->newest;

		self->before = (over >= 32u ? 0 : self->before << over) | (self->newest != 0 && over <= 32u ? 1u << (over - 1u) : 0);
		self->newest = number;
		return TRUE;
	}
	if (number == self->newest || self->newest - number > 32u || (self->before >> (self->newest - number - 1u) & 1u) != 0)
		return FALSE;
	self->before |= 1u << (self->newest - number - 1u);
	return TRUE;
}

gboolean
lrg_ground_net_take_page (LrgGroundNet  *self,
                          GBytes        *page,
                          GError       **error)
{
	g_autoptr(GArray) rows = NULL;
	Reader            in;
	Blast             blasts[MOST_BLASTS];
	guint32           number, size, sum = 0;
	guint             n_blasts, i, k;
	gboolean          compares;
	gint              x = 0, z = 0;

	g_return_val_if_fail (LRG_IS_GROUND_NET (self), FALSE);
	g_return_val_if_fail (!self->host, FALSE);
	g_return_val_if_fail (page != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	/* all of it is read before any of it counts */
	if (!check_head (page, PAGE, &in, error))
		return FALSE;
	memset (blasts, 0, sizeof blasts);
	number = (guint32) get (&in, 4);
	n_blasts = (guint) get (&in, 1);
	if (in.bad || number == 0 || number > G_MAXUINT32 - 256u || n_blasts > MOST_BLASTS)
		return refuse (error);
	for (i = 0; i < n_blasts; i++)
	{
		blasts[i].number = (guint32) get (&in, 4);
		for (k = 0; k < 3; k++)
			blasts[i].at[k] = get_double (&in);
		blasts[i].charge = get_double (&in);
		if (in.bad || blasts[i].number == 0 || (i > 0 && blasts[i].number <= blasts[i - 1u].number) || !(blasts[i].charge > 0.0 && blasts[i].charge <= 1e6) ||
		    !(fabs (blasts[i].at[0]) <= 1e6) || !(fabs (blasts[i].at[1]) <= 1e6) || !(fabs (blasts[i].at[2]) <= 1e6))
			return refuse (error);
	}
	{
		const guint8 flag = (guint8) get (&in, 1);

		compares = flag == 1;
		if (flag > 1)
			return refuse (error);
	}
	if (compares)
	{
		x = get_place (&in);
		z = get_place (&in);
		sum = (guint32) get (&in, 4);
	}
	size = (guint32) get (&in, 4);
	/* a row is no larger than this, and a page has so many */
	if (in.bad || size > 1u + MOST_TILES * 12u + MOST_ROWS * (4u + TILE * (1u + 5u * LAYERS)))
		return refuse (error);
	if (size == 0)
	{
		if (in.at != in.size)
			return refuse (error);
	}
	else
	{
		g_autoptr(GByteArray) raw = _lrg_unsqueeze (in.data + in.at, in.size - in.at, size);

		rows = raw != NULL ? read_rows (self->ground, raw) : NULL;
		if (rows == NULL)
			return refuse (error);
	}

	self->answers = TRUE;
	if (!note_page (self, number))
		return TRUE;
	self->n_pages++;
	for (i = 0; rows != NULL && i < rows->len; i++)
	{
		const ReadRow *row = &g_array_index (rows, ReadRow, i);
		Got           *got = (Got *) find (self->got, row->x, row->z, sizeof (Got));

		/* one that is newer came before it */
		if (got->pages[row->row] >= number)
			continue;
		got->pages[row->row] = number;
		lay_row (self->ground, row->x * TILE, row->z * TILE + (gint) row->row, &row->is);
		self->n_rows++;
	}
	if (compares)
	{
		const Tile *tile = find_tile (self->ground, x, z);
		guint32     sums[TILE];

		for (i = 0; i < TILE; i++)
		{
			CodedRow is;

			code_row (self->ground, tile, i, &is);
			sums[i] = sum_row (&is);
		}
		if (sum_tile (sums) != sum && self->wrong->len < MOST_WRONG)
		{
			const Place place = { x, z };

			g_array_append_val (self->wrong, place);
			self->n_repairs++;
		}
	}
	/* a handler may let go of this object */
	g_object_ref (self);
	for (i = 0; i < n_blasts; i++)
	{
		if (blasts[i].number <= self->blast)
			continue;
		self->blast = blasts[i].number;
		g_signal_emit (self, signals[SIGNAL_BLAST], 0, blasts[i].at[0], blasts[i].at[1], blasts[i].at[2], blasts[i].charge);
	}
	g_object_unref (self);
	return TRUE;
}

GBytes *
lrg_ground_net_make_reply (LrgGroundNet *self)
{
	GByteArray *out;
	guint       i;

	g_return_val_if_fail (LRG_IS_GROUND_NET (self), NULL);
	g_return_val_if_fail (!self->host, NULL);

	if (!self->answers)
		return NULL;
	self->answers = FALSE;
	out = g_byte_array_new ();
	begin (out, REPLY);
	put (out, self->newest, 4);
	put (out, self->before, 4);
	put (out, self->wrong->len, 1);
	for (i = 0; i < self->wrong->len; i++)
	{
		put (out, (guint32) g_array_index (self->wrong, Place, i).x, 4);
		put (out, (guint32) g_array_index (self->wrong, Place, i).z, 4);
	}
	/* one that is lost is found again by the next comparison */
	g_array_set_size (self->wrong, 0);
	return g_byte_array_free_to_bytes (out);
}

static void
arrived (Viewer  *viewer,
         guint32  number)
{
	Page *page = &viewer->pages[number % KEPT_PAGES];
	guint i;

	if (number == 0 || page->number != number)
		return;
	for (i = 0; i < page->said->len; i++)
	{
		const Said *said = &g_array_index (page->said, Said, i);
		View       *view = (View *) find (viewer->views, said->x, said->z, 0);

		if (view != NULL && (view->known[said->row] == UNKNOWN || view->known[said->row] < said->version))
			view->known[said->row] = said->version;
	}
	viewer->blast = MAX (viewer->blast, page->blast);
	page->number = 0;
}

gboolean
lrg_ground_net_take_reply (LrgGroundNet  *self,
                           guint          viewer,
                           GBytes        *reply,
                           GError       **error)
{
	Reader  in;
	Viewer *is;
	Place   wrong[MOST_WRONG];
	guint32 number, before;
	guint   n, i, row;

	g_return_val_if_fail (LRG_IS_GROUND_NET (self), FALSE);
	g_return_val_if_fail (self->host, FALSE);
	g_return_val_if_fail (reply != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!check_head (reply, REPLY, &in, error))
		return FALSE;
	number = (guint32) get (&in, 4);
	before = (guint32) get (&in, 4);
	n = (guint) get (&in, 1);
	if (in.bad || n > MOST_WRONG)
		return refuse (error);
	for (i = 0; i < n; i++)
	{
		wrong[i].x = get_place (&in);
		wrong[i].z = get_place (&in);
	}
	is = find_viewer (self, viewer, FALSE);
	/* nobody has seen a page that was not made */
	if (in.bad || in.at != in.size || number > (is != NULL ? is->number : 0))
		return refuse (error);
	if (is == NULL)
		return TRUE;
	arrived (is, number);
	for (i = 0; i < 32u && i + 1u < number; i++)
		if ((before >> i & 1u) != 0)
			arrived (is, number - 1u - i);
	for (i = 0; i < n; i++)
	{
		View *view = (View *) find (is->views, wrong[i].x, wrong[i].z, 0);

		/* only what was compared, and not again and again */
		if (view == NULL || view->compared == 0 || (view->repaired != 0 && self->update - view->repaired < REPAIR))
			continue;
		view->repaired = self->update;
		for (row = 0; row < TILE; row++)
		{
			view->known[row] = UNKNOWN;
			view->said_at[row] = 0;
		}
		self->n_repairs++;
	}
	return TRUE;
}

/* -------------------------------------------------------------- the object ---- */

void
lrg_ground_net_forget (LrgGroundNet *self,
                       guint         viewer)
{
	guint i;

	g_return_if_fail (LRG_IS_GROUND_NET (self));

	for (i = 0; i < self->viewers->len; i++)
		if (((const Viewer *) g_ptr_array_index (self->viewers, i))->id == viewer)
		{
			g_ptr_array_remove_index (self->viewers, i);
			return;
		}
}

gboolean
lrg_ground_net_is_host (LrgGroundNet *self)
{
	g_return_val_if_fail (LRG_IS_GROUND_NET (self), FALSE);
	return self->host;
}

void
lrg_ground_net_get_counters (LrgGroundNet *self,
                             guint64      *pages,
                             guint64      *rows,
                             guint64      *repairs)
{
	g_return_if_fail (LRG_IS_GROUND_NET (self));

	if (pages != NULL)
		*pages = self->n_pages;
	if (rows != NULL)
		*rows = self->n_rows;
	if (repairs != NULL)
		*repairs = self->n_repairs;
}

static void
lrg_ground_net_finalize (GObject *object)
{
	LrgGroundNet *self = LRG_GROUND_NET (object);

	g_clear_pointer (&self->tracks, g_ptr_array_unref);
	g_clear_pointer (&self->viewers, g_ptr_array_unref);
	g_clear_pointer (&self->got, g_ptr_array_unref);
	g_clear_pointer (&self->blasts, g_array_unref);
	g_clear_pointer (&self->wrong, g_array_unref);
	g_clear_object (&self->ground);

	G_OBJECT_CLASS (lrg_ground_net_parent_class)->finalize (object);
}

static void
lrg_ground_net_class_init (LrgGroundNetClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_ground_net_finalize;

	/**
	 * LrgGroundNet::blast:
	 * @self: the net of a guest
	 * @x: m, where it went off
	 * @y: m
	 * @z: m
	 * @charge: kg of TNT
	 *
	 * Something went off on the host.  Give it to lrg_ground_component_blast(): the same charge
	 * at the same place throws the same clods, and the host's ground comes over it later.
	 *
	 * Since: 0.50
	 */
	signals[SIGNAL_BLAST] =
		g_signal_new ("blast", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL,
		              G_TYPE_NONE, 4, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE);
}

static void
lrg_ground_net_init (LrgGroundNet *self)
{
	self->tracks = g_ptr_array_new_with_free_func (g_free);
	self->got = g_ptr_array_new_with_free_func (g_free);
	self->viewers = g_ptr_array_new_with_free_func (viewer_free);
	self->blasts = g_array_new (FALSE, FALSE, sizeof (Blast));
	self->wrong = g_array_new (FALSE, FALSE, sizeof (Place));
}

LrgGroundNet *
lrg_ground_net_new (LrgGround *ground,
                    gboolean   host)
{
	LrgGroundNet *self;

	g_return_val_if_fail (LRG_IS_GROUND (ground), NULL);

	self = (LrgGroundNet *) g_object_new (LRG_TYPE_GROUND_NET, NULL);
	self->ground = (LrgGround *) g_object_ref (ground);
	self->host = host;
	return self;
}
