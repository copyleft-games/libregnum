/* lrg-ageing.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A look goes through the months since the last one.  In each of them every law has
 * one rate, the mean over some moments of it, and the amounts grow in closed form:
 * where a month is cut into looks makes no difference to them.  What one thing does
 * to another (a coat that gives way, a crust that reaches the steel) is taken in the
 * middle of a piece.
 */

#include "config.h"

#include <string.h>

#include "lrg-ageing-private.h"
#include "lrg-ageing.h"

#define DEEPEST  (8u)           /* things within things */

typedef struct
{
	gdouble mean;
	gdouble deepest;
} Amount;

typedef struct
{
	guint8         slot;
	gboolean       concerned;
	gdouble        speed;
	gdouble        allowed;         /* by the settings */
	Amount         amount;
	guint          n_numbers;
	gdouble       *numbers;
	/* of the look that is going on */
	guint16        have;
	LrgAgeingRate *rates;           /* 12, or NULL */
} Entry;

/* What was loaded of a law that nobody has registered yet. */
typedef struct
{
	gchar *name;
	Amount amount;
} Stranger;

struct _LrgAgeing
{
	GObject              parent_instance;

	LrgSubstanceAskFunc  ask;
	gpointer             substance;
	GDestroyNotify       destroy;
	gdouble              thickness;
	guint                faces;

	LrgClimate          *climate;
	LrgAgeingSettings   *settings;
	guint                settings_stamp;
	gdouble              time;
	gdouble              speed;
	gdouble              wetness;       /* of its own condition; NaN: as the climate makes it */
	gdouble              temperature;
	gdouble              taken;         /* m, by what is no law */
	gdouble              color[3];      /* NaN: that of the material */

	GArray              *entries;       /* Entry */
	GArray              *strangers;     /* Stranger, or NULL */
	guint                generation;    /* of the laws the numbers are for */
	gint64               asked;         /* the month they were asked in */

	LrgAgeing           *coats[LRG_AGEING_MAX_COATS];
	guint                n_coats;
	gdouble              scratches;     /* m/m2 */
	gdouble              scratch_width;
	gdouble              creep;
	gdouble              scratch_dose;  /* that it had when it was scratched */

	LrgAgeing           *partner;       /* weak */
	gdouble              ratio;
	LrgAgeing           *inside;
	gdouble              cover;

	GArray              *marks;         /* AgeingMark, or NULL */
	gdouble              dose;
	gdouble              loss;
	guint                depth;         /* guards against things that contain themselves */
};

G_DEFINE_FINAL_TYPE (LrgAgeing, lrg_ageing, G_TYPE_OBJECT)

static void
entry_clear (gpointer data)
{
	g_free (((Entry *) data)->numbers);
	g_free (((Entry *) data)->rates);
}

static void
stranger_clear (gpointer data)
{
	g_free (((Stranger *) data)->name);
}

static void
lrg_ageing_dispose (GObject *object)
{
	LrgAgeing *self = LRG_AGEING (object);

	lrg_ageing_remove_coats (self);
	g_clear_object (&self->inside);
	g_clear_weak_pointer (&self->partner);
	g_clear_object (&self->climate);
	g_clear_object (&self->settings);
	G_OBJECT_CLASS (lrg_ageing_parent_class)->dispose (object);
}

static void
lrg_ageing_finalize (GObject *object)
{
	LrgAgeing *self = LRG_AGEING (object);

	if (self->destroy != NULL)
		self->destroy (self->substance);
	g_array_unref (self->entries);
	g_clear_pointer (&self->strangers, g_array_unref);
	g_clear_pointer (&self->marks, g_array_unref);
	G_OBJECT_CLASS (lrg_ageing_parent_class)->finalize (object);
}

static void
lrg_ageing_class_init (LrgAgeingClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_ageing_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_ageing_finalize;
}

static void
lrg_ageing_init (LrgAgeing *self)
{
	self->entries = g_array_new (FALSE, TRUE, sizeof (Entry));
	g_array_set_clear_func (self->entries, entry_clear);
	self->speed = 1.0;
	self->wetness = self->temperature = NAN;
	self->asked = G_MININT64;
	self->color[0] = self->color[1] = self->color[2] = NAN;
}

/* ==========================================================================
 * Numbers
 * ========================================================================== */

static gdouble
ask_new (LrgAgeing   *self,
         const gchar *property)
{
	return self->ask (self->substance, property, AGEING_ROOM, 0.0, 0.0);
}

static Entry *
find_entry (LrgAgeing *self,
            guint      slot,
            gboolean   make)
{
	Entry entry = { 0 };
	guint i;

	for (i = 0; i < self->entries->len; i++)
		if (g_array_index (self->entries, Entry, i).slot == slot)
			return &g_array_index (self->entries, Entry, i);
	if (!make)
		return NULL;
	entry.slot = (guint8) slot;
	entry.speed = 1.0;
	g_array_append_val (self->entries, entry);
	return &g_array_index (self->entries, Entry, self->entries->len - 1);
}

/* how fast each law may be here */
static void
allow (LrgAgeing *self,
       guint      stamp)
{
	guint i;

	for (i = 0; i < self->entries->len; i++)
	{
		Entry *entry = &g_array_index (self->entries, Entry, i);

		entry->allowed = _lrg_ageing_settings_get_law (self->settings, _lrg_ageing_law_get_slot_name (entry->slot));
	}
	self->settings_stamp = stamp;
}

/* Asks the material for all that the laws want of it, when there are other laws than
 * last time or another month. */
static void
prepare (LrgAgeing *self,
         gboolean   again)
{
	const guint generation = _lrg_ageing_law_get_generation ();
	const guint stamp = _lrg_ageing_settings_get_stamp ();
	guint       slot;

	if (self->generation == generation && !again)
	{
		if (self->settings_stamp != stamp)
			allow (self, stamp);
		return;
	}
	self->generation = generation;
	/* laws that have come since something of them was loaded */
	for (slot = self->strangers != NULL ? self->strangers->len : 0; slot-- > 0;)
	{
		const Stranger *stranger = &g_array_index (self->strangers, Stranger, slot);
		const gint      known = _lrg_ageing_law_get_slot (stranger->name);

		if (known < 0)
			continue;
		find_entry (self, (guint) known, TRUE)->amount = stranger->amount;
		g_array_remove_index (self->strangers, slot);
	}
	for (slot = 0; _lrg_ageing_law_get_slot_name (slot) != NULL; slot++)
	{
		LrgAgeingLaw        *law = _lrg_ageing_law_at (slot);
		const gchar * const *names;
		gdouble              first;
		Entry               *entry;
		guint                i;

		if (law == NULL)
		{
			entry = find_entry (self, slot, FALSE);
			if (entry != NULL)
				entry->concerned = FALSE;
			continue;
		}
		names = lrg_ageing_law_get_properties (law);
		first = ask_new (self, names[0]);
		entry = find_entry (self, slot, first > 0.0 && isfinite (first));
		if (entry == NULL)
			continue;
		entry->concerned = first > 0.0 && isfinite (first);
		if (!entry->concerned)
			continue;
		entry->n_numbers = g_strv_length ((gchar **) names);
		entry->numbers = g_renew (gdouble, entry->numbers, entry->n_numbers);
		entry->numbers[0] = first;
		for (i = 1; i < entry->n_numbers; i++)
			entry->numbers[i] = ask_new (self, names[i]);
	}
	allow (self, stamp);
}

