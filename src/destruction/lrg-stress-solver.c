/* lrg-stress-solver.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgStressSolver: a static impulse solver over a bond graph.
 *
 * Every present, unanchored node gets the velocity its weight and
 * external load would give it in one second (v0 = g + F / m); anchored
 * nodes have infinite mass. Each bond is a rigid joint at its centroid:
 * it carries a linear impulse (3 rows: the relative velocity of the two
 * bodies at the centroid) and an angular one (3 rows: their relative
 * spin). The bond impulses x that leave every node at rest solve
 *
 *     J M^-1 J^T x = -J v0        (A x = b)
 *
 * with J the bonds' Jacobian. A is symmetric positive semi-definite;
 * preconditioned conjugate gradients (block Jacobi: the inverse of each
 * bond's own 3x3 + 3x3 block, which is what a Gauss-Seidel step would
 * use) solve it in a few dozen iterations where Gauss-Seidel sweeps
 * would take thousands on a chain of bonds. One second of impulse is the
 * static force. The impulses start the next solve (warm starting).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-destructible-private.h"
#include "lrg-stress-solver.h"
#include "lrg-destruction-types.h"

#define STATE_MAGIC (0x4c525353u)   /* "LRSS" */

typedef struct
{
	gdouble  x[3];
	gdouble  rest_x[3];       /* as added: reset () puts it back */
	gdouble  inv_mass;        /* 0 = anchored or removed */
	gdouble  inv_inertia;
	gdouble  mass;
	gdouble  inertia;
	gdouble  force[3];
	gboolean anchored;
	gboolean removed;
	guint    island;
} Node;

typedef struct
{
	guint    a;
	guint    b;
	gdouble  c[3];
	gdouble  n[3];
	gdouble  rest_c[3];
	gdouble  rest_n[3];
	gdouble  area;
	gdouble  tensile;
	gdouble  compressive;
	gdouble  shear;
	gboolean broken;
	gboolean held;            /* by joints: not judged here */
	gdouble  j[3];            /* accumulated linear impulse on b */
	gdouble  l[3];            /* accumulated angular impulse on b */
	gdouble  load;
	gdouble  tension;
	gdouble  compression;
	gdouble  shear_stress;
} Bond;

struct _LrgStressSolver
{
	GObject  parent_instance;

	GArray  *nodes;           /* Node */
	GArray  *bonds;           /* Bond */
	GArray  *island_support;  /* gboolean per island */
	gdouble  gravity[3];
	guint    iterations;
	gdouble  strength_scale;
	guint    max_breaks;
	/* TRUE while the cached stress of some whole bond may differ from
	 * what bond_stress() gives for its present impulse, frame and the
	 * present strength scale: a frame or the scale changed after the
	 * last solve. Loading a state recomputes every whole bond's stress,
	 * and so do the calls that put nodes and bonds back
	 * (refresh_stale_stress()), which must leave what a load leaves. */
	gboolean stress_stale;
};

