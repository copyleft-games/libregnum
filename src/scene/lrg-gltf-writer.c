/* lrg-gltf-writer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * glTF 2.0 / GLB writer, from the Khronos specification.
 *
 * A save builds everything in memory (a JSON tree and one binary buffer),
 * then writes it as a GLB or as separate files.  Nodes are numbered bones
 * first: readers that make names unique by numbering later duplicates then
 * leave the bone names alone, which clips and retargeting depend on.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <json-glib/json-glib.h>
#include <raylib.h>

#include "lrg-gltf-writer.h"
#include "lrg-export-files-private.h"
#include "../lrg-enums.h"
#include "../lrg-glib-compat-private.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "../ecs/lrg-component.h"
#include "../graphics/lrg-material.h"
#include "../groom/lrg-groom-component.h"
#include "../groom/lrg-groom-component-private.h"
#include "../lighting/lrg-trace-private.h"
#include "../scene/lrg-material3d.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"

#define GLB_MAGIC      (0x46546C67u)
#define GLB_CHUNK_JSON (0x4E4F534Au)
#define GLB_CHUNK_BIN  (0x004E4942u)

#define TYPE_U8        (5121)
#define TYPE_U16       (5123)
#define TYPE_U32       (5125)
#define TYPE_F32       (5126)

#define TARGET_NONE    (0)
#define TARGET_VERTEX  (34962)
#define TARGET_INDEX   (34963)

/* Morph deltas travel through splits as layers with these names. */
#define MORPH_POSITION_LAYER "\001morph-position-%u"
#define MORPH_NORMAL_LAYER   "\001morph-normal-%u"

/* Where a .gltf notes the checksum of a file written with it, in "extras". */
#define CHECKSUM_MEMBER "libregnumSha256"

/* A GByteArray holds less than 4 GiB, and so does a GLB. */
#define MAX_BINARY (G_GUINT64_CONSTANT (0xF0000000))

typedef struct
{
	gchar           *name;
	LrgMeshData     *mesh;
	GPtrArray       *materials;   /* LrgMaterial* or NULL, by slot */
	LrgMorphTargets *targets;
	gint             skeleton;
} WriterMesh;

typedef struct
{
	guint    mesh;
	gchar   *name;
	gboolean placed;
	gfloat   matrix[16];
} WriterInstance;

typedef struct
{
	LrgAnimationClip *clip;
	gint              skeleton;
} WriterClip;

typedef struct
{
	LrgMaterial *material;
	GrlImage    *images[LRG_MATERIAL_N_SLOTS];
} WriterImages;

struct _LrgGltfWriter
{
	GObject    parent_instance;

	GPtrArray *meshes;       /* WriterMesh* */
	GPtrArray *instances;    /* WriterInstance* */
	GPtrArray *skeletons;    /* LrgSkeleton* */
	GPtrArray *clips;        /* WriterClip* */
	GPtrArray *images;       /* WriterImages* */

	guint      max_vertices;
	gboolean   export_layers;
	gboolean   nearest;
	guint      n_skipped;
};

