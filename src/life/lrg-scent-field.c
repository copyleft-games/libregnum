/* lrg-scent-field.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A puff grows by how far it has gone, as Briggs has it for open country and an ordinary
 * day (stability D, in Gifford 1976, Turbulent diffusion typing schemes); a row of them is
 * the Gaussian plume of the textbooks.  A grid would spread it across the wind far more
 * than the air does.
 *
 * Both lists are in the order in which things were left, which nothing changes: sums are
 * the same to the bit after a rollback.
 */

#include "config.h"

#include <gio/gio.h>
#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "lrg-scent-field.h"

#define STATE_VERSION 1u
#define PUFFS         8192u
#define MARKS         16384u
#define MOST          1000000u
#define FIRST_WIDTH   0.4       /* m: as large as what it comes from */
#define BEFORE  0.1        /* m that a puff stays off a wall */
#define CALM          0.3       /* m/s: even still air stirs that much */
#define FADES         1800.0    /* s, a guess: until scent in the air is a third */
#define MARK_FADES    21600.0   /* s, a guess: the same for a trail; dogs follow one for a day */
#define WASHES        2.0e-3    /* m of rain that leave a third, a guess */
#define LEAST         1e-4      /* of what it was: then a puff or a mark is gone */
#define FAR           3.5       /* widths from which on a puff is not smelled */
#define TRAIL         0.3       /* m over a trail where nothing may be in between: a floor is no wall */
#define SMELLS        1e-9      /* by m3, what no nose has */

/* All plain numbers, 8 bytes each group: they are saved one by one. */
typedef struct
{
	gdouble at[3];
	gdouble above;
	gdouble gone;              /* m */
	gdouble age;               /* s */
	gdouble mass;
	gdouble first;             /* the mass that it had */
	guint32 channel;
	guint32 source;
} Puff;

typedef struct
{
	gdouble at[3];
	gdouble age;
	gdouble strength;
	gdouble first;
	guint32 channel;
	guint32 source;
} Mark;

struct _LrgScentField
{
	GObject           parent_instance;

	GArray           *puffs;
	GArray           *marks;
	guint             most_puffs;
	guint             most_marks;

	LrgScentWindFunc  wind;
	gpointer          wind_data;
	GDestroyNotify    wind_destroy;
	LrgLookFunc       look;
	gpointer          look_data;
	GDestroyNotify    look_destroy;
};

#define PUFF(self, i) (&g_array_index ((self)->puffs, Puff, (i)))
#define MARK(self, i) (&g_array_index ((self)->marks, Mark, (i)))

static void lrg_scent_field_saveable_init (LrgSaveableInterface *iface);
static void lrg_scent_field_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgScentField, lrg_scent_field, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_scent_field_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_scent_field_stateful_init))

static gboolean
is_place (const gdouble *p)
{
	return fabs (p[0]) <= 1e7 && fabs (p[1]) <= 1e7 && fabs (p[2]) <= 1e7;
}

/* Something solid between two places? */
static gboolean
is_between (LrgScentField *self,
            const gdouble *a,
            const gdouble *b)
{
	gdouble way[3];
	gdouble far = 0.0;
	gdouble found;
	guint   k;

	if (self->look == NULL)
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		way[k] = b[k] - a[k];
		far += way[k] * way[k];
	}
	far = sqrt (far);
	if (far < 1e-6)
		return FALSE;
	for (k = 0; k < 3; k++)
		way[k] /= far;
	found = self->look (a, way, far, self->look_data);
	return found >= 0.0 && found < far - 1e-6;
}

static void
find_widths (const Puff *puff,
             gdouble    *out_side,
             gdouble    *out_up)
{
	const gdouble x = puff->gone;

	*out_side = FIRST_WIDTH + 0.08 * x / sqrt (1.0 + 0.0001 * x);
	*out_up = FIRST_WIDTH + 0.06 * x / sqrt (1.0 + 0.0015 * x);
}

