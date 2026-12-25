/* lrg-weight-condition.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>

#include "lrg-weight-condition.h"

typedef struct
{
	gdouble water;       /* kg */
	gdouble lost;        /* m */
	gdouble charred;     /* m */
	gdouble load;        /* kg */
	gdouble temperature; /* K, NaN: not known */
} State;

/* the mean of a channel by its name, or @otherwise */
static gdouble
mean_of (LrgConditionKinds  *kinds,
         const LrgCondition *condition,
         const gchar        *name,
         gdouble             otherwise)
{
	const gint channel = lrg_condition_kinds_find_channel (kinds, name);

	return channel >= 0 ? lrg_condition_get (condition, (guint) channel) : otherwise;
}

static void
read_state (LrgConditionKinds  *kinds,
            const LrgCondition *condition,
            State              *out)
{
	/* deep enough that nothing goes through */
	const gdouble deep = 1000.0;

	out->water = MAX (mean_of (kinds, condition, LRG_CONDITION_WATER, 0.0) * lrg_condition_get_area (condition), 0.0);
	out->charred = MAX (mean_of (kinds, condition, LRG_CONDITION_CHAR, 0.0), 0.0);
	/* rust, wear and whatever else a game says takes thickness; char stays, lighter */
	out->lost = MAX (deep - lrg_condition_get_thickness (condition, deep, -1) - out->charred, 0.0);
	/* other liquids and all layers with the water that is in them */
	out->load = MAX (lrg_condition_get_added_mass (condition, 0.0) - out->water, 0.0);
	out->temperature = mean_of (kinds, condition, LRG_CONDITION_TEMPERATURE, NAN);
}

void
lrg_weight_set_condition (LrgWeight          *self,
                          guint               part,
                          LrgConditionKinds  *kinds,
                          const LrgCondition *condition)
{
	State state;

	g_return_if_fail (LRG_IS_WEIGHT (self));
	g_return_if_fail (kinds != NULL && condition != NULL);
	read_state (kinds, condition, &state);
	lrg_weight_set_loss (self, part, state.lost, state.charred);
	lrg_weight_set_water (self, part, state.water);
	lrg_weight_set_load (self, part, state.load);
}

void
lrg_weight_component_set_condition (LrgWeightComponent *self,
                                    LrgConditionKinds  *kinds,
                                    const LrgCondition *condition)
{
	LrgWeight *weight;
	State      state;
	LrgMass    all;
	gdouble    dry = 0.0;
	guint      i;

	g_return_if_fail (LRG_IS_WEIGHT_COMPONENT (self));
	g_return_if_fail (kinds != NULL && condition != NULL);
	read_state (kinds, condition, &state);
	g_object_set (self, "lost", CLAMP (state.lost, 0.0, 100.0), "charred", CLAMP (state.charred, 0.0, 100.0),
	              "load", CLAMP (state.load, 0.0, 1e9), "wetness", 0.0, NULL);
	if (state.temperature >= 1.0 && state.temperature <= 1e5)
		g_object_set (self, "temperature", state.temperature, NULL);
	weight = lrg_weight_component_get_weight (self);
	if (weight == NULL || !(state.water > 0.0))
		return;
	/* what is left of it, dry and without what is in it */
	for (i = 0; i < lrg_weight_get_n_parts (weight); i++)
	{
		LrgMass inside;

		if (lrg_weight_get_layers (weight, i) == NULL || !lrg_weight_get_part_mass (weight, i, &all))
			continue;
		dry += all.mass - (lrg_weight_get_filling (weight, i, &inside) ? inside.mass : 0.0);
	}
	dry -= state.load;
	if (dry > 0.0)
		g_object_set (self, "wetness", MIN (state.water / dry, 1000.0), NULL);
}
