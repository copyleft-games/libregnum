/* lrg-mesh-sculpt.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshSculpt: strokes, undo and the way from a moving hand to dabs.
 * What a dab does is in lrg-sculpt-brush.c, the mesh itself in
 * lrg-sculpt-core.c.
 */

#include "config.h"

#include <float.h>
#include <string.h>

#include "lrg-mesh-sculpt.h"
#include "lrg-mesh-sculpt-private.h"

#define MAX_UNDO (128)
#define UNDO_LIMIT (256u << 20)

/* a longer line of points gets fewer dabs, farther apart */
#define MAX_DABS (65536.0)

G_DEFINE_FINAL_TYPE (LrgMeshSculpt, lrg_mesh_sculpt, G_TYPE_OBJECT)

GType
lrg_sculpt_brush_get_type (void)
{
	static gsize type_id = 0;
	static const GEnumValue values[] = {
		{ LRG_SCULPT_BRUSH_DRAW, "LRG_SCULPT_BRUSH_DRAW", "draw" },
		{ LRG_SCULPT_BRUSH_INFLATE, "LRG_SCULPT_BRUSH_INFLATE", "inflate" },
		{ LRG_SCULPT_BRUSH_SMOOTH, "LRG_SCULPT_BRUSH_SMOOTH", "smooth" },
		{ LRG_SCULPT_BRUSH_FLATTEN, "LRG_SCULPT_BRUSH_FLATTEN", "flatten" },
		{ LRG_SCULPT_BRUSH_CREASE, "LRG_SCULPT_BRUSH_CREASE", "crease" },
		{ LRG_SCULPT_BRUSH_GRAB, "LRG_SCULPT_BRUSH_GRAB", "grab" },
		{ LRG_SCULPT_BRUSH_MASK, "LRG_SCULPT_BRUSH_MASK", "mask" },
		{ LRG_SCULPT_BRUSH_CLAY, "LRG_SCULPT_BRUSH_CLAY", "clay" },
		{ LRG_SCULPT_BRUSH_CLAY_STRIPS, "LRG_SCULPT_BRUSH_CLAY_STRIPS", "clay-strips" },
		{ LRG_SCULPT_BRUSH_LAYER, "LRG_SCULPT_BRUSH_LAYER", "layer" },
		{ LRG_SCULPT_BRUSH_BLOB, "LRG_SCULPT_BRUSH_BLOB", "blob" },
		{ LRG_SCULPT_BRUSH_PINCH, "LRG_SCULPT_BRUSH_PINCH", "pinch" },
		{ LRG_SCULPT_BRUSH_ELASTIC_GRAB, "LRG_SCULPT_BRUSH_ELASTIC_GRAB", "elastic-grab" },
		{ LRG_SCULPT_BRUSH_SNAKE_HOOK, "LRG_SCULPT_BRUSH_SNAKE_HOOK", "snake-hook" },
		{ LRG_SCULPT_BRUSH_THUMB, "LRG_SCULPT_BRUSH_THUMB", "thumb" },
		{ LRG_SCULPT_BRUSH_TWIST, "LRG_SCULPT_BRUSH_TWIST", "twist" },
		{ LRG_SCULPT_BRUSH_SCRAPE, "LRG_SCULPT_BRUSH_SCRAPE", "scrape" },
		{ LRG_SCULPT_BRUSH_FILL, "LRG_SCULPT_BRUSH_FILL", "fill" },
		{ LRG_SCULPT_BRUSH_SURFACE_SMOOTH, "LRG_SCULPT_BRUSH_SURFACE_SMOOTH", "surface-smooth" },
		{ LRG_SCULPT_BRUSH_FACE_SET, "LRG_SCULPT_BRUSH_FACE_SET", "face-set" },
		{ LRG_SCULPT_BRUSH_PAINT, "LRG_SCULPT_BRUSH_PAINT", "paint" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_enum_register_static (g_intern_static_string ("LrgSculptBrush"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

GType
lrg_sculpt_falloff_get_type (void)
{
	static gsize type_id = 0;
	static const GEnumValue values[] = {
		{ LRG_SCULPT_FALLOFF_SMOOTH, "LRG_SCULPT_FALLOFF_SMOOTH", "smooth" },
		{ LRG_SCULPT_FALLOFF_SPHERE, "LRG_SCULPT_FALLOFF_SPHERE", "sphere" },
		{ LRG_SCULPT_FALLOFF_LINEAR, "LRG_SCULPT_FALLOFF_LINEAR", "linear" },
		{ LRG_SCULPT_FALLOFF_SHARP, "LRG_SCULPT_FALLOFF_SHARP", "sharp" },
		{ LRG_SCULPT_FALLOFF_CONSTANT, "LRG_SCULPT_FALLOFF_CONSTANT", "constant" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_enum_register_static (g_intern_static_string ("LrgSculptFalloff"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

GType
lrg_sculpt_symmetry_get_type (void)
{
	static gsize type_id = 0;
	static const GFlagsValue values[] = {
		{ LRG_SCULPT_SYMMETRY_NONE, "LRG_SCULPT_SYMMETRY_NONE", "none" },
		{ LRG_SCULPT_SYMMETRY_X, "LRG_SCULPT_SYMMETRY_X", "x" },
		{ LRG_SCULPT_SYMMETRY_Y, "LRG_SCULPT_SYMMETRY_Y", "y" },
		{ LRG_SCULPT_SYMMETRY_Z, "LRG_SCULPT_SYMMETRY_Z", "z" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_flags_register_static (g_intern_static_string ("LrgSculptSymmetry"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_mesh_sculpt_finalize (GObject *object)
{
	LrgMeshSculpt *self = LRG_MESH_SCULPT (object);

	g_clear_pointer (&self->core, _lrg_sculpt_core_free);
	g_clear_object (&self->settings);
	g_clear_object (&self->stroke);
	g_clear_object (&self->last_stroke);
	g_ptr_array_unref (self->history);
	g_array_unref (self->held);
	g_array_unref (self->held_axes);
	g_array_unref (self->layered);
	g_hash_table_unref (self->layer_of);
	g_array_unref (self->tails);

	G_OBJECT_CLASS (lrg_mesh_sculpt_parent_class)->finalize (object);
}

static void
lrg_mesh_sculpt_class_init (LrgMeshSculptClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_mesh_sculpt_finalize;
}

static void
lrg_mesh_sculpt_init (LrgMeshSculpt *self)
{
	self->settings = lrg_sculpt_settings_new ();
	self->history = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_sculpt_edit_free);
	self->undo_limit = UNDO_LIMIT;
	self->held = g_array_new (FALSE, FALSE, sizeof (SculptHeld));
	self->held_axes = g_array_new (FALSE, FALSE, 6 * sizeof (gdouble));
	self->layered = g_array_new (FALSE, FALSE, sizeof (SculptLayered));
	self->layer_of = g_hash_table_new (g_direct_hash, g_direct_equal);
	self->tails = g_array_new (FALSE, FALSE, sizeof (SculptTail));
}

LrgMeshSculpt *
_lrg_mesh_sculpt_new_for_core (LrgSculptCore *core)
{
	LrgMeshSculpt *self = (LrgMeshSculpt *) g_object_new (LRG_TYPE_MESH_SCULPT, NULL);
	gfloat         min[3];
	gfloat         max[3];
	gfloat         radius;

	self->core = core;
	lrg_mesh_data_get_bounds (core->mesh, min, max);
	radius = 0.1f * MAX (max[0] - min[0], MAX (max[1] - min[1], max[2] - min[2]));
	self->settings->radius = radius > 0.0f && isfinite (radius) ? radius : 1.0f;
	return self;
}

LrgMeshSculpt *
lrg_mesh_sculpt_new (const LrgMeshData  *mesh,
                     GError            **error)
{
	LrgSculptCore *core;

	g_return_val_if_fail (mesh != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	core = _lrg_sculpt_core_new (mesh, error);
	return core != NULL ? _lrg_mesh_sculpt_new_for_core (core) : NULL;
}

LrgSculptCore *
_lrg_mesh_sculpt_get_core (LrgMeshSculpt *self)
{
	return self->core;
}

gboolean
_lrg_mesh_sculpt_check (LrgMeshSculpt  *self,
                        GError        **error)
{
	return _lrg_sculpt_core_check (self->core, error);
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

const LrgMeshData *
lrg_mesh_sculpt_get_mesh (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), NULL);

	return self->core->mesh;
}

void
lrg_mesh_sculpt_set_brush (LrgMeshSculpt  *self,
                           LrgSculptBrush  brush)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail ((guint) brush < LRG_SCULPT_N_BRUSHES);

	g_object_set (self->settings, "brush", brush, NULL);
}

LrgSculptBrush
lrg_mesh_sculpt_get_brush (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), LRG_SCULPT_BRUSH_DRAW);

	return (LrgSculptBrush) self->settings->brush;
}

void
lrg_mesh_sculpt_set_radius (LrgMeshSculpt *self,
                            gfloat         radius)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail (isfinite (radius) && radius > 0.0f);

	g_object_set (self->settings, "radius", radius, NULL);
}

gfloat
lrg_mesh_sculpt_get_radius (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), 0.0f);

	return self->settings->radius;
}

void
lrg_mesh_sculpt_set_strength (LrgMeshSculpt *self,
                              gfloat         strength)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail (isfinite (strength));

	g_object_set (self->settings, "strength", CLAMP (strength, -1.0f, 1.0f), NULL);
}

gfloat
lrg_mesh_sculpt_get_strength (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), 0.0f);

	return self->settings->strength;
}

void
lrg_mesh_sculpt_set_falloff (LrgMeshSculpt    *self,
                             LrgSculptFalloff  falloff)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail ((guint) falloff <= LRG_SCULPT_FALLOFF_CONSTANT);

	g_object_set (self->settings, "falloff", falloff, NULL);
}

LrgSculptFalloff
lrg_mesh_sculpt_get_falloff (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), LRG_SCULPT_FALLOFF_SMOOTH);

	return (LrgSculptFalloff) self->settings->falloff;
}

void
lrg_mesh_sculpt_set_symmetry (LrgMeshSculpt     *self,
                              LrgSculptSymmetry  symmetry)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));

	g_object_set (self->settings, "symmetry", (guint) symmetry & 7, NULL);
}

