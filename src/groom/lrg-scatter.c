/* lrg-scatter.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Blue noise placement, direction fields, and LrgScatter on top of them.
 *
 * Placement draws a pool of random candidates whose density already is the
 * wanted one, then picks from it with a minimum distance that starts large
 * and shrinks until enough are picked.  That gives an exact number, even
 * spacing, and an order whose every beginning is evenly spread too.
 */

#include "lrg-groom-private.h"
#include "lrg-scatter.h"

/* candidates per site: more spaces the last sites more evenly */
#define POOL_FACTOR (8)

/* random points tried at most; very large numbers of sites get twice as many
 * tries as sites instead */
#define MAX_TRIES (4.0e7)

/* ==========================================================================
 * Layers and fields
 * ========================================================================== */

gfloat
_lrg_groom_layer_value (const LrgMeshData *mesh,
                        const gchar       *layer,
                        guint              triangle,
                        gfloat             u,
                        gfloat             v)
{
	gfloat value[4] = { 1.0f, 0.0f, 0.0f, 0.0f };

	if (layer == NULL || !lrg_mesh_data_interpolate_layer (mesh, layer, triangle, u, v, value) ||
	    !isfinite (value[0]))
		return 1.0f;
	/* products of a few of them stay finite */
	return CLAMP (value[0], 0.0f, 1.0e9f);
}

GroomV3
_lrg_groom_flow_at (const GroomFlow *flow,
                    LrgMeshSurface  *surface,
                    guint            triangle,
                    gfloat           u,
                    gfloat           v,
                    GroomV3          position,
                    GroomV3          normal)
{
	GroomV3 d = gv_load (flow->base);
	guint   n = flow->attract != NULL ? flow->attract->len : 0;
	guint   i;

	if (flow->layer != NULL)
	{
		gfloat painted[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

		/* an unpainted (zero) place keeps the base direction */
		if (lrg_mesh_data_interpolate_layer (lrg_mesh_surface_get_mesh (surface), flow->layer, triangle, u, v,
		                                     painted))
		{
			GroomV3 p = gv_load (painted);
			gfloat  l = gv_len (p);

			if (isfinite (l) && l > 1e-6f)
				d = gv_mix (gv_unit_or (d, p), gv_scale (p, 1.0f / l), MIN (l, 1.0f));
		}
	}
	for (i = 0; i < n; i++)
	{
		LrgGroomShape *shape = (LrgGroomShape *) g_ptr_array_index (flow->attract, i);
		gfloat                   amount = _lrg_groom_shape_amount (shape, position) * shape->strength;
		GroomV3                  to;

		if (amount == 0.0f)
			continue;
		to = gv_unit_or (gv_sub (_lrg_groom_shape_nearest (shape, position), position), gv (0.0f, 0.0f, 0.0f));
		d = gv_mad (gv_unit_or (d, gv (0.0f, 0.0f, 0.0f)), to, amount);
	}
	if (flow->func != NULL)
	{
		gfloat p[3];
		gfloat q[3];
		gfloat o[3];

		gv_store (p, position);
		gv_store (q, normal);
		gv_store (o, d);
		flow->func (p, q, &o[0], &o[1], &o[2], flow->func_data);
		if (isfinite (o[0]) && isfinite (o[1]) && isfinite (o[2]))
			d = gv_load (o);
	}

	/* along the surface; where the field is along the normal any tangent
	 * will do, but it must be the same one for the neighbours */
	d = gv_reject (gv_unit_or (d, gv (0.0f, 0.0f, 0.0f)), normal);
	if (gv_len (d) < 1e-3f)
		return gv_perp (normal);
	return gv_unit_or (d, gv_perp (normal));
}

/* ==========================================================================
 * Placement
 * ========================================================================== */

static gfloat
layers_at (const LrgMeshData    *mesh,
           const GroomPlacement *p,
           guint                 triangle,
           gfloat                u,
           gfloat                v)
{
	return _lrg_groom_layer_value (mesh, p->layers[0], triangle, u, v) *
	       _lrg_groom_layer_value (mesh, p->layers[1], triangle, u, v);
}

static gboolean
check_layer (const LrgMeshData  *mesh,
             const gchar        *layer,
             guint               want,
             GError            **error)
{
	guint n = 0;

	if (layer == NULL)
		return TRUE;
	if (lrg_mesh_data_get_layer (mesh, layer, &n, NULL) != NULL && n == want)
		return TRUE;
	g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
	             "The mesh has no layer '%s' of %u value%s per vertex", layer, want, want == 1 ? "" : "s");
	return FALSE;
}

