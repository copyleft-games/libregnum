/* lrg-hair-style-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-groom-private.h"
#include "lrg-hair-style.h"

G_BEGIN_DECLS

/* The style that a path names where a groom file is wanted: "style:NAME" is a preset,
 * "FILE#NAME" one of a file of styles; NULL with @out_is_style %FALSE for any other path. */
G_GNUC_INTERNAL
LrgHairStyle * _lrg_hair_style_new_for_path (const gchar  *path,
                                             gboolean     *out_is_style,
                                             GError      **error);

struct _LrgHairRegion
{
	GObject parent_instance;
	gint    place;
	gfloat  soft;
	gfloat  length;
	gfloat  volume;
	gfloat  lift;
	gfloat  turn;
	gfloat  color[3];
	gfloat  color_amount;
};

struct _LrgHairTie
{
	GObject parent_instance;
	gint    takes;
	gint    kind;
	gfloat  height;
	gfloat  side;
	gfloat  length;
	gfloat  width;
	gfloat  band_width;
	gfloat  band_color[3];
};

G_GNUC_INTERNAL
gfloat _lrg_hair_place_weight (LrgHairPlace place,
                               gfloat       round,
                               gfloat       high,
                               gfloat       side,
                               gfloat       soft);

G_GNUC_INTERNAL
const GroomField * _lrg_hair_region_fields (guint *n);
G_GNUC_INTERNAL
const GroomField * _lrg_hair_tie_fields    (guint *n);

/* a file of data/hair, wherever the engine is installed; nullable */
G_GNUC_INTERNAL
gchar * _lrg_hair_style_find_data (const gchar *name);

/* The middle of the skull of @head, and how long and wide it is; FALSE for what is no head. */
G_GNUC_INTERNAL
gboolean _lrg_hair_style_find_skull (const LrgMeshData *head,
                                     gfloat            *middle,
                                     gfloat            *length,
                                     gfloat            *width,
                                     GError           **error);

/* what a style can say, in order; name and title first */
G_GNUC_INTERNAL
const GroomField * _lrg_hair_style_fields  (guint *n);

/* Whether the style says this property itself, and does not have it from what it is built on. */
G_GNUC_INTERNAL
gboolean _lrg_hair_style_says (LrgHairStyle *self,
                               const gchar  *property);

G_END_DECLS
