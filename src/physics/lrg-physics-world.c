/* lrg-physics-world.c
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Physics simulation world implementation.
 */

#include "config.h"
#include "lrg-physics-world.h"
#include "lrg-collide2d-private.h"
#include "lrg-rigid-body-private.h"
#include "lrg-collision-info-private.h"
#include "../replay/lrg-sim-stateful.h"
#include <gio/gio.h>
#include "lrg-log.h"
#include <math.h>
#include <string.h>

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_PHYSICS

typedef struct
{
    /* World settings */
    gfloat    gravity_x;
    gfloat    gravity_y;
    gfloat    time_step;
    guint     velocity_iterations;
    guint     position_iterations;

    /* Bodies */
    GPtrArray *bodies;

    /* Simulation state */
    gboolean  paused;
    gfloat    accumulator;  /* Time accumulator for fixed timestep */

    /*
     * Broadphase scratch, reused across steps (see do_physics_step):
     * sweep   - SweepEntry per body, snapshot of the step
     * order   - indices into sweep, sorted by min_x
     * pairs   - candidate pairs, (i << 32) | j with i < j
     * generation counts add/remove/clear, so a step can tell whether a
     * collision handler changed the body list under it.
     */
    GArray   *sweep;
    GArray   *order;
    GArray   *pairs;
    guint     generation;

    /* 0.16: contact resolution (opt-in) */
    gboolean  contact_solver;
    GArray   *manifolds;    /* LrgManifold2D scratch */
    GArray   *contacts;     /* Contact scratch */
} LrgPhysicsWorldPrivate;

/* One contact point the solver resolves. */
typedef struct
{
    LrgRigidBodyPrivate *a;
    LrgRigidBodyPrivate *b;
    gfloat               inv_mass_a;
    gfloat               inv_mass_b;
    gfloat               inv_i_a;
    gfloat               inv_i_b;
    gfloat               n[2];
    gfloat               ra[2];
    gfloat               rb[2];
    gfloat               depth;
    gfloat               normal_mass;
    gfloat               tangent_mass;
    gfloat               bias;
    gfloat               friction;
    gfloat               pn;
    gfloat               pt;
} Contact;

/*
 * SweepEntry: one body of the broadphase snapshot. The interval is the
 * body's AABB padded outwards (see sweep_fill_entry) so it is a superset
 * of what check_aabb_overlap() accepts.
 */
typedef struct
{
    LrgRigidBody *body;     /* reference held for the step */
    gdouble       min_x;
    gdouble       max_x;
    gdouble       min_y;
    gdouble       max_y;
    gboolean      finite;   /* FALSE: NaN/inf position or extent */
} SweepEntry;

static void lrg_physics_world_sim_stateful_init (LrgSimStatefulInterface *iface);

#pragma GCC visibility push(default)
G_DEFINE_TYPE_WITH_CODE (LrgPhysicsWorld, lrg_physics_world, G_TYPE_OBJECT,
                         G_ADD_PRIVATE (LrgPhysicsWorld)
                         G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL,
                                                lrg_physics_world_sim_stateful_init))
#pragma GCC visibility pop

enum
{
    PROP_0,
    PROP_PAUSED,
    PROP_CONTACT_SOLVER,
    N_PROPS
};

