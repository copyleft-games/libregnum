/* lrg-climate.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Time is cut into the twelfths of the years, always at the same places, and
 * each of them is stood for by a few moments.  Whoever sums over it gets the same
 * however the way was cut into steps.
 */

#include "config.h"

#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-ageing-private.h"
#include "lrg-climate.h"

#define DAY          (86400.0)
#define YEARLY_HOURS (8u)          /* moments of the day in the middle of a month */
#define FUNC_DAYS    (10u)         /* days of a month, and moments of each, for a func */
#define FUNC_HOURS   (4u)
#define KEPT         (128u)        /* months of a func */
#define WEATHER      (4.0)         /* K, how far days are off the mean of their month */

G_DEFINE_BOXED_TYPE (LrgSurroundings, lrg_surroundings, lrg_surroundings_copy, lrg_surroundings_free)

void
lrg_surroundings_init (LrgSurroundings *self)
{
	g_return_if_fail (self != NULL);
	memset (self, 0, sizeof *self);
	self->temperature = AGEING_ICE + 10.0;
	self->humidity = 0.75;
	self->acidity = 5.6;
	self->salt = 3.0;
	self->sulphur = 5.0;
	self->oxygen = 1.0;
	self->wetness = NAN;
}

LrgSurroundings *
lrg_surroundings_copy (const LrgSurroundings *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_surroundings_free (LrgSurroundings *self)
{
	g_free (self);
}

/* Numbers no place can have become ones it can. */
static void
clean (LrgSurroundings *s)
{
	s->temperature = ageing_within (ageing_or (s->temperature, AGEING_ICE + 10.0), 1.0, 5000.0);
	s->humidity = ageing_within (s->humidity, 0.0, 1.0);
	s->rain = ageing_within (s->rain, 0.0, 1e-3);
	s->acidity = ageing_within (ageing_or (s->acidity, 5.6), 0.0, 14.0);
	s->salt = ageing_within (s->salt, 0.0, 1e4);
	s->sulphur = ageing_within (s->sulphur, 0.0, 1e4);
	s->sun = ageing_within (s->sun, 0.0, 1e5);
	s->oxygen = ageing_within (s->oxygen, 0.0, 5.0);
	s->immersion = ageing_within (s->immersion, 0.0, 1.0);
	s->salinity = ageing_within (s->salinity, 0.0, 0.4);
	s->flow = ageing_within (s->flow, 0.0, 100.0);
	s->thaws = ageing_within (s->thaws, 0.0, 1.0);
	if (s->wetness < 0.0)
		s->wetness = 0.0;
}

gdouble
lrg_surroundings_get_wood_wetness (const LrgSurroundings *self)
{
	gdouble t, h, w, k, k1, k2, air, wet;

	g_return_val_if_fail (self != NULL, 0.0);
	if (isfinite (self->wetness))
		return MAX (self->wetness, 0.0);
	t = ageing_within (self->temperature - AGEING_ICE, -40.0, 100.0);
	h = ageing_within (self->humidity, 0.0, 0.995);
	w = 349.0 + 1.29 * t + 0.0135 * t * t;
	k = 0.805 + 0.000736 * t - 0.00000273 * t * t;
	k1 = 6.27 - 0.00938 * t - 0.000303 * t * t;
	k2 = 1.91 + 0.0407 * t - 0.000293 * t * t;
	air = 18.0 / w * (k * h / (1.0 - k * h) + (k1 * k * h + 2.0 * k1 * k2 * k * k * h * h) / (1.0 + k1 * k * h + k1 * k2 * k * k * h * h));
	/* the share of days on which rain keeps it wet: 2 mm wet it for a day */
	wet = 1.0 - (1.0 - ageing_within (self->immersion, 0.0, 1.0)) * exp (-ageing_within (self->rain, 0.0, 1.0) * DAY / 2e-3);
	return air + MAX (0.30 - air, 0.0) * wet;
}

/* ==========================================================================
 * Climates
 * ========================================================================== */

typedef struct
{
	gint64          month;             /* G_MININT64: none */
	LrgSurroundings at[FUNC_DAYS * FUNC_HOURS];
} Month;

struct _LrgClimate
{
	GObject          parent_instance;

	LrgSurroundings  mean;
	gdouble          season;
	gdouble          day;
	gdouble          humid_night;
	LrgClimateFunc   func;
	gpointer         user_data;
	GDestroyNotify   destroy;
	Month           *months;
	guint            stamp;
};

G_DEFINE_FINAL_TYPE (LrgClimate, lrg_climate, G_TYPE_OBJECT)

/* Kinds of place.  Salt and sulphur: the middle of the classes of ISO 9223, tables
 * B.3 and B.4 (S1 to S3, P1 to P3); the rest is what is usual in such places. */
static const struct
{
	const gchar *name;
	gdouble      celsius, season, day;
	gdouble      humidity, night;
	gdouble      rain;             /* m a year */
	gdouble      acidity;
	gdouble      salt, sulphur;
	gdouble      sun;
	gdouble      oxygen, immersion, salinity, flow;
} kinds[] = {
	{ "country", 10, 9, 4, 0.75, 0.10, 0.75, 5.6, 3, 5, 125, 1, 0, 0, 0 },
	{ "town", 11, 9, 4, 0.72, 0.10, 0.75, 5.0, 5, 24, 120, 1, 0, 0, 0 },
	{ "industry", 11, 9, 4, 0.75, 0.10, 0.75, 4.3, 5, 90, 115, 1, 0, 0, 0 },
	{ "sea", 11, 6, 3, 0.80, 0.06, 0.85, 5.6, 300, 5, 130, 1, 0, 0, 0 },
	{ "splash", 11, 5, 2, 0.88, 0.04, 0.85, 5.6, 1200, 5, 130, 1, 0.5, 0.035, 1.0 },
	{ "under-sea", 11, 4, 0, 1.0, 0.0, 0.0, 7.0, 0, 0, 5, 1, 1, 0.035, 0.1 },
	{ "under-water", 10, 6, 0, 1.0, 0.0, 0.0, 7.0, 0, 0, 5, 1, 1, 0.0, 0.0 },
	{ "sea-floor", 4, 0, 0, 1.0, 0.0, 0.0, 7.0, 0, 0, 0, 0.02, 1, 0.035, 0.0 },
	{ "indoors", 20, 2, 1, 0.42, 0.03, 0.0, 5.6, 0.3, 0.5, 2, 1, 0, 0, 0 },
	{ "cellar", 13, 3, 0, 0.93, 0.0, 0.0, 5.6, 0.5, 0.5, 0, 1, 0, 0, 0 },
	{ "desert", 24, 9, 9, 0.25, 0.10, 0.05, 5.6, 3, 1, 260, 1, 0, 0, 0 },
	{ "jungle", 26, 1, 4, 0.86, 0.10, 2.5, 5.6, 5, 2, 180, 1, 0, 0, 0 },
	{ "arctic", -12, 14, 3, 0.75, 0.05, 0.25, 5.6, 3, 1, 90, 1, 0, 0, 0 }
};

static const gchar * const names[] = {
	"country", "town", "industry", "sea", "splash", "under-sea", "under-water", "sea-floor", "indoors", "cellar", "desert",
	"jungle", "arctic", NULL
};

static void
changed (LrgClimate *self)
{
	guint i;

	self->stamp++;
	for (i = 0; i < KEPT; i++)
		self->months[i].month = G_MININT64;
}

static void
lrg_climate_finalize (GObject *object)
{
	LrgClimate *self = LRG_CLIMATE (object);

	if (self->destroy != NULL)
		self->destroy (self->user_data);
	g_free (self->months);
	G_OBJECT_CLASS (lrg_climate_parent_class)->finalize (object);
}

static void
lrg_climate_class_init (LrgClimateClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_climate_finalize;
}

static void
lrg_climate_init (LrgClimate *self)
{
	self->months = g_new0 (Month, KEPT);
	lrg_surroundings_init (&self->mean);
	changed (self);
}

LrgClimate *
lrg_climate_new (const gchar *name)
{
	LrgClimate *self;
	guint       i;

	if (name == NULL)
		name = "country";
	for (i = 0; i < G_N_ELEMENTS (kinds); i++)
		if (strcmp (kinds[i].name, name) == 0)
			break;
	if (i == G_N_ELEMENTS (kinds))
		return NULL;
	self = g_object_new (LRG_TYPE_CLIMATE, NULL);
	self->mean.temperature = AGEING_ICE + kinds[i].celsius;
	self->season = kinds[i].season;
	self->day = kinds[i].day;
	self->humid_night = kinds[i].night;
	self->mean.humidity = kinds[i].humidity;
	self->mean.rain = kinds[i].rain / LRG_YEAR;
	self->mean.acidity = kinds[i].acidity;
	self->mean.salt = kinds[i].salt;
	self->mean.sulphur = kinds[i].sulphur;
	self->mean.sun = kinds[i].sun;
	self->mean.oxygen = kinds[i].oxygen;
	self->mean.immersion = kinds[i].immersion;
	self->mean.salinity = kinds[i].salinity;
	self->mean.flow = kinds[i].flow;
	return self;
}

const gchar * const *
lrg_climate_list_names (void)
{
	return names;
}

void
lrg_climate_set_temperature (LrgClimate *self,
                             gdouble     mean,
                             gdouble     season,
                             gdouble     day)
{
	g_return_if_fail (LRG_IS_CLIMATE (self));
	self->mean.temperature = ageing_within (ageing_or (mean, self->mean.temperature), 1.0, 5000.0);
	self->season = ageing_within (ageing_or (season, 0.0), -100.0, 100.0);
	self->day = ageing_within (ageing_or (day, 0.0), -100.0, 100.0);
	changed (self);
}

void
lrg_climate_set_mean (LrgClimate            *self,
                      const LrgSurroundings *mean,
                      gdouble                humid_night)
{
	g_return_if_fail (LRG_IS_CLIMATE (self));
	g_return_if_fail (mean != NULL);
	self->mean = *mean;
	clean (&self->mean);
	self->humid_night = ageing_within (ageing_or (humid_night, 0.0), -1.0, 1.0);
	changed (self);
}

void
lrg_climate_get_mean (LrgClimate      *self,
                      LrgSurroundings *out)
{
	g_return_if_fail (LRG_IS_CLIMATE (self));
	g_return_if_fail (out != NULL);
	*out = self->mean;
}

void
lrg_climate_set_func (LrgClimate     *self,
                      LrgClimateFunc  func,
                      gpointer        user_data,
                      GDestroyNotify  destroy)
{
	g_return_if_fail (LRG_IS_CLIMATE (self));
	if (self->destroy != NULL)
		self->destroy (self->user_data);
	self->func = func;
	self->user_data = user_data;
	self->destroy = destroy;
	changed (self);
}

static gdouble
below (gdouble x)
{
	return 0.5 * erfc (-x * G_SQRT2 * 0.5);
}

void
lrg_climate_sample (LrgClimate      *self,
                    gdouble          time,
                    LrgSurroundings *out)
{
	gdouble year, clock, mean, noon;

	g_return_if_fail (LRG_IS_CLIMATE (self));
	g_return_if_fail (out != NULL);
	*out = self->mean;
	if (!isfinite (time))
		time = 0.0;
	year = time / LRG_YEAR;
	year -= floor (year);
	clock = time / DAY;
	clock -= floor (clock);
	/* the coldest day is in the middle of January, the warmest hour at three */
	mean = self->mean.temperature - self->season * cos (2.0 * G_PI * (year - 0.5 / 12.0));
	out->temperature = mean + self->day * cos (2.0 * G_PI * (clock - 0.625));
	out->humidity = self->mean.humidity - self->humid_night * cos (2.0 * G_PI * (clock - 0.625));
	/* longer and higher in summer, where there are seasons at all */
	noon = 1.0 - ageing_within (self->season / 15.0, -0.8, 0.8) * cos (2.0 * G_PI * (year + 10.0 / 365.0));
	out->sun = self->mean.sun * noon * G_PI * MAX (sin (2.0 * G_PI * (clock - 0.25)), 0.0);
	/* a day with frost that thaws: its mean is that of the month and some weather */
	if (self->mean.thaws <= 0.0 && self->day > 0.0)
	{
		const gdouble m = mean - AGEING_ICE;

		out->thaws = MAX (below ((self->day - 1.0 - m) / WEATHER) - below ((-self->day - m) / WEATHER), 0.0) / DAY;
	}
	if (self->func != NULL)
		self->func (time, out, self->user_data);
	clean (out);
}

/* The hour of a day (@clock, 0 to 1) of a year that is over by @share, below @clouds: the
 * same to the last bit on every machine, without a game's own function and the thaws. */
void
_lrg_climate_sample_exactly (LrgClimate      *self,
                             gdouble          share,
                             gdouble          clock,
                             gdouble          clouds,
                             LrgSurroundings *out)
{
	const gdouble turn = 2.0 * LRG_DET_PI;
	/* a covered sky halves the swing between day and night (a guess) */
	const gdouble swing = (1.0 - 0.5 * clouds) * lrg_det_cos (turn * (clock - 0.625));
	const gdouble noon = 1.0 - ageing_within (self->season / 15.0, -0.8, 0.8) * lrg_det_cos (turn * (share + 10.0 / 365.0));

	*out = self->mean;
	out->temperature = self->mean.temperature - self->season * lrg_det_cos (turn * (share - 0.5 / 12.0)) + self->day * swing;
	out->humidity = self->mean.humidity - self->humid_night * swing;
	out->sun = self->mean.sun * noon * LRG_DET_PI * MAX (lrg_det_sin (turn * (clock - 0.25)), 0.0);
	clean (out);
}

const LrgSurroundings *
_lrg_climate_get_month (LrgClimate *self,
                        gint64      month,
                        guint      *out_n)
{
	const guint days = self->func != NULL ? FUNC_DAYS : 1u;
	const guint hours = self->func != NULL ? FUNC_HOURS : YEARLY_HOURS;
	Month      *kept;
	guint       d;
	guint       h;

	if (self->func == NULL)
		month = ((month % 12) + 12) % 12;
	kept = &self->months[((month % KEPT) + KEPT) % KEPT];
	*out_n = days * hours;
	if (kept->month == month)
		return kept->at;
	for (d = 0; d < days; d++)
	{
		/* whole days, so that each moment is the hour it should be */
		const gdouble day = floor (((gdouble) month + (d + 0.5) / days) * AGEING_MONTH / DAY);

		for (h = 0; h < hours; h++)
			lrg_climate_sample (self, (day + (h + 0.5) / hours) * DAY, &kept->at[d * hours + h]);
	}
	kept->month = month;
	return kept->at;
}

gboolean
_lrg_climate_is_yearly (LrgClimate *self)
{
	return self->func == NULL;
}

guint
_lrg_climate_get_stamp (LrgClimate *self)
{
	return self->stamp;
}
