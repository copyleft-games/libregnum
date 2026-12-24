/* lrg-saveable.h
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Interface for objects that can be saved and loaded.
 *
 * Any object that needs to persist state to save files should
 * implement this interface. The save manager will call these
 * methods during save/load operations.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../lrg-enums.h"

G_BEGIN_DECLS

#define LRG_TYPE_SAVEABLE (lrg_saveable_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_INTERFACE (LrgSaveable, lrg_saveable, LRG, SAVEABLE, GObject)

/**
 * LrgSaveableInterface:
 * @parent_iface: parent interface
 * @get_save_id: returns a unique identifier for this saveable object
 * @save: serializes the object's state to the save context
 * @load: deserializes the object's state from the save context
 * @begin_save: (nullable): a save game is about to be made
 * @end_save: (nullable): the save game was made
 * @begin_load: (nullable): a save game is about to be loaded
 * @end_load: (nullable): the save game was loaded
 *
 * Interface structure for #LrgSaveable.
 *
 * Implementors must provide the first three methods. The save_id should be
 * unique across all saveable objects in the application. The last four are
 * optional: they are for objects that depend on other ones, because saveables
 * are saved and loaded in no particular order.
 */
struct _LrgSaveableInterface
{
    GTypeInterface parent_iface;

    /*< public >*/

    /**
     * LrgSaveableInterface::get_save_id:
     * @self: a #LrgSaveable
     *
     * Gets the unique save identifier for this object.
     *
     * This ID is used to match saved data to objects during loading.
     * It should be stable across application runs and unique among
     * all saveable objects.
     *
     * Returns: (transfer none): the save ID string
     */
    const gchar * (*get_save_id) (LrgSaveable *self);

    /**
     * LrgSaveableInterface::save:
     * @self: a #LrgSaveable
     * @context: the #LrgSaveContext to save to
     * @error: return location for a #GError
     *
     * Saves the object's state to the save context.
     *
     * Implementations should serialize all relevant state using
     * the save context's serialization methods.
     *
     * Returns: %TRUE on success, %FALSE on error
     */
    gboolean (*save) (LrgSaveable      *self,
                      LrgSaveContext   *context,
                      GError          **error);

    /**
     * LrgSaveableInterface::load:
     * @self: a #LrgSaveable
     * @context: the #LrgSaveContext to load from
     * @error: return location for a #GError
     *
     * Loads the object's state from the save context.
     *
     * Implementations should deserialize state using the save
     * context's deserialization methods. The object should be
     * restored to the exact state it was in when saved.
     *
     * Returns: %TRUE on success, %FALSE on error
     */
    gboolean (*load) (LrgSaveable      *self,
                      LrgSaveContext   *context,
                      GError          **error);

    /**
     * LrgSaveableInterface::begin_save:
     * @self: a #LrgSaveable
     *
     * Called on every saveable before the first one is saved. Optional.
     *
     * Since: 0.34
     */
    void (*begin_save) (LrgSaveable *self);

    /**
     * LrgSaveableInterface::end_save:
     * @self: a #LrgSaveable
     *
     * Called on every saveable after the last one was saved, or saving
     * failed. Optional.
     *
     * Since: 0.34
     */
    void (*end_save) (LrgSaveable *self);

    /**
     * LrgSaveableInterface::begin_load:
     * @self: a #LrgSaveable
     *
     * Called on every saveable before the first one is loaded, also on
     * those the save game has no data for. Optional.
     *
     * Since: 0.34
     */
    void (*begin_load) (LrgSaveable *self);

    /**
     * LrgSaveableInterface::end_load:
     * @self: a #LrgSaveable
     *
     * Called on every saveable after the last one was loaded, or loading
     * failed. Optional.
     *
     * Since: 0.34
     */
    void (*end_load) (LrgSaveable *self);
};

/* ==========================================================================
 * Interface Methods
 * ========================================================================== */

/**
 * lrg_saveable_get_save_id:
 * @self: a #LrgSaveable
 *
 * Gets the unique save identifier for this object.
 *
 * Returns: (transfer none): the save ID string
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_saveable_get_save_id (LrgSaveable *self);

/**
 * lrg_saveable_save:
 * @self: a #LrgSaveable
 * @context: the #LrgSaveContext to save to
 * @error: return location for a #GError
 *
 * Saves the object's state to the save context.
 *
 * Returns: %TRUE on success, %FALSE with @error set on failure
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_saveable_save (LrgSaveable      *self,
                            LrgSaveContext   *context,
                            GError          **error);

/**
 * lrg_saveable_load:
 * @self: a #LrgSaveable
 * @context: the #LrgSaveContext to load from
 * @error: return location for a #GError
 *
 * Loads the object's state from the save context.
 *
 * Returns: %TRUE on success, %FALSE with @error set on failure
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_saveable_load (LrgSaveable      *self,
                            LrgSaveContext   *context,
                            GError          **error);

/**
 * lrg_saveable_begin_save:
 * @self: a #LrgSaveable
 *
 * Tells the object that a save game is about to be made. Call it on all
 * saveables before the first lrg_saveable_save(), and lrg_saveable_end_save()
 * after the last one. #LrgSaveManager does so by itself. Does nothing for
 * objects that do not care.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_saveable_begin_save (LrgSaveable *self);

/**
 * lrg_saveable_end_save:
 * @self: a #LrgSaveable
 *
 * Tells the object that the save game was made.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_saveable_end_save (LrgSaveable *self);

/**
 * lrg_saveable_begin_load:
 * @self: a #LrgSaveable
 *
 * Tells the object that a save game is about to be loaded. Call it on all
 * saveables before the first lrg_saveable_load(), and lrg_saveable_end_load()
 * after the last one. #LrgSaveManager does so by itself. Does nothing for
 * objects that do not care.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_saveable_begin_load (LrgSaveable *self);

/**
 * lrg_saveable_end_load:
 * @self: a #LrgSaveable
 *
 * Tells the object that everything was loaded.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_saveable_end_load (LrgSaveable *self);

G_END_DECLS
