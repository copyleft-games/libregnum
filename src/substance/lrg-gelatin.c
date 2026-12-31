/* lrg-gelatin.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How a bullet is slowed, turns, opens and breaks is the law of lrg-anatomy.c.  What is
 * here: the energy that it leaves on each centimetre pushes the block apart until its
 * elasticity has taken that up, and lets it fall shut again.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-anatomy.h"
#include "lrg-failure-private.h"
#include "lrg-flight-private.h"
#include "lrg-gelatin.h"

/* m that a hollow is wide for 3 kJ on each metre, and how it goes with that.  Fitted to what is
 * told of Fackler's blocks: some 8 cm across for hollow points of pistols, 12 to 15 for 5.56 mm
 * that breaks.  By energy alone (Harvey) it would be the square root, and rifles twice as wide. */
#define WIDE     (0.038)
#define WIDE_AT  (3000.0)
#define POWER    (0.35)
#define SLOW     (60.0)      /* m/s at which it only cuts, and nothing is thrown aside; a guess */
#define SPRINGS  (5.0e5)     /* Pa with which it closes again: a hollow of 6 cm opens within some 2.5 ms and is shut again after 5 */
#define DENSITY  (1030.0)    /* kg/m3 */
#define STEP     (5e-3)      /* m */
#define FALLS    (0.9)       /* how fast the swinging dies: a guess after high speed films, that show two or three */
#define SWINGS   (7.0)       /* times that it opens, after which nothing is seen any more */
#define MOST     (400u)      /* tracks */
#define PIECES   (14u)       /* that one bullet breaks into, at the most */
#define LEAD     (11000.0)   /* kg/m3 of a piece */

typedef struct
{
	LrgGelatinTrack is;
	GArray         *samples;     /* LrgGelatinSample */
} Track;

struct _LrgGelatin
{
	GObject  parent_instance;
	gdouble  half[3];
	GArray  *tracks;             /* Track */
};

static void lrg_gelatin_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgGelatin, lrg_gelatin, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_gelatin_stateful_init))

/* ==========================================================================
 * Shooting
 * ========================================================================== */

/* m along @way until it is in the block, and out of it; FALSE when it misses */
static gboolean
cross (LrgGelatin    *self,
       const gdouble *from,
       const gdouble *way,
       gdouble       *in,
       gdouble       *out)
{
	guint k;

	*in = 0.0;
	*out = G_MAXDOUBLE;
	for (k = 0; k < 3; k++)
	{
		gdouble a, b;

		if (fabs (way[k]) < 1e-12)
		{
			if (fabs (from[k]) > self->half[k])
				return FALSE;
			continue;
		}
		a = (-self->half[k] - from[k]) / way[k];
		b = (self->half[k] - from[k]) / way[k];
		*in = MAX (*in, MIN (a, b));
		*out = MIN (*out, MAX (a, b));
	}
	return *out > *in + 1e-6;
}

/* The block is pulled along by its neighbours: a hollow has no steps.  Notes the widest place. */
static void
smooth (GArray          *samples,
        LrgGelatinTrack *is)
{
	guint i, turn;

	for (turn = 0; turn < 5u; turn++)
	{
		gdouble before = samples->len > 0 ? g_array_index (samples, LrgGelatinSample, 0).hollow : 0.0;

		for (i = 0; i < samples->len; i++)
		{
			LrgGelatinSample *here = &g_array_index (samples, LrgGelatinSample, i);
			const gdouble     own = here->hollow;
			const gdouble     after = i + 1u < samples->len ? g_array_index (samples, LrgGelatinSample, i + 1u).hollow : own;

			here->hollow = 0.25 * before + 0.5 * own + 0.25 * after;
			before = own;
		}
	}
	for (i = 0; i < samples->len; i++)
	{
		const LrgGelatinSample *here = &g_array_index (samples, LrgGelatinSample, i);

		if (here->hollow > is->widest)
		{
			is->widest = here->hollow;
			is->widest_at = here->depth;
		}
	}
}

