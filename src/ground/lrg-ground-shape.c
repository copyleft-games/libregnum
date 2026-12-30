/* lrg-ground-shape.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Shaped ground.  A shape has the tiles of LrgGround, each with only the columns that are
 * another than the cover says.  Tiles that a stroke has not reached are shared by the shape
 * before it and the one after it, so that an editor can keep many.
 */

#include "../config.h"

#include "lrg-ground-shape.h"
#include "lrg-ground-core-private.h"

#include <math.h>
#include <string.h>
#include <zlib.h>

#include "../core/lrg-detmath-private.h"

#define MAGIC         "LRGSHAPE"
#define FILE_VERSION  (1u)
#define BIGGEST       (G_GUINT64_CONSTANT (1) << 31)    /* bytes of all columns */
#define FARTHEST      (1e6)             /* m from the middle, as in lrg-ground.c */
#define DEEPEST       (1e6)             /* m */
#define LEAST         (1e-4)            /* m that are worth a change */
#define RIM           (3.0)             /* paint runs out over the last third of its radius */

typedef struct
{
	gdouble deep;                   /* m from the surface of the cover to the firm floor */
	Layer   layers[LAYERS];
	guint8  soils[LAYERS];
	guint8  n;
} Shaped;

/* Not changed any more once it is in a shape: several have it */
typedef struct
{
	gint    x;                      /* in tiles */
	gint    z;
	guint   n;
	guint32 mask[TILE];             /* a bit for each column that is in @columns */
	guint16 first[TILE];            /* the number of the first one of each row */
	Shaped  columns[];
} ShapeTile;

struct _LrgGroundShape
{
	GObject    parent_instance;

	gdouble    cell;
	guint      n_soils;             /* one more than the highest that is in it */
	guint      n_columns;
	GPtrArray *tiles;               /* ShapeTile, in order of z, x; none is empty */
};

G_DEFINE_FINAL_TYPE (LrgGroundShape, lrg_ground_shape, G_TYPE_OBJECT)

