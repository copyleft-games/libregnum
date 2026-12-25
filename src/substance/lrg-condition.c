/* lrg-condition.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-condition-private.h"

#define YEAR       (365.25 * 86400.0)
#define RUST_POWER 0.523           /* of time, steel (ISO 9224) */
#define RUN_SPEED  0.05            /* m/s, how fast what is too much runs down cloth: a guess */
#define DRIP_TIME  1.5             /* s until most of what hangs at the lowest edge has dripped: a guess */
#define AIR_HEAT   10.0            /* W/(m2 K) between a surface and still air, with radiation */
#define FORMAT     1

/* A number of a thing: the mean, on how much of it, and by spot where that differs. */
typedef struct
{
	gdouble mean;
	gfloat  cover;
	gfloat *cells;      /* as many as the detail of the condition; NULL: alike everywhere */
} Slot;

typedef struct
{
	guint channel;
	Slot  slot;
} Value;

typedef struct
{
	guint kind;
	Slot  amount;       /* kg/m2, dry */
	Slot  moist;        /* kg/m2 of it that is fresh: wet times amount, so that it adds up */
} Layer;

struct _LrgCondition
{
	LrgConditionKinds   *kinds;
	LrgConditionSurface *surface;
	gdouble              area;
	gdouble              time;
	guint                detail;
	guint32              seed;
	guint16              n_values;
	guint16              n_layers;
	Value               *values;     /* only channels that are not as at first */
	Layer               *layers;     /* the lowest first */
};

G_DEFINE_BOXED_TYPE (LrgCondition, lrg_condition, lrg_condition_copy, lrg_condition_free)

/* ==========================================================================
 * Slots
 * ========================================================================== */

static const LrgConditionLevel *
level_of (const LrgCondition *self)
{
	return _lrg_condition_surface_level (self->surface, self->detail);
}

/* The mean of its spots, and on how much of the thing it is: (sum v)^2 / sum v^2. */
static void
slot_measure (const LrgCondition *self,
              Slot               *slot,
              gdouble             initial)
{
	const LrgConditionLevel *level;
	gdouble                  sum = 0.0;
	gdouble                  squares = 0.0;
	gdouble                  area = 0.0;
	guint                    i;

	if (slot->cells == NULL)
		return;
	level = level_of (self);
	for (i = 0; i < level->n; i++)
	{
		const gdouble v = slot->cells[i] - initial;

		sum += v * level->area[i];
		squares += v * v * level->area[i];
		area += level->area[i];
	}
	slot->mean = initial + sum / area;
	slot->cover = squares > 0.0 ? (gfloat) CLAMP (sum * sum / (squares * area), 1e-6, 1.0) : 1.0f;
}

/* A smooth noise in space, the same on every machine. */
static gfloat
noise_at (const gfloat *p,
          gfloat        scale,
          guint32       seed)
{
	gint   at[3];
	gfloat f[3];
	gfloat sum = 0.0f;
	guint  corner;
	guint  i;

	for (i = 0; i < 3; i++)
	{
		const gfloat x = p[i] * scale + 100.5f;

		at[i] = (gint) floorf (x);
		f[i] = x - (gfloat) at[i];
		f[i] = f[i] * f[i] * (3.0f - 2.0f * f[i]);
	}
	for (corner = 0; corner < 8; corner++)
	{
		guint32 h = seed * 2654435761u;
		gfloat  w = 1.0f;

		for (i = 0; i < 3; i++)
		{
			h = (h ^ (guint32) (at[i] + (gint) ((corner >> i) & 1))) * 16777619u;
			h ^= h >> 13;
			w *= ((corner >> i) & 1) != 0 ? f[i] : 1.0f - f[i];
		}
		h *= 2246822519u;
		sum += w * (gfloat) (h >> 8) / 16777216.0f;
	}
	return sum;
}

typedef struct
{
	gfloat noise;
	guint  at;
} Place;

static gint
by_noise (gconstpointer a,
          gconstpointer b)
{
	const Place *x = a;
	const Place *y = b;

	if (x->noise != y->noise)
		return x->noise > y->noise ? -1 : 1;
	return x->at < y->at ? -1 : x->at > y->at;
}

/*
 * Makes up spots with the mean and the cover that are remembered: blots, strongest in
 * the middle.  A blot with 1 - s u^2 over the share u of its area has the cover
 * (1 - s/3)^2 / (1 - 2 s/3 + s^2/5), 5/6 with s = 1.
 */
static void
slot_spread_out (const LrgCondition *self,
                 Slot               *slot,
                 gdouble             initial,
                 guint               salt)
{
	const LrgConditionLevel *level = level_of (self);
	gdouble                  part = 1.0;
	gdouble                  s = 1.0;
	gdouble                  sum = 0.0;
	gdouble                  done = 0.0;
	guint                    i;

	slot->cells = g_new (gfloat, level->n);
	if (slot->cover >= 0.995f)
	{
		for (i = 0; i < level->n; i++)
			slot->cells[i] = (gfloat) slot->mean;
		return;
	}
	if (slot->cover < 5.0f / 6.0f)
	{
		part = slot->cover * 6.0 / 5.0;
	}
	else
	{
		gdouble low = 0.0;

		for (i = 0; i < 20; i++)
		{
			const gdouble half = 0.5 * (low + s);

			if ((1.0 - half / 3.0) * (1.0 - half / 3.0) / (1.0 - 2.0 * half / 3.0 + half * half / 5.0) > slot->cover)
				low = half;
			else
				s = half;
		}
	}
	{
		g_autofree Place *order = g_new (Place, level->n);
		const gfloat      scale = (gfloat) (3.0 / sqrt (self->area));

		for (i = 0; i < level->n; i++)
		{
			order[i].at = i;
			order[i].noise = noise_at (level->position + 3 * i, scale, self->seed + salt);
		}
		qsort (order, level->n, sizeof (Place), by_noise);
		for (i = 0; i < level->n; i++)
		{
			const gfloat  area = level->area[order[i].at];
			const gdouble u = done / (part * self->area);
			const gdouble v = u < 1.0 ? 1.0 - s * u * u : 0.0;

			slot->cells[order[i].at] = (gfloat) v;
			sum += v * area;
			done += area;
		}
	}
	for (i = 0; i < level->n; i++)
		slot->cells[i] = (gfloat) (initial + slot->cells[i] * (slot->mean - initial) * self->area / sum);
}

static void
slot_need_cells (const LrgCondition *self,
                 Slot               *slot,
                 gdouble             initial,
                 guint               salt)
{
	if (slot->cells == NULL && self->surface != NULL && self->detail > 1)
		slot_spread_out (self, slot, initial, salt);
}

/* Fewer spots: the mean of each run. */
static gfloat *
gather (const LrgCondition *self,
        const gfloat       *cells,
        guint               from,
        guint               to)
{
	const LrgConditionLevel *level = _lrg_condition_surface_level (self->surface, from);
	g_autofree gdouble      *sum = g_new0 (gdouble, 2 * to);
	gfloat                  *coarse = g_new (gfloat, to);
	guint                    i;

	for (i = 0; i < from; i++)
	{
		const guint k = _lrg_condition_parent (i, from, to);

		sum[2 * k] += (gdouble) cells[i] * level->area[i];
		sum[2 * k + 1] += level->area[i];
	}
	for (i = 0; i < to; i++)
		coarse[i] = sum[2 * i + 1] > 0.0 ? (gfloat) (sum[2 * i] / sum[2 * i + 1]) : 0.0f;
	return coarse;
}

/* More spots: each takes what the run has that it is of, then the steps are made
 * smooth.  What one gives the other gets. */
static gfloat *
refine (const LrgCondition *self,
        const gfloat       *cells,
        guint               from,
        guint               to)
{
	const LrgConditionLevel *level = _lrg_condition_surface_level (self->surface, to);
	gfloat                  *fine = g_new (gfloat, to);
	g_autofree gfloat       *flow = g_new (gfloat, to);
	const guint              passes = (guint) CLAMP (sqrt ((gdouble) to / from), 1.0, 12.0);
	guint                    pass;
	guint                    i;

	for (i = 0; i < to; i++)
		fine[i] = cells[_lrg_condition_parent (i, to, from)];
	for (pass = 0; pass < passes; pass++)
	{
		memset (flow, 0, sizeof (gfloat) * to);
		for (i = 0; i < level->n_links; i++)
		{
			const guint32 a = level->link[2 * i];
			const guint32 b = level->link[2 * i + 1];
			const gfloat  f = 0.12f * MIN (level->area[a], level->area[b]) * (fine[a] - fine[b]);

			flow[a] -= f;
			flow[b] += f;
		}
		for (i = 0; i < to; i++)
			if (flow[i] != 0.0f)
				fine[i] += flow[i] / level->area[i];
	}
	return fine;
}

static void
slot_clear (Slot *slot)
{
	g_clear_pointer (&slot->cells, g_free);
}

static Slot *
find_slot (const LrgCondition *self,
           guint               channel)
{
	guint i;

	for (i = 0; i < self->n_values; i++)
		if (self->values[i].channel == channel)
			return &self->values[i].slot;
	return NULL;
}

static Slot *
need_slot (LrgCondition *self,
           guint         channel)
{
	Slot *slot = find_slot (self, channel);

	if (slot != NULL)
		return slot;
	self->values = g_renew (Value, self->values, self->n_values + 1);
	self->values[self->n_values].channel = channel;
	slot = &self->values[self->n_values++].slot;
	slot->mean = lrg_condition_kinds_get_channel (self->kinds, channel)->initial;
	slot->cover = 1.0f;
	slot->cells = NULL;
	return slot;
}

/* Forgets values that are as at first, and layers of which nothing is left. */
static gdouble
tidy (LrgCondition *self)
{
	gdouble gone = 0.0;
	guint   kept = 0;
	guint   i;

	for (i = 0; i < self->n_values; i++)
	{
		const LrgConditionChannel *def = lrg_condition_kinds_get_channel (self->kinds, self->values[i].channel);
		Slot                      *slot = &self->values[i].slot;

		/* a level can be up here and down there with nothing in the mean */
		if (fabs (slot->mean - def->initial) < 0.01 * def->precision && (slot->cells == NULL || !def->is_level))
			slot_clear (slot);
		else
			self->values[kept++] = self->values[i];
	}
	self->n_values = (guint16) kept;
	kept = 0;
	for (i = 0; i < self->n_layers; i++)
	{
		Layer *layer = &self->layers[i];

		if (layer->amount.mean < 0.5 * lrg_condition_kinds_get_layer (self->kinds, layer->kind)->precision)
		{
			gone += MAX (layer->amount.mean, 0.0) * self->area;
			slot_clear (&layer->amount);
			slot_clear (&layer->moist);
			continue;
		}
		if (layer->moist.mean <= 1e-3 * layer->amount.mean && layer->moist.mean != 0.0)
		{
			slot_clear (&layer->moist);
			layer->moist.mean = 0.0;
			layer->moist.cover = 1.0f;
		}
		self->layers[kept++] = *layer;
	}
	self->n_layers = (guint16) kept;
	return gone;
}

/* ==========================================================================
 * Life
 * ========================================================================== */

LrgCondition *
lrg_condition_new (LrgConditionKinds *kinds,
                   gdouble            area,
                   gdouble            time)
{
	LrgCondition *self;

	g_return_val_if_fail (LRG_IS_CONDITION_KINDS (kinds), NULL);

	self = g_new0 (LrgCondition, 1);
	self->kinds = g_object_ref (kinds);
	self->area = isfinite (area) ? CLAMP (area, 1e-9, 1e12) : 1.0;
	self->time = isfinite (time) ? CLAMP (time, -1e12, 1e12) : 0.0;
	self->detail = 1;
	return self;
}

