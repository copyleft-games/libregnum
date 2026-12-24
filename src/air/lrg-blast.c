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
#include <string.h>

#include "lrg-blast.h"
#include "lrg-air-synth-private.h"
#include "../destruction/lrg-destruction-material.h"

/* 1 kg in the air is worth 1 / 1.8 kg on the ground (the usual factor: some
 * of the 2 of a perfect mirror goes into the ground) */
#define GROUND_FACTOR (1.8)
#define PSI           (6894.757)
#define TNT_ENERGY    (4.6e6)      /* J/kg */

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
	/* Krauthammer and Altenberg (2000): 0.35 / Z bar, at most 0.1.  The
	 * impulse below grows to that above (Rigby et al., 2014: they are the
	 * same at Z = 8); Granstrom's cubic has 9/16 of peak times duration. */
	self->negative = MIN (MIN (0.35e5 / z, 1e4), 0.6 * self->peak);
	self->negative_duration = 16.0 / 9.0 * self->impulse * MIN (z / 8.0, 1.0) / self->negative;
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
	const guint n = 2000;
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
};

G_DEFINE_FINAL_TYPE (LrgBlastField, lrg_blast_field, G_TYPE_OBJECT)

static void
lrg_blast_field_finalize (GObject *object)
{
	LrgBlastField *self = LRG_BLAST_FIELD (object);

	g_clear_pointer (&self->snapshot, lrg_air_snapshot_unref);
	g_array_unref (self->charges);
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
                  LrgBlastWave  *out)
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
	}
	weaker_wave (charge, best_way, peak, out);
	return TRUE;
}

/* Round one corner: the place that sees both with the shortest way, and
 * Kurze and Anderson's loss for the detour. */
