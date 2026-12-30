/* lrg-traffic-agent.c
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>

#include "lrg-traffic-agent.h"
#include "../automotive/lrg-drive-line.h"
#include "../automotive/lrg-motor-driver-component.h"
#include "../automotive/lrg-motor-vehicle-component.h"

/* Default values */
#define DEFAULT_MAX_SPEED           30.0f
#define DEFAULT_DETECTION_RANGE     20.0f
#define ARRIVAL_THRESHOLD           5.0f
#define STEERING_LOOK_AHEAD         10.0f

/* Behavior multipliers */
#define CALM_SPEED_MULT             0.7f
#define CALM_FOLLOW_DIST            15.0f
#define NORMAL_SPEED_MULT           1.0f
#define NORMAL_FOLLOW_DIST          10.0f
#define AGGRESSIVE_SPEED_MULT       1.2f
#define AGGRESSIVE_FOLLOW_DIST      5.0f

typedef struct _Obstacle
{
    gfloat x;
    gfloat y;
    gfloat z;
    gfloat radius;
} Obstacle;

typedef struct _LrgTrafficAgentPrivate
{
    /* Controlled vehicle */
    LrgVehicle *vehicle;

    /* Road network */
    LrgRoadNetwork *network;

    /* Navigation */
    GList *route;
    gchar *current_road_id;
    gfloat current_t;
    gchar *dest_road_id;
    gfloat dest_t;
    gboolean has_destination;

    /* Behavior */
    LrgTrafficBehavior behavior;
    gfloat max_speed;
    gfloat detection_range;

    /* State */
    LrgTrafficState state;
    gboolean is_active;

    /* Obstacles */
    GArray *obstacles;

    /* Internal state */
    gfloat target_speed;
    gfloat steering_input;

    /* A motor-vehicle3d in place of the vehicle, both weak */
    LrgEntity3D *entity;
    LrgMotorDriverComponent *driver;
    gboolean own_driver;            /* it was added for the entity */
    LrgDriveLine *line;             /* the way it is on; NULL: to be found */
    gboolean no_way;                /* it was looked for, and there is none */
    GPtrArray *line_roads;          /* names of the roads it goes over */
    gboolean line_ends_there;       /* at the destination */
} LrgTrafficAgentPrivate;

G_DEFINE_TYPE_WITH_PRIVATE (LrgTrafficAgent, lrg_traffic_agent, G_TYPE_OBJECT)

enum
{
    PROP_0,
    PROP_VEHICLE,
    PROP_ROAD_NETWORK,
    PROP_BEHAVIOR,
    PROP_MAX_SPEED,
    PROP_STATE,
    PROP_ENTITY,
    N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
    SIGNAL_DESTINATION_REACHED,
    SIGNAL_OBSTACLE_DETECTED,
    N_SIGNALS
};

static guint signals[N_SIGNALS];

/* Forward declarations */
static void lrg_traffic_agent_real_update_ai (LrgTrafficAgent *self, gfloat delta);
static void lrg_traffic_agent_real_on_obstacle (LrgTrafficAgent *self, gfloat distance);
static void lrg_traffic_agent_real_on_destination (LrgTrafficAgent *self);
static void forget_way (LrgTrafficAgent *self);

static void
lrg_traffic_agent_dispose (GObject *object)
{
    LrgTrafficAgent *self;
    LrgTrafficAgentPrivate *priv;

    self = LRG_TRAFFIC_AGENT (object);
    priv = lrg_traffic_agent_get_instance_private (self);

    lrg_traffic_agent_set_entity (self, NULL);
    forget_way (self);
    g_clear_object (&priv->vehicle);
    g_clear_object (&priv->network);

    G_OBJECT_CLASS (lrg_traffic_agent_parent_class)->dispose (object);
}

static void
lrg_traffic_agent_finalize (GObject *object)
{
    LrgTrafficAgent *self;
    LrgTrafficAgentPrivate *priv;

    self = LRG_TRAFFIC_AGENT (object);
    priv = lrg_traffic_agent_get_instance_private (self);

    g_list_free (priv->route);
    g_free (priv->current_road_id);
    g_free (priv->dest_road_id);
    g_array_unref (priv->obstacles);

    G_OBJECT_CLASS (lrg_traffic_agent_parent_class)->finalize (object);
}

