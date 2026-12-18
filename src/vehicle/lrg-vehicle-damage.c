/* lrg-vehicle-damage.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVehicleDamage: the damage model of one LrgVehicle.
 *
 * Frames. The vehicle's frame has its origin at lrg_vehicle_get_position(),
 * Y up and Z forward; -X is the side LrgVehicle calls left (wheel 0, negative
 * steering). Its rotation is yaw about Y, then pitch about X, then roll
 * about Z. The body frame (the shell mesh and
 * every part box) is the vehicle's frame moved by the body offset. Events
 * arrive in world space: the shell is told the body-to-world matrix and
 * does its own conversion, and every part is tested at the point of its
 * box nearest the event, found in the body frame and taken back to the
 * world for the event's own falloff.
 *
 * One event does two things: the shell dents (LrgDeformableMesh), and
 * every part whose box the event's energy reaches loses that energy,
 * after the material's multiplier and hardness, from its health. A part
 * at 0 fails by its flags: it leaves the vehicle (a debris body in the
 * destruction world's dynamics world, registered with the debris manager
 * under this destructible's id and the part's index), disables the
 * vehicle, or queues the fuel explosion, once.
 *
 * Handling is a pure function of the parts' health, and it is pushed as
 * baseline x factor, so applying it twice or repairing gives exact
 * values.
 *
 * Everything here is simulation code: the trigonometry of the pose uses
 * lrg_det_sin()/lrg_det_cos(), parts are served in the order they were
 * added, and the state holds no body ids.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-vehicle-damage.h"
#include "../core/lrg-detmath-private.h"
#include "../core/lrg-math3d.h"
#include "../destruction/lrg-destructible.h"
#include "../destruction/lrg-destruction-world.h"
#include "../destruction/lrg-debris-manager.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-dynamics-private.h"
#include "../physics/lrg-physics-shape.h"
#include "../physics/lrg-physics-layers.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"

#define STATE_MAGIC   (0x4c525644u)   /* "LRVD" */
#define STATE_VERSION (1u)
#define NO_BODY       (G_MAXUINT)

/* Handling constants: how much of each ability the damage can take. */
#define ENGINE_POWER_LOSS    (0.6)   /* engine at 1 J of health: 40 % power */
#define ENGINE_SPEED_LOSS    (0.5)
#define WHEEL_SPEED_LOSS     (0.5)
#define WHEEL_BRAKE_LOSS     (0.75)
#define WHEEL_GRIP_LOSS      (0.5)
#define WHEEL_GRIP_GONE      (0.15)  /* a rim on the road */
#define STEER_RANGE_LOSS     (0.4)
#define PULL_FRONT_WHEEL     (0.3)
#define PULL_REAR_WHEEL      (0.12)
#define PULL_SIDE_PANEL      (0.05)
#define PULL_LIMIT           (0.8)
#define DRAG_PANEL_GONE      (0.08)
#define DRAG_WHEEL_GONE      (0.15)
#define TOP_SPEED_FLOOR      (0.3)

/* Loose parts: a box of the part's size with this share of its volume
 * in metal, thrown no faster than this by the event that broke it. */
#define PART_FILL            (0.05)
#define PART_MASS_MIN        (2.0)
#define PART_MASS_MAX        (150.0)
#define PART_KICK_MAX        (8.0)
#define PART_POP_UP          (1.5)

typedef struct
{
	gchar               *name;
	gdouble              min[3];
	gdouble              max[3];
	gdouble              max_health;
	gdouble              health;
	LrgVehiclePartFlags  flags;
	guint                wheel;
	gboolean             detached;
	guint                body;   /* the loose part's body: runtime only, never state */
} Part;

/* What one apply found out and has to announce once the state is whole
 * again (signal handlers may do anything, including removing us). */
typedef struct
{
	guint           n_detached;
	guint           detached[LRG_VEHICLE_DAMAGE_MAX_PARTS];
	guint           bodies[LRG_VEHICLE_DAMAGE_MAX_PARTS];
	LrgDamageEvent *fuel;      /* owned */
} Pending;

struct _LrgVehicleDamage
{
	GObject                 parent_instance;

	gchar                  *id;
	LrgVehicle             *vehicle;
	LrgDeformableMesh      *body;       /* nullable */
	LrgDestructionMaterial *material;
	LrgDestructionWorld    *world;      /* weak, set by attach */
	GArray                 *parts;      /* Part */
	gfloat                  offset[3];
	gboolean                fuel_exploded;

	/* the undamaged values apply_handling scales */
	gboolean                have_baseline;
	gfloat                  base_acceleration;
	gfloat                  base_max_speed;
	gfloat                  base_braking;
	gfloat                  base_steering;
	guint                   base_n_wheels;
	gfloat                  base_friction[LRG_VEHICLE_DAMAGE_MAX_WHEELS];

	gdouble                 min_collision_speed;
	gdouble                 impact_radius;
	gdouble                 fuel_radius;
	gdouble                 fuel_energy;
};

enum
{
	PROP_0,
	PROP_MIN_COLLISION_SPEED,
	PROP_IMPACT_RADIUS,
	PROP_FUEL_EXPLOSION_RADIUS,
	PROP_FUEL_EXPLOSION_ENERGY,
	N_PROPS
};

enum
{
	SIGNAL_PART_DETACHED,
	SIGNAL_FUEL_EXPLODED,
	SIGNAL_DISABLED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

static void lrg_vehicle_damage_destructible_init (LrgDestructibleInterface *iface);
static void lrg_vehicle_damage_sim_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgVehicleDamage, lrg_vehicle_damage, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_vehicle_damage_sim_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DESTRUCTIBLE, lrg_vehicle_damage_destructible_init))

G_DEFINE_BOXED_TYPE (LrgVehicleHandling, lrg_vehicle_handling, lrg_vehicle_handling_copy, lrg_vehicle_handling_free)

LrgVehicleHandling *
lrg_vehicle_handling_copy (const LrgVehicleHandling *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	return (LrgVehicleHandling *) g_memdup2 (self, sizeof (LrgVehicleHandling));
}

void
lrg_vehicle_handling_free (LrgVehicleHandling *self)
{
	g_free (self);
}

/* ==========================================================================
 * Small helpers
 * ========================================================================== */

static Part *
part_at (LrgVehicleDamage *self,
         guint             index)
{
	return &g_array_index (self->parts, Part, index);
}

static void
part_clear (gpointer data)
{
	Part *p = (Part *) data;

	g_free (p->name);
}

static gint
find_part (LrgVehicleDamage *self,
           const gchar      *name)
{
	guint i;

	for (i = 0; i < self->parts->len; i++)
		if (g_strcmp0 (part_at (self, i)->name, name) == 0)
			return (gint) i;
	return -1;
}

static LrgDynamicsWorld *
dynamics_of (LrgVehicleDamage *self)
{
	return self->world != NULL ? lrg_destruction_world_get_dynamics (self->world) : NULL;
}

/* pose_of:
 * The body frame's rotation (@rot, row-major 3x3) and origin (@origin)
 * in the world, from the vehicle's pose now.
 *
 * R = Ry (yaw) Rx (pitch) Rz (roll). With Ry (a) = [c 0 s; 0 1 0; -s 0 c]
 * the forward axis (0, 0, 1) becomes (sin yaw, 0, cos yaw), which is
 * lrg_vehicle_get_forward_vector(). */
static void
pose_of (LrgVehicleDamage *self,
         gdouble          *rot,
         gdouble          *origin)
{
	gfloat  px = 0.0f;
	gfloat  py = 0.0f;
	gfloat  pz = 0.0f;
	gfloat  pitch = 0.0f;
	gfloat  yaw = 0.0f;
	gfloat  roll = 0.0f;
	gdouble cy;
	gdouble sy;
	gdouble cp;
	gdouble sp;
	gdouble cr;
	gdouble sr;
	guint   k;

	lrg_vehicle_get_position (self->vehicle, &px, &py, &pz);
	lrg_vehicle_get_rotation (self->vehicle, &pitch, &yaw, &roll);
	cy = lrg_det_cos ((gdouble) yaw);
	sy = lrg_det_sin ((gdouble) yaw);
	cp = lrg_det_cos ((gdouble) pitch);
	sp = lrg_det_sin ((gdouble) pitch);
	cr = lrg_det_cos ((gdouble) roll);
	sr = lrg_det_sin ((gdouble) roll);

	/* the product Ry Rx Rz written out */
	rot[0] = cy * cr + sy * sp * sr;
	rot[1] = -cy * sr + sy * sp * cr;
	rot[2] = sy * cp;
	rot[3] = cp * sr;
	rot[4] = cp * cr;
	rot[5] = -sp;
	rot[6] = -sy * cr + cy * sp * sr;
	rot[7] = sy * sr + cy * sp * cr;
	rot[8] = cy * cp;

	origin[0] = (gdouble) px;
	origin[1] = (gdouble) py;
	origin[2] = (gdouble) pz;
	for (k = 0; k < 3; k++)
		origin[k] += rot[3 * k] * (gdouble) self->offset[0] + rot[3 * k + 1] * (gdouble) self->offset[1] +
		             rot[3 * k + 2] * (gdouble) self->offset[2];
}

/* to_world / to_body:
 * A point (@w = 1) or a direction (@w = 0) between the two frames. The
 * rotation is orthonormal, so its inverse is its transpose. */
static void
to_world (const gdouble *rot,
          const gdouble *origin,
          const gdouble *p,
          gdouble        w,
          gdouble       *out)
{
	guint k;

	for (k = 0; k < 3; k++)
		out[k] = rot[3 * k] * p[0] + rot[3 * k + 1] * p[1] + rot[3 * k + 2] * p[2] + w * origin[k];
}

static void
to_body (const gdouble *rot,
         const gdouble *origin,
         const gdouble *p,
         gdouble        w,
         gdouble       *out)
{
	gdouble d[3];
	guint   k;

	for (k = 0; k < 3; k++)
		d[k] = p[k] - w * origin[k];
	for (k = 0; k < 3; k++)
		out[k] = rot[k] * d[0] + rot[3 + k] * d[1] + rot[6 + k] * d[2];
}

/* matrix_of:
 * The column-major float matrix of a rotation and an origin. */
static void
matrix_of (const gdouble *rot,
           const gdouble *origin,
           gfloat        *m)
{
	guint c;
	guint r;

	for (c = 0; c < 3; c++)
	{
		for (r = 0; r < 3; r++)
			m[4 * c + r] = (gfloat) rot[3 * r + c];
		m[4 * c + 3] = 0.0f;
	}
	m[12] = (gfloat) origin[0];
	m[13] = (gfloat) origin[1];
	m[14] = (gfloat) origin[2];
	m[15] = 1.0f;
}

static gdouble
part_volume (const Part *p)
{
	return (p->max[0] - p->min[0]) * (p->max[1] - p->min[1]) * (p->max[2] - p->min[2]);
}

/* part_piece / part_body:
 * The debris piece and the body of a detached part. The piece is looked
 * up by owner and tag each time. The body id is a runtime handle, never
 * state; the debris manager removes bodies on its own (lifetime, budget),
 * so the handle is only trusted while the dynamics world still calls it
 * active (ids carry a generation: a stale one never names another body). */
static guint
part_piece (LrgVehicleDamage *self,
            guint             index)
{
	if (self->world == NULL)
		return 0;
	return lrg_debris_manager_find_piece (lrg_destruction_world_get_debris_manager (self->world), self->id, index);
}

static guint
part_body (LrgVehicleDamage *self,
           guint             index)
{
	LrgDynamicsWorld *dyn = dynamics_of (self);
	guint             body = part_at (self, index)->body;
	gboolean          active = FALSE;

	if (dyn == NULL || body == NO_BODY || !lrg_dynamics_world_body_is_active (dyn, body, &active, NULL) || !active)
		return NO_BODY;
	return body;
}

/* shell_state:
 * The shell's coarse state (intact without a shell). */
