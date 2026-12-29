/* lrg-groom-grow.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Grows a layer on a skin.
 *
 * Hair and fur: guides grow point by point along the comb field, pulled by
 * gravity and kept out of the skin.  Every strand is a mix of the guides
 * around its root, then gathers into its lock, curls, strays, is cut, and
 * is pushed out of the skin once more.
 *
 * Feathers: a spine marches over the skin.  It rises with the skin at once
 * but falls away only as fast as a stiff feather can bend, and its height
 * grows from root to tip: so each feather lies on the ones behind it.
 *
 * Random numbers are hashes of a strand's own key, so the result does not
 * depend on the number of threads.
 */

#include "lrg-groom-private.h"

#define DEG ((gfloat) (G_PI / 180.0))
#define GUIDES_PER_STRAND (4)

/* points of one layer: 1.6 GB of them, and as much again while growing */
#define MAX_POINTS (1U << 27)

/* strands of one layer, however few points they have: placing them takes
 * several times the memory of the strands */
#define MAX_STRANDS (1U << 24)

typedef struct
{
	LrgGroomLayer     *layer;
	LrgFeather        *feather;    /* of a feather layer */
	LrgMeshSurface    *surface;
	const LrgMeshData *mesh;
	GroomFlow          flow;
	GPtrArray         *trims;      /* LrgGroomShape */
	GroomCoatLayer    *coat;
	guint32            seed;
	guint              segs;
	guint              n_points;
	GroomV3            down;
	gfloat             reach;      /* how far a point may be inside the skin */

	/* guides */
	GArray            *guide_sites;   /* GroomSite */
	GroomV3           *guide_points;
	gfloat            *guide_lengths;
	guint              n_guides;
	GroomGrid         *guide_grid;

	/* locks */
	GroomGrid         *lock_grid;
	guint              n_locks;

	/* large locks */
	GroomGrid         *big_grid;
	guint              n_big;
	guint             *big_of;        /* per strand: who leads it; itself for nobody */
	GroomV3           *big_off;       /* n_big * n_points: how far each goes its own way */
	guint             *guide_groups;
	guint             *guide_ties;
	GroomV3           *loose;         /* the strands before styling */
} Grow;

/* A field function may belong to a scripting language: it is called on the
 * caller's thread only, one place after the other. */
static void
grow_range (Grow           *g,
            guint           n,
            guint           grain,
            GroomRangeFunc  func)
{
	if (g->flow.func == NULL)
		_lrg_groom_parallel (n, grain, func, g);
	else if (n > 0)
		func (0, n, g);
}

static gfloat
local_length (Grow            *g,
              const GroomSite *s)
{
	return g->layer->length * _lrg_groom_layer_value (g->mesh, g->layer->length_layer, s->point.triangle, s->point.u,
	                                                  s->point.v);
}

static GroomV3
flow_at (Grow         *g,
         LrgMeshPoint *at,
         GroomV3       normal)
{
	return _lrg_groom_flow_at (&g->flow, g->surface, at->triangle, at->u, at->v, gv_load (at->position), normal);
}

/* Moves @p out of the skin; TRUE when it had to. */
static gboolean
keep_out (Grow    *g,
          GroomV3 *p,
          gfloat   clearance,
          gfloat   reach)
{
	LrgMeshPoint near;
	gfloat       q[3];

	gv_store (q, *p);
	if (!lrg_mesh_surface_closest_point (g->surface, q, reach, &near) ||
	    (!near.backface && near.distance >= clearance))
		return FALSE;
	*p = gv_mad (gv_load (near.position), gv_load (near.normal), clearance);
	return TRUE;
}

/* ==========================================================================
 * Hair: one strand on its own (a guide, or every strand without guides)
 * ========================================================================== */

static void
grow_strand (Grow            *g,
             const GroomSite *site,
             gfloat           length,
             GroomV3         *out)
{
	LrgGroomLayer *l = g->layer;
	LrgMeshPoint   at = site->point;
	GroomV3        n = gv_load (at.normal);
	GroomV3        p = gv_load (at.position);
	GroomV3        to = flow_at (g, &at, n);
	GroomV3        dir;
	gfloat         lift = (l->lift + l->lift_random * groom_rnd2 (site->key, 20)) * DEG;
	gfloat         step = length / (gfloat) g->segs;
	gfloat         turn = l->comb_random * DEG * groom_rnd2 (site->key, 21);
	/* the share of the way to the comb direction taken each step, so that
	 * the whole length covers `comb` of it whatever the segment count */
	gfloat         pull = l->comb >= 1.0f ? 1.0f : 1.0f - powf (1.0f - l->comb, 3.0f / (gfloat) g->segs);
	guint          j;

	lift = CLAMP (lift, 0.0f, 1.5707f);
	to = gv_rotate (to, n, turn);
	dir = gv_add (gv_scale (to, cosf (lift)), gv_scale (n, sinf (lift)));
	out[0] = p;
	for (j = 1; j <= g->segs; j++)
	{
		gfloat q[3];

		p = gv_mad (p, dir, step);
		if (l->collide && keep_out (g, &p, l->skin_offset, g->reach))
			dir = gv_unit_or (gv_sub (p, out[j - 1]), dir);
		/* a strand keeps its length: whatever moved it, the step stays */
		p = gv_mad (out[j - 1], gv_unit_or (gv_sub (p, out[j - 1]), dir), step);
		out[j] = p;

		/* near the skin the field below leads; further out the strand keeps
		 * the way it was sent */
		gv_store (q, p);
		if (j < g->segs && lrg_mesh_surface_closest_point (g->surface, q, 0.35f * length, &at))
		{
			GroomV3 m = gv_load (at.normal);

			to = gv_rotate (flow_at (g, &at, m), m, turn);
		}
		dir = gv_unit_or (gv_mix (dir, to, pull), dir);
		dir = gv_unit_or (gv_mad (dir, g->down, 2.0f * l->gravity / (gfloat) g->segs), dir);
	}
}

static void
grow_guides_range (guint    first,
                   guint    end,
                   gpointer data)
{
	Grow *g = (Grow *) data;
	guint i;

	for (i = first; i < end; i++)
	{
		const GroomSite *s = &g_array_index (g->guide_sites, GroomSite, i);

		g->guide_lengths[i] = MAX (local_length (g, s), 1e-6f);
		grow_strand (g, s, g->guide_lengths[i], g->guide_points + (gsize) i * g->n_points);
	}
}

/* the point at @t (0 .. 1) of a polyline of @n points, by index */
static GroomV3
polyline_at (const GroomV3 *points,
             guint          n,
             gfloat         t)
{
	gfloat f = CLAMP (t, 0.0f, 1.0f) * (gfloat) (n - 1);
	guint  i = MIN ((guint) f, n - 2);

	return gv_mix (points[i], points[i + 1], f - (gfloat) i);
}

static gfloat
polyline_length (const GroomV3 *points,
                 guint          n)
{
	gfloat l = 0.0f;
	guint  i;

	for (i = 1; i < n; i++)
		l += gv_len (gv_sub (points[i], points[i - 1]));
	return l;
}

