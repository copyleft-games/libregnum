/* lrg-glance.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two faces of one thing.  What presses harder than the other bears sinks into it: then
 * the law follows it through its groove, step by step.  The face pushes on its underside
 * with what it bears, and with its weight that has to be thrown aside; that turns the way
 * into the face round, or does not before all of it is under.  And as long as it goes on
 * it runs up on what still lies in front of it, which is why it leaves wood steeper than
 * it came.  What cannot sink in is flattened, springs off by the law of LrgTouch, and
 * breaks up when its speed into the face is more than its body can take.
 *
 * It all goes over into what the solver of rigid bodies does when it is slow: friction
 * of the pair and the bounce of LrgTouch.
 */

#include "config.h"

#include <string.h>

#include "lrg-ballistics-private.h"
#include "lrg-failure-ways-private.h"
#include "lrg-flight-private.h"
#include "lrg-glance-private.h"
#include "lrg-substance-library.h"

G_DEFINE_BOXED_TYPE (LrgGlanceCase, lrg_glance_case, _lrg_glance_case_copy, g_free)
G_DEFINE_BOXED_TYPE (LrgGlance, lrg_glance, _lrg_glance_copy, g_free)

LrgGlanceCase *
_lrg_glance_case_copy (LrgGlanceCase *self)
{
	return g_memdup2 (self, sizeof *self);
}

LrgGlance *
_lrg_glance_copy (LrgGlance *self)
{
	return g_memdup2 (self, sizeof *self);
}

