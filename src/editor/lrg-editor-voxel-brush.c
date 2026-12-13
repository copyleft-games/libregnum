/* lrg-editor-voxel-brush.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The voxel brush. Every tool builds an LrgVoxelEditBatch and applies
 * it; the applied batches and the undo batches they return make one
 * history entry. History entries are set-property commands on a private
 * VoxelUndo object whose "applied" property replays the forward batches
 * (TRUE) or the undo batches in reverse (FALSE), the same scheme the
 * terrain tools use for data that does not live in the level.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-voxel-brush.h"
#include "lrg-editor.h"
#include "lrg-editor-command.h"
#include "../voxel/lrg-voxel-edit-batch.h"
#include "../voxel/lrg-voxel-chunk.h"

#define DEFAULT_MAX_CELLS (65536u)

G_DEFINE_ENUM_TYPE (LrgEditorVoxelTool, lrg_editor_voxel_tool,
	G_DEFINE_ENUM_VALUE (LRG_EDITOR_VOXEL_TOOL_ADD, "add"),
	G_DEFINE_ENUM_VALUE (LRG_EDITOR_VOXEL_TOOL_REMOVE, "remove"),
	G_DEFINE_ENUM_VALUE (LRG_EDITOR_VOXEL_TOOL_PAINT, "paint"),
	G_DEFINE_ENUM_VALUE (LRG_EDITOR_VOXEL_TOOL_REPLACE, "replace"),
	G_DEFINE_ENUM_VALUE (LRG_EDITOR_VOXEL_TOOL_RAISE, "raise"),
	G_DEFINE_ENUM_VALUE (LRG_EDITOR_VOXEL_TOOL_LOWER, "lower"),
	G_DEFINE_ENUM_VALUE (LRG_EDITOR_VOXEL_TOOL_BOX, "box"),
	G_DEFINE_ENUM_VALUE (LRG_EDITOR_VOXEL_TOOL_LINE, "line"),
	G_DEFINE_ENUM_VALUE (LRG_EDITOR_VOXEL_TOOL_FILL, "fill"),
	G_DEFINE_ENUM_VALUE (LRG_EDITOR_VOXEL_TOOL_EXTRUDE, "extrude"),
	G_DEFINE_ENUM_VALUE (LRG_EDITOR_VOXEL_TOOL_PICK, "pick"))

G_DEFINE_FLAGS_TYPE (LrgEditorVoxelMirror, lrg_editor_voxel_mirror,
	G_DEFINE_ENUM_VALUE (LRG_EDITOR_VOXEL_MIRROR_NONE, "none"),
	G_DEFINE_ENUM_VALUE (LRG_EDITOR_VOXEL_MIRROR_X, "x"),
	G_DEFINE_ENUM_VALUE (LRG_EDITOR_VOXEL_MIRROR_Y, "y"),
	G_DEFINE_ENUM_VALUE (LRG_EDITOR_VOXEL_MIRROR_Z, "z"))

/* ==========================================================================
 * VoxelUndo: one history entry
 * ========================================================================== */

#define VOXEL_TYPE_UNDO (voxel_undo_get_type ())
G_DECLARE_FINAL_TYPE (VoxelUndo, voxel_undo, VOXEL, UNDO, GObject)

struct _VoxelUndo
{
	GObject        parent_instance;
	LrgVoxelWorld *world;
	GPtrArray     *forward;   /* the batches as applied */
	GPtrArray     *backward;  /* their undo batches, same order */
	gboolean       applied;
};

G_DEFINE_FINAL_TYPE (VoxelUndo, voxel_undo, G_TYPE_OBJECT)

static void
voxel_undo_set_property (GObject      *object,
                         guint         prop_id,
                         const GValue *value,
                         GParamSpec   *pspec)
{
	VoxelUndo *self = VOXEL_UNDO (object);
	gboolean   want;
	guint      i;

	if (prop_id != 1)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	want = g_value_get_boolean (value);
	if (want == self->applied || self->world == NULL)
	{
		self->applied = want;
		return;
	}
	/* redo replays forward; undo replays the inverses newest first */
	if (want)
		for (i = 0; i < self->forward->len; i++)
		{
			g_autoptr(LrgVoxelEditBatch) ignored = lrg_voxel_edit_batch_apply (g_ptr_array_index (self->forward, i),
			                                                                   self->world);
		}
	else
		for (i = self->backward->len; i > 0; i--)
		{
			g_autoptr(LrgVoxelEditBatch) ignored = lrg_voxel_edit_batch_apply (g_ptr_array_index (self->backward, i - 1),
			                                                                   self->world);
		}
	self->applied = want;
}

