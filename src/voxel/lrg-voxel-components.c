/* lrg-voxel-components.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelWorldComponent and LrgVoxelModelComponent, and the .rvworld
 * world description.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <yaml-glib.h>

#include "lrg-voxel-components.h"
#include "lrg-voxel-noise-generator.h"
#include "lrg-voxel-region-store.h"
#include "lrg-voxel-frame-animation.h"
#include "lrg-voxel-private.h"
#include "lrg-voxel-yaml-private.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "../graphics/lrg-skinned-mesh.h"
#include "../lrg-log.h"
#include "../substance/lrg-made-of-private.h"

/* ==========================================================================
 * LrgVoxelWorldComponent
 * ========================================================================== */

struct _LrgVoxelWorldComponent
{
	LrgComponent         parent_instance;

	LrgVoxelWorld       *world;
	LrgVoxelGenerator   *generator;
	LrgVoxelStreamer    *streamer;
	LrgVoxelRenderer    *renderer;
	LrgVoxelLighting    *lighting;
	LrgVoxelCollider    *collider;
	LrgVoxelRegionStore *regions;
	LrgWorld3D          *world3d;
	gchar               *asset_path;
	gboolean             asset_tried;
	gboolean             cast_shadows;
	gboolean             physics;
	guint                viewer;
	gboolean             has_viewer;
};

enum
{
	WPROP_0,
	WPROP_ASSET_PATH,
	WPROP_CAST_SHADOWS,
	WPROP_PHYSICS,
	N_WPROPS
};

static GParamSpec *wprops[N_WPROPS];

G_DEFINE_FINAL_TYPE (LrgVoxelWorldComponent, lrg_voxel_world_component, LRG_TYPE_COMPONENT)

/* set_world:
 * Replaces everything built around a world. */
static void
set_world (LrgVoxelWorldComponent *self,
           LrgVoxelWorld          *world,
           LrgVoxelGenerator      *generator,
           gboolean                lighting)
{
	LrgDynamicsWorld *dyn = (self->collider != NULL) ? lrg_voxel_collider_get_dynamics (self->collider) : NULL;

	g_clear_object (&self->streamer);
	g_clear_object (&self->lighting);
	g_clear_object (&self->collider);
	if (self->renderer != NULL)
		lrg_voxel_renderer_release_gpu (self->renderer);
	g_clear_object (&self->renderer);
	g_set_object (&self->generator, generator);
	g_set_object (&self->world, world);
	if (world != NULL && lrg_component_get_entity (LRG_COMPONENT (self)) != NULL)
		_lrg_made_of_note_entity (G_OBJECT (world), lrg_component_get_entity (LRG_COMPONENT (self)));
	self->has_viewer = FALSE;

	self->renderer = lrg_voxel_renderer_new (world);
	self->collider = lrg_voxel_collider_new (world);
	if (self->physics && dyn != NULL)
		lrg_voxel_collider_set_dynamics (self->collider, dyn);
	if (lighting)
		self->lighting = lrg_voxel_lighting_new (world);
	if (generator != NULL)
	{
		self->streamer = lrg_voxel_streamer_new (world, generator);
		lrg_voxel_streamer_set_renderer (self->streamer, self->renderer);
		if (self->lighting != NULL)
			lrg_voxel_streamer_set_lighting (self->streamer, self->lighting);
		if (self->regions != NULL)
			lrg_voxel_streamer_set_region_store (self->streamer, self->regions);
	}
	else if (self->lighting != NULL)
		lrg_voxel_lighting_light_all (self->lighting);
}

/* resolve:
 * A path from a .rvworld, relative to its directory. */
static gchar *
resolve (const gchar *dir,
         const gchar *ref)
{
	if (ref == NULL)
		return NULL;
	if (g_path_is_absolute (ref))
		return g_strdup (ref);
	return g_build_filename (dir, ref, NULL);
}

