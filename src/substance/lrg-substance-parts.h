/* lrg-substance-parts.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSubstanceParts: which parts of the material system are on, and how strong.
 * Weight, breaking, drops, soaking, decay and the others are off until somebody
 * switches them on: for a project, a level or a single thing.  All of them ask here,
 * so a game has one place to say it.
 *
 * In project.ryaml and in a level, at the root:
 *
 *   materials: { weight: on, decay: { factor: 10, sea: 2 }, heat: 2 }
 *
 * A thing has the same as a component (LrgSubstancePartsComponent):
 *
 *   {type: material-parts3d, props: {parts: "weight, decay: off"}}
 *
 * In code or a script:
 *
 *   lrg_substance_parts_set (lrg_substance_parts_get_default (), "weight", LRG_SUBSTANCE_SWITCH_ON);
 *   lrg_substance_parts_set_factor (lrg_substance_parts_ensure (G_OBJECT (entity)), "decay", 10.0);
 *
 * Who is asked first: the thing, the entities above it, the level (the LrgWorld3D it
 * is in), the game (lrg_substance_parts_get_default()), the project file.  The first
 * that says anything about a switch, a factor or a setting wins; the three are looked
 * for apart, so a level may switch on what the project says the speed of.  When nobody
 * says anything it is off, its factor is 1 and each setting has its real value.
 *
 * For whoever writes a part:
 *
 *  1. Register it, with the constants of its laws, before the first question:
 *
 *       lrg_substance_part_register ("decay", "rust and rot");
 *       lrg_substance_part_register_setting ("decay", "sea", "1", 1.0, "how much faster by the sea");
 *
 *  2. Ask when a thing begins to take part, not when its component is attached: what
 *     stands beside it in the file may not be there yet.  Keep the answer, and ask again
 *     when lrg_substance_parts_get_generation() is another number:
 *
 *       if (self->generation != lrg_substance_parts_get_generation ())
 *       {
 *               self->generation = lrg_substance_parts_get_generation ();
 *               self->on = lrg_substance_part_is_on (G_OBJECT (entity), "decay");
 *               self->speed = lrg_substance_part_get_factor (G_OBJECT (entity), "decay");
 *               self->sea = lrg_substance_part_get_setting (G_OBJECT (entity), "decay", "sea");
 *       }
 *
 *  3. When it is off, do nothing: make nothing, read no material, save nothing.
 *
 * A component that is there for one part alone and was put on a thing by hand may take
 * lrg_substance_part_get_state(): LRG_SUBSTANCE_SWITCH_UNSAID tells that nobody forbids it.
 *
 * Switching belongs to the thread that steps the world.  What is on, by which factor and
 * with which settings may be asked on any thread for no thing (%NULL) or for one that is
 * the asker's own; for the things of a world hand workers the answers.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <yaml-glib.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

/**
 * LrgSubstanceSwitch:
 * @LRG_SUBSTANCE_SWITCH_UNSAID: nothing is said here: whoever stands above decides
 * @LRG_SUBSTANCE_SWITCH_OFF: off
 * @LRG_SUBSTANCE_SWITCH_ON: on
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_SUBSTANCE_SWITCH_UNSAID,
	LRG_SUBSTANCE_SWITCH_OFF,
	LRG_SUBSTANCE_SWITCH_ON
} LrgSubstanceSwitch;

LRG_AVAILABLE_IN_ALL
GType lrg_substance_switch_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SUBSTANCE_SWITCH (lrg_substance_switch_get_type ())

/**
 * LRG_SUBSTANCE_PARTS_ALL:
 *
 * Stands for every part that is not named beside it.
 *
 * Since: 0.38
 */
#define LRG_SUBSTANCE_PARTS_ALL "all"

/* ---- the parts there are ---- */

