/* lrg-mesh-recipe.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "lrg-mesh-recipe.h"
#include "lrg-mesh-recipe-private.h"
#include "lrg-mesh-modify.h"
#include "lrg-mesh-sculpt.h"
#include "lrg-modelling-private.h"
#include "lrg-sdf-mesher.h"
#include "lrg-sdf-shape.h"
#include "../core/lrg-asset-cache-private.h"
#include "../core/lrg-data-loader.h"
#include "../core/lrg-object-yaml-private.h"
#include "../graphics/lrg-mesh-simplify-private.h"
#include "../scene/lrg-mesh-data-bytes-private.h"
#include "../scene/lrg-mesh-data-private.h"
#include "../shading/lrg-procedural-texture.h"

/* goes up when a recipe or a shape makes another mesh than before */
#define MESH_VERSION (2)

/* cells along the longest side when nothing is said */
#define CELLS (96)

/* what finished meshes may take in memory */
#define CACHE_BYTES (64u << 20)

struct _LrgMeshRecipe
{
	GObject   parent_instance;

	gchar    *directory;
	gchar    *shape;
	gchar    *mesh;
	gchar    *texture;
	gfloat    cell_size;
	gboolean  sharp;
	guint     subdivide;
	guint     smooth;
	gfloat    simplify;
	gfloat    simplify_shading;
	gfloat    texture_random;
	gfloat    displace;
	gfloat    displace_midlevel;
	gfloat    scale;
	gfloat    crease;
	gfloat    uv_size;
};

