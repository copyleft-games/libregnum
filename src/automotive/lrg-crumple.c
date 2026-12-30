/* lrg-crumple.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Point masses joined by beams that spring back up to a force and give from there on.  The
 * inner layer of each zone is part of the stiff cell.  All is worked out in the world while
 * it steps, and kept in the frame of the cell between steps, so that a car that only drives
 * costs nothing.
 *
 * Small steps with the speed first (semi-implicit Euler), at half of what the stiffest
 * node allows.  No libm but sqrt: the result is the same on every machine.
 */

#include "config.h"

#include <gio/gio.h>
#include <math.h>
#include <string.h>

#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-crumple-private.h"

/* A guess: sheet steel folds after it has given by a hundredth, and folds lie on each other
 * at a quarter of the length. */
#define YIELD_STRAIN 0.01
#define DENSE        0.25
#define DENSER       40.0
/* and no layer gets thinner than this part of what it was */
#define PACKED       0.12
/* Of what would stop a node without any swing */
#define DAMPING      0.08
/* A beam that is pulled to this much more than its length tears. */
#define TEARS        0.45
/* The push of a surface against a node, as a part of the stiffness it has in its beams */
#define TOUCH        1.0
#define STATE_VERSION 1u

typedef struct
{
	gdouble first[3];
	gdouble at[3];              /* in the frame of the cell */
	gdouble speed[3];           /* against the cell, in its frame */
	gdouble mass;               /* 0: part of the cell */
	gdouble stiffness;          /* N/m of all its beams together */
	gdouble radius;             /* 0: inside, touches nothing */
	gboolean hangs;             /* nothing holds it any more: it stays where it tore */
	/* while it steps, in the world */
	gdouble p[3];
	gdouble v[3];
	gdouble f[3];
	guint   meets;              /* nodes of others that it touches now */
} Node;

typedef struct
{
	guint   a, b;
	gdouble length;             /* as made */
	gdouble rest;               /* now, without force */
	gdouble stiffness;
	gdouble yield;
	gdouble damping;
	gboolean torn;
} Beam;

typedef struct
{
	LrgCrumpleZone is;
	guint          first;       /* node */
	guint          outer;       /* the first node of its outer layer, and how many */
	guint          n_outer;
	guint          n;
	guint          first_beam;
	guint          n_beams;
	gboolean       awake;       /* in this step; else it is as stiff as the cell */
} Zone;

struct _LrgCrumple
{
	GObject          parent_instance;

	GArray          *nodes;
	GArray          *beams;
	GArray          *zones;
	gdouble          loose;     /* kg in the zones that are awake */
	gdouble          pace;      /* s, the longest small step */
	gboolean         tore;      /* a beam, in this step */
	LrgCrumpleLedger ledger;
};

static void lrg_crumple_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCrumple, lrg_crumple, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_crumple_stateful_init))
G_DEFINE_QUARK (lrg-crumple-error-quark, lrg_crumple_error)

#define NODE(self, i) (&g_array_index ((self)->nodes, Node, (i)))
#define BEAM(self, i) (&g_array_index ((self)->beams, Beam, (i)))
#define ZONE(self, i) (&g_array_index ((self)->zones, Zone, (i)))

