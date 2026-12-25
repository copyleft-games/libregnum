/* lrg-weight-condition.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>

#include "lrg-weight-condition.h"
#include "lrg-condition-component.h"
#include "lrg-condition-private.h"
#include "lrg-substance-parts.h"
#include "lrg-weight-component-private.h"
#include "lrg-surface-drops-component.h"
#include "lrg-surface-drops-private.h"

typedef struct
{
	gdouble water;       /* kg in it */
	gdouble film;        /* kg/m2 on it */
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
	out->film = MAX (mean_of (kinds, condition, LRG_CONDITION_FILM, 0.0), 0.0);
	out->charred = MAX (mean_of (kinds, condition, LRG_CONDITION_CHAR, 0.0), 0.0);
	/* rust, wear and whatever else a game says takes thickness; char stays, lighter */
	out->lost = MAX (deep - lrg_condition_get_thickness (condition, deep, -1) - out->charred, 0.0);
	/* the film on it, other liquids and all layers with the water that is in them */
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

/* kg of water in it, as by the kg it has */
static void
take_water (LrgWeightComponent *self,
            const State        *state)
{
	LrgWeight *weight;
	LrgMass    all;
	gdouble    dry = 0.0;
	guint      i;

	g_object_set (self, "load", CLAMP (state->load, 0.0, 1e9), "wetness", 0.0, NULL);
	_lrg_weight_component_set_film (self, state->film);
	weight = lrg_weight_component_get_weight (self);
	if (weight == NULL || !(state->water > 0.0))
		return;
	/* what is left of it, dry and without what is in it */
	for (i = 0; i < lrg_weight_get_n_parts (weight); i++)
	{
		LrgMass inside;

		if (lrg_weight_get_layers (weight, i) == NULL || !lrg_weight_get_part_mass (weight, i, &all))
			continue;
		dry += all.mass - (lrg_weight_get_filling (weight, i, &inside) ? inside.mass : 0.0);
	}
	dry -= state->load;
	if (dry > 0.0)
		g_object_set (self, "wetness", MIN (state->water / dry, 1000.0), NULL);
}

void
lrg_weight_component_set_condition (LrgWeightComponent *self,
                                    LrgConditionKinds  *kinds,
                                    const LrgCondition *condition)
{
	State state;

	g_return_if_fail (LRG_IS_WEIGHT_COMPONENT (self));
	g_return_if_fail (kinds != NULL && condition != NULL);
	read_state (kinds, condition, &state);
	g_object_set (self, "lost", CLAMP (state.lost, 0.0, 100.0), "charred", CLAMP (state.charred, 0.0, 100.0), NULL);
	if (state.temperature >= 1.0 && state.temperature <= 1e5)
		g_object_set (self, "temperature", state.temperature, NULL);
	take_water (self, &state);
}

/* so much of a change is felt: a gram, a hundredth of a millimetre of film, a tenth
 * of a micrometre of thickness, half a degree */
static gboolean
moved (gdouble *seen,
       gdouble  now,
       gdouble  by)
{
	if (fabs (now - *seen) <= by && !(now == 0.0 && *seen != 0.0))
		return FALSE;
	*seen = now;
	return TRUE;
}

void
_lrg_weight_component_follow (LrgWeightComponent *self,
                              LrgEntity3D        *entity,
                              gdouble            *seen)
{
	LrgConditionComponent *beside = entity != NULL ? (LrgConditionComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_CONDITION_COMPONENT) : NULL;
	const LrgCondition    *condition;
	State                  state;
	gboolean               other = FALSE;
	gdouble                beads = 0.0;
	gdouble                beads_area = 1.0;

	/* water the surface-drops3d beside it has taken over weighs on it as well: that is
	 * not in the condition any more, so it counts once */
	if (entity != NULL)
		beads = _lrg_surface_drops_component_get_load (entity, &beads_area);
	condition = beside != NULL && lrg_component_get_enabled (LRG_COMPONENT (beside)) ? lrg_condition_component_get_condition (beside) : NULL;
	if (condition == NULL)
	{
		/* nobody remembers it: what lies on it all the same */
		if ((beads > 0.0 || seen[1] > 0.0) && moved (&seen[1], beads, 1e-3))
			g_object_set (self, "load", CLAMP (beads, 0.0, 1e9), NULL);
		if (beads > 0.0 || seen[2] > 0.0)
			if (moved (&seen[2], beads / beads_area, 0.01))
				_lrg_weight_component_set_film (self, beads / beads_area);
		return;
	}
	read_state (_lrg_condition_get_kinds (condition), condition, &state);
	state.load += beads;
	state.film += beads / beads_area;
	/* only what is remembered counts: the rest stays as somebody said it of the thing */
	if (beads > 0.0 || lrg_substance_part_is_on (G_OBJECT (entity), "soaking"))
	{
		other = moved (&seen[0], state.water, 1e-3) || other;
		other = moved (&seen[1], state.load, 1e-3) || other;
		other = moved (&seen[2], state.film, 0.01) || other;
	}
	/* what is lost changes what the water is a share of */
	if (lrg_substance_part_is_on (G_OBJECT (entity), "decay") && moved (&seen[3], state.lost, 1e-7))
	{
		g_object_set (self, "lost", CLAMP (state.lost, 0.0, 100.0), NULL);
		other = lrg_substance_part_is_on (G_OBJECT (entity), "soaking");
	}
	if (lrg_substance_part_is_on (G_OBJECT (entity), "heat"))
	{
		if (moved (&seen[4], state.charred, 1e-7))
			g_object_set (self, "charred", CLAMP (state.charred, 0.0, 100.0), NULL);
		if (state.temperature >= 1.0 && state.temperature <= 1e5 && moved (&seen[5], state.temperature, 0.5))
			g_object_set (self, "temperature", state.temperature, NULL);
	}
	if (other)
		take_water (self, &state);
}
