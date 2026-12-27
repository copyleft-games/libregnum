/* lrg-editor-life-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The living world in the editor, without any window: what the Life panel, the
 * inspector, the Create menu and the life.* methods share.  Everything that changes the
 * level is one undo step.
 */

#pragma once

#include "lrg-editor.h"
#include "lrg-editor-air-private.h"
#include "../life/lrg-ecology.h"
#include "../life/lrg-life.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

/* ----- Things to add ----- */

typedef struct
{
	const gchar *id;             /* "life-deer"; NULL between groups */
	const gchar *label;
	const gchar *name;           /* of the node */
	const gchar *tooltip;
	gfloat       height;         /* m over the ground it is put at */
	const gchar *parts;          /* as editor_air_make_node() takes it */
	gfloat       box[3];
	gfloat       color[4];
} EditorLifeItem;

G_GNUC_INTERNAL const EditorLifeItem *  editor_life_items   (guint *out_n);
G_GNUC_INTERNAL gboolean                editor_life_has_item (const gchar *id);
/* Adds one, and the life3d of the level when that is missing. */
G_GNUC_INTERNAL LrgNode *               editor_life_create  (LrgEditor    *editor,
                                                             const gchar  *id,
                                                             const gfloat *at,
                                                             LrgNode      *parent);

/* Whether a component belongs to what lives. */
G_GNUC_INTERNAL gboolean                editor_life_is_type (const gchar *type);
G_GNUC_INTERNAL const EditorAirField *  editor_life_field   (const gchar *type,
                                                             const gchar *property);
G_GNUC_INTERNAL const EditorAirPreset * editor_life_presets (const gchar *type,
                                                             guint       *out_n);

/* The node with the life3d that counts, and its component; NULL for none. */
G_GNUC_INTERNAL LrgNode *               editor_life_find_node (LrgEditor *editor,
                                                               guint     *out_component);

/* ----- Looking at a level ----- */

/* All texts of a look live as long as the look. */

typedef struct
{
	LrgLifePercept is;
	const gchar   *name;         /* of whom, or what it is */
} EditorLifePercept;

typedef struct
{
	LrgLifeMemory is;
	const gchar  *name;          /* of whom, NULL for nobody */
	const gchar  *place;         /* NULL for none */
} EditorLifeMemory;

typedef struct
{
	const gchar *name;
	gdouble      opinion;
} EditorLifeTie;

typedef struct
{
	guint              id;
	const gchar       *name;     /* "Bella", or "deer 12" for one without a name */
	const gchar       *guid;     /* of its node, "" for one that a region bred */
	LrgLifeReading     now;
	const gchar       *why;      /* lrg_life_explain() */
	const gchar       *place;    /* where it goes or is, NULL for none */
	const gchar       *leader;   /* whom it follows, NULL for nobody and for itself */
	gdouble            home[3];
	gdouble            sight;    /* m that it sees by day, and the width of that in degrees */
	gdouble            field;
	gdouble            height;
	gdouble            length;
	guint              n_percepts;
	EditorLifePercept *percepts;
	guint              n_memories;
	EditorLifeMemory  *memories;
	guint              n_ties;
	EditorLifeTie     *ties;
} EditorLifeCreature;

typedef struct
{
	guint        id;
	const gchar *name;
	const gchar *guid;
	LrgLifePlace is;
	guint        users;
} EditorLifePlace;

typedef struct
{
	const gchar *species;
	guint        n;              /* all of them */
	gdouble      fed;            /* 0 starves .. 1 has enough */
} EditorLifeHerd;

typedef struct
{
	const gchar     *guid;
	LrgEcologyRegion is;
	gboolean         near_by;    /* its animals are there, not only counted */
	guint            n_herds;
	EditorLifeHerd  *herds;
} EditorLifeRegion;

/* A puff in the air, or a mark on the ground. */
typedef struct
{
	const gchar *kind;
	gfloat       at[3];
	gfloat       width;          /* m, of a puff */
	gfloat       strength;
} EditorLifeScent;

typedef enum
{
	EDITOR_LIFE_INFO,
	EDITOR_LIFE_WARNING,
	EDITOR_LIFE_ERROR
} EditorLifeWeight;

typedef struct
{
	EditorLifeWeight weight;
	const gchar     *kind;
	const gchar     *text;
	const gchar     *guid;       /* "" for the whole level */
} EditorLifeFinding;

typedef struct
{
	gboolean      has_life;
	gdouble       seconds;       /* that passed before it was read */
	guint         year;
	guint         month;
	guint         day;
	guint         weekday;       /* 0: Monday */
	gdouble       hours;
	gdouble       day_length;    /* s */
	gboolean      paused;
	LrgConditions weather;       /* 1.5 m over the middle of the level */
	GArray       *creatures;     /* EditorLifeCreature, as they were added */
	GArray       *places;        /* EditorLifePlace */
	GArray       *regions;       /* EditorLifeRegion */
	GArray       *puffs;         /* EditorLifeScent */
	GArray       *marks;         /* EditorLifeScent */
	GArray       *findings;      /* EditorLifeFinding, the worst first */
	GStringChunk *texts;
	GPtrArray    *blocks;        /* what the arrays above point to */
} EditorLifeLook;

G_GNUC_INTERNAL void editor_life_look_free (EditorLifeLook *look);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (EditorLifeLook, editor_life_look_free)

/* What lives in a world right now. */
G_GNUC_INTERNAL EditorLifeLook * editor_life_read (LrgWorld3D *world);

/* A world of what lives in the open level and what stands in its way, without its
 * meshes, sounds and lights; @seconds pass in it, from @hour of its first day on, or
 * from its own when that is below 0.  This one says what is wrong, too. */
G_GNUC_INTERNAL EditorLifeLook * editor_life_look (LrgEditor    *editor,
                                                   const gchar  *project_dir,
                                                   gdouble       hour,
                                                   gdouble       seconds,
                                                   GError      **error);

/* One by its name, the GUID of its node or "#12", its number; NULL for none. */
G_GNUC_INTERNAL const EditorLifeCreature * editor_life_look_find (EditorLifeLook *look,
                                                                  const gchar    *ref);

G_END_DECLS
