/* test-skin-ground.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Cloth and hair lie on the skin of people with flesh where that is now, and as they did on
 * people without.
 */

#include "lrg-living-scene.h"

#include "../src/person/lrg-person-component-private.h"
#include "../src/person/lrg-person-skin-private.h"

#define STEP (1.0f / 60.0f)

static const gchar level_text[] =
	"type: level\n"
	"name: t\n"
	"materials: {living: on, flesh: %s}\n"
	"nodes:\n"
	"  - name: Floor\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    physics: {body: static, shapes: [{kind: box, half_extents: [20, 0.5, 20]}]}\n"
	"  - name: Sam\n"
	"    components:\n"
	"      - {type: person3d, props: {person-path: p.person.yaml, wait: true, body-mass: 110}}\n"
	"      - {type: living3d, props: {female: 0, rises: false}}\n"
	"%s"
	"  - name: Sheet\n"
	"    transform: {location: [%s]%s}\n"
	"    components:\n"
	"      - {type: cloth3d, props: {columns: 41, rows: 41, width: 1.2, height: 1.2, pin-edges: %s, thickness: 0.012, friction: 0.5}}\n";

static LrgWorld3D *
open_level (const gchar *dir,
            gboolean     on,
            gboolean     flesh,
            const gchar *at,
            const gchar *turn,
            const gchar *pins)
{
	g_autoptr(LrgLevelSerializer) reader = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = NULL;
	g_autofree gchar             *text = NULL;
	LrgWorld3D                   *world = lrg_world3d_new ();

	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	text = g_strdup_printf (level_text, on ? "on" : "off", flesh ? "      - {type: flesh3d, props: {female: 0, swell: 1}}\n" : "", at, turn, pins);
	G_GNUC_END_IGNORE_DEPRECATIONS
	level = lrg_level_serializer_load_from_data (reader, text, -1, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, dir, &error));
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	return world;
}

static gpointer
part_of (LrgWorld3D  *world,
         const gchar *name,
         GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return lrg_entity3d_get_component (entity, type);
}

static gchar *
sum_sheet (const gchar *dir,
           gboolean     on,
           gboolean     flesh)
{
	g_autoptr(LrgWorld3D) world = open_level (dir, on, flesh, "-0.6, 2.2, -0.6", ", rotation: [-1.5708, 0, 0]", "none");
	LrgCloth             *cloth = lrg_cloth_component_get_cloth (part_of (world, "Sheet", LRG_TYPE_CLOTH_COMPONENT));
	g_autoptr(GChecksum)  sum = g_checksum_new (G_CHECKSUM_SHA256);
	const gfloat          push[3] = { 260.0f, 0.0f, 40.0f };
	guint                 i, n;

	for (i = 0; i < 200; i++)
	{
		const gfloat *at;

		if (i == 60)
			g_assert_true (lrg_living_component_push (part_of (world, "Sam", LRG_TYPE_LIVING_COMPONENT), "chest", push, NULL));
		lrg_world3d_step (world, STEP);
		at = lrg_cloth_get_positions (cloth, &n);
		g_checksum_update (sum, (const guchar *) at, (gssize) (n * sizeof *at));
	}
	return g_strdup (g_checksum_get_string (sum));
}

/* a flesh3d that is off changes no bit of the cloth, and one that is on does */
static void
test_off (void)
{
	gchar            *dir = living_write_person ();
	g_autofree gchar *bare = sum_sheet (dir, FALSE, FALSE), *off = sum_sheet (dir, FALSE, TRUE), *none = sum_sheet (dir, TRUE, FALSE), *on = sum_sheet (dir, TRUE, TRUE);

	g_assert_cmpstr (off, ==, bare);
	g_assert_cmpstr (none, ==, bare);
	g_assert_cmpstr (on, !=, bare);
	living_remove_person (dir);
}

/* m the sheet is nearer to the skin than it is thick, at its worst corner; how many are near */
static gfloat
how_deep (LrgWorld3D *world,
          guint      *out_near,
          guint      *out_through)
{
	LrgPersonComponent *person = part_of (world, "Sam", LRG_TYPE_PERSON_COMPONENT);
	LrgFlesh           *flesh = lrg_flesh_component_get_flesh (part_of (world, "Sam", LRG_TYPE_FLESH_COMPONENT));
	LrgCloth           *cloth = lrg_cloth_component_get_cloth (part_of (world, "Sheet", LRG_TYPE_CLOTH_COMPONENT));
	const gfloat       *m = lrg_entity3d_peek_world_matrix (lrg_world3d_find_by_name (world, "Sam"));
	const gfloat       *at, *bones;
	g_autofree gfloat  *palette = NULL;
	PersonSkin         *skin;
	gfloat              worst = 0.0f;
	guint               n, i, r, c;

	g_assert_nonnull (flesh);
	skin = _lrg_person_skin_new (lrg_person_component_get_person (person), flesh, 1.0f);
	g_assert_nonnull (skin);
	bones = _lrg_person_component_get_palette (person, &n);
	palette = g_new (gfloat, 16 * n);
	for (i = 0; i < n; i++)
		for (c = 0; c < 4; c++)
			for (r = 0; r < 4; r++)
			{
				const gfloat *b = bones + 16 * i + 4 * c;

				palette[16 * i + 4 * c + r] = m[r] * b[0] + m[4 + r] * b[1] + m[8 + r] * b[2] + m[12 + r] * b[3];
			}
	_lrg_person_skin_pose (skin, palette, n, 0.0f);
	*out_near = *out_through = 0;
	at = lrg_cloth_get_positions (cloth, &n);
	for (i = 0; i + 2 < n; i += 3)
	{
		gfloat plane[4], velocity[3], deep;

		if (!_lrg_person_skin_find (skin, at + i, plane, velocity))
			continue;
		deep = plane[3] + 0.012f - (plane[0] * at[i] + plane[1] * at[i + 1] + plane[2] * at[i + 2]);
		*out_near += deep > -0.01f;
		*out_through += deep > 0.012f;
		worst = MAX (worst, deep);
	}
	_lrg_person_skin_free (skin);
	return worst;
}