static void
lrg_traffic_agent_get_property (GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
    LrgTrafficAgent *self;
    LrgTrafficAgentPrivate *priv;

    self = LRG_TRAFFIC_AGENT (object);
    priv = lrg_traffic_agent_get_instance_private (self);

    switch (prop_id)
    {
    case PROP_VEHICLE:
        g_value_set_object (value, priv->vehicle);
        break;

    case PROP_ROAD_NETWORK:
        g_value_set_object (value, priv->network);
        break;

    case PROP_BEHAVIOR:
        g_value_set_int (value, priv->behavior);
        break;

    case PROP_MAX_SPEED:
        g_value_set_float (value, priv->max_speed);
        break;

    case PROP_STATE:
        g_value_set_int (value, priv->state);
        break;

    case PROP_ENTITY:
        g_value_set_object (value, priv->entity);
        break;

    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
lrg_traffic_agent_set_property (GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
    LrgTrafficAgent *self;

    self = LRG_TRAFFIC_AGENT (object);

    switch (prop_id)
    {
    case PROP_VEHICLE:
        lrg_traffic_agent_set_vehicle (self, g_value_get_object (value));
        break;

    case PROP_ROAD_NETWORK:
        lrg_traffic_agent_set_road_network (self, g_value_get_object (value));
        break;

    case PROP_BEHAVIOR:
        lrg_traffic_agent_set_behavior (self, g_value_get_int (value));
        break;

    case PROP_MAX_SPEED:
        lrg_traffic_agent_set_max_speed (self, g_value_get_float (value));
        break;

    case PROP_ENTITY:
        lrg_traffic_agent_set_entity (self, g_value_get_object (value));
        break;

    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
lrg_traffic_agent_class_init (LrgTrafficAgentClass *klass)
{
    GObjectClass *object_class;

    object_class = G_OBJECT_CLASS (klass);

    object_class->dispose = lrg_traffic_agent_dispose;
    object_class->finalize = lrg_traffic_agent_finalize;
    object_class->get_property = lrg_traffic_agent_get_property;
    object_class->set_property = lrg_traffic_agent_set_property;

    klass->update_ai = lrg_traffic_agent_real_update_ai;
    klass->on_obstacle_detected = lrg_traffic_agent_real_on_obstacle;
    klass->on_destination_reached = lrg_traffic_agent_real_on_destination;

    properties[PROP_VEHICLE] =
        g_param_spec_object ("vehicle",
                             "Vehicle",
                             "Controlled vehicle",
                             LRG_TYPE_VEHICLE,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
                             G_PARAM_EXPLICIT_NOTIFY);

    properties[PROP_ROAD_NETWORK] =
        g_param_spec_object ("road-network",
                             "Road Network",
                             "Road network for navigation",
                             LRG_TYPE_ROAD_NETWORK,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
                             G_PARAM_EXPLICIT_NOTIFY);

    properties[PROP_BEHAVIOR] =
        g_param_spec_int ("behavior",
                          "Behavior",
                          "Driving behavior",
                          LRG_TRAFFIC_BEHAVIOR_CALM, LRG_TRAFFIC_BEHAVIOR_AGGRESSIVE,
                          LRG_TRAFFIC_BEHAVIOR_NORMAL,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_MAX_SPEED] =
        g_param_spec_float ("max-speed",
                            "Max Speed",
                            "Maximum driving speed",
                            0.0f, 1000.0f, DEFAULT_MAX_SPEED,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_STATE] =
        g_param_spec_int ("state",
                          "State",
                          "Current state",
                          LRG_TRAFFIC_STATE_IDLE, LRG_TRAFFIC_STATE_ARRIVED,
                          LRG_TRAFFIC_STATE_IDLE,
                          G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

    /**
     * LrgTrafficAgent:entity:
     *
     * The entity of a `motor-vehicle3d` to drive, see lrg_traffic_agent_set_entity().
     *
     * Since: 0.50
     */
    properties[PROP_ENTITY] =
        g_param_spec_object ("entity", NULL, "Entity with the vehicle to drive",
                             LRG_TYPE_ENTITY3D,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
                             G_PARAM_EXPLICIT_NOTIFY);

    g_object_class_install_properties (object_class, N_PROPS, properties);

    signals[SIGNAL_DESTINATION_REACHED] =
        g_signal_new ("destination-reached",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      G_STRUCT_OFFSET (LrgTrafficAgentClass, on_destination_reached),
                      NULL, NULL,
                      NULL,
                      G_TYPE_NONE, 0);

    signals[SIGNAL_OBSTACLE_DETECTED] =
        g_signal_new ("obstacle-detected",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      G_STRUCT_OFFSET (LrgTrafficAgentClass, on_obstacle_detected),
                      NULL, NULL,
                      NULL,
                      G_TYPE_NONE, 1,
                      G_TYPE_FLOAT);
}

static void
lrg_traffic_agent_init (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;

    priv = lrg_traffic_agent_get_instance_private (self);

    priv->vehicle = NULL;
    priv->network = NULL;

    priv->route = NULL;
    priv->current_road_id = NULL;
    priv->current_t = 0.0f;
    priv->dest_road_id = NULL;
    priv->dest_t = 0.0f;
    priv->has_destination = FALSE;

    priv->behavior = LRG_TRAFFIC_BEHAVIOR_NORMAL;
    priv->max_speed = DEFAULT_MAX_SPEED;
    priv->detection_range = DEFAULT_DETECTION_RANGE;

    priv->state = LRG_TRAFFIC_STATE_IDLE;
    priv->is_active = FALSE;

    priv->obstacles = g_array_new (FALSE, TRUE, sizeof (Obstacle));

    priv->target_speed = 0.0f;
    priv->steering_input = 0.0f;
}

/*
 * get_behavior_speed_multiplier:
 *
 * Returns speed multiplier for behavior.
 */
static gfloat
get_behavior_speed_multiplier (LrgTrafficBehavior behavior)
{
    switch (behavior)
    {
    case LRG_TRAFFIC_BEHAVIOR_CALM:
        return CALM_SPEED_MULT;
    case LRG_TRAFFIC_BEHAVIOR_AGGRESSIVE:
        return AGGRESSIVE_SPEED_MULT;
    default:
        return NORMAL_SPEED_MULT;
    }
}

/*
 * check_obstacles:
 *
 * Checks for obstacles ahead and returns nearest distance.
 */
static gfloat
check_obstacles (LrgTrafficAgent *self,
                 gfloat           veh_x,
                 gfloat           veh_y,
                 gfloat           veh_z,
                 gfloat           forward_x,
                 gfloat           forward_z)
{
    LrgTrafficAgentPrivate *priv;
    gfloat nearest_dist;
    guint i;

    priv = lrg_traffic_agent_get_instance_private (self);
    nearest_dist = G_MAXFLOAT;

    for (i = 0; i < priv->obstacles->len; i++)
    {
        Obstacle *obs = &g_array_index (priv->obstacles, Obstacle, i);
        gfloat dx, dy, dz;
        gfloat dist;
        gfloat dot;

        dx = obs->x - veh_x;
        dy = obs->y - veh_y;
        dz = obs->z - veh_z;

        dist = sqrtf (dx * dx + dy * dy + dz * dz) - obs->radius;

        /* Check if ahead of vehicle */
        dot = dx * forward_x + dz * forward_z;
        if (dot > 0.0f && dist < nearest_dist && dist < priv->detection_range)
        {
            nearest_dist = dist;
        }
    }

    return nearest_dist;
}

/* ==== a motor-vehicle3d ==== */

static void
forget_way (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv = lrg_traffic_agent_get_instance_private (self);

    g_clear_object (&priv->line);
    g_clear_pointer (&priv->line_roads, g_ptr_array_unref);
    priv->no_way = FALSE;
}


/* A road and the way it is driven */
typedef struct
{
    LrgRoad *road;
    gboolean back;                  /* from its end to its start */
    gdouble cost;                   /* m to its beginning, less than 0: not reached */
    gint from;
    gboolean done;
} Leg;

/* The part of the lane in the middle of which it drives, m to the right of the road */
static gfloat
get_lane (const LrgRoad *road,
          gfloat         width)
{
    guint lanes = MAX (lrg_road_get_lane_count (road), 1);

    if (lrg_road_is_one_way (road))
        return 0.0f;
    /* the outer one of those that go its way */
    return width * (0.5f - 0.5f / (gfloat) MAX (lanes, 2));
}

static const LrgRoadWaypoint *
get_leg_end (const Leg *leg,
             gboolean   last)
{
    guint n = lrg_road_get_waypoint_count (leg->road);

    return lrg_road_get_waypoint (leg->road, last != leg->back ? n - 1 : 0);
}

/* Whether @next begins where @leg ends: the two are connected, and it is the nearer end */
static gboolean
leads_to (LrgRoadNetwork *network,
          const Leg      *leg,
          const Leg      *next)
{
    g_autoptr(GList) all = lrg_road_network_get_connections (network, lrg_road_get_id (leg->road), !leg->back);
    const LrgRoadWaypoint *here = get_leg_end (leg, TRUE);
    const LrgRoadWaypoint *near_end = get_leg_end (next, FALSE);
    const LrgRoadWaypoint *far_end = get_leg_end (next, TRUE);

    if (g_list_find_custom (all, lrg_road_get_id (next->road), (GCompareFunc) g_strcmp0) == NULL)
        return FALSE;
    return hypotf (near_end->x - here->x, near_end->z - here->z) <=
           hypotf (far_end->x - here->x, far_end->z - here->z);
}

static gint
compare_roads (gconstpointer a,
               gconstpointer b)
{
    return g_strcmp0 (lrg_road_get_id (*(LrgRoad * const *) a), lrg_road_get_id (*(LrgRoad * const *) b));
}

/* The points of one leg between two places on it, 0 to 1 the way it is driven */
static void
add_points (GArray    *points,
            GArray    *lanes,
            const Leg *leg,
            gfloat     from,
            gfloat     to)
{
    guint n = lrg_road_get_waypoint_count (leg->road);
    guint i;

    for (i = 0; i <= n + 1; i++)
    {
        gfloat at = i == 0 ? from : i == n + 1 ? to : (gfloat) (i - 1) / (gfloat) (n - 1);
        gfloat t = leg->back ? 1.0f - at : at;
        gfloat lane;
        LrgRoadWaypoint point;

        if (at < from || at > to)
            continue;
        lrg_road_interpolate (leg->road, t, &point.x, &point.y, &point.z);
        point.width = lrg_road_get_width_at (leg->road, t);
        point.speed_limit = lrg_road_get_speed_limit_at (leg->road, t);
        lane = get_lane (leg->road, point.width);
        /* what is left of the road on its own side */
        point.width = MAX (point.width - 2.0f * lane, 2.5f);
        /* where two roads meet there is one */
        if (points->len > 0)
        {
            const LrgRoadWaypoint *before = &g_array_index (points, LrgRoadWaypoint, points->len - 1);

            if (hypotf (before->x - point.x, before->z - point.z) < 1.0f)
                continue;
        }
        g_array_append_val (points, point);
        g_array_append_val (lanes, lane);
    }
}

/* From the middle of the roads to its lane, all at once: at a junction the lanes of the two
 * roads meet where they cross, not where the roads end */
static void
move_to_lane (GArray *points,
              GArray *lanes)
{
    g_autoptr(GArray) before = g_array_copy (points);
    guint i;

    for (i = 0; i < points->len; i++)
    {
        const LrgRoadWaypoint *is = &g_array_index (before, LrgRoadWaypoint, i);
        const LrgRoadWaypoint *a = i > 0 ? is - 1 : is;
        const LrgRoadWaypoint *b = i > 0 ? is : is + 1;
        const LrgRoadWaypoint *c = i + 1 < points->len ? is + 1 : is;
        const LrgRoadWaypoint *d = i + 1 < points->len ? is : is - 1;
        gfloat first = hypotf (b->x - a->x, b->z - a->z);
        gfloat second = hypotf (c->x - d->x, c->z - d->z);
        gfloat x = (b->x - a->x) / first + (c->x - d->x) / second;
        gfloat z = (b->z - a->z) / first + (c->z - d->z) / second;
        gfloat both = MAX (x * x + z * z, 1.0f);
        gfloat lane = 2.0f * g_array_index (lanes, gfloat, i) / both;

        g_array_index (points, LrgRoadWaypoint, i).x -= z * lane;
        g_array_index (points, LrgRoadWaypoint, i).z += x * lane;
    }
}

/* Takes a corner of two roads apart, so that the line goes round it and not through it */
static void
round_corners (GArray *points)
{
    guint i;

    for (i = 1; i + 1 < points->len; i++)
    {
        LrgRoadWaypoint a = g_array_index (points, LrgRoadWaypoint, i - 1);
        LrgRoadWaypoint b = g_array_index (points, LrgRoadWaypoint, i);
        LrgRoadWaypoint c = g_array_index (points, LrgRoadWaypoint, i + 1);
        gfloat first = hypotf (b.x - a.x, b.z - a.z);
        gfloat second = hypotf (c.x - b.x, c.z - b.z);
        gfloat turns = ((b.x - a.x) * (c.x - b.x) + (b.z - a.z) * (c.z - b.z)) / (first * second);
        gfloat room = MIN (6.0f, 0.4f * MIN (first, second));
        LrgRoadWaypoint before = b, after = b;

        /* 35 degrees; what is less a car takes as it comes */
        if (turns > 0.82f || room < 1.0f)
            continue;
        before.x += (a.x - b.x) * room / first;
        before.y += (a.y - b.y) * room / first;
        before.z += (a.z - b.z) * room / first;
        after.x += (c.x - b.x) * room / second;
        after.y += (c.y - b.y) * room / second;
        after.z += (c.z - b.z) * room / second;
        g_array_index (points, LrgRoadWaypoint, i) = before;
        g_array_insert_val (points, i + 1, after);
        i++;
    }
}

/*
 * find_way:
 *
 * The way to the destination, or to the end of the road when there is none, without
 * turning round. FALSE when it cannot get there.
 */
static gboolean
find_way (LrgTrafficAgent *self,
          const gfloat    *ahead)
{
    LrgTrafficAgentPrivate *priv = lrg_traffic_agent_get_instance_private (self);
    g_autoptr(GPtrArray) roads = g_ptr_array_new ();
    g_autoptr(GArray) points = g_array_new (FALSE, FALSE, sizeof (LrgRoadWaypoint));
    g_autoptr(GArray) lanes = g_array_new (FALSE, FALSE, sizeof (gfloat));
    g_autoptr(GArray) way = g_array_new (FALSE, FALSE, sizeof (gint));
    g_autofree Leg *legs = NULL;
    g_autoptr(LrgDriveLine) line = NULL;
    g_autoptr(GError) error = NULL;
    LrgRoad *whole;
    LrgRoad *here;
    GList *l;
    gfloat dx, dy, dz, from, to = 1.0f;
    gboolean back;
    gint i, k, first = -1, last = -1;

    /* in the order of their names: a hash table has none that can be relied on */
    for (l = lrg_road_network_get_roads (priv->network); l != NULL; l = l->next)
        if (lrg_road_get_waypoint_count (l->data) >= 2)
            g_ptr_array_add (roads, l->data);
    g_ptr_array_sort (roads, compare_roads);

    here = lrg_road_network_get_road (priv->network, priv->current_road_id);
    if (here == NULL || !lrg_road_get_direction_at (here, priv->current_t, &dx, &dy, &dz))
        return FALSE;
    back = dx * ahead[0] + dz * ahead[2] < 0.0f;
    from = back ? 1.0f - priv->current_t : priv->current_t;

    legs = g_new0 (Leg, 2 * roads->len);
    for (i = 0; i < 2 * (gint) roads->len; i++)
    {
        legs[i].road = g_ptr_array_index (roads, i / 2);
        legs[i].back = i % 2 != 0;
        legs[i].cost = -1.0;
        legs[i].from = -1;
        if (legs[i].road == here && legs[i].back == back)
            first = i;
    }
    if (first < 0)
        return FALSE;
    legs[first].cost = 0.0;

    if (!priv->has_destination)
        last = first;
    else
    {
        to = priv->dest_t;
        if (g_strcmp0 (priv->dest_road_id, priv->current_road_id) == 0 && (back ? 1.0f - to : to) >= from)
            last = first;
    }
    /* the nearest one not done yet, until it is on the road of the destination */
    while (last < 0)
    {
        gint next = -1;

        for (i = 0; i < 2 * (gint) roads->len; i++)
            if (!legs[i].done && legs[i].cost >= 0.0 && (next < 0 || legs[i].cost < legs[next].cost))
                next = i;
        if (next < 0)
            return FALSE;
        legs[next].done = TRUE;
        for (i = 0; i < 2 * (gint) roads->len && last < 0; i++)
        {
            gdouble cost = legs[next].cost + (gdouble) lrg_road_get_length (legs[next].road);

            if ((legs[i].back && lrg_road_is_one_way (legs[i].road)) || !leads_to (priv->network, &legs[next], &legs[i]))
                continue;
            if (g_strcmp0 (lrg_road_get_id (legs[i].road), priv->dest_road_id) == 0)
            {
                /* it may be the road it is on, from the other side or once round */
                gint end = next;

                last = i;
                for (k = i; k >= 0; k = end, end = end >= 0 ? legs[end].from : -1)
                    g_array_prepend_val (way, k);
            }
            else if (legs[i].cost < 0.0 || cost < legs[i].cost)
            {
                legs[i].cost = cost;
                legs[i].from = next;
            }
        }
    }
    if (way->len == 0)
        g_array_append_val (way, first);
    if (priv->has_destination && legs[last].back)
        to = 1.0f - to;

    for (i = 0; i < (gint) way->len; i++)
        add_points (points, lanes, &legs[g_array_index (way, gint, i)], i == 0 ? from : 0.0f, i + 1 == (gint) way->len ? to : 1.0f);
    if (points->len < 2)
        return FALSE;
    move_to_lane (points, lanes);
    round_corners (points);

    whole = lrg_road_new ("way");
    for (i = 0; i < (gint) points->len; i++)
    {
        const LrgRoadWaypoint *point = &g_array_index (points, LrgRoadWaypoint, i);

        lrg_road_add_waypoint (whole, point->x, point->y, point->z, point->width,
                               point->speed_limit * get_behavior_speed_multiplier (priv->behavior));
    }
    line = lrg_drive_line_new_from_road (whole, &error);
    lrg_road_free (whole);
    if (line == NULL)
    {
        g_debug ("traffic agent: %s", error->message);
        return FALSE;
    }
    g_clear_pointer (&priv->line_roads, g_ptr_array_unref);
    priv->line_roads = g_ptr_array_new_with_free_func (g_free);
    for (i = 0; i < (gint) way->len; i++)
        g_ptr_array_add (priv->line_roads, g_strdup (lrg_road_get_id (legs[g_array_index (way, gint, i)].road)));
    priv->line_ends_there = priv->has_destination;
    g_set_object (&priv->line, line);
    lrg_motor_driver_component_set_drive_line (priv->driver, line);
    return TRUE;
}

/* The road it is on: one of its way while it has one, for others end at the junctions too */
static void
find_road (LrgTrafficAgent *self,
           const gfloat    *place)
{
    LrgTrafficAgentPrivate *priv = lrg_traffic_agent_get_instance_private (self);
    const gchar *found = NULL;
    gfloat nearest = G_MAXFLOAT, t, dist;
    guint i;

    for (i = 0; priv->line_roads != NULL && i < priv->line_roads->len; i++)
    {
        LrgRoad *road = lrg_road_network_get_road (priv->network, g_ptr_array_index (priv->line_roads, i));

        if (road == NULL || !lrg_road_find_nearest_point (road, place[0], place[1], place[2], &t, &dist) || dist >= nearest)
            continue;
        nearest = dist;
        found = lrg_road_get_id (road);
        priv->current_t = t;
    }
    if (found == NULL && lrg_road_network_get_nearest_road (priv->network, place[0], place[1], place[2], &found, &t, &dist))
        priv->current_t = t;
    if (found != NULL && g_strcmp0 (priv->current_road_id, found) != 0)
    {
        g_free (priv->current_road_id);
        priv->current_road_id = g_strdup (found);
    }
}

/* m to the nearest obstacle on its lane, from the middle of the car */
static gfloat
find_obstacle (LrgTrafficAgent *self,
               const gfloat    *place)
{
    LrgTrafficAgentPrivate *priv = lrg_traffic_agent_get_instance_private (self);
    gdouble is = lrg_drive_line_find (priv->line, (gdouble) place[0], (gdouble) place[2], -1.0, NULL);
    gfloat nearest = G_MAXFLOAT;
    guint i;

    for (i = 0; i < priv->obstacles->len; i++)
    {
        const Obstacle *obs = &g_array_index (priv->obstacles, Obstacle, i);
        gdouble right;
        gdouble at = lrg_drive_line_find (priv->line, (gdouble) obs->x, (gdouble) obs->z, -1.0, &right);
        gfloat gap = (gfloat) (at - is) - obs->radius;

        if (at > is && fabs (right) < (gdouble) obs->radius + 1.3 && fabsf (obs->y - place[1]) < obs->radius + 3.0f)
            nearest = MIN (nearest, MAX (gap, 0.0f));
    }
    return nearest;
}

/* +X of a vehicle is ahead */
static gboolean
can_get_there (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv = lrg_traffic_agent_get_instance_private (self);

    return priv->entity != NULL && priv->network != NULL && priv->current_road_id != NULL &&
           find_way (self, lrg_entity3d_peek_world_matrix (priv->entity));
}

static void
drive_entity (LrgTrafficAgent *self)
{
    static const struct
    {
        gfloat aside, faster, slower, headway;
    } ways[] = {
        { 2.0f, 1.5f, 2.5f, 2.0f },     /* calm */
        { 3.0f, 2.5f, 3.5f, 1.2f },
        { 4.5f, 3.5f, 5.0f, 0.7f }
    };
    LrgTrafficAgentPrivate *priv = lrg_traffic_agent_get_instance_private (self);
    guint how = (guint) CLAMP ((gint) priv->behavior, 0, 2);
    LrgMotorDriverState state;
    LrgMotorDriverJob job = LRG_MOTOR_DRIVER_JOB_FOLLOW;
    gfloat place[3], most, obstacle;

    if (priv->driver == NULL || priv->network == NULL || !priv->is_active)
        return;
    lrg_entity3d_get_world_position (priv->entity, place);
    find_road (self, place);
    if (priv->line == NULL && (priv->no_way || !can_get_there (self)))
    {
        priv->no_way = TRUE;
        priv->state = LRG_TRAFFIC_STATE_STOPPED;
        g_object_set (priv->driver, "job", LRG_MOTOR_DRIVER_JOB_REST, NULL);
        return;
    }

    g_object_get (priv->driver, "state", &state, NULL);
    if (state == LRG_MOTOR_DRIVER_STATE_ARRIVED)
    {
        if (!priv->line_ends_there)
        {
            priv->state = LRG_TRAFFIC_STATE_STOPPED;
            return;
        }
        priv->state = LRG_TRAFFIC_STATE_ARRIVED;
        priv->has_destination = FALSE;
        priv->line_ends_there = FALSE;
        g_signal_emit (self, signals[SIGNAL_DESTINATION_REACHED], 0);
        return;
    }

    /* m/s; the limits of the roads are in the line */
    most = priv->max_speed * get_behavior_speed_multiplier (priv->behavior);
    obstacle = find_obstacle (self, place);
    if (obstacle < priv->detection_range)
    {
        priv->state = LRG_TRAFFIC_STATE_AVOIDING;
        g_signal_emit (self, signals[SIGNAL_OBSTACLE_DETECTED], 0, obstacle);
        /* who is told may have taken the entity away */
        if (priv->driver == NULL)
            return;
        /* 5 m from the middle of the car, as with the other vehicles */
        most = MIN (most, sqrtf (ways[how].slower * MAX (obstacle - 5.0f, 0.0f)));
    }
    else
        priv->state = state == LRG_MOTOR_DRIVER_STATE_WAITS || state == LRG_MOTOR_DRIVER_STATE_STUCK ? LRG_TRAFFIC_STATE_STOPPED : LRG_TRAFFIC_STATE_DRIVING;
    if (most < 0.3f)
    {
        priv->state = LRG_TRAFFIC_STATE_STOPPED;
        job = LRG_MOTOR_DRIVER_JOB_REST;
    }
    g_object_set (priv->driver, "job", job, "most", CLAMP (most, 0.3f, 200.0f), "aside", ways[how].aside, "faster", ways[how].faster,
                  "slower", ways[how].slower, "headway", ways[how].headway, NULL);
}

/*
 * lrg_traffic_agent_real_update_ai:
 *
 * Default AI update implementation.
 */
static void
lrg_traffic_agent_real_update_ai (LrgTrafficAgent *self,
                                  gfloat           delta)
{
    LrgTrafficAgentPrivate *priv;
    gfloat veh_x, veh_y, veh_z;
    gfloat forward_x, forward_y, forward_z;
    gfloat target_x, target_y, target_z;
    gfloat to_target_x, to_target_z;
    gfloat cross;
    gfloat speed_mult;
    gfloat road_speed_limit;
    gfloat obstacle_dist;
    LrgRoad *current_road;

    priv = lrg_traffic_agent_get_instance_private (self);

    if (priv->entity != NULL)
    {
        drive_entity (self);
        return;
    }

    if (priv->vehicle == NULL || priv->network == NULL)
        return;

    if (!priv->is_active)
        return;

    /* Get vehicle state */
    lrg_vehicle_get_position (priv->vehicle, &veh_x, &veh_y, &veh_z);
    lrg_vehicle_get_forward_vector (priv->vehicle, &forward_x, &forward_y, &forward_z);

    /* Update current road position */
    {
        const gchar *nearest_road;
        gfloat t, dist;

        if (lrg_road_network_get_nearest_road (priv->network, veh_x, veh_y, veh_z,
                                               &nearest_road, &t, &dist))
        {
            g_free (priv->current_road_id);
            priv->current_road_id = g_strdup (nearest_road);
            priv->current_t = t;
        }
    }

    /* Check if arrived at destination */
    if (priv->has_destination && priv->dest_road_id != NULL)
    {
        if (g_strcmp0 (priv->current_road_id, priv->dest_road_id) == 0)
        {
            gfloat dist_on_road = fabsf (priv->current_t - priv->dest_t);
            LrgRoad *dest_road = lrg_road_network_get_road (priv->network, priv->dest_road_id);

            if (dest_road != NULL)
            {
                gfloat dist_in_units = dist_on_road * lrg_road_get_length (dest_road);

                if (dist_in_units < ARRIVAL_THRESHOLD)
                {
                    priv->state = LRG_TRAFFIC_STATE_ARRIVED;
                    priv->has_destination = FALSE;
                    g_signal_emit (self, signals[SIGNAL_DESTINATION_REACHED], 0);
                    return;
                }
            }
        }
    }

    /* Calculate target point on road ahead */
    current_road = lrg_road_network_get_road (priv->network, priv->current_road_id);
    if (current_road == NULL)
    {
        priv->state = LRG_TRAFFIC_STATE_STOPPED;
        lrg_vehicle_set_throttle (priv->vehicle, 0.0f);
        lrg_vehicle_set_brake (priv->vehicle, 1.0f);
        return;
    }

    {
        gfloat road_length = lrg_road_get_length (current_road);
        gfloat look_ahead_t;

        if (road_length > 0.0f)
            look_ahead_t = priv->current_t + (STEERING_LOOK_AHEAD / road_length);
        else
            look_ahead_t = priv->current_t + 0.1f;

        look_ahead_t = CLAMP (look_ahead_t, 0.0f, 1.0f);

        lrg_road_interpolate (current_road, look_ahead_t, &target_x, &target_y, &target_z);
    }

    /* Calculate steering */
    to_target_x = target_x - veh_x;
    to_target_z = target_z - veh_z;

    /* Cross product for turn direction */
    cross = forward_x * to_target_z - forward_z * to_target_x;

    /* Normalize cross product for steering input */
    priv->steering_input = CLAMP (cross * 2.0f, -1.0f, 1.0f);

    /* Calculate speed */
    speed_mult = get_behavior_speed_multiplier (priv->behavior);
    road_speed_limit = lrg_road_get_speed_limit_at (current_road, priv->current_t);
    priv->target_speed = fminf (priv->max_speed, road_speed_limit) * speed_mult;

    /* Check for obstacles */
    obstacle_dist = check_obstacles (self, veh_x, veh_y, veh_z, forward_x, forward_z);

    if (obstacle_dist < priv->detection_range)
    {
        priv->state = LRG_TRAFFIC_STATE_AVOIDING;
        g_signal_emit (self, signals[SIGNAL_OBSTACLE_DETECTED], 0, obstacle_dist);

        /* Slow down based on distance */
        if (obstacle_dist < 5.0f)
        {
            priv->target_speed = 0.0f;
            priv->state = LRG_TRAFFIC_STATE_STOPPED;
        }
        else
        {
            priv->target_speed *= (obstacle_dist / priv->detection_range);
        }
    }
    else
    {
        priv->state = LRG_TRAFFIC_STATE_DRIVING;
    }

    /* Apply controls to vehicle */
    {
        gfloat current_speed = lrg_vehicle_get_speed (priv->vehicle);

        lrg_vehicle_set_steering (priv->vehicle, priv->steering_input);

        if (current_speed < priv->target_speed * 0.9f)
        {
            lrg_vehicle_set_throttle (priv->vehicle, 1.0f);
            lrg_vehicle_set_brake (priv->vehicle, 0.0f);
        }
        else if (current_speed > priv->target_speed * 1.1f)
        {
            lrg_vehicle_set_throttle (priv->vehicle, 0.0f);
            lrg_vehicle_set_brake (priv->vehicle, 0.5f);
        }
        else
        {
            lrg_vehicle_set_throttle (priv->vehicle, 0.5f);
            lrg_vehicle_set_brake (priv->vehicle, 0.0f);
        }
    }
}

static void
lrg_traffic_agent_real_on_obstacle (LrgTrafficAgent *self,
                                    gfloat           distance)
{
    (void)self;
    (void)distance;
    /* Default: nothing special */
}

static void
lrg_traffic_agent_real_on_destination (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;
    guint tries;

    priv = lrg_traffic_agent_get_instance_private (self);

    /* Default: set new random destination */
    lrg_traffic_agent_set_random_destination (self);
    /* one that a car of a level can get to without turning round */
    for (tries = 0; tries < 16 && priv->driver != NULL && !can_get_there (self); tries++)
        lrg_traffic_agent_set_random_destination (self);
    priv->state = LRG_TRAFFIC_STATE_DRIVING;
}

/*
 * Public API
 */

LrgTrafficAgent *
lrg_traffic_agent_new (void)
{
    return g_object_new (LRG_TYPE_TRAFFIC_AGENT, NULL);
}

void
lrg_traffic_agent_set_vehicle (LrgTrafficAgent *self,
                               LrgVehicle      *vehicle)
{
    LrgTrafficAgentPrivate *priv;

    g_return_if_fail (LRG_IS_TRAFFIC_AGENT (self));
    g_return_if_fail (vehicle == NULL || LRG_IS_VEHICLE (vehicle));

    priv = lrg_traffic_agent_get_instance_private (self);

    if (priv->vehicle == vehicle)
        return;

    g_clear_object (&priv->vehicle);
    if (vehicle != NULL)
        priv->vehicle = g_object_ref (vehicle);

    g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_VEHICLE]);
}

LrgVehicle *
lrg_traffic_agent_get_vehicle (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;

    g_return_val_if_fail (LRG_IS_TRAFFIC_AGENT (self), NULL);

    priv = lrg_traffic_agent_get_instance_private (self);

    return priv->vehicle;
}

void
lrg_traffic_agent_set_entity (LrgTrafficAgent *self,
                              LrgEntity3D     *entity)
{
    LrgTrafficAgentPrivate *priv;

    g_return_if_fail (LRG_IS_TRAFFIC_AGENT (self));
    g_return_if_fail (entity == NULL || LRG_IS_ENTITY3D (entity));

    priv = lrg_traffic_agent_get_instance_private (self);

    if (priv->entity == entity)
        return;

    /* lets go of the one before, with its brakes on */
    if (priv->driver != NULL)
    {
        lrg_motor_driver_component_set_drive_line (priv->driver, NULL);
        g_object_set (priv->driver, "job", LRG_MOTOR_DRIVER_JOB_REST, NULL);
        if (priv->own_driver && priv->entity != NULL)
        {
            LrgMotorVehicleComponent *car = (LrgMotorVehicleComponent *)
                lrg_entity3d_get_component (priv->entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);

            if (car != NULL)
                g_object_set (car, "throttle", 0.0f, "brake", 1.0f, "steer", 0.0f, NULL);
            lrg_entity3d_remove_component (priv->entity, LRG_COMPONENT (priv->driver));
        }
    }
    g_clear_weak_pointer (&priv->driver);
    g_clear_weak_pointer (&priv->entity);
    forget_way (self);
    priv->own_driver = FALSE;

    if (entity != NULL)
    {
        LrgMotorDriverComponent *driver = (LrgMotorDriverComponent *)
            lrg_entity3d_get_component (entity, LRG_TYPE_MOTOR_DRIVER_COMPONENT);

        if (driver == NULL)
        {
            g_autoptr(LrgMotorDriverComponent) added = lrg_motor_driver_component_new ();

            g_object_set (added, "job", LRG_MOTOR_DRIVER_JOB_REST, NULL);
            if (lrg_entity3d_add_component (entity, LRG_COMPONENT (added)))
            {
                driver = added;
                priv->own_driver = TRUE;
            }
        }
        g_set_weak_pointer (&priv->entity, entity);
        g_set_weak_pointer (&priv->driver, driver);
    }

    g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ENTITY]);
}

LrgEntity3D *
lrg_traffic_agent_get_entity (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;

    g_return_val_if_fail (LRG_IS_TRAFFIC_AGENT (self), NULL);

    priv = lrg_traffic_agent_get_instance_private (self);

    return priv->entity;
}

void
lrg_traffic_agent_set_road_network (LrgTrafficAgent *self,
                                    LrgRoadNetwork  *network)
{
    LrgTrafficAgentPrivate *priv;

    g_return_if_fail (LRG_IS_TRAFFIC_AGENT (self));
    g_return_if_fail (network == NULL || LRG_IS_ROAD_NETWORK (network));

    priv = lrg_traffic_agent_get_instance_private (self);

    if (priv->network == network)
        return;

    g_clear_object (&priv->network);
    if (network != NULL)
        priv->network = g_object_ref (network);
    forget_way (self);

    g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ROAD_NETWORK]);
}

