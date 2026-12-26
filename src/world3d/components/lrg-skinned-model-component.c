/* lrg-skinned-model-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSkinnedModelComponent: clip playback through an #LrgModelAnimator and
 * a posed model render item.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-skinned-model-component.h"
#include "../lrg-world3d-renderer-private.h"
#include "../../graphics/lrg-gpu-skin-private.h"
#include "../lrg-entity3d.h"
#include "../../core/lrg-asset-manager.h"

struct _LrgSkinnedModelComponent
{
	LrgComponent       parent_instance;

	gchar             *model_path;
	LrgAssetManager   *asset_manager;
	LrgModelAnimator  *animator;
	gboolean           animator_explicit;
	gboolean           load_failed;
	LrgModelAnimState  state;

	gchar             *clip;
	gboolean           clip_dirty;   /* apply the requested clip next update */
	gfloat             speed;
	gboolean           loop;
	gboolean           playing;
	gfloat             crossfade;

	gfloat             color[4];
	gboolean           cast_shadows;
	gboolean           receive_shadows;
	gint               layer;
	LrgMaterial       *material;      /* nullable */
	GPtrArray         *submesh;       /* LrgMaterial* or NULL per mesh index */

	/* 0.9.0: external pose */
	LrgSkeleton       *skeleton;      /* nullable */
	LrgSkinnedMesh    *skinned_mesh;  /* nullable */
	GArray            *palette;       /* gfloat, 16 per bone; empty = playback */
	guint              palette_serial;
	guint              skinned_serial;  /* palette the model was last skinned with */
	GrlModel          *skinned_model;   /* the model that serial belongs to */

	/* 0.34: posed on the graphics card */
	gboolean           gpu_skinning;
	LrgGpuSkin        *gpu_skin;        /* nullable */
	GrlModel          *gpu_model;       /* the model it belongs to, or that cannot (a reference) */

	/* the part of the resting body each bone moves, for the bounds of a pose */
	GrlModel          *boxed_model;     /* the model they belong to (a reference) */
	BoundingBox       *bone_boxes;      /* N_BOXES; min above max: moves nothing */

	/* simpler, for ray traced reflections */
	GrlModel          *stand_in;        /* nullable */
	GPtrArray         *stand_in_materials;

	/* posed vertices and normals of meshes without buffers of their own for them */
	GArray            *posed[2];        /* of gfloat, nullable */
};

/* a mesh names its bones with a byte; one more for meshes without bones */
#define N_BOXES (257)