/* One body through the block.  @broke: kg that came off it, at @broke_at m, with @broke_speed. */
static gint
go_through (LrgGelatin       *self,
            LrgWoundSettings *settings,
            const gdouble    *from,
            const gdouble    *way,
            gdouble           time,
            gboolean          piece,
            LrgLoad          *load,
            gdouble          *yaw,
            gdouble          *broke,
            gdouble          *broke_at,
            gdouble          *broke_speed)
{
	Track   one;
	gdouble in, out, s = 0.0, t = 0.0;
	guint   k;

	*broke = 0.0;
	if (self->tracks->len >= MOST || !cross (self, from, way, &in, &out))
		return -1;
	memset (&one, 0, sizeof one);
	for (k = 0; k < 3; k++)
	{
		one.is.from[k] = from[k] + in * way[k];
		one.is.way[k] = way[k];
	}
	one.is.time = time;
	one.is.piece = piece;
	one.is.speed_in = load->speed;
	one.is.diameter_in = load->diameter;
	one.samples = g_array_new (FALSE, FALSE, sizeof (LrgGelatinSample));
	while (load->speed > 0.0 && s < out - in - 1e-9)
	{
		LrgGelatinSample here;
		const gdouble    mass = load->mass;
		const gdouble    before = lrg_load_get_energy (load);
		const gdouble    speed = load->speed;
		const gdouble    step = MIN (STEP, out - in - s);
		const gdouble    went = lrg_load_go_through_tissue (load, settings, LRG_TISSUE_MUSCLE, step, yaw);

		if (!(went > 0.0))
			break;
		here.depth = s + 0.5 * went;
		here.speed = speed;
		/* what a piece takes along is not left here */
		here.energy = MAX (before - lrg_load_get_energy (load) - 0.5 * MAX (mass - load->mass, 0.0) * load->speed * load->speed, 0.0) / went;
		here.hollow = here.energy > 0.0 ? WIDE * lrg_det_exp (POWER * lrg_det_log (here.energy / WIDE_AT)) * CLAMP ((speed - SLOW) / 120.0, 0.0, 1.0) : 0.0;
		here.cut = 0.9 * sqrt (_lrg_flight_shown (load, MIN (*yaw, G_PI - *yaw)) / G_PI);
		/* it stops within a step, and that takes as long as the mean of its speeds says */
		here.time = t + 0.5 * went / speed;
		t += 2.0 * went / (speed + load->speed);
		here.diameter = load->diameter;
		here.length = load->length > 0.0 ? load->length : load->diameter;
		here.yaw = *yaw;
		g_array_append_val (one.samples, here);
		s += went;
		if (load->mass < mass && *broke <= 0.0)
		{
			*broke = mass - load->mass;
			*broke_at = s;
			*broke_speed = load->speed;
		}
		if (went < step - 1e-9)
			break;
	}
	smooth (one.samples, &one.is);
	one.is.depth = s;
	one.is.through = load->speed > 0.0;
	one.is.speed_out = load->speed;
	one.is.mass = load->mass;
	one.is.diameter = load->diameter;
	one.is.length = load->length > 0.0 ? load->length : load->diameter;
	one.is.yaw = *yaw;
	one.is.n_samples = one.samples->len;
	g_array_append_val (self->tracks, one);
	return (gint) self->tracks->len - 1;
}

