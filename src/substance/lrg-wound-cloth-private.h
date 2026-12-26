/* lrg-wound-cloth-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A piece of clothing, or bare skin, that blood soaks into: an LrgCondition carries it
 * along the threads and down, this knows what is peculiar to blood: part of it stays
 * where it is, it sets, dries to a stain, and turns brown.  And its picture.
 */

#pragma once

#include "../person/lrg-person.h"
#include "lrg-anatomy.h"
#include "lrg-condition.h"
#include "lrg-layers.h"
#include "lrg-wound-settings.h"

G_BEGIN_DECLS

typedef struct _WoundCloth WoundCloth;

typedef struct
{
	gdouble wet;        /* kg of water in it */
	gdouble solid;      /* kg of the rest */
	gdouble dried;      /* kg of water that went into the air, since it was made */
} WoundClothTotals;

/* @part: of @person, for its shape.  @layers: what it is made of, NULL for skin.
 * NULL when that part has no shape. */
G_GNUC_INTERNAL
WoundCloth *_lrg_wound_cloth_new        (LrgPerson        *person,
                                         guint             part,
                                         LrgLayers        *layers,
                                         LrgWoundSettings *settings);
/* For a shape without a person: tests. */
G_GNUC_INTERNAL
WoundCloth *_lrg_wound_cloth_new_on     (LrgConditionSurface *surface,
                                         LrgLayers           *layers,
                                         LrgWoundSettings    *settings);
G_GNUC_INTERNAL
void        _lrg_wound_cloth_free       (WoundCloth       *self);
G_GNUC_INTERNAL
void        _lrg_wound_cloth_set_settings (WoundCloth       *self,
                                           LrgWoundSettings *settings);
/* Whether what soaked in is painted, as it is from the start; holes are in any case. */
G_GNUC_INTERNAL
void        _lrg_wound_cloth_set_bloody (WoundCloth       *self,
                                         gboolean          bloody);

/* Cloth of a model has an inside too, which nobody sees: blood is put on the outside. */
G_GNUC_INTERNAL
void        _lrg_wound_cloth_find_inside (WoundCloth       *self,
                                          LrgAnatomy       *anatomy);
/* Whether blood goes into it at all; wax and leather shed it. */
G_GNUC_INTERNAL
gboolean    _lrg_wound_cloth_drinks     (WoundCloth       *self);
/* kg/m2 it holds. */
G_GNUC_INTERNAL
gdouble     _lrg_wound_cloth_get_hold   (WoundCloth       *self);
/* kg of blood at a place of the shape as it was made; it goes in with the next step.
 * Returns what it took. */
G_GNUC_INTERNAL
gdouble     _lrg_wound_cloth_add        (WoundCloth       *self,
                                         const gfloat     *rest,
                                         gdouble           radius,
                                         gdouble           mass);
/* kg/m2 of fresh blood that are there. */
G_GNUC_INTERNAL
gdouble     _lrg_wound_cloth_get_at     (WoundCloth       *self,
                                         const gfloat     *rest);
/* Whether any of it is within @within of a place of the body as it was made. */
G_GNUC_INTERNAL
gboolean    _lrg_wound_cloth_is_near    (WoundCloth       *self,
                                         const gfloat     *rest,
                                         gfloat            within);
/* How it is held: 16 numbers a bone, from the shape as it was made to the world. */
G_GNUC_INTERNAL
void        _lrg_wound_cloth_set_pose   (WoundCloth       *self,
                                         const gfloat     *pose,
                                         guint             n);
/* m/s2; without weight blood stays where it is. */
G_GNUC_INTERNAL
void        _lrg_wound_cloth_set_gravity (WoundCloth      *self,
                                          const gfloat    *gravity);
/* kg/m2 of water that come into it, all over: it takes the room of blood, and dries. */
G_GNUC_INTERNAL
void        _lrg_wound_cloth_wet        (WoundCloth       *self,
                                         gdouble           water);
G_GNUC_INTERNAL
gdouble     _lrg_wound_cloth_get_damp   (WoundCloth       *self);
/* @water kg/m2 of rain on it: what it has no room for takes blood along.  Returns kg of
 * that. */
G_GNUC_INTERNAL
gdouble     _lrg_wound_cloth_rain       (WoundCloth       *self,
                                         gdouble           water);
/* For those that are worked out on another thread: blood and holes that came wait until
 * somebody hands them over, while nobody works on the cloth. */
G_GNUC_INTERNAL
void        _lrg_wound_cloth_set_apart  (WoundCloth       *self);
G_GNUC_INTERNAL
void        _lrg_wound_cloth_hand_over  (WoundCloth       *self);
/* The other way: gives what _lrg_wound_cloth_prepare() painted to who draws, while nobody
 * works on the cloth.  Drawing itself may go on at any time. */
