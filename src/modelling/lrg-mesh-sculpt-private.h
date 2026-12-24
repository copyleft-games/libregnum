/* lrg-mesh-sculpt-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshSculpt between its files: lrg-mesh-sculpt.c (strokes and undo),
 * lrg-sculpt-brush.c (what one dab does), lrg-mesh-sculpt-mask.c (masks,
 * face sets, saving) and the sculpt component.
 */

#pragma once

#include "lrg-mesh-sculpt.h"
#include "lrg-sculpt-core-private.h"
#include "lrg-sculpt-settings-private.h"

G_BEGIN_DECLS

/* A place where detail is put right when the stroke ends. */
typedef struct
{
	gdouble center[3];
	gdouble radius;
	gdouble longest;
	gdouble shortest;
	guint   max_vertices;
} SculptTail;

/* a detail length: cut what is longer, join what is shorter.  A cut edge
 * must not leave two that are joined at once. */
#define SCULPT_LONGEST  (1.35)
#define SCULPT_SHORTEST (0.55)

/* What a holding brush took: a point, for one symmetric side. */
typedef struct
{
	guint32 point;
	guint32 side;
	gdouble weight;
	gdouble from[3];
} SculptHeld;

/* A point of the layer brush. */
typedef struct
{
	gdouble from[3];
	gdouble normal[3];
	gdouble amount;
} SculptLayered;

struct _LrgMeshSculpt
{
	GObject            parent_instance;

	LrgSculptCore     *core;
	LrgSculptSettings *settings;

	GPtrArray         *history;         /* ScEdit */
	guint              history_at;      /* strokes that are done */
	gsize              history_size;
	gsize              undo_limit;
	guint64            n_steps;         /* made so far */

	/* the stroke in progress */
	gboolean           in_stroke;
	LrgSculptStroke   *stroke;
	LrgSculptStroke   *last_stroke;
	gboolean           has_previous;
	gfloat             previous[3];     /* centre of the last dab */
	gfloat             along[3];
	gboolean           has_set;         /* for "one-set" */
	guint32            set;
	GArray            *held;            /* SculptHeld */
	GArray            *held_axes;       /* 6 doubles a side: centre, normal */
	GArray            *layered;         /* SculptLayered */
	GHashTable        *layer_of;
	GArray            *tails;           /* SculptTail */

	/* the hand, for stroke_to() */
	gboolean           hand_down;
	gfloat             first[3];
	gfloat             hand[3];
	gfloat             pressure;
	gdouble            until_next;
	gfloat             turn_from[3];    /* where twist counts from */
	gboolean           has_turn;
	gdouble            turn;
	gdouble            turn_last;
	gfloat             turn_axis[3];
};

/* Checks every invariant of the mesh and its lists.  Exported for the tests;
 * looks at everything. */
LRG_AVAILABLE_IN_ALL
gboolean _lrg_mesh_sculpt_check (LrgMeshSculpt  *self,
                                 GError        **error);

/* Does one dab with @settings.  Between core begin and finish. */
G_GNUC_INTERNAL guint _lrg_mesh_sculpt_dab (LrgMeshSculpt      *self,
                                            LrgSculptSettings  *settings,
                                            const LrgSculptDab *dab);

/* Puts detail right where the stroke ended, and forgets its state. */
G_GNUC_INTERNAL void _lrg_mesh_sculpt_end_dabs (LrgMeshSculpt *self);

/* Whether a brush holds what it took at first. */
G_GNUC_INTERNAL gboolean _lrg_sculpt_brush_is_holding (gint brush);

/* The symmetric sides of a brush, and the 3 x 3 matrix (row by row) that
 * takes the first side to side @side. */
G_GNUC_INTERNAL guint _lrg_sculpt_settings_get_n_sides (const LrgSculptSettings *settings);
G_GNUC_INTERNAL void  _lrg_sculpt_settings_get_side (const LrgSculptSettings *settings,
                                                     guint                    side,
                                                     gdouble                 *matrix);

G_GNUC_INTERNAL LrgSculptCore * _lrg_mesh_sculpt_get_core (LrgMeshSculpt *self);

/* Starts from a core of its own (transfer full). */
G_GNUC_INTERNAL LrgMeshSculpt * _lrg_mesh_sculpt_new_for_core (LrgSculptCore *core);

/* For edits of the whole mesh: joins the stroke in progress, or makes one of
 * their own; returns whether it did.  close returns whether that one
 * changed anything. */
G_GNUC_INTERNAL gboolean _lrg_mesh_sculpt_open_edit (LrgMeshSculpt *self);
G_GNUC_INTERNAL gboolean _lrg_mesh_sculpt_close_edit (LrgMeshSculpt *self,
                                                      gboolean       alone);

G_GNUC_INTERNAL void _lrg_mesh_sculpt_take_limits (LrgMeshSculpt *self,
                                                   LrgMeshSculpt *from);

G_END_DECLS
