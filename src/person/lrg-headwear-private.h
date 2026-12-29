/* lrg-headwear-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-headwear.h"

G_BEGIN_DECLS

struct _LrgHeadwear
{
	GObject   parent_instance;
	gchar    *name;
	gchar    *title;
	gchar    *mesh;          /* resolved */
	gchar    *strap_mesh;
	gchar    *material;
	gchar    *texture;
	guint     texture_size;
	gfloat    roughness;
	gfloat    metallic;
	gchar    *made_of;
	gfloat    mass;
	gfloat    middle[3];     /* of the skull it was made for */
	gfloat    length;
	gfloat    width;
	gboolean  presses;
	gboolean  tucks;
	gfloat    grip;
	gfloat    sits;
	gfloat    strap;
	gfloat    sail;
	gchar    *folder;
	gdouble   weighs;        /* kg, < 0: not known yet */
};

/* its mesh and that of its strap, which presses no hair */
G_GNUC_INTERNAL
gboolean _lrg_headwear_add_strap (LrgHeadwear  *self,
                                  LrgMeshData  *mesh,
                                  GError      **error);

/* the same for an LrgPerson: where, how large and turned how (degrees) */
G_GNUC_INTERNAL
gboolean _lrg_headwear_fit (LrgHeadwear        *self,
                            const LrgMeshData  *head,
                            gfloat              spare,
                            const gfloat       *tilt,
                            const gfloat       *place,
                            gfloat             *at,
                            gfloat             *scale,
                            GError            **error);

G_END_DECLS
