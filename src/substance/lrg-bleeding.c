/* lrg-bleeding.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-bleeding.h"
#include "lrg-wound-private.h"
#include "lrg-wound-settings-private.h"

#define DENSITY      (1060.0)      /* kg/m3 */
#define VISCOSITY    (0.004)       /* Pa s, warm, in a large vessel */
#define USUAL        (12400.0)     /* Pa, the mean of 120 over 80 mmHg */
#define FEED         (0.4)         /* m of artery that lead to a wound */
#define ORIFICE      (0.62)        /* of a hole with a sharp edge */
#define OUTPUT       (8.3e-5)      /* m3/s, 5 l a minute */
#define ORGANS       (10.0)        /* how much more than muscle an organ bleeds: a guess */
#define DRY          (1e-10)       /* m3/s that are nothing any more */
#define MOST_WOUNDS  (256u)
#define MOST_BLOOD   (100.0)       /* m3 */
#define SAVE_WOUND   "(" LRG_WOUND_TRACK_VARIANT "ddddd)"
#define SAVE_FORMAT  "(yddda" SAVE_WOUND ")"

typedef struct
{
	LrgWoundTrack   track;
	LrgBleedingFlow flow;
	gdouble         pressed;
	gdouble         dressed;
	gboolean        stopped;
} Wound;

struct _LrgBleeding
{
	GObject           parent_instance;

	LrgWoundSettings *settings;
	GArray           *wounds;
	gdouble           normal;     /* m3 */
	gdouble           volume;
	gdouble           beat;       /* 0 .. 1 */
	guint             stage;	gboolean still;             /* the heart does not beat */
};

G_DEFINE_FINAL_TYPE (LrgBleeding, lrg_bleeding, G_TYPE_OBJECT)

enum { SIGNAL_STAGE, SIGNAL_STOPPED, N_SIGNALS };
static guint signals[N_SIGNALS];

/* ==========================================================================
 * The heart
 * ========================================================================== */

/* What trauma courses teach (ATLS): up to 15 % nothing is seen, up to 30 % the heart
 * runs at 100 to 120 and the pressure holds, up to 40 % at 120 to 140 and it falls,
 * above that it falls far.  How far is a guess. */
static const struct
{
	gdouble loss;
	gdouble rate;
	gdouble pressure;
} stages[] = {
	{ 0.0, 72.0, 1.0 }, { 0.10, 80.0, 1.0 }, { 0.15, 100.0, 1.0 }, { 0.30, 120.0, 0.95 }, { 0.40, 140.0, 0.70 }, { 0.46, 170.0, 0.49 }, { 0.50, 150.0, 0.35 },
	{ 0.60, 60.0, 0.08 }, { 0.65, 0.0, 0.0 }
};

static void
heart (gdouble  loss,
       gdouble *rate,
       gdouble *pressure)
{
	guint i;

	for (i = 1; i < G_N_ELEMENTS (stages) - 1 && loss > stages[i].loss; i++)
		;
	{
		const gdouble t = CLAMP ((loss - stages[i - 1].loss) / (stages[i].loss - stages[i - 1].loss), 0.0, 1.0);

		*rate = stages[i - 1].rate + t * (stages[i].rate - stages[i - 1].rate);
		*pressure = stages[i - 1].pressure + t * (stages[i].pressure - stages[i - 1].pressure);
	}
}

/* The pressure over a beat, by its mean: up in an eighth of it, down slowly, with the
 * notch of the valve that shuts.  120 over 80 has 1.29 and 0.86. */
static gdouble
pulse (gdouble beat)
{
	const gdouble up = 0.12;
	gdouble       w;

	if (beat < up)
		w = 0.5 - 0.5 * cos (G_PI * beat / up);
	else
		w = exp (-(beat - up) / 0.33) - 0.08 * exp (-pow ((beat - 0.38) / 0.035, 2.0)) - 0.07 * (beat - up) / (1.0 - up);
	return 0.86 + 0.43 * CLAMP (w, 0.0, 1.0);
}

