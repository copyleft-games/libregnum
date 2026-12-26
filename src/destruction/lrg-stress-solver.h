/* lrg-stress-solver.h - Structural stress on a bond graph
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Nodes (chunks, tiles, voxel bricks) with mass and a position are glued
 * by bonds (the faces they share). Gravity and external loads push the
 * nodes; anchored nodes hold. An iterative impulse solver (preconditioned
 * conjugate gradients, warm started from the previous solve) finds the force
 * and moment every bond carries; bonds whose stress exceeds their
 * strength break, and islands of nodes that no longer reach an anchor
 * fall.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../replay/lrg-state-buffer.h"

G_BEGIN_DECLS

/**
 * LRG_STRESS_SOLVER_NONE:
 *
 * Returned by lrg_stress_solver_add_node() and
 * lrg_stress_solver_add_bond() on failure, and by
 * lrg_stress_solver_get_island() for a removed node.
 *
 * Since: 0.16
 */
#define LRG_STRESS_SOLVER_NONE (G_MAXUINT)

#define LRG_TYPE_STRESS_SOLVER (lrg_stress_solver_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgStressSolver, lrg_stress_solver, LRG, STRESS_SOLVER, GObject)

/**
 * lrg_stress_solver_new:
 *
 * Creates an empty solver: gravity (0, -9.81, 0), 32 iterations a
 * solve, strength scale 1, no break limit.
 *
 * Returns: (transfer full): a new #LrgStressSolver
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgStressSolver * lrg_stress_solver_new (void);

/**
 * lrg_stress_solver_clear:
 * @self: an #LrgStressSolver
 *
 * Removes every node and bond.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_stress_solver_clear (LrgStressSolver *self);

/**
 * lrg_stress_solver_add_node:
 * @self: an #LrgStressSolver
 * @position: (array fixed-size=3): the node's centre of mass
 * @mass: kg, > 0
 * @inertia: kg m², > 0: a scalar moment of inertia (for a box of side
 *   s, mass s² / 6)
 * @anchored: %TRUE for a node that holds whatever it carries (it rests
 *   on the ground or on something that does not break)
 *
 * Returns: the node index, or %LRG_STRESS_SOLVER_NONE for an invalid
 *   argument
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_stress_solver_add_node (LrgStressSolver *self,
                                  const gdouble   *position,
                                  gdouble          mass,
                                  gdouble          inertia,
                                  gboolean         anchored);

/**
 * lrg_stress_solver_get_node_count:
 * @self: an #LrgStressSolver
 *
 * Returns: the number of nodes (removed ones included)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_stress_solver_get_node_count (LrgStressSolver *self);

/**
 * lrg_stress_solver_get_node_position:
 * @self: an #LrgStressSolver
 * @node: a node index
 * @out: (out caller-allocates) (array fixed-size=3): the position
 *
 * Returns: %TRUE when @node exists
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_stress_solver_get_node_position (LrgStressSolver *self,
                                              guint            node,
                                              gdouble         *out);

/**
 * lrg_stress_solver_set_node_position:
 * @self: an #LrgStressSolver
 * @node: a node index
 * @position: (array fixed-size=3): the node's new centre
 *
 * Moves a node (a piece that broke off as part of a falling cluster
 * keeps its bonds to the rest of the cluster; move its nodes and bond
 * frames with the cluster's body).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_stress_solver_set_node_position (LrgStressSolver *self,
                                          guint            node,
                                          const gdouble   *position);

/**
 * lrg_stress_solver_set_node_mass:
 * @self: an #LrgStressSolver
 * @node: a node index
 * @mass: kg, > 0
 *
 * The node weighs something else now: it is soaked, rusted, burnt, or something
 * stands on it for good.  Its inertia goes with it.  The next
 * lrg_stress_solver_solve() finds what that does to the structure; the mass is not
 * part of a saved state.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_stress_solver_set_node_mass (LrgStressSolver *self,
                                      guint            node,
                                      gdouble          mass);

/**
 * lrg_stress_solver_get_node_mass:
 * @self: an #LrgStressSolver
 * @node: a node index
 *
 * Returns: kg, 0 for a node that does not exist
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_stress_solver_get_node_mass (LrgStressSolver *self,
                                         guint            node);

/**
 * lrg_stress_solver_set_node_anchored:
 * @self: an #LrgStressSolver
 * @node: a node index
 * @anchored: whether it holds
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_stress_solver_set_node_anchored (LrgStressSolver *self,
                                          guint            node,
                                          gboolean         anchored);

/**
 * lrg_stress_solver_is_node_anchored:
 * @self: an #LrgStressSolver
 * @node: a node index
 *
 * Returns: %TRUE for an anchored node
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_stress_solver_is_node_anchored (LrgStressSolver *self,
                                             guint            node);

/**
 * lrg_stress_solver_remove_node:
 * @self: an #LrgStressSolver
 * @node: a node index
 *
 * Takes a node out of the structure (it was destroyed or fell): its
 * bonds break and it carries nothing. Indices of other nodes do not
 * change.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_stress_solver_remove_node (LrgStressSolver *self,
                                    guint            node);

/**
 * lrg_stress_solver_is_node_removed:
 * @self: an #LrgStressSolver
 * @node: a node index
 *
 * Returns: %TRUE for a removed (or out-of-range) node
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_stress_solver_is_node_removed (LrgStressSolver *self,
                                            guint            node);

/**
 * lrg_stress_solver_set_node_force:
 * @self: an #LrgStressSolver
 * @node: a node index
 * @force: (array fixed-size=3): an external load in newtons, added to
 *   the node's weight until changed (zero to clear)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_stress_solver_set_node_force (LrgStressSolver *self,
                                       guint            node,
                                       const gdouble   *force);

/**
 * lrg_stress_solver_clear_forces:
 * @self: an #LrgStressSolver
 *
 * Sets every external load back to zero.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_stress_solver_clear_forces (LrgStressSolver *self);

/**
 * lrg_stress_solver_add_bond:
 * @self: an #LrgStressSolver
 * @a: a node index
 * @b: another node index
 * @centroid: (array fixed-size=3): the centre of the shared face
 * @normal: (array fixed-size=3): the face normal from @a towards @b
 *   (normalised; a zero normal uses the direction between the nodes)
 * @area: the shared area in m², > 0
 * @tensile: the tensile strength in Pa, > 0
 * @compressive: the compressive strength in Pa, > 0
 * @shear: the shear strength in Pa, > 0
 *
 * Bonds two nodes. A bond holds while its tensile, compressive and
 * shear stresses (direct force over area plus bending and twisting from
 * the moment it carries) stay below the strengths times the
 * #LrgStressSolver:strength-scale.
 *
 * Returns: the bond index, or %LRG_STRESS_SOLVER_NONE for an invalid
 *   argument
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_stress_solver_add_bond (LrgStressSolver *self,
                                  guint            a,
                                  guint            b,
                                  const gdouble   *centroid,
                                  const gdouble   *normal,
                                  gdouble          area,
                                  gdouble          tensile,
                                  gdouble          compressive,
                                  gdouble          shear);

/**
 * lrg_stress_solver_set_bond_frame:
 * @self: an #LrgStressSolver
 * @bond: a bond index
 * @centroid: (array fixed-size=3): the new centre of the shared face
 * @normal: (array fixed-size=3): the new unit normal from node a to b
 *
 * Moves a bond with its nodes (see
 * lrg_stress_solver_set_node_position()). The warm-start impulses are
 * kept (they are in world axes; they converge again after a turn).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_stress_solver_set_bond_frame (LrgStressSolver *self,
                                       guint            bond,
                                       const gdouble   *centroid,
                                       const gdouble   *normal);

/**
 * lrg_stress_solver_get_bond_frame:
 * @self: an #LrgStressSolver
 * @bond: a bond index
 * @centroid: (out caller-allocates) (array fixed-size=3) (optional): the
 *   centre of the shared face
 * @normal: (out caller-allocates) (array fixed-size=3) (optional): the
 *   unit normal from node a to b
 * @area: (out) (optional): the shared area
 *
 * Returns: %TRUE when @bond exists
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_stress_solver_get_bond_frame (LrgStressSolver *self,
                                           guint            bond,
                                           gdouble         *centroid,
                                           gdouble         *normal,
                                           gdouble         *area);

/**
 * lrg_stress_solver_get_bond_count:
 * @self: an #LrgStressSolver
 *
 * Returns: the number of bonds (broken ones included)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_stress_solver_get_bond_count (LrgStressSolver *self);

/**
 * lrg_stress_solver_get_bond_nodes:
 * @self: an #LrgStressSolver
 * @bond: a bond index
 * @a: (out) (optional): the first node
 * @b: (out) (optional): the second node
 *
 * Returns: %TRUE when @bond exists
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_stress_solver_get_bond_nodes (LrgStressSolver *self,
                                           guint            bond,
                                           guint           *a,
                                           guint           *b);

/**
 * lrg_stress_solver_is_bond_broken:
 * @self: an #LrgStressSolver
 * @bond: a bond index
 *
 * Returns: %TRUE for a broken (or out-of-range) bond
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_stress_solver_is_bond_broken (LrgStressSolver *self,
                                           guint            bond);

/**
 * lrg_stress_solver_break_bond:
 * @self: an #LrgStressSolver
 * @bond: a bond index
 *
 * Breaks a bond by hand (a cut, a blast that tears it).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_stress_solver_break_bond (LrgStressSolver *self,
                                   guint            bond);

/**
 * lrg_stress_solver_restore_node:
 * @self: an #LrgStressSolver
 * @node: a node index
 * @anchored: whether the node holds what it carries from now on
 *
 * Puts one node back as lrg_stress_solver_add_node() made it: present
 * (not removed), at the position it was added with, without external
 * load, with its mass and inertia, anchored or not as @anchored says.
 * It works on a removed node and on one that only moved (a node of a
 * falling island).
 *
 * The node's bonds are not touched: a removed node's bonds stay broken
 * until lrg_stress_solver_mend_bond() mends them, and a bond that moved
 * with the node goes back with lrg_stress_solver_reset_bond(). Islands
 * are as stale as after any other change to the graph: call
 * lrg_stress_solver_update_islands() when the repair is complete, and
 * lrg_stress_solver_solve() for the new loads.
 *
 * Together with lrg_stress_solver_reset_bond() and
 * lrg_stress_solver_mend_bond() this leaves exactly what loading a
 * saved state with these fields rewritten leaves, at the cost of the
 * nodes and bonds named instead of the whole graph. Like such a load,
 * the first of these calls after a frame or
 * #LrgStressSolver:strength-scale changed without a solve works the
 * cached stresses of the whole bonds out again.
 *
 * Returns: %FALSE (and nothing changed) for a node index out of range
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_stress_solver_restore_node (LrgStressSolver *self,
                                         guint            node,
                                         gboolean         anchored);

/**
 * lrg_stress_solver_reset_bond:
 * @self: an #LrgStressSolver
 * @bond: a bond index
 *
 * Puts one bond's frame back to the centroid and normal it was added
 * with and clears its accumulated impulse (its warm start) and its
 * stresses: one bond's share of lrg_stress_solver_reset(), except that
 * a broken bond stays broken and a whole one whole. Use it for the
 * bonds of nodes that lrg_stress_solver_restore_node() moved back.
 *
 * Returns: %FALSE (and nothing changed) for a bond index out of range
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_stress_solver_reset_bond (LrgStressSolver *self,
                                       guint            bond);

/**
 * lrg_stress_solver_mend_bond:
 * @self: an #LrgStressSolver
 * @bond: a bond index
 *
 * Makes a broken bond whole again: in the frame it was added with,
 * without impulse (lrg_stress_solver_reset_bond()), holding from the
 * next lrg_stress_solver_solve() on. The opposite of
 * lrg_stress_solver_break_bond(). A bond that is whole is left exactly
 * as it is (its impulse and frame included).
 *
 * A bond cannot hold on to a removed node: restore the node first
 * (lrg_stress_solver_restore_node()). Islands are not updated; call
 * lrg_stress_solver_update_islands() after the last change.
 *
 * Returns: %TRUE when the bond is whole now; %FALSE (and nothing
 *   changed) for a bond index out of range or a bond one of whose
 *   nodes is removed
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_stress_solver_mend_bond (LrgStressSolver *self,
                                      guint            bond);

/**
 * lrg_stress_solver_get_unbroken_count:
 * @self: an #LrgStressSolver
 *
 * Returns: the number of bonds that still hold
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_stress_solver_get_unbroken_count (LrgStressSolver *self);

/**
 * lrg_stress_solver_solve:
 * @self: an #LrgStressSolver
 *
 * Runs at most #LrgStressSolver:iterations conjugate-gradient iterations
 * (stopping once the residual is 1e-12 of the load), starting from the
 * previous solve's bond impulses, and updates every
 * bond's force, moment and load. Removing nodes or breaking bonds
 * between solves is fine; the remaining impulses are a good start.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_stress_solver_solve (LrgStressSolver *self);

/**
 * lrg_stress_solver_get_bond_force:
 * @self: an #LrgStressSolver
 * @bond: a bond index
 * @force: (out caller-allocates) (array fixed-size=3) (optional): the
 *   force node @b receives through the bond, in N
 * @moment: (out caller-allocates) (array fixed-size=3) (optional): the
 *   moment node @b receives, in N m
 *
 * The result of the last lrg_stress_solver_solve().
 *
 * Returns: %TRUE when @bond exists
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_stress_solver_get_bond_force (LrgStressSolver *self,
                                           guint            bond,
                                           gdouble         *force,
                                           gdouble         *moment);

/**
 * lrg_stress_solver_get_bond_stress:
 * @self: an #LrgStressSolver
 * @bond: a bond index
 * @tension: (out) (optional): tensile stress in Pa
 * @compression: (out) (optional): compressive stress in Pa
 * @shear: (out) (optional): shear stress in Pa
 *
 * The stresses of the last solve: the direct force over the area, plus
 * 6 M / A^1.5 for bending (a square section) on both the tensile and the
 * compressive side, and 4.8 T / A^1.5 for twisting on shear.
 *
 * Returns: %TRUE when @bond exists
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_stress_solver_get_bond_stress (LrgStressSolver *self,
                                            guint            bond,
                                            gdouble         *tension,
                                            gdouble         *compression,
                                            gdouble         *shear);

/**
 * lrg_stress_solver_get_bond_load:
 * @self: an #LrgStressSolver
 * @bond: a bond index
 *
 * Returns: the largest stress / strength ratio of the last solve (1 or
 *   more: the bond is overloaded), 0 for a broken bond
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_stress_solver_get_bond_load (LrgStressSolver *self,
                                         guint            bond);

/**
 * lrg_stress_solver_break_overloaded:
 * @self: an #LrgStressSolver
 * @broken: (element-type guint) (nullable): appended with the indices
 *   of the bonds broken, in breaking order
 *
 * Breaks the bonds whose load is above 1, most loaded first (ties by
 * index), at most #LrgStressSolver:max-breaks of them (0 = all). With a
 * small limit a structure fails progressively over several solves, the
 * load moving to the remaining bonds in between.
 *
 * Returns: the number of bonds broken
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_stress_solver_break_overloaded (LrgStressSolver *self,
                                          GArray          *broken);

/**
 * lrg_stress_solver_update_islands:
 * @self: an #LrgStressSolver
 *
 * Groups the present nodes into islands joined by unbroken bonds, in
 * order of their lowest node. Cheap; call it after breaking bonds or
 * removing nodes.
 *
 * Returns: the number of islands
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_stress_solver_update_islands (LrgStressSolver *self);

/**
 * lrg_stress_solver_get_island:
 * @self: an #LrgStressSolver
 * @node: a node index
 *
 * Returns: the island of @node after the last
 *   lrg_stress_solver_update_islands(), or %LRG_STRESS_SOLVER_NONE for a
 *   removed node
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_stress_solver_get_island (LrgStressSolver *self,
                                    guint            node);

/**
 * lrg_stress_solver_is_island_supported:
 * @self: an #LrgStressSolver
 * @island: an island index
 *
 * Returns: %TRUE when the island holds an anchored node
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_stress_solver_is_island_supported (LrgStressSolver *self,
                                                guint            island);

/**
 * lrg_stress_solver_reset:
 * @self: an #LrgStressSolver
 *
 * Restores the structure as built: every node present and where it was
 * added, every bond whole and in its original frame, no warm start, no
 * external loads.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_stress_solver_reset (LrgStressSolver *self);

/**
 * lrg_stress_solver_save_state:
 * @self: an #LrgStressSolver
 * @buffer: the buffer to append to
 *
 * Writes the changing state: removed nodes, broken bonds, anchors,
 * external loads, node positions, bond frames and the warm-start
 * impulses (the next solve depends on all of them).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_stress_solver_save_state (LrgStressSolver *self,
                                   LrgStateBuffer  *buffer);

/**
 * lrg_stress_solver_load_state:
 * @self: an #LrgStressSolver with the same nodes and bonds
 * @buffer: a buffer positioned at a saved state
 * @error: (nullable): return location for an error
 *
 * Reads what lrg_stress_solver_save_state() wrote. Fails with
 * %LRG_DESTRUCTION_ERROR_CORRUPT (and changes nothing) for a state of
 * another graph or truncated data.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_stress_solver_load_state (LrgStressSolver  *self,
                                       LrgStateBuffer   *buffer,
                                       GError          **error);

/**
 * lrg_stress_solver_set_gravity:
 * @self: an #LrgStressSolver
 * @gravity: (array fixed-size=3): m/s²
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_stress_solver_set_gravity (LrgStressSolver *self,
                                    const gdouble   *gravity);

/**
 * lrg_stress_solver_get_gravity:
 * @self: an #LrgStressSolver
 * @out: (out caller-allocates) (array fixed-size=3): m/s²
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_stress_solver_get_gravity (LrgStressSolver *self,
                                    gdouble         *out);

G_END_DECLS
