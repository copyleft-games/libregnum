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
 *   house --play                    walk through it: WASD and the mouse; left button shoots,
 *                                   right button throws water, F holds a torch, M switches
 *                                   all of it off and on
 *   house --film FILE.mp4           the film, with its sound
 *   house --film FILE.mp4 --scene N one of its eight scenes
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
#define FULL_SCALE (130.0)          /* dB of a full sample, in all scenes */
#define WIDE       (150.0)          /* and in the mixer, which cuts off what is louder */
#define ROOM       (pow (10.0, 0.05 * (WIDE - FULL_SCALE)))
#define SHOUT      (105.0)          /* dB at 1 m, the loudest of it */
#define N_SCENES   (8u)
#define FASTER     (30.0)           /* the fire burns so many times as fast as in life */
#define TONGUES    (36u)            /* sources of flames */

/* one look at a room; there may be two side by side */
typedef struct
{
	gfloat       eye[3];
	gfloat       target[3];
	gfloat       fov;
	const gchar *name;
	gboolean     rule;           /* a rule lies at @at, on the face that one sees there */
	gfloat       at[3];
	guint        axis;           /* along x: 0, along z: 2 */
} View;

typedef struct _House House;

struct _House
{
	LrgWorld3D            *world;
	LrgLevel              *level;
	LrgAirComponent       *air;
	LrgEntity3D           *gun;
	LrgEntity3D           *ear;
	LrgAudioMixer         *mixer;
	LrgFireSystem         *fire;
	LrgLiquidParticles    *water;
	LrgWorld3DRenderer    *renderers[2];  /* one for each look: they remember the last picture */
	GrlWindow             *window;
	GrlRenderTexture      *canvas;
	GrlRenderTexture      *halves[2];
	House                 *twin;          /* the same with everything off, beside it */
	Font                   large;
	Font                   small;
	gint                   width;
	gint                   height;
	guint                  scene;
	guint                  frame;
	gdouble                time;         /* of the scene, s */
	guint                  next;         /* of what happens in it */
	View                   views[2];
	guint                  n_views;
	gfloat                 ears[3];      /* where one hears it, when that is not at the first eye */
	gboolean               apart;
	gchar                  line[2][200];
	LrgFailureMark         mark;         /* what the last bullet did */
	LrgComponent          *panel;        /* whose */
	gboolean               struck;
	gdouble                came;         /* J */
	gdouble                bullet;       /* kg */
	gdouble                dry;          /* kg of the towel */
	gdouble                damp;         /* kg/m3 of vapour in the room before */
	guint                  tongues[TONGUES];
	LrgLiquidSound        *wet;          /* what water sounds like where it lands */
	guint                  wet_id;
	gdouble                came_down;    /* m3 of it that stopped in the last step */
	gdouble                rushed;       /* kg m/s of all water before */
	GRand                 *chance;
	gdouble                roar[4];      /* what a fire's noise remembers */
	LrgEntity3D           *glow;
	gdouble                rumble[2][2][2];   /* a filter's: stages, channels */
	GArray                *sound;        /* two channels of the film */
	gdouble                loudest;
};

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
	if (house->scene == 4)
	{
		/* flames are finer than voices: a smaller box of air round what burns, in cells of 3 cm */
		const gfloat at[3] = { 0.45f, -0.10f, 0.25f };

		lrg_entity3d_set_position (thing_of (house, "Air"), at);
		g_object_set (part_of (house, "Air", LRG_TYPE_AIR_COMPONENT), "cell", 0.03f, "size-x", 3.4f, "size-y", 2.7f, "size-z", 1.9f, NULL);
		lrg_substance_parts_set_factor (lrg_substance_parts_ensure (G_OBJECT (house->world)), "heat", FASTER);
	}
	if (house->scene == 6)
	{
		const gfloat at[3] = { 0.0f, -0.10f, 0.0f };

		lrg_entity3d_set_position (thing_of (house, "Air"), at);
		g_object_set (part_of (house, "Air", LRG_TYPE_AIR_COMPONENT), "cell", 0.045f, "size-x", 5.6f, "size-y", 2.8f, "size-z", 6.0f, NULL);
	}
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
	if (house->scene == 4 || house->scene == 6)
	{
		/* flames in as fine cells as there are, round the crates */
		LrgAirFlowComponent *flow = lrg_air_flow_component_find (house->world);

		if (flow != NULL)
			g_object_set (flow, "smoke-size-x", house->scene == 4 ? 3.2f : 2.6f, "smoke-size-y", 2.4f, "smoke-size-z", 1.6f, "smoke-level", 0u, "smoke", TRUE, NULL);
	}
	sound = lrg_air_component_get_sound_component (house->air);
	g_object_set (sound, "full-scale", (gfloat) WIDE, NULL);
	house->mixer = lrg_audio_mixer_new (RATE, 2);
	lrg_air_sound_component_set_mixer (sound, house->mixer);
}

