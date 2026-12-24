/* test-save.c
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Unit tests for the save module.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include <gio/gio.h>

/* ==========================================================================
 * Test Saveable Implementation
 * ========================================================================== */

#define TEST_TYPE_SAVEABLE_OBJECT (test_saveable_object_get_type ())
G_DECLARE_FINAL_TYPE (TestSaveableObject, test_saveable_object, TEST, SAVEABLE_OBJECT, GObject)

struct _TestSaveableObject
{
    GObject  parent_instance;
    gchar   *name;
    gint     score;
    gdouble  health;
    gboolean alive;
    const gchar *id;        /* nullable: another save id */
    GString     *calls;     /* nullable: every call, for all objects */
};

static void test_saveable_iface_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (TestSaveableObject, test_saveable_object, G_TYPE_OBJECT,
                                G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE,
                                                       test_saveable_iface_init))

static void
test_saveable_object_finalize (GObject *object)
{
    TestSaveableObject *self = TEST_SAVEABLE_OBJECT (object);

    g_free (self->name);

    G_OBJECT_CLASS (test_saveable_object_parent_class)->finalize (object);
}

static void
test_saveable_object_class_init (TestSaveableObjectClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);

    object_class->finalize = test_saveable_object_finalize;
}

static void
test_saveable_object_init (TestSaveableObject *self)
{
    self->name = g_strdup ("Default");
    self->score = 0;
    self->health = 100.0;
    self->alive = TRUE;
}

static void
test_saveable_note (LrgSaveable *saveable,
                    const gchar *what)
{
    TestSaveableObject *self = TEST_SAVEABLE_OBJECT (saveable);

    if (self->calls != NULL)
        g_string_append (self->calls, what);
}

static const gchar *
test_saveable_get_save_id (LrgSaveable *saveable)
{
    TestSaveableObject *self = TEST_SAVEABLE_OBJECT (saveable);

    return self->id != NULL ? self->id : "test-object";
}

static gboolean
test_saveable_save (LrgSaveable     *saveable,
                    LrgSaveContext  *context,
                    GError         **error)
{
    TestSaveableObject *self = TEST_SAVEABLE_OBJECT (saveable);

    test_saveable_note (saveable, "s");
    lrg_save_context_write_string (context, "name", self->name);
    lrg_save_context_write_int (context, "score", self->score);
    lrg_save_context_write_double (context, "health", self->health);
    lrg_save_context_write_boolean (context, "alive", self->alive);

    return TRUE;
}

static gboolean
test_saveable_load (LrgSaveable     *saveable,
                    LrgSaveContext  *context,
                    GError         **error)
{
    TestSaveableObject *self = TEST_SAVEABLE_OBJECT (saveable);
    const gchar        *name;

    test_saveable_note (saveable, "l");
    name = lrg_save_context_read_string (context, "name", "Unknown");
    g_free (self->name);
    self->name = g_strdup (name);

    self->score = (gint) lrg_save_context_read_int (context, "score", 0);
    self->health = lrg_save_context_read_double (context, "health", 100.0);
    self->alive = lrg_save_context_read_boolean (context, "alive", TRUE);

    return TRUE;
}

static void
test_saveable_begin_save (LrgSaveable *saveable)
{
    test_saveable_note (saveable, "(");
}

static void
test_saveable_end_save (LrgSaveable *saveable)
{
    test_saveable_note (saveable, ")");
}

static void
test_saveable_begin_load (LrgSaveable *saveable)
{
    test_saveable_note (saveable, "[");
}

static void
test_saveable_end_load (LrgSaveable *saveable)
{
    test_saveable_note (saveable, "]");
}

static void
test_saveable_iface_init (LrgSaveableInterface *iface)
{
    iface->get_save_id = test_saveable_get_save_id;
    iface->save = test_saveable_save;
    iface->load = test_saveable_load;
    iface->begin_save = test_saveable_begin_save;
    iface->end_save = test_saveable_end_save;
    iface->begin_load = test_saveable_begin_load;
    iface->end_load = test_saveable_end_load;
}

static TestSaveableObject *
test_saveable_object_new (void)
{
    return g_object_new (TEST_TYPE_SAVEABLE_OBJECT, NULL);
}

/* ==========================================================================
 * Test Fixtures
 * ========================================================================== */

typedef struct
{
    LrgSaveContext *context;
} SaveContextFixture;