GType
lrg_ground_brush_mode_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_GROUND_BRUSH_RAISE, "LRG_GROUND_BRUSH_RAISE", "raise" },
			{ LRG_GROUND_BRUSH_POUR, "LRG_GROUND_BRUSH_POUR", "pour" },
			{ LRG_GROUND_BRUSH_DIG, "LRG_GROUND_BRUSH_DIG", "dig" },
			{ LRG_GROUND_BRUSH_FLATTEN, "LRG_GROUND_BRUSH_FLATTEN", "flatten" },
			{ LRG_GROUND_BRUSH_SMOOTH, "LRG_GROUND_BRUSH_SMOOTH", "smooth" },
			{ LRG_GROUND_BRUSH_PAINT, "LRG_GROUND_BRUSH_PAINT", "paint" },
			{ LRG_GROUND_BRUSH_RESTORE, "LRG_GROUND_BRUSH_RESTORE", "restore" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgGroundBrushMode", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

/* ==== the object ==== */

static void
lrg_ground_shape_finalize (GObject *object)
{
	g_ptr_array_unref (LRG_GROUND_SHAPE (object)->tiles);
	G_OBJECT_CLASS (lrg_ground_shape_parent_class)->finalize (object);
}

static void
lrg_ground_shape_class_init (LrgGroundShapeClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_ground_shape_finalize;
}

static void
lrg_ground_shape_init (LrgGroundShape *self)
{
	self->tiles = g_ptr_array_new_with_free_func (g_atomic_rc_box_release);
}

static gint
floor_div (gint a,
           gint b)
{
	return a >= 0 ? a / b : -((b - 1 - a) / b);
}

static guint
count_bits (guint32 bits)
{
	return (guint) __builtin_popcount (bits);
}

/* Makes a tile of the columns that @mask has, one after the other in @columns */
static ShapeTile *
make_tile (gint           x,
           gint           z,
           const guint32 *mask,
           const Shaped  *columns)
{
	ShapeTile *tile;
	guint      n = 0;
	guint      i;

	for (i = 0; i < TILE; i++)
		n += count_bits (mask[i]);
	tile = g_atomic_rc_box_alloc0 (sizeof (ShapeTile) + n * sizeof (Shaped));
	tile->x = x;
	tile->z = z;
	tile->n = n;
	memcpy (tile->mask, mask, sizeof tile->mask);
	for (i = 1; i < TILE; i++)
		tile->first[i] = (guint16) (tile->first[i - 1u] + count_bits (mask[i - 1u]));
	memcpy (tile->columns, columns, n * sizeof (Shaped));
	return tile;
}

static const Shaped *
see_shaped (const ShapeTile *tile,
            guint            index)
{
	const guint   row = index / TILE;
	const guint32 bit = 1u << (index % TILE);

	if ((tile->mask[row] & bit) == 0)
		return NULL;
	return &tile->columns[tile->first[row] + count_bits (tile->mask[row] & (bit - 1u))];
}

static const ShapeTile *
find_tile (LrgGroundShape *self,
           gint            x,
           gint            z)
{
	guint low = 0;
	guint high = self->tiles->len;

	while (low < high)
	{
		const guint      middle = (low + high) / 2u;
		const ShapeTile *tile = g_ptr_array_index (self->tiles, middle);

		if (tile->z == z && tile->x == x)
			return tile;
		if (tile->z < z || (tile->z == z && tile->x < x))
			low = middle + 1u;
		else
			high = middle;
	}
	return NULL;
}

void
_lrg_ground_shape_cover (LrgGroundShape *self,
                         gint            x,
                         gint            z,
                         Column         *c,
                         gdouble        *deep)
{
	const gint       tx = floor_div (x, TILE);
	const gint       tz = floor_div (z, TILE);
	const ShapeTile *tile = find_tile (self, tx, tz);
	const Shaped    *is = tile != NULL ? see_shaped (tile, (guint) ((z - tz * TILE) * TILE + (x - tx * TILE))) : NULL;

	if (is == NULL)
		return;
	memcpy (c->layers, is->layers, sizeof c->layers);
	memcpy (c->soils, is->soils, sizeof c->soils);
	c->n = is->n;
	*deep = is->deep;
}

/* Takes @tile, which is not empty. */
static void
add_tile (LrgGroundShape *self,
          ShapeTile      *tile)
{
	guint i;
	guint k;

	for (i = 0; i < tile->n; i++)
		for (k = 0; k < tile->columns[i].n; k++)
			self->n_soils = MAX (self->n_soils, tile->columns[i].soils[k] + 1u);
	self->n_columns += tile->n;
	g_ptr_array_add (self->tiles, tile);
}

/* ==== from what was done ==== */

static gboolean
is_same (const Column *a,
         const Column *b)
{
	return a->floor == b->floor && a->n == b->n && memcmp (a->layers, b->layers, sizeof a->layers) == 0 && memcmp (a->soils, b->soils, sizeof a->soils) == 0;
}

/* What a tile of the ground is like, where @before is how it was shaped: NULL when all of it
 * is as the cover says. */
static ShapeTile *
keep_tile (LrgGround       *ground,
           const Tile      *tile,
           const ShapeTile *before)
{
	g_autofree Shaped *columns = g_new0 (Shaped, TILE * TILE);
	guint32            mask[TILE] = { 0 };
	guint              n = 0;
	guint              i;

	for (i = 0; i < TILE * TILE; i++)
	{
		const guint32 bit = 1u << (i % TILE);
		const Column *c = &tile->columns[i];
		const Shaped *was = before != NULL ? see_shaped (before, i) : NULL;

		if ((tile->touched[i / TILE] & bit) == 0)
		{
			if (was == NULL)
				continue;
			columns[n] = *was;
		}
		else
		{
			Column  bare;
			gdouble deep;

			_lrg_ground_core_make_bare (ground, tile->x * TILE + (gint) (i % TILE), tile->z * TILE + (gint) (i / TILE), &bare, &deep);
			if (is_same (c, &bare))
				continue;
			/* no tool moves the floor but the one that restores it */
			columns[n].deep = was != NULL && c->floor != bare.floor ? was->deep : deep;
			memcpy (columns[n].layers, c->layers, sizeof c->layers);
			memcpy (columns[n].soils, c->soils, sizeof c->soils);
			columns[n].n = c->n;
		}
		mask[i / TILE] |= bit;
		n++;
	}
	return n > 0 ? make_tile (tile->x, tile->z, mask, columns) : NULL;
}

static gboolean
is_touched (const Tile *tile)
{
	guint i;

	for (i = 0; i < TILE; i++)
		if (tile->touched[i] != 0)
			return TRUE;
	return FALSE;
}

LrgGroundShape *
lrg_ground_shape_new_from_ground (LrgGround  *ground,
                                  GError    **error)
{
	LrgGroundShape *self;
	guint           t = 0;
	guint           s = 0;

	g_return_val_if_fail (LRG_IS_GROUND (ground), NULL);
	if (ground->weather != NULL)
	{
		g_set_error_literal (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_VALUE, "Ground cannot be shaped under weather: what the weather did is not to stay");
		return NULL;
	}
	self = g_object_new (LRG_TYPE_GROUND_SHAPE, NULL);
	self->cell = ground->cell;
	/* both lists are in the same order */
	for (;;)
	{
		const Tile *tile = t < ground->tiles->len ? g_ptr_array_index (ground->tiles, t) : NULL;
		ShapeTile  *before = ground->shape != NULL && s < ground->shape->tiles->len ? g_ptr_array_index (ground->shape->tiles, s) : NULL;
		ShapeTile  *now;

		if (tile == NULL && before == NULL)
			break;
		if (tile != NULL && before != NULL && (tile->z != before->z || tile->x != before->x))
		{
			if (tile->z < before->z || (tile->z == before->z && tile->x < before->x))
				before = NULL;
			else
				tile = NULL;
		}
		t += tile != NULL ? 1u : 0u;
		s += before != NULL ? 1u : 0u;
		if (tile != NULL && is_touched (tile))
			now = keep_tile (ground, tile, before);
		else
			now = before != NULL ? g_atomic_rc_box_acquire (before) : NULL;
		if (now != NULL)
			add_tile (self, now);
	}
	return self;
}

/* ==== the file ==== */

GBytes *
lrg_ground_shape_to_bytes (LrgGroundShape *self)
{
	g_autoptr(LrgStateBuffer) body = NULL;
	g_autoptr(LrgStateBuffer) packed = NULL;
	g_autoptr(GByteArray)     out = NULL;
	g_autofree guint8        *squeezed = NULL;
	const guint8             *data;
	gsize                     size;
	uLongf                    small;
	guint64                   sum;
	guint                     t;
	guint                     i;
	guint                     k;

	g_return_val_if_fail (LRG_IS_GROUND_SHAPE (self), NULL);
	body = lrg_state_buffer_new ();
	lrg_state_buffer_write_double (body, self->cell);
	lrg_state_buffer_write_uint32 (body, self->n_soils);
	lrg_state_buffer_write_uint32 (body, self->tiles->len);
	for (t = 0; t < self->tiles->len; t++)
	{
		const ShapeTile *tile = g_ptr_array_index (self->tiles, t);

		lrg_state_buffer_write_int32 (body, tile->x);
		lrg_state_buffer_write_int32 (body, tile->z);
		for (i = 0; i < TILE; i++)
			lrg_state_buffer_write_uint32 (body, tile->mask[i]);
		for (i = 0; i < tile->n; i++)
		{
			const Shaped *is = &tile->columns[i];

			lrg_state_buffer_write_double (body, is->deep);
			lrg_state_buffer_write_uint8 (body, is->n);
			for (k = 0; k < is->n; k++)
			{
				lrg_state_buffer_write_uint8 (body, is->soils[k]);
				lrg_state_buffer_write_int64 (body, is->layers[k].mass);
				lrg_state_buffer_write_float (body, is->layers[k].thickness);
				lrg_state_buffer_write_float (body, is->layers[k].borne);
			}
		}
	}
	data = lrg_state_buffer_get_data (body, &size);
	small = compressBound ((uLong) size);
	squeezed = g_malloc (small);
	/* it cannot fail with that much room */
	(void) compress2 (squeezed, &small, data, (uLong) size, 6);
	packed = lrg_state_buffer_new ();
	lrg_state_buffer_write_uint32 (packed, FILE_VERSION);
	lrg_state_buffer_write_uint64 (packed, size);
	lrg_state_buffer_write_data (packed, squeezed, small);
	/* its sum is of the bytes as they lie in the file, so that no bit of them can be wrong */
	sum = GUINT64_TO_LE (lrg_state_buffer_checksum (packed));
	out = g_byte_array_new ();
	g_byte_array_append (out, (const guint8 *) MAGIC, 8);
	g_byte_array_append (out, (const guint8 *) &sum, sizeof sum);
	data = lrg_state_buffer_get_data (packed, &size);
	g_byte_array_append (out, data, (guint) size);
	return g_byte_array_free_to_bytes (g_steal_pointer (&out));
}

static gboolean
bad_file (GError      **error,
          const gchar  *what)
{
	g_set_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE, "The shaped ground is damaged: %s", what);
	return FALSE;
}

