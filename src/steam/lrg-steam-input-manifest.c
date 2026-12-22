/* lrg-steam-input-manifest.c - Steam Input action manifests from input maps
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * Layout:
 *   - the model: action sets (an LrgInputMap each) and their actions
 *   - a small KeyValues (VDF) text writer
 *   - the manifest: configurations, actions, localization
 *   - default configurations ("controller_mappings"): one group per
 *     controller source an action set uses, one preset per action set
 *
 * The VDF shapes follow Valve's Steamworks documentation (Action Manifest
 * file) and the SDK's SteamworksExample (steam_input_manifest.vdf,
 * xbox_controller.vdf, steam_controller.vdf).  The switch input names for
 * the bumpers and View ("left_bumper", "right_bumper", "button_menu") and
 * the stick click ("click") are not in those samples; they are the names
 * Steam's own exported configurations use, and docs/modules/steam/index.org
 * says so.
 */

#include "config.h"

#include <errno.h>
#include <string.h>
#include <glib/gstdio.h>

#include "lrg-steam-input-manifest.h"
#include "../input/lrg-input-action.h"
#include "../input/lrg-input-binding.h"

G_DEFINE_QUARK (lrg-steam-input-manifest-error-quark, lrg_steam_input_manifest_error)

/* ==========================================================================
 * Model
 * ========================================================================== */

/* a stick action (the map's actions are read from the map when writing) */
typedef struct
{
    gchar                  *name;
    gchar                  *steam_name;
    LrgControllerControl    stick;
    LrgSteamInputStickMode  mode;
} StickAction;

typedef struct
{
    gchar       *name;
    gchar       *steam_name;
    LrgInputMap *map;         /* owned reference */
    GPtrArray   *sticks;      /* StickAction */
    GHashTable  *titles;      /* action name -> title; "" key is the set's */
} ActionSet;

struct _LrgSteamInputManifest
{
    GObject     parent_instance;

    gchar      *title;
    gchar      *description;
    GPtrArray  *sets;          /* ActionSet, in the order added */
    GHashTable *configs;       /* controller type -> path (registered) */
    gboolean    generate_defaults;
    gint64      timestamp;
};

G_DEFINE_FINAL_TYPE (LrgSteamInputManifest, lrg_steam_input_manifest, G_TYPE_OBJECT)

/* the controller types default configurations are generated for */
static const gchar * const controller_types[] = {
    "controller_xboxone",
    "controller_xbox360",
    "controller_xboxelite",
    "controller_ps4",
    "controller_ps5",
    "controller_ps5_edge",
    "controller_switch_pro",
    "controller_generic",
    "controller_steamcontroller_gordon",
    "controller_neptune",
    NULL
};

static void
stick_action_free (gpointer data)
{
    StickAction *stick = data;

    g_free (stick->name);
    g_free (stick->steam_name);
    g_free (stick);
}

static void
action_set_free (gpointer data)
{
    ActionSet *set = data;

    g_free (set->name);
    g_free (set->steam_name);
    g_clear_object (&set->map);
    g_ptr_array_unref (set->sticks);
    g_hash_table_unref (set->titles);
    g_free (set);
}

/* a name Steam accepts: letters, digits and underscores */
static gchar *
steam_safe_name (const gchar *name)
{
    gchar *safe;
    gchar *p;

    safe = g_strdup (name);
    for (p = safe; *p != '\0'; p++)
    {
        if (!g_ascii_isalnum (*p) && *p != '_')
            *p = '_';
    }

    return safe;
}

/* "move-up" -> "Move Up": the default title of a name */
static gchar *
title_from_name (const gchar *name)
{
    GString *title;
    gboolean word_start;
    const gchar *p;

    title = g_string_new (NULL);
    word_start = TRUE;
    for (p = name; *p != '\0'; p++)
    {
        if (*p == '-' || *p == '_' || *p == ' ' || *p == '.')
        {
            if (title->len > 0 && !word_start)
                g_string_append_c (title, ' ');
            word_start = TRUE;
            continue;
        }

        g_string_append_c (title, word_start ? g_ascii_toupper (*p) : *p);
        word_start = FALSE;
    }

    return g_string_free (title, FALSE);
}

static ActionSet *
find_set (LrgSteamInputManifest *self,
          const gchar           *set_name)
{
    guint i;

    if (set_name == NULL)
        return NULL;

    for (i = 0; i < self->sets->len; i++)
    {
        ActionSet *set = g_ptr_array_index (self->sets, i);

        if (g_strcmp0 (set->name, set_name) == 0)
            return set;
    }

    return NULL;
}

static StickAction *
find_stick (ActionSet   *set,
            const gchar *action_name)
{
    guint i;

    for (i = 0; i < set->sticks->len; i++)
    {
        StickAction *stick = g_ptr_array_index (set->sticks, i);

        if (g_strcmp0 (stick->name, action_name) == 0)
            return stick;
    }

    return NULL;
}

static gint
compare_actions (gconstpointer a,
                 gconstpointer b)
{
    return g_strcmp0 (lrg_input_action_get_name ((LrgInputAction *)a),
                      lrg_input_action_get_name ((LrgInputAction *)b));
}

/* the kind a map action becomes: analog when a gamepad trigger axis binds it */
static LrgSteamInputActionKind
map_action_kind (LrgInputAction *action)
{
    guint i;
    guint n;

    n = lrg_input_action_get_binding_count (action);
    for (i = 0; i < n; i++)
    {
        const LrgInputBinding *binding = lrg_input_action_get_binding (action, i);
        GrlGamepadAxis axis;

        if (lrg_input_binding_get_binding_type (binding) != LRG_INPUT_BINDING_GAMEPAD_AXIS)
            continue;

        axis = lrg_input_binding_get_gamepad_axis (binding);
        if (axis == GRL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == GRL_GAMEPAD_AXIS_RIGHT_TRIGGER)
            return LRG_STEAM_INPUT_ACTION_KIND_ANALOG_TRIGGER;
    }

    return LRG_STEAM_INPUT_ACTION_KIND_BUTTON;
}

