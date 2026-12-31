/* lrg-ground-renderer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Each tile has a place in a page, five textures of 512 texels a side: heights, slopes,
 * soils, how the soil lies, and prints.  One grid of 32 by 32 squares is drawn once for each
 * tile and takes its heights from there, so a tile that changes is some small rectangles of
 * texels and no mesh.
 *
 * A tile has a rim of columns of its neighbours, and all that is worked out for a texel is
 * worked out in the same way from the same columns in both of them: two tiles meet without a
 * crack and without a seam in what one sees.
 *
 * Only what was changed is drawn, and up to where it was changed plus some ragged columns
 * whose height is that of nature.  The same line cuts the terrain (the cut map, a window of
 * 1024 by 1024 columns round the eye), so the two meet at the same height.
 *
 * With weather a second program draws, and pages of another kind go with it: the texels of
 * the heights have three more numbers, how deep water stands, how wet and how frozen the
 * ground is and how much ice is on it.  Tiles go over to such a page one by one.  Ground that
 * nothing touched has the same weather everywhere, so that is a few numbers for each soil
 * and no texels.  Without weather there is neither the program nor the pages.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "../core/lrg-prewarm.h"
#include "../core/lrg-prewarmable.h"
#include "../graphics/lrg-draw-cull-private.h"
#include "../graphics/lrg-glsl-private.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "../graphics/lrg-light-set-private.h"
#include "../graphics/lrg-material-private.h"
#include "lrg-ground-glsl-private.h"
#include "lrg-ground-grain.h"
#include "lrg-ground-private.h"
#include "lrg-ground-renderer.h"
#include "lrg-ground-renderer-private.h"
#include "lrg-ground-weather.h"

#define TILE       ((gint) LRG_GROUND_TILE)
#define RIM        (6)                          /* columns of the neighbours, before; one more after */
#define ROW        (TILE + 2 * RIM + 1)         /* columns that a tile knows, from -RIM on */
#define TEXELS     (TILE + 3)                   /* of a tile, from column -1 on */
#define PITCH      (TEXELS + 1)
#define PAGE       (512)
#define PAGE_SIDE  (PAGE / PITCH)               /* tiles along a page */
#define PAGE_TILES (PAGE_SIDE * PAGE_SIDE)
#define MAX_PAGES  (64)
#define MAX_FIELD  (4096)
#define WINDOW     (32)                         /* tiles along the cut map */
#define CUT        (WINDOW * LRG_GROUND_TILE)
#define DETAILS    (3)
#define SOILS      ((guint) LRG_GROUND_SOILS)
#define FIRM       (SOILS - 1u)                 /* the look of the firm floor */
#define FAR_SHADOW (12.0f)                      /* cells that a rut's own shadow goes */
#define REACH      (6)                          /* columns that what was done shows beyond itself */
#define PRINT_FULL (0.05f)                      /* m, the deepest print */
#define PRINT_BURIED (0.015f)                   /* m of soil that hide a print */
#define DAMP_ROW   (TILE + 5)                   /* columns whose weather a tile knows, from -2 on */
#define DRY        (-0.06f)                     /* m, how deep water stands far from any */
#define FILM       (0.005f)                     /* m of water that lie in the grain and are no puddle: as
                                                 * much as heavy rain has on its way over flat ground */
#define ICE_SWELLS (1.09f)
#define RISES      (4u)                         /* untouched tiles that are looked at in a picture when snow falls */
#define PRINT_WRAP (1.2)                        /* m, after which every tread repeats */

typedef struct
{
	gint x0, z0, x1, z1;                    /* both ends in it; none: x0 > x1 */
} Rect;

typedef struct
{
	gfloat  angle;
	gfloat  along;
	gfloat  across;
	gfloat  half;                           /* and the tread before the point */
	gfloat  height;                         /* m, of the ground when it was printed */
	guint8  deep;                           /* 255: PRINT_FULL */
	guint8  fresh;                          /* the height is not known yet */
	guint8  spare[2];
} Print;

typedef struct
{
	gint          x;                        /* in tiles */
	gint          z;
	guint         revision;
	guint8        sim;                      /* the ground has it */
	guint8        field;
	guint8        part;                     /* of a field, and some of its columns are not */
	guint8        seen;                     /* in this update */
	guint8        sent;                     /* its texels are made */
	guint8        told;                     /* its neighbours know what is done in it */
	guint         done;                     /* columns that something was done to */
	gfloat        low;
	gfloat        high;
	gint          page;                     /* -1: it has no place */
	guint         slot;
	Rect          all;                      /* texels that are stale */
	Rect          shade;                    /* the same of the slopes alone */
	LrgGroundCell cells[ROW * ROW];
	guint8        was_done[ROW * ROW];      /* those that are counted in @done */
	Rect          edge_stale;               /* columns where @done has changed since */
	guint8        edge[TEXELS * TEXELS];
	Print        *prints;                   /* TEXELS squared */
	LrgGroundDampCell *damp;                /* DAMP_ROW squared, as they were sent; NULL: as the untouched field */
	guint         damp_revision;
	gboolean      damp_due;                 /* what lies round it may have changed */
	gboolean      rise_due;                 /* so may its own snow */
	gdouble       rise;                     /* m, that of the field when it was read */
	gfloat        flood;                    /* m of the deepest water */
	Rect          wet;                      /* texels whose heights are stale, and nothing else */
} Tile;

enum { MAP_HEIGHTS, MAP_SLOPES, MAP_SOILS, MAP_STATE, MAP_PRINTS, N_MAPS };

typedef struct
{
	guint  maps[N_MAPS];
	guint8 used[PAGE_TILES];
	guint  n;
	guint8 sky;                             /* it has weather */
} Page;

typedef struct
{
	gfloat tile[4];
	gfloat more[4];
} Instance;

typedef enum
{
	U_VIEW, U_PROJECTION, U_FRAME, U_EYE, U_LOOK_A, U_LOOK_B, U_LOOK_C, U_LOOK_D, U_WET, U_PASS, U_LIGHT,
	U_SKY, U_RAIN, U_TAKE,
	U_HEIGHTS, U_SLOPES, U_SOILS, U_STATE, U_PRINTS, U_GRAIN,
	N_UNIFORMS
} Uniform;

static const gchar *const uniform_names[N_UNIFORMS] = {
	"view", "projection", "groundFrame", "groundEye", "groundLookA", "groundLookB", "groundLookC", "groundLookD", "groundWet",
	"groundPass", "groundLight",
	"groundSky", "groundRain", "lrgWetTake",
	"groundHeights", "groundSlopes", "groundSoils", "groundState", "groundPrints", "groundGrain"
};

typedef struct
{
	GrlShader *shader;
	guint      id;
	gint       at[N_UNIFORMS];
} Program;

struct _LrgGroundRenderer
{
	GObject        parent_instance;

	LrgGround     *ground;
	gdouble        cell;
	guint          revision;                /* of the ground, that was seen last */
	gboolean       known;                   /* that it was seen at all */
	guint          budget;
	LrgGroundLook  looks[SOILS];
	guint          n_looks;                 /* soils that were there already */
	gfloat         rest[SOILS];             /* kg/m3 of a soil that nothing was done to */
	gfloat         size[SOILS];             /* m of a soil's picture */
	guint8        *pictures[SOILS];
	gfloat         wetness;
	gboolean       sky;                     /* the ground has weather */
	guint          sky_revision;            /* of the untouched field */
	guint          rise_revision;           /* and of its height */
	gdouble        rise;                    /* m */
	guint          rise_next;               /* the tile that is looked at next for that */
	LrgGroundDampCell field_damp[SOILS];
	gfloat         rain[2];                 /* how many drops fall, and the time */
	gfloat         flat_from;
	gdouble        origin[3];
	gdouble        eye[3];
	gint           field[4];                /* tiles, both ends in it */
	gint           inside[4];               /* the same in columns: tiles at its rim reach over it */

	GPtrArray     *tiles;                   /* in order of z, x */
	GPtrArray     *shown;                   /* those of them that are drawn */
	gboolean       waiting;                 /* some are stale */
	gfloat         sun[3];                  /* its way along x and z, and how steep */
	gboolean       has_sun;
	Page          *pages[MAX_PAGES];
	guint          n_pages;
	gboolean       full;
	guint64        did_tiles;
	guint64        did_columns;

	/* the window for the cut */
	guint8        *cut;
	struct { gint x; gint z; guint8 used; guint8 filled; } held[WINDOW * WINDOW];
	gint           middle[2];
	gboolean       placed;
	guint          cut_map;

	/* on the graphics chip */
	gboolean       tried;
	gboolean       ok;
	Program        picture;
	Program        depth;
	Program        picture_sky;             /* the same with weather */
	gboolean       tried_sky;
	gboolean       ok_sky;
	LrgLightSet   *lights;                  /* that knows the program */
	guint          grain;
	gboolean       grain_stale;
	guint          layer[SOILS];            /* of a soil's picture */
	guint          vao;
	guint          vbo;
	guint          index[DETAILS];
	gint           n_index[DETAILS];
	guint          stream;
	guint          stream_room;
	GArray        *instances;
	GByteArray    *scratch;
	LrgGroundRenderer *finer;               /* not owned: ground that lies in this one and cuts it */
};

static void lrg_ground_renderer_prewarmable_init (LrgPrewarmableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgGroundRenderer, lrg_ground_renderer, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE, lrg_ground_renderer_prewarmable_init))

GType
lrg_ground_tread_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_GROUND_TREAD_SMOOTH, "LRG_GROUND_TREAD_SMOOTH", "smooth" },
			{ LRG_GROUND_TREAD_ROAD, "LRG_GROUND_TREAD_ROAD", "road" },
			{ LRG_GROUND_TREAD_BLOCKS, "LRG_GROUND_TREAD_BLOCKS", "blocks" },
			{ LRG_GROUND_TREAD_LUGS, "LRG_GROUND_TREAD_LUGS", "lugs" },
			{ LRG_GROUND_TREAD_BARS, "LRG_GROUND_TREAD_BARS", "bars" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgGroundTread", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

/* ==== looks ==== */

void
lrg_ground_look_init (LrgGroundLook     *look,
                      LrgGroundSoilKind  kind)
{
	/* the colours are guesses from pictures; what wetness and roughness do is in the shader */
	static const LrgGroundLook known[] = {
		/* grain, colour, torn, packed, roughness, wetness, relief, clods, holds, dust */
		{ LRG_GROUND_SOIL_SAND, { 0.80f, 0.69f, 0.51f }, 0.94f, 0.94f, 0.95f, 0.0f, 1.0f, 0.0f, 0.45f, 0.7f },
		{ LRG_GROUND_SOIL_GRAVEL, { 0.44f, 0.41f, 0.38f }, 0.88f, 1.0f, 0.88f, 0.0f, 1.0f, 0.0f, 0.10f, 0.4f },
		{ LRG_GROUND_SOIL_LOAM, { 0.44f, 0.36f, 0.28f }, 0.62f, 0.86f, 0.95f, 0.12f, 1.0f, 1.0f, 0.75f, 0.2f },
		{ LRG_GROUND_SOIL_CLAY, { 0.57f, 0.45f, 0.35f }, 0.68f, 0.88f, 0.85f, 0.30f, 0.8f, 0.9f, 1.0f, 0.1f },
		{ LRG_GROUND_SOIL_MUD, { 0.37f, 0.31f, 0.25f }, 0.85f, 0.95f, 0.80f, 0.85f, 0.9f, 0.45f, 0.80f, 0.0f },
		{ LRG_GROUND_SOIL_SNOW, { 0.93f, 0.95f, 0.98f }, 0.98f, 0.95f, 0.75f, 0.0f, 0.7f, 0.35f, 0.95f, 0.9f },
	};

	g_return_if_fail (look != NULL);
	*look = known[CLAMP ((gint) kind, 0, (gint) G_N_ELEMENTS (known) - 1)];
}

/* The kind that a soil is most like, by what it does. */
static LrgGroundSoilKind
guess_kind (const LrgGroundSoil *soil)
{
	gdouble           least = G_MAXDOUBLE;
	LrgGroundSoilKind best = LRG_GROUND_SOIL_LOAM;
	gint              i;

	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		LrgGroundSoil known;
		gdouble       off;

		lrg_ground_soil_init (&known, (LrgGroundSoilKind) i);
		off = fabs (log (soil->density / known.density)) * 2.0 + fabs (soil->angle - known.angle) * 3.0 +
		      fabs (soil->cohesion - known.cohesion) / 3000.0 + fabs (log (soil->k_phi / known.k_phi)) * 0.3 +
		      fabs (soil->n - known.n) * 0.3;
		if (off < least)
		{
			least = off;
			best = (LrgGroundSoilKind) i;
		}
	}
	return best;
}

/* Soils may come after the renderer was made. */
static void
find_looks (LrgGroundRenderer *self)
{
	const guint n = lrg_ground_get_n_soils (self->ground);

	for (; self->n_looks < n; self->n_looks++)
	{
		LrgGroundSoil soil;

		if (!lrg_ground_get_soil (self->ground, self->n_looks, &soil))
			continue;
		lrg_ground_look_init (&self->looks[self->n_looks], guess_kind (&soil));
		self->rest[self->n_looks] = (gfloat) soil.density;
	}
}

/* ==== tiles ==== */

static gint
floor_div (gint a,
           gint b)
{
	return a >= 0 ? a / b : -((b - 1 - a) / b);
}

static void
rect_clear (Rect *rect)
{
	rect->x0 = rect->z0 = 0;
	rect->x1 = rect->z1 = -1;
}

static gboolean
rect_is_empty (const Rect *rect)
{
	return rect->x0 > rect->x1 || rect->z0 > rect->z1;
}

/* Adds what of @more lies in the texels of a tile, that is the columns -1 to TILE + 1. */
static void
rect_add (Rect *rect,
          Rect  more)
{
	more.x0 = MAX (more.x0, -1);
	more.z0 = MAX (more.z0, -1);
	more.x1 = MIN (more.x1, TEXELS - 2);
	more.z1 = MIN (more.z1, TEXELS - 2);
	if (rect_is_empty (&more))
		return;
	if (rect_is_empty (rect))
	{
		*rect = more;
		return;
	}
	rect->x0 = MIN (rect->x0, more.x0);
	rect->z0 = MIN (rect->z0, more.z0);
	rect->x1 = MAX (rect->x1, more.x1);
	rect->z1 = MAX (rect->z1, more.z1);
}

static Rect
rect_make (gint x0,
           gint z0,
           gint x1,
           gint z1)
{
	Rect rect;

	rect.x0 = x0;
	rect.z0 = z0;
	rect.x1 = x1;
	rect.z1 = z1;
	return rect;
}

static guint
place_of (LrgGroundRenderer *self,
          gint               x,
          gint               z,
          Tile             **out)
{
	guint low = 0;
	guint high = self->tiles->len;

	while (low < high)
	{
		const guint middle = (low + high) / 2u;
		const Tile *tile = g_ptr_array_index (self->tiles, middle);

		if (tile->z < z || (tile->z == z && tile->x < x))
			low = middle + 1u;
		else
			high = middle;
	}
	*out = NULL;
	if (low < self->tiles->len)
	{
		Tile *tile = g_ptr_array_index (self->tiles, low);

		if (tile->x == x && tile->z == z)
			*out = tile;
	}
	return low;
}