/* A sheet falls on somebody who stands and is then knocked over below it: no corner of it is
 * in them, at any time. */
static void
test_lies_on (void)
{
	gchar                *dir = living_write_person ();
	g_autoptr(LrgWorld3D) world = open_level (dir, TRUE, TRUE, "-0.6, 2.1, -0.6", ", rotation: [-1.5708, 0, 0]", "none");
	const gfloat          push[3] = { 260.0f, 0.0f, 40.0f };
	gfloat                worst = 0.0f, last = 0.0f;
	guint                 i, near_by = 0, most = 0, through = 0;

	for (i = 0; i < 300; i++)
	{
		if (i == 60)
			g_assert_true (lrg_living_component_push (part_of (world, "Sam", LRG_TYPE_LIVING_COMPONENT), "chest", push, NULL));
		lrg_world3d_step (world, STEP);
		if (i > 5 && i % 10 == 0)
		{
			last = how_deep (world, &near_by, &through);
			g_test_message ("step %u: %u near, %u through, worst %.1f mm", i, near_by, through, 1000.0f * last);
			worst = MAX (worst, last);
			most = MAX (most, near_by);
		}
	}
	g_test_message ("up to %u corners of the sheet lie on them; at worst %.1f mm nearer than it is thick, at last %.1f mm", most, 1000.0f * worst, 1000.0f * last);
	g_assert_cmpuint (most, >, 150);
	/* thick by 12 mm: the skin itself is never through */
	g_assert_cmpfloat (worst, <, 0.012f);
	g_assert_cmpfloat (last, <, 0.004f);
	living_remove_person (dir);
}

/* a blanket on somebody who lies there with a belly: it follows it */
static void
test_blanket (void)
{
	gchar                *dir = living_write_person ();
	g_autoptr(LrgWorld3D) world = open_level (dir, TRUE, TRUE, "-6, 3, -6", ", rotation: [-1.5708, 0, 0]", "none");
	LrgEntity3D          *sheet = lrg_world3d_find_by_name (world, "Sheet");
	const gfloat          push[3] = { 260.0f, 0.0f, 40.0f };
	gfloat                at[3] = { 0.0f, 0.0f, 0.0f }, worst = 0.0f, took = 0.0f;
	guint                 i, near_by, through, through_ever = 0;
	gint64                begun;

	for (i = 0; i < 240; i++)
	{
		if (i == 5)
			g_assert_true (lrg_living_component_push (part_of (world, "Sam", LRG_TYPE_LIVING_COMPONENT), "chest", push, NULL));
		lrg_world3d_step (world, STEP);
	}
	g_assert_true (lrg_person_component_get_bone_position (part_of (world, "Sam", LRG_TYPE_PERSON_COMPONENT), "spine", at));
	g_assert_cmpfloat (at[1], <, 0.5f);
	lrg_entity3d_set_position_xyz (sheet, at[0] - 0.6f, at[1] + 0.4f, at[2] - 0.6f);
	lrg_cloth_component_reset (part_of (world, "Sheet", LRG_TYPE_CLOTH_COMPONENT));
	begun = g_get_monotonic_time ();
	for (i = 0; i < 180; i++)
	{
		gfloat now;

		lrg_world3d_step (world, STEP);
		if (i % 10 != 0)
			continue;
		took += (gfloat) (g_get_monotonic_time () - begun) / 1000.0f;
		now = how_deep (world, &near_by, &through);
		worst = MAX (worst, now);
		through_ever += through;
		begun = g_get_monotonic_time ();
	}
	g_test_message ("%u corners of the blanket lie on them, at worst %.1f mm nearer than it is thick; %.2f ms a step of all", near_by, 1000.0f * worst, took / 171.0f);
	g_assert_cmpuint (near_by, >, 200);
	g_assert_cmpuint (through_ever, ==, 0);
	living_remove_person (dir);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/skin-ground/off", test_off);
	g_test_add_func ("/skin-ground/lies-on", test_lies_on);
	g_test_add_func ("/skin-ground/blanket", test_blanket);
	return g_test_run ();
}