gint
lrg_gelatin_shoot (LrgGelatin       *self,
                   LrgWoundSettings *settings,
                   const gdouble    *from,
                   const gdouble    *way,
                   gdouble           time,
                   LrgLoad          *load,
                   gdouble          *yaw)
{
	const gdouble length = way != NULL ? sqrt (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]) : 0.0;
	gdouble       own = 0.02;
	gdouble       d[3], at[3], side[3], up[3];
	gdouble       broke, broke_at = 0.0, broke_speed = 0.0, weights = 0.0;
	gdouble       weight[PIECES];
	guint64       luck;
	gint          track;
	guint         i, k, n;

	g_return_val_if_fail (LRG_IS_GELATIN (self), -1);
	g_return_val_if_fail (from != NULL && way != NULL && load != NULL, -1);

	if (load->kind != LRG_LOAD_PROJECTILE || !isfinite (length) || !(length > 1e-12) || !isfinite (from[0] + from[1] + from[2]) || !isfinite (time)
	    || !isfinite (load->speed) || !(load->speed > 0.0) || !(load->mass > 0.0) || !(load->diameter > 1e-6))
		return -1;
	for (k = 0; k < 3; k++)
		d[k] = way[k] / length;
	if (yaw == NULL)
		yaw = &own;
	luck = load->seed ^ 0x67656c6174696e65ull;
	track = go_through (self, settings, from, d, time, FALSE, load, yaw, &broke, &broke_at, &broke_speed);
	if (track < 0 || !(broke > 0.0))
		return track;

	/* what broke off flies on in a cone: some large pieces and many small ones */
	k = fabs (d[0]) < 0.6 ? 0u : 1u;
	{
		gdouble any[3] = { 0.0, 0.0, 0.0 };
		gdouble size;

		any[k] = 1.0;
		side[0] = d[1] * any[2] - d[2] * any[1];
		side[1] = d[2] * any[0] - d[0] * any[2];
		side[2] = d[0] * any[1] - d[1] * any[0];
		size = sqrt (side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
		for (k = 0; k < 3; k++)
			side[k] /= size;
		up[0] = d[1] * side[2] - d[2] * side[1];
		up[1] = d[2] * side[0] - d[0] * side[2];
		up[2] = d[0] * side[1] - d[1] * side[0];
	}
	for (k = 0; k < 3; k++)
		at[k] = g_array_index (self->tracks, Track, track).is.from[k] + broke_at * d[k];
	n = CLAMP ((guint) (broke / 6e-5), 3u, PIECES);
	for (i = 0; i < n; i++)
		weights += weight[i] = 1.0 / (1.0 + i);
	for (i = 0; i < n; i++)
	{
		const gdouble round = 2.0 * G_PI * failure_unit (&luck);
		const gdouble off = 0.15 + 0.45 * failure_unit (&luck);
		gdouble       there[3], turned = G_PI_2, none, none_at, none_speed;
		LrgLoad       bit;

		lrg_load_init_projectile (&bit, LRG_LOAD_NOSE_FLAT, broke * weight[i] / weights, 1.0, broke_speed * (0.75 + 0.25 * failure_unit (&luck)), 1e8);
		bit.diameter = bit.length = lrg_det_cbrt (bit.mass / (0.25 * G_PI * LEAD));
		for (k = 0; k < 3; k++)
			there[k] = lrg_det_cos (off) * d[k] + lrg_det_sin (off) * (lrg_det_cos (round) * side[k] + lrg_det_sin (round) * up[k]);
		(void) go_through (self, settings, at, there, time + broke_at / MAX (broke_speed, 1.0), TRUE, &bit, &turned, &none, &none_at, &none_speed);
	}
	return track;
}

/* ==========================================================================
 * Asking
 * ========================================================================== */

guint
lrg_gelatin_get_n_tracks (LrgGelatin *self)
{
	g_return_val_if_fail (LRG_IS_GELATIN (self), 0);
	return self->tracks->len;
}