typedef struct
{
    LrgSaveManager     *manager;
    TestSaveableObject *object;
    gchar              *temp_dir;
} SaveManagerFixture;

static void
save_context_fixture_setup (SaveContextFixture *fixture,
                            gconstpointer       user_data)
{
    fixture->context = lrg_save_context_new_for_save ();
}

static void
save_context_fixture_teardown (SaveContextFixture *fixture,
                               gconstpointer       user_data)
{
    g_clear_object (&fixture->context);
}

static void
save_manager_fixture_setup (SaveManagerFixture *fixture,
                            gconstpointer       user_data)
{
    fixture->manager = lrg_save_manager_new ();
    fixture->object = test_saveable_object_new ();
    fixture->temp_dir = g_dir_make_tmp ("libregnum-save-test-XXXXXX", NULL);

    lrg_save_manager_set_save_directory (fixture->manager, fixture->temp_dir);
}

static void
save_manager_fixture_teardown (SaveManagerFixture *fixture,
                               gconstpointer       user_data)
{
    g_autoptr(GDir) dir = NULL;
    const gchar    *filename;

    /* Clean up temp files */
    if (fixture->temp_dir != NULL)
    {
        dir = g_dir_open (fixture->temp_dir, 0, NULL);
        if (dir != NULL)
        {
            while ((filename = g_dir_read_name (dir)) != NULL)
            {
                g_autofree gchar *path = g_build_filename (fixture->temp_dir,
                                                            filename, NULL);
                g_remove (path);
            }
        }
        g_rmdir (fixture->temp_dir);
        g_free (fixture->temp_dir);
    }

    g_clear_object (&fixture->object);
    g_clear_object (&fixture->manager);
}

/* ==========================================================================
 * Test Cases - Save Context
 * ========================================================================== */

static void
test_save_context_new_for_save (SaveContextFixture *fixture,
                                gconstpointer       user_data)
{
    g_assert_nonnull (fixture->context);
    g_assert_cmpint (lrg_save_context_get_mode (fixture->context), ==,
                     LRG_SAVE_CONTEXT_MODE_SAVE);
}

static void
test_save_context_version (SaveContextFixture *fixture,
                           gconstpointer       user_data)
{
    g_assert_cmpuint (lrg_save_context_get_version (fixture->context), ==, 1);

    lrg_save_context_set_version (fixture->context, 5);
    g_assert_cmpuint (lrg_save_context_get_version (fixture->context), ==, 5);
}

static void
test_save_context_write_read_roundtrip (void)
{
    g_autoptr(LrgSaveContext) save_ctx = NULL;
    g_autoptr(LrgSaveContext) load_ctx = NULL;
    g_autofree gchar         *yaml_str = NULL;
    g_autoptr(GError)         error = NULL;

    /* Create save context and write values */
    save_ctx = lrg_save_context_new_for_save ();
    lrg_save_context_begin_section (save_ctx, "player");
    lrg_save_context_write_string (save_ctx, "name", "Hero");
    lrg_save_context_write_int (save_ctx, "level", 42);
    lrg_save_context_write_double (save_ctx, "experience", 1234.56);
    lrg_save_context_write_boolean (save_ctx, "is_active", TRUE);
    lrg_save_context_end_section (save_ctx);

    /* Generate YAML string */
    yaml_str = lrg_save_context_to_string (save_ctx, &error);
    g_assert_no_error (error);
    g_assert_nonnull (yaml_str);

    /* Load from the generated YAML */
    load_ctx = lrg_save_context_new_for_load (yaml_str, &error);
    g_assert_no_error (error);
    g_assert_nonnull (load_ctx);

    /* Verify we can enter the section and read values back */
    g_assert_true (lrg_save_context_has_section (load_ctx, "player"));
    g_assert_true (lrg_save_context_enter_section (load_ctx, "player"));

    g_assert_cmpstr (lrg_save_context_read_string (load_ctx, "name", NULL), ==, "Hero");
    g_assert_cmpint (lrg_save_context_read_int (load_ctx, "level", 0), ==, 42);
    g_assert_cmpfloat_with_epsilon (lrg_save_context_read_double (load_ctx, "experience", 0.0),
                                    1234.56, 0.01);
    g_assert_true (lrg_save_context_read_boolean (load_ctx, "is_active", FALSE));

    lrg_save_context_leave_section (load_ctx);
}

