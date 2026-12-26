/* lrg-condition-kinds.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../bond/lrg-volatility.h"
#include "lrg-condition-private.h"

struct _LrgConditionKinds
{
	GObject    parent_instance;
	GPtrArray *channels;   /* LrgConditionChannelInfo */
	GPtrArray *layers;     /* LrgConditionLayerKind */
	guint64    stamp;
};

G_DEFINE_FINAL_TYPE (LrgConditionKinds, lrg_condition_kinds, G_TYPE_OBJECT)

G_DEFINE_QUARK (lrg-condition-error-quark, lrg_condition_error)

GType
lrg_condition_law_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_CONDITION_LAW_NONE, "LRG_CONDITION_LAW_NONE", "none" },
			{ LRG_CONDITION_LAW_FOLLOW, "LRG_CONDITION_LAW_FOLLOW", "follow" },
			{ LRG_CONDITION_LAW_SOAK, "LRG_CONDITION_LAW_SOAK", "soak" },
			{ LRG_CONDITION_LAW_CORRODE, "LRG_CONDITION_LAW_CORRODE", "corrode" },
			{ LRG_CONDITION_LAW_FADE, "LRG_CONDITION_LAW_FADE", "fade" },
			{ LRG_CONDITION_LAW_CUSTOM, "LRG_CONDITION_LAW_CUSTOM", "custom" },
			{ LRG_CONDITION_LAW_FILM, "LRG_CONDITION_LAW_FILM", "film" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static (g_intern_static_string ("LrgConditionLaw"), values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

/* Never the same twice, so that who remembers one knows when to look again. */
static void
changed (LrgConditionKinds *self)
{
	static gsize last = 0;

	self->stamp = (guint64) g_atomic_pointer_add (&last, 1) + 1;
}

guint64
_lrg_condition_kinds_stamp (LrgConditionKinds *self)
{
	return self->stamp;
}

static const LrgConditionChannel builtin_channels[] = {
	{ LRG_CONDITION_TEMPERATURE, "K", 0.0, 1e4, 293.15, 0.1, TRUE, FALSE, LRG_CONDITION_LAW_FOLLOW, 0.0 },
	{ LRG_CONDITION_WATER, "kg/m2", 0.0, 1000.0, 0.0, 1e-4, FALSE, FALSE, LRG_CONDITION_LAW_SOAK, 1.0 },
	{ LRG_CONDITION_RUST, "m", 0.0, 1.0, 0.0, 1e-6, FALSE, TRUE, LRG_CONDITION_LAW_CORRODE, 0.0 },
	{ LRG_CONDITION_WEAR, "m", 0.0, 1.0, 0.0, 1e-6, FALSE, TRUE, LRG_CONDITION_LAW_NONE, 0.0 },
	{ LRG_CONDITION_CHAR, "m", 0.0, 10.0, 0.0, 1e-5, FALSE, TRUE, LRG_CONDITION_LAW_NONE, 0.0 },
	{ LRG_CONDITION_ROT, "1", 0.0, 1.0, 0.0, 1e-3, TRUE, FALSE, LRG_CONDITION_LAW_NONE, 0.0 },
	{ LRG_CONDITION_DENT, "m", -10.0, 10.0, 0.0, 1e-4, TRUE, FALSE, LRG_CONDITION_LAW_NONE, 0.0 },
	{ LRG_CONDITION_CRACK, "1", 0.0, 1.0, 0.0, 1e-3, TRUE, FALSE, LRG_CONDITION_LAW_NONE, 0.0 },
	{ LRG_CONDITION_FILM, "kg/m2", 0.0, 1000.0, 0.0, 1e-4, FALSE, FALSE, LRG_CONDITION_LAW_FILM, 1.0 }
};

/* How much water is in them is known (blood: four fifths; wet mud: a quarter); how
 * fast rain takes them is guessed. */
static const LrgConditionLayerKind builtin_layers[] = {
	{ "dust", 1e-5, 0.0, 0.5, 0.5, 0.0 },
	{ "mud", 1e-4, 0.35, 0.3, 0.1, 0.0 },
	{ "blood", 1e-5, 4.0, 0.5, 0.05, 0.0 },
	{ "paint", 1e-4, 0.6, 0.02, 0.0, 0.05 },
	{ "oil", 1e-5, 0.0, 0.01, 0.01, 0.02 },
	{ "soot", 1e-5, 0.0, 0.1, 0.1, 0.0 },
	{ "salt", 1e-5, 0.0, 2.0, 2.0, 0.0 },
	{ "rust-stain", 1e-5, 0.0, 0.0002, 0.0002, 0.0 }
};

static void
channel_free (gpointer data)
{
	LrgConditionChannelInfo *info = data;

	if (info->destroy != NULL)
		info->destroy (info->user_data);
	g_free ((gchar *) info->def.name);
	g_free ((gchar *) info->def.unit);
	g_free (info);
}

static void
layer_free (gpointer data)
{
	LrgConditionLayerKind *kind = data;

	g_free ((gchar *) kind->name);
	g_free (kind);
}

static void
lrg_condition_kinds_finalize (GObject *object)
{
	LrgConditionKinds *self = LRG_CONDITION_KINDS (object);

	g_ptr_array_unref (self->channels);
	g_ptr_array_unref (self->layers);
	G_OBJECT_CLASS (lrg_condition_kinds_parent_class)->finalize (object);
}

static void
lrg_condition_kinds_class_init (LrgConditionKindsClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_condition_kinds_finalize;
}

static void
lrg_condition_kinds_init (LrgConditionKinds *self)
{
	guint i;

	self->channels = g_ptr_array_new_with_free_func (channel_free);
	self->layers = g_ptr_array_new_with_free_func (layer_free);
	for (i = 0; i < G_N_ELEMENTS (builtin_channels); i++)
		(void) lrg_condition_kinds_add_channel (self, &builtin_channels[i], NULL, NULL, NULL, NULL);
	for (i = 0; i < G_N_ELEMENTS (builtin_layers); i++)
		(void) lrg_condition_kinds_add_layer (self, &builtin_layers[i], NULL);
}

LrgConditionKinds *
lrg_condition_kinds_new (void)
{
	return g_object_new (LRG_TYPE_CONDITION_KINDS, NULL);
}

LrgConditionKinds *
_lrg_condition_kinds_new_empty (void)
{
	LrgConditionKinds *self = lrg_condition_kinds_new ();

	g_ptr_array_set_size (self->channels, 0);
	g_ptr_array_set_size (self->layers, 0);
	return self;
}

static gboolean
name_is_good (const gchar *name)
{
	const gchar *c;

	if (name == NULL || !g_ascii_islower (name[0]) || strlen (name) > 63)
		return FALSE;
	for (c = name; *c != '\0'; c++)
		if (!g_ascii_islower (*c) && !g_ascii_isdigit (*c) && *c != '-')
			return FALSE;
	return TRUE;
}

gint
lrg_condition_kinds_add_channel (LrgConditionKinds          *self,
                                 const LrgConditionChannel  *channel,
                                 LrgConditionLawFunc         func,
                                 gpointer                    user_data,
                                 GDestroyNotify              destroy,
                                 GError                    **error)
{
	const gchar             *wrong = NULL;
	LrgConditionChannelInfo *info;
	gint                     at;

	g_return_val_if_fail (LRG_IS_CONDITION_KINDS (self), -1);
	g_return_val_if_fail (channel != NULL, -1);

	if (!name_is_good (channel->name))
		wrong = "its name must be lower case letters, digits and dashes";
	else if (!isfinite (channel->minimum) || !isfinite (channel->maximum) || !(channel->maximum > channel->minimum))
		wrong = "its maximum must be above its minimum";
	else if (!(channel->initial >= channel->minimum && channel->initial <= channel->maximum))
		wrong = "its initial value must be in its range";
	else if (!(channel->precision > 0.0) || (channel->maximum - channel->minimum) / channel->precision > 1e15)
		wrong = "its precision must be above 0, and not finer than a 10^15th of the range";
	else if (!isfinite (channel->rate) || (guint) channel->law > LRG_CONDITION_LAW_FILM)
		wrong = "its law or rate makes no sense";
	else if (channel->law == LRG_CONDITION_LAW_CUSTOM && func == NULL)
		wrong = "a law of its own needs a function";
	else if (channel->law == LRG_CONDITION_LAW_FADE && !(channel->rate > 0.0))
		wrong = "to fade it needs the seconds of a half";
	else if ((channel->law == LRG_CONDITION_LAW_SOAK || channel->law == LRG_CONDITION_LAW_CORRODE || channel->law == LRG_CONDITION_LAW_FILM)
	         && (channel->is_level || channel->minimum != 0.0 || channel->initial != 0.0 || channel->rate < 0.0))
		wrong = "what soaks or corrodes is an amount from 0 on";
	if (wrong != NULL)
	{
		g_set_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID, "channel \"%s\": %s",
		             channel->name != NULL ? channel->name : "", wrong);
		if (destroy != NULL)
			destroy (user_data);
		return -1;
	}

	at = lrg_condition_kinds_find_channel (self, channel->name);
	if (at < 0 && self->channels->len >= LRG_CONDITION_MAX_CHANNELS)
	{
		g_set_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_FULL,
		             "channel \"%s\": there are %d already", channel->name, LRG_CONDITION_MAX_CHANNELS);
		if (destroy != NULL)
			destroy (user_data);
		return -1;
	}
	info = g_new0 (LrgConditionChannelInfo, 1);
	info->def = *channel;
	info->def.name = g_strdup (channel->name);
	info->def.unit = g_strdup (channel->unit);
	info->func = func;
	info->user_data = user_data;
	info->destroy = destroy;
	changed (self);
	if (at < 0)
	{
		g_ptr_array_add (self->channels, info);
		return (gint) self->channels->len - 1;
	}
	channel_free (self->channels->pdata[at]);
	self->channels->pdata[at] = info;
	return at;
}