LrgCondition *
lrg_condition_new_on (LrgConditionKinds   *kinds,
                      LrgConditionSurface *surface,
                      gdouble              time)
{
	LrgCondition *self;

	g_return_val_if_fail (LRG_IS_CONDITION_SURFACE (surface), NULL);

	self = lrg_condition_new (kinds, lrg_condition_surface_get_area (surface), time);
	if (self == NULL)
		return NULL;
	self->surface = g_object_ref (surface);
	self->detail = lrg_condition_surface_get_n_cells (surface);
	return self;
}

static void
slot_dup (const LrgCondition *self,
          Slot               *slot)
{
	if (slot->cells != NULL)
		slot->cells = g_memdup2 (slot->cells, sizeof (gfloat) * self->detail);
}

LrgCondition *
lrg_condition_copy (const LrgCondition *self)
{
	LrgCondition *copy;
	guint         i;

	g_return_val_if_fail (self != NULL, NULL);

	copy = g_memdup2 (self, sizeof *self);
	g_object_ref (copy->kinds);
	if (copy->surface != NULL)
		g_object_ref (copy->surface);
	copy->values = g_memdup2 (self->values, sizeof (Value) * self->n_values);
	copy->layers = g_memdup2 (self->layers, sizeof (Layer) * self->n_layers);
	for (i = 0; i < copy->n_values; i++)
		slot_dup (self, &copy->values[i].slot);
	for (i = 0; i < copy->n_layers; i++)
	{
		slot_dup (self, &copy->layers[i].amount);
		slot_dup (self, &copy->layers[i].moist);
	}
	return copy;
}

static void
clear_contents (LrgCondition *self)
{
	guint i;

	for (i = 0; i < self->n_values; i++)
		slot_clear (&self->values[i].slot);
	for (i = 0; i < self->n_layers; i++)
	{
		slot_clear (&self->layers[i].amount);
		slot_clear (&self->layers[i].moist);
	}
	g_clear_pointer (&self->values, g_free);
	g_clear_pointer (&self->layers, g_free);
	self->n_values = self->n_layers = 0;
}

void
lrg_condition_free (LrgCondition *self)
{
	if (self == NULL)
		return;
	clear_contents (self);
	g_clear_object (&self->surface);
	g_object_unref (self->kinds);
	g_free (self);
}

/* ==========================================================================
 * Questions
 * ========================================================================== */

gdouble
lrg_condition_get_area (const LrgCondition *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return self->area;
}

gdouble
lrg_condition_get_time (const LrgCondition *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return self->time;
}

gdouble
lrg_condition_get (const LrgCondition *self,
                   guint               channel)
{
	const LrgConditionChannel *def;
	const Slot                *slot;

	g_return_val_if_fail (self != NULL, 0.0);

	slot = find_slot (self, channel);
	if (slot != NULL)
		return slot->mean;
	def = lrg_condition_kinds_get_channel (self->kinds, channel);
	return def != NULL ? def->initial : 0.0;
}

static gdouble
slot_at (const LrgCondition *self,
         const Slot         *slot,
         guint               cell)
{
	if (slot->cells == NULL)
		return slot->mean;
	cell = MIN (cell, lrg_condition_surface_get_n_cells (self->surface) - 1);
	return slot->cells[_lrg_condition_parent (cell, lrg_condition_surface_get_n_cells (self->surface), self->detail)];
}

gdouble
lrg_condition_get_at (const LrgCondition *self,
                      guint               channel,
                      guint               cell)
{
	const Slot *slot;

	g_return_val_if_fail (self != NULL, 0.0);

	slot = find_slot (self, channel);
	return slot != NULL ? slot_at (self, slot, cell) : lrg_condition_get (self, channel);
}

gdouble
lrg_condition_get_cover (const LrgCondition *self,
                         guint               channel)
{
	const Slot *slot;

	g_return_val_if_fail (self != NULL, 1.0);

	slot = find_slot (self, channel);
	return slot != NULL ? slot->cover : 1.0;
}

guint
lrg_condition_get_n_layers (const LrgCondition *self)
{
	g_return_val_if_fail (self != NULL, 0);
	return self->n_layers;
}

gdouble
lrg_condition_get_layer (const LrgCondition *self,
                         guint               layer,
                         gint                cell,
                         guint              *kind,
                         gdouble            *wet)
{
	gdouble amount;
	gdouble moist;

	if (kind != NULL)
		*kind = 0;
	if (wet != NULL)
		*wet = 0.0;
	g_return_val_if_fail (self != NULL, 0.0);

	if (layer >= self->n_layers)
		return 0.0;
	amount = cell < 0 ? self->layers[layer].amount.mean : slot_at (self, &self->layers[layer].amount, (guint) cell);
	moist = cell < 0 ? self->layers[layer].moist.mean : slot_at (self, &self->layers[layer].moist, (guint) cell);
	if (kind != NULL)
		*kind = self->layers[layer].kind;
	if (wet != NULL && amount > 0.0)
		*wet = CLAMP (moist / amount, 0.0, 1.0);
	return amount;
}

gdouble
lrg_condition_get_thickness (const LrgCondition *self,
                             gdouble             thickness,
                             gint                cell)
{
	guint i;

	g_return_val_if_fail (self != NULL, thickness);

	for (i = 0; i < self->n_values; i++)
		if (lrg_condition_kinds_get_channel (self->kinds, self->values[i].channel)->thins)
			thickness -= cell < 0 ? self->values[i].slot.mean : slot_at (self, &self->values[i].slot, (guint) cell);
	return MAX (thickness, 0.0);
}

gdouble
lrg_condition_get_added_mass (const LrgCondition *self,
                              gdouble             density)
{
	gdouble mass = 0.0;
	guint   i;

	g_return_val_if_fail (self != NULL, 0.0);

	density = isfinite (density) ? CLAMP (density, 0.0, 1e6) : 0.0;
	for (i = 0; i < self->n_values; i++)
	{
		const LrgConditionChannel *def = lrg_condition_kinds_get_channel (self->kinds, self->values[i].channel);

		if (def->law == LRG_CONDITION_LAW_SOAK)
			mass += self->values[i].slot.mean;
		else if (def->thins)
			mass -= self->values[i].slot.mean * density;
	}
	for (i = 0; i < self->n_layers; i++)
	{
		const LrgConditionLayerKind *kind = lrg_condition_kinds_get_layer (self->kinds, self->layers[i].kind);

		/* what is fresh has its water too */
		mass += self->layers[i].amount.mean + self->layers[i].moist.mean * kind->moisture;
	}
	return mass * self->area;
}

guint
lrg_condition_get_detail (const LrgCondition *self)
{
	g_return_val_if_fail (self != NULL, 1);
	return self->detail;
}

void
lrg_condition_set_seed (LrgCondition *self,
                        guint32       seed)
{
	g_return_if_fail (self != NULL);
	self->seed = seed;
}

gsize
lrg_condition_get_memory (const LrgCondition *self)
{
	gsize bytes = sizeof *self;
	guint i;

	g_return_val_if_fail (self != NULL, 0);

	bytes += sizeof (Value) * self->n_values + sizeof (Layer) * self->n_layers;
	for (i = 0; i < self->n_values; i++)
		if (self->values[i].slot.cells != NULL)
			bytes += sizeof (gfloat) * self->detail;
	for (i = 0; i < self->n_layers; i++)
	{
		if (self->layers[i].amount.cells != NULL)
			bytes += sizeof (gfloat) * self->detail;
		if (self->layers[i].moist.cells != NULL)
			bytes += sizeof (gfloat) * self->detail;
	}
	return bytes;
}

/* ==========================================================================
 * Things that happen
 * ========================================================================== */

/* How much of a patch each spot gets, 1 in the middle; the sum by area. */
static gdouble
patch_weights (const LrgCondition *self,
               const gfloat       *position,
               gdouble             radius,
               gfloat             *weight)
{
	const LrgConditionLevel *level = level_of (self);
	const gfloat            *p = level->position;
	const gfloat             per = (gfloat) (1.0 / (radius * radius));
	gfloat                   nearest = G_MAXFLOAT;
	gdouble                  sum = 0.0;
	guint                    best = 0;
	guint                    i;

	for (i = 0; i < level->n; i++, p += 3)
	{
		const gfloat d = (p[0] - position[0]) * (p[0] - position[0]) + (p[1] - position[1]) * (p[1] - position[1])
		                 + (p[2] - position[2]) * (p[2] - position[2]);
		const gfloat w = 1.0f - d * per;

		weight[i] = w > 0.0f ? w * w : 0.0f;
		sum += (gdouble) weight[i] * level->area[i];
		if (d < nearest)
		{
			nearest = d;
			best = i;
		}
	}
	if (sum <= 0.0)
	{
		weight[best] = 1.0f;
		sum = level->area[best];
	}
	return sum;
}

static gboolean
good_patch (const gfloat *position,
            gdouble       radius)
{
	return position != NULL && isfinite (position[0]) && isfinite (position[1]) && isfinite (position[2])
	       && fabsf (position[0]) < 1e6f && fabsf (position[1]) < 1e6f && fabsf (position[2]) < 1e6f && radius > 0.0;
}

/*
 * Adds to a slot: @amount in all (kg), or for a level that much in the middle.
 * Gives back what found room between the bounds.
 */
static gdouble
slot_add (const LrgCondition *self,
          Slot               *slot,
          const gfloat       *position,
          gdouble             radius,
          gdouble             amount,
          gboolean            is_level,
          gdouble             initial,
          gdouble             minimum,
          gdouble             maximum,
          guint               salt)
{
	const gdouble before = slot->mean;

	radius = MIN (radius, 1e6);
	if (position != NULL && self->surface != NULL && self->detail > 1)
	{
		const LrgConditionLevel *level = level_of (self);
		g_autofree gfloat       *weight = g_new (gfloat, level->n);
		const gdouble            sum = patch_weights (self, position, radius, weight);
		const gdouble            by = is_level ? amount : amount / sum;
		guint                    i;

		slot_need_cells (self, slot, initial, salt);
		for (i = 0; i < level->n; i++)
			if (weight[i] > 0.0f)
				slot->cells[i] = (gfloat) CLAMP (slot->cells[i] + by * weight[i], minimum, maximum);
		slot_measure (self, slot, initial);
	}
	else if (slot->cells != NULL)
	{
		const gdouble by = is_level ? amount : amount / self->area;
		guint         i;

		for (i = 0; i < self->detail; i++)
			slot->cells[i] = (gfloat) CLAMP (slot->cells[i] + by, minimum, maximum);
		slot_measure (self, slot, initial);
	}
	else
	{
		const gdouble part = position != NULL ? CLAMP (G_PI * radius * radius / self->area, 1e-6, 1.0) : 1.0;
		const gdouble by = is_level ? amount * part : amount / self->area;
		const gdouble was = slot->mean - initial;
		const gdouble now = CLAMP (slot->mean + by, minimum, maximum) - initial;
		const gdouble d = now - was;
		const gdouble squares = was * was / slot->cover + 2.0 * was * d + d * d / part;

		slot->mean = initial + now;
		slot->cover = squares > 0.0 ? (gfloat) CLAMP (now * now / squares, 1e-6, 1.0) : 1.0f;
	}
	return is_level ? slot->mean - before : (slot->mean - before) * self->area;
}

void
lrg_condition_set (LrgCondition *self,
                   guint         channel,
                   gdouble       value)
{
	const LrgConditionChannel *def;
	Slot                      *slot;

	g_return_if_fail (self != NULL);

	def = lrg_condition_kinds_get_channel (self->kinds, channel);
	if (def == NULL || isnan (value))
		return;
	slot = need_slot (self, channel);
	slot_clear (slot);
	slot->mean = CLAMP (value, def->minimum, def->maximum);
	slot->cover = 1.0f;
	(void) tidy (self);
}

