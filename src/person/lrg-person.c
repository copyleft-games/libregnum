/* lrg-person.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <yaml-glib.h>

#include "lrg-person-private.h"
#include "../animation/lrg-rig-private.h"
#include "../core/lrg-asset-cache.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "../graphics/lrg-mesh-simplify.h"
#include "../graphics/lrg-terrain-asset-private.h"
#include "../graphics/lrg-uv-unwrap.h"
#include "../groom/lrg-groom.h"
#include "../groom/lrg-groom-coat.h"
#include "../groom/lrg-groom-private.h"
#include "lrg-person-hair-private.h"
#include "../modelling/lrg-mesh-recipe.h"
#include "../modelling/lrg-mesh-recipe-private.h"
#include "../scene/lrg-mesh-baker.h"
#include "../scene/lrg-mesh-data-bytes-private.h"
#include "../shading/lrg-procedural-texture.h"
#include "lrg-headwear-private.h"
#include "../groom/lrg-groom-wear-private.h"
#include "../groom/lrg-hair-style-private.h"

/* A piece of the body or the clothes, or one layer of hair. */
typedef struct
{
	gchar        *name;
	gchar        *mesh;           /* files, relative to the person's */
	gchar        *material;
	gchar        *texture;
	gchar        *sculpt;         /* a finer mesh whose shape goes into the normal map */
	gchar        *groom;
	gchar        *on;             /* the part a groom grows on */
	gchar        *bones;
	guint         texture_size;
	gfloat        at[3];
	gfloat        turn[3];
	gfloat        scale[3];
	gfloat        color[3];
	gboolean      mirror;
	gboolean      tint_skin;
	gfloat        levels[LRG_PERSON_LEVELS];
	LrgHeadwear  *headwear;       /* it is worn on the head @on */
	gfloat        spare;          /* m of room it is given */
	gboolean      is_fitted;

	/* made */
	LrgGroomCoat *bare;           /* hair without what is worn over it, else NULL */
	LrgMeshData  *solid;          /* all that is worn over this hair, else NULL */
	LrgMeshData  *shape[LRG_PERSON_LEVELS];
	GrlImage     *images[3];      /* colour, normal, ORM */
	LrgGroomCoat *coat;
	guint         coat_layer;
	LrgMaterial  *finished;
	gboolean      stored;         /* it came from the asset cache */
	gboolean      on_card;        /* the pictures are on the graphics card */
} Part;

enum { IMAGE_COLOR, IMAGE_NORMAL, IMAGE_ORM };

/* What making the parts takes.  It has references of its own to all of it, so
 * that a person can go while a thread is still at the parts. */
typedef struct
{
	gatomicrefcount  ref_count;
	gint             building;    /* atomic: a thread is still at it */
	gint             unwanted;    /* atomic: nobody is there to take the result */
	LrgRig          *rig;
	GBytes          *rig_text;
	GPtrArray       *parts;
	GError          *problem;     /* why they cannot be made */
} Making;

struct _LrgPerson
{
	GObject    parent_instance;

	gchar     *directory;
	gchar     *name;
	gchar     *motion;
	GBytes    *rig_text;      /* what the rig was read from */
	LrgRig    *rig;
	GPtrArray *parts;
	gboolean   built;
	GThread   *builder;       /* building ahead, nullable */
	Making    *ahead;         /* what it makes */
	GError    *problem;       /* why it cannot be made, once that is known */
};

G_DEFINE_FINAL_TYPE (LrgPerson, lrg_person, G_TYPE_OBJECT)

static Part *
part_new (void)
{
	static const gfloat levels[LRG_PERSON_LEVELS] = { 1.0f, 0.35f, 0.1f };
	Part               *part = g_new0 (Part, 1);
	guint               i;

	part->texture_size = 1024;
	for (i = 0; i < 3; i++)
		part->scale[i] = part->color[i] = 1.0f;
	memcpy (part->levels, levels, sizeof levels);
	return part;
}

static void
part_free (gpointer data)
{
	Part  *part = (Part *) data;
	guint  i;

	g_free (part->name);
	g_free (part->mesh);
	g_free (part->material);
	g_free (part->texture);
	g_free (part->sculpt);
	g_free (part->groom);
	g_clear_object (&part->headwear);
	g_clear_object (&part->bare);
	g_clear_pointer (&part->solid, lrg_mesh_data_free);
	g_free (part->on);
	g_free (part->bones);
	for (i = 0; i < LRG_PERSON_LEVELS; i++)
		g_clear_pointer (&part->shape[i], lrg_mesh_data_free);
	for (i = 0; i < G_N_ELEMENTS (part->images); i++)
		g_clear_object (&part->images[i]);
	g_clear_object (&part->coat);
	g_clear_object (&part->finished);
	g_free (part);
}

static Making *
making_new (LrgPerson *self)
{
	Making *making = g_new0 (Making, 1);

	g_atomic_ref_count_init (&making->ref_count);
	making->rig = (LrgRig *) g_object_ref (self->rig);
	making->rig_text = g_bytes_ref (self->rig_text);
	making->parts = g_ptr_array_ref (self->parts);
	return making;
}