/*
 * steam_name_taken:
 *
 * Whether @steam_name is already the Steam name of an action of @set (its
 * map's or its sticks'), other than @except.
 */
static gboolean
steam_name_taken (ActionSet   *set,
                  const gchar *steam_name,
                  const gchar *except)
{
    g_autoptr(GList) actions = NULL;
    GList *iter;
    guint i;

    actions = lrg_input_map_get_actions (set->map);
    for (iter = actions; iter != NULL; iter = iter->next)
    {
        const gchar *name = lrg_input_action_get_name (iter->data);
        g_autofree gchar *safe = steam_safe_name (name);

        if (g_strcmp0 (name, except) != 0 && g_strcmp0 (safe, steam_name) == 0)
            return TRUE;
    }

    for (i = 0; i < set->sticks->len; i++)
    {
        StickAction *stick = g_ptr_array_index (set->sticks, i);

        if (g_strcmp0 (stick->name, except) != 0 && g_strcmp0 (stick->steam_name, steam_name) == 0)
            return TRUE;
    }

    return FALSE;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_steam_input_manifest_finalize (GObject *object)
{
    LrgSteamInputManifest *self = LRG_STEAM_INPUT_MANIFEST (object);

    g_free (self->title);
    g_free (self->description);
    g_ptr_array_unref (self->sets);
    g_hash_table_unref (self->configs);

    G_OBJECT_CLASS (lrg_steam_input_manifest_parent_class)->finalize (object);
}

static void
lrg_steam_input_manifest_class_init (LrgSteamInputManifestClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = lrg_steam_input_manifest_finalize;
}

static void
lrg_steam_input_manifest_init (LrgSteamInputManifest *self)
{
    self->sets = g_ptr_array_new_with_free_func (action_set_free);
    self->configs = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
    self->generate_defaults = TRUE;
    self->timestamp = g_get_real_time () / G_USEC_PER_SEC;
}

LrgSteamInputManifest *
lrg_steam_input_manifest_new (const gchar *title)
{
    LrgSteamInputManifest *self;

    self = g_object_new (LRG_TYPE_STEAM_INPUT_MANIFEST, NULL);
    self->title = g_strdup (title != NULL ? title : "Default");
    self->description = g_strdup ("");

    return self;
}

void
lrg_steam_input_manifest_set_description (LrgSteamInputManifest *self,
                                          const gchar           *description)
{
    g_return_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self));

    g_free (self->description);
    self->description = g_strdup (description != NULL ? description : "");
}

/*
 * lrg_steam_input_manifest_add_action_set:
 *
 * Refuses an empty or taken name (also after making it Steam-safe) and a
 * map whose action names collide once made safe.
 */
gboolean
lrg_steam_input_manifest_add_action_set (LrgSteamInputManifest  *self,
                                         const gchar            *set_name,
                                         const gchar            *title,
                                         LrgInputMap            *map,
                                         GError                **error)
{
    g_autofree gchar *steam_name = NULL;
    g_autoptr(GHashTable) seen = NULL;
    g_autoptr(GList) actions = NULL;
    ActionSet *set;
    GList *iter;
    guint i;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self), FALSE);
    g_return_val_if_fail (LRG_IS_INPUT_MAP (map), FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    /* chunk 1: the set's own name */
    if (set_name == NULL || set_name[0] == '\0')
    {
        g_set_error_literal (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_INVALID,
                             "an action set needs a name");
        return FALSE;
    }

    steam_name = steam_safe_name (set_name);
    for (i = 0; i < self->sets->len; i++)
    {
        ActionSet *other = g_ptr_array_index (self->sets, i);

        if (g_strcmp0 (other->steam_name, steam_name) == 0)
        {
            g_set_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_DUPLICATE,
                         "action set '%s' clashes with '%s' (Steam name '%s')",
                         set_name, other->name, steam_name);
            return FALSE;
        }
    }

    /* chunk 2: the map's action names must stay apart once made safe */
    seen = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
    actions = lrg_input_map_get_actions (map);
    for (iter = actions; iter != NULL; iter = iter->next)
    {
        gchar *safe = steam_safe_name (lrg_input_action_get_name (iter->data));

        if (!g_hash_table_add (seen, safe))
        {
            g_set_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_DUPLICATE,
                         "two actions of set '%s' share the Steam name '%s'",
                         set_name, lrg_input_action_get_name (iter->data));
            return FALSE;
        }
    }

    /* chunk 3: keep it */
    set = g_new0 (ActionSet, 1);
    set->name = g_strdup (set_name);
    set->steam_name = g_steal_pointer (&steam_name);
    set->map = g_object_ref (map);
    set->sticks = g_ptr_array_new_with_free_func (stick_action_free);
    set->titles = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
    if (title != NULL)
        g_hash_table_insert (set->titles, g_strdup (""), g_strdup (title));
    g_ptr_array_add (self->sets, set);

    return TRUE;
}

gboolean
lrg_steam_input_manifest_add_stick_action (LrgSteamInputManifest   *self,
                                           const gchar             *set_name,
                                           const gchar             *action_name,
                                           const gchar             *title,
                                           LrgControllerControl     stick,
                                           LrgSteamInputStickMode   mode,
                                           GError                 **error)
{
    g_autofree gchar *steam_name = NULL;
    StickAction *action;
    ActionSet *set;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self), FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    /* chunk 1: the set, the name, the stick */
    set = find_set (self, set_name);
    if (set == NULL)
    {
        g_set_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_INVALID,
                     "no action set '%s'", set_name != NULL ? set_name : "(null)");
        return FALSE;
    }
    if (action_name == NULL || action_name[0] == '\0')
    {
        g_set_error_literal (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_INVALID,
                             "a stick action needs a name");
        return FALSE;
    }
    if (stick != LRG_CONTROLLER_CONTROL_LEFT_STICK && stick != LRG_CONTROLLER_CONTROL_RIGHT_STICK)
    {
        g_set_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_INVALID,
                     "stick action '%s' must sit on the left or the right stick", action_name);
        return FALSE;
    }

    /* chunk 2: not a name the set has (as itself or once made safe) */
    steam_name = steam_safe_name (action_name);
    if (lrg_input_map_has_action (set->map, action_name) || find_stick (set, action_name) != NULL ||
        steam_name_taken (set, steam_name, NULL))
    {
        g_set_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_DUPLICATE,
                     "action set '%s' already has an action named like '%s'", set_name, action_name);
        return FALSE;
    }

    action = g_new0 (StickAction, 1);
    action->name = g_strdup (action_name);
    action->steam_name = g_steal_pointer (&steam_name);
    action->stick = stick;
    action->mode = mode;
    g_ptr_array_add (set->sticks, action);
    if (title != NULL)
        g_hash_table_insert (set->titles, g_strdup (action_name), g_strdup (title));

    return TRUE;
}

