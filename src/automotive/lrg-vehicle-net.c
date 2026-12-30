/* lrg-vehicle-net.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The vehicles of a server.
 *
 * What is said to a viewer is kept until it is known to have arrived: a page has a number, the
 * viewer tells which ones it has, and what a page carried counts as known then.  A record that
 * is known and has not changed is not sent again.
 *
 * The driver of a vehicle gets the exact numbers of its body, with a sum over all of its state
 * and the tick of the input that made it.  Where the sum is the same there is nothing to put
 * right.  Where it is not, the client may ask for the whole state, which goes in parts.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../net/lrg-squeeze-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-vehicle-net.h"
#include "lrg-vehicle-net-private.h"

#define KEPT_PAGES   (64u)
#define SLOW_EVERY   (10u)     /* ticks between looks at what changes seldom */
#define MOST_WAITING (8u)      /* inputs: with more than that one is passed over */
#define LET_GO       (30u)     /* ticks without an input until the pedals are up */
#define WHOLE_EVERY  (30u)     /* ticks from one whole state to the next */
#define WHOLE_AGAIN  (20u)     /* ticks until parts that did not arrive go once more */
#define WHOLE_OLD    (90u)     /* ticks; the client has forgotten by then what it did after it */
#define WHOLE_PARTS  (32u)
#define LEAST_BUDGET (160u)
#define STAYS        (1.1)     /* a vehicle leaves only beyond this much of the radius */

typedef struct
{
	guint                     id;
	LrgMotorVehicleComponent *component;
	gboolean                  seen;        /* it has been on a body */
	gdouble                   at[3];
	GByteArray               *fast;
	GByteArray               *slow;
	guint32                   fast_is;     /* counts up with each other record */
	guint32                   slow_is;
	guint32                   whole_tick;  /* the state below is of this tick */
	GBytes                   *whole;
} Vehicle;

/* what a viewer knows of one vehicle */
typedef struct
{
	guint    id;
	guint32  sent;                         /* tick, 0: never */
	guint32  slow_sent;
	guint32  fast_known;
	guint32  slow_known;
	gboolean leaves;                       /* it is to be told that it is gone */
} View;

typedef struct
{
	guint    id;
	guint32  fast;                         /* 0: not in there */
	guint32  slow;
	gboolean gone;
} Said;

typedef struct
{
	guint32  number;                       /* 0: none */
	GArray  *said;                         /* Said */
} Page;

typedef struct
{
	guint         id;
	GArray       *views;                   /* View, by id */
	Page          pages[KEPT_PAGES];
	guint32       number;                  /* of the last page */
	guint32       told;                    /* tick that the own vehicle was told of last */

	guint         drives;
	LrgMotorInput inputs[LRG_VEHICLE_WIRE_AHEAD];
	guint32       ticks[LRG_VEHICLE_WIRE_AHEAD];   /* which each of those is of, 0: none */
	guint32       newest;
	guint32       last;                    /* the tick that was driven last */
	LrgMotorInput holds;
	guint         waited;                  /* steps without an input */

	gboolean      wants;                   /* the whole state */
	GByteArray   *whole;                   /* squeezed, on its way */
	gsize         whole_size;
	guint32       whole_input;             /* the tick of the driver that it is of */
	guint32       whole_begun;
	guint32       whole_got;               /* a bit for each part */
	guint32       whole_said[WHOLE_PARTS]; /* tick, 0: never */
	guint         whole_part;              /* bytes of each */
	gboolean      whole_ever;
} Viewer;

struct _LrgVehicleNet
{
	GObject    parent_instance;
	GPtrArray *vehicles;                   /* Vehicle, by id */
	GPtrArray *viewers;                    /* Viewer, by id */
	guint32    tick;
	guint64    n_pages;
	guint64    n_records;
	guint64    n_states;
};

G_DEFINE_FINAL_TYPE (LrgVehicleNet, lrg_vehicle_net, G_TYPE_OBJECT)

/* ------------------------------------------------------------- who there is ---- */

