/* lrg-machine-operator-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * `machine-operator3d`, see docs/modules/automotive/ai.org.
 *
 * All it knows of the machine it measures once, from how its parts hang together, and all it
 * sees later are the poses of their bodies.  Boom and stick are two sides of a triangle, so
 * the angles for a place of the teeth follow from the law of cosines.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../ground/lrg-ground-component.h"
#include "../ground/lrg-ground-tool-component.h"
#include "../machine/lrg-hydraulics-component.h"
#include "../physics/lrg-dynamics.h"
#include "../replay/lrg-sim-stateful.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../substance/lrg-make-level-private.h"
#include "../world3d/components/lrg-joint-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-machine-operator-component.h"
#include "lrg-motor-driver.h"
#include "lrg-track-drive-component.h"

#define STATE_VERSION 1
#define MOST_CYLINDERS 8u
#define NUMBERS        11u
#define BITE_BLADE     0.12     /* m deeper each time: what a machine of 20 t moves without spinning */
#define FULL (0.1)              /* m that a hole may still be deep when it counts as filled */
#define BITE_BUCKET    0.36     /* m deeper each bucket */

/* a hinge that lifts or curls */
typedef struct
{
	guint   body;
	gdouble pin[2];         /* of the next one in its space, ahead and up; last: of the teeth */
	gdouble ends[2];        /* rad that its hinge turns to */
} Arm;

typedef struct
{
	LrgCylinderComponent *is;       /* weak */
	guint                 arm;
	gdouble               sign;     /* 1: longer turns its arm to the left, seen from the right */
} Ram;

struct _LrgMachineOperatorComponent
{
	LrgComponent parent_instance;

	LrgWorld3D       *world;
	LrgDynamicsWorld *physics;

	LrgMachineJob  job;
	gchar         *from, *to;               /* entities: GUID or name */
	gfloat         depth, bite, length;
	guint          times;

	/* the machine */
	gboolean                 measured, fits, bucket;
	guint                    base, tool_body;
	gdouble                  tool_at[3];    /* of the edge, in the space of its body */
	guint                    n_arms;
	Arm                      arms[3];
	guint                    swing_body;
	gdouble                  swing_at[3];   /* of the swing on the base, and of the boom on the swing */
	gdouble                  boom_at[2];
	gdouble                  swing_sign;
	LrgJointComponent       *swing;         /* weak */
	LrgGroundToolComponent  *tool;          /* weak */
	LrgTrackDriveComponent  *tracks;        /* weak */
	guint                    n_rams;
	Ram                      rams[MOST_CYLINDERS];

	/* what is under way */
	LrgMachineWork work, told;
	guint          part;                    /* of digging a bucket */
	guint          done;
	gdouble        since;                   /* s in this part */
	gdouble        speed, lever;            /* eased */
	gdouble        high[2];                 /* m, the ground at the two places when it began */
	gdouble        eased;                   /* m that it cuts less, where it did not get on */
	gdouble        slow;                    /* s that it hardly went ahead */
	gdouble        reached;                 /* m, how deep it is */
	gboolean       begun, stands;
	gdouble        leans[3];                /* which way is up for it, and how high it is; eased */

	gchar         *save_id;
};

static void lrg_machine_operator_component_saveable_init (LrgSaveableInterface *iface);
static void lrg_machine_operator_component_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgMachineOperatorComponent, lrg_machine_operator_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_machine_operator_component_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_machine_operator_component_stateful_init))

enum
{
	PROP_0,
	PROP_JOB,
	PROP_FROM,
	PROP_TO,
	PROP_DEPTH,
	PROP_BITE,
	PROP_LENGTH,
	PROP_TIMES,
	PROP_WORK,
	PROP_DONE,
	PROP_REACHED,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_DONE,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

GType
lrg_machine_job_get_type (void)
{
	static gsize             type = 0;
	static const GEnumValue  values[] = {
		{ LRG_MACHINE_JOB_REST, "LRG_MACHINE_JOB_REST", "rest" },
		{ LRG_MACHINE_JOB_PUSH, "LRG_MACHINE_JOB_PUSH", "push" },
		{ LRG_MACHINE_JOB_DIG, "LRG_MACHINE_JOB_DIG", "dig" },
		{ LRG_MACHINE_JOB_FILL, "LRG_MACHINE_JOB_FILL", "fill" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type))
		g_once_init_leave (&type, g_enum_register_static ("LrgMachineJob", values));
	return (GType) type;
}

GType
lrg_machine_work_get_type (void)
{
	static gsize             type = 0;
	static const GEnumValue  values[] = {
		{ LRG_MACHINE_WORK_RESTS, "LRG_MACHINE_WORK_RESTS", "rests" },
		{ LRG_MACHINE_WORK_CUTS, "LRG_MACHINE_WORK_CUTS", "cuts" },
		{ LRG_MACHINE_WORK_LIFTS, "LRG_MACHINE_WORK_LIFTS", "lifts" },
		{ LRG_MACHINE_WORK_CARRIES, "LRG_MACHINE_WORK_CARRIES", "carries" },
		{ LRG_MACHINE_WORK_EMPTIES, "LRG_MACHINE_WORK_EMPTIES", "empties" },
		{ LRG_MACHINE_WORK_RETURNS, "LRG_MACHINE_WORK_RETURNS", "returns" },
		{ LRG_MACHINE_WORK_DONE, "LRG_MACHINE_WORK_DONE", "done" },
		{ LRG_MACHINE_WORK_CANNOT, "LRG_MACHINE_WORK_CANNOT", "cannot" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type))
		g_once_init_leave (&type, g_enum_register_static ("LrgMachineWork", values));
	return (GType) type;
}

/* ==== poses ==== */

static gboolean
get_pose (LrgMachineOperatorComponent *self,
          guint                        body,
          gdouble                      m[16])
{
	gfloat is[16];
	guint  i;

	if (body == LRG_PHYSICS_NO_BODY || !lrg_dynamics_world_get_transform (self->physics, body, is, NULL))
		return FALSE;
	for (i = 0; i < 16; i++)
		m[i] = (gdouble) is[i];
	return TRUE;
}

static void
to_level (const gdouble *m,
          const gdouble *local,
          gdouble       *out)
{
	guint k;

	for (k = 0; k < 3; k++)
		out[k] = m[k] * local[0] + m[4 + k] * local[1] + m[8 + k] * local[2] + m[12 + k];
}

static void
to_local (const gdouble *m,
          const gdouble *at,
          gdouble       *out)
{
	const gdouble d[3] = { at[0] - m[12], at[1] - m[13], at[2] - m[14] };
	guint         k;

	for (k = 0; k < 3; k++)
		out[k] = m[4 * k] * d[0] + m[4 * k + 1] * d[1] + m[4 * k + 2] * d[2];
}

/* how far @b is turned on @a, to the left about the z both share: 0 as modelled */
static gdouble
get_turn (const gdouble *a,
          const gdouble *b)
{
	const gdouble c = a[0] * b[0] + a[1] * b[1] + a[2] * b[2], s = a[4] * b[0] + a[5] * b[1] + a[6] * b[2];

	return lrg_det_atan2 (s, c);
}

/* the same about y */
static gdouble
get_swing (const gdouble *a,
           const gdouble *b)
{
	const gdouble c = a[0] * b[0] + a[1] * b[1] + a[2] * b[2], s = a[8] * b[0] + a[9] * b[1] + a[10] * b[2];

	return lrg_det_atan2 (-s, c);
}

static gdouble
wrap (gdouble angle)
{
	return remainder (angle, 2.0 * G_PI);
}

/* ==== the machine ==== */

static void
forget_machine (LrgMachineOperatorComponent *self)
{
	guint i;

	for (i = 0; i < self->n_rams; i++)
		g_clear_weak_pointer (&self->rams[i].is);
	self->n_rams = self->n_arms = 0;
	g_clear_weak_pointer (&self->swing);
	g_clear_weak_pointer (&self->tool);
	g_clear_weak_pointer (&self->tracks);
	self->measured = self->fits = self->bucket = FALSE;
	self->swing_body = self->base = self->tool_body = LRG_PHYSICS_NO_BODY;
}

static LrgEntity3D *
find_tool (LrgEntity3D *entity)
{
	g_autoptr(GPtrArray) below = lrg_entity3d_get_children (entity);
	guint                i;

	if (lrg_entity3d_get_component (entity, LRG_TYPE_GROUND_TOOL_COMPONENT) != NULL)
		return entity;
	for (i = 0; below != NULL && i < below->len; i++)
	{
		LrgEntity3D *found = find_tool (LRG_ENTITY3D (g_ptr_array_index (below, i)));

		if (found != NULL)
			return found;
	}
	return NULL;
}

/* the hinge an entity hangs on; nullable */
static LrgJointComponent *
find_hinge (LrgEntity3D *entity,
            gfloat      *axis)
{
	g_autoptr(GPtrArray) all = lrg_entity3d_get_components_of_type (entity, LRG_TYPE_JOINT_COMPONENT);
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		LrgJointComponent *is = LRG_JOINT_COMPONENT (g_ptr_array_index (all, i));
		LrgJointKind       kind;

		g_object_get (is, "kind", &kind, "axis-x", &axis[0], "axis-y", &axis[1], "axis-z", &axis[2], NULL);
		if (kind == LRG_JOINT_HINGE)
			return is;
	}
	return NULL;
}