G_DEFINE_FINAL_TYPE (LrgGltfWriter, lrg_gltf_writer, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_MAX_VERTICES,
	PROP_EXPORT_LAYERS,
	PROP_NEAREST_FILTER,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* One file next to a .gltf, or an image inside a GLB. */
typedef struct
{
	gchar       *key;     /* what it was made from, for reuse */
	GrlImage    *source;  /* keeps the address in the key taken, nullable */
	gchar       *path;    /* the file it was read from, nullable */
	gboolean     verbatim;   /* @data is that file */
	GBytes      *data;
	const gchar *mime;
	gchar       *name;       /* next to a .gltf */
	gchar       *checksum;   /* when the writer made that file */
} OutImage;

typedef struct
{
	LrgGltfWriter *self;
	GByteArray    *bin;
	gboolean       overflow;
	gboolean       not_finite;       /* JSON has no such numbers */

	JsonArray     *views;
	JsonArray     *accessors;
	JsonArray     *nodes;
	JsonArray     *roots;
	JsonArray     *meshes;
	JsonArray     *skins;
	JsonArray     *materials;
	JsonArray     *animations;
	GPtrArray     *images;           /* OutImage* */
	GHashTable    *material_index;   /* LrgMaterial* -> index + 1 */
	GHashTable    *default_index;    /* slot name -> index + 1 */
	GHashTable    *extensions;       /* used extension names */

	GPtrArray     *bone_nodes;       /* per skeleton: GHashTable name -> node + 1 */
	GPtrArray     *bone_ranks;       /* per skeleton: GHashTable index -> rank + 1 */
	guint         *instance_nodes;
	guint         *instance_meshes;  /* index in @meshes */
	guint8        *sheared;          /* per instance: its shear is in the vertices */
	gchar         *bin_name;         /* next to a .gltf */
	gchar         *bin_checksum;
} Build;

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
writer_mesh_free (gpointer data)
{
	WriterMesh *m = (WriterMesh *) data;
	guint       i;

	g_free (m->name);
	lrg_mesh_data_free (m->mesh);
	for (i = 0; i < m->materials->len; i++)
		if (g_ptr_array_index (m->materials, i) != NULL)
			g_object_unref (g_ptr_array_index (m->materials, i));
	g_ptr_array_unref (m->materials);
	g_clear_object (&m->targets);
	g_free (m);
}

static void
writer_instance_free (gpointer data)
{
	WriterInstance *instance = (WriterInstance *) data;

	g_free (instance->name);
	g_free (instance);
}

static void
writer_clip_free (gpointer data)
{
	WriterClip *clip = (WriterClip *) data;

	g_object_unref (clip->clip);
	g_free (clip);
}

static void
writer_images_free (gpointer data)
{
	WriterImages *images = (WriterImages *) data;
	guint         i;

	g_object_unref (images->material);
	for (i = 0; i < LRG_MATERIAL_N_SLOTS; i++)
		g_clear_object (&images->images[i]);
	g_free (images);
}

static void
out_image_free (gpointer data)
{
	OutImage *image = (OutImage *) data;

	g_free (image->key);
	g_clear_object (&image->source);
	g_free (image->path);
	g_free (image->name);
	g_free (image->checksum);
	g_bytes_unref (image->data);
	g_free (image);
}

static void
lrg_gltf_writer_finalize (GObject *object)
{
	LrgGltfWriter *self = LRG_GLTF_WRITER (object);

	g_ptr_array_unref (self->meshes);
	g_ptr_array_unref (self->instances);
	g_ptr_array_unref (self->skeletons);
	g_ptr_array_unref (self->clips);
	g_ptr_array_unref (self->images);

	G_OBJECT_CLASS (lrg_gltf_writer_parent_class)->finalize (object);
}

static void
lrg_gltf_writer_get_property (GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	LrgGltfWriter *self = LRG_GLTF_WRITER (object);

	switch (prop_id)
	{
	case PROP_MAX_VERTICES:
		g_value_set_uint (value, self->max_vertices);
		break;
	case PROP_EXPORT_LAYERS:
		g_value_set_boolean (value, self->export_layers);
		break;
	case PROP_NEAREST_FILTER:
		g_value_set_boolean (value, self->nearest);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_gltf_writer_set_property (GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	LrgGltfWriter *self = LRG_GLTF_WRITER (object);

	switch (prop_id)
	{
	case PROP_MAX_VERTICES:
		lrg_gltf_writer_set_max_vertices (self, g_value_get_uint (value));
		break;
	case PROP_EXPORT_LAYERS:
		lrg_gltf_writer_set_export_layers (self, g_value_get_boolean (value));
		break;
	case PROP_NEAREST_FILTER:
		lrg_gltf_writer_set_nearest_filter (self, g_value_get_boolean (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_gltf_writer_class_init (LrgGltfWriterClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_gltf_writer_finalize;
	object_class->get_property = lrg_gltf_writer_get_property;
	object_class->set_property = lrg_gltf_writer_set_property;

	/**
	 * LrgGltfWriter:max-vertices:
	 *
	 * Most vertices per primitive, 0 for no limit.
	 *
	 * Since: 0.34
	 */
	properties[PROP_MAX_VERTICES] =
		g_param_spec_uint ("max-vertices", "Max vertices", "Most vertices per primitive",
		                   0, G_MAXUINT, LRG_MESH_DATA_MAX_CHUNK_VERTICES,
		                   G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgGltfWriter:export-layers:
	 *
	 * Whether named mesh layers are written as custom attributes.
	 *
	 * Since: 0.34
	 */
	properties[PROP_EXPORT_LAYERS] =
		g_param_spec_boolean ("export-layers", "Export layers", "Write named mesh layers",
		                      FALSE,
		                      G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgGltfWriter:nearest-filter:
	 *
	 * Whether textures are sampled without smoothing.
	 *
	 * Since: 0.34
	 */
	properties[PROP_NEAREST_FILTER] =
		g_param_spec_boolean ("nearest-filter", "Nearest filter", "Sample textures without smoothing",
		                      FALSE,
		                      G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_gltf_writer_init (LrgGltfWriter *self)
{
	self->meshes = g_ptr_array_new_with_free_func (writer_mesh_free);
	self->instances = g_ptr_array_new_with_free_func (writer_instance_free);
	self->skeletons = g_ptr_array_new_with_free_func (g_object_unref);
	self->clips = g_ptr_array_new_with_free_func (writer_clip_free);
	self->images = g_ptr_array_new_with_free_func (writer_images_free);
	self->max_vertices = LRG_MESH_DATA_MAX_CHUNK_VERTICES;
}

LrgGltfWriter *
lrg_gltf_writer_new (void)
{
	return g_object_new (LRG_TYPE_GLTF_WRITER, NULL);
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

void
lrg_gltf_writer_set_max_vertices (LrgGltfWriter *self,
                                  guint          max_vertices)
{
	g_return_if_fail (LRG_IS_GLTF_WRITER (self));
	g_return_if_fail (max_vertices == 0 || max_vertices >= 3);

	if (self->max_vertices == max_vertices)
		return;
	self->max_vertices = max_vertices;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_MAX_VERTICES]);
}

guint
lrg_gltf_writer_get_max_vertices (LrgGltfWriter *self)
{
	g_return_val_if_fail (LRG_IS_GLTF_WRITER (self), 0);

	return self->max_vertices;
}

void
lrg_gltf_writer_set_export_layers (LrgGltfWriter *self,
                                   gboolean       export_layers)
{
	g_return_if_fail (LRG_IS_GLTF_WRITER (self));

	export_layers = !!export_layers;
	if (self->export_layers == export_layers)
		return;
	self->export_layers = export_layers;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_EXPORT_LAYERS]);
}

gboolean
lrg_gltf_writer_get_export_layers (LrgGltfWriter *self)
{
	g_return_val_if_fail (LRG_IS_GLTF_WRITER (self), FALSE);

	return self->export_layers;
}

void
lrg_gltf_writer_set_nearest_filter (LrgGltfWriter *self,
                                    gboolean       nearest)
{
	g_return_if_fail (LRG_IS_GLTF_WRITER (self));

	nearest = !!nearest;
	if (self->nearest == nearest)
		return;
	self->nearest = nearest;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_NEAREST_FILTER]);
}

gboolean
lrg_gltf_writer_get_nearest_filter (LrgGltfWriter *self)
{
	g_return_val_if_fail (LRG_IS_GLTF_WRITER (self), FALSE);

	return self->nearest;
}

/* ==========================================================================
 * Content
 * ========================================================================== */

static void
add_instance (LrgGltfWriter *self,
              guint          mesh,
              gchar         *name,
              const gfloat  *matrix)
{
	WriterInstance *instance = g_new0 (WriterInstance, 1);

	instance->mesh = mesh;
	instance->name = name;
	instance->placed = matrix != NULL;
	if (matrix != NULL)
		memcpy (instance->matrix, matrix, sizeof instance->matrix);
	g_ptr_array_add (self->instances, instance);
}

guint
lrg_gltf_writer_add_mesh (LrgGltfWriter     *self,
                          const gchar       *name,
                          const LrgMeshData *mesh,
                          const gfloat      *matrix)
{
	WriterMesh *m;

	g_return_val_if_fail (LRG_IS_GLTF_WRITER (self), 0);
	g_return_val_if_fail (mesh != NULL, 0);

	m = g_new0 (WriterMesh, 1);
	m->name = name != NULL && *name != '\0' ? g_strdup (name)
	                                        : g_strdup_printf ("mesh_%u", self->meshes->len);
	m->mesh = lrg_mesh_data_copy (mesh);
	m->materials = g_ptr_array_new ();
	m->skeleton = -1;
	g_ptr_array_add (self->meshes, m);
	add_instance (self, self->meshes->len - 1, g_strdup (m->name), matrix);
	return self->meshes->len - 1;
}

void
lrg_gltf_writer_add_instance (LrgGltfWriter *self,
                              guint          mesh,
                              const gchar   *name,
                              const gfloat  *matrix)
{
	WriterMesh *m;

	g_return_if_fail (LRG_IS_GLTF_WRITER (self));
	g_return_if_fail (mesh < self->meshes->len);

	m = g_ptr_array_index (self->meshes, mesh);
	add_instance (self, mesh,
	              name != NULL && *name != '\0' ? g_strdup (name)
	              : g_strdup_printf ("%s_%u", m->name, self->instances->len),
	              matrix);
}

/* What a mesh renderer draws, without a window when it can. */
static LrgMeshData *
renderer_mesh (LrgMeshRendererComponent *renderer)
{
	const LrgMeshData *mesh = lrg_mesh_renderer_component_get_mesh_data (renderer);
	const gchar       *asset = lrg_mesh_renderer_component_get_mesh_asset (renderer);
	GrlModel          *model;

	if (mesh != NULL)
		return lrg_mesh_data_copy (mesh);
	model = lrg_mesh_renderer_component_get_model (renderer);
	if (model != NULL)
		return lrg_mesh_data_new_from_model (model, NULL);
	if (asset == NULL || *asset == '\0')
	{
		g_autoptr(LrgUvMesh) uv = NULL;
		LrgPrimitiveType     primitive = lrg_mesh_renderer_component_get_primitive (renderer);
		gfloat               params[4];

		_lrg_trace_primitive_params (renderer, primitive, params);
		uv = lrg_uv_mesh_new_primitive (primitive, params);
		return uv != NULL ? lrg_mesh_data_new_from_uv_mesh (uv) : NULL;
	}
	return NULL;
}

static guint
add_renderer (LrgGltfWriter            *self,
              LrgMeshRendererComponent *renderer,
              const gchar              *name,
              const gfloat             *matrix)
{
	g_autoptr(LrgMeshData) mesh = renderer_mesh (renderer);
	g_autoptr(LrgMaterial) other = NULL;
	GObject               *shown = lrg_mesh_renderer_component_get_effective_material (renderer);
	guint                  id;
	guint                  i;

	if (mesh == NULL || lrg_mesh_data_get_n_triangles (mesh) == 0)
		return 0;
	if (LRG_IS_MATERIAL (shown))
		other = LRG_MATERIAL (g_object_ref (shown));
	else if (LRG_IS_MATERIAL3D (shown))
		other = lrg_material3d_to_material (LRG_MATERIAL3D (shown));
	id = lrg_gltf_writer_add_mesh (self, name, mesh, matrix);
	for (i = 0; i < MAX (lrg_mesh_data_get_n_material_slots (mesh), 1); i++)
	{
		LrgMaterial *slot = lrg_mesh_renderer_component_get_slot_material (renderer, i);

		lrg_gltf_writer_set_material (self, id, i, slot != NULL ? slot : other);
	}
	return 1;
}

static guint
add_groom (LrgGltfWriter     *self,
           LrgGroomComponent *groom,
           LrgGroomDetail     detail,
           const gfloat      *matrix)
{
	LrgGroomCoat *coat = lrg_groom_component_get_coat (groom);
	guint         n = 0;
	guint         i;

	for (i = 0; coat != NULL && i < lrg_groom_coat_get_n_layers (coat); i++)
	{
		g_autoptr(LrgMaterial) material = NULL;
		g_autoptr(LrgMeshData) mesh = _lrg_groom_component_build_layer (groom, i, detail, &material);
		guint                  id;

		if (mesh == NULL || lrg_mesh_data_get_n_triangles (mesh) == 0)
			continue;
		/* uv2 is how the strands sway, which only the engine reads */
		lrg_mesh_data_remove_attribute (mesh, LRG_MESH_ATTRIBUTE_UV2);
		id = lrg_gltf_writer_add_mesh (self, lrg_groom_coat_get_layer_name (coat, i), mesh, matrix);
		lrg_gltf_writer_set_material (self, id, 0, material);
		if (detail == LRG_GROOM_DETAIL_CARD && material != NULL &&
		    lrg_material_get_texture_ref (material, LRG_MATERIAL_SLOT_ALBEDO) == NULL)
		{
			g_autoptr(GrlImage) image = lrg_groom_coat_bake_texture (coat, i, 512,
				lrg_groom_coat_get_layer_kind (coat, i) == LRG_GROOM_KIND_FEATHERS ? 256 : 128);

			if (image != NULL)
				lrg_gltf_writer_set_material_image (self, material, LRG_MATERIAL_SLOT_ALBEDO, image);
		}
		n++;
	}
	return n;
}

static guint
add_entity (LrgGltfWriter  *self,
            LrgEntity3D    *entity,
            LrgGroomDetail  detail,
            const gfloat   *to_root)
{
	g_autoptr(GPtrArray) components = NULL;
	gfloat               matrix[16];
	guint                n = 0;
	guint                i;

	if (!lrg_entity3d_get_active (entity) || !lrg_entity3d_get_visible (entity))
		return 0;
	lrg_entity3d_get_world_matrix (entity, matrix);
	lrg_math3d_multiply (to_root, matrix, matrix);
	components = lrg_entity3d_get_components (entity);
	for (i = 0; components != NULL && i < components->len; i++)
	{
		LrgComponent *component = g_ptr_array_index (components, i);

		if (!lrg_component_get_enabled (component))
			continue;
		if (LRG_IS_MESH_RENDERER_COMPONENT (component))
			n += add_renderer (self, LRG_MESH_RENDERER_COMPONENT (component), lrg_entity3d_get_name (entity),
			                   matrix);
		else if (LRG_IS_GROOM_COMPONENT (component))
			n += add_groom (self, LRG_GROOM_COMPONENT (component), detail, matrix);
	}
	for (i = 0; i < lrg_entity3d_get_n_children (entity); i++)
		n += add_entity (self, lrg_entity3d_get_child (entity, i), detail, to_root);
	return n;
}

guint
lrg_gltf_writer_add_entity (LrgGltfWriter  *self,
                            LrgEntity3D    *entity,
                            LrgGroomDetail  detail)
{
	gfloat matrix[16];
	gfloat to_root[16];

	g_return_val_if_fail (LRG_IS_GLTF_WRITER (self), 0);
	g_return_val_if_fail (LRG_IS_ENTITY3D (entity), 0);

	lrg_entity3d_get_world_matrix (entity, matrix);
	if (!lrg_math3d_invert (matrix, to_root))
		lrg_math3d_identity (to_root);
	return add_entity (self, entity, detail, to_root);
}

void
lrg_gltf_writer_set_material (LrgGltfWriter *self,
                              guint          mesh,
                              guint          slot,
                              LrgMaterial   *material)
{
	WriterMesh *m;
	gpointer   *entry;

	g_return_if_fail (LRG_IS_GLTF_WRITER (self));
	g_return_if_fail (mesh < self->meshes->len);
	g_return_if_fail (slot <= G_MAXUINT16);
	g_return_if_fail (material == NULL || LRG_IS_MATERIAL (material));

	m = g_ptr_array_index (self->meshes, mesh);
	if (m->materials->len <= slot)
		g_ptr_array_set_size (m->materials, slot + 1);
	entry = &g_ptr_array_index (m->materials, slot);
	if (material != NULL)
		g_object_ref (material);
	if (*entry != NULL)
		g_object_unref (*entry);
	*entry = material;
}

static WriterImages *
find_images (LrgGltfWriter *self,
             LrgMaterial   *material)
{
	guint i;

	for (i = 0; i < self->images->len; i++)
	{
		WriterImages *images = g_ptr_array_index (self->images, i);

		if (images->material == material)
			return images;
	}
	return NULL;
}

void
lrg_gltf_writer_set_material_image (LrgGltfWriter   *self,
                                    LrgMaterial     *material,
                                    LrgMaterialSlot  slot,
                                    GrlImage        *image)
{
	WriterImages *images;

	g_return_if_fail (LRG_IS_GLTF_WRITER (self));
	g_return_if_fail (LRG_IS_MATERIAL (material));
	g_return_if_fail ((guint) slot < LRG_MATERIAL_N_SLOTS);
	g_return_if_fail (image == NULL || GRL_IS_IMAGE (image));

	images = find_images (self, material);
	if (images == NULL)
	{
		images = g_new0 (WriterImages, 1);
		images->material = g_object_ref (material);
		g_ptr_array_add (self->images, images);
	}
	g_set_object (&images->images[slot], image);
}

guint
lrg_gltf_writer_add_skeleton (LrgGltfWriter *self,
                              LrgSkeleton   *skeleton)
{
	g_return_val_if_fail (LRG_IS_GLTF_WRITER (self), 0);
	g_return_val_if_fail (LRG_IS_SKELETON (skeleton), 0);

	g_ptr_array_add (self->skeletons, g_object_ref (skeleton));
	return self->skeletons->len - 1;
}

void
lrg_gltf_writer_set_mesh_skeleton (LrgGltfWriter *self,
                                   guint          mesh,
                                   gint           skeleton)
{
	g_return_if_fail (LRG_IS_GLTF_WRITER (self));
	g_return_if_fail (mesh < self->meshes->len);
	g_return_if_fail (skeleton >= -1 && skeleton < (gint) self->skeletons->len);

	((WriterMesh *) g_ptr_array_index (self->meshes, mesh))->skeleton = skeleton;
}

gboolean
lrg_gltf_writer_set_mesh_morph_targets (LrgGltfWriter   *self,
                                        guint            mesh,
                                        LrgMorphTargets *targets)
{
	WriterMesh *m;

	g_return_val_if_fail (LRG_IS_GLTF_WRITER (self), FALSE);
	g_return_val_if_fail (mesh < self->meshes->len, FALSE);
	g_return_val_if_fail (targets == NULL || LRG_IS_MORPH_TARGETS (targets), FALSE);

	m = g_ptr_array_index (self->meshes, mesh);
	if (targets != NULL &&
	    lrg_morph_targets_get_vertex_count (targets) != lrg_mesh_data_get_n_vertices (m->mesh))
		return FALSE;
	g_set_object (&m->targets, targets);
	return TRUE;
}

void
lrg_gltf_writer_add_clip (LrgGltfWriter    *self,
                          LrgAnimationClip *clip,
                          gint              skeleton)
{
	WriterClip *entry;

	g_return_if_fail (LRG_IS_GLTF_WRITER (self));
	g_return_if_fail (LRG_IS_ANIMATION_CLIP (clip));
	g_return_if_fail (skeleton >= -1 && skeleton < (gint) self->skeletons->len);

	entry = g_new0 (WriterClip, 1);
	entry->clip = g_object_ref (clip);
	entry->skeleton = skeleton;
	g_ptr_array_add (self->clips, entry);
}

guint
lrg_gltf_writer_get_n_skipped_tracks (LrgGltfWriter *self)
{
	g_return_val_if_fail (LRG_IS_GLTF_WRITER (self), 0);

	return self->n_skipped;
}

/* ==========================================================================
 * JSON and buffer helpers
 * ========================================================================== */

static void
set_name (JsonObject  *object,
          const gchar *name)
{
	if (name != NULL && *name != '\0')
	{
		g_autofree gchar *valid = g_utf8_make_valid (name, -1);

		json_object_set_string_member (object, "name", valid);
	}
}

static gdouble
number (Build   *b,
        gdouble  value)
{
	if (isfinite (value))
		return value;
	b->not_finite = TRUE;
	return 0.0;
}

static void
set_floats (Build        *b,
            JsonObject   *object,
            const gchar  *member,
            const gfloat *values,
            guint         n)
{
	JsonArray *array = json_array_sized_new (n);
	guint      i;

	for (i = 0; i < n; i++)
		json_array_add_double_element (array, number (b, values[i]));
	json_object_set_array_member (object, member, array);
}

/* Appends @size bytes, 4-byte aligned; returns where they start. */
static gsize
append_binary (Build         *b,
               gconstpointer  data,
               gsize          size)
{
	static const guint8 zero[4] = { 0, 0, 0, 0 };
	gsize               at = b->bin->len;

	if (b->overflow || (guint64) at + size + 4 > MAX_BINARY)
	{
		b->overflow = TRUE;
		return 0;
	}
	g_byte_array_append (b->bin, (const guint8 *) data, (guint) size);
	if (size % 4 != 0)
		g_byte_array_append (b->bin, zero, (guint) (4 - size % 4));
	return at;
}

static guint
add_view (Build         *b,
          gconstpointer  data,
          gsize          size,
          gint           target)
{
	JsonObject *view = json_object_new ();

	json_object_set_int_member (view, "buffer", 0);
	json_object_set_int_member (view, "byteOffset", (gint64) append_binary (b, data, size));
	json_object_set_int_member (view, "byteLength", (gint64) size);
	if (target != TARGET_NONE)
		json_object_set_int_member (view, "target", target);
	json_array_add_object_element (b->views, view);
	return json_array_get_length (b->views) - 1;
}

/*
 * add_accessor:
 * One accessor with a buffer view of its own.  @bounds is the number of
 * float components to give min and max for (0 for none).
 */
static guint
add_accessor (Build         *b,
              gconstpointer  data,
              gsize          element_size,
              gsize          count,
              gint           component,
              const gchar   *type,
              gboolean       normalized,
              gint           target,
              guint          bounds)
{
	JsonObject *accessor = json_object_new ();

	json_object_set_int_member (accessor, "bufferView",
	                            add_view (b, data, element_size * count, target));
	json_object_set_int_member (accessor, "componentType", component);
	if (normalized)
		json_object_set_boolean_member (accessor, "normalized", TRUE);
	json_object_set_int_member (accessor, "count", (gint64) count);
	json_object_set_string_member (accessor, "type", type);
	if (component == TYPE_F32)
	{
		const gfloat *values = (const gfloat *) data;
		gsize         n = element_size / sizeof (gfloat) * count;
		gsize         i;

		for (i = 0; i < n && isfinite (values[i]); i++)
			;
		if (i < n)
			b->not_finite = TRUE;
	}
	if (bounds > 0 && count > 0)
	{
		const gfloat *values = (const gfloat *) data;
		gfloat        lo[4];
		gfloat        hi[4];
		gsize         i;
		guint         c;

		for (c = 0; c < bounds && c < 4; c++)
			lo[c] = hi[c] = values[c];
		for (i = 1; i < count; i++)
			for (c = 0; c < bounds && c < 4; c++)
			{
				lo[c] = MIN (lo[c], values[i * bounds + c]);
				hi[c] = MAX (hi[c], values[i * bounds + c]);
			}
		set_floats (b, accessor, "min", lo, bounds);
		set_floats (b, accessor, "max", hi, bounds);
	}
	json_array_add_object_element (b->accessors, accessor);
	return json_array_get_length (b->accessors) - 1;
}

static const gchar *
float_type (guint components)
{
	static const gchar *const types[5] = { "SCALAR", "SCALAR", "VEC2", "VEC3", "VEC4" };

	return types[MIN (components, 4)];
}

static void
use_extension (Build       *b,
               JsonObject  *owner,
               const gchar *name,
               JsonObject  *value)
{
	JsonObject *extensions;

	if (json_object_has_member (owner, "extensions"))
		extensions = json_object_get_object_member (owner, "extensions");
	else
	{
		extensions = json_object_new ();
		json_object_set_object_member (owner, "extensions", extensions);
	}
	json_object_set_object_member (extensions, name, value);
	g_hash_table_add (b->extensions, (gpointer) name);
}

/* ==========================================================================
 * Images and materials
 * ========================================================================== */

/* the texture (index) of an image made before from @key, or -1 */
static gint
find_image (Build       *b,
            const gchar *key)
{
	guint i;

	for (i = 0; i < b->images->len; i++)
		if (g_strcmp0 (((OutImage *) g_ptr_array_index (b->images, i))->key, key) == 0)
			return (gint) i;
	return -1;
}

static gint
add_image_bytes (Build       *b,
                 const gchar *key,
                 GrlImage    *source,
                 GBytes      *data,
                 const gchar *mime)
{
	OutImage *out = g_new0 (OutImage, 1);

	out->key = g_strdup (key);
	out->source = source != NULL ? g_object_ref (source) : NULL;
	out->data = data;
	out->mime = mime;
	g_ptr_array_add (b->images, out);
	return (gint) b->images->len - 1;
}

static gint
add_image_png (Build        *b,
               const gchar  *key,
               GrlImage     *source,
               GrlImage     *image,
               GError      **error)
{
	guint8 *png;
	gsize   size = 0;

	png = grl_image_export_to_memory (image, ".png", &size);
	if (png == NULL || size == 0)
	{
		g_free (png);
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		             "Cannot encode the image '%s' as PNG", key);
		return -1;
	}
	return add_image_bytes (b, key, source, g_bytes_new_take (png, size), "image/png");
}

static GrlImage *
load_image (const gchar  *path,
            GError      **error)
{
	GrlImage *image = grl_image_new_from_file (path);

	if (image == NULL || !grl_image_is_valid (image))
	{
		g_clear_object (&image);
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
		             "Cannot read the texture '%s'", path);
	}
	return image;
}

/*
 * slot_source:
 * Finds where a slot's texture comes from: an image in memory, a file, or a
 * texture that exists only on the GPU (which the material keeps).  All stay
 * NULL for an empty slot.  Returns FALSE with an error for a reference that
 * leads nowhere.
 */
static gboolean
slot_source (Build            *b,
             LrgMaterial      *material,
             LrgMaterialSlot   slot,
             GrlImage        **out_image,
             gchar           **out_path,
             GrlTexture      **out_texture,
             GError          **error)
{
	WriterImages *images = find_images (b->self, material);
	const gchar  *ref;

	*out_image = NULL;
	*out_path = NULL;
	*out_texture = NULL;
	if (images != NULL && images->images[slot] != NULL)
	{
		*out_image = g_object_ref (images->images[slot]);
		return TRUE;
	}

	ref = lrg_material_get_texture_ref (material, slot);
	if (ref != NULL && *ref != '\0')
	{
		*out_path = lrg_material_resolve_reference (material, ref);
		if (*out_path == NULL)
		{
			const gchar *name = lrg_material_get_name (material);

			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
			             "The texture '%s' of material '%s' was not found",
			             ref, name != NULL ? name : "");
			return FALSE;
		}
		return TRUE;
	}

	if (IsWindowReady ())
		*out_texture = lrg_material_get_texture (material, slot);
	return TRUE;
}

/* What a source is known by, so that it is stored once. */
static gchar *
source_key (const gchar *prefix,
            GrlImage    *image,
            const gchar *path,
            GrlTexture  *texture)
{
	if (path != NULL)
		return g_strconcat (prefix, path, NULL);
	if (texture != NULL)
		return g_strdup_printf ("%stexture:%p", prefix, (gpointer) texture);
	return g_strdup_printf ("%simage:%p", prefix, (gpointer) image);
}

/*
 * slot_texture:
 * The texture index of a material slot, -1 when it is empty.  PNG and JPEG
 * files are taken over byte by byte; anything else becomes a PNG.
 */
static gboolean
slot_texture (Build            *b,
              LrgMaterial      *material,
              LrgMaterialSlot   slot,
              gint             *out_texture,
              GError          **error)
{
	g_autoptr(GrlImage) image = NULL;
	g_autofree gchar   *path = NULL;
	g_autofree gchar   *key = NULL;
	GrlTexture         *texture = NULL;
	OutImage           *out;

	*out_texture = -1;
	if (!slot_source (b, material, slot, &image, &path, &texture, error))
		return FALSE;
	if (image == NULL && path == NULL && texture == NULL)
		return TRUE;

	key = source_key ("", image, path, texture);
	*out_texture = find_image (b, key);
	if (*out_texture >= 0)
		return TRUE;
	if (texture != NULL)
		image = grl_texture_to_image (texture);
	if (path == NULL && image == NULL)
		return TRUE;      /* it cannot be read back */

	if (path != NULL)
	{
		g_autoptr(GError)  local = NULL;
		g_autofree gchar  *data = NULL;
		gsize              size = 0;

		if (!g_file_get_contents (path, &data, &size, &local))
		{
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
			             "Cannot read the texture '%s': %s", path, local->message);
			return FALSE;
		}
		if (size > 8 && memcmp (data, "\x89PNG\r\n\x1a\n", 8) == 0)
			*out_texture = add_image_bytes (b, key, NULL, g_bytes_new_take (g_steal_pointer (&data), size),
			                                "image/png");
		else if (size > 3 && memcmp (data, "\xff\xd8\xff", 3) == 0)
			*out_texture = add_image_bytes (b, key, NULL, g_bytes_new_take (g_steal_pointer (&data), size),
			                                "image/jpeg");
		else
		{
			image = load_image (path, error);
			if (image == NULL)
				return FALSE;
		}
	}
	if (*out_texture >= 0)
		((OutImage *) g_ptr_array_index (b->images, *out_texture))->verbatim = TRUE;
	else
		*out_texture = add_image_png (b, key, image, image, error);
	if (*out_texture < 0)
		return FALSE;
	out = (OutImage *) g_ptr_array_index (b->images, *out_texture);
	out->path = (gchar *) g_steal_pointer (&path);
	return TRUE;
}

/*
 * gloss_texture:
 * The engine's older metallic (red) and smoothness (alpha) map, as glTF's
 * roughness (green) and metallic (blue) map.
 */
static gboolean
gloss_texture (Build        *b,
               LrgMaterial  *material,
               gint         *out_texture,
               GError      **error)
{
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(GrlImage) converted = NULL;
	g_autofree gchar   *path = NULL;
	g_autofree gchar   *key = NULL;
	GrlTexture         *texture = NULL;
	guint8             *pixels;
	gsize               size = 0;
	gsize               i;

	*out_texture = -1;
	if (!slot_source (b, material, LRG_MATERIAL_SLOT_METALLIC_GLOSS, &image, &path, &texture, error))
		return FALSE;
	if (image == NULL && path == NULL && texture == NULL)
		return TRUE;
	key = source_key ("gloss:", image, path, texture);
	*out_texture = find_image (b, key);
	if (*out_texture >= 0)
		return TRUE;
	if (texture != NULL)
	{
		image = grl_texture_to_image (texture);
		if (image == NULL)
			return TRUE;      /* it cannot be read back */
	}
	else if (image == NULL)
		image = load_image (path, error);
	if (image == NULL)
		return FALSE;

	converted = grl_image_copy (image);
	pixels = grl_image_get_pixels (converted, &size);
	for (i = 0; pixels != NULL && i + 3 < size; i += 4)
	{
		pixels[i + 2] = pixels[i];
		pixels[i + 1] = (guint8) (255 - pixels[i + 3]);
		pixels[i] = 255;
		pixels[i + 3] = 255;
	}
	*out_texture = add_image_png (b, key, image, converted, error);
	return *out_texture >= 0;
}

static JsonObject *
texture_info (gint texture)
{
	JsonObject *info = json_object_new ();

	json_object_set_int_member (info, "index", texture);
	return info;
}

static void
to_linear3 (const gfloat *srgb,
            gfloat       *linear)
{
	gfloat in[4];
	gfloat out[4];

	in[0] = MAX (srgb[0], 0.0f);
	in[1] = MAX (srgb[1], 0.0f);
	in[2] = MAX (srgb[2], 0.0f);
	in[3] = 1.0f;
	lrg_mesh_data_color_from_srgb (in, out);
	linear[0] = out[0];
	linear[1] = out[1];
	linear[2] = out[2];
}

/* The index of @material in the file, -1 with an error. */
static gint
write_material (Build        *b,
                LrgMaterial  *material,
                const gchar  *fallback_name,
                GError      **error)
{
	JsonObject           *object;
	JsonObject           *pbr;
	const gchar          *name;
	gpointer              known;
	gint                  texture[LRG_MATERIAL_N_SLOTS];
	gint                  gloss = -1;
	gfloat                color[4];
	gfloat                emission[3];
	gfloat                strength;
	LrgMaterialBlendMode  blend;
	guint                 i;

	known = g_hash_table_lookup (b->material_index, material);
	if (known != NULL)
		return GPOINTER_TO_INT (known) - 1;

	for (i = 0; i < LRG_MATERIAL_N_SLOTS; i++)
	{
		texture[i] = -1;
		if (i == LRG_MATERIAL_SLOT_HEIGHT || i == LRG_MATERIAL_SLOT_METALLIC_GLOSS)
			continue;
		if (!slot_texture (b, material, (LrgMaterialSlot) i, &texture[i], error))
			return -1;
	}
	if (texture[LRG_MATERIAL_SLOT_ORM] < 0 && !gloss_texture (b, material, &gloss, error))
		return -1;

	object = json_object_new ();
	name = lrg_material_get_name (material);
	set_name (object, name != NULL && *name != '\0' ? name : fallback_name);

	pbr = json_object_new ();
	lrg_material_get_base_color (material, color);
	{
		gfloat linear[4];

		to_linear3 (color, linear);
		linear[3] = color[3];
		for (i = 0; i < 4; i++)
			linear[i] = CLAMP (linear[i], 0.0f, 1.0f);
		set_floats (b, pbr, "baseColorFactor", linear, 4);
	}
	if (texture[LRG_MATERIAL_SLOT_ALBEDO] >= 0)
		json_object_set_object_member (pbr, "baseColorTexture",
		                               texture_info (texture[LRG_MATERIAL_SLOT_ALBEDO]));
	/* the older map replaces the factors instead of scaling them */
	json_object_set_double_member (pbr, "metallicFactor",
	                               gloss >= 0 ? 1.0 : number (b, lrg_material_get_metallic (material)));
	json_object_set_double_member (pbr, "roughnessFactor",
	                               gloss >= 0 ? 1.0 : number (b, lrg_material_get_roughness (material)));
	if (texture[LRG_MATERIAL_SLOT_ORM] >= 0 || gloss >= 0)
		json_object_set_object_member (pbr, "metallicRoughnessTexture",
		                               texture_info (gloss >= 0 ? gloss : texture[LRG_MATERIAL_SLOT_ORM]));
	json_object_set_object_member (object, "pbrMetallicRoughness", pbr);

	if (texture[LRG_MATERIAL_SLOT_ORM] >= 0)
	{
		JsonObject *info = texture_info (texture[LRG_MATERIAL_SLOT_ORM]);

		json_object_set_double_member (info, "strength",
		                               number (b, lrg_material_get_occlusion_strength (material)));
		json_object_set_object_member (object, "occlusionTexture", info);
	}
	if (texture[LRG_MATERIAL_SLOT_NORMAL] >= 0)
	{
		JsonObject *info = texture_info (texture[LRG_MATERIAL_SLOT_NORMAL]);

		json_object_set_double_member (info, "scale", number (b, lrg_material_get_normal_scale (material)));
		json_object_set_object_member (object, "normalTexture", info);
	}

	/*
	 * The engine scales the display colour by the strength and makes the
	 * product linear, so the strength of the light is its 2.2 power.
	 */
	lrg_material_get_emission_color (material, color);
	to_linear3 (color, emission);
	strength = powf (MAX (lrg_material_get_emission_strength (material), 0.0f), 2.2f);
	if (strength <= 1.0f)
		for (i = 0; i < 3; i++)
			emission[i] *= strength;
	for (i = 0; i < 3; i++)
		emission[i] = CLAMP (emission[i], 0.0f, 1.0f);
	if (emission[0] > 0.0f || emission[1] > 0.0f || emission[2] > 0.0f)
	{
		set_floats (b, object, "emissiveFactor", emission, 3);
		if (texture[LRG_MATERIAL_SLOT_EMISSION] >= 0)
			json_object_set_object_member (object, "emissiveTexture",
			                               texture_info (texture[LRG_MATERIAL_SLOT_EMISSION]));
		if (strength > 1.0f)
		{
			JsonObject *extension = json_object_new ();

			json_object_set_double_member (extension, "emissiveStrength", number (b, strength));
			use_extension (b, object, "KHR_materials_emissive_strength", extension);
		}
	}

	blend = lrg_material_get_blend_mode (material);
	switch (blend)
	{
	case LRG_MATERIAL_BLEND_CUTOUT:
		json_object_set_string_member (object, "alphaMode", "MASK");
		json_object_set_double_member (object, "alphaCutoff",
		                               number (b, lrg_material_get_alpha_cutoff (material)));
		break;
	case LRG_MATERIAL_BLEND_ALPHA:
	case LRG_MATERIAL_BLEND_ADDITIVE:
	case LRG_MATERIAL_BLEND_MULTIPLY:
		json_object_set_string_member (object, "alphaMode", "BLEND");
		break;
	case LRG_MATERIAL_BLEND_OPAQUE:
	default:
		break;
	}
	if (blend == LRG_MATERIAL_BLEND_ADDITIVE || blend == LRG_MATERIAL_BLEND_MULTIPLY)
	{
		/* glTF has no such mode: leave a note for whoever reads it */
		JsonObject *extras = json_object_new ();

		json_object_set_string_member (extras, "blendMode",
		                               blend == LRG_MATERIAL_BLEND_ADDITIVE ? "additive" : "multiply");
		json_object_set_object_member (object, "extras", extras);
	}
	if (lrg_material_get_double_sided (material) ||
	    lrg_material_get_cull_mode (material) == LRG_MATERIAL_CULL_NONE)
		json_object_set_boolean_member (object, "doubleSided", TRUE);
	if (lrg_material_get_shading_model (material) == LRG_SHADING_MODEL_UNLIT)
		use_extension (b, object, "KHR_materials_unlit", json_object_new ());

	json_array_add_object_element (b->materials, object);
	i = json_array_get_length (b->materials);
	g_hash_table_insert (b->material_index, g_object_ref (material), GUINT_TO_POINTER (i));
	return (gint) i - 1;
}

/* The material of a slot nobody gave one: the engine's defaults. */
static gint
default_material (Build        *b,
                  const gchar  *slot_name,
                  GError      **error)
{
	g_autoptr(LrgMaterial) material = NULL;
	const gchar           *name = slot_name != NULL && *slot_name != '\0' ? slot_name : "default";
	gpointer               known = g_hash_table_lookup (b->default_index, name);
	gint                   index;

	if (known != NULL)
		return GPOINTER_TO_INT (known) - 1;
	material = lrg_material_new ();
	index = write_material (b, material, name, error);
	if (index >= 0)
		g_hash_table_insert (b->default_index, g_strdup (name), GINT_TO_POINTER (index + 1));
	return index;
}

/* ==========================================================================
 * Skeletons
 * ========================================================================== */

static void
write_pose (Build             *b,
            JsonObject        *node,
            const LrgBonePose *pose)
{
	gfloat t[3];
	gfloat r[4];
	gfloat q[4];
	gfloat s[3];

	t[0] = pose->position_x;
	t[1] = pose->position_y;
	t[2] = pose->position_z;
	r[0] = pose->rotation_x;
	r[1] = pose->rotation_y;
	r[2] = pose->rotation_z;
	r[3] = pose->rotation_w;
	s[0] = pose->scale_x;
	s[1] = pose->scale_y;
	s[2] = pose->scale_z;
	lrg_math3d_quat_normalize (r, q);
	set_floats (b, node, "translation", t, 3);
	set_floats (b, node, "rotation", q, 4);
	set_floats (b, node, "scale", s, 3);
}

static gint
compare_bones (gconstpointer a,
               gconstpointer b)
{
	LrgBone *bone_a = *(LrgBone *const *) a;
	LrgBone *bone_b = *(LrgBone *const *) b;

	return lrg_bone_get_index (bone_a) - lrg_bone_get_index (bone_b);
}

/* The bind pose of a bone in skeleton space, walking up its parents. */
static gboolean
bind_world_matrix (LrgSkeleton *skeleton,
                   LrgBone     *bone,
                   guint        n_bones,
                   gfloat      *out)
{
	guint steps;

	lrg_bone_pose_to_matrix (lrg_bone_get_bind_pose (bone), out);
	for (steps = 0; lrg_bone_get_parent_index (bone) >= 0; steps++)
	{
		gfloat parent[16];
		gfloat product[16];

		if (steps > n_bones)
			return FALSE;   /* a loop */
		bone = lrg_skeleton_get_bone (skeleton, lrg_bone_get_parent_index (bone));
		if (bone == NULL)
			break;
		lrg_bone_pose_to_matrix (lrg_bone_get_bind_pose (bone), parent);
		lrg_math3d_multiply (parent, out, product);
		memcpy (out, product, sizeof product);
	}
	return TRUE;
}

static gboolean
write_skeleton (Build        *b,
                guint         index,
                GError      **error)
{
	LrgSkeleton          *skeleton = g_ptr_array_index (b->self->skeletons, index);
	g_autoptr(GPtrArray)  bones = g_ptr_array_new ();
	g_autofree gfloat    *inverse = NULL;
	g_autofree gchar     *name = NULL;
	GHashTable           *by_name = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	GHashTable           *ranks = g_hash_table_new (g_direct_hash, g_direct_equal);
	GList                *l;
	JsonObject           *armature;
	JsonObject           *skin;
	JsonArray            *joints;
	JsonArray            *top;
	guint                 first;
	guint                 i;

	g_ptr_array_add (b->bone_nodes, by_name);
	g_ptr_array_add (b->bone_ranks, ranks);
	name = lrg_skeleton_get_name (skeleton) != NULL && *lrg_skeleton_get_name (skeleton) != '\0'
	       ? g_strdup (lrg_skeleton_get_name (skeleton)) : g_strdup_printf ("skeleton_%u", index);

	for (l = lrg_skeleton_get_bones (skeleton); l != NULL; l = l->next)
		g_ptr_array_add (bones, l->data);
	if (bones->len == 0)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		             "The skeleton '%s' has no bones", name);
		return FALSE;
	}
	g_ptr_array_sort (bones, compare_bones);

	first = json_array_get_length (b->nodes);
	inverse = g_new (gfloat, (gsize) bones->len * 16);
	joints = json_array_sized_new (bones->len);
	for (i = 0; i < bones->len; i++)
	{
		LrgBone      *bone = g_ptr_array_index (bones, i);
		const gchar  *bone_name = lrg_bone_get_name (bone);
		gint          bone_index = lrg_bone_get_index (bone);
		const gfloat *own = lrg_skeleton_get_inverse_bind_matrix (skeleton, bone_index);
		gfloat       *m = inverse + (gsize) i * 16;
		JsonObject   *node = json_object_new ();
		gfloat        world[16];

		if (g_hash_table_contains (ranks, GINT_TO_POINTER (bone_index)) ||
		    !bind_world_matrix (skeleton, bone, bones->len, world))
		{
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
			             "The skeleton '%s' has two bones %d or a loop of parents", name, bone_index);
			json_object_unref (node);
			json_array_unref (joints);
			return FALSE;
		}
		g_hash_table_insert (ranks, GINT_TO_POINTER (bone_index), GUINT_TO_POINTER (i + 1));
		if (bone_name != NULL && !g_hash_table_contains (by_name, bone_name))
			g_hash_table_insert (by_name, g_strdup (bone_name), GUINT_TO_POINTER (first + i + 1));
		set_name (node, bone_name);
		write_pose (b, node, lrg_bone_get_bind_pose (bone));
		json_array_add_object_element (b->nodes, node);
		json_array_add_int_element (joints, first + i);

		if (own != NULL)
			memcpy (m, own, 16 * sizeof (gfloat));
		else if (!lrg_math3d_invert (world, m))
			lrg_math3d_identity (m);
		m[3] = m[7] = m[11] = 0.0f;
		m[15] = 1.0f;
	}

	/* children lists, and one root over every bone without a parent */
	top = json_array_new ();
	for (i = 0; i < bones->len; i++)
	{
		gint     parent = lrg_bone_get_parent_index (g_ptr_array_index (bones, i));
		gpointer rank = parent >= 0 ? g_hash_table_lookup (ranks, GINT_TO_POINTER (parent)) : NULL;

		if (rank == NULL)
			json_array_add_int_element (top, first + i);
		else
		{
			JsonObject *node = json_array_get_object_element (b->nodes,
			                                                  first + GPOINTER_TO_UINT (rank) - 1);

			if (!json_object_has_member (node, "children"))
				json_object_set_array_member (node, "children", json_array_new ());
			json_array_add_int_element (json_object_get_array_member (node, "children"), first + i);
		}
	}
	armature = json_object_new ();
	set_name (armature, name);
	json_object_set_array_member (armature, "children", top);
	json_array_add_object_element (b->nodes, armature);
	json_array_add_int_element (b->roots, json_array_get_length (b->nodes) - 1);

	skin = json_object_new ();
	set_name (skin, name);
	json_object_set_int_member (skin, "inverseBindMatrices",
	                            add_accessor (b, inverse, 16 * sizeof (gfloat), bones->len, TYPE_F32,
	                                          "MAT4", FALSE, TARGET_NONE, 0));
	json_object_set_int_member (skin, "skeleton", json_array_get_length (b->nodes) - 1);
	json_object_set_array_member (skin, "joints", joints);
	json_array_add_object_element (b->skins, skin);
	return TRUE;
}

