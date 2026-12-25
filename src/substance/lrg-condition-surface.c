/* lrg-condition-surface.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-condition-private.h"

#define NONE G_MAXUINT32

/*
 * The spots are kept in the order of a tree that halves the shape again and again
 * along its longest way.  So a coarser detail is no other map: spot k of m is the run
 * from k n / m to (k + 1) n / m of the n fine ones, next to each other in space.
 */
struct _LrgConditionSurface
{
	GObject            parent_instance;
	guint              n;
	gdouble            area;
	gboolean           textured;
	guint              width;        /* of the picture the spots lie in */
	guint              height;
	guint32           *texels;       /* spot by pixel, NULL without */
	LrgConditionLevel *levels[18];   /* 2^i spots; the last one has all */
};

#define FINEST 17

G_DEFINE_FINAL_TYPE (LrgConditionSurface, lrg_condition_surface, G_TYPE_OBJECT)

typedef struct
{
	gfloat  position[3];
	gfloat  normal[3];
	gfloat  area;
	guint32 id;
	gfloat  key;
} Cell;

static void
level_free (LrgConditionLevel *level)
{
	if (level == NULL)
		return;
	g_free (level->area);
	g_free (level->position);
	g_free (level->link);
	g_free (level->reach);
	g_free (level->fall);
	g_free (level->step);
	g_free (level->lowest);
	g_free (level->down);
	g_free (level);
}

static void
lrg_condition_surface_finalize (GObject *object)
{
	LrgConditionSurface *self = LRG_CONDITION_SURFACE (object);
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (self->levels); i++)
		level_free (self->levels[i]);
	g_free (self->texels);
	G_OBJECT_CLASS (lrg_condition_surface_parent_class)->finalize (object);
}

static void
lrg_condition_surface_class_init (LrgConditionSurfaceClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_condition_surface_finalize;
}

static void
lrg_condition_surface_init (LrgConditionSurface *self)
{
}

/* ==========================================================================
 * Order and links
 * ========================================================================== */

static gint
by_key (gconstpointer a,
        gconstpointer b)
{
	const Cell *x = a;
	const Cell *y = b;

	if (x->key != y->key)
		return x->key < y->key ? -1 : 1;
	return x->id < y->id ? -1 : x->id > y->id;
}

static void
halve (Cell    *cells,
       guint    n,
       guint    depth,
       guint    k,
       gfloat   turn)
{
	const guint low = (guint) (((guint64) k * n) >> depth);
	const guint high = (guint) (((guint64) (k + 1) * n) >> depth);
	gfloat      least[6];
	gfloat      most[6];
	guint       best = 0;
	guint       i;
	guint       j;

	if (high - low < 2 || depth > 16)
		return;
	for (j = 0; j < 6; j++)
	{
		least[j] = G_MAXFLOAT;
		most[j] = -G_MAXFLOAT;
	}
	for (i = low; i < high; i++)
		for (j = 0; j < 6; j++)
		{
			const gfloat v = j < 3 ? cells[i].position[j] : cells[i].normal[j - 3] * turn;

			least[j] = MIN (least[j], v);
			most[j] = MAX (most[j], v);
		}
	for (j = 1; j < 6; j++)
		if (most[j] - least[j] > (most[best] - least[best]) * 1.0001f)
			best = j;
	for (i = low; i < high; i++)
		cells[i].key = best < 3 ? cells[i].position[best] : cells[i].normal[best - 3] * turn;
	qsort (cells + low, high - low, sizeof (Cell), by_key);
	halve (cells, n, depth + 1, 2 * k, turn);
	halve (cells, n, depth + 1, 2 * k + 1, turn);
}

/* Highest first, and all links of a spot together. */
static gint
by_height (gconstpointer a,
           gconstpointer b,
           gpointer      user_data)
{
	const LrgConditionLevel *level = user_data;
	const guint32            x = level->link[2 * *(const guint32 *) a];
	const guint32            y = level->link[2 * *(const guint32 *) b];
	const gfloat             hx = level->position[3 * x + 1];
	const gfloat             hy = level->position[3 * y + 1];

	if (hx != hy)
		return hx > hy ? -1 : 1;
	return x < y ? -1 : x > y;
}

