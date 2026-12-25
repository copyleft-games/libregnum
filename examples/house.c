/* house.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A room in which it is said once what each thing is made of, and nothing else.  A shot,
 * a fall, a splash, a fire and a shout behind the wall give what the library of materials
 * says of that: data/house/house.rlevel says "made-of: pine 15 mm" and no more.
 *
 *   house                           what every module takes from each thing, as text
 *   house --film FILE.mp4           the film, with its sound
 *   house --film FILE.mp4 --scene N one of its seven scenes
 *   house --sound FILE.wav          only that
 *   house --picture N SECONDS FILE  one moment of a scene
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const gchar *license_text =
	"house - what things are made of, said once\n"
	"Copyright (C) 2026  Ben Doty\n\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

#define LEVEL      "data/house/house.rlevel"
#define RATE       (LRG_AIR_PULSE_RATE)
#define FULL_SCALE (135.0)          /* dB of a full sample, in all scenes */
#define WIDE       (150.0)          /* and in the mixer, which cuts off what is louder */
#define ROOM       (pow (10.0, 0.05 * (WIDE - FULL_SCALE)))
#define SHOUT      (105.0)          /* dB at 1 m, the loudest of it */
#define N_SCENES   (7u)

typedef struct
{
	LrgWorld3D            *world;
	LrgLevel              *level;
	LrgAirComponent       *air;
	LrgEntity3D           *gun;
	LrgEntity3D           *ear;
	LrgAudioMixer         *mixer;
	LrgFireSystem         *fire;
	LrgLiquidParticles    *water;
	LrgWorld3DRenderer    *renderer;
	GrlWindow             *window;
	GrlRenderTexture      *canvas;
	Font                   large;
	Font                   small;
	gint                   width;
	gint                   height;
	guint                  scene;
	guint                  frame;
	gdouble                time;         /* of the scene, s */
	guint                  next;         /* of what happens in it */
	gfloat                 eye[3];
	gfloat                 target[3];
	gfloat                 fov;
	gchar                  line[2][200];
	LrgFailureMark         mark;         /* what the last bullet did */
	LrgComponent          *panel;        /* whose */
	gboolean               struck;
	gdouble                came;         /* J */
	gdouble                bullet;       /* kg */
	gdouble                dry;          /* kg of the towel */
	gdouble                damp;         /* kg/m3 of vapour in the room before */
	gdouble                burnt;        /* s the crate has been on fire */
	LrgEntity3D           *flames;
	gdouble                rumble[2][2][2];   /* a filter's: stages, channels */
	GArray                *sound;        /* two channels of the film */
	gdouble                loudest;
} House;

static LrgEntity3D *
thing_of (House       *house,
          const gchar *name)
{
	return lrg_world3d_find_by_name (house->world, name);
}

static LrgComponent *
part_of (House       *house,
         const gchar *name,
         GType        type)
{
	LrgEntity3D *entity = thing_of (house, name);

	return entity != NULL ? lrg_entity3d_get_component (entity, type) : NULL;
}

/* ==========================================================================
 * The level
 * ========================================================================== */

static void
on_struck (LrgFailureComponent  *panel,
           const LrgFailureMark *mark,
           const gfloat         *point,
           const gfloat         *way,
           House                *house)
{
	/* the wall behind it is hit as well */
	if (LRG_COMPONENT (panel) != house->panel)
		return;
	(void) point;
	(void) way;
	/* one for each layer: how it came to the first, and what the last did */
	if (!house->struck)
		house->came = mark->energy_in;
	house->mark = *mark;
	house->struck = TRUE;
}

static gboolean
open_house (House     *house,
            gboolean   off,
            GError   **error)
{
	g_autoptr(LrgShotProfile) profile = lrg_shot_profile_new_preset ("pistol-9mm-suppressed");
	LrgAirGunComponent       *gun;

	house->world = lrg_world3d_new ();
	/* what code says of the parts counts before what the file says */
	if (off)
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (house->world)), LRG_SUBSTANCE_PARTS_ALL, LRG_SUBSTANCE_SWITCH_OFF);
	house->level = lrg_level_load_world3d (LEVEL, house->world, error);
	if (house->level == NULL)
		return FALSE;
	lrg_world3d_ensure_physics (house->world);
	house->gun = thing_of (house, "Gun");
	gun = LRG_AIR_GUN_COMPONENT (part_of (house, "Gun", LRG_TYPE_AIR_GUN_COMPONENT));
	/* slower than sound, and the pistol itself is not heard: only what the bullet does */
	lrg_shot_profile_set (profile, "bullet-speed", 330.0);
	lrg_shot_profile_set (profile, "blast", 0.5);
	lrg_shot_profile_set (profile, "spike", 0.5);
	lrg_shot_profile_set (profile, "negative", 0.2);
	lrg_shot_profile_set (profile, "action-mass", 0.0);
	lrg_air_gun_component_set_shot_profile (gun, profile);
	house->bullet = 1e-3 * lrg_shot_profile_get (profile, "bullet-mass");
	house->air = lrg_air_component_find (house->world);
	house->ear = lrg_entity3d_new_with_name ("Ears");
	lrg_world3d_add_entity (house->world, house->ear);
	lrg_world3d_set_audio_listener (house->world, house->ear);
	house->time = 0.0;
	house->frame = 0;
	house->next = 0;
	house->struck = FALSE;
	return TRUE;
}

static void
prepare_air (House *house)
{
	LrgAirSoundComponent *sound;

	lrg_air_component_set_offline (house->air, TRUE);
	(void) lrg_air_component_prepare (house->air);
	sound = lrg_air_component_get_sound_component (house->air);
	g_object_set (sound, "full-scale", (gfloat) WIDE, NULL);
	house->mixer = lrg_audio_mixer_new (RATE, 2);
	lrg_air_sound_component_set_mixer (sound, house->mixer);
}