static Tile *
find_tile (LrgGroundRenderer *self,
           gint               x,
           gint               z)
{
	Tile *tile;

	(void) place_of (self, x, z, &tile);
	return tile;
}

static LrgGroundCell *
cell_at (Tile *tile,
         gint  x,
         gint  z)
{
	return &tile->cells[(z + RIM) * ROW + x + RIM];
}

/* Whether a column looks another way than by nature. */
static gboolean
is_done (const LrgGroundRenderer *self,
         const LrgGroundCell     *cell)
{
	if (!cell->touched)
		return FALSE;
	if ((cell->touched & 2u) != 0)
		return TRUE;
	if (fabsf (cell->height - cell->natural) > 0.0015f)
		return TRUE;
	return cell->soil < self->n_looks && fabsf (cell->density - self->rest[cell->soil]) > 0.02f * self->rest[cell->soil];
}

/* Counts again what is done in the columns @rect of @tile and its rim. */
static void
count_done (LrgGroundRenderer *self,
            Tile              *tile,
            Rect               rect)
{
	gint i;
	gint k;

	for (k = MAX (rect.z0, -RIM); k <= MIN (rect.z1, ROW - RIM - 1); k++)
		for (i = MAX (rect.x0, -RIM); i <= MIN (rect.x1, ROW - RIM - 1); i++)
		{
			LrgGroundCell *cell = cell_at (tile, i, k);
			const guint8   done = is_done (self, cell) ? 1 : 0;

			tile->done += done;
			tile->done -= tile->was_done[(k + RIM) * ROW + i + RIM];
			/* made whole again: whoever went there never did */
			if (!done && tile->was_done[(k + RIM) * ROW + i + RIM] && tile->prints != NULL && i >= -1 && k >= -1 && i <= TEXELS - 2 && k <= TEXELS - 2)
			{
				memset (&tile->prints[(k + 1) * TEXELS + i + 1], 0, sizeof (Print));
				rect_add (&tile->all, rect_make (i, k, i, k));
			}
			if (done != tile->was_done[(k + RIM) * ROW + i + RIM])
			{
				Rect *stale = &tile->edge_stale;

				if (rect_is_empty (stale))
					*stale = rect_make (i, k, i, k);
				stale->x0 = MIN (stale->x0, i);
				stale->z0 = MIN (stale->z0, k);
				stale->x1 = MAX (stale->x1, i);
				stale->z1 = MAX (stale->z1, k);
			}
			tile->was_done[(k + RIM) * ROW + i + RIM] = done;
			cell->spare = done;
		}
	tile->low = G_MAXFLOAT;
	tile->high = -G_MAXFLOAT;
	for (k = 0; k <= TILE; k++)
	{
		const LrgGroundCell *cell = cell_at (tile, 0, k);

		for (i = 0; i <= TILE; i++)
		{
			tile->low = MIN (tile->low, cell[i].height);
			tile->high = MAX (tile->high, cell[i].height);
		}
	}
}

static Tile *
add_tile (LrgGroundRenderer *self,
          gint               x,
          gint               z)
{
	Tile *tile;
	guint at = place_of (self, x, z, &tile);

	if (tile != NULL)
		return tile;
	tile = g_new0 (Tile, 1);
	tile->x = x;
	tile->z = z;
	tile->page = -1;
	tile->all = rect_make (-1, -1, TEXELS - 2, TEXELS - 2);
	tile->shade = tile->all;
	rect_clear (&tile->edge_stale);
	rect_clear (&tile->wet);
	tile->rise = self->rise;
	_lrg_ground_read (self->ground, x * TILE - RIM, z * TILE - RIM, ROW, ROW, tile->cells);
	count_done (self, tile, rect_make (-RIM, -RIM, ROW - RIM - 1, ROW - RIM - 1));
	g_ptr_array_insert (self->tiles, (gint) at, tile);
	return tile;
}

static void
free_tile (gpointer data)
{
	Tile *tile = data;

	g_free (tile->prints);
	g_free (tile->damp);
	g_free (tile);
}

static void
leave_page (LrgGroundRenderer *self,
            Tile              *tile)
{
	if (tile->page < 0)
		return;
	self->pages[tile->page]->used[tile->slot] = FALSE;
	self->pages[tile->page]->n--;
	self->full = FALSE;
	tile->page = -1;
	tile->sent = FALSE;
	tile->all = rect_make (-1, -1, TEXELS - 2, TEXELS - 2);
}

static gboolean
is_shown (const Tile *tile)
{
	return tile->field || tile->done > 0;
}

/* What changed in the columns @rect of @tile goes to the rims of its neighbours, and makes
 * stale what is worked out from it. */
static void
spread (LrgGroundRenderer *self,
        Tile              *tile,
        Rect               rect,
        gboolean           moved)
{
	/* that alone has no edge that reaches over */
	const gboolean snow = !tile->sim && tile->done == 0;
	gint           dx;
	gint           dz;

	for (dz = -1; dz <= 1; dz++)
		for (dx = -1; dx <= 1; dx++)
		{
			Tile *other = dx == 0 && dz == 0 ? tile : find_tile (self, tile->x + dx, tile->z + dz);
			Rect  there = rect_make (rect.x0 - dx * TILE, rect.z0 - dz * TILE, rect.x1 - dx * TILE, rect.z1 - dz * TILE);
			gint  i;
			gint  k;

			if (other == NULL)
			{
				/* where the ragged edge reaches over */
				if (snow || there.x1 < -REACH || there.x0 > TILE - 1 + REACH || there.z1 < -REACH || there.z0 > TILE - 1 + REACH)
					continue;
				other = add_tile (self, tile->x + dx, tile->z + dz);
			}
			else if (other != tile)
			{
				gboolean any = FALSE;

				for (k = MAX (there.z0, -RIM); k <= MIN (there.z1, ROW - RIM - 1); k++)
					for (i = MAX (there.x0, -RIM); i <= MIN (there.x1, ROW - RIM - 1); i++)
					{
						*cell_at (other, i, k) = *cell_at (tile, i + dx * TILE, k + dz * TILE);
						any = TRUE;
					}
				if (any)
					count_done (self, other, there);
			}
			/* the edge goes farthest, and what is drawn even takes five columns */
			rect_add (&other->all, rect_make (there.x0 - RIM, there.z0 - RIM, there.x1 + RIM, there.z1 + RIM));
			if (moved && self->has_sun)
			{
				const gint x = (gint) lrintf (-self->sun[0] * (FAR_SHADOW + 1.0f));
				const gint z = (gint) lrintf (-self->sun[1] * (FAR_SHADOW + 1.0f));

				rect_add (&other->shade, rect_make (there.x0 + MIN (x, 0) - 1, there.z0 + MIN (z, 0) - 1,
				                                    there.x1 + MAX (x, 0) + 1, there.z1 + MAX (z, 0) + 1));
			}
		}
}

/* Tells the neighbours of a tile that is new here what is done in it. */
static void
tell (LrgGroundRenderer *self,
      Tile              *tile)
{
	Rect rect;
	gint i;
	gint k;

	tile->told = TRUE;
	rect_clear (&rect);
	for (k = 0; k < TILE; k++)
		for (i = 0; i < TILE; i++)
			if (cell_at (tile, i, k)->spare)
				rect_add (&rect, rect_make (i, k, i, k));
	if (!rect_is_empty (&rect))
		spread (self, tile, rect, TRUE);
}

/* Looks at a tile of the ground again. */
static void
look_at (LrgGroundRenderer *self,
         Tile              *tile)
{
	LrgGroundCell now[LRG_GROUND_TILE * LRG_GROUND_TILE];
	Rect          rect;
	gboolean      moved = FALSE;
	gint          i;
	gint          k;

	_lrg_ground_read (self->ground, tile->x * TILE, tile->z * TILE, LRG_GROUND_TILE, LRG_GROUND_TILE, now);
	rect_clear (&rect);
	for (k = 0; k < TILE; k++)
		for (i = 0; i < TILE; i++)
		{
			LrgGroundCell *was = cell_at (tile, i, k);
			LrgGroundCell *is = &now[k * TILE + i];

			is->spare = was->spare;
			if (memcmp (was, is, sizeof *is) == 0)
				continue;
			moved = moved || fabsf (was->height - is->height) > 0.001f;
			*was = *is;
			rect_add (&rect, rect_make (i, k, i, k));
		}
	/* it may have come here as the neighbour of another */
	if (!tile->told)
	{
		if (!rect_is_empty (&rect))
			count_done (self, tile, rect);
		tell (self, tile);
	}
	if (rect_is_empty (&rect))
		return;
	count_done (self, tile, rect);
	/* touched and nothing done: no one else has to know */
	spread (self, tile, rect, moved);
}

static gboolean
in_field (const LrgGroundRenderer *self,
          gint                     x,
          gint                     z)
{
	return x >= self->field[0] && z >= self->field[1] && x <= self->field[2] && z <= self->field[3];
}

/* Takes away prints where nobody has touched the ground, as after a reset. One reaches a
 * column farther than what was touched. */
static void
drop_prints (LrgGroundRenderer *self,
             Tile              *tile)
{
	gboolean some = FALSE;
	gint     i;
	gint     k;

	if (tile->prints == NULL)
		return;
	for (k = -1; k <= TEXELS - 2; k++)
		for (i = -1; i <= TEXELS - 2; i++)
		{
			Print   *print = &tile->prints[(k + 1) * TEXELS + i + 1];
			gboolean touched = FALSE;
			gint     a;
			gint     b;

			if (print->deep == 0)
				continue;
			for (b = MAX (k - 1, -RIM); b <= MIN (k + 1, ROW - RIM - 1) && !touched; b++)
				for (a = MAX (i - 1, -RIM); a <= MIN (i + 1, ROW - RIM - 1) && !touched; a++)
					touched = cell_at (tile, a, b)->touched;
			if (touched)
			{
				some = TRUE;
				continue;
			}
			memset (print, 0, sizeof *print);
			rect_add (&tile->all, rect_make (i, k, i, k));
		}
	if (!some)
		g_clear_pointer (&tile->prints, g_free);
}

/* Goes through the tiles of the ground beside its own; both are in the same order. */
static void
follow_ground (LrgGroundRenderer *self)
{
	g_autoptr(GPtrArray) changed = g_ptr_array_new ();
	const guint          n = lrg_ground_get_n_tiles (self->ground);
	gboolean             gone = FALSE;
	guint                at = 0;
	guint                i;

	for (i = 0; i < n; i++)
	{
		Tile *tile = NULL;
		gint  x;
		gint  z;
		guint revision;

		if (!lrg_ground_get_tile (self->ground, i, &x, &z, &revision))
			break;
		x = floor_div (x, TILE);
		z = floor_div (z, TILE);
		while (at < self->tiles->len)
		{
			tile = g_ptr_array_index (self->tiles, at);
			if (tile->z > z || (tile->z == z && tile->x >= x))
				break;
			at++;
		}
		if (tile == NULL || at >= self->tiles->len || tile->x != x || tile->z != z)
		{
			tile = add_tile (self, x, z);
			tile->revision = revision;
			tile->sim = TRUE;
			tile->seen = TRUE;
			tell (self, tile);
			/* that may have put others before it */
			at = place_of (self, x, z, &tile);
			continue;
		}
		tile->seen = TRUE;
		if (!tile->sim || tile->revision != revision)
		{
			tile->sim = TRUE;
			tile->revision = revision;
			g_ptr_array_add (changed, tile);
		}
	}
	for (i = 0; i < changed->len; i++)
		look_at (self, g_ptr_array_index (changed, i));
	/* what the ground has forgotten is as by nature again */
	g_ptr_array_set_size (changed, 0);
	for (i = 0; i < self->tiles->len; i++)
	{
		Tile *tile = g_ptr_array_index (self->tiles, i);

		if (tile->sim && !tile->seen)
		{
			tile->sim = FALSE;
			gone = TRUE;
			g_ptr_array_add (changed, tile);
		}
		tile->seen = FALSE;
	}
	for (i = 0; i < changed->len; i++)
		look_at (self, g_ptr_array_index (changed, i));
	for (i = 0; i < self->tiles->len; i++)
		drop_prints (self, g_ptr_array_index (self->tiles, i));
	if (!gone)
		return;
	for (i = self->tiles->len; i-- > 0u;)
	{
		Tile *tile = g_ptr_array_index (self->tiles, i);

		if (tile->sim || is_shown (tile))
			continue;
		leave_page (self, tile);
		g_ptr_array_remove_index (self->tiles, i);
	}
	self->placed = FALSE;
}

/* ==== weather ==== */

static LrgGroundDampCell *
damp_at (const Tile *tile,
         gint        x,
         gint        z)
{
	return &tile->damp[(z + 2) * DAMP_ROW + x + 2];
}

/* m that water and ice stand above the ground */
static gfloat
flood_of (const LrgGroundDampCell *cell)
{
	return cell->water + 0.001f * ICE_SWELLS * (gfloat) cell->ice;
}

/* Whether one sees a difference.  What is not seen adds up until it is. */
static gboolean
looks_other (const LrgGroundDampCell *a,
             const LrgGroundDampCell *b)
{
	const gboolean dry = !(a->water > FILM) && !(b->water > FILM);

	return fabsf (a->water - b->water) > (dry ? 0.0008f : 0.0004f) || ABS ((gint) a->wet - (gint) b->wet) > 4 ||
	       ABS ((gint) a->frozen - (gint) b->frozen) > 8 || ((a->wet == 0) != (b->wet == 0)) || ((a->frozen == 0) != (b->frozen == 0)) ||
	       (a->ice != b->ice && MIN (a->ice, b->ice) < 6) || ABS ((gint) a->ice - (gint) b->ice) > 3;
}

/* Takes over what is another now in the columns @rect; @now has the first of them, and @row
 * cells a row.  Tells the tiles round it, if @spreads. */