/* Which of two is higher, how steep it is, and which spots have none below. */
static void
level_slope (LrgConditionLevel *level)
{
	g_autofree gfloat *down = g_new0 (gfloat, level->n);
	guint              i;

	level->fall = g_new0 (gfloat, MAX (level->n_links, 1));
	level->lowest = g_new0 (guint8, level->n);
	for (i = 0; i < level->n_links; i++)
	{
		guint32     *link = level->link + 2 * i;
		const gfloat drop = level->position[3 * link[0] + 1] - level->position[3 * link[1] + 1];

		if (drop < 0.0f)
		{
			const guint32 other = link[0];

			link[0] = link[1];
			link[1] = other;
		}
		if (fabsf (drop) > 0.02f * level->step[i])
			level->fall[i] = fabsf (drop) / MAX (level->step[i], 1e-9f) * level->reach[i] * level->step[i];
		down[link[0]] += level->fall[i];
	}
	for (i = 0; i < level->n_links; i++)
		if (level->fall[i] > 0.0f)
			level->fall[i] /= down[level->link[2 * i]];
	for (i = 0; i < level->n; i++)
		level->lowest[i] = down[i] <= 0.0f;
	level->down = g_new (guint32, MAX (level->n_links, 1));
	for (i = 0; i < level->n_links; i++)
		if (level->fall[i] > 0.0f)
			level->down[level->n_down++] = i;
	g_sort_array (level->down, level->n_down, sizeof (guint32), by_height, level);
}

static LrgConditionLevel *
level_new (guint n)
{
	LrgConditionLevel *level = g_new0 (LrgConditionLevel, 1);

	level->n = n;
	level->area = g_new0 (gfloat, n);
	level->position = g_new0 (gfloat, 3 * n);
	return level;
}

/* Takes the cells in the order of the tree. */
static LrgConditionLevel *
finest_level (LrgConditionSurface *self,
              const Cell          *cells,
              guint                n)
{
	LrgConditionLevel *level = level_new (n);
	guint              i;

	self->n = n;
	self->area = 0.0;
	for (i = 0; i < n; i++)
	{
		level->area[i] = cells[i].area;
		memcpy (level->position + 3 * i, cells[i].position, 3 * sizeof (gfloat));
		self->area += cells[i].area;
	}
	self->levels[FINEST] = level;
	return level;
}

