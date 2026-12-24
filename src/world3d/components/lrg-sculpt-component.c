/* lrg-sculpt-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSculptComponent.  The mesh renderer of the entity draws the sculpt
 * (LrgMeshLive), so materials, shadows, layers and everything that reads its
 * mesh keep working.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>

#include "lrg-sculpt-component.h"
#include "lrg-collider-component3d.h"
#include "lrg-collider-component3d-private.h"
#include "lrg-mesh-renderer-component.h"
#include "lrg-mesh-renderer-component-private.h"
#include "lrg-sculpt-parts-private.h"
#include "../lrg-entity3d.h"
#include "../../modelling/lrg-mesh-sculpt-private.h"
#include "../../modelling/lrg-sdf-mesher.h"
#include "../../modelling/lrg-sdf-shape.h"

/* A collider being made on another thread, from copies. */
typedef struct
{
	GArray           *positions;
	GArray           *indices;
	gboolean          convex;
	gfloat            scale[3];
	GThread          *thread;
	LrgPhysicsShape  *shape;
	gint              done;
} ColliderJob;

struct _LrgSculptComponent
{
	LrgComponent              parent_instance;

	gchar                    *file;
	gboolean                  waiting;        /* for the model of the entity */
	gfloat                    collider_interval;
	gboolean                  collider_thread;

	LrgSculptSettings        *settings;
	LrgMeshSculpt            *sculpt;
	LrgMeshData              *base;           /* what the sculpt began as */
	LrgSculptParts           *parts;
	LrgMeshRendererComponent *renderer;       /* that draws it; weak */

	gboolean                  stroking;
	gfloat                    plane[4];       /* a holding brush moves on it */
	guint64                   collider_serial; /* the colliders have this shape */
	gfloat                    since_collider;
	ColliderJob              *job;
};

enum
{
	PROP_0,
	PROP_SCULPT_PATH,
	PROP_COLLIDER_INTERVAL,
	PROP_COLLIDER_THREAD,
	N_PROPS
};