/* ==========================================================================
 * Meshes
 * ========================================================================== */

/* Unit normals; one that has no direction points up. */
static void
write_normals (Build        *b,
               JsonObject   *attributes,
               const gfloat *normals,
               guint         n)
{
	g_autofree gfloat *out = g_new (gfloat, (gsize) n * 3);
	guint              i;

	for (i = 0; i < n; i++)
	{
		const gfloat *v = normals + (gsize) i * 3;
		gfloat        length = sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);

		out[i * 3] = length > 1e-12f ? v[0] / length : 0.0f;
		out[i * 3 + 1] = length > 1e-12f ? v[1] / length : 1.0f;
		out[i * 3 + 2] = length > 1e-12f ? v[2] / length : 0.0f;
	}
	json_object_set_int_member (attributes, "NORMAL",
	                            add_accessor (b, out, 3 * sizeof (gfloat), n, TYPE_F32, "VEC3",
	                                          FALSE, TARGET_VERTEX, 0));
}

static void
write_tangents (Build        *b,
                JsonObject   *attributes,
                const gfloat *tangents,
                const gfloat *normals,
                guint         n)
{
	g_autofree gfloat *out = g_new (gfloat, (gsize) n * 4);
	guint              i;

	for (i = 0; i < n; i++)
	{
		const gfloat *v = tangents + (gsize) i * 4;
		gfloat        t[3];
		gfloat        length;

		t[0] = v[0];
		t[1] = v[1];
		t[2] = v[2];
		length = sqrtf (t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
		if (length <= 1e-12f)
		{
			/* no direction (a face without uv area): any across the normal */
			const gfloat *m = normals + (gsize) i * 3;

			if (fabsf (m[0]) < 0.9f)
			{
				t[0] = 0.0f;
				t[1] = m[2];
				t[2] = -m[1];
			}
			else
			{
				t[0] = -m[2];
				t[1] = 0.0f;
				t[2] = m[0];
			}
			length = sqrtf (t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
			if (length <= 1e-12f)
			{
				t[0] = length = 1.0f;
				t[1] = t[2] = 0.0f;
			}
		}
		out[i * 4] = t[0] / length;
		out[i * 4 + 1] = t[1] / length;
		out[i * 4 + 2] = t[2] / length;
		out[i * 4 + 3] = v[3] < 0.0f ? -1.0f : 1.0f;
	}
	json_object_set_int_member (attributes, "TANGENT",
	                            add_accessor (b, out, 4 * sizeof (gfloat), n, TYPE_F32, "VEC4",
	                                          FALSE, TARGET_VERTEX, 0));
}

/* Linear colours, as glTF defines them, in 16 bits. */
static void
write_colors (Build        *b,
              JsonObject   *attributes,
              const gfloat *colors,
              guint         n)
{
	g_autofree guint16 *out = g_new (guint16, (gsize) n * 4);
	gsize               i;

	for (i = 0; i < (gsize) n * 4; i++)
		out[i] = GUINT16_TO_LE ((guint16) (CLAMP (colors[i], 0.0f, 1.0f) * 65535.0f + 0.5f));
	json_object_set_int_member (attributes, "COLOR_0",
	                            add_accessor (b, out, 4 * sizeof (guint16), n, TYPE_U16, "VEC4",
	                                          TRUE, TARGET_VERTEX, 0));
}

/*
 * write_skin:
 * Joints as positions in the skin's joint list and weights that sum to 1.
 * glTF wants a joint at most once per vertex and unused entries zero.
 */
static gboolean
write_skin (Build          *b,
            JsonObject     *attributes,
            const gchar    *mesh_name,
            const guint16  *joints,
            const gfloat   *weights,
            guint           n,
            GHashTable     *ranks,
            GError        **error)
{
	g_autofree guint16 *out_joints = g_new0 (guint16, (gsize) n * 4);
	g_autofree gfloat  *out_weights = g_new0 (gfloat, (gsize) n * 4);
	guint               highest = 0;
	guint               i;
	guint               c;

	for (i = 0; i < n; i++)
	{
		guint16 *j = out_joints + (gsize) i * 4;
		gfloat  *w = out_weights + (gsize) i * 4;
		guint    used = 0;
		gfloat   sum = 0.0f;

		for (c = 0; c < 4; c++)
		{
			gfloat   weight = weights[(gsize) i * 4 + c];
			guint    joint = joints[(gsize) i * 4 + c];
			gpointer rank;
			guint    k;

			if (!(weight > 0.0f))
				continue;
			rank = g_hash_table_lookup (ranks, GUINT_TO_POINTER (joint));
			if (rank == NULL)
			{
				g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
				             "Vertices of mesh '%s' follow joint %u, which its skeleton does not have",
				             mesh_name, joint);
				return FALSE;
			}
			joint = GPOINTER_TO_UINT (rank) - 1;
			for (k = 0; k < used && j[k] != joint; k++)
				;
			if (k == used)
				j[used++] = (guint16) joint;
			w[k] += weight;
			sum += weight;
			highest = MAX (highest, joint);
		}
		if (used == 0)
			w[0] = sum = 1.0f;
		for (c = 0; c < 4; c++)
			w[c] /= sum;
	}

	if (highest <= 255)
	{
		g_autofree guint8 *bytes = g_new (guint8, (gsize) n * 4);
		gsize              k;

		for (k = 0; k < (gsize) n * 4; k++)
			bytes[k] = (guint8) out_joints[k];
		json_object_set_int_member (attributes, "JOINTS_0",
		                            add_accessor (b, bytes, 4, n, TYPE_U8, "VEC4", FALSE,
		                                          TARGET_VERTEX, 0));
	}
	else
		json_object_set_int_member (attributes, "JOINTS_0",
		                            add_accessor (b, out_joints, 8, n, TYPE_U16, "VEC4", FALSE,
		                                          TARGET_VERTEX, 0));
	json_object_set_int_member (attributes, "WEIGHTS_0",
	                            add_accessor (b, out_weights, 4 * sizeof (gfloat), n, TYPE_F32,
	                                          "VEC4", FALSE, TARGET_VERTEX, 0));
	return TRUE;
}

static void
write_layers (Build             *b,
              JsonObject        *attributes,
              const LrgMeshData *part)
{
	guint i;

	for (i = 0; i < lrg_mesh_data_get_n_layers (part); i++)
	{
		const gchar       *name = lrg_mesh_data_get_layer_name (part, i);
		g_autoptr(GString) attribute = g_string_new ("_");
		const gfloat      *values;
		const gchar       *p;
		guint              components = 0;
		gsize              n_floats = 0;
		gsize              length;
		guint              k;

		if (name == NULL || name[0] == '\001')
			continue;
		values = lrg_mesh_data_get_layer (part, name, &components, &n_floats);
		if (values == NULL || components == 0)
			continue;
		for (p = name; *p != '\0'; p++)
			g_string_append_c (attribute, g_ascii_isalnum (*p) ? g_ascii_toupper (*p) : '_');
		/* names that differ only in what an attribute cannot have */
		length = attribute->len;
		for (k = i; json_object_has_member (attributes, attribute->str); k++)
		{
			g_string_truncate (attribute, length);
			g_string_append_printf (attribute, "_%u", k);
		}
		json_object_set_int_member (attributes, attribute->str,
		                            add_accessor (b, values, components * sizeof (gfloat),
		                                          n_floats / components, TYPE_F32,
		                                          float_type (components), FALSE, TARGET_VERTEX, 0));
	}
}

static JsonArray *
write_targets (Build             *b,
               const LrgMeshData *part,
               LrgMorphTargets   *targets)
{
	JsonArray *array = json_array_new ();
	guint      t;

	for (t = 0; t < lrg_morph_targets_get_target_count (targets); t++)
	{
		g_autofree gchar *position = g_strdup_printf (MORPH_POSITION_LAYER, t);
		g_autofree gchar *normal = g_strdup_printf (MORPH_NORMAL_LAYER, t);
		JsonObject       *target = json_object_new ();
		const gfloat     *values;
		gsize             n = 0;

		values = lrg_mesh_data_get_layer (part, position, NULL, &n);
		if (values != NULL)
			json_object_set_int_member (target, "POSITION",
			                            add_accessor (b, values, 3 * sizeof (gfloat), n / 3, TYPE_F32,
			                                          "VEC3", FALSE, TARGET_VERTEX, 3));
		values = lrg_mesh_data_get_layer (part, normal, NULL, &n);
		if (values != NULL)
			json_object_set_int_member (target, "NORMAL",
			                            add_accessor (b, values, 3 * sizeof (gfloat), n / 3, TYPE_F32,
			                                          "VEC3", FALSE, TARGET_VERTEX, 0));
		json_array_add_object_element (array, target);
	}
	return array;
}

static JsonObject *
write_primitive (Build              *b,
                 WriterMesh         *m,
                 const LrgMeshData  *part,
                 GError            **error)
{
	JsonObject    *primitive = json_object_new ();
	JsonObject    *attributes = json_object_new ();
	const guint32 *indices;
	const gfloat  *normals = lrg_mesh_data_get_normals (part, NULL);
	const gfloat  *values;
	const gchar   *name = NULL;
	guint          n = lrg_mesh_data_get_n_vertices (part);
	guint          slot = 0;
	gsize          n_indices = 0;
	LrgMaterial   *material;
	gint           material_index;

	json_object_set_object_member (primitive, "attributes", attributes);
	json_object_set_int_member (attributes, "POSITION",
	                            add_accessor (b, lrg_mesh_data_get_positions (part, NULL),
	                                          3 * sizeof (gfloat), n, TYPE_F32, "VEC3", FALSE,
	                                          TARGET_VERTEX, 3));
	if (normals != NULL)
		write_normals (b, attributes, normals, n);
	values = lrg_mesh_data_get_tangents (part, NULL);
	if (values != NULL && normals != NULL)
		write_tangents (b, attributes, values, normals, n);
	values = lrg_mesh_data_get_uvs (part, NULL);
	if (values == NULL && lrg_mesh_data_has_attribute (part, LRG_MESH_ATTRIBUTE_UV2))
	{
		/* the sets are numbered without gaps: lightmap uvs stay the second */
		g_autofree gfloat *zero = g_new0 (gfloat, (gsize) n * 2);

		json_object_set_int_member (attributes, "TEXCOORD_0",
		                            add_accessor (b, zero, 2 * sizeof (gfloat), n, TYPE_F32, "VEC2",
		                                          FALSE, TARGET_VERTEX, 0));
	}
	if (values != NULL)
		json_object_set_int_member (attributes, "TEXCOORD_0",
		                            add_accessor (b, values, 2 * sizeof (gfloat), n, TYPE_F32, "VEC2",
		                                          FALSE, TARGET_VERTEX, 0));
	values = lrg_mesh_data_get_uv2 (part, NULL);
	if (values != NULL)
		json_object_set_int_member (attributes, "TEXCOORD_1",
		                            add_accessor (b, values, 2 * sizeof (gfloat), n, TYPE_F32, "VEC2",
		                                          FALSE, TARGET_VERTEX, 0));
	values = lrg_mesh_data_get_colors (part, NULL);
	if (values != NULL)
		write_colors (b, attributes, values, n);
	if (m->skeleton >= 0 &&
	    !write_skin (b, attributes, m->name, lrg_mesh_data_get_joints (part, NULL),
	                 lrg_mesh_data_get_weights (part, NULL), n,
	                 g_ptr_array_index (b->bone_ranks, m->skeleton), error))
	{
		json_object_unref (primitive);
		return NULL;
	}
	if (b->self->export_layers)
		write_layers (b, attributes, part);
	if (m->targets != NULL && lrg_morph_targets_get_target_count (m->targets) > 0)
		json_object_set_array_member (primitive, "targets", write_targets (b, part, m->targets));

	indices = lrg_mesh_data_get_indices (part, &n_indices);
	if (n <= LRG_MESH_DATA_MAX_CHUNK_VERTICES)
	{
		g_autofree guint16 *small = g_new (guint16, n_indices);
		gsize               i;

		for (i = 0; i < n_indices; i++)
			small[i] = GUINT16_TO_LE ((guint16) indices[i]);
		json_object_set_int_member (primitive, "indices",
		                            add_accessor (b, small, sizeof (guint16), n_indices, TYPE_U16,
		                                          "SCALAR", FALSE, TARGET_INDEX, 0));
	}
	else
		json_object_set_int_member (primitive, "indices",
		                            add_accessor (b, indices, sizeof (guint32), n_indices, TYPE_U32,
		                                          "SCALAR", FALSE, TARGET_INDEX, 0));

	lrg_mesh_data_get_submesh (part, 0, &name, &slot, NULL, NULL);
	material = slot < m->materials->len ? g_ptr_array_index (m->materials, slot) : NULL;
	if (material != NULL)
		material_index = write_material (b, material, lrg_mesh_data_get_material_slot_name (m->mesh, slot),
		                                 error);
	else
		material_index = default_material (b, lrg_mesh_data_get_material_slot_name (m->mesh, slot), error);
	if (material_index < 0)
	{
		json_object_unref (primitive);
		return NULL;
	}
	json_object_set_int_member (primitive, "material", material_index);
	if (name != NULL && *name != '\0')
	{
		/* primitives have no names of their own */
		JsonObject *extras = json_object_new ();

		set_name (extras, name);
		json_object_set_object_member (primitive, "extras", extras);
	}
	return primitive;
}

/*
 * bake_shear:
 * Puts a transform into the vertices of @mesh, and into the morph deltas
 * that travel with it.
 */
static void
bake_shear (LrgMeshData  *mesh,
            guint         n_targets,
            const gfloat *linear)
{
	g_autoptr(LrgMeshData) before = lrg_mesh_data_copy (mesh);
	const gfloat          *old = lrg_mesh_data_get_normals (before, NULL);
	const gfloat          *now;
	gsize                  size = (gsize) lrg_mesh_data_get_n_vertices (mesh) * 3;
	gsize                  k;
	guint                  t;

	lrg_mesh_data_transform (mesh, linear);
	now = lrg_mesh_data_get_normals (mesh, NULL);
	for (t = 0; t < n_targets; t++)
	{
		g_autofree gchar *position = g_strdup_printf (MORPH_POSITION_LAYER, t);
		g_autofree gchar *normal = g_strdup_printf (MORPH_NORMAL_LAYER, t);
		gfloat           *deltas = lrg_mesh_data_edit_layer (mesh, position);

		for (k = 0; deltas != NULL && k < size; k += 3)
		{
			gfloat in[3];

			memcpy (in, deltas + k, sizeof in);
			lrg_math3d_transform_direction (linear, in, deltas + k);
		}
		deltas = lrg_mesh_data_edit_layer (mesh, normal);
		if (deltas != NULL && old != NULL && now != NULL)
		{
			/* normals do not add up under a transform: turn the whole
			 * morphed ones, then take the difference again */
			g_autoptr(LrgMeshData) morphed = lrg_mesh_data_copy (before);
			gfloat                *sum = lrg_mesh_data_edit_normals (morphed);

			for (k = 0; k < size; k++)
				sum[k] += deltas[k];
			lrg_mesh_data_transform (morphed, linear);
			sum = lrg_mesh_data_edit_normals (morphed);
			for (k = 0; k < size; k++)
				deltas[k] = sum[k] - now[k];
		}
	}
}

/* @linear (nullable) is a transform to put into the vertices. */
static gboolean
write_mesh (Build        *b,
            WriterMesh   *m,
            const gfloat *linear,
            GError      **error)
{
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autoptr(GPtrArray)   parts = NULL;
	g_autoptr(GError)      local = NULL;
	JsonObject            *object;
	JsonArray             *primitives;
	guint                  n_targets = 0;
	guint                  i;

	if (lrg_mesh_data_get_n_triangles (m->mesh) == 0)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		             "The mesh '%s' has no triangles", m->name);
		return FALSE;
	}
	if (!lrg_mesh_data_validate (m->mesh, &local))
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		             "The mesh '%s' is not sound: %s", m->name, local->message);
		return FALSE;
	}
	if (m->skeleton >= 0 && (!lrg_mesh_data_has_attribute (m->mesh, LRG_MESH_ATTRIBUTE_JOINTS) ||
	                         !lrg_mesh_data_has_attribute (m->mesh, LRG_MESH_ATTRIBUTE_WEIGHTS)))
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
		             "The mesh '%s' has a skeleton but no joints and weights", m->name);
		return FALSE;
	}

	/* normals may split vertices: the morph deltas go along as layers */
	mesh = lrg_mesh_data_copy (m->mesh);
	if (m->targets != NULL)
		n_targets = lrg_morph_targets_get_target_count (m->targets);
	for (i = 0; i < n_targets; i++)
	{
		g_autofree gchar *position = g_strdup_printf (MORPH_POSITION_LAYER, i);
		g_autofree gchar *normal = g_strdup_printf (MORPH_NORMAL_LAYER, i);
		gsize             size = (gsize) lrg_mesh_data_get_n_vertices (mesh) * 3;

		lrg_mesh_data_set_layer (mesh, position, 3,
		                         lrg_morph_targets_get_position_deltas (m->targets, i), size);
		if (lrg_morph_targets_get_normal_deltas (m->targets, i) != NULL)
			lrg_mesh_data_set_layer (mesh, normal, 3,
			                         lrg_morph_targets_get_normal_deltas (m->targets, i), size);
	}
	if (!lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_NORMAL))
		lrg_mesh_data_compute_normals (mesh, lrg_mesh_data_get_smooth (mesh) ? 180.0f : 0.0f);
	if (linear != NULL)
	{
		bake_shear (mesh, n_targets, linear);
		if (!lrg_mesh_data_validate (mesh, &local))
		{
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
			             "The mesh '%s' is not sound where it is placed: %s", m->name, local->message);
			return FALSE;
		}
	}

	parts = lrg_mesh_data_split_chunks (mesh, b->self->max_vertices > 0 ? b->self->max_vertices
	                                                                   : G_MAXUINT32);
	object = json_object_new ();
	set_name (object, m->name);
	primitives = json_array_new ();
	json_object_set_array_member (object, "primitives", primitives);
	json_array_add_object_element (b->meshes, object);
	for (i = 0; i < parts->len && !b->overflow; i++)
	{
		JsonObject *primitive = write_primitive (b, m, g_ptr_array_index (parts, i), error);

		if (primitive == NULL)
			return FALSE;
		json_array_add_object_element (primitives, primitive);
	}
	if (n_targets > 0)
	{
		JsonObject *extras = json_object_new ();
		JsonArray  *names = json_array_new ();
		JsonArray  *weights = json_array_new ();

		for (i = 0; i < n_targets; i++)
		{
			const gchar      *name = lrg_morph_targets_get_target_name (m->targets, i);
			g_autofree gchar *valid = g_utf8_make_valid (name != NULL ? name : "", -1);

			json_array_add_string_element (names, valid);
			json_array_add_double_element (weights,
			                               number (b, lrg_morph_targets_get_default_weight (m->targets, i)));
		}
		json_object_set_array_member (object, "weights", weights);
		json_object_set_array_member (extras, "targetNames", names);
		json_object_set_object_member (object, "extras", extras);
	}
	return TRUE;
}