gdouble
lrg_condition_add (LrgCondition *self,
                   guint         channel,
                   const gfloat *position,
                   gdouble       radius,
                   gdouble       amount)
{
	const LrgConditionChannel *def;
	gdouble                    found;

	g_return_val_if_fail (self != NULL, 0.0);

	def = lrg_condition_kinds_get_channel (self->kinds, channel);
	if (def == NULL || !isfinite (amount) || amount == 0.0)
		return 0.0;
	if (!good_patch (position, radius))
		position = NULL;
	amount = CLAMP (amount, -1e15, 1e15);
	found = slot_add (self, need_slot (self, channel), position, radius, amount, def->is_level, def->initial,
	                  def->minimum, def->maximum, channel);
	(void) tidy (self);
	return found;
}

/* Puts one layer into another. */
static void
melt (LrgCondition *self,
      guint         from,
      guint         into)
{
	Layer *a = &self->layers[from];
	Layer *b = &self->layers[into];
	guint  pass;

	for (pass = 0; pass < 2; pass++)
	{
		Slot *x = pass == 0 ? &a->amount : &a->moist;
		Slot *y = pass == 0 ? &b->amount : &b->moist;

		if (self->surface != NULL && self->detail > 1 && (x->cells != NULL || y->cells != NULL))
		{
			guint i;

			slot_need_cells (self, x, 0.0, 1000 + a->kind);
			slot_need_cells (self, y, 0.0, 1000 + b->kind);
			for (i = 0; i < self->detail; i++)
				y->cells[i] += x->cells[i];
			slot_measure (self, y, 0.0);
		}
		else
		{
			const gdouble squares = x->mean * x->mean / x->cover + y->mean * y->mean / y->cover + 2.0 * x->mean * y->mean;

			y->mean += x->mean;
			y->cover = squares > 0.0 ? (gfloat) CLAMP (y->mean * y->mean / squares, 1e-6, 1.0) : 1.0f;
		}
		slot_clear (x);
	}
	memmove (a, a + 1, sizeof (Layer) * (self->n_layers - from - 1u));
	self->n_layers--;
}

/* The thinnest goes into its neighbour: one of its own kind, or the thinner one. */
static void
melt_thinnest (LrgCondition *self)
{
	guint thinnest = 0;
	guint into;
	guint i;

	for (i = 1; i < self->n_layers; i++)
		if (self->layers[i].amount.mean < self->layers[thinnest].amount.mean)
			thinnest = i;
	for (i = 0; i + 1 < self->n_layers; i++)
		if (self->layers[i].kind == self->layers[i + 1].kind)
		{
			melt (self, i + 1, i);
			return;
		}
	if (thinnest == 0)
		into = 1;
	else if (thinnest + 1 == self->n_layers)
		into = thinnest - 1;
	else
		into = self->layers[thinnest - 1].amount.mean < self->layers[thinnest + 1].amount.mean ? thinnest - 1 : thinnest + 1;
	melt (self, thinnest, into);
}

void
lrg_condition_add_layer (LrgCondition *self,
                         guint         kind,
                         const gfloat *position,
                         gdouble       radius,
                         gdouble       amount,
                         gdouble       wet)
{
	Layer *layer = NULL;
	guint  i;

	g_return_if_fail (self != NULL);

	if (lrg_condition_kinds_get_layer (self->kinds, kind) == NULL || !(amount > 0.0) || !isfinite (amount))
		return;
	amount = MIN (amount, 1e15);
	wet = isfinite (wet) ? CLAMP (wet, 0.0, 1.0) : 0.0;
	if (!good_patch (position, radius))
		position = NULL;

	/* it can go to its own kind when nothing lies on that where it lands */
	for (i = self->n_layers; i > 0 && layer == NULL; i--)
	{
		const Layer *over = &self->layers[i - 1];

		if (over->kind == kind)
		{
			layer = &self->layers[i - 1];
		}
		else if (position != NULL && over->amount.cells != NULL)
		{
			g_autofree gfloat *weight = g_new (gfloat, self->detail);
			gboolean           free_there = TRUE;
			guint              j;

			(void) patch_weights (self, position, radius, weight);
			for (j = 0; j < self->detail && free_there; j++)
				free_there = weight[j] <= 0.0f || over->amount.cells[j] <= 1e-6f;
			if (!free_there)
				break;
		}
		else
		{
			break;
		}
	}
	if (layer == NULL)
	{
		self->layers = g_renew (Layer, self->layers, self->n_layers + 1);
		layer = &self->layers[self->n_layers++];
		memset (layer, 0, sizeof *layer);
		layer->kind = kind;
		layer->amount.cover = layer->moist.cover = 1.0f;
	}
	(void) slot_add (self, &layer->amount, position, radius, amount, FALSE, 0.0, 0.0, 1e15, 1000 + kind);
	if (wet > 0.0)
		(void) slot_add (self, &layer->moist, position, radius, amount * wet, FALSE, 0.0, 0.0, 1e15, 1000 + kind);
	if (self->n_layers > LRG_CONDITION_MAX_LAYERS)
		melt_thinnest (self);
}

/* Scales a layer spot by spot, or all of it. */
static void
layer_keep (LrgCondition *self,
            Layer        *layer,
            const gfloat *keep,
            gdouble       keep_all)
{
	guint pass;

	for (pass = 0; pass < 2; pass++)
	{
		Slot *slot = pass == 0 ? &layer->amount : &layer->moist;
		guint i;

		if (keep != NULL && (slot->cells != NULL || slot->mean > 0.0))
		{
			slot_need_cells (self, slot, 0.0, 1000 + layer->kind);
			for (i = 0; i < self->detail; i++)
				slot->cells[i] *= keep[i];
			slot_measure (self, slot, 0.0);
		}
		else if (keep == NULL)
		{
			if (slot->cells != NULL)
				for (i = 0; i < self->detail; i++)
					slot->cells[i] *= (gfloat) keep_all;
			slot->mean *= keep_all;
		}
	}
}

gdouble
lrg_condition_wipe (LrgCondition *self,
                    const gfloat *position,
                    gdouble       radius,
                    gdouble       amount)
{
	g_autofree gfloat *left = NULL;
	g_autofree gfloat *keep = NULL;
	gdouble            off = 0.0;
	gdouble            part = 1.0;
	guint              i;
	guint              j;

	g_return_val_if_fail (self != NULL, 0.0);

	if (!(amount > 0.0) || self->n_layers == 0)
		return 0.0;
	amount = MIN (amount, 1e15);
	if (!good_patch (position, radius))
		position = NULL;
	if (self->surface != NULL && self->detail > 1)
	{
		left = g_new (gfloat, self->detail);
		keep = g_new (gfloat, self->detail);
		if (position != NULL)
			(void) patch_weights (self, position, MIN (radius, 1e6), left);
		for (i = 0; i < self->detail; i++)
			left[i] = position == NULL || left[i] > 0.0f ? (gfloat) amount : 0.0f;
	}
	else if (position != NULL)
	{
		part = CLAMP (G_PI * radius * radius / self->area, 0.0, 1.0);
	}

	for (i = self->n_layers; i > 0; i--)
	{
		Layer        *layer = &self->layers[i - 1];
		const gdouble before = layer->amount.mean;

		if (left != NULL)
		{
			slot_need_cells (self, &layer->amount, 0.0, 1000 + layer->kind);
			for (j = 0; j < self->detail; j++)
			{
				const gfloat there = layer->amount.cells[j];
				const gfloat take = MIN (there, left[j]);

				keep[j] = there > 0.0f ? (there - take) / there : 1.0f;
				left[j] -= take;
			}
			layer_keep (self, layer, keep, 1.0);
		}
		else
		{
			const gdouble there = layer->amount.mean / layer->amount.cover;
			const gdouble take = MIN (there, amount);

			layer_keep (self, layer, NULL, there > 0.0 ? 1.0 - part * take / there : 1.0);
			amount -= take;
		}
		off += (before - layer->amount.mean) * self->area;
	}
	return off + tidy (self);
}

/* ==========================================================================
 * Detail
 * ========================================================================== */

static void
slot_to_detail (LrgCondition *self,
                Slot         *slot,
                guint         detail,
                gdouble       initial,
                gboolean      is_level)
{
	gfloat *cells;

	if (slot->cells == NULL)
		return;
	if (detail == 1)
	{
		/* a level keeps the mean; how it was spread is told by the cover */
		slot_measure (self, slot, initial);
		slot_clear (slot);
		return;
	}
	cells = detail < self->detail ? gather (self, slot->cells, self->detail, detail) : refine (self, slot->cells, self->detail, detail);
	g_free (slot->cells);
	slot->cells = cells;
}

void
lrg_condition_set_detail (LrgCondition *self,
                          guint         detail)
{
	guint i;

	g_return_if_fail (self != NULL);

	if (self->surface == NULL)
		return;
	detail = _lrg_condition_surface_detail (self->surface, MAX (detail, 1));
	if (detail == self->detail)
		return;
	for (i = 0; i < self->n_values; i++)
	{
		const LrgConditionChannel *def = lrg_condition_kinds_get_channel (self->kinds, self->values[i].channel);

		slot_to_detail (self, &self->values[i].slot, detail, def->initial, def->is_level);
	}
	for (i = 0; i < self->n_layers; i++)
	{
		slot_to_detail (self, &self->layers[i].amount, detail, 0.0, FALSE);
		slot_to_detail (self, &self->layers[i].moist, detail, 0.0, FALSE);
	}
	self->detail = detail;
	if (detail == 1)
		return;

	/* what was one record gets spots again */
	for (i = 0; i < self->n_values; i++)
		if (self->values[i].slot.cells == NULL && self->values[i].slot.cover < 0.995f)
			slot_need_cells (self, &self->values[i].slot,
			                 lrg_condition_kinds_get_channel (self->kinds, self->values[i].channel)->initial,
			                 self->values[i].channel);
	for (i = 0; i < self->n_layers; i++)
	{
		Layer *layer = &self->layers[i];

		if (layer->amount.cells == NULL && layer->amount.cover < 0.995f)
			slot_need_cells (self, &layer->amount, 0.0, 1000 + layer->kind);
		if (layer->moist.cells == NULL && layer->moist.cover < 0.995f)
			slot_need_cells (self, &layer->moist, 0.0, 1000 + layer->kind);
	}
}

/* ==========================================================================
 * Time
 * ========================================================================== */

/* What a spell does to something that soaks, by second. */
typedef struct
{
	gdouble duration;
	gdouble rain;       /* kg/(m2 s) that go in */
	gdouble drying;     /* kg/(m2 s) from a full spot */
	gdouble rain_time;
	gdouble showers;
	gdouble damp_time;
} Soaking;

static void
soaking_of (const LrgConditionSpell  *spell,
            const LrgConditionTraits *traits,
            gdouble                   shelter,
            gdouble                   rate,
            Soaking                  *out)
{
	out->duration = spell->duration;
	out->rain = spell->rain * (1.0 - shelter) * (1.0 - traits->refusal) / spell->duration;
	out->drying = spell->drying * traits->sides * rate / spell->duration;
	out->rain_time = out->rain > 0.0 ? spell->rain_time : 0.0;
	out->showers = spell->showers;
	out->damp_time = spell->damp_time;
}

/*
 * One spot over one spell, whole: dW/dt = R - e min (1, W / Wc), 0 <= W <= C.
 * Above Wc it is a straight line, below it goes to R Wc / e by an exponential.
 */