/* guides made by hand, resampled to the layer's segments */
static void
take_guides (Grow *g)
{
	guint n = g_list_model_get_n_items (G_LIST_MODEL (g->layer->guides));
	guint i;
	guint j;

	g->guide_sites = g_array_new (FALSE, TRUE, sizeof (GroomSite));
	g->guide_points = g_new0 (GroomV3, (gsize) n * g->n_points);
	g->guide_lengths = g_new0 (gfloat, n);
	g->guide_groups = g_new0 (guint, MAX (n, 1));
	g->guide_ties = g_new0 (guint, MAX (n, 1));
	for (i = 0; i < n; i++)
	{
		g_autoptr(LrgGroomGuide) guide = (LrgGroomGuide *) g_list_model_get_item (G_LIST_MODEL (g->layer->guides), i);
		gsize                    n_floats = 0;
		const gfloat            *raw = lrg_groom_guide_get_points (guide, &n_floats);
		guint                    count = (guint) (n_floats / 3);
		GroomV3                 *points = g->guide_points + (gsize) g->guide_sites->len * g->n_points;
		gfloat                   total;
		gfloat                   walked = 0.0f;
		guint                    k = 0;
		GroomSite                site;
		GroomV3                  shift;

		memset (&site, 0, sizeof site);
		if (count < 2 || !lrg_mesh_surface_closest_point (g->surface, raw, G_MAXFLOAT, &site.point))
			continue;
		total = polyline_length ((const GroomV3 *) (gconstpointer) raw, count);
		if (total <= 0.0f)
			continue;
		site.key = lrg_hash_mix (g->seed ^ (i + 1));
		shift = gv_sub (gv_load (site.point.position), gv_load (raw));
		/* one that says where each point of a strand is keeps them */
		for (j = 0; g->layer->guide_lengths && count == g->n_points && j < count; j++)
			points[j] = gv_add (shift, gv_load (raw + j * 3));
		for (; j < g->n_points; j++)
		{
			gfloat  want = total * (gfloat) j / (gfloat) g->segs;
			gfloat  seg = 0.0f;

			for (;;)
			{
				seg = gv_len (gv_sub (gv_load (raw + (k + 1) * 3), gv_load (raw + k * 3)));
				if (walked + seg >= want || k + 2 >= count)
					break;
				walked += seg;
				k++;
			}
			points[j] = gv_add (shift, gv_mix (gv_load (raw + k * 3), gv_load (raw + (k + 1) * 3),
			                                   seg > 0.0f ? CLAMP ((want - walked) / seg, 0.0f, 1.0f) : 0.0f));
		}
		g->guide_lengths[g->guide_sites->len] = total;
		g->guide_groups[g->guide_sites->len] = guide->group;
		g->guide_ties[g->guide_sites->len] = guide->tie;
		g_array_append_val (g->guide_sites, site);
	}
	g->n_guides = g->guide_sites->len;
}

/* Pass 1: every strand's own line from the guides around it. */
static void
grow_children_range (guint    first,
                     guint    end,
                     gpointer data)
{
	Grow          *g = (Grow *) data;
	LrgGroomLayer *l = g->layer;
	guint          i;
	g_autofree GroomV3 *places = l->guide_places > 0.0f ? g_new (GroomV3, g->n_points) : NULL;

	for (i = first; i < end; i++)
	{
		GroomStrand *s = &g->coat->strands[i];
		GroomV3     *out = g->loose + (gsize) i * g->n_points;
		guint        near[GUIDES_PER_STRAND];
		gfloat       dist[GUIDES_PER_STRAND];
		gfloat       weight[GUIDES_PER_STRAND];
		gfloat       sum = 0.0f;
		gfloat       measured;
		gfloat       factor;
		guint        n;
		guint        j;
		guint        k;

		if (g->n_guides == 0)
		{
			GroomSite site;

			memset (&site, 0, sizeof site);
			lrg_mesh_surface_get_point (g->surface, s->triangle, s->u, s->v, &site.point);
			site.key = s->key;
			grow_strand (g, &site, s->length, out);
			continue;
		}
		n = _lrg_groom_grid_nearest (g->guide_grid, s->root, s->normal, GUIDES_PER_STRAND, near, dist);
		for (k = 0; k < n; k++)
		{
			/* fades to nothing at the furthest one: no jump where the set
			 * of nearest guides changes */
			gfloat far = n > 1 ? dist[n - 1] * 1.05f + 1e-9f : 1.0f;
			gfloat f = n > 1 ? 1.0f - dist[k] / far : 1.0f;

			weight[k] = f * f / (dist[k] / far + 0.05f);
			if (k > 0 && l->keep_parting > 0.0f)
			{
				/* on this side of a parting: guides that go another way are left alone */
				const GroomV3 *first = g->guide_points + (gsize) near[0] * g->n_points, *other = g->guide_points + (gsize) near[k] * g->n_points;
				const GroomV3  a = gv_unit_or (gv_sub (first[g->n_points / 3u], first[0]), s->normal), b = gv_unit_or (gv_sub (other[g->n_points / 3u], other[0]), s->normal);

				weight[k] *= 1.0f - l->keep_parting * (1.0f - groom_smooth (0.2f, 0.75f, gv_dot (a, b)));
			}
			if (k > 0 && g->guide_groups != NULL && g->guide_groups[near[k]] != g->guide_groups[near[0]])
				weight[k] = 0.0f;
			sum += weight[k];
		}
		/* the tie of the nearest guide holds it */
		if (g->guide_ties != NULL && g->coat->ties != NULL)
			s->tie = MIN (g->guide_ties[near[0]], g->coat->ties->len);
		if (l->guide_lengths)
		{
			gfloat mean = 0.0f;

			for (k = 0; k < n; k++)
				mean += weight[k] / sum * g->guide_lengths[near[k]];
			/* shorter by as much as others of the layer are */
			s->length *= mean / MAX (l->length, 1e-9f);
		}
		for (j = 0; j < g->n_points; j++)
		{
			GroomV3 offset = gv (0.0f, 0.0f, 0.0f), there = gv (0.0f, 0.0f, 0.0f);

			for (k = 0; k < n; k++)
			{
				const GroomV3   *points = g->guide_points + (gsize) near[k] * g->n_points;
				const GroomSite *site = &g_array_index (g->guide_sites, GroomSite, near[k]);
				GroomV3          d = gv_carry (gv_sub (points[j], points[0]), gv_load (site->point.normal), s->normal);

				offset = gv_mad (offset, d, weight[k] / (sum * g->guide_lengths[near[k]]));
				there = gv_mad (there, points[j], weight[k] / sum);
			}
			out[j] = offset;
			if (places != NULL)
				places[j] = there;
		}
		/* guides pointing apart cancel out: give the strand its length back */
		measured = polyline_length (out, g->n_points);
		factor = measured > 1e-6f ? s->length * MIN (1.0f / measured, 2.0f) : 0.0f;
		for (j = 0; j < g->n_points; j++)
		{
			GroomV3 d = gv_scale (out[j], factor);
			gfloat  turn = l->comb_random * DEG * groom_rnd2 (s->key, 22) * (gfloat) j / (gfloat) g->segs;

			out[j] = gv_add (s->root, gv_rotate (d, s->normal, turn));
			if (places != NULL)
				out[j] = gv_mix (out[j], places[j], (g->coat->ties == NULL || s->tie > 0 ? l->guide_places : 0.0f) * groom_smooth (0.0f, 0.2f, (gfloat) j / (gfloat) g->segs));
		}
	}
}

/* Whether two strands go the same way at first: a lock does not reach over a parting. */
static gboolean
goes_along (const Grow *g,
            guint       a,
            guint       b)
{
	const GroomV3 *one = g->loose + (gsize) a * g->n_points, *other = g->loose + (gsize) b * g->n_points;
	const guint    third = g->n_points / 3u;

	return !(gv_dot (gv_unit_or (gv_sub (one[third], one[0]), g->coat->strands[a].normal),
	                 gv_unit_or (gv_sub (other[third], other[0]), g->coat->strands[a].normal)) < 1.0f - 0.65f * g->layer->keep_parting);
}