enum
{
	PROP_0,
	PROP_ITERATIONS,
	PROP_STRENGTH_SCALE,
	PROP_MAX_BREAKS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

G_DEFINE_FINAL_TYPE (LrgStressSolver, lrg_stress_solver, G_TYPE_OBJECT)

/* ==========================================================================
 * Small vector helpers
 * ========================================================================== */

static void
cross3 (const gdouble *a,
        const gdouble *b,
        gdouble       *out)
{
	gdouble x = a[1] * b[2] - a[2] * b[1];
	gdouble y = a[2] * b[0] - a[0] * b[2];
	gdouble z = a[0] * b[1] - a[1] * b[0];

	out[0] = x;
	out[1] = y;
	out[2] = z;
}

static gdouble
dot3 (const gdouble *a,
      const gdouble *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static gboolean
finite3 (const gdouble *v)
{
	return isfinite (v[0]) && isfinite (v[1]) && isfinite (v[2]);
}

/* invert3:
 * Inverts the 3x3 row-major @m into @out. FALSE when singular. */
static gboolean
invert3 (const gdouble *m,
         gdouble       *out)
{
	gdouble c00 = m[4] * m[8] - m[5] * m[7];
	gdouble c01 = m[5] * m[6] - m[3] * m[8];
	gdouble c02 = m[3] * m[7] - m[4] * m[6];
	gdouble det = m[0] * c00 + m[1] * c01 + m[2] * c02;

	if (!(fabs (det) > 1.0e-300))
		return FALSE;
	out[0] = c00 / det;
	out[1] = (m[2] * m[7] - m[1] * m[8]) / det;
	out[2] = (m[1] * m[5] - m[2] * m[4]) / det;
	out[3] = c01 / det;
	out[4] = (m[0] * m[8] - m[2] * m[6]) / det;
	out[5] = (m[2] * m[3] - m[0] * m[5]) / det;
	out[6] = c02 / det;
	out[7] = (m[1] * m[6] - m[0] * m[7]) / det;
	out[8] = (m[0] * m[4] - m[1] * m[3]) / det;
	return TRUE;
}

/* add_skew_term:
 * Adds w (|r|² I - r rᵀ) to the row-major @k: the effective-mass term of
 * a lever @r on a body of inverse inertia @w. */
static void
add_skew_term (gdouble       *k,
               const gdouble *r,
               gdouble        w)
{
	gdouble rr = dot3 (r, r);
	guint   i;
	guint   j;

	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++)
			k[3 * i + j] += w * ((i == j ? rr : 0.0) - r[i] * r[j]);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_stress_solver_finalize (GObject *object)
{
	LrgStressSolver *self = LRG_STRESS_SOLVER (object);

	g_clear_pointer (&self->nodes, g_array_unref);
	g_clear_pointer (&self->bonds, g_array_unref);
	g_clear_pointer (&self->island_support, g_array_unref);
	G_OBJECT_CLASS (lrg_stress_solver_parent_class)->finalize (object);
}

static void
lrg_stress_solver_get_property (GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
	LrgStressSolver *self = LRG_STRESS_SOLVER (object);

	switch (prop_id)
	{
	case PROP_ITERATIONS:
		g_value_set_uint (value, self->iterations);
		break;
	case PROP_STRENGTH_SCALE:
		g_value_set_double (value, self->strength_scale);
		break;
	case PROP_MAX_BREAKS:
		g_value_set_uint (value, self->max_breaks);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_stress_solver_set_property (GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
	LrgStressSolver *self = LRG_STRESS_SOLVER (object);

	switch (prop_id)
	{
	case PROP_ITERATIONS:
		self->iterations = g_value_get_uint (value);
		break;
	case PROP_STRENGTH_SCALE:
		if (self->strength_scale != g_value_get_double (value))
			self->stress_stale = TRUE;
		self->strength_scale = g_value_get_double (value);
		break;
	case PROP_MAX_BREAKS:
		self->max_breaks = g_value_get_uint (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_stress_solver_class_init (LrgStressSolverClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GParamFlags   rw = G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_stress_solver_finalize;
	object_class->get_property = lrg_stress_solver_get_property;
	object_class->set_property = lrg_stress_solver_set_property;

	/**
	 * LrgStressSolver:iterations:
	 *
	 * The most conjugate-gradient iterations per lrg_stress_solver_solve()
	 * (a solve stops earlier once converged). Warm starting carries the
	 * work across solves.
	 *
	 * Since: 0.16
	 */
	properties[PROP_ITERATIONS] =
		g_param_spec_uint ("iterations", NULL, NULL, 1, 100000, 32, rw);

	/**
	 * LrgStressSolver:strength-scale:
	 *
	 * Multiplies every bond strength. Real material strengths make real
	 * structures (a concrete wall carries its own weight many times
	 * over); games that want buildings to come down after a few hits
	 * lower it.
	 *
	 * Since: 0.16
	 */
	properties[PROP_STRENGTH_SCALE] =
		g_param_spec_double ("strength-scale", NULL, NULL, 1.0e-9, 1.0e9, 1.0, rw);

	/**
	 * LrgStressSolver:max-breaks:
	 *
	 * The most bonds lrg_stress_solver_break_overloaded() breaks in one
	 * call (0 = all overloaded bonds).
	 *
	 * Since: 0.16
	 */
	properties[PROP_MAX_BREAKS] =
		g_param_spec_uint ("max-breaks", NULL, NULL, 0, G_MAXUINT, 0, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_stress_solver_init (LrgStressSolver *self)
{
	self->nodes = g_array_new (FALSE, TRUE, sizeof (Node));
	self->bonds = g_array_new (FALSE, TRUE, sizeof (Bond));
	self->island_support = g_array_new (FALSE, TRUE, sizeof (gboolean));
	self->gravity[1] = -9.81;
	self->iterations = 32;
	self->strength_scale = 1.0;
}

LrgStressSolver *
lrg_stress_solver_new (void)
{
	return g_object_new (LRG_TYPE_STRESS_SOLVER, NULL);
}

void
lrg_stress_solver_clear (LrgStressSolver *self)
{
	g_return_if_fail (LRG_IS_STRESS_SOLVER (self));

	g_array_set_size (self->nodes, 0);
	g_array_set_size (self->bonds, 0);
	g_array_set_size (self->island_support, 0);
	self->stress_stale = FALSE;
}

/* ==========================================================================
 * Nodes
 * ========================================================================== */

/* node_refresh:
 * Recomputes a node's inverse mass and inertia from its flags. */
static void
node_refresh (Node *n)
{
	gboolean fixed = n->anchored || n->removed;

	n->inv_mass = fixed ? 0.0 : 1.0 / n->mass;
	n->inv_inertia = fixed ? 0.0 : 1.0 / n->inertia;
}

static Node *
get_node (LrgStressSolver *self,
          guint            node)
{
	return node < self->nodes->len ? &g_array_index (self->nodes, Node, node) : NULL;
}

guint
lrg_stress_solver_add_node (LrgStressSolver *self,
                            const gdouble   *position,
                            gdouble          mass,
                            gdouble          inertia,
                            gboolean         anchored)
{
	Node n;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), LRG_STRESS_SOLVER_NONE);
	g_return_val_if_fail (position != NULL, LRG_STRESS_SOLVER_NONE);

	if (!finite3 (position) || !(mass > 0.0) || !isfinite (mass) || !(inertia > 0.0) || !isfinite (inertia))
		return LRG_STRESS_SOLVER_NONE;
	memset (&n, 0, sizeof (n));
	memcpy (n.x, position, sizeof (n.x));
	memcpy (n.rest_x, position, sizeof (n.rest_x));
	n.mass = mass;
	n.inertia = inertia;
	n.anchored = anchored;
	node_refresh (&n);
	g_array_append_val (self->nodes, n);
	return self->nodes->len - 1;
}

guint
lrg_stress_solver_get_node_count (LrgStressSolver *self)
{
	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), 0);
	return self->nodes->len;
}

gboolean
lrg_stress_solver_get_node_position (LrgStressSolver *self,
                                     guint            node,
                                     gdouble         *out)
{
	Node *n;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	if ((n = get_node (self, node)) == NULL)
		return FALSE;
	memcpy (out, n->x, sizeof (n->x));
	return TRUE;
}

void
lrg_stress_solver_set_node_position (LrgStressSolver *self,
                                     guint            node,
                                     const gdouble   *position)
{
	Node *n;

	g_return_if_fail (LRG_IS_STRESS_SOLVER (self));
	g_return_if_fail (position != NULL);
	if ((n = get_node (self, node)) == NULL || !finite3 (position))
		return;
	memcpy (n->x, position, sizeof (n->x));
}

void
lrg_stress_solver_set_node_mass (LrgStressSolver *self,
                                 guint            node,
                                 gdouble          mass)
{
	Node *n;

	g_return_if_fail (LRG_IS_STRESS_SOLVER (self));
	if ((n = get_node (self, node)) == NULL || !(mass > 0.0) || !isfinite (mass))
		return;
	n->inertia *= mass / n->mass;
	n->mass = mass;
	node_refresh (n);
}

gdouble
lrg_stress_solver_get_node_mass (LrgStressSolver *self,
                                 guint            node)
{
	const Node *n;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), 0.0);
	n = get_node (self, node);
	return n != NULL ? n->mass : 0.0;
}

void
lrg_stress_solver_set_node_anchored (LrgStressSolver *self,
                                     guint            node,
                                     gboolean         anchored)
{
	Node *n;

	g_return_if_fail (LRG_IS_STRESS_SOLVER (self));
	if ((n = get_node (self, node)) == NULL)
		return;
	n->anchored = anchored;
	node_refresh (n);
}

gboolean
lrg_stress_solver_is_node_anchored (LrgStressSolver *self,
                                    guint            node)
{
	Node *n;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), FALSE);
	n = get_node (self, node);
	return n != NULL && n->anchored;
}

void
lrg_stress_solver_remove_node (LrgStressSolver *self,
                               guint            node)
{
	Node *n;
	guint i;

	g_return_if_fail (LRG_IS_STRESS_SOLVER (self));
	if ((n = get_node (self, node)) == NULL || n->removed)
		return;
	n->removed = TRUE;
	node_refresh (n);
	for (i = 0; i < self->bonds->len; i++)
	{
		Bond *b = &g_array_index (self->bonds, Bond, i);

		if (b->a == node || b->b == node)
			lrg_stress_solver_break_bond (self, i);
	}
}

gboolean
lrg_stress_solver_is_node_removed (LrgStressSolver *self,
                                   guint            node)
{
	Node *n;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), TRUE);
	n = get_node (self, node);
	return n == NULL || n->removed;
}