static gdouble
soak (gdouble        w,
      const Soaking *s,
      gdouble        capacity,
      gdouble        critical,
      gdouble       *dripped,
      gdouble       *dried)
{
	const gdouble before = w;
	gdouble       off = 0.0;
	gdouble       left = s->duration;
	guint         turn;

	if (w > capacity)
	{
		off = w - capacity;
		w = capacity;
	}
	for (turn = 0; turn < 4 && left > 0.0; turn++)
	{
		if (w > critical || (w == critical && s->rain >= s->drying))
		{
			const gdouble net = s->rain - s->drying;
			const gdouble end = net >= 0.0 ? capacity : critical;
			const gdouble until = net != 0.0 ? (end - w) / net : G_MAXDOUBLE;

			if (until > left)
			{
				w += net * left;
				left = 0.0;
			}
			else
			{
				w = end;
				left -= until;
				if (net >= 0.0)
				{
					off += net * left;
					left = 0.0;
				}
			}
		}
		else if (s->drying > 0.0)
		{
			const gdouble goal = s->rain * critical / s->drying;
			const gdouble k = s->drying / critical;

			if (goal > critical)
			{
				const gdouble until = log ((goal - w) / (goal - critical)) / k;

				if (until < left)
				{
					w = critical;
					left -= until;
					continue;
				}
			}
			w = goal + (w - goal) * exp (-k * left);
			left = 0.0;
		}
		else
		{
			const gdouble until = s->rain > 0.0 ? (critical - w) / s->rain : G_MAXDOUBLE;

			if (until > left)
			{
				w += s->rain * left;
				left = 0.0;
			}
			else
			{
				w = critical;
				left -= until;
			}
		}
	}
	w = CLAMP (w, 0.0, capacity);
	*dripped += off;
	*dried += before + s->rain * s->duration - w - off;
	return w;
}

/* How long a spot stays wet that nothing is added to. */
static gdouble
time_to_dry (gdouble w,
             gdouble drying,
             gdouble critical)
{
	const gdouble dry = 0.05 * critical;

	if (w <= dry)
		return 0.0;
	if (!(drying > 0.0))
		return G_MAXDOUBLE;
	return (MAX (w - critical, 0.0) + critical * log (MIN (w, critical) / dry)) / drying;
}

/* How long it was damp in a spell: by the air and rain, or because it was wet. */
static gdouble
damp_for (gdouble        w,
          const Soaking *s,
          gdouble        capacity,
          gdouble        critical)
{
	gdouble wet = MIN (time_to_dry (w, s->drying, critical), s->duration);

	if (s->rain_time > 0.0)
	{
		/* what is after the last of the rain counts with the next spell */
		const gdouble showers = s->rain_time < 0.999 * s->duration ? s->showers : 0.0;
		const gdouble each = MIN (s->rain * s->duration / MAX (showers, 1.0), capacity);
		const gdouble after = MIN (time_to_dry (each, s->drying, critical), s->duration);

		wet += s->rain_time + showers * after;
		/* showers that were taken together leave some water in the mean, which the next
		 * spell will count as wet once more */
		if (showers > 0.0 && s->rain < s->drying)
			wet = MAX (wet - MIN (time_to_dry (s->rain * critical / s->drying, s->drying, critical), after), s->rain_time);
	}
	wet = MIN (wet, s->duration);
	return wet + s->damp_time * (1.0 - wet / s->duration);
}

/* What is too much goes from the highest spots to the lowest in one go, and fills
 * those on its way. */
static void
run_down (const LrgConditionLevel *level,
          gfloat                  *w,
          gfloat                   capacity)
{
	guint32 from = G_MAXUINT32;
	gfloat  excess = 0.0f;
	guint   i;

	for (i = 0; i < level->n_down; i++)
	{
		const guint32 link = level->down[i];
		const guint32 a = level->link[2 * link];

		if (a != from)
		{
			from = a;
			excess = MAX (w[a] - capacity, 0.0f);
			w[a] -= excess;
			excess *= level->area[a];
		}
		if (excess > 0.0f)
			w[level->link[2 * link + 1]] += excess * level->fall[link] / level->area[level->link[2 * link + 1]];
	}
}

/*
 * Small steps over the spots of one detail: it spreads the faster the wetter it is
 * (D = Dmax (W / C)^3, so that a spot has an edge and comes to rest), what is too
 * much runs down, and falls off where nothing is lower.
 */
static void
soak_steps (const LrgConditionLevel  *level,
            gfloat                   *w,
            const Soaking            *s,
            const LrgConditionTraits *traits,
            guint                     steps,
            gdouble                  *dripped,
            gdouble                  *dried)
{
	const gdouble      dt = s->duration / steps;
	const gfloat       capacity = (gfloat) traits->capacity;
	const gfloat       critical = (gfloat) (traits->critical * traits->capacity);
	const gfloat       rain = (gfloat) (s->rain * dt);
	const gfloat       dry = (gfloat) (s->drying * dt);
	const gfloat       tail = (gfloat) exp (-s->drying * dt / critical);
	const gfloat       spread = (gfloat) (traits->spread * dt);
	const gfloat       fall = (gfloat) (1.0 - exp (-dt / DRIP_TIME));
	/* in a step longer than from one spot to the next it runs all the way */
	const gboolean     far_down = level->n_links > 0 && dt > 1.01 * level->step[0] / RUN_SPEED;
	g_autofree gfloat *flow = g_new (gfloat, level->n);
	g_autofree gfloat *wet = g_new (gfloat, level->n);
	guint              step;
	guint              i;

	for (step = 0; step < steps; step++)
	{
		gdouble off = 0.0;
		gdouble air = 0.0;

		if (far_down)
			run_down (level, w, capacity);
		memset (flow, 0, sizeof (gfloat) * level->n);
		for (i = 0; i < level->n; i++)
		{
			const gfloat full = MIN (w[i] / capacity, 1.0f);

			wet[i] = full * full * full * spread;
		}
		for (i = 0; i < level->n_links; i++)
		{
			const guint32 a = level->link[2 * i];
			const guint32 b = level->link[2 * i + 1];
			const gfloat  small = MIN (level->area[a], level->area[b]);
			gfloat        f;

			if (w[a] == 0.0f && w[b] == 0.0f)
				continue;
			/* never more than an eighth of the difference: stable at any step */
			f = MIN (MAX (wet[a], wet[b]) * level->reach[i], 0.12f * small) * (MIN (w[a], capacity) - MIN (w[b], capacity));
			if (!far_down && w[a] > capacity && level->fall[i] > 0.0f)
				f += (w[a] - capacity) * level->area[a] * level->fall[i] * MIN ((gfloat) (RUN_SPEED * dt) / level->step[i], 0.9f);
			flow[a] -= f;
			flow[b] += f;
		}
		for (i = 0; i < level->n; i++)
		{
			gfloat v = w[i] + flow[i] / level->area[i];
			gfloat after;

			if (v <= 0.0f && rain == 0.0f)
			{
				/* rounding, taken from the air */
				air += (gdouble) v * level->area[i];
				w[i] = 0.0f;
				continue;
			}
			v += rain;
			if (v > capacity && level->lowest[i])
			{
				const gfloat drop = (v - capacity) * fall;

				off += (gdouble) drop * level->area[i];
				v -= drop;
			}
			after = v > critical ? MAX (v - dry, critical * tail) : v * tail;
			if (after < 1e-7f)
				after = 0.0f;
			air += (gdouble) (v - after) * level->area[i];
			w[i] = after;
		}
		*dripped += off;
		*dried += air;
	}
}

/* Everything as if it were on @coarse spots; what was finer keeps its shape within
 * each of them. */
static void
slot_from_coarse (const LrgCondition *self,
                  Slot               *slot,
                  const gfloat       *was,
                  const gfloat       *now,
                  guint               coarse,
                  gdouble             initial)
{
	guint i;

	for (i = 0; i < self->detail; i++)
	{
		const guint k = _lrg_condition_parent (i, self->detail, coarse);

		slot->cells[i] = was[k] > 0.0f ? slot->cells[i] / was[k] * now[k] : now[k];
	}
	slot_measure (self, slot, initial);
}

/* A step that is right for spreading takes an eighth of the difference to the next
 * spot; four times that is still good. */
static gdouble
longest_step (const LrgCondition       *self,
              guint                     detail,
              const LrgConditionTraits *traits)
{
	return traits->spread > 0.0 ? MIN (0.5 * self->area / detail / traits->spread, 600.0) : 600.0;
}

static guint
steps_for (const LrgCondition       *self,
           guint                     detail,
           const LrgConditionTraits *traits,
           const gfloat             *w,
           const Soaking            *s)
{
	gdouble step = 0.25 * longest_step (self, detail, traits);
	guint   i;

	/* what runs goes from spot to spot */
	for (i = 0; i < detail; i++)
		if (w[i] > traits->capacity)
		{
			step = MIN (step, sqrt (self->area / detail) / RUN_SPEED);
			break;
		}
	return (guint) CLAMP (ceil (s->duration / step), 1.0, LRG_CONDITION_STEPS);
}

/* Lets a channel soak and dry.  @damp gets for each of @coarse spots how long it was
 * damp; for one when it is alike everywhere. */
static void
advance_soak (LrgCondition             *self,
              guint                     channel,
              gdouble                   rate,
              const LrgConditionTraits *traits,
              GArray                   *spells,
              const LrgConditionSpell  *sum,
              gdouble                   shelter,
              LrgConditionFlows        *flows,
              gdouble                 **damp,
              guint                    *n_damp)
{
	const gdouble capacity = traits->capacity;
	const gdouble critical = traits->capacity * traits->critical;
	Slot         *slot = find_slot (self, channel);
	Soaking       s;
	gdouble       before;
	gdouble       off = 0.0;
	gdouble       air = 0.0;
	guint         i;
	guint         j;

	/* rain is water */
	if (channel != (guint) lrg_condition_kinds_find_channel (self->kinds, LRG_CONDITION_WATER))
		shelter = 1.0;
	*n_damp = 1;
	(*damp)[0] = 0.0;
	if (slot == NULL && !(sum->rain * (1.0 - shelter) * (1.0 - traits->refusal) > 0.0))
	{
		for (i = 0; i < spells->len; i++)
			(*damp)[0] += g_array_index (spells, LrgConditionSpell, i).damp_time;
		return;
	}
	slot = need_slot (self, channel);
	before = slot->mean;

	if (slot->cells == NULL)
	{
		/* two parts: that which was wet, and the rest */
		const gdouble part = slot->cover;
		gdouble       w[2];
		gdouble       share[2];

		w[0] = slot->mean / part;
		w[1] = 0.0;
		share[0] = part;
		share[1] = 1.0 - part;
		for (j = 0; j < 2; j++)
		{
			gdouble drip = 0.0;
			gdouble dry = 0.0;

			for (i = 0; i < spells->len; i++)
			{
				soaking_of (&g_array_index (spells, LrgConditionSpell, i), traits, shelter, rate, &s);
				(*damp)[0] += share[j] * damp_for (w[j], &s, capacity, critical);
				w[j] = soak (w[j], &s, capacity, critical, &drip, &dry);
			}
			off += share[j] * drip * self->area;
			air += share[j] * dry * self->area;
		}
		slot->mean = share[0] * w[0] + share[1] * w[1];
		slot->cover = 1.0f;
		if (slot->mean > 0.0)
			slot->cover = (gfloat) CLAMP (slot->mean * slot->mean / (share[0] * w[0] * w[0] + share[1] * w[1] * w[1]), 1e-6, 1.0);
	}
	else
	{
		guint coarse = self->detail;

		/* as finely as the steps allow */
		while (sum->duration > longest_step (self, coarse, traits) * LRG_CONDITION_STEPS && coarse > LRG_CONDITION_COARSE)
			coarse = MAX (_lrg_condition_coarser (coarse), _lrg_condition_surface_detail (self->surface, LRG_CONDITION_COARSE));
		if (coarse == self->detail && sum->duration <= longest_step (self, coarse, traits) * LRG_CONDITION_STEPS)
		{
			soaking_of (sum, traits, shelter, rate, &s);
			(*damp)[0] = damp_for (slot->mean, &s, capacity, critical);
			soak_steps (level_of (self), slot->cells, &s, traits, steps_for (self, coarse, traits, slot->cells, &s), &off, &air);
			slot_measure (self, slot, 0.0);
		}
		else
		{
			const LrgConditionLevel *level = _lrg_condition_surface_level (self->surface, coarse);
			g_autofree gfloat       *was = gather (self, slot->cells, self->detail, coarse);
			g_autofree gfloat       *now = g_memdup2 (was, sizeof (gfloat) * coarse);
			guint                    steps = 0;

			*damp = g_renew (gdouble, *damp, coarse);
			memset (*damp, 0, sizeof (gdouble) * coarse);
			*n_damp = coarse;
			for (i = 0; i < spells->len; i++)
			{
				soaking_of (&g_array_index (spells, LrgConditionSpell, i), traits, shelter, rate, &s);
				for (j = 0; j < coarse; j++)
					(*damp)[j] += damp_for (now[j], &s, capacity, critical);
				/* it spreads in the first hours; later it is where it is, or dry */
				if (steps < LRG_CONDITION_STEPS && s.duration < longest_step (self, coarse, traits) * LRG_CONDITION_STEPS)
				{
					const guint n = MIN (steps_for (self, coarse, traits, now, &s), LRG_CONDITION_STEPS - steps);

					soak_steps (level, now, &s, traits, n, &off, &air);
					steps += n;
					continue;
				}
				for (j = 0; j < coarse; j++)
				{
					gdouble drip = 0.0;
					gdouble dry = 0.0;

					now[j] = (gfloat) soak (now[j], &s, capacity, critical, &drip, &dry);
					off += drip * level->area[j];
					air += dry * level->area[j];
				}
			}
			slot_from_coarse (self, slot, was, now, coarse, 0.0);
		}
	}
	flows->dripped += off;
	flows->dried += air;
	/* what is there says what came */
	flows->soaked += MAX ((slot->mean - before) * self->area + off + air, 0.0);
}

