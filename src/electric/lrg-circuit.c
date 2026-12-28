/* lrg-circuit.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Voltages by nodal analysis: what flows out of a node is nothing.  Each part is a
 * conductance with a voltage in it; the matrix of an island (what parts join, not
 * counting through the earth) is symmetric and positive definite and is factorised
 * only when a resistance changes.
 */

#include <string.h>
#include "../core/lrg-detmath-private.h"
#include "../lrg-log.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-circuit-private.h"

#define ROUNDS        8           /* for parts that depend on their own voltage */
#define SETTLED       1e-7        /* as a share */
#define LEAK          1e-9        /* A that count as none, and share of what its ohms could pass */
#define COOLS         60.0        /* s in which a fuse forgets two thirds of what it bore: a guess */
#define CHARGES       0.9         /* share of what goes into a battery that comes out again: a guess */
#define STATE_VERSION 1u

typedef struct _Island Island;

typedef struct
{
	gboolean  used;
	guint     serial;
	Island   *island;       /* NULL for one that has none yet */
	guint     place;        /* among the nodes of that */
	guint     root;         /* a node that stands for all it is joined with */
	gdouble   volts;
	gdouble   hertz;        /* valid at a root */
} Node;

typedef struct
{
	LrgCircuitPart is;
	gboolean       used;
	guint          serial;
	gboolean       closed;
	gboolean       broken;
	gdouble        worn;
	gdouble        kelvin;
	gdouble        ohms;    /* what it resists now: differs from is.ohms for a lamp */
	gdouble        emf;     /* of a battery as it was last put into the equations */
	/* follow from these */
	gdouble        g;       /* conductance from a to b */
	gdouble        g2;      /* of the second pole or winding */
	gdouble        gu;      /* of a transformer that works as one */
	gboolean       off;     /* it only lets through the other way */
	gdouble        amps;
	gdouble        amps2;
	guint          index;   /* among the parts of its island */
	/* a filament that a step of calm_seconds at calm_share left at calm_kelvin; 0
	 * seconds: none did.  Only spares reckoning it again, so it is in no state */
	gdouble        calm_kelvin;
	gdouble        calm_share;
	gdouble        calm_seconds;
} Part;

/* Where a part of an island is in its equations. */
typedef struct
{
	guint    at[4];         /* the ranks of its ends in the matrix; that of the earth is n */
	guint    slot[3];       /* of a and a, b and b, a and b in the matrix */
	gboolean plain;         /* two ends, and nothing in it but a resistance */
	guint8   joined;        /* what find_roots() last knew of it: JOINS and CLOSED */
} Link;

struct _Island
{
	guint      n;
	guint     *nodes;
	guint      n_parts;
	guint     *parts;
	LrgSparse *sparse;
	gboolean   stiff;       /* a resistance changed */
	gboolean   moved;       /* a voltage in a source changed */
	gboolean   bends;       /* it has parts that depend on their own voltage */
	gdouble    real;        /* watts by volts times amperes */
	gdouble   *right;
	gdouble   *out;
	/* the same once more in one piece, for what is gone through again and again */
	Link      *links;       /* of each part */
	gdouble   *g;           /* of each part between its first two ends, as it now is, */
	gdouble   *g2;          /* and between the others */
	gdouble   *volts;       /* n + 1, by rank: of each node, and of the earth */
	gdouble   *rest;        /* n + 1, by rank */
	guint     *base;        /* by rank: the rank of the node that stands for it */
	guint8    *tied;        /* by rank: whether it is one that is tied to 0 */
	GArray    *odd;         /* parts that are not plain */
	GArray    *talk;        /* sources and loads */
	gboolean   rooted;      /* joined of the links, base and tied hold */
	/* which parts add to an entry of the matrix, in their order: 4 times the part, 2
	 * for its other two ends, 1 for what is taken away */
	guint     *add_first;   /* of each entry, and one more */
	guint     *add;
	gboolean   coils;       /* it has a transformer, which adds in ways of its own */
	gboolean   ready;       /* but for the parts in touched all of this is as it was solved */
	GArray    *touched;
};

typedef struct
{
	gdouble  joules;
	gboolean plain;         /* it adds that and does nothing else; else see to it */
} Heat;

struct _LrgCircuit
{
	GObject     parent_instance;

	GArray     *nodes;      /* Node; 0 is the earth */
	GArray     *parts;      /* Part; 0 is none */
	guint       free_node;  /* none is free below these */
	guint       free_part;
	GPtrArray  *islands;
	gboolean    loose;      /* there are nodes without an island */
	gboolean    dirty;
	gboolean    settled;
	gboolean    told;       /* somebody else says what opens */
	/* what a step of heats_for adds for each part, as long as the answer is the same */
	GArray     *heats;      /* Heat */
	gdouble     heats_for;
	gboolean    heats_known;
	LrgCircuitLedger ledger;
	guint64     orders;
	guint64     factorisations;
	guint64     solutions;
};

enum
{
	SIGNAL_OPENED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void lrg_circuit_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCircuit, lrg_circuit, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_circuit_stateful_init))

G_DEFINE_QUARK (lrg-circuit-error-quark, lrg_circuit_error)

#define NO_SLOT  G_MAXUINT
#define JOINS    1u
#define CLOSED   2u

#define NODE(self, i) (&g_array_index ((self)->nodes, Node, i))
#define PART(self, i) (&g_array_index ((self)->parts, Part, i))
#define SLOT(id)      ((id) & 0xffffu)
#define ID(serial, i) ((serial) << 16 | (i))

/* ==========================================================================
 * Names
 * ========================================================================== */

static Node *
find_node (LrgCircuit *self,
           guint       id)
{
	Node *node = SLOT (id) < self->nodes->len ? NODE (self, SLOT (id)) : NULL;

	return node != NULL && node->used && ID (node->serial, SLOT (id)) == id ? node : NULL;
}

static Part *
find_part (LrgCircuit *self,
           guint       id)
{
	Part *part = SLOT (id) < self->parts->len ? PART (self, SLOT (id)) : NULL;

	return part != NULL && part->used && ID (part->serial, SLOT (id)) == id ? part : NULL;
}

/* A residual-current device and a transformer have four ends. */
static guint
count_ends (LrgCircuitKind kind)
{
	return kind == LRG_CIRCUIT_KIND_RESIDUAL || kind == LRG_CIRCUIT_KIND_TRANSFORMER ? 4 : 2;
}

static void
get_ends (const Part *part,
          guint      *ends)
{
	ends[0] = SLOT (part->is.a);
	ends[1] = SLOT (part->is.b);
	ends[2] = SLOT (part->is.c);
	ends[3] = SLOT (part->is.d);
}

/* ==========================================================================
 * Islands
 * ========================================================================== */

static void
island_free (gpointer data)
{
	Island *island = data;

	_lrg_sparse_free (island->sparse);
	g_free (island->nodes);
	g_free (island->parts);
	g_free (island->right);
	g_free (island->out);
	g_free (island->links);
	g_free (island->g);
	g_free (island->g2);
	g_free (island->volts);
	g_free (island->rest);
	g_free (island->base);
	g_free (island->tied);
	g_array_unref (island->odd);
	g_array_unref (island->talk);
	g_free (island->add_first);
	g_free (island->add);
	g_array_unref (island->touched);
	g_free (island);
}

/* The island of @node is made anew before the next answer. */
static void
loosen (LrgCircuit *self,
        guint       slot)
{
	Island *island = slot != 0 ? NODE (self, slot)->island : NULL;
	guint   i;

	self->dirty = self->loose = TRUE;
	if (island == NULL)
		return;
	for (i = 0; i < island->n; i++)
		NODE (self, island->nodes[i])->island = NULL;
	(void) g_ptr_array_remove_fast (self->islands, island);
}

static Island *
island_of (LrgCircuit *self,
           const Part *part)
{
	guint ends[4];
	guint k;

	get_ends (part, ends);
	for (k = 0; k < count_ends (part->is.kind); k++)
		if (ends[k] != 0)
			return NODE (self, ends[k])->island;
	return NULL;
}

static void
touch (LrgCircuit *self,
       const Part *part,
       gboolean    stiff)
{
	Island *island = island_of (self, part);

	self->dirty = TRUE;
	if (island == NULL)
		return;
	island->moved = TRUE;
	island->stiff |= stiff;
	/* so many that all of it is to be looked at */
	if (island->touched->len >= island->n_parts)
		island->ready = FALSE;
	else if (stiff)
		g_array_append_val (island->touched, part->index);
}

static guint
find_root (guint *up,
           guint  i)
{
	while (up[i] != i)
	{
		up[i] = up[up[i]];
		i = up[i];
	}
	return i;
}

static void
join (guint *up,
      guint  a,
      guint  b)
{
	a = find_root (up, a);
	b = find_root (up, b);
	/* the lowest stands for all: it does not depend on the order of the parts */
	if (a < b)
		up[b] = a;
	else
		up[a] = b;
}

/* Looks up once where a part is in the equations of its new island. */
static void
link_part (LrgCircuit *self,
           Island     *island,
           guint       index)
{
	Part *part = PART (self, island->parts[index]);
	Link *link = &island->links[index];
	guint ends[4];
	guint k;

	part->index = index;
	get_ends (part, ends);
	for (k = 0; k < 4; k++)
		link->at[k] = k < count_ends (part->is.kind) && ends[k] != 0 ? NODE (self, ends[k])->place : island->n;
	link->slot[0] = link->at[0] < island->n ? _lrg_sparse_find (island->sparse, link->at[0], link->at[0]) : NO_SLOT;
	link->slot[1] = link->at[1] < island->n ? _lrg_sparse_find (island->sparse, link->at[1], link->at[1]) : NO_SLOT;
	link->slot[2] = link->at[0] < island->n && link->at[1] < island->n ? _lrg_sparse_find (island->sparse, link->at[0], link->at[1]) : NO_SLOT;
	link->plain = count_ends (part->is.kind) == 2 && part->is.ratio == 0.0 && part->is.kind != LRG_CIRCUIT_KIND_SOURCE &&
	              part->is.kind != LRG_CIRCUIT_KIND_ONE_WAY && part->is.kind != LRG_CIRCUIT_KIND_BATTERY;
	if (!link->plain)
		g_array_append_val (island->odd, index);
	if (part->is.kind == LRG_CIRCUIT_KIND_SOURCE || part->is.kind == LRG_CIRCUIT_KIND_LOAD)
		g_array_append_val (island->talk, index);
	island->coils |= part->is.kind == LRG_CIRCUIT_KIND_TRANSFORMER;
	for (k = 0; k < 4; k++)
		if (link->at[k] < island->n)
			link->at[k] = island->sparse->rank[link->at[k]];
}