gboolean
lrg_steam_input_manifest_set_title (LrgSteamInputManifest *self,
                                    const gchar           *set_name,
                                    const gchar           *action_name,
                                    const gchar           *title)
{
    ActionSet *set;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self), FALSE);
    g_return_val_if_fail (title != NULL, FALSE);

    set = find_set (self, set_name);
    if (set == NULL)
        return FALSE;

    if (action_name != NULL && !lrg_input_map_has_action (set->map, action_name) &&
        find_stick (set, action_name) == NULL)
        return FALSE;

    g_hash_table_insert (set->titles, g_strdup (action_name != NULL ? action_name : ""), g_strdup (title));
    return TRUE;
}

void
lrg_steam_input_manifest_add_configuration (LrgSteamInputManifest *self,
                                            const gchar           *controller_type,
                                            const gchar           *path)
{
    g_return_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self));
    g_return_if_fail (controller_type != NULL && path != NULL);

    g_hash_table_insert (self->configs, g_strdup (controller_type), g_strdup (path));
}

void
lrg_steam_input_manifest_set_generate_defaults (LrgSteamInputManifest *self,
                                                gboolean               generate)
{
    g_return_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self));

    self->generate_defaults = !!generate;
}

gboolean
lrg_steam_input_manifest_get_generate_defaults (LrgSteamInputManifest *self)
{
    g_return_val_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self), FALSE);

    return self->generate_defaults;
}

void
lrg_steam_input_manifest_set_timestamp (LrgSteamInputManifest *self,
                                        gint64                 unix_seconds)
{
    g_return_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self));

    self->timestamp = unix_seconds;
}

gchar **
lrg_steam_input_manifest_get_set_names (LrgSteamInputManifest *self)
{
    GStrvBuilder *builder;
    gchar **names;
    guint i;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self), NULL);

    builder = g_strv_builder_new ();
    for (i = 0; i < self->sets->len; i++)
        g_strv_builder_add (builder, ((ActionSet *)g_ptr_array_index (self->sets, i))->name);
    names = g_strv_builder_end (builder);
    g_strv_builder_unref (builder);

    return names;
}

gchar **
lrg_steam_input_manifest_get_action_names (LrgSteamInputManifest *self,
                                           const gchar           *set_name)
{
    g_autoptr(GPtrArray) names = NULL;
    g_autoptr(GList) actions = NULL;
    ActionSet *set;
    GList *iter;
    guint i;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self), NULL);

    set = find_set (self, set_name);
    if (set == NULL)
        return NULL;

    names = g_ptr_array_new ();
    actions = lrg_input_map_get_actions (set->map);
    for (iter = actions; iter != NULL; iter = iter->next)
        g_ptr_array_add (names, g_strdup (lrg_input_action_get_name (iter->data)));
    for (i = 0; i < set->sticks->len; i++)
        g_ptr_array_add (names, g_strdup (((StickAction *)g_ptr_array_index (set->sticks, i))->name));

    g_ptr_array_sort_values (names, (GCompareFunc)g_strcmp0);
    g_ptr_array_add (names, NULL);

    return (gchar **)g_ptr_array_free (g_steal_pointer (&names), FALSE);
}

LrgSteamInputActionKind
lrg_steam_input_manifest_get_action_kind (LrgSteamInputManifest *self,
                                          const gchar           *set_name,
                                          const gchar           *action_name)
{
    LrgInputAction *action;
    ActionSet *set;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self), LRG_STEAM_INPUT_ACTION_KIND_NONE);

    set = find_set (self, set_name);
    if (set == NULL || action_name == NULL)
        return LRG_STEAM_INPUT_ACTION_KIND_NONE;

    if (find_stick (set, action_name) != NULL)
        return LRG_STEAM_INPUT_ACTION_KIND_STICK;

    action = lrg_input_map_get_action (set->map, action_name);
    if (action == NULL)
        return LRG_STEAM_INPUT_ACTION_KIND_NONE;

    return map_action_kind (action);
}

LrgControllerControl
lrg_steam_input_manifest_get_stick (LrgSteamInputManifest *self,
                                    const gchar           *set_name,
                                    const gchar           *action_name)
{
    StickAction *stick;
    ActionSet *set;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self), LRG_CONTROLLER_CONTROL_UNKNOWN);

    set = find_set (self, set_name);
    stick = set != NULL ? find_stick (set, action_name) : NULL;

    return stick != NULL ? stick->stick : LRG_CONTROLLER_CONTROL_UNKNOWN;
}

LrgSteamInputStickMode
lrg_steam_input_manifest_get_stick_mode (LrgSteamInputManifest *self,
                                         const gchar           *set_name,
                                         const gchar           *action_name)
{
    StickAction *stick;
    ActionSet *set;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self), LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE);

    set = find_set (self, set_name);
    stick = set != NULL ? find_stick (set, action_name) : NULL;

    return stick != NULL ? stick->mode : LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE;
}

/*
 * lrg_steam_input_manifest_get_steam_name:
 *
 * A map action's Steam name is made when asked (the map may have gained
 * actions since); it is cached in the set's title table under a private
 * key so the returned string stays valid as long as the manifest.
 */
