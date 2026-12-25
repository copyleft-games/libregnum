/* lrg-voxel-wetness.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The state of a wet voxel world and the map its shader reads.
 *
 * The map is one float texture.  Its upper part is a square of SIDE x SIDE
 * columns around the eye, wrapped round: the column (x, z) is the texel
 * (x mod SIDE, z mod SIDE), so walking on replaces a strip and moves
 * nothing.  A texel holds the height rain falls down to and the colour of
 * the block there.  Under it is a texel for each tile of the atlas, saying
 * how it takes water.
 *
 * Columns are kept by chunk: a slot knows which chunk column it holds and
 * whether that is out of date.  A few slots are looked at in each update,
 * the nearest first; until then a slot keeps what it had, or counts as open
 * when it held another chunk.
 */

#include "config.h"
#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include "lrg-voxel-wetness.h"
#include "lrg-voxel-wetness-private.h"
#include "lrg-voxel-private.h"
#include "lrg-voxel-surface-glsl-private.h"
#include "../lrg-log.h"

/* chunks across the map, a power of two; the shader's coordinates are folded
 * at 1024 voxels, which SIDE has to divide */
#define SLOTS (8)
#define SIDE  (SLOTS * LRG_VOXEL_CHUNK_SIZE)
/* how many chunks above and below the eye's are looked through */
#define WINDOW (4)
/* the height of a column with nothing in it */
#define NOTHING (-1.0e6f)
/* a box block lets rain through when it covers less of its cell */
#define COVERS (0.5f)
/* coordinates beyond this are ignored */
#define COORD_LIMIT (1073741824.0)

typedef struct
{
	gint     cx;
	gint     cz;
	gboolean used;       /* it holds (cx, cz) */
	gboolean stale;      /* to be looked at again */
	gboolean upload;     /* the texture does not have it yet */
} Slot;

/* how a block meets the rain */
typedef struct
{
	gfloat top;          /* where it stops in the cell, 0: it does not */
	gfloat color;        /* packed 0xRRGGBB, exact in a float */
} Cover;

typedef struct
{
	gfloat porosity;
	gfloat puddles;
} Take;

struct _LrgVoxelWetness
{
	GObject          parent_instance;

	LrgVoxelWorld   *world;
	gulong           signals[3];
	GHashTable      *takes;         /* GUINT id -> Take* */

	gfloat           wetness;
	gfloat           puddles;
	gfloat           rain;
	gfloat           seconds;       /* folded: the rings' clock */
	gfloat           soak_time;
	gfloat           fill_time;
	gfloat           dry_time;
	gfloat           zenith[3];     /* linear */
	gfloat           horizon[3];
	gboolean         ripples;
	gboolean         reflections;
	guint            budget;

	Slot             slots[SLOTS * SLOTS];
	gint             eye[3];        /* the eye's chunk */
	gboolean         has_eye;
	gfloat          *texels;        /* SIDE x SIDE x 4 */

	/* per block id, made for one revision of the registry */
	Cover           *covers;
	guint            n_covers;
	guint64          revision;
	gboolean         covers_ready;
	gboolean         tiles_stale;   /* the texture's part for the tiles */

	guint            texture;
	guint            tile_rows;
};

G_DEFINE_FINAL_TYPE (LrgVoxelWetness, lrg_voxel_wetness, G_TYPE_OBJECT)

/* ==========================================================================
 * Blocks
 * ========================================================================== */

/* The mean colour of each tile of the atlas, 0 .. 255 as displayed, 3 a
 * tile; clear texels do not count.  NULL without an atlas. */
