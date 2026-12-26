/* lrg-condition-history.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../bond/lrg-volatility.h"
#include "lrg-condition-private.h"

/* A piece is no longer than this part of the time since. */
#define FINENESS 8.0
/* That many never come together: with a piece no longer than an eighth of the time since,
 * thirty thousand years of weather are some six hundred.  A file that says more is broken. */
#define MOST_PIECES 4096u

typedef struct
{
	gdouble           start;
	LrgConditionSpell sum;
} Piece;

struct _LrgConditionHistory
{
	GObject             parent_instance;
	GArray             *pieces;       /* Piece, the oldest first, no gaps */
	gdouble             start;
	gdouble             last;         /* when @now was set */
	LrgConditionWeather now;
	gdouble             drying;       /* kg/(m2 s) in it, 0.5 m wide */
	gdouble             drying_small; /* and 5 cm */
	gboolean            fresh;        /* it began to rain with it */
};

G_DEFINE_FINAL_TYPE (LrgConditionHistory, lrg_condition_history, G_TYPE_OBJECT)

void
lrg_condition_weather_init (LrgConditionWeather *weather)
{
	g_return_if_fail (weather != NULL);
	memset (weather, 0, sizeof *weather);
	weather->temperature = 293.15;
	weather->humidity = 0.5;
}

void
lrg_condition_weather_init_air (LrgConditionWeather *weather,
                                const LrgAirSample  *air,
                                gdouble              wind)
{
	g_autoptr(LrgVolatility) water = NULL;
	gdouble                  full;

	g_return_if_fail (weather != NULL && air != NULL);

	lrg_condition_weather_init (weather);
	water = lrg_volatility_new_preset ("water");
	weather->temperature = air->temperature;
	weather->wind = wind;
	full = lrg_volatility_get_pressure (water, air->temperature);
	if (full > 0.0)
		weather->humidity = CLAMP (lrg_air_sample_get_fraction (air, LRG_AIR_WATER_VAPOUR) * air->pressure / full, 0.0, 1.0);
}

static gdouble
sane (gdouble value,
      gdouble least,
      gdouble most,
      gdouble otherwise)
{
	return isfinite (value) ? CLAMP (value, least, most) : otherwise;
}

/*
 * How fast vapour leaves an upright face of that width, m/s: rising by itself as by a
 * plate (Churchill and Chu 1975), blown as by a flat plate (Pohlhausen: 0.664 Re^1/2
 * Sc^1/3), and outdoors, where the wind is never even, as Mackay and Matsugu (1973)
 * measured it.
 */
static gdouble
transfer_of (gdouble film,
             gdouble lift,
             gdouble wind,
             gdouble width)
{
	const gdouble spread = 2.49e-5 * pow (film / 298.15, 1.75);
	const gdouble nu = 1.56e-5 * pow (film / 298.15, 1.7);
	const gdouble schmidt = nu / spread;
	const gdouble rayleigh = 9.81 * fabs (lift) * width * width * width / (nu * spread);
	const gdouble still = (0.68 + 0.67 * pow (rayleigh, 0.25) / pow (1.0 + pow (0.492 / schmidt, 9.0 / 16.0), 4.0 / 9.0)) * spread / width;
	const gdouble even = 0.664 * sqrt (wind * width / nu) * cbrt (schmidt) * spread / width;
	const gdouble gusty = 0.0048 * pow (wind, 7.0 / 9.0) * pow (width, -1.0 / 9.0) * pow (schmidt, -2.0 / 3.0);
	const gdouble blown = MAX (even, gusty);

	return cbrt (still * still * still + blown * blown * blown);
}

/*
 * What a wet surface loses.  It cools until the air and the walls give it the heat
 * that the vapour takes: found by halving.  Heat comes as vapour goes (Lewis), and
 * 5.5 W/(m2 K) by radiation.
 */
