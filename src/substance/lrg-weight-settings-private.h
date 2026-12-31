/* lrg-weight-settings-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-touch.h"
#include "lrg-weight-settings.h"

G_BEGIN_DECLS

typedef struct
{
	/* from LrgSubstanceParts alone, see _lrg_weight_settings_new_for() */
	gboolean weight;
	gboolean touching;
	gboolean moving;
	gboolean pushing;
	gboolean impacts;
	gboolean sinking;        /* an even number of them: rules are compared as a whole */
	gdouble  weight_scale;
	gdouble  friction_scale;
	gdouble  bounce_scale;
	gdouble  rolling_scale;
	gdouble  bounce_from;
	gdouble  wet_from;
	gdouble  moving_damping;
	gdouble  moving_speed;
	gdouble  rest_angle;
	gdouble  push_scale;
	gdouble  push_slippery;
	gdouble  push_usual;
	gdouble  push_rough;
	gdouble  push_braced;
	gdouble  keep_up;
	gdouble  bears;
} WeightRules;

/* The rules of @self, those of nature with all switches off for NULL. */
G_GNUC_INTERNAL const WeightRules * _lrg_weight_settings_get_rules   (LrgWeightSettings *self);
/* Another number whenever some of them has changed. */
G_GNUC_INTERNAL guint               _lrg_weight_settings_get_version (LrgWeightSettings *self);

/* What counts for @entity (or for all of @world): the common switches ("materials:",
 * material-parts3d, LrgSubstanceParts) and the constants said there, else those of the
 * level or of the project.  A reference to those when nothing is on and all the same. */
G_GNUC_INTERNAL LrgWeightSettings * _lrg_weight_settings_new_for (LrgWorld3D  *world,
                                                                  LrgEntity3D *entity);
/* Another number whenever anything was said that may change that. */
G_GNUC_INTERNAL guint64             _lrg_weight_settings_get_said (LrgWorld3D *world);
/* The scales of friction, bounce and rolling of one body, NULL for those of its world. */
G_GNUC_INTERNAL void                _lrg_touches_set_body_scale (LrgTouches        *self,
                                                                 guint              body,
                                                                 LrgWeightSettings *settings);
/* Friction and bounce that were typed in for one body, NAN where they were not: they go
 * before what the material says. */
G_GNUC_INTERNAL void                _lrg_touches_set_body_typed (LrgTouches *self,
                                                                 guint       body,
                                                                 gfloat      friction,
                                                                 gfloat      restitution);
/* What a body grips with on whatever it touches: before all that was typed in, also for the
 * other.  NAN: it follows from the two again. */
G_GNUC_INTERNAL void                _lrg_touches_set_body_grip  (LrgTouches *self,
                                                                 guint       body,
                                                                 gfloat      friction);
/* Makes our parts known to editors and files; does it once. */
G_GNUC_INTERNAL void                _lrg_weight_settings_register_parts (void);

/* A level of a project is loaded whose whole file is @text; NULL: it has none.  Its block
 * "weight:" is read when it is another one than before; until the first that has one, what
 * code has set stays.  @called is for messages. */
G_GNUC_INTERNAL void                _lrg_weight_settings_enter_project (const gchar *text,
                                                                        const gchar *called);

G_END_DECLS