static void
making_unref (Making *making)
{
	if (!g_atomic_ref_count_dec (&making->ref_count))
		return;
	g_object_unref (making->rig);
	g_bytes_unref (making->rig_text);
	g_ptr_array_unref (making->parts);
	g_clear_error (&making->problem);
	g_free (making);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (Making, making_unref)

static void
lrg_person_finalize (GObject *object)
{
	LrgPerson *self = LRG_PERSON (object);

	if (self->builder != NULL)
	{
		/* it stops at the next piece, and frees what it has */
		g_atomic_int_set (&self->ahead->unwanted, TRUE);
		g_thread_unref (self->builder);
	}
	g_clear_pointer (&self->ahead, making_unref);
	g_clear_error (&self->problem);
	g_free (self->directory);
	g_free (self->name);
	g_clear_pointer (&self->rig_text, g_bytes_unref);
	g_free (self->motion);
	g_clear_object (&self->rig);
	g_ptr_array_unref (self->parts);

	G_OBJECT_CLASS (lrg_person_parent_class)->finalize (object);
}

static void
lrg_person_class_init (LrgPersonClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_person_finalize;
}

static void
lrg_person_init (LrgPerson *self)
{
	self->parts = g_ptr_array_new_with_free_func (part_free);
}

/* ==========================================================================
 * Reading
 * ========================================================================== */

static gchar *
resolve (LrgPerson   *self,
         const gchar *name)
{
	return self->directory != NULL && !g_path_is_absolute (name) ? g_build_filename (self->directory, name, NULL)
	                                                             : g_strdup (name);
}

static gboolean
read_file_name (LrgPerson      *self,
                TerrainReader  *rd,
                YamlNode       *node,
                const gchar    *path,
                gchar         **out)
{
	const gchar *text;

	if (!_lrg_terrain_rd_string (rd, node, path, &text))
		return FALSE;
	g_free (*out);
	*out = resolve (self, text);
	return TRUE;
}

static gboolean
read_text (TerrainReader  *rd,
           YamlNode       *node,
           const gchar    *path,
           gchar         **out)
{
	const gchar *text;

	if (!_lrg_terrain_rd_string (rd, node, path, &text))
		return FALSE;
	g_set_str (out, text);
	return TRUE;
}

/* what a part has from what is worn there; what the file says of it stays */
static void
dress (Part *part)
{
	const LrgHeadwear *w = part->headwear;

	g_set_str (&part->mesh, w->mesh);
	if (part->material == NULL && w->material != NULL && *w->material != '\0')
		part->material = g_strdup (w->material);
	if (part->texture == NULL && w->texture != NULL && *w->texture != '\0')
	{
		part->texture = g_strdup (w->texture);
		part->texture_size = w->texture_size;
	}
	if (part->bones == NULL)
		part->bones = g_strdup ("head");
}

static Part *
read_part (LrgPerson     *self,
           TerrainReader *rd,
           YamlNode      *node,
           const gchar   *path)
{
	Part        *part = part_new ();
	YamlMapping *map;
	gboolean     good = _lrg_terrain_rd_mapping (rd, node, path, &map);
	guint        i, n;

	for (i = 0; good && i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *member = yaml_mapping_get_value (map, i);
		g_autofree gchar *p = g_strdup_printf ("%s/%s", path, key);

		if (g_str_equal (key, "name"))
			good = read_text (rd, member, p, &part->name);
		else if (g_str_equal (key, "mesh"))
			good = read_file_name (self, rd, member, p, &part->mesh);
		else if (g_str_equal (key, "material"))
			good = read_file_name (self, rd, member, p, &part->material);
		else if (g_str_equal (key, "texture"))
			good = read_file_name (self, rd, member, p, &part->texture);
		else if (g_str_equal (key, "sculpt"))
			good = read_file_name (self, rd, member, p, &part->sculpt);
		else if (g_str_equal (key, "groom"))
			good = read_file_name (self, rd, member, p, &part->groom);
		else if (g_str_equal (key, "wear"))
		{
			g_autofree gchar *worn = NULL;

			good = read_text (rd, member, p, &worn);
			if (good)
			{
				g_clear_object (&part->headwear);
				part->headwear = lrg_headwear_new_for_name (worn, self->directory, rd->error);
				good = part->headwear != NULL;
			}
		}
		else if (g_str_equal (key, "fit"))
			good = _lrg_terrain_rd_numbers (rd, member, p, 1, 1, &part->spare, NULL);
		else if (g_str_equal (key, "on"))
			good = read_text (rd, member, p, &part->on);
		else if (g_str_equal (key, "bones"))
			good = read_text (rd, member, p, &part->bones);
		else if (g_str_equal (key, "texture_size"))
			good = _lrg_terrain_rd_uint (rd, member, p, 16, 8192, &part->texture_size);
		else if (g_str_equal (key, "at"))
			good = _lrg_terrain_rd_numbers (rd, member, p, 3, 3, part->at, NULL);
		else if (g_str_equal (key, "turn"))
			good = _lrg_terrain_rd_numbers (rd, member, p, 3, 3, part->turn, NULL);
		else if (g_str_equal (key, "scale"))
			good = _lrg_terrain_rd_numbers (rd, member, p, 3, 3, part->scale, NULL);
		else if (g_str_equal (key, "color"))
			good = _lrg_terrain_rd_numbers (rd, member, p, 3, 3, part->color, NULL);
		else if (g_str_equal (key, "mirror"))
			good = _lrg_terrain_rd_boolean (rd, member, p, &part->mirror);
		else if (g_str_equal (key, "tint_skin"))
			good = _lrg_terrain_rd_boolean (rd, member, p, &part->tint_skin);
		else if (g_str_equal (key, "levels"))
		{
			good = _lrg_terrain_rd_numbers (rd, member, p, LRG_PERSON_LEVELS, LRG_PERSON_LEVELS, part->levels, &n);
			for (n = 0; good && n < LRG_PERSON_LEVELS; n++)
				if (part->levels[n] < 0.0f || part->levels[n] > 1.0f)
					good = _lrg_terrain_rd_fail (rd, p, "shares are between 0 and 1");
		}
		else
			good = _lrg_terrain_rd_fail (rd, p, "unknown key");
	}
	if (good && part->headwear != NULL)
	{
		if (part->mesh != NULL || part->groom != NULL)
			good = _lrg_terrain_rd_fail (rd, path, "what is worn has a mesh of its own");
		else
			dress (part);
	}
	if (good && (part->name == NULL || (part->mesh == NULL) == (part->groom == NULL)))
		good = _lrg_terrain_rd_fail (rd, path, "a part needs a name and either a mesh, a groom or something to wear");
	if (good && (part->groom != NULL || part->headwear != NULL))
	{
		good = FALSE;
		for (i = 0; part->on != NULL && i < self->parts->len; i++)
		{
			const Part *other = (const Part *) g_ptr_array_index (self->parts, i);

			good = good || (other->mesh != NULL && g_str_equal (other->name, part->on));
		}
		if (!good)
			_lrg_terrain_rd_fail (rd, path, "a groom, and what is worn, needs the name of a part with a mesh before it (on)");
	}
	if (!good)
	{
		part_free (part);
		return NULL;
	}
	return part;
}

static LrgPerson *
load_text (const gchar  *data,
           gssize        length,
           const gchar  *source,
           const gchar  *directory,
           GError      **error)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	g_autoptr(LrgPerson)  self = (LrgPerson *) g_object_new (LRG_TYPE_PERSON, NULL);
	g_autoptr(GError)     local = NULL;
	TerrainReader         rd;
	YamlMapping          *map;
	YamlSequence         *list;
	YamlNode             *parts = NULL;
	guint                 i;

	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID, "%s: %s", source, local->message);
		return NULL;
	}
	self->directory = g_strdup (directory);
	rd.source = source;
	rd.domain = LRG_MESH_DATA_ERROR;
	rd.code = LRG_MESH_DATA_ERROR_INVALID;
	rd.error = error;
	if (!_lrg_terrain_rd_mapping (&rd, yaml_parser_get_root (parser), "/", &map))
		return NULL;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *member = yaml_mapping_get_value (map, i);
		g_autofree gchar *p = g_strdup_printf ("/%s", key);
		guint             version;
		gboolean          good = TRUE;

		if (g_str_equal (key, "version"))
			good = _lrg_terrain_rd_uint (&rd, member, p, 1, LRG_PERSON_FORMAT_VERSION, &version);
		else if (g_str_equal (key, "name"))
			good = read_text (&rd, member, p, &self->name);
		else if (g_str_equal (key, "motion"))
			good = read_file_name (self, &rd, member, p, &self->motion);
		else if (g_str_equal (key, "rig"))
		{
			g_autofree gchar *path = NULL;

			good = read_file_name (self, &rd, member, p, &path);
			if (good)
			{
				g_clear_object (&self->rig);
				g_clear_pointer (&self->rig_text, g_bytes_unref);
				self->rig = _lrg_rig_load (path, &self->rig_text, error);
				if (self->rig == NULL)
					return NULL;
			}
		}
		else if (g_str_equal (key, "parts"))
			parts = member;
		else
			good = _lrg_terrain_rd_fail (&rd, p, "unknown key");
		if (!good)
			return NULL;
	}
	if (self->rig == NULL || parts == NULL)
	{
		_lrg_terrain_rd_fail (&rd, self->rig == NULL ? "/rig" : "/parts", "missing");
		return NULL;
	}
	if (!_lrg_terrain_rd_sequence (&rd, parts, "/parts", &list))
		return NULL;
	for (i = 0; i < yaml_sequence_get_length (list); i++)
	{
		g_autofree gchar *p = g_strdup_printf ("/parts[%u]", i);
		Part             *part = read_part (self, &rd, yaml_sequence_get_element (list, i), p);

		if (part == NULL)
			return NULL;
		g_ptr_array_add (self->parts, part);
	}
	return (LrgPerson *) g_steal_pointer (&self);
}

