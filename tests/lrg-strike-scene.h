/* lrg-strike-scene.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every bit of a level in which things of ice, iron, glass, brick and wood fall on each
 * other, and boards hang by nails.  It uses only what there was at f632c240, before two
 * that strike each other were worked out together, so that the same file builds against
 * that library: that is where the sums in test-strike-level.c are from.
 */

#pragma once

#include <libregnum.h>
#include <string.h>

static LrgEntity3D *
strike_scene_thing (LrgWorld3D          *world,
                    const gchar         *name,
                    LrgDynamicsBodyKind  kind,
                    const gfloat        *at,
                    const gfloat        *size,
                    const gchar         *made_of,
                    gboolean             panel)
{
	LrgEntity3D                        *entity = lrg_entity3d_new_with_name (name);
	g_autoptr(LrgMeshRendererComponent) looks = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	g_autoptr(LrgColliderComponent3D)   box = lrg_collider_component3d_new_box (0.5f * size[0], 0.5f * size[1], 0.5f * size[2]);
	g_autoptr(LrgRigidBodyComponent)    body = lrg_rigid_body_component_new (kind);
	g_autoptr(LrgWeightComponent)       weight = lrg_weight_component_new (made_of);

	lrg_mesh_renderer_component_set_size (looks, size[0], size[1], size[2]);
	lrg_entity3d_set_position (entity, at);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (looks));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (box));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (weight));
	if (panel)
	{
		g_autoptr(LrgFailureComponent) gives = lrg_failure_component_new (made_of);

		lrg_entity3d_add_component (entity, LRG_COMPONENT (gives));
	}
	lrg_world3d_add_entity (world, entity);
	g_object_unref (entity);
	return entity;       /* of the world */
}

static void
strike_scene_struck (LrgFailureComponent  *panel,
                     const LrgFailureMark *mark,
                     const gfloat         *at,
                     const gfloat         *way,
                     GChecksum            *sum)
{
	const gdouble numbers[8] = { mark->cost, mark->depth, mark->dent_depth, mark->crack_length, mark->back_mass, mark->speed_out, mark->energy_layer, mark->energy_out };

	(void) panel;
	g_checksum_update (sum, (const guchar *) mark->name, (gssize) strlen (mark->name));
	g_checksum_update (sum, (const guchar *) numbers, sizeof numbers);
	g_checksum_update (sum, (const guchar *) at, 3 * sizeof *at);
	g_checksum_update (sum, (const guchar *) way, 3 * sizeof *way);
}

/* @parts: what is switched on, as `materials:` has it; @out_marks: (nullable): how often
 * something gave way */
static gchar *
strike_scene_sum (const gchar *parts,
                  guint       *out_marks)
{
	static const struct
	{
		const gchar *made_of;
		gfloat       at[3];
		gfloat       size[3];
		gboolean     lies;
	} things[] = {
		{ "concrete", { 0, -0.1f, 0 }, { 12, 0.2f, 4 }, TRUE },
		{ "window-glass", { -4, 0.5f, 0 }, { 0.9f, 0.006f, 0.9f }, TRUE },
		{ "cast-iron", { -4, 1.6f, 0 }, { 0.08f, 0.08f, 0.12f }, FALSE },
		{ "pine", { -2, 0.5f, 0 }, { 1, 0.02f, 0.4f }, TRUE },
		{ "ice", { -2, 2.2f, 0 }, { 0.2f, 0.2f, 0.2f }, FALSE },
		{ "brick", { 0, 0.05f, 0 }, { 0.24f, 0.07f, 0.115f }, FALSE },
		{ "brick", { 0.02f, 3, 0 }, { 0.24f, 0.07f, 0.115f }, FALSE },
		{ "mild-steel", { 2, 0.4f, 0 }, { 1, 0.002f, 1 }, TRUE },
		{ "hard-steel", { 2, 2.5f, 0 }, { 0.1f, 0.1f, 0.1f }, FALSE },
		{ "tile", { 4, 0.6f, 0 }, { 0.4f, 0.02f, 0.4f }, TRUE },
		{ "porcelain", { 4, 2, 0 }, { 0.3f, 0.02f, 0.3f }, FALSE }
	};
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	GChecksum            *sum = g_checksum_new (G_CHECKSUM_SHA256);
	LrgEntity3D          *entities[G_N_ELEMENTS (things)];
	LrgEntity3D          *hung;
	guint                 marks = 0;
	guint                 i;
	guint                 n;
	gchar                *text;

	(void) lrg_world3d_ensure_physics (world);
	if (parts != NULL)
		(void) lrg_substance_parts_set_text (lrg_substance_parts_ensure (G_OBJECT (world)), parts, NULL);
	for (i = 0; i < G_N_ELEMENTS (things); i++)
	{
		const gchar  *made_of = things[i].made_of;
		LrgComponent *panel;

		entities[i] = strike_scene_thing (world, made_of, things[i].lies ? LRG_DYNAMICS_BODY_STATIC : LRG_DYNAMICS_BODY_DYNAMIC, things[i].at, things[i].size, made_of, i != 0 && i % 2 == 1);
		panel = lrg_entity3d_get_component (entities[i], LRG_TYPE_FAILURE_COMPONENT);
		if (panel != NULL)
			g_signal_connect (panel, "struck", G_CALLBACK (strike_scene_struck), sum);
	}
	{
		/* a board nailed to the air, with a stone that falls on it */
		const gfloat                     at[3] = { -5.2f, 1.2f, 0 };
		const gfloat                     size[3] = { 0.6f, 0.02f, 0.2f };
		const gfloat                     stone[3] = { -5.2f, 2.4f, 0 };
		const gfloat                     round[3] = { 0.2f, 0.2f, 0.2f };
		g_autoptr(LrgFasteningComponent) nails = lrg_fastening_component_new ("nail");

		hung = strike_scene_thing (world, "hung", LRG_DYNAMICS_BODY_DYNAMIC, at, size, "pine", FALSE);
		lrg_entity3d_add_component (hung, LRG_COMPONENT (nails));
		(void) strike_scene_thing (world, "stone", LRG_DYNAMICS_BODY_DYNAMIC, stone, round, "granite", FALSE);
	}
	for (n = 0; n < 240; n++)
	{
		lrg_world3d_step (world, 1.0f / 60.0f);
		for (i = 0; i <= G_N_ELEMENTS (things); i++)
		{
			LrgEntity3D  *entity = i < G_N_ELEMENTS (things) ? entities[i] : hung;
			gfloat        numbers[7];
			LrgComponent *panel = lrg_entity3d_get_component (entity, LRG_TYPE_FAILURE_COMPONENT);

			lrg_entity3d_get_world_position (entity, numbers);
			lrg_entity3d_get_world_rotation (entity, numbers + 3);
			g_checksum_update (sum, (const guchar *) numbers, sizeof numbers);
			if (panel != NULL && n == 239 && lrg_failure_component_get_sheet (LRG_FAILURE_COMPONENT (panel)) != NULL)
				marks += lrg_failure_sheet_get_n_scars (lrg_failure_component_get_sheet (LRG_FAILURE_COMPONENT (panel))) +
				         (lrg_failure_sheet_is_gone (lrg_failure_component_get_sheet (LRG_FAILURE_COMPONENT (panel))) ? 1u : 0u);
		}
	}
	if (out_marks != NULL)
		*out_marks = marks;
	text = g_strdup (g_checksum_get_string (sum));
	g_checksum_free (sum);
	return text;
}