static LrgDestructibleState
shell_state (LrgVehicleDamage *self)
{
	return self->body != NULL ? lrg_destructible_get_state (LRG_DESTRUCTIBLE (self->body))
	                          : LRG_DESTRUCTIBLE_STATE_INTACT;
}

static gboolean
is_disabled (LrgVehicleDamage *self)
{
	guint i;

	if (shell_state (self) == LRG_DESTRUCTIBLE_STATE_DESTROYED)
		return TRUE;
	for (i = 0; i < self->parts->len; i++)
	{
		const Part *p = part_at (self, i);

		if ((p->flags & LRG_VEHICLE_PART_CRITICAL) != 0 && !(p->health > 0.0))
			return TRUE;
	}
	return FALSE;
}

/* current_state:
 * destroyed: disabled; broken: a part failed; damaged: anything lost
 * health or the shell is dented. */
static LrgDestructibleState
current_state (LrgVehicleDamage *self)
{
	LrgDestructibleState state = LRG_DESTRUCTIBLE_STATE_INTACT;
	guint                i;

	if (is_disabled (self))
		return LRG_DESTRUCTIBLE_STATE_DESTROYED;
	if (shell_state (self) != LRG_DESTRUCTIBLE_STATE_INTACT)
		state = LRG_DESTRUCTIBLE_STATE_DAMAGED;
	for (i = 0; i < self->parts->len; i++)
	{
		const Part *p = part_at (self, i);

		if (!(p->health > 0.0))
			return LRG_DESTRUCTIBLE_STATE_BROKEN;
		if (p->health < p->max_health)
			state = LRG_DESTRUCTIBLE_STATE_DAMAGED;
	}
	return state;
}

/* ==========================================================================
 * Loose parts
 * ========================================================================== */

/* orientation_input:
 * The quaternion to hand lrg_dynamics_world_add_body() so that the body
 * ends up with exactly @q.
 *
 * The dynamics world divides every orientation it is given by its float
 * length. A saved orientation has a length within an ulp of 1, not
 * always exactly 1, so handing it back as it is can move its last bits:
 * the rebuilt body would differ from the saved one and a run that loaded
 * would part from one that did not. The division is known, so the
 * inverse is found by search: @q scaled by 1 + k / 1024 is tried in turn
 * (each scale rounds differently) until normalising the scaled value,
 * with the dynamics world's own expression, gives back @q bit for bit.
 * A handful of tries is typical; without a hit @q itself is used. */
static void
orientation_input (const gfloat *q,
                   gfloat       *out)
{
	guint k;

	for (k = 0; k < 4096; k++)
	{
		gfloat scale = 1.0f + (gfloat) k * (1.0f / 1024.0f);
		gfloat in[4];
		gfloat length;

		in[0] = q[0] * scale;
		in[1] = q[1] * scale;
		in[2] = q[2] * scale;
		in[3] = q[3] * scale;
		length = sqrtf (in[0] * in[0] + in[1] * in[1] + in[2] * in[2] + in[3] * in[3]);
		if (length > 1.0e-8f && in[0] / length == q[0] && in[1] / length == q[1] && in[2] / length == q[2] &&
		    in[3] / length == q[3])
		{
			memcpy (out, in, sizeof (in));
			return;
		}
	}
	memcpy (out, q, 4 * sizeof (gfloat));
}

/* spawn_part_body:
 * A dynamic box for a part that left the vehicle, at @pose (position 3,
 * xyzw rotation 4, linear velocity 3, angular velocity 3). The piece the
 * debris manager already has for this part (after a state load) gets the
 * new body; otherwise the piece is announced and the world registers it. */
static guint
spawn_part_body (LrgVehicleDamage *self,
                 guint             index,
                 const gfloat     *pose)
{
	LrgDynamicsWorld          *dyn = dynamics_of (self);
	Part                      *p = part_at (self, index);
	g_autoptr(LrgPhysicsShape) box = NULL;
	gdouble                    volume = part_volume (p);
	gdouble                    mass;
	gfloat                     rotation[4];
	guint                      body = NO_BODY;
	guint                      piece;

	if (dyn == NULL)
		return NO_BODY;
	orientation_input (pose + 3, rotation);
	box = lrg_physics_shape_new_box ((gfloat) (0.5 * (p->max[0] - p->min[0])), (gfloat) (0.5 * (p->max[1] - p->min[1])),
	                                 (gfloat) (0.5 * (p->max[2] - p->min[2])));
	mass = CLAMP (volume * PART_FILL * lrg_destruction_material_get_density (self->material), PART_MASS_MIN,
	              PART_MASS_MAX);
	if (!lrg_dynamics_world_add_body (dyn, box, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) mass, pose, rotation, &body, NULL))
		return NO_BODY;
	lrg_dynamics_world_set_body_layer (dyn, body, LRG_PHYSICS_LAYER_DEBRIS, LRG_PHYSICS_LAYERS_ALL, NULL);
	lrg_dynamics_world_set_linear_velocity (dyn, body, pose + 7, NULL);
	lrg_dynamics_world_set_angular_velocity (dyn, body, pose + 10, NULL);
	p->body = body;

	/* the loaded debris state has this piece (its id, its age): hand it
	 * the new body instead of a new piece, or a run that loaded would
	 * part from one that did not */
	piece = part_piece (self, index);
	if (piece != 0)
		lrg_debris_manager_rebind_piece (lrg_destruction_world_get_debris_manager (self->world), piece, body);
	else
		lrg_destructible_emit_debris_spawned (LRG_DESTRUCTIBLE (self), body, volume, index);
	return body;
}

/* detach_part:
 * The part leaves: flagged, and thrown as a body when there is a
 * dynamics world. It starts where it sat, turned like the vehicle,
 * moving with the vehicle plus the push of the event that broke it
 * (bounded: a blast must not launch a door into orbit) and a small pop
 * upwards so that it clears the shell. */
static guint
detach_part (LrgVehicleDamage     *self,
             guint                 index,
             const LrgDamageEvent *event)
{
	Part    *p = part_at (self, index);
	gdouble  rot[9];
	gdouble  origin[3];
	gdouble  centre[3];
	gdouble  wc[3];
	gdouble  kick[3] = { 0.0, 0.0, 0.0 };
	gfloat   m[16];
	gfloat   pose[13];
	gfloat   vx = 0.0f;
	gfloat   vy = 0.0f;
	gfloat   vz = 0.0f;
	guint    k;

	p->detached = TRUE;
	if (dynamics_of (self) == NULL)
		return NO_BODY;

	pose_of (self, rot, origin);
	for (k = 0; k < 3; k++)
		centre[k] = 0.5 * (p->min[k] + p->max[k]);
	to_world (rot, origin, centre, 1.0, wc);
	matrix_of (rot, origin, m);
	lrg_vehicle_get_velocity (self->vehicle, &vx, &vy, &vz);
	if (event != NULL)
	{
		gdouble mass = CLAMP (part_volume (p) * PART_FILL * lrg_destruction_material_get_density (self->material),
		                      PART_MASS_MIN, PART_MASS_MAX);
		gdouble len;

		/* impulse / mass = the speed the event gives the part */
		lrg_damage_event_impulse_at (event, wc, kick);
		for (k = 0; k < 3; k++)
			kick[k] /= mass;
		len = sqrt (kick[0] * kick[0] + kick[1] * kick[1] + kick[2] * kick[2]);
		if (!isfinite (len))
			kick[0] = kick[1] = kick[2] = 0.0;
		else if (len > PART_KICK_MAX)
			for (k = 0; k < 3; k++)
				kick[k] *= PART_KICK_MAX / len;
	}
	memset (pose, 0, sizeof (pose));
	for (k = 0; k < 3; k++)
		pose[k] = (gfloat) wc[k];
	lrg_math3d_matrix_to_quat (m, pose + 3);
	pose[7] = vx + (gfloat) kick[0];
	pose[8] = vy + (gfloat) kick[1] + (gfloat) PART_POP_UP;
	pose[9] = vz + (gfloat) kick[2];
	return spawn_part_body (self, index, pose);
}

/* drop_part_piece:
 * Removes a detached part's debris piece and body (a repair). The body
 * goes first: the manager may not have the piece any more. */
static void
drop_part_piece (LrgVehicleDamage *self,
                 guint             index)
{
	guint body = part_body (self, index);
	guint piece = part_piece (self, index);

	if (body != NO_BODY)
		lrg_dynamics_world_remove_body (dynamics_of (self), body, NULL);
	if (piece != 0)
		lrg_debris_manager_remove_piece (lrg_destruction_world_get_debris_manager (self->world), piece, FALSE);
	part_at (self, index)->body = NO_BODY;
}

/* ==========================================================================
 * Failing parts
 * ========================================================================== */

/* fuel_event:
 * The blast of the fuel tank @p, at the tank's centre. Its seed comes
 * from the event that broke the tank (or from the tank's index for a
 * scripted failure), so the same crash always blows up the same way. */
static LrgDamageEvent *
fuel_event (LrgVehicleDamage     *self,
            guint                 index,
            const LrgDamageEvent *cause)
{
	const Part     *p = part_at (self, index);
	LrgDamageEvent *ev;
	gdouble         rot[9];
	gdouble         origin[3];
	gdouble         centre[3];
	gdouble         wc[3];
	guint           k;

	pose_of (self, rot, origin);
	for (k = 0; k < 3; k++)
		centre[k] = 0.5 * (p->min[k] + p->max[k]);
	to_world (rot, origin, centre, 1.0, wc);
	ev = lrg_damage_event_new_explosion (wc, self->fuel_radius, self->fuel_energy);
	if (ev == NULL)
		return NULL;
	if (cause != NULL)
	{
		ev->seed = lrg_damage_event_derive_seed (cause, (guint64) index + 1);
		ev->instigator = cause->instigator;
	}
	else
		ev->seed = lrg_state_hash_data ((const guint8 *) self->id, strlen (self->id), (guint64) index + 1);
	return ev;
}

/* fail_part:
 * What a part whose health just reached 0 does, by its flags. The
 * signals wait in @pending. */
static void
fail_part (LrgVehicleDamage     *self,
           guint                 index,
           const LrgDamageEvent *event,
           Pending              *pending)
{
	Part *p = part_at (self, index);

	p->health = 0.0;
	if ((p->flags & LRG_VEHICLE_PART_DETACHABLE) != 0 && !p->detached)
	{
		pending->detached[pending->n_detached] = index;
		pending->bodies[pending->n_detached] = detach_part (self, index, event);
		pending->n_detached++;
	}
	if ((p->flags & LRG_VEHICLE_PART_FUEL) != 0 && !self->fuel_exploded)
	{
		/* once: the flag is state, so a rollback neither loses the blast
		 * nor repeats it */
		self->fuel_exploded = TRUE;
		if (pending->fuel == NULL)
			pending->fuel = fuel_event (self, index, event);
		/* queued, never applied here: we may be inside a delivery, and
		 * the blast must reach the neighbours through the world */
		if (pending->fuel != NULL && self->world != NULL)
			lrg_destruction_world_queue_damage (self->world, pending->fuel, NULL);
	}
}

/* announce:
 * Emits what @pending collected. The object is kept alive: a handler
 * may drop the last reference. */