LrgAgeing *
lrg_ageing_new (LrgSubstanceAskFunc ask,
                gpointer            substance,
                GDestroyNotify      destroy,
                gdouble             thickness,
                guint               faces)
{
	LrgAgeing *self;

	g_return_val_if_fail (ask != NULL, NULL);
	self = g_object_new (LRG_TYPE_AGEING, NULL);
	self->ask = ask;
	self->substance = substance;
	self->destroy = destroy;
	self->thickness = ageing_within (thickness, 0.0, 1e6);
	self->faces = CLAMP (faces, 1u, 2u);
	self->climate = lrg_climate_new (NULL);
	self->settings = g_object_ref (lrg_ageing_settings_get_default ());
	return self;
}

void
lrg_ageing_set_settings (LrgAgeing         *self,
                         LrgAgeingSettings *settings)
{
	g_return_if_fail (LRG_IS_AGEING (self));
	g_return_if_fail (settings == NULL || LRG_IS_AGEING_SETTINGS (settings));
	if (settings == NULL)
		settings = lrg_ageing_settings_get_default ();
	g_set_object (&self->settings, settings);
	self->settings_stamp = 0;
}

LrgAgeingSettings *
_lrg_ageing_get_settings (LrgAgeing *self)
{
	return self->settings;
}

const gdouble *
_lrg_ageing_get_values (LrgAgeing *self)
{
	return _lrg_ageing_settings_get_values (self->settings);
}

/* the coats that count */
static guint
n_coats (LrgAgeing *self)
{
	return self->n_coats > 0 && _lrg_ageing_get_values (self)[SET_COATS] > 0.0 ? self->n_coats : 0;
}

void
lrg_ageing_set_climate (LrgAgeing  *self,
                        LrgClimate *climate)
{
	guint i;

	g_return_if_fail (LRG_IS_AGEING (self));
	g_return_if_fail (LRG_IS_CLIMATE (climate));
	g_set_object (&self->climate, climate);
	for (i = 0; i < self->n_coats; i++)
		g_set_object (&self->coats[i]->climate, climate);
	if (self->inside != NULL)
		g_set_object (&self->inside->climate, climate);
}

LrgClimate *
lrg_ageing_get_climate (LrgAgeing *self)
{
	g_return_val_if_fail (LRG_IS_AGEING (self), NULL);
	return self->climate;
}

void
lrg_ageing_start (LrgAgeing *self,
                  gdouble    time)
{
	guint i;

	g_return_if_fail (LRG_IS_AGEING (self));
	if (!isfinite (time) || fabs (time) > 1e15)
		return;
	self->time = time;
	for (i = 0; i < self->n_coats; i++)
		self->coats[i]->time = time;
	if (self->inside != NULL)
		self->inside->time = time;
}

/* ==========================================================================
 * Time
 * ========================================================================== */

/* What a law makes of the moments of a month, and of an amount if it asks for it. */
static void
average (LrgAgeing             *self,
         const Entry           *entry,
         LrgAgeingLaw          *law,
         const LrgSurroundings *at,
         guint                  n,
         LrgAgeingRate         *out)
{
	LrgAgeingRate each[64];
	gdouble       sum = 0.0;
	gdouble       slowing = 0.0;
	guint         i;

	memset (out, 0, sizeof *out);
	out->slowing = 1.0;
	n = MIN (n, G_N_ELEMENTS (each));
	for (i = 0; i < n; i++)
	{
		each[i].first = 0.0;
		each[i].slowing = 1.0;
		each[i].least = 0.0;
		LRG_AGEING_LAW_GET_CLASS (law)->get_rate (law, self, entry->numbers, entry->n_numbers, &at[i], entry->amount.deepest, &each[i]);
		each[i].first = ageing_within (each[i].first, 0.0, 1e30);
		each[i].least = ageing_within (each[i].least, 0.0, 1e30);
		each[i].slowing = ageing_within (ageing_or (each[i].slowing, 1.0), 0.05, 4.0);
		sum += each[i].first;
		slowing += each[i].first * each[i].slowing;
		out->least += each[i].least / n;
	}
	if (sum <= 0.0)
		return;
	/* what adds up over changing weather is not the amount but that to the power of
	 * one by its slowing */
	out->slowing = slowing / sum;
	if (fabs (out->slowing - 1.0) < 1e-9)
	{
		out->first = sum / n;
		return;
	}
	for (i = 0; i < n; i++)
		out->first += pow (each[i].first, 1.0 / out->slowing) / n;
	out->first = pow (out->first, out->slowing);
}

/* the rate of @entry in the month that @at stands for */
static LrgAgeingRate
rate_of (LrgAgeing             *self,
         Entry                 *entry,
         LrgAgeingLaw          *law,
         const LrgSurroundings *at,
         guint                  n,
         gint64                 month)
{
	const guint   k = (guint) (((month % 12) + 12) % 12);
	LrgAgeingRate rate;

	if (entry->rates != NULL && (entry->have & (1u << k)) != 0)
		return entry->rates[k];
	average (self, entry, law, at, n, &rate);
	if (entry->rates != NULL && !_lrg_ageing_law_follows_amount (law))
	{
		entry->rates[k] = rate;
		entry->have |= (guint16) (1u << k);
	}
	return rate;
}

/* Lets the laws have their way with a face for some years.  @bare is the share of it
 * they can reach, @corroded a factor for the metals around. */
static void
grow (LrgAgeing             *self,
      const LrgSurroundings *at,
      guint                  n,
      gint64                 month,
      gdouble                years,
      gdouble                bare,
      gdouble                corroded)
{
	const gint corrosion = _lrg_ageing_law_get_slot ("corrosion");
	guint      i;

	years *= self->speed;
	for (i = 0; i < self->entries->len; i++)
	{
		Entry        *entry = &g_array_index (self->entries, Entry, i);
		LrgAgeingLaw *law = _lrg_ageing_law_at (entry->slot);
		LrgAgeingRate rate;
		gdouble       after;
		guint         pieces = 1;
		guint         p;

		if (!entry->concerned || law == NULL || entry->speed * entry->allowed <= 0.0 || bare <= 0.0)
			continue;
		/* one that goes by what there is needs a closer look */
		if (_lrg_ageing_law_follows_amount (law))
			pieces = CLAMP ((guint) ceil (years * 120.0), 1u, 10u);
		for (p = 0; p < pieces; p++)
		{
			rate = rate_of (self, entry, law, at, n, month);
			if (entry->slot == corrosion)
			{
				rate.first *= corroded;
				rate.least *= corroded;
			}
			after = lrg_ageing_rate_after (&rate, entry->amount.deepest, years / pieces * entry->speed * entry->allowed);
			after = MIN (after, 1e30);
			entry->amount.mean += bare * (after - entry->amount.deepest);
			entry->amount.deepest = after;
		}
	}
}