enum
{
    SIGNAL_COLLISION,
    N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint signals[N_SIGNALS];

/* Default physics settings */
#define DEFAULT_GRAVITY_X         0.0f
#define DEFAULT_GRAVITY_Y         9.81f    /* Downward gravity */
#define DEFAULT_TIME_STEP         (1.0f / 60.0f)  /* 60 Hz */
#define DEFAULT_VELOCITY_ITERS    8
#define DEFAULT_POSITION_ITERS    3

/*
 * Catch-up limit for lrg_physics_world_step(): one call simulates at most
 * MAX_CATCHUP_SECONDS (at least MIN_STEPS_PER_CALL fixed steps); the rest
 * of a long frame is dropped. Without it a frame slower than the steps it
 * owes makes the next frame owe more ("spiral of death").
 */
#define MAX_CATCHUP_SECONDS       (5.0f / 60.0f)
#define MIN_STEPS_PER_CALL        5

static void
lrg_physics_world_dispose (GObject *object)
{
    LrgPhysicsWorld *self = LRG_PHYSICS_WORLD (object);
    LrgPhysicsWorldPrivate *priv = lrg_physics_world_get_instance_private (self);

    if (priv->bodies)
    {
        g_ptr_array_unref (priv->bodies);
        priv->bodies = NULL;
    }
    g_clear_pointer (&priv->sweep, g_array_unref);
    g_clear_pointer (&priv->order, g_array_unref);
    g_clear_pointer (&priv->pairs, g_array_unref);
    g_clear_pointer (&priv->manifolds, g_array_unref);
    g_clear_pointer (&priv->contacts, g_array_unref);

    G_OBJECT_CLASS (lrg_physics_world_parent_class)->dispose (object);
}

static void
lrg_physics_world_get_property (GObject    *object,
                                guint       property_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    LrgPhysicsWorld *self = LRG_PHYSICS_WORLD (object);
    LrgPhysicsWorldPrivate *priv = lrg_physics_world_get_instance_private (self);

    switch (property_id)
    {
    case PROP_PAUSED:
        g_value_set_boolean (value, priv->paused);
        break;
    case PROP_CONTACT_SOLVER:
        g_value_set_boolean (value, priv->contact_solver);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
        break;
    }
}

static void
lrg_physics_world_set_property (GObject      *object,
                                guint         property_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    LrgPhysicsWorld *self = LRG_PHYSICS_WORLD (object);

    switch (property_id)
    {
    case PROP_PAUSED:
        lrg_physics_world_set_paused (self, g_value_get_boolean (value));
        break;
    case PROP_CONTACT_SOLVER:
        ((LrgPhysicsWorldPrivate *) lrg_physics_world_get_instance_private (self))->contact_solver =
            g_value_get_boolean (value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
        break;
    }
}

static void
lrg_physics_world_class_init (LrgPhysicsWorldClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);

    object_class->dispose = lrg_physics_world_dispose;
    object_class->get_property = lrg_physics_world_get_property;
    object_class->set_property = lrg_physics_world_set_property;

    /**
     * LrgPhysicsWorld:paused:
     *
     * Whether the physics simulation is paused.
     */
    properties[PROP_PAUSED] =
        g_param_spec_boolean ("paused",
                              "Paused",
                              "Whether simulation is paused",
                              FALSE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * LrgPhysicsWorld:contact-solver:
     *
     * Resolves contacts (0.16): overlapping non-trigger bodies push each
     * other apart with impulses (restitution, friction) on exact
     * manifolds of boxes, circles, convex polygons and chains, and
     * #LrgPhysicsWorld::collision reports the real normal, depth and
     * contact point. Off (the default, and the behaviour before 0.16) the
     * world only reports bounding-box overlaps.
     *
     * Since: 0.16
     */
    properties[PROP_CONTACT_SOLVER] =
        g_param_spec_boolean ("contact-solver", NULL, NULL, FALSE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties (object_class, N_PROPS, properties);

    /**
     * LrgPhysicsWorld::collision:
     * @self: The physics world
     * @info: The collision info, valid only during the emission (copy it to keep it)
     *
     * Emitted when a collision is detected.
     */
    signals[SIGNAL_COLLISION] =
        g_signal_new ("collision",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0,
                      NULL, NULL,
                      NULL,
                      G_TYPE_NONE,
                      1,
                      /* The info lives on the step's stack for the
                       * emission; handlers that keep it copy it. */
                      LRG_TYPE_COLLISION_INFO | G_SIGNAL_TYPE_STATIC_SCOPE);
}

static void
lrg_physics_world_init (LrgPhysicsWorld *self)
{
    LrgPhysicsWorldPrivate *priv = lrg_physics_world_get_instance_private (self);

    priv->gravity_x = DEFAULT_GRAVITY_X;
    priv->gravity_y = DEFAULT_GRAVITY_Y;
    priv->time_step = DEFAULT_TIME_STEP;
    priv->velocity_iterations = DEFAULT_VELOCITY_ITERS;
    priv->position_iterations = DEFAULT_POSITION_ITERS;

    priv->bodies = g_ptr_array_new_with_free_func (g_object_unref);

    priv->paused = FALSE;
    priv->accumulator = 0.0f;

    priv->sweep = g_array_new (FALSE, FALSE, sizeof (SweepEntry));
    priv->order = g_array_new (FALSE, FALSE, sizeof (guint));
    priv->pairs = g_array_new (FALSE, FALSE, sizeof (guint64));
    priv->generation = 0;

    lrg_debug (LRG_LOG_DOMAIN, "Created physics world");
}

/*
 * lrg_physics_world_new:
 *
 * Creates a new physics world with default settings.
 *
 * Returns: (transfer full): A new #LrgPhysicsWorld
 */
LrgPhysicsWorld *
lrg_physics_world_new (void)
{
    return g_object_new (LRG_TYPE_PHYSICS_WORLD, NULL);
}

/* ==========================================================================
 * World Properties
 * ========================================================================== */

void
lrg_physics_world_get_gravity (LrgPhysicsWorld *self,
                               gfloat          *out_x,
                               gfloat          *out_y)
{
    LrgPhysicsWorldPrivate *priv;

    g_return_if_fail (LRG_IS_PHYSICS_WORLD (self));

    priv = lrg_physics_world_get_instance_private (self);

    if (out_x)
        *out_x = priv->gravity_x;
    if (out_y)
        *out_y = priv->gravity_y;
}

void
lrg_physics_world_set_gravity (LrgPhysicsWorld *self,
                               gfloat           x,
                               gfloat           y)
{
    LrgPhysicsWorldPrivate *priv;

    g_return_if_fail (LRG_IS_PHYSICS_WORLD (self));

    priv = lrg_physics_world_get_instance_private (self);
    priv->gravity_x = x;
    priv->gravity_y = y;

    lrg_debug (LRG_LOG_DOMAIN, "Set gravity to (%.2f, %.2f)", x, y);
}

gfloat
lrg_physics_world_get_time_step (LrgPhysicsWorld *self)
{
    LrgPhysicsWorldPrivate *priv;

    g_return_val_if_fail (LRG_IS_PHYSICS_WORLD (self), DEFAULT_TIME_STEP);

    priv = lrg_physics_world_get_instance_private (self);
    return priv->time_step;
}

void
lrg_physics_world_set_time_step (LrgPhysicsWorld *self,
                                 gfloat           time_step)
{
    LrgPhysicsWorldPrivate *priv;

    g_return_if_fail (LRG_IS_PHYSICS_WORLD (self));
    g_return_if_fail (time_step > 0.0f);

    priv = lrg_physics_world_get_instance_private (self);
    priv->time_step = time_step;
}

guint
lrg_physics_world_get_velocity_iterations (LrgPhysicsWorld *self)
{
    LrgPhysicsWorldPrivate *priv;

    g_return_val_if_fail (LRG_IS_PHYSICS_WORLD (self), DEFAULT_VELOCITY_ITERS);

    priv = lrg_physics_world_get_instance_private (self);
    return priv->velocity_iterations;
}

void
lrg_physics_world_set_velocity_iterations (LrgPhysicsWorld *self,
                                           guint            iterations)
{
    LrgPhysicsWorldPrivate *priv;

    g_return_if_fail (LRG_IS_PHYSICS_WORLD (self));

    priv = lrg_physics_world_get_instance_private (self);
    priv->velocity_iterations = iterations;
}

guint
lrg_physics_world_get_position_iterations (LrgPhysicsWorld *self)
{
    LrgPhysicsWorldPrivate *priv;

    g_return_val_if_fail (LRG_IS_PHYSICS_WORLD (self), DEFAULT_POSITION_ITERS);

    priv = lrg_physics_world_get_instance_private (self);
    return priv->position_iterations;
}

void
lrg_physics_world_set_position_iterations (LrgPhysicsWorld *self,
                                           guint            iterations)
{
    LrgPhysicsWorldPrivate *priv;

    g_return_if_fail (LRG_IS_PHYSICS_WORLD (self));

    priv = lrg_physics_world_get_instance_private (self);
    priv->position_iterations = iterations;
}

/* ==========================================================================
 * Body Management
 * ========================================================================== */

void
lrg_physics_world_add_body (LrgPhysicsWorld *self,
                            LrgRigidBody    *body)
{
    LrgPhysicsWorldPrivate *priv;

    g_return_if_fail (LRG_IS_PHYSICS_WORLD (self));
    g_return_if_fail (LRG_IS_RIGID_BODY (body));

    priv = lrg_physics_world_get_instance_private (self);

    g_ptr_array_add (priv->bodies, g_object_ref (body));
    priv->generation++;

    lrg_debug (LRG_LOG_DOMAIN, "Added body to physics world (count: %u)",
               priv->bodies->len);
}

gboolean
lrg_physics_world_remove_body (LrgPhysicsWorld *self,
                               LrgRigidBody    *body)
{
    LrgPhysicsWorldPrivate *priv;
    gboolean removed;

    g_return_val_if_fail (LRG_IS_PHYSICS_WORLD (self), FALSE);
    g_return_val_if_fail (LRG_IS_RIGID_BODY (body), FALSE);

    priv = lrg_physics_world_get_instance_private (self);

    removed = g_ptr_array_remove (priv->bodies, body);
    if (removed)
        priv->generation++;

    if (removed)
    {
        lrg_debug (LRG_LOG_DOMAIN, "Removed body from physics world (count: %u)",
                   priv->bodies->len);
    }

    return removed;
}

guint
lrg_physics_world_get_body_count (LrgPhysicsWorld *self)
{
    LrgPhysicsWorldPrivate *priv;

    g_return_val_if_fail (LRG_IS_PHYSICS_WORLD (self), 0);

    priv = lrg_physics_world_get_instance_private (self);
    return priv->bodies->len;
}

GPtrArray *
lrg_physics_world_get_bodies (LrgPhysicsWorld *self)
{
    LrgPhysicsWorldPrivate *priv;

    g_return_val_if_fail (LRG_IS_PHYSICS_WORLD (self), NULL);

    priv = lrg_physics_world_get_instance_private (self);
    return priv->bodies;
}

void
lrg_physics_world_clear (LrgPhysicsWorld *self)
{
    LrgPhysicsWorldPrivate *priv;

    g_return_if_fail (LRG_IS_PHYSICS_WORLD (self));

    priv = lrg_physics_world_get_instance_private (self);

    g_ptr_array_set_size (priv->bodies, 0);
    priv->generation++;

    lrg_debug (LRG_LOG_DOMAIN, "Cleared physics world");
}

/* ==========================================================================
 * Simulation Helpers
 * ========================================================================== */

/*
 * Integrate forces for a single body.
 * Uses semi-implicit Euler integration.
 */
static void
integrate_body (LrgRigidBody *body,
                gfloat        gravity_x,
                gfloat        gravity_y,
                gfloat        dt)
{
    gfloat pos_x, pos_y;
    gfloat vel_x, vel_y;
    gfloat angular_vel;
    gfloat rotation;
    gfloat gravity_scale;
    gfloat linear_damping;
    gfloat angular_damping;
    gfloat damping_factor;
    LrgRigidBodyType body_type;

    body_type = lrg_rigid_body_get_body_type (body);

    /* Only dynamic bodies move */
    if (body_type != LRG_RIGID_BODY_DYNAMIC)
        return;

    /* Skip sleeping bodies */
    if (lrg_rigid_body_is_sleeping (body))
        return;

    /* Get current state */
    lrg_rigid_body_get_position (body, &pos_x, &pos_y);
    lrg_rigid_body_get_velocity (body, &vel_x, &vel_y);
    angular_vel = lrg_rigid_body_get_angular_velocity (body);
    rotation = lrg_rigid_body_get_rotation (body);
    gravity_scale = lrg_rigid_body_get_gravity_scale (body);
    linear_damping = lrg_rigid_body_get_linear_damping (body);
    angular_damping = lrg_rigid_body_get_angular_damping (body);

    /* Apply gravity */
    vel_x += gravity_x * gravity_scale * dt;
    vel_y += gravity_y * gravity_scale * dt;

    /* Apply damping */
    damping_factor = 1.0f - linear_damping;
    vel_x *= damping_factor;
    vel_y *= damping_factor;
    angular_vel *= (1.0f - angular_damping);

    /* Integrate position */
    pos_x += vel_x * dt;
    pos_y += vel_y * dt;
    rotation += angular_vel * dt;

    /* Update body */
    lrg_rigid_body_set_position (body, pos_x, pos_y);
    lrg_rigid_body_set_velocity (body, vel_x, vel_y);
    lrg_rigid_body_set_angular_velocity (body, angular_vel);
    lrg_rigid_body_set_rotation (body, rotation);

    /* Clear forces for next frame */
    lrg_rigid_body_clear_forces (body);
}

/*
 * Check AABB overlap between two bodies. Touching counts; a NaN anywhere
 * makes both comparisons false, so such a body "overlaps" everything.
 */
static gboolean
check_aabb_overlap (const LrgRigidBodyPrivate *a,
                    const LrgRigidBodyPrivate *b)
{
    gfloat a_w, a_h;
    gfloat b_w, b_h;

    /* Half-widths (rotation aware; polygons and chains by their farthest
     * corner) */
    lrg_collide2d_half_extents (a, &a_w, &a_h);
    lrg_collide2d_half_extents (b, &b_w, &b_h);

    /* Check overlap */
    if (fabsf (a->pos_x - b->pos_x) > (a_w + b_w))
        return FALSE;
    if (fabsf (a->pos_y - b->pos_y) > (a_h + b_h))
        return FALSE;

    return TRUE;
}

/*
 * sweep_fill_entry:
 *
 * Snapshots @body's AABB as a double interval per axis. The half extent
 * is taken by magnitude and the interval padded by a relative 1e-5, so
 * it contains every pair check_aabb_overlap()'s float arithmetic accepts
 * (its rounding is far below that) and negative extents never shrink it.
 */
static void
sweep_fill_entry (SweepEntry   *entry,
                  LrgRigidBody *body)
{
    const LrgRigidBodyPrivate *p = lrg_rigid_body_peek_private (body);
    gdouble hx, hy;
    gdouble pad_x, pad_y;

    entry->body = g_object_ref (body);
    entry->finite = isfinite (p->pos_x) && isfinite (p->pos_y) &&
                    isfinite (p->shape_width) && isfinite (p->shape_height);
    {
        gfloat fx;
        gfloat fy;

        lrg_collide2d_half_extents (p, &fx, &fy);
        hx = fabs ((gdouble) fx);
        hy = fabs ((gdouble) fy);
    }
    pad_x = (fabs ((gdouble) p->pos_x) + hx) * 1e-5 + 1e-30;
    pad_y = (fabs ((gdouble) p->pos_y) + hy) * 1e-5 + 1e-30;
    entry->min_x = (gdouble) p->pos_x - hx - pad_x;
    entry->max_x = (gdouble) p->pos_x + hx + pad_x;
    entry->min_y = (gdouble) p->pos_y - hy - pad_y;
    entry->max_y = (gdouble) p->pos_y + hy + pad_y;
}

static gint
compare_sweep_order (gconstpointer a,
                     gconstpointer b,
                     gpointer      user_data)
{
    const SweepEntry *sweep = user_data;
    guint ia = *(const guint *) a;
    guint ib = *(const guint *) b;
    gdouble ma = sweep[ia].min_x;
    gdouble mb = sweep[ib].min_x;

    if (ma != mb)
        return ma < mb ? -1 : 1;
    return (ia > ib) - (ia < ib);
}

static gint
compare_pair (gconstpointer a,
              gconstpointer b)
{
    guint64 pa = *(const guint64 *) a;
    guint64 pb = *(const guint64 *) b;

    return (pa > pb) - (pa < pb);
}

static void
add_pair (GArray *pairs,
          guint   i,
          guint   j)
{
    guint64 key;

    if (i > j)
    {
        guint t = i;

        i = j;
        j = t;
    }
    key = ((guint64) i << 32) | (guint64) j;
    g_array_append_val (pairs, key);
}

/*
 * collect_candidate_pairs:
 *
 * Sort and sweep on X over the snapshot, keeping pairs whose padded
 * intervals overlap on both axes; bodies with a non-finite AABB are
 * paired with everyone (check_aabb_overlap() treats NaN as overlapping).
 * Leaves priv->pairs sorted (i, j) ascending and unique: the order the
 * old all-pairs loop visited them in.
 */
static void
collect_candidate_pairs (GArray *sweep_arr,
                         GArray *order_arr,
                         GArray *pairs)
{
    SweepEntry *sweep = (SweepEntry *) (gpointer) sweep_arr->data;
    guint n = sweep_arr->len;
    guint n_order;
    guint *order;
    guint a, b, i;

    g_array_set_size (pairs, 0);
    g_array_set_size (order_arr, 0);

    for (i = 0; i < n; i++)
    {
        if (sweep[i].finite)
        {
            g_array_append_val (order_arr, i);
        }
        else
        {
            guint k;

            for (k = 0; k < n; k++)
                if (k != i && (sweep[k].finite || k > i))
                    add_pair (pairs, i, k);
        }
    }

    g_array_sort_with_data (order_arr, compare_sweep_order, sweep);
    order = (guint *) (gpointer) order_arr->data;
    n_order = order_arr->len;

    for (a = 0; a < n_order; a++)
    {
        const SweepEntry *ea = &sweep[order[a]];

        for (b = a + 1; b < n_order; b++)
        {
            const SweepEntry *eb = &sweep[order[b]];

            if (eb->min_x > ea->max_x)
                break;
            if (eb->min_y <= ea->max_y && ea->min_y <= eb->max_y)
                add_pair (pairs, order[a], order[b]);
        }
    }

    g_array_sort (pairs, compare_pair);
}

/*
 * Perform a single fixed timestep simulation.
 *
 * Contacts are reported exactly as the original all-pairs loop reported
 * them -- same pairs, same (i, j) order, same live checks (body types,
 * collision filters, AABB overlap) at each pair's turn -- but the pairs
 * come from a sort-and-sweep over a snapshot taken after integration,
 * O(n log n + contacts) instead of O(n^2). Differences only show when a
 * collision handler changes the world mid-step: a pair that starts
 * overlapping because a handler moved a body is reported next step
 * rather than this one, bodies added by a handler join next step, and
 * pairs involving a body a handler removed are skipped (the old loop read
 * a shifted array and could touch a freed body). Snapshot bodies are
 * referenced for the step.
 */
/* body_inverses:
 * Inverse mass and inertia of a body (0 for static, kinematic and
 * sleeping bodies: they do not move). */
static void
body_inverses (const LrgRigidBodyPrivate *p,
               gfloat                    *inv_mass,
               gfloat                    *inv_i)
{
    gfloat inertia;

    if (p->body_type != LRG_RIGID_BODY_DYNAMIC || !(p->mass > 0.0f))
    {
        *inv_mass = 0.0f;
        *inv_i = 0.0f;
        return;
    }
    *inv_mass = 1.0f / p->mass;
    inertia = lrg_collide2d_inertia (p, p->mass);
    *inv_i = inertia > 0.0f ? 1.0f / inertia : 0.0f;
}

/* add_contacts:
 * Turns the manifolds of a pair into solver contacts: effective masses
 * along the normal and the tangent, the restitution bias and friction. */
static void
add_contacts (LrgPhysicsWorldPrivate *priv,
              LrgRigidBodyPrivate    *a,
              LrgRigidBodyPrivate    *b,
              gfloat                  dt)
{
    gfloat inv_ma;
    gfloat inv_ia;
    gfloat inv_mb;
    gfloat inv_ib;
    gfloat restitution = MAX (a->restitution, b->restitution);
    gfloat friction = sqrtf (MAX (a->friction, 0.0f) * MAX (b->friction, 0.0f));
    guint  m;
    guint  k;

    body_inverses (a, &inv_ma, &inv_ia);
    body_inverses (b, &inv_mb, &inv_ib);
    if (inv_ma == 0.0f && inv_mb == 0.0f)
        return;
    if (priv->contacts == NULL)
        priv->contacts = g_array_new (FALSE, FALSE, sizeof (Contact));
    for (m = 0; m < priv->manifolds->len; m++)
    {
        const LrgManifold2D *mf = &g_array_index (priv->manifolds, LrgManifold2D, m);

        for (k = 0; k < mf->n_points; k++)
        {
            Contact c;
            gfloat  t[2] = { -mf->normal[1], mf->normal[0] };
            gfloat  rna;
            gfloat  rnb;
            gfloat  rta;
            gfloat  rtb;
            gfloat  k_n;
            gfloat  k_t;
            gfloat  vn;

            memset (&c, 0, sizeof (c));
            c.a = a;
            c.b = b;
            c.inv_mass_a = inv_ma;
            c.inv_mass_b = inv_mb;
            c.inv_i_a = inv_ia;
            c.inv_i_b = inv_ib;
            c.n[0] = mf->normal[0];
            c.n[1] = mf->normal[1];
            c.ra[0] = mf->points[k][0] - a->pos_x;
            c.ra[1] = mf->points[k][1] - a->pos_y;
            c.rb[0] = mf->points[k][0] - b->pos_x;
            c.rb[1] = mf->points[k][1] - b->pos_y;
            c.depth = mf->depths[k];
            c.friction = friction;
            rna = c.ra[0] * c.n[1] - c.ra[1] * c.n[0];
            rnb = c.rb[0] * c.n[1] - c.rb[1] * c.n[0];
            rta = c.ra[0] * t[1] - c.ra[1] * t[0];
            rtb = c.rb[0] * t[1] - c.rb[1] * t[0];
            k_n = inv_ma + inv_mb + inv_ia * rna * rna + inv_ib * rnb * rnb;
            k_t = inv_ma + inv_mb + inv_ia * rta * rta + inv_ib * rtb * rtb;
            c.normal_mass = k_n > 0.0f ? 1.0f / k_n : 0.0f;
            c.tangent_mass = k_t > 0.0f ? 1.0f / k_t : 0.0f;
            /* bounce: restitution of the approach speed above 1 m/s */
            vn = (b->vel_x - b->angular_velocity * c.rb[1] - a->vel_x + a->angular_velocity * c.ra[1]) * c.n[0] +
                 (b->vel_y + b->angular_velocity * c.rb[0] - a->vel_y - a->angular_velocity * c.ra[0]) * c.n[1];
            c.bias = vn < -1.0f ? -restitution * vn : 0.0f;
            g_array_append_val (priv->contacts, c);
        }
    }
    (void) dt;
}

/* emit_manifold:
 * The collision signals of a pair, with the deepest point's data. */
static void
emit_manifold (LrgPhysicsWorld        *self,
               LrgPhysicsWorldPrivate *priv,
               LrgRigidBody           *body_a,
               LrgRigidBody           *body_b,
               guint                   body_signal)
{
    const LrgManifold2D *best = NULL;
    gfloat               depth = -G_MAXFLOAT;
    guint                bi = 0;
    guint                m;
    guint                k;
    LrgCollisionInfo     info;
    LrgRigidBodyPrivate *pa = lrg_rigid_body_peek_private (body_a);
    LrgRigidBodyPrivate *pb = lrg_rigid_body_peek_private (body_b);

    for (m = 0; m < priv->manifolds->len; m++)
    {
        const LrgManifold2D *mf = &g_array_index (priv->manifolds, LrgManifold2D, m);

        for (k = 0; k < mf->n_points; k++)
            if (mf->depths[k] > depth)
            {
                depth = mf->depths[k];
                best = mf;
                bi = k;
            }
    }
    if (best == NULL)
        return;
    if (!pa->is_trigger && !pb->is_trigger)
    {
        info.body_a = G_OBJECT (body_a);
        info.body_b = G_OBJECT (body_b);
        info.normal_x = best->normal[0];
        info.normal_y = best->normal[1];
        info.penetration = best->depths[bi];
        info.contact_x = best->points[bi][0];
        info.contact_y = best->points[bi][1];
        g_signal_emit (self, signals[SIGNAL_COLLISION], 0, &info);
    }
    g_signal_emit (body_a, body_signal, 0, body_b, best->normal[0], best->normal[1]);
    g_signal_emit (body_b, body_signal, 0, body_a, -best->normal[0], -best->normal[1]);
}

/* solve_contacts:
 * Sequential impulses over the step's contacts (velocity iterations),
 * friction clamped by the normal impulse, then a position correction
 * that removes 40 % of the depth beyond a 1 cm slop. */
static void
solve_contacts (LrgPhysicsWorldPrivate *priv,
                gfloat                  dt)
{
    guint it;
    guint i;

    if (priv->contacts == NULL || priv->contacts->len == 0)
        return;
    for (it = 0; it < MAX (priv->velocity_iterations, 1u); it++)
    {
        for (i = 0; i < priv->contacts->len; i++)
        {
            Contact             *c = &g_array_index (priv->contacts, Contact, i);
            LrgRigidBodyPrivate *a = c->a;
            LrgRigidBodyPrivate *b = c->b;
            gfloat               t[2] = { -c->n[1], c->n[0] };
            gfloat               dv[2];
            gfloat               vn;
            gfloat               vt;
            gfloat               dp;
            gfloat               old;
            gfloat               p[2];

            dv[0] = (b->vel_x - b->angular_velocity * c->rb[1]) - (a->vel_x - a->angular_velocity * c->ra[1]);
            dv[1] = (b->vel_y + b->angular_velocity * c->rb[0]) - (a->vel_y + a->angular_velocity * c->ra[0]);
            /* normal: no approach (plus the bounce) */
            vn = dv[0] * c->n[0] + dv[1] * c->n[1];
            dp = c->normal_mass * (-vn + c->bias);
            old = c->pn;
            c->pn = MAX (old + dp, 0.0f);
            dp = c->pn - old;
            p[0] = dp * c->n[0];
            p[1] = dp * c->n[1];
            a->vel_x -= c->inv_mass_a * p[0];
            a->vel_y -= c->inv_mass_a * p[1];
            a->angular_velocity -= c->inv_i_a * (c->ra[0] * p[1] - c->ra[1] * p[0]);
            b->vel_x += c->inv_mass_b * p[0];
            b->vel_y += c->inv_mass_b * p[1];
            b->angular_velocity += c->inv_i_b * (c->rb[0] * p[1] - c->rb[1] * p[0]);

            /* friction, at most mu times the normal impulse */
            dv[0] = (b->vel_x - b->angular_velocity * c->rb[1]) - (a->vel_x - a->angular_velocity * c->ra[1]);
            dv[1] = (b->vel_y + b->angular_velocity * c->rb[0]) - (a->vel_y + a->angular_velocity * c->ra[0]);
            vt = dv[0] * t[0] + dv[1] * t[1];
            dp = -c->tangent_mass * vt;
            old = c->pt;
            c->pt = CLAMP (old + dp, -c->friction * c->pn, c->friction * c->pn);
            dp = c->pt - old;
            p[0] = dp * t[0];
            p[1] = dp * t[1];
            a->vel_x -= c->inv_mass_a * p[0];
            a->vel_y -= c->inv_mass_a * p[1];
            a->angular_velocity -= c->inv_i_a * (c->ra[0] * p[1] - c->ra[1] * p[0]);
            b->vel_x += c->inv_mass_b * p[0];
            b->vel_y += c->inv_mass_b * p[1];
            b->angular_velocity += c->inv_i_b * (c->rb[0] * p[1] - c->rb[1] * p[0]);
        }
    }
    /* push the overlap out (split by inverse mass) */
    for (i = 0; i < priv->contacts->len; i++)
    {
        Contact *c = &g_array_index (priv->contacts, Contact, i);
        gfloat   sum = c->inv_mass_a + c->inv_mass_b;
        gfloat   corr;

        if (!(sum > 0.0f) || c->depth <= 0.01f)
            continue;
        corr = 0.4f * (c->depth - 0.01f) / sum;
        c->a->pos_x -= c->inv_mass_a * corr * c->n[0];
        c->a->pos_y -= c->inv_mass_a * corr * c->n[1];
        c->b->pos_x += c->inv_mass_b * corr * c->n[0];
        c->b->pos_y += c->inv_mass_b * corr * c->n[1];
    }
    g_array_set_size (priv->contacts, 0);
    (void) dt;
}

static void
do_physics_step (LrgPhysicsWorld *self,
                 gfloat           dt)
{
    LrgPhysicsWorldPrivate *priv = lrg_physics_world_get_instance_private (self);
    LrgPhysicsWorldClass *klass = LRG_PHYSICS_WORLD_GET_CLASS (self);
    g_autoptr(GHashTable) alive = NULL;
    SweepEntry *sweep;
    guint body_signal;
    guint generation;
    guint n;
    guint i;

    /* Pre-step callback */
    if (klass->pre_step)
        klass->pre_step (self, dt);

    /* Integrate forces */
    for (i = 0; i < priv->bodies->len; i++)
    {
        LrgRigidBody *body = g_ptr_array_index (priv->bodies, i);
        integrate_body (body, priv->gravity_x, priv->gravity_y, dt);
    }

    /* Broad phase: snapshot, sort and sweep. The scratch arrays are taken
     * out of priv for the step, so a handler that steps the world again
     * gets fresh ones instead of trampling this step's. */
    n = priv->bodies->len;
    if (n >= 2)
    {
        GArray *sweep_arr = priv->sweep != NULL ? g_steal_pointer (&priv->sweep)
                                                : g_array_new (FALSE, FALSE, sizeof (SweepEntry));
        GArray *order_arr = priv->order != NULL ? g_steal_pointer (&priv->order)
                                                : g_array_new (FALSE, FALSE, sizeof (guint));
        GArray *pairs_arr = priv->pairs != NULL ? g_steal_pointer (&priv->pairs)
                                                : g_array_new (FALSE, FALSE, sizeof (guint64));

        g_array_set_size (sweep_arr, n);
        sweep = (SweepEntry *) (gpointer) sweep_arr->data;
        for (i = 0; i < n; i++)
            sweep_fill_entry (&sweep[i], g_ptr_array_index (priv->bodies, i));
        collect_candidate_pairs (sweep_arr, order_arr, pairs_arr);

        body_signal = lrg_rigid_body_get_collision_signal_id ();
        generation = priv->generation;

        for (i = 0; i < pairs_arr->len; i++)
        {
            guint64 key = g_array_index (pairs_arr, guint64, i);
            LrgRigidBody *body_a = sweep[key >> 32].body;
            LrgRigidBody *body_b = sweep[key & G_MAXUINT32].body;
            LrgRigidBodyPrivate *pa = lrg_rigid_body_peek_private (body_a);
            LrgRigidBodyPrivate *pb = lrg_rigid_body_peek_private (body_b);
            gfloat dx, dy;
            gfloat len;
            gfloat nx, ny;

            /* A handler changed the body list: from then on skip pairs
             * with a body that is no longer in the world. */
            if (priv->generation != generation || priv->bodies->len != n)
            {
                guint k;

                g_clear_pointer (&alive, g_hash_table_unref);
                alive = g_hash_table_new (g_direct_hash, g_direct_equal);
                for (k = 0; k < priv->bodies->len; k++)
                    g_hash_table_add (alive, g_ptr_array_index (priv->bodies, k));
                generation = priv->generation;
                n = priv->bodies->len;
            }
            if (alive != NULL &&
                (!g_hash_table_contains (alive, body_a) ||
                 !g_hash_table_contains (alive, body_b)))
                continue;

            /* Skip if both are static/kinematic */
            if (pa->body_type != LRG_RIGID_BODY_DYNAMIC &&
                pb->body_type != LRG_RIGID_BODY_DYNAMIC)
                continue;

            /* Collision layers/masks (lrg_rigid_body_can_collide) */
            if ((pa->collision_layer & pb->collision_mask) == 0 ||
                (pb->collision_layer & pa->collision_mask) == 0)
                continue;

            /* Exact AABB overlap on live state */
            if (!check_aabb_overlap (pa, pb))
                continue;

            /* 0.16: exact manifolds and contact resolution */
            if (priv->contact_solver)
            {
                if (pa->shape_type == LRG_COLLISION_SHAPE_CHAIN && pb->shape_type == LRG_COLLISION_SHAPE_CHAIN)
                    continue;
                if (priv->manifolds == NULL)
                    priv->manifolds = g_array_new (FALSE, FALSE, sizeof (LrgManifold2D));
                g_array_set_size (priv->manifolds, 0);
                if (lrg_collide2d (pa, pb, priv->manifolds) == 0)
                    continue;
                if (!pa->is_trigger && !pb->is_trigger)
                    add_contacts (priv, pa, pb, dt);
                emit_manifold (self, priv, body_a, body_b, body_signal);
                continue;
            }

            /* Compute simple normal (from A to B) */
            dx = pb->pos_x - pa->pos_x;
            dy = pb->pos_y - pa->pos_y;
            len = sqrtf (dx * dx + dy * dy);

            if (len > 0.0001f)
            {
                nx = dx / len;
                ny = dy / len;
            }
            else
            {
                nx = 1.0f;
                ny = 0.0f;
            }

            /* Emit collision signal for triggers, or apply response */
            if (pa->is_trigger || pb->is_trigger)
            {
                /* Trigger: just emit signal */
                g_signal_emit (body_a, body_signal, 0, body_b, nx, ny);
                g_signal_emit (body_b, body_signal, 0, body_a, -nx, -ny);
            }
            else
            {
                LrgCollisionInfo info;

                /* Physical collision: emit world signal. The bodies are
                 * referenced by the snapshot for the whole emission. */
                info.body_a = G_OBJECT (body_a);
                info.body_b = G_OBJECT (body_b);
                info.normal_x = nx;
                info.normal_y = ny;
                info.penetration = 0.0f;
                info.contact_x = (pa->pos_x + pb->pos_x) * 0.5f;
                info.contact_y = (pa->pos_y + pb->pos_y) * 0.5f;
                g_signal_emit (self, signals[SIGNAL_COLLISION], 0, &info);

                /* Emit on bodies */
                g_signal_emit (body_a, body_signal, 0, body_b, nx, ny);
                g_signal_emit (body_b, body_signal, 0, body_a, -nx, -ny);
            }
        }

        if (priv->contact_solver)
            solve_contacts (priv, dt);

        /* Drop the snapshot and hand the scratch back for the next step
         * (unless a nested step already put its own back). */
        for (i = 0; i < sweep_arr->len; i++)
            g_object_unref (sweep[i].body);
        g_array_set_size (sweep_arr, 0);
        if (priv->sweep == NULL)
            priv->sweep = sweep_arr;
        else
            g_array_unref (sweep_arr);
        if (priv->order == NULL)
            priv->order = order_arr;
        else
            g_array_unref (order_arr);
        if (priv->pairs == NULL)
            priv->pairs = pairs_arr;
        else
            g_array_unref (pairs_arr);
    }

    /* Post-step callback */
    if (klass->post_step)
        klass->post_step (self, dt);
}

/* ==========================================================================
 * Simulation
 * ========================================================================== */

void
lrg_physics_world_step (LrgPhysicsWorld *self,
                        gfloat           delta_time)
{
    LrgPhysicsWorldPrivate *priv;
    guint max_steps;
    guint steps;

    g_return_if_fail (LRG_IS_PHYSICS_WORLD (self));

    priv = lrg_physics_world_get_instance_private (self);

    if (priv->paused)
        return;

    /* Fixed timestep with accumulator */
    priv->accumulator += delta_time;

    /* Catch up at most MAX_CATCHUP_SECONDS (>= MIN_STEPS_PER_CALL steps)
     * per call; under overload the excess whole steps are dropped and
     * only the sub-step remainder carries over. */
    max_steps = (guint) ceilf (MAX_CATCHUP_SECONDS / priv->time_step);
    if (max_steps < MIN_STEPS_PER_CALL)
        max_steps = MIN_STEPS_PER_CALL;

    steps = 0;
    while (priv->accumulator >= priv->time_step)
    {
        if (steps == max_steps)
        {
            priv->accumulator = fmodf (priv->accumulator, priv->time_step);
            if (!isfinite (priv->accumulator))
                priv->accumulator = 0.0f;
            lrg_debug (LRG_LOG_DOMAIN,
                       "Physics step fell behind; dropped the excess time");
            break;
        }
        do_physics_step (self, priv->time_step);
        priv->accumulator -= priv->time_step;
        steps++;
    }
}

gboolean
lrg_physics_world_is_paused (LrgPhysicsWorld *self)
{
    LrgPhysicsWorldPrivate *priv;

    g_return_val_if_fail (LRG_IS_PHYSICS_WORLD (self), TRUE);

    priv = lrg_physics_world_get_instance_private (self);
    return priv->paused;
}

void
lrg_physics_world_set_paused (LrgPhysicsWorld *self,
                              gboolean         paused)
{
    LrgPhysicsWorldPrivate *priv;

    g_return_if_fail (LRG_IS_PHYSICS_WORLD (self));

    priv = lrg_physics_world_get_instance_private (self);

    if (priv->paused != paused)
    {
        priv->paused = paused;
        g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_PAUSED]);

        lrg_debug (LRG_LOG_DOMAIN, "Physics world %s", paused ? "paused" : "resumed");
    }
}

/* ==========================================================================
 * Queries
 * ========================================================================== */

static gboolean
raycast_impl (LrgPhysicsWorld *  self,
              gfloat             start_x,
              gfloat             start_y,
              gfloat             end_x,
              gfloat             end_y,
              guint32            layer_mask,
              gboolean           filter_layers,
              gboolean           include_triggers,
              LrgRigidBody *     ignore_body,
              LrgRigidBody **    out_hit_body,
              gfloat *           out_hit_x,
              gfloat *           out_hit_y,
              gfloat *           out_hit_normal_x,
              gfloat *           out_hit_normal_y)
{
    LrgPhysicsWorldPrivate *priv;
    LrgRigidBody *best_body = NULL;
    gdouble best_t = 1.0;
    gdouble origin[2] = { start_x, start_y };
    gdouble direction[2] = { (gdouble) end_x - start_x, (gdouble) end_y - start_y };
    gfloat best_normal[2] = { 0, 0 };
    guint i;

    if (out_hit_body) *out_hit_body = NULL;
    if (out_hit_x) *out_hit_x = 0;
    if (out_hit_y) *out_hit_y = 0;
    if (out_hit_normal_x) *out_hit_normal_x = 0;
    if (out_hit_normal_y) *out_hit_normal_y = 0;
    g_return_val_if_fail (LRG_IS_PHYSICS_WORLD (self), FALSE);
    g_return_val_if_fail (ignore_body == NULL || LRG_IS_RIGID_BODY (ignore_body), FALSE);
    if (!isfinite (start_x) || !isfinite (start_y) ||
        !isfinite (end_x) || !isfinite (end_y) ||
        (direction[0] == 0 && direction[1] == 0))
        return FALSE;
    priv = lrg_physics_world_get_instance_private (self);

    for (i = 0; i < priv->bodies->len; i++)
    {
        LrgRigidBody *body = g_ptr_array_index (priv->bodies, i);
        gfloat position[2];
        gfloat extent[2];
        gfloat normal[2] = { 0, 0 };
        gdouble enter = 0;
        gdouble leave = 1;
        gboolean intersects = TRUE;
        guint axis;

        if (body == ignore_body ||
            (!include_triggers && lrg_rigid_body_get_is_trigger (body)) ||
            (filter_layers && (layer_mask & lrg_rigid_body_get_collision_layer (body)) == 0))
            continue;
        lrg_rigid_body_get_position (body, &position[0], &position[1]);
        lrg_rigid_body_get_shape_bounds (body, &extent[0], &extent[1]);
        for (axis = 0; axis < 2; axis++)
        {
            gdouble lower;
            gdouble upper;
            gdouble near_t;
            gdouble far_t;
            gfloat sign = -1;

            if (!isfinite (position[axis]) || !isfinite (extent[axis]) || extent[axis] < 0)
            {
                intersects = FALSE;
                break;
            }
            lower = (gdouble) position[axis] - (gdouble) extent[axis] * 0.5;
            upper = (gdouble) position[axis] + (gdouble) extent[axis] * 0.5;
            if (direction[axis] == 0)
            {
                if (origin[axis] < lower || origin[axis] > upper)
                    intersects = FALSE;
                continue;
            }
            near_t = (lower - origin[axis]) / direction[axis];
            far_t = (upper - origin[axis]) / direction[axis];
            if (near_t > far_t)
            {
                gdouble swap = near_t;

                near_t = far_t;
                far_t = swap;
                sign = 1;
            }
            if (near_t > enter)
            {
                enter = near_t;
                normal[0] = normal[1] = 0;
                normal[axis] = sign;
            }
            leave = MIN (leave, far_t);
            if (enter > leave)
                intersects = FALSE;
        }
        if (intersects && (best_body == NULL || enter < best_t))
        {
            best_body = body;
            best_t = enter;
            best_normal[0] = normal[0];
            best_normal[1] = normal[1];
        }
    }
    if (best_body == NULL)
        return FALSE;
    if (out_hit_body) *out_hit_body = best_body;
    if (out_hit_x) *out_hit_x = origin[0] + direction[0] * best_t;
    if (out_hit_y) *out_hit_y = origin[1] + direction[1] * best_t;
    if (out_hit_normal_x) *out_hit_normal_x = best_normal[0];
    if (out_hit_normal_y) *out_hit_normal_y = best_normal[1];
    return TRUE;
}

gboolean
lrg_physics_world_raycast (LrgPhysicsWorld *self,
                           gfloat           start_x,
                           gfloat           start_y,
                           gfloat           end_x,
                           gfloat           end_y,
                           LrgRigidBody   **out_hit_body,
                           gfloat          *out_hit_x,
                           gfloat          *out_hit_y,
                           gfloat          *out_hit_normal_x,
                           gfloat          *out_hit_normal_y)
{
    return raycast_impl (self, start_x, start_y, end_x, end_y,
                         G_MAXUINT32, FALSE, TRUE, NULL,
                         out_hit_body, out_hit_x, out_hit_y,
                         out_hit_normal_x, out_hit_normal_y);
}

gboolean
lrg_physics_world_raycast_filtered (LrgPhysicsWorld *  self,
                                    gfloat             start_x,
                                    gfloat             start_y,
                                    gfloat             end_x,
                                    gfloat             end_y,
                                    guint32            layer_mask,
                                    gboolean           include_triggers,
                                    LrgRigidBody *     ignore_body,
                                    LrgRigidBody **    out_hit_body,
                                    gfloat *           out_hit_x,
                                    gfloat *           out_hit_y,
                                    gfloat *           out_hit_normal_x,
                                    gfloat *           out_hit_normal_y)
{
    return raycast_impl (self, start_x, start_y, end_x, end_y,
                         layer_mask, TRUE, include_triggers, ignore_body,
                         out_hit_body, out_hit_x, out_hit_y,
                         out_hit_normal_x, out_hit_normal_y);
}

GPtrArray *
lrg_physics_world_query_aabb (LrgPhysicsWorld *self,
                              gfloat           min_x,
                              gfloat           min_y,
                              gfloat           max_x,
                              gfloat           max_y)
{
    LrgPhysicsWorldPrivate *priv;
    GPtrArray *result;
    guint i;

    g_return_val_if_fail (LRG_IS_PHYSICS_WORLD (self), NULL);

    priv = lrg_physics_world_get_instance_private (self);
    result = g_ptr_array_new ();

    for (i = 0; i < priv->bodies->len; i++)
    {
        LrgRigidBody *body = g_ptr_array_index (priv->bodies, i);
        gfloat pos_x, pos_y;
        gfloat half_w, half_h;
        gfloat body_min_x, body_max_x, body_min_y, body_max_y;

        lrg_rigid_body_get_position (body, &pos_x, &pos_y);
        lrg_rigid_body_get_shape_bounds (body, &half_w, &half_h);
        half_w *= 0.5f;
        half_h *= 0.5f;

        body_min_x = pos_x - half_w;
        body_max_x = pos_x + half_w;
        body_min_y = pos_y - half_h;
        body_max_y = pos_y + half_h;

        /* Check overlap */
        if (body_max_x >= min_x && body_min_x <= max_x &&
            body_max_y >= min_y && body_min_y <= max_y)
        {
            g_ptr_array_add (result, body);
        }
    }

    return result;
}

GPtrArray *
lrg_physics_world_query_point (LrgPhysicsWorld *self,
                               gfloat           x,
                               gfloat           y)
{
    LrgPhysicsWorldPrivate *priv;
    GPtrArray *result;
    guint i;

    g_return_val_if_fail (LRG_IS_PHYSICS_WORLD (self), NULL);

    priv = lrg_physics_world_get_instance_private (self);
    result = g_ptr_array_new ();

    for (i = 0; i < priv->bodies->len; i++)
    {
        LrgRigidBody *body = g_ptr_array_index (priv->bodies, i);
        gfloat pos_x, pos_y;
        gfloat half_w, half_h;

        lrg_rigid_body_get_position (body, &pos_x, &pos_y);
        lrg_rigid_body_get_shape_bounds (body, &half_w, &half_h);
        half_w *= 0.5f;
        half_h *= 0.5f;

        /* Check if point is inside AABB */
        if (x >= pos_x - half_w && x <= pos_x + half_w &&
            y >= pos_y - half_h && y <= pos_y + half_h)
        {
            g_ptr_array_add (result, body);
        }
    }

    return result;
}

/* ==========================================================================
 * LrgSimStateful: the dynamic state of the world and its bodies, in body
 * order. Body membership and shapes are structure, not state: a rollback
 * restores into the same set of bodies (add/remove bodies outside the
 * rolled-back window, or rebuild the world before loading). Transient
 * bodies (lrg_rigid_body_set_transient(), 0.16) are left out: their
 * owners save and recreate them.
 * ========================================================================== */

/* count_persistent:
 * The bodies the world's own state holds (not the transient ones). */
static guint
count_persistent (LrgPhysicsWorldPrivate *priv)
{
    guint i;
    guint n = 0;

    for (i = 0; i < priv->bodies->len; i++)
        if (!lrg_rigid_body_peek_private (g_ptr_array_index (priv->bodies, i))->transient)
            n++;
    return n;
}

static void
lrg_physics_world_save_state (LrgSimStateful *stateful,
                              LrgStateBuffer *buffer)
{
    LrgPhysicsWorld *self = LRG_PHYSICS_WORLD (stateful);
    LrgPhysicsWorldPrivate *priv = lrg_physics_world_get_instance_private (self);
    guint i;

    lrg_state_buffer_write_float (buffer, priv->gravity_x);
    lrg_state_buffer_write_float (buffer, priv->gravity_y);
    lrg_state_buffer_write_float (buffer, priv->accumulator);
    lrg_state_buffer_write_boolean (buffer, priv->paused);
    /* transient bodies (0.16: destruction debris) are their owners' state */
    lrg_state_buffer_write_uint32 (buffer, count_persistent (priv));
    for (i = 0; i < priv->bodies->len; i++)
    {
        LrgRigidBodyPrivate *body;

        body = lrg_rigid_body_peek_private (g_ptr_array_index (priv->bodies, i));
        if (body->transient)
            continue;
        lrg_state_buffer_write_float (buffer, body->pos_x);
        lrg_state_buffer_write_float (buffer, body->pos_y);
        lrg_state_buffer_write_float (buffer, body->rotation);
        lrg_state_buffer_write_float (buffer, body->vel_x);
        lrg_state_buffer_write_float (buffer, body->vel_y);
        lrg_state_buffer_write_float (buffer, body->angular_velocity);
        lrg_state_buffer_write_float (buffer, body->force_x);
        lrg_state_buffer_write_float (buffer, body->force_y);
        lrg_state_buffer_write_float (buffer, body->torque);
        lrg_state_buffer_write_boolean (buffer, body->sleeping);
        lrg_state_buffer_write_float (buffer, body->sleep_time);
    }
}

static gboolean
lrg_physics_world_load_state (LrgSimStateful  *stateful,
                              LrgStateBuffer  *buffer,
                              GError         **error)
{
    LrgPhysicsWorld *self = LRG_PHYSICS_WORLD (stateful);
    LrgPhysicsWorldPrivate *priv = lrg_physics_world_get_instance_private (self);
    gfloat gravity_x;
    gfloat gravity_y;
    gfloat accumulator;
    gboolean paused;
    guint n_bodies;
    guint i;

    gravity_x = lrg_state_buffer_read_float (buffer);
    gravity_y = lrg_state_buffer_read_float (buffer);
    accumulator = lrg_state_buffer_read_float (buffer);
    paused = lrg_state_buffer_read_boolean (buffer);
    n_bodies = lrg_state_buffer_read_uint32 (buffer);
    if (!lrg_state_buffer_check (buffer, error))
        return FALSE;
    if (n_bodies != count_persistent (priv))
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                     "Physics state has %u bodies, the world has %u",
                     n_bodies, count_persistent (priv));
        return FALSE;
    }

    priv->gravity_x = gravity_x;
    priv->gravity_y = gravity_y;
    priv->accumulator = accumulator;
    priv->paused = paused;
    for (i = 0; i < priv->bodies->len; i++)
    {
        LrgRigidBody *rigid_body = g_ptr_array_index (priv->bodies, i);
        LrgRigidBodyPrivate *body = lrg_rigid_body_peek_private (rigid_body);

        if (body->transient)
            continue;

        body->pos_x = lrg_state_buffer_read_float (buffer);
        body->pos_y = lrg_state_buffer_read_float (buffer);
        body->rotation = lrg_state_buffer_read_float (buffer);
        body->vel_x = lrg_state_buffer_read_float (buffer);
        body->vel_y = lrg_state_buffer_read_float (buffer);
        body->angular_velocity = lrg_state_buffer_read_float (buffer);
        body->force_x = lrg_state_buffer_read_float (buffer);
        body->force_y = lrg_state_buffer_read_float (buffer);
        body->torque = lrg_state_buffer_read_float (buffer);
        body->sleeping = lrg_state_buffer_read_boolean (buffer);
        body->sleep_time = lrg_state_buffer_read_float (buffer);
    }
    return lrg_state_buffer_check (buffer, error);
}