gboolean
lrg_gelatin_get_track (LrgGelatin      *self,
                       guint            track,
                       LrgGelatinTrack *out)
{
	g_return_val_if_fail (LRG_IS_GELATIN (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	if (track >= self->tracks->len)
		return FALSE;
	*out = g_array_index (self->tracks, Track, track).is;
	return TRUE;
}

gboolean
lrg_gelatin_get_sample (LrgGelatin       *self,
                        guint             track,
                        guint             index,
                        LrgGelatinSample *out)
{
	g_return_val_if_fail (LRG_IS_GELATIN (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	if (track >= self->tracks->len || index >= g_array_index (self->tracks, Track, track).samples->len)
		return FALSE;
	*out = g_array_index (g_array_index (self->tracks, Track, track).samples, LrgGelatinSample, index);
	return TRUE;
}

/* s until a hollow of that radius is open: a mass that is pushed aside, on the spring of the block */
static gdouble
opening_time (gdouble hollow)
{
	return MAX (hollow, 1e-4) * 1.5 * sqrt (DENSITY / SPRINGS);
}

/* s that it took to its end */
static gdouble
last_time (const Track *track)
{
	return track->samples->len > 0 ? g_array_index (track->samples, LrgGelatinSample, track->samples->len - 1u).time : 0.0;
}

/* m that a hollow is wide at @age s after the bullet was there */
static gdouble
find_radius (const Track            *track,
             const LrgGelatinSample *sample,
             gdouble                 age)
{
	gdouble x;

	if (!(age > 0.0))
		return 0.0;
	/* all of it swings as one, as its widest part does */
	x = age / opening_time (track->is.widest);
	if (x > SWINGS)
		return 0.0;
	/* up as a sine, and each time it opens again it is smaller */
	return sample->hollow * fabs (lrg_det_sin (0.5 * G_PI * x)) * (x < 1.0 ? 1.0 : lrg_det_exp (-FALLS * (x - 1.0)));
}

/* s when the bullet was at a place */
static gdouble
arrival (const Track            *track,
         const LrgGelatinSample *sample)
{
	return track->is.time + sample->time;
}

gboolean
lrg_gelatin_get_bullet (LrgGelatin       *self,
                        guint             track,
                        gdouble           time,
                        LrgGelatinSample *out)
{
	const Track            *one;
	const LrgGelatinSample *a, *b;
	gdouble                 age, by;
	guint                   i;

	g_return_val_if_fail (LRG_IS_GELATIN (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	if (track >= self->tracks->len)
		return FALSE;
	one = &g_array_index (self->tracks, Track, track);
	age = time - one->is.time;
	if (one->samples->len == 0 || !(age >= 0.0))
		return FALSE;
	a = b = &g_array_index (one->samples, LrgGelatinSample, 0);
	for (i = 0; i < one->samples->len && b->time < age; i++)
	{
		a = b;
		b = &g_array_index (one->samples, LrgGelatinSample, i);
	}
	*out = *b;
	if (b->time < age)
	{
		/* past the last of them: it lies there, or is gone */
		const gdouble rest = (age - b->time) * b->speed;

		if (one->is.through && b->depth + rest > one->is.depth)
			return FALSE;
		out->depth = MIN (b->depth + rest, one->is.depth);
		out->speed = one->is.speed_out;
		out->yaw = one->is.yaw;
		out->diameter = one->is.diameter;
		out->length = one->is.length;
		return TRUE;
	}
	by = b->time > a->time ? (age - a->time) / (b->time - a->time) : 1.0;
	if (a == b)
	{
		/* not yet at the first one */
		out->depth = b->depth * age / MAX (b->time, 1e-12);
		out->yaw = MIN (b->yaw, 0.05);
		return TRUE;
	}
	out->depth = a->depth + by * (b->depth - a->depth);
	out->speed = a->speed + by * (b->speed - a->speed);
	out->diameter = a->diameter + by * (b->diameter - a->diameter);
	out->length = a->length + by * (b->length - a->length);
	out->yaw = a->yaw + by * (b->yaw - a->yaw);
	out->time = age;
	return TRUE;
}

gdouble
lrg_gelatin_get_hollow (LrgGelatin *self,
                        guint       track,
                        guint       index,
                        gdouble     time)
{
	const Track            *one;
	const LrgGelatinSample *sample;

	g_return_val_if_fail (LRG_IS_GELATIN (self), 0.0);
	if (track >= self->tracks->len)
		return 0.0;
	one = &g_array_index (self->tracks, Track, track);
	if (index >= one->samples->len)
		return 0.0;
	sample = &g_array_index (one->samples, LrgGelatinSample, index);
	return find_radius (one, sample, time - arrival (one, sample));
}

gboolean
lrg_gelatin_is_moving (LrgGelatin *self,
                       gdouble     time)
{
	guint i;

	g_return_val_if_fail (LRG_IS_GELATIN (self), FALSE);
	for (i = self->tracks->len; i > 0; i--)
	{
		const Track  *one = &g_array_index (self->tracks, Track, i - 1u);
		const gdouble ends = one->is.time + last_time (one) + SWINGS * opening_time (one->is.widest);

		if (time < ends)
			return TRUE;
	}
	return FALSE;
}

void
lrg_gelatin_displace (LrgGelatin *self,
                      gdouble     time,
                      gdouble    *point)
{
	guint i, k;

	g_return_if_fail (LRG_IS_GELATIN (self));
	g_return_if_fail (point != NULL);
	for (i = 0; i < self->tracks->len; i++)
	{
		const Track            *one = &g_array_index (self->tracks, Track, i);
		const LrgGelatinSample *near;
		gdouble                 along = 0.0, off[3], r = 0.0, wide, beyond;

		/* pieces make holes that are too small to be seen from outside */
		if (one->is.piece || one->samples->len == 0 || time > one->is.time + last_time (one) + SWINGS * opening_time (one->is.widest))
			continue;
		for (k = 0; k < 3; k++)
			along += (point[k] - one->is.from[k]) * one->is.way[k];
		for (k = 0; k < 3; k++)
		{
			off[k] = point[k] - one->is.from[k] - along * one->is.way[k];
			r += off[k] * off[k];
		}
		r = sqrt (r);
		beyond = MAX (MAX (-along, along - one->is.depth), 0.0);
		near = &g_array_index (one->samples, LrgGelatinSample, (guint) CLAMP (along / MAX (one->is.depth, 1e-9) * one->samples->len, 0.0, one->samples->len - 1.0));
		wide = find_radius (one, near, time - arrival (one, near)) * lrg_det_exp (-beyond / MAX (near->hollow, 0.01));
		if (!(wide > 0.0) || !(r > 1e-9))
			continue;
		/* a ring of radius r goes to sqrt (r^2 + R^2): no volume is lost */
		for (k = 0; k < 3; k++)
			point[k] += off[k] / r * (sqrt (r * r + wide * wide) - r);
	}
}

void
lrg_gelatin_clear (LrgGelatin *self)
{
	g_return_if_fail (LRG_IS_GELATIN (self));
	g_array_set_size (self->tracks, 0);
}

void
lrg_gelatin_get_size (LrgGelatin *self,
                      gdouble    *width,
                      gdouble    *height,
                      gdouble    *length)
{
	g_return_if_fail (LRG_IS_GELATIN (self));
	if (width != NULL)
		*width = 2.0 * self->half[0];
	if (height != NULL)
		*height = 2.0 * self->half[1];
	if (length != NULL)
		*length = 2.0 * self->half[2];
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

#define STATE_VERSION (1u)
#define NUMBERS       (17u)
#define MOST_SAMPLES  (10000u)

static const gchar *
lrg_gelatin_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "gelatin";
}

static void
list_numbers (LrgGelatinTrack *is,
              gdouble        **out)
{
	gdouble *const list[NUMBERS] = {
		&is->from[0], &is->from[1], &is->from[2], &is->way[0], &is->way[1], &is->way[2], &is->depth, &is->time, &is->speed_in, &is->speed_out, &is->mass,
		&is->diameter_in, &is->diameter, &is->length, &is->yaw, &is->widest, &is->widest_at
	};

	memcpy (out, list, sizeof list);
}

static void
lrg_gelatin_save_state (LrgSimStateful *stateful,
                        LrgStateBuffer *buffer)
{
	LrgGelatin *self = LRG_GELATIN (stateful);
	guint       i, k;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->tracks->len);
	for (i = 0; i < self->tracks->len; i++)
	{
		Track   *one = &g_array_index (self->tracks, Track, i);
		gdouble *numbers[NUMBERS];

		list_numbers (&one->is, numbers);
		for (k = 0; k < NUMBERS; k++)
			lrg_state_buffer_write_double (buffer, *numbers[k]);
		lrg_state_buffer_write_uint8 (buffer, (one->is.through ? 1u : 0u) | (one->is.piece ? 2u : 0u));
		lrg_state_buffer_write_uint32 (buffer, one->samples->len);
		for (k = 0; k < one->samples->len; k++)
		{
			const LrgGelatinSample *s = &g_array_index (one->samples, LrgGelatinSample, k);

			lrg_state_buffer_write_double (buffer, s->depth);
			lrg_state_buffer_write_double (buffer, s->speed);
			lrg_state_buffer_write_double (buffer, s->energy);
			lrg_state_buffer_write_double (buffer, s->hollow);
			lrg_state_buffer_write_double (buffer, s->cut);
			lrg_state_buffer_write_double (buffer, s->time);
			lrg_state_buffer_write_double (buffer, s->diameter);
			lrg_state_buffer_write_double (buffer, s->length);
			lrg_state_buffer_write_double (buffer, s->yaw);
		}
	}
}

static void
clear_track (gpointer data)
{
	g_clear_pointer (&((Track *) data)->samples, g_array_unref);
}

static GArray *
new_tracks (void)
{
	GArray *tracks = g_array_new (FALSE, TRUE, sizeof (Track));

	g_array_set_clear_func (tracks, clear_track);
	return tracks;
}

static gboolean
lrg_gelatin_load_state (LrgSimStateful  *stateful,
                        LrgStateBuffer  *buffer,
                        GError         **error)
{
	LrgGelatin       *self = LRG_GELATIN (stateful);
	g_autoptr(GArray) tracks = new_tracks ();
	gboolean          good = lrg_state_buffer_read_uint32 (buffer) == STATE_VERSION;
	const guint32     n = lrg_state_buffer_read_uint32 (buffer);
	guint             i, k, c;

	for (i = 0; good && n <= MOST && i < n; i++)
	{
		Track    one;
		gdouble *numbers[NUMBERS];
		guint8   flags;
		guint32  m;

		memset (&one, 0, sizeof one);
		one.samples = g_array_new (FALSE, FALSE, sizeof (LrgGelatinSample));
		list_numbers (&one.is, numbers);
		for (k = 0; k < NUMBERS; k++)
			good = isfinite (*numbers[k] = lrg_state_buffer_read_double (buffer)) && good;
		flags = lrg_state_buffer_read_uint8 (buffer);
		one.is.through = (flags & 1u) != 0;
		one.is.piece = (flags & 2u) != 0;
		m = lrg_state_buffer_read_uint32 (buffer);
		good = good && m <= MOST_SAMPLES && flags < 4u;
		for (k = 0; good && k < m; k++)
		{
			gdouble v[9];

			for (c = 0; c < 9u; c++)
				good = isfinite (v[c] = lrg_state_buffer_read_double (buffer)) && v[c] >= 0.0 && good;
			if (good)
			{
				const LrgGelatinSample s = { v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8] };

				g_array_append_val (one.samples, s);
			}
		}
		one.is.n_samples = one.samples->len;
		g_array_append_val (tracks, one);
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!good || n > MOST)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "this is no state of a block of gelatine");
		return FALSE;
	}
	g_array_unref (self->tracks);
	self->tracks = g_steal_pointer (&tracks);
	return TRUE;
}

static void
lrg_gelatin_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_gelatin_get_state_id;
	iface->save_state = lrg_gelatin_save_state;
	iface->load_state = lrg_gelatin_load_state;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_gelatin_finalize (GObject *object)
{
	g_array_unref (LRG_GELATIN (object)->tracks);
	G_OBJECT_CLASS (lrg_gelatin_parent_class)->finalize (object);
}

static void
lrg_gelatin_class_init (LrgGelatinClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_gelatin_finalize;
}

static void
lrg_gelatin_init (LrgGelatin *self)
{
	self->tracks = new_tracks ();
}

LrgGelatin *
lrg_gelatin_new (gdouble width,
                 gdouble height,
                 gdouble length)
{
	LrgGelatin *self = g_object_new (LRG_TYPE_GELATIN, NULL);

	self->half[0] = 0.5 * failure_sane (width, 0.01, 100.0);
	self->half[1] = 0.5 * failure_sane (height, 0.01, 100.0);
	self->half[2] = 0.5 * failure_sane (length, 0.01, 100.0);
	return self;
}