const LrgConditionLevel *
_lrg_condition_surface_level (LrgConditionSurface *self,
                              guint                detail)
{
	const LrgConditionLevel *fine = self->levels[FINEST];
	g_autoptr(GHashTable)    seen = NULL;
	g_autoptr(GArray)        links = NULL;
	g_autoptr(GArray)        reach = NULL;
	LrgConditionLevel       *level;
	guint                    at = 0;
	guint                    i;
	guint                    j;

	if (detail >= self->n)
		return fine;
	while ((2u << at) <= detail)
		at++;
	detail = 1u << at;
	if (self->levels[at] != NULL)
		return self->levels[at];

	level = level_new (detail);
	for (i = 0; i < self->n; i++)
	{
		const guint k = _lrg_condition_parent (i, self->n, detail);

		level->area[k] += fine->area[i];
		for (j = 0; j < 3; j++)
			level->position[3 * k + j] += fine->position[3 * i + j] * fine->area[i];
	}
	for (i = 0; i < detail; i++)
		for (j = 0; j < 3; j++)
			level->position[3 * i + j] /= MAX (level->area[i], 1e-20f);

	/* the borders between two are those of their spots, added */
	seen = g_hash_table_new (g_direct_hash, g_direct_equal);
	links = g_array_new (FALSE, FALSE, 2 * sizeof (guint32));
	reach = g_array_new (FALSE, FALSE, sizeof (gfloat));
	for (i = 0; i < fine->n_links; i++)
	{
		guint32     pair[2];
		const gfloat width = fine->reach[i] * fine->step[i];
		gpointer    key;
		guint       known;

		pair[0] = _lrg_condition_parent (fine->link[2 * i], self->n, detail);
		pair[1] = _lrg_condition_parent (fine->link[2 * i + 1], self->n, detail);
		if (pair[0] == pair[1])
			continue;
		if (pair[0] > pair[1])
		{
			const guint32 other = pair[0];

			pair[0] = pair[1];
			pair[1] = other;
		}
		key = GUINT_TO_POINTER (pair[0] * detail + pair[1] + 1);
		known = GPOINTER_TO_UINT (g_hash_table_lookup (seen, key));
		if (known == 0)
		{
			g_array_append_val (links, pair);
			g_array_append_val (reach, width);
			g_hash_table_insert (seen, key, GUINT_TO_POINTER (reach->len));
		}
		else
		{
			g_array_index (reach, gfloat, known - 1) += width;
		}
	}
	level->n_links = reach->len;
	level->step = g_new0 (gfloat, MAX (level->n_links, 1));
	level->link = (guint32 *) (gpointer) g_array_free (g_steal_pointer (&links), FALSE);
	level->reach = (gfloat *) (gpointer) g_array_free (g_steal_pointer (&reach), FALSE);
	for (i = 0; i < level->n_links; i++)
	{
		const gfloat *a = level->position + 3 * level->link[2 * i];
		const gfloat *b = level->position + 3 * level->link[2 * i + 1];
		const gfloat  d = sqrtf ((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));

		level->step[i] = MAX (d, 1e-6f);
		level->reach[i] /= level->step[i];
	}
	level_slope (level);
	self->levels[at] = level;
	return level;
}

const guint32 *
_lrg_condition_surface_texels (LrgConditionSurface *self,
                               guint               *width,
                               guint               *height)
{
	*width = self->width;
	*height = self->height;
	return self->texels;
}

guint
_lrg_condition_surface_detail (LrgConditionSurface *self,
                               guint                detail)
{
	guint d = 1;

	if (detail >= self->n)
		return self->n;
	while (d * 2 <= detail)
		d *= 2;
	return d;
}

/* ==========================================================================
 * Flat pieces
 * ========================================================================== */

LrgConditionSurface *
lrg_condition_surface_new_grid (guint   columns,
                                guint   rows,
                                gdouble width,
                                gdouble height)
{
	LrgConditionSurface *self;
	LrgConditionLevel   *level;
	g_autofree Cell     *cells = NULL;
	gdouble              dx;
	gdouble              dy;
	guint                n;
	guint                i;
	guint                links = 0;

	if (columns < 2 || rows < 2 || columns > LRG_CONDITION_MAX_CELLS || rows > LRG_CONDITION_MAX_CELLS / columns
	    || !(width > 1e-6 && width < 1e5) || !(height > 1e-6 && height < 1e5))
		return NULL;
	n = columns * rows;
	dx = width / columns;
	dy = height / rows;
	cells = g_new0 (Cell, n);
	for (i = 0; i < n; i++)
	{
		cells[i].position[0] = (gfloat) ((i % columns + 0.5) * dx);
		cells[i].position[1] = (gfloat) (-(gdouble) (i / columns) * dy - 0.5 * dy);
		cells[i].area = (gfloat) (dx * dy);
		cells[i].id = i;
	}
	halve (cells, n, 0, 0, 0.0f);

	self = g_object_new (LRG_TYPE_CONDITION_SURFACE, NULL);
	self->textured = TRUE;
	self->width = columns;
	self->height = rows;
	self->texels = g_new (guint32, n);
	for (i = 0; i < n; i++)
		self->texels[cells[i].id] = i;
	level = finest_level (self, cells, n);
	level->n_links = (columns - 1) * rows + columns * (rows - 1);
	level->link = g_new (guint32, 2 * level->n_links);
	level->reach = g_new (gfloat, level->n_links);
	level->step = g_new (gfloat, level->n_links);
	for (i = 0; i < n; i++)
	{
		if (i % columns + 1 < columns)
		{
			level->link[2 * links] = self->texels[i];
			level->link[2 * links + 1] = self->texels[i + 1];
			level->reach[links] = (gfloat) (dy / dx);
			level->step[links++] = (gfloat) dx;
		}
		if (i + columns < n)
		{
			level->link[2 * links] = self->texels[i];
			level->link[2 * links + 1] = self->texels[i + columns];
			level->reach[links] = (gfloat) (dx / dy);
			level->step[links++] = (gfloat) dy;
		}
	}
	level_slope (level);
	return self;
}

