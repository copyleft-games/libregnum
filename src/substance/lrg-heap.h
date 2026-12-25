/* lrg-heap.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHeap: sand, gravel, soil, grain, ash or snow that lies on a floor: it slides down
 * where it is too steep, gives way under a foot, and keeps the print.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-stuff.h"

G_BEGIN_DECLS

#define LRG_TYPE_HEAP (lrg_heap_get_type ())

/**
 * LrgHeap:
 *
 * Loose stuff on a rectangle of floor, as columns that stand beside each other.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHeap, lrg_heap, LRG, HEAP, GObject)

/**
 * LRG_HEAP_MOST:
 *
 * The most columns along one side.
 *
 * Since: 0.37
 */
#define LRG_HEAP_MOST (512)

/**
 * lrg_heap_new:
 * @stuff: what it is: `density`, `rest-angle`, `cohesion`, `porosity` and
 *   `compressive-strength`, by its wetness
 * @columns: how many columns along x, 2 to %LRG_HEAP_MOST
 * @rows: how many along z
 * @cell: m from one to the next
 *
 * Returns: (transfer full): a bare floor
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgHeap * lrg_heap_new (const LrgStuff *stuff,
                        guint           columns,
                        guint           rows,
                        gdouble         cell);

/**
 * lrg_heap_set_walls:
 * @self: an #LrgHeap
 * @walls: whether there are walls all round; without them, as at first, what slides
 *   over the edge is gone from here
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_heap_set_walls (LrgHeap  *self,
                         gboolean  walls);

/**
 * lrg_heap_set_state:
 * @self: an #LrgHeap
 * @temperature: kelvin
 * @wetness: kg of water by kg of dry stuff
 *
 * Dry sand runs, damp sand stands, wet sand runs again.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_heap_set_state (LrgHeap *self,
                         gdouble  temperature,
                         gdouble  wetness);

/**
 * lrg_heap_set_scales:
 * @self: an #LrgHeap
 * @angle: how steep it stands, by what its material says
 * @bearing: how hard it is to press in, by nature
 *
 * 1 and 1 at first.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_heap_set_scales (LrgHeap *self,
                          gdouble  angle,
                          gdouble  bearing);

/**
 * lrg_heap_set_gravity:
 * @self: an #LrgHeap
 * @gravity: m/s2 downwards; 9.81 at first
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_heap_set_gravity (LrgHeap *self,
                           gdouble  gravity);

/**
 * lrg_heap_get_size:
 * @self: an #LrgHeap
 * @out_columns: (out) (optional): along x
 * @out_rows: (out) (optional): along z
 * @out_cell: (out) (optional): m
 *
 * The middle of it is at 0, 0: x goes from -(columns - 1) cell / 2 on.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_heap_get_size (LrgHeap *self,
                        guint   *out_columns,
                        guint   *out_rows,
                        gdouble *out_cell);

/**
 * lrg_heap_fill:
 * @self: an #LrgHeap
 * @height: m
 *
 * Puts an even layer on what is there.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_heap_fill (LrgHeap *self,
                    gdouble  height);

/**
 * lrg_heap_pour:
 * @self: an #LrgHeap
 * @x: m
 * @z: m
 * @radius: m of the place it falls on
 * @mass: kg; below 0: shovelled away, as far as there is any
 *
 * Returns: kg that came, or went (below 0)
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heap_pour (LrgHeap *self,
                       gdouble  x,
                       gdouble  z,
                       gdouble  radius,
                       gdouble  mass);

/**
 * lrg_heap_press:
 * @self: an #LrgHeap
 * @x: m, middle of what presses
 * @z: m
 * @half_x: half its length, m
 * @half_z: half its width, m
 * @turn: radians it is turned by about y
 * @force: N downwards
 *
 * Something flat stands on it: a foot, a plank, a wheel.  It sinks until the stuff
 * bears it: light stuff is squeezed together (snow), what cannot be is pushed out
 * sideways and stands up round the print (sand).  What has borne as much before does not
 * give again.
 *
 * Returns: m it sank by
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heap_press (LrgHeap *self,
                        gdouble  x,
                        gdouble  z,
                        gdouble  half_x,
                        gdouble  half_z,
                        gdouble  turn,
                        gdouble  force);

/**
 * lrg_heap_strike:
 * @self: an #LrgHeap
 * @x: m, middle of what falls on it
 * @z: m
 * @half_x: half its length, m
 * @half_z: half its width, m
 * @turn: radians it is turned by about y
 * @energy: J it comes with
 *
 * Something falls on it, and digs in until that has taken its energy.
 *
 * Returns: m it went in
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heap_strike (LrgHeap *self,
                         gdouble  x,
                         gdouble  z,
                         gdouble  half_x,
                         gdouble  half_z,
                         gdouble  turn,
                         gdouble  energy);

/**
 * lrg_heap_cover:
 * @self: an #LrgHeap
 * @x: m, middle of what stands on it
 * @z: m
 * @half_x: half its length, m
 * @half_z: half its width, m
 * @turn: radians it is turned by about y
 * @height: m above the floor its underside is at
 *
 * Something stands there: nothing slides in under it, until lrg_heap_uncover().
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_heap_cover (LrgHeap *self,
                     gdouble  x,
                     gdouble  z,
                     gdouble  half_x,
                     gdouble  half_z,
                     gdouble  turn,
                     gdouble  height);

/**
 * lrg_heap_uncover:
 * @self: an #LrgHeap
 *
 * Nothing stands on it any more.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_heap_uncover (LrgHeap *self);

/**
 * lrg_heap_step:
 * @self: an #LrgHeap
 * @seconds: how long
 *
 * Lets slide what is too steep.  At rest it costs next to nothing.
 *
 * Returns: whether anything moved
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_heap_step (LrgHeap *self,
                        gdouble  seconds);

/**
 * lrg_heap_get_height:
 * @self: an #LrgHeap
 * @x: m
 * @z: m
 *
 * Returns: m of it there, 0 beside it
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heap_get_height (LrgHeap *self,
                             gdouble  x,
                             gdouble  z);

/**
 * lrg_heap_get_column:
 * @self: an #LrgHeap
 * @column: along x
 * @row: along z
 * @out_mass: (out) (optional): kg/m2
 *
 * Returns: m it is high
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heap_get_column (LrgHeap *self,
                             guint    column,
                             guint    row,
                             gdouble *out_mass);

/**
 * lrg_heap_get_mass:
 * @self: an #LrgHeap
 * @out_lost: (out) (optional): kg that have gone over the edge
 *
 * Returns: kg of it, dry
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heap_get_mass (LrgHeap *self,
                           gdouble *out_lost);

/**
 * lrg_heap_get_angle:
 * @self: an #LrgHeap
 *
 * Returns: radians: how steep it stands as it is now, without what cohesion does for
 *   small steps
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heap_get_angle (LrgHeap *self);

/**
 * lrg_heap_get_steepest:
 * @self: an #LrgHeap
 *
 * Returns: m the highest step stands that its cohesion holds upright
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heap_get_steepest (LrgHeap *self);

/**
 * lrg_heap_get_bearing:
 * @self: an #LrgHeap
 * @half_x: half the length of what presses, m
 * @half_z: half its width, m
 * @depth: m it is in
 *
 * What it bears by Terzaghi's sum, with the factors of Prandtl, Reissner and Meyerhof.
 *
 * Returns: Pa
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heap_get_bearing (LrgHeap *self,
                              gdouble  half_x,
                              gdouble  half_z,
                              gdouble  depth);

/**
 * lrg_heap_get_revision:
 * @self: an #LrgHeap
 *
 * Returns: another number whenever its shape is another
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_heap_get_revision (LrgHeap *self);

/**
 * lrg_heap_save_state:
 * @self: an #LrgHeap
 * @buffer: a buffer
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_heap_save_state (LrgHeap        *self,
                          LrgStateBuffer *buffer);

/**
 * lrg_heap_load_state:
 * @self: an #LrgHeap of the same size
 * @buffer: a buffer
 * @error: return location for an error
 *
 * Returns: %FALSE when it does not fit; nothing is changed then
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_heap_load_state (LrgHeap         *self,
                              LrgStateBuffer  *buffer,
                              GError         **error);

G_END_DECLS
