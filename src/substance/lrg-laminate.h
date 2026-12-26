/* lrg-laminate.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLaminate: a material made from others: layers, bars and fibres.  It works out
 * its own numbers from theirs and answers like any other material.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-layers.h"
#include "lrg-section.h"
#include "lrg-stuff.h"

G_BEGIN_DECLS

#define LRG_LAMINATE_ERROR (lrg_laminate_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_laminate_error_quark (void);

/**
 * LrgLaminateError:
 * @LRG_LAMINATE_ERROR_INVALID: a file says something that cannot be
 * @LRG_LAMINATE_ERROR_UNKNOWN: a layer is of a material nobody knows
 *
 * What may be wrong with the file of a composite.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_LAMINATE_ERROR_INVALID,
	LRG_LAMINATE_ERROR_UNKNOWN
} LrgLaminateError;

#define LRG_TYPE_LAMINATE (lrg_laminate_get_type ())

/**
 * LrgLaminate:
 *
 * Plywood, reinforced concrete, laminated glass, a padded coat, an insulated
 * wall: a list of layers from the lower or inner face to the upper or outer
 * one, with bars in it if need be, or fibres in something that holds them
 * together.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLaminate, lrg_laminate, LRG, LAMINATE, GObject)

/**
 * lrg_laminate_new:
 *
 * Returns: (transfer full): a composite without layers
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgLaminate * lrg_laminate_new (void);

/**
 * lrg_laminate_new_from_data:
 * @text: YAML
 * @length: bytes, -1 for all of @text
 * @find: (scope call) (nullable) (closure user_data): finds the materials its
 *   layers name; %NULL for lrg_stuff_find()
 * @user_data: given to @find
 * @error: return location for an error
 *
 * Reads what a file says, beside `type: material`:
 *
 * |[<!-- language="yaml" -->
 * name: plywood-9
 * layers:
 *   - { of: birch, thickness: 0.003 }
 *   - { of: birch, thickness: 0.003, angle: 90 }
 *   - { of: birch, thickness: 0.003 }
 * bars:
 *   - { of: steel, diameter: 0.012, spacing: 0.15, height: 0.03, angle: 0 }
 * fibres: { of: carbon-fibre, in: epoxy, share: 0.6 }
 * density: 680
 * ]|
 *
 * All but `layers` or `fibres` may be left out; a number that is given, such as
 * `density`, wins over what is worked out.  A file with numbers alone is a plain
 * material.
 *
 * Returns: (transfer full) (nullable): the composite
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgLaminate * lrg_laminate_new_from_data (const gchar       *text,
                                          gssize             length,
                                          LrgStuffFindFunc   find,
                                          gpointer           user_data,
                                          GError           **error);

/**
 * lrg_laminate_new_from_file:
 * @path: a file
 * @find: (scope call) (nullable) (closure user_data): see
 *   lrg_laminate_new_from_data()
 * @user_data: given to @find
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the composite of a file
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgLaminate * lrg_laminate_new_from_file (const gchar       *path,
                                          LrgStuffFindFunc   find,
                                          gpointer           user_data,
                                          GError           **error);

/**
 * lrg_laminate_to_data:
 * @self: an #LrgLaminate
 *
 * Returns: (transfer full): the YAML that lrg_laminate_new_from_data() reads
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_laminate_to_data (LrgLaminate *self);

/**
 * lrg_laminate_new_from_layers:
 * @layers: a list as weight has it, from the outside in
 * @whole: m of the thing across, for the layer that fills the rest; 0 when it is not
 *   known
 *
 * One list for all: what gives a door its weight gives it its strength.  A list whose
 * last layer fills the rest is solid, and its others come again on the far side: "oak
 * 3 mm, cardboard" is oak, cardboard, oak.
 *
 * Returns: (transfer full): the laminate
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgLaminate * lrg_laminate_new_from_layers (LrgLayers *layers,
                                            gdouble    whole);

/**
 * lrg_laminate_get_layers:
 * @self: an #LrgLaminate
 *
 * The other way: the list for an #LrgWeight.  Bars and fibres are left out of it; as
 * one material with its density (lrg_laminate_get_stuff()) it has them.
 *
 * Returns: (transfer full): its layers, all with a thickness
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgLayers * lrg_laminate_get_layers (LrgLaminate *self);

/**
 * lrg_laminate_add_layer:
 * @self: an #LrgLaminate
 * @name: (nullable): of the material, for lrg_laminate_to_data()
 * @stuff: the material
 * @thickness: m
 * @angle: of its grain, in radians
 *
 * Lays a layer on top.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_laminate_add_layer (LrgLaminate    *self,
                             const gchar    *name,
                             const LrgStuff *stuff,
                             gdouble         thickness,
                             gdouble         angle);

/**
 * lrg_laminate_add_bars:
 * @self: an #LrgLaminate
 * @name: (nullable): of the material
 * @stuff: the material
 * @diameter: m
 * @spacing: m from one to the next
 * @height: m from the lower face to their middles
 * @angle: the way they run, in radians
 *
 * Puts bars in, in the place of what is there.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_laminate_add_bars (LrgLaminate    *self,
                            const gchar    *name,
                            const LrgStuff *stuff,
                            gdouble         diameter,
                            gdouble         spacing,
                            gdouble         height,
                            gdouble         angle);

/**
 * lrg_laminate_set_fibres:
 * @self: an #LrgLaminate
 * @fibre_name: (nullable): of the fibres
 * @fibre: the fibres
 * @matrix_name: (nullable): of what is round them
 * @matrix: what is round them
 * @share: how much of the volume is fibre, 0 to 1
 *
 * Makes it fibres that all run one way in something else, by the rule of mixtures
 * along them and Halpin and Tsai's across.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_laminate_set_fibres (LrgLaminate    *self,
                              const gchar    *fibre_name,
                              const LrgStuff *fibre,
                              const gchar    *matrix_name,
                              const LrgStuff *matrix,
                              gdouble         share);

/**
 * lrg_laminate_set_number:
 * @self: an #LrgLaminate
 * @property: a name
 * @value: a measured value, NaN to have it worked out again
 *
 * Says a number that is known better than what is worked out.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_laminate_set_number (LrgLaminate *self,
                              const gchar *property,
                              gdouble      value);

/**
 * lrg_laminate_get_n_layers:
 * @self: an #LrgLaminate
 *
 * Returns: how many layers it has, without bars and fibres
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_laminate_get_n_layers (LrgLaminate *self);

/**
 * lrg_laminate_get_thickness:
 * @self: an #LrgLaminate
 *
 * Returns: m of all layers; 0 for fibres
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_laminate_get_thickness (LrgLaminate *self);

/**
 * lrg_laminate_ask:
 * @self: an #LrgLaminate
 * @property: a name
 * @temperature: kelvin
 * @wetness: kg/kg
 * @rate: 1/s
 *
 * A number of the whole.  `density` and what goes by mass are the mean of the
 * parts, `stiffness`, `expansion` and the strengths come from the theory of
 * layers, `conductivity` from the resistances one after the other, and what
 * belongs to a surface from the outer layer.  Beside the names all materials have
 * there are `thickness`, `conductivity-along`, `bending-stiffness` (Pa),
 * `bending-strength` (Pa) and `first-crack` (Pa, where its first layer gives way
 * when it is pulled).  Of a property nobody has heard of it is the mean by mass.
 *
 * Returns: the number, NaN when no part knows it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_laminate_ask (LrgLaminate *self,
                          const gchar *property,
                          gdouble      temperature,
                          gdouble      wetness,
                          gdouble      rate);

/**
 * lrg_laminate_get_stuff:
 * @self: an #LrgLaminate
 *
 * Returns: (transfer full): it as a material, for joints, straps and other
 *   layers; it keeps @self
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgStuff * lrg_laminate_get_stuff (LrgLaminate *self);

/**
 * lrg_laminate_make_section:
 * @self: an #LrgLaminate
 * @width: m
 * @angle: between the way it is bent and its own length, in radians
 *
 * Returns: (transfer full): a strip of it, to be bent
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSection * lrg_laminate_make_section (LrgLaminate *self,
                                        gdouble      width,
                                        gdouble      angle);

G_END_DECLS