static gdouble
amount_of (LrgAgeing   *self,
           const gchar *law,
           gboolean     deepest)
{
	const gint   slot = _lrg_ageing_law_get_slot (law);
	const Entry *entry = slot >= 0 ? find_entry (self, (guint) slot, FALSE) : NULL;

	return entry == NULL ? 0.0 : deepest ? entry->amount.deepest : entry->amount.mean;
}

/* One property as all laws leave it; the thickness of one face. */
static gdouble
changed_by_laws (LrgAgeing   *self,
                 const gchar *property,
                 gdouble      value,
                 gboolean     deepest)
{
	guint i;

	prepare (self, FALSE);
	for (i = 0; i < self->entries->len; i++)
	{
		const Entry  *entry = &g_array_index (self->entries, Entry, i);
		LrgAgeingLaw *law = _lrg_ageing_law_at (entry->slot);
		const gdouble amount = deepest ? entry->amount.deepest : entry->amount.mean;

		if (entry->concerned && law != NULL && amount > 0.0)
			value = LRG_AGEING_LAW_GET_CLASS (law)->change (law, self, entry->numbers, entry->n_numbers, amount, property, value);
	}
	return value;
}

/* m gone from one face */
static gdouble
face_loss (LrgAgeing *self,
           gboolean   deepest)
{
	return MAX (-changed_by_laws (self, "thickness", 0.0, deepest), 0.0);
}

/* The share of what is under a coat that it leaves bare: nobody paints evenly. */
static gdouble
worn_share (LrgAgeing *coat)
{
	const gdouble gone = face_loss (coat, TRUE) + coat->taken;

	const gdouble *set = _lrg_ageing_get_values (coat);
	const gdouble  holes = MIN (set[SET_COAT_PINHOLES], 0.99);

	if (coat->thickness <= 0.0)
		return 1.0;
	return MAX (0.5 * erfc ((coat->thickness - gone) / (coat->thickness * MAX (set[SET_COAT_SPREAD], 1e-6) * G_SQRT2)) - holes, 0.0) / (1.0 - holes);
}

/* How far below @self is what lies on it or touches it, as a share of what drives
 * all the current there is: 0 for nothing, below 0 when it is above. */
static gdouble
pull (LrgAgeing *self,
      LrgAgeing *other)
{
	const gdouble own = ask_new (self, "electrode-potential");
	const gdouble its = ask_new (other, "electrode-potential");
	const gdouble volts = own - its;
	const gdouble *set = _lrg_ageing_get_values (self);

	if (!isfinite (volts))
		return 0.0;
	return volts >= 0.0 ? ageing_ramp (volts, set[SET_GALVANIC_LOW], set[SET_GALVANIC_FULL]) : -ageing_ramp (-volts, set[SET_GALVANIC_LOW], set[SET_GALVANIC_FULL]);
}

/* The share of it that lies open under its coats from @from on outwards, worn as @worn
 * says.  A scratch goes through all of them at one place.  Beside it rust has lifted the
 * paint, and a coat of a baser metal is still there. */
static gdouble
open_share (LrgAgeing     *self,
            guint          from,
            const gdouble *worn)
{
	const gdouble cut = ageing_within (self->scratches * self->scratch_width, 0.0, 1.0);
	const gdouble lifted = ageing_within (self->scratches * 2.0 * self->creep, 0.0, 1.0 - cut);
	gdouble       all = 1.0;
	gdouble       metal = 1.0;
	guint         k;

	for (k = from; k < n_coats (self); k++)
	{
		all *= worn[k];
		if (lifted > 0.0 && pull (self, self->coats[k]) > 0.0)
			metal *= worn[k];
	}
	return from >= n_coats (self) ? 1.0 : cut + lifted * metal + (1.0 - cut - lifted) * all;
}

/* How fast rust goes under the paint, in m/s where bare metal loses "creep-loss" in its
 * first year: that of the outermost coat that has a "creep-rate", as good as it is. */
gdouble
_lrg_ageing_get_creep_rate (LrgAgeing *self)
{
	const gdouble *set = _lrg_ageing_get_values (self);
	guint          k;

	for (k = n_coats (self); k-- > 0;)
	{
		const gdouble rate = ask_new (self->coats[k], "creep-rate");

		if (isfinite (rate))
			return MAX (rate, 0.0) * set[SET_CREEP] * pow (MAX (set[SET_CREEP_SPREAD], 1.0), 1.0 - 2.0 * CLAMP (set[SET_CREEP_QUALITY], 0.0, 1.0));
	}
	return 0.0;
}

/* How much faster it rusts for another metal beside it, or how much slower. */
gdouble
_lrg_ageing_get_beside (LrgAgeing *self)
{
	const gdouble *set = _lrg_ageing_get_values (self);
	gdouble        p;

	if (self->partner == NULL || !(self->partner->thickness > 0.0) || !(set[SET_GALVANIC] > 0.0))
		return 1.0;
	p = pull (self, self->partner);
	if (p < 0.0)
		return 1.0 - p * self->ratio * set[SET_GALVANIC];
	/* spared as far as the other is large enough */
	return lrg_ageing_get_thickness (self->partner) > 0.0 ? 1.0 - set[SET_CATHODE] * p * ageing_within (self->ratio * 20.0, 0.0, 1.0) : 1.0;
}

/* What a coat of a baser metal leaves of the rust of an open spot, as long as there is some
 * near: 0 for nothing. */
gdouble
_lrg_ageing_get_spared (LrgAgeing *self)
{
	gdouble left = 1.0;
	guint   k;

	if (!(_lrg_ageing_get_values (self)[SET_GALVANIC] > 0.0))
		return 1.0;
	for (k = 0; k < n_coats (self); k++)
	{
		const gdouble p = pull (self, self->coats[k]);

		if (p > 0.0)
			left *= 1.0 - p * ageing_ramp (1.0 - worn_share (self->coats[k]), 0.02, 0.15);
	}
	return left;
}

/* How much zinc between paint and steel leaves of the creep: it slows it for as long as it
 * is there, and does not stop it. */
gdouble
_lrg_ageing_get_creep_slowed (LrgAgeing *self)
{
	const gdouble left = ageing_within (_lrg_ageing_get_values (self)[SET_CREEP_ZINC], 0.0, 1.0);

	return left + (1.0 - left) * _lrg_ageing_get_spared (self);
}

static void advance_piece (LrgAgeing             *self,
                           const LrgSurroundings *at,
                           guint                  n,
                           gint64                 month,
                           gdouble                years,
                           gdouble                time);