/* Whether air gets from @a to @b, straight or over what is in between: a cloud that is
 * @up high goes over a low wall, but not where a roof is over one of them. */
static gboolean
gets_by (LrgScentField *self,
         const gdouble *a,
         const gdouble *b,
         gdouble        up)
{
	const gdouble over_a[3] = { a[0], a[1] + up, a[2] };
	const gdouble over_b[3] = { b[0], b[1] + up, b[2] };

	if (!is_between (self, a, b))
		return TRUE;
	return !is_between (self, over_a, over_b) && !is_between (self, a, over_a) && !is_between (self, b, over_b);
}

/* ==========================================================================
 * Leaving scent
 * ========================================================================== */

static void
make_room (GArray *list,
           guint   most)
{
	/* some at once, so that a full field does not move all of them for each new one */
	if (list->len >= most)
		g_array_remove_range (list, 0, MIN (list->len, list->len - most + 1 + most / 32));
}

void
lrg_scent_field_emit (LrgScentField *self,
                      guint          channel,
                      guint          source,
                      const gdouble *point,
                      gdouble        above,
                      gdouble        mass)
{
	Puff puff;

	g_return_if_fail (LRG_IS_SCENT_FIELD (self));
	g_return_if_fail (point != NULL);

	if (!is_place (point) || !(mass > 0.0 && mass <= 1e9))
		return;
	memset (&puff, 0, sizeof puff);
	memcpy (puff.at, point, sizeof puff.at);
	puff.above = above > 0.0 ? MIN (above, 1e4) : 0.0;
	puff.mass = puff.first = mass;
	puff.channel = channel;
	puff.source = source;
	make_room (self->puffs, self->most_puffs);
	g_array_append_val (self->puffs, puff);
}

void
lrg_scent_field_mark (LrgScentField *self,
                      guint          channel,
                      guint          source,
                      const gdouble *point,
                      gdouble        strength)
{
	Mark mark;

	g_return_if_fail (LRG_IS_SCENT_FIELD (self));
	g_return_if_fail (point != NULL);

	if (!is_place (point) || !(strength > 0.0 && strength <= 1e9))
		return;
	memset (&mark, 0, sizeof mark);
	memcpy (mark.at, point, sizeof mark.at);
	mark.strength = mark.first = strength;
	mark.channel = channel;
	mark.source = source;
	make_room (self->marks, self->most_marks);
	g_array_append_val (self->marks, mark);
}

void
lrg_scent_field_forget (LrgScentField *self,
                        guint          source)
{
	guint i;
	guint n;

	g_return_if_fail (LRG_IS_SCENT_FIELD (self));

	for (i = n = 0; i < self->puffs->len; i++)
		if (PUFF (self, i)->source != source)
			*PUFF (self, n++) = *PUFF (self, i);
	g_array_set_size (self->puffs, n);
	for (i = n = 0; i < self->marks->len; i++)
		if (MARK (self, i)->source != source)
			*MARK (self, n++) = *MARK (self, i);
	g_array_set_size (self->marks, n);
}

/* ==========================================================================
 * Time
 * ========================================================================== */

/* One way at a time where a wall is: it goes along it. */
/* Whether it can go there and is still in front of what stands behind: one that lay in a
 * wall would be smelled on both sides of it. */
static gboolean
is_free (LrgScentField *self,
         const Puff    *puff,
         const gdouble *to)
{
	/* its middle: on the ground itself it would be stuck on the first floor */
	const gdouble from[3] = { puff->at[0], puff->at[1] + puff->above, puff->at[2] };
	gdouble beyond[3];
	gdouble side, up;
	gdouble far = 0.0;
	guint   k;

	for (k = 0; k < 3; k++)
		far += (to[k] - puff->at[k]) * (to[k] - puff->at[k]);
	far = sqrt (far);
	if (!(far > 1e-9))
		return TRUE;
	for (k = 0; k < 3; k++)
		beyond[k] = from[k] + (to[k] - puff->at[k]) * (1.0 + BEFORE / far);
	find_widths (puff, &side, &up);
	return gets_by (self, from, beyond, up);
}

