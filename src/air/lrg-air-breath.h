/* lrg-air-breath.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirBreath: what the air at a point does to somebody who breathes it.
 * Oxygen, carbon dioxide, what poisons, and the narcosis of a diver, from an
 * #LrgAirSample, which with #LrgAirLayers is the air at the height of the head
 * and not the mean of the room.
 *
 * docs/modules/air/layers.org, "Breathing".
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-air-gas.h"

G_BEGIN_DECLS

typedef struct _LrgAirBreath LrgAirBreath;

/**
 * LrgAirBreath:
 * @oxygen: share of the volume that is oxygen, 0.209 in ordinary air
 * @oxygen_pressure: its partial pressure in pascal: 21200 at sea level, under
 *   16000 is thin, under 11000 is where people fall over
 * @carbon_dioxide: share of the volume
 * @dose: how much of a dose that makes somebody unable to act is breathed in
 *   each second (Purser's fractional effective dose): add it up over time, and
 *   at 1 they are down.  0.00017 is an hour, 0.0017 six minutes
 * @breathing: how much harder they breathe than in fresh air, which is also
 *   how fast everything else gets into them: 1 in good air, 2.7 at 5 % of
 *   carbon dioxide
 * @narcosis: the partial pressure of nitrogen over that of ordinary air at sea
 *   level: 1 up here, 4 at 30 m under water, where divers go silly
 * @oxygen_toxic: the partial pressure of oxygen in bar; over 1.6 it is poison
 *   itself (the limit of diving)
 * @good: whether somebody can live in it: enough oxygen, not too much carbon
 *   dioxide and nothing that poisons fast
 *
 * What the air does to somebody who breathes it.  The numbers are those of a
 * grown person at rest, 25 litres a minute (Purser, SFPE Handbook, "Assessment
 * of Hazards to Occupants from Smoke, Toxic Gases and Heat").
 *
 * Since: 0.36
 */
struct _LrgAirBreath
{
	gfloat   oxygen;
	gdouble  oxygen_pressure;
	gfloat   carbon_dioxide;
	gdouble  dose;
	gfloat   breathing;
	gfloat   narcosis;
	gfloat   oxygen_toxic;
	gboolean good;
};

LRG_AVAILABLE_IN_ALL
GType lrg_air_breath_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_BREATH (lrg_air_breath_get_type ())

/**
 * lrg_air_breath_copy:
 * @breath: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_air_breath_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirBreath * lrg_air_breath_copy (const LrgAirBreath *breath);

/**
 * lrg_air_breath_free:
 * @breath: (nullable) (transfer full): an #LrgAirBreath
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_breath_free (LrgAirBreath *breath);

/**
 * lrg_air_breath_measure:
 * @air: the air where the head is (lrg_air_layers_get_at(),
 *   lrg_air_state_sample())
 * @out: (out caller-allocates): what it does
 *
 * Reads an #LrgAirSample as lungs do.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_breath_measure (const LrgAirSample *air,
                             LrgAirBreath       *out);

G_END_DECLS