static void
close_house (House *house)
{
	g_clear_object (&house->fire);
	g_clear_object (&house->flames);
	g_clear_object (&house->mixer);
	g_clear_object (&house->ear);
	g_clear_object (&house->world);
	g_clear_object (&house->level);
	house->water = NULL;
}

static void
shoot (House        *house,
       const gfloat *from,
       const gfloat *at)
{
	gfloat way[3];
	gfloat turned[3] = { 0.0f, 0.0f, 0.0f };
	guint  k;

	for (k = 0; k < 3; k++)
		way[k] = at[k] - from[k];
	/* a gun looks along its -Z */
	turned[1] = atan2f (-way[0], -way[2]);
	turned[0] = atan2f (way[1], sqrtf (way[0] * way[0] + way[2] * way[2]));
	lrg_entity3d_set_position (house->gun, from);
	lrg_entity3d_set_rotation_euler (house->gun, turned);
	lrg_air_gun_component_reload (LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (house->gun, LRG_TYPE_AIR_GUN_COMPONENT)));
	(void) lrg_air_gun_component_fire (LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (house->gun, LRG_TYPE_AIR_GUN_COMPONENT)), 1, 0.0);
}

static void
listen_to (House       *house,
           const gchar *name)
{
	LrgComponent *panel = part_of (house, name, LRG_TYPE_FAILURE_COMPONENT);

	house->panel = panel;
	house->struck = FALSE;
	if (panel != NULL && g_signal_handler_find (panel, G_SIGNAL_MATCH_FUNC, 0, 0, NULL, (gpointer) on_struck, NULL) == 0)
		g_signal_connect (panel, "struck", G_CALLBACK (on_struck), house);
}

static void
look (House  *house,
      gfloat  ex,
      gfloat  ey,
      gfloat  ez,
      gfloat  tx,
      gfloat  ty,
      gfloat  tz,
      gfloat  fov)
{
	const gfloat eye[3] = { ex, ey, ez }, target[3] = { tx, ty, tz };

	memcpy (house->eye, eye, sizeof eye);
	memcpy (house->target, target, sizeof target);
	house->fov = fov;
}

G_GNUC_PRINTF (3, 4) static void
say (House       *house,
     guint        line,
     const gchar *format,
     ...)
{
	va_list args;

	va_start (args, format);
	g_vsnprintf (house->line[line], sizeof house->line[line], format, args);
	va_end (args);
}

/* ==========================================================================
 * Scenes
 * ========================================================================== */

static const gchar *
way_of (const LrgFailureMark *mark)
{
	g_autoptr(GEnumClass) ways = g_type_class_ref (LRG_TYPE_FAILURE_WAY);
	const GEnumValue     *value = g_enum_get_value (ways, (gint) mark->way);

	return value != NULL ? value->value_nick : "?";
}

/* where things are let go, and where they wait until then */
static const gchar *const falling[] = { "Falling crate", "Falling tin", "Falling brick", "Falling marble", "Falling ball", "Falling pillow" };

static void
put_away (House *house)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (falling); i++)
		lrg_entity3d_set_active (thing_of (house, falling[i]), FALSE);
}

static gboolean
scene_words (House *house)
{
	const gfloat t = (gfloat) house->time;

	if (house->frame == 1)
		put_away (house);
	look (house, 2.35f - 0.10f * t, 1.65f, 2.25f, -0.55f - 0.05f * t, 0.85f, -1.6f, 62.0f);
	say (house, 0, "Of each thing it is said once what it is made of");
	say (house, 1, "No mass, no friction, no strength, no fuel, no sound: weight, blows, bullets, fire, water and voices ask the material");
	return t < 6.5f;
}

typedef struct
{
	const gchar *thing;
	const gchar *title;
	gfloat       from[3];
	gfloat       at[3];
	gfloat       eye[3];
	gfloat       fov;
} Target;

static const Target targets[] = {
	{ "Door", "Door of pine, 40 mm", { 1.60f, 1.45f, 1.6f }, { 1.62f, 1.42f, -2.6f }, { 1.90f, 1.50f, -2.02f }, 40.0f },
	{ "North wall", "12 mm of plaster on brick", { 0.8f, 1.5f, 1.6f }, { -0.30f, 2.12f, -2.5f }, { 0.05f, 2.02f, -1.92f }, 40.0f },
	{ "Window", "Window glass, 6 mm", { -1.5f, 1.4f, 0.6f }, { 3.22f, 1.55f, -0.1f }, { 2.35f, 1.60f, 0.42f }, 44.0f },
	{ "Locker", "Locker of steel, 1 mm", { -0.6f, 1.4f, 1.6f }, { -0.92f, 1.32f, -1.975f }, { -0.62f, 1.42f, -1.45f }, 40.0f },
	{ "Towel", "Cotton", { 0.6f, 1.3f, 1.6f }, { 0.36f, 1.42f, -2.3f }, { 0.60f, 1.48f, -1.80f }, 40.0f }
};

/* From three times as far through a lens three times as long: one stands two metres away and
 * hears it from there. */
static void
look_near (House        *house,
           const Target *target)
{
	gfloat eye[3];
	guint  k;

	for (k = 0; k < 3; k++)
		eye[k] = target->at[k] + 3.0f * (target->eye[k] - target->at[k]);
	look (house, eye[0], eye[1], eye[2], target->at[0], target->at[1], target->at[2], (gfloat) (360.0 / G_PI * atan (tan (target->fov * G_PI / 360.0) / 3.0)));
}