/* Splits a placement; FALSE when that does not give it back (a shear). */
static gboolean
split_placement (const gfloat *matrix,
                 gfloat       *location,
                 gfloat       *rotation,
                 gfloat       *scale)
{
	gfloat back[16];
	gfloat largest = 0.0f;
	guint  k;

	if (!lrg_math3d_decompose_quat (matrix, location, rotation, scale))
		return FALSE;
	lrg_math3d_compose_quat (location, rotation, scale, back);
	for (k = 0; k < 16; k++)
		largest = MAX (largest, fabsf (matrix[k]));
	for (k = 0; k < 16; k++)
		if (!(fabsf (back[k] - matrix[k]) <= 1e-5f * largest))
			return FALSE;
	return TRUE;
}

/*
 * write_meshes:
 * The meshes, by their number, then one more for every sheared instance:
 * glTF allows only matrices that are a translation, rotation and scale.  A
 * mesh all of whose instances are sheared is written as the first of them.
 */
static gboolean
write_meshes (Build   *b,
              GError **error)
{
	GPtrArray *instances = b->self->instances;
	guint      i;
	guint      k;

	b->instance_meshes = g_new0 (guint, instances->len + 1);
	b->sheared = g_new0 (guint8, instances->len + 1);
	for (k = 0; k < instances->len; k++)
	{
		const WriterInstance *instance = g_ptr_array_index (instances, k);
		const WriterMesh     *m = g_ptr_array_index (b->self->meshes, instance->mesh);
		gfloat                location[3];
		gfloat                rotation[4];
		gfloat                scale[3];

		b->instance_meshes[k] = instance->mesh;
		/* the skeleton places a skinned mesh */
		if (!instance->placed || m->skeleton >= 0)
			continue;
		for (i = 0; i < 16; i++)
			number (b, instance->matrix[i]);
		b->sheared[k] = !b->not_finite && !split_placement (instance->matrix, location, rotation, scale);
	}
	if (b->not_finite)
		return TRUE;      /* the caller makes that an error */
	for (i = 0; i < b->self->meshes->len; i++)
	{
		const WriterInstance *first = NULL;
		gfloat                linear[16];

		for (k = 0; k < instances->len; k++)
		{
			const WriterInstance *instance = g_ptr_array_index (instances, k);

			if (instance->mesh != i)
				continue;
			if (!b->sheared[k])
			{
				first = NULL;
				break;
			}
			if (first == NULL)
				first = instance;
		}
		if (first != NULL)
		{
			memcpy (linear, first->matrix, sizeof linear);
			linear[12] = linear[13] = linear[14] = 0.0f;
		}
		if (!write_mesh (b, g_ptr_array_index (b->self->meshes, i), first != NULL ? linear : NULL, error))
			return FALSE;
		for (k = 0; k < instances->len; k++)
			if (b->sheared[k] && ((const WriterInstance *) g_ptr_array_index (instances, k))->mesh == i &&
			    g_ptr_array_index (instances, k) != (gconstpointer) first)
				b->instance_meshes[k] = G_MAXUINT;
	}
	for (k = 0; k < instances->len; k++)
	{
		const WriterInstance *instance = g_ptr_array_index (instances, k);
		gfloat                linear[16];

		if (b->instance_meshes[k] != G_MAXUINT)
			continue;
		b->instance_meshes[k] = json_array_get_length (b->meshes);
		memcpy (linear, instance->matrix, sizeof linear);
		linear[12] = linear[13] = linear[14] = 0.0f;
		if (!write_mesh (b, g_ptr_array_index (b->self->meshes, instance->mesh), linear, error))
			return FALSE;
	}
	return TRUE;
}