/* its mean over a beat, once */
static gdouble
pulse_mean (void)
{
	static gsize   once = 0;
	static gdouble mean;

	if (g_once_init_enter (&once))
	{
		guint i;

		for (i = 0; i < 1000; i++)
			mean += pulse ((i + 0.5) / 1000.0) / 1000.0;
		g_once_init_leave (&once, 1);
	}
	return mean;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_bleeding_finalize (GObject *object)
{
	LrgBleeding *self = LRG_BLEEDING (object);

	g_clear_object (&self->settings);
	g_array_unref (self->wounds);
	G_OBJECT_CLASS (lrg_bleeding_parent_class)->finalize (object);
}

static void
lrg_bleeding_class_init (LrgBleedingClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_bleeding_finalize;

	/**
	 * LrgBleeding::stage:
	 * @self: an #LrgBleeding
	 * @stage: 1 to 4
	 *
	 * The loss came to another stage.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_STAGE] = g_signal_new ("stage", LRG_TYPE_BLEEDING, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
	/**
	 * LrgBleeding::stopped:
	 * @self: an #LrgBleeding
	 * @wound: its number
	 *
	 * A wound does not bleed any more.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_STOPPED] = g_signal_new ("stopped", LRG_TYPE_BLEEDING, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
}

static void
lrg_bleeding_init (LrgBleeding *self)
{
	self->wounds = g_array_new (FALSE, TRUE, sizeof (Wound));
	self->normal = self->volume = 5.25e-3;
	self->stage = 1;
}

LrgBleeding *
lrg_bleeding_new (gdouble mass)
{
	LrgBleeding *self = g_object_new (LRG_TYPE_BLEEDING, NULL);

	mass = isfinite (mass) && mass > 0.0 ? CLAMP (mass, 1e-3, 1e6) : 75.0;
	self->normal = self->volume = 0.07 * mass * 1e-3;
	return self;
}

void
_lrg_bleeding_set_mass (LrgBleeding *self,
                        gdouble      mass)
{
	const gdouble normal = 0.07 * CLAMP (mass, 1e-3, 1e6) * 1e-3;

	if (!isfinite (mass) || !(mass > 0.0) || normal == self->normal || self->wounds->len > 0)
		return;
	self->volume *= normal / self->normal;
	self->normal = normal;
}

/* What somebody can still do; how fast it goes between the two ends is a guess. */
gdouble
lrg_bleeding_get_strength (LrgBleeding *self)
{
	g_return_val_if_fail (LRG_IS_BLEEDING (self), 1.0);
	return CLAMP ((0.50 - lrg_bleeding_get_loss (self)) / 0.10, 0.0, 1.0);
}

void
lrg_bleeding_set_settings (LrgBleeding      *self,
                           LrgWoundSettings *settings)
{
	g_return_if_fail (LRG_IS_BLEEDING (self));
	g_set_object (&self->settings, settings);
}

static Wound *
wound_at (LrgBleeding *self,
          guint        i)
{
	return i < self->wounds->len ? &g_array_index (self->wounds, Wound, i) : NULL;
}

gint
lrg_bleeding_add_wound (LrgBleeding         *self,
                        const LrgWoundTrack *track)
{
	Wound wound;

	g_return_val_if_fail (LRG_IS_BLEEDING (self) && track != NULL, -1);

	if (track->outcome == LRG_WOUND_OUTCOME_STOPPED || track->outcome == LRG_WOUND_OUTCOME_BRUISE || self->wounds->len >= MOST_WOUNDS)
		return -1;
	memset (&wound, 0, sizeof wound);
	wound.track = *track;
	g_array_append_val (self->wounds, wound);
	return (gint) self->wounds->len - 1;
}

guint
lrg_bleeding_get_n_wounds (LrgBleeding *self)
{
	g_return_val_if_fail (LRG_IS_BLEEDING (self), 0);
	return self->wounds->len;
}

const LrgWoundTrack *
lrg_bleeding_get_track (LrgBleeding *self,
                        guint        wound)
{
	Wound *it;

	g_return_val_if_fail (LRG_IS_BLEEDING (self), NULL);
	it = wound_at (self, wound);
	return it != NULL ? &it->track : NULL;
}

gboolean
lrg_bleeding_get_flow (LrgBleeding     *self,
                       guint            wound,
                       LrgBleedingFlow *flow)
{
	Wound *it;

	g_return_val_if_fail (LRG_IS_BLEEDING (self) && flow != NULL, FALSE);
	it = wound_at (self, wound);
	if (it != NULL)
		*flow = it->flow;
	else
		memset (flow, 0, sizeof *flow);
	return it != NULL;
}

void
lrg_bleeding_press (LrgBleeding *self,
                    guint        wound,
                    gdouble      pressure)
{
	Wound *it;

	g_return_if_fail (LRG_IS_BLEEDING (self));
	it = wound_at (self, wound);
	if (it != NULL && !isnan (pressure))
		it->pressed = CLAMP (pressure, 0.0, 1e7);
}

void
lrg_bleeding_dress (LrgBleeding *self,
                    guint        wound,
                    gdouble      share)
{
	Wound *it;

	g_return_if_fail (LRG_IS_BLEEDING (self));
	it = wound_at (self, wound);
	if (it != NULL && !isnan (share))
		it->dressed = CLAMP (share, 0.0, 1.0);
}

/* ==========================================================================
 * Out of a wound
 * ========================================================================== */

/* m3/s out of a vessel of radius @r, open by @area, under @pressure: along it by
 * Poiseuille, out of it as from an orifice; p = a q + b q^2. */
static gdouble
out_of_vessel (gdouble pressure,
               gdouble r,
               gdouble area)
{
	const gdouble a = r > 0.0 ? 8.0 * VISCOSITY * FEED / (G_PI * r * r * r * r) : 0.0;
	const gdouble b = 0.5 * DENSITY / (ORIFICE * ORIFICE * area * area);

	return pressure > 0.0 && area > 0.0 ? (sqrt (a * a + 4.0 * b * pressure) - a) / (2.0 * b) : 0.0;
}

static void
bleed (LrgBleeding *self,
       Wound       *wound,
       gdouble      mean,
       gdouble      now,
       gdouble      dt)
{
	LrgWoundSettings    *settings = self->settings;
	const LrgWoundTrack *track = &wound->track;
	const gdouble        power = _lrg_wound_settings_k (settings, WOUND_K_CLOT_POWER);
	const gdouble        age = wound->flow.age + 0.5 * dt;
	const gdouble        open_small = 1.0 / (1.0 + pow (age / _lrg_wound_settings_k (settings, WOUND_K_CLOT_TIME), power));
	const gdouble        open_vein = 1.0 / (1.0 + pow (age / _lrg_wound_settings_k (settings, WOUND_K_CLOT_TIME_VEIN), power));
	const gdouble        limb = _lrg_wound_settings_k (settings, WOUND_K_OUTSIDE_LIMB);
	const gdouble        deep = track->trunk ? _lrg_wound_settings_k (settings, WOUND_K_OUTSIDE_TRUNK) : limb;
	const gdouble        seep = _lrg_wound_settings_k (settings, WOUND_K_SEEP) * MAX (mean - wound->pressed, 0.0) / USUAL * open_small
	                            * (track->outcome == LRG_WOUND_OUTCOME_GRAZE ? _lrg_wound_settings_k (settings, WOUND_K_GRAZE_SEEP) : 1.0);
	const gdouble        in2 = track->hole_in * track->hole_in;
	const gdouble        out2 = track->hole_out * track->hole_out;
	gdouble              artery;
	gdouble              small;
	gdouble              large;
	gdouble              out;
	gdouble              all;
	gdouble              cut;

	/* a clot in an artery holds only when little drives it */
	artery = track->artery_opening * _lrg_wound_settings_k (settings, WOUND_K_ARTERY_SPASM) * (mean < 0.5 * USUAL ? open_vein : 1.0);
	artery = MIN (out_of_vessel (now - wound->pressed, track->artery_radius, artery), 0.8 * OUTPUT * self->normal / 5.25e-3 * mean / USUAL);
	small = seep * track->torn;
	large = artery + seep * ORGANS * track->organ_torn
	        + out_of_vessel (MIN (_lrg_wound_settings_k (settings, WOUND_K_VEIN_PRESSURE), mean) - wound->pressed, 0.0, 0.5 * track->vein_opening * open_vein);
	small *= 1.0 - wound->dressed;
	large *= 1.0 - wound->dressed;
	artery *= 1.0 - wound->dressed;
	all = small + large;
	cut = all * dt > self->volume ? self->volume / (all * dt) : 1.0;
	/* nothing comes out through skin that is whole */
	out = track->outcome == LRG_WOUND_OUTCOME_CLOSED ? 0.0 : (small * limb + large * deep) * cut * dt;
	wound->flow.rate = all * cut;
	wound->flow.arterial = artery * cut;
	wound->flow.clot = 1.0 - open_small;
	wound->flow.inside += all * cut * dt - out;
	wound->flow.kept += all * cut * dt - out;
	wound->flow.back += in2 + out2 > 0.0 ? out * out2 / (in2 + out2) : 0.0;
	wound->flow.front += in2 + out2 > 0.0 ? out * in2 / (in2 + out2) : out;
	wound->flow.lost += all * cut * dt;
	wound->flow.age += dt;
	self->volume = MAX (self->volume - all * cut * dt, 0.0);
}

void
lrg_bleeding_advance (LrgBleeding *self,
                      gdouble      dt)
{
	gboolean arteries = FALSE;
	guint    steps;
	guint    n;
	guint    i;

	g_return_if_fail (LRG_IS_BLEEDING (self));

	for (i = 0; i < self->wounds->len; i++)
	{
		LrgBleedingFlow *flow = &wound_at (self, i)->flow;

		flow->inside = flow->front = flow->back = 0.0;
		arteries |= wound_at (self, i)->track.artery_opening > 0.0 && !wound_at (self, i)->stopped;
	}
	if (!isfinite (dt) || !(dt > 0.0))
		return;
	dt = MIN (dt, 1e7);
	/* beats are seen up to some seconds; an hour goes by its mean */
	steps = (guint) CLAMP (ceil (dt / (arteries ? 0.02 : 0.5)), 1.0, 500.0);
	for (n = 0; n < steps; n++)
	{
		const gdouble h = dt / steps;
		gdouble       rate;
		gdouble       pressure;
		gdouble       now;

		heart (1.0 - self->volume / self->normal, &rate, &pressure);
		if (self->still)
			rate = pressure = 0.0;
		now = h * rate / 60.0 < 0.25 ? pressure * pulse (self->beat) / pulse_mean () : pressure;
		self->beat = fmod (self->beat + h * rate / 60.0, 1.0);
		for (i = 0; i < self->wounds->len; i++)
			bleed (self, wound_at (self, i), USUAL * pressure, USUAL * now, h);
	}
	for (i = 0; i < self->wounds->len; i++)
	{
		Wound         *wound = wound_at (self, i);
		const gboolean stopped = wound->flow.rate < DRY;

		if (stopped != wound->stopped)
		{
			wound->stopped = stopped;
			if (stopped)
				g_signal_emit (self, signals[SIGNAL_STOPPED], 0, i);
		}
	}
	i = lrg_bleeding_get_stage (self);
	if (i != self->stage)
	{
		self->stage = i;
		g_signal_emit (self, signals[SIGNAL_STAGE], 0, i);
	}
}

void
lrg_bleeding_give (LrgBleeding *self,
                   gdouble      volume)
{
	g_return_if_fail (LRG_IS_BLEEDING (self));
	if (isfinite (volume) && volume > 0.0)
		self->volume = MIN (self->volume + volume, self->normal);
}

gdouble
lrg_bleeding_get_volume (LrgBleeding *self)
{
	g_return_val_if_fail (LRG_IS_BLEEDING (self), 0.0);
	return self->volume;
}

gdouble
lrg_bleeding_get_loss (LrgBleeding *self)
{
	g_return_val_if_fail (LRG_IS_BLEEDING (self), 0.0);
	return CLAMP (1.0 - self->volume / self->normal, 0.0, 1.0);
}

gdouble
lrg_bleeding_get_pressure (LrgBleeding *self,
                           gboolean     mean)
{
	gdouble rate;
	gdouble pressure;

	g_return_val_if_fail (LRG_IS_BLEEDING (self), 0.0);
	heart (lrg_bleeding_get_loss (self), &rate, &pressure);
	if (self->still)
		return 0.0;
	return USUAL * pressure * (mean ? 1.0 : pulse (self->beat) / pulse_mean ());
}

void
lrg_bleeding_set_beating (LrgBleeding *self,
                          gboolean     beating)
{
	g_return_if_fail (LRG_IS_BLEEDING (self));
	self->still = !beating;
}

gdouble
lrg_bleeding_get_heart_rate (LrgBleeding *self)
{
	gdouble rate;
	gdouble pressure;

	g_return_val_if_fail (LRG_IS_BLEEDING (self), 0.0);
	heart (lrg_bleeding_get_loss (self), &rate, &pressure);
	if (self->still)
		return 0.0;
	return rate;
}

guint
lrg_bleeding_get_stage (LrgBleeding *self)
{
	const gdouble loss = lrg_bleeding_get_loss (self);

	return loss <= 0.15 ? 1 : loss <= 0.30 ? 2 : loss <= 0.40 ? 3 : 4;
}

/* ==========================================================================
 * Saves
 * ========================================================================== */

GBytes *
lrg_bleeding_save (LrgBleeding *self)
{
	GVariantBuilder     builder;
	g_autoptr(GVariant) all = NULL;
	guint               i;

	g_return_val_if_fail (LRG_IS_BLEEDING (self), NULL);

	g_variant_builder_init (&builder, G_VARIANT_TYPE ("a" SAVE_WOUND));
	for (i = 0; i < self->wounds->len; i++)
	{
		const Wound *wound = wound_at (self, i);

		g_variant_builder_add (&builder, "(@" LRG_WOUND_TRACK_VARIANT "ddddd)", _lrg_wound_track_to_variant (&wound->track),
		                       wound->flow.age, wound->flow.lost, wound->flow.kept, wound->pressed, wound->dressed);
	}
	all = g_variant_ref_sink (g_variant_new (SAVE_FORMAT, (guchar) 1, self->normal, self->volume, self->beat, &builder));
	return g_variant_get_data_as_bytes (all);
}

gboolean
lrg_bleeding_load (LrgBleeding  *self,
                   GBytes       *bytes,
                   GError      **error)
{
	g_autoptr(GVariant)     all = NULL;
	g_autoptr(GVariantIter) iter = NULL;
	g_autoptr(GArray)       wounds = g_array_new (FALSE, TRUE, sizeof (Wound));
	GVariant               *track;
	Wound                   wound;
	guchar                  version = 0;
	gdouble                 normal = 0.0;
	gdouble                 volume = 0.0;
	gdouble                 beat = 0.0;
	gboolean                good;

	g_return_val_if_fail (LRG_IS_BLEEDING (self) && bytes != NULL, FALSE);

	all = g_variant_ref_sink (g_variant_new_from_bytes (G_VARIANT_TYPE (SAVE_FORMAT), bytes, FALSE));
	good = g_variant_is_normal_form (all);
	if (good)
		g_variant_get (all, SAVE_FORMAT, &version, &normal, &volume, &beat, &iter);
	/* the largest body there is has 70 m3 */
	good = good && version == 1 && isfinite (normal) && normal > 0.0 && normal <= MOST_BLOOD && isfinite (volume) && volume >= 0.0 && volume <= normal
	       && isfinite (beat) && beat >= 0.0 && beat <= 1.0;
	memset (&wound, 0, sizeof wound);
	while (good && g_variant_iter_next (iter, "(@" LRG_WOUND_TRACK_VARIANT "ddddd)", &track, &wound.flow.age, &wound.flow.lost, &wound.flow.kept, &wound.pressed, &wound.dressed))
	{
		good = _lrg_wound_track_from_variant (&wound.track, track) && isfinite (wound.flow.age) && wound.flow.age >= 0.0 && isfinite (wound.flow.lost)
		       && wound.flow.lost >= 0.0 && isfinite (wound.flow.kept) && wound.flow.kept >= 0.0 && isfinite (wound.pressed) && wound.pressed >= 0.0 && wound.dressed >= 0.0 && wound.dressed <= 1.0
		       && wounds->len < MOST_WOUNDS;
		g_variant_unref (track);
		if (good)
			g_array_append_val (wounds, wound);
	}
	if (!good)
	{
		g_set_error_literal (error, LRG_ANATOMY_ERROR, LRG_ANATOMY_ERROR_PARSE, "these are no wounds");
		return FALSE;
	}
	g_array_unref (self->wounds);
	self->wounds = g_steal_pointer (&wounds);
	self->normal = normal;
	self->volume = volume;
	self->beat = beat;
	self->stage = lrg_bleeding_get_stage (self);
	/* those that had stopped are not told of again: whether they had follows from the rest */
	{
		gdouble rate;
		gdouble pressure;
		guint   i;

		heart (1.0 - self->volume / self->normal, &rate, &pressure);
		for (i = 0; i < self->wounds->len; i++)
		{
			Wound copy = g_array_index (self->wounds, Wound, i);

			if (!(copy.flow.age > 0.0))
				continue;
			bleed (self, &copy, USUAL * pressure, USUAL * pressure, 1e-9);
			g_array_index (self->wounds, Wound, i).stopped = copy.flow.rate < DRY;
		}
		self->volume = volume;
	}
	return TRUE;
}