static LrgEntity3D *
find_holder (LrgEntity3D *entity)
{
	for (; entity != NULL; entity = lrg_entity3d_get_parent (entity))
		if (lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT) != NULL)
			return entity;
	return NULL;
}

static void
find_cylinders (LrgEntity3D *entity,
                GPtrArray   *out)
{
	g_autoptr(GPtrArray)  below = lrg_entity3d_get_children (entity);
	LrgComponent         *is = lrg_entity3d_get_component (entity, LRG_TYPE_CYLINDER_COMPONENT);
	guint                 i;

	if (is != NULL)
		g_ptr_array_add (out, is);
	for (i = 0; below != NULL && i < below->len; i++)
		find_cylinders (LRG_ENTITY3D (g_ptr_array_index (below, i)), out);
}

/* Which arm a cylinder moves, and which way.  One that ends on a rocker moves what hangs
 * on the part that holds the rocker: a bucket, the same way round. */
static void
add_ram (LrgMachineOperatorComponent *self,
         LrgComponent                *cylinder,
         LrgEntity3D                **parts)
{
	LrgEntity3D      *here = lrg_component_get_entity (cylinder), *there, *holders[2];
	g_autofree gchar *name = NULL;
	gfloat            ends[2][3], pin[3];
	gdouble           m[16], v[3], d[3];
	guint             end, arm, k;

	g_object_get (cylinder, "to", &name, NULL);
	there = name != NULL ? _lrg_world3d_find_near (self->world, here, name) : NULL;
	if (there == NULL || self->n_rams == MOST_CYLINDERS)
		return;
	holders[0] = find_holder (here);
	holders[1] = find_holder (there);
	lrg_entity3d_get_world_position (here, ends[0]);
	lrg_entity3d_get_world_position (there, ends[1]);
	for (end = 0; end < 2; end++)
	{
		LrgEntity3D *turns = holders[end], *other = holders[1 - end], *above;

		if (turns == NULL || other == NULL)
			continue;
		above = lrg_entity3d_get_parent (turns) != NULL ? find_holder (lrg_entity3d_get_parent (turns)) : NULL;
		if (above != other)
			continue;
		for (arm = 0; arm < self->n_arms && parts[arm] != turns; arm++)
			;
		if (arm == self->n_arms)
		{
			gfloat axis[3];

			/* a rocker on an arm */
			for (arm = 0; arm < self->n_arms && parts[arm] != other; arm++)
				;
			if (++arm >= self->n_arms || find_hinge (turns, axis) == NULL || fabsf (axis[2]) < 0.9f)
				continue;
		}
		if (!get_pose (self, _lrg_make_body_of (turns), m))
			continue;
		lrg_entity3d_get_world_position (turns, pin);
		/* what a turn to the left about its z does to its length */
		for (k = 0; k < 3; k++)
			d[k] = (gdouble) (ends[end][k] - pin[k]);
		v[0] = m[9] * d[2] - m[10] * d[1];
		v[1] = m[10] * d[0] - m[8] * d[2];
		v[2] = m[8] * d[1] - m[9] * d[0];
		self->rams[self->n_rams].arm = arm;
		self->rams[self->n_rams].sign = 0.0;
		for (k = 0; k < 3; k++)
			self->rams[self->n_rams].sign += v[k] * (gdouble) (ends[end][k] - ends[1 - end][k]);
		self->rams[self->n_rams].sign = self->rams[self->n_rams].sign < 0.0 ? -1.0 : 1.0;
		g_set_weak_pointer (&self->rams[self->n_rams].is, LRG_CYLINDER_COMPONENT (cylinder));
		self->n_rams++;
		return;
	}
}