static void
voxel_undo_get_property (GObject    *object,
                         guint       prop_id,
                         GValue     *value,
                         GParamSpec *pspec)
{
	if (prop_id != 1)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	g_value_set_boolean (value, VOXEL_UNDO (object)->applied);
}

static void
voxel_undo_finalize (GObject *object)
{
	VoxelUndo *self = VOXEL_UNDO (object);

	g_clear_object (&self->world);
	g_ptr_array_unref (self->forward);
	g_ptr_array_unref (self->backward);
	G_OBJECT_CLASS (voxel_undo_parent_class)->finalize (object);
}

static void
voxel_undo_class_init (VoxelUndoClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->set_property = voxel_undo_set_property;
	object_class->get_property = voxel_undo_get_property;
	object_class->finalize = voxel_undo_finalize;
	g_object_class_install_property (object_class, 1,
	                                 g_param_spec_boolean ("applied", NULL, NULL, TRUE,
	                                                       G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
}

static void
voxel_undo_init (VoxelUndo *self)
{
	self->applied = TRUE;
	self->forward = g_ptr_array_new_with_free_func (g_object_unref);
	self->backward = g_ptr_array_new_with_free_func (g_object_unref);
}

/* ==========================================================================
 * The brush
 * ========================================================================== */

struct _LrgEditorVoxelBrush
{
	GObject               parent_instance;

	LrgEditor            *editor;      /* weak */
	LrgVoxelWorld        *world;
	LrgEditorVoxelTool    tool;
	guint16               block;
	guint                 size;
	LrgEditorVoxelMirror  mirror;
	gint                  origin[3];

	/* a stroke: the batches applied so far and the last dab's target */
	gboolean              stroking;
	GPtrArray            *forward;
	GPtrArray            *backward;
	gint                  last[3];
	gboolean              has_last;

	/* box and line: the first click */
	gboolean              has_anchor;
	gint                  anchor[3];

	/* the viewport pointer */
	gboolean              has_hover;
	gint                  hover[3];
	LrgVoxelFace          hover_face;
};

G_DEFINE_FINAL_TYPE (LrgEditorVoxelBrush, lrg_editor_voxel_brush, G_TYPE_OBJECT)

static void
lrg_editor_voxel_brush_finalize (GObject *object)
{
	LrgEditorVoxelBrush *self = LRG_EDITOR_VOXEL_BRUSH (object);

	if (self->editor != NULL)
		g_object_remove_weak_pointer (G_OBJECT (self->editor), (gpointer *) &self->editor);
	g_clear_object (&self->world);
	g_clear_pointer (&self->forward, g_ptr_array_unref);
	g_clear_pointer (&self->backward, g_ptr_array_unref);
	G_OBJECT_CLASS (lrg_editor_voxel_brush_parent_class)->finalize (object);
}

static void
lrg_editor_voxel_brush_class_init (LrgEditorVoxelBrushClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_voxel_brush_finalize;
}

static void
lrg_editor_voxel_brush_init (LrgEditorVoxelBrush *self)
{
	self->tool = LRG_EDITOR_VOXEL_TOOL_ADD;
	self->block = 1;
}

LrgEditorVoxelBrush *
lrg_editor_voxel_brush_new (LrgEditor     *editor,
                            LrgVoxelWorld *world)
{
	LrgEditorVoxelBrush *self;

	g_return_val_if_fail (editor == NULL || LRG_IS_EDITOR (editor), NULL);
	g_return_val_if_fail (world == NULL || LRG_IS_VOXEL_WORLD (world), NULL);

	self = g_object_new (LRG_TYPE_EDITOR_VOXEL_BRUSH, NULL);
	self->editor = editor;
	if (editor != NULL)
		g_object_add_weak_pointer (G_OBJECT (editor), (gpointer *) &self->editor);
	if (world != NULL)
		self->world = g_object_ref (world);
	return self;
}

LrgVoxelWorld *
lrg_editor_voxel_brush_get_world (LrgEditorVoxelBrush *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), NULL);
	return self->world;
}

