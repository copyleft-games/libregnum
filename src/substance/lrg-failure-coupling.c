/* lrg-failure-coupling.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-failure-coupling-private.h"
#include "lrg-layers.h"
#include "lrg-substance-library.h"
#include "lrg-weight-component.h"

/* the name of the thickest layer of a list like "steel 0.8 mm, wool 20 mm; oak" */
static gchar *
thickest (const gchar *text)
{
	g_autofree gchar     *first = g_strndup (text, strcspn (text, ";"));
	g_autoptr(LrgLayers)  layers = lrg_layers_new_from_text (first, NULL);
	const gchar          *name = NULL;
	gdouble               most = -1.0;
	guint                 i;

	for (i = 0; layers != NULL && i < lrg_layers_get_n (layers); i++)
	{
		const gdouble thick = lrg_layers_get_thickness (layers, i);

		/* a gap between them is nothing to be made of */
		if (thick > most && g_ascii_strcasecmp (lrg_layers_get_name (layers, i), "air") != 0)
		{
			most = thick;
			name = lrg_layers_get_name (layers, i);
		}
	}
	return g_strdup (name);
}

LrgSubstance *
_lrg_failure_coupling_find (LrgEntity3D   *entity,
                            const gchar   *name,
                            gchar        **known,
                            LrgSubstance  *before)
{
	g_autofree gchar *words = NULL;
	g_autofree gchar *wanted = NULL;
	LrgSubstance     *substance;
	g_autoptr(GError) error = NULL;

	if (name != NULL && *name != '\0')
		words = g_strdup (name);
	else if (entity != NULL)
	{
		LrgComponent *weight = lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT);

		if (weight != NULL)
			g_object_get (weight, "made-of", &words, NULL);
	}
	if (g_strcmp0 (words, *known) == 0)
		return before;
	g_free (*known);
	*known = g_strdup (words);
	if (words == NULL || *words == '\0')
		return NULL;
	wanted = thickest (words);
	if (wanted == NULL)
		return NULL;
	substance = lrg_substance_library_get (lrg_substance_library_get_default (), wanted, &error);
	if (substance == NULL)
		g_warning ("failure-panel3d: %s", error->message);
	return substance;
}

static void
clear_coat (gpointer data)
{
	g_clear_object (&((FailureCoat *) data)->substance);
}

static void
add_coat (GArray            *into,
          const FailureCoat *coat,
          gdouble            thickness,
          gdouble            gap)
{
	FailureCoat own = *coat;

	g_object_ref (own.substance);
	own.thickness = thickness;
	own.gap = into->len > 0 ? gap : 0.0;
	g_array_append_val (into, own);
}

GArray *
_lrg_failure_coupling_coats (LrgEntity3D *entity,
                             const gchar *name,
                             gdouble      thick,
                             gboolean    *hollow)
{
	const gboolean    own = name != NULL && *name != '\0';
	g_autofree gchar *words = NULL;

	if (!own && entity != NULL)
	{
		LrgComponent *weight = lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT);

		if (weight != NULL)
			g_object_get (weight, "made-of", &words, NULL);
	}
	return _lrg_failure_coupling_coats_of (own ? name : words, own, thick, hollow);
}