/* Which entry of the matrix the k-th of six sums of a part goes to: its two pairs of
 * ends, and of each the first, the second and both; NO_SLOT: to none. */
static guint
slot_of (const Island *island,
         guint         index,
         guint         k)
{
	const Link *link = &island->links[index];
	guint       a;
	guint       b;

	if (k < 3)
		return link->slot[k];
	a = link->at[2];
	b = link->at[3];
	if (k == 5)
		return a < island->n && b < island->n ? _lrg_sparse_find (island->sparse, island->sparse->order[a], island->sparse->order[b]) : NO_SLOT;
	a = k == 3 ? a : b;
	return a < island->n ? a : NO_SLOT;
}

static void
list_adds (LrgCircuit *self,
           Island     *island)
{
	const guint       n_slots = island->n + island->sparse->a_first[island->n];
	g_autofree guint *n = g_new0 (guint, n_slots + 1);
	guint             pass;
	guint             i;
	guint             k;

	(void) self;
	island->add_first = g_new0 (guint, n_slots + 1);
	for (pass = 0; pass < 2; pass++)
	{
		for (i = 0; i < island->n_parts; i++)
			for (k = 0; k < 6; k++)
			{
				const guint slot = slot_of (island, i, k);

				if (slot == NO_SLOT)
					continue;
				if (pass == 1)
					island->add[island->add_first[slot] + n[slot]] = 4 * i + (k >= 3 ? 2 : 0) + (k % 3 == 2 ? 1 : 0);
				n[slot]++;
			}
		if (pass == 1)
			break;
		for (i = 0; i < n_slots; i++)
			island->add_first[i + 1] = island->add_first[i] + n[i];
		island->add = g_new (guint, MAX (island->add_first[n_slots], 1));
		memset (n, 0, sizeof (guint) * n_slots);
	}
}

/* Puts the nodes without an island into new ones. */
static void
make_islands (LrgCircuit *self)
{
	g_autofree guint   *up = g_new (guint, self->nodes->len);
	g_autofree Island **of = g_new0 (Island *, self->nodes->len);
	g_autoptr(GArray)   pairs = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(GArray)   made = g_array_new (FALSE, FALSE, sizeof (Island *));
	guint               ends[4];
	guint               i;
	guint               k;
	guint               m;

	for (i = 0; i < self->nodes->len; i++)
		up[i] = i;
	for (i = 1; i < self->parts->len; i++)
	{
		const Part *part = PART (self, i);
		guint       first = 0;

		if (!part->used || island_of (self, part) != NULL)
			continue;
		get_ends (part, ends);
		for (k = 0; k < count_ends (part->is.kind); k++)
			if (ends[k] != 0 && first == 0)
				first = ends[k];
			else if (ends[k] != 0)
				join (up, first, ends[k]);
	}
	/* first how many there are in each, then who */
	for (m = 0; m < 2; m++)
	{
		for (i = 1; i < self->nodes->len; i++)
		{
			Node  *node = NODE (self, i);
			guint  root;

			if (!node->used || node->island != NULL)
				continue;
			root = find_root (up, i);
			if (of[root] == NULL)
			{
				of[root] = g_new0 (Island, 1);
				g_array_append_val (made, of[root]);
			}
			if (m == 1)
			{
				node->place = of[root]->n;
				of[root]->nodes[node->place] = i;
			}
			of[root]->n++;
		}
		for (i = 1; i < self->parts->len; i++)
		{
			const Part *part = PART (self, i);
			Island     *island = NULL;

			if (!part->used)
				continue;
			get_ends (part, ends);
			for (k = 0; k < count_ends (part->is.kind); k++)
				if (ends[k] != 0 && NODE (self, ends[k])->island == NULL)
					island = of[find_root (up, ends[k])];
			if (island == NULL)
				continue;
			if (m == 1)
				island->parts[island->n_parts] = i;
			island->n_parts++;
		}
		for (i = 0; m == 0 && i < made->len; i++)
		{
			Island *island = g_array_index (made, Island *, i);

			island->nodes = g_new (guint, island->n);
			island->parts = g_new (guint, MAX (island->n_parts, 1));
			island->right = g_new0 (gdouble, island->n);
			island->out = g_new0 (gdouble, island->n);
			island->links = g_new0 (Link, MAX (island->n_parts, 1));
			island->g = g_new0 (gdouble, MAX (island->n_parts, 1));
			island->g2 = g_new0 (gdouble, MAX (island->n_parts, 1));
			island->volts = g_new0 (gdouble, island->n + 1);
			island->rest = g_new0 (gdouble, island->n + 1);
			island->base = g_new0 (guint, island->n);
			island->tied = g_new0 (guint8, island->n);
			island->odd = g_array_new (FALSE, FALSE, sizeof (guint));
			island->talk = g_array_new (FALSE, FALSE, sizeof (guint));
			island->touched = g_array_new (FALSE, FALSE, sizeof (guint));
			island->n = island->n_parts = 0;
		}
	}
	for (i = 0; i < made->len; i++)
	{
		Island *island = g_array_index (made, Island *, i);

		g_array_set_size (pairs, 0);
		for (k = 0; k < island->n; k++)
			NODE (self, island->nodes[k])->island = island;
		for (k = 0; k < island->n_parts; k++)
		{
			const Part *part = PART (self, island->parts[k]);
			guint       x;
			guint       y;

			get_ends (part, ends);
			for (x = 0; x < count_ends (part->is.kind); x++)
				for (y = x + 1; y < count_ends (part->is.kind); y++)
					if (ends[x] != 0 && ends[y] != 0 && ends[x] != ends[y] &&
					    (part->is.kind == LRG_CIRCUIT_KIND_TRANSFORMER || x / 2 == y / 2))
					{
						g_array_append_val (pairs, NODE (self, ends[x])->place);
						g_array_append_val (pairs, NODE (self, ends[y])->place);
					}
			island->bends |= part->is.kind == LRG_CIRCUIT_KIND_BATTERY || part->is.kind == LRG_CIRCUIT_KIND_LOAD ||
			                 part->is.kind == LRG_CIRCUIT_KIND_ONE_WAY;
		}
		island->sparse = _lrg_sparse_new (island->n, (const guint *) (gpointer) pairs->data, pairs->len / 2);
		for (k = 0; k < island->n_parts; k++)
			link_part (self, island, k);
		list_adds (self, island);
		island->stiff = island->moved = TRUE;
		self->orders++;
		g_ptr_array_add (self->islands, island);
	}
	self->loose = FALSE;
}

/* ==========================================================================
 * Equations
 * ========================================================================== */

static gdouble
conductance (gdouble ohms)
{
	return ohms > LRG_CIRCUIT_MOST_OHMS ? 0.0 : 1.0 / MAX (ohms, LRG_CIRCUIT_LEAST_OHMS);
}

static gdouble
factor_of (const Part *part)
{
	return part->is.power_factor > 0.0 ? part->is.power_factor : 1.0;
}

/* The volts inside, against which current goes from a to b. */
static gdouble
emf_of (const Part *part)
{
	return part->is.kind == LRG_CIRCUIT_KIND_SOURCE || part->is.kind == LRG_CIRCUIT_KIND_ONE_WAY ? part->is.volts :
	       part->is.kind == LRG_CIRCUIT_KIND_BATTERY ? part->emf : 0.0;
}

/* What a load of so many watts is at @volts: under half of its own it is a
 * resistance, or it would short the last volt of an empty battery. */
static gdouble
load_at (const Part *part,
         gdouble     volts)
{
	const gdouble v = MAX (fabs (volts), 0.5 * part->is.volts);

	return MIN (part->is.watts / (factor_of (part) * v * v), 1.0 / LRG_CIRCUIT_LEAST_OHMS);
}

/* What a transformer's core lets through beside its windings. */
static gdouble
core_of (const Part *part)
{
	return MIN (part->is.watts / (part->is.volts * part->is.volts), 1.0 / LRG_CIRCUIT_LEAST_OHMS);
}

/* The conductance of its copper, seen from the second winding: from the first it is
 * by the square of the ratio more, and neither may be more than there is. */
static gdouble
copper_of (const Part *part)
{
	const gdouble most = MAX (part->is.ratio * part->is.ratio, 1.0);

	return conductance (MAX (part->ohms, LRG_CIRCUIT_LEAST_OHMS * most));
}

/* The conductances as they are before anything is known of the voltages: the
 * answer must not depend on what was before. */
static void
begin_part (Part *part)
{
	part->off = FALSE;
	part->g2 = part->gu = 0.0;
	if (!part->closed)
		part->g = 0.0;
	else if (part->is.kind == LRG_CIRCUIT_KIND_LOAD)
		part->g = load_at (part, part->is.volts);
	else if (part->is.kind == LRG_CIRCUIT_KIND_TRANSFORMER)
		part->g = core_of (part);
	else
		part->g = conductance (part->ohms);
	if (part->closed && part->is.kind == LRG_CIRCUIT_KIND_RESIDUAL)
		part->g2 = part->g;
}

/* What is joined with what, and whether it is fed with alternating current: that
 * says whether a transformer works or is only two pieces of wire. */