/* v becomes a v + b, everywhere. */
static void
slot_affine (Slot   *slot,
             guint   n,
             gdouble a,
             gdouble b)
{
	guint i;

	slot->mean = a * slot->mean + b;
	if (slot->cells != NULL)
		for (i = 0; i < n; i++)
			slot->cells[i] = (gfloat) (a * slot->cells[i] + b);
}

/* Paint and oil keep water off: what share is open at each spot. */
static gfloat *
open_share (LrgCondition *self,
            gdouble      *all)
{
	gfloat *share = NULL;
	guint   i;
	guint   j;

	*all = 1.0;
	for (i = 0; i < self->n_layers; i++)
	{
		Layer        *layer = &self->layers[i];
		const gdouble seal = lrg_condition_kinds_get_layer (self->kinds, layer->kind)->seal;

		if (!(seal > 0.0))
			continue;
		if (layer->amount.cells == NULL)
		{
			*all *= 1.0 - layer->amount.cover * MIN (1.0, layer->amount.mean / layer->amount.cover / seal);
			continue;
		}
		if (share == NULL)
		{
			share = g_new (gfloat, self->detail);
			for (j = 0; j < self->detail; j++)
				share[j] = 1.0f;
		}
		for (j = 0; j < self->detail; j++)
			share[j] *= 1.0f - MIN (1.0f, layer->amount.cells[j] / (gfloat) seal);
	}
	return share;
}

/*
 * d = A t^b, with t the years of being damp: what is there says what t was, then
 * goes on.  So the thing has not to remember how long it was damp.
 */
static void
advance_corrode (LrgCondition             *self,
                 guint                     channel,
                 const LrgConditionTraits *traits,
                 const gdouble            *damp,
                 guint                     n_damp)
{
	const LrgConditionChannel *def = lrg_condition_kinds_get_channel (self->kinds, channel);
	const gdouble              unit = pow (traits->corrosion, 1.0 / RUST_POWER) / YEAR;
	const gdouble              most = MIN (traits->thickness, def->maximum);
	g_autofree gfloat         *open = NULL;
	gdouble                    open_all;
	gdouble                    longest = 0.0;
	Slot                      *slot;
	guint                      i;

	for (i = 0; i < n_damp; i++)
		longest = MAX (longest, damp[i]);
	if (!(traits->corrosion > 0.0) || !(longest > 0.0))
		return;
	open = open_share (self, &open_all);
	slot = need_slot (self, channel);
	if (open != NULL || n_damp > 1)
		slot_need_cells (self, slot, 0.0, channel);
	if (slot->cells == NULL)
	{
		const gdouble local = slot->mean / slot->cover;
		const gdouble was = pow (local, 1.0 / RUST_POWER);
		const gdouble more = unit * damp[0] * open_all;

		/* the part that had rust, and the rest */
		if (slot->cover < 0.995f)
		{
			const gdouble there = MAX (MIN (pow (was + more, RUST_POWER), most), local);
			const gdouble else_ = MIN (pow (more, RUST_POWER), most);
			const gdouble c = slot->cover;

			slot->mean = c * there + (1.0 - c) * else_;
			slot->cover = (gfloat) CLAMP (slot->mean * slot->mean / (c * there * there + (1.0 - c) * else_ * else_), 1e-6, 1.0);
		}
		else
		{
			slot->mean = MAX (MIN (pow (was + more, RUST_POWER), most), slot->mean);
		}
		return;
	}
	for (i = 0; i < self->detail; i++)
	{
		const gfloat more = (gfloat) (unit * damp[n_damp > 1 ? _lrg_condition_parent (i, self->detail, n_damp) : 0] * open_all)
		                    * (open != NULL ? open[i] : 1.0f);
		const gfloat v = slot->cells[i];

		if (more > 0.0f)
			slot->cells[i] = MAX (MIN (powf (powf (v, (gfloat) (1.0 / RUST_POWER)) + more, (gfloat) RUST_POWER), (gfloat) most), v);
	}
	slot_measure (self, slot, 0.0);
}

/* Layers dry, and rain takes some of what is wet, more of it and of the upper ones. */
static void
advance_layers (LrgCondition      *self,
                GArray            *spells,
                gdouble            shelter,
                LrgConditionFlows *flows)
{
	const guint coarse = self->surface != NULL && self->detail > 1
	                     ? _lrg_condition_surface_detail (self->surface, MIN (self->detail, LRG_CONDITION_COARSE)) : 1;
	gboolean    quiet = TRUE;
	guint       n = 1;
	guint       i;
	guint       j;
	guint       k;

	for (i = 0; i < self->n_layers; i++)
	{
		if (self->layers[i].amount.cells != NULL)
			n = coarse;
		if (self->layers[i].moist.mean > 0.0)
			quiet = FALSE;
	}
	for (i = 0; i < spells->len && shelter < 1.0; i++)
		if (g_array_index (spells, LrgConditionSpell, i).rain > 0.0f)
			quiet = FALSE;
	/* what is dry and not rained on stays */
	if (quiet)
		return;
	{
		g_autofree gfloat *was = g_new0 (gfloat, 4 * n * self->n_layers);
		gfloat            *now = was + 2 * n * self->n_layers;

		for (i = 0; i < self->n_layers; i++)
		{
			Layer *layer = &self->layers[i];
			guint  pass;

			for (pass = 0; pass < 2; pass++)
			{
				const Slot *slot = pass == 0 ? &layer->amount : &layer->moist;
				gfloat     *to = was + (2 * i + pass) * n;

				if (slot->cells != NULL)
				{
					g_autofree gfloat *some = gather (self, slot->cells, self->detail, n);

					memcpy (to, some, sizeof (gfloat) * n);
				}
				else
				{
					/* as thick as it is where it is */
					for (k = 0; k < n; k++)
						to[k] = (gfloat) (n == 1 ? slot->mean / layer->amount.cover : slot->mean);
				}
			}
		}
		memcpy (now, was, sizeof (gfloat) * 2 * n * self->n_layers);
		for (k = 0; k < n; k++)
			for (j = 0; j < spells->len; j++)
			{
				const LrgConditionSpell *spell = &g_array_index (spells, LrgConditionSpell, j);
				const gdouble            rain = spell->rain * (1.0 - shelter);
				gdouble                  above = 1.0;

				for (i = self->n_layers; i > 0; i--)
				{
					const LrgConditionLayerKind *kind = lrg_condition_kinds_get_layer (self->kinds, self->layers[i - 1].kind);
					gfloat                      *amount = now + 2 * (i - 1) * n + k;
					gfloat                      *moist = now + (2 * (i - 1) + 1) * n + k;
					gdouble                      wet;
					gdouble                      keep;

					if (*amount <= 0.0f)
						continue;
					wet = CLAMP (*moist / *amount, 0.0, 1.0);
					if (wet > 0.0)
						wet *= kind->moisture > 0.0 ? exp (-spell->drying / (kind->moisture * *amount)) : 0.0;
					keep = rain > 0.0 ? exp (-rain * above * (wet * kind->wash + (1.0 - wet) * kind->wash_dry)) : 1.0;
					/* 50 g on a square metre hide what is below from the rain */
					above *= 1.0 - MIN (1.0, *amount / 0.05);
					*amount = (gfloat) (*amount * keep);
					*moist = (gfloat) (*amount * wet);
				}
			}
		for (i = 0; i < self->n_layers; i++)
		{
			Layer        *layer = &self->layers[i];
			const gdouble before = layer->amount.mean;
			guint         pass;

			for (pass = 0; pass < 2; pass++)
			{
				Slot         *slot = pass == 0 ? &layer->amount : &layer->moist;
				const gfloat *old = was + (2 * i + pass) * n;
				const gfloat *new = now + (2 * i + pass) * n;

				if (slot->cells == NULL && n > 1 && slot->mean > 0.0)
					slot_need_cells (self, slot, 0.0, 1000 + layer->kind);
				if (slot->cells != NULL)
					slot_from_coarse (self, slot, old, new, n, 0.0);
				else if (old[0] > 0.0f)
					slot->mean *= (gdouble) new[0] / old[0];
			}
			flows->washed += (before - layer->amount.mean) * self->area;
		}
	}
}

static void
sane_traits (const LrgConditionTraits *given,
             LrgConditionTraits       *traits)
{
#define SANE(field, least, most, otherwise) \
	traits->field = isfinite (given->field) ? CLAMP (given->field, least, most) : (otherwise)
	SANE (thickness, 1e-6, 1e3, 1e-3);
	SANE (warmth, 1.0, 1e12, 1e3);
	SANE (capacity, 1e-4, 1e6, 0.05);
	SANE (spread, 0.0, 1.0, 0.0);
	SANE (critical, 0.01, 1.0, 0.3);
	SANE (refusal, 0.0, 1.0, 0.0);
	SANE (corrosion, 0.0, 1e3, 0.0);
	SANE (sides, 0.0, 2.0, 1.0);
#undef SANE
}

