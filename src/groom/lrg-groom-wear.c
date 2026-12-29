/* lrg-groom-wear.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hair under a hat.  Whatever is worn is looked at from the middle of the skull: how far away
 * its inside is in each direction, and its outside.  That is enough for anything that goes
 * round a head, with its holes: a cap has one behind, a crown one above, a helmet its vents.
 *
 * A strand is followed from its root.  Where something lies over it, it is pressed below its
 * inside and goes on along the head as it was combed; where that ends it comes out and falls
 * as it did.  Before and behind an edge it may be only little farther out than at the edge, or
 * it would go through that.  One that begins below the rim goes round and not in.  No piece
 * gets longer.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-groom-coat.h"
#include "lrg-groom-private.h"
#include "lrg-groom-wear-private.h"

#define ROUND  (180u)      /* 2 degrees */
#define HIGH   (90u)
#define SPARE  (0.0016f)   /* m that hair keeps from the inside of what presses it */
#define ON     (0.0006f)   /* and lies above the skin at least */
#define NOTHING (G_MAXFLOAT)
#define EDGE   (20.0f)     /* degrees below an edge within which that still counts */
#define AHEAD  (45.0f)     /* and above it */
#define SLOPE  (3.0f)      /* m farther out for each m farther below it, where hair comes out */
#define INTO   (0.5f)      /* and above it, where hair goes under it */
#define BESIDE (8.0f)      /* degrees from an edge from which on hair can go over it */
#define UP     (3u)        /* cells above an edge that a strand is combed to, to be one of those under it */
#define LIP    (0.006f)    /* m that a tail keeps from what is below the hole it comes out of */
#define ASIDE  (12)        /* cells to each side that may hang over a root: 24 degrees */

struct _GroomWorn
{
	GroomV3  middle;
	gfloat  *in;         /* by direction, HIGH rows of ROUND: m to the inside, NOTHING where there is none */
	gfloat  *out;        /* to the outside, 0 where there is none */
	gfloat  *most;       /* how far out hair may be that comes from under it, NOTHING for as far as it likes */
	gfloat  *beside;     /* to the outside of what is near, 0 where nothing is */
	gfloat  *skin;       /* to the head */
	guint    lowest[ROUND];  /* row of the lowest edge near by, HIGH where there is nothing */
	LrgMeshSurface *head;    /* nullable */
};

static GroomV3
way_of (gfloat round,
        gfloat high)
{
	const gfloat a = ((round + 0.5f) / (gfloat) ROUND * 2.0f - 1.0f) * (gfloat) G_PI, b = ((high + 0.5f) / (gfloat) HIGH - 0.5f) * (gfloat) G_PI;

	return gv (cosf (b) * cosf (a), sinf (b), cosf (b) * sinf (a));
}

typedef struct
{
	const gfloat  *positions;
	const guint32 *indices;
	guint          n;
	GroomV3        middle;
	GroomV3       *cones;     /* the way to the middle of each triangle */
	gfloat        *wide;      /* cosine of how wide it is seen */
	gfloat        *in;        /* nullable */
	gfloat        *out;
} RayJob;

static void
cast_rows (guint    first,
           guint    end,
           gpointer data)
{
	const RayJob *job = (const RayJob *) data;
	guint         i, j, t;

	for (j = first; j < end; j++)
		for (i = 0; i < ROUND; i++)
		{
			const GroomV3 d = way_of ((gfloat) i, (gfloat) j);
			gfloat        near_by = NOTHING, far = 0.0f;

			for (t = 0; t < job->n; t++)
			{
				GroomV3 a, e, f, p, s, q;
				gfloat  det, u, v, r;

				if (gv_dot (d, job->cones[t]) < job->wide[t])
					continue;
				a = gv_sub (gv_load (job->positions + 3 * (gsize) job->indices[3 * t]), job->middle);
				e = gv_sub (gv_sub (gv_load (job->positions + 3 * (gsize) job->indices[3 * t + 1]), job->middle), a);
				f = gv_sub (gv_sub (gv_load (job->positions + 3 * (gsize) job->indices[3 * t + 2]), job->middle), a);
				p = gv_cross (d, f);
				det = gv_dot (e, p);
				if (fabsf (det) < 1e-14f)
					continue;
				s = gv_scale (a, -1.0f);
				u = gv_dot (s, p) / det;
				q = gv_cross (s, e);
				v = gv_dot (d, q) / det;
				r = gv_dot (f, q) / det;
				if (u < -1e-4f || v < -1e-4f || u + v > 1.0001f || r <= 0.0f)
					continue;
				near_by = MIN (near_by, r);
				far = MAX (far, r);
			}
			if (job->in != NULL)
				job->in[j * ROUND + i] = near_by;
			job->out[j * ROUND + i] = far;
		}
}

