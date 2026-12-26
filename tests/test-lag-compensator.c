/* test-lag-compensator.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLagCompensator: shots against single shapes with known answers,
 * random shots against a slow reference that samples the exact distance to
 * each shape, rewinding, interpolation, teleports and limits, the level in
 * the way, refusal of impossible input, and a duel over a laggy line.
 */

#include <glib.h>
#include <gio/gio.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#define EPS (1e-3f)

static const gfloat identity[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

static LrgLagPose
pose_at_point (gfloat x, gfloat y, gfloat z)
{
    LrgLagPose pose;

    pose.position[0] = x;
    pose.position[1] = y;
    pose.position[2] = z;
    memcpy (pose.rotation, identity, sizeof (identity));
    return pose;
}

static LrgLagShape
make_shape (LrgLagShapeKind kind, gfloat ax, gfloat ay, gfloat az,
            gfloat bx, gfloat by, gfloat bz, gfloat radius)
{
    LrgLagShape shape = { 0 };

    shape.kind = kind;
    shape.a[0] = ax;
    shape.a[1] = ay;
    shape.a[2] = az;
    shape.b[0] = bx;
    shape.b[1] = by;
    shape.b[2] = bz;
    shape.radius = radius;
    return shape;
}

static LrgLagQuery
make_shot (gdouble now, gdouble view_time, gfloat ox, gfloat oy, gfloat oz,
           gfloat dx, gfloat dy, gfloat dz)
{
    LrgLagQuery query = { 0 };

    query.now = now;
    query.view_time = view_time;
    query.origin[0] = ox;
    query.origin[1] = oy;
    query.origin[2] = oz;
    query.direction[0] = dx;
    query.direction[1] = dy;
    query.direction[2] = dz;
    query.max_distance = 100.0f;
    return query;
}

static void
add_one (LrgLagCompensator *lag, guint64 id, LrgLagShape shape, LrgLagPose pose)
{
    g_autoptr(GError) error = NULL;

    g_assert_true (lrg_lag_compensator_add_entity (lag, id, &shape, 1, 1, &error));
    g_assert_no_error (error);
    g_assert_true (lrg_lag_compensator_record (lag, id, 0.0, &pose, 1, FALSE));
}

static void
assert_vec (const gfloat *v, gfloat x, gfloat y, gfloat z)
{
    g_assert_cmpfloat_with_epsilon (v[0], x, EPS);
    g_assert_cmpfloat_with_epsilon (v[1], y, EPS);
    g_assert_cmpfloat_with_epsilon (v[2], z, EPS);
}

/* ==========================================================================
 * Shapes
 * ========================================================================== */

static void
test_shapes (void)
{
    g_autoptr(LrgLagCompensator) lag = lrg_lag_compensator_new (0.25);
    LrgLagPose turned = pose_at_point (0.0f, 0.0f, 0.0f);
    LrgLagShape box = make_shape (LRG_LAG_SHAPE_BOX, 0, 0, 0, 1, 2, 3, 0);
    LrgLagQuery shot;
    LrgLagHit hit;

    /* Sphere, head on, thick, and past it */
    add_one (lag, 1, make_shape (LRG_LAG_SHAPE_SPHERE, 0, 1, 0, 0, 0, 0, 0.5f), pose_at_point (10, 0, 0));
    shot = make_shot (0, 0, 0, 1, 0, 5, 0, 0);       /* any length of direction */
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, &hit));
    g_assert_cmpfloat_with_epsilon (hit.distance, 9.5f, EPS);
    assert_vec (hit.position, 9.5f, 1.0f, 0.0f);
    assert_vec (hit.normal, -1.0f, 0.0f, 0.0f);
    shot.radius = 0.25f;
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, &hit));
    g_assert_cmpfloat_with_epsilon (hit.distance, 9.25f, EPS);
    assert_vec (hit.position, 9.5f, 1.0f, 0.0f);
    shot = make_shot (0, 0, 0, 1.6f, 0, 1, 0, 0);
    g_assert_false (lrg_lag_compensator_cast (lag, &shot, NULL));
    shot.radius = 0.2f;
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, NULL));
    shot = make_shot (0, 0, 20, 1, 0, 1, 0, 0);      /* behind the shooter */
    g_assert_false (lrg_lag_compensator_cast (lag, &shot, NULL));

    /* Capsule: side, top, and too short a shot */
    add_one (lag, 1, make_shape (LRG_LAG_SHAPE_CAPSULE, 0, 0.5f, 0, 0, 1.5f, 0, 0.5f), pose_at_point (10, 0, 0));
    shot = make_shot (0, 0, 0, 1, 0, 1, 0, 0);
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, &hit));
    g_assert_cmpfloat_with_epsilon (hit.distance, 9.5f, EPS);
    assert_vec (hit.normal, -1, 0, 0);
    shot = make_shot (0, 0, 10, 9, 0, 0, -1, 0);
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, &hit));
    g_assert_cmpfloat_with_epsilon (hit.distance, 7.0f, EPS);
    assert_vec (hit.normal, 0, 1, 0);
    shot.max_distance = 6.9f;
    g_assert_false (lrg_lag_compensator_cast (lag, &shot, NULL));

    /* Box turned a quarter round y: its z side faces x */
    turned.rotation[1] = turned.rotation[3] = sqrtf (0.5f);
    turned.position[0] = 10.0f;
    add_one (lag, 1, box, turned);
    shot = make_shot (0, 0, 0, 0, 0, 1, 0, 0);
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, &hit));
    g_assert_cmpfloat_with_epsilon (hit.distance, 7.0f, EPS);
    assert_vec (hit.normal, -1, 0, 0);
    shot.radius = 0.5f;
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, &hit));
    g_assert_cmpfloat_with_epsilon (hit.distance, 6.5f, EPS);
    assert_vec (hit.normal, -1, 0, 0);

    /* From inside, and a blow without length */
    shot = make_shot (0, 0, 10, 0, 0, 0, 0, 1);
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, &hit));
    g_assert_cmpfloat (hit.distance, ==, 0.0f);
    assert_vec (hit.normal, 0, 0, -1);
    shot = make_shot (0, 0, 6.5f, 0, 0, 1, 0, 0);
    shot.max_distance = 0.0f;
    g_assert_false (lrg_lag_compensator_cast (lag, &shot, NULL));
    shot.radius = 0.6f;
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, NULL));
}

