/* lrg-registry.c
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Type registry implementation.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_CORE

#include "lrg-registry.h"
#include "../lrg-log.h"

#include "../ecs/lrg-game-object.h"
#include "../ecs/lrg-world.h"
#include "../ecs/components/lrg-transform-component.h"
#include "../ecs/components/lrg-sprite-component.h"
#include "../ecs/components/lrg-collider-component.h"
#include "../ecs/components/lrg-animator-component.h"
#include "../scene/lrg-scene.h"
#include "../scene/lrg-scene-entity.h"
#include "../scene/lrg-scene-object.h"
#include "../world3d/lrg-level3d.h"
#include "../physics/lrg-physics-world.h"
#include "../physics/lrg-rigid-body.h"
#include "../physics/lrg-character-controller.h"
#include "../physics/lrg-wall-set.h"
#include "../physics/lrg-collision-mesh.h"
#include "../physics/lrg-rope.h"
#include "../trigger2d/lrg-trigger-rect.h"
#include "../trigger2d/lrg-trigger-circle.h"
#include "../trigger2d/lrg-trigger-polygon.h"
#include "../trigger2d/lrg-trigger-manager.h"
#include "../lighting/lrg-point-light2d.h"
#include "../lighting/lrg-spot-light2d.h"
#include "../lighting/lrg-directional-light2d.h"
#include "../graphics/lrg-light-set.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-skinned-model-component.h"
#include "../world3d/components/lrg-animator-component3d.h"
#include "../world3d/components/lrg-light-component.h"
#include "../world3d/components/lrg-camera-component.h"
#include "../world3d/components/lrg-audio-source-component.h"
#include "../world3d/components/lrg-audio-listener-component.h"
#include "../world3d/components/lrg-vr-head-component.h"
#include "../audio/lrg-low-pass.h"
#include "../audio/lrg-high-pass.h"
#include "../audio/lrg-echo.h"
#include "../audio/lrg-reverb.h"
#include "../audio/lrg-chorus.h"
#include "../audio/lrg-pitch-shift.h"
#include "../world3d/components/lrg-billboard-component.h"
#include "../world3d/components/lrg-tilemap-component.h"
#include "../world3d/components/lrg-spawn-component.h"
#include "../world3d/components/lrg-trigger-component.h"
#include "../world3d/components/lrg-decal-component.h"
#include "../world3d/components/lrg-lod-component.h"
#include "../world3d/components/lrg-reflection-probe-component.h"
#include "../world3d/components/lrg-sequence-component.h"
#include "../cinematic/lrg-physical-camera.h"
#include "../cinematic/lrg-camera-rigs.h"
#include "../cinematic/lrg-cutscene-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-joint-component.h"
#include "../world3d/components/lrg-cloth-component.h"
#include "../world3d/components/lrg-destructible-component.h"
#include "../world3d/components/lrg-destructible-mesh-component.h"
#include "../world3d/components/lrg-deformable-component.h"
#include "../person/lrg-living-component.h"
#include "../person/lrg-flesh-component.h"
#include "../person/lrg-headwear-component.h"
#include "../person/lrg-person-component.h"
#include "../world3d/components/lrg-sculpt-component.h"
#include "../air/lrg-air-surface-component.h"
#include "../substance/lrg-substance-parts.h"
#include "../air/lrg-air-component.h"
#include "../air/lrg-air-sound-component.h"
#include "../air/lrg-shot-profile.h"
#include "../air/lrg-contact-sounds.h"
#include "../air/lrg-air-gun-component.h"
#include "../air/lrg-air-charge-component.h"
#include "../air/lrg-air-flow-component.h"
#include "../air/lrg-air-follow.h"
#include "../air/lrg-air-smoke-component.h"
#include "../air/lrg-air-pane-component.h"
#include "../substance/lrg-failure-component.h"
#include "../substance/lrg-failure-level-component.h"
#include "../substance/lrg-wound-component.h"
#include "../substance/lrg-wound-settings-private.h"
#include "../air/lrg-air-devices.h"
#include "../liquid/lrg-liquid-component.h"
#include "../liquid/lrg-liquid-renderer.h"
#include "../liquid/lrg-liquid-bubbles-component.h"
#include "../substance/lrg-surface-drops-component.h"
#include "../substance/lrg-gelatin-component.h"
#include "../bond/lrg-bond-component.h"
#include "../electric/lrg-shock-component.h"
#include "../electric/lrg-control-component.h"
#include "../electric/lrg-appliance-component.h"
#include "../automotive/lrg-motor-vehicle-component.h"
#include "../automotive/lrg-coupling-component.h"
#include "../automotive/lrg-drive-line-component.h"
#include "../automotive/lrg-machine-operator-component.h"
#include "../automotive/lrg-motor-driver-component.h"
#include "../automotive/lrg-tow-anchor-component.h"
#include "../automotive/lrg-tow-line-component.h"
#include "../automotive/lrg-vehicle-winch-component.h"
#include "../ground/lrg-ground-component.h"
#include "../ground/lrg-ground-tool-component.h"
#include "../automotive/lrg-track-drive-component.h"
#include "../automotive/lrg-machine-parts-component.h"
#include "../machine/lrg-hydraulics-component.h"
#include "../automotive/lrg-gauge-component.h"
#include "../automotive/lrg-vehicle-sound-component.h"
#include "../automotive/lrg-car-lamp-component.h"
#include "../automotive/lrg-machine-sound-component.h"
#include "../automotive/lrg-car-glass-component.h"
#include "../automotive/lrg-tire-marks-component.h"
#include "../automotive/lrg-car-exhaust-component.h"
#include "../automotive/lrg-car-leaks-component.h"
#include "../automotive/lrg-brake-glow-component.h"
#include "../automotive/lrg-tire-smoke-component.h"
#include "../machine/lrg-machine-component.h"
#include "../machine/lrg-machine-parts.h"
#include "../machine/lrg-motor-component.h"
#include "../electric/lrg-electric-component.h"
#include "../life/lrg-creature-component.h"
#include "../life/lrg-door-component.h"
#include "../life/lrg-place-component.h"
#include "../life/lrg-region-component.h"
#include "../life/lrg-gait-component.h"
#include "../foot/lrg-walker-component.h"
#include "../firearm/lrg-firearm-component.h"
#include "../firearm/lrg-shooter-component.h"
#include "../flame/lrg-flame-component.h"
#include "../flame/lrg-shimmer-component.h"
#include "../flame/lrg-wisp-component.h"
#include "../explosive/lrg-smoke-component.h"
#include "../explosive/lrg-grenade-component.h"
#include "../explosive/lrg-blowout-component.h"
#include "../explosive/lrg-sprayer-component.h"
#include "../fight/lrg-fighter-component.h"
#include "../life/lrg-life-component.h"
#include "../depth/lrg-hull-component.h"
#include "../depth/lrg-hull-mount-component.h"
#include "../substance/lrg-change-component.h"
#include "../substance/lrg-heap-component.h"
#include "../substance/lrg-fastening-component.h"
#include "../substance/lrg-driven-component.h"
#include "../soft/lrg-cushion-component.h"
#include "../soft/lrg-inflatable-component.h"
#include "../soft/lrg-rod-component.h"
#include "../soft/lrg-rope-component.h"
#include "../soft/lrg-soft-body-component.h"
#include "../soft/lrg-spring-component.h"
#include "../substance/lrg-strap-component.h"
#include "../depth/lrg-sea-column-component.h"
#include "../depth/lrg-ship-component.h"
#include "../substance/lrg-ageing-component.h"
#include "../destruction/lrg-fire-component.h"
#include "../substance/lrg-ageing-settings-private.h"
#include "../ocean/lrg-ocean-component.h"
#include "../ocean/lrg-swimmer-component.h"
#include "../ocean/lrg-raft-component.h"
#include "../substance/lrg-weight-component.h"
#include "../substance/lrg-weight-settings.h"
#include "../substance/lrg-pusher-component.h"
#include "../substance/lrg-shelf-component.h"
#include "../vehicle/lrg-vehicle-component.h"
#include "../world3d/components/lrg-ragdoll-component.h"
#include "../substance/lrg-condition-component.h"
#include "../world3d/components/lrg-lamp-component.h"
#include "../groom/lrg-groom-component.h"
#include "../groom/lrg-coat-water-component.h"
#include "../landscape/lrg-landscape-component.h"
#include "../world3d/components/lrg-destructible-terrain-component.h"
#include "../world3d/components/lrg-ai-component.h"
#include "../tilemap/lrg-rule-tile.h"
#include "../lighting/lrg-shadow-caster.h"
#include "../atlas/lrg-sprite-animation.h"
#include "../ecs/components/lrg-skeleton2d-component.h"
#include "../particles/lrg-particle-system.h"
#include "../particles/lrg-particle-emitter.h"
#include "../particles/lrg-particle-force.h"
#include "../weather/lrg-weather.h"
#include "../weather/lrg-rain.h"
#include "../weather/lrg-snow.h"
#include "../weather/lrg-fog.h"
#include "../weather/lrg-lightning.h"
#include "../weather/lrg-day-night-cycle.h"
#include "../shapes/lrg-rectangle2d.h"
#include "../shapes/lrg-circle2d.h"
#include "../shapes/lrg-text2d.h"
#include "../shapes/lrg-cube3d.h"
#include "../shapes/lrg-sphere3d.h"
#include "../shapes/lrg-plane3d.h"
#include "../shapes/lrg-cylinder3d.h"
#include "../shapes/lrg-cone3d.h"
#include "../shapes/lrg-torus3d.h"
#include "../shapes/lrg-icosphere3d.h"
#include "../shapes/lrg-circle3d.h"
#include "../shapes/lrg-line3d.h"
#include "../shapes/lrg-grid3d.h"
#include "../inventory/lrg-item-def.h"
#include "../inventory/lrg-inventory.h"
#include "../inventory/lrg-equipment.h"
#include "../quest/lrg-quest-def.h"
#include "../dialog/lrg-dialog-tree.h"
#include "../dialog/lrg-dialog-node.h"
#include "../ai/lrg-behavior-tree.h"
#include "../ai/lrg-blackboard.h"
#include "../ai/lrg-bt-composite.h"
#include "../ai/lrg-bt-decorator.h"
#include "../ai/lrg-bt-leaf.h"
#include "../graphics/lrg-terrain-asset.h"
#include "../graphics/lrg-terrain-brush.h"
#include "../graphics/lrg-foliage.h"
#include "../graphics/lrg-water-body.h"
#include "../world3d/components/lrg-terrain-component.h"
#include "../world3d/components/lrg-foliage-component.h"
#include "../world3d/components/lrg-water-component.h"
#include "../world3d/components/lrg-particle-component.h"
#include "../particles/lrg-particle-asset.h"
#include "../core/lrg-color-gradient.h"
#include "../particles/lrg-gpu-particles.h"
#include "../weather/lrg-weather-asset.h"
#include "../world3d/components/lrg-nav-agent-component.h"

#include <stdarg.h>
#include <string.h>

struct _LrgRegistry
{
    GObject     parent_instance;

    /* Hash table mapping string names to GTypes */
    GHashTable *name_to_type;
};