static void
announce (LrgVehicleDamage *self,
          Pending          *pending,
          gboolean          was_disabled)
{
	guint i;

	g_object_ref (self);
	for (i = 0; i < pending->n_detached; i++)
		g_signal_emit (self, signals[SIGNAL_PART_DETACHED], 0, pending->detached[i], pending->bodies[i]);
	if (pending->fuel != NULL)
		g_signal_emit (self, signals[SIGNAL_FUEL_EXPLODED], 0, pending->fuel);
	if (!was_disabled && is_disabled (self))
		g_signal_emit (self, signals[SIGNAL_DISABLED], 0);
	g_clear_pointer (&pending->fuel, lrg_damage_event_free);
	g_object_unref (self);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_vehicle_damage_finalize (GObject *object)
{
	LrgVehicleDamage *self = LRG_VEHICLE_DAMAGE (object);

	g_clear_object (&self->vehicle);
	g_clear_object (&self->body);
	g_clear_object (&self->material);
	g_clear_pointer (&self->parts, g_array_unref);
	g_free (self->id);
	G_OBJECT_CLASS (lrg_vehicle_damage_parent_class)->finalize (object);
}

static void
lrg_vehicle_damage_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgVehicleDamage *self = LRG_VEHICLE_DAMAGE (object);

	switch (prop_id)
	{
	case PROP_MIN_COLLISION_SPEED:
		g_value_set_double (value, self->min_collision_speed);
		break;
	case PROP_IMPACT_RADIUS:
		g_value_set_double (value, self->impact_radius);
		break;
	case PROP_FUEL_EXPLOSION_RADIUS:
		g_value_set_double (value, self->fuel_radius);
		break;
	case PROP_FUEL_EXPLOSION_ENERGY:
		g_value_set_double (value, self->fuel_energy);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_vehicle_damage_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgVehicleDamage *self = LRG_VEHICLE_DAMAGE (object);

	switch (prop_id)
	{
	case PROP_MIN_COLLISION_SPEED:
		self->min_collision_speed = g_value_get_double (value);
		break;
	case PROP_IMPACT_RADIUS:
		self->impact_radius = g_value_get_double (value);
		break;
	case PROP_FUEL_EXPLOSION_RADIUS:
		self->fuel_radius = g_value_get_double (value);
		break;
	case PROP_FUEL_EXPLOSION_ENERGY:
		self->fuel_energy = g_value_get_double (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_vehicle_damage_class_init (LrgVehicleDamageClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GParamFlags   rw = G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_vehicle_damage_finalize;
	object_class->get_property = lrg_vehicle_damage_get_property;
	object_class->set_property = lrg_vehicle_damage_set_property;

	/**
	 * LrgVehicleDamage:min-collision-speed:
	 *
	 * Closing speed in m/s below which
	 * lrg_vehicle_damage_report_collision() ignores a crash (parking
	 * bumps).
	 *
	 * Since: 0.17
	 */
	properties[PROP_MIN_COLLISION_SPEED] =
		g_param_spec_double ("min-collision-speed", NULL, NULL, 0.0, 1000.0, 2.0, rw);
	/**
	 * LrgVehicleDamage:impact-radius:
	 *
	 * How far a reported crash reaches from the hit point in metres: the
	 * parts inside take a share of its energy (quadratic falloff).
	 *
	 * Since: 0.17
	 */
	properties[PROP_IMPACT_RADIUS] = g_param_spec_double ("impact-radius", NULL, NULL, 0.01, 100.0, 1.2, rw);
	/**
	 * LrgVehicleDamage:fuel-explosion-radius:
	 *
	 * The blast radius in metres of a failing fuel part.
	 *
	 * Since: 0.17
	 */
	properties[PROP_FUEL_EXPLOSION_RADIUS] =
		g_param_spec_double ("fuel-explosion-radius", NULL, NULL, 0.01, 1000.0, 6.0, rw);
	/**
	 * LrgVehicleDamage:fuel-explosion-energy:
	 *
	 * The energy in J at the centre of a failing fuel part's blast.
	 *
	 * Since: 0.17
	 */
	properties[PROP_FUEL_EXPLOSION_ENERGY] =
		g_param_spec_double ("fuel-explosion-energy", NULL, NULL, 1.0, 1.0e12, 400.0e3, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgVehicleDamage::part-detached:
	 * @self: the damage model
	 * @index: the part's index
	 * @body_id: the dynamics body of the loose part, or %G_MAXUINT when
	 *   the destruction world has no dynamics world (or the vehicle is
	 *   in no world): then the game spawns its own loose part from
	 *   lrg_vehicle_damage_get_part_transform() and
	 *   lrg_vehicle_get_velocity()
	 *
	 * A detachable part ran out of health and left the vehicle. Emitted
	 * once per part until it is repaired, after the damage that caused
	 * it was applied in full.
	 *
	 * Since: 0.17
	 */
	signals[SIGNAL_PART_DETACHED] =
		g_signal_new ("part-detached", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_UINT);
	/**
	 * LrgVehicleDamage::fuel-exploded:
	 * @self: the damage model
	 * @event: the explosion (already queued into the destruction world
	 *   when the vehicle is in one; outside a world the game applies it
	 *   to whatever it wants)
	 *
	 * The fuel tank failed. Emitted once until the tank is repaired.
	 *
	 * Since: 0.17
	 */
	signals[SIGNAL_FUEL_EXPLODED] =
		g_signal_new ("fuel-exploded", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 1, LRG_TYPE_DAMAGE_EVENT | G_SIGNAL_TYPE_STATIC_SCOPE);
	/**
	 * LrgVehicleDamage::disabled:
	 * @self: the damage model
	 *
	 * A critical part failed (or the shell tore): the vehicle no longer
	 * drives (lrg_vehicle_damage_is_disabled()).
	 *
	 * Since: 0.17
	 */
	signals[SIGNAL_DISABLED] =
		g_signal_new ("disabled", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 0);
}

static void
lrg_vehicle_damage_init (LrgVehicleDamage *self)
{
	self->parts = g_array_new (FALSE, TRUE, sizeof (Part));
	g_array_set_clear_func (self->parts, part_clear);
	self->min_collision_speed = 2.0;
	self->impact_radius = 1.2;
	self->fuel_radius = 6.0;
	self->fuel_energy = 400.0e3;
}

/* ==========================================================================
 * Construction
 * ========================================================================== */

LrgVehicleDamage *
lrg_vehicle_damage_new (const gchar            *id,
                        LrgVehicle             *vehicle,
                        LrgDeformableMesh      *body,
                        LrgDestructionMaterial *material)
{
	LrgVehicleDamage *self;

	g_return_val_if_fail (id != NULL && *id != '\0', NULL);
	g_return_val_if_fail (LRG_IS_VEHICLE (vehicle), NULL);
	g_return_val_if_fail (body == NULL || LRG_IS_DEFORMABLE_MESH (body), NULL);
	g_return_val_if_fail (material == NULL || LRG_IS_DESTRUCTION_MATERIAL (material), NULL);

	self = (LrgVehicleDamage *) g_object_new (LRG_TYPE_VEHICLE_DAMAGE, NULL);
	self->id = g_strdup (id);
	self->vehicle = (LrgVehicle *) g_object_ref (vehicle);
	self->body = body != NULL ? (LrgDeformableMesh *) g_object_ref (body) : NULL;
	self->material = material != NULL ? (LrgDestructionMaterial *) g_object_ref (material)
	                                  : lrg_destruction_material_new_preset ("metal", NULL);
	lrg_vehicle_damage_sync_pose (self);
	return self;
}

LrgVehicleDamage *
lrg_vehicle_damage_new_box_body (const gchar             *id,
                                 LrgVehicle              *vehicle,
                                 LrgDestructionMaterial  *material,
                                 const gfloat            *half_extents,
                                 guint                    subdivisions,
                                 GError                 **error)
{
	g_autoptr(LrgDeformableMesh) shell = NULL;
	g_autofree gchar            *shell_id = NULL;
	LrgVehicleDamage            *self;
	gfloat                       half[3] = { 0.9f, 0.55f, 2.0f };
	gfloat                       offset[3];
	guint                        n_wheels;
	guint                        i;

	g_return_val_if_fail (id != NULL && *id != '\0', NULL);
	g_return_val_if_fail (LRG_IS_VEHICLE (vehicle), NULL);
	g_return_val_if_fail (material == NULL || LRG_IS_DESTRUCTION_MATERIAL (material), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (half_extents != NULL)
		memcpy (half, half_extents, sizeof (half));
	else
	{
		gfloat reach_x = 0.0f;
		gfloat reach_z = 0.0f;

		/* the wheels' footprint plus the body's overhang: half a tyre's
		 * width and a little arch to the sides, the wheel and a bumper's
		 * length to the front and back */
		n_wheels = lrg_vehicle_get_wheel_count (vehicle);
		for (i = 0; i < n_wheels; i++)
		{
			const LrgWheel *w = lrg_vehicle_get_wheel (vehicle, i);

			reach_x = MAX (reach_x, (gfloat) fabs ((gdouble) w->offset_x) + 0.5f * w->width + 0.05f);
			reach_z = MAX (reach_z, (gfloat) fabs ((gdouble) w->offset_z) + w->radius + 0.4f);
		}
		if (n_wheels > 0)
		{
			half[0] = reach_x;
			half[2] = reach_z;
		}
	}

	shell_id = g_strconcat (id, "/shell", NULL);
	shell = lrg_deformable_mesh_new (shell_id, material);
	if (!lrg_deformable_mesh_set_box (shell, half, subdivisions, error))
		return NULL;
	/* Sheet metal on its frame behaves like a 6 mm plate (2 mm alone
	 * would fold flat under any crash worth reporting); a dent is half
	 * a metre wide; the shell never tears: the parts decide what is
	 * left of the vehicle. */
	g_object_set (shell, "thickness", 0.006, "dent-radius", 0.5, "tear-energy", G_MAXDOUBLE, NULL);

	self = lrg_vehicle_damage_new (id, vehicle, shell, material);
	/* the box stands on the vehicle's position */
	offset[0] = 0.0f;
	offset[1] = half[1];
	offset[2] = 0.0f;
	lrg_vehicle_damage_set_body_offset (self, offset);
	lrg_vehicle_damage_add_default_parts (self);
	return self;
}

LrgVehicle *
lrg_vehicle_damage_get_vehicle (LrgVehicleDamage *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), NULL);
	return self->vehicle;
}

LrgDeformableMesh *
lrg_vehicle_damage_get_body (LrgVehicleDamage *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), NULL);
	return self->body;
}

void
lrg_vehicle_damage_set_body_offset (LrgVehicleDamage *self,
                                    const gfloat     *offset)
{
	g_return_if_fail (LRG_IS_VEHICLE_DAMAGE (self));
	g_return_if_fail (offset != NULL);
	g_return_if_fail (isfinite (offset[0]) && isfinite (offset[1]) && isfinite (offset[2]));

	memcpy (self->offset, offset, sizeof (self->offset));
	lrg_vehicle_damage_sync_pose (self);
}

void
lrg_vehicle_damage_get_body_offset (LrgVehicleDamage *self,
                                    gfloat           *offset)
{
	g_return_if_fail (LRG_IS_VEHICLE_DAMAGE (self));
	g_return_if_fail (offset != NULL);
	memcpy (offset, self->offset, sizeof (self->offset));
}

void
lrg_vehicle_damage_get_transform (LrgVehicleDamage *self,
                                  gfloat           *matrix)
{
	gdouble rot[9];
	gdouble origin[3];

	g_return_if_fail (LRG_IS_VEHICLE_DAMAGE (self));
	g_return_if_fail (matrix != NULL);

	pose_of (self, rot, origin);
	matrix_of (rot, origin, matrix);
}

void
lrg_vehicle_damage_sync_pose (LrgVehicleDamage *self)
{
	gfloat m[16];

	g_return_if_fail (LRG_IS_VEHICLE_DAMAGE (self));

	if (self->body == NULL)
		return;
	lrg_vehicle_damage_get_transform (self, m);
	lrg_deformable_mesh_set_transform (self->body, m);
}

/* ==========================================================================
 * Parts
 * ========================================================================== */

gint
lrg_vehicle_damage_add_part (LrgVehicleDamage     *self,
                             const gchar          *name,
                             const gdouble        *min,
                             const gdouble        *max,
                             gdouble               health,
                             LrgVehiclePartFlags   flags,
                             guint                 wheel_index,
                             GError              **error)
{
	Part  p;
	guint k;

	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), -1);
	g_return_val_if_fail (error == NULL || *error == NULL, -1);

	if (name == NULL || *name == '\0' || min == NULL || max == NULL || !isfinite (health) || !(health > 0.0) ||
	    self->parts->len >= LRG_VEHICLE_DAMAGE_MAX_PARTS ||
	    ((flags & LRG_VEHICLE_PART_WHEEL) != 0 && wheel_index >= LRG_VEHICLE_DAMAGE_MAX_WHEELS))
		goto invalid;
	for (k = 0; k < 3; k++)
		if (!isfinite (min[k]) || !isfinite (max[k]) || !(max[k] > min[k]))
			goto invalid;
	if (find_part (self, name) >= 0)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE,
		             "The vehicle already has a part named '%s'", name);
		return -1;
	}

	memset (&p, 0, sizeof (p));
	p.name = g_strdup (name);
	memcpy (p.min, min, sizeof (p.min));
	memcpy (p.max, max, sizeof (p.max));
	p.max_health = health;
	p.health = health;
	p.flags = flags;
	p.wheel = (flags & LRG_VEHICLE_PART_WHEEL) != 0 ? wheel_index : 0;
	p.body = NO_BODY;
	g_array_append_val (self->parts, p);
	return (gint) self->parts->len - 1;