gboolean
lrg_voxel_world_component_load_asset (LrgVoxelWorldComponent  *self,
                                      const gchar             *path,
                                      GError                 **error)
{
	static const gchar *const keys[] = { "rvworld", "blocks", "generator", "recipe", "seed", "regions",
	                                     "voxel-size", "load-radius", "height-range", "lod", "lighting",
	                                     "save-id", NULL };
	g_autoptr(YamlParser)          parser = yaml_parser_new ();
	g_autoptr(LrgVoxelWorld)       world = lrg_voxel_world_new ();
	g_autoptr(LrgVoxelGenerator)   gen = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *dir = NULL;
	g_autoptr(GError) local = NULL;
	YamlMapping      *root;
	gsize             len;
	gboolean          light = TRUE;
	guint64           u;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD_COMPONENT (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);

	if (!g_file_get_contents (path, &text, &len, &local))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO, "%s: %s", path, local->message);
		return FALSE;
	}
	root = lrg_voxel_yaml_load_root (parser, text, (gssize) len, path, error);
	if (root == NULL || !lrg_voxel_yaml_check_keys (root, keys, ".rvworld", error))
		return FALSE;
	if (!yaml_mapping_has_member (root, "rvworld") ||
	    !lrg_voxel_yaml_uint (yaml_mapping_get_member (root, "rvworld"), "rvworld", 1, &u, error) || u != 1)
	{
		if (error != NULL && *error == NULL)
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_VERSION, "%s: needs 'rvworld: 1'", path);
		return FALSE;
	}
	dir = g_path_get_dirname (path);

	/* --- blocks, scale, save id --- */
	if (yaml_mapping_has_member (root, "blocks"))
	{
		g_autofree gchar *b = resolve (dir, lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "blocks")));

		if (!lrg_voxel_block_registry_load_from_file (lrg_voxel_world_get_registry (world), b, error))
			return FALSE;
	}
	if (yaml_mapping_has_member (root, "voxel-size"))
	{
		gdouble s;

		if (!lrg_voxel_yaml_double (yaml_mapping_get_member (root, "voxel-size"), "voxel-size", 1e-4, 1e4, &s,
		                            error))
			return FALSE;
		lrg_voxel_world_set_voxel_size (world, (gfloat) s);
	}
	if (yaml_mapping_has_member (root, "save-id"))
		lrg_voxel_world_set_save_id (world, lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "save-id")));
	if (yaml_mapping_has_member (root, "lighting") &&
	    !lrg_voxel_yaml_bool (yaml_mapping_get_member (root, "lighting"), "lighting", &light, error))
		return FALSE;

	/* --- generation ---
	 * `generator: NAME` builds the generator with a factory a game module
	 * registered (lrg_voxel_generator_register_factory()), handing it the
	 * resolved recipe (or NULL) and the seed (0 when absent); otherwise a
	 * `recipe:` is a noise recipe whose seed `seed:` overrides. */
	if (yaml_mapping_has_member (root, "generator"))
	{
		const gchar      *name = lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "generator"));
		g_autofree gchar *r = NULL;
		guint32           seed = 0;

		if (name == NULL || *name == '\0')
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
			             "%s: 'generator' must name a registered generator factory", path);
			return FALSE;
		}
		if (yaml_mapping_has_member (root, "recipe"))
			r = resolve (dir, lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "recipe")));
		if (yaml_mapping_has_member (root, "seed"))
		{
			if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (root, "seed"), "seed", G_MAXUINT32, &u, error))
				return FALSE;
			seed = (guint32) u;
		}
		gen = lrg_voxel_generator_new_from_factory (name, lrg_voxel_world_get_registry (world), r, seed, dir,
		                                            error);
		if (gen == NULL)
		{
			g_prefix_error (error, "%s: generator '%s': ", path, name);
			return FALSE;
		}
	}
	else if (yaml_mapping_has_member (root, "recipe"))
	{
		g_autofree gchar *r = resolve (dir, lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "recipe")));

		gen = LRG_VOXEL_GENERATOR (lrg_voxel_noise_generator_new_from_file (lrg_voxel_world_get_registry (world),
		                                                                    r, error));
		if (gen == NULL)
			return FALSE;
		if (yaml_mapping_has_member (root, "seed"))
		{
			if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (root, "seed"), "seed", G_MAXUINT32, &u, error))
				return FALSE;
			lrg_voxel_generator_set_seed (gen, (guint32) u);
		}
	}
	g_clear_object (&self->regions);
	if (yaml_mapping_has_member (root, "regions"))
	{
		g_autofree gchar *rd = resolve (dir, lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "regions")));

		self->regions = lrg_voxel_region_store_new (rd);
	}

	/* a fixed world is whatever its region files hold */
	if (gen == NULL && self->regions != NULL)
	{
		g_autoptr(GArray) coords = lrg_voxel_region_store_list_chunks (self->regions, error);
		guint i;

		if (coords == NULL)
			return FALSE;
		lrg_voxel_world_begin_batch (world);
		for (i = 0; i + 2 < coords->len; i += 3)
		{
			g_autoptr(LrgVoxelChunk) chunk = NULL;
			gint    *c = &g_array_index (coords, gint, i);
			gboolean remapped = FALSE;

			if (!lrg_voxel_region_store_load_chunk_full (self->regions, c[0], c[1], c[2], &chunk,
			                                             &remapped, error))
			{
				lrg_voxel_world_end_batch (world);
				return FALSE;
			}
			if (chunk != NULL)
			{
				lrg_voxel_world_insert_chunk (world, c[0], c[1], c[2], chunk);
				/* renumbered from an older block table: save the new ids */
				if (remapped)
					lrg_voxel_world_set_chunk_modified (world, c[0], c[1], c[2], TRUE);
			}
		}
		lrg_voxel_world_end_batch (world);
	}
	set_world (self, world, gen, light);

	/* --- streaming settings --- */
	if (self->streamer != NULL)
	{
		if (yaml_mapping_has_member (root, "load-radius"))
		{
			if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (root, "load-radius"), "load-radius", 64, &u, error))
				return FALSE;
			lrg_voxel_streamer_set_load_radius (self->streamer, (guint) MAX (u, 1u));
		}
		if (yaml_mapping_has_member (root, "height-range"))
		{
			gdouble hr[2];

			if (!lrg_voxel_yaml_vector (yaml_mapping_get_member (root, "height-range"), "height-range", 2, hr, error))
				return FALSE;
			lrg_voxel_streamer_set_height_range (self->streamer, (gint) hr[0], (gint) hr[1]);
		}
		if (yaml_mapping_has_member (root, "lod"))
		{
			gdouble lod[2];

			if (!lrg_voxel_yaml_vector (yaml_mapping_get_member (root, "lod"), "lod", 2, lod, error))
				return FALSE;
			lrg_voxel_streamer_set_lod (self->streamer, (guint) lod[0], (guint) lod[1]);
		}
	}
	return TRUE;
}