static void
advance_inside (LrgAgeing             *self,
                const LrgSurroundings *at,
                guint                  n,
                gint64                 month,
                gdouble                years,
                gdouble                time,
                const gdouble         *before)
{
	const gdouble   after[2] = { amount_of (self, "carbonation", TRUE), amount_of (self, "salting", TRUE) };
	const gdouble   spent = face_loss (self, TRUE) + self->taken;
	const gdouble   cover = MAX (self->cover - spent, 0.0);
	LrgSurroundings in[64];
	gdouble         share = 0.0;
	guint           i;

	for (i = 0; i < 2; i++)
		if (after[i] >= cover)
			share = MAX (share, before[i] >= cover ? 1.0 : (after[i] - cover) / MAX (after[i] - before[i], 1e-30));
	/* once it is cracked open everything gets in */
	if (lrg_ageing_get_crack_width (self) > 3e-4)
		share = 1.0;
	if (share <= 0.0)
		return;
	/* damp, in the dark, out of the rain and the wind; the salt that came so far */
	n = MIN (n, G_N_ELEMENTS (in));
	for (i = 0; i < n; i++)
	{
		in[i] = at[i];
		in[i].humidity = MAX (at[i].humidity, at[i].rain > 0.0 ? 0.80 : 0.0);
		in[i].rain = in[i].sun = in[i].flow = in[i].immersion = 0.0;
		in[i].sulphur = 5.0;
		in[i].salt = after[1] >= cover ? 60.0 : 3.0;
		in[i].oxygen = at[i].oxygen * (1.0 - 0.95 * at[i].immersion);
	}
	advance_piece (self->inside, in, n, month, years * MIN (share, 1.0) * self->speed, time);
}

static void
mark (LrgAgeing *self,
      gdouble    time)
{
	AgeingMark m;

	m.time = time;
	m.dose = self->dose;
	m.loss = self->loss;
	m.coat = n_coats (self) > 0 ? face_loss (self->coats[self->n_coats - 1], TRUE) + self->coats[self->n_coats - 1]->taken : 0.0;
	m.creep = self->creep;
	/* the last one goes on until its month is over */
	if (self->marks->len > 1)
	{
		AgeingMark   *last = &g_array_index (self->marks, AgeingMark, self->marks->len - 1);
		const gdouble months = last->time / AGEING_MONTH;

		if (fabs (months - rint (months)) > 1e-6)
		{
			*last = m;
			return;
		}
	}
	g_array_append_val (self->marks, m);
}

static void
advance_piece (LrgAgeing             *self,
               const LrgSurroundings *at,
               guint                  n,
               gint64                 month,
               gdouble                years,
               gdouble                time)
{
	const gdouble before[2] = { amount_of (self, "carbonation", TRUE), amount_of (self, "salting", TRUE) };
	const gint    slot = _lrg_ageing_law_get_slot ("corrosion");
	Entry        *entry = find_entry (self, (guint) slot, FALSE);
	LrgAgeingLaw *corrosion = _lrg_ageing_law_at ((guint) slot);
	LrgAgeingRate rate = { 0.0, 1.0, 0.0 };
	const gdouble *set = _lrg_ageing_get_values (self);
	const gdouble slowed = _lrg_ageing_get_creep_slowed (self);
	gdouble       worn[LRG_AGEING_MAX_COATS];
	gdouble       bare = 1.0;
	gdouble       corroded = 1.0;
	gdouble       beside;
	guint         k;

	if (entry != NULL && entry->concerned && corrosion != NULL && entry->allowed > 0.0)
		rate = rate_of (self, entry, corrosion, at, n, month);

	/* the coats, from the outermost in */
	for (k = n_coats (self); k-- > 0;)
	{
		LrgAgeing *coat = self->coats[k];

		worn[k] = worn_share (coat);

		prepare (coat, FALSE);
		grow (coat, at, n, month, years * self->speed, bare, 1.0);
		worn[k] = 0.5 * (worn[k] + worn_share (coat));
		/* a baser metal goes on in its stead for as long as there is some near */
		if (set[SET_GALVANIC] > 0.0 && pull (self, coat) > 0.0)
			corroded *= 1.0 - pull (self, coat) * ageing_ramp (1.0 - worn_share (coat), 0.02, 0.15);
		bare = open_share (self, k, worn);
	}

	/* a neighbour of another metal, where one water wets both */
	beside = _lrg_ageing_get_beside (self);
	corroded *= beside;

	/* what an open spot goes through, for maps; and the rust that creeps under what
	 * is around it, as fast as there is any */
	if (rate.first > 0.0)
	{
		const gdouble y = years * self->speed * entry->speed * entry->allowed;
		const gdouble usual = MAX (set[SET_CREEP_LOSS], 1e-3) * 1e-6;

		if (n_coats (self) > 0)
			self->creep += _lrg_ageing_get_creep_rate (self) * LRG_YEAR * MIN (rate.first * beside / usual, 100.0) * slowed * y;
		self->creep = MIN (self->creep, 1e3);
		rate.first *= corroded;
		rate.least *= corroded;
		self->dose += pow (rate.first, 1.0 / rate.slowing) * y;
		self->loss = lrg_ageing_rate_after (&rate, self->loss, y);
	}

	grow (self, at, n, month, years, bare, corroded);
	if (self->inside != NULL && self->depth < DEEPEST)
	{
		self->inside->depth = self->depth + 1;
		prepare (self->inside, FALSE);
		advance_inside (self, at, n, month, years, time, before);
		self->inside->depth = 0;
	}
	if (self->marks != NULL)
		mark (self, time);
}

/* The rates of the twelve months are kept for a look over years. */
static void
keep_rates (LrgAgeing *self,
            gboolean   keep)
{
	guint i;

	for (i = 0; i < self->entries->len; i++)
	{
		Entry *entry = &g_array_index (self->entries, Entry, i);

		g_clear_pointer (&entry->rates, g_free);
		entry->have = 0;
		if (keep)
			entry->rates = g_new (LrgAgeingRate, 12);
	}
}

void
_lrg_ageing_set_state (LrgAgeing *self,
                       gdouble    wetness,
                       gdouble    temperature)
{
	self->wetness = isfinite (wetness) ? MAX (wetness, 0.0) : NAN;
	self->temperature = isfinite (temperature) && temperature > 0.0 ? temperature : NAN;
}

/* the moments of a month, with what the thing itself knows better */
static const LrgSurroundings *
moments (LrgAgeing       *self,
         gint64           month,
         LrgSurroundings *own,
         guint           *out_n)
{
	const LrgSurroundings *at = _lrg_climate_get_month (self->climate, month, out_n);
	guint                  i;

	*out_n = MIN (*out_n, 64u);
	if (isnan (self->wetness) && isnan (self->temperature))
		return at;
	for (i = 0; i < *out_n; i++)
	{
		own[i] = at[i];
		if (!isnan (self->wetness))
			own[i].wetness = self->wetness;
		if (!isnan (self->temperature))
			own[i].temperature = self->temperature;
	}
	return own;
}

/* whether anything happens to it, or to what is on and in it */
static gboolean
ages (LrgAgeing *self,
      guint      depth)
{
	guint k;

	if (_lrg_ageing_settings_ages (self->settings))
		return TRUE;
	for (k = 0; k < self->n_coats && depth < DEEPEST; k++)
		if (ages (self->coats[k], depth + 1))
			return TRUE;
	return self->inside != NULL && depth < DEEPEST && ages (self->inside, depth + 1);
}