LrgPerson *
lrg_person_new_from_data (const gchar  *data,
                          gssize        length,
                          const gchar  *directory,
                          GError      **error)
{
	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return load_text (data, length, "<data>", directory, error);
}

LrgPerson *
lrg_person_new_from_file (const gchar  *path,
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

/* ==========================================================================
 * Making
 * ========================================================================== */

static void
place (const Part  *part,
       LrgMeshData *mesh)
{
	gfloat q[4], m[16] = { 0.0f };
	guint  i, k;

	quat_from_turn (part->turn, q);
	for (i = 0; i < 3; i++)
	{
		gfloat axis[3] = { 0.0f, 0.0f, 0.0f };

		axis[i] = part->scale[i];
		quat_rotate (q, axis, axis);
		for (k = 0; k < 3; k++)
			m[i * 4 + k] = axis[k];
		m[12 + i] = part->at[i];
	}
	m[15] = 1.0f;
	lrg_mesh_data_transform (mesh, m);
}

/* Vertex colours times that of the part. */
static void
paint (const Part  *part,
       LrgMeshData *mesh)
{
	const gfloat  screen[4] = { part->color[0], part->color[1], part->color[2], 1.0f };
	gfloat        linear[4], *colors;
	gsize         i, n = lrg_mesh_data_get_n_vertices (mesh);

	if (part->color[0] == 1.0f && part->color[1] == 1.0f && part->color[2] == 1.0f)
		return;
	lrg_mesh_data_color_from_srgb (screen, linear);
	if (!lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_COLOR))
		lrg_mesh_data_fill_color (mesh, 1.0f, 1.0f, 1.0f, 1.0f);
	colors = lrg_mesh_data_edit_colors (mesh);
	for (i = 0; i < n; i++)
	{
		colors[4 * i] *= linear[0];
		colors[4 * i + 1] *= linear[1];
		colors[4 * i + 2] *= linear[2];
	}
}

/* Both slopes added up: the fine relief on top of the coarse. */
static void
add_normals (GrlImage *onto,
             GrlImage *fine)
{
	Image *a = (Image *) grl_image_get_handle (onto);
	Image *b = (Image *) grl_image_get_handle (fine);
	gsize  n, i;

	if (a->width != b->width || a->height != b->height || a->format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 ||
	    b->format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8)
		return;
	n = (gsize) a->width * (gsize) a->height;
	for (i = 0; i < n; i++)
	{
		guint8       *p = (guint8 *) a->data + 4 * i;
		const guint8 *q = (const guint8 *) b->data + 4 * i;
		gfloat        u[3], v[3], len;
		guint         k;

		for (k = 0; k < 3; k++)
		{
			u[k] = (gfloat) p[k] / 127.5f - 1.0f;
			v[k] = (gfloat) q[k] / 127.5f - 1.0f;
		}
		u[0] = u[0] * v[2] + v[0] * u[2];
		u[1] = u[1] * v[2] + v[1] * u[2];
		u[2] = u[2] * v[2];
		len = sqrtf (u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
		for (k = 0; k < 3; k++)
			p[k] = (guint8) CLAMP ((u[k] / MAX (len, 1e-6f) + 1.0f) * 127.5f + 0.5f, 0.0f, 255.0f);
	}
}

/* Where the colours of a shape are kept when a picture has them. */
#define PAINT_LAYER "paint"

/* The colour, relief and roughness of the texture for the uvs of @mesh.
 * The colours of the shape are in the vertices, and are painted over. */
static gboolean
bake_texture (Part         *part,
              LrgMeshData  *mesh,
              GError      **error)
{
	static const LrgProceduralChannel channels[3] = {
		LRG_PROCEDURAL_CHANNEL_COLOR, LRG_PROCEDURAL_CHANNEL_NORMAL, LRG_PROCEDURAL_CHANNEL_ORM
	};
	g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new_from_file (part->texture, error);
	guint                           i, size;

	if (texture == NULL)
		return FALSE;
	for (i = 0; i < 3; i++)
	{
		if (channels[i] == LRG_PROCEDURAL_CHANNEL_NORMAL && !lrg_procedural_texture_uses_height (texture))
			continue;
		/* roughness has no fine lines */
		size = channels[i] == LRG_PROCEDURAL_CHANNEL_ORM ? MAX (part->texture_size / 2, 16) : part->texture_size;
		part->images[i] = lrg_procedural_texture_render_mesh_image (texture, mesh, channels[i], size, size, 4, error);
		if (part->images[i] == NULL)
			return FALSE;
	}
	/* the picture has them now; what grows there asks for them */
	if (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_COLOR))
	{
		gsize         n = 0;
		const gfloat *colors = lrg_mesh_data_get_colors (mesh, &n);

		(void) lrg_mesh_data_set_layer (mesh, PAINT_LAYER, 4, colors, n);
	}
	lrg_mesh_data_remove_attribute (mesh, LRG_MESH_ATTRIBUTE_COLOR);
	return TRUE;
}

static gboolean
bake_sculpt (Part         *part,
             LrgMeshData  *mesh,
             GError      **error)
{
	g_autoptr(LrgMeshData)  fine = lrg_mesh_recipe_load_mesh (part->sculpt, error);
	g_autoptr(LrgMeshBaker) baker = NULL;
	g_autoptr(GrlImage)     normals = NULL;

	if (fine == NULL)
		return FALSE;
	baker = lrg_mesh_baker_new (mesh, fine, error);
	if (baker == NULL)
		return FALSE;
	lrg_mesh_baker_set_size (baker, part->texture_size, part->texture_size);
	/* the shader takes green down the picture, like the textures */
	lrg_mesh_baker_set_flip_green (baker, TRUE);
	normals = lrg_mesh_baker_bake (baker, LRG_MESH_BAKE_NORMAL, error);
	if (normals == NULL)
		return FALSE;
	if (part->images[IMAGE_NORMAL] != NULL)
		add_normals (normals, part->images[IMAGE_NORMAL]);
	g_set_object (&part->images[IMAGE_NORMAL], normals);
	return TRUE;
}