GType
lrg_glance_way_get_type (void)
{
	static gsize id = 0;

	if (g_once_init_enter (&id))
	{
		static const GEnumValue values[] = {
			{ LRG_GLANCE_WAY_NONE, "LRG_GLANCE_WAY_NONE", "none" },
			{ LRG_GLANCE_WAY_SPRING, "LRG_GLANCE_WAY_SPRING", "spring" },
			{ LRG_GLANCE_WAY_PLOUGH, "LRG_GLANCE_WAY_PLOUGH", "plough" },
			{ LRG_GLANCE_WAY_SKIM, "LRG_GLANCE_WAY_SKIM", "skim" },
			{ LRG_GLANCE_WAY_BREAK, "LRG_GLANCE_WAY_BREAK", "break" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&id, g_enum_register_static (g_intern_static_string ("LrgGlanceWay"), values));
	}
	return id;
}

/* ==========================================================================
 * The two
 * ========================================================================== */

#define WATER (998.0)

gdouble
_lrg_glance_ask_water (gpointer     substance,
                       const gchar *property,
                       gdouble      temperature,
                       gdouble      wetness,
                       gdouble      rate)
{
	return strcmp (property, "density") == 0 ? WATER : NAN;
}

void
_lrg_glance_side_init (LrgTouchSide *self,
                       LrgSubstance *substance,
                       gdouble       temperature)
{
	guint i;
	struct { const gchar *name; gdouble *to; } wanted[] = {
		{ "friction", &self->friction }, { "friction-at-rest", &self->friction_at_rest }, { "stiffness", &self->stiffness },
		{ "poisson-ratio", &self->poisson }, { "hardness", &self->hardness }, { "density", &self->density }, { "damping", &self->damping },
		{ "bounce", &self->bounce }, { "strength-by-decade", &self->quick }, { "grain-stiffness", &self->grain }
	};

	/* as lrg_touch_side_init() has it, for a dry face of one material */
	memset (self, 0, sizeof *self);
	for (i = 0; i < G_N_ELEMENTS (wanted); i++)
	{
		*wanted[i].to = substance != NULL ? lrg_substance_ask (substance, wanted[i].name, temperature, 0.0, 0.0) : NAN;
		if (!isfinite (*wanted[i].to))
			*wanted[i].to = NAN;
	}
	self->quick = self->quick > 0.0 ? 1.0 + 6.0 * self->quick : 1.0;
	self->grain = self->grain > 0.0 && self->grain < 1.0 ? self->grain : 1.0;
	if (isnan (self->poisson))
		self->poisson = 0.3;
	if (isnan (self->friction_at_rest))
		self->friction_at_rest = self->friction;
}

void
_lrg_glance_side_init_bullet (LrgTouchSide  *self,
                              const LrgLoad *load)
{
	static const gchar *const jacket = "copper";
	LrgSubstance             *copper = lrg_substance_library_get (lrg_substance_library_get_default (), jacket, NULL);

	/* a jacket of copper, and beneath it what flows at the strength of the whole */
	_lrg_glance_side_init (self, copper, 293.15);
	if (load->strength > 0.0)
		self->hardness = 3.0 * load->strength;
	if (load->mass > 0.0 && load->length > 0.0)
		self->density = load->mass / (0.25 * G_PI * load->diameter * load->diameter * load->length);
}

gboolean
_lrg_glance_case_init_with (LrgGlanceCase *self,
                            const LrgLoad *load,
                            LrgSubstance  *comes,
                            LrgSubstance  *struck,
                            gdouble        thickness)
{
	LrgSubstanceLibrary *library = lrg_substance_library_get_default ();

	memset (self, 0, sizeof *self);
	self->load = *load;
	if (!(self->load.length > 0.0))
		self->load.length = load->mass / (1e4 * 0.25 * G_PI * MAX (load->diameter * load->diameter, 1e-12));
	self->friction = NAN;
	self->temperature = 293.15;
	self->thickness = failure_sane (thickness, 0.0, 1e5);
	if (comes != NULL)
		_lrg_glance_side_init (&self->comes, comes, self->temperature);
	else
		_lrg_glance_side_init_bullet (&self->comes, &self->load);
	if (struck == NULL)
		return FALSE;
	_lrg_glance_side_init (&self->struck, struck, self->temperature);
	self->ask = (LrgSubstanceAskFunc) lrg_substance_ask;
	self->substance = struck;
	{
		LrgSubstance               *one = comes != NULL ? comes : lrg_substance_library_get (library, "copper", NULL);
		g_autoptr(LrgSubstancePair) pair = one != NULL ? lrg_substance_library_get_pair (library, one, struck) : NULL;

		if (pair != NULL)
			self->friction = lrg_substance_pair_get_friction (pair, 0.0, NAN);
	}
	return TRUE;
}

gboolean
lrg_glance_case_init (LrgGlanceCase *self,
                      const LrgLoad *load,
                      const gchar   *comes,
                      const gchar   *struck,
                      gdouble        thickness)
{
	LrgSubstanceLibrary *library = lrg_substance_library_get_default ();
	LrgSubstance        *one = comes != NULL ? lrg_substance_library_get (library, comes, NULL) : NULL;

	g_return_val_if_fail (self != NULL && load != NULL && struck != NULL, FALSE);
	if (strcmp (struck, "water") == 0)
	{
		(void) _lrg_glance_case_init_with (self, load, one, NULL, thickness);
		self->liquid = TRUE;
		self->ask = _lrg_glance_ask_water;
		self->struck.friction = self->struck.friction_at_rest = 0.0;
		self->struck.stiffness = self->struck.hardness = self->struck.bounce = self->struck.damping = NAN;
		self->struck.density = WATER;
		self->struck.quick = self->struck.grain = 1.0;
		return comes == NULL || one != NULL;
	}
	return _lrg_glance_case_init_with (self, load, one, lrg_substance_library_get (library, struck, NULL), thickness) && (comes == NULL || one != NULL);
}

static gdouble
resistance (const LrgGlanceCase *self,
            gboolean            *crushes)
{
	LrgFailureLayer layer;
	LrgFailureCase  about;
	gdouble         said;

	*crushes = TRUE;
	if (self->liquid || self->ask == NULL)
		return 0.0;
	said = self->ask (self->substance, "plough-resistance", self->temperature, self->wetness, 0.0);
	if (said >= 0.0 && isfinite (said))
		return said;
	memset (&layer, 0, sizeof layer);
	memset (&about, 0, sizeof about);
	layer.ask = self->ask;
	layer.substance = self->substance;
	layer.thickness = self->thickness;
	layer.temperature = self->temperature;
	layer.wetness = self->wetness;
	about.layer = &layer;
	about.load = self->load;
	about.load.diameter = MAX (about.load.diameter, 1e-6);
	about.width = about.height = 1.0;
	return failure_sane (_lrg_failure_get_bearing (&about, _lrg_ballistics_k (self->rules, BALLISTICS_STONE), _lrg_ballistics_k (self->rules, BALLISTICS_STONE_POWER), crushes), 0.0, 1e13);
}

gdouble
lrg_glance_case_get_resistance (const LrgGlanceCase *self)
{
	gboolean crushes;

	g_return_val_if_fail (self != NULL, 0.0);
	return resistance (self, &crushes);
}

/* ==========================================================================
 * The law
 * ========================================================================== */

/* m2 of a circle of @d across that is @y deep under */
static gdouble
segment (gdouble d,
         gdouble y)
{
	const gdouble r = 0.5 * d;

	y = CLAMP (y, 0.0, d);
	return r * r * lrg_det_acos (1.0 - y / r) - (r - y) * sqrt (MAX (2.0 * r * y - y * y, 0.0));
}

typedef struct
{
	gdouble u;          /* m/s along the face */
	gdouble w;          /* m/s into it */
	gdouble y;          /* m deep */
	gdouble deepest;
	gdouble x;          /* m along it */
	gdouble up;         /* N s */
} Groove;

/* Follows it through its groove; FALSE when it does not come out. */
static gboolean
plough (const LrgGlanceCase *about,
        gdouble              bears,
        gdouble              density,
        gdouble              rubs,
        gdouble              springs,
        Groove              *groove)
{
	const LrgLoad *load = &about->load;
	const gdouble  d = load->diameter;
	const gdouble  flat = MAX (load->length - _lrg_ballistics_k (about->rules, BALLISTICS_NOSE_FREE) * d, 0.0);
	const gdouble  planing = _lrg_ballistics_k (about->rules, BALLISTICS_PLANING);
	const gdouble  speed = hypot (groove->u, groove->w);
	const gdouble  came = groove->w;
	/* It comes nose first: of its body only lies on the face what is under it by then. */
	const gdouble  slope = MAX (came / speed, 1e-6);
	/* some 40 steps down, by how deep it gets if it only presses, as a ball or as a bar */
	const gdouble  presses = MAX (bears + planing * 0.5 * density * speed * speed, 1.0);
	const gdouble  ball = came * sqrt (load->mass / (G_PI * presses * d));
	const gdouble  bar = flat > 0.0 ? lrg_det_cbrt (pow (3.0 * load->mass * came * came / (8.0 * presses * flat * sqrt (d)), 2.0)) : INFINITY;
	const gdouble  t = MIN (0.05 * d / speed, MAX (MIN (ball, bar), 1e-4 * d) / (40.0 * MAX (came, 1e-9)));
	guint          i;

	for (i = 0; i < 40000u; i++)
	{
		const gdouble y = CLAMP (groove->y, 0.0, d);
		const gdouble half = MIN (y, 0.5 * d);
		const gdouble chord = 2.0 * sqrt (MAX (d * half - half * half, 0.0));
		const gdouble ram = 0.5 * density * (groove->u * groove->u + groove->w * groove->w);
		const gdouble lies = MIN (flat, y / slope);
		gdouble       under = G_PI / 8.0 * chord * chord + chord * lies;
		gdouble       up;
		gdouble       back;

		/* on its way up it is only pushed where fresh material comes under it */
		if (groove->w < 0.0)
			under *= MIN (groove->y * groove->u / (-groove->w * (lies + 0.5 * d)), 1.0);
		up = groove->y > 0.0 ? (bears + planing * ram) * under : 0.0;
		back = groove->y > 0.0 ? (bears + ram) * segment (d, y) + rubs * bears * under : 0.0;
		{
			const gdouble was = groove->w;

			groove->w += (about->gravity - up / load->mass) * t;
			/* what only pressed a shallow dent springs back from its bottom */
			if (was > 0.0 && groove->w <= 0.0)
				groove->w -= springs * came * MAX (1.0 - 2.0 * groove->y / d, 0.0);
		}
		groove->u -= back / load->mass * t;
		groove->y += groove->w * t;
		groove->x += MAX (groove->u, 0.0) * t;
		groove->up += up * t;
		groove->deepest = MAX (groove->deepest, groove->y);
		/* all of it is under, or it stands */
		if (groove->y >= d || !(groove->u > 0.05 * speed * lrg_det_sin (MIN (about->load.angle, 0.5 * G_PI))) || !(groove->u > 0.0))
			return FALSE;
		if (groove->y <= 0.0 && groove->w < 0.0)
			return TRUE;
		/* what sank slowly into something soft may lie there */
		if (groove->w < 0.0 && hypot (groove->u, groove->w) < 0.02 * speed)
			return FALSE;
	}
	return FALSE;
}

/* m/s into a hard face from which on it begins to break up; endless when it never does */
static gdouble
breaking_speed (const LrgGlanceCase *about)
{
	const LrgLoad *load = &about->load;
	const gdouble  density = load->mass / MAX (0.25 * G_PI * load->diameter * load->diameter * load->length, 1e-18);

	if (!(load->strength > 0.0))
		return INFINITY;
	return sqrt (2.0 * _lrg_ballistics_k (about->rules, BALLISTICS_BREAKS_AT) * load->strength / density);
}

static gboolean
is_hard (const LrgGlanceCase *about,
         gdouble              bears,
         gdouble              into)
{
	const LrgLoad *load = &about->load;
	const gdouble  density = load->mass / MAX (0.25 * G_PI * load->diameter * load->diameter * load->length, 1e-18);

	/* what does not flow: by its hardness, against that of the face */
	if (!(load->strength > 0.0))
		return !(about->comes.hardness > (isfinite (about->struck.hardness) ? about->struck.hardness : bears));
	return bears > _lrg_ballistics_k (about->rules, BALLISTICS_BEARS) * load->strength + 0.5 * density * into * into;
}

static gboolean
law_groove (const LrgGlanceCase *about,
            LrgGlance           *glance)
{
	const LrgLoad *load = &about->load;
	const gdouble  d = load->diameter;
	const gdouble  along = load->speed * lrg_det_sin (load->angle);
	const gdouble  into = load->speed * lrg_det_cos (load->angle);
	const gdouble  flat = MAX (load->length - _lrg_ballistics_k (about->rules, BALLISTICS_NOSE_FREE) * d, 0.0);
	gboolean       crushes;
	const gdouble  bears = resistance (about, &crushes);
	gdouble        friction = about->friction;
	gdouble        yields = INFINITY;
	LrgTouch       touch;

	glance->arm = _lrg_ballistics_k (about->rules, BALLISTICS_CONTACT_ARM) * flat;
	glance->width = d;
	if (about->limit > 0.0 && into > about->limit)
		return TRUE;
	if (!about->liquid)
	{
		LrgTouchSide struck = about->struck;

		/* where nobody said how hard it is: as hard as it is against this one */
		if (isnan (struck.hardness) && bears > 0.0)
			struck.hardness = bears;
		lrg_touch_init (&touch, &about->comes, &struck);
		if (!(friction >= 0.0) || !isfinite (friction))
			friction = touch.friction >= 0.0 && isfinite (touch.friction) ? touch.friction : 0.4;
		yields = lrg_touch_get_yield_speed (&touch, load->mass, 0.5 * d);
		if ((!crushes && is_hard (about, bears, into)) || into <= yields)
		{
			const gdouble breaks = breaking_speed (about);
			const gdouble over = into / breaks;
			const gdouble rubs = into <= yields ? friction : MIN (friction, _lrg_ballistics_k (about->rules, BALLISTICS_RUBS));
			/* what is as wide as it is long rolls after two sevenths of its way are lost */
			const gdouble most = load->length > 1.5 * d ? along : 2.0 / 7.0 * along;
			gdouble       back = into * lrg_touch_get_restitution (&touch, into, load->mass, 0.5 * d);
			gdouble       kept;

			if (about->thickness > 0.0)
				back *= lrg_touch_get_plate_loss (&touch, lrg_touch_side_get_mobility (&about->struck, about->thickness), into, load->mass, 0.5 * d);
			kept = along - MIN (rubs * (into + back), most);
			glance->way = LRG_GLANCE_WAY_SPRING;
			glance->speed = hypot (kept, back);
			glance->rise = lrg_det_atan2 (back, MAX (kept, 1e-12));
			glance->across = load->mass * (into + back);
			{
				const gdouble time = lrg_touch_get_time (&touch, into, load->mass, 0.5 * d);

				glance->length = MIN (0.5 * d + (isfinite (time) ? time : 0.0) * along, 50.0 * d);
			}
			glance->energy_self = 0.5 * load->mass * (into * into - back * back);
			if (isfinite (breaks) && into > yields)
			{
				/* flattened on that side; seen from its front it is wider (a guess) */
				const gdouble wider = 1.0 + 0.1 * MIN (over * over, 2.0);

				glance->diameter_out = d * wider;
				glance->length_out = load->length / (wider * wider);
				if (over > 1.0)
				{
					const gdouble all = _lrg_ballistics_k (about->rules, BALLISTICS_BREAKS_ALL);
					const gdouble share = all > 1.0 ? MIN ((over - 1.0) / (all - 1.0), 1.0) : 1.0;

					glance->way = LRG_GLANCE_WAY_BREAK;
					glance->mass_broken = share * load->mass;
					glance->mass_out = load->mass - glance->mass_broken;
					glance->length_out *= glance->mass_out / load->mass;
				}
			}
			return TRUE;
		}
	}
	/* it digs, but breaks up on it as well: what is left stays in its crater */
	if (!crushes && into > breaking_speed (about))
		return TRUE;
	{
		Groove        groove = { along, into, 0.0, 0.0, 0.0, 0.0 };
		const gdouble density = failure_sane (about->struck.density, 0.0, 1e6);

		const gdouble springs = about->liquid ? 0.0 : lrg_touch_get_restitution (&touch, into, load->mass, 0.5 * d);

		if (!plough (about, bears, density, _lrg_ballistics_k (about->rules, BALLISTICS_RUBS), springs, &groove))
		{
			glance->depth = groove.deepest;
			glance->length = groove.x;
			return TRUE;
		}
		glance->way = about->liquid ? LRG_GLANCE_WAY_SKIM : LRG_GLANCE_WAY_PLOUGH;
		glance->speed = hypot (groove.u, groove.w);
		glance->rise = lrg_det_atan2 (-groove.w, groove.u);
		glance->depth = groove.deepest;
		glance->length = groove.x;
		glance->width = 2.0 * sqrt (MAX (d * MIN (groove.deepest, 0.5 * d) - pow (MIN (groove.deepest, 0.5 * d), 2.0), 0.0));
		glance->across = groove.up;
	}
	return TRUE;
}

/* Whatever a law says, nothing comes from nowhere. */
static void
settle (const LrgGlanceCase *about,
        LrgGlance           *glance)
{
	const LrgLoad *load = &about->load;
	const gdouble  whole = 0.5 * load->mass * load->speed * load->speed;
	gdouble        left;

	glance->rise = failure_sane (glance->rise, 0.0, 0.5 * G_PI);
	glance->speed = failure_sane (glance->speed, 0.0, load->speed);
	glance->mass_broken = failure_sane (glance->mass_broken, 0.0, load->mass);
	glance->mass_out = failure_sane (glance->mass_out, 0.0, load->mass - glance->mass_broken);
	glance->depth = failure_sane (glance->depth, 0.0, 1e4);
	glance->length = failure_sane (glance->length, 0.0, 1e4);
	glance->width = failure_sane (glance->width, 0.0, 1e4);
	glance->diameter_out = failure_sane (glance->diameter_out, 1e-6, 1e4);
	glance->length_out = failure_sane (glance->length_out, 1e-6, 1e4);
	glance->arm = isfinite (glance->arm) ? CLAMP (glance->arm, -0.5 * load->length, 0.5 * load->length) : 0.0;
	if (glance->way == LRG_GLANCE_WAY_NONE)
		glance->speed = glance->mass_out = glance->mass_broken = 0.0;
	/* what is pushed is pushed by what its way changes */
	glance->across = load->mass * (load->speed * lrg_det_cos (load->angle) + glance->speed * lrg_det_sin (glance->rise));
	glance->along = load->mass * (load->speed * lrg_det_sin (load->angle) - glance->speed * lrg_det_cos (glance->rise));
	glance->energy_in = whole;
	glance->energy_out = 0.5 * glance->mass_out * glance->speed * glance->speed;
	glance->energy_broken = 0.5 * glance->mass_broken * glance->speed * glance->speed;
	left = MAX (whole - glance->energy_out - glance->energy_broken, 0.0);
	if (glance->mass_broken > 0.0)
	{
		/* they fly apart as well, at the cost of what bent it */
		const gdouble apart = _lrg_ballistics_k (about->rules, BALLISTICS_FRAGMENT_SPEED) * load->speed * lrg_det_cos (load->angle);
		const gdouble more = MIN (0.5 * glance->mass_broken * apart * apart, 0.5 * left);

		glance->energy_broken += more;
		left -= more;
		glance->energy_self -= more;
	}
	glance->energy_self = failure_sane (glance->energy_self, 0.0, left);
	glance->energy_face = left - glance->energy_self;
}

static BallisticsLaws laws;

gboolean
lrg_glance_case_strike (const LrgGlanceCase *self,
                        LrgGlance           *glance)
{
	g_autoptr(GPtrArray) list = NULL;
	LrgGlanceCase        about;
	LrgGlance            now;
	guint                i;

	g_return_val_if_fail (self != NULL && glance != NULL, FALSE);
	about = *self;
	about.load.mass = failure_sane (self->load.mass, 1e-12, 1e9);
	about.load.diameter = failure_sane (self->load.diameter, 1e-6, 1e4);
	about.load.length = failure_sane (self->load.length, 0.0, 1e4);
	if (!(about.load.length > 0.0))
		about.load.length = about.load.mass / (1e4 * 0.25 * G_PI * about.load.diameter * about.load.diameter);
	about.load.speed = failure_sane (self->load.speed, 0.0, 1e5);
	about.load.angle = failure_sane (fabs (self->load.angle), 0.0, 0.5 * G_PI);
	about.load.strength = failure_sane (self->load.strength, 0.0, 1e13);
	about.gravity = failure_sane (self->gravity, 0.0, 1e4);
	list = _lrg_ballistics_laws_ref (&laws);
	for (i = list != NULL ? list->len + 1u : 1u; i > 0; i--)
	{
		memset (&now, 0, sizeof now);
		now.mass_out = about.load.mass;
		now.diameter_out = about.load.diameter;
		now.length_out = about.load.length;
		if (!(about.load.speed > 0.0))
			break;
		if (i == 1u)
			(void) law_groove (&about, &now);
		else
		{
			const BallisticsLaw *law = g_ptr_array_index (list, i - 2u);

			if (!((LrgGlanceFunc) law->func) (&about, &now, law->user_data))
				continue;
		}
		break;
	}
	settle (&about, &now);
	*glance = now;
	return now.way != LRG_GLANCE_WAY_NONE;
}

gdouble
lrg_glance_case_find_critical (const LrgGlanceCase *self)
{
	gdouble low = 0.0;
	gdouble high = 0.0;
	guint   i;

	g_return_val_if_fail (self != NULL, 0.0);
	/* the first one that does not, a degree at a time, and then where between them */
	for (i = 0; i < 110; i++)
	{
		const gboolean found = high > 0.0;
		const gdouble  middle = found ? 0.5 * (low + high) : MIN (low + G_PI / 180.0, 0.5 * G_PI);
		LrgGlanceCase about = *self;
		LrgGlance     glance;

		about.load.angle = 0.5 * G_PI - middle;
		if (lrg_glance_case_strike (&about, &glance) && glance.way != LRG_GLANCE_WAY_BREAK)
			low = middle;
		else
			high = middle;
		if (high - low < 1e-6 && (high > 0.0 || low >= 0.5 * G_PI))
			break;
	}
	return low;
}

void
lrg_glance_register (const gchar    *name,
                     LrgGlanceFunc   func,
                     gpointer        user_data,
                     GDestroyNotify  destroy)
{
	g_return_if_fail (name != NULL && *name != '\0' && func != NULL);
	(void) _lrg_ballistics_laws_put (&laws, name, (GCallback) func, user_data, destroy);
}

gboolean
lrg_glance_unregister (const gchar *name)
{
	g_return_val_if_fail (name != NULL, FALSE);
	return _lrg_ballistics_laws_put (&laws, name, NULL, NULL, NULL);
}

gchar **
lrg_glance_list (void)
{
	return _lrg_ballistics_laws_list (&laws, "groove");
}

/* ==========================================================================
 * In flight
 * ========================================================================== */

/* What broke off flies apart along the face, close to it. */
static void
make_fragments (LrgFlight       *self,
                const LrgFlight *came,
                const LrgGlance *glance,
                const LrgLoad   *load,
                const gdouble   *normal,
                const gdouble   *along,
                gdouble          apart,
                gdouble          rise,
                guint            most,
                GArray          *fragments)
{
	const guint first = fragments->len;
	gdouble     side[3];
	gdouble     weights = 0.0;
	gdouble     energy = 0.0;
	guint       n;
	guint       i;
	guint       k;

	flight_cross (normal, along, side);
	/* no more than there are pieces of a twentieth of a gram */
	n = MIN (most, (guint) MIN (ceil (glance->mass_broken / 5e-5), 1000.0));
	for (i = 0; i < n; i++)
	{
		LrgFlight     one = *came;
		const gdouble weight = lrg_det_exp (-1.7 * lrg_det_log (i + 0.3 + 0.7 * failure_unit (&self->luck)) / 1.8);
		const gdouble round = 2.0 * G_PI * failure_unit (&self->luck);
		const gdouble fast = apart * sqrt (failure_unit (&self->luck));
		const gdouble up = rise * (0.2 + 1.6 * failure_unit (&self->luck));
		gdouble       v[3];
		gdouble       turning[3];
		gdouble       level;

		for (k = 0; k < 3; k++)
			v[k] = (glance->speed * lrg_det_cos (glance->rise) + fast * lrg_det_cos (round)) * along[k] + fast * lrg_det_sin (round) * side[k];
		level = sqrt (flight_dot (v, v));
		for (k = 0; k < 3; k++)
			v[k] += level * lrg_det_sin (up) / MAX (lrg_det_cos (up), 0.1) * normal[k];
		one.load.speed = sqrt (flight_dot (v, v));
		memcpy (one.way, v, sizeof v);
		if (!flight_unit (one.way))
			continue;
		weights += weight;
		one.load.mass = weight;
		one.load.nose = LRG_LOAD_NOSE_FLAT;
		one.load.hollow = one.load.core_mass = 0.0;
		one.luck = failure_random (&self->luck);
		/* a crumb turns some way or other */
		for (k = 0; k < 3; k++)
		{
			one.axis[k] = failure_unit (&self->luck) - 0.5;
			turning[k] = failure_unit (&self->luck) - 0.5;
		}
		if (!flight_unit (one.axis) || !flight_unit (turning))
			memcpy (one.axis, one.way, sizeof one.axis);
		memcpy (one.momentum, turning, sizeof turning);
		g_array_append_val (fragments, one);
	}
	for (i = first; i < fragments->len; i++)
	{
		LrgFlight    *one = &g_array_index (fragments, LrgFlight, i);
		const gdouble density = load->mass / (0.25 * G_PI * load->diameter * load->diameter * load->length);

		one->load.mass *= glance->mass_broken / weights;
		/* as long as it is wide */
		one->load.diameter = one->load.length = lrg_det_cbrt (one->load.mass / (0.25 * G_PI * density));
		energy += lrg_load_get_energy (&one->load);
	}
	for (i = first; i < fragments->len; i++)
	{
		LrgFlight *one = &g_array_index (fragments, LrgFlight, i);
		gdouble    round;
		gdouble    across;

		if (energy > glance->energy_broken)
			one->load.speed *= sqrt (glance->energy_broken / energy);
		_lrg_flight_inertia (&one->load, &round, &across);
		/* a turn in every ten of its own lengths (a guess) */
		for (k = 0; k < 3; k++)
			one->momentum[k] *= across * 2.0 * G_PI * one->load.speed / (10.0 * one->load.length);
	}
}

gboolean
lrg_flight_glance (LrgFlight     *self,
                   LrgGlanceCase *about,
                   const gdouble *normal,
                   LrgGlance     *glance,
                   GArray        *fragments)
{
	const gdouble factor = about != NULL ? _lrg_ballistics_factor (about->rules) : 1.0;
	LrgFlight     came;
	gdouble       out[3];
	gdouble       along[3];
	gdouble       side[3];
	gdouble       arm[3];
	gdouble       push[3];
	gdouble       turned[3];
	gdouble       into;
	gdouble       aside;
	guint         k;

	g_return_val_if_fail (self != NULL && about != NULL && normal != NULL && glance != NULL, FALSE);
	memcpy (out, normal, sizeof out);
	(void) flight_unit (out);
	into = -flight_dot (self->way, out);
	if (into < 0.0)
	{
		into = -into;
		for (k = 0; k < 3; k++)
			out[k] = -out[k];
	}
	about->load = self->load;
	about->load.angle = lrg_det_acos (MIN (into, 1.0));
	if (!lrg_glance_case_strike (about, glance))
		return FALSE;
	came = *self;
	for (k = 0; k < 3; k++)
		along[k] = self->way[k] + into * out[k];
	if (!flight_unit (along))
	{
		gdouble y[3];

		flight_across (out, along, y);
	}
	flight_cross (along, out, side);
	if (glance->mass_broken > 0.0 && fragments != NULL)
		make_fragments (self, &came, glance, &about->load, out, along,
		                _lrg_ballistics_k (about->rules, BALLISTICS_FRAGMENT_SPEED) * self->load.speed * into,
		                _lrg_ballistics_k (about->rules, BALLISTICS_FRAGMENT_RISE), (guint) _lrg_ballistics_k (about->rules, BALLISTICS_FRAGMENTS), fragments);
	/* A little to the side, more of it to that its spin rolls it to. */
	aside = factor * _lrg_ballistics_k (about->rules, BALLISTICS_ASIDE) / 0.8 * (0.8 * flight_gauss (&self->luck) + 0.6 * (lrg_flight_get_spin (self) > 0.0 ? 1.0 : lrg_flight_get_spin (self) < 0.0 ? -1.0 : 0.0));
	aside = CLAMP (aside, -0.5, 0.5);
	for (k = 0; k < 3; k++)
	{
		const gdouble level = lrg_det_cos (aside) * along[k] + lrg_det_sin (aside) * side[k];

		self->way[k] = lrg_det_cos (glance->rise) * level + lrg_det_sin (glance->rise) * out[k];
		/* the face pushes before its middle, some times more, some less */
		arm[k] = glance->arm * self->axis[k];
		push[k] = factor * glance->across * out[k];
	}
	{
		const gdouble chance = lrg_det_exp (0.3 * flight_gauss (&self->luck));

		for (k = 0; k < 3; k++)
			arm[k] *= chance;
	}
	(void) flight_unit (self->way);
	flight_cross (arm, push, turned);
	for (k = 0; k < 3; k++)
		self->momentum[k] += turned[k];
	if (glance->mass_out > 0.0)
		_lrg_flight_set_shape (self, glance->mass_out, glance->diameter_out, glance->length_out);
	self->load.speed = glance->speed;
	if (glance->mass_out > 0.0 && glance->mass_out < 0.7 * came.load.mass)
		self->load.nose = LRG_LOAD_NOSE_FLAT;
	return TRUE;
}
