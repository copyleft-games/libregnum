/* lrg-dynamics-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Portions derived from Jolt Physics (MIT), Copyright 2021 Jorrit Rouwe.
 *
 * Internal glue between lrg-dynamics.c (bodies, pipeline, queries) and
 * lrg-contact-solver.c (solver bodies, constraints, contact constraint
 * maths). Not installed, not introspected.
 */

#pragma once

#include <glib-object.h>
#include "lrg-contact-solver.h"
#include "lrg-dynamics.h"

G_BEGIN_DECLS

/* ==========================================================================
 * Small maths shared by the solver (column-major 3x3, xyzw quaternions)
 * ========================================================================== */

G_GNUC_INTERNAL void lrg_dyn_quat_rotate (const gfloat *q, const gfloat *v, gfloat *out);
G_GNUC_INTERNAL void lrg_dyn_quat_inv_rotate (const gfloat *q, const gfloat *v, gfloat *out);
G_GNUC_INTERNAL void lrg_dyn_quat_mul (const gfloat *a, const gfloat *b, gfloat *out);
G_GNUC_INTERNAL void lrg_dyn_quat_normalize (gfloat *q);
/* q <- normalize (q + 0.5 * (theta, 0) * q): turn by the rotation vector theta */
G_GNUC_INTERNAL void lrg_dyn_quat_add_rotation (gfloat *q, const gfloat *theta);
G_GNUC_INTERNAL void lrg_dyn_quat_to_mat3 (const gfloat *q, gfloat *m);
G_GNUC_INTERNAL void lrg_dyn_mat3_mul_vec (const gfloat *m, const gfloat *v, gfloat *out);
G_GNUC_INTERNAL void lrg_dyn_mat3_mul (const gfloat *a, const gfloat *b, gfloat *out);
G_GNUC_INTERNAL void lrg_dyn_mat3_transpose (const gfloat *m, gfloat *out);
G_GNUC_INTERNAL gboolean lrg_dyn_mat3_invert (const gfloat *m, gfloat *out);
/* any unit vector perpendicular to the unit vector n (deterministic) */
G_GNUC_INTERNAL void lrg_dyn_perpendicular (const gfloat *n, gfloat *out);

/* A body's rest state (quiet substep count, asleep, frozen): not part of
 * any public state, but a destructible that rebuilds its bodies after a
 * state load restores it so a run that loaded matches one that did not. */
G_GNUC_INTERNAL gboolean lrg_dyn_get_body_rest (LrgDynamicsWorld *self, guint body_id, guint *quiet,
                                                gboolean *sleeping, gboolean *frozen);
G_GNUC_INTERNAL gboolean lrg_dyn_set_body_rest (LrgDynamicsWorld *self, guint body_id, guint quiet,
                                                gboolean sleeping, gboolean frozen);

/* A body's pose exactly as stored: the centre of mass (not the origin
 * the public getters derive from it) and the orientation without the
 * normalisation every public setter applies. A body rebuilt from the
 * public pose can differ from the saved one by an ulp; a destructible
 * that must hand another process its bodies bit for bit (a replication
 * snapshot) carries these too. The setter refuses values that are not
 * finite or a quaternion that is not a rotation up to rounding, wakes
 * nobody and leaves velocities and rest alone. */
G_GNUC_INTERNAL gboolean lrg_dyn_get_body_exact_pose (LrgDynamicsWorld *self, guint body_id, gfloat *center,
                                                      gfloat *orientation);
G_GNUC_INTERNAL gboolean lrg_dyn_set_body_exact_pose (LrgDynamicsWorld *self, guint body_id, const gfloat *center,
                                                      const gfloat *orientation);

