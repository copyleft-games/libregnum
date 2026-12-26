/* lrg-failure-sheet.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFailureSheet: a flat panel that keeps what happened to it: dents, holes,
 * craters, cracks and splinters, as a mesh one can look and shoot through.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../destruction/lrg-destruction-material.h"
#include "../scene/lrg-mesh-data.h"
#include "lrg-failure.h"

G_BEGIN_DECLS

/**
 * LRG_FAILURE_SHEET_MAX_SCARS:
 *
 * Most places a sheet remembers; with another one an eighth of them goes, those that show
 * least among the older half.
 *
 * Since: 0.38
 */
#define LRG_FAILURE_SHEET_MAX_SCARS (400)

/**
 * LrgFailureSheetSlot:
 * @LRG_FAILURE_SHEET_SLOT_SKIN: the surface it always had
 * @LRG_FAILURE_SHEET_SLOT_INSIDE: what a break laid open
 * @LRG_FAILURE_SHEET_SLOT_CRACK: cracks, and what is crushed
 *
 * The material slots of the mesh of an #LrgFailureSheet, named "skin", "inside" and
 * "crack".
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_FAILURE_SHEET_SLOT_SKIN,
	LRG_FAILURE_SHEET_SLOT_INSIDE,
	LRG_FAILURE_SHEET_SLOT_CRACK
} LrgFailureSheetSlot;

LRG_AVAILABLE_IN_ALL
GType lrg_failure_sheet_slot_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FAILURE_SHEET_SLOT (lrg_failure_sheet_slot_get_type ())

#define LRG_TYPE_FAILURE_SHEET (lrg_failure_sheet_get_type ())

/**
 * LrgFailureSheet:
 *
 * A panel of one material around the middle of its own frame: x is its width, y its
 * height, and it goes from z = -thickness / 2 to +thickness / 2.  It is an
 * #LrgDestructible, so an #LrgDestructionWorld hands it blasts, blows and
 * projectiles, saves it and sends it.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFailureSheet, lrg_failure_sheet, LRG, FAILURE_SHEET, GObject)

/**
 * lrg_failure_sheet_new:
 * @id: a stable id, unique in its #LrgDestructionWorld
 * @width: m
 * @height: m
 * @thickness: m
 * @ask: (scope forever): who knows the numbers of its material
 * @substance: (nullable): given to @ask
 *
 * Returns: (transfer full): a whole panel, held at its edges, its grain along x
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgFailureSheet * lrg_failure_sheet_new (const gchar         *id,
                                         gdouble              width,
                                         gdouble              height,
                                         gdouble              thickness,
                                         LrgSubstanceAskFunc  ask,
                                         gpointer             substance);

/**
 * lrg_failure_sheet_new_for_mesh:
 * @id: a stable id, unique in its #LrgDestructionWorld
 * @mesh: any mesh, in metres; it is copied
 * @wall: m of what is a skin with nothing in it, a barrel or the body of a car; 0 for
 *   what is solid
 * @ask: (scope forever): who knows the numbers of its material
 * @substance: (nullable): given to @ask
 *
 * A thing of any shape, in the frame of @mesh.  Points and directions of
 * lrg_failure_sheet_strike() have three numbers that count here; how thick it is follows
 * from the mesh, and a bullet goes on through every wall that is in its way.  The slots
 * of its mesh are those of @mesh and two more, "inside" and "crack".
 *
 * Returns: (transfer full): a whole thing
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgFailureSheet * lrg_failure_sheet_new_for_mesh (const gchar         *id,
                                                  const LrgMeshData   *mesh,
                                                  gdouble              wall,
                                                  LrgSubstanceAskFunc  ask,
                                                  gpointer             substance);

/**
 * lrg_failure_sheet_add_layer:
 * @self: an #LrgFailureSheet without scars
 * @gap: m of air between it and what is there
 * @thickness: m
 * @ask: (scope forever): who knows the numbers of its material
 * @substance: (nullable): given to @ask
 *
 * Adds a layer behind the others, on the side of -z: plaster, brick, wool; two panes
 * with a film between.  The one it was made with is the first, and the whole lies round
 * the middle again.  Each layer has scars of its own and is hit by what the one before
 * let through; one that lies on another is held by it.  Its mesh has three slots for each,
 * those of the second named "skin-2", "inside-2" and "crack-2".
 *
 * On a mesh the layers of a wall decide together how a bullet fares, and one scar shows
 * it: the front of the first, the back of the last.
 *
 * Returns: the number of the layer
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_failure_sheet_add_layer (LrgFailureSheet     *self,
                                   gdouble              gap,
                                   gdouble              thickness,
                                   LrgSubstanceAskFunc  ask,
                                   gpointer             substance);

/**
 * lrg_failure_sheet_get_n_layers:
 * @self: an #LrgFailureSheet
 *
 * Returns: how many layers it has, 1 when it is of one piece
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_failure_sheet_get_n_layers (LrgFailureSheet *self);

/**
 * lrg_failure_sheet_get_lost_mass:
 * @self: an #LrgFailureSheet
 *
 * Returns: kg that broke out of it since it was whole
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_failure_sheet_get_lost_mass (LrgFailureSheet *self);

/**
 * lrg_failure_sheet_set_support:
 * @self: an #LrgFailureSheet
 * @held: its edges cannot turn or move
 * @backed: something solid is right behind it
 * @grain: radians from x to the grain, towards y
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_sheet_set_support (LrgFailureSheet *self,
                                    gboolean         held,
                                    gboolean         backed,
                                    gdouble          grain);

/**
 * lrg_failure_sheet_set_state:
 * @self: an #LrgFailureSheet
 * @loss: m of its thickness that rust and the like took
 * @temperature: K
 * @wetness: kg of water by kg of dry material
 *
 * What it has been through; counts from the next blow on.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_sheet_set_state (LrgFailureSheet *self,
                                  gdouble          loss,
                                  gdouble          temperature,
                                  gdouble          wetness);

/**
 * lrg_failure_sheet_set_settings:
 * @self: an #LrgFailureSheet
 * @settings: (nullable): resolved ones; %NULL, as at first, for a sheet that keeps
 *   its scars and the real constants
 *
 * With %LRG_FAILURE_PART_SCARS off a hit is worked out and told, and leaves nothing.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_sheet_set_settings (LrgFailureSheet    *self,
                                     LrgFailureSettings *settings);

/**
 * lrg_failure_sheet_set_transform:
 * @self: an #LrgFailureSheet
 * @matrix: (array fixed-size=16): its frame to the world, without scale
 *
 * Where it stands, for its #LrgDestructionWorld.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_sheet_set_transform (LrgFailureSheet *self,
                                      const gfloat    *matrix);

/**
 * lrg_failure_sheet_set_material:
 * @self: an #LrgFailureSheet
 * @material: (nullable): how the rest of the destruction module knows it: colour of
 *   dust, sound
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_sheet_set_material (LrgFailureSheet        *self,
                                     LrgDestructionMaterial *material);

/**
 * lrg_failure_sheet_strike:
 * @self: an #LrgFailureSheet
 * @load: what comes; its angle is taken from @direction
 * @point: (array fixed-size=2): where, x and y
 * @direction: (array fixed-size=3): which way, any length
 * @mark: (out caller-allocates) (optional): what it did
 *
 * Something hits, presses or heats it, and it keeps what that did.  What earlier
 * ones left is counted: a hole lets the next one through, a crater is thinner.
 *
 * Returns: whether it left a trace, or would have with its scars switched on
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_failure_sheet_strike (LrgFailureSheet *self,
                                   const LrgLoad   *load,
                                   const gdouble   *point,
                                   const gdouble   *direction,
                                   LrgFailureMark  *mark);

/**
 * lrg_failure_sheet_get_size:
 * @self: an #LrgFailureSheet
 * @width: (out) (optional): m
 * @height: (out) (optional): m
 * @thickness: (out) (optional): m
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_sheet_get_size (LrgFailureSheet *self,
                                 gdouble         *width,
                                 gdouble         *height,
                                 gdouble         *thickness);

/**
 * lrg_failure_sheet_get_thickness_at:
 * @self: an #LrgFailureSheet
 * @x: m
 * @y: m
 *
 * Returns: m of material there, 0 in a hole and beside the panel
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_failure_sheet_get_thickness_at (LrgFailureSheet *self,
                                            gdouble          x,
                                            gdouble          y);

/**
 * lrg_failure_sheet_get_open_area:
 * @self: an #LrgFailureSheet
 * @largest: (out) (optional): m, the radius of the widest hole
 *
 * What air, water, smoke and sound find open.
 *
 * Returns: m2; all of it when it fell to pieces
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_failure_sheet_get_open_area (LrgFailureSheet *self,
                                         gdouble         *largest);

/**
 * lrg_failure_sheet_is_gone:
 * @self: an #LrgFailureSheet
 *
 * Returns: whether it fell to pieces, tore open or melted away as a whole
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_failure_sheet_is_gone (LrgFailureSheet *self);

/**
 * lrg_failure_sheet_get_n_scars:
 * @self: an #LrgFailureSheet
 *
 * Returns: how many scars all of its layers have together
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_failure_sheet_get_n_scars (LrgFailureSheet *self);

/**
 * lrg_failure_sheet_get_scar:
 * @self: an #LrgFailureSheet
 * @index: which one, the oldest first
 * @point: (out caller-allocates) (array fixed-size=2) (optional): where it is
 * @direction: (out caller-allocates) (array fixed-size=3) (optional): where what
 *   made it flew
 *
 * Returns: (transfer none) (nullable): what it is
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const LrgFailureMark * lrg_failure_sheet_get_scar (LrgFailureSheet *self,
                                                   guint            index,
                                                   gdouble         *point,
                                                   gdouble         *direction);

/**
 * lrg_failure_sheet_get_version:
 * @self: an #LrgFailureSheet
 *
 * Returns: a number that changes whenever the sheet looks different
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_failure_sheet_get_version (LrgFailureSheet *self);

/**
 * lrg_failure_sheet_make_mesh:
 * @self: an #LrgFailureSheet
 * @detail: 1 is fine enough for a camera a metre away; 0.25 for things far off and
 *   for collisions
 *
 * Its shape now, closed but for cracks, with the slots of #LrgFailureSheetSlot and
 * the texture coordinates of a cube.  Fine where something happened and coarse
 * elsewhere.
 *
 * Returns: (transfer full): a mesh, an empty one when it is gone
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_failure_sheet_make_mesh (LrgFailureSheet *self,
                                           gdouble          detail);

G_END_DECLS