void
lrg_editor_voxel_brush_set_world (LrgEditorVoxelBrush *self,
                                  LrgVoxelWorld       *world)
{
	g_return_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self));
	g_return_if_fail (world == NULL || LRG_IS_VOXEL_WORLD (world));

	if (self->world == world)
		return;
	if (self->stroking)
		lrg_editor_voxel_brush_end_stroke (self);
	self->has_anchor = FALSE;
	g_set_object (&self->world, world);
}

LrgEditorVoxelTool
lrg_editor_voxel_brush_get_tool (LrgEditorVoxelBrush *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), LRG_EDITOR_VOXEL_TOOL_ADD);
	return self->tool;
}

void
lrg_editor_voxel_brush_set_tool (LrgEditorVoxelBrush *self,
                                 LrgEditorVoxelTool   tool)
{
	g_return_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self));
	g_return_if_fail (tool <= LRG_EDITOR_VOXEL_TOOL_PICK);
	self->tool = tool;
	self->has_anchor = FALSE;
}

guint16
lrg_editor_voxel_brush_get_block (LrgEditorVoxelBrush *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), 0);
	return self->block;
}

void
lrg_editor_voxel_brush_set_block (LrgEditorVoxelBrush *self,
                                  guint16              block)
{
	g_return_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self));
	g_return_if_fail (block != LRG_VOXEL_AIR);
	self->block = block;
}

guint
lrg_editor_voxel_brush_get_size (LrgEditorVoxelBrush *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), 0);
	return self->size;
}

void
lrg_editor_voxel_brush_set_size (LrgEditorVoxelBrush *self,
                                 guint                size)
{
	g_return_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self));
	self->size = MIN (size, 32u);
}

LrgEditorVoxelMirror
lrg_editor_voxel_brush_get_mirror (LrgEditorVoxelBrush *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), LRG_EDITOR_VOXEL_MIRROR_NONE);
	return self->mirror;
}

void
lrg_editor_voxel_brush_set_mirror (LrgEditorVoxelBrush  *self,
                                   LrgEditorVoxelMirror  mirror,
                                   const gint           *origin)
{
	g_return_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self));
	self->mirror = mirror & (LRG_EDITOR_VOXEL_MIRROR_X | LRG_EDITOR_VOXEL_MIRROR_Y | LRG_EDITOR_VOXEL_MIRROR_Z);
	if (origin != NULL)
		memcpy (self->origin, origin, sizeof self->origin);
}

/* ==========================================================================
 * Applying and recording
 * ========================================================================== */

/* tool_label:
 * The history label of the current tool. */
static const gchar *
tool_label (LrgEditorVoxelTool tool)
{
	static const gchar *const labels[] = {
		"Add Voxels", "Remove Voxels", "Paint Voxels", "Replace Voxels", "Raise Voxels", "Lower Voxels",
		"Voxel Box", "Voxel Line", "Voxel Fill", "Extrude Voxels", "Pick Voxel"
	};

	return labels[MIN ((guint) tool, G_N_ELEMENTS (labels) - 1)];
}

/* record:
 * One history step from applied batches (nothing when unchanged or
 * without an editor). Returns the voxels changed. */
static guint
record (LrgEditorVoxelBrush *self,
        GPtrArray           *forward,
        GPtrArray           *backward,
        const gchar         *label)
{
	guint changed = 0;
	guint i;

	for (i = 0; i < backward->len; i++)
		changed += lrg_voxel_edit_batch_get_count (g_ptr_array_index (backward, i));
	if (changed == 0 || self->editor == NULL)
		return changed;
	{
		g_autoptr(VoxelUndo) undo = g_object_new (VOXEL_TYPE_UNDO, NULL);
		g_auto(GValue)       before = G_VALUE_INIT;
		g_auto(GValue)       after = G_VALUE_INIT;
		LrgEditorCommand    *cmd;

		undo->world = g_object_ref (self->world);
		for (i = 0; i < forward->len; i++)
			g_ptr_array_add (undo->forward, g_object_ref (g_ptr_array_index (forward, i)));
		for (i = 0; i < backward->len; i++)
			g_ptr_array_add (undo->backward, g_object_ref (g_ptr_array_index (backward, i)));
		g_value_init (&before, G_TYPE_BOOLEAN);
		g_value_set_boolean (&before, FALSE);
		g_value_init (&after, G_TYPE_BOOLEAN);
		g_value_set_boolean (&after, TRUE);
		/* executing sets "applied" TRUE: the data is already there */
		cmd = lrg_editor_command_new_set_property (G_OBJECT (undo), "applied", &before, &after);
		lrg_editor_command_set_label (cmd, label);
		lrg_editor_execute (self->editor, cmd);
	}
	return changed;
}

