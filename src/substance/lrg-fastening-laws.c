/* lrg-fastening-laws.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The laws of joints that come with the engine.  They are registered like those
 * of a game.  Formulas are those of Eurocode 5 (timber) and 3 (steel) without
 * their safety factors; which of them holds is decided by numbers: something is
 * fibrous when its strength across is less than half of that along, and it
 * yields when it strains by more than a hundredth before it breaks.
 */

#include "config.h"

#include <math.h>

#include "lrg-fastening-private.h"
#include "lrg-grain.h"
#include "lrg-make-private.h"

#define NUMBER(what, name, otherwise, low, high) make_within (lrg_fastening_get_number ((what)->fastening, name, otherwise), low, high)

static gdouble
loss_of (const LrgStuff *stuff)
{
	gdouble loss = 0.0;

	lrg_stuff_get_state (stuff, NULL, NULL, &loss);
	return loss;
}

static gboolean
is_fibrous (const LrgStuff *stuff)
{
	return lrg_stuff_ask_or (stuff, "grain-ratio", 1.0) < 0.5;
}

static gboolean
yields (const LrgStuff *stuff)
{
	return lrg_stuff_ask_or (stuff, "strain-at-break", 0.0) >= 0.01;
}

static gdouble
tension_of (const LrgStuff *stuff)
{
	return make_within (lrg_stuff_ask_or (stuff, "tensile-strength", lrg_stuff_ask_or (stuff, "yield-strength", 0.0)), 0.0, 1e13);
}

static gdouble
shear_of (const LrgStuff *stuff)
{
	return make_within (lrg_stuff_ask_or (stuff, "shear-strength", tension_of (stuff) / sqrt (3.0)), 0.0, 1e13);
}

/* Pa a round bar presses into the edge of a hole with before it gives way */
static gdouble
bearing_of (const LrgStuff *stuff,
            gdouble         diameter,
            gdouble         angle,
            gboolean        drilled,
            gdouble         factor)
{
	const gdouble d = diameter * 1e3;
	const gdouble density = make_within (lrg_stuff_ask_or (stuff, "density", 400.0), 1.0, 2000.0);
	/* wet and hot wood gives way under a nail by the root of what it does when it is
	 * pressed: that is set so that nails in wet wood bear a quarter less than in dry, as the
	 * Wood Handbook (2010) has it on page 8-8; the American code (NDS) says 0.7 */
	const gdouble weaker = is_fibrous (stuff) ? sqrt (_lrg_stuff_get_change (stuff, "compressive-strength")) * (1.0 - lrg_stuff_get_rot (stuff)) : 1.0;
	gdouble       holds;

	if (is_fibrous (stuff))
	{
		if (!drilled)
			return 1e6 * factor * weaker * density * pow (d, -0.3);             /* EC5 8.15 */
		holds = 1e6 * factor * weaker * MAX (1.0 - 0.01 * d, 0.2) * density;              /* 8.16, 8.32 */
		if (d > 8.0)
		{
			/* 8.33: 1.35 for softwoods, 0.9 for hardwoods, which are the heavy ones */
			const gdouble k90 = 1.35 - 0.45 * CLAMP ((density - 500.0) / 100.0, 0.0, 1.0) + 0.015 * d;

			holds /= k90 * sin (angle) * sin (angle) + cos (angle) * cos (angle);
		}
		return holds;
	}
	return yields (stuff) ? 2.5 * tension_of (stuff) :                              /* EC3 table 3.4 */
	       make_within (lrg_stuff_ask_or (stuff, "compressive-strength", tension_of (stuff)), 0.0, 1e13);
}

/* A bar through two things that slide past each other: Johansen (1949), as
 * Eurocode 5 has it in 8.6 and 8.9. */