static gboolean
scene_shots (House *house)
{
	const gdouble turn = 2.6;
	const guint   i = MIN ((guint) (house->time / turn), (guint) G_N_ELEMENTS (targets) - 1u);
	const Target *target = &targets[i];
	const gdouble t = house->time - turn * i;

	if (house->frame == 1)
		put_away (house);
	look_near (house, target);
	if (house->next == 2u * i)
	{
		house->next++;
		listen_to (house, target->thing);
		house->struck = FALSE;
	}
	if (house->next == 2u * i + 1u && t >= 0.7)
	{
		house->next++;
		listen_to (house, target->thing);
		shoot (house, target->from, target->at);
	}
	say (house, 0, "A shot: %s", target->title);
	if (!house->struck)
		say (house, 1, "9 mm, %.1f g, 330 m/s; the pistol itself is not heard", 1000.0 * house->bullet);
	else if (house->mark.through)
		say (house, 1, "%s: in with %.0f m/s, out with %.0f m/s", way_of (&house->mark), sqrt (2.0 * house->came / house->bullet), house->mark.speed_out);
	else
		say (house, 1, "%s: in with %.0f m/s, and it stops %.0f mm deep", way_of (&house->mark), sqrt (2.0 * house->came / house->bullet), 1000.0 * house->mark.depth);
	return house->time < turn * G_N_ELEMENTS (targets);
}

static gboolean
scene_fall (House *house)
{
	static const gchar *const words[] = { "a crate of pine, 12 mm", "a tin box, 0.8 mm", "a brick", "a marble of glass", "a rubber ball", "a pillow: cotton and down" };
	const gdouble begin = 0.5;
	const gdouble every = 0.95;
	guint         i;

	if (house->frame == 1)
		put_away (house);
	for (i = 0; i < G_N_ELEMENTS (falling); i++)
		if (house->next == i && house->time >= begin + every * i)
		{
			house->next++;
			lrg_entity3d_set_active (thing_of (house, falling[i]), TRUE);
		}
	if (house->time < 6.6)
		look (house, 0.1f, 1.25f, 4.05f - 1.55f, 0.0f, 0.42f, 1.0f, 74.0f);
	else
	{
		look (house, -0.1f, 1.35f, 1.0f, -1.75f, 0.75f, -1.6f, 66.0f);
		if (house->time >= 7.0 && house->time < 7.3)
		{
			/* somebody leans on it from behind: about its lower edge in front */
			LrgRigidBodyComponent *body = LRG_RIGID_BODY_COMPONENT (part_of (house, "Wardrobe", LRG_TYPE_RIGID_BODY_COMPONENT));
			const gfloat           w = 1.05f * (gfloat) ((house->time - 7.0) / 0.3 + 0.05);
			const gfloat           spin[3] = { w, 0.0f, 0.0f };
			const gfloat           goes[3] = { 0.0f, w * 0.25f, w * 0.95f };

			house->next = G_N_ELEMENTS (falling) + 1u;
			lrg_rigid_body_component_set_linear_velocity (body, goes);
			lrg_rigid_body_component_set_angular_velocity (body, spin);
		}
	}
	say (house, 0, "A fall, on oak");
	if (house->time < begin)
		say (house, 1, " ");
	else if (house->next <= G_N_ELEMENTS (falling))
	{
		const guint now = MAX (house->next, 1u) - 1u;

		say (house, 1, "From 1 m: %s, %.3g kg", words[now], lrg_weight_component_get_mass (LRG_WEIGHT_COMPONENT (part_of (house, falling[now], LRG_TYPE_WEIGHT_COMPONENT))));
	}
	else
		say (house, 1, "A wardrobe, pine 18 mm and empty: %.0f kg", lrg_weight_component_get_mass (LRG_WEIGHT_COMPONENT (part_of (house, "Wardrobe", LRG_TYPE_WEIGHT_COMPONENT))));
	return house->time < 10.6;
}

/* Things that are wet or charred are darker: what a condition remembers is not drawn by
 * itself yet, so this does it, by the numbers. */
static void
darken (House       *house,
        const gchar *name,
        gfloat       by)
{
	LrgMeshRendererComponent *looks = LRG_MESH_RENDERER_COMPONENT (part_of (house, name, LRG_TYPE_MESH_RENDERER_COMPONENT));
	GObject                  *skin = lrg_mesh_renderer_component_get_material (looks);
	const gchar              *mine = "house-own-look";
	LrgMaterial              *own = g_object_get_data (G_OBJECT (looks), mine);

	if (own == NULL && LRG_IS_MATERIAL (skin))
	{
		/* others are of the same material */
		own = lrg_material_new_instance (LRG_MATERIAL (skin));
		g_object_set_data_full (G_OBJECT (looks), mine, own, g_object_unref);
		lrg_mesh_renderer_component_set_material (looks, G_OBJECT (own));
	}
	if (own != NULL)
	{
		LrgMaterial *was = lrg_material_get_parent (own);
		gfloat       c[4];

		lrg_material_get_base_color (was, c);
		lrg_material_set_base_color (own, c[0] * (1.0f - by), c[1] * (1.0f - by), c[2] * (1.0f - by), c[3]);
	}
}

static void
show_wet (House       *house,
          const gchar *name,
          gdouble      full)
{
	LrgComponent       *condition = part_of (house, name, LRG_TYPE_CONDITION_COMPONENT);
	const LrgCondition *now = condition != NULL ? lrg_condition_component_get_condition (LRG_CONDITION_COMPONENT (condition)) : NULL;

	if (now != NULL)
		darken (house, name, 0.5f * (gfloat) CLAMP (lrg_condition_get_added_mass (now, 0.0) / full, 0.0, 1.0));
}

static gdouble
vapour (House *house)
{
	LrgAirFlowComponent *air = lrg_air_flow_component_find (house->world);
	LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	const gfloat         at[3] = { 0.0f, 1.5f, 1.0f };
	LrgAirSample         sample;

	return flow != NULL && lrg_air_flow_sample (flow, at, &sample) ? sample.content[LRG_AIR_WATER_VAPOUR] : 0.0;
}