G_DEFINE_TYPE (LrgRegistry, lrg_registry, G_TYPE_OBJECT)

/* ==========================================================================
 * GObject Implementation
 * ========================================================================== */

static void
lrg_registry_finalize (GObject *object)
{
    LrgRegistry *self = LRG_REGISTRY (object);

    g_clear_pointer (&self->name_to_type, g_hash_table_unref);

    G_OBJECT_CLASS (lrg_registry_parent_class)->finalize (object);
}

static void
lrg_registry_class_init (LrgRegistryClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);

    object_class->finalize = lrg_registry_finalize;
}

static void
lrg_registry_init (LrgRegistry *self)
{
    /* Create hash table with string keys (copied) and GType values */
    self->name_to_type = g_hash_table_new_full (g_str_hash,
                                                g_str_equal,
                                                g_free,
                                                NULL);
}

/* ==========================================================================
 * Public API - Construction
 * ========================================================================== */

/*
 * lrg_registry_new:
 *
 * Creates a new type registry.
 *
 * Returns: (transfer full): A new #LrgRegistry
 */
LrgRegistry *
lrg_registry_new (void)
{
    return g_object_new (LRG_TYPE_REGISTRY, NULL);
}

/* ==========================================================================
 * Public API - Type Registration
 * ========================================================================== */