gfloat
_lrg_groom_shapes_weight (const GroomPlacement *p,
                          GroomV3               point)
{
	gfloat weight = 1.0f;
	guint  k;

	for (k = 0; p->exclude != NULL && k < p->exclude->len; k++)
	{
		LrgGroomShape *shape = (LrgGroomShape *) g_ptr_array_index (p->exclude, k);

		weight *= 1.0f - CLAMP (_lrg_groom_shape_amount (shape, point) * shape->strength, 0.0f, 1.0f);
	}
	if (p->within != NULL && p->within->len > 0)
	{
		gfloat most = 0.0f;

		for (k = 0; k < p->within->len; k++)
		{
			LrgGroomShape *shape = (LrgGroomShape *) g_ptr_array_index (p->within, k);

			most = MAX (most, CLAMP (_lrg_groom_shape_amount (shape, point) * shape->strength, 0.0f, 1.0f));
		}
		weight *= most;
	}
	return weight;
}

/* FALSE when nothing on a triangle can be in one of the only areas. */
static gboolean
may_reach (const GroomPlacement *p,
           GroomV3               a,
           GroomV3               b,
           GroomV3               c)
{
	const GroomV3 middle = gv_scale (gv_add (gv_add (a, b), c), 1.0f / 3.0f);
	const gfloat  size = MAX (gv_len (gv_sub (a, middle)), MAX (gv_len (gv_sub (b, middle)), gv_len (gv_sub (c, middle))));
	guint         k;

	if (p->within == NULL || p->within->len == 0)
		return TRUE;
	for (k = 0; k < p->within->len; k++)
	{
		LrgGroomShape *shape = (LrgGroomShape *) g_ptr_array_index (p->within, k);

		if (_lrg_groom_shape_distance (shape, middle) <= size + shape->falloff)
			return TRUE;
	}
	return FALSE;
}

/* Throws @n_tries points on the surface and keeps them as often as the weight
 * there says. */
static void
fill_pool (GArray               *pool,
           LrgMeshSurface       *surface,
           const GroomPlacement *p,
           const gdouble        *sum,
           const gfloat         *bound,
           guint                 n_tries)
{
	const LrgMeshData *mesh = lrg_mesh_surface_get_mesh (surface);
	guint              n_triangles = lrg_mesh_data_get_n_triangles (mesh);
	gdouble            total = sum[n_triangles - 1];
	guint              i;

	g_array_set_size (pool, 0);
	for (i = 0; i < n_tries; i++)
	{
		guint32   key = lrg_hash_mix (i * 0x9e3779b9U ^ lrg_hash_mix (p->seed ^ 0x5ca77e2U));
		gdouble   pick = ((gdouble) i + groom_rnd (key, 1)) / n_tries * total;
		gfloat    r1 = groom_rnd (key, 2);
		gfloat    r2 = groom_rnd (key, 3);
		GroomSite site;
		guint     lo = 0;
		guint     hi = n_triangles - 1;

		while (lo < hi)
		{
			guint mid = lo + (hi - lo) / 2;

			if (sum[mid] > pick)
				hi = mid;
			else
				lo = mid + 1;
		}
		if (r1 + r2 > 1.0f)
		{
			r1 = 1.0f - r1;
			r2 = 1.0f - r2;
		}
		site.weight = layers_at (mesh, p, lo, r1, r2);
		if (p->weight != NULL)
			site.weight *= p->weight (surface, lo, r1, r2, p->weight_data);
		if (site.weight <= 0.0f)
			continue;
		lrg_mesh_surface_get_point (surface, lo, r1, r2, &site.point);
		site.weight *= _lrg_groom_shapes_weight (p, gv_load (site.point.position));
		if (groom_rnd (key, 4) * bound[lo] >= site.weight)
			continue;
		site.key = key;
		g_array_append_val (pool, site);
	}
}

