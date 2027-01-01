/* lrg-air-net.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirNet.
 *
 * A message is little endian: "LAIR", the version (u32), how many species, switches
 * and numbers of weather this build has (u8 each), a kind (u8: 1 events, 2 state),
 * the fixed time of the host as a double, then its body.  Things are called by GUID
 * and by name (lrg-air-names-private.h): levels written by hand have other GUIDs on
 * every machine.  A message is read to its end before anything changes, and
 * nothing in it is believed: lengths are checked against what is left, and every
 * number against what it can be (LIMITS).  The host keeps to the same limits, so
 * that one thing that has gone wrong there does not cost its guests all the rest.
 *
 * Messages of kind 3, about feet, guns, fires and smoke, are those of lrg-air-net-things.c and have
 * a version of their own: the others are what they were in 0.36, byte for byte.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../bond/lrg-bond-component.h"
#include "../depth/lrg-hull-component.h"
#include "../liquid/lrg-liquid-component.h"
#include "../liquid/lrg-liquid-flow-private.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-air-component-private.h"
#include "lrg-air-devices-private.h"
#include "lrg-air-names-private.h"
#include "lrg-air-net-private.h"
#include "lrg-air-pane-component-private.h"
#include "lrg-air-save-private.h"

#define NET_KEY     "lrg-air-net"
/* The walls go where liquids do, under a name that no thing has: guests of 0.36.0
 * and 0.36.1 pass over a liquid that they do not have, and any other place for
 * them would be another VERSION. */
#define WALLS       "lrg-air-walls"
#define MAGIC       0x5249414cu            /* LAIR */
#define VERSION     1u                     /* another one for each change of what is sent, @switches too */
#define VERSION_THINGS 2u                  /* of kind 3 */
#define MOST_WAIT   4096u                  /* events */
#define N_WEATHER   9u
#define LONGEST     5.0                    /* s that something waits for whom it happened to */
#define BEGUN_ANEW  10.0                   /* s back: no message is that late, the host has another clock */
#define WINDOW      4.0                    /* s of messages that say how the clocks lie */

/* LIMITS of what is sent, far outside of what a level has and far inside of
 * what sums and squares of it can hold */
#define MOST_TIME       1e9                /* s */
#define MOST_AHEAD      60.0               /* s that an event is later than its message */
#define MOST_PLACE      1e7                /* m */
#define MOST_AXIS       1e6                /* an axis of a scaled entity */
#define MOST_SPEED      1e5                /* m/s */
#define MOST_PRESSURE   1e9                /* Pa: what a tank can be given */
#define MOST_KELVIN     1e5
#define MOST_DENSITY    1e5                /* kg/m3 */
#define MOST_DRIFT      1e12               /* m */

typedef enum
{
	EVENT_SHOT = 1,
	EVENT_BLAST,
	EVENT_PANE,
	EVENT_SWITCH,
	EVENT_WEATHER,
	EVENT_HULL
} EventKind;

/* What can be set on a thing, with its type and property. */
typedef struct
{
	GType      (*type) (void);
	const gchar *name;
	gboolean     is_float;
} Switch;

static const Switch switches[] = {
	{ lrg_air_vent_component_get_type, "running", FALSE },
	{ lrg_air_vent_component_get_type, "flow", TRUE },
	{ lrg_air_source_component_get_type, "running", FALSE },
	{ lrg_air_source_component_get_type, "rate", TRUE },
	{ lrg_air_source_component_get_type, "watts", TRUE },
	{ lrg_air_tank_component_get_type, "open", FALSE },
	{ lrg_air_tank_component_get_type, "hole", TRUE },
	{ lrg_liquid_source_component_get_type, "rate", TRUE },
	{ lrg_pipe_component_get_type, "open", TRUE },
	{ lrg_pipe_component_get_type, "pump-pressure", TRUE },
	{ lrg_vessel_component_get_type, "watts", TRUE },
	{ lrg_vessel_component_get_type, "open-top", FALSE }
};

typedef struct
{
	EventKind  kind;
	gchar     *guid;
	gchar     *name;
	gchar     *here;                   /* GUID of that thing on this machine, NULL while there is none */
	gdouble    time;
	AirNetShot shot;
	AirNetPane pane;
	guint      which;                  /* of @switches */
	gfloat     value;
	gdouble    weather[N_WEATHER];     /* speed, heading, turbulence, K, humidity, seed, drift */
	GBytes      *state;                /* of a hull, after it */
	LrgHullEvent hull;
} Event;


typedef struct
{
	gchar       *guid;
	gchar       *name;
	guint8       kind;                 /* 'p' broken pane, 't' tank, 'c' charge, 'g' gun, 'h' hull */
	gboolean     gone;
	gdouble      left;
	LrgAirSample air;
	AirGunState  gun;
	GBytes      *state;
} Thing;

struct _LrgAirNet
{
	GObject     parent_instance;

	LrgWorld3D *world;                 /* weak */
	gboolean    host;
	gboolean    shared_clock;
	gdouble     delay;

	GQueue      events;                /* Event: to be sent, or to be played */
	GHashTable *known;                 /* host: "component property" -> gfloat*, as last told */
	guint       round;                 /* of looks at them */
	gdouble     weather[6];            /* as last told */
	gboolean    told_weather;

	gboolean    has_offset;
	gdouble     offset;                /* guest: its clock less that of the host */
	gdouble     heard;                 /* the host's time of the newest message */
	gboolean    has_state;             /* one has been applied */
	gdouble     least[2];              /* the least a message was late, in this window and the last */
	gdouble     window;                /* when this one began, by the clock here */

	AirNetThings *things;              /* NULL: they are not told of */
};