/* ensure_asset:
 * Loads the asset path once. */
static void
ensure_asset (LrgVoxelWorldComponent *self)
{
	g_autoptr(GError) error = NULL;

	if (self->asset_tried || self->asset_path == NULL)
		return;
	self->asset_tried = TRUE;
	if (!lrg_voxel_world_component_load_asset (self, self->asset_path, &error))
		lrg_warning (LRG_LOG_DOMAIN_VOXEL, "voxel world component: %s", error->message);
}

typedef struct
{
	LrgVoxelWorldComponent *self;
	LrgRenderList          *list;
	LrgEntity3D            *entity;
	guint                   index;
} CollectCtx;

static void
add_chunk_item (gpointer      mesh,
                gboolean      transparent,
                const gfloat *matrix,
                const gfloat *lo,
                const gfloat *hi,
                gpointer      user_data)
{
	CollectCtx      *ctx = user_data;
	LrgRenderItem    item;
	LrgBoundingBox3D box;
	guint            flags = LRG_RENDER_ITEM_FLAG_RECEIVE_SHADOW;

	lrg_render_item_init_for_entity (&item, ctx->entity, LRG_COMPONENT (ctx->self));
	/* chunks sit in world space whatever the entity's transform: the
	 * item's matrix is the chunk's own (voxel size, chunk origin) */
	memcpy (item.world_matrix, matrix, sizeof item.world_matrix);
	item.kind = LRG_RENDER_ITEM_MESH;
	item.mesh = mesh;
	if (transparent)
		flags |= LRG_RENDER_ITEM_FLAG_TRANSPARENT;
	else if (ctx->self->cast_shadows)
		flags |= LRG_RENDER_ITEM_FLAG_CAST_SHADOW;
	item.flags = (LrgRenderItemFlags) flags;
	/* local bounds are in the mesh's units: the world box brought back
	 * through the chunk's scale and translation */
	box.min.x = (lo[0] - matrix[12]) / matrix[0];
	box.min.y = (lo[1] - matrix[13]) / matrix[5];
	box.min.z = (lo[2] - matrix[14]) / matrix[10];
	box.max.x = (hi[0] - matrix[12]) / matrix[0];
	box.max.y = (hi[1] - matrix[13]) / matrix[5];
	box.max.z = (hi[2] - matrix[14]) / matrix[10];
	lrg_render_item_set_local_bounds (&item, &box);
	if (!lrg_render_list_accepts (ctx->list, &item))
		return;
	item.sort_key = ((guint64) LRG_RENDER_ITEM_MESH << 56) | (guint64) ctx->index++;
	lrg_render_list_add (ctx->list, &item);
}

static void
lrg_voxel_world_component_collect_render (LrgComponent  *component,
                                          LrgRenderList *list)
{
	LrgVoxelWorldComponent *self = LRG_VOXEL_WORLD_COMPONENT (component);
	CollectCtx ctx;
	gfloat     eye[3];

	ensure_asset (self);
	if (self->world == NULL || lrg_component_get_entity (component) == NULL)
		return;
	lrg_render_list_get_eye (list, eye);

	/* the camera is the stream's viewer; meshing follows it */
	if (self->streamer != NULL)
	{
		gfloat s = lrg_voxel_world_get_voxel_size (self->world);

		if (!self->has_viewer)
		{
			self->viewer = lrg_voxel_streamer_add_viewer (self->streamer, eye[0] / s, eye[1] / s, eye[2] / s);
			self->has_viewer = TRUE;
		}
		else
			lrg_voxel_streamer_set_viewer (self->streamer, self->viewer, eye[0] / s, eye[1] / s, eye[2] / s);
		lrg_voxel_streamer_update (self->streamer);
	}
	lrg_voxel_renderer_update (self->renderer, eye[0], eye[1], eye[2]);

	ctx.self = self;
	ctx.list = list;
	ctx.entity = lrg_component_get_entity (component);
	ctx.index = 0;
	lrg_voxel_renderer_foreach_mesh (self->renderer, add_chunk_item, &ctx);
}

