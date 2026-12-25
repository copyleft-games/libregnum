/* lrg-make-condition.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The only place where joints, straps and changes learn what a thing has been
 * through.  A game says it, or LrgCondition does once the two are joined.
 */

#include "config.h"

#include "lrg-make-level-private.h"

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
                          gdouble     *out_loss)
{
	*out_temperature = *out_wetness = *out_loss = NAN;
	return reader != NULL && entity != NULL && reader (G_OBJECT (entity), out_temperature, out_wetness, out_loss, reader_data);
}