static void
cast (const LrgMeshData *mesh,
      GroomV3            middle,
      gfloat            *in,
      gfloat            *out)
{
	RayJob             job;
	gsize              n_indices = 0;
	g_autofree GroomV3 *cones = NULL;
	g_autofree gfloat *wide = NULL;
	g_autofree guint32 *pressing = NULL;
	const guint32     *indices;
	guint              t, k;

	job.positions = lrg_mesh_data_get_positions (mesh, NULL);
	indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	pressing = g_new (guint32, MAX (n_indices, 1u));
	job.n = 0;
	for (t = 0; t < MAX (lrg_mesh_data_get_n_submeshes (mesh), 1u); t++)
	{
		guint slot = 0;
		gsize first = 0, many = n_indices;

		(void) lrg_mesh_data_get_submesh (mesh, t, NULL, &slot, &first, &many);
		if (in != NULL && g_strcmp0 (lrg_mesh_data_get_material_slot_name (mesh, slot), LRG_GROOM_STRAP_SLOT) == 0)
			continue;
		memcpy (pressing + 3 * (gsize) job.n, indices + first, many * sizeof *indices);
		job.n += (guint) (many / 3);
	}
	job.indices = pressing;
	job.middle = middle;
	job.in = in;
	job.out = out;
	job.cones = cones = g_new (GroomV3, MAX (job.n, 1u));
	job.wide = wide = g_new (gfloat, MAX (job.n, 1u));
	for (t = 0; t < job.n; t++)
	{
		GroomV3 corner[3], sum = gv (0.0f, 0.0f, 0.0f);

		for (k = 0; k < 3; k++)
		{
			corner[k] = gv_unit_or (gv_sub (gv_load (job.positions + 3 * (gsize) job.indices[3 * t + k]), middle), gv (0.0f, 1.0f, 0.0f));
			sum = gv_add (sum, corner[k]);
		}
		cones[t] = gv_unit_or (sum, corner[0]);
		wide[t] = 1.0f;
		for (k = 0; k < 3; k++)
			wide[t] = MIN (wide[t], gv_dot (cones[t], corner[k]));
		wide[t] -= 1e-5f;
	}
	_lrg_groom_parallel (HIGH, 2, cast_rows, &job);
}

static void
limit_rows (guint    first,
            guint    end,
            gpointer data)
{
	GroomWorn *self = data;
	const gint rows = (gint) ceilf (AHEAD / 180.0f * (gfloat) HIGH);
	guint      i, j;

	for (j = first; j < end; j++)
		for (i = 0; i < ROUND; i++)
		{
			const GroomV3 d = way_of ((gfloat) i, (gfloat) j);
			gfloat        most = self->in[j * ROUND + i], beside = 0.0f;
			gint          b, a;

			for (b = MAX ((gint) j - rows, 0); b <= MIN ((gint) j + rows, (gint) HIGH - 1); b++)
			{
				/* near the poles all of a row is near */
				const gfloat thin = MIN (cosf (((gfloat) j + 0.5f - 0.5f * (gfloat) HIGH) / (gfloat) HIGH * (gfloat) G_PI), cosf (((gfloat) b + 0.5f - 0.5f * (gfloat) HIGH) / (gfloat) HIGH * (gfloat) G_PI));
				const gint   wide = MIN ((gint) ceilf (AHEAD / 360.0f * (gfloat) ROUND / MAX (thin, 0.05f)), (gint) ROUND / 2);

				for (a = -wide; a <= wide; a++)
				{
					const guint  at = (guint) b * ROUND + (guint) (((gint) i + a + (gint) ROUND) % (gint) ROUND);
					const gfloat in = self->in[at];
					gfloat       far;

					if (in == NOTHING || (in >= most && self->out[at] <= beside))
						continue;
					far = acosf (CLAMP (gv_dot (d, way_of ((gfloat) (at % ROUND), (gfloat) b)), -1.0f, 1.0f));
					if (far < (b < (gint) j ? AHEAD : EDGE) / 180.0f * (gfloat) G_PI)
						most = MIN (most, in * (1.0f + (b < (gint) j ? INTO : SLOPE) * far));
					if (far < BESIDE / 180.0f * (gfloat) G_PI)
						beside = MAX (beside, self->out[at]);
				}
			}
			self->most[j * ROUND + i] = most;
			self->beside[j * ROUND + i] = beside;
		}
}