LrgRoadNetwork *
lrg_traffic_agent_get_road_network (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;

    g_return_val_if_fail (LRG_IS_TRAFFIC_AGENT (self), NULL);

    priv = lrg_traffic_agent_get_instance_private (self);

    return priv->network;
}

gboolean
lrg_traffic_agent_set_destination (LrgTrafficAgent *self,
                                   const gchar     *road_id,
                                   gfloat           t)
{
    LrgTrafficAgentPrivate *priv;

    g_return_val_if_fail (LRG_IS_TRAFFIC_AGENT (self), FALSE);
    g_return_val_if_fail (road_id != NULL, FALSE);

    priv = lrg_traffic_agent_get_instance_private (self);

    if (priv->network == NULL)
        return FALSE;

    /* Verify road exists */
    if (lrg_road_network_get_road (priv->network, road_id) == NULL)
        return FALSE;

    g_free (priv->dest_road_id);
    priv->dest_road_id = g_strdup (road_id);
    priv->dest_t = CLAMP (t, 0.0f, 1.0f);
    priv->has_destination = TRUE;
    forget_way (self);

    /* Find route */
    g_list_free (priv->route);
    priv->route = NULL;

    if (priv->current_road_id != NULL)
    {
        lrg_road_network_find_route (priv->network,
                                     priv->current_road_id, priv->current_t,
                                     priv->dest_road_id, priv->dest_t,
                                     &priv->route);
    }

    return TRUE;
}

