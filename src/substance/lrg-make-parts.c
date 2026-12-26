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
		{ "joints", "strap-stretch", "1", 1.0, "how far straps stretch" },
		{ "joints", "strap-damping", "1", 1.0, "how fast the swinging of straps dies away" },
		{ "joints", "strap-ageing", "1", 1.0, "how fast loads that stay wear straps out" },
		{ "joints", "strap-sawing", "1", 1.0, "how fast an edge saws through straps" },
		{ "joints", "strap-creaks", "1", 0.01, "by what share the pull of a strap changes before it slips in its buckle; 0: no creaking" },
		{ "joints", "strap-loudness", "1", 1.0, "how loud straps hum, creak and snap" },
		{ "bending", "rubber", "1", 1.0, "rubber goes along its own curve; 0: straight up to its strength" },
		{ "bending", "mooney", "1", 1.0, "the second constant of that curve by the first (L. A. Wood 1977: often near 1)" },
		{ "bending", "pressed", "1", 1.0, "wood, foam and cardboard crumple when pressed; 0: they bear as much as when pulled" },
		{ "bending", "locked", "1", 1.0, "the skin of tempered glass is pressed together; 0: it is as weak as its scratches" },
		{ "change", "warms-air", "1", 1.0, "share of its heat, steam and gas that goes into the air of the level" },
		{ "soaking", "wets-air", "1", 1.0, "share of what dries, and of what dripped and dries, that is in the air of the room from then on" },
		{ "soaking", "everything", "1", 1.0, "above 0: things take up water also without a condition3d, when they say what they are made of" },
		{ "decay", "everything", "1", 1.0, "above 0: things rust and rot also without a condition3d, when they say what they are made of" },
		/* set by ear: nobody was found who measured it.  A light box is then at the upper end of
		 * what machines send out of a blow, 1e-8 to 1e-3 of its energy (Cuschieri and Richards,
		 * On the prediction of impact noise IV, J. Sound Vib. 86, 1983) */
		{ "impacts", "into-boards", "1", 0.004, "share of what a blow leaves in a box that makes its boards swing; the rest crushes edges and rubs in joints (a guess)" },
		{ "heat", "spreads", "1", 1.0, "how fast flames creep over what a level says is made of something, by how fast they do" },
		{ "soaking", "shows", "1", 0.0, "what is wet and dirty looks so, as strongly as this; off until it is said" },
		{ "decay", "shows", "1", 0.0, "what is rusty looks so; off until it is said" },
		{ "heat", "shows", "1", 0.0, "what is charred looks so; off until it is said" },
		{ "heat", "from-losses", "1", 0.0, "share of what damping, rubbing, bending and blows take that warms things, up to 1; none until it is said" },
		{ "loose", "angle", "1", 1.0, "how steep sand and snow stand, by what their material says" },
		{ "loose", "bearing", "1", 1.0, "how hard sand and snow are to press in" },
		{ "soft", "damping", "1", 1.0, "how fast swings die away, by what their material loses" },
		{ "soft", "yielding", "1", 1.0, "how readily things stay bent and dented, up to 1; 0: never, and nothing snaps" },
		{ "soft", "comes-back", "s", 1.5, "how long foam and flesh take to come back from a dent (a guess); 0: they do not" },
		{ "soft", "tiring", "1", 1.0, "how fast springs tire of loads that go to and fro" },
		{ "soft", "sagging", "1", 1.0, "how far springs give in to loads that stay (2 % for each ten times as long at their most: a guess)" },
		{ "soft", "flattening", "1", 1.0, "how readily feathers and wadding flatten, until they are shaken; 0: they do not" },
		{ "soft", "wearing", "1", 1.0, "how fast cushions and mattresses wear thin; 0: never" },
		{ "soft", "slowness", "1", 1.0, "how slowly a dent in memory foam comes back, by what its material says" },
		{ "soft", "tearing", "1", 1.0, "what jelly, foam and rubber bear before a ball goes into them, by what their material says; 0: nothing goes in" },
		{ "soft", "loudness", "1", 1.0, "how loud cushions rustle, beds creak and leaks hiss" },
		{ "soft", "steps", "1", 4.0, "in how many parts a step of the level is worked out" },
		{ "soft", "near", "m", 10.0, "up to where all of them are; what is twice as far takes fewer" }
	};
	guint i;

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

gdouble
_lrg_make_ask_losses (GObject *thing)
{
	return thing != NULL && lrg_substance_part_is_on (thing, "heat") ? CLAMP (lrg_substance_part_get_setting (thing, "heat", "from-losses"), 0.0, 1.0) : 0.0;
}