/* Reads a tile.  Returns whether it is right. */
static gboolean
load_tile (LrgGroundShape  *self,
           LrgStateBuffer  *body,
           guint            n_soils,
           GError         **error)
{
	g_autofree Shaped *columns = g_new0 (Shaped, TILE * TILE);
	const gint         x = lrg_state_buffer_read_int32 (body);
	const gint         z = lrg_state_buffer_read_int32 (body);
	const gint         edge = (gint) (FARTHEST / self->cell) / TILE + 64;
	const ShapeTile   *before = self->tiles->len > 0 ? g_ptr_array_index (self->tiles, self->tiles->len - 1u) : NULL;
	guint32            mask[TILE];
	guint              n = 0;
	guint              i;

	for (i = 0; i < TILE; i++)
	{
		mask[i] = lrg_state_buffer_read_uint32 (body);
		n += count_bits (mask[i]);
	}
	if (!lrg_state_buffer_check (body, error))
		return FALSE;
	if (n == 0 || x < -edge || x > edge || z < -edge || z > edge)
		return bad_file (error, "a tile that cannot be");
	if (before != NULL && (before->z > z || (before->z == z && before->x >= x)))
		return bad_file (error, "its tiles are out of order");
	for (i = 0; i < n; i++)
	{
		Column       c;
		const gchar *wrong;

		columns[i].deep = lrg_state_buffer_read_double (body);
		wrong = _lrg_ground_core_load_column (body, n_soils, &c);
		if (!lrg_state_buffer_check (body, error))
			return FALSE;
		if (wrong != NULL)
			return bad_file (error, wrong);
		if (!(columns[i].deep >= 0.0 && columns[i].deep <= DEEPEST))
			return bad_file (error, "a floor that cannot be");
		memcpy (columns[i].layers, c.layers, sizeof c.layers);
		memcpy (columns[i].soils, c.soils, sizeof c.soils);
		columns[i].n = c.n;
	}
	add_tile (self, make_tile (x, z, mask, columns));
	return TRUE;
}