static void
pour_on (House       *house,
         const gchar *name,
         gdouble      kg)
{
	LrgComponent *condition = part_of (house, name, LRG_TYPE_CONDITION_COMPONENT);

	if (condition != NULL)
		(void) lrg_condition_component_happen (LRG_CONDITION_COMPONENT (condition), LRG_CONDITION_WATER, NULL, 0.0, kg);
}

/* what stands in the way of the water; the towel hangs on the wall */
static void
hold_water (House *house)
{
	static const gchar *const solid[] = { "Wet crate", "Dry crate", "Bricks", "North wall", "Towel" };
	guint                     i;

	for (i = 0; house->water != NULL && i < G_N_ELEMENTS (solid); i++)
	{
		LrgEntity3D               *entity = thing_of (house, solid[i]);
		LrgComponent              *box = lrg_entity3d_get_component (entity, LRG_TYPE_COLLIDER_COMPONENT3D);
		gfloat                     half[3];
		gfloat                     m[16];
		g_autoptr(LrgPhysicsShape) shape = NULL;

		lrg_collider_component3d_get_half_extents (LRG_COLLIDER_COMPONENT3D (box), half);
		shape = lrg_physics_shape_new_box (half[0], half[1], MAX (half[2], 0.03f));
		lrg_entity3d_get_world_matrix (entity, m);
		(void) lrg_liquid_particles_add_collider (house->water, shape, m);
	}
}

static gboolean
scene_splash (House *house)
{
	LrgComponent *towel = part_of (house, "Towel", LRG_TYPE_CONDITION_COMPONENT);

	if (house->frame == 1)
		put_away (house);
	look (house, -0.75f, 1.25f, 1.55f, 0.55f, 0.72f, -1.1f, 60.0f);
	if (house->next == 0 && house->time >= 0.8)
	{
		/* 1.15 litres each twice, and 1.77 */
		const gfloat middle[3][3] = { { 0.33f, 1.62f, -0.55f }, { 0.42f, 1.70f, -0.42f }, { 0.55f, 1.35f, 0.18f } };
		const gfloat radius[3] = { 0.065f, 0.065f, 0.075f };
		const gfloat way[3][3] = { { 0.0f, 0.7f, -5.0f }, { -0.2f, 0.8f, -4.6f }, { 0.0f, -1.5f, 0.0f } };
		guint        i;

		house->next++;
		house->damp = vapour (house);
		house->water = lrg_liquid_particles_component_get_particles (LRG_LIQUID_PARTICLES_COMPONENT (part_of (house, "Water", LRG_TYPE_LIQUID_PARTICLES_COMPONENT)));
		hold_water (house);
		for (i = 0; house->water != NULL && i < 3; i++)
			(void) lrg_liquid_particles_add_ball (house->water, 0, middle[i], radius[i], way[i]);
	}
	/* it is there when the water is */
	if (house->next == 1 && house->time >= 1.15)
	{
		house->next++;
		pour_on (house, "Towel", 0.45);
		pour_on (house, "Wet crate", 1.6);
	}
	show_wet (house, "Towel", 0.45);
	show_wet (house, "Wet crate", 1.6);
	say (house, 0, "A splash: four litres over a towel and a crate");
	if (house->next < 2 || towel == NULL)
		say (house, 1, "The towel weighs %.2f kg", lrg_weight_component_get_mass (LRG_WEIGHT_COMPONENT (part_of (house, "Towel", LRG_TYPE_WEIGHT_COMPONENT))));
	else
		say (house, 1, "The towel weighs %.2f kg; what dries is in the air of the room: %.2f g so far", lrg_weight_component_get_mass (LRG_WEIGHT_COMPONENT (part_of (house, "Towel", LRG_TYPE_WEIGHT_COMPONENT))),
		     MAX (1000.0 * (vapour (house) - house->damp) * 6.0 * 2.6 * 5.1, 0.0));
	return house->time < 6.5;
}

typedef struct
{
	gfloat at[3];
	guint  n;
} Burning;

static void
count_cell (const gdouble *position,
            gdouble        temperature,
            gdouble        fuel,
            gboolean       burning,
            gpointer       user_data)
{
	Burning *crate = user_data;

	(void) temperature;
	(void) fuel;
	/* those of the crate, not of the floor under it */
	if (burning && position[1] > 0.0 && fabs (position[0] - crate->at[0]) < 0.5 && fabs (position[2] - crate->at[2]) < 0.5)
		crate->n++;
}

