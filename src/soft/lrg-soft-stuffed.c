/* lrg-soft-stuffed.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A cover with something in it, as a soft body: each cube of the cage holds so much of each
 * filling, one upon the other, and pushes back by their curves (lrg-soft-filling.c) instead of
 * one stiffness.  The cover is a net of threads between the outer corners that only pull.
 * Loose filling moves from cube to cube where it is pressed, and out through a hole.
 */

#include "config.h"

#include "../core/lrg-detmath-private.h"
#include "lrg-soft-private.h"

/* ==== guesses ==== */

#define SHAPE_FOAM    (2.0)       /* how stiff its shape is by the slope of the curve: fitted to one foam of two */
#define SHAPE_FIBRES  (0.5)
#define SHAPE_SPRINGS (0.25)      /* what wire and felt between springs hand on */
#define STIFFENS      (0.03)      /* s: so that it does not follow every tremble */
#define EMPTY_FIRM    (200.0)     /* Pa: air and cloth that lies in folds */
#define WANDERS       (0.3)       /* s in which loose filling evens out */
#define GRIPS         (0.5)       /* it moves once one side has so much more than the other, by both */
#define STREAMS       (0.4)       /* m/s through a hole at 200 Pa */
#define OPENS         (0.25)      /* how wide a slit gapes, by its length */
#define WIDEST        (0.05)      /* m */
#define SHAKEN_OUT    (0.3)       /* of what is in it, by a slit as long as its cover is wide, each time */
#define TEARS_AT      (1.5)       /* m/s */
#define COVER_FIRM    (10.0)      /* a thread of the cover is at most so many times as firm as a cube */
#define RUBS          (0.005)     /* s: what a thread that is stretched loses */
#define TOUCHES       (0.6)       /* a strain from where walls touch each other: a corner of the curve */
/* What presses a full pillow in one place presses all that is in it, for its cover cannot
 * stretch: it bears so many times what the filling below does alone.  Fitted to a pillow of
 * down (US 7 682 693, example C); feathers, polyester and another pillow are held against it. */
#define HANDS_ON      (2.5f)
/* Pa s: viscosity of air x way^2 / permeability.  Davies' law for mats of fibres has 4e-10 m2 at
 * 1 % of threads of 5 um, which is 100 to 500 over 5 to 10 cm; open foam has some 1e-9 m2.
 * Orders of size, so guesses; with 500 and more the cubes give way sideways instead. */
#define AIR_IN_FIBRES (200.0)
#define AIR_IN_FOAM   (45.0)
#define GASPS         (1.0)       /* s: a shaken pillow is full of air again after so long */
#define NEWS          (0.01)      /* of loft: the curve is drawn again */

/* ==== laying it out ==== */

static void
clear_layout (SoftStuffed *in)
{
	g_clear_pointer (&in->first, g_free);
	g_clear_pointer (&in->parts, g_free);
	g_clear_pointer (&in->table, g_free);
	g_clear_pointer (&in->soft, g_free);
	g_clear_pointer (&in->way, g_free);
	g_clear_pointer (&in->last, g_free);
	g_clear_pointer (&in->loss, g_free);
	g_clear_pointer (&in->slow, g_free);
	g_clear_pointer (&in->time, g_free);
	g_clear_pointer (&in->push, g_free);
	g_clear_pointer (&in->rest, g_free);
	g_clear_pointer (&in->sunk, g_free);
	g_clear_pointer (&in->brace, g_free);
	g_clear_pointer (&in->least, g_free);
	g_clear_pointer (&in->shape, g_free);
	g_clear_pointer (&in->air, g_free);
	g_clear_pointer (&in->beside, g_free);
	g_clear_pointer (&in->spring_sum, g_free);
	g_ptr_array_set_size (in->springs, 0);
	in->n_parts = 0;
	in->n_beside = 0;
}

void
_lrg_soft_stuffed_free (SoftStuffed *in)
{
	if (in == NULL)
		return;
	clear_layout (in);
	g_ptr_array_unref (in->fillings);
	g_ptr_array_unref (in->springs);
	g_array_unref (in->heights);
	g_array_unref (in->asked);
	g_array_unref (in->rooms);
	g_array_unref (in->holes);
	g_clear_pointer (&in->cover, lrg_stuff_free);
	g_free (in->links);
	g_free (in->cover_mass);
	g_free (in);
}

static SoftStuffed *
ensure (LrgSoftBody *self)
{
	SoftStuffed *in = self->stuffed;

	if (in != NULL)
		return in;
	in = self->stuffed = g_new0 (SoftStuffed, 1);
	in->fillings = g_ptr_array_new_with_free_func (g_object_unref);
	in->springs = g_ptr_array_new_with_free_func (g_object_unref);
	in->heights = g_array_new (FALSE, FALSE, sizeof (gdouble));
	in->asked = g_array_new (FALSE, FALSE, sizeof (gdouble));
	in->rooms = g_array_new (FALSE, FALSE, sizeof (gdouble));
	in->holes = g_array_new (FALSE, FALSE, sizeof (SoftHole));
	return in;
}

/* a corner of the mesh as it was made */
static void
find_rest (const LrgSoftBody *self,
           guint              vertex,
           gdouble           *out)
{
	guint c, k;

	out[0] = out[1] = out[2] = 0.0;
	for (c = 0; c < 8; c++)
		for (k = 0; k < 3; k++)
			out[k] += self->shares[8 * vertex + c] * self->rest[3 * self->cells[8 * self->in_cell[vertex] + c] + k];
}

static void
find_bounds (const LrgSoftBody *self,
             gdouble           *low,
             gdouble           *high)
{
	guint i, k;

	for (k = 0; k < 3; k++)
	{
		low[k] = G_MAXDOUBLE;
		high[k] = -G_MAXDOUBLE;
	}
	for (i = 0; i < self->n_vertices; i++)
	{
		gdouble p[3];

		find_rest (self, i, p);
		for (k = 0; k < 3; k++)
		{
			low[k] = MIN (low[k], p[k]);
			high[k] = MAX (high[k], p[k]);
		}
	}
}

/* which cube of the grid a cell is */
static void
find_grid (const LrgSoftBody *self,
           guint              cell,
           gint              *out)
{
	guint k;

	for (k = 0; k < 3; k++)
		out[k] = (gint) floor ((self->rest[3 * self->cells[8 * cell] + k] - self->low_rest[k]) / self->size + 0.5);
}

static gint
cell_of (const LrgSoftBody *self,
         gint               x,
         gint               y,
         gint               z)
{
	if (x < 0 || y < 0 || z < 0 || x >= self->cage[0] || y >= self->cage[1] || z >= self->cage[2])
		return -1;
	return self->cell_at[x + self->cage[0] * (y + self->cage[1] * z)];
}

/* the law of a part: that of its filling, or of the spring that stands there */
static void
law_of (const LrgSoftBody *self,
        const SoftPart    *part,
        SoftStuffing      *out)
{
	const SoftStuffed *in = self->stuffed;

	*out = *_lrg_soft_filling_look (g_ptr_array_index (in->fillings, part->layer));
	if (out->kind == LRG_SOFT_FILLING_SPRINGS)
	{
		out->spring = g_ptr_array_index (in->springs, part->spring);
		out->length = g_array_index (in->heights, gdouble, part->layer);
		out->many = part->mass;      /* by m2: see lay_out() */
	}
}

static gdouble
density_of (const SoftStuffing *law,
            const SoftPart     *part)
{
	return law->kind == LRG_SOFT_FILLING_FIBRES ? part->mass / part->room : 0.0;
}

/* What the cover holds in when nothing presses: as if all of the filling lay evenly in the
 * shape as it was made, as flat as it is on the whole.  Cloth is as good as inextensible, so
 * that the shape is that which it was made with, and only what is more than this is felt. */
static gdouble
find_rest_push (LrgSoftBody *self,
                guint        cell)
{
	SoftStuffed *in = self->stuffed;
	const guint  n = in->first[cell + 1u] - in->first[cell];
	SoftPart     even[16];
	gdouble      low = 0.0, high = 1e6;
	guint        i, j;

	for (j = 0; j < n; j++)
	{
		LrgSoftFilling *filling;

		even[j] = in->parts[in->first[cell] + j];
		filling = g_ptr_array_index (in->fillings, even[j].layer);
		if (lrg_soft_filling_get_kind (filling) == LRG_SOFT_FILLING_SPRINGS)
			continue;
		even[j].mass = _lrg_soft_filling_dry (filling) * even[j].room / g_array_index (in->rooms, gdouble, even[j].layer);
		even[j].use = *_lrg_soft_filling_use (filling);
	}
	if (n == 1u)
	{
		SoftStuffing law;

		law_of (self, &even[0], &law);
		return even[0].mass > 0.0 ? MAX (_lrg_soft_stuffing_ask (&law, &even[0].use, density_of (&law, &even[0]), 0.0, NULL), 0.0) : 0.0;
	}
	/* one upon the other: the push at which their strains add up to nothing */
	for (i = 0; n > 1u && i < 20; i++)
	{
		const gdouble push = i < 6 ? 0.5 * (low + high) * 0.02 + 0.98 * low : 0.5 * (low + high);
		gdouble       sum = 0.0;

		for (j = 0; j < n; j++)
		{
			SoftStuffing law;

			law_of (self, &even[j], &law);
			sum += even[j].share * (even[j].mass > 0.0 ? _lrg_soft_stuffing_find (&law, &even[j].use, density_of (&law, &even[j]), push) : 0.5);
		}
		if (sum < 0.0)
			low = push;
		else
			high = push;
	}
	return low > 0.0 ? 0.5 * (low + high) : 0.0;
}

/* the curve of a cube: what lies one upon the other bears the same push, and their strains
 * add up by how high each is */
