/* lrg-air-report.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirReport: looks at a level that has air, or is to have some, and says what
 * its things are taken to be made of and what will not sound or blow as meant.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../graphics/lrg-gpu-compute.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-air-grid.h"

G_BEGIN_DECLS

/**
 * LrgAirGuessKind:
 * @LRG_AIR_GUESS_SAID: an #LrgAirSurfaceComponent names it
 * @LRG_AIR_GUESS_MATERIAL: the name of the material it is drawn with says it
 * @LRG_AIR_GUESS_NAME: its own name says it
 * @LRG_AIR_GUESS_NOTHING: nothing says it: it counts as plaster
 *
 * Why something is of a material.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_AIR_GUESS_SAID,
	LRG_AIR_GUESS_MATERIAL,
	LRG_AIR_GUESS_NAME,
	LRG_AIR_GUESS_NOTHING
} LrgAirGuessKind;

LRG_AVAILABLE_IN_ALL
GType lrg_air_guess_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_GUESS_KIND (lrg_air_guess_kind_get_type ())

/**
 * LrgAirFindingKind:
 * @LRG_AIR_FINDING_NO_AIR: things of the level need air and it has none
 * @LRG_AIR_FINDING_TWO_AIRS: more than one component switches the air on
 * @LRG_AIR_FINDING_OUTSIDE: something that needs air stands beside the box that
 *   has some
 * @LRG_AIR_FINDING_IN_WALL: a sound, a gun or a listener is inside of something
 *   solid
 * @LRG_AIR_FINDING_BARE: a room rings far longer than people build rooms
 * @LRG_AIR_FINDING_UNKNOWN: nothing says what many things are made of
 * @LRG_AIR_FINDING_TOO_LARGE: the box is more than the graphics card or a bake
 *   can hold
 * @LRG_AIR_FINDING_SILENT: a sound does not go through the air
 * @LRG_AIR_FINDING_NOT_JOINED: a vessel, a pipe or a spill in a level without a
 *   bond3d, or a pipe to a vessel that is not there
 * @LRG_AIR_FINDING_NOT_CLOSED: a pane parts nothing, for the same air is on both
 *   sides, or there is a gap beside it
 *
 * What an #LrgAirReport finds.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_AIR_FINDING_NO_AIR,
	LRG_AIR_FINDING_TWO_AIRS,
	LRG_AIR_FINDING_OUTSIDE,
	LRG_AIR_FINDING_IN_WALL,
	LRG_AIR_FINDING_BARE,
	LRG_AIR_FINDING_UNKNOWN,
	LRG_AIR_FINDING_TOO_LARGE,
	LRG_AIR_FINDING_SILENT,
	LRG_AIR_FINDING_NOT_CLOSED,
	LRG_AIR_FINDING_NOT_JOINED
} LrgAirFindingKind;

LRG_AVAILABLE_IN_ALL
GType lrg_air_finding_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_FINDING_KIND (lrg_air_finding_kind_get_type ())

typedef struct _LrgAirFinding LrgAirFinding;
typedef struct _LrgAirGuess   LrgAirGuess;

/**
 * LrgAirFinding:
 * @kind: what it is about
 * @serious: whether something will not work; otherwise it is advice
 * @guid: (nullable): the entity it is about, %NULL for the level
 * @text: a sentence for people
 * @point: (array fixed-size=3): where
 *
 * One thing that an #LrgAirReport found.
 *
 * Since: 0.36
 */
struct _LrgAirFinding
{
	LrgAirFindingKind  kind;
	gboolean           serious;
	gchar             *guid;
	gchar             *text;
	gfloat             point[3];
};

LRG_AVAILABLE_IN_ALL
GType lrg_air_finding_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_FINDING (lrg_air_finding_get_type ())

