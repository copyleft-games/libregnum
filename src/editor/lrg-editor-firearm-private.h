/* lrg-editor-firearm-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Firearms in the editor: which there are, what one does on paper, and what comes of a
 * series fired with it.  Used by the panel and by the firearm.* methods.
 */

#pragma once

#include <json-glib/json-glib.h>
#include "lrg-editor.h"
#include "lrg-editor-server.h"
#include "lrg-editor-vehicle-private.h"
#include "../firearm/lrg-firearm-component.h"

G_BEGIN_DECLS

#define EDITOR_FIREARM_MOST_SHOTS (300u)

/* A line of its table, zeroed as its file says */
typedef struct
{
	gdouble distance;            /* m */
	gdouble time;                /* s */
	gdouble speed;               /* m/s */
	gdouble energy;              /* J */
	gdouble high;                /* m above the line of sight; below 0 under it */
	gdouble drifts;              /* m in a wind of 5 m/s from the side */
} EditorFirearmLine;

/* One shot of a series */
typedef struct
{
	gdouble at[2];               /* m to the right of where the sight looks, and above it */
	gdouble speed;               /* m/s; 0 when the bullet stuck */
	gdouble hot;                 /* °C outside on the barrel */
} EditorFirearmHit;

/* What comes of a series */
typedef struct
{
	guint   shots;
	guint   jams;
	gdouble seconds;             /* that it took, with new magazines and jams */
	gdouble speed;               /* m/s in the mean */
	gdouble spread;              /* standard deviation of it */
	gdouble group;               /* m between the two that are the farthest apart */
	gdouble hot;                 /* °C at the end */
	guint   jam_kinds[8];        /* by LrgActionJam */
} EditorFirearmSeries;

/* @node, or the nearest above it, with a firearm3d; NULL for none */
G_GNUC_INTERNAL LrgNode *          editor_firearm_of       (LrgNode *node);
G_GNUC_INTERNAL LrgComponentDesc * editor_firearm_desc     (LrgNode *node,
                                                            guint   *out_index);
/* (transfer container) */
G_GNUC_INTERNAL GPtrArray *        editor_firearm_in_level (LrgEditor *editor);

/* What `firearm` names; a file is looked for in the project first.  NULL with @error. */
G_GNUC_INTERNAL LrgFirearm *       editor_firearm_load     (const gchar  *project_dir,
                                                            const gchar  *text,
                                                            GError      **error);
/* Makes a node that one; one without a firearm3d gets it. One step to undo. */
G_GNUC_INTERNAL gboolean           editor_firearm_give     (LrgEditor    *editor,
                                                            LrgNode      *node,
                                                            const gchar  *firearm,
                                                            GError      **error);

/* (transfer full) (element-type EditorFirearmLine) */
G_GNUC_INTERNAL GArray *           editor_firearm_table    (LrgFirearm *firearm);
/* Fires @shots at @distance, one each 60 / @rate s, with heat and dirt.
 * (transfer full) (element-type EditorFirearmHit) */
G_GNUC_INTERNAL GArray *           editor_firearm_fire     (LrgFirearm          *firearm,
                                                            guint                shots,
                                                            gdouble              rate,
                                                            gdouble              distance,
                                                            EditorFirearmSeries *out);

/* The worst first; @node nullable: all.  (transfer full) (element-type EditorVehicleFinding) */
G_GNUC_INTERNAL GArray *           editor_firearm_check    (LrgEditor   *editor,
                                                            const gchar *project_dir,
                                                            LrgNode     *node);

G_END_DECLS
