/* lrg-editor-server-studio.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The job.*, mesh.*, groom.*, texture.*, backdrop.*, sprite.bake and
 * generate.* IPC methods: making assets without writing C.  Whatever takes
 * long is an LrgEditorJob on a thread of its own; its method answers at once
 * with the job, and job.status tells how it goes.
 */

#include "config.h"

#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-model-private.h"
#include "lrg-editor-server-private.h"
#include "lrg-editor.h"
#include "../atlas/lrg-sprite-baker.h"
#include "../core/lrg-math3d.h"
#include "../generate/lrg-ai-asset-generator.h"
#include "../generate/lrg-asset-generator.h"
#include "../generate/lrg-http-asset-generator.h"
#include "../generate/lrg-mock-asset-generator.h"
#include "../graphics/lrg-gltf-geometry.h"
#include "../graphics/lrg-hdr-canvas.h"
#include "../graphics/lrg-hdr-image.h"
#include "../graphics/lrg-material.h"
#include "../groom/lrg-groom.h"
#include "../level/lrg-node.h"
#include "../level/lrg-node-visual.h"
#include "../lighting/lrg-backdrop.h"
#include "../modelling/lrg-mesh-modify.h"
#include "../modelling/lrg-mesh-recipe.h"
#include "../modelling/lrg-mesh-profile.h"
#include "../modelling/lrg-sdf-mesher.h"
#include "../modelling/lrg-sdf-shape.h"
#include "../pixelart/lrg-palette.h"
#include "../scene/lrg-gltf-writer.h"
#include "../scene/lrg-material3d.h"
#include "../scene/lrg-mesh-data.h"
#include "../scene/lrg-obj-writer.h"
#include "../shading/lrg-procedural-texture.h"

/* a texture this wide and high takes a gigabyte while it is made */
#define MAX_TEXTURE (4096)

/* ==========================================================================
 * Jobs
 * ========================================================================== */

JsonNode *
editor_job_to_json (LrgEditorJob *job)
{
	JsonObject         *o = json_object_new ();
	g_autofree gchar   *stage = lrg_editor_job_dup_stage (job);
	g_autoptr(JsonNode) result = lrg_editor_job_dup_result (job);

	json_object_set_int_member (o, "job", lrg_editor_job_get_id (job));
	json_object_set_string_member (o, "kind", lrg_editor_job_get_kind (job));
	json_object_set_string_member (o, "label", lrg_editor_job_get_label (job));
	json_object_set_string_member (o, "state", sp_nick (LRG_TYPE_EDITOR_JOB_STATE, lrg_editor_job_get_state (job)));
	json_object_set_double_member (o, "progress", lrg_editor_job_get_progress (job));
	if (stage != NULL)
		json_object_set_string_member (o, "stage", stage);
	json_object_set_double_member (o, "elapsed", lrg_editor_job_get_elapsed (job));
	if (lrg_editor_job_get_error (job) != NULL)
		json_object_set_string_member (o, "error", lrg_editor_job_get_error (job));
	if (result != NULL)
		json_object_set_member (o, "result", g_steal_pointer (&result));
	return sp_node (o);
}

JsonNode *
editor_job_reply (LrgEditorJob  *job,
                  GError        *local,
                  GError       **error)
{
	return job != NULL ? editor_job_to_json (job) : sp_fail (error, local);
}

static LrgEditorJob *
job_param (LrgEditorServer  *server,
           JsonObject       *params,
           GError          **error)
{
	LrgEditorJob *job;
	gint          id = 0;

	if (!sp_int (params, "job", 0, G_MAXINT, &id, error))
		return NULL;
	job = lrg_editor_job_find (lrg_editor_server_get_editor (server), (guint) id);
	if (job == NULL)
	{
		if (id == 0)
			g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "There is no job");
		else
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No job %d", id);
	}
	return job;
}

static JsonNode *
m_job_list (LrgEditorServer  *server,
            JsonObject       *params,
            gpointer          user_data,
            GError          **error)
{
	g_autoptr(GList)  jobs = lrg_editor_job_list (lrg_editor_server_get_editor (server));
	JsonObject       *o = json_object_new ();
	JsonArray        *a = json_array_new ();
	GList            *l;

	for (l = jobs; l != NULL; l = l->next)
		json_array_add_element (a, editor_job_to_json (l->data));
	json_object_set_array_member (o, "jobs", a);
	return sp_node (o);
}

static JsonNode *
m_job_status (LrgEditorServer  *server,
              JsonObject       *params,
              gpointer          user_data,
              GError          **error)
{
	LrgEditorJob *job = job_param (server, params, error);

	return job != NULL ? editor_job_to_json (job) : NULL;
}

static JsonNode *
m_job_cancel (LrgEditorServer  *server,
              JsonObject       *params,
              gpointer          user_data,
              GError          **error)
{
	LrgEditorJob *job = job_param (server, params, error);

	if (job == NULL)
		return NULL;
	lrg_editor_job_cancel (job);
	return editor_job_to_json (job);
}

/* ==========================================================================
 * Parameters that are properties
 * ========================================================================== */

/* Sets the numbers, switches and choices of OBJECT that PARAMS has a member
 * for ("frame_width" is the property "frame-width"), checked against the
 * property's range.  KEYS (NULL-terminated) are the ones looked at. */
static gboolean
params_to_props (JsonObject          *params,
                 GObject             *object,
                 const gchar *const  *keys,
                 GError             **error)
{
	guint i;

	for (i = 0; keys[i] != NULL; i++)
	{
		g_autofree gchar *prop = g_strdelimit (g_strdup (keys[i]), "_", '-');
		GParamSpec       *spec = g_object_class_find_property (G_OBJECT_GET_CLASS (object), prop);

		if (!sp_has (params, keys[i]))
			continue;
		if (spec == NULL)
			return sp_bad (error, keys[i], "known to this version");
		if (G_IS_PARAM_SPEC_BOOLEAN (spec))
		{
			gboolean v = FALSE;

			if (!sp_bool (params, keys[i], &v, error))
				return FALSE;
			g_object_set (object, prop, v, NULL);
		}
		else if (G_IS_PARAM_SPEC_ENUM (spec))
		{
			gint v = 0;

			if (!sp_enum (params, keys[i], spec->value_type, &v, error))
				return FALSE;
			g_object_set (object, prop, v, NULL);
		}
		else if (G_IS_PARAM_SPEC_UINT (spec))
		{
			gdouble v = 0.0;

			if (!sp_num (params, keys[i], ((GParamSpecUInt *) spec)->minimum, ((GParamSpecUInt *) spec)->maximum, &v,
			             error))
				return FALSE;
			g_object_set (object, prop, (guint) v, NULL);
		}
		else if (G_IS_PARAM_SPEC_FLOAT (spec))
		{
			gdouble v = 0.0;

			if (!sp_num (params, keys[i], ((GParamSpecFloat *) spec)->minimum, ((GParamSpecFloat *) spec)->maximum, &v,
			             error))
				return FALSE;
			g_object_set (object, prop, (gfloat) v, NULL);
		}
		else if (spec->value_type == GRL_TYPE_COLOR)
		{
			GrlColor c = { 0, 0, 0, 255 };

			if (!sp_color (params, keys[i], &c, NULL, error))
				return FALSE;
			g_object_set (object, prop, &c, NULL);
		}
		else
			g_return_val_if_reached (FALSE);
	}
	return TRUE;
}

/* A built-in palette or a palette file. */
static gboolean
read_palette (LrgEditorServer  *server,
              JsonObject       *params,
              const gchar      *key,
              LrgPalette      **out,
              GError          **error)
{
	g_autoptr(GError) local = NULL;
	const gchar      *name;

	*out = NULL;
	if (!sp_str (params, key, FALSE, &name, error))
		return FALSE;
	if (name == NULL)
		return TRUE;
	if (g_strv_contains (lrg_palette_list_builtin (), name))
		*out = lrg_palette_new_builtin (name, &local);
	else
	{
		g_autofree gchar *path = sp_resolve (server, name);

		*out = lrg_palette_new_from_file (path, &local);
	}
	if (*out != NULL)
		return TRUE;
	sp_fail (error, local);
	return FALSE;
}

