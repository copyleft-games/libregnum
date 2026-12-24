/* lrg-blast.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Waves in the open from M. M. Swisdak, "Simplified Kingery Airblast
 * Calculations" (1994), the metric fits for hemispheres of TNT on the ground;
 * they are within a percent of Kingery and Bulmash (ARBRL-TR-02555, 1984).
 */

#include "config.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "lrg-blast.h"
#include "lrg-air-synth-private.h"
#include "../destruction/lrg-destruction-material.h"

/* 1 kg in the air is worth 1 / 1.8 kg on the ground (the usual factor: some
 * of the 2 of a perfect mirror goes into the ground) */
#define GROUND_FACTOR (1.8)
#define PSI           (6894.757)
#define TNT_ENERGY    (4.6e6)      /* J/kg */
/* m/kg^(1/3): some 100 Pa, not one pane in a thousand breaks */
#define REACH         (400.0)

typedef struct
{
	gdouble from;
	gdouble to;
	gdouble c[7];
} Fit;

/* ln y = A + B ln Z + C (ln Z)^2 + ...; Z in m/kg^(1/3) */
static const Fit arrival_fit[] = {            /* ms/kg^(1/3) */
	{ 0.06, 1.50, { -0.7604, 1.8058, 0.1257, -0.0437, -0.0310, -0.00669, 0.0 } },
	{ 1.50, 40.0, { -0.7137, 1.5732, 0.5561, -0.4213, 0.1054, -0.00929, 0.0 } }
};
static const Fit peak_fit[] = {               /* kPa */
	{ 0.2, 2.9, { 7.2106, -2.1069, -0.3229, 0.1117, 0.0685, 0.0, 0.0 } },
	{ 2.9, 23.8, { 7.5938, -3.0523, 0.40977, 0.0261, -0.01267, 0.0, 0.0 } },
	{ 23.8, 198.5, { 6.0536, -1.4066, 0.0, 0.0, 0.0, 0.0, 0.0 } }
};
static const Fit reflected_fit[] = {          /* kPa */
	{ 0.06, 2.0, { 9.006, -2.6893, -0.6295, 0.1011, 0.29255, 0.13505, 0.019736 } },
	{ 2.0, 40.0, { 8.8396, -1.733, -2.64, 2.293, -0.8232, 0.14247, -0.0099 } }
};
static const Fit duration_fit[] = {           /* ms/kg^(1/3) */
	{ 0.2, 1.02, { 0.5426, 3.2299, -1.5931, -5.9667, -4.0815, -0.9149, 0.0 } },
	{ 1.02, 2.8, { 0.5440, 2.7082, -9.7354, 14.3425, -9.7791, 2.8535, 0.0 } },
	{ 2.8, 40.0, { -2.4608, 7.1639, -5.6215, 2.2711, -0.44994, 0.03486, 0.0 } }
};
static const Fit impulse_fit[] = {            /* kPa ms/kg^(1/3) */
	{ 0.2, 0.96, { 5.522, 1.117, 0.6, -0.292, -0.087, 0.0, 0.0 } },
	{ 0.96, 2.38, { 5.465, -0.308, -1.464, 1.362, -0.432, 0.0, 0.0 } },
	{ 2.38, 33.7, { 5.2749, -0.4677, -0.2499, 0.0588, -0.00554, 0.0, 0.0 } },
	{ 33.7, 158.7, { 5.9825, -1.062, 0.0, 0.0, 0.0, 0.0, 0.0 } }
};
static const Fit reflected_impulse_fit[] = {  /* kPa ms/kg^(1/3) */
	{ 0.06, 40.0, { 6.7853, -1.3466, 0.101, -0.01123, 0.0, 0.0, 0.0 } }
};

G_DEFINE_BOXED_TYPE (LrgBlastWave, lrg_blast_wave, lrg_blast_wave_copy, lrg_blast_wave_free)

GType
lrg_blast_burst_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_BLAST_BURST_GROUND, "LRG_BLAST_BURST_GROUND", "ground" },
			{ LRG_BLAST_BURST_AIR, "LRG_BLAST_BURST_AIR", "air" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgBlastBurst", values));
	}
	return type;
}