static void
test_save_context_default_values (void)
{
    g_autoptr(LrgSaveContext) save_ctx = NULL;
    g_autoptr(LrgSaveContext) load_ctx = NULL;
    g_autofree gchar         *yaml_str = NULL;
    g_autoptr(GError)         error = NULL;

    /* Create minimal save context */
    save_ctx = lrg_save_context_new_for_save ();
    lrg_save_context_begin_section (save_ctx, "empty");
    lrg_save_context_end_section (save_ctx);

    yaml_str = lrg_save_context_to_string (save_ctx, &error);
    g_assert_no_error (error);

    load_ctx = lrg_save_context_new_for_load (yaml_str, &error);
    g_assert_no_error (error);

    g_assert_true (lrg_save_context_enter_section (load_ctx, "empty"));

    /* Check that missing keys return defaults */
    g_assert_cmpstr (lrg_save_context_read_string (load_ctx, "missing", "default"), ==, "default");
    g_assert_cmpint (lrg_save_context_read_int (load_ctx, "missing", 99), ==, 99);
    g_assert_cmpfloat (lrg_save_context_read_double (load_ctx, "missing", 3.14), ==, 3.14);
    g_assert_false (lrg_save_context_read_boolean (load_ctx, "missing", FALSE));

    lrg_save_context_leave_section (load_ctx);
}

static void
test_save_context_has_key (void)
{
    g_autoptr(LrgSaveContext) save_ctx = NULL;
    g_autoptr(LrgSaveContext) load_ctx = NULL;
    g_autofree gchar         *yaml_str = NULL;
    g_autoptr(GError)         error = NULL;

    save_ctx = lrg_save_context_new_for_save ();
    lrg_save_context_begin_section (save_ctx, "data");
    lrg_save_context_write_string (save_ctx, "exists", "value");
    lrg_save_context_end_section (save_ctx);

    yaml_str = lrg_save_context_to_string (save_ctx, &error);
    g_assert_no_error (error);

    load_ctx = lrg_save_context_new_for_load (yaml_str, &error);
    g_assert_no_error (error);

    g_assert_true (lrg_save_context_enter_section (load_ctx, "data"));
    g_assert_true (lrg_save_context_has_key (load_ctx, "exists"));
    g_assert_false (lrg_save_context_has_key (load_ctx, "not_exists"));
    lrg_save_context_leave_section (load_ctx);
}

/* ==========================================================================
 * Test Cases - Save Game
 * ========================================================================== */

static void
test_save_game_new (void)
{
    g_autoptr(LrgSaveGame) save = NULL;

    save = lrg_save_game_new ("slot1");
    g_assert_nonnull (save);
    g_assert_cmpstr (lrg_save_game_get_slot_name (save), ==, "slot1");
}

static void
test_save_game_display_name (void)
{
    g_autoptr(LrgSaveGame) save = NULL;

    save = lrg_save_game_new ("slot1");

    g_assert_null (lrg_save_game_get_display_name (save));

    lrg_save_game_set_display_name (save, "My Save Game");
    g_assert_cmpstr (lrg_save_game_get_display_name (save), ==, "My Save Game");
}

static void
test_save_game_timestamp (void)
{
    g_autoptr(LrgSaveGame) save = NULL;
    GDateTime             *ts;

    save = lrg_save_game_new ("slot1");

    g_assert_null (lrg_save_game_get_timestamp (save));

    lrg_save_game_update_timestamp (save);
    ts = lrg_save_game_get_timestamp (save);
    g_assert_nonnull (ts);
}

static void
test_save_game_playtime (void)
{
    g_autoptr(LrgSaveGame) save = NULL;

    save = lrg_save_game_new ("slot1");

    g_assert_cmpfloat (lrg_save_game_get_playtime (save), ==, 0.0);

    lrg_save_game_set_playtime (save, 3600.0);
    g_assert_cmpfloat (lrg_save_game_get_playtime (save), ==, 3600.0);

    lrg_save_game_add_playtime (save, 60.0);
    g_assert_cmpfloat (lrg_save_game_get_playtime (save), ==, 3660.0);
}