static gdouble
johansen (gdouble       f1,
          gdouble       t1,
          gdouble       f2,
          gdouble       t2,
          gdouble       d,
          gdouble       moment,
          gdouble       rope,
          const gchar **way)
{
	const gdouble beta = f2 / f1;
	const gdouble t = t2 / t1;
	const gdouble b2 = beta * beta;
	gdouble       mode[6];
	gdouble       least = HUGE_VAL;
	guint         i;

	mode[0] = f1 * t1 * d;
	mode[1] = f2 * t2 * d;
	mode[2] = f1 * t1 * d / (1.0 + beta) * (sqrt (beta + 2.0 * b2 * (1.0 + t + t * t) + b2 * beta * t * t) - beta * (1.0 + t));
	mode[3] = 1.05 * f1 * t1 * d / (2.0 + beta) * (sqrt (2.0 * beta * (1.0 + beta) + 4.0 * beta * (2.0 + beta) * moment / (f1 * d * t1 * t1)) - beta);
	mode[4] = 1.05 * f1 * t2 * d / (1.0 + 2.0 * beta) *
	          (sqrt (2.0 * b2 * (1.0 + beta) + 4.0 * beta * (1.0 + 2.0 * beta) * moment / (f1 * d * t2 * t2)) - beta);
	mode[5] = 1.15 * sqrt (2.0 * beta / (1.0 + beta)) * sqrt (2.0 * moment * f1 * d);
	for (i = 0; i < 6; i++)
	{
		/* a bar that is drawn askew pulls the two together */
		if (i >= 2)
			mode[i] += MIN (rope, mode[i]);
		if (mode[i] < least)
		{
			least = mode[i];
			*way = i < 3 ? "tears through" : "bends and draws";
		}
	}
	return least;
}

/* What is left of the strength of a bar in wood that has little wood round it, or
 * neighbours too near.  Eurocode 5: table 8.1 for rows along the grain, 8.2 (and 8.4
 * for bolts) for distances, 8.18 for boards too thin to be nailed without a hole.
 * Below those distances the code allows nothing; that strength goes down with the
 * distance is the rule of the American code (NDS, "geometry factor"), from memory. */
static gdouble
wood_round (const LrgFasteningCase *what,
            const LrgStuff         *side,
            gdouble                 thickness,
            gdouble                 angle,
            gdouble                 diameter,
            gboolean                bolt,
            gboolean                drilled)
{
	const gdouble mm = diameter * 1e3;
	const gdouble density = lrg_stuff_ask_or (side, "density", 400.0);
	const gdouble c = fabs (cos (angle));
	const gdouble s = fabs (sin (angle));
	const gdouble grain = what->line_angle - angle;
	const gboolean along_x = fabs (cos (grain)) > 0.7;
	const guint   n = along_x ? what->columns : what->rows;
	const guint   m = along_x ? what->rows : what->columns;
	const gdouble a1 = (along_x ? what->column_spacing : what->row_spacing) / diameter;
	const gdouble a2 = (along_x ? what->row_spacing : what->column_spacing) / diameter;
	const gdouble end = NUMBER (what, "end-distance", 0.0, 0.0, 1e3) / diameter;
	const gdouble edge = NUMBER (what, "edge-distance", 0.0, 0.0, 1e3) / diameter;
	const gboolean dense = density > 460.0;       /* of 420 at the weakest twentieth */
	gdouble       least[4];                 /* next along, next across, end, edge */
	gdouble       left = 1.0;

	if (bolt)
	{
		least[0] = 4.0 + c;
		least[1] = 4.0;
		least[2] = MAX (7.0, 80.0 / mm);
		least[3] = MAX (2.0 + 2.0 * s, 3.0);
	}
	else if (drilled)
	{
		least[0] = 4.0 + c;
		least[1] = 3.0 + s;
		least[2] = 7.0 + 5.0 * c;
		least[3] = 3.0 + (mm < 5.0 ? 2.0 : 4.0) * s;
	}
	else
	{
		least[0] = dense ? 7.0 + 8.0 * c : 5.0 + (mm < 5.0 ? 5.0 : 7.0) * c;
		least[1] = dense ? 7.0 : 5.0;
		least[2] = (dense ? 15.0 : 10.0) + 5.0 * c;
		least[3] = (dense ? 7.0 : 5.0) + (mm < 5.0 ? 2.0 : 5.0) * s;
	}
	if (n > 1 && a1 > 0.0)
	{
		/* n in a row hold as n^k of them, as far as the load goes along it */
		const gdouble k = a1 >= 14.0 ? 1.0 : a1 >= 10.0 ? 0.85 + 0.15 * (a1 - 10.0) / 4.0 : a1 >= 7.0 ? 0.7 + 0.05 * (a1 - 7.0) : MAX (0.5 + 0.2 * (a1 - 4.0) / 3.0, 0.3);

		left *= pow (pow (n, (bolt ? 0.9 * MIN (pow (a1 / 13.0, 0.25), 1.0 / 0.9) : k) - 1.0), c * c);
		left *= MIN (a1 / least[0], 1.0);
	}
	if (m > 1 && a2 > 0.0)
		left *= MIN (a2 / least[1], 1.0);
	if (end > 0.0)
		left *= MIN (end / least[2], 1.0);
	if (edge > 0.0)
		left *= MIN (edge / least[3], 1.0);
	if (!bolt && !drilled)
		left *= MIN (thickness * 1e3 / MAX (7.0 * mm, (13.0 * mm - 30.0) * density / 400.0), 1.0);
	return CLAMP (left, 0.02, 1.0);
}