static void
join_big_range (guint    first,
                guint    end,
                gpointer data)
{
	Grow *g = data;
	guint i;

	for (i = first; i < end; i++)
	{
		const GroomStrand *s = &g->coat->strands[i];
		gfloat             apart;
		guint              lead = i;

		(void) _lrg_groom_grid_nearest (g->big_grid, s->root, s->normal, 1, &lead, &apart);
		g->big_of[i] = apart < 2.0f * g->layer->lock_size && goes_along (g, i, lead) ? lead : G_MAXUINT;
	}
}

/* How far each large lock goes its own way: over or under its neighbours, and from side to
 * side.  Its frame is carried along it, so over stays away from the head where it hangs. */
static void
stray_big (Grow *g)
{
	const LrgGroomLayer *l = g->layer;
	guint                i, j;

	g->big_off = g_new0 (GroomV3, (gsize) g->n_big * g->n_points);
	for (i = 0; i < g->n_big; i++)
	{
		const GroomV3 *line = g->loose + (gsize) i * g->n_points;
		const guint32  key = g->coat->strands[i].key;
		GroomV3        before = gv_unit_or (gv_sub (line[1], line[0]), g->coat->strands[i].normal);
		GroomV3        out = gv_unit_or (gv_reject (g->coat->strands[i].normal, before), gv_perp (before));
		const gfloat   over = -0.55f + 1.55f * groom_rnd (key, 40), waves = 0.6f + 0.8f * groom_rnd (key, 41), begins = 6.2831853f * groom_rnd (key, 42);

		for (j = 0; j < g->n_points; j++)
		{
			const gfloat  t = (gfloat) j / (gfloat) g->segs, much = l->lock_stray * groom_smooth (0.04f, 0.45f, t);
			const GroomV3 along = gv_unit_or (gv_sub (line[MIN (j + 1, g->segs)], line[j > 0 ? j - 1 : 0]), before);

			out = gv_carry (out, before, along);
			before = along;
			g->big_off[(gsize) i * g->n_points + j] =
				gv_add (gv_scale (out, much * (over + 0.25f * sinf (6.2831853f * waves * 1.3f * t + 2.0f * begins))),
				        gv_scale (gv_cross (along, out), much * sinf (6.2831853f * waves * t + begins)));
		}
	}
}

/* point @j of strand @i, as the large lock has it that it belongs to */
static GroomV3
in_big (const Grow *g,
        guint       i,
        guint       j)
{
	const GroomV3 p = g->loose[(gsize) i * g->n_points + j];
	const guint   lead = g->big_of != NULL ? g->big_of[i] : G_MAXUINT;
	gfloat        apart, hold, t = (gfloat) j / (gfloat) g->segs;

	if (lead == G_MAXUINT)
		return p;
	apart = gv_len (gv_sub (g->coat->strands[i].root, g->coat->strands[lead].root));
	hold = 1.0f - groom_smooth (1.0f, 2.0f, apart / MAX (g->layer->lock_size, 1e-9f));
	return gv_add (gv_mix (p, g->loose[(gsize) lead * g->n_points + j], hold * g->layer->lock_pull * powf (t, g->layer->clump_shape)),
	               gv_scale (g->big_off[(gsize) lead * g->n_points + j], hold));
}

/* Pass 2: locks, curls, frizz, trims, skin. */
static void
style_range (guint    first,
             guint    end,
             gpointer data)
{
	Grow              *g = (Grow *) data;
	LrgGroomLayer     *l = g->layer;
	guint              n_trims = g->trims->len;
	g_autofree GroomV3 *copy = g_new (GroomV3, g->n_points);
	guint              i;

	for (i = first; i < end; i++)
	{
		GroomStrand   *s = &g->coat->strands[i];
		const GroomV3 *loose = g->loose + (gsize) i * g->n_points;
		GroomV3       *out = g->coat->points + (gsize) i * g->n_points;
		guint          lock = i;
		gfloat         apart = 0.0f;
		guint32        lock_key;
		gfloat         phase;
		GroomV3        side;
		GroomV3        before;
		GroomV3        out_of;
		gfloat         cut = 1.0f, wide = 1.0f, turns = 1.0f;
		gfloat         tiny;
		/* those that swing are among the first: none of them strays, or a lock would go with it */
		const gboolean alone = l->stray > 0.0f && i >= 256u && groom_rnd (s->key, 36) < l->stray_share && !(l->guide_lengths && s->length < 0.3f * l->length);
		guint          j;
		guint          k;

		/* what is braided or wound has its place already */
		const gboolean woven = s->tie > 0 && g_array_index (g->coat->ties, GroomTie, s->tie - 1u).kind != LRG_GROOM_TIED_TAIL;

		if (g->n_locks > 0 && !woven)
			_lrg_groom_grid_nearest (g->lock_grid, s->root, s->normal, 1, &lock, &apart);
		/* a lock does not reach over a parting */
		if (lock != i && l->keep_parting > 0.0f)
		{
			if (!goes_along (g, i, lock))
				lock = i;
		}
		lock_key = g->coat->strands[lock].key;
		phase = 6.2831853f * (groom_rnd (lock_key, 30) + l->curl_random * groom_rnd2 (s->key, 31));

		/* What is much shorter than the rest, as at shorn sides, is no part of a lock that is
		 * wider than it is long. */
		tiny = l->guide_lengths ? groom_smooth (0.08f, 0.35f, s->length / MAX (l->length, 1e-9f)) : 1.0f;
		/* shorn hair lets the skin through */
		if (tiny < 1.0f)
			s->width *= 0.4f + 0.6f * tiny;
		if (g->big_of != NULL && !woven)
		{
			/* no two curls are alike */
			wide = 1.0f + 0.35f * groom_rnd2 (lock_key, 43);
			/* and some wind the other way */
			turns = (1.0f + 0.22f * groom_rnd2 (lock_key, 44)) * (groom_rnd (lock_key, 45) < 0.5f ? -1.0f : 1.0f);
			/* A lock that waves is one when it moves, or its waves would come apart; straight hair
			 * spreads and closes the gaps. */
			s->lay.z = alone || l->curl_radius < 0.3f * l->clump_size ? 0.0f : (gfloat) (lock + 1u);
			s->lay.y = 0.55f * groom_rnd2 (g->big_of[i] != G_MAXUINT ? g->coat->strands[g->big_of[i]].key : lock_key, 49) + 0.45f * groom_rnd2 (lock_key, 49);
		}
		s->streak = l->streaks > 0.0f && groom_rnd (lock_key, 55) < l->streaks;
		if (l->tip_random > 0.0f && !woven)
		{
			const guint  lead = g->big_of != NULL && g->big_of[i] != G_MAXUINT ? g->big_of[i] : lock;
			const gfloat big = groom_rnd (g->coat->strands[lead].key, 45), small = groom_rnd (lock_key, 46), own = groom_rnd (s->key, 47);

			cut = MAX (1.0f - l->tip_random * (0.38f * big + 0.27f * small * small + 0.35f * own * own), 0.05f);
			s->lay.x = cut;
		}
		before = gv_unit_or (gv_sub (loose[1], loose[0]), s->normal);
		out_of = gv_unit_or (gv_reject (s->normal, before), gv_perp (before));
		side = gv_unit_or (gv_reject (gv_perp (g->coat->strands[lock].normal), before), gv_perp (before));
		for (j = 0; j < g->n_points; j++)
		{
			gfloat  t = (gfloat) j / (gfloat) g->segs;
			GroomV3 p = alone || woven || g->big_of == NULL ? loose[j] : tiny >= 1.0f ? in_big (g, i, j) : gv_mix (loose[j], in_big (g, i, j), tiny);
			GroomV3 tangent = gv_unit_or (gv_sub (loose[MIN (j + 1, g->segs)], loose[j > 0 ? j - 1 : 0]), before);
			gfloat  ramp = MIN (t * 3.0f, 1.0f);

			side = gv_carry (side, before, tangent);
			out_of = gv_carry (out_of, before, tangent);
			before = tangent;
			if (alone)
			{
				/* a long bow away from the others */
				const gfloat w = 6.2831853f * (0.35f + 0.9f * groom_rnd (s->key, 37)) * t, much = l->stray * groom_smooth (0.02f, 0.6f, t) * (0.35f + 0.65f * groom_rnd (s->key, 38));

				p = gv_mad (p, out_of, much * (0.55f + 0.45f * sinf (w + 6.28f * groom_rnd (s->key, 39))));
				p = gv_mad (p, gv_cross (tangent, out_of), much * sinf (w * 1.3f + 6.28f * groom_rnd (s->key, 48)));
			}
			else if (lock != i && l->clump > 0.0f)
			{
				/* strands far from a lock (at a border) are let go */
				gfloat hold = tiny * l->clump * (1.0f - groom_smooth (1.2f, 2.2f, apart / MAX (l->clump_size, 1e-9f)));

				p = gv_mix (p, g->big_of != NULL ? in_big (g, lock, j) : g->loose[(gsize) lock * g->n_points + j], hold * powf (t, l->clump_shape));
			}
			if (l->curl_radius > 0.0f && !woven)
			{
				gfloat  a = phase + 6.2831853f * l->curl_turns * turns * t;
				GroomV3 b = gv_cross (tangent, side);

				/* the circle starts on the strand, so the root stays put */
				p = gv_mad (p, side, tiny * l->curl_radius * wide * ramp * cosf (a));
				p = gv_mad (p, b, tiny * l->curl_radius * wide * ramp * sinf (a));
			}
			if (l->frizz > 0.0f)
			{
				gfloat  f = tiny * l->frizz * ramp;
				gfloat  w = 6.2831853f * l->frizz_frequency * t;
				GroomV3 b = gv_cross (tangent, side);
				gfloat  x = sinf (w + 6.28f * groom_rnd (s->key, 32)) * 0.6f +
				            sinf (w * 2.3f + 6.28f * groom_rnd (s->key, 33)) * 0.4f;
				gfloat  y = sinf (w * 1.1f + 6.28f * groom_rnd (s->key, 34)) * 0.6f +
				            sinf (w * 2.7f + 6.28f * groom_rnd (s->key, 35)) * 0.4f;

				p = gv_mad (gv_mad (p, side, f * x), b, f * y);
			}
			out[j] = p;
		}

		/* cut at the first trim it enters */
		for (k = 0; k < n_trims; k++)
		{
			LrgGroomShape *shape = (LrgGroomShape *) g_ptr_array_index (g->trims, k);
			gfloat         last = _lrg_groom_shape_distance (shape, out[0]);

			if (last <= 0.0f)
				cut = 0.0f;
			for (j = 1; j < g->n_points && cut > 0.0f; j++)
			{
				gfloat d = _lrg_groom_shape_distance (shape, out[j]);

				if (d <= 0.0f)
				{
					cut = MIN (cut, ((gfloat) j - 1.0f + last / (last - d)) / (gfloat) g->segs);
					break;
				}
				last = d;
			}
		}
		if (cut < 1.0f)
		{
			memcpy (copy, out, g->n_points * sizeof *copy);
			for (j = 0; j < g->n_points; j++)
				out[j] = polyline_at (copy, g->n_points, cut * (gfloat) j / (gfloat) g->segs);
			s->length *= cut;
		}
		if (l->collide)
			for (j = 1; j < g->n_points; j++)
				keep_out (g, &out[j], l->skin_offset, g->reach + l->curl_radius + l->frizz + l->clump_size + l->lock_stray + l->stray);
		out[0] = gv_mad (s->root, s->normal, -l->root_depth);
		for (j = 0; j < g->n_points; j++)
			if (!isfinite (out[j].x) || !isfinite (out[j].y) || !isfinite (out[j].z))
				s->length = 0.0f;
	}
}