invalid:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
	                     "A vehicle part needs a name, a box with max above min, a health above 0, "
	                     "a wheel index below 8 and room in the part list");
	return -1;
}

/* add_zone:
 * A default part: the fractions @f (min x y z, max x y z, each -1 .. 1)
 * of the shell's bounding box @lo .. @hi. */
static guint
add_zone (LrgVehicleDamage    *self,
          const gchar         *name,
          const gdouble       *lo,
          const gdouble       *hi,
          const gdouble       *f,
          gdouble              health,
          LrgVehiclePartFlags  flags)
{
	gdouble min[3];
	gdouble max[3];
	guint   k;

	for (k = 0; k < 3; k++)
	{
		gdouble centre = 0.5 * (lo[k] + hi[k]);
		gdouble half = 0.5 * (hi[k] - lo[k]);

		min[k] = centre + f[k] * half;
		max[k] = centre + f[3 + k] * half;
	}
	return lrg_vehicle_damage_add_part (self, name, min, max, health, flags, 0, NULL) >= 0 ? 1 : 0;
}

guint
lrg_vehicle_damage_add_default_parts (LrgVehicleDamage *self)
{
	/* fractions of the shell's box: X right, Y up, Z forward. The panels
	 * lie on the faces they cover; engine and tank sit inside, the
	 * engine under the hood, the tank low in front of the rear bumper. */
	static const gdouble front_bumper[6] = { -1.0, -1.0, 0.9, 1.0, -0.2, 1.0 };
	static const gdouble rear_bumper[6] = { -1.0, -1.0, -1.0, 1.0, -0.2, -0.9 };
	static const gdouble hood[6] = { -0.9, 0.6, 0.4, 0.9, 1.0, 0.9 };
	static const gdouble left_door[6] = { -1.0, -0.6, -0.35, -0.8, 0.6, 0.35 };
	static const gdouble right_door[6] = { 0.8, -0.6, -0.35, 1.0, 0.6, 0.35 };
	static const gdouble roof[6] = { -0.9, 0.6, -0.6, 0.9, 1.0, 0.4 };
	static const gdouble engine[6] = { -0.6, -0.6, 0.4, 0.6, 0.5, 0.85 };
	static const gdouble fuel_tank[6] = { -0.5, -0.9, -0.85, 0.5, -0.3, -0.5 };
	gdouble lo[3] = { -0.9, -0.55, -2.0 };
	gdouble hi[3] = { 0.9, 0.55, 2.0 };
	guint   added = 0;
	guint   n_wheels;
	guint   i;
	guint   k;

	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), 0);

	/* the shell's own box, from its vertices (its frame is the body frame) */
	if (self->body != NULL)
	{
		guint         n = 0;
		const gfloat *pos = lrg_deformable_mesh_get_positions (self->body, &n);

		if (pos != NULL && n >= 3)
		{
			for (k = 0; k < 3; k++)
			{
				lo[k] = G_MAXDOUBLE;
				hi[k] = -G_MAXDOUBLE;
			}
			for (i = 0; i < n; i++)
			{
				lo[i % 3] = MIN (lo[i % 3], (gdouble) pos[i]);
				hi[i % 3] = MAX (hi[i % 3], (gdouble) pos[i]);
			}
			/* a flat mesh still gets boxes with a volume */
			for (k = 0; k < 3; k++)
				if (!(hi[k] - lo[k] > 1e-3))
				{
					lo[k] -= 0.05;
					hi[k] += 0.05;
				}
		}
	}

	added += add_zone (self, "front_bumper", lo, hi, front_bumper, 60.0e3, LRG_VEHICLE_PART_DETACHABLE);
	added += add_zone (self, "rear_bumper", lo, hi, rear_bumper, 60.0e3, LRG_VEHICLE_PART_DETACHABLE);
	added += add_zone (self, "hood", lo, hi, hood, 90.0e3, LRG_VEHICLE_PART_DETACHABLE);
	added += add_zone (self, "left_door", lo, hi, left_door, 80.0e3, LRG_VEHICLE_PART_DETACHABLE);
	added += add_zone (self, "right_door", lo, hi, right_door, 80.0e3, LRG_VEHICLE_PART_DETACHABLE);
	added += add_zone (self, "roof", lo, hi, roof, 120.0e3, LRG_VEHICLE_PART_NONE);
	added += add_zone (self, "engine", lo, hi, engine, 250.0e3, LRG_VEHICLE_PART_CRITICAL);
	added += add_zone (self, "fuel_tank", lo, hi, fuel_tank, 150.0e3, LRG_VEHICLE_PART_FUEL);

	/* one box round each wheel: the wheel's offset is in the vehicle's
	 * frame, the box in the body frame */
	n_wheels = MIN (lrg_vehicle_get_wheel_count (self->vehicle), (guint) LRG_VEHICLE_DAMAGE_MAX_WHEELS);
	for (i = 0; i < n_wheels; i++)
	{
		const LrgWheel   *w = lrg_vehicle_get_wheel (self->vehicle, i);
		g_autofree gchar *name = g_strdup_printf ("wheel_%u", i);
		gdouble           c[3];
		gdouble           h[3];
		gdouble           min[3];
		gdouble           max[3];

		c[0] = (gdouble) w->offset_x - (gdouble) self->offset[0];
		c[1] = (gdouble) w->offset_y - (gdouble) self->offset[1];
		c[2] = (gdouble) w->offset_z - (gdouble) self->offset[2];
		h[0] = MAX (0.5 * (gdouble) w->width, 0.05) + 0.05;
		h[1] = MAX ((gdouble) w->radius, 0.05);
		h[2] = h[1];
		for (k = 0; k < 3; k++)
		{
			min[k] = c[k] - h[k];
			max[k] = c[k] + h[k];
		}
		if (lrg_vehicle_damage_add_part (self, name, min, max, 70.0e3,
		                                 LRG_VEHICLE_PART_DETACHABLE | LRG_VEHICLE_PART_WHEEL, i, NULL) >= 0)
			added++;
	}
	return added;
}

guint
lrg_vehicle_damage_get_n_parts (LrgVehicleDamage *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), 0);
	return self->parts->len;
}

const gchar *
lrg_vehicle_damage_get_part_name (LrgVehicleDamage *self,
                                  guint             index)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), NULL);
	return index < self->parts->len ? part_at (self, index)->name : NULL;
}

gint
lrg_vehicle_damage_find_part (LrgVehicleDamage *self,
                              const gchar      *name)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), -1);
	g_return_val_if_fail (name != NULL, -1);
	return find_part (self, name);
}

gdouble
lrg_vehicle_damage_get_part_health (LrgVehicleDamage *self,
                                    const gchar      *name)
{
	gint i;

	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), -1.0);
	g_return_val_if_fail (name != NULL, -1.0);
	i = find_part (self, name);
	return i >= 0 ? part_at (self, (guint) i)->health : -1.0;
}

gdouble
lrg_vehicle_damage_get_part_max_health (LrgVehicleDamage *self,
                                        const gchar      *name)
{
	gint i;

	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), -1.0);
	g_return_val_if_fail (name != NULL, -1.0);
	i = find_part (self, name);
	return i >= 0 ? part_at (self, (guint) i)->max_health : -1.0;
}

gdouble
lrg_vehicle_damage_get_part_fraction (LrgVehicleDamage *self,
                                      guint             index)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), -1.0);
	if (index >= self->parts->len)
		return -1.0;
	return part_at (self, index)->health / part_at (self, index)->max_health;
}

LrgVehiclePartFlags
lrg_vehicle_damage_get_part_flags (LrgVehicleDamage *self,
                                   guint             index)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), LRG_VEHICLE_PART_NONE);
	return index < self->parts->len ? part_at (self, index)->flags : LRG_VEHICLE_PART_NONE;
}

gboolean
lrg_vehicle_damage_get_part_box (LrgVehicleDamage *self,
                                 guint             index,
                                 gdouble          *min,
                                 gdouble          *max)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), FALSE);
	g_return_val_if_fail (min != NULL && max != NULL, FALSE);

	if (index >= self->parts->len)
	{
		min[0] = min[1] = min[2] = 0.0;
		max[0] = max[1] = max[2] = 0.0;
		return FALSE;
	}
	memcpy (min, part_at (self, index)->min, 3 * sizeof (gdouble));
	memcpy (max, part_at (self, index)->max, 3 * sizeof (gdouble));
	return TRUE;
}

gboolean
lrg_vehicle_damage_get_part_transform (LrgVehicleDamage *self,
                                       guint             index,
                                       gfloat           *matrix,
                                       gfloat           *half_extents)
{
	const Part *p;
	gdouble     rot[9];
	gdouble     origin[3];
	gdouble     centre[3];
	gdouble     wc[3];
	guint       body;
	guint       k;

	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), FALSE);
	g_return_val_if_fail (matrix != NULL && half_extents != NULL, FALSE);

	if (index >= self->parts->len)
		return FALSE;
	p = part_at (self, index);
	for (k = 0; k < 3; k++)
	{
		half_extents[k] = (gfloat) (0.5 * (p->max[k] - p->min[k]));
		centre[k] = 0.5 * (p->min[k] + p->max[k]);
	}
	/* a loose part is where its body is */
	body = p->detached ? part_body (self, index) : NO_BODY;
	if (body != NO_BODY && lrg_dynamics_world_get_transform (dynamics_of (self), body, matrix, NULL))
		return TRUE;
	/* an attached one (or a loose one nobody simulates) sits in the body
	 * frame: the frame's rotation, the box centre as the origin */
	pose_of (self, rot, origin);
	to_world (rot, origin, centre, 1.0, wc);
	matrix_of (rot, wc, matrix);
	return TRUE;
}

gboolean
lrg_vehicle_damage_is_part_detached (LrgVehicleDamage *self,
                                     guint             index)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), FALSE);
	return index < self->parts->len ? part_at (self, index)->detached : FALSE;
}

gboolean
lrg_vehicle_damage_damage_part (LrgVehicleDamage *self,
                                const gchar      *name,
                                gdouble           amount)
{
	LrgDestructibleState before;
	Pending              pending;
	Part                *p;
	gboolean             was_disabled;
	gint                 i;

	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);

	i = find_part (self, name);
	if (i < 0 || !isfinite (amount) || !(amount > 0.0))
		return FALSE;
	p = part_at (self, (guint) i);
	if (!(p->health > 0.0))
		return FALSE;

	memset (&pending, 0, sizeof (pending));
	before = current_state (self);
	was_disabled = is_disabled (self);
	p->health -= amount;
	if (!(p->health > 0.0))
		fail_part (self, (guint) i, NULL, &pending);
	/* outside apply_damage the state signal is ours to emit */
	g_object_ref (self);
	lrg_destructible_emit_state_changed (LRG_DESTRUCTIBLE (self), before, current_state (self));
	announce (self, &pending, was_disabled);
	g_object_unref (self);
	return TRUE;
}