static void
lrg_voxel_world_component_update (LrgComponent *component,
                                  gfloat        delta)
{
	LrgVoxelWorldComponent *self = LRG_VOXEL_WORLD_COMPONENT (component);

	ensure_asset (self);
	if (self->world == NULL)
		return;
	/* a fixed world lights its own edits; a streamed one lights in update */
	if (self->lighting != NULL && self->streamer == NULL)
		lrg_voxel_lighting_update (self->lighting);
	lrg_voxel_collider_update (self->collider, 16);
}

/* physics client: the collider's bodies live in the world3d physics */
static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *old_physics,
                        LrgDynamicsWorld *new_physics)
{
	LrgVoxelWorldComponent *self = LRG_VOXEL_WORLD_COMPONENT (client);

	if (self->collider != NULL)
		lrg_voxel_collider_set_dynamics (self->collider, self->physics ? new_physics : NULL);
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgVoxelWorldComponent *self = LRG_VOXEL_WORLD_COMPONENT (client);

	ensure_asset (self);
	if (self->collider == NULL)
		return;
	if (self->physics && lrg_voxel_collider_get_dynamics (self->collider) != physics)
		lrg_voxel_collider_set_dynamics (self->collider, physics);
	lrg_voxel_collider_update (self->collider, 16);
}

static const LrgPhysicsClientClass voxel_world_client = {
	client_physics_changed,
	client_pre_step,
	NULL,
	NULL
};

static void
lrg_voxel_world_component_world_entered (LrgComponent *component,
                                         LrgWorld3D   *world)
{
	LrgVoxelWorldComponent *self = LRG_VOXEL_WORLD_COMPONENT (component);

	self->world3d = world;
	if (self->world != NULL)
		_lrg_made_of_note_entity (G_OBJECT (self->world), lrg_component_get_entity (component));
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_COLLIDER, &voxel_world_client);
}

static void
lrg_voxel_world_component_world_exited (LrgComponent *component,
                                        LrgWorld3D   *world)
{
	LrgVoxelWorldComponent *self = LRG_VOXEL_WORLD_COMPONENT (component);

	if (self->collider != NULL)
		lrg_voxel_collider_set_dynamics (self->collider, NULL);
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	self->world3d = NULL;
}

static void
lrg_voxel_world_component_dispose (GObject *object)
{
	LrgVoxelWorldComponent *self = LRG_VOXEL_WORLD_COMPONENT (object);

	/* workers stop before the world goes */
	g_clear_object (&self->streamer);
	g_clear_object (&self->lighting);
	if (self->collider != NULL)
		lrg_voxel_collider_set_dynamics (self->collider, NULL);
	g_clear_object (&self->collider);
	if (self->renderer != NULL)
		lrg_voxel_renderer_release_gpu (self->renderer);
	g_clear_object (&self->renderer);
	g_clear_object (&self->generator);
	g_clear_object (&self->regions);
	g_clear_object (&self->world);

	G_OBJECT_CLASS (lrg_voxel_world_component_parent_class)->dispose (object);
}

static void
lrg_voxel_world_component_finalize (GObject *object)
{
	g_free (LRG_VOXEL_WORLD_COMPONENT (object)->asset_path);
	G_OBJECT_CLASS (lrg_voxel_world_component_parent_class)->finalize (object);
}