static void
draw_curve (LrgSoftBody *self,
            guint        cell)
{
	SoftStuffed *in = self->stuffed;
	SoftPart    *parts = in->parts + in->first[cell];
	const guint  n = in->first[cell + 1u] - in->first[cell];
	gfloat      *table = in->table + SOFT_TABLE * cell;
	gdouble      least = G_MAXDOUBLE, shape = 0.0;
	guint        i, j;

	in->rest[cell] = find_rest_push (self, cell);
	in->loss[cell] = in->slow[cell] = in->time[cell] = in->air[cell] = 0.0;
	for (i = 0; i < SOFT_TABLE; i++)
	{
		const gdouble strain = SOFT_TABLE_LOW + SOFT_TABLE_STEP * i;

		/* so that nothing is turned inside out */
		table[i] = (gfloat) (EMPTY_FIRM * (0.02 * strain + 100.0 * MAX (strain - 0.8, 0.0)));
	}
	for (j = 0; j < n; j++)
	{
		SoftStuffing law;

		law_of (self, &parts[j], &law);
		/* what comes back late is lost by that already */
		in->loss[cell] += parts[j].share * MAX (law.loss - law.slow, 0.0);
		in->slow[cell] += parts[j].share * law.slow;
		in->time[cell] += parts[j].share * law.time * (1.0 - law.slow);
		shape += parts[j].share * (law.kind == LRG_SOFT_FILLING_FOAM ? SHAPE_FOAM : law.kind == LRG_SOFT_FILLING_FIBRES ? SHAPE_FIBRES : SHAPE_SPRINGS);
		in->air[cell] += parts[j].share * (law.kind == LRG_SOFT_FILLING_FIBRES ? AIR_IN_FIBRES : law.kind == LRG_SOFT_FILLING_FOAM ? AIR_IN_FOAM : 0.0);
		parts[j].built = parts[j].use;
		parts[j].built_mass = parts[j].mass;
	}
	if (n == 1u && parts[0].mass > 0.0)
	{
		SoftStuffing  law;
		const gdouble density = (law_of (self, &parts[0], &law), density_of (&law, &parts[0]));

		for (i = 0; i < SOFT_TABLE; i++)
			table[i] += (gfloat) _lrg_soft_stuffing_ask (&law, &parts[0].use, density, SOFT_TABLE_LOW + SOFT_TABLE_STEP * i, NULL);
	}
	else if (n > 1u)
	{
		/* strains by push, and that turned round */
		gdouble before[2] = { 0.0, 0.0 };
		guint   at = 0;

		for (i = 0; i < 40 && at < SOFT_TABLE; i++)
		{
			const gdouble push = i == 0 ? 0.0 : 2.0 * lrg_det_pow (1.5, i - 1.0);
			gdouble       sum = 0.0;

			for (j = 0; j < n; j++)
			{
				SoftStuffing law;

				law_of (self, &parts[j], &law);
				sum += parts[j].share * (parts[j].mass > 0.0 ? _lrg_soft_stuffing_find (&law, &parts[j].use, density_of (&law, &parts[j]), push) : MIN (push / 100.0, 0.95));
			}
			while (at < SOFT_TABLE && SOFT_TABLE_LOW + SOFT_TABLE_STEP * at <= sum)
			{
				const gdouble strain = SOFT_TABLE_LOW + SOFT_TABLE_STEP * at;

				if (i > 0)
					table[at] += (gfloat) (before[1] + (push - before[1]) * (strain - before[0]) / MAX (sum - before[0], 1e-9));
				at++;
			}
			before[0] = sum;
			before[1] = push;
		}
		for (; at < SOFT_TABLE; at++)
			table[at] = at > 1u ? 3.0f * table[at - 1u] : 0.0f;
	}
	/* what lies loose in its cover sinks together by its own weight, until it bears itself */
	for (i = 6; i + 1u < SOFT_TABLE && table[i] < 2.0f + (gfloat) (EMPTY_FIRM * 0.01); i++)
		;
	in->sunk[cell] = i > 6 && in->fillings->len == 1u && _lrg_soft_filling_look (g_ptr_array_index (in->fillings, 0))->kind == LRG_SOFT_FILLING_FIBRES ? MIN (SOFT_TABLE_LOW + SOFT_TABLE_STEP * i, 0.8) : 0.0;
	/* from flat to pressed by 0.7: the least it grows */
	for (i = 6; i < 20; i++)
		least = MIN (least, (table[i + 1u] - table[i]) / SOFT_TABLE_STEP);
	in->shape[cell] = shape;
	in->least[cell] = MAX (shape * least, 0.02 * EMPTY_FIRM);
	in->soft[cell] = MAX (in->soft[cell], in->least[cell]);
	for (i = 0; i < SOFT_TABLE; i++)
		table[i] = (table[i] - (gfloat) in->rest[cell]) * (in->cover != NULL && in->fillings->len == 1u && in->rest[cell] > 0.0 ? HANDS_ON : 1.0f);
	for (i = 0; i < SOFT_TABLE; i++)
		if (!isfinite (table[i]))
			table[i] = 1e9f;
}

gdouble
_lrg_soft_stuffed_turn (const SoftStuffed *in,
                        guint              cell,
                        gdouble            pressed)
{
	return CLAMP (in->way[cell] + (pressed - in->last[cell]) / (SOFT_TURNS_IN * MAX (1.0 - in->last[cell], 0.05)), -1.0, 1.0);
}

static gdouble
read_curve (const SoftStuffed *in,
            guint              cell,
            gdouble            strain,
            gdouble           *out_slope)
{
	const gfloat *table = in->table + SOFT_TABLE * cell;
	const guint   i = (guint) CLAMP ((strain - SOFT_TABLE_LOW) / SOFT_TABLE_STEP, 0.0, SOFT_TABLE - 1.001);

	*out_slope = ((gdouble) table[i + 1u] - table[i]) / SOFT_TABLE_STEP;
	return table[i] + *out_slope * (strain - SOFT_TABLE_LOW - SOFT_TABLE_STEP * i);
}

gdouble
_lrg_soft_stuffed_ask (const SoftStuffed *in,
                       guint              cell,
                       gdouble            strain,
                       gdouble            pressed,
                       gdouble           *out_slope)
{
	const gdouble way = _lrg_soft_stuffed_turn (in, cell, pressed);
	gdouble       slope, ease;
	gdouble       push = read_curve (in, cell, strain, &slope);

	/* However slowly it gave in: once its walls touch there is no more room to give. */
	if (pressed > TOUCHES && pressed > strain)
	{
		const gfloat *table = in->table + SOFT_TABLE * cell;
		gdouble       steep;
		const gdouble hard = read_curve (in, cell, pressed, &steep) - table[(guint) ((TOUCHES - SOFT_TABLE_LOW) / SOFT_TABLE_STEP + 0.5)];

		if (hard > push)
		{
			push = hard;
			slope = steep;
		}
	}
	/* Swollen it pulls at least as much as its shape is stiff, for so much is taken off for the
	 * matrix: with less it would gain by swelling, and burst its cover by itself. */
	if (strain < 0.0)
	{
		if (push > in->soft[cell] * strain)
		{
			push = in->soft[cell] * strain;
			slope = in->soft[cell];
		}
		slope = MAX (slope, in->soft[cell]);
	}
	/* what comes back pushes less; what is stretched beyond its rest does not know that, or
	 * it would gain by each swing */
	if (push <= 0.0)
	{
		*out_slope = slope;
		return push;
	}
	ease = 1.0 - 0.5 * in->loss[cell] * (1.0 - way);
	*out_slope = ease * slope;
	/* At rest it is at a corner: soft one way and hard the other.  Taken for hard until it goes
	 * on in earnest it comes to rest there; taken for soft it would be thrown to and fro. */
	if (fabs (way) < 1.0 || fabs (pressed - in->last[cell]) < 2e-3)
		*out_slope += (fabs (way) < 1.0 ? 1.0 : 1.0 - fabs (pressed - in->last[cell]) / 2e-3) * push * 0.5 * in->loss[cell] / (SOFT_TURNS_IN * MAX (1.0 - in->last[cell], 0.05));
	return ease * push;
}

/* What is pressed together holds its shape better: fibres that lie closer hold each other. */
void
_lrg_soft_stuffed_stiffen (LrgSoftBody *self,
                           guint        cell,
                           gdouble      strain,
                           gdouble      dt)
{
	SoftStuffed  *in = self->stuffed;
	const gfloat *table = in->table + SOFT_TABLE * cell;
	const guint   i = (guint) CLAMP ((strain - SOFT_TABLE_LOW) / SOFT_TABLE_STEP, 0.0, SOFT_TABLE - 1.001);
	const gdouble slope = ((gdouble) table[i + 1u] - table[i]) / SOFT_TABLE_STEP;
	/* of foam half as much counts: it has its least already */
	const gdouble goal = MAX (in->least[cell], MIN (in->shape[cell], 1.0) * slope);

	/* slowly up and at once down, or it would give back more than it took */
	in->soft[cell] += (goal - in->soft[cell]) * (goal < in->soft[cell] ? 1.0 : MIN (dt / STIFFENS, 1.0));
	self->fill[cell] = (gfloat) (in->soft[cell] / self->numbers.stiffness * MAX (self->solid[cell], 0.02f));
}

static void weave (LrgSoftBody *self);

