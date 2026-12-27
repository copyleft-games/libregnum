/* lrg-machine-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * All that turns in a level.  Its parts are taken up in the order of the level, so they
 * have the same names and numbers wherever it is loaded.
 *
 * It goes hand in hand with the wiring: before a step each motor is told what the
 * wiring has for it, after it the wiring is told what the motor makes against that.
 * Which of the two components steps first does not matter but for one step.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../electric/lrg-electric-part-private.h"
#include "../lrg-log.h"
#include "../physics/lrg-joint-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../world3d/components/lrg-joint-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "lrg-machine-private.h"

#define STATE_VERSION 1
#define MOST_NUMBERS  8
/* of the volts on its plate for its speed, that a regulated generator can make */
#define EXCITED 1.25

typedef enum
{
	PART_SHAFT,
	PART_GEARBOX,
	PART_WINCH,
	PART_MOTOR,
	N_PARTS
} PartKind;

struct _LrgMachineComponent
{
	LrgComponent   parent_instance;

	LrgDriveTrain *train;
	LrgWorld3D    *home;      /* weak: whose parts it has */
	gchar         *save_id;
	GVariant      *saved;     /* waits for the parts to be there */
};

/* What a component is in the train, whichever it is. */
typedef struct
{
	LrgComponent *component;  /* held */
	PartKind      kind;
	MachinePlace *place;
} Part;

static void lrg_machine_component_saveable_init (LrgSaveableInterface *iface);
static void lrg_machine_component_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgMachineComponent, lrg_machine_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_machine_component_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_machine_component_stateful_init))

static gboolean
is_on (LrgComponent *c)
{
	LrgEntity3D *entity = lrg_component_get_entity (c);

	return lrg_component_get_enabled (c) && entity != NULL && lrg_entity3d_is_active_in_hierarchy (entity);
}

LrgMachineComponent *
lrg_machine_component_find (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);

	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_MACHINE_COMPONENT);
	for (i = 0; i < all->len; i++)
		if (is_on (g_ptr_array_index (all, i)))
			return g_ptr_array_index (all, i);
	return NULL;
}

LrgDriveTrain *
lrg_machine_component_get_train (LrgMachineComponent *self)
{
	g_return_val_if_fail (LRG_IS_MACHINE_COMPONENT (self), NULL);
	return self->train;
}

/* ==========================================================================
 * Its parts
 * ========================================================================== */

static void
clear_part (gpointer data)
{
	g_clear_object (&((Part *) data)->component);
}

static MachinePlace *
get_place (LrgComponent *c)
{
	if (LRG_IS_SHAFT_COMPONENT (c))
		return &LRG_SHAFT_COMPONENT (c)->place;
	if (LRG_IS_GEARBOX_COMPONENT (c))
		return &LRG_GEARBOX_COMPONENT (c)->place;
	if (LRG_IS_WINCH_COMPONENT (c))
		return &LRG_WINCH_COMPONENT (c)->place;
	if (LRG_IS_MOTOR_COMPONENT (c))
		return _lrg_motor_component_get_place (LRG_MOTOR_COMPONENT (c));
	return NULL;
}

/* All in the level that can be a part, held on to: first the shafts, on which the
 * others are. */
static GArray *
list_parts (LrgWorld3D *world)
{
	const GType types[N_PARTS] = { LRG_TYPE_SHAFT_COMPONENT, LRG_TYPE_GEARBOX_COMPONENT, LRG_TYPE_WINCH_COMPONENT, LRG_TYPE_MOTOR_COMPONENT };
	GArray     *out = g_array_new (FALSE, FALSE, sizeof (Part));
	guint       k;
	guint       i;

	g_array_set_clear_func (out, clear_part);
	for (k = 0; world != NULL && k < N_PARTS; k++)
	{
		g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, types[k]);

		for (i = 0; i < all->len; i++)
		{
			Part part;

			part.component = g_object_ref (g_ptr_array_index (all, i));
			part.kind = (PartKind) k;
			part.place = get_place (part.component);
			g_array_append_val (out, part);
		}
	}
	return out;
}

#define PART(parts, i) (&g_array_index ((parts), Part, (i)))

/* It is no part of any machine any more. */
static void
leave (const Part *part)
{
	MachinePlace *place = part->place;

	if (place->train == NULL && place->name == NULL)
		return;
	if (place->train != NULL)
	{
		if (place->id != 0)
			(void) lrg_drive_train_remove (place->train, place->id);
		if (place->own != 0)
			(void) lrg_drive_train_remove (place->train, place->own);
	}
	_lrg_machine_place_clear (place);
	if (part->kind == PART_SHAFT)
		_lrg_shaft_component_rest (LRG_SHAFT_COMPONENT (part->component));
	else if (part->kind == PART_MOTOR)
		_lrg_motor_component_set_turned (LRG_MOTOR_COMPONENT (part->component), FALSE);
	else if (part->kind == PART_WINCH)
		LRG_WINCH_COMPONENT (part->component)->tension = 0.0;
}

void
_lrg_machine_part_leave (LrgComponent *component)
{
	Part part;

	part.component = component;
	part.place = get_place (component);
	part.kind = LRG_IS_SHAFT_COMPONENT (component) ? PART_SHAFT :
	            LRG_IS_GEARBOX_COMPONENT (component) ? PART_GEARBOX : LRG_IS_WINCH_COMPONENT (component) ? PART_WINCH : PART_MOTOR;
	leave (&part);
}