/* Exact distance from a point to a shape under a pose */
static gdouble
shape_distance (const LrgLagShape *shape, const LrgLagPose *pose, const gdouble *point)
{
    const gfloat *q = pose->rotation;
    gdouble v[3];
    gdouble t[3];
    gdouble p[3];
    gdouble sum = 0.0;
    guint k;

    /* Into the pose's space */
    for (k = 0; k < 3; k++)
        v[k] = point[k] - pose->position[k];
    t[0] = 2.0 * (-q[1] * v[2] + q[2] * v[1]);
    t[1] = 2.0 * (-q[2] * v[0] + q[0] * v[2]);
    t[2] = 2.0 * (-q[0] * v[1] + q[1] * v[0]);
    p[0] = v[0] + q[3] * t[0] - q[1] * t[2] + q[2] * t[1] - shape->a[0];
    p[1] = v[1] + q[3] * t[1] - q[2] * t[0] + q[0] * t[2] - shape->a[1];
    p[2] = v[2] + q[3] * t[2] - q[0] * t[1] + q[1] * t[0] - shape->a[2];

    if (shape->kind == LRG_LAG_SHAPE_BOX)
    {
        for (k = 0; k < 3; k++)
        {
            gdouble out = MAX (fabs (p[k]) - shape->b[k], 0.0);

            sum += out * out;
        }
        return sqrt (sum);
    }
    if (shape->kind == LRG_LAG_SHAPE_CAPSULE)
    {
        gdouble axis[3];
        gdouble along = 0.0;
        gdouble length = 0.0;

        for (k = 0; k < 3; k++)
        {
            axis[k] = shape->b[k] - shape->a[k];
            along += p[k] * axis[k];
            length += axis[k] * axis[k];
        }
        along = length > 0.0 ? CLAMP (along / length, 0.0, 1.0) : 0.0;
        for (k = 0; k < 3; k++)
            p[k] -= axis[k] * along;
    }
    for (k = 0; k < 3; k++)
        sum += p[k] * p[k];
    return MAX (sqrt (sum) - shape->radius, 0.0);
}