static gdouble
drying_of (const LrgConditionWeather *weather,
           gdouble                    width)
{
	g_autoptr(LrgVolatility) water = lrg_volatility_new_preset ("water");
	const gdouble            vapour = weather->humidity * lrg_volatility_get_pressure (water, weather->temperature);
	gdouble                  low = MAX (weather->temperature - 60.0, 150.0);
	gdouble                  high = weather->temperature;
	gdouble                  rate = 0.0;
	guint                    i;

	for (i = 0; i < 30; i++)
	{
		const gdouble t = 0.5 * (low + high);
		const gdouble there = MIN (lrg_volatility_get_pressure (water, t), 0.98 * 101325.0);
		const gdouble more = (there - vapour) * 18.015e-3 / (8.314 * t);
		gdouble       lift;
		gdouble       speed;

		if (more <= 0.0)
		{
			low = t;
			rate = 0.0;
			continue;
		}
		/* cold air sinks, moist air rises */
		lift = 1.0 - (1.0 - 0.378 * there / 101325.0) / (1.0 - 0.378 * vapour / 101325.0) * weather->temperature / t;
		speed = transfer_of (0.5 * (t + weather->temperature), lift, MIN (weather->wind, 100.0), width);
		/* near boiling the vapour makes its own wind (Stefan) */
		rate = more * speed * (there > 0.05 * 101325.0 ? -log1p (-there / 101325.0) / (there / 101325.0) : 1.0);
		if ((0.9 * 1.2 * 1006.0 * speed + 5.5) * (weather->temperature - t) > rate * lrg_volatility_get_latent_heat (water, t))
			low = t;
		else
			high = t;
	}
	return isfinite (rate) ? rate : 0.0;
}

gdouble
_lrg_condition_drying_of (const LrgConditionWeather *weather,
                          gdouble                    width)
{
	return drying_of (weather, sane (width, 1e-3, 100.0, 0.5));
}

static void
lrg_condition_history_finalize (GObject *object)
{
	LrgConditionHistory *self = LRG_CONDITION_HISTORY (object);

	g_array_unref (self->pieces);
	G_OBJECT_CLASS (lrg_condition_history_parent_class)->finalize (object);
}

static void
lrg_condition_history_class_init (LrgConditionHistoryClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_condition_history_finalize;
}

static void
lrg_condition_history_init (LrgConditionHistory *self)
{
	self->pieces = g_array_new (FALSE, FALSE, sizeof (Piece));
	lrg_condition_weather_init (&self->now);
	self->drying = drying_of (&self->now, 0.5);
	self->drying_small = drying_of (&self->now, 0.05);
}

LrgConditionHistory *
lrg_condition_history_new (gdouble start)
{
	LrgConditionHistory *self = g_object_new (LRG_TYPE_CONDITION_HISTORY, NULL);

	self->start = self->last = sane (start, -1e12, 1e12, 0.0);
	return self;
}

void
_lrg_condition_spell_add (LrgConditionSpell       *sum,
                          const LrgConditionSpell *more)
{
	const gdouble all = sum->duration + more->duration;
	guint         i;

	if (all > 0.0)
		sum->temperature = (gfloat) ((sum->temperature * sum->duration + more->temperature * more->duration) / all);
	sum->duration = all;
	sum->drying += more->drying;
	sum->drying_small += more->drying_small;
	sum->rain += more->rain;
	sum->rain_time += more->rain_time;
	sum->showers += more->showers;
	sum->damp_time += more->damp_time;
	for (i = 0; i < LRG_CONDITION_N_EXTRA; i++)
		sum->extra[i] += more->extra[i];
}