G_DEFINE_FINAL_TYPE (LrgAirNet, lrg_air_net, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_DELAY,
	PROP_SHARED_CLOCK,
	PROP_THINGS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
event_free (Event *event)
{
	/* a list that gave it away */
	if (event == NULL)
		return;
	g_free (event->guid);
	g_free (event->name);
	g_free (event->here);
	g_clear_pointer (&event->state, g_bytes_unref);
	g_free (event);
}

static void
thing_clear (gpointer data)
{
	g_free (((Thing *) data)->guid);
	g_free (((Thing *) data)->name);
	g_clear_pointer (&((Thing *) data)->state, g_bytes_unref);
}

static LrgAirNet *
net_of (LrgWorld3D *world)
{
	return world != NULL ? g_object_get_data (G_OBJECT (world), NET_KEY) : NULL;
}

/* ==========================================================================
 * Bytes
 * ========================================================================== */

static void
put_u8 (GByteArray *out,
        guint8      v)
{
	g_byte_array_append (out, &v, 1);
}

static void
put_u32 (GByteArray *out,
         guint32     v)
{
	const guint32 le = GUINT32_TO_LE (v);

	g_byte_array_append (out, (const guint8 *) &le, 4);
}

static void
put_u64 (GByteArray *out,
         guint64     v)
{
	const guint64 le = GUINT64_TO_LE (v);

	g_byte_array_append (out, (const guint8 *) &le, 8);
}

static void
put_float (GByteArray *out,
           gfloat      v)
{
	guint32 bits;

	memcpy (&bits, &v, 4);
	put_u32 (out, bits);
}

static void
put_double (GByteArray *out,
            gdouble     v)
{
	guint64 bits;

	memcpy (&bits, &v, 8);
	put_u64 (out, bits);
}

static void
put_text (GByteArray  *out,
          const gchar *text)
{
	const gsize n = text != NULL ? strlen (text) : 0;

	put_u32 (out, (guint32) n);
	g_byte_array_append (out, (const guint8 *) (text != NULL ? text : ""), (guint) n);
}

typedef struct
{
	const guint8 *data;
	gsize         left;
	gboolean      bad;
} Reader;

static void
take (Reader *in,
      gpointer out,
      gsize    n)
{
	if (in->bad || in->left < n)
	{
		in->bad = TRUE;
		memset (out, 0, n);
		return;
	}
	memcpy (out, in->data, n);
	in->data += n;
	in->left -= n;
}

static guint8
get_u8 (Reader *in)
{
	guint8 v;

	take (in, &v, 1);
	return v;
}

static guint32
get_u32 (Reader *in)
{
	guint32 v;

	take (in, &v, 4);
	return GUINT32_FROM_LE (v);
}

static guint64
get_u64 (Reader *in)
{
	guint64 v;

	take (in, &v, 8);
	return GUINT64_FROM_LE (v);
}

static gfloat
get_float (Reader *in)
{
	const guint32 bits = get_u32 (in);
	gfloat        v;

	memcpy (&v, &bits, 4);
	if (!isfinite (v))
	{
		in->bad = TRUE;
		return 0.0f;
	}
	return v;
}

static gdouble
get_double (Reader *in)
{
	const guint64 bits = get_u64 (in);
	gdouble       v;

	memcpy (&v, &bits, 8);
	if (!isfinite (v))
	{
		in->bad = TRUE;
		return 0.0;
	}
	return v;
}

static gchar *
get_text (Reader *in)
{
	const guint32 n = get_u32 (in);
	gchar        *text;

	if (in->bad || n > in->left)
	{
		in->bad = TRUE;
		return g_strdup ("");
	}
	text = g_strndup ((const gchar *) in->data, n);
	in->data += n;
	in->left -= n;
	return text;
}

static void
put_bytes (GByteArray *out,
           GBytes     *bytes)
{
	gsize         n;
	const guint8 *data = g_bytes_get_data (bytes, &n);

	put_u32 (out, (guint32) n);
	g_byte_array_append (out, data, (guint) n);
}

static GBytes *
get_bytes (Reader *in)
{
	const guint32 n = get_u32 (in);
	GBytes       *bytes;

	if (in->bad || n > in->left)
	{
		in->bad = TRUE;
		return g_bytes_new (NULL, 0);
	}
	bytes = g_bytes_new (in->data, n);
	in->data += n;
	in->left -= n;
	return bytes;
}

/* ==========================================================================
 * Limits
 * ========================================================================== */

/* Keeps a number inside; TRUE when it was not. */
static gboolean
bound (gdouble *v,
       gdouble  least,
       gdouble  most)
{
	if (*v >= least && *v <= most)
		return FALSE;
	*v = isnan (*v) ? CLAMP (0.0, least, most) : CLAMP (*v, least, most);
	return TRUE;
}

static gboolean
bound_floats (gfloat *v,
              guint   n,
              gdouble least,
              gdouble most)
{
	gboolean out = FALSE;
	guint    i;

	for (i = 0; i < n; i++)
	{
		gdouble d = v[i];

		if (!bound (&d, least, most))
			continue;
		v[i] = (gfloat) d;
		out = TRUE;
	}
	return out;
}

static gboolean
bound_weather (gdouble *w)
{
	static const gdouble limits[N_WEATHER][2] = {
		{ 0.0, 150.0 }, { -36000.0, 36000.0 }, { 0.0, 3.0 }, { 50.0, 2000.0 }, { 0.0, 1.0 }, { 0.0, 4294967295.0 },
		{ -MOST_DRIFT, MOST_DRIFT }, { -MOST_DRIFT, MOST_DRIFT }, { -MOST_DRIFT, MOST_DRIFT }
	};
	gboolean             out = FALSE;
	guint                k;

	for (k = 0; k < N_WEATHER; k++)
		out |= bound (&w[k], limits[k][0], limits[k][1]);
	return out;
}

static gboolean
bound_air (LrgAirSample *air)
{
	gboolean out = bound (&air->pressure, 0.0, MOST_PRESSURE);

	out |= bound_floats (&air->temperature, 1, 1.0, MOST_KELVIN);
	out |= bound_floats (air->content, LRG_AIR_N_SPECIES, 0.0, MOST_DENSITY);
	return out;
}

/* A room as _lrg_air_flow_read_rooms() gives it. */
static gboolean
bound_room (gfloat *v)
{
	gboolean out = bound_floats (v, 3, -MOST_PLACE, MOST_PLACE);

	out |= bound_floats (v + 3, 1, 0.0, MOST_PRESSURE);
	out |= bound_floats (v + 4, 1, 1.0, MOST_KELVIN);
	out |= bound_floats (v + 5, AIR_ROOM_FLOATS - 5u, 0.0, MOST_DENSITY);
	return out;
}

/* Everything in an event that is a number; TRUE when something was outside. */
static gboolean
bound_event (Event *e)
{
	gboolean out = bound (&e->time, -MOST_TIME, MOST_TIME);

	switch (e->kind)
	{
	case EVENT_SHOT:
		out |= bound_floats (e->shot.at, 3, -MOST_PLACE, MOST_PLACE);
		out |= bound_floats (e->shot.ahead, 3, -MOST_AXIS, MOST_AXIS);
		out |= bound_floats (e->shot.up, 3, -MOST_AXIS, MOST_AXIS);
		break;
	case EVENT_PANE:
		out |= bound (&e->pane.pressure, -MOST_PRESSURE, MOST_PRESSURE);
		out |= bound_floats (e->pane.velocity, 3, -MOST_SPEED, MOST_SPEED);
		break;
	case EVENT_SWITCH:
		/* more than any of them can be: it is set within its own range */
		out |= bound_floats (&e->value, 1, -1e10, 1e10);
		break;
	case EVENT_WEATHER:
		out |= bound_weather (e->weather);
		break;
	case EVENT_HULL:
		out |= bound_floats (e->hull.position, 3, -MOST_PLACE, MOST_PLACE);
		out |= bound (&e->hull.pressure, -1e12, 1e12);
		out |= bound (&e->hull.load, -1e6, 1e6);
		out |= bound (&e->hull.energy, 0.0, 1e12);
		out |= bound (&e->hull.volume, 0.0, 1e6);
		out |= bound (&e->hull.gas, 0.0, 1e12);
		out |= bound (&e->hull.duration, 0.0, 60.0);
		out |= bound (&e->hull.warning, 0.0, MOST_TIME);
		break;
	case EVENT_BLAST:
	default:
		break;
	}
	return out;
}

static void
put_event (GByteArray  *out,
           const Event *e)
{
	guint k;

	put_u8 (out, (guint8) e->kind);
	put_text (out, e->guid);
	put_text (out, e->name);
	put_double (out, e->time);
	switch (e->kind)
	{
	case EVENT_SHOT:
		put_u32 (out, e->shot.number);
		put_u32 (out, e->shot.rounds);
		put_u32 (out, e->shot.first);
		put_u64 (out, e->shot.luck);
		for (k = 0; k < 9; k++)
			put_float (out, k < 3 ? e->shot.at[k] : k < 6 ? e->shot.ahead[k - 3u] : e->shot.up[k - 6u]);
		break;
	case EVENT_PANE:
		put_double (out, e->pane.pressure);
		put_u64 (out, e->pane.luck);
		put_u8 (out, e->pane.pushed);
		for (k = 0; k < 3; k++)
			put_float (out, e->pane.velocity[k]);
		break;
	case EVENT_SWITCH:
		put_u8 (out, (guint8) e->which);
		put_float (out, e->value);
		break;
	case EVENT_WEATHER:
		for (k = 0; k < N_WEATHER; k++)
			put_double (out, e->weather[k]);
		break;
	case EVENT_HULL:
		put_bytes (out, e->state);
		put_u8 (out, (guint8) e->hull.kind);
		put_u32 (out, e->hull.part);
		put_u32 (out, e->hull.room);
		for (k = 0; k < 3; k++)
			put_float (out, e->hull.position[k]);
		put_double (out, e->hull.pressure);
		put_double (out, e->hull.load);
		put_double (out, e->hull.energy);
		put_double (out, e->hull.volume);
		put_double (out, e->hull.gas);
		put_double (out, e->hull.duration);
		put_double (out, e->hull.warning);
		put_u64 (out, e->hull.seed);
		break;
	case EVENT_BLAST:
	default:
		break;
	}
}

static Event *
get_event (Reader *in)
{
	Event *e = g_new0 (Event, 1);
	guint  k;

	e->kind = (EventKind) get_u8 (in);
	e->guid = get_text (in);
	e->name = get_text (in);
	e->time = get_double (in);
	switch (e->kind)
	{
	case EVENT_SHOT:
		e->shot.number = get_u32 (in);
		e->shot.rounds = get_u32 (in);
		e->shot.first = get_u32 (in);
		e->shot.luck = get_u64 (in);
		for (k = 0; k < 9; k++)
			*(k < 3 ? &e->shot.at[k] : k < 6 ? &e->shot.ahead[k - 3u] : &e->shot.up[k - 6u]) = get_float (in);
		break;
	case EVENT_PANE:
		e->pane.pressure = get_double (in);
		e->pane.luck = get_u64 (in);
		e->pane.pushed = get_u8 (in) != 0;
		for (k = 0; k < 3; k++)
			e->pane.velocity[k] = get_float (in);
		break;
	case EVENT_SWITCH:
		e->which = get_u8 (in);
		e->value = get_float (in);
		in->bad = in->bad || e->which >= G_N_ELEMENTS (switches);
		break;
	case EVENT_WEATHER:
		for (k = 0; k < N_WEATHER; k++)
			e->weather[k] = get_double (in);
		break;
	case EVENT_BLAST:
		break;
	case EVENT_HULL:
		e->state = get_bytes (in);
		e->hull.kind = (LrgHullEventKind) get_u8 (in);
		e->hull.part = get_u32 (in);
		e->hull.room = get_u32 (in);
		for (k = 0; k < 3; k++)
			e->hull.position[k] = get_float (in);
		e->hull.pressure = get_double (in);
		e->hull.load = get_double (in);
		e->hull.energy = get_double (in);
		e->hull.volume = get_double (in);
		e->hull.gas = get_double (in);
		e->hull.duration = get_double (in);
		e->hull.warning = get_double (in);
		e->hull.seed = get_u64 (in);
		in->bad = in->bad || e->hull.kind > LRG_HULL_EVENT_JAM;
		break;
	default:
		in->bad = TRUE;
	}
	in->bad = bound_event (e) || in->bad;
	return e;
}

static void
put_head (GByteArray *out,
          guint8      kind,
          gdouble     time)
{
	put_u32 (out, MAGIC);
	put_u32 (out, kind == 3 ? VERSION_THINGS : VERSION);
	put_u8 (out, LRG_AIR_N_SPECIES);
	put_u8 (out, G_N_ELEMENTS (switches));
	put_u8 (out, N_WEATHER);
	put_u8 (out, kind);
	put_double (out, time);
}

/* ==========================================================================
 * The host
 * ========================================================================== */

static Event *
event_new (LrgAirNet   *self,
           EventKind    kind,
           LrgEntity3D *entity,
           gdouble      time)
{
	Event *e = g_new0 (Event, 1);

	e->kind = kind;
	e->time = time;
	if (entity != NULL)
	{
		g_autoptr(AirNames) names = _lrg_air_names_new (self->world);

		e->guid = g_strdup (lrg_entity3d_ensure_guid (entity));
		e->name = g_strdup (_lrg_air_names_get (names, entity));
	}
	g_queue_push_tail (&self->events, e);
	/* nobody takes them */
	if (g_queue_get_length (&self->events) > MOST_WAIT)
		event_free (g_queue_pop_head (&self->events));
	return e;
}

static LrgAirNet *
host_of (LrgWorld3D *world)
{
	LrgAirNet *self = net_of (world);

	return self != NULL && self->host ? self : NULL;
}

void
_lrg_air_net_tell_shot (LrgWorld3D       *world,
                        LrgEntity3D      *gun,
                        const AirNetShot *shot)
{
	LrgAirNet *self = host_of (world);

	/* a gun that is nowhere makes no shot, see shoot() */
	if (self != NULL && isfinite (shot->at[0] + shot->at[1] + shot->at[2]))
		event_new (self, EVENT_SHOT, gun, shot->time)->shot = *shot;
}

void
_lrg_air_net_tell_blast (LrgWorld3D  *world,
                         LrgEntity3D *charge,
                         gdouble      time)
{
	LrgAirNet *self = host_of (world);

	if (self != NULL)
		(void) event_new (self, EVENT_BLAST, charge, time);
}

void
_lrg_air_net_tell_pane (LrgWorld3D       *world,
                        LrgEntity3D      *pane,
                        const AirNetPane *how)
{
	LrgAirNet *self = host_of (world);

	if (self != NULL)
		event_new (self, EVENT_PANE, pane, how->time)->pane = *how;
}

void
_lrg_air_net_tell_hull (LrgWorld3D         *world,
                        LrgEntity3D        *hull,
                        gdouble             time,
                        GBytes             *state,
                        const LrgHullEvent *event)
{
	LrgAirNet *self = host_of (world);
	Event     *e;

	if (self == NULL)
		return;
	e = event_new (self, EVENT_HULL, hull, time);
	e->state = g_bytes_ref (state);
	e->hull = *event;
}

static gfloat
read_switch (LrgComponent *component,
             guint         which)
{
	gfloat   f = 0.0f;
	gboolean b = FALSE;

	if (switches[which].is_float)
		g_object_get (component, switches[which].name, &f, NULL);
	else
		g_object_get (component, switches[which].name, &b, NULL);
	return switches[which].is_float ? f : (gfloat) b;
}

/* What a switch stood at when it was looked at last. */
typedef struct
{
	gfloat value;
	guint  round;
} Known;

static gboolean
is_gone (gpointer key,
         gpointer value,
         gpointer user_data)
{
	(void) key;
	return ((const Known *) value)->round != GPOINTER_TO_UINT (user_data);
}

/* The weather as it is; FALSE when there is none. */
static gboolean
read_weather (LrgAirNet *self,
              gdouble   *out)
{
	LrgAirFlowComponent *flow = lrg_air_flow_component_find (self->world);
	gfloat               v[5];
	guint                seed;
	guint                k;

	if (flow == NULL || lrg_air_flow_component_get_flow (flow) == NULL)
		return FALSE;
	g_object_get (flow, "wind-speed", &v[0], "wind-heading", &v[1], "turbulence", &v[2], "temperature", &v[3], "humidity", &v[4],
	              "seed", &seed, NULL);
	for (k = 0; k < 5; k++)
		out[k] = v[k];
	out[5] = seed;
	_lrg_air_wind_get_drift (lrg_air_flow_get_wind (lrg_air_flow_component_get_flow (flow)), out + 6);
	return TRUE;
}

GBytes *
lrg_air_net_take_events (LrgAirNet *self)
{
	GByteArray *out;
	Event      *e;
	gdouble     now;
	gdouble     weather[N_WEATHER];
	guint       s;
	guint       i;

	g_return_val_if_fail (LRG_IS_AIR_NET (self), NULL);
	g_return_val_if_fail (self->host, NULL);

	if (self->world == NULL)
		return NULL;
	now = lrg_world3d_get_fixed_time (self->world);
	self->round++;
	for (s = 0; s < G_N_ELEMENTS (switches); s++)
	{
		g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (self->world, switches[s].type ());

		for (i = 0; i < all->len; i++)
		{
			LrgComponent     *c = g_ptr_array_index (all, i);
			const gfloat      v = read_switch (c, s);
			g_autofree gchar *key = g_strdup_printf ("%p %u", (gpointer) c, s);
			Known            *last = g_hash_table_lookup (self->known, key);

			if (last != NULL)
				last->round = self->round;
			if (last != NULL && last->value == v)
				continue;
			/* what a level begins with is known to all */
			if (last != NULL)
			{
				Event *set = event_new (self, EVENT_SWITCH, lrg_component_get_entity (c), now);

				set->which = s;
				set->value = v;
				last->value = v;
			}
			else
			{
				last = g_new (Known, 1);
				last->value = v;
				last->round = self->round;
				g_hash_table_insert (self->known, g_steal_pointer (&key), last);
			}
		}
	}
	/* what a level spawned and took away again */
	(void) g_hash_table_foreach_remove (self->known, is_gone, GUINT_TO_POINTER (self->round));
	if (read_weather (self, weather))
	{
		/* the gusts drift by themselves on every machine: that is no news */
		if (self->told_weather && memcmp (self->weather, weather, 6u * sizeof *weather) != 0)
			memcpy (event_new (self, EVENT_WEATHER, NULL, now)->weather, weather, sizeof weather);
		memcpy (self->weather, weather, sizeof self->weather);
		self->told_weather = TRUE;
	}
	if (g_queue_is_empty (&self->events))
		return NULL;
	out = g_byte_array_new ();
	put_head (out, 1, now);
	put_u32 (out, g_queue_get_length (&self->events));
	while ((e = g_queue_pop_head (&self->events)) != NULL)
	{
		(void) bound_event (e);
		put_event (out, e);
		event_free (e);
	}
	return g_byte_array_free_to_bytes (out);
}

static void
put_thing (GByteArray  *out,
           AirNames    *names,
           LrgEntity3D *entity,
           guint8       kind)
{
	put_u8 (out, kind);
	put_text (out, lrg_entity3d_ensure_guid (entity));
	put_text (out, _lrg_air_names_get (names, entity));
}

GBytes *
lrg_air_net_make_state (LrgAirNet *self,
                        gboolean   all)
{
	GByteArray          *out;
	g_autoptr(AirNames)  names = NULL;
	g_autoptr(GPtrArray) panes = NULL;
	g_autoptr(GPtrArray) tanks = NULL;
	g_autoptr(GPtrArray) charges = NULL;
	g_autoptr(GPtrArray) guns = NULL;
	g_autoptr(GPtrArray) hulls = NULL;
	g_autoptr(GPtrArray) liquids = NULL;
	g_autoptr(GArray)    rooms = NULL;
	LrgAirFlowComponent *flow;
	gdouble              weather[N_WEATHER] = { 0.0 };
	gboolean             has_weather;
	guint                n = 0;
	guint                i;
	guint                k;
	guint                s;

	g_return_val_if_fail (LRG_IS_AIR_NET (self), NULL);
	g_return_val_if_fail (self->host && self->world != NULL, NULL);

	out = g_byte_array_new ();
	put_head (out, 2, lrg_world3d_get_fixed_time (self->world));
	has_weather = read_weather (self, weather);
	(void) bound_weather (weather);
	put_u8 (out, has_weather);
	for (k = 0; k < N_WEATHER; k++)
		put_double (out, weather[k]);

	flow = lrg_air_flow_component_find (self->world);
	rooms = _lrg_air_flow_read_rooms (flow != NULL ? lrg_air_flow_component_get_flow (flow) : NULL);
	/* what cannot be is not said: the guest works that room out itself */
	for (i = 0; i < rooms->len;)
	{
		gfloat v[AIR_ROOM_FLOATS];

		memcpy (v, &g_array_index (rooms, gfloat, i), sizeof v);
		if (bound_room (v))
			g_array_remove_range (rooms, i, AIR_ROOM_FLOATS);
		else
			i += AIR_ROOM_FLOATS;
	}
	put_u32 (out, rooms->len / AIR_ROOM_FLOATS);
	for (i = 0; i < rooms->len; i++)
		put_float (out, g_array_index (rooms, gfloat, i));

	names = _lrg_air_names_new (self->world);
	panes = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_AIR_PANE_COMPONENT);
	tanks = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_AIR_TANK_COMPONENT);
	charges = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_AIR_CHARGE_COMPONENT);
	guns = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_AIR_GUN_COMPONENT);
	hulls = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_HULL_COMPONENT);
	put_u32 (out, panes->len + tanks->len + charges->len + guns->len + hulls->len);
	for (i = 0; i < panes->len; i++)
	{
		put_thing (out, names, lrg_component_get_entity (g_ptr_array_index (panes, i)), 'p');
		put_u8 (out, _lrg_air_pane_component_is_broken (g_ptr_array_index (panes, i)));
	}
	for (i = 0; i < tanks->len; i++)
	{
		LrgAirSample air;

		(void) lrg_air_tank_component_get_content (g_ptr_array_index (tanks, i), &air);
		(void) bound_air (&air);
		put_thing (out, names, lrg_component_get_entity (g_ptr_array_index (tanks, i)), 't');
		put_double (out, air.pressure);
		put_float (out, air.temperature);
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
			put_float (out, air.content[k]);
	}
	for (i = 0; i < charges->len; i++)
	{
		gboolean gone;
		gdouble  left;

		_lrg_air_charge_component_get_state (g_ptr_array_index (charges, i), &gone, &left);
		put_thing (out, names, lrg_component_get_entity (g_ptr_array_index (charges, i)), 'c');
		put_u8 (out, gone);
	}
	for (i = 0; i < guns->len; i++)
	{
		AirGunState gun;

		_lrg_air_gun_component_get_state (g_ptr_array_index (guns, i), &gun);
		put_thing (out, names, lrg_component_get_entity (g_ptr_array_index (guns, i)), 'g');
		put_u32 (out, gun.rounds);
		put_u32 (out, gun.count);
		put_u32 (out, gun.first);
		put_u64 (out, gun.luck);
	}

	for (i = 0; i < hulls->len; i++)
	{
		g_autoptr(GBytes) state = lrg_hull_component_make_state (g_ptr_array_index (hulls, i));

		if (state == NULL)
			state = g_bytes_new (NULL, 0);
		put_thing (out, names, lrg_component_get_entity (g_ptr_array_index (hulls, i)), 'h');
		put_bytes (out, state);
	}

	/* valves, fans and taps: as events */
	i = out->len;
	put_u32 (out, 0);
	for (s = 0; s < G_N_ELEMENTS (switches); s++)
	{
		g_autoptr(GPtrArray) list = lrg_world3d_get_components_of_type (self->world, switches[s].type ());

		for (k = 0; k < list->len; k++, n++)
		{
			LrgEntity3D *entity = lrg_component_get_entity (g_ptr_array_index (list, k));

			put_text (out, lrg_entity3d_ensure_guid (entity));
			put_text (out, _lrg_air_names_get (names, entity));
			put_u8 (out, (guint8) s);
			put_float (out, read_switch (g_ptr_array_index (list, k), s));
		}
	}
	n = GUINT32_TO_LE (n);
	memcpy (out->data + i, &n, 4);

	liquids = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_LIQUID_COMPONENT);
	put_u32 (out, all ? liquids->len + 1u : 0u);
	for (i = 0; all && i < liquids->len; i++)
	{
		LrgLiquidFlow    *liquid = lrg_liquid_component_get_flow (g_ptr_array_index (liquids, i));
		g_autofree gchar *text = liquid != NULL ? _lrg_liquid_flow_to_text (liquid) : NULL;

		LrgEntity3D      *entity = lrg_component_get_entity (g_ptr_array_index (liquids, i));

		put_text (out, lrg_entity3d_ensure_guid (entity));
		put_text (out, _lrg_air_names_get (names, entity));
		put_text (out, text);
	}
	if (all)
	{
		/* by the places of the rooms that were sent */
		g_autofree gchar *walls = _lrg_air_flow_read_walls (flow != NULL ? lrg_air_flow_component_get_flow (flow) : NULL,
		                                                   (const gfloat *) (gpointer) rooms->data, rooms->len / AIR_ROOM_FLOATS);

		put_text (out, WALLS);
		put_text (out, WALLS);
		put_text (out, walls);
	}
	return g_byte_array_free_to_bytes (out);
}