/* A copy with a share of the triangles; the vertices keep what they have. */
static LrgMeshData *
make_level (const LrgMeshData  *mesh,
            gfloat              share,
            GError            **error)
{
	g_autoptr(LrgMeshData)     copy = lrg_mesh_data_copy (mesh);
	g_autoptr(LrgMeshSimplify) simplifier = NULL;
	g_autofree guint32        *fewer = NULL;
	const guint32             *indices;
	gsize                      n_indices = 0, n_fewer = 0;

	if (share >= 1.0f)
		return (LrgMeshData *) g_steal_pointer (&copy);
	simplifier = lrg_mesh_simplify_new ();
	lrg_mesh_simplify_set_target_ratio (simplifier, share);
	lrg_mesh_simplify_set_target_error (simplifier, 0.05f);
	indices = lrg_mesh_data_get_indices (copy, &n_indices);
	if (!lrg_mesh_simplify_indices (simplifier, indices, n_indices, lrg_mesh_data_get_positions (copy, NULL),
	                                (gsize) lrg_mesh_data_get_n_vertices (copy) * 3, 3, &fewer, &n_fewer, error))
		return NULL;
	if (n_fewer > 0 && lrg_mesh_data_set_indices (copy, fewer, n_fewer))
		lrg_mesh_data_remove_unused_vertices (copy);
	return (LrgMeshData *) g_steal_pointer (&copy);
}

/* another number whenever a part comes out differently */
#define PART_VERSION (3)

static const gchar *const image_lists[3][2] = {
	{ "color size", "color" }, { "normal size", "normal" }, { "orm size", "orm" }
};

/* All a part is made from; NULL when that is not known. */
static LrgAssetKey *
part_key (const Making *self,
          const Part   *part,
          guint         level)
{
	g_autoptr(LrgAssetKey) key = lrg_asset_key_new ("person", PART_VERSION);
	const gchar *const     files[3] = { part->mesh, part->texture, part->sculpt };
	guint                  i;

	/* parts without one keep the keys they had */
	if (part->headwear != NULL && part->headwear->strap_mesh != NULL && *part->headwear->strap_mesh != '\0' && !lrg_asset_key_add_file (key, part->headwear->strap_mesh))
		return NULL;

	for (i = 0; i < 3; i++)
	{
		lrg_asset_key_add_number (key, files[i] != NULL);
		if (files[i] != NULL && !lrg_asset_key_add_file (key, files[i]))
			return NULL;
	}
	/* the rig as it was read, whatever its file has by now */
	lrg_asset_key_add_data (key, g_bytes_get_data (self->rig_text, NULL), g_bytes_get_size (self->rig_text));
	lrg_asset_key_add_string (key, part->bones);
	lrg_asset_key_add_number (key, part->texture_size);
	lrg_asset_key_add_number (key, part->mirror);
	for (i = 0; i < 3; i++)
	{
		lrg_asset_key_add_number (key, part->at[i]);
		lrg_asset_key_add_number (key, part->turn[i]);
		lrg_asset_key_add_number (key, part->scale[i]);
		lrg_asset_key_add_number (key, part->color[i]);
		lrg_asset_key_add_number (key, part->levels[i]);
	}
	lrg_asset_key_add_number (key, _lrg_mesh_recipe_get_version ());
	lrg_asset_key_add_number (key, lrg_mesh_recipe_get_quality ());
	lrg_asset_key_add_number (key, level);
	return (LrgAssetKey *) g_steal_pointer (&key);
}

static guint
first_level (const Part *part)
{
	guint i;

	for (i = 0; i < LRG_PERSON_LEVELS - 1 && part->levels[i] <= 0.0f; i++)
		;
	return i;
}

static void
drop_made (Part *part)
{
	guint i;

	for (i = 0; i < LRG_PERSON_LEVELS; i++)
		g_clear_pointer (&part->shape[i], lrg_mesh_data_free);
	for (i = 0; i < G_N_ELEMENTS (part->images); i++)
		g_clear_object (&part->images[i]);
}

static void
clear_keys (LrgAssetKey **keys)
{
	guint level;

	for (level = 0; level < LRG_PERSON_LEVELS; level++)
		g_clear_pointer (&keys[level], lrg_asset_key_free);
}

/* A part as an earlier start made it: a mesh for each level, the pictures
 * with the first.  @keys gets what it is made from as the files are now. */
static gboolean
load_part (const Making  *self,
           Part          *part,
           LrgAssetKey  **keys)
{
	guint level, i;

	for (level = 0; level < LRG_PERSON_LEVELS; level++)
		keys[level] = part->levels[level] > 0.0f ? part_key (self, part, level) : NULL;

	for (level = 0; level < LRG_PERSON_LEVELS; level++)
	{
		g_autoptr(GBytes)     bytes = NULL;
		g_autoptr(GHashTable) lists = NULL;

		if (part->levels[level] <= 0.0f)
			continue;
		bytes = keys[level] != NULL ? lrg_asset_cache_load (lrg_asset_cache_get_default (), keys[level]) : NULL;
		if (bytes != NULL)
			part->shape[level] = _lrg_mesh_data_decode (bytes, NULL, &lists, NULL);
		if (part->shape[level] == NULL)
		{
			drop_made (part);
			return FALSE;
		}
		for (i = 0; level == first_level (part) && i < 3; i++)
		{
			const GArray *size = (const GArray *) g_hash_table_lookup (lists, image_lists[i][0]);
			const GArray *pixels = (const GArray *) g_hash_table_lookup (lists, image_lists[i][1]);
			guint32       n[2];

			if (size == NULL || size->len != 2 || pixels == NULL)
				continue;
			memcpy (n, size->data, sizeof n);
			if (n[0] == 0 || n[1] == 0 || n[0] > 8192 || n[1] > 8192 || pixels->len != n[0] * n[1])
			{
				drop_made (part);
				return FALSE;
			}
			part->images[i] = grl_image_new_from_pixels ((gint) n[0], (gint) n[1], GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
			                                             (const guint8 *) pixels->data);
		}
	}
	return TRUE;
}