static inline gdouble
dot (const gdouble *a,
     const gdouble *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static inline void
cross (const gdouble *a,
       const gdouble *b,
       gdouble       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

/* ==== bodies ==== */

static void
turn_out (const LrgCrumpleBody *body,
          const gdouble        *local,
          gdouble              *out)
{
	guint k;

	for (k = 0; k < 3; k++)
		out[k] = body->axes[k] * local[0] + body->axes[3 + k] * local[1] + body->axes[6 + k] * local[2];
}

static void
turn_in (const LrgCrumpleBody *body,
         const gdouble        *world,
         gdouble              *out)
{
	guint i;

	for (i = 0; i < 3; i++)
		out[i] = dot (body->axes + 3 * i, world);
}

static void
speed_at (const LrgCrumpleBody *body,
          const gdouble        *point,
          gdouble              *out)
{
	const gdouble arm[3] = { point[0] - body->position[0], point[1] - body->position[1], point[2] - body->position[2] };
	guint         k;

	cross (body->spin, arm, out);
	for (k = 0; k < 3; k++)
		out[k] += body->velocity[k];
}

/* A sum of pushes on a body, given to it at the end of a small step. */
typedef struct
{
	gdouble push[3];
	gdouble twist[3];
} Sum;

static void
add_push (Sum                  *sum,
          const LrgCrumpleBody *body,
          const gdouble        *point,
          const gdouble        *force,
          gdouble               by)
{
	const gdouble arm[3] = { point[0] - body->position[0], point[1] - body->position[1], point[2] - body->position[2] };
	gdouble       twist[3];
	guint         k;

	cross (arm, force, twist);
	for (k = 0; k < 3; k++)
	{
		sum->push[k] += by * force[k];
		sum->twist[k] += by * twist[k];
	}
}

/* Moves a stiff body on: its speed by @sum (N, N m), then its place. */
static void
move_body (LrgCrumpleBody *body,
           const Sum      *sum,
           gdouble         seconds)
{
	gdouble       turn[3][3];
	guint         i, k;

	if (body->inv_mass > 0.0)
		for (k = 0; k < 3; k++)
		{
			body->velocity[k] += seconds * body->inv_mass * sum->push[k];
			body->spin[k] += seconds * (body->inv_inertia[k] * sum->twist[0] + body->inv_inertia[3 + k] * sum->twist[1] + body->inv_inertia[6 + k] * sum->twist[2]);
		}
	for (k = 0; k < 3; k++)
		body->position[k] += seconds * body->velocity[k];
	/* second order, then made square again: a crash is short and turns little */
	for (i = 0; i < 3; i++)
	{
		gdouble one[3], two[3];

		cross (body->spin, body->axes + 3 * i, one);
		cross (body->spin, one, two);
		for (k = 0; k < 3; k++)
			turn[i][k] = body->axes[3 * i + k] + seconds * one[k] + 0.5 * seconds * seconds * two[k];
	}
	{
		gdouble length = sqrt (dot (turn[0], turn[0])), lean;

		for (k = 0; k < 3; k++)
			turn[0][k] /= length;
		lean = dot (turn[0], turn[1]);
		for (k = 0; k < 3; k++)
			turn[1][k] -= lean * turn[0][k];
		length = sqrt (dot (turn[1], turn[1]));
		for (k = 0; k < 3; k++)
			turn[1][k] /= length;
		cross (turn[0], turn[1], turn[2]);
	}
	memcpy (body->axes, turn, sizeof turn);
}

/* ==== the frame ==== */

gboolean
lrg_crumple_zone_check (const LrgCrumpleZone  *zone,
                        GError               **error)
{
	const gchar *wrong = NULL;
	guint        i, along = 0;

	g_return_val_if_fail (zone != NULL, FALSE);
	for (i = 0; i < 3; i++)
	{
		if (!isfinite (zone->base[i]) || fabs (zone->base[i]) > 100.0)
			wrong = "its base is within 100 m";
		if (zone->out[i] == 1.0 || zone->out[i] == -1.0)
			along++;
		else if (zone->out[i] != 0.0)
			along += 4;
	}
	if (along != 1)
		wrong = "it stands out along one axis: 1 or -1, and 0 for the others";
	if (!(zone->depth >= 0.02 && zone->depth <= 20.0) || !(zone->across[0] >= 0.02 && zone->across[0] <= 50.0) || !(zone->across[1] >= 0.02 && zone->across[1] <= 50.0))
		wrong = "its sizes are 0.02 m at least, 20 m deep and 50 m across at most";
	if (zone->layers < 1 || zone->layers > 12 || zone->cells[0] < 1 || zone->cells[0] > 12 || zone->cells[1] < 1 || zone->cells[1] > 12)
		wrong = "it has 1 to 12 layers and cells";
	if (!(zone->mass >= 0.1 && zone->mass <= 1e6))
		wrong = "its mass is 0.1 kg to 1000 t";
	if (!(zone->force >= 1.0 && zone->force <= 1e9) || !(zone->force_out >= 1.0 && zone->force_out <= 1e9))
		wrong = "its forces are 1 N to 1 GN";
	if (wrong == NULL)
		return TRUE;
	g_set_error (error, LRG_CRUMPLE_ERROR, LRG_CRUMPLE_ERROR_ZONE, "a zone that crumples: %s", wrong);
	return FALSE;
}

static void
add_beam (LrgCrumple *self,
          guint       a,
          guint       b,
          gdouble     yield)
{
	const Node *one = NODE (self, a), *two = NODE (self, b);
	Beam        beam;
	gdouble     way[3];
	guint       k;

	memset (&beam, 0, sizeof beam);
	for (k = 0; k < 3; k++)
		way[k] = two->first[k] - one->first[k];
	beam.a = a;
	beam.b = b;
	beam.length = beam.rest = sqrt (dot (way, way));
	beam.yield = yield;
	beam.stiffness = yield / (YIELD_STRAIN * beam.length);
	g_array_append_val (self->beams, beam);
}

/* The step that the stiffest node allows, and the damping of each beam. */
static void
find_pace (LrgCrumple *self)
{
	guint i;

	for (i = 0; i < self->nodes->len; i++)
		NODE (self, i)->stiffness = 0.0;
	for (i = 0; i < self->beams->len; i++)
	{
		const Beam *beam = BEAM (self, i);

		NODE (self, beam->a)->stiffness += beam->stiffness;
		NODE (self, beam->b)->stiffness += beam->stiffness;
	}
	self->pace = 0.001;
	for (i = 0; i < self->nodes->len; i++)
	{
		const Node *node = NODE (self, i);

		/* its neighbours may swing against it, and a surface pushes too */
		if (node->mass > 0.0)
			self->pace = MIN (self->pace, sqrt (node->mass / ((2.0 + 2.0 * TOUCH) * node->stiffness)));
	}
	for (i = 0; i < self->beams->len; i++)
	{
		Beam         *beam = BEAM (self, i);
		const gdouble one = NODE (self, beam->a)->mass, two = NODE (self, beam->b)->mass;
		const gdouble mass = one > 0.0 && two > 0.0 ? one * two / (one + two) : one + two;

		beam->damping = 2.0 * DAMPING * sqrt (beam->stiffness * mass);
	}
}

gint
lrg_crumple_add_zone (LrgCrumple            *self,
                      const LrgCrumpleZone  *zone,
                      GError               **error)
{
	Zone  made;
	guint along, u, v, across, i, j, k, per, first = 0;

	g_return_val_if_fail (LRG_IS_CRUMPLE (self), -1);
	g_return_val_if_fail (zone != NULL, -1);

	if (!lrg_crumple_zone_check (zone, error))
		return -1;
	per = (zone->cells[0] + 1) * (zone->cells[1] + 1);
	if (self->nodes->len + per * (zone->layers + 1) > LRG_CRUMPLE_MOST_NODES)
	{
		g_set_error (error, LRG_CRUMPLE_ERROR, LRG_CRUMPLE_ERROR_FULL, "a frame has at most %d nodes, and this zone would make it %u",
		             LRG_CRUMPLE_MOST_NODES, self->nodes->len + per * (zone->layers + 1));
		return -1;
	}
	along = zone->out[0] != 0.0 ? 0 : zone->out[1] != 0.0 ? 1 : 2;
	u = along == 0 ? 1 : 0;
	v = along == 2 ? 1 : 2;
	memset (&made, 0, sizeof made);
	made.is = *zone;
	made.first = first = self->nodes->len;
	made.first_beam = self->beams->len;
	for (i = 0; i <= zone->layers; i++)
		for (j = 0; j <= zone->cells[0]; j++)
			for (k = 0; k <= zone->cells[1]; k++)
			{
				Node node;

				memset (&node, 0, sizeof node);
				memcpy (node.first, zone->base, sizeof node.first);
				node.first[along] += zone->out[along] * zone->depth * i / zone->layers;
				node.first[u] += zone->across[0] * ((gdouble) j / zone->cells[0] - 0.5);
				node.first[v] += zone->across[1] * ((gdouble) k / zone->cells[1] - 0.5);
				memcpy (node.at, node.first, sizeof node.at);
				node.mass = i == 0 ? 0.0 : zone->mass / (per * zone->layers);
				/* what is on its outside touches */
				if (i > 0 && (i == zone->layers || j == 0 || j == zone->cells[0] || k == 0 || k == zone->cells[1]))
					node.radius = 0.02;
				g_array_append_val (self->nodes, node);
			}
	made.n = self->nodes->len - first;
	made.n_outer = per;
	made.outer = self->nodes->len - per;
	/* between two layers: straight beams, and across each face; together they hold @force */
	for (i = 1; i <= zone->layers; i++)
	{
		const gdouble t = zone->layers > 1 ? (gdouble) (i - 1) / (zone->layers - 1) : 0.0;
		const gdouble force = zone->force + (zone->force_out - zone->force) * t;
		const gdouble step = zone->depth / zone->layers;
		const gdouble du = zone->across[0] / zone->cells[0], dv = zone->across[1] / zone->cells[1];
		const gdouble slant = 0.35;
		const gdouble cu = step / sqrt (step * step + du * du), cv = step / sqrt (step * step + dv * dv);
		const gdouble nu = 2.0 * zone->cells[0] * (zone->cells[1] + 1), nv = 2.0 * zone->cells[1] * (zone->cells[0] + 1);
		const gdouble each = force / (per + slant * (nu * cu + nv * cv));
		const guint   row = zone->cells[1] + 1;
		guint         in = first + (i - 1) * per, out = first + i * per;

		for (j = 0; j <= zone->cells[0]; j++)
			for (k = 0; k <= zone->cells[1]; k++)
			{
				const guint n = j * row + k;

				add_beam (self, in + n, out + n, each);
				if (j < zone->cells[0])
				{
					add_beam (self, in + n, out + n + row, slant * each);
					add_beam (self, in + n + row, out + n, slant * each);
				}
				if (k < zone->cells[1])
				{
					add_beam (self, in + n, out + n + 1, slant * each);
					add_beam (self, in + n + 1, out + n, slant * each);
				}
			}
		/* and in the layer itself, so that it stays a plate */
		for (across = 0; across < per; across++)
		{
			j = across / row;
			k = across % row;
			if (j < zone->cells[0])
				add_beam (self, out + across, out + across + row, each);
			if (k < zone->cells[1])
				add_beam (self, out + across, out + across + 1, each);
			if (j < zone->cells[0] && k < zone->cells[1])
			{
				add_beam (self, out + across, out + across + row + 1, slant * each);
				add_beam (self, out + across + 1, out + across + row, slant * each);
			}
		}
	}
	made.n_beams = self->beams->len - made.first_beam;
	g_array_append_val (self->zones, made);
	find_pace (self);
	return (gint) self->zones->len - 1;
}

/* ==== steps ==== */

/* Slower than this, and with nothing close, a zone is stiff. */
#define STILL 0.02

static gdouble
find_loose (LrgCrumple *self,
            const Zone *zone)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = zone->first; i < zone->first + zone->n; i++)
		sum += NODE (self, i)->hangs ? 0.0 : NODE (self, i)->mass;
	return sum;
}

