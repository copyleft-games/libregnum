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

struct _PersonSkin;

typedef struct _PersonHair PersonHair;

/* whether a body in physics is a part of them, or what they walk about in */
typedef gboolean (*PersonOwnFunc) (guint    body,
                                   gpointer data);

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
/* Before a picture: strands in the finest level, else cards.  Whether the cards of part
 * @part are left out now. */
G_GNUC_INTERNAL
void     _lrg_person_hair_show   (PersonHair   *hair,
                                  gboolean      near_by);
G_GNUC_INTERNAL
gboolean _lrg_person_hair_covers (PersonHair   *hair,
                                  guint         part);
/* Whether there are strands that could lie on moved skin; then with each frame, once flesh and
 * bones are where they are drawn, _lrg_person_hair_lie (): on that skin, and on the pillows
 * and bodies of the level that are near.  Without it they lie on collar and shoulders as those
 * are at rest, and on nothing else. */
G_GNUC_INTERNAL
gboolean _lrg_person_hair_wants_skin (PersonHair         *hair);
G_GNUC_INTERNAL
void     _lrg_person_hair_lie        (PersonHair         *hair,
                                      LrgEntity3D        *entity,
                                      struct _PersonSkin *skin,
                                      PersonOwnFunc       is_own,
                                      gpointer            own_data);
G_GNUC_INTERNAL
void     _lrg_person_hair_leave_skin (PersonHair         *hair);
/* a material that draws nothing, for those */
G_GNUC_INTERNAL
LrgMaterial * _lrg_person_hair_get_nothing (PersonHair *hair);
G_GNUC_INTERNAL
void     _lrg_person_hair_free   (PersonHair   *hair);

/* The coat of a part that is a groom and the skin it grew on, or NULL. */
G_GNUC_INTERNAL
LrgGroomCoat * _lrg_person_get_part_coat (LrgPerson          *self,
                                          guint               part,
                                          guint              *out_layer,
                                          const LrgMeshData **out_skin);

G_END_DECLS