/* The present weather, for so long. */
static void
spell_of_now (LrgConditionHistory *self,
              gdouble              duration,
              gboolean             fresh,
              LrgConditionSpell   *spell)
{
	/* below freezing nothing is damp (ISO 9223): what falls lies there until it thaws */
	const gboolean thawed = self->now.temperature > 273.15;
	const gboolean rains = self->now.rain > 0.0 && thawed;
	guint          i;

	memset (spell, 0, sizeof *spell);
	spell->duration = duration;
	spell->temperature = (gfloat) self->now.temperature;
	spell->drying = (gfloat) (self->drying * duration);
	spell->drying_small = (gfloat) (self->drying_small * duration);
	spell->rain = (gfloat) (self->now.rain * duration);
	spell->rain_time = rains ? (gfloat) duration : 0.0f;
	spell->showers = rains && fresh ? 1.0f : 0.0f;
	if (rains || (self->now.humidity > 0.8 && thawed))
		spell->damp_time = (gfloat) duration;
	for (i = 0; i < LRG_CONDITION_N_EXTRA; i++)
		spell->extra[i] = (gfloat) (self->now.extra[i] * duration);
}

static void
spell_cut (LrgConditionSpell *spell,
           gdouble            share)
{
	guint i;

	spell->duration *= share;
	spell->drying = (gfloat) (spell->drying * share);
	spell->drying_small = (gfloat) (spell->drying_small * share);
	spell->rain = (gfloat) (spell->rain * share);
	spell->rain_time = (gfloat) (spell->rain_time * share);
	spell->showers = (gfloat) (spell->showers * share);
	spell->damp_time = (gfloat) (spell->damp_time * share);
	for (i = 0; i < LRG_CONDITION_N_EXTRA; i++)
		spell->extra[i] = (gfloat) (spell->extra[i] * share);
}

static gboolean
near (gdouble a,
      gdouble b,
      gdouble small)
{
	return fabs (a - b) <= 1e-3 * MAX (fabs (a), fabs (b)) + small;
}

/* Whether they were so much the same that one piece says as much. */
static gboolean
alike (const LrgConditionSpell *a,
       const LrgConditionSpell *b)
{
	guint i;

	if (b->showers > 0.0f || !near (a->temperature, b->temperature, 0.02)
	    || !near (a->drying / a->duration, b->drying / b->duration, 1e-9)
	    || !near (a->rain / a->duration, b->rain / b->duration, 1e-9)
	    || !near (a->rain_time / a->duration, b->rain_time / b->duration, 1e-3)
	    || !near (a->damp_time / a->duration, b->damp_time / b->duration, 1e-3))
		return FALSE;
	for (i = 0; i < LRG_CONDITION_N_EXTRA; i++)
		if (!near (a->extra[i] / a->duration, b->extra[i] / b->duration, 1e-9))
			return FALSE;
	return TRUE;
}

/* What is long ago needs few pieces. */
static void
merge_old (LrgConditionHistory *self)
{
	Piece *pieces = (Piece *) self->pieces->data;
	guint  n = self->pieces->len;
	guint  kept = 0;
	guint  i;

	if (n < 2)
		return;
	for (i = 1; i < n; i++)
	{
		const gdouble both = pieces[kept].sum.duration + pieces[i].sum.duration;
		const gdouble since = self->last - (pieces[i].start + pieces[i].sum.duration);

		if (both * FINENESS <= since || alike (&pieces[kept].sum, &pieces[i].sum))
			_lrg_condition_spell_add (&pieces[kept].sum, &pieces[i].sum);
		else
			pieces[++kept] = pieces[i];
	}
	g_array_set_size (self->pieces, kept + 1);
}