gdouble
lrg_vehicle_damage_get_total_integrity (LrgVehicleDamage *self)
{
	gdouble health = 0.0;
	gdouble total = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), 0.0);

	for (i = 0; i < self->parts->len; i++)
	{
		health += part_at (self, i)->health;
		total += part_at (self, i)->max_health;
	}
	return total > 0.0 ? health / total : 1.0;
}

gboolean
lrg_vehicle_damage_is_disabled (LrgVehicleDamage *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), FALSE);
	return is_disabled (self);
}

gboolean
lrg_vehicle_damage_is_fuel_exploded (LrgVehicleDamage *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), FALSE);
	return self->fuel_exploded;
}

/* ==========================================================================
 * Handling
 * ========================================================================== */

void
lrg_vehicle_damage_get_handling (LrgVehicleDamage   *self,
                                 LrgVehicleHandling *out)
{
	gdouble engine = 1.0;        /* the weakest critical part's health fraction */
	gdouble wheel_loss = 0.0;    /* summed 1 - fraction over wheel parts */
	gdouble steer_loss = 0.0;    /* the same over steering wheels */
	gdouble pull = 0.0;
	gdouble drag = 0.0;
	guint   n_wheel_parts = 0;
	guint   n_steer_parts = 0;
	guint   n_vehicle_wheels;
	guint   i;

	g_return_if_fail (LRG_IS_VEHICLE_DAMAGE (self));
	g_return_if_fail (out != NULL);

	memset (out, 0, sizeof (*out));
	n_vehicle_wheels = lrg_vehicle_get_wheel_count (self->vehicle);
	out->n_wheels = MIN (n_vehicle_wheels, (guint) LRG_VEHICLE_DAMAGE_MAX_WHEELS);
	for (i = 0; i < LRG_VEHICLE_DAMAGE_MAX_WHEELS; i++)
		out->wheel_grip[i] = 1.0;

	/* Every factor is written 1 - loss x (1 - fraction): at full health
	 * the product is exactly 0 and the factor exactly 1, so an undamaged
	 * vehicle keeps its values to the bit. */
	for (i = 0; i < self->parts->len; i++)
	{
		const Part *p = part_at (self, i);
		gdouble     fraction = CLAMP (p->health / p->max_health, 0.0, 1.0);
		gdouble     loss = 1.0 - fraction;
		gdouble     cx = 0.5 * (p->min[0] + p->max[0]);
		gdouble     cz = 0.5 * (p->min[2] + p->max[2]);
		/* which side of the vehicle the part is on: -1 for -X (LrgVehicle's
		 * left), +1 for +X */
		gdouble     side = cx > 1e-6 ? 1.0 : (cx < -1e-6 ? -1.0 : 0.0);

		if ((p->flags & LRG_VEHICLE_PART_CRITICAL) != 0)
			engine = MIN (engine, fraction);

		if ((p->flags & LRG_VEHICLE_PART_WHEEL) != 0)
		{
			gboolean  gone = p->detached || !(p->health > 0.0);
			LrgWheel *w = p->wheel < n_vehicle_wheels ? lrg_vehicle_get_wheel (self->vehicle, p->wheel) : NULL;

			n_wheel_parts++;
			wheel_loss += loss;
			if (w != NULL && w->is_steering_wheel)
			{
				n_steer_parts++;
				steer_loss += loss;
			}
			if (p->wheel < LRG_VEHICLE_DAMAGE_MAX_WHEELS)
				out->wheel_grip[p->wheel] = gone ? WHEEL_GRIP_GONE : 1.0 - WHEEL_GRIP_LOSS * loss;
			/* a bad wheel drags its side back: the vehicle turns towards
			 * it, more for a front wheel (it also steers) */
			pull += side * loss * (cz > 0.0 ? PULL_FRONT_WHEEL : PULL_REAR_WHEEL);
			if (gone)
				drag += DRAG_WHEEL_GONE;
		}
		else
		{
			/* a crushed side (a door) bends the frame a little that way */
			pull += side * loss * PULL_SIDE_PANEL;
			/* a missing panel opens the body to the air */
			if (p->detached)
				drag += DRAG_PANEL_GONE;
		}
	}
	if (n_wheel_parts > 0)
		wheel_loss /= (gdouble) n_wheel_parts;
	if (n_steer_parts > 0)
		steer_loss /= (gdouble) n_steer_parts;

	out->engine_power = is_disabled (self) ? 0.0 : 1.0 - ENGINE_POWER_LOSS * (1.0 - engine);
	out->top_speed = MAX (TOP_SPEED_FLOOR, (1.0 - ENGINE_SPEED_LOSS * (1.0 - engine)) *
	                                       (1.0 - WHEEL_SPEED_LOSS * wheel_loss));
	out->brake = 1.0 - WHEEL_BRAKE_LOSS * wheel_loss;
	out->steering_range = 1.0 - STEER_RANGE_LOSS * steer_loss;
	out->steering_pull = CLAMP (pull, -PULL_LIMIT, PULL_LIMIT);
	out->drag = drag;
}

void
lrg_vehicle_damage_capture_baseline (LrgVehicleDamage *self)
{
	guint i;

	g_return_if_fail (LRG_IS_VEHICLE_DAMAGE (self));

	self->base_acceleration = lrg_vehicle_get_acceleration (self->vehicle);
	self->base_max_speed = lrg_vehicle_get_max_speed (self->vehicle);
	self->base_braking = lrg_vehicle_get_braking (self->vehicle);
	self->base_steering = lrg_vehicle_get_max_steering_angle (self->vehicle);
	self->base_n_wheels = MIN (lrg_vehicle_get_wheel_count (self->vehicle), (guint) LRG_VEHICLE_DAMAGE_MAX_WHEELS);
	for (i = 0; i < self->base_n_wheels; i++)
		self->base_friction[i] = lrg_vehicle_get_wheel (self->vehicle, i)->friction;
	self->have_baseline = TRUE;
}

void
lrg_vehicle_damage_apply_handling (LrgVehicleDamage *self)
{
	LrgVehicleHandling h;
	guint              n;
	guint              i;

	g_return_if_fail (LRG_IS_VEHICLE_DAMAGE (self));

	if (!self->have_baseline)
		lrg_vehicle_damage_capture_baseline (self);
	lrg_vehicle_damage_get_handling (self, &h);

	/* baseline x factor, in double, rounded once: a factor of exactly 1
	 * gives back the baseline's own bits */
	lrg_vehicle_set_acceleration (self->vehicle, (gfloat) ((gdouble) self->base_acceleration * h.engine_power));
	lrg_vehicle_set_max_speed (self->vehicle,
	                           (gfloat) ((gdouble) self->base_max_speed * h.top_speed / (1.0 + h.drag)));
	lrg_vehicle_set_braking (self->vehicle, (gfloat) ((gdouble) self->base_braking * h.brake));
	lrg_vehicle_set_max_steering_angle (self->vehicle, (gfloat) ((gdouble) self->base_steering * h.steering_range));
	n = MIN (self->base_n_wheels, lrg_vehicle_get_wheel_count (self->vehicle));
	for (i = 0; i < n; i++)
		lrg_wheel_set_friction (lrg_vehicle_get_wheel (self->vehicle, i),
		                        (gfloat) ((gdouble) self->base_friction[i] * h.wheel_grip[i]));
}

void
lrg_vehicle_damage_reset_handling (LrgVehicleDamage *self)
{
	guint n;
	guint i;

	g_return_if_fail (LRG_IS_VEHICLE_DAMAGE (self));

	if (!self->have_baseline)
		return;
	lrg_vehicle_set_acceleration (self->vehicle, self->base_acceleration);
	lrg_vehicle_set_max_speed (self->vehicle, self->base_max_speed);
	lrg_vehicle_set_braking (self->vehicle, self->base_braking);
	lrg_vehicle_set_max_steering_angle (self->vehicle, self->base_steering);
	n = MIN (self->base_n_wheels, lrg_vehicle_get_wheel_count (self->vehicle));
	for (i = 0; i < n; i++)
		lrg_wheel_set_friction (lrg_vehicle_get_wheel (self->vehicle, i), self->base_friction[i]);
	self->have_baseline = FALSE;
}

void
lrg_vehicle_damage_set_steering (LrgVehicleDamage *self,
                                 gdouble           steering)
{
	LrgVehicleHandling h;

	g_return_if_fail (LRG_IS_VEHICLE_DAMAGE (self));

	if (!isfinite (steering))
		steering = 0.0;
	lrg_vehicle_damage_get_handling (self, &h);
	lrg_vehicle_set_steering (self->vehicle, (gfloat) CLAMP (steering + h.steering_pull, -1.0, 1.0));
}

/* ==========================================================================
 * Collisions and repair
 * ========================================================================== */

gboolean
lrg_vehicle_damage_report_collision (LrgVehicleDamage *self,
                                     const gdouble    *world_point,
                                     const gdouble    *world_normal,
                                     gdouble           relative_speed,
                                     gdouble           other_mass)
{
	g_autoptr(LrgDamageEvent) ev = NULL;
	gdouble                   dir[3];
	gdouble                   key[8];
	gdouble                   mass;
	gdouble                   reduced;
	gdouble                   len;
	guint                     k;

	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), FALSE);
	g_return_val_if_fail (world_point != NULL && world_normal != NULL, FALSE);

	if (!isfinite (relative_speed) || !(relative_speed > 0.0) || relative_speed < self->min_collision_speed ||
	    !isfinite (world_point[0]) || !isfinite (world_point[1]) || !isfinite (world_point[2]))
		return FALSE;

	/* the blow's direction: the normal, or towards the middle of the
	 * body when the caller has none */
	memcpy (dir, world_normal, sizeof (dir));
	len = sqrt (dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
	if (!isfinite (len) || !(len > 1e-9))
	{
		gdouble rot[9];
		gdouble origin[3];

		pose_of (self, rot, origin);
		for (k = 0; k < 3; k++)
			dir[k] = origin[k] - world_point[k];
		len = sqrt (dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
		if (!(len > 1e-9))
		{
			dir[0] = 0.0;
			dir[1] = -1.0;
			dir[2] = 0.0;
			len = 1.0;
		}
	}
	for (k = 0; k < 3; k++)
		dir[k] /= len;

	/* Two bodies m and M closing at v lose at most the kinetic energy of
	 * the reduced mass mu = m M / (m + M) moving at v (the energy in the
	 * centre-of-mass frame); against something that does not move mu is
	 * the vehicle's own mass. The momentum exchanged is mu v, the energy
	 * (mu v) v / 2, which is what an impact event computes from them. */
	mass = MAX ((gdouble) lrg_vehicle_get_mass (self->vehicle), 1.0);
	reduced = (isfinite (other_mass) && other_mass > 0.0) ? mass * other_mass / (mass + other_mass) : mass;
	ev = lrg_damage_event_new_impact (world_point, dir, reduced * relative_speed, relative_speed, self->impact_radius);
	if (ev == NULL)
		return FALSE;
	/* the seed names the crash by its own numbers: the same crash seeds
	 * whatever it breaks the same way */
	memcpy (key, world_point, 3 * sizeof (gdouble));
	memcpy (key + 3, dir, 3 * sizeof (gdouble));
	key[6] = relative_speed;
	key[7] = reduced;
	ev->seed = lrg_state_hash_data ((const guint8 *) key, sizeof (key), 0);

	if (self->world != NULL)
		return lrg_destruction_world_queue_damage (self->world, ev, NULL);
	return lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (self), ev, NULL, NULL);
}

