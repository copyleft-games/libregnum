/* lrg-trail.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A ring of prints.  Who looks for some looks through all of them, which for 4096 takes some
 * microseconds, and nobody does so more than a few times a second.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-replay.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-fight-private.h"
#include "lrg-trail.h"

#define VERSION 1u
#define FAINT   0.08        /* nobody sees less */

struct _LrgTrail
{
	GObject        parent_instance;

	LrgTrailPrint *prints;
	guint          n;
	guint          next;     /* where the next one goes */
	guint32        number;
};

static void lrg_trail_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTrail, lrg_trail, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_trail_stateful_init))

static gboolean
is_print (const LrgTrailPrint *print)
{
	return print->who != 0 && isfinite (print->at[0] + print->at[1] + print->at[2] + print->way + print->time) && print->clear > 0.0 && print->clear <= 1.0 && print->fades > 0.0
	       && isfinite (print->fades);
}

void
lrg_trail_print_init (LrgTrailPrint *self,
                      guint32        who,
                      guint32        sole,
                      const gdouble *at,
                      gdouble        time)
{
	g_return_if_fail (self != NULL && at != NULL);
	memset (self, 0, sizeof *self);
	self->who = who;
	self->sole = sole;
	memcpy (self->at, at, sizeof self->at);
	self->clear = 1.0;
	self->fades = 3600.0;
	self->time = time;
}

guint32
lrg_trail_add (LrgTrail            *self,
               const LrgTrailPrint *print)
{
	g_return_val_if_fail (LRG_IS_TRAIL (self) && print != NULL, 0);
	if (!is_print (print))
		return 0;
	self->prints[self->next] = *print;
	self->prints[self->next].number = ++self->number;
	self->next = (self->next + 1u) % LRG_TRAIL_MOST;
	self->n = MIN (self->n + 1u, LRG_TRAIL_MOST);
	return self->number;
}

gdouble
lrg_trail_get_clearness (const LrgTrailPrint *print,
                         gdouble              now)
{
	g_return_val_if_fail (print != NULL, 0.0);
	return print->clear * lrg_det_exp (-0.6931471805599453 * MAX (now - print->time, 0.0) / print->fades);
}

static gboolean
is_seen (const LrgTrailPrint *print,
         const gdouble       *at,
         gdouble              reach,
         gdouble              now)
{
	gdouble square = 0.0, clear;
	guint   k;

	for (k = 0; k < 3; k++)
		square += (print->at[k] - at[k]) * (print->at[k] - at[k]);
	if (square > reach * reach)
		return FALSE;
	clear = lrg_trail_get_clearness (print, now);
	return clear > FAINT && square <= clear * clear * reach * reach;
}

gboolean
lrg_trail_find (LrgTrail      *self,
                const gdouble *at,
                gdouble        reach,
                gdouble        now,
                LrgTrailFunc   wanted,
                gpointer       user_data,
                LrgTrailPrint *out)
{
	const LrgTrailPrint *best = NULL;
	guint                i;

	g_return_val_if_fail (LRG_IS_TRAIL (self) && at != NULL && out != NULL, FALSE);
	for (i = 0; i < self->n; i++)
	{
		const LrgTrailPrint *one = &self->prints[i];

		if ((best != NULL && one->number < best->number) || !is_seen (one, at, reach, now) || (wanted != NULL && !wanted (one, user_data)))
			continue;
		best = one;
	}
	if (best == NULL)
		return FALSE;
	*out = *best;
	return TRUE;
}

gboolean
lrg_trail_follow (LrgTrail            *self,
                  const LrgTrailPrint *print,
                  gdouble              reach,
                  gdouble              now,
                  LrgTrailFunc         wanted,
                  gpointer             user_data,
                  LrgTrailPrint       *out)
{
	const LrgTrailPrint *best = NULL;
	guint                i;

	g_return_val_if_fail (LRG_IS_TRAIL (self) && print != NULL && out != NULL, FALSE);
	for (i = 0; i < self->n; i++)
	{
		const LrgTrailPrint *one = &self->prints[i];

		if (one->number <= print->number || one->sole != print->sole || (best != NULL && one->number < best->number) || !is_seen (one, print->at, reach, now) || (wanted != NULL && !wanted (one, user_data)))
			continue;
		best = one;
	}
	if (best == NULL)
		return FALSE;
	*out = *best;
	return TRUE;
}