static void
test_save_game_custom_data (void)
{
    g_autoptr(LrgSaveGame) save = NULL;

    save = lrg_save_game_new ("slot1");

    /* String custom data */
    g_assert_null (lrg_save_game_get_custom_string (save, "level"));
    lrg_save_game_set_custom_string (save, "level", "Dungeon 5");
    g_assert_cmpstr (lrg_save_game_get_custom_string (save, "level"), ==, "Dungeon 5");

    /* Integer custom data */
    g_assert_cmpint (lrg_save_game_get_custom_int (save, "coins", 0), ==, 0);
    lrg_save_game_set_custom_int (save, "coins", 500);
    g_assert_cmpint (lrg_save_game_get_custom_int (save, "coins", 0), ==, 500);
}

/* ==========================================================================
 * Test Cases - Save Manager
 * ========================================================================== */

static void
test_save_manager_new (SaveManagerFixture *fixture,
                       gconstpointer       user_data)
{
    g_assert_nonnull (fixture->manager);
}

static void
test_save_manager_save_directory (SaveManagerFixture *fixture,
                                  gconstpointer       user_data)
{
    g_assert_cmpstr (lrg_save_manager_get_save_directory (fixture->manager),
                     ==, fixture->temp_dir);
}

static void
test_save_manager_register (SaveManagerFixture *fixture,
                            gconstpointer       user_data)
{
    /* Register should not crash */
    lrg_save_manager_register (fixture->manager, LRG_SAVEABLE (fixture->object));

    /* Unregister should work */
    lrg_save_manager_unregister (fixture->manager, LRG_SAVEABLE (fixture->object));
}

static void
test_save_manager_save_load (SaveManagerFixture *fixture,
                             gconstpointer       user_data)
{
    g_autoptr(GError) error = NULL;
    gboolean          result;

    /* Set up test data */
    g_free (fixture->object->name);
    fixture->object->name = g_strdup ("TestPlayer");
    fixture->object->score = 9999;
    fixture->object->health = 75.5;
    fixture->object->alive = TRUE;

    /* Register and save */
    lrg_save_manager_register (fixture->manager, LRG_SAVEABLE (fixture->object));

    result = lrg_save_manager_save (fixture->manager, "test-slot", &error);
    g_assert_no_error (error);
    g_assert_true (result);

    /* Verify slot exists */
    g_assert_true (lrg_save_manager_slot_exists (fixture->manager, "test-slot"));

    /* Modify the object */
    g_free (fixture->object->name);
    fixture->object->name = g_strdup ("Modified");
    fixture->object->score = 0;
    fixture->object->health = 0.0;
    fixture->object->alive = FALSE;

    /* Load and verify restoration */
    result = lrg_save_manager_load (fixture->manager, "test-slot", &error);
    g_assert_no_error (error);
    g_assert_true (result);

    g_assert_cmpstr (fixture->object->name, ==, "TestPlayer");
    g_assert_cmpint (fixture->object->score, ==, 9999);
    g_assert_cmpfloat_with_epsilon (fixture->object->health, 75.5, 0.01);
    g_assert_true (fixture->object->alive);
}

static void
test_save_manager_slot_not_found (SaveManagerFixture *fixture,
                                  gconstpointer       user_data)
{
    g_autoptr(GError) error = NULL;
    gboolean          result;

    result = lrg_save_manager_load (fixture->manager, "nonexistent", &error);
    g_assert_false (result);
    g_assert_error (error, LRG_SAVE_ERROR, LRG_SAVE_ERROR_NOT_FOUND);
}

static void
test_save_manager_delete_save (SaveManagerFixture *fixture,
                               gconstpointer       user_data)
{
    g_autoptr(GError) error = NULL;
    gboolean          result;

    /* Register and save first */
    lrg_save_manager_register (fixture->manager, LRG_SAVEABLE (fixture->object));
    result = lrg_save_manager_save (fixture->manager, "to-delete", &error);
    g_assert_no_error (error);
    g_assert_true (result);

    g_assert_true (lrg_save_manager_slot_exists (fixture->manager, "to-delete"));

    /* Delete */
    result = lrg_save_manager_delete_save (fixture->manager, "to-delete", &error);
    g_assert_no_error (error);
    g_assert_true (result);

    g_assert_false (lrg_save_manager_slot_exists (fixture->manager, "to-delete"));
}