static void
lay_out (LrgSoftBody *self)
{
	SoftStuffed          *in = self->stuffed;
	g_autoptr(GArray)     parts = g_array_new (FALSE, TRUE, sizeof (SoftPart));
	g_autoptr(GArray)     beside = g_array_new (FALSE, FALSE, sizeof (guint));
	const guint           n_layers = in->fillings->len;
	g_autofree gdouble   *edges = g_new0 (gdouble, n_layers + 1u);
	g_autofree gdouble   *rooms = g_new0 (gdouble, n_layers + 1u);
	g_autofree guint     *across = g_new0 (guint, 3u * (n_layers + 1u));
	const gdouble         cube = lrg_det_cube (self->size);
	gdouble               low[3], high[3];
	gdouble               said = 0.0;
	guint                 open = 0, c, i, k;

	clear_layout (in);
	find_bounds (self, low, high);
	/* how high each layer is: those that did not say share what is left */
	for (i = 0; i < n_layers; i++)
	{
		said += g_array_index (in->asked, gdouble, i);
		open += g_array_index (in->asked, gdouble, i) <= 0.0;
	}
	g_array_set_size (in->rooms, 0);
	edges[0] = low[1];
	for (i = 0; i < n_layers; i++)
	{
		gdouble own = g_array_index (in->asked, gdouble, i);

		if (own <= 0.0)
			own = MAX (high[1] - low[1] - said, 0.05 * (high[1] - low[1])) / open;
		else if (open == 0 || said > 0.9501 * (high[1] - low[1]))
			own *= (high[1] - low[1]) * (open == 0 ? 1.0 : 0.95) / said;
		edges[i + 1u] = edges[i] + own;
		rooms[i] = 0.0;
	}
	in->first = g_new (guint, self->n_cells + 1u);
	in->table = g_new0 (gfloat, SOFT_TABLE * self->n_cells);
	in->soft = g_new0 (gdouble, self->n_cells);
	in->way = g_new0 (gdouble, self->n_cells);
	in->last = g_new0 (gdouble, self->n_cells);
	in->loss = g_new0 (gdouble, self->n_cells);
	in->slow = g_new0 (gdouble, self->n_cells);
	in->time = g_new0 (gdouble, self->n_cells);
	in->push = g_new0 (gfloat, self->n_cells);
	in->rest = g_new0 (gdouble, self->n_cells);
	in->sunk = g_new0 (gdouble, self->n_cells);
	in->brace = g_new0 (gfloat, self->n_cells);
	in->least = g_new0 (gdouble, self->n_cells);
	in->shape = g_new0 (gdouble, self->n_cells);
	in->air = g_new0 (gdouble, self->n_cells);
	/* springs stand in rows, as evenly as their number lets them */
	for (i = 0; i < n_layers; i++)
	{
		LrgSoftFilling     *filling = g_ptr_array_index (in->fillings, i);
		const SoftStuffing *law = _lrg_soft_filling_look (filling);
		guint               s;

		across[3 * i + 2u] = in->springs->len;
		if (law->kind != LRG_SOFT_FILLING_SPRINGS)
			continue;
		across[3 * i] = MAX ((guint) (sqrt (law->n * (high[0] - low[0]) / (high[2] - low[2])) + 0.5), 1u);
		across[3 * i + 1u] = MAX ((guint) ((gdouble) law->n / across[3 * i] + 0.5), 1u);
		for (s = 0; s < across[3 * i] * across[3 * i + 1u]; s++)
			g_ptr_array_add (in->springs, _lrg_soft_filling_make_spring (filling));
	}
	for (c = 0; c < self->n_cells; c++)
	{
		const gdouble *x = self->rest + 3 * self->cells[8 * c];
		const gdouble  from = MAX (x[1], low[1]), to = MIN (x[1] + self->size, high[1]);
		gint           at[3];

		in->first[c] = parts->len;
		in->way[c] = 1.0;
		for (i = 0; i < n_layers; i++)
		{
			const gdouble own = MIN (to, edges[i + 1u]) - MAX (from, edges[i]);
			SoftPart      part = { 0 };

			if (own <= 0.02 * self->size && !(n_layers == 1u && own > 0.0))
				continue;
			part.layer = i;
			part.share = own / MAX (to - from, 1e-9);
			part.room = part.share * MAX (self->solid[c], 0.02f) * cube;
			part.use = *_lrg_soft_filling_use (g_ptr_array_index (in->fillings, i));
			part.use.way = 1.0;
			part.use.last = part.use.slow = 0.0;
			if (across[3 * i] > 0)
			{
				const guint col = (guint) CLAMP ((x[0] + 0.5 * self->size - low[0]) / (high[0] - low[0]) * across[3 * i], 0.0, across[3 * i] - 1.0);
				const guint row = (guint) CLAMP ((x[2] + 0.5 * self->size - low[2]) / (high[2] - low[2]) * across[3 * i + 1u], 0.0, across[3 * i + 1u] - 1.0);

				part.spring = across[3 * i + 2u] + col + across[3 * i] * row;
			}
			rooms[i] += part.room;
			g_array_append_val (parts, part);
		}
		/* thin ones left out: the shares are to be all of it */
		{
			gdouble sum = 0.0;

			for (i = in->first[c]; i < parts->len; i++)
				sum += g_array_index (parts, SoftPart, i).share;
			for (i = in->first[c]; i < parts->len; i++)
				g_array_index (parts, SoftPart, i).share /= sum;
		}
		find_grid (self, c, at);
		for (k = 0; k < 3; k++)
		{
			const gint next = cell_of (self, at[0] + (k == 0), at[1] + (k == 1u), at[2] + (k == 2u));

			if (next >= 0)
			{
				const guint pair[2] = { c, (guint) next };

				g_array_append_vals (beside, pair, 2);
			}
		}
	}
	in->first[self->n_cells] = parts->len;
	g_array_append_vals (in->rooms, rooms, n_layers);
	for (i = 0; i < n_layers; i++)
		g_array_index (in->heights, gdouble, i) = edges[i + 1u] - edges[i];
	for (i = 0; i < parts->len; i++)
	{
		SoftPart           *part = &g_array_index (parts, SoftPart, i);
		LrgSoftFilling     *filling = g_ptr_array_index (in->fillings, part->layer);
		const SoftStuffing *law = _lrg_soft_filling_look (filling);

		if (law->kind == LRG_SOFT_FILLING_SPRINGS)
			/* not their mass but how many by m2, which is what counts of them */
			part->mass = law->n * (edges[part->layer + 1u] - edges[part->layer]) / rooms[part->layer];
		else
			part->mass = _lrg_soft_filling_dry (filling) * part->room / rooms[part->layer];
	}
	in->n_parts = parts->len;
	in->parts = g_new0 (SoftPart, MAX (parts->len, 1u));
	if (parts->len > 0)
		memcpy (in->parts, parts->data, parts->len * sizeof (SoftPart));
	in->n_beside = beside->len / 2u;
	in->beside = g_new (guint, MAX (beside->len, 1u));
	if (beside->len > 0)
		memcpy (in->beside, beside->data, beside->len * sizeof (guint));
	in->spring_sum = g_new0 (gdouble, 2u * MAX (in->springs->len, 1u));
	for (c = 0; c < self->n_cells; c++)
		draw_curve (self, c);
	memset (self->set, 0, 6 * self->n_cells * sizeof *self->set);
	self->pace = 0.0;
	if (in->cover != NULL)
		weave (self);
	_lrg_soft_body_refresh (self);
	self->asleep = FALSE;
	self->quiet = 0;
}

/* ==== its cover ==== */

static void
add_link (GArray        *links,
          const gdouble *rest,
          guint          a,
          guint          b,
          gdouble        wide,
          gboolean       seam,
          gdouble       *faces)
{
	SoftLink link = { 0 };
	gdouble  way[3];
	guint    k;

	for (k = 0; k < 3; k++)
		way[k] = rest[3 * a + k] - rest[3 * b + k];
	link.a = a;
	link.b = b;
	link.rest = soft_length (way);
	link.wide = wide;
	link.seam = seam;
	g_array_append_val (links, link);
	faces[a] += wide * link.rest;
	faces[b] += wide * link.rest;
}

static void
weave (LrgSoftBody *self)
{
	SoftStuffed         *in = self->stuffed;
	g_autoptr(GArray)    links = g_array_new (FALSE, TRUE, sizeof (SoftLink));
	g_autofree gdouble  *faces = g_new0 (gdouble, self->n);
	const guint          room[3] = { (guint) self->cage[0] + 1u, (guint) self->cage[1] + 1u, (guint) self->cage[2] + 1u };
	g_autofree gint     *at_corner = g_new (gint, (gsize) room[0] * room[1] * room[2]);
	g_autofree gint     *sheets = g_new (gint, 2 * (gsize) room[0] * room[2] + 2u);
	gdouble              all = 0.0, area = 0.0, heavy;
	guint                i, j, k, s;

	g_clear_pointer (&in->links, g_free);
	g_clear_pointer (&in->cover_mass, g_free);
	in->n_links = 0;
	g_array_set_size (in->holes, 0);
	if (in->cover == NULL)
		return;
	for (i = 0; i < self->n_triangles; i++)
	{
		gdouble p[3][3], a[3], b[3], way[3];

		for (k = 0; k < 3; k++)
			find_rest (self, self->triangles[3 * i + k], p[k]);
		for (k = 0; k < 3; k++)
		{
			a[k] = p[1][k] - p[0][k];
			b[k] = p[2][k] - p[0][k];
		}
		soft_cross (a, b, way);
		area += 0.5 * soft_length (way);
	}
	in->area = area;
	/* Two sheets, one over all columns of corners and one under them, sewn together round their
	 * edge.  Threads along the edges of the cubes would not do: where the cage goes up in steps
	 * they would be longer than the cloth, and it would hang loose. */
	for (i = 0; i < room[0] * room[1] * room[2]; i++)
		at_corner[i] = -1;
	for (i = 0; i < self->n; i++)
	{
		guint g[3];

		for (k = 0; k < 3; k++)
			g[k] = (guint) floor ((self->rest[3 * i + k] - self->low_rest[k]) / self->size + 0.5);
		at_corner[g[0] + room[0] * (g[1] + room[1] * g[2])] = (gint) i;
	}
	for (j = 0; j < room[2]; j++)
		for (i = 0; i < room[0]; i++)
		{
			gint *top = &sheets[2 * (i + room[0] * j)], *low_one = top + 1;

			*top = *low_one = -1;
			for (k = 0; k < room[1]; k++)
			{
				const gint corner = at_corner[i + room[0] * (k + room[1] * j)];

				if (corner < 0)
					continue;
				if (*low_one < 0)
					*low_one = corner;
				*top = corner;
			}
		}
	for (j = 0; j < room[2]; j++)
		for (i = 0; i < room[0]; i++)
		{
			const gint *here = &sheets[2 * (i + room[0] * j)];
			gboolean    rim = i == 0 || j == 0 || i + 1u == room[0] || j + 1u == room[2];

			if (here[0] < 0)
				continue;
			rim = rim || sheets[2 * (i - 1u + room[0] * j)] < 0 || sheets[2 * (i + 1u + room[0] * j)] < 0 || sheets[2 * (i + room[0] * (j - 1u))] < 0 || sheets[2 * (i + room[0] * (j + 1u))] < 0;
			for (s = 0; s < 2; s++)
			{
				if (i + 1u < room[0] && here[2 + s] >= 0)
					add_link (links, self->rest, (guint) here[s], (guint) here[2 + s], self->size, FALSE, faces);
				if (j + 1u < room[2] && here[2 * room[0] + s] >= 0)
					add_link (links, self->rest, (guint) here[s], (guint) here[2 * room[0] + s], self->size, FALSE, faces);
			}
			/* round the edge, from cube to cube: there the two are sewn together */
			for (k = 0; rim && k + 1u < room[1]; k++)
			{
				const gint one = at_corner[i + room[0] * (k + room[1] * j)], other = at_corner[i + room[0] * (k + 1u + room[1] * j)];

				if (one >= 0 && other >= 0)
					add_link (links, self->rest, (guint) one, (guint) other, self->size, TRUE, faces);
				/* and along the sides, between top and bottom */
				if (one < 0 || one == here[0] || one == here[1])
					continue;
				for (s = 0; s < 2; s++)
				{
					const guint to[2] = { i + (s == 0), j + (s == 1u) };
					const gint  next = to[0] < room[0] && to[1] < room[2] ? at_corner[to[0] + room[0] * (k + room[1] * to[1])] : -1;

					if (next >= 0 && (to[0] == 0 || to[1] == 0 || to[0] + 1u == room[0] || to[1] + 1u == room[2]))
						add_link (links, self->rest, (guint) one, (guint) next, self->size, FALSE, faces);
				}
			}
		}
	for (i = 0; i < self->n; i++)
		all += faces[i];
	in->n_links = links->len;
	in->links = g_new (SoftLink, MAX (links->len, 1u));
	memcpy (in->links, links->data, links->len * sizeof (SoftLink));
	for (i = 0; i < in->n_links; i++)
	{
		SoftLink *link = &in->links[i];

		link->cell = -1;
		for (j = 0; j < self->n_cells && link->cell < 0; j++)
		{
			gint one = -1, other = -1;

			for (k = 0; k < 8; k++)
			{
				one = self->cells[8 * j + k] == link->a ? (gint) k : one;
				other = self->cells[8 * j + k] == link->b ? (gint) k : other;
			}
			if (one < 0 || other < 0)
				continue;
			link->cell = (gint) j;
			link->at[0] = (guint8) one;
			link->at[1] = (guint8) other;
		}
	}
	in->cover_mass = g_new0 (gdouble, self->n);
	heavy = area * in->thickness * MAX (lrg_stuff_ask_or (in->cover, "density", 500.0), 1.0);
	for (i = 0; i < self->n && all > 0.0; i++)
		in->cover_mass[i] = heavy * faces[i] / all;
}