static void
lrg_voxel_world_component_get_property (GObject    *object,
                                        guint       prop_id,
                                        GValue     *value,
                                        GParamSpec *pspec)
{
	LrgVoxelWorldComponent *self = LRG_VOXEL_WORLD_COMPONENT (object);

	switch (prop_id)
	{
	case WPROP_ASSET_PATH:
		g_value_set_string (value, self->asset_path);
		break;
	case WPROP_CAST_SHADOWS:
		g_value_set_boolean (value, self->cast_shadows);
		break;
	case WPROP_PHYSICS:
		g_value_set_boolean (value, self->physics);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_voxel_world_component_set_property (GObject      *object,
                                        guint         prop_id,
                                        const GValue *value,
                                        GParamSpec   *pspec)
{
	LrgVoxelWorldComponent *self = LRG_VOXEL_WORLD_COMPONENT (object);

	switch (prop_id)
	{
	case WPROP_ASSET_PATH:
		g_free (self->asset_path);
		self->asset_path = g_value_dup_string (value);
		self->asset_tried = FALSE;
		break;
	case WPROP_CAST_SHADOWS:
		self->cast_shadows = g_value_get_boolean (value);
		break;
	case WPROP_PHYSICS:
		self->physics = g_value_get_boolean (value);
		if (self->collider != NULL && !self->physics)
			lrg_voxel_collider_set_dynamics (self->collider, NULL);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_voxel_world_component_class_init (LrgVoxelWorldComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	GParamFlags        rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->dispose = lrg_voxel_world_component_dispose;
	object_class->finalize = lrg_voxel_world_component_finalize;
	object_class->get_property = lrg_voxel_world_component_get_property;
	object_class->set_property = lrg_voxel_world_component_set_property;
	component_class->collect_render = lrg_voxel_world_component_collect_render;
	component_class->update = lrg_voxel_world_component_update;
	component_class->world_entered = lrg_voxel_world_component_world_entered;
	component_class->world_exited = lrg_voxel_world_component_world_exited;

	/**
	 * LrgVoxelWorldComponent:asset-path:
	 *
	 * A .rvworld file loaded on first use (the level node kind
	 * voxel-world sets it).
	 *
	 * Since: 0.15
	 */
	wprops[WPROP_ASSET_PATH] = g_param_spec_string ("asset-path", NULL, NULL, NULL, rw);
	/**
	 * LrgVoxelWorldComponent:cast-shadows:
	 *
	 * Whether opaque chunks cast shadows.
	 *
	 * Since: 0.15
	 */
	wprops[WPROP_CAST_SHADOWS] = g_param_spec_boolean ("cast-shadows", NULL, NULL, TRUE, rw);
	/**
	 * LrgVoxelWorldComponent:physics:
	 *
	 * Whether chunks become static bodies in the world3d physics.
	 *
	 * Since: 0.15
	 */
	wprops[WPROP_PHYSICS] = g_param_spec_boolean ("physics", NULL, NULL, TRUE, rw);
	g_object_class_install_properties (object_class, N_WPROPS, wprops);
}

static void
lrg_voxel_world_component_init (LrgVoxelWorldComponent *self)
{
	g_autoptr(LrgVoxelWorld) world = lrg_voxel_world_new ();

	self->cast_shadows = TRUE;
	self->physics = TRUE;
	set_world (self, world, NULL, FALSE);
}

LrgVoxelWorldComponent *
lrg_voxel_world_component_new (void)
{
	return g_object_new (LRG_TYPE_VOXEL_WORLD_COMPONENT, NULL);
}

LrgVoxelWorldComponent *
lrg_voxel_world_component_new_with_world (LrgVoxelWorld     *world,
                                          LrgVoxelGenerator *generator)
{
	LrgVoxelWorldComponent *self;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), NULL);
	g_return_val_if_fail (generator == NULL || LRG_IS_VOXEL_GENERATOR (generator), NULL);

	self = lrg_voxel_world_component_new ();
	set_world (self, world, generator, TRUE);
	return self;
}

LrgVoxelWorld *
lrg_voxel_world_component_get_world (LrgVoxelWorldComponent *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD_COMPONENT (self), NULL);
	ensure_asset (self);
	return self->world;
}

LrgVoxelRenderer *
lrg_voxel_world_component_get_renderer (LrgVoxelWorldComponent *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD_COMPONENT (self), NULL);
	ensure_asset (self);
	return self->renderer;
}

LrgVoxelStreamer *
lrg_voxel_world_component_get_streamer (LrgVoxelWorldComponent *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD_COMPONENT (self), NULL);
	ensure_asset (self);
	return self->streamer;
}

gboolean
lrg_voxel_world_component_is_settled (LrgVoxelWorldComponent *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD_COMPONENT (self), TRUE);
	ensure_asset (self);
	if (self->world == NULL)
		return TRUE;
	if (self->streamer != NULL && (!self->has_viewer || !lrg_voxel_streamer_is_idle (self->streamer)))
		return FALSE;
	return lrg_voxel_renderer_is_meshing_idle (self->renderer);
}

LrgVoxelLighting *
lrg_voxel_world_component_get_lighting (LrgVoxelWorldComponent *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD_COMPONENT (self), NULL);
	ensure_asset (self);
	return self->lighting;
}

LrgVoxelCollider *
lrg_voxel_world_component_get_collider (LrgVoxelWorldComponent *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD_COMPONENT (self), NULL);
	ensure_asset (self);
	return self->collider;
}

LrgVoxelRegionStore *
lrg_voxel_world_component_get_region_store (LrgVoxelWorldComponent *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD_COMPONENT (self), NULL);
	ensure_asset (self);
	return self->regions;
}

void
lrg_voxel_world_component_set_region_store (LrgVoxelWorldComponent *self,
                                            LrgVoxelRegionStore    *store)
{
	g_return_if_fail (LRG_IS_VOXEL_WORLD_COMPONENT (self));
	g_return_if_fail (store == NULL || LRG_IS_VOXEL_REGION_STORE (store));
	g_set_object (&self->regions, store);
	if (self->streamer != NULL)
		lrg_voxel_streamer_set_region_store (self->streamer, store);
}

/* ==========================================================================
 * LrgVoxelModelComponent
 * ========================================================================== */

struct _LrgVoxelModelComponent
{
	LrgComponent            parent_instance;