LrgSculptSymmetry
lrg_mesh_sculpt_get_symmetry (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), LRG_SCULPT_SYMMETRY_NONE);

	return (LrgSculptSymmetry) self->settings->symmetry;
}

void
lrg_mesh_sculpt_set_front_only (LrgMeshSculpt *self,
                                gboolean       front_only)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));

	g_object_set (self->settings, "front-only", !!front_only, NULL);
}

gboolean
lrg_mesh_sculpt_get_front_only (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), FALSE);

	return self->settings->front_only;
}

LrgSculptSettings *
lrg_mesh_sculpt_get_settings (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), NULL);

	return self->settings;
}

void
lrg_mesh_sculpt_set_settings (LrgMeshSculpt     *self,
                              LrgSculptSettings *settings)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail (LRG_IS_SCULPT_SETTINGS (settings));

	g_set_object (&self->settings, settings);
}

void
lrg_mesh_sculpt_set_n_threads (LrgMeshSculpt *self,
                               guint          n_threads)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));

	self->core->n_threads = n_threads;
}

void
lrg_mesh_sculpt_set_max_vertices (LrgMeshSculpt *self,
                                  guint          max_vertices)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));

	self->core->max_vertices = MIN (max_vertices, G_MAXUINT32 / 8);
}

/* The limits set on another sculpt, for the one that takes its place. */
void
_lrg_mesh_sculpt_take_limits (LrgMeshSculpt *self,
                              LrgMeshSculpt *from)
{
	self->core->n_threads = from->core->n_threads;
	self->core->max_vertices = from->core->max_vertices;
	lrg_mesh_sculpt_set_undo_limit (self, from->undo_limit);
}