static void
lrg_physics_world_sim_stateful_init (LrgSimStatefulInterface *iface)
{
    iface->save_state = lrg_physics_world_save_state;
    iface->load_state = lrg_physics_world_load_state;
}

/* ==========================================================================
 * Debug drawing (0.9.0)
 * ========================================================================== */

/* The body colour of the 3D world's debug draw for a 2D body. */
static void
debug_body_color (LrgRigidBody *body,
                  gboolean      dim,
                  GrlColor     *out)
{
	if (lrg_rigid_body_get_is_trigger (body))
	{
		out->r = 240; out->g = 220; out->b = 60;
	}
	else
	{
		switch (lrg_rigid_body_get_body_type (body))
		{
		case LRG_RIGID_BODY_DYNAMIC:
			out->r = 80; out->g = 220; out->b = 100;
			break;
		case LRG_RIGID_BODY_KINEMATIC:
			out->r = 90; out->g = 150; out->b = 250;
			break;
		case LRG_RIGID_BODY_STATIC:
		default:
			out->r = 160; out->g = 160; out->b = 170;
			break;
		}
	}
	out->a = dim ? 110 : 255;
}

void
lrg_physics_world_debug_draw (LrgPhysicsWorld       *self,
                              LrgDebugDraw          *draw,
                              LrgDynamicsDebugFlags  flags)
{
	GPtrArray *bodies;
	guint      prev_category;
	guint      i;

	g_return_if_fail (LRG_IS_PHYSICS_WORLD (self));
	g_return_if_fail (LRG_IS_DEBUG_DRAW (draw));

	bodies = lrg_physics_world_get_bodies (self);
	if (bodies == NULL || flags == LRG_DYNAMICS_DEBUG_NONE)
		return;

	prev_category = lrg_debug_draw_get_category (draw);
	lrg_debug_draw_set_category (draw, LRG_DEBUG_CATEGORY_PHYSICS);

	for (i = 0; i < bodies->len; i++)
	{
		LrgRigidBody *body = g_ptr_array_index (bodies, i);
		gboolean      sleeping = lrg_rigid_body_is_sleeping (body);
		GrlColor      color;
		GrlVector2    centre;
		gfloat        x, y, w, h, angle, c, s;

		lrg_rigid_body_get_position (body, &x, &y);
		lrg_rigid_body_get_shape_bounds (body, &w, &h);
		angle = lrg_rigid_body_get_rotation (body);
		c = cosf (angle);
		s = sinf (angle);
		centre.x = x;
		centre.y = y;
		debug_body_color (body, sleeping && (flags & LRG_DYNAMICS_DEBUG_SLEEPING) != 0, &color);

		/* Shapes: a rotated box outline, or a circle with a radius tick. */
		if ((flags & LRG_DYNAMICS_DEBUG_SHAPES) != 0)
		{
			if (lrg_rigid_body_get_shape_type (body) == LRG_COLLISION_SHAPE_CIRCLE)
			{
				gfloat     r = w * 0.5f;
				GrlVector2 tip;

				tip.x = x + c * r;
				tip.y = y + s * r;
				lrg_debug_draw_circle_2d (draw, &centre, r, &color, 0.0f);
				lrg_debug_draw_line_2d (draw, &centre, &tip, &color, 0.0f);
			}
			else
			{
				static const gfloat sx[4] = { -1.0f, 1.0f, 1.0f, -1.0f };
				static const gfloat sy[4] = { -1.0f, -1.0f, 1.0f, 1.0f };
				GrlVector2          corner[4];
				guint               k;

				for (k = 0; k < 4; k++)
				{
					gfloat lx = sx[k] * w * 0.5f;
					gfloat ly = sy[k] * h * 0.5f;

					corner[k].x = x + c * lx - s * ly;
					corner[k].y = y + s * lx + c * ly;
				}
				for (k = 0; k < 4; k++)
					lrg_debug_draw_line_2d (draw, &corner[k], &corner[(k + 1) % 4], &color, 0.0f);
			}
		}
		else if (sleeping && (flags & LRG_DYNAMICS_DEBUG_SLEEPING) != 0)
			lrg_debug_draw_circle_2d (draw, &centre, 2.0f, &color, 0.0f);

		/* The collision AABB (what the 2D world actually tests). */
		if ((flags & LRG_DYNAMICS_DEBUG_AABBS) != 0)
		{
			GrlColor box = { 230, 120, 230, 160 };

			lrg_debug_draw_rect_2d (draw, x - w * 0.5f, y - h * 0.5f, w, h, &box, 0.0f);
		}

		if ((flags & LRG_DYNAMICS_DEBUG_CENTER_OF_MASS) != 0)
		{
			GrlColor dot = { 255, 255, 255, 255 };

			lrg_debug_draw_circle_2d (draw, &centre, 1.5f, &dot, 0.0f);
		}

		/* Velocity: where the body gets in a tenth of a second. */
		if ((flags & LRG_DYNAMICS_DEBUG_VELOCITY) != 0 &&
		    lrg_rigid_body_get_body_type (body) != LRG_RIGID_BODY_STATIC)
		{
			GrlColor   vc = { 250, 140, 60, 255 };
			GrlVector2 tip;
			gfloat     vx, vy;

			lrg_rigid_body_get_velocity (body, &vx, &vy);
			tip.x = x + vx * 0.1f;
			tip.y = y + vy * 0.1f;
			lrg_debug_draw_line_2d (draw, &centre, &tip, &vc, 0.0f);
		}
	}

	lrg_debug_draw_set_category (draw, prev_category);
}