/* ==========================================================================
 * Feathers
 * ========================================================================== */

/* How far the skin bends away across the feather: the camber that lets both
 * vanes lie on it. */
static gfloat
fit_camber (Grow          *g,
            const GroomV3 *points,
            const GroomV3 *ups,
            gfloat         length,
            gfloat         own)
{
	guint        mid = g->segs / 2;
	GroomV3      p = gv_mix (points[mid], points[mid + 1], 0.5f);
	GroomV3      up = ups[mid];
	GroomV3      along = gv_unit_or (gv_sub (points[mid + 1], points[mid]), gv_perp (up));
	GroomV3      side = gv_cross (along, up);
	gfloat       x = 0.6f * g->feather->width * length;
	gfloat       z[3];
	gfloat       bend;
	guint        i;

	for (i = 0; i < 3; i++)
	{
		LrgMeshPoint near;
		gfloat       q[3];
		GroomV3      at = gv_mad (p, side, x * ((gfloat) i - 1.0f));

		gv_store (q, at);
		if (!lrg_mesh_surface_closest_point (g->surface, q, length, &near))
			return 0.0f;
		z[i] = gv_dot (gv_sub (gv_load (near.position), at), up);
	}
	bend = -(0.5f * (z[0] + z[2]) - z[1]) * length / (x * x);
	return g->layer->conform * (CLAMP (bend, -1.5f, 4.0f) - 0.65f * own);
}

/* Lays a spine over the skin from @site along @dir. */
static void
lay_spine (Grow             *g,
           const LrgMeshPoint *at,
           GroomV3           dir,
           gfloat            length,
           gfloat            loft,
           GroomV3          *points,
           GroomV3          *ups)
{
	LrgGroomLayer *l = g->layer;
	GroomV3        n = gv_load (at->normal);
	GroomV3        up = n;
	GroomV3        p = gv_load (at->position);
	gfloat         step = length / (gfloat) g->segs;
	gfloat         droop = l->conform * 100.0f * DEG / (gfloat) g->segs;   /* most it can bend down */
	gfloat         rise = 0.5f * atanf (loft);
	guint          j;

	dir = gv_unit_or (gv_add (gv_scale (dir, cosf (rise)), gv_scale (n, sinf (rise))), dir);
	points[0] = p;
	ups[0] = up;
	for (j = 1; j <= g->segs; j++)
	{
		/* low at the root, which the feathers ahead must cover */
		gfloat       h = l->skin_offset + loft * length * powf ((gfloat) j / (gfloat) g->segs, 1.4f);
		GroomV3      ahead = gv_mad (p, dir, step);
		GroomV3      m = up;
		GroomV3      next;
		GroomV3      want;
		LrgMeshPoint near;
		gfloat       q[3];
		gfloat       c;

		gv_store (q, ahead);
		if (lrg_mesh_surface_closest_point (g->surface, q, length * 2.0f, &near))
		{
			gfloat height;
			gfloat turn;

			m = gv_load (near.normal);
			want = gv_unit_or (gv_sub (gv_mad (gv_load (near.position), m, h), p), dir);
			/* the feather bends down only so fast, but is lifted at once */
			c = CLAMP (gv_dot (dir, want), -1.0f, 1.0f);
			turn = acosf (c);
			if (gv_dot (gv_sub (want, dir), up) < 0.0f && turn > droop)
				want = gv_rotate (dir, gv_unit_or (gv_cross (dir, want), gv_perp (dir)), droop);
			next = gv_mad (p, want, step);
			gv_store (q, next);
			if (lrg_mesh_surface_closest_point (g->surface, q, length * 2.0f, &near))
			{
				m = gv_load (near.normal);
				height = near.backface ? -near.distance : gv_dot (gv_sub (next, gv_load (near.position)), m);
				if (height < h)
					next = gv_mad (next, m, h - height);
			}
		}
		else
			next = ahead;
		want = gv_unit_or (gv_sub (next, p), dir);
		up = gv_carry (up, dir, want);
		up = gv_unit_or (gv_reject (gv_mix (up, m, 0.6f), want), up);
		dir = want;
		p = next;
		points[j] = p;
		ups[j] = up;
	}
}

