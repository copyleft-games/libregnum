/* lrg-groom-util.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Shared machinery of the groom module: threads, the point grid, property
 * tables and the small orthographic rasterizer that bakes card textures.
 */

#include "lrg-groom-private.h"

/* ==========================================================================
 * Threads and hashes
 * ========================================================================== */

#define GROOM_MAX_THREADS (8)

guint32
_lrg_groom_hash_string (const gchar *text)
{
	guint32 h = 0x811c9dc5U;

	for (; text != NULL && *text != '\0'; text++)
		h = (h ^ (guint8) *text) * 0x01000193U;
	return lrg_hash_mix (h);
}

typedef struct
{
	GroomRangeFunc func;
	gpointer       data;
	guint          n;
	guint          grain;
	gint           next;   /* atomic: the next slice */
} GroomJob;

static gpointer
job_run (gpointer data)
{
	GroomJob *job = (GroomJob *) data;

	for (;;)
	{
		guint slice = (guint) g_atomic_int_add (&job->next, 1);
		guint first;

		if ((guint64) slice * job->grain >= job->n)
			return NULL;
		first = slice * job->grain;
		job->func (first, MIN (job->n - first, job->grain) + first, job->data);
	}
}

void
_lrg_groom_parallel (guint          n,
                     guint          grain,
                     GroomRangeFunc func,
                     gpointer       data)
{
	GroomJob  job;
	GThread  *threads[GROOM_MAX_THREADS];
	guint     n_threads;
	guint     i;

	if (n == 0)
		return;
	job.func = func;
	job.data = data;
	job.n = n;
	job.grain = MAX (grain, 1);
	job.next = 0;
	n_threads = MIN (MIN (g_get_num_processors (), GROOM_MAX_THREADS), (n - 1) / job.grain + 1);
	for (i = 1; i < n_threads; i++)
		threads[i] = g_thread_try_new ("groom", job_run, &job, NULL);
	job_run (&job);
	for (i = 1; i < n_threads; i++)
		if (threads[i] != NULL)
			g_thread_join (threads[i]);
}

GPtrArray *
_lrg_groom_snapshot (GListStore *list)
{
	GPtrArray *items = g_ptr_array_new_with_free_func (g_object_unref);
	guint      n = g_list_model_get_n_items (G_LIST_MODEL (list));
	guint      i;

	for (i = 0; i < n; i++)
		g_ptr_array_add (items, g_list_model_get_item (G_LIST_MODEL (list), i));
	return items;
}

/* ==========================================================================
 * Point grid
 * ========================================================================== */

typedef struct
{
	GroomV3 point;
	GroomV3 normal;
	gint32  cell[3];
	guint32 next;      /* index + 1 of the next point in the bucket, 0 none */
} GridEntry;

struct _GroomGrid
{
	gfloat   cell;
	GArray  *entries;   /* GridEntry */
	guint32 *buckets;   /* index + 1 */
	guint32  mask;
};

static guint32
cell_hash (gint32 x,
           gint32 y,
           gint32 z)
{
	return lrg_hash_mix ((guint32) x * 73856093U ^ (guint32) y * 19349663U ^ (guint32) z * 83492791U);
}

/* clamped: a cell far outside any real mesh, not undefined behaviour */
static gint32
cell_of (const GroomGrid *grid,
         gfloat           v)
{
	return (gint32) CLAMP (floorf (v / grid->cell), -1.0e9f, 1.0e9f);
}

GroomGrid *
_lrg_groom_grid_new (gfloat cell,
                     guint  expected)
{
	GroomGrid *grid = g_new0 (GroomGrid, 1);
	guint32    size = 64;

	while (size < expected && size < (1U << 26))
		size *= 2;
	grid->cell = MAX (cell, 1e-9f);
	grid->mask = size - 1;
	grid->buckets = g_new0 (guint32, size);
	grid->entries = g_array_sized_new (FALSE, FALSE, sizeof (GridEntry), MAX (expected, 16));
	return grid;
}