enum
{
	PROP_0,
	PROP_SHAPE,
	PROP_MESH,
	PROP_TEXTURE,
	PROP_CELL_SIZE,
	PROP_SHARP,
	PROP_SUBDIVIDE,
	PROP_SMOOTH,
	PROP_SIMPLIFY,
	PROP_SIMPLIFY_SHADING,
	PROP_TEXTURE_RANDOM,
	PROP_DISPLACE,
	PROP_DISPLACE_MIDLEVEL,
	PROP_SCALE,
	PROP_CREASE,
	PROP_UV_SIZE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

G_DEFINE_FINAL_TYPE (LrgMeshRecipe, lrg_mesh_recipe, G_TYPE_OBJECT)

static void
lrg_mesh_recipe_get_property (GObject    *object,
                              guint       id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	LrgMeshRecipe *self = LRG_MESH_RECIPE (object);

	switch (id)
	{
	case PROP_SHAPE:          g_value_set_string (value, self->shape); break;
	case PROP_MESH:           g_value_set_string (value, self->mesh); break;
	case PROP_TEXTURE:        g_value_set_string (value, self->texture); break;
	case PROP_CELL_SIZE:      g_value_set_float (value, self->cell_size); break;
	case PROP_SHARP:          g_value_set_boolean (value, self->sharp); break;
	case PROP_SUBDIVIDE:      g_value_set_uint (value, self->subdivide); break;
	case PROP_SMOOTH:         g_value_set_uint (value, self->smooth); break;
	case PROP_SIMPLIFY:       g_value_set_float (value, self->simplify); break;
	case PROP_SIMPLIFY_SHADING: g_value_set_float (value, self->simplify_shading); break;
	case PROP_TEXTURE_RANDOM: g_value_set_float (value, self->texture_random); break;
	case PROP_DISPLACE:       g_value_set_float (value, self->displace); break;
	case PROP_DISPLACE_MIDLEVEL: g_value_set_float (value, self->displace_midlevel); break;
	case PROP_SCALE:          g_value_set_float (value, self->scale); break;
	case PROP_CREASE:         g_value_set_float (value, self->crease); break;
	case PROP_UV_SIZE:          g_value_set_float (value, self->uv_size); break;
	default:                  G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_mesh_recipe_set_property (GObject      *object,
                              guint         id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	LrgMeshRecipe *self = LRG_MESH_RECIPE (object);

	switch (id)
	{
	case PROP_SHAPE:          g_set_str (&self->shape, g_value_get_string (value)); break;
	case PROP_MESH:           g_set_str (&self->mesh, g_value_get_string (value)); break;
	case PROP_TEXTURE:        g_set_str (&self->texture, g_value_get_string (value)); break;
	case PROP_CELL_SIZE:      self->cell_size = g_value_get_float (value); break;
	case PROP_SHARP:          self->sharp = g_value_get_boolean (value); break;
	case PROP_SUBDIVIDE:      self->subdivide = g_value_get_uint (value); break;
	case PROP_SMOOTH:         self->smooth = g_value_get_uint (value); break;
	case PROP_SIMPLIFY:       self->simplify = g_value_get_float (value); break;
	case PROP_SIMPLIFY_SHADING: self->simplify_shading = g_value_get_float (value); break;
	case PROP_TEXTURE_RANDOM: self->texture_random = g_value_get_float (value); break;
	case PROP_DISPLACE:       self->displace = g_value_get_float (value); break;
	case PROP_DISPLACE_MIDLEVEL: self->displace_midlevel = g_value_get_float (value); break;
	case PROP_SCALE:          self->scale = g_value_get_float (value); break;
	case PROP_CREASE:         self->crease = g_value_get_float (value); break;
	case PROP_UV_SIZE:          self->uv_size = g_value_get_float (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
		return;
	}
	g_object_notify_by_pspec (object, pspec);
}

static void
lrg_mesh_recipe_finalize (GObject *object)
{
	LrgMeshRecipe *self = LRG_MESH_RECIPE (object);

	g_free (self->directory);
	g_free (self->shape);
	g_free (self->mesh);
	g_free (self->texture);

	G_OBJECT_CLASS (lrg_mesh_recipe_parent_class)->finalize (object);
}

static void
lrg_mesh_recipe_class_init (LrgMeshRecipeClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->finalize = lrg_mesh_recipe_finalize;
	object_class->get_property = lrg_mesh_recipe_get_property;
	object_class->set_property = lrg_mesh_recipe_set_property;

	/**
	 * LrgMeshRecipe:shape:
	 *
	 * A shape graph (#LrgSdfShape) to turn into triangles.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SHAPE] = g_param_spec_string ("shape", NULL, "Shape graph file", NULL, rw);

	/**
	 * LrgMeshRecipe:mesh:
	 *
	 * A `.rmesh` file, a saved sculpt or another recipe, instead of a shape.
	 *
	 * Since: 0.34
	 */
	properties[PROP_MESH] = g_param_spec_string ("mesh", NULL, "Mesh file", NULL, rw);

	/**
	 * LrgMeshRecipe:texture:
	 *
	 * An #LrgProceduralTexture that colours the vertices.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TEXTURE] = g_param_spec_string ("texture", NULL, "Procedural texture file", NULL, rw);

	/**
	 * LrgMeshRecipe:cell-size:
	 *
	 * The size of the triangles of a shape, 0 for a 96th of its longest side.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CELL_SIZE] =
		g_param_spec_float ("cell-size", NULL, "Size of triangles", 0.0f, 1e6f, 0.0f, rw);

	/**
	 * LrgMeshRecipe:sharp:
	 *
	 * Keeps the hard edges of a shape.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SHARP] = g_param_spec_boolean ("sharp", NULL, "Keep hard edges", FALSE, rw);

	/**
	 * LrgMeshRecipe:subdivide:
	 *
	 * How often every triangle is cut in four, smoothly.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SUBDIVIDE] = g_param_spec_uint ("subdivide", NULL, "Subdivisions", 0, 6, 0, rw);

	/**
	 * LrgMeshRecipe:smooth:
	 *
	 * Passes of smoothing that keep the volume.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SMOOTH] = g_param_spec_uint ("smooth", NULL, "Smoothing passes", 0, 1000, 0, rw);

	/**
	 * LrgMeshRecipe:simplify:
	 *
	 * How far the surface may move, in units of the mesh, to get rid of
	 * triangles it does not need: flat parts end up with few.  0 keeps them
	 * all.  Happens after smoothing and before the texture, whose colours
	 * need vertices to sit on.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIMPLIFY] =
		g_param_spec_float ("simplify", NULL, "Largest error of fewer triangles", 0.0f, 1e6f, 0.0f, rw);

	/**
	 * LrgMeshRecipe:simplify-shading:
	 *
	 * How many degrees the shading along an edge may be off after
	 * #LrgMeshRecipe:simplify.  Without it a long triangle beside a rounded
	 * rim carries the light of that rim far into the flat part, which is seen
	 * as creases in paint and other surfaces that mirror.  2 is a good start
	 * for those; it keeps more triangles.  What was off before, in cells at a
	 * rim, may stay so.  0 does not look at the shading.
	 *
	 * Since: 0.48
	 */
	properties[PROP_SIMPLIFY_SHADING] =
		g_param_spec_float ("simplify-shading", NULL, "Largest error of the shading (degrees)", 0.0f, 90.0f, 0.0f, rw);

	/**
	 * LrgMeshRecipe:texture-random:
	 *
	 * The random number of this object for the texture.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TEXTURE_RANDOM] =
		g_param_spec_float ("texture-random", NULL, "Random number for the texture", 0.0f, 1.0f, 0.0f, rw);

	/**
	 * LrgMeshRecipe:displace:
	 *
	 * How strong the relief is: a point moves along its normal by this times
	 * the height scale of the texture times its height above
	 * #LrgMeshRecipe:displace-midlevel.  1 is the relief as the texture means
	 * it, 2 one twice as deep, a negative number turns it inside out and 0
	 * leaves the surface alone.
	 *
	 * Since: 0.34
	 */
	properties[PROP_DISPLACE] =
		g_param_spec_float ("displace", NULL, "Relief from the texture", -1000.0f, 1000.0f, 0.0f, rw);

	/**
	 * LrgMeshRecipe:displace-midlevel:
	 *
	 * The height in the texture that stays where it is: what is higher
	 * comes out, what is lower goes in.  With 0 the relief only adds to the
	 * shape, with 1 it only cuts into it.
	 *
	 * Since: 0.34
	 */
	properties[PROP_DISPLACE_MIDLEVEL] =
		g_param_spec_float ("displace-midlevel", NULL, "Height that does not move", -1000.0f, 1000.0f, 0.5f, rw);

	/**
	 * LrgMeshRecipe:scale:
	 *
	 * Makes the result larger or smaller.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SCALE] = g_param_spec_float ("scale", NULL, "Scale", 1e-6f, 1e6f, 1.0f, rw);

	/**
	 * LrgMeshRecipe:crease:
	 *
	 * The angle in degrees between two triangles from which on their edge is a
	 * hard line in the shading.  Panes, boxes and other flat things keep flat
	 * reflections up to their rims, also after #LrgMeshRecipe:simplify.  0
	 * keeps the normals the shape gives.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CREASE] = g_param_spec_float ("crease", NULL, "Angle of hard edges", 0.0f, 180.0f, 0.0f, rw);

	/**
	 * LrgMeshRecipe:uv-size:
	 *
	 * Gives the mesh texture coordinates for a picture that repeats: every
	 * triangle gets those of the side of a box it faces most, one picture on
	 * this many units.  Bricks thus fit around the corners of a wall made as a
	 * shape.  0 leaves the coordinates alone.
	 *
	 * Since: 0.34
	 */
	properties[PROP_UV_SIZE] =
		g_param_spec_float ("uv-size", NULL, "Units a picture covers", 0.0f, 1e6f, 0.0f, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_mesh_recipe_init (LrgMeshRecipe *self)
{
	self->scale = 1.0f;
	self->displace_midlevel = 0.5f;
}

LrgMeshRecipe *
lrg_mesh_recipe_new (void)
{
	return (LrgMeshRecipe *) g_object_new (LRG_TYPE_MESH_RECIPE, NULL);
}

static LrgMeshRecipe *
load_text (const gchar  *data,
           gssize        length,
           const gchar  *source,
           const gchar  *directory,
           GError      **error)
{
	g_autoptr(LrgMeshRecipe) self = lrg_mesh_recipe_new ();

	if (!_lrg_object_yaml_read (G_OBJECT (self), data, length, source, NULL, LRG_MESH_DATA_ERROR,
	                            LRG_MESH_DATA_ERROR_INVALID, error))
		return NULL;
	self->directory = g_strdup (directory);
	return (LrgMeshRecipe *) g_steal_pointer (&self);
}

LrgMeshRecipe *
lrg_mesh_recipe_new_from_data (const gchar  *data,
                               gssize        length,
                               const gchar  *directory,
                               GError      **error)
{
	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return load_text (data, length, "<data>", directory, error);
}

LrgMeshRecipe *
lrg_mesh_recipe_new_from_file (const gchar  *path,
                               GError      **error)
{
	g_autofree gchar *contents = NULL;
	g_autofree gchar *directory = NULL;
	gsize             length = 0;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &contents, &length, error))
		return NULL;
	directory = g_path_get_dirname (path);
	return load_text (contents, (gssize) length, path, directory, error);
}

gboolean
lrg_mesh_recipe_save_to_file (LrgMeshRecipe  *self,
                              const gchar    *path,
                              GError        **error)
{
	g_autoptr(YamlNode) root = NULL;

	g_return_val_if_fail (LRG_IS_MESH_RECIPE (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	root = _lrg_object_yaml_write (G_OBJECT (self), NULL);
	return lrg_data_yaml_to_file (root, path, error);
}

/* thousandths, so that it can be read from any thread */
static gint quality_milli = 1000;

void
lrg_mesh_recipe_set_quality (gfloat quality)
{
	g_return_if_fail (isfinite (quality));

	g_atomic_int_set (&quality_milli, (gint) (CLAMP (quality, 0.05f, 20.0f) * 1000.0f + 0.5f));
}

gfloat
lrg_mesh_recipe_get_quality (void)
{
	return (gfloat) g_atomic_int_get (&quality_milli) / 1000.0f;
}

static gchar *
resolve (LrgMeshRecipe *self,
         const gchar   *name)
{
	return self->directory != NULL && !g_path_is_absolute (name) ? g_build_filename (self->directory, name, NULL)
	                                                             : g_strdup (name);
}

/* ==========================================================================
 * Finished meshes
 * ========================================================================== */

/* A file a mesh was made from, as it was then. */
typedef struct
{
	gchar    *path;
	GStatBuf  info;
} Source;

typedef struct
{
	gchar       *path;
	gfloat       quality;
	GPtrArray   *sources;
	LrgMeshData *mesh;
	gsize        size;
} Finished;

/* A level that names a rock twenty times, or a game that spawns a prefab
 * again and again, makes it once.  The last one used is at the end. */
G_LOCK_DEFINE_STATIC (finished);
static GPtrArray *finished = NULL;
static gsize      finished_size = 0;

static void
source_free (gpointer data)
{
	Source *source = (Source *) data;

	g_free (source->path);
	g_free (source);
}

/* Remembers a file before it is read.  @sources is nullable. */
static void
add_source (GPtrArray   *sources,
            const gchar *path)
{
	Source *source;

	if (sources == NULL)
		return;
	source = g_new0 (Source, 1);
	source->path = g_strdup (path);
	/* a file that is not there fails to load, and nothing is kept */
	if (g_stat (path, &source->info) != 0)
		memset (&source->info, 0, sizeof source->info);
	g_ptr_array_add (sources, source);
}

static gboolean
is_current (const Finished *one)
{
	guint i;

	for (i = 0; i < one->sources->len; i++)
	{
		const Source *source = (const Source *) g_ptr_array_index (one->sources, i);
		GStatBuf      now;

		if (g_stat (source->path, &now) != 0 || now.st_size != source->info.st_size ||
		    now.st_mtime != source->info.st_mtime || now.st_ino != source->info.st_ino ||
		    now.st_dev != source->info.st_dev)
			return FALSE;
#ifdef __linux__
		if (now.st_mtim.tv_nsec != source->info.st_mtim.tv_nsec)
			return FALSE;
#endif
	}
	return TRUE;
}

static void
finished_free (gpointer data)
{
	Finished *one = (Finished *) data;

	finished_size -= one->size;
	g_free (one->path);
	g_ptr_array_unref (one->sources);
	lrg_mesh_data_free (one->mesh);
	g_free (one);
}

static gsize
size_of (const LrgMeshData *mesh)
{
	gsize n = lrg_mesh_data_get_n_vertices (mesh);
	gsize size = (gsize) lrg_mesh_data_get_n_triangles (mesh) * 12;
	guint i;

	for (i = LRG_MESH_ATTRIBUTE_POSITION; i <= LRG_MESH_ATTRIBUTE_WEIGHTS; i++)
		if (lrg_mesh_data_has_attribute (mesh, (LrgMeshAttribute) i))
			size += n * 16;      /* at most */
	return size + n * 16 * lrg_mesh_data_get_n_layers (mesh);
}

/* A copy of the mesh made from @path before, when its files are the same. */
static LrgMeshData *
find_finished (const gchar *path,
               gfloat       quality)
{
	LrgMeshData *mesh = NULL;
	guint        i;

	G_LOCK (finished);
	for (i = 0; finished != NULL && i < finished->len; i++)
	{
		Finished *one = (Finished *) g_ptr_array_index (finished, i);

		if (one->quality != quality || strcmp (one->path, path) != 0)
			continue;
		if (!is_current (one))
		{
			g_ptr_array_remove_index (finished, i);
			break;
		}
		mesh = lrg_mesh_data_copy (one->mesh);
		g_ptr_array_add (finished, g_ptr_array_steal_index (finished, i));
		break;
	}
	G_UNLOCK (finished);
	return mesh;
}

/* Takes @sources. */
static void
keep_finished (const gchar       *path,
               gfloat             quality,
               const LrgMeshData *mesh,
               GPtrArray         *sources)
{
	gsize     size = size_of (mesh);
	Finished *one;
	guint     i;

	if (size > CACHE_BYTES / 2)
	{
		g_ptr_array_unref (sources);
		return;
	}
	one = g_new0 (Finished, 1);
	one->path = g_strdup (path);
	one->quality = quality;
	one->sources = sources;
	one->mesh = lrg_mesh_data_copy (mesh);
	one->size = size;
	G_LOCK (finished);
	if (finished == NULL)
		finished = g_ptr_array_new_with_free_func (finished_free);
	/* another thread may have been as fast */
	for (i = finished->len; i-- > 0; )
	{
		const Finished *other = (const Finished *) g_ptr_array_index (finished, i);

		if (other->quality == quality && strcmp (other->path, path) == 0)
			g_ptr_array_remove_index (finished, i);
	}
	finished_size += size;
	g_ptr_array_add (finished, one);
	while (finished_size > CACHE_BYTES)
		g_ptr_array_remove_index (finished, 0);
	G_UNLOCK (finished);
}

void
lrg_mesh_recipe_forget_meshes (void)
{
	G_LOCK (finished);
	g_clear_pointer (&finished, g_ptr_array_unref);
	G_UNLOCK (finished);
}

/* ==========================================================================
 * Making
 * ========================================================================== */

static LrgMeshData *
mesh_shape (const gchar  *path,
            gfloat        cell_size,
            gboolean      sharp,
            GError      **error)
{
	g_autoptr(LrgSdfShape)  shape = lrg_sdf_shape_new_from_file (path, error);
	g_autoptr(LrgSdfMesher) mesher = NULL;

	if (shape == NULL)
		return NULL;
	if (!(cell_size > 0.0f) && !sharp)
		return lrg_sdf_shape_to_mesh (shape, MAX ((guint) (CELLS * lrg_mesh_recipe_get_quality ()), 8), error);
	if (!(cell_size > 0.0f))
	{
		/* the cells follow from a coarse mesh */
		g_autoptr(LrgMeshData) coarse = lrg_sdf_shape_to_mesh (shape, 24, error);
		gfloat                 min[3];
		gfloat                 max[3];

		if (coarse == NULL || !lrg_mesh_data_get_bounds (coarse, min, max))
			return NULL;
		cell_size = MAX (max[0] - min[0], MAX (max[1] - min[1], max[2] - min[2])) / CELLS;
	}
	mesher = lrg_sdf_mesher_new ();
	lrg_sdf_mesher_set_cell_size (mesher, cell_size / lrg_mesh_recipe_get_quality ());
	lrg_sdf_mesher_set_threads (mesher, 0);
	lrg_sdf_mesher_set_sharp (mesher, sharp);
	return lrg_sdf_mesher_build_shape (mesher, shape, error);
}

/* Fewer triangles where the surface stays within @distance of what it is. */
static gboolean
simplify (LrgMeshData  *mesh,
          gfloat        distance,
          gfloat        shading,
          GError      **error)
{
	g_autoptr(LrgMeshSimplify) simplifier = lrg_mesh_simplify_new ();
	g_autofree guint32        *fewer = NULL;
	const guint32             *indices;
	const gfloat              *positions;
	gsize                      n_indices = 0, n_fewer = 0;
	gfloat                     min[3], max[3], extent;

	if (lrg_mesh_data_is_empty (mesh) || !lrg_mesh_data_get_bounds (mesh, min, max))
		return TRUE;
	if (lrg_mesh_data_get_n_submeshes (mesh) > 1)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		                     "simplify: a mesh of several materials cannot be simplified");
		return FALSE;
	}
	extent = MAX (max[0] - min[0], MAX (max[1] - min[1], max[2] - min[2]));
	if (!(extent > 0.0f))
		return TRUE;
	indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	positions = lrg_mesh_data_get_positions (mesh, NULL);
	lrg_mesh_simplify_set_target_ratio (simplifier, 0.0f);
	lrg_mesh_simplify_set_target_error (simplifier, distance / extent);
	if (!_lrg_mesh_simplify_shaded (simplifier, indices, n_indices, positions, (gsize) lrg_mesh_data_get_n_vertices (mesh) * 3, 3,
	                                shading > 0.0f ? lrg_mesh_data_get_normals (mesh, NULL) : NULL, shading, &fewer, &n_fewer, error))
		return FALSE;
	/* a surface smaller than the error would be gone */
	if (n_fewer == 0 || !lrg_mesh_data_set_indices (mesh, fewer, n_fewer))
		return TRUE;
	lrg_mesh_data_remove_unused_vertices (mesh);
	return TRUE;
}

static LrgMeshData *
load_mesh (const gchar  *path,
           guint         depth,
           GPtrArray    *sources,
           GError      **error);

/* Lays a picture on @mesh from the six sides of a box.  A vertex whose
 * triangles face different sides gets a copy for each, with all it has. */
static void
box_uvs (LrgMeshData *mesh,
         gfloat       size)
{
	const guint         n_vertices = lrg_mesh_data_get_n_vertices (mesh);
	const gfloat       *p = lrg_mesh_data_get_positions (mesh, NULL);
	gsize               count = 0;
	const guint32      *index = lrg_mesh_data_get_indices (mesh, &count);
	g_autofree guint32 *place = g_new (guint32, (gsize) MAX (n_vertices, 1) * 3);
	g_autofree guint8  *side = g_new0 (guint8, MAX (n_vertices, 1));     /* the first one, plus 1 */
	g_autofree guint32 *indices = g_new (guint32, MAX (count, 1));
	g_autoptr(GArray)   sources = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GArray)   sides = g_array_new (FALSE, FALSE, sizeof (guint8));
	gfloat             *uvs;
	guint               n;
	guint               v;
	gsize               t, k;

	memset (place, 0xff, (gsize) MAX (n_vertices, 1) * 3 * sizeof (guint32));
	for (t = 0; t + 2 < count; t += 3)
	{
		const gfloat *a = p + (gsize) index[t] * 3, *b = p + (gsize) index[t + 1] * 3, *d = p + (gsize) index[t + 2] * 3;
		const gfloat  u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, w[3] = { d[0] - a[0], d[1] - a[1], d[2] - a[2] };
		const gfloat  way[3] = { fabsf (u[1] * w[2] - u[2] * w[1]), fabsf (u[2] * w[0] - u[0] * w[2]),
		                         fabsf (u[0] * w[1] - u[1] * w[0]) };
		const guint8  axis = way[0] > way[1] && way[0] > way[2] ? 0 : way[1] > way[2] ? 1 : 2;

		for (k = t; k < t + 3; k++)
		{
			const guint32 from = index[k];
			guint32      *to = &place[(gsize) from * 3 + axis];

			if (*to == G_MAXUINT32 && side[from] == 0)
			{
				*to = from;
				side[from] = (guint8) (axis + 1);
			}
			else if (*to == G_MAXUINT32)
			{
				*to = n_vertices + sources->len;
				g_array_append_val (sources, from);
				g_array_append_val (sides, axis);
			}
			indices[k] = *to;
		}
	}
	_lrg_mesh_data_duplicate_vertices (mesh, (const guint32 *) (gpointer) sources->data, sources->len);
	/* the triangles keep their order, and with it their materials */
	if (count > 0)
		memcpy (mesh->indices, indices, count / 3 * 3 * sizeof (guint32));
	_lrg_mesh_data_drop_faces (mesh);

	n = lrg_mesh_data_get_n_vertices (mesh);
	uvs = lrg_mesh_data_edit_uvs (mesh);
	p = lrg_mesh_data_get_positions (mesh, NULL);
	for (v = 0; v < n; v++)
	{
		const gfloat *at = p + (gsize) v * 3;
		const guint   axis = v >= n_vertices ? g_array_index (sides, guint8, v - n_vertices) : side[v] - 1u;

		/* no triangle uses it */
		if (v < n_vertices && side[v] == 0)
			continue;
		uvs[(gsize) v * 2] = (axis == 0 ? at[2] : at[0]) / size;
		uvs[(gsize) v * 2 + 1] = (axis == 1 ? at[2] : -at[1]) / size;
	}
	/* they followed the old coordinates */
	lrg_mesh_data_remove_attribute (mesh, LRG_MESH_ATTRIBUTE_TANGENT);
}

/* Moves the surface by the relief of @texture, which is changed, and shades
 * the new shape.  Edges that were hard stay hard. */
static gboolean
displace (LrgMeshRecipe         *self,
          LrgProceduralTexture  *texture,
          LrgMeshData           *mesh,
          GError               **error)
{
	g_autofree guint32 *ids = _lrg_modelling_position_ids (mesh);
	g_autofree guint32 *groups = _lrg_modelling_shading_groups (mesh, ids);

	lrg_procedural_texture_set_height_scale (texture, lrg_procedural_texture_get_height_scale (texture) * self->displace);
	if (!lrg_procedural_texture_displace_mesh (texture, mesh, self->texture_random, self->displace_midlevel, error))
		return FALSE;
	if (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_NORMAL))
		_lrg_modelling_group_normals (mesh, groups, FALSE);
	lrg_mesh_data_remove_attribute (mesh, LRG_MESH_ATTRIBUTE_TANGENT);
	return TRUE;
}

static LrgMeshData *
build (LrgMeshRecipe  *self,
       guint           depth,
       GPtrArray      *sources,
       GError        **error)
{
	g_autoptr(LrgMeshData) mesh = NULL;

	if ((self->shape != NULL) == (self->mesh != NULL))
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
		                     "a mesh recipe needs either a shape or a mesh");
		return NULL;
	}
	if (self->shape != NULL)
	{
		g_autofree gchar *path = resolve (self, self->shape);

		add_source (sources, path);
		mesh = mesh_shape (path, self->cell_size, self->sharp, error);
	}
	else
	{
		g_autofree gchar *path = resolve (self, self->mesh);

		mesh = load_mesh (path, depth + 1, sources, error);
	}
	if (mesh == NULL ||
	    (self->subdivide > 0 && !lrg_mesh_data_subdivide (mesh, self->subdivide, TRUE, 60.0f, error)) ||
	    (self->smooth > 0 && !lrg_mesh_data_smooth_taubin (mesh, self->smooth, 0.5f, 0.53f, NULL, error)) ||
	    (self->simplify > 0.0f && !simplify (mesh, self->simplify, self->simplify_shading, error)))
		return NULL;
	if (self->crease > 0.0f)
		lrg_mesh_data_compute_normals (mesh, self->crease);
	if (self->texture != NULL)
	{
		g_autofree gchar                *path = resolve (self, self->texture);
		g_autoptr(LrgProceduralTexture)  texture = NULL;

		add_source (sources, path);
		texture = lrg_procedural_texture_new_from_file (path, error);
		if (texture == NULL ||
		    !lrg_procedural_texture_apply_to_mesh (texture, mesh, self->texture_random, TRUE, error) ||
		    (self->displace != 0.0f && !displace (self, texture, mesh, error)))
			return NULL;
	}
	if (self->scale != 1.0f)
	{
		gfloat matrix[16] = { 0.0f };

		matrix[0] = matrix[5] = matrix[10] = self->scale;
		matrix[15] = 1.0f;
		lrg_mesh_data_transform (mesh, matrix);
	}
	if (self->uv_size > 0.0f)
		box_uvs (mesh, self->uv_size);
	return (LrgMeshData *) g_steal_pointer (&mesh);
}

