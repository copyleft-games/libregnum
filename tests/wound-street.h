/* wound-street.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * People in a level who are shot at, for the tests of wounds.
 */

#pragma once

#include <libregnum.h>
#include <glib/gstdio.h>
#include <string.h>

static gchar *folder;

/* A sleeve and an arm, coarse, over the bones of the examples. */
static const gchar *const files[][2] = {
	{ "sleeve.shape.yaml", "version: 1\nshape:\n  type: union\n  children:\n"
	                       "    - {type: round-cone, from: [-0.022, 1.394, -0.176], to: [-0.022, 1.200, -0.322], radius: 0.066, radius2: 0.062, color: [0.8, 0.8, 0.8]}\n" },
	{ "sleeve.mesh.yaml", "shape: sleeve.shape.yaml\ncell-size: 0.012\n" },
	{ "arm.shape.yaml", "version: 1\nshape:\n  type: union\n  children:\n"
	                    "    - {type: round-cone, from: [-0.022, 1.175, -0.341], to: [0.004, 0.900, -0.500], radius: 0.043, radius2: 0.026, color: [0.8, 0.6, 0.5]}\n" },
	{ "arm.mesh.yaml", "shape: arm.shape.yaml\ncell-size: 0.012\n" },
	{ "skin.rmat", "version: 1\nname: skin\n" },
	{ "cloth.rmat", "version: 1\nname: cloth\n" },
	{ "plain.texture.yaml", "version: 1\nname: plain\nnodes:\n  - {id: out, type: pbr_output, inputs: {albedo: [0.8, 0.8, 0.8], roughness: 0.8}}\n" },
	{ "somebody.outfit.yaml", "version: 1\nworn:\n  - {name: shirt, layers: cotton 0.25 mm, covers: chest belly shoulder* upper-arm*, part: sleeve}\n" }
};

/* @painted: their parts have pictures, which stains are painted into. */
G_GNUC_UNUSED static void
write_person (gboolean painted)
{
	const gchar      *look = painted ? ", texture: plain.texture.yaml, texture_size: 256" : "";
	g_autofree gchar *rig = g_canonicalize_filename ("../examples/data/photoreal-game/people/person.rig.yaml", NULL);
	g_autofree gchar *person = g_strdup_printf ("version: 1\nname: Somebody\nrig: %s\nparts:\n"
	                                            "  - {name: sleeve, mesh: sleeve.mesh.yaml, material: cloth.rmat%s, bones: upper_arm.L}\n"
	                                            "  - {name: arm, mesh: arm.mesh.yaml, material: skin.rmat%s, bones: lower_arm.L hand.L}\n", rig, look, look);
	g_autofree gchar *path = g_build_filename (folder, "somebody.person.yaml", NULL);

	g_assert_true (g_file_set_contents (path, person, -1, NULL));
}

G_GNUC_UNUSED static void
make_files (void)
{
	guint i;

	folder = g_dir_make_tmp ("lrg-wound-XXXXXX", NULL);
	g_assert_nonnull (folder);
	for (i = 0; i < G_N_ELEMENTS (files); i++)
	{
		g_autofree gchar *name = g_build_filename (folder, files[i][0], NULL);

		g_assert_true (g_file_set_contents (name, files[i][1], -1, NULL));
	}
	write_person (FALSE);
}

G_GNUC_UNUSED static void
drop_files (void)
{
	g_autofree gchar *path = g_build_filename (folder, "somebody.person.yaml", NULL);
	guint             i;

	g_unlink (path);
	for (i = 0; i < G_N_ELEMENTS (files); i++)
	{
		g_autofree gchar *name = g_build_filename (folder, files[i][0], NULL);

		g_unlink (name);
	}
	g_rmdir (folder);
	g_free (folder);
}

typedef struct
{
	LrgWorld3D             *world;
	LrgWoundLevelComponent *rules;
	LrgWoundComponent      *who[40];
	guint                   n;
	guint                   hits;
	guint                   landed;
} Street;

G_GNUC_UNUSED static void
on_hit (LrgWoundComponent   *who,
        const LrgWoundTrack *track,
        guint                seed,
        Street              *street)
{
	street->hits++;
}