/* Once: what the machine is.  FALSE while its parts are not there yet. */
static gboolean
measure (LrgMachineOperatorComponent *self)
{
	LrgEntity3D          *root = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgEntity3D          *tool, *at, *parts[3], *turret = NULL, *swap;
	g_autoptr(GPtrArray)  cylinders = g_ptr_array_new ();
	gfloat                axis[3], place[3], capacity;
	gdouble               m[16], where[3], out[3];
	guint                 i, k, seen;

	if (self->measured)
		return self->fits;
	forget_machine (self);
	tool = root != NULL ? find_tool (root) : NULL;
	at = tool != NULL ? find_holder (tool) : NULL;
	if (tool == NULL || at == NULL || _lrg_make_body_of (at) == LRG_PHYSICS_NO_BODY)
		return FALSE;
	self->tool_body = _lrg_make_body_of (at);
	/* from the tool up to what stands on the ground */
	for (;;)
	{
		LrgJointComponent *hinge = find_hinge (at, axis);
		LrgEntity3D       *above = lrg_entity3d_get_parent (at) != NULL ? find_holder (lrg_entity3d_get_parent (at)) : NULL;

		if (_lrg_make_body_of (at) == LRG_PHYSICS_NO_BODY)
			return FALSE;
		if (hinge == NULL || above == NULL)
			break;
		if (fabsf (axis[1]) > 0.9f && turret == NULL)
		{
			turret = at;
			self->swing_body = _lrg_make_body_of (at);
			self->swing_sign = axis[1] < 0.0f ? 1.0 : -1.0;
			g_set_weak_pointer (&self->swing, hinge);
		}
		else if (fabsf (axis[2]) > 0.9f && self->n_arms < 3u && turret == NULL)
		{
			gboolean limited;
			gfloat   ends[2];

			g_object_get (hinge, "limits-enabled", &limited, "limit-min", &ends[0], "limit-max", &ends[1], NULL);
			if (!limited)
				ends[0] = -(ends[1] = (gfloat) G_PI);
			/* a joint counts how its target turns */
			self->arms[self->n_arms].ends[0] = axis[2] < 0.0f ? (gdouble) ends[0] : (gdouble) -ends[1];
			self->arms[self->n_arms].ends[1] = axis[2] < 0.0f ? (gdouble) ends[1] : (gdouble) -ends[0];
			parts[self->n_arms++] = at;
		}
		at = above;
	}
	self->base = _lrg_make_body_of (at);
	/* the first one is that on the machine */
	if (self->n_arms > 1u)
	{
		const Arm other = self->arms[0];

		self->arms[0] = self->arms[self->n_arms - 1u];
		self->arms[self->n_arms - 1u] = other;
		swap = parts[0];
		parts[0] = parts[self->n_arms - 1u];
		parts[self->n_arms - 1u] = swap;
	}
	self->measured = TRUE;
	g_set_weak_pointer (&self->tool, LRG_GROUND_TOOL_COMPONENT (lrg_entity3d_get_component (tool, LRG_TYPE_GROUND_TOOL_COMPONENT)));
	g_set_weak_pointer (&self->tracks, (LrgTrackDriveComponent *) lrg_entity3d_get_component (root, LRG_TYPE_TRACK_DRIVE_COMPONENT));
	g_object_get (self->tool, "capacity", &capacity, NULL);
	self->bucket = capacity > 0.0f;

	lrg_entity3d_get_world_position (tool, place);
	for (k = 0; k < 3; k++)
		where[k] = (gdouble) place[k];
	if (!get_pose (self, self->tool_body, m))
		return FALSE;
	to_local (m, where, self->tool_at);
	for (i = 0; i < self->n_arms; i++)
	{
		self->arms[i].body = _lrg_make_body_of (parts[i]);
		if (i + 1u < self->n_arms)
			lrg_entity3d_get_world_position (parts[i + 1u], place);
		else
			lrg_entity3d_get_world_position (tool, place);
		for (k = 0; k < 3; k++)
			where[k] = (gdouble) place[k];
		(void) get_pose (self, self->arms[i].body, m);
		to_local (m, where, out);
		self->arms[i].pin[0] = out[0];
		self->arms[i].pin[1] = out[1];
	}
	if (turret != NULL && self->n_arms > 0)
	{
		gdouble b[16];

		(void) get_pose (self, self->base, b);
		(void) get_pose (self, self->swing_body, m);
		to_local (b, &m[12], self->swing_at);
		(void) get_pose (self, self->arms[0].body, b);
		to_local (m, &b[12], out);
		self->boom_at[0] = out[0];
		self->boom_at[1] = out[1];
	}
	find_cylinders (root, cylinders);
	for (i = 0; i < cylinders->len; i++)
		add_ram (self, LRG_COMPONENT (g_ptr_array_index (cylinders, i)), parts);
	/* every hinge has to have something that moves it */
	for (i = seen = 0; i < self->n_rams; i++)
		seen |= 1u << self->rams[i].arm;
	self->fits = self->n_arms > 0 && seen == (1u << self->n_arms) - 1u && (self->bucket ? self->n_arms == 3u && turret != NULL : self->n_arms == 1u && self->tracks != NULL);
	return self->fits;
}

static void
pull (LrgMachineOperatorComponent *self,
      guint                        arm,
      gdouble                      turns)
{
	guint i;

	for (i = 0; i < self->n_rams; i++)
		if (self->rams[i].arm == arm && self->rams[i].is != NULL)
			g_object_set (self->rams[i].is, "lever", (gfloat) CLAMP (self->rams[i].sign * turns, -1.0, 1.0), NULL);
}

/* How the machine stands, without how it rocks: its own swinging arm rocks it, and hands
 * that answered to that would make it worse. */
static void
follow_stance (LrgMachineOperatorComponent *self,
               gdouble                      dt)
{
	const gdouble share = self->stands ? MIN (dt / 1.5, 1.0) : 1.0;
	gdouble       base[16];

	if (!get_pose (self, self->base, base))
		return;
	self->leans[0] += share * (base[4] - self->leans[0]);
	self->leans[1] += share * (base[6] - self->leans[1]);
	self->leans[2] += share * (base[13] - self->leans[2]);
	self->stands = TRUE;
}

/* the pose from it: turned as the machine is */
static gboolean
get_stance (LrgMachineOperatorComponent *self,
            gdouble                     *m)
{
	gdouble along, size;
	guint   k;

	if (!self->stands)
		follow_stance (self, 0.0);
	if (!get_pose (self, self->base, m))
		return FALSE;
	m[4] = self->leans[0];
	m[6] = self->leans[1];
	m[5] = sqrt (MAX (1.0 - m[4] * m[4] - m[6] * m[6], 0.0));
	m[13] = self->leans[2];
	along = m[0] * m[4] + m[1] * m[5] + m[2] * m[6];
	for (k = 0; k < 3; k++)
		m[k] -= along * m[4 + k];
	size = MAX (sqrt (m[0] * m[0] + m[1] * m[1] + m[2] * m[2]), 1e-9);
	for (k = 0; k < 3; k++)
		m[k] /= size;
	m[8] = m[1] * m[6] - m[2] * m[5];
	m[9] = m[2] * m[4] - m[0] * m[6];
	m[10] = m[0] * m[5] - m[1] * m[4];
	return TRUE;
}

/* How far boom, stick and bucket have to be turned for the teeth to be @way ahead of the
 * swing and @up over it; FALSE: they go as near as they can */