static void
write_instances (Build *b)
{
	guint i;

	b->instance_nodes = g_new0 (guint, b->self->instances->len + 1);
	for (i = 0; i < b->self->instances->len; i++)
	{
		WriterInstance *instance = g_ptr_array_index (b->self->instances, i);
		WriterMesh     *m = g_ptr_array_index (b->self->meshes, instance->mesh);
		JsonObject     *node = json_object_new ();

		set_name (node, instance->name);
		json_object_set_int_member (node, "mesh", b->instance_meshes[i]);
		if (m->skeleton >= 0)
			json_object_set_int_member (node, "skin", m->skeleton);
		if (b->sheared[i])
			set_floats (b, node, "translation", instance->matrix + 12, 3);
		else if (instance->placed && m->skeleton < 0)
		{
			gfloat location[3];
			gfloat rotation[4];
			gfloat scale[3];
			gfloat unit[4];

			/* parts can be animated, a matrix cannot */
			split_placement (instance->matrix, location, rotation, scale);
			lrg_math3d_quat_normalize (rotation, unit);
			set_floats (b, node, "translation", location, 3);
			set_floats (b, node, "rotation", unit, 4);
			set_floats (b, node, "scale", scale, 3);
		}
		b->instance_nodes[i] = json_array_get_length (b->nodes);
		json_array_add_int_element (b->roots, b->instance_nodes[i]);
		json_array_add_object_element (b->nodes, node);
	}
}

