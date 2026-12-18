/* lrg-deformable-mesh.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDeformableMesh. A hit with effective damage E (the material's
 * multipliers and hardness applied to the energy that reaches the mesh)
 * over a dent of radius r moves the centre by
 *
 *     depth = min (max deformation, E / (yield strength x pi r²))
 *
 * (energy per area against the stress the metal yields at: a length);
 * a shell of #LrgDeformableMesh:thickness t yields at yield x 3 (t / r)²
 * instead (the plate bends, it is not crushed through).
 * Vertices move by depth (1 - (d / r)²)² and are pulled back to within
 * the maximum deformation of their rest positions. The damage adds up;
 * past #LrgDeformableMesh:tear-energy the mesh tears along its fracture.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>

#include "lrg-deformable-mesh.h"
#include "lrg-destructible.h"
#include "lrg-destructible-private.h"
#include "lrg-destruction-world.h"
#include "lrg-damage-event.h"
#include "lrg-debris-manager.h"
#include "../core/lrg-math3d.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-physics-shape.h"
#include "../physics/lrg-physics-layers.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"

#define STATE_MAGIC (0x4c524446u)   /* "LRDF" */
#define NO_BODY     (G_MAXUINT)

struct _LrgDeformableMesh
{
	GObject                 parent_instance;

	gchar                  *id;
	LrgDestructionMaterial *material;
	LrgFracture            *tear;
	LrgDestructibleState    state;
	LrgDestructionWorld    *world;     /* weak */

	guint                   n_vertices;
	gfloat                 *rest;      /* 3 per vertex */
	gfloat                 *positions;
	gfloat                 *normals;
	guint                   n_indices;
	guint32                *indices;
	gdouble                 damage;

	gfloat                  matrix[16];
	guint                   body;      /* followed or owned */
	gboolean                owns_body;
	GArray                 *pieces;    /* guint: bodies of a torn mesh */

	guint8                  color[4];
	GrlShader              *shader;
	GrlMesh                *gpu;
	gboolean                gpu_dirty;
	Material                gl_material;
	Shader                  default_shader;
	gboolean                gl_ready;

	gdouble                 dent_radius;
	gdouble                 thickness;     /* 0: a solid; > 0: a shell */
	gdouble                 tear_energy;   /* <= 0: health of the volume */
	gboolean                static_body;
};

enum
{
	PROP_0,
	PROP_DENT_RADIUS,
	PROP_THICKNESS,
	PROP_TEAR_ENERGY,
	PROP_STATIC_BODY,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void lrg_deformable_mesh_destructible_init (LrgDestructibleInterface *iface);
static void lrg_deformable_mesh_sim_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDeformableMesh, lrg_deformable_mesh, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_deformable_mesh_sim_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DESTRUCTIBLE, lrg_deformable_mesh_destructible_init))

static LrgDynamicsWorld *
dynamics_of (LrgDeformableMesh *self)
{
	return self->world != NULL ? lrg_destruction_world_get_dynamics (self->world) : NULL;
}

/* ==========================================================================
 * Geometry helpers
 * ========================================================================== */

/* recompute_normals:
 * Area-weighted vertex normals. */
