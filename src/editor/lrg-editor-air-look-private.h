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
#include "../level/lrg-level-prepare-private.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

/* One look at the level.  It works on a copy, so it says how the level was when
 * it began, whatever is done to the level meanwhile.  Shared: every asker holds one,
 * and it ends when nobody does. */
typedef struct
{
	gint          refs;
	guint         of;                /* EditorAirLook.changed when it began */
	guint         level_no;          /* and EditorAirLook.replaced */
	gint64        began;             /* monotonic */
	gdouble       blocked;           /* s that reading the level took, on this thread */

	/* first its meshes and pictures are made, unless the asset cache has them */
	LrgLevel        *level;          /* the copy; NULL when that is over */
	gchar           *dir;
	LrgLevelPrepare *prepare;

	/* then its cells and rooms */
	LrgWorld3D   *world;
	LrgAirReport *coming;            /* NULL when that is over too */

	/* what it found; no world with threads and sound is kept */
	LrgAirReport *report;            /* NULL when the level cannot be made */
	GError       *error;             /* why */
	LrgAirPaths  *paths;             /* made by who needs them */
	GArray       *sounds;            /* EditorAirSound, not yet found */
	gfloat        ear[3];            /* where the level is heard from */
	gfloat        ahead[3];          /* and how the head is held */
	gfloat        up[3];
	gboolean      has_ear;           /* it says so */
	gdouble       seconds;           /* that looking took */
} EditorAirFound;

G_GNUC_INTERNAL void editor_air_found_unref (EditorAirFound *found);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (EditorAirFound, editor_air_found_unref)

typedef struct
{
	EditorAirFound *found;           /* the last that was done, NULL for none */
	EditorAirFound *coming;          /* the one under way, NULL for none */
	guint           changed;         /* counts changes of the level */
	guint           replaced;        /* and how often it was another one */
	gint64          since;           /* when it changed last, monotonic */
	gdouble         blocked;         /* of the look that began last */
} EditorAirLook;

/* Never NULL; it may be old (editor_air_look_is_new()) or empty. */
G_GNUC_INTERNAL EditorAirLook * editor_air_look        (LrgEditor      *editor);
G_GNUC_INTERNAL gboolean        editor_air_look_is_new (EditorAirLook  *look);
/* Looks and waits. */
G_GNUC_INTERNAL gboolean        editor_air_look_now    (LrgEditor      *editor,
                                                        const gchar    *project_dir,
                                                        GError        **error);

/* A look at the level as it is now, for who can wait without stopping the editor:
 * the last one, the one under way, or one that this begins.  The level is read
 * here, for only this thread may; its meshes, cells and rooms, which take seconds,
 * are made on threads.  editor_air_found_turn(), called now and then, says TRUE when it is
 * done; with @wait it is then.  NULL when the level cannot be made. */
G_GNUC_INTERNAL EditorAirFound * editor_air_look_ask   (LrgEditor      *editor,
                                                        const gchar    *project_dir,
                                                        GError        **error);
G_GNUC_INTERNAL gboolean         editor_air_found_turn (EditorAirFound *found,
                                                        LrgEditor      *editor,
                                                        gboolean        wait);

/* The same for the panel, which wants the last state only: a look at a level that
 * has changed is given up, unless somebody else asked for it. */
G_GNUC_INTERNAL gboolean        editor_air_look_begin  (LrgEditor      *editor,
                                                        const gchar    *project_dir,
                                                        GError        **error);
G_GNUC_INTERNAL void            editor_air_look_turn   (LrgEditor      *editor);
G_GNUC_INTERNAL void            editor_air_look_stop   (LrgEditor      *editor);
/* What things are made of and the box around them needs no cells: like
 * editor_air_found_turn(), but TRUE as soon as the things are there. */
G_GNUC_INTERNAL gboolean        editor_air_found_things (EditorAirFound *found,
                                                         LrgEditor      *editor,
                                                         gboolean        wait);
/* editor_air_breathe() with the things of @found, which are there.  An error, and
 * nothing changed, when the level could not be made or is not the one that is open. */
G_GNUC_INTERNAL gboolean        editor_air_found_breathe (EditorAirFound *found,
                                                          LrgEditor      *editor,
                                                          const gchar    *quality,
                                                          guint          *out_named,
                                                          guint          *out_plain,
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
	gfloat       right;              /* degrees from the front, to the left below 0, to where it comes from */
	gfloat       above;              /* degrees over the ears */
} EditorAirSound;

/* What can be heard from @ear, of a head that looks along @ahead with its top along @up, in a level that was looked at, by the ways of
 * found->paths, which this makes: a new array, NULL when there is nothing solid. */
G_GNUC_INTERNAL GArray *        editor_air_sounds      (EditorAirFound *found,
                                                        const gfloat   *ear,
                                                        const gfloat   *ahead,
                                                        const gfloat   *up);

G_GNUC_INTERNAL gchar *         editor_air_default_output (LrgEditor   *editor);
/* Of the rooms of @found, which is done. */
G_GNUC_INTERNAL LrgEditorJob *  editor_air_bake_start  (LrgEditorServer  *server,
                                                        EditorAirFound   *found,
                                                        const gchar      *output,
                                                        guint             level,
                                                        gfloat            seconds,
                                                        GError          **error);

G_END_DECLS