/* m2 of it that are open */
static gdouble
find_opening (const SoftHole *hole)
{
	return hole->length * MIN (OPENS * hole->length, WIDEST);
}

/* the threads that a hole goes through: the nearest, until they are as wide as it is long */
static void
cut_links (LrgSoftBody    *self,
           const SoftHole *hole)
{
	SoftStuffed *in = self->stuffed;
	gdouble      left = hole->length;

	while (left > 0.0)
	{
		gdouble   nearest = lrg_det_square (0.6 * hole->length + self->size);
		SoftLink *best = NULL;
		guint     i, k;

		for (i = 0; i < in->n_links; i++)
		{
			SoftLink *link = &in->links[i];
			gdouble   off[3];

			for (k = 0; k < 3; k++)
				off[k] = 0.5 * (self->rest[3 * link->a + k] + self->rest[3 * link->b + k]) - hole->rest[k];
			if (hole->seam && !link->seam)
				off[0] += 2.0 * self->size;
			if (soft_dot (off, off) < nearest && !link->cut)
			{
				nearest = soft_dot (off, off);
				best = link;
			}
		}
		if (best == NULL)
			return;
		best->cut = TRUE;
		left -= best->wide;
	}
}

static void
add_hole (LrgSoftBody   *self,
          const gdouble *rest,
          gdouble        length,
          gboolean       seam)
{
	SoftStuffed *in = self->stuffed;
	SoftHole     hole = { { rest[0], rest[1], rest[2] }, length, seam, 0, 0 };
	gdouble      nearest = G_MAXDOUBLE;
	guint        i, k;

	for (i = 0; i < self->n_vertices; i++)
	{
		gdouble p[3];

		find_rest (self, i, p);
		for (k = 0; k < 3; k++)
			p[k] -= rest[k];
		if (soft_dot (p, p) < nearest)
		{
			nearest = soft_dot (p, p);
			hole.point = i;
			hole.cell = self->in_cell[i];
		}
	}
	g_array_append_val (in->holes, hole);
	in->n_ripped++;
	cut_links (self, &hole);
}

/* N/m that it bears there, whole or beside a slit */
static gdouble
find_strength (LrgSoftBody    *self,
               const SoftLink *link,
               SoftHole      **out_hole)
{
	SoftStuffed  *in = self->stuffed;
	const gdouble cloth = lrg_stuff_ask_or (in->cover, "tensile-strength", 4e7) * in->thickness;
	const gdouble firm = lrg_stuff_ask_or (in->cover, "stiffness", 2e8) * in->thickness;
	const gdouble tears = lrg_stuff_ask_or (in->cover, "tear-strength", NAN);
	gdouble       bears = link->seam && in->seam > 0.0 ? MIN (in->seam, cloth) : cloth;
	guint         i, k;

	*out_hole = NULL;
	for (i = 0; i < in->holes->len; i++)
	{
		SoftHole *hole = &g_array_index (in->holes, SoftHole, i);
		gdouble   off[3];

		for (k = 0; k < 3; k++)
			off[k] = 0.5 * (self->rest[3 * link->a + k] + self->rest[3 * link->b + k]) - hole->rest[k];
		if (soft_length (off) > 0.5 * hole->length + 1.5 * self->size)
			continue;
		*out_hole = hole;
		/* Griffith: N^2 pi a / (E t) is what a metre of tearing sets free, 2 F what it takes */
		if (isfinite (tears))
			bears = MIN (bears, sqrt (4.0 * tears * firm / (G_PI * hole->length)));
	}
	return bears;
}

static void
let_rip (LrgSoftBody *self,
         gdouble      dt)
{
	SoftStuffed *in = self->stuffed;
	SoftLink    *worst = NULL;
	SoftHole    *hole = NULL, *beside;
	gdouble      most = 1.0, hoop = 0.0;
	guint        i, k;

	in->tightest = 0.0;
	for (i = 0; i < self->n_cells; i++)
		hoop += in->rest[i] / self->n_cells;
	/* what it holds in anyway pulls at it by push x radius / 2, with the radius 3 V / A */
	hoop *= 1.5 * self->volume / MAX (in->area, 1e-9);
	for (i = 0; i < in->n_links; i++)
	{
		SoftLink *link = &in->links[i];
		gdouble   tight, by, way[3];

		if (link->cut)
			continue;
		/* as it is stretched where the frame ended: on the way there, from one look at the substep
		 * to the next, a thread may be anywhere, and a pillow that lay still burst its seam */
		for (k = 0; k < 3; k++)
			way[k] = self->x[3 * link->b + k] - self->x[3 * link->a + k];
		link->pull = link->firm * MAX (soft_length (way) - link->rest, 0.0);
		tight = link->pull / link->wide + hoop;
		in->tightest = MAX (in->tightest, tight);
		by = tight / find_strength (self, link, &beside);
		if (by > most)
		{
			most = by;
			worst = link;
			hole = beside;
		}
	}
	if (worst == NULL)
		return;
	if (hole != NULL)
	{
		hole->length += TEARS_AT * dt;
		cut_links (self, &(SoftHole) { { hole->rest[0], hole->rest[1], hole->rest[2] }, TEARS_AT * dt, hole->seam, 0, 0 });
		}
	else
	{
		gdouble middle[3];

		for (k = 0; k < 3; k++)
			middle[k] = 0.5 * (self->rest[3 * worst->a + k] + self->rest[3 * worst->b + k]);
		add_hole (self, middle, worst->wide, worst->seam);
	}
}

void
_lrg_soft_stuffed_assemble_links (LrgSoftBody *self)
{
	SoftStuffed *in = self->stuffed;
	gdouble      firm, rubs;
	guint        i, k, j;

	for (i = 0; i < in->n_links; i++)
	{
		SoftLink *link = &in->links[i];
		gdouble   way[3], size, rate = 0.0;

		link->pull = 0.0;
		if (link->cut)
		{
			link->on = FALSE;
			continue;
		}
		for (k = 0; k < 3; k++)
			way[k] = self->x[3 * link->b + k] - self->x[3 * link->a + k];
		size = soft_length (way);
		/* It may get tight while a substep is solved, and not loose again before the next one:
		 * threads that are both by turns would never settle, and the cover would hum. */
		link->on = size > link->rest || (link->on && !in->fresh);
		if (!link->on)
			continue;
		for (k = 0; k < 3; k++)
			rate += way[k] / size * ((way[k] - (self->xs[3 * link->b + k] - self->xs[3 * link->a + k])) / self->b);
		/* cloth rubs in itself: without that a thread that is tight by turns never comes to rest */
		rubs = RUBS;
		link->pull = self->tame * link->firm * (size - link->rest + rubs * rate);
		link->side = MAX (link->pull, 0.0) / size;
		for (k = 0; k < 3; k++)
		{
			link->way[k] = way[k] / size;
			self->g[3 * link->a + k] -= link->pull * link->way[k];
			self->g[3 * link->b + k] += link->pull * link->way[k];
		}
		link->along = firm = self->tame * link->firm * (1.0 + rubs / self->b);
		for (k = 0; k < 3; k++)
			for (j = 0; j < 3; j++)
			{
				const gdouble h = (firm - link->side) * link->way[k] * link->way[j] + (k == j ? link->side : 0.0);

				/* else it is in the matrix of a cube */
				if (link->cell < 0)
				{
					self->block[9 * link->a + 3 * k + j] += h;
					self->block[9 * link->b + 3 * k + j] += h;
				}
			}
	}
	in->fresh = FALSE;
}

void
_lrg_soft_stuffed_apply_links (const LrgSoftBody *self,
                               const gdouble     *p,
                               gdouble           *out)
{
	const SoftStuffed *in = self->stuffed;
	guint              i, k;

	for (i = 0; i < in->n_links; i++)
	{
		const SoftLink *link = &in->links[i];
		const gdouble  *a = p + 3 * link->a, *b = p + 3 * link->b;
		gdouble         by[3], along;

		/* those are in the matrix of a cube */
		if (!link->on || link->cell >= 0)
			continue;
		for (k = 0; k < 3; k++)
			by[k] = b[k] - a[k];
		along = (link->along - link->side) * soft_dot (by, link->way);
		for (k = 0; k < 3; k++)
		{
			const gdouble h = along * link->way[k] + link->side * by[k];

			out[3 * link->a + k] -= h;
			out[3 * link->b + k] += h;
		}
	}
}

/* ==== numbers ==== */

void
_lrg_soft_stuffed_refresh (LrgSoftBody *self)
{
	SoftStuffed   *in = self->stuffed;
	SoftNumbers   *m = &self->numbers;
	const LrgStuff *stuff = _lrg_soft_thing_look (LRG_SOFT_THING (self))->stuff;
	gdouble        temperature = 293.15, wetness = 0.0, had[2];
	gdouble        firm = EMPTY_FIRM, all = 0.0, least, cloth;
	guint          c, i, k;

	/* as warm and wet as the whole is */
	lrg_stuff_get_state (stuff, &temperature, &wetness, NULL);
	for (i = 0; i < in->fillings->len; i++)
	{
		LrgSoftFilling *filling = g_ptr_array_index (in->fillings, i);

		lrg_stuff_get_state (lrg_soft_filling_get_stuff (filling), &had[0], &had[1], NULL);
		if (fabs (had[0] - temperature) < 0.01 && fabs (had[1] - wetness) < 1e-4)
			continue;
		lrg_soft_filling_set_state (filling, temperature, lrg_soft_filling_get_kind (filling) == LRG_SOFT_FILLING_SPRINGS ? 0.0 : wetness);
		for (c = 0; c < self->n_cells && i + 1u == in->fillings->len; c++)
			draw_curve (self, c);
	}
	memset (self->mass, 0, self->n * sizeof *self->mass);
	for (c = 0; c < self->n_cells; c++)
	{
		gdouble own = 0.0;

		for (i = in->first[c]; i < in->first[c + 1u]; i++)
		{
			const SoftPart *part = &in->parts[i];
			LrgSoftFilling *filling = g_ptr_array_index (in->fillings, part->layer);
			const gdouble   wet = lrg_soft_filling_get_mass (filling);

			if (lrg_soft_filling_get_kind (filling) == LRG_SOFT_FILLING_SPRINGS)
				own += wet * part->mass * part->room / (_lrg_soft_filling_look (filling)->n * g_array_index (in->heights, gdouble, part->layer));
			else if (_lrg_soft_filling_dry (filling) > 0.0)
				own += part->mass * wet / _lrg_soft_filling_dry (filling);
		}
		for (k = 0; k < 8; k++)
			self->mass[self->cells[8 * c + k]] += 0.125 * own;
		for (i = 6; i < 18; i++)
			firm = MAX (firm, (in->table[SOFT_TABLE * c + i + 1u] - in->table[SOFT_TABLE * c + i]) / SOFT_TABLE_STEP);
	}
	for (i = 0; i < self->n && in->cover_mass != NULL; i++)
		self->mass[i] += in->cover_mass[i] * (1.0 + wetness);
	for (i = 0; i < self->n; i++)
		all += self->mass[i];
	all = MAX (all, 1e-4);
	/* a corner amid nothing must not weigh nothing */
	least = 0.02 * all / self->n;
	for (i = 0; i < self->n; i++)
		self->mass[i] = (self->mass[i] * (1.0 - 0.02)) + least;
	m->stiffness = firm;
	m->poisson = 0.0;
	m->shear = 0.5 * firm;
	m->density = MAX (all / MAX (self->volume, 1e-9), 0.1);
	m->wetness = 0.0;
	m->damping = 0.4;
	m->yields = G_MAXDOUBLE;
	m->porosity = 0.0;
	m->strain = G_MAXDOUBLE;
	for (c = 0; c < self->n_cells; c++)
		self->fill[c] = (gfloat) (in->soft[c] / firm * MAX (self->solid[c], 0.02f));
	if (in->cover == NULL)
		return;
	cloth = MIN (lrg_stuff_ask_or (in->cover, "stiffness", 2e8) * in->thickness, COVER_FIRM * firm * self->size);
	for (i = 0; i < in->n_links; i++)
		in->links[i].firm = cloth * in->links[i].wide / in->links[i].rest;
}

