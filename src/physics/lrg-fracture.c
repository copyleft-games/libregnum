/* lrg-fracture.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Voronoi pre-fracture.  The Voronoi cell of seed i is the set of points
 * closer to i than to any other seed: the intersection of the half
 * spaces behind the bisector planes of (i, j).  Starting from the convex
 * source polyhedron (its faces as polygons), each bisector clips every
 * face with Sutherland-Hodgman and closes the hole with a cap polygon
 * made from the new points (convex, so they are sorted by angle round
 * their centroid).  Exterior faces keep the source material and
 * interpolated texture coordinates; caps get the interior material.  The
 * other seeds are visited nearest first and the loop stops once a seed
 * is further than twice the cell's radius, which no bisector can cut.
 * Mass properties use Eberly's polyhedral integrals ("Polyhedral Mass
 * Properties (Revisited)", 2002).
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <float.h>
#include <gio/gio.h>
#include <raylib.h>
#include <yaml-glib.h>

#ifndef LIBREGNUM_COMPILATION
#define LIBREGNUM_COMPILATION
#endif
#include "physics/lrg-fracture.h"
#include "physics/lrg-fracture-geometry-private.h"
#include "core/lrg-math3d.h"
#include "core/lrg-detmath-private.h"

#define FRACTURE_MAX_SOURCE_VERTS (1048576u)
#define FRACTURE_MESH_MAX_VERTS   (65535u)

/* ==========================================================================
 * Chunk
 * ========================================================================== */

struct _LrgFractureChunk
{
	gint      ref_count;
	guint     index;
	gfloat    seed[3];
	guint     n_vertices;
	gfloat   *positions;
	gfloat   *normals;
	gfloat   *texcoords;
	guint     n_indices;
	guint32  *indices;
	guint32  *materials;      /* per triangle */
	guint     n_hull;
	gfloat   *hull;           /* distinct corners */
	guint     n_neighbors;
	guint32  *neighbors;
	gfloat    volume;
	gfloat    com[3];
	gfloat    inertia[9];     /* unit density, about the COM */
	gfloat    bmin[3];
	gfloat    bmax[3];
	guint     n_parts;        /* convex parts (0 = the hull is the only one) */
	guint    *part_sizes;     /* floats per part */
	gfloat   *parts;          /* the parts' points, concatenated */
};

G_DEFINE_BOXED_TYPE (LrgFractureChunk, lrg_fracture_chunk, lrg_fracture_chunk_ref, lrg_fracture_chunk_unref)

static LrgFractureChunk *
chunk_new (void)
{
	LrgFractureChunk *c = g_new0 (LrgFractureChunk, 1);

	c->ref_count = 1;
	return c;
}

LrgFractureChunk *
lrg_fracture_chunk_ref (LrgFractureChunk *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	g_atomic_int_inc (&self->ref_count);
	return self;
}

void
lrg_fracture_chunk_unref (LrgFractureChunk *self)
{
	g_return_if_fail (self != NULL);
	if (!g_atomic_int_dec_and_test (&self->ref_count))
		return;
	g_free (self->positions);
	g_free (self->normals);
	g_free (self->texcoords);
	g_free (self->indices);
	g_free (self->materials);
	g_free (self->hull);
	g_free (self->neighbors);
	g_free (self->part_sizes);
	g_free (self->parts);
	g_free (self);
}

guint
lrg_fracture_chunk_get_index (const LrgFractureChunk *self)
{
	g_return_val_if_fail (self != NULL, 0);
	return self->index;
}

void
lrg_fracture_chunk_get_seed (const LrgFractureChunk *self,
                             gfloat                 *out)
{
	g_return_if_fail (self != NULL && out != NULL);
	memcpy (out, self->seed, 3 * sizeof (gfloat));
}

guint
lrg_fracture_chunk_get_vertex_count (const LrgFractureChunk *self)
{
	g_return_val_if_fail (self != NULL, 0);
	return self->n_vertices;
}

const gfloat *
lrg_fracture_chunk_get_positions (const LrgFractureChunk *self,
                                  guint                  *n_floats)
{
	g_return_val_if_fail (self != NULL, NULL);
	if (n_floats != NULL)
		*n_floats = 3 * self->n_vertices;
	return self->positions;
}

const gfloat *
lrg_fracture_chunk_get_normals (const LrgFractureChunk *self,
                                guint                  *n_floats)
{
	g_return_val_if_fail (self != NULL, NULL);
	if (n_floats != NULL)
		*n_floats = 3 * self->n_vertices;
	return self->normals;
}

const gfloat *
lrg_fracture_chunk_get_texcoords (const LrgFractureChunk *self,
                                  guint                  *n_floats)
{
	g_return_val_if_fail (self != NULL, NULL);
	if (n_floats != NULL)
		*n_floats = 2 * self->n_vertices;
	return self->texcoords;
}

const guint32 *
lrg_fracture_chunk_get_indices (const LrgFractureChunk *self,
                                guint                  *n_indices)
{
	g_return_val_if_fail (self != NULL, NULL);
	if (n_indices != NULL)
		*n_indices = self->n_indices;
	return self->indices;
}

const guint32 *
lrg_fracture_chunk_get_triangle_materials (const LrgFractureChunk *self,
                                           guint                  *n_triangles)
{
	g_return_val_if_fail (self != NULL, NULL);
	if (n_triangles != NULL)
		*n_triangles = self->n_indices / 3;
	return self->materials;
}

guint
lrg_fracture_chunk_get_interior_triangle_count (const LrgFractureChunk *self,
                                                guint32                 interior_material)
{
	guint i;
	guint n = 0;

	g_return_val_if_fail (self != NULL, 0);
	for (i = 0; i < self->n_indices / 3; i++)
		if (self->materials[i] == interior_material)
			n++;
	return n;
}

const gfloat *
lrg_fracture_chunk_get_hull_points (const LrgFractureChunk *self,
                                    guint                  *n_floats)
{
	g_return_val_if_fail (self != NULL, NULL);
	if (n_floats != NULL)
		*n_floats = 3 * self->n_hull;
	return self->hull;
}

const guint32 *
lrg_fracture_chunk_get_neighbors (const LrgFractureChunk *self,
                                  guint                  *n_neighbors)
{
	g_return_val_if_fail (self != NULL, NULL);
	if (n_neighbors != NULL)
		*n_neighbors = self->n_neighbors;
	return self->neighbors;
}

gfloat
lrg_fracture_chunk_get_volume (const LrgFractureChunk *self)
{
	g_return_val_if_fail (self != NULL, 0.0f);
	return self->volume;
}

void
lrg_fracture_chunk_get_center_of_mass (const LrgFractureChunk *self,
                                       gfloat                 *out)
{
	g_return_if_fail (self != NULL && out != NULL);
	memcpy (out, self->com, 3 * sizeof (gfloat));
}

gboolean
lrg_fracture_chunk_get_mass_properties (const LrgFractureChunk *self,
                                        gfloat                  density,
                                        gfloat                 *mass,
                                        gfloat                 *com,
                                        gfloat                 *inertia)
{
	guint i;

	g_return_val_if_fail (self != NULL, FALSE);
	if (!(density > 0.0f) || !isfinite (density))
		return FALSE;
	if (mass != NULL)
		*mass = density * self->volume;
	if (com != NULL)
		memcpy (com, self->com, 3 * sizeof (gfloat));
	if (inertia != NULL)
		for (i = 0; i < 9; i++)
			inertia[i] = density * self->inertia[i];
	return TRUE;
}

void
lrg_fracture_chunk_get_bounds (const LrgFractureChunk *self,
                               gfloat                 *out_min,
                               gfloat                 *out_max)
{
	g_return_if_fail (self != NULL && out_min != NULL && out_max != NULL);
	memcpy (out_min, self->bmin, 3 * sizeof (gfloat));
	memcpy (out_max, self->bmax, 3 * sizeof (gfloat));
}

/* chunk_world_faces:
 * One face per triangle of @c, mapped through @m (or not), all marked
 * interior so lrg_fx_shared_area() considers them. */
static GArray *
chunk_world_faces (const LrgFractureChunk *c,
                   const gfloat           *m)
{
	GArray *faces = lrg_fx_faces_new ();
	guint   t;
	guint   k;

	for (t = 0; t + 2 < c->n_indices; t += 3)
	{
		LrgFxCorner corners[3];

		memset (corners, 0, sizeof (corners));
		for (k = 0; k < 3; k++)
		{
			const gfloat *p = c->positions + 3 * c->indices[t + k];

			if (m != NULL)
			{
				corners[k].p[0] = (gdouble) m[0] * p[0] + (gdouble) m[4] * p[1] + (gdouble) m[8] * p[2] + m[12];
				corners[k].p[1] = (gdouble) m[1] * p[0] + (gdouble) m[5] * p[1] + (gdouble) m[9] * p[2] + m[13];
				corners[k].p[2] = (gdouble) m[2] * p[0] + (gdouble) m[6] * p[1] + (gdouble) m[10] * p[2] + m[14];
			}
			else
			{
				corners[k].p[0] = p[0];
				corners[k].p[1] = p[1];
				corners[k].p[2] = p[2];
			}
		}
		lrg_fx_faces_add (faces, corners, 3, 0, TRUE);
	}
	return faces;
}

gfloat
lrg_fracture_chunk_get_contact (const LrgFractureChunk *a,
                                const gfloat           *matrix_a,
                                const LrgFractureChunk *b,
                                const gfloat           *matrix_b,
                                gfloat                  tolerance,
                                gfloat                 *centroid,
                                gfloat                 *normal)
{
	g_autoptr(GArray) fa = NULL;
	g_autoptr(GArray) fb = NULL;
	gdouble           c[3] = { 0.0, 0.0, 0.0 };
	gdouble           n[3] = { 0.0, 0.0, 0.0 };
	gdouble           area;
	guint             k;

	g_return_val_if_fail (a != NULL && b != NULL, 0.0f);

	fa = chunk_world_faces (a, matrix_a);
	fb = chunk_world_faces (b, matrix_b);
	area = lrg_fx_shared_area (fa, fb, MAX ((gdouble) tolerance, 1.0e-9), c, n);
	for (k = 0; k < 3; k++)
	{
		if (centroid != NULL)
			centroid[k] = area > 0.0 ? (gfloat) c[k] : 0.0f;
		if (normal != NULL)
			normal[k] = area > 0.0 ? (gfloat) n[k] : 0.0f;
	}
	return area > 0.0 ? (gfloat) area : 0.0f;
}

LrgPhysicsShape *
lrg_fracture_chunk_create_shape (const LrgFractureChunk  *self,
                                 GError                 **error)
{
	g_autofree gfloat *pts = NULL;
	guint              i;

	g_return_val_if_fail (self != NULL, NULL);

	/* a concave chunk: one hull per convex part, about the centre of mass */
	if (self->n_parts > 1)
	{
		g_autoptr(LrgPhysicsShape) compound = lrg_physics_shape_new_compound ();
		const gfloat               origin[3] = { 0.0f, 0.0f, 0.0f };
		guint                      at = 0;
		guint                      p;

		for (p = 0; p < self->n_parts; p++)
		{
			g_autofree gfloat          *part = g_new (gfloat, MAX (self->part_sizes[p], 3u));
			g_autoptr(LrgPhysicsShape)  hull = NULL;

			for (i = 0; i < self->part_sizes[p]; i++)
				part[i] = self->parts[at + i] - self->com[i % 3];
			at += self->part_sizes[p];
			hull = lrg_physics_shape_new_convex_hull (part, self->part_sizes[p], 0.0f, error);
			if (hull == NULL)
				return NULL;
			lrg_physics_shape_compound_add_child (compound, hull, origin, NULL);
		}
		return g_steal_pointer (&compound);
	}

	pts = g_new (gfloat, 3 * (gsize) self->n_hull);
	for (i = 0; i < self->n_hull; i++)
	{
		pts[3 * i] = self->hull[3 * i] - self->com[0];
		pts[3 * i + 1] = self->hull[3 * i + 1] - self->com[1];
		pts[3 * i + 2] = self->hull[3 * i + 2] - self->com[2];
	}
	return lrg_physics_shape_new_convex_hull (pts, 3 * self->n_hull, 0.0f, error);
}

guint
lrg_fracture_chunk_get_part_count (const LrgFractureChunk *self)
{
	g_return_val_if_fail (self != NULL, 0);
	return self->n_parts > 1 ? self->n_parts : 1;
}

const gfloat *
lrg_fracture_chunk_get_part_points (const LrgFractureChunk *self,
                                    guint                   part,
                                    guint                  *n_floats)
{
	guint at = 0;
	guint p;

	g_return_val_if_fail (self != NULL, NULL);
	if (n_floats != NULL)
		*n_floats = 0;
	if (self->n_parts <= 1)
	{
		/* one part: the whole hull */
		if (part != 0)
			return NULL;
		if (n_floats != NULL)
			*n_floats = 3 * self->n_hull;
		return self->hull;
	}
	if (part >= self->n_parts)
		return NULL;
	for (p = 0; p < part; p++)
		at += self->part_sizes[p];
	if (n_floats != NULL)
		*n_floats = self->part_sizes[part];
	return self->parts + at;
}

GrlMesh *
lrg_fracture_chunk_create_mesh (const LrgFractureChunk  *self,
                                gboolean                 centered,
                                GError                 **error)
{
	static const gfloat  tri_vertices[9] = { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f };
	static const guint16 tri_indices[3] = { 0, 1, 2 };
	GrlMesh             *wrapper;
	Mesh                *handle;
	Mesh                 m;
	guint                i;

	g_return_val_if_fail (self != NULL, NULL);
	if (!IsWindowReady ())
	{
		g_set_error_literal (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_NO_GPU,
		                     "A graphics context is required to create a chunk mesh");
		return NULL;
	}
	if (self->n_vertices == 0 || self->n_vertices > FRACTURE_MESH_MAX_VERTS)
	{
		g_set_error (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_INVALID,
		             "A chunk mesh needs 1 .. %u corners (has %u)", FRACTURE_MESH_MAX_VERTS,
		             self->n_vertices);
		return NULL;
	}

	memset (&m, 0, sizeof (m));
	m.vertexCount = (int) self->n_vertices;
	m.triangleCount = (int) (self->n_indices / 3);
	m.vertices = RL_MALLOC (3 * sizeof (float) * self->n_vertices);
	m.normals = RL_MALLOC (3 * sizeof (float) * self->n_vertices);
	m.texcoords = RL_MALLOC (2 * sizeof (float) * self->n_vertices);
	m.indices = RL_MALLOC (sizeof (unsigned short) * self->n_indices);
	for (i = 0; i < self->n_vertices; i++)
	{
		m.vertices[3 * i] = self->positions[3 * i] - (centered ? self->com[0] : 0.0f);
		m.vertices[3 * i + 1] = self->positions[3 * i + 1] - (centered ? self->com[1] : 0.0f);
		m.vertices[3 * i + 2] = self->positions[3 * i + 2] - (centered ? self->com[2] : 0.0f);
	}
	memcpy (m.normals, self->normals, 3 * sizeof (float) * self->n_vertices);
	memcpy (m.texcoords, self->texcoords, 2 * sizeof (float) * self->n_vertices);
	for (i = 0; i < self->n_indices; i++)
		m.indices[i] = (unsigned short) self->indices[i];

	/* Adopt the raylib mesh through a placeholder GrlMesh (see lrg-mesh-simplify.c). */
	wrapper = grl_mesh_new_custom (tri_vertices, 3, NULL, tri_indices, 3);
	if (wrapper == NULL)
	{
		UnloadMesh (m);
		g_set_error_literal (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_NO_GPU,
		                     "Could not create a mesh");
		return NULL;
	}
	handle = (Mesh *) grl_mesh_get_handle (wrapper);
	UnloadMesh (*handle);
	*handle = m;
	UploadMesh (handle, false);
	return wrapper;
}

/* ==========================================================================
 * Fracture object
 * ========================================================================== */

struct _LrgFracture
{
	GObject parent_instance;

	/* source */
	guint      n_vertices;
	gfloat    *positions;
	gfloat    *texcoords;
	guint      n_indices;
	guint32   *indices;
	guint32   *materials;
	gfloat     source_volume;
	gfloat     bmin[3];
	gfloat     bmax[3];

	/* parameters */
	guint      chunk_count;
	guint      seed;
	LrgFractureSeedMode seed_mode;
	guint      interior_material;
	gfloat     impact_radius;
	gfloat     grid_jitter;
	gfloat     impulse_threshold;
	gfloat     density;
	gboolean   has_impact;
	gfloat     impact[3];

	/* 0.16 parameters */
	LrgFracturePattern pattern;
	gfloat     grain[3];
	gfloat     elongation;
	guint      child_count;

	/* result */
	GArray    *seeds;           /* gfloat triples */
	GPtrArray *chunks;
	GArray    *bonds;           /* Bond, sorted by (a, b) */
	GPtrArray *children;        /* LrgFracture or NULL, one per chunk */
};

/* one shared face between two chunks */
typedef struct
{
	guint  a;
	guint  b;
	gfloat area;
	gfloat centroid[3];
	gfloat normal[3];
} Bond;