static void
vehicle_free (gpointer data)
{
	Vehicle *self = (Vehicle *) data;

	g_clear_object (&self->component);
	g_clear_pointer (&self->fast, g_byte_array_unref);
	g_clear_pointer (&self->slow, g_byte_array_unref);
	g_clear_pointer (&self->whole, g_bytes_unref);
	g_free (self);
}

static void
viewer_free (gpointer data)
{
	Viewer *self = (Viewer *) data;
	guint   i;

	g_array_unref (self->views);
	for (i = 0; i < KEPT_PAGES; i++)
		g_clear_pointer (&self->pages[i].said, g_array_unref);
	g_clear_pointer (&self->whole, g_byte_array_unref);
	g_free (self);
}

/* Where @id is in a list that is sorted by its first member, or where it belongs. */
static guint
place_of (GPtrArray *list,
          guint      id,
          gboolean  *there)
{
	guint low = 0, high = list->len;

	while (low < high)
	{
		const guint middle = (low + high) / 2u;

		if (*(const guint *) g_ptr_array_index (list, middle) < id)
			low = middle + 1u;
		else
			high = middle;
	}
	*there = low < list->len && *(const guint *) g_ptr_array_index (list, low) == id;
	return low;
}

G_STATIC_ASSERT (G_STRUCT_OFFSET (Vehicle, id) == 0 && G_STRUCT_OFFSET (Viewer, id) == 0);

static Vehicle *
find_vehicle (LrgVehicleNet *self,
              guint          id)
{
	gboolean    there;
	const guint at = place_of (self->vehicles, id, &there);

	return there ? (Vehicle *) g_ptr_array_index (self->vehicles, at) : NULL;
}

static Viewer *
find_viewer (LrgVehicleNet *self,
             guint          id,
             gboolean       make)
{
	gboolean    there;
	const guint at = place_of (self->viewers, id, &there);
	Viewer     *viewer;

	if (there)
		return (Viewer *) g_ptr_array_index (self->viewers, at);
	if (!make)
		return NULL;
	viewer = g_new0 (Viewer, 1);
	viewer->id = id;
	viewer->views = g_array_new (FALSE, TRUE, sizeof (View));
	lrg_motor_input_init (&viewer->holds);
	g_ptr_array_insert (self->viewers, (gint) at, viewer);
	return viewer;
}

static View *
find_view (Viewer *viewer,
           guint   id,
           gboolean make)
{
	guint low = 0, high = viewer->views->len;
	View  fresh;

	while (low < high)
	{
		const guint middle = (low + high) / 2u;

		if (g_array_index (viewer->views, View, middle).id < id)
			low = middle + 1u;
		else
			high = middle;
	}
	if (low < viewer->views->len && g_array_index (viewer->views, View, low).id == id)
		return &g_array_index (viewer->views, View, low);
	if (!make)
		return NULL;
	memset (&fresh, 0, sizeof fresh);
	fresh.id = id;
	g_array_insert_val (viewer->views, low, fresh);
	return &g_array_index (viewer->views, View, low);
}

static void
stop_driving (Viewer *viewer)
{
	viewer->drives = 0;
	memset (viewer->ticks, 0, sizeof viewer->ticks);
	viewer->newest = viewer->last = viewer->told = 0;
	viewer->waited = 0;
	viewer->wants = FALSE;
	g_clear_pointer (&viewer->whole, g_byte_array_unref);
	lrg_motor_input_init (&viewer->holds);
}

gboolean
lrg_vehicle_net_add (LrgVehicleNet            *self,
                     guint                     id,
                     LrgMotorVehicleComponent *vehicle)
{
	Vehicle *is;
	gboolean there;
	guint    at;

	g_return_val_if_fail (LRG_IS_VEHICLE_NET (self), FALSE);
	g_return_val_if_fail (id != 0, FALSE);
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (vehicle), FALSE);

	at = place_of (self->vehicles, id, &there);
	if (there)
		return FALSE;
	is = g_new0 (Vehicle, 1);
	is->id = id;
	is->component = (LrgMotorVehicleComponent *) g_object_ref (vehicle);
	is->fast = g_byte_array_new ();
	is->slow = g_byte_array_new ();
	g_ptr_array_insert (self->vehicles, (gint) at, is);
	return TRUE;
}