LrgBlastWave *
lrg_blast_wave_copy (const LrgBlastWave *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_blast_wave_free (LrgBlastWave *self)
{
	g_free (self);
}

/* the polynomial of ln x */
static gdouble
polynomial (const gdouble *c,
            gdouble        x)
{
	gdouble l = log (x);
	gdouble sum = 0.0;
	gint    i;

	for (i = 6; i >= 0; i--)
		sum = sum * l + c[i];
	return exp (sum);
}

/* Beyond its ends a fit goes on with the slope it ends with.  @valid is
 * cleared there. */
static gdouble
evaluate (const Fit *fit,
          guint      n,
          gdouble    z,
          gboolean  *valid)
{
	const Fit *f = fit;
	gdouble    edge;
	gdouble    a;
	gdouble    b;
	guint      i;

	for (i = 0; i + 1 < n && z > fit[i].to; i++)
		;
	f = &fit[i];
	edge = CLAMP (z, fit[0].from, fit[n - 1].to);
	if (edge == z)
		return polynomial (f->c, z);
	*valid = FALSE;
	a = polynomial (f->c, edge);
	b = polynomial (f->c, edge * (edge > 1.0 ? 0.999 : 1.001));
	return a * pow (z / edge, log (b / a) / log (edge > 1.0 ? 0.999 : 1.001));
}

/* b in I = P T (b - 1 + exp (-b)) / b^2: how fast a Friedlander wave falls */
static gdouble
find_decay (gdouble peak,
            gdouble duration,
            gdouble impulse)
{
	gdouble share = impulse / MAX (peak * duration, 1e-30);
	gdouble lo = -8.0;
	gdouble hi = 200.0;
	guint   i;

	for (i = 0; i < 80; i++)
	{
		gdouble b = 0.5 * (lo + hi);
		gdouble s = fabs (b) < 1e-4 ? 0.5 - b / 6.0 : (b - 1.0 + exp (-b)) / (b * b);

		if (s > share)
			lo = b;
		else
			hi = b;
	}
	return 0.5 * (lo + hi);
}

/* The part below the air's pressure, in kPa and kPa ms/kg^(1/3): half of
 * what S. E. Rigby et al., "The negative phase of the blast load" (Int. J.
 * Protective Structures 5, 2014), equations 3 and 4, fit for a wall, as it is
 * weak enough to be doubled there like sound. */
static void
find_suction (gdouble  z,
              gdouble *out_peak,
              gdouble *out_impulse)
{
	if (z <= 0.668)
		*out_peak = 0.5 * 101.0;
	else if (z <= 1.27)
		*out_peak = 0.5 * (-32.9 * z * z + 13.0 * z + 106.0);
	else if (z <= 2.78)
		*out_peak = 0.5 * 93.0 * pow (z, -1.22);
	else
		*out_peak = 0.5 * 73.0 * pow (z, -0.978);
	if (z <= 0.58)
		*out_impulse = 0.5 * (-724.0 * z * z + 445.0 * z + 553.0);
	else if (z <= 1.19)
		*out_impulse = 0.5 * (11.4 * z * z - 315.0 * z + 752.0);
	else if (z <= 5.25)
		*out_impulse = 0.5 * 462.0 * pow (z, -0.88);
	else
		*out_impulse = 0.5 * 434.0 * pow (z, -0.842);
}

gboolean
lrg_blast_wave_init (LrgBlastWave  *self,
                     gdouble        mass,
                     gdouble        distance,
                     LrgBlastBurst  burst)
{
	gboolean valid = TRUE;
	gdouble  w;
	gdouble  z;

	g_return_val_if_fail (self != NULL, FALSE);

	memset (self, 0, sizeof *self);
	g_return_val_if_fail (mass > 0.0 && distance > 0.0, FALSE);

	w = cbrt (burst == LRG_BLAST_BURST_AIR ? mass / GROUND_FACTOR : mass);
	z = distance / w;
	self->distance = distance;
	self->scaled = distance / cbrt (mass);
#define FIT(table) evaluate (table, G_N_ELEMENTS (table), z, &valid)
	self->peak = FIT (peak_fit) * 1e3;
	self->impulse = FIT (impulse_fit) * w;
	self->arrival = FIT (arrival_fit) * w * 1e-3;
	self->reflected = FIT (reflected_fit) * 1e3;
	self->reflected_impulse = FIT (reflected_impulse_fit) * w;
	self->duration = FIT (duration_fit) * w * 1e-3;
#undef FIT
	if (z > 40.0)
	{
		gboolean ignored = TRUE;
		gdouble  edge = evaluate (arrival_fit, G_N_ELEMENTS (arrival_fit), 40.0, &ignored);
		gdouble  b;

		/* the front has become sound; the shape stays as it was */
		self->arrival = (edge * 1e-3 + (z - 40.0) / LRG_AIR_C) * w;
		b = find_decay (evaluate (peak_fit, G_N_ELEMENTS (peak_fit), 40.0, &ignored),
		                evaluate (duration_fit, G_N_ELEMENTS (duration_fit), 40.0, &ignored),
		                evaluate (impulse_fit, G_N_ELEMENTS (impulse_fit), 40.0, &ignored));
		self->duration = self->impulse / (self->peak * (b - 1.0 + exp (-b)) / (b * b));
		self->reflected = 2.0 * self->peak * (1.0 + 3.0 * self->peak / (7.0 * LRG_AIR_P0));
	}
	self->decay = find_decay (self->peak, self->duration, self->impulse);
	/* beyond the data its shape stays: the same shares of peak and impulse */
	{
		gboolean ignored = TRUE;
		gdouble  at = CLAMP (z, 0.2, 37.6);
		gdouble  below;
		gdouble  impulse;

		find_suction (at, &below, &impulse);
		if (z > 37.6)
		{
			below *= self->peak * 1e-3 / evaluate (peak_fit, G_N_ELEMENTS (peak_fit), at, &ignored);
			impulse *= self->impulse / w / evaluate (impulse_fit, G_N_ELEMENTS (impulse_fit), at, &ignored);
		}
		self->negative = below * 1e3;
		/* Granstrom's cubic has 9/16 of peak times duration */
		self->negative_duration = 16.0 / 9.0 * impulse * w / self->negative;
	}
	/* Rankine and Hugoniot */
	self->speed = LRG_AIR_C * sqrt (1.0 + 6.0 * self->peak / (7.0 * LRG_AIR_P0));
	self->valid = valid;
	return valid;
}

gdouble
lrg_blast_wave_get_pressure (const LrgBlastWave *self,
                             gdouble             time)
{
	g_return_val_if_fail (self != NULL, 0.0);

	if (time < 0.0 || self->duration <= 0.0)
		return 0.0;
	if (time < self->duration)
		return self->peak * (1.0 - time / self->duration) * exp (-self->decay * time / self->duration);
	if (self->negative_duration > 0.0 && time < self->duration + self->negative_duration)
	{
		gdouble x = (time - self->duration) / self->negative_duration;

		return -self->negative * 6.75 * x * (1.0 - x) * (1.0 - x);
	}
	return 0.0;
}

gdouble
lrg_blast_wave_get_impulse_on (const LrgBlastWave *self,
                               gdouble             width,
                               gdouble             height,
                               gdouble             depth,
                               gboolean            fixed)
{
	const guint n = 500;
	gdouble     s = MAX (MIN (0.5 * width, height), 1e-4);
	gdouble     clear;
	gdouble     behind;
	gdouble     push = 0.0;
	gdouble     pull = 0.0;
	gdouble     dt;
	guint       i;

	g_return_val_if_fail (self != NULL, 0.0);

	if (fixed)
		return self->reflected_impulse * width * height;
	clear = 3.0 * s / self->speed;
	behind = depth / self->speed;
	dt = self->duration / n;
	for (i = 0; i < n; i++)
	{
		gdouble t = (i + 0.5) * dt;
		gdouble p = lrg_blast_wave_get_pressure (self, t);
		/* the wind behind the front: 5 p^2 / (2 (7 P0 + p)) */
		gdouble q = 2.5 * p * p / (7.0 * LRG_AIR_P0 + p);
		gdouble front = p + q;
		gdouble back = 0.0;

		if (t < clear)
			front = MAX (front, self->reflected + (lrg_blast_wave_get_pressure (self, clear) - self->reflected) * t / clear);
		/* the pressure needs 4 S / U to build up behind */
		if (t > behind)
			back = (lrg_blast_wave_get_pressure (self, t - behind) - 0.3 * q) *
			       MIN ((t - behind) / (4.0 * s / self->speed), 1.0);
		push += front;
		pull += back;
	}
	/* the front never gets more than a wall would */
	return MAX (MIN (push * dt, self->reflected_impulse) - pull * dt, 0.0) * width * height;
}

/* ==========================================================================
 * Data
 * ========================================================================== */

gdouble
lrg_blast_get_equivalence (const gchar *explosive)
{
	/* for pressure: UFC 3-340-02, table 2-1, and the usual value for black
	 * powder */
	static const struct { const gchar *name; gdouble tnt; } table[] = {
		{ "tnt", 1.0 }, { "c4", 1.37 }, { "petn", 1.27 }, { "comp-b", 1.11 }, { "anfo", 0.82 }, { "black-powder", 0.43 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (table); i++)
		if (g_strcmp0 (table[i].name, explosive) == 0)
			return table[i].tnt;
	return 1.0;
}

gdouble
lrg_blast_get_window_probability (gdouble peak,
                                  gdouble area)
{
	/* DDESB TP 20 (2018), tables 2-12 to 2-14, by pressure in psi */
	static const struct { gdouble area; gdouble split; gdouble all; gdouble low[7]; gdouble high[7]; } panes[] = {
		{ 0.37, 0.061, 0.6,
		  { 939.322, 1544.34, 1042.11, 371.575, 73.7918, 7.74879, 0.3364 },
		  { 1.033, 7.48201, 19.7526, 23.2757, 12.3006, 3.09898, 0.29998 } },
		{ 0.98, 0.05, 0.36,
		  { 1211.23, 1513.03, 742.564, 179.108, 20.5895, 0.7756, -0.0196 },
		  { 25.4579, 94.0793, 137.085, 100.028, 38.5388, 7.5737, 0.5988 } },
		{ 1.625, 0.19, 0.5,
		  { -11.6369, -21.0056, -16.5865, -6.61077, -1.60083, -0.21209, -0.01164 },
		  { -45.2889, -268.896, -655.191, -836.379, -587.316, -213.911, -31.5459 } }
	};
	gdouble psi = peak / PSI;
	gdouble p[G_N_ELEMENTS (panes)];
	guint   i;

	if (psi < 0.001 || area <= 0.0)
		return 0.0;
	for (i = 0; i < G_N_ELEMENTS (panes); i++)
		p[i] = psi >= panes[i].all ? 1.0 : MIN (polynomial (psi < panes[i].split ? panes[i].low : panes[i].high, psi), 1.0);
	for (i = 1; i < G_N_ELEMENTS (panes) - 1 && area > panes[i].area; i++)
		;
	return p[i - 1] + (p[i] - p[i - 1]) * CLAMP ((area - panes[i - 1].area) / (panes[i].area - panes[i - 1].area), 0.0, 1.0);
}

static const LrgBlastEffect effects[] = {
	{ "hearing-peak-limit", 200.0, "140 dB peak: the most unprotected ears should get (NIOSH, OSHA, WHO for adults)" },
	{ "glass-loud", 0.04 * PSI, "loud noise, sonic boom glass failure (Clancey, 1972, in NOAA's ALOHA tables)" },
	{ "glass-typical", 0.15 * PSI, "typical pressure for glass failure (Clancey)" },
	{ "glass-usual", 0.5 * PSI, "windows usually shattered (Clancey)" },
	{ "laceration", 1.0 * PSI, "slight to serious cuts from flying glass begin (Clancey)" },
	{ "house-damaged", 2.0 * PSI, "partial collapse of walls and roofs of houses (Clancey)" },
	{ "eardrum-1", 2.4 * PSI, "1 in 100 eardrums rupture (Clancey)" },
	{ "serious-injury", 3.5 * PSI, "serious injury likely (NOAA)" },
	{ "eardrum-90", 12.2 * PSI, "9 in 10 eardrums rupture (Clancey)" },
	{ "lung", 14.5 * PSI, "deaths from bleeding lungs begin, 1 in 100 (Clancey: 14.5 to 29 psi for 1 to 99 in 100)" }
};

const LrgBlastEffect *
lrg_blast_list_effects (guint *out_n)
{
	if (out_n != NULL)
		*out_n = G_N_ELEMENTS (effects);
	return effects;
}

gdouble
lrg_blast_get_effect_pressure (const gchar *name)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (effects); i++)
		if (g_strcmp0 (effects[i].name, name) == 0)
			return effects[i].peak;
	return 0.0;
}