/* A preset's name or a graph file. */
static gboolean
read_texture (LrgEditorServer       *server,
              JsonObject            *params,
              const gchar           *key,
              gboolean               required,
              LrgProceduralTexture **out,
              GError               **error)
{
	g_autoptr(GError)  local = NULL;
	const gchar       *name;
	GEnumClass        *klass;
	GEnumValue        *preset;
	JsonObject        *values;
	GList             *members, *l;
	gboolean           ok = TRUE;

	*out = NULL;
	if (!sp_str (params, key, required, &name, error))
		return FALSE;
	if (name == NULL)
		return TRUE;
	klass = g_type_class_ref (LRG_TYPE_PROCEDURAL_PRESET);
	preset = g_enum_get_value_by_nick (klass, name);
	if (preset != NULL)
		*out = lrg_procedural_texture_new_preset ((LrgProceduralPreset) preset->value);
	else
	{
		g_autofree gchar *path = sp_resolve (server, name);

		*out = lrg_procedural_texture_new_from_file (path, &local);
	}
	g_type_class_unref (klass);
	if (*out == NULL)
	{
		sp_fail (error, local);
		return FALSE;
	}

	/* its parameters, by name */
	if (!sp_has (params, "parameters"))
		return TRUE;
	if (!JSON_NODE_HOLDS_OBJECT (json_object_get_member (params, "parameters")))
		ok = sp_bad (error, "parameters", "an object");
	values = ok ? json_object_get_object_member (params, "parameters") : NULL;
	members = values != NULL ? json_object_get_members (values) : NULL;
	for (l = members; l != NULL && ok; l = l->next)
	{
		gfloat   now[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		gfloat   v[4];
		guint    n = lrg_procedural_texture_get_parameter (*out, l->data, now);
		gdouble  one = 0.0;
		GrlColor color;

		if (n == 0)
			ok = sp_bad (error, l->data, "a parameter of the texture");
		else if (n >= 3 && sp_parse_color (json_object_get_member (values, l->data), &color) &&
		         JSON_NODE_HOLDS_VALUE (json_object_get_member (values, l->data)))
		{
			v[0] = color.r / 255.0f;
			v[1] = color.g / 255.0f;
			v[2] = color.b / 255.0f;
			v[3] = color.a / 255.0f;
			ok = lrg_procedural_texture_set_parameter (*out, l->data, v, n);
		}
		else if (n == 1)
		{
			ok = sp_num (values, l->data, -1e9, 1e9, &one, error);
			v[0] = (gfloat) one;
			ok = ok && lrg_procedural_texture_set_parameter (*out, l->data, v, 1);
		}
		else
		{
			gboolean found = FALSE;

			ok = sp_vec (values, l->data, n, v, &found, error) && found &&
			     lrg_procedural_texture_set_parameter (*out, l->data, v, n);
		}
		if (!ok && error != NULL && *error == NULL)
			sp_bad (error, l->data, "a value the texture takes");
	}
	g_list_free (members);
	if (!ok)
		g_clear_object (out);
	return ok;
}

/* ==========================================================================
 * Models: a mesh with its materials and their images
 * ========================================================================== */

typedef EditorModel Model;

G_DEFINE_AUTOPTR_CLEANUP_FUNC (Model, editor_model_free)

static void
model_image_free (gpointer data)
{
	ModelImage *image = data;

	g_object_unref (image->material);
	g_object_unref (image->image);
	g_free (image);
}

static void
unref_or_null (gpointer data)
{
	if (data != NULL)
		g_object_unref (data);
}

Model *
editor_model_new (LrgMeshData *mesh)
{
	Model *model = g_new0 (Model, 1);

	model->mesh = mesh;
	model->materials = g_ptr_array_new_with_free_func (unref_or_null);
	model->images = g_ptr_array_new_with_free_func (model_image_free);
	return model;
}

void
editor_model_free (Model *model)
{
	if (model == NULL)
		return;
	g_clear_pointer (&model->mesh, lrg_mesh_data_free);
	g_ptr_array_unref (model->materials);
	g_ptr_array_unref (model->images);
	g_free (model);
}

void
editor_model_add_image (EditorModel     *model,
                        LrgMaterial     *material,
                        LrgMaterialSlot  slot,
                        GrlImage        *image)
{
	ModelImage *m = g_new0 (ModelImage, 1);

	m->material = g_object_ref (material);
	m->slot = slot;
	m->image = g_object_ref (image);
	g_ptr_array_add (model->images, m);
}

static gboolean
ends_with (const gchar *path,
           const gchar *ext)
{
	gsize n = strlen (path), m = strlen (ext);

	return n > m && g_ascii_strcasecmp (path + n - m, ext) == 0;
}

static void
gltf_image (Model           *model,
            LrgGltfGeometry *geo,
            LrgMaterial     *material,
            LrgMaterialSlot  slot,
            gint             index)
{
	g_autoptr(GrlImage) image = index >= 0 ? lrg_gltf_geometry_load_image (geo, (guint) index, NULL) : NULL;

	if (image != NULL)
		editor_model_add_image (model, material, slot, image);
}

/* The materials of a glTF file, as the renderer reads them. */
static void
gltf_materials (Model           *model,
                LrgGltfGeometry *geo)
{
	guint i;

	for (i = 0; i < lrg_gltf_geometry_get_material_count (geo); i++)
	{
		LrgMaterial     *mat = lrg_material_new ();
		LrgGltfAlphaMode mode;
		gfloat           c[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		gfloat           f = 1.0f, g = 1.0f, top;
		gint             image, k;

		lrg_material_set_name (mat, lrg_gltf_geometry_get_material_name (geo, i));
		if (lrg_gltf_geometry_get_material_color (geo, i, c))
			lrg_material_set_base_color (mat, c[0], c[1], c[2], c[3]);
		gltf_image (model, geo, mat, LRG_MATERIAL_SLOT_ALBEDO, lrg_gltf_geometry_get_material_image (geo, i));
		image = lrg_gltf_geometry_get_material_normal_image (geo, i, &f);
		if (image >= 0)
			lrg_material_set_normal_scale (mat, f);
		gltf_image (model, geo, mat, LRG_MATERIAL_SLOT_NORMAL, image);
		image = lrg_gltf_geometry_get_material_metallic_image (geo, i, &f, &g);
		lrg_material_set_metallic (mat, f);
		lrg_material_set_roughness (mat, g);
		gltf_image (model, geo, mat, LRG_MATERIAL_SLOT_ORM, image);
		image = lrg_gltf_geometry_get_material_emissive_image (geo, i, c);
		top = MAX (c[0], MAX (c[1], c[2]));
		if (top > 0.0f)
		{
			for (k = 0; k < 3; k++)
				c[k] = powf (c[k] / top, 1.0f / 2.2f);
			lrg_material_set_emission_color (mat, c[0], c[1], c[2]);
			lrg_material_set_emission_strength (mat, powf (top, 1.0f / 2.2f));
			gltf_image (model, geo, mat, LRG_MATERIAL_SLOT_EMISSION, image);
		}
		mode = lrg_gltf_geometry_get_material_alpha_mode (geo, i, &f);
		if (mode == LRG_GLTF_ALPHA_MODE_MASK)
		{
			lrg_material_set_blend_mode (mat, LRG_MATERIAL_BLEND_CUTOUT);
			lrg_material_set_alpha_cutoff (mat, f);
		}
		else if (mode == LRG_GLTF_ALPHA_MODE_BLEND)
			lrg_material_set_blend_mode (mat, LRG_MATERIAL_BLEND_ALPHA);
		lrg_material_set_double_sided (mat, lrg_gltf_geometry_get_material_double_sided (geo, i));
		g_ptr_array_add (model->materials, mat);
	}
}

Model *
editor_model_load (const gchar  *path,
                   GError      **error)
{
	if (ends_with (path, ".glb") || ends_with (path, ".gltf"))
	{
		g_autoptr(LrgGltfGeometry)  geo = lrg_gltf_geometry_new_from_file (path, error);
		LrgMeshData                *mesh;
		Model                      *model;

		if (geo == NULL)
			return NULL;
		mesh = lrg_mesh_data_new_from_gltf_geometry (geo, error);
		if (mesh == NULL)
			return NULL;
		model = editor_model_new (mesh);
		gltf_materials (model, geo);
		return model;
	}
	if (ends_with (path, ".obj"))
	{
		LrgMeshData *mesh = lrg_mesh_data_new_from_obj (path, error);

		return mesh != NULL ? editor_model_new (mesh) : NULL;
	}
	if (lrg_mesh_recipe_is_mesh_file (path))
	{
		LrgMeshData *mesh = lrg_mesh_recipe_load_mesh (path, error);

		return mesh != NULL ? editor_model_new (mesh) : NULL;
	}
	if (ends_with (path, ".yaml") || ends_with (path, ".yml"))
	{
		g_autoptr(LrgSdfShape) shape = lrg_sdf_shape_new_from_file (path, error);
		LrgMeshData           *mesh = shape != NULL ? lrg_sdf_shape_to_mesh (shape, 96, error) : NULL;

		return mesh != NULL ? editor_model_new (mesh) : NULL;
	}
	g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "%s is none of .glb, .gltf, .obj, .rmesh, .mesh.yaml and a shape's .yaml",
	             path);
	return NULL;
}

const gchar *const editor_model_exts[] = { ".glb", ".gltf", ".obj", ".rmesh", NULL };

gboolean
editor_model_save (Model        *model,
                   const gchar  *path,
                   gboolean      nearest,
                   GError      **error)
{
	g_autoptr(LrgGltfWriter)  writer = NULL;
	g_autofree gchar         *name = NULL;
	gchar                    *dot;
	guint                     mesh, i;

	if (ends_with (path, ".rmesh"))
		return lrg_mesh_data_save_to_file (model->mesh, path, error);
	if (ends_with (path, ".obj"))
		return lrg_mesh_data_save_obj (model->mesh, path, (LrgMaterial **) model->materials->pdata,
		                               model->materials->len, error);
	writer = lrg_gltf_writer_new ();
	name = g_path_get_basename (path);
	dot = strrchr (name, '.');
	if (dot != NULL)
		*dot = '\0';
	lrg_gltf_writer_set_nearest_filter (writer, nearest);
	mesh = lrg_gltf_writer_add_mesh (writer, name, model->mesh, NULL);
	for (i = 0; i < model->materials->len; i++)
		if (g_ptr_array_index (model->materials, i) != NULL)
			lrg_gltf_writer_set_material (writer, mesh, i, g_ptr_array_index (model->materials, i));
	for (i = 0; i < model->images->len; i++)
	{
		ModelImage *m = g_ptr_array_index (model->images, i);

		lrg_gltf_writer_set_material_image (writer, m->material, m->slot, m->image);
	}
	return lrg_gltf_writer_save (writer, path, error);
}

JsonObject *
editor_mesh_to_json (const LrgMeshData *mesh)
{
	JsonObject *o = json_object_new ();
	JsonArray  *parts = json_array_new ();
	JsonArray  *a;
	gfloat      min[3], max[3];
	guint       i;

	json_object_set_int_member (o, "vertices", lrg_mesh_data_get_n_vertices (mesh));
	json_object_set_int_member (o, "triangles", lrg_mesh_data_get_n_triangles (mesh));
	for (i = 0; i < lrg_mesh_data_get_n_submeshes (mesh); i++)
	{
		const gchar *name = NULL;
		guint        slot = 0;
		gsize        first = 0, n = 0;
		JsonObject  *part = json_object_new ();

		lrg_mesh_data_get_submesh (mesh, i, &name, &slot, &first, &n);
		json_object_set_string_member (part, "name", name != NULL ? name : "");
		json_object_set_int_member (part, "slot", slot);
		json_object_set_int_member (part, "triangles", (gint64) (n / 3));
		json_array_add_object_element (parts, part);
	}
	json_object_set_array_member (o, "submeshes", parts);
	if (lrg_mesh_data_get_bounds (mesh, min, max))
	{
		a = json_array_new ();
		for (i = 0; i < 3; i++)
			json_array_add_double_element (a, min[i]);
		json_object_set_array_member (o, "min", a);
		a = json_array_new ();
		for (i = 0; i < 3; i++)
			json_array_add_double_element (a, max[i]);
		json_object_set_array_member (o, "max", a);
	}
	json_object_set_boolean_member (o, "uvs", lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_UV));
	json_object_set_boolean_member (o, "colors", lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_COLOR));
	return o;
}

/* ==========================================================================
 * mesh.*
 * ========================================================================== */

/* What mesh.build and mesh.profile do to a mesh before they write it. */
typedef struct
{
	gint                  smooth;
	gint                  subdivide;
	gboolean              unwrap;
	gboolean              has_color;
	GrlColor              color;
	LrgProceduralTexture *texture;
	gchar                *material;
	gchar                *output;
} Finish;