/* Eurocode 5, 8.4: a beam that is pulled at across its grain near its lower edge
 * splits along it, at 14 b root (h' / (1 - h' / h)), N and mm; for one bar of them.
 * HUGE_VAL when it is not known how deep the beam is. */
static gdouble
splits_at (const LrgFasteningCase *what,
           const LrgStuff         *side,
           gdouble                 thickness,
           gdouble                 angle)
{
	const gdouble depth = NUMBER (what, "depth", 0.0, 0.0, 1e3) * 1e3;
	const gdouble edge = NUMBER (what, "edge-distance", 0.0, 0.0, 1e3) * 1e3;
	const gboolean along_x = fabs (cos (what->line_angle - angle)) > 0.7;
	const guint   m = along_x ? what->rows : what->columns;
	const gdouble reach = edge + (MAX (m, 1u) - 1u) * (along_x ? what->row_spacing : what->column_spacing) * 1e3;
	const gdouble s = fabs (sin (angle));

	if (depth <= 0.0 || edge <= 0.0 || reach >= depth || s < 0.1)
		return HUGE_VAL;
	return NUMBER (what, "splitting", 14.0, 0.0, 1e6) * thickness * 1e3 * sqrt (reach / (1.0 - reach / depth)) * _lrg_stuff_get_change (side, "shear-strength") *
	       (1.0 - lrg_stuff_get_rot (side)) / (s * MAX (what->columns * what->rows, 1u));
}