/*
 * lrg_registry_register:
 * @self: an #LrgRegistry
 * @name: the string name to register (e.g., "player", "enemy")
 * @type: the #GType to associate with the name
 *
 * Registers a GType with a string name for data-driven instantiation.
 */
void
lrg_registry_register (LrgRegistry *self,
                       const gchar *name,
                       GType        type)
{
    gchar *name_copy;
    GType  old_type;

    g_return_if_fail (LRG_IS_REGISTRY (self));
    g_return_if_fail (name != NULL && name[0] != '\0');
    g_return_if_fail (type != G_TYPE_INVALID);

    /* Copy before replacing: name may be borrowed from this registry. */
    name_copy = g_strdup (name);
    old_type = lrg_registry_lookup (self, name);
    if (old_type != G_TYPE_INVALID)
        lrg_debug (LRG_LOG_DOMAIN_CORE, "Overwriting registry entry '%s'", name);

    g_hash_table_replace (self->name_to_type, name_copy, GSIZE_TO_POINTER (type));
    lrg_debug (LRG_LOG_DOMAIN_CORE, "Registered type '%s' as '%s'",
               g_type_name (type), name_copy);
}

/*
 * lrg_registry_unregister:
 * @self: an #LrgRegistry
 * @name: the string name to unregister
 *
 * Removes a type registration from the registry.
 *
 * Returns: %TRUE if the name was registered and removed
 */
gboolean
lrg_registry_unregister (LrgRegistry *self,
                         const gchar *name)
{
    GType type;

    g_return_val_if_fail (LRG_IS_REGISTRY (self), FALSE);
    g_return_val_if_fail (name != NULL, FALSE);

    /* Check whether the name exists before removing it. */
    type = GPOINTER_TO_SIZE (g_hash_table_lookup (self->name_to_type, name));
    if (type == G_TYPE_INVALID)
    {
        return FALSE;
    }

    /* Log before removing: name may point into the table. */
    lrg_debug (LRG_LOG_DOMAIN_CORE, "Unregistered type '%s'", name);
    g_hash_table_remove (self->name_to_type, name);

    return TRUE;
}

/*
 * lrg_registry_is_registered:
 * @self: an #LrgRegistry
 * @name: the string name to check
 *
 * Checks if a name is registered in the registry.
 *
 * Returns: %TRUE if the name is registered
 */
gboolean
lrg_registry_is_registered (LrgRegistry *self,
                            const gchar *name)
{
    g_return_val_if_fail (LRG_IS_REGISTRY (self), FALSE);
    g_return_val_if_fail (name != NULL, FALSE);

    return g_hash_table_contains (self->name_to_type, name);
}

/* ==========================================================================
 * Public API - Type Lookup
 * ========================================================================== */

/*
 * lrg_registry_lookup:
 * @self: an #LrgRegistry
 * @name: the string name to look up
 *
 * Looks up a GType by its registered string name.
 *
 * Returns: The registered #GType, or %G_TYPE_INVALID if not found
 */
