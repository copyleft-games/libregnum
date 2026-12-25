/* lrg-weight-settings-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-weight-settings.h"

G_BEGIN_DECLS

typedef struct
{
	gboolean weight;
	gboolean touching;
	gboolean moving;
	gboolean pushing;
	gboolean impacts;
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
} WeightRules;

/* The rules of @self, those of nature with all switches off for NULL. */
G_GNUC_INTERNAL const WeightRules * _lrg_weight_settings_get_rules   (LrgWeightSettings *self);
/* Another number whenever some of them has changed. */
G_GNUC_INTERNAL guint               _lrg_weight_settings_get_version (LrgWeightSettings *self);

/* A level of the project of @path is loaded.  Its block is read once; without one, what
 * code has set before the first project stays. */
G_GNUC_INTERNAL gboolean            _lrg_weight_settings_enter_project (const gchar  *path,
                                                                        GError      **error);

G_END_DECLS