G_DEFINE_FINAL_TYPE (LrgSkinnedModelComponent, lrg_skinned_model_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_MODEL_PATH,
	PROP_ASSET_MANAGER,
	PROP_ANIMATOR,
	PROP_CLIP,
	PROP_SPEED,
	PROP_LOOP,
	PROP_PLAYING,
	PROP_CROSSFADE,
	PROP_COLOR_R,
	PROP_COLOR_G,
	PROP_COLOR_B,
	PROP_COLOR_A,
	PROP_CAST_SHADOWS,
	PROP_RECEIVE_SHADOWS,
	PROP_LAYER,
	PROP_MATERIAL,
	PROP_SKELETON,
	PROP_SKINNED_MESH,
	PROP_GPU_SKINNING,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * Helpers
 * ========================================================================== */

/* Loads the model and its clips through the asset manager once and wraps
 * them in an animator. */
static void
ensure_animator (LrgSkinnedModelComponent *self)
{
	g_autoptr(GError) error = NULL;
	GrlModel         *model;
	GPtrArray        *clips;

	if (self->animator != NULL || self->model_path == NULL || self->asset_manager == NULL ||
	    self->load_failed)
		return;

	model = lrg_asset_manager_load_model (self->asset_manager, self->model_path, &error);
	if (model != NULL)
		clips = lrg_asset_manager_load_model_animations (self->asset_manager, self->model_path, &error);
	else
		clips = NULL;
	if (model == NULL || clips == NULL)
	{
		g_debug ("LrgSkinnedModelComponent: cannot load '%s': %s", self->model_path,
		         error != NULL ? error->message : "unknown error");
		self->load_failed = TRUE;
		return;
	}
	self->animator = lrg_model_animator_new (model, clips);
	lrg_model_anim_state_reset (&self->state);
	self->clip_dirty = TRUE;
}

/* Drops an animator created from the model path (not an explicit one). */
static void
drop_loaded_animator (LrgSkinnedModelComponent *self)
{
	if (!self->animator_explicit)
		g_clear_object (&self->animator);
	self->load_failed = FALSE;
	lrg_model_anim_state_reset (&self->state);
	self->clip_dirty = TRUE;
}

/* Switches the state to the requested clip (crossfading) if it changed. */
static gboolean
apply_clip (LrgSkinnedModelComponent *self)
{
	gint index;

	if (self->animator == NULL)
		return FALSE;
	self->clip_dirty = FALSE;
	index = (self->clip != NULL) ? lrg_model_animator_find_clip (self->animator, self->clip) : -1;
	if (index < 0 && self->clip != NULL)
		return FALSE;
	return lrg_model_animator_play (self->animator, &self->state, index, self->loop,
	                                (gdouble) self->crossfade);
}

/* ==========================================================================
 * LrgComponent vfuncs
 * ========================================================================== */

/* Advances the playback by @delta times the speed. */
static void
lrg_skinned_model_component_update (LrgComponent *component,
                                    gfloat        delta)
{
	LrgSkinnedModelComponent *self = LRG_SKINNED_MODEL_COMPONENT (component);

	ensure_animator (self);
	if (self->animator == NULL || self->palette->len > 0)
		return;
	if (self->clip_dirty)
		apply_clip (self);
	if (!self->playing)
		return;
	self->state.rate = (gdouble) self->speed;
	lrg_model_animator_advance (self->animator, &self->state, (gdouble) delta);
}

static void
drop_gpu_skin (LrgSkinnedModelComponent *self)
{
	g_clear_pointer (&self->gpu_skin, _lrg_gpu_skin_free);
	g_clear_object (&self->gpu_model);
}

static void
box_add (BoundingBox *box,
         Vector3      at)
{
	box->min.x = MIN (box->min.x, at.x);
	box->min.y = MIN (box->min.y, at.y);
	box->min.z = MIN (box->min.z, at.z);
	box->max.x = MAX (box->max.x, at.x);
	box->max.y = MAX (box->max.y, at.y);
	box->max.z = MAX (box->max.z, at.z);
}

static Vector3
transformed (const Matrix *m,
             Vector3       at)
{
	Vector3 out;

	out.x = m->m0 * at.x + m->m4 * at.y + m->m8 * at.z + m->m12;
	out.y = m->m1 * at.x + m->m5 * at.y + m->m9 * at.z + m->m13;
	out.z = m->m2 * at.x + m->m6 * at.y + m->m10 * at.z + m->m14;
	return out;
}

/* Finds what each bone of @model moves. */
static void
measure_bones (LrgSkinnedModelComponent *self,
               GrlModel                 *grl,
               const Model              *model)
{
	gint i, v, k;

	g_set_object (&self->boxed_model, grl);
	if (self->bone_boxes == NULL)
		self->bone_boxes = g_new (BoundingBox, N_BOXES);
	for (i = 0; i < N_BOXES; i++)
	{
		self->bone_boxes[i].min.x = self->bone_boxes[i].min.y = self->bone_boxes[i].min.z = G_MAXFLOAT;
		self->bone_boxes[i].max.x = self->bone_boxes[i].max.y = self->bone_boxes[i].max.z = -G_MAXFLOAT;
	}
	for (i = 0; i < model->meshCount; i++)
	{
		const Mesh *mesh = &model->meshes[i];
		gboolean    boned = mesh->boneIndices != NULL && mesh->boneWeights != NULL;

		for (v = 0; mesh->vertices != NULL && v < mesh->vertexCount; v++)
		{
			const Vector3 at = { mesh->vertices[3 * v], mesh->vertices[3 * v + 1], mesh->vertices[3 * v + 2] };
			gfloat        sum = 0.0f;

			for (k = 0; boned && k < 4; k++)
			{
				if (mesh->boneWeights[4 * v + k] <= 0.0f)
					continue;
				sum += mesh->boneWeights[4 * v + k];
				box_add (&self->bone_boxes[mesh->boneIndices[4 * v + k]], at);
			}
			if (!boned)
				box_add (&self->bone_boxes[N_BOXES - 1], at);
			else if (sum <= 0.0f)
				box_add (&self->bone_boxes[mesh->boneIndices[4 * v]], at);
		}
	}
}

/* A box around the pose of the palette.  A vertex lies between the places its
 * bones take it to, so the moved boxes of all bones hold the whole body,
 * whichever bone carries it away. */
static gboolean
pose_bounds (LrgSkinnedModelComponent *self,
             GrlModel                 *grl,
             LrgBoundingBox3D         *out)
{
	const Model  *model = (const Model *) grl_model_get_handle (grl);
	const gfloat *palette = (const gfloat *) (gpointer) self->palette->data;
	const guint   n_bones = self->palette->len / 16;
	BoundingBox   all = { { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT }, { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT } };
	guint         i, corner;

	if (model == NULL)
		return FALSE;
	if (self->boxed_model != grl)
		measure_bones (self, grl, model);
	for (i = 0; i < N_BOXES; i++)
	{
		const BoundingBox *box = &self->bone_boxes[i];
		const gfloat      *m = i < n_bones && i < N_BOXES - 1 ? palette + 16 * i : NULL;

		if (box->min.x > box->max.x)
			continue;
		for (corner = 0; corner < 8; corner++)
		{
			const gfloat x = (corner & 1) != 0 ? box->max.x : box->min.x;
			const gfloat y = (corner & 2) != 0 ? box->max.y : box->min.y;
			const gfloat z = (corner & 4) != 0 ? box->max.z : box->min.z;
			Vector3      at = { x, y, z };

			/* a joint without a bone stays where it is */
			if (m != NULL)
			{
				at.x = m[0] * x + m[4] * y + m[8] * z + m[12];
				at.y = m[1] * x + m[5] * y + m[9] * z + m[13];
				at.z = m[2] * x + m[6] * y + m[10] * z + m[14];
			}
			box_add (&all, transformed (&model->transform, at));
		}
	}
	if (all.min.x > all.max.x)
		return FALSE;
	out->min.x = all.min.x;
	out->min.y = all.min.y;
	out->min.z = all.min.z;
	out->max.x = all.max.x;
	out->max.y = all.max.y;
	out->max.z = all.max.z;
	return TRUE;
}

static gboolean
lrg_skinned_model_component_get_bounds (LrgComponent     *component,
                                        LrgBoundingBox3D *out_local)
{
	LrgSkinnedModelComponent *self = LRG_SKINNED_MODEL_COMPONENT (component);
	GrlModel                 *model = lrg_skinned_model_component_get_model (self);
	GrlBoundingBox           *box;

	if (model == NULL)
		return FALSE;
	if (self->palette->len > 0 && pose_bounds (self, model, out_local))
		return TRUE;
	box = grl_model_get_bounding_box (model);
	if (box == NULL)
		return FALSE;
	out_local->min = box->min;
	out_local->max = box->max;
	grl_bounding_box_free (box);
	return TRUE;
}

/* Free function of the submesh array, whose holes are NULL. */
static void
unref_nullable (gpointer object)
{
	if (object != NULL)
		g_object_unref (object);
}

/* Colour, material and material flags of one item: the component colour
 * (times the material's base colour) and, with a material, the flags its
 * render queue, cull mode and shading model imply. */
static void
item_set_material (LrgSkinnedModelComponent *self,
                   LrgRenderItem            *item,
                   LrgMaterial              *material)
{
	guint flags = (guint) item->flags;
	guint k;

	memcpy (item->color, self->color, sizeof item->color);
	item->material = material;
	if (material == NULL)
	{
		if (self->color[3] < 1.0f)
			flags |= LRG_RENDER_ITEM_FLAG_TRANSPARENT;
		item->flags = (LrgRenderItemFlags) flags;
		return;
	}
	{
		gfloat base[4];

		lrg_material_get_base_color (material, base);
		for (k = 0; k < 4; k++)
			item->color[k] *= base[k];
	}
	switch (lrg_material_resolve_render_queue (material))
	{
	case LRG_MATERIAL_RENDER_QUEUE_TRANSPARENT:
		flags |= LRG_RENDER_ITEM_FLAG_TRANSPARENT;
		break;
	case LRG_MATERIAL_RENDER_QUEUE_CUTOUT:
		flags |= LRG_RENDER_ITEM_FLAG_CUTOUT;
		break;
	case LRG_MATERIAL_RENDER_QUEUE_AUTO:
	case LRG_MATERIAL_RENDER_QUEUE_OPAQUE:
	default:
		if (self->color[3] < 1.0f)
			flags |= LRG_RENDER_ITEM_FLAG_TRANSPARENT;
		break;
	}
	if (lrg_material_get_cull_mode (material) == LRG_MATERIAL_CULL_NONE)
		flags |= LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED;
	if (lrg_material_get_shading_model (material) == LRG_SHADING_MODEL_UNLIT)
		flags |= LRG_RENDER_ITEM_FLAG_UNLIT;
	item->flags = (LrgRenderItemFlags) flags;
}

void
_lrg_skinned_model_component_pose_mesh (LrgSkinnedModelComponent *self)
{
	if (self->skinned_mesh != NULL && self->palette->len > 0 &&
	    self->palette->len >= 16 * lrg_skinned_mesh_get_bone_count (self->skinned_mesh))
		lrg_skinned_mesh_set_palette (self->skinned_mesh, (const gfloat *) (gpointer) self->palette->data);
}

/* Draws the skinned mesh of a CUSTOM item with the component's palette. */
static void
draw_skinned_mesh (const LrgRenderItem *item,
                   LrgRenderCategory    category,
                   gpointer             pass_data)
{
	LrgSkinnedModelComponent *self = LRG_SKINNED_MODEL_COMPONENT (item->user_data);
	GrlMatrix                 m;
	const gfloat             *w = item->world_matrix;

	if (self->skinned_mesh == NULL)
		return;
	_lrg_skinned_model_component_pose_mesh (self);
	lrg_skinned_mesh_set_tint (self->skinned_mesh,
	                           (guint8) (CLAMP (item->color[0], 0.0f, 1.0f) * 255.0f),
	                           (guint8) (CLAMP (item->color[1], 0.0f, 1.0f) * 255.0f),
	                           (guint8) (CLAMP (item->color[2], 0.0f, 1.0f) * 255.0f),
	                           (guint8) (CLAMP (item->color[3], 0.0f, 1.0f) * 255.0f));
	/* column-major float[16] into GrlMatrix fields (no memcpy) */
	m.m0 = w[0];  m.m1 = w[1];  m.m2 = w[2];  m.m3 = w[3];
	m.m4 = w[4];  m.m5 = w[5];  m.m6 = w[6];  m.m7 = w[7];
	m.m8 = w[8];  m.m9 = w[9];  m.m10 = w[10]; m.m11 = w[11];
	m.m12 = w[12]; m.m13 = w[13]; m.m14 = w[14]; m.m15 = w[15];
	lrg_skinned_mesh_draw (self->skinned_mesh, &m);
}

/* One CUSTOM item for the skinned mesh (no model). */
static void
collect_skinned_mesh (LrgSkinnedModelComponent *self,
                      LrgEntity3D              *entity,
                      LrgRenderList            *list)
{
	LrgRenderItem item;
	gfloat        mn[3], mx[3];
	guint         flags = LRG_RENDER_ITEM_FLAG_NONE;

	lrg_render_item_init_for_entity (&item, entity, LRG_COMPONENT (self));
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.draw_func = draw_skinned_mesh;
	item.user_data = self;
	item.user_data_destroy = NULL;
	if (self->cast_shadows)
		flags |= LRG_RENDER_ITEM_FLAG_CAST_SHADOW;
	if (self->receive_shadows)
		flags |= LRG_RENDER_ITEM_FLAG_RECEIVE_SHADOW;
	item.flags = (LrgRenderItemFlags) (flags | LRG_RENDER_ITEM_FLAG_UNLIT);
	memcpy (item.color, self->color, sizeof item.color);
	if (self->layer >= 0)
		item.layer = (guint) self->layer;
	if (self->palette->len > 0)
		lrg_skinned_mesh_set_palette (self->skinned_mesh, (const gfloat *) (gpointer) self->palette->data);
	if (lrg_skinned_mesh_get_skinned_bounds (self->skinned_mesh, mn, mx))
	{
		LrgBoundingBox3D local;

		local.min.x = mn[0];
		local.min.y = mn[1];
		local.min.z = mn[2];
		local.max.x = mx[0];
		local.max.y = mx[1];
		local.max.z = mx[2];
		lrg_render_item_set_local_bounds (&item, &local);
	}
	if (lrg_render_list_accepts (list, &item))
		lrg_render_list_add (list, &item);
}

static gfloat *
posed_buffer (LrgSkinnedModelComponent *self,
              guint                     which,
              gint                      n_vertices)
{
	if (self->posed[which] == NULL)
		self->posed[which] = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_array_set_size (self->posed[which], (guint) n_vertices * 3);
	return (gfloat *) (gpointer) self->posed[which]->data;
}

/* The vertices and normals of @mesh in the pose of @pal: the same math as
 * raylib's CPU skinning, from our palette instead of a clip. */
static void
pose_vertices (const Mesh   *mesh,
               const gfloat *pal,
               guint         n_bones,
               gfloat       *posed,
               gfloat       *posed_normals)
{
	gint v, k;

	for (v = 0; v < mesh->vertexCount; v++)
	{
		const gfloat *p = &mesh->vertices[3 * v];
		const gfloat *nrm = mesh->normals != NULL ? &mesh->normals[3 * v] : NULL;
		gfloat        op[3] = { 0.0f, 0.0f, 0.0f }, on[3] = { 0.0f, 0.0f, 0.0f };
		gfloat        total = 0.0f;

		for (k = 0; k < 4; k++)
		{
			gfloat        w = mesh->boneWeights[4 * v + k];
			guint         b = mesh->boneIndices[4 * v + k];
			const gfloat *m;

			if (w <= 0.0f || b >= n_bones)
				continue;
			m = pal + 16 * b;
			op[0] += w * (m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12]);
			op[1] += w * (m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13]);
			op[2] += w * (m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]);
			if (nrm != NULL)
			{
				/* rigid bones: the upper 3x3 is a rotation (scale is renormalised) */
				on[0] += w * (m[0] * nrm[0] + m[4] * nrm[1] + m[8] * nrm[2]);
				on[1] += w * (m[1] * nrm[0] + m[5] * nrm[1] + m[9] * nrm[2]);
				on[2] += w * (m[2] * nrm[0] + m[6] * nrm[1] + m[10] * nrm[2]);
			}
			total += w;
		}
		if (total <= 0.0f)
		{
			op[0] = p[0];
			op[1] = p[1];
			op[2] = p[2];
			if (nrm != NULL)
			{
				on[0] = nrm[0];
				on[1] = nrm[1];
				on[2] = nrm[2];
			}
		}
		posed[3 * v] = op[0];
		posed[3 * v + 1] = op[1];
		posed[3 * v + 2] = op[2];
		if (nrm != NULL)
		{
			gfloat l = sqrtf (on[0] * on[0] + on[1] * on[1] + on[2] * on[2]);

			if (l > 1e-8f)
			{
				on[0] /= l;
				on[1] /= l;
				on[2] /= l;
			}
			posed_normals[3 * v] = on[0];
			posed_normals[3 * v + 1] = on[1];
			posed_normals[3 * v + 2] = on[2];
		}
	}
}

