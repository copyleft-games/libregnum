/* lrg-substance-bench-time.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The tests "heat" and "age", by LrgHeating and LrgAgeing.
 *
 * Those two come with another branch of the epic (materials/time2).  Until their headers
 * lie beside this file it holds nothing, and the two tests are in no list; the build
 * finds them by itself (see the rule for this file in the Makefile).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-substance-bench-private.h"
#include "lrg-substance-private.h"

#if __has_include("lrg-ageing-join.h") && __has_include("lrg-heating.h")

#include "lrg-ageing-join.h"
#include "lrg-climate.h"

#define N_FRAMES (60u)

static gdouble
number_of (LrgSubstanceBench *bench,
           LrgSubstanceTest  *test,
           const gchar       *option)
{
	return lrg_substance_bench_get_number (bench, lrg_substance_test_get_kind (test), option);
}

static void
draw_box (LrgSubstanceTest *test,
          LrgSubstanceRole  role,
          gdouble           x0,
          gdouble           y0,
          gdouble           x1,
          gdouble           y1,
          gdouble           level)
{
	const LrgSubstancePoint p[4] = { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } };

	lrg_substance_test_add_shape (test, role, LRG_SUBSTANCE_FORM_AREA, p, 4, 0.0, level);
}

/* a bench tests whether or not a game has the parts on: they are on for this thing alone */
static LrgAgeingSettings *
new_settings (GObject    **out_thing,
              const gchar *part)
{
	GObject           *thing = g_object_new (G_TYPE_OBJECT, NULL);
	LrgAgeingSettings *settings = lrg_ageing_settings_new (thing);

	lrg_ageing_settings_set (settings, part, 1.0);
	*out_thing = thing;
	return settings;
}

/* ---- fifty years ---- */