const gchar *
lrg_steam_input_manifest_get_steam_name (LrgSteamInputManifest *self,
                                         const gchar           *set_name,
                                         const gchar           *action_name)
{
    StickAction *stick;
    ActionSet *set;
    g_autofree gchar *key = NULL;
    const gchar *cached;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self), NULL);

    set = find_set (self, set_name);
    if (set == NULL)
        return NULL;
    if (action_name == NULL)
        return set->steam_name;

    stick = find_stick (set, action_name);
    if (stick != NULL)
        return stick->steam_name;
    if (!lrg_input_map_has_action (set->map, action_name))
        return NULL;

    /* "\x01" cannot start an action name the titles table holds */
    key = g_strconcat ("\x01", action_name, NULL);
    cached = g_hash_table_lookup (set->titles, key);
    if (cached == NULL)
    {
        cached = steam_safe_name (action_name);
        g_hash_table_insert (set->titles, g_steal_pointer (&key), (gpointer)cached);
    }

    return cached;
}

LrgInputMap *
lrg_steam_input_manifest_get_map (LrgSteamInputManifest *self,
                                  const gchar           *set_name)
{
    ActionSet *set;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self), NULL);

    set = find_set (self, set_name);
    return set != NULL ? set->map : NULL;
}

const gchar * const *
lrg_steam_input_manifest_get_controller_types (void)
{
    return controller_types;
}

/* ==========================================================================
 * VDF (KeyValues text) writer
 * ========================================================================== */

typedef struct
{
    GString *out;
    guint    depth;
} Vdf;

/* a quoted, escaped string */
static void
vdf_quoted (Vdf         *vdf,
            const gchar *text)
{
    const gchar *p;

    g_string_append_c (vdf->out, '"');
    for (p = text; *p != '\0'; p++)
    {
        switch (*p)
        {
        case '"':  g_string_append (vdf->out, "\\\""); break;
        case '\\': g_string_append (vdf->out, "\\\\"); break;
        case '\n': g_string_append (vdf->out, "\\n"); break;
        case '\t': g_string_append (vdf->out, "\\t"); break;
        default:   g_string_append_c (vdf->out, *p); break;
        }
    }
    g_string_append_c (vdf->out, '"');
}

static void
vdf_indent (Vdf *vdf)
{
    guint i;

    for (i = 0; i < vdf->depth; i++)
        g_string_append_c (vdf->out, '\t');
}

/* "key"		"value" */
static void
vdf_pair (Vdf         *vdf,
          const gchar *key,
          const gchar *value)
{
    vdf_indent (vdf);
    vdf_quoted (vdf, key);
    g_string_append (vdf->out, "\t\t");
    vdf_quoted (vdf, value);
    g_string_append_c (vdf->out, '\n');
}

/* "key" { */
static void
vdf_open (Vdf         *vdf,
          const gchar *key)
{
    vdf_indent (vdf);
    vdf_quoted (vdf, key);
    g_string_append_c (vdf->out, '\n');
    vdf_indent (vdf);
    g_string_append (vdf->out, "{\n");
    vdf->depth++;
}

static void
vdf_close (Vdf *vdf)
{
    vdf->depth--;
    vdf_indent (vdf);
    g_string_append (vdf->out, "}\n");
}

/* ==========================================================================
 * Titles and the actions block
 * ========================================================================== */

/* "Set_<set>" and "Action_<set>_<action>": localization tokens */
static gchar *
set_token (ActionSet *set)
{
    return g_strconcat ("Set_", set->steam_name, NULL);
}

static gchar *
action_token (ActionSet   *set,
              const gchar *steam_action)
{
    return g_strconcat ("Action_", set->steam_name, "_", steam_action, NULL);
}

/* the title of an action (or the set, for ""), given or from its name */
static gchar *
title_for (ActionSet   *set,
           const gchar *action_name)
{
    const gchar *given;

    given = g_hash_table_lookup (set->titles, action_name);
    if (given != NULL)
        return g_strdup (given);

    return title_from_name (action_name[0] != '\0' ? action_name : set->name);
}

static const gchar *
stick_mode_string (LrgSteamInputStickMode mode)
{
    return mode == LRG_STEAM_INPUT_STICK_MODE_ABSOLUTE_MOUSE ? "absolute_mouse" : "joystick_move";
}

/*
 * write_actions:
 *
 * The "actions" block: one entry per set with its title token and the
 * StickPadGyro, AnalogTrigger and Button groups (empty ones left out).
 */
static void
write_actions (LrgSteamInputManifest *self,
               Vdf                   *vdf)
{
    guint i;

    vdf_open (vdf, "actions");
    for (i = 0; i < self->sets->len; i++)
    {
        ActionSet *set = g_ptr_array_index (self->sets, i);
        g_autoptr(GList) actions = NULL;
        g_autofree gchar *token = set_token (set);
        g_autofree gchar *hashed = g_strconcat ("#", token, NULL);
        gboolean any_trigger;
        gboolean any_button;
        GList *iter;
        guint j;

        actions = g_list_sort (lrg_input_map_get_actions (set->map), compare_actions);

        vdf_open (vdf, set->steam_name);
        vdf_pair (vdf, "title", hashed);
        vdf_pair (vdf, "legacy_set", "0");

        /* chunk 1: stick actions */
        if (set->sticks->len > 0)
        {
            vdf_open (vdf, "StickPadGyro");
            for (j = 0; j < set->sticks->len; j++)
            {
                StickAction *stick = g_ptr_array_index (set->sticks, j);
                g_autofree gchar *atoken = action_token (set, stick->steam_name);
                g_autofree gchar *ahashed = g_strconcat ("#", atoken, NULL);

                vdf_open (vdf, stick->steam_name);
                vdf_pair (vdf, "title", ahashed);
                vdf_pair (vdf, "input_mode", stick_mode_string (stick->mode));
                vdf_close (vdf);
            }
            vdf_close (vdf);
        }

        /* chunk 2: analog triggers, then buttons */
        any_trigger = FALSE;
        any_button = FALSE;
        for (iter = actions; iter != NULL; iter = iter->next)
        {
            if (map_action_kind (iter->data) == LRG_STEAM_INPUT_ACTION_KIND_ANALOG_TRIGGER)
                any_trigger = TRUE;
            else
                any_button = TRUE;
        }

        if (any_trigger)
        {
            vdf_open (vdf, "AnalogTrigger");
            for (iter = actions; iter != NULL; iter = iter->next)
            {
                g_autofree gchar *safe = NULL;
                g_autofree gchar *atoken = NULL;
                g_autofree gchar *ahashed = NULL;

                if (map_action_kind (iter->data) != LRG_STEAM_INPUT_ACTION_KIND_ANALOG_TRIGGER)
                    continue;
                safe = steam_safe_name (lrg_input_action_get_name (iter->data));
                atoken = action_token (set, safe);
                ahashed = g_strconcat ("#", atoken, NULL);
                vdf_pair (vdf, safe, ahashed);
            }
            vdf_close (vdf);
        }

        if (any_button)
        {
            vdf_open (vdf, "Button");
            for (iter = actions; iter != NULL; iter = iter->next)
            {
                g_autofree gchar *safe = NULL;
                g_autofree gchar *atoken = NULL;
                g_autofree gchar *ahashed = NULL;

                if (map_action_kind (iter->data) != LRG_STEAM_INPUT_ACTION_KIND_BUTTON)
                    continue;
                safe = steam_safe_name (lrg_input_action_get_name (iter->data));
                atoken = action_token (set, safe);
                ahashed = g_strconcat ("#", atoken, NULL);
                vdf_pair (vdf, safe, ahashed);
            }
            vdf_close (vdf);
        }

        vdf_close (vdf);
    }
    vdf_close (vdf);
}