static void
finish_clear (Finish *finish)
{
	g_clear_object (&finish->texture);
	g_clear_pointer (&finish->material, g_free);
	g_clear_pointer (&finish->output, g_free);
}

static gboolean
finish_read (LrgEditorServer  *server,
             JsonObject       *params,
             Finish           *finish,
             GError          **error)
{
	return sp_int (params, "smooth", 0, 100, &finish->smooth, error) &&
	       sp_int (params, "subdivide", 0, 4, &finish->subdivide, error) &&
	       sp_bool (params, "unwrap", &finish->unwrap, error) &&
	       sp_color (params, "color", &finish->color, &finish->has_color, error) &&
	       read_texture (server, params, "texture", FALSE, &finish->texture, error) &&
	       sp_in_file (server, params, "material", FALSE, &finish->material, error) &&
	       sp_out_file (server, params, "output", TRUE, editor_model_exts, &finish->output, error);
}

/* Takes MESH, also when it fails. */
static gboolean
finish_mesh (Finish        *finish,
             LrgMeshData   *mesh,
             LrgEditorJob  *job,
             JsonObject   **out,
             GError       **error)
{
	g_autoptr(Model) model = editor_model_new (mesh);
	JsonObject      *result;

	if (finish->smooth > 0 && !lrg_mesh_data_smooth_taubin (mesh, (guint) finish->smooth, 0.5f, 0.53f, NULL, error))
		return FALSE;
	if (finish->subdivide > 0 && !lrg_mesh_data_subdivide (mesh, (guint) finish->subdivide, TRUE, 60.0f, error))
		return FALSE;
	if (finish->has_color)
	{
		gfloat srgb[4], linear[4];

		srgb[0] = finish->color.r / 255.0f;
		srgb[1] = finish->color.g / 255.0f;
		srgb[2] = finish->color.b / 255.0f;
		srgb[3] = finish->color.a / 255.0f;
		lrg_mesh_data_color_from_srgb (srgb, linear);
		lrg_mesh_data_fill_color (mesh, linear[0], linear[1], linear[2], linear[3]);
	}
	if (finish->texture != NULL && !lrg_procedural_texture_apply_to_mesh (finish->texture, mesh, 0.5f, FALSE, error))
		return FALSE;
	if (finish->unwrap)
	{
		if (job != NULL)
			lrg_editor_job_report (job, 0.8, "Unwrapping");
		if (!lrg_mesh_data_unwrap (mesh, NULL, LRG_MESH_ATTRIBUTE_UV, error))
			return FALSE;
	}
	if (finish->material != NULL)
	{
		LrgMaterial *material = lrg_material_new_from_file (finish->material, NULL, error);

		if (material == NULL)
			return FALSE;
		g_ptr_array_add (model->materials, material);
	}
	if (job != NULL)
		lrg_editor_job_report (job, 0.9, "Writing");
	if (!editor_model_save (model, finish->output, FALSE, error))
		return FALSE;
	result = editor_mesh_to_json (mesh);
	json_object_set_string_member (result, "output", finish->output);
	*out = result;
	return TRUE;
}

typedef struct
{
	LrgSdfShape  *shape;
	LrgSdfMesher *mesher;
	Finish        finish;
} Build;

static void
build_free (gpointer data)
{
	Build *build = data;

	g_clear_object (&build->shape);
	g_clear_object (&build->mesher);
	finish_clear (&build->finish);
	g_free (build);
}

static gboolean
build_run (LrgEditorJob  *job,
           GCancellable  *cancellable,
           gpointer       user_data,
           GError       **error)
{
	Build       *build = user_data;
	LrgMeshData *mesh;
	JsonObject  *result = NULL;

	lrg_editor_job_report (job, 0.1, "Meshing");
	mesh = lrg_sdf_mesher_build_shape (build->mesher, build->shape, error);
	if (mesh == NULL)
		return FALSE;
	if (g_cancellable_set_error_if_cancelled (cancellable, error))
	{
		lrg_mesh_data_free (mesh);
		return FALSE;
	}
	if (!finish_mesh (&build->finish, mesh, job, &result, error))
		return FALSE;
	lrg_editor_job_set_result (job, sp_node (result));
	return TRUE;
}

static JsonNode *
m_mesh_build (LrgEditorServer  *server,
              JsonObject       *params,
              gpointer          user_data,
              GError          **error)
{
	Build             *build = g_new0 (Build, 1);
	g_autofree gchar  *path = NULL;
	g_autofree gchar  *label = NULL;
	g_autofree gchar  *name = NULL;
	g_autoptr(GError)  local = NULL;
	gint               resolution = 96;
	gdouble            cell = 0.0, crease = 40.0;
	gboolean           sharp = FALSE, capped = TRUE;

	if (!sp_in_file (server, params, "path", TRUE, &path, error) ||
	    !sp_int (params, "resolution", 4, 1024, &resolution, error) ||
	    !sp_num (params, "cell_size", 0.0, 1e6, &cell, error) ||
	    !sp_num (params, "crease_angle", 0.0, 180.0, &crease, error) ||
	    !sp_bool (params, "sharp", &sharp, error) || !sp_bool (params, "capped", &capped, error) ||
	    !finish_read (server, params, &build->finish, error))
		goto fail;
	build->shape = lrg_sdf_shape_new_from_file (path, &local);
	if (build->shape == NULL)
	{
		sp_fail (error, local);
		goto fail;
	}
	build->mesher = lrg_sdf_mesher_new ();
	lrg_sdf_mesher_set_resolution (build->mesher, (guint) resolution);
	if (cell > 0.0)
		lrg_sdf_mesher_set_cell_size (build->mesher, (gfloat) cell);
	lrg_sdf_mesher_set_sharp (build->mesher, sharp);
	lrg_sdf_mesher_set_capped (build->mesher, capped);
	if (sp_has (params, "crease_angle"))
		lrg_sdf_mesher_set_crease_angle (build->mesher, (gfloat) crease);
	name = g_path_get_basename (build->finish.output);
	label = g_strdup_printf ("Build %s", name);
	return editor_job_reply (lrg_editor_job_start (lrg_editor_server_get_editor (server), "mesh.build", label,
	                                               build_run, build, build_free, &local), local, error);

fail:
	build_free (build);
	return NULL;
}

/* The points of an outline: [x, y] is a corner, [x, y, true] is smooth. */
static gboolean
add_points (LrgMeshProfile  *profile,
            JsonNode        *node,
            const gchar     *key,
            GError         **error)
{
	static const gchar *const want = "an array of [x, y] or [x, y, smooth]";
	JsonArray                *a;
	guint                     i;

	if (!JSON_NODE_HOLDS_ARRAY (node))
		return sp_bad (error, key, want);
	a = json_node_get_array (node);
	for (i = 0; i < json_array_get_length (a); i++)
	{
		JsonNode  *e = json_array_get_element (a, i);
		JsonArray *p = JSON_NODE_HOLDS_ARRAY (e) ? json_node_get_array (e) : NULL;
		guint      n = p != NULL ? json_array_get_length (p) : 0;
		guint      k;

		if (n != 2 && n != 3)
			return sp_bad (error, key, want);
		for (k = 0; k < n; k++)
			if (!JSON_NODE_HOLDS_VALUE (json_array_get_element (p, k)) ||
			    (k < 2 && !isfinite (json_array_get_double_element (p, k))))
				return sp_bad (error, key, want);
		lrg_mesh_profile_add_point (profile, (gfloat) json_array_get_double_element (p, 0),
		                            (gfloat) json_array_get_double_element (p, 1),
		                            n == 3 && json_array_get_boolean_element (p, 2));
	}
	return TRUE;
}

/* [x, y, z], [x, y, z, smooth], [x, y, z, smooth, scale] or with the roll in
 * degrees as a sixth value. */
static LrgMeshPath *
read_path (JsonObject  *params,
           GError     **error)
{
	static const gchar *const want = "an array of [x, y, z] or [x, y, z, smooth, scale, roll]";
	g_autoptr(LrgMeshPath)    path = NULL;
	JsonArray                *a;
	gboolean                  closed = FALSE;
	guint                     i;

	if (!sp_has (params, "path") || !JSON_NODE_HOLDS_ARRAY (json_object_get_member (params, "path")))
	{
		sp_bad (error, "path", want);
		return NULL;
	}
	if (!sp_bool (params, "path_closed", &closed, error))
		return NULL;
	path = lrg_mesh_path_new (closed);
	a = json_object_get_array_member (params, "path");
	for (i = 0; i < json_array_get_length (a); i++)
	{
		JsonNode  *e = json_array_get_element (a, i);
		JsonArray *p = JSON_NODE_HOLDS_ARRAY (e) ? json_node_get_array (e) : NULL;
		guint      n = p != NULL ? json_array_get_length (p) : 0;
		gdouble    v[6] = { 0.0, 0.0, 0.0, 0.0, 1.0, 0.0 };
		guint      k;

		for (k = 0; k < n && k < 6; k++)
		{
			if (!JSON_NODE_HOLDS_VALUE (json_array_get_element (p, k)))
				n = 0;
			else if (k != 3)
				v[k] = json_array_get_double_element (p, k);
			if (!isfinite (v[k]))
				n = 0;
		}
		if (n < 3 || n > 6)
		{
			sp_bad (error, "path", want);
			return NULL;
		}
		lrg_mesh_path_add_point_full (path, (gfloat) v[0], (gfloat) v[1], (gfloat) v[2],
		                              n > 3 && json_array_get_boolean_element (p, 3), (gfloat) v[4],
		                              (gfloat) (v[5] * G_PI / 180.0));
	}
	return g_steal_pointer (&path);
}

typedef enum { OUTLINE_POINTS, OUTLINE_CIRCLE, OUTLINE_RECTANGLE, OUTLINE_POLYGON } Outline;