GType
lrg_registry_lookup (LrgRegistry *self,
                     const gchar *name)
{
    g_return_val_if_fail (LRG_IS_REGISTRY (self), G_TYPE_INVALID);
    g_return_val_if_fail (name != NULL, G_TYPE_INVALID);

    return GPOINTER_TO_SIZE (g_hash_table_lookup (self->name_to_type, name));
}

/*
 * lrg_registry_lookup_name:
 * @self: an #LrgRegistry
 * @type: the #GType to look up
 *
 * Looks up the lexicographically smallest registered name for a GType.
 * The borrowed name remains valid until that registration is mutated or
 * the registry is cleared or destroyed.
 *
 * Returns: (nullable) (transfer none): The registered name, or %NULL
 */
const gchar *
lrg_registry_lookup_name (LrgRegistry *self,
                          GType        type)
{
    GHashTableIter iter;
    gpointer key;
    gpointer value;
    const gchar *name = NULL;

    g_return_val_if_fail (LRG_IS_REGISTRY (self), NULL);
    g_return_val_if_fail (type != G_TYPE_INVALID, NULL);

    /* One owning table avoids stale pointers when aliases are replaced. */
    g_hash_table_iter_init (&iter, self->name_to_type);
    while (g_hash_table_iter_next (&iter, &key, &value))
    {
        if (GPOINTER_TO_SIZE (value) == type &&
            (name == NULL || strcmp (key, name) < 0))
            name = key;
    }
    return name;
}

/* ==========================================================================
 * Public API - Object Creation
 * ========================================================================== */

/*
 * lrg_registry_create:
 * @self: an #LrgRegistry
 * @name: the registered type name
 * @first_property_name: (nullable): name of first property to set
 * @...: value of first property, then additional name/value pairs, NULL-terminated
 *
 * Creates a new object of the type registered under @name.
 *
 * Returns: (transfer full) (nullable): A new #GObject instance, or %NULL
 */
GObject *
lrg_registry_create (LrgRegistry *self,
                     const gchar *name,
                     const gchar *first_property_name,
                     ...)
{
    GType    type;
    GObject *object;
    va_list  args;

    g_return_val_if_fail (LRG_IS_REGISTRY (self), NULL);
    g_return_val_if_fail (name != NULL, NULL);

    type = lrg_registry_lookup (self, name);
    if (type == G_TYPE_INVALID)
    {
        lrg_warning (LRG_LOG_DOMAIN_CORE,
                     "Cannot create object: type '%s' not registered",
                     name);
        return NULL;
    }

    /* Use g_object_new_valist for varargs construction */
    va_start (args, first_property_name);
    object = g_object_new_valist (type, first_property_name, args);
    va_end (args);

    return object;
}

/*
 * lrg_registry_create_with_properties:
 * @self: an #LrgRegistry
 * @name: the registered type name
 * @n_properties: number of properties
 * @names: (array length=n_properties): property names
 * @values: (array length=n_properties): property values
 *
 * Creates a new object with the specified properties.
 *
 * Returns: (transfer full) (nullable): A new #GObject instance, or %NULL
 */
GObject *
lrg_registry_create_with_properties (LrgRegistry  *self,
                                     const gchar  *name,
                                     guint         n_properties,
                                     const gchar **names,
                                     const GValue *values)
{
    GType type;

    g_return_val_if_fail (LRG_IS_REGISTRY (self), NULL);
    g_return_val_if_fail (name != NULL, NULL);

    type = lrg_registry_lookup (self, name);
    if (type == G_TYPE_INVALID)
    {
        lrg_warning (LRG_LOG_DOMAIN_CORE,
                     "Cannot create object: type '%s' not registered",
                     name);
        return NULL;
    }

    return g_object_new_with_properties (type, n_properties, names, values);
}

/* ==========================================================================
 * Public API - Enumeration
 * ========================================================================== */

/*
 * lrg_registry_get_names:
 * @self: an #LrgRegistry
 *
 * Gets all registered type names.
 *
 * Returns: (transfer container) (element-type utf8): A list of registered names
 */
GList *
lrg_registry_get_names (LrgRegistry *self)
{
    g_return_val_if_fail (LRG_IS_REGISTRY (self), NULL);

    return g_hash_table_get_keys (self->name_to_type);
}

/*
 * lrg_registry_get_count:
 * @self: an #LrgRegistry
 *
 * Gets the number of registered types.
 *
 * Returns: The number of registered types
 */
guint
lrg_registry_get_count (LrgRegistry *self)
{
    g_return_val_if_fail (LRG_IS_REGISTRY (self), 0);

    return g_hash_table_size (self->name_to_type);
}

/*
 * lrg_registry_foreach:
 * @self: an #LrgRegistry
 * @func: (scope call): the function to call for each entry
 * @user_data: (closure): user data to pass to @func
 *
 * Calls @func for each registered type in the registry.
 */