/* ==========================================================================
 * Meshes
 * ========================================================================== */

typedef struct
{
	const gfloat  *positions;
	const gfloat  *texcoords;
	const guint32 *indices;
	gsize          n_triangles;
	gdouble        area;
} Mesh;

static gdouble
triangle (const Mesh *mesh,
          gsize       t,
          gfloat      corner[3][3],
          gfloat     *normal)
{
	gfloat  u[3];
	gfloat  v[3];
	gdouble length;
	guint   i;

	for (i = 0; i < 3; i++)
		memcpy (corner[i], mesh->positions + 3 * (gsize) mesh->indices[3 * t + i], 3 * sizeof (gfloat));
	for (i = 0; i < 3; i++)
	{
		u[i] = corner[1][i] - corner[0][i];
		v[i] = corner[2][i] - corner[0][i];
	}
	normal[0] = u[1] * v[2] - u[2] * v[1];
	normal[1] = u[2] * v[0] - u[0] * v[2];
	normal[2] = u[0] * v[1] - u[1] * v[0];
	length = sqrt ((gdouble) normal[0] * normal[0] + (gdouble) normal[1] * normal[1] + (gdouble) normal[2] * normal[2]);
	for (i = 0; i < 3; i++)
		normal[i] = length > 0.0 ? (gfloat) (normal[i] / length) : 0.0f;
	return 0.5 * length;
}