/* ==========================================================================
 * Clips
 * ========================================================================== */

/*
 * add_sampler:
 * Writes keys as a sampler and connects it to @node.  Times are made
 * strictly increasing (a later key at the same time wins), as glTF
 * requires.  @hold > the last key repeats the last value there, so the
 * clip keeps its length; it is cleared once used.
 */
static void
add_sampler (Build                     *b,
             JsonArray                 *samplers,
             JsonArray                 *channels,
             guint                      node,
             const gchar               *path,
             LrgAnimationInterpolation  interpolation,
             const gfloat              *times,
             const gfloat              *values,
             guint                      n_keys,
             guint                      components,
             gfloat                    *hold)
{
	static const gchar *const names[3] = { "STEP", "LINEAR", "CUBICSPLINE" };
	g_autofree gfloat        *out_times = g_new (gfloat, (gsize) n_keys + 1);
	g_autofree gfloat        *out_values = NULL;
	gboolean                  cubic = interpolation == LRG_ANIMATION_INTERPOLATION_CUBIC_SPLINE;
	gsize                     per_key = (gsize) components * (cubic ? 3 : 1);
	JsonObject               *sampler;
	JsonObject               *channel;
	JsonObject               *target;
	guint                     n = 0;
	guint                     k;

	out_values = g_new (gfloat, ((gsize) n_keys + 1) * per_key);
	for (k = 0; k < n_keys; k++)
	{
		gfloat time = MAX (times[k], 0.0f);

		if (n > 0 && time < out_times[n - 1])
			continue;
		if (n > 0 && time == out_times[n - 1])
			n--;
		out_times[n] = time;
		memcpy (out_values + n * per_key, values + k * per_key, per_key * sizeof (gfloat));
		if (strcmp (path, "rotation") == 0)
		{
			gfloat *q = out_values + n * per_key + (cubic ? 4 : 0);
			gfloat  unit[4];

			lrg_math3d_quat_normalize (q, unit);
			memcpy (q, unit, sizeof unit);
		}
		n++;
	}
	if (n == 0)
		return;
	if (*hold > out_times[n - 1])
	{
		gfloat *last = out_values + (n - 1) * per_key;
		gfloat *extra = out_values + n * per_key;

		if (cubic)
			memset (last + 2 * components, 0, components * sizeof (gfloat));
		memcpy (extra, last, per_key * sizeof (gfloat));
		if (cubic)
			memset (extra, 0, components * sizeof (gfloat));
		out_times[n++] = *hold;
	}
	*hold = MAX (*hold > out_times[n - 1] ? *hold : 0.0f, 0.0f);

	/* glTF wants two keys at least for a spline; one stands still */
	if (cubic && n == 1)
	{
		memmove (out_values, out_values + components, components * sizeof (gfloat));
		interpolation = LRG_ANIMATION_INTERPOLATION_STEP;
		per_key = components;
	}

	sampler = json_object_new ();
	json_object_set_int_member (sampler, "input",
	                            add_accessor (b, out_times, sizeof (gfloat), n, TYPE_F32, "SCALAR",
	                                          FALSE, TARGET_NONE, 1));
	json_object_set_string_member (sampler, "interpolation",
	                               names[MIN ((guint) interpolation, 2)]);
	if (strcmp (path, "weights") == 0)
		json_object_set_int_member (sampler, "output",
		                            add_accessor (b, out_values, sizeof (gfloat), n * per_key, TYPE_F32,
		                                          "SCALAR", FALSE, TARGET_NONE, 0));
	else
		json_object_set_int_member (sampler, "output",
		                            add_accessor (b, out_values, components * sizeof (gfloat),
		                                          n * per_key / components, TYPE_F32,
		                                          float_type (components), FALSE, TARGET_NONE, 0));
	json_array_add_object_element (samplers, sampler);

	target = json_object_new ();
	json_object_set_int_member (target, "node", node);
	json_object_set_string_member (target, "path", path);
	channel = json_object_new ();
	json_object_set_int_member (channel, "sampler", json_array_get_length (samplers) - 1);
	json_object_set_object_member (channel, "target", target);
	json_array_add_object_element (channels, channel);
}

static gint
compare_keys (gconstpointer a,
              gconstpointer b,
              gpointer      user_data)
{
	const LrgAnimationKeyframe *ka = *(const LrgAnimationKeyframe *const *) a;
	const LrgAnimationKeyframe *kb = *(const LrgAnimationKeyframe *const *) b;

	return ka->time < kb->time ? -1 : ka->time > kb->time ? 1 : 0;
}

/*
 * write_keyframes:
 * A track of whole poses.  The engine moves and scales along Hermite
 * curves with the keys' tangents, which is glTF's cubic spline, and turns
 * along the shortest arc.
 */