void
lrg_registry_foreach (LrgRegistry            *self,
                      LrgRegistryForeachFunc  func,
                      gpointer                user_data)
{
    GHashTableIter iter;
    gpointer       key;
    gpointer       value;

    g_return_if_fail (LRG_IS_REGISTRY (self));
    g_return_if_fail (func != NULL);

    g_hash_table_iter_init (&iter, self->name_to_type);
    while (g_hash_table_iter_next (&iter, &key, &value))
    {
        func ((const gchar *)key,
              GPOINTER_TO_SIZE (value),
              user_data);
    }
}

/* ==========================================================================
 * Public API - Bulk Operations
 * ========================================================================== */

/*
 * LrgRegistryBuiltin:
 *
 * One row of the built-in catalog: the data-file name and a function
 * returning its #GType. Storing the get_type function (rather than the
 * GType itself) keeps the table a static constant and defers type
 * registration until the catalog is actually installed.
 */
typedef struct
{
    const gchar *name;
    GType      (*get_type) (void);
} LrgRegistryBuiltin;

/*
 * builtin_catalog:
 *
 * The engine's concrete, headlessly constructible public types, keyed by
 * the kebab-case names YAML definitions and MCP spawning use. Names follow
 * the type's C prefix without "lrg_"; ECS components drop the "-component"
 * suffix ("transform", not "transform-component"). Abstract bases, device
 * resources (windows, textures, audio devices) and singletons are left out,
 * as is LrgScriptComponent: scripts attach through script bindings, and a
 * bare script component would only clutter the editor's component list.
 * Keep docs/modules/core/registry.org in sync when adding rows.
 */