/* ==========================================================================
 * A place with charges
 * ========================================================================== */

typedef struct
{
	gfloat        at[3];
	gdouble       mass;
	LrgBlastBurst burst;
	gdouble       time;
} Charge;

struct _LrgBlastField
{
	GObject         parent_instance;
	LrgAirSnapshot *snapshot;
	GArray         *charges;
	guint           ignored;        /* a body */
	GHashTable     *met;            /* what each front has met: charge and body or thing */
	GArray         *bodies;         /* Push, still on their way */
	GArray         *things;         /* Blow, the same */
};

typedef struct
{
	guint   body;
	gfloat  push[3];
	gdouble time;
} Push;

typedef struct
{
	LrgDestructible *thing;
	LrgDamageEvent  *event;
	gdouble          time;
} Blow;

G_DEFINE_FINAL_TYPE (LrgBlastField, lrg_blast_field, G_TYPE_OBJECT)

static void
clear_blow (gpointer data)
{
	Blow *blow = data;

	g_object_unref (blow->thing);
	lrg_damage_event_free (blow->event);
}

static void
lrg_blast_field_finalize (GObject *object)
{
	LrgBlastField *self = LRG_BLAST_FIELD (object);

	g_clear_pointer (&self->snapshot, lrg_air_snapshot_unref);
	g_array_unref (self->charges);
	g_array_unref (self->bodies);
	g_array_unref (self->things);
	g_hash_table_unref (self->met);
	G_OBJECT_CLASS (lrg_blast_field_parent_class)->finalize (object);
}

static void
lrg_blast_field_class_init (LrgBlastFieldClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_blast_field_finalize;
}

static void
lrg_blast_field_init (LrgBlastField *self)
{
	self->charges = g_array_new (FALSE, FALSE, sizeof (Charge));
	self->ignored = G_MAXUINT;
	self->met = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	self->bodies = g_array_new (FALSE, FALSE, sizeof (Push));
	self->things = g_array_new (FALSE, FALSE, sizeof (Blow));
	g_array_set_clear_func (self->things, clear_blow);
}

LrgBlastField *
lrg_blast_field_new (LrgAirSnapshot *snapshot)
{
	LrgBlastField *self = g_object_new (LRG_TYPE_BLAST_FIELD, NULL);

	if (snapshot != NULL)
		self->snapshot = lrg_air_snapshot_ref (snapshot);
	return self;
}

void
lrg_blast_field_add_charge (LrgBlastField *self,
                            const gfloat  *position,
                            gdouble        mass,
                            LrgBlastBurst  burst,
                            gdouble        time)
{
	Charge charge;

	g_return_if_fail (LRG_IS_BLAST_FIELD (self) && position != NULL && mass > 0.0);

	memcpy (charge.at, position, sizeof charge.at);
	charge.mass = mass;
	charge.burst = burst;
	charge.time = time;
	g_array_append_val (self->charges, charge);
}

static gdouble
apart (const gfloat *a,
       const gfloat *b)
{
	gdouble x = (gdouble) a[0] - b[0];
	gdouble y = (gdouble) a[1] - b[1];
	gdouble z = (gdouble) a[2] - b[2];

	return sqrt (x * x + y * y + z * z);
}

/* whether nothing solid is between */
static gboolean
in_sight (LrgBlastField *self,
          const gfloat  *a,
          const gfloat  *b)
{
	gfloat    d[3];
	gdouble   length = apart (a, b);
	LrgAirHit hit;
	guint     i;

	if (self->snapshot == NULL || length < 1e-4)
		return TRUE;
	for (i = 0; i < 3; i++)
		d[i] = (gfloat) ((b[i] - a[i]) / length);
	return !lrg_air_snapshot_trace (self->snapshot, a, d, (gfloat) MAX (length - 0.02, 1e-3), &hit);
}

/* The wave of @charge that has gone @way metres and has @peak left: that of
 * the distance in the open at which it is as weak. */
static void
weaker_wave (const Charge *charge,
             gdouble       way,
             gdouble       peak,
             LrgBlastWave *out)
{
	LrgBlastWave along;
	gdouble      lo = MAX (way, 1e-3);
	gdouble      hi = lo;
	gboolean     valid;
	guint        i;

	(void) lrg_blast_wave_init (&along, charge->mass, lo, charge->burst);
	*out = along;
	if (peak < along.peak)
	{
		do
		{
			hi *= 2.0;
			(void) lrg_blast_wave_init (out, charge->mass, hi, charge->burst);
		}
		while (out->peak > peak && hi < lo * 1e6);
		for (i = 0; i < 40; i++)
		{
			gdouble mid = 0.5 * (lo + hi);

			(void) lrg_blast_wave_init (out, charge->mass, mid, charge->burst);
			if (out->peak > peak)
				lo = mid;
			else
				hi = mid;
		}
	}
	valid = out->valid && along.valid;
	out->distance = way;
	out->scaled = along.scaled;
	out->arrival = along.arrival;
	out->valid = valid;
}

