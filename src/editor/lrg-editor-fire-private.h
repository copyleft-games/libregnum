/* lrg-editor-fire-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Fire in the editor: what burns in a level, what a fuel does on paper, and what happens when
 * something is lit.  Used by the panel and by the fire.* methods.
 */

#pragma once

#include <json-glib/json-glib.h>
#include "lrg-editor.h"
#include "lrg-editor-job.h"
#include "lrg-editor-vehicle-private.h"
#include "../core/lrg-asset-manager.h"
#include "../flame/lrg-flame-component.h"
#include "../level/lrg-level.h"

G_BEGIN_DECLS

#define EDITOR_FIRE_RUN          "fire.run"  /* the kind of its jobs */
#define EDITOR_FIRE_SECONDS      (180.0)
#define EDITOR_FIRE_MOST_SECONDS (1800.0)
#define EDITOR_FIRE_EVERY        (5.0)
#define EDITOR_FIRE_FLASHOVER    (20e3)      /* W/m2 from hot smoke */
#define EDITOR_FIRE_FLUXES       (5u)

/* What burns, by the numbers of a node or by some given ones */
typedef struct
{
	const gchar *material;       /* NULL or empty: @kind */
	LrgFlameKind kind;
	gdouble      watts;
	gdouble      moisture;
	gdouble      radius;         /* m */
	gdouble      length;         /* m */
	gdouble      growth;         /* s */
	gdouble      mass;           /* kg, 0 for without end */
} EditorFireThing;

/* and what follows from them */
typedef struct
{
	LrgFlameFuel fuel;
	LrgBurnSpec  spec;
	gdouble      area;                          /* m2 that burn */
	gdouble      height;                        /* m of flames above it (Heskestad) */
	gdouble      ignition[EDITOR_FIRE_FLUXES];  /* s under editor_fire_fluxes[]; INFINITY for never */
	gdouble      flux[EDITOR_FIRE_FLUXES];      /* W/m2 at editor_fire_distances[] */
	gdouble      lasts;                         /* s in fresh air, INFINITY without a mass */
} EditorFireFacts;

G_GNUC_INTERNAL extern const gdouble editor_fire_fluxes[EDITOR_FIRE_FLUXES];      /* W/m2 */
G_GNUC_INTERNAL extern const gdouble editor_fire_distances[EDITOR_FIRE_FLUXES];   /* m */

/* What fire.give knows */
typedef struct
{
	const gchar *name;           /* "armchair" */
	const gchar *label;
	const gchar *values;         /* as EditorAirPreset has them */
} EditorFirePreset;

G_GNUC_INTERNAL const EditorFirePreset * editor_fire_presets (guint *out_n);

/* The flame3d that is meant by @node: its own, that of something below it (the fire of a sofa is
 * mostly a node in it), or of the nearest above it.  NULL for none. */
G_GNUC_INTERNAL LrgNode *          editor_fire_of       (LrgNode *node);
G_GNUC_INTERNAL LrgComponentDesc * editor_fire_desc     (LrgNode *node);
/* All nodes with a component of @type.  (transfer container) */
G_GNUC_INTERNAL GPtrArray *        editor_fire_in_level (LrgEditor   *editor,
                                                         const gchar *type);
/* A switch of a component, or what it is when nothing is said */
G_GNUC_INTERNAL gboolean           editor_fire_is_on    (LrgComponentDesc *desc,
                                                         const gchar      *property);

G_GNUC_INTERNAL void               editor_fire_read     (LrgComponentDesc *desc,
                                                         EditorFireThing  *out);
/* FALSE with @error when there is no such material, or it does not burn */
G_GNUC_INTERNAL gboolean           editor_fire_work_out (const EditorFireThing  *thing,
                                                         EditorFireFacts        *out,
                                                         GError                **error);

/* Makes a node such a fire; one without a flame3d gets it.  One step to undo. */
G_GNUC_INTERNAL gboolean           editor_fire_give     (LrgEditor    *editor,
                                                         LrgNode      *node,
                                                         const gchar  *thing,
                                                         GError      **error);

/* The worst first; @node nullable: all.  (transfer full) (element-type EditorVehicleFinding) */
G_GNUC_INTERNAL GArray *           editor_fire_check    (LrgEditor   *editor,
                                                         const gchar *project_dir,
                                                         LrgNode     *node);

/* ----- lrg-editor-fire-run.c ----- */

/* Works out in a copy of the level what happens when @light, a node with a fire, is lit; NULL when
 * something burns already.  The job's result is what fire.run gives. */
G_GNUC_INTERNAL LrgEditorJob *     editor_fire_run      (LrgEditor    *editor,
                                                         const gchar  *project_dir,
                                                         LrgNode      *light,
                                                         gdouble       seconds,
                                                         gdouble       every,
                                                         GError      **error);
/* The one that runs, else the last one; NULL for none */
G_GNUC_INTERNAL LrgEditorJob *     editor_fire_last_run (LrgEditor *editor);

/* What such a run needs, for other benches too.  All of it on the main thread.
 *
 * Takes away all components whose types are not in @stay, and what is only heard or seen. */
G_GNUC_INTERNAL void               editor_fire_strip       (LrgLevel           *level,
                                                            const gchar *const *stay);
/* Something that finds files as the engine does, for the thread alone.  (transfer full) */
G_GNUC_INTERNAL LrgAssetManager *  editor_fire_copy_assets (const gchar *project_dir);
/* The materials beside the level are to be known before the thread asks for them, for it changes
 * nothing that counts for all. */
G_GNUC_INTERNAL void               editor_fire_note_level  (const gchar *dir,
                                                            const gchar *project_dir);

G_END_DECLS
