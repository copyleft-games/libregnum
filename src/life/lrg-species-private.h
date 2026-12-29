/* lrg-species-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The numbers of a species by their place, for who asks thousands of times a second.
 */

#pragma once

#include "lrg-species.h"
#include "lrg-warm-body.h"

G_BEGIN_DECLS

typedef enum
{
	SPECIES_MASS,
	SPECIES_HEIGHT,
	SPECIES_LENGTH,
	SPECIES_NORMAL,
	SPECIES_COAT,
	SPECIES_CONDUCTIVITY,
	SPECIES_BURNS,
	SPECIES_SHIVERS,
	SPECIES_PANTS,
	SPECIES_WALK,
	SPECIES_TROT,
	SPECIES_RUN,
	SPECIES_ENDURANCE,
	SPECIES_SIGHT,
	SPECIES_FIELD,
	SPECIES_NIGHT,
	SPECIES_HEARING,
	SPECIES_NOSE,
	SPECIES_LOUD,
	SPECIES_SCENT,
	SPECIES_HUNGRY,
	SPECIES_STARVES,
	SPECIES_EATS,
	SPECIES_THIRSTY,
	SPECIES_PARCHES,
	SPECIES_DRINKS,
	SPECIES_SLEEPS,
	SPECIES_BED,
	SPECIES_SHY,
	SPECIES_COMPANY,
	SPECIES_SPACING,
	SPECIES_GROUP,
	SPECIES_ADULT,
	SPECIES_LIVES,
	SPECIES_YOUNG,
	SPECIES_BIRTH,
	SPECIES_RATION,
	SPECIES_ROOM,
	SPECIES_BITE,
	SPECIES_REMEMBERS,
	SPECIES_KNOWS,
	SPECIES_TALKS,
	N_SPECIES_NUMBERS
} SpeciesNumber;

G_GNUC_INTERNAL
const gdouble * _lrg_species_get_numbers (LrgSpecies *self);
/* its body, as far as warmth goes, in kelvin and metres */
G_GNUC_INTERNAL
void _lrg_species_get_warm_body (LrgSpecies  *self,
                                 LrgWarmBody *out);
/* another number after any change of a diet or a fear */
G_GNUC_INTERNAL
guint _lrg_species_get_revision (void);

G_END_DECLS