/* @keys are those of load_part(), from before anything was read. */
static void
store_part (const Making  *self,
            const Part    *part,
            LrgAssetKey  **keys)
{
	LrgAssetCache *cache = lrg_asset_cache_get_default ();
	guint          level, i;

	if (!lrg_asset_cache_get_enabled (cache))
		return;
	for (i = 0; i < 3; i++)
		if (part->images[i] != NULL &&
		    ((const Image *) grl_image_get_handle (part->images[i]))->format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8)
			return;
	for (level = 0; level < LRG_PERSON_LEVELS; level++)
	{
		g_autoptr(LrgAssetKey) now = part->shape[level] != NULL ? part_key (self, part, level) : NULL;
		g_autofree gchar      *before = NULL;
		g_autofree gchar      *after = NULL;
		g_autoptr(GBytes)      made = NULL;
		LrgMeshNumbers         lists[6];
		guint32                size[3][2];
		guint                  n = 0;

		if (now == NULL || keys[level] == NULL)
			continue;
		/* a file that changed meanwhile: nobody knows which one was read */
		before = lrg_asset_key_to_string (keys[level]);
		after = lrg_asset_key_to_string (now);
		if (!g_str_equal (before, after))
			continue;
		for (i = 0; level == first_level (part) && i < 3; i++)
		{
			const Image *image = part->images[i] != NULL ? (const Image *) grl_image_get_handle (part->images[i]) : NULL;

			if (image == NULL)
				continue;
			size[i][0] = (guint32) image->width;
			size[i][1] = (guint32) image->height;
			lists[n].name = image_lists[i][0];
			lists[n].numbers = size[i];
			lists[n++].n = 2;
			lists[n].name = image_lists[i][1];
			lists[n].numbers = (const guint32 *) image->data;
			lists[n++].n = (gsize) size[i][0] * size[i][1];
		}
		made = _lrg_mesh_data_encode_plain (part->shape[level], lists, n);
		(void) lrg_asset_cache_store (cache, now, made);
	}
}

static gboolean
is_unwanted (const Making *self)
{
	return g_atomic_int_get (&self->unwanted) != 0;
}

/* FALSE without an error when nobody wants the part any more. */
static gboolean
build_mesh_part (const Making  *self,
                 Part          *part,
                 GError       **error)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_recipe_load_mesh (part->mesh, error);
	guint                  i;

	if (mesh == NULL || is_unwanted (self))
		return FALSE;
	if (part->headwear != NULL && !_lrg_headwear_add_strap (part->headwear, mesh, error))
		return FALSE;
	paint (part, mesh);
	if (part->texture != NULL || part->sculpt != NULL)
	{
		g_autoptr(LrgUvUnwrap) unwrap = NULL;

		if (!lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_UV))
		{
			unwrap = lrg_uv_unwrap_new ();
			lrg_uv_unwrap_set_resolution (unwrap, part->texture_size);
			lrg_uv_unwrap_set_padding (unwrap, 4);
			lrg_uv_unwrap_set_max_chart_angle (unwrap, 65.0f);
			if (!lrg_mesh_data_unwrap (mesh, unwrap, LRG_MESH_ATTRIBUTE_UV, error))
				return FALSE;
		}
		if (is_unwanted (self))
			return FALSE;
		if ((part->texture != NULL && !bake_texture (part, mesh, error)) ||
		    (part->sculpt != NULL && !bake_sculpt (part, mesh, error)))
			return FALSE;
	}
	/* pictures belong to the mesh where its file has it */
	place (part, mesh);
	if (part->mirror)
	{
		g_autoptr(LrgMeshData) other = lrg_mesh_data_copy (mesh);
		gfloat                 m[16] = { 1.0f, 0, 0, 0, 0, 1.0f, 0, 0, 0, 0, -1.0f, 0, 0, 0, 0, 1.0f };

		lrg_mesh_data_append (mesh, other, m);
	}
	if (is_unwanted (self) || !lrg_rig_bind (self->rig, mesh, part->bones, error))
		return FALSE;
	for (i = 0; i < LRG_PERSON_LEVELS; i++)
	{
		if (part->levels[i] <= 0.0f)
			continue;
		part->shape[i] = make_level (mesh, part->levels[i], error);
		if (part->shape[i] == NULL)
			return FALSE;
	}
	return TRUE;
}

/* A share of the cards, evenly over the head: a card cannot be simplified. */
static LrgMeshData *
thin_cards (const LrgMeshData *mesh,
            guint              triangles_per_card,
            gfloat             share)
{
	LrgMeshData         *copy = lrg_mesh_data_copy (mesh);
	const guint          n = lrg_mesh_data_get_n_triangles (mesh);
	g_autofree gboolean *drop = g_new0 (gboolean, MAX (n, 1));
	guint                i;

	if (share >= 1.0f)
		return copy;
	for (i = 0; i < n; i++)
	{
		const gfloat turn = (gfloat) (i / MAX (triangles_per_card, 1)) * 0.61803399f;

		drop[i] = turn - floorf (turn) >= share;
	}
	lrg_mesh_data_remove_triangles (copy, drop, n);
	lrg_mesh_data_remove_unused_vertices (copy);
	return copy;
}

/* The skin gets the colour of the roots where hair grows, so that no gap
 * between the strands shines.  It multiplies a baked picture. */
static gboolean
tint_skin (Part          *skin,
           LrgGroomCoat  *coat,
           GError       **error)
{
	LrgMeshData *mesh = skin->shape[0];
	guint        i;

	if (!lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_COLOR))
		lrg_mesh_data_fill_color (mesh, 1.0f, 1.0f, 1.0f, 1.0f);
	if (!_lrg_groom_coat_tint_skin_from (coat, mesh, 0.8f))
		return TRUE;
	for (i = 1; i < LRG_PERSON_LEVELS; i++)
	{
		if (skin->shape[i] == NULL)
			continue;
		lrg_mesh_data_free (skin->shape[i]);
		/* the finest is a share of the whole already */
		skin->shape[i] = make_level (mesh, skin->levels[i] / skin->levels[0], error);
		if (skin->shape[i] == NULL)
			return FALSE;
	}
	return TRUE;
}

/* All that hair of @head lies under, where it sits; NULL for nothing. */
static LrgMeshData *
worn_on (Making      *self,
         const gchar *head,
         gboolean    *out_tucks)
{
	LrgMeshData *all = NULL;
	guint        i;

	for (i = 0; i < self->parts->len; i++)
	{
		const Part *part = (const Part *) g_ptr_array_index (self->parts, i);

		if (part->headwear == NULL || !part->headwear->presses || g_strcmp0 (part->on, head) != 0 || part->shape[0] == NULL)
			continue;
		*out_tucks = *out_tucks || part->headwear->tucks;
		if (all == NULL)
			all = lrg_mesh_data_copy (part->shape[0]);
		else
			lrg_mesh_data_append (all, part->shape[0], NULL);
	}
	return all;
}

