/* lrg-ecology.h - the animals of a whole land, most of them only counted
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A land is a number of regions with so much to eat and so many animals.  Where no player is
 * they are numbers that eat, are born, hunt, die and move on once a day; near one they are
 * creatures of an #LrgLife, and the counts stay right on the way there and back.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "lrg-life.h"

G_BEGIN_DECLS

#define LRG_TYPE_ECOLOGY (lrg_ecology_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEcology, lrg_ecology, LRG, ECOLOGY, GObject)

/**
 * LRG_ECOLOGY_MOST:
 *
 * How many animals of a species a region can hold.
 *
 * Since: 0.43
 */
#define LRG_ECOLOGY_MOST (1000000)

typedef struct _LrgEcologyRegion LrgEcologyRegion;

/**
 * LrgEcologyRegion:
 * @name: (nullable): what it is called; unique, not empty
 * @position: (array fixed-size=3): its middle
 * @radius: m
 * @food: what grows there: "grass"
 * @amount: kg of that that there is now
 * @most: kg that there can be, more than 0
 * @grows: kg that grow in a day
 *
 * A part of the land.
 *
 * Since: 0.43
 */
struct _LrgEcologyRegion
{
	const gchar *name;
	gdouble      position[3];
	gdouble      radius;
	const gchar *food;
	gdouble      amount;
	gdouble      most;
	gdouble      grows;
};

/**
 * lrg_ecology_region_init:
 * @self: (out caller-allocates): what to fill in
 * @name: what it is called
 * @position: (array fixed-size=3): its middle
 * @radius: m
 *
 * A meadow: grass, 30 t to a square kilometre and 700 kg more of it a day, full to the most.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_ecology_region_init (LrgEcologyRegion *self,
                              const gchar      *name,
                              const gdouble    *position,
                              gdouble           radius);

/**
 * lrg_ecology_new:
 * @life: where the creatures are; its clock is the time
 *
 * Returns: (transfer full): a land without regions
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgEcology * lrg_ecology_new (LrgLife *life);

/**
 * lrg_ecology_get_life:
 * @self: an #LrgEcology
 *
 * Returns: (transfer none): where the creatures are
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgLife * lrg_ecology_get_life (LrgEcology *self);

/**
 * lrg_ecology_add_region:
 * @self: an #LrgEcology
 * @region: what it is like
 * @error: (nullable): return location for a #GError
 *
 * What grows there is a place of the life, as large as the region: creatures eat from the
 * same as those that are only counted.
 *
 * Returns: %FALSE with %LRG_LIFE_ERROR for a name that is taken, bad numbers and too many
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ecology_add_region (LrgEcology              *self,
                                 const LrgEcologyRegion  *region,
                                 GError                 **error);

/**
 * lrg_ecology_remove_region:
 * @self: an #LrgEcology
 * @name: a region
 *
 * It goes with all that lives there, also what is near a player.
 *
 * Returns: %FALSE when there is none of that name
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ecology_remove_region (LrgEcology  *self,
                                    const gchar *name);

/**
 * lrg_ecology_get_n_regions:
 * @self: an #LrgEcology
 *
 * Returns: how many regions there are
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_ecology_get_n_regions (LrgEcology *self);

/**
 * lrg_ecology_read_region:
 * @self: an #LrgEcology
 * @index: which one, in the order they were added
 * @out: (out caller-allocates): what it is like now; its texts belong to @self
 *
 * Returns: %FALSE when there are not so many
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ecology_read_region (LrgEcology       *self,
                                  guint             index,
                                  LrgEcologyRegion *out);

/**
 * lrg_ecology_is_near:
 * @self: an #LrgEcology
 * @region: a region
 *
 * Returns: whether its animals are creatures now
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ecology_is_near (LrgEcology  *self,
                              const gchar *region);

/**
 * lrg_ecology_set_animals:
 * @self: an #LrgEcology
 * @region: a region
 * @species: a species of the life
 * @n: how many live there, up to %LRG_ECOLOGY_MOST
 * @error: (nullable): return location for a #GError
 *
 * Those with a name are not taken away by this.
 *
 * Returns: %FALSE with %LRG_LIFE_ERROR when there is no such region or species, or @n is
 *   too large, or smaller than the number of those with a name
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ecology_set_animals (LrgEcology   *self,
                                  const gchar  *region,
                                  const gchar  *species,
                                  guint         n,
                                  GError      **error);

/**
 * lrg_ecology_count:
 * @self: an #LrgEcology
 * @region: (nullable): a region, or %NULL for all
 * @species: (nullable): a species, or %NULL for all
 *
 * Returns: how many live there, counted or as creatures
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_ecology_count (LrgEcology  *self,
                         const gchar *region,
                         const gchar *species);

/**
 * lrg_ecology_get_fed:
 * @self: an #LrgEcology
 * @region: a region
 * @species: a species
 *
 * Returns: the share of what they need that they found on the last day, 0 to 1
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ecology_get_fed (LrgEcology  *self,
                             const gchar *region,
                             const gchar *species);

/**
 * lrg_ecology_name_animal:
 * @self: an #LrgEcology
 * @region: a region
 * @species: a species
 * @name: a name that nobody has
 * @error: (nullable): return location for a #GError
 *
 * One more lives there, and is somebody: it keeps its number of the #LrgLife, its wounds
 * and what it remembers, near and far.
 *
 * Returns: its number, 0 with %LRG_LIFE_ERROR
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_ecology_name_animal (LrgEcology   *self,
                               const gchar  *region,
                               const gchar  *species,
                               const gchar  *name,
                               GError      **error);

/**
 * lrg_ecology_find_region_of:
 * @self: an #LrgEcology
 * @id: a creature that came from here, or one with a name that is away
 *
 * Returns: (transfer none) (nullable): the region it belongs to
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_ecology_find_region_of (LrgEcology *self,
                                          guint       id);

/**
 * lrg_ecology_set_reach:
 * @self: an #LrgEcology
 * @near_by: m from the edge of a region to the eyes of a player, within which its animals
 *   are creatures; 600 at first
 * @far_off: m beyond which they are numbers again, more than @near_by; 800 at first
 *
 * The eyes are those of lrg_life_set_eyes(); without any all is far.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_ecology_set_reach (LrgEcology *self,
                            gdouble     near_by,
                            gdouble     far_off);

/**
 * lrg_ecology_set_most_near:
 * @self: an #LrgEcology
 * @n: how many creatures it makes at once, up to %LRG_LIFE_MOST; 200 at first
 *
 * The others stay numbers, even where a player is.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_ecology_set_most_near (LrgEcology *self,
                                guint       n);

/**
 * lrg_ecology_set_hunted_share:
 * @self: an #LrgEcology
 * @share: how much of their food hunters take from the counted, 0 to 1; 0.5 at first
 *
 * The rest are mice and what else nobody counts.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_ecology_set_hunted_share (LrgEcology *self,
                                   gdouble     share);

/**
 * lrg_ecology_step:
 * @self: an #LrgEcology
 *
 * To be called after each lrg_life_step().  A day is reckoned when it is over; after a jump
 * of the clock all days that went by.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_ecology_step (LrgEcology *self);

G_END_DECLS