void
lrg_condition_advance (LrgCondition             *self,
                       const LrgConditionTraits *given,
                       LrgConditionHistory      *history,
                       gdouble                   shelter,
                       gdouble                   time,
                       LrgConditionFlows        *flows)
{
	g_autoptr(GArray)  spells = NULL;
	g_autofree gdouble *damp = NULL;
	g_autofree gdouble *other_damp = NULL;
	LrgConditionTraits traits;
	LrgConditionFlows  mine = { 0.0, 0.0, 0.0, 0.0 };
	LrgConditionSpell  sum;
	guint              n_damp = 0;
	guint              n_channels;
	guint              i;
	guint              j;

	if (flows != NULL)
		*flows = mine;
	g_return_if_fail (self != NULL);
	g_return_if_fail (given != NULL);

	if (!(time > self->time) || !isfinite (time))
		return;
	sane_traits (given, &traits);
	shelter = isfinite (shelter) ? CLAMP (shelter, 0.0, 1.0) : 0.0;
	time = MIN (time, 1e12);
	spells = g_array_new (FALSE, FALSE, sizeof (LrgConditionSpell));
	if (history != NULL)
	{
		_lrg_condition_history_cut (history, self->time, time, spells);
	}
	else
	{
		LrgConditionSpell mild = { 0 };

		mild.duration = time - self->time;
		mild.temperature = 293.15f;
		mild.drying = (gfloat) (3e-5 * mild.duration);
		g_array_append_val (spells, mild);
	}
	memset (&sum, 0, sizeof sum);
	for (i = 0; i < spells->len; i++)
		_lrg_condition_spell_add (&sum, &g_array_index (spells, LrgConditionSpell, i));
	self->time = time;
	if (!(sum.duration > 0.0))
		return;

	damp = g_new0 (gdouble, 1);
	other_damp = g_new0 (gdouble, 1);
	n_channels = _lrg_condition_kinds_n_channels (self->kinds);
	/* being wet first: what rusts asks for it */
	for (i = 0; i < n_channels; i++)
	{
		const LrgConditionChannel *def = lrg_condition_kinds_get_channel (self->kinds, i);

		if (def->law != LRG_CONDITION_LAW_SOAK)
			continue;
		if (g_strcmp0 (def->name, LRG_CONDITION_WATER) == 0)
		{
			advance_soak (self, i, def->rate, &traits, spells, &sum, shelter, &mine, &damp, &n_damp);
		}
		else if (find_slot (self, i) != NULL)
		{
			guint n;

			advance_soak (self, i, def->rate, &traits, spells, &sum, shelter, &mine, &other_damp, &n);
		}
	}
	for (i = 0; i < n_channels; i++)
	{
		const LrgConditionChannelInfo *info = _lrg_condition_kinds_info (self->kinds, i);
		Slot                          *slot = find_slot (self, i);
		gdouble                        a = 1.0;
		gdouble                        b = 0.0;

		switch (info->def.law)
		{
		case LRG_CONDITION_LAW_FOLLOW:
			for (j = 0; j < spells->len; j++)
			{
				const LrgConditionSpell *spell = &g_array_index (spells, LrgConditionSpell, j);
				const gdouble            stay = exp (-spell->duration * AIR_HEAT * MAX (traits.sides, 0.1) / traits.warmth);

				a *= stay;
				b = b * stay + spell->temperature * (1.0 - stay);
			}
			if (slot != NULL || fabs (a * info->def.initial + b - info->def.initial) > 0.5 * info->def.precision)
			{
				slot = need_slot (self, i);
				slot_affine (slot, self->detail, a, b);
				/* long after, all of it is alike */
				if (a < 1e-6)
					slot_clear (slot);
				if (slot->cells == NULL)
					slot->cover = 1.0f;
			}
			break;
		case LRG_CONDITION_LAW_FADE:
			a = exp2 (-sum.duration / info->def.rate);
			if (slot != NULL)
				slot_affine (slot, self->detail, a, info->def.initial * (1.0 - a));
			break;
		case LRG_CONDITION_LAW_CORRODE:
			if (n_damp > 0)
				advance_corrode (self, i, &traits, damp, n_damp);
			break;
		case LRG_CONDITION_LAW_CUSTOM:
			slot = need_slot (self, i);
			for (j = 0; j < spells->len; j++)
			{
				const LrgConditionSpell *spell = &g_array_index (spells, LrgConditionSpell, j);
				guint                    k;

				if (slot->cells == NULL)
				{
					const gdouble v = info->func (slot->mean, spell, info->user_data);

					if (isfinite (v))
						slot->mean = CLAMP (v, info->def.minimum, info->def.maximum);
					continue;
				}
				for (k = 0; k < self->detail; k++)
				{
					const gdouble v = info->func (slot->cells[k], spell, info->user_data);

					if (isfinite (v))
						slot->cells[k] = (gfloat) CLAMP (v, info->def.minimum, info->def.maximum);
				}
			}
			slot_measure (self, slot, info->def.initial);
			break;
		case LRG_CONDITION_LAW_NONE:
		case LRG_CONDITION_LAW_SOAK:
		default:
			break;
		}
	}
	advance_layers (self, spells, shelter, &mine);
	mine.washed += tidy (self);
	if (flows != NULL)
		*flows = mine;
}

/* ==========================================================================
 * Bytes
 * ========================================================================== */

/* Rounds up or down by chance, always the same one: what is saved a hundred times
 * while a little is added each time must not lose it. */
static gint64
in_steps (gdouble value,
          gdouble step,
          guint64 salt)
{
	guint64 h = salt * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15);

	h ^= h >> 32;
	h *= G_GUINT64_CONSTANT (0xd6e8feb86659fd93);
	h ^= h >> 32;
	return (gint64) floor (value / step + 1e-6 + (gdouble) (h >> 12) / 4503599627370496.0 * 0.999998);
}

/* Runs of the same byte, and bytes. */
static void
put_plane (GByteArray   *out,
           const guint8 *bytes,
           guint         n)
{
	guint i = 0;

	while (i < n)
	{
		guint run = 1;
		guint odd;

		while (i + run < n && bytes[i + run] == bytes[i])
			run++;
		if (run >= 3)
		{
			_lrg_condition_put_uint (out, (guint64) run << 1 | 1);
			g_byte_array_append (out, bytes + i, 1);
			i += run;
			continue;
		}
		odd = i + run;
		while (odd < n && !(odd + 2 < n && bytes[odd] == bytes[odd + 1] && bytes[odd] == bytes[odd + 2]))
			odd++;
		_lrg_condition_put_uint (out, (guint64) (odd - i) << 1);
		g_byte_array_append (out, bytes + i, odd - i);
		i = odd;
	}
}

static gboolean
get_plane (const guint8 **data,
           const guint8  *end,
           guint8        *bytes,
           guint          n)
{
	guint i = 0;

	while (i < n)
	{
		guint64 v;
		guint64 run;

		if (!_lrg_condition_get_uint (data, end, &v))
			return FALSE;
		run = v >> 1;
		if (run == 0 || run > n - i)
			return FALSE;
		if ((v & 1) != 0)
		{
			if (*data >= end)
				return FALSE;
			memset (bytes + i, *(*data)++, run);
		}
		else
		{
			if ((guint64) (end - *data) < run)
				return FALSE;
			memcpy (bytes + i, *data, run);
			*data += run;
		}
		i += (guint) run;
	}
	return TRUE;
}

static void
put_slot (const LrgCondition *self,
          GByteArray         *out,
          const Slot         *slot,
          guint               key,
          gdouble             precision,
          gdouble             initial)
{
	const gboolean covers = slot->cells == NULL && slot->cover < 0.995f;
	const guint64  salt = (guint64) (gint64) (self->time * 16.0) * 131 + key * 7 + self->seed;

	_lrg_condition_put_uint (out, (guint64) key << 2 | (slot->cells != NULL ? 2 : 0) | (covers ? 1 : 0));
	_lrg_condition_put_uint (out, _lrg_condition_zigzag (in_steps (slot->mean - initial, precision, salt)));
	if (covers)
	{
		/* by the root, so that small stains stay small */
		const guint8 cover = (guint8) CLAMP (sqrtf (slot->cover) * 255.0f + 0.5f, 1.0f, 255.0f);

		g_byte_array_append (out, &cover, 1);
	}
	if (slot->cells != NULL)
	{
		g_autofree guint8 *bytes = g_new (guint8, self->detail);
		gfloat             least = G_MAXFLOAT;
		gfloat             most = -G_MAXFLOAT;
		guint              i;

		for (i = 0; i < self->detail; i++)
		{
			least = MIN (least, slot->cells[i]);
			most = MAX (most, slot->cells[i]);
		}
		for (i = 0; i < self->detail; i++)
			bytes[i] = most > least ? (guint8) ((slot->cells[i] - least) / (most - least) * 255.0f + 0.5f) : 0;
		_lrg_condition_put_float (out, least);
		_lrg_condition_put_float (out, most);
		put_plane (out, bytes, self->detail);
	}
}

/* @detail: that of the planes; @self has another one when its shape has changed. */
static gboolean
get_slot (LrgCondition  *self,
          const guint8 **data,
          const guint8  *end,
          guint          detail,
          gdouble        precision,
          gdouble        initial,
          gdouble        minimum,
          gdouble        maximum,
          guint          flags,
          Slot          *slot)
{
	guint64 v;

	slot->cells = NULL;
	slot->cover = 1.0f;
	if (!_lrg_condition_get_uint (data, end, &v))
		return FALSE;
	slot->mean = initial + (gdouble) _lrg_condition_unzigzag (v) * precision;
	slot->mean = CLAMP (slot->mean, minimum, maximum);
	if ((flags & 1) != 0)
	{
		if (*data >= end || **data == 0)
			return FALSE;
		slot->cover = (gfloat) (**data) / 255.0f * (gfloat) (**data) / 255.0f;
		(*data)++;
	}
	if ((flags & 2) != 0)
	{
		g_autofree guint8 *bytes = NULL;
		gdouble            least;
		gdouble            most;
		gdouble            sum = 0.0;
		gdouble            squares = 0.0;
		guint              i;

		/* a run says at most what is left; so nobody can ask for memory with nothing */
		if (detail < 2 || detail > LRG_CONDITION_MAX_CELLS || !_lrg_condition_get_float (data, end, &least)
		    || !_lrg_condition_get_float (data, end, &most) || most < least || least < minimum - 1e-3 * fabs (minimum)
		    || most > maximum + 1e-3 * fabs (maximum))
			return FALSE;
		bytes = g_new (guint8, detail);
		if (!get_plane (data, end, bytes, detail))
			return FALSE;
		if (self->surface != NULL && self->detail == detail)
		{
			const LrgConditionLevel *level = level_of (self);
			gdouble                  area = 0.0;

			slot->cells = g_new (gfloat, detail);
			for (i = 0; i < detail; i++)
			{
				slot->cells[i] = (gfloat) (least + (most - least) * bytes[i] / 255.0);
				sum += (gdouble) slot->cells[i] * level->area[i];
				area += level->area[i];
			}
			sum /= area;
			/* the record knows the amount; the spots only how it lies */
			for (i = 0; i < detail; i++)
				if (minimum >= 0.0 && sum > 0.0 && least >= 0.0)
					slot->cells[i] = (gfloat) (slot->cells[i] * slot->mean / sum);
				else
					slot->cells[i] += (gfloat) (slot->mean - sum);
			{
				const gdouble mean = slot->mean;

				slot_measure (self, slot, initial);
				slot->mean = mean;
			}
		}
		else
		{
			for (i = 0; i < detail; i++)
			{
				const gdouble u = least + (most - least) * bytes[i] / 255.0 - initial;

				sum += u;
				squares += u * u;
			}
			slot->cover = squares > 0.0 ? (gfloat) CLAMP (sum * sum / (squares * detail), 1e-6, 1.0) : 1.0f;
		}
	}
	return TRUE;
}

