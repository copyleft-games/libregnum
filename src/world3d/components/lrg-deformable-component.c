/* lrg-deformable-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDeformableComponent. Joining (first fixed update): a subdivided box
 * of the cube mesh renderer's size x the entity's scale, the material,
 * the entity's rigid body when it has one (else a static hull body of
 * its own at the entity's pose), and the mesh added to the world's
 * destruction world. The mesh renderer is turned off; collect_render
 * draws the dented mesh with the entity's rigid world matrix.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>

#include "lrg-deformable-component.h"
#include "lrg-mesh-renderer-component.h"
#include "lrg-rigid-body-component.h"
#include "../lrg-entity3d.h"
#include "../lrg-world3d.h"
#include "../../substance/lrg-made-of-private.h"
#include "../../destruction/lrg-destruction-world.h"
#include "../../destruction/lrg-destruction-material.h"
#include "../../destruction/lrg-destructible.h"

struct _LrgDeformableComponent
{
	LrgComponent       parent_instance;

	gchar             *material;
	gboolean           material_given;
	guint              subdivisions;
	LrgDeformableMesh *mesh;
	LrgComponent      *disabled;
};

enum
{
	PROP_0,
	PROP_MATERIAL,
	PROP_SUBDIVISIONS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

G_DEFINE_FINAL_TYPE (LrgDeformableComponent, lrg_deformable_component, LRG_TYPE_COMPONENT)

/* rigid_matrix:
 * The entity's world matrix without scale, and the scale. */
static void
rigid_matrix (LrgEntity3D *entity,
              gfloat      *rigid,
              gfloat      *scale)
{
	const gfloat *m = lrg_entity3d_peek_world_matrix (entity);
	guint         c;

	memcpy (rigid, m, 16 * sizeof (gfloat));
	for (c = 0; c < 3; c++)
	{
		gfloat len = sqrtf (m[4 * c] * m[4 * c] + m[4 * c + 1] * m[4 * c + 1] + m[4 * c + 2] * m[4 * c + 2]);

		scale[c] = len;
		if (len > 0.0f)
		{
			rigid[4 * c] /= len;
			rigid[4 * c + 1] /= len;
			rigid[4 * c + 2] /= len;
		}
	}
}

gboolean
lrg_deformable_component_join (LrgDeformableComponent  *self,
                               GError                 **error)
{
	LrgEntity3D                      *entity;
	LrgWorld3D                       *world;
	LrgMeshRendererComponent         *cube;
	LrgRigidBodyComponent            *body;
	g_autoptr(LrgDestructionMaterial) material = NULL;
	g_autoptr(LrgDeformableMesh)      mesh = NULL;
	g_autofree gchar                 *id = NULL;
	gfloat                            rigid[16];
	gfloat                            scale[3];
	gfloat                            size[3];
	gfloat                            half[3];
	guint                             k;

	g_return_val_if_fail (LRG_IS_DEFORMABLE_COMPONENT (self), FALSE);

	if (self->mesh != NULL)
		return TRUE;
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	if (entity == NULL || world == NULL)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "deformable3d joins once its entity is in a world");
		return FALSE;
	}
	cube = (LrgMeshRendererComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	if (cube == NULL || lrg_mesh_renderer_component_get_mesh_asset (cube) != NULL ||
	    lrg_mesh_renderer_component_get_mesh_data (cube) != NULL ||
	    lrg_mesh_renderer_component_get_primitive (cube) != LRG_PRIMITIVE_CUBE)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "deformable3d needs a cube mesh renderer on its entity");
		return FALSE;
	}
	/* a material given by hand counts, then what the entity is made of */
	if (!self->material_given)
		material = _lrg_made_of_breaks_as (entity);
	if (material == NULL)
		material = g_str_has_suffix (self->material, ".rdmat") ? lrg_destruction_material_new_from_file (self->material, error)
		                                                       : lrg_destruction_material_new_preset (self->material, error);
	if (material == NULL)
		return FALSE;
	_lrg_made_of_note_entity (G_OBJECT (material), entity);
	rigid_matrix (entity, rigid, scale);
	lrg_mesh_renderer_component_get_size (cube, size);
	for (k = 0; k < 3; k++)
		half[k] = 0.5f * size[k] * scale[k];
	id = g_strdup_printf ("deformable/%s", lrg_entity3d_get_guid (entity) != NULL ? lrg_entity3d_get_guid (entity)
	                                                                                 : "entity");
	mesh = lrg_deformable_mesh_new (id, material);
	if (!lrg_deformable_mesh_set_box (mesh, half, self->subdivisions, error))
		return FALSE;
	lrg_deformable_mesh_set_transform (mesh, rigid);
	body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	if (body != NULL && lrg_rigid_body_component_get_body_id (body) != G_MAXUINT)
		lrg_deformable_mesh_set_body (mesh, lrg_rigid_body_component_get_body_id (body));
	if (!lrg_destruction_world_add (lrg_world3d_get_destruction (world), LRG_DESTRUCTIBLE (mesh), error))
		return FALSE;
	self->mesh = g_steal_pointer (&mesh);
	if (lrg_component_get_enabled (LRG_COMPONENT (cube)))
	{
		lrg_component_set_enabled (LRG_COMPONENT (cube), FALSE);
		self->disabled = LRG_COMPONENT (cube);
	}
	return TRUE;
}

static void
lrg_deformable_component_fixed_update (LrgComponent *component,
                                       gfloat        delta)
{
	LrgDeformableComponent *self = LRG_DEFORMABLE_COMPONENT (component);
	g_autoptr(GError)       error = NULL;

	if (self->mesh == NULL && !lrg_deformable_component_join (self, &error))
		g_debug ("deformable3d: %s", error->message);
}