GArray *
_lrg_failure_coupling_coats_of (const gchar *words,
                                gboolean     own,
                                gdouble      thick,
                                gboolean    *hollow)
{
	GArray               *out = g_array_new (FALSE, TRUE, sizeof (FailureCoat));
	g_autoptr(GArray)     read = g_array_new (FALSE, TRUE, sizeof (FailureCoat));
	g_autofree gchar     *first = NULL;
	g_autoptr(LrgLayers)  layers = NULL;
	gdouble               sum = 0.0;
	gdouble               gap = 0.0;
	guint                 n_rest = 0;
	guint                 i;

	*hollow = FALSE;
	g_array_set_clear_func (out, clear_coat);
	g_array_set_clear_func (read, clear_coat);
	if (words == NULL || *words == '\0')
		return out;
	first = g_strndup (words, strcspn (words, ";"));
	layers = lrg_layers_new_from_text (first, NULL);
	for (i = 0; layers != NULL && i < lrg_layers_get_n (layers); i++)
	{
		const gdouble  m = lrg_layers_get_thickness (layers, i);
		const gchar   *called = lrg_layers_get_name (layers, i);
		FailureCoat    coat = { NULL, 0.0, 0.0 };

		if (g_ascii_strcasecmp (called, "air") == 0)
		{
			gap += isfinite (m) ? m : 0.0;
			continue;
		}
		coat.substance = lrg_substance_library_get (lrg_substance_library_get_default (), called, NULL);
		if (coat.substance == NULL)
			continue;            /* _lrg_failure_coupling_find() has told of it */
		g_object_ref (coat.substance);
		coat.thickness = isfinite (m) ? m : 0.0;
		coat.gap = read->len > 0 ? gap : 0.0;
		sum += coat.thickness + coat.gap;
		n_rest += coat.thickness > 0.0 ? 0u : 1u;
		gap = 0.0;
		g_array_append_val (read, coat);
	}
	if (read->len == 0)
		return out;
#define READ(i) (&g_array_index (read, FailureCoat, i))
	if (!(thick > 0.0))
	{
		/* another shape: a wall when all of them say how thick they are */
		*hollow = n_rest == 0;
		for (i = 0; i < read->len; i++)
			add_coat (out, READ (i), READ (i)->thickness, READ (i)->gap);
		return out;
	}
	if (read->len == 1 && (own || n_rest > 0 || 2.0 * sum >= thick))
	{
		add_coat (out, READ (0), thick, 0.0);
		return out;
	}
	if (own)
	{
		/* what is said is made to fit: the rest is shared by who says nothing, or is air
		 * between them; too much is too much for all */
		const gdouble scale = sum > thick || (n_rest > 0 && sum > 0.95 * thick) ? (n_rest > 0 ? 0.95 : 1.0) * thick / sum : 1.0;
		const gdouble rest = MAX (thick - scale * sum, 0.0);

		for (i = 0; i < read->len; i++)
			add_coat (out, READ (i), READ (i)->thickness > 0.0 ? scale * READ (i)->thickness : rest / n_rest,
			          scale * READ (i)->gap + (n_rest == 0 && rest > 1e-3 * thick ? rest / (read->len - 1u) : 0.0));
		return out;
	}
	if (2.0 * sum >= thick)
	{
		/* they do not fit in: as if it were the thickest alone */
		guint most = 0;

		for (i = 1; i < read->len; i++)
			if (READ (i)->thickness > READ (most)->thickness || !(READ (i)->thickness > 0.0))
				most = i;
		add_coat (out, READ (most), thick, 0.0);
		return out;
	}
	/* from the outside in, and out again behind */
	for (i = 0; i < read->len && READ (i)->thickness > 0.0; i++)
		add_coat (out, READ (i), READ (i)->thickness, READ (i)->gap);
	gap = thick - 2.0 * sum;
	if (i < read->len)
	{
		add_coat (out, READ (i), gap, READ (i)->gap);
		gap = READ (i)->gap;
	}
	while (i > 0)
	{
		i--;
		add_coat (out, READ (i), READ (i)->thickness, gap);
		gap = READ (i)->gap;
	}
#undef READ
	return out;
}

void
_lrg_failure_coupling_read (LrgEntity3D  *entity,
                            FailureState *out)
{
	LrgComponent *weight = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT) : NULL;

	out->lost = 0.0;
	out->temperature = 293.15;
	out->wetness = 0.0;
	if (weight != NULL && lrg_component_get_enabled (weight))
	{
		gdouble charred = 0.0;

		g_object_get (weight, "lost", &out->lost, "charred", &charred, "temperature", &out->temperature, "wetness", &out->wetness, NULL);
		/* char holds nothing */
		out->lost += charred;
	}
}