static void
recompute_normals (LrgDeformableMesh *self)
{
	guint t;
	guint v;

	memset (self->normals, 0, 3 * sizeof (gfloat) * self->n_vertices);
	for (t = 0; t + 2 < self->n_indices; t += 3)
	{
		const gfloat *a = self->positions + 3 * self->indices[t];
		const gfloat *b = self->positions + 3 * self->indices[t + 1];
		const gfloat *c = self->positions + 3 * self->indices[t + 2];
		gfloat        u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		gfloat        w[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
		gfloat        n[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
		guint         k;

		for (k = 0; k < 3; k++)
		{
			guint     i = self->indices[t + k];
			guint     c2;

			for (c2 = 0; c2 < 3; c2++)
				self->normals[3 * i + c2] += n[c2];
		}
	}
	for (v = 0; v < self->n_vertices; v++)
	{
		gfloat *n = self->normals + 3 * v;
		gfloat  len = sqrtf (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);

		if (len > 1e-12f)
		{
			n[0] /= len;
			n[1] /= len;
			n[2] /= len;
		}
		else
			n[1] = 1.0f;
	}
}

/* world_to_local:
 * A world point (or direction, @w = 0) in the mesh frame. */
static void
world_to_local (LrgDeformableMesh *self,
                const gdouble     *p,
                gdouble            w,
                gdouble           *out)
{
	gfloat m[16];
	gfloat inv[16];
	guint  k;

	lrg_deformable_mesh_get_transform (self, m);
	lrg_math3d_invert (m, inv);
	for (k = 0; k < 3; k++)
		out[k] = inv[k] * p[0] + inv[4 + k] * p[1] + inv[8 + k] * p[2] + inv[12 + k] * w;
}

/* refit:
 * The body's shape: a convex hull of the deformed vertices. */
static void
refit (LrgDeformableMesh *self)
{
	LrgDynamicsWorld          *dyn = dynamics_of (self);
	g_autoptr(LrgPhysicsShape) hull = NULL;

	if (dyn == NULL || self->body == NO_BODY || self->n_vertices == 0)
		return;
	hull = lrg_physics_shape_new_convex_hull (self->positions, 3 * self->n_vertices, 0.0f, NULL);
	if (hull != NULL)
		lrg_dynamics_world_set_shape (dyn, self->body, hull, NULL);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void remove_owned (LrgDeformableMesh *self);

static void
lrg_deformable_mesh_dispose (GObject *object)
{
	LrgDeformableMesh *self = LRG_DEFORMABLE_MESH (object);

	remove_owned (self);
	G_OBJECT_CLASS (lrg_deformable_mesh_parent_class)->dispose (object);
}

static void
lrg_deformable_mesh_finalize (GObject *object)
{
	LrgDeformableMesh *self = LRG_DEFORMABLE_MESH (object);

	lrg_deformable_mesh_release_gpu (self);
	g_clear_object (&self->material);
	g_clear_object (&self->tear);
	g_clear_object (&self->shader);
	g_clear_pointer (&self->pieces, g_array_unref);
	g_free (self->rest);
	g_free (self->positions);
	g_free (self->normals);
	g_free (self->indices);
	g_free (self->id);
	G_OBJECT_CLASS (lrg_deformable_mesh_parent_class)->finalize (object);
}

static void
lrg_deformable_mesh_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgDeformableMesh *self = LRG_DEFORMABLE_MESH (object);

	switch (prop_id)
	{
	case PROP_DENT_RADIUS:
		g_value_set_double (value, self->dent_radius);
		break;
	case PROP_TEAR_ENERGY:
		g_value_set_double (value, self->tear_energy);
		break;
	case PROP_THICKNESS:
		g_value_set_double (value, self->thickness);
		break;
	case PROP_STATIC_BODY:
		g_value_set_boolean (value, self->static_body);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_deformable_mesh_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgDeformableMesh *self = LRG_DEFORMABLE_MESH (object);

	switch (prop_id)
	{
	case PROP_DENT_RADIUS:
		self->dent_radius = g_value_get_double (value);
		break;
	case PROP_TEAR_ENERGY:
		self->tear_energy = g_value_get_double (value);
		break;
	case PROP_THICKNESS:
		self->thickness = g_value_get_double (value);
		break;
	case PROP_STATIC_BODY:
		self->static_body = g_value_get_boolean (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_deformable_mesh_class_init (LrgDeformableMeshClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GParamFlags   rw = G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_deformable_mesh_dispose;
	object_class->finalize = lrg_deformable_mesh_finalize;
	object_class->get_property = lrg_deformable_mesh_get_property;
	object_class->set_property = lrg_deformable_mesh_set_property;

	/**
	 * LrgDeformableMesh:dent-radius:
	 *
	 * The smallest dent radius in metres (an event's own radius is used
	 * when larger).
	 *
	 * Since: 0.16
	 */
	properties[PROP_DENT_RADIUS] = g_param_spec_double ("dent-radius", NULL, NULL, 0.001, 100.0, 0.3, rw);
	/**
	 * LrgDeformableMesh:thickness:
	 *
	 * 0 for a solid object. For a shell (a car body panel, a sheet metal
	 * door: metres of wall thickness t) the dent resists with the
	 * plate's bending, an effective yield of yield x 3 (t / r)² for a
	 * dent of radius r, so thin metal dents far more easily.
	 *
	 * Since: 0.16
	 */
	properties[PROP_THICKNESS] = g_param_spec_double ("thickness", NULL, NULL, 0.0, 100.0, 0.0, rw);
	/**
	 * LrgDeformableMesh:tear-energy:
	 *
	 * Total effective damage (J) at which the mesh tears along its tear
	 * fracture; 0 uses the material's health for the mesh's volume.
	 *
	 * Since: 0.16
	 */
	properties[PROP_TEAR_ENERGY] = g_param_spec_double ("tear-energy", NULL, NULL, 0.0, G_MAXDOUBLE, 0.0, rw);
	/**
	 * LrgDeformableMesh:static-body:
	 *
	 * Without a followed body, give the mesh a static body (its hull) in
	 * the destruction world's dynamics world.
	 *
	 * Since: 0.16
	 */
	properties[PROP_STATIC_BODY] = g_param_spec_boolean ("static-body", NULL, NULL, TRUE, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_deformable_mesh_init (LrgDeformableMesh *self)
{
	lrg_math3d_identity (self->matrix);
	self->body = NO_BODY;
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
	self->pieces = g_array_new (FALSE, FALSE, sizeof (guint));
	self->color[0] = 150;
	self->color[1] = 155;
	self->color[2] = 165;
	self->color[3] = 255;
	self->dent_radius = 0.3;
	self->static_body = TRUE;
}

LrgDeformableMesh *
lrg_deformable_mesh_new (const gchar            *id,
                         LrgDestructionMaterial *material)
{
	LrgDeformableMesh *self;

	g_return_val_if_fail (id != NULL && *id != '\0', NULL);
	g_return_val_if_fail (material == NULL || LRG_IS_DESTRUCTION_MATERIAL (material), NULL);

	self = g_object_new (LRG_TYPE_DEFORMABLE_MESH, NULL);
	self->id = g_strdup (id);
	self->material = material != NULL ? g_object_ref (material) : lrg_destruction_material_new_preset ("metal", NULL);
	return self;
}

/* ==========================================================================
 * Mesh
 * ========================================================================== */

gboolean
lrg_deformable_mesh_set_mesh (LrgDeformableMesh  *self,
                              guint               n_vertices,
                              const gfloat       *positions,
                              guint               n_indices,
                              const guint32      *indices,
                              GError            **error)
{
	guint i;

	g_return_val_if_fail (LRG_IS_DEFORMABLE_MESH (self), FALSE);

	if (n_vertices < 4 || positions == NULL || indices == NULL || n_indices < 3 || n_indices % 3 != 0)
		goto invalid;
	for (i = 0; i < 3 * n_vertices; i++)
		if (!isfinite (positions[i]))
			goto invalid;
	for (i = 0; i < n_indices; i++)
		if (indices[i] >= n_vertices)
			goto invalid;

	g_free (self->rest);
	g_free (self->positions);
	g_free (self->normals);
	g_free (self->indices);
	self->n_vertices = n_vertices;
	self->n_indices = n_indices;
	self->rest = g_memdup2 (positions, 3 * sizeof (gfloat) * n_vertices);
	self->positions = g_memdup2 (positions, 3 * sizeof (gfloat) * n_vertices);
	self->normals = g_new0 (gfloat, 3 * (gsize) n_vertices);
	self->indices = g_memdup2 (indices, sizeof (guint32) * n_indices);
	recompute_normals (self);
	self->damage = 0.0;
	g_clear_object (&self->gpu);
	refit (self);
	return TRUE;

invalid:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
	                     "A deformable mesh needs 4+ finite vertices and whole triangles");
	return FALSE;
}

gboolean
lrg_deformable_mesh_set_box (LrgDeformableMesh  *self,
                             const gfloat       *half_extents,
                             guint               subdivisions,
                             GError            **error)
{
	g_autoptr(GArray) pos = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray) idx = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GHashTable) weld = NULL;
	guint             n = subdivisions;
	guint             f;
	guint             i;
	guint             j;

	g_return_val_if_fail (LRG_IS_DEFORMABLE_MESH (self), FALSE);
	g_return_val_if_fail (half_extents != NULL, FALSE);

	if (n < 1 || n > 64 || !(half_extents[0] > 0.0f) || !(half_extents[1] > 0.0f) || !(half_extents[2] > 0.0f))
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "A deformable box needs positive half extents and 1 .. 64 subdivisions");
		return FALSE;
	}
	/* vertices on the integer lattice (i, j, k) in 0..2n are welded by
	 * their lattice key, so faces share their edges */
	weld = g_hash_table_new (g_direct_hash, g_direct_equal);
	for (f = 0; f < 6; f++)
	{
		guint axis = f / 2;
		guint u = (axis + 1) % 3;
		guint v = (axis + 2) % 3;
		gint  side = (f % 2 == 0) ? 1 : -1;

		for (j = 0; j < n; j++)
			for (i = 0; i < n; i++)
			{
				guint32 q[4];
				guint   c;

				for (c = 0; c < 4; c++)
				{
					guint   lat[3];
					guint   di = (c == 1 || c == 2) ? 1 : 0;
					guint   dj = (c >= 2) ? 1 : 0;
					guint   key;
					gpointer found;

					lat[axis] = side > 0 ? 2 * n : 0;
					/* the winding flips with the side so faces point out */
					lat[u] = 2 * (side > 0 ? i + di : i + dj);
					lat[v] = 2 * (side > 0 ? j + dj : j + di);
					key = (lat[0] * (4 * n + 1) + lat[1]) * (4 * n + 1) + lat[2] + 1;
					found = g_hash_table_lookup (weld, GUINT_TO_POINTER (key));
					if (found != NULL)
						q[c] = GPOINTER_TO_UINT (found) - 1;
					else
					{
						gfloat p[3];
						guint  k;

						for (k = 0; k < 3; k++)
							p[k] = half_extents[k] * ((gfloat) lat[k] / (gfloat) n - 1.0f);
						q[c] = pos->len / 3;
						g_array_append_vals (pos, p, 3);
						g_hash_table_insert (weld, GUINT_TO_POINTER (key), GUINT_TO_POINTER (q[c] + 1));
					}
				}
				{
					guint32 tri[6] = { q[0], q[1], q[2], q[0], q[2], q[3] };

					g_array_append_vals (idx, tri, 6);
				}
			}
	}
	return lrg_deformable_mesh_set_mesh (self, pos->len / 3, (const gfloat *) pos->data, idx->len,
	                                     (const guint32 *) idx->data, error);
}

void
lrg_deformable_mesh_set_transform (LrgDeformableMesh *self,
                                   const gfloat      *matrix)
{
	LrgDynamicsWorld *dyn;

	g_return_if_fail (LRG_IS_DEFORMABLE_MESH (self));
	g_return_if_fail (matrix != NULL);
	memcpy (self->matrix, matrix, sizeof (self->matrix));
	dyn = dynamics_of (self);
	if (dyn != NULL && self->owns_body && self->body != NO_BODY)
	{
		gfloat pos[3] = { matrix[12], matrix[13], matrix[14] };
		gfloat rot[4];

		lrg_math3d_matrix_to_quat (matrix, rot);
		lrg_dynamics_world_set_pose (dyn, self->body, pos, rot, NULL);
	}
}

void
lrg_deformable_mesh_get_transform (LrgDeformableMesh *self,
                                   gfloat            *out)
{
	LrgDynamicsWorld *dyn;

	g_return_if_fail (LRG_IS_DEFORMABLE_MESH (self));
	g_return_if_fail (out != NULL);
	dyn = dynamics_of (self);
	if (dyn != NULL && self->body != NO_BODY && !self->owns_body &&
	    lrg_dynamics_world_get_transform (dyn, self->body, out, NULL))
		return;
	memcpy (out, self->matrix, sizeof (self->matrix));
}

void
lrg_deformable_mesh_set_body (LrgDeformableMesh *self,
                              guint              body)
{
	g_return_if_fail (LRG_IS_DEFORMABLE_MESH (self));
	remove_owned (self);
	self->body = body;
	self->owns_body = FALSE;
	refit (self);
}

guint
lrg_deformable_mesh_get_body (LrgDeformableMesh *self)
{
	g_return_val_if_fail (LRG_IS_DEFORMABLE_MESH (self), NO_BODY);
	return self->body;
}

void
lrg_deformable_mesh_set_tear_fracture (LrgDeformableMesh *self,
                                       LrgFracture       *fracture)
{
	g_return_if_fail (LRG_IS_DEFORMABLE_MESH (self));
	g_return_if_fail (fracture == NULL || LRG_IS_FRACTURE (fracture));
	g_set_object (&self->tear, fracture);
}

/* ==========================================================================
 * Bodies
 * ========================================================================== */

static void
remove_owned (LrgDeformableMesh *self)
{
	LrgDynamicsWorld *dyn = dynamics_of (self);

	if (self->owns_body && self->body != NO_BODY && dyn != NULL)
	{
		lrg_destruction_world_unbind_body (self->world, self->body);
		lrg_dynamics_world_remove_body (dyn, self->body, NULL);
	}
	if (self->owns_body)
		self->body = NO_BODY;
	self->owns_body = FALSE;
}

/* ensure_body:
 * A static hull body when the mesh follows none. */
static void
ensure_body (LrgDeformableMesh *self)
{
	LrgDynamicsWorld          *dyn = dynamics_of (self);
	g_autoptr(LrgPhysicsShape) hull = NULL;
	gfloat                     pos[3];
	gfloat                     rot[4];
	guint                      body;

	if (dyn == NULL || self->body != NO_BODY || !self->static_body || self->n_vertices == 0 ||
	    self->state == LRG_DESTRUCTIBLE_STATE_DESTROYED)
		return;
	hull = lrg_physics_shape_new_convex_hull (self->positions, 3 * self->n_vertices, 0.0f, NULL);
	if (hull == NULL)
		return;
	pos[0] = self->matrix[12];
	pos[1] = self->matrix[13];
	pos[2] = self->matrix[14];
	lrg_math3d_matrix_to_quat (self->matrix, rot);
	if (!lrg_dynamics_world_add_body (dyn, hull, LRG_DYNAMICS_BODY_STATIC, 0.0f, pos, rot, &body, NULL))
		return;
	self->body = body;
	self->owns_body = TRUE;
	lrg_destruction_world_bind_body (self->world, body, LRG_DESTRUCTIBLE (self));
}

/* tear:
 * Swaps the mesh for its fracture's chunks. */
static void
tear (LrgDeformableMesh    *self,
      const LrgDamageEvent *event,
      LrgDamageResult      *result)
{
	LrgDynamicsWorld  *dyn = dynamics_of (self);
	g_autoptr(GArray)  bodies = NULL;
	gfloat             m[16];
	gfloat             at[3];
	gfloat             imp[3] = { 0.0f, 0.0f, 0.0f };
	gdouble            ii[3];
	guint              i;
	guint              k;

	lrg_deformable_mesh_get_transform (self, m);
	if (self->owns_body)
		remove_owned (self);
	self->state = LRG_DESTRUCTIBLE_STATE_DESTROYED;
	result->pieces_broken++;
	result->volume_removed += lrg_deformable_mesh_get_volume (self);
	if (dyn == NULL || self->tear == NULL || !lrg_fracture_is_built (self->tear))
		return;
	for (k = 0; k < 3; k++)
		at[k] = (gfloat) event->position[k];
	lrg_damage_event_impulse_at (event, event->position, ii);
	for (k = 0; k < 3; k++)
		imp[k] = (gfloat) ii[k];
	bodies = lrg_fracture_swap_in (self->tear, dyn, m, at, imp, LRG_PHYSICS_LAYER_DEBRIS, NULL);
	for (i = 0; bodies != NULL && i < bodies->len; i++)
	{
		guint body = g_array_index (bodies, guint, i);

		g_array_append_val (self->pieces, body);
		lrg_destructible_emit_debris_spawned (LRG_DESTRUCTIBLE (self), body,
		                                      lrg_fracture_chunk_get_volume (lrg_fracture_get_chunk (self->tear, i)), i);
	}
	result->pieces_detached += bodies != NULL ? bodies->len : 0;
}

/* ==========================================================================
 * Dents
 * ========================================================================== */

guint
lrg_deformable_mesh_dent (LrgDeformableMesh *self,
                          const gdouble     *point,
                          const gdouble     *direction,
                          gdouble            radius,
                          gdouble            depth)
{
	gdouble p[3];
	gdouble dir[3] = { 0.0, 0.0, 0.0 };
	gdouble max_def;
	guint   moved = 0;
	guint   v;
	guint   k;

	g_return_val_if_fail (LRG_IS_DEFORMABLE_MESH (self), 0);
	g_return_val_if_fail (point != NULL, 0);

	if (self->n_vertices == 0 || !(radius > 0.0) || !(depth > 0.0) || self->state == LRG_DESTRUCTIBLE_STATE_DESTROYED)
		return 0;
	world_to_local (self, point, 1.0, p);
	if (direction != NULL)
	{
		gdouble len;

		world_to_local (self, direction, 0.0, dir);
		len = sqrt (dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
		if (!(len > 1e-12))
			return 0;
		for (k = 0; k < 3; k++)
			dir[k] /= len;
	}
	max_def = lrg_destruction_material_get_max_deformation (self->material);

	for (v = 0; v < self->n_vertices; v++)
	{
		gfloat  *x = self->positions + 3 * v;
		gfloat  *r0 = self->rest + 3 * v;
		gdouble  d[3] = { x[0] - p[0], x[1] - p[1], x[2] - p[2] };
		gdouble  dist = sqrt (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		gdouble  q;
		gdouble  w;
		gdouble  push[3];
		gdouble  off[3];
		gdouble  off_len;

		if (dist >= radius)
			continue;
		q = dist / radius;
		w = (1.0 - q * q) * (1.0 - q * q);
		if (direction != NULL)
			memcpy (push, dir, sizeof (push));
		else if (dist > 1e-9)
			for (k = 0; k < 3; k++)
				push[k] = d[k] / dist;
		else
			continue;
		for (k = 0; k < 3; k++)
			off[k] = x[k] + push[k] * depth * w - r0[k];
		/* never further than the material allows from where it started */
		off_len = sqrt (off[0] * off[0] + off[1] * off[1] + off[2] * off[2]);
		if (max_def >= 0.0 && off_len > max_def)
			for (k = 0; k < 3; k++)
				off[k] *= max_def / off_len;
		for (k = 0; k < 3; k++)
			x[k] = (gfloat) (r0[k] + off[k]);
		moved++;
	}
	if (moved > 0)
	{
		recompute_normals (self);
		self->gpu_dirty = TRUE;
		refit (self);
	}
	return moved;
}

const gfloat *
lrg_deformable_mesh_get_positions (LrgDeformableMesh *self,
                                   guint             *n_floats)
{
	g_return_val_if_fail (LRG_IS_DEFORMABLE_MESH (self), NULL);
	if (n_floats != NULL)
		*n_floats = 3 * self->n_vertices;
	return self->positions;
}

const gfloat *
lrg_deformable_mesh_get_normals (LrgDeformableMesh *self,
                                 guint             *n_floats)
{
	g_return_val_if_fail (LRG_IS_DEFORMABLE_MESH (self), NULL);
	if (n_floats != NULL)
		*n_floats = 3 * self->n_vertices;
	return self->normals;
}

const guint32 *
lrg_deformable_mesh_get_indices (LrgDeformableMesh *self,
                                 guint             *n_indices)
{
	g_return_val_if_fail (LRG_IS_DEFORMABLE_MESH (self), NULL);
	if (n_indices != NULL)
		*n_indices = self->n_indices;
	return self->indices;
}

gdouble
lrg_deformable_mesh_get_max_displacement (LrgDeformableMesh *self)
{
	gdouble best = 0.0;
	guint   v;

	g_return_val_if_fail (LRG_IS_DEFORMABLE_MESH (self), 0.0);
	for (v = 0; v < self->n_vertices; v++)
	{
		gdouble dx = self->positions[3 * v] - self->rest[3 * v];
		gdouble dy = self->positions[3 * v + 1] - self->rest[3 * v + 1];
		gdouble dz = self->positions[3 * v + 2] - self->rest[3 * v + 2];

		best = MAX (best, sqrt (dx * dx + dy * dy + dz * dz));
	}
	return best;
}

gdouble
lrg_deformable_mesh_get_damage (LrgDeformableMesh *self)
{
	g_return_val_if_fail (LRG_IS_DEFORMABLE_MESH (self), 0.0);
	return self->damage;
}

gdouble
lrg_deformable_mesh_get_volume (LrgDeformableMesh *self)
{
	gdouble volume = 0.0;
	guint   t;

	g_return_val_if_fail (LRG_IS_DEFORMABLE_MESH (self), 0.0);
	for (t = 0; t + 2 < self->n_indices; t += 3)
	{
		const gfloat *a = self->positions + 3 * self->indices[t];
		const gfloat *b = self->positions + 3 * self->indices[t + 1];
		const gfloat *c = self->positions + 3 * self->indices[t + 2];

		volume += ((gdouble) a[0] * ((gdouble) b[1] * c[2] - (gdouble) b[2] * c[1]) -
		           (gdouble) a[1] * ((gdouble) b[0] * c[2] - (gdouble) b[2] * c[0]) +
		           (gdouble) a[2] * ((gdouble) b[0] * c[1] - (gdouble) b[1] * c[0])) / 6.0;
	}
	return volume;
}

/* ==========================================================================
 * LrgDestructible
 * ========================================================================== */

static const gchar *
deform_get_id (LrgDestructible *d)
{
	return LRG_DEFORMABLE_MESH (d)->id;
}

static LrgDestructionDimension
deform_get_dimension (LrgDestructible *d)
{
	return LRG_DESTRUCTION_DIMENSION_3D;
}

static void
deform_get_bounds (LrgDestructible *d,
                   gdouble         *min,
                   gdouble         *max)
{
	LrgDeformableMesh *self = LRG_DEFORMABLE_MESH (d);
	gfloat             m[16];
	guint              v;
	guint              k;

	lrg_deformable_mesh_get_transform (self, m);
	for (k = 0; k < 3; k++)
	{
		min[k] = self->n_vertices > 0 ? G_MAXDOUBLE : m[12 + k];
		max[k] = self->n_vertices > 0 ? -G_MAXDOUBLE : m[12 + k];
	}
	for (v = 0; v < self->n_vertices; v++)
	{
		const gfloat *p = self->positions + 3 * v;

		for (k = 0; k < 3; k++)
		{
			gdouble w = m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k];

			min[k] = MIN (min[k], w);
			max[k] = MAX (max[k], w);
		}
	}
}

static LrgDestructionMaterial *
deform_get_material (LrgDestructible *d)
{
	return LRG_DEFORMABLE_MESH (d)->material;
}

static LrgDestructibleState
deform_get_state (LrgDestructible *d)
{
	return LRG_DEFORMABLE_MESH (d)->state;
}

static gboolean
deform_apply_damage (LrgDestructible       *d,
                     const LrgDamageEvent  *event,
                     LrgDamageResult       *result,
                     GError               **error)
{
	LrgDeformableMesh *self = LRG_DEFORMABLE_MESH (d);
	gdouble            lo[3];
	gdouble            hi[3];
	gdouble            p[3];
	gdouble            energy;
	gdouble            effective;
	gdouble            radius;
	gdouble            depth;
	gdouble            tear_at;
	gdouble            yield;
	guint              k;

	if (self->state == LRG_DESTRUCTIBLE_STATE_DESTROYED || self->n_vertices == 0)
		return TRUE;
	deform_get_bounds (d, lo, hi);
	for (k = 0; k < 3; k++)
		p[k] = CLAMP (event->position[k], lo[k], hi[k]);
	energy = lrg_damage_event_energy_at (event, p);
	effective = lrg_destruction_material_effective_damage (self->material, event->type, energy);
	if (effective <= 0.0)
		return TRUE;
	self->damage += effective;
	result->hit = TRUE;
	memcpy (result->hit_point, p, sizeof (p));
	result->energy_absorbed += effective;
	result->pieces_damaged++;

	/* the dent: energy per area against the yield stress */
	radius = MAX (self->dent_radius, event->kind == LRG_DAMAGE_KIND_EXPLOSION ? 0.5 * event->radius : 0.0);
	yield = lrg_destruction_material_get_yield_strength (self->material);
	if (self->thickness > 0.0)
		yield *= 3.0 * (self->thickness / radius) * (self->thickness / radius);
	if (lrg_destruction_material_get_deformable (self->material) && yield > 0.0)
	{
		depth = MIN (lrg_destruction_material_get_max_deformation (self->material),
		             effective / (yield * G_PI * radius * radius));
		if (event->kind == LRG_DAMAGE_KIND_EXPLOSION)
			lrg_deformable_mesh_dent (self, event->position, NULL, radius + lrg_damage_event_distance_to (event, p),
			                          depth);
		else
			lrg_deformable_mesh_dent (self, p, event->direction, radius, depth);
	}
	if (self->state == LRG_DESTRUCTIBLE_STATE_INTACT)
		self->state = LRG_DESTRUCTIBLE_STATE_DAMAGED;

	tear_at = self->tear_energy > 0.0 ? self->tear_energy
	                                  : lrg_destruction_material_health_for_volume (self->material,
	                                                                                fabs (lrg_deformable_mesh_get_volume (self)));
	if (self->damage >= tear_at)
		tear (self, event, result);
	return TRUE;
}

static void
deform_step (LrgDestructible *d,
             gdouble          dt)
{
	ensure_body (LRG_DEFORMABLE_MESH (d));
}

static void
deform_restore (LrgDestructible *d)
{
	LrgDeformableMesh *self = LRG_DEFORMABLE_MESH (d);
	LrgDynamicsWorld  *dyn = dynamics_of (self);
	guint              i;

	if (self->n_vertices > 0)
		memcpy (self->positions, self->rest, 3 * sizeof (gfloat) * self->n_vertices);
	if (self->n_indices > 0)
		recompute_normals (self);
	for (i = 0; i < self->pieces->len; i++)
	{
		if (self->world != NULL)
		{
			LrgDebrisManager *debris = lrg_destruction_world_get_debris_manager (self->world);
			guint             piece = lrg_debris_manager_find_piece (debris, self->id, i);

			if (piece != 0)
				lrg_debris_manager_remove_piece (debris, piece, TRUE);
			else if (dyn != NULL)
				lrg_dynamics_world_remove_body (dyn, g_array_index (self->pieces, guint, i), NULL);
		}
	}
	g_array_set_size (self->pieces, 0);
	self->damage = 0.0;
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
	self->gpu_dirty = TRUE;
	refit (self);
	ensure_body (self);
}

static void
deform_attach (LrgDestructible     *d,
               LrgDestructionWorld *world)
{
	LrgDeformableMesh *self = LRG_DEFORMABLE_MESH (d);

	self->world = world;
	ensure_body (self);
	/* a followed body (a car) routes its contacts here too: crashes dent */
	if (self->body != NO_BODY && !self->owns_body)
		lrg_destruction_world_bind_body (world, self->body, d);
	refit (self);
}

static void
deform_detach (LrgDestructible     *d,
               LrgDestructionWorld *world)
{
	LrgDeformableMesh *self = LRG_DEFORMABLE_MESH (d);

	if (self->body != NO_BODY && !self->owns_body)
		lrg_destruction_world_unbind_body (world, self->body);
	remove_owned (self);
	self->world = NULL;
}

/* how many points a side deform_occupancy() samples */
#define OCCUPANCY_POINTS (4)

/* point_inside:
 * Whether the local point @p lies inside the mesh's closed surface as it
 * is dented now: the parity of the triangles a ray from @p crosses
 * (Moeller-Trumbore), along a fixed direction whose components have no
 * simple ratio to each other, so a regular grid of points does not send
 * it exactly through the edges of a regular mesh (where parity is lost).
 * The length of the direction does not matter. */
static gboolean
point_inside (LrgDeformableMesh *self,
              const gdouble     *p)
{
	static const gdouble dir[3] = { 0.6180339887498949, 0.5235987755982988, 0.5864142135623731 };
	guint                crossings = 0;
	guint                t;

	for (t = 0; t + 2 < self->n_indices; t += 3)
	{
		const gfloat *a = self->positions + 3 * self->indices[t];
		const gfloat *b = self->positions + 3 * self->indices[t + 1];
		const gfloat *c = self->positions + 3 * self->indices[t + 2];
		gdouble       e1[3];
		gdouble       e2[3];
		gdouble       h[3];
		gdouble       s[3];
		gdouble       q[3];
		gdouble       det;
		gdouble       u;
		gdouble       v;
		guint         k;

		for (k = 0; k < 3; k++)
		{
			e1[k] = (gdouble) b[k] - (gdouble) a[k];
			e2[k] = (gdouble) c[k] - (gdouble) a[k];
			s[k] = p[k] - (gdouble) a[k];
		}
		h[0] = dir[1] * e2[2] - dir[2] * e2[1];
		h[1] = dir[2] * e2[0] - dir[0] * e2[2];
		h[2] = dir[0] * e2[1] - dir[1] * e2[0];
		det = e1[0] * h[0] + e1[1] * h[1] + e1[2] * h[2];
		if (det == 0.0)
			continue;   /* parallel to the face */
		u = (s[0] * h[0] + s[1] * h[1] + s[2] * h[2]) / det;
		if (u < 0.0 || u >= 1.0)
			continue;
		q[0] = s[1] * e1[2] - s[2] * e1[1];
		q[1] = s[2] * e1[0] - s[0] * e1[2];
		q[2] = s[0] * e1[1] - s[1] * e1[0];
		v = (dir[0] * q[0] + dir[1] * q[1] + dir[2] * q[2]) / det;
		if (v < 0.0 || u + v >= 1.0)
			continue;
		if ((e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det > 0.0)
			crossings++;
	}
	return (crossings & 1u) != 0;
}

/* deform_occupancy:
 * The matter of a deformable mesh is what its surface encloses, dents
 * included, where it is now (its matrix or the body it follows). A
 * shell (thickness > 0) counts as the whole enclosed volume: a car body
 * blocks a line and fills a cell like a solid of its shape. A torn mesh
 * (destroyed) is nothing: its pieces are debris bodies. The surface must
 * be closed for "inside" to mean anything; an open sheet reads as air or
 * matter by the parity of what a ray happens to cross.
 *
 * The part of the box inside the bounds is sampled at 4 x 4 x 4 points
 * (the middles of its cells), each taken into the mesh's frame and
 * tested against every triangle. */
static gdouble
deform_occupancy (LrgDestructible         *d,
                  const gdouble           *min,
                  const gdouble           *max,
                  LrgDestructionMaterial **material)
{
	LrgDeformableMesh *self = LRG_DEFORMABLE_MESH (d);
	gfloat             m[16];
	gfloat             inv[16];
	gdouble            blo[3];
	gdouble            bhi[3];
	gdouble            lo[3];
	gdouble            hi[3];
	gdouble            share = 1.0;
	guint              inside = 0;
	guint              ix;
	guint              iy;
	guint              iz;
	guint              k;

	*material = NULL;
	if (self->state == LRG_DESTRUCTIBLE_STATE_DESTROYED || self->n_vertices == 0 || self->n_indices < 3)
		return 0.0;
	lrg_deformable_mesh_get_transform (self, m);
	if (!lrg_math3d_invert (m, inv))
		return 0.0;

	/* only the part of the box the mesh can be in is sampled, so a big
	 * box round a small mesh still finds it */
	deform_get_bounds (d, blo, bhi);
	for (k = 0; k < 3; k++)
	{
		lo[k] = MAX (min[k], blo[k]);
		hi[k] = MIN (max[k], bhi[k]);
		if (!(hi[k] > lo[k]))
			return 0.0;
		share *= (hi[k] - lo[k]) / (max[k] - min[k]);
	}
	for (iz = 0; iz < OCCUPANCY_POINTS; iz++)
		for (iy = 0; iy < OCCUPANCY_POINTS; iy++)
			for (ix = 0; ix < OCCUPANCY_POINTS; ix++)
			{
				gdouble w[3];
				gdouble l[3];

				w[0] = lo[0] + (hi[0] - lo[0]) * ((gdouble) ix + 0.5) / (gdouble) OCCUPANCY_POINTS;
				w[1] = lo[1] + (hi[1] - lo[1]) * ((gdouble) iy + 0.5) / (gdouble) OCCUPANCY_POINTS;
				w[2] = lo[2] + (hi[2] - lo[2]) * ((gdouble) iz + 0.5) / (gdouble) OCCUPANCY_POINTS;
				/* column-major: element (row k, column j) is inv[4 * j + k] */
				for (k = 0; k < 3; k++)
					l[k] = (gdouble) inv[k] * w[0] + (gdouble) inv[4 + k] * w[1] +
					       (gdouble) inv[8 + k] * w[2] + (gdouble) inv[12 + k];
				if (point_inside (self, l))
					inside++;
			}
	if (inside > 0)
		*material = self->material;
	return share * (gdouble) inside / (gdouble) (OCCUPANCY_POINTS * OCCUPANCY_POINTS * OCCUPANCY_POINTS);
}

static void
lrg_deformable_mesh_destructible_init (LrgDestructibleInterface *iface)
{
	iface->get_destructible_id = deform_get_id;
	iface->get_dimension = deform_get_dimension;
	iface->get_bounds = deform_get_bounds;
	iface->get_material = deform_get_material;
	iface->get_state = deform_get_state;
	iface->apply_damage = deform_apply_damage;
	iface->step = deform_step;
	iface->restore = deform_restore;
	iface->attach = deform_attach;
	iface->detach = deform_detach;
	iface->occupancy = deform_occupancy;
}

/* ==========================================================================
 * LrgSimStateful: the deformed vertices, damage and state
 * ========================================================================== */

static const gchar *
deform_state_id (LrgSimStateful *s)
{
	return LRG_DEFORMABLE_MESH (s)->id;
}

static void
deform_save_state (LrgSimStateful *s,
                   LrgStateBuffer *buf)
{
	LrgDeformableMesh *self = LRG_DEFORMABLE_MESH (s);
	guint              i;

	lrg_state_buffer_write_uint32 (buf, STATE_MAGIC);
	lrg_state_buffer_write_uint32 (buf, self->n_vertices);
	lrg_state_buffer_write_uint32 (buf, (guint32) self->state);
	lrg_state_buffer_write_double (buf, self->damage);
	for (i = 0; i < 3 * self->n_vertices; i++)
		lrg_state_buffer_write_float (buf, self->positions[i]);
	lrg_state_buffer_write_uint32 (buf, self->pieces->len);
	for (i = 0; i < self->pieces->len; i++)
		lrg_state_buffer_write_uint32 (buf, g_array_index (self->pieces, guint, i));
}

static gboolean
deform_load_state (LrgSimStateful  *s,
                   LrgStateBuffer  *buf,
                   GError         **error)
{
	LrgDeformableMesh  *self = LRG_DEFORMABLE_MESH (s);
	g_autofree gfloat  *pos = NULL;
	g_autofree guint   *pieces = NULL;
	guint32             magic;
	guint32             n;
	guint32             state;
	guint32             np;
	gdouble             damage;
	guint               i;

	magic = lrg_state_buffer_read_uint32 (buf);
	n = lrg_state_buffer_read_uint32 (buf);
	state = lrg_state_buffer_read_uint32 (buf);
	damage = lrg_state_buffer_read_double (buf);
	if (!lrg_state_buffer_check (buf, NULL) || magic != STATE_MAGIC || n != self->n_vertices ||
	    state > LRG_DESTRUCTIBLE_STATE_DESTROYED || !isfinite (damage))
		goto corrupt;
	pos = g_new (gfloat, 3 * (gsize) MAX (n, 1u));
	for (i = 0; i < 3 * n; i++)
		pos[i] = lrg_state_buffer_read_float (buf);
	np = lrg_state_buffer_read_uint32 (buf);
	if (!lrg_state_buffer_check (buf, NULL) || np > lrg_state_buffer_get_remaining (buf) / 4)
		goto corrupt;
	pieces = g_new (guint, MAX (np, 1u));
	for (i = 0; i < np; i++)
		pieces[i] = lrg_state_buffer_read_uint32 (buf);
	if (!lrg_state_buffer_check (buf, NULL))
		goto corrupt;
	for (i = 0; i < 3 * n; i++)
		if (!isfinite (pos[i]))
			goto corrupt;

	if (n > 0)
		memcpy (self->positions, pos, 3 * sizeof (gfloat) * n);
	if (self->n_indices > 0)
		recompute_normals (self);
	g_array_set_size (self->pieces, 0);
	g_array_append_vals (self->pieces, pieces, np);
	self->damage = damage;
	self->state = (LrgDestructibleState) state;
	self->gpu_dirty = TRUE;
	if (self->state == LRG_DESTRUCTIBLE_STATE_DESTROYED)
		remove_owned (self);
	refit (self);
	return TRUE;

corrupt:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	                     "Deformable mesh state is invalid or truncated");
	return FALSE;
}

static void
lrg_deformable_mesh_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = deform_state_id;
	iface->save_state = deform_save_state;
	iface->load_state = deform_load_state;
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

void
lrg_deformable_mesh_set_color (LrgDeformableMesh *self,
                               const guint8      *rgba)
{
	g_return_if_fail (LRG_IS_DEFORMABLE_MESH (self));
	g_return_if_fail (rgba != NULL);
	memcpy (self->color, rgba, 4);
	g_clear_object (&self->gpu);
}

void
lrg_deformable_mesh_set_shader (LrgDeformableMesh *self,
                                GrlShader         *shader)
{
	g_return_if_fail (LRG_IS_DEFORMABLE_MESH (self));
	g_set_object (&self->shader, shader);
}

GrlMesh *
lrg_deformable_mesh_get_gpu_mesh (LrgDeformableMesh *self)
{
	static const gfloat  tri_vertices[9] = { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f };
	static const guint16 tri_indices[3] = { 0, 1, 2 };
	Mesh                *handle;

	g_return_val_if_fail (LRG_IS_DEFORMABLE_MESH (self), NULL);
	if (!IsWindowReady () || self->n_vertices == 0 || self->n_vertices > 65535)
		return NULL;
	if (self->gpu == NULL)
	{
		Mesh  m;
		guint i;

		memset (&m, 0, sizeof (m));
		m.vertexCount = (int) self->n_vertices;
		m.triangleCount = (int) (self->n_indices / 3);
		m.vertices = RL_MALLOC (3 * sizeof (float) * self->n_vertices);
		m.normals = RL_MALLOC (3 * sizeof (float) * self->n_vertices);
		m.colors = RL_MALLOC (4 * self->n_vertices);
		m.indices = RL_MALLOC (sizeof (unsigned short) * self->n_indices);
		memcpy (m.vertices, self->positions, 3 * sizeof (float) * self->n_vertices);
		memcpy (m.normals, self->normals, 3 * sizeof (float) * self->n_vertices);
		for (i = 0; i < self->n_vertices; i++)
			memcpy (m.colors + 4 * i, self->color, 4);
		for (i = 0; i < self->n_indices; i++)
			m.indices[i] = (unsigned short) self->indices[i];
		self->gpu = grl_mesh_new_custom (tri_vertices, 3, NULL, tri_indices, 3);
		if (self->gpu == NULL)
		{
			UnloadMesh (m);
			return NULL;
		}
		handle = (Mesh *) grl_mesh_get_handle (self->gpu);
		UnloadMesh (*handle);
		*handle = m;
		/* dynamic buffers: dents update them in place */
		UploadMesh (handle, true);
		self->gpu_dirty = FALSE;
		return self->gpu;
	}
	if (self->gpu_dirty)
	{
		handle = (Mesh *) grl_mesh_get_handle (self->gpu);
		memcpy (handle->vertices, self->positions, 3 * sizeof (float) * self->n_vertices);
		memcpy (handle->normals, self->normals, 3 * sizeof (float) * self->n_vertices);
		UpdateMeshBuffer (*handle, 0, handle->vertices, (int) (3 * sizeof (float) * self->n_vertices), 0);
		UpdateMeshBuffer (*handle, 2, handle->normals, (int) (3 * sizeof (float) * self->n_vertices), 0);
		self->gpu_dirty = FALSE;
	}
	return self->gpu;
}

void
lrg_deformable_mesh_draw (LrgDeformableMesh *self)
{
	GrlMesh *mesh;
	gfloat   f[16];
	Matrix   mx;

	g_return_if_fail (LRG_IS_DEFORMABLE_MESH (self));
	if (self->state == LRG_DESTRUCTIBLE_STATE_DESTROYED || (mesh = lrg_deformable_mesh_get_gpu_mesh (self)) == NULL)
		return;
	if (!self->gl_ready)
	{
		self->gl_material = LoadMaterialDefault ();
		self->default_shader = self->gl_material.shader;
		self->gl_ready = TRUE;
	}
	self->gl_material.shader = self->shader != NULL ? *(Shader *) grl_shader_get_handle (self->shader)
	                                                : self->default_shader;
	lrg_deformable_mesh_get_transform (self, f);
	mx.m0 = f[0];   mx.m1 = f[1];   mx.m2 = f[2];   mx.m3 = f[3];
	mx.m4 = f[4];   mx.m5 = f[5];   mx.m6 = f[6];   mx.m7 = f[7];
	mx.m8 = f[8];   mx.m9 = f[9];   mx.m10 = f[10]; mx.m11 = f[11];
	mx.m12 = f[12]; mx.m13 = f[13]; mx.m14 = f[14]; mx.m15 = f[15];
	DrawMesh (*(Mesh *) grl_mesh_get_handle (mesh), self->gl_material, mx);
}

void
lrg_deformable_mesh_release_gpu (LrgDeformableMesh *self)
{
	g_return_if_fail (LRG_IS_DEFORMABLE_MESH (self));
	g_clear_object (&self->gpu);
	if (self->gl_ready && IsWindowReady ())
		MemFree (self->gl_material.maps);
	self->gl_ready = FALSE;
}