/* The shortest way through openings.  A wave that comes through one goes on
 * as from a source of that area: p = p0 sqrt (A / 2 pi) / r. */
static gboolean
through_openings (LrgBlastField *self,
                  const Charge  *charge,
                  const gfloat  *point,
                  LrgBlastWave  *out,
                  gfloat        *out_from)
{
	guint               from = lrg_air_snapshot_get_room_at (self->snapshot, charge->at);
	guint               to = lrg_air_snapshot_get_room_at (self->snapshot, point);
	guint               n = lrg_air_snapshot_get_n_openings (self->snapshot);
	g_autofree gdouble *way = NULL;
	g_autofree gint    *last = NULL;
	g_autofree gboolean *done = NULL;
	gint                best = -1;
	gdouble             best_way = G_MAXDOUBLE;
	gdouble             peak = 0.0;
	g_autoptr(GArray)   path = NULL;
	LrgBlastWave        wave;
	guint               i;

	if (from == 0 || to == 0 || from == to || n == 0)
		return FALSE;
	way = g_new (gdouble, n);
	last = g_new (gint, n);
	done = g_new0 (gboolean, n);
	for (i = 0; i < n; i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (self->snapshot, i);

		last[i] = -1;
		way[i] = o->room_a == from || o->room_b == from ? apart (charge->at, o->center) : G_MAXDOUBLE;
	}
	for (;;)
	{
		const LrgAirOpening *o;
		gint                 at = -1;

		for (i = 0; i < n; i++)
			if (!done[i] && way[i] < best_way && (at < 0 || way[i] < way[at]))
				at = (gint) i;
		if (at < 0)
			break;
		done[at] = TRUE;
		o = lrg_air_snapshot_get_opening (self->snapshot, (guint) at);
		if ((o->room_a == to || o->room_b == to) && way[at] + apart (o->center, point) < best_way)
		{
			best = at;
			best_way = way[at] + apart (o->center, point);
		}
		for (i = 0; i < n; i++)
		{
			const LrgAirOpening *next = lrg_air_snapshot_get_opening (self->snapshot, i);
			gdouble              longer;

			if (done[i] || (next->room_a != o->room_a && next->room_a != o->room_b && next->room_b != o->room_a && next->room_b != o->room_b))
				continue;
			longer = way[at] + apart (o->center, next->center);
			if (longer < way[i])
			{
				way[i] = longer;
				last[i] = at;
			}
		}
	}
	if (best < 0)
		return FALSE;

	path = g_array_new (FALSE, FALSE, sizeof (gint));
	for (; best >= 0; best = last[best])
		g_array_prepend_val (path, best);
	for (i = 0; i < path->len; i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (self->snapshot, (guint) g_array_index (path, gint, i));
		const gfloat        *next = i + 1 < path->len
		                            ? lrg_air_snapshot_get_opening (self->snapshot, (guint) g_array_index (path, gint, i + 1))->center
		                            : point;
		gdouble              size = sqrt (MAX (o->area, 1e-4f) / (2.0 * G_PI));

		if (i == 0)
		{
			(void) lrg_blast_wave_init (&wave, charge->mass, MAX (apart (charge->at, o->center), 1e-3), charge->burst);
			peak = wave.peak;
		}
		peak *= MIN (size / MAX (apart (o->center, next), 1e-3), 1.0);
		memcpy (out_from, o->center, sizeof o->center);
	}
	weaker_wave (charge, best_way, peak, out);
	return TRUE;
}

/* Along @d from @point, the nearest place that sees the charge, if the way
 * over it is shorter than @best.  The way grows along the ray (the triangle's
 * rule), so nothing behind that place can be better. */
static gdouble
look_along (LrgBlastField *self,
            const Charge  *charge,
            const gfloat  *point,
            const gfloat  *d,
            gdouble        best,
            gfloat        *out_corner)
{
	LrgAirHit hit;
	gdouble   straight = apart (charge->at, point);
	gdouble   ahead = 0.0;
	gdouble   reach;
	gdouble   before = 0.0;
	gdouble   t = 0.25;
	guint     i;
	guint     k;

	/* where the way over the ray is as long as the best: an ellipse */
	for (k = 0; k < 3; k++)
		ahead += d[k] * (charge->at[k] - point[k]);
	reach = (best * best - straight * straight) / (2.0 * MAX (best - ahead, 1e-6));
	if (reach <= t)
		return best;
	if (lrg_air_snapshot_trace (self->snapshot, point, d, (gfloat) reach, &hit))
		reach = hit.distance - 0.02;
	for (; t < reach; before = t, t = MAX (t + 0.25, t * 1.1))
	{
		gfloat q[3];

		for (k = 0; k < 3; k++)
			q[k] = point[k] + d[k] * (gfloat) t;
		if (t + apart (q, charge->at) >= best)
			return best;
		if (!in_sight (self, q, charge->at))
			continue;
		for (i = 0; i < 6; i++)
		{
			gdouble mid = 0.5 * (before + t);

			for (k = 0; k < 3; k++)
				q[k] = point[k] + d[k] * (gfloat) mid;
			if (in_sight (self, q, charge->at))
				t = mid;
			else
				before = mid;
		}
		for (k = 0; k < 3; k++)
			out_corner[k] = point[k] + d[k] * (gfloat) t;
		return t + apart (out_corner, charge->at);
	}
	return best;
}

/* The wave that comes round @edges edges by a way of @way metres: Kurze and
 * Anderson's loss for the detour, and the 5 dB of a grazed edge for each more. */
static void
detour_wave (const Charge *charge,
             gdouble       straight,
             gdouble       way,
             guint         edges,
             LrgBlastWave *out)
{
	gdouble fresnel;
	gdouble loss = 5.0;

	(void) lrg_blast_wave_init (out, charge->mass, way, charge->burst);
	/* most of a blast is at the frequency of twice its positive phase */
	fresnel = 2.0 * (way - straight) / (LRG_AIR_C * 2.0 * out->duration);
	if (fresnel > 0.0)
		loss += 20.0 * log10 (sqrt (2.0 * G_PI * fresnel) / tanh (sqrt (2.0 * G_PI * fresnel)));
	loss = MIN (loss, 25.0) + 5.0 * (edges - 1);
	weaker_wave (charge, way, out->peak * pow (10.0, -loss / 20.0), out);
}

#define SPOTS (96)

/* places all round that see @from, near and far */
static guint
spots_around (LrgBlastField *self,
              const gfloat  *from,
              gdouble        reach,
              gfloat       (*out)[3])
{
	const gdouble golden = G_PI * (3.0 - sqrt (5.0));
	guint         n = 0;
	guint         i;
	guint         k;

	for (i = 0; i < SPOTS / 2; i++)
	{
		gdouble   y = 1.0 - 2.0 * (i + 0.5) / (SPOTS / 2);
		gdouble   r = sqrt (1.0 - y * y);
		gfloat    d[3];
		gdouble   far = reach;
		LrgAirHit hit;
		guint     half;

		d[0] = (gfloat) (r * cos (golden * i));
		d[1] = (gfloat) y;
		d[2] = (gfloat) (r * sin (golden * i));
		if (lrg_air_snapshot_trace (self->snapshot, from, d, (gfloat) reach, &hit))
			far = hit.distance;
		for (half = 1; half <= 2; half++, n++)
			for (k = 0; k < 3; k++)
				out[n][k] = from[k] + d[k] * (gfloat) MAX (0.5 * half * far - 0.1, 0.0);
	}
	return n;
}