/* Contact state (0.18.1): the solver memory of a set of bodies, for a
 * destructible that hands its moving rubble to another process (a
 * replication snapshot). Poses, velocities and rest make the same
 * bodies; this makes the same pile: the persistent manifolds of the
 * bodies' pairs (matched points, warm-start impulses, the body pair
 * cache), which body of each pair is A and the order the solver walks
 * the pairs in (both are slot order in the saving world; the loading
 * world reproduces them with ranks and keeps its own slots and ids),
 * the allocator state that decides the same for bodies made later,
 * sleep groups, the broadphase boxes of resting bodies and the
 * remainder of the fixed-step clock. The layout and what is not carried
 * are described at the functions in lrg-dynamics.c and in
 * docs/modules/physics/dynamics.org.
 *
 * @bodies is the caller's list; both sides pass the same bodies in the
 * same order (each side's own ids). A manifold's other body, when it is
 * not in the list, is named by @name (0: by the built-in name, a hash of
 * the body's kind, exact pose and velocities, which finds the ground
 * and any body that is in step on the other side) and found again by
 * @find (LRG_DYNAMICS_WORLD_BODY: not here). A manifold whose other
 * body is not found is dropped and counted in @dropped; that pair
 * starts cold.
 *
 * Call load after the bodies have their exact poses, velocities and
 * rest. The bytes are untrusted: load checks all of them (and the list)
 * first and changes nothing when it returns FALSE. A world that never
 * loads one computes exactly what it did before these existed. */
typedef guint64 (*LrgDynPartnerNameFunc) (LrgDynamicsWorld *world, guint body_id, gpointer user_data);
typedef guint   (*LrgDynPartnerFindFunc) (LrgDynamicsWorld *world, guint64 name, gpointer user_data);

G_GNUC_INTERNAL gboolean lrg_dyn_save_contact_state (LrgDynamicsWorld *self, const guint *bodies, guint n_bodies,
                                                     LrgDynPartnerNameFunc name, gpointer user_data,
                                                     GByteArray *out);
G_GNUC_INTERNAL gboolean lrg_dyn_check_contact_state (const guint8 *data, gsize size, guint n_bodies);
G_GNUC_INTERNAL gboolean lrg_dyn_load_contact_state (LrgDynamicsWorld *self, const guint *bodies, guint n_bodies,
                                                     const guint8 *data, gsize size, LrgDynPartnerFindFunc find,
                                                     gpointer user_data, guint *dropped, GError **error);

/* What touches one body after the last substep, up to @max of them in the order the solver
 * walks: a living body (lrg-living-body.c) feels its feet with it each substep, and would
 * have to look through all contacts of the world twice otherwise.  @frictions gets that of
 * each contact.  Returns how many were written. */
G_GNUC_INTERNAL guint lrg_dyn_get_body_contacts (LrgDynamicsWorld *self, guint body_id, LrgDynamicsContact *contacts,
                                                 gfloat *frictions, guint max);

/* More rounds of the solver for whatever touches this body: for chains of joints that stand
 * on the ground by muscles.  Nothing changes for a world in which nobody asks. */
G_GNUC_INTERNAL void lrg_dyn_set_careful (LrgDynamicsWorld *self, guint body_id, guint rounds);

/* The same for as long as a constraint acts, and for both of its bodies: a stiff push in a
 * chain of joints, as that of a cylinder. */
G_GNUC_INTERNAL void  _lrg_physics_constraint_set_rounds (LrgPhysicsConstraint *self, guint rounds);
G_GNUC_INTERNAL guint _lrg_physics_constraint_get_rounds (LrgPhysicsConstraint *self);

/* Refresh body->inv_inertia = R * inv_inertia_local * R^T. */
G_GNUC_INTERNAL void lrg_dyn_solver_body_update_inertia (LrgSolverBody *body);

/* ==========================================================================
 * Contact solver settings and constraint bookkeeping
 * ========================================================================== */

typedef struct
{
	guint    velocity_iterations;
	guint    position_iterations;
	gfloat   baumgarte;
	gfloat   penetration_slop;
	gfloat   speculative_distance;
	gfloat   restitution_threshold;
	gboolean warm_starting;
	gfloat   max_correction;
} LrgContactSolverSettings;

G_GNUC_INTERNAL const LrgContactSolverSettings *lrg_dyn_contact_solver_settings (LrgContactSolver *self);