static void
find_limits (GroomWorn *self)
{
	guint i, j;
	gint  a;

	self->most = g_new (gfloat, (gsize) ROUND * HIGH);
	self->beside = g_new (gfloat, (gsize) ROUND * HIGH);
	_lrg_groom_parallel (HIGH, 2, limit_rows, self);
	for (i = 0; i < ROUND; i++)
	{
		self->lowest[i] = HIGH;
		for (a = -ASIDE; a <= ASIDE; a++)
			for (j = 0; j < self->lowest[i]; j++)
				if (self->in[j * ROUND + (guint) (((gint) i + a + (gint) ROUND) % (gint) ROUND)] < NOTHING)
				{
					self->lowest[i] = j;
					break;
				}
	}
}

GroomWorn *
_lrg_groom_worn_new (const LrgMeshData *worn,
                     const LrgMeshData *head,
                     const gfloat      *middle)
{
	GroomWorn        *self = g_new0 (GroomWorn, 1);
	g_autofree gfloat *open = NULL;
	guint             i, j;

	self->middle = gv_load (middle);
	self->in = g_new (gfloat, (gsize) ROUND * HIGH);
	self->out = g_new (gfloat, (gsize) ROUND * HIGH);
	self->skin = g_new (gfloat, (gsize) ROUND * HIGH);
	cast (worn, self->middle, self->in, self->out);
	cast (head, self->middle, NULL, self->skin);
	/* A gap of one or two directions is a seam between triangles or a hole no lock gets
	 * through: vents that are to let hair out are wider. */
	open = (gfloat *) g_memdup2 (self->in, (gsize) ROUND * HIGH * sizeof (gfloat));
	for (j = 1; j + 1 < HIGH; j++)
		for (i = 0; i < ROUND; i++)
		{
			const guint    left = j * ROUND + (i + ROUND - 1) % ROUND, right = j * ROUND + (i + 1) % ROUND, at = j * ROUND + i;
			const gboolean aside = open[left] < NOTHING && open[right] < NOTHING, above = open[at - ROUND] < NOTHING && open[at + ROUND] < NOTHING;

			if (open[at] < NOTHING || (!aside && !above))
				continue;
			self->in[at] = aside ? MIN (open[left], open[right]) : MIN (open[at - ROUND], open[at + ROUND]);
			self->out[at] = aside ? MAX (self->out[left], self->out[right]) : MAX (self->out[at - ROUND], self->out[at + ROUND]);
		}
	find_limits (self);
	self->head = lrg_mesh_surface_new (head, NULL, NULL);
	return self;
}

void
_lrg_groom_worn_free (GroomWorn *self)
{
	if (self == NULL)
		return;
	g_free (self->in);
	g_free (self->out);
	g_free (self->most);
	g_free (self->beside);
	g_free (self->skin);
	g_clear_object (&self->head);
	g_free (self);
}

/* what lies over a place; FALSE where nothing does.  @out_in: the least inside round there,
 * @out_most: how far out hair may be that comes from under it. */
