/* lrg-glass-pane.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGlassPane: a grid of cells, each with a temperature and what lies on it.
 *
 * Ten times a second each cell gets warmth from the air on both sides, the sky, the sun,
 * its wires and its neighbours, and gives and takes water: vapour settles on what is
 * colder than the dew point of the air there and leaves what is warmer (Chilton and
 * Colburn), with the warmth that this takes.  Then what is above freezing melts and what
 * is below freezes, as far as the warmth of the glass goes.  Water that is too much for
 * the glass runs, and what a blade sweeps is moved to the cells before it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-glass-pane-private.h"
#include "lrg-humid-air-private.h"

#define STATE_VERSION 1u

/* s from one look to the next, and the longest that one look goes over */
#define PACE  0.1
#define STRIDE 0.2

/* Soda-lime glass: kg/m3 by J/(kg K), W/(m K), and how well it radiates (ASHRAE) */
#define GLASS_HEAT   (2500.0 * 800.0)
#define GLASS_LEADS  1.0
#define GLASS_GLOWS  0.84
#define STEFAN       5.670374e-8
/* share of the sun that stays in the glass; clear glass of 5 mm has 0.1 to 0.2 */
#define GLASS_SUN    0.15

/* W/(m2 K): outside without wind, and McAdams (1954) for wind; inside in still air */
#define FILM_STILL   2.8
#define FILM_WIND    6.47
#define FILM_INSIDE  3.0

/* Fresh snow: kg/m3, and W/(m K) by Sturm et al. (1997) */
#define SNOW_DENSE   100.0
#define SNOW_LEADS   0.069
/* m/s that rain of 2 mm (Gunn and Kinzer 1949) and flakes fall with */
#define RAIN_FALLS   6.5
#define SNOW_FALLS   1.0
/* m/s of wind from which on loose snow leaves, and the share for each m/s more in a
 * second; guesses */
#define SNOW_LOOSE   8.0
#define SNOW_LEAVES  0.03

/* kg/m2 of water that stay where they are, as drops outside and as fog inside, before
 * they run; guesses after pictures of wet panes */
#define WATER_STAYS  0.06
#define FOG_STAYS    0.05
/* m/s that drops run with on a pane that stands, and the m/s of driving that holds them on
 * a windscreen and then drives them up; guesses */
#define WATER_RUNS   0.25
#define WATER_HELD   17.0

/* K lower that water freezes for each part of alcohol in it: 30 % by weight: -20 °C */
#define ALCOHOL      67.0

/* A jet along a wall loses speed and warmth with the root of its way (Rajaratnam 1976).
 * The m that it takes to begin with, how wide it is at first beside the way between two
 * vents and how it spreads, and the m2 of all vents, are guesses. */
#define JET_BEGINS   0.15
#define JET_WIDE     0.28
#define JET_SPREADS  0.12
#define JET_OPEN     0.012
/* W/(m2 K) of 7 m/s along a plate at 0.1 m: 0.0296 Re^0.8 Pr^(1/3) k / x */
#define JET_FILM     34.0

/* kg/m2 of each layer that let through a quarter: guesses by eye */
static const gdouble halves[LRG_GLASS_LAYER_LAST] = { 0.004, 0.02, 0.05, 0.02, 0.8, 0.12, 0.004, 1.0 };

/* of what is left behind by a blade: kg/m2 of a good one */
#define BLADE_LEAVES 0.0015

typedef gfloat *Layers[LRG_GLASS_LAYER_LAST];

struct _LrgGlassPane
{
	GObject        parent_instance;
	LrgGlassSpec   spec;
	guint          n;             /* cells */
	gdouble        across;        /* m of a cell */
	gdouble        up;
	gdouble        side;          /* m of the widest edge */

	/* by its shape */
	guint8        *inside;        /* whether a cell is in the pane */
	gfloat        *blown;         /* by how much the air of the vents moves there, to the power of 0.8 */
	gfloat        *warmed;        /* share of that air in what is there */
	gfloat        *wired;         /* share of the watts of the wires */

	/* what changes */
	Layers         is;
	gfloat        *heat;          /* °C: near 0 it has more digits than K */
	gfloat        *was;           /* of the look before; only while it works */
	gdouble        owed;          /* s since the last look */
	gdouble        gained;
	gdouble        lost;
	guint          revision;

	/* of the revision @seen */
	guint          seen;
	LrgGlassOutput did;
};

static void lrg_glass_pane_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgGlassPane, lrg_glass_pane, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_glass_pane_stateful_init))

G_DEFINE_QUARK (lrg-glass-error-quark, lrg_glass_error)

GType
lrg_glass_layer_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_GLASS_LAYER_FOG, "LRG_GLASS_LAYER_FOG", "fog" },
			{ LRG_GLASS_LAYER_FROST_INSIDE, "LRG_GLASS_LAYER_FROST_INSIDE", "frost-inside" },
			{ LRG_GLASS_LAYER_WATER, "LRG_GLASS_LAYER_WATER", "water" },
			{ LRG_GLASS_LAYER_FROST, "LRG_GLASS_LAYER_FROST", "frost" },
			{ LRG_GLASS_LAYER_ICE, "LRG_GLASS_LAYER_ICE", "ice" },
			{ LRG_GLASS_LAYER_SNOW, "LRG_GLASS_LAYER_SNOW", "snow" },
			{ LRG_GLASS_LAYER_DIRT, "LRG_GLASS_LAYER_DIRT", "dirt" },
			{ LRG_GLASS_LAYER_ANTIFREEZE, "LRG_GLASS_LAYER_ANTIFREEZE", "antifreeze" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgGlassLayer", values));
	}
	return type;
}

/* ==========================================================================
 * What it is
 * ========================================================================== */

gboolean
lrg_glass_spec_init (LrgGlassSpec *spec,
                     gdouble       width,
                     gdouble       height)
{
	g_return_val_if_fail (spec != NULL, FALSE);

	memset (spec, 0, sizeof *spec);
	if (!(width >= 0.02 && width <= 20.0 && height >= 0.02 && height <= 20.0))
		return FALSE;
	spec->width = width;
	spec->height = height;
	spec->top = 1.0;
	spec->thickness = 0.004;
	spec->tilt = 0.5 * G_PI;
	spec->columns = (guint) CLAMP (width / 0.03 + 0.5, 8.0, 48.0);
	spec->rows = (guint) CLAMP (height / 0.03 + 0.5, 8.0, 32.0);
	return TRUE;
}

static gboolean
is_between (gdouble value,
            gdouble least,
            gdouble most)
{
	return value >= least && value <= most;
}