static void
write_keyframes (Build            *b,
                 JsonArray        *samplers,
                 JsonArray        *channels,
                 guint             node,
                 LrgAnimationClip *clip,
                 guint             track,
                 gfloat           *hold)
{
	guint              n = lrg_animation_clip_get_keyframe_count (clip, track);
	g_autofree const LrgAnimationKeyframe **keys = g_new (const LrgAnimationKeyframe *, (gsize) n + 1);
	g_autofree gfloat *times = g_new (gfloat, (gsize) n + 1);
	g_autofree gfloat *moves = g_new0 (gfloat, ((gsize) n + 1) * 9);
	g_autofree gfloat *turns = g_new0 (gfloat, ((gsize) n + 1) * 4);
	g_autofree gfloat *scales = g_new0 (gfloat, ((gsize) n + 1) * 9);
	guint              i;

	if (n == 0)
		return;
	for (i = 0; i < n; i++)
		keys[i] = lrg_animation_clip_get_keyframe (clip, track, i);
	g_sort_array ((gpointer) keys, n, sizeof (gpointer), compare_keys, NULL);
	for (i = 0; i < n; i++)
	{
		const LrgAnimationKeyframe *key = keys[i];
		gfloat                     *m = moves + (gsize) i * 9;
		gfloat                     *r = turns + (gsize) i * 4;
		gfloat                     *s = scales + (gsize) i * 9;

		times[i] = key->time;
		m[0] = key->in_tangent_x;
		m[1] = key->in_tangent_y;
		m[2] = key->in_tangent_z;
		m[3] = key->pose.position_x;
		m[4] = key->pose.position_y;
		m[5] = key->pose.position_z;
		m[6] = key->out_tangent_x;
		m[7] = key->out_tangent_y;
		m[8] = key->out_tangent_z;
		r[0] = key->pose.rotation_x;
		r[1] = key->pose.rotation_y;
		r[2] = key->pose.rotation_z;
		r[3] = key->pose.rotation_w;
		s[0] = key->in_tangent_sx;
		s[1] = key->in_tangent_sy;
		s[2] = key->in_tangent_sz;
		s[3] = key->pose.scale_x;
		s[4] = key->pose.scale_y;
		s[5] = key->pose.scale_z;
		s[6] = key->out_tangent_sx;
		s[7] = key->out_tangent_sy;
		s[8] = key->out_tangent_sz;
	}
	add_sampler (b, samplers, channels, node, "translation", LRG_ANIMATION_INTERPOLATION_CUBIC_SPLINE,
	             times, moves, n, 3, hold);
	add_sampler (b, samplers, channels, node, "rotation", LRG_ANIMATION_INTERPOLATION_LINEAR,
	             times, turns, n, 4, hold);
	add_sampler (b, samplers, channels, node, "scale", LRG_ANIMATION_INTERPOLATION_CUBIC_SPLINE,
	             times, scales, n, 3, hold);
}

/* A track with a channel per component; the others rest in the base pose. */
static void
write_channels (Build            *b,
                JsonArray        *samplers,
                JsonArray        *channels,
                guint             node,
                LrgAnimationClip *clip,
                guint             track,
                gfloat           *hold)
{
	static const gchar *const paths[3] = { "translation", "rotation", "scale" };
	LrgBonePose               base;
	gboolean                  has_base;
	guint                     p;

	has_base = lrg_animation_clip_get_track_base_pose (clip, track, &base);
	for (p = 0; p < 3; p++)
	{
		LrgAnimationInterpolation  interpolation;
		const gfloat              *times;
		const gfloat              *values;
		guint                      n_keys;
		guint                      components = p == 1 ? 4 : 3;

		if (lrg_animation_clip_get_track_channel (clip, track, (LrgAnimationChannelPath) p,
		                                          &interpolation, &n_keys, &times, &values))
			add_sampler (b, samplers, channels, node, paths[p], interpolation, times, values, n_keys,
			             components, hold);
		else if (has_base)
		{
			const gfloat zero = 0.0f;
			gfloat       still[4];

			if (p == 0)
			{
				still[0] = base.position_x;
				still[1] = base.position_y;
				still[2] = base.position_z;
				still[3] = 0.0f;
			}
			else if (p == 1)
			{
				still[0] = base.rotation_x;
				still[1] = base.rotation_y;
				still[2] = base.rotation_z;
				still[3] = base.rotation_w;
			}
			else
			{
				still[0] = base.scale_x;
				still[1] = base.scale_y;
				still[2] = base.scale_z;
				still[3] = 0.0f;
			}
			{
				gfloat none = 0.0f;

				add_sampler (b, samplers, channels, node, paths[p], LRG_ANIMATION_INTERPOLATION_STEP,
				             &zero, still, 1, components, &none);
			}
		}
	}
}

/* The node a track of a clip moves, -1 for none. */
static gint
find_track_node (Build       *b,
                 gint         skeleton,
                 const gchar *name)
{
	guint i;

	if (name == NULL)
		return -1;
	if (skeleton >= 0)
	{
		gpointer node = g_hash_table_lookup (g_ptr_array_index (b->bone_nodes, skeleton), name);

		if (node != NULL)
			return GPOINTER_TO_INT (node) - 1;
	}
	for (i = 0; i < b->self->instances->len; i++)
	{
		WriterInstance *instance = g_ptr_array_index (b->self->instances, i);

		/* a track replaces the whole placement, but a shear is in the mesh */
		if (g_strcmp0 (instance->name, name) == 0 && !b->sheared[i])
			return (gint) b->instance_nodes[i];
	}
	return -1;
}

/* The mesh node whose @n_weights morph targets a weight channel drives. */
static gint
find_morph_node (Build       *b,
                 const gchar *name,
                 guint        n_weights)
{
	guint i;

	for (i = 0; i < b->self->instances->len; i++)
	{
		WriterInstance *instance = g_ptr_array_index (b->self->instances, i);
		WriterMesh     *m = g_ptr_array_index (b->self->meshes, instance->mesh);

		if (m->targets != NULL && g_strcmp0 (instance->name, name) == 0 &&
		    lrg_morph_targets_get_target_count (m->targets) == n_weights)
			return (gint) b->instance_nodes[i];
	}
	return -1;
}

static void
write_clip (Build      *b,
            WriterClip *entry)
{
	LrgAnimationClip     *clip = entry->clip;
	JsonObject           *animation = json_object_new ();
	JsonArray            *samplers = json_array_new ();
	JsonArray            *channels = json_array_new ();
	g_autoptr(GHashTable) seen = g_hash_table_new (g_direct_hash, g_direct_equal);
	g_autoptr(GHashTable) seen_weights = g_hash_table_new (g_direct_hash, g_direct_equal);
	gfloat                hold = lrg_animation_clip_get_duration (clip);
	guint                 i;

	for (i = 0; i < lrg_animation_clip_get_track_count (clip); i++)
	{
		gint node = find_track_node (b, entry->skeleton, lrg_animation_clip_get_track_bone_name (clip, i));

		/* a node may have only one channel per path */
		if (node < 0 || !g_hash_table_add (seen, GINT_TO_POINTER (node + 1)))
		{
			b->self->n_skipped++;
			continue;
		}
		if (lrg_animation_clip_track_has_channels (clip, i))
			write_channels (b, samplers, channels, (guint) node, clip, i, &hold);
		else
			write_keyframes (b, samplers, channels, (guint) node, clip, i, &hold);
	}
	for (i = 0; i < lrg_animation_clip_get_weights_channel_count (clip); i++)
	{
		LrgAnimationInterpolation  interpolation;
		const gfloat              *times;
		const gfloat              *values;
		guint                      n_keys;
		guint                      width = lrg_animation_clip_get_weights_channel_width (clip, i);
		gint                       node;

		node = find_morph_node (b, lrg_animation_clip_get_weights_channel_target (clip, i), width);
		if (node < 0 || !lrg_animation_clip_get_weights_channel_keys (clip, i, &interpolation, &n_keys,
		                                                              &times, &values) ||
		    !g_hash_table_add (seen_weights, GINT_TO_POINTER (node + 1)))
		{
			b->self->n_skipped++;
			continue;
		}
		add_sampler (b, samplers, channels, (guint) node, "weights", interpolation, times, values,
		             n_keys, width, &hold);
	}

	/* an animation must have a channel */
	if (json_array_get_length (channels) == 0)
	{
		json_array_unref (samplers);
		json_array_unref (channels);
		json_object_unref (animation);
		return;
	}
	set_name (animation, lrg_animation_clip_get_name (clip));
	json_object_set_array_member (animation, "samplers", samplers);
	json_object_set_array_member (animation, "channels", channels);
	json_array_add_object_element (b->animations, animation);
}

/* ==========================================================================
 * Building the file
 * ========================================================================== */

static void
build_clear (Build *b)
{
	g_byte_array_unref (b->bin);
	json_array_unref (b->views);
	json_array_unref (b->accessors);
	json_array_unref (b->nodes);
	json_array_unref (b->roots);
	json_array_unref (b->meshes);
	json_array_unref (b->skins);
	json_array_unref (b->materials);
	json_array_unref (b->animations);
	g_ptr_array_unref (b->images);
	g_hash_table_unref (b->material_index);
	g_hash_table_unref (b->default_index);
	g_hash_table_unref (b->extensions);
	g_ptr_array_unref (b->bone_nodes);
	g_ptr_array_unref (b->bone_ranks);
	g_free (b->instance_nodes);
	g_free (b->instance_meshes);
	g_free (b->sheared);
	g_free (b->bin_name);
	g_free (b->bin_checksum);
}

static void
build_init (Build         *b,
            LrgGltfWriter *self)
{
	memset (b, 0, sizeof *b);
	b->self = self;
	b->bin = g_byte_array_new ();
	b->views = json_array_new ();
	b->accessors = json_array_new ();
	b->nodes = json_array_new ();
	b->roots = json_array_new ();
	b->meshes = json_array_new ();
	b->skins = json_array_new ();
	b->materials = json_array_new ();
	b->animations = json_array_new ();
	b->images = g_ptr_array_new_with_free_func (out_image_free);
	b->material_index = g_hash_table_new_full (g_direct_hash, g_direct_equal, g_object_unref, NULL);
	b->default_index = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	b->extensions = g_hash_table_new (g_str_hash, g_str_equal);
	b->bone_nodes = g_ptr_array_new_with_free_func ((GDestroyNotify) g_hash_table_unref);
	b->bone_ranks = g_ptr_array_new_with_free_func ((GDestroyNotify) g_hash_table_unref);
}

static gboolean
build_content (Build   *b,
               GError **error)
{
	LrgGltfWriter *self = b->self;
	guint          i;

	self->n_skipped = 0;
	if (self->meshes->len == 0 && self->skeletons->len == 0)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		                     "There is nothing to write");
		return FALSE;
	}
	for (i = 0; i < self->skeletons->len; i++)
		if (!write_skeleton (b, i, error))
			return FALSE;
	if (!write_meshes (b, error))
		return FALSE;
	if (b->not_finite)
		return TRUE;      /* check_data() has the message */
	write_instances (b);
	for (i = 0; i < self->clips->len; i++)
		write_clip (b, g_ptr_array_index (self->clips, i));
	return TRUE;
}

static void
set_array (JsonObject  *root,
           const gchar *member,
           JsonArray   *array)
{
	if (json_array_get_length (array) > 0)
		json_object_set_array_member (root, member, json_array_ref (array));
}

/* Names a file next to a .gltf, and notes that the writer made it. */
static void
set_uri (JsonObject  *object,
         const gchar *name,
         const gchar *checksum)
{
	g_autofree gchar *uri = g_uri_escape_string (name, NULL, FALSE);

	json_object_set_string_member (object, "uri", uri);
	if (checksum != NULL)
	{
		JsonObject *extras = json_object_new ();

		json_object_set_string_member (extras, CHECKSUM_MEMBER, checksum);
		json_object_set_object_member (object, "extras", extras);
	}
}

/*
 * build_json:
 * The document.  @image_views are the buffer views of a GLB's images, %NULL
 * for a .gltf, whose buffer and images have names.
 */
