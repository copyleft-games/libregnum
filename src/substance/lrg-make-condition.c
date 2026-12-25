/* lrg-make-condition.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The only place where joints, straps and changes learn what a thing has been
 * through and is made of.  A game says it (lrg_stuff_set_condition_reader()), or the
 * LrgWeightComponent of the thing does, which has it from an LrgCondition.
 */

#include "config.h"

#include <string.h>

#include "../world3d/lrg-entity3d.h"
#include "lrg-laminate.h"
#include "lrg-make-level-private.h"
#include "lrg-weight-component.h"

static LrgStuffConditionFunc reader;
static gpointer              reader_data;
static GDestroyNotify        reader_destroy;

void
lrg_stuff_set_condition_reader (LrgStuffConditionFunc read,
                                gpointer              user_data,
                                GDestroyNotify        destroy)
{
	if (reader_destroy != NULL)
		reader_destroy (reader_data);
	reader = read;
	reader_data = user_data;
	reader_destroy = destroy;
}

gboolean
_lrg_make_read_condition (LrgEntity3D *entity,
                          gdouble     *out_temperature,
                          gdouble     *out_wetness,
                          gdouble     *out_loss,
                          gdouble     *out_rot)
{
	LrgComponent *weight;
	gfloat        numbers[4];

	*out_temperature = *out_wetness = *out_loss = *out_rot = NAN;
	if (entity == NULL)
		return FALSE;
	if (reader != NULL && reader (G_OBJECT (entity), out_temperature, out_wetness, out_loss, out_rot, reader_data))
		return TRUE;
	weight = lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT);
	if (weight == NULL)
		return FALSE;
	g_object_get (weight, "temperature", &numbers[0], "wetness", &numbers[1], "lost", &numbers[2], "charred", &numbers[3], NULL);
	*out_temperature = numbers[0];
	*out_wetness = numbers[1];
	*out_loss = (gdouble) numbers[2] + numbers[3];
	return TRUE;
}

LrgStuff *
_lrg_make_stuff_of (LrgEntity3D *entity)
{
	LrgComponent          *weight = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT) : NULL;
	g_autofree gchar      *made_of = NULL;
	gchar                 *end;

	if (weight == NULL)
		return NULL;
	g_object_get (weight, "made-of", &made_of, NULL);
	if (made_of == NULL)
		return NULL;
	/* one list for each collider: the first is the thing itself */
	end = strchr (made_of, ';');
	if (end != NULL)
		*end = '\0';
	return lrg_stuff_find (g_strstrip (made_of));
}