static const gchar *
find_wrong (const LrgGlassSpec *spec)
{
	if (!is_between (spec->width, 0.02, 20.0))
		return "width";
	if (!is_between (spec->height, 0.02, 20.0))
		return "height";
	if (!is_between (spec->top, 0.1, 10.0) || spec->width * spec->top > 40.0)
		return "top";
	if (!is_between (spec->thickness, 0.001, 0.1))
		return "thickness";
	if (!is_between (spec->tilt, 0.0, G_PI))
		return "tilt";
	if (spec->columns < 4 || spec->columns > LRG_GLASS_CELLS)
		return "columns";
	if (spec->rows < 4 || spec->rows > LRG_GLASS_CELLS)
		return "rows";
	if (spec->vents > 8)
		return "vents";
	if (spec->wires > 64)
		return "wires";
	if (!is_between (spec->view_x, -40.0, 40.0))
		return "view_x";
	if (!is_between (spec->view_y, -40.0, 40.0))
		return "view_y";
	if (!is_between (spec->view_width, 0.0, 40.0))
		return "view_width";
	if (!is_between (spec->view_height, 0.0, 40.0))
		return "view_height";
	return NULL;
}

gboolean
lrg_glass_spec_check (const LrgGlassSpec  *spec,
                      GError             **error)
{
	const gchar *wrong;

	g_return_val_if_fail (spec != NULL, FALSE);

	wrong = find_wrong (spec);
	if (wrong == NULL)
		return TRUE;
	g_set_error (error, LRG_GLASS_ERROR, LRG_GLASS_ERROR_VALUE, "There is no pane with such a \"%s\"", wrong);
	return FALSE;
}

void
lrg_glass_input_init (LrgGlassInput *input)
{
	g_return_if_fail (input != NULL);

	memset (input, 0, sizeof *input);
	input->temperature = 283.15;
	input->humidity = 0.75;
	input->pressure = 101325.0;
	input->clouds = 1.0;
	input->inside = input->vent_temperature = 293.15;
	input->vapour = input->vent_vapour = 0.4 * _lrg_humid_over_water (293.15);
}

/* ==========================================================================
 * Its shape
 * ========================================================================== */

static gdouble
place_x (LrgGlassPane *self,
         guint         column)
{
	return (column + 0.5) * self->across - 0.5 * self->side;
}

static gdouble
place_y (LrgGlassPane *self,
         guint         row)
{
	return (row + 0.5) * self->up;
}

/* The cell at a place, or -1 beside the pane. */
static gint
find_cell (LrgGlassPane *self,
           gdouble       x,
           gdouble       y)
{
	const gdouble column = (x + 0.5 * self->side) / self->across;
	const gdouble row = y / self->up;
	guint         i;

	if (!(column >= 0.0 && column < self->spec.columns && row >= 0.0 && row < self->spec.rows))
		return -1;
	i = (guint) row * self->spec.columns + (guint) column;
	return self->inside[i] ? (gint) i : -1;
}

static void
lay_out (LrgGlassPane *self)
{
	const LrgGlassSpec *spec = &self->spec;
	guint               r, c, k;

	self->side = spec->width * MAX (spec->top, 1.0);
	self->across = self->side / spec->columns;
	self->up = spec->height / spec->rows;
	for (r = 0; r < spec->rows; r++)
	{
		const gdouble y = place_y (self, r);
		const gdouble half = 0.5 * spec->width * (1.0 + (spec->top - 1.0) * y / spec->height);
		const gdouble fades = sqrt (JET_BEGINS / (JET_BEGINS + y));

		for (c = 0; c < spec->columns; c++)
		{
			const guint   i = r * spec->columns + c;
			const gdouble x = place_x (self, c);
			gdouble       share = 0.0, film;

			self->inside[i] = fabs (x) < half;
			for (k = 0; k < spec->vents; k++)
			{
				const gdouble between = spec->width / spec->vents;
				const gdouble wide = JET_WIDE * between + JET_SPREADS * y;
				const gdouble off = (x - ((k + 0.5) * between - 0.5 * spec->width)) / wide;

				share += lrg_det_exp (-0.5 * off * off);
			}
			share = MIN (share, 1.0) * fades;
			/* the thicker the slow layer at the wall, the less */
			film = share > 1e-6 ? lrg_det_pow (share / 7.0, 0.8) * lrg_det_pow (MAX (y, 0.1) / 0.1, -0.2) : 0.0;
			self->blown[i] = (gfloat) (JET_FILM * film);
			self->warmed[i] = (gfloat) share;
			self->wired[i] = 0.0f;
		}
	}
	/* Each wire lies between two rows of cells, or in one, from side to side. */
	for (k = 0; k < spec->wires; k++)
	{
		const gdouble at = spec->height * (0.1 + 0.8 * (k + 0.5) / spec->wires) / self->up - 0.5;
		const guint   low = (guint) CLAMP (at, 0.0, spec->rows - 1.0);
		const gdouble part = CLAMP (at - low, 0.0, 1.0);
		guint         upper;

		for (upper = 0; upper < 2; upper++)
		{
			const guint row = MIN (low + upper, spec->rows - 1);
			guint       n = 0;

			for (c = 0; c < spec->columns; c++)
				n += self->inside[row * spec->columns + c];
			for (c = 0; c < spec->columns; c++)
				if (self->inside[row * spec->columns + c])
					self->wired[row * spec->columns + c] += (gfloat) ((upper ? part : 1.0 - part) / (n * spec->wires));
		}
	}
}

static void
free_cells (LrgGlassPane *self)
{
	guint i;

	g_clear_pointer (&self->inside, g_free);
	g_clear_pointer (&self->blown, g_free);
	g_clear_pointer (&self->warmed, g_free);
	g_clear_pointer (&self->wired, g_free);
	g_clear_pointer (&self->heat, g_free);
	g_clear_pointer (&self->was, g_free);
	for (i = 0; i < LRG_GLASS_LAYER_LAST; i++)
		g_clear_pointer (&self->is[i], g_free);
}

static void
make_cells (LrgGlassPane       *self,
            const LrgGlassSpec *spec)
{
	guint i;

	free_cells (self);
	self->spec = *spec;
	self->n = spec->columns * spec->rows;
	self->inside = g_new0 (guint8, self->n);
	self->blown = g_new0 (gfloat, self->n);
	self->warmed = g_new0 (gfloat, self->n);
	self->wired = g_new0 (gfloat, self->n);
	self->heat = g_new0 (gfloat, self->n);
	self->was = g_new0 (gfloat, self->n);
	for (i = 0; i < LRG_GLASS_LAYER_LAST; i++)
		self->is[i] = g_new0 (gfloat, self->n);
	lay_out (self);
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_glass_pane_finalize (GObject *object)
{
	free_cells (LRG_GLASS_PANE (object));
	G_OBJECT_CLASS (lrg_glass_pane_parent_class)->finalize (object);
}

static void
lrg_glass_pane_class_init (LrgGlassPaneClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_glass_pane_finalize;
}

static void
lrg_glass_pane_init (LrgGlassPane *self)
{
	self->revision = 1;
}

static gdouble
sane (gdouble value,
      gdouble least,
      gdouble most)
{
	return isfinite (value) ? CLAMP (value, least, most) : least;
}

LrgGlassPane *
lrg_glass_pane_new (const LrgGlassSpec  *spec,
                    gdouble              temperature,
                    GError             **error)
{
	LrgGlassPane *self;
	guint         i;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_glass_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_GLASS_PANE, NULL);
	make_cells (self, spec);
	temperature = sane (temperature, 200.0, 400.0) - HUMID_ZERO;
	for (i = 0; i < self->n; i++)
		self->heat[i] = (gfloat) temperature;
	return self;
}

