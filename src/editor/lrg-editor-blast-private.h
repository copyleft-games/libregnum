/* lrg-editor-blast-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Explosives in the editor: what goes off, smokes or gushes in a level, what it does on paper, and
 * what happens when it is set off.  Used by the panel and by the blast.* methods.  Effects and
 * published numbers for a game, and nothing else.
 */

#pragma once

#include <json-glib/json-glib.h>
#include "lrg-editor.h"
#include "lrg-editor-job.h"
#include "lrg-editor-vehicle-private.h"
#include "../air/lrg-blast.h"
#include "../explosive/lrg-blowout.h"
#include "../explosive/lrg-casing.h"
#include "../explosive/lrg-grenade-component.h"
#include "../explosive/lrg-snuff.h"

G_BEGIN_DECLS

#define EDITOR_BLAST_RUN          "blast.run"  /* the kind of its jobs */
#define EDITOR_BLAST_SECONDS      (10.0)
#define EDITOR_BLAST_MOST_SECONDS (300.0)
#define EDITOR_BLAST_MOST_BURNS   (900.0)      /* s of fire before it is set off */
#define EDITOR_BLAST_WELL_AWAY    (3.0)        /* m from a well that a charge for it is asked for */

typedef enum
{
	EDITOR_BLAST_CHARGE,         /* air-charge3d */
	EDITOR_BLAST_GRENADE,        /* grenade3d */
	EDITOR_BLAST_SMOKE,          /* smoke3d */
	EDITOR_BLAST_WELL,           /* blowout3d */
	EDITOR_BLAST_N_KINDS
} EditorBlastKind;

/* A thing by the numbers of its node or by some given ones, and what follows from them.  What does
 * not belong to its kind is 0. */
typedef struct
{
	EditorBlastKind kind;
	LrgGrenadeKind  grenade;
	gdouble         fuse;           /* s; of a charge below 0 when it waits */

	/* the charge, also of a grenade that has one */
	gdouble         mass;           /* kg */
	const gchar    *explosive;
	const gchar    *casing;         /* a name, "" for none */
	LrgBlastBurst   burst;
	gdouble         walls;          /* m */

	/* smoke, also of a grenade */
	gdouble         rate;           /* g/s */
	gdouble         lasts;          /* s, 0 for without end */

	LrgBlowoutSpec  well;
	gboolean        lit;

	/* ----- what follows: editor_blast_work_out() ----- */
	gdouble         tnt;            /* kg that are worth as much */
	gdouble         ball;           /* m, radius of its ball of fire */
	gdouble         windows;        /* m within which half of all panes of 1 m2 break */
	guint           pieces;         /* in all */
	guint           flying;         /* that the engine follows */
	gdouble         piece_speed;    /* m/s of the casing as it breaks */
	gdouble         heaviest;       /* kg */
	gdouble         harms_to;       /* m to which the heaviest one still has 79 J */
	gdouble         likely_to;      /* m within which somebody who stands is likely hit by one with 79 J */
	gdouble         blinds_to;      /* m, of one that flashes */
	gdouble         deafens_to;
	LrgBlowoutJet   jet;
	gdouble         hot_after;      /* s of fire after which its steel lights it again, INFINITY for never */
	gdouble         cools_in;       /* s without fire until steel that was in flames for an hour does not */
	gdouble         tnt_needed;     /* kg that put it out from EDITOR_BLAST_WELL_AWAY */
} EditorBlastThing;

/* A fire of the level, as a blast finds it */
typedef struct
{
	LrgNode     *node;
	const gchar *type;              /* "flame3d" or "blowout3d" */
	gboolean     lit;               /* from the start */
	gdouble      distance;          /* m */
	LrgSnuffing  what;
	gdouble      needs;             /* kg of TNT from there, 0 when 10 t do not */
	gdouble      hot_after;         /* s, as above; INFINITY for one without steel */
} EditorBlastFire;

/* What blast.give knows */
typedef struct
{
	const gchar *name;              /* "frag" */
	const gchar *label;
	const gchar *type;              /* of the component */
	const gchar *values;            /* as EditorAirPreset has them */
	const gchar *body;              /* of its rigid-body3d and */
	const gchar *shape;             /* its collider3d; NULL for what is not thrown */
} EditorBlastPreset;

G_GNUC_INTERNAL const EditorBlastPreset * editor_blast_presets (guint *out_n);

G_GNUC_INTERNAL const gchar *      editor_blast_type_of  (EditorBlastKind kind);
/* The component of @node that explodes, smokes or gushes; NULL for none */
G_GNUC_INTERNAL LrgComponentDesc * editor_blast_desc     (LrgNode         *node,
                                                          EditorBlastKind *out_kind);
/* The node that is meant by @node: itself, something below it or the nearest above it */
G_GNUC_INTERNAL LrgNode *          editor_blast_of       (LrgNode *node);
/* All of them, in the order of the level.  (transfer container) */
G_GNUC_INTERNAL GPtrArray *        editor_blast_in_level (LrgEditor *editor);

/* FALSE when there is nothing of the kind on @node */
G_GNUC_INTERNAL gboolean           editor_blast_read     (LrgNode          *node,
                                                          EditorBlastThing *out);
G_GNUC_INTERNAL void               editor_blast_work_out (EditorBlastThing *thing);
/* m from @tnt at which its front still has @pascal; INFINITY when that is beyond all data */
G_GNUC_INTERNAL gdouble            editor_blast_reach    (gdouble       tnt,
                                                          LrgBlastBurst burst,
                                                          gdouble       pascal);
/* m within which half of all panes of a square metre break */
G_GNUC_INTERNAL gdouble            editor_blast_panes_to (gdouble       tnt,
                                                          LrgBlastBurst burst);
/* "frag grenade", "charge" and so on */
G_GNUC_INTERNAL const gchar *      editor_blast_say_kind (const EditorBlastThing *thing);

/* What the blast of @thing at @node does to the fires of the level, the nearest first; walls are
 * left out.  (transfer full) (element-type EditorBlastFire) */
G_GNUC_INTERNAL GArray *           editor_blast_fires    (LrgEditor              *editor,
                                                          LrgNode                *node,
                                                          const EditorBlastThing *thing);

/* Makes a node such a thing, with a body when it is one to throw.  One step to undo. */
G_GNUC_INTERNAL gboolean           editor_blast_give     (LrgEditor    *editor,
                                                          LrgNode      *node,
                                                          const gchar  *thing,
                                                          GError      **error);

/* The worst first; @node nullable: all.  (transfer full) (element-type EditorVehicleFinding) */
G_GNUC_INTERNAL GArray *           editor_blast_check    (LrgEditor   *editor,
                                                          const gchar *project_dir,
                                                          LrgNode     *node);

/* ----- lrg-editor-blast-run.c ----- */

/* Works out in a copy of the level what happens when @node is set off.  @velocity: nullable, a
 * grenade is thrown with it.  @burns: s for which all fires are lit before, 0 for the level as it is.
 * @seconds: below 0 for as long as it takes.  The job's result is what blast.run gives. */
G_GNUC_INTERNAL LrgEditorJob *     editor_blast_run      (LrgEditor     *editor,
                                                          const gchar   *project_dir,
                                                          LrgNode       *node,
                                                          const gfloat  *velocity,
                                                          gdouble        burns,
                                                          gdouble        seconds,
                                                          GError       **error);
/* The one that runs, else the last one; NULL for none */
G_GNUC_INTERNAL LrgEditorJob *     editor_blast_last_run (LrgEditor *editor);

G_END_DECLS
