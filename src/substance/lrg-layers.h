/* lrg-layers.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLayers: what a thing is made of from the outside in: a list of materials with
 * their thicknesses.  The last one may have none and then fills all the rest; when
 * all have one the thing is hollow.  A composite that is known as one material (an
 * LrgLaminate, with its strength worked out by the theory of layers) is one layer
 * here, by its own #LrgSubstanceAskFunc.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-substance.h"
#include "lrg-substance-ask.h"

G_BEGIN_DECLS

/**
 * LRG_LAYERS_REST:
 *
 * The thickness of a layer that fills what the others leave.
 *
 * Since: 0.38
 */
#define LRG_LAYERS_REST (0.0)

#define LRG_LAYERS_ERROR (lrg_layers_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_layers_error_quark (void);

/**
 * LrgLayersError:
 * @LRG_LAYERS_ERROR_PARSE: the text cannot be read
 *
 * What may be wrong with a list of layers.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_LAYERS_ERROR_PARSE
} LrgLayersError;

typedef struct _LrgLayers LrgLayers;

LRG_AVAILABLE_IN_ALL
GType lrg_layers_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LAYERS (lrg_layers_get_type ())

/**
 * LrgSubstanceFindFunc:
 * @name: a name of a material
 * @user_data: data
 *
 * Finds a material by its name.
 *
 * Returns: (transfer full) (nullable): it, %NULL when there is none
 *
 * Since: 0.38
 */
typedef gpointer (*LrgSubstanceFindFunc) (const gchar *name,
                                          gpointer     user_data);