/* Named as its entity, and from the second of that kind and name on with a number. */
static gchar *
name_part (GArray     *parts,
           const Part *part)
{
	const gchar *entity = lrg_entity3d_get_name (lrg_component_get_entity (part->component));
	const gchar *want = entity != NULL && *entity != '\0' ? entity : "part";
	gchar       *name = g_strdup (want);
	guint        n;
	guint        i;

	for (n = 2;; n++)
	{
		for (i = 0; i < parts->len; i++)
			if (PART (parts, i)->kind == part->kind && g_strcmp0 (PART (parts, i)->place->name, name) == 0)
				break;
		if (i == parts->len)
			return name;
		g_free (name);
		name = g_strdup_printf ("%s#%u", want, n);
	}
}

static guint
find_shaft_of (GArray      *parts,
               LrgEntity3D *entity)
{
	guint i;

	for (i = 0; entity != NULL && i < parts->len; i++)
	{
		const Part *part = PART (parts, i);

		if (part->place->train == NULL || lrg_component_get_entity (part->component) != entity)
			continue;
		if (part->kind == PART_SHAFT && part->place->id != 0)
			return part->place->id;
		if (part->place->own != 0)
			return part->place->own;
	}
	return 0;
}

guint
lrg_machine_component_find_shaft (LrgMachineComponent *self,
                                  LrgEntity3D         *entity)
{
	g_autoptr(GArray) parts = NULL;

	g_return_val_if_fail (LRG_IS_MACHINE_COMPONENT (self), 0);
	g_return_val_if_fail (LRG_IS_ENTITY3D (entity), 0);

	parts = list_parts (self->home);
	return find_shaft_of (parts, entity);
}

/* The shaft that @text means: that of the entity with this path, GUID or name, or of
 * its own.  0 when there is none. */
static guint
resolve (GArray      *parts,
         LrgWorld3D  *world,
         const Part  *part,
         const gchar *text)
{
	LrgEntity3D *entity;

	if (text == NULL || *text == '\0')
		return find_shaft_of (parts, lrg_component_get_entity (part->component));
	entity = lrg_world3d_find_by_path (world, text);
	if (entity == NULL)
		entity = lrg_world3d_find_by_guid (world, text);
	if (entity == NULL)
		entity = lrg_world3d_find_by_name (world, text);
	return find_shaft_of (parts, entity);
}

static const gchar *
say_name (const Part *part)
{
	return part->place->name != NULL ? part->place->name : "?";
}

static void
describe_shaft (const LrgShaftComponent *is,
                LrgDriveShaft           *out)
{
	out->inertia = (gdouble) is->inertia;
	out->friction = (gdouble) is->friction;
	out->drag = (gdouble) is->drag;
	out->load = (gdouble) is->load;
	out->load_speed = (gdouble) is->load_rpm * MACHINE_RPM;
	out->law = is->law;
	out->drive = (gdouble) is->drive * (gdouble) is->throttle;
	out->drive_speed = (gdouble) is->drive_rpm * MACHINE_RPM;
	out->torque = (gdouble) is->torque;
}

/* A shaft for a motor or a winch whose entity has none. */
static void
make_own (LrgMachineComponent *self,
          const Part          *part)
{
	g_autoptr(GError) error = NULL;
	LrgDriveShaft     shaft;

	memset (&shaft, 0, sizeof shaft);
	/* it is given what it weighs before each step */
	shaft.inertia = 1.0;
	part->place->own = lrg_drive_train_add_shaft (self->train, &shaft, &error);
	if (part->place->own == 0)
		lrg_warning (LRG_LOG_DOMAIN_CORE, "'%s' cannot turn: %s", say_name (part), error->message);
}

static void
place_gearbox (LrgMachineComponent *self,
               GArray              *parts,
               LrgWorld3D          *world,
               const Part          *part)
{
	LrgGearboxComponent *box = LRG_GEARBOX_COMPONENT (part->component);
	MachinePlace        *place = part->place;
	LrgDriveLink         link = box->is;
	g_autoptr(GError)    error = NULL;
	const gboolean       second = link.kind == LRG_DRIVE_LINK_DIFFERENTIAL;
	LrgDriveLink         had;

	link.a = resolve (parts, world, part, box->from);
	link.b = box->to != NULL && *box->to != '\0' ? resolve (parts, world, part, box->to) : 0;
	link.c = second && box->second != NULL && *box->second != '\0' ? resolve (parts, world, part, box->second) : 0;
	/* one that is as it was keeps what it carries */
	if (!box->broken && lrg_drive_train_get_link (self->train, place->id, &had) && had.kind == link.kind && had.a == link.a && had.b == link.b &&
	    had.c == link.c && had.efficiency == link.efficiency && had.most == link.most)
		return;
	if (place->id != 0)
		(void) lrg_drive_train_remove (self->train, place->id);
	place->id = 0;
	if (box->broken)
		return;
	/* an end that is not there is not the housing: that would lock what it joins */
	if (link.a == 0 || (link.b == 0 && box->to != NULL && *box->to != '\0') || (second && (link.b == 0 || link.c == 0)))
	{
		lrg_info (LRG_LOG_DOMAIN_CORE, "gearbox3d '%s' has no shaft at one of its ends yet", say_name (part));
		return;
	}
	place->id = lrg_drive_train_add_link (self->train, &link, &error);
	if (place->id == 0)
		lrg_warning (LRG_LOG_DOMAIN_CORE, "gearbox3d '%s' joins nothing: %s", say_name (part), error->message);
}

