/* lrg-living-effort.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-living-effort-private.h"
#include "lrg-living-private.h"
#include "lrg-muscle-private.h"

gfloat
_lrg_living_body_get_effort (LrgLivingBody *self,
                             const gchar   *bone)
{
	LrgPhysicsAsset *asset = lrg_ragdoll_get_asset (self->ragdoll);
	const gint       part = lrg_physics_asset_find_part (asset, bone);
	const LrgMuscle *muscle = part >= 0 && (guint) part < self->n ? self->parts[part].muscle : NULL;
	gfloat           most = 0.0f;
	gfloat           share = 1.0f;
	guint            k;

	if (muscle == NULL || !self->awake)
		return 0.0f;
	for (k = 0; k < 3; k++)
	{
		const gfloat able = muscle->gave[k] < 0.0f ? -muscle->most[k][0] : muscle->most[k][1];

		if (able > 1.0f)
			most = MAX (most, fabsf (muscle->gave[k]) / able);
	}
	/* who is weak has less that can tense */
	if (self->parts[part].region >= 0 && self->parts[part].region < LRG_LIVING_N_REGIONS)
		share = self->region[self->parts[part].region];
	return CLAMP (most, 0.0f, 1.0f) * CLAMP (share * self->strength, 0.0f, 1.0f);
}
