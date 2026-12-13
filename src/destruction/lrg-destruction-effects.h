/* lrg-destruction-effects.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructionEffects: the default feedback for destruction. Attached
 * to an #LrgDestructionWorld it turns every damage, break, blast and
 * collapse into effect requests (dust, shards, crack and scorch decals,
 * sounds, camera shake) chosen from the material, and performs them with
 * whatever sinks it was given: particle systems, a screen shake, the
 * synthesized foley sounds and a ring of decals. Every request goes
 * through the #LrgDestructionEffects::effect signal, so a game can
 * replace or extend any of it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-destruction-types.h"
#include "lrg-destruction-material.h"
#include "lrg-destruction-world.h"
#include "../audio/lrg-foley.h"
#include "../graphics/lrg-decal.h"
#include "../particles/lrg-particle-system.h"
#include "../postprocess/effects/lrg-screen-shake.h"

G_BEGIN_DECLS

/**
 * LrgDestructionEffect:
 * @kind: what to show or play
 * @position: where, in world space
 * @normal: the surface normal there (decals face along it)
 * @intensity: how strong, 0 .. 1 (particle count, loudness, trauma)
 * @size: how big in m (dust cloud or decal radius)
 * @color: RGBA: dust colour for dust, debris colour for shards and
 *   decals
 * @sound: the foley clip for %LRG_DESTRUCTION_EFFECT_SOUND
 *
 * One effect request, a plain boxed struct passed to
 * #LrgDestructionEffects::effect.
 *
 * Since: 0.16
 */
typedef struct
{
	LrgDestructionEffectKind kind;
	gdouble                  position[3];
	gdouble                  normal[3];
	gdouble                  intensity;
	gdouble                  size;
	guint8                   color[4];
	LrgFoleyKind             sound;
} LrgDestructionEffect;

#define LRG_TYPE_DESTRUCTION_EFFECT (lrg_destruction_effect_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_destruction_effect_get_type (void) G_GNUC_CONST;

