/* lrg-input-method.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgInputMethod: composing text (Chinese, Japanese, Korean, ...) in entries.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-canvas.h"

G_BEGIN_DECLS

#define LRG_TYPE_INPUT_METHOD (lrg_input_method_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgInputMethod, lrg_input_method, LRG, INPUT_METHOD, GObject)

/**
 * LrgInputMethodFunc:
 * @self: the input method
 * @commit: (nullable): text that was entered, or %NULL when none was
 * @preedit: (nullable): what is being composed now, or %NULL when nothing is
 * @cursor: the caret's place in @preedit in bytes, -1 for none
 * @user_data: data given to lrg_input_method_set_client()
 *
 * Hands an application what an input method did. Append @commit to the
 * text (it is valid UTF-8, of any length and any characters: treat it like
 * something pasted), then show @preedit at the caret in place of the one
 * before.
 *
 * Since: 0.36.4
 */
typedef void (*LrgInputMethodFunc) (LrgInputMethod *self,
                                    const gchar    *commit,
                                    const gchar    *preedit,
                                    gint            cursor,
                                    gpointer        user_data);

LRG_AVAILABLE_IN_ALL
LrgInputMethod * lrg_input_method_new           (void);

LRG_AVAILABLE_IN_ALL
gboolean         lrg_input_method_get_available (LrgInputMethod *self);

LRG_AVAILABLE_IN_ALL
gboolean         lrg_input_method_get_composing (LrgInputMethod *self);

LRG_AVAILABLE_IN_ALL
gboolean         lrg_input_method_update        (LrgInputMethod *self,
                                                 LrgCanvas      *canvas,
                                                 gfloat          scale);

LRG_AVAILABLE_IN_ALL
gboolean         lrg_input_method_get_enabled   (LrgInputMethod *self);

LRG_AVAILABLE_IN_ALL
void             lrg_input_method_set_enabled   (LrgInputMethod *self,
                                                 gboolean        enabled);

LRG_AVAILABLE_IN_ALL
void             lrg_input_method_set_client    (LrgInputMethod     *self,
                                                 LrgInputMethodFunc  func,
                                                 gpointer            user_data,
                                                 GDestroyNotify      destroy);

LRG_AVAILABLE_IN_ALL
void             lrg_input_method_set_client_rect (LrgInputMethod *self,
                                                   gfloat          x,
                                                   gfloat          y,
                                                   gfloat          height);

G_END_DECLS