gboolean
lrg_traffic_agent_set_random_destination (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;
    const gchar *road_id;
    gfloat t;

    g_return_val_if_fail (LRG_IS_TRAFFIC_AGENT (self), FALSE);

    priv = lrg_traffic_agent_get_instance_private (self);

    if (priv->network == NULL)
        return FALSE;

    if (lrg_road_network_get_random_spawn_point (priv->network,
                                                  NULL, NULL, NULL, NULL,
                                                  &road_id, &t))
    {
        return lrg_traffic_agent_set_destination (self, road_id, t);
    }

    return FALSE;
}

void
lrg_traffic_agent_clear_destination (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;

    g_return_if_fail (LRG_IS_TRAFFIC_AGENT (self));

    priv = lrg_traffic_agent_get_instance_private (self);

    g_clear_pointer (&priv->dest_road_id, g_free);
    priv->dest_t = 0.0f;
    priv->has_destination = FALSE;
    forget_way (self);

    g_list_free (priv->route);
    priv->route = NULL;
}

gboolean
lrg_traffic_agent_has_destination (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;

    g_return_val_if_fail (LRG_IS_TRAFFIC_AGENT (self), FALSE);

    priv = lrg_traffic_agent_get_instance_private (self);

    return priv->has_destination;
}

void
lrg_traffic_agent_set_behavior (LrgTrafficAgent   *self,
                                LrgTrafficBehavior behavior)
{
    LrgTrafficAgentPrivate *priv;

    g_return_if_fail (LRG_IS_TRAFFIC_AGENT (self));

    priv = lrg_traffic_agent_get_instance_private (self);

    priv->behavior = behavior;
}