enum
{
	PROP_0,
	PROP_CHUNK_COUNT,
	PROP_SEED,
	PROP_SEED_MODE,
	PROP_INTERIOR_MATERIAL,
	PROP_IMPACT_RADIUS,
	PROP_GRID_JITTER,
	PROP_IMPULSE_THRESHOLD,
	PROP_DENSITY,
	PROP_PATTERN,
	PROP_ELONGATION,
	PROP_CHILD_CHUNK_COUNT,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

G_DEFINE_FINAL_TYPE (LrgFracture, lrg_fracture, G_TYPE_OBJECT)

G_DEFINE_QUARK (lrg-fracture-error-quark, lrg_fracture_error)

GType
lrg_fracture_error_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_FRACTURE_ERROR_INVALID, "LRG_FRACTURE_ERROR_INVALID", "invalid" },
			{ LRG_FRACTURE_ERROR_NOT_CLOSED, "LRG_FRACTURE_ERROR_NOT_CLOSED", "not-closed" },
			{ LRG_FRACTURE_ERROR_NOT_CONVEX, "LRG_FRACTURE_ERROR_NOT_CONVEX", "not-convex" },
			{ LRG_FRACTURE_ERROR_NO_SOURCE, "LRG_FRACTURE_ERROR_NO_SOURCE", "no-source" },
			{ LRG_FRACTURE_ERROR_PARSE, "LRG_FRACTURE_ERROR_PARSE", "parse" },
			{ LRG_FRACTURE_ERROR_NO_GPU, "LRG_FRACTURE_ERROR_NO_GPU", "no-gpu" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static (g_intern_static_string ("LrgFractureError"), values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

GType
lrg_fracture_pattern_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_FRACTURE_PATTERN_VORONOI, "LRG_FRACTURE_PATTERN_VORONOI", "voronoi" },
			{ LRG_FRACTURE_PATTERN_BRICK, "LRG_FRACTURE_PATTERN_BRICK", "brick" },
			{ LRG_FRACTURE_PATTERN_RADIAL, "LRG_FRACTURE_PATTERN_RADIAL", "radial" },
			{ LRG_FRACTURE_PATTERN_SPLINTER, "LRG_FRACTURE_PATTERN_SPLINTER", "splinter" },
			{ LRG_FRACTURE_PATTERN_SLICE, "LRG_FRACTURE_PATTERN_SLICE", "slice" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static (g_intern_static_string ("LrgFracturePattern"), values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

GType
lrg_fracture_seed_mode_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_FRACTURE_SEED_RANDOM, "LRG_FRACTURE_SEED_RANDOM", "random" },
			{ LRG_FRACTURE_SEED_IMPACT, "LRG_FRACTURE_SEED_IMPACT", "impact" },
			{ LRG_FRACTURE_SEED_GRID, "LRG_FRACTURE_SEED_GRID", "grid" },
			{ LRG_FRACTURE_SEED_CUSTOM, "LRG_FRACTURE_SEED_CUSTOM", "custom" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static (g_intern_static_string ("LrgFractureSeedMode"), values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

/* child_free:
 * Frees a child slot (NULL for chunks without a child). */
static void
child_free (gpointer data)
{
	if (data != NULL)
		g_object_unref (data);
}

static void
lrg_fracture_finalize (GObject *object)
{
	LrgFracture *self = LRG_FRACTURE (object);

	g_free (self->positions);
	g_free (self->texcoords);
	g_free (self->indices);
	g_free (self->materials);
	g_array_unref (self->seeds);
	g_ptr_array_unref (self->chunks);
	g_array_unref (self->bonds);
	g_ptr_array_unref (self->children);

	G_OBJECT_CLASS (lrg_fracture_parent_class)->finalize (object);
}

static void
lrg_fracture_set_property (GObject      *object,
                           guint         prop_id,
                           const GValue *value,
                           GParamSpec   *pspec)
{
	LrgFracture *self = LRG_FRACTURE (object);

	switch (prop_id)
	{
	case PROP_CHUNK_COUNT:
		if (self->chunk_count != g_value_get_uint (value))
		{
			self->chunk_count = g_value_get_uint (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	case PROP_SEED:
		if (self->seed != g_value_get_uint (value))
		{
			self->seed = g_value_get_uint (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	case PROP_SEED_MODE:
		if (self->seed_mode != (LrgFractureSeedMode) g_value_get_enum (value))
		{
			self->seed_mode = (LrgFractureSeedMode) g_value_get_enum (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	case PROP_INTERIOR_MATERIAL:
		if (self->interior_material != g_value_get_uint (value))
		{
			self->interior_material = g_value_get_uint (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	case PROP_IMPACT_RADIUS:
		if (self->impact_radius != g_value_get_float (value))
		{
			self->impact_radius = g_value_get_float (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	case PROP_GRID_JITTER:
		if (self->grid_jitter != g_value_get_float (value))
		{
			self->grid_jitter = g_value_get_float (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	case PROP_IMPULSE_THRESHOLD:
		if (self->impulse_threshold != g_value_get_float (value))
		{
			self->impulse_threshold = g_value_get_float (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	case PROP_DENSITY:
		if (self->density != g_value_get_float (value))
		{
			self->density = g_value_get_float (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	case PROP_PATTERN:
		if (self->pattern != (LrgFracturePattern) g_value_get_enum (value))
		{
			self->pattern = (LrgFracturePattern) g_value_get_enum (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	case PROP_ELONGATION:
		if (self->elongation != g_value_get_float (value))
		{
			self->elongation = g_value_get_float (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	case PROP_CHILD_CHUNK_COUNT:
		if (self->child_count != g_value_get_uint (value))
		{
			self->child_count = g_value_get_uint (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_fracture_get_property (GObject    *object,
                           guint       prop_id,
                           GValue     *value,
                           GParamSpec *pspec)
{
	LrgFracture *self = LRG_FRACTURE (object);

	switch (prop_id)
	{
	case PROP_CHUNK_COUNT:
		g_value_set_uint (value, self->chunk_count);
		break;
	case PROP_SEED:
		g_value_set_uint (value, self->seed);
		break;
	case PROP_SEED_MODE:
		g_value_set_enum (value, (gint) self->seed_mode);
		break;
	case PROP_INTERIOR_MATERIAL:
		g_value_set_uint (value, self->interior_material);
		break;
	case PROP_IMPACT_RADIUS:
		g_value_set_float (value, self->impact_radius);
		break;
	case PROP_GRID_JITTER:
		g_value_set_float (value, self->grid_jitter);
		break;
	case PROP_IMPULSE_THRESHOLD:
		g_value_set_float (value, self->impulse_threshold);
		break;
	case PROP_DENSITY:
		g_value_set_float (value, self->density);
		break;
	case PROP_PATTERN:
		g_value_set_enum (value, self->pattern);
		break;
	case PROP_ELONGATION:
		g_value_set_float (value, self->elongation);
		break;
	case PROP_CHILD_CHUNK_COUNT:
		g_value_set_uint (value, self->child_count);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_fracture_class_init (LrgFractureClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GParamFlags   rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->finalize = lrg_fracture_finalize;
	object_class->set_property = lrg_fracture_set_property;
	object_class->get_property = lrg_fracture_get_property;

	/**
	 * LrgFracture:chunk-count:
	 *
	 * Seed points to place (the chunk count when every seed lands inside).
	 */
	properties[PROP_CHUNK_COUNT] =
		g_param_spec_uint ("chunk-count", NULL, NULL, 1, LRG_FRACTURE_MAX_CHUNKS, 8, rw);

	/**
	 * LrgFracture:seed:
	 *
	 * Random seed of the seed placement (same seed, same pieces).
	 */
	properties[PROP_SEED] =
		g_param_spec_uint ("seed", NULL, NULL, 0, G_MAXUINT, 1, rw);

	/**
	 * LrgFracture:seed-mode:
	 *
	 * How seeds are placed (#LrgFractureSeedMode).
	 */
	properties[PROP_SEED_MODE] =
		g_param_spec_enum ("seed-mode", NULL, NULL, LRG_TYPE_FRACTURE_SEED_MODE,
		                   LRG_FRACTURE_SEED_RANDOM, rw);

	/**
	 * LrgFracture:interior-material:
	 *
	 * Material id of the cut faces.
	 */
	properties[PROP_INTERIOR_MATERIAL] =
		g_param_spec_uint ("interior-material", NULL, NULL, 0, G_MAXUINT32, 1, rw);

	/**
	 * LrgFracture:impact-radius:
	 *
	 * Spread of %LRG_FRACTURE_SEED_IMPACT seeds round the impact point in
	 * metres; 0 uses half the bounds diagonal.
	 */
	properties[PROP_IMPACT_RADIUS] =
		g_param_spec_float ("impact-radius", NULL, NULL, 0.0f, G_MAXFLOAT, 0.0f, rw);

	/**
	 * LrgFracture:grid-jitter:
	 *
	 * Random offset of %LRG_FRACTURE_SEED_GRID seeds as a fraction of a
	 * grid cell (0 = regular boxes).
	 */
	properties[PROP_GRID_JITTER] =
		g_param_spec_float ("grid-jitter", NULL, NULL, 0.0f, 1.0f, 0.3f, rw);

	/**
	 * LrgFracture:impulse-threshold:
	 *
	 * Contact impulse (N·s) at which lrg_fracture_should_break() says yes.
	 */
	properties[PROP_IMPULSE_THRESHOLD] =
		g_param_spec_float ("impulse-threshold", NULL, NULL, 0.0f, G_MAXFLOAT, 50.0f, rw);

	/**
	 * LrgFracture:density:
	 *
	 * Density in kg/m³ used for chunk masses (1000 = water, 2400 =
	 * concrete).
	 */
	properties[PROP_DENSITY] =
		g_param_spec_float ("density", NULL, NULL, 0.001f, G_MAXFLOAT, 1000.0f, rw);

	/**
	 * LrgFracture:pattern:
	 *
	 * The shape language of the chunks (#LrgFracturePattern). Voronoi
	 * places seeds by #LrgFracture:seed-mode; the other patterns place
	 * their own (a custom seed mode with seed points always wins).
	 *
	 * Since: 0.16
	 */
	properties[PROP_PATTERN] =
		g_param_spec_enum ("pattern", NULL, NULL, LRG_TYPE_FRACTURE_PATTERN,
		                   LRG_FRACTURE_PATTERN_VORONOI, rw);

	/**
	 * LrgFracture:elongation:
	 *
	 * How many times longer than wide %LRG_FRACTURE_PATTERN_SPLINTER
	 * chunks are along the grain axis.
	 *
	 * Since: 0.16
	 */
	properties[PROP_ELONGATION] =
		g_param_spec_float ("elongation", NULL, NULL, 1.0f, 50.0f, 4.0f, rw);

	/**
	 * LrgFracture:child-chunk-count:
	 *
	 * Pieces per chunk for lrg_fracture_build_child() and
	 * lrg_fracture_build_hierarchy().
	 *
	 * Since: 0.16
	 */
	properties[PROP_CHILD_CHUNK_COUNT] =
		g_param_spec_uint ("child-chunk-count", NULL, NULL, 2, 64, 6, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_fracture_init (LrgFracture *self)
{
	self->seeds = g_array_new (FALSE, FALSE, sizeof (gfloat));
	self->chunks = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_fracture_chunk_unref);
	self->chunk_count = 8;
	self->seed = 1;
	self->seed_mode = LRG_FRACTURE_SEED_RANDOM;
	self->interior_material = 1;
	self->grid_jitter = 0.3f;
	self->impulse_threshold = 50.0f;
	self->density = 1000.0f;
	self->pattern = LRG_FRACTURE_PATTERN_VORONOI;
	self->grain[1] = 1.0f;
	self->elongation = 4.0f;
	self->child_count = 6;
	self->bonds = g_array_new (FALSE, FALSE, sizeof (Bond));
	self->children = g_ptr_array_new_with_free_func (child_free);
}

LrgFracture *
lrg_fracture_new (void)
{
	return g_object_new (LRG_TYPE_FRACTURE, NULL);
}

/* ==========================================================================
 * Vector helpers
 * ========================================================================== */

static inline void
v3_sub (const gfloat *a, const gfloat *b, gfloat *out)
{
	out[0] = a[0] - b[0];
	out[1] = a[1] - b[1];
	out[2] = a[2] - b[2];
}

static inline gfloat
v3_dot (const gfloat *a, const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static inline void
v3_cross (const gfloat *a, const gfloat *b, gfloat *out)
{
	gfloat x = a[1] * b[2] - a[2] * b[1];
	gfloat y = a[2] * b[0] - a[0] * b[2];
	gfloat z = a[0] * b[1] - a[1] * b[0];

	out[0] = x;
	out[1] = y;
	out[2] = z;
}

static inline gfloat
v3_len (const gfloat *a)
{
	return sqrtf (v3_dot (a, a));
}

/* ==========================================================================
 * Mass properties (Eberly, "Polyhedral Mass Properties (Revisited)")
 * ========================================================================== */

static void
subexpressions (gdouble  w0,
                gdouble  w1,
                gdouble  w2,
                gdouble *f1,
                gdouble *f2,
                gdouble *f3,
                gdouble *g0,
                gdouble *g1,
                gdouble *g2)
{
	gdouble temp0 = w0 + w1;
	gdouble temp1 = w0 * w0;
	gdouble temp2 = temp1 + w1 * temp0;

	*f1 = temp0 + w2;
	*f2 = temp2 + w2 * (*f1);
	*f3 = w0 * temp1 + w1 * temp2 + w2 * (*f2);
	*g0 = *f2 + w0 * (*f1 + w0);
	*g1 = *f2 + w1 * (*f1 + w1);
	*g2 = *f2 + w2 * (*f1 + w2);
}

/*
 * Volume, centre of mass and inertia (unit density, about the COM,
 * column-major) of a closed, outward-wound triangle mesh.
 */
static void
mesh_mass_properties (const gfloat  *pos,
                      const guint32 *idx,
                      guint          n_idx,
                      gfloat        *out_volume,
                      gfloat        *out_com,
                      gfloat        *out_inertia)
{
	static const gdouble mult[10] = {
		1.0 / 6.0, 1.0 / 24.0, 1.0 / 24.0, 1.0 / 24.0, 1.0 / 60.0,
		1.0 / 60.0, 1.0 / 60.0, 1.0 / 120.0, 1.0 / 120.0, 1.0 / 120.0
	};
	gdouble intg[10] = { 0 };
	gdouble mass;
	gdouble cm[3];
	gdouble xx, yy, zz, xy, yz, xz;
	guint   t;
	guint   i;

	for (t = 0; t + 2 < n_idx; t += 3)
	{
		const gfloat *p0 = pos + 3 * idx[t];
		const gfloat *p1 = pos + 3 * idx[t + 1];
		const gfloat *p2 = pos + 3 * idx[t + 2];
		gdouble x0 = p0[0], y0 = p0[1], z0 = p0[2];
		gdouble x1 = p1[0], y1 = p1[1], z1 = p1[2];
		gdouble x2 = p2[0], y2 = p2[1], z2 = p2[2];
		gdouble a1 = x1 - x0, b1 = y1 - y0, c1 = z1 - z0;
		gdouble a2 = x2 - x0, b2 = y2 - y0, c2 = z2 - z0;
		gdouble d0 = b1 * c2 - b2 * c1;
		gdouble d1 = a2 * c1 - a1 * c2;
		gdouble d2 = a1 * b2 - a2 * b1;
		gdouble f1x, f2x, f3x, g0x, g1x, g2x;
		gdouble f1y, f2y, f3y, g0y, g1y, g2y;
		gdouble f1z, f2z, f3z, g0z, g1z, g2z;

		subexpressions (x0, x1, x2, &f1x, &f2x, &f3x, &g0x, &g1x, &g2x);
		subexpressions (y0, y1, y2, &f1y, &f2y, &f3y, &g0y, &g1y, &g2y);
		subexpressions (z0, z1, z2, &f1z, &f2z, &f3z, &g0z, &g1z, &g2z);

		intg[0] += d0 * f1x;
		intg[1] += d0 * f2x;
		intg[2] += d1 * f2y;
		intg[3] += d2 * f2z;
		intg[4] += d0 * f3x;
		intg[5] += d1 * f3y;
		intg[6] += d2 * f3z;
		intg[7] += d0 * (y0 * g0x + y1 * g1x + y2 * g2x);
		intg[8] += d1 * (z0 * g0y + z1 * g1y + z2 * g2y);
		intg[9] += d2 * (x0 * g0z + x1 * g1z + x2 * g2z);
	}
	for (i = 0; i < 10; i++)
		intg[i] *= mult[i];

	mass = intg[0];
	if (mass <= 0.0)
	{
		*out_volume = 0.0f;
		memset (out_com, 0, 3 * sizeof (gfloat));
		memset (out_inertia, 0, 9 * sizeof (gfloat));
		return;
	}
	cm[0] = intg[1] / mass;
	cm[1] = intg[2] / mass;
	cm[2] = intg[3] / mass;
	xx = intg[5] + intg[6] - mass * (cm[1] * cm[1] + cm[2] * cm[2]);
	yy = intg[4] + intg[6] - mass * (cm[2] * cm[2] + cm[0] * cm[0]);
	zz = intg[4] + intg[5] - mass * (cm[0] * cm[0] + cm[1] * cm[1]);
	xy = -(intg[7] - mass * cm[0] * cm[1]);
	yz = -(intg[8] - mass * cm[1] * cm[2]);
	xz = -(intg[9] - mass * cm[2] * cm[0]);

	*out_volume = (gfloat) mass;
	out_com[0] = (gfloat) cm[0];
	out_com[1] = (gfloat) cm[1];
	out_com[2] = (gfloat) cm[2];
	out_inertia[0] = (gfloat) xx; out_inertia[3] = (gfloat) xy; out_inertia[6] = (gfloat) xz;
	out_inertia[1] = (gfloat) xy; out_inertia[4] = (gfloat) yy; out_inertia[7] = (gfloat) yz;
	out_inertia[2] = (gfloat) xz; out_inertia[5] = (gfloat) yz; out_inertia[8] = (gfloat) zz;
}

/* ==========================================================================
 * Source mesh
 * ========================================================================== */

static void
clear_chunks (LrgFracture *self)
{
	g_ptr_array_set_size (self->chunks, 0);
	g_array_set_size (self->bonds, 0);
	g_ptr_array_set_size (self->children, 0);
}

/* weld_indices:
 * The indices with every vertex replaced by the first vertex at exactly
 * the same position (texture seams split vertices; closedness is about
 * positions). */
static guint32 *
weld_indices (const gfloat   *positions,
              guint           n_vertices,
              const guint32  *indices,
              guint           n_indices)
{
	g_autoptr(GHashTable) first = g_hash_table_new (g_bytes_hash, g_bytes_equal);
	g_autoptr(GPtrArray)  keys = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	g_autofree guint32   *map = g_new (guint32, MAX (n_vertices, 1u));
	guint32              *out = g_new (guint32, MAX (n_indices, 1u));
	guint                 i;

	for (i = 0; i < n_vertices; i++)
	{
		GBytes  *key = g_bytes_new (positions + 3 * i, 3 * sizeof (gfloat));
		gpointer v;

		if (g_hash_table_lookup_extended (first, key, NULL, &v))
		{
			map[i] = GPOINTER_TO_UINT (v);
			g_bytes_unref (key);
		}
		else
		{
			map[i] = i;
			g_hash_table_insert (first, key, GUINT_TO_POINTER (i));
			g_ptr_array_add (keys, key);
		}
	}
	for (i = 0; i < n_indices; i++)
		out[i] = map[indices[i]];
	return out;
}

/* check_closed_welded:
 * check_closed() on the position-welded triangles. */
static gboolean check_closed (guint          n_vertices,
                              guint          n_indices,
                              const guint32 *indices);

static gboolean
check_closed_welded (const gfloat   *positions,
                     guint           n_vertices,
                     guint           n_indices,
                     const guint32  *indices)
{
	g_autofree guint32 *welded = weld_indices (positions, n_vertices, indices, n_indices);

	return check_closed (n_vertices, n_indices, welded);
}

/* Checks that the triangles close up: every directed edge is matched by
 * as many reverse edges (0.16: a watertight surface, possibly touching
 * itself along an edge, as two cubes sharing an edge do; 0.15 and before
 * demanded exactly one reverse each). */
static gboolean
check_closed (guint          n_vertices,
              guint          n_indices,
              const guint32 *indices)
{
	g_autoptr(GHashTable) count = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	GHashTableIter        it;
	gpointer              key;
	gpointer              value;
	guint                 i;

	for (i = 0; i < n_indices; i++)
	{
		guint32 a = indices[i];
		guint32 b = indices[i - i % 3 + (i % 3 + 1) % 3];
		gint64 *k = g_new (gint64, 1);
		gint    c;

		*k = ((gint64) a << 32) | (gint64) b;
		c = GPOINTER_TO_INT (g_hash_table_lookup (count, k));
		g_hash_table_replace (count, k, GINT_TO_POINTER (c + 1));
	}
	g_hash_table_iter_init (&it, count);
	while (g_hash_table_iter_next (&it, &key, &value))
	{
		gint64 k = *(gint64 *) key;
		gint64 rev = ((k & 0xffffffff) << 32) | (gint64) ((guint64) k >> 32);

		if (GPOINTER_TO_INT (g_hash_table_lookup (count, &rev)) != GPOINTER_TO_INT (value))
			return FALSE;
	}
	(void) n_vertices;
	return TRUE;
}

gboolean
lrg_fracture_set_mesh (LrgFracture    *self,
                       guint           n_vertices,
                       const gfloat   *positions,
                       const gfloat   *texcoords,
                       guint           n_indices,
                       const guint32  *indices,
                       const guint32  *materials,
                       GError        **error)
{
	gfloat size;
	gfloat bmin[3];
	gfloat bmax[3];
	gfloat volume;
	gfloat com[3];
	gfloat inertia[9];
	guint  i;
	guint  t;
	guint  k;
	g_autofree gfloat *canon = NULL;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);

	if (n_vertices < 4 || n_vertices > FRACTURE_MAX_SOURCE_VERTS || positions == NULL
	    || indices == NULL || n_indices < 12 || (n_indices % 3) != 0)
	{
		g_set_error (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_INVALID,
		             "Invalid fracture source: %u vertices, %u indices", n_vertices, n_indices);
		return FALSE;
	}
	for (i = 0; i < 3 * n_vertices; i++)
	{
		if (!isfinite (positions[i]))
		{
			g_set_error (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_INVALID,
			             "Vertex %u of the fracture source is not finite", i / 3);
			return FALSE;
		}
	}
	/* -0.0 and 0.0 are one position: welding and the clipper compare
	 * bit patterns, so fold the sign of zeros (x + 0.0f is +0.0f for
	 * either zero and x otherwise) */
	canon = g_new (gfloat, 3 * (gsize) n_vertices);
	for (i = 0; i < 3 * n_vertices; i++)
		canon[i] = positions[i] + 0.0f;
	positions = canon;
	for (i = 0; i < n_indices; i++)
	{
		if (indices[i] >= n_vertices)
		{
			g_set_error (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_INVALID,
			             "Index %u of the fracture source is out of range", i);
			return FALSE;
		}
	}
	if (!check_closed_welded (positions, n_vertices, n_indices, indices))
	{
		g_set_error_literal (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_NOT_CLOSED,
		                     "The fracture source is not a closed, welded triangle mesh");
		return FALSE;
	}

	memcpy (bmin, positions, 3 * sizeof (gfloat));
	memcpy (bmax, positions, 3 * sizeof (gfloat));
	for (i = 1; i < n_vertices; i++)
		for (k = 0; k < 3; k++)
		{
			bmin[k] = MIN (bmin[k], positions[3 * i + k]);
			bmax[k] = MAX (bmax[k], positions[3 * i + k]);
		}
	{
		gfloat diag[3];

		v3_sub (bmax, bmin, diag);
		size = v3_len (diag);
	}

	/* Any closed solid works (0.16): convex or not, the clipper closes every
	 * cut with caps built from its boundary loops. */
	(void) t;
	(void) size;

	mesh_mass_properties (positions, indices, n_indices, &volume, com, inertia);
	if (!(volume > 0.0f))
	{
		g_set_error_literal (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_INVALID,
		                     "The fracture source has no volume (or is wound inside out)");
		return FALSE;
	}

	g_free (self->positions);
	g_free (self->texcoords);
	g_free (self->indices);
	g_free (self->materials);
	self->n_vertices = n_vertices;
	self->n_indices = n_indices;
	self->positions = g_memdup2 (positions, 3 * sizeof (gfloat) * n_vertices);
	self->texcoords = texcoords != NULL ? g_memdup2 (texcoords, 2 * sizeof (gfloat) * n_vertices)
	                                    : g_new0 (gfloat, 2 * (gsize) n_vertices);
	self->indices = g_memdup2 (indices, sizeof (guint32) * n_indices);
	self->materials = materials != NULL ? g_memdup2 (materials, sizeof (guint32) * (n_indices / 3))
	                                    : g_new0 (guint32, n_indices / 3);
	self->source_volume = volume;
	memcpy (self->bmin, bmin, sizeof (bmin));
	memcpy (self->bmax, bmax, sizeof (bmax));
	clear_chunks (self);
	return TRUE;
}

gboolean
lrg_fracture_set_box (LrgFracture   *self,
                      const gfloat  *half_extents,
                      GError       **error)
{
	/* Face axis, then two in-plane axes giving a CCW (outward) quad. */
	static const gint faces[6][3] = {
		{ 0, 1, 2 }, { 0, 2, 1 }, { 1, 2, 0 }, { 1, 0, 2 }, { 2, 0, 1 }, { 2, 1, 0 }
	};
	gfloat  pos[72];
	gfloat  uv[48];
	guint32 idx[36];
	guint   f;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	g_return_val_if_fail (half_extents != NULL, FALSE);
	if (!(half_extents[0] > 0.0f) || !(half_extents[1] > 0.0f) || !(half_extents[2] > 0.0f)
	    || !isfinite (half_extents[0]) || !isfinite (half_extents[1]) || !isfinite (half_extents[2]))
	{
		g_set_error_literal (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_INVALID,
		                     "Box half extents must be positive");
		return FALSE;
	}

	for (f = 0; f < 6; f++)
	{
		/* Faces 0,2,4 are +axis, 1,3,5 -axis; the (u, v) order flips with the sign. */
		gint   axis = faces[f][0];
		gint   ua = faces[f][1];
		gint   va = faces[f][2];
		gfloat sign = (f % 2 == 0) ? 1.0f : -1.0f;
		static const gfloat cu[4] = { -1.0f, 1.0f, 1.0f, -1.0f };
		static const gfloat cv[4] = { -1.0f, -1.0f, 1.0f, 1.0f };
		guint  c;

		for (c = 0; c < 4; c++)
		{
			gfloat *p = pos + 3 * (4 * f + c);

			p[axis] = sign * half_extents[axis];
			p[ua] = cu[c] * half_extents[ua];
			p[va] = cv[c] * half_extents[va];
			uv[2 * (4 * f + c)] = 0.5f * (cu[c] + 1.0f);
			uv[2 * (4 * f + c) + 1] = 0.5f * (1.0f - cv[c]);
		}
		idx[6 * f] = 4 * f;
		idx[6 * f + 1] = 4 * f + 1;
		idx[6 * f + 2] = 4 * f + 2;
		idx[6 * f + 3] = 4 * f;
		idx[6 * f + 4] = 4 * f + 2;
		idx[6 * f + 5] = 4 * f + 3;
		/* Make the winding outward. */
		{
			gfloat e1[3];
			gfloat e2[3];
			gfloat n[3];

			v3_sub (pos + 3 * (4 * f + 1), pos + 3 * (4 * f), e1);
			v3_sub (pos + 3 * (4 * f + 2), pos + 3 * (4 * f), e2);
			v3_cross (e1, e2, n);
			if (n[axis] * sign < 0.0f)
			{
				idx[6 * f + 1] = 4 * f + 2;
				idx[6 * f + 2] = 4 * f + 1;
				idx[6 * f + 4] = 4 * f + 3;
				idx[6 * f + 5] = 4 * f + 2;
			}
		}
	}

	/*
	 * The box's 24 corners are split per face (texture coordinates), so
	 * weld positions for the closed-mesh check: map each corner to the
	 * first one at the same place.
	 */
	{
		guint32 weld[24];
		guint32 welded_idx[36];
		gfloat  welded_pos[24];
		gfloat  welded_uv[16];
		guint   n = 0;
		guint   i;
		guint   j;

		for (i = 0; i < 24; i++)
		{
			weld[i] = G_MAXUINT32;
			for (j = 0; j < n; j++)
				if (welded_pos[3 * j] == pos[3 * i] && welded_pos[3 * j + 1] == pos[3 * i + 1]
				    && welded_pos[3 * j + 2] == pos[3 * i + 2])
					weld[i] = j;
			if (weld[i] == G_MAXUINT32)
			{
				memcpy (welded_pos + 3 * n, pos + 3 * i, 3 * sizeof (gfloat));
				memcpy (welded_uv + 2 * n, uv + 2 * i, 2 * sizeof (gfloat));
				weld[i] = n++;
			}
		}
		for (i = 0; i < 36; i++)
			welded_idx[i] = weld[idx[i]];
		if (!lrg_fracture_set_mesh (self, n, welded_pos, NULL, 36, welded_idx, NULL, error))
			return FALSE;
	}

	/*
	 * Keep the per-face texture coordinates: the clipper interpolates
	 * UVs per polygon corner, so store the unwelded corners for faces.
	 */
	g_free (self->positions);
	g_free (self->texcoords);
	g_free (self->indices);
	self->n_vertices = 24;
	self->positions = g_memdup2 (pos, sizeof (pos));
	self->texcoords = g_memdup2 (uv, sizeof (uv));
	self->indices = g_memdup2 (idx, sizeof (idx));
	return TRUE;
}

gboolean
lrg_fracture_has_source (LrgFracture *self)
{
	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	return self->positions != NULL;
}

gfloat
lrg_fracture_get_source_volume (LrgFracture *self)
{
	g_return_val_if_fail (LRG_IS_FRACTURE (self), 0.0f);
	return self->positions != NULL ? self->source_volume : 0.0f;
}

gboolean
lrg_fracture_get_source_bounds (LrgFracture *self,
                                gfloat      *out_min,
                                gfloat      *out_max)
{
	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	g_return_val_if_fail (out_min != NULL && out_max != NULL, FALSE);
	if (self->positions == NULL)
		return FALSE;
	memcpy (out_min, self->bmin, 3 * sizeof (gfloat));
	memcpy (out_max, self->bmax, 3 * sizeof (gfloat));
	return TRUE;
}

void
lrg_fracture_set_impact_point (LrgFracture  *self,
                               const gfloat *point)
{
	g_return_if_fail (LRG_IS_FRACTURE (self));
	self->has_impact = point != NULL;
	if (point != NULL)
		memcpy (self->impact, point, sizeof (self->impact));
}

gboolean
lrg_fracture_get_impact_point (LrgFracture *self,
                               gfloat      *out)
{
	guint k;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	if (self->has_impact)
		memcpy (out, self->impact, sizeof (self->impact));
	else
		for (k = 0; k < 3; k++)
			out[k] = 0.5f * (self->bmin[k] + self->bmax[k]);
	return self->has_impact;
}

gboolean
lrg_fracture_set_seed_points (LrgFracture  *self,
                              const gfloat *points,
                              guint         n_floats)
{
	guint i;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	if (points == NULL || n_floats == 0)
	{
		g_array_set_size (self->seeds, 0);
		if (self->seed_mode == LRG_FRACTURE_SEED_CUSTOM)
			g_object_set (self, "seed-mode", LRG_FRACTURE_SEED_RANDOM, NULL);
		return TRUE;
	}
	if (n_floats % 3 != 0 || n_floats > 3 * LRG_FRACTURE_MAX_CHUNKS)
		return FALSE;
	for (i = 0; i < n_floats; i++)
		if (!isfinite (points[i]))
			return FALSE;
	g_array_set_size (self->seeds, 0);
	g_array_append_vals (self->seeds, points, n_floats);
	g_object_set (self, "seed-mode", LRG_FRACTURE_SEED_CUSTOM, NULL);
	return TRUE;
}

const gfloat *
lrg_fracture_get_seed_points (LrgFracture *self,
                              guint       *n_floats)
{
	g_return_val_if_fail (LRG_IS_FRACTURE (self), NULL);
	if (n_floats != NULL)
		*n_floats = self->seeds->len;
	return self->seeds->len > 0 ? (const gfloat *) self->seeds->data : NULL;
}

/* ==========================================================================
 * Seeds
 * ========================================================================== */

/* inside_source:
 * TRUE when @p is inside the source: its generalized winding number is
 * over one half (exact for closed meshes, convex or not). */
static gboolean
inside_source (LrgFracture  *self,
               const gfloat *p)
{
	gdouble q[3] = { p[0], p[1], p[2] };
	guint   k;

	for (k = 0; k < 3; k++)
		if (p[k] < self->bmin[k] || p[k] > self->bmax[k])
			return FALSE;
	return lrg_fx_winding_number (self->positions, self->indices, self->n_indices, q) > 0.5;
}

/* grid_dims:
 * The grid whose cell count is closest to @target, ties to the one whose
 * cells are closest to cubes (smallest summed log ratio of the per-axis
 * counts to the ideal ones). */
static void
grid_dims (const gfloat *ext,
           guint         target,
           guint        *dims)
{
	gfloat vol = MAX (ext[0], 1e-6f) * MAX (ext[1], 1e-6f) * MAX (ext[2], 1e-6f);
	gfloat cell = (gfloat) lrg_det_cbrt (vol / (gfloat) target);
	gfloat best_score = G_MAXFLOAT;
	guint  best_diff = G_MAXUINT;
	guint  nx;
	guint  ny;
	guint  nz;

	dims[0] = dims[1] = dims[2] = 1;
	for (nx = 1; nx <= target; nx++)
	for (ny = 1; nx * ny <= target; ny++)
	for (nz = 1; nx * ny * nz <= target + target / 2 + 1; nz++)
	{
		guint  prod = nx * ny * nz;
		guint  diff = prod > target ? prod - target : target - prod;
		gfloat score = fabsf ((gfloat) lrg_det_log ((gfloat) nx * cell / MAX (ext[0], 1e-6f)))
		               + fabsf ((gfloat) lrg_det_log ((gfloat) ny * cell / MAX (ext[1], 1e-6f)))
		               + fabsf ((gfloat) lrg_det_log ((gfloat) nz * cell / MAX (ext[2], 1e-6f)));

		if (diff < best_diff || (diff == best_diff && score < best_score))
		{
			best_diff = diff;
			best_score = score;
			dims[0] = nx;
			dims[1] = ny;
			dims[2] = nz;
		}
	}
}

/* seeds_brick:
 * A grid whose courses (layers along the axis closest to the grain) are
 * offset by half a cell along the longest other axis: running bond. */
static void
seeds_brick (LrgFracture *self,
             GRand       *rng,
             const gfloat *ext)
{
	guint dims[3];
	guint up = 0;
	guint run = G_MAXUINT;
	guint x;
	guint y;
	guint z;
	guint k;

	/* bricks are about twice as long as they are high */
	{
		gfloat stretched[3];

		for (k = 0; k < 3; k++)
		{
			if (fabsf (self->grain[k]) > fabsf (self->grain[up]))
				up = k;
		}
		for (k = 0; k < 3; k++)
		{
			if (k != up && (run == G_MAXUINT || ext[k] > ext[run]))
				run = k;
		}
		memcpy (stretched, ext, sizeof (stretched));
		stretched[run] *= 0.5f;
		grid_dims (stretched, self->chunk_count, dims);
	}
	for (z = 0; z < dims[2]; z++)
	for (y = 0; y < dims[1]; y++)
	for (x = 0; x < dims[0]; x++)
	{
		guint  c[3] = { x, y, z };
		gfloat p[3];

		for (k = 0; k < 3; k++)
		{
			gfloat step = ext[k] / (gfloat) dims[k];
			gfloat jitter = 0.3f * self->grid_jitter * ((gfloat) g_rand_double (rng) - 0.5f);
			gfloat shift = (k == run && (c[up] & 1u)) ? 0.5f : 0.0f;

			p[k] = self->bmin[k] + step * ((gfloat) c[k] + 0.5f + shift + jitter);
		}
		if (inside_source (self, p))
			g_array_append_vals (self->seeds, p, 3);
	}
}

/* seeds_radial:
 * A centre seed and rings round the impact point in the plane of the two
 * largest extents (a pane), ring k at radius R (k / K)^1.6 with 6 k
 * seeds: long shards at the rim, fine ones at the hit. */
static void
seeds_radial (LrgFracture *self,
              GRand       *rng,
              const gfloat *ext)
{
	gfloat centre[3];
	guint  thin = 0;
	guint  a;
	guint  b;
	guint  rings = 1;
	gfloat radius = 0.0f;
	guint  k;
	guint  i;

	lrg_fracture_get_impact_point (self, centre);
	for (k = 1; k < 3; k++)
		if (ext[k] < ext[thin])
			thin = k;
	a = (thin + 1) % 3;
	b = (thin + 2) % 3;
	/* pane seeds sit mid-depth; the radius reaches the farthest corner */
	centre[thin] = 0.5f * (self->bmin[thin] + self->bmax[thin]);
	for (k = 0; k < 4; k++)
	{
		gfloat ca = (k & 1u) ? self->bmax[a] : self->bmin[a];
		gfloat cb = (k & 2u) ? self->bmax[b] : self->bmin[b];

		radius = MAX (radius, hypotf (ca - centre[a], cb - centre[b]));
	}
	while (1 + 3 * rings * (rings + 1) < self->chunk_count && rings < 32)
		rings++;

	if (inside_source (self, centre))
		g_array_append_vals (self->seeds, centre, 3);
	for (k = 1; k <= rings; k++)
	{
		gfloat r = radius * (gfloat) lrg_det_pow ((gfloat) k / (gfloat) rings, 1.6f);
		guint  m = 6 * k;
		gfloat offset = (gfloat) g_rand_double_range (rng, 0.0, 2.0 * G_PI);

		for (i = 0; i < m; i++)
		{
			gfloat theta = offset + (gfloat) (2.0 * G_PI) * ((gfloat) i + 0.25f * self->grid_jitter *
			                         ((gfloat) g_rand_double (rng) - 0.5f)) / (gfloat) m;
			gfloat rr = r * (1.0f - 0.1f * self->grid_jitter * (gfloat) g_rand_double (rng));
			gfloat p[3];

			p[thin] = centre[thin];
			p[a] = centre[a] + rr * (gfloat) lrg_det_cos (theta);
			p[b] = centre[b] + rr * (gfloat) lrg_det_sin (theta);
			if (inside_source (self, p))
				g_array_append_vals (self->seeds, p, 3);
		}
	}
}

/* seeds_slice:
 * Seeds on the grain line through the bounds centre: the Voronoi cells
 * of collinear seeds are parallel slabs across the grain. */
static void
seeds_slice (LrgFracture *self,
             GRand       *rng,
             const gfloat *ext)
{
	gfloat centre[3];
	gfloat length = 0.0f;
	guint  i;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		centre[k] = 0.5f * (self->bmin[k] + self->bmax[k]);
		length += fabsf (self->grain[k]) * ext[k];
	}
	for (i = 0; i < self->chunk_count; i++)
	{
		gfloat t = length * (((gfloat) i + 0.5f + 0.4f * self->grid_jitter *
		                     ((gfloat) g_rand_double (rng) - 0.5f)) / (gfloat) self->chunk_count - 0.5f);
		gfloat p[3];

		for (k = 0; k < 3; k++)
			p[k] = centre[k] + self->grain[k] * t;
		if (inside_source (self, p))
			g_array_append_vals (self->seeds, p, 3);
	}
}

static void
generate_seeds (LrgFracture *self,
                guint        seed)
{
	g_autoptr(GRand) rng = g_rand_new_with_seed (seed);
	gfloat           ext[3];
	guint            target = self->chunk_count;
	guint            tries = 0;
	guint            k;

	g_array_set_size (self->seeds, 0);
	v3_sub (self->bmax, self->bmin, ext);

	/* patterns other than Voronoi place their own seeds; a layout that
	 * misses the solid entirely (a slice line through a hollow) falls
	 * back to random seeds below */
	switch (self->pattern)
	{
	case LRG_FRACTURE_PATTERN_BRICK:
		seeds_brick (self, rng, ext);
		if (self->seeds->len > 0)
			return;
		break;
	case LRG_FRACTURE_PATTERN_RADIAL:
		seeds_radial (self, rng, ext);
		if (self->seeds->len > 0)
			return;
		break;
	case LRG_FRACTURE_PATTERN_SLICE:
		seeds_slice (self, rng, ext);
		if (self->seeds->len > 0)
			return;
		break;
	case LRG_FRACTURE_PATTERN_SPLINTER:
	case LRG_FRACTURE_PATTERN_VORONOI:
	default:
		break;   /* the seed mode (splinter: stretched by the build's metric) */
	}

	switch (self->pattern == LRG_FRACTURE_PATTERN_VORONOI || self->pattern == LRG_FRACTURE_PATTERN_SPLINTER
	        ? self->seed_mode : LRG_FRACTURE_SEED_RANDOM)
	{
	case LRG_FRACTURE_SEED_GRID:
		{
			guint  dims[3];
			guint  x;
			guint  y;
			guint  z;

			grid_dims (ext, target, dims);
			for (z = 0; z < dims[2]; z++)
			for (y = 0; y < dims[1]; y++)
			for (x = 0; x < dims[0]; x++)
			{
				guint  c[3] = { x, y, z };
				gfloat p[3];

				for (k = 0; k < 3; k++)
				{
					gfloat step = ext[k] / (gfloat) dims[k];
					gfloat jitter = self->grid_jitter * ((gfloat) g_rand_double (rng) - 0.5f);

					p[k] = self->bmin[k] + step * ((gfloat) c[k] + 0.5f + jitter);
				}
				if (inside_source (self, p))
					g_array_append_vals (self->seeds, p, 3);
			}
		}
		break;

	case LRG_FRACTURE_SEED_IMPACT:
		{
			gfloat centre[3];
			gfloat radius = self->impact_radius > 0.0f ? self->impact_radius : 0.5f * v3_len (ext);

			lrg_fracture_get_impact_point (self, centre);
			while (self->seeds->len < 3 * target && tries++ < 64 * target)
			{
				gfloat dir[3];
				gfloat len;
				gfloat r;
				gfloat p[3];

				for (k = 0; k < 3; k++)
					dir[k] = (gfloat) g_rand_double_range (rng, -1.0, 1.0);
				len = v3_len (dir);
				if (len > 1.0f || len < 1e-4f)
					continue;
				/* u^3 radial distribution: dense at the impact, sparse far away. */
				r = (gfloat) g_rand_double (rng);
				r = radius * r * r * r;
				for (k = 0; k < 3; k++)
					p[k] = centre[k] + dir[k] / len * r;
				if (inside_source (self, p))
					g_array_append_vals (self->seeds, p, 3);
			}
		}
		break;

	case LRG_FRACTURE_SEED_RANDOM:
	case LRG_FRACTURE_SEED_CUSTOM:
	default:
		while (self->seeds->len < 3 * target && tries++ < 64 * target)
		{
			gfloat p[3];

			for (k = 0; k < 3; k++)
				p[k] = self->bmin[k] + ext[k] * (gfloat) g_rand_double (rng);
			if (inside_source (self, p))
				g_array_append_vals (self->seeds, p, 3);
		}
		break;
	}
}

/* ==========================================================================
 * Build
 * ========================================================================== */

typedef struct
{
	gfloat dist2;
	guint  index;
} SeedDistance;

static gint
seed_distance_compare (gconstpointer a,
                       gconstpointer b)
{
	const SeedDistance *x = a;
	const SeedDistance *y = b;

	if (x->dist2 != y->dist2)
		return x->dist2 < y->dist2 ? -1 : 1;
	return x->index < y->index ? -1 : (x->index > y->index ? 1 : 0);
}

/* source_faces:
 * The source as one face per triangle, mapped through the row-major 3x3
 * metric @m (NULL for none). */
static GArray *
source_faces (LrgFracture   *self,
              const gdouble *m)
{
	GArray *faces = lrg_fx_faces_new ();
	guint   t;

	for (t = 0; t < self->n_indices; t += 3)
	{
		LrgFxCorner c[3];
		guint       k;

		for (k = 0; k < 3; k++)
		{
			guint   v = self->indices[t + k];
			gdouble p[3] = { self->positions[3 * v], self->positions[3 * v + 1], self->positions[3 * v + 2] };

			if (m != NULL)
			{
				c[k].p[0] = m[0] * p[0] + m[1] * p[1] + m[2] * p[2];
				c[k].p[1] = m[3] * p[0] + m[4] * p[1] + m[5] * p[2];
				c[k].p[2] = m[6] * p[0] + m[7] * p[1] + m[8] * p[2];
			}
			else
			{
				memcpy (c[k].p, p, sizeof (p));
			}
			c[k].uv[0] = self->texcoords[2 * v];
			c[k].uv[1] = self->texcoords[2 * v + 1];
		}
		lrg_fx_faces_add (faces, c, 3, self->materials[t / 3], FALSE);
	}
	return faces;
}

/* float_point_hash / equal: distinct float corners for hulls */
static guint
float3_hash (gconstpointer key)
{
	const guint8 *b = key;
	guint32       h = 2166136261u;
	guint         i;

	for (i = 0; i < 3 * sizeof (gfloat); i++)
	{
		h ^= b[i];
		h *= 16777619u;
	}
	return h;
}

static gboolean
float3_equal (gconstpointer a,
              gconstpointer b)
{
	return memcmp (a, b, 3 * sizeof (gfloat)) == 0;
}

/* chunk_from_faces:
 * Triangulates a closed piece into a chunk: render corners (flat normals),
 * materials, the distinct corners (its hull points), mass properties,
 * bounds and convex parts for collision. */
static LrgFractureChunk *
chunk_from_faces (GArray       *faces,
                  const gfloat *seed)
{
	LrgFractureChunk     *c = chunk_new ();
	g_autoptr(GArray)     tris = lrg_fx_triangulate (faces);
	g_autoptr(GHashTable) seen = g_hash_table_new (float3_hash, float3_equal);
	g_autoptr(GPtrArray)  parts = NULL;
	GArray               *hull = g_array_new (FALSE, FALSE, sizeof (gfloat));
	gfloat                diag[3];
	guint                 f;
	guint                 i;
	guint                 k;

	memcpy (c->seed, seed, 3 * sizeof (gfloat));
	c->positions = g_new (gfloat, 9 * (gsize) MAX (tris->len, 1u));
	c->normals = g_new (gfloat, 9 * (gsize) MAX (tris->len, 1u));
	c->texcoords = g_new (gfloat, 6 * (gsize) MAX (tris->len, 1u));
	c->indices = g_new (guint32, 3 * (gsize) MAX (tris->len, 1u));
	c->materials = g_new (guint32, MAX (tris->len, 1u));
	for (f = 0; f < tris->len; f++)
	{
		const LrgFxFace *t = &g_array_index (tris, LrgFxFace, f);
		guint            tri = c->n_indices / 3;
		gfloat          *p = c->positions + 3 * c->n_vertices;

		for (i = 0; i < 3; i++)
			for (k = 0; k < 3; k++)
				p[3 * i + k] = (gfloat) g_array_index (t->corners, LrgFxCorner, i).p[k];
		/* corners distinct in doubles can round to one float: such a
		 * sliver is dropped (its two other edges cancel, so the surface
		 * stays closed once welded) */
		if (memcmp (p, p + 3, 3 * sizeof (gfloat)) == 0 || memcmp (p + 3, p + 6, 3 * sizeof (gfloat)) == 0 ||
		    memcmp (p, p + 6, 3 * sizeof (gfloat)) == 0)
			continue;
		c->materials[tri] = t->material;
		for (i = 0; i < 3; i++)
		{
			const LrgFxCorner *cr = &g_array_index (t->corners, LrgFxCorner, i);
			guint              v = c->n_vertices + i;

			for (k = 0; k < 3; k++)
				c->normals[3 * v + k] = (gfloat) t->normal[k];
			c->texcoords[2 * v] = (gfloat) cr->uv[0];
			c->texcoords[2 * v + 1] = (gfloat) cr->uv[1];
			c->indices[c->n_indices + i] = v;
			if (!g_hash_table_contains (seen, c->positions + 3 * v))
			{
				g_hash_table_add (seen, c->positions + 3 * v);
				g_array_append_vals (hull, c->positions + 3 * v, 3);
			}
		}
		c->n_vertices += 3;
		c->n_indices += 3;
	}
	c->n_hull = hull->len / 3;
	c->hull = (gfloat *) g_array_free (hull, FALSE);

	mesh_mass_properties (c->positions, c->indices, c->n_indices, &c->volume, c->com, c->inertia);
	memcpy (c->bmin, c->hull, 3 * sizeof (gfloat));
	memcpy (c->bmax, c->hull, 3 * sizeof (gfloat));
	for (i = 1; i < c->n_hull; i++)
		for (k = 0; k < 3; k++)
		{
			c->bmin[k] = MIN (c->bmin[k], c->hull[3 * i + k]);
			c->bmax[k] = MAX (c->bmax[k], c->hull[3 * i + k]);
		}

	/* collision: convex parts when the piece is concave beyond 2 % */
	v3_sub (c->bmax, c->bmin, diag);
	parts = lrg_fx_convex_parts (faces, 0.02 * (gdouble) v3_len (diag), 16);
	if (parts->len > 1)
	{
		guint total = 0;
		guint at = 0;

		for (i = 0; i < parts->len; i++)
			total += ((GArray *) g_ptr_array_index (parts, i))->len;
		c->n_parts = parts->len;
		c->part_sizes = g_new (guint, parts->len);
		c->parts = g_new (gfloat, MAX (total, 1u));
		for (i = 0; i < parts->len; i++)
		{
			GArray *pp = g_ptr_array_index (parts, i);

			c->part_sizes[i] = pp->len;
			for (k = 0; k < pp->len; k++)
				c->parts[at++] = (gfloat) g_array_index (pp, gdouble, k);
		}
	}
	return c;
}

/* bounds_touch:
 * Whether two chunks' boxes overlap within @eps. */
static gboolean
bounds_touch (const LrgFractureChunk *a,
              const LrgFractureChunk *b,
              gfloat                  eps)
{
	guint k;

	for (k = 0; k < 3; k++)
		if (a->bmax[k] + eps < b->bmin[k] || b->bmax[k] + eps < a->bmin[k])
			return FALSE;
	return TRUE;
}

/* sort_uints:
 * Insertion sort of a small guint32 array. */
static void
sort_uints (guint32 *v,
            guint    n)
{
	guint a;

	for (a = 1; a < n; a++)
	{
		guint32 key = v[a];
		guint   b = a;

		while (b > 0 && v[b - 1] > key)
		{
			v[b] = v[b - 1];
			b--;
		}
		v[b] = key;
	}
}

/* pair_offset:
 * A deterministic value in [-1, 1] for (a, b) at perturbation level
 * @level, the same for (a, b) and (b, a); (i, i) gives seed i's power
 * weight. */
static gdouble
pair_offset (guint a,
             guint b,
             guint level)
{
	guint64 h = ((guint64) MIN (a, b) << 32) ^ (guint64) MAX (a, b);

	h ^= (guint64) level * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15);
	h = (h ^ (h >> 30)) * G_GUINT64_CONSTANT (0xbf58476d1ce4e5b9);
	h = (h ^ (h >> 27)) * G_GUINT64_CONSTANT (0x94d049bb133111eb);
	h ^= h >> 31;
	return (gdouble) (h >> 11) / (gdouble) (G_GUINT64_CONSTANT (1) << 53) * 2.0 - 1.0;
}

/* build_attempt:
 * One build. At @level > 0 every seed gets a small power-diagram weight
 * w_i (pair_offset (i, i) x 12.5 eps x the bounds diagonal), which moves
 * the bisector of (i, j) by (w_i - w_j) / (2 |s_j - s_i|): a cut that
 * coincides with source faces is moved off them, and since the planes
 * are those of a power diagram the cells still tile the source exactly
 * (three moved planes still meet on one line). */
static gboolean
build_attempt (LrgFracture  *self,
               gint         *cancel,
               guint         level,
               GError      **error)
{
	g_autoptr(GPtrArray) pieces = NULL;
	g_autoptr(GArray)    piece_seed = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(GHashTable) cut_pairs = g_hash_table_new (g_int64_hash, g_int64_equal);
	g_autoptr(GArray)    pair_keys = g_array_new (FALSE, FALSE, sizeof (gint64));
	g_autoptr(GPtrArray) chunks = NULL;
	g_autoptr(GArray)    bonds = g_array_new (FALSE, FALSE, sizeof (Bond));
	g_autofree SeedDistance *order = NULL;
	g_autofree gdouble  *tseeds = NULL;
	g_autofree gdouble  *weight = NULL;
	g_autoptr(GArray)    live = g_array_new (FALSE, FALSE, sizeof (guint));
	gdouble              wmax;
	const gfloat        *seeds;
	gdouble              metric[9];
	gdouble              inverse[9];
	gboolean             stretched = FALSE;
	guint                n_seeds;
	gfloat               ext[3];
	gdouble              eps;
	guint                i;
	guint                j;
	guint                k;

	if (self->positions == NULL)
	{
		g_set_error_literal (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_NO_SOURCE,
		                     "The fracture has no source mesh");
		return FALSE;
	}
	if (self->seed_mode != LRG_FRACTURE_SEED_CUSTOM || self->seeds->len == 0)
	{
		if (self->seed_mode == LRG_FRACTURE_SEED_CUSTOM)
		{
			g_set_error_literal (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_INVALID,
			                     "Custom seed mode without seed points");
			return FALSE;
		}
		/* from level 4 on, a degenerate layout is replaced by another
		 * one derived from the seed */
		generate_seeds (self, level < 4 ? self->seed
		                                : self->seed ^ (guint) (level * 0x9e3779b9u));
	}

	v3_sub (self->bmax, self->bmin, ext);
	eps = 1.0e-5 * (gdouble) v3_len (ext);
	seeds = (const gfloat *) self->seeds->data;
	n_seeds = self->seeds->len / 3;
	order = g_new (SeedDistance, MAX (n_seeds, 1u));

	/* splinters: Voronoi under a metric that shortens the grain by the
	 * elongation (cells come out that many times longer along it) */
	if (self->pattern == LRG_FRACTURE_PATTERN_SPLINTER && self->elongation > 1.0f)
	{
		gdouble s = 1.0 / (gdouble) self->elongation;
		guint   r;

		for (r = 0; r < 3; r++)
			for (k = 0; k < 3; k++)
			{
				gdouble gg = (gdouble) self->grain[r] * (gdouble) self->grain[k];

				metric[3 * r + k] = (r == k ? 1.0 : 0.0) + (s - 1.0) * gg;
				inverse[3 * r + k] = (r == k ? 1.0 : 0.0) + (1.0 / s - 1.0) * gg;
			}
		stretched = TRUE;
	}
	tseeds = g_new (gdouble, 3 * (gsize) MAX (n_seeds, 1u));
	for (i = 0; i < n_seeds; i++)
	{
		const gfloat *p = seeds + 3 * i;

		for (k = 0; k < 3; k++)
			tseeds[3 * i + k] = stretched ? metric[3 * k] * p[0] + metric[3 * k + 1] * p[1] + metric[3 * k + 2] * p[2]
			                              : (gdouble) p[k];
	}

	/* the seeds that own cells: inside the source, not a duplicate of an
	 * earlier one. Only they cut: a seed outside a non-convex source
	 * would otherwise cut away a region no cell owns */
	for (i = 0; i < n_seeds; i++)
	{
		gboolean dup = FALSE;

		if (!inside_source (self, seeds + 3 * i))
			continue;
		for (j = 0; j < live->len && !dup; j++)
		{
			const gdouble *a = tseeds + 3 * g_array_index (live, guint, j);
			gdouble        d2 = 0.0;

			for (k = 0; k < 3; k++)
				d2 += (a[k] - tseeds[3 * i + k]) * (a[k] - tseeds[3 * i + k]);
			dup = d2 <= eps * eps;
		}
		if (!dup)
			g_array_append_val (live, i);
	}
	weight = g_new0 (gdouble, MAX (n_seeds, 1u));
	wmax = level > 0 ? 12.5 * eps * (gdouble) v3_len (ext) : 0.0;
	for (i = 0; level > 0 && i < n_seeds; i++)
		weight[i] = wmax * pair_offset (i, i, level);

	pieces = g_ptr_array_new_with_free_func ((GDestroyNotify) g_array_unref);
	for (k = 0; k < live->len; k++)
	{
		g_autoptr(GArray)    faces = NULL;
		g_autoptr(GPtrArray) comps = NULL;
		const gdouble       *si;
		guint                m;

		i = g_array_index (live, guint, k);
		si = tseeds + 3 * i;
		if (cancel != NULL && g_atomic_int_get (cancel))
		{
			g_set_error_literal (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_CANCELLED,
			                     "The fracture build was cancelled");
			return FALSE;
		}

		/* the other live seeds, nearest first (in the metric) */
		for (m = 0; m < live->len; m++)
		{
			guint   o = g_array_index (live, guint, m);
			gdouble d2 = 0.0;
			guint   c;

			for (c = 0; c < 3; c++)
				d2 += (tseeds[3 * o + c] - si[c]) * (tseeds[3 * o + c] - si[c]);
			order[m].dist2 = (gfloat) d2;
			order[m].index = o;
		}
		qsort (order, live->len, sizeof (SeedDistance), seed_distance_compare);

		faces = source_faces (self, stretched ? metric : NULL);
		for (j = 0; j < live->len && faces->len > 0; j++)
		{
			const gdouble *sj = tseeds + 3 * order[j].index;
			gdouble        n[3];
			gdouble        mid[3];
			gdouble        len;
			gdouble        radius2 = 0.0;
			gdouble        cap_area;
			gint           cut;
			gdouble        dist;
			guint          f;
			guint          c;

			if (order[j].index == i)
				continue;

			/* no bisector further than the cell's furthest corner can cut it */
			for (f = 0; f < faces->len; f++)
			{
				const LrgFxFace *face = &g_array_index (faces, LrgFxFace, f);

				for (c = 0; c < face->corners->len; c++)
				{
					const gdouble *p = g_array_index (face->corners, LrgFxCorner, c).p;
					gdouble dx = p[0] - si[0];
					gdouble dy = p[1] - si[1];
					gdouble dz = p[2] - si[2];

					radius2 = MAX (radius2, dx * dx + dy * dy + dz * dz);
				}
			}
			/* the plane lies at least len / 2 - wmax / len from the seed;
			 * that grows with len, so once it is beyond the cell's furthest
			 * corner no further seed can cut */
			dist = sqrt ((gdouble) order[j].dist2);
			if (dist > 0.0 && 0.5 * dist - wmax / dist > sqrt (radius2) + 2.0 * eps)
				break;

			for (c = 0; c < 3; c++)
			{
				n[c] = sj[c] - si[c];
				mid[c] = 0.5 * (sj[c] + si[c]);
			}
			len = sqrt (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
			for (c = 0; c < 3; c++)
				n[c] /= len;
			/* the power-diagram plane: the same plane from both seeds */
			cut = lrg_fx_clip (faces, n, n[0] * mid[0] + n[1] * mid[1] + n[2] * mid[2] +
			                   (weight[i] - weight[order[j].index]) / (2.0 * len),
			                   eps, self->interior_material, &cap_area);
			/* a pair whose bisector capped this cell may share a face */
			if (cut > 0 && cap_area > 0.0)
			{
				gint64 key = ((gint64) MIN (i, order[j].index) << 32) | (gint64) MAX (i, order[j].index);

				g_array_append_val (pair_keys, key);
			}
			if (cut < 0)
			{
				g_set_error (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_DEGENERATE,
				             "The cut between seeds %u and %u could not be closed (degenerate source?)",
				             i, order[j].index);
				return FALSE;
			}
		}
		if (faces->len < 4)
			continue;

		/* a cell of a non-convex source can be in several pieces */
		comps = lrg_fx_components (faces);
		for (j = 0; j < comps->len; j++)
		{
			GArray *piece = g_ptr_array_index (comps, j);

			if (stretched)
				lrg_fx_faces_transform (piece, inverse);
			if (lrg_fx_volume (piece) <= 1.0e-9 * (gdouble) self->source_volume)
				continue;
			g_ptr_array_add (pieces, g_array_ref (piece));
			g_array_append_val (piece_seed, i);
		}
	}

	if (pieces->len == 0)
	{
		g_set_error_literal (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_INVALID,
		                     "No seed point lies inside the source mesh");
		return FALSE;
	}

	/* chunks, in seed order */
	chunks = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_fracture_chunk_unref);
	for (i = 0; i < pieces->len; i++)
	{
		LrgFractureChunk *c = chunk_from_faces (g_ptr_array_index (pieces, i),
		                                        seeds + 3 * g_array_index (piece_seed, guint, i));

		c->index = i;
		g_ptr_array_add (chunks, c);
	}

	/* bonds: interior faces two chunks share. Only pieces of two cells
	 * whose bisector capped a cell can touch (pieces of one cell never do) */
	for (i = 0; i < pair_keys->len; i++)
		g_hash_table_add (cut_pairs, &g_array_index (pair_keys, gint64, i));
	for (i = 0; i < chunks->len; i++)
	{
		for (j = i + 1; j < chunks->len; j++)
		{
			guint   si = g_array_index (piece_seed, guint, i);
			guint   sj = g_array_index (piece_seed, guint, j);
			gint64  key = ((gint64) MIN (si, sj) << 32) | (gint64) MAX (si, sj);
			gdouble centroid[3];
			gdouble normal[3];
			gdouble area;
			Bond    bond;

			if (si == sj || !g_hash_table_contains (cut_pairs, &key))
				continue;
			if (!bounds_touch (g_ptr_array_index (chunks, i), g_ptr_array_index (chunks, j), (gfloat) (64.0 * eps)))
				continue;
			area = lrg_fx_shared_area (g_ptr_array_index (pieces, i), g_ptr_array_index (pieces, j),
			                           64.0 * eps, centroid, normal);
			if (area <= 100.0 * eps * eps)
				continue;
			bond.a = i;
			bond.b = j;
			bond.area = (gfloat) area;
			for (k = 0; k < 3; k++)
			{
				bond.centroid[k] = (gfloat) centroid[k];
				bond.normal[k] = (gfloat) normal[k];
			}
			g_array_append_val (bonds, bond);
		}
	}

	/* neighbour lists from the bonds, ascending */
	for (i = 0; i < chunks->len; i++)
	{
		LrgFractureChunk *c = g_ptr_array_index (chunks, i);
		GArray           *nb = g_array_new (FALSE, FALSE, sizeof (guint32));

		for (j = 0; j < bonds->len; j++)
		{
			const Bond *bd = &g_array_index (bonds, Bond, j);

			if (bd->a == i)
				g_array_append_val (nb, bd->b);
			else if (bd->b == i)
				g_array_append_val (nb, bd->a);
		}
		sort_uints ((guint32 *) nb->data, nb->len);
		c->n_neighbors = nb->len;
		c->neighbors = (guint32 *) g_array_free (nb, FALSE);
	}

	g_ptr_array_unref (self->chunks);
	self->chunks = g_steal_pointer (&chunks);
	g_array_set_size (self->bonds, 0);
	g_array_append_vals (self->bonds, bonds->data, bonds->len);
	g_ptr_array_set_size (self->children, 0);
	g_ptr_array_set_size (self->children, self->chunks->len);
	return TRUE;
}

/* build_internal:
 * lrg_fracture_build (), stopping with LRG_FRACTURE_ERROR_CANCELLED when
 * *@cancel becomes non-zero. A cut that cannot be closed restarts the
 * build with all bisectors moved a little (up to three times). */
static gboolean
build_internal (LrgFracture  *self,
                gint         *cancel,
                GError      **error)
{
	/* levels 0 .. 3 move the cuts; 4 .. 7 (generated seeds only) also
	 * try other seed layouts */
	guint last = self->seed_mode == LRG_FRACTURE_SEED_CUSTOM ? 3 : 7;
	guint level;

	for (level = 0; level <= last; level++)
	{
		g_autoptr(GError) local = NULL;

		if (build_attempt (self, cancel, level, &local))
			return TRUE;
		if (!g_error_matches (local, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_DEGENERATE) || level == last)
		{
			g_propagate_error (error, g_steal_pointer (&local));
			return FALSE;
		}
	}
	return FALSE;
}

gboolean
lrg_fracture_build (LrgFracture  *self,
                    GError      **error)
{
	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	return build_internal (self, NULL, error);
}

gboolean
lrg_fracture_is_built (LrgFracture *self)
{
	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	return self->chunks->len > 0;
}

guint
lrg_fracture_get_chunk_count (LrgFracture *self)
{
	g_return_val_if_fail (LRG_IS_FRACTURE (self), 0);
	return self->chunks->len;
}

LrgFractureChunk *
lrg_fracture_get_chunk (LrgFracture *self,
                        guint        index)
{
	g_return_val_if_fail (LRG_IS_FRACTURE (self), NULL);
	if (index >= self->chunks->len)
		return NULL;
	return g_ptr_array_index (self->chunks, index);
}

gfloat
lrg_fracture_get_total_volume (LrgFracture *self)
{
	gdouble v = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), 0.0f);
	for (i = 0; i < self->chunks->len; i++)
		v += ((LrgFractureChunk *) g_ptr_array_index (self->chunks, i))->volume;
	return (gfloat) v;
}

/* ==========================================================================
 * Copies, grain, bonds and hierarchy (0.16)
 * ========================================================================== */

LrgFracture *
lrg_fracture_copy (LrgFracture *self)
{
	LrgFracture *copy;
	guint        i;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), NULL);

	copy = lrg_fracture_new ();
	if (self->positions != NULL)
	{
		copy->n_vertices = self->n_vertices;
		copy->n_indices = self->n_indices;
		copy->positions = g_memdup2 (self->positions, 3 * sizeof (gfloat) * self->n_vertices);
		copy->texcoords = g_memdup2 (self->texcoords, 2 * sizeof (gfloat) * self->n_vertices);
		copy->indices = g_memdup2 (self->indices, sizeof (guint32) * self->n_indices);
		copy->materials = g_memdup2 (self->materials, sizeof (guint32) * (self->n_indices / 3));
		copy->source_volume = self->source_volume;
		memcpy (copy->bmin, self->bmin, sizeof (copy->bmin));
		memcpy (copy->bmax, self->bmax, sizeof (copy->bmax));
	}
	copy->chunk_count = self->chunk_count;
	copy->seed = self->seed;
	copy->seed_mode = self->seed_mode;
	copy->interior_material = self->interior_material;
	copy->impact_radius = self->impact_radius;
	copy->grid_jitter = self->grid_jitter;
	copy->impulse_threshold = self->impulse_threshold;
	copy->density = self->density;
	copy->has_impact = self->has_impact;
	memcpy (copy->impact, self->impact, sizeof (copy->impact));
	copy->pattern = self->pattern;
	memcpy (copy->grain, self->grain, sizeof (copy->grain));
	copy->elongation = self->elongation;
	copy->child_count = self->child_count;
	g_array_append_vals (copy->seeds, self->seeds->data, self->seeds->len);
	for (i = 0; i < self->chunks->len; i++)
		g_ptr_array_add (copy->chunks, lrg_fracture_chunk_ref (g_ptr_array_index (self->chunks, i)));
	g_array_append_vals (copy->bonds, self->bonds->data, self->bonds->len);
	for (i = 0; i < self->children->len; i++)
	{
		LrgFracture *child = g_ptr_array_index (self->children, i);

		g_ptr_array_add (copy->children, child != NULL ? g_object_ref (child) : NULL);
	}
	return copy;
}

void
lrg_fracture_set_grain_axis (LrgFracture  *self,
                             const gfloat *axis)
{
	gfloat len;

	g_return_if_fail (LRG_IS_FRACTURE (self));
	g_return_if_fail (axis != NULL);

	if (!isfinite (axis[0]) || !isfinite (axis[1]) || !isfinite (axis[2]))
		return;
	len = v3_len (axis);
	if (!(len > 1.0e-12f))
		return;
	/* an axis that is already unit length (a loaded one) is kept bit for
	 * bit: normalising again can change the last bit, and with it the
	 * source hash */
	if (fabsf (len - 1.0f) < 1.0e-6f)
		len = 1.0f;
	self->grain[0] = axis[0] / len;
	self->grain[1] = axis[1] / len;
	self->grain[2] = axis[2] / len;
}

void
lrg_fracture_get_grain_axis (LrgFracture *self,
                             gfloat      *out)
{
	g_return_if_fail (LRG_IS_FRACTURE (self));
	g_return_if_fail (out != NULL);
	memcpy (out, self->grain, sizeof (self->grain));
}

guint
lrg_fracture_get_bond_count (LrgFracture *self)
{
	g_return_val_if_fail (LRG_IS_FRACTURE (self), 0);
	return self->bonds->len;
}

gboolean
lrg_fracture_get_bond (LrgFracture *self,
                       guint        index,
                       guint       *chunk_a,
                       guint       *chunk_b,
                       gfloat      *area,
                       gfloat      *centroid,
                       gfloat      *normal)
{
	const Bond *b;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	if (index >= self->bonds->len)
		return FALSE;
	b = &g_array_index (self->bonds, Bond, index);
	if (chunk_a != NULL)
		*chunk_a = b->a;
	if (chunk_b != NULL)
		*chunk_b = b->b;
	if (area != NULL)
		*area = b->area;
	if (centroid != NULL)
		memcpy (centroid, b->centroid, sizeof (b->centroid));
	if (normal != NULL)
		memcpy (normal, b->normal, sizeof (b->normal));
	return TRUE;
}

LrgFracture *
lrg_fracture_get_child (LrgFracture *self,
                        guint        index)
{
	g_return_val_if_fail (LRG_IS_FRACTURE (self), NULL);
	if (index >= self->children->len)
		return NULL;
	return g_ptr_array_index (self->children, index);
}

/* child_source:
 * Gives @child the chunk's surface as its source (corners kept split so
 * texture seams and materials survive). */
static gboolean
child_source (LrgFracture             *child,
              const LrgFractureChunk  *c,
              GError                 **error)
{
	return lrg_fracture_set_mesh (child, c->n_vertices, c->positions, c->texcoords,
	                              c->n_indices, c->indices, c->materials, error);
}

gboolean
lrg_fracture_build_child (LrgFracture  *self,
                          guint         index,
                          GError      **error)
{
	g_autoptr(LrgFracture) child = NULL;
	const LrgFractureChunk *c;
	guint64                 mixed;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	if (index >= self->chunks->len)
	{
		g_set_error (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_INVALID,
		             "No chunk %u (the fracture has %u)", index, self->chunks->len);
		return FALSE;
	}
	c = g_ptr_array_index (self->chunks, index);

	child = lrg_fracture_new ();
	if (!child_source (child, c, error))
		return FALSE;
	/* the parent's parameters, a seed of its own */
	mixed = ((guint64) self->seed << 32) ^ ((guint64) index * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15));
	mixed ^= mixed >> 29;
	child->seed = (guint) (mixed ^ (mixed >> 32));
	child->chunk_count = self->child_count;
	child->child_count = self->child_count;
	child->seed_mode = self->has_impact ? LRG_FRACTURE_SEED_IMPACT : LRG_FRACTURE_SEED_RANDOM;
	child->interior_material = self->interior_material;
	child->impact_radius = self->impact_radius;
	child->grid_jitter = self->grid_jitter;
	child->impulse_threshold = self->impulse_threshold;
	child->density = self->density;
	child->pattern = self->pattern;
	memcpy (child->grain, self->grain, sizeof (child->grain));
	child->elongation = self->elongation;
	child->has_impact = self->has_impact;
	memcpy (child->impact, self->impact, sizeof (child->impact));
	if (!lrg_fracture_build (child, error))
		return FALSE;
	if (self->children->len < self->chunks->len)
		g_ptr_array_set_size (self->children, self->chunks->len);
	child_free (self->children->pdata[index]);
	self->children->pdata[index] = g_steal_pointer (&child);
	return TRUE;
}

gboolean
lrg_fracture_build_hierarchy (LrgFracture  *self,
                              guint         depth,
                              GError      **error)
{
	guint i;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	if (depth == 0)
		return TRUE;
	if (depth > 4)
	{
		g_set_error_literal (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_INVALID,
		                     "A fracture hierarchy is at most 4 levels deep");
		return FALSE;
	}
	for (i = 0; i < self->chunks->len; i++)
	{
		if (!lrg_fracture_build_child (self, i, error))
			return FALSE;
		if (!lrg_fracture_build_hierarchy (g_ptr_array_index (self->children, i), depth - 1, error))
			return FALSE;
	}
	return TRUE;
}

/* ==========================================================================
 * LrgFractureJob
 * ========================================================================== */

struct _LrgFractureJob
{
	gint         ref_count;
	GMutex       lock;
	GCond        cond;
	gboolean     done;
	gint         cancel;        /* atomic */
	LrgFracture *fracture;      /* the copy being built; owned */
	GError      *error;
};

G_DEFINE_BOXED_TYPE (LrgFractureJob, lrg_fracture_job, lrg_fracture_job_ref, lrg_fracture_job_unref)

LrgFractureJob *
lrg_fracture_job_ref (LrgFractureJob *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	g_mutex_lock (&self->lock);
	self->ref_count++;
	g_mutex_unlock (&self->lock);
	return self;
}

void
lrg_fracture_job_unref (LrgFractureJob *self)
{
	gboolean last;

	g_return_if_fail (self != NULL);

	/* under the lock, so the worker's own unref cannot free the job
	 * between the decrement and the cancel below */
	g_mutex_lock (&self->lock);
	self->ref_count--;
	last = self->ref_count == 0;
	/* only the running worker's reference left: nobody wants the result */
	if (self->ref_count == 1 && !self->done)
		g_atomic_int_set (&self->cancel, 1);
	g_mutex_unlock (&self->lock);
	if (!last)
		return;
	g_clear_object (&self->fracture);
	g_clear_error (&self->error);
	g_cond_clear (&self->cond);
	g_mutex_clear (&self->lock);
	g_free (self);
}

/* job_worker:
 * Builds the job's copy on a pool thread, then wakes the waiters. The
 * pool holds its own job reference for the duration. */
static void
job_worker (gpointer data,
            gpointer user_data)
{
	LrgFractureJob *job = data;
	GError         *error = NULL;

	/* a job dropped by everyone else is cancelled: do not build it */
	if (!g_atomic_int_get (&job->cancel))
		build_internal (job->fracture, &job->cancel, &error);
	else
		g_set_error_literal (&error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_CANCELLED,
		                     "The fracture build was cancelled");
	g_mutex_lock (&job->lock);
	job->error = error;
	job->done = TRUE;
	g_cond_broadcast (&job->cond);
	g_mutex_unlock (&job->lock);
	lrg_fracture_job_unref (job);
}

/* job_pool:
 * The shared worker pool (one thread less than the machine has, at
 * least one). */
static GThreadPool *
job_pool (void)
{
	static gsize pool = 0;

	if (g_once_init_enter (&pool))
	{
		gint         threads = MAX ((gint) g_get_num_processors () - 1, 1);
		GThreadPool *p = g_thread_pool_new (job_worker, NULL, threads, FALSE, NULL);

		g_once_init_leave (&pool, (gsize) p);
	}
	return (GThreadPool *) pool;
}

LrgFractureJob *
lrg_fracture_build_start (LrgFracture *self)
{
	LrgFractureJob *job;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), NULL);

	job = g_new0 (LrgFractureJob, 1);
	job->ref_count = 1;
	g_mutex_init (&job->lock);
	g_cond_init (&job->cond);
	/* only the copy crosses to the worker: @self stays the caller's */
	job->fracture = lrg_fracture_copy (self);
	g_thread_pool_push (job_pool (), lrg_fracture_job_ref (job), NULL);
	return job;
}

gboolean
lrg_fracture_job_is_done (LrgFractureJob *self)
{
	gboolean done;

	g_return_val_if_fail (self != NULL, FALSE);
	g_mutex_lock (&self->lock);
	done = self->done;
	g_mutex_unlock (&self->lock);
	return done;
}

void
lrg_fracture_job_cancel (LrgFractureJob *self)
{
	g_return_if_fail (self != NULL);
	g_atomic_int_set (&self->cancel, 1);
}

LrgFracture *
lrg_fracture_job_wait (LrgFractureJob  *self,
                       GError         **error)
{
	g_return_val_if_fail (self != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	g_mutex_lock (&self->lock);
	while (!self->done)
		g_cond_wait (&self->cond, &self->lock);
	g_mutex_unlock (&self->lock);
	if (self->error != NULL)
	{
		if (error != NULL)
			*error = g_error_copy (self->error);
		return NULL;
	}
	return g_object_ref (self->fracture);
}

/* ==========================================================================
 * Cache file
 * ========================================================================== */

gchar *
lrg_fracture_get_source_hash (LrgFracture *self)
{
	g_autoptr(GChecksum) sum = NULL;
	guint32              params[5];
	gfloat               fparams[5];

	g_return_val_if_fail (LRG_IS_FRACTURE (self), NULL);
	if (self->positions == NULL)
		return NULL;

	sum = g_checksum_new (G_CHECKSUM_SHA256);
	g_checksum_update (sum, (const guchar *) "rfracture-1", -1);
	g_checksum_update (sum, (const guchar *) self->positions, 3 * sizeof (gfloat) * self->n_vertices);
	g_checksum_update (sum, (const guchar *) self->texcoords, 2 * sizeof (gfloat) * self->n_vertices);
	g_checksum_update (sum, (const guchar *) self->indices, sizeof (guint32) * self->n_indices);
	g_checksum_update (sum, (const guchar *) self->materials, sizeof (guint32) * (self->n_indices / 3));
	params[0] = self->chunk_count;
	params[1] = self->seed;
	params[2] = (guint32) self->seed_mode;
	params[3] = self->interior_material;
	params[4] = self->has_impact ? 1u : 0u;
	fparams[0] = self->impact_radius;
	fparams[1] = self->grid_jitter;
	fparams[2] = self->has_impact ? self->impact[0] : 0.0f;
	fparams[3] = self->has_impact ? self->impact[1] : 0.0f;
	fparams[4] = self->has_impact ? self->impact[2] : 0.0f;
	g_checksum_update (sum, (const guchar *) params, sizeof (params));
	g_checksum_update (sum, (const guchar *) fparams, sizeof (fparams));
	if (self->seed_mode == LRG_FRACTURE_SEED_CUSTOM && self->seeds->len > 0)
		g_checksum_update (sum, (const guchar *) self->seeds->data, sizeof (gfloat) * self->seeds->len);
	/* 0.16: the pattern and its parameters shape the chunks too */
	{
		guint32 pattern = (guint32) self->pattern;
		gfloat  extra[4] = { self->grain[0], self->grain[1], self->grain[2], self->elongation };

		g_checksum_update (sum, (const guchar *) "rfracture-2", -1);
		g_checksum_update (sum, (const guchar *) &pattern, sizeof (pattern));
		g_checksum_update (sum, (const guchar *) extra, sizeof (extra));
	}
	return g_strdup (g_checksum_get_string (sum));
}

/* Appends "[a, b, c]" with nine significant digits (exact float round trip). */
static void
append_floats (GString      *s,
               const gfloat *v,
               guint         n)
{
	gchar buf[G_ASCII_DTOSTR_BUF_SIZE];
	guint i;

	g_string_append_c (s, '[');
	for (i = 0; i < n; i++)
	{
		if (i > 0)
			g_string_append (s, ", ");
		g_string_append (s, g_ascii_formatd (buf, sizeof (buf), "%.9g", (gdouble) v[i]));
	}
	g_string_append_c (s, ']');
}

static void
append_uints (GString       *s,
              const guint32 *v,
              guint          n)
{
	guint i;

	g_string_append_c (s, '[');
	for (i = 0; i < n; i++)
		g_string_append_printf (s, i > 0 ? ", %u" : "%u", v[i]);
	g_string_append_c (s, ']');
}

static const gchar *
seed_mode_nick (LrgFractureSeedMode mode)
{
	GEnumClass *klass = g_type_class_ref (LRG_TYPE_FRACTURE_SEED_MODE);
	GEnumValue *value = g_enum_get_value (klass, (gint) mode);
	const gchar *nick = value != NULL ? value->value_nick : "random";

	g_type_class_unref (klass);
	return nick;
}

static const gchar *
pattern_nick (LrgFracturePattern pattern)
{
	GEnumClass  *klass = g_type_class_ref (LRG_TYPE_FRACTURE_PATTERN);
	GEnumValue  *value = g_enum_get_value (klass, (gint) pattern);
	const gchar *nick = value != NULL ? value->value_nick : "voronoi";

	g_type_class_unref (klass);
	return nick;
}

/* append_scalar_f:
 * "<ind><key>: <float>\n" with nine significant digits. */
static void
append_scalar_f (GString     *s,
                 const gchar *ind,
                 const gchar *key,
                 gfloat       v)
{
	gchar buf[G_ASCII_DTOSTR_BUF_SIZE];

	g_string_append_printf (s, "%s%s: %s\n", ind, key, g_ascii_formatd (buf, sizeof (buf), "%.9g", (gdouble) v));
}

/* append_fracture:
 * Every key of one fracture, each line prefixed with @ind; children nest
 * the same keys deeper. */
static void
append_fracture (GString     *s,
                 LrgFracture *self,
                 const gchar *ind)
{
	g_autofree gchar *hash = lrg_fracture_get_source_hash (self);
	guint             i;
	guint             j;

	if (hash != NULL)
		g_string_append_printf (s, "%ssource_hash: \"%s\"\n", ind, hash);
	g_string_append_printf (s, "%sseed_mode: %s\n", ind, seed_mode_nick (self->seed_mode));
	g_string_append_printf (s, "%spattern: %s\n", ind, pattern_nick (self->pattern));
	g_string_append_printf (s, "%schunk_count: %u\n", ind, self->chunk_count);
	g_string_append_printf (s, "%schild_chunk_count: %u\n", ind, self->child_count);
	g_string_append_printf (s, "%sseed: %u\n", ind, self->seed);
	g_string_append_printf (s, "%sinterior_material: %u\n", ind, self->interior_material);
	append_scalar_f (s, ind, "impact_radius", self->impact_radius);
	append_scalar_f (s, ind, "grid_jitter", self->grid_jitter);
	append_scalar_f (s, ind, "impulse_threshold", self->impulse_threshold);
	append_scalar_f (s, ind, "density", self->density);
	append_scalar_f (s, ind, "elongation", self->elongation);
	g_string_append_printf (s, "%sgrain_axis: ", ind);
	append_floats (s, self->grain, 3);
	g_string_append_c (s, '\n');
	if (self->has_impact)
	{
		g_string_append_printf (s, "%simpact_point: ", ind);
		append_floats (s, self->impact, 3);
		g_string_append_c (s, '\n');
	}
	if (self->positions != NULL)
	{
		gfloat b[6] = { self->bmin[0], self->bmin[1], self->bmin[2],
		                self->bmax[0], self->bmax[1], self->bmax[2] };

		append_scalar_f (s, ind, "source_volume", self->source_volume);
		g_string_append_printf (s, "%ssource_bounds: ", ind);
		append_floats (s, b, 6);
		g_string_append_c (s, '\n');
	}
	g_string_append_printf (s, "%sseeds: ", ind);
	append_floats (s, (const gfloat *) self->seeds->data, self->seeds->len);
	g_string_append_printf (s, "\n%schunks:\n", ind);
	for (i = 0; i < self->chunks->len; i++)
	{
		const LrgFractureChunk *c = g_ptr_array_index (self->chunks, i);
		gfloat                  b[6] = { c->bmin[0], c->bmin[1], c->bmin[2], c->bmax[0], c->bmax[1], c->bmax[2] };
		gchar                   buf[G_ASCII_DTOSTR_BUF_SIZE];

		g_string_append_printf (s, "%s  - seed: ", ind);
		append_floats (s, c->seed, 3);
		g_string_append_printf (s, "\n%s    volume: %s\n%s    center_of_mass: ", ind,
		                        g_ascii_formatd (buf, sizeof (buf), "%.9g", (gdouble) c->volume), ind);
		append_floats (s, c->com, 3);
		g_string_append_printf (s, "\n%s    inertia: ", ind);
		append_floats (s, c->inertia, 9);
		g_string_append_printf (s, "\n%s    bounds: ", ind);
		append_floats (s, b, 6);
		g_string_append_printf (s, "\n%s    neighbors: ", ind);
		append_uints (s, c->neighbors, c->n_neighbors);
		g_string_append_printf (s, "\n%s    positions: ", ind);
		append_floats (s, c->positions, 3 * c->n_vertices);
		g_string_append_printf (s, "\n%s    normals: ", ind);
		append_floats (s, c->normals, 3 * c->n_vertices);
		g_string_append_printf (s, "\n%s    texcoords: ", ind);
		append_floats (s, c->texcoords, 2 * c->n_vertices);
		g_string_append_printf (s, "\n%s    indices: ", ind);
		append_uints (s, c->indices, c->n_indices);
		g_string_append_printf (s, "\n%s    materials: ", ind);
		append_uints (s, c->materials, c->n_indices / 3);
		g_string_append_printf (s, "\n%s    hull: ", ind);
		append_floats (s, c->hull, 3 * c->n_hull);
		if (c->n_parts > 1)
		{
			guint at = 0;

			g_string_append_printf (s, "\n%s    parts: [", ind);
			for (j = 0; j < c->n_parts; j++)
			{
				if (j > 0)
					g_string_append (s, ", ");
				append_floats (s, c->parts + at, c->part_sizes[j]);
				at += c->part_sizes[j];
			}
			g_string_append_c (s, ']');
		}
		g_string_append_c (s, '\n');
	}
	g_string_append_printf (s, "%sbonds:%s\n", ind, self->bonds->len == 0 ? " []" : "");
	for (i = 0; i < self->bonds->len; i++)
	{
		const Bond *bd = &g_array_index (self->bonds, Bond, i);
		gfloat      v[7] = { bd->area, bd->centroid[0], bd->centroid[1], bd->centroid[2],
		                     bd->normal[0], bd->normal[1], bd->normal[2] };

		g_string_append_printf (s, "%s  - { chunks: [%u, %u], area_centroid_normal: ", ind, bd->a, bd->b);
		append_floats (s, v, 7);
		g_string_append (s, " }\n");
	}
	for (i = 0, j = 0; i < self->children->len; i++)
		j += g_ptr_array_index (self->children, i) != NULL ? 1 : 0;
	if (j > 0)
	{
		g_autofree gchar *deeper = g_strconcat (ind, "      ", NULL);

		g_string_append_printf (s, "%schildren:\n", ind);
		for (i = 0; i < self->children->len; i++)
		{
			LrgFracture *child = g_ptr_array_index (self->children, i);

			if (child == NULL)
				continue;
			g_string_append_printf (s, "%s  - chunk: %u\n%s    fracture:\n", ind, i, ind);
			append_fracture (s, child, deeper);
		}
	}
}

gchar *
lrg_fracture_save_to_data (LrgFracture *self,
                           gsize       *length)
{
	GString *s;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), NULL);

	s = g_string_new ("# libregnum pre-fractured mesh (Voronoi chunks)\n");
	g_string_append (s, "format: rfracture\n");
	g_string_append_printf (s, "version: %d\n", LRG_FRACTURE_FORMAT_VERSION);
	append_fracture (s, self, "");
	if (length != NULL)
		*length = s->len;
	return g_string_free (s, FALSE);
}

gboolean
lrg_fracture_save_to_file (LrgFracture  *self,
                           const gchar  *path,
                           GError      **error)
{
	g_autofree gchar *data = NULL;
	gsize             len = 0;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	data = lrg_fracture_save_to_data (self, &len);
	return g_file_set_contents (path, data, (gssize) len, error);
}

/* --- parsing ------------------------------------------------------------- */

static gboolean
parse_fail (GError     **error,
            const gchar *what)
{
	g_set_error (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_PARSE, "Malformed .rfracture: %s", what);
	return FALSE;
}

static const gchar *
scalar_of (YamlMapping *map,
           const gchar *key)
{
	YamlNode *n = yaml_mapping_get_member (map, key);

	if (n == NULL || yaml_node_get_node_type (n) != YAML_NODE_SCALAR)
		return NULL;
	return yaml_node_get_scalar (n);
}

static gboolean
read_float (YamlMapping *map,
            const gchar *key,
            gfloat      *out)
{
	const gchar *s = scalar_of (map, key);
	gchar       *end = NULL;
	gdouble      d;

	if (s == NULL)
		return FALSE;
	d = g_ascii_strtod (s, &end);
	if (end == s || *end != '\0' || !isfinite (d))
		return FALSE;
	*out = (gfloat) d;
	return TRUE;
}

static gboolean
read_uint (YamlMapping *map,
           const gchar *key,
           guint       *out)
{
	const gchar *s = scalar_of (map, key);
	guint64      v;

	if (s == NULL || !g_ascii_string_to_unsigned (s, 10, 0, G_MAXUINT32, &v, NULL))
		return FALSE;
	*out = (guint) v;
	return TRUE;
}

/* Reads a flat float sequence; a missing key yields an empty array when @optional. */
static gfloat *
read_float_seq (YamlMapping *map,
                const gchar *key,
                guint       *n_out,
                gboolean     optional,
                gboolean    *ok)
{
	YamlNode     *node = yaml_mapping_get_member (map, key);
	YamlSequence *seq;
	gfloat       *v;
	guint         n;
	guint         i;

	*n_out = 0;
	if (node == NULL)
	{
		*ok = optional;
		return NULL;
	}
	if (yaml_node_get_node_type (node) != YAML_NODE_SEQUENCE)
	{
		*ok = FALSE;
		return NULL;
	}
	seq = yaml_node_get_sequence (node);
	n = yaml_sequence_get_length (seq);
	v = g_new (gfloat, MAX (n, 1u));
	for (i = 0; i < n; i++)
	{
		YamlNode    *e = yaml_sequence_get_element (seq, i);
		const gchar *s;
		gchar       *end = NULL;
		gdouble      d;

		if (e == NULL || yaml_node_get_node_type (e) != YAML_NODE_SCALAR)
		{
			g_free (v);
			*ok = FALSE;
			return NULL;
		}
		s = yaml_node_get_scalar (e);
		d = g_ascii_strtod (s, &end);
		if (end == s || *end != '\0' || !isfinite (d))
		{
			g_free (v);
			*ok = FALSE;
			return NULL;
		}
		v[i] = (gfloat) d;
	}
	*n_out = n;
	*ok = TRUE;
	return v;
}

static guint32 *
read_uint_seq (YamlMapping *map,
               const gchar *key,
               guint       *n_out,
               gboolean    *ok)
{
	YamlNode     *node = yaml_mapping_get_member (map, key);
	YamlSequence *seq;
	guint32      *v;
	guint         n;
	guint         i;

	*n_out = 0;
	*ok = FALSE;
	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_SEQUENCE)
		return NULL;
	seq = yaml_node_get_sequence (node);
	n = yaml_sequence_get_length (seq);
	v = g_new (guint32, MAX (n, 1u));
	for (i = 0; i < n; i++)
	{
		YamlNode *e = yaml_sequence_get_element (seq, i);
		guint64   x;

		if (e == NULL || yaml_node_get_node_type (e) != YAML_NODE_SCALAR
		    || !g_ascii_string_to_unsigned (yaml_node_get_scalar (e), 10, 0, G_MAXUINT32, &x, NULL))
		{
			g_free (v);
			return NULL;
		}
		v[i] = (guint32) x;
	}
	*n_out = n;
	*ok = TRUE;
	return v;
}

static gboolean
read_fixed (YamlMapping *map,
            const gchar *key,
            gfloat      *out,
            guint        n)
{
	gboolean          ok;
	guint             got;
	g_autofree gfloat *v = read_float_seq (map, key, &got, FALSE, &ok);

	if (!ok || got != n)
		return FALSE;
	memcpy (out, v, n * sizeof (gfloat));
	return TRUE;
}

static LrgFractureChunk *
parse_chunk (YamlNode *node,
             guint     index,
             guint     n_chunks)
{
	g_autoptr(LrgFractureChunk) c = chunk_new ();
	YamlMapping *map;
	gboolean     ok;
	guint        n;
	guint        n2;
	guint        i;
	gfloat       b[6];

	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
		return NULL;
	map = yaml_node_get_mapping (node);
	c->index = index;
	if (!read_fixed (map, "seed", c->seed, 3) || !read_float (map, "volume", &c->volume)
	    || !read_fixed (map, "center_of_mass", c->com, 3) || !read_fixed (map, "inertia", c->inertia, 9)
	    || !read_fixed (map, "bounds", b, 6))
		return NULL;
	memcpy (c->bmin, b, 3 * sizeof (gfloat));
	memcpy (c->bmax, b + 3, 3 * sizeof (gfloat));

	c->positions = read_float_seq (map, "positions", &n, FALSE, &ok);
	if (!ok || n == 0 || n % 3 != 0)
		return NULL;
	c->n_vertices = n / 3;
	c->normals = read_float_seq (map, "normals", &n2, FALSE, &ok);
	if (!ok || n2 != n)
		return NULL;
	c->texcoords = read_float_seq (map, "texcoords", &n2, FALSE, &ok);
	if (!ok || n2 != 2 * c->n_vertices)
		return NULL;
	c->indices = read_uint_seq (map, "indices", &c->n_indices, &ok);
	if (!ok || c->n_indices == 0 || c->n_indices % 3 != 0)
		return NULL;
	for (i = 0; i < c->n_indices; i++)
		if (c->indices[i] >= c->n_vertices)
			return NULL;
	c->materials = read_uint_seq (map, "materials", &n2, &ok);
	if (!ok || n2 != c->n_indices / 3)
		return NULL;
	c->neighbors = read_uint_seq (map, "neighbors", &c->n_neighbors, &ok);
	if (!ok)
		return NULL;
	for (i = 0; i < c->n_neighbors; i++)
		if (c->neighbors[i] >= n_chunks)
			return NULL;
	c->hull = read_float_seq (map, "hull", &n2, FALSE, &ok);
	if (!ok || n2 == 0 || n2 % 3 != 0)
		return NULL;
	c->n_hull = n2 / 3;

	/* 0.16: convex parts of a concave chunk (a list of point lists) */
	if (yaml_mapping_has_member (map, "parts"))
	{
		YamlNode     *pn = yaml_mapping_get_member (map, "parts");
		YamlSequence *ps;
		GArray       *all;
		guint         p;

		if (pn == NULL || yaml_node_get_node_type (pn) != YAML_NODE_SEQUENCE)
			return NULL;
		ps = yaml_node_get_sequence (pn);
		if (yaml_sequence_get_length (ps) < 2 || yaml_sequence_get_length (ps) > 64)
			return NULL;
		c->n_parts = yaml_sequence_get_length (ps);
		c->part_sizes = g_new (guint, c->n_parts);
		all = g_array_new (FALSE, FALSE, sizeof (gfloat));
		for (p = 0; p < c->n_parts; p++)
		{
			g_autoptr(YamlMapping) wrap = yaml_mapping_new ();
			g_autofree gfloat     *v = NULL;
			guint                  got = 0;

			/* reuse the flat float reader through a one-key mapping */
			yaml_mapping_set_member (wrap, "p", yaml_sequence_get_element (ps, p));
			v = read_float_seq (wrap, "p", &got, FALSE, &ok);
			if (!ok || got < 12 || got % 3 != 0)
			{
				g_array_unref (all);
				return NULL;
			}
			c->part_sizes[p] = got;
			g_array_append_vals (all, v, got);
		}
		c->parts = (gfloat *) g_array_free (all, FALSE);
	}
	return g_steal_pointer (&c);
}

/* chunk_faces:
 * A chunk's triangles as faces, cut faces (the interior material) marked
 * interior: the input lrg_fx_shared_area() needs. */
static GArray *
chunk_faces (const LrgFractureChunk *c,
             guint                   interior)
{
	GArray *faces = lrg_fx_faces_new ();
	guint   t;
	guint   k;
	guint   j;

	for (t = 0; t + 2 < c->n_indices; t += 3)
	{
		LrgFxCorner cr[3];

		for (k = 0; k < 3; k++)
		{
			guint v = c->indices[t + k];

			for (j = 0; j < 3; j++)
				cr[k].p[j] = c->positions[3 * v + j];
			cr[k].uv[0] = c->texcoords[2 * v];
			cr[k].uv[1] = c->texcoords[2 * v + 1];
		}
		lrg_fx_faces_add (faces, cr, 3, c->materials[t / 3], c->materials[t / 3] == interior);
	}
	return faces;
}

/* bonds_from_chunks:
 * Recomputes the bonds and neighbour lists from the chunks' geometry
 * (a version 1 file stores neither areas nor centroids). */
static void
bonds_from_chunks (LrgFracture *self,
                   GPtrArray   *chunks,
                   GArray      *bonds)
{
	g_autoptr(GPtrArray) faces = g_ptr_array_new_with_free_func ((GDestroyNotify) g_array_unref);
	gfloat               lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
	gfloat               hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	gfloat               ext[3];
	gdouble              eps;
	guint                i;
	guint                j;
	guint                k;

	for (i = 0; i < chunks->len; i++)
	{
		const LrgFractureChunk *c = g_ptr_array_index (chunks, i);

		g_ptr_array_add (faces, chunk_faces (c, self->interior_material));
		for (k = 0; k < 3; k++)
		{
			lo[k] = MIN (lo[k], c->bmin[k]);
			hi[k] = MAX (hi[k], c->bmax[k]);
		}
	}
	v3_sub (hi, lo, ext);
	eps = 1.0e-5 * (gdouble) v3_len (ext);
	for (i = 0; i < chunks->len; i++)
		for (j = i + 1; j < chunks->len; j++)
		{
			gdouble centroid[3];
			gdouble normal[3];
			gdouble area;
			Bond    bond;

			if (!bounds_touch (g_ptr_array_index (chunks, i), g_ptr_array_index (chunks, j), (gfloat) (64.0 * eps)))
				continue;
			area = lrg_fx_shared_area (g_ptr_array_index (faces, i), g_ptr_array_index (faces, j),
			                           64.0 * eps, centroid, normal);
			if (area <= 100.0 * eps * eps)
				continue;
			bond.a = i;
			bond.b = j;
			bond.area = (gfloat) area;
			for (k = 0; k < 3; k++)
			{
				bond.centroid[k] = (gfloat) centroid[k];
				bond.normal[k] = (gfloat) normal[k];
			}
			g_array_append_val (bonds, bond);
		}
}

/* parse_bonds:
 * The v2 bond list; FALSE when malformed. */
static gboolean
parse_bonds (YamlMapping *map,
             guint        n_chunks,
             GArray      *bonds)
{
	YamlNode     *node = yaml_mapping_get_member (map, "bonds");
	YamlSequence *seq;
	guint         i;

	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_SEQUENCE)
		return FALSE;
	seq = yaml_node_get_sequence (node);
	for (i = 0; i < yaml_sequence_get_length (seq); i++)
	{
		YamlNode          *e = yaml_sequence_get_element (seq, i);
		YamlMapping       *m;
		g_autofree guint32 *ab = NULL;
		gfloat             v[7];
		guint              n = 0;
		gboolean           ok;
		Bond               bond;

		if (e == NULL || yaml_node_get_node_type (e) != YAML_NODE_MAPPING)
			return FALSE;
		m = yaml_node_get_mapping (e);
		ab = read_uint_seq (m, "chunks", &n, &ok);
		if (!ok || n != 2 || ab[0] >= ab[1] || ab[1] >= n_chunks ||
		    !read_fixed (m, "area_centroid_normal", v, 7) || !(v[0] > 0.0f))
			return FALSE;
		bond.a = ab[0];
		bond.b = ab[1];
		bond.area = v[0];
		memcpy (bond.centroid, v + 1, sizeof (bond.centroid));
		memcpy (bond.normal, v + 4, sizeof (bond.normal));
		/* sorted by (a, b), no duplicates */
		if (bonds->len > 0)
		{
			const Bond *prev = &g_array_index (bonds, Bond, bonds->len - 1);

			if (prev->a > bond.a || (prev->a == bond.a && prev->b >= bond.b))
				return FALSE;
		}
		g_array_append_val (bonds, bond);
	}
	return TRUE;
}

static gboolean load_mapping (LrgFracture  *self,
                              YamlMapping  *map,
                              guint         version,
                              guint         depth,
                              GError      **error);

/* parse_children:
 * The v2 child fractures: each gets its chunk's surface as its source,
 * then its own keys. */
static gboolean
parse_children (LrgFracture  *self,
                YamlMapping  *map,
                GPtrArray    *chunks,
                guint         depth,
                GPtrArray    *children,
                GError      **error)
{
	YamlNode     *node = yaml_mapping_get_member (map, "children");
	YamlSequence *seq;
	guint         i;

	g_ptr_array_set_size (children, chunks->len);
	if (node == NULL)
		return TRUE;
	if (yaml_node_get_node_type (node) != YAML_NODE_SEQUENCE || depth >= 4)
		return parse_fail (error, "children");
	seq = yaml_node_get_sequence (node);
	for (i = 0; i < yaml_sequence_get_length (seq); i++)
	{
		YamlNode              *e = yaml_sequence_get_element (seq, i);
		YamlMapping           *m;
		YamlNode              *fn;
		g_autoptr(LrgFracture) child = NULL;
		guint                  index;

		if (e == NULL || yaml_node_get_node_type (e) != YAML_NODE_MAPPING)
			return parse_fail (error, "children");
		m = yaml_node_get_mapping (e);
		fn = yaml_mapping_get_member (m, "fracture");
		if (!read_uint (m, "chunk", &index) || index >= chunks->len ||
		    g_ptr_array_index (children, index) != NULL ||
		    fn == NULL || yaml_node_get_node_type (fn) != YAML_NODE_MAPPING)
			return parse_fail (error, "children");
		child = lrg_fracture_new ();
		if (!child_source (child, g_ptr_array_index (chunks, index), NULL))
			return parse_fail (error, "a child's chunk is not a closed solid");
		if (!load_mapping (child, yaml_node_get_mapping (fn), 2, depth + 1, error))
			return FALSE;
		children->pdata[index] = g_steal_pointer (&child);
	}
	return TRUE;
}

gboolean
lrg_fracture_load_from_data (LrgFracture  *self,
                             const gchar  *data,
                             gssize        length,
                             GError      **error)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	YamlNode             *root;
	YamlMapping          *map;
	const gchar          *fmt;
	guint                 version = 0;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	g_return_val_if_fail (data != NULL, FALSE);

	if (!yaml_parser_load_from_data (parser, data, length, error))
		return FALSE;
	root = yaml_parser_get_root (parser);
	if (root == NULL || yaml_node_get_node_type (root) != YAML_NODE_MAPPING)
		return parse_fail (error, "the document is not a mapping");
	map = yaml_node_get_mapping (root);
	fmt = scalar_of (map, "format");
	if (fmt == NULL || g_strcmp0 (fmt, "rfracture") != 0)
		return parse_fail (error, "format is not rfracture");
	/* version 1 (0.9 .. 0.15) and version 2 (0.16) */
	if (!read_uint (map, "version", &version) || version < 1 || version > LRG_FRACTURE_FORMAT_VERSION)
	{
		g_set_error (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_PARSE,
		             "Unsupported .rfracture version (want 1 .. %d)", LRG_FRACTURE_FORMAT_VERSION);
		return FALSE;
	}
	return load_mapping (self, map, version, 0, error);
}

/* load_mapping:
 * Reads one fracture's keys (the whole document, or a child's mapping)
 * and commits only when everything parsed. */
static gboolean
load_mapping (LrgFracture  *self,
              YamlMapping  *map,
              guint         version,
              guint         depth,
              GError      **error)
{
	g_autoptr(GPtrArray)  chunks = NULL;
	g_autoptr(GArray)     bonds = g_array_new (FALSE, FALSE, sizeof (Bond));
	g_autoptr(GPtrArray)  children = g_ptr_array_new_with_free_func (child_free);
	g_autofree gfloat    *seeds = NULL;
	YamlNode             *list;
	YamlSequence         *seq;
	const gchar          *mode_nick;
	const gchar          *pattern_name;
	guint                 n_seeds;
	guint                 chunk_count = self->chunk_count;
	guint                 child_count = self->child_count;
	guint                 seed = self->seed;
	guint                 interior = self->interior_material;
	gfloat                impact_radius = self->impact_radius;
	gfloat                grid_jitter = self->grid_jitter;
	gfloat                threshold = self->impulse_threshold;
	gfloat                density = self->density;
	gfloat                elongation = self->elongation;
	gfloat                grain[3];
	gfloat                impact[3];
	gboolean              has_impact;
	gboolean              ok;
	GEnumClass           *klass;
	GEnumValue           *mode_value;
	LrgFractureSeedMode   mode;
	LrgFracturePattern    pattern;
	guint                 i;
	guint                 j;

	memcpy (grain, self->grain, sizeof (grain));
	/* Optional parameters keep the current values when missing. */
	mode = self->seed_mode;
	mode_nick = scalar_of (map, "seed_mode");
	if (mode_nick != NULL)
	{
		klass = g_type_class_ref (LRG_TYPE_FRACTURE_SEED_MODE);
		mode_value = g_enum_get_value_by_nick (klass, mode_nick);
		if (mode_value != NULL)
			mode = (LrgFractureSeedMode) mode_value->value;
		g_type_class_unref (klass);
		if (mode_value == NULL)
			return parse_fail (error, "unknown seed_mode");
	}
	if (yaml_mapping_has_member (map, "chunk_count") && !read_uint (map, "chunk_count", &chunk_count))
		return parse_fail (error, "chunk_count");
	if (yaml_mapping_has_member (map, "seed") && !read_uint (map, "seed", &seed))
		return parse_fail (error, "seed");
	if (yaml_mapping_has_member (map, "interior_material") && !read_uint (map, "interior_material", &interior))
		return parse_fail (error, "interior_material");
	if (yaml_mapping_has_member (map, "impact_radius") && !read_float (map, "impact_radius", &impact_radius))
		return parse_fail (error, "impact_radius");
	if (yaml_mapping_has_member (map, "grid_jitter") && !read_float (map, "grid_jitter", &grid_jitter))
		return parse_fail (error, "grid_jitter");
	if (yaml_mapping_has_member (map, "impulse_threshold") && !read_float (map, "impulse_threshold", &threshold))
		return parse_fail (error, "impulse_threshold");
	if (yaml_mapping_has_member (map, "density") && !read_float (map, "density", &density))
		return parse_fail (error, "density");
	/* 0.16 keys */
	pattern = self->pattern;
	pattern_name = scalar_of (map, "pattern");
	if (pattern_name != NULL)
	{
		klass = g_type_class_ref (LRG_TYPE_FRACTURE_PATTERN);
		mode_value = g_enum_get_value_by_nick (klass, pattern_name);
		if (mode_value != NULL)
			pattern = (LrgFracturePattern) mode_value->value;
		g_type_class_unref (klass);
		if (mode_value == NULL)
			return parse_fail (error, "unknown pattern");
	}
	if (yaml_mapping_has_member (map, "child_chunk_count") &&
	    (!read_uint (map, "child_chunk_count", &child_count) || child_count < 2 || child_count > 64))
		return parse_fail (error, "child_chunk_count");
	if (yaml_mapping_has_member (map, "elongation") &&
	    (!read_float (map, "elongation", &elongation) || elongation < 1.0f || elongation > 50.0f))
		return parse_fail (error, "elongation");
	if (yaml_mapping_has_member (map, "grain_axis") &&
	    (!read_fixed (map, "grain_axis", grain, 3) || !(v3_len (grain) > 1.0e-6f)))
		return parse_fail (error, "grain_axis");
	has_impact = yaml_mapping_has_member (map, "impact_point");
	if (has_impact && !read_fixed (map, "impact_point", impact, 3))
		return parse_fail (error, "impact_point");
	seeds = read_float_seq (map, "seeds", &n_seeds, TRUE, &ok);
	if (!ok || n_seeds % 3 != 0 || n_seeds > 3 * LRG_FRACTURE_MAX_CHUNKS)
		return parse_fail (error, "seeds");
	if (chunk_count < 1 || chunk_count > LRG_FRACTURE_MAX_CHUNKS || !(density > 0.0f))
		return parse_fail (error, "parameter out of range");

	list = yaml_mapping_get_member (map, "chunks");
	if (list == NULL || yaml_node_get_node_type (list) != YAML_NODE_SEQUENCE)
		return parse_fail (error, "chunks is not a list");
	seq = yaml_node_get_sequence (list);
	/* a build makes at most a few chunks per seed (components); a longer
	 * list is not ours, and v1 bond recovery is quadratic in it */
	if (yaml_sequence_get_length (seq) > 16u * LRG_FRACTURE_MAX_CHUNKS)
		return parse_fail (error, "too many chunks");
	chunks = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_fracture_chunk_unref);
	for (i = 0; i < yaml_sequence_get_length (seq); i++)
	{
		LrgFractureChunk *c = parse_chunk (yaml_sequence_get_element (seq, i), i,
		                                   yaml_sequence_get_length (seq));

		if (c == NULL)
		{
			g_set_error (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_PARSE,
			             "Malformed .rfracture: chunk %u", i);
			return FALSE;
		}
		g_ptr_array_add (chunks, c);
	}

	/* bonds: stored since version 2, recomputed from geometry before */
	if (version >= 2 && yaml_mapping_has_member (map, "bonds"))
	{
		if (!parse_bonds (map, chunks->len, bonds))
			return parse_fail (error, "bonds");
	}
	else
	{
		bonds_from_chunks (self, chunks, bonds);
	}
	/* neighbour lists follow the bonds */
	for (i = 0; i < chunks->len; i++)
	{
		LrgFractureChunk *c = g_ptr_array_index (chunks, i);
		GArray           *nb = g_array_new (FALSE, FALSE, sizeof (guint32));

		for (j = 0; j < bonds->len; j++)
		{
			const Bond *bd = &g_array_index (bonds, Bond, j);

			if (bd->a == i)
				g_array_append_val (nb, bd->b);
			else if (bd->b == i)
				g_array_append_val (nb, bd->a);
		}
		sort_uints ((guint32 *) nb->data, nb->len);
		g_free (c->neighbors);
		c->n_neighbors = nb->len;
		c->neighbors = (guint32 *) g_array_free (nb, FALSE);
	}
	if (!parse_children (self, map, chunks, depth, children, error))
		return FALSE;

	/* Commit. */
	g_object_freeze_notify (G_OBJECT (self));
	g_object_set (self, "seed-mode", mode, "chunk-count", chunk_count, "seed", seed,
	              "interior-material", interior, "impact-radius", impact_radius,
	              "grid-jitter", CLAMP (grid_jitter, 0.0f, 1.0f), "impulse-threshold", MAX (threshold, 0.0f),
	              "density", density, NULL);
	g_object_thaw_notify (G_OBJECT (self));
	lrg_fracture_set_impact_point (self, has_impact ? impact : NULL);
	g_array_set_size (self->seeds, 0);
	if (n_seeds > 0)
		g_array_append_vals (self->seeds, seeds, n_seeds);
	g_ptr_array_unref (self->chunks);
	self->chunks = g_steal_pointer (&chunks);
	self->pattern = pattern;
	self->child_count = child_count;
	self->elongation = elongation;
	lrg_fracture_set_grain_axis (self, grain);
	g_array_set_size (self->bonds, 0);
	g_array_append_vals (self->bonds, bonds->data, bonds->len);
	g_ptr_array_unref (self->children);
	self->children = g_steal_pointer (&children);
	return TRUE;
}


gboolean
lrg_fracture_load_from_file (LrgFracture  *self,
                             const gchar  *path,
                             GError      **error)
{
	g_autofree gchar *data = NULL;
	gsize             len = 0;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	if (!g_file_get_contents (path, &data, &len, error))
		return FALSE;
	return lrg_fracture_load_from_data (self, data, (gssize) len, error);
}

LrgFracture *
lrg_fracture_new_from_file (const gchar  *path,
                            GError      **error)
{
	g_autoptr(LrgFracture) self = lrg_fracture_new ();

	g_return_val_if_fail (path != NULL, NULL);
	if (!lrg_fracture_load_from_file (self, path, error))
		return NULL;
	return g_steal_pointer (&self);
}

/* The `source_hash` value of a document, or NULL. */
static gchar *
peek_hash (const gchar *data,
           gsize        len)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	YamlNode             *root;
	const gchar          *h;

	if (!yaml_parser_load_from_data (parser, data, (gssize) len, NULL))
		return NULL;
	root = yaml_parser_get_root (parser);
	if (root == NULL || yaml_node_get_node_type (root) != YAML_NODE_MAPPING)
		return NULL;
	h = scalar_of (yaml_node_get_mapping (root), "source_hash");
	return g_strdup (h);
}

gboolean
lrg_fracture_load_or_build (LrgFracture  *self,
                            const gchar  *path,
                            GError      **error)
{
	g_autofree gchar *want = NULL;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	want = lrg_fracture_get_source_hash (self);
	if (want == NULL)
	{
		g_set_error_literal (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_NO_SOURCE,
		                     "The fracture has no source mesh");
		return FALSE;
	}
	if (path != NULL && g_file_test (path, G_FILE_TEST_IS_REGULAR))
	{
		g_autofree gchar *data = NULL;
		g_autofree gchar *have = NULL;
		gsize             len = 0;

		if (g_file_get_contents (path, &data, &len, NULL))
		{
			have = peek_hash (data, len);
			if (have != NULL && g_strcmp0 (have, want) == 0
			    && lrg_fracture_load_from_data (self, data, (gssize) len, NULL))
				return TRUE;
		}
	}
	if (!lrg_fracture_build (self, error))
		return FALSE;
	if (path != NULL)
		return lrg_fracture_save_to_file (self, path, error);
	return TRUE;
}

/* ==========================================================================
 * Swap-in helpers
 * ========================================================================== */

gboolean
lrg_fracture_should_break (LrgFracture *self,
                           gfloat       impulse)
{
	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	return isfinite (impulse) && fabsf (impulse) >= self->impulse_threshold;
}

static void
transform_point (const gfloat *m,
                 const gfloat *p,
                 gfloat       *out)
{
	gfloat x = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
	gfloat y = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
	gfloat z = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];

	out[0] = x;
	out[1] = y;
	out[2] = z;
}

gboolean
lrg_fracture_get_chunk_transform (LrgFracture  *self,
                                  guint         index,
                                  const gfloat *object_matrix,
                                  gfloat       *out_matrix)
{
	const LrgFractureChunk *c;
	static const gfloat     identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	const gfloat           *m = object_matrix != NULL ? object_matrix : identity;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	g_return_val_if_fail (out_matrix != NULL, FALSE);
	c = lrg_fracture_get_chunk (self, index);
	if (c == NULL)
		return FALSE;
	memcpy (out_matrix, m, 16 * sizeof (gfloat));
	transform_point (m, c->com, out_matrix + 12);
	return TRUE;
}

gboolean
lrg_fracture_get_chunk_velocity (LrgFracture  *self,
                                 guint         index,
                                 const gfloat *object_matrix,
                                 const gfloat *impact_point,
                                 const gfloat *impulse,
                                 gfloat       *out_linear)
{
	static const gfloat     identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	const gfloat           *m = object_matrix != NULL ? object_matrix : identity;
	const LrgFractureChunk *c;
	gfloat                  centre[3];
	gfloat                  total = 0.0f;
	gfloat                  radius = 0.0f;
	gfloat                  base[3] = { 0.0f, 0.0f, 0.0f };
	gfloat                  speed;
	gfloat                  weight = 1.0f;
	guint                   i;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), FALSE);
	g_return_val_if_fail (out_linear != NULL, FALSE);
	c = lrg_fracture_get_chunk (self, index);
	if (c == NULL)
		return FALSE;
	memset (out_linear, 0, 3 * sizeof (gfloat));
	if (impulse == NULL)
		return TRUE;

	for (i = 0; i < self->chunks->len; i++)
	{
		const LrgFractureChunk *o = g_ptr_array_index (self->chunks, i);
		gfloat                  d[3];

		total += o->volume * self->density;
		v3_sub (o->bmax, o->bmin, d);
		radius = MAX (radius, 0.5f * v3_len (d));
	}
	{
		gfloat lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
		gfloat hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
		gfloat d[3];
		guint  k;

		for (i = 0; i < self->chunks->len; i++)
		{
			const LrgFractureChunk *o = g_ptr_array_index (self->chunks, i);

			for (k = 0; k < 3; k++)
			{
				lo[k] = MIN (lo[k], o->bmin[k]);
				hi[k] = MAX (hi[k], o->bmax[k]);
			}
		}
		v3_sub (hi, lo, d);
		radius = MAX (radius, 0.5f * v3_len (d));
	}
	if (!(total > 0.0f))
		return TRUE;

	for (i = 0; i < 3; i++)
		base[i] = impulse[i] / total;
	transform_point (m, c->com, centre);
	if (impact_point != NULL)
	{
		gfloat d[3];
		gfloat dist;
		gfloat len;

		v3_sub (centre, impact_point, d);
		dist = v3_len (d);
		weight = 2.0f * radius / (radius + dist);
		speed = v3_len (base) * weight;
		len = dist > 1.0e-6f ? dist : 1.0f;
		for (i = 0; i < 3; i++)
			out_linear[i] = base[i] * weight + 0.1f * speed * d[i] / len;
	}
	else
	{
		memcpy (out_linear, base, 3 * sizeof (gfloat));
	}
	return TRUE;
}

GArray *
lrg_fracture_swap_in (LrgFracture       *self,
                      LrgDynamicsWorld  *world,
                      const gfloat      *object_matrix,
                      const gfloat      *impact_point,
                      const gfloat      *impulse,
                      guint              layer,
                      GError           **error)
{
	static const gfloat identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	const gfloat       *m = object_matrix != NULL ? object_matrix : identity;
	g_autoptr(GArray)   ids = NULL;
	gfloat              quat[4];
	guint               i;

	g_return_val_if_fail (LRG_IS_FRACTURE (self), NULL);
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (world), NULL);
	if (self->chunks->len == 0)
	{
		g_set_error_literal (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_NO_SOURCE,
		                     "The fracture has no chunks (build or load it first)");
		return NULL;
	}

	lrg_math3d_matrix_to_quat (m, quat);
	ids = g_array_sized_new (FALSE, FALSE, sizeof (guint), self->chunks->len);
	for (i = 0; i < self->chunks->len; i++)
	{
		const LrgFractureChunk     *c = g_ptr_array_index (self->chunks, i);
		g_autoptr(LrgPhysicsShape)  shape = NULL;
		gfloat                      xf[16];
		gfloat                      vel[3];
		guint                       id = 0;
		gboolean                    ok;

		/* The hull is centred on the centre of mass, so the body origin sits there. */
		shape = lrg_fracture_chunk_create_shape (c, error);
		ok = shape != NULL;
		if (ok)
		{
			lrg_fracture_get_chunk_transform (self, i, m, xf);
			ok = lrg_dynamics_world_add_body (world, shape, LRG_DYNAMICS_BODY_DYNAMIC,
			                                  MAX (self->density * c->volume, 1.0e-6f),
			                                  xf + 12, quat, &id, error);
		}
		if (ok)
		{
			g_array_append_val (ids, id);
			lrg_fracture_get_chunk_velocity (self, i, m, impact_point, impulse, vel);
			ok = lrg_dynamics_world_set_linear_velocity (world, id, vel, error)
			     && lrg_dynamics_world_set_body_layer (world, id, layer, G_MAXUINT32, error);
		}
		if (!ok)
		{
			guint k;

			for (k = 0; k < ids->len; k++)
				lrg_dynamics_world_remove_body (world, g_array_index (ids, guint, k), NULL);
			return NULL;
		}
	}
	return g_steal_pointer (&ids);
}