/**
 * lrg_substance_part_register:
 * @part: letters, digits and dashes
 * @meaning: a few words for people
 *
 * Makes a part known.  The engine knows weight, friction, breaking, drops, soaking,
 * decay, heat, joints, change and loose; a game may add its own.  Registering a part again
 * changes its @meaning.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_part_register (const gchar *part,
                                  const gchar *meaning);

/**
 * lrg_substance_part_register_setting:
 * @part: a part, registered or not yet
 * @setting: letters, digits and dashes; not "on" or "factor"
 * @unit: (nullable): as in material files, %NULL or "1" for a number without one
 * @real: its value when nobody says anything
 * @meaning: a few words for people
 *
 * Makes a constant of a law adjustable.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_part_register_setting (const gchar *part,
                                          const gchar *setting,
                                          const gchar *unit,
                                          gdouble      real,
                                          const gchar *meaning);

/**
 * lrg_substance_part_list:
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of all parts, in the
 *   order they were registered
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_substance_part_list (void);

/**
 * lrg_substance_part_list_settings:
 * @part: a part
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of its settings
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_substance_part_list_settings (const gchar *part);

/**
 * lrg_substance_part_describe:
 * @part: a part
 * @setting: (nullable): one of its settings
 *
 * Returns: (transfer full) (nullable): what it means, for a setting with its unit and
 *   real value; %NULL when it is not registered
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_substance_part_describe (const gchar *part,
                                     const gchar *setting);

/**
 * lrg_substance_part_set_cost:
 * @part: a part
 * @cost: (nullable): a few words with a number: "1 to 3 us once for a thing"
 *
 * Says what a part costs a game that switches it on, for tools.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_part_set_cost (const gchar *part,
                                  const gchar *cost);

/**
 * lrg_substance_part_describe_cost:
 * @part: a part
 *
 * Returns: (transfer full) (nullable): what it costs, %NULL when nobody said it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_substance_part_describe_cost (const gchar *part);

/* ---- asking for a thing ---- */

/**
 * lrg_substance_part_get_state:
 * @thing: (nullable): an #LrgEntity3D, an #LrgWorld3D, any other object, or %NULL for
 *   the game as a whole
 * @part: a part
 *
 * Returns: what the nearest that says anything says, %LRG_SUBSTANCE_SWITCH_UNSAID when
 *   nobody does
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceSwitch lrg_substance_part_get_state (GObject     *thing,
                                                 const gchar *part);

/**
 * lrg_substance_part_is_on:
 * @thing: (nullable): as in lrg_substance_part_get_state()
 * @part: a part
 *
 * Returns: whether it was switched on
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_part_is_on (GObject     *thing,
                                   const gchar *part);

/**
 * lrg_substance_part_get_factor:
 * @thing: (nullable): as in lrg_substance_part_get_state()
 * @part: a part
 *
 * What it multiplies is told by the part: a speed for decay, a strength for weight.
 *
 * Returns: 1 when nobody says anything
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_part_get_factor (GObject     *thing,
                                       const gchar *part);

/**
 * lrg_substance_part_get_setting:
 * @thing: (nullable): as in lrg_substance_part_get_state()
 * @part: a part
 * @setting: one of its settings
 *
 * Returns: in the unit it was registered with; its real value when nobody says
 *   anything, %NAN when it is not registered either
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_part_get_setting (GObject     *thing,
                                        const gchar *part,
                                        const gchar *setting);

/* ---- saying it ---- */

/**
 * LrgSubstanceParts:
 *
 * What one of them says: a project, a level or a thing.
 *
 * Since: 0.38
 */
#define LRG_TYPE_SUBSTANCE_PARTS (lrg_substance_parts_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSubstanceParts, lrg_substance_parts, LRG, SUBSTANCE_PARTS, GObject)