void
_lrg_groom_grid_free (GroomGrid *grid)
{
	if (grid == NULL)
		return;
	g_array_unref (grid->entries);
	g_free (grid->buckets);
	g_free (grid);
}

void
_lrg_groom_grid_add (GroomGrid *grid,
                     GroomV3    point,
                     GroomV3    normal)
{
	GridEntry e;
	guint32   b;

	e.point = point;
	e.normal = normal;
	e.cell[0] = cell_of (grid, point.x);
	e.cell[1] = cell_of (grid, point.y);
	e.cell[2] = cell_of (grid, point.z);
	b = cell_hash (e.cell[0], e.cell[1], e.cell[2]) & grid->mask;
	e.next = grid->buckets[b];
	g_array_append_val (grid->entries, e);
	grid->buckets[b] = grid->entries->len;
}

gboolean
_lrg_groom_grid_near (GroomGrid *grid,
                      GroomV3    point,
                      GroomV3    normal,
                      gfloat     radius)
{
	gint32 lo[3];
	gint32 hi[3];
	gint32 x;
	gint32 y;
	gint32 z;

	lo[0] = cell_of (grid, point.x - radius);
	lo[1] = cell_of (grid, point.y - radius);
	lo[2] = cell_of (grid, point.z - radius);
	hi[0] = cell_of (grid, point.x + radius);
	hi[1] = cell_of (grid, point.y + radius);
	hi[2] = cell_of (grid, point.z + radius);
	for (z = lo[2]; z <= hi[2]; z++)
		for (y = lo[1]; y <= hi[1]; y++)
			for (x = lo[0]; x <= hi[0]; x++)
			{
				guint32 i = grid->buckets[cell_hash (x, y, z) & grid->mask];

				while (i != 0)
				{
					const GridEntry *e = &g_array_index (grid->entries, GridEntry, i - 1);
					GroomV3          d = gv_sub (e->point, point);

					if (e->cell[0] == x && e->cell[1] == y && e->cell[2] == z &&
					    gv_dot (d, d) < radius * radius && gv_dot (e->normal, normal) >= 0.0f)
						return TRUE;
					i = e->next;
				}
			}
	return FALSE;
}

/* keeps the k nearest, sorted by distance, then index */
static void
nearest_offer (guint  *out_index,
               gfloat *out_distance,
               guint  *n,
               guint   k,
               guint   index,
               gfloat  distance)
{
	guint at = *n;

	while (at > 0 && (out_distance[at - 1] > distance ||
	                  (out_distance[at - 1] == distance && out_index[at - 1] > index)))
		at--;
	if (at >= k)
		return;
	if (*n < k)
		(*n)++;
	memmove (out_index + at + 1, out_index + at, (*n - at - 1) * sizeof *out_index);
	memmove (out_distance + at + 1, out_distance + at, (*n - at - 1) * sizeof *out_distance);
	out_index[at] = index;
	out_distance[at] = distance;
}