/* ==========================================================================
 * A guest
 * ========================================================================== */

gboolean
_lrg_air_net_is_guest (LrgWorld3D *world)
{
	LrgAirNet *self = net_of (world);

	return self != NULL && !self->host;
}

/* When something of the host's time happens here. */
static gdouble
time_here (LrgAirNet *self,
           gdouble    time)
{
	return self->shared_clock ? time : time + self->offset + self->delay;
}

/* What is over for so long that nobody will take it: the thing is not here, is
 * switched off, or is broken already.  It would be looked through with each step
 * for ever, and keep states from putting that thing right. */
static void
forget_old (LrgAirNet *self)
{
	const gdouble now = lrg_world3d_get_fixed_time (self->world);
	GList        *l;
	GList        *next;

	for (l = self->events.head; l != NULL; l = next)
	{
		next = l->next;
		if (time_here (self, ((const Event *) l->data)->time) >= now - LONGEST)
			continue;
		event_free (l->data);
		g_queue_delete_link (&self->events, l);
	}
}

/* The first event of @kind for @entity before @until, taken from the queue. */
static Event *
next_event (LrgWorld3D  *world,
            LrgEntity3D *entity,
            EventKind    kind,
            gdouble      until)
{
	LrgAirNet  *self = net_of (world);
	const gchar *guid;
	g_autoptr(AirNames) names = NULL;
	GList      *l;

	if (self == NULL || self->host || g_queue_is_empty (&self->events))
		return NULL;
	forget_old (self);
	guid = lrg_entity3d_get_guid (entity);
	for (l = self->events.head; l != NULL; l = l->next)
	{
		Event *e = l->data;

		if (e->kind != kind || time_here (self, e->time) >= until)
			continue;
		if (e->here != NULL)
		{
			if (g_strcmp0 (guid, e->here) != 0)
				continue;
		}
		/* it came before the thing did */
		else if (g_strcmp0 (guid, e->guid) != 0)
		{
			/* the GUID is of another thing here, or of none: then the name counts */
			if (lrg_world3d_find_by_guid (world, e->guid) != NULL)
				continue;
			if (names == NULL)
				names = _lrg_air_names_new (world);
			if (g_strcmp0 (_lrg_air_names_get (names, entity), e->name) != 0)
				continue;
		}
		g_queue_delete_link (&self->events, l);
		/* never in the past: that has been heard */
		e->time = MAX (time_here (self, e->time), lrg_world3d_get_fixed_time (world));
		return e;
	}
	return NULL;
}