	LrgVoxelModel          *model;
	gchar                  *asset_path;
	gboolean                asset_tried;
	gboolean                cast_shadows;
	gfloat                  fps;
	LrgVoxelFrameAnimation *flipbook;
	GPtrArray              *frame_meshes;   /* per frame: GPtrArray of GrlMesh, or NULL */
	LrgVoxelRig            *rig;
	LrgSkinnedMesh         *skinned;
	LrgAnimator            *animator;
};

enum
{
	MPROP_0,
	MPROP_ASSET_PATH,
	MPROP_CAST_SHADOWS,
	MPROP_FPS,
	N_MPROPS
};

static GParamSpec *mprops[N_MPROPS];

G_DEFINE_FINAL_TYPE (LrgVoxelModelComponent, lrg_voxel_model_component, LRG_TYPE_COMPONENT)

static void
free_frame_meshes (gpointer data)
{
	if (data != NULL)
		g_ptr_array_unref (data);
}

/* drop_render_state:
 * Meshes, flipbook and rig. */
static void
drop_render_state (LrgVoxelModelComponent *self)
{
	g_ptr_array_set_size (self->frame_meshes, 0);
	g_clear_object (&self->flipbook);
	if (self->skinned != NULL)
		lrg_skinned_mesh_unload (self->skinned);
	g_clear_object (&self->skinned);
	g_clear_object (&self->animator);
	g_clear_object (&self->rig);
}

static LrgVoxelModel *
model_get (LrgVoxelModelComponent *self)
{
	if (self->model == NULL && self->asset_path != NULL && !self->asset_tried)
	{
		g_autoptr(GError) error = NULL;

		self->asset_tried = TRUE;
		self->model = lrg_voxel_model_new_from_file (self->asset_path, &error);
		if (self->model == NULL)
			lrg_warning (LRG_LOG_DOMAIN_VOXEL, "voxel model component: %s", error->message);
	}
	return self->model;
}

/* frame_meshes:
 * A frame's GPU meshes, built once. */
static GPtrArray *
frame_meshes (LrgVoxelModelComponent *self,
              guint                   frame)
{
	if (frame >= self->frame_meshes->len)
		g_ptr_array_set_size (self->frame_meshes, frame + 1);
	if (g_ptr_array_index (self->frame_meshes, frame) == NULL && IsWindowReady ())
	{
		g_autoptr(LrgVoxelMeshData) o = lrg_voxel_mesh_data_new ();
		g_autoptr(GPtrArray)        parts = NULL;
		GPtrArray *gpu = g_ptr_array_new_with_free_func (g_object_unref);
		guint      i;

		lrg_voxel_model_mesh (self->model, frame, NULL, o, o);
		parts = lrg_voxel_mesh_data_split (o, 65535);
		for (i = 0; parts != NULL && i < parts->len; i++)
		{
			GrlMesh *m = lrg_voxel_mesh_data_create_grl_mesh (g_ptr_array_index (parts, i));

			if (m != NULL)
				g_ptr_array_add (gpu, m);
		}
		g_ptr_array_index (self->frame_meshes, frame) = gpu;
	}
	return g_ptr_array_index (self->frame_meshes, frame);
}

/* draw_skinned:
 * CUSTOM item: the rigged mesh at the entity, opaque pass only. */
static void
draw_skinned (const LrgRenderItem *item,
              LrgRenderCategory    category,
              gpointer             pass_data)
{
	LrgSkinnedMesh *mesh = item->user_data;
	GrlMatrix       m;

	if (category != LRG_RENDER_CATEGORY_OPAQUE || mesh == NULL)
		return;
	m.m0 = item->world_matrix[0];
	m.m1 = item->world_matrix[1];
	m.m2 = item->world_matrix[2];
	m.m3 = item->world_matrix[3];
	m.m4 = item->world_matrix[4];
	m.m5 = item->world_matrix[5];
	m.m6 = item->world_matrix[6];
	m.m7 = item->world_matrix[7];
	m.m8 = item->world_matrix[8];
	m.m9 = item->world_matrix[9];
	m.m10 = item->world_matrix[10];
	m.m11 = item->world_matrix[11];
	m.m12 = item->world_matrix[12];
	m.m13 = item->world_matrix[13];
	m.m14 = item->world_matrix[14];
	m.m15 = item->world_matrix[15];
	lrg_skinned_mesh_draw (mesh, &m);
}

static gboolean
lrg_voxel_model_component_get_bounds (LrgComponent     *component,
                                      LrgBoundingBox3D *out_local)
{
	LrgVoxelModelComponent *self = LRG_VOXEL_MODEL_COMPONENT (component);
	LrgVoxelModel          *m = model_get (self);
	gint   mn[3];
	gint   mx[3];
	gfloat s;

	if (m == NULL || !lrg_voxel_model_get_bounds (m, 0, mn, mx))
		return FALSE;
	s = lrg_voxel_model_get_voxel_size (m);
	out_local->min.x = (gfloat) mn[0] * s;
	out_local->min.y = (gfloat) mn[1] * s;
	out_local->min.z = (gfloat) mn[2] * s;
	out_local->max.x = (gfloat) mx[0] * s;
	out_local->max.y = (gfloat) mx[1] * s;
	out_local->max.z = (gfloat) mx[2] * s;
	return TRUE;
}