static LrgMeshProfile *
read_profile (JsonObject   *params,
              gboolean      lathe,
              GError      **error)
{
	g_autoptr(LrgMeshProfile) profile = NULL;
	const gchar              *outline;
	gdouble                   radius = 0.5, inner = 0.0;
	gint                      sides = 32, segments = 8;
	gfloat                    size[2] = { 1.0f, 1.0f };
	gboolean                  closed = !lathe;

	if (!sp_str (params, "outline", FALSE, &outline, error) || !sp_num (params, "radius", 0.0, 1e6, &radius, error) ||
	    !sp_num (params, "inner_radius", 0.0, 1e6, &inner, error) || !sp_int (params, "sides", 3, 1024, &sides, error) ||
	    !sp_int (params, "segments", 1, 256, &segments, error) || !sp_vec (params, "size", 2, size, NULL, error) ||
	    !sp_bool (params, "closed", &closed, error))
		return NULL;
	if (outline == NULL && !sp_has (params, "points"))
	{
		sp_bad (error, "points", "given, or 'outline' (circle, rectangle or polygon)");
		return NULL;
	}
	if (outline == NULL)
	{
		profile = lrg_mesh_profile_new (closed);
		lrg_mesh_profile_set_segments (profile, (guint) segments);
		if (!add_points (profile, json_object_get_member (params, "points"), "points", error))
			return NULL;
	}
	else if (radius <= 0.0 && (strcmp (outline, "circle") == 0 || strcmp (outline, "polygon") == 0))
	{
		sp_bad (error, "radius", "larger than 0 for a circle or polygon");
		return NULL;
	}
	else if (strcmp (outline, "rectangle") == 0 && (size[0] <= 0.0f || size[1] <= 0.0f))
	{
		sp_bad (error, "size", "two numbers larger than 0");
		return NULL;
	}
	else if (strcmp (outline, "circle") == 0)
		profile = lrg_mesh_profile_new_circle ((gfloat) radius, (guint) sides);
	else if (strcmp (outline, "rectangle") == 0)
		profile = lrg_mesh_profile_new_rectangle (size[0], size[1], sp_has (params, "radius") ? (gfloat) radius : 0.0f,
		                                          (guint) segments);
	else if (strcmp (outline, "polygon") == 0)
		profile = lrg_mesh_profile_new_polygon ((gfloat) radius, (gfloat) inner, (guint) sides);
	else
	{
		sp_bad (error, "outline", "circle, rectangle or polygon");
		return NULL;
	}
	if (sp_has (params, "holes"))
	{
		JsonNode  *n = json_object_get_member (params, "holes");
		JsonArray *holes = JSON_NODE_HOLDS_ARRAY (n) ? json_node_get_array (n) : NULL;
		guint      i;

		if (holes == NULL)
		{
			sp_bad (error, "holes", "an array of outlines");
			return NULL;
		}
		for (i = 0; i < json_array_get_length (holes); i++)
		{
			g_autoptr(LrgMeshProfile) hole = lrg_mesh_profile_new (TRUE);

			lrg_mesh_profile_set_segments (hole, (guint) segments);
			if (!add_points (hole, json_array_get_element (holes, i), "holes", error))
				return NULL;
			if (!lrg_mesh_profile_add_hole (profile, hole))
			{
				sp_bad (error, "holes", "closed outlines in a closed outline");
				return NULL;
			}
		}
	}
	return g_steal_pointer (&profile);
}

static JsonNode *
m_mesh_profile (LrgEditorServer  *server,
                JsonObject       *params,
                gpointer          user_data,
                GError          **error)
{
	g_autoptr(LrgMeshProfile) profile = NULL;
	g_autoptr(GError)         local = NULL;
	LrgMeshData              *mesh = NULL;
	const gchar              *kind;
	Finish                    finish = { 0 };
	JsonObject               *result = NULL;
	gint                      around = 64, bevel_segments = 1;
	gdouble                   turn = 360.0, depth = 1.0, bevel = 0.0;
	gboolean                  capped = TRUE;

	if (!sp_str (params, "kind", TRUE, &kind, error))
		return NULL;
	if (strcmp (kind, "lathe") != 0 && strcmp (kind, "extrude") != 0 && strcmp (kind, "sweep") != 0)
	{
		sp_bad (error, "kind", "lathe, extrude or sweep");
		return NULL;
	}
	profile = read_profile (params, strcmp (kind, "lathe") == 0, error);
	if (profile == NULL || !sp_int (params, "around", 3, 4096, &around, error) ||
	    !sp_num (params, "turn", 0.1, 360.0, &turn, error) || !sp_num (params, "depth", 1e-6, 1e6, &depth, error) ||
	    !sp_num (params, "bevel", 0.0, 1e6, &bevel, error) ||
	    !sp_int (params, "bevel_segments", 1, 64, &bevel_segments, error) ||
	    !sp_bool (params, "capped", &capped, error) || !finish_read (server, params, &finish, error))
	{
		finish_clear (&finish);
		return NULL;
	}
	if (strcmp (kind, "lathe") == 0)
		mesh = lrg_mesh_data_new_lathe (profile, (guint) around, 0.0f, (gfloat) (turn * G_PI / 180.0), capped, &local);
	else if (strcmp (kind, "extrude") == 0)
		mesh = lrg_mesh_data_new_extrude (profile, (gfloat) depth, (gfloat) bevel, (guint) bevel_segments, &local);
	else
	{
		g_autoptr(LrgMeshPath) path = read_path (params, error);

		if (path == NULL)
		{
			finish_clear (&finish);
			return NULL;
		}
		mesh = lrg_mesh_data_new_sweep (profile, path, capped, &local);
	}
	if (mesh != NULL && !finish_mesh (&finish, mesh, NULL, &result, &local))
		mesh = NULL;
	finish_clear (&finish);
	return mesh != NULL ? sp_node (result) : sp_fail (error, local);
}

static JsonNode *
m_mesh_info (LrgEditorServer  *server,
             JsonObject       *params,
             gpointer          user_data,
             GError          **error)
{
	g_autofree gchar  *path = NULL;
	g_autoptr(GError)  local = NULL;
	g_autoptr(Model)   model = NULL;
	JsonObject        *o;

	if (!sp_in_file (server, params, "path", TRUE, &path, error))
		return NULL;
	model = editor_model_load (path, &local);
	if (model == NULL)
		return sp_fail (error, local);
	o = editor_mesh_to_json (model->mesh);
	json_object_set_string_member (o, "path", path);
	json_object_set_int_member (o, "materials", model->materials->len);
	return sp_node (o);
}

/* The model file of a mesh-asset node, or NULL with an error. */
gchar *
editor_node_model (LrgEditorServer  *server,
                   const gchar      *ref,
                   LrgNode         **out_node,
                   GError          **error)
{
	LrgNode          *node = lrg_editor_find_node (lrg_editor_server_get_editor (server), ref);
	LrgNodeVisual    *visual = node != NULL ? lrg_node_get_visual (node) : NULL;
	g_autofree gchar *path = NULL;

	if (node == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
		return NULL;
	}
	if (visual == NULL || lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_MESH_ASSET ||
	    lrg_node_visual_get_asset (visual) == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS,
		             "Node '%s' does not show a model file", ref);
		return NULL;
	}
	path = sp_resolve (server, lrg_node_visual_get_asset (visual));
	if (!g_file_test (path, G_FILE_TEST_IS_REGULAR))
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No file '%s'", path);
		return NULL;
	}
	if (out_node != NULL)
		*out_node = node;
	return g_steal_pointer (&path);
}

static JsonNode *
m_mesh_export (LrgEditorServer  *server,
               JsonObject       *params,
               gpointer          user_data,
               GError          **error)
{
	g_autofree gchar  *path = NULL;
	g_autofree gchar  *output = NULL;
	g_autofree gchar  *material = NULL;
	g_autoptr(GError)  local = NULL;
	g_autoptr(Model)   model = NULL;
	const gchar       *node;
	gboolean           nearest = FALSE;
	JsonObject        *o;

	if (!sp_str (params, "node", FALSE, &node, error) || !sp_bool (params, "nearest", &nearest, error))
		return NULL;
	if (node != NULL)
	{
		path = editor_node_model (server, node, NULL, error);
		if (path == NULL)
			return NULL;
	}
	else if (!sp_in_file (server, params, "path", TRUE, &path, error))
		return NULL;
	if (!sp_in_file (server, params, "material", FALSE, &material, error) ||
	    !sp_out_file (server, params, "output", TRUE, editor_model_exts, &output, error))
		return NULL;
	if (g_strcmp0 (path, output) == 0)
	{
		sp_bad (error, "output", "another file than the model");
		return NULL;
	}
	model = editor_model_load (path, &local);
	if (model == NULL)
		return sp_fail (error, local);
	if (material != NULL)
	{
		LrgMaterial *m = lrg_material_new_from_file (material, NULL, &local);

		if (m == NULL)
			return sp_fail (error, local);
		g_ptr_array_set_size (model->images, 0);
		g_ptr_array_set_size (model->materials, 0);
		g_ptr_array_add (model->materials, m);
	}
	if (!editor_model_save (model, output, nearest, &local))
		return sp_fail (error, local);
	o = editor_mesh_to_json (model->mesh);
	json_object_set_string_member (o, "output", output);
	return sp_node (o);
}

/* ==========================================================================
 * groom.*
 * ========================================================================== */

typedef struct
{
	LrgEditor      *editor;
	LrgGroom       *groom;
	gchar          *mesh;
	gchar          *output;
	LrgGroomDetail  detail;
	gboolean        body;
	gboolean        tint;
	gchar          *node;        /* GUID that gets the result, or NULL */
	gchar          *asset;       /* the result as the level names it */
	gboolean        written;
} Dress;

static void
dress_free (gpointer data)
{
	Dress *dress = data;

	g_clear_weak_pointer (&dress->editor);
	g_clear_object (&dress->groom);
	g_free (dress->mesh);
	g_free (dress->output);
	g_free (dress->node);
	g_free (dress->asset);
	g_free (dress);
}

