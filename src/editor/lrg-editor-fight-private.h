/* lrg-editor-fight-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * People with guns in the editor (fighter3d): who they are, what they would do and why, and what
 * happens when a level is left alone for a while.  Used by the page Fighters of the Life panel and
 * by the fight.* methods.
 */

#pragma once

#include <json-glib/json-glib.h>
#include "lrg-editor.h"
#include "lrg-editor-job.h"
#include "lrg-editor-vehicle-private.h"
#include "../fight/lrg-fighter.h"
#include "../firearm/lrg-firearm-component.h"
#include "../life/lrg-life.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

#define EDITOR_FIGHT_RUN          "fight.run"  /* the kind of its jobs */
#define EDITOR_FIGHT_SECONDS      (30.0)
#define EDITOR_FIGHT_MOST_SECONDS (300.0)
#define EDITOR_FIGHT_SETTLE       (2.0)        /* s that pass in a copy: all have looked round once */

/* What a node says */
typedef struct
{
	const gchar      *team;         /* "" for none */
	const gchar      *foes;
	LrgFighterNature  nature;       /* without walk and run, which no level says */
	const gchar      *species;      /* of its creature3d, NULL without one */
	LrgNode          *gun;          /* with a firearm3d; NULL for none */
	const gchar      *firearm;      /* its name, "" for none */
} EditorFightSpec;

typedef struct
{
	const gchar *name;              /* "guard" */
	const gchar *label;
	const gchar *values;            /* as EditorAirPreset has them */
} EditorFightPreset;

G_GNUC_INTERNAL const EditorFightPreset * editor_fight_presets (guint *out_n);

/* All nodes with a fighter3d, in the order of the level.  (transfer container) */
G_GNUC_INTERNAL GPtrArray * editor_fight_in_level (LrgEditor *editor);
/* The fighter that is meant by @node: itself, something below it or the nearest above it */
G_GNUC_INTERNAL LrgNode *   editor_fight_of       (LrgNode *node);
G_GNUC_INTERNAL gboolean    editor_fight_read_node (LrgEditor       *editor,
                                                    LrgNode         *node,
                                                    EditorFightSpec *out);

/* creature3d and fighter3d for a node, and a life3d for a level without one.  @team: nullable, for
 * what it has.  One step to undo. */
G_GNUC_INTERNAL gboolean    editor_fight_give     (LrgEditor    *editor,
                                                   LrgNode      *node,
                                                   const gchar  *preset,
                                                   const gchar  *team,
                                                   GError      **error);

/* The worst first; @node nullable: all.  (transfer full) (element-type EditorVehicleFinding) */
G_GNUC_INTERNAL GArray *    editor_fight_check    (LrgEditor   *editor,
                                                   const gchar *project_dir,
                                                   LrgNode     *node);

/* ----- A look: what goes on in them, in a world.  Its texts live as long as it. ----- */

/* Something that stands in the way of bullets */
typedef struct
{
	const gchar *name;              /* NULL for nothing */
	const gchar *guid;
	const gchar *made;              /* "brick"; NULL: nobody says */
	gdouble      thick;             /* mm there, INFINITY for ground */
	gdouble      needs;             /* mm that stop a bullet of a rifle */
} EditorFightShield;

typedef struct
{
	const gchar      *guid;         /* of the node */
	const gchar      *name;
	const gchar      *team;
	guint             id;           /* in the life of the level, 0 for nobody who lives */
	LrgLifeReading    now;          /* without its texts */
	LrgFighterMind    mind;
	LrgFighterView    view;
	LrgFighterNature  nature;
	const gchar      *why;          /* "sees Bo, 18 m away, and shoots" */

	const gchar      *foe;          /* whom they see or think of, NULL for nobody */
	const gchar      *foe_guid;
	const gchar      *heard;        /* "shot", "step"; NULL for nothing */
	const gchar      *danger;       /* "fire", "gas" or "grenade" */
	const gchar      *dread;        /* what the creature fears most, NULL for nothing */

	gboolean          armed;        /* there is a gun, and then: */
	guint             rounds;
	const gchar      *jam;          /* NULL for none */

	gboolean          searched;     /* the rest is known */
	const gchar      *against;      /* from whom they would hide, NULL when there is nobody */
	gboolean          covered;      /* already, where they are */
	gboolean          has_cover;
	gdouble           cover[3];
	EditorFightShield shield;       /* what covers them there */
	EditorFightShield weak;         /* what is near but does not */
} EditorFighter;