static gfloat
random_in (LrgRandomStream *random, gfloat low, gfloat high)
{
    return low + (high - low) * (gfloat) lrg_random_stream_next_double (random);
}

/*
 * Random shots at random entities of three shapes on two moving bones. The
 * reference walks along each shot in steps of the exact distance.
 */
static void
test_against_reference (void)
{
    g_autoptr(LrgRandomStream) random = lrg_random_stream_new (99, 1);
    guint n_rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 100 : 4000;
    guint n_hits = 0;
    guint n_misses = 0;
    guint round;

    for (round = 0; round < n_rounds; round++)
    {
        g_autoptr(LrgLagCompensator) lag = lrg_lag_compensator_new (1.0);
        LrgLagShape shapes[3][3];
        LrgLagQuery shot = { 0 };
        LrgLagHit hit;
        gdouble best = G_MAXDOUBLE;
        gdouble grazed = G_MAXDOUBLE;
        gfloat length = 0.0f;
        gboolean found;
        guint e;
        guint i;
        guint k;

        for (e = 0; e < 3; e++)
        {
            for (i = 0; i < 3; i++)
            {
                shapes[e][i] = make_shape ((LrgLagShapeKind) lrg_random_stream_bounded (random, 3),
                                           random_in (random, -1, 1), random_in (random, -1, 1),
                                           random_in (random, -1, 1), random_in (random, 0.1f, 1),
                                           random_in (random, 0.1f, 1), random_in (random, 0.1f, 1),
                                           random_in (random, 0.1f, 0.8f));
                shapes[e][i].pose = lrg_random_stream_bounded (random, 2);
                shapes[e][i].tag = e * 10 + i;
            }
            g_assert_true (lrg_lag_compensator_add_entity (lag, e, shapes[e], 3, 2, NULL));
            for (i = 0; i < 6; i++)
            {
                LrgLagPose poses[2];
                guint b;

                for (b = 0; b < 2; b++)
                {
                    for (k = 0; k < 3; k++)
                        poses[b].position[k] = random_in (random, -4, 4);
                    for (k = 0; k < 4; k++)
                        poses[b].rotation[k] = random_in (random, -1, 1);
                    poses[b].rotation[3] += 0.01f;
                }
                g_assert_true (lrg_lag_compensator_record (lag, e, 0.1 * i, poses, 2, i == 3));
            }
        }

        shot.now = 0.5;
        shot.view_time = random_in (random, 0.0f, 0.5f);
        shot.max_distance = random_in (random, 2.0f, 20.0f);
        shot.radius = lrg_random_stream_bounded (random, 2) == 0 ? 0.0f : random_in (random, 0.05f, 0.5f);
        for (k = 0; k < 3; k++)
        {
            shot.origin[k] = random_in (random, -8, 8);
            shot.direction[k] = random_in (random, -3, 3) - shot.origin[k];
            length += shot.direction[k] * shot.direction[k];
        }
        length = sqrtf (length);
        found = lrg_lag_compensator_cast (lag, &shot, &hit);

        for (e = 0; e < 3; e++)
        {
            LrgLagPose poses[2];

            g_assert_true (lrg_lag_compensator_get_poses (lag, e, shot.view_time, poses, 2));
            for (i = 0; i < 3; i++)
            {
                gdouble t = 0.0;
                guint step;

                for (step = 0; step < 4000 && t <= shot.max_distance; step++)
                {
                    gdouble point[3];
                    gdouble gap;

                    for (k = 0; k < 3; k++)
                        point[k] = shot.origin[k] + shot.direction[k] / length * t;
                    gap = shape_distance (&shapes[e][i], &poses[shapes[e][i].pose], point) - shot.radius;
                    grazed = MIN (grazed, fabs (gap));
                    if (gap <= 1e-7)
                    {
                        best = MIN (best, t);
                        break;
                    }
                    t += MAX (gap, 1e-6);
                }
            }
        }

        if (found)
        {
            g_assert_cmpfloat_with_epsilon (hit.distance, best, 0.02);
            g_assert_cmpfloat_with_epsilon (hit.normal[0] * hit.normal[0] + hit.normal[1] * hit.normal[1] +
                                            hit.normal[2] * hit.normal[2], 1.0f, 0.01f);
            n_hits++;
        }
        else
        {
            /* Only a shot that just touches may be judged differently */
            if (best <= shot.max_distance - 0.02)
                g_assert_cmpfloat (grazed, <, 1e-3);
            n_misses++;
        }
    }
    g_assert_cmpuint (n_hits, >, n_rounds / 5);
    g_assert_cmpuint (n_misses, >, n_rounds / 10);
}