static void
place_motor (LrgMachineComponent *self,
             GArray              *parts,
             LrgWorld3D          *world,
             const Part          *part)
{
	LrgMotorComponent *motor = LRG_MOTOR_COMPONENT (part->component);
	MachinePlace      *place = part->place;
	MotorPlate         plate;
	guint              shaft;

	_lrg_motor_component_get_plate (motor, &plate);
	shaft = resolve (parts, world, part, plate.shaft);
	if (place->id == 0 || shaft != place->shaft)
	{
		g_autoptr(GError) error = NULL;

		if (place->id != 0)
			(void) lrg_drive_train_remove (self->train, place->id);
		place->id = 0;
		place->shaft = shaft;
		plate.drive.shaft = shaft;
		if (shaft != 0)
		{
			place->id = lrg_drive_train_add_motor (self->train, &plate.drive, &error);
			if (place->id == 0)
				lrg_warning (LRG_LOG_DOMAIN_CORE, "'%s' turns nothing: %s", say_name (part), error->message);
		}
	}
	_lrg_motor_component_set_turned (motor, place->id != 0);
}

static void
place_winch (LrgMachineComponent *self,
             GArray              *parts,
             LrgWorld3D          *world,
             const Part          *part)
{
	LrgWinchComponent *winch = LRG_WINCH_COMPONENT (part->component);
	MachinePlace      *place = part->place;
	const guint        shaft = resolve (parts, world, part, winch->shaft);
	LrgDriveReading    now;
	LrgDriveLink       stop;

	if (place->id != 0 && shaft == place->shaft)
		return;
	if (place->id != 0)
		(void) lrg_drive_train_remove (self->train, place->id);
	place->id = 0;
	place->shaft = shaft;
	if (shaft == 0 || !lrg_drive_train_read (self->train, shaft, &now))
		return;
	/* what is wound up already is; from here on it counts what this shaft turns */
	winch->turned = now.turned;
	winch->speed = now.speed;
	winch->faster = 0.0;
	/* at the end of the rope: backward only */
	memset (&stop, 0, sizeof stop);
	stop.kind = LRG_DRIVE_LINK_FREEWHEEL;
	stop.a = shaft;
	stop.ratio = 1.0;
	stop.efficiency = 1.0;
	place->id = lrg_drive_train_add_link (self->train, &stop, NULL);
}

/* Takes up what is new or has changed, and lets go of what is off. */
static GArray *
gather (LrgMachineComponent *self,
        LrgWorld3D          *world)
{
	GArray  *parts = list_parts (world);
	gboolean changed = FALSE;
	guint    i;

	if (self->home != world)
		g_set_weak_pointer (&self->home, world);
	for (i = 0; i < parts->len; i++)
	{
		const Part   *part = PART (parts, i);
		MachinePlace *place = part->place;
		LrgDriveReading there;

		if (!is_on (part->component))
		{
			if (place->train != NULL)
			{
				leave (part);
				changed = TRUE;
			}
			continue;
		}
		/* with a shaft that has gone went what was on it */
		if (!place->placed || (place->train == self->train && place->id != 0 && !lrg_drive_train_read (self->train, place->id, &there)))
			changed = TRUE;
		if (place->train == self->train)
			continue;
		leave (part);
		place->name = name_part (parts, part);
		g_set_weak_pointer (&place->train, self->train);
		if (part->kind == PART_SHAFT)
		{
			LrgShaftComponent *is = LRG_SHAFT_COMPONENT (part->component);
			g_autoptr(GError)  error = NULL;
			LrgDriveShaft      shaft;

			memset (&shaft, 0, sizeof shaft);
			describe_shaft (is, &shaft);
			shaft.speed = (gdouble) is->rpm * MACHINE_RPM;
			place->id = lrg_drive_train_add_shaft (self->train, &shaft, &error);
			if (place->id == 0)
				lrg_warning (LRG_LOG_DOMAIN_CORE, "shaft3d '%s' does not turn: %s", place->name, error->message);
			/* one that comes back lies as it lay */
			else if (is->has_rest)
				(void) _lrg_drive_train_put (self->train, place->id, shaft.speed, is->drawn);
		}
		changed = TRUE;
	}
	if (!changed)
		return parts;
	/* what needs one gets a shaft of its own, and gives it back when it does not */
	for (i = 0; i < parts->len; i++)
	{
		const Part   *part = PART (parts, i);
		MachinePlace *place = part->place;
		const gchar  *names = NULL;
		guint         had;

		if (place->train != self->train || (part->kind != PART_MOTOR && part->kind != PART_WINCH))
			continue;
		if (part->kind == PART_WINCH)
			names = LRG_WINCH_COMPONENT (part->component)->shaft;
		else
		{
			MotorPlate plate;

			_lrg_motor_component_get_plate (LRG_MOTOR_COMPONENT (part->component), &plate);
			names = plate.shaft;
		}
		had = place->own;
		place->own = 0;
		if ((names != NULL && *names != '\0') || find_shaft_of (parts, lrg_component_get_entity (part->component)) != 0)
		{
			if (had != 0)
				(void) lrg_drive_train_remove (self->train, had);
		}
		else if (had != 0)
			place->own = had;
		else
			make_own (self, part);
	}
	for (i = 0; i < parts->len; i++)
	{
		const Part     *part = PART (parts, i);
		LrgDriveReading there;

		if (part->place->train != self->train)
			continue;
		if (part->place->id != 0 && !lrg_drive_train_read (self->train, part->place->id, &there))
			part->place->id = 0;
		if (part->kind == PART_GEARBOX)
			place_gearbox (self, parts, world, part);
		else if (part->kind == PART_MOTOR)
			place_motor (self, parts, world, part);
		else if (part->kind == PART_WINCH)
			place_winch (self, parts, world, part);
		part->place->placed = TRUE;
	}
	return parts;
}

/* Nothing turns any more. */
static void
let_go (LrgMachineComponent *self)
{
	g_autoptr(GArray) parts = NULL;
	guint             i;

	if (self->home == NULL)
		return;
	parts = list_parts (self->home);
	g_clear_weak_pointer (&self->home);
	for (i = 0; i < parts->len; i++)
		if (PART (parts, i)->place->train == self->train)
			leave (PART (parts, i));
}