LrgTrafficBehavior
lrg_traffic_agent_get_behavior (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;

    g_return_val_if_fail (LRG_IS_TRAFFIC_AGENT (self), LRG_TRAFFIC_BEHAVIOR_NORMAL);

    priv = lrg_traffic_agent_get_instance_private (self);

    return priv->behavior;
}

void
lrg_traffic_agent_set_max_speed (LrgTrafficAgent *self,
                                 gfloat           speed)
{
    LrgTrafficAgentPrivate *priv;

    g_return_if_fail (LRG_IS_TRAFFIC_AGENT (self));
    g_return_if_fail (speed >= 0.0f);

    priv = lrg_traffic_agent_get_instance_private (self);

    priv->max_speed = speed;
}

gfloat
lrg_traffic_agent_get_max_speed (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;

    g_return_val_if_fail (LRG_IS_TRAFFIC_AGENT (self), DEFAULT_MAX_SPEED);

    priv = lrg_traffic_agent_get_instance_private (self);

    return priv->max_speed;
}

LrgTrafficState
lrg_traffic_agent_get_state (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;

    g_return_val_if_fail (LRG_IS_TRAFFIC_AGENT (self), LRG_TRAFFIC_STATE_IDLE);

    priv = lrg_traffic_agent_get_instance_private (self);

    return priv->state;
}

