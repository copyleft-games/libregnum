/* lrg-person-hair-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The hair of a person as strands that swing, near by and where the part "strands" is on;
 * its cards stay for further away.  Not installed.
 */

#pragma once

#include "lrg-person.h"
#include "../groom/lrg-groom-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/components/lrg-skinned-model-component.h"

G_BEGIN_DECLS

typedef struct _PersonHair PersonHair;

/* Makes it, moves it with the head, or takes it away.  @head: what the skin of the head is
 * moved with, in the space of @entity.  @wind: m/s in the world. */
G_GNUC_INTERNAL
void     _lrg_person_hair_follow (PersonHair  **hair,
                                  LrgEntity3D  *entity,
                                  LrgPerson    *person,
                                  const gfloat *pose,
                                  guint         n_joints,
                                  const gfloat *head,
                                  const gfloat *wind);
/* What is worn over it has gone, or is back.  @flat: s until hair that lay under it is up again,
 * to a third. */
G_GNUC_INTERNAL
void     _lrg_person_hair_set_bare (PersonHair **hair,
                                    gboolean     bare,
                                    gfloat       flat);
/* @delta s have gone by */
G_GNUC_INTERNAL
void     _lrg_person_hair_rise    (PersonHair   *hair,
                                   gfloat        delta);
/* how much of being pressed is left in it, 1 .. 0 */
G_GNUC_INTERNAL
gfloat   _lrg_person_hair_get_flat (PersonHair  *hair);
/* Before a picture: strands in the finest level, else cards.  Whether the cards of part
 * @part are left out now. */
G_GNUC_INTERNAL
void     _lrg_person_hair_show   (PersonHair   *hair,
                                  gboolean      near_by);
G_GNUC_INTERNAL
gboolean _lrg_person_hair_covers (PersonHair   *hair,
                                  guint         part);
/* Where hair that swings was combed to, 3 numbers a point on the body as it was made; to be
 * freed, NULL when there is none. */
G_GNUC_INTERNAL
gfloat * _lrg_person_hair_get_points (PersonHair   *hair,
                                      guint        *out_n);
/* a material that draws nothing, for those */
G_GNUC_INTERNAL
LrgMaterial * _lrg_person_hair_get_nothing (void);
G_GNUC_INTERNAL
void     _lrg_person_hair_free   (PersonHair   *hair);

/* The coat of a part that is a groom and the skin it grew on, or NULL. */
G_GNUC_INTERNAL
LrgGroomCoat * _lrg_person_get_part_coat (LrgPerson          *self,
                                          guint               part,
                                          guint              *out_layer,
                                          const LrgMeshData **out_skin);

G_END_DECLS