static gfloat *
tile_colors (LrgVoxelBlockRegistry *registry,
             guint                 *out_count)
{
	const gchar *path;
	guint        tx;
	guint        ty;
	gfloat      *out;
	Image       *img;
	const guint8 *px;
	gint         tw;
	gint         th;
	guint        t;
	g_autoptr(GrlImage) image = NULL;

	*out_count = 0;
	path = lrg_voxel_block_registry_get_atlas (registry, &tx, &ty);
	if (path == NULL || tx == 0 || ty == 0)
		return NULL;
	image = grl_image_new_from_file (path);
	if (image == NULL || !grl_image_is_valid (image))
		return NULL;
	img = (Image *) grl_image_get_handle (image);
	ImageFormat (img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
	tw = img->width / (gint) tx;
	th = img->height / (gint) ty;
	if (tw <= 0 || th <= 0)
		return NULL;
	px = (const guint8 *) img->data;
	out = g_new0 (gfloat, (gsize) tx * ty * 3);
	for (t = 0; t < tx * ty; t++)
	{
		const guint8 *tile = px + ((gsize) (t / tx) * (gsize) th * (gsize) img->width + (gsize) (t % tx) * (gsize) tw) * 4;
		gfloat sum[3] = { 0.0f, 0.0f, 0.0f };
		gfloat n = 0.0f;
		gint   x;
		gint   y;
		guint  k;

		for (y = 0; y < th; y++)
			for (x = 0; x < tw; x++)
			{
				const guint8 *c = tile + ((gsize) y * (gsize) img->width + (gsize) x) * 4;

				if (c[3] < 128)
					continue;
				for (k = 0; k < 3; k++)
					sum[k] += (gfloat) c[k];
				n += 1.0f;
			}
		for (k = 0; k < 3; k++)
			out[t * 3 + k] = (n > 0.0f) ? sum[k] / n : 128.0f;
	}
	*out_count = tx * ty;
	return out;
}

/* Where rain stops in a cell with block @e, 0 when it falls through: the
 * rule of LrgVoxelWeatherFx, but a post or a fence does not keep a whole
 * voxel of street dry. */
static gfloat
cover_top (const LrgVoxelBlockEntry *e)
{
	gfloat top = 0.0f;
	guint  covered = 0;
	guint  at;
	guint  i;

	if (e->fluid)
		return 1.0f;
	if (e->mode == LRG_VOXEL_RENDER_INVISIBLE || !e->collidable || e->shape == LRG_VOXEL_SHAPE_CROSS)
		return 0.0f;
	if (e->shape != LRG_VOXEL_SHAPE_BOXES || e->n_boxes == 0)
		return 1.0f;
	/* seen from above: a grid of 8 x 8 points, as boxes may lie over each
	 * other (a lamp on its socket under its lid) */
	for (at = 0; at < 64; at++)
	{
		gfloat   x = ((gfloat) (at % 8) + 0.5f) / 8.0f;
		gfloat   z = ((gfloat) (at / 8) + 0.5f) / 8.0f;
		gboolean under = FALSE;

		for (i = 0; i < e->n_boxes; i++)
		{
			const LrgVoxelBox *b = &e->boxes[i];

			top = MAX (top, b->max[1]);
			under = under || (x > b->min[0] && x < b->max[0] && z > b->min[2] && z < b->max[2]);
		}
		covered += under ? 1 : 0;
	}
	return ((gfloat) covered / 64.0f >= COVERS) ? top : 0.0f;
}

/* Makes the table of blocks for the registry as it is now. */
static void
ensure_covers (LrgVoxelWetness *self)
{
	LrgVoxelBlockRegistry    *registry = lrg_voxel_world_get_registry (self->world);
	const LrgVoxelBlockEntry *e;
	g_autofree gfloat        *colors = NULL;
	guint n_colors;
	guint n;
	guint i;

	if (registry == NULL)
		return;
	if (self->covers_ready && lrg_voxel_block_registry_get_revision (registry) == self->revision)
		return;
	self->covers_ready = TRUE;
	self->revision = lrg_voxel_block_registry_get_revision (registry);
	self->tiles_stale = TRUE;
	e = lrg_voxel_block_registry_peek_entries (registry, &n);
	colors = tile_colors (registry, &n_colors);
	self->covers = g_renew (Cover, self->covers, MAX (n, 1u));
	self->n_covers = n;
	for (i = 0; i < n; i++)
	{
		guint  tile = e[i].tiles[LRG_VOXEL_FACE_POS_X];
		guint  packed = 0;
		guint  k;

		self->covers[i].top = (i == LRG_VOXEL_AIR) ? 0.0f : cover_top (&e[i]);
		for (k = 0; k < 3; k++)
		{
			gfloat c = (gfloat) e[i].color[k];

			if (tile < n_colors)
				c *= colors[tile * 3 + k] / 255.0f;
			packed = (packed << 8) | (guint) CLAMP (c, 0.0f, 255.0f);
		}
		self->covers[i].color = (gfloat) packed;
	}
	for (i = 0; i < SLOTS * SLOTS; i++)
		self->slots[i].stale = TRUE;
}

/* ==========================================================================
 * Columns
 * ========================================================================== */

static inline guint
slot_of (gint cx,
         gint cz)
{
	return (guint) (cz & (SLOTS - 1)) * SLOTS + (guint) (cx & (SLOTS - 1));
}

static void
on_chunk (LrgVoxelWorld *world,
          gint           cx,
          gint           cy,
          gint           cz,
          gpointer       user_data)
{
	LrgVoxelWetness *self = user_data;
	Slot            *s = &self->slots[slot_of (cx, cz)];

	(void) world;
	(void) cy;
	if (s->used && s->cx == cx && s->cz == cz)
		s->stale = TRUE;
}

/* Looks down the columns of slot @s, from the top of the window. */
static void
scan (LrgVoxelWetness *self,
      Slot            *s)
{
	gfloat *row = self->texels +
	              ((gsize) (s->cz & (SLOTS - 1)) * SIDE + (gsize) (s->cx & (SLOTS - 1))) * LRG_VOXEL_CHUNK_SIZE * 4;
	gboolean found[LRG_VOXEL_CHUNK_SIZE * LRG_VOXEL_CHUNK_SIZE] = { FALSE };
	guint    left = LRG_VOXEL_CHUNK_SIZE * LRG_VOXEL_CHUNK_SIZE;
	gint     cy;
	guint    x;
	guint    z;

	for (z = 0; z < LRG_VOXEL_CHUNK_SIZE; z++)
		for (x = 0; x < LRG_VOXEL_CHUNK_SIZE; x++)
		{
			row[((gsize) z * SIDE + x) * 4] = NOTHING;
			row[((gsize) z * SIDE + x) * 4 + 1] = 0.0f;
		}
	for (cy = self->eye[1] + WINDOW; cy >= self->eye[1] - WINDOW && left > 0; cy--)
	{
		LrgVoxelChunk *chunk = lrg_voxel_world_get_chunk (self->world, s->cx, cy, s->cz);

		if (chunk == NULL || lrg_voxel_chunk_is_empty (chunk))
			continue;
		for (z = 0; z < LRG_VOXEL_CHUNK_SIZE; z++)
			for (x = 0; x < LRG_VOXEL_CHUNK_SIZE; x++)
			{
				gfloat *t = row + ((gsize) z * SIDE + x) * 4;
				guint   y;

				if (found[z * LRG_VOXEL_CHUNK_SIZE + x])
					continue;
				for (y = LRG_VOXEL_CHUNK_SIZE; y > 0; y--)
				{
					guint16 id = lrg_voxel_chunk_get (chunk, x, y - 1, z);

					if (id >= self->n_covers || self->covers[id].top <= 0.0f)
						continue;
					t[0] = (gfloat) (cy * LRG_VOXEL_CHUNK_SIZE + (gint) y - 1) + self->covers[id].top;
					t[1] = self->covers[id].color;
					found[z * LRG_VOXEL_CHUNK_SIZE + x] = TRUE;
					left--;
					break;
				}
			}
	}
	s->stale = FALSE;
	s->upload = TRUE;
}

guint
lrg_voxel_wetness_update (LrgVoxelWetness *self,
                          gdouble          eye_x,
                          gdouble          eye_y,
                          gdouble          eye_z)
{
	gdouble size;
	gint    c[3];
	guint   waiting = 0;
	guint   done;
	guint   i;
	gint    dx;
	gint    dz;

	g_return_val_if_fail (LRG_IS_VOXEL_WETNESS (self), 0);

	if (self->wetness <= 0.0f && self->puddles <= 0.0f)
		return 0;
	size = (gdouble) lrg_voxel_world_get_voxel_size (self->world) * LRG_VOXEL_CHUNK_SIZE;
	if (!isfinite (eye_x) || !isfinite (eye_y) || !isfinite (eye_z) || fabs (eye_x) > COORD_LIMIT ||
	    fabs (eye_y) > COORD_LIMIT || fabs (eye_z) > COORD_LIMIT)
		return 0;
	c[0] = (gint) floor (eye_x / size);
	c[1] = (gint) floor (eye_y / size);
	c[2] = (gint) floor (eye_z / size);
	ensure_covers (self);
	if (self->texels == NULL)
		self->texels = g_new0 (gfloat, (gsize) SIDE * SIDE * 4);

	/* 1. the slots hold the chunks around the eye; one that has to hold
	 * another chunk is open until it was looked at */
	if (!self->has_eye || memcmp (c, self->eye, sizeof (c)) != 0)
	{
		gboolean higher = !self->has_eye || c[1] != self->eye[1];

		memcpy (self->eye, c, sizeof (c));
		self->has_eye = TRUE;
		for (dz = -SLOTS / 2; dz < SLOTS / 2; dz++)
			for (dx = -SLOTS / 2; dx < SLOTS / 2; dx++)
			{
				Slot *s = &self->slots[slot_of (c[0] + dx, c[2] + dz)];

				if (s->used && s->cx == c[0] + dx && s->cz == c[2] + dz)
				{
					/* another window: another block may be the top */
					s->stale = s->stale || higher;
					continue;
				}
				s->cx = c[0] + dx;
				s->cz = c[2] + dz;
				s->used = TRUE;
				s->stale = TRUE;
				s->upload = TRUE;
				for (i = 0; i < LRG_VOXEL_CHUNK_SIZE * LRG_VOXEL_CHUNK_SIZE; i++)
				{
					gfloat *t = self->texels +
					            (((gsize) (s->cz & (SLOTS - 1)) * LRG_VOXEL_CHUNK_SIZE + i / LRG_VOXEL_CHUNK_SIZE) * SIDE +
					             (gsize) (s->cx & (SLOTS - 1)) * LRG_VOXEL_CHUNK_SIZE + i % LRG_VOXEL_CHUNK_SIZE) * 4;

					t[0] = NOTHING;
					t[1] = 0.0f;
				}
			}
	}

	/* 2. the nearest that are out of date */
	for (done = 0; done < self->budget; done++)
	{
		Slot *best = NULL;
		gint  least = G_MAXINT;

		for (i = 0; i < SLOTS * SLOTS; i++)
		{
			Slot *s = &self->slots[i];
			gint  d = (s->cx - c[0]) * (s->cx - c[0]) + (s->cz - c[2]) * (s->cz - c[2]);

			if (s->stale && s->used && d < least)
			{
				best = s;
				least = d;
			}
		}
		if (best == NULL)
			break;
		scan (self, best);
	}
	for (i = 0; i < SLOTS * SLOTS; i++)
		waiting += self->slots[i].stale ? 1 : 0;
	return waiting;
}

gboolean
lrg_voxel_wetness_get_cover (LrgVoxelWetness *self,
                             gint             x,
                             gint             z,
                             gfloat          *out_height)
{
	gint        cx = (gint) floor ((gdouble) x / LRG_VOXEL_CHUNK_SIZE);
	gint        cz = (gint) floor ((gdouble) z / LRG_VOXEL_CHUNK_SIZE);
	const Slot *s;

	g_return_val_if_fail (LRG_IS_VOXEL_WETNESS (self), FALSE);

	s = &self->slots[slot_of (cx, cz)];
	if (self->texels == NULL || !s->used || s->stale || s->cx != cx || s->cz != cz)
		return FALSE;
	if (out_height != NULL)
		*out_height = self->texels[((gsize) (z & (SIDE - 1)) * SIDE + (gsize) (x & (SIDE - 1))) * 4];
	return TRUE;
}

/* ==========================================================================
 * GPU
 * ========================================================================== */

/* one texel for each tile: how the blocks that show it take water */
static gfloat *
tile_texels (LrgVoxelWetness *self,
             guint            rows)
{
	LrgVoxelBlockRegistry    *registry = lrg_voxel_world_get_registry (self->world);
	const LrgVoxelBlockEntry *e;
	gfloat         *out = g_new0 (gfloat, (gsize) SIDE * rows * 4);
	gsize           room = (gsize) SIDE * rows;
	GHashTableIter  iter;
	gpointer        key;
	gpointer        value;
	guint           n;

	e = lrg_voxel_block_registry_peek_entries (registry, &n);
	g_hash_table_iter_init (&iter, self->takes);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		const Take *take = value;
		guint       id = GPOINTER_TO_UINT (key);
		guint       i;

		if (id >= n)
			continue;
		for (i = 0; i < 6u + e[id].n_boxes; i++)
		{
			gint tile = (i < 6) ? (gint) e[id].tiles[i] : e[id].boxes[i - 6].tile;

			if (tile < 0 || (gsize) tile >= room || tile == LRG_VOXEL_BLOCK_NO_TILE)
				continue;
			out[tile * 4] = MAX (out[tile * 4], take->porosity);
			out[tile * 4 + 1] = MAX (out[tile * 4 + 1], take->puddles);
		}
	}
	return out;
}

