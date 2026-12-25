/* lrg-substance-edit.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Changing the files of materials the way a person would: one line, and all else stays
 * as it is written, comments too.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-substance.h"
#include "lrg-substance-library.h"

G_BEGIN_DECLS

/**
 * lrg_substance_edit_text:
 * @text: the text of a material file
 * @property: what is said: a property, or "title", "about" or "based-on"
 * @value: (nullable): as it is written in a file, "3.2 g/cm3", "= 0.6 * hardness" or
 *   "{ value: 5 MPa, temperature: { 20 C: 1, 100 C: 0.5 } }"; %NULL takes the line out
 * @source: (nullable): where it is from; "guess" for a guess
 * @error: return location for a #GError
 *
 * Changes one line of a file and leaves the others, and all comments, as they are.  A
 * number alone keeps the curves the file has beside it.  A source the old value had goes
 * with it: it did not say the new one.
 *
 * Returns: (transfer full) (nullable): the new text; %NULL with @error set when @text or
 *   @value makes no sense
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_substance_edit_text (const gchar  *text,
                                 const gchar  *property,
                                 const gchar  *value,
                                 const gchar  *source,
                                 GError      **error);

/**
 * lrg_substance_library_change:
 * @self: an #LrgSubstanceLibrary
 * @substance: a material of it
 * @property: as in lrg_substance_edit_text()
 * @value: (nullable): as in lrg_substance_edit_text()
 * @source: (nullable): where it is from
 * @error: return location for a #GError
 *
 * Changes the file of a material and reads it again, so that everybody has the new
 * value.  Only what differs is written: a value that is what the material would have
 * without the line takes the line out.  Files of the engine are not changed: make one
 * like it with lrg_substance_library_make_new().
 *
 * Returns: %FALSE with @error set, and nothing written, when it makes no sense
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_library_change (LrgSubstanceLibrary  *self,
                                       LrgSubstance         *substance,
                                       const gchar          *property,
                                       const gchar          *value,
                                       const gchar          *source,
                                       GError              **error);

/**
 * lrg_substance_library_make_new:
 * @self: an #LrgSubstanceLibrary
 * @title: what people call it, "Sea glass"; its file is then sea-glass.material.yaml
 * @like: what it resembles
 * @folder: where to write it; made when it is not there
 * @error: return location for a #GError
 *
 * Writes a file of three lines: what it is, what it is called, what it is based on.
 * lrg_substance_library_make_like() does the same with a few lines more to begin with.
 *
 * Returns: (transfer full) (nullable): the path of the file, %NULL with @error set
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_substance_library_make_new (LrgSubstanceLibrary  *self,
                                        const gchar          *title,
                                        const gchar          *like,
                                        const gchar          *folder,
                                        GError              **error);

G_END_DECLS