/* Turns the facing around the spine. */
static void
roll_spine (const GroomV3 *points,
            GroomV3       *ups,
            guint          n,
            gfloat         angle)
{
	guint j;

	for (j = 0; j < n; j++)
	{
		GroomV3 t = gv_unit_or (gv_sub (points[MIN (j + 1, n - 1)], points[j > 0 ? j - 1 : 0]), gv_perp (ups[j]));

		ups[j] = gv_rotate (ups[j], t, angle);
	}
}

static GroomV3
feather_direction (Grow              *g,
                   const GroomStrand *s)
{
	LrgMeshPoint at;

	if (gv_dot (s->lay, s->lay) > 0.0f)
		return gv_unit_or (gv_reject (s->lay, s->normal), gv_perp (s->normal));
	lrg_mesh_surface_get_point (g->surface, s->triangle, s->u, s->v, &at);
	return flow_at (g, &at, s->normal);
}

static void
feather_range (guint    first,
               guint    end,
               gpointer data)
{
	Grow          *g = (Grow *) data;
	LrgGroomLayer *l = g->layer;
	guint          i;

	for (i = first; i < end; i++)
	{
		GroomStrand  *s = &g->coat->strands[i];
		GroomV3      *points = g->coat->points + (gsize) i * g->n_points;
		GroomV3      *ups = g->coat->ups + (gsize) i * g->n_points;
		LrgMeshPoint  at;
		GroomV3       dir;
		gfloat        loft = l->loft * (1.0f + 0.15f * groom_rnd2 (s->key, 40));

		lrg_mesh_surface_get_point (g->surface, s->triangle, s->u, s->v, &at);
		dir = gv_rotate (feather_direction (g, s), s->normal, l->comb_random * DEG * groom_rnd2 (s->key, 41));
		lay_spine (g, &at, dir, s->length, loft, points, ups);
		s->camber = fit_camber (g, points, ups, s->length, g->feather->camber);
		roll_spine (points, ups, g->n_points, l->roll_random * DEG * groom_rnd2 (s->key, 42));
		/* pulled back into the skin at a low angle, so the vane stays flat */
		points[0] = gv_mad (gv_mad (points[0], dir, -l->root_depth), s->normal, -0.3f * l->root_depth);
	}
}

/* Is the point under the closed part of a feather, between @from and 0.8 of
 * its length, judged by where it is rooted and points to? */
static gboolean
lies_over (Grow              *g,
           const GroomStrand *s,
           GroomV3            dir,
           GroomV3            point,
           gfloat             from)
{
	GroomV3 d = gv_sub (point, s->root);
	gfloat  y = gv_dot (d, dir) / s->length;
	gfloat  x = gv_dot (d, gv_cross (dir, s->normal)) / s->length;

	return y > from && y < 0.8f && fabsf (x) < 0.55f * g->feather->width;
}

/* What closes the gaps of a coat works on: the feathers so far. */
typedef struct
{
	Grow                 *g;
	const GroomPlacement *place;
	GArray               *strands;   /* GroomStrand */
	GArray               *dirs;      /* GroomV3 */
	GroomGrid            *grid;
	gint                  submesh;
	guint                 most;
} Closer;

static guint
count_over (Closer  *c,
            GroomV3  point,
            GroomV3  normal,
            gfloat   from)
{
	enum { AROUND = 48 };
	guint  near[AROUND];
	gfloat dist[AROUND];
	guint  n = _lrg_groom_grid_nearest (c->grid, point, normal, AROUND, near, dist);
	guint  over = 0;
	guint  i;

	for (i = 0; i < n; i++)
		over += lies_over (c->g, &g_array_index (c->strands, GroomStrand, near[i]),
		                   g_array_index (c->dirs, GroomV3, near[i]), point, from);
	return over;
}

/* Roots a feather ahead of @spot so that it lies over it, when that is
 * inside the region.  With @across it points along @dir even where the field
 * does not.  FALSE when the field there leads elsewhere. */
static gboolean
close_gap (Closer      *c,
           GroomV3      spot,
           GroomV3      dir,
           gfloat       length,
           guint32      key,
           gfloat       from,
           gboolean     across)
{
	Grow        *g = c->g;
	GroomStrand  add;
	GroomSite    site;
	gfloat       q[3];
	gfloat       weight;

	if (c->strands->len >= c->most)
		return TRUE;
	memset (&site, 0, sizeof site);
	memset (&add, 0, sizeof add);
	gv_store (q, gv_mad (spot, dir, -0.5f * length));
	if (!lrg_mesh_surface_closest_point (g->surface, q, length, &site.point))
		return TRUE;
	if (c->submesh >= 0 && lrg_mesh_data_get_triangle_submesh (g->mesh, site.point.triangle) != (guint) c->submesh)
		return TRUE;
	weight = _lrg_groom_layer_value (g->mesh, c->place->layers[0], site.point.triangle, site.point.u, site.point.v) *
	         _lrg_groom_layer_value (g->mesh, c->place->layers[1], site.point.triangle, site.point.u, site.point.v);
	weight *= _lrg_groom_shapes_weight (c->place, gv_load (site.point.position));
	if (weight < 0.5f)
		return TRUE;
	add.key = key;
	add.triangle = site.point.triangle;
	add.u = site.point.u;
	add.v = site.point.v;
	add.root = gv_load (site.point.position);
	add.normal = gv_load (site.point.normal);
	add.length = local_length (g, &site) * (1.0f - g->layer->length_random * groom_rnd (key, 51));
	add.width = 1.0f;
	if (!(add.length > 0.0f))
		return TRUE;
	if (across)
		add.lay = dir;
	dir = feather_direction (g, &add);
	if (!lies_over (g, &add, dir, spot, from))
		return FALSE;
	g_array_append_val (c->strands, add);
	g_array_append_val (c->dirs, dir);
	_lrg_groom_grid_add (c->grid, add.root, add.normal);
	return TRUE;
}

/* Even placement still leaves gaps: roots, with the loose down around them,
 * that no feather lies over, and skin that shows under the tips when seen
 * from behind.  Puts one more feather over each. */