void
lrg_ageing_look (LrgAgeing *self,
                 gdouble    time)
{
	LrgSurroundings own[64];
	gint64   month;
	gboolean keep;
	guint    i;

	g_return_if_fail (LRG_IS_AGEING (self));
	/* no number, or the past */
	if (!(time > self->time) || time > 1e15)
		return;
	if (!ages (self, 0))
	{
		lrg_ageing_start (self, time);
		return;
	}
	month = (gint64) floor (self->time / AGEING_MONTH);
	prepare (self, month != self->asked || time >= (month + 1) * AGEING_MONTH);
	for (i = 0; i < self->n_coats; i++)
		prepare (self->coats[i], month != self->asked || time >= (month + 1) * AGEING_MONTH);
	self->asked = (gint64) floor (time / AGEING_MONTH);
	keep = time - self->time > 3.0 * AGEING_MONTH && _lrg_climate_is_yearly (self->climate);
	if (keep)
	{
		keep_rates (self, TRUE);
		for (i = 0; i < self->n_coats; i++)
			keep_rates (self->coats[i], TRUE);
	}
	if (self->marks != NULL && self->marks->len == 0)
		mark (self, self->time);
	while (self->time < time)
	{
		/* a thousand years are looked at by the year; so are the ages that a game's own weather
		 * goes back to, or a save that says so would never end */
		const gint64           pace = time - self->time > (keep ? 200.0 : 2000.0) * LRG_YEAR && month % 12 == 0 ? 12 : 1;
		const gdouble          end = MIN ((gdouble) (month + 1) * AGEING_MONTH, time);
		const LrgSurroundings *at;
		guint                  n;

		if (end > self->time)
		{
			at = moments (self, month, own, &n);
			advance_piece (self, at, n, month, (end - self->time) / LRG_YEAR, end);
			self->time = end;
		}
		if (end >= time)
			break;
		month++;
		/* the rest of a long time goes by in jumps of many years, each month of them at
		 * once: only what is slow is left by then */
		if (pace == 12)
		{
			const gdouble jump = floor ((time - self->time) / LRG_YEAR / 100.0);

			if (jump >= 1.0 && month % 12 == 1)
			{
				guint m;

				for (m = 0; m < 12; m++)
				{
					at = moments (self, month + m, own, &n);
					advance_piece (self, at, n, month + m, jump / 12.0, self->time + jump * LRG_YEAR * (m + 1) / 12.0);
				}
				self->time += jump * LRG_YEAR;
				month = (gint64) floor (self->time / AGEING_MONTH + 0.5);
			}
		}
	}
	self->time = time;
	for (i = 0; i < self->n_coats; i++)
		self->coats[i]->time = time;
	if (self->inside != NULL)
		self->inside->time = time;
	if (keep)
	{
		keep_rates (self, FALSE);
		for (i = 0; i < self->n_coats; i++)
			keep_rates (self->coats[i], FALSE);
	}
}

gdouble
lrg_ageing_get_time (LrgAgeing *self)
{
	g_return_val_if_fail (LRG_IS_AGEING (self), 0.0);
	return self->time;
}

void
lrg_ageing_set_speed (LrgAgeing   *self,
                      const gchar *law,
                      gdouble      speed)
{
	gint slot;

	g_return_if_fail (LRG_IS_AGEING (self));
	speed = ageing_within (speed, 0.0, 1e6);
	if (law == NULL)
	{
		self->speed = speed;
		return;
	}
	slot = _lrg_ageing_law_get_slot (law);
	if (slot < 0)
		return;
	find_entry (self, (guint) slot, TRUE)->speed = speed;
	self->generation = 0;
}

gdouble
lrg_ageing_get_amount (LrgAgeing   *self,
                       const gchar *law,
                       gdouble     *out_deepest)
{
	g_return_val_if_fail (LRG_IS_AGEING (self), 0.0);
	g_return_val_if_fail (law != NULL, 0.0);
	if (out_deepest != NULL)
		*out_deepest = amount_of (self, law, TRUE);
	return amount_of (self, law, FALSE);
}

void
lrg_ageing_set_amount (LrgAgeing   *self,
                       const gchar *law,
                       gdouble      amount)
{
	gint   slot;
	Entry *entry;

	g_return_if_fail (LRG_IS_AGEING (self));
	g_return_if_fail (law != NULL);
	slot = _lrg_ageing_law_get_slot (law);
	if (slot < 0)
		return;
	entry = find_entry (self, (guint) slot, TRUE);
	entry->amount.mean = entry->amount.deepest = ageing_within (amount, 0.0, 1e30);
	self->generation = 0;
}

/* ==========================================================================
 * What is left
 * ========================================================================== */

gdouble
lrg_ageing_get_thickness (LrgAgeing *self)
{
	g_return_val_if_fail (LRG_IS_AGEING (self), 0.0);
	return MAX (self->thickness - self->taken - self->faces * face_loss (self, FALSE), 0.0);
}

gdouble
_lrg_ageing_get_first_year (LrgAgeing *self,
                            gdouble   *out_slowing)
{
	const gint    slot = _lrg_ageing_law_get_slot ("corrosion");
	LrgAgeingLaw *law = slot >= 0 ? _lrg_ageing_law_at ((guint) slot) : NULL;
	Entry        *entry;
	gdouble       sum = 0.0;
	gdouble       slowing = 0.0;
	guint         month, n;

	*out_slowing = 0.523;
	prepare (self, FALSE);
	entry = slot >= 0 ? find_entry (self, (guint) slot, FALSE) : NULL;
	if (entry == NULL || law == NULL || !entry->concerned)
		return 0.0;
	for (month = 0; month < 12; month++)
	{
		LrgSurroundings        own[64];
		LrgAgeingRate          rate;
		const LrgSurroundings *at = moments (self, month, own, &n);

		average (self, entry, law, at, n, &rate);
		if (rate.first <= 0.0)
			continue;
		slowing += rate.slowing / 12.0;
		sum += pow (rate.first, 1.0 / rate.slowing) / 12.0;
	}
	if (sum <= 0.0)
		return 0.0;
	*out_slowing = ageing_within (slowing, 0.05, 1.0);
	return pow (sum, *out_slowing) * pow (self->speed * entry->speed * lrg_ageing_settings_get (self->settings, "corrosion"), *out_slowing);
}

gdouble
_lrg_ageing_get_corroded (LrgAgeing *self)
{
	return self->faces * amount_of (self, "corrosion", FALSE);
}

gdouble
_lrg_ageing_get_rot_left (LrgAgeing *self)
{
	const gint    slot = _lrg_ageing_law_get_slot ("rot");
	const Entry  *entry = slot >= 0 ? find_entry (self, (guint) slot, FALSE) : NULL;
	LrgAgeingLaw *law = slot >= 0 ? _lrg_ageing_law_at ((guint) slot) : NULL;

	if (entry == NULL || law == NULL || !entry->concerned)
		return 1.0;
	return LRG_AGEING_LAW_GET_CLASS (law)->change (law, self, entry->numbers, entry->n_numbers, entry->amount.mean, "tensile-strength", 1.0);
}