static gboolean
test_age (LrgSubstanceBench  *bench,
          LrgSubstance       *s,
          LrgSubstanceTest   *test,
          gpointer            user_data,
          GError            **error)
{
	const gdouble                thickness = number_of (bench, test, "thickness");
	const gdouble                span = number_of (bench, test, "time");
	g_autofree gchar            *place = lrg_substance_bench_get_word (bench, "age", "place");
	g_autoptr(GObject)           thing = NULL;
	g_autoptr(LrgAgeingSettings) settings = new_settings (&thing, "decay");
	g_autoptr(LrgAgeing)         ageing = lrg_ageing_new_of (s, thickness, 2);
	g_autoptr(LrgClimate)        climate = lrg_climate_new (place);
	g_autoptr(GPtrArray)         laws = lrg_ageing_law_list ();
	const gdouble                strong = lrg_ageing_ask (ageing, "tensile-strength", 293.15, 0.0, 0.0);
	const gdouble                stretch = lrg_ageing_ask (ageing, "strain-at-break", 293.15, 0.0, 0.0);
	const gchar                 *worst = NULL;
	gdouble                      gone = NAN;
	gdouble                      left = thickness;
	gdouble                      bears;
	gdouble                      brittle;
	guint                        i;
	g_autofree gchar            *t_span = _lrg_substance_say (span, "s");
	g_autofree gchar            *t_loss = NULL;
	g_autofree gchar            *t_bears = NULL;
	g_autofree gchar            *t_gone = NULL;
	g_autofree gchar            *t_brittle = NULL;

	{
		/* the laws of ageing know nothing of melting: ice would stand for fifty years */
		const gdouble   melts = lrg_substance_ask (s, "melting-point", NAN, NAN, NAN);
		LrgSurroundings year;

		lrg_climate_get_mean (climate, &year);
		if (melts < year.temperature)
		{
			g_autofree gchar *at = _lrg_substance_say (melts, "K");
			g_autofree gchar *is = _lrg_substance_say (year.temperature, "K");

			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "%s melts at %s, and the mean of a year is %s there (%s): it does not stand for long",
			             lrg_substance_get_title (s), at, is, place);
			return FALSE;
		}
	}
	lrg_ageing_set_settings (ageing, settings);
	lrg_ageing_set_climate (ageing, climate);
	lrg_ageing_start (ageing, 0.0);
	(void) lrg_substance_test_add_curve (test, "what is left by time", "time", "s", "thickness", "m");
	(void) lrg_substance_test_add_curve (test, "strength by time", "time", "s", "strength by that when new", "%");
	for (i = 0; i <= N_FRAMES; i++)
	{
		const gdouble time = span * i / N_FRAMES;
		gdouble       now;
		gdouble       eaten;

		lrg_ageing_look (ageing, time);
		left = lrg_ageing_get_thickness (ageing);
		now = lrg_ageing_ask (ageing, "tensile-strength", 293.15, 0.0, 0.0);
		lrg_substance_test_add_point (test, 0, time, left);
		if (strong > 0.0)
			lrg_substance_test_add_point (test, 1, time, 100.0 * now / strong);
		if (isnan (gone) && left <= 0.02 * thickness)
			gone = time;
		eaten = 0.5 * (thickness - left);
		lrg_substance_test_begin_frame (test, time);
		draw_box (test, LRG_SUBSTANCE_ROLE_BEFORE, -2.0 * thickness, 0.0, 2.0 * thickness, thickness, 1.0);
		draw_box (test, LRG_SUBSTANCE_ROLE_RUST, -2.0 * thickness, 0.0, 2.0 * thickness, thickness, MIN (0.25 + eaten / (0.1 * thickness), 1.0));
		if (left > 0.0)
			draw_box (test, LRG_SUBSTANCE_ROLE_PIECE, -2.0 * thickness, eaten, 2.0 * thickness, eaten + left, 1.0);
	}
	{
		gdouble most = 0.0;

		/* the law that did most, each held against where it is a lot: a tenth of a
		 * millimetre, or a tenth of whatever has no unit */
		for (i = 0; i < laws->len; i++)
		{
			LrgAgeingLaw *law = g_ptr_array_index (laws, i);
			const gdouble amount = lrg_ageing_get_amount (ageing, lrg_ageing_law_get_name (law), NULL) / (strcmp (lrg_ageing_law_get_unit (law), "m") == 0 ? 1e-4 : 0.1);

			if (amount > most)
			{
				most = amount;
				worst = lrg_ageing_law_get_name (law);
			}
		}
	}
	bears = strong > 0.0 ? 100.0 * left / thickness * lrg_ageing_ask (ageing, "tensile-strength", 293.15, 0.0, 0.0) / strong : NAN;
	brittle = stretch > 0.0 ? 100.0 * lrg_ageing_ask (ageing, "strain-at-break", 293.15, 0.0, 0.0) / stretch : NAN;
	lrg_substance_test_add_number (test, "lost", thickness - left, "m", "thickness that is gone, from both faces");
	lrg_substance_test_add_number (test, "bears", bears, "%", "what it still bears by that when new");
	lrg_substance_test_add_number (test, "stretches", brittle, "%", "how far it still stretches by that when new");
	lrg_substance_test_add_number (test, "gone", gone, "s", "when nothing of it is left");
	t_loss = _lrg_substance_say (thickness - left, "m");
	t_bears = _lrg_substance_say (bears, NULL);
	t_gone = _lrg_substance_say (gone, "s");
	t_brittle = _lrg_substance_say (brittle, NULL);
	{
		g_autofree gchar *text = NULL;
		g_autofree gchar *stretch = brittle < 1.0 ? g_strdup ("it is brittle") : g_strdup_printf ("%s %% as far", t_brittle);
		const gboolean    held = !(thickness - left > 1e-5) && !(bears < 98.0) && !(brittle < 90.0);

		const gchar      *by = worst != NULL ? worst : "age";
		const gboolean    thinner = thickness - left > 1e-5;

		if (isfinite (gone))
			text = g_strdup_printf ("Gone after %s (%s; it stood: %s).", t_gone, by, place);
		else if (held)
			text = g_strdup_printf ("As it was after %s (it stood: %s).", t_span, place);
		else
			text = g_strdup_printf ("After %s it bears %s %% of what it did%s%s%s%s%s; most is done by %s (it stood: %s).", t_span, t_bears,
			                        thinner ? ", " : "", thinner ? t_loss : "", thinner ? " of it is gone" : "",
			                        brittle < 90.0 ? ", and it breaks sooner when stretched: " : "", brittle < 90.0 ? stretch : "", by, place);
		lrg_substance_test_set_sentence (test, text, held);
	}
	return TRUE;
}

/* ---- heat ---- */