/* apply_batch:
 * Applies a batch into the stroke (or a one-off step). */
static guint
apply_batch (LrgEditorVoxelBrush *self,
             LrgVoxelEditBatch   *batch,
             const gchar         *label)
{
	LrgVoxelEditBatch *undo;
	guint              changed;

	if (lrg_voxel_edit_batch_get_count (batch) == 0)
		return 0;
	undo = lrg_voxel_edit_batch_apply (batch, self->world);
	changed = lrg_voxel_edit_batch_get_count (undo);
	if (self->stroking)
	{
		g_ptr_array_add (self->forward, g_object_ref (batch));
		g_ptr_array_add (self->backward, undo);
		return changed;
	}
	{
		g_autoptr(GPtrArray) fwd = g_ptr_array_new_with_free_func (g_object_unref);
		g_autoptr(GPtrArray) bwd = g_ptr_array_new_with_free_func (g_object_unref);

		g_ptr_array_add (fwd, g_object_ref (batch));
		g_ptr_array_add (bwd, undo);
		return record (self, fwd, bwd, label);
	}
}

/* mirrored:
 * The cell and its mirror images; returns how many (1..8). */
static guint
mirrored (LrgEditorVoxelBrush *self,
          const gint          *c,
          gint                 out[8][3])
{
	guint n = 1;
	guint a;

	memcpy (out[0], c, sizeof out[0]);
	for (a = 0; a < 3; a++)
	{
		guint i;
		guint k = n;

		if (!(self->mirror & (1u << a)))
			continue;
		for (i = 0; i < k; i++)
		{
			memcpy (out[n], out[i], sizeof out[n]);
			out[n][a] = 2 * self->origin[a] - out[i][a];
			/* a cell on the plane is its own image */
			if (out[n][a] != out[i][a])
				n++;
		}
	}
	return n;
}

/* ball_op:
 * Adds the current ball tool's writes around @c to @batch. */
static void
ball_op (LrgEditorVoxelBrush *self,
         LrgVoxelEditBatch   *batch,
         const gint          *c,
         guint16              hit_id)
{
	gint   r = (gint) self->size;
	gfloat rr = (gfloat) (r * r) + 0.5f;
	gint   dx;
	gint   dy;
	gint   dz;

	for (dz = -r; dz <= r; dz++)
		for (dy = -r; dy <= r; dy++)
			for (dx = -r; dx <= r; dx++)
			{
				gint    x = c[0] + dx;
				gint    y = c[1] + dy;
				gint    z = c[2] + dz;
				gfloat  d2 = (gfloat) (dx * dx + dy * dy + dz * dz);
				guint16 cur;

				if (d2 > rr)
					continue;
				cur = lrg_voxel_world_get_voxel (self->world, x, y, z);
				switch (self->tool)
				{
				case LRG_EDITOR_VOXEL_TOOL_ADD:
					if (cur == LRG_VOXEL_AIR)
						lrg_voxel_edit_batch_set (batch, x, y, z, self->block);
					break;
				case LRG_EDITOR_VOXEL_TOOL_REMOVE:
					if (cur != LRG_VOXEL_AIR)
						lrg_voxel_edit_batch_set (batch, x, y, z, LRG_VOXEL_AIR);
					break;
				case LRG_EDITOR_VOXEL_TOOL_PAINT:
					if (cur != LRG_VOXEL_AIR && cur != self->block)
						lrg_voxel_edit_batch_set (batch, x, y, z, self->block);
					break;
				case LRG_EDITOR_VOXEL_TOOL_REPLACE:
					if (cur == hit_id && cur != self->block && cur != LRG_VOXEL_AIR)
						lrg_voxel_edit_batch_set (batch, x, y, z, self->block);
					break;
				case LRG_EDITOR_VOXEL_TOOL_RAISE:
				case LRG_EDITOR_VOXEL_TOOL_LOWER:
					{
						/* density moves most at the centre, by up to 64 */
						gfloat  fall = (r > 0) ? 1.0f - sqrtf (d2) / ((gfloat) r + 1.0f) : 1.0f;
						gint    step = MAX ((gint) lrintf (64.0f * fall), 8);
						gint    dens = lrg_voxel_world_get_density (self->world, x, y, z);
						gint    next;

						/* a blocky solid counts as fully inside */
						if (dens == 0 && cur != LRG_VOXEL_AIR)
							dens = 255;
						next = CLAMP (dens + ((self->tool == LRG_EDITOR_VOXEL_TOOL_RAISE) ? step : -step), 0, 255);
						if (next == dens)
							break;
						lrg_voxel_edit_batch_set_density (batch, x, y, z, (guint8) next);
						if (next >= LRG_VOXEL_DENSITY_ISO && cur == LRG_VOXEL_AIR)
							lrg_voxel_edit_batch_set (batch, x, y, z, self->block);
						else if (next < LRG_VOXEL_DENSITY_ISO && cur != LRG_VOXEL_AIR)
							lrg_voxel_edit_batch_set (batch, x, y, z, LRG_VOXEL_AIR);
					}
					break;
				case LRG_EDITOR_VOXEL_TOOL_BOX:
				case LRG_EDITOR_VOXEL_TOOL_LINE:
				case LRG_EDITOR_VOXEL_TOOL_FILL:
				case LRG_EDITOR_VOXEL_TOOL_EXTRUDE:
				case LRG_EDITOR_VOXEL_TOOL_PICK:
				default:
					break;
				}
			}
}