/* Nails, screws, bolts and rivets are bars; how they are held differs. */
static LrgFasteningHold *
hold_bar (const LrgFasteningCase *what,
          gpointer                user_data)
{
	const guint     kind = GPOINTER_TO_UINT (user_data);       /* 0 nail, 1 screw, 2 bolt, 3 rivet */
	static const gdouble usual[4][3] = { { 0.0031, 0.08, 0.007 }, { 0.005, 0.08, 0.01 }, { 0.012, 0.0, 0.018 }, { 0.01, 0.0, 0.016 } };
	LrgFasteningHold *hold = lrg_fastening_hold_new ();
	const gdouble   d0 = NUMBER (what, "diameter", usual[kind][0], 1e-5, 1.0);
	const gdouble   d = d0 - 2.0 * loss_of (what->own);
	const gdouble   length = NUMBER (what, "length", kind >= 2 ? what->near_thickness + what->far_thickness : usual[kind][1], 1e-5, 10.0);
	const gdouble   head = MAX (NUMBER (what, "head", usual[kind][2] / usual[kind][0] * d0, 0.0, 1.0) - 2.0 * loss_of (what->own), 0.0);
	const gdouble   t1 = what->near_thickness - loss_of (what->near);
	const gdouble   t2 = MIN (what->far_thickness - loss_of (what->far), length - what->near_thickness);
	const gdouble   own = tension_of (what->own);
	const gboolean  drilled = kind == 2 || NUMBER (what, "drilled", 0.0, 0.0, 1.0) > 0.5;
	const gboolean  wood1 = is_fibrous (what->near);
	const gboolean  wood2 = is_fibrous (what->far);
	const gdouble   core = kind == 1 ? 0.7 * d : kind == 2 ? 0.863 * d : d;   /* in the thread */
	const gdouble   mm = d * 1e3;
	const gdouble   hole = NUMBER (what, "hole", 0.0, 0.0, 1.0);
	const gdouble   s = sin (what->axis_angle);
	const gdouble   c = cos (what->axis_angle);
	gdouble         f1;
	gdouble         f2;
	gdouble         moment;
	gdouble         grip;
	gdouble         through;
	gdouble         breaks;
	gdouble         cut;
	gdouble         stiff;

	if (d <= 0.0 || t1 <= 0.0 || t2 <= 0.0 || own <= 0.0)
		return hold;
	f1 = MAX (bearing_of (what->near, d, what->near_angle, drilled, NUMBER (what, "bearing", 0.082, 0.0, 10.0)), 1.0);
	f2 = MAX (bearing_of (what->far, d, what->far_angle, drilled, NUMBER (what, "bearing", 0.082, 0.0, 10.0)), 1.0);
	/* along its axis: out of the wood, with its head through it, or in two */
	breaks = own * 0.25 * G_PI * core * core * (kind >= 2 ? 0.9 : 1.0);
	if (kind >= 2)
		grip = HUGE_VAL;
	else if (wood2)
	{
		const gdouble density = lrg_stuff_ask_or (what->far, "density", 400.0);

		if (kind == 0)
			/* what tests give, Wood Handbook 2010, eq. 8-1; into the end about 0.6 of it */
			grip = 1e6 * NUMBER (what, "withdrawal", 54.12, 0.0, 1e4) * pow (density * 1e-3, 2.5) * d * t2 * (s * s + 0.6 * c * c);
		else
			grip = 1e6 * NUMBER (what, "withdrawal", 0.52, 0.0, 1e4) * pow (mm, -0.5) * pow (t2 * 1e3, -0.1) * pow (density, 0.8) * d * t2 *
			       MIN (mm / 8.0, 1.0) / (1.2 * c * c + s * s) *                   /* 8.38 */
			       _lrg_stuff_get_change (what->far, "shear-strength");
		/* a nail that stays in wet wood holds as well as in dry (Wood Handbook 2010, 8-1);
		 * it is getting dry that loosens it, see @shrinks */
		grip *= 1.0 - lrg_stuff_get_rot (what->far);
	}
	else
		/* a thread cuts it out, a smooth nail only rubs */
		grip = (kind == 1 ? 0.5 : 0.05) * shear_of (what->far) * G_PI * d * t2;
	if (wood1)
	{
		const gdouble density = lrg_stuff_ask_or (what->near, "density", 400.0);
		const gdouble washer = kind >= 2 ? MIN (NUMBER (what, "washer", 3.0 * d0, 0.0, 1.0), 12.0 * t1) : 0.0;

		through = kind >= 2 ? 3.0 * MAX (lrg_stuff_ask_or (what->near, "compressive-strength", 30e6) * lrg_stuff_ask_or (what->near, "grain-ratio", 0.1), 1e6) *
		                      0.25 * G_PI * MAX (washer * washer - d * d, 0.0) :
		          kind == 1 ? 1e6 * 20.0 * head * head * pow (density / 350.0, 0.8) : 1e6 * 70e-6 * density * density * head * head + grip * MIN (t1 / t2, 1.0);
	}
	else
		through = 0.6 * sqrt (3.0) * shear_of (what->near) * G_PI * MAX (head, d) * t1;                      /* EC3: punching */
	hold->pull = MIN (MIN (grip, through), breaks);
	hold->pull_way = hold->pull >= breaks ? "tears" : hold->pull >= through ? "head pulls through" : "pulls out";
	/* across its axis */
	if (wood1 || wood2)
	{
		const gdouble most_rope = kind == 0 ? 0.15 : kind == 1 ? 1.0 : 0.25;                                /* 8.2.2 */

		moment = 1e-3 * NUMBER (what, "bending", 0.3, 0.0, 10.0) * own * 1e-6 * pow (core * 1e3 * (kind == 1 ? 1.1 : 1.0), 2.6);                 /* 8.14, 8.30 */
		if (wood1 && wood2)
			hold->shear = johansen (f1, t1, f2, t2, d, moment, 0.25 * hold->pull, &hold->shear_way);
		else
		{
			/* a plate: thin ones let the bar turn, thick ones clamp it */
			const gdouble f = wood1 ? f1 : f2;
			const gdouble t = wood1 ? t1 : t2;
			const gdouble plate = wood1 ? t2 : t1;
			const gdouble clamped = CLAMP (2.0 * plate / d - 1.0, 0.0, 1.0);
			const gdouble hinge = sqrt (2.0 * moment * f * d);
			const gdouble thin = MIN (0.4 * f * t * d, 1.15 * hinge);
			const gdouble thick = MIN (MIN (f * t * d * (sqrt (2.0 + 4.0 * moment / (f * d * t * t)) - 1.0), 2.3 * moment > 0.0 ? 2.3 * sqrt (moment * f * d) : 0.0), f * t * d);

			hold->shear = thin + clamped * (thick - thin);                                                  /* 8.9, 8.10 */
			hold->shear_way = hold->shear < 0.99 * 1.15 * hinge ? "tears through" : "bends and draws";
			hold->shear += MIN (0.25 * hold->pull, most_rope * hold->shear);
			hold->shear = MIN (hold->shear, (wood1 ? f2 : f1) * plate * d);
		}
		if (wood1 && wood2)
		{
			const gdouble bare = johansen (f1, t1, f2, t2, d, moment, 0.0, &hold->shear_way);

			hold->shear = bare + MIN (hold->shear - bare, most_rope * bare);
		}
		cut = own / sqrt (3.0) * 0.25 * G_PI * core * core;
		stiff = 1e3 * pow (lrg_stuff_ask_or (wood2 ? what->far : what->near, "density", 400.0), 1.5) *
		        (drilled || kind > 0 ? mm / 23.0 : pow (mm, 0.8) / 30.0) * (wood1 && wood2 ? 1.0 : 2.0);     /* table 7.1 */
		hold->shear_slip = MIN (0.015, 5.0 * d);
		{
			gdouble left = 1.0;
			gdouble splits = HUGE_VAL;

			if (wood1)
			{
				left = wood_round (what, what->near, t1, what->near_angle, d, kind == 2, drilled);
				splits = splits_at (what, what->near, t1, what->near_angle);
			}
			if (wood2)
			{
				left = MIN (left, wood_round (what, what->far, t2, what->far_angle, d, kind == 2, drilled));
				splits = MIN (splits, splits_at (what, what->far, t2, what->far_angle));
			}
			if (left < 1.0 || splits < hold->shear)
			{
				/* wood that splits does so at once, and holds a nail that is pulled no better */
				hold->shear = MIN (hold->shear * left, splits);
				if (left < 0.6 || splits <= hold->shear)
				{
					hold->shear_way = "splits along the grain";
					hold->shear_slip = MIN (hold->shear_slip, 0.0005);
				}
				if (kind < 2 && left < 0.6)
					hold->pull *= left / 0.6;
			}
		}
	}
	else
	{
		hold->shear = MIN (f1 * t1, f2 * t2) * d;
		hold->shear_way = "tears through";
		cut = 0.6 * own * 0.25 * G_PI * core * core;                                                        /* EC3 table 3.4 */
		stiff = 0.4 * d / (1.0 / (lrg_stuff_ask_or (what->near, "stiffness", 2e11)) + 1.0 / lrg_stuff_ask_or (what->far, "stiffness", 2e11));
		hold->shear_slip = yields (what->own) ? 0.15 * d : 0.0;
		/* Eurocode 3, table 3.4: holes larger than usual (by 1 mm up to M14, 2 up to
		 * M24, then 3) bear a fifth less */
		if (hole > d0 + (d0 <= 0.0141 ? 0.0011 : d0 <= 0.0241 ? 0.0021 : 0.0031))
			hold->shear *= 0.8;
	}
	if (hole > d0)
		hold->play = hole - d;
	if (cut < hold->shear)
	{
		hold->shear = cut;
		hold->shear_way = "is cut through";
		hold->shear_slip = MIN (hold->shear_slip, yields (what->own) ? 0.15 * d : 0.0);
	}
	hold->shear_stiffness = stiff;
	hold->pull_stiffness = kind >= 2 ? 0.25 * G_PI * d * d * lrg_stuff_ask_or (what->own, "stiffness", 2e11) / length :
	                       kind == 1 ? 25.0 * mm * t2 * 1e6 : 1e3 * 780.0 * pow (mm, 0.2) * pow (t2 * 1e3, 0.4);
	hold->pull_slip = hold->pull >= breaks ? (yields (what->own) ? 0.05 * length : 0.0) : kind >= 2 ? 0.5 * d : 0.05 * t2;
	hold->reach = 0.5 * d;
	/* smooth nails add pull and shear (EC5 8.27), all others go by a circle */
	hold->power = kind == 0 ? 1.0 : 2.0;
	hold->decade = wood1 || wood2 ? 0.063 : 0.0;
	/* Guesses: turned back and forth hard, nails and bolts work loose within some
	 * hundred times, screws hardly, rivets not. */
	/* nails lose up to three quarters of what they are pulled out with when the wood
	 * has been wet and dry again (Wood Handbook 2010, page 8-3) */
	hold->shrinks = kind == 0 && wood2 ? NUMBER (what, "shrinks", 0.75, 0.0, 1.0) : 0.0;
	hold->loosens = NUMBER (what, "loosens", kind == 0 ? 0.01 : kind == 1 ? 0.001 : kind == 2 ? 0.004 : 0.0, 0.0, 1.0);
	return hold;
}