static gboolean
dress_run (LrgEditorJob  *job,
           GCancellable  *cancellable,
           gpointer       user_data,
           GError       **error)
{
	Dress                   *dress = user_data;
	g_autoptr(Model)         skin = NULL;
	g_autoptr(LrgGroomCoat)  coat = NULL;
	g_autoptr(LrgMeshData)   fur = NULL;
	JsonObject              *result;
	JsonArray               *layers = json_array_new ();
	guint                    first, parts, i;
	gboolean                 ok;

	lrg_editor_job_report (job, 0.05, "Reading the model");
	skin = editor_model_load (dress->mesh, error);
	if (skin != NULL && !lrg_mesh_data_has_attribute (skin->mesh, LRG_MESH_ATTRIBUTE_NORMAL))
		lrg_mesh_data_compute_normals (skin->mesh, 180.0f);
	lrg_editor_job_report (job, 0.1, "Growing");
	coat = skin != NULL ? lrg_groom_grow (dress->groom, skin->mesh, error) : NULL;
	if (coat == NULL || g_cancellable_set_error_if_cancelled (cancellable, error))
	{
		json_array_unref (layers);
		return FALSE;
	}
	lrg_editor_job_report (job, 0.6, "Building the mesh");
	fur = lrg_groom_coat_to_mesh (coat, dress->detail);
	if (dress->tint && dress->body)
		lrg_groom_coat_tint_skin (coat, skin->mesh);

	/* the coat's slots follow the body's */
	first = dress->body ? MAX (lrg_mesh_data_get_n_material_slots (skin->mesh), 1u) : 0;
	if (!dress->body)
	{
		g_ptr_array_set_size (skin->materials, 0);
		g_ptr_array_set_size (skin->images, 0);
		lrg_mesh_data_clear (skin->mesh);
	}
	while (skin->materials->len < first)
		g_ptr_array_add (skin->materials, NULL);
	if (dress->body && lrg_mesh_data_get_n_submeshes (skin->mesh) == 0)
		lrg_mesh_data_set_material_slot_name (skin->mesh, 0, "body");
	lrg_mesh_data_append (skin->mesh, fur, NULL);
	/* appending joins slots of the same name; a layer called like a material
	 * of the body keeps its own all the same */
	parts = lrg_mesh_data_get_n_submeshes (fur);
	for (i = 0; i < parts; i++)
	{
		const gchar *name = NULL;
		guint        slot = 0;
		gsize        start = 0, n = 0;

		lrg_mesh_data_get_submesh (fur, i, &name, &slot, &start, &n);
		lrg_mesh_data_set_submesh (skin->mesh, lrg_mesh_data_get_n_submeshes (skin->mesh) - parts + i, name,
		                           slot + first);
	}
	for (i = 0; i < lrg_groom_coat_get_n_layers (coat); i++)
	{
		LrgMaterial *material = lrg_groom_coat_create_material (coat, i, dress->detail);
		JsonObject  *layer = json_object_new ();

		g_ptr_array_set_size (skin->materials, (gint) (first + i));
		g_ptr_array_add (skin->materials, material);
		lrg_mesh_data_set_material_slot_name (skin->mesh, first + i, lrg_groom_coat_get_layer_name (coat, i));
		if (dress->detail == LRG_GROOM_DETAIL_CARD)
		{
			gboolean            feathers = lrg_groom_coat_get_layer_kind (coat, i) == LRG_GROOM_KIND_FEATHERS;
			g_autoptr(GrlImage) card = lrg_groom_coat_bake_texture (coat, i, 512, feathers ? 256 : 128);

			if (card != NULL)
				editor_model_add_image (skin, material, LRG_MATERIAL_SLOT_ALBEDO, card);
		}
		json_object_set_string_member (layer, "name", lrg_groom_coat_get_layer_name (coat, i));
		json_object_set_string_member (layer, "kind",
		                               sp_nick (LRG_TYPE_GROOM_KIND, lrg_groom_coat_get_layer_kind (coat, i)));
		json_object_set_int_member (layer, "strands", lrg_groom_coat_get_n_strands (coat, i));
		json_array_add_object_element (layers, layer);
	}
	if (g_cancellable_set_error_if_cancelled (cancellable, error))
		ok = FALSE;
	else
	{
		lrg_editor_job_report (job, 0.9, "Writing");
		ok = editor_model_save (skin, dress->output, FALSE, error);
	}
	if (!ok)
	{
		json_array_unref (layers);
		return FALSE;
	}
	dress->written = TRUE;
	result = editor_mesh_to_json (skin->mesh);
	json_object_set_string_member (result, "output", dress->output);
	json_object_set_array_member (result, "layers", layers);
	lrg_editor_job_set_result (job, sp_node (result));
	return TRUE;
}

/* On the main thread, before DRESS is freed: the node shows the result. */
static void
dress_done (gpointer data)
{
	Dress   *dress = data;
	LrgNode *node = NULL;

	if (dress->written && dress->editor != NULL && dress->node != NULL)
		node = lrg_editor_find_node (dress->editor, dress->node);
	if (node != NULL && lrg_node_get_visual (node) != NULL)
	{
		g_autoptr(LrgNodeVisual) visual = lrg_node_visual_copy (lrg_node_get_visual (node));

		lrg_node_visual_set_asset (visual, dress->asset);
		lrg_editor_set_visual (dress->editor, node, visual);
	}
	dress_free (dress);
}

/* PATH as a level refers to it: relative below the project. */
gchar *
editor_asset_ref (LrgEditorServer *server,
                  const gchar     *path)
{
	const gchar *dir = lrg_editor_server_get_project_dir (server);
	gsize        n = dir != NULL ? strlen (dir) : 0;

	if (n > 0 && g_str_has_prefix (path, dir) && path[n] == G_DIR_SEPARATOR)
		return g_strdup (path + n + 1);
	return g_strdup (path);
}

static JsonNode *
m_groom_apply (LrgEditorServer  *server,
               JsonObject       *params,
               gpointer          user_data,
               GError          **error)
{
	static const gchar *const exts[] = { ".glb", ".gltf", NULL };
	Dress                    *dress = g_new0 (Dress, 1);
	g_autofree gchar         *path = NULL;
	g_autofree gchar         *label = NULL;
	g_autofree gchar         *name = NULL;
	g_autoptr(GError)         local = NULL;
	const gchar              *ref;
	LrgNode                  *node = NULL;
	gint                      detail = LRG_GROOM_DETAIL_CARD;
	gdouble                   scale = 1.0;

	dress->body = TRUE;
	dress->tint = TRUE;
	if (!sp_in_file (server, params, "path", TRUE, &path, error) || !sp_str (params, "node", FALSE, &ref, error) ||
	    !sp_enum (params, "detail", LRG_TYPE_GROOM_DETAIL, &detail, error) ||
	    !sp_num (params, "scale", 1e-6, 1e6, &scale, error) || !sp_bool (params, "body", &dress->body, error) ||
	    !sp_bool (params, "tint", &dress->tint, error) ||
	    !sp_out_file (server, params, "output", TRUE, exts, &dress->output, error))
		goto fail;
	if (ref != NULL)
		dress->mesh = editor_node_model (server, ref, &node, error);
	else
		sp_in_file (server, params, "mesh", TRUE, &dress->mesh, error);
	if (dress->mesh == NULL)
		goto fail;
	if (g_strcmp0 (dress->mesh, dress->output) == 0)
	{
		sp_bad (error, "output", "another file than the bare model");
		goto fail;
	}
	dress->groom = lrg_groom_new_from_file (path, &local);
	if (dress->groom == NULL)
	{
		sp_fail (error, local);
		goto fail;
	}
	if (scale != 1.0)
	{
		guint i;

		for (i = 0; i < lrg_groom_get_n_layers (dress->groom); i++)
			lrg_groom_layer_scale (lrg_groom_get_layer (dress->groom, i), (gfloat) scale);
	}
	dress->detail = (LrgGroomDetail) detail;
	g_set_weak_pointer (&dress->editor, lrg_editor_server_get_editor (server));
	if (node != NULL)
	{
		dress->node = g_strdup (lrg_node_get_guid (node));
		dress->asset = editor_asset_ref (server, dress->output);
	}
	name = g_path_get_basename (dress->output);
	label = g_strdup_printf ("Groom %s", name);
	return editor_job_reply (lrg_editor_job_start (lrg_editor_server_get_editor (server), "groom.apply", label,
	                                               dress_run, dress, dress_done, &local), local, error);

fail:
	dress_free (dress);
	return NULL;
}

static JsonNode *
m_groom_info (LrgEditorServer  *server,
              JsonObject       *params,
              gpointer          user_data,
              GError          **error)
{
	g_autofree gchar    *path = NULL;
	g_autoptr(GError)    local = NULL;
	g_autoptr(LrgGroom)  groom = NULL;
	g_autofree gchar    *name = NULL;
	JsonObject          *o;
	JsonArray           *layers;
	guint                i;

	if (!sp_in_file (server, params, "path", TRUE, &path, error))
		return NULL;
	groom = lrg_groom_new_from_file (path, &local);
	if (groom == NULL)
		return sp_fail (error, local);
	o = json_object_new ();
	layers = json_array_new ();
	g_object_get (groom, "name", &name, NULL);
	json_object_set_string_member (o, "path", path);
	json_object_set_string_member (o, "name", name != NULL ? name : "");
	for (i = 0; i < lrg_groom_get_n_layers (groom); i++)
	{
		g_autofree gchar *layer_name = NULL;
		LrgGroomKind      kind = LRG_GROOM_KIND_HAIR;
		gboolean          enabled = TRUE;
		JsonObject       *layer = json_object_new ();

		g_object_get (lrg_groom_get_layer (groom, i), "name", &layer_name, "kind", &kind, "enabled", &enabled, NULL);
		json_object_set_string_member (layer, "name", layer_name != NULL ? layer_name : "");
		json_object_set_string_member (layer, "kind", sp_nick (LRG_TYPE_GROOM_KIND, (gint) kind));
		json_object_set_boolean_member (layer, "enabled", enabled);
		json_array_add_object_element (layers, layer);
	}
	json_object_set_array_member (o, "layers", layers);
	return sp_node (o);
}

/* ==========================================================================
 * texture.* and backdrop.*
 * ========================================================================== */

static JsonNode *
m_texture_presets (LrgEditorServer  *server,
                   JsonObject       *params,
                   gpointer          user_data,
                   GError          **error)
{
	GEnumClass *klass = g_type_class_ref (LRG_TYPE_PROCEDURAL_PRESET);
	JsonObject *o = json_object_new ();
	JsonArray  *a = json_array_new ();
	guint       i, k;

	for (i = 0; i < klass->n_values; i++)
	{
		g_autoptr(LrgProceduralTexture) texture =
			lrg_procedural_texture_new_preset ((LrgProceduralPreset) klass->values[i].value);
		g_auto(GStrv)                   names = lrg_procedural_texture_list_parameters (texture);
		JsonObject                     *preset = json_object_new ();
		JsonArray                      *list = json_array_new ();

		for (k = 0; names != NULL && names[k] != NULL; k++)
			json_array_add_string_element (list, names[k]);
		json_object_set_string_member (preset, "name", klass->values[i].value_nick);
		json_object_set_array_member (preset, "parameters", list);
		json_array_add_object_element (a, preset);
	}
	g_type_class_unref (klass);
	json_object_set_array_member (o, "presets", a);
	return sp_node (o);
}

typedef struct
{
	LrgProceduralTexture *texture;
	gchar                *directory;
	gchar                *mesh;
	guint                 width;
	guint                 height;
} TextureBake;