static void
make_roots (LrgCircuit *self,
            Island     *island,
            guint      *up)
{
	guint    ends[4];
	guint    i;
	gboolean again = TRUE;

	up[0] = 0;
	for (i = 0; i < island->n; i++)
		up[island->nodes[i]] = island->nodes[i];
	for (i = 0; i < island->n_parts; i++)
	{
		const Part *part = PART (self, island->parts[i]);

		get_ends (part, ends);
		if ((island->links[i].joined & JOINS) != 0)
		{
			join (up, ends[0], ends[1]);
			if (count_ends (part->is.kind) == 4)
				join (up, ends[2], ends[3]);
		}
	}
	for (i = 0; i < island->n; i++)
	{
		Node *node = NODE (self, island->nodes[i]);

		node->root = find_root (up, island->nodes[i]);
		node->hertz = 0.0;
	}
	/* the earth is one node for all islands: what one feeds into it is not what
	 * feeds another, so @earth is this island's own */
	{
		gdouble earth = 0.0;

		for (i = 0; i < island->n_parts; i++)
		{
			const Part *part = PART (self, island->parts[i]);
			guint       root;

			get_ends (part, ends);
			if (part->is.kind != LRG_CIRCUIT_KIND_SOURCE || !part->closed)
				continue;
			root = find_root (up, ends[0]);
			if (root == 0)
				earth = MAX (earth, part->is.hertz);
			else
				NODE (self, root)->hertz = MAX (NODE (self, root)->hertz, part->is.hertz);
		}
		while (again)
		{
			again = FALSE;
			for (i = 0; i < island->n_parts; i++)
			{
				const Part *part = PART (self, island->parts[i]);
				gdouble    *side[2];
				gdouble     most;

				if (part->is.kind != LRG_CIRCUIT_KIND_TRANSFORMER || !part->closed)
					continue;
				get_ends (part, ends);
				side[0] = find_root (up, ends[0]) == 0 ? &earth : &NODE (self, find_root (up, ends[0]))->hertz;
				side[1] = find_root (up, ends[2]) == 0 ? &earth : &NODE (self, find_root (up, ends[2]))->hertz;
				most = MAX (*side[0], *side[1]);
				if (*side[0] != most || *side[1] != most)
				{
					*side[0] = *side[1] = most;
					again = TRUE;
				}
			}
		}
		for (i = 0; i < island->n; i++)
		{
			Node *node = NODE (self, island->nodes[i]);

			node->hertz = node->root == 0 ? earth : NODE (self, node->root)->hertz;
		}
	}
	for (i = 0; i < island->n; i++)
	{
		const guint rank = island->sparse->rank[i];
		const guint root = NODE (self, island->nodes[i])->root;

		island->tied[rank] = root == island->nodes[i];
		island->base[rank] = root != 0 ? island->sparse->rank[NODE (self, root)->place] : island->n;
	}
	island->rooted = TRUE;
}

/* TRUE when it joins, or is closed, as it was at the last look. */
static gboolean
look_at_link (LrgCircuit *self,
              Island     *island,
              guint       index)
{
	const Part  *part = PART (self, island->parts[index]);
	const guint8 joined = (part->closed && !part->off && (part->g > 0.0 || part->is.kind == LRG_CIRCUIT_KIND_TRANSFORMER) ? JOINS : 0) |
	                      (part->closed ? CLOSED : 0);
	const gboolean same = joined == island->links[index].joined;

	island->links[index].joined = joined;
	return same;
}

static void
find_roots (LrgCircuit *self,
            Island     *island,
            guint      *up)
{
	gboolean same = island->rooted;
	guint    i;

	/* a lamp that warms changes what a part resists, and nothing of this */
	for (i = 0; i < island->n_parts; i++)
		same &= look_at_link (self, island, i);
	if (!same)
		make_roots (self, island, up);
}

/* How a transformer works, by what it is fed with. */
static void
set_transformers (LrgCircuit *self,
                  Island     *island)
{
	guint ends[4];
	guint i;

	for (i = 0; i < island->n_parts; i++)
	{
		Part *part = PART (self, island->parts[i]);
		guint one;

		if (part->is.kind != LRG_CIRCUIT_KIND_TRANSFORMER || !part->closed)
			continue;
		get_ends (part, ends);
		one = ends[0] != 0 ? ends[0] : ends[1];
		if (one != 0 && NODE (self, one)->hertz > 0.0)
		{
			part->g = core_of (part);
			part->g2 = 0.0;
			part->gu = copper_of (part);
		}
		else
		{
			/* direct current sees the wire alone, and half of it in each winding */
			part->g = conductance (0.5 * part->ohms / (part->is.ratio * part->is.ratio));
			part->g2 = conductance (0.5 * part->ohms);
			part->gu = 0.0;
		}
	}
}

static void
stamp (LrgCircuit *self,
       Island     *island,
       guint       a,
       guint       b,
       gdouble     g)
{
	if (g <= 0.0 || a == b)
		return;
	if (a != 0)
		_lrg_sparse_add (island->sparse, NODE (self, a)->place, NODE (self, a)->place, g);
	if (b != 0)
		_lrg_sparse_add (island->sparse, NODE (self, b)->place, NODE (self, b)->place, g);
	if (a != 0 && b != 0)
		_lrg_sparse_add (island->sparse, NODE (self, a)->place, NODE (self, b)->place, -g);
}

static void
fill_matrix (LrgCircuit *self,
             Island     *island)
{
	guint ends[4];
	guint i;
	guint x;
	guint y;

	_lrg_sparse_clear (island->sparse);
	for (i = 0; i < island->n_parts; i++)
	{
		const Part *part = PART (self, island->parts[i]);
		const Link *link = &island->links[i];

		if (!part->off && part->g > 0.0)
		{
			if (link->slot[0] != NO_SLOT)
				island->sparse->diagonal[link->slot[0]] += part->g;
			if (link->slot[1] != NO_SLOT)
				island->sparse->diagonal[link->slot[1]] += part->g;
			if (link->slot[2] != NO_SLOT)
				island->sparse->a[link->slot[2] - island->n] += -part->g;
		}
		if (count_ends (part->is.kind) == 2)
			continue;
		get_ends (part, ends);
		stamp (self, island, ends[2], ends[3], part->g2);
		if (part->gu > 0.0)
		{
			const gdouble w[4] = { part->is.ratio, -part->is.ratio, -1.0, 1.0 };

			for (x = 0; x < 4; x++)
				for (y = x; y < 4; y++)
					if (ends[x] != 0 && ends[y] != 0)
						_lrg_sparse_add (island->sparse, NODE (self, ends[x])->place, NODE (self, ends[y])->place,
						                 part->gu * w[x] * w[y] * (x != y && ends[x] == ends[y] ? 2.0 : 1.0));
		}
	}
	/* what is joined with nothing that is earthed has no voltage of its own: its
	 * lowest node is tied to 0, and no current goes there as there is no way back */
	for (i = 0; i < island->n; i++)
		if (NODE (self, island->nodes[i])->root == island->nodes[i])
			_lrg_sparse_add (island->sparse, i, i, 1.0);
}

/* The current of a part that is not plain, and what it leaves at its nodes. */
static void
find_odd_current (LrgCircuit *self,
                  Island     *island,
                  guint       index)
{
	const Link *link = &island->links[index];
	Part       *part = PART (self, island->parts[index]);
	gdouble     v[4];
	gdouble     u;
	guint       k;

	for (k = 0; k < 4; k++)
		v[k] = island->volts[link->at[k]];
	u = part->gu * (part->is.ratio * (v[0] - v[1]) - (v[2] - v[3]));
	part->amps = (part->off ? 0.0 : part->g * (v[0] - v[1] - emf_of (part))) + part->is.ratio * u;
	part->amps2 = part->g2 * (v[2] - v[3]) - u;
	island->rest[link->at[0]] -= part->amps;
	island->rest[link->at[1]] += part->amps;
	island->rest[link->at[2]] -= part->amps2;
	island->rest[link->at[3]] += part->amps2;
}

/* What is left over at each node by the currents that the voltages make, and with
 * @keep these for the parts.  What the earth gets is not looked at. */
static void
find_currents (LrgCircuit *self,
               Island     *island,
               gboolean    keep)
{
	const gdouble *volts = island->volts;
	const gdouble *g = island->g;
	const Link    *link = island->links;
	const Link    *end = link + island->n_parts;
	gdouble       *rest = island->rest;
	guint          i;

	memset (rest, 0, sizeof (gdouble) * (island->n + 1));
	for (i = 0; link < end; link++, i++)
	{
		gdouble amps;

		if (!link->plain)
		{
			find_odd_current (self, island, i);
			continue;
		}
		amps = g[i] * (volts[link->at[0]] - volts[link->at[1]]);
		rest[link->at[0]] -= amps;
		rest[link->at[1]] += amps;
		if (keep)
		{
			Part *part = PART (self, island->parts[i]);

			part->amps = amps;
			part->amps2 = 0.0;
		}
	}
}

static void
find_volts (LrgCircuit *self,
            Island     *island)
{
	gdouble     *volts = island->volts;
	gdouble     *rest = island->rest;
	gdouble     *out = island->out;
	const guint *base = island->base;
	const guint  n = island->n;
	guint        round;
	guint        i;

	memset (volts, 0, sizeof (gdouble) * (n + 1));
	/* The first time from nothing, where only what has volts of its own drives any
	 * current; then what is left over at the nodes is worked off.  That is reckoned part
	 * by part, so small currents beside large ones get right, which the sums in the
	 * matrix have lost. */
	memset (rest, 0, sizeof (gdouble) * (n + 1));
	for (i = 0; i < island->odd->len; i++)
		find_odd_current (self, island, g_array_index (island->odd, guint, i));
	for (round = 0; round < 3; round++)
	{
		if (round > 0)
			find_currents (self, island, FALSE);
		_lrg_sparse_solve_ranked (island->sparse, rest);
		for (i = 0; i < n; i++)
			volts[i] += rest[i];
	}
	/* what stands for a floating piece is at 0: exactly, and all of the piece moves
	 * with it, or the rounding would drive a current through its parts */
	for (i = 0; i < n; i++)
		out[i] = volts[base[i]];
	for (i = 0; i < n; i++)
		volts[i] -= out[i];
	for (i = 0; i < n; i++)
		NODE (self, island->nodes[island->sparse->order[i]])->volts = volts[i];
	find_currents (self, island, TRUE);
	self->solutions++;
}

