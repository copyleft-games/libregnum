/* lrg-section.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSection: a strip, blade, board or slab as it is bent: what stays bent, what
 * cracks, how far the crack runs, and what is left.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-stuff.h"

G_BEGIN_DECLS

/**
 * LrgSection:
 *
 * The section of something that is bent, from its lower face to its upper one,
 * cut into thin fibres that each have a stress and a past.  Bending it changes
 * it; lrg_section_copy() keeps what it was.
 *
 * Since: 0.36
 */
typedef struct _LrgSection LrgSection;

LRG_AVAILABLE_IN_ALL
GType lrg_section_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SECTION (lrg_section_get_type ())

/**
 * lrg_section_new:
 *
 * Returns: (transfer full): a section without anything in it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSection * lrg_section_new (void);

/**
 * lrg_section_copy:
 * @self: an #LrgSection
 *
 * Returns: (transfer full): a copy, as bent and cracked as @self
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSection * lrg_section_copy (const LrgSection *self);

/**
 * lrg_section_free:
 * @self: (transfer full) (nullable): an #LrgSection
 *
 * Frees a section.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_section_free (LrgSection *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgSection, lrg_section_free)

/**
 * lrg_section_add_layer:
 * @self: an #LrgSection
 * @stuff: what it is made of
 * @thickness: m
 * @width: m
 * @angle: between its grain and the length of what is bent, in radians
 *
 * Lays a layer on top of those that are there.  From @stuff it takes what
 * lrg_grain_read() does, and `yield-strength`, `strain-at-break`, `toughness` and
 * `roughness-depth`, which is taken as the depth of its flaws (at least 0.05 mm).
 * What strains less than a hundredth before it breaks is brittle: it breaks at
 * its tensile strength, or sooner where a flaw or crack makes that too much for
 * its toughness (Irwin's 1.12 s root (pi a)).
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_section_add_layer (LrgSection     *self,
                            const LrgStuff *stuff,
                            gdouble         thickness,
                            gdouble         width,
                            gdouble         angle);

/**
 * lrg_section_add_bars:
 * @self: an #LrgSection
 * @stuff: what they are made of
 * @height: m from the lower face to their middle
 * @area: m2 of all of them
 *
 * Puts bars, wires or cords in, as in reinforced concrete.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_section_add_bars (LrgSection     *self,
                           const LrgStuff *stuff,
                           gdouble         height,
                           gdouble         area);

/**
 * lrg_section_get_thickness:
 * @self: an #LrgSection
 *
 * Returns: m of all layers together
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_section_get_thickness (const LrgSection *self);

/**
 * lrg_section_bend:
 * @self: an #LrgSection
 * @curvature: 1/m; above 0 the lower face is pulled
 * @pull: N along it, 0 for none
 * @out_broken: (out) (optional): how much of it broke just now, 0 to 1
 *
 * Bends it to a curvature and keeps what that does to it.
 *
 * Returns: the moment it takes, N m
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_section_bend (LrgSection *self,
                          gdouble     curvature,
                          gdouble     pull,
                          gdouble    *out_broken);

/**
 * lrg_section_stretch:
 * @self: an #LrgSection
 * @strain: how much longer it is than when it was new, by its length; below 0: shorter
 * @out_broken: (out) (optional): how much of it broke just now, 0 to 1
 *
 * Stretches or presses it evenly, held straight, and keeps what that does to it: the
 * test of a pulling machine.
 *
 * Returns: the pull it takes, N; below 0 when it is pressed
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_section_stretch (LrgSection *self,
                             gdouble     strain,
                             gdouble    *out_broken);

/**
 * lrg_section_get_curvature:
 * @self: an #LrgSection
 * @moment: N m
 * @out_holds: (out) (optional): whether it can bear that
 *
 * What it is bent to under a moment, without a change to it; 0 is what stays
 * when it is let go.
 *
 * Returns: 1/m
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_section_get_curvature (const LrgSection *self,
                                   gdouble           moment,
                                   gboolean         *out_holds);

/**
 * lrg_section_get_stiffness:
 * @self: an #LrgSection
 *
 * Returns: N m2 of what is still whole, E I
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_section_get_stiffness (const LrgSection *self);

/**
 * lrg_section_get_strength:
 * @self: an #LrgSection
 * @out_first: (out) (optional): the moment at which something yields or cracks
 *
 * Returns: the largest moment it takes, N m
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_section_get_strength (const LrgSection *self,
                                  gdouble          *out_first);

/**
 * lrg_section_get_broken:
 * @self: an #LrgSection
 *
 * Returns: how much of it is torn or crushed, 0 to 1 by area
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_section_get_broken (const LrgSection *self);

G_END_DECLS