/* ==========================================================================
 * Ropes
 * ========================================================================== */

/* The kilograms that a body has to be moved by, 0 for one that nothing moves. */
static gdouble
get_mass (LrgDynamicsWorld *physics,
          LrgEntity3D      *entity,
          guint            *body)
{
	LrgComponent *rigid = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT) : NULL;
	gfloat        mass;

	*body = LRG_PHYSICS_NO_BODY;
	if (rigid == NULL || physics == NULL)
		return 0.0;
	*body = lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (rigid));
	if (*body == LRG_PHYSICS_NO_BODY)
		return 0.0;
	mass = lrg_dynamics_world_get_mass (physics, *body);
	return isfinite (mass) && mass > 0.0f ? (gdouble) mass : 0.0;
}

/* What the rope of a winch pulls with since the last step of the physics. */
static gdouble
get_pull (LrgJoint *joint)
{
	gfloat  force[3];
	gdouble pull;

	lrg_joint_get_applied_force (joint, force);
	pull = sqrt ((gdouble) force[0] * (gdouble) force[0] + (gdouble) force[1] * (gdouble) force[1] + (gdouble) force[2] * (gdouble) force[2]);
	return isfinite (pull) ? pull : 0.0;
}

/* The rope of a winch, or NULL when it has none that holds. */
static LrgJoint *
get_rope (LrgComponent *winch)
{
	LrgEntity3D  *entity = lrg_component_get_entity (winch);
	LrgComponent *rope = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_JOINT_COMPONENT) : NULL;
	LrgJoint     *joint = rope != NULL ? lrg_joint_component_get_joint (LRG_JOINT_COMPONENT (rope)) : NULL;

	return joint != NULL && lrg_joint_get_kind (joint) == LRG_JOINT_DISTANCE && !lrg_joint_component_get_broken (LRG_JOINT_COMPONENT (rope)) ? joint : NULL;
}

/* Before a step: what its rope does to the drum.  While that is taut the load moves as
 * the drum does: it is so much more to turn, and what is left of the pull is a torque.
 * A pull alone would be late by a step, and a heavy load would hop. */
static void
load_winch (LrgMachineComponent *self,
            LrgWorld3D          *world,
            const Part          *part,
            gdouble              step,
            LrgDriveShaft       *shaft)
{
	LrgWinchComponent *winch = LRG_WINCH_COMPONENT (part->component);
	LrgEntity3D       *entity = lrg_component_get_entity (part->component);
	LrgComponent      *rope = lrg_entity3d_get_component (entity, LRG_TYPE_JOINT_COMPONENT);
	LrgJoint          *joint = get_rope (part->component);
	const gdouble      radius = (gdouble) winch->radius;
	gdouble            speed;
	gdouble            mass = 0.0;
	gboolean           at_end;

	shaft->inertia += (gdouble) winch->inertia;
	if (joint == NULL)
	{
		winch->tension = winch->mass = 0.0;
		(void) lrg_drive_train_set_engaged (self->train, part->place->id, 0.0);
		return;
	}
	if (winch->length < 0.0)
	{
		gfloat least;
		gfloat most;

		lrg_joint_get_distance_range (joint, &least, &most);
		winch->length = (gdouble) most;
	}
	if (!winch->loaded)
		winch->tension = get_pull (joint);
	winch->loaded = FALSE;
	{
		LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);
		guint             body[2];
		const gdouble     a = get_mass (physics, entity, &body[0]);
		const gdouble     b = get_mass (physics, lrg_joint_component_get_target (LRG_JOINT_COMPONENT (rope)), &body[1]);

		/* two that both can move give way as one of this mass */
		mass = a > 0.0 && b > 0.0 ? a * b / (a + b) : a + b;
		/* something that came to rest does not notice by itself */
		if (shaft->speed != 0.0 && b > 0.0)
			(void) lrg_dynamics_world_wake_body (physics, body[1], NULL);
		if (shaft->speed != 0.0 && a > 0.0)
			(void) lrg_dynamics_world_wake_body (physics, body[0], NULL);
	}
	speed = shaft->speed;
	/* where both ends stand fast a rope that is taut is at its end as well */
	at_end = winch->length - MAX (speed, 0.0) * radius * step <= (gdouble) winch->least || (mass <= 0.0 && winch->tension > 0.0);
	(void) lrg_drive_train_set_engaged (self->train, part->place->id, at_end ? 1.0 : 0.0);
	if (winch->tension > 0.0 && mass > 0.0)
	{
		const gdouble pull = winch->tension - mass * winch->faster * radius;

		shaft->inertia += mass * radius * radius;
		shaft->torque -= radius * MAX (pull, 0.0);
	}
	winch->mass = mass;
}

/* After it: the rope is as long as the drum has left it. */
static void
wind (LrgMachineComponent *self,
      const Part          *part,
      gdouble              step)
{
	LrgWinchComponent *winch = LRG_WINCH_COMPONENT (part->component);
	LrgEntity3D       *entity = lrg_component_get_entity (part->component);
	LrgComponent      *rope = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_JOINT_COMPONENT) : NULL;
	LrgJoint          *joint = rope != NULL ? lrg_joint_component_get_joint (LRG_JOINT_COMPONENT (rope)) : NULL;
	LrgDriveReading    now;

	if (!lrg_drive_train_read (self->train, part->place->shaft, &now))
		return;
	winch->faster = (now.speed - winch->speed) / step;
	winch->speed = now.speed;
	if (winch->length >= 0.0)
	{
		winch->length = MAX (winch->length - (now.turned - winch->turned) * (gdouble) winch->radius, 0.0);
		if (joint != NULL && lrg_joint_get_kind (joint) == LRG_JOINT_DISTANCE)
		{
			lrg_joint_set_distance_range (joint, 0.0f, (gfloat) MIN (winch->length, 1e9));
			_lrg_joint_set_reeled (joint, TRUE);
		}
	}
	winch->turned = now.turned;
}