static void
close_gaps (Grow                 *g,
            const GroomPlacement *place)
{
	GroomCoatLayer      *coat = g->coat;
	g_autoptr(GArray)    dirs = g_array_new (FALSE, TRUE, sizeof (GroomV3));
	g_autoptr(GroomGrid) grid = _lrg_groom_grid_new (0.5f * g->layer->length, coat->n_strands * 2);
	g_autoptr(GArray)    spots = NULL;
	GroomPlacement       look = *place;
	Closer               c;
	guint                i;
	guint                k;

	c.g = g;
	c.place = place;
	c.strands = g_array_new (FALSE, TRUE, sizeof (GroomStrand));
	c.dirs = dirs;
	c.grid = grid;
	c.submesh = place->submesh != NULL ? lrg_mesh_data_find_submesh (g->mesh, place->submesh) : -1;
	c.most = MIN (coat->n_strands + coat->n_strands / 2, place->max_count);
	g_array_append_vals (c.strands, coat->strands, coat->n_strands);
	for (i = 0; i < c.strands->len; i++)
	{
		GroomStrand *s = &g_array_index (c.strands, GroomStrand, i);
		GroomV3      dir = feather_direction (g, s);

		g_array_append_val (dirs, dir);
		_lrg_groom_grid_add (grid, s->root, s->normal);
	}

	/* skin first: two feathers over every place */
	look.density *= 4.0;
	look.max_count = MIN (4 * (guint64) coat->n_strands + 64, G_MAXUINT32);
	look.limit = 0;
	look.seed = lrg_hash_mix (g->seed ^ 0x6a9U);
	spots = _lrg_groom_place (g->surface, &look, NULL, NULL);
	for (i = 0; spots != NULL && i < spots->len; i++)
	{
		const GroomSite *s = &g_array_index (spots, GroomSite, i);
		LrgMeshPoint     at = s->point;
		GroomV3          n = gv_load (at.normal);
		GroomV3          spot = gv_load (at.position);

		if (s->weight > 0.0f && count_over (&c, spot, n, 0.15f) < 2)
			close_gap (&c, spot, flow_at (g, &at, n), local_length (g, s), lrg_hash_mix (s->key ^ 0xc105eU), 0.15f,
			           FALSE);
	}

	/* then the roots, those just added too: the list grows while it is
	 * walked */
	for (i = 0; i < c.strands->len; i++)
		for (k = 0; k < 3; k++)
		{
			GroomStrand s = g_array_index (c.strands, GroomStrand, i);
			GroomV3     dir = g_array_index (dirs, GroomV3, i);
			GroomV3     side = gv_cross (dir, s.normal);
			GroomV3     spot;
			guint32     key;

			/* in the middle of its down, and to the left and right */
			spot = gv_mad (s.root, dir, 0.12f * s.length);
			spot = gv_mad (spot, side, ((gfloat) ((k + 1) % 3) - 1.0f) * 0.45f * g->feather->width * s.length);
			if (count_over (&c, spot, s.normal, 0.3f) > 0)
				continue;
			key = lrg_hash_mix (s.key ^ (0xadd5eedU + k));
			/* where the field begins (a crown, the front of a head) no
			 * feather that follows it lies over a root: one that comes from
			 * the other side does, and its own root is under these */
			if (!close_gap (&c, spot, dir, s.length, key, 0.3f, FALSE))
				close_gap (&c, spot, dir, s.length, key, 0.3f, TRUE);
		}
	g_free (coat->strands);
	coat->n_strands = c.strands->len;
	coat->strands = (GroomStrand *) (gpointer) g_array_free (c.strands, FALSE);
}

/* the first @count feathers of @row */
static void
grow_row (Grow          *g,
          LrgFeatherRow *row,
          guint          row_index,
          guint          first,
          guint          count)
{
	LrgGroomLayer *l = g->layer;
	guint          i;
	guint          j;

	for (i = 0; i < count; i++)
	{
		gfloat       q = row->count > 1 ? (gfloat) i / (gfloat) (row->count - 1) : 0.5f;
		guint32      key = lrg_hash_mix (lrg_hash_mix (g->seed ^ (row_index * 7919U + 17U)) ^ (i * 0x9e3779b9U));
		gfloat       spacing = gv_len (gv_sub (gv_load (row->end), gv_load (row->start))) / (gfloat) MAX (row->count - 1, 1);
		GroomStrand *s = &g->coat->strands[first + i];
		GroomV3     *points = g->coat->points + (gsize) (first + i) * g->n_points;
		GroomV3     *ups = g->coat->ups + (gsize) (first + i) * g->n_points;
		GroomV3      p = gv_mix (gv_load (row->start), gv_load (row->end), q);
		GroomV3      up = gv_unit_or (gv_mix (gv_unit_or (gv_load (row->facing_start), gv (0, 1, 0)),
		                                      gv_unit_or (gv_load (row->facing_end), gv (0, 1, 0)), q), gv (0, 1, 0));
		GroomV3      dir = gv_unit_or (gv_mix (gv_unit_or (gv_load (row->direction_start), gv (0, 0, -1)),
		                                       gv_unit_or (gv_load (row->direction_end), gv (0, 0, -1)), q), gv (0, 0, -1));
		gfloat       length = row->length_start + (row->length_end - row->length_start) * q;
		gfloat       roll = row->roll * DEG;
		gfloat       at_floats[3];
		LrgMeshPoint at;

		if (row->curved)
		{
			/* the parabola through start, middle and end */
			GroomV3 lift = gv_sub (gv_load (row->middle), gv_mix (gv_load (row->start), gv_load (row->end), 0.5f));

			p = gv_mad (p, lift, 4.0f * q * (1.0f - q));
		}
		if (row->length_middle > 0.0f)
			length += (row->length_middle - 0.5f * (row->length_start + row->length_end)) * 4.0f * q * (1.0f - q);
		p = gv_mad (p, gv_unit_or (gv_sub (gv_load (row->end), gv_load (row->start)), gv (0, 0, 0)),
		            row->jitter * 0.35f * spacing * groom_rnd2 (key, 1));
		dir = gv_rotate (dir, up, row->jitter * 6.0f * DEG * groom_rnd2 (key, 2));
		length *= 1.0f + row->jitter * 0.3f * groom_rnd2 (key, 3);
		roll += row->jitter * 6.0f * DEG * groom_rnd2 (key, 4);

		/* every row is tied to the skin, so it moves with it */
		gv_store (at_floats, p);
		memset (&at, 0, sizeof at);
		if (!lrg_mesh_surface_closest_point (g->surface, at_floats, G_MAXFLOAT, &at))
			continue;
		if (row->snap)
			p = gv_load (at.position);
		s->triangle = at.triangle;
		s->u = at.u;
		s->v = at.v;
		s->normal = gv_load (at.normal);
		s->length = length;
		s->width = (row->reverse ? -1.0f : 1.0f) * row->width;
		s->key = key;

		if (row->conform)
		{
			/* over the skin, one feather a little above the one before */
			dir = gv_unit_or (gv_reject (dir, s->normal), gv_perp (s->normal));
			lay_spine (g, &at, dir, length, l->loft, points, ups);
			s->camber = fit_camber (g, points, ups, length, g->feather->camber);
			for (j = 0; j < g->n_points; j++)
				points[j] = gv_mad (points[j], ups[j], row->stack * (gfloat) i);
		}
		else
		{
			gfloat  turn = (row->bend * DEG + 2.0f * g->feather->curve) / (gfloat) g->segs;
			GroomV3 side;

			up = gv_unit_or (gv_reject (up, dir), gv_perp (dir));
			side = gv_cross (dir, up);
			p = gv_mad (p, up, row->stack * (gfloat) i);
			for (j = 0; j < g->n_points; j++)
			{
				points[j] = p;
				ups[j] = up;
				/* turning by minus the angle bends the tip against `up` */
				dir = gv_rotate (dir, side, -turn);
				up = gv_rotate (up, side, -turn);
				p = gv_mad (p, dir, length / (gfloat) g->segs);
			}
			dir = gv_unit_or (gv_sub (points[1], points[0]), dir);
		}
		roll_spine (points, ups, g->n_points, roll);
		s->root = points[0];
		points[0] = gv_mad (points[0], dir, -l->root_depth);
	}
}

/* ==========================================================================
 * The layer
 * ========================================================================== */

/* Feathers stand as far apart as they are long: the weight of a place is
 * the inverse square of the length there. */
static gfloat
feather_weight (LrgMeshSurface *surface,
                guint           triangle,
                gfloat          u,
                gfloat          v,
                gpointer        data)
{
	Grow   *g = (Grow *) data;
	gfloat  l = MAX (_lrg_groom_layer_value (g->mesh, g->layer->length_layer, triangle, u, v), 0.12f);

	return 1.0f / (l * l);
}

