/* lrg-editor-power-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Electricity and machines in the editor, without any window: what the Power panel,
 * the inspector, the Create menu and the power.* methods share.  Everything that
 * changes the level is one undo step.
 */

#pragma once

#include "lrg-editor.h"
#include "lrg-editor-air-private.h"
#include "../electric/lrg-wiring.h"
#include "../machine/lrg-drive-train.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

/* ----- Things to add ----- */

typedef struct
{
	const gchar *id;             /* "power-battery"; NULL between groups */
	const gchar *label;
	const gchar *name;           /* of the node */
	const gchar *tooltip;
	gfloat       height;         /* m over the ground it is put at */
	const gchar *parts;          /* as editor_air_make_node() takes it */
	gfloat       box[3];
	gfloat       color[4];
} EditorPowerItem;

G_GNUC_INTERNAL const EditorPowerItem * editor_power_items  (guint *out_n);
G_GNUC_INTERNAL gboolean   editor_power_has_item (const gchar *id);
/* Adds one, and what the level needs for it to work when that is missing. */
G_GNUC_INTERNAL LrgNode *  editor_power_create (LrgEditor    *editor,
                                                const gchar  *id,
                                                const gfloat *at,
                                                LrgNode      *parent);

/* Whether a component belongs to electricity and machines. */
G_GNUC_INTERNAL gboolean   editor_power_is_type (const gchar *type);
/* Whether a cable can go to it. */
G_GNUC_INTERNAL gboolean   editor_power_is_joinable (LrgNode *node);
G_GNUC_INTERNAL const EditorAirField *  editor_power_field   (const gchar *type,
                                                              const gchar *property);
G_GNUC_INTERNAL const EditorAirPreset * editor_power_presets (const gchar *type,
                                                              guint       *out_n);

/* ----- Cables ----- */

typedef struct
{
	gdouble       area;          /* mm2 */
	gint          cores;
	const gchar  *name;          /* NULL: "Cable" */
	const gfloat *via;           /* 3 numbers each: where it goes by, in the level */
	guint         n_via;
} EditorPowerCable;

/* A new node with a cable from one part to another. */
G_GNUC_INTERNAL LrgNode *  editor_power_connect (LrgEditor               *editor,
                                                 LrgNode                 *from,
                                                 LrgNode                 *to,
                                                 const EditorPowerCable  *cable,
                                                 GError                 **error);

/* The thinnest usual copper cable that bears @amps for ever and loses no more than
 * @share of @volts over @length m: mm2, 0 when none does.  @out_bears: the amperes it
 * bears; @out_loses: the volts it loses. */
G_GNUC_INTERNAL gdouble    editor_power_choose_cable (gdouble  amps,
                                                      gdouble  volts,
                                                      gdouble  length,
                                                      gdouble  share,
                                                      gdouble  cooling,
                                                      gdouble *out_bears,
                                                      gdouble *out_loses);

/* ----- Looking at a level ----- */

#define EDITOR_POWER_WAY 13u

typedef struct
{
	gchar           *name;       /* as the wiring has it */
	gchar            guid[64];   /* "" for none */
	LrgWiringPart    is;         /* its texts are the next ones */
	gchar           *from;
	gchar           *to;
	gchar           *control;
	LrgWiringReading now;
	gdouble          most;       /* A it bears for ever, 0 for not known */
	gint             fed_by;     /* index of what feeds it, -1 for nothing */
	gfloat           at[3];
	guint            n_way;      /* of a cable: the points it goes by */
	gfloat           way[EDITOR_POWER_WAY][3];
} EditorPowerPart;

typedef struct
{
	gchar       *name;
	gchar        guid[64];
	const gchar *kind;           /* its nick; "sensor" for one */
	gdouble      value;
} EditorPowerBlock;

typedef struct
{
	gchar          *name;
	gchar           guid[64];
	const gchar    *kind;        /* shaft, gearbox, motor, generator */
	gfloat          at[3];
	LrgDriveReading now;
} EditorPowerShaft;

typedef enum
{
	EDITOR_POWER_INFO,
	EDITOR_POWER_WARNING,
	EDITOR_POWER_ERROR
} EditorPowerWeight;

typedef struct
{
	EditorPowerWeight weight;
	const gchar      *kind;
	gchar            *text;
	gchar             guid[64];
} EditorPowerFinding;

typedef struct
{
	gboolean   has_electric;
	gboolean   has_machine;
	gdouble    seconds;          /* that passed before it was read */
	GArray    *parts;            /* EditorPowerPart */
	GHashTable *names;           /* of the parts: index + 1 */
	GArray    *blocks;           /* EditorPowerBlock */
	GArray    *shafts;           /* EditorPowerShaft */
	GArray    *findings;         /* EditorPowerFinding, the worst first */
	gdouble    taken;            /* W that lamps, loads, heaters and motors take */
	gdouble    lost;             /* W that become heat in cables */
} EditorPowerLook;

G_GNUC_INTERNAL void editor_power_look_free (EditorPowerLook *look);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (EditorPowerLook, editor_power_look_free)

/* What there is in a world right now.  @opened: the names of the breakers that opened by
 * themselves since it began; NULL for no findings. */
G_GNUC_INTERNAL EditorPowerLook * editor_power_read (LrgWorld3D *world,
                                                     GPtrArray  *opened);

/* A world of the electricity, machines and lights of the open level only, without its
 * meshes, bodies, air and water, so that it is made at once; @seconds pass in it. */
G_GNUC_INTERNAL EditorPowerLook * editor_power_look (LrgEditor    *editor,
                                                     const gchar  *project_dir,
                                                     gdouble       seconds,
                                                     GError      **error);

/* The part of a node, NULL for none. */
G_GNUC_INTERNAL const EditorPowerPart * editor_power_look_find (EditorPowerLook *look,
                                                                const gchar     *guid);

G_END_DECLS
