/* lrg-substance-library.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSubstanceLibrary: finds material files in folders (beside the level, of
 * mods, of the project, of the engine) and reads them again when they change.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-substance.h"
#include "lrg-substance-pair.h"
#include "../core/lrg-asset-pack.h"

G_BEGIN_DECLS

/**
 * LrgSubstancePlace:
 * @LRG_SUBSTANCE_PLACE_ENGINE: comes with the engine or is installed for all games
 * @LRG_SUBSTANCE_PLACE_PROJECT: of the game
 * @LRG_SUBSTANCE_PLACE_MOD: of a mod; the last one added goes first
 * @LRG_SUBSTANCE_PLACE_LEVEL: beside the level
 *
 * Whose folder it is.  When there are several files of one name, that of the
 * later place in this list is taken, and "based-on" of its own name means the
 * next one below.
 *
 * Since: 0.37
 */
typedef enum
{
	LRG_SUBSTANCE_PLACE_ENGINE,
	LRG_SUBSTANCE_PLACE_PROJECT,
	LRG_SUBSTANCE_PLACE_MOD,
	LRG_SUBSTANCE_PLACE_LEVEL
} LrgSubstancePlace;

LRG_AVAILABLE_IN_ALL
GType lrg_substance_place_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SUBSTANCE_PLACE (lrg_substance_place_get_type ())

#define LRG_TYPE_SUBSTANCE_LIBRARY (lrg_substance_library_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSubstanceLibrary, lrg_substance_library, LRG, SUBSTANCE_LIBRARY, GObject)