LrgMeshData *
lrg_mesh_recipe_build (LrgMeshRecipe  *self,
                       GError        **error)
{
	g_return_val_if_fail (LRG_IS_MESH_RECIPE (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return build (self, 0, NULL, error);
}

static gboolean
ends_with (const gchar *path,
           const gchar *suffix)
{
	gsize n = strlen (path);
	gsize m = strlen (suffix);

	return n >= m && g_ascii_strcasecmp (path + n - m, suffix) == 0;
}

gboolean
lrg_mesh_recipe_is_mesh_file (const gchar *path)
{
	return path != NULL &&
	       (ends_with (path, ".mesh.yaml") || ends_with (path, ".shape.yaml") || ends_with (path, ".rmesh"));
}

static LrgMeshData *
load_mesh (const gchar  *path,
           guint         depth,
           GPtrArray    *sources,
           GError      **error)
{
	LrgMeshData *mesh;

	if (depth > 8)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT, "%s: recipes that name each other", path);
		return NULL;
	}
	add_source (sources, path);
	if (ends_with (path, ".mesh.yaml"))
	{
		g_autoptr(LrgMeshRecipe) recipe = lrg_mesh_recipe_new_from_file (path, error);

		return recipe != NULL ? build (recipe, depth, sources, error) : NULL;
	}
	if (ends_with (path, ".shape.yaml"))
		return mesh_shape (path, 0.0f, FALSE, error);
	mesh = lrg_mesh_data_new_from_file (path, error);
	if (mesh != NULL && lrg_mesh_data_get_normals (mesh, NULL) == NULL && !lrg_mesh_data_is_empty (mesh))
	{
		/* a sculpt, which knows its normals from its points */
		g_autoptr(LrgMeshSculpt) sculpt = NULL;
		g_autoptr(GBytes)        bytes = NULL;
		gchar                   *contents = NULL;
		gsize                    length = 0;

		if (g_file_get_contents (path, &contents, &length, NULL))
		{
			bytes = g_bytes_new_take (contents, length);
			sculpt = lrg_mesh_sculpt_new_from_bytes (bytes, NULL, NULL);
		}
		if (sculpt != NULL)
		{
			lrg_mesh_data_free (mesh);
			mesh = lrg_mesh_data_copy (lrg_mesh_sculpt_get_mesh (sculpt));
		}
	}
	return mesh;
}