static void
wake_zones (LrgCrumple            *self,
            const LrgCrumpleTouch *touches)
{
	guint z, i;

	self->loose = 0.0;
	for (z = 0; z < self->zones->len; z++)
	{
		Zone *zone = ZONE (self, z);

		zone->awake = FALSE;
		for (i = zone->first; i < zone->first + zone->n && !zone->awake; i++)
			zone->awake = !NODE (self, i)->hangs && (dot (NODE (self, i)->speed, NODE (self, i)->speed) > STILL * STILL || (touches != NULL && touches[i].body >= 0 && NODE (self, i)->radius > 0.0));
		if (zone->awake)
			self->loose += find_loose (self, zone);
	}
}

/* What tore off altogether does not fly about: it hangs on the car, as part of the cell. */
static void
find_hanging (LrgCrumple *self)
{
	g_autofree gboolean *held = g_new0 (gboolean, self->nodes->len + 1);
	gboolean             more = TRUE;
	guint                i;

	for (i = 0; i < self->nodes->len; i++)
		held[i] = NODE (self, i)->mass == 0.0;
	while (more)
	{
		more = FALSE;
		for (i = 0; i < self->beams->len; i++)
		{
			const Beam *beam = BEAM (self, i);

			if (beam->torn || held[beam->a] == held[beam->b])
				continue;
			held[beam->a] = held[beam->b] = TRUE;
			more = TRUE;
		}
	}
	for (i = 0; i < self->nodes->len; i++)
	{
		NODE (self, i)->hangs = !held[i];
		if (!held[i])
			memset (NODE (self, i)->speed, 0, sizeof NODE (self, i)->speed);
	}
	self->tore = FALSE;
}

/* From the frame of the cell into the world, and back. */
static void
take_out (LrgCrumple           *self,
          const LrgCrumpleBody *cell)
{
	guint i, k;

	for (i = 0; i < self->nodes->len; i++)
	{
		Node   *node = NODE (self, i);
		gdouble local[3], own[3], carried[3];

		for (k = 0; k < 3; k++)
			local[k] = node->at[k] - cell->center[k];
		turn_out (cell, local, node->p);
		for (k = 0; k < 3; k++)
			node->p[k] += cell->position[k];
		speed_at (cell, node->p, carried);
		turn_out (cell, node->speed, own);
		for (k = 0; k < 3; k++)
			node->v[k] = carried[k] + own[k];
	}
}

static void
put_back (LrgCrumple           *self,
          const LrgCrumpleBody *cell)
{
	guint z, i, k;

	for (z = 0; z < self->zones->len; z++)
	for (i = ZONE (self, z)->first; ZONE (self, z)->awake && i < ZONE (self, z)->first + ZONE (self, z)->n; i++)
	{
		Node   *node = NODE (self, i);
		gdouble way[3], carried[3];

		if (node->mass == 0.0 || node->hangs)
			continue;
		speed_at (cell, node->p, carried);
		for (k = 0; k < 3; k++)
		{
			way[k] = node->p[k] - cell->position[k];
			carried[k] = node->v[k] - carried[k];
		}
		turn_in (cell, way, node->at);
		turn_in (cell, carried, node->speed);
		for (k = 0; k < 3; k++)
			node->at[k] += cell->center[k];
	}
}

/* The nodes that belong to the cell go with it.  Those of a zone at rest need no place. */
static void
carry (LrgCrumple           *self,
       const LrgCrumpleBody *cell)
{
	guint z, i, k;

	for (z = 0; z < self->zones->len; z++)
	for (i = ZONE (self, z)->first; ZONE (self, z)->awake && i < ZONE (self, z)->first + ZONE (self, z)->n; i++)
	{
		Node   *node = NODE (self, i);
		gdouble local[3];

		if (node->mass > 0.0 && !node->hangs)
			continue;
		for (k = 0; k < 3; k++)
			local[k] = node->at[k] - cell->center[k];
		turn_out (cell, local, node->p);
		for (k = 0; k < 3; k++)
			node->p[k] += cell->position[k];
		speed_at (cell, node->p, node->v);
	}
}

/* What the beams do to the nodes, and give when it is too much. */
static void
pull (LrgCrumple *self,
      gdouble     seconds)
{
	guint z, i, k;

	for (i = 0; i < self->nodes->len; i++)
		memset (NODE (self, i)->f, 0, sizeof NODE (self, i)->f);
	for (z = 0; z < self->zones->len; z++)
	for (i = ZONE (self, z)->first_beam; ZONE (self, z)->awake && i < ZONE (self, z)->first_beam + ZONE (self, z)->n_beams; i++)
	{
		Beam   *beam = BEAM (self, i);
		Node   *a = NODE (self, beam->a), *b = NODE (self, beam->b);
		gdouble way[3], length, force, rate, most, shake;

		if (beam->torn)
			continue;
		for (k = 0; k < 3; k++)
			way[k] = b->p[k] - a->p[k];
		length = sqrt (dot (way, way));
		if (length < 1e-9)
			continue;
		for (k = 0; k < 3; k++)
			way[k] /= length;
		rate = (b->v[0] - a->v[0]) * way[0] + (b->v[1] - a->v[1]) * way[1] + (b->v[2] - a->v[2]) * way[2];
		force = beam->stiffness * (length - beam->rest);
		most = beam->yield;
		/* folds that lie on each other are a block */
		if (force < 0.0 && length < DENSE * beam->length)
			most *= 1.0 + DENSER * (DENSE * beam->length / length - 1.0);
		if (fabs (force) > most)
		{
			const gdouble held = force > 0.0 ? most : -most;
			const gdouble rest = length - held / beam->stiffness;

			self->ledger.bent += fabs (held * (rest - beam->rest));
			beam->rest = rest;
			force = held;
			if (rest > (1.0 + TEARS) * beam->length)
			{
				/* what it still held is lost with a bang */
				self->ledger.bent += 0.5 * held * held / beam->stiffness;
				beam->torn = TRUE;
				self->tore = TRUE;
				continue;
			}
		}
		shake = beam->damping * rate;
		self->ledger.rubbed += shake * rate * seconds;
		force += shake;
		for (k = 0; k < 3; k++)
		{
			a->f[k] += force * way[k];
			b->f[k] -= force * way[k];
		}
	}
}