static gboolean
over (const GroomWorn *self,
      GroomV3          p,
      gfloat          *out_in,
      gfloat          *out_most,
      gfloat          *out_skin)
{
	const GroomV3 d = gv_unit_or (gv_sub (p, self->middle), gv (0.0f, 1.0f, 0.0f));
	const gfloat  x = (atan2f (d.z, d.x) / (gfloat) G_PI + 1.0f) * 0.5f * (gfloat) ROUND - 0.5f, y = (asinf (CLAMP (d.y, -1.0f, 1.0f)) / (gfloat) G_PI + 0.5f) * (gfloat) HIGH - 0.5f;
	const gint    i = (gint) floorf (x), j = (gint) floorf (y);
	guint         k;

	*out_in = *out_most = NOTHING;
	*out_skin = 0.0f;
	for (k = 0; k < 4; k++)
	{
		const gfloat tx = x - (gfloat) i, ty = y - (gfloat) j, w = ((k & 1u) != 0 ? tx : 1.0f - tx) * (k > 1 ? ty : 1.0f - ty);
		const guint  at = (guint) CLAMP (j + (gint) (k >> 1), 0, (gint) HIGH - 1) * ROUND + (guint) ((i + (gint) (k & 1u) + (gint) ROUND) % (gint) ROUND);

		*out_in = MIN (*out_in, self->in[at]);
		*out_most = MIN (*out_most, self->most[at]);
		*out_skin += w * self->skin[at];
	}
	/* an edge may be anywhere between two of them */
	return *out_in < NOTHING;
}

gboolean
_lrg_groom_worn_covers (const GroomWorn *self,
                        const gfloat    *point,
                        gfloat          *out_depth)
{
	gfloat in, most, skin;
	const gboolean is = over (self, gv_load (point), &in, &most, &skin);

	if (out_depth != NULL)
		*out_depth = is ? in - gv_len (gv_sub (gv_load (point), self->middle)) : 0.0f;
	return is;
}

/* how far out hair from under it may be at @c, by how it lies among others */
static gfloat
allowed (const GroomWorn *self,
         GroomV3          c,
         gfloat           share,
         gfloat          *out_least)
{
	gfloat in, most, skin;

	(void) over (self, c, &in, &most, &skin);
	*out_least = skin > 0.0f ? skin + ON : 0.0f;
	if (most == NOTHING)
		return NOTHING;
	most = MAX (most - SPARE, 0.0f);
	return in < NOTHING ? MIN (most, *out_least + share * MAX (in - SPARE - *out_least, 0.0f)) : most;
}

/* how far a straight piece is above the inside of what is worn, at worst, and where on its way */
static gfloat
pokes_out (const GroomWorn *self,
           GroomV3          from,
           GroomV3          to,
           gfloat          *out_where)
{
	gfloat worst = 0.0f;
	guint  k;

	*out_where = 1.0f;
	for (k = 1; k <= 8; k++)
	{
		const GroomV3 q = gv_mix (from, to, (gfloat) k / 8.0f);
		const gfloat  r = gv_len (gv_sub (q, self->middle));
		gfloat        in, most, skin;

		if (over (self, q, &in, &most, &skin) && r - (in - 0.85f * SPARE) > worst)
		{
			worst = r - (in - 0.85f * SPARE);
			*out_where = (gfloat) k / 8.0f;
		}
	}
	return worst;
}

/* from @from by @step, no farther out than is allowed there */
static GroomV3
go_under (const GroomWorn *self,
          GroomV3          from,
          GroomV3          step,
          gfloat           share)
{
	const gfloat length = gv_len (step);
	GroomV3      c = gv_add (from, step), way;
	guint        turn;
	gfloat       l;

	for (turn = 0; turn < 4; turn++)
	{
		const GroomV3 off = gv_sub (c, self->middle);
		const gfloat  r = gv_len (off);
		gfloat        least, most = allowed (self, c, share, &least);

		if (r <= most)
			break;
		c = gv_mad (self->middle, off, MAX (most, 0.0f) / MAX (r, 1e-6f));
		way = gv_sub (c, from);
		l = gv_len (way);
		if (l < 0.35f * length)
		{
			/* it stood straight up: it is laid along the head to where it leaned, else down */
			const GroomV3 up = gv_unit_or (gv_sub (from, self->middle), gv (0.0f, 1.0f, 0.0f)), down = gv (0.0f, -1.0f, 0.0f);
			GroomV3       lay = gv_mad (step, up, -gv_dot (step, up));

			lay = gv_add (gv_unit_or (lay, gv (0.0f, 0.0f, 0.0f)), gv_scale (gv_mad (down, up, -gv_dot (down, up)), 0.7f));
			c = gv_mad (from, gv_unit_or (lay, gv_perp (up)), length);
		}
		else if (turn < 3)
			c = gv_mad (from, way, length / l);
	}
	for (turn = 0; turn < 4; turn++)
	{
		gfloat worst, where;

		/* out of the head, which is no ball below the ears */
		if (self->head != NULL)
		{
			const gfloat p[3] = { c.x, c.y, c.z };
			LrgMeshPoint at;

			if (lrg_mesh_surface_closest_point (self->head, p, 0.03f, &at))
			{
				const GroomV3 n = gv_load (at.normal);
				const gfloat  far = gv_dot (gv_sub (c, gv_load (at.position)), n);

				if (far < ON && far > -0.029f)
					c = gv_mad (c, n, ON - far);
			}
		}
		/* a piece is straight, and an edge may be between its ends */
		worst = pokes_out (self, from, c, &where);
		if (!(worst > 0.0f))
			break;
		{
			const GroomV3 up = gv_unit_or (gv_sub (gv_mix (from, c, where), self->middle), gv (0.0f, 1.0f, 0.0f));

			c = gv_mad (c, up, -(worst + 0.0002f) / where);
		}
	}
	/* never longer; a little shorter does not matter */
	way = gv_sub (c, from);
	l = gv_len (way);
	return l > length ? gv_mad (from, way, length / l) : c;
}

