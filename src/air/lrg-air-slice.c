/* lrg-air-slice.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSlice.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-flow-private.h"
#include "lrg-air-slice.h"

#define MOST_POINTS 256u
#define SHADES      32u

struct _LrgAirSlice
{
	GObject        parent_instance;

	LrgAirQuantity quantity;
	guint          axis;
	guint          a;             /* its first axis */
	guint          b;
	guint          n[2];
	gfloat         origin[3];
	gfloat         cell;
	gfloat         low;
	gfloat         high;
	gfloat        *value;         /* NAN: solid */
	gfloat        *wind;          /* 3 a point */
};

G_DEFINE_FINAL_TYPE (LrgAirSlice, lrg_air_slice, G_TYPE_OBJECT)

GType
lrg_air_quantity_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_AIR_QUANTITY_PRESSURE, "LRG_AIR_QUANTITY_PRESSURE", "pressure" },
			{ LRG_AIR_QUANTITY_WIND, "LRG_AIR_QUANTITY_WIND", "wind" },
			{ LRG_AIR_QUANTITY_TEMPERATURE, "LRG_AIR_QUANTITY_TEMPERATURE", "temperature" },
			{ LRG_AIR_QUANTITY_SMOKE, "LRG_AIR_QUANTITY_SMOKE", "smoke" },
			{ LRG_AIR_QUANTITY_GAS, "LRG_AIR_QUANTITY_GAS", "gas" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgAirQuantity", values));
	}
	return (GType) type;
}

static void
lrg_air_slice_finalize (GObject *object)
{
	LrgAirSlice *self = LRG_AIR_SLICE (object);

	g_free (self->value);
	g_free (self->wind);
	G_OBJECT_CLASS (lrg_air_slice_parent_class)->finalize (object);
}

static void
lrg_air_slice_class_init (LrgAirSliceClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_air_slice_finalize;
}

static void
lrg_air_slice_init (LrgAirSlice *self)
{
}

LrgAirSlice *
lrg_air_slice_new (LrgAirState    *state,
                   LrgAirQuantity  quantity,
                   LrgAirSpecies   species,
                   const gfloat   *min,
                   const gfloat   *max,
                   guint           axis,
                   gfloat          at,
                   gfloat          cell)
{
	LrgAirSlice *self;
	gfloat       least = G_MAXFLOAT;
	gfloat       most = -G_MAXFLOAT;
	guint        x;
	guint        y;

	g_return_val_if_fail (state != NULL && min != NULL && max != NULL && axis < 3 && cell > 0.0f, NULL);
	g_return_val_if_fail ((guint) species < LRG_AIR_N_SPECIES, NULL);
	g_return_val_if_fail (max[0] > min[0] && max[1] > min[1] && max[2] > min[2], NULL);

	self = g_object_new (LRG_TYPE_AIR_SLICE, NULL);
	self->quantity = quantity;
	self->axis = axis;
	self->a = axis == 0 ? 2 : 0;
	self->b = axis == 1 ? 2 : 1;
	self->cell = MAX (cell, MAX (max[self->a] - min[self->a], max[self->b] - min[self->b]) / (gfloat) MOST_POINTS);
	self->n[0] = CLAMP ((guint) ceilf ((max[self->a] - min[self->a]) / self->cell - 1e-3f), 1u, MOST_POINTS);
	self->n[1] = CLAMP ((guint) ceilf ((max[self->b] - min[self->b]) / self->cell - 1e-3f), 1u, MOST_POINTS);
	memcpy (self->origin, min, sizeof self->origin);
	self->origin[axis] = at;
	self->value = g_new (gfloat, self->n[0] * self->n[1]);
	self->wind = g_new0 (gfloat, 3u * self->n[0] * self->n[1]);
	for (y = 0; y < self->n[1]; y++)
		for (x = 0; x < self->n[0]; x++)
		{
			const guint  i = y * self->n[0] + x;
			gfloat       p[3];
			LrgAirSample air;
			gfloat       v = NAN;

			memcpy (p, self->origin, sizeof p);
			p[self->a] += ((gfloat) x + 0.5f) * self->cell;
			p[self->b] += ((gfloat) y + 0.5f) * self->cell;
			if (lrg_air_state_sample (state, p, &air))
			{
				switch (quantity)
				{
				case LRG_AIR_QUANTITY_WIND:
					v = sqrtf (air.velocity[0] * air.velocity[0] + air.velocity[1] * air.velocity[1] + air.velocity[2] * air.velocity[2]);
					break;
				case LRG_AIR_QUANTITY_TEMPERATURE:
					v = air.temperature - 273.15f;
					break;
				case LRG_AIR_QUANTITY_SMOKE:
					v = 1e6f * air.content[LRG_AIR_SOOT];
					break;
				case LRG_AIR_QUANTITY_GAS:
					v = (gfloat) (100.0 * lrg_air_sample_get_fraction (&air, species));
					break;
				case LRG_AIR_QUANTITY_PRESSURE:
				default:
					v = (gfloat) (air.pressure - _lrg_air_state_get_pressure_outside (state, p[1]));
				}
				memcpy (self->wind + 3u * i, air.velocity, sizeof air.velocity);
				least = MIN (least, v);
				most = MAX (most, v);
			}
			self->value[i] = v;
		}
	if (least > most)
		least = most = 0.0f;
	if (quantity == LRG_AIR_QUANTITY_PRESSURE)
	{
		/* a tenth of a pascal is nothing to look at */
		most = MAX (MAX (fabsf (least), fabsf (most)), 0.1f);
		least = -most;
	}
	else if (quantity != LRG_AIR_QUANTITY_TEMPERATURE)
		least = 0.0f;
	self->low = least;
	self->high = MAX (most, least + (quantity == LRG_AIR_QUANTITY_TEMPERATURE ? 1.0f : 1e-3f));
	return self;
}

