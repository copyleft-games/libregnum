/* lrg-ground-soles.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What wheels do shows in columns of 10 cm, and a sole needs some of 5 mm.  So feet have a
 * ground of their own, whose nature is the other one as it lies there now.  Nothing goes
 * from one to the other: a wheel does not feel a print, and wipes it out.  It is never
 * stepped: a print has settled when it is made.
 */

#include "config.h"

#include <math.h>
#include <gio/gio.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../lrg-glib-compat-private.h"
#include "lrg-ground-private.h"
#include "lrg-ground-soles-private.h"

#define MOVED (0.002)           /* m that the ground below has to move for a print to be gone */

struct _LrgGroundSoles
{
	LrgGround *coarse;
	LrgGround *fine;
	gdouble    cell;        /* of the coarse one */

	/* What the coarse ground answered last.  A tile of the fine one asks the same few columns
	 * a thousand times; it is only kept while a print is pressed, when they stay as they are. */
	gboolean       keeps;
	gboolean       has_tops;
	gboolean       has_layers;
	gint           tops_at[2];
	gint           layers_at[2];
	gfloat         tops[4];
	LrgGroundLayer layers[LRG_GROUND_LAYERS];
	guint          n_layers;
};

/* The height of the coarse ground between its columns, along the triangles that it is drawn
 * with: their diagonal turns from one square to the next. */
static gdouble
find_height (LrgGroundSoles *self,
             gdouble         x,
             gdouble         z)
{
	const gdouble u = x / self->cell;
	const gdouble v = z / self->cell;
	const gint    i = (gint) floor (u);
	const gint    k = (gint) floor (v);
	const gdouble f = u - i;
	const gdouble g = v - k;
	gfloat        h[4];

	if (!self->keeps || !self->has_tops || self->tops_at[0] != i || self->tops_at[1] != k)
	{
		_lrg_ground_get_tops (self->coarse, i, k, 2, 2, self->tops);
		self->tops_at[0] = i;
		self->tops_at[1] = k;
		self->has_tops = TRUE;
	}
	memcpy (h, self->tops, sizeof h);
	if (((i + k) & 1) != 0)
	{
		/* cut from (1, 0) to (0, 1) */
		if (f + g <= 1.0)
			return (gdouble) h[0] + f * (gdouble) (h[1] - h[0]) + g * (gdouble) (h[2] - h[0]);
		return (gdouble) h[3] + (1.0 - f) * (gdouble) (h[2] - h[3]) + (1.0 - g) * (gdouble) (h[1] - h[3]);
	}
	/* from (0, 0) to (1, 1) */
	if (f >= g)
		return (gdouble) h[0] + f * (gdouble) (h[1] - h[0]) + g * (gdouble) (h[3] - h[1]);
	return (gdouble) h[0] + g * (gdouble) (h[2] - h[0]) + f * (gdouble) (h[3] - h[2]);
}

static void
find_cover (gdouble         x,
            gdouble         z,
            LrgGroundCover *out,
            gpointer        user_data)
{
	LrgGroundSoles       *self = user_data;
	const LrgGroundLayer *layers = self->layers;
	gint                  at[2];
	guint                 i;

	_lrg_ground_find_column (self->coarse, x, z, &at[0], &at[1]);
	if (!self->keeps || !self->has_layers || self->layers_at[0] != at[0] || self->layers_at[1] != at[1])
	{
		self->n_layers = lrg_ground_get_layers (self->coarse, x, z, self->layers);
		self->layers_at[0] = at[0];
		self->layers_at[1] = at[1];
		self->has_layers = TRUE;
	}
	out->surface = find_height (self, x, z);
	out->n_layers = 0;
	for (i = 0; i < self->n_layers; i++)
	{
		if (!(layers[i].thickness > 1e-4))
			continue;
		out->soils[out->n_layers] = layers[i].soil;
		out->thickness[out->n_layers++] = layers[i].thickness;
	}
}