enum
{
	SIGNAL_STROKE_FINISHED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (LrgSculptComponent, lrg_sculpt_component, LRG_TYPE_COMPONENT)

/* ==========================================================================
 * Drawing
 * ========================================================================== */

static const LrgMeshData *
live_get_mesh (gpointer data)
{
	return lrg_mesh_sculpt_get_mesh (LRG_SCULPT_COMPONENT (data)->sculpt);
}

static gboolean
live_get_bounds (gpointer          data,
                 LrgBoundingBox3D *out)
{
	return _lrg_sculpt_parts_get_bounds (LRG_SCULPT_COMPONENT (data)->sculpt, out);
}

static guint
live_get_n_parts (gpointer data)
{
	LrgSculptComponent *self = LRG_SCULPT_COMPONENT (data);

	if (self->parts == NULL)
		self->parts = _lrg_sculpt_parts_new (self->sculpt);
	return _lrg_sculpt_parts_update (self->parts);
}

static gboolean
live_get_part (gpointer           data,
               guint              index,
               GrlMesh          **mesh,
               guint             *material_slot,
               LrgBoundingBox3D  *bounds)
{
	return _lrg_sculpt_parts_get (LRG_SCULPT_COMPONENT (data)->parts, index, mesh, material_slot, bounds);
}

static guint64
live_get_revision (gpointer data)
{
	return lrg_mesh_sculpt_get_revision (LRG_SCULPT_COMPONENT (data)->sculpt);
}

static const LrgMeshLive live = { live_get_mesh, live_get_revision, live_get_bounds, live_get_n_parts, live_get_part };

void
_lrg_sculpt_component_get_counts (gpointer  component,
                                  guint64  *bytes,
                                  guint    *buffers)
{
	LrgSculptComponent *self = LRG_SCULPT_COMPONENT (component);

	*bytes = 0;
	*buffers = 0;
	if (self->parts != NULL)
		_lrg_sculpt_parts_get_counts (self->parts, bytes, buffers);
}

/* Lets the mesh renderer of the entity draw the sculpt, or its own mesh
 * again. */
static void
connect_renderer (LrgSculptComponent *self)
{
	LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgMeshRendererComponent *renderer = NULL;

	if (self->sculpt != NULL && entity != NULL && lrg_component_get_enabled (LRG_COMPONENT (self)))
		renderer = (LrgMeshRendererComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	if (renderer == self->renderer)
		return;
	if (self->renderer != NULL)
	{
		_lrg_mesh_renderer_component_set_live (self->renderer, NULL, NULL);
		g_object_remove_weak_pointer (G_OBJECT (self->renderer), (gpointer *) &self->renderer);
	}
	self->renderer = renderer;
	if (renderer != NULL)
	{
		g_object_add_weak_pointer (G_OBJECT (renderer), (gpointer *) &self->renderer);
		_lrg_mesh_renderer_component_set_live (renderer, &live, self);
	}
}

static void
rebuild_colliders (LrgSculptComponent *self);

static void
show_sculpt (LrgSculptComponent *self,
             LrgMeshSculpt      *sculpt)
{
	g_clear_pointer (&self->parts, _lrg_sculpt_parts_free);
	self->stroking = FALSE;
	if (sculpt == NULL)
	{
		/* while the renderer still finds it */
		LrgMeshSculpt *old = self->sculpt;

		self->sculpt = NULL;
		connect_renderer (self);
		g_clear_object (&old);
		/* the colliders are still those of the sculpt */
		if (self->collider_interval >= 0.0f)
			rebuild_colliders (self);
		return;
	}
	if (g_set_object (&self->sculpt, sculpt) && self->renderer != NULL)
		_lrg_mesh_renderer_component_set_live (self->renderer, &live, self);   /* another mesh */
	connect_renderer (self);
	/* no shape has this number: a sculpt nobody touched yet has 0 */
	self->collider_serial = G_MAXUINT64;
	self->since_collider = G_MAXFLOAT;
}

/* ==========================================================================
 * Where the mesh comes from
 * ========================================================================== */

/* A flat sheet with something to sculpt in it. */
static LrgMeshData *
new_sheet (gfloat width,
           gfloat depth)
{
	const guint  n = 48;
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        x;
	guint        z;

	for (z = 0; z <= n; z++)
		for (x = 0; x <= n; x++)
		{
			const gfloat uv[2] = { (gfloat) x / (gfloat) n, (gfloat) z / (gfloat) n };
			guint        v = lrg_mesh_data_add_vertex (mesh, (uv[0] - 0.5f) * width, 0.0f, (uv[1] - 0.5f) * depth);

			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, v, uv);
		}
	for (z = 0; z < n; z++)
		for (x = 0; x < n; x++)
			lrg_mesh_data_add_quad (mesh, z * (n + 1) + x, (z + 1) * (n + 1) + x, (z + 1) * (n + 1) + x + 1,
			                        z * (n + 1) + x + 1);
	return mesh;
}

/* A built-in shape with even triangles; the ones raylib makes have far too
 * few, and long ones. */
static LrgMeshData *
mesh_from_primitive (LrgMeshRendererComponent  *renderer,
                     GError                   **error)
{
	g_autoptr(LrgSdfShape)  shape = NULL;
	g_autoptr(LrgSdfMesher) mesher = NULL;
	gfloat                  size[3];
	gfloat                  radius;
	gfloat                  height;
	gfloat                  major;
	gfloat                  minor;
	gfloat                  longest;

	lrg_mesh_renderer_component_get_size (renderer, size);
	g_object_get (renderer, "radius", &radius, "height", &height, "major-radius", &major, "minor-radius", &minor, NULL);
	switch (lrg_mesh_renderer_component_get_primitive (renderer))
	{
	case LRG_PRIMITIVE_CUBE:
		shape = lrg_sdf_shape_new (LRG_SDF_SHAPE_BOX);
		lrg_sdf_shape_set_vector (shape, "size", size[0], size[1], size[2]);
		longest = MAX (size[0], MAX (size[1], size[2]));
		break;
	case LRG_PRIMITIVE_UV_SPHERE:
	case LRG_PRIMITIVE_ICO_SPHERE:
		shape = lrg_sdf_shape_new (LRG_SDF_SHAPE_SPHERE);
		lrg_sdf_shape_set_param (shape, "radius", radius);
		longest = 2.0f * radius;
		break;
	case LRG_PRIMITIVE_CYLINDER:
	case LRG_PRIMITIVE_CONE:
		shape = lrg_sdf_shape_new (lrg_mesh_renderer_component_get_primitive (renderer) == LRG_PRIMITIVE_CONE
		                           ? LRG_SDF_SHAPE_CONE : LRG_SDF_SHAPE_CYLINDER);
		lrg_sdf_shape_set_param (shape, "radius", radius);
		if (lrg_mesh_renderer_component_get_primitive (renderer) == LRG_PRIMITIVE_CONE)
			lrg_sdf_shape_set_param (shape, "radius2", 0.0f);
		lrg_sdf_shape_set_param (shape, "height", height);
		longest = MAX (2.0f * radius, height);
		break;
	case LRG_PRIMITIVE_TORUS:
		shape = lrg_sdf_shape_new (LRG_SDF_SHAPE_TORUS);
		lrg_sdf_shape_set_param (shape, "radius", major);
		lrg_sdf_shape_set_param (shape, "radius2", minor);
		longest = 2.0f * (major + minor);
		break;
	case LRG_PRIMITIVE_PLANE:
	case LRG_PRIMITIVE_GRID:
		return new_sheet (size[0], size[2]);
	default:
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
		                     "a flat shape cannot be sculpted");
		return NULL;
	}
	mesher = lrg_sdf_mesher_new ();
	lrg_sdf_mesher_set_cell_size (mesher, MAX (longest, 1e-4f) / 48.0f);
	lrg_sdf_mesher_set_sharp (mesher, TRUE);
	return lrg_sdf_mesher_build_shape (mesher, shape, error);
}

