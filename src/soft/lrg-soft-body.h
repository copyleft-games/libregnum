/* lrg-soft-body.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftBody: something thick that gives: a cushion, a rubber ball, a jelly.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-soft-filling.h"
#include "lrg-soft-spring.h"
#include "lrg-soft-thing.h"

G_BEGIN_DECLS

#define LRG_TYPE_SOFT_BODY (lrg_soft_body_get_type ())

/**
 * LrgSoftBody:
 *
 * A closed mesh in a cage of cubes.  The cubes bend, keep their volume as Poisson's ratio
 * says, and carry the mesh along.  It is solid, or a skin with gas in it.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSoftBody, lrg_soft_body, LRG, SOFT_BODY, LrgSoftThing)

/**
 * lrg_soft_body_new:
 * @stuff: what it is made of: `stiffness`, `density` and, if known, `poisson-ratio`,
 *   `damping`, `yield-strength`, `porosity`
 * @points: (array length=n_floats): x, y and z of the corners of a closed mesh, m
 * @n_floats: three for each corner
 * @triangles: (array length=n_indices): three corners for each triangle, counterclockwise
 *   from outside
 * @n_indices: three for each triangle
 * @cell: m, the edge of a cube; 0: a sixth of its longest side.  Half as large costs some
 *   sixteen times as much
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): it, at rest where the mesh is; %NULL for a mesh
 *   that is not closed or a cage of more than 32768 cubes
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftBody * lrg_soft_body_new (const LrgStuff *stuff,
                                 const gfloat   *points,
                                 guint           n_floats,
                                 const guint32  *triangles,
                                 guint           n_indices,
                                 gdouble         cell,
                                 GError        **error);

/**
 * lrg_soft_body_new_box:
 * @stuff: what it is made of
 * @half: (array fixed-size=3): m from its middle to its sides
 * @cell: m, about the edge of a cube; 0: a sixth of its longest side
 *
 * A box about 0, 0, 0 with a mesh fine enough to be dented.
 *
 * Returns: (transfer full) (nullable): it; %NULL for sizes that cannot be
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftBody * lrg_soft_body_new_box (const LrgStuff *stuff,
                                     const gfloat   *half,
                                     gdouble         cell);

/**
 * lrg_soft_body_new_ball:
 * @stuff: what it is made of
 * @radius: m
 * @cell: m, the edge of a cube; 0: a sixth of its width
 *
 * A ball about 0, 0, 0.
 *
 * Returns: (transfer full) (nullable): it; %NULL for sizes that cannot be
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftBody * lrg_soft_body_new_ball (const LrgStuff *stuff,
                                      gdouble         radius,
                                      gdouble         cell);

/**
 * lrg_soft_body_place:
 * @self: an #LrgSoftBody
 * @matrix: (array fixed-size=16): where to, by columns, without a scale, for its shape as
 *   it was made
 *
 * Puts it there at once, at rest and without load.  What stayed bent stays.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_place (LrgSoftBody  *self,
                          const gfloat *matrix);

/**
 * lrg_soft_body_get_place:
 * @self: an #LrgSoftBody
 * @out_matrix: (out caller-allocates) (array fixed-size=16): how it lies as a whole, by
 *   columns: the turn and place that fit its corners best
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_get_place (LrgSoftBody *self,
                              gfloat      *out_matrix);

/**
 * lrg_soft_body_set_velocity:
 * @self: an #LrgSoftBody
 * @velocity: (array fixed-size=3): m/s of its middle
 * @spin: (array fixed-size=3) (nullable): rad/s about that
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_set_velocity (LrgSoftBody  *self,
                                 const gfloat *velocity,
                                 const gfloat *spin);

/**
 * lrg_soft_body_set_gas:
 * @self: an #LrgSoftBody
 * @skin: m, how thick its skin is; 0: it is solid again
 * @pressure: Pa above the air outside, as it was made; 0: as much as outside
 * @leak: share of the gas that is lost in a second
 *
 * Makes a ball, a tyre, an air bed of it: only a skin with gas in it, which is pressed
 * together as fast blows do it (p V^1.4).
 *
 * Returns: %FALSE when that cannot be
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_body_set_gas (LrgSoftBody *self,
                                gdouble      skin,
                                gdouble      pressure,
                                gdouble      leak);

/**
 * lrg_soft_body_get_pressure:
 * @self: an #LrgSoftBody
 *
 * Returns: Pa in it above the air outside, now; 0 for one that is solid
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_body_get_pressure (LrgSoftBody *self);

/**
 * lrg_soft_body_get_volume:
 * @self: an #LrgSoftBody
 *
 * Returns: m3 within its mesh, now
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_body_get_volume (LrgSoftBody *self);

/**
 * lrg_soft_body_set_frame:
 * @self: an #LrgSoftBody
 * @frame: 0 to 4095: a bone, a hand, anything that is moved from outside
 * @matrix: (array fixed-size=16): its place in the world at the end of the coming step
 *
 * As lrg_soft_rods_set_frame().
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_set_frame (LrgSoftBody  *self,
                              guint         frame,
                              const gfloat *matrix);

/**
 * lrg_soft_body_hold:
 * @self: an #LrgSoftBody
 * @low: (array fixed-size=3): the lowest corner of a box in the world, m
 * @high: (array fixed-size=3): its highest corner
 * @frame: by which frame; %G_MAXUINT lets go
 *
 * Holds the corners of its cage that lie in that box where they are now, relative to the
 * frame: flesh on a bone, a cushion on a chair.
 *
 * Returns: how many corners that were
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
guint lrg_soft_body_hold (LrgSoftBody  *self,
                          const gfloat *low,
                          const gfloat *high,
                          guint         frame);

/**
 * lrg_soft_body_get_triangles:
 * @self: an #LrgSoftBody
 * @out_n_indices: (out) (optional): three for each triangle
 *
 * Returns: (transfer none) (array length=out_n_indices): corners of
 *   lrg_soft_thing_get_points(); they stay
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
const guint32 * lrg_soft_body_get_triangles (LrgSoftBody *self,
                                             guint       *out_n_indices);

/**
 * lrg_soft_body_get_normals:
 * @self: an #LrgSoftBody
 * @out_n_floats: (out) (optional): three for each corner
 *
 * Returns: (transfer none) (array length=out_n_floats): which way the mesh looks at each
 *   corner, now
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_soft_body_get_normals (LrgSoftBody *self,
                                          guint       *out_n_floats);

/**
 * lrg_soft_body_get_cage:
 * @self: an #LrgSoftBody
 * @out_cell: (out) (optional): m, the edge of a cube
 *
 * Returns: how many cubes it has
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
guint lrg_soft_body_get_cage (LrgSoftBody *self,
                              gdouble     *out_cell);

/**
 * lrg_soft_body_get_dent:
 * @self: an #LrgSoftBody
 *
 * Returns: the largest strain that stayed in it; 0: it has the shape it was made with
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_body_get_dent (LrgSoftBody *self);

/**
 * lrg_soft_body_smooth_out:
 * @self: an #LrgSoftBody
 *
 * Forgets what stayed bent, as somebody who shakes up a cushion does.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_smooth_out (LrgSoftBody *self);

/**
 * lrg_soft_body_new_pillow:
 * @stuff: what it is made of, until something is filled in
 * @half: (array fixed-size=3): m from its middle to its sides, and to its top
 * @cell: m, the edge of a cube; 0: an eighth of its longest side
 *
 * Two sheets that are sewn together all round, blown up: highest in its middle, along x and z.
 *
 * Returns: (transfer full) (nullable): it; %NULL for sizes that cannot be
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftBody * lrg_soft_body_new_pillow (const LrgStuff *stuff,
                                        const gfloat   *half,
                                        gdouble         cell);

/**
 * lrg_soft_body_add_filling:
 * @self: an #LrgSoftBody
 * @filling: (transfer none): what goes in; from now on the body keeps it up to date
 * @height: m of the layer that it is; 0: it shares what the others leave
 *
 * Fills it, from below upwards along its own y as it was made: springs, then foam, then
 * wadding.  Its own material no longer counts then, but for friction.
 *
 * Returns: %FALSE for a height that cannot be, or more than 16 layers
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_body_add_filling (LrgSoftBody    *self,
                                    LrgSoftFilling *filling,
                                    gdouble         height);

/**
 * lrg_soft_body_get_n_fillings:
 * @self: an #LrgSoftBody
 *
 * Returns: how many layers are in it
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
guint lrg_soft_body_get_n_fillings (LrgSoftBody *self);

/**
 * lrg_soft_body_get_filling:
 * @self: an #LrgSoftBody
 * @index: 0: the lowest
 *
 * Returns: (transfer none) (nullable): that one, with what is left of it and how flat it is
 *   on the whole
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftFilling * lrg_soft_body_get_filling (LrgSoftBody *self,
                                            guint        index);

/**
 * lrg_soft_body_take_filling:
 * @self: an #LrgSoftBody
 * @index: of a loose filling
 * @mass: kg, dry
 *
 * Returns: (transfer full) (nullable): what was taken out; %NULL when nothing can be
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftFilling * lrg_soft_body_take_filling (LrgSoftBody *self,
                                             guint        index,
                                             gdouble      mass);

/**
 * lrg_soft_body_put_filling:
 * @self: an #LrgSoftBody
 * @index: which of its loose fillings it goes to
 * @other: (transfer none): more of the same; empty afterwards
 *
 * Returns: %FALSE when that does not mix
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_body_put_filling (LrgSoftBody    *self,
                                    guint           index,
                                    LrgSoftFilling *other);

/**
 * lrg_soft_body_set_cover:
 * @self: an #LrgSoftBody
 * @stuff: (nullable): cloth or film: `stiffness`, `density`, `tensile-strength`,
 *   `tear-strength`; %NULL: none
 * @thickness: m
 * @seam: N/m that its seam bears, round the middle of its height; 0: as much as the cloth
 *
 * It pulls when it is stretched and lies in folds otherwise.  Gas needs none: its skin is
 * said by lrg_soft_body_set_gas().
 *
 * Returns: %FALSE when that cannot be
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_body_set_cover (LrgSoftBody    *self,
                                  const LrgStuff *stuff,
                                  gdouble         thickness,
                                  gdouble         seam);

/**
 * lrg_soft_body_get_tightness:
 * @self: an #LrgSoftBody
 * @out_bears: (out) (optional): N/m that its weakest place bears; 0 without a cover
 *
 * Returns: N/m by which its cover is pulled where that is most
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_body_get_tightness (LrgSoftBody *self,
                                     gdouble     *out_bears);

/**
 * lrg_soft_body_shake:
 * @self: an #LrgSoftBody
 * @how_well: 0: not at all, 1: as well as it can be
 *
 * Shakes it up: loose filling lies evenly again and lofts, dents are gone.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_shake (LrgSoftBody *self,
                          gdouble      how_well);

/**
 * lrg_soft_body_rip:
 * @self: an #LrgSoftBody with a cover, or with gas in it
 * @place: (array fixed-size=3): where, about, in the world
 * @length: m
 * @seam: whether along the seam
 *
 * Makes a slit.  Loose filling comes out of it as it is pressed, gas at once, and under a pull
 * that is too much for it the slit gets longer.  A cover also rips by itself where it is pulled
 * by more than it bears.
 *
 * Returns: %FALSE when there is nothing to rip
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_body_rip (LrgSoftBody  *self,
                            const gfloat *place,
                            gdouble       length,
                            gboolean      seam);

/**
 * lrg_soft_body_get_hole:
 * @self: an #LrgSoftBody
 * @out_ripped: (out) (optional): how often it ripped so far
 *
 * Returns: m of slits in its cover
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_body_get_hole (LrgSoftBody *self,
                                guint       *out_ripped);

/**
 * lrg_soft_body_sew:
 * @self: an #LrgSoftBody
 *
 * Closes all slits and leaks.  What came out stays out.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_sew (LrgSoftBody *self);

/**
 * lrg_soft_body_take_spilled:
 * @self: an #LrgSoftBody
 * @out_index: (out) (optional): of which filling
 * @out_place: (out caller-allocates) (array fixed-size=3) (optional): where the slit is
 * @out_way: (out caller-allocates) (array fixed-size=3) (optional): which way that looks
 *
 * Returns: kg, dry, that came out since this was asked last
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_body_take_spilled (LrgSoftBody *self,
                                    guint       *out_index,
                                    gfloat      *out_place,
                                    gfloat      *out_way);

/**
 * lrg_soft_body_probe:
 * @self: an #LrgSoftBody
 * @place: (array fixed-size=3): in the world
 * @out_strain: (out) (optional): by what share it is pressed together there
 *
 * Returns: Pa in the cube of its cage that is nearest to there
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_body_probe (LrgSoftBody  *self,
                             const gfloat *place,
                             gdouble      *out_strain);

/**
 * lrg_soft_body_get_warmth:
 * @self: an #LrgSoftBody
 *
 * Returns: K m2/W that it holds back from top to bottom, on the whole, as thick as it is now
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_body_get_warmth (LrgSoftBody *self);

/**
 * lrg_soft_body_get_n_springs:
 * @self: an #LrgSoftBody
 *
 * Returns: how many springs stand in it
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
guint lrg_soft_body_get_n_springs (LrgSoftBody *self);

/**
 * lrg_soft_body_get_spring:
 * @self: an #LrgSoftBody
 * @index: along x first
 *
 * Returns: (transfer none) (nullable): that spring, with its own wear
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftSpring * lrg_soft_body_get_spring (LrgSoftBody *self,
                                          guint        index);

/**
 * lrg_soft_body_get_load:
 * @self: an #LrgSoftBody
 * @out_rubbed: (out) (optional): W that rubbing takes
 *
 * Returns: N by which all that touches it presses it, the floor included, in the last step
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_body_get_load (LrgSoftBody *self,
                                gdouble     *out_rubbed);

/**
 * lrg_soft_body_set_leak:
 * @self: an #LrgSoftBody with gas in it
 * @area: m2 of the hole; 0: patched
 *
 * Gas gets out as through a sharp edge, 0.61 of the hole, no faster than sound.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_set_leak (LrgSoftBody *self,
                             gdouble      area);

/**
 * lrg_soft_body_get_leak:
 * @self: an #LrgSoftBody
 *
 * Returns: m2 that gas gets out by, slits in its cover included
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_body_get_leak (LrgSoftBody *self);

/**
 * lrg_soft_body_get_gas:
 * @self: an #LrgSoftBody
 *
 * Returns: kg of air in it, at 20 C
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_body_get_gas (LrgSoftBody *self);

/**
 * lrg_soft_body_pump:
 * @self: an #LrgSoftBody with gas in it
 * @mass: kg of air; below 0: let out
 *
 * Returns: %FALSE when that cannot be
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_body_pump (LrgSoftBody *self,
                             gdouble      mass);

/**
 * lrg_soft_body_set_skin:
 * @self: an #LrgSoftBody with gas in it
 * @keeps: Pa that its skin is worth by itself, 5500 for a basketball
 * @eats: Pa that a bounce takes besides, 32200 for that; 0: it loses by its `damping`, as at
 *   first
 *
 * How high a ball bounces goes by its pressure p then: it comes back with
 * sqrt ((p + @keeps) / (p + @eats)) of its speed (Allen and Allen 2022, who measured it).
 *
 * Returns: %FALSE when that cannot be
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_body_set_skin (LrgSoftBody *self,
                                 gdouble      keeps,
                                 gdouble      eats);

/**
 * lrg_soft_body_set_film:
 * @self: an #LrgSoftBody with gas in it
 * @gives: share that its gas stretches it by, 0.05 to 0.2; 0: its skin is as firm as its
 *   material says and holds its shape without gas, as at first
 *
 * For air beds, beach balls and balloons: film that lies in folds as soon as no gas holds it
 * up.  How firm it is goes by the pressure then, and no longer by its `stiffness`.  Pulled by
 * more than its `tensile-strength` bears it bursts.
 *
 * Returns: %FALSE when that cannot be
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_body_set_film (LrgSoftBody *self,
                                 gdouble      gives);

/**
 * lrg_soft_body_inflate:
 * @self: an #LrgSoftBody with gas in it
 * @pressure: Pa above the air outside
 *
 * Pumps or lets out as much as it takes to have that pressure in it as large as it is now.
 * What stretches gives way then: a pump goes on for some steps, until lrg_soft_body_get_pressure()
 * stays there.
 *
 * Returns: %FALSE when that cannot be
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_body_inflate (LrgSoftBody *self,
                                gdouble      pressure);

/**
 * lrg_soft_body_set_lift:
 * @self: an #LrgSoftBody
 * @density: kg/m3 of the gas in it under 1 bar: 1.2 for air, 0.17 for helium
 * @drag: its drag coefficient, 0.47 for a ball
 *
 * Weighs it with its gas against the air it pushes away, and lets wind and air act on it: for
 * balloons and beach balls.  0 and 0, as at first: neither.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_set_lift (LrgSoftBody *self,
                             gdouble      density,
                             gdouble      drag);

/**
 * lrg_soft_body_set_tearing:
 * @self: an #LrgSoftBody
 * @factor: on what it bears before something goes into it; 0: nothing does, as at first
 *
 * Lets balls into a solid body of one material that says its `toughness` and
 * `tensile-strength`: jelly, gelatine, foam or rubber.  A light one lies in a dent; one that is
 * heavier or faster breaks the skin, goes in and stops, or comes out on the other side.  The
 * channel closes to a part of its width behind it.  Its `tear-rate` says how much harder it is
 * to tear fast.
 *
 * Only balls go in; what has corners, and a body with gas or a filling, is as before.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void          lrg_soft_body_set_tearing    (LrgSoftBody *self,
                                            gdouble      factor);

/**
 * lrg_soft_body_get_tearing:
 * @self: an #LrgSoftBody
 *
 * Returns: the factor of lrg_soft_body_set_tearing()
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble       lrg_soft_body_get_tearing    (LrgSoftBody *self);

/**
 * lrg_soft_body_get_bearing:
 * @self: an #LrgSoftBody
 * @radius: m, of a ball
 * @speed: m/s
 * @inside: whether it is in already, or stands on the skin
 *
 * What the material bears on the cross-section of a ball before that goes on.
 *
 * Returns: Pa; INFINITY when nothing goes in
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble       lrg_soft_body_get_bearing    (LrgSoftBody *self,
                                            gdouble      radius,
                                            gdouble      speed,
                                            gboolean     inside);

/**
 * lrg_soft_body_get_n_channels:
 * @self: an #LrgSoftBody
 *
 * Returns: how many things went into it
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
guint         lrg_soft_body_get_n_channels (LrgSoftBody *self);

/**
 * lrg_soft_body_get_channel:
 * @self: an #LrgSoftBody
 * @index: which
 * @out_length: (out) (optional): m that the front of what made it went within the body, in
 *   its shape at rest
 * @out_radius: (out) (optional): m, how wide it is now where it begins
 * @out_through: (out) (optional): whether it comes out again
 *
 * Returns: %FALSE when there is no such channel
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean      lrg_soft_body_get_channel    (LrgSoftBody *self,
                                            guint        index,
                                            gdouble     *out_length,
                                            gdouble     *out_radius,
                                            gboolean    *out_through);

/**
 * lrg_soft_body_close_channels:
 * @self: an #LrgSoftBody
 *
 * Makes it whole again.  What is in it is pushed out as if it had just been put there.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void          lrg_soft_body_close_channels (LrgSoftBody *self);

G_END_DECLS