void
lrg_stress_solver_set_node_force (LrgStressSolver *self,
                                  guint            node,
                                  const gdouble   *force)
{
	Node *n;

	g_return_if_fail (LRG_IS_STRESS_SOLVER (self));
	g_return_if_fail (force != NULL);
	if ((n = get_node (self, node)) == NULL || !finite3 (force))
		return;
	memcpy (n->force, force, sizeof (n->force));
}

void
lrg_stress_solver_clear_forces (LrgStressSolver *self)
{
	guint i;

	g_return_if_fail (LRG_IS_STRESS_SOLVER (self));
	for (i = 0; i < self->nodes->len; i++)
		memset (g_array_index (self->nodes, Node, i).force, 0, 3 * sizeof (gdouble));
}

/* ==========================================================================
 * Bonds
 * ========================================================================== */

guint
lrg_stress_solver_add_bond (LrgStressSolver *self,
                            guint            a,
                            guint            b,
                            const gdouble   *centroid,
                            const gdouble   *normal,
                            gdouble          area,
                            gdouble          tensile,
                            gdouble          compressive,
                            gdouble          shear)
{
	Bond    bd;
	gdouble len;
	guint   k;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), LRG_STRESS_SOLVER_NONE);
	g_return_val_if_fail (centroid != NULL && normal != NULL, LRG_STRESS_SOLVER_NONE);

	if (a >= self->nodes->len || b >= self->nodes->len || a == b || !finite3 (centroid) || !finite3 (normal) ||
	    !(area > 0.0) || !isfinite (area) || !(tensile > 0.0) || !(compressive > 0.0) || !(shear > 0.0) ||
	    !isfinite (tensile) || !isfinite (compressive) || !isfinite (shear))
		return LRG_STRESS_SOLVER_NONE;

	memset (&bd, 0, sizeof (bd));
	bd.a = a;
	bd.b = b;
	memcpy (bd.c, centroid, sizeof (bd.c));
	memcpy (bd.n, normal, sizeof (bd.n));
	len = sqrt (dot3 (bd.n, bd.n));
	if (!(len > 1.0e-12))
	{
		/* the direction between the nodes */
		for (k = 0; k < 3; k++)
			bd.n[k] = g_array_index (self->nodes, Node, b).x[k] - g_array_index (self->nodes, Node, a).x[k];
		len = sqrt (dot3 (bd.n, bd.n));
		if (!(len > 1.0e-12))
			return LRG_STRESS_SOLVER_NONE;
	}
	for (k = 0; k < 3; k++)
		bd.n[k] /= len;
	memcpy (bd.rest_c, bd.c, sizeof (bd.rest_c));
	memcpy (bd.rest_n, bd.n, sizeof (bd.rest_n));
	bd.area = area;
	bd.tensile = tensile;
	bd.compressive = compressive;
	bd.shear = shear;
	bd.broken = g_array_index (self->nodes, Node, a).removed || g_array_index (self->nodes, Node, b).removed;
	g_array_append_val (self->bonds, bd);
	return self->bonds->len - 1;
}

void
lrg_stress_solver_set_bond_frame (LrgStressSolver *self,
                                  guint            bond,
                                  const gdouble   *centroid,
                                  const gdouble   *normal)
{
	Bond   *bd;
	gdouble len;
	guint   k;

	g_return_if_fail (LRG_IS_STRESS_SOLVER (self));
	g_return_if_fail (centroid != NULL && normal != NULL);
	if (bond >= self->bonds->len || !finite3 (centroid) || !finite3 (normal))
		return;
	len = sqrt (dot3 (normal, normal));
	if (!(len > 1.0e-12))
		return;
	bd = &g_array_index (self->bonds, Bond, bond);
	memcpy (bd->c, centroid, sizeof (bd->c));
	for (k = 0; k < 3; k++)
		bd->n[k] = normal[k] / len;
	/* a whole bond's stresses were worked out for its old normal */
	if (!bd->broken)
		self->stress_stale = TRUE;
}