GArray *
_lrg_groom_place (LrgMeshSurface        *surface,
                  const GroomPlacement  *p,
                  gdouble               *out_density,
                  GError               **error)
{
	const LrgMeshData  *mesh = lrg_mesh_surface_get_mesh (surface);
	guint               n_triangles = lrg_mesh_data_get_n_triangles (mesh);
	g_autoptr(GArray)   sites = g_array_new (FALSE, FALSE, sizeof (GroomSite));
	g_autoptr(GArray)   pool = g_array_new (FALSE, FALSE, sizeof (GroomSite));
	g_autoptr(GroomGrid) grid = NULL;
	g_autofree gdouble *sum = NULL;     /* running bound of the weight */
	g_autofree gfloat  *bound = NULL;
	g_autofree guint8  *taken = NULL;
	gdouble             total = 0.0;
	gdouble             tries;
	gdouble             want;
	gdouble             most = p->max_count > 0 ? (gdouble) p->max_count : 1.0e8;
	gdouble             density = p->density;
	gdouble             area = 0.0;     /* the weight's integral, estimated */
	guint               submesh = 0;
	guint               n_tries;
	guint               target;
	guint               goal;
	guint               pass;
	guint               i;
	guint               t;
	gfloat              radius;

	if (out_density != NULL)
		*out_density = 0.0;
	if (!check_layer (mesh, p->layers[0], 1, error) || !check_layer (mesh, p->layers[1], 1, error))
		return NULL;
	if (p->submesh != NULL)
	{
		gint found = lrg_mesh_data_find_submesh (mesh, p->submesh);

		if (found < 0)
		{
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
			             "The mesh has no submesh '%s'", p->submesh);
			return NULL;
		}
		submesh = (guint) found;
	}

	/* how much could grow on each triangle: the layers are linear on it,
	 * so their greatest values are at the corners */
	sum = g_new (gdouble, MAX (n_triangles, 1));
	bound = g_new0 (gfloat, MAX (n_triangles, 1));
	{
		gsize          n_floats = 0;
		const gfloat  *pos = lrg_mesh_data_get_positions (mesh, &n_floats);
		const guint32 *idx = lrg_mesh_data_get_indices (mesh, NULL);

		for (t = 0; t < n_triangles; t++)
		{
			static const gfloat corner[3][2] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f } };
			GroomV3             a = gv_load (pos + (gsize) idx[t * 3] * 3);
			GroomV3             b = gv_load (pos + (gsize) idx[t * 3 + 1] * 3);
			GroomV3             c = gv_load (pos + (gsize) idx[t * 3 + 2] * 3);
			gfloat              face = 0.5f * gv_len (gv_cross (gv_sub (b, a), gv_sub (c, a)));
			gfloat              most[3] = { 0.0f, 0.0f, 0.0f };
			guint               k;

			if (isfinite (face) && face > 0.0f && may_reach (p, a, b, c) &&
			    (p->submesh == NULL || lrg_mesh_data_get_triangle_submesh (mesh, t) == submesh))
			{
				for (k = 0; k < 3; k++)
				{
					most[0] = MAX (most[0], _lrg_groom_layer_value (mesh, p->layers[0], t, corner[k][0], corner[k][1]));
					most[1] = MAX (most[1], _lrg_groom_layer_value (mesh, p->layers[1], t, corner[k][0], corner[k][1]));
					most[2] = MAX (most[2], p->weight == NULL ? 1.0f :
					               p->weight (surface, t, corner[k][0], corner[k][1], p->weight_data));
				}
				bound[t] = most[0] * most[1] * most[2];
				total += (gdouble) face * bound[t];
			}
			sum[t] = total;
		}
	}
	if (total <= 0.0 || (p->count == 0 && density <= 0.0))
		return g_steal_pointer (&sites);

	want = MIN (p->count > 0 ? (gdouble) p->count : density * total, most);
	if (p->limit > 0 && want > (gdouble) p->limit)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
		             "%.0f of them are too many (at most %u); lower the density, the count or the segments", want,
		             p->limit);
		return NULL;
	}

	/* the pool: candidates as dense as the weight, POOL_FACTOR times over.
	 * Layers and shapes may turn most of them away: then try again with as
	 * many as it takes */
	tries = MAX (want * POOL_FACTOR, 64.0);
	for (pass = 0;; pass++)
	{
		gdouble cap = CLAMP (want * 2.0, MAX_TRIES, 2.0e8);

		n_tries = (guint) MIN (tries, cap);
		fill_pool (pool, surface, p, sum, bound, n_tries);
		area = total * pool->len / n_tries;
		if (p->count == 0)
			want = MIN (density * area, most);
		if (pass == 3 || pool->len >= want * POOL_FACTOR * 0.5 || tries >= cap)
			break;
		if (pool->len > 0)
			tries = 1.1 * n_tries * want * POOL_FACTOR / pool->len;
		else if (n_tries < 1000000)
			tries = MIN (n_tries * 64.0, 1.0e6);   /* a sliver, or nothing at all */
		else
			break;
	}
	if (pool->len == 0)
		return g_steal_pointer (&sites);
	if (p->count > 0)
	{
		density = p->count / area;
		target = p->count;
	}
	else
		target = (guint) MIN (floor (density * area + 0.5), 1.0e8);
	target = MIN (target, p->max_count > 0 ? p->max_count : target);
	target = MIN (target, pool->len);
	if (target == 0)
		return g_steal_pointer (&sites);
	density = target / area;
	if (out_density != NULL)
		*out_density = density;

	/* the candidates came triangle by triangle: shuffle them */
	for (i = pool->len - 1; i > 0; i--)
	{
		guint     j = (guint) (((guint64) lrg_hash_mix (i ^ lrg_hash_mix (p->seed ^ 0xa11ce5U)) * (i + 1)) >> 32);
		GroomSite a = g_array_index (pool, GroomSite, i);

		g_array_index (pool, GroomSite, i) = g_array_index (pool, GroomSite, j);
		g_array_index (pool, GroomSite, j) = a;
	}
	taken = g_new0 (guint8, pool->len);

	/* from a handful of sites to all of them; the distance for a density d
	 * is about 0.84 / sqrt (d) when no more fit */
	goal = target;
	while (goal > 16)
		goal = (goal + 1) / 2;
	radius = 0.84f / sqrtf ((gfloat) (density * goal / target));
	while (sites->len < target)
	{
		guint scan = (guint) MIN ((guint64) goal * POOL_FACTOR, pool->len);

		g_clear_pointer (&grid, _lrg_groom_grid_free);
		grid = _lrg_groom_grid_new (radius, goal * 2);
		for (i = 0; i < sites->len; i++)
		{
			const GroomSite *s = &g_array_index (sites, GroomSite, i);

			_lrg_groom_grid_add (grid, gv_load (s->point.position), gv_load (s->point.normal));
		}
		for (i = 0; i < scan && sites->len < goal; i++)
		{
			const GroomSite *s = &g_array_index (pool, GroomSite, i);
			GroomV3          at = gv_load (s->point.position);
			GroomV3          n = gv_load (s->point.normal);

			if (taken[i] || _lrg_groom_grid_near (grid, at, n, radius * MIN (1.0f / sqrtf (s->weight), 3.0f)))
				continue;
			taken[i] = 1;
			g_array_append_val (sites, *s);
			_lrg_groom_grid_add (grid, at, n);
		}
		if (sites->len >= goal)
		{
			if (goal < target)
			{
				goal = goal > target / 2 ? target : goal * 2;
				radius = MIN (radius * 0.94f, 0.84f / sqrtf ((gfloat) (density * goal / target)));
			}
		}
		else
			radius *= 0.93f;
		if (radius < 1e-4f / sqrtf ((gfloat) density))
			break;
	}
	return g_steal_pointer (&sites);
}