LrgGroundSoles *
_lrg_ground_soles_new (LrgGround *coarse,
                       gdouble    cell)
{
	LrgGroundSoles *self = g_new0 (LrgGroundSoles, 1);
	LrgGroundSoil   soil;
	guint           i;

	self->coarse = coarse;
	self->cell = lrg_ground_get_cell (coarse);
	self->fine = lrg_ground_new (cell);
	for (i = 0; lrg_ground_get_soil (coarse, i, &soil); i++)
		(void) lrg_ground_add_soil (self->fine, &soil, NULL, NULL);
	lrg_ground_set_gravity (self->fine, _lrg_ground_get_gravity (coarse));
	lrg_ground_set_cover_func (self->fine, find_cover, self, NULL);
	return self;
}

void
_lrg_ground_soles_free (LrgGroundSoles *self)
{
	if (self == NULL)
		return;
	/* whoever draws it may have it a little longer, and then it asks nobody */
	lrg_ground_set_cover_func (self->fine, NULL, NULL, NULL);
	g_object_unref (self->fine);
	g_free (self);
}

LrgGround *
_lrg_ground_soles_get_ground (LrgGroundSoles *self)
{
	return self->fine;
}

gdouble
_lrg_ground_soles_press (LrgGroundSoles     *self,
                         gdouble             x,
                         gdouble             z,
                         gdouble             half_x,
                         gdouble             half_z,
                         gdouble             turn,
                         gdouble             tilt,
                         LrgGroundShapeFunc  func,
                         gpointer            user_data,
                         gdouble             force)
{
	LrgGroundLayer layers[LRG_GROUND_LAYERS];
	const guint    n = lrg_ground_get_layers (self->coarse, x, z, layers);
	const gdouble  reach = sqrt (half_x * half_x + half_z * half_z) + 0.05;
	gdouble        deep;

	/* a rut has borne more than a foot weighs */
	if (n == 0 || layers[n - 1u].borne >= force / (2.0 * half_x * half_z))
		return 0.0;
	self->keeps = TRUE;
	self->has_tops = FALSE;
	self->has_layers = FALSE;
	deep = lrg_ground_press_shape (self->fine, x, z, half_x, half_z, turn, tilt, func, user_data, force);
	self->keeps = FALSE;
	if (deep > 0.0)
		_lrg_ground_show (self->coarse, x, z, reach);
	return deep;
}

void
_lrg_ground_soles_follow (LrgGroundSoles *self,
                          gdouble         x0,
                          gdouble         z0,
                          gdouble         x1,
                          gdouble         z1)
{
	_lrg_ground_renew (self->fine, x0, z0, x1, z1, MOVED);
}

GBytes *
_lrg_ground_soles_pack (LrgGroundSoles *self)
{
	g_autoptr(LrgStateBuffer)  buffer = NULL;
	g_autoptr(GBytes)          bytes = NULL;
	g_autoptr(GZlibCompressor) zip = NULL;

	if (lrg_ground_get_n_tiles (self->fine) == 0)
		return NULL;
	buffer = lrg_state_buffer_new ();
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->fine), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	zip = g_zlib_compressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB, -1);
	return g_converter_convert_bytes (G_CONVERTER (zip), bytes, NULL);
}

gboolean
_lrg_ground_soles_unpack (LrgGroundSoles  *self,
                          GBytes          *packed,
                          GError         **error)
{
	g_autoptr(GZlibDecompressor) zip = g_zlib_decompressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB);
	g_autoptr(GBytes)            bytes = g_converter_convert_bytes (G_CONVERTER (zip), packed, error);
	g_autoptr(LrgStateBuffer)    buffer = NULL;
	const gdouble                side = lrg_ground_get_cell (self->fine) * LRG_GROUND_TILE;
	gint                         column;
	gint                         row;
	guint                        i;

	if (bytes == NULL)
		return FALSE;
	buffer = lrg_state_buffer_new_from_bytes (bytes);
	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->fine), buffer, error))
		return FALSE;
	/* where they lie the coarse ground is drawn too */
	for (i = 0; lrg_ground_get_tile (self->fine, i, &column, &row, NULL); i++)
		_lrg_ground_show (self->coarse, column * lrg_ground_get_cell (self->fine) + 0.5 * side, row * lrg_ground_get_cell (self->fine) + 0.5 * side, 0.75 * side);
	return TRUE;
}