gboolean
lrg_vehicle_net_remove (LrgVehicleNet *self,
                        guint          id)
{
	gboolean there;
	guint    at, i;

	g_return_val_if_fail (LRG_IS_VEHICLE_NET (self), FALSE);

	at = place_of (self->vehicles, id, &there);
	if (!there)
		return FALSE;
	g_ptr_array_remove_index (self->vehicles, at);
	for (i = 0; i < self->viewers->len; i++)
	{
		Viewer *viewer = (Viewer *) g_ptr_array_index (self->viewers, i);
		View   *view = find_view (viewer, id, FALSE);

		if (viewer->drives == id)
			stop_driving (viewer);
		if (view != NULL)
			view->leaves = TRUE;
	}
	return TRUE;
}

gboolean
lrg_vehicle_net_set_driver (LrgVehicleNet *self,
                            guint          viewer,
                            guint          id)
{
	Viewer *is;
	guint   i;

	g_return_val_if_fail (LRG_IS_VEHICLE_NET (self), FALSE);

	if (id != 0 && find_vehicle (self, id) == NULL)
		return FALSE;
	is = find_viewer (self, viewer, id != 0);
	if (is == NULL || is->drives == id)
		return TRUE;
	for (i = 0; i < self->viewers->len && id != 0; i++)
	{
		Viewer *other = (Viewer *) g_ptr_array_index (self->viewers, i);

		if (other->drives == id)
			stop_driving (other);
	}
	stop_driving (is);
	is->drives = id;
	return TRUE;
}

guint
lrg_vehicle_net_get_driven (LrgVehicleNet *self,
                            guint          viewer)
{
	Viewer *is;

	g_return_val_if_fail (LRG_IS_VEHICLE_NET (self), 0);

	is = find_viewer (self, viewer, FALSE);
	return is != NULL ? is->drives : 0;
}

void
lrg_vehicle_net_forget (LrgVehicleNet *self,
                        guint          viewer)
{
	gboolean there;
	guint    at;

	g_return_if_fail (LRG_IS_VEHICLE_NET (self));

	at = place_of (self->viewers, viewer, &there);
	if (there)
		g_ptr_array_remove_index (self->viewers, at);
}

/* ------------------------------------------------------------------- a step ---- */

/* What this driver does in the next step.  Inputs come a little ahead, and in bursts. */
static void
next_input (Viewer *viewer)
{
	guint32 next = viewer->last + 1u;
	guint   i;

	if (viewer->newest > viewer->last)
	{
		/* too many wait: a lag that would never go again, or somebody who sends more than one
		 * for each step.  One is passed over. */
		if (viewer->newest - viewer->last > MOST_WAITING)
			next++;
		for (i = 0; i < LRG_VEHICLE_WIRE_AHEAD && next <= viewer->newest; i++, next++)
		{
			const guint slot = next % LRG_VEHICLE_WIRE_AHEAD;

			/* one that never came: each report has the ones before it too, so it will not */
			if (viewer->ticks[slot] != next)
				continue;
			viewer->holds = viewer->inputs[slot];
			viewer->last = next;
			viewer->waited = 0;
			return;
		}
	}
	if (++viewer->waited == LET_GO)
	{
		viewer->holds.controls.throttle = 0.0;
		viewer->holds.controls.brake = 0.0;
		viewer->holds.controls.starter = FALSE;
		viewer->holds.horn = FALSE;
	}
}

void
lrg_vehicle_net_begin_step (LrgVehicleNet *self)
{
	guint i;

	g_return_if_fail (LRG_IS_VEHICLE_NET (self));

	for (i = 0; i < self->viewers->len; i++)
	{
		Viewer  *viewer = (Viewer *) g_ptr_array_index (self->viewers, i);
		Vehicle *vehicle = viewer->drives != 0 ? find_vehicle (self, viewer->drives) : NULL;

		if (vehicle == NULL)
			continue;
		next_input (viewer);
		/* before the first input the car stays as it is */
		if (viewer->last != 0)
			lrg_motor_input_apply (&viewer->holds, vehicle->component);
	}
}