/**
 * lrg_air_finding_copy:
 * @finding: an #LrgAirFinding
 *
 * Returns: (transfer full): a copy, for lrg_air_finding_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirFinding * lrg_air_finding_copy (const LrgAirFinding *finding);

/**
 * lrg_air_finding_free:
 * @finding: (transfer full) (nullable): an #LrgAirFinding
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_finding_free (LrgAirFinding *finding);

/**
 * LrgAirGuess:
 * @guid: (nullable): the entity
 * @name: (nullable): what it is called
 * @material: the preset it is taken to be
 * @kind: why
 *
 * What something in a level is made of.
 *
 * Since: 0.36
 */
struct _LrgAirGuess
{
	gchar           *guid;
	gchar           *name;
	gchar           *material;
	LrgAirGuessKind  kind;
};

LRG_AVAILABLE_IN_ALL
GType lrg_air_guess_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_GUESS (lrg_air_guess_get_type ())

/**
 * lrg_air_guess_copy:
 * @guess: an #LrgAirGuess
 *
 * Returns: (transfer full): a copy, for lrg_air_guess_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirGuess * lrg_air_guess_copy (const LrgAirGuess *guess);

/**
 * lrg_air_guess_free:
 * @guess: (transfer full) (nullable): an #LrgAirGuess
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_guess_free (LrgAirGuess *guess);

/**
 * lrg_air_room_get_reverberation:
 * @room: a room
 * @band: 0 to %LRG_AIR_N_BANDS - 1, an octave from 63 Hz
 *
 * How long a room rings, by Sabine: 0.161 V / A without what openings let out.
 *
 * Returns: seconds until a sound is 60 dB weaker; 0 for a room that is outside
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_room_get_reverberation (const LrgAirRoom *room,
                                       guint             band);

#define LRG_TYPE_AIR_REPORT (lrg_air_report_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirReport, lrg_air_report, LRG, AIR_REPORT, GObject)

/**
 * lrg_air_report_new:
 * @world: a level
 * @compute: (nullable): the graphics card the level is for; %NULL when it is not
 *   known, and nothing is said of it then
 *
 * Looks at a level: at the grid that its air has, or at one that is made for
 * the purpose around all of it.  It takes as long as loading the level's air.
 * Nothing in the level changes, except that entities get a GUID.
 *
 * Returns: (transfer full): a new #LrgAirReport
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirReport * lrg_air_report_new (LrgWorld3D    *world,
                                   LrgGpuCompute *compute);

/**
 * lrg_air_report_get_n_findings:
 * @self: an #LrgAirReport
 *
 * Returns: how much it found
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_report_get_n_findings (LrgAirReport *self);

/**
 * lrg_air_report_get_finding:
 * @self: an #LrgAirReport
 * @index: 0 to lrg_air_report_get_n_findings() - 1, serious ones first
 *
 * Returns: (transfer none) (nullable): what it found
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const LrgAirFinding * lrg_air_report_get_finding (LrgAirReport *self,
                                                  guint         index);

/**
 * lrg_air_report_get_n_guesses:
 * @self: an #LrgAirReport
 *
 * Returns: how many things air stops at
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_report_get_n_guesses (LrgAirReport *self);

/**
 * lrg_air_report_get_guess:
 * @self: an #LrgAirReport
 * @index: 0 to lrg_air_report_get_n_guesses() - 1
 *
 * Returns: (transfer none) (nullable): what one of them is made of
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const LrgAirGuess * lrg_air_report_get_guess (LrgAirReport *self,
                                              guint         index);

/**
 * lrg_air_report_get_box:
 * @self: an #LrgAirReport
 * @out_min: (out caller-allocates) (array fixed-size=3): smallest corner
 * @out_max: (out caller-allocates) (array fixed-size=3): largest corner
 *
 * The box around everything in the level with a metre of air beside it: a good
 * size for #LrgAirComponent.
 *
 * Returns: %FALSE for an empty level
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_report_get_box (LrgAirReport *self,
                                 gfloat       *out_min,
                                 gfloat       *out_max);

/**
 * lrg_air_report_ref_snapshot:
 * @self: an #LrgAirReport
 *
 * Returns: (transfer full) (nullable): the cells and rooms it looked at
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirSnapshot * lrg_air_report_ref_snapshot (LrgAirReport *self);

G_END_DECLS