/* ==========================================================================
 * Time
 * ========================================================================== */

static void
test_rewind (void)
{
    g_autoptr(LrgLagCompensator) lag = lrg_lag_compensator_new (0.25);
    LrgLagShape shape = make_shape (LRG_LAG_SHAPE_SPHERE, 0, 0, 0, 0, 0, 0, 0.5f);
    LrgLagPose pose;
    LrgLagQuery shot;
    LrgLagHit hit;
    guint i;

    /* Runs along z at 10 m/s, recorded 20 times a second */
    g_assert_true (lrg_lag_compensator_add_entity (lag, 7, &shape, 1, 1, NULL));
    for (i = 0; i <= 40; i++)
    {
        pose = pose_at_point (20, 0, 0.5f * i);
        g_assert_true (lrg_lag_compensator_record (lag, 7, 0.05 * i, &pose, 1, FALSE));
    }

    /* At 2.0 s it is at z = 20; seen 0.12 s ago, between records, at 18.8 */
    shot = make_shot (2.0, 1.88, 0, 0, 18.8f, 1, 0, 0);
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, &hit));
    g_assert_cmpfloat_with_epsilon (hit.distance, 19.5f, EPS);
    g_assert_cmpfloat_with_epsilon (hit.time, 1.88, 1e-9);
    g_assert_cmpuint (hit.entity, ==, 7);
    shot.view_time = 2.0;
    g_assert_false (lrg_lag_compensator_cast (lag, &shot, NULL));

    /* No further back than the limit, and not into the future */
    shot = make_shot (2.0, 1.0, 0, 0, 17.5f, 1, 0, 0);
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, &hit));
    g_assert_cmpfloat_with_epsilon (hit.time, 1.75, 1e-9);
    g_assert_cmpfloat_with_epsilon (hit.distance, 19.5f, EPS);
    shot = make_shot (2.0, 9.0, 0, 0, 20, 1, 0, 0);
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, &hit));
    g_assert_cmpfloat_with_epsilon (hit.time, 2.0, 1e-9);

    /* Forgotten beyond it */
    g_assert_true (lrg_lag_compensator_get_poses (lag, 7, 1.76, &pose, 1));
    g_assert_cmpfloat_with_epsilon (pose.position[2], 17.6f, EPS);
    g_assert_false (lrg_lag_compensator_get_poses (lag, 7, 1.0, &pose, 1));
    g_assert_false (lrg_lag_compensator_get_poses (lag, 8, 2.0, &pose, 1));

    /* Longer after the last record it is still where it was */
    shot = make_shot (5.0, 4.9, 0, 0, 20, 1, 0, 0);
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, NULL));

    /* Somebody new was not there before */
    pose = pose_at_point (10, 0, 20);
    g_assert_true (lrg_lag_compensator_add_entity (lag, 8, &shape, 1, 1, NULL));
    g_assert_true (lrg_lag_compensator_record (lag, 8, 5.0, &pose, 1, FALSE));
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, &hit));
    g_assert_cmpuint (hit.entity, ==, 7);
    shot.view_time = 5.0;
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, &hit));
    g_assert_cmpuint (hit.entity, ==, 8);

    lrg_lag_compensator_set_max_rewind (lag, 0.0);
    g_assert_cmpfloat (lrg_lag_compensator_get_max_rewind (lag), ==, 0.0);
    shot.view_time = 4.9;
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, &hit));
    g_assert_cmpuint (hit.entity, ==, 8);
}