/* Spots that are pixels of the texture; NULL when its coordinates are no map. */
static GArray *
cells_by_texture (const Mesh *mesh,
                  guint       wanted,
                  guint      *side,
                  guint32   **texels)
{
	g_autoptr(GArray)   cells = NULL;
	g_autofree guint32 *map = NULL;
	gdouble             used = 0.0;
	gsize               t;
	guint               twice = 0;
	guint               w;
	guint               i;

	if (mesh->texcoords == NULL)
		return NULL;
	for (t = 0; t < mesh->n_triangles; t++)
	{
		const gfloat *c[3];

		for (i = 0; i < 3; i++)
		{
			c[i] = mesh->texcoords + 2 * (gsize) mesh->indices[3 * t + i];
			if (!(c[i][0] >= -1e-3f && c[i][0] <= 1.001f && c[i][1] >= -1e-3f && c[i][1] <= 1.001f))
				return NULL;
		}
		used += 0.5 * fabs ((gdouble) (c[1][0] - c[0][0]) * (c[2][1] - c[0][1]) - (gdouble) (c[2][0] - c[0][0]) * (c[1][1] - c[0][1]));
	}
	if (used < 0.02 || used > 1.05)
		return NULL;
	w = (guint) CLAMP (ceil (sqrt (wanted / used)), 4.0, 1024.0);
	map = g_new (guint32, w * w);
	memset (map, 0xff, sizeof (guint32) * w * w);
	cells = g_array_new (FALSE, TRUE, sizeof (Cell));
	for (t = 0; t < mesh->n_triangles; t++)
	{
		gfloat  corner[3][3];
		gfloat  normal[3];
		gdouble p[3][2];
		gdouble by;
		gdouble area = triangle (mesh, t, corner, normal);
		gint    from[2];
		gint    to[2];
		gint    x;
		gint    y;

		for (i = 0; i < 3; i++)
		{
			p[i][0] = mesh->texcoords[2 * (gsize) mesh->indices[3 * t + i]] * w;
			p[i][1] = mesh->texcoords[2 * (gsize) mesh->indices[3 * t + i] + 1] * w;
		}
		by = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]);
		if (fabs (by) < 1e-12)
			continue;
		for (i = 0; i < 2; i++)
		{
			from[i] = (gint) CLAMP (floor (MIN (MIN (p[0][i], p[1][i]), p[2][i]) - 0.5), 0.0, w - 1.0);
			to[i] = (gint) CLAMP (ceil (MAX (MAX (p[0][i], p[1][i]), p[2][i]) - 0.5), 0.0, w - 1.0);
		}
		for (y = from[1]; y <= to[1]; y++)
			for (x = from[0]; x <= to[0]; x++)
			{
				const gdouble qx = x + 0.5 - p[0][0];
				const gdouble qy = y + 0.5 - p[0][1];
				const gdouble b = (qx * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * qy) / by;
				const gdouble c = ((p[1][0] - p[0][0]) * qy - qx * (p[1][1] - p[0][1])) / by;
				Cell          cell = { { 0 }, { 0 }, 0, 0, 0 };

				if (b < 0.0 || c < 0.0 || b + c > 1.0)
					continue;
				if (map[y * (gint) w + x] != NONE)
				{
					twice++;
					continue;
				}
				for (i = 0; i < 3; i++)
				{
					cell.position[i] = (gfloat) (corner[0][i] + b * (corner[1][i] - corner[0][i]) + c * (corner[2][i] - corner[0][i]));
					cell.normal[i] = normal[i];
				}
				cell.area = (gfloat) (area / (0.5 * fabs (by)));
				cell.id = (guint32) (y * (gint) w + x);
				map[cell.id] = cells->len;
				g_array_append_val (cells, cell);
			}
	}
	/* pixels with two owners: the coordinates overlap */
	if (cells->len < 8 || cells->len > LRG_CONDITION_MAX_CELLS || twice * 20 > cells->len)
		return NULL;
	*side = w;
	*texels = g_steal_pointer (&map);
	return g_steal_pointer (&cells);
}

/* Places a million boxes apart have the same one, near ones never. */
static gint64
place_key (const gint64 *at,
           guint         side)
{
	return ((at[0] & 0xfffff) << 43) | ((at[1] & 0xfffff) << 23) | ((at[2] & 0xfffff) << 3) | side;
}