/* ball_at:
 * The current ball tool at a target cell and its mirror images. */
static void
ball_at (LrgEditorVoxelBrush *self,
         LrgVoxelEditBatch   *batch,
         const gint          *target,
         guint16              hit_id)
{
	gint  cells[8][3];
	guint n = mirrored (self, target, cells);
	guint i;

	for (i = 0; i < n; i++)
		ball_op (self, batch, cells[i], hit_id);
}

static gboolean
is_ball_tool (LrgEditorVoxelTool tool)
{
	return tool <= LRG_EDITOR_VOXEL_TOOL_LOWER;
}

gboolean
lrg_editor_voxel_brush_begin_stroke (LrgEditorVoxelBrush *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), FALSE);

	if (self->world == NULL || self->stroking)
		return FALSE;
	self->stroking = TRUE;
	self->has_last = FALSE;
	self->forward = g_ptr_array_new_with_free_func (g_object_unref);
	self->backward = g_ptr_array_new_with_free_func (g_object_unref);
	return TRUE;
}

guint
lrg_editor_voxel_brush_end_stroke (LrgEditorVoxelBrush *self)
{
	guint changed;

	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), 0);

	if (!self->stroking)
		return 0;
	self->stroking = FALSE;
	changed = record (self, self->forward, self->backward, tool_label (self->tool));
	g_clear_pointer (&self->forward, g_ptr_array_unref);
	g_clear_pointer (&self->backward, g_ptr_array_unref);
	return changed;
}

gboolean
lrg_editor_voxel_brush_is_stroking (LrgEditorVoxelBrush *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), FALSE);
	return self->stroking;
}

gboolean
lrg_editor_voxel_brush_get_anchor (LrgEditorVoxelBrush *self,
                                   gint                *out_cell)
{
	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), FALSE);
	if (self->has_anchor && out_cell != NULL)
		memcpy (out_cell, self->anchor, sizeof self->anchor);
	return self->has_anchor;
}

