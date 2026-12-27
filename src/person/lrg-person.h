/* lrg-person.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPerson: a character as a file.  It names a rig, the meshes of the
 * body and the clothes with their materials and textures, the hair that
 * grows on them and the animation graph, and makes one skinned body in
 * several levels of detail from them.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../animation/lrg-rig.h"
#include "../graphics/lrg-material.h"
#include "../scene/lrg-mesh-data.h"
#include "lrg-headwear.h"

G_BEGIN_DECLS

/**
 * LRG_PERSON_FORMAT_VERSION:
 *
 * The newest version of person files this library reads.
 *
 * Since: 0.34
 */
#define LRG_PERSON_FORMAT_VERSION (1)

/**
 * LRG_PERSON_LEVELS:
 *
 * Levels of detail of a person, 0 for the finest.
 *
 * Since: 0.34
 */
#define LRG_PERSON_LEVELS (3)

#define LRG_TYPE_PERSON (lrg_person_get_type ())
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgPerson, lrg_person, LRG, PERSON, GObject)

/**
 * lrg_person_new_from_data:
 * @data: YAML text
 * @length: bytes of @data, or -1 when it ends with a zero
 * @directory: (nullable) (type filename): where the files it names are
 * @error: (nullable): return location for a #GError
 *
 * Reads a person.  Nothing is made yet.
 *
 * Returns: (transfer full) (nullable): a new #LrgPerson
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPerson * lrg_person_new_from_data (const gchar  *data,
                                      gssize        length,
                                      const gchar  *directory,
                                      GError      **error);

/**
 * lrg_person_new_from_file:
 * @path: (type filename): a `.person.yaml` file
 * @error: (nullable): return location for a #GError
 *
 * Reads a person from a file.
 *
 * Returns: (transfer full) (nullable): a new #LrgPerson
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPerson * lrg_person_new_from_file (const gchar  *path,
                                      GError      **error);

/**
 * lrg_person_get_name:
 * @self: an #LrgPerson
 *
 * Returns: (transfer none) (nullable): the name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_person_get_name (LrgPerson *self);

/**
 * lrg_person_get_rig:
 * @self: an #LrgPerson
 *
 * Returns: (transfer none): the bones
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgRig * lrg_person_get_rig (LrgPerson *self);

/**
 * lrg_person_get_motion_path:
 * @self: an #LrgPerson
 *
 * Returns: (transfer none) (nullable) (type filename): the animation graph
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_person_get_motion_path (LrgPerson *self);

/**
 * lrg_person_build:
 * @self: an #LrgPerson
 * @error: (nullable): return location for a #GError
 *
 * Makes the meshes and pictures, once: shapes become triangles, textures
 * are baked, hair is grown, everything is tied to the bones.  Takes some
 * seconds, all processors, and no window.
 *
 * Returns: %TRUE when everything is there
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_person_build (LrgPerson  *self,
                           GError    **error);

/**
 * lrg_person_get_n_parts:
 * @self: an #LrgPerson
 *
 * Returns: the number of parts; after lrg_person_build() the hair counts too
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_person_get_n_parts (LrgPerson *self);

/**
 * lrg_person_get_part_name:
 * @self: an #LrgPerson
 * @part: a part
 *
 * Returns: (transfer none) (nullable): its name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_person_get_part_name (LrgPerson *self,
                                        guint      part);

/**
 * lrg_person_get_part_mesh:
 * @self: an #LrgPerson
 * @part: a part
 * @level: a level of detail, below %LRG_PERSON_LEVELS
 *
 * Returns: (transfer none) (nullable): the mesh at rest with joints and
 *   weights; %NULL before lrg_person_build() and where the part is left out
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const LrgMeshData * lrg_person_get_part_mesh (LrgPerson *self,
                                              guint      part,
                                              guint      level);

/**
 * lrg_person_get_part_headwear:
 * @self: an #LrgPerson
 * @part: a part
 *
 * Returns: (transfer none) (nullable): what is worn on the head as this part, %NULL for any
 *   other part
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgHeadwear * lrg_person_get_part_headwear (LrgPerson *self,
                                            guint      part);

/**
 * lrg_person_get_part_material:
 * @self: an #LrgPerson
 * @part: a part
 *
 * The material with the baked pictures.  They go to the graphics card the
 * first time, so this needs a window to have them.
 *
 * Returns: (transfer none) (nullable): the material
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMaterial * lrg_person_get_part_material (LrgPerson *self,
                                            guint      part);

/**
 * lrg_person_get_n_triangles:
 * @self: an #LrgPerson
 * @level: a level of detail
 *
 * Returns: the triangles of all parts together
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_person_get_n_triangles (LrgPerson *self,
                                  guint      level);

/**
 * lrg_person_create_model:
 * @self: an #LrgPerson
 * @level: a level of detail
 * @out_parts: (out) (optional) (transfer container) (element-type guint):
 *   for each mesh of the model, the part it is
 * @error: (nullable): return location for a #GError
 *
 * Builds the person if needed and makes a model of one level.  Every
 * character on the screen needs its own, because it is bent in place.
 *
 * Returns: (transfer full) (nullable): the model
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlModel * lrg_person_create_model (LrgPerson  *self,
                                    guint       level,
                                    GArray    **out_parts,
                                    GError    **error);

G_END_DECLS