gboolean
lrg_stress_solver_get_bond_frame (LrgStressSolver *self,
                                  guint            bond,
                                  gdouble         *centroid,
                                  gdouble         *normal,
                                  gdouble         *area)
{
	Bond *bd;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), FALSE);
	if (bond >= self->bonds->len)
		return FALSE;
	bd = &g_array_index (self->bonds, Bond, bond);
	if (centroid != NULL)
		memcpy (centroid, bd->c, sizeof (bd->c));
	if (normal != NULL)
		memcpy (normal, bd->n, sizeof (bd->n));
	if (area != NULL)
		*area = bd->area;
	return TRUE;
}

guint
lrg_stress_solver_get_bond_count (LrgStressSolver *self)
{
	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), 0);
	return self->bonds->len;
}

gboolean
lrg_stress_solver_get_bond_nodes (LrgStressSolver *self,
                                  guint            bond,
                                  guint           *a,
                                  guint           *b)
{
	Bond *bd;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), FALSE);
	if (bond >= self->bonds->len)
		return FALSE;
	bd = &g_array_index (self->bonds, Bond, bond);
	if (a != NULL)
		*a = bd->a;
	if (b != NULL)
		*b = bd->b;
	return TRUE;
}

gboolean
lrg_stress_solver_is_bond_broken (LrgStressSolver *self,
                                  guint            bond)
{
	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), TRUE);
	return bond >= self->bonds->len || g_array_index (self->bonds, Bond, bond).broken;
}

void
lrg_stress_solver_break_bond (LrgStressSolver *self,
                              guint            bond)
{
	Bond *bd;

	g_return_if_fail (LRG_IS_STRESS_SOLVER (self));
	if (bond >= self->bonds->len)
		return;
	bd = &g_array_index (self->bonds, Bond, bond);
	bd->broken = TRUE;
	memset (bd->j, 0, sizeof (bd->j));
	memset (bd->l, 0, sizeof (bd->l));
	bd->load = 0.0;
	bd->tension = 0.0;
	bd->compression = 0.0;
	bd->shear_stress = 0.0;
}

void
_lrg_stress_solver_set_bond_held (LrgStressSolver *self,
                                  guint            bond,
                                  gboolean         held)
{
	g_return_if_fail (LRG_IS_STRESS_SOLVER (self));
	if (bond < self->bonds->len)
		g_array_index (self->bonds, Bond, bond).held = held;
}

guint
lrg_stress_solver_get_unbroken_count (LrgStressSolver *self)
{
	guint i;
	guint n = 0;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), 0);
	for (i = 0; i < self->bonds->len; i++)
		n += g_array_index (self->bonds, Bond, i).broken ? 0 : 1;
	return n;
}

/* ==========================================================================
 * Solve
 * ========================================================================== */

/* bond_stress:
 * Turns a bond's accumulated impulses into stresses and a load ratio. */
static void
bond_stress (LrgStressSolver *self,
             Bond            *bd)
{
	gdouble jn = dot3 (bd->j, bd->n);
	gdouble ln = dot3 (bd->l, bd->n);
	gdouble jt[3];
	gdouble lt[3];
	gdouble a15 = bd->area * sqrt (bd->area);
	gdouble bending;
	gdouble scale = self->strength_scale;
	guint   k;

	for (k = 0; k < 3; k++)
	{
		jt[k] = bd->j[k] - jn * bd->n[k];
		lt[k] = bd->l[k] - ln * bd->n[k];
	}
	/* the extreme fibres: axial stress (compression positive; b pulled
	 * towards a, j against n, is tension) plus or minus the bending
	 * stress 6 M / A^1.5. Compression holds a bent face shut, so a wall
	 * under its own weight only cracks once its resultant leaves the
	 * middle of its face (the kern) */
	bending = 6.0 * sqrt (dot3 (lt, lt)) / a15;
	bd->tension = MAX (0.0, bending - jn / bd->area);
	bd->compression = MAX (0.0, bending + jn / bd->area);
	bd->shear_stress = sqrt (dot3 (jt, jt)) / bd->area + 4.8 * fabs (ln) / a15;
	bd->load = MAX (bd->tension / (bd->tensile * scale),
	                MAX (bd->compression / (bd->compressive * scale), bd->shear_stress / (bd->shear * scale)));
}

/* apply_jt:
 * Node generalised forces from bond impulses: f = J^T x (6 per node:
 * force then torque); x holds 6 per bond (linear then angular). */
static void
apply_jt (LrgStressSolver *self,
          const gdouble   *ra,
          const gdouble   *rb,
          const gdouble   *x,
          gdouble         *f)
{
	guint i;
	guint k;

	memset (f, 0, 6 * sizeof (gdouble) * self->nodes->len);
	for (i = 0; i < self->bonds->len; i++)
	{
		const Bond    *bd = &g_array_index (self->bonds, Bond, i);
		const gdouble *j = x + 6 * i;
		gdouble        t[3];

		if (bd->broken)
			continue;
		for (k = 0; k < 3; k++)
		{
			f[6 * bd->b + k] += j[k];
			f[6 * bd->a + k] -= j[k];
		}
		cross3 (rb + 3 * i, j, t);
		for (k = 0; k < 3; k++)
			f[6 * bd->b + 3 + k] += t[k] + j[3 + k];
		cross3 (ra + 3 * i, j, t);
		for (k = 0; k < 3; k++)
			f[6 * bd->a + 3 + k] -= t[k] + j[3 + k];
	}
}

/* apply_j:
 * Bond relative velocities from node velocities: y = J v (6 per bond:
 * the relative velocity at the centroid, then the relative spin). */