const gchar *
lrg_traffic_agent_get_current_road (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;

    g_return_val_if_fail (LRG_IS_TRAFFIC_AGENT (self), NULL);

    priv = lrg_traffic_agent_get_instance_private (self);

    return priv->current_road_id;
}

gfloat
lrg_traffic_agent_get_current_position (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;

    g_return_val_if_fail (LRG_IS_TRAFFIC_AGENT (self), 0.0f);

    priv = lrg_traffic_agent_get_instance_private (self);

    return priv->current_t;
}

void
lrg_traffic_agent_set_obstacle_detection_range (LrgTrafficAgent *self,
                                                gfloat           range)
{
    LrgTrafficAgentPrivate *priv;

    g_return_if_fail (LRG_IS_TRAFFIC_AGENT (self));
    g_return_if_fail (range >= 0.0f);

    priv = lrg_traffic_agent_get_instance_private (self);

    priv->detection_range = range;
}

void
lrg_traffic_agent_add_obstacle (LrgTrafficAgent *self,
                                gfloat           x,
                                gfloat           y,
                                gfloat           z,
                                gfloat           radius)
{
    LrgTrafficAgentPrivate *priv;
    Obstacle obs;

    g_return_if_fail (LRG_IS_TRAFFIC_AGENT (self));

    priv = lrg_traffic_agent_get_instance_private (self);

    obs.x = x;
    obs.y = y;
    obs.z = z;
    obs.radius = radius;

    g_array_append_val (priv->obstacles, obs);
}