static void
lrg_voxel_model_component_collect_render (LrgComponent  *component,
                                          LrgRenderList *list)
{
	LrgVoxelModelComponent *self = LRG_VOXEL_MODEL_COMPONENT (component);
	LrgEntity3D            *entity = lrg_component_get_entity (component);
	LrgBoundingBox3D        local;
	gboolean                has_bounds;
	GPtrArray              *gpu;
	guint                   i;

	if (entity == NULL || model_get (self) == NULL)
		return;
	has_bounds = lrg_voxel_model_component_get_bounds (component, &local);

	/* a rigged character: one custom draw */
	if (self->skinned != NULL)
	{
		LrgRenderItem item;

		lrg_render_item_init_for_entity (&item, entity, component);
		item.kind = LRG_RENDER_ITEM_CUSTOM;
		item.flags = LRG_RENDER_ITEM_FLAG_NO_CULL;
		item.draw_func = draw_skinned;
		item.user_data = self->skinned;
		if (has_bounds)
			lrg_render_item_set_local_bounds (&item, &local);
		item.sort_key = (guint64) LRG_RENDER_ITEM_CUSTOM << 56;
		lrg_render_list_add (list, &item);
		return;
	}

	/* static or flipbook: the frame's meshes */
	gpu = frame_meshes (self, lrg_voxel_model_component_get_frame (self));
	for (i = 0; gpu != NULL && i < gpu->len; i++)
	{
		LrgRenderItem item;
		guint         flags = LRG_RENDER_ITEM_FLAG_RECEIVE_SHADOW;

		lrg_render_item_init_for_entity (&item, entity, component);
		item.kind = LRG_RENDER_ITEM_MESH;
		item.mesh = g_ptr_array_index (gpu, i);
		if (self->cast_shadows)
			flags |= LRG_RENDER_ITEM_FLAG_CAST_SHADOW;
		item.flags = (LrgRenderItemFlags) flags;
		if (has_bounds)
			lrg_render_item_set_local_bounds (&item, &local);
		if (!lrg_render_list_accepts (list, &item))
			continue;
		item.sort_key = ((guint64) LRG_RENDER_ITEM_MESH << 56) | (guint64) i;
		lrg_render_list_add (list, &item);
	}
}

static void
lrg_voxel_model_component_update (LrgComponent *component,
                                  gfloat        delta)
{
	LrgVoxelModelComponent *self = LRG_VOXEL_MODEL_COMPONENT (component);

	if (model_get (self) == NULL)
		return;
	if (self->animator != NULL)
	{
		lrg_animator_update (self->animator, delta);
		lrg_skinned_mesh_apply_skeleton (self->skinned, lrg_voxel_rig_get_skeleton (self->rig));
		return;
	}
	if (lrg_voxel_model_get_frame_count (self->model) > 1)
	{
		if (self->flipbook == NULL)
		{
			self->flipbook = lrg_voxel_frame_animation_new (self->model);
			lrg_voxel_frame_animation_set_fps (self->flipbook, self->fps);
		}
		lrg_voxel_frame_animation_update (self->flipbook, delta);
	}
}

static void
lrg_voxel_model_component_dispose (GObject *object)
{
	LrgVoxelModelComponent *self = LRG_VOXEL_MODEL_COMPONENT (object);

	drop_render_state (self);
	g_clear_object (&self->model);
	G_OBJECT_CLASS (lrg_voxel_model_component_parent_class)->dispose (object);
}

static void
lrg_voxel_model_component_finalize (GObject *object)
{
	LrgVoxelModelComponent *self = LRG_VOXEL_MODEL_COMPONENT (object);

	g_ptr_array_unref (self->frame_meshes);
	g_free (self->asset_path);
	G_OBJECT_CLASS (lrg_voxel_model_component_parent_class)->finalize (object);
}