static gboolean
find_turns (LrgMachineOperatorComponent *self,
            gdouble                      way,
            gdouble                      up,
            gdouble                      tilt,
            gdouble                     *turns)
{
	const gdouble c = lrg_det_cos (tilt), s = lrg_det_sin (tilt);
	/* where the pin of the bucket has to be, from that of the boom */
	const gdouble x = way - (c * self->arms[2].pin[0] - s * self->arms[2].pin[1]) - self->boom_at[0];
	const gdouble y = up - (s * self->arms[2].pin[0] + c * self->arms[2].pin[1]) - self->boom_at[1];
	const gdouble far_off = MAX (sqrt (x * x + y * y), 1e-9);
	gdouble       ways[2], stands[2], can, opens, wants[3];
	gboolean      fits;
	guint         i;

	for (i = 0; i < 2; i++)
	{
		ways[i] = sqrt (self->arms[i].pin[0] * self->arms[i].pin[0] + self->arms[i].pin[1] * self->arms[i].pin[1]);
		stands[i] = lrg_det_atan2 (self->arms[i].pin[1], self->arms[i].pin[0]);
	}
	can = CLAMP (far_off, fabs (ways[0] - ways[1]) + 0.05, ways[0] + ways[1] - 0.02);
	opens = CLAMP ((ways[0] * ways[0] + can * can - ways[1] * ways[1]) / (2.0 * ways[0] * can), -1.0, 1.0);
	wants[0] = lrg_det_atan2 (y, x) + lrg_det_atan2 (sqrt (1.0 - opens * opens), opens);
	wants[1] = lrg_det_atan2 (can * y / far_off - ways[0] * lrg_det_sin (wants[0]), can * x / far_off - ways[0] * lrg_det_cos (wants[0]));
	wants[0] = wrap (wants[0] - stands[0]);
	wants[1] = wrap (wants[1] - stands[1] - wants[0]);
	fits = fabs (can - far_off) <= 1e-3;
	for (i = 0; i < 3; i++)
	{
		/* the bucket makes up for what the others do not */
		if (i == 2)
			wants[2] = wrap (tilt - turns[0] - turns[1]);
		turns[i] = CLAMP (wants[i], self->arms[i].ends[0], self->arms[i].ends[1]);
		fits = fits && fabs (turns[i] - wants[i]) < 0.02;
	}
	return fits;
}

/* The levers for the teeth to get to a place; m that they are away from it, -1: it is out
 * of reach, though they go as near as they can.  @rises: m that it may be higher, where the
 * bucket turns that far only up there. */
static gdouble
reach (LrgMachineOperatorComponent *self,
       const gdouble               *place,
       gdouble                      tilt,
       gdouble                      rises)
{
	gdouble  stance[16], base[16], upper[16], parts[3][16], at[3], off[3], turns[3], best[3] = { 0.0, 0.0, 0.0 };
	gdouble  way, round, up, least = 1e9;
	gboolean fits = FALSE;
	guint    i;

	if (!get_stance (self, stance) || !get_pose (self, self->base, base) || !get_pose (self, self->swing_body, upper))
		return -1.0;
	for (i = 0; i < 3; i++)
		if (!get_pose (self, self->arms[i].body, parts[i]))
			return -1.0;
	to_local (stance, place, at);
	for (i = 0; i < 3; i++)
		at[i] -= self->swing_at[i];
	way = sqrt (at[0] * at[0] + at[2] * at[2]);
	/* near the middle there is no way to turn to */
	round = way > 0.5 ? wrap (lrg_det_atan2 (-at[2], at[0]) - get_swing (base, upper)) : 0.0;
	for (up = 0.0; up <= rises && !fits; up += 0.2)
	{
		gdouble lacks;

		fits = find_turns (self, way, at[1] + up, tilt, turns);
		lacks = fabs (wrap (tilt - turns[0] - turns[1] - turns[2]));
		if (fits || lacks < least - 1e-6)
		{
			least = lacks;
			memcpy (best, turns, sizeof best);
		}
	}
	off[0] = best[0] - get_turn (upper, parts[0]);
	off[1] = best[1] - get_turn (parts[0], parts[1]);
	off[2] = best[2] - get_turn (parts[1], parts[2]);
	pull (self, 0, 5.0 * off[0]);
	pull (self, 1, 5.0 * off[1]);
	pull (self, 2, 4.0 * off[2]);
	/* gently at the end: it is heavy, and turns the tracks under it too */
	if (self->swing != NULL)
		g_object_set (self->swing, "motor-velocity", (gfloat) (self->swing_sign * (fabs (round) < 0.015 ? 0.0 : CLAMP (1.5 * round, -0.9, 0.9))), NULL);
	if (!fits)
		return -1.0;
	return fabs (off[0]) * sqrt (self->arms[0].pin[0] * self->arms[0].pin[0] + self->arms[0].pin[1] * self->arms[0].pin[1]) +
	       fabs (off[1]) * sqrt (self->arms[1].pin[0] * self->arms[1].pin[0] + self->arms[1].pin[1] * self->arms[1].pin[1]) +
	       fabs (off[2]) * 1.5 + fabs (round) * way;
}

static void
let_go (LrgMachineOperatorComponent *self)
{
	guint i;

	for (i = 0; i < self->n_arms; i++)
		pull (self, i, 0.0);
	if (self->swing != NULL)
		g_object_set (self->swing, "motor-velocity", 0.0f, NULL);
	if (self->tracks != NULL)
		g_object_set (self->tracks, "left", 0.0f, "right", 0.0f, NULL);
	self->speed = self->lever = 0.0;
}

/* ==== the ground ==== */

/* how high it is, of whatever a tool can cut there; FALSE when there is nothing to cut */
static gboolean
get_height (LrgMachineOperatorComponent *self,
            gdouble                      x,
            gdouble                      z,
            gdouble                     *out)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_GROUND_COMPONENT);
	guint                i;

	for (i = 0; all != NULL && i < all->len; i++)
	{
		LrgGroundComponent *of = LRG_GROUND_COMPONENT (g_ptr_array_index (all, i));
		LrgGround          *ground = lrg_ground_component_get_ground (of);
		gdouble             low[2], high[2];

		if (ground == NULL || !lrg_ground_component_get_area (of, &low[0], &low[1], &high[0], &high[1]) || x < low[0] || x > high[0] || z < low[1] || z > high[1])
			continue;
		*out = lrg_ground_get_height (ground, x, z);
		return TRUE;
	}
	return FALSE;
}

static gboolean
find_place (LrgMachineOperatorComponent *self,
            const gchar                 *name,
            gdouble                     *out)
{
	LrgEntity3D *entity = NULL;
	gfloat       at[3];
	guint        k;

	if (name != NULL && *name != '\0')
	{
		entity = lrg_world3d_find_by_guid (self->world, name);
		if (entity == NULL)
			entity = lrg_world3d_find_by_name (self->world, name);
	}
	if (entity == NULL)
		return FALSE;
	lrg_entity3d_get_world_position (entity, at);
	for (k = 0; k < 3; k++)
		out[k] = (gdouble) at[k];
	return TRUE;
}

/* ==== pushing ==== */

static void
turn_to (LrgMachineOperatorComponent *self,
         LrgMachineWork               work)
{
	self->work = work;
	self->since = 0.0;
	self->slow = 0.0;
}