gboolean
_lrg_air_net_next_shot (LrgWorld3D  *world,
                        LrgEntity3D *gun,
                        gdouble      until,
                        AirNetShot  *out)
{
	Event *e = next_event (world, gun, EVENT_SHOT, until);

	if (e == NULL)
		return FALSE;
	*out = e->shot;
	out->time = e->time;
	event_free (e);
	return TRUE;
}

gboolean
_lrg_air_net_next_blast (LrgWorld3D  *world,
                         LrgEntity3D *charge,
                         gdouble      until,
                         gdouble     *out_time)
{
	Event *e = next_event (world, charge, EVENT_BLAST, until);

	if (e == NULL)
		return FALSE;
	*out_time = e->time;
	event_free (e);
	return TRUE;
}

gboolean
_lrg_air_net_next_pane (LrgWorld3D  *world,
                        LrgEntity3D *pane,
                        gdouble      until,
                        AirNetPane  *out)
{
	Event *e = next_event (world, pane, EVENT_PANE, until);

	if (e == NULL)
		return FALSE;
	*out = e->pane;
	out->time = e->time;
	event_free (e);
	return TRUE;
}

gboolean
_lrg_air_net_next_hull (LrgWorld3D    *world,
                        LrgEntity3D   *hull,
                        gdouble        until,
                        GBytes       **out_state,
                        LrgHullEvent  *out)
{
	Event *e = next_event (world, hull, EVENT_HULL, until);

	if (e == NULL)
		return FALSE;
	*out_state = g_steal_pointer (&e->state);
	*out = e->hull;
	event_free (e);
	return TRUE;
}