/* One part per layer: the first takes the place of @part, others follow. */
static gboolean
build_groom_part (Making  *self,
                  guint    index,
                  guint   *out_n,
                  GError **error)
{
	Part                   *part = (Part *) g_ptr_array_index (self->parts, index);
	g_autoptr(LrgGroomCoat) coat = NULL;
	g_autoptr(LrgMeshData)  painted = NULL;
	const gfloat           *paint_of;
	gsize                   n_paint = 0;
	Part                   *skin = NULL;
	guint                   i, k, l, n;
	gboolean                tucks = FALSE;

	*out_n = 1;
	for (i = 0; i < index; i++)
	{
		Part *other = (Part *) g_ptr_array_index (self->parts, i);

		if (other->mesh != NULL && g_str_equal (other->name, part->on))
			skin = other;
	}
	g_return_val_if_fail (skin != NULL, FALSE);
	if (skin->shape[0] == NULL)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING, "%s grows on \"%s\", which has no finest level",
		             part->name, part->on);
		return FALSE;
	}
	paint_of = lrg_mesh_data_get_layer (skin->shape[0], PAINT_LAYER, NULL, &n_paint);
	if (paint_of != NULL)
	{
		/* a coat takes the colours of the shape, which are in a picture now */
		painted = lrg_mesh_data_copy (skin->shape[0]);
		lrg_mesh_data_fill_color (painted, 1.0f, 1.0f, 1.0f, 1.0f);
		memcpy (lrg_mesh_data_edit_colors (painted), paint_of, n_paint * sizeof (gfloat));
	}
	coat = _lrg_groom_grow_file (part->groom, painted != NULL ? painted : skin->shape[0], error);
	if (coat == NULL)
		return FALSE;
	if (part->tint_skin && !tint_skin (skin, coat, error))
		return FALSE;
	{
		g_autoptr(LrgMeshData) worn = worn_on (self, part->on, &tucks);
		gfloat                 middle[3], length, width;

		if (worn != NULL && _lrg_hair_style_find_skull (skin->shape[0], middle, &length, &width, NULL))
		{
			GroomWorn    *seen = _lrg_groom_worn_new (worn, skin->shape[0], middle);
			LrgGroomCoat *pressed = _lrg_groom_coat_press (coat, seen, tucks);

			part->solid = _lrg_groom_worn_to_solid (seen);
			_lrg_groom_worn_free (seen);
			part->bare = g_steal_pointer (&coat);
			coat = pressed;
		}
	}
	n = lrg_groom_coat_get_n_layers (coat);
	for (l = 0; l < n; l++)
	{
		Part *layer = part;

		if (l > 0)
		{
			layer = part_new ();
			layer->name = g_strdup_printf ("%s/%s", part->name, lrg_groom_coat_get_layer_name (coat, l));
			layer->groom = g_strdup (part->groom);
			layer->on = g_strdup (part->on);
			layer->material = g_strdup (part->material);
			memcpy (layer->levels, part->levels, sizeof layer->levels);
			g_ptr_array_insert (self->parts, (gint) (index + l), layer);
		}
		layer->coat = g_object_ref (coat);
		if (l > 0 && part->bare != NULL)
		{
			layer->bare = g_object_ref (part->bare);
			layer->solid = lrg_mesh_data_copy (part->solid);
		}
		layer->coat_layer = l;
		for (k = 0; k < LRG_PERSON_LEVELS; k++)
		{
			g_autoptr(LrgMeshData) cards = NULL;

			if (layer->levels[k] <= 0.0f)
				continue;
			cards = lrg_groom_coat_layer_to_mesh (coat, l, LRG_GROOM_DETAIL_CARD);
			if (cards == NULL || lrg_mesh_data_is_empty (cards))
				continue;
			layer->shape[k] = thin_cards (cards, _lrg_groom_coat_get_card_triangles (coat, l), layer->levels[k]);
		}
	}
	*out_n = MAX (n, 1);
	return TRUE;
}

typedef struct
{
	const Making *making;
	GMutex        lock;
	GError       *error;      /* the first */
} Workshop;

static void
make_part (gpointer data,
           gpointer user_data)
{
	Part              *part = (Part *) data;
	Workshop          *shop = (Workshop *) user_data;
	LrgAssetKey       *keys[LRG_PERSON_LEVELS] = { NULL };
	const gint64       start = g_get_monotonic_time ();
	g_autoptr(GError)  error = NULL;

	if (is_unwanted (shop->making))
		return;
	part->stored = load_part (shop->making, part, keys);
	if (!part->stored && build_mesh_part (shop->making, part, &error))
		store_part (shop->making, part, keys);
	clear_keys (keys);
	if (error != NULL)
	{
		g_prefix_error (&error, "%s: ", part->name);
		g_mutex_lock (&shop->lock);
		if (shop->error == NULL)
			shop->error = (GError *) g_steal_pointer (&error);
		g_mutex_unlock (&shop->lock);
	}
	g_debug ("person: %s took %.2f s", part->name, (gdouble) (g_get_monotonic_time () - start) / 1e6);
}

/* Where each thing that is worn sits, and how large it is, by the head under it. */
static gboolean
fit_headwear (Making  *self,
              GError **error)
{
	guint i, k;

	for (i = 0; i < self->parts->len; i++)
	{
		Part       *part = (Part *) g_ptr_array_index (self->parts, i);
		const Part *head = NULL;
		gfloat      at[3], scale[3];

		if (part->headwear == NULL || part->is_fitted)
			continue;
		for (k = 0; k < i; k++)
		{
			const Part *other = (const Part *) g_ptr_array_index (self->parts, k);

			if (other->mesh != NULL && g_strcmp0 (other->name, part->on) == 0)
				head = other;
		}
		if (head == NULL || head->shape[0] == NULL || !_lrg_headwear_fit (part->headwear, head->shape[0], part->spare, part->turn, part->at, at, scale, error))
		{
			if (error != NULL && *error == NULL)
				g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING, "%s has no head to sit on", part->name);
			g_prefix_error (error, "%s: ", part->name);
			return FALSE;
		}
		for (k = 0; k < 3; k++)
		{
			part->at[k] = at[k];
			part->scale[k] *= scale[k];
		}
		part->is_fitted = TRUE;
	}
	return TRUE;
}

static gboolean
build (Making  *self,
       GError **error)
{
	Workshop     shop = { self, { 0 }, NULL };
	GThreadPool *pool;
	guint        i, n, round;

	/* what is made of shapes, side by side; what is worn when the heads are there */
	for (round = 0; round < 2; round++)
	{
		gboolean any = FALSE;

		for (i = 0; i < self->parts->len; i++)
		{
			const Part *part = (const Part *) g_ptr_array_index (self->parts, i);

			any = any || (part->headwear != NULL) == (round == 1);
		}
		if (!any)
			continue;
		if (round == 1 && !fit_headwear (self, error))
			return FALSE;
		g_mutex_init (&shop.lock);
		pool = g_thread_pool_new (make_part, &shop, (gint) CLAMP (g_get_num_processors () / 2, 1, 8), FALSE, NULL);
		for (i = 0; i < self->parts->len; i++)
		{
			Part *part = (Part *) g_ptr_array_index (self->parts, i);

			if (part->mesh != NULL && part->shape[0] == NULL && (part->headwear != NULL) == (round == 1))
				g_thread_pool_push (pool, part, NULL);
		}
		g_thread_pool_free (pool, FALSE, TRUE);
		g_mutex_clear (&shop.lock);
		if (shop.error != NULL)
		{
			g_propagate_error (error, shop.error);
			return FALSE;
		}
	}
	/* ... then what grows on it */
	for (i = 0; i < self->parts->len; i += n)
	{
		Part *part = (Part *) g_ptr_array_index (self->parts, i);

		n = 1;
		if (is_unwanted (self))
			return FALSE;
		if (part->groom != NULL && part->coat == NULL && !build_groom_part (self, i, &n, error))
		{
			g_prefix_error (error, "%s: ", part->name);
			return FALSE;
		}
	}
	return TRUE;
}