static void
carry (LrgScentField *self,
       Puff          *puff,
       const gdouble *way)
{
	gdouble next[3] = { puff->at[0] + way[0], puff->at[1] + way[1], puff->at[2] + way[2] };
	guint   k;

	if (is_free (self, puff, next))
	{
		memcpy (puff->at, next, sizeof next);
		return;
	}
	for (k = 0; k < 3; k += 2)
	{
		memcpy (next, puff->at, sizeof next);
		next[k] += way[k];
		if (is_free (self, puff, next))
			memcpy (puff->at, next, sizeof next);
	}
}

void
lrg_scent_field_step (LrgScentField *self,
                      gdouble        rain,
                      gdouble        dt,
                      gdouble        aged)
{
	gdouble air;
	gdouble ground;
	guint   i;
	guint   n;

	g_return_if_fail (LRG_IS_SCENT_FIELD (self));
	g_return_if_fail (dt >= 0.0 && dt <= 3600.0);
	g_return_if_fail (aged >= 0.0);

	rain = CLAMP (rain, 0.0, 1.0);
	air = lrg_det_exp (-dt * (1.0 / FADES + rain / WASHES));
	ground = lrg_det_exp (-aged * (1.0 / MARK_FADES + rain / WASHES));
	for (i = n = 0; i < self->puffs->len; i++)
	{
		Puff    puff = *PUFF (self, i);
		gdouble wind[3] = { 0.0, 0.0, 0.0 };
		gdouble speed;
		guint   k;

		if (self->wind != NULL)
			self->wind (puff.at, wind, self->wind_data);
		for (k = 0; k < 3; k++)
			wind[k] = fabs (wind[k]) <= 200.0 ? wind[k] * dt : 0.0;
		speed = sqrt (wind[0] * wind[0] + wind[1] * wind[1] + wind[2] * wind[2]);
		if (speed > 0.0)
			carry (self, &puff, wind);
		puff.gone += MAX (speed, CALM * dt);
		puff.age += dt;
		puff.mass *= air;
		if (puff.mass > LEAST * puff.first && is_place (puff.at))
			*PUFF (self, n++) = puff;
	}
	g_array_set_size (self->puffs, n);
	for (i = n = 0; i < self->marks->len; i++)
	{
		Mark mark = *MARK (self, i);

		mark.age += aged;
		mark.strength *= ground;
		if (mark.strength > LEAST * mark.first)
			*MARK (self, n++) = mark;
	}
	g_array_set_size (self->marks, n);
}

/* ==========================================================================
 * Noses
 * ========================================================================== */