static void
apply_switch (LrgAirNet   *self,
              AirNames    *names,
              const gchar *guid,
              const gchar *name,
              guint        which,
              gfloat       value)
{
	LrgEntity3D  *entity = _lrg_air_names_find (names, self->world, guid, name);
	LrgComponent *c = entity != NULL ? lrg_entity3d_get_component (entity, switches[which].type ()) : NULL;

	if (c == NULL || read_switch (c, which) == value)
		return;
	if (switches[which].is_float)
	{
		const GParamSpecFloat *range = G_PARAM_SPEC_FLOAT (g_object_class_find_property (G_OBJECT_GET_CLASS (c), switches[which].name));

		g_object_set (c, switches[which].name, CLAMP (value, range->minimum, range->maximum), NULL);
	}
	else
		g_object_set (c, switches[which].name, value > 0.5f, NULL);
}

static void
apply_weather (LrgAirNet     *self,
               const gdouble *w,
               gdouble        host_time)
{
	LrgAirFlowComponent *flow = lrg_air_flow_component_find (self->world);
	LrgAirComponent     *air = lrg_air_component_find (self->world);
	gdouble              drift[3];
	gdouble              ahead;
	const gdouble        angle = w[1] * G_PI / 180.0;
	const gfloat         speed = (gfloat) CLAMP (w[0], 0.0, 150.0);
	const gfloat         kelvin = (gfloat) CLAMP (w[3], 50.0, 2000.0);
	const gfloat         humid = (gfloat) CLAMP (w[4], 0.0, 1.0);
	const guint          seed = (guint) CLAMP (w[5], 0.0, 4294967295.0);

	if (flow == NULL)
		return;
	/* the one that made the other keeps it in step */
	if (air != NULL && lrg_air_component_get_flow_component (air) == flow)
		g_object_set (air, "wind-speed", speed, "wind-heading", (gfloat) CLAMP (w[1], -36000.0, 36000.0), "temperature", kelvin,
		              "humidity", humid, "seed", seed, NULL);
	g_object_set (flow, "wind-speed", speed, "wind-heading", (gfloat) CLAMP (w[1], -36000.0, 36000.0), "turbulence",
	              (gfloat) CLAMP (w[2], 0.0, 3.0), "temperature", kelvin, "humidity", humid, "seed", seed, NULL);
	if (lrg_air_flow_component_get_flow (flow) == NULL)
		return;
	/* the gusts have been going on since, or are still to come */
	ahead = lrg_world3d_get_fixed_time (self->world) - time_here (self, host_time);
	memcpy (drift, w + 6, sizeof drift);
	_lrg_air_wind_drift (drift, angle, speed, ahead);
	_lrg_air_wind_set_drift (lrg_air_flow_get_wind (lrg_air_flow_component_get_flow (flow)), drift);
}