/**
 * lrg_layers_set_finder:
 * @find: (scope notified) (closure user_data) (destroy destroy) (nullable): finds
 *   materials by name; %NULL for the library alone
 * @ask: (scope forever) (nullable): asks what @find has found
 * @release: (scope async) (nullable): lets go of what @find has found
 * @user_data: given to @find
 * @destroy: (nullable): frees @user_data
 *
 * Another place where the materials come from that layers name, asked before the
 * default #LrgSubstanceLibrary.  Lists that are there already look again.  Names
 * neither knows are tried as liquids, of which the density is known.  For the main
 * thread.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_layers_set_finder (LrgSubstanceFindFunc find,
                            LrgSubstanceAskFunc  ask,
                            GDestroyNotify       release,
                            gpointer             user_data,
                            GDestroyNotify       destroy);

/**
 * lrg_layers_new:
 *
 * Returns: (transfer full): no layers yet
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgLayers * lrg_layers_new (void);

/**
 * lrg_layers_new_from_text:
 * @text: such as "oak 0.6 mm, cardboard-honeycomb" or "steel 0.8 mm, wool 20 mm 5 %"
 * @error: (nullable): return location for a #GError
 *
 * Reads layers from the outside in, with commas between.  Each is a name, a
 * thickness in m, cm, mm or um if it does not fill the rest, and if need be how much
 * of its room it fills in per cent, the rest being air, and the way its grain runs in
 * degrees: "birch 3 mm, birch 3 mm 90 deg, birch 3 mm".
 *
 * Returns: (transfer full): the layers, %NULL with @error set when it cannot be read
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgLayers * lrg_layers_new_from_text (const gchar  *text,
                                      GError      **error);

/**
 * lrg_layers_to_text:
 * @self: an #LrgLayers
 *
 * Returns: (transfer full): what lrg_layers_new_from_text() reads
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_layers_to_text (LrgLayers *self);

/**
 * lrg_layers_ref:
 * @self: an #LrgLayers
 *
 * Returns: (transfer full): @self
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgLayers * lrg_layers_ref (LrgLayers *self);

/**
 * lrg_layers_unref:
 * @self: (transfer full) (nullable): an #LrgLayers
 *
 * Lets go of it.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_layers_unref (LrgLayers *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgLayers, lrg_layers_unref)

/**
 * lrg_layers_add:
 * @self: an #LrgLayers that nothing uses yet
 * @name: of the material
 * @thickness: m, or %LRG_LAYERS_REST
 * @share: how much of its room it fills, 0 to 1
 *
 * Adds a layer inside of those there are.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_layers_add (LrgLayers   *self,
                     const gchar *name,
                     gdouble      thickness,
                     gdouble      share);

/**
 * lrg_layers_add_asking:
 * @self: an #LrgLayers that nothing uses yet
 * @name: what to call it
 * @thickness: m, or %LRG_LAYERS_REST
 * @share: how much of its room it fills, 0 to 1
 * @ask: (scope notified) (closure substance) (destroy destroy): who knows its numbers
 * @substance: (nullable): given to @ask
 * @destroy: (nullable): frees @substance
 *
 * Adds a layer of a material that is at hand, without looking its name up.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_layers_add_asking (LrgLayers           *self,
                            const gchar         *name,
                            gdouble              thickness,
                            gdouble              share,
                            LrgSubstanceAskFunc  ask,
                            gpointer             substance,
                            GDestroyNotify       destroy);

/**
 * lrg_layers_set_angle:
 * @self: an #LrgLayers that nothing uses yet
 * @layer: 0 is the outermost
 * @angle: of its grain against that of the whole, in radians
 *
 * Counts for stiffness and strength (#LrgLaminate), not for weight.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_layers_set_angle (LrgLayers *self,
                           guint      layer,
                           gdouble    angle);

/**
 * lrg_layers_get_angle:
 * @self: an #LrgLayers
 * @layer: 0 is the outermost
 *
 * Returns: the angle of its grain in radians, 0 past the last
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_layers_get_angle (LrgLayers *self,
                              guint      layer);

/**
 * lrg_layers_get_n:
 * @self: an #LrgLayers
 *
 * Returns: how many there are
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_layers_get_n (LrgLayers *self);

/**
 * lrg_layers_get_name:
 * @self: an #LrgLayers
 * @layer: 0 is the outermost
 *
 * Returns: (nullable): the name of its material, %NULL past the last
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_layers_get_name (LrgLayers *self,
                                   guint      layer);

/**
 * lrg_layers_get_thickness:
 * @self: an #LrgLayers
 * @layer: 0 is the outermost
 *
 * Returns: m, infinite when it fills the rest, 0 past the last
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_layers_get_thickness (LrgLayers *self,
                                  guint      layer);

/**
 * lrg_layers_get_share:
 * @self: an #LrgLayers
 * @layer: 0 is the outermost
 *
 * Returns: how much of its room it fills, 0 to 1
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_layers_get_share (LrgLayers *self,
                              guint      layer);

/**
 * lrg_layers_get_wall:
 * @self: an #LrgLayers
 *
 * Returns: the thickness of all together, infinite when the last fills the rest
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_layers_get_wall (LrgLayers *self);

/**
 * lrg_layers_is_known:
 * @self: an #LrgLayers
 * @layer: 0 is the outermost
 *
 * Returns: whether anybody can say anything about its material
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_layers_is_known (LrgLayers *self,
                              guint      layer);

/**
 * lrg_layers_get_substance:
 * @self: an #LrgLayers
 * @layer: 0 is the outermost
 *
 * Returns: (transfer none) (nullable): its material when it is one of the library
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstance * lrg_layers_get_substance (LrgLayers *self,
                                         guint      layer);

/**
 * lrg_layers_ask:
 * @self: an #LrgLayers
 * @layer: 0 is the outermost
 * @property: a name of the table of docs/epics/materials.org
 * @temperature: kelvin
 * @wetness: kg of water by kg of dry material
 * @rate: of loading, 1/s
 *
 * Returns: the number in SI units, %NAN when it is not known
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_layers_ask (LrgLayers   *self,
                        guint        layer,
                        const gchar *property,
                        gdouble      temperature,
                        gdouble      wetness,
                        gdouble      rate);

/**
 * lrg_layers_get_area_mass:
 * @self: an #LrgLayers
 *
 * What a square metre of it weighs as a sheet: a cloth, a wall, a board.  Layers
 * that fill the rest count nothing here.
 *
 * Returns: kg/m2, dry
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_layers_get_area_mass (LrgLayers *self);

G_END_DECLS
