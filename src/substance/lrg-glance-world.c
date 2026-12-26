/* lrg-glance-world.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What things in a level are made of, as far as something glances off them.
 */

#include "config.h"

#include "lrg-failure-component.h"
#include "lrg-failure-pieces-private.h"
#include "lrg-glance-private.h"
#include "lrg-made-of.h"
#include "lrg-substance-library.h"
#include "../air/lrg-contact-sounds-private.h"

LrgSubstance *
_lrg_glance_find_made (LrgWorld3D *world,
                       guint       body)
{
	/* a material of the library for each that the air knows, in their order */
	static const gchar *const usual[] = {
		"plaster", "tile", "concrete", "brick", "gypsum-board", "pine", "oak", "mild-steel", "window-glass", "soil", "carpet", "soft-rubber", "brass", "lead"
	};
	LrgEntity3D         *entity = lrg_world3d_find_body_entity (world, body);
	g_autoptr(LrgMadeOf) made = entity != NULL ? lrg_made_of_find (entity) : NULL;
	LrgSubstance        *of = made != NULL ? lrg_made_of_get_outside (made) : NULL;

	if (of == NULL)
	{
		const guint kind = (guint) _lrg_air_body_material (world, body);

		of = kind < G_N_ELEMENTS (usual) ? lrg_substance_library_get (lrg_substance_library_get_default (), usual[kind], NULL) : NULL;
	}
	return of != NULL ? g_object_ref (of) : NULL;
}