void
lrg_air_slice_get_size (LrgAirSlice *self,
                        guint       *out_width,
                        guint       *out_height)
{
	g_return_if_fail (LRG_IS_AIR_SLICE (self) && out_width != NULL && out_height != NULL);
	*out_width = self->n[0];
	*out_height = self->n[1];
}

gboolean
lrg_air_slice_get_value (LrgAirSlice *self,
                         guint        x,
                         guint        y,
                         gfloat      *out_value)
{
	g_return_val_if_fail (LRG_IS_AIR_SLICE (self) && out_value != NULL, FALSE);

	*out_value = 0.0f;
	if (x >= self->n[0] || y >= self->n[1] || isnan (self->value[y * self->n[0] + x]))
		return FALSE;
	*out_value = self->value[y * self->n[0] + x];
	return TRUE;
}

void
lrg_air_slice_get_range (LrgAirSlice *self,
                         gfloat      *out_low,
                         gfloat      *out_high)
{
	g_return_if_fail (LRG_IS_AIR_SLICE (self) && out_low != NULL && out_high != NULL);
	*out_low = self->low;
	*out_high = self->high;
}

void
lrg_air_slice_set_range (LrgAirSlice *self,
                         gfloat       low,
                         gfloat       high)
{
	g_return_if_fail (LRG_IS_AIR_SLICE (self) && high > low);
	self->low = low;
	self->high = high;
}

const gchar *
lrg_air_slice_get_unit (LrgAirSlice *self)
{
	static const gchar *const units[] = { "Pa", "m/s", "\302\260C", "mg/m\302\263", "%" };

	g_return_val_if_fail (LRG_IS_AIR_SLICE (self), NULL);
	return units[MIN ((guint) self->quantity, G_N_ELEMENTS (units) - 1u)];
}

void
lrg_air_slice_get_color (LrgAirSlice *self,
                         gfloat       value,
                         gfloat      *out_color)
{
	/* less to more in even steps of brightness, also for the colour blind: five
	 * points of viridis; and blue, grey, red for what can be below nothing */
	static const gfloat rising[5][3] = {
		{ 0.267f, 0.005f, 0.329f }, { 0.230f, 0.322f, 0.546f }, { 0.128f, 0.567f, 0.551f }, { 0.369f, 0.789f, 0.383f },
		{ 0.993f, 0.906f, 0.144f }
	};
	static const gfloat both[5][3] = {
		{ 0.02f, 0.19f, 0.58f }, { 0.36f, 0.62f, 0.87f }, { 0.86f, 0.86f, 0.86f }, { 0.94f, 0.52f, 0.38f }, { 0.65f, 0.02f, 0.10f }
	};
	const gfloat (*map)[3];
	gfloat       t;
	guint        i;
	guint        k;

	g_return_if_fail (LRG_IS_AIR_SLICE (self) && out_color != NULL);

	map = self->quantity == LRG_AIR_QUANTITY_PRESSURE ? both : rising;
	t = 4.0f * CLAMP ((value - self->low) / (self->high - self->low), 0.0f, 1.0f);
	i = MIN ((guint) t, 3u);
	for (k = 0; k < 3; k++)
		out_color[k] = map[i][k] + (t - (gfloat) i) * (map[i + 1u][k] - map[i][k]);
}