/* ==========================================================================
 * LrgScatter
 * ========================================================================== */

struct _LrgScatter
{
	GObject           parent_instance;

	gfloat            density;
	guint             count;
	guint             max_count;
	guint             seed;
	gchar            *density_layer;
	gchar            *mask_layer;
	gchar            *submesh;
	gfloat            align;
	gfloat            up[3];
	gfloat            direction[3];
	gchar            *direction_layer;
	gfloat            turn_random;
	gfloat            tilt_random;
	gfloat            offset;
	gfloat            scale_min;
	gfloat            scale_max;
	gchar            *scale_layer;
	gfloat            color[3];
	gfloat            color_random;

	GListStore       *exclude;
	GListStore       *attract;
	GPtrArray        *prototypes;   /* LrgMeshData */
	GArray           *weights;      /* gfloat */
	LrgGroomFieldFunc field_func;
	gpointer          field_data;
	GDestroyNotify    field_destroy;
};

#define F(member) G_STRUCT_OFFSET (LrgScatter, member)

static const GroomField fields[] = {
	{ "density", GROOM_FIELD_FLOAT, F (density), 0, 1e12, 10, 0, 0, NULL, "Instances per square unit" },
	{ "count", GROOM_FIELD_UINT, F (count), 0, 100000000, 0, 0, 0, NULL, "Exact number instead of a density (0: by density)" },
	{ "max-count", GROOM_FIELD_UINT, F (max_count), 1, 100000000, 1000000, 0, 0, NULL, "Never place more than this" },
	{ "seed", GROOM_FIELD_UINT, F (seed), 0, G_MAXUINT32, 0, 0, 0, NULL, "Random seed" },
	{ "density-layer", GROOM_FIELD_STRING, F (density_layer), 0, 0, 0, 0, 0, NULL, "1-component mesh layer that multiplies the density" },
	{ "mask-layer", GROOM_FIELD_STRING, F (mask_layer), 0, 0, 0, 0, 0, NULL, "A second density layer" },
	{ "submesh", GROOM_FIELD_STRING, F (submesh), 0, 0, 0, 0, 0, NULL, "Only on this submesh" },
	{ "align", GROOM_FIELD_FLOAT, F (align), 0, 1, 1, 0, 0, NULL, "0 stands along up, 1 along the surface normal" },
	{ "up", GROOM_FIELD_VEC3, F (up), -1e6, 1e6, 0, 1, 0, NULL, "The up direction align mixes with the normal" },
	{ "direction", GROOM_FIELD_VEC3, F (direction), -1e6, 1e6, 0, 0, 1, NULL, "Where the front of an instance points, laid along the surface" },
	{ "direction-layer", GROOM_FIELD_STRING, F (direction_layer), 0, 0, 0, 0, 0, NULL, "3-component mesh layer of directions" },
	{ "turn-random", GROOM_FIELD_FLOAT, F (turn_random), 0, 180, 180, 0, 0, NULL, "Random turn around the up axis, degrees either way" },
	{ "tilt-random", GROOM_FIELD_FLOAT, F (tilt_random), 0, 90, 0, 0, 0, NULL, "Random lean, degrees" },
	{ "offset", GROOM_FIELD_FLOAT, F (offset), -1e6, 1e6, 0, 0, 0, NULL, "Distance above the surface (negative sinks in)" },
	{ "scale-min", GROOM_FIELD_FLOAT, F (scale_min), 0, 1e6, 1, 0, 0, NULL, "Smallest size" },
	{ "scale-max", GROOM_FIELD_FLOAT, F (scale_max), 0, 1e6, 1, 0, 0, NULL, "Largest size" },
	{ "scale-layer", GROOM_FIELD_STRING, F (scale_layer), 0, 0, 0, 0, 0, NULL, "1-component mesh layer that multiplies the size" },
	{ "color", GROOM_FIELD_VEC3, F (color), 0, 1000, 1, 1, 1, NULL, "Linear colour that multiplies the mesh's" },
	{ "color-random", GROOM_FIELD_FLOAT, F (color_random), 0, 1, 0, 0, 0, NULL, "How much the brightness varies" },
};