static void
apply_j (LrgStressSolver *self,
         const gdouble   *ra,
         const gdouble   *rb,
         const gdouble   *v,
         gdouble         *y)
{
	guint i;
	guint k;

	for (i = 0; i < self->bonds->len; i++)
	{
		const Bond    *bd = &g_array_index (self->bonds, Bond, i);
		const gdouble *va = v + 6 * bd->a;
		const gdouble *vb = v + 6 * bd->b;
		gdouble        ta[3];
		gdouble        tb[3];

		if (bd->broken)
		{
			memset (y + 6 * i, 0, 6 * sizeof (gdouble));
			continue;
		}
		cross3 (vb + 3, rb + 3 * i, tb);
		cross3 (va + 3, ra + 3 * i, ta);
		for (k = 0; k < 3; k++)
		{
			y[6 * i + k] = (vb[k] + tb[k]) - (va[k] + ta[k]);
			y[6 * i + 3 + k] = vb[3 + k] - va[3 + k];
		}
	}
}

/* apply_a:
 * y = A x = J M^-1 J^T x, the bonds' effective-mass operator. */
static void
apply_a (LrgStressSolver *self,
         const gdouble   *ra,
         const gdouble   *rb,
         const gdouble   *x,
         gdouble         *scratch,
         gdouble         *y)
{
	guint i;
	guint k;

	apply_jt (self, ra, rb, x, scratch);
	for (i = 0; i < self->nodes->len; i++)
	{
		const Node *n = &g_array_index (self->nodes, Node, i);

		for (k = 0; k < 3; k++)
		{
			scratch[6 * i + k] *= n->inv_mass;
			scratch[6 * i + 3 + k] *= n->inv_inertia;
		}
	}
	apply_j (self, ra, rb, scratch, y);
}

/* precondition:
 * z = P r with P the inverse of A's 3x3 + 3x3 diagonal blocks per bond
 * (the local inverse a Gauss-Seidel step would use). */
static void
precondition (LrgStressSolver *self,
              const gdouble   *kinv,
              const gdouble   *ainv,
              const gdouble   *r,
              gdouble         *z)
{
	guint i;
	guint k;

	for (i = 0; i < self->bonds->len; i++)
	{
		const gdouble *ki = kinv + 9 * i;
		const gdouble *ri = r + 6 * i;

		for (k = 0; k < 3; k++)
		{
			z[6 * i + k] = ki[3 * k] * ri[0] + ki[3 * k + 1] * ri[1] + ki[3 * k + 2] * ri[2];
			z[6 * i + 3 + k] = ainv[i] * ri[3 + k];
		}
	}
}

static gdouble
dot_n (const gdouble *a,
       const gdouble *b,
       gsize          n)
{
	gdouble s = 0.0;
	gsize   i;

	for (i = 0; i < n; i++)
		s += a[i] * b[i];
	return s;
}

void
lrg_stress_solver_solve (LrgStressSolver *self)
{
	g_autofree gdouble *v0 = NULL;
	g_autofree gdouble *scratch = NULL;
	g_autofree gdouble *kinv = NULL;
	g_autofree gdouble *ainv = NULL;
	g_autofree gdouble *ra = NULL;
	g_autofree gdouble *rb = NULL;
	g_autofree gdouble *x = NULL;
	g_autofree gdouble *b = NULL;
	g_autofree gdouble *r = NULL;
	g_autofree gdouble *z = NULL;
	g_autofree gdouble *p = NULL;
	g_autofree gdouble *ap = NULL;
	guint               n_nodes;
	guint               n_bonds;
	gsize               nx;
	gdouble             rz;
	gdouble             bnorm;
	guint               i;
	guint               it;
	guint               k;

	g_return_if_fail (LRG_IS_STRESS_SOLVER (self));

	n_nodes = self->nodes->len;
	n_bonds = self->bonds->len;
	nx = 6 * (gsize) MAX (n_bonds, 1u);
	v0 = g_new0 (gdouble, 6 * (gsize) MAX (n_nodes, 1u));
	scratch = g_new0 (gdouble, 6 * (gsize) MAX (n_nodes, 1u));
	kinv = g_new0 (gdouble, 9 * (gsize) MAX (n_bonds, 1u));
	ainv = g_new0 (gdouble, MAX (n_bonds, 1u));
	ra = g_new0 (gdouble, 3 * (gsize) MAX (n_bonds, 1u));
	rb = g_new0 (gdouble, 3 * (gsize) MAX (n_bonds, 1u));
	x = g_new0 (gdouble, nx);
	b = g_new0 (gdouble, nx);
	r = g_new0 (gdouble, nx);
	z = g_new0 (gdouble, nx);
	p = g_new0 (gdouble, nx);
	ap = g_new0 (gdouble, nx);

	/* one second of weight and load on every free node */
	for (i = 0; i < n_nodes; i++)
	{
		Node *n = &g_array_index (self->nodes, Node, i);

		if (n->inv_mass == 0.0)
			continue;
		for (k = 0; k < 3; k++)
			v0[6 * i + k] = self->gravity[k] + n->force[k] * n->inv_mass;
	}

	/* bond levers, the block preconditioner, and the warm start */
	for (i = 0; i < n_bonds; i++)
	{
		Bond   *bd = &g_array_index (self->bonds, Bond, i);
		Node   *na = &g_array_index (self->nodes, Node, bd->a);
		Node   *nb = &g_array_index (self->nodes, Node, bd->b);
		gdouble kk[9];
		gdouble isum;

		if (bd->broken)
			continue;
		for (k = 0; k < 3; k++)
		{
			ra[3 * i + k] = bd->c[k] - na->x[k];
			rb[3 * i + k] = bd->c[k] - nb->x[k];
		}
		memset (kk, 0, sizeof (kk));
		kk[0] = kk[4] = kk[8] = na->inv_mass + nb->inv_mass;
		add_skew_term (kk, ra + 3 * i, na->inv_inertia);
		add_skew_term (kk, rb + 3 * i, nb->inv_inertia);
		isum = na->inv_inertia + nb->inv_inertia;
		if (!invert3 (kk, kinv + 9 * i) || !(isum > 0.0))
		{
			/* both ends fixed: the bond carries nothing */
			memset (kinv + 9 * i, 0, 9 * sizeof (gdouble));
			memset (bd->j, 0, sizeof (bd->j));
			memset (bd->l, 0, sizeof (bd->l));
			continue;
		}
		ainv[i] = 1.0 / isum;
		memcpy (x + 6 * i, bd->j, 3 * sizeof (gdouble));
		memcpy (x + 6 * i + 3, bd->l, 3 * sizeof (gdouble));
	}

	/* the static problem: bond impulses x with J M^-1 (F + J^T x) = 0,
	 * i.e. A x = b, b = -J v0. Preconditioned conjugate gradients from
	 * the warm start; fixed order, so deterministic. */
	apply_j (self, ra, rb, v0, b);
	for (i = 0; i < nx; i++)
		b[i] = -b[i];
	bnorm = sqrt (dot_n (b, b, nx));
	apply_a (self, ra, rb, x, scratch, ap);
	for (i = 0; i < nx; i++)
		r[i] = b[i] - ap[i];
	precondition (self, kinv, ainv, r, z);
	memcpy (p, z, nx * sizeof (gdouble));
	rz = dot_n (r, z, nx);
	for (it = 0; it < self->iterations && bnorm > 0.0; it++)
	{
		gdouble pap;
		gdouble alpha;
		gdouble rz_new;

		if (sqrt (dot_n (r, r, nx)) <= 1.0e-12 * bnorm)
			break;
		apply_a (self, ra, rb, p, scratch, ap);
		pap = dot_n (p, ap, nx);
		if (!(pap > 0.0))
			break;
		alpha = rz / pap;
		for (i = 0; i < nx; i++)
		{
			x[i] += alpha * p[i];
			r[i] -= alpha * ap[i];
		}
		precondition (self, kinv, ainv, r, z);
		rz_new = dot_n (r, z, nx);
		if (!(rz > 0.0))
			break;
		for (i = 0; i < nx; i++)
			p[i] = z[i] + (rz_new / rz) * p[i];
		rz = rz_new;
	}

	for (i = 0; i < n_bonds; i++)
	{
		Bond *bd = &g_array_index (self->bonds, Bond, i);

		if (bd->broken)
			continue;
		memcpy (bd->j, x + 6 * i, 3 * sizeof (gdouble));
		memcpy (bd->l, x + 6 * i + 3, 3 * sizeof (gdouble));
		bond_stress (self, bd);
	}
	self->stress_stale = FALSE;
}

