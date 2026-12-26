/* lrg-layers.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-layers.h"
#include "lrg-make-private.h"
#include "lrg-substance-private.h"
#include "lrg-substance-library.h"
#include "../liquid/lrg-liquid.h"

#define MAX_LAYERS (64u)
/* K, dry, slow: how a density is asked for; mass does not change with warmth */
#define USUAL_TEMPERATURE (293.15)

typedef struct
{
	gchar               *name;
	gdouble              thickness;     /* infinite: the rest */
	gdouble              share;
	gdouble              angle;         /* of its grain, in radians */
	LrgSubstanceAskFunc  ask;
	gpointer             substance;
	GDestroyNotify       destroy;
	gboolean             given;         /* not by name */
	guint                generation;    /* of the finder, when it was looked up */
	guint                changes;       /* of the materials, when nobody knew it */
} Layer;

struct _LrgLayers
{
	gint    ref_count;
	GArray *layers;
};

static struct
{
	LrgSubstanceFindFunc find;
	LrgSubstanceAskFunc  ask;
	GDestroyNotify       release;
	gpointer             user_data;
	GDestroyNotify       destroy;
	guint                generation;
} finder = { NULL, NULL, NULL, NULL, NULL, 1 };

G_DEFINE_BOXED_TYPE (LrgLayers, lrg_layers, lrg_layers_ref, lrg_layers_unref)
G_DEFINE_QUARK (lrg-layers-error-quark, lrg_layers_error)

void
lrg_layers_set_finder (LrgSubstanceFindFunc find,
                       LrgSubstanceAskFunc  ask,
                       GDestroyNotify       release,
                       gpointer             user_data,
                       GDestroyNotify       destroy)
{
	g_return_if_fail (find == NULL || ask != NULL);
	if (finder.destroy != NULL)
		finder.destroy (finder.user_data);
	finder.find = find;
	finder.ask = ask;
	finder.release = release;
	finder.user_data = user_data;
	finder.destroy = destroy;
	finder.generation++;
}

/* a liquid by its name, for what is filled in */
static gdouble
ask_liquid (gpointer     substance,
            const gchar *property,
            gdouble      temperature,
            gdouble      wetness,
            gdouble      rate)
{
	(void) temperature;
	(void) wetness;
	(void) rate;
	if (g_str_equal (property, "density"))
		return ((const LrgLiquid *) substance)->density;
	if (g_str_equal (property, "viscosity"))
		return ((const LrgLiquid *) substance)->viscosity;
	return NAN;
}

gpointer
_lrg_layers_find_liquid (const gchar         *name,
                         LrgSubstanceAskFunc *out_ask,
                         GDestroyNotify      *out_release)
{
	const gchar * const *presets = lrg_liquid_list_presets ();
	guint                i;

	for (i = 0; presets != NULL && presets[i] != NULL; i++)
		if (g_str_equal (presets[i], name))
		{
			*out_ask = ask_liquid;
			*out_release = (GDestroyNotify) lrg_liquid_free;
			return lrg_liquid_new_preset (name);
		}
	return NULL;
}

gpointer
_lrg_layers_find (const gchar         *name,
                  LrgSubstanceAskFunc *out_ask,
                  GDestroyNotify      *out_release)
{
	return _lrg_layers_find_in (NULL, name, out_ask, out_release);
}

gpointer
_lrg_layers_find_in (LrgSubstanceLibrary *library,
                     const gchar         *name,
                     LrgSubstanceAskFunc *out_ask,
                     GDestroyNotify      *out_release)
{
	LrgSubstance *substance;

	if (finder.find != NULL)
	{
		gpointer found = finder.find (name, finder.user_data);

		if (found != NULL)
		{
			*out_ask = finder.ask;
			*out_release = finder.release;
			return found;
		}
	}
	substance = lrg_substance_library_get (library != NULL ? library : lrg_substance_library_get_default (), name, NULL);
	if (substance == NULL)
		return NULL;
	*out_ask = lrg_substance_ask;
	*out_release = g_object_unref;
	return g_object_ref (substance);
}

static void
look_up (Layer *layer)
{
	if (layer->given || (layer->generation == finder.generation && (layer->ask != NULL || layer->changes == _lrg_substance_get_changes ())))
		return;
	if (layer->destroy != NULL)
		layer->destroy (layer->substance);
	layer->ask = NULL;
	layer->destroy = NULL;
	layer->generation = finder.generation;
	layer->changes = _lrg_substance_get_changes ();
	layer->substance = _lrg_layers_find (layer->name, &layer->ask, &layer->destroy);
	if (layer->substance == NULL)
		layer->substance = _lrg_layers_find_liquid (layer->name, &layer->ask, &layer->destroy);
}

static void
clear_layer (gpointer data)
{
	Layer *layer = data;

	if (layer->destroy != NULL)
		layer->destroy (layer->substance);
	g_free (layer->name);
}

static Layer *
get_layer (LrgLayers *self,
           guint      i)
{
	return i < self->layers->len ? &g_array_index (self->layers, Layer, i) : NULL;
}