static void
texture_bake_free (gpointer data)
{
	TextureBake *bake = data;

	g_clear_object (&bake->texture);
	g_free (bake->directory);
	g_free (bake->mesh);
	g_free (bake);
}

static void
note_file (JsonObject  *result,
           const gchar *key,
           const gchar *path)
{
	if (path != NULL && g_file_test (path, G_FILE_TEST_IS_REGULAR))
		json_object_set_string_member (result, key, path);
}

static gboolean
texture_bake_run (LrgEditorJob  *job,
                  GCancellable  *cancellable,
                  gpointer       user_data,
                  GError       **error)
{
	TextureBake           *bake = user_data;
	const gchar           *name = lrg_procedural_texture_get_name (bake->texture);
	g_autoptr(LrgMaterial) material = NULL;
	g_autofree gchar      *file = NULL;
	g_autofree gchar      *path = NULL;
	JsonObject            *result;
	guint                  i;

	lrg_editor_job_report (job, 0.1, "Evaluating");
	if (bake->mesh == NULL)
	{
		material = lrg_procedural_texture_save_material (bake->texture, bake->directory, bake->width, bake->height,
		                                                 error);
		if (material == NULL)
			return FALSE;
	}
	else
	{
		static const struct { LrgProceduralChannel channel; LrgMaterialSlot slot; const gchar *suffix; } maps[] = {
			{ LRG_PROCEDURAL_CHANNEL_COLOR, LRG_MATERIAL_SLOT_ALBEDO, "albedo" },
			{ LRG_PROCEDURAL_CHANNEL_ORM, LRG_MATERIAL_SLOT_ORM, "orm" }
		};
		g_autoptr(Model) model = editor_model_load (bake->mesh, error);

		if (model == NULL)
			return FALSE;
		if (!lrg_mesh_data_has_attribute (model->mesh, LRG_MESH_ATTRIBUTE_UV))
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "%s has no uvs: build it with 'unwrap'",
			             bake->mesh);
			return FALSE;
		}
		material = lrg_material_new ();
		lrg_material_set_name (material, name);
		lrg_material_set_metallic (material, 1.0f);
		lrg_material_set_roughness (material, 1.0f);
		for (i = 0; i < G_N_ELEMENTS (maps); i++)
		{
			g_autoptr(GrlImage) image = lrg_procedural_texture_render_mesh_image (bake->texture, model->mesh,
				maps[i].channel, bake->width, bake->height, 8, error);
			g_autofree gchar   *base = g_strdup_printf ("%s-%s.png", name, maps[i].suffix);
			g_autofree gchar   *out = g_build_filename (bake->directory, base, NULL);

			if (image == NULL)
				return FALSE;
			if (!grl_image_export (image, out))
			{
				g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Cannot write %s", out);
				return FALSE;
			}
			lrg_material_set_texture_ref (material, maps[i].slot, base);
			if (g_cancellable_set_error_if_cancelled (cancellable, error))
				return FALSE;
			lrg_editor_job_report (job, 0.1 + 0.4 * (gdouble) (i + 1), "Evaluating");
		}
	}
	/* the images lie beside the material: refer to them by name, so that the
	 * folder can move */
	for (i = 0; i < LRG_MATERIAL_N_SLOTS; i++)
	{
		const gchar *ref = lrg_material_get_texture_ref (material, (LrgMaterialSlot) i);

		if (ref != NULL)
		{
			g_autofree gchar *base = g_path_get_basename (ref);

			lrg_material_set_texture_ref (material, (LrgMaterialSlot) i, base);
		}
	}
	file = g_strconcat (name, ".rmat", NULL);
	path = g_build_filename (bake->directory, file, NULL);
	if (!lrg_material_save_to_file (material, path, error))
		return FALSE;
	result = json_object_new ();
	json_object_set_string_member (result, "output", path);
	for (i = 0; i < LRG_MATERIAL_N_SLOTS; i++)
	{
		const gchar      *ref = lrg_material_get_texture_ref (material, (LrgMaterialSlot) i);
		g_autofree gchar *full = ref != NULL ? g_build_filename (bake->directory, ref, NULL) : NULL;

		note_file (result, sp_nick (LRG_TYPE_MATERIAL_SLOT, (gint) i), full);
	}
	json_object_set_int_member (result, "width", bake->width);
	json_object_set_int_member (result, "height", bake->height);
	lrg_editor_job_set_result (job, sp_node (result));
	return TRUE;
}

/* A name that is safe as part of a file name. */
static gboolean
plain_name (const gchar *name)
{
	return name != NULL && *name != '\0' && *name != '.' && strpbrk (name, "/\\") == NULL;
}

static JsonNode *
m_texture_bake (LrgEditorServer  *server,
                JsonObject       *params,
                gpointer          user_data,
                GError          **error)
{
	TextureBake       *bake = g_new0 (TextureBake, 1);
	g_autoptr(GError)  local = NULL;
	g_autofree gchar  *label = NULL;
	const gchar       *directory;
	const gchar       *name;
	gint               size = 1024, width, height, seed = 0, samples = 1;
	gboolean           tileable = TRUE;

	if (!read_texture (server, params, "texture", TRUE, &bake->texture, error) ||
	    !sp_str (params, "output", TRUE, &directory, error) || !sp_str (params, "name", FALSE, &name, error) ||
	    !sp_int (params, "size", 1, MAX_TEXTURE, &size, error))
		goto fail;
	width = height = size;
	if (!sp_int (params, "width", 1, MAX_TEXTURE, &width, error) ||
	    !sp_int (params, "height", 1, MAX_TEXTURE, &height, error) ||
	    !sp_int (params, "seed", 0, G_MAXINT, &seed, error) || !sp_int (params, "samples", 1, 8, &samples, error) ||
	    !sp_bool (params, "tileable", &tileable, error) ||
	    !sp_in_file (server, params, "mesh", FALSE, &bake->mesh, error))
		goto fail;
	if (name != NULL && !plain_name (name))
	{
		sp_bad (error, "name", "a plain name, without slashes");
		goto fail;
	}
	if (name != NULL)
		lrg_procedural_texture_set_name (bake->texture, name);
	else if (!plain_name (lrg_procedural_texture_get_name (bake->texture)))
		lrg_procedural_texture_set_name (bake->texture, "texture");
	if (sp_has (params, "seed"))
		lrg_procedural_texture_set_seed (bake->texture, (guint) seed);
	if (sp_has (params, "samples"))
		lrg_procedural_texture_set_samples (bake->texture, (guint) samples);
	/* a preset repeats unless told otherwise; a file says so itself */
	if (sp_has (params, "tileable") || !ends_with (json_object_get_string_member (params, "texture"), ".yaml"))
		lrg_procedural_texture_set_tileable (bake->texture, tileable);
	bake->width = (guint) width;
	bake->height = (guint) height;
	bake->directory = sp_resolve (server, directory);
	if (g_mkdir_with_parents (bake->directory, 0755) != 0)
	{
		sp_bad (error, "output", "a directory that can be made");
		goto fail;
	}
	label = g_strdup_printf ("Bake texture %s", lrg_procedural_texture_get_name (bake->texture));
	return editor_job_reply (lrg_editor_job_start (lrg_editor_server_get_editor (server), "texture.bake", label,
	                                               texture_bake_run, bake, texture_bake_free, &local), local, error);

fail:
	texture_bake_free (bake);
	return NULL;
}

typedef struct
{
	LrgBackdrop *backdrop;
	guint        width;
	gchar       *output;
	gchar       *preview;
} BackdropBake;

static void
backdrop_bake_free (gpointer data)
{
	BackdropBake *bake = data;

	g_clear_object (&bake->backdrop);
	g_free (bake->output);
	g_free (bake->preview);
	g_free (bake);
}

static JsonArray *
floats_json (const gfloat *v,
             guint         n)
{
	JsonArray *a = json_array_new ();
	guint      i;

	for (i = 0; i < n; i++)
		json_array_add_double_element (a, v[i]);
	return a;
}

static gboolean
backdrop_bake_run (LrgEditorJob  *job,
                   GCancellable  *cancellable,
                   gpointer       user_data,
                   GError       **error)
{
	BackdropBake             *bake = user_data;
	g_autoptr(LrgHdrImage)    image = NULL;
	g_autoptr(LrgHdrCanvas)   canvas = NULL;
	g_autoptr(GrlImage)       shown = NULL;
	JsonObject               *result;
	gfloat                    v[3];

	lrg_editor_job_report (job, 0.1, "Drawing");
	image = lrg_backdrop_render (bake->backdrop, bake->width);
	if (image == NULL)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, "The backdrop could not be drawn");
		return FALSE;
	}
	if (g_cancellable_set_error_if_cancelled (cancellable, error))
		return FALSE;
	lrg_editor_job_report (job, 0.9, "Writing");
	if (!lrg_hdr_image_save_to_file (image, bake->output, error))
		return FALSE;
	canvas = lrg_hdr_canvas_new_from_hdr_image (image);
	shown = lrg_hdr_canvas_to_image (canvas, LRG_TONEMAP_OPERATOR_ACES, 0.0f, TRUE);
	lrg_editor_job_set_preview (job, shown);
	if (bake->preview != NULL && !grl_image_export (shown, bake->preview))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Cannot write %s", bake->preview);
		return FALSE;
	}
	result = json_object_new ();
	json_object_set_string_member (result, "output", bake->output);
	if (bake->preview != NULL)
		json_object_set_string_member (result, "preview", bake->preview);
	json_object_set_int_member (result, "width", lrg_hdr_image_get_width (image));
	json_object_set_int_member (result, "height", lrg_hdr_image_get_height (image));
	lrg_backdrop_get_sun_direction (bake->backdrop, v);
	json_object_set_array_member (result, "sun_direction", floats_json (v, 3));
	lrg_backdrop_get_sun_color (bake->backdrop, v);
	json_object_set_array_member (result, "sun_color", floats_json (v, 3));
	lrg_editor_job_set_result (job, sp_node (result));
	return TRUE;
}