static LrgFasteningHold *
hold_weld (const LrgFasteningCase *what,
           gpointer                user_data)
{
	LrgFasteningHold *hold = lrg_fastening_hold_new ();
	const gdouble     throat = NUMBER (what, "throat", 0.004, 1e-5, 1.0) - loss_of (what->own);
	const gdouble     t = MIN (what->near_thickness - loss_of (what->near), what->far_thickness - loss_of (what->far));
	const gdouble     fu = MIN (tension_of (what->near), tension_of (what->far));
	const gdouble     s = sin (what->line_angle);
	/* EC3-1-8 table 4.1 by strength */
	const gdouble     beta = fu < 395e6 ? 0.8 : fu < 470e6 ? 0.85 : fu < 520e6 ? 0.9 : 1.0;
	gdouble           plate;

	if (throat <= 0.0 || t <= 0.0 || fu <= 0.0)
		return hold;
	/* sigma2 + 3 (tau2 + tau2) <= (fu / beta)2 (4.5.3.2): along the weld all of it is
	 * shear along, across it half pulls and half shears the throat */
	hold->shear = fu / beta * throat * what->length / sqrt (3.0 * (1.0 - s * s) + 2.0 * s * s);
	hold->pull = fu / beta * throat * what->length / sqrt (2.0);
	plate = t * what->length * fu;
	hold->shear_way = hold->pull_way = "weld tears";
	if (plate / sqrt (3.0 * (1.0 - s * s) + s * s) < hold->shear)
	{
		hold->shear = plate / sqrt (3.0 * (1.0 - s * s) + s * s);
		hold->shear_way = "tears beside the weld";
	}
	if (plate < hold->pull)
	{
		hold->pull = plate;
		hold->pull_way = "tears beside the weld";
	}
	hold->shear_stiffness = hold->pull_stiffness = 0.38 * lrg_stuff_ask_or (what->near, "stiffness", 2e11) * what->length;
	/* Lesik and Kennedy (1990): 0.17 of the leg along, 0.056 across */
	if (yields (what->near) && yields (what->far))
	{
		hold->shear_slip = sqrt (2.0) * throat * (0.17 * (1.0 - s * s) + 0.056 * s * s);
		hold->pull_slip = sqrt (2.0) * throat * 0.056;
	}
	return hold;
}