static void
test_save_manager_list_saves (SaveManagerFixture *fixture,
                              gconstpointer       user_data)
{
    g_autoptr(GError) error = NULL;
    GList            *saves;

    lrg_save_manager_register (fixture->manager, LRG_SAVEABLE (fixture->object));

    /* Save to multiple slots */
    lrg_save_manager_save (fixture->manager, "slot1", &error);
    lrg_save_manager_save (fixture->manager, "slot2", &error);
    lrg_save_manager_save (fixture->manager, "slot3", &error);

    saves = lrg_save_manager_list_saves (fixture->manager);
    g_assert_cmpuint (g_list_length (saves), ==, 3);

    g_list_free_full (saves, g_object_unref);
}

static void
test_save_manager_get_save (SaveManagerFixture *fixture,
                            gconstpointer       user_data)
{
    g_autoptr(GError)     error = NULL;
    g_autoptr(LrgSaveGame) save = NULL;

    lrg_save_manager_register (fixture->manager, LRG_SAVEABLE (fixture->object));
    lrg_save_manager_save (fixture->manager, "my-save", &error);

    save = lrg_save_manager_get_save (fixture->manager, "my-save");
    g_assert_nonnull (save);
    g_assert_cmpstr (lrg_save_game_get_slot_name (save), ==, "my-save");
}

/* ==========================================================================
 * Test Cases - Saveable Interface
 * ========================================================================== */

static void
test_saveable_interface (void)
{
    g_autoptr(TestSaveableObject) obj = NULL;

    obj = test_saveable_object_new ();

    g_assert_true (LRG_IS_SAVEABLE (obj));
    g_assert_cmpstr (lrg_saveable_get_save_id (LRG_SAVEABLE (obj)), ==, "test-object");
}

/* Objects that depend on others hear before the first and after the last
 * one is saved or loaded. */
static void
test_save_manager_hooks (SaveManagerFixture *fixture,
                         gconstpointer       user_data)
{
    g_autoptr(TestSaveableObject) other = test_saveable_object_new ();
    g_autoptr(GString) calls = g_string_new (NULL);

    fixture->object->calls = other->calls = calls;
    other->id = "other-object";
    lrg_save_manager_register (fixture->manager, LRG_SAVEABLE (fixture->object));
    lrg_save_manager_register (fixture->manager, LRG_SAVEABLE (other));
    g_assert_true (lrg_save_manager_save (fixture->manager, "slot", NULL));
    g_assert_cmpstr (calls->str, ==, "((ss))");
    g_string_truncate (calls, 0);
    g_assert_true (lrg_save_manager_load (fixture->manager, "slot", NULL));
    g_assert_cmpstr (calls->str, ==, "[[ll]]");
    fixture->object->calls = other->calls = NULL;
}

/* A game with a save format of its own makes the same calls itself; objects
 * that do not care need not have the methods. */
static void
test_saveable_hooks (void)
{
    g_autoptr(TestSaveableObject) obj = test_saveable_object_new ();
    g_autoptr(LrgAchievementManager) plain = lrg_achievement_manager_new ();
    g_autoptr(GString) calls = g_string_new (NULL);
    LrgSaveable *all[2];
    guint i;

    g_assert_true (LRG_IS_SAVEABLE (plain));
    g_assert_null (LRG_SAVEABLE_GET_IFACE (LRG_SAVEABLE (plain))->begin_save);
    obj->calls = calls;
    all[0] = LRG_SAVEABLE (obj);
    all[1] = LRG_SAVEABLE (plain);
    for (i = 0; i < G_N_ELEMENTS (all); i++)
    {
        lrg_saveable_begin_save (all[i]);
        lrg_saveable_end_save (all[i]);
        lrg_saveable_begin_load (all[i]);
        lrg_saveable_end_load (all[i]);
    }
    g_assert_cmpstr (calls->str, ==, "()[]");
    obj->calls = NULL;
}

/* ==========================================================================
 * Main
 * ========================================================================== */

static void
test_save_manager_corrupt_metadata (void)
{
    g_autoptr(LrgSaveManager) manager = lrg_save_manager_new ();
    g_autofree gchar *directory = g_dir_make_tmp ("lrg-save-corrupt-XXXXXX", NULL);
    g_autofree gchar *path = g_build_filename (directory, "broken.yaml", NULL);
    GList *saves;

    lrg_save_manager_set_save_directory (manager, directory);
    g_assert_true (g_file_set_contents (path, "broken: [", -1, NULL));
    g_assert_null (lrg_save_manager_get_save (manager, "broken"));
    saves = lrg_save_manager_list_saves (manager);
    g_assert_null (saves);
    g_assert_cmpint (g_remove (path), ==, 0);
    g_assert_cmpint (g_rmdir (directory), ==, 0);
}