gboolean
lrg_scent_field_smell (LrgScentField *self,
                       guint          channel,
                       guint          not_from,
                       const gdouble *point,
                       gdouble        above,
                       LrgScentTrace *out)
{
	gdouble most = 0.0;
	gdouble toward[2] = { 0.0, 0.0 };
	gdouble far;
	guint   i;

	g_return_val_if_fail (LRG_IS_SCENT_FIELD (self), FALSE);
	g_return_val_if_fail (point != NULL, FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	memset (out, 0, sizeof *out);
	if (!is_place (point))
		return FALSE;
	above = above > 0.0 ? above : 0.0;
	for (i = 0; i < self->puffs->len; i++)
	{
		const Puff   *puff = PUFF (self, i);
		const gdouble x = point[0] - puff->at[0];
		const gdouble z = point[2] - puff->at[2];
		gdouble       side, up, here, wind[3], middle[3];

		if (puff->channel != channel || (not_from != 0 && puff->source == not_from))
			continue;
		find_widths (puff, &side, &up);
		if (x * x + z * z > FAR * FAR * side * side || fabs (point[1] - puff->at[1]) > FAR * up + puff->above + above)
			continue;
		/* the ground throws it back */
		here = puff->mass / (15.749609945722419 * side * side * up) * lrg_det_exp (-(x * x + z * z) / (2.0 * side * side)) *
		       (lrg_det_exp (-(above - puff->above) * (above - puff->above) / (2.0 * up * up)) +
		        lrg_det_exp (-(above + puff->above) * (above + puff->above) / (2.0 * up * up)));
		if (!(here > SMELLS))
			continue;
		middle[0] = puff->at[0];
		middle[1] = puff->at[1] + puff->above;
		middle[2] = puff->at[2];
		if (!gets_by (self, point, middle, up))
			continue;
		out->strength += here;
		if (here > most)
		{
			most = here;
			out->source = puff->source;
			out->age = puff->age;
		}
		/* against the wind, and in still air to where it is thickest */
		wind[0] = wind[1] = wind[2] = 0.0;
		if (self->wind != NULL)
			self->wind (puff->at, wind, self->wind_data);
		far = sqrt (wind[0] * wind[0] + wind[2] * wind[2]);
		if (far > CALM)
		{
			toward[0] -= here * wind[0] / far;
			toward[1] -= here * wind[2] / far;
		}
		else
		{
			toward[0] -= here * x / side;
			toward[1] -= here * z / side;
		}
	}
	far = sqrt (toward[0] * toward[0] + toward[1] * toward[1]);
	if (far > 0.0)
	{
		out->toward[0] = toward[0] / far;
		out->toward[2] = toward[1] / far;
	}
	return out->strength > 0.0;
}

gboolean
lrg_scent_field_track (LrgScentField *self,
                       guint          channel,
                       guint          source,
                       guint          not_from,
                       const gdouble *point,
                       gdouble        reach,
                       LrgScentTrace *out)
{
	gdouble nose[3];
	guint   best = G_MAXUINT;
	guint   i;

	g_return_val_if_fail (LRG_IS_SCENT_FIELD (self), FALSE);
	g_return_val_if_fail (point != NULL, FALSE);
	nose[0] = point[0];
	nose[1] = point[1] + TRAIL;
	nose[2] = point[2];
	g_return_val_if_fail (reach > 0.0 && reach <= 64.0, FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	memset (out, 0, sizeof *out);
	/* the youngest is at the end */
	for (i = self->marks->len; i-- > 0 && best == G_MAXUINT;)
	{
		const Mark   *mark = MARK (self, i);
		const gdouble x = mark->at[0] - point[0];
		const gdouble y = mark->at[1] - point[1];
		const gdouble z = mark->at[2] - point[2];
		gdouble       over[3];

		if (mark->channel != channel || (source != 0 && mark->source != source) || (not_from != 0 && mark->source == not_from) ||
		    !(x * x + y * y + z * z <= reach * reach))
			continue;
		over[0] = mark->at[0];
		over[1] = mark->at[1] + TRAIL;
		over[2] = mark->at[2];
		if (is_between (self, nose, over))
			continue;
		best = i;
	}
	if (best == G_MAXUINT)
		return FALSE;
	out->strength = MARK (self, best)->strength;
	out->source = MARK (self, best)->source;
	out->age = MARK (self, best)->age;
	/* where that one went from there */
	for (i = best + 1; i < self->marks->len; i++)
	{
		const Mark *mark = MARK (self, i);
		gdouble     far;

		if (mark->channel != channel || mark->source != out->source)
			continue;
		out->toward[0] = mark->at[0] - point[0];
		out->toward[2] = mark->at[2] - point[2];
		far = sqrt (out->toward[0] * out->toward[0] + out->toward[2] * out->toward[2]);
		if (far > 1e-6)
		{
			out->toward[0] /= far;
			out->toward[2] /= far;
			break;
		}
		out->toward[0] = out->toward[2] = 0.0;
	}
	return TRUE;
}

/* ==========================================================================
 * What there is
 * ========================================================================== */

gdouble
lrg_scent_field_get_mass (LrgScentField *self,
                          guint          channel)
{
	gdouble sum = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_SCENT_FIELD (self), 0.0);

	for (i = 0; i < self->puffs->len; i++)
		if (PUFF (self, i)->channel == channel)
			sum += PUFF (self, i)->mass;
	return sum;
}

void
lrg_scent_field_get_counts (LrgScentField *self,
                            guint         *out_puffs,
                            guint         *out_marks)
{
	g_return_if_fail (LRG_IS_SCENT_FIELD (self));

	if (out_puffs != NULL)
		*out_puffs = self->puffs->len;
	if (out_marks != NULL)
		*out_marks = self->marks->len;
}

gboolean
lrg_scent_field_get_puff (LrgScentField *self,
                          guint          index,
                          guint         *out_channel,
                          gdouble       *out_point,
                          gdouble       *out_width,
                          gdouble       *out_mass)
{
	gdouble side;
	gdouble up;

	g_return_val_if_fail (LRG_IS_SCENT_FIELD (self), FALSE);

	if (index >= self->puffs->len)
		return FALSE;
	find_widths (PUFF (self, index), &side, &up);
	if (out_channel != NULL)
		*out_channel = PUFF (self, index)->channel;
	if (out_point != NULL)
		memcpy (out_point, PUFF (self, index)->at, 3 * sizeof *out_point);
	if (out_width != NULL)
		*out_width = side;
	if (out_mass != NULL)
		*out_mass = PUFF (self, index)->mass;
	return TRUE;
}

gboolean
lrg_scent_field_get_mark (LrgScentField *self,
                          guint          index,
                          guint         *out_channel,
                          guint         *out_source,
                          gdouble       *out_point,
                          gdouble       *out_strength)
{
	g_return_val_if_fail (LRG_IS_SCENT_FIELD (self), FALSE);

	if (index >= self->marks->len)
		return FALSE;
	if (out_channel != NULL)
		*out_channel = MARK (self, index)->channel;
	if (out_source != NULL)
		*out_source = MARK (self, index)->source;
	if (out_point != NULL)
		memcpy (out_point, MARK (self, index)->at, 3 * sizeof *out_point);
	if (out_strength != NULL)
		*out_strength = MARK (self, index)->strength;
	return TRUE;
}

void
lrg_scent_field_clear (LrgScentField *self)
{
	g_return_if_fail (LRG_IS_SCENT_FIELD (self));
	g_array_set_size (self->puffs, 0);
	g_array_set_size (self->marks, 0);
}

void
lrg_scent_field_set_most (LrgScentField *self,
                          guint          puffs,
                          guint          marks)
{
	g_return_if_fail (LRG_IS_SCENT_FIELD (self));
	g_return_if_fail (puffs >= 1 && puffs <= MOST);
	g_return_if_fail (marks >= 1 && marks <= MOST);

	self->most_puffs = puffs;
	self->most_marks = marks;
	if (self->puffs->len > puffs)
		g_array_remove_range (self->puffs, 0, self->puffs->len - puffs);
	if (self->marks->len > marks)
		g_array_remove_range (self->marks, 0, self->marks->len - marks);
}

void
lrg_scent_field_set_wind_func (LrgScentField    *self,
                               LrgScentWindFunc  wind,
                               gpointer          user_data,
                               GDestroyNotify    destroy)
{
	g_return_if_fail (LRG_IS_SCENT_FIELD (self));

	if (self->wind_destroy != NULL)
		self->wind_destroy (self->wind_data);
	self->wind = wind;
	self->wind_data = user_data;
	self->wind_destroy = destroy;
}

void
lrg_scent_field_set_look (LrgScentField  *self,
                          LrgLookFunc     look,
                          gpointer        user_data,
                          GDestroyNotify  destroy)
{
	g_return_if_fail (LRG_IS_SCENT_FIELD (self));

	if (self->look_destroy != NULL)
		self->look_destroy (self->look_data);
	self->look = look;
	self->look_data = user_data;
	self->look_destroy = destroy;
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

static const gchar *
lrg_scent_field_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "scent-field";
}

static void
lrg_scent_field_save_state (LrgSimStateful *stateful,
                            LrgStateBuffer *buffer)
{
	LrgScentField *self = LRG_SCENT_FIELD (stateful);
	guint          i;
	guint          k;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->puffs->len);
	lrg_state_buffer_write_uint32 (buffer, self->marks->len);
	for (i = 0; i < self->puffs->len; i++)
	{
		const Puff *puff = PUFF (self, i);

		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_double (buffer, puff->at[k]);
		lrg_state_buffer_write_double (buffer, puff->above);
		lrg_state_buffer_write_double (buffer, puff->gone);
		lrg_state_buffer_write_double (buffer, puff->age);
		lrg_state_buffer_write_double (buffer, puff->mass);
		lrg_state_buffer_write_double (buffer, puff->first);
		lrg_state_buffer_write_uint32 (buffer, puff->channel);
		lrg_state_buffer_write_uint32 (buffer, puff->source);
	}
	for (i = 0; i < self->marks->len; i++)
	{
		const Mark *mark = MARK (self, i);

		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_double (buffer, mark->at[k]);
		lrg_state_buffer_write_double (buffer, mark->age);
		lrg_state_buffer_write_double (buffer, mark->strength);
		lrg_state_buffer_write_double (buffer, mark->first);
		lrg_state_buffer_write_uint32 (buffer, mark->channel);
		lrg_state_buffer_write_uint32 (buffer, mark->source);
	}
}

