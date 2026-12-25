/* lrg-make-level-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What joints and straps of a level share: two bodies, one of which is found by
 * its GUID, the state of what they are made of, sound and saving.
 */

#pragma once

#include "../ecs/lrg-component.h"
#include "../replay/lrg-state-buffer.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-make-private.h"

G_BEGIN_DECLS

typedef struct
{
	LrgWorld3D       *world;
	LrgDynamicsWorld *physics;
	LrgEntity3D      *target;       /* weak */
	guint             near;         /* bodies, when _lrg_make_find_bodies() says so */
	guint             far;
} MakeBodies;

/* FALSE while one of the two has no body yet.  Without a GUID the far one is the
 * level itself. */
G_GNUC_INTERNAL gboolean _lrg_make_find_bodies   (MakeBodies    *self,
                                                  LrgComponent  *component,
                                                  const gchar   *guid);
G_GNUC_INTERNAL void     _lrg_make_forget_target (MakeBodies    *self);
/* a point of a body, now; as it is for the level itself */
G_GNUC_INTERNAL void     _lrg_make_body_point    (MakeBodies    *self,
                                                  guint          body,
                                                  const gfloat  *local,
                                                  gdouble       *out);
G_GNUC_INTERNAL void     _lrg_make_to_body       (MakeBodies    *self,
                                                  guint          body,
                                                  const gfloat  *world,
                                                  gfloat        *out);
G_GNUC_INTERNAL void     _lrg_make_emit          (LrgWorld3D    *world,
                                                  LrgAirPulse   *sound);     /* takes it; NULL: nothing */
G_GNUC_INTERNAL const gchar * _lrg_make_save_id  (LrgComponent  *component,
                                                  const gchar   *tag,
                                                  gchar        **kept);
G_GNUC_INTERNAL gchar *          _lrg_make_to_text   (LrgStateBuffer *buffer);
G_GNUC_INTERNAL LrgStateBuffer * _lrg_make_from_text (const gchar    *text);

/* ==== lrg-make-condition.c ==== */

/* Temperature, wetness and loss of an entity; FALSE when nothing is known */
G_GNUC_INTERNAL gboolean _lrg_make_read_condition (LrgEntity3D *entity,
                                                   gdouble     *out_temperature,
                                                   gdouble     *out_wetness,
                                                   gdouble     *out_loss);

G_END_DECLS