guint
lrg_trail_get_count (LrgTrail *self)
{
	g_return_val_if_fail (LRG_IS_TRAIL (self), 0);
	return self->n;
}

const LrgTrailPrint *
_lrg_trail_peek (LrgTrail *self,
                 guint     index)
{
	return index < self->n ? &self->prints[(self->next + LRG_TRAIL_MOST - self->n + index) % LRG_TRAIL_MOST] : NULL;
}

LrgTrail *
lrg_trail_of (LrgWorld3D *world)
{
	LrgTrail *self;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	self = g_object_get_data (G_OBJECT (world), "lrg-trail");
	if (self == NULL)
	{
		self = lrg_trail_new ();
		g_object_set_data_full (G_OBJECT (world), "lrg-trail", self, g_object_unref);
	}
	return self;
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

static const gchar *
get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "trail";
}

static void
save_state (LrgSimStateful *stateful,
            LrgStateBuffer *buffer)
{
	LrgTrail *self = LRG_TRAIL (stateful);
	guint     i, k;

	lrg_state_buffer_write_uint32 (buffer, VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->n);
	lrg_state_buffer_write_uint32 (buffer, self->number);
	/* the oldest first */
	for (i = 0; i < self->n; i++)
	{
		const LrgTrailPrint *one = &self->prints[(self->next + LRG_TRAIL_MOST - self->n + i) % LRG_TRAIL_MOST];

		lrg_state_buffer_write_uint32 (buffer, one->number);
		lrg_state_buffer_write_uint32 (buffer, one->who);
		lrg_state_buffer_write_uint32 (buffer, one->sole);
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_double (buffer, one->at[k]);
		lrg_state_buffer_write_double (buffer, one->way);
		lrg_state_buffer_write_double (buffer, one->clear);
		lrg_state_buffer_write_double (buffer, one->fades);
		lrg_state_buffer_write_double (buffer, one->time);
	}
}

static gboolean
load_state (LrgSimStateful  *stateful,
            LrgStateBuffer  *buffer,
            GError         **error)
{
	LrgTrail                 *self = LRG_TRAIL (stateful);
	const guint32             version = lrg_state_buffer_read_uint32 (buffer);
	const guint32             n = lrg_state_buffer_read_uint32 (buffer);
	const guint32             number = lrg_state_buffer_read_uint32 (buffer);
	g_autofree LrgTrailPrint *prints = g_new0 (LrgTrailPrint, LRG_TRAIL_MOST);
	gboolean                  good = version == VERSION && n <= LRG_TRAIL_MOST;
	guint32                   before = 0;
	guint                     i, k;

	for (i = 0; good && i < n; i++)
	{
		LrgTrailPrint *one = &prints[i];

		one->number = lrg_state_buffer_read_uint32 (buffer);
		one->who = lrg_state_buffer_read_uint32 (buffer);
		one->sole = lrg_state_buffer_read_uint32 (buffer);
		for (k = 0; k < 3; k++)
			one->at[k] = lrg_state_buffer_read_double (buffer);
		one->way = lrg_state_buffer_read_double (buffer);
		one->clear = lrg_state_buffer_read_double (buffer);
		one->fades = lrg_state_buffer_read_double (buffer);
		one->time = lrg_state_buffer_read_double (buffer);
		good = is_print (one) && one->number > before && one->number <= number;
		before = one->number;
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!good)
	{
		g_set_error (error, LRG_REPLAY_ERROR, version == VERSION ? LRG_REPLAY_ERROR_PARSE : LRG_REPLAY_ERROR_VERSION, "this is no state of a trail");
		return FALSE;
	}
	g_free (self->prints);
	self->prints = g_steal_pointer (&prints);
	self->n = n;
	self->next = n % LRG_TRAIL_MOST;
	self->number = number;
	return TRUE;
}

static void
lrg_trail_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = get_state_id;
	iface->save_state = save_state;
	iface->load_state = load_state;
}

static void
lrg_trail_finalize (GObject *object)
{
	g_free (LRG_TRAIL (object)->prints);
	G_OBJECT_CLASS (lrg_trail_parent_class)->finalize (object);
}

static void
lrg_trail_class_init (LrgTrailClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_trail_finalize;
}

static void
lrg_trail_init (LrgTrail *self)
{
	self->prints = g_new0 (LrgTrailPrint, LRG_TRAIL_MOST);
}

LrgTrail *
lrg_trail_new (void)
{
	return g_object_new (LRG_TYPE_TRAIL, NULL);
}
