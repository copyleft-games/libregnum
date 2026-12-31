/* lrg-wisp-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "../air/lrg-air-flow-component-private.h"

#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-wisp-component.h"

#define MOST  120u          /* pieces of it */
#define EVERY (1.0f / 30.0f) /* s between two */

typedef struct
{
	gfloat at[3];
	gfloat velocity[3];
	gfloat age;
	gfloat much;            /* how thick the smoke was that made it, 0 to 1 */
} Bit;

struct _LrgWispComponent
{
	LrgComponent parent_instance;

	gfloat   strength;
	gfloat   lasts;
	gfloat   radius;
	gfloat   rises;
	GArray  *bits;          /* Bit, the oldest first */
	gfloat   since;         /* s that it has smoked */
	gfloat   next;
	gfloat   turn;          /* its own eddies */
	GWeakRef air;
	guint    air_wait;
};

G_DEFINE_FINAL_TYPE (LrgWispComponent, lrg_wisp_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_STRENGTH,
	PROP_LASTS,
	PROP_RADIUS,
	PROP_RISES,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* s after which a piece is too thin to be seen */
#define FADES (3.2f)

static void
lrg_wisp_component_fixed_update (LrgComponent *component,
                                 gfloat        step)
{
	LrgWispComponent    *self = LRG_WISP_COMPONENT (component);
	LrgWorld3D          *world = lrg_component_get_world3d (component);
	LrgEntity3D         *entity = lrg_component_get_entity (component);
	LrgAirFlowComponent *air;
	LrgAirFlow          *flow;
	gfloat               from[3], wind[3] = { 0.0f, 0.0f, 0.0f }, left = 1.0f;
	guint                i, k;

	if (world == NULL || entity == NULL || !(step > 0.0f))
		return;
	lrg_entity3d_get_world_position (entity, from);
	air = _lrg_air_flow_component_seek (&self->air, &self->air_wait, world);
	flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	if (flow != NULL)
		lrg_air_flow_get_velocity (from, wind, flow);
	for (i = self->bits->len; i-- > 0u;)
	{
		Bit         *bit = &g_array_index (self->bits, Bit, i);
		const gfloat up = MAX (bit->at[1] - from[1], 0.0f);
		/* smooth for the breadth of a hand, then it rolls up (a guess by incense) */
		const gfloat curls = CLAMP ((bit->age - 0.45f) * 0.9f, 0.0f, 1.0f) * 0.22f;
		const gfloat t = self->turn + 2.1f * bit->age;
		const gfloat follows = 1.0f - expf (-step / 0.12f);
		gfloat       goes[3];

		bit->age += step;
		if (bit->age > FADES)
		{
			g_array_remove_index (self->bits, i);
			continue;
		}
		goes[0] = wind[0] + curls * sinf (9.0f * bit->at[1] + 5.0f * bit->at[2] - 3.0f * self->since + t);
		goes[1] = self->rises * (1.0f + 0.5f * sinf (7.0f * bit->at[0] + 6.0f * up - 2.0f * self->since) * curls * 4.0f) + wind[1];
		goes[2] = wind[2] + curls * cosf (8.0f * bit->at[1] + 6.0f * bit->at[0] - 2.6f * self->since + 1.7f * t);
		for (k = 0; k < 3; k++)
		{
			bit->velocity[k] += (goes[k] - bit->velocity[k]) * follows;
			bit->at[k] += bit->velocity[k] * step;
		}
	}
	self->since += step;
	if (self->lasts > 0.0f)
		left = CLAMP (1.0f - self->since / self->lasts, 0.0f, 1.0f);
	self->next -= step;
	if (self->next > 0.0f || !lrg_component_get_enabled (component))
		return;
	self->next = EVERY;
	if (left * self->strength > 0.01f)
	{
		Bit bit;

		memset (&bit, 0, sizeof bit);
		memcpy (bit.at, from, sizeof from);
		bit.velocity[1] = 0.5f * self->rises;
		bit.much = left * self->strength;
		if (self->bits->len >= MOST)
			g_array_remove_index (self->bits, 0);
		g_array_append_val (self->bits, bit);
	}
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

typedef struct
{
	GArray *bits;
	gfloat  from[3];
	gfloat  eye[3];
	gfloat  radius;
	gfloat  light[3];
} WispDraw;

static void
wisp_draw_free (gpointer data)
{
	g_array_unref (((WispDraw *) data)->bits);
	g_free (data);
}

/* A band that looks at the eye: thick in its middle, nothing at its edges */
static void
draw_wisp (const LrgRenderItem *item,
           LrgRenderCategory    category,
           gpointer             pass_data)
{
	const WispDraw *d = item->user_data;
	gfloat          before[3][3], last[3] = { 0.0f, 0.0f, 0.0f }, alpha_before = 0.0f;
	gboolean        has = FALSE;
	guint           i, k, lane;

	(void) category;
	(void) pass_data;
	rlDrawRenderBatchActive ();
	rlDisableBackfaceCulling ();
	rlBegin (RL_TRIANGLES);
	for (i = 0; i + 1u < d->bits->len; i++)
	{
		const Bit   *a = &g_array_index (d->bits, Bit, i), *b = &g_array_index (d->bits, Bit, i + 1u);
		const gfloat along[3] = { b->at[0] - a->at[0], b->at[1] - a->at[1], b->at[2] - a->at[2] };
		const gfloat to[3] = { d->eye[0] - a->at[0], d->eye[1] - a->at[1], d->eye[2] - a->at[2] };
		gfloat       side[3] = { along[1] * to[2] - along[2] * to[1], along[2] * to[0] - along[0] * to[2], along[0] * to[1] - along[1] * to[0] };
		const gfloat size = sqrtf (side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
		/* it gets wider, and so much thinner */
		const gfloat wide = d->radius + 0.012f * a->age * a->age + 0.004f * a->age;
		const gfloat fades = 1.0f - a->age / FADES;
		const gfloat alpha = CLAMP (a->much * 0.55f * fades * fades * sqrtf (d->radius / wide) * MIN (1.0f, 6.0f * a->age + 0.3f), 0.0f, 1.0f);
		gfloat       now[3][3];

		/* two pieces at one place have no side */
		if (!(size > 1e-9f))
			continue;
		/* where the thread turns back the band must not turn over, or it is drawn as a knot */
		for (k = 0; k < 3; k++)
			side[k] /= size;
		if (has && side[0] * last[0] + side[1] * last[1] + side[2] * last[2] < 0.0f)
			for (k = 0; k < 3; k++)
				side[k] = -side[k];
		if (has)
		{
			gfloat all = 0.0f;

			for (k = 0; k < 3; k++)
				side[k] = 0.35f * side[k] + 0.65f * last[k];
			for (k = 0; k < 3; k++)
				all += side[k] * side[k];
			for (k = 0; k < 3; k++)
				side[k] /= sqrtf (MAX (all, 1e-12f));
		}
		memcpy (last, side, sizeof last);
		for (lane = 0; lane < 3; lane++)
			for (k = 0; k < 3; k++)
				now[lane][k] = a->at[k] + ((gfloat) lane - 1.0f) * wide * side[k];
		if (has)
			for (lane = 0; lane < 2; lane++)
			{
				const gfloat *p[6] = { before[lane], before[lane + 1u], now[lane], now[lane], before[lane + 1u], now[lane + 1u] };
				const gfloat  of[6] = { lane == 1 ? alpha_before : 0.0f, lane == 0 ? alpha_before : 0.0f, lane == 1 ? alpha : 0.0f, lane == 1 ? alpha : 0.0f, lane == 0 ? alpha_before : 0.0f, lane == 0 ? alpha : 0.0f };

				for (k = 0; k < 6; k++)
				{
					rlColor4f (d->light[0], d->light[1], d->light[2], of[k]);
					rlVertex3f (p[k][0], p[k][1], p[k][2]);
				}
			}
		memcpy (before, now, sizeof before);
		alpha_before = alpha;
		has = TRUE;
	}
	rlEnd ();
	rlDrawRenderBatchActive ();
	rlEnableBackfaceCulling ();
}

static void
lrg_wisp_component_collect_render (LrgComponent  *component,
                                   LrgRenderList *list)
{
	LrgWispComponent *self = LRG_WISP_COMPONENT (component);
	LrgWorld3D       *world = lrg_component_get_world3d (component);
	LrgEnvironment   *sky = world != NULL ? lrg_world3d_get_environment (world) : NULL;
	LrgRenderItem     item;
	WispDraw         *d;
	gfloat            around[3] = { 0.7f, 0.7f, 0.72f }, much = 1.0f;
	guint             k;

	if (self->bits->len < 2u)
		return;
	lrg_render_item_init_for_entity (&item, lrg_component_get_entity (component), component);
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED);
	item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | 0x204u;
	if (!lrg_render_list_accepts (list, &item))
		return;
	d = g_new0 (WispDraw, 1);
	d->bits = g_array_sized_new (FALSE, FALSE, sizeof (Bit), self->bits->len);
	g_array_append_vals (d->bits, self->bits->data, self->bits->len);
	d->radius = self->radius;
	if (sky != NULL)
		lrg_environment_get_ambient (sky, around, &much);
	/* as light as the day is, and never quite black */
	for (k = 0; k < 3; k++)
		d->light[k] = CLAMP (0.12f + 1.3f * around[k] * much, 0.0f, 0.95f);
	lrg_render_list_get_eye (list, d->eye);
	item.draw_func = draw_wisp;
	item.user_data = d;
	item.user_data_destroy = wisp_draw_free;
	lrg_render_list_add (list, &item);
}

gfloat
lrg_wisp_component_get_length (LrgWispComponent *self)
{
	const Bit   *first, *last;
	gfloat       sum = 0.0f;
	guint        k;

	g_return_val_if_fail (LRG_IS_WISP_COMPONENT (self), 0.0f);
	if (self->bits->len < 2u)
		return 0.0f;
	first = &g_array_index (self->bits, Bit, 0);
	last = &g_array_index (self->bits, Bit, self->bits->len - 1u);
	for (k = 0; k < 3; k++)
		sum += (first->at[k] - last->at[k]) * (first->at[k] - last->at[k]);
	return sqrtf (sum);
}

static void
lrg_wisp_component_get_property (GObject    *object,
                                 guint       id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgWispComponent *self = LRG_WISP_COMPONENT (object);

	switch (id)
	{
	case PROP_STRENGTH: g_value_set_float (value, self->strength); break;
	case PROP_LASTS:    g_value_set_float (value, self->lasts); break;
	case PROP_RADIUS:   g_value_set_float (value, self->radius); break;
	case PROP_RISES:    g_value_set_float (value, self->rises); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_wisp_component_set_property (GObject      *object,
                                 guint         id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgWispComponent *self = LRG_WISP_COMPONENT (object);

	switch (id)
	{
	case PROP_STRENGTH: self->strength = g_value_get_float (value); break;
	case PROP_LASTS:    self->lasts = g_value_get_float (value); self->since = 0.0f; break;
	case PROP_RADIUS:   self->radius = g_value_get_float (value); break;
	case PROP_RISES:    self->rises = g_value_get_float (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_wisp_component_finalize (GObject *object)
{
	LrgWispComponent *self = LRG_WISP_COMPONENT (object);

	g_array_unref (self->bits);
	g_weak_ref_clear (&self->air);
	G_OBJECT_CLASS (lrg_wisp_component_parent_class)->finalize (object);
}

static void
lrg_wisp_component_class_init (LrgWispComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_wisp_component_get_property;
	object_class->set_property = lrg_wisp_component_set_property;
	object_class->finalize = lrg_wisp_component_finalize;
	LRG_COMPONENT_CLASS (klass)->fixed_update = lrg_wisp_component_fixed_update;
	LRG_COMPONENT_CLASS (klass)->collect_render = lrg_wisp_component_collect_render;

	/**
	 * LrgWispComponent:strength:
	 *
	 * How thick its smoke is.
	 *
	 * Since: 0.54
	 */
	properties[PROP_STRENGTH] = g_param_spec_float ("strength", NULL, "How thick the smoke is", 0.0f, 1.0f, 0.7f, rw);
	/**
	 * LrgWispComponent:lasts:
	 *
	 * s until it has died away, 0 for never.  Setting it begins anew.
	 *
	 * Since: 0.54
	 */
	properties[PROP_LASTS] = g_param_spec_float ("lasts", NULL, "s that it smokes", 0.0f, 1e6f, 0.0f, rw);
	/**
	 * LrgWispComponent:radius:
	 *
	 * m, half as wide as it is where it begins.
	 *
	 * Since: 0.54
	 */
	properties[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "m", 0.0005f, 0.5f, 0.003f, rw);
	/**
	 * LrgWispComponent:rises:
	 *
	 * m/s in still air.
	 *
	 * Since: 0.54
	 */
	properties[PROP_RISES] = g_param_spec_float ("rises", NULL, "m/s", 0.0f, 10.0f, 0.3f, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_wisp_component_init (LrgWispComponent *self)
{
	self->strength = 0.7f;
	self->radius = 0.003f;
	self->rises = 0.3f;
	self->bits = g_array_new (FALSE, FALSE, sizeof (Bit));
	self->turn = 0.7f * (gfloat) (GPOINTER_TO_SIZE (self) >> 5 & 15u);
	g_weak_ref_init (&self->air, NULL);
}

LrgWispComponent *
lrg_wisp_component_new (gfloat lasts)
{
	return g_object_new (LRG_TYPE_WISP_COMPONENT, "lasts", isfinite (lasts) ? CLAMP (lasts, 0.0f, 1e6f) : 0.0f, NULL);
}
