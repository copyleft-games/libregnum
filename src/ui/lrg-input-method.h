/* lrg-input-method.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgInputMethod: composing text (Chinese, Japanese, Korean, ...) in entries,
 * or in a text view that is no widget.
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

LRG_AVAILABLE_IN_ALL
LrgInputMethod * lrg_input_method_new           (void);

LRG_AVAILABLE_IN_ALL
gboolean         lrg_input_method_get_available (LrgInputMethod *self);

LRG_AVAILABLE_IN_ALL
gboolean         lrg_input_method_get_composing (LrgInputMethod *self);

LRG_AVAILABLE_IN_ALL
void             lrg_input_method_update        (LrgInputMethod *self,
                                                 LrgCanvas      *canvas,
                                                 gfloat          scale);

LRG_AVAILABLE_IN_ALL
void             lrg_input_method_update_caret  (LrgInputMethod *self,
                                                 gboolean        enabled,
                                                 gfloat          x,
                                                 gfloat          y,
                                                 gfloat          width,
                                                 gfloat          height);

G_END_DECLS