guint
_lrg_mesh_recipe_get_version (void)
{
	return MESH_VERSION;
}

LrgMeshData *
lrg_mesh_recipe_load_mesh (const gchar  *path,
                           GError      **error)
{
	g_autoptr(GPtrArray)   sources = NULL;
	g_autoptr(LrgAssetKey) key = NULL;
	g_autoptr(GBytes)      bytes = NULL;
	LrgMeshData           *mesh;
	gfloat                 quality;
	gboolean               known;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	/* reading takes no time to speak of */
	if (ends_with (path, ".rmesh"))
		return load_mesh (path, 0, NULL, error);
	quality = lrg_mesh_recipe_get_quality ();
	mesh = find_finished (path, quality);
	if (mesh != NULL)
		return mesh;
	sources = g_ptr_array_new_with_free_func (source_free);
	/* or at an earlier start: @key is taken before anything is read */
	key = lrg_asset_key_new ("mesh", MESH_VERSION);
	lrg_asset_key_add_number (key, quality);
	/* the ending says what is done with the file */
	lrg_asset_key_add_string (key, ends_with (path, ".mesh.yaml") ? "recipe" : "shape");
	known = lrg_asset_key_add_file (key, path);
	if (known)
		bytes = lrg_asset_cache_load (lrg_asset_cache_get_default (), key);
	if (bytes != NULL)
		mesh = lrg_mesh_data_new_from_bytes (bytes, NULL);
	if (mesh != NULL)
	{
		GPtrArray *files = _lrg_asset_key_get_files (key);
		guint      i;

		for (i = 0; i < files->len; i++)
			add_source (sources, (const gchar *) g_ptr_array_index (files, i));
	}
	else
	{
		mesh = load_mesh (path, 0, sources, error);
		if (mesh != NULL && known)
		{
			g_autoptr(GBytes) made = _lrg_mesh_data_encode_plain (mesh, NULL, 0);

			(void) lrg_asset_cache_store (lrg_asset_cache_get_default (), key, made);
		}
	}
	if (mesh != NULL)
		keep_finished (path, quality, mesh, (GPtrArray *) g_steal_pointer (&sources));
	return mesh;
}