guint
lrg_editor_voxel_brush_dab (LrgEditorVoxelBrush *self,
                            const gint          *hit,
                            LrgVoxelFace         face)
{
	g_autoptr(LrgVoxelEditBatch) batch = NULL;
	gint    target[3];
	gint    n[3];
	guint16 hit_id;

	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), 0);
	g_return_val_if_fail (hit != NULL, 0);

	if (self->world == NULL)
		return 0;
	hit_id = lrg_voxel_world_get_voxel (self->world, hit[0], hit[1], hit[2]);
	lrg_voxel_face_get_normal (face, &n[0], &n[1], &n[2]);
	/* building tools work on the cell in front of the face hit */
	target[0] = hit[0] + n[0];
	target[1] = hit[1] + n[1];
	target[2] = hit[2] + n[2];

	switch (self->tool)
	{
	case LRG_EDITOR_VOXEL_TOOL_PICK:
		lrg_editor_voxel_brush_pick (self, hit);
		return 0;
	case LRG_EDITOR_VOXEL_TOOL_FILL:
		return lrg_editor_voxel_brush_fill (self, hit, 0);
	case LRG_EDITOR_VOXEL_TOOL_EXTRUDE:
		return lrg_editor_voxel_brush_extrude (self, hit, face, 0);
	case LRG_EDITOR_VOXEL_TOOL_BOX:
	case LRG_EDITOR_VOXEL_TOOL_LINE:
		if (!self->has_anchor)
		{
			memcpy (self->anchor, target, sizeof self->anchor);
			self->has_anchor = TRUE;
			return 0;
		}
		self->has_anchor = FALSE;
		return (self->tool == LRG_EDITOR_VOXEL_TOOL_BOX)
		       ? lrg_editor_voxel_brush_box (self, self->anchor, target, self->block)
		       : lrg_editor_voxel_brush_line (self, self->anchor, target, self->block);
	case LRG_EDITOR_VOXEL_TOOL_ADD:
	case LRG_EDITOR_VOXEL_TOOL_RAISE:
		break;
	case LRG_EDITOR_VOXEL_TOOL_REMOVE:
	case LRG_EDITOR_VOXEL_TOOL_PAINT:
	case LRG_EDITOR_VOXEL_TOOL_REPLACE:
	case LRG_EDITOR_VOXEL_TOOL_LOWER:
	default:
		/* destructive tools work on the voxel hit itself */
		memcpy (target, hit, sizeof target);
		break;
	}

	batch = lrg_voxel_edit_batch_new ();
	/* inside a stroke, dab every cell between the last target and this */
	if (self->stroking && self->has_last)
	{
		gint d[3];
		gint steps;
		gint s;

		d[0] = target[0] - self->last[0];
		d[1] = target[1] - self->last[1];
		d[2] = target[2] - self->last[2];
		steps = MAX (ABS (d[0]), MAX (ABS (d[1]), ABS (d[2])));
		steps = MIN (steps, 256);
		for (s = 1; s < steps; s++)
		{
			gint p[3];

			p[0] = self->last[0] + (gint) lrintf ((gfloat) d[0] * (gfloat) s / (gfloat) steps);
			p[1] = self->last[1] + (gint) lrintf ((gfloat) d[1] * (gfloat) s / (gfloat) steps);
			p[2] = self->last[2] + (gint) lrintf ((gfloat) d[2] * (gfloat) s / (gfloat) steps);
			ball_at (self, batch, p, hit_id);
		}
	}
	ball_at (self, batch, target, hit_id);
	memcpy (self->last, target, sizeof self->last);
	self->has_last = TRUE;
	g_return_val_if_fail (is_ball_tool (self->tool), 0);
	return apply_batch (self, batch, tool_label (self->tool));
}

/* ==========================================================================
 * Shapes and region tools
 * ========================================================================== */

guint
lrg_editor_voxel_brush_box (LrgEditorVoxelBrush *self,
                            const gint          *a,
                            const gint          *b,
                            guint16              id)
{
	g_autoptr(LrgVoxelEditBatch) batch = NULL;
	gint  ca[8][3];
	gint  cb[8][3];
	guint n;
	guint i;
	guint k;

	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), 0);
	g_return_val_if_fail (a != NULL && b != NULL, 0);

	if (self->world == NULL)
		return 0;
	for (k = 0; k < 3; k++)
		if (ABS (a[k] - b[k]) >= 256)
			return 0;
	batch = lrg_voxel_edit_batch_new ();
	n = mirrored (self, a, ca);
	mirrored (self, b, cb);
	for (i = 0; i < n; i++)
		lrg_voxel_edit_batch_fill_box (batch, ca[i][0], ca[i][1], ca[i][2], cb[i][0], cb[i][1], cb[i][2], id);
	return apply_batch (self, batch, "Voxel Box");
}