gint
lrg_condition_kinds_add_liquid (LrgConditionKinds  *self,
                                const gchar        *liquid,
                                GError            **error)
{
	g_autoptr(LrgVolatility) it = NULL;
	g_autoptr(LrgVolatility) water = NULL;
	LrgConditionChannel      channel = { NULL, "kg/m2", 0.0, 1000.0, 0.0, 1e-4, FALSE, FALSE, LRG_CONDITION_LAW_SOAK, 0.0 };
	LrgAirSample             air;
	gdouble                  of_water;

	g_return_val_if_fail (LRG_IS_CONDITION_KINDS (self), -1);

	if (liquid != NULL)
		it = lrg_volatility_new_preset (liquid);
	if (it == NULL)
	{
		g_set_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID, "there is no liquid \"%s\"",
		             liquid != NULL ? liquid : "");
		return -1;
	}
	water = lrg_volatility_new_preset ("water");
	lrg_air_sample_init_standard (&air, 101325.0, 293.15, 0.5);
	of_water = lrg_volatility_get_evaporation (water, 293.15, &air, 0.5, 0.5);
	channel.name = liquid;
	channel.rate = CLAMP (lrg_volatility_get_evaporation (it, 293.15, &air, 0.5, 0.5) / of_water, 0.0, 1000.0);
	return lrg_condition_kinds_add_channel (self, &channel, NULL, NULL, NULL, error);
}