gdouble
_lrg_soft_stuffed_measure_energy (LrgSoftBody *self)
{
	const SoftStuffed *in = self->stuffed;
	const gdouble      cube = lrg_det_cube (self->size);
	gdouble            all = 0.0;
	guint              c, i;

	for (c = 0; c < self->n_cells; c++)
	{
		const gdouble to = in->last[c] + self->set[6 * c] + self->set[6 * c + 1] + self->set[6 * c + 2];
		const gdouble step = to / 8.0;
		gdouble       slope, sum = 0.0;

		for (i = 0; i <= 8; i++)
			sum += (i == 0 || i == 8 ? 0.5 : 1.0) * (_lrg_soft_stuffed_ask (in, c, step * i, MIN (step * i, in->last[c]), &slope) - in->soft[c] * step * i);
		all += sum * step * cube * self->solid[c];
	}
	for (i = 0; i < in->n_links; i++)
		all += in->links[i].firm > 0.0 ? 0.5 * in->links[i].pull * in->links[i].pull / in->links[i].firm : 0.0;
	return all;
}

/* ==== once a frame ==== */

static gboolean
is_other (const SoftPart *part)
{
	return fabs (part->use.flat - part->built.flat) > NEWS || fabs (part->use.worn - part->built.worn) > 0.2 * NEWS ||
	       fabs (part->mass - part->built_mass) > 0.02 * MAX (part->mass, part->built_mass);
}

static SoftPart *
find_loose (const SoftStuffed *in,
            guint              cell,
            guint              layer)
{
	guint i;

	for (i = in->first[cell]; i < in->first[cell + 1u]; i++)
		if (in->parts[i].layer == layer)
			return &in->parts[i];
	return NULL;
}

/* loose filling goes where less presses it */
static void
wander (LrgSoftBody *self,
        guint        layer,
        gdouble      dt)
{
	SoftStuffed        *in = self->stuffed;
	const SoftStuffing *law = _lrg_soft_filling_look (g_ptr_array_index (in->fillings, layer));
	/* where it can get out there is room to move in */
	const gdouble       grips = (GRIPS + law->lumps) * (in->holes->len > 0 ? 0.3 : 1.0);
	guint               i;

	for (i = 0; i < in->n_beside; i++)
	{
		const guint   a = in->beside[2 * i], b = in->beside[2 * i + 1u];
		const gdouble pushes = (gdouble) in->push[a] - in->push[b];
		const gdouble both = fabsf (in->push[a]) + fabsf (in->push[b]) + 5.0;
		SoftPart     *from, *to;
		gdouble       much;

		if (fabs (pushes) < grips * both)
			continue;
		from = find_loose (in, pushes > 0.0 ? a : b, layer);
		to = find_loose (in, pushes > 0.0 ? b : a, layer);
		if (from == NULL || to == NULL || from->mass <= 0.0)
			continue;
		much = from->mass * MIN (dt / WANDERS * (fabs (pushes) / both - grips), 0.1);
		/* no more than makes both as dense */
		much = MIN (much, 0.5 * from->mass);
		if (to->mass + much > 0.0)
			to->use.flat += much / (to->mass + much) * (from->use.flat - to->use.flat);
		from->mass -= much;
		to->mass += much;
	}
}

/* whether something came out */
static gboolean
spill (LrgSoftBody *self,
       gdouble      dt)
{
	SoftStuffed *in = self->stuffed;
	gdouble      whole = 0.0;
	gboolean     some = FALSE;
	guint        h, i;

	/* the cover hands on what presses it anywhere: the mean of all counts as well */
	for (i = 0; i < self->n_cells; i++)
		whole += MAX (in->push[i], 0.0) / self->n_cells;
	for (h = 0; h < in->holes->len; h++)
	{
		const SoftHole *hole = &g_array_index (in->holes, SoftHole, h);
		const gdouble   push = MAX (in->push[hole->cell], whole);

		for (i = in->first[hole->cell]; i < in->first[hole->cell + 1u]; i++)
		{
			SoftPart       *part = &in->parts[i];
			LrgSoftFilling *filling = g_ptr_array_index (in->fillings, part->layer);
			gdouble         much;

			if (lrg_soft_filling_get_kind (filling) != LRG_SOFT_FILLING_FIBRES || push < 10.0 || part->mass <= 0.0)
				continue;
			much = part->mass / part->room / MAX (1.0 - in->last[hole->cell], 0.1) * find_opening (hole) * STREAMS * MIN (push / 200.0, 5.0) * dt;
			much = MIN (much, 0.3 * part->mass);
			part->mass -= much;
			some = some || much > 0.0;
			in->spilled += much;
			in->spilled_ever += much;
			in->spilled_hole = h;
			in->spilled_layer = part->layer;
		}
	}
	return some;
}

/* what is in all cubes, for whoever asks the filling itself */
static void
sum_up (LrgSoftBody *self)
{
	SoftStuffed *in = self->stuffed;
	guint        l, i;

	for (l = 0; l < in->fillings->len; l++)
	{
		LrgSoftFilling *filling = g_ptr_array_index (in->fillings, l);
		SoftUse        *use = _lrg_soft_filling_use (filling);
		gdouble         flat = 0.0, worn = 0.0, lumped = 0.0, used = 0.0, all = 0.0;

		if (lrg_soft_filling_get_kind (filling) == LRG_SOFT_FILLING_SPRINGS)
			continue;
		for (i = 0; i < in->n_parts; i++)
			if (in->parts[i].layer == l)
			{
				const SoftPart *part = &in->parts[i];

				all += part->mass;
				flat += part->mass * part->use.flat;
				worn += part->mass * part->use.worn;
				lumped += part->mass * part->use.lumped;
				used += part->mass * part->use.used;
			}
		if (all <= 0.0)
			continue;
		use->flat = flat / all;
		use->worn = worn / all;
		use->lumped = lumped / all;
		use->used = used / all;
	}
}

/* those that stand near are pressed one by one; of far ones only their curve is there */
static void
press_springs (LrgSoftBody *self,
               gdouble      dt)
{
	SoftStuffed *in = self->stuffed;
	guint        c, i;

	memset (in->spring_sum, 0, 2u * in->springs->len * sizeof (gdouble));
	for (c = 0; c < self->n_cells; c++)
		for (i = in->first[c]; i < in->first[c + 1u]; i++)
		{
			SoftPart    *part = &in->parts[i];
			SoftStuffing law;

			law_of (self, part, &law);
			if (law.kind != LRG_SOFT_FILLING_SPRINGS)
				continue;
			in->spring_sum[2 * part->spring] += in->first[c + 1u] - in->first[c] == 1u ? in->last[c] : _lrg_soft_stuffing_find (&law, &part->use, 0.0, in->push[c]);
			in->spring_sum[2 * part->spring + 1u] += 1.0;
		}
	for (c = 0; c < self->n_cells; c++)
		for (i = in->first[c]; i < in->first[c + 1u]; i++)
		{
			SoftPart      *part = &in->parts[i];
			gdouble       *sum = in->spring_sum + 2 * part->spring;
			SoftStuffing   law;
			LrgSoftSpring *spring;
			gdouble        length;

			law_of (self, part, &law);
			if (law.kind != LRG_SOFT_FILLING_SPRINGS)
				continue;
			spring = law.spring;
			if (sum[1] > 0.0)
			{
				(void) lrg_soft_spring_step (spring, law.length * (1.0 - CLAMP (sum[0] / sum[1], -0.2, 0.95)), dt);
				sum[1] = 0.0;
			}
			/* it is shorter, or snapped: that is no part of the curve yet */
			length = lrg_soft_spring_get_snapped (spring) ? 0.0 : lrg_soft_spring_get_length (spring);
			part->use.worn = CLAMP (1.0 - length / law.length, 0.0, 0.95);
		}
}

/* A dent may still be on its way when nothing seems to move any more. */
static gboolean
is_on_its_way (const LrgSoftBody *self)
{
	const SoftStuffed *in = self->stuffed;
	guint              c;

	for (c = 0; c < self->n_cells; c++)
	{
		const gdouble even = self->set[6 * c] + self->set[6 * c + 1] + self->set[6 * c + 2];

		if (in->time[c] > 0.0 && fabs (-in->slow[c] * in->last[c] - even) > 0.01)
			return TRUE;
	}
	return FALSE;
}