guint
_lrg_groom_grid_nearest (GroomGrid *grid,
                         GroomV3    point,
                         GroomV3    normal,
                         guint      k,
                         guint     *out_index,
                         gfloat    *out_distance)
{
	gint32 c[3];
	gint32 x;
	gint32 y;
	gint32 z;
	gint   ring;
	guint  n = 0;
	guint  i;

	c[0] = cell_of (grid, point.x);
	c[1] = cell_of (grid, point.y);
	c[2] = cell_of (grid, point.z);
	/* as long as there are fewer cells to look at than points */
	for (ring = 0; ring <= 4 || (gdouble) ring * ring * ring * 8.0 < grid->entries->len; ring++)
	{
		for (z = -ring; z <= ring; z++)
			for (y = -ring; y <= ring; y++)
				/* only the shell: whole rows on its faces, else both ends */
				for (x = -ring; x <= ring; x += MAX (ABS (y), ABS (z)) == ring ? 1 : 2 * ring)
				{
					guint32 at;

					at = grid->buckets[cell_hash (c[0] + x, c[1] + y, c[2] + z) & grid->mask];
					while (at != 0)
					{
						const GridEntry *e = &g_array_index (grid->entries, GridEntry, at - 1);

						if (e->cell[0] == c[0] + x && e->cell[1] == c[1] + y && e->cell[2] == c[2] + z &&
						    gv_dot (e->normal, normal) >= 0.0f)
							nearest_offer (out_index, out_distance, &n, k, at - 1,
							               gv_len (gv_sub (e->point, point)));
						at = e->next;
					}
				}
		/* everything within ring cells of the point has been seen */
		if (n == k && out_distance[k - 1] <= (gfloat) ring * grid->cell)
			return n;
	}

	/* sparse: look at them all, from any side when none faces our way */
	n = 0;
	for (i = 0; i < grid->entries->len; i++)
	{
		const GridEntry *e = &g_array_index (grid->entries, GridEntry, i);

		if (gv_dot (e->normal, normal) >= 0.0f)
			nearest_offer (out_index, out_distance, &n, k, i, gv_len (gv_sub (e->point, point)));
	}
	for (i = 0; n == 0 && i < grid->entries->len; i++)
	{
		const GridEntry *e = &g_array_index (grid->entries, GridEntry, i);
		gfloat           d = gv_len (gv_sub (e->point, point));

		if (i == 0 || d < out_distance[0])
		{
			out_index[0] = i;
			out_distance[0] = d;
		}
		if (i + 1 == grid->entries->len)
			n = 1;
	}
	return n;
}

/* ==========================================================================
 * Property tables
 * ========================================================================== */

#define PROBLEM_KEY "lrg-groom-problem"

#define FIELD_PTR(object, field, type) ((type *) (gpointer) ((guint8 *) (object) + (field)->offset))

void
_lrg_groom_fields_install (GObjectClass     *klass,
                           const GroomField *fields,
                           guint             n_fields,
                           guint             first_id)
{
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;
	guint             i;

	for (i = 0; i < n_fields; i++)
	{
		const GroomField *f = &fields[i];
		GParamSpec       *pspec = NULL;

		switch (f->kind)
		{
		case GROOM_FIELD_FLOAT:
			pspec = g_param_spec_float (f->name, NULL, f->blurb, (gfloat) f->min, (gfloat) f->max,
			                            (gfloat) f->def, flags);
			break;
		case GROOM_FIELD_UINT:
			pspec = g_param_spec_uint (f->name, NULL, f->blurb, (guint) f->min, (guint) f->max,
			                           (guint) f->def, flags);
			break;
		case GROOM_FIELD_BOOLEAN:
			pspec = g_param_spec_boolean (f->name, NULL, f->blurb, f->def != 0.0, flags);
			break;
		case GROOM_FIELD_STRING:
			pspec = g_param_spec_string (f->name, NULL, f->blurb, NULL, flags);
			break;
		case GROOM_FIELD_VEC3:
			pspec = g_param_spec_string (f->name, NULL, f->blurb, NULL, flags);
			break;
		case GROOM_FIELD_ENUM:
			pspec = g_param_spec_enum (f->name, NULL, f->blurb, f->type (), (gint) f->def, flags);
			break;
		}
		g_object_class_install_property (klass, first_id + i, pspec);
	}
}

