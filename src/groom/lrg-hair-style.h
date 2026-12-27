/* lrg-hair-style.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHairStyle: how the hair of a head is cut and worn, in the words one has for it.  It is
 * laid on whatever head it is given and becomes a groom.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../scene/lrg-mesh-data.h"
#include "lrg-groom.h"
#include "lrg-hair-region.h"

G_BEGIN_DECLS

/**
 * LrgHairFall:
 * @LRG_HAIR_FALL_DOWN: it falls to both sides of a parting, by its weight
 * @LRG_HAIR_FALL_BACK: combed back from the forehead, as short hair and wet looks are
 * @LRG_HAIR_FALL_TAIL: drawn together to a tail
 * @LRG_HAIR_FALL_BRAID: to a braid of three
 * @LRG_HAIR_FALL_BUN: wound up to a bun
 * @LRG_HAIR_FALL_BEARD: no hair of the head but of the face: cheeks, chin and lip
 * @LRG_HAIR_FALL_BROWS: eyebrows
 *
 * Where hair goes from where it grows.
 *
 * Since: 0.41
 */
typedef enum
{
	LRG_HAIR_FALL_DOWN,
	LRG_HAIR_FALL_BACK,
	LRG_HAIR_FALL_TAIL,
	LRG_HAIR_FALL_BRAID,
	LRG_HAIR_FALL_BUN,
	LRG_HAIR_FALL_BEARD,
	LRG_HAIR_FALL_BROWS
} LrgHairFall;

LRG_AVAILABLE_IN_ALL
GType lrg_hair_fall_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HAIR_FALL (lrg_hair_fall_get_type ())

#define LRG_TYPE_HAIR_STYLE (lrg_hair_style_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHairStyle, lrg_hair_style, LRG, HAIR_STYLE, GObject)

/**
 * lrg_hair_style_new:
 *
 * Returns: (transfer full): hair down to the shoulders, parted in the middle
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHairStyle * lrg_hair_style_new (void);

/**
 * lrg_hair_style_new_preset:
 * @name: one of lrg_hair_style_list_presets()
 * @error: (nullable): return location for a #GError
 *
 * The presets are in `data/hair/styles.hair.yaml` of the engine.
 *
 * Returns: (transfer full) (nullable): a copy of it that may be changed
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHairStyle * lrg_hair_style_new_preset (const gchar  *name,
                                          GError      **error);

/**
 * lrg_hair_style_list_presets:
 *
 * Returns: (transfer full) (array zero-terminated=1): their names, as they are in the file;
 *   none when that is not there
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_hair_style_list_presets (void);

/**
 * lrg_hair_style_list_file:
 * @path: (type filename): a file of styles
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable) (array zero-terminated=1): the names of those in it
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_hair_style_list_file (const gchar  *path,
                                   GError      **error);

/**
 * lrg_hair_style_new_from_file:
 * @path: (type filename): a file of styles
 * @name: (nullable): which one; %NULL for the first
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): the style
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHairStyle * lrg_hair_style_new_from_file (const gchar  *path,
                                             const gchar  *name,
                                             GError      **error);

/**
 * lrg_hair_style_new_from_data:
 * @data: (array length=length) (element-type gchar): the text of a file of styles
 * @length: of it, -1: up to its 0
 * @name: (nullable): which one; %NULL for the first
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): the style
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHairStyle * lrg_hair_style_new_from_data (const gchar  *data,
                                             gssize        length,
                                             const gchar  *name,
                                             GError      **error);

/**
 * lrg_hair_style_save_to_data:
 * @self: an #LrgHairStyle
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): a file of styles with this one in it
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_hair_style_save_to_data (LrgHairStyle  *self,
                                     GError       **error);

/**
 * lrg_hair_style_save_to_file:
 * @self: an #LrgHairStyle with a name
 * @path: (type filename): a file of styles, made when it is not there
 * @error: (nullable): return location for a #GError
 *
 * Writes the style into a file beside those that are in it.  One of the same name is
 * replaced; the rest of the file stays as somebody wrote it.
 *
 * Returns: whether it is there now
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hair_style_save_to_file (LrgHairStyle  *self,
                                      const gchar   *path,
                                      GError       **error);

/**
 * lrg_hair_style_copy:
 * @self: an #LrgHairStyle
 *
 * Returns: (transfer full): the same style, to be changed
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHairStyle * lrg_hair_style_copy (LrgHairStyle *self);

/**
 * lrg_hair_style_set_base:
 * @self: an #LrgHairStyle
 * @from: (nullable): how the other one is found: the name of a preset or of one in the same
 *   file, or `FILE#NAME`
 * @base: (nullable): that style
 *
 * Builds the style on another one: whatever it does not say itself it has from there, and
 * only what differs is saved.  %NULL for both ends that, and it keeps what it has.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_hair_style_set_base (LrgHairStyle *self,
                              const gchar  *from,
                              LrgHairStyle *base);

/**
 * lrg_hair_style_add_region:
 * @self: an #LrgHairStyle
 * @region: what is different somewhere
 *
 * One for the same place is replaced.  Of several that lie over each other the later counts.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_hair_style_add_region (LrgHairStyle  *self,
                                LrgHairRegion *region);

/**
 * lrg_hair_style_get_regions:
 * @self: an #LrgHairStyle
 *
 * Returns: (transfer none): a list of #LrgHairRegion
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
GListModel * lrg_hair_style_get_regions (LrgHairStyle *self);

/**
 * lrg_hair_style_add_tie:
 * @self: an #LrgHairStyle
 * @tie: hair that is tied up somewhere
 *
 * What no tie takes goes as #LrgHairStyle:fall says; the first that takes a hair has it.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_hair_style_add_tie (LrgHairStyle *self,
                             LrgHairTie   *tie);

/**
 * lrg_hair_style_get_ties:
 * @self: an #LrgHairStyle
 *
 * Returns: (transfer none): a list of #LrgHairTie
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
GListModel * lrg_hair_style_get_ties (LrgHairStyle *self);

/**
 * lrg_hair_style_clear:
 * @self: an #LrgHairStyle
 * @regions: whether all its regions go
 * @ties: whether all its ties go
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_hair_style_clear (LrgHairStyle *self,
                           gboolean      regions,
                           gboolean      ties);

/**
 * lrg_hair_style_to_groom:
 * @self: an #LrgHairStyle
 * @head: a head that looks along x with y up, in metres; it may have a neck
 * @out_skin: (out) (optional) (transfer full): the head with a layer `hairline`, that the
 *   groom has to grow on
 * @error: (nullable): return location for a #GError
 *
 * Lays the style on a head: guides from the hairline to the ends, and one layer of hair that
 * follows them.  All of it can still be changed by hand.
 *
 * Returns: (transfer full) (nullable): the groom, %NULL when @head is none
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgGroom * lrg_hair_style_to_groom (LrgHairStyle       *self,
                                    const LrgMeshData  *head,
                                    LrgMeshData       **out_skin,
                                    GError            **error);

/**
 * lrg_hair_style_grow:
 * @self: an #LrgHairStyle
 * @head: as for lrg_hair_style_to_groom()
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): the hair itself
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgGroomCoat * lrg_hair_style_grow (LrgHairStyle       *self,
                                    const LrgMeshData  *head,
                                    GError            **error);

G_END_DECLS
