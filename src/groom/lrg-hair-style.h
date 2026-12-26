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

G_BEGIN_DECLS

/**
 * LrgHairFall:
 * @LRG_HAIR_FALL_DOWN: it falls to both sides of a parting, by its weight
 * @LRG_HAIR_FALL_BACK: combed back from the forehead, as short hair and wet looks are
 * @LRG_HAIR_FALL_TAIL: drawn together to a tail
 * @LRG_HAIR_FALL_BRAID: to a braid of three
 * @LRG_HAIR_FALL_BUN: wound up to a bun
 *
 * Where hair goes from where it grows.
 *
 * Since: 0.40
 */
typedef enum
{
	LRG_HAIR_FALL_DOWN,
	LRG_HAIR_FALL_BACK,
	LRG_HAIR_FALL_TAIL,
	LRG_HAIR_FALL_BRAID,
	LRG_HAIR_FALL_BUN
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
 * Since: 0.40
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
 * Since: 0.40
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
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_hair_style_list_presets (void);

/**
 * lrg_hair_style_new_from_file:
 * @path: (type filename): a file of styles
 * @name: (nullable): which one; %NULL for the first
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): the style
 *
 * Since: 0.40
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
 * Since: 0.40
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
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_hair_style_save_to_data (LrgHairStyle  *self,
                                     GError       **error);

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
 * Since: 0.40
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
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgGroomCoat * lrg_hair_style_grow (LrgHairStyle       *self,
                                    const LrgMeshData  *head,
                                    GError            **error);

G_END_DECLS