static gboolean
scene_fire (House *house)
{
	static const gchar *const names[3] = { "Dry crate", "Wet crate", "Bricks" };
	Burning crate = { { 0.0f, 0.0f, 0.0f }, 0 };
	guint   i;

	if (house->frame == 1)
	{
		put_away (house);
		house->fire = lrg_fire_system_new (lrg_world3d_get_destruction (house->world));
		g_object_set (house->fire, "cell-size", 0.25, NULL);
		house->burnt = 0.0;
	}
	if (house->frame == 3)
		pour_on (house, "Wet crate", 1.6);
	look (house, 0.45f, 1.20f, 2.45f, 0.45f, 0.42f, 0.0f, 62.0f);
	if (house->time >= 0.8 && house->time < 2.6)
		for (i = 0; i < 3; i++)
		{
			gfloat  at[3];
			gdouble low[3];

			/* the same torch to each, at the foot of its front */
			lrg_entity3d_get_world_position (thing_of (house, names[i]), at);
			low[0] = at[0];
			low[1] = 0.12;
			low[2] = at[2] + 0.2;
			lrg_fire_system_ignite (house->fire, low, 0.12, 950.0);
		}
	lrg_fire_system_step (house->fire, 1.0 / 60.0);
	if (lrg_fire_system_get_burning_count (house->fire) > 0)
	{
		if (house->flames == NULL)
		{
			g_autoptr(LrgParticleAsset) asset = lrg_particle_asset_new_from_file ("data/house/flames.rparticles", NULL);
			gfloat                      at[3];

			lrg_entity3d_get_world_position (thing_of (house, "Dry crate"), at);
			at[1] = 0.10f;
			house->flames = lrg_entity3d_new_with_name ("Flames");
			lrg_entity3d_set_position (house->flames, at);
			if (asset != NULL)
			{
				g_autoptr(LrgParticleComponent) burns = lrg_particle_component_new_with_asset (asset);

				lrg_entity3d_add_component (house->flames, LRG_COMPONENT (burns));
			}
			lrg_world3d_add_entity (house->world, house->flames);
		}
		house->burnt += 1.0 / 60.0;
	}
	/* a fire of the game burns in seconds what takes a real one minutes */
	darken (house, "Dry crate", 0.94f * (gfloat) CLAMP (house->burnt / 6.0, 0.0, 1.0));
	show_wet (house, "Wet crate", 1.6);
	lrg_entity3d_get_world_position (thing_of (house, "Dry crate"), crate.at);
	lrg_fire_system_foreach_cell (house->fire, count_cell, &crate);
	say (house, 0, "A fire: the same torch to dry pine, wet pine and brick");
	say (house, 1, house->time < 0.8 ? " " : house->time < 2.6 ? "950 K for two seconds" : "%u cells of the dry crate burn; what is wet has to be dried first, and brick has nothing to burn",
	     crate.n);
	/* soon after this the fire takes to the floor, and runs over it faster than a real one */
	return house->time < 7.0;
}

/* "Hey!": a throat that opens and shuts @pitch times a second, and a mouth with resonances
 * where those of a man are (Peterson and Barney 1952: /ae/, then /ey/ towards /i/) */
static LrgAirPulse *
make_shout (const gfloat *at,
            gdouble       time)
{
	const guint        n = (guint) (0.75 * RATE);
	g_autofree gfloat *samples = g_new0 (gfloat, n);
	gdouble            y[3][2] = { { 0.0 } };
	gdouble            phase = 0.0, before = 0.0, most = 1e-9;
	guint32            noise = 7;
	guint              i, k;

	for (i = 0; i < n; i++)
	{
		const gdouble t = (gdouble) i / RATE;
		const gdouble pitch = 210.0 + 70.0 * sin (G_PI * MIN (t / 0.5, 1.0)) - 60.0 * t;
		const gdouble late = CLAMP ((t - 0.25) / 0.3, 0.0, 1.0);
		const gdouble f[3] = { 640.0 - 250.0 * late, 1750.0 + 350.0 * late, 2500.0 + 300.0 * late };
		const gdouble wide[3] = { 90.0, 120.0, 170.0 };
		const gdouble loud = MIN (t / 0.04, 1.0) * (t > 0.5 ? exp (-(t - 0.5) / 0.06) : 1.0);
		gdouble       x, open;

		phase += pitch / RATE;
		phase -= floor (phase);
		/* Rosenberg's pulse, as it is after the lips: its slope */
		open = phase < 0.4 ? 0.5 * (1.0 - cos (G_PI * phase / 0.4)) : phase < 0.56 ? cos (0.5 * G_PI * (phase - 0.4) / 0.16) : 0.0;
		x = (open - before) * 40.0;
		before = open;
		noise = noise * 1664525u + 1013904223u;
		x += (t < 0.05 ? 0.35 : 0.03) * ((gdouble) (noise >> 8) / 8388608.0 - 1.0);
		for (k = 0; k < 3; k++)
		{
			const gdouble r = exp (-G_PI * wide[k] / RATE);
			const gdouble out = (1.0 - r) * x * 6.0 + 2.0 * r * cos (2.0 * G_PI * f[k] / RATE) * y[k][0] - r * r * y[k][1];

			y[k][1] = y[k][0];
			y[k][0] = out;
			samples[i] += (gfloat) (out * (k == 0 ? 1.0 : k == 1 ? 0.7 : 0.45));
		}
		samples[i] *= (gfloat) loud;
	}
	{
		const guint part = RATE / 8u;

		/* its loudest eighth of a second is so loud */
		for (i = 0; i + part < n; i += part / 4u)
		{
			gdouble sum = 0.0;

			for (k = 0; k < part; k++)
				sum += (gdouble) samples[i + k] * samples[i + k];
			most = MAX (most, sqrt (sum / part));
		}
	}
	for (i = 0; i < n; i++)
		samples[i] *= (gfloat) (2e-5 * pow (10.0, SHOUT / 20.0) / most);
	return lrg_air_pulse_new (LRG_AIR_PULSE_OTHER, samples, n, at, time);
}

/* how much quieter it is behind something, 500 Hz */
static gdouble
loss_of (House       *house,
         const gchar *name)
{
	g_autoptr(LrgMadeOf) made = lrg_made_of_find (thing_of (house, name));

	return made != NULL ? lrg_made_of_get_sound_loss (made, 500.0) : 0.0;
}