static gboolean
is_amount (gdouble x)
{
	return x >= 0.0 && x <= 1e12;
}

static gboolean
lrg_scent_field_load_state (LrgSimStateful  *stateful,
                            LrgStateBuffer  *buffer,
                            GError         **error)
{
	LrgScentField    *self = LRG_SCENT_FIELD (stateful);
	const guint32     version = lrg_state_buffer_read_uint32 (buffer);
	const guint32     n_puffs = lrg_state_buffer_read_uint32 (buffer);
	const guint32     n_marks = lrg_state_buffer_read_uint32 (buffer);
	g_autoptr(GArray) puffs = NULL;
	g_autoptr(GArray) marks = NULL;
	gboolean          sane;
	guint             i;
	guint             k;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	sane = version == STATE_VERSION && n_puffs <= self->most_puffs && n_marks <= self->most_marks &&
	       (gsize) n_puffs * 72 + (gsize) n_marks * 56 <= lrg_state_buffer_get_remaining (buffer);
	puffs = g_array_new (FALSE, FALSE, sizeof (Puff));
	marks = g_array_new (FALSE, FALSE, sizeof (Mark));
	for (i = 0; sane && i < n_puffs; i++)
	{
		Puff puff;

		memset (&puff, 0, sizeof puff);
		for (k = 0; k < 3; k++)
			puff.at[k] = lrg_state_buffer_read_double (buffer);
		puff.above = lrg_state_buffer_read_double (buffer);
		puff.gone = lrg_state_buffer_read_double (buffer);
		puff.age = lrg_state_buffer_read_double (buffer);
		puff.mass = lrg_state_buffer_read_double (buffer);
		puff.first = lrg_state_buffer_read_double (buffer);
		puff.channel = lrg_state_buffer_read_uint32 (buffer);
		puff.source = lrg_state_buffer_read_uint32 (buffer);
		sane = is_place (puff.at) && is_amount (puff.above) && is_amount (puff.gone) && is_amount (puff.age) && is_amount (puff.mass) && is_amount (puff.first);
		g_array_append_val (puffs, puff);
	}
	for (i = 0; sane && i < n_marks; i++)
	{
		Mark mark;

		memset (&mark, 0, sizeof mark);
		for (k = 0; k < 3; k++)
			mark.at[k] = lrg_state_buffer_read_double (buffer);
		mark.age = lrg_state_buffer_read_double (buffer);
		mark.strength = lrg_state_buffer_read_double (buffer);
		mark.first = lrg_state_buffer_read_double (buffer);
		mark.channel = lrg_state_buffer_read_uint32 (buffer);
		mark.source = lrg_state_buffer_read_uint32 (buffer);
		sane = is_place (mark.at) && is_amount (mark.age) && is_amount (mark.strength) && is_amount (mark.first);
		g_array_append_val (marks, mark);
	}
	if (sane && !lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!sane)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "this is no state of a scent field that holds so much");
		return FALSE;
	}
	g_array_unref (self->puffs);
	g_array_unref (self->marks);
	self->puffs = g_steal_pointer (&puffs);
	self->marks = g_steal_pointer (&marks);
	return TRUE;
}