/* Whether something the host said of it has still to happen here. */
static gboolean
is_awaited (LrgAirNet   *self,
            EventKind    kind,
            const gchar *guid)
{
	GList *l;

	for (l = self->events.head; l != NULL; l = l->next)
		if (((const Event *) l->data)->kind == kind && strcmp (((const Event *) l->data)->guid, guid) == 0)
			return TRUE;
	return FALSE;
}

static void
apply_things (LrgAirNet *self,
              AirNames  *names,
              GArray    *things)
{
	guint i;

	for (i = 0; i < things->len; i++)
	{
		const Thing  *t = &g_array_index (things, Thing, i);
		LrgEntity3D  *entity = _lrg_air_names_find (names, self->world, t->guid, t->name);
		LrgComponent *c;

		if (entity == NULL)
			continue;
		if (t->kind == 'p' && (c = lrg_entity3d_get_component (entity, LRG_TYPE_AIR_PANE_COMPONENT)) != NULL)
		{
			if (!is_awaited (self, EVENT_PANE, t->guid))
				_lrg_air_pane_component_set_broken (LRG_AIR_PANE_COMPONENT (c), t->gone);
		}
		else if (t->kind == 't' && (c = lrg_entity3d_get_component (entity, LRG_TYPE_AIR_TANK_COMPONENT)) != NULL)
			_lrg_air_tank_component_set_content (LRG_AIR_TANK_COMPONENT (c), &t->air);
		else if (t->kind == 'c' && (c = lrg_entity3d_get_component (entity, LRG_TYPE_AIR_CHARGE_COMPONENT)) != NULL)
		{
			gboolean gone;
			gdouble  left;

			_lrg_air_charge_component_get_state (LRG_AIR_CHARGE_COMPONENT (c), &gone, &left);
			/* its wave may still be under way */
			if (gone != t->gone && !is_awaited (self, EVENT_BLAST, t->guid))
				_lrg_air_charge_component_set_state (LRG_AIR_CHARGE_COMPONENT (c), t->gone, -1.0);
		}
		else if (t->kind == 'g' && (c = lrg_entity3d_get_component (entity, LRG_TYPE_AIR_GUN_COMPONENT)) != NULL
		         && !is_awaited (self, EVENT_SHOT, t->guid))
			_lrg_air_gun_component_set_state (LRG_AIR_GUN_COMPONENT (c), &t->gun);
		else if (t->kind == 'h' && (c = lrg_entity3d_get_component (entity, LRG_TYPE_HULL_COMPONENT)) != NULL
		         && g_bytes_get_size (t->state) > 0 && !is_awaited (self, EVENT_HULL, t->guid))
			(void) lrg_hull_component_apply_state (LRG_HULL_COMPONENT (c), t->state);
	}
}

/* @out_other: one of the air, but of a build that says other things. */
static gboolean
is_message (Reader   *in,
            guint8   *out_kind,
            gdouble  *out_time,
            gboolean *out_other)
{
	const guint32 magic = get_u32 (in);
	const guint32 version = get_u32 (in);
	const guint   species = get_u8 (in);
	const guint   n_switches = get_u8 (in);
	const guint   n_weather = get_u8 (in);

	*out_kind = get_u8 (in);
	*out_other = !in->bad && magic == MAGIC
	             && (version != (*out_kind == 3 ? VERSION_THINGS : VERSION) || species != LRG_AIR_N_SPECIES || n_switches != G_N_ELEMENTS (switches) || n_weather != N_WEATHER);
	*out_time = get_double (in);
	return !in->bad && !*out_other && magic == MAGIC && *out_kind >= 1 && *out_kind <= 3 && !bound (out_time, -MOST_TIME, MOST_TIME);
}

/* How this clock lies against the host's: the quickest message says it best.  It
 * may drift a little, and the host's may stand still, in a pause or because a
 * frame took too long: then the messages of some seconds are all later than the
 * quickest one was, and the quickest of those counts. */
static void
compare_clocks (LrgAirNet *self,
                gdouble    time)
{
	const gdouble here = lrg_world3d_get_fixed_time (self->world);
	const gdouble now = here - time;
	gdouble       least;

	if (!self->has_offset || time < self->heard - BEGUN_ANEW)
	{
		self->offset = self->least[0] = self->least[1] = now;
		self->window = here;
		self->heard = time;
		self->has_offset = TRUE;
		return;
	}
	if (here - self->window >= WINDOW)
	{
		/* nothing for longer than two of them: what was then says nothing now */
		self->least[1] = here - self->window < 2.0 * WINDOW ? self->least[0] : now;
		self->least[0] = now;
		self->window = here;
	}
	self->least[0] = MIN (self->least[0], now);
	least = MIN (self->least[0], self->least[1]);
	/* a second in twenty minutes: far more than clocks do */
	self->offset = MIN (self->offset + 1e-3 * CLAMP (time - self->heard, 0.0, 60.0), now);
	/* less than that is how messages come, and @delay is for it */
	if (least > self->offset + MAX (0.5 * self->delay, 0.02))
		self->offset = least;
	self->heard = MAX (self->heard, time);
}

