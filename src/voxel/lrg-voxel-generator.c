/* lrg-voxel-generator.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Base class of chunk generators, and the process-wide registry of named
 * generator factories (`generator: NAME` in a .rvworld).
 */

#include "config.h"

#include "lrg-voxel-generator.h"
#include "lrg-voxel-block-registry.h"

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

/* ==========================================================================
 * Named generator factories
 * ========================================================================== */

/* FactoryEntry:
 * One registered factory. Entries are refcounted (GAtomicRcBox) so a
 * caller can drop the registry lock while the factory runs: replacing or
 * unregistering the name only drops the registry's reference, and the
 * destroy notify runs when the last running call returns. */
typedef struct
{
	LrgVoxelGeneratorFactory factory;
	gpointer                 user_data;
	GDestroyNotify           destroy;
} FactoryEntry;

/* the registry: name -> FactoryEntry (one reference each); created on
 * first use under the lock */
static GMutex      factories_lock;
static GHashTable *factories = NULL;

/* factory_entry_clear:
 * Runs the destroy notify of an entry's user data (the rc box frees the
 * entry itself). */
static void
factory_entry_clear (gpointer data)
{
	FactoryEntry *entry = (FactoryEntry *) data;

	if (entry->destroy != NULL)
		entry->destroy (entry->user_data);
}

/* factory_entry_unref:
 * Drops one reference; the hash table's value destroy function. */
static void
factory_entry_unref (gpointer data)
{
	g_atomic_rc_box_release_full (data, factory_entry_clear);
}

void
lrg_voxel_generator_register_factory (const gchar              *name,
                                      LrgVoxelGeneratorFactory  factory,
                                      gpointer                  user_data,
                                      GDestroyNotify            destroy)
{
	FactoryEntry *entry;
	FactoryEntry *old = NULL;

	g_return_if_fail (name != NULL && *name != '\0');
	g_return_if_fail (factory != NULL);

	entry = g_atomic_rc_box_new0 (FactoryEntry);
	entry->factory = factory;
	entry->user_data = user_data;
	entry->destroy = destroy;

	/* swap the entry in under the lock, but release the old one after
	 * unlocking: its destroy notify is user code and may call back in */
	g_mutex_lock (&factories_lock);
	if (factories == NULL)
		factories = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	old = (FactoryEntry *) g_hash_table_lookup (factories, name);
	g_hash_table_replace (factories, g_strdup (name), entry);
	g_mutex_unlock (&factories_lock);

	if (old != NULL)
		factory_entry_unref (old);
}

gboolean
lrg_voxel_generator_unregister_factory (const gchar *name)
{
	gpointer key = NULL;
	gpointer value = NULL;
	gboolean found = FALSE;

	g_return_val_if_fail (name != NULL, FALSE);

	g_mutex_lock (&factories_lock);
	if (factories != NULL)
		found = g_hash_table_steal_extended (factories, name, &key, &value);
	g_mutex_unlock (&factories_lock);

	/* as in register: user code runs outside the lock */
	if (found)
	{
		g_free (key);
		factory_entry_unref (value);
	}
	return found;
}

LrgVoxelGenerator *
lrg_voxel_generator_new_from_factory (const gchar            *name,
                                      LrgVoxelBlockRegistry  *registry,
                                      const gchar            *recipe,
                                      guint32                 seed,
                                      const gchar            *base_dir,
                                      GError                **error)
{
	FactoryEntry      *entry = NULL;
	LrgVoxelGenerator *gen;
	GError            *local = NULL;

	g_return_val_if_fail (name != NULL, NULL);
	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (registry), NULL);
	g_return_val_if_fail (base_dir != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	/* --- look the name up and hold a reference to its entry --- */
	g_mutex_lock (&factories_lock);
	if (factories != NULL)
		entry = (FactoryEntry *) g_hash_table_lookup (factories, name);
	if (entry != NULL)
		g_atomic_rc_box_acquire (entry);
	g_mutex_unlock (&factories_lock);

	if (entry == NULL)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNSUPPORTED,
		             "no voxel generator factory named '%s' is registered "
		             "(the game module that defines it may need to be loaded, e.g. lrgeditor --module)",
		             name);
		return NULL;
	}

	/* --- run the factory without the lock (it may be slow or reenter) --- */
	gen = entry->factory (registry, recipe, seed, base_dir, entry->user_data, &local);
	factory_entry_unref (entry);

	if (gen == NULL)
	{
		if (local == NULL)
			g_set_error (&local, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_FAILED,
			             "voxel generator factory '%s' returned no generator", name);
		g_propagate_error (error, local);
		return NULL;
	}
	/* a factory that also set an error while succeeding: keep the result */
	g_clear_error (&local);
	return gen;
}