static JsonNode *
m_backdrop_bake (LrgEditorServer  *server,
                 JsonObject       *params,
                 gpointer          user_data,
                 GError          **error)
{
	static const gchar *const keys[] = {
		"seed", "time_of_day", "latitude", "sun_heading", "cloud_cover", "haze", "snow", "exposure", "auto_exposure",
		"include_sun", "samples", NULL
	};
	static const gchar *const hdr[] = { ".hdr", NULL };
	static const gchar *const png[] = { ".png", NULL };
	BackdropBake             *bake = g_new0 (BackdropBake, 1);
	g_autoptr(GError)         local = NULL;
	g_autofree gchar         *label = NULL;
	g_autofree gchar         *name = NULL;
	gint                      sky = LRG_BACKDROP_SKY_CLEAR, scenery = LRG_BACKDROP_SCENERY_MEADOW, width = 2048;

	if (!sp_enum (params, "sky", LRG_TYPE_BACKDROP_SKY, &sky, error) ||
	    !sp_enum (params, "scenery", LRG_TYPE_BACKDROP_SCENERY, &scenery, error) ||
	    !sp_int (params, "width", 16, 8192, &width, error))
		goto fail;
	bake->backdrop = lrg_backdrop_new ((LrgBackdropSky) sky, (LrgBackdropScenery) scenery);
	if (!params_to_props (params, G_OBJECT (bake->backdrop), keys, error) ||
	    !sp_out_file (server, params, "output", TRUE, hdr, &bake->output, error) ||
	    !sp_out_file (server, params, "preview", FALSE, png, &bake->preview, error))
		goto fail;
	bake->width = (guint) width;
	name = g_path_get_basename (bake->output);
	label = g_strdup_printf ("Bake backdrop %s", name);
	return editor_job_reply (lrg_editor_job_start (lrg_editor_server_get_editor (server), "backdrop.bake", label,
	                                               backdrop_bake_run, bake, backdrop_bake_free, &local), local, error);

fail:
	backdrop_bake_free (bake);
	return NULL;
}

/* ==========================================================================
 * sprite.bake
 * ========================================================================== */

typedef struct
{
	LrgSpriteBaker *baker;
	gchar          *name;
	gchar          *output;
	LrgEditorJob   *job;
} SpriteBake;

static void
sprite_bake_free (gpointer data)
{
	SpriteBake *bake = data;

	g_clear_object (&bake->baker);
	g_free (bake->name);
	g_free (bake->output);
	g_free (bake);
}

static void
on_sprite_progress (LrgSpriteBaker *baker,
                    gdouble         fraction,
                    SpriteBake     *bake)
{
	lrg_editor_job_report (bake->job, 0.95 * fraction, "Drawing");
}

static gboolean
sprite_bake_run (LrgEditorJob  *job,
                 GCancellable  *cancellable,
                 gpointer       user_data,
                 GError       **error)
{
	SpriteBake                *bake = user_data;
	g_autoptr(LrgSpriteSheet)  sheet = NULL;
	g_autoptr(LrgPalette)      palette = NULL;
	JsonObject                *result;
	JsonArray                 *names;
	const gchar *const        *warnings;
	gint                       width = 0, height = 0, px = 0, py = 0;
	guint                      c, d;
	gfloat                     scale;

	bake->job = job;
	g_signal_connect (bake->baker, "progress", G_CALLBACK (on_sprite_progress), bake);
	sheet = lrg_sprite_baker_bake (bake->baker, bake->name, cancellable, error);
	if (sheet == NULL || !lrg_sprite_baker_save (bake->baker, sheet, NULL, bake->output, error))
		return FALSE;
	lrg_editor_job_set_preview (job, lrg_sprite_baker_get_image (bake->baker));
	scale = lrg_sprite_baker_get_layout (bake->baker, &width, &height, &px, &py);
	palette = lrg_sprite_baker_get_palette (bake->baker);

	result = json_object_new ();
	names = json_array_new ();
	json_object_set_string_member (result, "output", bake->output);
	json_object_set_string_member (result, "image", lrg_sprite_baker_get_image_path (bake->baker));
	if (lrg_sprite_baker_get_normal_image_path (bake->baker) != NULL)
		json_object_set_string_member (result, "normal_image", lrg_sprite_baker_get_normal_image_path (bake->baker));
	if (lrg_sprite_baker_get_emissive_image_path (bake->baker) != NULL)
		json_object_set_string_member (result, "emissive_image",
		                               lrg_sprite_baker_get_emissive_image_path (bake->baker));
	json_object_set_int_member (result, "frames", lrg_sprite_sheet_get_frame_count (sheet));
	json_object_set_int_member (result, "frame_width", width);
	json_object_set_int_member (result, "frame_height", height);
	json_object_set_int_member (result, "directions", lrg_sprite_baker_get_n_directions (bake->baker));
	json_object_set_double_member (result, "pixels_per_unit", scale);
	json_object_set_int_member (result, "colors", palette != NULL ? lrg_palette_get_n_colors (palette) : 0);
	for (c = 0; ; c++)
	{
		g_autofree gchar *first = lrg_sprite_baker_get_animation_name (bake->baker, c, 0);

		if (first == NULL)
			break;
		for (d = 0; d < lrg_sprite_baker_get_n_directions (bake->baker); d++)
		{
			g_autofree gchar *animation = lrg_sprite_baker_get_animation_name (bake->baker, c, d);

			json_array_add_string_element (names, animation);
		}
	}
	json_object_set_array_member (result, "animations", names);
	warnings = lrg_sprite_baker_get_warnings (bake->baker);
	if (warnings[0] != NULL)
	{
		names = json_array_new ();
		for (c = 0; warnings[c] != NULL; c++)
			json_array_add_string_element (names, warnings[c]);
		json_object_set_array_member (result, "warnings", names);
	}
	lrg_editor_job_set_result (job, sp_node (result));
	return TRUE;
}

/* "clips": names, or {name, source, frames, fps, loop}. */
static gboolean
read_clips (JsonObject      *params,
            LrgSpriteBaker  *baker,
            GError         **error)
{
	static const gchar *const want = "an array of clip names or of {name, source, frames, fps, loop}";
	g_auto(GStrv)             source_clips = lrg_sprite_baker_get_source_clips (baker);
	JsonArray                *a;
	guint                     i;

	if (!sp_has (params, "clips"))
	{
		/* everything the model can do */
		for (i = 0; source_clips != NULL && source_clips[i] != NULL; i++)
			lrg_sprite_baker_add_clip (baker, source_clips[i], NULL, strcmp (source_clips[i], "frames") == 0 ? 0 : 8,
			                           0.0f, TRUE);
		return TRUE;
	}
	if (!JSON_NODE_HOLDS_ARRAY (json_object_get_member (params, "clips")))
		return sp_bad (error, "clips", want);
	a = json_object_get_array_member (params, "clips");
	for (i = 0; i < json_array_get_length (a); i++)
	{
		JsonNode    *e = json_array_get_element (a, i);
		const gchar *name = NULL, *source = NULL;
		gint         frames = 8;
		gdouble      fps = 0.0;
		gboolean     loop = TRUE;

		if (JSON_NODE_HOLDS_VALUE (e) && json_node_get_value_type (e) == G_TYPE_STRING)
			name = json_node_get_string (e);
		else if (!JSON_NODE_HOLDS_OBJECT (e))
			return sp_bad (error, "clips", want);
		else if (!sp_str (json_node_get_object (e), "name", TRUE, &name, error) ||
		         !sp_str (json_node_get_object (e), "source", FALSE, &source, error) ||
		         !sp_int (json_node_get_object (e), "frames", 0, 1024, &frames, error) ||
		         !sp_num (json_node_get_object (e), "fps", 0.0, 1000.0, &fps, error) ||
		         !sp_bool (json_node_get_object (e), "loop", &loop, error))
			return FALSE;
		if (!lrg_sprite_baker_add_clip (baker, name, source, (guint) frames, (gfloat) fps, loop))
			return sp_bad (error, "clips", "a list without the same name twice");
	}
	return TRUE;
}

static JsonNode *
m_sprite_bake (LrgEditorServer  *server,
               JsonObject       *params,
               gpointer          user_data,
               GError          **error)
{
	static const gchar *const keys[] = {
		"view", "pitch", "direction_offset", "front", "frame_width", "frame_height", "pixels_per_unit", "margin",
		"supersample", "coverage", "bands", "contrast", "hue_shift", "shadows", "dither", "outline", "outline_color",
		"outline_tint", "depth_edges", "normal_edges", "object_edges", "palette_size", "pixel_lock", "snap_details",
		"in_place", "stabilize", "cleanup", "normal_map", "emissive_map", "columns", "padding", NULL
	};
	static const gchar *const exts[] = { ".rsprite", ".yaml", NULL };
	SpriteBake               *bake = g_new0 (SpriteBake, 1);
	g_autofree gchar         *path = NULL;
	g_autofree gchar         *label = NULL;
	g_autofree gchar         *stem = NULL;
	g_autoptr(LrgPalette)     palette = NULL;
	g_autoptr(GError)         local = NULL;
	gint                      directions = 8;
	gfloat                    v[3];
	gboolean                  found = FALSE;

	if (!sp_in_file (server, params, "path", TRUE, &path, error) ||
	    !sp_out_file (server, params, "output", TRUE, exts, &bake->output, error) ||
	    !sp_int (params, "directions", 1, LRG_SPRITE_BAKER_MAX_DIRECTIONS, &directions, error) ||
	    !read_palette (server, params, "palette", &palette, error))
		goto fail;
	bake->baker = lrg_sprite_baker_new ();
	g_object_set (bake->baker, "frame-width", 64u, "frame-height", 64u, NULL);
	if (!params_to_props (params, G_OBJECT (bake->baker), keys, error))
		goto fail;
	lrg_sprite_baker_set_directions (bake->baker, (guint) directions);
	if (sp_has (params, "angles"))
	{
		JsonNode  *n = json_object_get_member (params, "angles");
		JsonArray *a = JSON_NODE_HOLDS_ARRAY (n) ? json_node_get_array (n) : NULL;
		gfloat     angles[LRG_SPRITE_BAKER_MAX_DIRECTIONS];
		guint      count = a != NULL ? json_array_get_length (a) : 0;

		if (count < 1 || count > LRG_SPRITE_BAKER_MAX_DIRECTIONS ||
		    !sp_vec (params, "angles", count, angles, NULL, error))
		{
			g_clear_error (error);
			sp_bad (error, "angles", "an array of 1 to 64 numbers");
			goto fail;
		}
		lrg_sprite_baker_set_direction_angles (bake->baker, angles, count);
	}
	if (!sp_vec (params, "light", 3, v, &found, error))
		goto fail;
	if (found)
		lrg_sprite_baker_set_light_direction (bake->baker, v[0], v[1], v[2]);
	if (!sp_vec (params, "pivot", 3, v, &found, error))
		goto fail;
	if (found)
		lrg_sprite_baker_set_pivot (bake->baker, v[0], v[1], v[2]);
	if ((palette != NULL && !lrg_sprite_baker_set_palette (bake->baker, palette, &local)) ||
	    !lrg_sprite_baker_set_model_file (bake->baker, path, &local))
	{
		sp_fail (error, local);
		goto fail;
	}
	if (!read_clips (params, bake->baker, error))
		goto fail;
	stem = g_strndup (bake->output, (gsize) (strrchr (bake->output, '.') - bake->output));
	bake->name = g_path_get_basename (stem);
	label = g_strdup_printf ("Bake sprites %s", bake->name);
	return editor_job_reply (lrg_editor_job_start (lrg_editor_server_get_editor (server), "sprite.bake", label,
	                                               sprite_bake_run, bake, sprite_bake_free, &local), local, error);

fail:
	sprite_bake_free (bake);
	return NULL;
}