/* the farthest outside of what is there, or near by when @near_by */
static gfloat
outside_of (const GroomWorn *self,
            GroomV3          p,
            gboolean         near_by)
{
	const GroomV3 d = gv_unit_or (gv_sub (p, self->middle), gv (0.0f, 1.0f, 0.0f));
	const gfloat  x = (atan2f (d.z, d.x) / (gfloat) G_PI + 1.0f) * 0.5f * (gfloat) ROUND - 0.5f, y = (asinf (CLAMP (d.y, -1.0f, 1.0f)) / (gfloat) G_PI + 0.5f) * (gfloat) HIGH - 0.5f;
	const gint    i = (gint) floorf (x), j = (gint) floorf (y);
	const gfloat *of = near_by ? self->beside : self->out;
	gfloat        far = 0.0f;
	guint         k;

	for (k = 0; k < 4; k++)
		far = MAX (far, of[(guint) CLAMP (j + (gint) (k >> 1), 0, (gint) HIGH - 1) * ROUND + (guint) ((i + (gint) (k & 1u) + (gint) ROUND) % (gint) ROUND)]);
	return far;
}

/* Over what is worn: a tail that came out of a hole hangs over what is below that. */
static GroomV3
go_over (const GroomWorn *self,
         GroomV3          from,
         GroomV3          step)
{
	const gfloat length = gv_len (step);
	GroomV3      c = gv_add (from, step), way;
	guint        turn, k;
	gfloat       l;

	for (turn = 0; turn < 6; turn++)
	{
		gfloat  worst = 0.0f, where = 1.0f;
		GroomV3 up;

		for (k = 1; k <= 8; k++)
		{
			const GroomV3 q = gv_mix (from, c, (gfloat) k / 8.0f);
			const gfloat  out = outside_of (self, q, FALSE), deep = out + SPARE - gv_len (gv_sub (q, self->middle));

			if (out > 0.0f && deep > worst)
			{
				worst = deep;
				where = (gfloat) k / 8.0f;
			}
		}
		if (!(worst > 0.0f))
			break;
		up = gv_unit_or (gv_sub (gv_mix (from, c, where), self->middle), gv (0.0f, 1.0f, 0.0f));
		c = gv_mad (c, up, (worst + 0.0002f) / where);
		way = gv_sub (c, from);
		l = gv_len (way);
		if (l > length)
			c = gv_mad (from, way, length / l);
	}
	way = gv_sub (c, from);
	l = gv_len (way);
	return l > length ? gv_mad (from, way, length / l) : c;
}

/* Whether a strand is one of those that lie under it: it begins above its edge, or is combed
 * to there, as from the nape up to a tie or from the forehead to behind the ears. */