/* CPU-skins every skinned mesh of @model with the palette and re-uploads the
 * position and normal buffers. */
static gboolean
skin_model_with_palette (LrgSkinnedModelComponent *self,
                         GrlModel                 *grl)
{
	Model        *model = (Model *) grl_model_get_handle (grl);
	const gfloat *pal = (const gfloat *) (gpointer) self->palette->data;
	guint         n_bones = self->palette->len / 16;
	gint          mi;

	if (model == NULL)
		return FALSE;
	if (self->skinned_model == grl && self->skinned_serial == self->palette_serial)
		return FALSE;
	if (self->gpu_skinning && n_bones <= LRG_GPU_SKIN_MAX_BONES)
	{
		if (self->gpu_model != grl)
		{
			drop_gpu_skin (self);
			self->gpu_model = g_object_ref (grl);
			self->gpu_skin = _lrg_gpu_skin_new (model);
		}
		if (self->gpu_skin != NULL)
		{
			_lrg_gpu_skin_run (self->gpu_skin, pal, n_bones);
			self->skinned_model = grl;
			self->skinned_serial = self->palette_serial;
			return TRUE;
		}
	}

	for (mi = 0; mi < model->meshCount; mi++)
	{
		Mesh   *mesh = &model->meshes[mi];
		gfloat *posed, *posed_normals;

		if (mesh->boneIndices == NULL || mesh->boneWeights == NULL || mesh->vertices == NULL)
			continue;
		/* not put into the mesh: a model made of borrowed meshes would never
		 * free them */
		posed = mesh->animVertices != NULL ? mesh->animVertices : posed_buffer (self, 0, mesh->vertexCount);
		posed_normals = mesh->animNormals != NULL ? mesh->animNormals : posed_buffer (self, 1, mesh->vertexCount);
		pose_vertices (mesh, pal, n_bones, posed, posed_normals);
		if (mesh->vboId != NULL && mesh->vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_POSITION] != 0)
		{
			rlUpdateVertexBuffer (mesh->vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_POSITION], posed,
			                      mesh->vertexCount * 3 * (gint) sizeof (float), 0);
			if (mesh->normals != NULL && mesh->vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_NORMAL] != 0)
				rlUpdateVertexBuffer (mesh->vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_NORMAL], posed_normals,
				                      mesh->vertexCount * 3 * (gint) sizeof (float), 0);
		}
	}
	self->skinned_model = grl;
	self->skinned_serial = self->palette_serial;
	return TRUE;
}