guint
lrg_editor_voxel_brush_line (LrgEditorVoxelBrush *self,
                             const gint          *a,
                             const gint          *b,
                             guint16              id)
{
	g_autoptr(LrgVoxelEditBatch) batch = NULL;
	gint  ca[8][3];
	gint  cb[8][3];
	guint n;
	guint i;

	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), 0);
	g_return_val_if_fail (a != NULL && b != NULL, 0);

	if (self->world == NULL)
		return 0;
	batch = lrg_voxel_edit_batch_new ();
	n = mirrored (self, a, ca);
	mirrored (self, b, cb);
	for (i = 0; i < n; i++)
		lrg_voxel_edit_batch_line (batch, ca[i][0], ca[i][1], ca[i][2], cb[i][0], cb[i][1], cb[i][2], id);
	return apply_batch (self, batch, "Voxel Line");
}

guint
lrg_editor_voxel_brush_sphere (LrgEditorVoxelBrush *self,
                               const gint          *center,
                               guint                radius,
                               guint16              id)
{
	g_autoptr(LrgVoxelEditBatch) batch = NULL;
	gint  cs[8][3];
	guint n;
	guint i;

	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), 0);
	g_return_val_if_fail (center != NULL, 0);

	if (self->world == NULL)
		return 0;
	batch = lrg_voxel_edit_batch_new ();
	n = mirrored (self, center, cs);
	for (i = 0; i < n; i++)
		lrg_voxel_edit_batch_fill_sphere (batch, cs[i][0] + 0.5, cs[i][1] + 0.5, cs[i][2] + 0.5,
		                                  (gdouble) MIN (radius, 64u), id);
	return apply_batch (self, batch, "Voxel Sphere");
}

/* key3:
 * A hash key for a cell. */
static gint64
key3 (gint x,
      gint y,
      gint z)
{
	return lrg_voxel_chunk_key (x, y, z);
}

guint
lrg_editor_voxel_brush_fill (LrgEditorVoxelBrush *self,
                             const gint          *seed,
                             guint                max_cells)
{
	static const gint dirs[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
	g_autoptr(LrgVoxelEditBatch) batch = NULL;
	g_autoptr(GHashTable)        seen = NULL;
	g_autoptr(GArray)            queue = NULL;
	guint16 from;
	guint   head;
	guint   d;

	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), 0);
	g_return_val_if_fail (seed != NULL, 0);

	if (self->world == NULL)
		return 0;
	if (max_cells == 0)
		max_cells = DEFAULT_MAX_CELLS;
	from = lrg_voxel_world_get_voxel (self->world, seed[0], seed[1], seed[2]);
	if (from == self->block)
		return 0;
	batch = lrg_voxel_edit_batch_new ();
	seen = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	queue = g_array_new (FALSE, FALSE, sizeof (gint));
	g_array_append_vals (queue, seed, 3);
	{
		gint64 *k = g_new (gint64, 1);

		*k = key3 (seed[0], seed[1], seed[2]);
		g_hash_table_add (seen, k);
	}
	/* breadth first, in a fixed neighbour order: deterministic */
	for (head = 0; head < queue->len / 3 && head < max_cells; head++)
	{
		gint c[3];

		memcpy (c, &g_array_index (queue, gint, head * 3), sizeof c);
		lrg_voxel_edit_batch_set (batch, c[0], c[1], c[2], self->block);
		for (d = 0; d < 6; d++)
		{
			gint    p[3] = { c[0] + dirs[d][0], c[1] + dirs[d][1], c[2] + dirs[d][2] };
			gint64  k = key3 (p[0], p[1], p[2]);

			if (g_hash_table_contains (seen, &k) ||
			    lrg_voxel_world_get_voxel (self->world, p[0], p[1], p[2]) != from)
				continue;
			{
				gint64 *nk = g_new (gint64, 1);

				*nk = k;
				g_hash_table_add (seen, nk);
			}
			g_array_append_vals (queue, p, 3);
		}
	}
	return apply_batch (self, batch, "Voxel Fill");
}