guint64
lrg_mesh_sculpt_get_revision (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), 0);

	return self->core->serial;
}

/* ==========================================================================
 * Undo
 * ========================================================================== */

static void
drop_step (LrgMeshSculpt *self,
           guint          index)
{
	self->history_size -= _lrg_sculpt_edit_size ((const ScEdit *) g_ptr_array_index (self->history, index));
	g_ptr_array_remove_index (self->history, index);
	if (index < self->history_at)
		self->history_at--;
}

static void
trim_history (LrgMeshSculpt *self)
{
	while (self->history->len > 0 &&
	       (self->history->len > MAX_UNDO || self->undo_limit == 0 ||
	        (self->history->len > 1 && self->history_size > self->undo_limit)))
		/* what was undone goes first, from the far end */
		drop_step (self, self->history_at < self->history->len ? self->history->len - 1 : 0);
}

void
lrg_mesh_sculpt_set_undo_limit (LrgMeshSculpt *self,
                                gsize          n_bytes)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));

	self->undo_limit = n_bytes;
	trim_history (self);
}

gsize
lrg_mesh_sculpt_get_undo_size (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), 0);

	return self->history_size;
}

gboolean
_lrg_mesh_sculpt_open_edit (LrgMeshSculpt *self)
{
	if (self->in_stroke)
		return FALSE;
	_lrg_sculpt_core_begin (self->core);
	return TRUE;
}