LrgGroundShape *
lrg_ground_shape_new_from_bytes (GBytes  *bytes,
                                 GError **error)
{
	g_autoptr(LrgGroundShape) self = NULL;
	g_autoptr(GBytes)         rest = NULL;
	g_autoptr(GBytes)         squeezed = NULL;
	g_autoptr(GBytes)         plain = NULL;
	g_autoptr(LrgStateBuffer) packed = NULL;
	g_autoptr(LrgStateBuffer) body = NULL;
	const guint8             *data;
	guint8                   *room;
	gsize                     size;
	gsize                     small;
	guint64                   sum;
	guint64                   big;
	guint32                   version;
	guint32                   n_soils;
	guint32                   n;
	guint32                   i;
	uLongf                    got;

	g_return_val_if_fail (bytes != NULL, NULL);
	data = g_bytes_get_data (bytes, &size);
	if (size < 16u || memcmp (data, MAGIC, 8) != 0)
	{
		g_set_error_literal (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE, "This is no shaped ground");
		return NULL;
	}
	memcpy (&sum, data + 8, sizeof sum);
	rest = g_bytes_new_from_bytes (bytes, 16, size - 16u);
	packed = lrg_state_buffer_new_from_bytes (rest);
	if (lrg_state_buffer_checksum (packed) != GUINT64_FROM_LE (sum))
	{
		(void) bad_file (error, "its sum is wrong");
		return NULL;
	}
	version = lrg_state_buffer_read_uint32 (packed);
	big = lrg_state_buffer_read_uint64 (packed);
	if (lrg_state_buffer_check (packed, NULL) && version != FILE_VERSION)
	{
		g_set_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE, "The shaped ground is of version %u, and this reads version %u", version, FILE_VERSION);
		return NULL;
	}
	squeezed = lrg_state_buffer_read_data (packed);
	if (!lrg_state_buffer_check (packed, error) || squeezed == NULL)
		return NULL;
	data = g_bytes_get_data (squeezed, &small);
	/* zlib makes 1032 bytes of one at most: what claims more would only take the memory */
	if (big > BIGGEST || big > (guint64) small * 1040u + 64u || lrg_state_buffer_get_remaining (packed) > 0)
	{
		(void) bad_file (error, "its size is wrong");
		return NULL;
	}
	room = g_malloc (MAX (big, 1u));
	got = (uLongf) big;
	plain = g_bytes_new_take (room, big);
	if (small == 0 || uncompress (room, &got, data, (uLong) small) != Z_OK || got != big)
	{
		(void) bad_file (error, "it does not unpack");
		return NULL;
	}
	body = lrg_state_buffer_new_from_bytes (plain);
	self = g_object_new (LRG_TYPE_GROUND_SHAPE, NULL);
	self->cell = lrg_state_buffer_read_double (body);
	n_soils = lrg_state_buffer_read_uint32 (body);
	n = lrg_state_buffer_read_uint32 (body);
	if (!lrg_state_buffer_check (body, error))
		return NULL;
	if (!(self->cell >= 0.02 && self->cell <= 2.0) || n_soils > SOILS)
	{
		(void) bad_file (error, "ground that cannot be");
		return NULL;
	}
	for (i = 0; i < n; i++)
		if (!load_tile (self, body, n_soils, error))
			return NULL;
	if (lrg_state_buffer_get_remaining (body) > 0 || self->n_soils != n_soils)
	{
		(void) bad_file (error, "there is more in it than it says");
		return NULL;
	}
	return g_steal_pointer (&self);
}

LrgGroundShape *
lrg_ground_shape_new_from_file (const gchar  *path,
                                GError      **error)
{
	g_autoptr(GBytes)  bytes = NULL;
	LrgGroundShape    *self;
	gchar             *data;
	gsize              size;

	g_return_val_if_fail (path != NULL, NULL);
	if (!g_file_get_contents (path, &data, &size, error))
		return NULL;
	bytes = g_bytes_new_take (data, size);
	self = lrg_ground_shape_new_from_bytes (bytes, error);
	if (self == NULL)
		g_prefix_error (error, "%s: ", path);
	return self;
}