void
_lrg_groom_fields_init (gpointer          object,
                        const GroomField *fields,
                        guint             n_fields)
{
	guint i;

	for (i = 0; i < n_fields; i++)
	{
		const GroomField *f = &fields[i];

		switch (f->kind)
		{
		case GROOM_FIELD_FLOAT:
			*FIELD_PTR (object, f, gfloat) = (gfloat) f->def;
			break;
		case GROOM_FIELD_UINT:
			*FIELD_PTR (object, f, guint) = (guint) f->def;
			break;
		case GROOM_FIELD_BOOLEAN:
			*FIELD_PTR (object, f, gboolean) = f->def != 0.0;
			break;
		case GROOM_FIELD_STRING:
			*FIELD_PTR (object, f, gchar *) = NULL;
			break;
		case GROOM_FIELD_VEC3:
			FIELD_PTR (object, f, gfloat)[0] = (gfloat) f->def;
			FIELD_PTR (object, f, gfloat)[1] = (gfloat) f->def_y;
			FIELD_PTR (object, f, gfloat)[2] = (gfloat) f->def_z;
			break;
		case GROOM_FIELD_ENUM:
			*FIELD_PTR (object, f, gint) = (gint) f->def;
			break;
		}
	}
}

void
_lrg_groom_fields_clear (gpointer          object,
                         const GroomField *fields,
                         guint             n_fields)
{
	guint i;

	for (i = 0; i < n_fields; i++)
		if (fields[i].kind == GROOM_FIELD_STRING)
			g_clear_pointer (FIELD_PTR (object, &fields[i], gchar *), g_free);
}

void
_lrg_groom_fields_copy (gpointer          to,
                        gpointer          from,
                        const GroomField *fields,
                        guint             n_fields)
{
	guint i;

	for (i = 0; i < n_fields; i++)
	{
		const GroomField *f = &fields[i];

		if (f->kind == GROOM_FIELD_STRING)
		{
			g_free (*FIELD_PTR (to, f, gchar *));
			*FIELD_PTR (to, f, gchar *) = g_strdup (*FIELD_PTR (from, f, gchar *));
		}
		else
			memcpy (FIELD_PTR (to, f, guint8), FIELD_PTR (from, f, guint8),
			        f->kind == GROOM_FIELD_VEC3 ? 3 * sizeof (gfloat) : sizeof (gfloat));
	}
}

/* appends the shortest decimal text that reads back as @value */
static void
append_number (GString *out,
               gfloat   value)
{
	gchar format[8];
	gchar text[G_ASCII_DTOSTR_BUF_SIZE];
	gint  digits;

	for (digits = 1; digits <= 9; digits++)
	{
		g_snprintf (format, sizeof format, "%%.%dg", digits);
		g_ascii_formatd (text, sizeof text, format, (gdouble) value);
		if ((gfloat) g_ascii_strtod (text, NULL) == value)
			break;
	}
	g_string_append (out, text);
}

gchar *
_lrg_groom_numbers_to_text (const gfloat *values,
                            guint         n)
{
	GString *out = g_string_new (NULL);
	guint    i;

	for (i = 0; i < n; i++)
	{
		if (i > 0)
			g_string_append (out, i % 3 == 0 ? ", " : " ");
		append_number (out, values[i]);
	}
	return g_string_free (out, FALSE);
}

gboolean
_lrg_groom_numbers_from_text (const gchar *text,
                              GArray      *out)
{
	g_array_set_size (out, 0);
	while (text != NULL && *text != '\0')
	{
		gchar  *end = NULL;
		gfloat  v;

		if (*text == ',' || g_ascii_isspace (*text))
		{
			text++;
			continue;
		}
		v = (gfloat) g_ascii_strtod (text, &end);
		if (end == text || !isfinite (v))
			return FALSE;
		g_array_append_val (out, v);
		text = end;
	}
	return TRUE;
}

