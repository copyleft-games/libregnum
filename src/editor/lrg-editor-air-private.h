/* lrg-editor-air-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The air of a level in the editor, without any window: what the Air panel, the
 * inspector, the Create menu and the air.* methods share.  Everything that
 * changes the level is one undo step.
 */

#pragma once

#include "lrg-editor.h"
#include "../air/lrg-air-report.h"
#include "../debug/lrg-debug-draw.h"
#include "../level/lrg-component-desc.h"
#include "../level/lrg-node.h"

G_BEGIN_DECLS

/* ----- Things to add ----- */

typedef struct
{
	const gchar *id;             /* "air-gun"; "-" between groups */
	const gchar *label;
	const gchar *name;           /* of the node */
	const gchar *tooltip;
} EditorAirItem;

G_GNUC_INTERNAL const EditorAirItem * editor_air_items  (guint *out_n);

G_GNUC_INTERNAL gboolean   editor_air_has_item (const gchar *id);
/* Adds one with defaults that work, at @at in the level (or in @parent). */
G_GNUC_INTERNAL LrgNode *  editor_air_create (LrgEditor    *editor,
                                              const gchar  *id,
                                              const gfloat *at,
                                              LrgNode      *parent);

/* A node that is in no level yet.  @components: "type:a=b;c=d|type:..."; @box: a cube, or
 * with [1] < 0 a cylinder of radius [0] and height [2]; [0] of 0 for nothing to see. */
G_GNUC_INTERNAL LrgNode *  editor_air_make_node (const gchar  *name,
                                                 const gchar  *components,
                                                 const gfloat *box,
                                                 const gfloat *color);

/* ----- Properties ----- */

typedef struct
{
	const gchar *type;
	const gchar *property;
	const gchar *label;          /* with its unit */
	const gchar *group;
	const gchar *hint;           /* of the property grid; nullable */
} EditorAirField;

/* Whether a component belongs to air and liquids. */
G_GNUC_INTERNAL gboolean   editor_air_is_type     (const gchar *type);
/* NULL for what is no part of the air. */
G_GNUC_INTERNAL const EditorAirField * editor_air_field (const gchar *type,
                                                         const gchar *property);
/* The materials and so on that a property can have: NULL for no list. */
G_GNUC_INTERNAL gchar *    editor_air_field_hint  (const EditorAirField *field);

typedef struct
{
	const gchar *type;
	const gchar *name;
	const gchar *values;         /* "size-x=1;size-y=2" */
} EditorAirPreset;

/* The presets of a component type, one after the other. */
G_GNUC_INTERNAL const EditorAirPreset * editor_air_presets (const gchar *type,
                                                            guint       *out_n);
G_GNUC_INTERNAL gboolean   editor_air_apply_preset (LrgEditor             *editor,
                                                    LrgNode               *node,
                                                    guint                  component,
                                                    const EditorAirPreset *preset);

/* What a component has, or its default. */
G_GNUC_INTERNAL gdouble    editor_air_number (LrgComponentDesc *desc,
                                              const gchar      *property);
/* A text of a component, or the nick of an enum. */
G_GNUC_INTERNAL const gchar * editor_air_word (LrgComponentDesc *desc,
                                               const gchar      *property,
                                               const gchar      *otherwise);

/* ----- Looking at a level ----- */

/* A copy of the level without scripts, to make a world of; @out_dir is the
 * @base_dir for lrg_level_instantiate_3d_with_base_dir(). */
G_GNUC_INTERNAL LrgLevel *     editor_air_copy_level (LrgEditor    *editor,
                                                      const gchar  *project_dir,
                                                      gchar       **out_dir,
                                                      GError      **error);

/* What makes a level breathe: an air3d of @quality around all of it, unless it
 * has one, and the material of each thing written down.  @out_named and
 * @out_plain: how many a name said, and how many nothing did.  One undo step.
 * @changed: the level was changed since @report was made; a material that somebody
 * chose meanwhile stays. */
G_GNUC_INTERNAL gboolean       editor_air_breathe (LrgEditor    *editor,
                                                   LrgAirReport *report,
                                                   const gchar  *quality,
                                                   gboolean      changed,
                                                   guint        *out_named,
                                                   guint        *out_plain);

/* Gives the node its surface, or changes the one it has. */
G_GNUC_INTERNAL gboolean       editor_air_set_material (LrgEditor   *editor,
                                                        LrgNode     *node,
                                                        const gchar *material);

/* ----- In the viewport ----- */

/* Whether a node has a part of the air on it. */
G_GNUC_INTERNAL gboolean       editor_air_is_part (LrgNode *node);
G_GNUC_INTERNAL void           editor_air_draw_node (LrgNode      *node,
                                                     LrgDebugDraw *draw,
                                                     gboolean      selected);

typedef struct
{
	guint        component;
	const gchar *property;
	gfloat       at[3];
	gfloat       from[3];        /* the property is @factor times the way from here */
	gfloat       axis[3];
	gfloat       factor;
} EditorAirHandle;

/* The handles of a node: a new array of EditorAirHandle. */
G_GNUC_INTERNAL GArray *       editor_air_handles (LrgNode *node);

G_END_DECLS
