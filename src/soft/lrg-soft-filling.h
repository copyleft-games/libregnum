/* lrg-soft-filling.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftFilling: an amount of feathers, wadding, foam or springs, and what it went through.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-version.h"
#include "../replay/lrg-state-buffer.h"
#include "../substance/lrg-stuff.h"

G_BEGIN_DECLS

/**
 * LrgSoftFillingKind:
 * @LRG_SOFT_FILLING_FIBRES: loose: feathers, wadding, wool; it can be shaken and poured out
 * @LRG_SOFT_FILLING_FOAM: one piece with pores
 * @LRG_SOFT_FILLING_SPRINGS: coil springs side by side
 *
 * Since: 0.45
 */
typedef enum
{
	LRG_SOFT_FILLING_FIBRES,
	LRG_SOFT_FILLING_FOAM,
	LRG_SOFT_FILLING_SPRINGS
} LrgSoftFillingKind;

LRG_AVAILABLE_IN_ALL
GType lrg_soft_filling_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SOFT_FILLING_KIND (lrg_soft_filling_kind_get_type ())

#define LRG_TYPE_SOFT_FILLING (lrg_soft_filling_get_type ())

/**
 * LrgSoftFilling:
 *
 * So many kilograms of something that is pressed together and comes back.  What it pushes
 * back with goes by its material: loose fibres by a power of their density, foam by a stress
 * at which its cells buckle, springs by their wire.  It flattens, tires, and gets wet.  By
 * itself it is a heap; in a cover, with lrg_soft_body_add_filling(), a pillow.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSoftFilling, lrg_soft_filling, LRG, SOFT_FILLING, GObject)

/**
 * lrg_soft_filling_new:
 * @stuff: what it is: with a `loft` it is loose fibres (then `loft-power`, `loft-lost`,
 *   `lumps`), else foam (`stiffness`, `yield-strength`, `porosity`, `density`); of both
 *   `press-loss`, `slow-share` and `slow-time`
 * @mass: kg, dry
 *
 * Returns: (transfer full) (nullable): it; %NULL for no mass
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftFilling * lrg_soft_filling_new (const LrgStuff *stuff,
                                       gdouble         mass);

/**
 * lrg_soft_filling_new_springs:
 * @stuff: what their wire is made of
 * @wire: m, its thickness
 * @width: m of a coil, from the middle of the wire to the middle opposite
 * @turns: how many work
 * @length: m of each without load
 * @n: how many
 *
 * Returns: (transfer full) (nullable): them; %NULL for springs that cannot be
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftFilling * lrg_soft_filling_new_springs (const LrgStuff *stuff,
                                               gdouble         wire,
                                               gdouble         width,
                                               gdouble         turns,
                                               gdouble         length,
                                               guint           n);

/**
 * lrg_soft_filling_get_kind:
 * @self: an #LrgSoftFilling
 *
 * Returns: what kind it is
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftFillingKind lrg_soft_filling_get_kind (LrgSoftFilling *self);

/**
 * lrg_soft_filling_get_stuff:
 * @self: an #LrgSoftFilling
 *
 * Returns: (transfer none): what it is made of
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
const LrgStuff * lrg_soft_filling_get_stuff (LrgSoftFilling *self);

/**
 * lrg_soft_filling_get_mass:
 * @self: an #LrgSoftFilling
 *
 * Returns: kg, with the water in it
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_filling_get_mass (LrgSoftFilling *self);

/**
 * lrg_soft_filling_take:
 * @self: loose fibres
 * @mass: kg, dry
 *
 * Takes some of it away; all of it if there is no more.
 *
 * Returns: (transfer full) (nullable): what was taken, as flat and wet as the rest; %NULL
 *   for foam and springs, which come out as one piece, and when nothing is left
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftFilling * lrg_soft_filling_take (LrgSoftFilling *self,
                                        gdouble         mass);

/**
 * lrg_soft_filling_add:
 * @self: loose fibres
 * @other: (transfer none): more of the same material; it is empty afterwards
 *
 * Returns: %FALSE when the two do not mix: then nothing is changed
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_filling_add (LrgSoftFilling *self,
                               LrgSoftFilling *other);

/**
 * lrg_soft_filling_get_room:
 * @self: an #LrgSoftFilling
 *
 * Returns: m3 that it takes when nothing presses it, as flat as it is
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_filling_get_room (LrgSoftFilling *self);

/**
 * lrg_soft_filling_get_pressure:
 * @self: an #LrgSoftFilling
 * @room: m3 it is pressed into, between two plates that let the air out
 * @out_firmness: (out) (optional): Pa by which that grows when it is pressed by its whole
 *   room more: the slope of the curve
 *
 * Fibres: 14.8 Pa x ((density x loft)^power - the same where it lies loose).  Foam:
 * its yield strength x (1 - exp (- stiffness x strain / yield strength)) x e / (e - strain),
 * e = 1 - 1.4 (1 - porosity), where its cells touch (Gibson and Ashby).  Springs: their
 * forces by the area that this room has over their length.
 *
 * Returns: Pa, while it is pressed; what comes back is less by `press-loss`
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_filling_get_pressure (LrgSoftFilling *self,
                                       gdouble         room,
                                       gdouble        *out_firmness);

/**
 * lrg_soft_filling_press:
 * @self: an #LrgSoftFilling
 * @room: m3 it has now
 * @dt: s since the last time
 *
 * Has it go through that: it flattens, gives in slowly, tires.
 *
 * Returns: Pa it pushes back with
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_filling_press (LrgSoftFilling *self,
                                gdouble         room,
                                gdouble         dt);

/**
 * lrg_soft_filling_shake:
 * @self: an #LrgSoftFilling
 * @how_well: 0: not at all, 1: as well as it can be
 *
 * Fluffs it up.  Of what it lost `lumps` stays, more with each time.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_filling_shake (LrgSoftFilling *self,
                             gdouble         how_well);

/**
 * lrg_soft_filling_get_flat:
 * @self: an #LrgSoftFilling
 *
 * Returns: share of its loft that is gone until it is shaken; of foam its set
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_filling_get_flat (LrgSoftFilling *self);

/**
 * lrg_soft_filling_get_worn:
 * @self: an #LrgSoftFilling
 *
 * Returns: share of its loft or height that is gone for good
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_filling_get_worn (LrgSoftFilling *self);

/**
 * lrg_soft_filling_set_pace:
 * @self: an #LrgSoftFilling
 * @flattening: how readily it flattens, by nature; 0: never
 * @wearing: how fast it wears out, by nature; 0: never
 * @slowness: how slowly a dent comes back, by nature; 0: at once
 *
 * 1, 1 and 1 at first.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_filling_set_pace (LrgSoftFilling *self,
                                gdouble         flattening,
                                gdouble         wearing,
                                gdouble         slowness);

/**
 * lrg_soft_filling_set_state:
 * @self: an #LrgSoftFilling
 * @temperature: K, %NAN: as it is
 * @wetness: kg of water by kg of it, %NAN: as it is
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_filling_set_state (LrgSoftFilling *self,
                                 gdouble         temperature,
                                 gdouble         wetness);

/**
 * lrg_soft_filling_get_warmth:
 * @self: an #LrgSoftFilling
 * @thickness: m
 *
 * Returns: K m2/W that a layer of it this thick holds back, `conductivity` as it is now;
 *   a tenth of that is one tog
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_filling_get_warmth (LrgSoftFilling *self,
                                     gdouble         thickness);

/**
 * lrg_soft_filling_copy:
 * @self: an #LrgSoftFilling
 *
 * Returns: (transfer full): as much of the same, which went through the same
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftFilling * lrg_soft_filling_copy (LrgSoftFilling *self);

/**
 * lrg_soft_filling_save_state:
 * @self: an #LrgSoftFilling
 * @buffer: where to
 *
 * How much there is and what it went through.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_filling_save_state (LrgSoftFilling *self,
                                  LrgStateBuffer *buffer);

/**
 * lrg_soft_filling_load_state:
 * @self: an #LrgSoftFilling
 * @buffer: where from
 * @error: return location for an error
 *
 * Returns: %FALSE when that is no state of a filling; nothing is changed then
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_filling_load_state (LrgSoftFilling  *self,
                                      LrgStateBuffer  *buffer,
                                      GError         **error);

G_END_DECLS