static void
test_save_manager_description (void)
{
    g_autoptr(LrgSaveManager) manager = lrg_save_manager_new ();
    g_autofree gchar *directory = g_dir_make_tmp ("lrg-save-description-XXXXXX", NULL);
    g_autoptr(LrgSaveGame) save = NULL;
    g_autoptr(GError) error = NULL;

    g_assert_nonnull (directory);
    lrg_save_manager_set_save_directory (manager, directory);
    g_assert_true (lrg_save_manager_save_with_description (manager, "slot", "Before boss", &error));
    g_assert_no_error (error);
    save = lrg_save_manager_get_save (manager, "slot");
    g_assert_nonnull (save);
    g_assert_cmpstr (lrg_save_game_get_display_name (save), ==, "Before boss");
    g_assert_true (lrg_save_manager_delete_save (manager, "slot", &error));
    g_assert_no_error (error);
    g_assert_cmpint (g_rmdir (directory), ==, 0);
}


static void
test_save_version_validation (void)
{
    const gchar *invalid[] = { "0", "-1", "4294967296", "184467440737095516160",
                              "1.5", "1e2", "true", "null", "[]", "{}", "''",
                              "' 2'", "'2junk'", "+2" };
    guint i;

    for (i = 0; i < G_N_ELEMENTS (invalid); i++)
    {
        g_autofree gchar *yaml = g_strdup_printf ("version: %s\n", invalid[i]);
        g_autoptr(GError) error = NULL;
        g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_load (yaml, &error);

        g_assert_null (context);
        g_assert_error (error, LRG_SAVE_ERROR, LRG_SAVE_ERROR_CORRUPT);
    }
    {
        g_autoptr(LrgSaveContext) legacy = lrg_save_context_new_for_load ("metadata: {}\n", NULL);
        g_autoptr(LrgSaveContext) maximum = lrg_save_context_new_for_load ("version: 4294967295\n", NULL);
        g_autoptr(LrgSaveContext) quoted = lrg_save_context_new_for_load ("version: '2'\n", NULL);

        g_assert_nonnull (legacy);
        g_assert_cmpuint (lrg_save_context_get_version (legacy), ==, 1);
        g_assert_nonnull (maximum);
        g_assert_cmpuint (lrg_save_context_get_version (maximum), ==, G_MAXUINT);
        g_assert_nonnull (quoted);
        g_assert_cmpuint (lrg_save_context_get_version (quoted), ==, 2);
    }
}

static void
on_version_load_completed (LrgSaveManager *manager, const gchar *slot,
                           gboolean success, gpointer data)
{
    guint *failures = data;

    if (!success)
        (*failures)++;
}

static void
test_save_version_compatibility (SaveManagerFixture *fixture, gconstpointer data)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *path = g_build_filename (fixture->temp_dir, "future.yaml", NULL);
    g_autofree gchar *before = NULL;
    g_autofree gchar *after = NULL;
    guint failures = 0;

    lrg_save_manager_register (fixture->manager, LRG_SAVEABLE (fixture->object));
    lrg_save_manager_set_save_version (fixture->manager, 2);
    fixture->object->score = 123;
    g_assert_true (lrg_save_manager_save (fixture->manager, "future", &error));
    g_assert_no_error (error);
    g_assert_true (g_file_get_contents (path, &before, NULL, &error));
    g_assert_no_error (error);
    fixture->object->score = 999;
    lrg_save_manager_set_save_version (fixture->manager, 1);
    g_signal_connect (fixture->manager, "load-completed", G_CALLBACK (on_version_load_completed), &failures);
    g_assert_false (lrg_save_manager_load (fixture->manager, "future", &error));
    g_assert_error (error, LRG_SAVE_ERROR, LRG_SAVE_ERROR_VERSION_MISMATCH);
    g_clear_error (&error);
    g_assert_cmpint (fixture->object->score, ==, 999);
    g_assert_cmpuint (failures, ==, 1);
    g_assert_true (g_file_get_contents (path, &after, NULL, &error));
    g_assert_no_error (error);
    g_assert_cmpstr (before, ==, after);

    lrg_save_manager_set_save_version (fixture->manager, 2);
    g_assert_true (lrg_save_manager_load (fixture->manager, "future", &error));
    g_assert_no_error (error);
    g_assert_cmpint (fixture->object->score, ==, 123);
    fixture->object->score = 999;
    lrg_save_manager_set_save_version (fixture->manager, 3);
    g_assert_true (lrg_save_manager_load (fixture->manager, "future", &error));
    g_assert_no_error (error);
    g_assert_cmpint (fixture->object->score, ==, 123);
    g_assert_cmpuint (failures, ==, 1);
    g_signal_handlers_disconnect_by_data (fixture->manager, &failures);
}