static const LrgRegistryBuiltin builtin_catalog[] = {
    /* ECS: objects, worlds and components */
    { "game-object",               lrg_game_object_get_type },
    { "world",                     lrg_world_get_type },
    { "transform",                 lrg_transform_component_get_type },
    { "sprite",                    lrg_sprite_component_get_type },
    { "collider",                  lrg_collider_component_get_type },
    { "animator",                  lrg_animator_component_get_type },

    /* 3D (LrgWorld3D) components: same suffix rule as the ECS ones */
    { "mesh-renderer",             lrg_mesh_renderer_component_get_type },
    { "skinned-model",             lrg_skinned_model_component_get_type },
    { "animator3d",                lrg_animator_component3d_get_type },
    { "light",                     lrg_light_component_get_type },
    { "camera",                    lrg_camera_component_get_type },
    { "audio-source",              lrg_audio_source_component_get_type },
    { "audio-listener",            lrg_audio_listener_component_get_type },
    { "vr-head",                   lrg_vr_head_component_get_type },
    { "low-pass",                   lrg_low_pass_get_type },
    { "high-pass",                  lrg_high_pass_get_type },
    { "echo",                       lrg_echo_get_type },
    { "reverb",                     lrg_reverb_get_type },
    { "chorus",                     lrg_chorus_get_type },
    { "pitch-shift",                lrg_pitch_shift_get_type },
    { "billboard",                 lrg_billboard_component_get_type },
    { "tilemap",                   lrg_tilemap_component_get_type },
    { "spawn",                     lrg_spawn_component_get_type },
    { "trigger",                   lrg_trigger_component_get_type },
    { "decal",                     lrg_decal_component_get_type },
    { "lod",                       lrg_lod_component_get_type },
    { "reflection-probe",          lrg_reflection_probe_component_get_type },
    { "sequence",                  lrg_sequence_component_get_type },
    { "physical-camera",           lrg_physical_camera_get_type },
    { "dolly-rig",                 lrg_dolly_rig_get_type },
    { "crane-rig",                 lrg_crane_rig_get_type },
    { "orbit-rig",                 lrg_orbit_rig_get_type },
    { "framing-rig",               lrg_framing_rig_get_type },
    { "focus-rig",                 lrg_focus_rig_get_type },
    { "dolly-zoom-rig",            lrg_dolly_zoom_rig_get_type },
    { "handheld-rig",              lrg_handheld_rig_get_type },
    { "cutscene",                  lrg_cutscene_component_get_type },
    /* physics components (0.9.0 M5): "3d" because the 2D names are taken */
    { "rigid-body3d",              lrg_rigid_body_component_get_type },
    { "collider3d",                lrg_collider_component3d_get_type },
    { "joint3d",                   lrg_joint_component_get_type },
    { "cloth3d",                   lrg_cloth_component_get_type },
    { "destructible3d",            lrg_destructible_component_get_type },
    { "destructible-mesh3d",       lrg_destructible_mesh_component_get_type },
    { "deformable3d",              lrg_deformable_component_get_type },
    { "sculpt3d",                  lrg_sculpt_component_get_type },
    { "groom3d",                   lrg_groom_component_get_type },
    { "coat-water3d",              lrg_coat_water_component_get_type },
    { "material-parts3d",          lrg_substance_parts_component_get_type },
    { "air-surface3d",             lrg_air_surface_component_get_type },
    { "air3d",                     lrg_air_component_get_type },
    { "air-sound3d",               lrg_air_sound_component_get_type },
    { "shot-profile",              lrg_shot_profile_get_type },
    { "air-contacts3d",            lrg_air_contacts_component_get_type },
    { "air-gun3d",                 lrg_air_gun_component_get_type },
    { "air-charge3d",              lrg_air_charge_component_get_type },
    { "air-flow3d",                lrg_air_flow_component_get_type },
    { "air-follow3d",              lrg_air_follow_component_get_type },
    { "air-smoke3d",               lrg_air_smoke_component_get_type },
    { "air-pane3d",                lrg_air_pane_component_get_type },
    { "failure-panel3d",           lrg_failure_component_get_type },
    { "failure3d",                 lrg_failure_level_component_get_type },
    { "wound3d",                   lrg_wound_component_get_type },
    { "wounds3d",                  lrg_wound_level_component_get_type },
    { "air-vent3d",                lrg_air_vent_component_get_type },
    { "air-tank3d",                lrg_air_tank_component_get_type },
    { "air-source3d",              lrg_air_source_component_get_type },
    { "liquid3d",                  lrg_liquid_component_get_type },
    { "liquid-source3d",           lrg_liquid_source_component_get_type },
    { "liquid-particles3d",        lrg_liquid_particles_component_get_type },
    { "surface-drops3d",           lrg_surface_drops_component_get_type },
    { "gelatin3d",                 lrg_gelatin_component_get_type },
    { "liquid-bubbles3d",          lrg_liquid_bubbles_component_get_type },
    { "bond3d",                    lrg_bond_component_get_type },
    { "vessel3d",                  lrg_vessel_component_get_type },
    { "pipe3d",                    lrg_pipe_component_get_type },
    { "hatch3d",                   lrg_hatch_component_get_type },
    { "dew3d",                     lrg_dew_component_get_type },
    { "bond-source3d",             lrg_bond_source_component_get_type },
    { "electric3d",                lrg_electric_component_get_type },
    { "life3d",                    lrg_life_component_get_type },
    { "creature3d",                lrg_creature_component_get_type },
    { "place3d",                   lrg_place_component_get_type },
    { "region3d",                  lrg_region_component_get_type },
    { "gait3d",                    lrg_gait_component_get_type },
    { "walker3d",                  lrg_walker_component_get_type },
    { "firearm3d",                 lrg_firearm_component_get_type },
    { "flame3d",                   lrg_flame_component_get_type },
    { "shimmer3d",                 lrg_shimmer_component_get_type },
    { "wisp3d",                    lrg_wisp_component_get_type },
    { "smoke3d",                   lrg_smoke_component_get_type },
    { "grenade3d",                 lrg_grenade_component_get_type },
    { "blowout3d",                 lrg_blowout_component_get_type },
    { "sprayer3d",                 lrg_sprayer_component_get_type },
    { "fighter3d",                 lrg_fighter_component_get_type },
    { "shooter3d",                 lrg_shooter_component_get_type },
    { "door3d",                    lrg_door_component_get_type },
    { "power-source3d",            lrg_power_source_component_get_type },
    { "battery3d",                 lrg_battery_component_get_type },
    { "switch3d",                  lrg_switch_component_get_type },
    { "breaker3d",                 lrg_breaker_component_get_type },
    { "socket3d",                  lrg_socket_component_get_type },
    { "transformer3d",             lrg_transformer_component_get_type },
    { "circuit3d",                 lrg_circuit_component_get_type },
    { "wire3d",                    lrg_wire_component_get_type },
    { "shock3d",                   lrg_shock_component_get_type },
    { "control3d",                 lrg_control_component_get_type },
    { "sensor3d",                  lrg_sensor_component_get_type },
    { "appliance3d",               lrg_appliance_component_get_type },
    { "motor-vehicle3d",           lrg_motor_vehicle_component_get_type },
    { "drive-surface3d",           lrg_drive_surface_component_get_type },
    { "tow-anchor3d",              lrg_tow_anchor_component_get_type },
    { "tow-line3d",                lrg_tow_line_component_get_type },
    { "vehicle-winch3d",           lrg_vehicle_winch_component_get_type },
    { "coupling3d",                lrg_coupling_component_get_type },
    { "drive-line3d",              lrg_drive_line_component_get_type },
    { "motor-driver3d",            lrg_motor_driver_component_get_type },
    { "machine-operator3d",        lrg_machine_operator_component_get_type },
    { "ground3d",                  lrg_ground_component_get_type },
    { "ground-patch3d",            lrg_ground_patch_component_get_type },
    { "ground-tool3d",             lrg_ground_tool_component_get_type },
    { "track-drive3d",             lrg_track_drive_component_get_type },
    { "gauge3d",                   lrg_gauge_component_get_type },
    { "machine-parts3d",           lrg_machine_parts_component_get_type },
    { "hydraulics3d",              lrg_hydraulics_component_get_type },
    { "cylinder3d",                lrg_cylinder_component_get_type },
    { "vehicle-sound3d",           lrg_vehicle_sound_component_get_type },
    { "car-lamp3d",                lrg_car_lamp_component_get_type },
    { "machine-sound3d",           lrg_machine_sound_component_get_type },
    { "car-glass3d",               lrg_car_glass_component_get_type },
    { "tire-marks3d",              lrg_tire_marks_component_get_type },
    { "car-leaks3d",               lrg_car_leaks_component_get_type },
    { "brake-glow3d",              lrg_brake_glow_component_get_type },
    { "tire-smoke3d",              lrg_tire_smoke_component_get_type },
    { "car-exhaust3d",             lrg_car_exhaust_component_get_type },
    { "machine3d",                 lrg_machine_component_get_type },
    { "shaft3d",                   lrg_shaft_component_get_type },
    { "gearbox3d",                 lrg_gearbox_component_get_type },
    { "winch3d",                   lrg_winch_component_get_type },
    { "motor3d",                   lrg_motor_component_get_type },
    { "generator3d",               lrg_generator_component_get_type },
    { "sea-column3d",              lrg_sea_column_component_get_type },
    { "ageing3d",                  lrg_ageing_component_get_type },
    { "fire3d",                    lrg_fire_component_get_type },
    { "ship3d",                    lrg_ship_component_get_type },
    { "hull3d",                    lrg_hull_component_get_type },
    { "hull-room3d",               lrg_hull_room_component_get_type },
    { "hull-part3d",               lrg_hull_part_component_get_type },
    { "hull-mount3d",              lrg_hull_mount_component_get_type },
    { "fastening3d",               lrg_fastening_component_get_type },
    { "driven3d",                  lrg_driven_component_get_type },
    { "strap3d",                   lrg_strap_component_get_type },
    { "rod3d",                     lrg_rod_component_get_type },
    { "spring3d",                  lrg_spring_component_get_type },
    { "softbody3d",                lrg_soft_body_component_get_type },
    { "rope3d",                    lrg_rope_component_get_type },
    { "cushion3d",                 lrg_cushion_component_get_type },
    { "inflatable3d",              lrg_inflatable_component_get_type },
    { "heap3d",                    lrg_heap_component_get_type },
    { "change3d",                  lrg_change_component_get_type },
    { "ocean3d",                   lrg_ocean_component_get_type },
    { "swimmer3d",                 lrg_swimmer_component_get_type },
    { "raft3d",                    lrg_raft_component_get_type },
    { "raft-part3d",               lrg_raft_part_component_get_type },
    { "weight3d",                  lrg_weight_component_get_type },
    { "weight-settings3d",         lrg_weight_settings_get_type },
    { "pusher3d",                  lrg_pusher_component_get_type },
    { "shelf3d",                   lrg_shelf_component_get_type },
    { "ragdoll3d",                 lrg_ragdoll_component_get_type },
    { "vehicle3d",                 lrg_vehicle_component_get_type },
    { "condition-world3d",         lrg_condition_world_component_get_type },
    { "condition3d",               lrg_condition_component_get_type },
    { "lamp3d",                    lrg_lamp_component_get_type },
    { "person3d",                  lrg_person_component_get_type },
    { "living3d",                  lrg_living_component_get_type },
    { "flesh3d",                   lrg_flesh_component_get_type },
    { "headwear3d",                lrg_headwear_component_get_type },
    { "landscape3d",               lrg_landscape_component_get_type },
    { "destructible-terrain3d",    lrg_destructible_terrain_component_get_type },
    { "ai",                        lrg_ai_component_get_type },
    { "rule-tile",                  lrg_rule_tile_get_type },
    { "shadow-occluder2d",          lrg_shadow_occluder2d_get_type },
    { "sprite-animation",           lrg_sprite_animation_get_type },
    { "sprite-animation-player",    lrg_sprite_animation_player_get_type },
    { "terrain-asset",              lrg_terrain_asset_get_type },
    { "terrain-layer",              lrg_terrain_layer_get_type },
    { "terrain-brush",              lrg_terrain_brush_get_type },
    { "foliage",                    lrg_foliage_get_type },
    { "foliage-layer",              lrg_foliage_layer_get_type },
    { "water-body",                 lrg_water_body_get_type },
    { "terrain3d",                  lrg_terrain_component_get_type },
    { "foliage3d",                  lrg_foliage_component_get_type },
    { "water3d",                    lrg_water_component_get_type },
    { "particles",                  lrg_particle_component_get_type },
    { "particle-asset",             lrg_particle_asset_get_type },
    { "particle-asset-emitter",     lrg_particle_asset_emitter_get_type },
    { "particle-render-settings",   lrg_particle_render_settings_get_type },
    { "color-gradient",             lrg_color_gradient_get_type },
    { "gpu-particles",              lrg_gpu_particles_get_type },
    { "weather-wind",               lrg_weather_wind_get_type },
    { "weather-particles",          lrg_weather_particles_get_type },
    { "nav-agent",                  lrg_nav_agent_component_get_type },
    { "skeleton2d",                lrg_skeleton2d_component_get_type },

    /* Scenes and 3D levels */
    { "scene",                     lrg_scene_get_type },
    { "scene-entity",              lrg_scene_entity_get_type },
    { "scene-object",              lrg_scene_object_get_type },
    { "level3d",                   lrg_level3d_get_type },

    /* Physics */
    { "physics-world",             lrg_physics_world_get_type },
    { "rigid-body",                lrg_rigid_body_get_type },
    { "character-controller",      lrg_character_controller_get_type },
    { "wall-set",                  lrg_wall_set_get_type },
    { "collision-mesh",            lrg_collision_mesh_get_type },
    { "rope",                      lrg_rope_get_type },
    { "dynamics-world",            lrg_dynamics_world_get_type },

    /* 2D triggers */
    { "trigger-rect",              lrg_trigger_rect_get_type },
    { "trigger-circle",            lrg_trigger_circle_get_type },
    { "trigger-polygon",           lrg_trigger_polygon_get_type },
    { "trigger-manager",           lrg_trigger_manager_get_type },

    /* Lights */
    { "point-light2d",             lrg_point_light2d_get_type },
    { "spot-light2d",              lrg_spot_light2d_get_type },
    { "directional-light2d",       lrg_directional_light2d_get_type },
    { "light-set",                 lrg_light_set_get_type },

    /* Particles */
    { "particle-system",           lrg_particle_system_get_type },
    { "particle-emitter",          lrg_particle_emitter_get_type },
    { "particle-force-gravity",    lrg_particle_force_gravity_get_type },
    { "particle-force-wind",       lrg_particle_force_wind_get_type },
    { "particle-force-attractor",  lrg_particle_force_attractor_get_type },
    { "particle-force-turbulence", lrg_particle_force_turbulence_get_type },

    /* Weather */
    { "weather",                   lrg_weather_get_type },
    { "rain",                      lrg_rain_get_type },
    { "snow",                      lrg_snow_get_type },
    { "fog",                       lrg_fog_get_type },
    { "lightning",                 lrg_lightning_get_type },
    { "day-night-cycle",           lrg_day_night_cycle_get_type },

    /* Shapes */
    { "rectangle2d",               lrg_rectangle2d_get_type },
    { "circle2d",                  lrg_circle2d_get_type },
    { "text2d",                    lrg_text2d_get_type },
    { "cube3d",                    lrg_cube3d_get_type },
    { "sphere3d",                  lrg_sphere3d_get_type },
    { "plane3d",                   lrg_plane3d_get_type },
    { "cylinder3d",                lrg_cylinder3d_get_type },
    { "cone3d",                    lrg_cone3d_get_type },
    { "torus3d",                   lrg_torus3d_get_type },
    { "icosphere3d",               lrg_icosphere3d_get_type },
    { "circle3d",                  lrg_circle3d_get_type },
    { "line3d",                    lrg_line3d_get_type },
    { "grid3d",                    lrg_grid3d_get_type },

    /* Gameplay definitions and containers */
    { "item-def",                  lrg_item_def_get_type },
    { "inventory",                 lrg_inventory_get_type },
    { "equipment",                 lrg_equipment_get_type },
    { "quest-def",                 lrg_quest_def_get_type },
    { "dialog-tree",               lrg_dialog_tree_get_type },
    { "dialog-node",               lrg_dialog_node_get_type },

    /* AI: behavior trees */
    { "behavior-tree",             lrg_behavior_tree_get_type },
    { "blackboard",                lrg_blackboard_get_type },
    { "bt-sequence",               lrg_bt_sequence_get_type },
    { "bt-selector",               lrg_bt_selector_get_type },
    { "bt-parallel",               lrg_bt_parallel_get_type },
    { "bt-inverter",               lrg_bt_inverter_get_type },
    { "bt-repeater",               lrg_bt_repeater_get_type },
    { "bt-succeeder",              lrg_bt_succeeder_get_type },
    { "bt-failer",                 lrg_bt_failer_get_type },
    { "bt-wait",                   lrg_bt_wait_get_type },
};