gint
lrg_condition_kinds_add_layer (LrgConditionKinds            *self,
                               const LrgConditionLayerKind  *layer,
                               GError                      **error)
{
	LrgConditionLayerKind *kind;
	gint                   at;

	g_return_val_if_fail (LRG_IS_CONDITION_KINDS (self), -1);
	g_return_val_if_fail (layer != NULL, -1);

	if (!name_is_good (layer->name) || !(layer->precision >= 1e-9 && layer->precision <= 1e3)
	    || !(layer->moisture >= 0.0 && layer->moisture <= 1e3) || !(layer->wash >= 0.0 && layer->wash <= 1e6)
	    || !(layer->wash_dry >= 0.0 && layer->wash_dry <= 1e6) || !(layer->seal >= 0.0 && layer->seal <= 1e6))
	{
		g_set_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_INVALID,
		             "layer \"%s\": a name of lower case letters, a precision above 0 and no number below 0 are needed",
		             layer->name != NULL ? layer->name : "");
		return -1;
	}
	at = lrg_condition_kinds_find_layer (self, layer->name);
	if (at < 0 && self->layers->len >= LRG_CONDITION_MAX_CHANNELS)
	{
		g_set_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_FULL,
		             "layer \"%s\": there are %d already", layer->name, LRG_CONDITION_MAX_CHANNELS);
		return -1;
	}
	kind = g_memdup2 (layer, sizeof *layer);
	kind->name = g_strdup (layer->name);
	changed (self);
	if (at < 0)
	{
		g_ptr_array_add (self->layers, kind);
		return (gint) self->layers->len - 1;
	}
	layer_free (self->layers->pdata[at]);
	self->layers->pdata[at] = kind;
	return at;
}

gint
lrg_condition_kinds_find_channel (LrgConditionKinds *self,
                                  const gchar       *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_CONDITION_KINDS (self), -1);

	for (i = 0; i < self->channels->len; i++)
		if (g_strcmp0 (((LrgConditionChannelInfo *) self->channels->pdata[i])->def.name, name) == 0)
			return (gint) i;
	return -1;
}

gint
lrg_condition_kinds_find_layer (LrgConditionKinds *self,
                                const gchar       *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_CONDITION_KINDS (self), -1);

	for (i = 0; i < self->layers->len; i++)
		if (g_strcmp0 (((LrgConditionLayerKind *) self->layers->pdata[i])->name, name) == 0)
			return (gint) i;
	return -1;
}

const LrgConditionChannel *
lrg_condition_kinds_get_channel (LrgConditionKinds *self,
                                 guint              channel)
{
	g_return_val_if_fail (LRG_IS_CONDITION_KINDS (self), NULL);
	return channel < self->channels->len ? &((LrgConditionChannelInfo *) self->channels->pdata[channel])->def : NULL;
}

const LrgConditionLayerKind *
lrg_condition_kinds_get_layer (LrgConditionKinds *self,
                               guint              layer)
{
	g_return_val_if_fail (LRG_IS_CONDITION_KINDS (self), NULL);
	return layer < self->layers->len ? self->layers->pdata[layer] : NULL;
}

const LrgConditionChannelInfo *
_lrg_condition_kinds_info (LrgConditionKinds *self,
                           guint              channel)
{
	return channel < self->channels->len ? self->channels->pdata[channel] : NULL;
}

guint
_lrg_condition_kinds_n_channels (LrgConditionKinds *self)
{
	return self->channels->len;
}

guint
_lrg_condition_kinds_n_layers (LrgConditionKinds *self)
{
	return self->layers->len;
}