gdouble
lrg_ageing_get_new_thickness (LrgAgeing *self)
{
	g_return_val_if_fail (LRG_IS_AGEING (self), 0.0);
	return self->thickness;
}

void
lrg_ageing_take (LrgAgeing *self,
                 gdouble    depth)
{
	guint k;

	g_return_if_fail (LRG_IS_AGEING (self));
	depth = ageing_within (depth, 0.0, 1e6);
	for (k = self->n_coats; k-- > 0 && depth > 0.0;)
	{
		const gdouble there = lrg_ageing_get_thickness (self->coats[k]);

		self->coats[k]->taken += depth;
		depth -= MIN (there, depth);
	}
	self->taken = MIN (self->taken + depth, 1e6);
}

gdouble
lrg_ageing_rub (LrgAgeing *self,
                gdouble    pressure,
                gdouble    way,
                gdouble    wear)
{
	gdouble deep = 0.0;
	guint   k;

	g_return_val_if_fail (LRG_IS_AGEING (self), 0.0);
	pressure = ageing_within (pressure, 0.0, 1e12);
	way = ageing_within (way, 0.0, 1e15) * MIN (_lrg_ageing_get_values (self)[SET_RUBBING], 1e6);
	/* from the outermost in, each by its own hardness, until the way is used up */
	for (k = self->n_coats + 1; k-- > 0 && way > 0.0;)
	{
		LrgAgeing    *thing = k > 0 ? self->coats[k - 1] : self;
		const gdouble number = isfinite (wear) ? wear : ask_new (thing, "wear");
		const gdouble hard = ask_new (thing, "hardness");
		const gdouble there = lrg_ageing_get_thickness (thing);
		gdouble       each;

		if (there <= 0.0)
			continue;
		if (!(number > 0.0) || !(hard > 0.0))
			break;
		each = number * pressure / hard;
		if (each * way < there)
		{
			thing->taken += each * way;
			return deep + each * way;
		}
		thing->taken += there;
		deep += there;
		way -= there / each;
	}
	return deep;
}

gdouble
lrg_ageing_get_bare_share (LrgAgeing *self)
{
	gdouble worn[LRG_AGEING_MAX_COATS];
	guint   k;

	g_return_val_if_fail (LRG_IS_AGEING (self), 1.0);
	for (k = 0; k < n_coats (self); k++)
		worn[k] = worn_share (self->coats[k]);
	return open_share (self, 0, worn);
}

gdouble
lrg_ageing_get_creep (LrgAgeing *self)
{
	g_return_val_if_fail (LRG_IS_AGEING (self), 0.0);
	return self->creep;
}

gdouble
lrg_ageing_get_crack_width (LrgAgeing *self)
{
	const gdouble *set;
	gdouble        lost, first;

	g_return_val_if_fail (LRG_IS_AGEING (self), 0.0);
	set = _lrg_ageing_get_values (self);
	if (self->inside == NULL || self->inside->thickness <= 0.0)
		return 0.0;
	lost = 1e6 * face_loss (self->inside, FALSE);
	first = set[SET_CRACK_FIRST] + set[SET_CRACK_COVER] * self->cover / self->inside->thickness;
	return lost > first ? 1e-6 * (50.0 + set[SET_CRACK_OPENS] * (lost - first)) : 0.0;
}

static gdouble
own_color (LrgAgeing *self,
           guint      c)
{
	static const gchar * const names[] = { "red", "green", "blue" };

	return isfinite (self->color[c]) ? self->color[c] : ageing_or (ask_new (self, names[c]), 0.55);
}

gdouble
lrg_ageing_ask (gpointer     ageing,
                const gchar *property,
                gdouble      temperature,
                gdouble      wetness,
                gdouble      rate)
{
	LrgAgeing *self = ageing;
	gdouble    value;
	guint      c;

	g_return_val_if_fail (LRG_IS_AGEING (self), NAN);
	g_return_val_if_fail (property != NULL, NAN);
	if (strcmp (property, "thickness") == 0)
		return lrg_ageing_get_thickness (self);
	if (strcmp (property, "crack-width") == 0)
		return lrg_ageing_get_crack_width (self);
	if (strcmp (property, "bare-share") == 0)
		return lrg_ageing_get_bare_share (self);
	if (strcmp (property, "pit-depth") == 0 || strcmp (property, "crust-depth") == 0)
		return changed_by_laws (self, property, 0.0, TRUE);
	if (strcmp (property, "crust") == 0 || strcmp (property, "crust-metal") == 0)
		return self->faces * changed_by_laws (self, property, 0.0, FALSE);
	for (c = 0; c < 3; c++)
		if (strcmp (property, c == 0 ? "red" : c == 1 ? "green" : "blue") == 0)
		{
			/* the outermost of it that is seen, each over what is under it */
			gdouble worn[LRG_AGEING_MAX_COATS];
			gdouble open;
			guint   k;

			for (k = 0; k < n_coats (self); k++)
				worn[k] = worn_share (self->coats[k]);
			open = open_share (self, 0, worn);
			value = open * ageing_within (changed_by_laws (self, property, own_color (self, c), TRUE), 0.0, 1.0);
			for (k = 0; k < n_coats (self); k++)
			{
				const gdouble above = open_share (self, k + 1, worn);

				value += MAX (above - open, 0.0) * ageing_within (changed_by_laws (self->coats[k], property, own_color (self->coats[k], c), TRUE), 0.0, 1.0);
				open = above;
			}
			return MIN (value, 1.0);
		}
	value = self->ask (self->substance, property, temperature, wetness, rate);
	return isfinite (value) ? changed_by_laws (self, property, value, FALSE) : value;
}

void
lrg_ageing_set_color (LrgAgeing *self,
                      gdouble    red,
                      gdouble    green,
                      gdouble    blue)
{
	g_return_if_fail (LRG_IS_AGEING (self));
	self->color[0] = ageing_within (red, 0.0, 1.0);
	self->color[1] = ageing_within (green, 0.0, 1.0);
	self->color[2] = ageing_within (blue, 0.0, 1.0);
}

gdouble
lrg_ageing_get_mass (LrgAgeing *self,
                     gdouble   *out_crust,
                     gdouble   *out_washed)
{
	gdouble was, left, metal;

	g_return_val_if_fail (LRG_IS_AGEING (self), 0.0);
	was = self->thickness * ageing_or (ask_new (self, "density"), 1000.0);
	left = lrg_ageing_get_thickness (self) * ageing_or (lrg_ageing_ask (self, "density", AGEING_ROOM, 0.0, 0.0), 1000.0);
	/* what has rusted through can give no more */
	metal = MIN (self->faces * changed_by_laws (self, "crust-metal", 0.0, FALSE), MAX (was - left, 0.0));
	if (out_crust != NULL)
		*out_crust = metal * MAX (ageing_or (ask_new (self, "rust-gain"), 1.0), 1.0);
	if (out_washed != NULL)
		*out_washed = MAX (was - left - metal, 0.0);
	return left;
}

