/* lrg-strap.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgStrap: a strap, rope, cable or chain that bears a load: it stretches, sags,
 * hums, frays strand by strand, snaps and whips back.  LrgRope is one that only
 * hangs.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-sounding-plate.h"
#include "lrg-stuff.h"

G_BEGIN_DECLS

#define LRG_TYPE_STRAP (lrg_strap_get_type ())

/**
 * LrgStrap:
 *
 * A line of masses and springs, stepped as finely as the waves in it ask for,
 * so that what is heard is what moves.  It is made of strands of which some
 * are weaker than others; those that tear leave their load to the rest (Daniels
 * 1945).
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgStrap, lrg_strap, LRG, STRAP, GObject)

/**
 * lrg_strap_new:
 * @stuff: what it is made of: `stiffness`, `tensile-strength`, `density` and, if
 *   known, `damping` and `strength-scatter` (Weibull's modulus of its strands)
 * @length: m without load
 * @width: m
 * @thickness: m; as @width for a round one, whose section is a circle
 *
 * Returns: (transfer full): a strap
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgStrap * lrg_strap_new (const LrgStuff *stuff,
                          gdouble         length,
                          gdouble         width,
                          gdouble         thickness);

/**
 * lrg_strap_set_make:
 * @self: an #LrgStrap
 * @stiffness: of it by that of solid material of the same section
 * @strength: the same for strength
 * @mass: the same for mass
 *
 * What weaving, laying or linking makes of the material: about 0.4, 0.5 and 0.7
 * for webbing, 0.35, 0.5 and 0.6 for wire rope.  1, 1 and 1 at first.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_set_make (LrgStrap *self,
                         gdouble   stiffness,
                         gdouble   strength,
                         gdouble   mass);

/**
 * lrg_strap_set_pace:
 * @self: an #LrgStrap
 * @damping: how fast its swinging dies away, by nature
 * @ageing: how fast loads that stay wear it out, by nature
 * @sawing: how fast an edge saws through it, by nature
 *
 * 1, 1 and 1 at first.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_set_pace (LrgStrap *self,
                         gdouble   damping,
                         gdouble   ageing,
                         gdouble   sawing);

/**
 * lrg_strap_set_creaks:
 * @self: an #LrgStrap
 * @share: of what it pulls with; 0: it is quiet
 *
 * A strap sticks in what it is threaded through, until its pull has changed by so
 * much, and then slips on with a knock.  Many of those one after the other are a
 * creak.  It is only heard: what the strap does is the same.  0 at first.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_set_creaks (LrgStrap *self,
                           gdouble   share);

/**
 * LRG_STRAP_MOST_BENDS:
 *
 * The most places at which one strap goes round something.
 *
 * Since: 0.38
 */
#define LRG_STRAP_MOST_BENDS (12)