/* Another record counts up; the same one is known where it was known. */
static void
renew (GByteArray **is,
       GByteArray  *now,
       guint32     *count)
{
	if (*count != 0 && (*is)->len == now->len && memcmp ((*is)->data, now->data, now->len) == 0)
	{
		g_byte_array_unref (now);
		return;
	}
	g_byte_array_unref (*is);
	*is = now;
	(*count)++;
}

void
lrg_vehicle_net_end_step (LrgVehicleNet *self)
{
	guint i;

	g_return_if_fail (LRG_IS_VEHICLE_NET (self));

	self->tick++;
	for (i = 0; i < self->vehicles->len; i++)
	{
		Vehicle        *vehicle = (Vehicle *) g_ptr_array_index (self->vehicles, i);
		LrgVehicleShown shown;
		LrgVehicleSlow  slow;
		GByteArray     *now;

		if (!_lrg_motor_vehicle_component_look_at (vehicle->component, &shown))
			continue;
		memcpy (vehicle->at, shown.at, sizeof vehicle->at);
		now = g_byte_array_new ();
		_lrg_vehicle_shown_write (&shown, now);
		renew (&vehicle->fast, now, &vehicle->fast_is);
		/* a few each tick, and one that is new at once */
		if ((vehicle->slow_is == 0 || (self->tick + vehicle->id) % SLOW_EVERY == 0) && _lrg_motor_vehicle_component_get_slow (vehicle->component, &slow))
		{
			now = g_byte_array_new ();
			_lrg_vehicle_slow_write (&slow, now);
			renew (&vehicle->slow, now, &vehicle->slow_is);
		}
		vehicle->seen = TRUE;
	}
}

guint32
lrg_vehicle_net_get_tick (LrgVehicleNet *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_NET (self), 0);
	return self->tick;
}

/* ---------------------------------------------------------------- a report ---- */

/* A page has arrived: what it carried is known, unless something newer is. */
static void
arrived (Viewer  *viewer,
         guint32  number)
{
	Page *page = &viewer->pages[number % KEPT_PAGES];
	guint i;

	if (number == 0 || page->number != number)
		return;
	for (i = 0; i < page->said->len; i++)
	{
		const Said *said = &g_array_index (page->said, Said, i);
		View       *view = find_view (viewer, said->id, FALSE);

		if (view == NULL)
			continue;
		if (said->gone && view->leaves)
		{
			g_array_remove_index (viewer->views, (guint) (view - (View *) (gpointer) viewer->views->data));
			continue;
		}
		view->fast_known = MAX (view->fast_known, said->fast);
		view->slow_known = MAX (view->slow_known, said->slow);
	}
	page->number = 0;
}