/* Round two: the best of ways over a place that sees the charge and one that
 * sees the point, which see each other. */
static gboolean
round_two_corners (LrgBlastField *self,
                   const Charge  *charge,
                   const gfloat  *point,
                   LrgBlastWave  *out,
                   gfloat        *out_from)
{
	gfloat   near_charge[SPOTS][3];
	gfloat   near_point[SPOTS][3];
	gdouble  straight = apart (charge->at, point);
	gdouble  best = 3.0 * straight + 10.0;
	gboolean found = FALSE;
	guint    n = spots_around (self, charge->at, MIN (straight + 10.0, 60.0), near_charge);
	guint    m = spots_around (self, point, MIN (straight + 10.0, 60.0), near_point);
	guint    i;
	guint    k;

	for (k = 0; k < m; k++)
	{
		gdouble last = apart (near_point[k], point);

		for (i = 0; i < n; i++)
		{
			gdouble way = apart (charge->at, near_charge[i]) + apart (near_charge[i], near_point[k]) + last;

			if (way >= best || !in_sight (self, near_charge[i], near_point[k]))
				continue;
			best = way;
			found = TRUE;
			memcpy (out_from, near_point[k], sizeof near_point[k]);
		}
	}
	if (!found)
		return FALSE;
	detour_wave (charge, straight, best, 2, out);
	return TRUE;
}

typedef struct
{
	gfloat d[3];
	gfloat ahead;
} Ray;

static gint
most_ahead (gconstpointer a,
            gconstpointer b)
{
	gfloat x = ((const Ray *) a)->ahead;
	gfloat y = ((const Ray *) b)->ahead;

	return x > y ? -1 : x < y;
}

/* Round one corner: the place that sees both with the shortest way, and
 * Kurze and Anderson's loss for the detour. */
static gboolean
round_corner (LrgBlastField *self,
              const Charge  *charge,
              const gfloat  *point,
              LrgBlastWave  *out,
              gfloat        *out_from)
{
	const gdouble golden = G_PI * (3.0 - sqrt (5.0));
	gdouble       straight = apart (charge->at, point);
	gdouble       best = 3.0 * straight + 5.0;
	gboolean      found = FALSE;
	Ray           rays[72];
	gfloat        ahead[3] = { 0.0f, 0.0f, 0.0f };
	gdouble       wide;
	guint         i;
	guint         k;

	/* The rays that lead to the charge first: what they find keeps the others
	 * short.  A way three times as long has lost all that counts. */
	for (i = 0; i < G_N_ELEMENTS (rays); i++)
	{
		gdouble y = 1.0 - 2.0 * (i + 0.5) / G_N_ELEMENTS (rays);
		gdouble r = sqrt (1.0 - y * y);

		rays[i].d[0] = (gfloat) (r * cos (golden * i));
		rays[i].d[1] = (gfloat) y;
		rays[i].d[2] = (gfloat) (r * sin (golden * i));
		rays[i].ahead = 0.0f;
		for (k = 0; k < 3; k++)
			rays[i].ahead += rays[i].d[k] * (charge->at[k] - point[k]);
	}
	qsort (rays, G_N_ELEMENTS (rays), sizeof rays[0], most_ahead);
	for (i = 0; i < G_N_ELEMENTS (rays); i++)
	{
		gdouble way = look_along (self, charge, point, rays[i].d, best, out_from);

		if (way < best)
		{
			best = way;
			memcpy (ahead, rays[i].d, sizeof ahead);
			found = TRUE;
		}
	}
	if (!found)
		return round_two_corners (self, charge, point, out, out_from);
	/* closer around the best */
	for (wide = 0.2; wide > 0.02; wide *= 0.5)
		for (i = 0; i < 8; i++)
		{
			gfloat  d[3];
			gfloat  length;
			gdouble way;

			/* the corners of a cube around it */
			for (k = 0; k < 3; k++)
				d[k] = ahead[k] + (gfloat) (i >> k & 1u ? wide : -wide);
			length = sqrtf (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
			for (k = 0; k < 3; k++)
				d[k] /= length;
			way = look_along (self, charge, point, d, best, out_from);
			if (way < best)
			{
				best = way;
				memcpy (ahead, d, sizeof ahead);
			}
		}
	detour_wave (charge, straight, best, 1, out);
	return TRUE;
}

static gint
first_first (gconstpointer a,
             gconstpointer b)
{
	const LrgBlastWave *x = *(const LrgBlastWave *const *) a;
	const LrgBlastWave *y = *(const LrgBlastWave *const *) b;

	return x->arrival < y->arrival ? -1 : x->arrival > y->arrival;
}

/* the first wave of a charge at a point; @from says where it comes from */
static gboolean
first_wave (LrgBlastField *self,
            const Charge  *charge,
            const gfloat  *point,
            LrgBlastWave  *out,
            gfloat        *out_from)
{
	memcpy (out_from, charge->at, sizeof charge->at);
	if (in_sight (self, charge->at, point))
	{
		(void) lrg_blast_wave_init (out, charge->mass, MAX (apart (charge->at, point), 1e-2), charge->burst);
		return TRUE;
	}
	return through_openings (self, charge, point, out, out_from) || round_corner (self, charge, point, out, out_from);
}

/* one bounce off each wall the charge sees along the axes and the diagonals */
static void
add_bounces (LrgBlastField *self,
             const Charge  *charge,
             const gfloat  *point,
             GPtrArray     *waves)
{
	gfloat planes[26][4];
	guint  n = 0;
	gint   x;
	gint   y;
	gint   z;

	for (x = -1; x <= 1; x++)
	for (y = -1; y <= 1; y++)
	for (z = -1; z <= 1; z++)
	{
		gfloat          d[3];
		gfloat          image[3];
		gfloat          q[3];
		gfloat          back[3];
		gfloat          length = sqrtf ((gfloat) (x * x + y * y + z * z));
		LrgAirHit       hit;
		LrgAirMaterial *material;
		LrgBlastWave    wave;
		gdouble         a;
		gdouble         b;
		gdouble         way;
		gdouble         left;
		gfloat          offset;
		guint           i;

		if (length == 0.0f)
			continue;
		d[0] = x / length;
		d[1] = y / length;
		d[2] = z / length;
		if (!lrg_air_snapshot_trace (self->snapshot, charge->at, d, 200.0f, &hit))
			continue;
		/* the ground is in the data already */
		if (charge->burst == LRG_BLAST_BURST_GROUND && hit.normal[1] > 0.7f)
			continue;
		offset = hit.normal[0] * hit.position[0] + hit.normal[1] * hit.position[1] + hit.normal[2] * hit.position[2];
		for (i = 0; i < n; i++)
			if (planes[i][0] * hit.normal[0] + planes[i][1] * hit.normal[1] + planes[i][2] * hit.normal[2] > 0.98f &&
			    fabsf (planes[i][3] - offset) < 0.1f)
				break;
		if (i < n)
			continue;
		memcpy (planes[n], hit.normal, sizeof (gfloat) * 3);
		planes[n++][3] = offset;

		a = hit.normal[0] * charge->at[0] + hit.normal[1] * charge->at[1] + hit.normal[2] * charge->at[2] - offset;
		b = hit.normal[0] * point[0] + hit.normal[1] * point[1] + hit.normal[2] * point[2] - offset;
		if (a <= 0.0 || b <= 0.0)
			continue;
		for (i = 0; i < 3; i++)
			image[i] = charge->at[i] - (gfloat) (2.0 * a) * hit.normal[i];
		for (i = 0; i < 3; i++)
		{
			q[i] = image[i] + (point[i] - image[i]) * (gfloat) (a / (a + b));
			back[i] = q[i] + hit.normal[i] * 0.03f;
		}
		/* there has to be wall where it bounces */
		for (i = 0; i < 3; i++)
			d[i] = -hit.normal[i];
		{
			LrgAirHit wall;

			if (!lrg_air_snapshot_trace (self->snapshot, back, d, 0.15f, &wall) ||
			    !in_sight (self, charge->at, back) || !in_sight (self, back, point))
				continue;
		}
		way = apart (image, point);
		material = lrg_air_snapshot_get_material (self->snapshot, hit.material);
		left = material != NULL ? CLAMP (lrg_air_material_get_reflection (material, 2), 0.0f, 1.0f) : 0.95;
		(void) lrg_blast_wave_init (&wave, charge->mass, way, charge->burst);
		weaker_wave (charge, way, wave.peak * left, &wave);
		wave.arrival += charge->time;
		g_ptr_array_add (waves, lrg_blast_wave_copy (&wave));
	}
}

GPtrArray *
lrg_blast_field_get_waves (LrgBlastField *self,
                           const gfloat  *point)
{
	GPtrArray *waves;
	guint      i;

	g_return_val_if_fail (LRG_IS_BLAST_FIELD (self) && point != NULL, NULL);

	waves = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_blast_wave_free);
	for (i = 0; i < self->charges->len; i++)
	{
		const Charge *charge = &g_array_index (self->charges, Charge, i);
		LrgBlastWave  wave;
		gfloat        from[3];

		if (first_wave (self, charge, point, &wave, from))
		{
			wave.arrival += charge->time;
			g_ptr_array_add (waves, lrg_blast_wave_copy (&wave));
		}
		if (self->snapshot != NULL)
			add_bounces (self, charge, point, waves);
	}
	g_ptr_array_sort (waves, first_first);
	return waves;
}