/* ==========================================================================
 * Time
 * ========================================================================== */

/* A regulated generator is excited so much that what it makes, less what its winding
 * takes of it, is what its plate says. */
static void
excite (LrgMachineComponent *self,
        const Part          *part,
        MotorPlate          *plate)
{
	LrgDriveReading now;
	gdouble         want;
	gdouble         most;

	if (!plate->regulated || !lrg_drive_train_read (self->train, part->place->id, &now))
		return;
	most = EXCITED * plate->drive.volts_by_speed;
	/* its regulator does not drive a short circuit on */
	want = plate->volts + CLAMP (-now.amps, 0.0, 2.0 * plate->amps) * plate->drive.ohms;
	plate->drive.volts_by_speed = fabs (now.speed) * most > want ? want / fabs (now.speed) : most;
}

/* What every part is to do in this step. */
static void
prepare (LrgMachineComponent *self,
         LrgWorld3D          *world,
         GArray              *parts,
         gdouble              step)
{
	g_autoptr(GHashTable) places = g_hash_table_new (NULL, NULL);
	g_autoptr(GArray)     shafts = g_array_new (FALSE, TRUE, sizeof (LrgDriveShaft));
	g_autoptr(GArray)     ids = g_array_new (FALSE, FALSE, sizeof (guint));
	guint                 i;

	/* first what each shaft is by itself */
	for (i = 0; i < parts->len; i++)
	{
		const Part   *part = PART (parts, i);
		const guint   id = part->kind == PART_SHAFT ? part->place->id : part->place->own;
		LrgDriveShaft shaft;
		LrgDriveShaft now;

		if (part->place->train != self->train || !lrg_drive_train_get_shaft (self->train, id, &now))
			continue;
		memset (&shaft, 0, sizeof shaft);
		if (part->kind == PART_SHAFT)
			describe_shaft (LRG_SHAFT_COMPONENT (part->component), &shaft);
		shaft.speed = now.speed;
		g_hash_table_insert (places, GUINT_TO_POINTER (id), GUINT_TO_POINTER (shafts->len + 1));
		g_array_append_val (shafts, shaft);
		g_array_append_val (ids, id);
	}
	/* then what is on it */
	for (i = 0; i < parts->len; i++)
	{
		const Part *part = PART (parts, i);
		guint       at;

		if (part->place->train != self->train)
			continue;
		if (part->kind == PART_GEARBOX)
		{
			const LrgDriveLink *is = &LRG_GEARBOX_COMPONENT (part->component)->is;

			(void) lrg_drive_train_set_engaged (self->train, part->place->id, is->engaged);
			(void) lrg_drive_train_set_ratio (self->train, part->place->id, is->ratio);
			continue;
		}
		at = GPOINTER_TO_UINT (g_hash_table_lookup (places, GUINT_TO_POINTER (part->place->shaft)));
		if (part->kind == PART_SHAFT || at == 0)
			continue;
		if (part->kind == PART_WINCH)
			load_winch (self, world, part, step, &g_array_index (shafts, LrgDriveShaft, at - 1));
		else
		{
			LrgElectricPartComponent *in = LRG_ELECTRIC_PART_COMPONENT (part->component);
			LrgWiring                *wiring = lrg_electric_part_component_get_wiring (in);
			LrgDriveShaft            *shaft = &g_array_index (shafts, LrgDriveShaft, at - 1);
			MotorPlate                plate;
			gdouble                   volts = 0.0;
			gdouble                   ohms = INFINITY;

			_lrg_motor_component_get_plate (LRG_MOTOR_COMPONENT (part->component), &plate);
			shaft->inertia += plate.inertia;
			shaft->friction += plate.friction;
			excite (self, part, &plate);
			(void) lrg_drive_train_set_motor (self->train, part->place->id, &plate.drive);
			if (wiring == NULL || !lrg_wiring_get_supply (wiring, lrg_electric_part_component_get_id (in), &volts, &ohms))
			{
				volts = 0.0;
				ohms = INFINITY;
			}
			(void) lrg_drive_train_set_supply (self->train, part->place->id, volts, ohms);
		}
	}
	for (i = 0; i < shafts->len; i++)
		(void) lrg_drive_train_set_shaft (self->train, g_array_index (ids, guint, i), &g_array_index (shafts, LrgDriveShaft, i));
}

/* What the step has brought.  What one of them does may take others away. */
static void
tell (LrgMachineComponent *self,
      GArray              *parts,
      gdouble              step)
{
	LrgDriveReading now;
	guint           i;

	/* first what only reckons, for all of them */
	for (i = 0; i < parts->len; i++)
	{
		const Part *part = PART (parts, i);

		if (part->place->train != self->train)
			continue;
		if (part->kind == PART_WINCH)
			wind (self, part, step);
		else if (part->kind == PART_MOTOR && lrg_drive_train_read (self->train, part->place->id, &now))
			_lrg_motor_component_set_volts (LRG_MOTOR_COMPONENT (part->component), now.volts);
	}
	/* then what others hear of */
	for (i = 0; i < parts->len; i++)
	{
		const Part *part = PART (parts, i);

		if (part->place->train != self->train || !lrg_drive_train_read (self->train, part->place->id, &now))
			continue;
		if (part->kind == PART_SHAFT)
			_lrg_shaft_component_turn (LRG_SHAFT_COMPONENT (part->component), &now);
		else if (part->kind == PART_MOTOR)
			_lrg_motor_component_sound (LRG_MOTOR_COMPONENT (part->component), &now);
		else if (part->kind == PART_GEARBOX)
		{
			LrgGearboxComponent *box = LRG_GEARBOX_COMPONENT (part->component);

			if (box->breaks && box->is.most > 0.0 && now.slips)
			{
				(void) lrg_drive_train_remove (self->train, part->place->id);
				part->place->id = 0;
				_lrg_gearbox_component_break (box);
			}
		}
	}
}

