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
	/* the last look; only what it found is kept, no world with threads and sound */
	LrgAirReport *report;            /* NULL when the level cannot be made */
	LrgAirPaths  *paths;             /* made by who needs them */
	GArray       *sounds;            /* EditorAirSound, not yet found */
	gfloat        ear[3];            /* where the level is heard from */
	gboolean      has_ear;           /* it says so */
	GError       *error;
	guint         changed;           /* counts changes of the level */
	guint         seen;              /* @changed when it was looked at */
	gint64        since;             /* when it changed last, monotonic */
	gdouble       seconds;           /* that looking took */
	gdouble       blocked;           /* of them here, and not on the grid's threads */

	/* the one under way */
	LrgWorld3D   *world;             /* made from a copy of the level */
	LrgAirReport *coming;            /* NULL for none */
	guint         coming_of;         /* @changed when it began */
	gint64        began;
} EditorAirLook;

/* Never NULL; it may be old (editor_air_look_is_new()) or empty. */
G_GNUC_INTERNAL EditorAirLook * editor_air_look        (LrgEditor      *editor);
G_GNUC_INTERNAL gboolean        editor_air_look_is_new (EditorAirLook  *look);
G_GNUC_INTERNAL gboolean        editor_air_look_now    (LrgEditor      *editor,
                                                        const gchar    *project_dir,
                                                        GError        **error);

/* The same without waiting: begins a look unless one of the level as it is now is
 * under way.  The level is read here, for only this thread may; the cells and rooms,
 * which take seconds, are made on threads.  editor_air_look_turn(), called once a
 * frame, says TRUE when it is there; a level that changed meanwhile ends it. */
G_GNUC_INTERNAL gboolean        editor_air_look_begin  (LrgEditor      *editor,
                                                        const gchar    *project_dir,
                                                        GError        **error);
G_GNUC_INTERNAL gboolean        editor_air_look_turn   (LrgEditor      *editor);
G_GNUC_INTERNAL void            editor_air_look_stop   (LrgEditor      *editor);
/* What things are made of and the box around them, which needs no cells: from the
 * look, or from one that this begins.  NULL when the level cannot be made. */
G_GNUC_INTERNAL LrgAirReport *  editor_air_look_things (LrgEditor      *editor,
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

/* What can be heard from @ear in a level that was looked at, by the ways of
 * look->paths, which this makes: a new array, NULL when there is nothing solid. */
G_GNUC_INTERNAL GArray *        editor_air_sounds      (EditorAirLook  *look,
                                                        const gfloat   *ear);

G_GNUC_INTERNAL gchar *         editor_air_default_output (LrgEditor   *editor);
G_GNUC_INTERNAL LrgEditorJob *  editor_air_bake_start  (LrgEditorServer  *server,
                                                        const gchar      *output,
                                                        guint             level,
                                                        gfloat            seconds,
                                                        GError          **error);

G_END_DECLS