void
lrg_condition_history_set (LrgConditionHistory       *self,
                           gdouble                    time,
                           const LrgConditionWeather *weather)
{
	const gboolean rained = self != NULL && self->now.rain > 0.0;
	guint          i;

	g_return_if_fail (LRG_IS_CONDITION_HISTORY (self));
	g_return_if_fail (weather != NULL);

	time = sane (time, self->last, 1e12, self->last);
	if (time > self->last)
	{
		Piece piece;

		piece.start = self->last;
		spell_of_now (self, time - self->last, self->fresh, &piece.sum);
		g_array_append_val (self->pieces, piece);
		self->last = time;
		self->fresh = FALSE;
		merge_old (self);
	}
	self->now.temperature = sane (weather->temperature, 100.0, 3000.0, 293.15);
	self->now.humidity = sane (weather->humidity, 0.0, 1.0, 0.5);
	self->now.wind = sane (weather->wind, 0.0, 200.0, 0.0);
	self->now.rain = sane (weather->rain, 0.0, 1.0, 0.0);
	for (i = 0; i < LRG_CONDITION_N_EXTRA; i++)
		self->now.extra[i] = sane (weather->extra[i], -1e12, 1e12, 0.0);
	self->drying = drying_of (&self->now, 0.5);
	self->drying_small = drying_of (&self->now, 0.05);
	if (self->now.rain > 0.0 && !rained)
		self->fresh = TRUE;
	else if (!(self->now.rain > 0.0))
		self->fresh = FALSE;
}

void
lrg_condition_history_get_weather (LrgConditionHistory *self,
                                   LrgConditionWeather *weather)
{
	g_return_if_fail (LRG_IS_CONDITION_HISTORY (self));
	g_return_if_fail (weather != NULL);
	*weather = self->now;
}

void
_lrg_condition_history_cut (LrgConditionHistory *self,
                            gdouble              from,
                            gdouble              to,
                            GArray              *spells)
{
	const Piece      *pieces = (const Piece *) self->pieces->data;
	const guint       n = self->pieces->len;
	LrgConditionSpell spell;
	guint             low = 0;
	guint             high = n;

	if (!(to > from))
		return;
	/* before it began it was as it was at first */
	if (from < self->start)
	{
		const gdouble until = MIN (to, self->start);

		if (n > 0)
		{
			spell = pieces[0].sum;
			spell_cut (&spell, (until - from) / spell.duration);
		}
		else
		{
			spell_of_now (self, until - from, self->fresh, &spell);
		}
		g_array_append_val (spells, spell);
		from = until;
	}
	while (low < high)
	{
		const guint middle = (low + high) / 2;

		if (pieces[middle].start + pieces[middle].sum.duration <= from)
			low = middle + 1;
		else
			high = middle;
	}
	for (; low < n && to > from; low++)
	{
		const gdouble end = low + 1 < n ? pieces[low + 1].start : self->last;
		const gdouble until = MIN (to, end);

		if (until <= from)
			continue;
		spell = pieces[low].sum;
		if (until - from < spell.duration)
			spell_cut (&spell, (until - from) / spell.duration);
		g_array_append_val (spells, spell);
		from = until;
	}
	if (to > from)
	{
		spell_of_now (self, to - from, self->fresh && from <= self->last, &spell);
		g_array_append_val (spells, spell);
	}
}

void
lrg_condition_history_sum (LrgConditionHistory *self,
                           gdouble              from,
                           gdouble              to,
                           LrgConditionSpell   *spell)
{
	g_autoptr(GArray) spells = NULL;
	guint             i;

	g_return_if_fail (LRG_IS_CONDITION_HISTORY (self));
	g_return_if_fail (spell != NULL);

	memset (spell, 0, sizeof *spell);
	spell->temperature = (gfloat) self->now.temperature;
	if (!isfinite (from) || !isfinite (to))
		return;
	spells = g_array_new (FALSE, FALSE, sizeof (LrgConditionSpell));
	_lrg_condition_history_cut (self, from, to, spells);
	for (i = 0; i < spells->len; i++)
		_lrg_condition_spell_add (spell, &g_array_index (spells, LrgConditionSpell, i));
}

guint
lrg_condition_history_get_n_spells (LrgConditionHistory *self)
{
	g_return_val_if_fail (LRG_IS_CONDITION_HISTORY (self), 0);
	return self->pieces->len + 1;
}

gsize
_lrg_condition_history_memory (LrgConditionHistory *self)
{
	return sizeof *self + sizeof (GArray) + g_array_get_element_size (self->pieces) * self->pieces->len;
}