/* down a ramp, along the floor of the slot and up onto the heap; back; a little deeper */
static void
push (LrgMachineOperatorComponent *self,
      const gdouble               *from,
      const gdouble               *to,
      gdouble                      dt)
{
	const gdouble length = sqrt ((to[0] - from[0]) * (to[0] - from[0]) + (to[2] - from[2]) * (to[2] - from[2]));
	const gdouble way[2] = { (to[0] - from[0]) / length, (to[2] - from[2]) / length };
	const gboolean fills = self->job == LRG_MACHINE_JOB_FILL;
	/* what fills a hole is meant to lie loose at first; under it a little is taken */
	const gdouble bite = self->bite > 0.0f ? (gdouble) self->bite : fills ? 0.5 * BITE_BLADE : BITE_BLADE;
	/* it ends a little earlier each time, on the near side of the heap; at a hole a little
	 * later, for the tracks stay on what is already filled */
	const gdouble ends = fills ? length - 0.6 + 0.3 * MIN (self->done, 5u) : MAX (length - 0.08 * length * MIN (self->done, 5u), 0.5 * length);
	gdouble       base[16], tool[16], edge[3], gone, aside, slants, pace, floor_at, wanted, speed = 0.0, lever = 0.0, turns, up;
	gfloat        velocity[3] = { 0.0f, 0.0f, 0.0f };

	if (!get_pose (self, self->base, base) || !get_pose (self, self->tool_body, tool))
		return;
	(void) lrg_dynamics_world_get_linear_velocity (self->physics, self->base, velocity, NULL);
	to_level (tool, self->tool_at, edge);
	gone = (edge[0] - from[0]) * way[0] + (edge[2] - from[2]) * way[1];
	aside = -(base[12] - from[0]) * way[1] + (base[14] - from[2]) * way[0];
	/* less than 0: it points to the left of the way */
	slants = lrg_det_atan2 (way[0] * base[2] - way[1] * base[0], way[0] * base[0] + way[1] * base[2]);
	pace = (gdouble) velocity[0] * way[0] + (gdouble) velocity[2] * way[1];
	floor_at = self->high[0] + (self->high[1] - self->high[0]) * CLAMP (gone / length, 0.0, 1.0);
	up = edge[1] - floor_at;
	switch (self->work)
	{
	case LRG_MACHINE_WORK_CUTS:
		speed = 0.45;
		wanted = MAX (-0.10 * MAX (gone, 0.0), -MIN (bite * (self->done + (fills ? 0u : 1u)), (gdouble) self->depth + 0.02)) + self->eased;
		/* up onto the heap, or straight on over the edge of the hole */
		if (gone > ends - 1.5 && !fills)
			wanted += 0.30 * (gone - ends + 1.5);
		/* it digs itself in: less of it */
		self->slow = pace < 0.06 && self->since > 2.0 ? self->slow + dt : 0.0;
		if (self->slow > 0.5)
			self->eased = MIN (self->eased + 0.10 * dt, bite * (self->done + 1u) + 0.3);
		lever = CLAMP (6.0 * (wanted - up), -0.7, 0.7);
		if (gone > ends)
		{
			/* what went well is tried a little lower the next time */
			self->eased = MAX (self->eased - 0.12, 0.0);
			turn_to (self, LRG_MACHINE_WORK_LIFTS);
		}
		/* it does not go: back, and take it from the top in thinner layers */
		else if (self->slow > 4.0 || self->since > 10.0 + 4.0 * length)
			turn_to (self, LRG_MACHINE_WORK_LIFTS);
		break;
	case LRG_MACHINE_WORK_LIFTS:
		/* over the heap while it still goes ahead, so that it is spread */
		speed = self->since < 0.7 && !fills ? 0.35 : 0.0;
		lever = 0.9;
		if (up > 0.65 || self->since > 3.0)
		{
			gdouble at, high, deep = 0.0;

			self->done++;
			for (at = 0.2; at < 0.8; at += 0.05)
				if (get_height (self, from[0] + at * (to[0] - from[0]), from[2] + at * (to[2] - from[2]), &high))
					deep = MAX (deep, self->high[0] + at * (self->high[1] - self->high[0]) - high);
			/* of a hole: what is left of it */
			if (fills)
				deep = get_height (self, to[0], to[2], &high) ? self->high[1] - high : 0.0;
			self->reached = deep;
			turn_to (self, LRG_MACHINE_WORK_RETURNS);
		}
		break;
	case LRG_MACHINE_WORK_RETURNS:
		speed = -0.95 * CLAMP (0.4 * (gone + 0.3), 0.15, 1.0);
		if (gone < -0.3)
			turn_to (self, (fills ? self->reached < FULL : self->reached >= (gdouble) self->depth) || (self->times > 0 && self->done >= self->times) ? LRG_MACHINE_WORK_DONE : LRG_MACHINE_WORK_CUTS);
		/* down again on the last metres */
		else if (gone < 2.5)
			lever = CLAMP (3.0 * (0.2 - up), -0.6, 0.6);
		/* the blade holds it: higher */
		self->slow = fabs (pace) < 0.06 && self->since > 2.0 ? self->slow + dt : 0.0;
		if (self->slow > 0.5)
			lever = 0.6;
		break;
	default:
		break;
	}
	self->speed += CLAMP (speed - self->speed, -1.8 * dt, 1.8 * dt);
	self->lever += CLAMP (lever - self->lever, -3.6 * dt, 3.6 * dt);
	/* a slow machine steers little: the slot leads it */
	turns = CLAMP (-0.8 * slants - (self->speed < 0.0 ? -0.25 : 0.25) * aside, -0.25, 0.25);
	g_object_set (self->tracks, "left", (gfloat) CLAMP (self->speed + turns, -1.0, 1.0), "right", (gfloat) CLAMP (self->speed - turns, -1.0, 1.0), NULL);
	pull (self, 0, self->lever);
}

/* ==== digging ==== */

/* Where the teeth go for one bucket: @along the hole from its middle, 1: half its length to
 * the far end; @up from the floor of it, or, where @over, from the ground beside. */
typedef struct
{
	LrgMachineWork work;
	gdouble        along, up;
	gboolean       over;
	gdouble        tilt;
	gdouble        seconds;
} Reach;

static const Reach bucket_way[] = {
	{ LRG_MACHINE_WORK_CUTS, 1.05, 0.5, FALSE, 0.45, 2.2 },
	{ LRG_MACHINE_WORK_CUTS, 0.85, -0.45, FALSE, 0.45, 1.5 },
	{ LRG_MACHINE_WORK_CUTS, -0.30, -0.62, FALSE, 0.25, 2.4 },
	{ LRG_MACHINE_WORK_CUTS, -1.05, -0.35, FALSE, -0.6, 1.9 },
	{ LRG_MACHINE_WORK_LIFTS, -0.60, 1.6, TRUE, -1.0, 2.3 },
	{ LRG_MACHINE_WORK_CARRIES, -0.7, 2.3, TRUE, -0.9, 2.6 },
	{ LRG_MACHINE_WORK_EMPTIES, 0.0, 2.3, TRUE, 1.45, 3.0 },
	{ LRG_MACHINE_WORK_RETURNS, 0.7, 2.0, TRUE, 0.4, 2.3 }
};