static gboolean
test_heat (LrgSubstanceBench  *bench,
           LrgSubstance       *s,
           LrgSubstanceTest   *test,
           gpointer            user_data,
           GError            **error)
{
	const gdouble                thickness = number_of (bench, test, "thickness");
	const gdouble                fire = number_of (bench, test, "fire");
	const gdouble                span = number_of (bench, test, "time");
	g_autoptr(GObject)           thing = NULL;
	g_autoptr(LrgAgeingSettings) settings = new_settings (&thing, "heat");
	g_autoptr(LrgHeating)        heating = NULL;
	LrgHeatFace                  hot;
	LrgHeatFace                  cool;
	const gdouble                last = 3.0 * span;
	gdouble                      most = 293.15;
	gdouble                      least = HUGE_VAL;
	gdouble                      cold;
	gdouble                      molten = 0.0;
	gdouble                      deep;
	gboolean                     burnt = FALSE;
	guint                        i;
	guint                        k;
	g_autofree gchar            *t_fire = _lrg_substance_say (fire, "K");
	g_autofree gchar            *t_span = _lrg_substance_say (span, "s");
	g_autofree gchar            *t_most = NULL;
	g_autofree gchar            *t_least = NULL;
	g_autofree gchar            *t_char = NULL;

	if (!(lrg_substance_ask (s, "conductivity", NAN, NAN, NAN) > 0.0) || !(lrg_substance_ask (s, "heat-capacity", NAN, NAN, NAN) > 0.0))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "%s: nobody knows how heat goes through it", lrg_substance_get_title (s));
		return FALSE;
	}
	heating = lrg_heating_new_of (s, LRG_HEAT_PLATE, thickness, 0.0, 293.15);
	lrg_heating_set_settings (heating, settings);
	cold = lrg_heating_get_moment (heating);
	/* flames on both faces, then the air of a room; what melts runs off */
	lrg_heat_face_init (&hot, fire, 25.0);
	hot.flame = TRUE;
	hot.fall = 0.3;
	lrg_heat_face_init (&cool, 293.15, 8.0);
	cool.fall = 0.3;
	(void) lrg_substance_test_add_curve (test, "warmth by time", "time", "s", "in its middle", "K");
	(void) lrg_substance_test_add_curve (test, "what it bears by time", "time", "s", "by that when cold", "%");
	for (i = 0; i <= N_FRAMES; i++)
	{
		const gdouble time = last * i / N_FRAMES;
		gdouble       middle;
		gdouble       bears;
		gdouble       sound;
		gdouble       whole;
		gdouble       charred;
		gdouble       glow;

		if (i > 0)
		{
			const LrgHeatFace *around = time <= span * 1.0001 ? &hot : &cool;

			for (k = 0; k < 2; k++)
				lrg_heating_set_face (heating, k, around);
			lrg_heating_advance (heating, last / N_FRAMES);
		}
		whole = lrg_heating_get_thickness (heating);
		middle = lrg_heating_get_temperature (heating, 0.5 * whole);
		sound = lrg_heating_get_sound_thickness (heating);
		bears = cold > 0.0 ? 100.0 * lrg_heating_get_moment (heating) / cold : NAN;
		molten = MAX (molten, lrg_heating_get_molten_share (heating));
		burnt = burnt || lrg_heating_is_burning (heating, 0, NULL);
		most = MAX (most, middle);
		least = MIN (least, isfinite (bears) ? bears : HUGE_VAL);
		lrg_substance_test_add_point (test, 0, time, middle);
		if (isfinite (bears))
			lrg_substance_test_add_point (test, 1, time, bears);
		charred = 0.5 * MAX (whole - sound, 0.0);
		/* red from 500 C on, white at 1300 */
		glow = CLAMP ((lrg_heating_get_face_temperature (heating, 0) - 773.0) / 800.0, 0.0, 1.0);
		lrg_substance_test_begin_frame (test, time);
		draw_box (test, LRG_SUBSTANCE_ROLE_BEFORE, -2.0 * thickness, 0.0, 2.0 * thickness, thickness, 1.0);
		if (whole > 0.0)
			draw_box (test, LRG_SUBSTANCE_ROLE_RUST, -2.0 * thickness, 0.0, 2.0 * thickness, whole, 1.0);
		if (sound > 0.0)
			draw_box (test, LRG_SUBSTANCE_ROLE_PIECE, -2.0 * thickness, charred, 2.0 * thickness, charred + sound, 1.0);
		if (glow > 0.0 && whole > 0.0)
			draw_box (test, LRG_SUBSTANCE_ROLE_HOT, -2.0 * thickness, 0.0, 2.0 * thickness, whole, glow);
		if (time > 0.0 && time <= span * 1.0001)
			for (k = 0; k < 5; k++)
			{
				const gdouble           x = (k - 2.0) * 0.9 * thickness;
				const gdouble           high = thickness * (0.7 + 0.25 * sin (i * 1.7 + k * 2.1));
				const LrgSubstancePoint flame[3] = { { x - 0.3 * thickness, -1.2 * thickness }, { x + 0.3 * thickness, -1.2 * thickness }, { x, -1.2 * thickness + high } };

				lrg_substance_test_add_shape (test, LRG_SUBSTANCE_ROLE_HOT, LRG_SUBSTANCE_FORM_AREA, flame, 3, 0.0, 0.6);
			}
	}
	lrg_substance_test_add_number (test, "warmest", most, "K", "the warmest its middle gets");
	lrg_substance_test_add_number (test, "bears-hot", isfinite (least) ? least : NAN, "%", "the least it bears meanwhile by that when cold");
	/* what has melted or burnt away is not charred, and no plate is deeper than its half */
	deep = lrg_heating_get_char_depth (heating, 0);
	deep = isfinite (deep) ? CLAMP (deep, 0.0, 0.5 * thickness) : 0.0;
	if (molten > 0.01 && !burnt)
		deep = 0.0;
	lrg_substance_test_add_number (test, "charred", deep, "m", "how deep it is charred on each face");
	lrg_substance_test_add_number (test, "molten", 100.0 * molten, "%", "the most of it that was liquid");
	lrg_substance_test_add_number (test, "left", lrg_heating_get_sound_thickness (heating), "m", "thickness that is still sound afterwards");
	t_most = _lrg_substance_say (most, "K");
	t_least = _lrg_substance_say (isfinite (least) ? least : NAN, NULL);
	t_char = _lrg_substance_say (deep, "m");
	{
		g_autoptr(GString) text = g_string_new (NULL);
		const gdouble      left = lrg_heating_get_sound_thickness (heating);
		const gboolean     cracked = lrg_heating_is_cracked (heating);

		g_string_append_printf (text, "%s in flames of %s warm its middle to %s", t_span, t_fire, t_most);
		if (burnt)
			g_string_append (text, "; it burns");
		if (left < 0.02 * thickness)
			g_string_append (text, molten > 0.01 ? ", and it melts away" : ", and nothing sound is left");
		else
		{
			if (deep > 1e-4)
				g_string_append_printf (text, ", and chars it %s deep", t_char);
			if (molten > 0.01)
				g_string_append (text, ", and some of it melts");
			if (cracked)
				g_string_append (text, ", and the uneven warmth cracks it");
			if (isfinite (least))
				g_string_append_printf (text, "; at its weakest it bears %s %% of what it does cold", t_least);
		}
		g_string_append_c (text, '.');
		lrg_substance_test_set_sentence (test, text->str, left > 0.98 * thickness && !cracked && molten < 0.01);
	}
	return TRUE;
}

void
_lrg_substance_bench_register_time (void)
{
	g_autofree gchar *places = g_strjoinv (" ", (gchar **) lrg_climate_list_names ());

	lrg_substance_test_register ("heat", "Heat and cool", "A plate hangs in flames, and in the air of a room afterwards.", test_heat, NULL, NULL);
	lrg_substance_test_register_option ("heat", "thickness", "m", 0.01, 1e-4, 1.0, "how thick the piece is");
	lrg_substance_test_register_option ("heat", "fire", "K", 1073.15, 300.0, 3500.0, "how hot the flames are");
	lrg_substance_test_register_option ("heat", "time", "s", 600.0, 1.0, 86400.0, "how long it hangs in them");

	lrg_substance_test_register ("age", "Fifty years", "A plate stands somewhere for years.", test_age, NULL, NULL);
	lrg_substance_test_register_option ("age", "thickness", "m", 0.01, 1e-4, 1.0, "how thick the piece is");
	lrg_substance_test_register_word ("age", "place", "country", places, "where it stands");
	lrg_substance_test_register_option ("age", "time", "s", 50.0 * LRG_YEAR, 86400.0, 1000.0 * LRG_YEAR, "how long");
}

#else

void
_lrg_substance_bench_register_time (void)
{
}

#endif
