/* lrg-dynamics.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Portions derived from Jolt Physics (MIT), Copyright 2021 Jorrit Rouwe.
 * (The substep pipeline follows Jolt's PhysicsSystem::Update: apply
 * gravity, broadphase pairs, narrowphase with speculative contacts,
 * islands, warm-started velocity solve, integrate, linear-cast CCD,
 * position solve, sleep. Contact persistence follows
 * ContactConstraintManager.)
 *
 * The 3D rigid-body world. Bodies live in a slot array; a body id is
 * slot | (generation << 24), so the first bodies of a world keep the
 * 0.8 ids 0, 1, 2, ... and a removed body's id never comes back.
 *
 * Per substep (fixed dt):
 *   1. remember the start pose (interpolation), integrate forces and
 *      gravity into velocities, apply damping;
 *   2. refresh the broadphase AABBs of moving bodies (inflated by the
 *      speculative distance and swept by the velocity), find pairs, add
 *      plane pairs, sort them;
 *   3. narrowphase every pair into contact manifolds (analytic routines
 *      for the 0.8 primitive pairs, lrg_collide_shapes_all() otherwise),
 *      match them against last substep's manifolds to warm start, track
 *      sensor overlaps, wake sleepers touched by awake bodies;
 *   4. build islands over awake dynamic bodies (contacts + constraints);
 *   5. set up and warm start contacts and constraints, run the velocity
 *      iterations (contacts, then constraints);
 *   6. integrate positions, then sweep CCD bodies that moved far;
 *   7. run the position iterations (NGS), post_solve the constraints;
 *   8. put quiet islands to sleep, evict bodies outside the bounds,
 *      diff contacts and sensor overlaps into queued signals.
 * Signals are emitted after all substeps of lrg_dynamics_world_step().
 */

#include "config.h"

#include <math.h>
#include <stdarg.h>
#include <string.h>

#ifndef LIBREGNUM_COMPILATION
#define LIBREGNUM_COMPILATION
#endif
#include "physics/lrg-dynamics.h"
#include "physics/lrg-dynamics-private.h"
#include "physics/lrg-island.h"
#include "../core/lrg-math3d.h"
#include "../animation/lrg-bone-pose-private.h"

#define DYN_SLOT_BITS       (24u)
#define DYN_SLOT_MASK       ((1u << DYN_SLOT_BITS) - 1u)
#define DYN_GEN_MASK        (0xffu)
#define DYN_NO_SLOT         (G_MAXUINT)
#define DYN_LEGACY_SLOP     (0.005f)
#define DYN_LEGACY_BAUMGARTE (0.2f)
#define DYN_LEGACY_POSITION (0.6f)
#define DYN_CCD_FRACTION    (0.25f)
/* m/s: below it a contact holds; only with a pair function */
#define SLIDING_SPEED       (0.005f)
/* m: no thing lies deeper in another; what a file or a peer says beyond it is refused */
#define SINK_MOST           (2.0f)

typedef enum {
	DYN_SHAPE_SPHERE = 0,
	DYN_SHAPE_PLANE = 1,
	DYN_SHAPE_SPHYL = 2,
	DYN_SHAPE_INERTIAL = 3,
	DYN_SHAPE_GENERIC = 4
} DynShape;

/* a pair of slots with a cloth between them */
typedef struct
{
	guint64 key;
	gfloat  distance;
} Between;

/* what a constraint holds within a body */
typedef struct
{
	guint64 who;
	gfloat  mass;
	gfloat  place[3];                     /* in the frame of the body */
} DynRider;

typedef struct
{
	LrgSolverBody        sb;              /* centre-of-mass pose, velocities, inverse mass */
	guint                generation;
	gboolean             used;            /* the slot holds a body */
	gboolean             alive;           /* not evicted */
	gboolean             frozen;
	gboolean             sleeping;
	gboolean             allow_sleep;
	gboolean             ccd;
	gboolean             sensor;
	gboolean             material_set;
	gboolean             is_plane;
	gboolean             careful;         /* solved with more rounds than the rest */
	gboolean             pushed;          /* the same, for this substep, by a constraint that asks */
	guint                quiet;
	guint                sleep_group;
	guint                order;           /* canonical rank; the slot until a contact state is imported */
	LrgDynamicsBodyKind  kind;
	DynShape             skind;
	LrgPhysicsShape     *shape;
	gfloat               shape_rot[4];    /* body-local rotation of the shape */
	gfloat               axis[3];         /* sphyl: body-local segment axis */
	gfloat               half_length;     /* sphyl */
	gfloat               radius;          /* sphere / sphyl */
	gfloat               plane_normal[3];
	gfloat               plane_offset;
	gfloat               inner_radius;
	gfloat               mass;
	gfloat               inertia_local[9];
	gfloat               force[3];
	gfloat               torque[3];
	gfloat               prev_origin[3];
	gfloat               prev_orientation[4];
	guint                layer;
	guint32              mask;
	gfloat               friction;
	gfloat               restitution;
	gfloat               linear_damping;
	gfloat               angular_damping;
	gfloat               gravity_factor;
	guint64              user_data;
	guint                proxy;
	GArray              *debug_mesh;
	GArray              *riders;         /* DynRider; NULL for nearly all */
	gboolean             newcomer;       /* it came after was_v was noted */
	gfloat               was_v[3];       /* before anybody pushed in this substep; only while losses are counted */
	gfloat               was_w[3];
	gfloat               then_v[3];      /* once weight, forces and damping have done theirs */
	gfloat               then_w[3];
	gfloat               got[3];         /* N s and N m s from contacts and joints */
	gfloat               got_turn[3];
	gfloat               effusivity;     /* J/(m2 K s^1/2); 0: nobody said */
	gdouble              rubbed;         /* J of what it lost with others that is its share */
	gdouble              struck;
} DynBody;

typedef enum {
	DYN_EVENT_CONTACT_ADDED,
	DYN_EVENT_CONTACT_REMOVED,
	DYN_EVENT_SENSOR_ENTERED,
	DYN_EVENT_SENSOR_EXITED
} DynEventKind;

typedef struct
{
	DynEventKind       kind;
	guint              a;
	guint              b;
	LrgDynamicsContact contact;
} DynEvent;

/* how fast two came at each other, see watch_coming() */
typedef struct
{
	guint64            key;
	gfloat             speed;
	guint              age;
	gfloat             gap;        /* m between them then */
	LrgDynamicsContact contact;    /* where the solver pushed them, if it did ... */
	gboolean           pushed;
	gboolean           told;
} Coming;

typedef struct
{
	LrgDynMissedFunc func;
	gpointer         user_data;
} ComingWatcher;

struct _LrgDynamicsWorld
{
	GObject parent_instance;

	DynBody           *bodies;
	guint              n_slots;
	guint              capacity;
	GArray            *free_slots;       /* guint, LIFO */
	guint              n_bodies;         /* used slots */

	/* Canonical body order (0.18.1, see "Contact state" below). FALSE in a
	 * world that never imported a contact state: a body's rank is its slot
	 * and none of the three is read. */
	gboolean           ordered;
	GArray            *order_free;       /* guint ranks, LIFO: the exporting world's free slots */
	guint              order_next;       /* the exporting world's slot count */
	GArray            *solve_seq;        /* guint manifold indices in rank order */

	GPtrArray         *constraints;      /* LrgPhysicsConstraint, insertion order */
	guint              next_constraint_id;

	GArray            *manifolds;        /* LrgDynManifold, sorted by key */
	GArray            *old_manifolds;
	GArray            *pairs;            /* guint64 slot keys */
	GArray            *sensor_pairs;     /* guint64 (sensor slot << 32 | other slot), sorted */
	GArray            *old_sensor_pairs;
	GArray            *touching;         /* guint manifold indices reported by get_contact */
	GArray            *scratch;          /* LrgContactManifold */
	GArray            *events;           /* DynEvent */
	GArray            *evicted;          /* guint body ids */
	GArray            *planes;           /* guint plane slots */
	GHashTable        *no_collide;       /* guint64 id pair -> 1 */
	gboolean          *island_active;
	guint              island_active_cap;

	LrgBroadphase     *broadphase;
	LrgPhysicsLayers  *layers;
	LrgContactSolver  *solver;
	LrgIslandBuilder  *islands;

	gfloat             gravity[3];
	gfloat             fixed_dt;
	guint              max_substeps;
	gfloat             accumulator;
	gfloat             dropped;
	gfloat             sleep_speed2;
	guint              sleep_after;
	gfloat             restitution;
	gfloat             friction;
	gfloat             bounds_min[3];
	gfloat             bounds_max[3];
	gboolean           has_bounds;
	guint              n_islands;
	guint              next_sleep_group;
	gboolean           in_substep;
	GArray            *coming;           /* Coming; NULL: nobody wants to know */
	GArray            *watchers;         /* ComingWatcher */
	gboolean           reported;         /* touching list belongs to this step */
	gboolean           debug_match;      /* LRG_DYNAMICS_DEBUG=match */
	gboolean           debug_time;       /* LRG_DYNAMICS_DEBUG=time */
	gint64             phase_us[8];

	LrgSolverBody      world_body;

	/* What two bodies are to each other (0.38); NULL: the mean of both. */
	gfloat              pressed_dt;   /* of the substep the impulses are of */
	guint               bearing;      /* who asked for it; 0: nobody */
	GArray             *between;      /* Between: pairs with a cloth between them, for one substep; NULL: never any */
	guint               careful;      /* more rounds for the bodies marked with it; 0: nobody */
	gfloat              bear_ratio;
	gboolean            keeps_spin;   /* lrg_dynamics_world_set_keeps_spin () */
	gboolean            counts_losses;
	gdouble             joined;       /* J that all but contacts took between bodies */
	gboolean            one_place;    /* lrg_dynamics_world_set_pushes_at_one_place () */
	GArray             *borne;        /* Bearer: those that count as heavier now */
	GArray             *bear_mass;    /* Row by slot, scratch */
	LrgDynamicsPairFunc pair_func;
	gpointer            pair_data;
	GDestroyNotify      pair_destroy;
};

G_DEFINE_TYPE (LrgDynamicsWorld, lrg_dynamics_world, G_TYPE_OBJECT)

G_DEFINE_QUARK (lrg-dynamics-error-quark, lrg_dynamics_error)

G_DEFINE_BOXED_TYPE (LrgDynamicsContact, lrg_dynamics_contact, lrg_dynamics_contact_copy, lrg_dynamics_contact_free)

enum
{
	SIGNAL_CONTACT_ADDED,
	SIGNAL_CONTACT_REMOVED,
	SIGNAL_SENSOR_ENTERED,
	SIGNAL_SENSOR_EXITED,
	SIGNAL_PRE_SUBSTEP,
	SIGNAL_POST_SUBSTEP,
	N_SIGNALS
};

static guint world_signals[N_SIGNALS];

/* ==========================================================================
 * Enum and boxed types
 * ========================================================================== */

GType
lrg_dynamics_body_kind_get_type (void)
{
	static gsize guard = 0;
	static const GEnumValue values[] = {
		{ LRG_DYNAMICS_BODY_DYNAMIC, "LRG_DYNAMICS_BODY_DYNAMIC", "dynamic" },
		{ LRG_DYNAMICS_BODY_KINEMATIC, "LRG_DYNAMICS_BODY_KINEMATIC", "kinematic" },
		{ LRG_DYNAMICS_BODY_STATIC, "LRG_DYNAMICS_BODY_STATIC", "static" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&guard))
		g_once_init_leave (&guard, (gsize) g_enum_register_static ("LrgDynamicsBodyKind", values));
	return (GType) guard;
}

GType
lrg_dynamics_mass_change_get_type (void)
{
	static gsize guard = 0;
	static const GEnumValue values[] = {
		{ LRG_DYNAMICS_MASS_LEAVES, "LRG_DYNAMICS_MASS_LEAVES", "leaves" },
		{ LRG_DYNAMICS_MASS_JOINS, "LRG_DYNAMICS_MASS_JOINS", "joins" },
		{ LRG_DYNAMICS_MASS_SHIFTS, "LRG_DYNAMICS_MASS_SHIFTS", "shifts" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&guard))
		g_once_init_leave (&guard, (gsize) g_enum_register_static ("LrgDynamicsMassChange", values));
	return (GType) guard;
}

GType
lrg_dynamics_contact_kind_get_type (void)
{
	static gsize guard = 0;
	static const GEnumValue values[] = {
		{ LRG_DYNAMICS_CONTACT_SPHERE_SPHERE, "LRG_DYNAMICS_CONTACT_SPHERE_SPHERE", "sphere-sphere" },
		{ LRG_DYNAMICS_CONTACT_SPHERE_PLANE, "LRG_DYNAMICS_CONTACT_SPHERE_PLANE", "sphere-plane" },
		{ LRG_DYNAMICS_CONTACT_SPHYL_SPHERE, "LRG_DYNAMICS_CONTACT_SPHYL_SPHERE", "sphyl-sphere" },
		{ LRG_DYNAMICS_CONTACT_SPHYL_PLANE, "LRG_DYNAMICS_CONTACT_SPHYL_PLANE", "sphyl-plane" },
		{ LRG_DYNAMICS_CONTACT_SPHYL_SPHYL, "LRG_DYNAMICS_CONTACT_SPHYL_SPHYL", "sphyl-sphyl" },
		{ LRG_DYNAMICS_CONTACT_SHAPES, "LRG_DYNAMICS_CONTACT_SHAPES", "shapes" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&guard))
		g_once_init_leave (&guard, (gsize) g_enum_register_static ("LrgDynamicsContactKind", values));
	return (GType) guard;
}

GType
lrg_dynamics_debug_flags_get_type (void)
{
	static gsize guard = 0;
	static const GFlagsValue values[] = {
		{ LRG_DYNAMICS_DEBUG_NONE, "LRG_DYNAMICS_DEBUG_NONE", "none" },
		{ LRG_DYNAMICS_DEBUG_SHAPES, "LRG_DYNAMICS_DEBUG_SHAPES", "shapes" },
		{ LRG_DYNAMICS_DEBUG_AABBS, "LRG_DYNAMICS_DEBUG_AABBS", "aabbs" },
		{ LRG_DYNAMICS_DEBUG_CONTACTS, "LRG_DYNAMICS_DEBUG_CONTACTS", "contacts" },
		{ LRG_DYNAMICS_DEBUG_CONSTRAINTS, "LRG_DYNAMICS_DEBUG_CONSTRAINTS", "constraints" },
		{ LRG_DYNAMICS_DEBUG_SLEEPING, "LRG_DYNAMICS_DEBUG_SLEEPING", "sleeping" },
		{ LRG_DYNAMICS_DEBUG_CENTER_OF_MASS, "LRG_DYNAMICS_DEBUG_CENTER_OF_MASS", "center-of-mass" },
		{ LRG_DYNAMICS_DEBUG_VELOCITY, "LRG_DYNAMICS_DEBUG_VELOCITY", "velocity" },
		{ LRG_DYNAMICS_DEBUG_BROADPHASE, "LRG_DYNAMICS_DEBUG_BROADPHASE", "broadphase" },
		{ LRG_DYNAMICS_DEBUG_ALL, "LRG_DYNAMICS_DEBUG_ALL", "all" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&guard))
		g_once_init_leave (&guard, (gsize) g_flags_register_static ("LrgDynamicsDebugFlags", values));
	return (GType) guard;
}

LrgDynamicsContact *
lrg_dynamics_contact_copy (const LrgDynamicsContact *contact)
{
	g_return_val_if_fail (contact != NULL, NULL);
	return (LrgDynamicsContact *) g_memdup2 (contact, sizeof (LrgDynamicsContact));
}

void
lrg_dynamics_contact_free (LrgDynamicsContact *contact)
{
	g_free (contact);
}

/* ==========================================================================
 * Small helpers
 * ========================================================================== */

static gboolean
dyn_error (GError          **error,
           LrgDynamicsError  code,
           const gchar      *format,
           ...) G_GNUC_PRINTF (3, 4);

static gboolean
dyn_error (GError          **error,
           LrgDynamicsError  code,
           const gchar      *format,
           ...)
{
	va_list args;
	gchar *message;

	va_start (args, format);
	message = g_strdup_vprintf (format, args);
	va_end (args);
	g_set_error_literal (error, LRG_DYNAMICS_ERROR, (gint) code, message);
	g_free (message);
	return FALSE;
}

static gboolean
finite1 (gfloat value)
{
	return isfinite ((double) value) ? TRUE : FALSE;
}

static gboolean
finite3 (const gfloat *value)
{
	return finite1 (value[0]) && finite1 (value[1]) && finite1 (value[2]);
}

static gfloat
dot3 (const gfloat *a,
      const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static gfloat
len3 (const gfloat *a)
{
	return sqrtf (dot3 (a, a));
}

static void
cross3 (const gfloat *a,
        const gfloat *b,
        gfloat       *out)
{
	gfloat x;
	gfloat y;
	gfloat z;

	x = a[1] * b[2] - a[2] * b[1];
	y = a[2] * b[0] - a[0] * b[2];
	z = a[0] * b[1] - a[1] * b[0];
	out[0] = x;
	out[1] = y;
	out[2] = z;
}

static void
copy3 (gfloat       *dst,
       const gfloat *src)
{
	dst[0] = src[0];
	dst[1] = src[1];
	dst[2] = src[2];
}

static void
copy4 (gfloat       *dst,
       const gfloat *src)
{
	dst[0] = src[0];
	dst[1] = src[1];
	dst[2] = src[2];
	dst[3] = src[3];
}

static gfloat
clampf (gfloat value,
        gfloat low,
        gfloat high)
{
	if (value < low)
		return low;
	if (value > high)
		return high;
	return value;
}

static void
unit_or_fallback (const gfloat *delta,
                  gfloat       *normal)
{
	gfloat dist;

	dist = len3 (delta);
	if (dist > 1.0e-6f)
	{
		normal[0] = delta[0] / dist;
		normal[1] = delta[1] / dist;
		normal[2] = delta[2] / dist;
		return;
	}
	normal[0] = 1.0f;
	normal[1] = 0.0f;
	normal[2] = 0.0f;
}

/* Normalise a caller quaternion; NULL is identity. */
static gboolean
read_orientation (const gfloat  *in,
                  gfloat        *out,
                  GError       **error)
{
	gfloat length;

	out[0] = 0.0f;
	out[1] = 0.0f;
	out[2] = 0.0f;
	out[3] = 1.0f;
	if (in == NULL)
		return TRUE;
	if (!finite1 (in[0]) || !finite1 (in[1]) || !finite1 (in[2]) || !finite1 (in[3]))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics orientation is not finite");
	length = sqrtf (in[0] * in[0] + in[1] * in[1] + in[2] * in[2] + in[3] * in[3]);
	if (length <= 1.0e-8f)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics orientation has zero length");
	out[0] = in[0] / length;
	out[1] = in[1] / length;
	out[2] = in[2] / length;
	out[3] = in[3] / length;
	return TRUE;
}

static guint64
pair_key (guint a,
          guint b)
{
	if (a > b)
	{
		guint t;

		t = a;
		a = b;
		b = t;
	}
	return ((guint64) a << 32) | (guint64) b;
}

static gint
compare_u64 (gconstpointer a,
             gconstpointer b)
{
	guint64 x;
	guint64 y;

	x = *(const guint64 *) a;
	y = *(const guint64 *) b;
	return (x < y) ? -1 : ((x > y) ? 1 : 0);
}

/* ==========================================================================
 * Body bookkeeping
 * ========================================================================== */

static guint
body_id_of (const LrgDynamicsWorld *self,
            guint                   slot)
{
	return slot | ((self->bodies[slot].generation & DYN_GEN_MASK) << DYN_SLOT_BITS);
}

/* Slot of a live (used) id, or DYN_NO_SLOT. */
static guint
slot_of (const LrgDynamicsWorld *self,
         guint                   id)
{
	guint slot;

	if (id == LRG_DYNAMICS_WORLD_BODY)
		return DYN_NO_SLOT;
	slot = id & DYN_SLOT_MASK;
	if (slot >= self->n_slots || !self->bodies[slot].used)
		return DYN_NO_SLOT;
	if (((self->bodies[slot].generation & DYN_GEN_MASK) << DYN_SLOT_BITS) != (id & ~DYN_SLOT_MASK))
		return DYN_NO_SLOT;
	return slot;
}

static DynBody *
body_known (LrgDynamicsWorld  *self,
            guint              id,
            GError           **error)
{
	guint slot;

	slot = slot_of (self, id);
	if (slot == DYN_NO_SLOT)
	{
		dyn_error (error, LRG_DYNAMICS_ERROR_MISSING, "dynamics body %u was never added", id);
		return NULL;
	}
	return &self->bodies[slot];
}

/* A known body that is not a plane (the 0.8 "sphere_known"). */
static DynBody *
solid_known (LrgDynamicsWorld  *self,
             guint              id,
             GError           **error)
{
	DynBody *body;

	body = body_known (self, id, error);
	if (body == NULL)
		return NULL;
	if (body->is_plane)
	{
		dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics body %u is a plane", id);
		return NULL;
	}
	return body;
}

/* A known, not evicted, non-plane body. */
static DynBody *
alive_known (LrgDynamicsWorld  *self,
             guint              id,
             GError           **error)
{
	DynBody *body;

	body = solid_known (self, id, error);
	if (body == NULL)
		return NULL;
	if (!body->alive)
	{
		dyn_error (error, LRG_DYNAMICS_ERROR_MISSING, "dynamics body %u was evicted", id);
		return NULL;
	}
	return body;
}

static guint
slot_index (const LrgDynamicsWorld *self,
            const DynBody          *body)
{
	return (guint) (body - self->bodies);
}

static gboolean
body_dynamic (const DynBody *body)
{
	return body->kind == LRG_DYNAMICS_BODY_DYNAMIC && !body->frozen && body->alive;
}

/* Awake: participates in the solve this substep (or moves it). */
static gboolean
body_active (const DynBody *body)
{
	if (!body->used || !body->alive || body->frozen)
		return FALSE;
	if (body->kind == LRG_DYNAMICS_BODY_DYNAMIC)
		return !body->sleeping;
	if (body->kind == LRG_DYNAMICS_BODY_KINEMATIC)
		return dot3 (body->sb.linear_velocity, body->sb.linear_velocity) > 0.0f ||
		       dot3 (body->sb.angular_velocity, body->sb.angular_velocity) > 0.0f;
	return FALSE;
}

/* Origin (the caller's position) from the centre-of-mass pose. */
static void
body_origin (const DynBody *body,
             gfloat        *out)
{
	gfloat r[3];

	lrg_dyn_quat_rotate (body->sb.orientation, body->sb.com_local, r);
	out[0] = body->sb.position[0] - r[0];
	out[1] = body->sb.position[1] - r[1];
	out[2] = body->sb.position[2] - r[2];
}

static void
set_origin (DynBody      *body,
            const gfloat *origin)
{
	gfloat r[3];

	lrg_dyn_quat_rotate (body->sb.orientation, body->sb.com_local, r);
	body->sb.position[0] = origin[0] + r[0];
	body->sb.position[1] = origin[1] + r[1];
	body->sb.position[2] = origin[2] + r[2];
}

/* Column-major rigid transform from a rotation and a translation. */
static void
make_xf (const gfloat *q,
         const gfloat *t,
         gfloat       *m)
{
	gfloat r[9];

	lrg_dyn_quat_to_mat3 (q, r);
	m[0] = r[0];
	m[1] = r[1];
	m[2] = r[2];
	m[3] = 0.0f;
	m[4] = r[3];
	m[5] = r[4];
	m[6] = r[5];
	m[7] = 0.0f;
	m[8] = r[6];
	m[9] = r[7];
	m[10] = r[8];
	m[11] = 0.0f;
	m[12] = t[0];
	m[13] = t[1];
	m[14] = t[2];
	m[15] = 1.0f;
}

/* World transform of the body's shape (origin pose times shape_rot). */
static void
shape_xf (const DynBody *body,
          gfloat        *m)
{
	gfloat origin[3];
	gfloat q[4];

	body_origin (body, origin);
	lrg_dyn_quat_mul (body->sb.orientation, body->shape_rot, q);
	make_xf (q, origin, m);
}

/* Recompute the solver view's inverse mass and inertia from the state. */
static void
refresh_mass (DynBody *body)
{
	if (body->kind == LRG_DYNAMICS_BODY_DYNAMIC && !body->frozen && body->alive &&
	    body->mass > 0.0f)
	{
		body->sb.inv_mass = 1.0f / body->mass;
		if (!lrg_dyn_mat3_invert (body->inertia_local, body->sb.inv_inertia_local))
			memset (body->sb.inv_inertia_local, 0, sizeof (body->sb.inv_inertia_local));
	}
	else
	{
		body->sb.inv_mass = 0.0f;
	}
	lrg_dyn_solver_body_update_inertia (&body->sb);
}

static void
set_inertia_diagonal (DynBody *body,
                      gfloat   ixx,
                      gfloat   iyy,
                      gfloat   izz)
{
	memset (body->inertia_local, 0, sizeof (body->inertia_local));
	body->inertia_local[0] = ixx;
	body->inertia_local[4] = iyy;
	body->inertia_local[8] = izz;
	refresh_mass (body);
}

/* Tight world AABB of a body with a shape. */
static gboolean
body_bounds (const DynBody *body,
             gfloat        *mn,
             gfloat        *mx)
{
	gfloat m[16];

	if (body->shape == NULL)
		return FALSE;
	shape_xf (body, m);
	lrg_physics_shape_get_world_bounds (body->shape, m, mn, mx);
	return finite3 (mn) && finite3 (mx);
}

static LrgBroadphaseProxyFlags
proxy_flags_for (const DynBody *body)
{
	if (body->kind == LRG_DYNAMICS_BODY_STATIC)
		return LRG_BROADPHASE_PROXY_STATIC;
	if (body->kind == LRG_DYNAMICS_BODY_DYNAMIC && (body->sleeping || body->frozen))
		return LRG_BROADPHASE_PROXY_SLEEPING;
	return LRG_BROADPHASE_PROXY_NONE;
}

/* Inflated AABB the broadphase stores: speculative margin plus the
 * sweep of this substep's motion. */
static void
inflate_bounds (LrgDynamicsWorld *self,
                const DynBody    *body,
                gfloat           *mn,
                gfloat           *mx,
                gfloat            dt)
{
	const LrgContactSolverSettings *st;
	gfloat half;
	guint k;

	st = lrg_dyn_contact_solver_settings (self->solver);
	half = 0.5f * st->speculative_distance;
	for (k = 0; k < 3u; k++)
	{
		gfloat d;

		d = body->sb.linear_velocity[k] * dt;
		mn[k] -= half;
		mx[k] += half;
		if (d < 0.0f)
			mn[k] += d;
		else
			mx[k] += d;
	}
}

static void
sync_proxy (LrgDynamicsWorld *self,
            DynBody          *body,
            gfloat            dt)
{
	gfloat mn[3];
	gfloat mx[3];
	gfloat disp[3];

	if (body->is_plane || body->shape == NULL || !body->alive)
		return;
	if (!body_bounds (body, mn, mx))
		return;
	inflate_bounds (self, body, mn, mx, dt);
	if (body->proxy == LRG_BROADPHASE_NULL_PROXY)
	{
		body->proxy = lrg_broadphase_create_proxy (self->broadphase, mn, mx, body->layer, body->mask,
		                                           proxy_flags_for (body), slot_index (self, body));
		return;
	}
	disp[0] = body->sb.linear_velocity[0] * dt;
	disp[1] = body->sb.linear_velocity[1] * dt;
	disp[2] = body->sb.linear_velocity[2] * dt;
	lrg_broadphase_move_proxy (self->broadphase, body->proxy, mn, mx, disp);
}

static void
sync_flags (LrgDynamicsWorld *self,
            DynBody          *body)
{
	if (body->proxy != LRG_BROADPHASE_NULL_PROXY)
		lrg_broadphase_set_proxy_flags (self->broadphase, body->proxy, proxy_flags_for (body));
}

static void
drop_proxy (LrgDynamicsWorld *self,
            DynBody          *body)
{
	if (body->proxy != LRG_BROADPHASE_NULL_PROXY)
		lrg_broadphase_destroy_proxy (self->broadphase, body->proxy);
	body->proxy = LRG_BROADPHASE_NULL_PROXY;
}

/* Wake one body and every body that fell asleep with it. */
static void
wake_slot (LrgDynamicsWorld *self,
           guint             slot)
{
	DynBody *body;
	guint group;
	guint i;

	body = &self->bodies[slot];
	if (!body->sleeping)
	{
		body->quiet = 0;
		return;
	}
	group = body->sleep_group;
	for (i = 0; i < self->n_slots; i++)
	{
		DynBody *other;

		other = &self->bodies[i];
		if (!other->used || !other->sleeping)
			continue;
		if (other != body && (group == 0 || other->sleep_group != group))
			continue;
		other->sleeping = FALSE;
		other->quiet = 0;
		other->sleep_group = 0;
		sync_flags (self, other);
	}
}

static void
wake_body (LrgDynamicsWorld *self,
           DynBody          *body)
{
	wake_slot (self, slot_index (self, body));
}

/* Wake the bodies that share a manifold with @slot. */
static void
wake_neighbours (LrgDynamicsWorld *self,
                 guint             slot)
{
	guint i;

	for (i = 0; i < self->manifolds->len; i++)
	{
		LrgDynManifold *m;

		m = &g_array_index (self->manifolds, LrgDynManifold, i);
		if (m->a == slot && self->bodies[m->b].used)
			wake_slot (self, m->b);
		else if (m->b == slot && self->bodies[m->a].used)
			wake_slot (self, m->a);
	}
}

/* Forget every manifold and sensor pair that references @slot. */
static void
purge_slot (LrgDynamicsWorld *self,
            guint             slot,
            gboolean          queue_exits)
{
	guint i;

	guint64 last_key;

	last_key = G_MAXUINT64;
	for (i = 0; i < self->manifolds->len; i++)
	{
		LrgDynManifold *m;

		m = &g_array_index (self->manifolds, LrgDynManifold, i);
		if (m->a != slot && m->b != slot)
			continue;
		if (queue_exits && (m->flags & LRG_DYN_MANIFOLD_TOUCHING) && m->key != last_key)
		{
			DynEvent ev;

			memset (&ev, 0, sizeof (ev));
			ev.kind = DYN_EVENT_CONTACT_REMOVED;
			ev.a = body_id_of (self, (guint) (m->key >> 32));
			ev.b = body_id_of (self, (guint) (m->key & 0xffffffffu));
			g_array_append_val (self->events, ev);
			last_key = m->key;
		}
	}
	for (i = self->manifolds->len; i > 0; i--)
	{
		LrgDynManifold *m;

		m = &g_array_index (self->manifolds, LrgDynManifold, i - 1u);
		if (m->a == slot || m->b == slot)
			g_array_remove_index (self->manifolds, i - 1u);
	}
	g_array_set_size (self->touching, 0);
	/* the next body in this slot did not come as fast as this one */
	for (i = self->coming != NULL ? self->coming->len : 0; i > 0; i--)
	{
		const guint64 key = g_array_index (self->coming, Coming, i - 1u).key;

		if ((guint) (key >> 32) == slot || (guint) (key & 0xffffffffu) == slot)
			g_array_remove_index (self->coming, i - 1u);
	}
	for (i = self->sensor_pairs->len; i > 0; i--)
	{
		guint64 key;
		guint s;
		guint o;

		key = g_array_index (self->sensor_pairs, guint64, i - 1u);
		s = (guint) (key >> 32);
		o = (guint) (key & 0xffffffffu);
		if (s != slot && o != slot)
			continue;
		if (queue_exits)
		{
			DynEvent ev;

			memset (&ev, 0, sizeof (ev));
			ev.kind = DYN_EVENT_SENSOR_EXITED;
			ev.a = body_id_of (self, s);
			ev.b = body_id_of (self, o);
			g_array_append_val (self->events, ev);
		}
		g_array_remove_index (self->sensor_pairs, i - 1u);
	}
}

/* A new slot (reused or appended), zeroed except its generation. */
static guint
alloc_slot (LrgDynamicsWorld *self)
{
	guint slot;
	guint generation;

	if (self->free_slots->len > 0)
	{
		slot = g_array_index (self->free_slots, guint, self->free_slots->len - 1u);
		g_array_set_size (self->free_slots, self->free_slots->len - 1u);
		generation = self->bodies[slot].generation;
	}
	else
	{
		if (self->n_slots >= DYN_SLOT_MASK)
			return DYN_NO_SLOT;
		if (self->n_slots == self->capacity)
		{
			self->capacity = MAX (16u, self->capacity * 2u);
			self->bodies = g_renew (DynBody, self->bodies, self->capacity);
		}
		slot = self->n_slots++;
		generation = 0;
	}
	memset (&self->bodies[slot], 0, sizeof (DynBody));
	self->bodies[slot].generation = generation;
	/* The body's rank. A world that imported a contact state hands ranks
	 * out the way the exporting world hands out slots (same LIFO free list,
	 * same counter), so a body made on both sides after the import gets
	 * the same rank although its slots differ. */
	if (G_UNLIKELY (self->ordered))
	{
		if (self->order_free->len > 0)
		{
			self->bodies[slot].order = g_array_index (self->order_free, guint, self->order_free->len - 1u);
			g_array_set_size (self->order_free, self->order_free->len - 1u);
		}
		else
		{
			self->bodies[slot].order = self->order_next;
			if (self->order_next < DYN_SLOT_MASK)
				self->order_next++;
		}
	}
	return slot;
}

/* Returns a rank to the free list when its slot goes back to its own
 * (the two lists move in step, as one list does in the exporting world). */
static void
release_order (LrgDynamicsWorld *self,
               const DynBody    *body)
{
	guint order;

	if (G_LIKELY (!self->ordered))
		return;
	order = body->order;
	g_array_append_val (self->order_free, order);
}

/* Rank comparison of two slots: by rank, and by slot where two bodies
 * hold the same rank (possible only in a world that holds bodies the
 * exporting world did not). In a world that never imported, the slot. */
static gint
compare_rank (const LrgDynamicsWorld *self,
              guint                   i,
              guint                   j)
{
	if (G_UNLIKELY (self->ordered))
	{
		guint oi;
		guint oj;

		oi = self->bodies[i].order;
		oj = self->bodies[j].order;
		if (oi != oj)
			return (oi < oj) ? -1 : 1;
	}
	return (i < j) ? -1 : ((i > j) ? 1 : 0);
}

/* Rank comparison of two slot pairs, each taken lower rank first: the
 * order the exporting world's (min slot, max slot) keys sort in. */
static gint
compare_rank_pairs (const LrgDynamicsWorld *self,
                    guint                   a1,
                    guint                   b1,
                    guint                   a2,
                    guint                   b2)
{
	guint t;
	gint c;

	if (compare_rank (self, a1, b1) > 0)
	{
		t = a1;
		a1 = b1;
		b1 = t;
	}
	if (compare_rank (self, a2, b2) > 0)
	{
		t = a2;
		a2 = b2;
		b2 = t;
	}
	c = compare_rank (self, a1, a2);
	return (c != 0) ? c : compare_rank (self, b1, b2);
}

/* Common defaults of a new body in @slot. */
static DynBody *
init_body (LrgDynamicsWorld    *self,
           guint                slot,
           LrgDynamicsBodyKind  kind,
           DynShape             skind,
           const gfloat        *orientation)
{
	DynBody *body;

	body = &self->bodies[slot];
	body->used = TRUE;
	body->alive = TRUE;
	body->newcomer = TRUE;
	body->allow_sleep = TRUE;
	body->kind = kind;
	body->skind = skind;
	body->shape_rot[3] = 1.0f;
	body->sb.orientation[3] = 1.0f;
	if (orientation != NULL)
		copy4 (body->sb.orientation, orientation);
	body->sb.id = body_id_of (self, slot);
	body->mask = LRG_PHYSICS_LAYERS_ALL;
	body->gravity_factor = 1.0f;
	body->proxy = LRG_BROADPHASE_NULL_PROXY;
	self->n_bodies++;
	return body;
}

static void
finish_body (LrgDynamicsWorld *self,
             DynBody          *body)
{
	gfloat origin[3];

	refresh_mass (body);
	body_origin (body, origin);
	copy3 (body->prev_origin, origin);
	copy4 (body->prev_orientation, body->sb.orientation);
	if (body->is_plane)
	{
		guint slot;

		slot = slot_index (self, body);
		g_array_append_val (self->planes, slot);
	}
	else if (body->shape != NULL)
	{
		sync_proxy (self, body, 0.0f);
	}
}

static void
release_body (LrgDynamicsWorld *self,
              DynBody          *body)
{
	g_clear_object (&body->shape);
	if (body->debug_mesh != NULL)
		g_array_unref (body->debug_mesh);
	body->debug_mesh = NULL;
	g_clear_pointer (&body->riders, g_array_unref);
	drop_proxy (self, body);
}

/* ==========================================================================
 * 0.8 primitive narrowphase (sphere, caller-axis capsule, plane).
 * Normals are produced as "pushes A out" (B -> A) like the 0.8 world and
 * flipped into the A -> B manifold convention by emit_point().
 * ========================================================================== */

static void
sphyl_segment (const DynBody *body,
               gfloat        *end0,
               gfloat        *end1)
{
	gfloat axis[3];

	lrg_dyn_quat_rotate (body->sb.orientation, body->axis, axis);
	end0[0] = body->sb.position[0] - axis[0] * body->half_length;
	end0[1] = body->sb.position[1] - axis[1] * body->half_length;
	end0[2] = body->sb.position[2] - axis[2] * body->half_length;
	end1[0] = body->sb.position[0] + axis[0] * body->half_length;
	end1[1] = body->sb.position[1] + axis[1] * body->half_length;
	end1[2] = body->sb.position[2] + axis[2] * body->half_length;
}

static void
closest_on_segment (const gfloat *end0,
                    const gfloat *end1,
                    const gfloat *point,
                    gfloat       *closest)
{
	gfloat edge[3];
	gfloat offset[3];
	gfloat length2;
	gfloat t;

	edge[0] = end1[0] - end0[0];
	edge[1] = end1[1] - end0[1];
	edge[2] = end1[2] - end0[2];
	offset[0] = point[0] - end0[0];
	offset[1] = point[1] - end0[1];
	offset[2] = point[2] - end0[2];
	length2 = dot3 (edge, edge);
	if (length2 <= 1.0e-12f)
	{
		copy3 (closest, end0);
		return;
	}
	t = clampf (dot3 (offset, edge) / length2, 0.0f, 1.0f);
	closest[0] = end0[0] + edge[0] * t;
	closest[1] = end0[1] + edge[1] * t;
	closest[2] = end0[2] + edge[2] * t;
}

/* Closest points on two segments (Ericson, Real-Time Collision Detection 5.1.9). */
static void
closest_segments (const gfloat *p0,
                  const gfloat *p1,
                  const gfloat *q0,
                  const gfloat *q1,
                  gfloat       *c0,
                  gfloat       *c1)
{
	gfloat d0[3];
	gfloat d1[3];
	gfloat r[3];
	gfloat a;
	gfloat e;
	gfloat f;
	gfloat c;
	gfloat b;
	gfloat denom;
	gfloat s;
	gfloat t;

	d0[0] = p1[0] - p0[0];
	d0[1] = p1[1] - p0[1];
	d0[2] = p1[2] - p0[2];
	d1[0] = q1[0] - q0[0];
	d1[1] = q1[1] - q0[1];
	d1[2] = q1[2] - q0[2];
	r[0] = p0[0] - q0[0];
	r[1] = p0[1] - q0[1];
	r[2] = p0[2] - q0[2];
	a = dot3 (d0, d0);
	e = dot3 (d1, d1);
	f = dot3 (d1, r);
	b = dot3 (d0, d1);
	c = dot3 (d0, r);
	s = 0.0f;
	t = 0.0f;
	if (a <= 1.0e-12f && e <= 1.0e-12f)
	{
		copy3 (c0, p0);
		copy3 (c1, q0);
		return;
	}
	if (a <= 1.0e-12f)
	{
		s = 0.0f;
		t = (e > 1.0e-12f) ? clampf (f / e, 0.0f, 1.0f) : 0.0f;
	}
	else if (e <= 1.0e-12f)
	{
		t = 0.0f;
		s = clampf (-c / a, 0.0f, 1.0f);
	}
	else
	{
		denom = a * e - b * b;
		if (denom > 1.0e-12f)
			s = clampf ((b * f - c * e) / denom, 0.0f, 1.0f);
		else
			s = 0.0f;
		t = (b * s + f) / e;
		if (t < 0.0f)
		{
			t = 0.0f;
			s = clampf (-c / a, 0.0f, 1.0f);
		}
		else if (t > 1.0f)
		{
			t = 1.0f;
			s = clampf ((b - c) / a, 0.0f, 1.0f);
		}
	}
	c0[0] = p0[0] + d0[0] * s;
	c0[1] = p0[1] + d0[1] * s;
	c0[2] = p0[2] + d0[2] * s;
	c1[0] = q0[0] + d1[0] * t;
	c1[1] = q0[1] + d1[1] * t;
	c1[2] = q0[2] + d1[2] * t;
}

/* Asks the pair function. FALSE: it leaves the pair as it is without one. */
static gboolean
ask_pair (LrgDynamicsWorld *self,
          guint             a,
          guint             b,
          const gfloat     *normal,
          gfloat            closing,
          gfloat            sliding,
          gfloat            load,
          gfloat            area,
          LrgDynamicsPair  *pair)
{
	memset (pair, 0, sizeof (*pair));
	pair->body_a = body_id_of (self, a);
	pair->body_b = body_id_of (self, b);
	copy3 (pair->normal, normal);
	pair->closing_speed = closing;
	pair->sliding_speed = sliding;
	pair->load = load;
	pair->area = area;
	if (!self->pair_func (self, pair, self->pair_data))
		return FALSE;
	pair->friction = finite1 (pair->friction) ? MAX (pair->friction, 0.0f) : 0.0f;
	pair->friction_at_rest = finite1 (pair->friction_at_rest) ? MAX (pair->friction_at_rest, pair->friction) : pair->friction;
	pair->restitution = finite1 (pair->restitution) ? CLAMP (pair->restitution, 0.0f, 1.0f) : 0.0f;
	pair->rolling = finite1 (pair->rolling) ? MAX (pair->rolling, 0.0f) : 0.0f;
	pair->sink = finite1 (pair->sink) ? CLAMP (pair->sink, 0.0f, SINK_MOST) : 0.0f;
	return TRUE;
}

/* The friction and bounce of two bodies from their own numbers. */
static void
mix_materials (LrgDynamicsWorld *self,
               LrgDynManifold   *m)
{
	const DynBody *ba = &self->bodies[m->a];
	const DynBody *bb = &self->bodies[m->b];
	const gfloat fa = ba->material_set ? ba->friction : self->friction;
	const gfloat fb = bb->material_set ? bb->friction : self->friction;
	const gfloat ea = ba->material_set ? ba->restitution : self->restitution;
	const gfloat eb = bb->material_set ? bb->restitution : self->restitution;

	m->friction = sqrtf (fa * fb);
	m->restitution = MAX (ea, eb);
}

/* What is left of a motion when all of it is gone: numbers so small that processors need
 * a hundred times as long for each of them.  A heap at rest cost twice its time. */
#define STILL (1.0e-15f)

static void
quiet3 (gfloat *v)
{
	guint k;

	for (k = 0; k < 3u; k++)
		if (fabsf (v[k]) < STILL)
			v[k] = 0.0f;
}

static void
quiet_down (LrgDynamicsWorld *self)
{
	guint i;
	guint q;

	for (i = 0; i < self->manifolds->len; i++)
	{
		LrgDynManifold *m = &g_array_index (self->manifolds, LrgDynManifold, i);

		/* contacts the pair function left alone stay as they are without it, to the bit */
		if (self->bearing == 0 && (m->flags & LRG_DYN_MANIFOLD_PAIR) == 0u)
			continue;
		for (q = 0; q < 2u; q++)
		{
			DynBody *body = &self->bodies[q == 0 ? m->a : m->b];

			if (!body_dynamic (body) || body->sleeping)
				continue;
			quiet3 (body->sb.linear_velocity);
			quiet3 (body->sb.angular_velocity);
		}
		for (q = 0; q < m->n_points; q++)
			if (m->points[q].normal_impulse < STILL)
				m->points[q].normal_impulse = 0.0f;
		for (q = 0; q < 2u; q++)
			if (fabsf (m->tangent_impulse[q]) < STILL)
				m->tangent_impulse[q] = 0.0f;
		if (fabsf (m->twist_impulse) < STILL)
			m->twist_impulse = 0.0f;
	}
}

/* m2 between the points of a contact: twice two triangles over the longest line */
static gfloat
patch_area (const LrgDynManifold *m)
{
	gfloat longest = 0.0f;
	gfloat low = 0.0f;
	gfloat high = 0.0f;
	gfloat along[3] = { 0.0f, 0.0f, 0.0f };
	gfloat side[3];
	guint  from = 0;
	guint  i;
	guint  j;
	guint  k;

	if (m->n_points < 3)
		return 0.0f;
	for (i = 0; i < m->n_points; i++)
		for (j = i + 1u; j < m->n_points; j++)
		{
			gfloat d[3];

			for (k = 0; k < 3u; k++)
				d[k] = m->points[j].world_b[k] - m->points[i].world_b[k];
			if (dot3 (d, d) <= longest)
				continue;
			longest = dot3 (d, d);
			copy3 (along, d);
			from = i;
		}
	cross3 (m->normal, along, side);
	for (i = 0; i < m->n_points; i++)
	{
		gfloat d[3];

		for (k = 0; k < 3u; k++)
			d[k] = m->points[i].world_b[k] - m->points[from].world_b[k];
		low = MIN (low, dot3 (d, side));
		high = MAX (high, dot3 (d, side));
	}
	/* side is as long as the line, so this is its length by the width */
	return 0.5f * (high - low);
}

/* Leaves nothing in @m of what a pair function had it remember. */
static void
forget_pair (LrgDynManifold *m)
{
	guint i;

	m->flags &= ~(LRG_DYN_MANIFOLD_SLIDING | LRG_DYN_MANIFOLD_PAIR);
	m->rolling = 0.0f;
	m->sink = 0.0f;
	m->carried = 0.0f;
	for (i = 0; i < m->n_points; i++)
		m->points[i].bounce = m->points[i].due = m->points[i].usual = 0.0f;
}

/* What the pair function says of a manifold for this substep. */
static void
apply_pair (LrgDynamicsWorld *self,
            LrgDynManifold   *m,
            gfloat            dt)
{
	LrgDynamicsPair pair;
	gfloat          closing = 0.0f;
	gfloat          sliding = 0.0f;
	gfloat          toward[LRG_DYN_MAX_POINTS];
	gfloat          usual[LRG_DYN_MAX_POINTS];
	gfloat          carried;
	gboolean        pressed[LRG_DYN_MAX_POINTS];
	const gboolean  known = (m->flags & LRG_DYN_MANIFOLD_PAIR) != 0u;
	gfloat          pull = 0.0f;
	gfloat          threshold;
	gfloat          was = 0.0f;
	gfloat          begins = 0.0f;
	gfloat          least;
	guint           i;
	guint           k;

	least = 0.5f * dt * sqrtf (dot3 (self->gravity, self->gravity)) / MAX (MAX (m->body_a->inv_mass, m->body_b->inv_mass), 1.0e-9f);
	for (i = 0; i < m->n_points; i++)
	{
		gfloat va[3];
		gfloat vb[3];
		gfloat vn = 0.0f;
		gfloat vt = 0.0f;

		lrg_solver_body_get_point_velocity (m->body_a, m->points[i].world_a, va);
		lrg_solver_body_get_point_velocity (m->body_b, m->points[i].world_b, vb);
		for (k = 0; k < 3u; k++)
			vn += (vb[k] - va[k]) * m->normal[k];
		for (k = 0; k < 3u; k++)
		{
			const gfloat d = vb[k] - va[k] - vn * m->normal[k];

			vt += d * d;
		}
		toward[i] = -vn;
		/* A blow is over after one substep.  To begin the next one with its impulse
		 * would strike once more, here and all through the heap above it, and things
		 * would fly apart with energy nobody gave them.  What presses may double from
		 * one substep to the next, from half the weight of the lighter one on.  Where the
		 * pair function had no say until now all of it is a load: nothing else is known,
		 * and nothing else is in a saved state. */
		pressed[i] = m->points[i].normal_impulse > 0.0f;
		was += m->points[i].normal_impulse;
		usual[i] = known ? MIN (m->points[i].normal_impulse, 2.0f * m->points[i].usual + least) : m->points[i].normal_impulse;
		begins += usual[i];
		closing = MAX (closing, -vn);
		sliding = MAX (sliding, sqrtf (vt));
	}
	/* what gives way takes the load off for a moment, which then comes back twice */
	carried = m->carried + (m->sink > 0.0f ? 0.2f : 1.0f) * (begins / dt - m->carried);
	if (!ask_pair (self, m->a, m->b, m->normal, closing, sliding, carried, patch_area (m), &pair))
	{
		/* as without a pair function: the impulses it begins with are not touched */
		mix_materials (self, m);
		forget_pair (m);
		return;
	}
	for (i = 0; i < m->n_points; i++)
	{
		m->points[i].bounce = 0.0f;
		m->points[i].usual = usual[i];
		m->points[i].normal_impulse = usual[i];
	}
	m->carried = carried;
	m->friction = (m->flags & LRG_DYN_MANIFOLD_SLIDING) != 0u ? pair.friction : pair.friction_at_rest;
	m->flags |= LRG_DYN_MANIFOLD_PAIR;
	m->restitution = 0.0f;
	m->rolling = pair.rolling;
	if (pair.sink > 0.0f || m->sink > 0.0f)
	{
		/* it gives way as fast as what lies on it falls, and comes back as fast */
		const gfloat g = sqrtf (dot3 (self->gravity, self->gravity));
		const gfloat time = g > 0.0f ? sqrtf (MAX (pair.sink, m->sink) / g) : 0.0f;

		m->sink += (pair.sink - m->sink) * dt / (dt + time);
		/* nobody falls asleep on his way down or up */
		if (fabsf (pair.sink - m->sink) > 1.0e-4f)
			self->bodies[m->a].quiet = self->bodies[m->b].quiet = 0;
	}
	memset (m->roll_impulse, 0, sizeof (m->roll_impulse));

	/* Each point comes back by the speed it came with and by no other: a box that
	 * comes down on one edge would be thrown up at the other one, too.
	 *
	 * The speed here has the fall of a whole substep in it, and the point is still
	 * above the surface: what it may keep so that it comes up as high as from there at
	 * the speed of touching.  Steps that change the speed first and then the place are
	 * half a step's fall off the parabola, down and up. */
	/* one who counted as heavy a moment ago and no longer does would be shot away by what
	 * he bore then: nobody begins with more than sixteen times the weight he has now.  But
	 * for a foot of somebody who lives: it weighs a kilogram and bears the rest of him by
	 * its joints, and would begin each step with half of that and sink into the ground */
	if (self->bearing > 0 && begins > 32.0f * least && !self->bodies[m->a].careful && !self->bodies[m->b].careful)
	{
		const gfloat part = 32.0f * least / begins;

		for (i = 0; i < m->n_points; i++)
			m->points[i].normal_impulse = m->points[i].usual *= part;
		begins *= part;
	}
	if (begins < was)
	{
		m->tangent_impulse[0] *= begins / was;
		m->tangent_impulse[1] *= begins / was;
		m->twist_impulse *= begins / was;
	}
	threshold = lrg_dyn_contact_solver_settings (self->solver)->restitution_threshold;
	{
		const DynBody *ba = &self->bodies[m->a];
		const DynBody *bb = &self->bodies[m->b];

		for (k = 0; k < 3u; k++)
			pull += self->gravity[k] * m->normal[k] *
			        ((ba->sb.inv_mass > 0.0f ? ba->gravity_factor : 0.0f) - (bb->sb.inv_mass > 0.0f ? bb->gravity_factor : 0.0f));
	}
	for (i = 0; i < m->n_points; i++)
	{
		LrgDynContactPoint *p = &m->points[i];
		const gfloat        gap = MAX (m->sink - m->apart - p->depth, 0.0f);
		gfloat              up;

		if (p->due > 0.0f)
		{
			/* it was let down onto the surface in the last substep */
			up = p->due * p->due - pull * (2.0f * gap + p->due * dt);
			p->bounce = sqrtf (MAX (up, 0.0f));
			p->due = 0.0f;
			continue;
		}
		/* what has pressed already does not strike: in a heap that has not settled yet
		 * things may still come together fast */
		if (pressed[i] || !(pair.restitution > 0.0f) || !(toward[i] > threshold) || (gap > 0.0f && !(toward[i] * dt > gap)))
			continue;
		up = MAX (toward[i] - pull * dt, 0.0f);
		p->due = pair.restitution * sqrtf (MAX (up * up + pull * (up * dt + 2.0f * gap), 0.0f));
		up = p->due * p->due - pull * (2.0f * gap + p->due * dt);
		if (up > 0.0f)
		{
			p->bounce = MIN (sqrtf (up), toward[i]);
			p->due = 0.0f;
		}
		/* else so little that it would not come back up to where it is: down first */
	}
}

/* m of cloth between the two of @key */
static gfloat
find_between (const LrgDynamicsWorld *self,
              guint64                 key)
{
	guint i;

	for (i = 0; self->between != NULL && i < self->between->len; i++)
		if (g_array_index (self->between, Between, i).key == key)
			return g_array_index (self->between, Between, i).distance;
	return 0.0f;
}

/* Start a manifold between slots a (A) and b (B). */
static void
manifold_begin (LrgDynamicsWorld *self,
                LrgDynManifold   *m,
                guint             a,
                guint             b,
                gint              kind)
{
	DynBody *ba;
	DynBody *bb;

	memset (m, 0, sizeof (*m));
	ba = &self->bodies[a];
	bb = &self->bodies[b];
	m->key = pair_key (a, b);
	m->a = a;
	m->b = b;
	m->body_a = &ba->sb;
	m->body_b = &bb->sb;
	m->kind = kind;
	m->sub_shape_a = LRG_PHYSICS_NO_SUB_SHAPE;
	m->sub_shape_b = LRG_PHYSICS_NO_SUB_SHAPE;
	m->apart = find_between (self, m->key);
	mix_materials (self, m);
}

/* Add one point: wa on A, wb on B (world), legacy normal pushes A out. */
static void
emit_point (LrgDynManifold *m,
            const gfloat   *push_a_out,
            const gfloat   *wa,
            const gfloat   *wb,
            gfloat          depth,
            guint32         feature)
{
	LrgDynContactPoint *p;
	gfloat rel[3];

	if (m->n_points >= LRG_DYN_MAX_POINTS)
		return;
	m->normal[0] = -push_a_out[0];
	m->normal[1] = -push_a_out[1];
	m->normal[2] = -push_a_out[2];
	p = &m->points[m->n_points++];
	copy3 (p->world_a, wa);
	copy3 (p->world_b, wb);
	p->depth = depth;
	p->feature = feature;
	rel[0] = wa[0] - m->body_a->position[0];
	rel[1] = wa[1] - m->body_a->position[1];
	rel[2] = wa[2] - m->body_a->position[2];
	lrg_dyn_quat_inv_rotate (m->body_a->orientation, rel, p->local_a);
	rel[0] = wb[0] - m->body_b->position[0];
	rel[1] = wb[1] - m->body_b->position[1];
	rel[2] = wb[2] - m->body_b->position[2];
	lrg_dyn_quat_inv_rotate (m->body_b->orientation, rel, p->local_b);
	/* Touching includes exact contact (depth 0): a body resting exactly on
	 * a surface reports the contact, as the 0.8 world did. */
	if (depth + m->apart >= 0.0f)
		m->flags |= LRG_DYN_MANIFOLD_TOUCHING;
}

static gboolean
prim_sphere_sphere (LrgDynamicsWorld *self,
                    guint             ia,
                    guint             ib,
                    gfloat            spec,
                    LrgDynManifold   *m)
{
	DynBody *a;
	DynBody *b;
	gfloat delta[3];
	gfloat n[3];
	gfloat wa[3];
	gfloat wb[3];
	gfloat dist;
	gfloat reach;

	a = &self->bodies[ia];
	b = &self->bodies[ib];
	delta[0] = a->sb.position[0] - b->sb.position[0];
	delta[1] = a->sb.position[1] - b->sb.position[1];
	delta[2] = a->sb.position[2] - b->sb.position[2];
	dist = len3 (delta);
	reach = a->radius + b->radius;
	if (dist >= reach + spec)
		return FALSE;
	unit_or_fallback (delta, n);
	manifold_begin (self, m, ia, ib, LRG_DYNAMICS_CONTACT_SPHERE_SPHERE);
	wa[0] = a->sb.position[0] - n[0] * a->radius;
	wa[1] = a->sb.position[1] - n[1] * a->radius;
	wa[2] = a->sb.position[2] - n[2] * a->radius;
	wb[0] = b->sb.position[0] + n[0] * b->radius;
	wb[1] = b->sb.position[1] + n[1] * b->radius;
	wb[2] = b->sb.position[2] + n[2] * b->radius;
	emit_point (m, n, wa, wb, reach - dist, 1u);
	return TRUE;
}

static gboolean
prim_sphere_plane (LrgDynamicsWorld *self,
                   guint             is,
                   guint             ip,
                   gfloat            spec,
                   LrgDynManifold   *m)
{
	DynBody *s;
	DynBody *p;
	gfloat sd;
	gfloat wa[3];
	gfloat wb[3];

	s = &self->bodies[is];
	p = &self->bodies[ip];
	sd = dot3 (p->plane_normal, s->sb.position) - p->plane_offset;
	if (sd >= s->radius + spec)
		return FALSE;
	manifold_begin (self, m, is, ip, LRG_DYNAMICS_CONTACT_SPHERE_PLANE);
	wa[0] = s->sb.position[0] - p->plane_normal[0] * s->radius;
	wa[1] = s->sb.position[1] - p->plane_normal[1] * s->radius;
	wa[2] = s->sb.position[2] - p->plane_normal[2] * s->radius;
	wb[0] = s->sb.position[0] - p->plane_normal[0] * sd;
	wb[1] = s->sb.position[1] - p->plane_normal[1] * sd;
	wb[2] = s->sb.position[2] - p->plane_normal[2] * sd;
	emit_point (m, p->plane_normal, wa, wb, s->radius - sd, 1u);
	return TRUE;
}

/* A is the sphere, B the capsule. */
static gboolean
prim_sphyl_sphere (LrgDynamicsWorld *self,
                   guint             is,
                   guint             ic,
                   gfloat            spec,
                   LrgDynManifold   *m)
{
	DynBody *ball;
	DynBody *cap;
	gfloat e0[3];
	gfloat e1[3];
	gfloat closest[3];
	gfloat delta[3];
	gfloat n[3];
	gfloat wa[3];
	gfloat wb[3];
	gfloat dist;
	gfloat reach;

	ball = &self->bodies[is];
	cap = &self->bodies[ic];
	sphyl_segment (cap, e0, e1);
	closest_on_segment (e0, e1, ball->sb.position, closest);
	delta[0] = ball->sb.position[0] - closest[0];
	delta[1] = ball->sb.position[1] - closest[1];
	delta[2] = ball->sb.position[2] - closest[2];
	dist = len3 (delta);
	reach = ball->radius + cap->radius;
	if (dist >= reach + spec)
		return FALSE;
	unit_or_fallback (delta, n);
	manifold_begin (self, m, is, ic, LRG_DYNAMICS_CONTACT_SPHYL_SPHERE);
	wa[0] = ball->sb.position[0] - n[0] * ball->radius;
	wa[1] = ball->sb.position[1] - n[1] * ball->radius;
	wa[2] = ball->sb.position[2] - n[2] * ball->radius;
	wb[0] = closest[0] + n[0] * cap->radius;
	wb[1] = closest[1] + n[1] * cap->radius;
	wb[2] = closest[2] + n[2] * cap->radius;
	emit_point (m, n, wa, wb, reach - dist, 1u);
	return TRUE;
}

/* Both capsule ends against the plane (two points when lying flat). */
static gboolean
prim_sphyl_plane (LrgDynamicsWorld *self,
                  guint             ic,
                  guint             ip,
                  gfloat            spec,
                  LrgDynManifold   *m)
{
	DynBody *cap;
	DynBody *p;
	gfloat ends[2][3];
	guint k;
	gboolean any;

	cap = &self->bodies[ic];
	p = &self->bodies[ip];
	sphyl_segment (cap, ends[0], ends[1]);
	any = FALSE;
	for (k = 0; k < 2u; k++)
	{
		gfloat sd;
		gfloat wa[3];
		gfloat wb[3];

		/* A zero-length segment has one end. */
		if (k == 1u && cap->half_length <= 0.0f)
			break;
		sd = dot3 (p->plane_normal, ends[k]) - p->plane_offset;
		if (sd >= cap->radius + spec)
			continue;
		if (!any)
			manifold_begin (self, m, ic, ip, LRG_DYNAMICS_CONTACT_SPHYL_PLANE);
		any = TRUE;
		wa[0] = ends[k][0] - p->plane_normal[0] * cap->radius;
		wa[1] = ends[k][1] - p->plane_normal[1] * cap->radius;
		wa[2] = ends[k][2] - p->plane_normal[2] * cap->radius;
		wb[0] = ends[k][0] - p->plane_normal[0] * sd;
		wb[1] = ends[k][1] - p->plane_normal[1] * sd;
		wb[2] = ends[k][2] - p->plane_normal[2] * sd;
		emit_point (m, p->plane_normal, wa, wb, cap->radius - sd, k + 1u);
	}
	return any;
}

static gboolean
prim_sphyl_sphyl (LrgDynamicsWorld *self,
                  guint             ia,
                  guint             ib,
                  gfloat            spec,
                  LrgDynManifold   *m)
{
	DynBody *a;
	DynBody *b;
	gfloat a0[3];
	gfloat a1[3];
	gfloat b0[3];
	gfloat b1[3];
	gfloat ca[3];
	gfloat cb[3];
	gfloat delta[3];
	gfloat n[3];
	gfloat wa[3];
	gfloat wb[3];
	gfloat dist;
	gfloat reach;

	a = &self->bodies[ia];
	b = &self->bodies[ib];
	sphyl_segment (a, a0, a1);
	sphyl_segment (b, b0, b1);
	closest_segments (a0, a1, b0, b1, ca, cb);
	delta[0] = ca[0] - cb[0];
	delta[1] = ca[1] - cb[1];
	delta[2] = ca[2] - cb[2];
	dist = len3 (delta);
	reach = a->radius + b->radius;
	if (dist >= reach + spec)
		return FALSE;
	unit_or_fallback (delta, n);
	manifold_begin (self, m, ia, ib, LRG_DYNAMICS_CONTACT_SPHYL_SPHYL);
	wa[0] = ca[0] - n[0] * a->radius;
	wa[1] = ca[1] - n[1] * a->radius;
	wa[2] = ca[2] - n[2] * a->radius;
	wb[0] = cb[0] + n[0] * b->radius;
	wb[1] = cb[1] + n[1] * b->radius;
	wb[2] = cb[2] + n[2] * b->radius;
	emit_point (m, n, wa, wb, reach - dist, 1u);
	return TRUE;
}

/* The analytic routine for a primitive pair, if both are primitives.
 * Returns TRUE when the pair was handled (with or without a manifold);
 * *made says whether a manifold was produced. */
static gboolean
collide_primitives (LrgDynamicsWorld *self,
                    guint             i,
                    guint             j,
                    gfloat            spec,
                    LrgDynManifold   *m,
                    gboolean         *made)
{
	DynShape si;
	DynShape sj;

	si = self->bodies[i].skind;
	sj = self->bodies[j].skind;
	*made = FALSE;
	if (si == DYN_SHAPE_SPHERE && sj == DYN_SHAPE_SPHERE)
		*made = prim_sphere_sphere (self, i, j, spec, m);
	else if (si == DYN_SHAPE_SPHERE && sj == DYN_SHAPE_SPHYL)
		*made = prim_sphyl_sphere (self, i, j, spec, m);
	else if (si == DYN_SHAPE_SPHYL && sj == DYN_SHAPE_SPHERE)
		*made = prim_sphyl_sphere (self, j, i, spec, m);
	else if (si == DYN_SHAPE_SPHYL && sj == DYN_SHAPE_SPHYL)
		*made = prim_sphyl_sphyl (self, i, j, spec, m);
	else if (si == DYN_SHAPE_SPHERE && sj == DYN_SHAPE_PLANE)
		*made = prim_sphere_plane (self, i, j, spec, m);
	else if (si == DYN_SHAPE_PLANE && sj == DYN_SHAPE_SPHERE)
		*made = prim_sphere_plane (self, j, i, spec, m);
	else if (si == DYN_SHAPE_SPHYL && sj == DYN_SHAPE_PLANE)
		*made = prim_sphyl_plane (self, i, j, spec, m);
	else if (si == DYN_SHAPE_PLANE && sj == DYN_SHAPE_SPHYL)
		*made = prim_sphyl_plane (self, j, i, spec, m);
	else
		return FALSE;
	return TRUE;
}

/* ==========================================================================
 * Pair filtering and narrowphase
 * ========================================================================== */

static gboolean
no_collide_pair (LrgDynamicsWorld *self,
                 guint             i,
                 guint             j)
{
	guint64 key;

	if (g_hash_table_size (self->no_collide) == 0)
		return FALSE;
	key = pair_key (body_id_of (self, i), body_id_of (self, j));
	return g_hash_table_contains (self->no_collide, &key);
}

static gboolean
layers_allow (LrgDynamicsWorld *self,
              const DynBody    *a,
              const DynBody    *b)
{
	return lrg_physics_layers_should_collide (self->layers, a->layer, a->mask, b->layer, b->mask);
}

/* Static or immovable for the purpose of pairing. */
static gboolean
body_fixed (const DynBody *body)
{
	return body->kind == LRG_DYNAMICS_BODY_STATIC || body->frozen;
}

/* Whether the pair is narrowphased now. Pairs that fail only because
 * neither side is active keep their last manifold (see carry_ok()). */
static gboolean
pair_wanted (LrgDynamicsWorld *self,
             guint             i,
             guint             j)
{
	DynBody *a;
	DynBody *b;

	a = &self->bodies[i];
	b = &self->bodies[j];
	if (!a->used || !b->used || !a->alive || !b->alive)
		return FALSE;
	if (a->shape == NULL || b->shape == NULL)
		return FALSE;
	if (a->sensor && b->sensor)
		return FALSE;
	if (a->is_plane && b->is_plane)
		return FALSE;
	if (!body_active (a) && !body_active (b))
		return FALSE;
	if (a->sensor || b->sensor)
	{
		DynBody *s;
		DynBody *o;

		s = a->sensor ? a : b;
		o = a->sensor ? b : a;
		/* Static/kinematic sensors watch moving bodies; a dynamic sensor
		 * also sees static geometry. */
		if (body_fixed (o) && s->kind != LRG_DYNAMICS_BODY_DYNAMIC)
			return FALSE;
	}
	else if (!body_dynamic (a) && !body_dynamic (b))
	{
		return FALSE;
	}
	if (!layers_allow (self, a, b))
		return FALSE;
	if (no_collide_pair (self, i, j))
		return FALSE;
	return TRUE;
}

/* An old manifold or sensor pair survives a substep in which its pair was
 * not narrowphased when both bodies still exist and neither moves. */
static gboolean
carry_ok (LrgDynamicsWorld *self,
          guint             i,
          guint             j)
{
	DynBody *a;
	DynBody *b;

	if (i >= self->n_slots || j >= self->n_slots)
		return FALSE;
	a = &self->bodies[i];
	b = &self->bodies[j];
	if (!a->used || !b->used || !a->alive || !b->alive)
		return FALSE;
	if (body_active (a) || body_active (b))
		return FALSE;
	return a->sleeping || b->sleeping;
}

/* First index of @key in a key-sorted manifold array, or len. */
static guint
manifold_lower_bound (GArray  *array,
                      guint64  key)
{
	guint lo;
	guint hi;

	lo = 0;
	hi = array->len;
	while (lo < hi)
	{
		guint mid;

		mid = lo + (hi - lo) / 2u;
		if (g_array_index (array, LrgDynManifold, mid).key < key)
			lo = mid + 1u;
		else
			hi = mid;
	}
	return lo;
}

/* Warm-start data from last substep's manifolds of the same pair. */
static void
match_old (LrgDynamicsWorld *self,
           LrgDynManifold   *m)
{
	guint k;
	guint matched;

	matched = 0;
	for (k = manifold_lower_bound (self->old_manifolds, m->key); k < self->old_manifolds->len; k++)
	{
		const LrgDynManifold *old;

		old = &g_array_index (self->old_manifolds, LrgDynManifold, k);
		if (old->key != m->key)
			break;
		if (old->a != m->a)
			continue;
		matched = lrg_dyn_manifold_match (m, old);
		if (matched > 0)
			break;
	}
	if (G_UNLIKELY (self->debug_match) && matched < m->n_points)
		g_printerr ("dynamics: pair %u-%u matched %u/%u points n=(%.4f %.4f %.4f)\n",
		            m->a, m->b, matched, m->n_points, m->normal[0], m->normal[1], m->normal[2]);
}

static gfloat
closing_speed (const LrgDynManifold *m)
{
	gfloat best;
	guint i;
	guint deepest;
	gfloat mid[3];
	gfloat va[3];
	gfloat vb[3];
	const LrgDynContactPoint *p;

	best = -G_MAXFLOAT;
	deepest = 0;
	for (i = 0; i < m->n_points; i++)
	{
		if (m->points[i].depth > best)
		{
			best = m->points[i].depth;
			deepest = i;
		}
	}
	p = &m->points[deepest];
	mid[0] = 0.5f * (p->world_a[0] + p->world_b[0]);
	mid[1] = 0.5f * (p->world_a[1] + p->world_b[1]);
	mid[2] = 0.5f * (p->world_a[2] + p->world_b[2]);
	lrg_solver_body_get_point_velocity (m->body_a, mid, va);
	lrg_solver_body_get_point_velocity (m->body_b, mid, vb);
	return -((vb[0] - va[0]) * m->normal[0] + (vb[1] - va[1]) * m->normal[1] +
	         (vb[2] - va[2]) * m->normal[2]);
}

/* Wake a sleeping dynamic body that an active body touches. */
static void
wake_on_contact (LrgDynamicsWorld *self,
                 guint             i,
                 guint             j)
{
	DynBody *a;
	DynBody *b;

	a = &self->bodies[i];
	b = &self->bodies[j];
	if (a->sleeping && body_active (b))
		wake_slot (self, i);
	else if (b->sleeping && body_active (a))
		wake_slot (self, j);
}

static void
push_manifold (LrgDynamicsWorld *self,
               LrgDynManifold   *m)
{
	m->closing_speed = closing_speed (m);
	match_old (self, m);
	g_array_append_val (self->manifolds, *m);
}

/* B's centre-of-mass pose in A's frame. */
static void
relative_pose (const LrgSolverBody *a,
               const LrgSolverBody *b,
               gfloat              *pos,
               gfloat              *rot)
{
	gfloat d[3];
	gfloat conj[4];

	d[0] = b->position[0] - a->position[0];
	d[1] = b->position[1] - a->position[1];
	d[2] = b->position[2] - a->position[2];
	lrg_dyn_quat_inv_rotate (a->orientation, d, pos);
	conj[0] = -a->orientation[0];
	conj[1] = -a->orientation[1];
	conj[2] = -a->orientation[2];
	conj[3] = a->orientation[3];
	lrg_dyn_quat_mul (conj, b->orientation, rot);
}

/* Remember the relative pose a generic manifold was built at. */
static void
cache_stamp (LrgDynManifold *m)
{
	m->cacheable = TRUE;
	relative_pose (m->body_a, m->body_b, m->cache_rel_pos, m->cache_rel_rot);
	lrg_dyn_quat_inv_rotate (m->body_a->orientation, m->normal, m->normal_local_a);
}

/* Jolt's body pair cache: when B moved less than 1 mm and turned less
 * than 2 degrees relative to A since the pair's manifolds were built,
 * reuse them with points and depths refreshed from the stored local
 * points. Returns TRUE when the pair was served from the cache. */
static gboolean
reuse_cached (LrgDynamicsWorld *self,
              guint             i,
              guint             j)
{
	guint64 key;
	guint first;
	guint k;
	gfloat pos[3];
	gfloat rot[4];
	LrgSolverBody *a;
	LrgSolverBody *b;

	key = pair_key (i, j);
	first = manifold_lower_bound (self->old_manifolds, key);
	if (first >= self->old_manifolds->len ||
	    g_array_index (self->old_manifolds, LrgDynManifold, first).key != key)
		return FALSE;
	a = &self->bodies[i].sb;
	b = &self->bodies[j].sb;
	relative_pose (a, b, pos, rot);
	for (k = first; k < self->old_manifolds->len; k++)
	{
		const LrgDynManifold *old;
		gfloat dp[3];
		gfloat dq;

		old = &g_array_index (self->old_manifolds, LrgDynManifold, k);
		if (old->key != key)
			break;
		if (!old->cacheable || old->a != i)
			return FALSE;
		dp[0] = pos[0] - old->cache_rel_pos[0];
		dp[1] = pos[1] - old->cache_rel_pos[1];
		dp[2] = pos[2] - old->cache_rel_pos[2];
		if (dot3 (dp, dp) > 1.0e-6f)
			return FALSE;
		dq = fabsf (rot[0] * old->cache_rel_rot[0] + rot[1] * old->cache_rel_rot[1] +
		            rot[2] * old->cache_rel_rot[2] + rot[3] * old->cache_rel_rot[3]);
		if (dq < 0.99985f) /* cos (1 degree): a 2 degree turn */
			return FALSE;
	}
	for (k = first; k < self->old_manifolds->len; k++)
	{
		LrgDynManifold m;
		guint q;

		m = g_array_index (self->old_manifolds, LrgDynManifold, k);
		if (m.key != key)
			break;
		m.body_a = a;
		m.body_b = b;
		m.flags &= ~(LRG_DYN_MANIFOLD_TOUCHING | LRG_DYN_MANIFOLD_ACTIVE);
		m.apart = find_between (self, key);
		lrg_dyn_quat_rotate (a->orientation, m.normal_local_a, m.normal);
		for (q = 0; q < m.n_points; q++)
		{
			LrgDynContactPoint *p;
			gfloat ra[3];
			gfloat rb[3];

			p = &m.points[q];
			lrg_dyn_quat_rotate (a->orientation, p->local_a, ra);
			lrg_dyn_quat_rotate (b->orientation, p->local_b, rb);
			p->world_a[0] = a->position[0] + ra[0];
			p->world_a[1] = a->position[1] + ra[1];
			p->world_a[2] = a->position[2] + ra[2];
			p->world_b[0] = b->position[0] + rb[0];
			p->world_b[1] = b->position[1] + rb[1];
			p->world_b[2] = b->position[2] + rb[2];
			p->depth = (p->world_a[0] - p->world_b[0]) * m.normal[0] +
			           (p->world_a[1] - p->world_b[1]) * m.normal[1] +
			           (p->world_a[2] - p->world_b[2]) * m.normal[2];
			if (p->depth + m.apart >= 0.0f)
				m.flags |= LRG_DYN_MANIFOLD_TOUCHING;
		}
		m.closing_speed = closing_speed (&m);
		g_array_append_val (self->manifolds, m);
	}
	wake_on_contact (self, i, j);
	return TRUE;
}

/* Narrowphase one pair (slots i < j) into manifolds or a sensor overlap. */
static void
narrow_pair (LrgDynamicsWorld *self,
             guint             i,
             guint             j,
             gfloat            spec)
{
	DynBody *a;
	DynBody *b;
	LrgDynManifold m;
	gboolean made;
	gfloat xa[16];
	gfloat xb[16];
	guint n;
	guint k;

	a = &self->bodies[i];
	b = &self->bodies[j];

	/* Sensors only record the overlap. */
	if (a->sensor || b->sensor)
	{
		shape_xf (a, xa);
		shape_xf (b, xb);
		if (lrg_collide_overlap (a->shape, xa, b->shape, xb))
		{
			guint64 key;

			key = a->sensor ? (((guint64) i << 32) | (guint64) j)
			                : (((guint64) j << 32) | (guint64) i);
			g_array_append_val (self->sensor_pairs, key);
		}
		return;
	}

	/* A is the body of lower rank. In a world that never imported a
	 * contact state that is the lower slot, as the caller passes them;
	 * after an import it is the body the exporting world calls A, so both
	 * collide the pair the same way round (collide (a, b) and collide (b, a)
	 * agree only up to rounding). */
	if (G_UNLIKELY (self->ordered) && compare_rank (self, i, j) > 0)
	{
		guint t;

		t = i;
		i = j;
		j = t;
		a = &self->bodies[i];
		b = &self->bodies[j];
	}

	if (collide_primitives (self, i, j, spec, &m, &made))
	{
		if (made)
		{
			push_manifold (self, &m);
			wake_on_contact (self, i, j);
		}
		return;
	}

	if (reuse_cached (self, i, j))
		return;
	shape_xf (a, xa);
	shape_xf (b, xb);
	g_array_set_size (self->scratch, 0);
	n = lrg_collide_shapes_all (a->shape, xa, b->shape, xb, spec, self->scratch);
	for (k = 0; k < n && k < self->scratch->len; k++)
	{
		const LrgContactManifold *cm;
		gfloat push[3];
		guint p;

		cm = &g_array_index (self->scratch, LrgContactManifold, k);
		if (cm->n_points == 0)
			continue;
		manifold_begin (self, &m, i, j, LRG_DYNAMICS_CONTACT_SHAPES);
		m.sub_shape_a = cm->sub_shape_a;
		m.sub_shape_b = cm->sub_shape_b;
		push[0] = -cm->normal[0];
		push[1] = -cm->normal[1];
		push[2] = -cm->normal[2];
		for (p = 0; p < cm->n_points && p < LRG_DYN_MAX_POINTS; p++)
			emit_point (&m, push, &cm->points_a[p * 3u], &cm->points_b[p * 3u],
			            cm->depths[p], cm->feature_ids[p] + 1u);
		cache_stamp (&m);
		push_manifold (self, &m);
	}
	if (n > 0)
		wake_on_contact (self, i, j);
}

/* World plane (unit normal, offset) of a plane body. */
static gboolean
plane_world (const DynBody *body,
             gfloat        *normal,
             gfloat        *offset)
{
	gfloat ln[3];
	gfloat loff;
	gfloat q[4];
	gfloat origin[3];

	if (body->skind == DYN_SHAPE_PLANE)
	{
		copy3 (normal, body->plane_normal);
		*offset = body->plane_offset;
		return TRUE;
	}
	if (body->shape == NULL || !lrg_physics_shape_get_plane (body->shape, ln, &loff))
		return FALSE;
	lrg_dyn_quat_mul (body->sb.orientation, body->shape_rot, q);
	lrg_dyn_quat_rotate (q, ln, normal);
	body_origin (body, origin);
	*offset = loff + dot3 (normal, origin);
	return TRUE;
}

typedef struct
{
	LrgDynamicsWorld *self;
} PairCtx;

static void
collect_pair (guint    proxy_a,
              guint    user_a,
              guint    proxy_b,
              guint    user_b,
              gpointer data)
{
	PairCtx *ctx;
	guint64 key;

	(void) proxy_a;
	(void) proxy_b;
	ctx = (PairCtx *) data;
	key = pair_key (user_a, user_b);
	g_array_append_val (ctx->self->pairs, key);
}

static void
find_pairs (LrgDynamicsWorld *self)
{
	PairCtx ctx;
	guint p;
	guint i;

	g_array_set_size (self->pairs, 0);
	ctx.self = self;
	lrg_broadphase_find_pairs (self->broadphase, collect_pair, &ctx);

	/* Planes stay out of the tree: pair them with every moving body whose
	 * bounds reach below the plane surface (plus the margin). */
	for (p = 0; p < self->planes->len; p++)
	{
		guint ps;
		DynBody *plane;

		ps = g_array_index (self->planes, guint, p);
		plane = &self->bodies[ps];
		for (i = 0; i < self->n_slots; i++)
		{
			DynBody *body;
			gfloat mn[3];
			gfloat mx[3];
			gfloat n[3];
			gfloat off;
			gfloat lowest;
			guint64 key;

			body = &self->bodies[i];
			if (!body->used || !body->alive || body->is_plane || body->shape == NULL)
				continue;
			if (!body_active (body))
				continue;
			if (!body_bounds (body, mn, mx))
				continue;
			if (!plane_world (plane, n, &off))
				continue;
			/* Support of the AABB along -n. */
			lowest = (n[0] >= 0.0f ? mn[0] : mx[0]) * n[0] +
			         (n[1] >= 0.0f ? mn[1] : mx[1]) * n[1] +
			         (n[2] >= 0.0f ? mn[2] : mx[2]) * n[2];
			if (lowest - off > lrg_dyn_contact_solver_settings (self->solver)->speculative_distance +
			    len3 (body->sb.linear_velocity) * self->fixed_dt)
				continue;
			key = pair_key (ps, i);
			g_array_append_val (self->pairs, key);
		}
	}
	g_array_sort (self->pairs, compare_u64);
}

/* Binary search in a sorted guint64 array. */
static gboolean
sorted_contains (GArray  *array,
                 guint64  key)
{
	guint lo;
	guint hi;

	lo = 0;
	hi = array->len;
	while (lo < hi)
	{
		guint mid;
		guint64 v;

		mid = lo + (hi - lo) / 2u;
		v = g_array_index (array, guint64, mid);
		if (v == key)
			return TRUE;
		if (v < key)
			lo = mid + 1u;
		else
			hi = mid;
	}
	return FALSE;
}

/* --- rank order (only in a world that imported a contact state) -----------
 * Everything below sorts by rank what the plain world has sorted by slot
 * for free: the pairs before they are narrowphased (a pair can wake a
 * sleeper, which decides whether a later pair is looked at), the new
 * manifolds back into key order (lookups are by slot key), and the order
 * the solver walks the manifolds in (Gauss-Seidel: order is result). */

static gint
compare_pairs_ranked (gconstpointer a,
                      gconstpointer b,
                      gpointer      data)
{
	const LrgDynamicsWorld *self;
	guint64 x;
	guint64 y;
	gint c;

	self = (const LrgDynamicsWorld *) data;
	x = *(const guint64 *) a;
	y = *(const guint64 *) b;
	c = compare_rank_pairs (self, (guint) (x >> 32), (guint) (x & 0xffffffffu),
	                        (guint) (y >> 32), (guint) (y & 0xffffffffu));
	if (c != 0)
		return c;
	return (x < y) ? -1 : ((x > y) ? 1 : 0);
}

static gint
compare_slots_ranked (gconstpointer a,
                      gconstpointer b,
                      gpointer      data)
{
	return compare_rank ((const LrgDynamicsWorld *) data, *(const guint *) a, *(const guint *) b);
}

/* manifold indices by (key, index): a stable sort by key */
static gint
compare_manifold_keys (gconstpointer a,
                       gconstpointer b,
                       gpointer      data)
{
	const GArray *manifolds;
	guint x;
	guint y;
	guint64 kx;
	guint64 ky;

	manifolds = (const GArray *) data;
	x = *(const guint *) a;
	y = *(const guint *) b;
	kx = g_array_index (manifolds, LrgDynManifold, x).key;
	ky = g_array_index (manifolds, LrgDynManifold, y).key;
	if (kx != ky)
		return (kx < ky) ? -1 : 1;
	return (x < y) ? -1 : ((x > y) ? 1 : 0);
}

/* manifold indices by (rank of its pair, index): the solve order */
static gint
compare_manifold_ranks (gconstpointer a,
                        gconstpointer b,
                        gpointer      data)
{
	const LrgDynamicsWorld *self;
	const LrgDynManifold *mx;
	const LrgDynManifold *my;
	guint x;
	guint y;
	gint c;

	self = (const LrgDynamicsWorld *) data;
	x = *(const guint *) a;
	y = *(const guint *) b;
	mx = &g_array_index (self->manifolds, LrgDynManifold, x);
	my = &g_array_index (self->manifolds, LrgDynManifold, y);
	c = compare_rank_pairs (self, mx->a, mx->b, my->a, my->b);
	if (c != 0)
		return c;
	return (x < y) ? -1 : ((x > y) ? 1 : 0);
}

/* Put a manifold array back into key order, keeping the manifolds of one
 * pair in the order they were made. */
static void
sort_manifolds_by_key (GArray **manifolds)
{
	GArray *index;
	GArray *sorted;
	guint i;

	if ((*manifolds)->len < 2)
		return;
	index = g_array_sized_new (FALSE, FALSE, sizeof (guint), (*manifolds)->len);
	for (i = 0; i < (*manifolds)->len; i++)
		g_array_append_val (index, i);
	g_array_sort_with_data (index, compare_manifold_keys, *manifolds);
	sorted = g_array_sized_new (FALSE, FALSE, sizeof (LrgDynManifold), (*manifolds)->len);
	for (i = 0; i < index->len; i++)
		g_array_append_val (sorted, g_array_index (*manifolds, LrgDynManifold, g_array_index (index, guint, i)));
	g_array_unref (index);
	g_array_unref (*manifolds);
	*manifolds = sorted;
}

/* The order the solver walks this substep's manifolds in. */
static void
build_solve_seq (LrgDynamicsWorld *self)
{
	guint i;

	g_array_set_size (self->solve_seq, 0);
	for (i = 0; i < self->manifolds->len; i++)
		g_array_append_val (self->solve_seq, i);
	g_array_sort_with_data (self->solve_seq, compare_manifold_ranks, self);
}

/* Build this substep's manifolds and sensor overlaps from the pairs. */
static void
narrowphase (LrgDynamicsWorld *self)
{
	GArray *tmp;
	GArray *done;
	GArray *carried;
	gfloat spec;
	guint k;

	spec = lrg_dyn_contact_solver_settings (self->solver)->speculative_distance;

	/* Last substep's manifolds become the warm-start source. */
	tmp = self->old_manifolds;
	self->old_manifolds = self->manifolds;
	self->manifolds = tmp;
	g_array_set_size (self->manifolds, 0);
	tmp = self->old_sensor_pairs;
	self->old_sensor_pairs = self->sensor_pairs;
	self->sensor_pairs = tmp;
	g_array_set_size (self->sensor_pairs, 0);

	done = g_array_new (FALSE, FALSE, sizeof (guint64));
	if (G_UNLIKELY (self->ordered))
		g_array_sort_with_data (self->pairs, compare_pairs_ranked, self);
	for (k = 0; k < self->pairs->len; k++)
	{
		guint64 key;
		guint i;
		guint j;

		key = g_array_index (self->pairs, guint64, k);
		if (k > 0 && key == g_array_index (self->pairs, guint64, k - 1u))
			continue;
		i = (guint) (key >> 32);
		j = (guint) (key & 0xffffffffu);
		if (!pair_wanted (self, i, j))
			continue;
		g_array_append_val (done, key);
		narrow_pair (self, i, j, spec);
	}
	if (G_UNLIKELY (self->ordered))
	{
		/* the pairs were walked by rank: back to key order for the lookups */
		g_array_sort (done, compare_u64);
		sort_manifolds_by_key (&self->manifolds);
	}

	/* Carry the manifolds of resting pairs that were not narrowphased
	 * (sleeping against static or sleeping), so contacts persist and
	 * no removed/added events fire while an island sleeps. */
	carried = g_array_new (FALSE, FALSE, sizeof (LrgDynManifold));
	for (k = 0; k < self->old_manifolds->len; k++)
	{
		LrgDynManifold *old;

		old = &g_array_index (self->old_manifolds, LrgDynManifold, k);
		if (sorted_contains (done, old->key))
			continue;
		if (!carry_ok (self, old->a, old->b))
			continue;
		old->body_a = &self->bodies[old->a].sb;
		old->body_b = &self->bodies[old->b].sb;
		old->flags &= ~LRG_DYN_MANIFOLD_ACTIVE;
		g_array_append_val (carried, *old);
	}
	if (carried->len > 0)
	{
		GArray *merged;
		guint x;
		guint y;

		merged = g_array_sized_new (FALSE, FALSE, sizeof (LrgDynManifold),
		                            self->manifolds->len + carried->len);
		x = 0;
		y = 0;
		while (x < self->manifolds->len || y < carried->len)
		{
			LrgDynManifold *mx;
			LrgDynManifold *my;

			mx = (x < self->manifolds->len) ? &g_array_index (self->manifolds, LrgDynManifold, x) : NULL;
			my = (y < carried->len) ? &g_array_index (carried, LrgDynManifold, y) : NULL;
			if (my == NULL || (mx != NULL && mx->key <= my->key))
			{
				g_array_append_val (merged, *mx);
				x++;
			}
			else
			{
				g_array_append_val (merged, *my);
				y++;
			}
		}
		g_array_unref (self->manifolds);
		self->manifolds = merged;
	}
	g_array_unref (carried);

	/* Same for sensor overlaps: a sleeping body inside a trigger stays in. */
	for (k = 0; k < self->old_sensor_pairs->len; k++)
	{
		guint64 skey;
		guint64 pkey;
		guint s;
		guint o;

		skey = g_array_index (self->old_sensor_pairs, guint64, k);
		s = (guint) (skey >> 32);
		o = (guint) (skey & 0xffffffffu);
		pkey = pair_key (s, o);
		if (sorted_contains (done, pkey))
			continue;
		if (s >= self->n_slots || o >= self->n_slots)
			continue;
		if (!self->bodies[s].used || !self->bodies[o].used ||
		    !self->bodies[s].alive || !self->bodies[o].alive ||
		    !self->bodies[s].sensor)
			continue;
		if (body_active (&self->bodies[s]) || body_active (&self->bodies[o]))
			continue;
		g_array_append_val (self->sensor_pairs, skey);
	}
	g_array_sort (self->sensor_pairs, compare_u64);
	g_array_unref (done);
}

/* ==========================================================================
 * Contact reporting and events
 * ========================================================================== */

static guint
deepest_point (const LrgDynManifold *m)
{
	guint i;
	guint best;

	best = 0;
	for (i = 1; i < m->n_points; i++)
		if (m->points[i].depth > m->points[best].depth)
			best = i;
	return best;
}

static void
manifold_to_contact (LrgDynamicsWorld     *self,
                     const LrgDynManifold *m,
                     LrgDynamicsContact   *out)
{
	const LrgDynContactPoint *p;
	guint i;

	memset (out, 0, sizeof (*out));
	p = &m->points[deepest_point (m)];
	out->body_a = body_id_of (self, m->a);
	out->body_b = body_id_of (self, m->b);
	out->kind = (LrgDynamicsContactKind) m->kind;
	out->point[0] = 0.5f * (p->world_a[0] + p->world_b[0]);
	out->point[1] = 0.5f * (p->world_a[1] + p->world_b[1]);
	out->point[2] = 0.5f * (p->world_a[2] + p->world_b[2]);
	copy3 (out->normal, m->normal);
	out->depth = p->depth;
	out->n_points = m->n_points;
	for (i = 0; i < m->n_points; i++)
		out->normal_impulse += m->points[i].normal_impulse;
	out->relative_speed = m->closing_speed;
}

/* Touching keys (unique, sorted) of a manifold array. */
static GArray *
touching_keys (GArray *manifolds)
{
	GArray *keys;
	guint i;

	keys = g_array_new (FALSE, FALSE, sizeof (guint64));
	for (i = 0; i < manifolds->len; i++)
	{
		LrgDynManifold *m;

		m = &g_array_index (manifolds, LrgDynManifold, i);
		if (!(m->flags & LRG_DYN_MANIFOLD_TOUCHING))
			continue;
		if (keys->len > 0 && g_array_index (keys, guint64, keys->len - 1u) == m->key)
			continue;
		g_array_append_val (keys, m->key);
	}
	return keys;
}

static void
queue_events (LrgDynamicsWorld *self)
{
	g_autoptr(GArray) before = NULL;
	g_autoptr(GArray) after = NULL;
	gboolean want_contacts;
	gboolean want_sensors;
	guint x;
	guint y;
	guint i;

	/* The touching list get_contact() reads. */
	g_array_set_size (self->touching, 0);
	for (i = 0; i < self->manifolds->len; i++)
		if (g_array_index (self->manifolds, LrgDynManifold, i).flags & LRG_DYN_MANIFOLD_TOUCHING)
			g_array_append_val (self->touching, i);
	self->reported = TRUE;

	want_contacts = g_signal_has_handler_pending (self, world_signals[SIGNAL_CONTACT_ADDED], 0, TRUE) ||
	                g_signal_has_handler_pending (self, world_signals[SIGNAL_CONTACT_REMOVED], 0, TRUE);
	want_sensors = g_signal_has_handler_pending (self, world_signals[SIGNAL_SENSOR_ENTERED], 0, TRUE) ||
	               g_signal_has_handler_pending (self, world_signals[SIGNAL_SENSOR_EXITED], 0, TRUE);

	if (want_contacts)
	{
		before = touching_keys (self->old_manifolds);
		after = touching_keys (self->manifolds);
		x = 0;
		y = 0;
		while (x < before->len || y < after->len)
		{
			guint64 kb;
			guint64 ka;
			DynEvent ev;

			kb = (x < before->len) ? g_array_index (before, guint64, x) : G_MAXUINT64;
			ka = (y < after->len) ? g_array_index (after, guint64, y) : G_MAXUINT64;
			memset (&ev, 0, sizeof (ev));
			if (kb == ka)
			{
				x++;
				y++;
				continue;
			}
			if (ka < kb)
			{
				guint idx;

				/* New touching pair: report its first touching manifold. */
				for (idx = manifold_lower_bound (self->manifolds, ka); idx < self->manifolds->len; idx++)
					if (g_array_index (self->manifolds, LrgDynManifold, idx).flags & LRG_DYN_MANIFOLD_TOUCHING)
						break;
				if (G_UNLIKELY (self->coming != NULL))
					for (i = 0; i < self->coming->len; i++)
						if (g_array_index (self->coming, Coming, i).key == ka)
							g_array_index (self->coming, Coming, i).told = TRUE;
				ev.kind = DYN_EVENT_CONTACT_ADDED;
				manifold_to_contact (self, &g_array_index (self->manifolds, LrgDynManifold, idx), &ev.contact);
				ev.a = ev.contact.body_a;
				ev.b = ev.contact.body_b;
				y++;
			}
			else
			{
				guint sa;
				guint sb;

				sa = (guint) (kb >> 32);
				sb = (guint) (kb & 0xffffffffu);
				ev.kind = DYN_EVENT_CONTACT_REMOVED;
				ev.a = body_id_of (self, sa);
				ev.b = body_id_of (self, sb);
				x++;
			}
			g_array_append_val (self->events, ev);
		}
	}

	if (want_sensors)
	{
		x = 0;
		y = 0;
		while (x < self->old_sensor_pairs->len || y < self->sensor_pairs->len)
		{
			guint64 kb;
			guint64 ka;
			DynEvent ev;

			kb = (x < self->old_sensor_pairs->len) ? g_array_index (self->old_sensor_pairs, guint64, x) : G_MAXUINT64;
			ka = (y < self->sensor_pairs->len) ? g_array_index (self->sensor_pairs, guint64, y) : G_MAXUINT64;
			if (kb == ka)
			{
				x++;
				y++;
				continue;
			}
			memset (&ev, 0, sizeof (ev));
			if (ka < kb)
			{
				ev.kind = DYN_EVENT_SENSOR_ENTERED;
				ev.a = body_id_of (self, (guint) (ka >> 32));
				ev.b = body_id_of (self, (guint) (ka & 0xffffffffu));
				y++;
			}
			else
			{
				guint s;
				guint o;

				s = (guint) (kb >> 32);
				o = (guint) (kb & 0xffffffffu);
				ev.kind = DYN_EVENT_SENSOR_EXITED;
				ev.a = body_id_of (self, s);
				ev.b = body_id_of (self, o);
				x++;
			}
			g_array_append_val (self->events, ev);
		}
	}
}

static void
emit_events (LrgDynamicsWorld *self)
{
	g_autoptr(GArray) events = NULL;
	guint i;

	if (self->events->len == 0)
		return;
	/* Handlers may step or edit the world: emit from a private copy. */
	events = self->events;
	self->events = g_array_new (FALSE, FALSE, sizeof (DynEvent));
	for (i = 0; i < events->len; i++)
	{
		DynEvent *ev;

		ev = &g_array_index (events, DynEvent, i);
		switch (ev->kind)
		{
		case DYN_EVENT_CONTACT_ADDED:
			g_signal_emit (self, world_signals[SIGNAL_CONTACT_ADDED], 0, &ev->contact);
			break;
		case DYN_EVENT_CONTACT_REMOVED:
			g_signal_emit (self, world_signals[SIGNAL_CONTACT_REMOVED], 0, ev->a, ev->b);
			break;
		case DYN_EVENT_SENSOR_ENTERED:
			g_signal_emit (self, world_signals[SIGNAL_SENSOR_ENTERED], 0, ev->a, ev->b);
			break;
		case DYN_EVENT_SENSOR_EXITED:
		default:
			g_signal_emit (self, world_signals[SIGNAL_SENSOR_EXITED], 0, ev->a, ev->b);
			break;
		}
	}
}

/* ==========================================================================
 * Constraints in the pipeline
 * ========================================================================== */

/* Solver view of a constraint end: a body slot, or the world frame. */
static LrgSolverBody *
constraint_end (LrgDynamicsWorld *self,
                guint             id,
                guint            *slot_out)
{
	guint slot;

	*slot_out = DYN_NO_SLOT;
	if (id == LRG_DYNAMICS_WORLD_BODY)
		return &self->world_body;
	slot = slot_of (self, id);
	if (slot == DYN_NO_SLOT || !self->bodies[slot].alive)
		return NULL;
	*slot_out = slot;
	return &self->bodies[slot].sb;
}

static gboolean
slot_awake_dynamic (LrgDynamicsWorld *self,
                    guint             slot)
{
	DynBody *body;

	if (slot == DYN_NO_SLOT)
		return FALSE;
	body = &self->bodies[slot];
	return body_dynamic (body) && !body->sleeping;
}

/* Resolve both ends; returns FALSE when the constraint is skipped. */
static gboolean
constraint_bodies (LrgDynamicsWorld      *self,
                   LrgPhysicsConstraint  *c,
                   LrgSolverBody        **a,
                   LrgSolverBody        **b,
                   guint                 *sa,
                   guint                 *sb)
{
	if (!lrg_physics_constraint_get_enabled (c))
		return FALSE;
	*a = constraint_end (self, lrg_physics_constraint_get_body_a (c), sa);
	*b = constraint_end (self, lrg_physics_constraint_get_body_b (c), sb);
	return *a != NULL && *b != NULL;
}

/* Fresh or re-enabled constraints reset their warm start and wake their
 * bodies; an awake end wakes a sleeping end. */
static void
constraints_prepare (LrgDynamicsWorld *self)
{
	guint i;

	for (i = 0; i < self->constraints->len; i++)
	{
		LrgPhysicsConstraint *c;
		LrgSolverBody *a;
		LrgSolverBody *b;
		guint sa;
		guint sb;

		c = g_ptr_array_index (self->constraints, i);
		if (lrg_dyn_constraint_take_dirty (c))
		{
			LrgPhysicsConstraintClass *klass;

			klass = LRG_PHYSICS_CONSTRAINT_GET_CLASS (c);
			if (klass->reset_warm_start != NULL)
				klass->reset_warm_start (c);
			if (constraint_bodies (self, c, &a, &b, &sa, &sb))
			{
				if (sa != DYN_NO_SLOT)
					wake_slot (self, sa);
				if (sb != DYN_NO_SLOT)
					wake_slot (self, sb);
			}
			continue;
		}
		if (!constraint_bodies (self, c, &a, &b, &sa, &sb))
			continue;
		if (slot_awake_dynamic (self, sa) && sb != DYN_NO_SLOT && self->bodies[sb].sleeping)
			wake_slot (self, sb);
		else if (slot_awake_dynamic (self, sb) && sa != DYN_NO_SLOT && self->bodies[sa].sleeping)
			wake_slot (self, sa);
	}
}

/* ==========================================================================
 * Islands and sleeping
 * ========================================================================== */

static void
build_islands (LrgDynamicsWorld *self)
{
	guint i;

	if (self->island_active_cap < self->n_slots)
	{
		self->island_active_cap = MAX (self->n_slots, self->island_active_cap * 2u);
		self->island_active = g_renew (gboolean, self->island_active, self->island_active_cap);
	}
	for (i = 0; i < self->n_slots; i++)
		self->island_active[i] = self->bodies[i].used && body_dynamic (&self->bodies[i]) &&
		                         !self->bodies[i].sleeping;
	lrg_island_builder_reset (self->islands, self->n_slots);
	for (i = 0; i < self->manifolds->len; i++)
	{
		LrgDynManifold *m;

		m = &g_array_index (self->manifolds, LrgDynManifold, i);
		if (self->island_active[m->a] && self->island_active[m->b])
			lrg_island_builder_link (self->islands, m->a, m->b);
	}
	for (i = 0; i < self->constraints->len; i++)
	{
		LrgPhysicsConstraint *c;
		LrgSolverBody *a;
		LrgSolverBody *b;
		guint sa;
		guint sb;

		c = g_ptr_array_index (self->constraints, i);
		if (!constraint_bodies (self, c, &a, &b, &sa, &sb))
			continue;
		if (sa != DYN_NO_SLOT && sb != DYN_NO_SLOT &&
		    self->island_active[sa] && self->island_active[sb])
			lrg_island_builder_link (self->islands, sa, sb);
	}
	self->n_islands = lrg_island_builder_finish (self->islands, self->island_active, self->n_slots);
}

static void
update_sleep (LrgDynamicsWorld *self)
{
	g_autoptr(GArray) by_rank = NULL;
	guint turn;
	guint isl;
	guint i;

	/* Per-body quiet counters (the 0.8 rule: |v|^2 + |w|^2). */
	for (i = 0; i < self->n_slots; i++)
	{
		DynBody *body;
		gfloat speed2;

		body = &self->bodies[i];
		if (!body->used || !body_dynamic (body) || body->sleeping)
			continue;
		speed2 = dot3 (body->sb.linear_velocity, body->sb.linear_velocity) +
		         dot3 (body->sb.angular_velocity, body->sb.angular_velocity);
		if (speed2 < self->sleep_speed2)
		{
			if (body->quiet < G_MAXUINT)
				body->quiet++;
		}
		else
		{
			body->quiet = 0;
		}
	}

	/* The builder numbers the islands by their lowest slot. After a
	 * contact state was imported they are taken by their lowest rank
	 * instead, so the sleep groups get the numbers the exporting world
	 * gives them (the numbers only say who sleeps with whom, but they are
	 * part of the next contact state). */
	if (G_UNLIKELY (self->ordered) && self->n_islands > 1)
	{
		by_rank = g_array_sized_new (FALSE, FALSE, sizeof (guint), self->n_islands);
		for (isl = 0; isl < self->n_islands; isl++)
		{
			const guint *members;
			guint n;
			guint lowest;

			members = lrg_island_builder_get_island (self->islands, isl, &n);
			lowest = members[0];
			for (i = 1; i < n; i++)
				if (compare_rank (self, members[i], lowest) < 0)
					lowest = members[i];
			g_array_append_val (by_rank, lowest);
		}
		/* sorting the lowest members sorts the islands; each is then
		 * found again through its member */
		g_array_sort_with_data (by_rank, compare_slots_ranked, self);
	}

	/* An island sleeps when all its bodies have been quiet long enough. */
	for (turn = 0; turn < self->n_islands; turn++)
	{
		const guint *members;
		guint n;
		gboolean can;
		guint group;

		isl = (by_rank != NULL) ? lrg_island_builder_get_island_of (self->islands, g_array_index (by_rank, guint, turn))
		                        : turn;
		members = lrg_island_builder_get_island (self->islands, isl, &n);
		can = TRUE;
		for (i = 0; i < n && can; i++)
		{
			DynBody *body;

			body = &self->bodies[members[i]];
			if (!body->allow_sleep || body->quiet < self->sleep_after || body->sleeping)
				can = FALSE;
		}
		if (!can)
			continue;
		group = ++self->next_sleep_group;
		if (group == 0)
			group = ++self->next_sleep_group;
		for (i = 0; i < n; i++)
		{
			DynBody *body;

			body = &self->bodies[members[i]];
			body->sleeping = TRUE;
			body->sleep_group = group;
			memset (body->sb.linear_velocity, 0, sizeof (body->sb.linear_velocity));
			memset (body->sb.angular_velocity, 0, sizeof (body->sb.angular_velocity));
			sync_flags (self, body);
		}
	}
}

static void
evict_outside (LrgDynamicsWorld *self)
{
	guint i;

	if (!self->has_bounds)
		return;
	for (i = 0; i < self->n_slots; i++)
	{
		DynBody *body;
		gfloat *c;

		body = &self->bodies[i];
		if (!body->used || !body->alive || body->is_plane || body->kind != LRG_DYNAMICS_BODY_DYNAMIC)
			continue;
		c = body->sb.position;
		if (c[0] < self->bounds_min[0] || c[0] > self->bounds_max[0] ||
		    c[1] < self->bounds_min[1] || c[1] > self->bounds_max[1] ||
		    c[2] < self->bounds_min[2] || c[2] > self->bounds_max[2])
		{
			guint id;

			body->alive = FALSE;
			memset (body->sb.linear_velocity, 0, sizeof (body->sb.linear_velocity));
			memset (body->sb.angular_velocity, 0, sizeof (body->sb.angular_velocity));
			refresh_mass (body);
			drop_proxy (self, body);
			id = body_id_of (self, i);
			g_array_append_val (self->evicted, id);
		}
	}
}

/* ==========================================================================
 * How fast two came
 * ========================================================================== */

/* A contact that is seen coming is braked before the two touch, and a swept body is
 * stopped where they do: when a contact is told of, its speed is already gone.  For who
 * wants to know, the fastest of each pair is kept for some substeps.  What springs well
 * is even sent back before it touches, and then nobody is told at all. */
#define COMING_KEPT (8u)

static void
remember_coming (LrgDynamicsWorld *self,
                 guint64           key,
                 gfloat            speed,
                 gfloat            gap)
{
	Coming one;
	guint  i;

	if (!(speed > 0.0f))
		return;
	for (i = 0; i < self->coming->len; i++)
	{
		Coming *it = &g_array_index (self->coming, Coming, i);

		if (it->key != key)
			continue;
		if (speed >= it->speed)
		{
			it->speed = speed;
			it->gap = gap;
			it->age = 0;
		}
		return;
	}
	memset (&one, 0, sizeof one);
	one.key = key;
	one.speed = speed;
	one.gap = gap;
	g_array_append_val (self->coming, one);
}

static guint deepest_point (const LrgDynManifold *m);

static void
watch_coming (LrgDynamicsWorld *self)
{
	guint i;

	for (i = self->coming->len; i > 0; i--)
		if (++g_array_index (self->coming, Coming, i - 1u).age > COMING_KEPT)
			g_array_remove_index (self->coming, i - 1u);
	for (i = 0; i < self->manifolds->len; i++)
	{
		const LrgDynManifold *m = &g_array_index (self->manifolds, LrgDynManifold, i);

		/* what rests on something is no news */
		if (m->closing_speed > 0.25f)
			remember_coming (self, pair_key (MIN (m->a, m->b), MAX (m->a, m->b)), m->closing_speed, m->n_points > 0 ? MAX (-m->points[deepest_point (m)].depth, 0.0f) : 0.0f);
	}
}

static void manifold_to_contact (LrgDynamicsWorld     *self,
                                 const LrgDynManifold *m,
                                 LrgDynamicsContact   *out);

/* The body of @slot was swept to @target and pushed back with @impulse. */
static void
note_sweep (LrgDynamicsWorld *self,
            guint             slot,
            guint             target,
            const LrgRayHit  *hit,
            gfloat            speed,
            gfloat            impulse)
{
	const guint64 key = pair_key (MIN (slot, target), MAX (slot, target));
	guint         i;

	for (i = 0; i < self->coming->len; i++)
	{
		Coming *it = &g_array_index (self->coming, Coming, i);

		if (it->key != key || it->pushed)
			continue;
		/* the normal goes from A to B: from what was hit to what came */
		it->contact.body_a = body_id_of (self, target);
		it->contact.body_b = body_id_of (self, slot);
		it->contact.kind = LRG_DYNAMICS_CONTACT_SHAPES;
		copy3 (it->contact.point, hit->point);
		copy3 (it->contact.normal, hit->normal);
		it->contact.n_points = 0;
		it->contact.normal_impulse = impulse;
		it->contact.relative_speed = speed;
		it->pushed = TRUE;
	}
}

/* A hammer that is about to hit a nail is seen coming by the board below it too, and what
 * springs well is sent back by whichever pushes most.  What it gets to first is what it
 * hits: that one has the push, and the other was not there. */
static void
sort_out (LrgDynamicsWorld *self)
{
	guint i;
	guint k;

	for (i = self->coming->len; i > 0; i--)
	{
		Coming     *it = &g_array_index (self->coming, Coming, i - 1u);
		const guint slots[2] = { (guint) (it->key >> 32), (guint) (it->key & 0xffffffffu) };
		Coming     *first = NULL;

		if (!it->pushed || it->told || it->age != 0)
			continue;
		for (k = 0; k < self->coming->len; k++)
		{
			Coming     *too = &g_array_index (self->coming, Coming, k);
			const guint own[2] = { (guint) (too->key >> 32), (guint) (too->key & 0xffffffffu) };
			gboolean    same = FALSE;
			guint       a;
			guint       b;

			if (too == it || too->age != 0)
				continue;
			for (a = 0; a < 2; a++)
				for (b = 0; b < 2; b++)
					same |= slots[a] == own[b] && body_dynamic (&self->bodies[slots[a]]);
			/* a tenth of a millimetre is no order */
			if (same && too->gap * it->speed + 1.0e-4f * too->speed < it->gap * too->speed && (first == NULL || too->gap * first->speed < first->gap * too->speed))
				first = too;
		}
		if (first == NULL)
			continue;
		if (!first->pushed)
		{
			guint j;

			for (j = 0; j < self->manifolds->len && !first->pushed; j++)
			{
				const LrgDynManifold *m = &g_array_index (self->manifolds, LrgDynManifold, j);

				if (pair_key (MIN (m->a, m->b), MAX (m->a, m->b)) != first->key || m->n_points == 0)
					continue;
				manifold_to_contact (self, m, &first->contact);
				first->contact.normal_impulse = it->contact.normal_impulse;
				first->pushed = TRUE;
			}
		}
		g_array_remove_index (self->coming, i - 1u);
	}
}

/* after the solve: who was pushed */
static void
note_pushes (LrgDynamicsWorld *self)
{
	guint i;
	guint k;

	for (i = 0; i < self->manifolds->len && self->coming->len > 0; i++)
	{
		const LrgDynManifold *m = &g_array_index (self->manifolds, LrgDynManifold, i);
		const guint64         key = pair_key (MIN (m->a, m->b), MAX (m->a, m->b));

		if (m->n_points == 0)
			continue;
		for (k = 0; k < self->coming->len; k++)
		{
			Coming             *it = &g_array_index (self->coming, Coming, k);
			LrgDynamicsContact  contact;

			if (it->key != key || it->pushed)
				continue;
			manifold_to_contact (self, m, &contact);
			if (!(contact.normal_impulse > 0.0f))
				continue;
			it->contact = contact;
			it->pushed = TRUE;
		}
	}
	sort_out (self);
}

/* ==========================================================================
 * Continuous collision (linear cast of fast CCD bodies)
 * ========================================================================== */

typedef struct
{
	LrgDynamicsWorld *self;
	guint             slot;
	const gfloat     *xf_from;
	const gfloat     *xf_to;
	gfloat            best;
	guint             target;
	LrgRayHit         hit;
} CcdCtx;

static gboolean
ccd_target_ok (LrgDynamicsWorld *self,
               guint             slot,
               guint             t)
{
	DynBody *body;
	DynBody *other;

	if (t == slot || t >= self->n_slots)
		return FALSE;
	body = &self->bodies[slot];
	other = &self->bodies[t];
	if (!other->used || !other->alive || other->shape == NULL || other->sensor)
		return FALSE;
	/* Two CCD bodies in flight would each stop on the other's start pose. */
	if (other->ccd && body_active (other))
		return FALSE;
	if (!layers_allow (self, body, other) || no_collide_pair (self, slot, t))
		return FALSE;
	return TRUE;
}

static void
ccd_test (CcdCtx *ctx,
          guint   t)
{
	DynBody *body;
	DynBody *other;
	gfloat xt[16];
	gfloat toi;
	LrgRayHit hit;

	body = &ctx->self->bodies[ctx->slot];
	other = &ctx->self->bodies[t];
	shape_xf (other, xt);
	toi = 1.0f;
	lrg_ray_hit_reset (&hit);
	if (!lrg_collide_cast (body->shape, ctx->xf_from, ctx->xf_to, other->shape, xt, &toi, &hit))
		return;
	/* Already touching at the start: the contact solver owns that pair. */
	if (!(toi > 0.0f) || toi >= ctx->best)
		return;
	ctx->best = toi;
	ctx->target = t;
	ctx->hit = hit;
}

static gfloat
ccd_candidate (guint    proxy,
               guint    user_id,
               gfloat   t_enter,
               gpointer data)
{
	CcdCtx *ctx;

	(void) proxy;
	ctx = (CcdCtx *) data;
	if (t_enter >= ctx->best)
		return ctx->best;
	if (ccd_target_ok (ctx->self, ctx->slot, user_id))
		ccd_test (ctx, user_id);
	return ctx->best;
}

static void
ccd_body (LrgDynamicsWorld *self,
          guint             slot)
{
	DynBody *body;
	gfloat origin[3];
	gfloat disp[3];
	gfloat q_from[4];
	gfloat xf_from[16];
	gfloat xf_to[16];
	gfloat mn[3];
	gfloat mx[3];
	CcdCtx ctx;
	guint p;

	body = &self->bodies[slot];
	body_origin (body, origin);
	disp[0] = origin[0] - body->prev_origin[0];
	disp[1] = origin[1] - body->prev_origin[1];
	disp[2] = origin[2] - body->prev_origin[2];
	if (len3 (disp) <= DYN_CCD_FRACTION * body->inner_radius)
		return;

	lrg_dyn_quat_mul (body->prev_orientation, body->shape_rot, q_from);
	make_xf (q_from, body->prev_origin, xf_from);
	shape_xf (body, xf_to);
	lrg_physics_shape_get_world_bounds (body->shape, xf_from, mn, mx);

	memset (&ctx, 0, sizeof (ctx));
	ctx.self = self;
	ctx.slot = slot;
	ctx.xf_from = xf_from;
	ctx.xf_to = xf_to;
	ctx.best = 1.0f;
	ctx.target = DYN_NO_SLOT;
	lrg_broadphase_cast_aabb (self->broadphase, mn, mx, disp, 1.0f, body->mask, ccd_candidate, &ctx);
	for (p = 0; p < self->planes->len; p++)
	{
		guint ps;

		ps = g_array_index (self->planes, guint, p);
		if (ccd_target_ok (self, slot, ps))
			ccd_test (&ctx, ps);
	}
	if (ctx.target == DYN_NO_SLOT)
		return;

	/* Stop at the time of impact (rotation by normalised lerp). */
	{
		gfloat at[3];
		gfloat q[4];
		gfloat t;
		gfloat dotq;
		guint k;

		t = ctx.best;
		at[0] = body->prev_origin[0] + disp[0] * t;
		at[1] = body->prev_origin[1] + disp[1] * t;
		at[2] = body->prev_origin[2] + disp[2] * t;
		dotq = body->prev_orientation[0] * body->sb.orientation[0] +
		       body->prev_orientation[1] * body->sb.orientation[1] +
		       body->prev_orientation[2] * body->sb.orientation[2] +
		       body->prev_orientation[3] * body->sb.orientation[3];
		for (k = 0; k < 4u; k++)
			q[k] = body->prev_orientation[k] * (1.0f - t) +
			       body->sb.orientation[k] * ((dotq < 0.0f) ? -t : t);
		lrg_dyn_quat_normalize (q);
		copy4 (body->sb.orientation, q);
		set_origin (body, at);
		lrg_dyn_solver_body_update_inertia (&body->sb);
	}

	/* Remove the approach velocity along the hit normal (target -> body),
	 * keeping the material bounce. A dynamic target shares the impulse. */
	{
		DynBody *other;
		const gfloat *n;
		gfloat vt[3];
		gfloat vn;
		gfloat e;
		gfloat inv;
		gfloat j;
		const LrgContactSolverSettings *st;

		other = &self->bodies[ctx.target];
		n = ctx.hit.normal;
		lrg_solver_body_get_point_velocity (&other->sb, ctx.hit.point, vt);
		vn = (body->sb.linear_velocity[0] - vt[0]) * n[0] +
		     (body->sb.linear_velocity[1] - vt[1]) * n[1] +
		     (body->sb.linear_velocity[2] - vt[2]) * n[2];
		if (vn >= 0.0f)
			return;
		if (G_UNLIKELY (self->coming != NULL))
			remember_coming (self, pair_key (MIN (slot, ctx.target), MAX (slot, ctx.target)), -vn, 0.0f);
		st = lrg_dyn_contact_solver_settings (self->solver);
		e = MAX (body->material_set ? body->restitution : self->restitution,
		         other->material_set ? other->restitution : self->restitution);
		if (self->pair_func != NULL)
		{
			LrgDynamicsPair pair;
			gfloat          away[3];

			away[0] = -n[0];
			away[1] = -n[1];
			away[2] = -n[2];
			if (ask_pair (self, slot, ctx.target, away, -vn, 0.0f, 0.0f, 0.0f, &pair))
				e = pair.restitution;
		}
		if (-vn < st->restitution_threshold)
			e = 0.0f;
		inv = body->sb.inv_mass + other->sb.inv_mass;
		if (!(inv > 0.0f))
			return;
		j = -(1.0f + e) * vn / inv;
		body->sb.linear_velocity[0] += j * n[0] * body->sb.inv_mass;
		body->sb.linear_velocity[1] += j * n[1] * body->sb.inv_mass;
		body->sb.linear_velocity[2] += j * n[2] * body->sb.inv_mass;
		if (other->sb.inv_mass > 0.0f)
		{
			other->sb.linear_velocity[0] -= j * n[0] * other->sb.inv_mass;
			other->sb.linear_velocity[1] -= j * n[1] * other->sb.inv_mass;
			other->sb.linear_velocity[2] -= j * n[2] * other->sb.inv_mass;
			wake_slot (self, ctx.target);
		}
		if (G_UNLIKELY (self->coming != NULL))
			note_sweep (self, slot, ctx.target, &ctx.hit, -vn, j);
	}
}

/* ==========================================================================
 * The substep
 * ========================================================================== */

static void
integrate_velocities (LrgDynamicsWorld *self,
                      gfloat            dt)
{
	guint i;

	for (i = 0; i < self->n_slots; i++)
	{
		DynBody *body;

		body = &self->bodies[i];
		if (!body->used)
			continue;
		if (body->alive)
		{
			body_origin (body, body->prev_origin);
			copy4 (body->prev_orientation, body->sb.orientation);
		}
		if (body_dynamic (body) && !body->sleeping)
		{
			gfloat dw[3];
			gfloat lin;
			gfloat ang;
			guint k;

			for (k = 0; k < 3u; k++)
				body->sb.linear_velocity[k] += (body->force[k] * body->sb.inv_mass +
				                                self->gravity[k] * body->gravity_factor) * dt;
			lrg_dyn_mat3_mul_vec (body->sb.inv_inertia, body->torque, dw);
			for (k = 0; k < 3u; k++)
				body->sb.angular_velocity[k] += dw[k] * dt;
			if (body->linear_damping > 0.0f)
			{
				lin = MAX (0.0f, 1.0f - body->linear_damping * dt);
				for (k = 0; k < 3u; k++)
					body->sb.linear_velocity[k] *= lin;
			}
			if (body->angular_damping > 0.0f)
			{
				ang = MAX (0.0f, 1.0f - body->angular_damping * dt);
				for (k = 0; k < 3u; k++)
					body->sb.angular_velocity[k] *= ang;
			}
		}
		memset (body->force, 0, sizeof (body->force));
		memset (body->torque, 0, sizeof (body->torque));
	}
}

/* v' = q v q^-1, for a q of any length but 0; @back: the other way */
static void
turn_by (const gdouble *q,
         const gdouble *v,
         gboolean       back,
         gdouble       *out)
{
	const gdouble s = back ? -q[3] : q[3], all = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
	gdouble       t[3], u[3];
	guint         k;

	for (k = 0; k < 3u; k++)
		t[k] = 2.0 / all * (q[(k + 1u) % 3u] * v[(k + 2u) % 3u] - q[(k + 2u) % 3u] * v[(k + 1u) % 3u]);
	for (k = 0; k < 3u; k++)
		u[k] = v[k] + s * t[k] + q[(k + 1u) % 3u] * t[(k + 2u) % 3u] - q[(k + 2u) % 3u] * t[(k + 1u) % 3u];
	memcpy (out, u, sizeof u);
}

/* w' of turn_freely () by Newton's method; it takes two or three rounds.  FALSE: it did not get there,
 * as when a thin body turns by some radians in the step */
static gboolean
find_spin (const gfloat  *inertia,
           const gdouble *from,
           gdouble        dt,
           gdouble       *w)
{
	gdouble m[3], l[3], was = 0.0, is = 0.0, size = 0.0;
	guint   i, k, round;

	for (i = 0; i < 3u; i++)
	{
		w[i] = from[i];
		for (k = 0; k < 3u; k++)
		{
			was += from[i] * inertia[3u * k + i] * from[k];
			size += fabs (inertia[3u * k + i] * from[k]);
		}
	}
	for (round = 0; round < 12u; round++)
	{
		gdouble f[3], j[9], off = 0.0, det;

		for (k = 0; k < 3u; k++)
			m[k] = 0.5 * (from[k] + w[k]);
		for (i = 0; i < 3u; i++)
			l[i] = inertia[i] * m[0] + inertia[3u + i] * m[1] + inertia[6u + i] * m[2];
		for (i = 0; i < 3u; i++)
		{
			const guint a = (i + 1u) % 3u, b = (i + 2u) % 3u;

			f[i] = dt * (m[a] * l[b] - m[b] * l[a]);
			for (k = 0; k < 3u; k++)
			{
				f[i] += inertia[3u * k + i] * (w[k] - from[k]);
				/* m x I m, by w */
				j[3u * i + k] = inertia[3u * k + i] + 0.5 * dt * (m[a] * inertia[3u * k + b] - m[b] * inertia[3u * k + a]);
			}
			j[3u * i + b] += 0.5 * dt * l[a] * -1.0;
			j[3u * i + a] += 0.5 * dt * l[b];
			off += fabs (f[i]);
		}
		if (off <= 1e-10 * size)
			break;
		det = j[0] * (j[4] * j[8] - j[5] * j[7]) - j[1] * (j[3] * j[8] - j[5] * j[6]) + j[2] * (j[3] * j[7] - j[4] * j[6]);
		if (!(fabs (det) > 0.0) || !isfinite (det))
			return FALSE;
		w[0] -= (f[0] * (j[4] * j[8] - j[5] * j[7]) - j[1] * (f[1] * j[8] - j[5] * f[2]) + j[2] * (f[1] * j[7] - j[4] * f[2])) / det;
		w[1] -= (j[0] * (f[1] * j[8] - j[5] * f[2]) - f[0] * (j[3] * j[8] - j[5] * j[6]) + j[2] * (j[3] * f[2] - f[1] * j[6])) / det;
		w[2] -= (j[0] * (j[4] * f[2] - f[1] * j[7]) - j[1] * (j[3] * f[2] - f[1] * j[6]) + f[0] * (j[3] * j[7] - j[4] * j[6])) / det;
	}
	for (i = 0; i < 3u; i++)
		for (k = 0; k < 3u; k++)
			is += w[i] * inertia[3u * k + i] * w[k];
	/* what is solved has the same energy but for the last digits; anything else is no solution */
	if (round == 12u || !isfinite (is) || fabs (is - was) > 1e-4 * was)
		return FALSE;
	if (is > was)
		for (k = 0; k < 3u; k++)
			w[k] *= sqrt (was / is);
	return TRUE;
}

#define MOST_PARTS (1024u)       /* of a step that is too long for one who spins fast */

/* The spin of a body that turns freely, for a step of @dt: what stays is its inertia by its angular
 * velocity, seen from the world, and its energy.  In the space of the body
 *
 *     I (w' - w) = - dt m x I m,   m = (w + w') / 2
 *
 * keeps both, however long the step (tests/proofs/, gyro_keeps_energy and gyro_keeps_spin), when the body
 * turns by m, as lrg_dyn_quat_add_rotation () does it.  Where w' is not found the step is cut in halves
 * until it is: each part keeps both.  All of it in double: by a quaternion that is of length 1 but for
 * the last digit of a float, a body got 2e-7 more or less energy in each step, always the same way.
 *
 * FALSE for what turns alike about all its axes, or where even that finds nothing: then it goes on
 * as it did. */
static gboolean
turn_freely (LrgSolverBody *sb,
             gfloat         dt)
{
	gfloat  inertia[9];
	gdouble q[4], w[3], world[3];
	guint   k, part, parts;

	if (!lrg_dyn_mat3_invert (sb->inv_inertia_local, inertia))
		return FALSE;
	if (inertia[0] == inertia[4] && inertia[4] == inertia[8] && inertia[1] == 0.0f && inertia[2] == 0.0f && inertia[5] == 0.0f)
		return FALSE;
	for (parts = 1u; parts <= MOST_PARTS; parts *= 2u)
	{
		const gdouble h = (gdouble) dt / parts;

		for (k = 0; k < 4u; k++)
			q[k] = sb->orientation[k];
		for (k = 0; k < 3u; k++)
			world[k] = sb->angular_velocity[k];
		turn_by (q, world, TRUE, w);
		for (part = 0; part < parts; part++)
		{
			gdouble next[3], m[3], was[4], size;

			if (!find_spin (inertia, w, h, next))
				break;
			for (k = 0; k < 3u; k++)
				m[k] = 0.25 * h * (w[k] + next[k]);
			/* q (1, m), which is (1, m in the world) q */
			memcpy (was, q, sizeof was);
			for (k = 0; k < 3u; k++)
				q[k] = was[k] + was[3] * m[k] + was[(k + 1u) % 3u] * m[(k + 2u) % 3u] - was[(k + 2u) % 3u] * m[(k + 1u) % 3u];
			q[3] = was[3] - was[0] * m[0] - was[1] * m[1] - was[2] * m[2];
			size = sqrt (q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
			for (k = 0; k < 4u; k++)
				q[k] /= size;
			memcpy (w, next, sizeof next);
		}
		if (part == parts)
			break;
	}
	if (parts > MOST_PARTS)
		return FALSE;
	for (k = 0; k < 4u; k++)
		q[k] = sb->orientation[k] = (gfloat) q[k];
	turn_by (q, w, FALSE, world);
	for (k = 0; k < 3u; k++)
		sb->angular_velocity[k] = (gfloat) world[k];
	lrg_dyn_solver_body_update_inertia (sb);
	return TRUE;
}

static void
integrate_positions (LrgDynamicsWorld *self,
                     gfloat            dt)
{
	guint i;

	for (i = 0; i < self->n_slots; i++)
	{
		DynBody *body;
		gfloat theta[3];

		body = &self->bodies[i];
		if (!body->used || !body->alive || body->frozen)
			continue;
		if (body->kind == LRG_DYNAMICS_BODY_STATIC)
			continue;
		if (body->kind == LRG_DYNAMICS_BODY_DYNAMIC && body->sleeping)
			continue;
		body->sb.position[0] += body->sb.linear_velocity[0] * dt;
		body->sb.position[1] += body->sb.linear_velocity[1] * dt;
		body->sb.position[2] += body->sb.linear_velocity[2] * dt;
		if (G_UNLIKELY (self->keeps_spin) && body_dynamic (body) && dot3 (body->sb.angular_velocity, body->sb.angular_velocity) > 1e-8f && turn_freely (&body->sb, dt))
			continue;
		theta[0] = body->sb.angular_velocity[0] * dt;
		theta[1] = body->sb.angular_velocity[1] * dt;
		theta[2] = body->sb.angular_velocity[2] * dt;
		if (theta[0] != 0.0f || theta[1] != 0.0f || theta[2] != 0.0f)
		{
			lrg_dyn_quat_add_rotation (body->sb.orientation, theta);
			lrg_dyn_solver_body_update_inertia (&body->sb);
		}
	}
}

/* Debug timing of the substep phases (LRG_DYNAMICS_DEBUG=time). */
#define PHASE(n) \
	G_STMT_START { \
		if (self->debug_time) \
		{ \
			gint64 t_now = g_get_monotonic_time (); \
			self->phase_us[(n)] += t_now - t_mark; \
			t_mark = t_now; \
		} \
	} G_STMT_END

/* The i-th manifold the solver visits. */
#define MANIFOLD_AT(i) \
	(G_UNLIKELY (self->ordered) ? g_array_index (self->solve_seq, guint, (i)) : (i))

typedef struct
{
	guint  slot;
	gfloat inv_mass;
	gfloat inv_inertia_local[9];
	gfloat scale;
} Bearer;

/* where a body stands in its heap */
typedef struct
{
	guint  level;
	guint  legs;
	gfloat load;     /* kg, with itself */
} Row;

/* who stands on whom at a contact; FALSE where nobody does */
static gboolean
stands_on (LrgDynamicsWorld     *self,
           const LrgDynManifold *m,
           gfloat                g,
           guint                *upper,
           guint                *lower)
{
	const gfloat up = -dot3 (m->normal, self->gravity) / g;

	*lower = up > 0.0f ? m->a : m->b;
	*upper = up > 0.0f ? m->b : m->a;
	return (m->flags & LRG_DYN_MANIFOLD_SENSOR) == 0u && m->n_points > 0 && fabsf (up) >= 0.5f && self->bodies[*upper].sb.inv_mass > 0.0f;
}

/* how fast two part along a row, twice the mean of before and after the substep */
static gdouble
find_parting (const DynBody   *a,
              const DynBody   *b,
              const gfloat    *way,
              const LrgDynRow *row)
{
	gdouble all = 0.0;
	guint   k;

	for (k = 0; k < 3u; k++)
		all += (gdouble) way[k] * ((gdouble) b->was_v[k] + b->sb.linear_velocity[k] - a->was_v[k] - a->sb.linear_velocity[k]) +
		       (gdouble) row->rb_d[k] * ((gdouble) b->was_w[k] + b->sb.angular_velocity[k]) - (gdouble) row->ra_d[k] * ((gdouble) a->was_w[k] + a->sb.angular_velocity[k]);
	return all;
}

static void
note_speeds (LrgDynamicsWorld *self)
{
	guint i;

	for (i = 0; i < self->n_slots; i++)
	{
		copy3 (self->bodies[i].was_v, self->bodies[i].sb.linear_velocity);
		copy3 (self->bodies[i].was_w, self->bodies[i].sb.angular_velocity);
		self->bodies[i].newcomer = FALSE;
	}
}

/* a body that somebody added just before this substep came with the speed it was given */
static void
note_newcomers (LrgDynamicsWorld *self)
{
	guint i;

	for (i = 0; i < self->n_slots; i++)
		if (self->bodies[i].newcomer)
		{
			copy3 (self->bodies[i].was_v, self->bodies[i].sb.linear_velocity);
			copy3 (self->bodies[i].was_w, self->bodies[i].sb.angular_velocity);
			self->bodies[i].newcomer = FALSE;
		}
}

/* what contacts and joints gave each, once they are solved */
static void
note_impulses (LrgDynamicsWorld *self)
{
	guint i, k;

	for (i = 0; i < self->n_slots; i++)
	{
		DynBody *body = &self->bodies[i];
		gfloat   inertia[9], turned[3];

		memset (body->got, 0, sizeof body->got);
		memset (body->got_turn, 0, sizeof body->got_turn);
		if (!body->used || !body_dynamic (body) || body->sleeping)
			continue;
		for (k = 0; k < 3u; k++)
		{
			body->got[k] = (body->sb.linear_velocity[k] - body->then_v[k]) / body->sb.inv_mass;
			turned[k] = body->sb.angular_velocity[k] - body->then_w[k];
		}
		if (lrg_dyn_mat3_invert (body->sb.inv_inertia, inertia))
			lrg_dyn_mat3_mul_vec (inertia, turned, body->got_turn);
	}
}

/* What impulses do to the energy of motion is each of them times the mean of the speeds before the first
 * and after the last, in whatever order they come (tests/proofs/, impulses_work_by_the_mean).  Before
 * and after are those of the whole substep, with what others push from "pre-substep" and "post-substep":
 * a bed holds somebody up before weight and joints pull them down again, and by the speeds in between
 * joints took 4 to 12 W of one who lay still.  So does a crate that stands still lose nothing.  Two
 * that rub share it by how fast each takes up warmth, a blow and what nobody knows by halves. */
static void
count_losses (LrgDynamicsWorld *self)
{
	gdouble all = 0.0;
	guint   i, k;

	/* by all impulses there were: what contacts did not take, joints did */
	for (i = 0; i < self->n_slots; i++)
	{
		const DynBody *body = &self->bodies[i];

		if (!body->used)
			continue;
		for (k = 0; k < 3u; k++)
			all -= 0.5 * body->got[k] * ((gdouble) body->sb.linear_velocity[k] + body->was_v[k]) +
			       0.5 * body->got_turn[k] * ((gdouble) body->sb.angular_velocity[k] + body->was_w[k]);
	}
	for (i = 0; i < self->manifolds->len; i++)
	{
		const LrgDynManifold *m = &g_array_index (self->manifolds, LrgDynManifold, i);
		DynBody              *a = &self->bodies[m->a], *b = &self->bodies[m->b];
		gdouble               rubbed = 0.0, struck = 0.0, share = 0.5;

		if ((m->flags & LRG_DYN_MANIFOLD_ACTIVE) == 0u || (m->flags & LRG_DYN_MANIFOLD_SENSOR) != 0u)
			continue;
		for (k = 0; k < m->n_points; k++)
			struck -= 0.5 * m->points[k].normal_impulse * find_parting (a, b, m->normal, &m->points[k].normal_row);
		for (k = 0; k < 2u; k++)
			rubbed -= 0.5 * m->tangent_impulse[k] * find_parting (a, b, m->tangent[k], &m->tangent_row[k]);
		for (k = 0; k < 3u; k++)
			rubbed -= 0.5 * ((gdouble) m->twist_impulse * m->normal[k] + (m->rolling > 0.0f ? m->roll_impulse[k] : 0.0f)) *
			          ((gdouble) b->was_w[k] + b->sb.angular_velocity[k] - a->was_w[k] - a->sb.angular_velocity[k]);
		if (a->effusivity > 0.0f && b->effusivity > 0.0f)
			share = a->effusivity / ((gdouble) a->effusivity + b->effusivity);
		a->rubbed += share * rubbed;
		b->rubbed += (1.0 - share) * rubbed;
		a->struck += 0.5 * struck;
		b->struck += 0.5 * struck;
		all -= rubbed + struck;
	}
	self->joined += all;
}

/* Two that touch are pushed at their own surfaces.  Where one is in the other by d, friction f turns
 * both by d f with nothing to hold against (tests/proofs/, friction_pair_can_turn).  Half way between
 * the two places is one place.  For the push along the normal it is the same. */
static void
setup_at_one_place (LrgDynManifold                 *m,
                    const LrgContactSolverSettings *settings,
                    gfloat                          dt)
{
	gfloat at[LRG_DYN_MAX_POINTS][2][3];
	guint  i, k;

	for (i = 0; i < m->n_points; i++)
	{
		LrgDynContactPoint *p = &m->points[i];

		copy3 (at[i][0], p->world_a);
		copy3 (at[i][1], p->world_b);
		for (k = 0; k < 3u; k++)
			p->world_a[k] = p->world_b[k] = 0.5f * (at[i][0][k] + at[i][1][k]);
	}
	lrg_dyn_manifold_setup (m, settings, dt);
	for (i = 0; i < m->n_points; i++)
	{
		copy3 (m->points[i].world_a, at[i][0]);
		copy3 (m->points[i].world_b, at[i][1]);
	}
}

/* lets those that carry much count as heavier until let_go_heavy () */
static void
bear_heavy (LrgDynamicsWorld *self,
            gfloat            dt)
{
	const gfloat g = sqrtf (dot3 (self->gravity, self->gravity));
	guint        most = 0;
	guint        level;
	guint        lower;
	guint        upper;
	guint        i;
	guint        k;

	g_array_set_size (self->borne, 0);
	if (!(g > 0.0f))
		return;
	g_array_set_size (self->bear_mass, 0);
	g_array_set_size (self->bear_mass, self->n_slots);
#define ROW(slot) (&g_array_index (self->bear_mass, Row, slot))
	/* from the ground up: on how many others it stands at least; 0: on nothing */
	for (level = 1; level <= 64u; level++)
	{
		gboolean more = FALSE;

		for (i = 0; i < self->manifolds->len; i++)
		{
			if (!stands_on (self, &g_array_index (self->manifolds, LrgDynManifold, i), g, &upper, &lower) || ROW (upper)->level != 0u)
				continue;
			if (level == 1u ? !(self->bodies[lower].sb.inv_mass > 0.0f) : ROW (lower)->level == level - 1u)
			{
				ROW (upper)->level = level;
				ROW (upper)->load = self->bodies[upper].mass;
				more = TRUE;
			}
		}
		if (!more)
			break;
		most = level;
	}
	if (most < 2u)
		return;
	/* on how many of those below it does each stand */
	for (i = 0; i < self->manifolds->len; i++)
		if (stands_on (self, &g_array_index (self->manifolds, LrgDynManifold, i), g, &upper, &lower) && ROW (lower)->level != 0u &&
		    ROW (lower)->level + 1u == ROW (upper)->level)
			ROW (upper)->legs++;
	/* from the top down: what is on it, shared by those */
	for (level = most; level > 1u; level--)
		for (i = 0; i < self->manifolds->len; i++)
			if (stands_on (self, &g_array_index (self->manifolds, LrgDynManifold, i), g, &upper, &lower) && ROW (upper)->level == level &&
			    ROW (lower)->level == level - 1u)
				ROW (lower)->load += ROW (upper)->load / (gfloat) ROW (upper)->legs;
	for (i = 0; i < self->n_slots; i++)
	{
		DynBody *body = &self->bodies[i];
		Bearer   one;

		/* who sleeps is not solved, and would keep the speed it is given here */
		if (ROW (i)->level == 0u || body->sleeping || !(ROW (i)->load > self->bear_ratio * body->mass))
			continue;
		one.slot = i;
		one.scale = self->bear_ratio * body->mass / ROW (i)->load;
		one.inv_mass = body->sb.inv_mass;
		memcpy (one.inv_inertia_local, body->sb.inv_inertia_local, sizeof one.inv_inertia_local);
		g_array_append_val (self->borne, one);
		body->sb.inv_mass *= one.scale;
		for (k = 0; k < 9u; k++)
		{
			body->sb.inv_inertia_local[k] *= one.scale;
			body->sb.inv_inertia[k] *= one.scale;
		}
		/* what it borrows has inertia but no weight: what is below bears no more */
		for (k = 0; k < 3u; k++)
			body->sb.linear_velocity[k] -= (1.0f - one.scale) * self->gravity[k] * body->gravity_factor * dt;
	}
#undef ROW
}

static void
let_go_heavy (LrgDynamicsWorld *self)
{
	guint i;
	guint k;

	for (i = 0; i < self->borne->len; i++)
	{
		const Bearer *one = &g_array_index (self->borne, Bearer, i);
		DynBody      *body = &self->bodies[one->slot];

		body->sb.inv_mass = one->inv_mass;
		memcpy (body->sb.inv_inertia_local, one->inv_inertia_local, sizeof one->inv_inertia_local);
		for (k = 0; k < 9u; k++)
			body->sb.inv_inertia[k] /= one->scale;
	}
	g_array_set_size (self->borne, 0);
}

static gboolean
is_careful (const DynBody *body)
{
	return body->careful || body->pushed;
}

/* A load that goes from the ground through a dozen joints takes a dozen rounds to arrive,
 * so somebody who stands on his own muscles (lrg-living-body.c) would feel the floor 50 ms
 * late.  What touches a body that asked for it is solved for as many rounds more; without
 * such a body nothing here runs. */
static void
solve_careful (LrgDynamicsWorld *self,
               GPtrArray        *active,
               GArray           *ends,
               guint             rounds,
               gfloat            dt)
{
	g_autoptr(GPtrArray) touch = g_ptr_array_new ();
	g_autofree guint    *which = g_new (guint, MAX (active->len, 1u));
	guint                n = 0;
	guint                it;
	guint                i;

	for (i = 0; i < self->manifolds->len; i++)
	{
		LrgDynManifold *m = &g_array_index (self->manifolds, LrgDynManifold, MANIFOLD_AT (i));

		if ((m->flags & LRG_DYN_MANIFOLD_ACTIVE) != 0u && (is_careful (&self->bodies[m->a]) || is_careful (&self->bodies[m->b])))
			g_ptr_array_add (touch, m);
	}
	for (i = 0; i < active->len; i++)
	{
		guint sa;
		guint sb;
		LrgSolverBody *a;
		LrgSolverBody *b;

		if (constraint_bodies (self, g_ptr_array_index (active, i), &a, &b, &sa, &sb) &&
		    /* one end may be the world itself, which has no slot */
		    ((sa != DYN_NO_SLOT && is_careful (&self->bodies[sa])) || (sb != DYN_NO_SLOT && is_careful (&self->bodies[sb]))))
			which[n++] = i;
	}
	for (it = 0; it < rounds && (touch->len > 0 || n > 0); it++)
	{
		for (i = 0; i < touch->len; i++)
			lrg_dyn_manifold_solve_velocity (g_ptr_array_index (touch, i), (it & 1u) != 0u);
		for (i = 0; i < n; i++)
		{
			LrgPhysicsConstraint      *c = g_ptr_array_index (active, which[i]);
			LrgPhysicsConstraintClass *klass = LRG_PHYSICS_CONSTRAINT_GET_CLASS (c);

			if (klass->solve_velocity != NULL)
				klass->solve_velocity (c, g_array_index (ends, LrgSolverBody *, 2u * which[i]), g_array_index (ends, LrgSolverBody *, 2u * which[i] + 1u), dt);
		}
	}
}

void
lrg_dyn_world_keep_apart (LrgDynamicsWorld *self,
                          guint             body_a,
                          guint             body_b,
                          gfloat            distance)
{
	guint   a, b, i;
	Between one;

	if (body_known (self, body_a, NULL) == NULL || body_known (self, body_b, NULL) == NULL || !(distance > 0.0f))
		return;
	a = slot_of (self, body_a);
	b = slot_of (self, body_b);
	one.key = pair_key (MIN (a, b), MAX (a, b));
	one.distance = MIN (distance, 0.02f);
	if (self->between == NULL)
		self->between = g_array_new (FALSE, FALSE, sizeof (Between));
	for (i = 0; i < self->between->len; i++)
	{
		Between *was = &g_array_index (self->between, Between, i);

		if (was->key != one.key)
			continue;
		was->distance = MAX (was->distance, one.distance);
		return;
	}
	g_array_append_val (self->between, one);
}

/* @rounds more for what touches @body_id; 0: as the rest again.  The world has one number,
 * the last that was asked for. */
void
lrg_dyn_set_careful (LrgDynamicsWorld *self,
                     guint             body_id,
                     guint             rounds)
{
	DynBody *body = alive_known (self, body_id, NULL);

	if (body == NULL)
		return;
	body->careful = rounds > 0;
	if (rounds > 0)
		self->careful = MIN (rounds, 64u);
}

static void
substep (LrgDynamicsWorld *self,
         gfloat            dt)
{
	const LrgContactSolverSettings *st;
	g_autoptr(GPtrArray) active = NULL;
	GArray *ends;
	guint i;
	guint it;
	guint asked = 0;
	gint64 t_mark;

	st = lrg_dyn_contact_solver_settings (self->solver);
	self->in_substep = TRUE;
	self->pressed_dt = dt;

	/* 1. Forces and gravity into velocities. */
	t_mark = self->debug_time ? g_get_monotonic_time () : 0;
	integrate_velocities (self, dt);
	if (G_UNLIKELY (self->counts_losses))
		for (i = 0; i < self->n_slots; i++)
		{
			copy3 (self->bodies[i].then_v, self->bodies[i].sb.linear_velocity);
			copy3 (self->bodies[i].then_w, self->bodies[i].sb.angular_velocity);
		}
	PHASE (0);

	/* 2. Broadphase: move the proxies of moving bodies, then pairs. */
	for (i = 0; i < self->n_slots; i++)
	{
		DynBody *body;

		body = &self->bodies[i];
		if (body->used && body->alive && body->kind != LRG_DYNAMICS_BODY_STATIC && body_active (body))
			sync_proxy (self, body, dt);
	}
	find_pairs (self);
	PHASE (1);

	/* 3. Narrowphase (+ warm-start matching, sensors, wake on contact). */
	narrowphase (self);
	if (G_UNLIKELY (self->coming != NULL))
		watch_coming (self);
	PHASE (2);

	/* 4. Islands over awake dynamic bodies. */
	constraints_prepare (self);
	build_islands (self);
	PHASE (3);
	if (G_UNLIKELY (self->bearing > 0))
		bear_heavy (self, dt);

	/* 5. Setup and warm start. A manifold is solved when one of its bodies
	 * is an awake dynamic body; constraints likewise. The manifolds are
	 * walked in array (key) order, or by rank after a contact state was
	 * imported. */
	if (G_UNLIKELY (self->ordered))
		build_solve_seq (self);
	for (i = 0; i < self->manifolds->len; i++)
	{
		LrgDynManifold *m;

		m = &g_array_index (self->manifolds, LrgDynManifold, MANIFOLD_AT (i));
		m->body_a = &self->bodies[m->a].sb;
		m->body_b = &self->bodies[m->b].sb;
		m->flags &= ~LRG_DYN_MANIFOLD_ACTIVE;
		if (!slot_awake_dynamic (self, m->a) && !slot_awake_dynamic (self, m->b))
			continue;
		m->flags |= LRG_DYN_MANIFOLD_ACTIVE;
		if (!st->warm_starting)
		{
			guint k;

			for (k = 0; k < m->n_points; k++)
				m->points[k].normal_impulse = 0.0f;
			m->tangent_impulse[0] = 0.0f;
			m->tangent_impulse[1] = 0.0f;
			m->twist_impulse = 0.0f;
		}
		if (self->pair_func != NULL)
			apply_pair (self, m, dt);
		if (G_UNLIKELY (self->one_place))
			setup_at_one_place (m, st, dt);
		else
			lrg_dyn_manifold_setup (m, st, dt);
		lrg_dyn_manifold_warm_start (m, 1.0f);
	}
	active = g_ptr_array_new ();
	ends = g_array_new (FALSE, FALSE, sizeof (LrgSolverBody *));
	for (i = 0; i < self->constraints->len; i++)
	{
		LrgPhysicsConstraint *c;
		LrgPhysicsConstraintClass *klass;
		LrgSolverBody *a;
		LrgSolverBody *b;
		guint sa;
		guint sb;

		c = g_ptr_array_index (self->constraints, i);
		if (!constraint_bodies (self, c, &a, &b, &sa, &sb))
			continue;
		if (!slot_awake_dynamic (self, sa) && !slot_awake_dynamic (self, sb))
			continue;
		klass = LRG_PHYSICS_CONSTRAINT_GET_CLASS (c);
		if (!st->warm_starting && klass->reset_warm_start != NULL)
			klass->reset_warm_start (c);
		if (klass->setup != NULL)
			klass->setup (c, a, b, dt);
		if (klass->warm_start != NULL)
			klass->warm_start (c, a, b, 1.0f);
		g_ptr_array_add (active, c);
		g_array_append_val (ends, a);
		g_array_append_val (ends, b);
		if (G_UNLIKELY (_lrg_physics_constraint_get_rounds (c) > 0))
		{
			asked = MAX (asked, _lrg_physics_constraint_get_rounds (c));
			if (sa != DYN_NO_SLOT)
				self->bodies[sa].pushed = TRUE;
			if (sb != DYN_NO_SLOT)
				self->bodies[sb].pushed = TRUE;
		}
	}

	PHASE (4);

	/* Velocity iterations: contacts, then constraints. */
	for (it = 0; it < st->velocity_iterations; it++)
	{
		for (i = 0; i < self->manifolds->len; i++)
		{
			LrgDynManifold *m;

			m = &g_array_index (self->manifolds, LrgDynManifold, MANIFOLD_AT (i));
			if (m->flags & LRG_DYN_MANIFOLD_ACTIVE)
				lrg_dyn_manifold_solve_velocity (m, (it & 1u) != 0u);
		}
		for (i = 0; i < active->len; i++)
		{
			LrgPhysicsConstraint *c;
			LrgPhysicsConstraintClass *klass;

			c = g_ptr_array_index (active, i);
			klass = LRG_PHYSICS_CONSTRAINT_GET_CLASS (c);
			if (klass->solve_velocity != NULL)
				klass->solve_velocity (c, g_array_index (ends, LrgSolverBody *, 2u * i),
				                       g_array_index (ends, LrgSolverBody *, 2u * i + 1u), dt);
		}
	}

	if (G_UNLIKELY (self->careful > 0 || asked > 0))
		solve_careful (self, active, ends, MAX (self->careful, asked), dt);
	if (G_UNLIKELY (asked > 0))
		for (i = 0; i < self->n_slots; i++)
			self->bodies[i].pushed = FALSE;

	if (self->pair_func != NULL || self->bearing > 0)
		quiet_down (self);

	if (G_UNLIKELY (self->coming != NULL))
		note_pushes (self);

	if (G_UNLIKELY (self->counts_losses))
		note_impulses (self);

	/* Whether a contact slides or holds decides on its friction next time. */
	if (self->pair_func != NULL)
	{
		for (i = 0; i < self->manifolds->len; i++)
		{
			LrgDynManifold *m;

			m = &g_array_index (self->manifolds, LrgDynManifold, i);
			if ((m->flags & LRG_DYN_MANIFOLD_ACTIVE) == 0u || (m->flags & LRG_DYN_MANIFOLD_PAIR) == 0u)
				continue;
			if (lrg_dyn_manifold_sliding_speed (m) > SLIDING_SPEED)
				m->flags |= LRG_DYN_MANIFOLD_SLIDING;
			else
				m->flags &= ~LRG_DYN_MANIFOLD_SLIDING;
		}
	}

	PHASE (5);

	/* 6. Integrate positions, then sweep fast CCD bodies. */
	integrate_positions (self, dt);
	if (G_UNLIKELY (self->ordered))
	{
		/* a sweep moves its body and can push its target: by rank, as the
		 * exporting world sweeps by slot */
		GArray *fast;

		fast = g_array_new (FALSE, FALSE, sizeof (guint));
		for (i = 0; i < self->n_slots; i++)
		{
			DynBody *body;

			body = &self->bodies[i];
			if (body->used && body->ccd && body->shape != NULL && body_dynamic (body) && !body->sleeping)
				g_array_append_val (fast, i);
		}
		g_array_sort_with_data (fast, compare_slots_ranked, self);
		for (i = 0; i < fast->len; i++)
		{
			DynBody *body;
			guint slot;

			/* an earlier sweep may have changed nothing about these flags,
			 * but check as the plain loop does at its turn */
			slot = g_array_index (fast, guint, i);
			body = &self->bodies[slot];
			if (body->used && body->ccd && body->shape != NULL && body_dynamic (body) && !body->sleeping)
				ccd_body (self, slot);
		}
		g_array_unref (fast);
	}
	else
	{
		for (i = 0; i < self->n_slots; i++)
		{
			DynBody *body;

			body = &self->bodies[i];
			if (body->used && body->ccd && body->shape != NULL && body_dynamic (body) && !body->sleeping)
				ccd_body (self, i);
		}
	}

	PHASE (6);

	/* 7. Position iterations (NGS), then post_solve. */
	for (it = 0; it < st->position_iterations; it++)
	{
		for (i = 0; i < self->manifolds->len; i++)
		{
			LrgDynManifold *m;

			m = &g_array_index (self->manifolds, LrgDynManifold, MANIFOLD_AT (i));
			if (m->flags & LRG_DYN_MANIFOLD_ACTIVE)
				lrg_dyn_manifold_solve_position (m, st);
		}
		for (i = 0; i < active->len; i++)
		{
			LrgPhysicsConstraint *c;
			LrgPhysicsConstraintClass *klass;

			c = g_ptr_array_index (active, i);
			klass = LRG_PHYSICS_CONSTRAINT_GET_CLASS (c);
			if (klass->solve_position != NULL)
				klass->solve_position (c, g_array_index (ends, LrgSolverBody *, 2u * i),
				                       g_array_index (ends, LrgSolverBody *, 2u * i + 1u),
				                       dt, st->baumgarte);
		}
	}
	for (i = 0; i < active->len; i++)
	{
		LrgPhysicsConstraint *c;
		LrgPhysicsConstraintClass *klass;

		c = g_ptr_array_index (active, i);
		klass = LRG_PHYSICS_CONSTRAINT_GET_CLASS (c);
		if (klass->post_solve != NULL)
			klass->post_solve (c, g_array_index (ends, LrgSolverBody *, 2u * i),
			                   g_array_index (ends, LrgSolverBody *, 2u * i + 1u), dt);
	}
	g_array_unref (ends);
	if (G_UNLIKELY (self->bearing > 0))
		let_go_heavy (self);

	/* 8. Sleep, eviction, contact/sensor events. */
	update_sleep (self);
	evict_outside (self);
	queue_events (self);
	PHASE (7);
	self->in_substep = FALSE;
}

/* ==========================================================================
 * The 0.8 limit joint as a private LrgPhysicsConstraint
 *
 * Distance limits between two anchors and angle limits between two axes,
 * solved at velocity level with a Baumgarte bias and corrected once per
 * substep at position level, exactly as the 0.8 world did.
 * ========================================================================== */

#define DYN_TYPE_LIMIT_JOINT (dyn_limit_joint_get_type ())
G_DECLARE_FINAL_TYPE (DynLimitJoint, dyn_limit_joint, DYN, LIMIT_JOINT, LrgPhysicsConstraint)

struct _DynLimitJoint
{
	LrgPhysicsConstraint parent_instance;

	gfloat   anchor_a[3];
	gfloat   axis_a[3];
	gfloat   anchor_b[3];
	gfloat   axis_b[3];
	gfloat   linear_min;
	gfloat   linear_max;
	gfloat   angular_min;
	gfloat   angular_max;
	gboolean corrected;
};

G_DEFINE_FINAL_TYPE (DynLimitJoint, dyn_limit_joint, LRG_TYPE_PHYSICS_CONSTRAINT)

static void
lj_direction (const gfloat *delta,
              gfloat        distance,
              gfloat       *direction)
{
	if (distance > 1.0e-6f)
	{
		direction[0] = delta[0] / distance;
		direction[1] = delta[1] / distance;
		direction[2] = delta[2] / distance;
	}
	else
	{
		direction[0] = 1.0f;
		direction[1] = 0.0f;
		direction[2] = 0.0f;
	}
}

static void
lj_solve_linear (DynLimitJoint *j,
                 LrgSolverBody *a,
                 LrgSolverBody *b,
                 gfloat         dt)
{
	gfloat pa[3];
	gfloat pb[3];
	gfloat delta[3];
	gfloat direction[3];
	gfloat va[3];
	gfloat vb[3];
	gfloat distance;
	gfloat err;
	gfloat separation;
	gfloat inverse;
	gfloat bias;
	gfloat magnitude;
	gfloat impulse[3];
	gboolean closing;

	lrg_solver_body_local_to_world (a, j->anchor_a, pa);
	lrg_solver_body_local_to_world (b, j->anchor_b, pb);
	delta[0] = pb[0] - pa[0];
	delta[1] = pb[1] - pa[1];
	delta[2] = pb[2] - pa[2];
	distance = len3 (delta);
	if (distance > j->linear_max)
	{
		err = distance - j->linear_max;
		closing = TRUE;
	}
	else if (distance < j->linear_min)
	{
		err = j->linear_min - distance;
		closing = FALSE;
	}
	else
	{
		return;
	}
	lj_direction (delta, distance, direction);
	lrg_solver_body_get_point_velocity (a, pa, va);
	lrg_solver_body_get_point_velocity (b, pb, vb);
	vb[0] -= va[0];
	vb[1] -= va[1];
	vb[2] -= va[2];
	separation = dot3 (vb, direction);
	inverse = lrg_solver_body_get_effective_mass_inv (a, pa, direction) +
	          lrg_solver_body_get_effective_mass_inv (b, pb, direction);
	if (inverse <= 1.0e-8f)
		return;
	bias = DYN_LEGACY_BAUMGARTE * err / dt;
	if (closing)
		magnitude = (separation + bias) / inverse;
	else
		magnitude = (separation - bias) / inverse;
	impulse[0] = direction[0] * magnitude;
	impulse[1] = direction[1] * magnitude;
	impulse[2] = direction[2] * magnitude;
	lrg_solver_body_apply_impulse (a, impulse, pa);
	impulse[0] = -impulse[0];
	impulse[1] = -impulse[1];
	impulse[2] = -impulse[2];
	lrg_solver_body_apply_impulse (b, impulse, pb);
}

/* Angle error between the two world axes and the axis that reduces it. */
static gboolean
lj_axis_error (DynLimitJoint       *j,
               const LrgSolverBody *a,
               const LrgSolverBody *b,
               gfloat              *err_out,
               gfloat              *axis_out)
{
	gfloat wa[3];
	gfloat wb[3];
	gfloat cr[3];
	gfloat cosine;
	gfloat angle;
	gfloat length;
	gboolean tighten;

	lrg_solver_body_rotate_to_world (a, j->axis_a, wa);
	lrg_solver_body_rotate_to_world (b, j->axis_b, wb);
	cosine = clampf (dot3 (wa, wb), -1.0f, 1.0f);
	angle = acosf (cosine);
	if (angle > j->angular_max)
	{
		*err_out = angle - j->angular_max;
		tighten = TRUE;
	}
	else if (angle < j->angular_min)
	{
		*err_out = j->angular_min - angle;
		tighten = FALSE;
	}
	else
	{
		return FALSE;
	}
	cross3 (wa, wb, cr);
	length = len3 (cr);
	if (length < 1.0e-5f)
		return FALSE;
	axis_out[0] = cr[0] / length;
	axis_out[1] = cr[1] / length;
	axis_out[2] = cr[2] / length;
	if (!tighten)
	{
		axis_out[0] = -axis_out[0];
		axis_out[1] = -axis_out[1];
		axis_out[2] = -axis_out[2];
	}
	return TRUE;
}

static gfloat
lj_scalar_inv_inertia (const LrgSolverBody *body,
                       const gfloat        *axis)
{
	gfloat w[3];

	if (!(body->inv_mass > 0.0f))
		return 0.0f;
	lrg_solver_body_mul_inv_inertia (body, axis, w);
	return dot3 (w, axis);
}

static void
lj_solve_angular (DynLimitJoint *j,
                  LrgSolverBody *a,
                  LrgSolverBody *b,
                  gfloat         dt)
{
	gfloat axis[3];
	gfloat err;
	gfloat inverse;
	gfloat relative;
	gfloat magnitude;
	gfloat impulse[3];

	if (!lj_axis_error (j, a, b, &err, axis))
		return;
	relative = 0.0f;
	if (a->inv_mass > 0.0f)
		relative += dot3 (a->angular_velocity, axis);
	if (b->inv_mass > 0.0f)
		relative -= dot3 (b->angular_velocity, axis);
	inverse = lj_scalar_inv_inertia (a, axis) + lj_scalar_inv_inertia (b, axis);
	if (inverse <= 1.0e-8f)
		return;
	magnitude = (DYN_LEGACY_BAUMGARTE * err / dt - relative) / inverse;
	impulse[0] = axis[0] * magnitude;
	impulse[1] = axis[1] * magnitude;
	impulse[2] = axis[2] * magnitude;
	lrg_solver_body_apply_angular_impulse (a, impulse);
	impulse[0] = -impulse[0];
	impulse[1] = -impulse[1];
	impulse[2] = -impulse[2];
	lrg_solver_body_apply_angular_impulse (b, impulse);
}

static void
lj_rotate (LrgSolverBody *body,
           const gfloat  *axis,
           gfloat         angle)
{
	gfloat delta[4];
	gfloat next[4];
	gfloat half;

	if (!(body->inv_mass > 0.0f) || angle == 0.0f)
		return;
	half = sinf (angle * 0.5f);
	delta[0] = axis[0] * half;
	delta[1] = axis[1] * half;
	delta[2] = axis[2] * half;
	delta[3] = cosf (angle * 0.5f);
	lrg_dyn_quat_mul (delta, body->orientation, next);
	lrg_dyn_quat_normalize (next);
	copy4 (body->orientation, next);
	lrg_dyn_solver_body_update_inertia (body);
}

static void
dyn_limit_joint_setup (LrgPhysicsConstraint *c,
                       LrgSolverBody        *a,
                       LrgSolverBody        *b,
                       gfloat                dt)
{
	(void) a;
	(void) b;
	(void) dt;
	DYN_LIMIT_JOINT (c)->corrected = FALSE;
}

static gboolean
dyn_limit_joint_solve_velocity (LrgPhysicsConstraint *c,
                                LrgSolverBody        *a,
                                LrgSolverBody        *b,
                                gfloat                dt)
{
	DynLimitJoint *j;

	j = DYN_LIMIT_JOINT (c);
	lj_solve_linear (j, a, b, dt);
	lj_solve_angular (j, a, b, dt);
	return TRUE;
}

static gboolean
dyn_limit_joint_solve_position (LrgPhysicsConstraint *c,
                                LrgSolverBody        *a,
                                LrgSolverBody        *b,
                                gfloat                dt,
                                gfloat                baumgarte)
{
	DynLimitJoint *j;
	gfloat pa[3];
	gfloat pb[3];
	gfloat delta[3];
	gfloat direction[3];
	gfloat distance;
	gfloat err;
	gfloat ia;
	gfloat ib;
	gfloat inverse;
	gfloat axis[3];

	(void) dt;
	(void) baumgarte;
	j = DYN_LIMIT_JOINT (c);
	/* The 0.8 world corrected once per substep with its own factor. */
	if (j->corrected)
		return FALSE;
	j->corrected = TRUE;

	/* Linear: move the centres apart/together by their mass ratio. */
	lrg_solver_body_local_to_world (a, j->anchor_a, pa);
	lrg_solver_body_local_to_world (b, j->anchor_b, pb);
	delta[0] = pb[0] - pa[0];
	delta[1] = pb[1] - pa[1];
	delta[2] = pb[2] - pa[2];
	distance = len3 (delta);
	err = 0.0f;
	if (distance > j->linear_max)
		err = distance - j->linear_max;
	else if (distance < j->linear_min)
		err = distance - j->linear_min;
	if (fabsf (err) > DYN_LEGACY_SLOP)
	{
		lj_direction (delta, distance, direction);
		ia = a->inv_mass;
		ib = b->inv_mass;
		inverse = ia + ib;
		if (inverse > 1.0e-8f)
		{
			gfloat sign;
			gfloat corr;
			guint k;

			sign = (err > 0.0f) ? 1.0f : -1.0f;
			corr = (fabsf (err) - DYN_LEGACY_SLOP) * DYN_LEGACY_POSITION;
			for (k = 0; k < 3u; k++)
			{
				if (ia > 0.0f)
					a->position[k] += direction[k] * sign * corr * (ia / inverse);
				if (ib > 0.0f)
					b->position[k] -= direction[k] * sign * corr * (ib / inverse);
			}
		}
	}

	/* Angular: turn both axes toward the limit by their inertia ratio. */
	if (lj_axis_error (j, a, b, &err, axis))
	{
		ia = lj_scalar_inv_inertia (a, axis);
		ib = lj_scalar_inv_inertia (b, axis);
		inverse = ia + ib;
		if (inverse > 1.0e-8f)
		{
			lj_rotate (a, axis, err * DYN_LEGACY_POSITION * (ia / inverse));
			lj_rotate (b, axis, -err * DYN_LEGACY_POSITION * (ib / inverse));
		}
	}
	return TRUE;
}

static void
dyn_limit_joint_class_init (DynLimitJointClass *klass)
{
	LrgPhysicsConstraintClass *cclass;

	cclass = LRG_PHYSICS_CONSTRAINT_CLASS (klass);
	cclass->setup = dyn_limit_joint_setup;
	cclass->solve_velocity = dyn_limit_joint_solve_velocity;
	cclass->solve_position = dyn_limit_joint_solve_position;
}

static void
dyn_limit_joint_init (DynLimitJoint *self)
{
	(void) self;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_dynamics_world_finalize (GObject *object)
{
	LrgDynamicsWorld *self;
	guint i;

	self = LRG_DYNAMICS_WORLD (object);
	if (self->debug_time)
		g_printerr ("dynamics phases (ms): forces %.1f broadphase %.1f narrowphase %.1f islands %.1f "
		            "setup %.1f velocity %.1f integrate %.1f position+rest %.1f\n",
		            self->phase_us[0] / 1000.0, self->phase_us[1] / 1000.0, self->phase_us[2] / 1000.0,
		            self->phase_us[3] / 1000.0, self->phase_us[4] / 1000.0, self->phase_us[5] / 1000.0,
		            self->phase_us[6] / 1000.0, self->phase_us[7] / 1000.0);
	for (i = 0; i < self->constraints->len; i++)
		lrg_dyn_constraint_detach (g_ptr_array_index (self->constraints, i));
	g_ptr_array_unref (self->constraints);
	if (self->pair_destroy != NULL)
		self->pair_destroy (self->pair_data);
	g_clear_pointer (&self->borne, g_array_unref);
	g_clear_pointer (&self->bear_mass, g_array_unref);
	for (i = 0; i < self->n_slots; i++)
		if (self->bodies[i].used)
			release_body (self, &self->bodies[i]);
	g_free (self->bodies);
	g_free (self->island_active);
	g_array_unref (self->free_slots);
	g_array_unref (self->order_free);
	g_array_unref (self->solve_seq);
	g_array_unref (self->manifolds);
	g_array_unref (self->old_manifolds);
	g_array_unref (self->pairs);
	g_clear_pointer (&self->between, g_array_unref);
	g_array_unref (self->sensor_pairs);
	g_array_unref (self->old_sensor_pairs);
	g_array_unref (self->touching);
	g_array_unref (self->scratch);
	g_array_unref (self->events);
	g_array_unref (self->evicted);
	g_array_unref (self->planes);
	g_hash_table_unref (self->no_collide);
	g_clear_object (&self->broadphase);
	g_clear_object (&self->layers);
	g_clear_object (&self->solver);
	g_clear_object (&self->islands);
	g_clear_pointer (&self->coming, g_array_unref);
	g_clear_pointer (&self->watchers, g_array_unref);
	G_OBJECT_CLASS (lrg_dynamics_world_parent_class)->finalize (object);
}

static void
lrg_dynamics_world_class_init (LrgDynamicsWorldClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS (klass);
	object_class->finalize = lrg_dynamics_world_finalize;

	/**
	 * LrgDynamicsWorld::contact-added:
	 * @world: the world
	 * @contact: the new touching contact (A-to-B normal; valid during
	 *   the emission only)
	 *
	 * Two bodies started touching (a manifold got a penetrating point).
	 * Emitted after lrg_dynamics_world_step() finished all substeps, in
	 * pair order. Only computed while a handler is connected.
	 */
	world_signals[SIGNAL_CONTACT_ADDED] =
		g_signal_new ("contact-added", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 1,
		              LRG_TYPE_DYNAMICS_CONTACT | G_SIGNAL_TYPE_STATIC_SCOPE);

	/**
	 * LrgDynamicsWorld::contact-removed:
	 * @world: the world
	 * @body_a: first body id (the lower slot)
	 * @body_b: second body id
	 *
	 * Two bodies stopped touching (or one was evicted or removed). A
	 * pair that falls asleep while touching is not removed.
	 */
	world_signals[SIGNAL_CONTACT_REMOVED] =
		g_signal_new ("contact-removed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_UINT);

	/**
	 * LrgDynamicsWorld::sensor-entered:
	 * @world: the world
	 * @sensor: the sensor body id
	 * @other: the body that entered it
	 *
	 * A body started overlapping a sensor.
	 */
	world_signals[SIGNAL_SENSOR_ENTERED] =
		g_signal_new ("sensor-entered", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_UINT);

	/**
	 * LrgDynamicsWorld::sensor-exited:
	 * @world: the world
	 * @sensor: the sensor body id
	 * @other: the body that left it (or was evicted or removed)
	 *
	 * A body stopped overlapping a sensor.
	 */
	world_signals[SIGNAL_SENSOR_EXITED] =
		g_signal_new ("sensor-exited", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_UINT);

	/**
	 * LrgDynamicsWorld::pre-substep:
	 * @world: the world
	 * @dt: the substep length
	 *
	 * Emitted before each fixed substep. Handlers may apply forces, move
	 * kinematic bodies or add and remove bodies (a character controller
	 * or a buoyancy volume hooks in here).
	 */
	world_signals[SIGNAL_PRE_SUBSTEP] =
		g_signal_new ("pre-substep", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_FLOAT);

	/**
	 * LrgDynamicsWorld::post-substep:
	 * @world: the world
	 * @dt: the substep length
	 *
	 * Emitted after each fixed substep, before the queued contact and
	 * sensor signals of the step.
	 */
	world_signals[SIGNAL_POST_SUBSTEP] =
		g_signal_new ("post-substep", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_FLOAT);
}

static void
lrg_dynamics_world_init (LrgDynamicsWorld *self)
{
	self->fixed_dt = 1.0f / 60.0f;
	self->max_substeps = 4;
	/* Jolt-like: a body under 0.03 m/s (and rad/s) for half a second of
	 * 60 Hz substeps sleeps. */
	self->sleep_speed2 = 9.0e-4f;
	self->sleep_after = 30;
	self->free_slots = g_array_new (FALSE, FALSE, sizeof (guint));
	self->order_free = g_array_new (FALSE, FALSE, sizeof (guint));
	self->solve_seq = g_array_new (FALSE, FALSE, sizeof (guint));
	self->constraints = g_ptr_array_new_with_free_func (g_object_unref);
	self->manifolds = g_array_new (FALSE, FALSE, sizeof (LrgDynManifold));
	self->old_manifolds = g_array_new (FALSE, FALSE, sizeof (LrgDynManifold));
	self->pairs = g_array_new (FALSE, FALSE, sizeof (guint64));
	self->sensor_pairs = g_array_new (FALSE, FALSE, sizeof (guint64));
	self->old_sensor_pairs = g_array_new (FALSE, FALSE, sizeof (guint64));
	self->touching = g_array_new (FALSE, FALSE, sizeof (guint));
	self->scratch = g_array_new (FALSE, FALSE, sizeof (LrgContactManifold));
	self->events = g_array_new (FALSE, FALSE, sizeof (DynEvent));
	self->evicted = g_array_new (FALSE, FALSE, sizeof (guint));
	self->planes = g_array_new (FALSE, FALSE, sizeof (guint));
	self->no_collide = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	self->broadphase = lrg_broadphase_new ();
	self->solver = lrg_contact_solver_new ();
	self->islands = lrg_island_builder_new ();
	memset (&self->world_body, 0, sizeof (self->world_body));
	self->world_body.id = LRG_DYNAMICS_WORLD_BODY;
	self->world_body.orientation[3] = 1.0f;
	self->debug_match = (g_strcmp0 (g_getenv ("LRG_DYNAMICS_DEBUG"), "match") == 0);
	self->debug_time = (g_strcmp0 (g_getenv ("LRG_DYNAMICS_DEBUG"), "time") == 0);
}

/* ==========================================================================
 * World settings (0.8 API)
 * ========================================================================== */

LrgDynamicsWorld *
lrg_dynamics_world_new (void)
{
	return g_object_new (LRG_TYPE_DYNAMICS_WORLD, NULL);
}

gboolean
lrg_dynamics_world_set_gravity (LrgDynamicsWorld *self,
                                const gfloat     *gravity,
                                GError          **error)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (gravity != NULL, FALSE);
	if (!finite3 (gravity))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics gravity is not finite");
	copy3 (self->gravity, gravity);
	return TRUE;
}

gboolean
lrg_dynamics_world_set_step_limits (LrgDynamicsWorld *self,
                                    gfloat            fixed_dt,
                                    guint             max_substeps,
                                    GError          **error)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	if (!finite1 (fixed_dt) || fixed_dt <= 0.0f || fixed_dt > 0.1f)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID,
		                  "dynamics fixed step must be in (0, 0.1] seconds");
	if (max_substeps < 1 || max_substeps > LRG_DYNAMICS_MAX_SUBSTEPS)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID,
		                  "dynamics substep cap must be from 1 to %u", LRG_DYNAMICS_MAX_SUBSTEPS);
	self->fixed_dt = fixed_dt;
	self->max_substeps = max_substeps;
	return TRUE;
}

gboolean
lrg_dynamics_world_set_material (LrgDynamicsWorld *self,
                                 gfloat            restitution,
                                 gfloat            friction,
                                 GError          **error)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	if (!finite1 (restitution) || restitution < 0.0f || restitution > 1.0f)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics restitution must be in [0, 1]");
	if (!finite1 (friction) || friction < 0.0f)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics friction must be zero or positive");
	self->restitution = restitution;
	self->friction = friction;
	return TRUE;
}

void
lrg_dynamics_world_set_iterations (LrgDynamicsWorld *self,
                                   guint             iterations)
{
	g_return_if_fail (LRG_IS_DYNAMICS_WORLD (self));
	lrg_contact_solver_set_velocity_iterations (self->solver, CLAMP (iterations, 1u, 32u));
}

gboolean
lrg_dynamics_world_set_sleep (LrgDynamicsWorld *self,
                              gfloat            speed_squared,
                              guint             quiet_substeps,
                              GError          **error)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	if (!finite1 (speed_squared) || speed_squared < 0.0f)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics sleep speed must be zero or positive");
	if (quiet_substeps < 1)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics sleep needs at least one quiet substep");
	self->sleep_speed2 = speed_squared;
	self->sleep_after = quiet_substeps;
	return TRUE;
}

gboolean
lrg_dynamics_world_set_bounds (LrgDynamicsWorld *self,
                               const gfloat     *minimum,
                               const gfloat     *maximum,
                               GError          **error)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (minimum != NULL && maximum != NULL, FALSE);
	if (!finite3 (minimum) || !finite3 (maximum) ||
	    !(minimum[0] < maximum[0]) || !(minimum[1] < maximum[1]) || !(minimum[2] < maximum[2]))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID,
		                  "dynamics bounds need a positive finite extent on each axis");
	copy3 (self->bounds_min, minimum);
	copy3 (self->bounds_max, maximum);
	self->has_bounds = TRUE;
	return TRUE;
}

/* ==========================================================================
 * Adding bodies (0.8 primitives)
 * ========================================================================== */

static gboolean
mass_accepted (LrgDynamicsBodyKind   kind,
               gfloat                mass,
               GError              **error)
{
	if (kind != LRG_DYNAMICS_BODY_DYNAMIC && kind != LRG_DYNAMICS_BODY_KINEMATIC &&
	    kind != LRG_DYNAMICS_BODY_STATIC)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID,
		                  "dynamics body kind is not dynamic, kinematic or static");
	if (!finite1 (mass) || mass < 0.0f || (kind == LRG_DYNAMICS_BODY_DYNAMIC && !(mass > 0.0f)))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID,
		                  "dynamics body mass must be finite and positive when dynamic");
	return TRUE;
}

/* The rotation that turns local +Y onto the unit vector @to. */
static void
quat_from_y (const gfloat *to,
             gfloat       *q)
{
	gfloat c;
	gfloat axis[3];
	gfloat up[3];

	up[0] = 0.0f;
	up[1] = 1.0f;
	up[2] = 0.0f;
	c = dot3 (up, to);
	if (c < -0.99999f)
	{
		q[0] = 1.0f;
		q[1] = 0.0f;
		q[2] = 0.0f;
		q[3] = 0.0f;
		return;
	}
	cross3 (up, to, axis);
	q[0] = axis[0];
	q[1] = axis[1];
	q[2] = axis[2];
	q[3] = 1.0f + c;
	lrg_dyn_quat_normalize (q);
}

static gboolean
check_capacity (LrgDynamicsWorld  *self,
                GError           **error)
{
	if (self->free_slots->len == 0 && self->n_slots >= DYN_SLOT_MASK)
		return dyn_error (error, LRG_DYNAMICS_ERROR_CAPACITY,
		                  "dynamics world already has %u bodies", DYN_SLOT_MASK);
	return TRUE;
}

static void
store_isotropic (DynBody *body,
                 gfloat   mass,
                 gfloat   radius)
{
	gfloat inertia;

	body->mass = mass;
	if (body->kind != LRG_DYNAMICS_BODY_DYNAMIC)
		return;
	inertia = 0.4f * mass * radius * radius;
	memset (body->inertia_local, 0, sizeof (body->inertia_local));
	body->inertia_local[0] = inertia;
	body->inertia_local[4] = inertia;
	body->inertia_local[8] = inertia;
}

gboolean
lrg_dynamics_world_add_sphere (LrgDynamicsWorld     *self,
                               LrgDynamicsBodyKind   kind,
                               gfloat                mass,
                               gfloat                radius,
                               const gfloat         *position,
                               const gfloat         *orientation,
                               guint                *body_id,
                               GError              **error)
{
	gfloat q[4];
	guint slot;
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (position != NULL, FALSE);
	g_return_val_if_fail (body_id != NULL, FALSE);
	if (!mass_accepted (kind, mass, error))
		return FALSE;
	if (!finite1 (radius) || !(radius > 0.0f) || !finite3 (position))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID,
		                  "dynamics sphere radius and position must be finite and the radius positive");
	if (!read_orientation (orientation, q, error) || !check_capacity (self, error))
		return FALSE;
	slot = alloc_slot (self);
	body = init_body (self, slot, kind, DYN_SHAPE_SPHERE, q);
	body->radius = radius;
	body->inner_radius = radius;
	body->shape = lrg_physics_shape_new_sphere (radius);
	store_isotropic (body, mass, radius);
	copy3 (body->sb.position, position);
	finish_body (self, body);
	*body_id = body_id_of (self, slot);
	return TRUE;
}

gboolean
lrg_dynamics_world_add_plane (LrgDynamicsWorld *self,
                              const gfloat     *normal,
                              gfloat            offset,
                              guint            *body_id,
                              GError          **error)
{
	guint slot;
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (normal != NULL, FALSE);
	g_return_val_if_fail (body_id != NULL, FALSE);
	if (!finite3 (normal) || !finite1 (offset))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics plane normal and offset must be finite");
	if (fabsf (len3 (normal) - 1.0f) > 1.0e-4f)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics plane normal must already have length 1");
	if (!check_capacity (self, error))
		return FALSE;
	slot = alloc_slot (self);
	body = init_body (self, slot, LRG_DYNAMICS_BODY_STATIC, DYN_SHAPE_PLANE, NULL);
	body->is_plane = TRUE;
	copy3 (body->plane_normal, normal);
	body->plane_offset = offset;
	body->shape = lrg_physics_shape_new_plane (normal, offset);
	finish_body (self, body);
	*body_id = body_id_of (self, slot);
	return TRUE;
}

gboolean
lrg_dynamics_world_add_sphyl (LrgDynamicsWorld     *self,
                              LrgDynamicsBodyKind   kind,
                              gfloat                mass,
                              gfloat                radius,
                              gfloat                half_length,
                              const gfloat         *axis,
                              const gfloat         *position,
                              const gfloat         *orientation,
                              guint                *body_id,
                              GError              **error)
{
	gfloat q[4];
	guint slot;
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (axis != NULL && position != NULL && body_id != NULL, FALSE);
	if (!mass_accepted (kind, mass, error))
		return FALSE;
	if (!finite1 (radius) || !(radius > 0.0f) || !finite1 (half_length) || half_length < 0.0f ||
	    !finite3 (position) || !finite3 (axis))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID,
		                  "dynamics sphyl radius, half-length, axis and position must be finite");
	if (fabsf (len3 (axis) - 1.0f) > 1.0e-4f)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics sphyl axis must already have length 1");
	if (!read_orientation (orientation, q, error) || !check_capacity (self, error))
		return FALSE;
	slot = alloc_slot (self);
	body = init_body (self, slot, kind, DYN_SHAPE_SPHYL, q);
	body->radius = radius;
	body->inner_radius = radius;
	body->half_length = half_length;
	copy3 (body->axis, axis);
	/* The shape library's capsule runs along local +Y; turn it onto the
	 * caller's axis. A zero half-length is a sphere. */
	if (half_length > 0.0f)
		body->shape = lrg_physics_shape_new_capsule (radius, half_length);
	else
		body->shape = lrg_physics_shape_new_sphere (radius);
	quat_from_y (axis, body->shape_rot);
	store_isotropic (body, mass, radius);
	copy3 (body->sb.position, position);
	finish_body (self, body);
	*body_id = body_id_of (self, slot);
	return TRUE;
}

gboolean
lrg_dynamics_world_add_inertial (LrgDynamicsWorld *self,
                                 gfloat            mass,
                                 const gfloat     *inertia_diagonal,
                                 const gfloat     *position,
                                 const gfloat     *orientation,
                                 guint            *body_id,
                                 GError          **error)
{
	gfloat q[4];
	guint slot;
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (inertia_diagonal != NULL && position != NULL && body_id != NULL, FALSE);
	if (!finite1 (mass) || !(mass > 0.0f) || !finite3 (position))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID,
		                  "dynamics contactless mass and position must be finite and the mass positive");
	if (!finite3 (inertia_diagonal) || !(inertia_diagonal[0] > 0.0f) ||
	    !(inertia_diagonal[1] > 0.0f) || !(inertia_diagonal[2] > 0.0f))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID,
		                  "dynamics contactless inertia diagonal must be finite and positive");
	if (!read_orientation (orientation, q, error) || !check_capacity (self, error))
		return FALSE;
	slot = alloc_slot (self);
	body = init_body (self, slot, LRG_DYNAMICS_BODY_DYNAMIC, DYN_SHAPE_INERTIAL, q);
	body->mass = mass;
	memset (body->inertia_local, 0, sizeof (body->inertia_local));
	body->inertia_local[0] = inertia_diagonal[0];
	body->inertia_local[4] = inertia_diagonal[1];
	body->inertia_local[8] = inertia_diagonal[2];
	copy3 (body->sb.position, position);
	finish_body (self, body);
	*body_id = body_id_of (self, slot);
	return TRUE;
}

gboolean
lrg_dynamics_world_set_box_inertia (LrgDynamicsWorld *self,
                                    guint             body_id,
                                    gfloat            half_x,
                                    gfloat            half_y,
                                    gfloat            half_z,
                                    GError          **error)
{
	DynBody *body;
	gfloat m;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = alive_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (body->skind != DYN_SHAPE_SPHERE || body->kind != LRG_DYNAMICS_BODY_DYNAMIC || !(body->mass > 0.0f))
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics box inertia requires a dynamic sphere");
	if (!finite1 (half_x) || !finite1 (half_y) || !finite1 (half_z) ||
	    !(half_x > 0.0f) || !(half_y > 0.0f) || !(half_z > 0.0f))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics box half extents must be finite and positive");
	m = body->mass;
	set_inertia_diagonal (body,
	                      m / 12.0f * (half_y * half_y + half_z * half_z),
	                      m / 12.0f * (half_x * half_x + half_z * half_z),
	                      m / 12.0f * (half_x * half_x + half_y * half_y));
	return TRUE;
}

gboolean
lrg_dynamics_world_set_inertia_diagonal (LrgDynamicsWorld *self,
                                         guint             body_id,
                                         gfloat            ixx,
                                         gfloat            iyy,
                                         gfloat            izz,
                                         GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = alive_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (body->kind != LRG_DYNAMICS_BODY_DYNAMIC || !(body->mass > 0.0f))
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics inertia diagonal requires a dynamic body");
	if (!finite1 (ixx) || !finite1 (iyy) || !finite1 (izz) || !(ixx > 0.0f) || !(iyy > 0.0f) || !(izz > 0.0f))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics inertia diagonal must be finite and positive");
	set_inertia_diagonal (body, ixx, iyy, izz);
	return TRUE;
}

gboolean
lrg_dynamics_world_get_inertia (LrgDynamicsWorld *self,
                                guint             body_id,
                                gfloat           *inertia,
                                GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (inertia != NULL, FALSE);
	body = solid_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	inertia[0] = body->inertia_local[0];
	inertia[1] = body->inertia_local[4];
	inertia[2] = body->inertia_local[8];
	return TRUE;
}

/* ==========================================================================
 * Pose and velocity (0.8 API)
 * ========================================================================== */

/* Teleport: the new pose also becomes the interpolation start. */
static void
teleport (LrgDynamicsWorld *self,
          DynBody          *body,
          const gfloat     *origin,
          const gfloat     *orientation)
{
	copy4 (body->sb.orientation, orientation);
	set_origin (body, origin);
	lrg_dyn_solver_body_update_inertia (&body->sb);
	copy3 (body->prev_origin, origin);
	copy4 (body->prev_orientation, orientation);
	if (body->shape != NULL && !body->is_plane && body->alive)
		sync_proxy (self, body, 0.0f);
}

gboolean
lrg_dynamics_world_set_pose (LrgDynamicsWorld *self,
                             guint             body_id,
                             const gfloat     *position,
                             const gfloat     *orientation,
                             GError          **error)
{
	DynBody *body;
	gfloat q[4];

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (position != NULL && orientation != NULL, FALSE);
	body = alive_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (!finite3 (position))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics pose is not finite");
	if (!read_orientation (orientation, q, error))
		return FALSE;
	teleport (self, body, position, q);
	if (!body->frozen)
		wake_body (self, body);
	if (body->kind != LRG_DYNAMICS_BODY_DYNAMIC)
		wake_neighbours (self, slot_index (self, body));
	return TRUE;
}

void
lrg_dyn_shift_body (LrgDynamicsWorld *self,
                    guint             body_id,
                    const gfloat     *by)
{
	DynBody *body = alive_known (self, body_id, NULL);
	guint    k;

	if (body == NULL || body->kind != LRG_DYNAMICS_BODY_DYNAMIC || !finite3 (by))
		return;
	for (k = 0; k < 3u; k++)
		body->sb.position[k] += by[k];
}

gboolean
lrg_dynamics_world_get_position (LrgDynamicsWorld *self,
                                 guint             body_id,
                                 gfloat           *position,
                                 GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (position != NULL, FALSE);
	body = solid_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	body_origin (body, position);
	return TRUE;
}

gboolean
lrg_dynamics_world_get_orientation (LrgDynamicsWorld *self,
                                    guint             body_id,
                                    gfloat           *orientation,
                                    GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (orientation != NULL, FALSE);
	body = solid_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	copy4 (orientation, body->sb.orientation);
	return TRUE;
}

gboolean
lrg_dynamics_world_get_linear_velocity (LrgDynamicsWorld *self,
                                        guint             body_id,
                                        gfloat           *velocity,
                                        GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (velocity != NULL, FALSE);
	body = solid_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	copy3 (velocity, body->sb.linear_velocity);
	return TRUE;
}

gboolean
lrg_dynamics_world_get_angular_velocity (LrgDynamicsWorld *self,
                                         guint             body_id,
                                         gfloat           *velocity,
                                         GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (velocity != NULL, FALSE);
	body = solid_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	copy3 (velocity, body->sb.angular_velocity);
	return TRUE;
}

/* A body whose velocity the caller may write. */
static DynBody *
movable_known (LrgDynamicsWorld  *self,
               guint              body_id,
               const gfloat      *vector,
               const gchar       *what,
               GError           **error)
{
	DynBody *body;

	body = alive_known (self, body_id, error);
	if (body == NULL)
		return NULL;
	if (body->frozen || body->kind == LRG_DYNAMICS_BODY_STATIC)
	{
		dyn_error (error, LRG_DYNAMICS_ERROR_STATE,
		           "dynamics %s requires an unfrozen dynamic or kinematic body", what);
		return NULL;
	}
	if (!finite3 (vector))
	{
		dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics %s is not finite", what);
		return NULL;
	}
	return body;
}

/* A dynamic, unfrozen body forces and impulses may act on. */
static DynBody *
pushable_known (LrgDynamicsWorld  *self,
                guint              body_id,
                const gfloat      *vector,
                const gchar       *what,
                GError           **error)
{
	DynBody *body;

	body = alive_known (self, body_id, error);
	if (body == NULL)
		return NULL;
	if (body->frozen || body->kind != LRG_DYNAMICS_BODY_DYNAMIC)
	{
		dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics %s requires an unfrozen dynamic body", what);
		return NULL;
	}
	if (!finite3 (vector))
	{
		dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics %s is not finite", what);
		return NULL;
	}
	return body;
}

gboolean
lrg_dynamics_world_set_linear_velocity (LrgDynamicsWorld *self,
                                        guint             body_id,
                                        const gfloat     *velocity,
                                        GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (velocity != NULL, FALSE);
	body = movable_known (self, body_id, velocity, "velocity", error);
	if (body == NULL)
		return FALSE;
	copy3 (body->sb.linear_velocity, velocity);
	wake_body (self, body);
	return TRUE;
}

gboolean
lrg_dynamics_world_set_angular_velocity (LrgDynamicsWorld *self,
                                         guint             body_id,
                                         const gfloat     *velocity,
                                         GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (velocity != NULL, FALSE);
	body = movable_known (self, body_id, velocity, "angular velocity", error);
	if (body == NULL)
		return FALSE;
	copy3 (body->sb.angular_velocity, velocity);
	wake_body (self, body);
	return TRUE;
}

gboolean
lrg_dynamics_world_apply_force (LrgDynamicsWorld *self,
                                guint             body_id,
                                const gfloat     *force,
                                GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (force != NULL, FALSE);
	body = pushable_known (self, body_id, force, "force", error);
	if (body == NULL)
		return FALSE;
	wake_body (self, body);
	body->force[0] += force[0];
	body->force[1] += force[1];
	body->force[2] += force[2];
	return TRUE;
}

gboolean
lrg_dynamics_world_apply_torque (LrgDynamicsWorld *self,
                                 guint             body_id,
                                 const gfloat     *torque,
                                 GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (torque != NULL, FALSE);
	body = pushable_known (self, body_id, torque, "torque", error);
	if (body == NULL)
		return FALSE;
	wake_body (self, body);
	body->torque[0] += torque[0];
	body->torque[1] += torque[1];
	body->torque[2] += torque[2];
	return TRUE;
}

gboolean
lrg_dynamics_world_apply_force_at_point (LrgDynamicsWorld *self,
                                         guint             body_id,
                                         const gfloat     *force,
                                         const gfloat     *point,
                                         GError          **error)
{
	DynBody *body;
	gfloat r[3];
	gfloat t[3];

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (force != NULL && point != NULL, FALSE);
	body = pushable_known (self, body_id, force, "force", error);
	if (body == NULL)
		return FALSE;
	if (!finite3 (point))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics force point is not finite");
	wake_body (self, body);
	r[0] = point[0] - body->sb.position[0];
	r[1] = point[1] - body->sb.position[1];
	r[2] = point[2] - body->sb.position[2];
	cross3 (r, force, t);
	body->force[0] += force[0];
	body->force[1] += force[1];
	body->force[2] += force[2];
	body->torque[0] += t[0];
	body->torque[1] += t[1];
	body->torque[2] += t[2];
	return TRUE;
}

gboolean
lrg_dynamics_world_apply_impulse (LrgDynamicsWorld *self,
                                  guint             body_id,
                                  const gfloat     *impulse,
                                  const gfloat     *point,
                                  GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (impulse != NULL, FALSE);
	body = pushable_known (self, body_id, impulse, "impulse", error);
	if (body == NULL)
		return FALSE;
	if (point != NULL && !finite3 (point))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics impulse point is not finite");
	wake_body (self, body);
	lrg_solver_body_apply_impulse (&body->sb, impulse, point);
	return TRUE;
}

gboolean
lrg_dynamics_world_apply_angular_impulse (LrgDynamicsWorld *self,
                                          guint             body_id,
                                          const gfloat     *impulse,
                                          GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (impulse != NULL, FALSE);
	body = pushable_known (self, body_id, impulse, "angular impulse", error);
	if (body == NULL)
		return FALSE;
	wake_body (self, body);
	lrg_solver_body_apply_angular_impulse (&body->sb, impulse);
	return TRUE;
}

gboolean
lrg_dynamics_world_set_frozen (LrgDynamicsWorld *self,
                               guint             body_id,
                               gboolean          frozen,
                               GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = solid_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	body->frozen = frozen ? TRUE : FALSE;
	refresh_mass (body);
	sync_flags (self, body);
	return TRUE;
}

gboolean
lrg_dynamics_world_get_sleeping (LrgDynamicsWorld *self,
                                 guint             body_id,
                                 gboolean         *sleeping,
                                 GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (sleeping != NULL, FALSE);
	body = solid_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	*sleeping = body->sleeping;
	return TRUE;
}

gboolean
lrg_dyn_get_body_rest (LrgDynamicsWorld *self,
                       guint             body_id,
                       guint            *quiet,
                       gboolean         *sleeping,
                       gboolean         *frozen)
{
	DynBody *body = solid_known (self, body_id, NULL);

	if (body == NULL)
		return FALSE;
	*quiet = body->quiet;
	*sleeping = body->sleeping;
	*frozen = body->frozen;
	return TRUE;
}

gboolean
lrg_dyn_set_body_rest (LrgDynamicsWorld *self,
                       guint             body_id,
                       guint             quiet,
                       gboolean          sleeping,
                       gboolean          frozen)
{
	DynBody *body = solid_known (self, body_id, NULL);

	if (body == NULL)
		return FALSE;
	if (frozen != body->frozen)
		lrg_dynamics_world_set_frozen (self, body_id, frozen, NULL);
	body->quiet = quiet;
	if (sleeping && !body->sleeping && body->kind == LRG_DYNAMICS_BODY_DYNAMIC)
	{
		/* asleep alone (its island's other members restore themselves) */
		body->sleep_group = ++self->next_sleep_group;
		if (body->sleep_group == 0)
			body->sleep_group = ++self->next_sleep_group;
		body->sleeping = TRUE;
		memset (body->sb.linear_velocity, 0, sizeof (body->sb.linear_velocity));
		memset (body->sb.angular_velocity, 0, sizeof (body->sb.angular_velocity));
		sync_flags (self, body);
	}
	return TRUE;
}

/* --- exact pose (0.18.0, destruction snapshots) ---------------------------
 * The public pose is the body's origin and a quaternion that every setter
 * normalises: origin = centre of mass - R * com_local on the way out,
 * centre of mass = origin + R * com_local on the way in. Neither round
 * trip is exact in floats (a quaternion that is already normalised can
 * change by an ulp when divided by its computed length, and (p - r) + r
 * need not be p), so a body rebuilt from its public pose can sit one ulp
 * beside the body it was saved from. That is invisible, but it is another
 * state: a checksum over it differs and the two simulations part.
 * These two copy the stored values themselves. */

gboolean
lrg_dyn_get_body_exact_pose (LrgDynamicsWorld *self,
                             guint             body_id,
                             gfloat           *center,
                             gfloat           *orientation)
{
	DynBody *body = solid_known (self, body_id, NULL);

	if (body == NULL)
		return FALSE;
	copy3 (center, body->sb.position);
	copy4 (orientation, body->sb.orientation);
	return TRUE;
}

gboolean
lrg_dyn_set_body_exact_pose (LrgDynamicsWorld *self,
                             guint             body_id,
                             const gfloat     *center,
                             const gfloat     *orientation)
{
	DynBody *body = solid_known (self, body_id, NULL);
	gfloat   origin[3];
	gfloat   length2;

	if (body == NULL || !body->alive)
		return FALSE;
	/* the values may come from a snapshot off the network: finite, and a
	 * quaternion that is a rotation up to rounding (not re-normalised:
	 * that is the point) */
	if (!finite3 (center) || !finite1 (orientation[0]) || !finite1 (orientation[1]) ||
	    !finite1 (orientation[2]) || !finite1 (orientation[3]))
		return FALSE;
	length2 = orientation[0] * orientation[0] + orientation[1] * orientation[1] +
	          orientation[2] * orientation[2] + orientation[3] * orientation[3];
	if (!(length2 > 0.999f && length2 < 1.001f))
		return FALSE;

	copy3 (body->sb.position, center);
	copy4 (body->sb.orientation, orientation);
	lrg_dyn_solver_body_update_inertia (&body->sb);
	/* as a teleport does: no interpolation or sweep from the old pose.
	 * Unlike set_pose() nobody is woken: the body's rest is restored by
	 * lrg_dyn_set_body_rest() */
	body_origin (body, origin);
	copy3 (body->prev_origin, origin);
	copy4 (body->prev_orientation, orientation);
	if (body->shape != NULL && !body->is_plane)
		sync_proxy (self, body, 0.0f);
	return TRUE;
}

/* --- contact state (0.18.1, destruction snapshots) ------------------------
 * What the next substep reads that poses, velocities and rest do not
 * rebuild. A body made again from its exact pose (above) in another world
 * is the same body; the pile it lies in is not the same pile:
 *
 * - the persistent manifolds of its pairs: the points the narrowphase
 *   matches new points against, the impulses the solver warm-starts
 *   with, the relative pose the body pair cache compares to decide
 *   whether to collide the pair again at all, the friction and
 *   restitution mixed when the manifold was first made;
 * - which body of a pair is A. It is the body in the lower slot, and
 *   collide (a, b) and collide (b, a) agree only up to rounding;
 * - the order the solver visits the manifolds in (Gauss-Seidel: each row
 *   sees the impulses of the rows before it) and the order the pairs are
 *   narrowphased in (a pair can wake a sleeper, which decides whether a
 *   later pair is looked at this substep). Both are slot order;
 * - which slot the next new body gets (the LIFO free list): slots decide
 *   the two points above for every body made later;
 * - sleep groups: the bodies that fell asleep as one island wake as one;
 * - the box the broadphase holds for a body that no longer moves (it is
 *   the box of its last moving substep, not of where it came to lie);
 * - the remainder of the fixed-step clock.
 *
 * lrg_dyn_save_contact_state() writes all of that for a list of bodies,
 * lrg_dyn_load_contact_state() puts it into another world for that
 * world's bodies of the same list. Slots are not copied (ids are the
 * caller's handles and stay); instead every body has a rank, the pipeline
 * orders by rank wherever it ordered by slot, and the importing world
 * hands new bodies ranks the way the exporting world hands out slots.
 * A world that never imports has rank == slot and takes none of the
 * extra paths: it computes exactly what it computed before.
 *
 * Not carried (documented in docs/modules/physics/dynamics.org):
 * constraint warm starts, sensor overlaps, forces applied since the last
 * step, the previous pose render interpolation reads, queued events.
 *
 *   magic "LRCS" (u32), version (u32)
 *   world:  step remainder (f32), sleep group counter (u32),
 *           rank counter (u32), free ranks (u32 count, u32 each, LIFO)
 *   bodies: count (u32), then per listed body its rank (u32), sleep
 *           group (u32, 0 awake), has-box (u8), box min and max (6 f32)
 *   manifolds: count (u32), then per manifold with a listed body
 *           two body references, flags, kind, point count, sub shapes
 *           (5 u32), normal (3 f32), friction, restitution, closing
 *           speed (3 f32), cacheable (u8), cached relative position
 *           (3 f32) and rotation (4 f32), normal in A's frame (3 f32),
 *           tangent impulses (2 f32), twist impulse (f32), then per
 *           point: point on A and on B in each body's frame and in the
 *           world (12 f32), depth (f32), feature (u32), normal impulse
 *           (f32)
 *   a body reference is a kind (u8): 0 = listed, then its index (u32);
 *           1 = named by its state, 2 = named by the caller, then the
 *           name (u64) and the body's rank (u32)
 * All little-endian. */

#define CS_MAGIC       (0x5343524cu)   /* "LRCS" */
#define CS_VERSION     (1u)
#define CS_REF_LISTED  (0u)
#define CS_REF_STATE   (1u)
#define CS_REF_NAMED   (2u)
#define CS_FLAGS       (LRG_DYN_MANIFOLD_SENSOR | LRG_DYN_MANIFOLD_TOUCHING | LRG_DYN_MANIFOLD_ACTIVE | LRG_DYN_MANIFOLD_SLIDING | LRG_DYN_MANIFOLD_PAIR)

static void
cs_put_u8 (GByteArray *out,
           guint8      value)
{
	g_byte_array_append (out, &value, 1);
}

static void
cs_put_u32 (GByteArray *out,
            guint32     value)
{
	guint32 le;

	le = GUINT32_TO_LE (value);
	g_byte_array_append (out, (const guint8 *) &le, 4);
}

static void
cs_put_u64 (GByteArray *out,
            guint64     value)
{
	guint64 le;

	le = GUINT64_TO_LE (value);
	g_byte_array_append (out, (const guint8 *) &le, 8);
}

/* a float as its bits: the point is that not one of them changes */
static void
cs_put_f32 (GByteArray *out,
            gfloat      value)
{
	guint32 bits;

	memcpy (&bits, &value, 4);
	cs_put_u32 (out, bits);
}

static void
cs_put_vec (GByteArray   *out,
            const gfloat *v,
            guint         n)
{
	guint i;

	for (i = 0; i < n; i++)
		cs_put_f32 (out, v[i]);
}

/* a reader that never runs past its bytes: after a short read every
 * value is 0 and ok is FALSE */
typedef struct
{
	const guint8 *p;
	gsize         left;
	gboolean      ok;
} CsReader;

static gboolean
cs_take (CsReader *r,
         gpointer  out,
         gsize     n)
{
	if (!r->ok || r->left < n)
	{
		r->ok = FALSE;
		memset (out, 0, n);
		return FALSE;
	}
	memcpy (out, r->p, n);
	r->p += n;
	r->left -= n;
	return TRUE;
}

static guint8
cs_get_u8 (CsReader *r)
{
	guint8 v;

	cs_take (r, &v, 1);
	return v;
}

static guint32
cs_get_u32 (CsReader *r)
{
	guint32 v;

	cs_take (r, &v, 4);
	return GUINT32_FROM_LE (v);
}

static guint64
cs_get_u64 (CsReader *r)
{
	guint64 v;

	cs_take (r, &v, 8);
	return GUINT64_FROM_LE (v);
}

/* a float that must be finite */
static gfloat
cs_get_f32 (CsReader *r)
{
	guint32 bits;
	gfloat v;

	bits = cs_get_u32 (r);
	memcpy (&v, &bits, 4);
	if (!finite1 (v))
	{
		r->ok = FALSE;
		return 0.0f;
	}
	return v;
}

static void
cs_get_vec (CsReader *r,
            gfloat   *v,
            guint     n)
{
	guint i;

	for (i = 0; i < n; i++)
		v[i] = cs_get_f32 (r);
}

static guint64
cs_hash (guint64       h,
         gconstpointer data,
         gsize         n)
{
	const guint8 *bytes;
	gsize i;

	bytes = (const guint8 *) data;
	for (i = 0; i < n; i++)
	{
		h ^= bytes[i];
		h *= G_GUINT64_CONSTANT (0x100000001b3);
	}
	return h;
}

/* The name of a body by what it is and where it is: kind, primitive
 * shape numbers, mass, the stored pose and both velocities, bit for bit
 * (FNV-1a 64, never 0). Two worlds in step hold the same body under the
 * same name; a body that is elsewhere on the other side is not found,
 * and that is the right answer: its contacts are not the ones saved. */
static guint64
cs_state_name (const DynBody *body)
{
	guint64 h;
	guint32 word;
	guint k;
	gfloat f[20];

	h = G_GUINT64_CONSTANT (0xcbf29ce484222325);
	word = GUINT32_TO_LE ((guint32) body->kind | ((guint32) body->skind << 8) |
	                      (body->is_plane ? (1u << 16) : 0u));
	h = cs_hash (h, &word, 4);
	copy3 (f, body->sb.position);
	copy4 (f + 3, body->sb.orientation);
	copy3 (f + 7, body->sb.linear_velocity);
	copy3 (f + 10, body->sb.angular_velocity);
	copy3 (f + 13, body->plane_normal);
	f[16] = body->plane_offset;
	f[17] = body->radius;
	f[18] = body->half_length;
	f[19] = body->mass;
	for (k = 0; k < 20u; k++)
	{
		memcpy (&word, &f[k], 4);
		word = GUINT32_TO_LE (word);
		h = cs_hash (h, &word, 4);
	}
	return (h != 0) ? h : 1;
}

static guint
cs_rank_of (const LrgDynamicsWorld *self,
            guint                   slot)
{
	return self->ordered ? self->bodies[slot].order : slot;
}

/* Slot -> index in the caller's list (G_MAXUINT: not listed), or NULL
 * when an id is unknown or listed twice. */
static guint *
cs_index_list (LrgDynamicsWorld *self,
               const guint      *bodies,
               guint             n_bodies)
{
	guint *index_of;
	guint i;

	index_of = g_new (guint, MAX (self->n_slots, 1u));
	for (i = 0; i < self->n_slots; i++)
		index_of[i] = G_MAXUINT;
	for (i = 0; i < n_bodies; i++)
	{
		guint slot;

		slot = slot_of (self, bodies[i]);
		if (slot == DYN_NO_SLOT || index_of[slot] != G_MAXUINT)
		{
			g_free (index_of);
			return NULL;
		}
		index_of[slot] = i;
	}
	return index_of;
}

static void
cs_put_ref (LrgDynamicsWorld      *self,
            const guint           *index_of,
            guint                  slot,
            LrgDynPartnerNameFunc  name,
            gpointer               user_data,
            GByteArray            *out)
{
	guint64 named;

	if (index_of[slot] != G_MAXUINT)
	{
		cs_put_u8 (out, CS_REF_LISTED);
		cs_put_u32 (out, index_of[slot]);
		return;
	}
	named = (name != NULL) ? name (self, body_id_of (self, slot), user_data) : 0;
	if (named != 0)
	{
		cs_put_u8 (out, CS_REF_NAMED);
		cs_put_u64 (out, named);
	}
	else
	{
		cs_put_u8 (out, CS_REF_STATE);
		cs_put_u64 (out, cs_state_name (&self->bodies[slot]));
	}
	cs_put_u32 (out, cs_rank_of (self, slot));
}

gboolean
lrg_dyn_save_contact_state (LrgDynamicsWorld      *self,
                            const guint           *bodies,
                            guint                  n_bodies,
                            LrgDynPartnerNameFunc  name,
                            gpointer               user_data,
                            GByteArray            *out)
{
	g_autofree guint *index_of = NULL;
	g_autoptr(GArray) sequence = NULL;
	const GArray *free_ranks;
	guint n_manifolds;
	guint i;
	guint k;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (bodies != NULL || n_bodies == 0, FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	index_of = cs_index_list (self, bodies, n_bodies);
	if (index_of == NULL)
		return FALSE;

	cs_put_u32 (out, CS_MAGIC);
	cs_put_u32 (out, CS_VERSION);

	/* the world: clock remainder, the counters and the free list new
	 * bodies will be ranked from (this world's own slots while it never
	 * imported) */
	cs_put_f32 (out, self->accumulator);
	cs_put_u32 (out, self->next_sleep_group);
	cs_put_u32 (out, self->ordered ? self->order_next : self->n_slots);
	free_ranks = self->ordered ? self->order_free : self->free_slots;
	cs_put_u32 (out, free_ranks->len);
	for (i = 0; i < free_ranks->len; i++)
		cs_put_u32 (out, g_array_index (free_ranks, guint, i));

	/* the listed bodies */
	cs_put_u32 (out, n_bodies);
	for (i = 0; i < n_bodies; i++)
	{
		const DynBody *body;
		gfloat mn[3];
		gfloat mx[3];
		gboolean has_box;

		body = &self->bodies[slot_of (self, bodies[i])];
		has_box = body->proxy != LRG_BROADPHASE_NULL_PROXY &&
		          lrg_broadphase_get_proxy_aabb (self->broadphase, body->proxy, mn, mx) &&
		          finite3 (mn) && finite3 (mx);
		if (!has_box)
		{
			memset (mn, 0, sizeof (mn));
			memset (mx, 0, sizeof (mx));
		}
		cs_put_u32 (out, cs_rank_of (self, slot_index (self, body)));
		cs_put_u32 (out, body->sleeping ? body->sleep_group : 0u);
		cs_put_u8 (out, has_box ? 1u : 0u);
		cs_put_vec (out, mn, 3);
		cs_put_vec (out, mx, 3);
	}

	/* their manifolds in rank order: the array's own order in a world
	 * that never imported (rank is slot, the array is sorted by slot key),
	 * and the same sequence in one that did, whatever its slots are */
	sequence = g_array_sized_new (FALSE, FALSE, sizeof (guint), self->manifolds->len);
	for (i = 0; i < self->manifolds->len; i++)
		g_array_append_val (sequence, i);
	if (self->ordered)
		g_array_sort_with_data (sequence, compare_manifold_ranks, self);
	n_manifolds = 0;
	for (i = 0; i < self->manifolds->len; i++)
	{
		const LrgDynManifold *m;

		m = &g_array_index (self->manifolds, LrgDynManifold, i);
		if (index_of[m->a] != G_MAXUINT || index_of[m->b] != G_MAXUINT)
			n_manifolds++;
	}
	cs_put_u32 (out, n_manifolds);
	for (i = 0; i < self->manifolds->len; i++)
	{
		const LrgDynManifold *m;

		m = &g_array_index (self->manifolds, LrgDynManifold, g_array_index (sequence, guint, i));
		if (index_of[m->a] == G_MAXUINT && index_of[m->b] == G_MAXUINT)
			continue;
		cs_put_ref (self, index_of, m->a, name, user_data, out);
		cs_put_ref (self, index_of, m->b, name, user_data, out);
		cs_put_u32 (out, m->flags & CS_FLAGS);
		cs_put_u32 (out, (guint32) m->kind);
		cs_put_u32 (out, m->n_points);
		cs_put_u32 (out, m->sub_shape_a);
		cs_put_u32 (out, m->sub_shape_b);
		cs_put_vec (out, m->normal, 3);
		cs_put_f32 (out, m->friction);
		cs_put_f32 (out, m->restitution);
		cs_put_f32 (out, m->closing_speed);
		cs_put_u8 (out, m->cacheable ? 1u : 0u);
		cs_put_vec (out, m->cache_rel_pos, 3);
		cs_put_vec (out, m->cache_rel_rot, 4);
		cs_put_vec (out, m->normal_local_a, 3);
		cs_put_vec (out, m->tangent_impulse, 2);
		cs_put_f32 (out, m->twist_impulse);
		if ((m->flags & LRG_DYN_MANIFOLD_PAIR) != 0u)
		{
			cs_put_f32 (out, m->sink);
			cs_put_f32 (out, m->carried);
		}
		for (k = 0; k < m->n_points && k < LRG_DYN_MAX_POINTS; k++)
		{
			const LrgDynContactPoint *p;

			p = &m->points[k];
			cs_put_vec (out, p->local_a, 3);
			cs_put_vec (out, p->local_b, 3);
			cs_put_vec (out, p->world_a, 3);
			cs_put_vec (out, p->world_b, 3);
			cs_put_f32 (out, p->depth);
			cs_put_u32 (out, p->feature);
			cs_put_f32 (out, p->normal_impulse);
			if ((m->flags & LRG_DYN_MANIFOLD_PAIR) != 0u)
			{
				cs_put_f32 (out, p->due);
				cs_put_f32 (out, p->usual);
			}
		}
	}
	return TRUE;
}

/* one side of a saved manifold */
typedef struct
{
	guint8  kind;    /* CS_REF_* */
	guint   index;   /* listed: index in the list */
	guint64 name;    /* otherwise: its name */
	guint   rank;    /* otherwise: its rank in the exporting world */
} CsRef;

typedef struct
{
	CsRef          a;
	CsRef          b;
	LrgDynManifold m;   /* body slots and pointers unset */
} CsManifold;

typedef struct
{
	guint    rank;
	guint    sleep_group;
	gboolean has_box;
	gfloat   mn[3];
	gfloat   mx[3];
} CsBody;

/* a contact state, read and checked, not applied */
typedef struct
{
	gfloat  accumulator;
	guint   next_sleep_group;
	guint   order_next;
	GArray *free_ranks;   /* guint */
	GArray *bodies;       /* CsBody */
	GArray *manifolds;    /* CsManifold */
} CsParsed;

static void
cs_parsed_clear (CsParsed *parsed)
{
	g_clear_pointer (&parsed->free_ranks, g_array_unref);
	g_clear_pointer (&parsed->bodies, g_array_unref);
	g_clear_pointer (&parsed->manifolds, g_array_unref);
}

static gint
cs_compare_uint (gconstpointer a,
                 gconstpointer b)
{
	guint x;
	guint y;

	x = *(const guint *) a;
	y = *(const guint *) b;
	return (x < y) ? -1 : ((x > y) ? 1 : 0);
}

static gboolean
cs_get_ref (CsReader *r,
            CsRef    *ref,
            guint     n_bodies,
            guint     order_next)
{
	memset (ref, 0, sizeof (*ref));
	ref->kind = cs_get_u8 (r);
	if (ref->kind == CS_REF_LISTED)
	{
		ref->index = cs_get_u32 (r);
		return r->ok && ref->index < n_bodies;
	}
	if (ref->kind != CS_REF_STATE && ref->kind != CS_REF_NAMED)
		return FALSE;
	ref->name = cs_get_u64 (r);
	ref->rank = cs_get_u32 (r);
	return r->ok && ref->name != 0 && ref->rank < order_next;
}

/* Reads and checks every field; nothing of any world is touched. The
 * bytes may come off a network: counts are checked against the bytes
 * left before anything is allocated for them, floats must be finite,
 * ranks must be distinct and below the counter, a manifold must name at
 * least one listed body and two different bodies, and nothing may
 * follow the last manifold. */
static gboolean
cs_parse (const guint8 *data,
          gsize         size,
          guint         n_bodies,
          CsParsed     *parsed)
{
	CsReader r;
	g_autoptr(GArray) ranks = NULL;
	guint n_free;
	guint n_listed;
	guint n_manifolds;
	guint i;
	guint k;

	memset (parsed, 0, sizeof (*parsed));
	if (data == NULL)
		return FALSE;
	r.p = data;
	r.left = size;
	r.ok = TRUE;
	if (cs_get_u32 (&r) != CS_MAGIC || cs_get_u32 (&r) != CS_VERSION)
		return FALSE;

	parsed->accumulator = cs_get_f32 (&r);
	parsed->next_sleep_group = cs_get_u32 (&r);
	parsed->order_next = cs_get_u32 (&r);
	n_free = cs_get_u32 (&r);
	if (!r.ok || !(parsed->accumulator >= 0.0f) || parsed->accumulator > 1.0e3f ||
	    parsed->order_next > DYN_SLOT_MASK || n_free > parsed->order_next || (gsize) n_free * 4u > r.left)
		return FALSE;
	parsed->free_ranks = g_array_sized_new (FALSE, FALSE, sizeof (guint), n_free);
	ranks = g_array_new (FALSE, FALSE, sizeof (guint));
	for (i = 0; i < n_free; i++)
	{
		guint rank;

		rank = cs_get_u32 (&r);
		if (rank >= parsed->order_next)
			goto fail;
		g_array_append_val (parsed->free_ranks, rank);
		g_array_append_val (ranks, rank);
	}

	n_listed = cs_get_u32 (&r);
	if (!r.ok || n_listed != n_bodies || (gsize) n_listed * 33u > r.left)
		goto fail;
	parsed->bodies = g_array_sized_new (FALSE, FALSE, sizeof (CsBody), n_listed);
	for (i = 0; i < n_listed; i++)
	{
		CsBody body;
		guint8 has_box;

		memset (&body, 0, sizeof (body));
		body.rank = cs_get_u32 (&r);
		body.sleep_group = cs_get_u32 (&r);
		has_box = cs_get_u8 (&r);
		cs_get_vec (&r, body.mn, 3);
		cs_get_vec (&r, body.mx, 3);
		if (!r.ok || body.rank >= parsed->order_next || has_box > 1u)
			goto fail;
		body.has_box = (has_box == 1u);
		if (body.has_box && (body.mn[0] > body.mx[0] || body.mn[1] > body.mx[1] || body.mn[2] > body.mx[2]))
			goto fail;
		g_array_append_val (parsed->bodies, body);
		g_array_append_val (ranks, body.rank);
	}
	/* a rank is free or one body's, never both and never two bodies' */
	g_array_sort (ranks, cs_compare_uint);
	for (i = 1; i < ranks->len; i++)
		if (g_array_index (ranks, guint, i) == g_array_index (ranks, guint, i - 1u))
			goto fail;

	n_manifolds = cs_get_u32 (&r);
	/* the smallest manifold: two listed references and no point */
	if (!r.ok || (gsize) n_manifolds * 107u > r.left)
		goto fail;
	parsed->manifolds = g_array_sized_new (FALSE, FALSE, sizeof (CsManifold), n_manifolds);
	for (i = 0; i < n_manifolds; i++)
	{
		CsManifold cm;
		LrgDynManifold *m;
		guint32 flags;
		guint32 kind;
		guint8 cacheable;
		gfloat length2;

		memset (&cm, 0, sizeof (cm));
		m = &cm.m;
		if (!cs_get_ref (&r, &cm.a, n_bodies, parsed->order_next) ||
		    !cs_get_ref (&r, &cm.b, n_bodies, parsed->order_next))
			goto fail;
		if (cm.a.kind != CS_REF_LISTED && cm.b.kind != CS_REF_LISTED)
			goto fail;
		if (cm.a.kind == CS_REF_LISTED && cm.b.kind == CS_REF_LISTED && cm.a.index == cm.b.index)
			goto fail;
		flags = cs_get_u32 (&r);
		kind = cs_get_u32 (&r);
		m->n_points = cs_get_u32 (&r);
		m->sub_shape_a = cs_get_u32 (&r);
		m->sub_shape_b = cs_get_u32 (&r);
		cs_get_vec (&r, m->normal, 3);
		m->friction = cs_get_f32 (&r);
		m->restitution = cs_get_f32 (&r);
		m->closing_speed = cs_get_f32 (&r);
		cacheable = cs_get_u8 (&r);
		cs_get_vec (&r, m->cache_rel_pos, 3);
		cs_get_vec (&r, m->cache_rel_rot, 4);
		cs_get_vec (&r, m->normal_local_a, 3);
		cs_get_vec (&r, m->tangent_impulse, 2);
		m->twist_impulse = cs_get_f32 (&r);
		if ((flags & LRG_DYN_MANIFOLD_PAIR) != 0u)
		{
			m->sink = cs_get_f32 (&r);
			m->carried = cs_get_f32 (&r);
		}
		length2 = dot3 (m->normal, m->normal);
		if (!r.ok || (flags & ~CS_FLAGS) != 0u ||
		    kind < (guint32) LRG_DYNAMICS_CONTACT_SPHERE_SPHERE || kind > (guint32) LRG_DYNAMICS_CONTACT_SHAPES ||
		    m->n_points > LRG_DYN_MAX_POINTS || cacheable > 1u ||
		    !(length2 > 0.98f && length2 < 1.02f) ||
		    !(m->friction >= 0.0f) || !(m->sink >= 0.0f && m->sink <= SINK_MOST) || !(m->carried >= 0.0f) || !(m->restitution >= 0.0f))
			goto fail;
		m->flags = flags;
		m->kind = (gint) kind;
		m->cacheable = (cacheable == 1u);
		for (k = 0; k < m->n_points; k++)
		{
			LrgDynContactPoint *p;

			p = &m->points[k];
			cs_get_vec (&r, p->local_a, 3);
			cs_get_vec (&r, p->local_b, 3);
			cs_get_vec (&r, p->world_a, 3);
			cs_get_vec (&r, p->world_b, 3);
			p->depth = cs_get_f32 (&r);
			p->feature = cs_get_u32 (&r);
			p->normal_impulse = cs_get_f32 (&r);
			if ((flags & LRG_DYN_MANIFOLD_PAIR) != 0u)
			{
				p->due = cs_get_f32 (&r);
				p->usual = cs_get_f32 (&r);
			}
			/* a contact pushes, it never pulls */
			if (!r.ok || !(p->normal_impulse >= 0.0f) || !(p->due >= 0.0f) || !(p->usual >= 0.0f))
				goto fail;
		}
		g_array_append_val (parsed->manifolds, cm);
	}
	if (!r.ok || r.left != 0)
		goto fail;
	return TRUE;

fail:
	cs_parsed_clear (parsed);
	return FALSE;
}

gboolean
lrg_dyn_check_contact_state (const guint8 *data,
                             gsize         size,
                             guint         n_bodies)
{
	CsParsed parsed;

	if (!cs_parse (data, size, n_bodies, &parsed))
		return FALSE;
	cs_parsed_clear (&parsed);
	return TRUE;
}

/* (state name, slot) of a body outside the list */
typedef struct
{
	guint64 name;
	guint   slot;
} CsNamed;

static gint
cs_compare_named (gconstpointer a,
                  gconstpointer b)
{
	const CsNamed *x;
	const CsNamed *y;

	x = (const CsNamed *) a;
	y = (const CsNamed *) b;
	if (x->name != y->name)
		return (x->name < y->name) ? -1 : 1;
	return (x->slot < y->slot) ? -1 : ((x->slot > y->slot) ? 1 : 0);
}

/* The slot of the one body outside the list whose state has that name,
 * or DYN_NO_SLOT when there is none or more than one. */
static guint
cs_find_by_state (const GArray *named,
                  guint64       name)
{
	guint lo;
	guint hi;

	lo = 0;
	hi = named->len;
	while (lo < hi)
	{
		guint mid;

		mid = lo + (hi - lo) / 2u;
		if (g_array_index (named, CsNamed, mid).name < name)
			lo = mid + 1u;
		else
			hi = mid;
	}
	if (lo >= named->len || g_array_index (named, CsNamed, lo).name != name)
		return DYN_NO_SLOT;
	if (lo + 1u < named->len && g_array_index (named, CsNamed, lo + 1u).name == name)
		return DYN_NO_SLOT;
	return g_array_index (named, CsNamed, lo).slot;
}

/* The slot a reference stands for in this world, or DYN_NO_SLOT. */
static guint
cs_resolve (LrgDynamicsWorld      *self,
            const CsRef           *ref,
            const guint           *bodies,
            const guint           *index_of,
            LrgDynPartnerFindFunc  find,
            gpointer               user_data,
            GArray               **named)
{
	guint slot;

	if (ref->kind == CS_REF_LISTED)
		return slot_of (self, bodies[ref->index]);
	if (ref->kind == CS_REF_NAMED)
	{
		/* the caller's answer is checked like any id: a live body that
		 * is not one of the listed ones */
		if (find == NULL)
			return DYN_NO_SLOT;
		slot = slot_of (self, find (self, ref->name, user_data));
		return (slot != DYN_NO_SLOT && index_of[slot] == G_MAXUINT) ? slot : DYN_NO_SLOT;
	}
	if (*named == NULL)
	{
		guint i;

		*named = g_array_new (FALSE, FALSE, sizeof (CsNamed));
		for (i = 0; i < self->n_slots; i++)
		{
			CsNamed entry;

			if (!self->bodies[i].used || index_of[i] != G_MAXUINT)
				continue;
			entry.name = cs_state_name (&self->bodies[i]);
			entry.slot = i;
			g_array_append_val (*named, entry);
		}
		g_array_sort (*named, cs_compare_named);
	}
	return cs_find_by_state (*named, ref->name);
}

gboolean
lrg_dyn_load_contact_state (LrgDynamicsWorld      *self,
                            const guint           *bodies,
                            guint                  n_bodies,
                            const guint8          *data,
                            gsize                  size,
                            LrgDynPartnerFindFunc  find,
                            gpointer               user_data,
                            guint                 *dropped,
                            GError               **error)
{
	g_autofree guint *index_of = NULL;
	g_autoptr(GArray) named = NULL;
	g_autoptr(GArray) fresh = NULL;
	CsParsed parsed;
	guint n_dropped;
	guint i;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (bodies != NULL || n_bodies == 0, FALSE);
	if (dropped != NULL)
		*dropped = 0;
	if (self->in_substep)
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics contact state cannot be loaded during a substep");

	/* 1. everything that can fail, before anything changes */
	if (!cs_parse (data, size, n_bodies, &parsed))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics contact state is invalid or truncated");
	index_of = cs_index_list (self, bodies, n_bodies);
	if (index_of == NULL)
	{
		cs_parsed_clear (&parsed);
		return dyn_error (error, LRG_DYNAMICS_ERROR_MISSING, "dynamics contact state names an unknown body or one twice");
	}

	/* 2. the saved manifolds as manifolds of this world. One whose other
	 *    body is not here (or cannot be told from another) is dropped:
	 *    that pair starts cold, as a new contact does. Names are looked
	 *    up while the world is as the caller left it. */
	fresh = g_array_sized_new (FALSE, FALSE, sizeof (LrgDynManifold), parsed.manifolds->len);
	n_dropped = 0;
	for (i = 0; i < parsed.manifolds->len; i++)
	{
		CsManifold *cm;
		guint sa;
		guint sb;

		cm = &g_array_index (parsed.manifolds, CsManifold, i);
		sa = cs_resolve (self, &cm->a, bodies, index_of, find, user_data, &named);
		sb = cs_resolve (self, &cm->b, bodies, index_of, find, user_data, &named);
		if (sa == DYN_NO_SLOT || sb == DYN_NO_SLOT || sa == sb)
		{
			n_dropped++;
			continue;
		}
		cm->m.a = sa;
		cm->m.b = sb;
		cm->m.key = pair_key (sa, sb);
		cm->m.body_a = &self->bodies[sa].sb;
		cm->m.body_b = &self->bodies[sb].sb;
		/* nobody here would ever take back what a pair function said over there */
		if (self->pair_func == NULL)
			forget_pair (&cm->m);
		g_array_append_val (fresh, cm->m);
	}

	/* 3. ranks. The first import gives every body the rank it always had
	 *    (its slot) and the rank allocator the slot allocator's state;
	 *    from here on the two are separate. */
	if (!self->ordered)
	{
		for (i = 0; i < self->n_slots; i++)
			self->bodies[i].order = i;
		g_array_set_size (self->order_free, 0);
		g_array_append_vals (self->order_free, self->free_slots->data, self->free_slots->len);
		self->order_next = self->n_slots;
		self->ordered = TRUE;
	}
	/* the allocator of the exporting world: the next body made here gets
	 * the rank the next body made there gets */
	g_array_set_size (self->order_free, 0);
	g_array_append_vals (self->order_free, parsed.free_ranks->data, parsed.free_ranks->len);
	self->order_next = parsed.order_next;
	for (i = 0; i < n_bodies; i++)
	{
		const CsBody *saved;
		DynBody *body;

		saved = &g_array_index (parsed.bodies, CsBody, i);
		body = &self->bodies[slot_of (self, bodies[i])];
		body->order = saved->rank;
		/* asleep with the bodies it fell asleep with; the flag itself is
		 * rest, restored by lrg_dyn_set_body_rest() before this */
		if (body->sleeping && saved->sleep_group != 0)
			body->sleep_group = saved->sleep_group;
		if (saved->has_box && body->proxy != LRG_BROADPHASE_NULL_PROXY)
		{
			const gfloat still[3] = { 0.0f, 0.0f, 0.0f };

			lrg_broadphase_move_proxy (self->broadphase, body->proxy, saved->mn, saved->mx, still);
		}
	}
	/* a partner takes the rank it has over there too: it decides which of
	 * the two is A the next time the pair is collided */
	for (i = 0; i < parsed.manifolds->len; i++)
	{
		const CsManifold *cm;
		guint slot;

		cm = &g_array_index (parsed.manifolds, CsManifold, i);
		if (cm->m.body_a == NULL)
			continue;   /* dropped */
		if (cm->a.kind != CS_REF_LISTED)
		{
			slot = cm->m.a;
			self->bodies[slot].order = cm->a.rank;
		}
		if (cm->b.kind != CS_REF_LISTED)
		{
			slot = cm->m.b;
			self->bodies[slot].order = cm->b.rank;
		}
	}
	/* the counters of the exporting world. The sleep group counter is
	 * taken as it is, not as a maximum: restoring the listed sleepers'
	 * rest numbered a group for each (lrg_dyn_set_body_rest()), numbers
	 * the exporting world never used, and the next island to fall asleep
	 * must get the same number on both sides. A sleeper this world holds
	 * outside any imported list can thereby share a number with an
	 * imported group and be woken with it; such a body is not the
	 * exporting world's anyway. */
	self->next_sleep_group = parsed.next_sleep_group;
	self->accumulator = parsed.accumulator;

	/* 4. the manifolds: those this world holds for the listed bodies go
	 *    (without events: nothing parted), the saved ones come, and the
	 *    array is back in key order with each pair's manifolds in the
	 *    order they were saved in */
	for (i = self->manifolds->len; i > 0; i--)
	{
		const LrgDynManifold *m;

		m = &g_array_index (self->manifolds, LrgDynManifold, i - 1u);
		if (index_of[m->a] != G_MAXUINT || index_of[m->b] != G_MAXUINT)
			g_array_remove_index (self->manifolds, i - 1u);
	}
	g_array_append_vals (self->manifolds, fresh->data, fresh->len);
	sort_manifolds_by_key (&self->manifolds);
	/* how fast the listed bodies came is of steps that never were now; it is not in the
	 * state, so for some substeps a blow may count for less than where it was saved */
	for (i = self->coming != NULL ? self->coming->len : 0; i > 0; i--)
	{
		const guint64 key = g_array_index (self->coming, Coming, i - 1u).key;

		if (index_of[(guint) (key >> 32)] != G_MAXUINT || index_of[(guint) (key & 0xffffffffu)] != G_MAXUINT)
			g_array_remove_index (self->coming, i - 1u);
	}
	/* the report of the last step indexed the old array */
	g_array_set_size (self->touching, 0);

	if (dropped != NULL)
		*dropped = n_dropped;
	cs_parsed_clear (&parsed);
	return TRUE;
}

gboolean
lrg_dynamics_world_body_is_active (LrgDynamicsWorld *self,
                                   guint             body_id,
                                   gboolean         *active,
                                   GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (active != NULL, FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	*active = body->alive;
	return TRUE;
}

/* ==========================================================================
 * Joints and constraints
 * ========================================================================== */

static gboolean
normalize_axis (const gfloat  *in,
                gfloat        *out,
                GError       **error,
                const gchar   *which)
{
	gfloat length;

	if (!finite3 (in))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics %s is not finite", which);
	length = len3 (in);
	if (length <= 1.0e-8f)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics %s has zero length", which);
	out[0] = in[0] / length;
	out[1] = in[1] / length;
	out[2] = in[2] / length;
	return TRUE;
}

gboolean
lrg_dynamics_world_add_joint (LrgDynamicsWorld *self,
                              guint             body_a,
                              guint             body_b,
                              const gfloat     *anchor_a,
                              const gfloat     *axis_a,
                              const gfloat     *anchor_b,
                              const gfloat     *axis_b,
                              gfloat            linear_min,
                              gfloat            linear_max,
                              gfloat            angular_min,
                              gfloat            angular_max,
                              guint            *joint_id,
                              GError          **error)
{
	g_autoptr(DynLimitJoint) joint = NULL;
	gfloat na[3];
	gfloat nb[3];

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (anchor_a != NULL && axis_a != NULL, FALSE);
	g_return_val_if_fail (anchor_b != NULL && axis_b != NULL, FALSE);
	g_return_val_if_fail (joint_id != NULL, FALSE);
	if (body_a == body_b)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics joint needs two different endpoints");
	if (alive_known (self, body_a, error) == NULL)
		return FALSE;
	if (body_b != LRG_DYNAMICS_WORLD_BODY && alive_known (self, body_b, error) == NULL)
		return FALSE;
	if (!finite3 (anchor_a) || !finite3 (anchor_b))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics joint anchors must be finite");
	if (!finite1 (linear_min) || !finite1 (linear_max) || linear_min < 0.0f || linear_max < linear_min)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID,
		                  "dynamics linear limits must be finite, non-negative and ordered");
	if (!finite1 (angular_min) || !finite1 (angular_max) || angular_min < 0.0f ||
	    angular_max > (gfloat) G_PI || angular_max < angular_min)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID,
		                  "dynamics angular limits must lie in [0, pi] and be ordered");
	if (!normalize_axis (axis_a, na, error, "joint axis A") ||
	    !normalize_axis (axis_b, nb, error, "joint axis B"))
		return FALSE;
	joint = g_object_new (DYN_TYPE_LIMIT_JOINT, "body-a", body_a, "body-b", body_b, NULL);
	copy3 (joint->anchor_a, anchor_a);
	copy3 (joint->anchor_b, anchor_b);
	copy3 (joint->axis_a, na);
	copy3 (joint->axis_b, nb);
	joint->linear_min = linear_min;
	joint->linear_max = linear_max;
	joint->angular_min = angular_min;
	joint->angular_max = angular_max;
	return lrg_dynamics_world_add_constraint (self, LRG_PHYSICS_CONSTRAINT (joint), joint_id, error);
}

gboolean
lrg_dynamics_world_add_constraint (LrgDynamicsWorld      *self,
                                   LrgPhysicsConstraint  *constraint,
                                   guint                 *constraint_id,
                                   GError               **error)
{
	guint a;
	guint b;
	guint id;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (LRG_IS_PHYSICS_CONSTRAINT (constraint), FALSE);
	if (lrg_physics_constraint_get_in_world (constraint))
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics constraint is already in a world");
	if (self->in_substep)
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics constraints cannot be added during a substep");
	a = lrg_physics_constraint_get_body_a (constraint);
	b = lrg_physics_constraint_get_body_b (constraint);
	if (a == b)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics constraint needs two different bodies");
	if (a != LRG_DYNAMICS_WORLD_BODY && slot_of (self, a) == DYN_NO_SLOT)
		return dyn_error (error, LRG_DYNAMICS_ERROR_MISSING, "dynamics body %u was never added", a);
	if (b != LRG_DYNAMICS_WORLD_BODY && slot_of (self, b) == DYN_NO_SLOT)
		return dyn_error (error, LRG_DYNAMICS_ERROR_MISSING, "dynamics body %u was never added", b);
	id = self->next_constraint_id++;
	g_ptr_array_add (self->constraints, g_object_ref (constraint));
	lrg_dyn_constraint_attach (constraint, id);
	if (constraint_id != NULL)
		*constraint_id = id;
	return TRUE;
}

gboolean
lrg_dynamics_world_remove_constraint (LrgDynamicsWorld     *self,
                                      LrgPhysicsConstraint *constraint)
{
	guint index;
	guint slot;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (LRG_IS_PHYSICS_CONSTRAINT (constraint), FALSE);
	if (self->in_substep)
	{
		g_warning ("lrg_dynamics_world_remove_constraint: called during a substep; disable the constraint instead");
		return FALSE;
	}
	if (!g_ptr_array_find (self->constraints, constraint, &index))
		return FALSE;
	slot = slot_of (self, lrg_physics_constraint_get_body_a (constraint));
	if (slot != DYN_NO_SLOT)
		wake_slot (self, slot);
	slot = slot_of (self, lrg_physics_constraint_get_body_b (constraint));
	if (slot != DYN_NO_SLOT)
		wake_slot (self, slot);
	lrg_dyn_constraint_detach (constraint);
	g_ptr_array_remove_index (self->constraints, index);
	return TRUE;
}

guint
lrg_dynamics_world_get_constraint_count (LrgDynamicsWorld *self)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), 0);
	return self->constraints->len;
}

LrgPhysicsConstraint *
lrg_dynamics_world_get_constraint (LrgDynamicsWorld *self,
                                   guint             index)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), NULL);
	if (index >= self->constraints->len)
		return NULL;
	return g_ptr_array_index (self->constraints, index);
}

gboolean
lrg_dynamics_world_get_solver_body (LrgDynamicsWorld *self,
                                    guint             body_id,
                                    LrgSolverBody    *out,
                                    GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	if (body_id == LRG_DYNAMICS_WORLD_BODY)
	{
		*out = self->world_body;
		return TRUE;
	}
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	*out = body->sb;
	return TRUE;
}

/* ==========================================================================
 * Stepping
 * ========================================================================== */

static void emit_missed (LrgDynamicsWorld *self);

gboolean
lrg_dynamics_world_step (LrgDynamicsWorld *self,
                         gfloat            dt,
                         guint            *substeps,
                         GError          **error)
{
	guint taken;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	if (!finite1 (dt) || dt < 0.0f)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics step time must be finite and non-negative");
	if (self->in_substep)
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics step called from inside a substep");
	g_array_set_size (self->touching, 0);
	g_array_set_size (self->evicted, 0);
	self->reported = FALSE;
	self->dropped = 0.0f;
	self->accumulator += dt;
	taken = 0;
	while (taken < self->max_substeps && self->accumulator + 1.0e-6f >= self->fixed_dt)
	{
		/* somebody may switch it on in between: then from the next one on */
		const gboolean counts = self->counts_losses;

		if (G_UNLIKELY (counts))
			note_speeds (self);
		g_signal_emit (self, world_signals[SIGNAL_PRE_SUBSTEP], 0, self->fixed_dt);
		if (G_UNLIKELY (counts))
			note_newcomers (self);
		substep (self, self->fixed_dt);
		if (G_UNLIKELY (self->between != NULL))
			g_array_set_size (self->between, 0);
		g_signal_emit (self, world_signals[SIGNAL_POST_SUBSTEP], 0, self->fixed_dt);
		if (G_UNLIKELY (counts))
			count_losses (self);
		self->accumulator -= self->fixed_dt;
		taken++;
	}
	if (self->accumulator >= self->fixed_dt)
	{
		self->dropped = self->accumulator;
		self->accumulator = 0.0f;
	}
	if (self->accumulator < 0.0f)
		self->accumulator = 0.0f;
	if (substeps != NULL)
		*substeps = taken;
	emit_events (self);
	if (G_UNLIKELY (self->coming != NULL))
		emit_missed (self);
	return TRUE;
}

gfloat
lrg_dynamics_world_get_dropped_time (LrgDynamicsWorld *self)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), 0.0f);
	return self->dropped;
}

guint
lrg_dynamics_world_get_contact_count (LrgDynamicsWorld *self)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), 0);
	return self->touching->len;
}

static LrgDynManifold *
touching_manifold (LrgDynamicsWorld  *self,
                   guint              index,
                   GError           **error)
{
	guint mi;

	if (index >= self->touching->len)
	{
		dyn_error (error, LRG_DYNAMICS_ERROR_MISSING, "dynamics contact %u is outside the last substep", index);
		return NULL;
	}
	mi = g_array_index (self->touching, guint, index);
	return &g_array_index (self->manifolds, LrgDynManifold, mi);
}

guint
lrg_dyn_get_body_contacts (LrgDynamicsWorld   *self,
                           guint               body_id,
                           LrgDynamicsContact *contacts,
                           gfloat             *frictions,
                           guint               max)
{
	guint n = 0;
	guint i;

	/* in the order of the solver, by rank where a contact state was loaded: what was taken away since
	 * the last step is not in that list any more */
	if (G_UNLIKELY (self->ordered))
		build_solve_seq (self);
	for (i = 0; i < self->manifolds->len && n < max; i++)
	{
		const LrgDynManifold *m = &g_array_index (self->manifolds, LrgDynManifold, MANIFOLD_AT (i));

		if ((body_id_of (self, m->a) != body_id && body_id_of (self, m->b) != body_id) || (m->flags & LRG_DYN_MANIFOLD_SENSOR) != 0u || m->n_points == 0)
			continue;
		manifold_to_contact (self, m, &contacts[n]);
		if (contacts[n].normal_impulse <= 0.0f && (m->flags & LRG_DYN_MANIFOLD_TOUCHING) == 0u)
			continue;
		frictions[n] = m->friction;
		n++;
	}
	return n;
}

gboolean
lrg_dynamics_world_get_contact (LrgDynamicsWorld        *self,
                                guint                    index,
                                LrgDynamicsContactKind  *kind,
                                guint                   *body_a,
                                guint                   *body_b,
                                gfloat                  *point,
                                gfloat                  *normal,
                                gfloat                  *depth,
                                GError                 **error)
{
	LrgDynManifold *m;
	LrgDynContactPoint *p;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (kind != NULL && body_a != NULL && body_b != NULL, FALSE);
	g_return_val_if_fail (point != NULL && normal != NULL && depth != NULL, FALSE);
	m = touching_manifold (self, index, error);
	if (m == NULL)
		return FALSE;
	p = &m->points[deepest_point (m)];
	*kind = (LrgDynamicsContactKind) m->kind;
	*body_a = body_id_of (self, m->a);
	*body_b = body_id_of (self, m->b);
	/* The 0.8 point: on the plane for plane pairs, on A otherwise; the
	 * midpoint for generic shape pairs. */
	if (m->kind == LRG_DYNAMICS_CONTACT_SPHERE_PLANE || m->kind == LRG_DYNAMICS_CONTACT_SPHYL_PLANE)
		copy3 (point, p->world_b);
	else if (m->kind == LRG_DYNAMICS_CONTACT_SHAPES)
	{
		point[0] = 0.5f * (p->world_a[0] + p->world_b[0]);
		point[1] = 0.5f * (p->world_a[1] + p->world_b[1]);
		point[2] = 0.5f * (p->world_a[2] + p->world_b[2]);
	}
	else
		copy3 (point, p->world_a);
	normal[0] = -m->normal[0];
	normal[1] = -m->normal[1];
	normal[2] = -m->normal[2];
	*depth = p->depth;
	return TRUE;
}

gfloat
lrg_dyn_world_get_approach_speed (LrgDynamicsWorld *self,
                                  guint             body_a,
                                  guint             body_b)
{
	guint   a = slot_of (self, body_a);
	guint   b = slot_of (self, body_b);
	gfloat  most = 0.0f;
	guint64 key;
	guint   k;

	if (a == DYN_NO_SLOT || b == DYN_NO_SLOT)
		return 0.0f;
	key = pair_key (a, b);
	for (k = manifold_lower_bound (self->old_manifolds, key); k < self->old_manifolds->len; k++)
	{
		const LrgDynManifold *m = &g_array_index (self->old_manifolds, LrgDynManifold, k);

		if (m->key != key)
			break;
		most = MAX (most, m->closing_speed);
	}
	return most;
}

gboolean
lrg_dynamics_world_get_contact_info (LrgDynamicsWorld    *self,
                                     guint                index,
                                     LrgDynamicsContact  *out,
                                     GError             **error)
{
	LrgDynManifold *m;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	m = touching_manifold (self, index, error);
	if (m == NULL)
		return FALSE;
	manifold_to_contact (self, m, out);
	return TRUE;
}

gboolean
lrg_dynamics_world_get_contact_point (LrgDynamicsWorld *self,
                                      guint             index,
                                      guint             point_index,
                                      gfloat           *point_a,
                                      gfloat           *point_b,
                                      gfloat           *depth,
                                      gfloat           *impulse,
                                      GError          **error)
{
	LrgDynManifold *m;
	LrgDynContactPoint *p;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (point_a != NULL && point_b != NULL, FALSE);
	m = touching_manifold (self, index, error);
	if (m == NULL)
		return FALSE;
	if (point_index >= m->n_points)
		return dyn_error (error, LRG_DYNAMICS_ERROR_MISSING,
		                  "dynamics contact %u has %u points", index, m->n_points);
	p = &m->points[point_index];
	copy3 (point_a, p->world_a);
	copy3 (point_b, p->world_b);
	if (depth != NULL)
		*depth = p->depth;
	if (impulse != NULL)
		*impulse = p->normal_impulse;
	return TRUE;
}

guint
lrg_dynamics_world_get_manifold_count (LrgDynamicsWorld *self)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), 0);
	return self->manifolds->len;
}

guint
lrg_dynamics_world_get_active_body_count (LrgDynamicsWorld *self)
{
	guint i;
	guint n;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), 0);
	n = 0;
	for (i = 0; i < self->n_slots; i++)
		if (self->bodies[i].used && body_dynamic (&self->bodies[i]) && !self->bodies[i].sleeping)
			n++;
	return n;
}

guint
lrg_dynamics_world_get_island_count (LrgDynamicsWorld *self)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), 0);
	return self->n_islands;
}

guint
lrg_dynamics_world_get_evicted (LrgDynamicsWorld *self,
                                guint            *ids,
                                guint             max_ids)
{
	guint i;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), 0);
	g_return_val_if_fail (ids != NULL || max_ids == 0, 0);
	if (ids != NULL)
		for (i = 0; i < self->evicted->len && i < max_ids; i++)
			ids[i] = g_array_index (self->evicted, guint, i);
	return self->evicted->len;
}

gboolean
lrg_dynamics_world_write_bone_pose (LrgDynamicsWorld  *self,
                                    guint              body_id,
                                    const LrgBonePose *parent_world,
                                    LrgBonePose       *local,
                                    LrgBonePose       *world_pose,
                                    GError           **error)
{
	DynBody *body;
	LrgBonePose parent;
	LrgBonePose local_out;
	LrgBonePose world_out;
	gfloat parent_q[4];
	gfloat local_q[4];
	gfloat conj[4];
	gfloat length;
	gfloat origin[3];
	gfloat delta[3];
	gfloat local_pos[3];
	gfloat scale_x;
	gfloat scale_y;
	gfloat scale_z;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (local != NULL && world_pose != NULL, FALSE);
	body = alive_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	scale_x = local->scale_x;
	scale_y = local->scale_y;
	scale_z = local->scale_z;
	if (!finite1 (scale_x) || !finite1 (scale_y) || !finite1 (scale_z))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics bone scale is not finite");
	memset (&parent, 0, sizeof (parent));
	parent.rotation_w = 1.0f;
	parent.scale_x = 1.0f;
	parent.scale_y = 1.0f;
	parent.scale_z = 1.0f;
	if (parent_world != NULL)
		parent = *parent_world;
	if (!finite1 (parent.position_x) || !finite1 (parent.position_y) || !finite1 (parent.position_z) ||
	    !finite1 (parent.rotation_x) || !finite1 (parent.rotation_y) || !finite1 (parent.rotation_z) ||
	    !finite1 (parent.rotation_w) || !finite1 (parent.scale_x) || !finite1 (parent.scale_y) ||
	    !finite1 (parent.scale_z))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics parent bone pose is not finite");
	if (fabsf (parent.scale_x) < 1.0e-8f || fabsf (parent.scale_y) < 1.0e-8f || fabsf (parent.scale_z) < 1.0e-8f)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics parent bone scale is zero");
	parent_q[0] = parent.rotation_x;
	parent_q[1] = parent.rotation_y;
	parent_q[2] = parent.rotation_z;
	parent_q[3] = parent.rotation_w;
	length = sqrtf (parent_q[0] * parent_q[0] + parent_q[1] * parent_q[1] +
	                parent_q[2] * parent_q[2] + parent_q[3] * parent_q[3]);
	if (length <= 1.0e-8f)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics parent bone rotation has zero length");
	parent_q[0] /= length;
	parent_q[1] /= length;
	parent_q[2] /= length;
	parent_q[3] /= length;

	/* The body origin expressed in the parent frame. */
	body_origin (body, origin);
	delta[0] = origin[0] - parent.position_x;
	delta[1] = origin[1] - parent.position_y;
	delta[2] = origin[2] - parent.position_z;
	lrg_dyn_quat_inv_rotate (parent_q, delta, local_pos);
	local_pos[0] /= parent.scale_x;
	local_pos[1] /= parent.scale_y;
	local_pos[2] /= parent.scale_z;
	conj[0] = -parent_q[0];
	conj[1] = -parent_q[1];
	conj[2] = -parent_q[2];
	conj[3] = parent_q[3];
	lrg_dyn_quat_mul (conj, body->sb.orientation, local_q);
	lrg_dyn_quat_normalize (local_q);
	memset (&local_out, 0, sizeof (local_out));
	local_out.position_x = local_pos[0];
	local_out.position_y = local_pos[1];
	local_out.position_z = local_pos[2];
	local_out.rotation_x = local_q[0];
	local_out.rotation_y = local_q[1];
	local_out.rotation_z = local_q[2];
	local_out.rotation_w = local_q[3];
	local_out.scale_x = scale_x;
	local_out.scale_y = scale_y;
	local_out.scale_z = scale_z;
	/* Always the shipped compose, including a root against identity. */
	lrg_bone_pose_compose_into (&parent, &local_out, &world_out);
	*local = local_out;
	*world_pose = world_out;
	return TRUE;
}

/* ==========================================================================
 * Shape bodies (0.9 API)
 * ========================================================================== */

/* Mass, centre of mass and inertia from a shape, keeping the origin. */
static gboolean
apply_shape_mass (DynBody          *body,
                  LrgPhysicsShape  *shape,
                  gfloat            mass,
                  GError          **error)
{
	gfloat origin[3];
	gfloat unit_mass;
	gfloat com[3];
	gfloat inertia[9];
	gfloat rotated[9];
	gfloat rot[9];
	gfloat rt[9];
	gfloat tmp[9];
	guint k;

	body_origin (body, origin);
	memset (com, 0, sizeof (com));
	if (body->kind == LRG_DYNAMICS_BODY_DYNAMIC)
	{
		if (!lrg_physics_shape_get_mass_properties (shape, 1.0f, &unit_mass, com, inertia) ||
		    !(unit_mass > 0.0f))
			return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID,
			                  "dynamics shape has no volume; a dynamic body needs a sphere, capsule, "
			                  "cylinder, box, hull or compound");
		/* The shape may be turned inside the body (shape_rot): bring the
		 * centre of mass and the tensor into the body frame. */
		lrg_dyn_quat_rotate (body->shape_rot, com, com);
		lrg_dyn_quat_to_mat3 (body->shape_rot, rot);
		lrg_dyn_mat3_transpose (rot, rt);
		lrg_dyn_mat3_mul (rot, inertia, tmp);
		lrg_dyn_mat3_mul (tmp, rt, rotated);
		for (k = 0; k < 9u; k++)
			body->inertia_local[k] = rotated[k] * (mass / unit_mass);
		body->mass = mass;
	}
	copy3 (body->sb.com_local, com);
	set_origin (body, origin);
	body->inner_radius = lrg_physics_shape_get_inner_radius (shape);
	refresh_mass (body);
	return TRUE;
}

static gboolean
kind_shape_ok (LrgDynamicsBodyKind   kind,
               LrgPhysicsShape      *shape,
               GError              **error)
{
	LrgPhysicsShapeKind sk;

	sk = lrg_physics_shape_get_kind (shape);
	if (sk == LRG_PHYSICS_SHAPE_KIND_PLANE && kind != LRG_DYNAMICS_BODY_STATIC)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics plane bodies must be static");
	if ((sk == LRG_PHYSICS_SHAPE_KIND_TRIANGLE_MESH || sk == LRG_PHYSICS_SHAPE_KIND_HEIGHTFIELD) &&
	    kind == LRG_DYNAMICS_BODY_DYNAMIC)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID,
		                  "dynamics mesh and heightfield bodies must be static or kinematic");
	return TRUE;
}

gboolean
lrg_dynamics_world_add_body (LrgDynamicsWorld     *self,
                             LrgPhysicsShape      *shape,
                             LrgDynamicsBodyKind   kind,
                             gfloat                mass,
                             const gfloat         *position,
                             const gfloat         *orientation,
                             guint                *body_id,
                             GError              **error)
{
	gfloat q[4];
	guint slot;
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (LRG_IS_PHYSICS_SHAPE (shape), FALSE);
	g_return_val_if_fail (position != NULL && body_id != NULL, FALSE);
	if (!mass_accepted (kind, kind == LRG_DYNAMICS_BODY_DYNAMIC ? mass : 0.0f, error))
		return FALSE;
	if (!finite3 (position))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics body position is not finite");
	if (!kind_shape_ok (kind, shape, error))
		return FALSE;
	if (!read_orientation (orientation, q, error) || !check_capacity (self, error))
		return FALSE;
	slot = alloc_slot (self);
	body = init_body (self, slot, kind, DYN_SHAPE_GENERIC, q);
	body->shape = g_object_ref (shape);
	body->is_plane = (lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_PLANE);
	/* Shape bodies start with Jolt's defaults: a little damping and a
	 * material of their own (friction 0.5, no bounce); the 0.8 primitive
	 * calls keep zero damping and the world material. */
	body->linear_damping = 0.05f;
	body->angular_damping = 0.05f;
	body->friction = 0.5f;
	body->restitution = 0.0f;
	body->material_set = TRUE;
	copy3 (body->sb.position, position);
	if (!apply_shape_mass (body, shape, mass, error))
	{
		/* Undo the slot. */
		g_clear_object (&body->shape);
		body->used = FALSE;
		body->generation++;
		g_array_append_val (self->free_slots, slot);
		release_order (self, body);
		self->n_bodies--;
		return FALSE;
	}
	finish_body (self, body);
	*body_id = body_id_of (self, slot);
	return TRUE;
}

gboolean
lrg_dynamics_world_remove_body (LrgDynamicsWorld *self,
                                guint             body_id,
                                GError          **error)
{
	DynBody *body;
	guint slot;
	guint i;
	GHashTableIter iter;
	gpointer key;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	if (self->in_substep)
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics bodies cannot be removed during a substep");
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	slot = slot_index (self, body);

	/* Wake what rested on it, then forget its contacts (queueing the
	 * removed/exited signals for the next step). */
	wake_neighbours (self, slot);
	purge_slot (self, slot, TRUE);

	/* Constraints attached to it go with it. */
	for (i = self->constraints->len; i > 0; i--)
	{
		LrgPhysicsConstraint *c;

		c = g_ptr_array_index (self->constraints, i - 1u);
		if (lrg_physics_constraint_get_body_a (c) == body_id ||
		    lrg_physics_constraint_get_body_b (c) == body_id)
		{
			lrg_dyn_constraint_detach (c);
			g_ptr_array_remove_index (self->constraints, i - 1u);
		}
	}

	/* Per-pair filters naming it. */
	g_hash_table_iter_init (&iter, self->no_collide);
	while (g_hash_table_iter_next (&iter, &key, NULL))
	{
		guint64 k;

		k = *(guint64 *) key;
		if ((guint) (k >> 32) == body_id || (guint) (k & 0xffffffffu) == body_id)
			g_hash_table_iter_remove (&iter);
	}

	for (i = 0; i < self->planes->len; i++)
	{
		if (g_array_index (self->planes, guint, i) == slot)
		{
			g_array_remove_index (self->planes, i);
			break;
		}
	}
	release_body (self, body);
	body->used = FALSE;
	body->alive = FALSE;
	body->generation++;
	g_array_append_val (self->free_slots, slot);
	release_order (self, body);
	self->n_bodies--;
	return TRUE;
}

guint
lrg_dynamics_world_get_body_count (LrgDynamicsWorld *self)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), 0);
	return self->n_bodies;
}

GArray *
lrg_dynamics_world_get_body_ids (LrgDynamicsWorld *self)
{
	GArray *ids;
	guint i;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), NULL);
	ids = g_array_sized_new (FALSE, FALSE, sizeof (guint), self->n_bodies);
	for (i = 0; i < self->n_slots; i++)
	{
		guint id;

		if (!self->bodies[i].used)
			continue;
		id = body_id_of (self, i);
		g_array_append_val (ids, id);
	}
	return ids;
}

gboolean
lrg_dynamics_world_get_body_kind (LrgDynamicsWorld     *self,
                                  guint                 body_id,
                                  LrgDynamicsBodyKind  *kind,
                                  GError              **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (kind != NULL, FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	*kind = body->kind;
	return TRUE;
}

gboolean
lrg_dynamics_world_set_body_kind (LrgDynamicsWorld     *self,
                                  guint                 body_id,
                                  LrgDynamicsBodyKind   kind,
                                  gfloat                mass,
                                  GError              **error)
{
	DynBody *body;
	LrgDynamicsBodyKind before;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = alive_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (body->skind == DYN_SHAPE_INERTIAL)
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics contactless bodies stay dynamic");
	if (kind == LRG_DYNAMICS_BODY_DYNAMIC && mass == 0.0f)
		mass = body->mass;
	if (!mass_accepted (kind, kind == LRG_DYNAMICS_BODY_DYNAMIC ? mass : 0.0f, error))
		return FALSE;
	if (!kind_shape_ok (kind, body->shape, error))
		return FALSE;
	before = body->kind;
	body->kind = kind;
	if (body->skind == DYN_SHAPE_GENERIC)
	{
		if (!apply_shape_mass (body, body->shape, mass, error))
		{
			body->kind = before;
			return FALSE;
		}
	}
	else
	{
		store_isotropic (body, mass, body->radius);
		refresh_mass (body);
	}
	if (kind == LRG_DYNAMICS_BODY_STATIC)
	{
		memset (body->sb.linear_velocity, 0, sizeof (body->sb.linear_velocity));
		memset (body->sb.angular_velocity, 0, sizeof (body->sb.angular_velocity));
	}
	body->sleeping = FALSE;
	body->quiet = 0;
	sync_flags (self, body);
	wake_neighbours (self, slot_index (self, body));
	return TRUE;
}

LrgPhysicsShape *
lrg_dynamics_world_get_shape (LrgDynamicsWorld *self,
                              guint             body_id)
{
	guint slot;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), NULL);
	slot = slot_of (self, body_id);
	if (slot == DYN_NO_SLOT)
		return NULL;
	return self->bodies[slot].shape;
}

gboolean
lrg_dynamics_world_set_shape (LrgDynamicsWorld *self,
                              guint             body_id,
                              LrgPhysicsShape  *shape,
                              GError          **error)
{
	DynBody *body;
	LrgPhysicsShape *old;
	gfloat old_rot[4];
	gfloat old_com[3];
	DynShape old_kind;
	guint slot;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (LRG_IS_PHYSICS_SHAPE (shape), FALSE);
	if (self->in_substep)
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics shapes cannot change during a substep");
	body = alive_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (body->skind == DYN_SHAPE_INERTIAL)
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics contactless bodies have no shape");
	if (lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_PLANE)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics shapes cannot change into a plane");
	if (!kind_shape_ok (body->kind, shape, error))
		return FALSE;
	slot = slot_index (self, body);
	old = body->shape;
	old_kind = body->skind;
	copy4 (old_rot, body->shape_rot);
	copy3 (old_com, body->sb.com_local);
	body->shape = g_object_ref (shape);
	body->skind = DYN_SHAPE_GENERIC;
	body->shape_rot[0] = 0.0f;
	body->shape_rot[1] = 0.0f;
	body->shape_rot[2] = 0.0f;
	body->shape_rot[3] = 1.0f;
	if (!apply_shape_mass (body, shape, body->mass, error))
	{
		g_object_unref (body->shape);
		body->shape = old;
		body->skind = old_kind;
		copy4 (body->shape_rot, old_rot);
		copy3 (body->sb.com_local, old_com);
		return FALSE;
	}
	g_clear_object (&old);
	if (body->debug_mesh != NULL)
		g_array_unref (body->debug_mesh);
	body->debug_mesh = NULL;
	purge_slot (self, slot, TRUE);
	drop_proxy (self, body);
	sync_proxy (self, body, 0.0f);
	wake_body (self, body);
	return TRUE;
}

gboolean
lrg_dynamics_world_set_heights (LrgDynamicsWorld *self,
                                guint             body_id,
                                guint             x,
                                guint             z,
                                guint             n_x,
                                guint             n_z,
                                const gfloat     *heights,
                                guint             n_heights,
                                GError          **error)
{
	DynBody *body;
	gfloat   scale[3];
	gfloat   low[3];
	gfloat   high[3];
	gfloat   mn[3];
	gfloat   mx[3];
	gfloat   margin;
	guint    i;
	guint    k;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	if (self->in_substep)
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics shapes cannot change during a substep");
	body = alive_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (body->shape == NULL || !lrg_physics_shape_get_heightfield_size (body->shape, NULL, NULL, scale))
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "the dynamics body is no heightfield");
	if (!lrg_physics_shape_heightfield_set_heights (body->shape, x, z, n_x, n_z, heights, n_heights, error))
		return FALSE;
	if (body->debug_mesh != NULL)
		g_array_unref (body->debug_mesh);
	body->debug_mesh = NULL;
	/* the contacts stay: triangles keep their numbers, and the next step finds them where
	 * they are now */
	sync_proxy (self, body, 0.0f);

	/* What sleeps on what has changed wakes up.  The box of it, in the world: */
	if (!body_bounds (body, low, high))
		return TRUE;
	{
		const gfloat x0 = ((gfloat)x - 1.0f) * scale[0];
		const gfloat x1 = (gfloat)(x + n_x) * scale[0];
		const gfloat z0 = ((gfloat)z - 1.0f) * scale[2];
		const gfloat z1 = (gfloat)(z + n_z) * scale[2];
		gfloat bmin[3];
		gfloat bmax[3];
		gfloat m[16];

		shape_xf (body, m);
		lrg_physics_shape_get_local_bounds (body->shape, bmin, bmax);
		for (i = 0; i < 8u; i++)
		{
			const gfloat corner[3] = { (i & 1u) ? x1 : x0, (i & 2u) ? bmax[1] : bmin[1], (i & 4u) ? z1 : z0 };
			gfloat at[3];

			lrg_math3d_transform_point (m, corner, at);
			for (k = 0; k < 3u; k++)
			{
				low[k] = i == 0 ? at[k] : MIN (low[k], at[k]);
				high[k] = i == 0 ? at[k] : MAX (high[k], at[k]);
			}
		}
	}
	margin = 2.0f * lrg_dyn_contact_solver_settings (self->solver)->speculative_distance;
	for (i = 0; i < self->n_slots; i++)
	{
		DynBody *other = &self->bodies[i];

		if (!other->used || !other->alive || other == body)
			continue;
		/* two that never move have no contact, and neither sleeps: a ground of many tiles
		 * would look at all of them for each that changes */
		if (body->kind == LRG_DYNAMICS_BODY_STATIC && other->kind == LRG_DYNAMICS_BODY_STATIC)
			continue;
		if (!body_bounds (other, mn, mx))
			continue;
		/* not by its height: what lay on ground that is lower now is above it */
		if (mx[0] + margin < low[0] || mn[0] - margin > high[0] || mx[2] + margin < low[2] || mn[2] - margin > high[2])
			continue;
		if (other->sleeping)
			wake_slot (self, i);
		/* contacts of a body that has not moved are used again; these are looked for anew */
		for (k = manifold_lower_bound (self->manifolds, pair_key (slot_index (self, body), i)); k < self->manifolds->len; k++)
		{
			LrgDynManifold *m = &g_array_index (self->manifolds, LrgDynManifold, k);

			if (m->key != pair_key (slot_index (self, body), i))
				break;
			m->cacheable = FALSE;
		}
	}
	return TRUE;
}

gfloat
lrg_dynamics_world_get_mass (LrgDynamicsWorld *self,
                             guint             body_id)
{
	guint slot;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), 0.0f);
	slot = slot_of (self, body_id);
	if (slot == DYN_NO_SLOT || self->bodies[slot].kind != LRG_DYNAMICS_BODY_DYNAMIC)
		return 0.0f;
	return self->bodies[slot].mass;
}

gboolean
lrg_dynamics_world_set_mass (LrgDynamicsWorld *self,
                             guint             body_id,
                             gfloat            mass,
                             GError          **error)
{
	DynBody *body;
	gfloat scale;
	guint k;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = alive_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (body->kind != LRG_DYNAMICS_BODY_DYNAMIC || !(body->mass > 0.0f))
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics mass requires a dynamic body");
	if (!finite1 (mass) || !(mass > 0.0f))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics mass must be finite and positive");
	scale = mass / body->mass;
	for (k = 0; k < 9u; k++)
		body->inertia_local[k] *= scale;
	body->mass = mass;
	refresh_mass (body);
	return TRUE;
}

/* Whether a tensor is symmetric, but for rounding, and takes energy to turn
 * about every axis (Sylvester). */
static gboolean
is_inertia (const gfloat *m)
{
	const gdouble a = m[0];
	const gdouble b = m[4];
	const gdouble c = m[8];
	const gdouble most = MAX (MAX (a, b), c);
	const gdouble p = 0.5 * ((gdouble) m[1] + m[3]);
	const gdouble q = 0.5 * ((gdouble) m[2] + m[6]);
	const gdouble r = 0.5 * ((gdouble) m[5] + m[7]);

	if (!(a > 0.0) || !(b > 0.0) || !(c > 0.0) || fabs ((gdouble) m[1] - m[3]) > 1e-4 * most ||
	    fabs ((gdouble) m[2] - m[6]) > 1e-4 * most || fabs ((gdouble) m[5] - m[7]) > 1e-4 * most)
		return FALSE;
	return a * b - p * p > 0.0 && a * (b * c - r * r) - p * (p * c - r * q) + q * (p * r - b * q) > 0.0;
}

gboolean
lrg_dynamics_world_set_mass_properties (LrgDynamicsWorld *self,
                                        guint             body_id,
                                        gfloat            mass,
                                        const gfloat     *center,
                                        const gfloat     *inertia,
                                        GError          **error)
{
	DynBody *body;
	gfloat inverse[9];
	gfloat before[3];
	gfloat after[3];
	guint k;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (center != NULL && inertia != NULL, FALSE);
	body = alive_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (body->kind != LRG_DYNAMICS_BODY_DYNAMIC)
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics mass requires a dynamic body");
	if (!finite1 (mass) || !(mass > 0.0f) || !finite3 (center))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics mass must be finite and positive");
	for (k = 0; k < 9u; k++)
		if (!finite1 (inertia[k]))
			return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics inertia must be finite");
	if (!is_inertia (inertia) || !lrg_dyn_mat3_invert (inertia, inverse))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics inertia must be symmetric and positive");
	/* the shape stays where it is: the centre moves in it, and is as fast as
	 * the place it comes to */
	lrg_dyn_quat_rotate (body->sb.orientation, body->sb.com_local, before);
	lrg_dyn_quat_rotate (body->sb.orientation, center, after);
	for (k = 0; k < 3u; k++)
		after[k] -= before[k];
	body->sb.linear_velocity[0] += body->sb.angular_velocity[1] * after[2] - body->sb.angular_velocity[2] * after[1];
	body->sb.linear_velocity[1] += body->sb.angular_velocity[2] * after[0] - body->sb.angular_velocity[0] * after[2];
	body->sb.linear_velocity[2] += body->sb.angular_velocity[0] * after[1] - body->sb.angular_velocity[1] * after[0];
	for (k = 0; k < 3u; k++)
		body->sb.position[k] += after[k];
	copy3 (body->sb.com_local, center);
	memcpy (body->inertia_local, inertia, sizeof (body->inertia_local));
	body->mass = mass;
	refresh_mass (body);
	return TRUE;
}

/* The contact points of a body are kept from its balance point: moves them when
 * that moves, and has them looked for again. */
static void
move_contact_points (LrgDynamicsWorld *self,
                     guint             slot,
                     const gfloat     *by)
{
	guint i;
	guint k;
	guint q;

	for (i = 0; i < self->manifolds->len; i++)
	{
		LrgDynManifold *m;

		m = &g_array_index (self->manifolds, LrgDynManifold, i);
		if (m->a != slot && m->b != slot)
			continue;
		m->cacheable = FALSE;
		for (q = 0; q < m->n_points; q++)
			for (k = 0; k < 3u; k++)
			{
				if (m->a == slot)
					m->points[q].local_a[k] -= by[k];
				if (m->b == slot)
					m->points[q].local_b[k] -= by[k];
			}
	}
}

static gboolean
slot_touches (LrgDynamicsWorld *self,
              guint             slot)
{
	guint i;

	for (i = 0; i < self->manifolds->len; i++)
	{
		const LrgDynManifold *m;

		m = &g_array_index (self->manifolds, LrgDynManifold, i);
		if ((m->a == slot || m->b == slot) && (m->flags & LRG_DYN_MANIFOLD_TOUCHING) != 0u)
			return TRUE;
	}
	return FALSE;
}

/* @v turned by the world inertia of a body whose local one is @inertia */
static void
world_inertia_mul (const LrgSolverBody *sb,
                   const gfloat        *inertia,
                   const gfloat        *v,
                   gfloat              *out)
{
	gfloat local[3];
	gfloat turned[3];

	lrg_dyn_quat_inv_rotate (sb->orientation, v, local);
	lrg_dyn_mat3_mul_vec (inertia, local, turned);
	lrg_dyn_quat_rotate (sb->orientation, turned, out);
}

gboolean
lrg_dynamics_world_change_mass (LrgDynamicsWorld       *self,
                                guint                   body_id,
                                LrgDynamicsMassChange   how,
                                gfloat                  mass,
                                const gfloat           *center,
                                const gfloat           *inertia,
                                const gfloat           *velocity,
                                GError                **error)
{
	DynBody *body;
	LrgSolverBody old;
	gfloat old_inertia[9];
	gfloat old_mass;
	gfloat by[3];
	gfloat step[3];
	gfloat spin[3];
	guint slot;
	guint k;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (center != NULL && inertia != NULL, FALSE);
	if (self->in_substep)
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics mass cannot change within a substep");
	if (velocity != NULL && !finite3 (velocity))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics velocity must be finite");
	body = alive_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	old = body->sb;
	old_mass = body->mass;
	memcpy (old_inertia, body->inertia_local, sizeof (old_inertia));
	/* the shape stays, every point of it goes on as fast as it was: right for
	 * what leaves with the speed it had */
	if (!lrg_dynamics_world_set_mass_properties (self, body_id, mass, center, inertia, error))
		return FALSE;
	slot = slot_index (self, body);
	for (k = 0; k < 3u; k++)
	{
		by[k] = center[k] - old.com_local[k];
		step[k] = body->sb.position[k] - old.position[k];
	}

	if (how == LRG_DYNAMICS_MASS_JOINS && mass > old_mass && velocity != NULL)
	{
		/* what comes in brings its own momentum: it and that of the body are the
		 * new one's, straight and about the new balance point */
		const gfloat more = mass - old_mass;
		gfloat about[3];
		gfloat turn[3];
		gfloat add[3];
		gfloat arm[3];

		world_inertia_mul (&old, old_inertia, old.angular_velocity, turn);
		/* the body as it was, moving past the new point */
		cross3 (step, old.linear_velocity, about);
		for (k = 0; k < 3u; k++)
		{
			turn[k] -= old_mass * about[k];
			/* where the new stuff balances: from both centres */
			arm[k] = step[k] * old_mass / more;
			add[k] = velocity[k];
			body->sb.linear_velocity[k] = (old_mass * old.linear_velocity[k] + more * velocity[k]) / mass;
		}
		cross3 (arm, add, about);
		for (k = 0; k < 3u; k++)
			turn[k] += more * about[k];
		lrg_dyn_mat3_mul_vec (body->sb.inv_inertia, turn, body->sb.angular_velocity);
	}
	else if (how == LRG_DYNAMICS_MASS_SHIFTS)
	{
		/* inside of one body nothing pushes from outside: the balance point goes
		 * on as it did and so does the spin */
		copy3 (body->sb.linear_velocity, old.linear_velocity);
		world_inertia_mul (&old, old_inertia, old.angular_velocity, spin);
		lrg_dyn_mat3_mul_vec (body->sb.inv_inertia, spin, body->sb.angular_velocity);
		/* in free flight the hull gives way; what stands or lies stays put */
		if (!slot_touches (self, slot))
			copy3 (body->sb.position, old.position);
	}
	if (by[0] != 0.0f || by[1] != 0.0f || by[2] != 0.0f)
		move_contact_points (self, slot, by);
	wake_body (self, body);
	return TRUE;
}

void
lrg_dynamics_world_set_pair_func (LrgDynamicsWorld    *self,
                                  LrgDynamicsPairFunc  func,
                                  gpointer             user_data,
                                  GDestroyNotify       destroy)
{
	gpointer old_data;
	GDestroyNotify old_destroy;

	g_return_if_fail (LRG_IS_DYNAMICS_WORLD (self));
	old_data = self->pair_data;
	old_destroy = self->pair_destroy;
	self->pair_func = func;
	self->pair_data = user_data;
	self->pair_destroy = destroy;
	if (func == NULL)
	{
		guint i;

		for (i = 0; i < self->manifolds->len; i++)
		{
			LrgDynManifold *m;

			m = &g_array_index (self->manifolds, LrgDynManifold, i);
			mix_materials (self, m);
			forget_pair (m);
		}
	}
	if (old_destroy != NULL)
		old_destroy (old_data);
}

gboolean
lrg_dynamics_world_get_center_of_mass (LrgDynamicsWorld *self,
                                       guint             body_id,
                                       gfloat           *center,
                                       GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (center != NULL, FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	copy3 (center, body->sb.position);
	return TRUE;
}

gboolean
lrg_dynamics_world_set_body_layer (LrgDynamicsWorld *self,
                                   guint             body_id,
                                   guint             layer,
                                   guint32           mask,
                                   GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (layer >= LRG_PHYSICS_LAYERS_MAX)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics layer %u is not below %u",
		                  layer, LRG_PHYSICS_LAYERS_MAX);
	body->layer = layer;
	body->mask = mask;
	if (body->proxy != LRG_BROADPHASE_NULL_PROXY)
		lrg_broadphase_set_proxy_layer (self->broadphase, body->proxy, layer, mask);
	wake_body (self, body);
	return TRUE;
}

gboolean
lrg_dynamics_world_get_body_layer (LrgDynamicsWorld *self,
                                   guint             body_id,
                                   guint            *layer,
                                   guint32          *mask,
                                   GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (layer != NULL)
		*layer = body->layer;
	if (mask != NULL)
		*mask = body->mask;
	return TRUE;
}

void
lrg_dynamics_world_set_layers (LrgDynamicsWorld *self,
                               LrgPhysicsLayers *layers)
{
	g_return_if_fail (LRG_IS_DYNAMICS_WORLD (self));
	g_return_if_fail (layers == NULL || LRG_IS_PHYSICS_LAYERS (layers));
	g_set_object (&self->layers, layers);
	lrg_broadphase_set_layers (self->broadphase, layers);
}

LrgPhysicsLayers *
lrg_dynamics_world_get_layers (LrgDynamicsWorld *self)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), NULL);
	return self->layers;
}

/* the settings block and the world share one substep cap */
G_STATIC_ASSERT (LRG_PHYSICS_SETTINGS_MAX_SUBSTEPS == LRG_DYNAMICS_MAX_SUBSTEPS);

gboolean
lrg_dynamics_world_apply_settings (LrgDynamicsWorld          *self,
                                   const LrgPhysicsSettings  *settings,
                                   LrgPhysicsLayers          *layers,
                                   GError                   **error)
{
	LrgPhysicsSettings defaults;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (layers == NULL || LRG_IS_PHYSICS_LAYERS (layers), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (settings == NULL)
	{
		lrg_physics_settings_init_default (&defaults);
		settings = &defaults;
	}

	/* validate everything up front so a bad block changes nothing; the
	 * setters below then cannot fail */
	if (!lrg_physics_settings_validate (settings, error))
		return FALSE;
	copy3 (self->gravity, settings->gravity);
	self->fixed_dt = settings->fixed_dt;
	self->max_substeps = settings->max_substeps;
	lrg_contact_solver_set_velocity_iterations (self->solver, settings->iterations);
	self->sleep_speed2 = settings->sleep_threshold;
	self->sleep_after = settings->sleep_substeps;
	if (layers != NULL)
		lrg_dynamics_world_set_layers (self, layers);
	return TRUE;
}

void
lrg_dynamics_world_get_settings (LrgDynamicsWorld   *self,
                                 LrgPhysicsSettings *out_settings)
{
	g_return_if_fail (LRG_IS_DYNAMICS_WORLD (self));
	g_return_if_fail (out_settings != NULL);

	memset (out_settings, 0, sizeof (LrgPhysicsSettings));
	copy3 (out_settings->gravity, self->gravity);
	out_settings->fixed_dt = self->fixed_dt;
	out_settings->max_substeps = self->max_substeps;
	out_settings->iterations = lrg_contact_solver_get_velocity_iterations (self->solver);
	out_settings->sleep_threshold = self->sleep_speed2;
	out_settings->sleep_substeps = self->sleep_after;
}

gboolean
lrg_dynamics_world_set_collision_between (LrgDynamicsWorld *self,
                                          guint             body_a,
                                          guint             body_b,
                                          gboolean          collide,
                                          GError          **error)
{
	guint64 key;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	if (body_known (self, body_a, error) == NULL || body_known (self, body_b, error) == NULL)
		return FALSE;
	if (body_a == body_b)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics pair filter needs two different bodies");
	key = pair_key (body_a, body_b);
	if (collide)
		g_hash_table_remove (self->no_collide, &key);
	else
		g_hash_table_add (self->no_collide, g_memdup2 (&key, sizeof (key)));
	return TRUE;
}

gboolean
lrg_dynamics_world_set_body_material (LrgDynamicsWorld *self,
                                      guint             body_id,
                                      gfloat            friction,
                                      gfloat            restitution,
                                      GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (!finite1 (friction) || friction < 0.0f)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics friction must be zero or positive");
	if (!finite1 (restitution) || restitution < 0.0f || restitution > 1.0f)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics restitution must be in [0, 1]");
	body->friction = friction;
	body->restitution = restitution;
	body->material_set = TRUE;
	return TRUE;
}

gboolean
lrg_dynamics_world_get_body_material (LrgDynamicsWorld *self,
                                      guint             body_id,
                                      gfloat           *friction,
                                      gfloat           *restitution,
                                      GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (friction != NULL)
		*friction = body->material_set ? body->friction : self->friction;
	if (restitution != NULL)
		*restitution = body->material_set ? body->restitution : self->restitution;
	return TRUE;
}

gboolean
lrg_dynamics_world_set_damping (LrgDynamicsWorld *self,
                                guint             body_id,
                                gfloat            linear,
                                gfloat            angular,
                                GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (!finite1 (linear) || !finite1 (angular) || linear < 0.0f || angular < 0.0f)
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics damping must be finite and non-negative");
	body->linear_damping = linear;
	body->angular_damping = angular;
	return TRUE;
}

gboolean
lrg_dynamics_world_set_gravity_factor (LrgDynamicsWorld *self,
                                       guint             body_id,
                                       gfloat            factor,
                                       GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (!finite1 (factor))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics gravity factor is not finite");
	body->gravity_factor = factor;
	wake_body (self, body);
	return TRUE;
}

gboolean
lrg_dynamics_world_set_ccd (LrgDynamicsWorld *self,
                            guint             body_id,
                            gboolean          enabled,
                            GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (enabled && body->shape == NULL)
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics CCD needs a body with a shape");
	body->ccd = enabled ? TRUE : FALSE;
	return TRUE;
}

gboolean
lrg_dynamics_world_get_ccd (LrgDynamicsWorld *self,
                            guint             body_id)
{
	guint slot;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	slot = slot_of (self, body_id);
	return slot != DYN_NO_SLOT && self->bodies[slot].ccd;
}

gboolean
lrg_dynamics_world_set_sensor (LrgDynamicsWorld *self,
                               guint             body_id,
                               gboolean          sensor,
                               GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (body->shape == NULL || body->is_plane)
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics sensors need a non-plane shape");
	sensor = sensor ? TRUE : FALSE;
	if (body->sensor == sensor)
		return TRUE;
	if (self->in_substep)
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics sensor flag cannot change during a substep");
	purge_slot (self, slot_index (self, body), TRUE);
	body->sensor = sensor;
	wake_body (self, body);
	return TRUE;
}

gboolean
lrg_dynamics_world_get_sensor (LrgDynamicsWorld *self,
                               guint             body_id)
{
	guint slot;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	slot = slot_of (self, body_id);
	return slot != DYN_NO_SLOT && self->bodies[slot].sensor;
}

GArray *
lrg_dynamics_world_get_sensor_overlaps (LrgDynamicsWorld *self,
                                        guint             body_id)
{
	GArray *out;
	guint slot;
	guint i;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), NULL);
	out = g_array_new (FALSE, FALSE, sizeof (guint));
	slot = slot_of (self, body_id);
	if (slot == DYN_NO_SLOT)
		return out;
	for (i = 0; i < self->sensor_pairs->len; i++)
	{
		guint64 key;
		guint other;

		key = g_array_index (self->sensor_pairs, guint64, i);
		if ((guint) (key >> 32) != slot)
			continue;
		other = body_id_of (self, (guint) (key & 0xffffffffu));
		g_array_append_val (out, other);
	}
	return out;
}

void
lrg_dynamics_world_set_user_data (LrgDynamicsWorld *self,
                                  guint             body_id,
                                  guint64           user_data)
{
	guint slot;

	g_return_if_fail (LRG_IS_DYNAMICS_WORLD (self));
	slot = slot_of (self, body_id);
	if (slot != DYN_NO_SLOT)
		self->bodies[slot].user_data = user_data;
}

guint64
lrg_dynamics_world_get_user_data (LrgDynamicsWorld *self,
                                  guint             body_id)
{
	guint slot;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), 0);
	slot = slot_of (self, body_id);
	return (slot != DYN_NO_SLOT) ? self->bodies[slot].user_data : 0;
}

gboolean
lrg_dynamics_world_set_allow_sleep (LrgDynamicsWorld *self,
                                    guint             body_id,
                                    gboolean          allow,
                                    GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	body->allow_sleep = allow ? TRUE : FALSE;
	if (!allow)
		wake_body (self, body);
	return TRUE;
}

gboolean
lrg_dynamics_world_wake_body (LrgDynamicsWorld *self,
                              guint             body_id,
                              GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	wake_body (self, body);
	return TRUE;
}

gboolean
lrg_dynamics_world_move_kinematic (LrgDynamicsWorld *self,
                                   guint             body_id,
                                   const gfloat     *position,
                                   const gfloat     *orientation,
                                   gfloat            dt,
                                   GError          **error)
{
	DynBody *body;
	gfloat q[4];
	gfloat conj[4];
	gfloat dq[4];
	gfloat target_com[3];
	gfloat r[3];
	gfloat s;
	gfloat angle;
	guint k;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (position != NULL, FALSE);
	body = alive_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (body->kind != LRG_DYNAMICS_BODY_KINEMATIC || body->frozen)
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics move_kinematic requires a kinematic body");
	if (!finite3 (position) || !finite1 (dt) || !(dt > 0.0f))
		return dyn_error (error, LRG_DYNAMICS_ERROR_INVALID, "dynamics kinematic target and dt must be finite, dt positive");
	if (orientation != NULL)
	{
		if (!read_orientation (orientation, q, error))
			return FALSE;
	}
	else
	{
		copy4 (q, body->sb.orientation);
	}

	/* Linear: the centre of mass at the target pose. */
	lrg_dyn_quat_rotate (q, body->sb.com_local, r);
	target_com[0] = position[0] + r[0];
	target_com[1] = position[1] + r[1];
	target_com[2] = position[2] + r[2];
	for (k = 0; k < 3u; k++)
		body->sb.linear_velocity[k] = (target_com[k] - body->sb.position[k]) / dt;

	/* Angular: the shortest rotation from the current to the target. */
	conj[0] = -body->sb.orientation[0];
	conj[1] = -body->sb.orientation[1];
	conj[2] = -body->sb.orientation[2];
	conj[3] = body->sb.orientation[3];
	lrg_dyn_quat_mul (q, conj, dq);
	if (dq[3] < 0.0f)
		for (k = 0; k < 4u; k++)
			dq[k] = -dq[k];
	s = sqrtf (dq[0] * dq[0] + dq[1] * dq[1] + dq[2] * dq[2]);
	if (s < 1.0e-7f)
	{
		memset (body->sb.angular_velocity, 0, sizeof (body->sb.angular_velocity));
	}
	else
	{
		angle = 2.0f * atan2f (s, dq[3]);
		for (k = 0; k < 3u; k++)
			body->sb.angular_velocity[k] = dq[k] / s * angle / dt;
	}
	return TRUE;
}

gboolean
lrg_dynamics_world_get_body_aabb (LrgDynamicsWorld *self,
                                  guint             body_id,
                                  gfloat           *minimum,
                                  gfloat           *maximum,
                                  GError          **error)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (minimum != NULL && maximum != NULL, FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	if (!body_bounds (body, minimum, maximum))
		return dyn_error (error, LRG_DYNAMICS_ERROR_STATE, "dynamics body %u has no shape", body_id);
	return TRUE;
}

gboolean
lrg_dynamics_world_get_transform (LrgDynamicsWorld *self,
                                  guint             body_id,
                                  gfloat           *matrix,
                                  GError          **error)
{
	DynBody *body;
	gfloat origin[3];

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (matrix != NULL, FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	body_origin (body, origin);
	make_xf (body->sb.orientation, origin, matrix);
	return TRUE;
}

gfloat
lrg_dynamics_world_get_interpolation_alpha (LrgDynamicsWorld *self)
{
	gfloat alpha;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), 0.0f);
	alpha = self->accumulator / self->fixed_dt;
	return clampf (alpha, 0.0f, 0.9999f);
}

gboolean
lrg_dynamics_world_get_interpolated_pose (LrgDynamicsWorld *self,
                                          guint             body_id,
                                          gfloat           *position,
                                          gfloat           *orientation,
                                          GError          **error)
{
	DynBody *body;
	gfloat alpha;
	gfloat origin[3];
	gfloat d;
	guint k;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (position != NULL && orientation != NULL, FALSE);
	body = body_known (self, body_id, error);
	if (body == NULL)
		return FALSE;
	alpha = lrg_dynamics_world_get_interpolation_alpha (self);
	body_origin (body, origin);
	for (k = 0; k < 3u; k++)
		position[k] = body->prev_origin[k] + (origin[k] - body->prev_origin[k]) * alpha;
	d = body->prev_orientation[0] * body->sb.orientation[0] + body->prev_orientation[1] * body->sb.orientation[1] +
	    body->prev_orientation[2] * body->sb.orientation[2] + body->prev_orientation[3] * body->sb.orientation[3];
	for (k = 0; k < 4u; k++)
		orientation[k] = body->prev_orientation[k] * (1.0f - alpha) +
		                 body->sb.orientation[k] * ((d < 0.0f) ? -alpha : alpha);
	lrg_dyn_quat_normalize (orientation);
	return TRUE;
}

LrgContactSolver *
lrg_dynamics_world_get_contact_solver (LrgDynamicsWorld *self)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), NULL);
	return self->solver;
}

LrgBroadphase *
lrg_dynamics_world_get_broadphase (LrgDynamicsWorld *self)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), NULL);
	return self->broadphase;
}

/* ==========================================================================
 * Queries
 * ========================================================================== */

static gboolean
query_body_ok (LrgDynamicsWorld *self,
               guint             slot,
               guint32           layer_mask,
               guint             ignore_slot,
               gboolean          sensors)
{
	DynBody *body;

	if (slot >= self->n_slots || slot == ignore_slot)
		return FALSE;
	body = &self->bodies[slot];
	if (!body->used || !body->alive || body->shape == NULL)
		return FALSE;
	if (body->sensor && !sensors)
		return FALSE;
	return (layer_mask & LRG_PHYSICS_LAYER_BIT (body->layer)) != 0u;
}

static guint
ignore_slot_of (LrgDynamicsWorld *self,
                guint             ignore_body)
{
	return (ignore_body == G_MAXUINT) ? DYN_NO_SLOT : slot_of (self, ignore_body);
}

typedef struct
{
	LrgDynamicsWorld *self;
	const gfloat     *origin;
	const gfloat     *direction;
	guint32           mask;
	guint             ignore;
	gboolean          all;
	gboolean          found;
	gfloat            best;
	LrgRayHit         hit;
	GArray           *hits;
} RayCtx;

static gfloat
ray_test (RayCtx *ctx,
          guint   slot,
          gfloat  max_fraction)
{
	DynBody *body;
	gfloat xf[16];
	LrgRayHit hit;

	if (!query_body_ok (ctx->self, slot, ctx->mask, ctx->ignore, FALSE))
		return max_fraction;
	body = &ctx->self->bodies[slot];
	shape_xf (body, xf);
	lrg_ray_hit_reset (&hit);
	if (!lrg_collide_ray (body->shape, xf, ctx->origin, ctx->direction, max_fraction, &hit))
		return max_fraction;
	hit.body = body_id_of (ctx->self, slot);
	if (ctx->all)
	{
		g_array_append_val (ctx->hits, hit);
		return max_fraction;
	}
	if (!ctx->found || hit.fraction < ctx->best)
	{
		ctx->found = TRUE;
		ctx->best = hit.fraction;
		ctx->hit = hit;
	}
	return ctx->best;
}

static gfloat
ray_candidate (guint    proxy,
               guint    user_id,
               gfloat   t_enter,
               gpointer data)
{
	RayCtx *ctx;

	(void) proxy;
	(void) t_enter;
	ctx = (RayCtx *) data;
	return ray_test (ctx, user_id, ctx->best);
}

static void
ray_planes (RayCtx *ctx)
{
	guint p;

	for (p = 0; p < ctx->self->planes->len; p++)
		ray_test (ctx, g_array_index (ctx->self->planes, guint, p), ctx->best);
}

gboolean
lrg_dynamics_world_raycast (LrgDynamicsWorld *self,
                            const gfloat     *origin,
                            const gfloat     *direction,
                            gfloat            max_fraction,
                            guint32           layer_mask,
                            guint             ignore_body,
                            LrgRayHit        *hit)
{
	RayCtx ctx;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (origin != NULL && direction != NULL, FALSE);
	if (!finite3 (origin) || !finite3 (direction) || !(max_fraction > 0.0f) || len3 (direction) <= 0.0f)
		return FALSE;
	memset (&ctx, 0, sizeof (ctx));
	ctx.self = self;
	ctx.origin = origin;
	ctx.direction = direction;
	ctx.mask = layer_mask;
	ctx.ignore = ignore_slot_of (self, ignore_body);
	ctx.best = max_fraction;
	lrg_broadphase_cast_ray (self->broadphase, origin, direction, max_fraction, layer_mask, ray_candidate, &ctx);
	ray_planes (&ctx);
	if (ctx.found && hit != NULL)
		*hit = ctx.hit;
	return ctx.found;
}

static gint
compare_hits (gconstpointer a,
              gconstpointer b)
{
	const LrgRayHit *x;
	const LrgRayHit *y;

	x = (const LrgRayHit *) a;
	y = (const LrgRayHit *) b;
	if (x->fraction < y->fraction)
		return -1;
	if (x->fraction > y->fraction)
		return 1;
	return (x->body < y->body) ? -1 : ((x->body > y->body) ? 1 : 0);
}

GArray *
lrg_dynamics_world_raycast_all (LrgDynamicsWorld *self,
                                const gfloat     *origin,
                                const gfloat     *direction,
                                gfloat            max_fraction,
                                guint32           layer_mask,
                                guint             ignore_body)
{
	RayCtx ctx;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), NULL);
	g_return_val_if_fail (origin != NULL && direction != NULL, NULL);
	memset (&ctx, 0, sizeof (ctx));
	ctx.hits = g_array_new (FALSE, FALSE, sizeof (LrgRayHit));
	if (!finite3 (origin) || !finite3 (direction) || !(max_fraction > 0.0f) || len3 (direction) <= 0.0f)
		return ctx.hits;
	ctx.self = self;
	ctx.origin = origin;
	ctx.direction = direction;
	ctx.mask = layer_mask;
	ctx.ignore = ignore_slot_of (self, ignore_body);
	ctx.best = max_fraction;
	ctx.all = TRUE;
	lrg_broadphase_cast_ray (self->broadphase, origin, direction, max_fraction, layer_mask, ray_candidate, &ctx);
	ray_planes (&ctx);
	g_array_sort (ctx.hits, compare_hits);
	return ctx.hits;
}

typedef struct
{
	LrgDynamicsWorld *self;
	LrgPhysicsShape  *shape;
	const gfloat     *xf_from;
	const gfloat     *xf_to;
	gfloat            scale;     /* max_fraction: toi * scale = t */
	guint32           mask;
	guint             ignore;
	gboolean          found;
	gfloat            best;      /* in t units */
	LrgRayHit         hit;
} CastCtx;

static void
cast_test (CastCtx *ctx,
           guint    slot)
{
	DynBody *body;
	gfloat xt[16];
	gfloat toi;
	LrgRayHit hit;

	if (!query_body_ok (ctx->self, slot, ctx->mask, ctx->ignore, FALSE))
		return;
	body = &ctx->self->bodies[slot];
	shape_xf (body, xt);
	toi = 1.0f;
	lrg_ray_hit_reset (&hit);
	if (!lrg_collide_cast (ctx->shape, ctx->xf_from, ctx->xf_to, body->shape, xt, &toi, &hit))
		return;
	if (ctx->found && toi * ctx->scale >= ctx->best)
		return;
	ctx->found = TRUE;
	ctx->best = toi * ctx->scale;
	hit.fraction = ctx->best;
	hit.body = body_id_of (ctx->self, slot);
	ctx->hit = hit;
}

static gfloat
cast_candidate (guint    proxy,
                guint    user_id,
                gfloat   t_enter,
                gpointer data)
{
	CastCtx *ctx;

	(void) proxy;
	ctx = (CastCtx *) data;
	if (ctx->found && t_enter > ctx->best)
		return ctx->best;
	cast_test (ctx, user_id);
	return ctx->found ? ctx->best : ctx->scale;
}

gboolean
lrg_dynamics_world_shape_cast (LrgDynamicsWorld *self,
                               LrgPhysicsShape  *shape,
                               const gfloat     *position,
                               const gfloat     *orientation,
                               const gfloat     *direction,
                               gfloat            max_fraction,
                               guint32           layer_mask,
                               guint             ignore_body,
                               LrgRayHit        *hit)
{
	CastCtx ctx;
	gfloat q[4];
	gfloat to[3];
	gfloat xf_from[16];
	gfloat xf_to[16];
	gfloat mn[3];
	gfloat mx[3];
	guint p;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	g_return_val_if_fail (LRG_IS_PHYSICS_SHAPE (shape), FALSE);
	g_return_val_if_fail (position != NULL && direction != NULL, FALSE);
	if (!finite3 (position) || !finite3 (direction) || !(max_fraction > 0.0f))
		return FALSE;
	if (!read_orientation (orientation, q, NULL))
		return FALSE;
	to[0] = position[0] + direction[0] * max_fraction;
	to[1] = position[1] + direction[1] * max_fraction;
	to[2] = position[2] + direction[2] * max_fraction;
	make_xf (q, position, xf_from);
	make_xf (q, to, xf_to);
	lrg_physics_shape_get_world_bounds (shape, xf_from, mn, mx);
	memset (&ctx, 0, sizeof (ctx));
	ctx.self = self;
	ctx.shape = shape;
	ctx.xf_from = xf_from;
	ctx.xf_to = xf_to;
	ctx.scale = max_fraction;
	ctx.mask = layer_mask;
	ctx.ignore = ignore_slot_of (self, ignore_body);
	ctx.best = max_fraction;
	lrg_broadphase_cast_aabb (self->broadphase, mn, mx, direction, max_fraction, layer_mask, cast_candidate, &ctx);
	for (p = 0; p < self->planes->len; p++)
		cast_test (&ctx, g_array_index (self->planes, guint, p));
	if (ctx.found && hit != NULL)
		*hit = ctx.hit;
	return ctx.found;
}

typedef struct
{
	LrgDynamicsWorld *self;
	GArray           *slots;
} CollectCtx;

static gboolean
collect_slot (guint    proxy,
              guint    user_id,
              gpointer data)
{
	CollectCtx *ctx;

	(void) proxy;
	ctx = (CollectCtx *) data;
	g_array_append_val (ctx->slots, user_id);
	return TRUE;
}

static gint
compare_uint (gconstpointer a,
              gconstpointer b)
{
	guint x;
	guint y;

	x = *(const guint *) a;
	y = *(const guint *) b;
	return (x < y) ? -1 : ((x > y) ? 1 : 0);
}

GArray *
lrg_dynamics_world_overlap_shape (LrgDynamicsWorld *self,
                                  LrgPhysicsShape  *shape,
                                  const gfloat     *position,
                                  const gfloat     *orientation,
                                  guint32           layer_mask,
                                  guint             ignore_body)
{
	CollectCtx ctx;
	GArray *out;
	gfloat q[4];
	gfloat xf[16];
	gfloat mn[3];
	gfloat mx[3];
	guint ignore;
	guint i;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), NULL);
	g_return_val_if_fail (LRG_IS_PHYSICS_SHAPE (shape), NULL);
	g_return_val_if_fail (position != NULL, NULL);
	out = g_array_new (FALSE, FALSE, sizeof (guint));
	if (!finite3 (position) || !read_orientation (orientation, q, NULL))
		return out;
	make_xf (q, position, xf);
	lrg_physics_shape_get_world_bounds (shape, xf, mn, mx);
	ctx.self = self;
	ctx.slots = g_array_new (FALSE, FALSE, sizeof (guint));
	lrg_broadphase_query_aabb (self->broadphase, mn, mx, layer_mask, collect_slot, &ctx);
	for (i = 0; i < self->planes->len; i++)
		g_array_append_val (ctx.slots, g_array_index (self->planes, guint, i));
	g_array_sort (ctx.slots, compare_uint);
	ignore = ignore_slot_of (self, ignore_body);
	for (i = 0; i < ctx.slots->len; i++)
	{
		guint slot;
		gfloat xb[16];
		guint id;

		slot = g_array_index (ctx.slots, guint, i);
		if (i > 0 && slot == g_array_index (ctx.slots, guint, i - 1u))
			continue;
		if (!query_body_ok (self, slot, layer_mask, ignore, FALSE))
			continue;
		shape_xf (&self->bodies[slot], xb);
		if (!lrg_collide_overlap (shape, xf, self->bodies[slot].shape, xb))
			continue;
		id = body_id_of (self, slot);
		g_array_append_val (out, id);
	}
	g_array_unref (ctx.slots);
	return out;
}

GArray *
lrg_dynamics_world_overlap_aabb (LrgDynamicsWorld *self,
                                 const gfloat     *minimum,
                                 const gfloat     *maximum,
                                 guint32           layer_mask)
{
	CollectCtx ctx;
	GArray *out;
	guint i;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), NULL);
	g_return_val_if_fail (minimum != NULL && maximum != NULL, NULL);
	out = g_array_new (FALSE, FALSE, sizeof (guint));
	ctx.self = self;
	ctx.slots = g_array_new (FALSE, FALSE, sizeof (guint));
	lrg_broadphase_query_aabb (self->broadphase, minimum, maximum, layer_mask, collect_slot, &ctx);
	g_array_sort (ctx.slots, compare_uint);
	for (i = 0; i < ctx.slots->len; i++)
	{
		guint slot;
		guint id;

		slot = g_array_index (ctx.slots, guint, i);
		if (!query_body_ok (self, slot, layer_mask, DYN_NO_SLOT, TRUE))
			continue;
		id = body_id_of (self, slot);
		g_array_append_val (out, id);
	}
	g_array_unref (ctx.slots);
	return out;
}

/* ==========================================================================
 * Debug drawing
 * ========================================================================== */

static GrlColor
rgba (guint8 r,
      guint8 g,
      guint8 b,
      guint8 a)
{
	GrlColor c;

	c.r = r;
	c.g = g;
	c.b = b;
	c.a = a;
	return c;
}

static GrlVector3
v3 (const gfloat *p)
{
	GrlVector3 v;

	v.x = p[0];
	v.y = p[1];
	v.z = p[2];
	return v;
}

static void
xf_point (const gfloat *m,
          const gfloat *p,
          gfloat       *out)
{
	out[0] = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
	out[1] = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
	out[2] = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
}

static GrlColor
body_color (const DynBody *body,
            gboolean       dim_sleep)
{
	GrlColor c;

	if (body->sensor)
		c = rgba (240, 220, 60, 255);
	else if (body->kind == LRG_DYNAMICS_BODY_STATIC)
		c = rgba (150, 150, 150, 255);
	else if (body->kind == LRG_DYNAMICS_BODY_KINEMATIC)
		c = rgba (80, 140, 255, 255);
	else if (body->frozen)
		c = rgba (160, 120, 220, 255);
	else
		c = rgba (80, 220, 110, 255);
	if (dim_sleep && body->sleeping)
	{
		c.r = (guint8) (c.r / 3u);
		c.g = (guint8) (c.g / 3u);
		c.b = (guint8) (c.b / 3u);
	}
	return c;
}

static void
draw_shape (DynBody      *body,
            LrgDebugDraw *draw,
            GrlColor      color)
{
	gfloat m[16];
	gfloat a[3];
	gfloat b[3];
	gfloat local[3];
	GrlVector3 va;
	GrlVector3 vb;
	LrgPhysicsShapeKind kind;
	gfloat h;

	shape_xf (body, m);
	kind = lrg_physics_shape_get_kind (body->shape);
	switch (kind)
	{
	case LRG_PHYSICS_SHAPE_KIND_SPHERE:
		va = v3 (&m[12]);
		lrg_debug_draw_sphere (draw, &va, lrg_physics_shape_get_radius (body->shape), &color, 0.0f);
		return;
	case LRG_PHYSICS_SHAPE_KIND_CAPSULE:
	case LRG_PHYSICS_SHAPE_KIND_CYLINDER:
		h = lrg_physics_shape_get_half_height (body->shape);
		local[0] = 0.0f;
		local[1] = -h;
		local[2] = 0.0f;
		xf_point (m, local, a);
		local[1] = h;
		xf_point (m, local, b);
		va = v3 (a);
		vb = v3 (b);
		if (kind == LRG_PHYSICS_SHAPE_KIND_CAPSULE)
			lrg_debug_draw_capsule (draw, &va, &vb, lrg_physics_shape_get_radius (body->shape), &color, 0.0f);
		else
			lrg_debug_draw_cylinder (draw, &va, &vb, lrg_physics_shape_get_radius (body->shape), &color, 0.0f);
		return;
	case LRG_PHYSICS_SHAPE_KIND_BOX:
		{
			gfloat he[3];
			GrlVector3 vh;

			lrg_physics_shape_get_half_extents (body->shape, he);
			vh = v3 (he);
			lrg_debug_draw_oriented_box (draw, m, &vh, &color, 0.0f);
		}
		return;
	case LRG_PHYSICS_SHAPE_KIND_PLANE:
		{
			gfloat n[3];
			gfloat off;
			gfloat c[3];
			GrlVector3 vn;

			if (!plane_world (body, n, &off))
				return;
			c[0] = n[0] * off;
			c[1] = n[1] * off;
			c[2] = n[2] * off;
			va = v3 (c);
			vn = v3 (n);
			lrg_debug_draw_circle (draw, &va, &vn, 10.0f, &color, 0.0f);
			b[0] = c[0] + n[0];
			b[1] = c[1] + n[1];
			b[2] = c[2] + n[2];
			vb = v3 (b);
			lrg_debug_draw_arrow (draw, &va, &vb, 0.0f, &color, 0.0f);
		}
		return;
	default:
		break;
	}

	/* Hulls, meshes, heightfields, compounds: the cached triangle soup. */
	if (body->debug_mesh == NULL)
		body->debug_mesh = lrg_physics_shape_build_debug_mesh (body->shape, 12);
	if (body->debug_mesh != NULL)
	{
		guint t;
		guint n_tris;
		const gfloat *tri;

		n_tris = body->debug_mesh->len / 9u;
		tri = (const gfloat *) body->debug_mesh->data;
		for (t = 0; t < n_tris; t++)
		{
			GrlVector3 pts[3];
			guint k;

			for (k = 0; k < 3u; k++)
			{
				xf_point (m, &tri[t * 9u + k * 3u], a);
				pts[k] = v3 (a);
			}
			lrg_debug_draw_polyline (draw, pts, 3, TRUE, &color, 0.0f);
		}
	}
}

typedef struct
{
	LrgDebugDraw *draw;
} NodeCtx;

static void
draw_node (guint         depth,
           const gfloat *min,
           const gfloat *max,
           guint         proxy,
           gpointer      data)
{
	NodeCtx *ctx;
	GrlVector3 a;
	GrlVector3 b;
	GrlColor c;

	ctx = (NodeCtx *) data;
	a = v3 (min);
	b = v3 (max);
	if (proxy != LRG_BROADPHASE_NULL_PROXY)
		c = rgba (120, 200, 255, 160);
	else
		c = rgba ((guint8) MIN (255u, 80u + depth * 20u), 80, 200, 90);
	lrg_debug_draw_box (ctx->draw, &a, &b, &c, 0.0f);
}

void
lrg_dynamics_world_debug_draw (LrgDynamicsWorld      *self,
                               LrgDebugDraw          *draw,
                               LrgDynamicsDebugFlags  flags)
{
	guint i;

	g_return_if_fail (LRG_IS_DYNAMICS_WORLD (self));
	g_return_if_fail (draw != NULL);
	if (flags == LRG_DYNAMICS_DEBUG_NONE)
		return;
	lrg_debug_draw_push (draw);
	lrg_debug_draw_set_category (draw, LRG_DEBUG_CATEGORY_PHYSICS);

	for (i = 0; i < self->n_slots; i++)
	{
		DynBody *body;
		GrlColor color;

		body = &self->bodies[i];
		if (!body->used || !body->alive)
			continue;
		color = body_color (body, (flags & LRG_DYNAMICS_DEBUG_SLEEPING) != 0);
		if ((flags & LRG_DYNAMICS_DEBUG_SHAPES) && body->shape != NULL)
			draw_shape (body, draw, color);
		if ((flags & LRG_DYNAMICS_DEBUG_SLEEPING) && !(flags & LRG_DYNAMICS_DEBUG_SHAPES) && body->sleeping)
		{
			GrlVector3 c;
			GrlColor grey;

			c = v3 (body->sb.position);
			grey = rgba (120, 120, 120, 255);
			lrg_debug_draw_point (draw, &c, 0.1f, &grey, 0.0f);
		}
		if ((flags & LRG_DYNAMICS_DEBUG_AABBS) && body->shape != NULL && !body->is_plane)
		{
			gfloat mn[3];
			gfloat mx[3];

			if (body_bounds (body, mn, mx))
			{
				GrlVector3 a;
				GrlVector3 b;
				GrlColor c;

				a = v3 (mn);
				b = v3 (mx);
				c = rgba (255, 255, 255, 120);
				lrg_debug_draw_box (draw, &a, &b, &c, 0.0f);
			}
		}
		if (flags & LRG_DYNAMICS_DEBUG_CENTER_OF_MASS)
		{
			gfloat m[16];

			make_xf (body->sb.orientation, body->sb.position, m);
			lrg_debug_draw_axes (draw, m, 0.25f, 0.0f);
		}
		if ((flags & LRG_DYNAMICS_DEBUG_VELOCITY) && body->kind != LRG_DYNAMICS_BODY_STATIC &&
		    dot3 (body->sb.linear_velocity, body->sb.linear_velocity) > 1.0e-6f)
		{
			gfloat tip[3];
			GrlVector3 a;
			GrlVector3 b;
			GrlColor c;

			tip[0] = body->sb.position[0] + body->sb.linear_velocity[0] * 0.25f;
			tip[1] = body->sb.position[1] + body->sb.linear_velocity[1] * 0.25f;
			tip[2] = body->sb.position[2] + body->sb.linear_velocity[2] * 0.25f;
			a = v3 (body->sb.position);
			b = v3 (tip);
			c = rgba (255, 255, 0, 255);
			lrg_debug_draw_arrow (draw, &a, &b, 0.0f, &c, 0.0f);
		}
	}

	if (flags & LRG_DYNAMICS_DEBUG_CONTACTS)
	{
		for (i = 0; i < self->manifolds->len; i++)
		{
			LrgDynManifold *m;
			guint k;

			m = &g_array_index (self->manifolds, LrgDynManifold, i);
			for (k = 0; k < m->n_points; k++)
			{
				LrgDynContactPoint *p;
				gfloat mid[3];
				gfloat tip[3];
				GrlVector3 a;
				GrlVector3 b;
				GrlColor c;

				p = &m->points[k];
				mid[0] = 0.5f * (p->world_a[0] + p->world_b[0]);
				mid[1] = 0.5f * (p->world_a[1] + p->world_b[1]);
				mid[2] = 0.5f * (p->world_a[2] + p->world_b[2]);
				tip[0] = mid[0] - m->normal[0] * 0.2f;
				tip[1] = mid[1] - m->normal[1] * 0.2f;
				tip[2] = mid[2] - m->normal[2] * 0.2f;
				c = (p->depth > 0.0f) ? rgba (255, 60, 60, 255) : rgba (255, 160, 40, 255);
				a = v3 (mid);
				b = v3 (tip);
				lrg_debug_draw_point (draw, &a, 0.05f, &c, 0.0f);
				lrg_debug_draw_arrow (draw, &a, &b, 0.05f, &c, 0.0f);
			}
		}
	}

	if (flags & LRG_DYNAMICS_DEBUG_CONSTRAINTS)
	{
		for (i = 0; i < self->constraints->len; i++)
		{
			LrgPhysicsConstraint *c;
			LrgPhysicsConstraintClass *klass;
			LrgSolverBody *a;
			LrgSolverBody *b;
			guint sa;
			guint sb;

			c = g_ptr_array_index (self->constraints, i);
			klass = LRG_PHYSICS_CONSTRAINT_GET_CLASS (c);
			if (klass->debug_draw == NULL || !constraint_bodies (self, c, &a, &b, &sa, &sb))
				continue;
			klass->debug_draw (c, a, b, draw);
		}
	}

	if (flags & LRG_DYNAMICS_DEBUG_BROADPHASE)
	{
		NodeCtx ctx;

		ctx.draw = draw;
		lrg_broadphase_foreach_node (self->broadphase, draw_node, &ctx);
	}
	lrg_debug_draw_pop (draw);
}

/* ==========================================================================
 * For forces that follow the motion (lrg-dynamics-private.h)
 * ========================================================================== */

void
lrg_dyn_world_get_gravity (LrgDynamicsWorld *self,
                           gfloat           *out_gravity)
{
	memcpy (out_gravity, self->gravity, sizeof self->gravity);
}

gfloat
lrg_dyn_world_get_fastest (LrgDynamicsWorld *self)
{
	gfloat most = 0.0f;
	guint  i;

	for (i = 0; i < self->n_slots; i++)
	{
		DynBody *body = &self->bodies[i];
		gfloat   low[3], high[3], speed, spin;

		if (!body->used || body->sleeping || body->kind == LRG_DYNAMICS_BODY_STATIC)
			continue;
		speed = sqrtf (dot3 (body->sb.linear_velocity, body->sb.linear_velocity));
		spin = sqrtf (dot3 (body->sb.angular_velocity, body->sb.angular_velocity));
		if (spin > 0.0f && body_bounds (body, low, high))
			speed += 0.5f * spin * sqrtf ((high[0] - low[0]) * (high[0] - low[0]) + (high[1] - low[1]) * (high[1] - low[1]) + (high[2] - low[2]) * (high[2] - low[2]));
		if (isfinite (speed))
			most = MAX (most, speed);
	}
	return most;
}

gboolean
lrg_dyn_world_view_body (LrgDynamicsWorld *self,
                         guint             body_id,
                         LrgDynBodyView   *out)
{
	const DynBody *body = alive_known (self, body_id, NULL);
	guint          k;

	if (body == NULL || !body_dynamic (body) || body->sb.inv_mass <= 0.0f)
		return FALSE;
	memcpy (out->com, body->sb.position, sizeof out->com);
	memcpy (out->velocity, body->sb.linear_velocity, sizeof out->velocity);
	memcpy (out->spin, body->sb.angular_velocity, sizeof out->spin);
	out->mass = 1.0f / body->sb.inv_mass;
	memcpy (out->inv_inertia, body->sb.inv_inertia, sizeof out->inv_inertia);
	for (k = 0; k < 3u; k++)
		out->gravity[k] = self->gravity[k] * body->gravity_factor;
	memcpy (out->force, body->force, sizeof out->force);
	memcpy (out->torque, body->torque, sizeof out->torque);
	out->damping[0] = body->linear_damping;
	out->damping[1] = body->angular_damping;
	out->sleeping = body->sleeping;
	out->riding = 0.0f;
	out->ride_arm[0] = out->ride_arm[1] = out->ride_arm[2] = 0.0f;
	if (G_UNLIKELY (body->riders != NULL))
	{
		gfloat place[3] = { 0.0f, 0.0f, 0.0f };
		guint  i;

		for (i = 0; i < body->riders->len; i++)
		{
			const DynRider *r = &g_array_index (body->riders, DynRider, i);

			out->riding += r->mass;
			for (k = 0; k < 3u; k++)
				place[k] += r->mass * (r->place[k] - body->sb.com_local[k]);
		}
		if (out->riding > 0.0f)
		{
			for (k = 0; k < 3u; k++)
				place[k] /= out->riding;
			lrg_dyn_quat_rotate (body->sb.orientation, place, out->ride_arm);
		}
	}
	return TRUE;
}

void
lrg_dyn_world_watch_coming (LrgDynamicsWorld  *self,
                            LrgDynMissedFunc   func,
                            gpointer           user_data)
{
	const ComingWatcher one = { func, user_data };

	if (self->watchers == NULL)
	{
		self->watchers = g_array_new (FALSE, FALSE, sizeof (ComingWatcher));
		self->coming = g_array_new (FALSE, FALSE, sizeof (Coming));
	}
	g_array_append_val (self->watchers, one);
}

void
lrg_dyn_world_unwatch_coming (LrgDynamicsWorld  *self,
                              LrgDynMissedFunc   func,
                              gpointer           user_data)
{
	guint i;

	for (i = 0; self->watchers != NULL && i < self->watchers->len; i++)
	{
		const ComingWatcher *it = &g_array_index (self->watchers, ComingWatcher, i);

		if (it->func != func || it->user_data != user_data)
			continue;
		g_array_remove_index (self->watchers, i);
		if (self->watchers->len == 0)
		{
			g_clear_pointer (&self->watchers, g_array_unref);
			g_clear_pointer (&self->coming, g_array_unref);
		}
		return;
	}
}

/* Tells of blows that no contact tells of: the solver sent the two back before they
 * touched.  All hear of it before any of them does something. */
static void
emit_missed (LrgDynamicsWorld *self)
{
	guint i;
	guint k;

	for (i = 0; self->coming != NULL && i < self->coming->len; i++)
	{
		Coming             *it = &g_array_index (self->coming, Coming, i);
		LrgDynamicsContact  contact;

		if (!it->pushed || it->told)
			continue;
		it->told = TRUE;
		contact = it->contact;
		for (k = 0; self->watchers != NULL && k < self->watchers->len; k++)
		{
			const ComingWatcher watcher = g_array_index (self->watchers, ComingWatcher, k);

			watcher.func (self, &contact, watcher.user_data);
		}
	}
}

void
lrg_dyn_world_forget_coming (LrgDynamicsWorld *self,
                             guint             body_a,
                             guint             body_b)
{
	const guint a = slot_of (self, body_a);
	const guint b = slot_of (self, body_b);
	guint       i;

	if (self->coming == NULL || a == DYN_NO_SLOT || b == DYN_NO_SLOT)
		return;
	for (i = self->coming->len; i > 0; i--)
		if (g_array_index (self->coming, Coming, i - 1u).key == pair_key (MIN (a, b), MAX (a, b)))
			g_array_remove_index (self->coming, i - 1u);
}

gfloat
lrg_dyn_world_get_coming_speed (LrgDynamicsWorld *self,
                                guint             body_a,
                                guint             body_b)
{
	const guint a = slot_of (self, body_a);
	const guint b = slot_of (self, body_b);
	guint       i;

	if (self->coming == NULL || a == DYN_NO_SLOT || b == DYN_NO_SLOT)
		return 0.0f;
	for (i = 0; i < self->coming->len; i++)
		if (g_array_index (self->coming, Coming, i).key == pair_key (MIN (a, b), MAX (a, b)))
			return g_array_index (self->coming, Coming, i).speed;
	return 0.0f;
}

gboolean
lrg_dyn_world_bend_shape (LrgDynamicsWorld *self,
                          guint             body_id,
                          LrgPhysicsShape  *shape)
{
	DynBody *body = alive_known (self, body_id, NULL);
	guint    slot;
	guint    i;

	if (body == NULL || self->in_substep || body->kind == LRG_DYNAMICS_BODY_DYNAMIC || body->skind != DYN_SHAPE_GENERIC || body->shape == NULL)
		return FALSE;
	slot = slot_index (self, body);
	g_set_object (&body->shape, shape);
	g_clear_pointer (&body->debug_mesh, g_array_unref);
	for (i = 0; i < self->manifolds->len; i++)
	{
		LrgDynManifold *m = &g_array_index (self->manifolds, LrgDynManifold, i);

		if (m->a != slot && m->b != slot)
			continue;
		m->cacheable = FALSE;
		wake_slot (self, m->a == slot ? m->b : m->a);
	}
	drop_proxy (self, body);
	sync_proxy (self, body, 0.0f);
	return TRUE;
}

void
lrg_dynamics_world_set_keeps_spin (LrgDynamicsWorld *self,
                                   gboolean          keeps)
{
	g_return_if_fail (LRG_IS_DYNAMICS_WORLD (self));
	self->keeps_spin = keeps != FALSE;
}

gboolean
lrg_dynamics_world_get_keeps_spin (LrgDynamicsWorld *self)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	return self->keeps_spin;
}

void
lrg_dynamics_world_set_counts_losses (LrgDynamicsWorld *self,
                                      gboolean          counts)
{
	g_return_if_fail (LRG_IS_DYNAMICS_WORLD (self));
	self->counts_losses = counts != FALSE;
}

gboolean
lrg_dynamics_world_get_counts_losses (LrgDynamicsWorld *self)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	return self->counts_losses;
}

gdouble
lrg_dynamics_world_get_joint_losses (LrgDynamicsWorld *self)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), 0.0);
	return self->joined;
}

gboolean
lrg_dynamics_world_set_body_effusivity (LrgDynamicsWorld *self,
                                        guint             body_id,
                                        gdouble           effusivity)
{
	DynBody *body;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = solid_known (self, body_id, NULL);
	if (body == NULL)
		return FALSE;
	body->effusivity = isfinite (effusivity) ? (gfloat) CLAMP (effusivity, 0.0, 1e6) : 0.0f;
	return TRUE;
}

gboolean
lrg_dynamics_world_get_body_losses (LrgDynamicsWorld *self,
                                    guint             body_id,
                                    gdouble          *out_rubbed,
                                    gdouble          *out_struck)
{
	const DynBody *body;

	if (out_rubbed != NULL)
		*out_rubbed = 0.0;
	if (out_struck != NULL)
		*out_struck = 0.0;
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	body = solid_known (self, body_id, NULL);
	if (body == NULL)
		return FALSE;
	if (out_rubbed != NULL)
		*out_rubbed = body->rubbed;
	if (out_struck != NULL)
		*out_struck = body->struck;
	return TRUE;
}

void
lrg_dynamics_world_set_pushes_at_one_place (LrgDynamicsWorld *self,
                                            gboolean          one)
{
	g_return_if_fail (LRG_IS_DYNAMICS_WORLD (self));
	self->one_place = one != FALSE;
}

gboolean
lrg_dynamics_world_get_pushes_at_one_place (LrgDynamicsWorld *self)
{
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (self), FALSE);
	return self->one_place;
}

void
lrg_dyn_world_bear (LrgDynamicsWorld *self,
                    gfloat            ratio)
{
	if (ratio > 0.0f)
	{
		self->bear_ratio = self->bearing > 0 ? MIN (self->bear_ratio, ratio) : ratio;
		self->bearing++;
		if (self->borne == NULL)
		{
			self->borne = g_array_new (FALSE, FALSE, sizeof (Bearer));
			self->bear_mass = g_array_new (FALSE, TRUE, sizeof (Row));
		}
	}
	else if (self->bearing > 0)
		self->bearing--;
}

void
lrg_dyn_world_foreach_press (LrgDynamicsWorld *self,
                             LrgDynPressFunc   func,
                             gpointer          user_data)
{
	guint i;
	guint k;
	guint q;

	if (!(self->pressed_dt > 0.0f))
		return;
	for (i = 0; i < self->manifolds->len; i++)
	{
		const LrgDynManifold *m = &g_array_index (self->manifolds, LrgDynManifold, i);
		gfloat                sum = 0.0f;

		/* not only what the flag calls touching: a contact may hold two a hair apart */
		if ((m->flags & LRG_DYN_MANIFOLD_SENSOR) != 0u)
			continue;
		for (q = 0; q < m->n_points; q++)
			sum += m->points[q].normal_impulse;
		if (!(sum > 0.0f))
			continue;
		for (q = 0; q < m->n_points; q++)
		{
			/* the friction of a contact is one for all its points: each has its share */
			const gfloat n = m->points[q].normal_impulse;
			gfloat       force[3];

			if (!(n > 0.0f))
				continue;
			for (k = 0; k < 3u; k++)
				force[k] = n / self->pressed_dt * (m->normal[k] + (m->tangent_impulse[0] * m->tangent[0][k] + m->tangent_impulse[1] * m->tangent[1][k]) / sum);
			func (body_id_of (self, m->b), body_id_of (self, m->a), force, m->points[q].world_b, m->closing_speed, user_data);
			for (k = 0; k < 3u; k++)
				force[k] = -force[k];
			func (body_id_of (self, m->a), body_id_of (self, m->b), force, m->points[q].world_a, m->closing_speed, user_data);
		}
	}
}

void
lrg_dyn_world_set_riding (LrgDynamicsWorld *self,
                          guint             body_id,
                          guint64           who,
                          gfloat            mass,
                          const gfloat     *place)
{
	DynBody *body = alive_known (self, body_id, NULL);
	DynRider rider;
	guint    i;

	if (body == NULL)
		return;
	for (i = 0; body->riders != NULL && i < body->riders->len; i++)
		if (g_array_index (body->riders, DynRider, i).who == who)
		{
			g_array_remove_index (body->riders, i);
			break;
		}
	if (mass > 0.0f && finite1 (mass) && finite3 (place))
	{
		if (body->riders == NULL)
			body->riders = g_array_new (FALSE, FALSE, sizeof (DynRider));
		rider.who = who;
		rider.mass = mass;
		copy3 (rider.place, place);
		g_array_append_val (body->riders, rider);
	}
	else if (body->riders != NULL && body->riders->len == 0)
		g_clear_pointer (&body->riders, g_array_unref);
}

void
lrg_dyn_world_add_quiet_force (LrgDynamicsWorld *self,
                               guint             body_id,
                               const gfloat     *force,
                               const gfloat     *torque)
{
	DynBody *body = alive_known (self, body_id, NULL);
	guint    k;

	if (body == NULL || !finite3 (force) || !finite3 (torque))
		return;
	for (k = 0; k < 3u; k++)
	{
		body->force[k] += force[k];
		body->torque[k] += torque[k];
	}
}