static gdouble
volts_across (LrgCircuit *self,
              const Part *part)
{
	guint ends[4];

	get_ends (part, ends);
	return (ends[0] != 0 ? NODE (self, ends[0])->volts : 0.0) - (ends[1] != 0 ? NODE (self, ends[1])->volts : 0.0);
}

static gboolean
are_ends_joined (LrgCircuit *self,
                 const Part *part)
{
	guint ends[4];

	get_ends (part, ends);
	return (ends[0] != 0 ? NODE (self, ends[0])->root : 0) == (ends[1] != 0 ? NODE (self, ends[1])->root : 0);
}

/* Fits the parts that depend on their voltage to the one they have now. */
static gboolean
bend (LrgCircuit *self,
      Island     *island,
      gdouble    *was)
{
	gboolean same = TRUE;
	guint    i;

	for (i = 0; i < island->n_parts; i++)
	{
		Part         *part = PART (self, island->parts[i]);
		const gdouble volts = volts_across (self, part);

		if (!part->closed)
			continue;
		if (part->is.kind == LRG_CIRCUIT_KIND_LOAD)
		{
			const gdouble before = was[2 * i];
			const gdouble amps = part->g * volts;
			gdouble       next = load_at (part, volts);

			/* two answers say how its supply gives way: E - R I.  From that follows
			 * where volts times amperes are what it wants. */
			if (before != 0.0 && fabs (amps - was[2 * i + 1]) > 1e-12 && volts * before > 0.0)
			{
				const gdouble ohms = -(volts - before) / (amps - was[2 * i + 1]);
				const gdouble open = volts + ohms * amps;
				const gdouble root = open * open - 4.0 * ohms * part->is.watts / factor_of (part);

				if (ohms > 0.0 && root >= 0.0)
					next = load_at (part, 0.5 * (fabs (open) + sqrt (root)));
			}
			was[2 * i] = volts;
			was[2 * i + 1] = amps;
			if (fabs (next - part->g) > SETTLED * part->g)
			{
				part->g = next;
				same = FALSE;
			}
			continue;
		}
		if (part->is.kind == LRG_CIRCUIT_KIND_ONE_WAY || part->is.kind == LRG_CIRCUIT_KIND_BATTERY)
		{
			const gdouble drive = volts - emf_of (part);
			/* less than nothing: it wants to go where it may not */
			const gdouble way = part->is.kind == LRG_CIRCUIT_KIND_ONE_WAY || part->is.level <= 0.0 ? 1.0 : part->is.level >= 1.0 ? -1.0 : 0.0;

			const gdouble noise = LEAK + 1e-3 * LEAK * part->g * (fabs (volts) + fabs (emf_of (part)));

			if (!part->off && way * part->amps < -noise)
			{
				part->off = TRUE;
				same = FALSE;
			}
			else if (part->off && way * drive > 1e-9 && are_ends_joined (self, part))
			{
				part->off = FALSE;
				same = FALSE;
			}
		}
	}
	return same;
}

/* What the equations take from a part, where they find it. */
static void
take_part (LrgCircuit *self,
           Island     *island,
           guint       index)
{
	const Part *part = PART (self, island->parts[index]);

	island->g[index] = part->off ? 0.0 : part->g;
	island->g2[index] = part->g2;
}

/* One entry of the matrix from all that adds to it, as fill_matrix() does. */
static void
fill_slot (Island *island,
           guint   slot)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = island->add_first[slot]; i < island->add_first[slot + 1]; i++)
	{
		const guint   add = island->add[i];
		const gdouble g = (add & 2u) != 0 ? island->g2[add >> 2] : island->g[add >> 2];

		if (g > 0.0)
			sum += (add & 1u) != 0 ? -g : g;
	}
	if (slot >= island->n)
		island->sparse->a[slot - island->n] = sum;
	else
		island->sparse->diagonal[slot] = island->tied[slot] ? sum + 1.0 : sum;
}

static gboolean
factorise (LrgCircuit *self,
           Island     *island)
{
	guint i;

	self->factorisations++;
	if (_lrg_sparse_factorise (island->sparse))
		return TRUE;
	/* nothing that is let in can bring this about */
	lrg_warning (LRG_LOG_DOMAIN_CORE, "circuit: %u nodes cannot be solved", island->n);
	for (i = 0; i < island->n; i++)
		NODE (self, island->nodes[i])->volts = 0.0;
	return FALSE;
}

/* The same as from the start, when no part depends on its voltage and all but a few are
 * as they were. */
static void
solve_touched (LrgCircuit *self,
               Island     *island,
               guint      *up)
{
	gboolean same = TRUE;
	guint    i;
	guint    k;

	for (i = 0; i < island->touched->len; i++)
	{
		const guint index = g_array_index (island->touched, guint, i);

		begin_part (PART (self, island->parts[index]));
		take_part (self, island, index);
		same &= look_at_link (self, island, index);
	}
	if (!same)
	{
		g_autofree guint8 *tied = g_memdup2 (island->tied, island->n);

		make_roots (self, island, up);
		for (i = 0; i < island->n; i++)
			if (tied[i] != island->tied[i])
				fill_slot (island, i);
	}
	for (i = 0; i < island->touched->len; i++)
		for (k = 0; k < 6; k++)
		{
			const guint slot = slot_of (island, g_array_index (island->touched, guint, i), k);

			if (slot != NO_SLOT)
				fill_slot (island, slot);
		}
	island->ready = factorise (self, island);
	self->settled &= island->ready;
	if (island->ready)
		find_volts (self, island);
}

static void
solve_whole (LrgCircuit *self,
             Island     *island,
             guint      *up)
{
	g_autofree gdouble *was = NULL;
	guint               round;
	guint               i;
	gboolean            same = FALSE;

	for (i = 0; i < island->n_parts; i++)
		begin_part (PART (self, island->parts[i]));
	if (island->bends)
		was = g_new0 (gdouble, 2 * MAX (island->n_parts, 1));
	island->ready = FALSE;
	for (round = 0; round < ROUNDS && !same; round++)
	{
		find_roots (self, island, up);
		set_transformers (self, island);
		fill_matrix (self, island);
		if (!factorise (self, island))
			break;
		for (i = 0; i < island->n_parts; i++)
			take_part (self, island, i);
		find_volts (self, island);
		same = !island->bends || bend (self, island, was);
		island->ready = !island->bends && !island->coils;
	}
	self->settled &= same;
}

static void
solve_island (LrgCircuit *self,
              Island     *island,
              guint      *up)
{
	gdouble all = 0.0;
	gdouble lost = 0.0;
	guint   i;

	if (island->stiff && island->ready)
		solve_touched (self, island, up);
	else if (island->stiff || island->bends)
		solve_whole (self, island, up);
	else
		find_volts (self, island);
	/* of all that is carried, what is more than an exchange to and fro */
	for (i = 0; i < island->talk->len; i++)
	{
		const Part *part = PART (self, island->parts[g_array_index (island->talk, guint, i)]);

		if (part->is.kind == LRG_CIRCUIT_KIND_SOURCE)
			all += MAX (-part->is.volts * part->amps, 0.0);
		else
			lost += (1.0 - factor_of (part)) * volts_across (self, part) * part->amps;
	}
	island->real = all > 0.0 ? CLAMP (1.0 - lost / all, 0.0, 1.0) : 1.0;
	island->stiff = island->moved = FALSE;
	g_array_set_size (island->touched, 0);
}

gboolean
lrg_circuit_solve (LrgCircuit *self)
{
	g_autofree guint *up = NULL;
	guint             i;

	g_return_val_if_fail (LRG_IS_CIRCUIT (self), FALSE);

	if (!self->dirty)
		return self->settled;
	self->heats_known = FALSE;
	if (self->loose)
		make_islands (self);
	self->settled = TRUE;
	up = g_new (guint, self->nodes->len);
	for (i = 0; i < self->islands->len; i++)
	{
		Island *island = g_ptr_array_index (self->islands, i);

		if (island->stiff || island->moved)
			solve_island (self, island, up);
	}
	self->dirty = FALSE;
	return self->settled;
}

/* ==========================================================================
 * Building
 * ========================================================================== */

guint
lrg_circuit_add_node (LrgCircuit *self)
{
	guint slot;

	g_return_val_if_fail (LRG_IS_CIRCUIT (self), 0);

	for (slot = self->free_node; slot < self->nodes->len && NODE (self, slot)->used; slot++)
		;
	if (slot > LRG_CIRCUIT_MAX_NODES)
		return 0;
	if (slot == self->nodes->len)
		g_array_set_size (self->nodes, slot + 1);
	self->free_node = slot + 1;
	{
		Node       *node = NODE (self, slot);
		const guint serial = node->serial;

		memset (node, 0, sizeof *node);
		node->used = TRUE;
		node->serial = serial;
		node->root = slot;
		self->loose = self->dirty = TRUE;
		return ID (serial, slot);
	}
}

gboolean
lrg_circuit_has_node (LrgCircuit *self,
                      guint       node)
{
	g_return_val_if_fail (LRG_IS_CIRCUIT (self), FALSE);
	return find_node (self, node) != NULL;
}