gboolean
lrg_vehicle_damage_repair_part (LrgVehicleDamage *self,
                                const gchar      *name)
{
	LrgDestructibleState before;
	Part                *p;
	gint                 i;

	g_return_val_if_fail (LRG_IS_VEHICLE_DAMAGE (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);

	i = find_part (self, name);
	if (i < 0)
		return FALSE;
	before = current_state (self);
	p = part_at (self, (guint) i);
	if (p->detached)
		drop_part_piece (self, (guint) i);
	p->detached = FALSE;
	p->health = p->max_health;
	if ((p->flags & LRG_VEHICLE_PART_FUEL) != 0)
		self->fuel_exploded = FALSE;
	lrg_destructible_emit_state_changed (LRG_DESTRUCTIBLE (self), before, current_state (self));
	return TRUE;
}

void
lrg_vehicle_damage_repair_all (LrgVehicleDamage *self)
{
	g_return_if_fail (LRG_IS_VEHICLE_DAMAGE (self));

	g_object_ref (self);
	/* the interface's restore: parts, loose pieces, shell, state signal */
	lrg_destructible_restore (LRG_DESTRUCTIBLE (self));
	if (self->have_baseline)
		lrg_vehicle_damage_apply_handling (self);
	g_object_unref (self);
}

/* ==========================================================================
 * LrgDestructible
 * ========================================================================== */

static const gchar *
vd_get_id (LrgDestructible *d)
{
	return LRG_VEHICLE_DAMAGE (d)->id;
}

static LrgDestructionDimension
vd_get_dimension (LrgDestructible *d)
{
	return LRG_DESTRUCTION_DIMENSION_3D;
}

/* vd_get_bounds:
 * The world box of the shell and of every part still on the vehicle,
 * at the vehicle's pose now. */
static void
vd_get_bounds (LrgDestructible *d,
               gdouble         *min,
               gdouble         *max)
{
	LrgVehicleDamage *self = LRG_VEHICLE_DAMAGE (d);
	gdouble           rot[9];
	gdouble           origin[3];
	gboolean          any = FALSE;
	guint             i;
	guint             k;

	pose_of (self, rot, origin);
	for (k = 0; k < 3; k++)
	{
		min[k] = G_MAXDOUBLE;
		max[k] = -G_MAXDOUBLE;
	}
	if (self->body != NULL && shell_state (self) != LRG_DESTRUCTIBLE_STATE_DESTROYED)
	{
		lrg_vehicle_damage_sync_pose (self);
		lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (self->body), min, max);
		any = TRUE;
	}
	for (i = 0; i < self->parts->len; i++)
	{
		const Part *p = part_at (self, i);
		guint       corner;

		if (p->detached)
			continue;
		/* the eight corners of the turned box */
		for (corner = 0; corner < 8; corner++)
		{
			gdouble c[3];
			gdouble w[3];

			c[0] = (corner & 1) != 0 ? p->max[0] : p->min[0];
			c[1] = (corner & 2) != 0 ? p->max[1] : p->min[1];
			c[2] = (corner & 4) != 0 ? p->max[2] : p->min[2];
			to_world (rot, origin, c, 1.0, w);
			for (k = 0; k < 3; k++)
			{
				min[k] = MIN (min[k], w[k]);
				max[k] = MAX (max[k], w[k]);
			}
		}
		any = TRUE;
	}
	if (!any)
		for (k = 0; k < 3; k++)
			min[k] = max[k] = origin[k];
}

static LrgDestructionMaterial *
vd_get_material (LrgDestructible *d)
{
	return LRG_VEHICLE_DAMAGE (d)->material;
}

static LrgDestructibleState
vd_get_state (LrgDestructible *d)
{
	return current_state (LRG_VEHICLE_DAMAGE (d));
}

/* probe_point:
 * The world point of part @p the event is measured at: the point of the
 * part's box nearest the event's centre, or, for a projectile, nearest
 * the point of its flight line that passes closest to the box's centre
 * (close enough to the true nearest pair for boxes the size of a door). */
static void
probe_point (const Part           *p,
             const LrgDamageEvent *event,
             const gdouble        *rot,
             const gdouble        *origin,
             gdouble              *out)
{
	gdouble e[3];
	gdouble q[3];
	guint   k;

	to_body (rot, origin, event->position, 1.0, e);
	if (event->kind == LRG_DAMAGE_KIND_PROJECTILE)
	{
		gdouble dir[3];
		gdouble t = 0.0;

		to_body (rot, origin, event->direction, 0.0, dir);
		for (k = 0; k < 3; k++)
			t += (0.5 * (p->min[k] + p->max[k]) - e[k]) * dir[k];
		t = CLAMP (t, 0.0, event->length);
		for (k = 0; k < 3; k++)
			e[k] += t * dir[k];
	}
	for (k = 0; k < 3; k++)
		q[k] = CLAMP (e[k], p->min[k], p->max[k]);
	to_world (rot, origin, q, 1.0, out);
}

static gboolean
vd_apply_damage (LrgDestructible       *d,
                 const LrgDamageEvent  *event,
                 LrgDamageResult       *result,
                 GError               **error)
{
	LrgVehicleDamage *self = LRG_VEHICLE_DAMAGE (d);
	Pending           pending;
	gdouble           rot[9];
	gdouble           origin[3];
	gboolean          was_disabled = is_disabled (self);
	guint             n_parts = self->parts->len;
	guint             i;

	memset (&pending, 0, sizeof (pending));
	pose_of (self, rot, origin);

	/* 1. the shell dents: it gets the event as it is, in world space,
	 * and converts with the body-to-world matrix it was just given */
	if (self->body != NULL)
	{
		LrgDamageEvent  inward = *event;
		LrgDamageResult shell;

		/* A blow can only push a shell in. An impact whose direction
		 * points away from the middle of the body is the other party's
		 * half of a crash (one event reaches both vehicles: the world
		 * delivers by area): by action and reaction this vehicle is
		 * pushed the opposite way, so the shell gets it turned round. */
		if (event->kind == LRG_DAMAGE_KIND_IMPACT)
		{
			gdouble along = 0.0;
			guint   k;

			for (k = 0; k < 3; k++)
				along += event->direction[k] * (origin[k] - event->position[k]);
			if (along < 0.0)
				for (k = 0; k < 3; k++)
					inward.direction[k] = -event->direction[k];
		}
		lrg_vehicle_damage_sync_pose (self);
		if (lrg_destructible_apply_damage (LRG_DESTRUCTIBLE (self->body), &inward, &shell, NULL) && shell.hit)
		{
			result->hit = TRUE;
			memcpy (result->hit_point, shell.hit_point, sizeof (shell.hit_point));
			memcpy (result->hit_normal, shell.hit_normal, sizeof (shell.hit_normal));
			result->energy_absorbed += shell.energy_absorbed;
			result->pieces_damaged += shell.pieces_damaged;
			result->pieces_broken += shell.pieces_broken;
			result->pieces_detached += shell.pieces_detached;
			result->volume_removed += shell.volume_removed;
		}
	}

	/* 2. the parts, in the order they were added: the event's energy at
	 * each part's nearest point, through the material */
	for (i = 0; i < n_parts; i++)
	{
		Part    *p = part_at (self, i);
		gdouble  at[3];
		gdouble  effective;

		if (p->detached || !(p->health > 0.0))
			continue;
		probe_point (p, event, rot, origin, at);
		effective = lrg_destruction_material_effective_damage (self->material, event->type,
		                                                       lrg_damage_event_energy_at (event, at));
		if (!(effective > 0.0))
			continue;
		if (!result->hit)
		{
			result->hit = TRUE;
			memcpy (result->hit_point, at, sizeof (at));
		}
		result->energy_absorbed += MIN (effective, p->health);
		p->health -= effective;
		if (p->health > 0.0)
		{
			result->pieces_damaged++;
			continue;
		}
		result->pieces_broken++;
		if ((p->flags & LRG_VEHICLE_PART_DETACHABLE) != 0)
		{
			result->pieces_detached++;
			result->volume_removed += part_volume (p);
		}
		fail_part (self, i, event, &pending);
	}

	/* 3. the signals, with the state whole (the wrapper emits
	 * state-changed after we return) */
	announce (self, &pending, was_disabled);
	return TRUE;
}

static void
vd_step (LrgDestructible *d,
         gdouble          dt)
{
	/* nothing runs on time; the step keeps the shell under the vehicle,
	 * and the world reads the bounds again right after */
	lrg_vehicle_damage_sync_pose (LRG_VEHICLE_DAMAGE (d));
}

static void
vd_restore (LrgDestructible *d)
{
	LrgVehicleDamage *self = LRG_VEHICLE_DAMAGE (d);
	guint             i;

	for (i = 0; i < self->parts->len; i++)
	{
		Part *p = part_at (self, i);

		if (p->detached)
			drop_part_piece (self, i);
		p->health = p->max_health;
		p->detached = FALSE;
	}
	self->fuel_exploded = FALSE;
	if (self->body != NULL)
		lrg_destructible_restore (LRG_DESTRUCTIBLE (self->body));
	lrg_vehicle_damage_sync_pose (self);
}

static void
vd_attach (LrgDestructible     *d,
           LrgDestructionWorld *world)
{
	LRG_VEHICLE_DAMAGE (d)->world = world;
}

static void
vd_detach (LrgDestructible     *d,
           LrgDestructionWorld *world)
{
	LrgVehicleDamage *self = LRG_VEHICLE_DAMAGE (d);
	guint             i;

	/* loose parts stay with the world's debris manager, which removes
	 * them on its own budget; their handles mean nothing elsewhere */
	for (i = 0; i < self->parts->len; i++)
		part_at (self, i)->body = NO_BODY;
	self->world = NULL;
}

/* how many points a side vd_occupancy() samples the part boxes at */
#define OCCUPANCY_POINTS (4)

/* vd_occupancy:
 * The matter of a vehicle is its shell plus the parts still on it:
 *
 *   - the shell, when there is one and it is not torn, as the deformable
 *     mesh answers (the volume its dented surface encloses);
 *   - every part that is not detached, as its box in the vehicle's frame
 *     where the vehicle is now. A detached part is a loose body and is
 *     not counted: a car that lost its doors has holes there.
 *
 * The parts are sampled at 4 x 4 x 4 points of the box (the middles of
 * its cells), each taken into the vehicle's frame. Shell and parts
 * overlap (a door is part of the shell's shape), so the two answers are
 * not added: the larger one is returned, which is exact when one
 * contains the other and a lower bound otherwise. One material. */
static gdouble
vd_occupancy (LrgDestructible         *d,
              const gdouble           *min,
              const gdouble           *max,
              LrgDestructionMaterial **material)
{
	LrgVehicleDamage *self = LRG_VEHICLE_DAMAGE (d);
	gdouble           rot[9];
	gdouble           origin[3];
	gdouble           shell = 0.0;
	gdouble           parts;
	guint             inside = 0;
	guint             ix;
	guint             iy;
	guint             iz;

	*material = NULL;
	if (self->body != NULL && shell_state (self) != LRG_DESTRUCTIBLE_STATE_DESTROYED)
	{
		lrg_vehicle_damage_sync_pose (self);
		shell = lrg_destructible_get_occupancy (LRG_DESTRUCTIBLE (self->body), min, max, NULL);
	}

	pose_of (self, rot, origin);
	for (iz = 0; iz < OCCUPANCY_POINTS; iz++)
		for (iy = 0; iy < OCCUPANCY_POINTS; iy++)
			for (ix = 0; ix < OCCUPANCY_POINTS; ix++)
			{
				gdouble w[3];
				gdouble l[3];
				guint   i;

				w[0] = min[0] + (max[0] - min[0]) * ((gdouble) ix + 0.5) / (gdouble) OCCUPANCY_POINTS;
				w[1] = min[1] + (max[1] - min[1]) * ((gdouble) iy + 0.5) / (gdouble) OCCUPANCY_POINTS;
				w[2] = min[2] + (max[2] - min[2]) * ((gdouble) iz + 0.5) / (gdouble) OCCUPANCY_POINTS;
				to_body (rot, origin, w, 1.0, l);
				for (i = 0; i < self->parts->len; i++)
				{
					const Part *p = part_at (self, i);

					if (!p->detached &&
					    l[0] >= p->min[0] && l[0] <= p->max[0] &&
					    l[1] >= p->min[1] && l[1] <= p->max[1] &&
					    l[2] >= p->min[2] && l[2] <= p->max[2])
					{
						inside++;
						break;
					}
				}
			}
	parts = (gdouble) inside / (gdouble) (OCCUPANCY_POINTS * OCCUPANCY_POINTS * OCCUPANCY_POINTS);
	if (shell > 0.0 || parts > 0.0)
		*material = self->material;
	return MAX (shell, parts);
}