G_GNUC_INTERNAL void     lrg_dyn_constraint_attach (LrgPhysicsConstraint *self, guint world_id);
G_GNUC_INTERNAL void     lrg_dyn_constraint_detach (LrgPhysicsConstraint *self);
G_GNUC_INTERNAL gboolean lrg_dyn_constraint_take_dirty (LrgPhysicsConstraint *self);

/* ==========================================================================
 * Contact manifolds (persistent between substeps)
 * ========================================================================== */

#define LRG_DYN_MAX_POINTS (4u)

/* Manifold flags */
#define LRG_DYN_MANIFOLD_SENSOR   (1u << 0)  /* no response, overlap only */
#define LRG_DYN_MANIFOLD_TOUCHING (1u << 1)  /* some point has depth > 0 */
#define LRG_DYN_MANIFOLD_ACTIVE   (1u << 2)  /* solved this substep */
#define LRG_DYN_MANIFOLD_SLIDING  (1u << 3)  /* it slid at the end of the last one; only with a pair function */
#define LRG_DYN_MANIFOLD_PAIR     (1u << 4)  /* goes by the pair function: its points know due and usual */

/* One velocity row (Jolt's AxisConstraintPart): the angular Jacobian
 * terms r x d and I^-1 (r x d) of both bodies, cached at setup so an
 * iteration is a few dot products. */
typedef struct
{
	gfloat ra_d[3];
	gfloat ia_ra_d[3];
	gfloat rb_d[3];
	gfloat ib_rb_d[3];
	gfloat mass;
} LrgDynRow;

typedef struct
{
	gfloat  local_a[3];        /* point on A, A's centre-of-mass frame */
	gfloat  local_b[3];        /* point on B, B's centre-of-mass frame */
	gfloat  world_a[3];        /* point on A at generation */
	gfloat  world_b[3];        /* point on B at generation */
	gfloat  depth;             /* > 0 penetration, < 0 speculative gap */
	guint32 feature;

	/* solver state (setup) */
	gfloat  r_a[3];            /* A's point from A's centre of mass */
	gfloat  r_b[3];            /* B's point from B's centre of mass */
	LrgDynRow normal_row;
	gfloat  target_velocity;   /* the normal row's bias */
	gfloat  friction_lever;    /* distance to the friction centre */

	/* accumulated impulse (warm started) */
	gfloat  normal_impulse;

	/* bounce (0.38), only with a pair function */
	gfloat  bounce;            /* m/s to part with in this substep, 0: none */
	gfloat  due;               /* m/s it comes back with when it has touched */
	gfloat  usual;             /* normal_impulse as far as it is a load and no blow */
} LrgDynContactPoint;

typedef struct
{
	guint64             key;       /* (min id << 32) | max id */
	guint               a;         /* body slot of A */
	guint               b;         /* body slot of B */
	LrgSolverBody      *body_a;
	LrgSolverBody      *body_b;
	gfloat              normal[3]; /* world, A -> B */
	gfloat              tangent[2][3];
	gfloat              friction;
	gfloat              restitution;
	guint               n_points;
	guint               flags;
	gint                kind;      /* LrgDynamicsContactKind */
	guint               sub_shape_a;
	guint               sub_shape_b;
	gfloat              closing_speed; /* approach speed at generation */

	/* Body pair cache (Jolt): B's pose in A's frame when the manifold
	 * was generated, and the normal in A's frame. While the relative
	 * pose barely changes the manifold is refreshed instead of rebuilt. */
	gboolean            cacheable;
	gfloat              cache_rel_pos[3];
	gfloat              cache_rel_rot[4];
	gfloat              normal_local_a[3];

	/* Manifold friction (Jolt): two tangent rows at each body's friction
	 * point (the average of its contact points) and a twist row about
	 * the normal, bounded by mu * the summed normal impulses. */
	gfloat              friction_r_a[3];
	gfloat              friction_r_b[3];
	LrgDynRow           tangent_row[2];
	gfloat              twist_mass;
	gfloat              tangent_impulse[2];
	gfloat              twist_impulse;
	LrgDynContactPoint  points[LRG_DYN_MAX_POINTS];

	/* Rolling resistance (0.38), only with a pair function: the arm in m at
	 * which the normal force acts ahead of a rolling body. */
	gfloat              rolling;
	gfloat              roll_impulse[3];
	gfloat              carried;     /* N, a mean over a few substeps */
	gfloat              sink;        /* how far one lies in the other where that is soft, m; 0 without a pair function */
	gfloat              apart;       /* m of cloth between the two (0.45), 0: none; for one step, not saved */
} LrgDynManifold;