static void
lrg_deformable_component_collect_render (LrgComponent  *component,
                                         LrgRenderList *list)
{
	LrgDeformableComponent   *self = LRG_DEFORMABLE_COMPONENT (component);
	LrgEntity3D              *entity = lrg_component_get_entity (component);
	LrgMeshRendererComponent *source;
	LrgRenderItem             item;
	LrgBoundingBox3D          box;
	GrlMesh                  *gpu;
	gfloat                    scale[3];
	const gfloat             *p;
	guint                     n;
	guint                     v;

	if (self->mesh == NULL || entity == NULL ||
	    lrg_destructible_get_state (LRG_DESTRUCTIBLE (self->mesh)) == LRG_DESTRUCTIBLE_STATE_DESTROYED ||
	    (gpu = lrg_deformable_mesh_get_gpu_mesh (self->mesh)) == NULL)
		return;
	source = (LrgMeshRendererComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	lrg_render_item_init_for_entity (&item, entity, component);
	rigid_matrix (entity, item.world_matrix, scale);
	item.kind = LRG_RENDER_ITEM_MESH;
	item.mesh = gpu;
	item.color[0] = item.color[1] = item.color[2] = item.color[3] = 1.0f;
	if (source != NULL)
	{
		lrg_mesh_renderer_component_get_color (source, item.color);
		item.material = lrg_mesh_renderer_component_get_effective_material (source);
		item.flags = (LrgRenderItemFlags) lrg_mesh_renderer_component_get_flags (source);
	}
	p = lrg_deformable_mesh_get_positions (self->mesh, &n);
	box.min.x = box.min.y = box.min.z = G_MAXFLOAT;
	box.max.x = box.max.y = box.max.z = -G_MAXFLOAT;
	for (v = 0; v + 2 < n; v += 3)
	{
		box.min.x = MIN (box.min.x, p[v]);
		box.min.y = MIN (box.min.y, p[v + 1]);
		box.min.z = MIN (box.min.z, p[v + 2]);
		box.max.x = MAX (box.max.x, p[v]);
		box.max.y = MAX (box.max.y, p[v + 1]);
		box.max.z = MAX (box.max.z, p[v + 2]);
	}
	lrg_render_item_set_local_bounds (&item, &box);
	if (lrg_render_list_accepts (list, &item))
		lrg_render_list_add (list, &item);
}

static void
lrg_deformable_component_world_exited (LrgComponent *component,
                                       LrgWorld3D   *world)
{
	LrgDeformableComponent *self = LRG_DEFORMABLE_COMPONENT (component);

	if (self->mesh != NULL && world != NULL && lrg_world3d_has_destruction (world))
		lrg_destruction_world_remove (lrg_world3d_get_destruction (world), LRG_DESTRUCTIBLE (self->mesh));
	g_clear_object (&self->mesh);
	if (self->disabled != NULL)
		lrg_component_set_enabled (self->disabled, TRUE);
	self->disabled = NULL;
}

static void
lrg_deformable_component_finalize (GObject *object)
{
	LrgDeformableComponent *self = LRG_DEFORMABLE_COMPONENT (object);

	g_clear_object (&self->mesh);
	g_free (self->material);
	G_OBJECT_CLASS (lrg_deformable_component_parent_class)->finalize (object);
}

static void
lrg_deformable_component_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgDeformableComponent *self = LRG_DEFORMABLE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MATERIAL:
		g_value_set_string (value, self->material);
		break;
	case PROP_SUBDIVISIONS:
		g_value_set_uint (value, self->subdivisions);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_deformable_component_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgDeformableComponent *self = LRG_DEFORMABLE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MATERIAL:
		g_free (self->material);
		self->material = g_value_dup_string (value);
		self->material_given = self->material != NULL && *self->material != '\0';
		if (self->material == NULL)
			self->material = g_strdup ("metal");
		break;
	case PROP_SUBDIVISIONS:
		self->subdivisions = g_value_get_uint (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_deformable_component_class_init (LrgDeformableComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	GParamFlags        rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->finalize = lrg_deformable_component_finalize;
	object_class->get_property = lrg_deformable_component_get_property;
	object_class->set_property = lrg_deformable_component_set_property;
	component_class->fixed_update = lrg_deformable_component_fixed_update;
	component_class->collect_render = lrg_deformable_component_collect_render;
	component_class->world_exited = lrg_deformable_component_world_exited;

	/**
	 * LrgDeformableComponent:material:
	 *
	 * A destruction material preset name or a .rdmat path (default
	 * "metal").
	 *
	 * Since: 0.16
	 */
	properties[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "Destruction material", "metal", rw);
	/**
	 * LrgDeformableComponent:subdivisions:
	 *
	 * Quads along each edge of each face of the box (1 .. 64): more dent
	 * more smoothly.
	 *
	 * Since: 0.16
	 */
	properties[PROP_SUBDIVISIONS] = g_param_spec_uint ("subdivisions", NULL, "Subdivisions", 1, 64, 8, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_deformable_component_init (LrgDeformableComponent *self)
{
	self->material = g_strdup ("metal");
	self->subdivisions = 8;
}

LrgDeformableComponent *
lrg_deformable_component_new (void)
{
	return g_object_new (LRG_TYPE_DEFORMABLE_COMPONENT, NULL);
}

LrgDeformableMesh *
lrg_deformable_component_get_deformable (LrgDeformableComponent *self)
{
	g_return_val_if_fail (LRG_IS_DEFORMABLE_COMPONENT (self), NULL);
	return self->mesh;
}
