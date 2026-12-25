/* lrg-bond-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Air and liquid joined in a level: LrgBondComponent, and the things that belong to
 * it: vessels, pipes, hatches, panes that steam up, leaks and spills.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-bond.h"

G_BEGIN_DECLS

#define LRG_TYPE_BOND_COMPONENT (lrg_bond_component_get_type ())

/**
 * LrgBondComponent:
 *
 * `bond3d` in levels: one of them, anywhere.  It joins the rooms of the level's
 * #LrgAirFlowComponent, the floors of its #LrgLiquidComponent and its open water,
 * and works for all #LrgVesselComponent, #LrgPipeComponent, #LrgHatchComponent,
 * #LrgDewComponent and #LrgBondSourceComponent in it.  Without one, air and liquid
 * go their own ways as before.
 *
 * It is an #LrgSaveable.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBondComponent, lrg_bond_component, LRG, BOND_COMPONENT, LrgComponent)

/**
 * lrg_bond_component_new:
 *
 * Returns: (transfer full): a new #LrgBondComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgBondComponent * lrg_bond_component_new (void);

/**
 * lrg_bond_component_find:
 * @world: a level
 *
 * Returns: (transfer none) (nullable): the first one in it that is enabled
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgBondComponent * lrg_bond_component_find (LrgWorld3D *world);

/**
 * lrg_bond_component_get_bond:
 * @self: an #LrgBondComponent
 *
 * Returns: (transfer none): what does the work
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgBond * lrg_bond_component_get_bond (LrgBondComponent *self);

#define LRG_TYPE_VESSEL_COMPONENT (lrg_vessel_component_get_type ())

/**
 * LrgVesselComponent:
 *
 * A tank, a bell, a kettle, a barrel (`vessel3d` in levels).  Its entity is the
 * middle of its bottom, and it stands upright however that is turned.  When the
 * entity is a dynamic body the air in it carries it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVesselComponent, lrg_vessel_component, LRG, VESSEL_COMPONENT, LrgComponent)

/**
 * lrg_vessel_component_new:
 * @area: m2 across
 * @height: metres
 *
 * Returns: (transfer full): a new, closed #LrgVesselComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgVesselComponent * lrg_vessel_component_new (gfloat area,
                                               gfloat height);

/**
 * lrg_vessel_component_get_state:
 * @self: an #LrgVesselComponent
 * @out: (out caller-allocates): how it is now
 *
 * Returns: %FALSE before the level runs, or without an #LrgBondComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vessel_component_get_state (LrgVesselComponent *self,
                                         LrgBondVessel      *out);

#define LRG_TYPE_PIPE_COMPONENT (lrg_pipe_component_get_type ())

/**
 * LrgPipeComponent:
 *
 * A pipe, hose, siphon, valve or pump (`pipe3d` in levels): from its entity to a
 * point beside it.  Each end is in the vessel that is named, or in what is there: a
 * room, a flooded floor, a lake, the open.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgPipeComponent, lrg_pipe_component, LRG, PIPE_COMPONENT, LrgComponent)

/**
 * lrg_pipe_component_new:
 * @from: (nullable): the name of the entity whose vessel it begins in
 * @to: (nullable): that of the one it ends in
 * @diameter: metres
 *
 * Returns: (transfer full): a new #LrgPipeComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgPipeComponent * lrg_pipe_component_new (const gchar *from,
                                           const gchar *to,
                                           gfloat       diameter);

/**
 * lrg_pipe_component_get_flow:
 * @self: an #LrgPipeComponent
 * @out: (out caller-allocates): what goes through it
 *
 * Returns: %FALSE before the level runs, or without an #LrgBondComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pipe_component_get_flow (LrgPipeComponent *self,
                                      LrgBondFlow      *out);

#define LRG_TYPE_HATCH_COMPONENT (lrg_hatch_component_get_type ())

/**
 * LrgHatchComponent:
 *
 * Water presses on this door or hatch (`hatch3d` in levels).  Its entity is the
 * middle of the leaf, its width goes along x, its height along y.  When that is a
 * dynamic body, on a hinge say, it gets the force; what flows when it opens is a
 * matter of the floors.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHatchComponent, lrg_hatch_component, LRG, HATCH_COMPONENT, LrgComponent)

/**
 * lrg_hatch_component_new:
 * @width: metres
 * @height: metres
 *
 * Returns: (transfer full): a new #LrgHatchComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHatchComponent * lrg_hatch_component_new (gfloat width,
                                             gfloat height);

/**
 * lrg_hatch_component_get_load:
 * @self: an #LrgHatchComponent
 * @out_handle: (out) (optional): N at the edge that is not hinged, to open it
 *   against that; nobody pulls more than some 500
 *
 * Returns: N that air and liquid press on it with, along its z axis
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_hatch_component_get_load (LrgHatchComponent *self,
                                      gdouble           *out_handle);

#define LRG_TYPE_DEW_COMPONENT (lrg_dew_component_get_type ())

/**
 * LrgDewComponent:
 *
 * A window or mirror that steams up (`dew3d` in levels): the look of the mesh of
 * its entity becomes white and rough with the water on it.  The room it is seen
 * from lies on its +z side.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDewComponent, lrg_dew_component, LRG, DEW_COMPONENT, LrgComponent)

/**
 * lrg_dew_component_new:
 * @area: m2
 *
 * Returns: (transfer full): a new #LrgDewComponent, 4 mm of glass
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgDewComponent * lrg_dew_component_new (gfloat area);

/**
 * lrg_dew_component_get_fog:
 * @self: an #LrgDewComponent
 *
 * Returns: 0 clear .. 1 white
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_dew_component_get_fog (LrgDewComponent *self);

#define LRG_TYPE_BOND_SOURCE_COMPONENT (lrg_bond_source_component_get_type ())

/**
 * LrgBondSourceComponent:
 *
 * Something that leaks or is spilled (`bond-source3d` in levels): a gas, which comes
 * up in bubbles when it is under water, or a liquid, oil that burns on the water
 * say.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBondSourceComponent, lrg_bond_source_component, LRG, BOND_SOURCE_COMPONENT, LrgComponent)

/**
 * lrg_bond_source_component_new:
 * @what: the nick of an #LrgAirSpecies, or one of lrg_liquid_list_presets()
 * @rate: kg/s
 *
 * Returns: (transfer full): a new #LrgBondSourceComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgBondSourceComponent * lrg_bond_source_component_new (const gchar *what,
                                                        gfloat       rate);

G_END_DECLS