/**
 * lrg_substance_library_new:
 *
 * An empty library, with not even the materials of the engine in it.
 *
 * Returns: (transfer full): a new #LrgSubstanceLibrary
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceLibrary * lrg_substance_library_new (void);

/**
 * lrg_substance_library_get_default:
 *
 * The one everybody uses.  It is made when it is first asked for, and looks into
 * the folders of `$LRG_MATERIAL_PATH`, of the user, of the installed engine, of
 * the project that is open, of the mods that are loaded and of the level that was
 * last begun.  No file is read before a material is asked for.
 *
 * Returns: (transfer none): the default library
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceLibrary * lrg_substance_library_get_default (void);

/**
 * lrg_substance_library_add_folder:
 * @self: an #LrgSubstanceLibrary
 * @folder: a folder; those in it are searched too, except for the folder of a
 *   level
 * @place: whose it is
 *
 * Files count that end in `.material.yaml`, `.material-class.yaml` and
 * `.material-pairs.yaml`.  A folder that is not there yet is allowed.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_library_add_folder (LrgSubstanceLibrary *self,
                                       const gchar         *folder,
                                       LrgSubstancePlace    place);

/**
 * lrg_substance_library_remove_folder:
 * @self: an #LrgSubstanceLibrary
 * @folder: as it was added
 *
 * Materials that came from it and are in use go on with the file of the next
 * place, or keep their last values when there is none.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_library_remove_folder (LrgSubstanceLibrary *self,
                                          const gchar         *folder);

/**
 * lrg_substance_library_add_pack:
 * @self: an #LrgSubstanceLibrary
 * @pack: an open pack; it may be closed afterwards
 * @place: how near its materials are
 *
 * Takes over the materials, classes, pairs and properties of a pack: those in its
 * folders materials and assets/materials, and at its root.  What the exporter took
 * along of the engine (lrg_pack_writer_set_materials()) goes to
 * %LRG_SUBSTANCE_PLACE_ENGINE.
 *
 * The default library does this by itself for every pack that is opened, when somebody
 * asks for a material.
 *
 * Returns: how many files it has
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_substance_library_add_pack (LrgSubstanceLibrary *self,
                                      LrgAssetPack        *pack,
                                      LrgSubstancePlace    place);

/**
 * lrg_substance_library_remove_pack:
 * @self: an #LrgSubstanceLibrary
 * @filename: (type filename): of a pack that was added
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_library_remove_pack (LrgSubstanceLibrary *self,
                                        const gchar         *filename);

/**
 * lrg_substance_library_get_folders:
 * @self: an #LrgSubstanceLibrary
 *
 * Returns: (transfer full) (array zero-terminated=1): its folders, in the order
 *   they are searched
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_substance_library_get_folders (LrgSubstanceLibrary *self);

/**
 * lrg_substance_library_get:
 * @self: an #LrgSubstanceLibrary
 * @name: name of a file without its ending: "mild-steel"
 * @error: (nullable): return location for a #GError
 *
 * The material of that name, the same object each time.  Ask once and keep it:
 * the object stays when its file changes, and the library keeps it as long as it
 * lives itself.  May be called from any thread.
 *
 * Returns: (transfer none) (nullable): the material, %NULL with @error set when
 *   there is none or its file makes no sense
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgSubstance * lrg_substance_library_get (LrgSubstanceLibrary  *self,
                                          const gchar          *name,
                                          GError              **error);

/**
 * lrg_substance_library_list:
 * @self: an #LrgSubstanceLibrary
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of all
 *   materials, sorted
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_substance_library_list (LrgSubstanceLibrary *self);

/**
 * lrg_substance_library_list_classes:
 * @self: an #LrgSubstanceLibrary
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of all classes,
 *   sorted
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_substance_library_list_classes (LrgSubstanceLibrary *self);

/**
 * lrg_substance_library_refresh:
 * @self: an #LrgSubstanceLibrary
 *
 * Looks at the folders again and reads what has changed.  A file that makes no
 * sense leaves its material as it was and is reported by
 * #LrgSubstanceLibrary::problem.
 *
 * Returns: how many materials have changed
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_substance_library_refresh (LrgSubstanceLibrary *self);

/**
 * lrg_substance_library_set_watching:
 * @self: an #LrgSubstanceLibrary
 * @watching: whether to look out for changes by itself
 *
 * For work on a game: lrg_substance_library_refresh() is called a moment after a
 * file has changed, from the main context of the thread that calls this.  Off by
 * default; the editor turns it on.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_library_set_watching (LrgSubstanceLibrary *self,
                                         gboolean             watching);

/**
 * lrg_substance_library_get_watching:
 * @self: an #LrgSubstanceLibrary
 *
 * Returns: whether it looks out for changes
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_library_get_watching (LrgSubstanceLibrary *self);

/**
 * lrg_substance_library_get_problems:
 * @self: an #LrgSubstanceLibrary
 *
 * Returns: (transfer full) (array zero-terminated=1): what is wrong in its files
 *   right now, a line for each, with file and line
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_substance_library_get_problems (LrgSubstanceLibrary *self);

/**
 * lrg_substance_library_make_like:
 * @self: an #LrgSubstanceLibrary
 * @name: of the new one
 * @like: what it resembles
 * @folder: where to write it; made when it is not there
 * @error: (nullable): return location for a #GError
 *
 * Writes a new file that says "based-on: @like" and has the lines people change
 * first in it as comments.  An existing file is left alone.
 *
 * Returns: (transfer full): the path of the file, %NULL with @error set
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_substance_library_make_like (LrgSubstanceLibrary  *self,
                                         const gchar          *name,
                                         const gchar          *like,
                                         const gchar          *folder,
                                         GError              **error);

/**
 * lrg_substance_library_get_pair:
 * @self: an #LrgSubstanceLibrary
 * @first: a material
 * @second: what it touches
 *
 * What the two are to each other, worked out from both unless a
 * `.material-pairs.yaml` says otherwise.  Keep it, and ask again when one of them
 * or the library has changed.
 *
 * Returns: (transfer full): the pair
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgSubstancePair * lrg_substance_library_get_pair (LrgSubstanceLibrary *self,
                                                   LrgSubstance        *first,
                                                   LrgSubstance        *second);

/**
 * lrg_substance_library_get_liquid_angle:
 * @self: an #LrgSubstanceLibrary
 * @substance: a material
 * @liquid: name of an #LrgLiquid
 * @properties: (nullable): what that liquid is, %NULL for the preset of that name
 *
 * lrg_substance_get_liquid_angle(), unless a file of pairs has a "water-angle"
 * for "@liquid on @substance".
 *
 * Returns: degrees, %NAN when it is not known
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_library_get_liquid_angle (LrgSubstanceLibrary *self,
                                                LrgSubstance        *substance,
                                                const gchar         *liquid,
                                                const LrgLiquid     *properties);

G_END_DECLS