/* Something that sticks between two faces: glue, mortar (1), ice (2). */
static LrgFasteningHold *
hold_bond (const LrgFasteningCase *what,
           gpointer                user_data)
{
	const guint       kind = GPOINTER_TO_UINT (user_data);
	LrgFasteningHold *hold = lrg_fastening_hold_new ();
	const gdouble     layer = NUMBER (what, "layer", kind == 1 ? 0.01 : kind == 2 ? 0.002 : 0.0002, 1e-6, 1.0);
	const gdouble     share = NUMBER (what, "covers", 1.0, 0.0, 1.0);
	const gdouble     e = make_within (lrg_stuff_ask_or (what->own, "stiffness", 3e9), 1e3, 1e13);
	const gdouble     shear_e = e / (2.0 * (1.0 + lrg_stuff_ask_or (what->own, "poisson-ratio", 0.35)));
	gdouble           shear = shear_of (what->own);
	gdouble           pull = tension_of (what->own);
	const LrgStuff   *sides[2];
	guint             i;

	sides[0] = what->near;
	sides[1] = what->far;
	hold->shear_way = hold->pull_way = kind == 1 ? "mortar cracks" : kind == 2 ? "ice breaks" : "glue tears";
	if (kind == 0)
	{
		/* the ends of a long joint bear most of it (Volkersen 1938); glue that
		 * yields evens that out */
		const gdouble overlap = NUMBER (what, "overlap", 0.0, 0.0, 100.0);
		const gdouble soft = 1.0 / MAX (what->near_thickness * lrg_stuff_ask_or (what->near, "stiffness", 1e10), 1.0) +
		                     1.0 / MAX (what->far_thickness * lrg_stuff_ask_or (what->far, "stiffness", 1e10), 1.0);
		const gdouble half = 0.5 * overlap * sqrt (shear_e / layer * soft);

		if (half > 1e-3)
		{
			gdouble even = tanh (half) / half;
			gdouble give = yields (what->own) ? lrg_stuff_ask_or (what->own, "strain-at-break", 0.0) * e / MAX (pull, 1.0) : 1.0;

			/* the energy to break goes with the strain it stands */
			even = MIN (even * sqrt (MAX (give, 1.0)), 1.0);
			shear *= even;
		}
	}
	else if (kind == 1)
	{
		/* Eurocode 6, 3.6.2: 0.2 MPa is what bricks hold to mortar with, which is less than
		 * it holds together itself; what lies on it helps it by rubbing */
		const gdouble bond = NUMBER (what, "bond", 0.2e6, 0.0, 1e9);

		shear = MIN (shear, bond);
		pull = MIN (pull, bond);
		shear += NUMBER (what, "friction", 0.4, 0.0, 2.0) * what->pressure;
	}
	for (i = 0; i < 2; i++)
	{
		const gdouble angle = i == 0 ? what->near_angle : what->far_angle;
		gdouble       temperature;
		LrgGrain      grain;
		gdouble       holds;

		lrg_grain_read (&grain, sides[i]);
		if (kind == 2)
		{
			/* Meuler et al. (2010): 340 kPa (1 + cos of the receding angle) at -10
			 * degrees Celsius; it is nothing where ice melts, and taken as a line
			 * between, which is a guess */
			const gdouble recedes = lrg_stuff_ask_or (sides[i], "water-angle", 40.0) - 0.5 * lrg_stuff_ask_or (sides[i], "water-angle-spread", 20.0);

			lrg_stuff_get_state (what->own, &temperature, NULL, NULL);
			holds = 340e3 * (1.0 + cos (CLAMP (recedes, 0.0, 180.0) * G_PI / 180.0)) * CLAMP ((273.15 - temperature) / 10.0, 0.0, 1.0);
			if (holds < shear)
			{
				shear = holds;
				hold->shear_way = "comes off the surface";
			}
			if (holds < pull)
			{
				pull = holds;
				hold->pull_way = "comes off the surface";
			}
			continue;
		}
		/* the face of what is glued may go first: wood slides along its grain, and
		 * rolls when it is sheared across it, at a fifth or so of that (Wood
		 * Handbook 2010, chapter 5) */
		holds = grain.shear;
		if (is_fibrous (sides[i]))
			holds *= 1.0 - 0.8 * sin (angle) * sin (angle);
		if (holds < shear)
		{
			shear = holds;
			hold->shear_way = "the face tears";
		}
		holds = is_fibrous (sides[i]) ? grain.tension_across : grain.tension;
		if (holds < pull)
		{
			pull = holds;
			hold->pull_way = "the face tears";
		}
	}
	hold->shear = shear * share * what->area;
	hold->pull = pull * share * what->area;
	hold->shear_stiffness = shear_e * what->area / layer;
	hold->pull_stiffness = e * what->area / layer;
	if (yields (what->own))
		hold->shear_slip = hold->pull_slip = layer * lrg_stuff_ask_or (what->own, "strain-at-break", 0.0);
	hold->decade = NUMBER (what, "decade", kind == 0 ? 0.06 : kind == 1 ? 0.04 : 0.1, 0.0, 0.5);
	return hold;
}