static void
dig (LrgMachineOperatorComponent *self,
     const gdouble               *from,
     const gdouble               *to,
     gdouble                      dt)
{
	const Reach  *is = &bucket_way[MIN (self->part, G_N_ELEMENTS (bucket_way) - 1u)];
	const gboolean heap = is->work == LRG_MACHINE_WORK_CARRIES || is->work == LRG_MACHINE_WORK_EMPTIES;
	const gdouble *at = heap ? to : from;
	const gdouble  bite = self->bite > 0.0f ? (gdouble) self->bite : BITE_BUCKET;
	const gdouble  deeper = MIN (bite * self->done, MAX ((gdouble) self->depth - 0.55, 0.0));
	gdouble        base[16], middle[3], way[2], far_off, place[3], high, off;
	gfloat         load = 0.0f;

	(void) dt;
	if (!get_pose (self, self->base, base))
		return;
	to_level (base, self->swing_at, middle);
	way[0] = at[0] - middle[0];
	way[1] = at[2] - middle[2];
	far_off = MAX (sqrt (way[0] * way[0] + way[1] * way[1]), 1e-6);
	way[0] /= far_off;
	way[1] /= far_off;
	place[0] = at[0] + way[0] * is->along * (heap ? 1.3 : 0.5 * (gdouble) self->length);
	place[2] = at[2] + way[1] * is->along * (heap ? 1.3 : 0.5 * (gdouble) self->length);
	place[1] = self->high[heap ? 1 : 0] + is->up - (is->over ? 0.0 : deeper);
	/* over what lies there by now */
	if (heap && get_height (self, at[0], at[2], &high))
		place[1] = MAX (place[1], high + 1.7);
	off = reach (self, place, is->tilt, is->work == LRG_MACHINE_WORK_EMPTIES ? 1.6 : 0.0);
	self->work = is->work;
	g_object_get (self->tool, "load", &load, NULL);
	/* there, or as near as it gets; a deeper hole takes longer, and the bucket has to be empty */
	if (!((off >= 0.0 && off < 0.25 && self->since > 0.6 * is->seconds && (is->work != LRG_MACHINE_WORK_EMPTIES || load < 60.0f)) ||
	      self->since > 1.4 * is->seconds + (is->over ? 0.4 : 0.8) * deeper + (is->work == LRG_MACHINE_WORK_EMPTIES ? 2.0 : 0.0)))
		return;
	self->since = 0.0;
	if (++self->part < G_N_ELEMENTS (bucket_way))
		return;
	self->part = 0;
	self->done++;
	if (get_height (self, from[0], from[2], &high))
		self->reached = self->high[0] - high;
	if (self->reached >= (gdouble) self->depth || (self->times > 0 && self->done >= self->times))
		turn_to (self, LRG_MACHINE_WORK_DONE);
}

/* ==== a step ==== */

/* whether it can be done from where it stands */
static gboolean
begin (LrgMachineOperatorComponent *self,
       const gdouble               *from,
       const gdouble               *to)
{
	const gdouble far_off = sqrt ((to[0] - from[0]) * (to[0] - from[0]) + (to[2] - from[2]) * (to[2] - from[2]));
	gdouble       base[16], middle[3], most;
	guint         i;

	self->part = self->done = 0;
	self->reached = 0.0;
	if (!get_height (self, from[0], from[2], &self->high[0]) || !get_height (self, to[0], to[2], &self->high[1]) || !get_pose (self, self->base, base))
		return FALSE;
	if (self->job != LRG_MACHINE_JOB_DIG)
	{
		const gdouble ahead = (from[0] - base[12]) * (to[0] - from[0]) + (from[2] - base[14]) * (to[2] - from[2]);

		/* a hole is filled up to where the earth comes from */
		if (self->job == LRG_MACHINE_JOB_FILL)
		{
			if (self->high[0] - self->high[1] < FULL)
				return FALSE;
			self->high[1] = self->high[0];
		}
		/* behind the place, and towards it */
		return !self->bucket && far_off > 3.0 && ahead > 0.0 && base[0] * (to[0] - from[0]) + base[2] * (to[2] - from[2]) > 0.8 * far_off;
	}
	if (!self->bucket || far_off < 1.5)
		return FALSE;
	to_level (base, self->swing_at, middle);
	most = self->boom_at[0];
	for (i = 0; i < 3; i++)
		most += sqrt (self->arms[i].pin[0] * self->arms[i].pin[0] + self->arms[i].pin[1] * self->arms[i].pin[1]);
	for (i = 0; i < 2; i++)
	{
		const gdouble *at = i == 0 ? from : to;
		const gdouble  is = sqrt ((at[0] - middle[0]) * (at[0] - middle[0]) + (at[2] - middle[2]) * (at[2] - middle[2]));

		/* not under itself, and with something left to go down by */
		if (is + (i == 0 ? 0.5 * (gdouble) self->length : 0.0) > 0.85 * most || is - (i == 0 ? 0.5 * (gdouble) self->length : 0.0) < 0.35 * most)
			return FALSE;
	}
	return TRUE;
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgMachineOperatorComponent *self = LRG_MACHINE_OPERATOR_COMPONENT (client);
	gdouble                      from[3], to[3];

	self->physics = physics;
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		return;
	if (self->measured && self->bucket)
		follow_stance (self, (gdouble) dt);
	if (self->job == LRG_MACHINE_JOB_REST)
	{
		/* once: then they are free for others */
		if (self->work != LRG_MACHINE_WORK_RESTS)
			let_go (self);
		self->work = LRG_MACHINE_WORK_RESTS;
		self->begun = FALSE;
		return;
	}
	if (!measure (self))
	{
		if (self->measured)
			self->work = LRG_MACHINE_WORK_CANNOT;
		return;
	}
	if (self->work == LRG_MACHINE_WORK_DONE || self->work == LRG_MACHINE_WORK_CANNOT)
		return;
	if (!find_place (self, self->from, from) || !find_place (self, self->to, to) || (!self->begun && !begin (self, from, to)))
	{
		let_go (self);
		self->work = LRG_MACHINE_WORK_CANNOT;
		return;
	}
	if (!self->begun)
		turn_to (self, LRG_MACHINE_WORK_CUTS);
	self->begun = TRUE;
	if (self->tool == NULL || (self->tracks == NULL && !self->bucket))
		self->work = LRG_MACHINE_WORK_CANNOT;
	else if (self->job != LRG_MACHINE_JOB_DIG)
		push (self, from, to, (gdouble) dt);
	else
		dig (self, from, to, (gdouble) dt);
	self->since += (gdouble) dt;
	if (self->work == LRG_MACHINE_WORK_DONE || self->work == LRG_MACHINE_WORK_CANNOT)
		let_go (self);
}

static void
client_post_step (GObject          *client,
                  LrgDynamicsWorld *physics,
                  gfloat            dt)
{
	LrgMachineOperatorComponent *self = LRG_MACHINE_OPERATOR_COMPONENT (client);

	(void) physics;
	(void) dt;
	if (self->work == self->told)
		return;
	self->told = self->work;
	/* who is told may take the entity away */
	if (self->work == LRG_MACHINE_WORK_DONE || self->work == LRG_MACHINE_WORK_CANNOT)
		g_signal_emit (self, signals[SIGNAL_DONE], 0, self->work == LRG_MACHINE_WORK_DONE);
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *before,
                        LrgDynamicsWorld *now)
{
	LrgMachineOperatorComponent *self = LRG_MACHINE_OPERATOR_COMPONENT (client);

	(void) before;
	(void) now;
	forget_machine (self);
}

static const LrgPhysicsClientClass operator_client = { client_physics_changed, client_pre_step, client_post_step, NULL };