static void
lrg_voxel_model_component_get_property (GObject    *object,
                                        guint       prop_id,
                                        GValue     *value,
                                        GParamSpec *pspec)
{
	LrgVoxelModelComponent *self = LRG_VOXEL_MODEL_COMPONENT (object);

	switch (prop_id)
	{
	case MPROP_ASSET_PATH:
		g_value_set_string (value, self->asset_path);
		break;
	case MPROP_CAST_SHADOWS:
		g_value_set_boolean (value, self->cast_shadows);
		break;
	case MPROP_FPS:
		g_value_set_float (value, self->fps);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_voxel_model_component_set_property (GObject      *object,
                                        guint         prop_id,
                                        const GValue *value,
                                        GParamSpec   *pspec)
{
	LrgVoxelModelComponent *self = LRG_VOXEL_MODEL_COMPONENT (object);

	switch (prop_id)
	{
	case MPROP_ASSET_PATH:
		g_free (self->asset_path);
		self->asset_path = g_value_dup_string (value);
		self->asset_tried = FALSE;
		drop_render_state (self);
		g_clear_object (&self->model);
		break;
	case MPROP_CAST_SHADOWS:
		self->cast_shadows = g_value_get_boolean (value);
		break;
	case MPROP_FPS:
		self->fps = g_value_get_float (value);
		if (self->flipbook != NULL)
			lrg_voxel_frame_animation_set_fps (self->flipbook, self->fps);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_voxel_model_component_class_init (LrgVoxelModelComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	GParamFlags        rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->dispose = lrg_voxel_model_component_dispose;
	object_class->finalize = lrg_voxel_model_component_finalize;
	object_class->get_property = lrg_voxel_model_component_get_property;
	object_class->set_property = lrg_voxel_model_component_set_property;
	component_class->collect_render = lrg_voxel_model_component_collect_render;
	component_class->get_bounds = lrg_voxel_model_component_get_bounds;
	component_class->update = lrg_voxel_model_component_update;

	/**
	 * LrgVoxelModelComponent:asset-path:
	 *
	 * A .rvoxel, .vox or .qb file loaded on first use (the level node
	 * kind voxel-model sets it).
	 *
	 * Since: 0.15
	 */
	mprops[MPROP_ASSET_PATH] = g_param_spec_string ("asset-path", NULL, NULL, NULL, rw);
	/**
	 * LrgVoxelModelComponent:cast-shadows:
	 *
	 * Whether the model casts shadows (static and flipbook models).
	 *
	 * Since: 0.15
	 */
	mprops[MPROP_CAST_SHADOWS] = g_param_spec_boolean ("cast-shadows", NULL, NULL, TRUE, rw);
	/**
	 * LrgVoxelModelComponent:fps:
	 *
	 * Flipbook frames per second.
	 *
	 * Since: 0.15
	 */
	mprops[MPROP_FPS] = g_param_spec_float ("fps", NULL, NULL, 0.01f, 240.0f, 8.0f, rw);
	g_object_class_install_properties (object_class, N_MPROPS, mprops);
}

static void
lrg_voxel_model_component_init (LrgVoxelModelComponent *self)
{
	self->cast_shadows = TRUE;
	self->fps = 8.0f;
	self->frame_meshes = g_ptr_array_new_with_free_func (free_frame_meshes);
}

LrgVoxelModelComponent *
lrg_voxel_model_component_new (void)
{
	return g_object_new (LRG_TYPE_VOXEL_MODEL_COMPONENT, NULL);
}

LrgVoxelModel *
lrg_voxel_model_component_get_model (LrgVoxelModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MODEL_COMPONENT (self), NULL);
	return model_get (self);
}

void
lrg_voxel_model_component_set_model (LrgVoxelModelComponent *self,
                                     LrgVoxelModel          *model)
{
	g_return_if_fail (LRG_IS_VOXEL_MODEL_COMPONENT (self));
	g_return_if_fail (model == NULL || LRG_IS_VOXEL_MODEL (model));

	drop_render_state (self);
	g_set_object (&self->model, model);
	self->asset_tried = TRUE;
}

LrgAnimator *
lrg_voxel_model_component_rig (LrgVoxelModelComponent  *self,
                               LrgSkeleton             *skeleton,
                               GError                 **error)
{
	g_autoptr(LrgSkeleton) own = NULL;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL_COMPONENT (self), NULL);

	if (model_get (self) == NULL)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT, "voxel model component: no model");
		return NULL;
	}
	if (skeleton == NULL)
	{
		own = lrg_voxel_rig_build_skeleton (self->model);
		if (own == NULL)
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
			             "voxel model component: the model's parts make no skeleton");
			return NULL;
		}
		skeleton = own;
	}
	drop_render_state (self);
	self->rig = lrg_voxel_rig_new (self->model, skeleton);
	self->skinned = lrg_voxel_rig_build_skinned_mesh (self->rig, 0, error);
	if (self->skinned == NULL)
	{
		g_clear_object (&self->rig);
		return NULL;
	}
	self->animator = lrg_animator_new (skeleton);
	return self->animator;
}

LrgVoxelRig *
lrg_voxel_model_component_get_rig (LrgVoxelModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MODEL_COMPONENT (self), NULL);
	return self->rig;
}

guint
lrg_voxel_model_component_get_frame (LrgVoxelModelComponent *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MODEL_COMPONENT (self), 0);
	return (self->flipbook != NULL) ? lrg_voxel_frame_animation_get_frame (self->flipbook) : 0;
}

LrgSkinnedMesh *
_lrg_voxel_model_component_get_skinned (LrgVoxelModelComponent *self)
{
	return self->skinned;
}