void
_lrg_soft_stuffed_end (LrgSoftBody *self,
                       gdouble      dt)
{
	SoftStuffed *in = self->stuffed;
	gboolean     news = FALSE, springs = FALSE;
	guint        c, i;

	if (self->asleep)
	{
		if (is_on_its_way (self))
		{
			self->asleep = FALSE;
			self->quiet = 0;
		}
		return;
	}
	in->gasps = MAX (in->gasps - dt, 0.0);
	for (c = 0; c < self->n_cells; c++)
	{
		const gdouble strain = in->last[c] + self->set[6 * c] + self->set[6 * c + 1] + self->set[6 * c + 2];
		const guint   n = in->first[c + 1u] - in->first[c];
		gdouble       slope;

		in->push[c] = (gfloat) (_lrg_soft_stuffed_ask (in, c, strain, in->last[c], &slope) + in->rest[c]);
		for (i = in->first[c]; i < in->first[c + 1u]; i++)
		{
			SoftPart       *part = &in->parts[i];
			LrgSoftFilling *filling = g_ptr_array_index (in->fillings, part->layer);
			SoftStuffing    law;
			gdouble         own = in->last[c];

			law_of (self, part, &law);
			if (law.kind == LRG_SOFT_FILLING_SPRINGS)
			{
				springs = TRUE;
				continue;
			}
			if (part->mass <= 0.0)
				continue;
			if (n > 1u && fabs (own) > 0.02)
				own = _lrg_soft_stuffing_find (&law, &part->use, density_of (&law, part), (in->push[c] - in->rest[c]) / (1.0 - 0.5 * in->loss[c] * (1.0 - in->way[c])) + in->rest[c]);
			if (self->guest)
				part->use.last = own;
			else
				_lrg_soft_stuffing_use (&law, &part->use, own, _lrg_soft_filling_pace (filling));
		}
	}
	for (i = 0; i < in->fillings->len; i++)
		if (lrg_soft_filling_get_kind (g_ptr_array_index (in->fillings, i)) == LRG_SOFT_FILLING_FIBRES)
			wander (self, i, dt);
	if (springs && _lrg_soft_thing_look (LRG_SOFT_THING (self))->detail >= 0.5)
		press_springs (self, dt);
	/* it weighs less by that at once, and not when its curves are drawn anew */
	if (in->holes->len > 0 && !self->guest)
		news = spill (self, dt);
	if (in->n_links > 0 && !self->guest)
		let_rip (self, dt);
	for (c = 0; c < self->n_cells; c++)
		for (i = in->first[c]; i < in->first[c + 1u]; i++)
			if (is_other (&in->parts[i]))
			{
				draw_curve (self, c);
				news = TRUE;
				break;
			}
	sum_up (self);
	if (news)
	{
		const gdouble pace = self->pace;

		for (i = 0; i < in->fillings->len; i++)
		{
			LrgSoftFilling *filling = g_ptr_array_index (in->fillings, i);
			guint           j;
			gdouble         all = 0.0;

			if (lrg_soft_filling_get_kind (filling) != LRG_SOFT_FILLING_FIBRES)
				continue;
			for (j = 0; j < in->n_parts; j++)
				if (in->parts[j].layer == i)
					all += in->parts[j].mass;
			_lrg_soft_filling_set_dry (filling, all);
		}
		_lrg_soft_body_refresh (self);
		self->pace = pace;
	}
}

/* ==== for everybody ==== */

static void
stir (LrgSoftBody *self)
{
	self->asleep = FALSE;
	self->quiet = 0;
}

gboolean
lrg_soft_body_add_filling (LrgSoftBody    *self,
                           LrgSoftFilling *filling,
                           gdouble         height)
{
	SoftStuffed *in;

	g_return_val_if_fail (LRG_IS_SOFT_BODY (self) && LRG_IS_SOFT_FILLING (filling), FALSE);
	if (!isfinite (height) || height < 0.0 || self->shell > 0.0 || (self->stuffed != NULL && self->stuffed->fillings->len >= 16u))
		return FALSE;
	in = ensure (self);
	g_ptr_array_add (in->fillings, g_object_ref (filling));
	g_array_append_val (in->heights, height);
	g_array_append_val (in->asked, height);
	lay_out (self);
	return TRUE;
}

guint
lrg_soft_body_get_n_fillings (LrgSoftBody *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0);
	return self->stuffed != NULL ? self->stuffed->fillings->len : 0;
}

LrgSoftFilling *
lrg_soft_body_get_filling (LrgSoftBody *self,
                           guint        index)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), NULL);
	return self->stuffed != NULL && index < self->stuffed->fillings->len ? g_ptr_array_index (self->stuffed->fillings, index) : NULL;
}

static void
scale_loose (LrgSoftBody *self,
             guint        index,
             gdouble      now)
{
	SoftStuffed    *in = self->stuffed;
	LrgSoftFilling *filling = g_ptr_array_index (in->fillings, index);
	gdouble         all = 0.0, room = 0.0;
	guint           c, i;

	for (i = 0; i < in->n_parts; i++)
		if (in->parts[i].layer == index)
		{
			all += in->parts[i].mass;
			room += in->parts[i].room;
		}
	for (i = 0; i < in->n_parts; i++)
		if (in->parts[i].layer == index)
			in->parts[i].mass = all > 0.0 ? in->parts[i].mass * now / all : now * in->parts[i].room / room;
	_lrg_soft_filling_set_dry (filling, now);
	for (c = 0; c < self->n_cells; c++)
		draw_curve (self, c);
	_lrg_soft_body_refresh (self);
	stir (self);
}

LrgSoftFilling *
lrg_soft_body_take_filling (LrgSoftBody *self,
                            guint        index,
                            gdouble      mass)
{
	LrgSoftFilling *filling = lrg_soft_body_get_filling (self, index);
	LrgSoftFilling *taken;

	if (filling == NULL)
		return NULL;
	taken = lrg_soft_filling_take (filling, mass);
	if (taken != NULL)
		scale_loose (self, index, _lrg_soft_filling_dry (filling));
	return taken;
}

gboolean
lrg_soft_body_put_filling (LrgSoftBody    *self,
                           guint           index,
                           LrgSoftFilling *other)
{
	LrgSoftFilling *filling = lrg_soft_body_get_filling (self, index);
	gdouble         before, more;
	SoftUse         its;
	guint           i, k;

	g_return_val_if_fail (LRG_IS_SOFT_FILLING (other), FALSE);
	if (filling == NULL)
		return FALSE;
	before = _lrg_soft_filling_dry (filling);
	more = _lrg_soft_filling_dry (other);
	its = *_lrg_soft_filling_use (other);
	if (!lrg_soft_filling_add (filling, other))
		return FALSE;
	/* it is mixed into all of it */
	for (i = 0; i < self->stuffed->n_parts && before + more > 0.0; i++)
		for (k = 0; self->stuffed->parts[i].layer == index && k < 4u; k++)
			((gdouble *) &self->stuffed->parts[i].use)[k] += more / (before + more) * (((const gdouble *) &its)[k] - ((const gdouble *) &self->stuffed->parts[i].use)[k]);
	scale_loose (self, index, before + more);
	return TRUE;
}

gboolean
lrg_soft_body_set_cover (LrgSoftBody    *self,
                         const LrgStuff *stuff,
                         gdouble         thickness,
                         gdouble         seam)
{
	SoftStuffed *in;

	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), FALSE);
	if (self->shell > 0.0 || (stuff != NULL && (!(thickness > 0.0) || !isfinite (thickness) || thickness > self->size || !(seam >= 0.0) || !isfinite (seam))))
		return FALSE;
	in = ensure (self);
	g_clear_pointer (&in->cover, lrg_stuff_free);
	in->cover = stuff != NULL ? lrg_stuff_copy (stuff) : NULL;
	in->thickness = stuff != NULL ? thickness : 0.0;
	in->seam = seam;
	if (in->first == NULL)
		lay_out (self);
	weave (self);
	self->pace = 0.0;
	_lrg_soft_body_refresh (self);
	stir (self);
	return TRUE;
}

gdouble
lrg_soft_body_get_tightness (LrgSoftBody *self,
                             gdouble     *out_bears)
{
	SoftStuffed *in;
	SoftHole    *hole;

	if (out_bears != NULL)
		*out_bears = 0.0;
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0.0);
	in = self->stuffed;
	if (in == NULL || in->n_links == 0)
		return 0.0;
	if (out_bears != NULL)
	{
		guint i;

		*out_bears = G_MAXDOUBLE;
		for (i = 0; i < in->n_links; i++)
			if (!in->links[i].cut)
				*out_bears = MIN (*out_bears, find_strength (self, &in->links[i], &hole));
	}
	return in->tightest;
}

void
lrg_soft_body_shake (LrgSoftBody *self,
                     gdouble      how_well)
{
	SoftStuffed *in;
	guint        l, c, i;

	g_return_if_fail (LRG_IS_SOFT_BODY (self));
	how_well = CLAMP (how_well, 0.0, 1.0);
	in = self->stuffed;
	if (in == NULL)
	{
		if (how_well > 0.0)
			lrg_soft_body_smooth_out (self);
		return;
	}
	for (l = 0; l < in->fillings->len; l++)
	{
		const SoftStuffing *law = _lrg_soft_filling_look (g_ptr_array_index (in->fillings, l));
		gdouble             all = 0.0, room = 0.0;

		if (law->kind != LRG_SOFT_FILLING_FIBRES)
			continue;
		for (i = 0; i < in->n_parts; i++)
			if (in->parts[i].layer == l)
			{
				all += in->parts[i].mass;
				room += in->parts[i].room;
			}
		for (i = 0; i < in->n_parts; i++)
			if (in->parts[i].layer == l)
			{
				/* spread evenly again, but for what hangs together in lumps */
				in->parts[i].mass += how_well * (1.0 - 0.5 * law->lumps) * (all * in->parts[i].room / room - in->parts[i].mass);
				_lrg_soft_stuffing_shake (law, &in->parts[i].use, how_well);
			}
		/* and out it flies, the more the longer the slit is */
		if (in->holes->len > 0 && all > 0.0)
		{
			const gdouble out = MIN (SHAKEN_OUT * how_well * lrg_soft_body_get_hole (self, NULL) / sqrt (MAX (in->area, 1e-6)), 0.5);

			for (i = 0; i < in->n_parts; i++)
				if (in->parts[i].layer == l)
					in->parts[i].mass *= 1.0 - out;
			_lrg_soft_filling_set_dry (g_ptr_array_index (in->fillings, l), all * (1.0 - out));
			in->spilled += all * out;
			in->spilled_ever += all * out;
			in->spilled_hole = 0;
			in->spilled_layer = l;
		}
	}
	/* shaking draws the air in that would seep in for minutes otherwise */
	if (how_well > 0.0)
		in->gasps = MAX (in->gasps, GASPS * how_well);
	for (c = 0; c < self->n_cells; c++)
	{
		in->way[c] = 1.0;
		draw_curve (self, c);
	}
	for (i = 0; i < 6 * self->n_cells; i++)
		self->set[i] *= 1.0 - how_well;
	sum_up (self);
	_lrg_soft_body_refresh (self);
	stir (self);
}