/**
 * lrg_destruction_effect_copy:
 * @self: a request
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionEffect *
lrg_destruction_effect_copy (const LrgDestructionEffect *self);

/**
 * lrg_destruction_effect_free:
 * @self: (nullable): a request
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_effect_free (LrgDestructionEffect *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgDestructionEffect, lrg_destruction_effect_free)

/**
 * lrg_destruction_sound_for:
 * @sound: a material's sound family
 * @breaking: %TRUE for the break sound, %FALSE for the hit sound
 *
 * The foley clip a material family makes.
 *
 * Returns: the clip (stone for %LRG_DESTRUCTION_SOUND_NONE)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgFoleyKind
lrg_destruction_sound_for (LrgDestructionSound sound,
                           gboolean            breaking);

#define LRG_TYPE_DESTRUCTION_EFFECTS (lrg_destruction_effects_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDestructionEffects, lrg_destruction_effects, LRG, DESTRUCTION_EFFECTS, GObject)

/**
 * lrg_destruction_effects_new:
 *
 * Creates an effects handler with no sinks, sound on at volume 1, room
 * for 64 decals and sounds audible to 60 m.
 *
 * Returns: (transfer full): a new #LrgDestructionEffects
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionEffects *
lrg_destruction_effects_new (void);

/**
 * lrg_destruction_effects_attach:
 * @self: an #LrgDestructionEffects
 * @world: the world to listen to
 *
 * Listens to @world's damage, event, state and debris signals (and
 * stops listening to a previous world).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_effects_attach (LrgDestructionEffects *self,
                                LrgDestructionWorld   *world);

/**
 * lrg_destruction_effects_detach:
 * @self: an #LrgDestructionEffects
 *
 * Stops listening to the attached world.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_effects_detach (LrgDestructionEffects *self);

/**
 * lrg_destruction_effects_get_world:
 * @self: an #LrgDestructionEffects
 *
 * Returns: (transfer none) (nullable): the attached world
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionWorld *
lrg_destruction_effects_get_world (LrgDestructionEffects *self);

/**
 * lrg_destruction_effects_set_dust_particles:
 * @self: an #LrgDestructionEffects
 * @particles: (nullable): the system dust puffs are emitted from (its
 *   first emitter's colours are set per puff)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_effects_set_dust_particles (LrgDestructionEffects *self,
                                            LrgParticleSystem     *particles);

/**
 * lrg_destruction_effects_set_shard_particles:
 * @self: an #LrgDestructionEffects
 * @particles: (nullable): the system shards are emitted from
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_effects_set_shard_particles (LrgDestructionEffects *self,
                                             LrgParticleSystem     *particles);

/**
 * lrg_destruction_effects_set_screen_shake:
 * @self: an #LrgDestructionEffects
 * @shake: (nullable): the shake blasts and collapses add trauma to
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_effects_set_screen_shake (LrgDestructionEffects *self,
                                          LrgScreenShake        *shake);

/**
 * lrg_destruction_effects_set_decal_set:
 * @self: an #LrgDestructionEffects
 * @decals: (nullable): a decal set to keep the crack and scorch decals
 *   in, so the game's decal pass draws them; %NULL to keep them only in
 *   the handler
 *
 * Decals already made move to the new set.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_effects_set_decal_set (LrgDestructionEffects *self,
                                       LrgDecalSet           *decals);

/**
 * lrg_destruction_effects_set_listener:
 * @self: an #LrgDestructionEffects
 * @position: (array fixed-size=3) (nullable): the listener (camera), or
 *   %NULL to hear everything at full volume
 *
 * Sounds and shake fall off with distance from the listener.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_effects_set_listener (LrgDestructionEffects *self,
                                      const gdouble         *position);

/**
 * lrg_destruction_effects_preload_sounds:
 * @self: an #LrgDestructionEffects
 *
 * Starts synthesizing every destruction clip (all variants) on a worker
 * thread and returns at once. Synthesis takes a few milliseconds per
 * clip, so call this while a level loads: a clip that is played before
 * its turn is synthesized on the spot, which costs that frame the time. Calling
 * it again while it runs, or after it finished, does nothing; disposing
 * the handler stops it after the clip in progress.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_effects_preload_sounds (LrgDestructionEffects *self);

/**
 * lrg_destruction_effects_get_sounds_ready:
 * @self: an #LrgDestructionEffects
 *
 * Returns: %TRUE once every clip the handler can play is synthesized
 *   (a loading screen can wait for it)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_effects_get_sounds_ready (LrgDestructionEffects *self);

/**
 * lrg_destruction_effects_request:
 * @self: an #LrgDestructionEffects
 * @effect: the request
 *
 * Emits #LrgDestructionEffects::effect for @effect (and so, unless a
 * handler stops the emission, performs it). Destructibles with effects
 * of their own (a voxel world's falling sand) call this.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_effects_request (LrgDestructionEffects      *self,
                                 const LrgDestructionEffect *effect);

/**
 * lrg_destruction_effects_get_count:
 * @self: an #LrgDestructionEffects
 * @kind: an effect kind
 *
 * Returns: how many effects of @kind were requested since creation or
 *   the last lrg_destruction_effects_clear()
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_destruction_effects_get_count (LrgDestructionEffects    *self,
                                   LrgDestructionEffectKind  kind);

/**
 * lrg_destruction_effects_get_decal_count:
 * @self: an #LrgDestructionEffects
 *
 * Returns: the number of live crack and scorch decals
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_destruction_effects_get_decal_count (LrgDestructionEffects *self);

/**
 * lrg_destruction_effects_get_decal:
 * @self: an #LrgDestructionEffects
 * @index: below lrg_destruction_effects_get_decal_count(), oldest first
 *
 * Returns: (transfer none) (nullable): the decal, to draw with the
 *   game's decal pass
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDecal *
lrg_destruction_effects_get_decal (LrgDestructionEffects *self,
                                   guint                  index);

/**
 * lrg_destruction_effects_clear:
 * @self: an #LrgDestructionEffects
 *
 * Removes every decal and resets the counters (a level restart).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_effects_clear (LrgDestructionEffects *self);

G_END_DECLS