#undef F

G_DEFINE_FINAL_TYPE (LrgScatter, lrg_scatter, G_TYPE_OBJECT)

static void
lrg_scatter_finalize (GObject *object)
{
	LrgScatter *self = LRG_SCATTER (object);

	_lrg_groom_fields_clear (self, fields, G_N_ELEMENTS (fields));
	if (self->field_destroy != NULL)
		self->field_destroy (self->field_data);
	g_object_unref (self->exclude);
	g_object_unref (self->attract);
	g_ptr_array_unref (self->prototypes);
	g_array_unref (self->weights);
	G_OBJECT_CLASS (lrg_scatter_parent_class)->finalize (object);
}

static void
lrg_scatter_get_property (GObject    *object,
                          guint       prop_id,
                          GValue     *value,
                          GParamSpec *pspec)
{
	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (fields))
		_lrg_groom_field_get (object, &fields[prop_id - 1], value);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_scatter_set_property (GObject      *object,
                          guint         prop_id,
                          const GValue *value,
                          GParamSpec   *pspec)
{
	if (prop_id >= 1 && prop_id <= G_N_ELEMENTS (fields))
		_lrg_groom_field_set (object, &fields[prop_id - 1], value, pspec);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_scatter_class_init (LrgScatterClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_scatter_finalize;
	object_class->get_property = lrg_scatter_get_property;
	object_class->set_property = lrg_scatter_set_property;
	_lrg_groom_fields_install (object_class, fields, G_N_ELEMENTS (fields), 1);
}

static void
lrg_scatter_init (LrgScatter *self)
{
	_lrg_groom_fields_init (self, fields, G_N_ELEMENTS (fields));
	self->exclude = g_list_store_new (LRG_TYPE_GROOM_SHAPE);
	self->attract = g_list_store_new (LRG_TYPE_GROOM_SHAPE);
	self->prototypes = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_mesh_data_free);
	self->weights = g_array_new (FALSE, FALSE, sizeof (gfloat));
}

