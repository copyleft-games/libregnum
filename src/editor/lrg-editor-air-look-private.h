/* lrg-editor-air-look-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The air of the open level as it would be in the game, kept until the level
 * changes; lrg-editor-server-air.c.  For the Air panel and the inspector.
 */

#pragma once

#include "lrg-editor.h"
#include "lrg-editor-job.h"
#include "lrg-editor-server.h"
#include "../air/lrg-air-paths.h"
#include "../air/lrg-air-report.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

typedef struct
{
	LrgWorld3D   *world;
	LrgAirReport *report;            /* NULL when the level cannot be made */
	LrgAirPaths  *paths;             /* made by who needs them */
	GError       *error;
	guint         changed;           /* counts changes of the level */
	guint         seen;              /* @changed when it was looked at */
	gint64        since;             /* when it changed last, monotonic */
	gdouble       seconds;           /* that looking took */
} EditorAirLook;

/* Never NULL; it may be old (editor_air_look_is_new()) or empty. */
G_GNUC_INTERNAL EditorAirLook * editor_air_look        (LrgEditor      *editor);
G_GNUC_INTERNAL gboolean        editor_air_look_is_new (EditorAirLook  *look);
G_GNUC_INTERNAL gboolean        editor_air_look_now    (LrgEditor      *editor,
                                                        const gchar    *project_dir,
                                                        GError        **error);

typedef struct
{
	gchar        guid[64];
	gchar        name[64];
	const gchar *kind;               /* sound, gun, charge */
	gboolean     in_air;
	gboolean     found;
	gfloat       at[3];
	LrgAirPath   path;
} EditorAirSound;

/* What can be heard in a world, by the ways of @paths. */
G_GNUC_INTERNAL GArray *        editor_air_sounds      (LrgWorld3D     *world,
                                                        LrgAirPaths    *paths);
/* Where a world is heard from, when it says so. */
G_GNUC_INTERNAL void            editor_air_find_ear    (LrgWorld3D     *world,
                                                        gfloat         *inout);

G_GNUC_INTERNAL gchar *         editor_air_default_output (LrgEditor   *editor);
G_GNUC_INTERNAL LrgEditorJob *  editor_air_bake_start  (LrgEditorServer  *server,
                                                        const gchar      *output,
                                                        guint             level,
                                                        gfloat            seconds,
                                                        GError          **error);

G_END_DECLS