guint
_lrg_person_get_n_jobs (LrgPerson *self)
{
	guint i, n = 0;

	for (i = 0; i < self->parts->len; i++)
	{
		const Part *part = (const Part *) g_ptr_array_index (self->parts, i);

		/* what is worn has to wait for the head */
		n += part->mesh != NULL && part->headwear == NULL;
	}
	return n;
}

void
_lrg_person_prepare (const gchar *path,
                     guint        job)
{
	g_autoptr(LrgPerson) self = lrg_person_new_from_file (path, NULL);
	g_autofree gchar    *name = NULL;
	guint                i, n = 0;

	for (i = 0; self != NULL && i < self->parts->len; i++)
	{
		const Part *part = (const Part *) g_ptr_array_index (self->parts, i);

		if (part->mesh != NULL && part->headwear == NULL && n++ == job)
			name = g_strdup (part->name);
	}
	if (name == NULL)
		return;
	/* that part alone, with the hair on it */
	for (i = self->parts->len; i-- > 0;)
	{
		const Part *part = (const Part *) g_ptr_array_index (self->parts, i);

		if (g_strcmp0 (part->mesh != NULL ? part->name : part->on, name) != 0)
			g_ptr_array_remove_index (self->parts, i);
	}
	(void) lrg_person_build (self, NULL);
}

static gpointer
build_ahead (gpointer data)
{
	g_autoptr(Making) self = (Making *) data;
	const gboolean    good = build (self, &self->problem);

	g_atomic_int_set (&self->building, FALSE);
	return GINT_TO_POINTER (good);
}

void
_lrg_person_begin_build (LrgPerson *self)
{
	if (self->built || self->builder != NULL || self->problem != NULL)
		return;
	self->ahead = making_new (self);
	g_atomic_int_set (&self->ahead->building, TRUE);
	g_atomic_ref_count_inc (&self->ahead->ref_count);
	self->builder = g_thread_new ("person", build_ahead, self->ahead);
}

gboolean
_lrg_person_is_building (LrgPerson *self)
{
	return self->ahead != NULL && g_atomic_int_get (&self->ahead->building) != 0;
}

gboolean
lrg_person_build (LrgPerson  *self,
                  GError    **error)
{
	g_return_val_if_fail (LRG_IS_PERSON (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (self->builder != NULL)
	{
		self->built = GPOINTER_TO_INT (g_thread_join (self->builder)) != 0;
		self->builder = NULL;
		self->problem = (GError *) g_steal_pointer (&self->ahead->problem);
		g_clear_pointer (&self->ahead, making_unref);
	}
	/* half of a person is not gone on with: the answer stays the same */
	if (!self->built && self->problem == NULL)
	{
		g_autoptr(Making) making = making_new (self);

		self->built = build (making, &self->problem);
	}
	if (!self->built)
		g_propagate_error (error, g_error_copy (self->problem));
	return self->built;
}

/* ==========================================================================
 * Looking inside
 * ========================================================================== */

static Part *
get_part (LrgPerson *self,
          guint      part)
{
	return part < self->parts->len ? (Part *) g_ptr_array_index (self->parts, part) : NULL;
}

const gchar *
lrg_person_get_name (LrgPerson *self)
{
	g_return_val_if_fail (LRG_IS_PERSON (self), NULL);
	return self->name;
}

LrgRig *
lrg_person_get_rig (LrgPerson *self)
{
	g_return_val_if_fail (LRG_IS_PERSON (self), NULL);
	return self->rig;
}

const gchar *
lrg_person_get_motion_path (LrgPerson *self)
{
	g_return_val_if_fail (LRG_IS_PERSON (self), NULL);
	return self->motion;
}

guint
lrg_person_get_n_parts (LrgPerson *self)
{
	g_return_val_if_fail (LRG_IS_PERSON (self), 0);
	return self->parts->len;
}

const gchar *
lrg_person_get_part_name (LrgPerson *self,
                          guint      part)
{
	g_return_val_if_fail (LRG_IS_PERSON (self), NULL);
	return get_part (self, part) != NULL ? get_part (self, part)->name : NULL;
}

const LrgMeshData *
lrg_person_get_part_mesh (LrgPerson *self,
                          guint      part,
                          guint      level)
{
	g_return_val_if_fail (LRG_IS_PERSON (self), NULL);
	return get_part (self, part) != NULL && level < LRG_PERSON_LEVELS ? get_part (self, part)->shape[level] : NULL;
}

guint
lrg_person_get_n_triangles (LrgPerson *self,
                            guint      level)
{
	guint i, n = 0;

	g_return_val_if_fail (LRG_IS_PERSON (self), 0);

	for (i = 0; i < self->parts->len; i++)
	{
		const LrgMeshData *mesh = lrg_person_get_part_mesh (self, i, level);

		n += mesh != NULL ? lrg_mesh_data_get_n_triangles (mesh) : 0;
	}
	return n;
}

static void
give_image (LrgMaterial     *material,
            LrgMaterialSlot  slot,
            GrlImage        *image)
{
	g_autoptr(GrlTexture) texture = image != NULL ? grl_texture_new_from_image (image) : NULL;

	if (texture == NULL)
		return;
	grl_texture_gen_mipmaps (texture);
	grl_texture_set_filter (texture, GRL_TEXTURE_FILTER_ANISOTROPIC_8X);
	lrg_material_set_texture (material, slot, texture);
}

GrlImage *
_lrg_person_get_part_image (LrgPerson *self,
                            guint      part,
                            guint      which)
{
	Part *p = get_part (self, part);

	return p != NULL && which < G_N_ELEMENTS (p->images) ? p->images[which] : NULL;
}

LrgGroomCoat *
_lrg_person_get_part_coat (LrgPerson          *self,
                           guint               part,
                           guint              *out_layer,
                           const LrgMeshData **out_skin)
{
	const Part *p = get_part (self, part);
	guint       i;

	*out_skin = NULL;
	if (p == NULL || p->coat == NULL)
		return NULL;
	*out_layer = p->coat_layer;
	for (i = 0; i < part; i++)
	{
		const Part *other = get_part (self, i);

		if (other != NULL && other->mesh != NULL && g_strcmp0 (other->name, p->on) == 0)
			*out_skin = other->shape[0];
	}
	return p->coat;
}

LrgHeadwear *
lrg_person_get_part_headwear (LrgPerson *self,
                              guint      part)
{
	g_return_val_if_fail (LRG_IS_PERSON (self), NULL);
	return get_part (self, part) != NULL ? get_part (self, part)->headwear : NULL;
}

LrgGroomCoat *
_lrg_person_get_part_bare (LrgPerson          *self,
                           guint               part,
                           const LrgMeshData **out_solid)
{
	const Part *p = get_part (self, part);

	*out_solid = p != NULL ? p->solid : NULL;
	return p != NULL ? p->bare : NULL;
}

gboolean
_lrg_person_wear (LrgPerson    *self,
                  LrgHeadwear  *headwear,
                  gfloat        spare,
                  const gfloat *tilt,
                  const gfloat *place,
                  GError      **error)
{
	guint i, at = 0;
	Part *part;

	g_return_val_if_fail (!self->built && self->builder == NULL, FALSE);
	for (i = self->parts->len; i-- > 0;)
		if (((const Part *) g_ptr_array_index (self->parts, i))->headwear != NULL)
			g_ptr_array_remove_index (self->parts, i);
	if (headwear == NULL)
		return TRUE;
	for (i = 0; i < self->parts->len && at == 0; i++)
	{
		const Part *other = (const Part *) g_ptr_array_index (self->parts, i);

		if (other->mesh != NULL && g_strcmp0 (other->name, "head") == 0)
			at = i + 1;
	}
	if (at == 0)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING, "%s has no part called head", self->name != NULL ? self->name : "somebody");
		return FALSE;
	}
	part = part_new ();
	part->name = g_strdup ("headwear");
	part->on = g_strdup ("head");
	part->headwear = g_object_ref (headwear);
	part->spare = spare;
	memcpy (part->turn, tilt, sizeof part->turn);
	memcpy (part->at, place, sizeof part->at);
	dress (part);
	g_ptr_array_insert (self->parts, (gint) at, part);
	return TRUE;
}