static void
lrg_machine_operator_component_world_entered (LrgComponent *component,
                                              LrgWorld3D   *world)
{
	LrgMachineOperatorComponent *self = LRG_MACHINE_OPERATOR_COMPONENT (component);

	self->world = world;
	/* before the tracks and the pumps, so that its hands count in the same step */
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_COLLIDER, &operator_client);
}

static void
lrg_machine_operator_component_world_exited (LrgComponent *component,
                                             LrgWorld3D   *world)
{
	LrgMachineOperatorComponent *self = LRG_MACHINE_OPERATOR_COMPONENT (component);

	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	forget_machine (self);
	self->world = NULL;
	self->physics = NULL;
}

gdouble
lrg_machine_operator_component_reach (LrgMachineOperatorComponent *self,
                                      gdouble                      x,
                                      gdouble                      y,
                                      gdouble                      z,
                                      gdouble                      tilt)
{
	const gdouble place[3] = { x, y, z };

	g_return_val_if_fail (LRG_IS_MACHINE_OPERATOR_COMPONENT (self), -1.0);
	g_return_val_if_fail (isfinite (x) && isfinite (y) && isfinite (z) && isfinite (tilt), -1.0);

	if (self->world == NULL)
		return -1.0;
	self->physics = lrg_world3d_get_physics (self->world);
	if (self->physics == NULL || !measure (self) || !self->bucket)
		return -1.0;
	return reach (self, place, tilt, 0.0);
}

/* ==== saving ==== */

static void
list_numbers (LrgMachineOperatorComponent  *self,
              gdouble                     **out)
{
	out[0] = &self->since;
	out[1] = &self->speed;
	out[2] = &self->lever;
	out[3] = &self->high[0];
	out[4] = &self->high[1];
	out[5] = &self->eased;
	out[6] = &self->slow;
	out[7] = &self->reached;
	out[8] = &self->leans[0];
	out[9] = &self->leans[1];
	out[10] = &self->leans[2];
}

static void
lrg_machine_operator_component_save_state (LrgSimStateful *stateful,
                                           LrgStateBuffer *buffer)
{
	LrgMachineOperatorComponent *self = LRG_MACHINE_OPERATOR_COMPONENT (stateful);
	gdouble                     *numbers[NUMBERS];
	guint                        i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, (guint32) self->job | (guint32) self->work << 4 | (guint32) self->told << 8 | self->part << 12 | (self->begun ? 1u << 16 : 0u) | (self->stands ? 1u << 17 : 0u));
	lrg_state_buffer_write_uint32 (buffer, self->done);
	list_numbers (self, numbers);
	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
	lrg_state_buffer_write_string (buffer, self->from != NULL ? self->from : "");
	lrg_state_buffer_write_string (buffer, self->to != NULL ? self->to : "");
}

static gboolean
lrg_machine_operator_component_load_state (LrgSimStateful  *stateful,
                                           LrgStateBuffer  *buffer,
                                           GError         **error)
{
	LrgMachineOperatorComponent *self = LRG_MACHINE_OPERATOR_COMPONENT (stateful);
	const guint32                version = lrg_state_buffer_read_uint32 (buffer);
	const guint32                bits = lrg_state_buffer_read_uint32 (buffer);
	const guint32                done = lrg_state_buffer_read_uint32 (buffer);
	gdouble                     *numbers[NUMBERS];
	gdouble                      is[NUMBERS];
	g_autofree gchar            *from = NULL, *to = NULL;
	gboolean                     fits;
	guint                        i;

	for (i = 0; i < G_N_ELEMENTS (is); i++)
		is[i] = lrg_state_buffer_read_double (buffer);
	from = lrg_state_buffer_read_string (buffer);
	to = lrg_state_buffer_read_string (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	fits = version == STATE_VERSION && bits < 1u << 18 && (bits & 15u) <= LRG_MACHINE_JOB_FILL && (bits >> 4 & 15u) <= LRG_MACHINE_WORK_CANNOT &&
	       (bits >> 8 & 15u) <= LRG_MACHINE_WORK_CANNOT && (bits >> 12 & 15u) < G_N_ELEMENTS (bucket_way) && from != NULL && to != NULL;
	for (i = 0; i < G_N_ELEMENTS (is); i++)
		fits = fits && fabs (is[i]) <= 1e7;
	if (!fits || fabs (is[1]) > 1.0 || fabs (is[2]) > 1.0 || fabs (is[8]) > 1.0 || fabs (is[9]) > 1.0)
	{
		g_set_error_literal (error, LRG_MOTOR_DRIVER_ERROR, LRG_MOTOR_DRIVER_ERROR_STATE, "This is not the state of somebody who works a machine");
		return FALSE;
	}
	self->job = (LrgMachineJob) (bits & 15u);
	self->work = (LrgMachineWork) (bits >> 4 & 15u);
	self->told = (LrgMachineWork) (bits >> 8 & 15u);
	self->part = bits >> 12 & 15u;
	self->begun = (bits >> 16 & 1u) != 0;
	self->stands = (bits >> 17 & 1u) != 0;
	self->done = done;
	list_numbers (self, numbers);
	for (i = 0; i < G_N_ELEMENTS (is); i++)
		*numbers[i] = is[i];
	g_free (self->from);
	self->from = (gchar *) g_steal_pointer (&from);
	g_free (self->to);
	self->to = (gchar *) g_steal_pointer (&to);
	return TRUE;
}

static const gchar *
lrg_machine_operator_component_get_state_id (LrgSimStateful *stateful)
{
	LrgMachineOperatorComponent *self = LRG_MACHINE_OPERATOR_COMPONENT (stateful);

	return _lrg_make_save_id (LRG_COMPONENT (self), "machine-operator", &self->save_id);
}

static void
lrg_machine_operator_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_machine_operator_component_get_state_id;
	iface->save_state = lrg_machine_operator_component_save_state;
	iface->load_state = lrg_machine_operator_component_load_state;
}

static const gchar *
lrg_machine_operator_component_get_save_id (LrgSaveable *saveable)
{
	return lrg_machine_operator_component_get_state_id (LRG_SIM_STATEFUL (saveable));
}

static gboolean
lrg_machine_operator_component_save (LrgSaveable     *saveable,
                                     LrgSaveContext  *context,
                                     GError         **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autofree gchar         *text = NULL;

	(void) error;
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (saveable), buffer);
	text = _lrg_make_to_text (buffer);
	lrg_save_context_write_string (context, "operator", text);
	return TRUE;
}

static gboolean
lrg_machine_operator_component_load (LrgSaveable     *saveable,
                                     LrgSaveContext  *context,
                                     GError         **error)
{
	const gchar              *text = lrg_save_context_read_string (context, "operator", NULL);
	g_autoptr(LrgStateBuffer) buffer = NULL;

	if (text == NULL)
		return TRUE;
	buffer = _lrg_make_from_text (text);
	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (saveable), buffer, error);
}

static void
lrg_machine_operator_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_machine_operator_component_get_save_id;
	iface->save = lrg_machine_operator_component_save;
	iface->load = lrg_machine_operator_component_load;
}

