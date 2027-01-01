/* lrg-lag-compensator.c - Hits judged by what the shooter saw
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * Every entity has a ring of records: a time, its poses and the box round
 * all its shapes. A shot interpolates each entity between the two records
 * round the view time, after the boxes of those two have ruled out most of
 * them, and is then tested against the shapes one by one. Only square roots
 * are used, so every server judges alike.
 */

#include "config.h"

#include "lrg-lag-compensator.h"

#include <gio/gio.h>
#include <math.h>
#include <string.h>

#define TRACE_STEPS    (128)
#define TRACE_EPSILON  (1e-4f)
#define PIECE          (0.004)   /* s: somebody who runs goes 3 cm in it */

typedef struct
{
    gdouble  time;
    gboolean teleported;     /* did not come here from the record before */
    gfloat   min[3];
    gfloat   max[3];
} Record;

typedef struct
{
    guint64      id;
    LrgLagShape *shapes;
    guint        n_shapes;
    guint        n_poses;
    gfloat      *reach;      /* per pose: how far its shapes go from it, < 0: none */

    /* Ring, oldest at `first` */
    Record      *records;
    LrgLagPose  *poses;      /* n_poses per record */
    guint        capacity;
    guint        first;
    guint        n_records;
} Entity;

struct _LrgLagCompensator
{
    GObject           parent_instance;

    gdouble           max_rewind;
    LrgCollisionMesh *world;
    GHashTable       *by_id;      /* guint64* -> Entity (borrowed) */
    GPtrArray        *entities;   /* Entity, owned */
};

G_DEFINE_FINAL_TYPE (LrgLagCompensator, lrg_lag_compensator, G_TYPE_OBJECT)

GType
lrg_lag_flight_get_type (void)
{
    static gsize type_id = 0;

    if (g_once_init_enter (&type_id))
    {
        static const GEnumValue values[] = {
            { LRG_LAG_FLIGHT_FLIES, "LRG_LAG_FLIGHT_FLIES", "flies" },
            { LRG_LAG_FLIGHT_HIT, "LRG_LAG_FLIGHT_HIT", "hit" },
            { LRG_LAG_FLIGHT_STOPPED, "LRG_LAG_FLIGHT_STOPPED", "stopped" },
            { 0, NULL, NULL }
        };
        GType type = g_enum_register_static ("LrgLagFlight", values);

        g_once_init_leave (&type_id, type);
    }
    return type_id;
}

GType
lrg_lag_shape_kind_get_type (void)
{
    static gsize type_id = 0;

    if (g_once_init_enter (&type_id))
    {
        static const GEnumValue values[] = {
            { LRG_LAG_SHAPE_SPHERE, "LRG_LAG_SHAPE_SPHERE", "sphere" },
            { LRG_LAG_SHAPE_CAPSULE, "LRG_LAG_SHAPE_CAPSULE", "capsule" },
            { LRG_LAG_SHAPE_BOX, "LRG_LAG_SHAPE_BOX", "box" },
            { 0, NULL, NULL }
        };
        GType type;

        type = g_enum_register_static (g_intern_static_string ("LrgLagShapeKind"), values);
        g_once_init_leave (&type_id, type);
    }
    return type_id;
}

static void
entity_free (Entity *entity)
{
    g_free (entity->shapes);
    g_free (entity->reach);
    g_free (entity->records);
    g_free (entity->poses);
    g_free (entity);
}

static void
lrg_lag_compensator_finalize (GObject *object)
{
    LrgLagCompensator *self = LRG_LAG_COMPENSATOR (object);

    g_clear_pointer (&self->by_id, g_hash_table_unref);
    g_clear_pointer (&self->entities, g_ptr_array_unref);
    g_clear_object (&self->world);

    G_OBJECT_CLASS (lrg_lag_compensator_parent_class)->finalize (object);
}

static void
lrg_lag_compensator_class_init (LrgLagCompensatorClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = lrg_lag_compensator_finalize;
}

static void
lrg_lag_compensator_init (LrgLagCompensator *self)
{
    self->max_rewind = 0.25;
    self->by_id = g_hash_table_new (g_int64_hash, g_int64_equal);
    self->entities = g_ptr_array_new_with_free_func ((GDestroyNotify) entity_free);
}