void
_lrg_voxel_wetness_release_gpu (LrgVoxelWetness *self)
{
	if (self->texture != 0 && IsWindowReady ())
		rlUnloadTexture (self->texture);
	self->texture = 0;
}

gboolean
_lrg_voxel_wetness_get_view (LrgVoxelWetness     *self,
                             LrgVoxelWetnessView *out)
{
	guint tx = 0;
	guint ty = 0;
	guint rows;
	guint i;

	if ((self->wetness <= 0.0f && self->puddles <= 0.0f) || self->texels == NULL || !IsWindowReady ())
		return FALSE;
	ensure_covers (self);
	lrg_voxel_block_registry_get_atlas (lrg_voxel_world_get_registry (self->world), &tx, &ty);
	rows = (tx * ty + SIDE) / SIDE;

	/* everything, for a new texture or an atlas of another size */
	if (self->texture == 0 || rows != self->tile_rows)
	{
		_lrg_voxel_wetness_release_gpu (self);
		self->texture = rlLoadTexture (NULL, SIDE, (gint) (SIDE + rows), RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, 1);
		if (self->texture == 0)
			return FALSE;
		rlTextureParameters (self->texture, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_NEAREST);
		rlTextureParameters (self->texture, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_NEAREST);
		self->tile_rows = rows;
		self->tiles_stale = TRUE;
		for (i = 0; i < SLOTS * SLOTS; i++)
			self->slots[i].upload = TRUE;
	}
	if (self->tiles_stale)
	{
		g_autofree gfloat *tiles = tile_texels (self, rows);

		rlUpdateTexture (self->texture, 0, SIDE, SIDE, (gint) rows, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, tiles);
		self->tiles_stale = FALSE;
	}
	for (i = 0; i < SLOTS * SLOTS; i++)
	{
		gfloat block[LRG_VOXEL_CHUNK_SIZE * LRG_VOXEL_CHUNK_SIZE * 4];
		guint  sx = i % SLOTS;
		guint  sz = i / SLOTS;
		guint  z;

		if (!self->slots[i].upload)
			continue;
		for (z = 0; z < LRG_VOXEL_CHUNK_SIZE; z++)
			memcpy (block + (gsize) z * LRG_VOXEL_CHUNK_SIZE * 4,
			        self->texels + ((gsize) (sz * LRG_VOXEL_CHUNK_SIZE + z) * SIDE + sx * LRG_VOXEL_CHUNK_SIZE) * 4,
			        sizeof (gfloat) * LRG_VOXEL_CHUNK_SIZE * 4);
		rlUpdateTexture (self->texture, (gint) (sx * LRG_VOXEL_CHUNK_SIZE), (gint) (sz * LRG_VOXEL_CHUNK_SIZE),
		                 LRG_VOXEL_CHUNK_SIZE, LRG_VOXEL_CHUNK_SIZE, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32, block);
		self->slots[i].upload = FALSE;
	}

	memset (out, 0, sizeof (*out));
	out->texture = self->texture;
	out->on = LRG_VOXEL_SURFACE_WET | (self->ripples ? LRG_VOXEL_SURFACE_RIPPLES : 0) |
	          (self->reflections ? LRG_VOXEL_SURFACE_MIRROR : 0);
	out->wetness = self->wetness;
	out->puddles = self->puddles;
	out->rain = self->rain;
	out->side = (gfloat) SIDE;
	out->reach = (gfloat) (SIDE / 2 - LRG_VOXEL_CHUNK_SIZE);
	out->seconds = self->seconds;
	memcpy (out->zenith, self->zenith, sizeof (out->zenith));
	memcpy (out->horizon, self->horizon, sizeof (out->horizon));
	return TRUE;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_voxel_wetness_dispose (GObject *object)
{
	LrgVoxelWetness *self = LRG_VOXEL_WETNESS (object);
	guint            i;

	for (i = 0; i < G_N_ELEMENTS (self->signals); i++)
	{
		if (self->world != NULL && self->signals[i] != 0)
			g_signal_handler_disconnect (self->world, self->signals[i]);
		self->signals[i] = 0;
	}
	_lrg_voxel_wetness_release_gpu (self);
	g_clear_object (&self->world);

	G_OBJECT_CLASS (lrg_voxel_wetness_parent_class)->dispose (object);
}

static void
lrg_voxel_wetness_finalize (GObject *object)
{
	LrgVoxelWetness *self = LRG_VOXEL_WETNESS (object);

	g_clear_pointer (&self->takes, g_hash_table_unref);
	g_free (self->texels);
	g_free (self->covers);

	G_OBJECT_CLASS (lrg_voxel_wetness_parent_class)->finalize (object);
}

static void
lrg_voxel_wetness_class_init (LrgVoxelWetnessClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_voxel_wetness_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_voxel_wetness_finalize;
}

static void
lrg_voxel_wetness_init (LrgVoxelWetness *self)
{
	self->takes = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_free);
	self->soak_time = 20.0f;
	self->fill_time = 90.0f;
	self->dry_time = 240.0f;
	self->ripples = TRUE;
	self->reflections = TRUE;
	self->budget = 2;
}