static gboolean
scene_shout (House *house)
{
	const gdouble turn = 3.2;
	const guint   i = MIN ((guint) (house->time / turn), 2u);
	const gdouble t = house->time - turn * i;
	const gfloat  mouth[3] = { 1.2f, 1.6f, -3.9f };

	if (house->frame == 1)
		put_away (house);
	if (house->next == 2u * i)
	{
		house->next++;
		if (i == 1)
			/* one word of the level is another one */
			g_object_set (part_of (house, "Door", LRG_TYPE_WEIGHT_COMPONENT), "made-of", "concrete", NULL);
		if (i == 2)
		{
			/* the door stands open */
			const gfloat turned[3] = { 0.0f, -1.5f, 0.0f }, at[3] = { 2.08f, 1.025f, -2.15f };

			lrg_entity3d_set_rotation_euler (thing_of (house, "Door"), turned);
			lrg_entity3d_set_position (thing_of (house, "Door"), at);
		}
	}
	if (house->next == 2u * i + 1u && t >= 1.0)
	{
		g_autoptr(LrgAirPulse) shout = make_shout (mouth, lrg_world3d_get_fixed_time (house->world));

		house->next++;
		lrg_air_sound_bus_emit (lrg_air_sound_bus_get (house->world), shout);
	}
	look (house, 0.75f, 1.55f, -0.45f, 1.30f, 1.25f, -2.6f, 66.0f);
	say (house, 0, "A shout in the next room, %.0f dB at 1 m", SHOUT);
	if (i == 0)
		say (house, 1, "The wall takes %.0f dB at 500 Hz, the door \"made-of: pine\" %.0f: it is the door one hears", loss_of (house, "North wall"), loss_of (house, "Door"));
	else if (i == 1)
		say (house, 1, "Another word in the file, the same picture: the door \"made-of: concrete\" takes %.0f dB", loss_of (house, "Door"));
	else
		say (house, 1, "And with the door open");
	return house->time < 3.0 * turn;
}

static gboolean
scene_off (House *house)
{
	if (house->frame == 1)
		put_away (house);
	if (house->time < 2.6)
	{
		const Target *target = &targets[0];

		look_near (house, target);
		if (house->next == 0 && house->time >= 0.7)
		{
			house->next++;
			shoot (house, target->from, target->at);
		}
	}
	else
	{
		look (house, 0.1f, 1.25f, 2.5f, 0.0f, 0.42f, 1.0f, 74.0f);
		if (house->next == 1)
		{
			guint i;

			house->next++;
			for (i = 0; i < G_N_ELEMENTS (falling); i++)
				lrg_entity3d_set_active (thing_of (house, falling[i]), TRUE);
		}
	}
	say (house, 0, "The same level with everything off");
	say (house, 1, house->time < 2.6 ? "The door is as it always was: a wall for bullets, called by its name" : "Every body weighs 1 kg, as before; bit for bit what it was before there were materials");
	return house->time < 6.0;
}

static gboolean (*const scenes[N_SCENES]) (House *house) = { scene_words, scene_shots, scene_fall, scene_splash, scene_fire, scene_shout, scene_off };

/* ==========================================================================
 * Picture and sound
 * ========================================================================== */

static void
write_line (House       *house,
            const gchar *text,
            gfloat       x,
            gfloat       y,
            gboolean     large)
{
	const Font font = large ? house->large : house->small;

	DrawTextEx (font, text, (Vector2) { x + 1.5f, y + 1.5f }, (float) font.baseSize, 0.0f, (Color) { 0, 0, 0, 190 });
	DrawTextEx (font, text, (Vector2) { x, y }, (float) font.baseSize, 0.0f, (Color) { 250, 248, 242, 255 });
}

/* what the file says of a thing, beside it */
static void
write_words (House       *house,
             LrgCamera3D *camera)
{
	static const struct
	{
		const gchar *thing;
		gfloat       up;
		gdouble      from;
	} shown[] = { { "Wardrobe", 0.80f, 0.8 }, { "Locker", 0.30f, 1.2 }, { "Towel", 0.25f, 1.6 }, { "Door", -0.35f, 2.0 }, { "North wall", 1.0f, 2.4 }, { "Dry crate", 0.05f, 2.8 }, { "Bricks", 0.40f, 3.2 },
		          { "Floor", 0.1f, 3.6 } };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (shown); i++)
	{
		LrgEntity3D          *entity = thing_of (house, shown[i].thing);
		g_autofree gchar     *words = NULL;
		g_autofree gchar     *line = NULL;
		gfloat                at[3];
		g_autoptr(GrlVector3) place = NULL;
		GrlVector2            screen = { 0.0f, 0.0f };
		Vector2               size;

		if (house->time < shown[i].from)
			continue;
		lrg_entity3d_get_world_position (entity, at);
		if (i == 4)
			at[0] = 0.5f, at[2] = -2.5f;
		if (i == 7)
			at[0] = -1.0f, at[1] = 0.0f, at[2] = 0.9f;
		place = grl_vector3_new (at[0], at[1] + (i == 7 ? 0.0f : shown[i].up), at[2]);
		if (!lrg_camera3d_project_point (camera, place, house->width, house->height, &screen, NULL))
			continue;
		g_object_get (lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT), "made-of", &words, NULL);
		line = g_strdup_printf ("made-of: %s", words);
		size = MeasureTextEx (house->small, line, (float) house->small.baseSize, 0.0f);
		DrawRectangleRounded ((Rectangle) { screen.x - 0.5f * size.x - 9.0f, screen.y - 4.0f, size.x + 18.0f, size.y + 8.0f }, 0.3f, 6, (Color) { 20, 24, 28, 205 });
		DrawTextEx (house->small, line, (Vector2) { screen.x - 0.5f * size.x, screen.y }, (float) house->small.baseSize, 0.0f, (Color) { 255, 226, 150, 255 });
	}
}

static void
draw (House *house)
{
	g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
	g_autofree gchar      *gain = g_strdup_printf ("Sound: %.0f dB are a full sample, in all scenes", FULL_SCALE);
	const gint             bar = house->height * 92 / 720;

	lrg_camera3d_set_position_xyz (camera, house->eye[0], house->eye[1], house->eye[2]);
	lrg_camera3d_set_target_xyz (camera, house->target[0], house->target[1], house->target[2]);
	lrg_camera3d_set_fovy (camera, house->fov);
	grl_window_begin_drawing (house->window);
	lrg_world3d_renderer_render (house->renderer, house->world, camera, house->canvas, 0, 0);
	rlDrawRenderBatchActive ();
	grl_render_texture_begin (house->canvas);
	if (house->scene == 0)
		write_words (house, camera);
	DrawRectangle (0, house->height - bar, house->width, bar, (Color) { 14, 16, 20, 185 });
	write_line (house, house->line[0], 30, (gfloat) (house->height - bar + 8), TRUE);
	write_line (house, house->line[1], 30, (gfloat) (house->height - bar * 44 / 92), FALSE);
	{
		const Vector2 size = MeasureTextEx (house->small, gain, (float) house->small.baseSize, 0.0f);

		if (house->time < 4.0)
			write_line (house, gain, (gfloat) house->width - size.x - 24.0f, 14, FALSE);
	}
	rlDrawRenderBatchActive ();
	grl_render_texture_end (house->canvas);
	grl_window_end_drawing (house->window);
}