/* Puts what was done since open_edit() into the history. */
gboolean
_lrg_mesh_sculpt_close_edit (LrgMeshSculpt *self,
                             gboolean       alone)
{
	ScEdit *edit;

	if (!alone)
		return FALSE;
	edit = _lrg_sculpt_core_finish (self->core);
	if (edit == NULL)
		return FALSE;
	/* a new stroke ends what could be done again */
	while (self->history->len > self->history_at)
		drop_step (self, self->history->len - 1);
	edit->id = ++self->n_steps;
	g_ptr_array_add (self->history, edit);
	self->history_at++;
	self->history_size += _lrg_sculpt_edit_size (edit);
	trim_history (self);
	return TRUE;
}

/* Undoes or does step @index again. */
static void
swap_step (LrgMeshSculpt *self,
           guint          index)
{
	ScEdit *edit = (ScEdit *) g_ptr_array_index (self->history, index);

	self->history_size -= _lrg_sculpt_edit_size (edit);
	_lrg_sculpt_core_swap (self->core, edit);
	self->history_size += _lrg_sculpt_edit_size (edit);
}

gboolean
lrg_mesh_sculpt_undo (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), FALSE);
	g_return_val_if_fail (!self->in_stroke, FALSE);

	if (self->history_at == 0)
		return FALSE;
	swap_step (self, --self->history_at);
	return TRUE;
}

gboolean
lrg_mesh_sculpt_redo (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), FALSE);
	g_return_val_if_fail (!self->in_stroke, FALSE);

	if (self->history_at >= self->history->len)
		return FALSE;
	swap_step (self, self->history_at++);
	return TRUE;
}

/* ==========================================================================
 * Strokes
 * ========================================================================== */

static void
begin (LrgMeshSculpt *self)
{
	_lrg_sculpt_core_begin (self->core);
	self->in_stroke = TRUE;
	self->has_previous = FALSE;
	self->has_set = FALSE;
	memset (self->along, 0, sizeof self->along);
	self->hand_down = FALSE;
	self->has_turn = FALSE;
	self->turn = 0.0;
	g_clear_object (&self->stroke);
	self->stroke = (LrgSculptStroke *) g_object_new (LRG_TYPE_SCULPT_STROKE, NULL);
}

/* Returns whether the stroke changed anything. */
static gboolean
end (LrgMeshSculpt *self)
{
	_lrg_mesh_sculpt_end_dabs (self);
	self->in_stroke = FALSE;
	return _lrg_mesh_sculpt_close_edit (self, TRUE);
}

void
lrg_mesh_sculpt_begin_stroke (LrgMeshSculpt *self)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail (!self->in_stroke);

	begin (self);
}

void
lrg_mesh_sculpt_end_stroke (LrgMeshSculpt *self)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail (self->in_stroke);

	g_set_object (&self->last_stroke, (end (self) ? self->stroke : NULL));
	g_clear_object (&self->stroke);
}

void
lrg_mesh_sculpt_cancel_stroke (LrgMeshSculpt *self)
{
	ScEdit *edit;

	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail (self->in_stroke);

	_lrg_mesh_sculpt_end_dabs (self);
	self->in_stroke = FALSE;
	/* not through the history: a step there would end what can be redone */
	edit = _lrg_sculpt_core_finish (self->core);
	if (edit != NULL)
	{
		_lrg_sculpt_core_swap (self->core, edit);
		_lrg_sculpt_edit_free (edit);
	}
	g_clear_object (&self->last_stroke);
	g_clear_object (&self->stroke);
}