static void
test_teleport_and_turn (void)
{
    g_autoptr(LrgLagCompensator) lag = lrg_lag_compensator_new (1.0);
    LrgLagShape shape = make_shape (LRG_LAG_SHAPE_SPHERE, 2, 0, 0, 0, 0, 0, 0.5f);
    LrgLagPose pose = pose_at_point (0, 0, 0);
    LrgLagQuery shot = make_shot (0.2, 0.05, 5, 5, 0, 0, -1, 0);

    /* From x = 0 to x = 10: halfway there only if it walked */
    g_assert_true (lrg_lag_compensator_add_entity (lag, 1, &shape, 1, 1, NULL));
    lrg_lag_compensator_record (lag, 1, 0.0, &pose, 1, FALSE);
    pose.position[0] = 6.0f;
    lrg_lag_compensator_record (lag, 1, 0.1, &pose, 1, FALSE);
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, NULL));
    lrg_lag_compensator_record (lag, 1, 0.1, &pose, 1, TRUE);     /* the same time again */
    g_assert_false (lrg_lag_compensator_cast (lag, &shot, NULL));
    g_assert_true (lrg_lag_compensator_get_poses (lag, 1, 0.099, &pose, 1));
    g_assert_cmpfloat (pose.position[0], ==, 0.0f);

    /* The shorter way round, whatever the quaternion's sign */
    pose = pose_at_point (0, 0, 0);
    lrg_lag_compensator_record (lag, 1, 0.3, &pose, 1, TRUE);
    pose.rotation[1] = -sqrtf (0.5f);
    pose.rotation[3] = -sqrtf (0.5f);
    lrg_lag_compensator_record (lag, 1, 0.4, &pose, 1, FALSE);
    g_assert_true (lrg_lag_compensator_get_poses (lag, 1, 0.35, &pose, 1));
    g_assert_cmpfloat_with_epsilon (fabsf (pose.rotation[1]), 0.38268f, EPS);
    g_assert_cmpfloat_with_epsilon (fabsf (pose.rotation[3]), 0.92388f, EPS);
}

static void
test_view_time (void)
{
    g_autoptr(LrgLagCompensator) lag = lrg_lag_compensator_new (0.25);

    /* 60 ms there and back, drawn 100 ms behind */
    g_assert_cmpfloat_with_epsilon (lrg_lag_compensator_resolve_view_time (lag, 10, 0.06, 0.1, -1, 0.05),
                                    9.84, 1e-9);
    /* The client knows better, within reason */
    g_assert_cmpfloat_with_epsilon (lrg_lag_compensator_resolve_view_time (lag, 10, 0.06, 0.1, 9.86, 0.05),
                                    9.86, 1e-9);
    g_assert_cmpfloat_with_epsilon (lrg_lag_compensator_resolve_view_time (lag, 10, 0.06, 0.1, 9.0, 0.05),
                                    9.79, 1e-9);
    g_assert_cmpfloat_with_epsilon (lrg_lag_compensator_resolve_view_time (lag, 10, 0.06, 0.1, 99, 0.05),
                                    9.89, 1e-9);
    g_assert_cmpfloat_with_epsilon (lrg_lag_compensator_resolve_view_time (lag, 10, 0.06, 0.1, NAN, 0.05),
                                    9.84, 1e-9);
    /* Never beyond the limits */
    g_assert_cmpfloat_with_epsilon (lrg_lag_compensator_resolve_view_time (lag, 10, 0.9, 0.1, -1, 0.05),
                                    9.75, 1e-9);
    g_assert_cmpfloat_with_epsilon (lrg_lag_compensator_resolve_view_time (lag, 10, 0.0, 0.0, 11, 5),
                                    10.0, 1e-9);
}

/* ==========================================================================
 * The rest
 * ========================================================================== */