gboolean
lrg_vehicle_net_take_report (LrgVehicleNet  *self,
                             guint           viewer,
                             GBytes         *report,
                             GError        **error)
{
	LrgVehicleReader in;
	Viewer          *is;
	LrgMotorInput    inputs[LRG_VEHICLE_WIRE_INPUTS];
	guint32          number, before, whole, got, first;
	guint8           kind, flags;
	guint            n = 0, n_runs, i, k;

	g_return_val_if_fail (LRG_IS_VEHICLE_NET (self), FALSE);
	g_return_val_if_fail (report != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!_lrg_vehicle_wire_check (report, &kind, error))
		return FALSE;
	_lrg_vehicle_reader_init (&in, report);
	number = (guint32) _lrg_vehicle_reader_get (&in, 4);
	before = (guint32) _lrg_vehicle_reader_get (&in, 4);
	flags = (guint8) _lrg_vehicle_reader_get (&in, 1);
	whole = got = 0;
	if ((flags & 2u) != 0)
	{
		whole = (guint32) _lrg_vehicle_reader_get (&in, 4);
		got = (guint32) _lrg_vehicle_reader_get (&in, 4);
	}
	first = (guint32) _lrg_vehicle_reader_get (&in, 4);
	n_runs = (guint) _lrg_vehicle_reader_get (&in, 1);
	in.bad = in.bad || kind != LRG_VEHICLE_WIRE_REPORT || (flags & ~3u) != 0 || (n_runs > 0 && first == 0);
	for (i = 0; i < n_runs && !in.bad; i++)
	{
		const guint   long_is = (guint) _lrg_vehicle_reader_get (&in, 1);
		guint8        data[LRG_MOTOR_INPUT_SIZE];
		LrgMotorInput input;

		for (k = 0; k < sizeof data; k++)
			data[k] = (guint8) _lrg_vehicle_reader_get (&in, 1);
		if (in.bad || long_is == 0 || long_is > LRG_VEHICLE_WIRE_INPUTS - n || !lrg_motor_input_unpack (&input, data))
		{
			in.bad = TRUE;
			break;
		}
		for (k = 0; k < long_is; k++)
			inputs[n++] = input;
	}
	is = find_viewer (self, viewer, FALSE);
	/* nobody has seen a page that was not made, and time does not run out in a game */
	if (in.bad || in.at != in.size || number > (is != NULL ? is->number : 0) || first > G_MAXUINT32 - 2u * LRG_VEHICLE_WIRE_AHEAD)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "This is no report of a player");
		return FALSE;
	}
	if (is == NULL)
		return TRUE;

	arrived (is, number);
	for (i = 0; i < 32u && i + 1u < number; i++)
		if ((before >> i & 1u) != 0)
			arrived (is, number - 1u - i);

	if (is->whole != NULL && whole == is->whole_input)
		is->whole_got |= got;
	/* one that is on its way is what was asked for */
	is->wants = (flags & 1u) != 0;
	if (is->whole != NULL && (!is->wants || self->tick - is->whole_begun > WHOLE_OLD))
		g_clear_pointer (&is->whole, g_byte_array_unref);

	if (is->drives == 0 || n == 0)
		return TRUE;
	/* the first ever, or the first after a gap that no report bridges */
	if (is->last == 0 || first > is->last + LRG_VEHICLE_WIRE_AHEAD)
	{
		memset (is->ticks, 0, sizeof is->ticks);
		is->last = first - 1u;
		is->newest = first - 1u;
	}
	for (i = 0; i < n; i++)
	{
		const guint32 tick = first + i;

		if (tick <= is->last || tick > is->last + LRG_VEHICLE_WIRE_AHEAD)
			continue;
		is->inputs[tick % LRG_VEHICLE_WIRE_AHEAD] = inputs[i];
		is->ticks[tick % LRG_VEHICLE_WIRE_AHEAD] = tick;
		is->newest = MAX (is->newest, tick);
	}
	return TRUE;
}

/* ------------------------------------------------------------------ a page ---- */

/* All of a vehicle as it is after this step. */
static GBytes *
whole_of (LrgVehicleNet *self,
          Vehicle       *vehicle)
{
	if (vehicle->whole == NULL || vehicle->whole_tick != self->tick)
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (vehicle->component), buffer);
		g_clear_pointer (&vehicle->whole, g_bytes_unref);
		vehicle->whole = lrg_state_buffer_to_bytes (buffer);
		vehicle->whole_tick = self->tick;
	}
	return vehicle->whole;
}