/**
 * lrg_strap_set_edge:
 * @self: an #LrgStrap
 * @radius: m of the edges it is bent round; 5 mm at first
 * @hardness: Pa of what they are made of; 0, as at first, saws nothing
 *
 * What it does to the strap to slide to and fro there.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_set_edge (LrgStrap *self,
                         gdouble   radius,
                         gdouble   hardness);

/**
 * lrg_strap_find_way:
 * @from: (array fixed-size=3): m
 * @to: (array fixed-size=3): m
 * @corners: (array): x, y and z of the corners of something convex, one after the other
 * @n_corners: how many
 * @over: (array fixed-size=3): the side on which it is to go round it, such as up
 * @out_bends: (out caller-allocates) (array length=max_bends): room for x, y and z of the
 *   places where it bends
 * @max_bends: how many there is room for
 *
 * The shortest way from one end to the other over a thing, in the plane that has both
 * ends and @over in it.
 *
 * Returns: how many bends it has; 0 when nothing is in the way
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_strap_find_way (const gdouble *from,
                          const gdouble *to,
                          const gdouble *corners,
                          guint          n_corners,
                          const gdouble *over,
                          gdouble       *out_bends,
                          guint          max_bends);

/**
 * lrg_strap_set_bends:
 * @self: an #LrgStrap
 * @points: (array) (nullable): x, y and z of each, from its start on
 * @n_points: how many, up to %LRG_STRAP_MOST_BENDS and less than its segments
 *
 * Where it goes round something at the end of the next step.  It pulls with one force on
 * all of its length: that it sticks to what it lies on is not counted.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_set_bends (LrgStrap      *self,
                          const gdouble *points,
                          guint          n_points);

/**
 * lrg_strap_get_way:
 * @self: an #LrgStrap
 *
 * Returns: m from end to end, along its bends
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_strap_get_way (LrgStrap *self);

/**
 * lrg_strap_set_segments:
 * @self: an #LrgStrap
 * @segments: 4 to 128; 16 at first
 *
 * How finely it is cut.  Work goes with the square of it.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_set_segments (LrgStrap *self,
                             guint     segments);

/**
 * lrg_strap_set_lively:
 * @self: an #LrgStrap
 * @lively: whether it moves by itself
 *
 * %FALSE for those far away: its pull is still right and it tears when it has to,
 * but its line is only the arc it hangs in, and it is not heard.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_set_lively (LrgStrap *self,
                           gboolean  lively);

/**
 * lrg_strap_set_length:
 * @self: an #LrgStrap
 * @length: m without load
 *
 * Winds it in or lets it out, as a ratchet or winch does.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_set_length (LrgStrap *self,
                           gdouble   length);

/**
 * lrg_strap_get_length:
 * @self: an #LrgStrap
 *
 * Returns: m without load
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_strap_get_length (LrgStrap *self);

/**
 * lrg_strap_set_gravity:
 * @self: an #LrgStrap
 * @gravity: (array fixed-size=3): m/s2, with what the level is accelerated by
 *
 * Says which way is down; 9.81 along -y at first.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_set_gravity (LrgStrap      *self,
                            const gdouble *gravity);

/**
 * lrg_strap_set_air:
 * @self: an #LrgStrap
 * @density: kg/m3; 0 in a vacuum
 *
 * Says what it moves in.  Air at first.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_set_air (LrgStrap *self,
                        gdouble   density);

/**
 * lrg_strap_set_shaking:
 * @self: an #LrgStrap
 * @acceleration: m/s2, root mean square
 * @low: Hz
 * @high: Hz
 *
 * Shakes the place its start is fastened to, faster than bodies of a level move:
 * an engine under a deck, wheels on a road.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_set_shaking (LrgStrap *self,
                            gdouble   acceleration,
                            gdouble   low,
                            gdouble   high);

/**
 * lrg_strap_set_box:
 * @self: an #LrgStrap
 * @index: 0 to 7
 * @matrix: (array fixed-size=16) (nullable): where a box is, as entities have it;
 *   %NULL to take it away
 * @half: (array fixed-size=3) (nullable): half its sizes
 *
 * Something the strap cannot go through and slaps against.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_set_box (LrgStrap     *self,
                        guint         index,
                        const gfloat *matrix,
                        const gfloat *half);

/**
 * lrg_strap_set_ends:
 * @self: an #LrgStrap
 * @start: (array fixed-size=3): m
 * @end: (array fixed-size=3): m
 *
 * Where its two ends are at the end of the next step.  The first time it is laid
 * out between them.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_set_ends (LrgStrap      *self,
                         const gdouble *start,
                         const gdouble *end);

/**
 * lrg_strap_step:
 * @self: an #LrgStrap
 * @seconds: any time
 *
 * Moves it, and lets strands tear.  Its ends go to where lrg_strap_set_ends()
 * said at an even speed.
 *
 * Returns: %TRUE when it snapped in this step
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_strap_step (LrgStrap *self,
                         gdouble   seconds);

/**
 * lrg_strap_get_pull:
 * @self: an #LrgStrap
 * @distance: m between its ends
 * @out_stiffness: (out) (optional): N/m there
 *
 * What it pulls with when it is at rest, as it is now, frayed or not: a flat arc
 * that stretches (Irvine 1981).
 *
 * Returns: N
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_strap_get_pull (LrgStrap *self,
                            gdouble   distance,
                            gdouble  *out_stiffness);

/**
 * lrg_strap_get_tension:
 * @self: an #LrgStrap
 *
 * Returns: N in it, the mean over the last step
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_strap_get_tension (LrgStrap *self);

/**
 * lrg_strap_get_strength:
 * @self: an #LrgStrap
 *
 * Returns: N that the strands it still has bear for some minutes
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_strap_get_strength (LrgStrap *self);

/**
 * lrg_strap_get_whole:
 * @self: an #LrgStrap
 *
 * Returns: the share of its strands that hold where it is weakest
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_strap_get_whole (LrgStrap *self);

/**
 * lrg_strap_get_snapped:
 * @self: an #LrgStrap
 * @out_place: (out) (optional): where it is weakest, 0 to 1 along it
 *
 * Returns: whether it is in two
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_strap_get_snapped (LrgStrap *self,
                                gdouble  *out_place);

/**
 * lrg_strap_cut:
 * @self: an #LrgStrap
 * @place: 0 to 1 along it
 * @share: of its strands, 0 to 1
 *
 * Cuts some of it through: a sharp edge, a knife, a bullet.  It is weakest in one
 * place only: a second cut elsewhere counts there.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_cut (LrgStrap *self,
                    gdouble   place,
                    gdouble   share);

/**
 * lrg_strap_get_note:
 * @self: an #LrgStrap
 * @mode: from 1
 *
 * Returns: Hz it hums with under its present tension, n / 2 l root (T / m)
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_strap_get_note (LrgStrap *self,
                            guint     mode);

/**
 * lrg_strap_get_n_points:
 * @self: an #LrgStrap
 *
 * Returns: how many points its line has: the segments and one
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_strap_get_n_points (LrgStrap *self);

/**
 * lrg_strap_get_point:
 * @self: an #LrgStrap
 * @index: from its start
 * @out_position: (out caller-allocates) (array fixed-size=3): m
 * @out_velocity: (out caller-allocates) (array fixed-size=3) (optional): m/s
 *
 * Where a point of it is.  When it has snapped, the line is broken after the point
 * lrg_strap_get_break() tells.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_get_point (LrgStrap *self,
                          guint     index,
                          gdouble  *out_position,
                          gdouble  *out_velocity);

/**
 * lrg_strap_get_break:
 * @self: an #LrgStrap
 *
 * Returns: the last point of its first piece, or the one before where it is
 *   weakest while it is whole
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_strap_get_break (LrgStrap *self);

/**
 * lrg_strap_get_energy:
 * @self: an #LrgStrap
 *
 * Returns: J in it, of stretch and of motion
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_strap_get_energy (LrgStrap *self);

/**
 * lrg_strap_set_plate:
 * @self: an #LrgStrap
 * @end: 0 for its start, 1 for its end
 * @plate: (nullable): what it is fastened to there; %NULL: something that is not
 *   heard
 *
 * A strap has little to push the air with; what is heard is what it pulls at.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_set_plate (LrgStrap               *self,
                          guint                   end,
                          const LrgSoundingPlate *plate);

/**
 * lrg_strap_set_normal:
 * @self: an #LrgStrap
 * @end: 0 for its start, 1 for its end
 * @normal: (array fixed-size=3): square to the plate there; 0, 0, 0 when it is
 *   not known
 *
 * A plate is moved by what pulls square to it; what goes along it is hardly
 * heard.  Without this it is taken to lie at 45 degrees to the strap.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_set_normal (LrgStrap      *self,
                           guint          end,
                           const gdouble *normal);

/**
 * lrg_strap_make_sound:
 * @self: an #LrgStrap
 * @end: 0 for its start, 1 for its end
 * @time: when the steps since the last call began, in s
 *
 * What was heard there since the last call: the force its waves pull with, the
 * ticks of strands, the bang when it snaps, the slaps.  Sounds of one call after
 * the other join without a seam.
 *
 * Returns: (transfer full) (nullable): the sound, %NULL when it was quiet
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgAirPulse * lrg_strap_make_sound (LrgStrap *self,
                                    guint     end,
                                    gdouble   time);

/**
 * lrg_strap_repair:
 * @self: an #LrgStrap
 *
 * A new one in its place.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_repair (LrgStrap *self);

/**
 * lrg_strap_save_state:
 * @self: an #LrgStrap
 * @buffer: a buffer
 *
 * Writes strands, line and age.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_save_state (LrgStrap       *self,
                           LrgStateBuffer *buffer);

/**
 * lrg_strap_load_state:
 * @self: an #LrgStrap with as many segments
 * @buffer: a buffer
 * @error: return location for an error
 *
 * Reads what lrg_strap_save_state() has written.
 *
 * Returns: %FALSE when it does not fit; nothing is changed then
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_strap_load_state (LrgStrap        *self,
                               LrgStateBuffer  *buffer,
                               GError         **error);

G_END_DECLS