/* the snapshot pair is defined after the state code it wraps */
static GBytes  *vd_save_snapshot (LrgDestructible  *d);
static gboolean vd_load_snapshot (LrgDestructible  *d,
                                  GBytes           *bytes,
                                  GError          **error);

static void
lrg_vehicle_damage_destructible_init (LrgDestructibleInterface *iface)
{
	iface->get_destructible_id = vd_get_id;
	iface->get_dimension = vd_get_dimension;
	iface->get_bounds = vd_get_bounds;
	iface->get_material = vd_get_material;
	iface->get_state = vd_get_state;
	iface->apply_damage = vd_apply_damage;
	iface->step = vd_step;
	iface->restore = vd_restore;
	iface->attach = vd_attach;
	iface->detach = vd_detach;
	iface->occupancy = vd_occupancy;
	iface->save_snapshot = vd_save_snapshot;
	iface->load_snapshot = vd_load_snapshot;
}

/* ==========================================================================
 * LrgSimStateful
 *
 * magic, version, part count, the fuel flag; per part its health, its
 * detached flag and, for a loose part with a body, the body's pose,
 * velocities and rest state (never its id); then the shell's own state
 * as one block.
 * ========================================================================== */

/* What a load reads per part before anything is touched. */
typedef struct
{
	gdouble  health;
	gboolean detached;
	gboolean has_body;
	gfloat   pose[13];
	guint    quiet;
	gboolean sleeping;
	gboolean frozen;
} PartState;

static const gchar *
vd_state_id (LrgSimStateful *s)
{
	return LRG_VEHICLE_DAMAGE (s)->id;
}

static void
vd_save_state (LrgSimStateful *s,
               LrgStateBuffer *buf)
{
	LrgVehicleDamage *self = LRG_VEHICLE_DAMAGE (s);
	LrgDynamicsWorld *dyn = dynamics_of (self);
	guint             i;
	guint             k;

	lrg_state_buffer_write_uint32 (buf, STATE_MAGIC);
	lrg_state_buffer_write_uint32 (buf, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buf, self->parts->len);
	lrg_state_buffer_write_boolean (buf, self->fuel_exploded);
	for (i = 0; i < self->parts->len; i++)
	{
		const Part *p = part_at (self, i);
		guint       body = p->detached ? part_body (self, i) : NO_BODY;
		gfloat      pose[13];
		guint       quiet = 0;
		gboolean    sleeping = FALSE;
		gboolean    frozen = FALSE;

		/* the loose part's pose and velocities: a load builds the body
		 * again, resting as this one rests */
		memset (pose, 0, sizeof (pose));
		pose[6] = 1.0f;
		if (body != NO_BODY)
		{
			lrg_dynamics_world_get_position (dyn, body, pose, NULL);
			lrg_dynamics_world_get_orientation (dyn, body, pose + 3, NULL);
			lrg_dynamics_world_get_linear_velocity (dyn, body, pose + 7, NULL);
			lrg_dynamics_world_get_angular_velocity (dyn, body, pose + 10, NULL);
			lrg_dyn_get_body_rest (dyn, body, &quiet, &sleeping, &frozen);
		}
		lrg_state_buffer_write_double (buf, p->health);
		lrg_state_buffer_write_boolean (buf, p->detached);
		lrg_state_buffer_write_boolean (buf, body != NO_BODY);
		for (k = 0; k < 13; k++)
			lrg_state_buffer_write_float (buf, pose[k]);
		lrg_state_buffer_write_uint32 (buf, quiet);
		lrg_state_buffer_write_boolean (buf, sleeping);
		lrg_state_buffer_write_boolean (buf, frozen);
	}
	lrg_state_buffer_write_boolean (buf, self->body != NULL);
	if (self->body != NULL)
	{
		g_autoptr(LrgStateBuffer) inner = lrg_state_buffer_new ();
		const guint8             *data;
		gsize                     size = 0;

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->body), inner);
		data = lrg_state_buffer_get_data (inner, &size);
		lrg_state_buffer_write_data (buf, data, size);
	}
}

static gboolean
vd_load_state (LrgSimStateful  *s,
               LrgStateBuffer  *buf,
               GError         **error)
{
	LrgVehicleDamage     *self = LRG_VEHICLE_DAMAGE (s);
	LrgDynamicsWorld     *dyn = dynamics_of (self);
	g_autofree PartState *loaded = NULL;
	g_autoptr(GBytes)     shell = NULL;
	LrgDestructibleState  before;
	guint32               magic;
	guint32               version;
	guint32               n;
	gboolean              fuel;
	gboolean              has_shell;
	guint                 i;
	guint                 k;

	/* --- read and check everything before touching anything --- */
	magic = lrg_state_buffer_read_uint32 (buf);
	version = lrg_state_buffer_read_uint32 (buf);
	n = lrg_state_buffer_read_uint32 (buf);
	fuel = lrg_state_buffer_read_boolean (buf);
	if (!lrg_state_buffer_check (buf, NULL) || magic != STATE_MAGIC || version != STATE_VERSION ||
	    n != self->parts->len)
		goto corrupt;
	loaded = g_new0 (PartState, MAX (n, 1u));
	for (i = 0; i < n; i++)
	{
		const Part *p = part_at (self, i);
		PartState  *l = &loaded[i];

		l->health = lrg_state_buffer_read_double (buf);
		l->detached = lrg_state_buffer_read_boolean (buf);
		l->has_body = lrg_state_buffer_read_boolean (buf);
		for (k = 0; k < 13; k++)
			l->pose[k] = lrg_state_buffer_read_float (buf);
		l->quiet = lrg_state_buffer_read_uint32 (buf);
		l->sleeping = lrg_state_buffer_read_boolean (buf);
		l->frozen = lrg_state_buffer_read_boolean (buf);
		if (!lrg_state_buffer_check (buf, NULL))
			goto corrupt;
		/* a health this part can have; only a failed detachable part is
		 * loose; only a loose part has a body */
		if (!isfinite (l->health) || l->health < 0.0 || l->health > p->max_health ||
		    (l->detached && ((p->flags & LRG_VEHICLE_PART_DETACHABLE) == 0 || l->health > 0.0)) ||
		    (l->has_body && !l->detached))
			goto corrupt;
		for (k = 0; k < 13; k++)
			if (!isfinite (l->pose[k]))
				goto corrupt;
	}
	has_shell = lrg_state_buffer_read_boolean (buf);
	if (!lrg_state_buffer_check (buf, NULL) || has_shell != (self->body != NULL))
		goto corrupt;
	if (has_shell)
	{
		shell = lrg_state_buffer_read_data (buf);
		if (shell == NULL || !lrg_state_buffer_check (buf, NULL))
			goto corrupt;
	}

	/* --- the shell first: its load is all-or-nothing, and until it
	 * succeeds nothing of ours has changed --- */
	before = current_state (self);
	if (has_shell)
	{
		g_autoptr(LrgStateBuffer) inner = lrg_state_buffer_new_from_bytes (shell);

		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->body), inner, error))
			return FALSE;
	}

	/* --- commit --- */
	/* The loose bodies of now go (the debris manager's state was loaded
	 * before ours: it kept or dropped its pieces already). Last part
	 * first: the dynamics world hands freed slots out again last in,
	 * first out, and the bodies below are built first part first, so
	 * every part that is loose both now and in the loaded state gets its
	 * old slot back. Slot order decides which of two touching bodies is
	 * "A" in their contact, so without this a peer that loaded twice
	 * would part from one that loaded once as soon as two loose parts
	 * touched. */
	for (i = n; i > 0; i--)
	{
		Part  *p = part_at (self, i - 1);
		guint  body = p->detached ? part_body (self, i - 1) : NO_BODY;

		if (body != NO_BODY)
			lrg_dynamics_world_remove_body (dyn, body, NULL);
		p->body = NO_BODY;
	}
	for (i = 0; i < n; i++)
	{
		Part *p = part_at (self, i);

		/* a piece for a part that has no body in the loaded state (a
		 * load outside a world's own load) has nothing to stand for */
		if (!loaded[i].detached || !loaded[i].has_body)
		{
			guint piece = part_piece (self, i);

			if (piece != 0)
				lrg_debris_manager_remove_piece (lrg_destruction_world_get_debris_manager (self->world), piece,
				                                 FALSE);
		}
		p->health = loaded[i].health;
		p->detached = loaded[i].detached;
	}
	self->fuel_exploded = fuel;

	/* the loose bodies of then, built again where they were, moving and
	 * resting as they did */
	for (i = 0; i < n; i++)
	{
		guint body;

		if (!loaded[i].has_body || dyn == NULL)
			continue;
		body = spawn_part_body (self, i, loaded[i].pose);
		if (body != NO_BODY)
			lrg_dyn_set_body_rest (dyn, body, loaded[i].quiet, loaded[i].sleeping, loaded[i].frozen);
	}

	lrg_vehicle_damage_sync_pose (self);
	if (self->have_baseline)
		lrg_vehicle_damage_apply_handling (self);
	lrg_destructible_emit_state_changed (LRG_DESTRUCTIBLE (self), before, current_state (self));
	return TRUE;

corrupt:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	                     "Vehicle damage state is invalid, truncated or of another part list");
	return FALSE;
}

static void
lrg_vehicle_damage_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = vd_state_id;
	iface->save_state = vd_save_state;
	iface->load_state = vd_load_state;
}

/* ==========================================================================
 * Snapshot (0.18.1): LrgDestructible::save_snapshot / load_snapshot
 *
 * The state above is enough for a rollback or a save in one process: the
 * debris manager's state is loaded beside it and the bodies are built
 * again in their old slots. A snapshot goes to another process alone (a
 * late joiner), and there three things are missing, the same three a
 * fractured mesh's snapshot carries:
 *
 * - each loose part's record in the world's LrgDebrisManager (age, sleep
 *   time, settled, lifetime): without it the part starts a new debris
 *   life on the receiver and is frozen and removed later than the
 *   sender's;
 * - the bodies' poses to the bit (the state holds the public pose; see
 *   lrg_dyn_get_body_exact_pose());
 * - the dynamics world's contact state of the bodies (see
 *   lrg_dyn_save_contact_state()): parts sliding and tumbling on the
 *   ground and on each other are solved from the sender's manifolds, in
 *   the sender's order, although the receiver holds them in other slots.
 *
 *   magic "LRVP" (u32), version (u32),
 *   own state      (u32 length + the LrgSimStateful bytes above),
 *   debris records (u32 length + lrg_debris_manager_save_owner() of this
 *                   vehicle's id; length 0 outside a world),
 *   exact poses    (u32 count, then per loose part with a body, part
 *                   order: its index (u32), centre of mass (3 f32) and
 *                   orientation (4 f32) as the dynamics world stores them),
 *   contact state  (u32 length + lrg_dyn_save_contact_state() for the
 *                   bodies of the pose list in its order; length 0
 *                   without a dynamics world),
 *   FNV-1a 64 of everything before it.
 *
 * The vehicle's own pose is not in it (it is the LrgVehicle's, which the
 * game replicates as it replicates any vehicle), nor is the handling.
 * ========================================================================== */