/* Spots that are cubes in space, each side of a thin thing for itself. */
static GArray *
cells_by_place (const Mesh *mesh,
                guint       wanted)
{
	gdouble size = sqrt (mesh->area / wanted);
	guint   try;

	for (try = 0; try < 12; try++)
	{
		g_autoptr(GHashTable) seen = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
		g_autoptr(GArray)     cells = g_array_new (FALSE, TRUE, sizeof (Cell));
		gsize                 t;
		guint                 i;

		for (t = 0; t < mesh->n_triangles && cells->len <= 2 * wanted; t++)
		{
			gfloat        corner[3][3];
			gfloat        normal[3];
			const gdouble area = triangle (mesh, t, corner, normal);
			gdouble       longest = 0.0;
			guint         side = 0;
			guint         parts;
			guint         a;
			guint         b;

			if (!(area > 0.0))
				continue;
			for (i = 0; i < 3; i++)
			{
				const gfloat *p = corner[i];
				const gfloat *q = corner[(i + 1) % 3];

				longest = MAX (longest, sqrt ((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2])));
				if (fabsf (normal[i]) > fabsf (normal[side]))
					side = i;
			}
			side = 2 * side + (normal[side] < 0.0f ? 1 : 0);
			parts = (guint) CLAMP (ceil (2.0 * longest / size), 1.0, 512.0);
			for (a = 0; a < parts; a++)
				for (b = 0; b < 2 * (parts - a) - 1; b++)
				{
					/* the middles of the parts^2 small triangles */
					const gdouble u = (a + ((b & 1) != 0 ? 2.0 : 1.0) / 3.0) / parts;
					const gdouble v = (b / 2 + ((b & 1) != 0 ? 2.0 : 1.0) / 3.0) / parts;
					const gdouble share = area / ((gdouble) parts * parts);
					gfloat        p[3];
					gint64        in[3];
					gint64        key;
					guint         at;
					Cell         *cell;

					for (i = 0; i < 3; i++)
					{
						p[i] = (gfloat) (corner[0][i] + u * (corner[1][i] - corner[0][i]) + v * (corner[2][i] - corner[0][i]));
						/* a hair to the inside, so that a flat side does not flicker between two cubes */
						in[i] = (gint64) floor ((p[i] - 1e-3 * size * normal[i]) / size);
					}
					key = place_key (in, side);
					at = GPOINTER_TO_UINT (g_hash_table_lookup (seen, &key));
					if (at == 0)
					{
						Cell none = { { 0 }, { 0 }, 0, 0, 0 };

						none.id = cells->len;
						g_array_append_val (cells, none);
						at = cells->len;
						g_hash_table_insert (seen, g_memdup2 (&key, sizeof key), GUINT_TO_POINTER (at));
					}
					cell = &g_array_index (cells, Cell, at - 1);
					for (i = 0; i < 3; i++)
					{
						cell->position[i] += p[i] * (gfloat) share;
						cell->normal[i] += normal[i] * (gfloat) share;
					}
					cell->area += (gfloat) share;
				}
		}
		if (cells->len > LRG_CONDITION_MAX_CELLS || (cells->len > wanted + wanted / 2 && try < 11))
		{
			size *= 1.2;
			continue;
		}
		for (i = 0; i < cells->len; i++)
		{
			Cell   *cell = &g_array_index (cells, Cell, i);
			gdouble length = 0.0;
			guint   j;

			for (j = 0; j < 3; j++)
			{
				cell->position[j] /= cell->area;
				length += (gdouble) cell->normal[j] * cell->normal[j];
			}
			length = sqrt (length);
			for (j = 0; j < 3; j++)
				cell->normal[j] = length > 0.0 ? (gfloat) (cell->normal[j] / length) : 0.0f;
		}
		return g_steal_pointer (&cells);
	}
	return NULL;
}

/* Spots beside each other in space are neighbours, whatever the texture says. */
static void
link_by_place (LrgConditionLevel *level,
               const Cell        *cells,
               gdouble            size)
{
	g_autoptr(GHashTable) boxes = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	g_autofree guint32   *next = g_new (guint32, level->n);
	g_autofree gfloat    *second = g_new0 (gfloat, level->n);
	g_autoptr(GArray)     links = g_array_new (FALSE, FALSE, 2 * sizeof (guint32));
	const gdouble         box = 1.5 * size;
	guint                 pass;
	guint                 i;

	for (pass = 0; pass < 2; pass++)
		for (i = 0; i < level->n; i++)
		{
			gint64 at[3];
			guint  around;
			guint  j;

			for (j = 0; j < 3; j++)
				at[j] = (gint64) floor (cells[i].position[j] / box);
			if (pass == 0)
			{
				const gint64 key = place_key (at, 0);

				next[i] = GPOINTER_TO_UINT (g_hash_table_lookup (boxes, &key));
				g_hash_table_replace (boxes, g_memdup2 (&key, sizeof key), GUINT_TO_POINTER (i + 1));
				continue;
			}
			for (around = 0; around < 27; around++)
			{
				gint64 beside[3];
				gint64 key;
				guint  k;

				beside[0] = at[0] + around % 3 - 1;
				beside[1] = at[1] + around / 3 % 3 - 1;
				beside[2] = at[2] + around / 9 - 1;
				key = place_key (beside, 0);

				for (k = GPOINTER_TO_UINT (g_hash_table_lookup (boxes, &key)); k != 0; k = next[k - 1])
				{
					const Cell *a = &cells[i];
					const Cell *b = &cells[k - 1];
					guint32     pair[2];
					gfloat      d = 0.0f;
					gfloat      facing = 0.0f;

					if (k - 1 <= i)
						continue;
					for (j = 0; j < 3; j++)
					{
						d += (a->position[j] - b->position[j]) * (a->position[j] - b->position[j]);
						facing += a->normal[j] * b->normal[j];
					}
					if (d > box * box || facing < -0.3f)
						continue;
					pair[0] = i;
					pair[1] = k - 1;
					g_array_append_val (links, pair);
					second[i] += d;
					second[k - 1] += d;
				}
			}
		}
	level->n_links = links->len;
	level->link = (guint32 *) (gpointer) g_array_free (g_steal_pointer (&links), FALSE);
	level->reach = g_new0 (gfloat, MAX (level->n_links, 1));
	level->step = g_new0 (gfloat, MAX (level->n_links, 1));
	for (i = 0; i < level->n_links; i++)
	{
		const guint32 a = level->link[2 * i];
		const guint32 b = level->link[2 * i + 1];
		const gfloat *p = level->position + 3 * a;
		const gfloat *q = level->position + 3 * b;

		level->step[i] = MAX (sqrtf ((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2])), 1e-6f);
		/* so that they spread as a flat surface does, however many neighbours they have:
		 * the sum of g d^2 is 4 A there */
		level->reach[i] = 2.0f * (level->area[a] / MAX (second[a], 1e-12f) + level->area[b] / MAX (second[b], 1e-12f));
	}
}