void
lrg_glass_pane_get_spec (LrgGlassPane *self,
                         LrgGlassSpec *out)
{
	g_return_if_fail (LRG_IS_GLASS_PANE (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

void
_lrg_glass_pane_set_phase (LrgGlassPane *self,
                           gdouble       share)
{
	self->owed = CLAMP (share, 0.0, 0.99) * PACE;
}

/* ==========================================================================
 * How well one sees through it
 * ========================================================================== */

static gdouble
see_through (LrgGlassPane *self,
             guint         i)
{
	const gfloat water = self->is[LRG_GLASS_LAYER_WATER][i];
	gdouble      clear = 1.0;
	guint        k;

	for (k = 0; k < LRG_GLASS_LAYER_ANTIFREEZE; k++)
	{
		const gdouble is = (gdouble) self->is[k][i];

		if (is > 0.0 && k != LRG_GLASS_LAYER_WATER)
			clear *= halves[k] * halves[k] / ((is + halves[k]) * (is + halves[k]));
	}
	/* drops bend what is behind them; between them the glass is clear */
	if (water > 0.0f)
		clear *= 1.0 - 0.75 * (gdouble) water / ((gdouble) water + halves[LRG_GLASS_LAYER_WATER]);
	return clear;
}

/* Says how clear and how warm it is, when that is not known. */
static void
look (LrgGlassPane *self)
{
	const LrgGlassSpec *spec = &self->spec;
	const gboolean      all = !(spec->view_width > 0.0 && spec->view_height > 0.0);
	gdouble             clear = 0.0, view = 0.0, warm = 0.0;
	guint               r, c, n = 0, seen = 0;

	if (self->seen == self->revision)
		return;
	for (r = 0; r < spec->rows; r++)
		for (c = 0; c < spec->columns; c++)
		{
			const guint i = r * spec->columns + c;
			gdouble     here;

			if (!self->inside[i])
				continue;
			here = see_through (self, i);
			clear += here;
			warm += (gdouble) self->heat[i] + HUMID_ZERO;
			n++;
			if (!all && fabs (place_x (self, c) - spec->view_x) <= 0.5 * spec->view_width && fabs (place_y (self, r) - spec->view_y) <= 0.5 * spec->view_height)
			{
				view += here;
				seen++;
			}
		}
	self->did.temperature = n > 0 ? warm / n : 0.0;
	self->did.clearness = n > 0 ? clear / n : 1.0;
	self->did.view = seen > 0 ? view / seen : self->did.clearness;
	self->seen = self->revision;
}

/* ==========================================================================
 * Work
 * ========================================================================== */

/* What is the same for all cells. */
typedef struct
{
	gdouble seconds;
	gdouble area;           /* m2 of a cell */
	gdouble holds;          /* J/(m2 K) */
	gdouble outside;        /* K */
	gdouble air;            /* W/(m2 K) that the air outside gives */
	gdouble around;         /* and what is around */
	gdouble sky;            /* W/m2 that go to the sky */
	gdouble sun;            /* W/m2 */
	gdouble moist;          /* kg/m3 outside */
	gdouble moves;          /* m/s of vapour to it outside */
	gdouble rain;           /* kg/m2 of water in this step */
	gdouble snow;
	gdouble dust;
	gdouble loose;          /* share of snow that the wind takes */
	gdouble inside;         /* K */
	gdouble room;           /* W/(m2 K) that the room radiates */
	gdouble jet;            /* speed of the vents to the power of 0.8 */
	gdouble dense;          /* kg/m3 inside */
	gdouble leads_x;        /* W/(m2 K) to the cell beside it */
	gdouble leads_y;
	gdouble watts;          /* W/m2 by share of its wires */
} Work;

static void
prepare (LrgGlassPane        *self,
         const LrgGlassInput *in,
         gdouble              seconds,
         Work                *w)
{
	const LrgGlassSpec *spec = &self->spec;
	const gdouble       level = lrg_det_cos (spec->tilt);
	const gdouble       t = in->temperature;
	const gdouble       flakes = CLAMP (1.0 - (t - HUMID_ZERO) / 2.0, 0.0, 1.0);
	const gdouble       radiates = 4.0 * GLASS_GLOWS * STEFAN;
	gdouble             windy, sky, dense, flow;

	w->seconds = seconds;
	w->area = self->across * self->up;
	w->holds = GLASS_HEAT * spec->thickness;
	w->outside = t;
	windy = FILM_WIND * lrg_det_pow (in->wind, 0.78);
	w->air = lrg_det_cbrt (lrg_det_cube (FILM_STILL) + lrg_det_cube (windy));
	w->around = radiates * t * t * t;
	/* a clear sky is colder than the air (Swinbank 1963); clouds are as warm as it */
	sky = 0.0552 * t * sqrt (t);
	w->sky = GLASS_GLOWS * STEFAN * 0.5 * (1.0 + level) * (1.0 - in->clouds) * MAX (t * t * t * t - sky * sky * sky * sky, 0.0);
	w->sun = GLASS_SUN * in->sun;
	dense = _lrg_humid_density (t, in->pressure);
	w->moist = in->humidity * _lrg_humid_over_water (t);
	w->moves = _lrg_humid_transfer (w->air, dense);
	w->rain = seconds * in->rain * (1.0 - flakes) * MAX (level + in->drive / RAIN_FALLS, 0.0);
	/* flakes go round a car that drives fast */
	w->snow = seconds * in->rain * flakes * MAX (level + in->drive / SNOW_FALLS, 0.0) / (1.0 + in->wind * in->wind / 64.0);
	w->dust = seconds * in->dust;
	w->loose = MIN (seconds * SNOW_LEAVES * MAX (in->wind - SNOW_LOOSE, 0.0), 1.0);
	w->inside = in->inside;
	w->room = radiates * in->inside * in->inside * in->inside;
	w->dense = _lrg_humid_density (in->inside, in->pressure);
	flow = spec->vents > 0 ? in->vent_flow / (w->dense * JET_OPEN) : 0.0;
	w->jet = flow > 0.0 ? lrg_det_pow (flow, 0.8) : 0.0;
	w->leads_x = GLASS_LEADS * spec->thickness / (self->across * self->across);
	w->leads_y = GLASS_LEADS * spec->thickness / (self->up * self->up);
	w->watts = in->wire_watts / w->area;
}

/* Vapour that settles on a side of a cell or leaves it.  @wet is water there, @frost what
 * is frozen loosely and @ice hard.  Returns kg/m2 that settled, and adds the warmth that it
 * brought to @joules. */
static gdouble
settle (gdouble  temperature,
        gdouble  moist,
        gdouble  reach,
        gfloat  *wet,
        gfloat  *frost,
        gfloat  *ice,
        gdouble *joules)
{
	const gboolean cold = temperature < HUMID_ZERO;
	const gdouble  over = cold ? _lrg_humid_over_ice (temperature) : _lrg_humid_over_water (temperature);
	const gdouble  comes = reach * (moist - over);
	gdouble        there, leaves, some;

	if (comes >= 0.0)
	{
		if (cold)
		{
			*frost += (gfloat) comes;
			*joules += comes * (HUMID_LATENT + HUMID_MELT);
		}
		else
		{
			*wet += (gfloat) comes;
			*joules += comes * HUMID_LATENT;
		}
		return comes;
	}
	there = (gdouble) *wet + (gdouble) *frost + (ice != NULL ? (gdouble) *ice : 0.0);
	if (there <= 0.0)
		return 0.0;
	/* a few small drops have less surface than all of the glass */
	leaves = MIN (-comes * CLAMP (there / 0.004, 0.25, 1.0), there);
	there = 0.0;
	some = MIN (leaves, (gdouble) *wet);
	*wet -= (gfloat) some;
	*joules -= some * HUMID_LATENT;
	there += some;
	some = MIN (leaves - there, (gdouble) *frost);
	*frost -= (gfloat) some;
	*joules -= some * (HUMID_LATENT + HUMID_MELT);
	there += some;
	if (ice != NULL)
	{
		some = MIN (leaves - there, (gdouble) *ice);
		*ice -= (gfloat) some;
		*joules -= some * (HUMID_LATENT + HUMID_MELT);
		there += some;
	}
	return -there;
}

/* Melts of @from into @to what @spare J/m2 can. */
static gdouble
melt (gfloat  *from,
      gfloat  *to,
      gdouble  spare)
{
	const gdouble some = MIN ((gdouble) *from, spare / HUMID_MELT);

	*from -= (gfloat) some;
	*to += (gfloat) some;
	return some * HUMID_MELT;
}

static void
work_cells (LrgGlassPane        *self,
            const LrgGlassInput *in,
            const Work          *w,
            LrgGlassOutput      *out)
{
	const guint columns = self->spec.columns, rows = self->spec.rows;
	guint       r, c;

	memcpy (self->was, self->heat, self->n * sizeof *self->heat);
	for (r = 0; r < rows; r++)
		for (c = 0; c < columns; c++)
		{
			const guint i = r * columns + c;
			gfloat     *fog = &self->is[LRG_GLASS_LAYER_FOG][i];
			gfloat     *rime = &self->is[LRG_GLASS_LAYER_FROST_INSIDE][i];
			gfloat     *water = &self->is[LRG_GLASS_LAYER_WATER][i];
			gfloat     *frost = &self->is[LRG_GLASS_LAYER_FROST][i];
			gfloat     *ice = &self->is[LRG_GLASS_LAYER_ICE][i];
			gfloat     *snow = &self->is[LRG_GLASS_LAYER_SNOW][i];
			gfloat     *spirit = &self->is[LRG_GLASS_LAYER_ANTIFREEZE][i];
			gdouble     t, open, covers, joules = 0.0, came, share, film, near_t, near_v;
			gdouble     gives, takes, spare;

			if (!self->inside[i])
				continue;
			t = (gdouble) self->was[i] + HUMID_ZERO;

			/* what falls */
			*water += (gfloat) w->rain;
			*snow += (gfloat) w->snow;
			self->is[LRG_GLASS_LAYER_DIRT][i] += (gfloat) w->dust;
			self->gained += (w->rain + w->snow) * w->area;
			if (*snow > 0.0f)
			{
				/* loose flakes blow away; on a wet pane all of it slides */
				gdouble goes = (gdouble) *snow * w->loose;

				if (*water > 0.03f && t >= HUMID_ZERO)
					goes = MAX (goes, (gdouble) *snow * MIN (0.2 * w->seconds, 1.0));
				*snow -= (gfloat) goes;
				self->lost += goes * w->area;
			}
			covers = 1.0 + (w->air + w->around) * (gdouble) *snow / (SNOW_DENSE * SNOW_LEADS);
			open = CLAMP (1.0 - (gdouble) *snow / 0.3, 0.0, 1.0);

			/* vapour on both sides */
			if (open > 0.0)
			{
				came = settle (t, w->moist, w->seconds * w->moves * open, water, frost, ice, &joules);
				if (came > 0.0)
					self->gained += came * w->area;
				else
					self->lost -= came * w->area;
			}
			share = w->jet > 0.0 ? (gdouble) self->warmed[i] : 0.0;
			film = FILM_INSIDE + w->jet * (gdouble) self->blown[i];
			near_t = in->inside + share * (in->vent_temperature - in->inside);
			near_v = in->vapour + share * (in->vent_vapour - in->vapour);
			came = settle (t, near_v, w->seconds * _lrg_humid_transfer (film, w->dense), fog, rime, NULL, &joules);
			out->vapour += came * w->area;
			if (came > 0.0)
				self->gained += came * w->area;
			else
				self->lost -= came * w->area;

			/* warmth */
			if (c > 0 && self->inside[i - 1])
				joules += w->seconds * w->leads_x * ((gdouble) (self->was[i - 1] - self->was[i]));
			if (c + 1 < columns && self->inside[i + 1])
				joules += w->seconds * w->leads_x * ((gdouble) (self->was[i + 1] - self->was[i]));
			if (r > 0 && self->inside[i - columns])
				joules += w->seconds * w->leads_y * ((gdouble) (self->was[i - columns] - self->was[i]));
			if (r + 1 < rows && self->inside[i + columns])
				joules += w->seconds * w->leads_y * ((gdouble) (self->was[i + columns] - self->was[i]));
			joules += w->seconds * ((w->sun * open) - w->sky / covers + w->watts * (gdouble) self->wired[i]);
			gives = (w->air + w->around) / covers;
			takes = w->holds + w->seconds * (gives + film + w->room);
			t = (w->holds * t + joules + w->seconds * (gives * w->outside + film * near_t + w->room * w->inside)) / takes;
			t = CLAMP (t, 100.0, 600.0);
			out->joules += w->seconds * w->area * (film * (near_t - t) + w->room * (w->inside - t));

			/* freezing and melting, as far as the warmth of the glass goes */
			if (t > HUMID_ZERO)
			{
				spare = w->holds * (t - HUMID_ZERO);
				spare -= melt (rime, fog, spare);
				spare -= melt (frost, water, spare);
				spare -= melt (ice, water, spare);
				spare -= melt (snow, water, spare);
				t = HUMID_ZERO + spare / w->holds;
			}
			else
			{
				gdouble freezes = HUMID_ZERO;

				spare = w->holds * (HUMID_ZERO - t);
				spare -= melt (fog, rime, spare);
				t = HUMID_ZERO - spare / w->holds;
				if (*spirit > 0.0f && *water > 0.0f)
					freezes -= ALCOHOL * (gdouble) *spirit / ((gdouble) *spirit + (gdouble) *water);
				if (*water > 0.0f && t < freezes)
				{
					spare = w->holds * (freezes - t);
					spare -= melt (water, ice, spare);
					t = freezes - spare / w->holds;
				}
				/* and so that ice under alcohol melts again */
				else if (*ice > 0.0f && *spirit > 0.0f && t > HUMID_ZERO - ALCOHOL * (gdouble) *spirit / ((gdouble) *spirit + (gdouble) *water + 1e-9))
				{
					const gdouble melts = MIN ((gdouble) *ice, MIN (2.0 * (gdouble) *spirit, w->holds * 0.5 / HUMID_MELT));

					*ice -= (gfloat) melts;
					*water += (gfloat) melts;
					t -= melts * HUMID_MELT / w->holds;
				}
			}
			/* alcohol dries faster than water; a guess: half of it in a minute or less */
			if (*spirit > 0.0f)
			{
				*spirit *= (gfloat) MAX (1.0 - w->seconds * (0.012 + 0.001 * in->wind), 0.0);
				if (*spirit < 1e-5f)
					*spirit = 0.0f;
			}
			self->heat[i] = (gfloat) (t - HUMID_ZERO);
		}
}

/* Moves what is more than @stays of @layer one cell on, @share of it, up or down.  What
 * leaves the pane is returned, in kg. */
static gdouble
run (LrgGlassPane  *self,
     LrgGlassLayer  layer,
     gdouble        stays,
     gdouble        share,
     gboolean       upward,
     gdouble        area)
{
	const guint columns = self->spec.columns, rows = self->spec.rows;
	gfloat     *is = self->is[layer];
	gfloat     *dirt = layer == LRG_GLASS_LAYER_WATER ? self->is[LRG_GLASS_LAYER_DIRT] : NULL;
	gfloat     *spirit = layer == LRG_GLASS_LAYER_WATER ? self->is[LRG_GLASS_LAYER_ANTIFREEZE] : NULL;
	gdouble     left = 0.0;
	guint       k, c;

	/* from the end that it runs to, so that nothing goes two cells */
	for (k = 0; k < rows; k++)
	{
		const guint r = upward ? rows - 1 - k : k;

		for (c = 0; c < columns; c++)
		{
			const guint i = r * columns + c;
			gdouble     goes, part;
			gint        to = -1;

			if (!self->inside[i] || (gdouble) is[i] <= stays)
				continue;
			goes = share * ((gdouble) is[i] - stays);
			part = goes / (gdouble) is[i];
			if (upward && r + 1 < rows && self->inside[i + columns])
				to = (gint) (i + columns);
			else if (!upward && r > 0 && self->inside[i - columns])
				to = (gint) (i - columns);
			is[i] -= (gfloat) goes;
			if (to >= 0)
				is[to] += (gfloat) goes;
			else
				left += goes * area;
			if (spirit != NULL && spirit[i] > 0.0f)
			{
				const gfloat some = spirit[i] * (gfloat) part;

				spirit[i] -= some;
				if (to >= 0)
					spirit[to] += some;
			}
			/* a third of the dirt goes along; a guess */
			if (dirt != NULL && dirt[i] > 0.0f)
			{
				const gfloat some = 0.3f * dirt[i] * (gfloat) part;

				dirt[i] -= some;
				if (to >= 0)
					dirt[to] += some;
			}
		}
	}
	return left;
}

static void
work (LrgGlassPane        *self,
      const LrgGlassInput *in,
      gdouble              seconds,
      LrgGlassOutput      *out)
{
	const gdouble steep = lrg_det_sin (self->spec.tilt);
	gdouble       goes, left;
	Work          w;

	prepare (self, in, seconds, &w);
	work_cells (self, in, &w, out);
	/* down by its weight, up a windscreen by the wind of driving */
	goes = WATER_RUNS * steep;
	if (in->drive > 0.0)
		goes -= WATER_RUNS * steep * lrg_det_square (in->wind / WATER_HELD);
	left = run (self, LRG_GLASS_LAYER_WATER, WATER_STAYS, MIN (fabs (goes) * seconds / self->up, 1.0), goes < 0.0, w.area);
	self->lost += left;
	left = run (self, LRG_GLASS_LAYER_FOG, FOG_STAYS, MIN (0.05 * steep * seconds / self->up, 1.0), FALSE, w.area);
	self->lost += left;
	out->dripped += left;
	self->revision++;
}

void
lrg_glass_pane_step (LrgGlassPane        *self,
                     const LrgGlassInput *input,
                     gdouble              seconds,
                     LrgGlassOutput      *out)
{
	LrgGlassInput  in;
	LrgGlassOutput did;

	g_return_if_fail (LRG_IS_GLASS_PANE (self));
	g_return_if_fail (input != NULL);

	memset (&did, 0, sizeof did);
	self->owed += sane (seconds, 0.0, 1.0);
	/* the last bits of six steps of 1/60 s are not worth waiting for */
	if (self->owed > PACE - 1e-6)
	{
		in = *input;
		in.temperature = sane (in.temperature, 200.0, 350.0);
		in.humidity = sane (in.humidity, 0.0, 1.0);
		in.pressure = sane (in.pressure, 10000.0, 1e6);
		in.wind = sane (in.wind, 0.0, 150.0);
		in.rain = sane (in.rain, 0.0, 1.0);
		in.drive = isfinite (in.drive) ? CLAMP (in.drive, -150.0, 150.0) : 0.0;
		in.sun = sane (in.sun, 0.0, 2000.0);
		in.clouds = sane (in.clouds, 0.0, 1.0);
		in.dust = sane (in.dust, 0.0, 1.0);
		in.inside = sane (in.inside, 200.0, 400.0);
		in.vapour = sane (in.vapour, 0.0, 1.0);
		in.vent_temperature = sane (in.vent_temperature, 200.0, 450.0);
		in.vent_vapour = sane (in.vent_vapour, 0.0, 1.0);
		in.vent_flow = sane (in.vent_flow, 0.0, 5.0);
		in.wire_watts = sane (in.wire_watts, 0.0, 1e5);
		while (self->owed > PACE - 1e-6)
		{
			const gdouble some = MIN (self->owed, STRIDE);

			work (self, &in, some, &did);
			self->owed = MAX (self->owed - some, 0.0);
		}
	}
	if (out == NULL)
		return;
	look (self);
	*out = self->did;
	out->joules = did.joules;
	out->vapour = did.vapour;
	out->dripped = did.dripped;
}

/* ==========================================================================
 * What people and blades do
 * ========================================================================== */

/* whether water, ice and snow of the balance are in @layer */
static gboolean
is_water (LrgGlassLayer layer)
{
	return layer < LRG_GLASS_LAYER_DIRT;
}

void
lrg_glass_pane_add (LrgGlassPane  *self,
                    LrgGlassLayer  layer,
                    gdouble        amount)
{
	guint i;

	g_return_if_fail (LRG_IS_GLASS_PANE (self));
	g_return_if_fail ((guint) layer < LRG_GLASS_LAYER_LAST);

	if (!isfinite (amount))
		return;
	amount = CLAMP (amount, -1000.0, 1000.0);
	for (i = 0; i < self->n; i++)
	{
		const gdouble was = (gdouble) self->is[layer][i];
		gdouble       some;

		if (!self->inside[i])
			continue;
		self->is[layer][i] = (gfloat) CLAMP (was + amount, 0.0, 1000.0);
		some = ((gdouble) self->is[layer][i] - was) * self->across * self->up;
		if (is_water (layer) && some > 0.0)
			self->gained += some;
		else if (is_water (layer))
			self->lost -= some;
	}
	self->revision++;
}

gdouble
lrg_glass_pane_spray (LrgGlassPane *self,
                      gdouble       water,
                      gdouble       antifreeze,
                      gdouble       x,
                      gdouble       y,
                      gdouble       radius)
{
	const gdouble area = self != NULL ? self->across * self->up : 0.0;
	gdouble       each, stays = 0.0;
	guint         r, c, n = 0;

	g_return_val_if_fail (LRG_IS_GLASS_PANE (self), 0.0);

	water = sane (water, 0.0, 1000.0);
	antifreeze = sane (antifreeze, 0.0, 1.0);
	if (!(water > 0.0) || !isfinite (x) || !isfinite (y) || !(radius >= 0.0))
		return 0.0;
	radius = MAX (radius, 0.75 * MAX (self->across, self->up));
	/* as many cells as the spray would hit without an edge: what misses is not there */
	n = (guint) MAX (G_PI * radius * radius / area + 0.5, 1.0);
	each = water / (n * area);
	for (r = 0; r < self->spec.rows; r++)
		for (c = 0; c < self->spec.columns; c++)
		{
			const guint   i = r * self->spec.columns + c;
			const gdouble dx = place_x (self, c) - x;
			const gdouble dy = place_y (self, r) - y;

			if (!self->inside[i] || dx * dx + dy * dy > radius * radius || stays >= water)
				continue;
			self->is[LRG_GLASS_LAYER_WATER][i] += (gfloat) (each * (1.0 - antifreeze));
			self->is[LRG_GLASS_LAYER_ANTIFREEZE][i] += (gfloat) (each * antifreeze);
			stays += each * area;
		}
	self->gained += stays * (1.0 - antifreeze);
	self->revision++;
	return stays;
}

gdouble
lrg_glass_pane_scrape (LrgGlassPane *self,
                       gdouble       from_x,
                       gdouble       from_y,
                       gdouble       to_x,
                       gdouble       to_y,
                       gdouble       width)
{
	gdouble way[2], far, off = 0.0, edge;
	guint   r, c, k;

	g_return_val_if_fail (LRG_IS_GLASS_PANE (self), 0.0);

	way[0] = to_x - from_x;
	way[1] = to_y - from_y;
	far = lrg_det_hypot (way[0], way[1]);
	if (!(far > 0.0 && far < 1000.0) || !(width > 0.0 && width < 1000.0) || !isfinite (from_x) || !isfinite (from_y))
		return 0.0;
	way[0] /= far;
	way[1] /= far;
	edge = 0.5 * (self->across + self->up);
	for (r = 0; r < self->spec.rows; r++)
		for (c = 0; c < self->spec.columns; c++)
		{
			const guint   i = r * self->spec.columns + c;
			const gdouble dx = place_x (self, c) - from_x;
			const gdouble dy = place_y (self, r) - from_y;
			const gdouble along = dx * way[0] + dy * way[1];
			const gdouble beside = fabs (dx * way[1] - dy * way[0]);
			gdouble       share;

			if (!self->inside[i] || along < 0.0 || along > far)
				continue;
			share = CLAMP ((0.5 * width - beside) / edge + 0.5, 0.0, 1.0);
			for (k = LRG_GLASS_LAYER_FROST; k <= LRG_GLASS_LAYER_SNOW; k++)
			{
				const gdouble some = share * (gdouble) self->is[k][i] * (k == LRG_GLASS_LAYER_ICE ? 0.9 : 1.0);

				self->is[k][i] -= (gfloat) some;
				off += some;
			}
		}
	off *= self->across * self->up;
	self->lost += off;
	self->revision++;
	return off;
}

/* 0 to 1, always the same for the same band of a blade */
static gdouble
hash (guint32 n)
{
	n = (n ^ 61u) ^ (n >> 16);
	n *= 9u;
	n ^= n >> 4;
	n *= 0x27d4eb2du;
	n ^= n >> 15;
	return n / 4294967296.0;
}

gdouble
lrg_glass_pane_wipe (LrgGlassPane *self,
                     gdouble       pivot_x,
                     gdouble       pivot_y,
                     gdouble       inner,
                     gdouble       outer,
                     gdouble       from,
                     gdouble       to,
                     gdouble       wear)
{
	const gdouble all = to - from;
	const gdouble way = all < 0.0 ? -1.0 : 1.0;
	gdouble       a[2], b[2], m[2], edge, area, pushed = 0.0;
	gfloat       *water, *snow, *dirt, *spirit;
	gint          low_c, high_c, low_r, high_r, r, c;

	g_return_val_if_fail (LRG_IS_GLASS_PANE (self), 0.0);

	if (!(fabs (from) < 1000.0 && fabs (to) < 1000.0) || !(inner >= 0.0 && outer > inner && outer < 100.0) || !(fabs (pivot_x) < 100.0 && fabs (pivot_y) < 100.0) ||
	    all == 0.0 || fabs (all) > 3.1)
		return 0.0;
	wear = sane (wear, 0.0, 1.0);
	a[0] = lrg_det_cos (from);
	a[1] = lrg_det_sin (from);
	b[0] = lrg_det_cos (to);
	b[1] = lrg_det_sin (to);
	m[0] = lrg_det_cos (from + 0.5 * all);
	m[1] = lrg_det_sin (from + 0.5 * all);
	edge = 0.5 * (self->across + self->up);
	area = self->across * self->up;
	water = self->is[LRG_GLASS_LAYER_WATER];
	snow = self->is[LRG_GLASS_LAYER_SNOW];
	dirt = self->is[LRG_GLASS_LAYER_DIRT];
	spirit = self->is[LRG_GLASS_LAYER_ANTIFREEZE];

	low_c = (gint) CLAMP ((pivot_x - outer + 0.5 * self->side) / self->across - 1.0, 0.0, self->spec.columns);
	high_c = (gint) CLAMP ((pivot_x + outer + 0.5 * self->side) / self->across + 2.0, 0.0, self->spec.columns);
	low_r = (gint) CLAMP ((pivot_y - outer) / self->up - 1.0, 0.0, self->spec.rows);
	high_r = (gint) CLAMP ((pivot_y + outer) / self->up + 2.0, 0.0, self->spec.rows);
	for (r = low_r; r < high_r; r++)
		for (c = low_c; c < high_c; c++)
		{
			const guint   i = (guint) r * self->spec.columns + (guint) c;
			const gdouble x = place_x (self, (guint) c) - pivot_x;
			const gdouble y = place_y (self, (guint) r) - pivot_y;
			gdouble       far, share, keeps, goes[4];
			gfloat       *layers[4];
			gint          next;
			guint         k;

			if (!self->inside[i] || x * m[0] + y * m[1] <= 0.0)
				continue;
			/* the blade has gone over its middle */
			if (!(way * (a[0] * y - a[1] * x) > 0.0 && way * (b[0] * y - b[1] * x) <= 0.0))
				continue;
			far = lrg_det_hypot (x, y);
			share = CLAMP ((outer - far) / edge + 0.5, 0.0, 1.0) * CLAMP ((far - inner) / edge + 0.5, 0.0, 1.0);
			if (share <= 0.0)
				continue;
			keeps = BLADE_LEAVES;
			if (wear > 0.0)
				keeps += wear * hash ((guint32) (far / 0.015)) * (gdouble) water[i];
			goes[0] = share * MAX ((gdouble) water[i] - keeps, 0.0);
			goes[1] = share * (gdouble) snow[i];
			/* wet dirt goes, dry dirt smears */
			goes[2] = share * (gdouble) dirt[i] * (water[i] > 0.01f ? 0.85 : 0.1);
			goes[3] = share * (gdouble) spirit[i] * (water[i] > 0.0f ? goes[0] / (gdouble) water[i] : 1.0);
			layers[0] = water;
			layers[1] = snow;
			layers[2] = dirt;
			layers[3] = spirit;
			/* to the cell before the blade, as far out as this one */
			next = find_cell (self, pivot_x + far * b[0] - way * 1.05 * edge * b[1], pivot_y + far * b[1] + way * 1.05 * edge * b[0]);
			for (k = 0; k < 4; k++)
			{
				layers[k][i] -= (gfloat) goes[k];
				if (next >= 0)
					layers[k][next] += (gfloat) goes[k];
				else if (k < 2)
					self->lost += goes[k] * area;
			}
			pushed += (goes[0] + goes[1]) * area;
		}
	self->revision++;
	return pushed;
}

gdouble
lrg_glass_pane_get_hold (LrgGlassPane *self,
                         gdouble       pivot_x,
                         gdouble       pivot_y,
                         gdouble       inner,
                         gdouble       outer,
                         gdouble       angle,
                         gdouble       ahead)
{
	gdouble step, far, way[2], side, heavy = 0.0, frozen = 0.0;
	guint   n = 0;

	g_return_val_if_fail (LRG_IS_GLASS_PANE (self), 0.0);

	if (!(fabs (angle) < 1000.0) || !(inner >= 0.0 && outer > inner && outer < 100.0) || !(fabs (pivot_x) < 100.0 && fabs (pivot_y) < 100.0) || !isfinite (ahead))
		return 0.0;
	step = 0.5 * (self->across + self->up);
	way[0] = lrg_det_cos (angle);
	way[1] = lrg_det_sin (angle);
	side = ahead > 0.0 ? step : ahead < 0.0 ? -step : 0.0;
	for (far = inner + 0.5 * step; far < outer; far += step)
	{
		const gdouble x = pivot_x + far * way[0], y = pivot_y + far * way[1];
		const gint    under = find_cell (self, x, y);
		const gint    before = side != 0.0 ? find_cell (self, x - side * way[1], y + side * way[0]) : under;

		n++;
		if (before >= 0)
			heavy += (gdouble) self->is[LRG_GLASS_LAYER_SNOW][before];
		if (under >= 0 && side == 0.0)
			frozen += (gdouble) self->is[LRG_GLASS_LAYER_ICE][under] + 0.2 * (gdouble) self->is[LRG_GLASS_LAYER_FROST][under];
	}
	if (n == 0)
		return 0.0;
	/* a motor pushes some 8 cm of fresh snow; a glaze of 0.3 mm holds a blade; guesses */
	return MAX (heavy / (n * 0.08 * SNOW_DENSE), frozen / (n * 0.3));
}

void
lrg_glass_pane_clean (LrgGlassPane *self)
{
	guint i;

	g_return_if_fail (LRG_IS_GLASS_PANE (self));

	for (i = 0; i < LRG_GLASS_LAYER_LAST; i++)
	{
		if (is_water (i))
			self->lost += lrg_glass_pane_get_total (self, i);
		memset (self->is[i], 0, self->n * sizeof *self->is[i]);
	}
	self->revision++;
}

/* ==========================================================================
 * What it is like
 * ========================================================================== */

gdouble
lrg_glass_pane_get_at (LrgGlassPane  *self,
                       LrgGlassLayer  layer,
                       gdouble        x,
                       gdouble        y)
{
	gint i;

	g_return_val_if_fail (LRG_IS_GLASS_PANE (self), 0.0);
	g_return_val_if_fail ((guint) layer < LRG_GLASS_LAYER_LAST, 0.0);

	i = find_cell (self, x, y);
	return i >= 0 ? (gdouble) self->is[layer][i] : 0.0;
}

gdouble
lrg_glass_pane_get_temperature_at (LrgGlassPane *self,
                                   gdouble       x,
                                   gdouble       y)
{
	gint i;

	g_return_val_if_fail (LRG_IS_GLASS_PANE (self), 0.0);

	i = find_cell (self, x, y);
	return i >= 0 ? (gdouble) self->heat[i] + HUMID_ZERO : 0.0;
}

gdouble
lrg_glass_pane_get_clearness_at (LrgGlassPane *self,
                                 gdouble       x,
                                 gdouble       y)
{
	gint i;

	g_return_val_if_fail (LRG_IS_GLASS_PANE (self), 1.0);

	i = find_cell (self, x, y);
	return i >= 0 ? see_through (self, (guint) i) : 1.0;
}

gdouble
lrg_glass_pane_get_total (LrgGlassPane  *self,
                          LrgGlassLayer  layer)
{
	gdouble all = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_GLASS_PANE (self), 0.0);
	g_return_val_if_fail ((guint) layer < LRG_GLASS_LAYER_LAST, 0.0);

	for (i = 0; i < self->n; i++)
		all += (gdouble) self->is[layer][i];
	return all * self->across * self->up;
}

gdouble
lrg_glass_pane_get_area (LrgGlassPane *self)
{
	guint i, n = 0;

	g_return_val_if_fail (LRG_IS_GLASS_PANE (self), 0.0);

	for (i = 0; i < self->n; i++)
		n += self->inside[i];
	return n * self->across * self->up;
}

void
lrg_glass_pane_get_flows (LrgGlassPane *self,
                          gdouble      *gained,
                          gdouble      *lost)
{
	g_return_if_fail (LRG_IS_GLASS_PANE (self));

	if (gained != NULL)
		*gained = self->gained;
	if (lost != NULL)
		*lost = self->lost;
}

void
lrg_glass_pane_read (LrgGlassPane   *self,
                     LrgGlassOutput *out)
{
	g_return_if_fail (LRG_IS_GLASS_PANE (self));
	g_return_if_fail (out != NULL);

	look (self);
	*out = self->did;
}

guint
lrg_glass_pane_get_revision (LrgGlassPane *self)
{
	g_return_val_if_fail (LRG_IS_GLASS_PANE (self), 0);

	return self->revision;
}

void
_lrg_glass_pane_get_cell (LrgGlassPane *self,
                          gdouble      *across,
                          gdouble      *up)
{
	*across = self->across;
	*up = self->up;
}

void
_lrg_glass_pane_fill_picture (LrgGlassPane *self,
                              guint8       *first,
                              guint8       *second)
{
	static const LrgGlassLayer order[8] = { LRG_GLASS_LAYER_FOG, LRG_GLASS_LAYER_FROST_INSIDE, LRG_GLASS_LAYER_WATER, LRG_GLASS_LAYER_FROST,
	                                        LRG_GLASS_LAYER_ICE, LRG_GLASS_LAYER_SNOW, LRG_GLASS_LAYER_DIRT, LRG_GLASS_LAYER_LAST };
	const guint                columns = self->spec.columns;
	guint                      i, k;

	for (i = 0; i < self->n; i++)
	{
		guint at = i;

		/* beside the pane as at its edge, or the edge would look clean */
		if (!self->inside[i])
		{
			const guint row = i / columns;
			guint       column = i % columns;

			while (column > 0 && column < columns - 1 && !self->inside[row * columns + column])
				column = column < columns / 2 ? column + 1 : column - 1;
			if (column == 0 || column == columns - 1)
				for (column = i % columns; column != columns / 2 && !self->inside[row * columns + column];)
					column = column < columns / 2 ? column + 1 : column - 1;
			at = row * columns + column;
		}
		for (k = 0; k < 8; k++)
		{
			guint8       *to = (k < 4 ? first : second) + i * 4 + k % 4;
			const gdouble is = order[k] < LRG_GLASS_LAYER_LAST ? (gdouble) self->is[order[k]][at] : 0.0;

			*to = (guint8) (255.0 * is / (is + (order[k] < LRG_GLASS_LAYER_LAST ? halves[order[k]] : 1.0)) + 0.5);
		}
	}
}

/* ==========================================================================
 * State
 * ========================================================================== */

static const gchar *
lrg_glass_pane_get_state_id (LrgSimStateful *stateful)
{
	return "glass-pane";
}

#define NUMBERS 9

static void
list_numbers (LrgGlassSpec  *spec,
              gdouble      **out)
{
	out[0] = &spec->width;
	out[1] = &spec->height;
	out[2] = &spec->top;
	out[3] = &spec->thickness;
	out[4] = &spec->tilt;
	out[5] = &spec->view_x;
	out[6] = &spec->view_y;
	out[7] = &spec->view_width;
	out[8] = &spec->view_height;
}

static void
lrg_glass_pane_save_state (LrgSimStateful *stateful,
                           LrgStateBuffer *buffer)
{
	LrgGlassPane *self = LRG_GLASS_PANE (stateful);
	gdouble      *numbers[NUMBERS];
	guint         i, k;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->spec.columns);
	lrg_state_buffer_write_uint32 (buffer, self->spec.rows);
	lrg_state_buffer_write_uint32 (buffer, self->spec.vents);
	lrg_state_buffer_write_uint32 (buffer, self->spec.wires);
	list_numbers (&self->spec, numbers);
	for (i = 0; i < NUMBERS; i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
	lrg_state_buffer_write_double (buffer, self->owed);
	lrg_state_buffer_write_double (buffer, self->gained);
	lrg_state_buffer_write_double (buffer, self->lost);
	for (i = 0; i < self->n; i++)
		if (self->inside[i])
			lrg_state_buffer_write_float (buffer, self->heat[i]);
	for (k = 0; k < LRG_GLASS_LAYER_LAST; k++)
	{
		gboolean any = FALSE;

		for (i = 0; i < self->n && !any; i++)
			any = self->is[k][i] != 0.0f;
		/* a layer that is not there takes one byte */
		lrg_state_buffer_write_boolean (buffer, any);
		for (i = 0; i < self->n && any; i++)
			if (self->inside[i])
				lrg_state_buffer_write_float (buffer, self->is[k][i]);
	}
}

static gboolean
lrg_glass_pane_load_state (LrgSimStateful  *stateful,
                           LrgStateBuffer  *buffer,
                           GError         **error)
{
	LrgGlassPane            *self = LRG_GLASS_PANE (stateful);
	g_autoptr(LrgGlassPane)  next = NULL;
	const guint32            version = lrg_state_buffer_read_uint32 (buffer);
	LrgGlassSpec             spec;
	gdouble                 *numbers[NUMBERS], *mine[NUMBERS];
	gdouble                  owed, gained, lost;
	gboolean                 good;
	guint                    i, k;

	memset (&spec, 0, sizeof spec);
	spec.columns = lrg_state_buffer_read_uint32 (buffer);
	spec.rows = lrg_state_buffer_read_uint32 (buffer);
	spec.vents = lrg_state_buffer_read_uint32 (buffer);
	spec.wires = lrg_state_buffer_read_uint32 (buffer);
	list_numbers (&spec, numbers);
	for (i = 0; i < NUMBERS; i++)
		*numbers[i] = lrg_state_buffer_read_double (buffer);
	owed = lrg_state_buffer_read_double (buffer);
	gained = lrg_state_buffer_read_double (buffer);
	lost = lrg_state_buffer_read_double (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	good = version == STATE_VERSION && find_wrong (&spec) == NULL && owed >= 0.0 && owed <= 1.0 && fabs (gained) <= 1e9 && fabs (lost) <= 1e9;
	if (good)
	{
		next = g_object_new (LRG_TYPE_GLASS_PANE, NULL);
		make_cells (next, &spec);
		for (i = 0; i < next->n; i++)
		{
			if (next->inside[i])
				next->heat[i] = lrg_state_buffer_read_float (buffer);
			good = good && next->heat[i] >= -175.0f && next->heat[i] <= 330.0f;
		}
		for (k = 0; k < LRG_GLASS_LAYER_LAST; k++)
		{
			const gboolean any = lrg_state_buffer_read_boolean (buffer);

			for (i = 0; i < next->n && any; i++)
				if (next->inside[i])
				{
					next->is[k][i] = lrg_state_buffer_read_float (buffer);
					good = good && next->is[k][i] >= -1.0f && next->is[k][i] <= 1e5f;
				}
		}
		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
	}
	if (!good)
	{
		g_set_error (error, LRG_GLASS_ERROR, LRG_GLASS_ERROR_STATE, "The state of a pane is damaged, or of version %u and not %u", version, STATE_VERSION);
		return FALSE;
	}
	if (memcmp (&spec, &self->spec, sizeof spec) != 0)
		make_cells (self, &spec);
	list_numbers (&self->spec, mine);
	memcpy (self->heat, next->heat, self->n * sizeof *self->heat);
	for (k = 0; k < LRG_GLASS_LAYER_LAST; k++)
		memcpy (self->is[k], next->is[k], self->n * sizeof *self->is[k]);
	self->owed = owed;
	self->gained = gained;
	self->lost = lost;
	self->revision++;
	return TRUE;
}

static void
lrg_glass_pane_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_glass_pane_get_state_id;
	iface->save_state = lrg_glass_pane_save_state;
	iface->load_state = lrg_glass_pane_load_state;
}