static void
put_own (LrgVehicleNet *self,
         Viewer        *viewer,
         Vehicle       *vehicle,
         GByteArray    *out)
{
	GBytes       *whole = whole_of (self, vehicle);
	gsize         size = 0;
	gconstpointer data = g_bytes_get_data (whole, &size);
	LrgBodyState  body;
	guint         i;

	memset (&body, 0, sizeof body);
	(void) _lrg_motor_vehicle_component_get_body (vehicle->component, &body);
	_lrg_vehicle_wire_put_count (out, vehicle->id);
	_lrg_vehicle_wire_put (out, viewer->last, 4);
	_lrg_vehicle_wire_put (out, (body.sleeping ? 1u : 0u) | (body.frozen ? 2u : 0u), 1);
	_lrg_vehicle_wire_put_count (out, body.quiet);
	for (i = 0; i < G_N_ELEMENTS (body.numbers); i++)
	{
		guint32 bits;

		memcpy (&bits, &body.numbers[i], sizeof bits);
		_lrg_vehicle_wire_put (out, bits, 4);
	}
	_lrg_vehicle_wire_put (out, lrg_state_hash_data ((const guint8 *) data, size, 0) & G_MAXUINT32, 4);
}

typedef struct
{
	Vehicle *vehicle;     /* NULL: it is gone */
	guint    id;
	gdouble  first;       /* the larger, the sooner */
} Wish;

static gint
by_need (gconstpointer a,
         gconstpointer b)
{
	const Wish *one = (const Wish *) a, *two = (const Wish *) b;

	if (one->first != two->first)
		return one->first > two->first ? -1 : 1;
	return one->id < two->id ? -1 : one->id > two->id ? 1 : 0;
}

/* A part of the whole state, if one is wanted and due. */
static GBytes *
build_part (LrgVehicleNet *self,
            Viewer        *viewer,
            Vehicle       *vehicle,
            guint          budget)
{
	const guint room = budget - 32u;
	guint       n, i, part = G_MAXUINT;
	GByteArray *out;

	if (viewer->whole == NULL)
	{
		GBytes       *whole;
		gconstpointer data;

		if (!viewer->wants || viewer->last == 0 || (viewer->whole_ever && self->tick - viewer->whole_begun < WHOLE_EVERY))
			return NULL;
		whole = whole_of (self, vehicle);
		data = g_bytes_get_data (whole, &viewer->whole_size);
		viewer->whole = _lrg_squeeze ((const guint8 *) data, viewer->whole_size);
		if (viewer->whole_size > LRG_VEHICLE_WIRE_BIGGEST || viewer->whole->len > room * WHOLE_PARTS)
		{
			/* no car is that large; with such a budget it cannot be done */
			g_clear_pointer (&viewer->whole, g_byte_array_unref);
			return NULL;
		}
		viewer->whole_part = room;
		viewer->whole_input = viewer->last;
		viewer->whole_begun = self->tick;
		viewer->whole_got = 0;
		viewer->whole_ever = TRUE;
		memset (viewer->whole_said, 0, sizeof viewer->whole_said);
		self->n_states++;
	}
	if (viewer->whole_part > room)
		return NULL;
	n = (viewer->whole->len + viewer->whole_part - 1u) / viewer->whole_part;
	for (i = 0; i < n && part == G_MAXUINT; i++)
		if ((viewer->whole_got >> i & 1u) == 0 && (viewer->whole_said[i] == 0 || self->tick - viewer->whole_said[i] >= WHOLE_AGAIN))
			part = i;
	if (part == G_MAXUINT)
		return NULL;
	viewer->whole_said[part] = self->tick;
	out = g_byte_array_new ();
	_lrg_vehicle_wire_begin (out, LRG_VEHICLE_WIRE_WHOLE);
	_lrg_vehicle_wire_put_count (out, vehicle->id);
	_lrg_vehicle_wire_put (out, viewer->whole_input, 4);
	_lrg_vehicle_wire_put (out, viewer->whole_size, 4);
	_lrg_vehicle_wire_put (out, viewer->whole->len, 4);
	_lrg_vehicle_wire_put (out, viewer->whole_part, 2);
	_lrg_vehicle_wire_put (out, part, 1);
	g_byte_array_append (out, viewer->whole->data + part * viewer->whole_part, MIN (viewer->whole_part, viewer->whole->len - part * viewer->whole_part));
	return g_byte_array_free_to_bytes (out);
}