static void
test_order_and_world (void)
{
    static const gfloat wall[] = {
        6, -5, -5,   6, 5, -5,   6, 5, 5,
        6, -5, -5,   6, 5, 5,    6, -5, 5
    };
    g_autoptr(LrgLagCompensator) lag = lrg_lag_compensator_new (0.25);
    g_autoptr(LrgCollisionMesh) mesh = lrg_collision_mesh_new ();
    LrgLagShape body[2];
    LrgLagPose pose;
    LrgLagQuery shot = make_shot (0, 0, 0, 0, 0, 1, 0, 0);
    LrgLagHit hits[8];
    guint i;

    /* Five in a row, added out of order, each a head in front of a chest */
    body[0] = make_shape (LRG_LAG_SHAPE_SPHERE, 0, 0, 0, 0, 0, 0, 0.3f);
    body[0].tag = 100;
    body[1] = make_shape (LRG_LAG_SHAPE_SPHERE, -0.2f, 0, 0, 0, 0, 0, 0.3f);
    body[1].tag = 200;
    for (i = 0; i < 5; i++)
    {
        guint at = (i * 3) % 5;

        pose = pose_at_point (2.0f + 2.0f * at, 0, 0);
        g_assert_true (lrg_lag_compensator_add_entity (lag, at, body, 2, 1, NULL));
        lrg_lag_compensator_record (lag, at, 0.0, &pose, 1, FALSE);
    }
    g_assert_cmpuint (lrg_lag_compensator_get_n_entities (lag), ==, 5);
    g_assert_cmpuint (lrg_lag_compensator_cast_all (lag, &shot, hits, 8), ==, 5);
    for (i = 0; i < 5; i++)
    {
        g_assert_cmpuint (hits[i].entity, ==, i);
        g_assert_cmpuint (hits[i].tag, ==, 200);
        g_assert_cmpuint (hits[i].shape, ==, 1);
        g_assert_cmpfloat_with_epsilon (hits[i].distance, 1.5f + 2.0f * i, EPS);
    }
    g_assert_cmpuint (lrg_lag_compensator_cast_all (lag, &shot, hits, 2), ==, 2);
    g_assert_cmpuint (hits[1].entity, ==, 1);
    g_assert_cmpuint (lrg_lag_compensator_cast_all (lag, &shot, NULL, 0), ==, 0);

    /* Not the shooter, not the dead */
    shot.has_ignore = TRUE;
    shot.ignore = 0;
    g_assert_true (lrg_lag_compensator_remove_entity (lag, 1));
    g_assert_false (lrg_lag_compensator_remove_entity (lag, 1));
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, hits));
    g_assert_cmpuint (hits[0].entity, ==, 2);

    /* A wall at x = 6 covers the third from the ray and from a thick shot */
    g_assert_true (lrg_collision_mesh_set_triangles (mesh, wall, G_N_ELEMENTS (wall), NULL, NULL));
    lrg_lag_compensator_set_world (lag, mesh);
    pose = pose_at_point (6.7f, 0, 0);
    lrg_lag_compensator_record (lag, 2, 0.0, &pose, 1, FALSE);
    g_assert_false (lrg_lag_compensator_cast (lag, &shot, NULL));
    shot.radius = 0.1f;
    g_assert_false (lrg_lag_compensator_cast (lag, &shot, NULL));
    lrg_lag_compensator_set_world (lag, NULL);
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, NULL));
}