LrgVoxelWetness *
lrg_voxel_wetness_new (LrgVoxelWorld *world)
{
	static const gchar *const names[] = { "chunk-changed", "chunk-loaded", "chunk-unloaded" };
	LrgVoxelWetness *self;
	guint            i;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), NULL);

	self = g_object_new (LRG_TYPE_VOXEL_WETNESS, NULL);
	self->world = g_object_ref (world);
	for (i = 0; i < G_N_ELEMENTS (names); i++)
		self->signals[i] = g_signal_connect (world, names[i], G_CALLBACK (on_chunk), self);
	return self;
}

LrgVoxelWorld *
lrg_voxel_wetness_get_world (LrgVoxelWetness *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WETNESS (self), NULL);

	return self->world;
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

/* 0 .. 1, and 0 for what is no number */
static gfloat
share (gfloat v)
{
	return isfinite (v) ? CLAMP (v, 0.0f, 1.0f) : 0.0f;
}

void
lrg_voxel_wetness_set_block (LrgVoxelWetness *self,
                             guint16          id,
                             gfloat           porosity,
                             gfloat           puddles)
{
	Take *take;

	g_return_if_fail (LRG_IS_VOXEL_WETNESS (self));
	g_return_if_fail (id != LRG_VOXEL_AIR);

	porosity = share (porosity);
	puddles = share (puddles);
	self->tiles_stale = TRUE;
	if (porosity <= 0.0f && puddles <= 0.0f)
	{
		g_hash_table_remove (self->takes, GUINT_TO_POINTER ((guint) id));
		return;
	}
	take = g_new (Take, 1);
	take->porosity = porosity;
	take->puddles = puddles;
	g_hash_table_insert (self->takes, GUINT_TO_POINTER ((guint) id), take);
}