/* Which vehicles this viewer is to hear of, the most urgent first. */
static GArray *
list_wishes (LrgVehicleNet *self,
             Viewer        *viewer,
             const gdouble *from,
             gdouble        radius)
{
	GArray *wishes = g_array_new (FALSE, FALSE, sizeof (Wish));
	guint   i;

	for (i = 0; i < self->vehicles->len; i++)
	{
		Vehicle *vehicle = (Vehicle *) g_ptr_array_index (self->vehicles, i);
		View    *view;
		gdouble  away = 0.0;
		guint    k;
		Wish     wish;

		if (!vehicle->seen)
			continue;
		for (k = 0; k < 3; k++)
			away += (vehicle->at[k] - from[k]) * (vehicle->at[k] - from[k]);
		away = sqrt (away);
		view = find_view (viewer, vehicle->id, FALSE);
		/* the own one is always there */
		if (vehicle->id != viewer->drives && !(away <= radius * (view != NULL && !view->leaves ? STAYS : 1.0)))
		{
			if (view != NULL)
				view->leaves = TRUE;
			continue;
		}
		if (view == NULL)
			view = find_view (viewer, vehicle->id, TRUE);
		else if (view->leaves)
		{
			/* it comes back before it was gone: as new */
			memset (view, 0, sizeof *view);
			view->id = vehicle->id;
		}
		if (vehicle->id == viewer->drives || view->sent == self->tick)
			continue;
		if (view->fast_known == vehicle->fast_is && view->slow_known == vehicle->slow_is)
			continue;
		wish.vehicle = vehicle;
		wish.id = vehicle->id;
		wish.first = (view->sent == 0 ? 60.0 : MIN ((gdouble) (self->tick - view->sent), 600.0)) / (1.0 + away / 50.0);
		g_array_append_val (wishes, wish);
	}
	for (i = 0; i < viewer->views->len; i++)
	{
		const View *view = &g_array_index (viewer->views, View, i);
		Wish        wish;

		if (!view->leaves || view->sent == self->tick)
			continue;
		wish.vehicle = NULL;
		wish.id = view->id;
		/* it costs three bytes */
		wish.first = 1e9;
		g_array_append_val (wishes, wish);
	}
	g_array_sort (wishes, by_need);
	return wishes;
}