LrgLagCompensator *
lrg_lag_compensator_new (gdouble max_rewind)
{
    LrgLagCompensator *self;

    g_return_val_if_fail (max_rewind >= 0.0 && max_rewind <= LRG_LAG_COMPENSATOR_MAX_REWIND, NULL);

    self = g_object_new (LRG_TYPE_LAG_COMPENSATOR, NULL);
    self->max_rewind = max_rewind;
    return self;
}

void
lrg_lag_compensator_set_max_rewind (LrgLagCompensator *self,
                                    gdouble            max_rewind)
{
    g_return_if_fail (LRG_IS_LAG_COMPENSATOR (self));
    g_return_if_fail (max_rewind >= 0.0 && max_rewind <= LRG_LAG_COMPENSATOR_MAX_REWIND);

    self->max_rewind = max_rewind;
}

gdouble
lrg_lag_compensator_get_max_rewind (LrgLagCompensator *self)
{
    g_return_val_if_fail (LRG_IS_LAG_COMPENSATOR (self), 0.0);

    return self->max_rewind;
}

void
lrg_lag_compensator_set_world (LrgLagCompensator *self,
                               LrgCollisionMesh  *world)
{
    g_return_if_fail (LRG_IS_LAG_COMPENSATOR (self));
    g_return_if_fail (world == NULL || LRG_IS_COLLISION_MESH (world));

    g_set_object (&self->world, world);
}

/* ==========================================================================
 * Vectors
 * ========================================================================== */

