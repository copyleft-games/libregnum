/* lrg-editor-voxel-brush.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Headless voxel editing tools for voxel-world nodes.
 *
 * #LrgEditorVoxelBrush holds the tool state (tool, block, size, mirror
 * planes) and turns gestures into undoable edits of an #LrgVoxelWorld:
 *  - strokes: begin_stroke(), dab() per pointer sample, end_stroke(); a
 *    whole stroke is one undo step, consecutive dabs joined by lines so
 *    fast drags leave no gaps
 *  - shapes: box(), line(), sphere()
 *  - region tools: fill() (flood a connected region), extrude() (push a
 *    connected face one layer out)
 *  - eyedropper: pick()
 * Every edit is an #LrgVoxelEditBatch; its undo batch goes on the
 * editor's history, so Ctrl+Z works the same for voxels as for nodes.
 * The viewport, the IPC methods and the tests all drive the same object.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../voxel/lrg-voxel-world.h"

G_BEGIN_DECLS

/**
 * LrgEditorVoxelTool:
 * @LRG_EDITOR_VOXEL_TOOL_ADD: add a ball of the block on the face hit
 * @LRG_EDITOR_VOXEL_TOOL_REMOVE: clear a ball around the voxel hit
 * @LRG_EDITOR_VOXEL_TOOL_PAINT: recolour solid voxels in a ball
 * @LRG_EDITOR_VOXEL_TOOL_REPLACE: replace voxels of the hit voxel's id in
 *   a ball with the block
 * @LRG_EDITOR_VOXEL_TOOL_RAISE: grow a smooth surface: raise density in a
 *   ball, setting the block where it becomes solid
 * @LRG_EDITOR_VOXEL_TOOL_LOWER: shrink a smooth surface: lower density in
 *   a ball, clearing voxels that fall below the surface
 * @LRG_EDITOR_VOXEL_TOOL_BOX: two clicks: a box of the block
 * @LRG_EDITOR_VOXEL_TOOL_LINE: two clicks: a line of the block
 * @LRG_EDITOR_VOXEL_TOOL_FILL: flood the connected region of the hit id
 *   with the block
 * @LRG_EDITOR_VOXEL_TOOL_EXTRUDE: push the connected face region one
 *   layer outward
 * @LRG_EDITOR_VOXEL_TOOL_PICK: take the hit voxel's id as the block
 *
 * The brush tools.
 *
 * Since: 0.15
 */
typedef enum
{
	LRG_EDITOR_VOXEL_TOOL_ADD,
	LRG_EDITOR_VOXEL_TOOL_REMOVE,
	LRG_EDITOR_VOXEL_TOOL_PAINT,
	LRG_EDITOR_VOXEL_TOOL_REPLACE,
	LRG_EDITOR_VOXEL_TOOL_RAISE,
	LRG_EDITOR_VOXEL_TOOL_LOWER,
	LRG_EDITOR_VOXEL_TOOL_BOX,
	LRG_EDITOR_VOXEL_TOOL_LINE,
	LRG_EDITOR_VOXEL_TOOL_FILL,
	LRG_EDITOR_VOXEL_TOOL_EXTRUDE,
	LRG_EDITOR_VOXEL_TOOL_PICK
} LrgEditorVoxelTool;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_voxel_tool_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_VOXEL_TOOL (lrg_editor_voxel_tool_get_type ())

/**
 * LrgEditorVoxelMirror:
 * @LRG_EDITOR_VOXEL_MIRROR_NONE: no mirroring
 * @LRG_EDITOR_VOXEL_MIRROR_X: also edit across the plane x = origin
 * @LRG_EDITOR_VOXEL_MIRROR_Y: also edit across the plane y = origin
 * @LRG_EDITOR_VOXEL_MIRROR_Z: also edit across the plane z = origin
 *
 * Mirror planes (combine them for 2, 4 or 8 copies). A cell c mirrors to
 * 2 * origin - c on each chosen axis.
 *
 * Since: 0.15
 */
typedef enum
{
	LRG_EDITOR_VOXEL_MIRROR_NONE = 0,
	LRG_EDITOR_VOXEL_MIRROR_X = 1 << 0,
	LRG_EDITOR_VOXEL_MIRROR_Y = 1 << 1,
	LRG_EDITOR_VOXEL_MIRROR_Z = 1 << 2
} LrgEditorVoxelMirror;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_voxel_mirror_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_VOXEL_MIRROR (lrg_editor_voxel_mirror_get_type ())

#define LRG_TYPE_EDITOR_VOXEL_BRUSH (lrg_editor_voxel_brush_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorVoxelBrush, lrg_editor_voxel_brush, LRG, EDITOR_VOXEL_BRUSH, GObject)