static void put_saved (LrgMachineComponent *self,
                       GArray              *parts);

static void
lrg_machine_component_fixed_update (LrgComponent *component,
                                    gfloat        step)
{
	LrgMachineComponent *self = LRG_MACHINE_COMPONENT (component);
	LrgWorld3D          *world = lrg_component_get_world3d (component);
	g_autoptr(GArray)    parts = NULL;

	if (world == NULL || !(step > 0.0f) || !isfinite (step))
		return;
	if (!is_on (component) || lrg_machine_component_find (world) != self)
	{
		let_go (self);
		return;
	}
	parts = gather (self, world);
	if (self->saved != NULL)
		put_saved (self, parts);
	prepare (self, world, parts, (gdouble) step);
	(void) lrg_drive_train_step (self->train, (gdouble) step);
	/* whoever hears of it may take this away */
	g_object_ref (self);
	tell (self, parts, (gdouble) step);
	g_object_unref (self);
}

static void
on_enabled (LrgMachineComponent *self)
{
	/* a disabled one has no steps in which it could let go */
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		let_go (self);
}

static void
lrg_machine_component_world_exited (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	(void) world;
	let_go (LRG_MACHINE_COMPONENT (component));
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

/* What of a part is kept beside the train; returns how many. */
static guint
get_numbers (LrgMachineComponent *self,
             const Part          *part,
             gdouble             *out)
{
	LrgDriveReading now;
	guint           i;

	memset (out, 0, MOST_NUMBERS * sizeof (gdouble));
	if (part->kind == PART_SHAFT)
	{
		const LrgShaftComponent *is = LRG_SHAFT_COMPONENT (part->component);

		if (lrg_drive_train_read (self->train, part->place->id, &now))
		{
			out[0] = now.speed;
			out[1] = now.turned;
		}
		out[2] = is->has_rest ? 1.0 : 0.0;
		for (i = 0; i < 4; i++)
			out[3 + i] = (gdouble) is->rest[i];
		return 7;
	}
	if (part->kind == PART_GEARBOX)
	{
		const LrgGearboxComponent *is = LRG_GEARBOX_COMPONENT (part->component);

		out[0] = is->is.engaged;
		out[1] = is->is.ratio;
		out[2] = is->broken ? 1.0 : 0.0;
		return 3;
	}
	if (part->place->own != 0 && lrg_drive_train_read (self->train, part->place->own, &now))
	{
		out[0] = now.speed;
		out[1] = now.turned;
	}
	if (part->kind == PART_MOTOR)
		return 2;
	else
	{
		const LrgWinchComponent *is = LRG_WINCH_COMPONENT (part->component);
		LrgJoint                *rope = get_rope (part->component);

		out[2] = is->length;
		/* what the next step would read of the physics, unless it was loaded itself */
		out[3] = is->loaded || is->length < 0.0 || rope == NULL ? is->tension : get_pull (rope);
		out[4] = is->turned;
		out[5] = is->speed;
		out[6] = is->faster;
		return 7;
	}
}

/* Gives a part what get_numbers() had of it, but for its shaft. */
static void
put_numbers (const Part    *part,
             const gdouble *from)
{
	guint i;

	if (part->kind == PART_SHAFT)
	{
		LrgShaftComponent *is = LRG_SHAFT_COMPONENT (part->component);

		is->has_rest = from[2] != 0.0;
		for (i = 0; i < 4; i++)
			is->rest[i] = (gfloat) from[3 + i];
		/* whatever its entity shows now, it is to be turned */
		is->drawn = NAN;
	}
	else if (part->kind == PART_GEARBOX)
	{
		LrgGearboxComponent *is = LRG_GEARBOX_COMPONENT (part->component);

		is->is.engaged = CLAMP (from[0], 0.0, 1.0);
		if (fabs (from[1]) >= 1e-6 && fabs (from[1]) <= 1e6)
			is->is.ratio = from[1];
		if (is->broken != (from[2] != 0.0))
			is->place.placed = FALSE;
		is->broken = from[2] != 0.0;
	}
	else if (part->kind == PART_WINCH)
	{
		LrgWinchComponent *is = LRG_WINCH_COMPONENT (part->component);

		is->length = from[2];
		is->tension = MAX (from[3], 0.0);
		is->turned = from[4];
		is->speed = from[5];
		is->faster = from[6];
		is->loaded = TRUE;
	}
}

static const Part *
find_part (GArray      *parts,
           guint        kind,
           const gchar *name)
{
	guint i;

	for (i = 0; i < parts->len; i++)
		if ((guint) PART (parts, i)->kind == kind && PART (parts, i)->place->train != NULL && g_strcmp0 (PART (parts, i)->place->name, name) == 0)
			return PART (parts, i);
	return NULL;
}

static const gchar *
lrg_machine_component_get_save_id (LrgSaveable *saveable)
{
	LrgMachineComponent *self = LRG_MACHINE_COMPONENT (saveable);
	LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "machine";
	g_free (self->save_id);
	self->save_id = g_strconcat ("machine-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

#define SAVED_TYPE "a(ysad)"

static gboolean
lrg_machine_component_save (LrgSaveable     *saveable,
                            LrgSaveContext  *context,
                            GError         **error)
{
	LrgMachineComponent *self = LRG_MACHINE_COMPONENT (saveable);
	LrgWorld3D          *world = lrg_component_get_world3d (LRG_COMPONENT (saveable));
	g_autoptr(GVariant)  all = NULL;
	g_autofree gchar    *text = NULL;

	(void) error;
	if (self->saved != NULL)
		all = g_variant_ref (self->saved);
	else
	{
		g_autoptr(GArray) parts = world != NULL && lrg_machine_component_find (world) == self ? gather (self, world) : list_parts (self->home);
		GVariantBuilder   builder;
		guint             i;

		g_variant_builder_init (&builder, G_VARIANT_TYPE (SAVED_TYPE));
		for (i = 0; i < parts->len; i++)
		{
			const Part *part = PART (parts, i);
			gdouble     numbers[MOST_NUMBERS];
			guint       n;

			if (part->place->train != self->train)
				continue;
			n = get_numbers (self, part, numbers);
			g_variant_builder_add (&builder, "(ys@ad)", (guint8) part->kind, part->place->name,
			                       g_variant_new_fixed_array (G_VARIANT_TYPE_DOUBLE, numbers, n, sizeof (gdouble)));
		}
		all = g_variant_ref_sink (g_variant_builder_end (&builder));
	}
	text = g_variant_print (all, FALSE);
	lrg_save_context_write_string (context, "machine", text);
	return TRUE;
}

static gboolean
lrg_machine_component_load (LrgSaveable     *saveable,
                            LrgSaveContext  *context,
                            GError         **error)
{
	LrgMachineComponent *self = LRG_MACHINE_COMPONENT (saveable);
	const gchar         *text = lrg_save_context_read_string (context, "machine", NULL);
	GVariant            *all;

	if (text == NULL)
		return TRUE;
	all = g_variant_parse (G_VARIANT_TYPE (SAVED_TYPE), text, NULL, NULL, error);
	if (all == NULL)
		return FALSE;
	g_clear_pointer (&self->saved, g_variant_unref);
	self->saved = all;
	return TRUE;
}

/* Gives the parts what was saved of them; who is not in both stays as it is. */
static void
put_saved (LrgMachineComponent *self,
           GArray              *parts)
{
	g_autoptr(GVariant) all = g_steal_pointer (&self->saved);
	g_autoptr(GString)  unfit = g_string_new (NULL);
	GVariantIter        iter;
	const gchar        *name;
	GVariant           *child;
	guint8              kind;

	g_variant_iter_init (&iter, all);
	while (g_variant_iter_next (&iter, "(y&s@ad)", &kind, &name, &child))
	{
		g_autoptr(GVariant) held = child;
		const Part         *part = find_part (parts, kind, name);
		const gdouble      *from;
		gdouble             had[MOST_NUMBERS];
		gsize               n;
		gsize               i;

		from = g_variant_get_fixed_array (held, &n, sizeof (gdouble));
		if (part == NULL || part->place->train != self->train || n != get_numbers (self, part, had))
		{
			g_string_append_printf (unfit, "%s%s", unfit->len > 0 ? ", " : "", name);
			continue;
		}
		for (i = 0; i < n && isfinite (from[i]); i++)
			;
		if (i < n)
			continue;
		put_numbers (part, from);
		if (part->kind == PART_GEARBOX && part->place->id != 0 && LRG_GEARBOX_COMPONENT (part->component)->broken)
		{
			(void) lrg_drive_train_remove (self->train, part->place->id);
			part->place->id = 0;
		}
		else if (part->kind == PART_SHAFT)
			(void) _lrg_drive_train_put (self->train, part->place->id, from[0], from[1]);
		else if (part->kind != PART_GEARBOX && part->place->own != 0)
			(void) _lrg_drive_train_put (self->train, part->place->own, from[0], from[1]);
	}
	if (unfit->len > 0)
		g_warning ("LrgMachineComponent: saved, but not in this level or something else there: %s", unfit->str);
}

static void
lrg_machine_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_machine_component_get_save_id;
	iface->save = lrg_machine_component_save;
	iface->load = lrg_machine_component_load;
}

static const gchar *
lrg_machine_component_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "machine";
}

static void
lrg_machine_component_save_state (LrgSimStateful *stateful,
                                  LrgStateBuffer *buffer)
{
	LrgMachineComponent *self = LRG_MACHINE_COMPONENT (stateful);
	LrgWorld3D          *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	g_autoptr(GArray)    parts = world != NULL && lrg_machine_component_find (world) == self ? gather (self, world) : list_parts (self->home);
	guint32              count = 0;
	guint                i;
	guint                k;

	for (i = 0; i < parts->len; i++)
		count += PART (parts, i)->place->train == self->train ? 1u : 0u;
	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, count);
	for (i = 0; i < parts->len; i++)
	{
		const Part *part = PART (parts, i);
		gdouble     numbers[MOST_NUMBERS];
		guint       n;

		if (part->place->train != self->train)
			continue;
		n = get_numbers (self, part, numbers);
		lrg_state_buffer_write_uint8 (buffer, (guint8) part->kind);
		lrg_state_buffer_write_string (buffer, part->place->name);
		lrg_state_buffer_write_uint32 (buffer, part->place->id);
		lrg_state_buffer_write_uint32 (buffer, part->place->shaft);
		lrg_state_buffer_write_uint32 (buffer, part->place->own);
		for (k = 0; k < n; k++)
			lrg_state_buffer_write_double (buffer, numbers[k]);
	}
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->train), buffer);
}

