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
#include "lrg-fastened.h"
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
/* the body of an entity, or LRG_PHYSICS_NO_BODY */
G_GNUC_INTERNAL guint    _lrg_make_body_of       (LrgEntity3D   *entity);
/* the same sound, @by times as loud; takes it */
G_GNUC_INTERNAL LrgAirPulse * _lrg_make_louder   (LrgAirPulse   *sound,
                                                  gdouble        by);
G_GNUC_INTERNAL void     _lrg_make_emit          (LrgWorld3D    *world,
                                                  LrgAirPulse   *sound);     /* takes it; NULL: nothing */
G_GNUC_INTERNAL const gchar * _lrg_make_save_id  (LrgComponent  *component,
                                                  const gchar   *tag,
                                                  gchar        **kept);
G_GNUC_INTERNAL gchar *          _lrg_make_to_text   (LrgStateBuffer *buffer);
G_GNUC_INTERNAL LrgStateBuffer * _lrg_make_from_text (const gchar    *text);

/* ==== lrg-fastened.c ==== */

/* N/m of all that is left of it */
G_GNUC_INTERNAL void _lrg_fastened_get_stiffness (LrgFastened *self,
                                                  gdouble     *out_pull,
                                                  gdouble     *out_shear);

/* ==== lrg-make-parts.c ==== */

/* What LrgSubstanceParts says of a thing, kept until somebody says something else. */
typedef struct
{
	gboolean asked;
	guint    generation;
	gboolean on;
	gdouble  factor;
} MakeSwitch;

/* registers the parts and their settings; lrg-substance-parts.c calls it */
G_GNUC_INTERNAL void     _lrg_make_know_parts      (void);
/* TRUE when it may be another than before, and once at first */
G_GNUC_INTERNAL gboolean _lrg_make_switch_changed  (MakeSwitch    *self,
                                                    GObject       *thing,
                                                    const gchar   *part);

/* ==== lrg-make-condition.c ==== */

/* What an entity is made of by its LrgWeightComponent, all layers of it; NULL when that
 * does not say */
G_GNUC_INTERNAL LrgStuff * _lrg_make_stuff_of (LrgEntity3D *entity);
/* share of what a thing loses that warms it: "from-losses" where the part "heat" is on, else 0 */
G_GNUC_INTERNAL gdouble _lrg_make_ask_losses (GObject *thing);

/* Temperature, wetness, loss and rot of an entity, NaN for what is not known; FALSE
 * when nothing is */
G_GNUC_INTERNAL gboolean _lrg_make_read_condition (LrgEntity3D *entity,
                                                   gdouble     *out_temperature,
                                                   gdouble     *out_wetness,
                                                   gdouble     *out_loss,
                                                   gdouble     *out_rot);

G_END_DECLS
