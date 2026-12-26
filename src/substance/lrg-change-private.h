/* lrg-change-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgChanging reads of an LrgChange.
 */

#pragma once

#include "lrg-change.h"
#include "lrg-changing.h"
#include "lrg-make-private.h"

G_BEGIN_DECLS

/* the numbers of phases that are needed all the time; others by name */
typedef enum
{
	PHASE_HEAT_CAPACITY,
	PHASE_CONDUCTIVITY,
	PHASE_DENSITY,
	PHASE_STIFFNESS,
	PHASE_POISSON,
	PHASE_EXPANSION,
	PHASE_YIELD,
	PHASE_TENSION,
	PHASE_BREAKS,
	PHASE_TOUGHNESS,
	PHASE_SOFTENS,
	PHASE_SWELLS,                   /* m/m it is longer than the first phase */
	PHASE_SHRINKS,                  /* m/m for each kg/kg of water it loses */
	PHASE_DRAWS,                    /* water-diffusivity */
	PHASE_HOLDS,                    /* kg/kg of water that is bound */
	PHASE_COMPRESSION,
	PHASE_SETS,                     /* 1: it is firm, does not rise any more and lets its gas go */
	N_PHASE_NUMBERS
} PhaseNumber;

typedef struct
{
	GQuark   name;
	gint     by;                    /* 0: temperature, 1: ripeness, 2: water */
	guint    n;                     /* 1: a constant */
	gdouble *points;                /* x, value, x, value ... */
} Curve;

typedef struct
{
	gchar    *name;
	gchar    *becomes;
	LrgStuff *stuff;                /* what @becomes names, if anybody knows it */
	GArray   *curves;               /* Curve */
	gint      fast[N_PHASE_NUMBERS];        /* index into @curves, -1: none */
	gdouble   color[3];
	gboolean  colored;
} Phase;

typedef struct
{
	LrgChangeLawFunc law;
	gpointer         user_data;
	guint            from;
	guint            to;
	gint             also;          /* a phase that comes out as well, -1: none */
	gdouble          also_share;    /* of what is changed, by mass */
	gdouble          water;         /* kg that are set free by kg; below 0: bound */
	gdouble          gas;
	gdouble          heat;          /* J/kg taken; below 0: given */
	gboolean         fresh;         /* what it makes begins to ripen anew */
	GArray          *numbers;       /* Curve, all constants */
	GArray          *table;         /* gdouble, rows of three */
} Step;

typedef struct
{
	gchar          *name;
	LrgFlawLawFunc  law;
	gpointer        user_data;
	GArray         *numbers;
} Flaw;

struct _LrgChange
{
	GObject    parent_instance;

	gchar     *name;
	GArray    *phases;              /* Phase */
	GArray    *steps;               /* Step; the law of ripeness is the last, not counted */
	guint      n_steps;
	gboolean   ripens;
	GArray    *flaws;               /* Flaw */
	guint      first;
	gdouble    water;
	gdouble    gas_share;           /* of its volume, at first */
	gdouble    ripeness;
	gdouble    reference;           /* K at which nothing is strained */
	GArray    *tints;               /* gdouble, rows of five: K, red, green, blue, share */
};

/* NaN when neither phase nor material know it */
G_GNUC_INTERNAL gdouble _lrg_change_phase_number (const Phase *phase,
                                                  gint         curve,
                                                  const gchar *name,
                                                  gdouble      temperature,
                                                  gdouble      water,
                                                  gdouble      ripeness);
G_GNUC_INTERNAL gint    _lrg_change_find_curve   (const Phase *phase,
                                                  const gchar *name);
/* lrg-change-laws.c */
G_GNUC_INTERNAL void    _lrg_change_register_built_in (void);

G_END_DECLS