static void
take_damp (LrgGroundRenderer       *self,
           Tile                    *tile,
           const Rect              *rect,
           const LrgGroundDampCell *now,
           gint                     row,
           gboolean                 spreads)
{
	Rect lifted;
	Rect wet;
	gint dx;
	gint dz;
	gint i;
	gint k;

	/* they may lie on the rim, where rect_add() would cut them off */
	lifted = wet = rect_make (G_MAXINT / 2, G_MAXINT / 2, G_MININT / 2, G_MININT / 2);
	for (k = rect->z0; k <= rect->z1; k++)
		for (i = rect->x0; i <= rect->x1; i++)
		{
			const LrgGroundDampCell *is = &now[(k - rect->z0) * row + i - rect->x0];
			LrgGroundDampCell       *was = damp_at (tile, i, k);
			Rect                    *to = &wet;

			if (!looks_other (was, is))
				continue;
			if (fabsf (flood_of (was) - flood_of (is)) > 0.0002f && MAX (flood_of (was), flood_of (is)) > FILM)
				to = &lifted;
			to->x0 = MIN (to->x0, i);
			to->z0 = MIN (to->z0, k);
			to->x1 = MAX (to->x1, i);
			to->z1 = MAX (to->z1, k);
			*was = *is;
		}
	if (rect_is_empty (&lifted) && rect_is_empty (&wet))
		return;
	self->waiting = TRUE;
	if (!rect_is_empty (&wet))
		rect_add (&tile->wet, rect_make (wet.x0 - 1, wet.z0 - 1, wet.x1 + 1, wet.z1 + 1));
	if (!rect_is_empty (&lifted))
	{
		/* the slopes are those of the water, a column farther than its height */
		rect_add (&tile->wet, rect_make (lifted.x0 - 1, lifted.z0 - 1, lifted.x1 + 1, lifted.z1 + 1));
		rect_add (&tile->shade, rect_make (lifted.x0 - 1, lifted.z0 - 1, lifted.x1 + 1, lifted.z1 + 1));
		tile->flood = 0.0f;
		for (i = 0; i < DAMP_ROW * DAMP_ROW; i++)
			tile->flood = MAX (tile->flood, flood_of (&tile->damp[i]));
	}
	if (!spreads)
		return;
	if (!rect_is_empty (&wet))
	{
		if (rect_is_empty (&lifted))
			lifted = wet;
		lifted = rect_make (MIN (lifted.x0, wet.x0), MIN (lifted.z0, wet.z0), MAX (lifted.x1, wet.x1), MAX (lifted.z1, wet.z1));
	}
	for (dz = -1; dz <= 1; dz++)
		for (dx = -1; dx <= 1; dx++)
		{
			const Rect there = rect_make (MAX (lifted.x0 - dx * TILE, -2), MAX (lifted.z0 - dz * TILE, -2),
			                              MIN (lifted.x1 - dx * TILE, TILE + 2), MIN (lifted.z1 - dz * TILE, TILE + 2));
			Tile      *other;

			if ((dx == 0 && dz == 0) || rect_is_empty (&there))
				continue;
			other = find_tile (self, tile->x + dx, tile->z + dz);
			if (other != NULL && other->damp != NULL)
				take_damp (self, other, &there, damp_at (tile, there.x0 + dx * TILE, there.z0 + dz * TILE), DAMP_ROW, FALSE);
		}
}

/* Reads all that a tile knows of the weather. */
static void
read_damp (LrgGroundRenderer *self,
           Tile              *tile)
{
	LrgGroundDampCell now[DAMP_ROW * DAMP_ROW];
	const Rect        all = rect_make (-2, -2, TILE + 2, TILE + 2);

	(void) _lrg_ground_read_damp (self->ground, tile->x * TILE - 2, tile->z * TILE - 2, (guint) DAMP_ROW, (guint) DAMP_ROW, now);
	tile->damp_due = FALSE;
	if (tile->damp != NULL)
	{
		take_damp (self, tile, &all, now, DAMP_ROW, FALSE);
		return;
	}
	/* the first time: beside dry ground all is another */
	tile->damp = g_new0 (LrgGroundDampCell, DAMP_ROW * DAMP_ROW);
	tile->wet = rect_make (-1, -1, TEXELS - 2, TEXELS - 2);
	take_damp (self, tile, &all, now, DAMP_ROW, FALSE);
	self->waiting = TRUE;
}

static void
forget_damp (Tile *tile)
{
	if (tile->damp == NULL)
		return;
	g_clear_pointer (&tile->damp, g_free);
	tile->flood = 0.0f;
	tile->damp_due = FALSE;
	tile->all = rect_make (-1, -1, TEXELS - 2, TEXELS - 2);
}

/* What weather did since the last picture.  After follow_ground(), as that finds the tiles. */
static void
follow_weather (LrgGroundRenderer *self)
{
	const gboolean sky = lrg_ground_has_weather (self->ground);
	const guint    n = sky ? lrg_ground_get_n_tiles (self->ground) : 0;
	guint          revision;
	guint          at = 0;
	guint          i;

	if (sky != self->sky)
	{
		self->sky = sky;
		self->sky_revision = 0;
		self->rise_revision = _lrg_ground_get_rise_revision (self->ground, &self->rise);
		for (i = 0; i < self->tiles->len; i++)
		{
			Tile *tile = g_ptr_array_index (self->tiles, i);

			forget_damp (tile);
			/* snow on ground that nothing touched comes and goes with the weather */
			if (!tile->sim && is_shown (tile))
				look_at (self, tile);
			tile->rise_due = FALSE;
			tile->rise = self->rise;
			/* for a page of the other kind */
			tile->all = rect_make (-1, -1, TEXELS - 2, TEXELS - 2);
		}
		self->waiting = TRUE;
	}
	if (!sky)
		return;
	revision = lrg_ground_get_weather_revision (self->ground, -1);
	if (revision != self->sky_revision)
	{
		self->sky_revision = revision;
		(void) _lrg_ground_read_field_damp (self->ground, self->field_damp);
		/* and at the edge of those that go their own way */
		for (i = 0; i < self->tiles->len; i++)
			((Tile *) g_ptr_array_index (self->tiles, i))->damp_due = ((Tile *) g_ptr_array_index (self->tiles, i))->damp != NULL;
	}
	revision = _lrg_ground_get_rise_revision (self->ground, &self->rise);
	if (revision != self->rise_revision)
	{
		self->rise_revision = revision;
		for (i = 0; i < self->tiles->len; i++)
			((Tile *) g_ptr_array_index (self->tiles, i))->rise_due = TRUE;
	}
	/* both are in the same order */
	for (i = 0; i < n; i++)
	{
		Tile *tile = NULL;
		gint  x;
		gint  z;

		if (!lrg_ground_get_tile (self->ground, i, &x, &z, NULL))
			break;
		x = floor_div (x, TILE);
		z = floor_div (z, TILE);
		for (; at < self->tiles->len; at++)
		{
			tile = g_ptr_array_index (self->tiles, at);
			if (tile->z > z || (tile->z == z && tile->x >= x))
				break;
			if (!tile->sim)
				forget_damp (tile);
		}
		if (at >= self->tiles->len)
			break;
		if (tile->x != x || tile->z != z)
			continue;
		at++;
		revision = lrg_ground_get_weather_revision (self->ground, (gint) i);
		if (tile->damp == NULL)
			read_damp (self, tile);
		else if (tile->damp_revision != revision)
		{
			LrgGroundDampCell now[LRG_GROUND_TILE * LRG_GROUND_TILE];
			const Rect        own = rect_make (0, 0, TILE - 1, TILE - 1);

			(void) _lrg_ground_read_damp (self->ground, x * TILE, z * TILE, LRG_GROUND_TILE, LRG_GROUND_TILE, now);
			take_damp (self, tile, &own, now, TILE, TRUE);
		}
		tile->damp_revision = revision;
	}
	for (; at < self->tiles->len; at++)
		forget_damp (g_ptr_array_index (self->tiles, at));
}

/* The edges of tiles, and untouched ground that snow has made higher: some in each picture. */
static void
follow_slowly (LrgGroundRenderer *self)
{
	guint edges = 0;
	guint rises = 0;
	guint i;

	for (i = 0; i < self->tiles->len; i++)
	{
		Tile *tile;

		self->rise_next = self->rise_next + 1u < self->tiles->len ? self->rise_next + 1u : 0;
		tile = g_ptr_array_index (self->tiles, self->rise_next);
		/* much at once is no weather: it was loaded, or somebody has let hours go by */
		if (tile->rise_due && (rises < RISES || fabs (self->rise - tile->rise) > 0.01))
		{
			tile->rise_due = FALSE;
			tile->rise = self->rise;
			if (!tile->sim && is_shown (tile))
			{
				look_at (self, tile);
				rises++;
			}
		}
		if (tile->damp_due && edges < 2u * RISES)
		{
			read_damp (self, tile);
			edges++;
		}
	}
}

/* ==== what is worked out ==== */

static guint16
to_half (gfloat value)
{
	union { gfloat f; guint32 u; } in;
	guint32 sign;
	gint    exponent;
	guint32 bits;

	in.f = value;
	sign = (in.u >> 16) & 0x8000u;
	exponent = (gint) ((in.u >> 23) & 0xffu) - 112;
	bits = in.u & 0x7fffffu;
	if (exponent <= 0)
	{
		/* below 6e-5 */
		if (exponent < -10)
			return (guint16) sign;
		bits = (bits | 0x800000u) >> (14 - exponent);
		return (guint16) (sign | bits);
	}
	if (exponent >= 31)
		return (guint16) (sign | 0x7bffu);
	bits = ((guint32) exponent << 10) + ((bits + 0x1000u) >> 13);
	return (guint16) (sign | MIN (bits, 0x7bffu));
}

/* How much of a column is drawn: all of what is in a field, and what something was done to. */
static inline guint8
get_share (const LrgGroundRenderer *self,
           const Tile              *tile,
           gint                     x,
           gint                     z)
{
	const gint a = tile->x * TILE + x;
	const gint b = tile->z * TILE + z;

	if (tile->field && (!tile->part || (a >= self->inside[0] && b >= self->inside[1] && a <= self->inside[2] && b <= self->inside[3])))
		return 255;
	return tile->edge[(z + 1) * TEXELS + x + 1];
}

/* How far each column is from one that something was done to: 1 beside it, 0 at 5.5 columns.
 * Only round the columns where that has changed.  A fifth of a column is 1, so that it is the
 * same number for both tiles of an edge. */
static void
find_edge (Tile *tile)
{
	gint away[ROW * ROW];
	/* what may be another now, and what decides it */
	Rect rect = rect_make (MAX (tile->edge_stale.x0 - RIM, -1), MAX (tile->edge_stale.z0 - RIM, -1),
	                       MIN (tile->edge_stale.x1 + RIM, TEXELS - 2), MIN (tile->edge_stale.z1 + RIM, TEXELS - 2));
	Rect from = rect_make (MAX (rect.x0 - RIM, -RIM), MAX (rect.z0 - RIM, -RIM),
	                       MIN (rect.x1 + RIM, ROW - RIM - 1), MIN (rect.z1 + RIM, ROW - RIM - 1));
	gint i;
	gint k;

	/* the same numbers as in the arrays */
	from.x0 += RIM;
	from.z0 += RIM;
	from.x1 += RIM;
	from.z1 += RIM;
	for (k = from.z0; k <= from.z1; k++)
		for (i = from.x0; i <= from.x1; i++)
		{
			gint least = 999;

			if (tile->cells[k * ROW + i].spare != 0)
				least = 0;
			else
			{
				const gint up = (k - 1) * ROW + i;

				if (i > from.x0)
					least = MIN (least, away[k * ROW + i - 1] + 5);
				if (k > from.z0)
				{
					least = MIN (least, away[up] + 5);
					if (i > from.x0)
						least = MIN (least, away[up - 1] + 7);
					if (i < from.x1)
						least = MIN (least, away[up + 1] + 7);
				}
			}
			away[k * ROW + i] = least;
		}
	for (k = from.z1; k >= from.z0; k--)
		for (i = from.x1; i >= from.x0; i--)
		{
			const gint down = (k + 1) * ROW + i;
			gint       least = away[k * ROW + i];

			if (least == 0)
				continue;
			if (i < from.x1)
				least = MIN (least, away[k * ROW + i + 1] + 5);
			if (k < from.z1)
			{
				least = MIN (least, away[down] + 5);
				if (i < from.x1)
					least = MIN (least, away[down + 1] + 7);
				if (i > from.x0)
					least = MIN (least, away[down - 1] + 7);
			}
			away[k * ROW + i] = least;
		}
	for (k = rect.z0; k <= rect.z1; k++)
		for (i = rect.x0; i <= rect.x1; i++)
		{
			const gint far = away[(k + RIM) * ROW + i + RIM];

			tile->edge[(k + 1) * TEXELS + i + 1] = (guint8) (far >= 27 ? 0 : far <= 5 ? 255 : (55 - 2 * far) * 255 / 45);
		}
	rect_clear (&tile->edge_stale);
}

/* floorf() of what is above -64, without a call */
static inline gint
whole_of (gfloat value)
{
	return (gint) (value + 64.0f) - 64;
}

static inline gfloat
height_at (Tile *tile,
           gint  x,
           gint  z)
{
	return tile->cells[(z + RIM) * ROW + x + RIM].height;
}

/* How high a column is drawn.  A rut that does not go along the columns has a wall in steps;
 * it is made even along the wall, never across it, and only where something was done. */
static gfloat
drawn_at (const LrgGroundRenderer *self,
          Tile                    *tile,
          gint                     x,
          gint                     z)
{
	static const gfloat shares[7] = { 0.0625f, 0.125f, 0.1875f, 0.25f, 0.1875f, 0.125f, 0.0625f };
	const gfloat here = height_at (tile, x, z);
	gfloat       along = 0.0f;
	gfloat       across = 0.0f;
	gfloat       size;
	gfloat       share;
	gfloat       sum = 0.0f;
	guint        done = 0;
	gint         i;
	gint         k;

	for (k = -1; k <= 1; k++)
		for (i = -1; i <= 1; i++)
			done += cell_at (tile, x + i, z + k)->spare;
	if (done == 0)
		return here;
	for (i = -2; i <= 2; i++)
	{
		const gfloat weight = (gfloat) (3 - ABS (i));

		along += weight * (2.0f * (height_at (tile, x + 2, z + i) - height_at (tile, x - 2, z + i)) + height_at (tile, x + 1, z + i) - height_at (tile, x - 1, z + i));
		across += weight * (2.0f * (height_at (tile, x + i, z + 2) - height_at (tile, x + i, z - 2)) + height_at (tile, x + i, z + 1) - height_at (tile, x + i, z - 1));
	}
	size = hypotf (along, across);
	/* 90 of it is one column of height for each column */
	share = CLAMP ((size / (90.0f * (gfloat) self->cell) - 0.15f) / 0.35f, 0.0f, 1.0f);
	if (!(share > 0.0f))
		return here;
	for (i = -3; i <= 3; i++)
	{
		const gfloat u = -(gfloat) i * across / size;
		const gfloat v = (gfloat) i * along / size;
		const gint   a = whole_of (u);
		const gint   b = whole_of (v);
		const gfloat f = u - (gfloat) a;
		const gfloat g = v - (gfloat) b;

		sum += shares[i + 3] * ((height_at (tile, x + a, z + b) * (1.0f - f) + height_at (tile, x + a + 1, z + b) * f) * (1.0f - g) +
		                        (height_at (tile, x + a, z + b + 1) * (1.0f - f) + height_at (tile, x + a + 1, z + b + 1) * f) * g);
	}
	return here + share * (sum - here);
}

/* The same with the water that stands there: that is level, whatever the ground below is. */
static gfloat
lifted_at (const LrgGroundRenderer *self,
           Tile                    *tile,
           gint                     x,
           gint                     z)
{
	const gfloat drawn = drawn_at (self, tile, x, z);
	gfloat       flood;

	if (tile->damp == NULL)
		return drawn;
	flood = flood_of (damp_at (tile, x, z));
	return flood > FILM ? MAX (drawn, height_at (tile, x, z) + flood) : drawn;
}

