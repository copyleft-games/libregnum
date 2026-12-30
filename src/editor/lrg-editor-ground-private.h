/* lrg-editor-ground-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ground that gives in the editor, without any window: what the Ground panel, the viewport,
 * the Create menu and the ground.* methods share.
 *
 * The editor keeps the ground of the level as the game would make it: the first ground3d
 * with its beds and its terrain, in a world of its own that never steps.  A stroke works on
 * it, and what it left becomes a #LrgGroundShape, which is one undo step and is written
 * beside the level when that is saved.
 */

#pragma once

#include "lrg-editor.h"
#include "lrg-editor-air-private.h"
#include "../ground/lrg-ground-component.h"
#include "../ground/lrg-ground-shape.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

#define EDITOR_GROUND_TYPE  "ground3d"
#define EDITOR_GROUND_PATCH "ground-patch3d"

/* ----- Things to add ----- */

typedef struct
{
	const gchar *id;             /* NULL between groups */
	const gchar *label;
	const gchar *what;
} EditorGroundItem;

G_GNUC_INTERNAL const EditorGroundItem * editor_ground_items    (guint *out_n);
G_GNUC_INTERNAL gboolean                 editor_ground_has_item (const gchar *id);
/* Adds one.  Ground follows the terrain of the level when there is one below it. */
G_GNUC_INTERNAL LrgNode *                editor_ground_create   (LrgEditor    *editor,
                                                                 const gchar  *id,
                                                                 const gfloat *at,
                                                                 LrgNode      *parent);

G_GNUC_INTERNAL gboolean                editor_ground_is_type (const gchar *type);
G_GNUC_INTERNAL const EditorAirField *  editor_ground_field   (const gchar *type,
                                                               const gchar *property);
G_GNUC_INTERNAL const EditorAirPreset * editor_ground_presets (const gchar *type,
                                                               guint       *out_n);
G_GNUC_INTERNAL const gchar *           editor_ground_soil_name (guint soil);

/* ----- The ground of the level ----- */

/* The node with the ground3d that the game takes: the first one.  NULL: there is none. */
G_GNUC_INTERNAL LrgNode *   editor_ground_node     (LrgEditor *editor);
/* All nodes with a component of @type: (transfer container) */
G_GNUC_INTERNAL GPtrArray * editor_ground_find_all (LrgEditor   *editor,
                                                    const gchar *type);

/* Where terrains of the level find their files; NULL: beside the level */
G_GNUC_INTERNAL void                 editor_ground_set_resolver  (LrgEditor          *editor,
                                                                  LrgWorld3DRenderer *resolver);
/* The ground as it is now, made anew when the level has changed.  NULL: there is none. */
G_GNUC_INTERNAL LrgGroundComponent * editor_ground_get_component (LrgEditor *editor);
G_GNUC_INTERNAL LrgGround *          editor_ground_get           (LrgEditor *editor);
/* Whether a terrain below it was changed a moment ago: it is made anew when that rests */
G_GNUC_INTERNAL gboolean             editor_ground_is_waiting    (LrgEditor *editor);
/* Another number whenever it has to be drawn again */
G_GNUC_INTERNAL guint                editor_ground_get_revision  (LrgEditor *editor);
/* Why it cannot be shaped, or NULL */
G_GNUC_INTERNAL const gchar *        editor_ground_get_trouble   (LrgEditor *editor);
/* Where a ray first meets the ground within its area */
G_GNUC_INTERNAL gboolean             editor_ground_pick          (LrgEditor    *editor,
                                                                  const gfloat *origin,
                                                                  const gfloat *direction,
                                                                  gdouble      *out);

/* ----- What it is shaped by ----- */

/* Its shape (NULL: none), the name that its `shaped` says, and whether that is still to be
 * written.  @out_bytes: what its file takes. */
G_GNUC_INTERNAL LrgGroundShape * editor_ground_get_shape (LrgEditor    *editor,
                                                          const gchar **out_name,
                                                          gboolean     *out_unsaved,
                                                          gsize        *out_bytes);
/* Takes all that was shaped away, with undo.  FALSE: nothing was */
G_GNUC_INTERNAL gboolean editor_ground_clear_shape (LrgEditor *editor);

/* Called by lrg_editor_save_level() before the level is written to @path: writes the shape
 * beside it.  FALSE: it could not, and the level is not to be written either. */
G_GNUC_INTERNAL gboolean editor_ground_save      (LrgEditor    *editor,
                                                  const gchar  *path,
                                                  GError      **error);
/* Called by the play session: the level plays with what is not saved yet. */
G_GNUC_INTERNAL void     editor_ground_give_play (LrgEditor  *editor,
                                                  LrgWorld3D *world);

/* ----- Strokes ----- */

typedef struct
{
	guint   columns;             /* that are another now */
	guint   dabs;
	gdouble added[LRG_GROUND_SOILS];     /* kg */
	gdouble taken[LRG_GROUND_SOILS];
	gboolean rests;              /* whether nothing slides any more */
} EditorGroundStroke;