/*
 * lrg_registry_register_builtin:
 * @self: an #LrgRegistry
 *
 * Installs the built-in catalog (see builtin_catalog above). A name that
 * is already registered, by the application, a mod or an earlier call,
 * is left untouched, so the call is idempotent and never overrides an
 * application mapping.
 *
 * This is called automatically during engine startup but can
 * also be called manually for testing purposes.
 */
void
lrg_registry_register_builtin (LrgRegistry *self)
{
    guint added;
    guint i;

    g_return_if_fail (LRG_IS_REGISTRY (self));

    /* what can be set of the parts "decay" and "heat", for whoever lists it */
    _lrg_ageing_settings_learn ();

    /* Fill only the gaps; existing names win. */
    added = 0;
    for (i = 0; i < G_N_ELEMENTS (builtin_catalog); i++)
    {
        if (lrg_registry_is_registered (self, builtin_catalog[i].name))
            continue;
        lrg_registry_register (self, builtin_catalog[i].name,
                               builtin_catalog[i].get_type ());
        added++;
    }

    /* files may set the constants of a part before anything of it is made */
    _lrg_wound_settings_register ();

    lrg_debug (LRG_LOG_DOMAIN_CORE,
               "Built-in types registered (added: %u, total: %u)",
               added, lrg_registry_get_count (self));
}

/*
 * lrg_registry_clear:
 * @self: an #LrgRegistry
 *
 * Removes all type registrations from the registry.
 */
void
lrg_registry_clear (LrgRegistry *self)
{
    g_return_if_fail (LRG_IS_REGISTRY (self));

    g_hash_table_remove_all (self->name_to_type);

    lrg_debug (LRG_LOG_DOMAIN_CORE, "Registry cleared");
}