typedef struct
{
	guint   kind;
	gchar  *name;
	guint   id;
	guint   shaft;
	guint   own;
	gdouble numbers[MOST_NUMBERS];
} Record;

static void
clear_record (gpointer data)
{
	g_free (((Record *) data)->name);
}

/* Whether its numbers are those of what it is: a damaged state may name any. */
static gboolean
is_there (LrgDriveTrain *train,
          const Record  *record)
{
	LrgDriveShaft   shaft;
	LrgDriveLink    link;
	LrgDriveReading now;

	if (record->id != 0 && !(record->kind == PART_SHAFT ? lrg_drive_train_get_shaft (train, record->id, &shaft) :
	                         record->kind != PART_MOTOR ? lrg_drive_train_get_link (train, record->id, &link) :
	                         lrg_drive_train_read (train, record->id, &now)))
		return FALSE;
	return (record->own == 0 || lrg_drive_train_get_shaft (train, record->own, &shaft)) &&
	       (record->shaft == 0 || lrg_drive_train_get_shaft (train, record->shaft, &shaft));
}

static gboolean
lrg_machine_component_load_state (LrgSimStateful  *stateful,
                                  LrgStateBuffer  *buffer,
                                  GError         **error)
{
	static const guint   sizes[N_PARTS] = { 7, 3, 7, 2 };
	LrgMachineComponent *self = LRG_MACHINE_COMPONENT (stateful);
	LrgWorld3D          *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	g_autoptr(GArray)    records = g_array_new (FALSE, TRUE, sizeof (Record));
	g_autoptr(GArray)    parts = NULL;
	guint32              version;
	guint32              count;
	gboolean             sane;
	guint                i;
	guint                k;

	g_array_set_clear_func (records, clear_record);
	/* each part has to know its name, to find itself in what comes */
	parts = world != NULL && lrg_machine_component_find (world) == self ? gather (self, world) : list_parts (self->home);
	version = lrg_state_buffer_read_uint32 (buffer);
	count = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	sane = version == STATE_VERSION;
	for (i = 0; sane && i < count && lrg_state_buffer_check (buffer, NULL); i++)
	{
		Record record;

		memset (&record, 0, sizeof record);
		record.kind = lrg_state_buffer_read_uint8 (buffer);
		record.name = lrg_state_buffer_read_string (buffer);
		record.id = lrg_state_buffer_read_uint32 (buffer);
		record.shaft = lrg_state_buffer_read_uint32 (buffer);
		record.own = lrg_state_buffer_read_uint32 (buffer);
		sane = record.kind < N_PARTS;
		for (k = 0; sane && k < sizes[record.kind]; k++)
		{
			record.numbers[k] = lrg_state_buffer_read_double (buffer);
			sane = isfinite (record.numbers[k]);
		}
		g_array_append_val (records, record);
	}
	if (sane && !lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!sane)
	{
		g_set_error (error, LRG_DRIVE_TRAIN_ERROR, LRG_DRIVE_TRAIN_ERROR_STATE, "The state of a machine is damaged, or of version %u and not %u", version,
		             STATE_VERSION);
		return FALSE;
	}
	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->train), buffer, error))
		return FALSE;

	/* the numbers of now mean nothing in the train of then */
	for (i = 0; i < parts->len; i++)
		if (PART (parts, i)->place->train == self->train)
		{
			PART (parts, i)->place->id = PART (parts, i)->place->shaft = PART (parts, i)->place->own = 0;
			PART (parts, i)->place->placed = FALSE;
		}
	for (i = 0; i < records->len; i++)
	{
		const Record *record = &g_array_index (records, Record, i);
		const Part   *part = find_part (parts, record->kind, record->name);

		if (part == NULL || part->place->train != self->train || !is_there (self->train, record))
		{
			/* it is not in the level any more, and so not in the train */
			(void) lrg_drive_train_remove (self->train, record->id);
			(void) lrg_drive_train_remove (self->train, record->own);
			continue;
		}
		part->place->id = record->id;
		part->place->shaft = record->shaft;
		part->place->own = record->own;
		put_numbers (part, record->numbers);
		part->place->placed = TRUE;
	}
	for (i = 0; i < parts->len; i++)
	{
		const Part     *part = PART (parts, i);
		LrgDriveReading now;

		if (part->place->train != self->train)
			continue;
		if (!part->place->placed)
		{
			/* it was not there then: it is taken up anew */
			_lrg_machine_place_clear (part->place);
			continue;
		}
		if (part->kind == PART_MOTOR)
			_lrg_motor_component_set_turned (LRG_MOTOR_COMPONENT (part->component), part->place->id != 0);
		/* the eye sees it as it was, and so does what it drives */
		else if (part->kind == PART_SHAFT && LRG_SHAFT_COMPONENT (part->component)->has_rest &&
		         lrg_drive_train_read (self->train, part->place->id, &now))
			_lrg_shaft_component_turn (LRG_SHAFT_COMPONENT (part->component), &now);
	}
	return TRUE;
}

static void
lrg_machine_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_machine_component_get_state_id;
	iface->save_state = lrg_machine_component_save_state;
	iface->load_state = lrg_machine_component_load_state;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_machine_component_finalize (GObject *object)
{
	LrgMachineComponent *self = LRG_MACHINE_COMPONENT (object);

	g_clear_weak_pointer (&self->home);
	g_object_unref (self->train);
	g_free (self->save_id);
	g_clear_pointer (&self->saved, g_variant_unref);
	G_OBJECT_CLASS (lrg_machine_component_parent_class)->finalize (object);
}

static void
lrg_machine_component_class_init (LrgMachineComponentClass *klass)
{
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);

	G_OBJECT_CLASS (klass)->finalize = lrg_machine_component_finalize;
	component_class->fixed_update = lrg_machine_component_fixed_update;
	component_class->world_exited = lrg_machine_component_world_exited;
}

static void
lrg_machine_component_init (LrgMachineComponent *self)
{
	self->train = lrg_drive_train_new ();
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgMachineComponent *
lrg_machine_component_new (void)
{
	return g_object_new (LRG_TYPE_MACHINE_COMPONENT, NULL);
}