void
_lrg_groom_field_get (gpointer          object,
                      const GroomField *field,
                      GValue           *value)
{
	switch (field->kind)
	{
	case GROOM_FIELD_FLOAT:
		g_value_set_float (value, *FIELD_PTR (object, field, gfloat));
		break;
	case GROOM_FIELD_UINT:
		g_value_set_uint (value, *FIELD_PTR (object, field, guint));
		break;
	case GROOM_FIELD_BOOLEAN:
		g_value_set_boolean (value, *FIELD_PTR (object, field, gboolean));
		break;
	case GROOM_FIELD_STRING:
		g_value_set_string (value, *FIELD_PTR (object, field, gchar *));
		break;
	case GROOM_FIELD_VEC3:
		g_value_take_string (value, _lrg_groom_numbers_to_text (FIELD_PTR (object, field, gfloat), 3));
		break;
	case GROOM_FIELD_ENUM:
		g_value_set_enum (value, *FIELD_PTR (object, field, gint));
		break;
	}
}

static gboolean
parse_vec3 (const gchar      *text,
            const GroomField *field,
            gfloat           *out)
{
	g_autoptr(GArray) numbers = g_array_new (FALSE, FALSE, sizeof (gfloat));
	guint             i;

	if (!_lrg_groom_numbers_from_text (text, numbers) || numbers->len != 3)
		return FALSE;
	for (i = 0; i < 3; i++)
	{
		out[i] = g_array_index (numbers, gfloat, i);
		if (out[i] < field->min || out[i] > field->max)
			return FALSE;
	}
	return TRUE;
}

void
_lrg_groom_field_set (gpointer          object,
                      const GroomField *field,
                      const GValue     *value,
                      GParamSpec       *pspec)
{
	switch (field->kind)
	{
	case GROOM_FIELD_FLOAT:
		if (!isfinite (g_value_get_float (value)))
			return;
		*FIELD_PTR (object, field, gfloat) = g_value_get_float (value);
		break;
	case GROOM_FIELD_UINT:
		*FIELD_PTR (object, field, guint) = g_value_get_uint (value);
		break;
	case GROOM_FIELD_BOOLEAN:
		*FIELD_PTR (object, field, gboolean) = g_value_get_boolean (value);
		break;
	case GROOM_FIELD_STRING:
	{
		gchar **at = FIELD_PTR (object, field, gchar *);

		g_free (*at);
		*at = g_value_dup_string (value);
		if (*at != NULL && **at == '\0')
			g_clear_pointer (at, g_free);
		break;
	}
	case GROOM_FIELD_VEC3:
	{
		gfloat v[3];

		if (!parse_vec3 (g_value_get_string (value), field, v))
		{
			g_object_set_data_full (G_OBJECT (object), PROBLEM_KEY,
			                        g_strdup_printf ("%s: expected three numbers from %g to %g, 'x y z'",
			                                         field->name, field->min, field->max), g_free);
			return;
		}
		memcpy (FIELD_PTR (object, field, gfloat), v, sizeof v);
		break;
	}
	case GROOM_FIELD_ENUM:
		*FIELD_PTR (object, field, gint) = g_value_get_enum (value);
		break;
	}
	g_object_notify_by_pspec (G_OBJECT (object), pspec);
}

static const GroomField *
find_vec3 (const GroomField *fields,
           guint             n_fields,
           const gchar      *name)
{
	guint i;

	for (i = 0; i < n_fields; i++)
		if (fields[i].kind == GROOM_FIELD_VEC3 && g_str_equal (fields[i].name, name))
			return &fields[i];
	return NULL;
}

gboolean
_lrg_groom_field_set_vec3 (gpointer          object,
                           const GroomField *fields,
                           guint             n_fields,
                           const gchar      *name,
                           gfloat            x,
                           gfloat            y,
                           gfloat            z)
{
	const GroomField *f = find_vec3 (fields, n_fields, name);
	gfloat           *v;

	if (f == NULL || !isfinite (x) || !isfinite (y) || !isfinite (z))
		return FALSE;
	v = FIELD_PTR (object, f, gfloat);
	v[0] = CLAMP (x, (gfloat) f->min, (gfloat) f->max);
	v[1] = CLAMP (y, (gfloat) f->min, (gfloat) f->max);
	v[2] = CLAMP (z, (gfloat) f->min, (gfloat) f->max);
	g_object_notify (G_OBJECT (object), name);
	return TRUE;
}