static void
strand_color (Grow        *g,
              GroomStrand *s)
{
	LrgGroomLayer *l = g->layer;
	gfloat         shade = MAX (1.0f + l->color_random * groom_rnd2 (s->key, 50), 0.0f) * (l->kind == LRG_GROOM_KIND_FEATHERS ? 1.0f : 1.0f + l->color_random * s->lay.y);
	gfloat         skin[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	guint          i;

	if (l->skin_color > 0.0f)
	{
		if (l->color_layer != NULL)
			lrg_mesh_data_interpolate_layer (g->mesh, l->color_layer, s->triangle, s->u, s->v, skin);
		else
			lrg_mesh_data_interpolate (g->mesh, LRG_MESH_ATTRIBUTE_COLOR, s->triangle, s->u, s->v, skin);
	}
	for (i = 0; i < 3; i++)
		s->color[i] = shade * (1.0f + ((isfinite (skin[i]) ? skin[i] : 1.0f) - 1.0f) * l->skin_color);
	/* the middle of the strand has it, root and tip are as much darker and lighter as ever */
	for (i = 0; i < 3 && s->streak != 0; i++)
		s->color[i] = shade * l->streak_color[i] / MAX (0.5f * (l->root_color[i] + l->tip_color[i]), 1e-5f);
}

/* How covered each vertex of the skin is, for tinting it. */
static void
measure_cover (Grow                 *g,
               const GroomPlacement *place)
{
	guint          n = lrg_mesh_data_get_n_vertices (g->mesh);
	guint          n_triangles = lrg_mesh_data_get_n_triangles (g->mesh);
	const guint32 *idx = lrg_mesh_data_get_indices (g->mesh, NULL);
	const gfloat  *pos = lrg_mesh_data_get_positions (g->mesh, NULL);
	gint           submesh = place->submesh != NULL ? lrg_mesh_data_find_submesh (g->mesh, place->submesh) : -1;
	guint          t;
	guint          k;

	g->coat->cover = g_new0 (gfloat, MAX (n, 1));
	g->coat->n_cover = n;
	for (t = 0; t < n_triangles; t++)
	{
		static const gfloat corner[3][2] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f } };

		if (submesh >= 0 && lrg_mesh_data_get_triangle_submesh (g->mesh, t) != (guint) submesh)
			continue;
		for (k = 0; k < 3; k++)
		{
			guint  v = idx[t * 3 + k];
			gfloat c = _lrg_groom_layer_value (g->mesh, place->layers[0], t, corner[k][0], corner[k][1]) *
			           _lrg_groom_layer_value (g->mesh, place->layers[1], t, corner[k][0], corner[k][1]);

			g->coat->cover[v] = MAX (g->coat->cover[v], MIN (c, 1.0f));
		}
	}
	for (k = 0; k < n; k++)
		g->coat->cover[k] *= _lrg_groom_shapes_weight (place, gv_load (pos + k * 3));
}

static gboolean
need_layer (const LrgMeshData  *mesh,
            const gchar        *layer,
            guint               least,
            guint               most,
            GError            **error)
{
	guint n = 0;

	if (layer == NULL || (lrg_mesh_data_get_layer (mesh, layer, &n, NULL) != NULL && n >= least && n <= most))
		return TRUE;
	g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
	             "The mesh has no layer '%s' of %u value%s per vertex", layer, least, least == 1 ? "" : "s");
	return FALSE;
}

static void
grow_clear (Grow *g)
{
	g_clear_pointer (&g->guide_sites, g_array_unref);
	g_clear_pointer (&g->guide_points, g_free);
	g_clear_pointer (&g->guide_lengths, g_free);
	g_clear_pointer (&g->guide_grid, _lrg_groom_grid_free);
	g_clear_pointer (&g->lock_grid, _lrg_groom_grid_free);
	g_clear_pointer (&g->big_grid, _lrg_groom_grid_free);
	g_clear_pointer (&g->big_of, g_free);
	g_clear_pointer (&g->big_off, g_free);
	g_clear_pointer (&g->guide_groups, g_free);
	g_clear_pointer (&g->guide_ties, g_free);
	g_clear_pointer (&g->loose, g_free);
}

static void
alloc_lines (GroomCoatLayer *coat)
{
	gsize n = (gsize) MAX (coat->n_strands, 1) * coat->n_points;

	coat->points = g_new0 (GroomV3, n);
	if (coat->kind == LRG_GROOM_KIND_FEATHERS)
		coat->ups = g_new0 (GroomV3, n);
}

/* removes the strands that ended up without a length */
static void
drop_empty (GroomCoatLayer *coat)
{
	guint i;
	guint n = 0;
	g_autofree guint *now = g_new0 (guint, MAX (coat->n_strands, 1));   /* 1 + the new number */

	for (i = 0; i < coat->n_strands; i++)
	{
		if (!(coat->strands[i].length > 0.0f))
			continue;
		now[i] = n + 1u;
		if (n != i)
		{
			coat->strands[n] = coat->strands[i];
			memcpy (coat->points + (gsize) n * coat->n_points, coat->points + (gsize) i * coat->n_points,
			        coat->n_points * sizeof (GroomV3));
			if (coat->ups != NULL)
				memcpy (coat->ups + (gsize) n * coat->n_points, coat->ups + (gsize) i * coat->n_points,
				        coat->n_points * sizeof (GroomV3));
		}
		n++;
	}
	/* who leads a lock has another number now */
	for (i = 0; i < n && n < coat->n_strands && coat->kind != LRG_GROOM_KIND_FEATHERS; i++)
		if (coat->strands[i].lay.z > 0.0f)
			coat->strands[i].lay.z = (gfloat) now[(guint) coat->strands[i].lay.z - 1u];
	coat->n_strands = n;
}

static void
grow_hair (Grow             *g,
           GroomPlacement    place)
{
	LrgGroomLayer  *l = g->layer;
	GroomCoatLayer *coat = g->coat;
	guint           n = coat->n_strands;
	gdouble         spacing;
	guint           i;

	if (n == 0)
		return;
	if (g_list_model_get_n_items (G_LIST_MODEL (l->guides)) > 0)
		take_guides (g);
	else if (l->children > 0)
	{
		/* an even spread of guides: where hair is thin there are fewer
		 * strands to a guide, not fewer guides */
		place.count = MAX (4, (n + l->children - 1) / l->children);
		place.seed = lrg_hash_mix (g->seed ^ 0x6e1deU);
		g->guide_sites = _lrg_groom_place (g->surface, &place, NULL, NULL);
		if (g->guide_sites != NULL)
		{
			g->n_guides = g->guide_sites->len;
			g->guide_points = g_new0 (GroomV3, (gsize) MAX (g->n_guides, 1) * g->n_points);
			g->guide_lengths = g_new0 (gfloat, MAX (g->n_guides, 1));
			grow_range (g, g->n_guides, 32, grow_guides_range);
		}
	}
	if (g->n_guides > 0)
	{
		spacing = sqrt (coat->area / g->n_guides);
		g->guide_grid = _lrg_groom_grid_new ((gfloat) MAX (spacing, 1e-6) * 1.2f, g->n_guides);
		for (i = 0; i < g->n_guides; i++)
		{
			const GroomSite *s = &g_array_index (g->guide_sites, GroomSite, i);

			_lrg_groom_grid_add (g->guide_grid, gv_load (s->point.position), gv_load (s->point.normal));
		}
	}

	g->loose = g_new0 (GroomV3, (gsize) n * g->n_points);
	grow_range (g, n, 256, grow_children_range);

	/* the first strands are as evenly spread as all of them: they lead the
	 * locks */
	if ((l->clump > 0.0f || l->curl_radius > 0.0f) && l->clump_size > 0.0f)
	{
		g->n_locks = (guint) CLAMP (coat->area / ((gdouble) l->clump_size * l->clump_size), 1.0, (gdouble) n);
		g->lock_grid = _lrg_groom_grid_new (l->clump_size, g->n_locks);
		for (i = 0; i < g->n_locks; i++)
			_lrg_groom_grid_add (g->lock_grid, coat->strands[i].root, coat->strands[i].normal);
	}
	if (l->lock_size > 0.0f)
	{
		g->n_big = (guint) CLAMP (coat->area / ((gdouble) l->lock_size * l->lock_size), 1.0, (gdouble) n);
		g->big_grid = _lrg_groom_grid_new (l->lock_size, g->n_big);
		for (i = 0; i < g->n_big; i++)
			_lrg_groom_grid_add (g->big_grid, coat->strands[i].root, coat->strands[i].normal);
		g->big_of = g_new (guint, n);
		grow_range (g, n, 256, join_big_range);
		stray_big (g);
	}
	grow_range (g, n, 256, style_range);
}