gboolean
lrg_voxel_wetness_get_block (LrgVoxelWetness *self,
                             guint16          id,
                             gfloat          *out_porosity,
                             gfloat          *out_puddles)
{
	const Take *take;

	g_return_val_if_fail (LRG_IS_VOXEL_WETNESS (self), FALSE);

	take = g_hash_table_lookup (self->takes, GUINT_TO_POINTER ((guint) id));
	if (out_porosity != NULL)
		*out_porosity = (take != NULL) ? take->porosity : 0.0f;
	if (out_puddles != NULL)
		*out_puddles = (take != NULL) ? take->puddles : 0.0f;
	return take != NULL;
}

void
lrg_voxel_wetness_clear_blocks (LrgVoxelWetness *self)
{
	g_return_if_fail (LRG_IS_VOXEL_WETNESS (self));

	g_hash_table_remove_all (self->takes);
	self->tiles_stale = TRUE;
}

void
lrg_voxel_wetness_set_state (LrgVoxelWetness *self,
                             gfloat           wetness,
                             gfloat           puddles,
                             gfloat           rain)
{
	g_return_if_fail (LRG_IS_VOXEL_WETNESS (self));

	self->wetness = share (wetness);
	self->puddles = share (puddles);
	self->rain = share (rain);
}

void
lrg_voxel_wetness_get_state (LrgVoxelWetness *self,
                             gfloat          *out_wetness,
                             gfloat          *out_puddles,
                             gfloat          *out_rain)
{
	g_return_if_fail (LRG_IS_VOXEL_WETNESS (self));

	if (out_wetness != NULL)
		*out_wetness = self->wetness;
	if (out_puddles != NULL)
		*out_puddles = self->puddles;
	if (out_rain != NULL)
		*out_rain = self->rain;
}

