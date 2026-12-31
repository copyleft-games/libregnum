/* lrg-room-fire-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a fire takes from the air of a room, and what the room gives back to it.
 */

#pragma once

#include "../air/lrg-air-flow.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

/* W that a m2 of fire gives, as wood and furniture burn (SFPE: 150 to 500 kW, quoted), and what a
 * cell of a fire3d of a usual size is taken for when something beside it gets warm by it */
#define WATTS_FOR_M2       (2.5e5)
#define BURNING_CELL_WATTS (0.25 * 0.25 * WATTS_FOR_M2)

/* The air in front of @at: that at the place itself or beside it, for what lies in a wall.
 * FALSE for the open air.  @coarse: as it is without the detailed smoke of the level, for what
 * decides something. */
G_GNUC_INTERNAL gboolean _lrg_room_fire_find     (LrgAirFlow   *flow,
                                                  const gfloat *at,
                                                  gboolean      coarse,
                                                  gfloat       *out_near,
                                                  LrgAirSample *out_air);
/* Burns @joules at @at with the air there; what finds no oxygen stays as gas in the room when
 * @gassy, and goes off as soon as it can.  Returns the share there was oxygen for. */
G_GNUC_INTERNAL gdouble  _lrg_room_fire_burn     (LrgAirFlow   *flow,
                                                  const gfloat *at,
                                                  gdouble       joules,
                                                  gdouble       soot,
                                                  gboolean      gassy);
/* Without burning: the share there would be flames for */
G_GNUC_INTERNAL gdouble  _lrg_room_fire_ask      (LrgAirFlow   *flow,
                                                  const gfloat *at);
/* Puts @kg of something into the room in front of @at.  FALSE in the open. */
G_GNUC_INTERNAL gboolean _lrg_room_fire_release  (LrgAirFlow   *flow,
                                                  const gfloat *at,
                                                  LrgAirSpecies what,
                                                  gdouble       kg,
                                                  gdouble       kelvin);
/* W/m2 that the hot smoke over @at shines down on it */
G_GNUC_INTERNAL gdouble  _lrg_room_fire_get_flux (LrgAirFlow   *flow,
                                                  const gfloat *at);

G_END_DECLS