guint
lrg_editor_voxel_brush_extrude (LrgEditorVoxelBrush *self,
                                const gint          *seed,
                                LrgVoxelFace         face,
                                guint                max_cells)
{
	g_autoptr(LrgVoxelEditBatch) batch = NULL;
	g_autoptr(GHashTable)        seen = NULL;
	g_autoptr(GArray)            queue = NULL;
	gint    n[3];
	gint    side[4][3];
	guint16 id;
	guint   head;
	guint   ns = 0;
	guint   a;

	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), 0);
	g_return_val_if_fail (seed != NULL, 0);

	if (self->world == NULL || face == LRG_VOXEL_FACE_NONE)
		return 0;
	if (max_cells == 0)
		max_cells = DEFAULT_MAX_CELLS;
	id = lrg_voxel_world_get_voxel (self->world, seed[0], seed[1], seed[2]);
	lrg_voxel_face_get_normal (face, &n[0], &n[1], &n[2]);
	if (id == LRG_VOXEL_AIR ||
	    lrg_voxel_world_get_voxel (self->world, seed[0] + n[0], seed[1] + n[1], seed[2] + n[2]) != LRG_VOXEL_AIR)
		return 0;
	/* the four in-plane directions */
	for (a = 0; a < 3; a++)
	{
		if (n[a] != 0)
			continue;
		memset (side[ns], 0, sizeof side[ns]);
		side[ns++][a] = 1;
		memset (side[ns], 0, sizeof side[ns]);
		side[ns++][a] = -1;
	}

	batch = lrg_voxel_edit_batch_new ();
	seen = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	queue = g_array_new (FALSE, FALSE, sizeof (gint));
	g_array_append_vals (queue, seed, 3);
	{
		gint64 *k = g_new (gint64, 1);

		*k = key3 (seed[0], seed[1], seed[2]);
		g_hash_table_add (seen, k);
	}
	for (head = 0; head < queue->len / 3 && head < max_cells; head++)
	{
		gint  c[3];
		guint d;

		memcpy (c, &g_array_index (queue, gint, head * 3), sizeof c);
		lrg_voxel_edit_batch_set (batch, c[0] + n[0], c[1] + n[1], c[2] + n[2], id);
		for (d = 0; d < ns; d++)
		{
			gint   p[3] = { c[0] + side[d][0], c[1] + side[d][1], c[2] + side[d][2] };
			gint64 k = key3 (p[0], p[1], p[2]);

			/* same id, and its face looks onto air too */
			if (g_hash_table_contains (seen, &k) ||
			    lrg_voxel_world_get_voxel (self->world, p[0], p[1], p[2]) != id ||
			    lrg_voxel_world_get_voxel (self->world, p[0] + n[0], p[1] + n[1], p[2] + n[2]) != LRG_VOXEL_AIR)
				continue;
			{
				gint64 *nk = g_new (gint64, 1);

				*nk = k;
				g_hash_table_add (seen, nk);
			}
			g_array_append_vals (queue, p, 3);
		}
	}
	return apply_batch (self, batch, "Extrude Voxels");
}

guint16
lrg_editor_voxel_brush_pick (LrgEditorVoxelBrush *self,
                             const gint          *cell)
{
	guint16 id;

	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), 0);
	g_return_val_if_fail (cell != NULL, 0);

	if (self->world == NULL)
		return 0;
	id = lrg_voxel_world_get_voxel (self->world, cell[0], cell[1], cell[2]);
	if (id != LRG_VOXEL_AIR)
		self->block = id;
	return id;
}

void
lrg_editor_voxel_brush_set_hover (LrgEditorVoxelBrush *self,
                                  const gint          *cell,
                                  LrgVoxelFace         face)
{
	g_return_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self));

	self->has_hover = (cell != NULL);
	if (cell != NULL)
		memcpy (self->hover, cell, sizeof self->hover);
	self->hover_face = face;
}

gboolean
lrg_editor_voxel_brush_get_hover (LrgEditorVoxelBrush *self,
                                  gint                *out_cell,
                                  LrgVoxelFace        *out_face)
{
	g_return_val_if_fail (LRG_IS_EDITOR_VOXEL_BRUSH (self), FALSE);

	if (!self->has_hover)
		return FALSE;
	if (out_cell != NULL)
	{
		gint n[3] = { 0, 0, 0 };

		/* building tools act in front of the face */
		if (self->tool == LRG_EDITOR_VOXEL_TOOL_ADD || self->tool == LRG_EDITOR_VOXEL_TOOL_RAISE ||
		    self->tool == LRG_EDITOR_VOXEL_TOOL_BOX || self->tool == LRG_EDITOR_VOXEL_TOOL_LINE)
			lrg_voxel_face_get_normal (self->hover_face, &n[0], &n[1], &n[2]);
		out_cell[0] = self->hover[0] + n[0];
		out_cell[1] = self->hover[1] + n[1];
		out_cell[2] = self->hover[2] + n[2];
	}
	if (out_face != NULL)
		*out_face = self->hover_face;
	return TRUE;
}