/**
 * lrg_editor_voxel_brush_new:
 * @editor: (nullable): the editor whose history records the edits, or
 *   %NULL to edit without undo (tools, tests)
 * @world: (nullable): the world to edit
 *
 * Creates a brush: the add tool, block 1, size 0 (one voxel), no mirror.
 *
 * Returns: (transfer full): a new #LrgEditorVoxelBrush
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgEditorVoxelBrush *
lrg_editor_voxel_brush_new (LrgEditor     *editor,
                            LrgVoxelWorld *world);

/**
 * lrg_editor_voxel_brush_get_world:
 * @self: an #LrgEditorVoxelBrush
 *
 * Returns: (transfer none) (nullable): the world edited
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorld *
lrg_editor_voxel_brush_get_world (LrgEditorVoxelBrush *self);

/**
 * lrg_editor_voxel_brush_set_world:
 * @self: an #LrgEditorVoxelBrush
 * @world: (nullable): the world to edit
 *
 * Switches worlds (ending any stroke).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_editor_voxel_brush_set_world (LrgEditorVoxelBrush *self,
                                  LrgVoxelWorld       *world);

/**
 * lrg_editor_voxel_brush_get_tool:
 * @self: an #LrgEditorVoxelBrush
 *
 * Returns: the tool
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgEditorVoxelTool
lrg_editor_voxel_brush_get_tool (LrgEditorVoxelBrush *self);

/**
 * lrg_editor_voxel_brush_set_tool:
 * @self: an #LrgEditorVoxelBrush
 * @tool: the tool
 *
 * Picks a tool (forgetting a pending first click of box or line).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_editor_voxel_brush_set_tool (LrgEditorVoxelBrush *self,
                                 LrgEditorVoxelTool   tool);

/**
 * lrg_editor_voxel_brush_get_block:
 * @self: an #LrgEditorVoxelBrush
 *
 * Returns: the block id tools write
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_editor_voxel_brush_get_block (LrgEditorVoxelBrush *self);

/**
 * lrg_editor_voxel_brush_set_block:
 * @self: an #LrgEditorVoxelBrush
 * @block: a block id (not air)
 *
 * Sets the block tools write.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_editor_voxel_brush_set_block (LrgEditorVoxelBrush *self,
                                  guint16              block);

/**
 * lrg_editor_voxel_brush_get_size:
 * @self: an #LrgEditorVoxelBrush
 *
 * Returns: the brush radius in voxels (0 is one voxel)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_editor_voxel_brush_get_size (LrgEditorVoxelBrush *self);

/**
 * lrg_editor_voxel_brush_set_size:
 * @self: an #LrgEditorVoxelBrush
 * @size: the brush radius in voxels (0..32)
 *
 * Sets the size of the ball tools paint.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_editor_voxel_brush_set_size (LrgEditorVoxelBrush *self,
                                 guint                size);

/**
 * lrg_editor_voxel_brush_get_mirror:
 * @self: an #LrgEditorVoxelBrush
 *
 * Returns: the mirror planes
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgEditorVoxelMirror
lrg_editor_voxel_brush_get_mirror (LrgEditorVoxelBrush *self);

/**
 * lrg_editor_voxel_brush_set_mirror:
 * @self: an #LrgEditorVoxelBrush
 * @mirror: the mirror planes
 * @origin: (array fixed-size=3) (nullable): the cell the planes pass
 *   through, %NULL to keep it (default 0, 0, 0)
 *
 * Mirrors every edit across the chosen planes.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_editor_voxel_brush_set_mirror (LrgEditorVoxelBrush  *self,
                                   LrgEditorVoxelMirror  mirror,
                                   const gint           *origin);

/**
 * lrg_editor_voxel_brush_begin_stroke:
 * @self: an #LrgEditorVoxelBrush
 *
 * Starts a stroke of the ball tools (add, remove, paint, replace, raise,
 * lower). Other tools edit at once and need no stroke.
 *
 * Returns: %FALSE without a world or while a stroke runs
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_editor_voxel_brush_begin_stroke (LrgEditorVoxelBrush *self);

/**
 * lrg_editor_voxel_brush_dab:
 * @self: an #LrgEditorVoxelBrush
 * @hit: (array fixed-size=3): the voxel under the pointer (from a ray cast)
 * @face: the face the ray entered (add builds on its side), or
 *   %LRG_VOXEL_FACE_NONE
 *
 * Applies the current tool at a cell. Inside a stroke, the cells between
 * the previous dab and this one are dabbed too; outside a stroke a dab is
 * one undo step of its own. Box and line take two dabs (the first marks
 * the corner); fill, extrude and pick act on one.
 *
 * Returns: the number of voxels changed
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_editor_voxel_brush_dab (LrgEditorVoxelBrush *self,
                            const gint          *hit,
                            LrgVoxelFace         face);

/**
 * lrg_editor_voxel_brush_end_stroke:
 * @self: an #LrgEditorVoxelBrush
 *
 * Ends a stroke: everything it changed becomes one undo step labelled
 * after the tool.
 *
 * Returns: the voxels the stroke changed
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_editor_voxel_brush_end_stroke (LrgEditorVoxelBrush *self);

/**
 * lrg_editor_voxel_brush_is_stroking:
 * @self: an #LrgEditorVoxelBrush
 *
 * Returns: whether a stroke runs
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_editor_voxel_brush_is_stroking (LrgEditorVoxelBrush *self);

/**
 * lrg_editor_voxel_brush_get_anchor:
 * @self: an #LrgEditorVoxelBrush
 * @out_cell: (out caller-allocates) (array fixed-size=3) (optional): the
 *   first corner
 *
 * Returns: whether box or line waits for its second click
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_editor_voxel_brush_get_anchor (LrgEditorVoxelBrush *self,
                                   gint                *out_cell);

/**
 * lrg_editor_voxel_brush_box:
 * @self: an #LrgEditorVoxelBrush
 * @a: (array fixed-size=3): a corner cell
 * @b: (array fixed-size=3): the opposite corner (inclusive)
 * @id: the id to write (0 clears)
 *
 * Fills a box (at most 256 cells on an edge), mirrored; one undo step.
 *
 * Returns: the voxels changed
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_editor_voxel_brush_box (LrgEditorVoxelBrush *self,
                            const gint          *a,
                            const gint          *b,
                            guint16              id);

/**
 * lrg_editor_voxel_brush_line:
 * @self: an #LrgEditorVoxelBrush
 * @a: (array fixed-size=3): one end
 * @b: (array fixed-size=3): the other end
 * @id: the id to write (0 clears)
 *
 * Draws a 6-connected line, mirrored; one undo step.
 *
 * Returns: the voxels changed
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_editor_voxel_brush_line (LrgEditorVoxelBrush *self,
                             const gint          *a,
                             const gint          *b,
                             guint16              id);

/**
 * lrg_editor_voxel_brush_sphere:
 * @self: an #LrgEditorVoxelBrush
 * @center: (array fixed-size=3): the centre cell
 * @radius: the radius in voxels
 * @id: the id to write (0 clears)
 *
 * Fills a ball, mirrored; one undo step.
 *
 * Returns: the voxels changed
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_editor_voxel_brush_sphere (LrgEditorVoxelBrush *self,
                               const gint          *center,
                               guint                radius,
                               guint16              id);

/**
 * lrg_editor_voxel_brush_fill:
 * @self: an #LrgEditorVoxelBrush
 * @seed: (array fixed-size=3): a cell of the region
 * @max_cells: the most cells to change (0 for 65536)
 *
 * Replaces the 6-connected region of the seed's id (air included: fill
 * a hollow) with the block, stopping at @max_cells; one undo step.
 *
 * Returns: the voxels changed
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_editor_voxel_brush_fill (LrgEditorVoxelBrush *self,
                             const gint          *seed,
                             guint                max_cells);

/**
 * lrg_editor_voxel_brush_extrude:
 * @self: an #LrgEditorVoxelBrush
 * @seed: (array fixed-size=3): a solid cell of the face region
 * @face: the face to push out
 * @max_cells: the most cells to change (0 for 65536)
 *
 * Takes the connected cells of the seed's id whose @face looks onto air
 * (across that face's plane) and fills the air in front of each with
 * their own id: a wall grows one voxel thicker; one undo step.
 *
 * Returns: the voxels changed
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_editor_voxel_brush_extrude (LrgEditorVoxelBrush *self,
                                const gint          *seed,
                                LrgVoxelFace         face,
                                guint                max_cells);

/**
 * lrg_editor_voxel_brush_pick:
 * @self: an #LrgEditorVoxelBrush
 * @cell: (array fixed-size=3): a cell
 *
 * Takes a solid cell's id as the block.
 *
 * Returns: the id picked, 0 for air (the block is kept)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_editor_voxel_brush_pick (LrgEditorVoxelBrush *self,
                             const gint          *cell);

/**
 * lrg_editor_voxel_brush_set_hover:
 * @self: an #LrgEditorVoxelBrush
 * @cell: (array fixed-size=3) (nullable): the voxel under the pointer, or
 *   %NULL when the pointer is off the world
 * @face: the face the pointer is over
 *
 * Records where the pointer is, for the viewport's cursor box (the
 * viewport sets it, the scene renderer draws it).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_editor_voxel_brush_set_hover (LrgEditorVoxelBrush *self,
                                  const gint          *cell,
                                  LrgVoxelFace         face);

/**
 * lrg_editor_voxel_brush_get_hover:
 * @self: an #LrgEditorVoxelBrush
 * @out_cell: (out caller-allocates) (array fixed-size=3) (optional): the
 *   cell the current tool would act on (in front of the face for add,
 *   raise, box and line; the voxel itself otherwise)
 * @out_face: (out) (optional): the face
 *
 * Returns: whether the pointer is over the world
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_editor_voxel_brush_get_hover (LrgEditorVoxelBrush *self,
                                  gint                *out_cell,
                                  LrgVoxelFace        *out_face);

G_END_DECLS