void
_lrg_skinned_model_component_set_stand_in (LrgSkinnedModelComponent *self,
                                           GrlModel                 *model,
                                           GPtrArray                *materials)
{
	g_set_object (&self->stand_in, model);
	g_clear_pointer (&self->stand_in_materials, g_ptr_array_unref);
	if (materials != NULL)
		self->stand_in_materials = g_ptr_array_ref (materials);
}

GrlModel *
_lrg_skinned_model_component_get_stand_in (LrgSkinnedModelComponent  *self,
                                           GPtrArray                **out_materials)
{
	*out_materials = self->stand_in_materials;
	return self->stand_in;
}

void
_lrg_skinned_model_component_mesh_changed (LrgSkinnedModelComponent *self,
                                           GrlModel                 *model,
                                           gint                      mesh_index)
{
	const Model *handle = (const Model *) grl_model_get_handle (model);

	if (handle == NULL || mesh_index < 0 || mesh_index >= handle->meshCount)
		return;
	/* a skin that is made later reads the mesh as it is then */
	if (self->gpu_skin != NULL && self->gpu_model == model)
		_lrg_gpu_skin_change_rest (self->gpu_skin, mesh_index, &handle->meshes[mesh_index]);
	self->skinned_model = NULL;
}

gboolean
_lrg_skinned_model_component_pose_on_cpu (LrgSkinnedModelComponent *self,
                                          gconstpointer             mesh_data,
                                          gfloat                   *positions,
                                          gfloat                   *normals)
{
	const Mesh *mesh = (const Mesh *) mesh_data;

	/* what is posed on the processor has its pose already */
	if (self->gpu_skin == NULL || self->palette->len == 0 || mesh->boneIndices == NULL || mesh->boneWeights == NULL ||
	    mesh->vertices == NULL)
		return FALSE;
	pose_vertices (mesh, (const gfloat *) (gpointer) self->palette->data, self->palette->len / 16, positions, normals);
	return TRUE;
}