typedef struct
{
	gdouble at[3];
	gdouble way;                    /* radians */
	gdouble clear;                  /* 0 to 1, now */
	guint32 who;
} EditorFightPrint;

typedef struct
{
	gdouble at[3];
	gdouble radius;                 /* m, one sigma */
	gdouble depth;                  /* optical */
} EditorFightPuff;

typedef struct
{
	gboolean      has_life;
	gdouble       seconds;          /* since the world began */
	GArray       *fighters;         /* EditorFighter, as they are in the level */
	GArray       *prints;           /* EditorFightPrint, the oldest first */
	GArray       *puffs;            /* EditorFightPuff */
	GStringChunk *texts;
} EditorFightLook;

G_GNUC_INTERNAL void editor_fight_look_free (EditorFightLook *look);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (EditorFightLook, editor_fight_look_free)

/* A world right now.  Cover is looked for only for @guid; NULL: for all of them. */
G_GNUC_INTERNAL EditorFightLook *     editor_fight_read (LrgWorld3D  *world,
                                                         const gchar *guid);
/* A small copy of the open level, some seconds after it begins.  Nobody has a gun in there: it is
 * about what they notice and want, and shots would change that. */
G_GNUC_INTERNAL EditorFightLook *     editor_fight_look (LrgEditor    *editor,
                                                         const gchar  *project_dir,
                                                         GError      **error);
G_GNUC_INTERNAL const EditorFighter * editor_fight_look_find (EditorFightLook *look,
                                                              const gchar     *guid);
/* What somebody shoots with, as fighter3d finds it; NULL for none */
G_GNUC_INTERNAL LrgFirearmComponent * editor_fight_gun_of    (LrgEntity3D *entity);
/* "fights", "keeps down": what they do in a word or two */
G_GNUC_INTERNAL const gchar *         editor_fight_say_does  (LrgFighterDoes does);
/* What is known of their cover, in a sentence or two.  (transfer full) */
G_GNUC_INTERNAL gchar *               editor_fight_say_cover (const EditorFighter *one);

/* fight.info for @live, a world that plays, or for a copy of the level when that is NULL */
G_GNUC_INTERNAL JsonNode *            editor_fight_info (LrgEditor    *editor,
                                                         const gchar  *project_dir,
                                                         LrgWorld3D   *live,
                                                         JsonObject   *params,
                                                         GError      **error);

/* ----- lrg-editor-fight-run.c ----- */

/* Lets a copy of the level go on for @seconds and writes down what they do.  @smoke: nullable, a
 * place where a smoke grenade smokes from the start.  @thrown: nullable, where a frag grenade lies
 * whose fuse burns.  The job's result is what fight.run gives. */
G_GNUC_INTERNAL LrgEditorJob * editor_fight_run      (LrgEditor     *editor,
                                                      const gchar   *project_dir,
                                                      const gfloat  *smoke,
                                                      const gfloat  *thrown,
                                                      gdouble        seconds,
                                                      GError       **error);
/* The one that runs, else the last one; NULL for none */
G_GNUC_INTERNAL LrgEditorJob * editor_fight_last_run (LrgEditor *editor);

/* Takes away what has nothing to do with who fights, guns too without @armed */
G_GNUC_INTERNAL void           editor_fight_strip    (LrgLevel *level,
                                                      gboolean  armed);

G_END_DECLS