gboolean
lrg_stress_solver_get_bond_force (LrgStressSolver *self,
                                  guint            bond,
                                  gdouble         *force,
                                  gdouble         *moment)
{
	Bond *bd;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), FALSE);
	if (bond >= self->bonds->len)
		return FALSE;
	bd = &g_array_index (self->bonds, Bond, bond);
	if (force != NULL)
		memcpy (force, bd->j, sizeof (bd->j));
	if (moment != NULL)
		memcpy (moment, bd->l, sizeof (bd->l));
	return TRUE;
}

gboolean
lrg_stress_solver_get_bond_stress (LrgStressSolver *self,
                                   guint            bond,
                                   gdouble         *tension,
                                   gdouble         *compression,
                                   gdouble         *shear)
{
	Bond *bd;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), FALSE);
	if (bond >= self->bonds->len)
		return FALSE;
	bd = &g_array_index (self->bonds, Bond, bond);
	if (tension != NULL)
		*tension = bd->tension;
	if (compression != NULL)
		*compression = bd->compression;
	if (shear != NULL)
		*shear = bd->shear_stress;
	return TRUE;
}

gdouble
lrg_stress_solver_get_bond_load (LrgStressSolver *self,
                                 guint            bond)
{
	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), 0.0);
	if (bond >= self->bonds->len || g_array_index (self->bonds, Bond, bond).broken)
		return 0.0;
	return g_array_index (self->bonds, Bond, bond).load;
}

typedef struct
{
	guint   index;
	gdouble load;
} Overload;

static gint
overload_compare (gconstpointer a,
                  gconstpointer b)
{
	const Overload *x = a;
	const Overload *y = b;

	if (x->load != y->load)
		return x->load > y->load ? -1 : 1;
	return x->index < y->index ? -1 : (x->index > y->index ? 1 : 0);
}

guint
lrg_stress_solver_break_overloaded (LrgStressSolver *self,
                                    GArray          *broken)
{
	g_autoptr(GArray) over = NULL;
	guint             i;
	guint             n;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), 0);

	over = g_array_new (FALSE, FALSE, sizeof (Overload));
	for (i = 0; i < self->bonds->len; i++)
	{
		const Bond *bd = &g_array_index (self->bonds, Bond, i);
		Overload    o;

		if (bd->broken || bd->held || !(bd->load > 1.0))
			continue;
		o.index = i;
		o.load = bd->load;
		g_array_append_val (over, o);
	}
	g_array_sort (over, overload_compare);
	n = self->max_breaks > 0 ? MIN (self->max_breaks, over->len) : over->len;
	for (i = 0; i < n; i++)
	{
		guint b = g_array_index (over, Overload, i).index;

		lrg_stress_solver_break_bond (self, b);
		if (broken != NULL)
			g_array_append_val (broken, b);
	}
	return n;
}

/* ==========================================================================
 * Islands
 * ========================================================================== */

static guint
uf_find (guint *parent,
         guint  x)
{
	while (parent[x] != x)
	{
		parent[x] = parent[parent[x]];
		x = parent[x];
	}
	return x;
}