/* the "localization" block: English titles for every token */
static void
write_localization (LrgSteamInputManifest *self,
                    Vdf                   *vdf)
{
    guint i;

    vdf_open (vdf, "localization");
    vdf_open (vdf, "english");
    vdf_pair (vdf, "title", self->title);
    vdf_pair (vdf, "description", self->description);

    for (i = 0; i < self->sets->len; i++)
    {
        ActionSet *set = g_ptr_array_index (self->sets, i);
        g_autoptr(GList) actions = NULL;
        g_autofree gchar *token = set_token (set);
        g_autofree gchar *title = title_for (set, "");
        GList *iter;
        guint j;

        vdf_pair (vdf, token, title);

        actions = g_list_sort (lrg_input_map_get_actions (set->map), compare_actions);
        for (iter = actions; iter != NULL; iter = iter->next)
        {
            const gchar *name = lrg_input_action_get_name (iter->data);
            g_autofree gchar *safe = steam_safe_name (name);
            g_autofree gchar *atoken = action_token (set, safe);
            g_autofree gchar *atitle = title_for (set, name);

            vdf_pair (vdf, atoken, atitle);
        }
        for (j = 0; j < set->sticks->len; j++)
        {
            StickAction *stick = g_ptr_array_index (set->sticks, j);
            g_autofree gchar *atoken = action_token (set, stick->steam_name);
            g_autofree gchar *atitle = title_for (set, stick->name);

            vdf_pair (vdf, atoken, atitle);
        }
    }

    vdf_close (vdf);
    vdf_close (vdf);
}

/* whether @type is one this class generates */
static gboolean
is_generated_type (const gchar *type)
{
    guint i;

    for (i = 0; controller_types[i] != NULL; i++)
    {
        if (g_strcmp0 (controller_types[i], type) == 0)
            return TRUE;
    }

    return FALSE;
}

/*
 * lrg_steam_input_manifest_to_string:
 *
 * Configurations: the registered ones, then (when generating) every
 * generated type without a registered one, sorted for a stable file.
 */
gchar *
lrg_steam_input_manifest_to_string (LrgSteamInputManifest *self)
{
    g_autoptr(GPtrArray) types = NULL;
    GHashTableIter iter;
    gpointer key;
    Vdf vdf;
    guint i;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self), NULL);

    vdf.out = g_string_new (NULL);
    vdf.depth = 0;

    /* chunk 1: every controller type that gets a configuration */
    types = g_ptr_array_new ();
    g_hash_table_iter_init (&iter, self->configs);
    while (g_hash_table_iter_next (&iter, &key, NULL))
        g_ptr_array_add (types, key);
    if (self->generate_defaults)
    {
        for (i = 0; controller_types[i] != NULL; i++)
        {
            if (!g_hash_table_contains (self->configs, controller_types[i]))
                g_ptr_array_add (types, (gpointer)controller_types[i]);
        }
    }
    g_ptr_array_sort_values (types, (GCompareFunc)g_strcmp0);

    /* chunk 2: the file */
    vdf_open (&vdf, "Action Manifest");
    vdf_open (&vdf, "configurations");
    for (i = 0; i < types->len; i++)
    {
        const gchar *type = g_ptr_array_index (types, i);
        const gchar *path = g_hash_table_lookup (self->configs, type);
        g_autofree gchar *generated = NULL;

        if (path == NULL)
        {
            generated = g_strconcat (type, ".vdf", NULL);
            path = generated;
        }

        vdf_open (&vdf, type);
        vdf_open (&vdf, "0");
        vdf_pair (&vdf, "path", path);
        vdf_close (&vdf);
        vdf_close (&vdf);
    }
    vdf_close (&vdf);
    write_actions (self, &vdf);
    write_localization (self, &vdf);
    vdf_close (&vdf);

    return g_string_free (vdf.out, FALSE);
}

/* ==========================================================================
 * Default configurations
 * ========================================================================== */

/* the physical layout a controller type gives the generator */
typedef struct
{
    gboolean has_dpad;           /* FALSE: the left trackpad stands in (2015) */
    gboolean has_right_stick;    /* FALSE: the right trackpad stands in (2015) */
    gboolean has_trackpads;      /* look also on the right trackpad */
} Layout;

static Layout
layout_for (const gchar *type)
{
    Layout layout;

    layout.has_dpad = TRUE;
    layout.has_right_stick = TRUE;
    layout.has_trackpads = FALSE;

    if (g_strcmp0 (type, "controller_steamcontroller_gordon") == 0)
    {
        layout.has_dpad = FALSE;
        layout.has_right_stick = FALSE;
        layout.has_trackpads = TRUE;
    }
    else if (g_strcmp0 (type, "controller_neptune") == 0)
    {
        layout.has_trackpads = TRUE;
    }

    return layout;
}