static gboolean
round_corner (LrgBlastField *self,
              const Charge  *charge,
              const gfloat  *point,
              LrgBlastWave  *out)
{
	const gdouble golden = G_PI * (3.0 - sqrt (5.0));
	gdouble       straight = apart (charge->at, point);
	gdouble       best = G_MAXDOUBLE;
	gdouble       fresnel;
	gdouble       loss;
	guint         i;

	for (i = 0; i < 192; i++)
	{
		gdouble   y = 1.0 - 2.0 * (i + 0.5) / 192.0;
		gdouble   r = sqrt (1.0 - y * y);
		gfloat    d[3];
		gfloat    q[3];
		LrgAirHit hit;
		gdouble   far = 2.0 * straight;
		gdouble   t;

		d[0] = (gfloat) (r * cos (golden * i));
		d[1] = (gfloat) y;
		d[2] = (gfloat) (r * sin (golden * i));
		if (lrg_air_snapshot_trace (self->snapshot, point, d, (gfloat) far, &hit))
			far = hit.distance;
		for (t = 0.25; t < far; t += 0.25)
		{
			guint   k;
			gdouble way;

			for (k = 0; k < 3; k++)
				q[k] = point[k] + d[k] * (gfloat) t;
			way = t + apart (q, charge->at);
			if (way < best && in_sight (self, q, charge->at))
				best = way;
		}
	}
	if (best == G_MAXDOUBLE)
		return FALSE;
	(void) lrg_blast_wave_init (out, charge->mass, best, charge->burst);
	/* most of a blast is at the frequency of twice its positive phase */
	fresnel = 2.0 * (best - straight) / (LRG_AIR_C * 2.0 * out->duration);
	loss = 5.0;
	if (fresnel > 0.0)
		loss += 20.0 * log10 (sqrt (2.0 * G_PI * fresnel) / tanh (sqrt (2.0 * G_PI * fresnel)));
	weaker_wave (charge, best, out->peak * pow (10.0, -MIN (loss, 25.0) / 20.0), out);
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
            LrgBlastWave  *out)
{
	if (in_sight (self, charge->at, point))
	{
		(void) lrg_blast_wave_init (out, charge->mass, MAX (apart (charge->at, point), 1e-2), charge->burst);
		return TRUE;
	}
	return through_openings (self, charge, point, out) || round_corner (self, charge, point, out);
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

		if (first_wave (self, charge, point, &wave))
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

/* the point a wave seems to come from: the charge, or where it turned the
 * last corner; the charge will do for a push */
guint
lrg_blast_field_push_bodies (LrgBlastField    *self,
                             LrgDynamicsWorld *world)
{
	g_autoptr(GArray) ids = NULL;
	guint             pushed = 0;
	guint             i;
	guint             k;

	g_return_val_if_fail (LRG_IS_BLAST_FIELD (self) && LRG_IS_DYNAMICS_WORLD (world), 0);

	ids = lrg_dynamics_world_get_body_ids (world);
	for (i = 0; i < ids->len; i++)
	{
		guint               id = g_array_index (ids, guint, i);
		LrgDynamicsBodyKind kind;
		gfloat              low[3];
		gfloat              high[3];
		gfloat              middle[3];
		gfloat              push[3] = { 0.0f, 0.0f, 0.0f };
		gboolean            any = FALSE;
		guint               c;

		if (!lrg_dynamics_world_get_body_kind (world, id, &kind, NULL) || kind != LRG_DYNAMICS_BODY_DYNAMIC ||
		    !lrg_dynamics_world_get_body_aabb (world, id, low, high, NULL))
			continue;
		for (k = 0; k < 3; k++)
			middle[k] = 0.5f * (low[k] + high[k]);
		for (c = 0; c < self->charges->len; c++)
		{
			const Charge *charge = &g_array_index (self->charges, Charge, c);
			LrgBlastWave  wave;
			gdouble       d[3];
			gdouble       size[3];
			gdouble       length = MAX (apart (middle, charge->at), 1e-3);
			gdouble       face;
			gdouble       side;
			gdouble       impulse;

			if (!first_wave (self, charge, middle, &wave))
				continue;
			for (k = 0; k < 3; k++)
			{
				d[k] = (middle[k] - charge->at[k]) / length;
				size[k] = MAX (high[k] - low[k], 1e-4f);
			}
			/* the area it shows, as a square */
			face = fabs (d[0]) * size[1] * size[2] + fabs (d[1]) * size[0] * size[2] + fabs (d[2]) * size[0] * size[1];
			side = sqrt (face);
			impulse = lrg_blast_wave_get_impulse_on (&wave, side, side, size[0] * size[1] * size[2] / face, FALSE);
			for (k = 0; k < 3; k++)
				push[k] += (gfloat) (d[k] * impulse);
			any = TRUE;
		}
		if (any && lrg_dynamics_world_apply_impulse (world, id, push, NULL, NULL))
			pushed++;
	}
	return pushed;
}

guint
lrg_blast_field_damage (LrgBlastField       *self,
                        LrgDestructionWorld *world,
                        gdouble              energy_scale,
                        guint64              seed)
{
	guint64 rng = lrg_dsp_rng_seed (seed);
	guint   hit = 0;
	guint   i;
	guint   k;

	g_return_val_if_fail (LRG_IS_BLAST_FIELD (self) && LRG_IS_DESTRUCTION_WORLD (world), 0);

	for (i = 0; i < lrg_destruction_world_get_count (world); i++)
	{
		LrgDestructible        *thing = lrg_destruction_world_get_nth (world, i);
		LrgDestructionMaterial *material = lrg_destructible_get_material (thing);
		gdouble                 luck = lrg_dsp_rng_unit (&rng);
		gdouble                 low[3];
		gdouble                 high[3];
		guint                   c;

		if (lrg_destructible_get_dimension (thing) != LRG_DESTRUCTION_DIMENSION_3D ||
		    lrg_destructible_get_state (thing) == LRG_DESTRUCTIBLE_STATE_DESTROYED)
			continue;
		lrg_destructible_get_bounds (thing, low, high);
		for (c = 0; c < self->charges->len; c++)
		{
			const Charge             *charge = &g_array_index (self->charges, Charge, c);
			g_autoptr(LrgDamageEvent) event = NULL;
			gfloat                    face[3];
			gdouble                   at[3];
			gdouble                   size[3];
			gdouble                   middle[3];
			gdouble                   area;
			gdouble                   away;
			gdouble                   energy = 0.0;
			LrgBlastWave              wave;

			for (k = 0; k < 3; k++)
			{
				at[k] = CLAMP ((gdouble) charge->at[k], low[k], high[k]);
				size[k] = MAX (high[k] - low[k], 1e-4);
				middle[k] = 0.5 * (low[k] + high[k]);
			}
			/* a hand's breadth before the face, in the air */
			away = sqrt ((charge->at[0] - at[0]) * (charge->at[0] - at[0]) + (charge->at[1] - at[1]) * (charge->at[1] - at[1]) +
			             (charge->at[2] - at[2]) * (charge->at[2] - at[2]));
			for (k = 0; k < 3; k++)
				face[k] = (gfloat) (away > 0.11 ? at[k] + (charge->at[k] - at[k]) * 0.1 / away : charge->at[k]);
			if (!first_wave (self, charge, face, &wave))
				continue;
			area = MAX (MAX (size[0] * size[1], size[1] * size[2]), size[0] * size[2]);
			if (material != NULL && g_strcmp0 (lrg_destruction_material_get_name (material), "glass") == 0)
			{
				if (luck >= lrg_blast_get_window_probability (wave.peak, area))
					continue;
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
				continue;
			event = lrg_damage_event_new (LRG_DAMAGE_KIND_EXPLOSION, LRG_DAMAGE_TYPE_BLAST);
			event->falloff = LRG_DAMAGE_FALLOFF_CONSTANT;
			for (k = 0; k < 3; k++)
				event->position[k] = middle[k];
			event->radius = 0.5 * sqrt (size[0] * size[0] + size[1] * size[1] + size[2] * size[2]) + 0.01;
			event->energy = energy;
			event->impulse = lrg_blast_wave_get_impulse_on (&wave, MIN (sqrt (area), 0.3), MIN (sqrt (area), 0.3), 0.02, FALSE);
			event->seed = lrg_dsp_rng_next (&rng);
			for (k = 0; k < 3; k++)
				event->direction[k] = away > 1e-6 ? (at[k] - charge->at[k]) / away : 0.0;
			if (lrg_destruction_world_queue_damage (world, event, NULL))
			{
				hit++;
				break;
			}
		}
	}
	return hit;
}

GPtrArray *
lrg_blast_field_make_sounds (LrgBlastField *self,
                             const gfloat  *point)
{
	GPtrArray *sounds;
	guint      c;

	g_return_val_if_fail (LRG_IS_BLAST_FIELD (self) && point != NULL, NULL);

	sounds = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_air_sound_unref);
	for (c = 0; c < self->charges->len; c++)
	{
		const Charge       *charge = &g_array_index (self->charges, Charge, c);
		LrgBlastWave        wave;
		gdouble             distance = MAX (apart (charge->at, point), 0.1);
		guint               n;
		guint               n_fine;
		guint               i;
		g_autofree gdouble *fine = NULL;
		g_autofree gfloat  *p = NULL;

		(void) lrg_blast_wave_init (&wave, charge->mass, distance, charge->burst);
		n = (guint) (MIN (wave.duration + wave.negative_duration, 5.0) * LRG_SYNTH_RATE) + 4u * LRG_AIR_SOUND_LEAD;
		n_fine = n * LRG_SYNTH_OVER;
		fine = g_new (gdouble, n_fine);
		p = g_new0 (gfloat, n);
		for (i = 0; i < n_fine; i++)
			fine[i] = distance * lrg_blast_wave_get_pressure (&wave, (gdouble) i / LRG_SYNTH_FINE);
		lrg_synth_decimate (fine, n_fine, p, n);
		/* it was faster than sound at first */
		g_ptr_array_add (sounds, lrg_air_sound_new (LRG_AIR_SOUND_BLAST, p, n, charge->at,
		                                            charge->time + wave.arrival - distance / LRG_AIR_C -
		                                            (gdouble) LRG_AIR_SOUND_LEAD / LRG_SYNTH_RATE));
	}
	return sounds;
}