gboolean
lrg_ground_shape_save_to_file (LrgGroundShape  *self,
                               const gchar     *path,
                               GError         **error)
{
	g_autoptr(GBytes) bytes = NULL;
	gconstpointer     data;
	gsize             size;

	g_return_val_if_fail (LRG_IS_GROUND_SHAPE (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	bytes = lrg_ground_shape_to_bytes (self);
	data = g_bytes_get_data (bytes, &size);
	return g_file_set_contents (path, data, (gssize) size, error);
}

gdouble
lrg_ground_shape_get_cell (LrgGroundShape *self)
{
	g_return_val_if_fail (LRG_IS_GROUND_SHAPE (self), 0.0);
	return self->cell;
}

guint
lrg_ground_shape_get_n_columns (LrgGroundShape *self)
{
	g_return_val_if_fail (LRG_IS_GROUND_SHAPE (self), 0);
	return self->n_columns;
}

gboolean
lrg_ground_shape_get_extent (LrgGroundShape *self,
                             gdouble        *low_x,
                             gdouble        *low_z,
                             gdouble        *high_x,
                             gdouble        *high_z)
{
	gint  low[2] = { G_MAXINT, G_MAXINT };
	gint  high[2] = { G_MININT, G_MININT };
	guint t;
	gint  row;

	g_return_val_if_fail (LRG_IS_GROUND_SHAPE (self), FALSE);
	for (t = 0; t < self->tiles->len; t++)
	{
		const ShapeTile *tile = g_ptr_array_index (self->tiles, t);

		for (row = 0; row < TILE; row++)
		{
			const guint32 bits = tile->mask[row];

			if (bits == 0)
				continue;
			low[0] = MIN (low[0], tile->x * TILE + __builtin_ctz (bits));
			high[0] = MAX (high[0], tile->x * TILE + 31 - __builtin_clz (bits));
			low[1] = MIN (low[1], tile->z * TILE + row);
			high[1] = MAX (high[1], tile->z * TILE + row);
		}
	}
	if (self->n_columns == 0)
		return FALSE;
	if (low_x != NULL)
		*low_x = low[0] * self->cell;
	if (low_z != NULL)
		*low_z = low[1] * self->cell;
	if (high_x != NULL)
		*high_x = high[0] * self->cell;
	if (high_z != NULL)
		*high_z = high[1] * self->cell;
	return TRUE;
}

gboolean
lrg_ground_set_shape (LrgGround       *self,
                      LrgGroundShape  *shape,
                      GError         **error)
{
	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	g_return_val_if_fail (shape == NULL || LRG_IS_GROUND_SHAPE (shape), FALSE);
	if (shape != NULL && (shape->cell != self->cell || shape->n_soils > self->n_soils))
	{
		g_set_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE, "The shape is of another ground: cells of %g m and %u soils, not %g and %u",
		             shape->cell, shape->n_soils, self->cell, self->n_soils);
		return FALSE;
	}
	g_set_object (&self->shape, shape);
	_lrg_ground_core_forget (self);
	return TRUE;
}

void
_lrg_ground_compare (LrgGround       *self,
                     LrgGroundChange *out)
{
	const gdouble flat = self->cell * self->cell;
	guint         t;
	guint         i;

	memset (out, 0, sizeof *out);
	out->low[0] = out->low[1] = FARTHEST;
	out->high[0] = out->high[1] = -FARTHEST;
	for (t = 0; t < self->tiles->len; t++)
	{
		const Tile *tile = g_ptr_array_index (self->tiles, t);

		for (i = 0; i < TILE * TILE; i++)
		{
			const Column *c = &tile->columns[i];
			const gint    x = tile->x * TILE + (gint) (i % TILE);
			const gint    z = tile->z * TILE + (gint) (i / TILE);
			Column        bare;
			gdouble       up;

			if ((tile->touched[i / TILE] & (1u << (i % TILE))) == 0)
				continue;
			_lrg_ground_core_make_column (self, x, z, &bare, NULL);
			if (is_same (c, &bare))
				continue;
			out->columns++;
			up = _lrg_ground_core_get_top (c) - _lrg_ground_core_get_top (&bare);
			out->deepest = MAX (out->deepest, -up);
			out->highest = MAX (out->highest, up);
			if (up < 0.0)
				out->gone -= up * flat;
			else
				out->risen += up * flat;
			if (up > -0.005)
				continue;
			out->low[0] = MIN (out->low[0], x * self->cell);
			out->low[1] = MIN (out->low[1], z * self->cell);
			out->high[0] = MAX (out->high[0], x * self->cell);
			out->high[1] = MAX (out->high[1], z * self->cell);
		}
	}
}

gboolean
_lrg_ground_is_shaped (LrgGround *self,
                       gdouble    x,
                       gdouble    z)
{
	const gint ix = _lrg_ground_core_get_nearest (self, CLAMP (x, -FARTHEST, FARTHEST));
	const gint iz = _lrg_ground_core_get_nearest (self, CLAMP (z, -FARTHEST, FARTHEST));
	const gint tx = floor_div (ix, TILE);
	const gint tz = floor_div (iz, TILE);
	guint      t;

	for (t = 0; self->shape != NULL && t < self->shape->tiles->len; t++)
	{
		const ShapeTile *tile = g_ptr_array_index (self->shape->tiles, t);

		if (tile->x == tx && tile->z == tz)
			return see_shaped (tile, (guint) ((iz - tz * TILE) * TILE + (ix - tx * TILE))) != NULL;
	}
	return FALSE;
}

gsize
_lrg_ground_get_tile_bytes (void)
{
	return sizeof (Tile);
}

void
_lrg_ground_weigh_shape (LrgGround *self,
                         gdouble    before[LRG_GROUND_SOILS],
                         gdouble    now[LRG_GROUND_SOILS])
{
	guint t;
	guint i;
	guint k;

	memset (before, 0, SOILS * sizeof *before);
	memset (now, 0, SOILS * sizeof *now);
	for (t = 0; self->shape != NULL && t < self->shape->tiles->len; t++)
	{
		const ShapeTile *tile = g_ptr_array_index (self->shape->tiles, t);

		for (i = 0; i < TILE * TILE; i++)
		{
			const Shaped *is = see_shaped (tile, i);
			Column        bare;
			gdouble       deep;

			if (is == NULL)
				continue;
			for (k = 0; k < is->n; k++)
				now[is->soils[k]] += (gdouble) is->layers[k].mass / MG;
			_lrg_ground_core_make_bare (self, tile->x * TILE + (gint) (i % TILE), tile->z * TILE + (gint) (i / TILE), &bare, &deep);
			for (k = 0; k < bare.n; k++)
				before[bare.soils[k]] += (gdouble) bare.layers[k].mass / MG;
		}
	}
}

gboolean
_lrg_ground_change_shape (LrgGround       *self,
                          LrgGroundShape  *shape,
                          GError         **error)
{
	g_autoptr(LrgGroundShape) before = self->shape != NULL ? g_object_ref (self->shape) : NULL;
	guint                     a = 0;
	guint                     b = 0;

	if (!lrg_ground_set_shape (self, shape, error))
		return FALSE;
	for (;;)
	{
		const ShapeTile *was = before != NULL && a < before->tiles->len ? g_ptr_array_index (before->tiles, a) : NULL;
		const ShapeTile *is = shape != NULL && b < shape->tiles->len ? g_ptr_array_index (shape->tiles, b) : NULL;

		if (was == NULL && is == NULL)
			return TRUE;
		if (was != NULL && is != NULL && (was->z != is->z || was->x != is->x))
		{
			if (was->z < is->z || (was->z == is->z && was->x < is->x))
				is = NULL;
			else
				was = NULL;
		}
		a += was != NULL ? 1u : 0u;
		b += is != NULL ? 1u : 0u;
		if (was != is)
			(void) _lrg_ground_core_need_column (self, (is != NULL ? is : was)->x * TILE, (is != NULL ? is : was)->z * TILE);
	}
}

LrgGroundShape *
lrg_ground_get_shape (LrgGround *self)
{
	g_return_val_if_fail (LRG_IS_GROUND (self), NULL);
	return self->shape;
}

/* ==== the brush ==== */

void
lrg_ground_brush_init (LrgGroundBrush *brush)
{
	g_return_if_fail (brush != NULL);
	memset (brush, 0, sizeof *brush);
	brush->mode = LRG_GROUND_BRUSH_RAISE;
	brush->radius = 1.0;
	brush->strength = 0.5;
	brush->depth = 0.1;
	brush->soil = LRG_GROUND_SOIL_LOAM;
}

/* mg in @thick m of a soil as it is by nature */
static gint64
weigh (const LrgGround *self,
       guint            soil,
       gdouble          thick)
{
	return (gint64) floor (thick * self->area * self->soils[soil].density * MG + 0.5);
}

/* Lays @thick m of a soil on a column, as firm as it is by nature.  Where four others lie it is
 * more of the one on top. */
static void
lay (LrgGround *self,
     Column    *c,
     guint      soil,
     gdouble    thick)
{
	gint64 mass;

	if (c->n == 0 || c->soils[c->n - 1u] != soil)
	{
		if (_lrg_ground_core_make_room (self, c) && (c->n == 0 || c->soils[c->n - 1u] != soil))
		{
			mass = weigh (self, soil, thick);
			if (mass <= 0)
				return;
			c->soils[c->n] = (guint8) soil;
			c->layers[c->n].mass = mass;
			c->layers[c->n].thickness = (gfloat) thick;
			c->layers[c->n].borne = 0.0f;
			c->n++;
			return;
		}
		soil = c->soils[c->n - 1u];
	}
	mass = weigh (self, soil, thick);
	if (mass > 0)
		_lrg_ground_core_thicken (&c->layers[c->n - 1u], mass, thick, 0.0);
}

/* Takes @thick m off the top, down to the floor. */
static void
cut (Column  *c,
     gdouble  thick)
{
	while (c->n > 0 && thick > 0.0)
	{
		const Layer *layer = &c->layers[c->n - 1u];
		const gdouble has = layer->thickness;
		const gint64 mass = thick >= has ? layer->mass : (gint64) ((gdouble) layer->mass * thick / has);

		if (mass > 0)
			_lrg_ground_core_take (c, c->n - 1u, mass);
		thick -= has;
	}
}

/* Presses the top down by @thick m; what gets no tighter goes.  It has borne then what
 * presses it that far. */
static void
press (LrgGround *self,
       Column    *c,
       gdouble    thick,
       gdouble    width)
{
	guint i;

	for (i = c->n; i-- > 0u && thick > 0.0;)
	{
		Layer               *layer = &c->layers[i];
		const LrgGroundSoil *soil = &self->soils[c->soils[i]];
		const gdouble        now = layer->thickness;
		const gdouble        least = (gdouble) layer->mass / (MG * self->area * soil->tightest);
		const gdouble        then = MAX (now - thick, least);
		const gdouble        was = lrg_ground_soil_get_sinkage (soil, width, layer->borne);
		/* as in sink() of lrg-ground.c */
		const gdouble        first = 0.5 * (now + sqrt (now * now + 4.0 * now * was));
		gdouble              bears;

		if (!(then < now))
			continue;
		bears = (soil->k_c / MAX (width, 1e-3) + soil->k_phi) * lrg_det_pow (first * first / then - first, soil->n);
		layer->borne = (gfloat) CLAMP (bears, (gdouble) layer->borne, 1e30);
		layer->thickness = (gfloat) then;
		thick -= now - then;
	}
	cut (c, thick);
}

/* Makes the top @thick m of a column this soil: only what is not yet. */
static void
paint (LrgGround *self,
       Column    *c,
       guint      soil,
       gdouble    thick)
{
	gdouble went = 0.0;
	guint   i = c->n;

	while (i > 0 && c->soils[i - 1u] == soil)
		thick -= c->layers[--i].thickness;
	while (i > 0 && thick > LEAST)
	{
		const gdouble has = c->layers[i - 1u].thickness;
		/* a sliver is not worth a layer; and there is room for four */
		const gboolean all = has - thick < 0.01 || (i == c->n && c->n == LAYERS);
		const gdouble goes = all ? has : thick;
		const gint64  mass = all ? c->layers[i - 1u].mass : (gint64) ((gdouble) c->layers[i - 1u].mass * goes / has);

		_lrg_ground_core_take (c, i - 1u, mass);
		went += goes;
		thick -= goes;
		i--;
	}
	if (went > 0.0)
		lay (self, c, soil, went);
}

/* The mean height round each column of @n[0] by @n[1] from @low on, @reach columns to each side */
static gdouble *
find_means (LrgGround   *self,
            const gint  *low,
            const guint *n,
            guint        reach)
{
	const gsize         wide = n[0] + 2u * (gsize) reach;
	const gsize         high = n[1] + 2u * (gsize) reach;
	g_autofree gdouble *sums = g_new0 (gdouble, (wide + 1u) * (high + 1u));
	gdouble            *means = g_new (gdouble, (gsize) n[0] * n[1]);
	const gsize         side = 2u * (gsize) reach + 1u;
	gsize               x;
	gsize               z;

	for (z = 0; z < high; z++)
	{
		gdouble row = 0.0;

		for (x = 0; x < wide; x++)
		{
			Column spare;

			row += _lrg_ground_core_get_top (_lrg_ground_core_see_column (self, low[0] - (gint) reach + (gint) x, low[1] - (gint) reach + (gint) z, &spare));
			sums[(z + 1u) * (wide + 1u) + x + 1u] = sums[z * (wide + 1u) + x + 1u] + row;
		}
	}
	for (z = 0; z < n[1]; z++)
		for (x = 0; x < n[0]; x++)
			means[z * n[0] + x] = (sums[(z + side) * (wide + 1u) + x + side] - sums[z * (wide + 1u) + x + side] -
			                       sums[(z + side) * (wide + 1u) + x] + sums[z * (wide + 1u) + x]) / (gdouble) (side * side);
	return means;
}

/* Puts what was done to a column in the books */
static void
write_down (LrgGround    *self,
            const Column *before,
            const Column *after)
{
	gint64 more[SOILS] = { 0 };
	guint  i;

	for (i = 0; i < before->n; i++)
		more[before->soils[i]] -= before->layers[i].mass;
	for (i = 0; i < after->n; i++)
		more[after->soils[i]] += after->layers[i].mass;
	for (i = 0; i < SOILS; i++)
	{
		if (more[i] > 0)
			self->books[i].added += more[i];
		else
			self->books[i].taken -= more[i];
		self->books[i].present += more[i];
	}
}

guint
lrg_ground_dab (LrgGround            *self,
                const LrgGroundBrush *brush,
                gdouble               x,
                gdouble               z)
{
	g_autofree gdouble *means = NULL;
	gdouble             strength;
	gdouble             radius;
	gint                low[2];
	gint                high[2];
	guint               n[2];
	guint               changed = 0;
	guint               i;
	gint                ix;
	gint                iz;

	g_return_val_if_fail (LRG_IS_GROUND (self), 0);
	g_return_val_if_fail (brush != NULL, 0);
	if (!(fabs (x) <= FARTHEST) || !(fabs (z) <= FARTHEST) || !(brush->radius > 0.0) || !(brush->strength > 0.0) || !isfinite (brush->height))
		return 0;
	/* what the weather did is not to be taken for nature */
	if (self->weather != NULL)
		return 0;
	if ((brush->mode == LRG_GROUND_BRUSH_RAISE || brush->mode == LRG_GROUND_BRUSH_POUR || brush->mode == LRG_GROUND_BRUSH_PAINT) &&
	    (brush->soil >= self->n_soils || !(brush->depth > 0.0)))
		return 0;
	if (brush->mode == LRG_GROUND_BRUSH_DIG && !(brush->depth > 0.0))
		return 0;
	strength = MIN (brush->strength, 1.0);
	radius = CLAMP (brush->radius, 0.75 * self->cell, 128.0 * self->cell);
	low[0] = _lrg_ground_core_get_nearest (self, x - radius);
	low[1] = _lrg_ground_core_get_nearest (self, z - radius);
	high[0] = _lrg_ground_core_get_nearest (self, x + radius);
	high[1] = _lrg_ground_core_get_nearest (self, z + radius);
	if (brush->mode == LRG_GROUND_BRUSH_POUR)
	{
		const gdouble kg = MIN (brush->depth, 100.0) * strength * 0.5 * G_PI * radius * radius * self->soils[brush->soil].loose;

		for (i = 0; i < 2u; i++)
			if (brush->high[i] > brush->low[i] && ((i == 0 ? x : z) < brush->low[i] || (i == 0 ? x : z) > brush->high[i]))
				return 0;
		if (!(lrg_ground_pour (self, x, z, radius, brush->soil, kg) > 0.0))
			return 0;
		return (guint) (high[0] - low[0] + 1) * (guint) (high[1] - low[1] + 1);
	}
	for (i = 0; i < 2u; i++)
		if (brush->high[i] > brush->low[i])
		{
			low[i] = MAX (low[i], _lrg_ground_core_get_nearest (self, brush->low[i]));
			high[i] = MIN (high[i], _lrg_ground_core_get_nearest (self, brush->high[i]));
			if (low[i] > high[i])
				return 0;
		}
	n[0] = (guint) (high[0] - low[0] + 1);
	n[1] = (guint) (high[1] - low[1] + 1);
	if (brush->mode == LRG_GROUND_BRUSH_SMOOTH)
		means = find_means (self, low, n, (guint) CLAMP (radius / (4.0 * self->cell), 1.0, 16.0));
	for (iz = low[1]; iz <= high[1]; iz++)
		for (ix = low[0]; ix <= high[0]; ix++)
		{
			const gdouble dx = ix * self->cell - x;
			const gdouble dz = iz * self->cell - z;
			const gdouble in = 1.0 - (dx * dx + dz * dz) / (radius * radius);
			/* round on top and without an edge */
			const gdouble share = in * in * (3.0 - 2.0 * in) * strength;
			Column        spare;
			Column        c;
			gdouble       over = 0.0;
			gdouble       deep;

			if (in <= 0.0)
				continue;
			/* made beside it: a tile is only made for what is another then */
			spare = *_lrg_ground_core_see_column (self, ix, iz, &c);
			c = spare;
			switch (brush->mode)
			{
			case LRG_GROUND_BRUSH_RAISE:
				lay (self, &c, brush->soil, MIN (brush->depth, 100.0) * share);
				break;
			case LRG_GROUND_BRUSH_DIG:
				cut (&c, brush->depth * share);
				break;
			case LRG_GROUND_BRUSH_PAINT:
				paint (self, &c, brush->soil, brush->depth * strength * MIN (RIM * in, 1.0));
				break;
			case LRG_GROUND_BRUSH_FLATTEN:
				over = (_lrg_ground_core_get_top (&c) - brush->height) * MIN (RIM * in, 1.0) * strength;
				if (over > LEAST)
					press (self, &c, over, 2.0 * radius);
				break;
			case LRG_GROUND_BRUSH_SMOOTH:
				over = (_lrg_ground_core_get_top (&c) - means[(gsize) (iz - low[1]) * n[0] + (gsize) (ix - low[0])]) * share;
				if (over > LEAST)
					cut (&c, over);
				break;
			case LRG_GROUND_BRUSH_RESTORE:
				_lrg_ground_core_make_bare (self, ix, iz, &c, &deep);
				break;
			case LRG_GROUND_BRUSH_POUR:
			default:
				return 0;
			}
			/* a hole is filled with what is there; nothing is filled on rock but with the brush's */
			if (over < -LEAST)
				lay (self, &c, c.n > 0 ? c.soils[c.n - 1u] : MIN (brush->soil, self->n_soils - 1u), MIN (-over, 100.0));
			if (is_same (&c, &spare))
				continue;
			write_down (self, &spare, &c);
			/* its height by nature stays */
			c.natural = spare.natural;
			*_lrg_ground_core_need_column (self, ix, iz) = c;
			_lrg_ground_core_touch (self, ix, iz);
			changed++;
		}
	return changed;
}