void
lrg_traffic_agent_clear_obstacles (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;

    g_return_if_fail (LRG_IS_TRAFFIC_AGENT (self));

    priv = lrg_traffic_agent_get_instance_private (self);

    g_array_set_size (priv->obstacles, 0);
}

void
lrg_traffic_agent_update (LrgTrafficAgent *self,
                          gfloat           delta)
{
    LrgTrafficAgentClass *klass;

    g_return_if_fail (LRG_IS_TRAFFIC_AGENT (self));
    g_return_if_fail (delta > 0.0f);

    klass = LRG_TRAFFIC_AGENT_GET_CLASS (self);

    if (klass->update_ai != NULL)
        klass->update_ai (self, delta);
}

void
lrg_traffic_agent_start (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;

    g_return_if_fail (LRG_IS_TRAFFIC_AGENT (self));

    priv = lrg_traffic_agent_get_instance_private (self);

    priv->is_active = TRUE;
    priv->state = LRG_TRAFFIC_STATE_DRIVING;
}

void
lrg_traffic_agent_stop (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;

    g_return_if_fail (LRG_IS_TRAFFIC_AGENT (self));

    priv = lrg_traffic_agent_get_instance_private (self);

    priv->is_active = FALSE;
    priv->state = LRG_TRAFFIC_STATE_IDLE;

    if (priv->driver != NULL)
        g_object_set (priv->driver, "job", LRG_MOTOR_DRIVER_JOB_REST, NULL);
    else if (priv->vehicle != NULL)
    {
        lrg_vehicle_set_throttle (priv->vehicle, 0.0f);
        lrg_vehicle_set_brake (priv->vehicle, 1.0f);
        lrg_vehicle_set_steering (priv->vehicle, 0.0f);
    }
}

gboolean
lrg_traffic_agent_is_active (LrgTrafficAgent *self)
{
    LrgTrafficAgentPrivate *priv;

    g_return_val_if_fail (LRG_IS_TRAFFIC_AGENT (self), FALSE);

    priv = lrg_traffic_agent_get_instance_private (self);

    return priv->is_active;
}