G_GNUC_UNUSED static void
on_landed (LrgWoundLevelComponent *rules,
           gdouble                 x,
           gdouble                 y,
           gdouble                 z,
           gdouble                 volume,
           gdouble                 speed,
           Street                 *street)
{
	g_assert_cmpfloat (fabs (y), <, 2.0);
	g_assert_cmpfloat (volume, >, 0.0);
	street->landed++;
}

G_GNUC_UNUSED static void
add_people (Street *street,
            guint   n)
{
	g_autofree gchar *person = g_build_filename (folder, "somebody.person.yaml", NULL);
	g_autofree gchar *outfit = g_build_filename (folder, "somebody.outfit.yaml", NULL);
	guint             i;

	street->n = n;
	for (i = 0; i < n; i++)
	{
		g_autoptr(LrgEntity3D) entity = lrg_entity3d_new_with_name ("somebody");
		LrgPersonComponent    *looks = lrg_person_component_new (person);
		const gfloat           at[3] = { 0.0f, 0.0f, 1.5f * (gfloat) i };

		street->who[i] = lrg_wound_component_new ();
		g_object_set (street->who[i], "outfit-path", outfit, NULL);
		g_signal_connect (street->who[i], "hit", G_CALLBACK (on_hit), street);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (looks));
		lrg_entity3d_add_component (entity, LRG_COMPONENT (street->who[i]));
		lrg_entity3d_set_position (entity, at);
		lrg_world3d_add_entity (street->world, entity);
		g_object_unref (looks);
	}
}

G_GNUC_UNUSED static void
open_street (Street   *street,
             guint     n,
             gboolean  on)
{
	g_autoptr(LrgEntity3D) floor = lrg_entity3d_new_with_name ("floor");

	memset (street, 0, sizeof *street);
	street->world = lrg_world3d_new ();
	if (on)
	{
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (street->world)), "wounds", LRG_SUBSTANCE_SWITCH_ON);
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (street->world)), "bleeding", LRG_SUBSTANCE_SWITCH_ON);
	}
	street->rules = lrg_wound_level_component_new ();
	g_object_set (street->rules, "ground", "tile", NULL);
	g_signal_connect (street->rules, "landed", G_CALLBACK (on_landed), street);
	lrg_entity3d_add_component (floor, LRG_COMPONENT (street->rules));
	lrg_world3d_add_entity (street->world, floor);
	street->n = 0;
	add_people (street, n);
	lrg_world3d_step (street->world, 1.0f / 60.0f);
}

G_GNUC_UNUSED static void
close_street (Street *street)
{
	guint i;

	for (i = 0; i < street->n; i++)
		g_object_unref (street->who[i]);
	g_object_unref (street->rules);
	g_object_unref (street->world);
}

/* Without an animation the arms are where the rig has them. */
G_GNUC_UNUSED static guint
shoot (Street *street,
       guint   i)
{
	const gfloat from[3] = { 3.0f, 1.300f, 1.5f * (gfloat) i - 0.282f };
	const gfloat way[3] = { -1.0f, 0.0f, 0.0f };
	LrgLoad      load;

	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.008, 0.00901, 360.0, 100e6);
	load.length = 0.0155;
	return lrg_wound_component_strike (street->who[i], from, way, &load);
}

G_GNUC_UNUSED static void
let_go_on (Street *street,
           gdouble seconds,
           gdouble step)
{
	gdouble t;

	lrg_world3d_set_fixed_step (street->world, (gfloat) step);
	for (t = 0.0; t < seconds - 1e-9; t += step)
		lrg_world3d_step (street->world, (gfloat) step);
}

G_GNUC_UNUSED static void
check_ledger (Street *street)
{
	LrgWoundLedger l;
	gdouble        sum;

	lrg_wound_component_get_ledger (street->who[0], &l);
	sum = l.inside + l.clothes + l.skin + l.air + l.floor + l.dried + l.unseen;
	g_test_message ("%.3f g: %.3f inside, %.3f clothes, %.3f skin, %.3f air, %.3f floor, %.3f dried, %.3f unseen; %.3f missing", 1e3 * l.lost, 1e3 * l.inside,
	                1e3 * l.clothes, 1e3 * l.skin, 1e3 * l.air, 1e3 * l.floor, 1e3 * l.dried, 1e3 * l.unseen, 1e3 * (l.lost - sum));
	/* the drops of the hit itself, some 0.02 g, are not of the wound's flow */
	g_assert_cmpfloat (fabs (l.lost - sum), <, 0.01 * l.lost + 6e-5);
}