/* A node at a surface: @depth m in it, @rate m/s along @normal out of it, @slide along it.
 * Gives the force on the node. */
static gdouble
press (LrgCrumple    *self,
       const Node    *node,
       gdouble        depth,
       gdouble        stiffness,
       gdouble        friction,
       const gdouble *normal,
       const gdouble *relative,
       gdouble        seconds,
       gdouble       *force)
{
	const gdouble rate = dot (relative, normal);
	/* by all that its beams hold it with, a surface that is one of many as well */
	const gdouble hold = 2.0 * 0.3 * stiffness * sqrt (node->mass / node->stiffness);
	gdouble       up = stiffness * depth - hold * rate, slide[3], goes, rub;
	guint         k;

	if (up <= 0.0)
		return 0.0;
	for (k = 0; k < 3; k++)
		slide[k] = relative[k] - rate * normal[k];
	goes = sqrt (dot (slide, slide));
	/* friction stops it at most */
	rub = goes > 1e-9 ? MIN (friction * up, 0.5 * node->mass * goes / seconds) / goes : 0.0;
	for (k = 0; k < 3; k++)
		force[k] = up * normal[k] - rub * slide[k];
	self->ledger.rubbed += (rub * goes * goes + (stiffness * depth - up) * rate) * seconds;
	return up;
}

static void
touch (LrgCrumple            *self,
       const LrgCrumpleTouch *touches,
       LrgCrumpleBody *const *others,
       const gdouble         *points,
       Sum                   *sums,
       gdouble                seconds,
       gdouble               *all)
{
	guint i, k;

	for (i = 0; i < self->nodes->len; i++)
	{
		const LrgCrumpleTouch *is = &touches[i];
		Node                  *node = NODE (self, i);
		gdouble                way[3], relative[3], force[3], depth, up;

		if (is->body < 0 || node->radius <= 0.0 || node->mass <= 0.0 || node->hangs)
			continue;
		for (k = 0; k < 3; k++)
			way[k] = node->p[k] - points[3 * i + k];
		depth = node->radius - dot (way, is->normal);
		if (depth <= 0.0)
			continue;
		speed_at (others[is->body], node->p, relative);
		for (k = 0; k < 3; k++)
			relative[k] = node->v[k] - relative[k];
		up = press (self, node, depth, TOUCH * node->stiffness, is->friction, is->normal, relative, seconds, force);
		if (up <= 0.0)
			continue;
		*all += up * seconds;
		for (k = 0; k < 3; k++)
			node->f[k] += force[k];
		add_push (&sums[is->body], others[is->body], node->p, force, -1.0);
	}
}

/* The cell is a wall for its own zones: what is crushed all the way lies against it, one
 * layer on the other. */
static void
hold_off (LrgCrumple           *self,
          const LrgCrumpleBody *cell,
          gdouble               seconds,
          Sum                  *sum)
{
	guint z, i, k;

	for (z = 0; z < self->zones->len; z++)
	{
		const Zone   *zone = ZONE (self, z);
		const gdouble layer = PACKED * zone->is.depth / zone->is.layers;
		gdouble       local[3], base[3], out[3];

		if (!zone->awake)
			continue;
		for (k = 0; k < 3; k++)
			local[k] = zone->is.base[k] - cell->center[k];
		turn_out (cell, local, base);
		turn_out (cell, zone->is.out, out);
		for (k = 0; k < 3; k++)
			base[k] += cell->position[k];
		for (i = zone->first + zone->n_outer; i < zone->first + zone->n; i++)
		{
			Node         *node = NODE (self, i);
			const gdouble way[3] = { node->p[0] - base[0], node->p[1] - base[1], node->p[2] - base[2] };
			const gdouble depth = layer * ((i - zone->first) / zone->n_outer) - dot (way, out);
			gdouble       relative[3], force[3];

			if (depth <= 0.0 || node->hangs)
				continue;
			speed_at (cell, node->p, relative);
			for (k = 0; k < 3; k++)
				relative[k] = node->v[k] - relative[k];
			if (press (self, node, depth, TOUCH * node->stiffness, 0.5, out, relative, seconds, force) <= 0.0)
				continue;
			for (k = 0; k < 3; k++)
				node->f[k] += force[k];
			add_push (sum, cell, node->p, force, -1.0);
		}
	}
}

/* Speeds, then places.  What pulls at the nodes of the cell pulls at the cell. */
static gboolean
invert (const gdouble *m,
        gdouble       *out)
{
	const gdouble a = m[4] * m[8] - m[5] * m[7], b = m[5] * m[6] - m[3] * m[8], c = m[3] * m[7] - m[4] * m[6];
	const gdouble all = m[0] * a + m[1] * b + m[2] * c;

	/* more than nothing in every direction, by its corners */
	if (!(m[0] > 0.0) || !(m[0] * m[4] - m[1] * m[3] > 0.0) || !(all > 0.0))
		return FALSE;
	out[0] = a / all;
	out[1] = (m[2] * m[7] - m[1] * m[8]) / all;
	out[2] = (m[1] * m[5] - m[2] * m[4]) / all;
	out[3] = b / all;
	out[4] = (m[0] * m[8] - m[2] * m[6]) / all;
	out[5] = (m[2] * m[3] - m[0] * m[5]) / all;
	out[6] = c / all;
	out[7] = (m[1] * m[6] - m[0] * m[7]) / all;
	out[8] = (m[0] * m[4] - m[1] * m[3]) / all;
	return TRUE;
}

/* What is left of a body while its zones move on their own: lighter, with another middle.
 * By where the nodes were made, so that lay_back() has the same numbers. */