GBytes *
lrg_condition_to_bytes (const LrgCondition *self)
{
	GByteArray *out;
	guint8      version = FORMAT;
	gboolean    planes = FALSE;
	guint       i;

	g_return_val_if_fail (self != NULL, NULL);

	out = g_byte_array_sized_new (32);
	for (i = 0; i < self->n_values; i++)
		planes |= self->values[i].slot.cells != NULL;
	for (i = 0; i < self->n_layers; i++)
		planes |= self->layers[i].amount.cells != NULL || self->layers[i].moist.cells != NULL;
	version |= (guint8) (planes ? 0x80 : 0) | (guint8) (self->seed != 0 ? 0x40 : 0);
	g_byte_array_append (out, &version, 1);
	_lrg_condition_put_uint (out, _lrg_condition_zigzag ((gint64) floor (self->time * 8.0 + 0.5)));
	if (self->seed != 0)
		_lrg_condition_put_uint (out, self->seed);
	if (planes)
		_lrg_condition_put_uint (out, self->detail);
	_lrg_condition_put_uint (out, (guint64) self->n_values << 3 | self->n_layers);
	for (i = 0; i < self->n_values; i++)
	{
		const LrgConditionChannel *def = lrg_condition_kinds_get_channel (self->kinds, self->values[i].channel);

		put_slot (self, out, &self->values[i].slot, self->values[i].channel, def->precision, def->initial);
	}
	for (i = 0; i < self->n_layers; i++)
	{
		const LrgConditionLayerKind *kind = lrg_condition_kinds_get_layer (self->kinds, self->layers[i].kind);
		const gboolean               wet = self->layers[i].moist.mean > 0.0;

		put_slot (self, out, &self->layers[i].amount, (guint) (self->layers[i].kind << 1) | (wet ? 1 : 0), kind->precision, 0.0);
		if (wet)
			put_slot (self, out, &self->layers[i].moist, 0, kind->precision, 0.0);
	}
	return g_byte_array_free_to_bytes (out);
}

LrgCondition *
lrg_condition_new_from_bytes (LrgConditionKinds    *kinds,
                              LrgConditionSurface  *surface,
                              gdouble               area,
                              GBytes               *bytes,
                              GError              **error)
{
	g_autoptr(LrgCondition) self = NULL;
	const guint8           *data;
	const guint8           *end;
	const gchar            *wrong = "it ends too early, or a number is out of range";
	gsize                   size;
	guint64                 v;
	guint64                 n_values;
	guint64                 n_layers;
	guint64                 detail = 1;
	guint8                  version;
	guint                   i;

	g_return_val_if_fail (LRG_IS_CONDITION_KINDS (kinds), NULL);
	g_return_val_if_fail (surface == NULL || LRG_IS_CONDITION_SURFACE (surface), NULL);
	g_return_val_if_fail (bytes != NULL, NULL);

	self = surface != NULL ? lrg_condition_new_on (kinds, surface, 0.0) : lrg_condition_new (kinds, area, 0.0);
	data = g_bytes_get_data (bytes, &size);
	end = data + size;
	if (size < 3)
		goto broken;
	version = *data++;
	if ((version & 0x3f) != FORMAT)
	{
		wrong = "it is of another version";
		goto broken;
	}
	if (!_lrg_condition_get_uint (&data, end, &v))
		goto broken;
	self->time = (gdouble) _lrg_condition_unzigzag (v) / 8.0;
	if (!(fabs (self->time) <= 1e12))
		goto broken;
	if ((version & 0x40) != 0)
	{
		if (!_lrg_condition_get_uint (&data, end, &v))
			goto broken;
		self->seed = (guint32) v;
	}
	if ((version & 0x80) != 0 && (!_lrg_condition_get_uint (&data, end, &detail) || detail < 1 || detail > LRG_CONDITION_MAX_CELLS))
		goto broken;
	if (surface != NULL && (version & 0x80) != 0)
		self->detail = _lrg_condition_surface_detail (surface, (guint) detail);
	if (!_lrg_condition_get_uint (&data, end, &v))
		goto broken;
	n_values = v >> 3;
	n_layers = v & 7;
	if (n_values > _lrg_condition_kinds_n_channels (kinds) || n_layers > LRG_CONDITION_MAX_LAYERS)
		goto broken;
	self->values = g_new0 (Value, n_values);
	self->layers = g_new0 (Layer, n_layers);
	for (i = 0; i < n_values; i++)
	{
		const LrgConditionChannel *def;
		Slot                       slot;

		if (!_lrg_condition_get_uint (&data, end, &v) || (v >> 2) >= _lrg_condition_kinds_n_channels (kinds)
		    || find_slot (self, (guint) (v >> 2)) != NULL)
			goto broken;
		def = lrg_condition_kinds_get_channel (kinds, (guint) (v >> 2));
		if (!get_slot (self, &data, end, (guint) detail, def->precision, def->initial, def->minimum, def->maximum, (guint) (v & 3), &slot))
			goto broken;
		self->values[i].channel = (guint) (v >> 2);
		self->values[i].slot = slot;
		self->n_values++;
	}
	for (i = 0; i < n_layers; i++)
	{
		const LrgConditionLayerKind *kind;
		Layer                       *layer = &self->layers[i];
		gboolean                     wet;

		if (!_lrg_condition_get_uint (&data, end, &v) || (v >> 3) >= _lrg_condition_kinds_n_layers (kinds))
			goto broken;
		layer->kind = (guint) (v >> 3);
		wet = (v & 4) != 0;
		kind = lrg_condition_kinds_get_layer (kinds, layer->kind);
		layer->moist.cover = 1.0f;
		if (!get_slot (self, &data, end, (guint) detail, kind->precision, 0.0, 0.0, 1e15, (guint) (v & 3), &layer->amount))
			goto broken;
		self->n_layers++;
		if (wet && (!_lrg_condition_get_uint (&data, end, &v) || (v >> 2) != 0
		            || !get_slot (self, &data, end, (guint) detail, kind->precision, 0.0, 0.0, 1e15, (guint) (v & 3), &layer->moist)))
			goto broken;
	}
	if (data != end)
	{
		wrong = "there is more than there should be";
		goto broken;
	}
	return g_steal_pointer (&self);

broken:
	g_set_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_CORRUPT, "the state of a thing cannot be read: %s", wrong);
	return NULL;
}

gboolean
_lrg_condition_has_spots (const LrgCondition *self)
{
	guint i;

	for (i = 0; i < self->n_values; i++)
		if (self->values[i].slot.cells != NULL)
			return TRUE;
	for (i = 0; i < self->n_layers; i++)
		if (self->layers[i].amount.cells != NULL)
			return TRUE;
	return FALSE;
}

static gboolean
slots_alike (const LrgCondition *a,
             const Slot         *x,
             const Slot         *y,
             gdouble             small)
{
	guint i;

	if (fabs (x->mean - y->mean) > small)
		return FALSE;
	if (x->cells == NULL && y->cells == NULL)
		return fabsf (x->cover - y->cover) * fabs (x->mean) / MAX (MIN (x->cover, y->cover), 1e-6f) <= small;
	for (i = 0; i < a->detail; i++)
		if (fabs ((x->cells != NULL ? x->cells[i] : x->mean) - (y->cells != NULL ? y->cells[i] : y->mean)) > small)
			return FALSE;
	return TRUE;
}

gboolean
_lrg_condition_is_like (const LrgCondition *a,
                        const LrgCondition *b,
                        gdouble             steps)
{
	guint i;

	if (a->n_layers != b->n_layers)
		return FALSE;
	for (i = 0; i < _lrg_condition_kinds_n_channels (a->kinds); i++)
	{
		const LrgConditionChannel *def = lrg_condition_kinds_get_channel (a->kinds, i);
		const Slot                 none = { def->initial, 1.0f, NULL };
		const Slot                *x = find_slot (a, i);
		const Slot                *y = find_slot (b, i);

		if (x == NULL && y == NULL)
			continue;
		x = x != NULL ? x : &none;
		y = y != NULL ? y : &none;
		if (a->detail != b->detail && (x->cells != NULL || y->cells != NULL))
			return FALSE;
		if (!slots_alike (a, x, y, steps * def->precision))
			return FALSE;
	}
	for (i = 0; i < a->n_layers; i++)
	{
		const gdouble small = steps * lrg_condition_kinds_get_layer (a->kinds, a->layers[i].kind)->precision;

		if (a->layers[i].kind != b->layers[i].kind || (a->detail != b->detail && a->layers[i].amount.cells != NULL)
		    || !slots_alike (a, &a->layers[i].amount, &b->layers[i].amount, small)
		    || fabs (a->layers[i].moist.mean - b->layers[i].moist.mean) > small)
			return FALSE;
	}
	return TRUE;
}

static gdouble
slot_peak (const LrgCondition *self,
           const Slot         *slot,
           gdouble             initial)
{
	gdouble peak = fabs (slot->mean - initial);
	guint   i;

	if (slot->cells != NULL)
		for (i = 0; i < self->detail; i++)
			peak = MAX (peak, fabs (slot->cells[i] - initial));
	return peak;
}

static gboolean
slots_close (const LrgCondition *a,
             const Slot         *x,
             const Slot         *y,
             gdouble             initial,
             gdouble             precision,
             gdouble             share)
{
	const gdouble mean = MAX (fabs (x->mean - initial), fabs (y->mean - initial));
	const gdouble peak = MAX (slot_peak (a, x, initial), slot_peak (a, y, initial));
	guint         i;

	if (fabs (x->mean - y->mean) > share * mean + 2.0 * precision)
		return FALSE;
	if (x->cells != NULL || y->cells != NULL)
		for (i = 0; i < a->detail; i++)
			if (fabs ((x->cells != NULL ? x->cells[i] : x->mean) - (y->cells != NULL ? y->cells[i] : y->mean))
			    > 3.0 * share * peak + 2.0 * precision)
				return FALSE;
	return TRUE;
}

gboolean
_lrg_condition_is_close (const LrgCondition *a,
                         const LrgCondition *b,
                         gdouble             share)
{
	guint i;

	if (a->n_layers != b->n_layers || a->detail != b->detail)
		return FALSE;
	for (i = 0; i < _lrg_condition_kinds_n_channels (a->kinds); i++)
	{
		const LrgConditionChannel *def = lrg_condition_kinds_get_channel (a->kinds, i);
		const Slot                 none = { def->initial, 1.0f, NULL };
		const Slot                *x = find_slot (a, i);
		const Slot                *y = find_slot (b, i);

		if ((x != NULL || y != NULL)
		    && !slots_close (a, x != NULL ? x : &none, y != NULL ? y : &none, def->initial, def->precision, share))
			return FALSE;
	}
	for (i = 0; i < a->n_layers; i++)
	{
		const gdouble precision = lrg_condition_kinds_get_layer (a->kinds, a->layers[i].kind)->precision;

		if (a->layers[i].kind != b->layers[i].kind
		    || !slots_close (a, &a->layers[i].amount, &b->layers[i].amount, 0.0, precision, share))
			return FALSE;
	}
	return TRUE;
}

/* Reads one slot of @bytes, and writes it with the numbers and steps of now. */
static gboolean
translate_slot (const guint8 **data,
                const guint8  *end,
                guint          detail,
                guint          flags,
                guint          key,
                gdouble        shift,
                gdouble        by,
                GByteArray    *out)
{
	const guint8 *from;
	guint64       v;
	gint64        steps;

	if (!_lrg_condition_get_uint (data, end, &v))
		return FALSE;
	steps = (gint64) floor ((gdouble) _lrg_condition_unzigzag (v) * by + shift + 0.5);
	from = *data;
	if ((flags & 1) != 0 && (*data)++ >= end)
		return FALSE;
	if ((flags & 2) != 0)
	{
		g_autofree guint8 *bytes = g_malloc (detail);
		gdouble            f;

		if (!_lrg_condition_get_float (data, end, &f) || !_lrg_condition_get_float (data, end, &f)
		    || !get_plane (data, end, bytes, detail))
			return FALSE;
	}
	if (out != NULL)
	{
		_lrg_condition_put_uint (out, (guint64) key << 2 | (flags & 3));
		_lrg_condition_put_uint (out, _lrg_condition_zigzag (steps));
		g_byte_array_append (out, from, (guint) (*data - from));
	}
	return TRUE;
}