/* One MODEL item with the animator's model, posed for this component. */
static void
lrg_skinned_model_component_collect_render (LrgComponent  *component,
                                            LrgRenderList *list)
{
	LrgSkinnedModelComponent *self = LRG_SKINNED_MODEL_COMPONENT (component);
	LrgEntity3D              *entity = lrg_component_get_entity (component);
	GrlModel                 *model;
	LrgRenderItem             item;
	LrgBoundingBox3D          local;
	guint                     flags = LRG_RENDER_ITEM_FLAG_NONE;

	if (entity == NULL)
		return;
	model = lrg_skinned_model_component_get_model (self);
	if (model == NULL)
	{
		if (self->skinned_mesh != NULL)
			collect_skinned_mesh (self, entity, list);
		return;
	}

	lrg_skinned_model_component_apply_pose (self);

	lrg_render_item_init_for_entity (&item, entity, component);
	item.kind = LRG_RENDER_ITEM_MODEL;
	item.model = model;
	item.mesh_index = -1;
	if (self->cast_shadows)
		flags |= LRG_RENDER_ITEM_FLAG_CAST_SHADOW;
	if (self->receive_shadows)
		flags |= LRG_RENDER_ITEM_FLAG_RECEIVE_SHADOW;
	item.flags = (LrgRenderItemFlags) flags;
	item_set_material (self, &item, self->material);
	if (self->layer >= 0)
		item.layer = (guint) self->layer;
	item.sort_key = ((guint64) LRG_RENDER_ITEM_MODEL << 56) |
	                ((guint64) (guintptr) model & G_GUINT64_CONSTANT (0x00ffffffffffffff));
	if (lrg_skinned_model_component_get_bounds (component, &local))
		lrg_render_item_set_local_bounds (&item, &local);

	/* Submesh materials: one posed item per mesh. */
	if (self->submesh != NULL && self->submesh->len > 0)
	{
		gint n = grl_model_get_mesh_count (model);
		gint i;

		for (i = 0; i < n; i++)
		{
			LrgRenderItem sub = item;
			LrgMaterial  *m = lrg_skinned_model_component_get_submesh_material (self, (guint) i);

			sub.mesh_index = i;
			sub.flags = (LrgRenderItemFlags) flags;
			item_set_material (self, &sub, m != NULL ? m : self->material);
			if (lrg_render_list_accepts (list, &sub))
				lrg_render_list_add (list, &sub);
		}
		return;
	}

	if (lrg_render_list_accepts (list, &item))
		lrg_render_list_add (list, &item);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_skinned_model_component_dispose (GObject *object)
{
	LrgSkinnedModelComponent *self = LRG_SKINNED_MODEL_COMPONENT (object);

	drop_gpu_skin (self);
	g_clear_object (&self->boxed_model);
	g_clear_pointer (&self->bone_boxes, g_free);
	_lrg_skinned_model_component_set_stand_in (self, NULL, NULL);
	g_clear_object (&self->animator);
	g_clear_object (&self->skeleton);
	g_clear_object (&self->skinned_mesh);
	g_clear_object (&self->material);
	g_clear_pointer (&self->submesh, g_ptr_array_unref);
	g_clear_object (&self->asset_manager);

	G_OBJECT_CLASS (lrg_skinned_model_component_parent_class)->dispose (object);
}

static void
lrg_skinned_model_component_finalize (GObject *object)
{
	LrgSkinnedModelComponent *self = LRG_SKINNED_MODEL_COMPONENT (object);

	g_free (self->model_path);
	g_free (self->clip);
	g_array_unref (self->palette);
	g_clear_pointer (&self->posed[0], g_array_unref);
	g_clear_pointer (&self->posed[1], g_array_unref);

	G_OBJECT_CLASS (lrg_skinned_model_component_parent_class)->finalize (object);
}

/* Stores a float and notifies when it changed. */
static void
set_float (LrgSkinnedModelComponent *self,
           gfloat                   *slot,
           gfloat                    value,
           guint                     prop)
{
	if (*slot == value)
		return;
	*slot = value;
	g_object_notify_by_pspec (G_OBJECT (self), properties[prop]);
}

/* Stores a boolean and notifies when it changed; TRUE on a change. */
static gboolean
set_bool (LrgSkinnedModelComponent *self,
          gboolean                 *slot,
          gboolean                  value,
          guint                     prop)
{
	value = !!value;
	if (*slot == value)
		return FALSE;
	*slot = value;
	g_object_notify_by_pspec (G_OBJECT (self), properties[prop]);
	return TRUE;
}

static void
lrg_skinned_model_component_get_property (GObject    *object,
                                          guint       prop_id,
                                          GValue     *value,
                                          GParamSpec *pspec)
{
	LrgSkinnedModelComponent *self = LRG_SKINNED_MODEL_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MODEL_PATH:      g_value_set_string (value, self->model_path); break;
	case PROP_ASSET_MANAGER:   g_value_set_object (value, self->asset_manager); break;
	case PROP_ANIMATOR:        g_value_set_object (value, self->animator); break;
	case PROP_CLIP:            g_value_set_string (value, self->clip); break;
	case PROP_SPEED:           g_value_set_float (value, self->speed); break;
	case PROP_LOOP:            g_value_set_boolean (value, self->loop); break;
	case PROP_PLAYING:         g_value_set_boolean (value, self->playing); break;
	case PROP_CROSSFADE:       g_value_set_float (value, self->crossfade); break;
	case PROP_COLOR_R:         g_value_set_float (value, self->color[0]); break;
	case PROP_COLOR_G:         g_value_set_float (value, self->color[1]); break;
	case PROP_COLOR_B:         g_value_set_float (value, self->color[2]); break;
	case PROP_COLOR_A:         g_value_set_float (value, self->color[3]); break;
	case PROP_CAST_SHADOWS:    g_value_set_boolean (value, self->cast_shadows); break;
	case PROP_RECEIVE_SHADOWS: g_value_set_boolean (value, self->receive_shadows); break;
	case PROP_LAYER:           g_value_set_int (value, self->layer); break;
	case PROP_MATERIAL:        g_value_set_object (value, self->material); break;
	case PROP_SKELETON:        g_value_set_object (value, self->skeleton); break;
	case PROP_SKINNED_MESH:    g_value_set_object (value, self->skinned_mesh); break;
	case PROP_GPU_SKINNING:    g_value_set_boolean (value, self->gpu_skinning); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_skinned_model_component_set_property (GObject      *object,
                                          guint         prop_id,
                                          const GValue *value,
                                          GParamSpec   *pspec)
{
	LrgSkinnedModelComponent *self = LRG_SKINNED_MODEL_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MODEL_PATH:
		lrg_skinned_model_component_set_model_path (self, g_value_get_string (value));
		break;
	case PROP_ASSET_MANAGER:
		lrg_skinned_model_component_set_asset_manager (self, g_value_get_object (value));
		break;
	case PROP_ANIMATOR:
		lrg_skinned_model_component_set_animator (self, g_value_get_object (value));
		break;
	case PROP_CLIP:
		lrg_skinned_model_component_set_clip (self, g_value_get_string (value));
		break;
	case PROP_SPEED:
		set_float (self, &self->speed, g_value_get_float (value), prop_id);
		break;
	case PROP_LOOP:
		/* The loop mode reaches the state with the next clip application */
		if (set_bool (self, &self->loop, g_value_get_boolean (value), prop_id))
			self->clip_dirty = TRUE;
		break;
	case PROP_PLAYING:
		set_bool (self, &self->playing, g_value_get_boolean (value), prop_id);
		break;
	case PROP_CROSSFADE:
		set_float (self, &self->crossfade, g_value_get_float (value), prop_id);
		break;
	case PROP_COLOR_R: set_float (self, &self->color[0], g_value_get_float (value), prop_id); break;
	case PROP_COLOR_G: set_float (self, &self->color[1], g_value_get_float (value), prop_id); break;
	case PROP_COLOR_B: set_float (self, &self->color[2], g_value_get_float (value), prop_id); break;
	case PROP_COLOR_A: set_float (self, &self->color[3], g_value_get_float (value), prop_id); break;
	case PROP_CAST_SHADOWS:
		set_bool (self, &self->cast_shadows, g_value_get_boolean (value), prop_id);
		break;
	case PROP_RECEIVE_SHADOWS:
		set_bool (self, &self->receive_shadows, g_value_get_boolean (value), prop_id);
		break;
	case PROP_LAYER:
		if (self->layer != g_value_get_int (value))
		{
			self->layer = g_value_get_int (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	case PROP_MATERIAL:
		lrg_skinned_model_component_set_material (self, g_value_get_object (value));
		break;
	case PROP_SKELETON:
		lrg_skinned_model_component_set_skeleton (self, g_value_get_object (value));
		break;
	case PROP_SKINNED_MESH:
		lrg_skinned_model_component_set_skinned_mesh (self, g_value_get_object (value));
		break;
	case PROP_GPU_SKINNING:
		if (set_bool (self, &self->gpu_skinning, g_value_get_boolean (value), prop_id))
		{
			drop_gpu_skin (self);
			self->skinned_model = NULL;
		}
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_skinned_model_component_class_init (LrgSkinnedModelComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->dispose = lrg_skinned_model_component_dispose;
	object_class->finalize = lrg_skinned_model_component_finalize;
	object_class->get_property = lrg_skinned_model_component_get_property;
	object_class->set_property = lrg_skinned_model_component_set_property;

	component_class->update = lrg_skinned_model_component_update;
	component_class->collect_render = lrg_skinned_model_component_collect_render;
	component_class->get_bounds = lrg_skinned_model_component_get_bounds;

	/**
	 * LrgSkinnedModelComponent:model-path:
	 *
	 * The glTF/GLB model path or asset GUID.
	 */
	properties[PROP_MODEL_PATH] = g_param_spec_string ("model-path", NULL, "Model path", NULL, rw);

	/**
	 * LrgSkinnedModelComponent:asset-manager:
	 *
	 * The #LrgAssetManager the model loads through.
	 */
	properties[PROP_ASSET_MANAGER] =
		g_param_spec_object ("asset-manager", NULL, "Asset manager", LRG_TYPE_ASSET_MANAGER, rw);

	/**
	 * LrgSkinnedModelComponent:animator:
	 *
	 * The #LrgModelAnimator (explicit or created from the model path).
	 */
	properties[PROP_ANIMATOR] =
		g_param_spec_object ("animator", NULL, "Model animator", LRG_TYPE_MODEL_ANIMATOR, rw);

	/**
	 * LrgSkinnedModelComponent:clip:
	 *
	 * The clip name or alias to play.
	 */
	properties[PROP_CLIP] = g_param_spec_string ("clip", NULL, "Clip", NULL, rw);

	/**
	 * LrgSkinnedModelComponent:speed:
	 *
	 * Playback rate (negative plays backwards).
	 */
	properties[PROP_SPEED] = g_param_spec_float ("speed", NULL, "Playback speed", -100.0f, 100.0f,
	                                             1.0f, rw);

	/**
	 * LrgSkinnedModelComponent:loop:
	 *
	 * Whether the clip wraps around.
	 */
	properties[PROP_LOOP] = g_param_spec_boolean ("loop", NULL, "Loop", TRUE, rw);

	/**
	 * LrgSkinnedModelComponent:playing:
	 *
	 * Whether time advances (a paused model holds its pose).
	 */
	properties[PROP_PLAYING] = g_param_spec_boolean ("playing", NULL, "Playing", TRUE, rw);

	/**
	 * LrgSkinnedModelComponent:crossfade:
	 *
	 * Seconds of crossfade when the clip changes (0 cuts).
	 */
	properties[PROP_CROSSFADE] = g_param_spec_float ("crossfade", NULL, "Crossfade seconds", 0.0f,
	                                                 60.0f, 0.0f, rw);

	/**
	 * LrgSkinnedModelComponent:color-r:
	 *
	 * Tint red, 0 .. 1.
	 */
	properties[PROP_COLOR_R] = g_param_spec_float ("color-r", NULL, "Tint red", 0.0f, 1.0f, 1.0f, rw);

	/**
	 * LrgSkinnedModelComponent:color-g:
	 *
	 * Tint green, 0 .. 1.
	 */
	properties[PROP_COLOR_G] = g_param_spec_float ("color-g", NULL, "Tint green", 0.0f, 1.0f, 1.0f, rw);

	/**
	 * LrgSkinnedModelComponent:color-b:
	 *
	 * Tint blue, 0 .. 1.
	 */
	properties[PROP_COLOR_B] = g_param_spec_float ("color-b", NULL, "Tint blue", 0.0f, 1.0f, 1.0f, rw);

	/**
	 * LrgSkinnedModelComponent:color-a:
	 *
	 * Tint alpha, 0 .. 1.
	 */
	properties[PROP_COLOR_A] = g_param_spec_float ("color-a", NULL, "Tint alpha", 0.0f, 1.0f, 1.0f, rw);

	/**
	 * LrgSkinnedModelComponent:cast-shadows:
	 *
	 * Whether the model casts shadows.
	 */
	properties[PROP_CAST_SHADOWS] = g_param_spec_boolean ("cast-shadows", NULL, "Cast shadows",
	                                                      TRUE, rw);

	/**
	 * LrgSkinnedModelComponent:receive-shadows:
	 *
	 * Whether the model is shadowed.
	 */
	properties[PROP_RECEIVE_SHADOWS] = g_param_spec_boolean ("receive-shadows", NULL,
	                                                         "Receive shadows", TRUE, rw);

	/**
	 * LrgSkinnedModelComponent:layer:
	 *
	 * Render layer override 0 .. 31, or -1 to use the entity's layer.
	 */
	properties[PROP_LAYER] = g_param_spec_int ("layer", NULL, "Render layer (-1 entity)", -1, 31,
	                                           -1, rw);

	/**
	 * LrgSkinnedModelComponent:material:
	 *
	 * The #LrgMaterial the model draws with (unless a mesh has a submesh
	 * material), or %NULL for the model's own materials.
	 */
	properties[PROP_MATERIAL] = g_param_spec_object ("material", NULL, "Material",
	                                                 LRG_TYPE_MATERIAL, rw);

	/**
	 * LrgSkinnedModelComponent:skeleton:
	 *
	 * The model's skeleton (posed by an #LrgAnimatorComponent3D).
	 */
	properties[PROP_SKELETON] =
		g_param_spec_object ("skeleton", NULL, "Skeleton", LRG_TYPE_SKELETON, rw);

	/**
	 * LrgSkinnedModelComponent:skinned-mesh:
	 *
	 * An #LrgSkinnedMesh drawn when there is no model.
	 */
	properties[PROP_SKINNED_MESH] =
		g_param_spec_object ("skinned-mesh", NULL, "Skinned mesh", LRG_TYPE_SKINNED_MESH, rw);

	/**
	 * LrgSkinnedModelComponent:gpu-skinning:
	 *
	 * Bends a model that is posed by a palette (an #LrgAnimatorComponent3D)
	 * on the graphics card, once a frame, into the buffers every pass draws
	 * from.  Needs transform feedback and at most 256 bones; otherwise, and
	 * by default, the processor does it.  The model must not be shared with
	 * other components.
	 *
	 * Since: 0.34
	 */
	properties[PROP_GPU_SKINNING] =
		g_param_spec_boolean ("gpu-skinning", NULL, "Pose on the graphics card", FALSE, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_skinned_model_component_init (LrgSkinnedModelComponent *self)
{
	self->palette = g_array_new (FALSE, FALSE, sizeof (gfloat));
	lrg_model_anim_state_reset (&self->state);
	self->speed = 1.0f;
	self->loop = TRUE;
	self->playing = TRUE;
	self->color[0] = self->color[1] = self->color[2] = self->color[3] = 1.0f;
	self->cast_shadows = TRUE;
	self->receive_shadows = TRUE;
	self->layer = -1;
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgSkinnedModelComponent *
lrg_skinned_model_component_new (void)
{
	return (LrgSkinnedModelComponent *) g_object_new (LRG_TYPE_SKINNED_MODEL_COMPONENT, NULL);
}

LrgSkinnedModelComponent *
lrg_skinned_model_component_new_with_model (const gchar *model_path,
                                            const gchar *clip)
{
	return (LrgSkinnedModelComponent *) g_object_new (LRG_TYPE_SKINNED_MODEL_COMPONENT,
	                                                  "model-path", model_path, "clip", clip, NULL);
}

const gchar *
lrg_skinned_model_component_get_model_path (LrgSkinnedModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), NULL);

	return self->model_path;
}

void
lrg_skinned_model_component_set_model_path (LrgSkinnedModelComponent *self,
                                            const gchar              *model_path)
{
	g_return_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self));

	if (model_path != NULL && *model_path == '\0')
		model_path = NULL;
	if (g_strcmp0 (self->model_path, model_path) == 0)
		return;
	g_free (self->model_path);
	self->model_path = g_strdup (model_path);
	drop_loaded_animator (self);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_MODEL_PATH]);
}

void
lrg_skinned_model_component_set_asset_manager (LrgSkinnedModelComponent *self,
                                               LrgAssetManager          *manager)
{
	g_return_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self));
	g_return_if_fail (manager == NULL || LRG_IS_ASSET_MANAGER (manager));

	if (!g_set_object (&self->asset_manager, manager))
		return;
	drop_loaded_animator (self);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ASSET_MANAGER]);
}