/* the room of @point when it is one that holds pressure */
static const LrgAirRoom *
closed_room (LrgBlastField *self,
             const gfloat  *point)
{
	const LrgAirRoom *room;
	guint             id;

	if (self->snapshot == NULL)
		return NULL;
	id = lrg_air_snapshot_get_room_at (self->snapshot, point);
	room = id != 0 ? lrg_air_snapshot_find_room (self->snapshot, id) : NULL;
	return room != NULL && !room->outside && room->volume > 0.0f ? room : NULL;
}

gdouble
lrg_blast_field_get_room_pressure (LrgBlastField *self,
                                   const gfloat  *point)
{
	const LrgAirRoom *room;
	gdouble           mass = 0.0;
	guint             i;

	g_return_val_if_fail (LRG_IS_BLAST_FIELD (self) && point != NULL, 0.0);

	room = closed_room (self, point);
	if (room == NULL)
		return 0.0;
	for (i = 0; i < self->charges->len; i++)
	{
		const Charge *charge = &g_array_index (self->charges, Charge, i);

		if (lrg_air_snapshot_get_room_at (self->snapshot, charge->at) == room->id)
			mass += charge->mass;
	}
	return mass > 0.0 ? 2.25e6 * pow (MIN (mass / room->volume, 5.0), 0.72) : 0.0;
}

gdouble
lrg_blast_field_get_pressure (LrgBlastField *self,
                              const gfloat  *point,
                              gdouble        time)
{
	g_autoptr(GPtrArray) waves = NULL;
	const LrgAirRoom    *room;
	gdouble              sum = 0.0;
	gdouble              stays;
	guint                i;

	g_return_val_if_fail (LRG_IS_BLAST_FIELD (self) && point != NULL, 0.0);

	waves = lrg_blast_field_get_waves (self, point);
	for (i = 0; i < waves->len; i++)
	{
		const LrgBlastWave *wave = g_ptr_array_index (waves, i);

		sum += lrg_blast_wave_get_pressure (wave, time - wave->arrival);
	}
	stays = lrg_blast_field_get_room_pressure (self, point);
	room = stays > 0.0 ? closed_room (self, point) : NULL;
	if (room != NULL)
	{
		gdouble first = G_MAXDOUBLE;
		gdouble open = 0.0;
		gdouble since;

		for (i = 0; i < self->charges->len; i++)
			first = MIN (first, g_array_index (self->charges, Charge, i).time);
		for (i = 0; i < lrg_air_snapshot_get_n_openings (self->snapshot); i++)
		{
			const LrgAirOpening *o = lrg_air_snapshot_get_opening (self->snapshot, i);

			if (o->room_a == room->id || o->room_b == room->id)
				open += o->area;
		}
		/* mixed after sound has crossed the room twice; leaves through the
		 * openings at 0.6 of the speed of sound */
		since = time - first;
		if (since > 0.0)
			sum += stays * MIN (since / (2.0 * cbrt (room->volume) / LRG_AIR_C), 1.0) *
			       exp (-since * 0.6 * LRG_AIR_C * open / room->volume);
	}
	return sum;
}

/* A little before the side of a box that faces the charge, in the air: what is
 * in the box itself is solid to the grid. */
static gdouble
face_of (const Charge  *charge,
         const gdouble *low,
         const gdouble *high,
         gfloat        *out_face)
{
	gdouble at[3];
	gdouble away = 0.0;
	guint   k;

	for (k = 0; k < 3; k++)
	{
		at[k] = CLAMP ((gdouble) charge->at[k], low[k], high[k]);
		away += (charge->at[k] - at[k]) * (charge->at[k] - at[k]);
	}
	away = sqrt (away);
	for (k = 0; k < 3; k++)
		out_face[k] = (gfloat) (away > 0.05 ? at[k] + (charge->at[k] - at[k]) * 0.05 / away : charge->at[k]);
	return away;
}