/* The four numbers of a texel of the heights where there is weather. */
static void
make_damp (const LrgGroundRenderer *self,
           Tile                    *tile,
           gint                     x,
           gint                     z,
           gfloat                   drawn,
           gfloat                  *out)
{
	const LrgGroundDampCell *cell;
	gfloat                   flood;
	gint                     i;
	gint                     k;

	out[0] = drawn;
	out[1] = DRY;
	out[2] = out[3] = 0.0f;
	if (tile->damp == NULL)
		return;
	cell = damp_at (tile, x, z);
	flood = flood_of (cell);
	if (flood > FILM)
		out[1] = flood - FILM;
	else
	{
		/* a film fills what lies lowest in the grain before it is a puddle */
		const gfloat film = 0.1f * (flood / FILM - 1.0f);

		out[1] = film;
		/* The shore is where the water would reach into the ground beside it: 0 lies there. */
		for (k = -1; k <= 1; k++)
			for (i = -1; i <= 1; i++)
			{
				const gfloat there = flood_of (damp_at (tile, x + i, z + k));

				if (there > FILM)
					out[1] = MAX (out[1], height_at (tile, x + i, z + k) + there - height_at (tile, x, z) - FILM);
			}
		out[1] = CLAMP (out[1], DRY, MIN (flood - FILM, 0.0f));
	}
	out[2] = (gfloat) cell->wet / 255.0f;
	/* two in one, that nothing may mix: whole mm of ice, and how frozen */
	out[3] = (gfloat) MIN (cell->ice, 200) + 0.99f * (gfloat) cell->frozen / 255.0f;
}

typedef struct
{
	Tile *tiles[9];         /* those round it, NULL where there is none */
} Around;

static void
find_around (LrgGroundRenderer *self,
             Tile              *tile,
             Around            *out)
{
	guint i;

	for (i = 0; i < 9; i++)
		out->tiles[i] = i == 4 ? tile : find_tile (self, tile->x + (gint) (i % 3) - 1, tile->z + (gint) (i / 3) - 1);
}

/* columns round a tile that a shadow may come from, and one more for what lies between two */
#define SHADOW_RIM ((gint) FAR_SHADOW + 3)
#define SHADOW_ROW (TILE + 2 * SHADOW_RIM + 1)

/* For each column in @rect the steepest way up to what stands before the sun; 0: nothing does.
 * @out has a row of TEXELS for each row, from column -1 on. */
static void
find_shadows (const LrgGroundRenderer *self,
              const Around            *around,
              const Rect              *rect,
              gfloat                  *out)
{
	static const gfloat ways[] = { 1.0f, 2.0f, 3.0f, 4.5f, 6.5f, 9.0f, FAR_SHADOW };
	gfloat              heights[SHADOW_ROW * SHADOW_ROW];
	const gfloat        far_x = self->sun[0] * FAR_SHADOW;
	const gfloat        far_z = self->sun[1] * FAR_SHADOW;
	const gint          n = rect->x1 - rect->x0 + 1;
	guint               w;
	gint                i;
	gint                k;

	/* the heights that may be asked for, in one piece */
	for (k = rect->z0 + MIN (whole_of (far_z), 0); k <= rect->z1 + MAX (whole_of (far_z), 0) + 1; k++)
		for (i = rect->x0 + MIN (whole_of (far_x), 0); i <= rect->x1 + MAX (whole_of (far_x), 0) + 1; i++)
		{
			gfloat     *height = &heights[(k + SHADOW_RIM) * SHADOW_ROW + i + SHADOW_RIM];
			const gint  tx = i < 0 ? -1 : i >= TILE ? 1 : 0;
			const gint  tz = k < 0 ? -1 : k >= TILE ? 1 : 0;
			Tile       *tile = around->tiles[(tz + 1) * 3 + tx + 1];

			/* its own rim knows most */
			if (i >= -RIM && k >= -RIM && i < ROW - RIM && k < ROW - RIM)
				*height = height_at (around->tiles[4], i, k);
			else if (tile != NULL)
				*height = height_at (tile, i - tx * TILE, k - tz * TILE);
			else
				*height = -1e6f;
		}
	for (k = rect->z0; k <= rect->z1; k++)
		memset (out + (k + 1) * TEXELS + rect->x0 + 1, 0, (gsize) n * sizeof *out);
	for (w = 0; w < G_N_ELEMENTS (ways); w++)
	{
		const gfloat u = ways[w] * self->sun[0];
		const gfloat v = ways[w] * self->sun[1];
		const gint   a = whole_of (u);
		const gint   b = whole_of (v);
		const gfloat f = u - (gfloat) a;
		const gfloat g = v - (gfloat) b;
		const gfloat p = (1.0f - f) * (1.0f - g);
		const gfloat q = f * (1.0f - g);
		const gfloat r = (1.0f - f) * g;
		const gfloat s = f * g;
		const gfloat per = 1.0f / (ways[w] * (gfloat) self->cell);

		for (k = rect->z0; k <= rect->z1; k++)
		{
			const gfloat *here = &heights[(k + SHADOW_RIM) * SHADOW_ROW + rect->x0 + SHADOW_RIM];
			const gfloat *there = here + b * SHADOW_ROW + a;
			gfloat       *steep = out + (k + 1) * TEXELS + rect->x0 + 1;

			for (i = 0; i < n; i++)
			{
				const gfloat up = (there[i] * p + there[i + 1] * q + there[i + SHADOW_ROW] * r + there[i + SHADOW_ROW + 1] * s - here[i]) * per;

				steep[i] = MAX (steep[i], up);
			}
		}
	}
}

/* @drawn is the drawn height of the column, @row floats a row. */
static inline void
make_slope (LrgGroundRenderer *self,
            Tile              *tile,
            const gfloat      *drawn,
            gint               row,
            gint               x,
            gint               z,
            gfloat            *out)
{
	const gfloat  per = 1.0f / (8.0f * (gfloat) self->cell);
	const gfloat *up = drawn - row;
	const gfloat *down = drawn + row;

	out[0] = (up[1] - up[-1] + 2.0f * (drawn[1] - drawn[-1]) + down[1] - down[-1]) * per;
	out[1] = (down[-1] - up[-1] + 2.0f * (down[0] - up[0]) + down[1] - up[1]) * per;
	out[2] = drawn[0] - cell_at (tile, x, z)->natural;
}