GroomCoatLayer *
_lrg_groom_grow_layer (LrgGroomLayer   *l,
                       guint32          seed,
                       LrgMeshSurface  *surface,
                       GError         **error)
{
	Grow              g;
	GroomPlacement    place;
	g_autoptr(GArray)    sites = NULL;
	g_autoptr(GPtrArray) exclude = _lrg_groom_snapshot (l->exclude);
	g_autoptr(GPtrArray) within = _lrg_groom_snapshot (l->within);
	g_autoptr(GPtrArray) attract = _lrg_groom_snapshot (l->attract);
	g_autoptr(GPtrArray) trims = _lrg_groom_snapshot (l->trims);
	gboolean          feathers = l->kind == LRG_GROOM_KIND_FEATHERS;
	guint             n_rows = feathers ? g_list_model_get_n_items (G_LIST_MODEL (l->rows)) : 0;
	GroomCoatLayer   *coat;
	gdouble           density = 0.0;
	guint             i;

	memset (&g, 0, sizeof g);
	g.layer = l;
	g.surface = surface;
	g.mesh = lrg_mesh_surface_get_mesh (surface);
	g.seed = lrg_hash_mix (seed ^ lrg_hash_mix (l->seed + 0x51edU) ^ _lrg_groom_hash_string (l->name));
	g.segs = MAX (l->segments, feathers ? 2 : 1);
	g.n_points = g.segs + 1;
	g.down = gv_unit_or (gv_load (l->gravity_direction), gv (0.0f, -1.0f, 0.0f));
	if (l->gravity <= 0.0f)
		g.down = gv (0.0f, 0.0f, 0.0f);
	g.reach = 2.5f * l->length / (gfloat) g.segs + l->skin_offset;
	memcpy (g.flow.base, l->comb_direction, sizeof g.flow.base);
	g.flow.layer = l->comb_layer;
	g.flow.attract = attract;
	g.trims = trims;
	g.flow.func = l->field_func;
	g.flow.func_data = l->field_data;
	if (!need_layer (g.mesh, l->length_layer, 1, 1, error) || !need_layer (g.mesh, l->comb_layer, 3, 3, error) ||
	    !need_layer (g.mesh, l->color_layer, 3, 4, error))
		return NULL;
	if (feathers)
		g.feather = l->feather != NULL ? lrg_feather_copy (l->feather) : lrg_feather_new ();

	memset (&place, 0, sizeof place);
	place.density = l->density;
	place.count = l->count;
	place.max_count = l->max_count;
	place.limit = MIN (MAX_POINTS / g.n_points, MAX_STRANDS);
	place.seed = g.seed;
	place.layers[0] = l->density_layer;
	place.layers[1] = l->mask_layer;
	place.submesh = l->submesh;
	place.exclude = exclude;
	place.within = within;
	if (feathers && l->density <= 0.0f)
	{
		gfloat vane = l->length * l->length * g.feather->width * (2.0f - g.feather->asymmetry) * 0.75f;

		place.density = vane > 0.0f ? l->overlap / vane : 0.0f;
		place.weight = feather_weight;
		place.weight_data = &g;
	}

	coat = g_new0 (GroomCoatLayer, 1);
	g.coat = coat;
	coat->name = g_strdup (l->name);
	coat->kind = l->kind;
	coat->n_points = g.n_points;
	coat->feather = g.feather;
	coat->variants = l->variants;
	coat->seed = g.seed;
	coat->sides = l->sides;
	coat->tip_width = l->tip_width;
	coat->root_spread = l->root_spread;
	coat->taper = l->taper;
	memcpy (coat->root_color, l->root_color, sizeof coat->root_color);
	memcpy (coat->tip_color, l->tip_color, sizeof coat->tip_color);
	coat->soften = l->soften;
	coat->body = l->body;
	coat->roughness = l->roughness;
	coat->flex = l->flex;
	coat->hold = l->hold;
	coat->tied = l->tied;
	coat->ties = _lrg_groom_layer_copy_ties (l);
	memcpy (coat->tie_at, l->tie_at, sizeof coat->tie_at);

	if (n_rows > 0)
	{
		/* 10000 feathers a row, but any number of rows */
		guint total = 0;
		guint most = MIN (l->max_count, place.limit);

		for (i = 0; i < n_rows && total < most; i++)
		{
			g_autoptr(LrgFeatherRow) row = (LrgFeatherRow *) g_list_model_get_item (G_LIST_MODEL (l->rows), i);

			total += MIN (row->count, most - total);
		}
		coat->n_strands = total;
	}
	else
	{
		sites = _lrg_groom_place (surface, &place, &density, error);
		if (sites == NULL)
		{
			_lrg_groom_coat_layer_free (coat);
			return NULL;
		}
		coat->n_strands = sites->len;
		measure_cover (&g, &place);
	}
	coat->strands = g_new0 (GroomStrand, MAX (coat->n_strands, 1));
	if (n_rows > 0)
	{
		guint first = 0;

		alloc_lines (coat);

		for (i = 0; i < n_rows && first < coat->n_strands; i++)
		{
			g_autoptr(LrgFeatherRow) row = (LrgFeatherRow *) g_list_model_get_item (G_LIST_MODEL (l->rows), i);
			guint                    count = MIN (row->count, coat->n_strands - first);

			grow_row (&g, row, i, first, count);
			first += count;
		}
	}
	else
	{
		for (i = 0; i < coat->n_strands; i++)
		{
			const GroomSite *site = &g_array_index (sites, GroomSite, i);
			GroomStrand     *s = &coat->strands[i];

			s->triangle = site->point.triangle;
			s->u = site->point.u;
			s->v = site->point.v;
			s->root = gv_load (site->point.position);
			s->normal = gv_load (site->point.normal);
			s->length = local_length (&g, site) * (1.0f - l->length_random * groom_rnd (site->key, 51));
			s->width = feathers ? 1.0f : l->width * (1.0f + 0.25f * groom_rnd2 (site->key, 52));
			s->key = site->key;
			coat->area += 1.0 / MAX (density * site->weight, 1e-12);
		}
		if (feathers && l->count == 0)
			close_gaps (&g, &place);
		alloc_lines (coat);
		if (feathers)
			grow_range (&g, coat->n_strands, 64, feather_range);
		else
			grow_hair (&g, place);
	}
	drop_empty (coat);
	if (!feathers && l->body > 0.0f)
		_lrg_groom_look_at_body (coat, l->body_depth);
	for (i = 0; i < coat->n_strands; i++)
	{
		coat->strands[i].variant = MIN ((guint) (groom_rnd (coat->strands[i].key, 53) * (gfloat) l->variants), l->variants - 1);
		strand_color (&g, &coat->strands[i]);
	}
	grow_clear (&g);
	return coat;
}