static gboolean
apply_events (LrgAirNet *self,
              Reader    *in,
              gdouble    time)
{
	const guint          n = get_u32 (in);
	g_autoptr(GPtrArray) list = g_ptr_array_new_with_free_func ((GDestroyNotify) event_free);
	g_autoptr(AirNames)  names = NULL;
	guint                i;

	for (i = 0; i < n && !in->bad; i++)
	{
		Event *e = get_event (in);

		in->bad = in->bad || e->time > time + MOST_AHEAD;
		g_ptr_array_add (list, e);
	}
	if (in->bad || in->left > 0)
		return FALSE;
	compare_clocks (self, time);
	forget_old (self);
	names = _lrg_air_names_new (self->world);
	for (i = 0; i < list->len; i++)
	{
		Event *e = g_ptr_array_index (list, i);

		/* nobody hears a valve turn: these are at once */
		if (e->kind == EVENT_SWITCH)
			apply_switch (self, names, e->guid, e->name, e->which, e->value);
		else if (e->kind == EVENT_WEATHER)
			apply_weather (self, e->weather, time);
		else
		{
			LrgEntity3D *entity = _lrg_air_names_find (names, self->world, e->guid, e->name);

			/* once, and not in each step of each thing that asks */
			if (entity != NULL)
				e->here = g_strdup (lrg_entity3d_ensure_guid (entity));
			g_queue_push_tail (&self->events, e);
			g_ptr_array_index (list, i) = NULL;
			if (g_queue_get_length (&self->events) > MOST_WAIT)
				event_free (g_queue_pop_head (&self->events));
		}
	}
	return TRUE;
}

static gboolean
apply_state (LrgAirNet *self,
             Reader    *in,
             gdouble    time)
{
	const gboolean       has_weather = get_u8 (in) != 0;
	gdouble              weather[N_WEATHER];
	g_autoptr(GArray)    rooms = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)    things = g_array_new (FALSE, TRUE, sizeof (Thing));
	g_autoptr(GPtrArray) set = g_ptr_array_new_with_free_func ((GDestroyNotify) event_free);
	g_autoptr(GPtrArray) liquids = g_ptr_array_new_with_free_func (g_free);
	g_autoptr(AirNames)  names = NULL;
	LrgAirFlowComponent *flow;
	gboolean             late;
	guint                n;
	guint                i;
	guint                k;

	g_array_set_clear_func (things, thing_clear);
	for (k = 0; k < N_WEATHER; k++)
		weather[k] = get_double (in);
	in->bad = bound_weather (weather) || in->bad;
	n = get_u32 (in);
	for (i = 0; i < n && !in->bad; i++)
	{
		gfloat v[AIR_ROOM_FLOATS];

		for (k = 0; k < AIR_ROOM_FLOATS; k++)
			v[k] = get_float (in);
		in->bad = bound_room (v) || in->bad;
		g_array_append_vals (rooms, v, AIR_ROOM_FLOATS);
	}
	n = get_u32 (in);
	for (i = 0; i < n && !in->bad; i++)
	{
		Thing t;

		memset (&t, 0, sizeof t);
		t.kind = get_u8 (in);
		t.guid = get_text (in);
		t.name = get_text (in);
		if (t.kind == 'p' || t.kind == 'c')
			t.gone = get_u8 (in) != 0;
		else if (t.kind == 't')
		{
			t.air.pressure = get_double (in);
			t.air.temperature = get_float (in);
			for (k = 0; k < LRG_AIR_N_SPECIES; k++)
				t.air.content[k] = get_float (in);
			in->bad = bound_air (&t.air) || in->bad;
			for (k = 0; k < LRG_AIR_N_SPECIES; k++)
				t.air.density += t.air.content[k];
		}
		else if (t.kind == 'g')
		{
			t.gun.rounds = get_u32 (in);
			t.gun.count = get_u32 (in);
			t.gun.first = get_u32 (in);
			t.gun.luck = get_u64 (in);
		}
		else if (t.kind == 'h')
			t.state = get_bytes (in);
		else
			in->bad = TRUE;
		g_array_append_val (things, t);
	}
	n = get_u32 (in);
	for (i = 0; i < n && !in->bad; i++)
	{
		Event *e = g_new0 (Event, 1);

		e->kind = EVENT_SWITCH;
		e->guid = get_text (in);
		e->name = get_text (in);
		e->which = get_u8 (in);
		e->value = get_float (in);
		in->bad = bound_event (e) || in->bad || e->which >= G_N_ELEMENTS (switches);
		g_ptr_array_add (set, e);
	}
	n = get_u32 (in);
	/* three texts each: GUID, name, and what lies on its floors; or WALLS twice, and those */
	for (i = 0; i < n && !in->bad; i++)
		for (k = 0; k < 3; k++)
			g_ptr_array_add (liquids, get_text (in));
	if (in->bad || in->left > 0)
		return FALSE;

	/* States may overtake each other, and events overtake them: what has happened
	 * since is not taken back.  The first one tells of all that was before. */
	late = self->has_state && time < self->heard && time >= self->heard - BEGUN_ANEW;
	compare_clocks (self, time);
	forget_old (self);
	if (late)
		return TRUE;
	self->has_state = TRUE;
	names = _lrg_air_names_new (self->world);
	if (has_weather)
		apply_weather (self, weather, time);
	for (i = 0; i < set->len; i++)
	{
		const Event *e = g_ptr_array_index (set, i);

		apply_switch (self, names, e->guid, e->name, e->which, e->value);
	}
	apply_things (self, names, things);
	flow = lrg_air_flow_component_find (self->world);
	if (flow != NULL && lrg_air_flow_component_get_flow (flow) != NULL)
		_lrg_air_flow_write_rooms (lrg_air_flow_component_get_flow (flow), (const gfloat *) (gpointer) rooms->data,
		                           rooms->len / AIR_ROOM_FLOATS);
	for (i = 0; i + 2u < liquids->len; i += 3u)
	{
		const gchar  *guid = g_ptr_array_index (liquids, i);
		const gchar  *text = g_ptr_array_index (liquids, i + 2u);
		LrgEntity3D  *entity;
		LrgComponent *liquid;

		if (strcmp (guid, WALLS) == 0)
		{
			_lrg_air_flow_write_walls (flow != NULL ? lrg_air_flow_component_get_flow (flow) : NULL, (const gfloat *) (gpointer) rooms->data,
			                           rooms->len / AIR_ROOM_FLOATS, text);
			continue;
		}
		entity = _lrg_air_names_find (names, self->world, guid, g_ptr_array_index (liquids, i + 1u));
		liquid = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_LIQUID_COMPONENT) : NULL;
		if (liquid != NULL && *text != '\0')
			_lrg_liquid_component_restore (liquid, text);
	}
	return TRUE;
}