LrgModelAnimator *
lrg_skinned_model_component_get_animator (LrgSkinnedModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), NULL);

	return self->animator;
}

void
lrg_skinned_model_component_set_animator (LrgSkinnedModelComponent *self,
                                          LrgModelAnimator         *animator)
{
	g_return_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self));
	g_return_if_fail (animator == NULL || LRG_IS_MODEL_ANIMATOR (animator));

	if (self->animator == animator && self->animator_explicit == (animator != NULL))
		return;
	g_set_object (&self->animator, animator);
	self->animator_explicit = (animator != NULL);
	self->load_failed = FALSE;
	lrg_model_anim_state_reset (&self->state);
	self->clip_dirty = TRUE;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ANIMATOR]);
}

const gchar *
lrg_skinned_model_component_get_clip (LrgSkinnedModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), NULL);

	return self->clip;
}

void
lrg_skinned_model_component_set_clip (LrgSkinnedModelComponent *self,
                                      const gchar              *clip)
{
	g_return_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self));

	if (clip != NULL && *clip == '\0')
		clip = NULL;
	if (g_strcmp0 (self->clip, clip) == 0)
		return;
	g_free (self->clip);
	self->clip = g_strdup (clip);
	self->clip_dirty = TRUE;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_CLIP]);
}