static void
test_refusals (void)
{
    g_autoptr(LrgLagCompensator) lag = lrg_lag_compensator_new (0.25);
    g_autoptr(GEnumClass) kinds = g_type_class_ref (LRG_TYPE_LAG_SHAPE_KIND);
    LrgLagShape good = make_shape (LRG_LAG_SHAPE_SPHERE, 0, 0, 0, 0, 0, 0, 1);
    LrgLagShape bad[5];
    LrgLagPose pose = pose_at_point (5, 0, 0);
    LrgLagPose wrong;
    LrgLagQuery shot = make_shot (1, 1, 0, 0, 0, 1, 0, 0);
    LrgLagQuery broken;
    guint i;

    g_assert_nonnull (g_enum_get_value (kinds, LRG_LAG_SHAPE_BOX));
    for (i = 0; i < 5; i++)
        bad[i] = good;
    bad[0].pose = 1;
    bad[1].radius = 0.0f;
    bad[2].a[1] = NAN;
    bad[3].kind = LRG_LAG_SHAPE_BOX;               /* no size */
    bad[4].kind = LRG_LAG_SHAPE_CAPSULE;
    bad[4].b[0] = INFINITY;
    for (i = 0; i < 5; i++)
    {
        g_autoptr(GError) error = NULL;

        g_assert_false (lrg_lag_compensator_add_entity (lag, 1, &bad[i], 1, 1, &error));
        g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    }

    g_assert_false (lrg_lag_compensator_record (lag, 1, 1.0, &pose, 1, FALSE));
    g_assert_true (lrg_lag_compensator_add_entity (lag, 1, &good, 1, 1, NULL));
    g_assert_false (lrg_lag_compensator_cast (lag, &shot, NULL));     /* nowhere yet */
    g_assert_true (lrg_lag_compensator_record (lag, 1, 1.0, &pose, 1, FALSE));
    g_assert_false (lrg_lag_compensator_record (lag, 1, 0.9, &pose, 1, FALSE));
    g_assert_false (lrg_lag_compensator_record (lag, 1, NAN, &pose, 1, FALSE));
    g_assert_false (lrg_lag_compensator_record (lag, 1, 1.1, &pose, 2, FALSE));
    wrong = pose;
    wrong.position[2] = NAN;
    g_assert_false (lrg_lag_compensator_record (lag, 1, 1.1, &wrong, 1, FALSE));
    wrong = pose;
    memset (wrong.rotation, 0, sizeof (wrong.rotation));
    g_assert_false (lrg_lag_compensator_record (lag, 1, 1.1, &wrong, 1, FALSE));

    /* Nothing a client can put in a shot does harm */
    g_assert_true (lrg_lag_compensator_cast (lag, &shot, NULL));
    for (i = 0; i < 9; i++)
    {
        broken = shot;
        switch (i)
        {
        case 0: broken.origin[0] = NAN; break;
        case 1: broken.direction[1] = INFINITY; break;
        case 2: memset (broken.direction, 0, sizeof (broken.direction)); break;
        case 3: broken.max_distance = -1.0f; break;
        case 4: broken.max_distance = NAN; break;
        case 5: broken.radius = -1.0f; break;
        case 6: broken.radius = INFINITY; break;
        case 7: broken.view_time = NAN; break;
        default: broken.now = INFINITY; break;
        }
        g_assert_false (lrg_lag_compensator_cast (lag, &broken, NULL));
    }
}

/*
 * What it is for: a target strafes at 7 m/s, the shooter has 120 ms of round
 * trip and sees it 50 ms late on top, and aims exactly at what is on the
 * screen. Compensated every shot hits, uncompensated none does.
 */
static void
test_duel (void)
{
    g_autoptr(LrgLagCompensator) lag = lrg_lag_compensator_new (0.25);
    LrgLagShape shape = make_shape (LRG_LAG_SHAPE_CAPSULE, 0, 0.4f, 0, 0, 1.4f, 0, 0.4f);
    guint compensated = 0;
    guint plain = 0;
    guint shots = 0;
    guint tick;

    g_assert_true (lrg_lag_compensator_add_entity (lag, 2, &shape, 1, 1, NULL));
    for (tick = 0; tick < 600; tick++)
    {
        gdouble now = tick / 60.0;
        gdouble seen = now - 0.12 - 0.05;
        LrgLagPose pose = pose_at_point (15, 0, (gfloat) (7.0 * now));
        LrgLagQuery shot;

        lrg_lag_compensator_record (lag, 2, now, &pose, 1, FALSE);
        if (tick < 20 || tick % 10 != 0)
            continue;
        /* The shooter keeps level with what it sees */
        shot = make_shot (now, 0, 0, 1, (gfloat) (7.0 * seen), 1, 0, 0);
        shot.max_distance = 200.0f;
        shot.view_time = lrg_lag_compensator_resolve_view_time (lag, now, 0.12, 0.05, seen + 0.004, 0.03);
        shots++;
        compensated += lrg_lag_compensator_cast (lag, &shot, NULL);
        shot.view_time = now;
        plain += lrg_lag_compensator_cast (lag, &shot, NULL);
    }
    g_assert_cmpuint (compensated, ==, shots);
    g_assert_cmpuint (plain, ==, 0);
}

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, NULL);

    g_test_add_func ("/lag-compensator/shapes", test_shapes);
    g_test_add_func ("/lag-compensator/reference", test_against_reference);
    g_test_add_func ("/lag-compensator/rewind", test_rewind);
    g_test_add_func ("/lag-compensator/teleport-and-turn", test_teleport_and_turn);
    g_test_add_func ("/lag-compensator/view-time", test_view_time);
    g_test_add_func ("/lag-compensator/order-and-world", test_order_and_world);
    g_test_add_func ("/lag-compensator/refusals", test_refusals);
    g_test_add_func ("/lag-compensator/duel", test_duel);

    return g_test_run ();
}