static gfloat
dot (const gfloat *a,
     const gfloat *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static gboolean
all_finite (const gfloat *values,
            guint         n_values)
{
    guint i;

    for (i = 0; i < n_values; i++)
    {
        if (!isfinite (values[i]))
            return FALSE;
    }
    return TRUE;
}

/* out = v turned by the quaternion q, or by its inverse */
static void
rotate (const gfloat *q,
        const gfloat *v,
        gboolean      inverse,
        gfloat       *out)
{
    gfloat x = inverse ? -q[0] : q[0];
    gfloat y = inverse ? -q[1] : q[1];
    gfloat z = inverse ? -q[2] : q[2];
    gfloat t[3];

    t[0] = 2.0f * (y * v[2] - z * v[1]);
    t[1] = 2.0f * (z * v[0] - x * v[2]);
    t[2] = 2.0f * (x * v[1] - y * v[0]);
    out[0] = v[0] + q[3] * t[0] + (y * t[2] - z * t[1]);
    out[1] = v[1] + q[3] * t[1] + (z * t[0] - x * t[2]);
    out[2] = v[2] + q[3] * t[2] + (x * t[1] - y * t[0]);
}

static gboolean
normalize_rotation (gfloat *q)
{
    gfloat length = sqrtf (dot (q, q) + q[3] * q[3]);
    guint i;

    if (!(length > 1e-6f))
        return FALSE;
    for (i = 0; i < 4; i++)
        q[i] /= length;
    return TRUE;
}

/* ==========================================================================
 * Entities and records
 * ========================================================================== */

static Entity *
find_entity (LrgLagCompensator *self,
             guint64            id)
{
    return g_hash_table_lookup (self->by_id, &id);
}

/* The slot in the ring of the record that is @index after the oldest */
static guint
slot_of (const Entity *entity,
         guint         index)
{
    return (entity->first + index) % entity->capacity;
}

gboolean
lrg_lag_compensator_remove_entity (LrgLagCompensator *self,
                                   guint64            entity)
{
    Entity *found;

    g_return_val_if_fail (LRG_IS_LAG_COMPENSATOR (self), FALSE);

    found = find_entity (self, entity);
    if (found == NULL)
        return FALSE;
    g_hash_table_remove (self->by_id, &entity);
    g_ptr_array_remove (self->entities, found);
    return TRUE;
}

guint
lrg_lag_compensator_get_n_entities (LrgLagCompensator *self)
{
    g_return_val_if_fail (LRG_IS_LAG_COMPENSATOR (self), 0);

    return self->entities->len;
}

gboolean
lrg_lag_compensator_add_entity (LrgLagCompensator  *self,
                                guint64             entity,
                                const LrgLagShape  *shapes,
                                guint               n_shapes,
                                guint               n_poses,
                                GError            **error)
{
    Entity *added;
    guint i;
    guint k;

    g_return_val_if_fail (LRG_IS_LAG_COMPENSATOR (self), FALSE);
    g_return_val_if_fail (shapes != NULL && n_shapes > 0 && n_poses > 0, FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    /* 1. Every shape must make sense */
    for (i = 0; i < n_shapes; i++)
    {
        const LrgLagShape *shape = &shapes[i];
        gboolean box = shape->kind == LRG_LAG_SHAPE_BOX;
        gboolean valid = shape->pose < n_poses && all_finite (shape->a, 3);

        if (shape->kind == LRG_LAG_SHAPE_CAPSULE || box)
            valid = valid && all_finite (shape->b, 3);
        if (box)
            valid = valid && shape->b[0] > 0.0f && shape->b[1] > 0.0f && shape->b[2] > 0.0f;
        else
            valid = valid && isfinite (shape->radius) && shape->radius > 0.0f;
        if (!valid || (guint) shape->kind > LRG_LAG_SHAPE_BOX)
        {
            g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                         "Shape %u has no size, or belongs to pose %u of %u",
                         i, shape->pose, n_poses);
            return FALSE;
        }
    }

    /* 2. The entity, and how far its shapes reach from each pose */
    lrg_lag_compensator_remove_entity (self, entity);
    added = g_new0 (Entity, 1);
    added->id = entity;
    added->shapes = g_memdup2 (shapes, sizeof (*shapes) * n_shapes);
    added->n_shapes = n_shapes;
    added->n_poses = n_poses;
    added->reach = g_new (gfloat, n_poses);
    for (i = 0; i < n_poses; i++)
        added->reach[i] = -1.0f;
    for (i = 0; i < n_shapes; i++)
    {
        const LrgLagShape *shape = &shapes[i];
        gfloat far_a = sqrtf (dot (shape->a, shape->a));
        gfloat far_b = sqrtf (dot (shape->b, shape->b));
        gfloat reach = far_a + shape->radius;

        if (shape->kind == LRG_LAG_SHAPE_CAPSULE)
            reach = MAX (far_a, far_b) + shape->radius;
        else if (shape->kind == LRG_LAG_SHAPE_BOX)
            reach = far_a + far_b;
        k = shape->pose;
        added->reach[k] = MAX (added->reach[k], reach);
    }
    g_ptr_array_add (self->entities, added);
    g_hash_table_insert (self->by_id, &added->id, added);
    return TRUE;
}

/* Doubles the ring, oldest record first */
static void
grow_ring (Entity *entity)
{
    guint capacity = MAX (entity->capacity * 2, 16);
    Record *records = g_new (Record, capacity);
    LrgLagPose *poses = g_new (LrgLagPose, (gsize) capacity * entity->n_poses);
    guint i;

    for (i = 0; i < entity->n_records; i++)
    {
        guint slot = slot_of (entity, i);

        records[i] = entity->records[slot];
        memcpy (poses + (gsize) i * entity->n_poses,
                entity->poses + (gsize) slot * entity->n_poses,
                sizeof (LrgLagPose) * entity->n_poses);
    }
    g_free (entity->records);
    g_free (entity->poses);
    entity->records = records;
    entity->poses = poses;
    entity->capacity = capacity;
    entity->first = 0;
}

gboolean
lrg_lag_compensator_record (LrgLagCompensator *self,
                            guint64            entity,
                            gdouble            time,
                            const LrgLagPose  *poses,
                            guint              n_poses,
                            gboolean           teleported)
{
    Entity *found;
    Record *record;
    LrgLagPose *stored;
    guint slot;
    guint i;
    guint k;

    g_return_val_if_fail (LRG_IS_LAG_COMPENSATOR (self), FALSE);
    g_return_val_if_fail (poses != NULL, FALSE);

    /* 1. Nothing is stored unless everything is right */
    found = find_entity (self, entity);
    if (found == NULL || n_poses != found->n_poses || !isfinite (time))
        return FALSE;
    for (i = 0; i < n_poses; i++)
    {
        LrgLagPose pose = poses[i];

        if (!all_finite (pose.position, 3) || !all_finite (pose.rotation, 4) ||
            !normalize_rotation (pose.rotation))
            return FALSE;
    }

    /* 2. A new record, or the last one again */
    if (found->n_records > 0)
    {
        slot = slot_of (found, found->n_records - 1);
        if (time < found->records[slot].time)
            return FALSE;
        if (time == found->records[slot].time)
        {
            teleported = teleported || found->records[slot].teleported;
            found->n_records--;
        }
    }
    /* Keep one record at or before the oldest time a shot may ask for */
    while (found->n_records >= 2 &&
           found->records[slot_of (found, 1)].time <= time - self->max_rewind)
    {
        found->first = slot_of (found, 1);
        found->n_records--;
    }
    if (found->n_records == found->capacity)
        grow_ring (found);
    slot = slot_of (found, found->n_records++);

    /* 3. Its poses and the box round its shapes */
    record = &found->records[slot];
    stored = found->poses + (gsize) slot * n_poses;
    record->time = time;
    record->teleported = teleported;
    for (k = 0; k < 3; k++)
    {
        record->min[k] = G_MAXFLOAT;
        record->max[k] = -G_MAXFLOAT;
    }
    for (i = 0; i < n_poses; i++)
    {
        stored[i] = poses[i];
        normalize_rotation (stored[i].rotation);
        if (found->reach[i] < 0.0f)
            continue;
        for (k = 0; k < 3; k++)
        {
            record->min[k] = MIN (record->min[k], poses[i].position[k] - found->reach[i]);
            record->max[k] = MAX (record->max[k], poses[i].position[k] + found->reach[i]);
        }
    }
    return TRUE;
}

/* An entity at one moment: two records and the way between them */
typedef struct
{
    guint  before;           /* slots */
    guint  after;
    gfloat blend;            /* 0: before, 1: after */
} Moment;

static gboolean
find_moment (const Entity *entity,
             gdouble       time,
             Moment       *moment)
{
    const Record *before;
    const Record *after;
    guint low = 0;
    guint high = entity->n_records;

    if (entity->n_records == 0 || time < entity->records[entity->first].time)
        return FALSE;

    /* The last record that is not later than @time */
    while (high - low > 1)
    {
        guint middle = low + (high - low) / 2;

        if (entity->records[slot_of (entity, middle)].time <= time)
            low = middle;
        else
            high = middle;
    }
    moment->before = slot_of (entity, low);
    moment->after = moment->before;
    moment->blend = 0.0f;
    if (low + 1 < entity->n_records)
    {
        before = &entity->records[moment->before];
        after = &entity->records[slot_of (entity, low + 1)];
        if (!after->teleported)
        {
            moment->after = slot_of (entity, low + 1);
            moment->blend = (gfloat) ((time - before->time) / (after->time - before->time));
        }
    }
    return TRUE;
}

static void
pose_at (const Entity *entity,
         const Moment *moment,
         guint         index,
         LrgLagPose   *pose)
{
    const LrgLagPose *a = &entity->poses[(gsize) moment->before * entity->n_poses + index];
    const LrgLagPose *b = &entity->poses[(gsize) moment->after * entity->n_poses + index];
    gfloat t = moment->blend;
    gfloat sign;
    guint k;

    *pose = *a;
    if (t <= 0.0f)
        return;
    for (k = 0; k < 3; k++)
        pose->position[k] = a->position[k] + (b->position[k] - a->position[k]) * t;
    sign = dot (a->rotation, b->rotation) + a->rotation[3] * b->rotation[3] < 0.0f ? -1.0f : 1.0f;
    for (k = 0; k < 4; k++)
        pose->rotation[k] = a->rotation[k] * (1.0f - t) + sign * b->rotation[k] * t;
    if (!normalize_rotation (pose->rotation))
        memcpy (pose->rotation, a->rotation, sizeof (pose->rotation));
}

gboolean
lrg_lag_compensator_get_poses (LrgLagCompensator *self,
                               guint64            entity,
                               gdouble            time,
                               LrgLagPose        *poses,
                               guint              n_poses)
{
    const Entity *found;
    Moment moment;
    guint i;

    g_return_val_if_fail (LRG_IS_LAG_COMPENSATOR (self), FALSE);
    g_return_val_if_fail (poses != NULL || n_poses == 0, FALSE);

    found = find_entity (self, entity);
    if (found == NULL || !find_moment (found, time, &moment))
        return FALSE;
    for (i = 0; i < MIN (n_poses, found->n_poses); i++)
        pose_at (found, &moment, i, &poses[i]);
    return TRUE;
}

/* ==========================================================================
 * Shapes against a shot: a ray from @o along the unit vector @d. Each
 * returns the distance to the first contact, or a negative number, and the
 * normal there; a shot that starts inside has distance 0.
 * ========================================================================== */

static gfloat
hit_sphere (const gfloat *o,
            const gfloat *d,
            const gfloat *center,
            gfloat        radius,
            gfloat       *normal)
{
    gfloat m[3];
    gfloat b;
    gfloat c;
    gfloat root;
    gfloat t;
    guint k;

    for (k = 0; k < 3; k++)
        m[k] = o[k] - center[k];
    b = dot (m, d);
    c = dot (m, m) - radius * radius;
    if (c <= 0.0f)
        return 0.0f;
    root = b * b - c;
    if (b > 0.0f || root < 0.0f)
        return -1.0f;
    t = MAX (-b - sqrtf (root), 0.0f);
    for (k = 0; k < 3; k++)
        normal[k] = (m[k] + d[k] * t) / radius;
    return t;
}

static gfloat
hit_capsule (const gfloat *o,
             const gfloat *d,
             const gfloat *a,
             const gfloat *b,
             gfloat        radius,
             gfloat       *normal)
{
    gfloat axis[3];
    gfloat m[3];
    gfloat closest[3];
    gfloat length2;
    gfloat md;
    gfloat nd;
    gfloat mn;
    gfloat s;
    gfloat qa;
    gfloat qb;
    gfloat qc;
    gfloat root;
    gfloat t;
    gfloat t_a;
    gfloat t_b;
    gfloat normal_b[3] = { 0.0f, 0.0f, 0.0f };
    guint k;

    for (k = 0; k < 3; k++)
    {
        axis[k] = b[k] - a[k];
        m[k] = o[k] - a[k];
    }
    length2 = dot (axis, axis);
    if (length2 < 1e-12f)
        return hit_sphere (o, d, a, radius, normal);

    /* 1. Starting inside */
    mn = dot (m, axis);
    s = CLAMP (mn / length2, 0.0f, 1.0f);
    for (k = 0; k < 3; k++)
        closest[k] = m[k] - axis[k] * s;
    if (dot (closest, closest) <= radius * radius)
        return 0.0f;

    /* 2. The side: the infinite cylinder, between the ends */
    nd = dot (axis, d);
    md = dot (m, d);
    qa = length2 - nd * nd;
    qb = length2 * md - nd * mn;
    qc = length2 * (dot (m, m) - radius * radius) - mn * mn;
    root = qb * qb - qa * qc;
    if (qa > 1e-6f * length2 && qc > 0.0f && root >= 0.0f)
    {
        t = (-qb - sqrtf (root)) / qa;
        s = (mn + t * nd) / length2;
        if (t >= 0.0f && s >= 0.0f && s <= 1.0f)
        {
            for (k = 0; k < 3; k++)
                normal[k] = (m[k] + d[k] * t - axis[k] * s) / radius;
            return t;
        }
    }

    /* 3. The round ends */
    t_a = hit_sphere (o, d, a, radius, normal);
    t_b = hit_sphere (o, d, b, radius, normal_b);
    if (t_b >= 0.0f && (t_a < 0.0f || t_b < t_a))
    {
        memcpy (normal, normal_b, sizeof (normal_b));
        return t_b;
    }
    return t_a;
}

/* A box at the origin, along the axes */
static gfloat
hit_box (const gfloat *o,
         const gfloat *d,
         const gfloat *half,
         gfloat       *normal)
{
    gfloat enter = 0.0f;
    gfloat leave = G_MAXFLOAT;
    gint side = -1;
    guint k;

    for (k = 0; k < 3; k++)
    {
        gfloat near_t;
        gfloat far_t;

        if (fabsf (d[k]) < 1e-9f)
        {
            if (fabsf (o[k]) > half[k])
                return -1.0f;
            continue;
        }
        near_t = (-half[k] - o[k]) / d[k];
        far_t = (half[k] - o[k]) / d[k];
        if (near_t > far_t)
        {
            gfloat swap = near_t;

            near_t = far_t;
            far_t = swap;
        }
        if (near_t > enter)
        {
            enter = near_t;
            side = (gint) k;
        }
        leave = MIN (leave, far_t);
        if (enter > leave)
            return -1.0f;
    }
    if (side >= 0)
    {
        normal[0] = normal[1] = normal[2] = 0.0f;
        normal[side] = d[side] > 0.0f ? -1.0f : 1.0f;
    }
    return enter;
}

/*
 * hit_round_box:
 *
 * A thick shot against a box: a ray against the box grown by @radius with
 * round edges. The distance to that is exact, so stepping by it never goes
 * through.
 */
static gfloat
hit_round_box (const gfloat *o,
               const gfloat *d,
               const gfloat *half,
               gfloat        radius,
               gfloat        max_distance,
               gfloat       *normal)
{
    gfloat t = 0.0f;
    guint step;
    guint k;

    for (step = 0; step < TRACE_STEPS && t <= max_distance; step++)
    {
        gfloat out[3];
        gfloat outside;
        gfloat gap;

        for (k = 0; k < 3; k++)
        {
            gfloat p = o[k] + d[k] * t;

            out[k] = p - CLAMP (p, -half[k], half[k]);
        }
        outside = sqrtf (dot (out, out));
        gap = outside - radius;
        if (gap <= TRACE_EPSILON)
        {
            if (step == 0)
                return 0.0f;
            for (k = 0; k < 3; k++)
                normal[k] = out[k] / outside;
            return t;
        }
        t += gap;
    }
    return -1.0f;
}

/* One shape in the world; @reach limits how far the shot goes */
static gfloat
hit_shape (const LrgLagShape *shape,
           const LrgLagPose  *pose,
           const LrgLagQuery *query,
           const gfloat      *d,
           gfloat             reach,
           gfloat            *normal)
{
    gfloat a[3];
    gfloat b[3];
    gfloat local_o[3];
    gfloat local_d[3];
    gfloat t;
    guint k;

    /* As if it started inside, unless told otherwise */
    for (k = 0; k < 3; k++)
        normal[k] = -d[k];

    rotate (pose->rotation, shape->a, FALSE, a);
    for (k = 0; k < 3; k++)
        a[k] += pose->position[k];

    switch (shape->kind)
    {
    case LRG_LAG_SHAPE_SPHERE:
        return hit_sphere (query->origin, d, a, shape->radius + query->radius, normal);
    case LRG_LAG_SHAPE_CAPSULE:
        rotate (pose->rotation, shape->b, FALSE, b);
        for (k = 0; k < 3; k++)
            b[k] += pose->position[k];
        return hit_capsule (query->origin, d, a, b, shape->radius + query->radius, normal);
    case LRG_LAG_SHAPE_BOX:
    default:
        break;
    }

    /* A box is met in its own space */
    for (k = 0; k < 3; k++)
        b[k] = query->origin[k] - a[k];
    rotate (pose->rotation, b, TRUE, local_o);
    rotate (pose->rotation, d, TRUE, local_d);
    rotate (pose->rotation, normal, TRUE, a);
    if (query->radius > 0.0f)
        t = hit_round_box (local_o, local_d, shape->b, query->radius, reach, a);
    else
        t = hit_box (local_o, local_d, shape->b, a);
    rotate (pose->rotation, a, FALSE, normal);
    return t;
}

/* ==========================================================================
 * Shots
 * ========================================================================== */

gdouble
lrg_lag_compensator_resolve_view_time (LrgLagCompensator *self,
                                       gdouble            now,
                                       gdouble            round_trip,
                                       gdouble            interpolation,
                                       gdouble            claimed,
                                       gdouble            tolerance)
{
    gdouble view_time;

    g_return_val_if_fail (LRG_IS_LAG_COMPENSATOR (self), now);

    view_time = now - MAX (round_trip, 0.0) - MAX (interpolation, 0.0);
    tolerance = MAX (tolerance, 0.0);
    if (isfinite (claimed) && claimed >= 0.0)
        view_time = CLAMP (claimed, view_time - tolerance, view_time + tolerance);
    return CLAMP (view_time, now - self->max_rewind, now);
}

/* Whether the shot passes the boxes of the two records of @moment */
static gboolean
may_hit (const Entity      *entity,
         const Moment      *moment,
         const LrgLagQuery *query,
         const gfloat      *d,
         gfloat             reach)
{
    const Record *a = &entity->records[moment->before];
    const Record *b = &entity->records[moment->after];
    gfloat enter = 0.0f;
    gfloat leave = reach;
    guint k;

    for (k = 0; k < 3; k++)
    {
        gfloat low = MIN (a->min[k], b->min[k]) - query->radius - TRACE_EPSILON;
        gfloat high = MAX (a->max[k], b->max[k]) + query->radius + TRACE_EPSILON;
        gfloat near_t;
        gfloat far_t;

        if (fabsf (d[k]) < 1e-9f)
        {
            if (query->origin[k] < low || query->origin[k] > high)
                return FALSE;
            continue;
        }
        near_t = ((d[k] > 0.0f ? low : high) - query->origin[k]) / d[k];
        far_t = ((d[k] > 0.0f ? high : low) - query->origin[k]) / d[k];
        enter = MAX (enter, near_t);
        leave = MIN (leave, far_t);
        if (enter > leave)
            return FALSE;
    }
    return TRUE;
}

guint
lrg_lag_compensator_cast_all (LrgLagCompensator *self,
                              const LrgLagQuery *query,
                              LrgLagHit         *hits,
                              guint              max_hits)
{
    gfloat d[3];
    gfloat length;
    gfloat reach;
    gdouble time;
    guint n_hits = 0;
    guint i;
    guint k;
    guint s;

    g_return_val_if_fail (LRG_IS_LAG_COMPENSATOR (self), 0);
    g_return_val_if_fail (query != NULL, 0);
    g_return_val_if_fail (hits != NULL || max_hits == 0, 0);

    /* 1. The shot often comes from a client: anything impossible misses */
    if (max_hits == 0 || !all_finite (query->origin, 3) || !all_finite (query->direction, 3) ||
        !isfinite (query->max_distance) || query->max_distance < 0.0f ||
        !isfinite (query->radius) || query->radius < 0.0f ||
        !isfinite (query->now) || !isfinite (query->view_time))
        return 0;
    length = sqrtf (dot (query->direction, query->direction));
    if (!(length > 1e-6f) || !isfinite (length))
        return 0;
    for (k = 0; k < 3; k++)
        d[k] = query->direction[k] / length;
    time = CLAMP (query->view_time, query->now - self->max_rewind, query->now);

    /* 2. The level stops it */
    reach = query->max_distance;
    if (self->world != NULL && reach > 0.0f)
    {
        LrgCollisionHit wall;
        gboolean blocked;

        if (query->radius > 0.0f)
        {
            gfloat motion[3];

            for (k = 0; k < 3; k++)
                motion[k] = d[k] * reach;
            blocked = lrg_collision_mesh_sweep_sphere (self->world, query->origin,
                                                       query->radius, motion, &wall);
        }
        else
            blocked = lrg_collision_mesh_raycast (self->world, query->origin, d, reach, &wall);
        if (blocked)
            reach = MIN (reach, wall.distance);
    }

    /* 3. Everybody at that time */
    for (i = 0; i < self->entities->len; i++)
    {
        const Entity *entity = g_ptr_array_index (self->entities, i);
        LrgLagHit best = { 0 };
        gboolean found = FALSE;
        Moment moment;
        guint at;

        if ((query->has_ignore && entity->id == query->ignore) ||
            !find_moment (entity, time, &moment) ||
            !may_hit (entity, &moment, query, d, reach))
            continue;

        for (s = 0; s < entity->n_shapes; s++)
        {
            LrgLagPose pose;
            gfloat normal[3];
            gfloat t;

            pose_at (entity, &moment, entity->shapes[s].pose, &pose);
            t = hit_shape (&entity->shapes[s], &pose, query, d, reach, normal);
            if (t < 0.0f || t > reach || (found && t >= best.distance))
                continue;
            found = TRUE;
            best.entity = entity->id;
            best.tag = entity->shapes[s].tag;
            best.shape = s;
            best.distance = t;
            best.time = time;
            for (k = 0; k < 3; k++)
            {
                best.normal[k] = normal[k];
                best.position[k] = query->origin[k] + d[k] * t;
                if (t > 0.0f)
                    best.position[k] -= normal[k] * query->radius;
            }
        }
        if (!found)
            continue;

        /* 4. Kept in order: nearest first, then by number */
        for (at = n_hits; at > 0; at--)
        {
            const LrgLagHit *other = &hits[at - 1];

            if (other->distance < best.distance ||
                (other->distance == best.distance && other->entity < best.entity))
                break;
            if (at < max_hits)
                hits[at] = *other;
        }
        if (at < max_hits)
        {
            hits[at] = best;
            n_hits = MIN (n_hits + 1, max_hits);
        }
    }
    return n_hits;
}

gboolean
lrg_lag_compensator_cast (LrgLagCompensator *self,
                          const LrgLagQuery *query,
                          LrgLagHit         *hit)
{
    LrgLagHit nearest;

    if (lrg_lag_compensator_cast_all (self, query, &nearest, 1) == 0)
        return FALSE;
    if (hit != NULL)
        *hit = nearest;
    return TRUE;
}

LrgLagFlight
lrg_lag_compensator_fly (LrgLagCompensator       *self,
                         LrgTrajectory           *bullet,
                         const LrgTrajectoryBody *body,
                         const LrgTrajectoryAir  *air,
                         const LrgLagQuery       *query,
                         gdouble                  seconds,
                         LrgLagHit               *hit)
{
    LrgTrajectoryAir still;
    gdouble left;

    g_return_val_if_fail (LRG_IS_LAG_COMPENSATOR (self), LRG_LAG_FLIGHT_STOPPED);
    g_return_val_if_fail (bullet != NULL && body != NULL && query != NULL, LRG_LAG_FLIGHT_STOPPED);

    if (!isfinite (query->now) || !isfinite (query->view_time) || !(seconds >= 0.0) || seconds > 10.0)
        return LRG_LAG_FLIGHT_STOPPED;
    if (air == NULL)
    {
        lrg_trajectory_air_init (&still);
        air = &still;
    }

    for (left = seconds; left > 1e-9;)
    {
        const gdouble dt = MIN (left, PIECE);
        const LrgTrajectory before = *bullet;
        LrgLagQuery piece = *query;
        LrgLagHit met;
        LrgLagFlight becomes = LRG_LAG_FLIGHT_FLIES;
        gdouble length = 0.0;
        guint k;

        (void) lrg_trajectory_step (bullet, body, air, dt);
        for (k = 0; k < 3; k++)
        {
            const gdouble way = bullet->position[k] - before.position[k];

            piece.origin[k] = (gfloat) before.position[k];
            piece.direction[k] = (gfloat) way;
            length += way * way;
        }
        length = sqrt (length);
        if (!isfinite (length) || !(length < 1e6))
            return LRG_LAG_FLIGHT_STOPPED;
        left -= dt;
        /* it hangs in the air for a moment, straight up or at the end */
        if (length < 1e-6)
            continue;

        /* 1. The others as they were seen in the middle of this piece */
        piece.max_distance = (gfloat) length;
        piece.now = query->now - left - 0.5 * dt;
        piece.view_time = query->view_time - left - 0.5 * dt;
        memset (&met, 0, sizeof met);
        if (lrg_lag_compensator_cast (self, &piece, &met))
            becomes = LRG_LAG_FLIGHT_HIT;
        /* 2. The level: that it was in front of them is in the cast already */
        else if (self->world != NULL)
        {
            LrgCollisionHit wall;
            gfloat d[3];

            for (k = 0; k < 3; k++)
                d[k] = (gfloat) ((bullet->position[k] - before.position[k]) / length);
            if (lrg_collision_mesh_raycast (self->world, piece.origin, d, piece.max_distance, &wall))
            {
                becomes = LRG_LAG_FLIGHT_STOPPED;
                met.distance = wall.distance;
                met.time = piece.now;
                for (k = 0; k < 3; k++)
                {
                    met.normal[k] = wall.normal[k];
                    met.position[k] = piece.origin[k] + d[k] * wall.distance;
                }
            }
        }
        if (becomes == LRG_LAG_FLIGHT_FLIES)
            continue;

        /* 3. It stays where it met that */
        {
            const gdouble share = CLAMP ((gdouble) met.distance / length, 0.0, 1.0);

            for (k = 0; k < 3; k++)
                bullet->position[k] = before.position[k] + share * (bullet->position[k] - before.position[k]);
            bullet->time = before.time + share * dt;
        }
        if (hit != NULL)
            *hit = met;
        return becomes;
    }
    return LRG_LAG_FLIGHT_FLIES;
}
