/* lrg-weight.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWeight: what a thing weighs and why.  It has parts: shapes with layers of
 * materials, things that are put in, fillings; each with what it has been through.
 * It keeps up when they change and gives mass, balance point and inertia, and a list
 * of where they come from.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../physics/lrg-physics-shape.h"
#include "lrg-layers.h"
#include "lrg-mass.h"

G_BEGIN_DECLS

/**
 * LRG_WEIGHT_NO_PART:
 *
 * No part.
 *
 * Since: 0.36
 */
#define LRG_WEIGHT_NO_PART (G_MAXUINT)

/**
 * LrgWeightFilling:
 * @LRG_WEIGHT_FILLING_FIXED: it stays as it was filled in: frozen, packed
 * @LRG_WEIGHT_FILLING_LIQUID: its surface is level, however the thing is held
 * @LRG_WEIGHT_FILLING_LOOSE: it slides when it is steeper than the "rest-angle" of
 *   its material, 35 degrees when that is not known
 *
 * How something lies in a thing.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_WEIGHT_FILLING_FIXED,
	LRG_WEIGHT_FILLING_LIQUID,
	LRG_WEIGHT_FILLING_LOOSE
} LrgWeightFilling;

LRG_AVAILABLE_IN_ALL
GType lrg_weight_filling_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WEIGHT_FILLING (lrg_weight_filling_get_type ())

/**
 * LrgWeightLineKind:
 * @LRG_WEIGHT_LINE_PART: a part with all that belongs to it
 * @LRG_WEIGHT_LINE_LAYER: one of its layers, dry
 * @LRG_WEIGHT_LINE_WATER: what it has soaked up and what stands on it
 * @LRG_WEIGHT_LINE_LOAD: what lies on its surface: snow, dirt
 * @LRG_WEIGHT_LINE_FILLING: what is in it
 * @LRG_WEIGHT_LINE_GONE: what broke off, less than 0
 * @LRG_WEIGHT_LINE_WARNING: something that cannot be right
 *
 * What a line of the list tells.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_WEIGHT_LINE_PART,
	LRG_WEIGHT_LINE_LAYER,
	LRG_WEIGHT_LINE_WATER,
	LRG_WEIGHT_LINE_LOAD,
	LRG_WEIGHT_LINE_FILLING,
	LRG_WEIGHT_LINE_GONE,
	LRG_WEIGHT_LINE_WARNING
} LrgWeightLineKind;

LRG_AVAILABLE_IN_ALL
GType lrg_weight_line_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WEIGHT_LINE_KIND (lrg_weight_line_kind_get_type ())

typedef struct _LrgWeightLine LrgWeightLine;

/**
 * LrgWeightLine:
 * @kind: what it tells
 * @part: of which part, %LRG_WEIGHT_NO_PART for the whole
 * @text: its name, or the warning
 * @thickness: m, 0 when there is none, infinite for solid
 * @volume: m3
 * @density: kg/m3, 0 when there is none
 * @mass: kg.  All lines that are not of a part add up to those that are
 *
 * One line of the answer to "what does it weigh and why".
 *
 * Since: 0.36
 */
struct _LrgWeightLine
{
	LrgWeightLineKind  kind;
	guint              part;
	gchar             *text;
	gdouble            thickness;
	gdouble            volume;
	gdouble            density;
	gdouble            mass;
};

LRG_AVAILABLE_IN_ALL
GType lrg_weight_line_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WEIGHT_LINE (lrg_weight_line_get_type ())