/**
 * lrg_substance_parts_new:
 *
 * One that says nothing and belongs to nobody, to be read, written or copied.
 *
 * Returns: (transfer full): a new #LrgSubstanceParts
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceParts * lrg_substance_parts_new (void);

/**
 * lrg_substance_parts_get_default:
 *
 * What the game itself says, over the project file.
 *
 * Returns: (transfer none): the #LrgSubstanceParts of the game
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceParts * lrg_substance_parts_get_default (void);

/**
 * lrg_substance_parts_peek:
 * @thing: an #LrgEntity3D, an #LrgWorld3D or any other object
 *
 * Returns: (transfer none) (nullable): what @thing itself says, %NULL when nothing was
 *   ever said of it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceParts * lrg_substance_parts_peek (GObject *thing);

/**
 * lrg_substance_parts_ensure:
 * @thing: an #LrgEntity3D, an #LrgWorld3D or any other object
 *
 * Returns: (transfer none): what @thing itself says, to be changed; lives as long as
 *   @thing
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceParts * lrg_substance_parts_ensure (GObject *thing);

/**
 * lrg_substance_parts_set:
 * @self: an #LrgSubstanceParts
 * @part: a part, or %LRG_SUBSTANCE_PARTS_ALL
 * @state: on, off, or %LRG_SUBSTANCE_SWITCH_UNSAID to leave it to those above
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_parts_set (LrgSubstanceParts  *self,
                              const gchar        *part,
                              LrgSubstanceSwitch  state);

/**
 * lrg_substance_parts_get:
 * @self: an #LrgSubstanceParts
 * @part: a part, or %LRG_SUBSTANCE_PARTS_ALL
 *
 * Returns: what is said here, without those above and without "all"
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceSwitch lrg_substance_parts_get (LrgSubstanceParts *self,
                                            const gchar       *part);

/**
 * lrg_substance_parts_set_factor:
 * @self: an #LrgSubstanceParts
 * @part: a part, or %LRG_SUBSTANCE_PARTS_ALL
 * @factor: 0 or more; %NAN to leave it to those above
 *
 * Does not switch it on.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_parts_set_factor (LrgSubstanceParts *self,
                                     const gchar       *part,
                                     gdouble            factor);

/**
 * lrg_substance_parts_set_setting:
 * @self: an #LrgSubstanceParts
 * @part: a part
 * @setting: one of its settings
 * @value: (nullable): a number, with or without its unit; %NULL to leave it to those
 *   above
 * @error: return location for a #GError
 *
 * Returns: %FALSE when @value makes no sense for it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_parts_set_setting (LrgSubstanceParts  *self,
                                          const gchar        *part,
                                          const gchar        *setting,
                                          const gchar        *value,
                                          GError            **error);

/**
 * lrg_substance_parts_set_text:
 * @self: an #LrgSubstanceParts
 * @text: (nullable): "weight, decay: { factor: 10, sea: 2 }, heat: 2, joints: off"
 * @error: return location for a #GError
 *
 * Replaces all that is said here.  A name alone, "on" and a number switch a part on; the
 * number is its factor.  { } switches on too, unless it says "on: off", or "on: unsaid" to
 * give numbers and leave the switch to others.  When @text makes no sense nothing is
 * changed.  A name nobody registered is kept, and the log says so.
 *
 * Returns: %FALSE when @text makes no sense
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_parts_set_text (LrgSubstanceParts  *self,
                                       const gchar        *text,
                                       GError            **error);

/**
 * lrg_substance_parts_get_text:
 * @self: an #LrgSubstanceParts
 *
 * Returns: (transfer full): what lrg_substance_parts_set_text() reads; "" when nothing
 *   is said
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_substance_parts_get_text (LrgSubstanceParts *self);

/**
 * lrg_substance_parts_load_yaml: (skip)
 * @self: an #LrgSubstanceParts
 * @node: (nullable): the block "materials:" of a file: names with their values, or on
 *   or off for all; %NULL says nothing
 * @error: return location for a #GError
 *
 * As lrg_substance_parts_set_text().
 *
 * Returns: %FALSE when @node makes no sense
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_parts_load_yaml (LrgSubstanceParts  *self,
                                        YamlNode           *node,
                                        GError            **error);

/**
 * lrg_substance_parts_to_yaml: (skip)
 * @self: an #LrgSubstanceParts
 *
 * Returns: (transfer full) (nullable): the block, %NULL when nothing is said
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
YamlMapping * lrg_substance_parts_to_yaml (LrgSubstanceParts *self);

/**
 * lrg_substance_parts_get_generation:
 *
 * Who puts an entity below another one has it ask again.
 *
 * Returns: another number whenever anything was said anywhere; from any thread
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_substance_parts_get_generation (void);

/* ---- on a thing in a level ---- */

/**
 * LrgSubstancePartsComponent:
 *
 * What an entity, and everything below it, says of the parts: "material-parts3d".
 *
 * Since: 0.38
 */
#define LRG_TYPE_SUBSTANCE_PARTS_COMPONENT (lrg_substance_parts_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSubstancePartsComponent, lrg_substance_parts_component, LRG, SUBSTANCE_PARTS_COMPONENT, LrgComponent)

/**
 * lrg_substance_parts_component_new:
 * @parts: (nullable): as in lrg_substance_parts_set_text()
 *
 * Returns: (transfer full): a new #LrgSubstancePartsComponent
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstancePartsComponent * lrg_substance_parts_component_new (const gchar *parts);

G_END_DECLS