/* One dab of the present brush, remembered for a replay. */
static guint
add_dab (LrgMeshSculpt *self,
         const gfloat  *center,
         const gfloat  *direction,
         gfloat         radius,
         gfloat         strength,
         LrgSculptHold  hold)
{
	LrgSculptDab dab;
	gint         k;

	memset (&dab, 0, sizeof dab);
	memcpy (dab.center, center, sizeof dab.center);
	if (direction != NULL)
		memcpy (dab.direction, direction, sizeof dab.direction);
	dab.radius = radius;
	dab.strength = strength;
	dab.anchored = hold;
	if (self->has_previous)
	{
		gdouble step[3];

		for (k = 0; k < 3; k++)
			step[k] = (gdouble) center[k] - self->previous[k];
		if (_lrg_mv_dot (step, step) > 1e-6 * (gdouble) radius * radius && _lrg_mv_normalize (step))
			for (k = 0; k < 3; k++)
				self->along[k] = (gfloat) step[k];
	}
	memcpy (dab.along, self->along, sizeof dab.along);
	memcpy (self->previous, center, sizeof self->previous);
	self->has_previous = TRUE;
	/* also one that moves nothing: it may still have changed the detail */
	if (strength != 0.0f)
		_lrg_sculpt_stroke_add (self->stroke, self->settings, &dab);
	return _lrg_mesh_sculpt_dab (self, self->settings, &dab);
}

guint
lrg_mesh_sculpt_apply (LrgMeshSculpt *self,
                       const gfloat  *center,
                       const gfloat  *direction)
{
	gboolean alone;
	gint     brush;
	guint    n;

	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), 0);
	g_return_val_if_fail (center != NULL, 0);
	g_return_val_if_fail (isfinite (center[0]) && isfinite (center[1]) && isfinite (center[2]), 0);
	brush = self->settings->brush;
	g_return_val_if_fail (direction != NULL || (brush != LRG_SCULPT_BRUSH_GRAB &&
	                                            brush != LRG_SCULPT_BRUSH_ELASTIC_GRAB &&
	                                            brush != LRG_SCULPT_BRUSH_SNAKE_HOOK &&
	                                            brush != LRG_SCULPT_BRUSH_THUMB), 0);
	g_return_val_if_fail (direction == NULL || (isfinite (direction[0]) && isfinite (direction[1]) &&
	                                            isfinite (direction[2])), 0);

	alone = !self->in_stroke;
	if (alone)
		lrg_mesh_sculpt_begin_stroke (self);
	n = add_dab (self, center, direction, self->settings->radius, self->settings->strength, LRG_SCULPT_HOLD_NONE);
	if (alone)
		lrg_mesh_sculpt_end_stroke (self);
	return n;
}

guint
lrg_mesh_sculpt_stroke (LrgMeshSculpt *self,
                        const gfloat  *points,
                        gsize          n_floats)
{
	gboolean alone;
	gboolean drags;
	gdouble  spacing;
	gdouble  whole = 0.0;
	gdouble  left = 0.0;      /* to the next dab */
	gfloat   last[3];
	guint    n = 0;
	gsize    i;
	gint     k;

	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), 0);
	g_return_val_if_fail (points != NULL && n_floats >= 3 && n_floats % 3 == 0, 0);

	for (i = 0; i < n_floats; i++)
	{
		g_return_val_if_fail (isfinite (points[i]), 0);

		/* at least as long as the line */
		if (i >= 3)
			whole += fabs ((gdouble) points[i] - points[i - 3]);
	}

	alone = !self->in_stroke;
	if (alone)
		lrg_mesh_sculpt_begin_stroke (self);
	if (_lrg_sculpt_brush_is_holding (self->settings->brush) && self->settings->brush != LRG_SCULPT_BRUSH_GRAB)
	{
		/* the hand itself: what was taken goes to the end of the line */
		self->hand_down = FALSE;
		for (i = 0; i < n_floats; i += 3)
			n += lrg_mesh_sculpt_stroke_to (self, points + i, 1.0f);
		if (alone)
			lrg_mesh_sculpt_end_stroke (self);
		return n;
	}
	drags = self->settings->brush == LRG_SCULPT_BRUSH_GRAB || self->settings->brush == LRG_SCULPT_BRUSH_SNAKE_HOOK;
	spacing = MAX ((gdouble) self->settings->radius * self->settings->spacing, whole / MAX_DABS);
	memcpy (last, points, sizeof last);
	if (!drags)
	{
		lrg_mesh_sculpt_apply (self, points, NULL);
		n++;
	}
	left = spacing;
	for (i = 3; i < n_floats; i += 3)
	{
		const gfloat *a = points + i - 3;
		const gfloat *b = points + i;
		gdouble       length = 0.0;
		gdouble       at;

		for (k = 0; k < 3; k++)
			length += ((gdouble) b[k] - a[k]) * ((gdouble) b[k] - a[k]);
		length = sqrt (length);
		if (length <= 0.0)
			continue;
		/* a grab must also arrive at the end of the line */
		for (at = left; at <= length || (drags && at < length + spacing); at += spacing)
		{
			gdouble t = MIN (at / length, 1.0);
			gfloat  here[3];
			gfloat  step[3];

			for (k = 0; k < 3; k++)
			{
				here[k] = (gfloat) (a[k] + ((gdouble) b[k] - a[k]) * t);
				step[k] = here[k] - last[k];
			}
			lrg_mesh_sculpt_apply (self, drags ? last : here, step);
			memcpy (last, here, sizeof last);
			n++;
		}
		left = drags ? spacing : at - length;
	}
	if (alone)
		lrg_mesh_sculpt_end_stroke (self);
	return n;
}

