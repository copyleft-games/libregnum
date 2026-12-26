/* lrg-joinery.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgJoinery.
 */

#include "config.h"

#include <math.h>

#include "../destruction/lrg-destructible-private.h"
#include "lrg-joinery.h"
#include "lrg-make-private.h"

typedef struct
{
	guint        bond;
	LrgFastened *joint;
} Held;

struct _LrgJoinery
{
	GObject              parent_instance;

	LrgStressSolver     *solver;
	LrgDestructibleMesh *mesh;      /* NULL: only a structure */
	GArray              *held;      /* Held, by bond */
};

G_DEFINE_FINAL_TYPE (LrgJoinery, lrg_joinery, G_TYPE_OBJECT)

enum
{
	SIGNAL_GAVE,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
clear_held (gpointer data)
{
	g_object_unref (((Held *) data)->joint);
}

static void
lrg_joinery_finalize (GObject *object)
{
	LrgJoinery *self = LRG_JOINERY (object);
	guint       i;

	for (i = 0; self->solver != NULL && i < self->held->len; i++)
		_lrg_stress_solver_set_bond_held (self->solver, g_array_index (self->held, Held, i).bond, FALSE);
	g_array_unref (self->held);
	g_clear_object (&self->solver);
	g_clear_object (&self->mesh);
	G_OBJECT_CLASS (lrg_joinery_parent_class)->finalize (object);
}

static void
lrg_joinery_class_init (LrgJoineryClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_joinery_finalize;

	/**
	 * LrgJoinery::gave:
	 * @self: an #LrgJoinery
	 * @bond: where
	 * @count: how many nails or patches let go
	 *
	 * One of its joints lost some of its nails, or all.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_GAVE] = g_signal_new ("gave", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_UINT);
}

static void
lrg_joinery_init (LrgJoinery *self)
{
	self->held = g_array_new (FALSE, FALSE, sizeof (Held));
	g_array_set_clear_func (self->held, clear_held);
}

LrgJoinery *
lrg_joinery_new (LrgStressSolver *solver)
{
	LrgJoinery *self;

	g_return_val_if_fail (LRG_IS_STRESS_SOLVER (solver), NULL);
	self = g_object_new (LRG_TYPE_JOINERY, NULL);
	self->solver = g_object_ref (solver);
	return self;
}

LrgJoinery *
lrg_joinery_new_for_mesh (LrgDestructibleMesh *mesh)
{
	LrgJoinery *self;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (mesh), NULL);
	if (!lrg_destructible_mesh_is_prepared (mesh))
		return NULL;
	self = lrg_joinery_new (lrg_destructible_mesh_get_stress_solver (mesh));
	self->mesh = g_object_ref (mesh);
	return self;
}

/* where @bond is in @held, or would go */
static guint
place_of (LrgJoinery *self,
          guint       bond)
{
	guint low = 0;
	guint high = self->held->len;

	while (low < high)
	{
		const guint middle = (low + high) / 2u;

		if (g_array_index (self->held, Held, middle).bond < bond)
			low = middle + 1u;
		else
			high = middle;
	}
	return low;
}

void
lrg_joinery_set_joint (LrgJoinery  *self,
                       guint        bond,
                       LrgFastened *joint)
{
	Held     entry = { bond, joint };
	guint    at;
	gboolean there;

	g_return_if_fail (LRG_IS_JOINERY (self) && (joint == NULL || LRG_IS_FASTENED (joint)));
	if (bond >= lrg_stress_solver_get_bond_count (self->solver))
		return;
	at = place_of (self, bond);
	there = at < self->held->len && g_array_index (self->held, Held, at).bond == bond;
	if (joint != NULL)
		g_object_ref (joint);
	if (there)
		g_array_remove_index (self->held, at);
	if (joint != NULL)
		g_array_insert_val (self->held, at, entry);
	_lrg_stress_solver_set_bond_held (self->solver, bond, joint != NULL);
	if (self->mesh != NULL)
		_lrg_destructible_mesh_disturb (self->mesh);
}

LrgFastened *
lrg_joinery_get_joint (LrgJoinery *self,
                       guint       bond)
{
	guint at;

	g_return_val_if_fail (LRG_IS_JOINERY (self), NULL);
	at = place_of (self, bond);
	return at < self->held->len && g_array_index (self->held, Held, at).bond == bond ? g_array_index (self->held, Held, at).joint : NULL;
}

guint
lrg_joinery_join_parts (LrgJoinery     *self,
                        guint           near,
                        guint           far,
                        LrgFastening   *fastening,
                        const LrgStuff *near_stuff,
                        gdouble         near_thickness,
                        const LrgStuff *far_stuff,
                        gdouble         far_thickness,
                        gdouble         spacing)
{
	guint first[2];
	guint count[2];
	guint all = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_JOINERY (self) && LRG_IS_FASTENING (fastening) && near_stuff != NULL && far_stuff != NULL, 0);
	if (self->mesh == NULL || near == far || !lrg_destructible_mesh_get_part_chunks (self->mesh, near, &first[0], &count[0]) ||
	    !lrg_destructible_mesh_get_part_chunks (self->mesh, far, &first[1], &count[1]))
		return 0;
	spacing = make_within (spacing, 1e-3, 1e3);
	for (i = 0; i < lrg_stress_solver_get_bond_count (self->solver); i++)
	{
		g_autoptr(LrgFastened) joint = NULL;
		gdouble                area;
		gdouble                side;
		guint                  a;
		guint                  b;
		guint                  n;
		gboolean               turned;

		if (!lrg_stress_solver_get_bond_nodes (self->solver, i, &a, &b))
			continue;
		turned = a >= first[1] && a < first[1] + count[1];
		if (turned ? b < first[0] || b >= first[0] + count[0] : a < first[0] || a >= first[0] + count[0] || b < first[1] || b >= first[1] + count[1])
			continue;
		if (!lrg_stress_solver_get_bond_frame (self->solver, i, NULL, NULL, &area))
			continue;
		side = sqrt (MAX (area, 1e-12));
		n = CLAMP ((guint) (side / spacing + 0.5), 1u, 16u);
		/* which way the bond's normal goes counts nothing: what pulls the two apart does so
		 * from either side, and the heads stay where they are */
		joint = lrg_fastened_new (fastening, near_stuff, near_thickness, far_stuff, far_thickness);
		lrg_fastened_set_layout (joint, n, n, side, side);
		lrg_joinery_set_joint (self, i, joint);
		all += n * n;
	}
	return all;
}

guint
lrg_joinery_step (LrgJoinery *self,
                  gdouble     seconds)
{
	g_autoptr(LrgJoinery) keep = NULL;
	guint                 all = 0;
	guint                 round;
	guint                 i;

	g_return_val_if_fail (LRG_IS_JOINERY (self), 0);
	/* whoever hears that something gave may let go of it */
	keep = g_object_ref (self);
	/* each round some let go, and there are only so many */
	for (round = 0; round < 64u; round++)
	{
		guint now = 0;

		lrg_stress_solver_solve (self->solver);
		/* iterated: it settles over a few calls */
		for (i = 0; i < 4u && round == 0; i++)
			lrg_stress_solver_solve (self->solver);
		for (i = 0; i < self->held->len; i++)
		{
			const Held  *held = &g_array_index (self->held, Held, i);
			const guint  bond = held->bond;
			const guint  gone = lrg_fastened_load_bond (held->joint, self->solver, bond, round == 0 ? seconds : 0.0);

			if (gone == 0)
				continue;
			now += gone;
			g_signal_emit (self, signals[SIGNAL_GAVE], 0, bond, gone);
		}
		if (now == 0)
			break;
		all += now;
	}
	if (all > 0 && self->mesh != NULL)
		_lrg_destructible_mesh_disturb (self->mesh);
	return all;
}

guint
lrg_joinery_get_left (LrgJoinery *self)
{
	guint left = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_JOINERY (self), 0);
	for (i = 0; i < self->held->len; i++)
		left += lrg_fastened_get_left (g_array_index (self->held, Held, i).joint);
	return left;
}

gdouble
lrg_joinery_get_load (LrgJoinery *self)
{
	gdouble most = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_JOINERY (self), 0.0);
	for (i = 0; i < self->held->len; i++)
		most = MAX (most, lrg_fastened_get_load (g_array_index (self->held, Held, i).joint));
	return most;
}