static void
lift_out (LrgCrumple           *self,
          const LrgCrumpleBody *whole,
          LrgCrumpleBody       *rest)
{
	gdouble middle[3] = { 0.0, 0.0, 0.0 }, arm[3], heavy[9], turned[9], left, share, far2, carried[3];
	guint   z, i, k, m;

	*rest = *whole;
	if (!(whole->inv_mass > 0.0) || !(self->loose > 0.0))
		return;
	left = 1.0 / whole->inv_mass - self->loose;
	share = left * whole->inv_mass;
	if (share < 0.1 || !invert (whole->inv_inertia, heavy))
		/* its zones weigh more than all of it, or it cannot turn: only lighter */
		share = MAX (share, 0.1);
	else
	{
		for (z = 0; z < self->zones->len; z++)
		for (i = ZONE (self, z)->first; ZONE (self, z)->awake && i < ZONE (self, z)->first + ZONE (self, z)->n; i++)
		{
			const Node *node = NODE (self, i);
			gdouble     local[3];

			if (node->hangs)
				continue;
			for (k = 0; k < 3; k++)
				local[k] = node->first[k] - whole->center[k];
			turn_out (whole, local, arm);
			far2 = dot (arm, arm);
			for (k = 0; k < 3; k++)
			{
				middle[k] -= node->mass * local[k] / left;
				for (m = 0; m < 3; m++)
					heavy[3 * k + m] -= node->mass * ((k == m ? far2 : 0.0) - arm[k] * arm[m]);
			}
		}
		turn_out (whole, middle, arm);
		far2 = dot (arm, arm);
		for (k = 0; k < 3; k++)
			for (m = 0; m < 3; m++)
				heavy[3 * k + m] -= left * ((k == m ? far2 : 0.0) - arm[k] * arm[m]);
		/* less than a tenth of what it had around some axis: its numbers do not fit its zones */
		if (invert (heavy, turned) && turned[0] < 10.0 * whole->inv_inertia[0] && turned[4] < 10.0 * whole->inv_inertia[4] && turned[8] < 10.0 * whole->inv_inertia[8])
		{
			for (k = 0; k < 3; k++)
			{
				rest->center[k] += middle[k];
				rest->position[k] += arm[k];
			}
			speed_at (whole, rest->position, carried);
			memcpy (rest->velocity, carried, sizeof carried);
			rest->inv_mass = 1.0 / left;
			memcpy (rest->inv_inertia, turned, sizeof turned);
			return;
		}
	}
	rest->inv_mass /= share;
	for (k = 0; k < 9; k++)
		rest->inv_inertia[k] /= share;
}

/* The whole goes as what was left of it. */
static void
lay_back (const LrgCrumpleBody *rest,
          LrgCrumpleBody       *whole)
{
	gdouble local[3], arm[3], carried[3];
	guint   k;

	memcpy (whole->axes, rest->axes, sizeof whole->axes);
	memcpy (whole->spin, rest->spin, sizeof whole->spin);
	for (k = 0; k < 3; k++)
		local[k] = whole->center[k] - rest->center[k];
	turn_out (rest, local, arm);
	for (k = 0; k < 3; k++)
		whole->position[k] = rest->position[k] + arm[k];
	speed_at (rest, whole->position, carried);
	memcpy (whole->velocity, carried, sizeof carried);
}

static void
move_on (LrgCrumple     *self,
         LrgCrumpleBody *cell,
         const Sum      *pushed,
         gdouble         seconds)
{
	Sum   sum;
	guint z, i, k;

	sum = *pushed;
	hold_off (self, cell, seconds, &sum);
	for (z = 0; z < self->zones->len; z++)
	{
		const Zone *zone = ZONE (self, z);

		if (!zone->awake)
			continue;
		for (i = zone->first; i < zone->first + zone->n; i++)
		{
			Node *node = NODE (self, i);

			if (node->mass == 0.0 || node->hangs)
				add_push (&sum, cell, node->p, node->f, 1.0);
			else
				for (k = 0; k < 3; k++)
				{
					node->v[k] += seconds * node->f[k] / node->mass;
					node->p[k] += seconds * node->v[k];
				}
		}
	}
	move_body (cell, &sum, seconds);
	carry (self, cell);
}

static guint
count_steps (gdouble pace,
             gdouble seconds)
{
	return (guint) CLAMP (ceil (seconds / pace), 1.0, 4096.0);
}

/* Those that may meet within the step: a node of each.  Around every node lies a piece of the
 * skin of its car, as wide as the cells and thin: a disc, by @facing. */
typedef struct
{
	guint   one, two;
	gdouble facing[3];          /* from the second to the first, in the world */
	gdouble thin;               /* m that they keep apart that way */
} Meeting;

/* How near they are, 1 where they begin to touch; and the way out, and m to it. */
static gdouble
find_overlap (const Meeting *is,
              const Node    *one,
              const Node    *two,
              gdouble        reach,
              gdouble       *normal,
              gdouble       *depth)
{
	const gdouble way[3] = { one->p[0] - two->p[0], one->p[1] - two->p[1], one->p[2] - two->p[2] };
	const gdouble ahead = dot (way, is->facing), far2 = dot (way, way);
	const gdouble near2 = ahead * ahead / (is->thin * is->thin) + MAX (far2 - ahead * ahead, 0.0) / (reach * reach);
	gdouble       steep, within;
	guint         k;

	if (near2 >= 1.0 || near2 < 1e-12)
		return 1.0;
	within = sqrt (near2);
	for (k = 0; k < 3; k++)
		normal[k] = is->facing[k] * ahead / (is->thin * is->thin) + (way[k] - ahead * is->facing[k]) / (reach * reach);
	steep = sqrt (dot (normal, normal));
	for (k = 0; k < 3; k++)
		normal[k] /= steep;
	*depth = (1.0 - within) * within / steep;
	return within;
}

/* Where the zone of a node looks, in the world. */
static void
find_facing (LrgCrumple           *self,
             const LrgCrumpleBody *cell,
             guint                 node,
             gdouble              *out)
{
	guint z;

	for (z = 0; z + 1 < self->zones->len && node >= ZONE (self, z)->first + ZONE (self, z)->n; z++)
		;
	turn_out (cell, ZONE (self, z)->is.out, out);
}

static void
wake_zone_of (LrgCrumple *self,
              guint       node)
{
	guint z;

	for (z = 0; z < self->zones->len; z++)
	{
		Zone *zone = ZONE (self, z);

		if (node < zone->first || node >= zone->first + zone->n || zone->awake)
			continue;
		zone->awake = TRUE;
		self->loose += find_loose (self, zone);
	}
}

static GArray *
find_meetings (LrgCrumple           *a,
               const LrgCrumpleBody *cell_a,
               LrgCrumple           *b,
               const LrgCrumpleBody *cell_b,
               gdouble               reach,
               gdouble               seconds)
{
	GArray *found = g_array_new (FALSE, FALSE, sizeof (Meeting));
	guint   i, j, k;

	for (i = 0; i < a->nodes->len; i++)
	{
		const Node *one = NODE (a, i);

		if (one->radius <= 0.0 || one->mass <= 0.0 || one->hangs)
			continue;
		for (j = 0; j < b->nodes->len; j++)
		{
			const Node   *two = NODE (b, j);
			Meeting       is;
			gdouble       way[3], relative[3], facing[2][3], within, size;

			if (two->radius <= 0.0 || two->mass <= 0.0 || two->hangs)
				continue;
			for (k = 0; k < 3; k++)
			{
				way[k] = one->p[k] - two->p[k];
				relative[k] = one->v[k] - two->v[k];
			}
			/* they may gain some speed on the way */
			within = reach + 1.5 * seconds * sqrt (dot (relative, relative)) + 0.05;
			if (dot (way, way) > within * within)
				continue;
			memset (&is, 0, sizeof is);
			is.one = i;
			is.two = j;
			find_facing (a, cell_a, i, facing[0]);
			find_facing (b, cell_b, j, facing[1]);
			for (k = 0; k < 3; k++)
				is.facing[k] = facing[1][k] - facing[0][k];
			size = sqrt (dot (is.facing, is.facing));
			/* those that look the same way, or nearly, are balls to each other */
			is.thin = size > 1.0 ? MIN (one->radius + two->radius, reach) : reach;
			for (k = 0; k < 3; k++)
				is.facing[k] = size > 1.0 ? is.facing[k] / size : k == 0 ? 1.0 : 0.0;
			g_array_append_val (found, is);
			wake_zone_of (a, i);
			wake_zone_of (b, j);
		}
	}
	return found;
}