gboolean
lrg_skinned_model_component_play (LrgSkinnedModelComponent *self,
                                  const gchar              *clip,
                                  gboolean                  loop)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), FALSE);
	g_return_val_if_fail (clip != NULL, FALSE);

	g_object_freeze_notify (G_OBJECT (self));
	lrg_skinned_model_component_set_clip (self, clip);
	set_bool (self, &self->loop, loop, PROP_LOOP);
	set_bool (self, &self->playing, TRUE, PROP_PLAYING);
	g_object_thaw_notify (G_OBJECT (self));

	ensure_animator (self);
	return apply_clip (self);
}

const LrgModelAnimState *
lrg_skinned_model_component_get_state (LrgSkinnedModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), NULL);

	return &self->state;
}

void
lrg_skinned_model_component_set_state (LrgSkinnedModelComponent *self,
                                       const LrgModelAnimState  *state)
{
	g_return_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self));
	g_return_if_fail (state != NULL);

	ensure_animator (self);
	self->state = *state;
	self->clip_dirty = FALSE;
}

const gchar *
lrg_skinned_model_component_get_current_clip_name (LrgSkinnedModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), NULL);

	if (self->animator == NULL || self->state.clip < 0)
		return NULL;
	return lrg_model_animator_get_clip_name (self->animator, self->state.clip);
}