/* save-completed counter for the background-save tests */
static void
on_save_completed_count (LrgSaveManager *manager,
                         const gchar    *slot_name,
                         gboolean        success,
                         gpointer        user_data)
{
    gint *counts = user_data;

    if (success)
        counts[0]++;
    else
        counts[1]++;
}

/* A background save writes the same file a synchronous one would, in
 * order, and reports through save-completed once flushed. */
static void
test_save_manager_background (SaveManagerFixture *fixture,
                              gconstpointer       user_data)
{
    g_autoptr(GError) error = NULL;
    gint              counts[2] = { 0, 0 };
    gint              i;

    lrg_save_manager_register (fixture->manager, LRG_SAVEABLE (fixture->object));
    g_signal_connect (fixture->manager, "save-completed",
                      G_CALLBACK (on_save_completed_count), counts);

    /* Several queued saves of one slot: the last state must win. */
    for (i = 1; i <= 5; i++)
    {
        fixture->object->score = i * 100;
        g_assert_true (lrg_save_manager_save_in_background (fixture->manager,
                                                            "bg-slot", "Auto",
                                                            &error));
        g_assert_no_error (error);
    }

    g_assert_true (lrg_save_manager_flush (fixture->manager, &error));
    g_assert_no_error (error);
    g_assert_false (lrg_save_manager_is_saving (fixture->manager));
    g_assert_cmpint (counts[0], ==, 5);
    g_assert_cmpint (counts[1], ==, 0);

    fixture->object->score = 0;
    g_assert_true (lrg_save_manager_load (fixture->manager, "bg-slot", &error));
    g_assert_no_error (error);
    g_assert_cmpint (fixture->object->score, ==, 500);

    /* The description reaches the file like the synchronous path's. */
    {
        g_autoptr(LrgSaveGame) save = lrg_save_manager_get_save (fixture->manager, "bg-slot");

        g_assert_nonnull (save);
        g_assert_cmpstr (lrg_save_game_get_display_name (save), ==, "Auto");
    }
}

/* A synchronous load right after a background save sees the new state
 * (it waits for the writer), and a write failure surfaces at flush. */