gboolean
_lrg_groom_field_get_vec3 (gpointer          object,
                           const GroomField *fields,
                           guint             n_fields,
                           const gchar      *name,
                           gfloat           *out)
{
	const GroomField *f = find_vec3 (fields, n_fields, name);

	if (f == NULL)
		return FALSE;
	memcpy (out, FIELD_PTR (object, f, gfloat), 3 * sizeof (gfloat));
	return TRUE;
}

const gchar *
_lrg_groom_fields_problem (gpointer object)
{
	return (const gchar *) g_object_get_data (G_OBJECT (object), PROBLEM_KEY);
}

/* ==========================================================================
 * Baking: an orthographic view from +Z
 * ========================================================================== */

void
_lrg_groom_raster (const LrgMeshData *mesh,
                   const gfloat      *bounds,
                   gfloat            *pixels,
                   guint              width,
                   guint              height)
{
	const gfloat      *pos = lrg_mesh_data_get_positions (mesh, NULL);
	const gfloat      *col = lrg_mesh_data_get_colors (mesh, NULL);
	const gfloat      *nrm = lrg_mesh_data_get_normals (mesh, NULL);
	gsize              n = 0;
	const guint32     *idx = lrg_mesh_data_get_indices (mesh, &n);
	g_autofree gfloat *depth = g_new (gfloat, (gsize) width * height);
	gsize              t;
	gsize              i;

	for (i = 0; i < (gsize) width * height; i++)
		depth[i] = -G_MAXFLOAT;
	for (t = 0; t + 2 < n; t += 3)
	{
		gfloat x[3];
		gfloat y[3];
		gfloat area;
		gint   x0;
		gint   x1;
		gint   y0;
		gint   y1;
		gint   px;
		gint   py;
		guint  k;

		for (k = 0; k < 3; k++)
		{
			const gfloat *p = pos + (gsize) idx[t + k] * 3;

			x[k] = (p[1] - bounds[2]) / (bounds[3] - bounds[2]) * (gfloat) width;
			y[k] = (bounds[1] - p[0]) / (bounds[1] - bounds[0]) * (gfloat) height;
		}
		area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
		if (fabsf (area) < 1e-9f)
			continue;
		x0 = MAX (0, (gint) floorf (MIN (MIN (x[0], x[1]), x[2])));
		x1 = MIN ((gint) width - 1, (gint) ceilf (MAX (MAX (x[0], x[1]), x[2])));
		y0 = MAX (0, (gint) floorf (MIN (MIN (y[0], y[1]), y[2])));
		y1 = MIN ((gint) height - 1, (gint) ceilf (MAX (MAX (y[0], y[1]), y[2])));
		for (py = y0; py <= y1; py++)
			for (px = x0; px <= x1; px++)
			{
				gfloat  sx = (gfloat) px + 0.5f;
				gfloat  sy = (gfloat) py + 0.5f;
				gfloat  w1 = ((sx - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (sy - y[0])) / area;
				gfloat  w2 = ((x[1] - x[0]) * (sy - y[0]) - (sx - x[0]) * (y[1] - y[0])) / area;
				gfloat  w0 = 1.0f - w1 - w2;
				gfloat  z;
				gfloat  shade;
				gfloat *out;
				guint   c;

				if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f)
					continue;
				z = w0 * pos[idx[t] * 3 + 2] + w1 * pos[idx[t + 1] * 3 + 2] + w2 * pos[idx[t + 2] * 3 + 2];
				if (z <= depth[(gsize) py * width + px])
					continue;
				depth[(gsize) py * width + px] = z;
				out = pixels + ((gsize) py * width + px) * 4;

				/* the relief of the barbs as a slight tone, for the detail
				 * a flat card cannot light */
				shade = 1.0f;
				if (nrm != NULL)
					shade = 0.72f + 0.28f * CLAMP (w0 * nrm[idx[t] * 3 + 2] + w1 * nrm[idx[t + 1] * 3 + 2] +
					                               w2 * nrm[idx[t + 2] * 3 + 2], 0.0f, 1.0f);
				for (c = 0; c < 3; c++)
					out[c] = shade * (col == NULL ? 1.0f :
					                  w0 * col[idx[t] * 4 + c] + w1 * col[idx[t + 1] * 4 + c] +
					                  w2 * col[idx[t + 2] * 4 + c]);
				out[3] = 1.0f;
			}
	}
}