static LrgFasteningHold *
hold_seam (const LrgFasteningCase *what,
           gpointer                user_data)
{
	LrgFasteningHold *hold = lrg_fastening_hold_new ();
	const gdouble     stitches = NUMBER (what, "stitches", 400.0, 1.0, 1e5);        /* a metre */
	const gdouble     d = MAX (NUMBER (what, "diameter", 0.0003, 1e-6, 0.1) - 2.0 * loss_of (what->own), 0.0);
	const gdouble     needle = NUMBER (what, "needle", 3.0 * d, 0.0, 0.1);
	const gdouble     rows = NUMBER (what, "rows", 1.0, 1.0, 20.0);
	const gdouble     thread = tension_of (what->own) * 0.25 * G_PI * d * d;
	/* Lockstitch: stitches times thread times 1.5 (Coats, estimating seam strength), for its loops hold
	 * less than twice the thread */
	const gdouble     seam = 1.5 * stitches * rows * thread * what->length;
	gdouble           cloth = HUGE_VAL;
	guint             i;

	for (i = 0; i < 2; i++)
	{
		const LrgStuff *side = i == 0 ? what->near : what->far;
		const gdouble   t = MAX ((i == 0 ? what->near_thickness : what->far_thickness) - loss_of (side), 0.0);

		/* what the needle has cut is gone */
		cloth = MIN (cloth, tension_of (side) * t * what->length * MAX (1.0 - stitches * needle, 0.1));
	}
	hold->pull = hold->shear = MIN (seam, cloth);
	hold->pull_way = hold->shear_way = seam <= cloth ? "thread tears" : "cloth tears at the seam";
	hold->pull_slip = hold->shear_slip = 0.5 / stitches;
	hold->pull_stiffness = hold->shear_stiffness = hold->pull * stitches;
	hold->decade = 0.05;
	return hold;
}