gboolean
lrg_air_net_apply (LrgAirNet  *self,
                   GBytes     *message,
                   GError    **error)
{
	Reader   in;
	guint8   kind;
	gdouble  time;
	gboolean good;
	gboolean other;

	g_return_val_if_fail (LRG_IS_AIR_NET (self) && message != NULL, FALSE);
	g_return_val_if_fail (!self->host, FALSE);

	if (self->world == NULL)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_CLOSED, "The level is gone");
		return FALSE;
	}
	in.data = g_bytes_get_data (message, &in.left);
	in.bad = FALSE;
	good = is_message (&in, &kind, &time, &other);
	if (other)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
		             "That is a message of the air from another version of the game; this one speaks version %u", VERSION);
		return FALSE;
	}
	if (good && kind == 3 && self->things == NULL)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "That is of feet, guns and fires, and \"things\" is off here");
		return FALSE;
	}
	if (good && kind == 3)
	{
		good = _lrg_air_net_things_take (self->things, self->world, in.data, in.left, time);
		if (good)
			compare_clocks (self, time);
	}
	else if (good)
		good = kind == 1 ? apply_events (self, &in, time) : apply_state (self, &in, time);
	if (!good)
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "That is no message of the air, or a damaged one");
	return good;
}

/* ==========================================================================
 * Things
 * ========================================================================== */

AirNetThings *
_lrg_air_net_get_things (LrgWorld3D *world)
{
	LrgAirNet *self = net_of (world);

	return self != NULL ? self->things : NULL;
}

gdouble
_lrg_air_net_time_here (LrgAirNet *self,
                        gdouble    host_time)
{
	return time_here (self, host_time);
}

gdouble
_lrg_air_net_time_apart (LrgAirNet *self,
                         gdouble    host_time)
{
	return self->shared_clock ? 0.0 : lrg_world3d_get_fixed_time (self->world) - host_time;
}

static GPtrArray *
pack_things (LrgAirNet *self,
             gboolean   states,
             gboolean   all,
             guint      most)
{
	GByteArray       *head;
	g_autoptr(GBytes) bytes = NULL;

	if (self->world == NULL)
		return NULL;
	head = g_byte_array_new ();
	put_head (head, 3, lrg_world3d_get_fixed_time (self->world));
	bytes = g_byte_array_free_to_bytes (head);
	return _lrg_air_net_things_pack (self->things, self->world, bytes, states, all, most);
}

GPtrArray *
lrg_air_net_take_things (LrgAirNet *self,
                         guint      most)
{
	g_return_val_if_fail (LRG_IS_AIR_NET (self), NULL);
	g_return_val_if_fail (self->host && self->things != NULL && most >= LRG_AIR_NET_LEAST, NULL);
	return pack_things (self, FALSE, FALSE, most);
}

GPtrArray *
lrg_air_net_make_things (LrgAirNet *self,
                         gboolean   all,
                         guint      most)
{
	g_return_val_if_fail (LRG_IS_AIR_NET (self), NULL);
	g_return_val_if_fail (self->host && self->things != NULL && most >= LRG_AIR_NET_LEAST, NULL);
	return pack_things (self, TRUE, all != FALSE, most);
}

gboolean
lrg_air_net_needs_things (LrgAirNet *self)
{
	g_return_val_if_fail (LRG_IS_AIR_NET (self), FALSE);
	return !self->host && self->things != NULL && _lrg_air_net_things_need (self->things);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_air_net_dispose (GObject *object)
{
	LrgAirNet *self = LRG_AIR_NET (object);

	if (self->world != NULL && net_of (self->world) == self)
		g_object_set_data (G_OBJECT (self->world), NET_KEY, NULL);
	g_clear_weak_pointer (&self->world);
	g_queue_clear_full (&self->events, (GDestroyNotify) event_free);
	g_clear_pointer (&self->things, _lrg_air_net_things_free);
	G_OBJECT_CLASS (lrg_air_net_parent_class)->dispose (object);
}

static void
lrg_air_net_finalize (GObject *object)
{
	g_hash_table_unref (LRG_AIR_NET (object)->known);
	G_OBJECT_CLASS (lrg_air_net_parent_class)->finalize (object);
}

static void
lrg_air_net_get_property (GObject    *object,
                          guint       prop_id,
                          GValue     *value,
                          GParamSpec *pspec)
{
	LrgAirNet *self = LRG_AIR_NET (object);

	switch (prop_id)
	{
	case PROP_DELAY:        g_value_set_double (value, self->delay); break;
	case PROP_SHARED_CLOCK: g_value_set_boolean (value, self->shared_clock); break;
	case PROP_THINGS:       g_value_set_boolean (value, self->things != NULL); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_net_set_property (GObject      *object,
                          guint         prop_id,
                          const GValue *value,
                          GParamSpec   *pspec)
{
	LrgAirNet *self = LRG_AIR_NET (object);

	switch (prop_id)
	{
	case PROP_DELAY:        self->delay = g_value_get_double (value); break;
	case PROP_SHARED_CLOCK: self->shared_clock = g_value_get_boolean (value); break;
	case PROP_THINGS:
		if (g_value_get_boolean (value) && self->things == NULL)
			self->things = _lrg_air_net_things_new (self);
		else if (!g_value_get_boolean (value))
			g_clear_pointer (&self->things, _lrg_air_net_things_free);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_net_class_init (LrgAirNetClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_air_net_dispose;
	object_class->finalize = lrg_air_net_finalize;
	object_class->get_property = lrg_air_net_get_property;
	object_class->set_property = lrg_air_net_set_property;

	/**
	 * LrgAirNet:delay:
	 *
	 * Seconds a guest waits with what happened, so that shots keep their distance
	 * from each other although messages take now more, now less time.
	 *
	 * Since: 0.36
	 */
	properties[PROP_DELAY] = g_param_spec_double ("delay", NULL, "Seconds a guest waits", 0.0, 10.0, 0.05, rw);

	/**
	 * LrgAirNet:shared-clock:
	 *
	 * For games that step all machines by one clock: things then happen at the fixed
	 * time they had on the host, whatever #LrgAirNet:delay is.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SHARED_CLOCK] = g_param_spec_boolean ("shared-clock", NULL, "One fixed clock for all", FALSE, rw);

	/**
	 * LrgAirNet:things:
	 *
	 * Whether feet, guns, fires and smoke are told of as well, with lrg_air_net_take_things() and
	 * lrg_air_net_make_things(): `walker3d`, `firearm3d`, `flame3d`, `smoke3d`, `sprayer3d`,
	 * `grenade3d`, `blowout3d`, #LrgSmokeVeil and #LrgOpenAir.  Set it on both sides before the
	 * first step.  On a guest guns, feet and grenades then wait for the host's word.  Off, all of
	 * it is as if it were not there.
	 *
	 * Since: 0.56
	 */
	properties[PROP_THINGS] = g_param_spec_boolean ("things", NULL, "Whether feet, guns, fires and smoke are told of", FALSE, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_air_net_init (LrgAirNet *self)
{
	self->delay = 0.05;
	self->known = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	g_queue_init (&self->events);
}

LrgAirNet *
lrg_air_net_new (LrgWorld3D *world,
                 gboolean    host)
{
	LrgAirNet *self;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	g_return_val_if_fail (net_of (world) == NULL, NULL);

	self = g_object_new (LRG_TYPE_AIR_NET, NULL);
	self->host = host != FALSE;
	g_set_weak_pointer (&self->world, world);
	g_object_set_data (G_OBJECT (world), NET_KEY, self);
	return self;
}

gboolean
lrg_air_net_is_host (LrgAirNet *self)
{
	g_return_val_if_fail (LRG_IS_AIR_NET (self), FALSE);
	return self->host;
}