/* They keep apart by the half of the width of their cells.  One that touches many shares its
 * push out among them: each with all of it would be stiffer than the small steps allow. */
static void
touch_pair (LrgCrumple   *a,
            LrgCrumple   *b,
            const GArray *meetings,
            gdouble       reach,
            gdouble       seconds,
            gdouble      *all)
{
	guint i, k;

	for (i = 0; i < meetings->len; i++)
	{
		const Meeting *is = &g_array_index (meetings, Meeting, i);

		NODE (a, is->one)->meets = NODE (b, is->two)->meets = 0;
	}
	for (i = 0; i < meetings->len; i++)
	{
		const Meeting *is = &g_array_index (meetings, Meeting, i);
		Node          *one = NODE (a, is->one), *two = NODE (b, is->two);
		gdouble        way[3], depth;

		if (find_overlap (is, one, two, reach, way, &depth) < 1.0)
		{
			one->meets++;
			two->meets++;
		}
	}
	for (i = 0; i < meetings->len; i++)
	{
		const Meeting *is = &g_array_index (meetings, Meeting, i);
		Node          *one = NODE (a, is->one), *two = NODE (b, is->two);
		gdouble        way[3], depth, relative[3], force[3], up;

		if (find_overlap (is, one, two, reach, way, &depth) >= 1.0)
			continue;
		for (k = 0; k < 3; k++)
			relative[k] = one->v[k] - two->v[k];
		up = press (a, one, depth, TOUCH * MIN (one->stiffness / one->meets, two->stiffness / two->meets), 0.3, way, relative, seconds, force);
		if (up <= 0.0)
			continue;
		*all += up * seconds;
		for (k = 0; k < 3; k++)
		{
			one->f[k] += force[k];
			two->f[k] -= force[k];
		}
	}
}

/* Half of the widest cell, so that no node slips between those of the other. */
static gdouble
find_reach (LrgCrumple *self)
{
	gdouble most = 0.05;
	guint   i, k;

	for (i = 0; i < self->zones->len; i++)
		for (k = 0; k < 2; k++)
			most = MAX (most, 0.5 * ZONE (self, i)->is.across[k] / ZONE (self, i)->is.cells[k]);
	return most;
}

/* Two that may meet in this step. */
typedef struct
{
	guint   a, b;               /* of the parties */
	GArray *meetings;
	gdouble reach;
} Couple;

void
_lrg_crumple_step_all (const CrumpleParty *parties,
                       guint               n_parties,
                       LrgCrumpleBody     *others,
                       guint               n_others,
                       gdouble             seconds)
{
	/* the other bodies, then the cells */
	const guint          n_bodies = n_others + n_parties;
	g_autofree Sum      *sums = g_new (Sum, n_bodies + 1);
	g_autofree LrgCrumpleBody *cells = g_new (LrgCrumpleBody, MAX (n_parties, 1u));
	g_autofree LrgCrumpleBody **bodies = g_new (LrgCrumpleBody *, n_bodies + 1);
	g_autofree gdouble **points = g_new0 (gdouble *, MAX (n_parties, 1u));
	g_autofree gdouble  *all = g_new0 (gdouble, MAX (n_parties, 1u));
	g_autoptr(GArray)    couples = g_array_new (FALSE, FALSE, sizeof (Couple));
	gdouble              pace = seconds, each;
	guint                n, step, i, j, k, m;

	for (i = 0; i < n_bodies; i++)
		bodies[i] = i < n_others ? &others[i] : &cells[i - n_others];
	for (i = 0; i < n_parties; i++)
	{
		LrgCrumple *self = parties[i].frame;

		wake_zones (self, parties[i].touches);
		take_out (self, parties[i].cell);
		if (parties[i].touches == NULL)
			continue;
		points[i] = g_new (gdouble, 3 * self->nodes->len + 1);
		for (m = 0; m < self->nodes->len; m++)
			memcpy (points[i] + 3 * m, parties[i].touches[m].point, 3 * sizeof (gdouble));
	}
	for (i = 0; i < n_parties; i++)
		for (j = i + 1; j < n_parties; j++)
		{
			Couple is = { i, j, NULL, 0.0 };

			is.reach = MAX (find_reach (parties[i].frame), find_reach (parties[j].frame));
			is.meetings = find_meetings (parties[i].frame, parties[i].cell, parties[j].frame, parties[j].cell, is.reach, seconds);
			g_array_append_val (couples, is);
		}
	for (i = 0; i < n_parties; i++)
		if (parties[i].frame->loose > 0.0)
			pace = MIN (pace, parties[i].frame->pace);
	/* now it is known who moves; the nodes are where they are in any case */
	for (i = 0; i < n_parties; i++)
		lift_out (parties[i].frame, parties[i].cell, &cells[i]);
	n = count_steps (pace, seconds);
	each = seconds / n;

	for (step = 0; step < n; step++)
	{
		memset (sums, 0, n_bodies * sizeof (Sum));
		for (i = 0; i < n_parties; i++)
		{
			pull (parties[i].frame, each);
			if (parties[i].touches != NULL)
				touch (parties[i].frame, parties[i].touches, bodies, points[i], sums, each, &all[i]);
		}
		for (i = 0; i < couples->len; i++)
		{
			const Couple *is = &g_array_index (couples, Couple, i);
			gdouble       both = 0.0;

			touch_pair (parties[is->a].frame, parties[is->b].frame, is->meetings, is->reach, each, &both);
			all[is->a] += both;
			all[is->b] += both;
		}
		for (i = 0; i < n_parties; i++)
			move_on (parties[i].frame, &cells[i], &sums[n_others + i], each);
		/* the surfaces go along with their bodies; they turn too little to matter */
		for (i = 0; i < n_parties; i++)
			for (m = 0; points[i] != NULL && m < parties[i].frame->nodes->len; m++)
				if (parties[i].touches[m].body >= 0)
				{
					gdouble goes[3];

					speed_at (bodies[parties[i].touches[m].body], points[i] + 3 * m, goes);
					for (k = 0; k < 3; k++)
						points[i][3 * m + k] += each * goes[k];
				}
		for (i = 0; i < n_others; i++)
			move_body (&others[i], &sums[i], each);
	}
	for (i = 0; i < n_parties; i++)
	{
		put_back (parties[i].frame, &cells[i]);
		lay_back (&cells[i], parties[i].cell);
		if (parties[i].frame->tore)
			find_hanging (parties[i].frame);
		parties[i].frame->ledger.force = all[i] / seconds;
		g_free (points[i]);
	}
	for (i = 0; i < couples->len; i++)
		g_array_unref (g_array_index (couples, Couple, i).meetings);
}