/* what the wave of a charge does to a body; FALSE for next to nothing */
static gboolean
push_of (LrgBlastField    *self,
         const Charge     *charge,
         LrgDynamicsWorld *world,
         guint             id,
         gfloat           *out_push,
         gdouble          *out_time)
{
	LrgDynamicsBodyKind kind;
	LrgBlastWave        wave;
	gfloat              low[3];
	gfloat              high[3];
	gfloat              face[3];
	gfloat              from[3];
	gfloat              middle[3];
	gdouble             lower[3];
	gdouble             upper[3];
	gdouble             size[3];
	gdouble             d[3];
	gdouble             length;
	gdouble             most;
	gdouble             area;
	gdouble             impulse;
	guint               k;

	if (id == self->ignored || !lrg_dynamics_world_get_body_kind (world, id, &kind, NULL) || kind != LRG_DYNAMICS_BODY_DYNAMIC ||
	    !lrg_dynamics_world_get_body_aabb (world, id, low, high, NULL))
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		lower[k] = low[k];
		upper[k] = high[k];
		middle[k] = 0.5f * (low[k] + high[k]);
		size[k] = MAX (high[k] - low[k], 1e-4f);
	}
	/* most of it are far off: not even 5 cm/s in the open */
	(void) face_of (charge, lower, upper, face);
	most = MAX (MAX (size[0] * size[1], size[1] * size[2]), size[0] * size[2]) * sqrt (3.0);
	(void) lrg_blast_wave_init (&wave, charge->mass, MAX (apart (face, charge->at), 1e-2), charge->burst);
	if (wave.reflected_impulse * most < 0.05 * lrg_dynamics_world_get_mass (world, id))
		return FALSE;
	if (!first_wave (self, charge, face, &wave, from))
		return FALSE;
	length = MAX (apart (middle, from), 1e-3);
	for (k = 0; k < 3; k++)
		d[k] = (middle[k] - from[k]) / length;
	/* the area it shows, as a square */
	area = fabs (d[0]) * size[1] * size[2] + fabs (d[1]) * size[0] * size[2] + fabs (d[2]) * size[0] * size[1];
	if (area <= 0.0)
		return FALSE;
	impulse = lrg_blast_wave_get_impulse_on (&wave, sqrt (area), sqrt (area), size[0] * size[1] * size[2] / area, FALSE);
	for (k = 0; k < 3; k++)
		out_push[k] = (gfloat) (d[k] * impulse);
	*out_time = charge->time + wave.arrival;
	return TRUE;
}

guint
lrg_blast_field_push_bodies (LrgBlastField    *self,
                             LrgDynamicsWorld *world)
{
	g_autoptr(GArray) ids = NULL;
	guint             pushed = 0;
	guint             i;
	guint             c;
	guint             k;

	g_return_val_if_fail (LRG_IS_BLAST_FIELD (self) && LRG_IS_DYNAMICS_WORLD (world), 0);

	ids = lrg_dynamics_world_get_body_ids (world);
	for (i = 0; i < ids->len; i++)
	{
		guint    id = g_array_index (ids, guint, i);
		gfloat   push[3] = { 0.0f, 0.0f, 0.0f };
		gboolean any = FALSE;

		for (c = 0; c < self->charges->len; c++)
		{
			gfloat  one[3];
			gdouble time;

			if (!push_of (self, &g_array_index (self->charges, Charge, c), world, id, one, &time))
				continue;
			for (k = 0; k < 3; k++)
				push[k] += one[k];
			any = TRUE;
		}
		if (any && lrg_dynamics_world_apply_impulse (world, id, push, NULL, NULL))
			pushed++;
	}
	return pushed;
}

/* what the wave of a charge does to a destructible; NULL for nothing */
static LrgDamageEvent *
blow_of (LrgBlastField   *self,
         const Charge    *charge,
         LrgDestructible *thing,
         gdouble          energy_scale,
         guint64          seed,
         gdouble         *out_time)
{
	guint64                 rng = lrg_dsp_rng_seed (seed);
	gdouble                 luck = lrg_dsp_rng_unit (&rng);
	LrgDestructionMaterial *material = lrg_destructible_get_material (thing);
	gboolean                glass = material != NULL && g_strcmp0 (lrg_destruction_material_get_name (material), "glass") == 0;
	LrgDamageEvent         *event;
	LrgBlastWave            wave;
	gdouble                 low[3];
	gdouble                 high[3];
	gdouble                 size[3];
	gfloat                  face[3];
	gfloat                  from[3];
	gdouble                 area;
	gdouble                 energy = 0.0;
	gdouble                 length;
	guint                   k;

	if (lrg_destructible_get_dimension (thing) != LRG_DESTRUCTION_DIMENSION_3D ||
	    lrg_destructible_get_state (thing) == LRG_DESTRUCTIBLE_STATE_DESTROYED)
		return NULL;
	lrg_destructible_get_bounds (thing, low, high);
	for (k = 0; k < 3; k++)
		size[k] = MAX (high[k] - low[k], 1e-4);
	area = MAX (MAX (size[0] * size[1], size[1] * size[2]), size[0] * size[2]);
	(void) face_of (charge, low, high, face);
	/* what holds in the open holds behind a wall */
	(void) lrg_blast_wave_init (&wave, charge->mass, MAX (apart (face, charge->at), 1e-2), charge->burst);
	if (wave.peak < 10.0 || (glass && luck >= lrg_blast_get_window_probability (wave.peak, area)))
		return NULL;
	if (!first_wave (self, charge, face, &wave, from))
		return NULL;
	if (glass)
	{
		if (luck >= lrg_blast_get_window_probability (wave.peak, area))
			return NULL;
		/* a pane that breaks breaks all over */
		energy = 10.0 * (lrg_destruction_material_get_hardness (material) +
		                 lrg_destruction_material_get_toughness (material) * size[0] * size[1] * size[2]);
	}
	else
	{
		const guint n = 200;
		gdouble     dt = wave.duration / n;
		guint       s;

		for (s = 0; s < n; s++)
		{
			gdouble p = lrg_blast_wave_get_pressure (&wave, (s + 0.5) * dt);

			energy += p * p / (LRG_AIR_RHO * LRG_AIR_C) * dt;
		}
		/* there is no more in it than in the charge */
		energy = MIN (energy, TNT_ENERGY * charge->mass / (2.0 * G_PI * MAX (wave.distance * wave.distance, 0.01)));
		energy *= MIN (area, 1.0) * energy_scale;
	}
	if (energy <= 0.0)
		return NULL;
	event = lrg_damage_event_new (LRG_DAMAGE_KIND_EXPLOSION, LRG_DAMAGE_TYPE_BLAST);
	event->falloff = LRG_DAMAGE_FALLOFF_CONSTANT;
	length = 0.0;
	for (k = 0; k < 3; k++)
	{
		event->position[k] = 0.5 * (low[k] + high[k]);
		event->direction[k] = CLAMP ((gdouble) from[k], low[k], high[k]) - from[k];
		length += event->direction[k] * event->direction[k];
	}
	length = sqrt (length);
	for (k = 0; k < 3; k++)
		event->direction[k] = length > 1e-6 ? event->direction[k] / length : 0.0;
	event->radius = 0.5 * sqrt (size[0] * size[0] + size[1] * size[1] + size[2] * size[2]) + 0.01;
	event->energy = energy;
	event->impulse = lrg_blast_wave_get_impulse_on (&wave, MIN (sqrt (area), 0.3), MIN (sqrt (area), 0.3), 0.02, FALSE);
	event->seed = lrg_dsp_rng_next (&rng);
	*out_time = charge->time + wave.arrival;
	return event;
}

guint
lrg_blast_field_damage (LrgBlastField       *self,
                        LrgDestructionWorld *world,
                        gdouble              energy_scale,
                        guint64              seed)
{
	guint hit = 0;
	guint i;
	guint c;

	g_return_val_if_fail (LRG_IS_BLAST_FIELD (self) && LRG_IS_DESTRUCTION_WORLD (world), 0);

	for (i = 0; i < lrg_destruction_world_get_count (world); i++)
	{
		gboolean any = FALSE;

		for (c = 0; c < self->charges->len; c++)
		{
			gdouble                   time;
			g_autoptr(LrgDamageEvent) event = blow_of (self, &g_array_index (self->charges, Charge, c),
			                                           lrg_destruction_world_get_nth (world, i), energy_scale,
			                                           seed + i * 1021u + c, &time);

			if (event != NULL && lrg_destruction_world_queue_damage (world, event, NULL))
				any = TRUE;
		}
		hit += any;
	}
	return hit;
}

