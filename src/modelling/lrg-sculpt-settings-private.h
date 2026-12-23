/* lrg-sculpt-settings-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The fields of LrgSculptSettings, read by the brushes, and the dabs of
 * LrgSculptStroke.
 */

#pragma once

#include "lrg-sculpt-settings.h"

G_BEGIN_DECLS

#define LRG_SCULPT_MAX_CURVE (32)
#define LRG_SCULPT_MAX_RADIAL (64)

/* elastic grab reaches this many radii */
#define LRG_SCULPT_ELASTIC_REACH (3.0f)

struct _LrgSculptSettings
{
	GObject   parent_instance;

	gchar    *name;
	gint      brush;
	gfloat    radius;
	gfloat    strength;
	gint      falloff;
	guint     symmetry;
	guint     radial_count;
	guint     radial_axis;
	gboolean  front_only;
	gboolean  one_set;
	gfloat    spacing;
	gfloat    stabilizer;
	gfloat    auto_smooth;
	gfloat    plane_offset;
	gfloat    height;
	gfloat    color[4];
	guint     face_set;

	gchar    *alpha;
	gfloat    alpha_scale;
	gfloat    alpha_angle;
	gboolean  alpha_follow;
	guint8   *alpha_values;
	guint     alpha_width;
	guint     alpha_height;

	gfloat    size_pressure;
	gfloat    strength_pressure;
	gchar    *pressure_curve;
	gfloat    curve[LRG_SCULPT_MAX_CURVE];
	guint     n_curve;

	gfloat    detail;
	gint      detail_mode;
	guint     max_vertices;

	guint     serial;           /* another number after every change, and in every object */
};

/* How hard a pen at @pressure counts, through the curve. */
G_GNUC_INTERNAL gfloat _lrg_sculpt_settings_pressure (LrgSculptSettings *self,
                                                      gfloat             pressure);

/* What a holding brush does with a dab. */
typedef enum
{
	LRG_SCULPT_HOLD_NONE,     /* takes hold, moves and lets go */
	LRG_SCULPT_HOLD_KEEP,     /* moves what it holds; @direction counts from the first dab */
	LRG_SCULPT_HOLD_TAKE      /* takes hold of what is there now */
} LrgSculptHold;

/* One touch of the brush. */
typedef struct
{
	gfloat  center[3];
	gfloat  direction[3];     /* how far to move, of grabbing brushes */
	gfloat  along[3];         /* where the stroke goes, 0 when unknown */
	gfloat  radius;
	gfloat  strength;
	guint32 anchored;         /* LrgSculptHold */
} LrgSculptDab;

/* Dabs with the same settings. */
typedef struct
{
	LrgSculptSettings *settings;
	guint              serial;     /* of the settings it was copied from */
	GArray            *dabs;       /* LrgSculptDab */
} LrgSculptSegment;

struct _LrgSculptStroke
{
	GObject    parent_instance;

	GPtrArray *segments;
};

G_GNUC_INTERNAL void _lrg_sculpt_stroke_add (LrgSculptStroke    *self,
                                             LrgSculptSettings  *settings,
                                             const LrgSculptDab *dab);

G_END_DECLS
