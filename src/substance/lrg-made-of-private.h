/* lrg-made-of-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What modules use of LrgMadeOf beside what is public.  Private.
 */

#pragma once

#include "lrg-made-of.h"
#include "../air/lrg-impact-private.h"
#include "../voxel/lrg-voxel-world.h"

G_BEGIN_DECLS

/* Another text when anything that follows from it is another: for whoever keeps answers. */
G_GNUC_INTERNAL gchar *        _lrg_made_of_mark     (LrgMadeOf *self);
/* m of the thing along its axes; zeros when that is not known */
G_GNUC_INTERNAL const gfloat * _lrg_made_of_get_size (LrgMadeOf *self);

/* m from one side to the other, with the air in it; 0: not known */
G_GNUC_INTERNAL gdouble        _lrg_made_of_get_through (LrgMadeOf *self);
/* m of solid up to the first hollow, and whether there is one */
G_GNUC_INTERNAL gdouble        _lrg_made_of_get_wall (LrgMadeOf *self,
                                                      gboolean  *out_hollow);

/* How it sounds when it is hit or hits something. */
G_GNUC_INTERNAL void           _lrg_made_of_fill_impact (LrgMadeOf   *self,
                                                         ImpactStuff *out);

/* What a destructible of @entity is made of, when breaking is on there and somebody says
 * it; NULL else.  Whoever was given a material by hand does not ask. */
G_GNUC_INTERNAL LrgDestructionMaterial * _lrg_made_of_breaks_as (LrgEntity3D *entity);
/* N s that break a thing of @volume (m3) of it: all of the energy that takes, from the
 * push of a body as heavy as the thing itself */
G_GNUC_INTERNAL gdouble        _lrg_made_of_find_threshold (LrgDestructionMaterial *material,
                                                            gdouble                 volume);

/* A name that says all of it: what a fire remembers and saves.  NULL for a name of
 * another kind. */
G_GNUC_INTERNAL gchar *        _lrg_made_of_to_name       (LrgMadeOf   *self);
G_GNUC_INTERNAL LrgMadeOf *    _lrg_made_of_new_from_name (const gchar *name);

/* m3 of solid by m3 of the thing: a crate is mostly air. */
G_GNUC_INTERNAL gdouble        _lrg_made_of_get_solid_share (LrgMadeOf *self);

/* Which entity a material of a destructible is that of. */
G_GNUC_INTERNAL void           _lrg_made_of_note_entity (GObject     *material,
                                                         LrgEntity3D *entity);
/* The name of what it is made of while heat is on for that entity; NULL else.  Looked up
 * once a step. */
G_GNUC_INTERNAL const gchar *  _lrg_made_of_burns_as    (GObject     *material,
                                                         gdouble     *out_share);

/* The level a destruction world belongs to; NULL for one of code's own. */
G_GNUC_INTERNAL LrgWorld3D *   _lrg_made_of_get_world  (GObject     *destruction);

/* What a block of @blocks is made of, while @part is on for the entity that shows them (or
 * for the game when none does); NULL else. */
G_GNUC_INTERNAL LrgMadeOf *    _lrg_made_of_find_block (LrgVoxelWorld *blocks,
                                                        guint16        id,
                                                        const gchar   *part);
/* The material of a block of a destructible: @otherwise, or by what it is made of, and it
 * burns by that too; NULL when neither breaking nor heat has anything to say. */
G_GNUC_INTERNAL LrgDestructionMaterial * _lrg_made_of_make_block (LrgVoxelWorld          *blocks,
                                                                  guint16                 id,
                                                                  LrgDestructionMaterial *otherwise);

/* What of a level can burn without being a destructible, for a fire: boxes in the world. */
typedef struct
{
	gdouble  low[3];
	gdouble  high[3];
	gdouble  fills;              /* share of the box that is the thing */
	gchar   *name;               /* _lrg_made_of_to_name() */
	gchar   *owner;
} MadeOfThing;

G_GNUC_INTERNAL void           _lrg_made_of_note_world (GObject    *destruction,
                                                        LrgWorld3D *world);
/* an array of MadeOfThing that is kept until the next step; NULL when there are none */
G_GNUC_INTERNAL const GArray * _lrg_made_of_get_things (GObject    *destruction);

G_END_DECLS