void
lrg_crumple_step (LrgCrumple            *self,
                  LrgCrumpleBody        *cell,
                  const LrgCrumpleTouch *touches,
                  LrgCrumpleBody        *others,
                  guint                  n_others,
                  gdouble                seconds)
{
	CrumpleParty party = { self, cell, touches };
	guint        i;

	g_return_if_fail (LRG_IS_CRUMPLE (self));
	g_return_if_fail (cell != NULL);
	g_return_if_fail (others != NULL || n_others == 0);
	g_return_if_fail (seconds > 0.0 && seconds <= 0.1);
	for (i = 0; touches != NULL && i < self->nodes->len; i++)
		g_return_if_fail (touches[i].body < (gint) n_others);
	_lrg_crumple_step_all (&party, 1, others, n_others, seconds);
}

void
lrg_crumple_step_pair (LrgCrumple     *a,
                       LrgCrumpleBody *cell_a,
                       LrgCrumple     *b,
                       LrgCrumpleBody *cell_b,
                       gdouble         seconds)
{
	const CrumpleParty parties[2] = { { a, cell_a, NULL }, { b, cell_b, NULL } };

	g_return_if_fail (LRG_IS_CRUMPLE (a) && LRG_IS_CRUMPLE (b) && a != b);
	g_return_if_fail (cell_a != NULL && cell_b != NULL && cell_a != cell_b);
	g_return_if_fail (seconds > 0.0 && seconds <= 0.1);
	_lrg_crumple_step_all (parties, 2, NULL, 0, seconds);
}

void
_lrg_crumple_put_node (LrgCrumple    *self,
                       guint          node,
                       const gdouble *moved)
{
	guint k;

	if (node >= self->nodes->len || !(NODE (self, node)->mass > 0.0))
		return;
	for (k = 0; k < 3; k++)
		NODE (self, node)->at[k] = NODE (self, node)->first[k] + moved[k];
	memset (NODE (self, node)->speed, 0, sizeof NODE (self, node)->speed);
}

void
lrg_crumple_rest (LrgCrumple *self)
{
	guint i;

	g_return_if_fail (LRG_IS_CRUMPLE (self));
	for (i = 0; i < self->nodes->len; i++)
		memset (NODE (self, i)->speed, 0, sizeof NODE (self, i)->speed);
	self->ledger.force = 0.0;
}

void
lrg_crumple_reset (LrgCrumple *self)
{
	guint i;

	g_return_if_fail (LRG_IS_CRUMPLE (self));
	lrg_crumple_rest (self);
	for (i = 0; i < self->nodes->len; i++)
	{
		memcpy (NODE (self, i)->at, NODE (self, i)->first, sizeof NODE (self, i)->at);
		NODE (self, i)->hangs = FALSE;
	}
	for (i = 0; i < self->beams->len; i++)
	{
		BEAM (self, i)->rest = BEAM (self, i)->length;
		BEAM (self, i)->torn = FALSE;
	}
	memset (&self->ledger, 0, sizeof self->ledger);
}

/* ==== what it tells ==== */

void
_lrg_crumple_get_range (LrgCrumple *self,
                        guint       zone,
                        guint      *first,
                        guint      *count)
{
	*first = ZONE (self, zone)->first;
	*count = ZONE (self, zone)->n;
}

gboolean
_lrg_crumple_get_facing (LrgCrumple *self,
                         guint       node,
                         gdouble    *out,
                         gdouble    *side)
{
	const LrgCrumpleZone *is;
	guint                 z, k, along;

	if (NODE (self, node)->radius <= 0.0 || NODE (self, node)->hangs)
		return FALSE;
	for (z = 0; z < self->zones->len && node >= ZONE (self, z)->first + ZONE (self, z)->n; z++)
		;
	is = &ZONE (self, z)->is;
	along = is->out[0] != 0.0 ? 0 : is->out[1] != 0.0 ? 1 : 2;
	memcpy (out, is->out, 3 * sizeof (gdouble));
	memset (side, 0, 3 * sizeof (gdouble));
	/* an edge takes the second of them, which for a front is left or right */
	for (k = 0; k < 2; k++)
	{
		const guint   axis = k == 0 ? (along == 0 ? 1 : 0) : (along == 2 ? 1 : 2);
		const gdouble off = NODE (self, node)->first[axis] - is->base[axis];

		if (fabs (fabs (off) - 0.5 * is->across[k]) > 1e-6)
			continue;
		memset (side, 0, 3 * sizeof (gdouble));
		side[axis] = off > 0.0 ? 1.0 : -1.0;
	}
	return TRUE;
}

guint
lrg_crumple_get_n_zones (LrgCrumple *self)
{
	g_return_val_if_fail (LRG_IS_CRUMPLE (self), 0);
	return self->zones->len;
}

guint
lrg_crumple_get_n_nodes (LrgCrumple *self)
{
	g_return_val_if_fail (LRG_IS_CRUMPLE (self), 0);
	return self->nodes->len;
}

gboolean
lrg_crumple_get_node (LrgCrumple *self,
                      guint       node,
                      gdouble    *at,
                      gdouble    *first,
                      gdouble    *radius)
{
	g_return_val_if_fail (LRG_IS_CRUMPLE (self), FALSE);
	if (node >= self->nodes->len)
		return FALSE;
	if (at != NULL)
		memcpy (at, NODE (self, node)->at, 3 * sizeof (gdouble));
	if (first != NULL)
		memcpy (first, NODE (self, node)->first, 3 * sizeof (gdouble));
	if (radius != NULL)
		*radius = NODE (self, node)->hangs ? 0.0 : NODE (self, node)->radius;
	return TRUE;
}

gdouble
lrg_crumple_get_speed (LrgCrumple *self)
{
	gdouble most = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_CRUMPLE (self), 0.0);
	for (i = 0; i < self->nodes->len; i++)
		most = MAX (most, dot (NODE (self, i)->speed, NODE (self, i)->speed));
	return sqrt (most);
}

gdouble
lrg_crumple_get_crush (LrgCrumple *self,
                       guint       zone)
{
	const Zone *is;
	gdouble     sum = 0.0;
	guint       i, k;

	g_return_val_if_fail (LRG_IS_CRUMPLE (self), 0.0);
	g_return_val_if_fail (zone < self->zones->len, 0.0);
	is = ZONE (self, zone);
	for (i = is->outer; i < is->outer + is->n_outer; i++)
		for (k = 0; k < 3; k++)
			sum += (NODE (self, i)->first[k] - NODE (self, i)->at[k]) * is->is.out[k];
	return sum / is->n_outer;
}

void
lrg_crumple_get_ledger (LrgCrumple       *self,
                        LrgCrumpleLedger *out)
{
	g_return_if_fail (LRG_IS_CRUMPLE (self));
	g_return_if_fail (out != NULL);
	*out = self->ledger;
}

/* Between the eight nodes of the cell of the lattice that it is in, or the nearest one.  A
 * point behind the base of all zones is in the stiff cell. */