static gchar *
build_json (Build       *b,
            const guint *image_views,
            gsize       *out_length)
{
	g_autoptr(JsonNode)      node = json_node_new (JSON_NODE_OBJECT);
	g_autoptr(JsonGenerator) generator = json_generator_new ();
	JsonObject              *root = json_object_new ();
	JsonObject              *asset = json_object_new ();
	JsonObject              *scene = json_object_new ();
	JsonArray               *array;
	guint                    i;

	json_node_take_object (node, root);
	json_object_set_string_member (asset, "version", "2.0");
	json_object_set_string_member (asset, "generator", "libregnum " LRG_VERSION_STRING);
	json_object_set_object_member (root, "asset", asset);
	if (g_hash_table_size (b->extensions) > 0)
	{
		g_autoptr(GList) names = g_list_sort (g_hash_table_get_keys (b->extensions),
		                                      (GCompareFunc) strcmp);
		GList           *l;

		array = json_array_new ();
		for (l = names; l != NULL; l = l->next)
			json_array_add_string_element (array, (const gchar *) l->data);
		json_object_set_array_member (root, "extensionsUsed", array);
	}

	json_object_set_int_member (root, "scene", 0);
	json_object_set_array_member (scene, "nodes", json_array_ref (b->roots));
	array = json_array_new ();
	json_array_add_object_element (array, scene);
	json_object_set_array_member (root, "scenes", array);
	set_array (root, "nodes", b->nodes);
	set_array (root, "meshes", b->meshes);
	set_array (root, "skins", b->skins);
	set_array (root, "animations", b->animations);
	set_array (root, "materials", b->materials);

	if (b->images->len > 0)
	{
		JsonArray  *images = json_array_new ();
		JsonArray  *textures = json_array_new ();
		JsonObject *sampler = json_object_new ();

		for (i = 0; i < b->images->len; i++)
		{
			OutImage   *out = g_ptr_array_index (b->images, i);
			JsonObject *image = json_object_new ();
			JsonObject *texture = json_object_new ();

			if (image_views != NULL)
			{
				json_object_set_int_member (image, "bufferView", image_views[i]);
				json_object_set_string_member (image, "mimeType", out->mime);
			}
			else
				set_uri (image, out->name, out->checksum);
			json_array_add_object_element (images, image);
			json_object_set_int_member (texture, "sampler", 0);
			json_object_set_int_member (texture, "source", i);
			json_array_add_object_element (textures, texture);
		}
		json_object_set_int_member (sampler, "magFilter", b->self->nearest ? 9728 : 9729);
		json_object_set_int_member (sampler, "minFilter", b->self->nearest ? 9728 : 9987);
		json_object_set_int_member (sampler, "wrapS", 10497);
		json_object_set_int_member (sampler, "wrapT", 10497);
		array = json_array_new ();
		json_array_add_object_element (array, sampler);
		json_object_set_array_member (root, "samplers", array);
		json_object_set_array_member (root, "images", images);
		json_object_set_array_member (root, "textures", textures);
	}

	set_array (root, "accessors", b->accessors);
	set_array (root, "bufferViews", b->views);
	if (b->bin->len > 0)
	{
		JsonObject *buffer = json_object_new ();

		if (b->bin_name != NULL)
			set_uri (buffer, b->bin_name, b->bin_checksum);
		json_object_set_int_member (buffer, "byteLength", b->bin->len);
		array = json_array_new ();
		json_array_add_object_element (array, buffer);
		json_object_set_array_member (root, "buffers", array);
	}

	json_generator_set_root (generator, node);
	json_generator_set_pretty (generator, image_views == NULL);
	return json_generator_to_data (generator, out_length);
}

static gboolean
check_data (Build   *b,
            GError **error)
{
	if (b->not_finite)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		                     "A material, placement, bone, clip or morph target has a value that is not finite");
		return FALSE;
	}
	if (!b->overflow)
		return TRUE;
	g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
	                     "The data does not fit in a glTF buffer (4 GiB)");
	return FALSE;
}

static void
append_u32 (GByteArray *array,
            guint32     value)
{
	guint32 little = GUINT32_TO_LE (value);

	g_byte_array_append (array, (const guint8 *) &little, 4);
}

GBytes *
lrg_gltf_writer_to_glb (LrgGltfWriter  *self,
                        GError        **error)
{
	Build             b;
	GByteArray       *out = NULL;
	g_autofree gchar *json = NULL;
	g_autofree guint *image_views = NULL;
	gsize             length = 0;
	gsize             padded;
	guint             i;

	g_return_val_if_fail (LRG_IS_GLTF_WRITER (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	build_init (&b, self);
	if (!build_content (&b, error))
		goto done;
	image_views = g_new0 (guint, b.images->len + 1);
	for (i = 0; i < b.images->len; i++)
	{
		OutImage      *image = g_ptr_array_index (b.images, i);
		gsize          size = 0;
		gconstpointer  data = g_bytes_get_data (image->data, &size);

		image_views[i] = add_view (&b, data, size, TARGET_NONE);
	}
	if (!check_data (&b, error))
		goto done;

	json = build_json (&b, image_views, &length);
	padded = (length + 3) & ~(gsize) 3;
	if ((guint64) padded + b.bin->len + 28 > MAX_BINARY)
	{
		b.overflow = TRUE;
		check_data (&b, error);
		goto done;
	}
	out = g_byte_array_new ();
	append_u32 (out, GLB_MAGIC);
	append_u32 (out, 2);
	append_u32 (out, (guint32) (12 + 8 + padded + (b.bin->len > 0 ? 8 + b.bin->len : 0)));
	append_u32 (out, (guint32) padded);
	append_u32 (out, GLB_CHUNK_JSON);
	g_byte_array_append (out, (const guint8 *) json, (guint) length);
	g_byte_array_append (out, (const guint8 *) "    ", (guint) (padded - length));
	if (b.bin->len > 0)
	{
		append_u32 (out, b.bin->len);
		append_u32 (out, GLB_CHUNK_BIN);
		g_byte_array_append (out, b.bin->data, b.bin->len);
	}
done:
	build_clear (&b);
	return out != NULL ? g_byte_array_free_to_bytes (out) : NULL;
}

/* Reads which files the .gltf at @path was saved with: the ones that may be
 * written again.  Silent when there is none, or it is no .gltf. */
static void
read_own_files (LrgExportFiles *files,
                const gchar    *path)
{
	static const gchar *const members[2] = { "buffers", "images" };
	g_autoptr(JsonParser)     parser = json_parser_new ();
	JsonNode                 *root;
	guint                     i;
	guint                     k;

	if (!g_file_test (path, G_FILE_TEST_IS_REGULAR) || !json_parser_load_from_file (parser, path, NULL))
		return;
	root = json_parser_get_root (parser);
	if (root == NULL || !JSON_NODE_HOLDS_OBJECT (root))
		return;
	for (i = 0; i < G_N_ELEMENTS (members); i++)
	{
		JsonNode  *node = json_object_get_member (json_node_get_object (root), members[i]);
		JsonArray *array;

		if (node == NULL || !JSON_NODE_HOLDS_ARRAY (node))
			continue;
		array = json_node_get_array (node);
		for (k = 0; k < json_array_get_length (array); k++)
		{
			JsonNode         *item = json_array_get_element (array, k);
			JsonNode         *uri;
			JsonNode         *extras;
			JsonNode         *checksum;
			g_autofree gchar *name = NULL;

			if (!JSON_NODE_HOLDS_OBJECT (item))
				continue;
			uri = json_object_get_member (json_node_get_object (item), "uri");
			extras = json_object_get_member (json_node_get_object (item), "extras");
			checksum = extras != NULL && JSON_NODE_HOLDS_OBJECT (extras)
			           ? json_object_get_member (json_node_get_object (extras), CHECKSUM_MEMBER) : NULL;
			if (uri == NULL || checksum == NULL || json_node_get_value_type (uri) != G_TYPE_STRING ||
			    json_node_get_value_type (checksum) != G_TYPE_STRING)
				continue;
			name = g_uri_unescape_string (json_node_get_string (uri), NULL);
			if (name != NULL)
				_lrg_export_files_add_own (files, name, json_node_get_string (checksum));
		}
	}
}

static gboolean
save_separate (LrgGltfWriter  *self,
               const gchar    *path,
               GError        **error)
{
	Build             b;
	g_autoptr(LrgExportFiles) files = _lrg_export_files_new (path);
	g_autofree gchar *file_name = g_path_get_basename (path);
	g_autofree gchar *stem = g_strndup (file_name, strlen (file_name) - strlen (".gltf"));
	g_autofree gchar *json = NULL;
	gsize             length = 0;
	gboolean          ok = FALSE;
	guint             i;

	build_init (&b, self);
	if (!build_content (&b, error) || !check_data (&b, error))
		goto done;
	read_own_files (files, path);
	/* textures that lie there already are used where they are */
	for (i = 0; i < b.images->len; i++)
	{
		OutImage         *image = g_ptr_array_index (b.images, i);
		g_autofree gchar *name = image->path != NULL ? _lrg_export_files_add_source (files, image->path) : NULL;

		if (image->verbatim)
			image->name = (gchar *) g_steal_pointer (&name);
	}
	if (b.bin->len > 0)
	{
		b.bin_name = _lrg_export_files_place (files, stem, ".bin", b.bin->data, b.bin->len,
		                                      &b.bin_checksum, error);
		if (b.bin_name == NULL)
			goto done;
	}
	for (i = 0; i < b.images->len; i++)
	{
		OutImage         *image = g_ptr_array_index (b.images, i);
		g_autofree gchar *numbered = g_strdup_printf ("%s_%u", stem, i);
		gsize             size = 0;
		gconstpointer     data = g_bytes_get_data (image->data, &size);

		if (image->name == NULL)
			image->name = _lrg_export_files_place (files, numbered,
			                                       strcmp (image->mime, "image/png") == 0 ? ".png" : ".jpg",
			                                       data, size, &image->checksum, error);
		if (image->name == NULL)
			goto done;
	}
	json = build_json (&b, NULL, &length);
	ok = g_file_set_contents (path, json, (gssize) length, error);
done:
	build_clear (&b);
	return ok;
}

gboolean
lrg_gltf_writer_save (LrgGltfWriter  *self,
                      const gchar    *path,
                      GError        **error)
{
	g_autofree gchar *lower = NULL;

	g_return_val_if_fail (LRG_IS_GLTF_WRITER (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	lower = g_ascii_strdown (path, -1);
	if (g_str_has_suffix (lower, ".gltf"))
		return save_separate (self, path, error);
	if (g_str_has_suffix (lower, ".glb"))
	{
		g_autoptr(GBytes) glb = lrg_gltf_writer_to_glb (self, error);
		gconstpointer     data;
		gsize             size = 0;

		if (glb == NULL)
			return FALSE;
		data = g_bytes_get_data (glb, &size);
		return g_file_set_contents (path, (const gchar *) data, (gssize) size, error);
	}
	g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
	             "'%s' ends in neither .glb nor .gltf", path);
	return FALSE;
}

/* ==========================================================================
 * Short cuts
 * ========================================================================== */

gboolean
lrg_mesh_data_save_gltf (const LrgMeshData  *self,
                         const gchar        *path,
                         GError            **error)
{
	g_autoptr(LrgGltfWriter) writer = NULL;
	g_autofree gchar        *base = NULL;
	gchar                   *dot;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (path != NULL, FALSE);

	base = g_path_get_basename (path);
	dot = strrchr (base, '.');
	if (dot != NULL)
		*dot = '\0';
	writer = lrg_gltf_writer_new ();
	lrg_gltf_writer_add_mesh (writer, base, self, NULL);
	return lrg_gltf_writer_save (writer, path, error);
}

LrgMeshData *
lrg_mesh_data_new_from_gltf_geometry (LrgGltfGeometry  *geometry,
                                      GError          **error)
{
	g_autoptr(LrgMeshData) mesh = NULL;
	guint                  n_primitives;
	guint                  n_materials;
	guint                  p;

	g_return_val_if_fail (LRG_IS_GLTF_GEOMETRY (geometry), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	mesh = lrg_mesh_data_new ();
	n_primitives = lrg_gltf_geometry_get_primitive_count (geometry);
	n_materials = lrg_gltf_geometry_get_material_count (geometry);
	for (p = 0; p < n_primitives; p++)
	{
		g_autoptr(LrgMeshData) part = NULL;
		guint                  n = 0;
		guint                  n_indices = 0;
		const gfloat          *positions = lrg_gltf_geometry_get_positions (geometry, p, &n);
		const guint32         *indices = lrg_gltf_geometry_get_indices (geometry, p, &n_indices);
		const gfloat          *normals = lrg_gltf_geometry_get_normals (geometry, p);
		const gfloat          *uvs = lrg_gltf_geometry_get_texcoords (geometry, p);
		const guint8          *colors = lrg_gltf_geometry_get_colors (geometry, p);
		gint                   material = lrg_gltf_geometry_get_primitive_material (geometry, p);

		if (positions == NULL || indices == NULL || n_indices == 0)
			continue;
		part = lrg_mesh_data_new_from_triangles (positions, (gsize) n * 3, indices, n_indices, error);
		if (part == NULL)
			return NULL;
		if (normals != NULL)
			lrg_mesh_data_set_normals (part, normals, (gsize) n * 3);
		if (uvs != NULL)
			lrg_mesh_data_set_uvs (part, uvs, (gsize) n * 2);
		if (colors != NULL)
		{
			g_autofree gfloat *linear = g_new (gfloat, (gsize) n * 4);
			gsize              i;

			for (i = 0; i < (gsize) n * 4; i++)
				linear[i] = colors[i] / 255.0f;
			lrg_mesh_data_set_colors (part, linear, (gsize) n * 4);
		}
		/* without a material: a slot of its own, not the first material's */
		if (material < 0 || material > G_MAXUINT16)
			material = (gint) MIN (n_materials, G_MAXUINT16);
		lrg_mesh_data_begin_submesh (mesh, lrg_gltf_geometry_get_primitive_node_name (geometry, p),
		                             (guint) material);
		lrg_mesh_data_append (mesh, part, NULL);
	}
	if (lrg_mesh_data_is_empty (mesh))
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		                     "The glTF file has no triangles");
		return NULL;
	}
	for (p = 0; p < n_materials && p <= G_MAXUINT16; p++)
		lrg_mesh_data_set_material_slot_name (mesh, p, lrg_gltf_geometry_get_material_name (geometry, p));
	return g_steal_pointer (&mesh);
}