#define VD_SNAPSHOT_MAGIC       (0x5056524cu)   /* "LRVP", little-endian */
#define VD_SNAPSHOT_VERSION     (1u)
#define VD_SNAPSHOT_POSE_BYTES  (32u)           /* part index + 7 floats */

/* one loose part's exact pose, as read from a snapshot */
typedef struct
{
	guint32 part;
	gfloat  center[3];
	gfloat  orientation[4];
} VdSnapshotPose;

/* 64-bit FNV-1a: catches truncation and damage, not forgery. */
static guint64
vd_snapshot_fnv1a (const guint8 *data,
                   gsize         size)
{
	guint64 h = G_GUINT64_CONSTANT (0xcbf29ce484222325);
	gsize   i;

	for (i = 0; i < size; i++)
	{
		h ^= data[i];
		h *= G_GUINT64_CONSTANT (0x100000001b3);
	}
	return h;
}

/* vd_loose_bodies:
 * The dynamics ids of the loose parts that have a body, in part order
 * (the order both sides list them in); their part indices go to @parts. */
static GArray *
vd_loose_bodies (LrgVehicleDamage *self,
                 GArray           *parts)
{
	GArray *ids = g_array_new (FALSE, FALSE, sizeof (guint));
	guint   i;

	for (i = 0; i < self->parts->len; i++)
	{
		guint   body = part_at (self, i)->detached ? part_body (self, i) : NO_BODY;
		guint32 index = i;

		if (body == NO_BODY)
			continue;
		g_array_append_val (ids, body);
		g_array_append_val (parts, index);
	}
	return ids;
}

static GBytes *
vd_save_snapshot (LrgDestructible *d)
{
	LrgVehicleDamage          *self = LRG_VEHICLE_DAMAGE (d);
	LrgDynamicsWorld          *dyn = dynamics_of (self);
	g_autoptr(LrgStateBuffer)  buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)  own = lrg_state_buffer_new ();
	g_autoptr(GBytes)          records = NULL;
	g_autoptr(GArray)          parts = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GArray)          ids = NULL;
	g_autoptr(GByteArray)      contacts = g_byte_array_new ();
	const guint8              *data;
	gsize                      size = 0;
	guint                      i;
	guint                      k;

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self), own);
	if (self->world != NULL)
		records = lrg_debris_manager_save_owner (lrg_destruction_world_get_debris_manager (self->world), self->id);

	lrg_state_buffer_write_uint32 (buffer, VD_SNAPSHOT_MAGIC);
	lrg_state_buffer_write_uint32 (buffer, VD_SNAPSHOT_VERSION);
	data = lrg_state_buffer_get_data (own, &size);
	lrg_state_buffer_write_data (buffer, data, size);
	data = records != NULL ? g_bytes_get_data (records, &size) : NULL;
	lrg_state_buffer_write_data (buffer, data, data != NULL ? size : 0);

	/* the loose bodies' poses as stored, in part order (the order the own
	 * state lists them in and a load rebuilds them in) */
	ids = vd_loose_bodies (self, parts);
	lrg_state_buffer_write_uint32 (buffer, ids->len);
	for (i = 0; i < ids->len; i++)
	{
		gfloat pose[7] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };

		lrg_dyn_get_body_exact_pose (dyn, g_array_index (ids, guint, i), pose, pose + 3);
		lrg_state_buffer_write_uint32 (buffer, g_array_index (parts, guint32, i));
		for (k = 0; k < 7; k++)
			lrg_state_buffer_write_float (buffer, pose[k]);
	}

	/* and their contact state */
	if (dyn == NULL ||
	    !lrg_dyn_save_contact_state (dyn, (const guint *) (gpointer) ids->data, ids->len, NULL, NULL, contacts))
		g_byte_array_set_size (contacts, 0);
	lrg_state_buffer_write_data (buffer, contacts->data, contacts->len);

	data = lrg_state_buffer_get_data (buffer, &size);
	lrg_state_buffer_write_uint64 (buffer, vd_snapshot_fnv1a (data, size));
	return lrg_state_buffer_to_bytes (buffer);
}

/* vd_snapshot_load:
 * The loader. With @guarded the state of now is kept as a snapshot of
 * its own first and put back when the load fails after it began to
 * change things, so that a refused snapshot changes nothing; the undo
 * itself runs unguarded. */
static gboolean
vd_snapshot_load (LrgVehicleDamage  *self,
                  GBytes            *bytes,
                  gboolean           guarded,
                  GError           **error)
{
	LrgDynamicsWorld           *dyn = dynamics_of (self);
	g_autoptr(LrgStateBuffer)   buffer = NULL;
	g_autoptr(LrgStateBuffer)   own_buffer = NULL;
	g_autoptr(GBytes)           own = NULL;
	g_autoptr(GBytes)           records = NULL;
	g_autoptr(GBytes)           contacts = NULL;
	g_autoptr(GBytes)           undo = NULL;
	g_autoptr(GArray)           parts = NULL;
	g_autoptr(GArray)           ids = NULL;
	g_autofree VdSnapshotPose  *poses = NULL;
	const guint8               *data;
	gsize                       size = 0;
	guint32                     magic;
	guint32                     version;
	guint32                     n_poses;
	guint64                     sum;
	gboolean                    has_records;
	guint                       i;
	guint                       k;

	/* 1. the container, before anything changes: magic, version, the
	 *    blocks, a pose list that fits, parts of this vehicle in rising
	 *    order, and the checksum over all of it */
	data = g_bytes_get_data (bytes, &size);
	if (data == NULL || size < 32)
		goto corrupt;
	buffer = lrg_state_buffer_new_from_bytes (bytes);
	magic = lrg_state_buffer_read_uint32 (buffer);
	version = lrg_state_buffer_read_uint32 (buffer);
	if (magic != VD_SNAPSHOT_MAGIC || version != VD_SNAPSHOT_VERSION)
		goto corrupt;
	own = lrg_state_buffer_read_data (buffer);
	records = lrg_state_buffer_read_data (buffer);
	n_poses = lrg_state_buffer_read_uint32 (buffer);
	if (own == NULL || records == NULL || !lrg_state_buffer_check (buffer, NULL) || n_poses > self->parts->len ||
	    lrg_state_buffer_get_remaining (buffer) < (gsize) n_poses * VD_SNAPSHOT_POSE_BYTES + 4 + 8)
		goto corrupt;
	poses = g_new0 (VdSnapshotPose, MAX (n_poses, 1u));
	for (i = 0; i < n_poses; i++)
	{
		gdouble length2 = 0.0;

		poses[i].part = lrg_state_buffer_read_uint32 (buffer);
		for (k = 0; k < 3; k++)
			poses[i].center[k] = lrg_state_buffer_read_float (buffer);
		for (k = 0; k < 4; k++)
		{
			poses[i].orientation[k] = lrg_state_buffer_read_float (buffer);
			length2 += (gdouble) poses[i].orientation[k] * poses[i].orientation[k];
		}
		/* a part of this vehicle, after the one before it; finite, and a
		 * rotation up to rounding (NaN fails both tests) */
		if (poses[i].part >= self->parts->len || (i > 0 && poses[i].part <= poses[i - 1].part) ||
		    !isfinite (poses[i].center[0]) || !isfinite (poses[i].center[1]) || !isfinite (poses[i].center[2]) ||
		    !(length2 > 0.9995 && length2 < 1.0005))
			goto corrupt;
	}
	contacts = lrg_state_buffer_read_data (buffer);
	sum = lrg_state_buffer_read_uint64 (buffer);
	if (contacts == NULL || !lrg_state_buffer_check (buffer, NULL) || lrg_state_buffer_get_remaining (buffer) != 0 ||
	    sum != vd_snapshot_fnv1a (data, size - 8))
		goto corrupt;

	/* 2. the two foreign blocks are checked by their owners now: a block
	 *    that passes cannot fail to load later */
	has_records = g_bytes_get_size (records) > 0;
	if (has_records && !lrg_debris_manager_check_owner_state (records, NULL, error))
		return FALSE;
	if (g_bytes_get_size (contacts) > 0)
	{
		gsize         contacts_size = 0;
		const guint8 *contacts_data = g_bytes_get_data (contacts, &contacts_size);

		if (!lrg_dyn_check_contact_state (contacts_data, contacts_size, n_poses))
			goto corrupt;
	}

	/* 3. the own state, all or nothing by itself. It removes the loose
	 *    bodies of now (last part first) and builds the snapshot's (first
	 *    part first); each is handed to the debris piece of its part when
	 *    this side has one, or makes a new piece (debris-spawned) */
	if (guarded)
		undo = vd_save_snapshot (LRG_DESTRUCTIBLE (self));
	own_buffer = lrg_state_buffer_new_from_bytes (own);
	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self), own_buffer, error))
		return FALSE;

	/* 4. the exact poses: one per loose body, same parts, and within
	 *    rounding of the pose the state just gave that body (a pose list
	 *    that does not belong to this state is refused) */
	parts = g_array_new (FALSE, FALSE, sizeof (guint32));
	ids = vd_loose_bodies (self, parts);
	if (dyn != NULL)
	{
		if (ids->len != n_poses)
			goto mismatch;
		for (i = 0; i < n_poses; i++)
		{
			guint     body = g_array_index (ids, guint, i);
			gfloat    now[7];
			gfloat    tolerance;
			guint     quiet = 0;
			gboolean  sleeping = FALSE;
			gboolean  frozen = FALSE;

			if (g_array_index (parts, guint32, i) != poses[i].part || !lrg_dyn_get_body_exact_pose (dyn, body, now, now + 3))
				goto mismatch;
			tolerance = 1.0e-3f * (1.0f + fabsf (now[0]) + fabsf (now[1]) + fabsf (now[2]));
			for (k = 0; k < 3; k++)
				if (!(fabsf (poses[i].center[k] - now[k]) <= tolerance))
					goto mismatch;
			for (k = 0; k < 4; k++)
				if (!(fabsf (poses[i].orientation[k] - now[3 + k]) <= 1.0e-3f))
					goto mismatch;
			/* the rest the state gave the body survives the exact pose */
			lrg_dyn_get_body_rest (dyn, body, &quiet, &sleeping, &frozen);
			if (!lrg_dyn_set_body_exact_pose (dyn, body, poses[i].center, poses[i].orientation))
				goto mismatch;
			lrg_dyn_set_body_rest (dyn, body, quiet, sleeping, frozen);
		}
	}

	/* 5. the records, matched to the pieces by part index: every piece
	 *    gets the sender's age, sleep time, settled flag and lifetime and
	 *    keeps the body step 3 gave it */
	if (has_records && self->world != NULL &&
	    !lrg_debris_manager_load_owner (lrg_destruction_world_get_debris_manager (self->world), self->id, records, error))
	{
		if (undo != NULL)
			vd_snapshot_load (self, undo, FALSE, NULL);
		return FALSE;
	}

	/* 6. the contact state, last: every body is where it was and rests
	 *    as it did, so the manifolds find the bodies they were saved with */
	if (dyn != NULL && g_bytes_get_size (contacts) > 0)
	{
		gsize         contacts_size = 0;
		const guint8 *contacts_data = g_bytes_get_data (contacts, &contacts_size);

		if (!lrg_dyn_load_contact_state (dyn, (const guint *) (gpointer) ids->data, ids->len, contacts_data, contacts_size,
		                                 NULL, NULL, NULL, NULL))
			goto mismatch;
	}
	return TRUE;

mismatch:
	/* the state went in before a later block proved wrong: back to what
	 * it was */
	if (undo != NULL)
		vd_snapshot_load (self, undo, FALSE, NULL);
	/* fall through */
corrupt:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	                     "Vehicle damage snapshot is invalid or truncated");
	return FALSE;
}

static gboolean
vd_load_snapshot (LrgDestructible  *d,
                  GBytes           *bytes,
                  GError          **error)
{
	return vd_snapshot_load (LRG_VEHICLE_DAMAGE (d), bytes, TRUE, error);
}