/* ==========================================================================
 * Bytes
 * ========================================================================== */

void
_lrg_condition_put_uint (GByteArray *out,
                         guint64     value)
{
	guint8 byte;

	while (value >= 0x80)
	{
		byte = (guint8) (value | 0x80);
		g_byte_array_append (out, &byte, 1);
		value >>= 7;
	}
	byte = (guint8) value;
	g_byte_array_append (out, &byte, 1);
}

gboolean
_lrg_condition_get_uint (const guint8 **data,
                         const guint8  *end,
                         guint64       *value)
{
	guint shift;

	*value = 0;
	for (shift = 0; shift < 64 && *data < end; shift += 7)
	{
		const guint8 byte = *(*data)++;

		*value |= (guint64) (byte & 0x7f) << shift;
		if ((byte & 0x80) == 0)
			return TRUE;
	}
	return FALSE;
}

void
_lrg_condition_put_float (GByteArray *out,
                          gdouble     value)
{
	gfloat  f = (gfloat) value;
	guint32 bits;

	memcpy (&bits, &f, 4);
	bits = GUINT32_TO_LE (bits);
	g_byte_array_append (out, (const guint8 *) &bits, 4);
}

gboolean
_lrg_condition_get_float (const guint8 **data,
                          const guint8  *end,
                          gdouble       *value)
{
	guint32 bits;
	gfloat  f;

	if (end - *data < 4)
		return FALSE;
	memcpy (&bits, *data, 4);
	*data += 4;
	bits = GUINT32_FROM_LE (bits);
	memcpy (&f, &bits, 4);
	*value = f;
	return isfinite (f);
}

static void
put_time (GByteArray *out,
          gdouble     time)
{
	_lrg_condition_put_uint (out, _lrg_condition_zigzag ((gint64) floor (time * 1000.0 + 0.5)));
}

static gboolean
get_time (const guint8 **data,
          const guint8  *end,
          gdouble       *time)
{
	guint64 v;

	if (!_lrg_condition_get_uint (data, end, &v))
		return FALSE;
	*time = (gdouble) _lrg_condition_unzigzag (v) / 1000.0;
	return fabs (*time) <= 1e12;
}

static void
put_spell (GByteArray              *out,
           const LrgConditionSpell *s)
{
	guint8 flags = 0;
	guint  i;

	/* most of them had no rain, and most games add nothing */
	if (s->rain_time > 0.0f)
		flags |= 1;
	if (s->damp_time > 0.0f)
		flags |= 2;
	for (i = 0; i < LRG_CONDITION_N_EXTRA; i++)
		if (s->extra[i] != 0.0f)
			flags |= (guint8) (4u << i);
	g_byte_array_append (out, &flags, 1);
	_lrg_condition_put_float (out, s->temperature);
	_lrg_condition_put_float (out, s->drying);
	_lrg_condition_put_float (out, s->drying_small);
	if ((flags & 1) != 0)
	{
		_lrg_condition_put_float (out, s->rain);
		_lrg_condition_put_float (out, s->rain_time);
		_lrg_condition_put_float (out, s->showers);
	}
	if ((flags & 2) != 0)
		_lrg_condition_put_float (out, s->damp_time);
	for (i = 0; i < LRG_CONDITION_N_EXTRA; i++)
		if ((flags & (4u << i)) != 0)
			_lrg_condition_put_float (out, s->extra[i]);
}