static gboolean
comes_from_under (const GroomWorn *self,
                  const GroomV3   *p,
                  guint            n)
{
	guint j;

	for (j = 0; j < n; j++)
	{
		const GroomV3 d = gv_unit_or (gv_sub (p[j], self->middle), gv (0.0f, 1.0f, 0.0f));
		const guint   round = MIN ((guint) ((atan2f (d.z, d.x) / (gfloat) G_PI + 1.0f) * 0.5f * (gfloat) ROUND), ROUND - 1u);
		const guint   high = MIN ((guint) ((asinf (CLAMP (d.y, -1.0f, 1.0f)) / (gfloat) G_PI + 0.5f) * (gfloat) HIGH), HIGH - 1u);

		if (high >= self->lowest[round] + (j > 0 ? UP : 0u))
			return TRUE;
	}
	return FALSE;
}

typedef struct
{
	const GroomWorn *worn;
	GroomCoatLayer  *layer;
	gboolean         tucks;
} PressJob;

static void
press_range (guint    first,
             guint    end,
             gpointer data)
{
	const PressJob     *job = (const PressJob *) data;
	const GroomWorn    *w = job->worn;
	const guint         n = job->layer->n_points;
	g_autofree GroomV3 *was = g_new (GroomV3, n);
	guint               s, j;

	for (s = first; s < end; s++)
	{
		GroomV3      *p = job->layer->points + (gsize) s * n;
		/* those that lie deeper and those that lie above them stay apart */
		const gfloat  share = 0.1f + 0.9f * (gfloat) ((job->layer->strands[s].key >> 8) & 0xffffu) / 65535.0f;
		gboolean      folded = FALSE;
		gfloat        in, most, skin;

		memcpy (was, p, n * sizeof *p);
		if (comes_from_under (w, was, n))
		{
			gboolean under = FALSE, outside = FALSE;

			for (j = 1; j < n; j++)
			{
				GroomV3 step = gv_sub (was[j], was[j - 1]);

				if (folded)
					step.y = fabsf (step.y);
				p[j] = outside ? go_over (w, p[j - 1], step) : go_under (w, p[j - 1], step, share);
				if (!outside && !job->tucks && !over (w, p[j], &in, &most, &skin))
				{
					const gfloat edge = outside_of (w, p[j], TRUE);

					outside = edge > 0.0f && gv_len (gv_sub (p[j], w->middle)) > edge + SPARE;
				}
				if (!job->tucks)
					continue;
				/* a hood keeps what would come out: it goes back up */
				if (over (w, p[j], &in, &most, &skin))
					under = TRUE;
				else if (under && p[j].y < p[j - 1].y)
				{
					folded = TRUE;
					p[j] = gv_add (p[j - 1], gv (0.0f, 0.25f * gv_len (step), 0.0f));
				}
			}
			continue;
		}
		/* it begins below the rim: round it, and down */
		for (j = 1; j < n; j++)
		{
			GroomV3      step = gv_sub (was[j], was[j - 1]), c = gv_add (p[j - 1], step);
			const gfloat length = gv_len (step);
			guint        turn;

			for (turn = 0; turn < 32 && pokes_out (w, p[j - 1], c, &most) > 0.0f; turn++)
			{
				step.y -= 0.12f * length;
				c = gv_mad (p[j - 1], gv_unit_or (step, gv (0.0f, -1.0f, 0.0f)), length);
			}
			p[j] = c;
		}
	}
}

LrgGroomCoat *
_lrg_groom_coat_press (LrgGroomCoat    *self,
                       const GroomWorn *worn,
                       gboolean         tucks)
{
	LrgGroomCoat *coat = _lrg_groom_coat_copy (self);
	guint         i;

	for (i = 0; i < lrg_groom_coat_get_n_layers (coat); i++)
	{
		PressJob job = { worn, _lrg_groom_coat_peek_layer (coat, i), tucks };

		if (job.layer->kind != LRG_GROOM_KIND_FEATHERS && job.layer->n_strands > 0)
			_lrg_groom_parallel (job.layer->n_strands, 128, press_range, &job);
	}
	return coat;
}

