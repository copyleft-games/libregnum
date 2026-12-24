/* lrg-air-microphone.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirMicrophone: from pascal at a place to samples, as a body camera, a
 * phone, a measuring microphone or an ear would have it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../audio/lrg-audio-effect.h"

G_BEGIN_DECLS

/**
 * LrgAirMicrophoneKind:
 * @LRG_AIR_MICROPHONE_MEASURING: flat, no overload, no control
 * @LRG_AIR_MICROPHONE_BODY_CAMERA: worn on the chest: overloads near shots,
 *   turns itself down and up again
 * @LRG_AIR_MICROPHONE_PHONE: held in the hand: overloads earlier
 * @LRG_AIR_MICROPHONE_EAR: a person: the muscle in the middle ear, hearing
 *   that goes dull and rings after loud bangs and comes back
 *
 * What listens.  Each is a set of the numbers below.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_AIR_MICROPHONE_MEASURING,
	LRG_AIR_MICROPHONE_BODY_CAMERA,
	LRG_AIR_MICROPHONE_PHONE,
	LRG_AIR_MICROPHONE_EAR
} LrgAirMicrophoneKind;

LRG_AVAILABLE_IN_ALL
GType lrg_air_microphone_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_MICROPHONE_KIND (lrg_air_microphone_kind_get_type ())

#define LRG_TYPE_AIR_MICROPHONE (lrg_air_microphone_get_type ())

/**
 * LrgAirMicrophone:
 *
 * An #LrgAudioEffect whose input is pascal and whose output is samples
 * between -1 and 1.  lrg_audio_effect_process() is safe on the audio thread:
 * it takes no lock and no memory.  Properties may be set from another thread
 * while it runs.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirMicrophone, lrg_air_microphone, LRG, AIR_MICROPHONE, LrgAudioEffect)

/**
 * lrg_air_microphone_new:
 * @kind: what listens
 *
 * Returns: (transfer full): a new #LrgAirMicrophone
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAirMicrophone * lrg_air_microphone_new (LrgAirMicrophoneKind kind);

/**
 * lrg_air_microphone_set_kind:
 * @self: an #LrgAirMicrophone
 * @kind: what listens
 *
 * Sets every number to that of @kind.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_microphone_set_kind (LrgAirMicrophone     *self,
                                  LrgAirMicrophoneKind  kind);

/**
 * lrg_air_microphone_get_kind:
 * @self: an #LrgAirMicrophone
 *
 * Returns: what listens
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAirMicrophoneKind lrg_air_microphone_get_kind (LrgAirMicrophone *self);

/**
 * lrg_air_microphone_get_full_scale:
 * @self: an #LrgAirMicrophone
 *
 * Returns: the pressure in Pa that is a sample of 1 while the level control
 *   adds nothing
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_microphone_get_full_scale (LrgAirMicrophone *self);

/**
 * lrg_air_microphone_get_latency:
 * @self: an #LrgAirMicrophone
 *
 * Returns: seconds by which the output is later than the input: how far the
 *   level control looks ahead
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_microphone_get_latency (LrgAirMicrophone *self);

/**
 * lrg_air_microphone_get_gain:
 * @self: an #LrgAirMicrophone
 *
 * Returns: what the level control adds at the moment, in dB
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_microphone_get_gain (LrgAirMicrophone *self);

/**
 * lrg_air_microphone_get_threshold_shift:
 * @self: an #LrgAirMicrophone
 *
 * Returns: how much hearing an ear has lost for now, in dB at 4 kHz; 0 for
 *   microphones
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_microphone_get_threshold_shift (LrgAirMicrophone *self);

G_END_DECLS