guint
lrg_stress_solver_update_islands (LrgStressSolver *self)
{
	g_autofree guint *parent = NULL;
	g_autofree guint *label = NULL;
	guint             n = 0;
	guint             i;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), 0);

	parent = g_new (guint, MAX (self->nodes->len, 1u));
	label = g_new (guint, MAX (self->nodes->len, 1u));
	for (i = 0; i < self->nodes->len; i++)
	{
		parent[i] = i;
		label[i] = LRG_STRESS_SOLVER_NONE;
	}
	for (i = 0; i < self->bonds->len; i++)
	{
		const Bond *bd = &g_array_index (self->bonds, Bond, i);
		guint       ra;
		guint       rb;

		if (bd->broken)
			continue;
		ra = uf_find (parent, bd->a);
		rb = uf_find (parent, bd->b);
		/* the lower root wins: island order follows the lowest node */
		if (ra < rb)
			parent[rb] = ra;
		else if (rb < ra)
			parent[ra] = rb;
	}
	g_array_set_size (self->island_support, 0);
	for (i = 0; i < self->nodes->len; i++)
	{
		Node    *nd = &g_array_index (self->nodes, Node, i);
		guint    r;
		gboolean f = FALSE;

		if (nd->removed)
		{
			nd->island = LRG_STRESS_SOLVER_NONE;
			continue;
		}
		r = uf_find (parent, i);
		if (label[r] == LRG_STRESS_SOLVER_NONE)
		{
			label[r] = n++;
			g_array_append_val (self->island_support, f);
		}
		nd->island = label[r];
		if (nd->anchored)
			g_array_index (self->island_support, gboolean, nd->island) = TRUE;
	}
	return n;
}

guint
lrg_stress_solver_get_island (LrgStressSolver *self,
                              guint            node)
{
	Node *n;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), LRG_STRESS_SOLVER_NONE);
	n = get_node (self, node);
	return n == NULL || n->removed ? LRG_STRESS_SOLVER_NONE : n->island;
}

gboolean
lrg_stress_solver_is_island_supported (LrgStressSolver *self,
                                       guint            island)
{
	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), FALSE);
	return island < self->island_support->len && g_array_index (self->island_support, gboolean, island);
}

/* ==========================================================================
 * Reset and state
 * ========================================================================== */

void
lrg_stress_solver_reset (LrgStressSolver *self)
{
	guint i;

	g_return_if_fail (LRG_IS_STRESS_SOLVER (self));
	for (i = 0; i < self->nodes->len; i++)
	{
		Node *n = &g_array_index (self->nodes, Node, i);

		n->removed = FALSE;
		memset (n->force, 0, sizeof (n->force));
		memcpy (n->x, n->rest_x, sizeof (n->x));
		node_refresh (n);
	}
	for (i = 0; i < self->bonds->len; i++)
	{
		Bond *b = &g_array_index (self->bonds, Bond, i);

		lrg_stress_solver_break_bond (self, i);
		b->broken = FALSE;
		memcpy (b->c, b->rest_c, sizeof (b->c));
		memcpy (b->n, b->rest_n, sizeof (b->n));
	}
	self->stress_stale = FALSE;
	lrg_stress_solver_update_islands (self);
}

/* ==========================================================================
 * Putting nodes and bonds back (0.18)
 *
 * What a repair needs: a node present again where it was added, a bond
 * back in its frame without impulse, a broken bond whole again. Each
 * call leaves the solver as loading a saved state with exactly these
 * fields rewritten would (tests/test-stress-solver.c keeps that rewrite
 * as its reference and compares bytes, stresses, islands and the next
 * hundred solves), but touches only its own node or bond.
 * ========================================================================== */

/* refresh_stale_stress:
 * Loading a state works every whole bond's stresses out again from its
 * impulse and its present frame. They equal the cached ones unless a
 * frame or the strength scale changed since the last solve; only then is
 * there anything to do, and it is done once (the first call of a repair
 * pays for it, the others find the flag clear). */
static void
refresh_stale_stress (LrgStressSolver *self)
{
	guint i;

	if (!self->stress_stale)
		return;
	for (i = 0; i < self->bonds->len; i++)
	{
		Bond *bd = &g_array_index (self->bonds, Bond, i);

		if (!bd->broken)
			bond_stress (self, bd);
	}
	self->stress_stale = FALSE;
}

gboolean
lrg_stress_solver_restore_node (LrgStressSolver *self,
                                guint            node,
                                gboolean         anchored)
{
	Node *n;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), FALSE);
	if ((n = get_node (self, node)) == NULL)
		return FALSE;
	refresh_stale_stress (self);
	/* present, where it was added, carrying its own weight only; mass
	 * and inertia never changed. Its bonds are the caller's to mend. */
	n->removed = FALSE;
	n->anchored = anchored;
	memset (n->force, 0, sizeof (n->force));
	memcpy (n->x, n->rest_x, sizeof (n->x));
	node_refresh (n);
	return TRUE;
}

gboolean
lrg_stress_solver_reset_bond (LrgStressSolver *self,
                              guint            bond)
{
	Bond *bd;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), FALSE);
	if (bond >= self->bonds->len)
		return FALSE;
	refresh_stale_stress (self);
	bd = &g_array_index (self->bonds, Bond, bond);
	/* the frame it was added with, nothing accumulated: without impulse
	 * every stress is zero, whole or broken */
	memcpy (bd->c, bd->rest_c, sizeof (bd->c));
	memcpy (bd->n, bd->rest_n, sizeof (bd->n));
	memset (bd->j, 0, sizeof (bd->j));
	memset (bd->l, 0, sizeof (bd->l));
	bd->load = 0.0;
	bd->tension = 0.0;
	bd->compression = 0.0;
	bd->shear_stress = 0.0;
	return TRUE;
}

gboolean
lrg_stress_solver_mend_bond (LrgStressSolver *self,
                             guint            bond)
{
	Bond *bd;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), FALSE);
	if (bond >= self->bonds->len)
		return FALSE;
	bd = &g_array_index (self->bonds, Bond, bond);
	/* a whole bond keeps what it carries */
	if (!bd->broken)
		return TRUE;
	/* a bond holds nothing to a node that is not there (a removed node
	 * has no mass in the solve: it would act as an anchor) */
	if (g_array_index (self->nodes, Node, bd->a).removed || g_array_index (self->nodes, Node, bd->b).removed)
		return FALSE;
	lrg_stress_solver_reset_bond (self, bond);
	bd->broken = FALSE;
	return TRUE;
}

