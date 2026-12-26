/* lrg-contact-sounds-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-contact-sounds.h"
#include "lrg-impact-private.h"

G_BEGIN_DECLS

/* What a body of a level is made of: its surface component or one above it,
 * the material of what it is a piece of, the name of its entity. */
G_GNUC_INTERNAL LrgImpactMaterial _lrg_air_body_material (LrgWorld3D *world,
                                                          guint       body);

/* Whether somebody said by hand what an entity, or one above it, is for sound. */
G_GNUC_INTERNAL gboolean _lrg_air_surface_is_said (LrgEntity3D *entity);

/* lrg_contact_sounds_set_body() with what it is made of and its sizes. */
G_GNUC_INTERNAL void _lrg_contact_sounds_set_stuff (LrgContactSounds  *self,
                                                    guint              body_id,
                                                    const LrgImpact   *as,
                                                    const ImpactStuff *stuff);

/* The walls of a box of @size with @mass in all; 0 when it must be solid. */
G_GNUC_INTERNAL gdouble _lrg_impact_find_wall (LrgImpactMaterial material,
                                               gdouble           mass,
                                               gdouble           size);

/* How many samples lrg_impact_synthesize() makes of a blow. */
G_GNUC_INTERNAL guint _lrg_impact_count_samples (const LrgImpact *self);

G_END_DECLS