LrgMeshData *
_lrg_groom_worn_to_solid (const GroomWorn *self)
{
	LrgMeshData       *mesh = lrg_mesh_data_new ();
	g_autofree gfloat *out = (gfloat *) g_memdup2 (self->out, (gsize) ROUND * HIGH * sizeof (gfloat));
	guint              i, j;

	/* A brim is thinner than the grid hair looks it up in, and hair that swings up under it would
	 * come out above.  Nothing is there but the crown: it is filled up as wide as the brim. */
	for (i = 0; i < ROUND; i++)
	{
		gfloat wide = 0.0f;

		for (j = 0; j < HIGH; j++)
		{
			const gfloat flat = cosf (((gfloat) j + 0.5f - 0.5f * (gfloat) HIGH) / (gfloat) HIGH * (gfloat) G_PI);

			if (self->in[j * ROUND + i] == NOTHING)
				continue;
			wide = MAX (wide, out[j * ROUND + i] * flat);
			out[j * ROUND + i] = MIN (MAX (out[j * ROUND + i], wide / MAX (flat, 0.1f)), 1.6f * out[j * ROUND + i] + 0.03f);
		}
	}

	/* A hole that hair comes out of is full of it: it is closed for the ends that swing back.
	 * What was combed through it keeps its place.  And the tail that hangs from it keeps a little
	 * more from what is below, whose edge would cut its pieces. */
	for (i = 0; i < ROUND; i++)
	{
		gint     last = -1, lowest = -1;
		gboolean hole = FALSE;

		for (j = 0; j < HIGH; j++)
		{
			guint k;

			if (self->in[j * ROUND + i] == NOTHING)
				continue;
			for (k = (guint) (last + 1); last >= 0 && k < j; k++)
				out[k * ROUND + i] = MAX (out[(guint) last * ROUND + i], out[j * ROUND + i]);
			hole = hole || (last >= 0 && last + 1 < (gint) j);
			lowest = lowest < 0 ? (gint) j : lowest;
			last = (gint) j;
		}
		for (j = 0; hole && lowest > 1 && j < HIGH; j++)
			if (j + 2 >= (guint) lowest && self->in[MAX (j, (guint) lowest) * ROUND + i] < NOTHING)
				out[j * ROUND + i] = self->out[MAX (j, (guint) lowest) * ROUND + i] + LIP;
	}

	/* a point of each direction, the middle where nothing is worn, and the two poles */
	for (j = 0; j < HIGH; j++)
		for (i = 0; i < ROUND; i++)
		{
			const gboolean is = out[j * ROUND + i] > 0.0f;
			const GroomV3  p = gv_mad (self->middle, way_of ((gfloat) i, (gfloat) j), is ? out[j * ROUND + i] : 0.001f);

			lrg_mesh_data_add_vertex (mesh, p.x, p.y, p.z);
		}
	for (j = 0; j + 1 < HIGH; j++)
		for (i = 0; i < ROUND; i++)
		{
			const guint a = j * ROUND + i, b = j * ROUND + (i + 1) % ROUND;

			if (!(out[a] > 0.0f) && !(out[b] > 0.0f) && !(out[a + ROUND] > 0.0f) && !(out[b + ROUND] > 0.0f))
				continue;
			lrg_mesh_data_add_triangle (mesh, a, a + ROUND, b);
			lrg_mesh_data_add_triangle (mesh, b, a + ROUND, b + ROUND);
		}
	for (i = 0; i + 2 < ROUND; i++)
	{
		const guint top = (HIGH - 1) * ROUND;

		if (out[top] > 0.0f)
			lrg_mesh_data_add_triangle (mesh, top, top + i + 2, top + i + 1);
	}
	lrg_mesh_data_remove_unused_vertices (mesh);
	if (lrg_mesh_data_get_n_triangles (mesh) > 0)
		lrg_mesh_data_compute_normals (mesh, 60.0f);
	return mesh;
}

LrgGroomCoat *
lrg_groom_coat_new_under (LrgGroomCoat      *self,
                          const LrgMeshData *worn,
                          const gfloat      *middle,
                          gboolean           tucks)
{
	GroomWorn    *seen;
	LrgGroomCoat *coat;

	g_return_val_if_fail (LRG_IS_GROOM_COAT (self), NULL);
	g_return_val_if_fail (worn != NULL && middle != NULL, NULL);
	seen = _lrg_groom_worn_new (worn, _lrg_groom_coat_peek_skin (self), middle);
	coat = _lrg_groom_coat_press (self, seen, tucks);
	_lrg_groom_worn_free (seen);
	return coat;
}