/* The radius and strength at a pressure that went through the curve. */
static void
press (const LrgSculptSettings *settings,
       gfloat                   pressure,
       gfloat                  *radius,
       gfloat                  *strength)
{
	*radius = settings->radius * MAX (1.0f - settings->size_pressure * (1.0f - pressure), 0.01f);
	*strength = settings->strength * (1.0f - settings->strength_pressure * (1.0f - pressure));
}

/* Turns the way of the hand around the first point into an angle, and
 * gives the axis as long as it. */
static void
follow_turn (LrgMeshSculpt *self,
             const gfloat  *point,
             gfloat         radius,
             gfloat        *out)
{
	gdouble to[3];
	gdouble axis[3];
	gdouble from[3];
	gdouble side[3];
	gdouble height;
	gdouble angle;
	gint    k;

	memset (out, 0, 3 * sizeof (gfloat));
	for (k = 0; k < 3; k++)
	{
		to[k] = (gdouble) point[k] - self->first[k];
		axis[k] = self->turn_axis[k];
	}
	height = _lrg_mv_dot (to, axis);
	for (k = 0; k < 3; k++)
		to[k] -= axis[k] * height;
	/* near the middle every way is up */
	if (sqrt (_lrg_mv_dot (to, to)) > 0.05 * radius && _lrg_mv_normalize (to))
	{
		if (!self->has_turn)
		{
			for (k = 0; k < 3; k++)
				self->turn_from[k] = (gfloat) to[k];
			self->has_turn = TRUE;
			self->turn_last = 0.0;
		}
		for (k = 0; k < 3; k++)
			from[k] = self->turn_from[k];
		_lrg_mv_cross (axis, from, side);
		angle = atan2 (_lrg_mv_dot (to, side), _lrg_mv_dot (to, from));
		/* the short way from the last angle, so that turns add up */
		height = angle - self->turn_last;
		if (height > G_PI)
			height -= 2.0 * G_PI;
		else if (height < -G_PI)
			height += 2.0 * G_PI;
		self->turn += height;
		self->turn_last = angle;
	}
	for (k = 0; k < 3; k++)
		out[k] = (gfloat) (axis[k] * self->turn);
}