gboolean
lrg_circuit_remove_node (LrgCircuit *self,
                         guint       node)
{
	Node *it;
	guint i;
	guint k;

	g_return_val_if_fail (LRG_IS_CIRCUIT (self), FALSE);

	it = find_node (self, node);
	if (it == NULL || SLOT (node) == 0)
		return FALSE;
	for (i = 1; i < self->parts->len; i++)
	{
		const Part *part = PART (self, i);
		guint       ends[4];

		get_ends (part, ends);
		for (k = 0; part->used && k < count_ends (part->is.kind); k++)
			if (ends[k] == SLOT (node))
				(void) lrg_circuit_remove (self, ID (part->serial, i));
	}
	loosen (self, SLOT (node));
	it->used = FALSE;
	it->serial = (it->serial + 1) & 0xffffu;
	self->free_node = MIN (self->free_node, SLOT (node));
	return TRUE;
}

static gboolean
is_least (gdouble value,
          gdouble least)
{
	return isfinite (value) && value >= least && fabs (value) <= 1e12;
}

/* What is wrong with the numbers of @part, or NULL. */
static const gchar *
find_fault (const LrgCircuitPart *part)
{
	const LrgCircuitKind k = part->kind;

	if ((guint) k > LRG_CIRCUIT_KIND_ONE_WAY)
		return "there is no such kind of part";
	/* infinity is a fair answer for the resistance of a thing that is cut */
	if (!(part->ohms >= 0.0) && k != LRG_CIRCUIT_KIND_LAMP && k != LRG_CIRCUIT_KIND_LOAD)
		return "its ohms are less than 0 or no number";
	if ((k == LRG_CIRCUIT_KIND_SOURCE && !is_least (part->volts, -1e12)) || (k == LRG_CIRCUIT_KIND_ONE_WAY && !is_least (part->volts, 0.0)))
		return "its volts cannot be";
	if ((k == LRG_CIRCUIT_KIND_BATTERY || k == LRG_CIRCUIT_KIND_LAMP || k == LRG_CIRCUIT_KIND_LOAD || k == LRG_CIRCUIT_KIND_TRANSFORMER) &&
	    !is_least (part->volts, 1e-6))
		return "it needs volts";
	if ((k == LRG_CIRCUIT_KIND_FUSE || k == LRG_CIRCUIT_KIND_BREAKER || k == LRG_CIRCUIT_KIND_RESIDUAL) && !is_least (part->amps, 1e-6))
		return "it needs amps";
	if ((k == LRG_CIRCUIT_KIND_FUSE || k == LRG_CIRCUIT_KIND_BREAKER) && (guint) part->curve > LRG_CIRCUIT_CURVE_D)
		return "there is no such curve";
	if ((k == LRG_CIRCUIT_KIND_LAMP && !is_least (part->watts, 1e-6)) ||
	    ((k == LRG_CIRCUIT_KIND_LOAD || k == LRG_CIRCUIT_KIND_TRANSFORMER) && !is_least (part->watts, 0.0)))
		return "its watts cannot be";
	if (k == LRG_CIRCUIT_KIND_LOAD && !(part->power_factor >= 0.0 && part->power_factor <= 1.0))
		return "its power factor is not from 0 to 1";
	if (k == LRG_CIRCUIT_KIND_SOURCE && !is_least (part->hertz, 0.0))
		return "its hertz cannot be";
	if (k == LRG_CIRCUIT_KIND_TRANSFORMER && !(part->ratio >= 1e-4 && part->ratio <= 1e4))
		return "its ratio is not from 0.0001 to 10000";
	if (k == LRG_CIRCUIT_KIND_BATTERY && (!is_least (part->watt_hours, 1e-9) || !(part->level >= 0.0 && part->level <= 1.0)))
		return "it holds nothing, or its level is not from 0 to 1";
	return NULL;
}

/* A filament that is cold, a battery as full as it is. */
static void
make_new (Part *part)
{
	part->broken = FALSE;
	part->worn = 0.0;
	part->kelvin = LRG_CIRCUIT_KIND_LAMP == part->is.kind ? 293.15 : 0.0;
	part->ohms = part->is.kind != LRG_CIRCUIT_KIND_LAMP ? part->is.ohms :
	             part->is.volts * part->is.volts / part->is.watts * _lrg_circuit_filament_ohms (part->kelvin);
	part->emf = part->is.kind == LRG_CIRCUIT_KIND_BATTERY ? part->is.volts * _lrg_circuit_battery_volts (part->is.level) : 0.0;
}

guint
lrg_circuit_add (LrgCircuit            *self,
                 const LrgCircuitPart  *part,
                 GError               **error)
{
	const gchar *fault;
	guint        slot;
	guint        serial;
	guint        k;
	Part        *it;

	g_return_val_if_fail (LRG_IS_CIRCUIT (self), 0);
	g_return_val_if_fail (part != NULL, 0);
	g_return_val_if_fail (error == NULL || *error == NULL, 0);

	fault = find_fault (part);
	if (fault != NULL)
	{
		g_set_error (error, LRG_CIRCUIT_ERROR, LRG_CIRCUIT_ERROR_VALUE, "The part cannot be: %s", fault);
		return 0;
	}
	for (k = 0; k < count_ends (part->kind); k++)
	{
		const guint ends[4] = { part->a, part->b, part->c, part->d };

		if (find_node (self, ends[k]) == NULL)
		{
			g_set_error (error, LRG_CIRCUIT_ERROR, LRG_CIRCUIT_ERROR_NODE, "There is no node %u", ends[k]);
			return 0;
		}
		if (k % 2 == 1 && ends[k] == ends[k - 1])
		{
			g_set_error (error, LRG_CIRCUIT_ERROR, LRG_CIRCUIT_ERROR_NODE, "Both ends are at node %u", ends[k]);
			return 0;
		}
	}
	for (slot = self->free_part; slot < self->parts->len && PART (self, slot)->used; slot++)
		;
	if (slot > LRG_CIRCUIT_MAX_NODES)
	{
		g_set_error (error, LRG_CIRCUIT_ERROR, LRG_CIRCUIT_ERROR_FULL, "There are %u parts already", LRG_CIRCUIT_MAX_NODES);
		return 0;
	}
	if (slot == self->parts->len)
		g_array_set_size (self->parts, slot + 1);
	self->free_part = slot + 1;
	it = PART (self, slot);
	serial = it->serial;
	memset (it, 0, sizeof *it);
	it->is = *part;
	it->used = TRUE;
	it->serial = serial;
	it->closed = !part->open;
	make_new (it);
	for (k = 0; k < count_ends (part->kind); k++)
	{
		guint ends[4];

		get_ends (it, ends);
		loosen (self, ends[k]);
	}
	return ID (serial, slot);
}

guint
lrg_circuit_add_resistor (LrgCircuit *self,
                          guint       a,
                          guint       b,
                          gdouble     ohms)
{
	LrgCircuitPart part = { 0 };

	part.a = a;
	part.b = b;
	part.ohms = ohms;
	return lrg_circuit_add (self, &part, NULL);
}

guint
lrg_circuit_add_source (LrgCircuit *self,
                        guint       plus,
                        guint       minus,
                        gdouble     volts,
                        gdouble     ohms,
                        gdouble     hertz)
{
	LrgCircuitPart part = { 0 };

	part.kind = LRG_CIRCUIT_KIND_SOURCE;
	part.a = plus;
	part.b = minus;
	part.volts = volts;
	part.ohms = ohms;
	part.hertz = hertz;
	return lrg_circuit_add (self, &part, NULL);
}

gboolean
lrg_circuit_remove (LrgCircuit *self,
                    guint       part)
{
	Part *it;
	guint ends[4];
	guint k;

	g_return_val_if_fail (LRG_IS_CIRCUIT (self), FALSE);

	it = find_part (self, part);
	if (it == NULL)
		return FALSE;
	get_ends (it, ends);
	for (k = 0; k < count_ends (it->is.kind); k++)
		loosen (self, ends[k]);
	it->used = FALSE;
	it->serial = (it->serial + 1) & 0xffffu;
	self->free_part = MIN (self->free_part, SLOT (part));
	return TRUE;
}