/* one input of a group with the actions bound to it */
typedef struct
{
    const gchar *input;    /* "button_a", "dpad_north", "click", "edge" */
    GPtrArray   *actions;  /* gchar* Steam action names, not owned */
} GroupInput;

/* a group being built: a mode, a source, inputs, an analog action */
typedef struct
{
    const gchar *source;   /* "button_diamond", "joystick", ... */
    const gchar *mode;     /* "four_buttons", "joystick_move", ... */
    GPtrArray   *inputs;   /* GroupInput */
    const gchar *game_action; /* analog action's Steam name, or NULL */
} Group;

static void
group_input_free (gpointer data)
{
    GroupInput *input = data;

    g_ptr_array_unref (input->actions);
    g_free (input);
}

static Group *
group_new (const gchar *source,
           const gchar *mode)
{
    Group *group;

    group = g_new0 (Group, 1);
    group->source = source;
    group->mode = mode;
    group->inputs = g_ptr_array_new_with_free_func (group_input_free);

    return group;
}

static void
group_free (gpointer data)
{
    Group *group = data;

    g_ptr_array_unref (group->inputs);
    g_free (group);
}

/* binds Steam action @action to @input of @group */
static void
group_bind (Group       *group,
            const gchar *input,
            const gchar *action)
{
    GroupInput *entry;
    guint i;

    for (i = 0; i < group->inputs->len; i++)
    {
        entry = g_ptr_array_index (group->inputs, i);
        if (g_strcmp0 (entry->input, input) == 0)
        {
            if (!g_ptr_array_find_with_equal_func (entry->actions, action, g_str_equal, NULL))
                g_ptr_array_add (entry->actions, (gpointer)action);
            return;
        }
    }

    entry = g_new0 (GroupInput, 1);
    entry->input = input;
    entry->actions = g_ptr_array_new ();
    g_ptr_array_add (entry->actions, (gpointer)action);
    g_ptr_array_add (group->inputs, entry);
}

/* the group of @source in @groups, made with @mode when missing */
static Group *
group_for (GPtrArray   *groups,
           const gchar *source,
           const gchar *mode)
{
    Group *group;
    guint i;

    for (i = 0; i < groups->len; i++)
    {
        group = g_ptr_array_index (groups, i);
        if (g_strcmp0 (group->source, source) == 0)
            return group;
    }

    group = group_new (source, mode);
    g_ptr_array_add (groups, group);
    return group;
}

/*
 * button_target:
 *
 * Where a raylib gamepad button goes on @layout: the source, its mode and
 * the input name.  The middle (guide/Steam) button is Steam's own: none.
 */
static gboolean
button_target (const Layout      *layout,
               GrlGamepadButton   button,
               const gchar      **source,
               const gchar      **mode,
               const gchar      **input)
{
    /* the d-pad, or the 2015 pad's left trackpad as a d-pad */
    *source = layout->has_dpad ? "dpad" : "left_trackpad";
    *mode = "dpad";

    switch (button)
    {
    case GRL_GAMEPAD_BUTTON_LEFT_FACE_UP:    *input = "dpad_north"; return TRUE;
    case GRL_GAMEPAD_BUTTON_LEFT_FACE_DOWN:  *input = "dpad_south"; return TRUE;
    case GRL_GAMEPAD_BUTTON_LEFT_FACE_LEFT:  *input = "dpad_west";  return TRUE;
    case GRL_GAMEPAD_BUTTON_LEFT_FACE_RIGHT: *input = "dpad_east";  return TRUE;
    default:
        break;
    }

    *source = "button_diamond";
    *mode = "four_buttons";
    switch (button)
    {
    case GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN:  *input = "button_a"; return TRUE;
    case GRL_GAMEPAD_BUTTON_RIGHT_FACE_RIGHT: *input = "button_b"; return TRUE;
    case GRL_GAMEPAD_BUTTON_RIGHT_FACE_LEFT:  *input = "button_x"; return TRUE;
    case GRL_GAMEPAD_BUTTON_RIGHT_FACE_UP:    *input = "button_y"; return TRUE;
    default:
        break;
    }

    *source = "switch";
    *mode = "switches";
    switch (button)
    {
    case GRL_GAMEPAD_BUTTON_LEFT_TRIGGER_1:  *input = "left_bumper";   return TRUE;
    case GRL_GAMEPAD_BUTTON_RIGHT_TRIGGER_1: *input = "right_bumper";  return TRUE;
    case GRL_GAMEPAD_BUTTON_MIDDLE_LEFT:     *input = "button_menu";   return TRUE;
    case GRL_GAMEPAD_BUTTON_MIDDLE_RIGHT:    *input = "button_escape"; return TRUE;
    default:
        break;
    }

    /* triggers fully pulled: the trigger's "edge" */
    *mode = "trigger";
    switch (button)
    {
    case GRL_GAMEPAD_BUTTON_LEFT_TRIGGER_2:  *source = "left_trigger";  *input = "edge"; return TRUE;
    case GRL_GAMEPAD_BUTTON_RIGHT_TRIGGER_2: *source = "right_trigger"; *input = "edge"; return TRUE;
    default:
        break;
    }

    /* stick clicks (the 2015 pad's right "stick" is its right trackpad) */
    *mode = "joystick_move";
    *input = "click";
    switch (button)
    {
    case GRL_GAMEPAD_BUTTON_LEFT_THUMB:
        *source = "joystick";
        return TRUE;
    case GRL_GAMEPAD_BUTTON_RIGHT_THUMB:
        *source = layout->has_right_stick ? "right_joystick" : "right_trackpad";
        return TRUE;
    default:
        return FALSE;
    }
}