static void
lrg_scent_field_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_scent_field_get_state_id;
	iface->save_state = lrg_scent_field_save_state;
	iface->load_state = lrg_scent_field_load_state;
}

static const gchar *
lrg_scent_field_get_save_id (LrgSaveable *saveable)
{
	(void) saveable;
	return "scent-field";
}

/* A save game has the same bytes, as text. */
static gboolean
lrg_scent_field_save (LrgSaveable     *saveable,
                      LrgSaveContext  *context,
                      GError         **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autofree gchar         *text = NULL;
	const guint8             *data;
	gsize                     size;

	(void) error;
	lrg_scent_field_save_state (LRG_SIM_STATEFUL (saveable), buffer);
	data = lrg_state_buffer_get_data (buffer, &size);
	text = g_base64_encode (data, size);
	lrg_save_context_write_string (context, "scent", text);
	return TRUE;
}

static gboolean
lrg_scent_field_load (LrgSaveable     *saveable,
                      LrgSaveContext  *context,
                      GError         **error)
{
	const gchar              *text = lrg_save_context_read_string (context, "scent", NULL);
	g_autofree guchar        *data = NULL;
	g_autoptr(LrgStateBuffer) buffer = NULL;
	gsize                     size = 0;

	/* an older save, in which nothing smelled */
	if (text == NULL)
	{
		lrg_scent_field_clear (LRG_SCENT_FIELD (saveable));
		return TRUE;
	}
	data = g_base64_decode (text, &size);
	buffer = lrg_state_buffer_new_from_data (data, size);
	return lrg_scent_field_load_state (LRG_SIM_STATEFUL (saveable), buffer, error);
}

static void
lrg_scent_field_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_scent_field_get_save_id;
	iface->save = lrg_scent_field_save;
	iface->load = lrg_scent_field_load;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_scent_field_finalize (GObject *object)
{
	LrgScentField *self = LRG_SCENT_FIELD (object);

	if (self->wind_destroy != NULL)
		self->wind_destroy (self->wind_data);
	if (self->look_destroy != NULL)
		self->look_destroy (self->look_data);
	g_clear_pointer (&self->puffs, g_array_unref);
	g_clear_pointer (&self->marks, g_array_unref);
	G_OBJECT_CLASS (lrg_scent_field_parent_class)->finalize (object);
}

static void
lrg_scent_field_class_init (LrgScentFieldClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_scent_field_finalize;
}

static void
lrg_scent_field_init (LrgScentField *self)
{
	self->puffs = g_array_new (FALSE, FALSE, sizeof (Puff));
	self->marks = g_array_new (FALSE, FALSE, sizeof (Mark));
	self->most_puffs = PUFFS;
	self->most_marks = MARKS;
}

LrgScentField *
lrg_scent_field_new (void)
{
	return g_object_new (LRG_TYPE_SCENT_FIELD, NULL);
}