void
lrg_voxel_wetness_set_times (LrgVoxelWetness *self,
                             gfloat           soak,
                             gfloat           fill,
                             gfloat           dry)
{
	g_return_if_fail (LRG_IS_VOXEL_WETNESS (self));

	self->soak_time = isfinite (soak) ? MAX (soak, 0.01f) : 20.0f;
	self->fill_time = isfinite (fill) ? MAX (fill, 0.01f) : 90.0f;
	self->dry_time = isfinite (dry) ? MAX (dry, 0.01f) : 240.0f;
}

/* @now on its way to @want: up at @up a second, down at @down */
static gfloat
towards (gfloat now,
         gfloat want,
         gfloat up,
         gfloat down)
{
	return (now < want) ? MIN (now + up, want) : MAX (now - down, want);
}

void
lrg_voxel_wetness_advance (LrgVoxelWetness *self,
                           gfloat           rain,
                           gfloat           dt)
{
	g_return_if_fail (LRG_IS_VOXEL_WETNESS (self));

	rain = share (rain);
	self->rain = rain;
	if (!isfinite (dt) || dt <= 0.0f)
		return;
	self->seconds = fmodf (self->seconds + dt, 3600.0f);
	/* even a drizzle wets everything in the end, but fills no puddles */
	self->wetness = towards (self->wetness, MIN (rain * 4.0f, 1.0f), dt * rain / self->soak_time, dt / self->dry_time);
	/* puddles outlast the wet ground */
	self->puddles = towards (self->puddles, (rain > 0.0f) ? MIN (0.25f + rain, 1.0f) : 0.0f, dt * rain / self->fill_time,
	                         dt / (self->dry_time * 1.5f));
}