/* the stick source of a stick control on @layout */
static const gchar *
stick_source (const Layout         *layout,
              LrgControllerControl  stick)
{
    if (stick == LRG_CONTROLLER_CONTROL_LEFT_STICK)
        return "joystick";

    return layout->has_right_stick ? "right_joystick" : "right_trackpad";
}

/*
 * build_groups:
 *
 * The groups of one action set on @layout:
 *   1. stick actions take their stick (joystick_move, or absolute_mouse on
 *      a trackpad), and look also takes the right trackpad of a Steam
 *      Controller or Deck;
 *   2. buttons and stick directions (half-axis bindings) of the map's
 *      actions go to their inputs; a stick whose source a stick action
 *      took keeps only its click; a stick with directions becomes a
 *      four-way "dpad";
 *   3. analog trigger actions take the trigger's analog output.
 */
static GPtrArray *
build_groups (ActionSet    *set,
              const Layout *layout)
{
    GPtrArray *groups;
    g_autoptr(GList) actions = NULL;
    GList *iter;
    guint i;

    groups = g_ptr_array_new_with_free_func (group_free);

    /* chunk 1: the stick actions */
    for (i = 0; i < set->sticks->len; i++)
    {
        StickAction *stick = g_ptr_array_index (set->sticks, i);
        const gchar *source = stick_source (layout, stick->stick);
        gboolean on_pad = g_str_has_suffix (source, "trackpad");
        Group *group;

        group = group_for (groups, source,
                           on_pad && stick->mode == LRG_STEAM_INPUT_STICK_MODE_ABSOLUTE_MOUSE
                           ? "absolute_mouse" : "joystick_move");
        group->game_action = stick->steam_name;

        /* look on the Deck: the right trackpad too */
        if (layout->has_trackpads && layout->has_right_stick &&
            stick->stick == LRG_CONTROLLER_CONTROL_RIGHT_STICK &&
            stick->mode == LRG_STEAM_INPUT_STICK_MODE_ABSOLUTE_MOUSE)
        {
            group = group_for (groups, "right_trackpad", "absolute_mouse");
            group->game_action = stick->steam_name;
        }
    }

    /* chunk 2 and 3: the map's actions */
    actions = g_list_sort (lrg_input_map_get_actions (set->map), compare_actions);
    for (iter = actions; iter != NULL; iter = iter->next)
    {
        LrgInputAction *action = iter->data;
        const gchar *steam_name;
        guint n;
        guint b;

        /* the cached Steam name lives as long as the manifest */
        steam_name = NULL;
        {
            g_autofree gchar *key = g_strconcat ("\x01", lrg_input_action_get_name (action), NULL);

            steam_name = g_hash_table_lookup (set->titles, key);
            if (steam_name == NULL)
            {
                steam_name = steam_safe_name (lrg_input_action_get_name (action));
                g_hash_table_insert (set->titles, g_steal_pointer (&key), (gpointer)steam_name);
            }
        }

        n = lrg_input_action_get_binding_count (action);
        for (b = 0; b < n; b++)
        {
            const LrgInputBinding *binding = lrg_input_action_get_binding (action, b);
            const gchar *source;
            const gchar *mode;
            const gchar *input;
            GrlGamepadAxis axis;
            Group *group;

            if (lrg_input_binding_get_binding_type (binding) == LRG_INPUT_BINDING_GAMEPAD_BUTTON)
            {
                if (!button_target (layout, lrg_input_binding_get_gamepad_button (binding),
                                    &source, &mode, &input))
                    continue;
                group = group_for (groups, source, mode);
                group_bind (group, input, steam_name);
                continue;
            }

            if (lrg_input_binding_get_binding_type (binding) != LRG_INPUT_BINDING_GAMEPAD_AXIS)
                continue;

            axis = lrg_input_binding_get_gamepad_axis (binding);

            /* an analog trigger action: the trigger's output */
            if (axis == GRL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == GRL_GAMEPAD_AXIS_RIGHT_TRIGGER)
            {
                group = group_for (groups, axis == GRL_GAMEPAD_AXIS_LEFT_TRIGGER ? "left_trigger" : "right_trigger",
                                   "trigger");
                group->game_action = steam_name;
                continue;
            }

            /* a stick direction: that stick as a four-way pad, unless a
             * stick action owns it */
            source = stick_source (layout, axis == GRL_GAMEPAD_AXIS_LEFT_X || axis == GRL_GAMEPAD_AXIS_LEFT_Y
                                           ? LRG_CONTROLLER_CONTROL_LEFT_STICK
                                           : LRG_CONTROLLER_CONTROL_RIGHT_STICK);
            group = group_for (groups, source, "dpad");
            if (group->game_action != NULL)
                continue;
            group->mode = "dpad";
            if (axis == GRL_GAMEPAD_AXIS_LEFT_X || axis == GRL_GAMEPAD_AXIS_RIGHT_X)
                input = lrg_input_binding_get_positive (binding) ? "dpad_east" : "dpad_west";
            else
                input = lrg_input_binding_get_positive (binding) ? "dpad_south" : "dpad_north";
            group_bind (group, input, steam_name);
        }
    }

    return groups;
}

/* one group block: id, mode, inputs with their bindings, layer, gameactions */
static void
write_group (Vdf         *vdf,
             ActionSet   *set,
             Group       *group,
             guint        id)
{
    g_autofree gchar *id_text = g_strdup_printf ("%u", id);
    guint i;
    guint j;

    vdf_open (vdf, "group");
    vdf_pair (vdf, "id", id_text);
    vdf_pair (vdf, "mode", group->mode);
    vdf_open (vdf, "inputs");
    for (i = 0; i < group->inputs->len; i++)
    {
        GroupInput *input = g_ptr_array_index (group->inputs, i);

        vdf_open (vdf, input->input);
        vdf_open (vdf, "activators");
        vdf_open (vdf, "Full_Press");
        vdf_open (vdf, "bindings");
        for (j = 0; j < input->actions->len; j++)
        {
            g_autofree gchar *binding = g_strdup_printf ("game_action %s %s", set->steam_name,
                                                         (const gchar *)g_ptr_array_index (input->actions, j));

            vdf_pair (vdf, "binding", binding);
        }
        vdf_close (vdf);
        vdf_close (vdf);
        vdf_close (vdf);
        vdf_close (vdf);
    }
    vdf_close (vdf);

    if (group->game_action != NULL)
    {
        vdf_open (vdf, "gameactions");
        vdf_pair (vdf, set->steam_name, group->game_action);
        vdf_close (vdf);
    }
    vdf_close (vdf);
}