guint
lrg_mesh_sculpt_stroke_to (LrgMeshSculpt *self,
                           const gfloat  *point,
                           gfloat         pressure)
{
	const LrgSculptSettings *settings;
	gboolean                 holds;
	gboolean                 drags;
	gfloat                   radius;
	gfloat                   strength;
	gdouble                  string;
	gdouble                  way[3];
	gdouble                  length;
	gdouble                  at;
	gfloat                   from[3];
	gfloat                   to[3];
	guint                    n = 0;
	gint                     k;

	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), 0);
	g_return_val_if_fail (self->in_stroke, 0);
	g_return_val_if_fail (point != NULL && isfinite (pressure), 0);
	g_return_val_if_fail (isfinite (point[0]) && isfinite (point[1]) && isfinite (point[2]), 0);

	settings = self->settings;
	holds = _lrg_sculpt_brush_is_holding (settings->brush);
	drags = settings->brush == LRG_SCULPT_BRUSH_SNAKE_HOOK;
	pressure = _lrg_sculpt_settings_pressure (self->settings, pressure);
	press (settings, pressure, &radius, &strength);
	if (!self->hand_down)
	{
		self->hand_down = TRUE;
		self->pressure = pressure;
		memcpy (self->first, point, sizeof self->first);
		memcpy (self->hand, point, sizeof self->hand);
		self->until_next = (gdouble) radius * settings->spacing;
		self->has_turn = FALSE;
		self->turn = 0.0;
		self->turn_axis[0] = self->turn_axis[2] = 0.0f;
		self->turn_axis[1] = 1.0f;
		if (drags)
			return 0;
		if (!holds)
			return add_dab (self, point, NULL, radius, strength, LRG_SCULPT_HOLD_NONE) > 0;
		if (settings->brush == LRG_SCULPT_BRUSH_TWIST)
		{
			/* the normal there */
			gdouble           c[3] = { point[0], point[1], point[2] };
			gdouble           sum[3] = { 0.0, 0.0, 0.0 };
			g_autoptr(GArray) near = g_array_new (FALSE, FALSE, sizeof (ScNear));
			guint             i;

			_lrg_sculpt_core_find_points (self->core, c, radius, near);
			for (i = 0; i < near->len; i++)
			{
				const ScNear *one = &g_array_index (near, ScNear, i);
				gdouble       w = 1.0 - one->distance / radius;

				for (k = 0; k < 3; k++)
					sum[k] += w * self->core->normals[(gsize) one->point * 3 + (gsize) k];
			}
			if (_lrg_mv_normalize (sum))
				for (k = 0; k < 3; k++)
					self->turn_axis[k] = (gfloat) sum[k];
		}
		/* takes hold, and moves nothing yet */
		return add_dab (self, point, (const gfloat[3]) { 0.0f, 0.0f, 0.0f }, radius, strength, LRG_SCULPT_HOLD_TAKE) > 0;
	}

	/* the string between hand and brush */
	string = (gdouble) settings->stabilizer * settings->radius;
	memcpy (from, self->hand, sizeof from);
	for (k = 0; k < 3; k++)
		way[k] = (gdouble) point[k] - from[k];
	length = sqrt (_lrg_mv_dot (way, way));
	if (length <= string || !isfinite (length))
	{
		self->pressure = pressure;
		return 0;
	}
	for (k = 0; k < 3; k++)
	{
		way[k] /= length;
		to[k] = string > 0.0 ? (gfloat) (from[k] + way[k] * (length - string)) : point[k];
	}
	length -= string;

	if (holds)
	{
		gfloat direction[3];

		/* the size stays what it was when taking hold */
		press (settings, self->pressure, &radius, &strength);
		if (settings->brush == LRG_SCULPT_BRUSH_TWIST)
			follow_turn (self, to, radius, direction);
		else
			for (k = 0; k < 3; k++)
				direction[k] = to[k] - self->first[k];
		memcpy (self->hand, to, sizeof self->hand);
		return add_dab (self, self->first, direction, radius, strength, LRG_SCULPT_HOLD_KEEP) > 0;
	}

	at = self->until_next;
	for (;;)
	{
		gfloat  here[3];
		gfloat  step[3];
		gfloat  share;
		gdouble spacing;

		if (at > length && !(drags && n == 0 && at < length + radius * settings->spacing))
			break;
		share = (gfloat) MIN (at / length, 1.0);
		press (settings, self->pressure + (pressure - self->pressure) * share, &radius, &strength);
		spacing = MAX ((gdouble) radius * settings->spacing, length / MAX_DABS);
		for (k = 0; k < 3; k++)
		{
			here[k] = (gfloat) (from[k] + ((gdouble) to[k] - from[k]) * share);
			step[k] = here[k] - (n > 0 || !drags ? self->previous[k] : from[k]);
		}
		if (drags)
		{
			gfloat start[3];

			for (k = 0; k < 3; k++)
				start[k] = here[k] - step[k];
			add_dab (self, start, step, radius, strength, LRG_SCULPT_HOLD_NONE);
			memcpy (self->previous, here, sizeof self->previous);
		}
		else
			add_dab (self, here, NULL, radius, strength, LRG_SCULPT_HOLD_NONE);
		n++;
		at += spacing;
	}
	self->until_next = drags ? (gdouble) radius * settings->spacing : at - length;
	self->pressure = pressure;
	memcpy (self->hand, to, sizeof self->hand);
	return n;
}

LrgSculptStroke *
lrg_mesh_sculpt_get_last_stroke (LrgMeshSculpt *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), NULL);

	return self->last_stroke;
}

gboolean
lrg_mesh_sculpt_apply_stroke (LrgMeshSculpt   *self,
                              LrgSculptStroke *stroke)
{
	gboolean done;
	guint    i;
	guint    j;

	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), FALSE);
	g_return_val_if_fail (LRG_IS_SCULPT_STROKE (stroke), FALSE);
	g_return_val_if_fail (!self->in_stroke, FALSE);

	begin (self);
	for (i = 0; i < stroke->segments->len; i++)
	{
		const LrgSculptSegment *segment = (const LrgSculptSegment *) g_ptr_array_index (stroke->segments, i);

		for (j = 0; j < segment->dabs->len; j++)
			_lrg_mesh_sculpt_dab (self, segment->settings, &g_array_index (segment->dabs, LrgSculptDab, j));
	}
	done = end (self);
	g_clear_object (&self->stroke);
	g_set_object (&self->last_stroke, (done ? stroke : NULL));
	return done;
}