static void
step (House *house)
{
	gfloat facing[3] = { 0.0f, 0.0f, 0.0f };
	gfloat was[3];

	/* Who runs a metre in a frame has a storm in the ears.  A cut is no run: for one frame
	 * the ears are far away, which is how the air knows that they were put somewhere else. */
	lrg_entity3d_get_world_position (house->ear, was);
	if (was[0] < 100.0f && fabsf (was[0] - house->eye[0]) + fabsf (was[1] - house->eye[1]) + fabsf (was[2] - house->eye[2]) > 0.3f)
	{
		const gfloat away[3] = { 200.0f, 200.0f, 200.0f };

		lrg_entity3d_set_position (house->ear, away);
	}
	else
		lrg_entity3d_set_position (house->ear, house->eye);
	facing[1] = atan2f (-(house->target[0] - house->eye[0]), -(house->target[2] - house->eye[2]));
	lrg_entity3d_set_rotation_euler (house->ear, facing);
	lrg_world3d_step (house->world, 1.0f / 60.0f);
	house->time = ++house->frame / 60.0;
}

/* Takes away what is below 30 Hz, 24 dB an octave (Butterworth): the air that a wardrobe
 * pushes away as it falls flat, which no loudspeaker gives back. */
static gfloat
without_rumble (House   *house,
                guint    channel,
                gdouble  x)
{
	static const gdouble damping[2] = { 1.8477590650225735, 0.7653668647301796 };
	const gdouble        w = tan (G_PI * 30.0 / RATE);
	guint                i;

	for (i = 0; i < 2; i++)
	{
		gdouble      *z = house->rumble[i][channel];
		const gdouble a0 = 1.0 + damping[i] * w + w * w;
		const gdouble y = x / a0 + z[0];

		z[0] = -2.0 * x / a0 - 2.0 * (w * w - 1.0) / a0 * y + z[1];
		z[1] = x / a0 - (1.0 - damping[i] * w + w * w) / a0 * y;
		x = y;
	}
	return (gfloat) x;
}

static void
hear (House *house)
{
	gsize              n = 0;
	g_autofree gfloat *part = lrg_audio_mixer_render (house->mixer, RATE / 60u, &n);
	const guint        at = house->sound->len;
	guint              i;

	g_array_set_size (house->sound, at + RATE / 60u * 2u);
	for (i = 0; i < RATE / 60u * 2u && i < n; i++)
	{
		const gfloat x = without_rumble (house, i & 1u, ROOM * part[i]);

		g_array_index (house->sound, gfloat, at + i) = x;
		house->loudest = MAX (house->loudest, fabs (x));
	}
}

static Font
load_font (gint size)
{
	static const gchar *const places[] = { "/usr/share/fonts/open-sans/OpenSans-Semibold.ttf", "/usr/share/fonts/rsms-inter-vf-fonts/InterVariable.ttf", "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
		                                   "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf" };
	Font  font = GetFontDefault ();
	guint i;

	for (i = 0; i < G_N_ELEMENTS (places); i++)
		if (g_file_test (places[i], G_FILE_TEST_EXISTS))
		{
			font = LoadFontEx (places[i], size, NULL, 0);
			SetTextureFilter (font.texture, TEXTURE_FILTER_BILINEAR);
			break;
		}
	return font;
}

static int
show (const gchar *film,
      const gchar *heard,
      gint         only,
      gdouble      moment,
      const gchar *picture,
      gint         width,
      gint         height)
{
	g_autofree gchar *silent = film != NULL ? g_strconcat (film, ".pictures.mp4", NULL) : NULL;
	House             house;
	FILE             *pipe = NULL;
	guint             s;

	memset (&house, 0, sizeof house);
	house.width = width;
	house.height = height;
	house.sound = g_array_new (FALSE, TRUE, sizeof (gfloat));
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	house.window = grl_window_new (640, 360, "house");
	if (!IsWindowReady ())
	{
		g_printerr ("house: no window\n");
		return 1;
	}
	house.canvas = grl_render_texture_new (width, height);
	house.large = load_font (height * 32 / 720);
	house.small = load_font (height * 21 / 720);
	house.renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (house.renderer, "data/house");
	if (film != NULL)
	{
		g_autofree gchar *quoted = g_shell_quote (silent);
		g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - -vf vflip "
		                                             "-c:v libx264 -preset medium -crf 20 -pix_fmt yuv420p %s", width, height, quoted);

		pipe = popen (command, "w");
	}
	for (s = 0; s < N_SCENES; s++)
	{
		g_autoptr(GError) error = NULL;
		gboolean          on = TRUE;

		if (only > 0 && (guint) only != s + 1u)
			continue;
		house.scene = s;
		if (!open_house (&house, s == N_SCENES - 1u, &error))
		{
			g_printerr ("house: %s\n", error->message);
			return 1;
		}
		prepare_air (&house);
		while (on)
		{
			house.frame++;
			on = scenes[s] (&house);
			house.frame--;
			step (&house);
			hear (&house);
			/* light and shadow come from the pictures before */
			if ((picture != NULL && house.time < moment - 0.25) || (picture == NULL && film == NULL))
				continue;
			draw (&house);
			if (pipe != NULL || (picture != NULL && house.time >= moment))
			{
				g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (house.canvas);
				Image                 image = LoadImageFromTexture (*(const Texture2D *) grl_texture_get_handle (texture));

				if (pipe != NULL)
					(void) fwrite (image.data, 4, (gsize) width * (gsize) height, pipe);
				else
				{
					ImageFlipVertical (&image);
					ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
					ExportImage (image, picture);
					on = FALSE;
				}
				UnloadImage (image);
			}
		}
		g_print ("scene %u: %.1f s, the loudest so far %.1f dB\n", s + 1u, house.time, FULL_SCALE + 20.0 * log10 (MAX (house.loudest, 1e-9)));
		close_house (&house);
	}
	if (heard != NULL)
	{
		const gchar           *argv[] = { "ffmpeg", "-loglevel", "error", "-y", "-i", silent, "-i", heard, "-c:v", "copy", "-c:a", "aac", "-b:a", "256k", "-movflags", "+faststart", film, NULL };
		g_autoptr(LrgWaveData) wave = lrg_wave_data_new_from_samples (RATE, 32, 2, (const guint8 *) house.sound->data, (gsize) house.sound->len * sizeof (gfloat));
		gint                   status = 1;

		if (pipe != NULL)
			pclose (pipe);
		if (wave == NULL || !lrg_wave_data_export_wav (wave, heard, NULL))
			g_printerr ("house: cannot write %s\n", heard);
		else if (pipe != NULL && (!g_spawn_sync (NULL, (gchar **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &status, NULL) || !g_spawn_check_wait_status (status, NULL)))
			g_printerr ("house: the pictures are in %s and the sound in %s\n", silent, heard);
	}
	lrg_world3d_renderer_release (house.renderer);
	g_clear_object (&house.renderer);
	g_clear_object (&house.canvas);
	g_clear_object (&house.window);
	g_array_unref (house.sound);
	return 0;
}