/* Pixels between the islands of a texture take the nearest spot, for smooth looks. */
static void
grow_texels (guint32 *texels,
             guint    w)
{
	guint pass;

	for (pass = 0; pass < 4; pass++)
	{
		g_autofree guint32 *old = g_memdup2 (texels, sizeof (guint32) * w * w);
		guint               i;

		for (i = 0; i < w * w; i++)
		{
			if (old[i] != NONE)
				continue;
			if (i % w > 0 && old[i - 1] != NONE)
				texels[i] = old[i - 1];
			else if (i % w + 1 < w && old[i + 1] != NONE)
				texels[i] = old[i + 1];
			else if (i >= w && old[i - w] != NONE)
				texels[i] = old[i - w];
			else if (i + w < w * w && old[i + w] != NONE)
				texels[i] = old[i + w];
		}
	}
}

LrgConditionSurface *
lrg_condition_surface_new_mesh (const gfloat   *positions,
                                gsize           n_floats,
                                const gfloat   *texcoords,
                                const guint32  *indices,
                                gsize           n_indices,
                                guint           cells,
                                GError        **error)
{
	LrgConditionSurface *self;
	LrgConditionLevel   *level;
	g_autoptr(GArray)    found = NULL;
	g_autofree guint32  *texels = NULL;
	Cell                *order;
	Mesh                 mesh;
	gdouble              got = 0.0;
	guint                side = 0;
	gsize                i;

	g_return_val_if_fail (positions != NULL && indices != NULL, NULL);

	mesh.positions = positions;
	mesh.texcoords = texcoords;
	mesh.indices = indices;
	mesh.n_triangles = n_indices / 3;
	mesh.area = 0.0;
	for (i = 0; i < n_floats; i++)
		if (!isfinite (positions[i]) || fabsf (positions[i]) > 1e6f)
		{
			g_set_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID, "corner %" G_GSIZE_FORMAT " is nowhere", i / 3);
			return NULL;
		}
	for (i = 0; i < 3 * mesh.n_triangles; i++)
		if (indices[i] >= n_floats / 3)
		{
			g_set_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID,
			             "triangle %" G_GSIZE_FORMAT " has a corner %u that does not exist", i / 3, indices[i]);
			return NULL;
		}
	for (i = 0; i < mesh.n_triangles; i++)
	{
		gfloat corner[3][3];
		gfloat normal[3];

		mesh.area += triangle (&mesh, i, corner, normal);
	}
	if (!(mesh.area > 1e-12))
	{
		g_set_error_literal (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID, "a mesh without any surface");
		return NULL;
	}
	cells = CLAMP (cells, 8, LRG_CONDITION_MAX_CELLS / 2);
	found = cells_by_texture (&mesh, cells, &side, &texels);
	if (found == NULL)
		found = cells_by_place (&mesh, cells);
	if (found == NULL || found->len == 0)
	{
		g_set_error_literal (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID, "a mesh too odd to be cut in spots");
		return NULL;
	}

	/* what fell between the pixels is shared by all */
	order = (Cell *) (gpointer) found->data;
	for (i = 0; i < found->len; i++)
		got += order[i].area;
	for (i = 0; i < found->len; i++)
		order[i].area = (gfloat) (order[i].area * mesh.area / got);

	self = g_object_new (LRG_TYPE_CONDITION_SURFACE, NULL);
	halve (order, found->len, 0, 0, (gfloat) (0.25 * sqrt (mesh.area)));
	if (texels != NULL)
	{
		for (i = 0; i < found->len; i++)
			texels[order[i].id] = (guint32) i;
		grow_texels (texels, side);
		self->textured = TRUE;
		self->width = self->height = side;
		self->texels = g_steal_pointer (&texels);
	}
	level = finest_level (self, order, found->len);
	link_by_place (level, order, sqrt (mesh.area / found->len));
	level_slope (level);
	return self;
}