static void
close_house (House *house)
{
	g_clear_object (&house->fire);
	g_clear_object (&house->glow);
	g_clear_object (&house->wet);
	g_clear_pointer (&house->chance, g_rand_free);
	memset (house->roar, 0, sizeof house->roar);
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
look_with (House  *house,
           guint   which,
           gfloat  ex,
           gfloat  ey,
           gfloat  ez,
           gfloat  tx,
           gfloat  ty,
           gfloat  tz,
           gfloat  fov)
{
	const gfloat eye[3] = { ex, ey, ez }, target[3] = { tx, ty, tz };
	View        *view = &house->views[which];

	memset (view, 0, sizeof *view);
	memcpy (view->eye, eye, sizeof eye);
	memcpy (view->target, target, sizeof target);
	view->fov = fov;
	house->n_views = which + 1u;
	house->apart = FALSE;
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
	look_with (house, 0, ex, ey, ez, tx, ty, tz, fov);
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
	gfloat       at[3];          /* of the face that is hit */
	gfloat       eye[3];
	gfloat       behind[3];      /* the other look: from where, at what, called what */
	gfloat       there[3];
	const gchar *name;
	guint        axis;           /* along which the rule lies */
	gdouble      lasts;
} Target;

static const Target targets[] = {
	{ "Door", "a door of pine, 40 mm", { 1.60f, 1.45f, 1.6f }, { 1.62f, 1.42f, -2.60f }, { 1.86f, 1.52f, -1.95f }, { 1.36f, 1.52f, -3.25f }, { 1.62f, 1.41f, -2.64f }, "from the next room", 0, 3.4 },
	{ "North wall", "12 mm of plaster on brick", { 0.8f, 1.5f, 1.6f }, { -0.30f, 1.62f, -2.50f }, { -0.10f, 1.72f, -1.95f }, { 0.12f, 1.66f, -2.40f }, { -0.30f, 1.62f, -2.50f }, "along the wall", 0, 3.4 },
	{ "Window", "window glass, 6 mm", { -1.5f, 1.4f, 0.6f }, { 3.217f, 1.55f, -0.1f }, { 2.55f, 1.62f, 0.18f }, { 3.95f, 1.62f, 0.22f }, { 3.223f, 1.55f, -0.1f }, "from the garden", 2, 3.4 },
	{ "Locker", "a locker of steel, 1 mm", { -0.6f, 1.4f, 1.6f }, { -0.92f, 1.32f, -1.525f }, { -0.68f, 1.42f, -0.95f }, { -0.42f, 1.42f, -2.36f }, { -0.935f, 1.315f, -1.975f }, "its back", 0, 3.4 },
	{ "Sheet", "cotton in a frame, 2 mm", { 2.3f, 1.4f, 1.6f }, { 2.33f, 1.42f, -1.199f }, { 2.52f, 1.50f, -0.62f }, { 2.12f, 1.50f, -1.80f }, { 2.33f, 1.42f, -1.201f }, "from behind", 0, 3.4 }
};

static gboolean
scene_shots (House *house)
{
	const Target *target = &targets[0];
	gdouble       t = house->time;
	guint         i;

	for (i = 0; i + 1u < G_N_ELEMENTS (targets) && t >= targets[i].lasts; i++)
		t -= targets[i].lasts;
	target = &targets[i];
	if (house->frame == 1)
	{
		const gfloat clear[3] = { -0.95f, 0.9f, -1.75f };

		put_away (house);
		/* so that one can look behind it */
		lrg_entity3d_set_position (thing_of (house, "Locker"), clear);
	}
	look_with (house, 0, target->eye[0], target->eye[1], target->eye[2], target->at[0], target->at[1], target->at[2], 40.0f);
	house->views[0].name = "from where the shot comes";
	house->views[0].rule = TRUE;
	house->views[0].axis = target->axis;
	memcpy (house->views[0].at, target->at, sizeof target->at);
	look_with (house, 1, target->behind[0], target->behind[1], target->behind[2], target->there[0], target->there[1], target->there[2], 40.0f);
	house->views[1].name = target->name;
	house->views[1].rule = TRUE;
	house->views[1].axis = target->axis;
	memcpy (house->views[1].at, target->there, sizeof target->there);
	/* one looks through a glass, and stands three metres from it */
	house->apart = TRUE;
	{
		gfloat  far = 0.0f;
		guint   k;

		for (k = 0; k < 3; k++)
			far += (target->eye[k] - target->at[k]) * (target->eye[k] - target->at[k]);
		for (k = 0; k < 3; k++)
			house->ears[k] = target->at[k] + (target->eye[k] - target->at[k]) * 3.0f / sqrtf (far);
		house->ears[1] = 1.65f;
	}
	if (house->next == 2u * i)
	{
		house->next++;
		listen_to (house, target->thing);
	}
	if (house->next == 2u * i + 1u && t >= 0.8)
	{
		house->next++;
		listen_to (house, target->thing);
		shoot (house, target->from, target->at);
	}
	say (house, 0, "A shot at %s", target->title);
	if (!house->struck)
		say (house, 1, "9 mm, %.1f g, 330 m/s; heard from three metres, without the pistol itself; the rule is in centimetres", 1000.0 * house->bullet);
	else if (house->mark.through)
		say (house, 1, "%s: in with %.0f m/s, out with %.0f m/s; it cost %.0f J", way_of (&house->mark), sqrt (2.0 * house->came / house->bullet), house->mark.speed_out,
		     house->came - 0.5 * house->bullet * house->mark.speed_out * house->mark.speed_out);
	else
		say (house, 1, "%s: in with %.0f m/s, and it stops %.0f mm deep", way_of (&house->mark), sqrt (2.0 * house->came / house->bullet), 1000.0 * house->mark.depth);
	return i + 1u < G_N_ELEMENTS (targets) || t < target->lasts;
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
		look (house, -0.05f, 1.35f, 2.55f, -0.05f, 0.40f, 0.95f, 82.0f);
	else
	{
		look (house, 1.55f, 1.35f, -0.55f, -2.1f, 0.72f, -0.95f, 58.0f);
		if (house->time >= 7.0 && house->time < 7.3)
		{
			/* somebody leans on it from behind: about its lower edge in front, which stands
			 * free: it has the whole room to fall into */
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
		say (house, 1, "Somebody pushes the wardrobe over, pine 18 mm and empty: %.0f kg", lrg_weight_component_get_mass (LRG_WEIGHT_COMPONENT (part_of (house, "Wardrobe", LRG_TYPE_WEIGHT_COMPONENT))));
	return house->time < 10.6;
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
pour_on (House        *house,
         const gchar  *name,
         const gfloat *at,
         gdouble       radius,
         gdouble       kg)
{
	LrgComponent *condition = part_of (house, name, LRG_TYPE_CONDITION_COMPONENT);

	if (condition != NULL)
		(void) lrg_condition_component_happen (LRG_CONDITION_COMPONENT (condition), LRG_CONDITION_WATER, at, radius, kg);
}

/* what stands in the way of the water */
static void
hold_water (House *house)
{
	static const gchar *const solid[] = { "Wet crate", "Dry crate", "Bricks", "North wall", "Door" };
	const gfloat              towel[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.45f, 1.35f, -2.42f, 1 };
	g_autoptr(LrgPhysicsShape) cloth = lrg_physics_shape_new_box (0.30f, 0.50f, 0.04f);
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
	if (house->water != NULL)
		(void) lrg_liquid_particles_add_collider (house->water, cloth, towel);
}

/* Water that stops somewhere is heard there: as many litres as lost their speed since the
 * last step close their bubbles, of a millimetre to some, after the sizes that breaking
 * waves have (Deane and Stokes 2002, radius to the power of -3/2 below a millimetre and
 * -10/3 above it), and a tenth of the volume is air (a guess). */
static void
hear_water (House *house)
{
	guint         n = 0, i, k, bubbles;
	const gfloat *all;
	gdouble       rush = 0.0, lost, volume;
	gfloat        middle[3] = { 0.45f, 1.0f, -1.6f };
	LrgAirSound  *air;

	if (house->water == NULL)
		return;
	all = lrg_liquid_particles_read (house->water, &n);
	volume = lrg_liquid_particles_get_particle_volume (house->water);
	for (i = 0; i + 7 < n; i += 8)
		rush += 0.5 * volume * 1000.0 * (all[i + 4] * all[i + 4] + all[i + 5] * all[i + 5] + all[i + 6] * all[i + 6]);
	lost = MAX (house->rushed - rush, 0.0);
	house->rushed = rush;
	air = lrg_air_sound_component_get_sound (lrg_air_component_get_sound_component (house->air));
	if (house->wet == NULL)
	{
		house->wet = lrg_liquid_sound_new (NULL, RATE, 11);
		house->chance = g_rand_new_with_seed (11);
		house->wet_id = lrg_air_sound_play_source (air, LRG_AUDIO_SOURCE (house->wet), 94.0f, middle);
	}
	/* a kilogram at five metres a second has 12.5 J, and a tenth of a litre is some 3000
	 * bubbles four millimetres wide */
	bubbles = (guint) MIN (lost * 280.0, 600.0);
	for (k = 0; k < bubbles; k++)
	{
		const gdouble u = g_rand_double (house->chance);
		const gdouble r = u < 0.55 ? 4e-4 + 6e-4 * g_rand_double (house->chance) : 1e-3 * pow (1.0 - 0.985 * g_rand_double (house->chance), -1.0 / 2.33);

		(void) lrg_liquid_sound_add_bubble (house->wet, (gfloat) MIN (r, 6e-3), (gfloat) (0.01 + 0.02 * g_rand_double (house->chance)), (gfloat) (g_rand_double (house->chance) / 60.0 + 0.004));
	}
	if (lost > 1.5)
	{
		/* the slap of the sheet of water itself */
		LrgLiquidSplash slap;

		memset (&slap, 0, sizeof slap);
		memcpy (slap.position, middle, sizeof middle);
		slap.velocity[2] = -5.0f;
		slap.radius = 0.06f;
		slap.mass = (gfloat) (lost / 12.5);
		slap.density = 998.0f;
		(void) lrg_liquid_sound_add_splash (house->wet, &slap, (gfloat) (g_rand_double (house->chance) / 60.0));
	}
}

static gboolean
scene_splash (House *house)
{
	const gfloat hung[3] = { 0.45f, 1.42f, -2.40f }, crate[3] = { 0.55f, 0.5f, 0.2f };

	if (house->frame == 1)
		put_away (house);
	look_with (house, 0, 1.30f, 1.50f, -0.75f, 0.45f, 1.18f, -2.42f, 52.0f);
	look_with (house, 1, 1.35f, 1.15f, 1.35f, 0.55f, 0.32f, 0.15f, 50.0f);
	house->views[0].name = "a towel";
	house->views[1].name = "a crate";
	if (house->next == 0 && house->time >= 0.8)
	{
		/* two buckets: some five litres each */
		const gfloat middle[4][3] = { { 0.38f, 1.50f, -1.15f }, { 0.52f, 1.42f, -0.92f }, { 0.50f, 1.45f, 0.22f }, { 0.62f, 1.75f, 0.18f } };
		const gfloat way[4][3] = { { 0.0f, 0.9f, -5.2f }, { 0.0f, 0.9f, -5.0f }, { 0.0f, -1.5f, 0.0f }, { 0.0f, -1.5f, 0.0f } };
		guint        i;

		house->next++;
		house->damp = vapour (house);
		house->water = lrg_liquid_particles_component_get_particles (LRG_LIQUID_PARTICLES_COMPONENT (part_of (house, "Water", LRG_TYPE_LIQUID_PARTICLES_COMPONENT)));
		hold_water (house);
		for (i = 0; house->water != NULL && i < 4; i++)
			(void) lrg_liquid_particles_add_ball (house->water, 0, middle[i], 0.082f, way[i]);
	}
	/* it is there when the water is */
	if (house->next == 1 && house->time >= 1.10)
	{
		house->next++;
		pour_on (house, "Towel", hung, 0.24, 0.42);
		pour_on (house, "Wet crate", crate, 0.30, 0.9);
	}
	hear_water (house);
	say (house, 0, "A splash: a bucket over each");
	say (house, 1, "Towel: %.2f kg, crate: %.1f kg; the towel was 0.30 kg.  In the air of the room so far: %.2f g", lrg_weight_component_get_mass (LRG_WEIGHT_COMPONENT (part_of (house, "Towel", LRG_TYPE_WEIGHT_COMPONENT))),
	     lrg_weight_component_get_mass (LRG_WEIGHT_COMPONENT (part_of (house, "Wet crate", LRG_TYPE_WEIGHT_COMPONENT))), house->next > 0 ? MAX (1000.0 * (vapour (house) - house->damp) * 6.0 * 2.6 * 5.1, 0.0) : 0.0);
	return house->time < 8.0;
}

typedef struct
{
	gfloat at[24][3];            /* of cells that burn */
	guint  n;
} Burning;

static void
count_cell (const gdouble *position,
            gdouble        temperature,
            gdouble        fuel,
            gboolean       burning,
            gpointer       user_data)
{
	Burning *all = user_data;
	guint    k;

	(void) temperature;
	(void) fuel;
	if (!burning || all->n >= G_N_ELEMENTS (all->at))
		return;
	for (k = 0; k < 3; k++)
		all->at[all->n][k] = (gfloat) position[k];
	all->n++;
}

/* W/m2 of burning pine: 4.9 g a second (EN 1995-1-2, by the density) at 12.3 MJ/kg */
#define BURNS_WITH 60e3

/* Flames and smoke are the hot air and the soot themselves (LrgAirSmoke): each cell of the
 * fire gives its part, at the face of the crate, in tongues that swell and lean. */
static void
feed_flames (House         *house,
             const Burning *all,
             gdouble        t)
{
	LrgAirFlowComponent *flow = lrg_air_flow_component_find (house->world);
	LrgAirSmoke         *air = flow != NULL ? lrg_air_flow_component_get_smoke (flow) : NULL;
	const gfloat         middle[3] = { house->scene == 4 ? 0.45f : -0.55f, 1.12f, 0.25f };
	guint                i, k;

	if (air == NULL)
		return;
	if (house->tongues[0] == 0)
	{
		lrg_air_smoke_set_center (air, middle);
		lrg_air_smoke_set_look (air, 0.22f, 0.20f, 0.18f, 96);
		g_object_set (air, "swirl", 1.1f, "mixing", 0.08f, "fading", 2.0f, "cooling", 0.3f, NULL);
		for (i = 0; i < TONGUES; i++)
			house->tongues[i] = lrg_air_smoke_add_source (air, middle, 0.045f, NULL, 0.0f, 0.0f);
	}
	/* the fine air goes to where it is needed: a shot had it last */
	if (all->n > 0)
		lrg_air_smoke_set_center (air, middle);
	for (i = 0; i < TONGUES; i++)
	{
		const gdouble phase = 2.4 * i;
		const gdouble swell = 0.55 + 0.45 * sin (11.0 * t + 5.0 * phase) * sin (5.3 * t + phase);
		gfloat        at[3] = { 0.0f, 0.0f, 0.0f };
		gdouble       watts = 0.0;

		if (all->n > 0)
		{
			const gfloat *cell = all->at[i % all->n];
			gfloat        crate[3];
			gfloat        out[3];
			const guint   side = i / MAX (all->n, 1u) % 3u;

			lrg_entity3d_get_world_position (thing_of (house, "Dry crate"), crate);
			for (k = 0; k < 3; k++)
				out[k] = cell[k] - crate[k] < 0.0f ? -1.0f : 1.0f;
			memcpy (at, cell, sizeof at);
			at[0] += 0.09f * (gfloat) sin (7.0 * t + phase);
			at[2] += 0.09f * (gfloat) cos (6.0 * t + 2.0 * phase);
			at[1] += 0.07f * (gfloat) sin (3.0 * t + 3.0 * phase);
			/* at one of the two sides of its corner, or on the lid */
			if (side == 2 && cell[1] > 0.25f)
				at[1] = 0.53f;
			else
				at[side == 0 ? 0 : 2] = crate[side == 0 ? 0 : 2] + 0.35f * out[side == 0 ? 0 : 2];
			/* five faces of half a metre, eight cells */
			watts = 1.25 * BURNS_WITH * MIN (all->n, 8u) / 8.0 / TONGUES * swell * 1.6;
		}
		/* 15 g of soot for a kilogram of wood, and eight times as much in the flame as leaves it;
		 * six times the heat of a crate, which burns thirty times as fast (both by eye) */
		lrg_air_smoke_set_source (air, house->tongues[i], at, (gfloat) (8.0 * 0.015 * watts / 12.3e6), (gfloat) (6.0 * watts));
	}
}

/* What a fire sounds like: a hundred millionth of its heat as a deep roar, and pockets of
 * steam that burst (both guesses). */
static void
hear_flames (House        *house,
             const gfloat *at,
             gdouble       watts)
{
	const guint        n = RATE / 30u;           /* two steps, half over the next */
	g_autofree gfloat *samples = g_new0 (gfloat, n);
	const gdouble      loud = sqrt (1e-8 * watts * 413.0 / (4.0 * G_PI));
	gdouble            pop = 0.0, fades = 0.0, turn = 0.0, tone = 0.0;
	guint              i;

	if (house->chance == NULL)
		house->chance = g_rand_new_with_seed (3);
	if (!(watts > 0.0))
		return;
	for (i = 0; i < n; i++)
	{
		const gdouble white = 2.0 * g_rand_double (house->chance) - 1.0;
		const gdouble edge = sin (G_PI * (i + 0.5) / n);

		house->roar[0] += (white - house->roar[0]) * 0.035;
		house->roar[1] += (house->roar[0] - house->roar[1]) * 0.02;
		if (g_rand_double (house->chance) < watts / 75e3 * 14.0 / RATE)
		{
			pop = 0.7 * pow (g_rand_double (house->chance), 4.0) + 0.03;
			fades = exp (-1.0 / (RATE * (0.0004 + 0.0025 * g_rand_double (house->chance))));
			turn = 2.0 * G_PI * (1200.0 + 4000.0 * g_rand_double (house->chance)) / RATE;
			tone = 0.0;
		}
		tone += turn;
		samples[i] = (gfloat) (edge * edge * (loud * 11.0 * (0.45 * house->roar[0] + 3.0 * house->roar[1])) + pop * (0.6 * sin (tone) + 0.7 * white) * MIN (1.0, (n - i) / 200.0));
		pop *= fades;
	}
	{
		g_autoptr(LrgAirPulse) pulse = lrg_air_pulse_new (LRG_AIR_PULSE_OTHER, samples, n, at, lrg_world3d_get_fixed_time (house->world));

		lrg_air_sound_bus_emit (lrg_air_sound_bus_get (house->world), pulse);
	}
}

static LrgFireSystem *
make_fire (House *house)
{
	g_autoptr(LrgLightComponent) light = lrg_light_component_new ();
	const gfloat                 at[3] = { -0.55f, 0.95f, 0.75f };

	house->fire = lrg_fire_system_new (lrg_world3d_get_destruction (house->world));
	g_object_set (house->fire, "cell-size", 0.25, NULL);
	house->glow = lrg_entity3d_new_with_name ("Glow");
	g_object_set (light, "kind", LRG_LIGHT3D_POINT, "intensity", 0.0f, "range", 5.0f, "color-r", 1.0f, "color-g", 0.55f, "color-b", 0.22f, NULL);
	lrg_entity3d_add_component (house->glow, LRG_COMPONENT (light));
	lrg_entity3d_set_position (house->glow, at);
	lrg_world3d_add_entity (house->world, house->glow);
	return house->fire;
}

/* the same torch to each, all round its foot */
static void
hold_torch (House       *house,
            const gchar *name)
{
	gfloat  at[3];
	gdouble low[3];

	lrg_entity3d_get_world_position (thing_of (house, name), at);
	low[0] = at[0];
	/* its flames, not the floor under them */
	low[1] = 0.20;
	low[2] = at[2];
	(void) lrg_fire_system_ignite (house->fire, low, 0.29, 950.0);
}

static void
burn_on (House *house)
{
	const gfloat at[3] = { -0.55f, 0.5f, 0.2f };
	Burning      all;
	gdouble      watts;

	memset (&all, 0, sizeof all);
	lrg_fire_system_step (house->fire, 1.0 / 60.0);
	lrg_fire_system_foreach_cell (house->fire, count_cell, &all);
	watts = 1.25 * BURNS_WITH * MIN (all.n, 8u) / 8.0;
	feed_flames (house, &all, house->time);
	hear_flames (house, at, watts);
	g_object_set (lrg_entity3d_get_component (house->glow, LRG_TYPE_LIGHT_COMPONENT), "intensity",
	              (gfloat) (3.2 * watts / 75e3 * (0.85 + 0.1 * sin (23.0 * house->time) + 0.05 * sin (61.0 * house->time))), NULL);
}

static gdouble
weighs (House       *house,
        const gchar *name)
{
	return lrg_weight_component_get_mass (LRG_WEIGHT_COMPONENT (part_of (house, name, LRG_TYPE_WEIGHT_COMPONENT)));
}

static gboolean
scene_fire (House *house)
{
	static const gchar *const names[3] = { "Dry crate", "Wet crate", "Bricks" };
	guint                     i;

	if (house->frame == 1)
	{
		put_away (house);
		(void) make_fire (house);
	}
	if (house->frame == 3)
		pour_on (house, "Wet crate", NULL, 0.0, 1.6);
	look (house, 0.45f, 1.20f, 2.45f, 0.45f, 0.55f, 0.0f, 62.0f);
	if (house->time >= 0.8 && house->time < 1.6)
		for (i = 0; i < 3; i++)
			hold_torch (house, names[i]);
	burn_on (house);
	say (house, 0, "A fire: the same torch all round dry pine, wet pine and brick");
	say (house, 1, "Everything burns %.0f times as fast as in life.  Dry crate: %.1f kg, wet crate: %.1f kg; what lies beside it on the floor does not catch fire", FASTER, weighs (house, "Dry crate"),
	     weighs (house, "Wet crate"));
	return house->time < 18.0;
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
	look (house, 0.55f, 1.55f, -0.45f, 1.10f, 1.30f, -2.6f, 66.0f);
	say (house, 0, "A shout in the next room, %.0f dB at 1 m", SHOUT);
	if (i == 0)
		say (house, 1, "The wall takes %.0f dB at 500 Hz, the door \"made-of: pine\" %.0f: it is the door one hears", loss_of (house, "North wall"), loss_of (house, "Door"));
	else if (i == 1)
		say (house, 1, "Another word in the file, the same picture: the door \"made-of: concrete\" takes %.0f dB", loss_of (house, "Door"));
	else
		say (house, 1, "And with the door open");
	return house->time < 3.0 * turn;
}

/* what happens in both houses at the same time; each says what it has to */
static gboolean
scene_both (House *house)
{
	static const gchar *const both[] = { "Falling crate", "Falling tin", "Falling brick", "Falling ball" };
	const Target             *door = &targets[0];
	const gdouble             t = house->time;
	guint                     i;

	if (house->frame == 1)
	{
		put_away (house);
		(void) make_fire (house);
	}
	house->views[0].rule = FALSE;
	if (t < 3.0)
	{
		look (house, 1.95f, 1.52f, -1.75f, door->at[0], door->at[1], door->at[2], 34.0f);
		house->ears[0] = 1.9f;
		house->ears[1] = 1.6f;
		house->ears[2] = 0.4f;
		house->apart = TRUE;
		if (house->next == 0 && t >= 0.8)
		{
			house->next++;
			shoot (house, door->from, door->at);
		}
		say (house, 0, "The same level twice, the same things done to both: a shot at the door");
	}
	else if (t < 7.0)
	{
		look (house, -0.3f, 1.15f, 2.55f, -0.45f, 0.45f, 1.2f, 66.0f);
		if (house->next == 1 && t >= 3.6)
		{
			house->next++;
			for (i = 0; i < G_N_ELEMENTS (both); i++)
			{
				LrgEntity3D *entity = thing_of (house, both[i]);
				const gfloat at[3] = { -1.05f + 0.42f * (gfloat) i, 1.15f, 1.3f };

				lrg_entity3d_set_position (entity, at);
				lrg_entity3d_set_active (entity, TRUE);
			}
		}
		say (house, 0, "The same level twice, the same things done to both: a crate, a tin, a brick and a ball fall");
	}
	else
	{
		look (house, -0.15f, 1.05f, 2.05f, -0.45f, 0.45f, 0.1f, 54.0f);
		if (t >= 7.4 && t < 8.2)
			hold_torch (house, "Dry crate");
		say (house, 0, "The same level twice, the same things done to both: a torch to the crate");
	}
	burn_on (house);
	return t < 12.0;
}

static gboolean
scene_off (House *house)
{
	const gboolean on = scene_both (house);

	if (house->twin == NULL)
		return on;
	house->twin->frame++;
	(void) scene_both (house->twin);
	house->twin->frame--;
	/* the older one on the left, and in the left ear */
	house->views[1] = house->views[0];
	house->views[0] = house->twin->views[0];
	house->n_views = 2;
	house->views[0].name = "materials: off";
	house->views[1].name = "materials: on";
	if (house->time < 3.0)
		say (house, 1, "Left: a wall for bullets, as before there were materials.  Right: pine.  The left is heard on the left, the right on the right");
	else if (house->time < 7.0)
		say (house, 1, "Left: each weighs 1 kg, and the wardrobe, lighter than the air in its place, hangs at the ceiling.  Right: %.1f, %.1f, %.1f and %.2f kg", weighs (house, "Falling crate"), weighs (house, "Falling tin"),
		     weighs (house, "Falling brick"), weighs (house, "Falling ball"));
	else
		say (house, 1, "Left: nobody told the fire what a crate is.  Right: it burns, %.0f times as fast as in life", FASTER);
	return on;
}

/* ten seconds that say what was seen */
static gboolean
scene_end (House *house)
{
	const gfloat t = (gfloat) house->time;

	if (house->frame == 1)
		put_away (house);
	look (house, 2.35f - 0.06f * t, 1.65f, 2.25f, -0.55f - 0.05f * t, 0.85f, -1.6f, 62.0f);
	say (house, 0, "One line for each thing, one line for the level");
	say (house, 1, "%s", "materials: {weight: on, friction: on, breaking: on, impacts: on, sound: on, heat: on, soaking: on}.  Without it all is as it was");
	return t < 4.0f;
}

static gboolean (*const scenes[N_SCENES]) (House *house) = { scene_words, scene_shots, scene_fall, scene_splash, scene_fire, scene_shout, scene_off, scene_end };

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

/* where a place of the room is in a picture of @wide by @high */
static gboolean
seen_at (LrgCamera3D  *camera,
         const gfloat *at,
         gint          wide,
         gint          high,
         Vector2      *out)
{
	g_autoptr(GrlVector3) place = grl_vector3_new (at[0], at[1], at[2]);
	GrlVector2            screen = { 0.0f, 0.0f };

	if (!lrg_camera3d_project_point (camera, place, wide, high, &screen, NULL))
		return FALSE;
	out->x = screen.x;
	out->y = screen.y;
	return TRUE;
}

static void
fill_four (const Vector2 *q,
           Color          color)
{
	/* whichever way round they are */
	DrawTriangle (q[0], q[1], q[2], color);
	DrawTriangle (q[0], q[2], q[1], color);
	DrawTriangle (q[0], q[2], q[3], color);
	DrawTriangle (q[0], q[3], q[2], color);
}

/* sixteen centimetres of rule on the face that is looked at, under the place */
static void
draw_rule (House       *house,
           const View  *view,
           LrgCamera3D *camera,
           gint         wide,
           gint         high)
{
	/* so that it is read from left to right */
	const gfloat way = view->axis == 0 ? (view->eye[2] > view->at[2] ? 1.0f : -1.0f) : (view->eye[0] < view->at[0] ? 1.0f : -1.0f);
	gint         i;

	for (i = -1; i <= 16; i++)
	{
		const gfloat from = i < 0 ? -0.08f : -0.08f + 0.01f * (gfloat) i - 0.0006f, to = i < 0 ? 0.08f : from + 0.0012f;
		const gfloat tall = i < 0 ? 0.016f : i % 5 == 0 ? 0.0085f : 0.0055f;
		Vector2      q[4];
		guint        k;
		gboolean     whole = TRUE;

		for (k = 0; k < 4; k++)
		{
			gfloat at[3] = { view->at[0], view->at[1] - 0.034f, view->at[2] };

			at[view->axis] += way * (k == 0 || k == 3 ? from : to);
			at[1] -= k >= 2 ? tall : 0.0f;
			whole = whole && seen_at (camera, at, wide, high, &q[k]);
		}
		if (!whole)
			return;
		fill_four (q, i < 0 ? (Color) { 226, 188, 62, 255 } : (Color) { 24, 22, 18, 255 });
		if (i >= 0 && i % 5 == 0 && i < 16)
			DrawTextEx (house->small, TextFormat ("%d", i), (Vector2) { q[3].x + 2.0f, q[3].y - 2.0f }, 0.62f * (gfloat) house->small.baseSize, 0.0f, (Color) { 24, 22, 18, 255 });
	}
}

static void
draw_view (House            *house,
           LrgWorld3D       *world,
           guint             which,
           GrlRenderTexture *canvas,
           gint              wide)
{
	const View            *view = &house->views[which];
	g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();

	lrg_camera3d_set_position_xyz (camera, view->eye[0], view->eye[1], view->eye[2]);
	lrg_camera3d_set_target_xyz (camera, view->target[0], view->target[1], view->target[2]);
	lrg_camera3d_set_fovy (camera, view->fov);
	lrg_world3d_renderer_render (house->renderers[which], world, camera, canvas, 0, 0);
	rlDrawRenderBatchActive ();
	grl_render_texture_begin (canvas);
	if (house->scene == 0)
		write_words (house, camera);
	if (view->rule)
		draw_rule (house, view, camera, wide, house->height);
	if (view->name != NULL)
	{
		const Vector2 size = MeasureTextEx (house->small, view->name, (float) house->small.baseSize, 0.0f);

		DrawRectangle (0, 0, (int) size.x + 34, (int) size.y + 14, (Color) { 14, 16, 20, 185 });
		write_line (house, view->name, 16, 6, FALSE);
	}
	rlDrawRenderBatchActive ();
	grl_render_texture_end (canvas);
}

static void
draw (House *house)
{
	g_autofree gchar *gain = g_strdup_printf ("Sound: %.0f dB are a full sample, in all scenes", FULL_SCALE);
	const gint        bar = house->height * 92 / 720;
	guint             i;

	grl_window_begin_drawing (house->window);
	if (house->n_views == 1)
		draw_view (house, house->world, 0, house->canvas, house->width);
	else
		for (i = 0; i < 2; i++)
			draw_view (house, house->twin != NULL && i == 0 ? house->twin->world : house->world, i, house->halves[i], house->width / 2);
	grl_render_texture_begin (house->canvas);
	for (i = 0; house->n_views == 2 && i < 2; i++)
	{
		g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (house->halves[i]);

		DrawTextureRec (*(const Texture2D *) grl_texture_get_handle (texture), (Rectangle) { 0.0f, 0.0f, (gfloat) (house->width / 2), (gfloat) -house->height },
		                (Vector2) { (gfloat) (i * (guint) house->width / 2u), 0.0f }, WHITE);
	}
	if (house->n_views == 2)
		DrawRectangle (house->width / 2 - 1, 0, 3, house->height, (Color) { 14, 16, 20, 255 });
	DrawRectangle (0, house->height - bar, house->width, bar, (Color) { 14, 16, 20, 185 });
	write_line (house, house->line[0], 30, (gfloat) (house->height - bar + 8), TRUE);
	write_line (house, house->line[1], 30, (gfloat) (house->height - bar * 44 / 92), FALSE);
	{
		const Vector2 size = MeasureTextEx (house->small, gain, (float) house->small.baseSize, 0.0f);

		if (house->time < 4.0 && house->scene != 1)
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

	const gfloat *hears = house->apart ? house->ears : house->views[0].eye;

	/* Who runs a metre in a frame has a storm in the ears.  A cut is no run: for one frame
	 * the ears are far away, which is how the air knows that they were put somewhere else. */
	lrg_entity3d_get_world_position (house->ear, was);
	if (was[0] < 100.0f && fabsf (was[0] - hears[0]) + fabsf (was[1] - hears[1]) + fabsf (was[2] - hears[2]) > 0.3f)
	{
		const gfloat away[3] = { 200.0f, 200.0f, 200.0f };

		lrg_entity3d_set_position (house->ear, away);
	}
	else
		lrg_entity3d_set_position (house->ear, hears);
	facing[1] = atan2f (-(house->views[0].target[0] - hears[0]), -(house->views[0].target[2] - hears[2]));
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
	gsize              n = 0, m = 0;
	g_autofree gfloat *part = lrg_audio_mixer_render (house->mixer, RATE / 60u, &n);
	g_autofree gfloat *left = house->twin != NULL ? lrg_audio_mixer_render (house->twin->mixer, RATE / 60u, &m) : NULL;
	const guint        at = house->sound->len;
	guint              i;

	g_array_set_size (house->sound, at + RATE / 60u * 2u);
	for (i = 0; i < RATE / 60u * 2u && i < n; i++)
	{
		gdouble raw = part[i];
		gfloat  x;

		/* each of two houses in its own ear, both ears of it */
		if (left != NULL)
			raw = (i & 1u) != 0 ? 0.5 * (part[i - 1u] + part[i]) : i + 1u < m ? 0.5 * (left[i] + left[i + 1u]) : 0.0;
		x = without_rumble (house, i & 1u, ROOM * raw);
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
	House             twin;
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
	for (s = 0; s < 2; s++)
	{
		house.halves[s] = grl_render_texture_new (width / 2, height);
		house.renderers[s] = lrg_world3d_renderer_new ();
		lrg_world3d_renderer_set_base_dir (house.renderers[s], "data/house");
	}
	house.large = load_font (height * 32 / 720);
	house.small = load_font (height * 21 / 720);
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
		memset (&twin, 0, sizeof twin);
		house.twin = NULL;
		twin.scene = s;
		if (!open_house (&house, FALSE, &error) || (s == 6 && !open_house (&twin, TRUE, &error)))
		{
			g_printerr ("house: %s\n", error->message);
			return 1;
		}
		prepare_air (&house);
		if (s == 6)
		{
			lrg_substance_parts_set_factor (lrg_substance_parts_ensure (G_OBJECT (house.world)), "heat", FASTER);
			prepare_air (&twin);
			house.twin = &twin;
		}
		while (on)
		{
			house.frame++;
			on = scenes[s] (&house);
			house.frame--;
			if (house.twin != NULL)
				step (house.twin);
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
		if (house.twin != NULL)
			close_house (&twin);
		house.twin = NULL;
		memset (house.tongues, 0, sizeof house.tongues);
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
	for (s = 0; s < 2; s++)
	{
		lrg_world3d_renderer_release (house.renderers[s]);
		g_clear_object (&house.renderers[s]);
		g_clear_object (&house.halves[s]);
	}
	g_clear_object (&house.canvas);
	g_clear_object (&house.window);
	g_array_unref (house.sound);
	return 0;
}

/* ==========================================================================
 * To be walked through
 * ========================================================================== */

/* @frames: 0 for as long as somebody likes; else so many, in which nobody has to press
 * anything: a shot, water, a torch and the switch, one after the other */
static int
play (gint width,
      gint height,
      guint frames)
{
	g_autoptr(LrgCharacterController) walker = lrg_character_controller_new (0.25f, 1.75f);
	g_autoptr(GError)                 error = NULL;
	House                             house;
	gfloat                            at[3] = { 1.9f, 0.02f, 2.0f }, turned[2] = { 0.65f, -0.12f }, falls = 0.0f;
	gboolean                          on = TRUE;
	guint                             count = 0;

	memset (&house, 0, sizeof house);
	house.width = width;
	house.height = height;
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (frames > 0 ? FLAG_WINDOW_HIDDEN : FLAG_VSYNC_HINT);
	house.window = grl_window_new (width, height, "house");
	if (!IsWindowReady ())
	{
		g_printerr ("house: no window\n");
		return 1;
	}
	house.small = load_font (height * 21 / 720);
	house.large = load_font (height * 32 / 720);
	house.renderers[0] = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (house.renderers[0], "data/house");
	if (!open_house (&house, FALSE, &error))
	{
		g_printerr ("house: %s\n", error->message);
		return 1;
	}
	lrg_character_controller_set_physics (walker, lrg_world3d_get_physics (house.world), G_MAXUINT32);
	(void) make_fire (&house);
	house.water = lrg_liquid_particles_component_get_particles (LRG_LIQUID_PARTICLES_COMPONENT (part_of (&house, "Water", LRG_TYPE_LIQUID_PARTICLES_COMPONENT)));
	hold_water (&house);
	if (frames == 0)
		DisableCursor ();
	while (frames > 0 ? count < frames : !WindowShouldClose ())
	{
		const gfloat  dt = frames > 0 ? 1.0f / 60.0f : MIN (GetFrameTime (), 0.05f);
		const Vector2 mouse = frames > 0 ? (Vector2) { 0.0f, 0.0f } : GetMouseDelta ();
		const gfloat  side = (gfloat) (IsKeyDown (KEY_D) - IsKeyDown (KEY_A)), ahead = (gfloat) (IsKeyDown (KEY_W) - IsKeyDown (KEY_S)) + (frames > 0 && count < 40 ? 1.0f : 0.0f);
		const gfloat  fast = IsKeyDown (KEY_LEFT_SHIFT) ? 3.2f : 1.6f;
		gfloat        way[3], eye[3], look_at[3], move[3];
		LrgRayHit     hit;
		LrgEntity3D  *before = NULL;
		LrgCharacterMove moved;
		guint         k;

		memset (&moved, 0, sizeof moved);
		turned[0] -= 0.0025f * mouse.x;
		turned[1] = CLAMP (turned[1] - 0.0025f * mouse.y, -1.45f, 1.45f);
		way[0] = -sinf (turned[0]) * cosf (turned[1]);
		way[1] = sinf (turned[1]);
		way[2] = -cosf (turned[0]) * cosf (turned[1]);
		falls = MAX (falls - 9.81f * dt, -20.0f);
		move[0] = (-sinf (turned[0]) * ahead + cosf (turned[0]) * side) * fast * dt;
		move[1] = falls * dt;
		move[2] = (-cosf (turned[0]) * ahead - sinf (turned[0]) * side) * fast * dt;
		if (lrg_character_controller_move (walker, at, move, TRUE, &moved))
			memcpy (at, moved.position, sizeof at);
		if (moved.grounded)
			falls = 0.0f;
		for (k = 0; k < 3; k++)
		{
			eye[k] = at[k] + (k == 1 ? 1.62f : 0.0f);
			look_at[k] = eye[k] + way[k];
		}
		/* what is before one, and what it is made of */
		if (lrg_dynamics_world_raycast (lrg_world3d_get_physics (house.world), eye, way, 8.0f, G_MAXUINT32, LRG_PHYSICS_NO_BODY, &hit))
			before = lrg_world3d_find_body_entity (house.world, hit.body);
		if (IsMouseButtonPressed (MOUSE_BUTTON_LEFT) || (frames > 0 && count == 20))
			shoot (&house, eye, look_at);
		if (house.water != NULL && (IsMouseButtonPressed (MOUSE_BUTTON_RIGHT) || (frames > 0 && count == 30)))
		{
			const gfloat out[3] = { eye[0] + 0.5f * way[0], eye[1] + 0.5f * way[1], eye[2] + 0.5f * way[2] }, speed[3] = { 5.0f * way[0], 5.0f * way[1] + 0.8f, 5.0f * way[2] };

			(void) lrg_liquid_particles_add_ball (house.water, 0, out, 0.08f, speed);
			if (before != NULL && lrg_entity3d_get_component (before, LRG_TYPE_CONDITION_COMPONENT) != NULL)
				(void) lrg_condition_component_happen (LRG_CONDITION_COMPONENT (lrg_entity3d_get_component (before, LRG_TYPE_CONDITION_COMPONENT)), LRG_CONDITION_WATER, hit.point, 0.2, 0.5);
		}
		if ((IsKeyDown (KEY_F) || (frames > 0 && count >= 40 && count < 60)) && before != NULL)
		{
			const gdouble torch[3] = { hit.point[0], hit.point[1], hit.point[2] };

			(void) lrg_fire_system_ignite (house.fire, torch, 0.2, 1000.0);
		}
		if (IsKeyPressed (KEY_M) || (frames > 0 && (count == 80 || count == 90)))
		{
			on = !on;
			if (on)
				lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (house.world)), LRG_SUBSTANCE_PARTS_ALL, LRG_SUBSTANCE_SWITCH_UNSAID);
			else
				lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (house.world)), LRG_SUBSTANCE_PARTS_ALL, LRG_SUBSTANCE_SWITCH_OFF);
		}
		house.time = (gdouble) count / 60.0;
		burn_on (&house);
		look (&house, eye[0], eye[1], eye[2], look_at[0], look_at[1], look_at[2], 65.0f);
		{
			const gfloat ears[3] = { turned[1], turned[0], 0.0f };

			lrg_entity3d_set_position (house.ear, eye);
			lrg_entity3d_set_rotation_euler (house.ear, ears);
		}
		lrg_world3d_step (house.world, dt);
		grl_window_begin_drawing (house.window);
		{
			g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
			g_autofree gchar      *words = NULL;

			lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
			lrg_camera3d_set_target_xyz (camera, look_at[0], look_at[1], look_at[2]);
			lrg_camera3d_set_fovy (camera, 65.0f);
			lrg_world3d_renderer_render (house.renderers[0], house.world, camera, NULL, width, height);
			DrawCircle (width / 2, height / 2, 2.0f, (Color) { 250, 248, 242, 200 });
			if (before != NULL && lrg_entity3d_get_component (before, LRG_TYPE_WEIGHT_COMPONENT) != NULL)
				g_object_get (lrg_entity3d_get_component (before, LRG_TYPE_WEIGHT_COMPONENT), "made-of", &words, NULL);
			if (words != NULL)
				write_line (&house, TextFormat ("%s: %s", lrg_entity3d_get_name (before), words), 24, (gfloat) height - 64.0f, TRUE);
			write_line (&house, on ? "Materials: on (M).  Left: a shot, right: water, F: a torch" : "Materials: off (M): as it was before there were any", 24, 14, FALSE);
		}
		grl_window_end_drawing (house.window);
		count++;
	}
	g_print ("walked %u frames, to %.2f %.2f %.2f\n", count, at[0], at[1], at[2]);
	close_house (&house);
	lrg_world3d_renderer_release (house.renderers[0]);
	g_clear_object (&house.renderers[0]);
	g_clear_object (&house.window);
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
	gint                      frames = 0;
	gboolean                  picture = FALSE;
	gboolean                  walk = FALSE;
	gboolean                  license = FALSE;
	g_auto(GStrv)             rest = NULL;
	const GOptionEntry        entries[] = {
		{ "play", 0, 0, G_OPTION_ARG_NONE, &walk, "Walk through it", NULL },
		{ "frames", 0, 0, G_OPTION_ARG_INT, &frames, "With --play: so many, by themselves and without a window", "N" },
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
	if (walk)
		return play (width, height, (guint) MAX (frames, 0));
	if (picture)
		return show (NULL, NULL, (gint) g_ascii_strtoll (rest[0], NULL, 10), g_ascii_strtod (rest[1], NULL), rest[2], width, height);
	if (film != NULL && sound == NULL)
		sound = g_strconcat (film, ".wav", NULL);
	return sound != NULL ? show (film, sound, scene, 0.0, NULL, width, height) : tell ();
}