G_GNUC_INTERNAL
void        _lrg_wound_cloth_hand_out   (WoundCloth       *self);
/* Makes the shape of a part before anybody is hit, on any thread; @anatomy for one that is
 * worn, NULL for skin; @picture: also where the pixels of its picture are. */
G_GNUC_INTERNAL
void        _lrg_wound_cloth_prewarm    (LrgPerson        *person,
                                         guint             part,
                                         LrgAnatomy       *anatomy,
                                         gboolean          picture);
/* Lets the time pass.  @drying: kg/(m2 s) of a wide wet face.  What drips off goes to
 * @out_dripped, and where to @out_at (on the shape as it was made). */
G_GNUC_INTERNAL
void        _lrg_wound_cloth_advance    (WoundCloth       *self,
                                         gdouble           dt,
                                         gdouble           drying,
                                         gdouble          *out_dripped,
                                         gfloat           *out_at);
/* What touches: from the wetter spots of @self into @over, which lies on it. */
G_GNUC_INTERNAL
void        _lrg_wound_cloth_pass       (WoundCloth       *self,
                                         WoundCloth       *over,
                                         gdouble           dt);
/* A hole of a bullet; @out: it came out there. */
G_GNUC_INTERNAL
void        _lrg_wound_cloth_add_hole   (WoundCloth       *self,
                                         const gfloat     *rest,
                                         gdouble           radius,
                                         gboolean          out,
                                         guint32           seed);
/* Presses the cloth in round the last hole: @depth and @radius in m. */
G_GNUC_INTERNAL
void        _lrg_wound_cloth_add_dent   (WoundCloth       *self,
                                         gdouble           depth,
                                         gdouble           radius);
/* The last hole is not round: what made it lay across it, @half to each side. */
G_GNUC_INTERNAL
void        _lrg_wound_cloth_lengthen_hole (WoundCloth   *self,
                                            const gfloat *rest,
                                            const gfloat *half,
                                            gdouble       by);
/* The furrow of a graze. */
G_GNUC_INTERNAL
void        _lrg_wound_cloth_add_graze  (WoundCloth       *self,
                                         const gfloat     *from,
                                         const gfloat     *to,
                                         gdouble           radius,
                                         guint32           seed);
G_GNUC_INTERNAL
void        _lrg_wound_cloth_get_totals (WoundCloth       *self,
                                         WoundClothTotals *totals);
/* m2 on which more than @mass kg/m2 of fresh blood are to be seen. */
G_GNUC_INTERNAL
gdouble     _lrg_wound_cloth_get_area   (WoundCloth       *self,
                                         gdouble           mass);
/* Paints what has changed, on any thread: @side of its picture, 0 for none; @most: tiles
 * that are painted now; a new picture is made whole.  Returns how many. */
G_GNUC_INTERNAL
guint       _lrg_wound_cloth_prepare    (WoundCloth       *self,
                                         guint             side,
                                         guint             most);
/* Sends that to the card, and gives the material of its part with the stains in it; NULL
 * without a window, without a picture of its own, or where nothing is. */
G_GNUC_INTERNAL
LrgMaterial *_lrg_wound_cloth_draw      (WoundCloth       *self);
G_GNUC_INTERNAL
gboolean    _lrg_wound_cloth_has_news   (WoundCloth       *self);
/* Whether the next _lrg_wound_cloth_draw() makes a whole picture and not some tiles of it. */
G_GNUC_INTERNAL
gboolean    _lrg_wound_cloth_is_new     (WoundCloth       *self);
/* Whether its picture was made for a window that is gone: the next _draw() throws all of it
 * away, so nobody may be working on the cloth then. */
G_GNUC_INTERNAL
gboolean    _lrg_wound_cloth_is_lost    (WoundCloth       *self);
/* What the last _draw() gave; also while somebody works on the cloth. */
G_GNUC_INTERNAL
LrgMaterial *_lrg_wound_cloth_get_material (WoundCloth    *self);
/* The same as bytes, for tests: 4 a pixel, @side times @side. */
G_GNUC_INTERNAL
gboolean    _lrg_wound_cloth_paint      (WoundCloth       *self,
                                         guint             side,
                                         guint8           *color);

G_GNUC_INTERNAL
GVariant   *_lrg_wound_cloth_save       (WoundCloth       *self);
G_GNUC_INTERNAL
gboolean    _lrg_wound_cloth_load       (WoundCloth       *self,
                                         GVariant         *variant);

G_END_DECLS