LrgLayers *
lrg_layers_new (void)
{
	LrgLayers *self = g_new0 (LrgLayers, 1);

	self->ref_count = 1;
	self->layers = g_array_new (FALSE, TRUE, sizeof (Layer));
	g_array_set_clear_func (self->layers, clear_layer);
	return self;
}

LrgLayers *
lrg_layers_ref (LrgLayers *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	g_atomic_int_inc (&self->ref_count);
	return self;
}

void
lrg_layers_unref (LrgLayers *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test (&self->ref_count))
		return;
	g_array_unref (self->layers);
	g_free (self);
}

void
lrg_layers_add_asking (LrgLayers           *self,
                       const gchar         *name,
                       gdouble              thickness,
                       gdouble              share,
                       LrgSubstanceAskFunc  ask,
                       gpointer             substance,
                       GDestroyNotify       destroy)
{
	Layer layer;

	g_return_if_fail (self != NULL && name != NULL);
	if (self->layers->len >= MAX_LAYERS)
	{
		if (destroy != NULL)
			destroy (substance);
		return;
	}
	memset (&layer, 0, sizeof layer);
	layer.name = g_strdup (name);
	layer.thickness = isfinite (thickness) && thickness > 0.0 ? thickness : INFINITY;
	layer.share = isfinite (share) ? CLAMP (share, 0.0, 1.0) : 1.0;
	layer.ask = ask;
	layer.substance = substance;
	layer.destroy = destroy;
	layer.given = ask != NULL;
	g_array_append_val (self->layers, layer);
}

void
lrg_layers_add (LrgLayers   *self,
                const gchar *name,
                gdouble      thickness,
                gdouble      share)
{
	lrg_layers_add_asking (self, name, thickness, share, NULL, NULL, NULL);
}

void
lrg_layers_set_angle (LrgLayers *self,
                      guint      layer,
                      gdouble    angle)
{
	Layer *l;

	g_return_if_fail (self != NULL);
	l = get_layer (self, layer);
	if (l != NULL && isfinite (angle))
		l->angle = angle;
}

gdouble
lrg_layers_get_angle (LrgLayers *self,
                      guint      layer)
{
	const Layer *l;

	g_return_val_if_fail (self != NULL, 0.0);
	l = get_layer (self, layer);
	return l != NULL ? l->angle : 0.0;
}

/* ==========================================================================
 * As text
 * ========================================================================== */

LrgLayers *
lrg_layers_new_from_text (const gchar  *text,
                          GError      **error)
{
	g_autoptr(LrgLayers) self = lrg_layers_new ();
	g_auto(GStrv)        parts = NULL;
	guint                i;

	g_return_val_if_fail (text != NULL, NULL);
	parts = g_strsplit (text, ",", -1);
	if (parts[0] == NULL)
	{
		g_set_error_literal (error, LRG_LAYERS_ERROR, LRG_LAYERS_ERROR_PARSE, "nothing is said of what it is made of");
		return NULL;
	}
	if (g_strv_length (parts) > MAX_LAYERS)
	{
		g_set_error (error, LRG_LAYERS_ERROR, LRG_LAYERS_ERROR_PARSE, "more than %u layers", MAX_LAYERS);
		return NULL;
	}
	for (i = 0; parts[i] != NULL; i++)
	{
		const gchar *p = g_strstrip (parts[i]);
		gsize        length = strcspn (p, " \t\n");
		g_autofree gchar *name = g_strndup (p, length);
		gdouble      thickness = LRG_LAYERS_REST;
		gdouble      share = 1.0;
		gdouble      angle = 0.0;

		if (length == 0 || g_ascii_isdigit (*name))
		{
			g_set_error (error, LRG_LAYERS_ERROR, LRG_LAYERS_ERROR_PARSE,
			             "\"%s\": a layer begins with the name of a material: \"oak 20 mm\"", p);
			return NULL;
		}
		for (p += length; *(p += strspn (p, " \t\n")) != '\0';)
		{
			gchar  *end;
			gdouble value = g_ascii_strtod (p, &end);
			gboolean turned;

			if (end == p || !isfinite (value))
			{
				g_set_error (error, LRG_LAYERS_ERROR, LRG_LAYERS_ERROR_PARSE,
				             "\"%s\": after \"%s\" there may be a thickness, \"20 mm\", how full it is, \"5 %%\", and which way its grain runs, \"90 deg\"", p, name);
				return NULL;
			}
			p = end + strspn (end, " \t\n");
			length = strcspn (p, " \t\n0123456789");
			turned = length == 3 && strncmp (p, "deg", 3) == 0;
			if (turned)
			{
				angle = value * G_PI / 180.0;
				p += length;
				continue;
			}
			if (length == 1 && *p == '%')
				share = value / 100.0;
			else if (length == 2 && strncmp (p, "mm", 2) == 0)
				thickness = value * 1e-3;
			else if (length == 2 && strncmp (p, "cm", 2) == 0)
				thickness = value * 1e-2;
			else if (length == 2 && strncmp (p, "um", 2) == 0)
				thickness = value * 1e-6;
			else if (length == 1 && *p == 'm')
				thickness = value;
			else
			{
				g_set_error (error, LRG_LAYERS_ERROR, LRG_LAYERS_ERROR_PARSE,
				             "\"%s\": a thickness needs a unit: m, cm, mm or um", name);
				return NULL;
			}
			p += length;
			if (share > 1.0 || value <= 0.0)
			{
				g_set_error (error, LRG_LAYERS_ERROR, LRG_LAYERS_ERROR_PARSE, "\"%s\": thinner than nothing or fuller than full", name);
				return NULL;
			}
		}
		lrg_layers_add (self, name, thickness, share);
		lrg_layers_set_angle (self, i, angle);
	}
	return g_steal_pointer (&self);
}