static void
test_save_manager_background_ordering (SaveManagerFixture *fixture,
                                       gconstpointer       user_data)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *blocker = NULL;
    gint              counts[2] = { 0, 0 };
    GLogLevelFlags    fatal_mask;

    lrg_save_manager_register (fixture->manager, LRG_SAVEABLE (fixture->object));
    g_signal_connect (fixture->manager, "save-completed",
                      G_CALLBACK (on_save_completed_count), counts);

    fixture->object->score = 42;
    g_assert_true (lrg_save_manager_save_in_background (fixture->manager,
                                                        "order", NULL, &error));
    fixture->object->score = 0;
    g_assert_true (lrg_save_manager_load (fixture->manager, "order", &error));
    g_assert_no_error (error);
    g_assert_cmpint (fixture->object->score, ==, 42);
    g_assert_cmpint (counts[0], ==, 1);

    /* A directory where the slot file should go makes the write fail. */
    blocker = g_build_filename (fixture->temp_dir, "blocked.yaml", NULL);
    g_assert_cmpint (g_mkdir_with_parents (blocker, 0755), ==, 0);
    /* The failure warnings come from another thread, where neither
     * g_test_expect_message() nor a fatal handler applies: make warnings
     * non-fatal for this test. */
    fatal_mask = g_log_set_always_fatal (G_LOG_FATAL_MASK);
    g_assert_true (lrg_save_manager_save_in_background (fixture->manager,
                                                        "blocked", NULL, &error));
    g_assert_false (lrg_save_manager_flush (fixture->manager, &error));
    g_assert_nonnull (error);
    g_assert_cmpint (counts[1], ==, 1);
    g_log_set_always_fatal (fatal_mask);
    g_rmdir (blocker);

    /* The error was consumed: the next flush is clean. */
    g_clear_error (&error);
    g_assert_true (lrg_save_manager_flush (fixture->manager, &error));
    g_assert_no_error (error);
}

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, NULL);
    g_test_add_func ("/save/manager/description", test_save_manager_description);
    g_test_add_func ("/save/manager/corrupt-metadata", test_save_manager_corrupt_metadata);

    /* Save Context tests */
    g_test_add ("/save/context/new-for-save",
                SaveContextFixture, NULL,
                save_context_fixture_setup,
                test_save_context_new_for_save,
                save_context_fixture_teardown);

    g_test_add ("/save/context/version",
                SaveContextFixture, NULL,
                save_context_fixture_setup,
                test_save_context_version,
                save_context_fixture_teardown);

    g_test_add_func ("/save/context/write-read-roundtrip",
                     test_save_context_write_read_roundtrip);

    g_test_add_func ("/save/context/default-values",
                     test_save_context_default_values);

    g_test_add_func ("/save/context/has-key",
                     test_save_context_has_key);

    /* Save Game tests */
    g_test_add_func ("/save/game/new", test_save_game_new);
    g_test_add_func ("/save/game/display-name", test_save_game_display_name);
    g_test_add_func ("/save/game/timestamp", test_save_game_timestamp);
    g_test_add_func ("/save/game/playtime", test_save_game_playtime);
    g_test_add_func ("/save/game/custom-data", test_save_game_custom_data);

    /* Save Manager tests */
    g_test_add ("/save/manager/new",
                SaveManagerFixture, NULL,
                save_manager_fixture_setup,
                test_save_manager_new,
                save_manager_fixture_teardown);

    g_test_add ("/save/manager/save-directory",
                SaveManagerFixture, NULL,
                save_manager_fixture_setup,
                test_save_manager_save_directory,
                save_manager_fixture_teardown);

    g_test_add ("/save/manager/register",
                SaveManagerFixture, NULL,
                save_manager_fixture_setup,
                test_save_manager_register,
                save_manager_fixture_teardown);

    g_test_add ("/save/manager/save-load",
                SaveManagerFixture, NULL,
                save_manager_fixture_setup,
                test_save_manager_save_load,
                save_manager_fixture_teardown);

    g_test_add ("/save/manager/slot-not-found",
                SaveManagerFixture, NULL,
                save_manager_fixture_setup,
                test_save_manager_slot_not_found,
                save_manager_fixture_teardown);

    g_test_add ("/save/manager/delete-save",
                SaveManagerFixture, NULL,
                save_manager_fixture_setup,
                test_save_manager_delete_save,
                save_manager_fixture_teardown);

    g_test_add ("/save/manager/list-saves",
                SaveManagerFixture, NULL,
                save_manager_fixture_setup,
                test_save_manager_list_saves,
                save_manager_fixture_teardown);

    g_test_add ("/save/manager/get-save",
                SaveManagerFixture, NULL,
                save_manager_fixture_setup,
                test_save_manager_get_save,
                save_manager_fixture_teardown);

    /* Saveable Interface tests */
    g_test_add_func ("/save/interface/basic", test_saveable_interface);

    g_test_add ("/save/manager/background",
                SaveManagerFixture, NULL,
                save_manager_fixture_setup,
                test_save_manager_background,
                save_manager_fixture_teardown);

    g_test_add ("/save/manager/background-ordering",
                SaveManagerFixture, NULL,
                save_manager_fixture_setup,
                test_save_manager_background_ordering,
                save_manager_fixture_teardown);

    g_test_add_func ("/save/context/version-validation", test_save_version_validation);
    g_test_add ("/save/manager/version-compatibility", SaveManagerFixture, NULL,
                save_manager_fixture_setup, test_save_version_compatibility,
                save_manager_fixture_teardown);
    g_test_add_func ("/save/interface/hooks", test_saveable_hooks);
    g_test_add ("/save/manager/hooks", SaveManagerFixture, NULL,
                save_manager_fixture_setup, test_save_manager_hooks,
                save_manager_fixture_teardown);

    return g_test_run ();
}