GBytes *
_lrg_condition_translate (GBytes            *bytes,
                          LrgConditionKinds *from,
                          LrgConditionKinds *to,
                          const guint       *channels,
                          const guint       *layers)
{
	g_autoptr(GByteArray) head = g_byte_array_new ();
	g_autoptr(GByteArray) body = g_byte_array_new ();
	gsize                 size;
	const guint8         *data = g_bytes_get_data (bytes, &size);
	const guint8         *end = data + size;
	const guint8         *begin = data;
	guint64               detail = 1;
	guint64               v;
	guint64               n;
	guint8                version;
	guint                 n_values = 0;
	guint                 n_layers = 0;
	guint                 i;

	/* it has been read once, so what is wrong here is only what does not fit */
	if (size < 3)
		return NULL;
	version = *data++;
	if (!_lrg_condition_get_uint (&data, end, &v) || ((version & 0x40) != 0 && !_lrg_condition_get_uint (&data, end, &v))
	    || ((version & 0x80) != 0 && !_lrg_condition_get_uint (&data, end, &detail)) || detail > LRG_CONDITION_MAX_CELLS)
		return NULL;
	g_byte_array_append (head, begin, (guint) (data - begin));
	if (!_lrg_condition_get_uint (&data, end, &n))
		return NULL;
	for (i = 0; i < n >> 3; i++)
	{
		const LrgConditionChannel *was;
		const LrgConditionChannel *is = NULL;
		guint                      at;

		if (!_lrg_condition_get_uint (&data, end, &v))
			return NULL;
		was = lrg_condition_kinds_get_channel (from, (guint) (v >> 2));
		if (was == NULL)
			return NULL;
		at = channels[v >> 2];
		if (at != G_MAXUINT)
			is = lrg_condition_kinds_get_channel (to, at);
		if (!translate_slot (&data, end, (guint) detail, (guint) (v & 3), at,
		                     is != NULL ? (was->initial - is->initial) / is->precision : 0.0,
		                     is != NULL ? was->precision / is->precision : 1.0, is != NULL ? body : NULL))
			return NULL;
		n_values += is != NULL ? 1 : 0;
	}
	for (i = 0; i < (n & 7); i++)
	{
		const LrgConditionLayerKind *was;
		const LrgConditionLayerKind *is = NULL;
		gboolean                     wet;
		guint                        at;
		gdouble                      by;

		if (!_lrg_condition_get_uint (&data, end, &v))
			return NULL;
		was = lrg_condition_kinds_get_layer (from, (guint) (v >> 3));
		if (was == NULL)
			return NULL;
		at = layers[v >> 3];
		wet = (v & 4) != 0;
		if (at != G_MAXUINT)
			is = lrg_condition_kinds_get_layer (to, at);
		by = is != NULL ? was->precision / is->precision : 1.0;
		if (!translate_slot (&data, end, (guint) detail, (guint) (v & 3), at << 1 | (wet ? 1 : 0), 0.0, by, is != NULL ? body : NULL))
			return NULL;
		if (wet && (!_lrg_condition_get_uint (&data, end, &v)
		            || !translate_slot (&data, end, (guint) detail, (guint) (v & 3), 0, 0.0, by, is != NULL ? body : NULL)))
			return NULL;
		n_layers += is != NULL ? 1 : 0;
	}
	_lrg_condition_put_uint (head, (guint64) n_values << 3 | n_layers);
	g_byte_array_append (head, body->data, body->len);
	return g_byte_array_free_to_bytes (g_steal_pointer (&head));
}

/* ==========================================================================
 * Pieces, pictures
 * ========================================================================== */

/* What the spots of a piece had when they were spots of the whole; NAN where they
 * were inside it. */
static void
slot_to_piece (const LrgCondition *self,
               const Slot         *from,
               LrgCondition       *piece,
               Slot               *to,
               const guint        *origin,
               gboolean            inside,
               gdouble             initial,
               gdouble             total)
{
	const LrgConditionLevel *level = level_of (piece);
	guint                    i;

	to->mean = from->mean;
	to->cover = from->cover;
	to->cells = NULL;
	if (origin != NULL && (from->cells != NULL || !inside))
	{
		to->cells = g_new (gfloat, piece->detail);
		for (i = 0; i < piece->detail; i++)
			if (origin[i] != G_MAXUINT)
				to->cells[i] = (gfloat) slot_at (self, from, origin[i]);
			else
				to->cells[i] = (gfloat) (inside ? from->mean : initial);
		slot_measure (piece, to, initial);
	}
	if (total >= 0.0)
	{
		/* an amount: the pieces have together what the whole had */
		const gdouble scale = to->mean > 0.0 ? total / (to->mean * piece->area) : 0.0;

		if (to->cells != NULL)
			for (i = 0; i < level->n; i++)
				to->cells[i] = to->mean > 0.0 ? (gfloat) (to->cells[i] * scale) : (gfloat) (total / piece->area);
		to->mean = total / piece->area;
	}
}

LrgCondition *
lrg_condition_new_piece (const LrgCondition  *self,
                         LrgConditionSurface *surface,
                         const gfloat        *offset,
                         gdouble              share)
{
	LrgCondition     *piece;
	g_autofree guint *origin = NULL;
	guint             i;

	g_return_val_if_fail (self != NULL, NULL);
	g_return_val_if_fail (LRG_IS_CONDITION_SURFACE (surface), NULL);

	share = isfinite (share) ? CLAMP (share, 0.0, 1.0) : 0.0;
	piece = lrg_condition_new_on (self->kinds, surface, self->time);
	piece->seed = self->seed + 1;
	if (self->surface != NULL && self->detail > 1)
	{
		const LrgConditionLevel *mine = level_of (piece);
		const gdouble            reach = 2.0 * sqrt (self->area / lrg_condition_surface_get_n_cells (self->surface));
		const LrgConditionLevel *old = _lrg_condition_surface_level (self->surface, G_MAXUINT);

		origin = g_new (guint, piece->detail);
		for (i = 0; i < piece->detail; i++)
		{
			gfloat  p[3];
			gdouble d = 0.0;
			guint   j;

			for (j = 0; j < 3; j++)
				p[j] = mine->position[3 * i + j] + (offset != NULL && isfinite (offset[j]) ? offset[j] : 0.0f);
			origin[i] = lrg_condition_surface_find_cell (self->surface, p);
			for (j = 0; j < 3; j++)
				d += pow (p[j] - old->position[3 * origin[i] + j], 2.0);
			if (d > reach * reach)
				origin[i] = G_MAXUINT;
		}
	}
	piece->values = g_new0 (Value, self->n_values);
	for (i = 0; i < self->n_values; i++)
	{
		const LrgConditionChannel *def = lrg_condition_kinds_get_channel (self->kinds, self->values[i].channel);

		piece->values[i].channel = self->values[i].channel;
		/* warmth, rot and water go through; thickness is lost only outside */
		slot_to_piece (self, &self->values[i].slot, piece, &piece->values[i].slot, origin, !def->thins, def->initial,
		               def->is_level ? -1.0 : self->values[i].slot.mean * self->area * share);
		piece->n_values++;
	}
	piece->layers = g_new0 (Layer, self->n_layers);
	for (i = 0; i < self->n_layers; i++)
	{
		const Layer *layer = &self->layers[i];

		piece->layers[i].kind = layer->kind;
		slot_to_piece (self, &layer->amount, piece, &piece->layers[i].amount, origin, FALSE, 0.0, layer->amount.mean * self->area * share);
		slot_to_piece (self, &layer->moist, piece, &piece->layers[i].moist, origin, FALSE, 0.0, layer->moist.mean * self->area * share);
		piece->n_layers++;
	}
	(void) tidy (piece);
	return piece;
}

void
lrg_condition_fill_texture (const LrgCondition *self,
                            gint                channel,
                            gdouble             full,
                            gdouble             detail,
                            guint               width,
                            guint               height,
                            guint8             *pixels)
{
	const Slot        *slot;
	const guint32     *texels = NULL;
	g_autofree gfloat *shown = NULL;
	guint              columns = 0;
	guint              rows = 0;
	guint              n;
	guint              x;
	guint              y;
	guint              i;

	g_return_if_fail (self != NULL);
	g_return_if_fail (pixels != NULL);

	if (channel < 0)
		slot = (guint) (-1 - channel) < self->n_layers ? &self->layers[-1 - channel].amount : NULL;
	else
		slot = find_slot (self, (guint) channel);
	if (!(full > 0.0))
		full = 1.0;
	if (self->surface != NULL)
		texels = _lrg_condition_surface_texels (self->surface, &columns, &rows);
	if (slot == NULL || slot->cells == NULL || texels == NULL)
	{
		gdouble v = slot != NULL ? slot->mean : 0.0;

		if (slot == NULL && channel >= 0)
			v = lrg_condition_get (self, (guint) channel);
		memset (pixels, (gint) (CLAMP (v / full, 0.0, 1.0) * 255.0 + 0.5), (gsize) width * height);
		return;
	}

	detail = isfinite (detail) ? CLAMP (detail, 0.0, 1.0) : 1.0;
	shown = g_new (gfloat, self->detail);
	for (i = 0; i < self->detail; i++)
		shown[i] = slot->cells[i];
	if (detail < 1.0)
	{
		const guint        coarse = _lrg_condition_coarser (self->detail);
		g_autofree gfloat *less = coarse > 1 ? gather (self, slot->cells, self->detail, coarse) : NULL;

		for (i = 0; i < self->detail; i++)
		{
			const gfloat base = less != NULL ? less[_lrg_condition_parent (i, self->detail, coarse)] : (gfloat) slot->mean;

			shown[i] = base + (gfloat) detail * (shown[i] - base);
		}
	}
	for (i = 0; i < self->detail; i++)
		shown[i] = (gfloat) (shown[i] / full * 255.0);
	n = lrg_condition_surface_get_n_cells (self->surface);
	for (y = 0; y < height; y++)
	{
		const gfloat v = CLAMP (((gfloat) y + 0.5f) * (gfloat) rows / (gfloat) height - 0.5f, 0.0f, (gfloat) rows - 1.0f);
		const guint  y0 = (guint) v;
		const guint  y1 = MIN (y0 + 1, rows - 1);
		const gfloat fy = v - (gfloat) y0;

		for (x = 0; x < width; x++)
		{
			const gfloat u = CLAMP (((gfloat) x + 0.5f) * (gfloat) columns / (gfloat) width - 0.5f, 0.0f, (gfloat) columns - 1.0f);
			const guint  x0 = (guint) u;
			const guint  x1 = MIN (x0 + 1, columns - 1);
			const gfloat fx = u - (gfloat) x0;
			guint32      at[4];
			gfloat       w[4];
			gfloat       sum = 0.0f;
			gfloat       weight = 0.0f;

			at[0] = texels[y0 * columns + x0];
			at[1] = texels[y0 * columns + x1];
			at[2] = texels[y1 * columns + x0];
			at[3] = texels[y1 * columns + x1];
			w[0] = (1.0f - fx) * (1.0f - fy);
			w[1] = fx * (1.0f - fy);
			w[2] = (1.0f - fx) * fy;
			w[3] = fx * fy;
			for (i = 0; i < 4; i++)
				if (at[i] != G_MAXUINT32)
				{
					sum += w[i] * shown[self->detail == n ? at[i] : _lrg_condition_parent (at[i], n, self->detail)];
					weight += w[i];
				}
			pixels[y * width + x] = weight > 0.0f ? (guint8) CLAMP (sum / weight + 0.5f, 0.0f, 255.0f) : 0;
		}
	}
}

gfloat *
_lrg_condition_edit (LrgCondition *self,
                     guint         channel)
{
	const LrgConditionChannel *def = lrg_condition_kinds_get_channel (self->kinds, channel);
	Slot                      *slot = need_slot (self, channel);

	slot_need_cells (self, slot, def->initial, channel);
	return slot->cells;
}

void
_lrg_condition_edited (LrgCondition *self,
                       guint         channel)
{
	const LrgConditionChannel *def = lrg_condition_kinds_get_channel (self->kinds, channel);
	Slot                      *slot = find_slot (self, channel);

	if (slot != NULL)
		slot_measure (self, slot, def->initial);
}