/**
 * lrg_weight_line_copy:
 * @self: an #LrgWeightLine
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgWeightLine * lrg_weight_line_copy (const LrgWeightLine *self);

/**
 * lrg_weight_line_free:
 * @self: (transfer full) (nullable): an #LrgWeightLine
 *
 * Frees it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_weight_line_free (LrgWeightLine *self);

#define LRG_TYPE_WEIGHT (lrg_weight_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWeight, lrg_weight, LRG, WEIGHT, GObject)

/**
 * lrg_weight_new:
 *
 * Returns: (transfer full): a thing without parts
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgWeight * lrg_weight_new (void);

/**
 * lrg_weight_new_simple:
 * @shape: what shape it has
 * @made_of: layers from the outside in, see lrg_layers_new_from_text()
 * @error: (nullable): return location for a #GError
 *
 * A thing of one part.
 *
 * Returns: (transfer full): it, %NULL with @error set when @made_of cannot be read
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgWeight * lrg_weight_new_simple (LrgPhysicsShape  *shape,
                                   const gchar      *made_of,
                                   GError          **error);

/**
 * lrg_weight_add_part:
 * @self: an #LrgWeight
 * @name: (nullable): what to call it in lists
 * @shape: its shape; meshes too, see lrg_mass_init_mesh() for what becomes of holes
 * @layers: what it is made of
 * @position: (array fixed-size=3) (nullable): where it is in the thing, m
 * @rotation: (array fixed-size=4) (nullable): how it is turned, a quaternion
 *
 * Returns: its number; numbers of others do not change when it is removed
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_weight_add_part (LrgWeight       *self,
                           const gchar     *name,
                           LrgPhysicsShape *shape,
                           LrgLayers       *layers,
                           const gdouble   *position,
                           const gdouble   *rotation);

/**
 * lrg_weight_add_mesh:
 * @self: an #LrgWeight
 * @name: (nullable): what to call it in lists
 * @positions: (array length=n_floats): x, y, z by corner, m
 * @n_floats: how many numbers @positions has
 * @indices: (array length=n_indices) (nullable): three by triangle
 * @n_indices: how many
 * @layers: what it is made of
 *
 * Adds a part of triangles, such as what is drawn of it.
 *
 * Returns: its number
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_weight_add_mesh (LrgWeight    *self,
                           const gchar  *name,
                           const gfloat *positions,
                           guint         n_floats,
                           const guint  *indices,
                           guint         n_indices,
                           LrgLayers    *layers);

/**
 * lrg_weight_add_item:
 * @self: an #LrgWeight
 * @name: (nullable): what to call it in lists
 * @mass: what it weighs, in the coordinates of the thing
 *
 * Adds something of which the mass is known: tools in a box, a load on a truck, or
 * another #LrgWeight that is put in.
 *
 * Returns: its number
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_weight_add_item (LrgWeight     *self,
                           const gchar   *name,
                           const LrgMass *mass);

/**
 * lrg_weight_set_item:
 * @self: an #LrgWeight
 * @part: number of an item
 * @mass: what it weighs now and where it is
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_weight_set_item (LrgWeight     *self,
                          guint          part,
                          const LrgMass *mass);

/**
 * lrg_weight_remove_part:
 * @self: an #LrgWeight
 * @part: its number
 *
 * Takes it out with all that is in it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_weight_remove_part (LrgWeight *self,
                             guint      part);

/**
 * lrg_weight_get_n_parts:
 * @self: an #LrgWeight
 *
 * Returns: one more than the largest number a part has had
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_weight_get_n_parts (LrgWeight *self);

/**
 * lrg_weight_set_layers:
 * @self: an #LrgWeight
 * @part: its number
 * @layers: what it is made of from now on
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_weight_set_layers (LrgWeight *self,
                            guint      part,
                            LrgLayers *layers);

/**
 * lrg_weight_get_layers:
 * @self: an #LrgWeight
 * @part: its number
 *
 * Returns: (transfer none) (nullable): what it is made of
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLayers * lrg_weight_get_layers (LrgWeight *self,
                                   guint      part);

/**
 * lrg_weight_set_dented:
 * @self: an #LrgWeight
 * @part: number of a part that was added as a mesh, or with a hull or mesh shape
 * @positions: (array length=n_floats): its corners now
 * @n_floats: how many numbers @positions has
 * @indices: (array length=n_indices) (nullable): three by triangle
 * @n_indices: how many
 *
 * The part has another shape and the same mass: what is dented is stretched or
 * pressed together, nothing of it is lost.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_weight_set_dented (LrgWeight    *self,
                            guint         part,
                            const gfloat *positions,
                            guint         n_floats,
                            const guint  *indices,
                            guint         n_indices);

/* --- what it has been through --- */

/**
 * lrg_weight_set_water:
 * @self: an #LrgWeight
 * @part: its number
 * @water: kg
 *
 * How much water there is in and on a part.  Its layers drink from the outside in,
 * each as much as the "water-capacity" of its material; what is more stands on it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_weight_set_water (LrgWeight *self,
                           guint      part,
                           gdouble    water);

/**
 * lrg_weight_get_water:
 * @self: an #LrgWeight
 * @part: its number
 *
 * Returns: kg
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_weight_get_water (LrgWeight *self,
                              guint      part);

/**
 * lrg_weight_set_wetness:
 * @self: an #LrgWeight
 * @part: its number
 * @wetness: kg of water by kg of dry material
 *
 * lrg_weight_set_water() by what the part weighs dry now.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_weight_set_wetness (LrgWeight *self,
                             guint      part,
                             gdouble    wetness);

/**
 * lrg_weight_get_water_capacity:
 * @self: an #LrgWeight
 * @part: its number
 *
 * Returns: the most water its layers hold, kg
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_weight_get_water_capacity (LrgWeight *self,
                                       guint      part);

/**
 * lrg_weight_set_loss:
 * @self: an #LrgWeight
 * @part: its number
 * @lost: m of thickness that are gone from its surface: rusted, worn or burnt away
 * @charred: m below that which are char: they keep the "char-share" of their mass
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_weight_set_loss (LrgWeight *self,
                          guint      part,
                          gdouble    lost,
                          gdouble    charred);

/**
 * lrg_weight_set_load:
 * @self: an #LrgWeight
 * @part: its number
 * @load: kg that lie all over its surface: snow, mud, paint
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_weight_set_load (LrgWeight *self,
                          guint      part,
                          gdouble    load);

/**
 * lrg_weight_take_away:
 * @self: an #LrgWeight
 * @piece: what broke off, in the coordinates of the thing
 *
 * A piece takes its share: what is left and the piece are the whole.
 *
 * Returns: %FALSE when it cannot have been a part of it; nothing is changed then
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_weight_take_away (LrgWeight     *self,
                               const LrgMass *piece);

/* --- fillings --- */

