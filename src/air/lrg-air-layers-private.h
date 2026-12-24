/* lrg-air-layers-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgAirLayers gives to LrgAirFlow: the air of every room by height at one
 * moment, which any thread may read.
 */

#pragma once

#include "lrg-air-layers.h"

G_BEGIN_DECLS

typedef struct
{
	guint         n_index;     /* by the number of a room */
	guint        *first;       /* its first layer + 1, 0 for none */
	guint        *count;
	guint         n_layers;
	LrgAirSample *air;         /* one a layer, from the floor up */
	gfloat       *low;         /* its bottom and top in the world */
	gfloat       *high;
} AirLayerState;

G_GNUC_INTERNAL AirLayerState * _lrg_air_layer_state_new  (LrgAirLayers        *self);
G_GNUC_INTERNAL void            _lrg_air_layer_state_free (AirLayerState       *self);

/* Puts what stands at @height of @room into @out: everything but its velocity
 * and its room.  FALSE when that room has no layers. */
G_GNUC_INTERNAL gboolean        _lrg_air_layer_state_at   (const AirLayerState *self,
                                                           guint                room,
                                                           gfloat               height,
                                                           LrgAirSample        *out);

/* Something that moves through a room leaves a wake, and that mixes the layers
 * it goes through: LrgAirFlow says so for every mover of a step. */
G_GNUC_INTERNAL void            _lrg_air_layers_wake      (LrgAirLayers        *self,
                                                           const gfloat        *center,
                                                           gdouble              radius,
                                                           const gfloat        *velocity);

G_END_DECLS