gchar *
lrg_layers_to_text (LrgLayers *self)
{
	GString *text = g_string_new (NULL);
	guint    i;

	g_return_val_if_fail (self != NULL, g_string_free (text, FALSE));
	for (i = 0; i < self->layers->len; i++)
	{
		const Layer *layer = get_layer (self, i);
		gchar        number[G_ASCII_DTOSTR_BUF_SIZE];

		if (i > 0)
			g_string_append (text, ", ");
		g_string_append (text, layer->name);
		if (isfinite (layer->thickness))
			g_string_append_printf (text, " %s mm", g_ascii_formatd (number, sizeof number, "%.9g", layer->thickness * 1e3));
		if (layer->share < 1.0)
			g_string_append_printf (text, " %s %%", g_ascii_formatd (number, sizeof number, "%.9g", layer->share * 100.0));
		if (layer->angle != 0.0)
			g_string_append_printf (text, " %s deg", g_ascii_formatd (number, sizeof number, "%.9g", layer->angle * 180.0 / G_PI));
	}
	return g_string_free (text, FALSE);
}

/* ==========================================================================
 * Asking
 * ========================================================================== */

guint
lrg_layers_get_n (LrgLayers *self)
{
	g_return_val_if_fail (self != NULL, 0);
	return self->layers->len;
}

const gchar *
lrg_layers_get_name (LrgLayers *self,
                     guint      layer)
{
	const Layer *l;

	g_return_val_if_fail (self != NULL, NULL);
	l = get_layer (self, layer);
	return l != NULL ? l->name : NULL;
}

gdouble
lrg_layers_get_thickness (LrgLayers *self,
                          guint      layer)
{
	const Layer *l;

	g_return_val_if_fail (self != NULL, 0.0);
	l = get_layer (self, layer);
	return l != NULL ? l->thickness : 0.0;
}

gdouble
lrg_layers_get_share (LrgLayers *self,
                      guint      layer)
{
	const Layer *l;

	g_return_val_if_fail (self != NULL, 0.0);
	l = get_layer (self, layer);
	return l != NULL ? l->share : 0.0;
}

gdouble
lrg_layers_get_wall (LrgLayers *self)
{
	gdouble wall = 0.0;
	guint   i;

	g_return_val_if_fail (self != NULL, 0.0);
	for (i = 0; i < self->layers->len; i++)
		wall += get_layer (self, i)->thickness;
	return wall;
}

gboolean
lrg_layers_is_known (LrgLayers *self,
                     guint      layer)
{
	Layer *l;

	g_return_val_if_fail (self != NULL, FALSE);
	l = get_layer (self, layer);
	if (l == NULL)
		return FALSE;
	look_up (l);
	return l->ask != NULL;
}

LrgSubstance *
lrg_layers_get_substance (LrgLayers *self,
                          guint      layer)
{
	Layer *l;

	g_return_val_if_fail (self != NULL, NULL);
	l = get_layer (self, layer);
	if (l == NULL)
		return NULL;
	look_up (l);
	return l->ask == lrg_substance_ask ? l->substance : NULL;
}

gdouble
lrg_layers_ask (LrgLayers   *self,
                guint        layer,
                const gchar *property,
                gdouble      temperature,
                gdouble      wetness,
                gdouble      rate)
{
	Layer *l;

	g_return_val_if_fail (self != NULL && property != NULL, NAN);
	l = get_layer (self, layer);
	if (l == NULL)
		return NAN;
	look_up (l);
	return l->ask != NULL ? l->ask (l->substance, property, temperature, wetness, rate) : NAN;
}

gdouble
lrg_layers_get_area_mass (LrgLayers *self)
{
	gdouble mass = 0.0;
	guint   i;

	g_return_val_if_fail (self != NULL, 0.0);
	for (i = 0; i < self->layers->len; i++)
	{
		const Layer  *layer = get_layer (self, i);
		const gdouble density = lrg_layers_ask (self, i, "density", USUAL_TEMPERATURE, 0.0, 0.0);

		if (layer != NULL && isfinite (layer->thickness) && density > 0.0 && isfinite (density))
			mass += density * layer->thickness * layer->share;
	}
	return mass;
}