static guint
shade_of (const LrgAirSlice *self,
          gfloat             v)
{
	return isnan (v) ? G_MAXUINT
	       : (guint) (CLAMP ((v - self->low) / (self->high - self->low), 0.0f, 1.0f) * (gfloat) (SHADES - 1u) + 0.5f);
}

void
lrg_air_slice_debug_draw (LrgAirSlice  *self,
                          LrgDebugDraw *draw,
                          gfloat        opacity,
                          gboolean      arrows)
{
	const guint step = MAX (MAX (self->n[0], self->n[1]) / 32u, 2u);
	gfloat      fastest = 0.0f;
	guint       x;
	guint       y;
	guint       k;

	g_return_if_fail (LRG_IS_AIR_SLICE (self) && LRG_IS_DEBUG_DRAW (draw));

	lrg_debug_draw_push (draw);
	lrg_debug_draw_set_solid (draw, TRUE);
	/* what has one shade along a row is one flat box */
	for (y = 0; y < self->n[1]; y++)
		for (x = 0; x < self->n[0];)
		{
			const guint shade = shade_of (self, self->value[y * self->n[0] + x]);
			guint       end = x + 1u;
			gfloat      color[3];
			gfloat      lo[3];
			gfloat      hi[3];

			while (end < self->n[0] && shade_of (self, self->value[y * self->n[0] + end]) == shade)
				end++;
			if (shade != G_MAXUINT)
			{
				g_autoptr(GrlVector3) a = NULL;
				g_autoptr(GrlVector3) b = NULL;
				g_autoptr(GrlColor)   c = NULL;

				lrg_air_slice_get_color (self, self->low + (gfloat) shade / (gfloat) (SHADES - 1u) * (self->high - self->low), color);
				memcpy (lo, self->origin, sizeof lo);
				memcpy (hi, self->origin, sizeof hi);
				lo[self->axis] -= 0.002f;
				hi[self->axis] += 0.002f;
				lo[self->a] += (gfloat) x * self->cell;
				hi[self->a] += (gfloat) end * self->cell;
				lo[self->b] += (gfloat) y * self->cell;
				hi[self->b] += (gfloat) (y + 1u) * self->cell;
				a = grl_vector3_new (lo[0], lo[1], lo[2]);
				b = grl_vector3_new (hi[0], hi[1], hi[2]);
				c = grl_color_new ((guint8) (255.0f * color[0]), (guint8) (255.0f * color[1]), (guint8) (255.0f * color[2]),
				                   (guint8) (255.0f * CLAMP (opacity, 0.0f, 1.0f)));
				lrg_debug_draw_box (draw, a, b, c, 0.0f);
			}
			x = end;
		}
	lrg_debug_draw_set_solid (draw, FALSE);
	for (x = 0; x < self->n[0] * self->n[1]; x++)
		fastest = MAX (fastest, hypotf (self->wind[3u * x + self->a], self->wind[3u * x + self->b]));
	if (arrows && fastest > 0.02f)
	{
		g_autoptr(GrlColor) white = grl_color_new (255, 255, 255, 230);

		for (y = step / 2u; y < self->n[1]; y += step)
			for (x = step / 2u; x < self->n[0]; x += step)
			{
				const gfloat         *w = self->wind + 3u * (y * self->n[0] + x);
				const gfloat          speed = hypotf (w[self->a], w[self->b]);
				/* the root, or a draught beside a jet would not be seen */
				const gfloat          length = 0.9f * (gfloat) step * self->cell * sqrtf (speed / fastest);
				g_autoptr(GrlVector3) from = NULL;
				g_autoptr(GrlVector3) to = NULL;
				gfloat                p[3];
				gfloat                q[3];

				if (speed < 0.02f * fastest)
					continue;
				memcpy (p, self->origin, sizeof p);
				p[self->axis] += 0.01f;
				p[self->a] += ((gfloat) x + 0.5f) * self->cell;
				p[self->b] += ((gfloat) y + 0.5f) * self->cell;
				memcpy (q, p, sizeof q);
				for (k = 0; k < 2; k++)
				{
					const guint axis = k == 0 ? self->a : self->b;

					p[axis] -= 0.5f * length * w[axis] / speed;
					q[axis] += 0.5f * length * w[axis] / speed;
				}
				from = grl_vector3_new (p[0], p[1], p[2]);
				to = grl_vector3_new (q[0], q[1], q[2]);
				lrg_debug_draw_arrow (draw, from, to, 0.3f * length, white, 0.0f);
			}
	}
	lrg_debug_draw_pop (draw);
}