/*
 * lrg_steam_input_manifest_config_to_string:
 *
 * Chunks: the header (as in Valve's sample: version 3, the controller
 * type, title and description tokens, a timestamp); the actions and
 * localization copied from the manifest; the groups of every set with
 * ids unique in the file; one preset per set naming its groups' sources.
 */
gchar *
lrg_steam_input_manifest_config_to_string (LrgSteamInputManifest *self,
                                           const gchar           *controller_type)
{
    g_autofree gchar *timestamp = NULL;
    Layout layout;
    Vdf vdf;
    guint next_id;
    guint i;
    g_autoptr(GPtrArray) all_groups = NULL;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self), NULL);

    if (!is_generated_type (controller_type))
        return NULL;

    layout = layout_for (controller_type);
    vdf.out = g_string_new (NULL);
    vdf.depth = 0;

    /* chunk 1: the header */
    timestamp = g_strdup_printf ("%" G_GINT64_FORMAT, self->timestamp);
    vdf_open (&vdf, "controller_mappings");
    vdf_pair (&vdf, "version", "3");
    vdf_pair (&vdf, "revision", "1");
    vdf_pair (&vdf, "title", "#title");
    vdf_pair (&vdf, "description", "#description");
    vdf_pair (&vdf, "controller_type", controller_type);
    vdf_pair (&vdf, "major_revision", "0");
    vdf_pair (&vdf, "minor_revision", "0");
    vdf_pair (&vdf, "Timestamp", timestamp);

    /* chunk 2: what the manifest declares */
    write_actions (self, &vdf);
    write_localization (self, &vdf);

    /* chunk 3: the groups, every set's, numbered through the file */
    all_groups = g_ptr_array_new_with_free_func ((GDestroyNotify)g_ptr_array_unref);
    next_id = 0;
    for (i = 0; i < self->sets->len; i++)
    {
        ActionSet *set = g_ptr_array_index (self->sets, i);
        GPtrArray *groups = build_groups (set, &layout);
        guint j;

        for (j = 0; j < groups->len; j++)
            write_group (&vdf, set, g_ptr_array_index (groups, j), next_id + j);
        next_id += groups->len;
        g_ptr_array_add (all_groups, groups);
    }

    /* chunk 4: one preset per set */
    next_id = 0;
    for (i = 0; i < self->sets->len; i++)
    {
        ActionSet *set = g_ptr_array_index (self->sets, i);
        GPtrArray *groups = g_ptr_array_index (all_groups, i);
        g_autofree gchar *preset_id = g_strdup_printf ("%u", i);
        guint j;

        vdf_open (&vdf, "preset");
        vdf_pair (&vdf, "id", preset_id);
        vdf_pair (&vdf, "name", set->steam_name);
        vdf_open (&vdf, "group_source_bindings");
        for (j = 0; j < groups->len; j++)
        {
            Group *group = g_ptr_array_index (groups, j);
            g_autofree gchar *group_id = g_strdup_printf ("%u", next_id + j);
            g_autofree gchar *binding = g_strconcat (group->source, " active", NULL);

            vdf_pair (&vdf, group_id, binding);
        }
        vdf_close (&vdf);
        vdf_close (&vdf);
        next_id += groups->len;
    }

    vdf_open (&vdf, "settings");
    vdf_close (&vdf);
    vdf_close (&vdf);

    return g_string_free (vdf.out, FALSE);
}

/*
 * lrg_steam_input_manifest_write:
 *
 * The directory, the manifest, then each generated configuration not
 * replaced by a registered one.
 */
gchar *
lrg_steam_input_manifest_write (LrgSteamInputManifest  *self,
                                const gchar            *directory,
                                GError                **error)
{
    g_autofree gchar *absolute = NULL;
    g_autofree gchar *path = NULL;
    g_autofree gchar *text = NULL;
    guint i;

    g_return_val_if_fail (LRG_IS_STEAM_INPUT_MANIFEST (self), NULL);
    g_return_val_if_fail (directory != NULL, NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

    /* chunk 1: an absolute directory (Steam wants an absolute path) */
    absolute = g_canonicalize_filename (directory, NULL);
    if (g_mkdir_with_parents (absolute, 0755) != 0)
    {
        g_set_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_IO,
                     "cannot make %s: %s", absolute, g_strerror (errno));
        return NULL;
    }

    /* chunk 2: the generated configurations */
    if (self->generate_defaults)
    {
        for (i = 0; controller_types[i] != NULL; i++)
        {
            g_autofree gchar *config = NULL;
            g_autofree gchar *file = NULL;
            g_autofree gchar *config_path = NULL;
            g_autoptr(GError) local = NULL;

            if (g_hash_table_contains (self->configs, controller_types[i]))
                continue;

            config = lrg_steam_input_manifest_config_to_string (self, controller_types[i]);
            file = g_strconcat (controller_types[i], ".vdf", NULL);
            config_path = g_build_filename (absolute, file, NULL);
            if (!g_file_set_contents (config_path, config, -1, &local))
            {
                g_set_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_IO,
                             "%s", local->message);
                return NULL;
            }
        }
    }

    /* chunk 3: the manifest */
    text = lrg_steam_input_manifest_to_string (self);
    path = g_build_filename (absolute, LRG_STEAM_INPUT_MANIFEST_FILE_NAME, NULL);
    {
        g_autoptr(GError) local = NULL;

        if (!g_file_set_contents (path, text, -1, &local))
        {
            g_set_error (error, LRG_STEAM_INPUT_MANIFEST_ERROR, LRG_STEAM_INPUT_MANIFEST_ERROR_IO,
                         "%s", local->message);
            return NULL;
        }
    }

    return g_steal_pointer (&path);
}