void
_lrg_ageing_get_shade (LrgAgeing *self,
                       gdouble    loss,
                       gdouble   *out_color)
{
	static const gchar * const names[] = { "red", "green", "blue" };
	const gint corrosion = _lrg_ageing_law_get_slot ("corrosion");
	guint      c;
	guint      i;

	prepare (self, FALSE);
	for (c = 0; c < 3; c++)
	{
		gdouble value = own_color (self, c);

		for (i = 0; i < self->entries->len; i++)
		{
			const Entry  *entry = &g_array_index (self->entries, Entry, i);
			LrgAgeingLaw *law = _lrg_ageing_law_at (entry->slot);
			const gdouble amount = entry->slot == corrosion ? loss : entry->amount.deepest;

			if (entry->concerned && law != NULL && amount > 0.0)
				value = LRG_AGEING_LAW_GET_CLASS (law)->change (law, self, entry->numbers, entry->n_numbers, amount, names[c], value);
		}
		out_color[c] = ageing_within (value, 0.0, 1.0);
	}
}

void
_lrg_ageing_get_look (LrgAgeing  *self,
                      AgeingLook *out)
{
	static const gchar * const young[] = { "rust-red", "rust-green", "rust-blue" };
	const LrgAgeing *top = n_coats (self) > 0 ? self->coats[n_coats (self) - 1] : NULL;
	LrgSurroundings  mean;
	guint            c;
	guint            k;

	memset (out, 0, sizeof *out);
	lrg_climate_get_mean (self->climate, &mean);
	out->thickness = MAX (self->thickness / self->faces, 0.0);
	out->dose = self->dose;
	out->loss = self->loss;
	out->slowing = ageing_within (ageing_or (ask_new (self, "corrosion-slowing"), 0.523), 0.05, 1.0);
	out->washes = ageing_within (ageing_or (ask_new (self, "rust-washes"), 0.3), 0.0, 1.0) * ageing_ramp (mean.rain * LRG_YEAR, 0.0, 0.3);
	/* crust is loose: some 2500 kg/m3 with its pores */
	out->swells = (1.0 - out->washes) * MAX (ageing_or (ask_new (self, "rust-gain"), 1.0), 1.0) * ageing_or (ask_new (self, "density"), 1000.0) / 2500.0;
	out->n_coats = n_coats (self);
	out->spread = _lrg_ageing_get_values (self)[SET_COAT_SPREAD];
	out->worn = 1.0;
	for (k = 0; k < n_coats (self); k++)
	{
		out->worn *= worn_share (self->coats[k]);
		out->coat_left += lrg_ageing_get_thickness (self->coats[k]);
	}
	out->coat = top != NULL ? top->thickness : 0.0;
	out->scratched = self->scratches > 0.0;
	out->scratch_width = self->scratch_width;
	out->scratch_dose = self->scratch_dose;
	for (c = 0; c < 3; c++)
		out->stain[c] = ageing_within (ageing_or (ask_new (self, young[c]), 0.55), 0.0, 1.0);
	if (top != NULL)
		_lrg_ageing_get_shade (self->coats[n_coats (self) - 1], 0.0, out->color);
}

/* ==========================================================================
 * Coats and neighbours
 * ========================================================================== */

/* whether @thing is @self or somewhere in it */
static gboolean
holds (LrgAgeing *thing,
       LrgAgeing *self,
       guint      depth)
{
	guint k;

	if (thing == self || depth >= DEEPEST)
		return TRUE;
	for (k = 0; k < thing->n_coats; k++)
		if (holds (thing->coats[k], self, depth + 1))
			return TRUE;
	return thing->inside != NULL && holds (thing->inside, self, depth + 1);
}

gboolean
lrg_ageing_add_coat (LrgAgeing *self,
                     LrgAgeing *coat)
{
	g_return_val_if_fail (LRG_IS_AGEING (self), FALSE);
	g_return_val_if_fail (LRG_IS_AGEING (coat), FALSE);
	if (self->n_coats == LRG_AGEING_MAX_COATS || holds (coat, self, 0))
		return FALSE;
	/* a new coat closes what was scratched */
	self->scratches = self->creep = 0.0;
	coat->faces = 1;
	coat->time = self->time;
	g_set_object (&coat->climate, self->climate);
	self->coats[self->n_coats++] = g_object_ref (coat);
	return TRUE;
}

LrgAgeing *
lrg_ageing_get_coat (LrgAgeing *self,
                     guint      number)
{
	g_return_val_if_fail (LRG_IS_AGEING (self), NULL);
	return number < self->n_coats ? self->coats[number] : NULL;
}

void
lrg_ageing_remove_coats (LrgAgeing *self)
{
	guint i;

	g_return_if_fail (LRG_IS_AGEING (self));
	for (i = 0; i < self->n_coats; i++)
		g_clear_object (&self->coats[i]);
	self->n_coats = 0;
	self->scratches = self->creep = 0.0;
}

void
lrg_ageing_scratch (LrgAgeing *self,
                    gdouble    length,
                    gdouble    width)
{
	g_return_if_fail (LRG_IS_AGEING (self));
	length = ageing_within (length, 0.0, 1e6);
	width = ageing_within (width, 0.0, 1.0);
	if (length <= 0.0)
		return;
	if (self->scratches <= 0.0)
		self->scratch_dose = self->dose;
	self->scratch_width = (self->scratch_width * self->scratches + width * length) / (self->scratches + length);
	self->scratches = MIN (self->scratches + length, 1e6);
}

void
lrg_ageing_set_partner (LrgAgeing *self,
                        LrgAgeing *partner,
                        gdouble    ratio)
{
	g_return_if_fail (LRG_IS_AGEING (self));
	g_return_if_fail (partner == NULL || LRG_IS_AGEING (partner));
	g_set_weak_pointer (&self->partner, partner != self ? partner : NULL);
	self->ratio = ageing_within (ratio, 0.0, 1e4);
}

void
lrg_ageing_set_inside (LrgAgeing *self,
                       LrgAgeing *inside,
                       gdouble    cover)
{
	g_return_if_fail (LRG_IS_AGEING (self));
	g_return_if_fail (inside == NULL || LRG_IS_AGEING (inside));
	if (inside != NULL && holds (inside, self, 0))
		return;
	g_set_object (&self->inside, inside);
	self->cover = ageing_within (cover, 0.0, 1e3);
	if (inside != NULL)
	{
		inside->time = self->time;
		g_set_object (&inside->climate, self->climate);
	}
}

void
_lrg_ageing_keep_marks (LrgAgeing *self)
{
	if (self->marks == NULL)
		self->marks = g_array_new (FALSE, FALSE, sizeof (AgeingMark));
	if (self->marks->len == 0)
		mark (self, self->time);
}