gboolean
lrg_soft_body_rip (LrgSoftBody  *self,
                   const gfloat *place,
                   gdouble       length,
                   gboolean      seam)
{
	SoftStuffed *in;
	gdouble      nearest = G_MAXDOUBLE, rest[3] = { 0.0, 0.0, 0.0 };
	guint        i, k;

	g_return_val_if_fail (LRG_IS_SOFT_BODY (self) && place != NULL, FALSE);
	in = self->stuffed;
	if (!(length > 0.0) || !isfinite (length))
		return FALSE;
	if (self->shell > 0.0)
	{
		self->hole += length * MIN (OPENS * length, WIDEST);
		self->ripped++;
		stir (self);
		return TRUE;
	}
	if (in == NULL || in->n_links == 0)
		return FALSE;
	for (i = 0; i < in->n_links; i++)
	{
		const SoftLink *link = &in->links[i];
		gdouble         off[3];

		if ((seam && !link->seam))
			continue;
		for (k = 0; k < 3; k++)
			off[k] = 0.5 * (self->x[3 * link->a + k] + self->x[3 * link->b + k]) - place[k];
		if (soft_dot (off, off) < nearest)
		{
			nearest = soft_dot (off, off);
			for (k = 0; k < 3; k++)
				rest[k] = 0.5 * (self->rest[3 * link->a + k] + self->rest[3 * link->b + k]);
		}
	}
	if (nearest >= G_MAXDOUBLE)
		return FALSE;
	add_hole (self, rest, length, seam);
	stir (self);
	return TRUE;
}

gdouble
lrg_soft_body_get_hole (LrgSoftBody *self,
                        guint       *out_ripped)
{
	gdouble all = 0.0;
	guint   i;

	if (out_ripped != NULL)
		*out_ripped = 0;
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0.0);
	if (out_ripped != NULL)
		*out_ripped = self->stuffed != NULL ? self->stuffed->n_ripped : self->ripped;
	if (self->stuffed == NULL)
		return 0.0;
	for (i = 0; i < self->stuffed->holes->len; i++)
		all += g_array_index (self->stuffed->holes, SoftHole, i).length;
	return all;
}

/* the shares of the corners of a triangle at the place of it that is nearest to @p; how far
 * that is, squared (by trying the inside and then its three edges) */
static gdouble
share_out (const gdouble *p,
           gdouble        corners[3][3],
           gdouble       *out)
{
	gdouble u[3], v[3], w[3], best = G_MAXDOUBLE;
	guint   i, k;

	for (k = 0; k < 3; k++)
	{
		u[k] = corners[1][k] - corners[0][k];
		v[k] = corners[2][k] - corners[0][k];
		w[k] = p[k] - corners[0][k];
	}
	{
		const gdouble uu = soft_dot (u, u), uv = soft_dot (u, v), vv = soft_dot (v, v), wu = soft_dot (w, u), wv = soft_dot (w, v);
		const gdouble whole = uu * vv - uv * uv;
		const gdouble b = whole > 0.0 ? (vv * wu - uv * wv) / whole : -1.0, c = whole > 0.0 ? (uu * wv - uv * wu) / whole : -1.0;

		if (b >= 0.0 && c >= 0.0 && b + c <= 1.0)
		{
			gdouble off[3];

			for (k = 0; k < 3; k++)
				off[k] = w[k] - b * u[k] - c * v[k];
			out[0] = 1.0 - b - c;
			out[1] = b;
			out[2] = c;
			return soft_dot (off, off);
		}
	}
	for (i = 0; i < 3; i++)
	{
		const gdouble *a = corners[i], *b = corners[(i + 1u) % 3u];
		gdouble        way[3], off[3], t;

		for (k = 0; k < 3; k++)
		{
			way[k] = b[k] - a[k];
			off[k] = p[k] - a[k];
		}
		t = CLAMP (soft_dot (way, off) / MAX (soft_dot (way, way), 1e-18), 0.0, 1.0);
		for (k = 0; k < 3; k++)
			off[k] -= t * way[k];
		if (soft_dot (off, off) < best)
		{
			best = soft_dot (off, off);
			out[i] = 1.0 - t;
			out[(i + 1u) % 3u] = t;
			out[(i + 2u) % 3u] = 0.0;
		}
	}
	return best;
}

guint
_lrg_soft_body_find_slits (LrgSoftBody *self,
                           GArray      *out_corners,
                           GArray      *out_shares)
{
	const guint         n = self->stuffed != NULL ? self->stuffed->holes->len : 0;
	g_autofree gdouble *rest = NULL;
	gdouble             low[3], high[3];
	guint               h, i, j, k, side;

	g_array_set_size (out_corners, 0);
	g_array_set_size (out_shares, 0);
	if (n == 0)
		return 0;
	find_bounds (self, low, high);
	rest = g_new (gdouble, 3 * (gsize) self->n_vertices);
	for (i = 0; i < self->n_vertices; i++)
		find_rest (self, i, rest + 3 * i);
	for (h = 0; h < n; h++)
	{
		const SoftHole *hole = &g_array_index (self->stuffed->holes, SoftHole, h);
		const gdouble  *middle = rest + 3 * hole->point;
		const gdouble   gapes = 0.5 * find_opening (hole) / hole->length;
		gdouble         normal[3] = { 0.0, 0.0, 0.0 }, along[3], across[3], centre[3], up[3] = { 0.0, 1.0, 0.0 };

		for (i = 0; i < self->n_triangles; i++)
		{
			const guint *t = self->triangles + 3 * i;
			gdouble      u[3], v[3], one[3];

			if (t[0] != hole->point && t[1] != hole->point && t[2] != hole->point)
				continue;
			for (k = 0; k < 3; k++)
			{
				u[k] = rest[3 * t[1] + k] - rest[3 * t[0] + k];
				v[k] = rest[3 * t[2] + k] - rest[3 * t[0] + k];
			}
			soft_cross (u, v, one);
			for (k = 0; k < 3; k++)
				normal[k] += one[k];
		}
		/* a seam goes round it; on top a slit goes along the longer side */
		if (hole->seam)
			normal[1] = 0.0;
		if (soft_length (normal) < 1e-12)
			normal[1] = 1.0;
		soft_cross (normal, up, along);
		if (soft_length (along) < 0.3 * soft_length (normal))
		{
			along[0] = high[0] - low[0] >= high[2] - low[2] ? 1.0 : 0.0;
			along[1] = 0.0;
			along[2] = 1.0 - along[0];
		}
		soft_cross (normal, along, across);
		{
			const gdouble a = 1.0 / soft_length (along), b = 1.0 / MAX (soft_length (across), 1e-12);

			for (k = 0; k < 3; k++)
			{
				along[k] *= a;
				across[k] *= b;
			}
		}
		/* it does not run on beyond a corner: it begins farther back */
		for (k = 0; k < 3; k++)
		{
			const gdouble reach = 0.5 * hole->length * fabs (along[k]);

			centre[k] = 2.0 * reach >= high[k] - low[k] ? middle[k] : CLAMP (middle[k], low[k] + reach, high[k] - reach);
		}
		for (side = 0; side < SOFT_ACROSS; side++)
			for (j = 0; j < SOFT_SLIT; j++)
			{
				const gdouble s = 2.0 * j / (SOFT_SLIT - 1.0) - 1.0, wide = gapes * (1.0 - 2.0 * side / (SOFT_ACROSS - 1.0)) * (1.0 - s * s);
				gdouble       p[3], best = G_MAXDOUBLE;
				guint32       corners[3] = { 0, 0, 0 };
				gfloat        shares[3] = { 1.0f, 0.0f, 0.0f };

				for (k = 0; k < 3; k++)
					p[k] = centre[k] + 0.5 * hole->length * s * along[k] + wide * across[k];
				for (i = 0; i < self->n_triangles; i++)
				{
					const guint *t = self->triangles + 3 * i;
					gdouble      at[3][3], own[3], d;

					for (k = 0; k < 9; k++)
						at[k / 3][k % 3] = rest[3 * t[k / 3] + k % 3];
					d = share_out (p, at, own);
					if (d >= best)
						continue;
					best = d;
					for (k = 0; k < 3; k++)
					{
						corners[k] = t[k];
						shares[k] = (gfloat) own[k];
					}
				}
				g_array_append_vals (out_corners, corners, 3);
				g_array_append_vals (out_shares, shares, 3);
			}
	}
	return n;
}

void
lrg_soft_body_sew (LrgSoftBody *self)
{
	guint i;

	g_return_if_fail (LRG_IS_SOFT_BODY (self));
	self->hole = 0.0;
	if (self->stuffed == NULL)
		return;
	for (i = 0; i < self->stuffed->n_links; i++)
		self->stuffed->links[i].cut = FALSE;
	g_array_set_size (self->stuffed->holes, 0);
	stir (self);
}

gdouble
lrg_soft_body_take_spilled (LrgSoftBody *self,
                            guint       *out_index,
                            gfloat      *out_place,
                            gfloat      *out_way)
{
	SoftStuffed    *in;
	const SoftHole *hole;
	const gfloat   *points, *normals;
	gdouble         much;
	guint           n, k;

	if (out_index != NULL)
		*out_index = 0;
	for (k = 0; k < 3; k++)
	{
		if (out_place != NULL)
			out_place[k] = 0.0f;
		if (out_way != NULL)
			out_way[k] = 0.0f;
	}
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0.0);
	in = self->stuffed;
	if (in == NULL || in->spilled <= 0.0 || in->spilled_hole >= in->holes->len)
		return 0.0;
	hole = &g_array_index (in->holes, SoftHole, in->spilled_hole);
	points = lrg_soft_thing_get_points (LRG_SOFT_THING (self), &n);
	normals = lrg_soft_body_get_normals (self, NULL);
	if (out_index != NULL)
		*out_index = in->spilled_layer;
	for (k = 0; k < 3; k++)
	{
		if (out_place != NULL)
			out_place[k] = points[3 * hole->point + k];
		if (out_way != NULL)
			out_way[k] = normals[3 * hole->point + k];
	}
	much = in->spilled;
	in->spilled = 0.0;
	return much;
}

gdouble
lrg_soft_body_probe (LrgSoftBody  *self,
                     const gfloat *place,
                     gdouble      *out_strain)
{
	gdouble nearest = G_MAXDOUBLE;
	guint   best = 0, c, i, k;

	if (out_strain != NULL)
		*out_strain = 0.0;
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self) && place != NULL, 0.0);
	for (c = 0; c < self->n_cells; c++)
	{
		gdouble off[3] = { -place[0], -place[1], -place[2] };

		for (i = 0; i < 8; i++)
			for (k = 0; k < 3; k++)
				off[k] += 0.125 * self->x[3 * self->cells[8 * c + i] + k];
		if (soft_dot (off, off) < nearest)
		{
			nearest = soft_dot (off, off);
			best = c;
		}
	}
	if (out_strain != NULL)
	{
		gdouble f[9];

		_lrg_soft_find_stretch (self, best, f);
		*out_strain = 1.0 - (f[0] * (f[4] * f[8] - f[5] * f[7]) - f[1] * (f[3] * f[8] - f[5] * f[6]) + f[2] * (f[3] * f[7] - f[4] * f[6]));
	}
	return self->stuffed != NULL ? self->stuffed->push[best] : lrg_soft_body_get_pressure (self);
}