/* A copy of the mesh the renderer of the entity has of its own. */
static LrgMeshData *
get_base (LrgSculptComponent  *self,
          GError             **error)
{
	LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgMeshRendererComponent *renderer = NULL;
	const LrgMeshData        *mesh;
	GrlModel                 *model;

	if (entity != NULL)
		renderer = (LrgMeshRendererComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	if (renderer == NULL)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
		                     "sculpt3d needs a mesh renderer on its entity");
		return NULL;
	}
	mesh = lrg_mesh_renderer_component_get_mesh_data (renderer);
	if (mesh != NULL)
		return lrg_mesh_data_copy (mesh);
	model = lrg_mesh_renderer_component_get_model (renderer);
	if (model != NULL)
		return lrg_mesh_data_new_from_model (model, error);
	if (lrg_mesh_renderer_component_get_mesh_asset (renderer) != NULL)
	{
		/* not one of the mesh errors: whoever starts it may try again */
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_INITIALIZED,
		             "the model %s is not loaded (yet)", lrg_mesh_renderer_component_get_mesh_asset (renderer));
		return NULL;
	}
	return mesh_from_primitive (renderer, error);
}

gboolean
lrg_sculpt_component_start (LrgSculptComponent  *self,
                            GError             **error)
{
	g_autoptr(LrgMeshData)   base = NULL;
	g_autoptr(LrgMeshSculpt) sculpt = NULL;
	g_autoptr(GBytes)        saved = NULL;

	g_return_val_if_fail (LRG_IS_SCULPT_COMPONENT (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (self->sculpt != NULL)
	{
		connect_renderer (self);
		return TRUE;
	}
	if (self->file != NULL)
	{
		gchar *contents = NULL;
		gsize  length = 0;

		if (!g_file_get_contents (self->file, &contents, &length, error))
			return FALSE;
		saved = g_bytes_new_take (contents, length);
		/* all of it, or the difference from the mesh of the entity */
		sculpt = lrg_mesh_sculpt_new_from_bytes (saved, NULL, NULL);
	}
	if (sculpt == NULL)
	{
		base = get_base (self, error);
		if (base == NULL)
			return FALSE;
		sculpt = saved != NULL ? lrg_mesh_sculpt_new_from_bytes (saved, base, error) : lrg_mesh_sculpt_new (base, error);
		if (sculpt == NULL)
			return FALSE;
	}
	g_clear_pointer (&self->base, lrg_mesh_data_free);
	self->base = (LrgMeshData *) g_steal_pointer (&base);
	lrg_mesh_sculpt_set_settings (sculpt, self->settings);
	show_sculpt (self, sculpt);
	/* the colliders were made from the same mesh, unless it was saved */
	if (saved == NULL)
		self->collider_serial = lrg_mesh_sculpt_get_revision (sculpt);
	return TRUE;
}

/* ==========================================================================
 * Spaces
 * ========================================================================== */

gboolean
lrg_sculpt_component_world_to_local (LrgSculptComponent *self,
                                     const gfloat       *vector,
                                     gboolean            is_direction,
                                     gfloat             *out)
{
	LrgEntity3D  *entity;
	const gfloat *m;
	gdouble       v[3];
	gdouble       det;
	gint          k;

	g_return_val_if_fail (LRG_IS_SCULPT_COMPONENT (self), FALSE);
	g_return_val_if_fail (vector != NULL && out != NULL, FALSE);

	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	if (entity == NULL)
	{
		memmove (out, vector, 3 * sizeof (gfloat));
		return TRUE;
	}
	/* column by column: solves m * out = v */
	m = lrg_entity3d_peek_world_matrix (entity);
	for (k = 0; k < 3; k++)
		v[k] = (gdouble) vector[k] - (is_direction ? 0.0 : m[12 + k]);
	det = (gdouble) m[0] * ((gdouble) m[5] * m[10] - (gdouble) m[9] * m[6]) -
	      (gdouble) m[4] * ((gdouble) m[1] * m[10] - (gdouble) m[9] * m[2]) +
	      (gdouble) m[8] * ((gdouble) m[1] * m[6] - (gdouble) m[5] * m[2]);
	if (!(fabs (det) > 1e-30) || !isfinite (det))
		return FALSE;
	out[0] = (gfloat) ((v[0] * ((gdouble) m[5] * m[10] - (gdouble) m[9] * m[6]) -
	                    (gdouble) m[4] * (v[1] * m[10] - (gdouble) m[9] * v[2]) +
	                    (gdouble) m[8] * (v[1] * m[6] - (gdouble) m[5] * v[2])) / det);
	out[1] = (gfloat) (((gdouble) m[0] * (v[1] * m[10] - (gdouble) m[9] * v[2]) -
	                    v[0] * ((gdouble) m[1] * m[10] - (gdouble) m[9] * m[2]) +
	                    (gdouble) m[8] * ((gdouble) m[1] * v[2] - v[1] * m[2])) / det);
	out[2] = (gfloat) (((gdouble) m[0] * ((gdouble) m[5] * v[2] - v[1] * m[6]) -
	                    (gdouble) m[4] * ((gdouble) m[1] * v[2] - v[1] * m[2]) +
	                    v[0] * ((gdouble) m[1] * m[6] - (gdouble) m[5] * m[2])) / det);
	return isfinite (out[0]) && isfinite (out[1]) && isfinite (out[2]);
}

/* A direction of the mesh in the world; a normal goes by the inverse
 * transpose, which is what world_to_local() applied twice is not, so it is
 * done here. */
static void
normal_to_world (LrgSculptComponent *self,
                 gfloat             *normal)
{
	static const gfloat axes[3][3] = { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } };
	gfloat              columns[3][3];
	gfloat              out[3];
	gfloat              length;
	gint                k;

	for (k = 0; k < 3; k++)
		if (!lrg_sculpt_component_world_to_local (self, axes[k], TRUE, columns[k]))
			return;
	for (k = 0; k < 3; k++)
		out[k] = columns[k][0] * normal[0] + columns[k][1] * normal[1] + columns[k][2] * normal[2];
	length = sqrtf (out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
	for (k = 0; k < 3 && length > 0.0f; k++)
		normal[k] = out[k] / length;
}

/* A ray of the world in the space of the mesh. */
static gboolean
get_local_ray (LrgSculptComponent *self,
               const gfloat       *origin,
               const gfloat       *direction,
               gfloat             *out_origin,
               gfloat             *out_direction)
{
	g_autoptr(GError) error = NULL;

	if (!lrg_sculpt_component_start (self, &error))
	{
		g_debug ("LrgSculptComponent: %s", error->message);
		return FALSE;
	}
	return lrg_sculpt_component_world_to_local (self, origin, FALSE, out_origin) &&
	       lrg_sculpt_component_world_to_local (self, direction, TRUE, out_direction);
}

gboolean
lrg_sculpt_component_pick (LrgSculptComponent *self,
                           const gfloat       *origin,
                           const gfloat       *direction,
                           LrgMeshPoint       *out_point)
{
	LrgEntity3D  *entity;
	LrgMeshPoint  point;
	gfloat        from[3];
	gfloat        way[3];

	g_return_val_if_fail (LRG_IS_SCULPT_COMPONENT (self), FALSE);
	g_return_val_if_fail (origin != NULL && direction != NULL, FALSE);

	if (!get_local_ray (self, origin, direction, from, way) ||
	    !lrg_mesh_sculpt_ray_cast (self->sculpt, from, way, &point))
		return FALSE;
	if (out_point == NULL)
		return TRUE;
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	if (entity != NULL)
	{
		lrg_entity3d_transform_point (entity, point.position, point.position);
		normal_to_world (self, point.normal);
		normal_to_world (self, point.face_normal);
	}
	*out_point = point;
	return TRUE;
}

/* ==========================================================================
 * Strokes
 * ========================================================================== */

gboolean
lrg_sculpt_component_begin_stroke (LrgSculptComponent *self,
                                   const gfloat       *origin,
                                   const gfloat       *direction,
                                   gfloat              pressure)
{
	LrgMeshPoint point;
	gfloat       from[3];
	gfloat       way[3];
	gint         k;

	g_return_val_if_fail (LRG_IS_SCULPT_COMPONENT (self), FALSE);
	g_return_val_if_fail (origin != NULL && direction != NULL, FALSE);
	g_return_val_if_fail (!self->stroking, FALSE);

	if (!get_local_ray (self, origin, direction, from, way) || self->sculpt->in_stroke ||
	    !lrg_mesh_sculpt_ray_cast (self->sculpt, from, way, &point))
		return FALSE;
	self->plane[3] = 0.0f;
	for (k = 0; k < 3; k++)
	{
		self->plane[k] = way[k];
		self->plane[3] += way[k] * point.position[k];
	}
	self->stroking = TRUE;
	lrg_mesh_sculpt_begin_stroke (self->sculpt);
	lrg_mesh_sculpt_stroke_to (self->sculpt, point.position, pressure);
	return TRUE;
}

gboolean
lrg_sculpt_component_continue_stroke (LrgSculptComponent *self,
                                      const gfloat       *origin,
                                      const gfloat       *direction,
                                      gfloat              pressure)
{
	LrgMeshPoint point;
	gfloat       from[3];
	gfloat       way[3];
	gint         k;

	g_return_val_if_fail (LRG_IS_SCULPT_COMPONENT (self), FALSE);
	g_return_val_if_fail (origin != NULL && direction != NULL, FALSE);

	if (!self->stroking || !self->sculpt->in_stroke || !get_local_ray (self, origin, direction, from, way))
		return FALSE;
	switch (self->settings->brush)
	{
	case LRG_SCULPT_BRUSH_GRAB:
	case LRG_SCULPT_BRUSH_ELASTIC_GRAB:
	case LRG_SCULPT_BRUSH_SNAKE_HOOK:
	case LRG_SCULPT_BRUSH_THUMB:
	case LRG_SCULPT_BRUSH_TWIST:
	{
		gfloat height = self->plane[3];
		gfloat slope = 0.0f;

		for (k = 0; k < 3; k++)
		{
			height -= self->plane[k] * from[k];
			slope += self->plane[k] * way[k];
		}
		if (!(slope > 0.0f) || !(height > 0.0f))
			return FALSE;
		for (k = 0; k < 3; k++)
			point.position[k] = from[k] + way[k] * height / slope;
		if (!isfinite (point.position[0]) || !isfinite (point.position[1]) || !isfinite (point.position[2]))
			return FALSE;
		break;
	}
	default:
		if (!lrg_mesh_sculpt_ray_cast (self->sculpt, from, way, &point))
			return FALSE;
		break;
	}
	return lrg_mesh_sculpt_stroke_to (self->sculpt, point.position, pressure) > 0;
}

static void
announce (LrgSculptComponent *self)
{
	LrgSculptStroke *stroke = lrg_mesh_sculpt_get_last_stroke (self->sculpt);

	if (stroke != NULL)
	{
		g_autoptr(LrgSculptStroke) keep = (LrgSculptStroke *) g_object_ref (stroke);

		g_signal_emit (self, signals[SIGNAL_STROKE_FINISHED], 0, keep);
	}
}

void
lrg_sculpt_component_end_stroke (LrgSculptComponent *self)
{
	g_return_if_fail (LRG_IS_SCULPT_COMPONENT (self));

	if (!self->stroking)
		return;
	self->stroking = FALSE;
	/* somebody else who has the sculpt may have ended it */
	if (!self->sculpt->in_stroke)
		return;
	lrg_mesh_sculpt_end_stroke (self->sculpt);
	announce (self);
}

void
lrg_sculpt_component_cancel_stroke (LrgSculptComponent *self)
{
	g_return_if_fail (LRG_IS_SCULPT_COMPONENT (self));

	if (!self->stroking)
		return;
	self->stroking = FALSE;
	if (self->sculpt->in_stroke)
		lrg_mesh_sculpt_cancel_stroke (self->sculpt);
}

gboolean
lrg_sculpt_component_dent (LrgSculptComponent *self,
                           const gfloat       *point,
                           const gfloat       *direction,
                           gfloat              radius,
                           gfloat              depth)
{
	g_autoptr(LrgSculptSettings) dent = NULL;
	gfloat                       center[3];
	gfloat                       way[3];
	gfloat                       local[3];
	gfloat                       length;
	gfloat                       shrink;
	guint                        n;
	gint                         k;

	g_return_val_if_fail (LRG_IS_SCULPT_COMPONENT (self), FALSE);
	g_return_val_if_fail (point != NULL && direction != NULL, FALSE);
	g_return_val_if_fail (isfinite (radius) && radius > 0.0f && isfinite (depth), FALSE);

	length = sqrtf (direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	if (self->stroking || !(length > 0.0f) || !isfinite (length))
		return FALSE;
	for (k = 0; k < 3; k++)
		way[k] = direction[k] / length;
	if (!get_local_ray (self, point, way, center, local))
		return FALSE;
	/* the size along the push stands for a scale that is not even */
	shrink = sqrtf (local[0] * local[0] + local[1] * local[1] + local[2] * local[2]);
	for (k = 0; k < 3; k++)
		local[k] *= depth;
	/* detail and symmetry of the brush are the player's, not the hit's */
	dent = lrg_sculpt_settings_new_for_brush (LRG_SCULPT_BRUSH_GRAB);
	g_object_set (dent, "radius", CLAMP (radius * shrink, 1e-6f, 1e6f), "detail", self->settings->detail,
	              "detail-mode", self->settings->detail_mode, "max-vertices", self->settings->max_vertices, NULL);
	lrg_mesh_sculpt_set_settings (self->sculpt, dent);
	n = lrg_mesh_sculpt_apply (self->sculpt, center, local);
	lrg_mesh_sculpt_set_settings (self->sculpt, self->settings);
	if (n > 0)
		announce (self);
	return n > 0;
}

gboolean
lrg_sculpt_component_apply_stroke (LrgSculptComponent *self,
                                   LrgSculptStroke    *stroke)
{
	g_autoptr(GError) error = NULL;

	g_return_val_if_fail (LRG_IS_SCULPT_COMPONENT (self), FALSE);
	g_return_val_if_fail (LRG_IS_SCULPT_STROKE (stroke), FALSE);
	g_return_val_if_fail (!self->stroking, FALSE);

	if (!lrg_sculpt_component_start (self, &error))
	{
		g_debug ("LrgSculptComponent: %s", error->message);
		return FALSE;
	}
	return lrg_mesh_sculpt_apply_stroke (self->sculpt, stroke);
}

gboolean
lrg_sculpt_component_undo (LrgSculptComponent *self)
{
	g_return_val_if_fail (LRG_IS_SCULPT_COMPONENT (self), FALSE);

	return self->sculpt != NULL && !self->stroking && lrg_mesh_sculpt_undo (self->sculpt);
}

gboolean
lrg_sculpt_component_redo (LrgSculptComponent *self)
{
	g_return_val_if_fail (LRG_IS_SCULPT_COMPONENT (self), FALSE);

	return self->sculpt != NULL && !self->stroking && lrg_mesh_sculpt_redo (self->sculpt);
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

GBytes *
lrg_sculpt_component_save (LrgSculptComponent *self)
{
	g_return_val_if_fail (LRG_IS_SCULPT_COMPONENT (self), NULL);
	g_return_val_if_fail (!self->stroking, NULL);

	return self->sculpt != NULL ? lrg_mesh_sculpt_save (self->sculpt, self->base) : NULL;
}

gboolean
lrg_sculpt_component_load (LrgSculptComponent  *self,
                           GBytes              *bytes,
                           GError             **error)
{
	g_autoptr(LrgMeshData)   base = NULL;
	g_autoptr(LrgMeshSculpt) sculpt = NULL;

	g_return_val_if_fail (LRG_IS_SCULPT_COMPONENT (self), FALSE);
	g_return_val_if_fail (bytes != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	sculpt = lrg_mesh_sculpt_new_from_bytes (bytes, NULL, NULL);
	if (sculpt == NULL)
	{
		if (self->base == NULL)
		{
			base = get_base (self, error);
			if (base == NULL)
				return FALSE;
		}
		sculpt = lrg_mesh_sculpt_new_from_bytes (bytes, self->base != NULL ? self->base : base, error);
		if (sculpt == NULL)
			return FALSE;
		if (base != NULL)
			self->base = (LrgMeshData *) g_steal_pointer (&base);
	}
	else
		g_clear_pointer (&self->base, lrg_mesh_data_free);
	lrg_mesh_sculpt_set_settings (sculpt, self->settings);
	if (self->sculpt != NULL)
		_lrg_mesh_sculpt_take_limits (sculpt, self->sculpt);
	show_sculpt (self, sculpt);
	return TRUE;
}

/* ==========================================================================
 * The rest
 * ========================================================================== */

static gpointer
make_collider (gpointer data)
{
	ColliderJob *job = (ColliderJob *) data;

	job->shape = job->convex
	           ? lrg_physics_shape_new_convex_hull ((const gfloat *) (gpointer) job->positions->data,
	                                                job->positions->len, 0.0f, NULL)
	           : lrg_physics_shape_new_triangle_mesh ((const gfloat *) (gpointer) job->positions->data,
	                                                  job->positions->len,
	                                                  (const guint *) (gpointer) job->indices->data,
	                                                  job->indices->len, NULL);
	g_atomic_int_set (&job->done, 1);
	return NULL;
}

/* Waits for a collider that is being made and forgets it. */
static void
drop_job (LrgSculptComponent *self)
{
	ColliderJob *job = self->job;

	if (job == NULL)
		return;
	self->job = NULL;
	g_thread_join (job->thread);
	g_array_unref (job->positions);
	g_array_unref (job->indices);
	g_clear_object (&job->shape);
	g_free (job);
}

/* The colliders of the entity that take its mesh. */
static GPtrArray *
get_colliders (LrgSculptComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	GPtrArray   *all;
	guint        i;

	if (entity == NULL)
		return g_ptr_array_new ();
	all = lrg_entity3d_get_components_of_type (entity, LRG_TYPE_COLLIDER_COMPONENT3D);
	for (i = all->len; i-- > 0; )
	{
		LrgCollider3DKind kind = lrg_collider_component3d_get_kind (
			LRG_COLLIDER_COMPONENT3D (g_ptr_array_index (all, i)));

		if (kind != LRG_COLLIDER3D_MESH && kind != LRG_COLLIDER3D_CONVEX)
			g_ptr_array_remove_index (all, i);
	}
	return all;
}

/* Makes the colliders again from the mesh the renderer has now. */
static void
rebuild_colliders (LrgSculptComponent *self)
{
	g_autoptr(GPtrArray) colliders = NULL;
	guint                i;

	drop_job (self);
	colliders = get_colliders (self);
	for (i = 0; i < colliders->len; i++)
		lrg_collider_component3d_rebuild (LRG_COLLIDER_COMPONENT3D (g_ptr_array_index (colliders, i)));
}

void
lrg_sculpt_component_refresh_collider (LrgSculptComponent *self)
{
	g_return_if_fail (LRG_IS_SCULPT_COMPONENT (self));

	if (self->sculpt == NULL)
		return;
	self->collider_serial = lrg_mesh_sculpt_get_revision (self->sculpt);
	self->since_collider = 0.0f;
	rebuild_colliders (self);
}

/* Begins to make the collider on another thread; only for one of them. */
static gboolean
start_job (LrgSculptComponent *self)
{
	g_autoptr(GPtrArray)  colliders = get_colliders (self);
	const LrgMeshData    *mesh = lrg_mesh_sculpt_get_mesh (self->sculpt);
	const gfloat         *positions;
	const guint32        *indices;
	ColliderJob          *job;
	gsize                 n_floats;
	gsize                 n_indices;
	guint                 i;

	if (colliders->len != 1)
		return FALSE;
	positions = lrg_mesh_data_get_positions (mesh, &n_floats);
	indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	job = g_new0 (ColliderJob, 1);
	job->convex = lrg_collider_component3d_get_kind (LRG_COLLIDER_COMPONENT3D (g_ptr_array_index (colliders, 0))) ==
	              LRG_COLLIDER3D_CONVEX;
	lrg_entity3d_get_world_scale (lrg_component_get_entity (LRG_COMPONENT (self)), job->scale);
	job->positions = g_array_sized_new (FALSE, FALSE, sizeof (gfloat), (guint) n_floats);
	g_array_append_vals (job->positions, positions, (guint) n_floats);
	for (i = 0; i < n_floats; i++)
		g_array_index (job->positions, gfloat, i) *= fabsf (job->scale[i % 3]);
	job->indices = g_array_sized_new (FALSE, FALSE, sizeof (guint32), (guint) n_indices);
	g_array_append_vals (job->indices, indices, (guint) n_indices);
	job->thread = g_thread_try_new ("lrg-sculpt-collider", make_collider, job, NULL);
	if (job->thread == NULL)
	{
		g_array_unref (job->positions);
		g_array_unref (job->indices);
		g_free (job);
		return FALSE;
	}
	self->job = job;
	self->collider_serial = lrg_mesh_sculpt_get_revision (self->sculpt);
	self->since_collider = 0.0f;
	return TRUE;
}

/* Hands a finished collider over. */
static void
finish_job (LrgSculptComponent *self)
{
	g_autoptr(GPtrArray) colliders = NULL;

	if (self->job == NULL || !g_atomic_int_get (&self->job->done))
		return;
	colliders = get_colliders (self);
	if (colliders->len == 1 && self->job->shape != NULL)
		_lrg_collider_component3d_rebuild_with (LRG_COLLIDER_COMPONENT3D (g_ptr_array_index (colliders, 0)),
		                                        self->job->shape, self->job->scale);
	drop_job (self);
}

/* Whether the renderer of the entity has loaded what it shows. */
static gboolean
has_mesh (LrgSculptComponent *self)
{
	LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgMeshRendererComponent *renderer = NULL;

	if (entity != NULL)
		renderer = (LrgMeshRendererComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	return renderer == NULL || lrg_mesh_renderer_component_get_mesh_data (renderer) != NULL ||
	       lrg_mesh_renderer_component_get_model (renderer) != NULL ||
	       lrg_mesh_renderer_component_get_mesh_asset (renderer) == NULL;
}

static void
lrg_sculpt_component_fixed_update (LrgComponent *component,
                                   gfloat        delta)
{
	LrgSculptComponent *self = LRG_SCULPT_COMPONENT (component);
	g_autoptr(GError)   error = NULL;

	/* without reading the file again at every step */
	if (self->sculpt == NULL && self->waiting && !has_mesh (self))
		return;
	self->waiting = FALSE;
	if (self->sculpt == NULL && self->file != NULL && !lrg_sculpt_component_start (self, &error))
	{
		/* the mesh of the entity is still on its way */
		self->waiting = g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_INITIALIZED);
		if (self->waiting)
			return;
		/* once: it will not get better by itself */
		g_warning ("sculpt3d: %s", error->message);
		g_clear_pointer (&self->file, g_free);
	}
	if (self->sculpt == NULL)
		return;
	/* a renderer that came later */
	connect_renderer (self);
	finish_job (self);
	self->since_collider += delta;
	if (self->job == NULL && self->collider_interval >= 0.0f && self->since_collider >= self->collider_interval &&
	    self->collider_serial != lrg_mesh_sculpt_get_revision (self->sculpt) &&
	    !(self->collider_thread && start_job (self)))
		lrg_sculpt_component_refresh_collider (self);
}

static void
lrg_sculpt_component_attached (LrgComponent *component,
                               LrgEntity3D  *entity)
{
	connect_renderer (LRG_SCULPT_COMPONENT (component));
}

static void
lrg_sculpt_component_detached (LrgComponent *component,
                               LrgEntity3D  *entity)
{
	LrgSculptComponent *self = LRG_SCULPT_COMPONENT (component);

	if (self->renderer == NULL)
		return;
	_lrg_mesh_renderer_component_set_live (self->renderer, NULL, NULL);
	g_object_remove_weak_pointer (G_OBJECT (self->renderer), (gpointer *) &self->renderer);
	self->renderer = NULL;
}

static void
enabled_changed (LrgSculptComponent *self)
{
	connect_renderer (self);
}

void
lrg_sculpt_component_set_sculpt (LrgSculptComponent *self,
                                 LrgMeshSculpt      *sculpt)
{
	g_return_if_fail (LRG_IS_SCULPT_COMPONENT (self));
	g_return_if_fail (sculpt == NULL || LRG_IS_MESH_SCULPT (sculpt));

	if (sculpt == self->sculpt)
		return;
	if (sculpt != NULL)
		g_set_object (&self->settings, lrg_mesh_sculpt_get_settings (sculpt));
	g_clear_pointer (&self->base, lrg_mesh_data_free);
	show_sculpt (self, sculpt);
}

LrgMeshSculpt *
lrg_sculpt_component_get_sculpt (LrgSculptComponent *self)
{
	g_return_val_if_fail (LRG_IS_SCULPT_COMPONENT (self), NULL);

	return self->sculpt;
}

LrgSculptSettings *
lrg_sculpt_component_get_settings (LrgSculptComponent *self)
{
	g_return_val_if_fail (LRG_IS_SCULPT_COMPONENT (self), NULL);

	return self->settings;
}

void
lrg_sculpt_component_set_settings (LrgSculptComponent *self,
                                   LrgSculptSettings  *settings)
{
	g_return_if_fail (LRG_IS_SCULPT_COMPONENT (self));
	g_return_if_fail (LRG_IS_SCULPT_SETTINGS (settings));

	g_set_object (&self->settings, settings);
	if (self->sculpt != NULL)
		lrg_mesh_sculpt_set_settings (self->sculpt, settings);
}

LrgSculptComponent *
lrg_sculpt_component_new (void)
{
	return (LrgSculptComponent *) g_object_new (LRG_TYPE_SCULPT_COMPONENT, NULL);
}

static void
lrg_sculpt_component_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgSculptComponent *self = LRG_SCULPT_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SCULPT_PATH:
		g_value_set_string (value, self->file);
		break;
	case PROP_COLLIDER_INTERVAL:
		g_value_set_float (value, self->collider_interval);
		break;
	case PROP_COLLIDER_THREAD:
		g_value_set_boolean (value, self->collider_thread);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_sculpt_component_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgSculptComponent *self = LRG_SCULPT_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SCULPT_PATH:
		if (g_set_str (&self->file, g_value_get_string (value) != NULL && *g_value_get_string (value) != '\0'
		                            ? g_value_get_string (value) : NULL))
			g_object_notify_by_pspec (object, pspec);
		break;
	case PROP_COLLIDER_INTERVAL:
		if (self->collider_interval != g_value_get_float (value))
		{
			self->collider_interval = g_value_get_float (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	case PROP_COLLIDER_THREAD:
		if (self->collider_thread != g_value_get_boolean (value))
		{
			self->collider_thread = g_value_get_boolean (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_sculpt_component_dispose (GObject *object)
{
	LrgSculptComponent *self = LRG_SCULPT_COMPONENT (object);

	lrg_sculpt_component_detached (LRG_COMPONENT (self), NULL);
	drop_job (self);
	g_clear_pointer (&self->parts, _lrg_sculpt_parts_free);
	g_clear_object (&self->sculpt);
	g_clear_object (&self->settings);

	G_OBJECT_CLASS (lrg_sculpt_component_parent_class)->dispose (object);
}

static void
lrg_sculpt_component_finalize (GObject *object)
{
	LrgSculptComponent *self = LRG_SCULPT_COMPONENT (object);

	g_free (self->file);
	g_clear_pointer (&self->base, lrg_mesh_data_free);

	G_OBJECT_CLASS (lrg_sculpt_component_parent_class)->finalize (object);
}

static void
lrg_sculpt_component_class_init (LrgSculptComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->dispose = lrg_sculpt_component_dispose;
	object_class->finalize = lrg_sculpt_component_finalize;
	object_class->get_property = lrg_sculpt_component_get_property;
	object_class->set_property = lrg_sculpt_component_set_property;
	component_class->attached_entity = lrg_sculpt_component_attached;
	component_class->detached_entity = lrg_sculpt_component_detached;
	component_class->fixed_update = lrg_sculpt_component_fixed_update;

	/**
	 * LrgSculptComponent:sculpt-path:
	 *
	 * A saved sculpt or a .rmesh file to start from, for sculpts that come
	 * with a level.  The first fixed update loads it.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SCULPT_PATH] = g_param_spec_string ("sculpt-path", NULL, "Saved sculpt to start from", NULL, rw);

	/**
	 * LrgSculptComponent:collider-interval:
	 *
	 * The least time in seconds between two rebuilds of the mesh colliders
	 * of the entity while the shape changes; 0 for every fixed update, below
	 * 0 for only when lrg_sculpt_component_refresh_collider() is called.  A
	 * rebuild looks at the whole mesh.
	 *
	 * Since: 0.34
	 */
	properties[PROP_COLLIDER_INTERVAL] =
		g_param_spec_float ("collider-interval", NULL, "Seconds between collider updates", -1.0f, 3600.0f, 0.25f, rw);

	/**
	 * LrgSculptComponent:collider-thread:
	 *
	 * Makes the collider on another thread, so that no frame waits for the
	 * one of a large mesh (about 0.3 s for 130000 triangles).  It then
	 * arrives when it is ready: leave this off where the physics must do
	 * the same in every run.  Only with one mesh collider on the entity.
	 *
	 * Since: 0.34
	 */
	properties[PROP_COLLIDER_THREAD] =
		g_param_spec_boolean ("collider-thread", NULL, "Make colliders on another thread", FALSE, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgSculptComponent::stroke-finished:
	 * @self: the component
	 * @stroke: what was done
	 *
	 * A stroke or dent of this game changed the shape: send @stroke to the
	 * other players, or write it to a log.  Not emitted for
	 * lrg_sculpt_component_apply_stroke().
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_STROKE_FINISHED] =
		g_signal_new ("stroke-finished", LRG_TYPE_SCULPT_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 1, LRG_TYPE_SCULPT_STROKE);
}

static void
lrg_sculpt_component_init (LrgSculptComponent *self)
{
	self->settings = lrg_sculpt_settings_new ();
	self->settings->radius = 0.1f;
	self->collider_interval = 0.25f;
	g_signal_connect (self, "notify::enabled", G_CALLBACK (enabled_changed), NULL);
}