GBytes *
lrg_vehicle_net_build_page (LrgVehicleNet *self,
                            guint          viewer,
                            gdouble        x,
                            gdouble        y,
                            gdouble        z,
                            gdouble        radius,
                            guint          budget,
                            gboolean      *more)
{
	const gdouble      from[3] = { x, y, z };
	g_autoptr(GArray)  wishes = NULL;
	Viewer            *is;
	Vehicle           *own;
	GByteArray        *out;
	Page              *page;
	gboolean           left = FALSE;
	guint              n = 0, n_at, i;

	g_return_val_if_fail (LRG_IS_VEHICLE_NET (self), NULL);
	g_return_val_if_fail (budget >= LEAST_BUDGET, NULL);

	is = find_viewer (self, viewer, TRUE);
	own = is->drives != 0 ? find_vehicle (self, is->drives) : NULL;
	budget = MIN (budget, 60000u);
	/* the second message of a tick is a part of a state, if one goes */
	if (own != NULL && own->seen && is->told == self->tick)
	{
		GBytes *part = build_part (self, is, own, budget);

		if (part != NULL)
		{
			self->n_pages++;
			if (more != NULL)
				*more = TRUE;
			return part;
		}
	}

	wishes = list_wishes (self, is, from, radius);
	page = &is->pages[++is->number % KEPT_PAGES];
	page->number = is->number;
	if (page->said == NULL)
		page->said = g_array_new (FALSE, FALSE, sizeof (Said));
	g_array_set_size (page->said, 0);

	out = g_byte_array_new ();
	_lrg_vehicle_wire_begin (out, LRG_VEHICLE_WIRE_PAGE);
	_lrg_vehicle_wire_put (out, is->number, 4);
	_lrg_vehicle_wire_put (out, self->tick, 4);
	if (own != NULL && own->seen && is->last != 0 && is->told != self->tick)
	{
		_lrg_vehicle_wire_put (out, 1, 1);
		put_own (self, is, own, out);
		left = is->wants || is->whole != NULL;
	}
	else if (own != NULL)
	{
		/* it drives, but there is nothing new to say of that */
		_lrg_vehicle_wire_put (out, 2, 1);
		_lrg_vehicle_wire_put_count (out, own->id);
	}
	else
		_lrg_vehicle_wire_put (out, 0, 1);
	is->told = self->tick;
	n_at = out->len;
	_lrg_vehicle_wire_put (out, 0, 1);

	for (i = 0; i < wishes->len; i++)
	{
		const Wish *wish = &g_array_index (wishes, Wish, i);
		View       *view = find_view (is, wish->id, FALSE);
		Said        said;
		gboolean    fast, slow;

		memset (&said, 0, sizeof said);
		said.id = wish->id;
		if (n == 255u || out->len + 6u > budget)
		{
			left = TRUE;
			break;
		}
		if (wish->vehicle == NULL)
		{
			_lrg_vehicle_wire_put_count (out, wish->id);
			_lrg_vehicle_wire_put (out, 4, 1);
			view->sent = self->tick;
			said.gone = TRUE;
			g_array_append_val (page->said, said);
			n++;
			continue;
		}
		fast = view->fast_known != wish->vehicle->fast_is && out->len + 6u + wish->vehicle->fast->len <= budget;
		/* what changes seldom is not said again before it can have been heard of */
		slow = view->slow_known != wish->vehicle->slow_is && (view->slow_sent == 0 || self->tick - view->slow_sent >= SLOW_EVERY) &&
		       out->len + 6u + (fast ? wish->vehicle->fast->len : 0) + wish->vehicle->slow->len <= budget;
		if (!fast && !slow)
		{
			left |= view->fast_known != wish->vehicle->fast_is;
			continue;
		}
		_lrg_vehicle_wire_put_count (out, wish->id);
		_lrg_vehicle_wire_put (out, (fast ? 1u : 0u) | (slow ? 2u : 0u), 1);
		if (fast)
		{
			g_byte_array_append (out, wish->vehicle->fast->data, wish->vehicle->fast->len);
			said.fast = wish->vehicle->fast_is;
			view->sent = self->tick;
		}
		if (slow)
		{
			g_byte_array_append (out, wish->vehicle->slow->data, wish->vehicle->slow->len);
			said.slow = wish->vehicle->slow_is;
			view->slow_sent = self->tick;
		}
		g_array_append_val (page->said, said);
		n++;
	}
	out->data[n_at] = (guint8) n;
	self->n_pages++;
	self->n_records += n;
	if (more != NULL)
		*more = left;
	return g_byte_array_free_to_bytes (out);
}

void
lrg_vehicle_net_get_counters (LrgVehicleNet *self,
                              guint64       *pages,
                              guint64       *records,
                              guint64       *states)
{
	g_return_if_fail (LRG_IS_VEHICLE_NET (self));

	if (pages != NULL)
		*pages = self->n_pages;
	if (records != NULL)
		*records = self->n_records;
	if (states != NULL)
		*states = self->n_states;
}

/* --------------------------------------------------------------- the object ---- */

static void
lrg_vehicle_net_finalize (GObject *object)
{
	LrgVehicleNet *self = LRG_VEHICLE_NET (object);

	g_clear_pointer (&self->vehicles, g_ptr_array_unref);
	g_clear_pointer (&self->viewers, g_ptr_array_unref);

	G_OBJECT_CLASS (lrg_vehicle_net_parent_class)->finalize (object);
}

static void
lrg_vehicle_net_class_init (LrgVehicleNetClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_vehicle_net_finalize;
}

static void
lrg_vehicle_net_init (LrgVehicleNet *self)
{
	self->vehicles = g_ptr_array_new_with_free_func (vehicle_free);
	self->viewers = g_ptr_array_new_with_free_func (viewer_free);
}

LrgVehicleNet *
lrg_vehicle_net_new (void)
{
	return (LrgVehicleNet *) g_object_new (LRG_TYPE_VEHICLE_NET, NULL);
}