/**
 * lrg_weight_set_filling:
 * @self: an #LrgWeight
 * @part: number of a part that is hollow
 * @substance: (nullable): name of a material or liquid, %NULL for nothing
 * @level: how much of the room inside it fills, 0 to 1
 * @kind: how it lies in there
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_weight_set_filling (LrgWeight        *self,
                             guint             part,
                             const gchar      *substance,
                             gdouble           level,
                             LrgWeightFilling  kind);

/**
 * lrg_weight_set_filling_layers:
 * @self: an #LrgWeight
 * @part: number of a part that is hollow
 * @substance: a list of which the first layer is what is filled in
 * @level: how much of the room inside it fills, 0 to 1
 * @kind: how it lies in there
 *
 * lrg_weight_set_filling() with a material that is at hand.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_weight_set_filling_layers (LrgWeight        *self,
                                    guint             part,
                                    LrgLayers        *substance,
                                    gdouble           level,
                                    LrgWeightFilling  kind);

/**
 * lrg_weight_pour:
 * @self: an #LrgWeight
 * @part: number of a part that is hollow
 * @amount: kg; below 0 it runs out
 *
 * Fills more in, or lets some out.
 *
 * Returns: what found room, or what came out as a number below 0
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_weight_pour (LrgWeight *self,
                         guint      part,
                         gdouble    amount);

/**
 * lrg_weight_get_room:
 * @self: an #LrgWeight
 * @part: its number
 *
 * Returns: the room inside its wall, m3, 0 when it is solid
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_weight_get_room (LrgWeight *self,
                             guint      part);

/**
 * lrg_weight_get_level:
 * @self: an #LrgWeight
 * @part: its number
 *
 * Returns: how much of its room is filled, 0 to 1
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_weight_get_level (LrgWeight *self,
                              guint      part);

/**
 * lrg_weight_get_filling:
 * @self: an #LrgWeight
 * @part: its number
 * @mass: (out caller-allocates): what is in it, where it lies
 *
 * Returns: %FALSE when it is empty
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_weight_get_filling (LrgWeight *self,
                                 guint      part,
                                 LrgMass   *mass);

/**
 * lrg_weight_set_down:
 * @self: an #LrgWeight
 * @down: (array fixed-size=3): where down is in the coordinates of the thing, any
 *   length but 0
 *
 * How the thing is held.  Fillings that move come to rest accordingly, at once; see
 * #LrgFilling for how they get there.  Turns of less than half a degree are not
 * looked at.
 *
 * Returns: whether anything has moved
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_weight_set_down (LrgWeight     *self,
                              const gdouble *down);

/* --- the answer --- */

/**
 * lrg_weight_get_mass:
 * @self: an #LrgWeight
 * @mass: (out caller-allocates): all of it
 *
 * Costs nothing as long as nothing has changed.
 *
 * Returns: %FALSE when it weighs nothing
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_weight_get_mass (LrgWeight *self,
                              LrgMass   *mass);

/**
 * lrg_weight_get_part_mass:
 * @self: an #LrgWeight
 * @part: its number
 * @mass: (out caller-allocates): it with all that is in and on it
 *
 * Returns: %FALSE when it weighs nothing
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_weight_get_part_mass (LrgWeight *self,
                                   guint      part,
                                   LrgMass   *mass);

/**
 * lrg_weight_get_version:
 * @self: an #LrgWeight
 *
 * Returns: a number that is another one whenever the answer may have changed
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_weight_get_version (LrgWeight *self);

/**
 * lrg_weight_explain:
 * @self: an #LrgWeight
 *
 * Where the weight comes from, part by part, and warnings for what cannot be right:
 * a crate of four tonnes, a shell without a thickness, a wall thicker than the
 * thing, a material nobody knows, more water than it can hold.
 *
 * Returns: (transfer full) (element-type LrgWeightLine): the lines
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
GPtrArray * lrg_weight_explain (LrgWeight *self);

/**
 * lrg_weight_to_text:
 * @self: an #LrgWeight
 *
 * Returns: (transfer full): lrg_weight_explain() for people, with the sum
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_weight_to_text (LrgWeight *self);

G_END_DECLS