LrgScatter *
lrg_scatter_new (void)
{
	return (LrgScatter *) g_object_new (LRG_TYPE_SCATTER, NULL);
}

gboolean
lrg_scatter_set_vector (LrgScatter  *self,
                        const gchar *name,
                        gfloat       x,
                        gfloat       y,
                        gfloat       z)
{
	g_return_val_if_fail (LRG_IS_SCATTER (self) && name != NULL, FALSE);
	return _lrg_groom_field_set_vec3 (self, fields, G_N_ELEMENTS (fields), name, x, y, z);
}

gboolean
lrg_scatter_get_vector (LrgScatter  *self,
                        const gchar *name,
                        gfloat      *out)
{
	g_return_val_if_fail (LRG_IS_SCATTER (self) && name != NULL && out != NULL, FALSE);
	return _lrg_groom_field_get_vec3 (self, fields, G_N_ELEMENTS (fields), name, out);
}

guint
lrg_scatter_add_prototype (LrgScatter        *self,
                           const LrgMeshData *mesh,
                           gfloat             weight)
{
	g_return_val_if_fail (LRG_IS_SCATTER (self) && mesh != NULL, 0);
	weight = isfinite (weight) && weight > 0.0f ? weight : 0.0f;
	g_ptr_array_add (self->prototypes, lrg_mesh_data_copy (mesh));
	g_array_append_val (self->weights, weight);
	return self->prototypes->len - 1;
}

void
lrg_scatter_add_exclusion (LrgScatter    *self,
                           LrgGroomShape *shape)
{
	g_return_if_fail (LRG_IS_SCATTER (self) && LRG_IS_GROOM_SHAPE (shape));
	g_list_store_append (self->exclude, shape);
}

void
lrg_scatter_add_attractor (LrgScatter    *self,
                           LrgGroomShape *shape)
{
	g_return_if_fail (LRG_IS_SCATTER (self) && LRG_IS_GROOM_SHAPE (shape));
	g_list_store_append (self->attract, shape);
}

void
lrg_scatter_set_field_func (LrgScatter        *self,
                            LrgGroomFieldFunc  func,
                            gpointer           user_data,
                            GDestroyNotify     destroy)
{
	g_return_if_fail (LRG_IS_SCATTER (self));
	if (self->field_destroy != NULL)
		self->field_destroy (self->field_data);
	self->field_func = func;
	self->field_data = user_data;
	self->field_destroy = destroy;
}