gdouble
lrg_soft_body_get_warmth (LrgSoftBody *self)
{
	SoftStuffed *in;
	gdouble      low[3], high[3], all = 0.0, whole = 0.0;
	guint        i;

	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0.0);
	in = self->stuffed;
	find_bounds (self, low, high);
	/* gas turns round by itself */
	if (self->shell > 0.0)
		return 0.18;
	if (in == NULL || in->fillings->len == 0)
	{
		const LrgStuff *stuff = _lrg_soft_thing_look (LRG_SOFT_THING (self))->stuff;

		return in != NULL ? 0.18 : (high[1] - low[1]) / MAX (lrg_stuff_ask_or (stuff, "conductivity", 0.2), 1e-4);
	}
	for (i = 0; i < in->fillings->len; i++)
		all += lrg_soft_filling_get_warmth (g_ptr_array_index (in->fillings, i), g_array_index (in->heights, gdouble, i));
	/* thinner where it is flat */
	whole = _lrg_soft_body_measure_volume (self) / MAX (self->volume, 1e-12);
	return all * CLAMP (whole, 0.0, 2.0);
}

guint
lrg_soft_body_get_n_springs (LrgSoftBody *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), 0);
	return self->stuffed != NULL ? self->stuffed->springs->len : 0;
}

LrgSoftSpring *
lrg_soft_body_get_spring (LrgSoftBody *self,
                          guint        index)
{
	g_return_val_if_fail (LRG_IS_SOFT_BODY (self), NULL);
	return self->stuffed != NULL && index < self->stuffed->springs->len ? g_ptr_array_index (self->stuffed->springs, index) : NULL;
}

/* ==== saving ==== */

typedef struct
{
	GArray    *parts;            /* gdouble: mass and SoftUse of each */
	gdouble   *cells;            /* way, last and soft */
	GArray    *holes;
	guint8    *cut;
	GPtrArray *springs, *fillings;
	gdouble    spilled[2];     /* now and ever */
	guint      ripped;
} Read;

#define BY_PART (1u + sizeof (SoftUse) / sizeof (gdouble))

void
_lrg_soft_stuffed_forget (gpointer data)
{
	Read *read = data;

	if (read == NULL)
		return;
	g_clear_pointer (&read->parts, g_array_unref);
	g_clear_pointer (&read->holes, g_array_unref);
	g_clear_pointer (&read->springs, g_ptr_array_unref);
	g_clear_pointer (&read->fillings, g_ptr_array_unref);
	g_free (read->cells);
	g_free (read->cut);
	g_free (read);
}

void
_lrg_soft_stuffed_save (LrgSoftBody    *self,
                        LrgStateBuffer *buffer)
{
	const SoftStuffed *in = self->stuffed;
	guint              i;

	lrg_state_buffer_write_uint32 (buffer, in->fillings->len);
	lrg_state_buffer_write_uint32 (buffer, in->n_parts);
	lrg_state_buffer_write_uint32 (buffer, in->n_links);
	lrg_state_buffer_write_uint32 (buffer, in->springs->len);
	lrg_state_buffer_write_uint32 (buffer, in->holes->len);
	lrg_state_buffer_write_uint32 (buffer, in->n_ripped);
	_lrg_soft_write (buffer, &in->spilled, 1);
	_lrg_soft_write (buffer, &in->spilled_ever, 1);
	for (i = 0; i < in->n_parts; i++)
	{
		_lrg_soft_write (buffer, &in->parts[i].mass, 1);
		_lrg_soft_write (buffer, (const gdouble *) &in->parts[i].use, BY_PART - 1u);
	}
	_lrg_soft_write (buffer, in->way, self->n_cells);
	_lrg_soft_write (buffer, in->last, self->n_cells);
	_lrg_soft_write (buffer, in->soft, self->n_cells);
	for (i = 0; i < in->holes->len; i++)
	{
		const SoftHole *hole = &g_array_index (in->holes, SoftHole, i);

		_lrg_soft_write (buffer, hole->rest, 3);
		_lrg_soft_write (buffer, &hole->length, 1);
		lrg_state_buffer_write_boolean (buffer, hole->seam);
		lrg_state_buffer_write_uint32 (buffer, hole->cell);
		lrg_state_buffer_write_uint32 (buffer, hole->point);
	}
	for (i = 0; i < in->n_links; i++)
		lrg_state_buffer_write_uint8 (buffer, in->links[i].cut ? 1 : 0);
	for (i = 0; i < in->springs->len; i++)
		lrg_soft_spring_save_state (g_ptr_array_index (in->springs, i), buffer);
	for (i = 0; i < in->fillings->len; i++)
		lrg_soft_filling_save_state (g_ptr_array_index (in->fillings, i), buffer);
}

gpointer
_lrg_soft_stuffed_read (LrgSoftBody    *self,
                        LrgStateBuffer *buffer)
{
	const SoftStuffed *in = self->stuffed;
	Read              *read = g_new0 (Read, 1);
	guint              n_holes, i;

	read->parts = g_array_new (FALSE, TRUE, sizeof (gdouble));
	read->holes = g_array_new (FALSE, FALSE, sizeof (SoftHole));
	read->springs = g_ptr_array_new_with_free_func (g_object_unref);
	read->fillings = g_ptr_array_new_with_free_func (g_object_unref);
	if (lrg_state_buffer_get_remaining (buffer) < 24u || lrg_state_buffer_read_uint32 (buffer) != in->fillings->len || lrg_state_buffer_read_uint32 (buffer) != in->n_parts ||
	    lrg_state_buffer_read_uint32 (buffer) != in->n_links || lrg_state_buffer_read_uint32 (buffer) != in->springs->len)
		goto bad;
	n_holes = lrg_state_buffer_read_uint32 (buffer);
	read->ripped = lrg_state_buffer_read_uint32 (buffer);
	if (n_holes > 4096u || !_lrg_soft_read (buffer, read->spilled, 2) || read->spilled[0] < 0.0 || read->spilled[1] < 0.0)
		goto bad;
	g_array_set_size (read->parts, BY_PART * in->n_parts);
	if (!_lrg_soft_read (buffer, (gdouble *) (gpointer) read->parts->data, read->parts->len))
		goto bad;
	for (i = 0; i < in->n_parts; i++)
		if (g_array_index (read->parts, gdouble, BY_PART * i) < 0.0 || !_lrg_soft_use_is_good ((const SoftUse *) (gpointer) &g_array_index (read->parts, gdouble, BY_PART * i + 1u)))
			goto bad;
	read->cells = g_new (gdouble, 3 * self->n_cells);
	if (!_lrg_soft_read (buffer, read->cells, 3 * self->n_cells))
		goto bad;
	for (i = 0; i < 3 * self->n_cells; i++)
		if (fabs (read->cells[i]) > (i < self->n_cells ? 1.0 : i < 2 * self->n_cells ? 1e3 : 1e12) || (i >= 2 * self->n_cells && read->cells[i] <= 0.0))
			goto bad;
	for (i = 0; i < n_holes; i++)
	{
		SoftHole hole;

		if (!_lrg_soft_read (buffer, hole.rest, 3) || !_lrg_soft_read (buffer, &hole.length, 1) || hole.length < 0.0 || lrg_state_buffer_get_remaining (buffer) < 9u)
			goto bad;
		hole.seam = lrg_state_buffer_read_boolean (buffer);
		hole.cell = lrg_state_buffer_read_uint32 (buffer);
		hole.point = lrg_state_buffer_read_uint32 (buffer);
		if (hole.cell >= self->n_cells || hole.point >= self->n_vertices)
			goto bad;
		g_array_append_val (read->holes, hole);
	}
	if (lrg_state_buffer_get_remaining (buffer) < in->n_links)
		goto bad;
	read->cut = g_new (guint8, MAX (in->n_links, 1u));
	for (i = 0; i < in->n_links; i++)
		read->cut[i] = lrg_state_buffer_read_uint8 (buffer);
	{
		guint l, s = 0;

		for (l = 0; l < in->fillings->len; l++)
		{
			LrgSoftFilling *filling = g_ptr_array_index (in->fillings, l);

			/* they stand in the order of their layers */
			if (lrg_soft_filling_get_kind (filling) != LRG_SOFT_FILLING_SPRINGS)
				continue;
			for (; s < in->springs->len; s++)
			{
				LrgSoftSpring *spring = _lrg_soft_filling_make_spring (filling);

				g_ptr_array_add (read->springs, spring);
				if (!lrg_soft_spring_load_state (spring, buffer, NULL))
					goto bad;
			}
		}
	}
	for (i = 0; i < in->fillings->len; i++)
	{
		LrgSoftFilling *filling = lrg_soft_filling_copy (g_ptr_array_index (in->fillings, i));

		g_ptr_array_add (read->fillings, filling);
		if (!lrg_soft_filling_load_state (filling, buffer, NULL))
			goto bad;
	}
	return read;
bad:
	_lrg_soft_stuffed_forget (read);
	return NULL;
}

void
_lrg_soft_stuffed_take (LrgSoftBody *self,
                        gpointer     data)
{
	SoftStuffed *in = self->stuffed;
	Read        *read = data;
	guint        i, c;

	for (i = 0; i < in->n_parts; i++)
	{
		const gdouble *from = &g_array_index (read->parts, gdouble, BY_PART * i);

		in->parts[i].mass = from[0];
		memcpy (&in->parts[i].use, from + 1, sizeof (SoftUse));
	}
	memcpy (in->way, read->cells, self->n_cells * sizeof (gdouble));
	memcpy (in->last, read->cells + self->n_cells, self->n_cells * sizeof (gdouble));
	g_array_set_size (in->holes, 0);
	if (read->holes->len > 0)
		g_array_append_vals (in->holes, read->holes->data, read->holes->len);
	for (i = 0; i < in->n_links; i++)
		in->links[i].cut = read->cut[i] != 0;
	for (i = 0; i < in->springs->len; i++)
	{
		g_object_unref (g_ptr_array_index (in->springs, i));
		g_ptr_array_index (in->springs, i) = g_object_ref (g_ptr_array_index (read->springs, i));
	}
	/* the fillings that others may hold stay the same ones */
	for (i = 0; i < in->fillings->len; i++)
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

		lrg_soft_filling_save_state (g_ptr_array_index (read->fillings, i), buffer);
		lrg_state_buffer_rewind (buffer);
		(void) lrg_soft_filling_load_state (g_ptr_array_index (in->fillings, i), buffer, NULL);
	}
	in->spilled = read->spilled[0];
	in->spilled_ever = read->spilled[1];
	in->n_ripped = read->ripped;
	for (c = 0; c < self->n_cells; c++)
	{
		draw_curve (self, c);
		in->soft[c] = read->cells[2 * self->n_cells + c];
	}
	_lrg_soft_stuffed_forget (read);
}