/* Velocity-level setup of one manifold for a substep of @dt. */
G_GNUC_INTERNAL void     lrg_dyn_manifold_setup (LrgDynManifold                 *m,
                                                 const LrgContactSolverSettings *settings,
                                                 gfloat                          dt);
G_GNUC_INTERNAL void     lrg_dyn_manifold_warm_start (LrgDynManifold *m,
                                                      gfloat          ratio);
G_GNUC_INTERNAL gboolean lrg_dyn_manifold_solve_velocity (LrgDynManifold *m,
                                                          gboolean        reverse);
G_GNUC_INTERNAL gboolean lrg_dyn_manifold_solve_position (LrgDynManifold                 *m,
                                                          const LrgContactSolverSettings *settings);
/* How fast the two slide on each other at the friction point, m/s. */
G_GNUC_INTERNAL gfloat   lrg_dyn_manifold_sliding_speed (const LrgDynManifold *m);
/* Copy impulses from @old into matching points of @m (feature id or
 * local proximity); returns how many points were matched. */
G_GNUC_INTERNAL guint    lrg_dyn_manifold_match (LrgDynManifold       *m,
                                                 const LrgDynManifold *old);

/*
 * LrgDynBodyView: what a force that follows the body's motion (liquid, wind)
 * needs to know of it at the start of a substep.
 */
typedef struct
{
	gfloat   com[3];          /* centre of mass in the world */
	gfloat   velocity[3];
	gfloat   spin[3];
	gfloat   mass;
	gfloat   inv_inertia[9];  /* in the world */
	gfloat   gravity[3];      /* the acceleration, its factor counted */
	gfloat   force[3];        /* what others asked for this substep */
	gfloat   torque[3];
	gfloat   damping[2];      /* linear and angular, 1/s */
	gboolean sleeping;
	gfloat   riding;          /* kg that a constraint holds in it (a filling), not in mass */
	gfloat   ride_arm[3];     /* where they are, from com, in the world */
} LrgDynBodyView;

/* FALSE for a body that does not move by itself. */
G_GNUC_INTERNAL gboolean lrg_dyn_world_view_body (LrgDynamicsWorld *self,
                                                  guint             body_id,
                                                  LrgDynBodyView   *out);

/* Says what moves inside a body and hangs on it by a constraint, so that whoever
 * works out how it will move counts it; 0 kg for nothing. */
G_GNUC_INTERNAL void     lrg_dyn_world_set_riding (LrgDynamicsWorld *self,
                                                   guint             body_id,
                                                   guint64           who,
                                                   gfloat            mass,
                                                   const gfloat     *place);

/* What presses on what: @on is a body, @by the one that touches it, @force what that
 * does to @on in N at @point, @closing how fast they came together before that, m/s.  For every point at which two touch and for both of them,
 * also while they sleep. */
typedef void (*LrgDynPressFunc) (guint         on,
                                 guint         by,
                                 const gfloat *force,
                                 const gfloat *point,
                                 gfloat        closing,
                                 gpointer      user_data);

G_GNUC_INTERNAL void     lrg_dyn_world_foreach_press (LrgDynamicsWorld *self,
                                                      LrgDynPressFunc   func,
                                                      gpointer          user_data);