/* ==========================================================================
 * As text
 * ========================================================================== */

static int
tell (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgLevel)   level = lrg_level_load_world3d (LEVEL, world, &error);
	g_autoptr(GPtrArray)  things = NULL;
	guint                 i;

	if (level == NULL)
	{
		g_printerr ("house: %s\n", error->message);
		return 1;
	}
	things = lrg_world3d_get_components_of_type (world, LRG_TYPE_WEIGHT_COMPONENT);
	g_print ("%-26s %-24s %9s %9s %9s %7s %8s %s\n", "", "made of", "kg", "kg/m2", "dB 500 Hz", "bears", "burns", "a step on it");
	for (i = 0; i < things->len; i++)
	{
		LrgWeightComponent                *weight = g_ptr_array_index (things, i);
		LrgEntity3D                       *entity = lrg_component_get_entity (LRG_COMPONENT (weight));
		g_autoptr(LrgMadeOf)               made = lrg_made_of_find (entity);
		g_autoptr(LrgDestructionMaterial)  breaks = lrg_made_of_make_destruction_material (made);
		g_autoptr(LrgFireProfile)          burns = lrg_made_of_make_fire_profile (made);
		g_autoptr(GEnumClass)              steps = g_type_class_ref (LRG_TYPE_FOLEY_KIND);
		const GEnumValue                  *step_on = g_enum_get_value (steps, (gint) lrg_made_of_get_footstep (made));

		g_print ("%-26s %-24s %9.3g %9.3g %9.0f %4.0f MPa %8s %s\n", lrg_entity3d_get_name (entity), lrg_made_of_get_text (made), lrg_weight_component_get_mass (weight), lrg_made_of_get_area_mass (made),
		         lrg_made_of_get_sound_loss (made, 500.0), 1e-6 * lrg_destruction_material_get_tensile_strength (breaks), lrg_fire_profile_burns (burns) ? "yes" : "no",
		         step_on != NULL ? step_on->value_nick : "");
	}
	return 0;
}

int
main (int    argc,
      char **argv)
{
	g_autofree gchar         *film = NULL;
	g_autofree gchar         *sound = NULL;
	gint                      scene = 0;
	gint                      width = 1280;
	gint                      height = 720;
	gboolean                  picture = FALSE;
	gboolean                  license = FALSE;
	g_auto(GStrv)             rest = NULL;
	const GOptionEntry        entries[] = {
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write the film", "FILE" },
		{ "sound", 0, 0, G_OPTION_ARG_FILENAME, &sound, "Where its sound goes; alone: only the sound", "FILE" },
		{ "scene", 's', 0, G_OPTION_ARG_INT, &scene, "Only one of its scenes, from 1", "N" },
		{ "picture", 'p', 0, G_OPTION_ARG_NONE, &picture, "One moment: then SCENE SECONDS FILE", NULL },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "Points across (1280)", "N" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "Points down (720)", "N" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "The licence", NULL },
		{ G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_STRING_ARRAY, &rest, NULL, NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	g_autoptr(GOptionContext) context = g_option_context_new ("- what things are made of, said once");
	g_autoptr(GError)         error = NULL;

	g_option_context_set_description (context, "Examples:\n  house\n  house --film house.mp4\n  house --picture 5 6.0 fire.png\n\nTo be started in examples/.");
	g_option_context_add_main_entries (context, entries, NULL);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("house: %s\n", error->message);
		return 2;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (picture && (rest == NULL || g_strv_length (rest) != 3))
	{
		g_printerr ("house: --picture SCENE SECONDS FILE\n");
		return 2;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("house: %s\n", error->message);
		return 1;
	}
	if (picture)
		return show (NULL, NULL, (gint) g_ascii_strtoll (rest[0], NULL, 10), g_ascii_strtod (rest[1], NULL), rest[2], width, height);
	if (film != NULL && sound == NULL)
		sound = g_strconcat (film, ".wav", NULL);
	return sound != NULL ? show (film, sound, scene, 0.0, NULL, width, height) : tell ();
}