guint
lrg_mesh_sculpt_refine (LrgMeshSculpt       *self,
                        gfloat               detail,
                        LrgSculptDetailMode  mode)
{
	gboolean alone;
	gfloat   min[3];
	gfloat   max[3];
	gdouble  center[3];
	gdouble  radius = 0.0;
	guint    n;
	gint     k;

	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), 0);
	g_return_val_if_fail (!self->in_stroke, 0);
	g_return_val_if_fail (isfinite (detail) && detail > 0.0f, 0);
	g_return_val_if_fail ((guint) mode <= LRG_SCULPT_DETAIL_COARSEN, 0);

	lrg_mesh_data_get_bounds (self->core->mesh, min, max);
	for (k = 0; k < 3; k++)
	{
		center[k] = 0.5 * ((gdouble) min[k] + max[k]);
		radius += ((gdouble) max[k] - min[k]) * ((gdouble) max[k] - min[k]);
	}
	radius = sqrt (radius) + detail;
	alone = _lrg_mesh_sculpt_open_edit (self);
	n = _lrg_sculpt_core_refine (self->core, center, radius,
	                             mode == LRG_SCULPT_DETAIL_COARSEN ? G_MAXFLOAT : detail * SCULPT_LONGEST,
	                             mode == LRG_SCULPT_DETAIL_REFINE ? 0.0 : detail * SCULPT_SHORTEST,
	                             self->settings->max_vertices);
	_lrg_mesh_sculpt_close_edit (self, alone);
	return n;
}

gboolean
lrg_mesh_sculpt_ray_cast (LrgMeshSculpt *self,
                          const gfloat  *origin,
                          const gfloat  *direction,
                          LrgMeshPoint  *out_point)
{
	const guint32 *c;
	const gfloat  *positions;
	guint32        triangle;
	gdouble        from[3];
	gdouble        d[3];
	gdouble        face[3];
	gdouble        smooth[3];
	gdouble        nearest;
	gdouble        length;
	gdouble        u;
	gdouble        v;
	gfloat         normal[4];
	gint           k;

	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), FALSE);
	g_return_val_if_fail (origin != NULL && direction != NULL && out_point != NULL, FALSE);

	memset (out_point, 0, sizeof *out_point);
	for (k = 0; k < 3; k++)
	{
		from[k] = origin[k];
		d[k] = direction[k];
	}
	length = sqrt (_lrg_mv_dot (d, d));
	if (!isfinite (origin[0]) || !isfinite (origin[1]) || !isfinite (origin[2]) || !_lrg_mv_normalize (d))
		return FALSE;
	if (!_lrg_sculpt_core_ray (self->core, from, d, &triangle, &u, &v, &nearest))
		return FALSE;
	out_point->triangle = triangle;
	out_point->u = (gfloat) u;
	out_point->v = (gfloat) v;
	positions = lrg_mesh_data_get_positions (self->core->mesh, NULL);
	c = lrg_mesh_data_get_indices (self->core->mesh, NULL) + (gsize) triangle * 3;
	_lrg_mv_triangle (positions + (gsize) c[0] * 3, positions + (gsize) c[1] * 3, positions + (gsize) c[2] * 3,
	                  face);
	_lrg_mv_normalize (face);
	lrg_mesh_data_interpolate (self->core->mesh, LRG_MESH_ATTRIBUTE_NORMAL, triangle, out_point->u, out_point->v,
	                           normal);
	for (k = 0; k < 3; k++)
		smooth[k] = normal[k];
	if (!_lrg_mv_normalize (smooth))
		memcpy (smooth, face, sizeof smooth);
	for (k = 0; k < 3; k++)
	{
		out_point->position[k] = (gfloat) (origin[k] + d[k] * nearest);
		out_point->normal[k] = (gfloat) smooth[k];
		out_point->face_normal[k] = (gfloat) face[k];
	}
	/* in units of the direction's length, as other rays */
	out_point->distance = (gfloat) (nearest / length);
	return TRUE;
}