static gboolean
get_spell (const guint8     **data,
           const guint8      *end,
           LrgConditionSpell *s)
{
	gdouble v[5 + LRG_CONDITION_N_EXTRA + 1] = { 0 };
	gdouble small;
	guint8  flags;
	guint   i;

	if (*data >= end)
		return FALSE;
	flags = *(*data)++;
	if (!_lrg_condition_get_float (data, end, &v[0]) || !_lrg_condition_get_float (data, end, &v[1])
	    || !_lrg_condition_get_float (data, end, &small) || small < 0.0)
		return FALSE;
	if ((flags & 1) != 0
	    && (!_lrg_condition_get_float (data, end, &v[2]) || !_lrg_condition_get_float (data, end, &v[3])
	        || !_lrg_condition_get_float (data, end, &v[4])))
		return FALSE;
	if ((flags & 2) != 0 && !_lrg_condition_get_float (data, end, &v[5]))
		return FALSE;
	for (i = 0; i < LRG_CONDITION_N_EXTRA; i++)
		if ((flags & (4u << i)) != 0 && !_lrg_condition_get_float (data, end, &v[6 + i]))
			return FALSE;
	for (i = 0; i < 6; i++)
		if (v[i] < 0.0)
			return FALSE;
	s->temperature = (gfloat) v[0];
	s->drying = (gfloat) v[1];
	s->drying_small = (gfloat) small;
	s->rain = (gfloat) v[2];
	s->rain_time = (gfloat) v[3];
	s->showers = (gfloat) v[4];
	s->damp_time = (gfloat) v[5];
	for (i = 0; i < LRG_CONDITION_N_EXTRA; i++)
		s->extra[i] = (gfloat) v[6 + i];
	return TRUE;
}

void
_lrg_condition_history_write (LrgConditionHistory *self,
                              GByteArray          *out)
{
	guint i;

	put_time (out, self->start);
	_lrg_condition_put_uint (out, self->pieces->len);
	for (i = 0; i < self->pieces->len; i++)
	{
		const Piece *piece = &g_array_index (self->pieces, Piece, i);

		put_time (out, piece->start + piece->sum.duration);
		put_spell (out, &piece->sum);
	}
	_lrg_condition_put_float (out, self->now.temperature);
	_lrg_condition_put_float (out, self->now.humidity);
	_lrg_condition_put_float (out, self->now.wind);
	_lrg_condition_put_float (out, self->now.rain);
	for (i = 0; i < LRG_CONDITION_N_EXTRA; i++)
		_lrg_condition_put_float (out, self->now.extra[i]);
	_lrg_condition_put_uint (out, self->fresh ? 1 : 0);
}

/* Changes nothing when the data is broken. */
gboolean
_lrg_condition_history_read (LrgConditionHistory  *self,
                             const guint8        **data,
                             const guint8         *end)
{
	g_autoptr(GArray)   pieces = g_array_new (FALSE, FALSE, sizeof (Piece));
	LrgConditionWeather now;
	gdouble             start;
	gdouble             last;
	guint64             n;
	guint64             fresh;
	guint               i;

	if (!get_time (data, end, &start) || !_lrg_condition_get_uint (data, end, &n)
	    || n > (guint64) (end - *data) / 10 || n > MOST_PIECES)
		return FALSE;
	last = start;
	for (i = 0; i < n; i++)
	{
		Piece   piece;
		gdouble until;

		if (!get_time (data, end, &until) || until < last || !get_spell (data, end, &piece.sum))
			return FALSE;
		piece.start = last;
		piece.sum.duration = until - last;
		if (until > last)
			g_array_append_val (pieces, piece);
		last = until;
	}
	if (!_lrg_condition_get_float (data, end, &now.temperature) || !_lrg_condition_get_float (data, end, &now.humidity)
	    || !_lrg_condition_get_float (data, end, &now.wind) || !_lrg_condition_get_float (data, end, &now.rain))
		return FALSE;
	for (i = 0; i < LRG_CONDITION_N_EXTRA; i++)
		if (!_lrg_condition_get_float (data, end, &now.extra[i]))
			return FALSE;
	if (!_lrg_condition_get_uint (data, end, &fresh))
		return FALSE;
	g_array_set_size (self->pieces, 0);
	g_array_append_vals (self->pieces, pieces->data, pieces->len);
	self->start = start;
	self->last = last;
	lrg_condition_history_set (self, last, &now);
	self->fresh = fresh == 1 && self->now.rain > 0.0;
	return TRUE;
}