const AgeingMark *
_lrg_ageing_get_marks (LrgAgeing *self,
                       guint     *out_n)
{
	*out_n = self->marks != NULL ? self->marks->len : 0;
	return self->marks != NULL ? (const AgeingMark *) (gpointer) self->marks->data : NULL;
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

#define SAVED_TYPE "(sadba(sdd)a(ddddd)av)"

static GVariant *
save (LrgAgeing *self)
{
	const gdouble   numbers[] = { self->time, self->taken, self->scratches, self->scratch_width, self->creep, self->dose, self->loss, self->scratch_dose };
	GVariantBuilder amounts, marks, parts;
	guint           i;

	g_variant_builder_init (&amounts, G_VARIANT_TYPE ("a(sdd)"));
	for (i = 0; i < self->entries->len; i++)
	{
		const Entry *entry = &g_array_index (self->entries, Entry, i);

		if (entry->amount.deepest > 0.0)
			g_variant_builder_add (&amounts, "(sdd)", _lrg_ageing_law_get_slot_name (entry->slot), entry->amount.mean, entry->amount.deepest);
	}
	for (i = 0; self->strangers != NULL && i < self->strangers->len; i++)
	{
		const Stranger *stranger = &g_array_index (self->strangers, Stranger, i);

		g_variant_builder_add (&amounts, "(sdd)", stranger->name, stranger->amount.mean, stranger->amount.deepest);
	}
	g_variant_builder_init (&marks, G_VARIANT_TYPE ("a(ddddd)"));
	for (i = 0; self->marks != NULL && i < self->marks->len; i++)
	{
		const AgeingMark *m = &g_array_index (self->marks, AgeingMark, i);

		g_variant_builder_add (&marks, "(ddddd)", m->time, m->dose, m->loss, m->coat, m->creep);
	}
	g_variant_builder_init (&parts, G_VARIANT_TYPE ("av"));
	for (i = 0; i < self->n_coats; i++)
		g_variant_builder_add (&parts, "v", save (self->coats[i]));
	if (self->inside != NULL)
		g_variant_builder_add (&parts, "v", save (self->inside));
	return g_variant_new ("(s@adba(sdd)a(ddddd)av)", "ageing-1",
	                      g_variant_new_fixed_array (G_VARIANT_TYPE_DOUBLE, numbers, G_N_ELEMENTS (numbers), sizeof (gdouble)),
	                      self->inside != NULL, &amounts, &marks, &parts);
}

gchar *
lrg_ageing_save (LrgAgeing *self)
{
	g_autoptr(GVariant) saved = NULL;

	g_return_val_if_fail (LRG_IS_AGEING (self), NULL);
	saved = g_variant_ref_sink (save (self));
	return g_variant_print (saved, TRUE);
}

/* Reads @saved; with @apply FALSE it only says whether it fits. */
static gboolean
load (LrgAgeing *self,
      GVariant  *saved,
      gboolean   apply)
{
	const gchar            *kind;
	const gchar            *name;
	g_autoptr(GVariant)     numbers = NULL;
	g_autoptr(GVariant)     parts = NULL;
	g_autoptr(GVariantIter) amounts = NULL;
	g_autoptr(GVariantIter) marks = NULL;
	const gdouble          *x;
	gboolean                inside;
	AgeingMark              m;
	Amount                  amount;
	gsize                   n;
	guint                   i;

	if (!g_variant_is_of_type (saved, G_VARIANT_TYPE (SAVED_TYPE)))
		return FALSE;
	g_variant_get (saved, "(&s@adba(sdd)a(ddddd)@av)", &kind, &numbers, &inside, &amounts, &marks, &parts);
	x = g_variant_get_fixed_array (numbers, &n, sizeof (gdouble));
	if (strcmp (kind, "ageing-1") != 0 || n != 8 || inside != (self->inside != NULL) ||
	    g_variant_n_children (parts) != self->n_coats + (inside ? 1u : 0u))
		return FALSE;
	for (i = 0; i < n; i++)
		/* the first one is the time, for which lrg_ageing_start() has the same end */
		if (!isfinite (x[i]) || (i > 0 && x[i] < 0.0) || fabs (x[i]) > (i == 0 ? 1e15 : 1e30))
			return FALSE;
	if (apply)
	{
		g_clear_pointer (&self->strangers, g_array_unref);
		for (i = 0; i < self->entries->len; i++)
			g_array_index (self->entries, Entry, i).amount.mean = g_array_index (self->entries, Entry, i).amount.deepest = 0.0;
		self->time = x[0];
		self->taken = x[1];
		self->scratches = x[2];
		self->scratch_width = x[3];
		self->creep = x[4];
		self->dose = x[5];
		self->loss = x[6];
		self->scratch_dose = x[7];
		self->generation = 0;
		self->asked = G_MININT64;
		if (self->marks != NULL)
			g_array_set_size (self->marks, 0);
		else if (g_variant_iter_n_children (marks) > 0)
			self->marks = g_array_new (FALSE, FALSE, sizeof (AgeingMark));
	}
	while (g_variant_iter_next (amounts, "(&sdd)", &name, &amount.mean, &amount.deepest))
	{
		if (!(amount.mean >= 0.0 && amount.mean <= 1e30 && amount.deepest >= 0.0 && amount.deepest <= 1e30) || *name == '\0')
			return FALSE;
		if (apply)
		{
			/* a law nobody has just now is kept for when a mod brings it */
			const gint slot = _lrg_ageing_law_get_slot (name);
			Stranger   stranger;

			if (slot >= 0)
			{
				find_entry (self, (guint) slot, TRUE)->amount = amount;
				continue;
			}
			if (self->strangers == NULL)
			{
				self->strangers = g_array_new (FALSE, FALSE, sizeof (Stranger));
				g_array_set_clear_func (self->strangers, stranger_clear);
			}
			stranger.name = g_strdup (name);
			stranger.amount = amount;
			g_array_append_val (self->strangers, stranger);
		}
	}
	while (g_variant_iter_next (marks, "(ddddd)", &m.time, &m.dose, &m.loss, &m.coat, &m.creep))
	{
		if (!isfinite (m.time) || !(m.dose >= 0.0 && m.loss >= 0.0 && m.coat >= 0.0 && m.creep >= 0.0) ||
		    !isfinite (m.dose + m.loss + m.coat + m.creep))
			return FALSE;
		if (apply)
			g_array_append_val (self->marks, m);
	}
	for (i = 0; i < g_variant_n_children (parts); i++)
	{
		g_autoptr(GVariant) child = g_variant_get_child_value (parts, i);
		g_autoptr(GVariant) part = g_variant_get_variant (child);

		if (!load (i < self->n_coats ? self->coats[i] : self->inside, part, apply))
			return FALSE;
	}
	return TRUE;
}

gboolean
lrg_ageing_load (LrgAgeing   *self,
                 const gchar *text)
{
	g_autoptr(GVariant) saved = NULL;

	g_return_val_if_fail (LRG_IS_AGEING (self), FALSE);
	if (text == NULL)
		return FALSE;
	saved = g_variant_parse (G_VARIANT_TYPE (SAVED_TYPE), text, NULL, NULL, NULL);
	if (saved == NULL || !load (self, saved, FALSE))
		return FALSE;
	return load (self, saved, TRUE);
}