/* ==========================================================================
 * Questions
 * ========================================================================== */

gboolean
lrg_condition_surface_has_texcoords (LrgConditionSurface *self)
{
	g_return_val_if_fail (LRG_IS_CONDITION_SURFACE (self), FALSE);
	return self->textured;
}

guint
lrg_condition_surface_get_n_cells (LrgConditionSurface *self)
{
	g_return_val_if_fail (LRG_IS_CONDITION_SURFACE (self), 0);
	return self->n;
}

gdouble
lrg_condition_surface_get_area (LrgConditionSurface *self)
{
	g_return_val_if_fail (LRG_IS_CONDITION_SURFACE (self), 0.0);
	return self->area;
}

gboolean
lrg_condition_surface_get_cell (LrgConditionSurface *self,
                                guint                cell,
                                gfloat              *position,
                                gdouble             *area)
{
	g_return_val_if_fail (LRG_IS_CONDITION_SURFACE (self), FALSE);

	if (cell >= self->n)
		return FALSE;
	if (position != NULL)
		memcpy (position, self->levels[FINEST]->position + 3 * cell, 3 * sizeof (gfloat));
	if (area != NULL)
		*area = self->levels[FINEST]->area[cell];
	return TRUE;
}

guint
lrg_condition_surface_find_cell (LrgConditionSurface *self,
                                 const gfloat        *position)
{
	const gfloat *p;
	gfloat        nearest = G_MAXFLOAT;
	guint         best = 0;
	guint         i;

	g_return_val_if_fail (LRG_IS_CONDITION_SURFACE (self), 0);
	g_return_val_if_fail (position != NULL, 0);

	p = self->levels[FINEST]->position;
	for (i = 0; i < self->n; i++, p += 3)
	{
		const gfloat d = (p[0] - position[0]) * (p[0] - position[0]) + (p[1] - position[1]) * (p[1] - position[1])
		                 + (p[2] - position[2]) * (p[2] - position[2]);

		if (d < nearest)
		{
			nearest = d;
			best = i;
		}
	}
	return best;
}

gsize
lrg_condition_surface_get_memory (LrgConditionSurface *self)
{
	gsize bytes = sizeof *self;
	guint i;

	g_return_val_if_fail (LRG_IS_CONDITION_SURFACE (self), 0);

	if (self->texels != NULL)
		bytes += sizeof (guint32) * self->width * self->height;
	for (i = 0; i < G_N_ELEMENTS (self->levels); i++)
		if (self->levels[i] != NULL)
			bytes += sizeof (LrgConditionLevel) + 17 * (gsize) self->levels[i]->n + 24 * (gsize) self->levels[i]->n_links;
	return bytes;
}