/* bodies and things looked at before the front is there, each call */
#define AHEAD (6)

/* Whether to look now at what the wave of charge @c does to number @what:
 * once, at the latest when the front could be there in the open.  @spare more
 * are looked at before their time, so that no step has to do them all. */
static gboolean
meets (LrgBlastField *self,
       guint          c,
       gboolean       thing,
       guint          what,
       const gdouble *low,
       const gdouble *high,
       gdouble        until,
       guint         *spare)
{
	const Charge *charge = &g_array_index (self->charges, Charge, c);
	gint64        key = (gint64) (((guint64) c << 33) | ((guint64) (thing != FALSE) << 32) | what);
	gint64       *kept;
	gdouble       away = 0.0;
	LrgBlastWave  open;
	guint         k;

	if (g_hash_table_contains (self->met, &key))
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		gdouble d = charge->at[k] - CLAMP ((gdouble) charge->at[k], low[k], high[k]);

		away += d * d;
	}
	if (away <= REACH * REACH * pow (charge->mass, 2.0 / 3.0))
	{
		(void) lrg_blast_wave_init (&open, charge->mass, MAX (sqrt (away), 1e-2), charge->burst);
		if (charge->time + open.arrival >= until)
		{
			if (*spare == 0)
				return FALSE;
			(*spare)--;
		}
	}
	kept = g_new (gint64, 1);
	*kept = key;
	g_hash_table_add (self->met, kept);
	return away <= REACH * REACH * pow (charge->mass, 2.0 / 3.0);
}

gboolean
lrg_blast_field_advance (LrgBlastField       *self,
                         LrgDynamicsWorld    *bodies,
                         LrgDestructionWorld *things,
                         gdouble              until,
                         gdouble              energy_scale,
                         guint64              seed)
{
	g_autoptr(GArray) ids = NULL;
	gboolean          more = FALSE;
	guint             spare = AHEAD;
	guint             c;
	guint             i;

	g_return_val_if_fail (LRG_IS_BLAST_FIELD (self), FALSE);
	g_return_val_if_fail (bodies == NULL || LRG_IS_DYNAMICS_WORLD (bodies), FALSE);
	g_return_val_if_fail (things == NULL || LRG_IS_DESTRUCTION_WORLD (things), FALSE);

	for (c = 0; c < self->charges->len; c++)
	{
		const Charge *charge = &g_array_index (self->charges, Charge, c);
		LrgBlastWave  edge;

		if (charge->time >= until)
		{
			more = TRUE;
			continue;
		}
		(void) lrg_blast_wave_init (&edge, charge->mass, REACH * cbrt (charge->mass), charge->burst);
		if (charge->time + edge.arrival < until - 1.0)
			continue;                    /* gone by, a second ago */
		more = TRUE;
		if (bodies != NULL && ids == NULL)
			ids = lrg_dynamics_world_get_body_ids (bodies);
		for (i = 0; ids != NULL && i < ids->len; i++)
		{
			guint   id = g_array_index (ids, guint, i);
			gfloat  low[3];
			gfloat  high[3];
			gdouble lower[3];
			gdouble upper[3];
			guint   k;
			Push    push;

			if (!lrg_dynamics_world_get_body_aabb (bodies, id, low, high, NULL))
				continue;
			for (k = 0; k < 3; k++)
			{
				lower[k] = low[k];
				upper[k] = high[k];
			}
			if (!meets (self, c, FALSE, id, lower, upper, until, &spare))
				continue;
			push.body = id;
			if (push_of (self, charge, bodies, id, push.push, &push.time))
				g_array_append_val (self->bodies, push);
		}
		for (i = 0; things != NULL && i < lrg_destruction_world_get_count (things); i++)
		{
			LrgDestructible *thing = lrg_destruction_world_get_nth (things, i);
			gdouble          low[3];
			gdouble          high[3];
			Blow             blow;

			lrg_destructible_get_bounds (thing, low, high);
			if (!meets (self, c, TRUE, i, low, high, until, &spare))
				continue;
			blow.event = blow_of (self, charge, thing, energy_scale, seed + i * 1021u + c, &blow.time);
			if (blow.event == NULL)
				continue;
			blow.thing = g_object_ref (thing);
			g_array_append_val (self->things, blow);
		}
	}
	for (i = self->bodies->len; i-- > 0;)
	{
		const Push *push = &g_array_index (self->bodies, Push, i);

		if (push->time >= until)
			continue;
		if (bodies != NULL)
			(void) lrg_dynamics_world_apply_impulse (bodies, push->body, push->push, NULL, NULL);
		g_array_remove_index_fast (self->bodies, i);
	}
	for (i = self->things->len; i-- > 0;)
	{
		const Blow *blow = &g_array_index (self->things, Blow, i);

		if (blow->time >= until)
			continue;
		if (things != NULL)
			(void) lrg_destruction_world_queue_damage (things, blow->event, NULL);
		g_array_remove_index_fast (self->things, i);
	}
	return more || self->bodies->len > 0 || self->things->len > 0;
}

void
lrg_blast_field_ignore_body (LrgBlastField *self,
                             guint          body)
{
	g_return_if_fail (LRG_IS_BLAST_FIELD (self));
	self->ignored = body;
}

GPtrArray *
lrg_blast_field_make_sounds (LrgBlastField *self,
                             const gfloat  *point)
{
	GPtrArray *sounds;
	guint      c;

	g_return_val_if_fail (LRG_IS_BLAST_FIELD (self) && point != NULL, NULL);

	sounds = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_air_pulse_unref);
	for (c = 0; c < self->charges->len; c++)
	{
		const Charge       *charge = &g_array_index (self->charges, Charge, c);
		LrgBlastWave        wave;
		LrgAirPulse        *sound;
		gdouble             distance = MAX (apart (charge->at, point), 0.1);
		guint               n;
		guint               n_fine;
		guint               i;
		g_autofree gdouble *fine = NULL;
		g_autofree gfloat  *p = NULL;

		(void) lrg_blast_wave_init (&wave, charge->mass, distance, charge->burst);
		n = (guint) (MIN (wave.duration + wave.negative_duration, 5.0) * LRG_SYNTH_RATE) + 4u * LRG_AIR_PULSE_LEAD;
		n_fine = n * LRG_SYNTH_OVER;
		fine = g_new (gdouble, n_fine);
		p = g_new0 (gfloat, n);
		for (i = 0; i < n_fine; i++)
			fine[i] = distance * lrg_blast_wave_get_pressure (&wave, (gdouble) i / LRG_SYNTH_FINE);
		lrg_synth_decimate (fine, n_fine, p, n);
		/* it was faster than sound at first */
		sound = lrg_air_pulse_new (LRG_AIR_PULSE_BLAST, p, n, charge->at,
		                           charge->time + wave.arrival - distance / LRG_AIR_C -
		                           (gdouble) LRG_AIR_PULSE_LEAD / LRG_SYNTH_RATE);
		/* the data are for charges on the ground, with what it sends back */
		lrg_air_pulse_set_grounded (sound, charge->burst == LRG_BLAST_BURST_GROUND);
		g_ptr_array_add (sounds, sound);
	}
	return sounds;
}