/* What is dry run is dropped first. */
G_GNUC_INTERNAL gboolean editor_ground_begin_stroke (LrgEditor             *editor,
                                                     const LrgGroundBrush  *brush,
                                                     GError               **error);
G_GNUC_INTERNAL gboolean editor_ground_is_stroking  (LrgEditor *editor);
/* From where the last dab was to there, one every quarter of the radius; one at least when
 * @always. */
G_GNUC_INTERNAL guint    editor_ground_stroke_to    (LrgEditor *editor,
                                                     gdouble    x,
                                                     gdouble    z,
                                                     gboolean   always);
/* Lets it slide for a while.  Returns whether it still does. */
G_GNUC_INTERNAL gboolean editor_ground_stroke_step  (LrgEditor *editor,
                                                     gdouble    seconds);
/* @keep: as one undo step; else it is as it was before.  @settles: until it rests.
 * @out: nullable.  FALSE without an error: nothing is another now */
G_GNUC_INTERNAL gboolean editor_ground_end_stroke   (LrgEditor          *editor,
                                                     gboolean            keep,
                                                     gboolean            settles,
                                                     EditorGroundStroke *out,
                                                     GError            **error);

/* ----- What lies somewhere ----- */

typedef struct
{
	gdouble        at[2];
	gdouble        height;
	gdouble        floor;
	guint          n;
	LrgGroundLayer layers[LRG_GROUND_LAYERS];    /* the lowest first */
	gdouble        bears;        /* Pa by which a plate of 0.3 m goes in by 25 mm; 0: firm */
	gdouble        foot;         /* m that somebody of 75 kg sinks on one foot */
	gdouble        wheel;        /* m that a wheel of a car sinks, 3.5 kN at 2 bar */
	gboolean       shaped;       /* whether it is another than its component says */
} EditorGroundProbe;

G_GNUC_INTERNAL gboolean editor_ground_probe (LrgEditor         *editor,
                                              gdouble            x,
                                              gdouble            z,
                                              EditorGroundProbe *out);

typedef struct
{
	gdouble  area;               /* m2 */
	guint64  columns;            /* of all of it */
	guint    tiles;              /* that take room now */
	gsize    tile_bytes;         /* that one takes */
	guint    shaped;             /* columns */
	gsize    file_bytes;
	gdouble  before[LRG_GROUND_SOILS];   /* kg in what was shaped, by the component */
	gdouble  now[LRG_GROUND_SOILS];
	gboolean balances;
} EditorGroundCost;

G_GNUC_INTERNAL gboolean editor_ground_weigh (LrgEditor        *editor,
                                              EditorGroundCost *out);

/* ----- Dry runs: seen, and dropped ----- */

typedef struct
{
	gdouble  deepest;            /* m below what was there */
	gdouble  highest;            /* m over it */
	gdouble  width;              /* m, of all that went down */
	gdouble  length;
	gdouble  gone;               /* m3 */
	gdouble  risen;
	gboolean rests;
} EditorGroundTrial;

/* @buried: m below the surface.  @settles: until all has come down; else editor_ground_try_step() */
G_GNUC_INTERNAL gboolean editor_ground_try_charge (LrgEditor          *editor,
                                                   gdouble             x,
                                                   gdouble             z,
                                                   gdouble             charge,
                                                   gdouble             buried,
                                                   gboolean            settles,
                                                   GError            **error);
/* A wheel with @load (N), @width (m) and @pressure (Pa) rolls from one place to the other,
 * @passes times */
G_GNUC_INTERNAL gboolean editor_ground_try_wheel  (LrgEditor          *editor,
                                                   const gdouble      *from,
                                                   const gdouble      *to,
                                                   gdouble             load,
                                                   gdouble             width,
                                                   gdouble             pressure,
                                                   guint               passes,
                                                   gboolean            settles,
                                                   GError            **error);
G_GNUC_INTERNAL gboolean editor_ground_is_tried   (LrgEditor *editor);
/* Whether anything still flies or slides */
G_GNUC_INTERNAL gboolean editor_ground_try_step   (LrgEditor *editor,
                                                   gdouble    seconds);
G_GNUC_INTERNAL void     editor_ground_measure    (LrgEditor         *editor,
                                                   EditorGroundTrial *out);
/* It is as before to the last bit. */
G_GNUC_INTERNAL void     editor_ground_drop       (LrgEditor *editor);

/* ----- What will not work ----- */

typedef enum
{
	EDITOR_GROUND_INFO,
	EDITOR_GROUND_WARNING,
	EDITOR_GROUND_ERROR
} EditorGroundWeight;

typedef struct
{
	EditorGroundWeight weight;
	const gchar       *kind;
	gchar             *text;
	gchar              guid[64];
} EditorGroundFinding;

/* The worst first.  Returns: (transfer full) (element-type EditorGroundFinding) */
G_GNUC_INTERNAL GArray * editor_ground_check (LrgEditor   *editor,
                                              const gchar *project_dir);

G_END_DECLS