gboolean
lrg_skinned_model_component_is_finished (LrgSkinnedModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), FALSE);

	return self->animator != NULL && lrg_model_animator_is_finished (self->animator, &self->state);
}

GrlModel *
lrg_skinned_model_component_get_model (LrgSkinnedModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), NULL);

	return (self->animator != NULL) ? lrg_model_animator_get_model (self->animator) : NULL;
}

gboolean
lrg_skinned_model_component_apply_pose (LrgSkinnedModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), FALSE);

	if (self->animator == NULL)
		return FALSE;
	/* an external palette replaces the clip playback */
	if (self->palette->len > 0)
	{
		GrlModel *model = lrg_model_animator_get_model (self->animator);

		return model != NULL && skin_model_with_palette (self, model);
	}
	return lrg_model_animator_apply (self->animator, &self->state);
}

LrgMaterial *
lrg_skinned_model_component_get_material (LrgSkinnedModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), NULL);
	return self->material;
}

void
lrg_skinned_model_component_set_material (LrgSkinnedModelComponent *self,
                                          LrgMaterial              *material)
{
	g_return_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self));
	g_return_if_fail (material == NULL || LRG_IS_MATERIAL (material));

	if (g_set_object (&self->material, material))
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_MATERIAL]);
}

void
lrg_skinned_model_component_set_submesh_material (LrgSkinnedModelComponent *self,
                                                  guint                     index,
                                                  LrgMaterial              *material)
{
	g_return_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self));
	g_return_if_fail (material == NULL || LRG_IS_MATERIAL (material));
	g_return_if_fail (index < 4096);

	if (self->submesh == NULL)
	{
		if (material == NULL)
			return;
		self->submesh = g_ptr_array_new_with_free_func (unref_nullable);
	}
	while (self->submesh->len <= index)
		g_ptr_array_add (self->submesh, NULL);
	unref_nullable (g_ptr_array_index (self->submesh, index));
	g_ptr_array_index (self->submesh, index) = material != NULL ? g_object_ref (material) : NULL;
	/* trailing empty entries do not count */
	while (self->submesh->len > 0 && g_ptr_array_index (self->submesh, self->submesh->len - 1) == NULL)
		g_ptr_array_set_size (self->submesh, self->submesh->len - 1);
}

LrgMaterial *
lrg_skinned_model_component_get_submesh_material (LrgSkinnedModelComponent *self,
                                                  guint                     index)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), NULL);

	if (self->submesh == NULL || index >= self->submesh->len)
		return NULL;
	return g_ptr_array_index (self->submesh, index);
}

guint
lrg_skinned_model_component_get_n_submesh_materials (LrgSkinnedModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), 0);
	return self->submesh != NULL ? self->submesh->len : 0;
}

/* ==========================================================================
 * 0.9.0: external pose
 * ========================================================================== */

LrgSkeleton *
lrg_skinned_model_component_get_skeleton (LrgSkinnedModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), NULL);
	return self->skeleton;
}

void
lrg_skinned_model_component_set_skeleton (LrgSkinnedModelComponent *self,
                                          LrgSkeleton              *skeleton)
{
	g_return_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self));
	g_return_if_fail (skeleton == NULL || LRG_IS_SKELETON (skeleton));
	if (g_set_object (&self->skeleton, skeleton))
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SKELETON]);
}

LrgSkinnedMesh *
lrg_skinned_model_component_get_skinned_mesh (LrgSkinnedModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), NULL);
	return self->skinned_mesh;
}

void
lrg_skinned_model_component_set_skinned_mesh (LrgSkinnedModelComponent *self,
                                              LrgSkinnedMesh           *mesh)
{
	g_return_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self));
	g_return_if_fail (mesh == NULL || LRG_IS_SKINNED_MESH (mesh));
	if (g_set_object (&self->skinned_mesh, mesh))
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SKINNED_MESH]);
}

void
lrg_skinned_model_component_set_palette (LrgSkinnedModelComponent *self,
                                         const gfloat             *palette,
                                         guint                     n_bones)
{
	g_return_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self));

	if (palette == NULL || n_bones == 0)
	{
		g_array_set_size (self->palette, 0);
		/* back to playback: the animator must pose again */
		if (self->animator != NULL)
			lrg_model_animator_invalidate (self->animator);
		self->skinned_model = NULL;
		return;
	}
	g_array_set_size (self->palette, 16 * n_bones);
	memcpy (self->palette->data, palette, 16 * n_bones * sizeof (gfloat));
	self->palette_serial++;
	if (self->skinned_mesh != NULL && n_bones >= lrg_skinned_mesh_get_bone_count (self->skinned_mesh))
		lrg_skinned_mesh_set_palette (self->skinned_mesh, palette);
}

const gfloat *
lrg_skinned_model_component_get_palette (LrgSkinnedModelComponent *self,
                                         guint                    *out_n_bones)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), NULL);
	if (out_n_bones != NULL)
		*out_n_bones = self->palette->len / 16;
	return self->palette->len > 0 ? (const gfloat *) (gpointer) self->palette->data : NULL;
}

guint
lrg_skinned_model_component_get_palette_serial (LrgSkinnedModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_SKINNED_MODEL_COMPONENT (self), 0);
	return self->palette_serial;
}
