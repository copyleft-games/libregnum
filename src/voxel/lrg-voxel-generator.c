/* lrg-voxel-generator.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Base class of chunk generators.
 */

#include "config.h"

#include "lrg-voxel-generator.h"

typedef struct
{
	guint32 seed;
} LrgVoxelGeneratorPrivate;

enum
{
	PROP_0,
	PROP_SEED,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

G_DEFINE_TYPE_WITH_PRIVATE (LrgVoxelGenerator, lrg_voxel_generator, G_TYPE_OBJECT)

static void
lrg_voxel_generator_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgVoxelGenerator *self = LRG_VOXEL_GENERATOR (object);

	switch (prop_id)
	{
	case PROP_SEED:
		g_value_set_uint (value, lrg_voxel_generator_get_seed (self));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_voxel_generator_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgVoxelGenerator *self = LRG_VOXEL_GENERATOR (object);

	switch (prop_id)
	{
	case PROP_SEED:
		lrg_voxel_generator_set_seed (self, g_value_get_uint (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_voxel_generator_class_init (LrgVoxelGeneratorClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_voxel_generator_get_property;
	object_class->set_property = lrg_voxel_generator_set_property;

	/**
	 * LrgVoxelGenerator:seed:
	 *
	 * The world seed.
	 *
	 * Since: 0.15
	 */
	properties[PROP_SEED] =
		g_param_spec_uint ("seed", "Seed", "The world seed", 0, G_MAXUINT32, 0,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_voxel_generator_init (LrgVoxelGenerator *self)
{
}

guint32
lrg_voxel_generator_get_seed (LrgVoxelGenerator *self)
{
	LrgVoxelGeneratorPrivate *priv;

	g_return_val_if_fail (LRG_IS_VOXEL_GENERATOR (self), 0);

	priv = lrg_voxel_generator_get_instance_private (self);
	return priv->seed;
}

void
lrg_voxel_generator_set_seed (LrgVoxelGenerator *self,
                              guint32            seed)
{
	LrgVoxelGeneratorPrivate *priv;

	g_return_if_fail (LRG_IS_VOXEL_GENERATOR (self));

	priv = lrg_voxel_generator_get_instance_private (self);
	if (priv->seed == seed)
		return;
	priv->seed = seed;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SEED]);
}

LrgVoxelChunk *
lrg_voxel_generator_generate (LrgVoxelGenerator *self,
                              gint               cx,
                              gint               cy,
                              gint               cz)
{
	LrgVoxelGeneratorClass *klass;
	LrgVoxelChunk          *chunk;

	g_return_val_if_fail (LRG_IS_VOXEL_GENERATOR (self), NULL);

	chunk = lrg_voxel_chunk_new ();
	klass = LRG_VOXEL_GENERATOR_GET_CLASS (self);
	if (klass->generate_chunk != NULL)
		klass->generate_chunk (self, cx, cy, cz, chunk);
	return chunk;
}

guint32
lrg_voxel_hash3 (gint    x,
                 gint    y,
                 gint    z,
                 guint32 seed)
{
	guint32 h;

	/* combine the coordinates, then lowbias32 finalisation */
	h = seed ^ 0x9e3779b9u;
	h ^= (guint32) x * 0x85ebca6bu;
	h = (h << 13) | (h >> 19);
	h ^= (guint32) y * 0xc2b2ae35u;
	h = (h << 13) | (h >> 19);
	h ^= (guint32) z * 0x27d4eb2fu;
	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return h;
}