/* ==========================================================================
 * generate.*
 * ========================================================================== */

#define GENERATOR_OFF \
	"Asset generation is off. Set 'asset-generator' in the editor's preferences: ai:PROVIDER (openai, gemini, grok, " \
	"openai-compatible), the YAML description of a service, or mock"

/* The generator of the preferences; NULL without an error when it is off. */
static LrgAssetGenerator *
make_generator (LrgEditorServer  *server,
                GError          **error)
{
	const gchar *spec = lrg_editor_server_get_asset_generator (server);

	if (spec == NULL)
		return NULL;
	if (strcmp (spec, "mock") == 0)
		return LRG_ASSET_GENERATOR (lrg_mock_asset_generator_new ());
	if (g_str_has_prefix (spec, "ai:"))
		return (LrgAssetGenerator *) lrg_ai_asset_generator_new (spec + 3, error);
	return (LrgAssetGenerator *) lrg_http_asset_generator_new_from_file (spec, error);
}

static JsonNode *
m_generate_status (LrgEditorServer  *server,
                   JsonObject       *params,
                   gpointer          user_data,
                   GError          **error)
{
	g_autoptr(GError)            local = NULL;
	g_autoptr(LrgAssetGenerator) generator = make_generator (server, &local);
	GEnumClass                  *klass = g_type_class_ref (LRG_TYPE_ASSET_KIND);
	JsonObject                  *o = json_object_new ();
	JsonArray                   *kinds = json_array_new ();
	guint                        i;

	json_object_set_boolean_member (o, "enabled", generator != NULL);
	if (generator != NULL)
	{
		json_object_set_string_member (o, "generator", lrg_asset_generator_get_name (generator));
		if (LRG_IS_HTTP_ASSET_GENERATOR (generator))
			json_object_set_string_member (o, "endpoint", lrg_http_asset_generator_get_endpoint (
				LRG_HTTP_ASSET_GENERATOR (generator)));
		for (i = 0; i < klass->n_values; i++)
			if (lrg_asset_generator_supports_kind (generator, (LrgAssetKind) klass->values[i].value))
				json_array_add_string_element (kinds, klass->values[i].value_nick);
	}
	else
		json_object_set_string_member (o, "reason", local != NULL ? local->message : GENERATOR_OFF);
	json_object_set_array_member (o, "kinds", kinds);
	g_type_class_unref (klass);
	return sp_node (o);
}

typedef struct
{
	LrgEditorJob *job;
	gchar        *directory;
	gchar        *name;
} Generation;

static void
on_generation_progress (LrgAssetProgress *progress,
                        gdouble           fraction,
                        const gchar      *stage,
                        LrgEditorJob     *job)
{
	lrg_editor_job_report (job, fraction, stage);
}

static void
on_generated (GObject      *source,
              GAsyncResult *res,
              gpointer      user_data)
{
	Generation                   *g = user_data;
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgGeneratedAsset)  asset = NULL;
	g_autofree gchar             *path = NULL;

	asset = lrg_asset_generator_generate_finish (LRG_ASSET_GENERATOR (source), res, &error);
	if (asset != NULL)
		path = lrg_generated_asset_save (asset, g->directory, g->name, &error);
	if (path != NULL)
	{
		JsonObject       *result = json_object_new ();
		g_autofree gchar *record = g_strconcat (path, LRG_ASSET_PROVENANCE_SUFFIX, NULL);
		GrlImage         *image = lrg_generated_asset_get_image (asset);

		json_object_set_string_member (result, "output", path);
		json_object_set_string_member (result, "provenance", record);
		json_object_set_string_member (result, "kind",
		                               sp_nick (LRG_TYPE_ASSET_KIND, lrg_generated_asset_get_kind (asset)));
		json_object_set_string_member (result, "licence", lrg_generated_asset_get_licence (asset));
		if (image != NULL)
		{
			json_object_set_int_member (result, "width", grl_image_get_width (image));
			json_object_set_int_member (result, "height", grl_image_get_height (image));
			lrg_editor_job_set_preview (g->job, image);
		}
		lrg_editor_job_set_result (g->job, sp_node (result));
	}
	lrg_editor_job_finish (g->job, error);
	g_object_unref (g->job);
	g_free (g->directory);
	g_free (g->name);
	g_free (g);
}

static JsonNode *
m_generate_start (LrgEditorServer  *server,
                  JsonObject       *params,
                  gpointer          user_data,
                  GError          **error)
{
	static const gchar *const     request_keys[] = { "width", "height", "source_width", "source_height", NULL };
	static const gchar *const     cleanup_keys[] = { "seamless", "trim", "padding", "pixel_art", "pixel_colors", NULL };
	static const gchar *const     texts[] = { "negative_prompt", "style", "template", "model", "licence", NULL };
	g_autoptr(LrgAssetGenerator)  generator = NULL;
	g_autoptr(LrgAssetRequest)    request = NULL;
	g_autoptr(LrgAssetCleanup)    cleanup = NULL;
	g_autoptr(LrgAssetProgress)   progress = NULL;
	g_autoptr(LrgPalette)         palette = NULL;
	g_autoptr(GError)             local = NULL;
	g_autofree gchar             *label = NULL;
	g_autofree gchar             *reference = NULL;
	const gchar                  *prompt, *name, *directory;
	LrgEditorJob                 *job;
	Generation                   *g;
	gint                          kind = LRG_ASSET_KIND_SPRITE;
	gint                          seed = -1;
	guint                         i;

	generator = make_generator (server, &local);
	if (generator == NULL)
	{
		if (local != NULL)
			return sp_fail (error, local);
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, GENERATOR_OFF);
		return NULL;
	}
	if (!sp_enum (params, "kind", LRG_TYPE_ASSET_KIND, &kind, error) ||
	    !sp_str (params, "prompt", FALSE, &prompt, error) || !sp_str (params, "name", FALSE, &name, error) ||
	    !sp_str (params, "output", TRUE, &directory, error) ||
	    !sp_in_file (server, params, "reference", FALSE, &reference, error) ||
	    !read_palette (server, params, "palette", &palette, error) ||
	    !sp_int (params, "seed", -1, G_MAXINT, &seed, error))
		return NULL;
	if (!lrg_asset_generator_supports_kind (generator, (LrgAssetKind) kind))
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS,
		             "The generator '%s' makes no %s", lrg_asset_generator_get_name (generator),
		             sp_nick (LRG_TYPE_ASSET_KIND, kind));
		return NULL;
	}
	request = lrg_asset_request_new ((LrgAssetKind) kind, prompt);
	g_object_set (request, "seed", (gint64) seed, NULL);
	if (!params_to_props (params, G_OBJECT (request), request_keys, error))
		return NULL;
	for (i = 0; texts[i] != NULL; i++)
	{
		g_autofree gchar *prop = g_strdelimit (g_strdup (texts[i]), "_", '-');
		const gchar      *text;

		if (!sp_str (params, texts[i], FALSE, &text, error))
			return NULL;
		if (text != NULL)
			g_object_set (request, prop, text, NULL);
	}
	if (reference != NULL && !lrg_asset_request_add_reference_file (request, reference, NULL, &local))
		return sp_fail (error, local);
	cleanup = lrg_asset_cleanup_new_for_kind ((LrgAssetKind) kind);
	if (!params_to_props (params, G_OBJECT (cleanup), cleanup_keys, error))
		return NULL;
	if (palette != NULL)
	{
		lrg_asset_cleanup_set_palette (cleanup, palette);
		if (!sp_has (params, "pixel_art"))
			g_object_set (cleanup, "pixel-art", TRUE, NULL);
	}
	lrg_asset_request_set_cleanup (request, cleanup);
	if (!lrg_asset_request_validate (request, &local))
		return sp_fail (error, local);

	label = g_strdup_printf ("Generate %s", name != NULL ? name : prompt != NULL ? prompt : "an asset");
	job = lrg_editor_job_begin (lrg_editor_server_get_editor (server), "generate.start", label, &local);
	if (job == NULL)
		return sp_fail (error, local);
	g = g_new0 (Generation, 1);
	g->job = g_object_ref (job);
	g->directory = sp_resolve (server, directory);
	g->name = g_strdup (name != NULL ? name : prompt != NULL ? prompt : sp_nick (LRG_TYPE_ASSET_KIND, kind));
	progress = lrg_asset_progress_new ();
	g_signal_connect_object (progress, "changed", G_CALLBACK (on_generation_progress), job, 0);
	lrg_asset_generator_generate_async (generator, request, progress, lrg_editor_job_get_cancellable (job),
	                                    on_generated, g);
	return editor_job_to_json (job);
}

/* ==========================================================================
 * Registration
 * ========================================================================== */

void
editor_server_register_studio (LrgEditorServer *self)
{
	static const struct
	{
		const gchar           *name;
		LrgEditorServerMethod  func;
	} table[] = {
		{ "job.list", m_job_list },
		{ "job.status", m_job_status },
		{ "job.cancel", m_job_cancel },
		{ "mesh.build", m_mesh_build },
		{ "mesh.profile", m_mesh_profile },
		{ "mesh.export", m_mesh_export },
		{ "mesh.info", m_mesh_info },
		{ "groom.apply", m_groom_apply },
		{ "groom.info", m_groom_info },
		{ "texture.presets", m_texture_presets },
		{ "texture.bake", m_texture_bake },
		{ "backdrop.bake", m_backdrop_bake },
		{ "sprite.bake", m_sprite_bake },
		{ "generate.status", m_generate_status },
		{ "generate.start", m_generate_start },
	};
	gsize i;

	for (i = 0; i < G_N_ELEMENTS (table); i++)
		lrg_editor_server_register_method (self, table[i].name, table[i].func, NULL, NULL);
}