void
lrg_voxel_wetness_set_sky (LrgVoxelWetness *self,
                           const GrlColor  *zenith,
                           const GrlColor  *horizon)
{
	g_return_if_fail (LRG_IS_VOXEL_WETNESS (self));

#define LINEAR(c) powf ((gfloat) (c) / 255.0f, 2.2f)
	self->zenith[0] = (zenith != NULL) ? LINEAR (zenith->r) : 0.0f;
	self->zenith[1] = (zenith != NULL) ? LINEAR (zenith->g) : 0.0f;
	self->zenith[2] = (zenith != NULL) ? LINEAR (zenith->b) : 0.0f;
	self->horizon[0] = (horizon != NULL) ? LINEAR (horizon->r) : 0.0f;
	self->horizon[1] = (horizon != NULL) ? LINEAR (horizon->g) : 0.0f;
	self->horizon[2] = (horizon != NULL) ? LINEAR (horizon->b) : 0.0f;
#undef LINEAR
}

void
lrg_voxel_wetness_set_ripples (LrgVoxelWetness *self,
                               gboolean         ripples)
{
	g_return_if_fail (LRG_IS_VOXEL_WETNESS (self));

	self->ripples = ripples ? TRUE : FALSE;
}

gboolean
lrg_voxel_wetness_get_ripples (LrgVoxelWetness *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WETNESS (self), FALSE);

	return self->ripples;
}

void
lrg_voxel_wetness_set_reflections (LrgVoxelWetness *self,
                                   gboolean         reflections)
{
	g_return_if_fail (LRG_IS_VOXEL_WETNESS (self));

	self->reflections = reflections ? TRUE : FALSE;
}

gboolean
lrg_voxel_wetness_get_reflections (LrgVoxelWetness *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WETNESS (self), FALSE);

	return self->reflections;
}

void
lrg_voxel_wetness_set_budget (LrgVoxelWetness *self,
                              guint            columns)
{
	g_return_if_fail (LRG_IS_VOXEL_WETNESS (self));

	self->budget = MAX (columns, 1u);
}