void
_lrg_groom_resolve (const gfloat *samples,
                    guint         width,
                    guint         height,
                    guint8       *rgba,
                    guint         stride)
{
	const guint        s = GROOM_SUPERSAMPLE;
	g_autofree gfloat *out = g_new0 (gfloat, (gsize) width * height * 4);
	gfloat             total[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	guint              x;
	guint              y;
	guint              i;
	guint              c;
	guint              pass;

	for (y = 0; y < height; y++)
		for (x = 0; x < width; x++)
		{
			gfloat *o = out + ((gsize) y * width + x) * 4;

			for (i = 0; i < s * s; i++)
				for (c = 0; c < 4; c++)
					o[c] += samples[(((gsize) y * s + i / s) * width * s + (gsize) x * s + i % s) * 4 + c];
			for (c = 0; c < 4; c++)
			{
				total[c] += o[c];
				o[c] /= (gfloat) (s * s);
			}
			if (o[3] > 0.0f)
				for (c = 0; c < 3; c++)
					o[c] /= o[3];
		}

	/* transparent pixels take the colour beside them (negative alpha marks
	 * the ones filled), so filtering never mixes in black; what is still
	 * empty after that takes the mean */
	for (pass = 0; pass < 6; pass++)
	{
		g_autofree gfloat *from = g_memdup2 (out, (gsize) width * height * 4 * sizeof (gfloat));

		for (y = 0; y < height; y++)
			for (x = 0; x < width; x++)
			{
				gfloat *o = out + ((gsize) y * width + x) * 4;
				gfloat  sum[3] = { 0.0f, 0.0f, 0.0f };
				guint   n = 0;
				gint    dx;
				gint    dy;

				if (o[3] != 0.0f)
					continue;
				for (dy = -1; dy <= 1; dy++)
					for (dx = -1; dx <= 1; dx++)
					{
						const gfloat *q;

						if ((gint) x + dx < 0 || (gint) y + dy < 0 || (gint) x + dx >= (gint) width ||
						    (gint) y + dy >= (gint) height)
							continue;
						q = from + ((gsize) ((gint) y + dy) * width + (gsize) ((gint) x + dx)) * 4;
						if (q[3] == 0.0f)
							continue;
						for (c = 0; c < 3; c++)
							sum[c] += q[c];
						n++;
					}
				if (n > 0)
				{
					for (c = 0; c < 3; c++)
						o[c] = sum[c] / (gfloat) n;
					o[3] = -1.0f;
				}
			}
	}
	for (y = 0; y < height; y++)
		for (x = 0; x < width; x++)
		{
			gfloat *o = out + ((gsize) y * width + x) * 4;
			guint8 *d = rgba + (gsize) y * stride + (gsize) x * 4;
			gfloat  srgb[4];

			if (o[3] == 0.0f && total[3] > 0.0f)
				for (c = 0; c < 3; c++)
					o[c] = total[c] / total[3];
			o[3] = MAX (o[3], 0.0f);
			lrg_mesh_data_color_to_srgb (o, srgb);
			for (c = 0; c < 4; c++)
				d[c] = (guint8) (CLAMP (srgb[c], 0.0f, 1.0f) * 255.0f + 0.5f);
		}
}
