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

		if (thick > most)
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
