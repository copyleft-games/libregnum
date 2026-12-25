/* lrg-make-parts.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The switches of joints, straps, changes and loose stuff, and the constants of
 * their laws.  All are off; what a constant is set to is what nature has.
 */

#include "config.h"

#include "lrg-make-level-private.h"
#include "lrg-substance-parts.h"

void
_lrg_make_know_parts (void)
{
	static const struct
	{
		const gchar *part;
		const gchar *setting;
		const gchar *unit;
		gdouble      real;
		const gchar *meaning;
	} settings[] = {
		{ "joints", "gives", "1", 1.0, "how far nails, bolts and welds bend before they go; 0: they snap" },
		{ "joints", "ageing", "1", 1.0, "how fast loads that stay wear joints out" },
		{ "joints", "loosens", "1", 1.0, "how fast loads that go to and fro work them loose" },
		{ "joints", "shrinks", "1", 0.75, "share of its pull a nail loses when wood was wet and dry again" },
		{ "joints", "bearing", "1", 0.082, "Eurocode 5, 8.15: how hard wood presses on a nail" },
		{ "joints", "bending", "1", 0.3, "Eurocode 5, 8.14: what bending a nail takes" },
		{ "joints", "splitting", "1", 14.0, "Eurocode 5, 8.4: when a beam splits along its grain" },
		{ "joints", "loudness", "1", 1.0, "how loud they creak and crack" },
		{ "straps", "stretch", "1", 1.0, "how far they stretch" },
		{ "straps", "damping", "1", 1.0, "how fast their swinging dies away" },
		{ "straps", "ageing", "1", 1.0, "how fast loads that stay wear them out" },
		{ "straps", "sawing", "1", 1.0, "how fast an edge saws through them" },
		{ "straps", "creaks", "1", 0.01, "by what share its pull changes before it slips in its buckle; 0: no creaking" },
		{ "straps", "loudness", "1", 1.0, "how loud they hum, creak and snap" },
		{ "change", "warms-air", "1", 1.0, "share of its heat, steam and gas that goes into the air of the level" },
		{ "loose", "angle", "1", 1.0, "how steep it stands, by what its material says" },
		{ "loose", "bearing", "1", 1.0, "how hard it is to press in" }
	};
	guint i;

	lrg_substance_part_register ("straps", "straps, ropes and cables stretch, hum, fray and snap");
	lrg_substance_part_register ("loose", "sand, soil and snow lie in heaps, slide, and keep footprints");
	for (i = 0; i < G_N_ELEMENTS (settings); i++)
		lrg_substance_part_register_setting (settings[i].part, settings[i].setting, settings[i].unit, settings[i].real, settings[i].meaning);
}

gboolean
_lrg_make_switch_changed (MakeSwitch  *self,
                          GObject     *thing,
                          const gchar *part)
{
	if (self->asked && self->generation == lrg_substance_parts_get_generation ())
		return FALSE;
	self->generation = lrg_substance_parts_get_generation ();
	self->on = lrg_substance_part_is_on (thing, part);
	self->factor = self->on ? lrg_substance_part_get_factor (thing, part) : 1.0;
	/* the first answer is news as well, and so are settings that may be others now */
	self->asked = TRUE;
	return TRUE;
}