/* ==== the object ==== */

LrgMachineOperatorComponent *
lrg_machine_operator_component_new (void)
{
	return g_object_new (LRG_TYPE_MACHINE_OPERATOR_COMPONENT, NULL);
}

static void
lrg_machine_operator_component_get_property (GObject    *object,
                                             guint       prop_id,
                                             GValue     *value,
                                             GParamSpec *pspec)
{
	LrgMachineOperatorComponent *self = LRG_MACHINE_OPERATOR_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_JOB: g_value_set_enum (value, self->job); break;
	case PROP_FROM: g_value_set_string (value, self->from); break;
	case PROP_TO: g_value_set_string (value, self->to); break;
	case PROP_DEPTH: g_value_set_float (value, self->depth); break;
	case PROP_BITE: g_value_set_float (value, self->bite); break;
	case PROP_LENGTH: g_value_set_float (value, self->length); break;
	case PROP_TIMES: g_value_set_uint (value, self->times); break;
	case PROP_WORK: g_value_set_enum (value, self->work); break;
	case PROP_DONE: g_value_set_uint (value, self->done); break;
	case PROP_REACHED: g_value_set_float (value, (gfloat) self->reached); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

/* another job, or another place: from the beginning */
static void
begin_anew (LrgMachineOperatorComponent *self)
{
	self->begun = FALSE;
	if (self->work == LRG_MACHINE_WORK_DONE || self->work == LRG_MACHINE_WORK_CANNOT)
		self->work = LRG_MACHINE_WORK_CUTS;
}

static void
lrg_machine_operator_component_set_property (GObject      *object,
                                             guint         prop_id,
                                             const GValue *value,
                                             GParamSpec   *pspec)
{
	LrgMachineOperatorComponent *self = LRG_MACHINE_OPERATOR_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_JOB: self->job = (LrgMachineJob) g_value_get_enum (value); begin_anew (self); break;
	case PROP_FROM: g_free (self->from); self->from = g_value_dup_string (value); begin_anew (self); break;
	case PROP_TO: g_free (self->to); self->to = g_value_dup_string (value); begin_anew (self); break;
	case PROP_DEPTH: self->depth = g_value_get_float (value); break;
	case PROP_BITE: self->bite = g_value_get_float (value); break;
	case PROP_LENGTH: self->length = g_value_get_float (value); break;
	case PROP_TIMES: self->times = g_value_get_uint (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_machine_operator_component_finalize (GObject *object)
{
	LrgMachineOperatorComponent *self = LRG_MACHINE_OPERATOR_COMPONENT (object);

	forget_machine (self);
	g_clear_pointer (&self->from, g_free);
	g_clear_pointer (&self->to, g_free);
	g_clear_pointer (&self->save_id, g_free);
	G_OBJECT_CLASS (lrg_machine_operator_component_parent_class)->finalize (object);
}

static void
lrg_machine_operator_component_class_init (LrgMachineOperatorComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS, ro = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_machine_operator_component_finalize;
	object_class->get_property = lrg_machine_operator_component_get_property;
	object_class->set_property = lrg_machine_operator_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_machine_operator_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_machine_operator_component_world_exited;

	/**
	 * LrgMachineOperatorComponent:job:
	 *
	 * `rest`, `push` or `dig`, see #LrgMachineJob.
	 *
	 * Since: 0.50
	 */
	properties[PROP_JOB] = g_param_spec_enum ("job", NULL, "What it does", LRG_TYPE_MACHINE_JOB, LRG_MACHINE_JOB_REST, rw);

	/**
	 * LrgMachineOperatorComponent:from:
	 *
	 * The entity where it cuts, by its GUID or its name: where pushing begins, or the middle
	 * of the hole.
	 *
	 * Since: 0.50
	 */
	properties[PROP_FROM] = g_param_spec_string ("from", NULL, "The entity where it cuts, by GUID or name", NULL, rw);

	/**
	 * LrgMachineOperatorComponent:to:
	 *
	 * The entity where the earth goes, by its GUID or its name.
	 *
	 * Since: 0.50
	 */
	properties[PROP_TO] = g_param_spec_string ("to", NULL, "The entity where the earth goes, by GUID or name", NULL, rw);

	/**
	 * LrgMachineOperatorComponent:depth:
	 *
	 * Metres below the ground of the beginning that it stops at.
	 *
	 * Since: 0.50
	 */
	properties[PROP_DEPTH] = g_param_spec_float ("depth", NULL, "How deep it is to be (m)", 0.01f, 20.0f, 0.3f, rw);

	/**
	 * LrgMachineOperatorComponent:bite:
	 *
	 * Metres that it goes deeper each time; 0: 0.12 with a blade, 0.36 with a bucket.
	 *
	 * Since: 0.50
	 */
	properties[PROP_BITE] = g_param_spec_float ("bite", NULL, "Deeper each time by (m), 0: what is usual", 0.0f, 2.0f, 0.0f, rw);

	/**
	 * LrgMachineOperatorComponent:length:
	 *
	 * Metres from one end of a hole to the other.
	 *
	 * Since: 0.50
	 */
	properties[PROP_LENGTH] = g_param_spec_float ("length", NULL, "How long the hole is (m)", 1.0f, 10.0f, 2.6f, rw);

	/**
	 * LrgMachineOperatorComponent:times:
	 *
	 * Buckets or passes at most; 0: until it is deep enough.
	 *
	 * Since: 0.50
	 */
	properties[PROP_TIMES] = g_param_spec_uint ("times", NULL, "Buckets or passes at most, 0: until it is deep enough", 0, G_MAXUINT, 0, rw);

	/**
	 * LrgMachineOperatorComponent:work:
	 *
	 * What it does right now, see #LrgMachineWork.
	 *
	 * Since: 0.50
	 */
	properties[PROP_WORK] = g_param_spec_enum ("work", NULL, "What it does right now", LRG_TYPE_MACHINE_WORK, LRG_MACHINE_WORK_RESTS, ro);

	/**
	 * LrgMachineOperatorComponent:done:
	 *
	 * Buckets or passes so far.
	 *
	 * Since: 0.50
	 */
	properties[PROP_DONE] = g_param_spec_uint ("done", NULL, "Buckets or passes so far", 0, G_MAXUINT, 0, ro);

	/**
	 * LrgMachineOperatorComponent:reached:
	 *
	 * Metres that it is deep by now, seen after each bucket or pass.
	 *
	 * Since: 0.50
	 */
	properties[PROP_REACHED] = g_param_spec_float ("reached", NULL, "How deep it is by now (m)", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, ro);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgMachineOperatorComponent::finished:
	 * @self: the component
	 * @good: whether it is done; %FALSE: it cannot do that
	 *
	 * It has let go of the levers. It is told after the step.
	 *
	 * Since: 0.50
	 */
	signals[SIGNAL_DONE] = g_signal_new ("finished", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_BOOLEAN);
}

static void
lrg_machine_operator_component_init (LrgMachineOperatorComponent *self)
{
	self->depth = 0.3f;
	self->length = 2.6f;
	self->base = self->tool_body = self->swing_body = LRG_PHYSICS_NO_BODY;
}
