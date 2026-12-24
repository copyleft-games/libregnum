/* lrg-groom.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroom: the document, on the composite data loader.
 */

#include "lrg-groom-private.h"
#include "../core/lrg-data-loader.h"
#include "../core/lrg-registry.h"

struct _LrgGroom
{
	GObject     parent_instance;

	gchar      *name;
	guint       seed;
	GListStore *layers;   /* LrgGroomLayer */
};

enum
{
	PROP_0,
	PROP_NAME,
	PROP_SEED,
	PROP_LAYERS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

G_DEFINE_FINAL_TYPE (LrgGroom, lrg_groom, G_TYPE_OBJECT)

static void
lrg_groom_finalize (GObject *object)
{
	LrgGroom *self = LRG_GROOM (object);

	g_free (self->name);
	g_object_unref (self->layers);
	G_OBJECT_CLASS (lrg_groom_parent_class)->finalize (object);
}

static void
lrg_groom_get_property (GObject    *object,
                        guint       prop_id,
                        GValue     *value,
                        GParamSpec *pspec)
{
	LrgGroom *self = LRG_GROOM (object);

	switch (prop_id)
	{
	case PROP_NAME:
		g_value_set_string (value, self->name);
		break;
	case PROP_SEED:
		g_value_set_uint (value, self->seed);
		break;
	case PROP_LAYERS:
		g_value_set_object (value, self->layers);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_groom_set_property (GObject      *object,
                        guint         prop_id,
                        const GValue *value,
                        GParamSpec   *pspec)
{
	LrgGroom *self = LRG_GROOM (object);

	switch (prop_id)
	{
	case PROP_NAME:
		if (g_set_str (&self->name, g_value_get_string (value)))
			g_object_notify_by_pspec (object, pspec);
		break;
	case PROP_SEED:
		if (self->seed != g_value_get_uint (value))
		{
			self->seed = g_value_get_uint (value);
			g_object_notify_by_pspec (object, pspec);
		}
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_groom_class_init (LrgGroomClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->finalize = lrg_groom_finalize;
	object_class->get_property = lrg_groom_get_property;
	object_class->set_property = lrg_groom_set_property;

	/**
	 * LrgGroom:name:
	 *
	 * The groom's name.
	 *
	 * Since: 0.34
	 */
	properties[PROP_NAME] = g_param_spec_string ("name", NULL, "Name", NULL, rw);

	/**
	 * LrgGroom:seed:
	 *
	 * Random seed of the whole groom: another one gives another individual.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SEED] = g_param_spec_uint ("seed", NULL, "Random seed", 0, G_MAXUINT32, 0, rw);

	/**
	 * LrgGroom:layers: (type GListModel)
	 *
	 * The layers, a list of #LrgGroomLayer.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LAYERS] = g_param_spec_object ("layers", NULL, "Layers", G_TYPE_LIST_MODEL,
	                                               G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	lrg_data_loader_set_param_item_type (properties[PROP_LAYERS], LRG_TYPE_GROOM_LAYER);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_groom_init (LrgGroom *self)
{
	self->layers = g_list_store_new (LRG_TYPE_GROOM_LAYER);
}

LrgGroom *
lrg_groom_new (const gchar *name)
{
	return (LrgGroom *) g_object_new (LRG_TYPE_GROOM, "name", name, NULL);
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static LrgDataLoader *
new_loader (void)
{
	g_autoptr(LrgRegistry)  registry = lrg_registry_new ();
	LrgDataLoader          *loader = lrg_data_loader_new ();

	lrg_registry_register (registry, "groom", LRG_TYPE_GROOM);
	lrg_registry_register (registry, "groom-layer", LRG_TYPE_GROOM_LAYER);
	lrg_registry_register (registry, "feather", LRG_TYPE_FEATHER);
	lrg_registry_register (registry, "feather-row", LRG_TYPE_FEATHER_ROW);
	lrg_registry_register (registry, "groom-guide", LRG_TYPE_GROOM_GUIDE);
	lrg_registry_register (registry, "groom-shape", LRG_TYPE_GROOM_SHAPE);
	lrg_data_loader_set_registry (loader, registry);
	return loader;
}

static gboolean
check_object (gpointer      object,
              const gchar  *source,
              const gchar  *where,
              guint         index,
              GError      **error)
{
	const gchar *problem = object != NULL ? _lrg_groom_fields_problem (object) : NULL;

	if (problem == NULL)
		return TRUE;
	g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "%s: %s/%u/%s", source, where, index,
	             problem);
	return FALSE;
}

/* what the property setters could not take: vectors and point lists are
 * text to the loader, which cannot check them */
static LrgGroom *
check_document (LrgGroom     *self,
                const gchar  *source,
                GError      **error)
{
	guint n = self != NULL ? lrg_groom_get_n_layers (self) : 0;
	guint i;
	guint k;
	guint j;

	for (i = 0; i < n; i++)
	{
		LrgGroomLayer    *layer = lrg_groom_get_layer (self, i);
		g_autofree gchar *where = g_strdup_printf ("/layers/%u", i);
		GListModel       *lists[6];
		const gchar      *names[6] = { "rows", "guides", "exclude", "trims", "attract", "within" };

		lists[0] = G_LIST_MODEL (layer->rows);
		lists[1] = G_LIST_MODEL (layer->guides);
		lists[2] = G_LIST_MODEL (layer->exclude);
		lists[3] = G_LIST_MODEL (layer->trims);
		lists[4] = G_LIST_MODEL (layer->attract);
		lists[5] = G_LIST_MODEL (layer->within);
		if (!check_object (layer, source, "/layers", i, error))
			goto bad;
		if (layer->feather != NULL && _lrg_groom_fields_problem (layer->feather) != NULL)
		{
			g_set_error (error, LRG_DATA_LOADER_ERROR, LRG_DATA_LOADER_ERROR_PROPERTY, "%s: %s/feather/%s", source,
			             where, _lrg_groom_fields_problem (layer->feather));
			goto bad;
		}
		for (k = 0; k < G_N_ELEMENTS (lists); k++)
		{
			g_autofree gchar *path = g_strdup_printf ("%s/%s", where, names[k]);

			for (j = 0; j < g_list_model_get_n_items (lists[k]); j++)
			{
				g_autoptr(GObject) item = (GObject *) g_list_model_get_item (lists[k], j);

				if (!check_object (item, source, path, j, error))
					goto bad;
			}
		}
	}
	return self;

bad:
	g_object_unref (self);
	return NULL;
}

LrgGroom *
lrg_groom_new_from_file (const gchar  *path,
                         GError      **error)
{
	g_autoptr(LrgDataLoader) loader = NULL;

	g_return_val_if_fail (path != NULL, NULL);
	loader = new_loader ();
	return check_document ((LrgGroom *) lrg_data_loader_load_composite_file (loader, path, LRG_TYPE_GROOM, error), path,
	                       error);
}

LrgGroom *
lrg_groom_new_from_data (const gchar  *data,
                         gssize        length,
                         GError      **error)
{
	g_autoptr(LrgDataLoader) loader = NULL;

	g_return_val_if_fail (data != NULL, NULL);
	loader = new_loader ();
	return check_document ((LrgGroom *) lrg_data_loader_load_composite_data (loader, data, length, LRG_TYPE_GROOM, NULL,
	                                                                         error),
	                       "groom", error);
}

gchar *
lrg_groom_save_to_data (LrgGroom  *self,
                        gsize     *length,
                        GError   **error)
{
	g_autoptr(LrgDataLoader) loader = NULL;

	g_return_val_if_fail (LRG_IS_GROOM (self), NULL);
	loader = new_loader ();
	return lrg_data_loader_save_to_data (loader, G_OBJECT (self), length, error);
}

gboolean
lrg_groom_save_to_file (LrgGroom     *self,
                        const gchar  *path,
                        GError      **error)
{
	g_autoptr(LrgDataLoader) loader = NULL;

	g_return_val_if_fail (LRG_IS_GROOM (self) && path != NULL, FALSE);
	loader = new_loader ();
	return lrg_data_loader_save_to_file (loader, G_OBJECT (self), path, error);
}

/* ==========================================================================
 * Layers and growing
 * ========================================================================== */

void
lrg_groom_add_layer (LrgGroom      *self,
                     LrgGroomLayer *layer)
{
	g_return_if_fail (LRG_IS_GROOM (self) && LRG_IS_GROOM_LAYER (layer));
	g_list_store_append (self->layers, layer);
}

gboolean
lrg_groom_remove_layer (LrgGroom *self,
                        guint     index)
{
	g_return_val_if_fail (LRG_IS_GROOM (self), FALSE);
	if (index >= g_list_model_get_n_items (G_LIST_MODEL (self->layers)))
		return FALSE;
	g_list_store_remove (self->layers, index);
	return TRUE;
}

guint
lrg_groom_get_n_layers (LrgGroom *self)
{
	g_return_val_if_fail (LRG_IS_GROOM (self), 0);
	return g_list_model_get_n_items (G_LIST_MODEL (self->layers));
}

LrgGroomLayer *
lrg_groom_get_layer (LrgGroom *self,
                     guint     index)
{
	g_autoptr(LrgGroomLayer) layer = NULL;

	g_return_val_if_fail (LRG_IS_GROOM (self), NULL);
	layer = (LrgGroomLayer *) g_list_model_get_item (G_LIST_MODEL (self->layers), index);
	return layer;   /* the list keeps it */
}

LrgGroomCoat *
lrg_groom_grow (LrgGroom           *self,
                const LrgMeshData  *skin,
                GError            **error)
{
	g_autoptr(LrgMeshSurface) surface = NULL;
	g_autoptr(GPtrArray)      layers = NULL;
	guint                     n;
	guint                     i;

	g_return_val_if_fail (LRG_IS_GROOM (self) && skin != NULL, NULL);
	surface = lrg_mesh_surface_new (skin, NULL, error);
	if (surface == NULL)
		return NULL;
	layers = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_groom_coat_layer_free);
	n = lrg_groom_get_n_layers (self);
	for (i = 0; i < n; i++)
	{
		LrgGroomLayer  *layer = lrg_groom_get_layer (self, i);
		GroomCoatLayer *grown;

		if (layer == NULL || !layer->enabled)
			continue;
		grown = _lrg_groom_grow_layer (layer, lrg_hash_mix (self->seed + i * 0x9e3779b9U), surface, error);
		if (grown == NULL)
		{
			g_prefix_error (error, "Layer '%s': ", layer->name != NULL ? layer->name : "");
			return NULL;
		}
		g_ptr_array_add (layers, grown);
	}
	return _lrg_groom_coat_new (skin, g_steal_pointer (&layers));
}
