/* lrg-substance-level.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Where a level begins and ends for the parts of the material system.  The project is
 * read here, once for all of them: "materials:" switches, "weight:", "condition:",
 * "failure:" and "wounds:" hold constants.
 */

#include "config.h"

#include "lrg-condition-component-private.h"
#include "lrg-failure-settings-private.h"
#include "lrg-made-of-private.h"
#include "lrg-substance-private.h"
#include "lrg-weight-settings-private.h"
#include "lrg-wound-settings-private.h"

void
_lrg_substance_level_enter (LrgWorld3D        *world,
                            const gchar       *manifest,
                            LrgSubstanceParts *parts,
                            gboolean           aside)
{
	const gchar      *called = manifest != NULL ? manifest : "project.ryaml of the pack";
	g_autofree gchar *said = lrg_substance_parts_get_text (parts);
	g_autofree gchar *text = NULL;

	if (manifest != NULL)
		g_file_get_contents (manifest, &text, NULL, NULL);
	else
		text = _lrg_substance_library_read_packed ("project.ryaml");
	/* units of what is set have to be known before a file is read */
	_lrg_failure_settings_learn ();
	_lrg_failure_settings_enter_project (world, text, called);
	if (!aside)
		_lrg_weight_settings_enter_project (text, called);
	_lrg_condition_enter_project (world, text, called);
	_lrg_wound_settings_enter_project (world, text, called);
	if (!aside)
		_lrg_substance_parts_enter_project (text, called);
	/* one that says nothing leaves what another level of this world said */
	if (*said != '\0')
		_lrg_substance_parts_set_of_file (G_OBJECT (world), parts);
}

void
_lrg_substance_level_clear (LrgWorld3D *world)
{
	_lrg_substance_parts_set_of_file (G_OBJECT (world), NULL);
	_lrg_failure_settings_enter_project (world, NULL, NULL);
	_lrg_wound_settings_enter_project (world, NULL, NULL);
	_lrg_condition_forget (world);
	if (lrg_world3d_has_destruction (world))
		_lrg_made_of_note_world (G_OBJECT (lrg_world3d_get_destruction (world)), world);
}