/* Gives a body that does not move by itself another shape, which has to have as many
 * parts and to differ by hairs from the one before: who stands on it goes on standing
 * with the same grip.  FALSE when it has to be done with
 * lrg_dynamics_world_set_shape(). */
G_GNUC_INTERNAL gboolean lrg_dyn_world_bend_shape (LrgDynamicsWorld *self,
                                                   guint             body_id,
                                                   LrgPhysicsShape  *shape);

/* Has light things bear heavy ones: a body that stands on something and carries more
 * than @ratio times its own mass goes into the solver with a @ratio-th of that.  The
 * solver passes loads on from contact to contact, which takes about as many rounds as
 * one is heavier than the other; without this a safe falls through a cardboard box.
 * Each call with a @ratio above 0 has to be taken back by one with 0; the smallest that
 * was given counts. */
G_GNUC_INTERNAL void     lrg_dyn_world_bear (LrgDynamicsWorld *self,
                                             gfloat            ratio);

/* Leaves @distance m, 2 cm at most, between two bodies in the next substep: there is a cloth.
 * It has to be said anew for each; of several the largest counts. */
G_GNUC_INTERNAL void     lrg_dyn_world_keep_apart (LrgDynamicsWorld *self,
                                                   guint             body_a,
                                                   guint             body_b,
                                                   gfloat            distance);

/* The acceleration that everything falls with. */
G_GNUC_INTERNAL void     lrg_dyn_world_get_gravity (LrgDynamicsWorld *self,
                                                    gfloat           *out_gravity);

/* m/s: no point of a body that is awake is faster than that. */
G_GNUC_INTERNAL gfloat   lrg_dyn_world_get_fastest (LrgDynamicsWorld *self);

/* Force and torque for the next substep without waking the body or keeping it
 * awake, so that what floats at rest can go to sleep. */
G_GNUC_INTERNAL void     lrg_dyn_world_add_quiet_force (LrgDynamicsWorld *self,
                                                        guint             body_id,
                                                        const gfloat     *force,
                                                        const gfloat     *torque);

/* How fast two bodies came at each other in the step before, 0 when they were
 * not near.  A contact that is seen coming is braked in the step before they
 * touch, and what LrgDynamicsContact.relative_speed says then is the rest. */
G_GNUC_INTERNAL gfloat   lrg_dyn_world_get_approach_speed (LrgDynamicsWorld *self,
                                                           guint             body_a,
                                                           guint             body_b);

/* From now on it keeps how fast each two came at each other, for some substeps: also
 * those that were braked before they touched, or swept.  @func hears of blows that no
 * contact-added tells of, for the solver sent the two back before they touched; it may
 * remember them, and do nothing yet. */
typedef void (*LrgDynMissedFunc) (LrgDynamicsWorld   *self,
                                  LrgDynamicsContact *contact,
                                  gpointer            user_data);

G_GNUC_INTERNAL void     lrg_dyn_world_watch_coming       (LrgDynamicsWorld *self,
                                                           LrgDynMissedFunc  func,
                                                           gpointer          user_data);
G_GNUC_INTERNAL void     lrg_dyn_world_unwatch_coming     (LrgDynamicsWorld *self,
                                                           LrgDynMissedFunc  func,
                                                           gpointer          user_data);
/* That blow is taken: the next one has a speed of its own. */
G_GNUC_INTERNAL void     lrg_dyn_world_forget_coming      (LrgDynamicsWorld *self,
                                                           guint             body_a,
                                                           guint             body_b);
/* The fastest of that, m/s; 0 when nobody watches or they were not near. */
G_GNUC_INTERNAL gfloat   lrg_dyn_world_get_coming_speed   (LrgDynamicsWorld *self,
                                                           guint             body_a,
                                                           guint             body_b);

/* Moves a dynamic body by a little without making it another place: its contacts, its rest
 * and what is drawn between the steps stay.  For what works out the way of a body itself, from
 * "pre-substep". */
G_GNUC_INTERNAL void lrg_dyn_shift_body (LrgDynamicsWorld *self, guint body_id, const gfloat *by);

G_END_DECLS
