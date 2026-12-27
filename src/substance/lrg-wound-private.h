/* lrg-wound-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the files of wounds share.
 */

#pragma once

#include "lrg-anatomy.h"
#include "lrg-bleeding.h"
#include "lrg-blood.h"

G_BEGIN_DECLS

#define LRG_WOUND_TRACK_VARIANT "(sssad)"

G_GNUC_INTERNAL
GVariant *_lrg_wound_track_to_variant   (const LrgWoundTrack *track);
G_GNUC_INTERNAL
gboolean  _lrg_wound_track_from_variant (LrgWoundTrack       *track,
                                         GVariant            *variant);

/* The bone of the rig a place of the body as it was made moves with, -1 without a rig. */
G_GNUC_INTERNAL
gint      _lrg_anatomy_find_bone        (LrgAnatomy          *self,
                                         const gfloat        *rest);

/* The region a place at the skin belongs to; NULL for nobody's. */
G_GNUC_INTERNAL
const gchar *_lrg_anatomy_find_region   (LrgAnatomy          *self,
                                         const gfloat        *rest);

/* A ball round all of the body, as @palette has it; one matrix with @n_bones 0 is for all. */
G_GNUC_INTERNAL
void      _lrg_anatomy_get_ball         (LrgAnatomy          *self,
                                         const gfloat        *palette,
                                         guint                n_bones,
                                         gfloat              *middle,
                                         gfloat              *radius);

/* lrg_anatomy_shoot() of a bullet that meets something else after @within metres. */
G_GNUC_INTERNAL
GArray   *_lrg_anatomy_shoot_within     (LrgAnatomy          *self,
                                         LrgOutfit           *outfit,
                                         LrgWoundSettings    *settings,
                                         const gfloat        *palette,
                                         guint                n_bones,
                                         const gfloat        *from,
                                         const gfloat        *direction,
                                         gdouble              within,
                                         const LrgLoad       *load);

/* How much blood somebody of @mass kg has; what is lost stays lost, by its share. */
G_GNUC_INTERNAL
void      _lrg_bleeding_set_mass        (LrgBleeding         *self,
                                         gdouble              mass);

/* Which way is out of the body next to a place of it. */
G_GNUC_INTERNAL
void      _lrg_anatomy_get_outward      (LrgAnatomy          *self,
                                         const gfloat        *rest,
                                         gfloat              *normal);

/* How fast blood soaks into something, by water: the root of tension by viscosity
 * (Washburn 1921), 56.8 by 72.8 mN/m and 5.8 by 1.0 mPa s. */
#define LRG_BLOOD_BY_WATER (0.367)

/* The colour of blood, looked up once for many spots. */
typedef struct
{
	gboolean painted;
	gfloat   paint[3];
	gboolean dusty;
} LrgBloodLook;

G_GNUC_INTERNAL
void      _lrg_blood_look_init          (LrgBloodLook        *look,
                                         LrgWoundSettings    *settings);
G_GNUC_INTERNAL
void      _lrg_blood_look_color         (const LrgBloodLook  *look,
                                         gfloat               mass,
                                         gfloat               wet,
                                         gfloat               fade,
                                         const gfloat        *under,
                                         gfloat              *color);

/* What a picture of a tile of a floor needs, taken from it at once: made on the thread of
 * the floor, painted with on any. */
typedef struct _BloodPicture BloodPicture;

G_GNUC_INTERNAL
BloodPicture *_lrg_blood_picture_new    (LrgBloodFloor       *floor,
                                         guint                tile);
G_GNUC_INTERNAL
void      _lrg_blood_picture_free       (BloodPicture        *self);
/* As lrg_blood_floor_draw_tile() has it. */
G_GNUC_INTERNAL
void      _lrg_blood_picture_paint      (const BloodPicture  *self,
                                         guint                side,
                                         guint                first,
                                         guint                n_rows,
                                         guint8              *color,
                                         guint8              *normal,
                                         guint8              *orm);
/* A name of a tile that it keeps while others come and go, and that no other one of the
 * floor ever has; 0 when there is none of that number. */
G_GNUC_INTERNAL
guint64   _lrg_blood_floor_get_tile_name (LrgBloodFloor      *self,
                                          guint               tile);
/* Gives back stains and tiles on which there is nothing to be seen; it does so by itself
 * every few seconds. */
G_GNUC_INTERNAL
void      _lrg_blood_floor_tidy         (LrgBloodFloor       *self);
/* Gives back the tile that no blood came to for longest, with what is on it.  FALSE when
 * there is none. */
G_GNUC_INTERNAL
gboolean  _lrg_blood_floor_let_go_oldest (LrgBloodFloor      *self);

/* --- for flesh --- */

/* A region by its name: a cone from @out_from to @out_to with a radius at each end, all on the
 * body as it was made; @out_flat: depth by width.  FALSE when there is none. */
G_GNUC_INTERNAL
gboolean  _lrg_anatomy_get_region       (LrgAnatomy          *self,
                                         const gchar         *name,
                                         gfloat              *out_from,
                                         gfloat              *out_to,
                                         gfloat              *out_radii,
                                         gfloat              *out_flat,
                                         gfloat              *out_skin,
                                         gfloat              *out_fat,
                                         gint                *out_bone);
/* m from a place at the skin along @way until there is bone, at most @most. */
G_GNUC_INTERNAL
gfloat    _lrg_anatomy_get_way_to_bone  (LrgAnatomy          *self,
                                         const gfloat        *rest,
                                         const gfloat        *way,
                                         gfloat               most);

/* A garment that was taken off covers nothing until it is put on again. */
G_GNUC_INTERNAL
void      _lrg_outfit_set_worn (LrgOutfit *self,
                                guint      garment,
                                gboolean   worn);

G_END_DECLS