void
lrg_stress_solver_save_state (LrgStressSolver *self,
                              LrgStateBuffer  *buffer)
{
	guint i;
	guint k;

	g_return_if_fail (LRG_IS_STRESS_SOLVER (self));
	g_return_if_fail (buffer != NULL);

	lrg_state_buffer_write_uint32 (buffer, STATE_MAGIC);
	lrg_state_buffer_write_uint32 (buffer, self->nodes->len);
	lrg_state_buffer_write_uint32 (buffer, self->bonds->len);
	for (i = 0; i < self->nodes->len; i++)
	{
		const Node *n = &g_array_index (self->nodes, Node, i);

		lrg_state_buffer_write_uint8 (buffer, (guint8) ((n->removed ? 1 : 0) | (n->anchored ? 2 : 0)));
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_double (buffer, n->force[k]);
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_double (buffer, n->x[k]);
	}
	for (i = 0; i < self->bonds->len; i++)
	{
		const Bond *b = &g_array_index (self->bonds, Bond, i);

		lrg_state_buffer_write_uint8 (buffer, b->broken ? 1 : 0);
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_double (buffer, b->j[k]);
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_double (buffer, b->l[k]);
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_double (buffer, b->c[k]);
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_double (buffer, b->n[k]);
	}
}

gboolean
lrg_stress_solver_load_state (LrgStressSolver  *self,
                              LrgStateBuffer   *buffer,
                              GError          **error)
{
	g_autofree guint8  *nflags = NULL;
	g_autofree gdouble *nforce = NULL;
	g_autofree gdouble *npos = NULL;
	g_autofree gdouble *bframe = NULL;
	g_autofree guint8  *bflags = NULL;
	g_autofree gdouble *bimp = NULL;
	guint32             magic;
	guint32             nn;
	guint32             nb;
	guint               i;
	guint               k;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (self), FALSE);
	g_return_val_if_fail (buffer != NULL, FALSE);

	magic = lrg_state_buffer_read_uint32 (buffer);
	nn = lrg_state_buffer_read_uint32 (buffer);
	nb = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, NULL) || magic != STATE_MAGIC || nn != self->nodes->len ||
	    nb != self->bonds->len)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
		                     "Stress solver state of another graph or truncated");
		return FALSE;
	}

	/* read everything first: a failure changes nothing */
	nflags = g_new0 (guint8, MAX (nn, 1u));
	nforce = g_new0 (gdouble, 3 * (gsize) MAX (nn, 1u));
	npos = g_new0 (gdouble, 3 * (gsize) MAX (nn, 1u));
	bframe = g_new0 (gdouble, 6 * (gsize) MAX (nb, 1u));
	bflags = g_new0 (guint8, MAX (nb, 1u));
	bimp = g_new0 (gdouble, 6 * (gsize) MAX (nb, 1u));
	for (i = 0; i < nn; i++)
	{
		nflags[i] = lrg_state_buffer_read_uint8 (buffer);
		for (k = 0; k < 3; k++)
			nforce[3 * i + k] = lrg_state_buffer_read_double (buffer);
		for (k = 0; k < 3; k++)
			npos[3 * i + k] = lrg_state_buffer_read_double (buffer);
	}
	for (i = 0; i < nb; i++)
	{
		bflags[i] = lrg_state_buffer_read_uint8 (buffer);
		for (k = 0; k < 6; k++)
			bimp[6 * i + k] = lrg_state_buffer_read_double (buffer);
		for (k = 0; k < 6; k++)
			bframe[6 * i + k] = lrg_state_buffer_read_double (buffer);
	}
	if (!lrg_state_buffer_check (buffer, NULL))
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
		                     "Stress solver state is truncated");
		return FALSE;
	}
	for (i = 0; i < nn; i++)
		if (nflags[i] > 3 || !finite3 (nforce + 3 * i) || !finite3 (npos + 3 * i))
			goto corrupt;
	for (i = 0; i < nb; i++)
		if (bflags[i] > 1 || !finite3 (bimp + 6 * i) || !finite3 (bimp + 6 * i + 3) || !finite3 (bframe + 6 * i) ||
		    !finite3 (bframe + 6 * i + 3))
			goto corrupt;

	for (i = 0; i < nn; i++)
	{
		Node *n = &g_array_index (self->nodes, Node, i);

		n->removed = (nflags[i] & 1) != 0;
		n->anchored = (nflags[i] & 2) != 0;
		memcpy (n->force, nforce + 3 * i, sizeof (n->force));
		memcpy (n->x, npos + 3 * i, sizeof (n->x));
		node_refresh (n);
	}
	for (i = 0; i < nb; i++)
	{
		Bond *b = &g_array_index (self->bonds, Bond, i);

		b->broken = bflags[i] != 0;
		memcpy (b->c, bframe + 6 * i, sizeof (b->c));
		memcpy (b->n, bframe + 6 * i + 3, sizeof (b->n));
		memcpy (b->j, bimp + 6 * i, sizeof (b->j));
		memcpy (b->l, bimp + 6 * i + 3, sizeof (b->l));
		if (b->broken)
			lrg_stress_solver_break_bond (self, i);
		else
			bond_stress (self, b);
	}
	self->stress_stale = FALSE;
	lrg_stress_solver_update_islands (self);
	return TRUE;

corrupt:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	                     "Stress solver state holds invalid values");
	return FALSE;
}

void
lrg_stress_solver_set_gravity (LrgStressSolver *self,
                               const gdouble   *gravity)
{
	g_return_if_fail (LRG_IS_STRESS_SOLVER (self));
	g_return_if_fail (gravity != NULL);
	if (finite3 (gravity))
		memcpy (self->gravity, gravity, sizeof (self->gravity));
}

void
lrg_stress_solver_get_gravity (LrgStressSolver *self,
                               gdouble         *out)
{
	g_return_if_fail (LRG_IS_STRESS_SOLVER (self));
	g_return_if_fail (out != NULL);
	memcpy (out, self->gravity, sizeof (self->gravity));
}