LrgInstanceSet *
lrg_scatter_generate (LrgScatter      *self,
                      LrgMeshSurface  *surface,
                      GError         **error)
{
	const LrgMeshData        *mesh;
	g_autoptr(LrgInstanceSet) set = NULL;
	g_autoptr(GArray)         sites = NULL;
	g_autoptr(GPtrArray)      exclude = NULL;
	g_autoptr(GPtrArray)      attract = NULL;
	GroomPlacement            place;
	GroomFlow                 flow;
	gfloat                    total = 0.0f;
	guint                     i;

	g_return_val_if_fail (LRG_IS_SCATTER (self) && LRG_IS_MESH_SURFACE (surface), NULL);
	mesh = lrg_mesh_surface_get_mesh (surface);
	if (!check_layer (mesh, self->direction_layer, 3, error) || !check_layer (mesh, self->scale_layer, 1, error))
		return NULL;

	memset (&place, 0, sizeof place);
	place.density = self->density;
	place.count = self->count;
	place.max_count = self->max_count;
	place.seed = self->seed;
	place.layers[0] = self->density_layer;
	place.layers[1] = self->mask_layer;
	place.submesh = self->submesh;
	exclude = _lrg_groom_snapshot (self->exclude);
	attract = _lrg_groom_snapshot (self->attract);
	place.exclude = exclude;
	sites = _lrg_groom_place (surface, &place, NULL, error);
	if (sites == NULL)
		return NULL;

	memset (&flow, 0, sizeof flow);
	memcpy (flow.base, self->direction, sizeof flow.base);
	flow.layer = self->direction_layer;
	flow.attract = attract;
	flow.func = self->field_func;
	flow.func_data = self->field_data;

	set = lrg_instance_set_new ();
	for (i = 0; i < self->prototypes->len; i++)
	{
		lrg_instance_set_add_prototype (set, (const LrgMeshData *) g_ptr_array_index (self->prototypes, i));
		total += g_array_index (self->weights, gfloat, i);
	}
	for (i = 0; i < sites->len; i++)
	{
		const GroomSite *s = &g_array_index (sites, GroomSite, i);
		GroomV3          at = gv_load (s->point.position);
		GroomV3          n = gv_load (s->point.normal);
		GroomV3          up = gv_unit_or (gv_load (self->up), gv (0.0f, 1.0f, 0.0f));
		GroomV3          front;
		GroomV3          side;
		gfloat           scale;
		gfloat           shade;
		gfloat           m[16];
		gfloat           color[4];
		guint            which = 0;

		up = gv_unit_or (gv_mix (up, n, self->align), n);
		front = _lrg_groom_flow_at (&flow, surface, s->point.triangle, s->point.u, s->point.v, at, up);
		front = gv_rotate (front, up, self->turn_random * (gfloat) (G_PI / 180.0) * groom_rnd2 (s->key, 10));
		if (self->tilt_random > 0.0f)
		{
			GroomV3 axis = gv_rotate (front, up, 6.2831853f * groom_rnd (s->key, 11));
			gfloat  lean = self->tilt_random * (gfloat) (G_PI / 180.0) * groom_rnd (s->key, 12);

			up = gv_rotate (up, axis, lean);
			front = gv_rotate (front, axis, lean);
		}
		side = gv_cross (up, front);
		scale = self->scale_min + (self->scale_max - self->scale_min) * groom_rnd (s->key, 13);
		scale *= _lrg_groom_layer_value (mesh, self->scale_layer, s->point.triangle, s->point.u, s->point.v);
		if (scale <= 0.0f)
			continue;
		at = gv_mad (at, n, self->offset);
		gv_store (m, gv_scale (side, scale));
		gv_store (m + 4, gv_scale (up, scale));
		gv_store (m + 8, gv_scale (front, scale));
		gv_store (m + 12, at);
		m[3] = m[7] = m[11] = 0.0f;
		m[15] = 1.0f;
		shade = 1.0f + self->color_random * groom_rnd2 (s->key, 14);
		color[0] = self->color[0] * shade;
		color[1] = self->color[1] * shade;
		color[2] = self->color[2] * shade;
		color[3] = 1.0f;
		if (total > 0.0f)
		{
			gfloat pick = groom_rnd (s->key, 15) * total;

			while (which + 1 < self->weights->len && pick >= g_array_index (self->weights, gfloat, which))
				pick -= g_array_index (self->weights, gfloat, which++);
		}
		lrg_instance_set_add (set, m, color, which);
	}
	return (LrgInstanceSet *) g_steal_pointer (&set);
}