gboolean
lrg_circuit_get (LrgCircuit     *self,
                 guint           part,
                 LrgCircuitPart *out)
{
	const Part *it;

	g_return_val_if_fail (LRG_IS_CIRCUIT (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	it = find_part (self, part);
	if (it == NULL)
		return FALSE;
	*out = it->is;
	out->open = !it->closed;
	return TRUE;
}

guint *
lrg_circuit_list_parts (LrgCircuit *self,
                        guint      *n_parts)
{
	g_autoptr(GArray) list = g_array_new (FALSE, FALSE, sizeof (guint));
	guint             i;

	g_return_val_if_fail (LRG_IS_CIRCUIT (self), NULL);
	g_return_val_if_fail (n_parts != NULL, NULL);

	for (i = 1; i < self->parts->len; i++)
	{
		const guint id = ID (PART (self, i)->serial, i);

		if (PART (self, i)->used)
			g_array_append_val (list, id);
	}
	*n_parts = list->len;
	return (guint *) (gpointer) g_array_free (g_steal_pointer (&list), FALSE);
}

/* ==========================================================================
 * Using
 * ========================================================================== */

gboolean
lrg_circuit_set_closed (LrgCircuit *self,
                        guint       part,
                        gboolean    closed)
{
	Part *it;

	g_return_val_if_fail (LRG_IS_CIRCUIT (self), FALSE);

	it = find_part (self, part);
	if (it == NULL || (closed && it->broken))
		return FALSE;
	if (it->closed != !!closed)
	{
		it->closed = !!closed;
		/* a breaker that is thrown again has cooled enough to stay in */
		if (closed)
			it->worn = it->is.kind == LRG_CIRCUIT_KIND_LAMP ? it->worn : 0.0;
		touch (self, it, TRUE);
	}
	return TRUE;
}

gboolean
lrg_circuit_set_volts (LrgCircuit *self,
                       guint       part,
                       gdouble     volts)
{
	Part *it;

	g_return_val_if_fail (LRG_IS_CIRCUIT (self), FALSE);

	it = find_part (self, part);
	if (it == NULL || it->is.kind != LRG_CIRCUIT_KIND_SOURCE || !is_least (volts, -1e12))
		return FALSE;
	if (it->is.volts != volts)
	{
		it->is.volts = volts;
		touch (self, it, FALSE);
	}
	return TRUE;
}

gboolean
lrg_circuit_set_ohms (LrgCircuit *self,
                      guint       part,
                      gdouble     ohms)
{
	Part *it;

	g_return_val_if_fail (LRG_IS_CIRCUIT (self), FALSE);

	it = find_part (self, part);
	if (it == NULL || it->is.kind == LRG_CIRCUIT_KIND_LAMP || it->is.kind == LRG_CIRCUIT_KIND_LOAD || !(ohms >= 0.0))
		return FALSE;
	if (it->is.ohms != ohms)
	{
		it->is.ohms = it->ohms = ohms;
		touch (self, it, TRUE);
	}
	return TRUE;
}

gboolean
lrg_circuit_set_watts (LrgCircuit *self,
                       guint       part,
                       gdouble     watts)
{
	Part *it;

	g_return_val_if_fail (LRG_IS_CIRCUIT (self), FALSE);

	it = find_part (self, part);
	if (it == NULL || it->is.kind != LRG_CIRCUIT_KIND_LOAD || !is_least (watts, 0.0))
		return FALSE;
	if (it->is.watts != watts)
	{
		it->is.watts = watts;
		touch (self, it, TRUE);
	}
	return TRUE;
}

gboolean
lrg_circuit_renew (LrgCircuit *self,
                   guint       part)
{
	Part *it;

	g_return_val_if_fail (LRG_IS_CIRCUIT (self), FALSE);

	it = find_part (self, part);
	if (it == NULL || (it->is.kind != LRG_CIRCUIT_KIND_FUSE && it->is.kind != LRG_CIRCUIT_KIND_LAMP && it->is.kind != LRG_CIRCUIT_KIND_BATTERY))
		return FALSE;
	it->is.level = it->is.kind == LRG_CIRCUIT_KIND_BATTERY ? 1.0 : 0.0;
	make_new (it);
	it->closed = TRUE;
	touch (self, it, TRUE);
	return TRUE;
}

gboolean
_lrg_circuit_put (LrgCircuit              *self,
                  guint                    part,
                  const LrgCircuitReading *state)
{
	Part *it = find_part (self, part);

	if (it == NULL || !(state->worn >= 0.0 && state->worn <= 1.0) || !(state->level >= 0.0 && state->level <= 1.0) || (state->closed && state->broken) ||
	    (state->broken && it->is.kind != LRG_CIRCUIT_KIND_FUSE && it->is.kind != LRG_CIRCUIT_KIND_LAMP))
		return FALSE;
	if (it->is.kind == LRG_CIRCUIT_KIND_BATTERY)
		it->is.level = state->level;
	make_new (it);
	if (it->is.kind == LRG_CIRCUIT_KIND_LAMP && state->kelvin >= 293.15 && state->kelvin < 1e4)
	{
		it->kelvin = state->kelvin;
		it->ohms = it->is.volts * it->is.volts / it->is.watts * _lrg_circuit_filament_ohms (it->kelvin);
	}
	it->worn = state->worn;
	it->broken = state->broken;
	it->closed = state->closed;
	touch (self, it, TRUE);
	return TRUE;
}

void
_lrg_circuit_set_worn (LrgCircuit *self,
                       guint       part,
                       gdouble     worn)
{
	Part *it = find_part (self, part);

	if (it != NULL && worn >= 0.0 && worn <= 1.0)
		it->worn = worn;
}

void
_lrg_circuit_set_told (LrgCircuit *self,
                       gboolean    told)
{
	self->told = told;
}

/* ==========================================================================
 * Time
 * ========================================================================== */

/* Adds what goes through a fuse or a breaker in @seconds to what it has borne;
 * TRUE when that is enough to open it.  At a steady current it opens when its curve
 * says so; at one that changes each second counts by its share (Miner). */
static gboolean
wear (Part    *part,
      gdouble  takes,
      gdouble  seconds)
{
	if (isinf (takes))
	{
		part->worn = part->worn < 1e-6 ? 0.0 : part->worn / (1.0 + seconds / COOLS);
		return FALSE;
	}
	part->worn = MIN (part->worn + seconds / takes, 1.0);
	return part->worn >= 1.0;
}

static gdouble
heat_of (const Part *part,
         gdouble     seconds)
{
	return part->off || part->g <= 0.0 ? 0.0 : part->amps * part->amps / part->g * seconds;
}

static gboolean
step_part (LrgCircuit *self,
           Part       *part,
           gdouble     seconds)
{
	const gdouble volts = volts_across (self, part);
	const gdouble amps = part->amps;
	const gdouble heat = heat_of (part, seconds);

	switch (part->is.kind)
	{
	case LRG_CIRCUIT_KIND_RESISTOR:
	case LRG_CIRCUIT_KIND_SWITCH:
		/* find_heats() has done with them */
		return FALSE;
	case LRG_CIRCUIT_KIND_SOURCE:
		self->ledger.heat += heat;
		self->ledger.given -= part->is.volts * amps * seconds;
		return FALSE;
	case LRG_CIRCUIT_KIND_ONE_WAY:
		self->ledger.heat += volts * amps * seconds;
		return FALSE;
	case LRG_CIRCUIT_KIND_BATTERY:
		{
			const gdouble in = part->emf * amps * seconds;
			const gdouble was = part->is.level;
			gdouble       emf;

			self->ledger.heat += heat;
			if (in < 0.0)
				self->ledger.given -= in;
			else
			{
				self->ledger.stored += CHARGES * in;
				self->ledger.heat += (1.0 - CHARGES) * in;
			}
			part->is.level = CLAMP (was + (in < 0.0 ? in : CHARGES * in) / (3600.0 * part->is.watt_hours), 0.0, 1.0);
			emf = part->is.volts * _lrg_circuit_battery_volts (part->is.level);
			/* what makes no difference to anybody costs nothing */
			if (fabs (emf - part->emf) > 1e-5 * part->is.volts || (part->is.level != was && (part->is.level <= 0.0 || part->is.level >= 1.0)) ||
			    (part->is.level != was && (was <= 0.0 || was >= 1.0)))
			{
				part->emf = emf;
				touch (self, part, FALSE);
			}
			return FALSE;
		}
	case LRG_CIRCUIT_KIND_FUSE:
	case LRG_CIRCUIT_KIND_BREAKER:
		self->ledger.heat += heat;
		if (!part->closed)
		{
			part->worn = part->broken ? part->worn : 0.0;
			return FALSE;
		}
		if (self->told || (part->worn == 0.0 && fabs (amps) <= 1.13 * part->is.amps))
			return FALSE;
		if (!wear (part, lrg_circuit_get_trip_time (part->is.curve, part->is.amps, amps), seconds))
			return FALSE;
		part->broken = part->is.kind == LRG_CIRCUIT_KIND_FUSE;
		part->closed = FALSE;
		touch (self, part, TRUE);
		return TRUE;
	case LRG_CIRCUIT_KIND_RESIDUAL:
		self->ledger.heat += heat + (part->g2 > 0.0 ? part->amps2 * part->amps2 / part->g2 * seconds : 0.0);
		if (!part->closed || self->told || (part->worn == 0.0 && fabs (amps + part->amps2) < 0.75 * part->is.amps))
			return FALSE;
		if (!wear (part, lrg_circuit_get_residual_time (part->is.amps, amps + part->amps2), seconds))
			return FALSE;
		part->closed = FALSE;
		touch (self, part, TRUE);
		return TRUE;
	case LRG_CIRCUIT_KIND_TRANSFORMER:
		{
			const gdouble across = part->g * volts * volts;
			const gdouble second = part->g2 > 0.0 ? part->amps2 * part->amps2 / part->g2 : 0.0;
			const gdouble through = part->gu > 0.0 ? part->amps2 * part->amps2 / part->gu : 0.0;

			self->ledger.heat += (across + second + through) * seconds;
			return FALSE;
		}
	case LRG_CIRCUIT_KIND_LAMP:
		{
			const gdouble share = part->closed ? volts / part->is.volts : 0.0;
			const gdouble was = part->kelvin;
			gdouble       ohms;

			self->ledger.used += volts * amps * seconds;
			if (part->broken && was <= 293.151)
				return FALSE;
			if (seconds != part->calm_seconds || share != part->calm_share || was != part->calm_kelvin || seconds == 0.0)
				part->kelvin = _lrg_circuit_filament_step (was, share, seconds);
			if (fabs (part->kelvin - was) < 1e-4)
			{
				part->kelvin = was;
				part->calm_kelvin = was;
				part->calm_share = share;
				part->calm_seconds = seconds;
			}
			else
			{
				ohms = part->is.volts * part->is.volts / part->is.watts * _lrg_circuit_filament_ohms (part->kelvin);
				if (fabs (ohms - part->ohms) > 1e-5 * part->ohms)
				{
					part->ohms = ohms;
					touch (self, part, TRUE);
				}
			}
			/* 1000 hours at its own volts, and V^-13 (the usual rule of makers): at one
			 * and a half times them five hours, at twice them seven minutes */
			if (part->broken || self->told || fabs (share) < 0.5)
				return FALSE;
			{
				const gdouble s2 = share * share;
				const gdouble s4 = s2 * s2;

				part->worn = MIN (part->worn + s4 * s4 * s4 * fabs (share) * seconds / 3.6e6, 1.0);
			}
			if (part->worn < 1.0)
				return FALSE;
			part->broken = TRUE;
			part->closed = FALSE;
			touch (self, part, TRUE);
			return TRUE;
		}
	case LRG_CIRCUIT_KIND_LOAD:
	default:
		{
			const gdouble all = volts * amps * seconds;

			self->ledger.used += factor_of (part) * all;
			/* what only goes to and fro was not given */
			self->ledger.given -= (1.0 - factor_of (part)) * all;
			return FALSE;
		}
	}
}

/* Most parts only turn into heat what goes through them: that is reckoned once for all
 * steps until a current changes. */
static void
find_heats (LrgCircuit *self,
            gdouble     seconds)
{
	guint i;

	g_array_set_size (self->heats, self->parts->len);
	for (i = 1; i < self->parts->len; i++)
	{
		const Part *part = PART (self, i);
		Heat       *heat = &g_array_index (self->heats, Heat, i);

		heat->plain = !part->used || part->is.kind == LRG_CIRCUIT_KIND_RESISTOR || part->is.kind == LRG_CIRCUIT_KIND_SWITCH;
		heat->joules = heat->plain && part->used ? heat_of (part, seconds) : 0.0;
	}
	self->heats_for = seconds;
	self->heats_known = TRUE;
}

void
lrg_circuit_step (LrgCircuit *self,
                  gdouble     seconds)
{
	g_autoptr(GArray) opened = NULL;
	guint             i;

	g_return_if_fail (LRG_IS_CIRCUIT (self));
	g_return_if_fail (isfinite (seconds) && seconds >= 0.0);

	(void) lrg_circuit_solve (self);
	if (!self->heats_known || self->heats_for != seconds)
		find_heats (self, seconds);
	for (i = 1; i < self->parts->len; i++)
	{
		const Heat *heat = &g_array_index (self->heats, Heat, i);
		Part       *part;
		guint       id;

		if (heat->plain)
		{
			self->ledger.heat += heat->joules;
			continue;
		}
		part = PART (self, i);
		id = ID (part->serial, i);
		if (!step_part (self, part, seconds))
			continue;
		if (opened == NULL)
			opened = g_array_new (FALSE, FALSE, sizeof (guint));
		g_array_append_val (opened, id);
	}
	if (opened == NULL)
		return;
	/* now whoever hears of it may change anything */
	g_object_ref (self);
	for (i = 0; i < opened->len; i++)
		if (find_part (self, g_array_index (opened, guint, i)) != NULL)
			g_signal_emit (self, signals[SIGNAL_OPENED], 0, g_array_index (opened, guint, i));
	g_object_unref (self);
}

/* ==========================================================================
 * Reading
 * ========================================================================== */

gdouble
lrg_circuit_get_volts (LrgCircuit *self,
                       guint       node,
                       guint       against)
{
	const Node *a;
	const Node *b;

	g_return_val_if_fail (LRG_IS_CIRCUIT (self), 0.0);

	(void) lrg_circuit_solve (self);
	a = find_node (self, node);
	b = find_node (self, against);
	return a != NULL && b != NULL && a->root == b->root ? a->volts - b->volts : 0.0;
}

gboolean
lrg_circuit_are_joined (LrgCircuit *self,
                        guint       a,
                        guint       b)
{
	g_return_val_if_fail (LRG_IS_CIRCUIT (self), FALSE);

	(void) lrg_circuit_solve (self);
	return find_node (self, a) != NULL && find_node (self, b) != NULL && find_node (self, a)->root == find_node (self, b)->root;
}

gdouble
lrg_circuit_get_hertz (LrgCircuit *self,
                       guint       node)
{
	g_return_val_if_fail (LRG_IS_CIRCUIT (self), 0.0);

	(void) lrg_circuit_solve (self);
	return find_node (self, node) != NULL ? find_node (self, node)->hertz : 0.0;
}

/* Whether a current out of one end of @part finds a way to the other, but through it. */
static gboolean
has_way_round (LrgCircuit *self,
               Island     *island,
               const Part *around)
{
	g_autofree guint *up = g_new (guint, self->nodes->len);
	guint             ends[4];
	guint             i;

	up[0] = 0;
	for (i = 0; i < island->n; i++)
		up[island->nodes[i]] = island->nodes[i];
	for (i = 0; i < island->n_parts; i++)
	{
		const Part *part = PART (self, island->parts[i]);

		if (part == around || !part->closed || part->off || !(part->g > 0.0 || part->is.kind == LRG_CIRCUIT_KIND_TRANSFORMER))
			continue;
		get_ends (part, ends);
		join (up, ends[0], ends[1]);
		if (count_ends (part->is.kind) == 4)
			join (up, ends[2], ends[3]);
	}
	get_ends (around, ends);
	return find_root (up, ends[0]) == find_root (up, ends[1]);
}

gboolean
lrg_circuit_get_supply (LrgCircuit *self,
                        guint       part,
                        gdouble    *volts,
                        gdouble    *ohms)
{
	const Part *it;
	Island     *island;
	guint       ends[4];
	gdouble     all;
	gdouble     rest;

	g_return_val_if_fail (LRG_IS_CIRCUIT (self), FALSE);
	g_return_val_if_fail (volts != NULL && ohms != NULL, FALSE);

	*volts = 0.0;
	*ohms = INFINITY;
	(void) lrg_circuit_solve (self);
	it = find_part (self, part);
	if (it == NULL || it->is.kind != LRG_CIRCUIT_KIND_SOURCE)
		return FALSE;
	island = island_of (self, it);
	if (island == NULL || !it->closed || !(it->g > 0.0))
		return TRUE;
	/* one ampere through all of it, the part included; then the part is taken off */
	get_ends (it, ends);
	memset (island->right, 0, sizeof (gdouble) * island->n);
	if (ends[0] != 0)
		island->right[NODE (self, ends[0])->place] = 1.0;
	if (ends[1] != 0)
		island->right[NODE (self, ends[1])->place] = -1.0;
	_lrg_sparse_solve (island->sparse, island->right, island->out);
	all = (ends[0] != 0 ? island->out[NODE (self, ends[0])->place] : 0.0) - (ends[1] != 0 ? island->out[NODE (self, ends[1])->place] : 0.0);
	rest = 1.0 / all - it->g;
	if (!isfinite (rest) || rest <= 1e-7 * it->g)
		return TRUE;
	/* where parts of 1e-5 and 1e8 ohms meet, rounding leaves more than that of nothing */
	if (rest <= 1e-3 * it->g && !has_way_round (self, island, it))
		return TRUE;
	*ohms = 1.0 / rest;
	*volts = volts_across (self, it) + *ohms * it->amps;
	return TRUE;
}

gdouble
_lrg_circuit_get_watts (LrgCircuit *self,
                        guint       part)
{
	const Part *it;

	(void) lrg_circuit_solve (self);
	it = find_part (self, part);
	return it != NULL ? (are_ends_joined (self, it) ? volts_across (self, it) : 0.0) * it->amps : 0.0;
}

gboolean
_lrg_circuit_get_closed (LrgCircuit *self,
                         guint       part,
                         gboolean   *closed,
                         gboolean   *broken)
{
	const Part *it = find_part (self, part);

	if (it == NULL)
		return FALSE;
	*closed = it->closed;
	*broken = it->broken;
	return TRUE;
}

gboolean
lrg_circuit_read (LrgCircuit        *self,
                  guint              part,
                  LrgCircuitReading *reading)
{
	const Part *it;

	g_return_val_if_fail (LRG_IS_CIRCUIT (self), FALSE);
	g_return_val_if_fail (reading != NULL, FALSE);

	(void) lrg_circuit_solve (self);
	memset (reading, 0, sizeof *reading);
	it = find_part (self, part);
	if (it == NULL)
		return FALSE;
	reading->volts = are_ends_joined (self, it) ? volts_across (self, it) : 0.0;
	reading->amps = it->amps;
	reading->second_amps = it->amps2;
	reading->watts = reading->volts * it->amps;
	if (count_ends (it->is.kind) == 4)
	{
		guint ends[4];

		get_ends (it, ends);
		reading->watts += ((ends[2] != 0 ? NODE (self, ends[2])->volts : 0.0) - (ends[3] != 0 ? NODE (self, ends[3])->volts : 0.0)) * it->amps2;
	}
	reading->volt_amps = fabs (reading->volts * it->amps);
	if (it->is.kind == LRG_CIRCUIT_KIND_LOAD)
		reading->watts *= factor_of (it);
	else if (it->is.kind == LRG_CIRCUIT_KIND_SOURCE && island_of (self, it) != NULL && reading->watts < 0.0)
		reading->watts *= island_of (self, it)->real;
	reading->closed = it->closed;
	reading->broken = it->broken;
	reading->level = it->is.level;
	reading->kelvin = it->kelvin;
	reading->worn = it->worn;
	return TRUE;
}

void
lrg_circuit_get_ledger (LrgCircuit       *self,
                        LrgCircuitLedger *ledger)
{
	g_return_if_fail (LRG_IS_CIRCUIT (self));
	g_return_if_fail (ledger != NULL);
	*ledger = self->ledger;
}

void
lrg_circuit_get_work (LrgCircuit *self,
                      guint64    *orders,
                      guint64    *factorisations,
                      guint64    *solutions)
{
	g_return_if_fail (LRG_IS_CIRCUIT (self));

	if (orders != NULL)
		*orders = self->orders;
	if (factorisations != NULL)
		*factorisations = self->factorisations;
	if (solutions != NULL)
		*solutions = self->solutions;
}

/* ==========================================================================
 * LrgSimStateful
 * ========================================================================== */

static const gchar *
lrg_circuit_get_state_id (LrgSimStateful *stateful)
{
	return "circuit";
}

static void
lrg_circuit_save_state (LrgSimStateful *stateful,
                        LrgStateBuffer *buffer)
{
	LrgCircuit *self = LRG_CIRCUIT (stateful);
	guint       i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->nodes->len);
	lrg_state_buffer_write_uint32 (buffer, self->parts->len);
	for (i = 1; i < self->nodes->len; i++)
		lrg_state_buffer_write_uint32 (buffer, NODE (self, i)->serial << 1 | (NODE (self, i)->used ? 1u : 0u));
	for (i = 1; i < self->parts->len; i++)
	{
		const Part *part = PART (self, i);

		lrg_state_buffer_write_uint32 (buffer, part->serial << 1 | (part->used ? 1u : 0u));
		if (!part->used)
			continue;
		lrg_state_buffer_write_uint8 (buffer, (guint8) part->is.kind);
		lrg_state_buffer_write_uint8 (buffer, (guint8) part->is.curve);
		lrg_state_buffer_write_uint8 (buffer, (guint8) ((part->closed ? 1 : 0) | (part->broken ? 2 : 0)));
		lrg_state_buffer_write_uint32 (buffer, part->is.a);
		lrg_state_buffer_write_uint32 (buffer, part->is.b);
		lrg_state_buffer_write_uint32 (buffer, part->is.c);
		lrg_state_buffer_write_uint32 (buffer, part->is.d);
		lrg_state_buffer_write_double (buffer, part->is.ohms);
		lrg_state_buffer_write_double (buffer, part->is.volts);
		lrg_state_buffer_write_double (buffer, part->is.amps);
		lrg_state_buffer_write_double (buffer, part->is.watts);
		lrg_state_buffer_write_double (buffer, part->is.power_factor);
		lrg_state_buffer_write_double (buffer, part->is.hertz);
		lrg_state_buffer_write_double (buffer, part->is.ratio);
		lrg_state_buffer_write_double (buffer, part->is.watt_hours);
		lrg_state_buffer_write_double (buffer, part->is.level);
		lrg_state_buffer_write_double (buffer, part->worn);
		lrg_state_buffer_write_double (buffer, part->kelvin);
		lrg_state_buffer_write_double (buffer, part->ohms);
		lrg_state_buffer_write_double (buffer, part->emf);
	}
	lrg_state_buffer_write_double (buffer, self->ledger.given);
	lrg_state_buffer_write_double (buffer, self->ledger.stored);
	lrg_state_buffer_write_double (buffer, self->ledger.heat);
	lrg_state_buffer_write_double (buffer, self->ledger.used);
}

/* Whether what was read is something that a circuit can be in. */
static gboolean
is_part_sane (GArray     *nodes,
              const Part *part)
{
	const guint ends[4] = { part->is.a, part->is.b, part->is.c, part->is.d };
	guint       k;

	if (find_fault (&part->is) != NULL || !(part->worn >= 0.0 && part->worn <= 1.0) || !is_least (part->kelvin, 0.0) || !(part->ohms >= 0.0) ||
	    !(fabs (part->emf) <= 1e12))
		return FALSE;
	for (k = 0; k < count_ends (part->is.kind); k++)
	{
		const Node *node = SLOT (ends[k]) < nodes->len ? &g_array_index (nodes, Node, SLOT (ends[k])) : NULL;

		if (node == NULL || !node->used || ID (node->serial, SLOT (ends[k])) != ends[k] || (k % 2 == 1 && ends[k] == ends[k - 1]))
			return FALSE;
	}
	return !(part->closed && part->broken);
}

static gboolean
lrg_circuit_load_state (LrgSimStateful  *stateful,
                        LrgStateBuffer  *buffer,
                        GError         **error)
{
	LrgCircuit       *self = LRG_CIRCUIT (stateful);
	const guint32     version = lrg_state_buffer_read_uint32 (buffer);
	const guint32     n_nodes = lrg_state_buffer_read_uint32 (buffer);
	const guint32     n_parts = lrg_state_buffer_read_uint32 (buffer);
	g_autoptr(GArray) nodes = g_array_new (FALSE, TRUE, sizeof (Node));
	g_autoptr(GArray) parts = g_array_new (FALSE, TRUE, sizeof (Part));
	LrgCircuitLedger  ledger;
	gboolean          sane;
	guint             i;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	/* each takes four bytes at least, so nobody can ask for more than he brings */
	sane = version == STATE_VERSION && n_nodes >= 1 && n_parts >= 1 && n_nodes <= LRG_CIRCUIT_MAX_NODES + 1 &&
	       n_parts <= LRG_CIRCUIT_MAX_NODES + 1 && 4 * ((gsize) n_nodes + n_parts - 2) <= lrg_state_buffer_get_remaining (buffer);
	if (sane)
	{
		g_array_set_size (nodes, n_nodes);
		g_array_set_size (parts, n_parts);
		g_array_index (nodes, Node, 0).used = TRUE;
	}
	for (i = 1; sane && i < n_nodes; i++)
	{
		const guint32 it = lrg_state_buffer_read_uint32 (buffer);

		g_array_index (nodes, Node, i).used = it & 1u;
		g_array_index (nodes, Node, i).serial = it >> 1;
		g_array_index (nodes, Node, i).root = i;
		sane = it >> 1 <= 0xffffu;
	}
	for (i = 1; sane && i < n_parts; i++)
	{
		Part         *part = &g_array_index (parts, Part, i);
		const guint32 it = lrg_state_buffer_read_uint32 (buffer);
		guint8        flags;

		part->used = it & 1u;
		part->serial = it >> 1;
		sane = it >> 1 <= 0xffffu;
		if (!part->used)
			continue;
		part->is.kind = (LrgCircuitKind) lrg_state_buffer_read_uint8 (buffer);
		part->is.curve = (LrgCircuitCurve) lrg_state_buffer_read_uint8 (buffer);
		flags = lrg_state_buffer_read_uint8 (buffer);
		part->closed = (flags & 1u) != 0;
		part->broken = (flags & 2u) != 0;
		part->is.a = lrg_state_buffer_read_uint32 (buffer);
		part->is.b = lrg_state_buffer_read_uint32 (buffer);
		part->is.c = lrg_state_buffer_read_uint32 (buffer);
		part->is.d = lrg_state_buffer_read_uint32 (buffer);
		part->is.ohms = lrg_state_buffer_read_double (buffer);
		part->is.volts = lrg_state_buffer_read_double (buffer);
		part->is.amps = lrg_state_buffer_read_double (buffer);
		part->is.watts = lrg_state_buffer_read_double (buffer);
		part->is.power_factor = lrg_state_buffer_read_double (buffer);
		part->is.hertz = lrg_state_buffer_read_double (buffer);
		part->is.ratio = lrg_state_buffer_read_double (buffer);
		part->is.watt_hours = lrg_state_buffer_read_double (buffer);
		part->is.level = lrg_state_buffer_read_double (buffer);
		part->worn = lrg_state_buffer_read_double (buffer);
		part->kelvin = lrg_state_buffer_read_double (buffer);
		part->ohms = lrg_state_buffer_read_double (buffer);
		part->emf = lrg_state_buffer_read_double (buffer);
		part->is.open = !part->closed;
		sane = sane && flags <= 3u && is_part_sane (nodes, part);
	}
	ledger.given = lrg_state_buffer_read_double (buffer);
	ledger.stored = lrg_state_buffer_read_double (buffer);
	ledger.heat = lrg_state_buffer_read_double (buffer);
	ledger.used = lrg_state_buffer_read_double (buffer);
	if (sane && !lrg_state_buffer_check (buffer, error))
		return FALSE;
	/* so much that the next step adds nothing to it, or runs over, was never reckoned */
	if (!sane || !(fabs (ledger.given) <= 1e60) || !(fabs (ledger.stored) <= 1e60) || !(fabs (ledger.heat) <= 1e60) || !(fabs (ledger.used) <= 1e60))
	{
		g_set_error (error, LRG_CIRCUIT_ERROR, LRG_CIRCUIT_ERROR_STATE, "The state of a circuit is damaged, or of version %u and not %u",
		             version, STATE_VERSION);
		return FALSE;
	}
	g_ptr_array_set_size (self->islands, 0);
	g_array_unref (self->nodes);
	g_array_unref (self->parts);
	self->nodes = g_steal_pointer (&nodes);
	self->parts = g_steal_pointer (&parts);
	self->free_node = self->free_part = 1;
	self->ledger = ledger;
	self->loose = self->dirty = TRUE;
	return TRUE;
}

static void
lrg_circuit_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_circuit_get_state_id;
	iface->save_state = lrg_circuit_save_state;
	iface->load_state = lrg_circuit_load_state;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_circuit_finalize (GObject *object)
{
	LrgCircuit *self = LRG_CIRCUIT (object);

	g_ptr_array_unref (self->islands);
	g_array_unref (self->heats);
	g_array_unref (self->nodes);
	g_array_unref (self->parts);
	G_OBJECT_CLASS (lrg_circuit_parent_class)->finalize (object);
}

static void
lrg_circuit_class_init (LrgCircuitClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_circuit_finalize;

	/**
	 * LrgCircuit::opened:
	 * @self: the circuit
	 * @part: the number of the part
	 *
	 * A fuse has melted, a breaker or a residual-current device has opened, or a
	 * lamp has burnt out. Emitted by lrg_circuit_step() after all of the step is
	 * done; anything may be changed in a handler.
	 *
	 * Since: 0.42
	 */
	signals[SIGNAL_OPENED] = g_signal_new ("opened", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
}

static void
lrg_circuit_init (LrgCircuit *self)
{
	self->nodes = g_array_new (FALSE, TRUE, sizeof (Node));
	self->parts = g_array_new (FALSE, TRUE, sizeof (Part));
	self->islands = g_ptr_array_new_with_free_func (island_free);
	self->heats = g_array_new (FALSE, TRUE, sizeof (Heat));
	/* the earth, and a part that nothing is */
	g_array_set_size (self->nodes, 1);
	g_array_set_size (self->parts, 1);
	NODE (self, 0)->used = TRUE;
	self->free_node = self->free_part = 1;
	self->settled = TRUE;
}

LrgCircuit *
lrg_circuit_new (void)
{
	return g_object_new (LRG_TYPE_CIRCUIT, NULL);
}