static LrgFasteningHold *
hold_knot (const LrgFasteningCase *what,
           gpointer                user_data)
{
	LrgFasteningHold *hold = lrg_fastening_hold_new ();
	const gdouble     d = MAX (NUMBER (what, "diameter", 0.01, 1e-6, 1.0) - 2.0 * loss_of (what->near), 0.0);
	const gdouble     fill = NUMBER (what, "fill", 0.6, 0.01, 1.0);
	const gdouble     rope = MIN (tension_of (what->near), tension_of (what->far)) * fill * 0.25 * G_PI * d * d;

	/* a bend round itself costs some of its strength: 0.6 to 0.8 of it is left in
	 * climbers' tests, by the knot */
	hold->pull = hold->shear = rope * NUMBER (what, "efficiency", 0.65, 0.0, 1.0);
	hold->pull_way = hold->shear_way = "tears at the knot";
	hold->pull_slip = hold->shear_slip = 2.0 * d;
	hold->pull_stiffness = hold->shear_stiffness = hold->pull / d;
	hold->reach = 0.5 * d;
	hold->decade = 0.05;
	hold->loosens = NUMBER (what, "loosens", 0.002, 0.0, 1.0);
	return hold;
}

void
_lrg_fastening_register_built_in (void)
{
	static gboolean done = FALSE;

	if (done)
		return;
	done = TRUE;
	lrg_fastening_register_law ("nail", hold_bar, GUINT_TO_POINTER (0), NULL);
	lrg_fastening_register_law ("screw", hold_bar, GUINT_TO_POINTER (1), NULL);
	lrg_fastening_register_law ("bolt", hold_bar, GUINT_TO_POINTER (2), NULL);
	lrg_fastening_register_law ("rivet", hold_bar, GUINT_TO_POINTER (3), NULL);
	lrg_fastening_register_law ("weld", hold_weld, NULL, NULL);
	lrg_fastening_register_law ("glue", hold_bond, GUINT_TO_POINTER (0), NULL);
	lrg_fastening_register_law ("mortar", hold_bond, GUINT_TO_POINTER (1), NULL);
	lrg_fastening_register_law ("ice", hold_bond, GUINT_TO_POINTER (2), NULL);
	lrg_fastening_register_law ("seam", hold_seam, NULL, NULL);
	lrg_fastening_register_law ("knot", hold_knot, NULL, NULL);
}

LrgStuff *
_lrg_fastening_find_usual (const gchar *law)
{
	/* What the thing itself is made of, not what it joins. */
	static const gchar *const usual[][2] = {
		{ "nail", "nail-wire" }, { "screw", "screw-steel" }, { "bolt", "bolt-steel" }, { "rivet", "rivet-steel" }, { "weld", "weld-metal" },
		{ "glue", "wood-glue" }, { "mortar", "mortar" }, { "ice", "ice" }, { "seam", "polyester-yarn" }
	};
	LrgStuff *stuff = NULL;
	guint     i;

	for (i = 0; i < G_N_ELEMENTS (usual) && stuff == NULL; i++)
		if (g_str_equal (law, usual[i][0]))
			stuff = lrg_stuff_find (usual[i][1]);
	if (stuff == NULL)
		return lrg_stuff_new ();
	if (g_str_equal (law, "ice"))
		lrg_stuff_set_state (stuff, 263.15, 0.0, 0.0);
	return stuff;
}