LrgMaterial *
lrg_person_get_part_material (LrgPerson *self,
                              guint      part)
{
	Part *p;

	g_return_val_if_fail (LRG_IS_PERSON (self), NULL);

	p = get_part (self, part);
	if (p == NULL)
		return NULL;
	if (p->finished == NULL || (!p->on_card && IsWindowReady ()))
	{
		g_autoptr(LrgMaterial) material = NULL;
		g_autoptr(GError)      error = NULL;

		if (p->material != NULL)
		{
			material = lrg_material_new_from_file (p->material, NULL, &error);
			if (material == NULL)
				g_warning ("%s: %s", p->name, error->message);
			else
				lrg_material_load_textures (material, NULL);
		}
		if (material == NULL)
		{
			material = lrg_material_new ();
			if (p->headwear != NULL)
			{
				lrg_material_set_roughness (material, p->headwear->roughness);
				lrg_material_set_metallic (material, p->headwear->metallic);
			}
		}
		if (p->coat != NULL)
		{
			g_autoptr(LrgMaterial) cards = lrg_groom_coat_create_material (p->coat, p->coat_layer, LRG_GROOM_DETAIL_SIMPLE);
			g_autoptr(GrlImage)    strands = NULL;

			lrg_material_set_blend_mode (material, LRG_MATERIAL_BLEND_CUTOUT);
			lrg_material_set_alpha_cutoff (material, 0.35f);
			lrg_material_set_double_sided (material, TRUE);
			lrg_material_set_cull_mode (material, LRG_MATERIAL_CULL_NONE);
			if (p->material == NULL)
				lrg_material_set_roughness (material, lrg_material_get_roughness (cards));
			/* with mipmaps: strands finer than a pixel grow together instead
			 * of flickering */
			if (IsWindowReady ())
				strands = lrg_groom_coat_bake_texture (p->coat, p->coat_layer, 512, 128);
			give_image (material, LRG_MATERIAL_SLOT_ALBEDO, strands);
		}
		if (IsWindowReady ())
		{
			give_image (material, LRG_MATERIAL_SLOT_ALBEDO, p->images[IMAGE_COLOR]);
			give_image (material, LRG_MATERIAL_SLOT_NORMAL, p->images[IMAGE_NORMAL]);
			give_image (material, LRG_MATERIAL_SLOT_ORM, p->images[IMAGE_ORM]);
			p->on_card = self->built;
		}
		if (p->images[IMAGE_ORM] != NULL)
		{
			/* the picture multiplies them */
			lrg_material_set_roughness (material, 1.0f);
			lrg_material_set_metallic (material, 1.0f);
		}
		g_set_object (&p->finished, material);
	}
	return p->finished;
}

GrlModel *
lrg_person_create_model (LrgPerson  *self,
                         guint       level,
                         GArray    **out_parts,
                         GError    **error)
{
	g_autoptr(LrgMeshData) all = NULL;
	g_autoptr(GrlModel)    model = NULL;
	GArray                *parts;
	Model                 *handle;
	guint                  i;

	g_return_val_if_fail (LRG_IS_PERSON (self), NULL);
	g_return_val_if_fail (level < LRG_PERSON_LEVELS, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!lrg_person_build (self, error))
		return NULL;
	all = lrg_mesh_data_new ();
	for (i = 0; i < self->parts->len; i++)
	{
		const LrgMeshData      *mesh = lrg_person_get_part_mesh (self, i, level);
		g_autoptr(LrgMeshData)  copy = NULL;
		g_autofree gchar       *name = NULL;

		if (mesh == NULL || lrg_mesh_data_is_empty (mesh))
			continue;
		/* one submesh, in a slot that knows which part it is */
		copy = lrg_mesh_data_copy (mesh);
		lrg_mesh_data_clear_submeshes (copy);
		name = g_strdup_printf ("%u", i);
		lrg_mesh_data_set_material_slot_name (copy, 0, name);
		lrg_mesh_data_append (all, copy, NULL);
	}
	model = lrg_mesh_data_to_model (all, error);
	if (model == NULL)
		return NULL;
	handle = (Model *) grl_model_get_handle (model);
	parts = g_array_new (FALSE, FALSE, sizeof (guint));
	for (i = 0; i < (guint) handle->meshCount; i++)
	{
		const gchar *name = lrg_mesh_data_get_material_slot_name (all, (guint) handle->meshMaterial[i]);
		guint        part = name != NULL ? (guint) g_ascii_strtoull (name, NULL, 10) : 0;

		g_array_append_val (parts, part);
	}
	if (out_parts != NULL)
		*out_parts = parts;
	else
		g_array_unref (parts);
	return (GrlModel *) g_steal_pointer (&model);
}