void
lrg_crumple_follow (LrgCrumple    *self,
                    const gdouble *point,
                    gdouble       *out)
{
	const Zone *best = NULL;
	gdouble     nearest = 0.0, t[3] = { 0.0, 0.0, 0.0 };
	guint       z, i, c, k;

	g_return_if_fail (LRG_IS_CRUMPLE (self));
	g_return_if_fail (point != NULL && out != NULL);

	memset (out, 0, 3 * sizeof (gdouble));
	for (z = 0; z < self->zones->len; z++)
	{
		const Zone   *zone = ZONE (self, z);
		const guint   along = zone->is.out[0] != 0.0 ? 0 : zone->is.out[1] != 0.0 ? 1 : 2;
		const guint   u = along == 0 ? 1 : 0, v = along == 2 ? 1 : 2;
		const gdouble in[3] = {
			(point[along] - zone->is.base[along]) * zone->is.out[along] / zone->is.depth,
			(point[u] - zone->is.base[u]) / zone->is.across[0] + 0.5,
			(point[v] - zone->is.base[v]) / zone->is.across[1] + 0.5
		};
		gdouble       off = 0.0;

		if (in[0] <= 0.0)
			continue;
		for (i = 0; i < 3; i++)
		{
			const gdouble over = MAX (in[i] - 1.0, 0.0) + MAX (-in[i], 0.0);

			off += over * over;
		}
		if (best == NULL || off < nearest)
		{
			best = zone;
			nearest = off;
			for (i = 0; i < 3; i++)
				t[i] = CLAMP (in[i], 0.0, 1.0);
		}
	}
	if (best == NULL)
		return;
	{
		const guint count[3] = { best->is.layers, best->is.cells[0], best->is.cells[1] };
		guint       cell[3];

		for (i = 0; i < 3; i++)
		{
			t[i] *= count[i];
			cell[i] = MIN ((guint) t[i], count[i] - 1);
			t[i] -= cell[i];
		}
		for (c = 0; c < 8; c++)
		{
			const guint   at[3] = { cell[0] + (c & 1), cell[1] + ((c >> 1) & 1), cell[2] + (c >> 2) };
			const gdouble by = ((c & 1) ? t[0] : 1.0 - t[0]) * ((c & 2) ? t[1] : 1.0 - t[1]) * ((c & 4) ? t[2] : 1.0 - t[2]);
			const Node   *node = NODE (self, best->first + (at[0] * (count[1] + 1) + at[1]) * (count[2] + 1) + at[2]);

			for (k = 0; k < 3; k++)
				out[k] += by * (node->at[k] - node->first[k]);
		}
	}
}

/* ==== state ==== */

static const gchar *
lrg_crumple_get_state_id (LrgSimStateful *stateful)
{
	return "crumple";
}

static void
lrg_crumple_save_state (LrgSimStateful *stateful,
                        LrgStateBuffer *buffer)
{
	LrgCrumple *self = LRG_CRUMPLE (stateful);
	guint       i, k;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->nodes->len);
	lrg_state_buffer_write_uint32 (buffer, self->beams->len);
	lrg_state_buffer_write_double (buffer, self->ledger.bent);
	lrg_state_buffer_write_double (buffer, self->ledger.rubbed);
	lrg_state_buffer_write_double (buffer, self->ledger.force);
	for (i = 0; i < self->nodes->len; i++)
		for (k = 0; k < 3; k++)
		{
			lrg_state_buffer_write_double (buffer, NODE (self, i)->at[k]);
			lrg_state_buffer_write_double (buffer, NODE (self, i)->speed[k]);
		}
	for (i = 0; i < self->beams->len; i++)
	{
		lrg_state_buffer_write_double (buffer, BEAM (self, i)->rest);
		lrg_state_buffer_write_boolean (buffer, BEAM (self, i)->torn);
	}
}

static gboolean
lrg_crumple_load_state (LrgSimStateful  *stateful,
                        LrgStateBuffer  *buffer,
                        GError         **error)
{
	LrgCrumple         *self = LRG_CRUMPLE (stateful);
	const guint         n_nodes = self->nodes->len, n_beams = self->beams->len;
	g_autofree gdouble *nodes = g_new0 (gdouble, 6 * (gsize) n_nodes + 1);
	g_autofree gdouble *rests = g_new0 (gdouble, (gsize) n_beams + 1);
	g_autofree guint8  *torn = g_new0 (guint8, (gsize) n_beams + 1);
	LrgCrumpleLedger    ledger;
	guint               i, k;
	gboolean            sane;

	sane = lrg_state_buffer_read_uint32 (buffer) == STATE_VERSION && lrg_state_buffer_read_uint32 (buffer) == n_nodes && lrg_state_buffer_read_uint32 (buffer) == n_beams;
	if (sane)
	{
		ledger.bent = lrg_state_buffer_read_double (buffer);
		ledger.rubbed = lrg_state_buffer_read_double (buffer);
		ledger.force = lrg_state_buffer_read_double (buffer);
		sane = isfinite (ledger.bent) && isfinite (ledger.rubbed) && isfinite (ledger.force);
		for (i = 0; i < 6 * n_nodes; i++)
		{
			nodes[i] = lrg_state_buffer_read_double (buffer);
			sane = sane && fabs (nodes[i]) < 1e4;
		}
		for (i = 0; i < n_beams; i++)
		{
			rests[i] = lrg_state_buffer_read_double (buffer);
			torn[i] = lrg_state_buffer_read_boolean (buffer) ? 1 : 0;
			sane = sane && fabs (rests[i]) < 1e3;
		}
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!sane)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "the state of a frame that crumples is damaged or of another frame");
		return FALSE;
	}
	self->ledger = ledger;
	for (i = 0; i < n_nodes; i++)
		for (k = 0; k < 3; k++)
		{
			NODE (self, i)->at[k] = nodes[6 * i + 2 * k];
			NODE (self, i)->speed[k] = nodes[6 * i + 2 * k + 1];
		}
	for (i = 0; i < n_beams; i++)
	{
		BEAM (self, i)->rest = rests[i];
		BEAM (self, i)->torn = torn[i] != 0;
	}
	find_hanging (self);
	return TRUE;
}

static void
lrg_crumple_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_crumple_get_state_id;
	iface->save_state = lrg_crumple_save_state;
	iface->load_state = lrg_crumple_load_state;
}

/* ==== object ==== */

static void
lrg_crumple_finalize (GObject *object)
{
	LrgCrumple *self = LRG_CRUMPLE (object);

	g_array_unref (self->nodes);
	g_array_unref (self->beams);
	g_array_unref (self->zones);
	G_OBJECT_CLASS (lrg_crumple_parent_class)->finalize (object);
}

static void
lrg_crumple_class_init (LrgCrumpleClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_crumple_finalize;
}

static void
lrg_crumple_init (LrgCrumple *self)
{
	self->nodes = g_array_new (FALSE, TRUE, sizeof (Node));
	self->beams = g_array_new (FALSE, TRUE, sizeof (Beam));
	self->zones = g_array_new (FALSE, TRUE, sizeof (Zone));
	self->pace = 0.001;
}

LrgCrumple *
lrg_crumple_new (void)
{
	return (LrgCrumple *) g_object_new (LRG_TYPE_CRUMPLE, NULL);
}