static guint8
to_byte (gfloat value)
{
	return (guint8) (CLAMP (value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

/* How a column lies, and what soils show. */
static void
make_state (LrgGroundRenderer   *self,
            const LrgGroundSoil *soils,
            Tile                *tile,
            gint                 x,
            gint                 z,
            guint8              *soil,
            guint8              *state)
{
	const LrgGroundCell *cell = cell_at (tile, x, z);
	const gfloat         here = cell->height;
	gfloat               near = 0.0f;
	gfloat               far;
	gfloat               hollow;
	gfloat               lies = 0.0f;

	near = 0.25f * (height_at (tile, x - 1, z) + height_at (tile, x + 1, z) + height_at (tile, x, z - 1) + height_at (tile, x, z + 1)) - here;
	far = 0.25f * (height_at (tile, x - 3, z) + height_at (tile, x + 3, z) + height_at (tile, x, z - 3) + height_at (tile, x, z + 3)) - here;
	hollow = (near + 0.45f * far) / (gfloat) self->cell;

	soil[0] = cell->soil < SOILS ? cell->soil : (guint8) FIRM;
	soil[1] = cell->below < SOILS ? cell->below : (guint8) FIRM;
	/* a thin layer lets see what is below, and one of 1 mm nothing else, so that it does not
	 * come all at once */
	soil[2] = cell->soil < SOILS ? to_byte (MAX (0.85f * (1.0f - cell->thickness / 0.03f), 1.0f - (cell->thickness - LRG_GROUND_FILM) / 0.02f)) : 0;
	soil[3] = 0;
	if (cell->soil < self->n_looks)
	{
		const LrgGroundSoil *is = &soils[cell->soil];
		const gfloat         off = cell->density - (gfloat) is->density;

		if (off < 0.0f)
			/* a dusting does not make it look broken up */
			lies = off / MAX ((gfloat) (is->density - is->loose), 1.0f) * CLAMP (cell->thickness / 0.02f, 0.0f, 1.0f);
		else
			lies = off / MAX ((gfloat) (is->tightest - is->density), 1.0f);
		/* where something was taken away, what was inside is out now */
		if (cell->spare && fabsf (lies) < 0.05f && here < cell->natural - 0.002f)
			lies = -0.45f;
	}
	state[0] = (guint8) lrintf (128.0f + 127.0f * CLAMP (lies, -1.0f, 1.0f));
	state[1] = to_byte (1.0f - 0.75f * CLAMP (hollow, 0.0f, 1.2f) / 1.2f);
	state[2] = to_byte (0.5f + 0.7f * hollow);
	state[3] = tile->part ? get_share (self, tile, x, z) : tile->edge[(z + 1) * TEXELS + x + 1];
}

/* The print of a column, if it is still there. */
static void
make_print (LrgGroundRenderer *self,
            Tile              *tile,
            gint               x,
            gint               z,
            guint8            *soil,
            guint16           *out)
{
	const LrgGroundCell *cell = cell_at (tile, x, z);
	Print               *print = &tile->prints[(z + 1) * TEXELS + x + 1];
	gfloat               rise;

	memset (out, 0, 4 * sizeof *out);
	if (print->deep == 0)
		return;
	if (print->fresh)
	{
		print->height = cell->height;
		print->fresh = FALSE;
	}
	rise = cell->height - print->height;
	if (rise > PRINT_BURIED || rise < -0.05f)
	{
		/* something lies on it, or it has gone down */
		print->deep = 0;
		return;
	}
	soil[3] = to_byte ((gfloat) print->deep / 255.0f * self->looks[soil[0]].holds * (1.0f - MAX (rise, 0.0f) / PRINT_BURIED));
	out[0] = to_half (print->angle);
	out[1] = to_half (print->along);
	out[2] = to_half (print->across);
	out[3] = to_half (print->half);
}

static gboolean
find_place (LrgGroundRenderer *self,
            Tile              *tile)
{
	guint i;
	guint k;

	if (tile->page >= 0 && self->pages[tile->page]->sky == self->sky)
		return TRUE;
	leave_page (self, tile);
	for (i = 0; i < self->n_pages && self->pages[i]->n > 0 && (self->pages[i]->n >= PAGE_TILES || self->pages[i]->sky != self->sky); i++)
		;
	if (i == MAX_PAGES)
	{
		if (!self->full)
			g_warning ("LrgGroundRenderer: more than %d tiles; the others are not drawn", MAX_PAGES * PAGE_TILES);
		self->full = TRUE;
		return FALSE;
	}
	if (i == self->n_pages)
		self->pages[self->n_pages++] = g_new0 (Page, 1);
	/* an empty one may change its kind */
	if (self->pages[i]->sky != self->sky)
	{
		self->pages[i]->sky = self->sky;
		if (self->pages[i]->maps[MAP_HEIGHTS] != 0 && IsWindowReady ())
			rlUnloadTexture (self->pages[i]->maps[MAP_HEIGHTS]);
		self->pages[i]->maps[MAP_HEIGHTS] = 0;
	}
	for (k = 0; self->pages[i]->used[k]; k++)
		;
	self->pages[i]->used[k] = TRUE;
	self->pages[i]->n++;
	tile->page = (gint) i;
	tile->slot = k;
	tile->all = rect_make (-1, -1, TEXELS - 2, TEXELS - 2);
	return TRUE;
}

static const gint map_formats[N_MAPS] = {
	RL_PIXELFORMAT_UNCOMPRESSED_R32, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
	RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16
};
static const guint map_bytes[N_MAPS] = { 4, 8, 4, 4, 8 };

static guint
make_map (gint     size,
          gint     format,
          gboolean smooth,
          gboolean repeats)
{
	const guint id = rlLoadTexture (NULL, size, size, format, 1);

	rlTextureParameters (id, RL_TEXTURE_MIN_FILTER, smooth ? RL_TEXTURE_FILTER_LINEAR : RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (id, RL_TEXTURE_MAG_FILTER, smooth ? RL_TEXTURE_FILTER_LINEAR : RL_TEXTURE_FILTER_NEAREST);
	rlTextureParameters (id, RL_TEXTURE_WRAP_S, repeats ? RL_TEXTURE_WRAP_REPEAT : RL_TEXTURE_WRAP_CLAMP);
	rlTextureParameters (id, RL_TEXTURE_WRAP_T, repeats ? RL_TEXTURE_WRAP_REPEAT : RL_TEXTURE_WRAP_CLAMP);
	return id;
}

static void
send_map (LrgGroundRenderer *self,
          Tile              *tile,
          guint              which,
          const Rect        *rect,
          gconstpointer      texels)
{
	Page      *page = self->pages[tile->page];
	const gint x = (gint) (tile->slot % PAGE_SIDE) * PITCH + rect->x0 + 1;
	const gint z = (gint) (tile->slot / PAGE_SIDE) * PITCH + rect->z0 + 1;
	const gint format = which == MAP_HEIGHTS && page->sky ? RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32 : map_formats[which];

	if (!IsWindowReady ())
		return;
	if (page->maps[which] == 0)
		page->maps[which] = make_map (PAGE, format, which == MAP_SLOPES || which == MAP_STATE, FALSE);
	rlUpdateTexture (page->maps[which], x, z, rect->x1 - rect->x0 + 1, rect->z1 - rect->z0 + 1, format, texels);
}

/* Makes the stale texels of a tile. */
static void
make_texels (LrgGroundRenderer   *self,
             const LrgGroundSoil *soils,
             Tile                *tile)
{
	Around     around;
	Rect       rect = tile->all;
	Rect       shade = tile->shade;
	Rect       wet = tile->wet;
	Rect       both;
	const Rect whole = rect_make (-1, -1, TEXELS - 2, TEXELS - 2);
	const guint high = self->sky ? 16u : map_bytes[MAP_HEIGHTS];
	guint      n;
	guint      at;
	gint       i;
	gint       k;
	guint      map;
	guint8    *to[N_MAPS];
	gfloat     drawn[(TEXELS + 2) * (TEXELS + 2)];
	gfloat     steep[TEXELS * TEXELS];
	/* once a page has a map of prints, a tile without any says so: there may be those of
	 * before a reset, or of the tile that had this place */
	const gboolean prints = tile->prints != NULL || self->pages[tile->page]->maps[MAP_PRINTS] != 0;

	rect_add (&shade, rect);
	if (tile->prints != NULL && !rect_is_empty (&rect) && self->pages[tile->page]->maps[MAP_PRINTS] == 0)
		rect = shade = whole;
	/* the heights are stale where all is, and where the weather is */
	rect_add (&wet, rect);
	both = shade;
	rect_add (&both, wet);
	n = (guint) ((both.x1 - both.x0 + 1) * (both.z1 - both.z0 + 1));
	g_byte_array_set_size (self->scratch, n * (high + 24u));
	to[0] = self->scratch->data;
	for (map = 1; map < N_MAPS; map++)
		to[map] = to[map - 1] + n * (map == 1u ? high : map_bytes[map - 1]);

	for (k = both.z0 - 1; k <= both.z1 + 1; k++)
		for (i = both.x0 - 1; i <= both.x1 + 1; i++)
			drawn[(k + 2) * (TEXELS + 2) + i + 2] = lifted_at (self, tile, i, k);
	if (!rect_is_empty (&shade))
	{
		if (self->has_sun)
		{
			find_around (self, tile, &around);
			find_shadows (self, &around, &shade, steep);
		}
		else
			memset (steep, 0, sizeof steep);
		for (at = 0, k = shade.z0; k <= shade.z1; k++)
			for (i = shade.x0; i <= shade.x1; i++, at++)
			{
				guint16 *half = (guint16 *) (gpointer) (to[MAP_SLOPES] + at * 8u);
				gfloat   slope[4];
				guint    c;

				make_slope (self, tile, &drawn[(k + 2) * (TEXELS + 2) + i + 2], TEXELS + 2, i, k, slope);
				slope[3] = steep[(k + 1) * TEXELS + i + 1];
				for (c = 0; c < 4; c++)
					half[c] = to_half (slope[c]);
			}
		send_map (self, tile, MAP_SLOPES, &shade, to[MAP_SLOPES]);
	}
	if (!rect_is_empty (&wet))
	{
		gfloat *height = (gfloat *) (gpointer) to[MAP_HEIGHTS];

		for (k = wet.z0; k <= wet.z1; k++)
			for (i = wet.x0; i <= wet.x1; i++)
			{
				const gfloat is = drawn[(k + 2) * (TEXELS + 2) + i + 2];

				if (self->sky)
				{
					make_damp (self, tile, i, k, is, height);
					height += 4;
				}
				else
					*height++ = is;
			}
		send_map (self, tile, MAP_HEIGHTS, &wet, to[MAP_HEIGHTS]);
	}
	if (!rect_is_empty (&rect))
	{
		if (!rect_is_empty (&tile->edge_stale))
			find_edge (tile);
		for (at = 0, k = rect.z0; k <= rect.z1; k++)
			for (i = rect.x0; i <= rect.x1; i++, at++)
			{
				make_state (self, soils, tile, i, k, to[MAP_SOILS] + at * 4u, to[MAP_STATE] + at * 4u);
				if (tile->prints != NULL)
					make_print (self, tile, i, k, to[MAP_SOILS] + at * 4u, (guint16 *) (gpointer) (to[MAP_PRINTS] + at * 8u));
				else
					memset (to[MAP_PRINTS] + at * 8u, 0, 8);
			}
		send_map (self, tile, MAP_SOILS, &rect, to[MAP_SOILS]);
		send_map (self, tile, MAP_STATE, &rect, to[MAP_STATE]);
		if (prints)
			send_map (self, tile, MAP_PRINTS, &rect, to[MAP_PRINTS]);
	}
	rect_clear (&tile->all);
	rect_clear (&tile->shade);
	rect_clear (&tile->wet);
	tile->sent = TRUE;
	self->did_tiles++;
	self->did_columns += n;
}

/* ==== the window for the cut ==== */

/* less than lrg_ground_edge() ever is */
#define FIELD_RIM 40

static void
send_cut (LrgGroundRenderer *self,
          gint               x,
          gint               z,
          Tile              *tile)
{
	const gint a = x & (WINDOW - 1);
	const gint b = z & (WINDOW - 1);
	guint8     texels[LRG_GROUND_TILE * LRG_GROUND_TILE];
	guint8     filled = 0;
	guint      at = (guint) (b * WINDOW + a);
	gint       k;

	memset (texels, 0, sizeof texels);
	if (tile != NULL && tile->sent)
		for (k = 0; k < TILE; k++)
			memcpy (texels + k * TILE, tile->edge + (k + 1) * TEXELS + 1, LRG_GROUND_TILE);
	/* all of a field is drawn, so nothing else is */
	if (tile != NULL && tile->sent && tile->field)
	{
		const Tile *before[2] = { find_tile (self, x - 1, z), find_tile (self, x, z - 1) };

		gint        i;

		for (k = 0; k < TILE; k++)
			for (i = 0; i < TILE; i++)
				texels[k * TILE + i] = get_share (self, tile, i, k);
		/* Its mesh begins at its first column, and between that and the one before it, which
		 * is no part of it, the map goes from nothing to all.  With as little as this there
		 * the cut begins behind that column and not before it. */
		for (k = 0; k < TILE; k++)
		{
			if (before[0] == NULL || !is_shown (before[0]))
				texels[k * TILE] = MIN (texels[k * TILE], FIELD_RIM);
			if (before[1] == NULL || !is_shown (before[1]))
				texels[k] = MIN (texels[k], FIELD_RIM);
		}
	}
	for (k = 0; k < TILE * TILE; k++)
		filled |= texels[k];
	self->held[at].x = x;
	self->held[at].z = z;
	self->held[at].used = TRUE;
	if (filled == 0 && !self->held[at].filled)
		return;
	self->held[at].filled = filled != 0;
	if (!IsWindowReady ())
		return;
	if (self->cut_map == 0)
	{
		g_autofree guint8 *none = g_malloc0 (CUT * CUT);

		self->cut_map = rlLoadTexture (none, CUT, CUT, RL_PIXELFORMAT_UNCOMPRESSED_GRAYSCALE, 1);
		rlTextureParameters (self->cut_map, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_LINEAR);
		rlTextureParameters (self->cut_map, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_LINEAR);
		rlTextureParameters (self->cut_map, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_REPEAT);
		rlTextureParameters (self->cut_map, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_REPEAT);
	}
	rlUpdateTexture (self->cut_map, a * TILE, b * TILE, TILE, TILE, RL_PIXELFORMAT_UNCOMPRESSED_GRAYSCALE, texels);
}

static void
move_window (LrgGroundRenderer *self)
{
	const gint x = (gint) floor (self->eye[0] / (self->cell * TILE));
	const gint z = (gint) floor (self->eye[2] / (self->cell * TILE));
	gint       i;
	gint       k;

	if (self->placed && self->middle[0] == x && self->middle[1] == z)
		return;
	for (k = z - WINDOW / 2; k < z + WINDOW / 2; k++)
		for (i = x - WINDOW / 2; i < x + WINDOW / 2; i++)
		{
			const guint at = (guint) ((k & (WINDOW - 1)) * WINDOW + (i & (WINDOW - 1)));

			if (self->placed && self->held[at].used && self->held[at].x == i && self->held[at].z == k)
				continue;
			send_cut (self, i, k, find_tile (self, i, k));
		}
	self->middle[0] = x;
	self->middle[1] = z;
	self->placed = TRUE;
}

static gfloat
get_window (const LrgGroundRenderer *self)
{
	return (gfloat) (self->cell * TILE * (WINDOW / 2 - 1));
}

/* ==== the object ==== */

static void
lrg_ground_renderer_finalize (GObject *object)
{
	LrgGroundRenderer *self = LRG_GROUND_RENDERER (object);
	guint              i;

	lrg_ground_renderer_release_gpu (self);
	for (i = 0; i < SOILS; i++)
		g_free (self->pictures[i]);
	for (i = 0; i < self->n_pages; i++)
		g_free (self->pages[i]);
	g_ptr_array_unref (self->shown);
	g_ptr_array_unref (self->tiles);
	g_array_unref (self->instances);
	g_byte_array_unref (self->scratch);
	g_clear_object (&self->ground);
	G_OBJECT_CLASS (lrg_ground_renderer_parent_class)->finalize (object);
}

static void
lrg_ground_renderer_class_init (LrgGroundRendererClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_ground_renderer_finalize;
}

static void
lrg_ground_renderer_init (LrgGroundRenderer *self)
{
	guint i;

	self->tiles = g_ptr_array_new_with_free_func (free_tile);
	self->shown = g_ptr_array_new ();
	self->instances = g_array_new (FALSE, FALSE, sizeof (Instance));
	self->scratch = g_byte_array_new ();
	self->budget = 64;
	self->flat_from = -1.0f;
	self->field[2] = self->field[3] = -1;
	self->grain_stale = TRUE;
	for (i = 0; i < SOILS; i++)
	{
		lrg_ground_look_init (&self->looks[i], LRG_GROUND_SOIL_CLAY);
		self->size[i] = 1.0f;
	}
	/* the firm floor: hard earth */
	self->looks[FIRM].wetness = 0.1f;
	self->looks[FIRM].holds = 0.0f;
	self->looks[FIRM].clods = 0.0f;
	/* only where there is something to draw on: a server needs none */
	if (IsWindowReady ())
		_lrg_ground_begin_grains ();
	lrg_prewarm_track (LRG_PREWARMABLE (self));
}

LrgGroundRenderer *
lrg_ground_renderer_new (LrgGround *ground)
{
	LrgGroundRenderer *self;

	g_return_val_if_fail (LRG_IS_GROUND (ground), NULL);
	self = g_object_new (LRG_TYPE_GROUND_RENDERER, NULL);
	self->ground = g_object_ref (ground);
	self->cell = lrg_ground_get_cell (ground);
	find_looks (self);
	return self;
}

LrgGround *
lrg_ground_renderer_get_ground (LrgGroundRenderer *self)
{
	g_return_val_if_fail (LRG_IS_GROUND_RENDERER (self), NULL);
	return self->ground;
}

static gfloat
within (gfloat value,
        gfloat low,
        gfloat high)
{
	return value >= low ? MIN (value, high) : low;
}

static void
make_all_stale (LrgGroundRenderer *self)
{
	guint i;

	for (i = 0; i < self->tiles->len; i++)
	{
		Tile *tile = g_ptr_array_index (self->tiles, i);

		tile->all = rect_make (-1, -1, TEXELS - 2, TEXELS - 2);
	}
	self->waiting = TRUE;
}

void
lrg_ground_renderer_set_look (LrgGroundRenderer   *self,
                              guint                soil,
                              const LrgGroundLook *look)
{
	LrgGroundLook *to;
	guint          i;

	g_return_if_fail (LRG_IS_GROUND_RENDERER (self));
	g_return_if_fail (look != NULL);
	g_return_if_fail (soil < SOILS);
	find_looks (self);
	to = &self->looks[soil];
	/* how deep prints are has the look in it */
	if (to->holds < look->holds || to->holds > look->holds)
		make_all_stale (self);
	to->grain = (LrgGroundSoilKind) CLAMP ((gint) look->grain, 0, (gint) LRG_GROUND_SOIL_SNOW);
	for (i = 0; i < 3; i++)
		to->color[i] = within (look->color[i], 0.0f, 1.0f);
	to->torn = within (look->torn, 0.0f, 4.0f);
	to->packed = within (look->packed, 0.0f, 4.0f);
	to->roughness = within (look->roughness, 0.04f, 1.0f);
	to->wetness = within (look->wetness, 0.0f, 1.0f);
	to->relief = within (look->relief, 0.0f, 4.0f);
	to->clods = within (look->clods, 0.0f, 1.0f);
	to->holds = within (look->holds, 0.0f, 1.0f);
	to->dust = within (look->dust, 0.0f, 1.0f);
}

gboolean
lrg_ground_renderer_get_look (LrgGroundRenderer *self,
                              guint              soil,
                              LrgGroundLook     *out)
{
	g_return_val_if_fail (LRG_IS_GROUND_RENDERER (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	find_looks (self);
	if (soil >= SOILS || (soil >= self->n_looks && soil != FIRM))
		return FALSE;
	*out = self->looks[soil];
	return TRUE;
}

void
lrg_ground_renderer_set_image (LrgGroundRenderer *self,
                               guint              soil,
                               GrlImage          *image,
                               gfloat             size)
{
	g_return_if_fail (LRG_IS_GROUND_RENDERER (self));
	g_return_if_fail (soil < SOILS);
	g_clear_pointer (&self->pictures[soil], g_free);
	self->grain_stale = TRUE;
	if (image != NULL)
	{
		Image copy = ImageCopy (*(const Image *) grl_image_get_handle (image));

		ImageFormat (&copy, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
		if (copy.width != GRAIN_SIZE || copy.height != GRAIN_SIZE)
			ImageResize (&copy, GRAIN_SIZE, GRAIN_SIZE);
		if (copy.data != NULL)
			self->pictures[soil] = g_memdup2 (copy.data, GRAIN_SIZE * GRAIN_SIZE * 4u);
		UnloadImage (copy);
		self->size[soil] = within (size, 0.01f, 1000.0f);
	}
}

void
lrg_ground_renderer_set_wetness (LrgGroundRenderer *self,
                                 gfloat             wetness)
{
	g_return_if_fail (LRG_IS_GROUND_RENDERER (self));
	self->wetness = within (wetness, 0.0f, 1.0f);
}

void
lrg_ground_renderer_set_rain (LrgGroundRenderer *self,
                              gfloat             rain,
                              gdouble            time)
{
	g_return_if_fail (LRG_IS_GROUND_RENDERER (self));
	/* a drizzle has half as many drops as heavy rain, not a fiftieth */
	self->rain[0] = rain > 0.0f ? sqrtf (within (rain / 40.0f, 0.0f, 1.0f)) : 0.0f;
	/* drops begin anew after a quarter of an hour, and floats are exact until then */
	self->rain[1] = isfinite (time) ? (gfloat) (time - 1000.0 * floor (time / 1000.0)) : 0.0f;
}

void
lrg_ground_renderer_set_field (LrgGroundRenderer *self,
                               gdouble            x,
                               gdouble            z,
                               gdouble            half_x,
                               gdouble            half_z)
{
	const gdouble side = self != NULL ? self->cell * TILE : 1.0;
	gint          i;
	gint          k;
	guint         t;

	g_return_if_fail (LRG_IS_GROUND_RENDERER (self));
	self->field[0] = self->field[1] = 0;
	self->field[2] = self->field[3] = -1;
	if (half_x > 0.0 && half_z > 0.0 && fabs (x) < 1e6 && fabs (z) < 1e6)
	{
		half_x = MIN (half_x, 1e4);
		half_z = MIN (half_z, 1e4);
		self->inside[0] = (gint) ceil ((x - half_x) / self->cell - 1e-6);
		self->inside[1] = (gint) ceil ((z - half_z) / self->cell - 1e-6);
		self->inside[2] = (gint) floor ((x + half_x) / self->cell + 1e-6);
		self->inside[3] = (gint) floor ((z + half_z) / self->cell + 1e-6);
		self->field[0] = (gint) floor ((x - half_x) / side + 1e-6);
		self->field[1] = (gint) floor ((z - half_z) / side + 1e-6);
		self->field[2] = MAX ((gint) ceil ((x + half_x) / side - 1e-6) - 1, self->field[0]);
		self->field[3] = MAX ((gint) ceil ((z + half_z) / side - 1e-6) - 1, self->field[1]);
		while ((gint64) (self->field[2] - self->field[0] + 1) * (self->field[3] - self->field[1] + 1) > MAX_FIELD)
		{
			if (self->field[2] - self->field[0] > self->field[3] - self->field[1])
			{
				self->field[0]++;
				self->field[2]--;
			}
			else
			{
				self->field[1]++;
				self->field[3]--;
			}
		}
	}
	for (k = self->field[1]; k <= self->field[3]; k++)
		for (i = self->field[0]; i <= self->field[2]; i++)
			(void) add_tile (self, i, k);
	for (t = 0; t < self->tiles->len; t++)
	{
		Tile *tile = g_ptr_array_index (self->tiles, t);

		tile->field = in_field (self, tile->x, tile->z);
		/* with its last column, which is the first one of the next */
		tile->part = tile->field && (tile->x * TILE < self->inside[0] || tile->z * TILE < self->inside[1] ||
		                             (tile->x + 1) * TILE > self->inside[2] || (tile->z + 1) * TILE > self->inside[3]);
		tile->sent = FALSE;
		tile->all = rect_make (-1, -1, TEXELS - 2, TEXELS - 2);
	}
	self->known = FALSE;
	self->placed = FALSE;
}

void
lrg_ground_renderer_set_flat_from (LrgGroundRenderer *self,
                                   gfloat             distance)
{
	g_return_if_fail (LRG_IS_GROUND_RENDERER (self));
	self->flat_from = distance;
}

void
lrg_ground_renderer_set_origin (LrgGroundRenderer *self,
                                gdouble            x,
                                gdouble            y,
                                gdouble            z)
{
	g_return_if_fail (LRG_IS_GROUND_RENDERER (self));
	self->origin[0] = x;
	self->origin[1] = y;
	self->origin[2] = z;
}

void
lrg_ground_renderer_set_budget (LrgGroundRenderer *self,
                                guint              tiles)
{
	g_return_if_fail (LRG_IS_GROUND_RENDERER (self));
	self->budget = MAX (tiles, 1u);
}

/* ==== prints ==== */

void
lrg_ground_renderer_add_print (LrgGroundRenderer *self,
                               const gdouble     *from,
                               const gdouble     *to,
                               const gdouble     *ahead,
                               gdouble            length,
                               gdouble            width,
                               gdouble            along,
                               LrgGroundTread     tread,
                               gdouble            depth)
{
	gdouble way;
	gdouble aside;
	gdouble back;
	gdouble front;
	gdouble half;
	gdouble reach;
	gfloat  angle;
	guint8  deep;
	gint    low[2];
	gint    high[2];
	gint    x;
	gint    z;

	g_return_if_fail (LRG_IS_GROUND_RENDERER (self));
	g_return_if_fail (from != NULL && to != NULL && ahead != NULL);
	if (!(fabs (from[0]) + fabs (from[1]) + fabs (to[0]) + fabs (to[1]) < 4e6) || !(length > 0.0) || !(width > 0.0) ||
	    !(depth > 0.0) || !isfinite (along) || !isfinite (ahead[0]) || !isfinite (ahead[1]))
		return;
	way = (to[0] - from[0]) * ahead[0] + (to[1] - from[1]) * ahead[1];
	aside = (to[1] - from[1]) * ahead[0] - (to[0] - from[0]) * ahead[1];
	/* one that slides across smears its print */
	if (fabs (way) > 4.0 || fabs (aside) > MAX (0.35 * fabs (way), 0.02))
		return;
	length = MIN (length, 4.0);
	half = CLAMP (0.5 * width, 0.01, 0.98);
	back = -0.5 * length - MAX (way, 0.0);
	front = 0.5 * length + MAX (-way, 0.0);
	reach = hypot (half, MAX (front, -back)) + 1.5 * self->cell;
	angle = (gfloat) atan2 (ahead[1], ahead[0]);
	deep = to_byte ((gfloat) depth / PRINT_FULL);
	low[0] = (gint) floor ((to[0] - reach) / self->cell);
	low[1] = (gint) floor ((to[1] - reach) / self->cell);
	high[0] = (gint) ceil ((to[0] + reach) / self->cell);
	high[1] = (gint) ceil ((to[1] + reach) / self->cell);
	for (z = low[1]; z <= high[1]; z++)
		for (x = low[0]; x <= high[0]; x++)
		{
			const gdouble dx = x * self->cell - to[0];
			const gdouble dz = z * self->cell - to[1];
			const gdouble u = dx * ahead[0] + dz * ahead[1];
			const gdouble v = dz * ahead[0] - dx * ahead[1];
			Print         print;
			gint          tx;
			gint          tz;

			/* a column more on each side: whatever lies within has it on all corners */
			if (u < back - 0.5 * self->cell || u > front + 0.5 * self->cell || fabs (v) > half + 1.42 * self->cell)
				continue;
			memset (&print, 0, sizeof print);
			print.angle = angle;
			/* what is ahead was rolled over earlier when it goes back: the tread is one line */
			print.along = (gfloat) (along + u - PRINT_WRAP * floor ((along + u) / PRINT_WRAP));
			print.across = (gfloat) v;
			print.half = (gfloat) half + (gfloat) CLAMP ((gint) tread, 0, 4);
			print.deep = deep;
			print.fresh = TRUE;
			/* all tiles that have this column among their texels */
			for (tz = floor_div (z - 1, TILE); tz <= floor_div (z + 1, TILE); tz++)
				for (tx = floor_div (x - 1, TILE); tx <= floor_div (x + 1, TILE); tx++)
				{
					Tile      *tile = find_tile (self, tx, tz);
					const gint i = x - tx * TILE;
					const gint k = z - tz * TILE;

					if (i < -1 || k < -1 || i > TEXELS - 2 || k > TEXELS - 2)
						continue;
					if (tile == NULL)
					{
						gboolean there = FALSE;
						guint    n = lrg_ground_get_n_tiles (self->ground);

						/* the wheel may have touched it in this very step */
						for (; n > 0u && !there; n--)
						{
							gint c;
							gint r;

							there = lrg_ground_get_tile (self->ground, n - 1u, &c, &r, NULL) && c == tx * TILE && r == tz * TILE;
						}
						if (!there)
							continue;
						tile = add_tile (self, tx, tz);
						/* the ground may forget it before the next picture */
						tile->sim = TRUE;
						self->known = FALSE;
					}
					if (tile->prints == NULL)
						tile->prints = g_new0 (Print, TEXELS * TEXELS);
					tile->prints[(k + 1) * TEXELS + i + 1] = print;
					rect_add (&tile->all, rect_make (i, k, i, k));
					self->waiting = TRUE;
				}
		}
}

void
lrg_ground_renderer_clear_prints (LrgGroundRenderer *self)
{
	guint i;

	g_return_if_fail (LRG_IS_GROUND_RENDERER (self));
	for (i = 0; i < self->tiles->len; i++)
	{
		Tile *tile = g_ptr_array_index (self->tiles, i);

		if (tile->prints == NULL)
			continue;
		g_clear_pointer (&tile->prints, g_free);
		tile->all = rect_make (-1, -1, TEXELS - 2, TEXELS - 2);
		self->waiting = TRUE;
	}
}

gfloat
lrg_ground_renderer_get_print (LrgGroundRenderer *self,
                               gdouble            x,
                               gdouble            z,
                               gfloat            *out_along,
                               gfloat            *out_across,
                               LrgGroundTread    *out_tread)
{
	Tile        *tile;
	const Print *print;
	gint         i;
	gint         k;

	g_return_val_if_fail (LRG_IS_GROUND_RENDERER (self), 0.0f);
	if (!(fabs (x) < 1e6) || !(fabs (z) < 1e6))
		return 0.0f;
	i = (gint) floor (x / self->cell + 0.5);
	k = (gint) floor (z / self->cell + 0.5);
	tile = find_tile (self, floor_div (i, TILE), floor_div (k, TILE));
	if (tile == NULL || tile->prints == NULL)
		return 0.0f;
	print = &tile->prints[(k - tile->z * TILE + 1) * TEXELS + i - tile->x * TILE + 1];
	if (print->deep == 0 || fabsf (print->across) > print->half - floorf (print->half))
		return 0.0f;
	if (out_along != NULL)
		*out_along = print->along;
	if (out_across != NULL)
		*out_across = print->across;
	if (out_tread != NULL)
		*out_tread = (LrgGroundTread) (gint) floorf (print->half);
	return (gfloat) print->deep / 255.0f * PRINT_FULL;
}

/* ==== each picture ==== */

/* Where the sun is; what is in shadow is worked out again when it has moved by a degree. */
static void
find_sun (LrgGroundRenderer *self,
          LrgLightSet       *lights)
{
	gfloat   way[3] = { 0.0f, -1.0f, 0.0f };
	gboolean has = FALSE;
	gfloat   level;
	gfloat   x = 0.0f;
	gfloat   z = 0.0f;
	guint    i;

	if (lights != NULL)
		has = lrg_light_set_get_directional (lights, way, NULL);
	level = hypotf (way[0], way[2]);
	/* a steep one throws none that are to be seen */
	has = has && way[1] < 0.0f && -way[1] < 2.5f * level;
	if (has)
	{
		x = -way[0] / level;
		z = -way[2] / level;
	}
	if (has == self->has_sun && (!has || x * self->sun[0] + z * self->sun[1] > 0.99985f))
		return;
	self->has_sun = has;
	self->sun[0] = x;
	self->sun[1] = z;
	for (i = 0; i < self->tiles->len; i++)
	{
		Tile *tile = g_ptr_array_index (self->tiles, i);

		tile->shade = rect_make (-1, -1, TEXELS - 2, TEXELS - 2);
	}
	self->waiting = TRUE;
}

typedef struct
{
	Tile   *tile;
	gdouble away;
} Stale;

static gint
by_distance (gconstpointer a,
             gconstpointer b)
{
	const gdouble x = ((const Stale *) a)->away;
	const gdouble y = ((const Stale *) b)->away;

	return x < y ? -1 : x > y;
}

guint
lrg_ground_renderer_update (LrgGroundRenderer *self,
                            LrgLightSet       *lights,
                            const gdouble     *eye)
{
	g_autoptr(GArray) stale = NULL;
	LrgGroundSoil     soils[LRG_GROUND_SOILS];
	const gdouble     side = self != NULL ? self->cell * TILE : 1.0;
	guint             n;
	guint             i;

	g_return_val_if_fail (LRG_IS_GROUND_RENDERER (self), 0);
	g_return_val_if_fail (eye != NULL, 0);
	memcpy (self->eye, eye, sizeof self->eye);
	find_looks (self);
	find_sun (self, lights);
	if (!self->known || self->revision != _lrg_ground_get_revision (self->ground))
	{
		self->revision = _lrg_ground_get_revision (self->ground);
		self->known = TRUE;
		self->waiting = TRUE;
		follow_ground (self);
		follow_weather (self);
	}
	if (self->sky)
		follow_slowly (self);
	if (self->tiles->len > 0)
		move_window (self);
	if (!self->waiting)
		return 0;
	self->waiting = FALSE;
	stale = g_array_new (FALSE, FALSE, sizeof (Stale));
	g_ptr_array_set_size (self->shown, 0);
	for (i = 0; i < self->tiles->len; i++)
	{
		Tile *tile = g_ptr_array_index (self->tiles, i);

		if (!is_shown (tile))
		{
			/* nothing to see there any more, and the terrain comes back */
			if (tile->page >= 0)
			{
				leave_page (self, tile);
				if (self->held[(tile->z & (WINDOW - 1)) * WINDOW + (tile->x & (WINDOW - 1))].x == tile->x &&
				    self->held[(tile->z & (WINDOW - 1)) * WINDOW + (tile->x & (WINDOW - 1))].z == tile->z)
					send_cut (self, tile->x, tile->z, NULL);
			}
			continue;
		}
		if (!rect_is_empty (&tile->all) || !rect_is_empty (&tile->shade) || !rect_is_empty (&tile->wet))
		{
			const gdouble x = (tile->x + 0.5) * side - eye[0];
			const gdouble z = (tile->z + 0.5) * side - eye[2];
			Stale         one;

			one.tile = tile;
			one.away = x * x + z * z;
			g_array_append_val (stale, one);
		}
		g_ptr_array_add (self->shown, tile);
	}
	if (stale->len == 0)
		return 0;
	memset (soils, 0, sizeof soils);
	for (i = 0; i < self->n_looks; i++)
		(void) lrg_ground_get_soil (self->ground, i, &soils[i]);
	if (stale->len > self->budget)
	{
		g_array_sort (stale, by_distance);
		self->waiting = TRUE;
	}
	n = MIN (stale->len, self->budget);
	for (i = 0; i < n; i++)
	{
		Tile          *tile = g_array_index (stale, Stale, i).tile;
		const gboolean edge = !rect_is_empty (&tile->all);
		const guint    at = (guint) ((tile->z & (WINDOW - 1)) * WINDOW + (tile->x & (WINDOW - 1)));

		if (!find_place (self, tile))
			continue;
		make_texels (self, soils, tile);
		if (edge && self->held[at].used && self->held[at].x == tile->x && self->held[at].z == tile->z)
			send_cut (self, tile->x, tile->z, tile);
	}
	return n;
}

guint
lrg_ground_renderer_get_n_tiles (LrgGroundRenderer *self)
{
	g_return_val_if_fail (LRG_IS_GROUND_RENDERER (self), 0);
	return self->shown->len;
}

gboolean
lrg_ground_renderer_get_tile (LrgGroundRenderer *self,
                              guint              index,
                              gint              *out_column,
                              gint              *out_row,
                              gboolean          *out_whole)
{
	const Tile *tile;

	g_return_val_if_fail (LRG_IS_GROUND_RENDERER (self), FALSE);
	if (index >= self->shown->len)
		return FALSE;
	tile = g_ptr_array_index (self->shown, index);
	if (out_column != NULL)
		*out_column = tile->x * TILE;
	if (out_row != NULL)
		*out_row = tile->z * TILE;
	if (out_whole != NULL)
		*out_whole = tile->field && !tile->part;
	return TRUE;
}

gboolean
lrg_ground_renderer_get_vertex (LrgGroundRenderer *self,
                                guint              index,
                                guint              i,
                                guint              k,
                                gdouble           *out_position,
                                gfloat            *out_normal,
                                gfloat            *out_done)
{
	Tile  *tile;
	gfloat slope[4];

	g_return_val_if_fail (LRG_IS_GROUND_RENDERER (self), FALSE);
	g_return_val_if_fail (out_position != NULL, FALSE);
	if (index >= self->shown->len || i > LRG_GROUND_TILE || k > LRG_GROUND_TILE)
		return FALSE;
	tile = g_ptr_array_index (self->shown, index);
	out_position[0] = (tile->x * TILE + (gint) i) * self->cell;
	out_position[1] = drawn_at (self, tile, (gint) i, (gint) k);
	out_position[2] = (tile->z * TILE + (gint) k) * self->cell;
	if (out_normal != NULL)
	{
		gfloat drawn[9];
		gfloat size;
		gint   n;

		for (n = 0; n < 9; n++)
			drawn[n] = drawn_at (self, tile, (gint) i + n % 3 - 1, (gint) k + n / 3 - 1);
		make_slope (self, tile, &drawn[4], 3, (gint) i, (gint) k, slope);
		size = sqrtf (1.0f + slope[0] * slope[0] + slope[1] * slope[1]);
		out_normal[0] = -slope[0] / size;
		out_normal[1] = 1.0f / size;
		out_normal[2] = -slope[1] / size;
	}
	if (out_done != NULL)
		*out_done = (gfloat) get_share (self, tile, (gint) i, (gint) k) / 255.0f;
	return TRUE;
}

void
lrg_ground_renderer_get_work (LrgGroundRenderer *self,
                              guint64           *out_tiles,
                              guint64           *out_columns)
{
	g_return_if_fail (LRG_IS_GROUND_RENDERER (self));
	if (out_tiles != NULL)
		*out_tiles = self->did_tiles;
	if (out_columns != NULL)
		*out_columns = self->did_columns;
}

/* ==== on the graphics chip ==== */

#define GL_TEXTURE_2D         (0x0DE1)
#define GL_TEXTURE_2D_ARRAY   (0x8C1A)
#define GL_RGBA               (0x1908)
#define GL_RGBA8              (0x8058)
#define GL_UNSIGNED_BYTE      (0x1401)
#define GL_MIN_FILTER         (0x2801)
#define GL_MAG_FILTER         (0x2800)
#define GL_WRAP_S             (0x2802)
#define GL_WRAP_T             (0x2803)
#define GL_ANISOTROPY         (0x84FE)
#define GL_LINEAR             (0x2601)
#define GL_LINEAR_MIPS_LINEAR (0x2703)
#define GL_REPEAT             (0x2901)

typedef void (*BindTextureFn) (guint target, guint id);

static BindTextureFn
get_bind (void)
{
	static BindTextureFn bind = NULL;

	if (bind == NULL)
		bind = (BindTextureFn) rlGetProcAddress ("glBindTexture");
	return bind;
}

/* The grains, and the pictures that soils have. */
static gboolean
make_grain (LrgGroundRenderer *self)
{
	void (*gen) (gint, guint *) = (void (*) (gint, guint *)) rlGetProcAddress ("glGenTextures");
	void (*image) (guint, gint, gint, gint, gint, gint, gint, guint, guint, gconstpointer) =
		(void (*) (guint, gint, gint, gint, gint, gint, gint, guint, guint, gconstpointer)) rlGetProcAddress ("glTexImage3D");
	void (*sub) (guint, gint, gint, gint, gint, gint, gint, gint, guint, guint, gconstpointer) =
		(void (*) (guint, gint, gint, gint, gint, gint, gint, gint, guint, guint, gconstpointer)) rlGetProcAddress ("glTexSubImage3D");
	void (*parameter) (guint, guint, gint) = (void (*) (guint, guint, gint)) rlGetProcAddress ("glTexParameteri");
	void (*mips) (guint) = (void (*) (guint)) rlGetProcAddress ("glGenerateMipmap");
	BindTextureFn      bind = get_bind ();
	guint              layers = N_GRAINS;
	guint              i;

	if (gen == NULL || image == NULL || sub == NULL || parameter == NULL || mips == NULL || bind == NULL)
		return FALSE;
	for (i = 0; i < SOILS; i++)
		if (self->pictures[i] != NULL)
			self->layer[i] = layers++;
	if (self->grain != 0)
		rlUnloadTexture (self->grain);
	rlDrawRenderBatchActive ();
	rlActiveTextureSlot (0);
	gen (1, &self->grain);
	bind (GL_TEXTURE_2D_ARRAY, self->grain);
	image (GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, GRAIN_SIZE, GRAIN_SIZE, (gint) layers, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	for (i = 0; i < N_GRAINS; i++)
		sub (GL_TEXTURE_2D_ARRAY, 0, 0, 0, (gint) i, GRAIN_SIZE, GRAIN_SIZE, 1, GL_RGBA, GL_UNSIGNED_BYTE, _lrg_ground_wait_grain ((Grain) i));
	for (i = 0; i < SOILS; i++)
		if (self->pictures[i] != NULL)
			sub (GL_TEXTURE_2D_ARRAY, 0, 0, 0, (gint) self->layer[i], GRAIN_SIZE, GRAIN_SIZE, 1, GL_RGBA, GL_UNSIGNED_BYTE, self->pictures[i]);
	mips (GL_TEXTURE_2D_ARRAY);
	parameter (GL_TEXTURE_2D_ARRAY, GL_MIN_FILTER, GL_LINEAR_MIPS_LINEAR);
	parameter (GL_TEXTURE_2D_ARRAY, GL_MAG_FILTER, GL_LINEAR);
	parameter (GL_TEXTURE_2D_ARRAY, GL_WRAP_S, GL_REPEAT);
	parameter (GL_TEXTURE_2D_ARRAY, GL_WRAP_T, GL_REPEAT);
	parameter (GL_TEXTURE_2D_ARRAY, GL_ANISOTROPY, 4);
	bind (GL_TEXTURE_2D_ARRAY, 0);
	self->grain_stale = FALSE;
	return TRUE;
}

gchar *
_lrg_ground_make_lit_source (const gchar *varyings,
                             const gchar *shade)
{
	/* samplers of materials that ground does not have: they would take the units that it
	 * needs, and some drivers count them although nothing reads them */
	static const gchar *const unused[] = {
		"uniform sampler2D emissionMap;\n", "uniform sampler2D normalMap;\n", "uniform sampler2D metallicMap;\n",
		"uniform sampler2D ormMap;\n", "uniform sampler2D heightMap;\n"
	};
	/* and those that go when there are too few units */
	static const gchar *const rare[] = {
		"uniform sampler2D lrgEnvBrdfLut;\n", "uniform sampler2D lrgDecalData;\n", "uniform sampler2D lrgDecalAtlas;\n",
		"uniform sampler2D lrgScreenAux;\n", "uniform sampler2D lrgScreenIndirect;\n", "uniform sampler2D lrgScreenColor;\n",
		"uniform sampler2D lrgWetNoise;\n", "uniform sampler2D lrgWetRipple;\n", "uniform sampler2D lrgWetCover;\n",
		"uniform sampler2D lrgVoxMap;\n"
	};
	GString *text = g_string_new (LRG_GLSL_HEADER);
	GString *library = g_string_new (lrg_light_set_get_glsl_library ());
	guint    i;

	for (i = 0; i < G_N_ELEMENTS (unused) + G_N_ELEMENTS (rare); i++)
	{
		const gchar      *line = i < G_N_ELEMENTS (unused) ? unused[i] : rare[i - G_N_ELEMENTS (unused)];
		g_autofree gchar *name = NULL;
		g_autofree gchar *instead = NULL;

		if (i >= G_N_ELEMENTS (unused) && lrg_light_set_has_all_units_private ())
			break;
		name = g_strndup (line + strlen ("uniform sampler2D "), strlen (line) - strlen ("uniform sampler2D ") - 2u);
		instead = g_strdup_printf ("#define %s texture0\n", name);
		g_string_replace (library, line, instead, 0);
	}
	/* the ground knows its own shadows better than a map of them does */
	g_string_replace (library, "* lrg_sun_shade(p, ng)", "* (lrg_sun_shade(p, ng) * groundSun)", 0);
	g_string_append (text, varyings);
	g_string_append (text, "out vec4 finalColor;\nfloat groundSun = 1.0;\n");
	g_string_append (text, library->str);
	g_string_append (text, shade);
	g_string_free (library, TRUE);
	return g_string_free_and_steal (text);
}

static gboolean
make_program (Program     *out,
              const gchar *vertex,
              const gchar *fragment)
{
	g_autoptr(GError) error = NULL;
	guint             i;
	gint              unit = 0;

	out->shader = lrg_glsl_shader_new_from_memory (vertex, fragment, &error);
	if (out->shader == NULL)
	{
		g_warning ("LrgGroundRenderer: %s", error != NULL ? error->message : "its shader did not compile");
		return FALSE;
	}
	out->id = ((const Shader *) grl_shader_get_handle (out->shader))->id;
	rlEnableShader (out->id);
	for (i = 0; i < N_UNIFORMS; i++)
	{
		out->at[i] = rlGetLocationUniform (out->id, uniform_names[i]);
		if (i >= U_HEIGHTS)
		{
			/* 0 is that of texture0, which nothing reads */
			unit = (gint) (i - U_HEIGHTS) + 1;
			if (out->at[i] >= 0)
				rlSetUniform (out->at[i], &unit, RL_SHADER_UNIFORM_INT, 1);
		}
	}
	rlDisableShader ();
	return TRUE;
}

/* The grid in three finenesses, over the same vertices. */
static void
make_grid (LrgGroundRenderer *self)
{
	g_autoptr(GArray) vertices = g_array_new (FALSE, FALSE, 3 * sizeof (gfloat));
	guint             detail;
	gint              i;
	gint              k;
	gint              side;

	for (k = 0; k <= TILE; k++)
		for (i = 0; i <= TILE; i++)
		{
			const gfloat v[3] = { (gfloat) i, (gfloat) k, 0.0f };

			g_array_append_vals (vertices, v, 1);
		}
	/* the lower edge of the walls: north, south, west, east */
	for (side = 0; side < 4; side++)
		for (i = 0; i <= TILE; i++)
		{
			const gfloat a = (gfloat) i;
			const gfloat b = side % 2 == 0 ? 0.0f : (gfloat) TILE;
			const gfloat v[3] = { side < 2 ? a : b, side < 2 ? b : a, 1.0f };

			g_array_append_vals (vertices, v, 1);
		}
	self->vao = rlLoadVertexArray ();
	rlEnableVertexArray (self->vao);
	self->vbo = rlLoadVertexBuffer (vertices->data, (gint) (vertices->len * 3u * sizeof (gfloat)), FALSE);
	rlSetVertexAttribute (0, 3, RL_FLOAT, FALSE, 0, 0);
	rlEnableVertexAttribute (0);
	rlDisableVertexArray ();
	for (detail = 0; detail < DETAILS; detail++)
	{
		g_autoptr(GArray) index = g_array_new (FALSE, FALSE, sizeof (guint16));
		const gint        step = 1 << detail;

		for (k = 0; k < TILE; k += step)
			for (i = 0; i < TILE; i += step)
			{
				const guint16 a = (guint16) (k * (TILE + 1) + i);
				const guint16 b = (guint16) (a + step);
				const guint16 c = (guint16) (a + step * (TILE + 1));
				const guint16 d = (guint16) (c + step);
				/* the diagonal turns: no direction is seen in it */
				const gboolean odd = ((i + k) / step) % 2 != 0;
				const guint16 all[6] = { a, c, odd ? b : d, odd ? b : a, odd ? c : d, odd ? d : b };

				g_array_append_vals (index, all, 6);
			}
		for (side = 0; side < 4; side++)
			for (i = 0; i < TILE; i += step)
			{
				const gint    low = (TILE + 1) * (TILE + 1) + side * (TILE + 1);
				const gint    fixed = side % 2 == 0 ? 0 : TILE;
				const guint16 a = (guint16) (side < 2 ? fixed * (TILE + 1) + i : i * (TILE + 1) + fixed);
				const guint16 b = (guint16) (side < 2 ? a + step : a + step * (TILE + 1));
				const guint16 all[6] = { a, b, (guint16) (low + i), b, (guint16) (low + i + step), (guint16) (low + i) };

				g_array_append_vals (index, all, 6);
			}
		self->n_index[detail] = (gint) index->len;
		self->index[detail] = rlLoadVertexBufferElement (index->data, (gint) (index->len * sizeof (guint16)), FALSE);
	}
	rlDisableVertexBufferElement ();
	rlDisableVertexBuffer ();
}

static gboolean
ensure_gpu (LrgGroundRenderer *self)
{
	if (!IsWindowReady ())
		return FALSE;
	if (!self->tried)
	{
		g_autofree gchar *fragment = _lrg_ground_make_lit_source (GROUND_VARYINGS_GLSL, ground_shade_glsl);

		self->tried = TRUE;
		self->ok = make_program (&self->picture, ground_vs, fragment) && make_program (&self->depth, ground_vs, ground_depth_fs);
		if (self->ok)
			make_grid (self);
	}
	if (self->ok && self->grain_stale)
		self->ok = make_grain (self);
	if (self->ok && !self->tried_sky && (self->sky || lrg_ground_has_weather (self->ground)))
	{
		g_autofree gchar *vertex = g_strconcat (LRG_GLSL_HEADER, GROUND_SKY_GLSL, ground_vs + strlen (LRG_GLSL_HEADER), NULL);
		g_autofree gchar *fragment = _lrg_ground_make_lit_source (GROUND_SKY_GLSL GROUND_VARYINGS_GLSL, ground_shade_glsl);

		/* without it the ground is there, and looks dry */
		self->tried_sky = TRUE;
		self->ok_sky = make_program (&self->picture_sky, vertex, fragment);
	}
	return self->ok;
}

static gboolean
lrg_ground_renderer_prewarm (LrgPrewarmable *prewarmable)
{
	return ensure_gpu (LRG_GROUND_RENDERER (prewarmable));
}

static void
lrg_ground_renderer_prewarmable_init (LrgPrewarmableInterface *iface)
{
	iface->prewarm = lrg_ground_renderer_prewarm;
}

static void
forget_lights (LrgGroundRenderer *self)
{
	if (self->lights != NULL && self->picture.shader != NULL)
		lrg_light_set_forget_shader (self->lights, self->picture.shader);
	if (self->lights != NULL && self->picture_sky.shader != NULL)
		lrg_light_set_forget_shader (self->lights, self->picture_sky.shader);
	g_clear_object (&self->lights);
}

void
lrg_ground_renderer_release_gpu (LrgGroundRenderer *self)
{
	guint i;
	guint k;

	g_return_if_fail (LRG_IS_GROUND_RENDERER (self));
	forget_lights (self);
	if (IsWindowReady ())
	{
		for (i = 0; i < self->n_pages; i++)
			for (k = 0; k < N_MAPS; k++)
				if (self->pages[i]->maps[k] != 0)
					rlUnloadTexture (self->pages[i]->maps[k]);
		if (self->cut_map != 0)
			rlUnloadTexture (self->cut_map);
		if (self->grain != 0)
			rlUnloadTexture (self->grain);
		if (self->vao != 0)
			rlUnloadVertexArray (self->vao);
		if (self->vbo != 0)
			rlUnloadVertexBuffer (self->vbo);
		for (i = 0; i < DETAILS; i++)
			if (self->index[i] != 0)
				rlUnloadVertexBuffer (self->index[i]);
		if (self->stream != 0)
			rlUnloadVertexBuffer (self->stream);
	}
	for (i = 0; i < self->n_pages; i++)
		memset (self->pages[i]->maps, 0, sizeof self->pages[i]->maps);
	g_clear_object (&self->picture.shader);
	g_clear_object (&self->depth.shader);
	g_clear_object (&self->picture_sky.shader);
	self->cut_map = self->grain = self->vao = self->vbo = self->stream = self->stream_room = 0;
	memset (self->index, 0, sizeof self->index);
	memset (self->held, 0, sizeof self->held);
	self->tried = self->ok = self->tried_sky = self->ok_sky = self->placed = FALSE;
	self->grain_stale = TRUE;
	/* a new window gets it all again */
	make_all_stale (self);
}

/* The order of what is drawn: by page and by how fine, each a run of instances. */
typedef struct
{
	guint page;
	guint detail;
	guint first;
	guint n;
} Run;

/* the pages that a program draws */
#define DRAW_PLAIN 1u
#define DRAW_SKY   2u

static guint
choose (LrgGroundRenderer *self,
        guint              kinds,
        const Matrix      *clip,
        GArray            *runs)
{
	const gdouble  side = self->cell * TILE;
	LrgDrawFrustum frustum;
	const gboolean cull = lrg_draw_cull_frustum_from_matrix (&frustum, *clip);
	guint          page;
	guint          detail;
	guint          i;

	g_array_set_size (self->instances, 0);
	for (page = 0; page < self->n_pages; page++)
	{
		if ((kinds & (self->pages[page]->sky ? DRAW_SKY : DRAW_PLAIN)) == 0u)
			continue;
		for (detail = 0; detail < DETAILS; detail++)
		{
			Run run;

			run.page = page;
			run.detail = detail;
			run.first = self->instances->len;
			for (i = 0; i < self->shown->len; i++)
			{
				const Tile   *tile = g_ptr_array_index (self->shown, i);
				const gfloat  x = (gfloat) (tile->x * side - self->origin[0]);
				const gfloat  z = (gfloat) (tile->z * side - self->origin[2]);
				const gdouble away = MAX (fabs ((tile->x + 0.5) * side - self->eye[0]), fabs ((tile->z + 0.5) * side - self->eye[2])) / self->cell;
				/* a cell is some pixels then */
				const guint   fine = away < 250.0 ? 0u : away < 600.0 ? 1u : 2u;
				Instance      one;

				if (tile->page != (gint) page || !tile->sent || fine != detail)
					continue;
				if (cull)
				{
					const gfloat min[3] = { x, (gfloat) (tile->low - self->origin[1] - 0.05), z };
					const gfloat max[3] = { x + (gfloat) side, (gfloat) (tile->high + tile->flood - self->origin[1] + 0.05), z + (gfloat) side };

					if (!lrg_draw_cull_frustum_box_visible (&frustum, min, max))
						continue;
				}
				one.tile[0] = x;
				one.tile[1] = z;
				one.tile[2] = (gfloat) ((tile->slot % PAGE_SIDE) * PITCH);
				one.tile[3] = (gfloat) ((tile->slot / PAGE_SIDE) * PITCH);
				/* noise and grain go on over tiles, and floats are exact enough so far */
				one.more[0] = (gfloat) ((tile->x * TILE) & 0xffff);
				one.more[1] = (gfloat) ((tile->z * TILE) & 0xffff);
				one.more[2] = tile->part ? 0.75f : tile->field ? 1.0f : 0.0f;
				one.more[3] = tile->damp != NULL ? 1.0f : 0.0f;
				g_array_append_val (self->instances, one);
			}
			run.n = self->instances->len - run.first;
			if (run.n > 0)
				g_array_append_val (runs, run);
		}
	}
	return self->instances->len;
}

static void
set_uniform (const Program *program,
             Uniform        which,
             gconstpointer  value,
             gint           type,
             gint           n)
{
	if (program->at[which] >= 0)
		rlSetUniform (program->at[which], value, type, n);
}

static gfloat
to_linear (gfloat value)
{
	return powf (value, 2.2f);
}

void
_lrg_ground_renderer_set_looks (LrgGroundRenderer *self,
                                guint              id)
{
	gfloat a[SOILS][4];
	gfloat b[SOILS][4];
	gfloat c[SOILS][4];
	gfloat d[SOILS][4];
	guint  i;
	guint  k;

	for (i = 0; i < SOILS; i++)
	{
		static const Grain   grains[] = { GRAIN_SAND, GRAIN_GRAVEL, GRAIN_CRUMBS, GRAIN_SMEAR, GRAIN_SMEAR, GRAIN_SNOW };
		const LrgGroundLook *look = &self->looks[i];
		const Grain          grain = grains[look->grain];

		for (k = 0; k < 3; k++)
			a[i][k] = to_linear (look->color[k]);
		a[i][3] = look->roughness;
		b[i][0] = to_linear (look->torn);
		b[i][1] = to_linear (look->packed);
		b[i][2] = look->wetness;
		b[i][3] = look->relief;
		c[i][0] = (gfloat) grain;
		c[i][1] = 1.0f / _lrg_ground_get_grain_side (grain);
		c[i][2] = self->pictures[i] != NULL ? (gfloat) self->layer[i] : -1.0f;
		c[i][3] = 1.0f / self->size[i];
		d[i][0] = look->clods;
		d[i][1] = look->grain == LRG_GROUND_SOIL_SNOW ? 1.0f : 0.0f;
		d[i][2] = look->grain == LRG_GROUND_SOIL_GRAVEL ? 1.0f : 0.0f;
		d[i][3] = 0.0f;
	}
	rlSetUniform (rlGetLocationUniform (id, "groundLookA"), a, RL_SHADER_UNIFORM_VEC4, (gint) SOILS);
	rlSetUniform (rlGetLocationUniform (id, "groundLookB"), b, RL_SHADER_UNIFORM_VEC4, (gint) SOILS);
	rlSetUniform (rlGetLocationUniform (id, "groundLookC"), c, RL_SHADER_UNIFORM_VEC4, (gint) SOILS);
	rlSetUniform (rlGetLocationUniform (id, "groundLookD"), d, RL_SHADER_UNIFORM_VEC4, (gint) SOILS);
	rlSetUniform (rlGetLocationUniform (id, "groundWet"), &self->wetness, RL_SHADER_UNIFORM_FLOAT, 1);
}

/* Draws with a program that is in use and has what is its own. */
static guint
draw_tiles (LrgGroundRenderer *self,
            const Program     *program,
            guint              kinds,
            guint              first_map)
{
	g_autoptr(GArray) runs = g_array_new (FALSE, FALSE, sizeof (Run));
	BindTextureFn     bind = get_bind ();
	const Matrix      view = rlGetMatrixModelview ();
	const Matrix      projection = rlGetMatrixProjection ();
	const Matrix      clip = lrg_draw_cull_mul (projection, view);
	const gfloat      window = get_window (self);
	const gfloat      flat_from = self->flat_from >= 0.0f ? MIN (self->flat_from, window) : window;
	gfloat            frame[4];
	gfloat            eye[3];
	guint             n = choose (self, kinds, &clip, runs);
	guint             i;
	guint             k;

	if (n == 0)
		return 0;
	if (n > self->stream_room)
	{
		if (self->stream != 0)
			rlUnloadVertexBuffer (self->stream);
		self->stream_room = n + n / 2u + 32u;
		self->stream = rlLoadVertexBuffer (NULL, (gint) (self->stream_room * sizeof (Instance)), TRUE);
	}
	rlUpdateVertexBuffer (self->stream, self->instances->data, (gint) (n * sizeof (Instance)), 0);

	frame[0] = (gfloat) self->cell;
	frame[1] = (gfloat) self->origin[1];
	frame[2] = 0.75f * flat_from - 0.001f;
	frame[3] = 0.95f * flat_from;
	for (i = 0; i < 3; i++)
		eye[i] = (gfloat) (self->eye[i] - self->origin[i]);
	rlEnableShader (program->id);
	if (program->at[U_VIEW] >= 0)
		rlSetUniformMatrix (program->at[U_VIEW], view);
	if (program->at[U_PROJECTION] >= 0)
		rlSetUniformMatrix (program->at[U_PROJECTION], projection);
	set_uniform (program, U_FRAME, frame, RL_SHADER_UNIFORM_VEC4, 1);
	set_uniform (program, U_EYE, eye, RL_SHADER_UNIFORM_VEC3, 1);
	if (first_map < N_MAPS)
	{
		rlActiveTextureSlot (N_MAPS + 1);
		bind (GL_TEXTURE_2D_ARRAY, self->grain);
	}
	rlEnableDepthTest ();
	rlDisableBackfaceCulling ();
	rlEnableVertexArray (self->vao);
	for (i = 0; i < runs->len; i++)
	{
		const Run  *run = &g_array_index (runs, Run, i);
		const Page *page = self->pages[run->page];

		for (k = 0; k < N_MAPS; k++)
		{
			rlActiveTextureSlot ((gint) k + 1);
			bind (GL_TEXTURE_2D, page->maps[k]);
		}
		rlEnableVertexBuffer (self->stream);
		for (k = 0; k < 2; k++)
		{
			rlSetVertexAttribute (k + 1u, 4, RL_FLOAT, FALSE, sizeof (Instance), (gint) (run->first * sizeof (Instance) + k * 16u));
			rlEnableVertexAttribute (k + 1u);
			rlSetVertexAttributeDivisor (k + 1u, 1);
		}
		rlEnableVertexBufferElement (self->index[run->detail]);
		rlDrawVertexArrayElementsInstanced (0, self->n_index[run->detail], NULL, (gint) run->n);
	}
	rlDisableVertexArray ();
	rlDisableVertexBuffer ();
	rlDisableVertexBufferElement ();
	for (k = N_MAPS + 1; k > 0; k--)
	{
		rlActiveTextureSlot ((gint) k);
		bind (GL_TEXTURE_2D, 0);
		bind (GL_TEXTURE_2D_ARRAY, 0);
	}
	rlActiveTextureSlot (0);
	rlEnableBackfaceCulling ();
	rlDisableShader ();
	return n;
}

void
_lrg_ground_renderer_set_finer (LrgGroundRenderer *self,
                                LrgGroundRenderer *finer)
{
	self->finer = finer;
}

GrlShader *
_lrg_ground_renderer_get_shader (LrgGroundRenderer *self)
{
	return self->picture.shader;
}

guint
_lrg_ground_renderer_get_grain (LrgGroundRenderer *self)
{
	return ensure_gpu (self) ? self->grain : 0;
}

void
_lrg_ground_renderer_get_origin (LrgGroundRenderer *self,
                                 gdouble           *out)
{
	memcpy (out, self->origin, sizeof self->origin);
}

static gboolean
has_pages (const LrgGroundRenderer *self,
           gboolean                 sky)
{
	guint i;

	for (i = 0; i < self->n_pages; i++)
		if (self->pages[i]->n > 0 && (self->pages[i]->sky != 0) == sky)
			return TRUE;
	return FALSE;
}

/* What the program for weather has more. */
static void
set_sky (LrgGroundRenderer *self,
         const Program     *program)
{
	static const gfloat none[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	gfloat              sky[SOILS][4];
	guint               i;

	for (i = 0; i < SOILS; i++)
	{
		sky[i][0] = (gfloat) self->field_damp[i].wet / 255.0f;
		sky[i][1] = (gfloat) self->field_damp[i].frozen / 255.0f;
		sky[i][2] = (gfloat) self->field_damp[i].ice;
		sky[i][3] = i + 1u == SOILS && self->n_looks < SOILS ? 0.0f : _lrg_ground_get_natural_wetness (self->ground, i);
	}
	set_uniform (program, U_SKY, sky, RL_SHADER_UNIFORM_VEC4, (gint) SOILS);
	set_uniform (program, U_RAIN, self->rain, RL_SHADER_UNIFORM_VEC2, 1);
	/* it knows how wet it is: rain on the level's surfaces would make it wet once more */
	set_uniform (program, U_TAKE, none, RL_SHADER_UNIFORM_VEC4, 1);
}

static guint
draw_picture (LrgGroundRenderer *self,
              LrgLightSet       *lights,
              const Program     *program,
              guint              kinds)
{
	if (!lrg_light_set_bind_shader (lights, program->shader))
		return 0;
	lrg_material_reset_uniforms (program->id);
	rlEnableShader (program->id);
	_lrg_ground_renderer_set_looks (self, program->id);
	if (program == &self->picture_sky)
		set_sky (self, program);
	lrg_ground_renderer_bind_cut (self->finer, program->id, lrg_light_set_get_next_unit_private (lights));
	return draw_tiles (self, program, kinds, 0);
}

guint
lrg_ground_renderer_draw (LrgGroundRenderer *self,
                          LrgLightSet       *lights)
{
	guint drawn;

	g_return_val_if_fail (LRG_IS_GROUND_RENDERER (self), 0);
	g_return_val_if_fail (LRG_IS_LIGHT_SET (lights), 0);
	if (self->shown->len == 0 || !ensure_gpu (self))
		return 0;
	rlDrawRenderBatchActive ();
	if (self->lights != lights)
	{
		forget_lights (self);
		self->lights = g_object_ref (lights);
	}
	/* while weather begins or ends, there are pages of both kinds */
	if (self->ok_sky && has_pages (self, TRUE))
	{
		drawn = draw_picture (self, lights, &self->picture_sky, DRAW_SKY);
		if (has_pages (self, FALSE))
			drawn += draw_picture (self, lights, &self->picture, DRAW_PLAIN);
		return drawn;
	}
	return draw_picture (self, lights, &self->picture, DRAW_PLAIN | DRAW_SKY);
}

guint
lrg_ground_renderer_draw_depth (LrgGroundRenderer *self,
                                LrgShadowRenderer *shadows)
{
	gfloat light[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gint   mode = 0;

	g_return_val_if_fail (LRG_IS_GROUND_RENDERER (self), 0);
	if (self->shown->len == 0 || !ensure_gpu (self))
		return 0;
	if (shadows != NULL)
	{
		if (!lrg_shadow_renderer_get_pass_state (shadows, &mode, light, NULL))
			return 0;
		mode++;
	}
	rlDrawRenderBatchActive ();
	rlEnableShader (self->depth.id);
	set_uniform (&self->depth, U_PASS, &mode, RL_SHADER_UNIFORM_INT, 1);
	set_uniform (&self->depth, U_LIGHT, light, RL_SHADER_UNIFORM_VEC4, 1);
	lrg_ground_renderer_bind_cut (self->finer, self->depth.id, N_MAPS + 2);
	return draw_tiles (self, &self->depth, DRAW_PLAIN | DRAW_SKY, N_MAPS);
}

const gchar *
lrg_ground_renderer_get_cut_glsl (void)
{
	return GROUND_CUT_GLSL;
}

void
lrg_ground_renderer_bind_cut (LrgGroundRenderer *self,
                              guint              program,
                              gint               unit)
{
	gfloat  at[4] = { 0.0f, 0.0f, 1.0f, 0.0f };
	gfloat  eye[2] = { 0.0f, 0.0f };
	gdouble side;

	g_return_if_fail (self == NULL || LRG_IS_GROUND_RENDERER (self));
	if (program == 0 || !IsWindowReady ())
		return;
	rlEnableShader (program);
	if (self != NULL && self->cut_map != 0 && self->placed)
	{
		const gdouble round = self->cell * CUT;

		side = self->cell * TILE;
		at[0] = (gfloat) (self->origin[0] - round * floor (self->origin[0] / round));
		at[1] = (gfloat) (self->origin[2] - round * floor (self->origin[2] / round));
		at[2] = (gfloat) (1.0 / self->cell);
		at[3] = get_window (self);
		if (self->flat_from >= 0.0f)
			at[3] = MIN (at[3], self->flat_from);
		/* the corner of the tile that the eye is over: it does not move with each step */
		eye[0] = (gfloat) (self->middle[0] * side - self->origin[0]);
		eye[1] = (gfloat) (self->middle[1] * side - self->origin[2]);
		rlActiveTextureSlot (unit);
		get_bind () (GL_TEXTURE_2D, self->cut_map);
		rlActiveTextureSlot (0);
	}
	rlSetUniform (rlGetLocationUniform (program, "lrgGroundCutAt"), at, RL_SHADER_UNIFORM_VEC4, 1);
	rlSetUniform (rlGetLocationUniform (program, "lrgGroundCutEye"), eye, RL_SHADER_UNIFORM_VEC2, 1);
	rlSetUniform (rlGetLocationUniform (program, "lrgGroundCut"), &unit, RL_SHADER_UNIFORM_INT, 1);
	rlDisableShader ();
}
