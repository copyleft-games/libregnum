/* stumble.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Somebody limp and somebody who tries to stay up: pushed, dropped, hit by a ball, on
 * concrete and on ice, and shot at, soberly.  Every movement after the first touch is
 * worked out by muscles of limited strength and what the feet get from the floor
 * (LrgLivingBody); no recorded animation of falling or stumbling is played.
 *
 *   stumble                          what comes of each scene, as text
 *   stumble --film FILE.mp4          all of it as a film with sound (needs ffmpeg)
 *   stumble --film FILE.mp4 --scene 3,4
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const gchar *license_text =
	"stumble - people who try to stay up\n"
	"Copyright (C) 2026  Zach Podbielniak\n\n"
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

#define RATE (48000)
#define MOST_PEOPLE (3)

typedef enum
{
	DO_BALL,        /* a ball of 5 kg, @much m/s */
	DO_PUSH,        /* @much N s along @way at the chest, within 0.2 s */
	DO_DROP,        /* let go @much m over the floor */
	DO_SHOT,        /* a bullet: @much is its kind, see bullets[] */
} Deed;

typedef struct
{
	const gchar *look;
	const gchar *outfit;
	gfloat       z;
	gfloat       turn;              /* radians */
	gboolean     limp;              /* from the moment it begins */
	gfloat       strength;
	Deed         deed;
	gfloat       much;
	gfloat       way[3];
	const gchar *from;              /* a shot: at the line between two bones, */
	const gchar *to;
	gfloat       share;             /* so far along it */
	gfloat       drama;             /* how much they make of it: 0 of stone, 1 most, 2 the stage */
} Actor;

typedef struct
{
	const gchar *title;
	const gchar *what;
	const gchar *how;
	const gchar *level;
	gfloat       begin;             /* s until it happens */
	gfloat       until;             /* s it lasts */
	gboolean     slowly;            /* and then again at half the speed */
	gfloat       eye[3];
	gfloat       target[3];
	guint        n;
	Actor        who[MOST_PEOPLE];
} Take;

static const struct
{
	const gchar *name;
	gdouble      mass;
	gdouble      diameter;
	gdouble      length;
	gdouble      speed;
} bullets[] = {
	{ "9 mm", 0.008, 0.00901, 0.0155, 350.0 },
	{ "12/70 slug", 0.028, 0.0185, 0.021, 430.0 },
};

/* Where the camera stands for one, for two side by side and for three. */
#define ONE   { 1.3f, 1.35f, 4.9f }, { 0.15f, 0.62f, 0.0f }
#define AHEAD { 2.6f, 1.50f, 6.0f }, { 1.25f, 0.62f, 0.0f }
#define TWO   { 6.4f, 1.55f, 0.5f }, { 0.0f, 0.62f, 0.0f }
#define THREE { 9.0f, 2.0f, 0.7f }, { 0.0f, 1.15f, 0.0f }
#define LOOK_SAM  "wound/shirt"
#define LOOK_VEST "wound/vest"
#define NOBODY { NULL, NULL, 0.0f, 0.0f, FALSE, 0.0f, DO_BALL, 0.0f, { 0.0f, 0.0f, 0.0f }, NULL, NULL, 0.0f, 1.0f }

#define PUSHED(z_, strength_, much_, x_, z2_) \
	{ LOOK_SAM, NULL, z_, 0.0f, FALSE, strength_, DO_PUSH, much_, { x_, 0.0f, z2_ }, NULL, NULL, 0.0f, 1.0f }
#define SHOT(look_, outfit_, kind_, from_, to_, share_, drama_) \
	{ look_, outfit_, 0.0f, 0.0f, FALSE, 1.0f, DO_SHOT, kind_, { 0.0f, 0.0f, 0.0f }, from_, to_, share_, drama_ }

#define WORKED_OUT "Worked out: muscles of limited strength, balance, steps, contacts. Not worked out: how they stand before it."
#define CHOSEN "Worked out: momentum, what fails, muscles, steps. Chosen, no physics: the flinch, its size and side."

static const Take takes[] = {
	{ "A ball of 5 kg at 6 m/s: limp, and alive", "On the left every muscle lets go as the ball comes. On the right the same body tries to stay up.", WORKED_OUT,
	  "hall", 0.5f, 4.5f, FALSE, TWO, 2, {
		{ LOOK_SAM, NULL, 0.9f, 0.0f, TRUE, 1.0f, DO_BALL, 6.0f, { 0.0f, 0.0f, 0.0f }, NULL, NULL, 0.0f, 1.0f },
		{ LOOK_SAM, NULL, -0.9f, 0.0f, FALSE, 1.0f, DO_BALL, 6.0f, { 0.0f, 0.0f, 0.0f }, NULL, NULL, 0.0f, 1.0f }, NOBODY } },
	{ "A push from behind: 20 N s", "Within 0.2 s at the chest. A sway, and no step.", WORKED_OUT,
	  "hall", 0.5f, 3.0f, FALSE, ONE, 1, { PUSHED (0.0f, 1.0f, 20.0f, 1.0f, 0.0f), NOBODY, NOBODY } },
	{ "40 N s", "The point where he would come to rest is outside of his feet: he has to step.", WORKED_OUT,
	  "hall", 0.5f, 3.5f, FALSE, ONE, 1, { PUSHED (0.0f, 1.0f, 40.0f, 1.0f, 0.0f), NOBODY, NOBODY } },
	{ "55 N s", "One step does not do. Each foot goes where the weight is going.", WORKED_OUT,
	  "hall", 0.5f, 4.5f, FALSE, ONE, 1, { PUSHED (0.0f, 1.0f, 55.0f, 1.0f, 0.0f), NOBODY, NOBODY } },
	{ "75 N s, from behind and the side: caught", "The leg goes that can catch it, to where the weight will be when it lands.", WORKED_OUT,
	  "hall", 0.5f, 4.5f, FALSE, ONE, 1, { PUSHED (0.0f, 1.0f, 75.0f, 0.878f, 0.479f), NOBODY, NOBODY } },
	{ "35 N s, from the side", "The leg that is free goes over the other one, as people do. While it passes, his two legs do not stop each other: simplified.", WORKED_OUT,
	  "hall", 0.5f, 4.0f, FALSE, ONE, 1, { PUSHED (0.0f, 1.0f, 35.0f, 0.0f, 1.0f), NOBODY, NOBODY } },
	{ "80 N s: a stumble, and a fall", "He falls when the next foot does not get there in time. No timer and no dice. The hands go to where the ground comes.", WORKED_OUT,
	  "hall", 0.5f, 4.5f, FALSE, AHEAD, 1, { PUSHED (0.0f, 1.0f, 80.0f, 1.0f, 0.0f), NOBODY, NOBODY } },
	{ "The same push on ice and on concrete: 35 N s", "Soles of rubber: friction 0.75 on concrete, 0.05 on ice, both from the library of materials.", WORKED_OUT,
	  "ice", 0.5f, 4.0f, FALSE, TWO, 2, { PUSHED (0.9f, 1.0f, 35.0f, 1.0f, 0.0f), PUSHED (-0.9f, 1.0f, 35.0f, 1.0f, 0.0f), NOBODY } },
	{ "Let go 0.5, 1 and 2 m above the floor", "Toes first; then the legs give and brake, as hard as they are strong.", WORKED_OUT,
	  "hall", 0.1f, 3.5f, FALSE, THREE, 3, {
		{ LOOK_SAM, NULL, 1.5f, 0.0f, FALSE, 1.0f, DO_DROP, 0.5f, { 0.0f, 0.0f, 0.0f }, NULL, NULL, 0.0f, 1.0f },
		{ LOOK_SAM, NULL, 0.0f, 0.0f, FALSE, 1.0f, DO_DROP, 1.0f, { 0.0f, 0.0f, 0.0f }, NULL, NULL, 0.0f, 1.0f },
		{ LOOK_SAM, NULL, -1.5f, 0.0f, FALSE, 1.0f, DO_DROP, 2.0f, { 0.0f, 0.0f, 0.0f }, NULL, NULL, 0.0f, 1.0f } } },
	{ "Getting up", "Over, onto hands and knees, feet under the body, up. Put in: a force from nowhere, at most 0.3 of his weight (rise-help); without it he stays down.",
	  "Goals of poses, no recorded animation. Once he stands nothing helps any more: his own feet.",
	  "hall", 0.3f, 10.0f, FALSE, AHEAD, 1, { PUSHED (0.0f, 1.0f, 100.0f, 1.0f, 0.0f), NOBODY, NOBODY } },
	{ "The same push, rested and with 40 % of the strength", "45 N s. Tired or hurt: the same laws, less torque.", WORKED_OUT,
	  "hall", 0.5f, 4.5f, FALSE, TWO, 2, { PUSHED (0.9f, 1.0f, 45.0f, 1.0f, 0.0f), PUSHED (-0.9f, 0.4f, 45.0f, 1.0f, 0.0f), NOBODY } },
	{ "9 mm, upper arm", "What is seen beyond the few cm/s of its momentum he does himself, after 0.15 to 0.3 s (drama 1).", CHOSEN,
	  "hall", 0.5f, 8.0f, TRUE, ONE, 1, { SHOT (LOOK_SAM, "wound/shirt", 0, "upper_arm.L", "lower_arm.L", 0.45f, 1.0f), NOBODY, NOBODY } },
	{ "A slug of a shotgun, shoulder", "28 g at 430 m/s. Not even this throws anybody. He turns away by himself (drama 1.6 of 0 to 3) and stumbles.", CHOSEN,
	  "hall", 0.5f, 8.0f, TRUE, ONE, 1, { SHOT (LOOK_SAM, "wound/shirt", 1, "clavicle.L", "upper_arm.L", 1.0f, 1.6f), NOBODY, NOBODY } },
	{ "9 mm, thigh", "The bone broke: that leg does not bear any more.", CHOSEN,
	  "hall", 0.5f, 3.0f, TRUE, ONE, 1, { SHOT (LOOK_SAM, "wound/shirt", 0, "upper_leg.L", "lower_leg.L", 0.50f, 1.0f), NOBODY, NOBODY } },
	{ "9 mm, belly", "No muscle fails at once. He bends over it, a hand goes there (drama 1.4).", CHOSEN,
	  "hall", 0.5f, 8.0f, TRUE, ONE, 1, { SHOT (LOOK_SAM, "wound/shirt", 0, "upper_leg.L", "chest", 0.45f, 1.4f), NOBODY, NOBODY } },
	{ "9 mm, a vest that holds", "The same momentum, nothing goes in.", CHOSEN,
	  "hall", 0.5f, 6.5f, TRUE, ONE, 1, { SHOT (LOOK_VEST, "wound/vest", 0, "spine", "chest", 1.0f, 1.0f), NOBODY, NOBODY } },
	{ "9 mm, head", "Nothing steers a muscle any more. What they held runs out within 0.2 s (a guess), and tendons round off the ends of the joints.", "Worked out: momentum, what fails, the fall.",
	  "hall", 0.5f, 2.5f, TRUE, ONE, 1, { SHOT (LOOK_SAM, "wound/shirt", 0, "neck", "head", 1.9f, 1.0f), NOBODY, NOBODY } },
};

typedef struct
{
	LrgEntity3D        *entity;
	LrgPersonComponent *person;
	LrgLivingComponent *living;
	LrgWoundComponent  *wounds;
	const Actor        *actor;
	guint               steps;
	gdouble             peak;       /* N under the feet since it began */
	gboolean            down;
	gdouble             up_at;      /* s after it began: stands again */
	gdouble             down_at;    /* s after it began */
	LrgWoundTrack       track;
	LrgLivingLoss       loss;
} Person;

typedef struct
{
	LrgWorld3D *world;
	LrgLevel   *level;
	const Take *take;
	Person      who[MOST_PEOPLE];
	gdouble     time;
	gboolean    begun;
	guint       pushes;             /* steps of a push that are still to come */
	GArray     *thumps;             /* Thump */
} Scene;

/* Something to hear, from now on */
typedef struct
{
	gdouble loud;       /* 0 .. 1 */
	gdouble pitch;      /* Hz */
	gdouble lasts;      /* s */
	gdouble noise;      /* 0 .. 1: how much of it is no tone */
} Thump;

static void
thump (Scene   *scene,
       gdouble  loud,
       gdouble  pitch,
       gdouble  lasts,
       gdouble  noise)
{
	const Thump one = { MIN (loud, 1.0), pitch, lasts, noise };

	if (loud > 0.01)
		g_array_append_val (scene->thumps, one);
}

/* ==========================================================================
 * The scene
 * ========================================================================== */

static void
on_stepped (LrgLivingComponent *living,
            guint               foot,
            gfloat              force,
            Scene              *scene)
{
	guint i;

	for (i = 0; i < scene->take->n; i++)
		if (scene->who[i].living == living)
			scene->who[i].steps++;
	thump (scene, 0.10 + force / 6000.0, 95.0, 0.09, 0.45);
}

static void
on_landed (LrgLivingComponent *living,
           gfloat              speed,
           Scene              *scene)
{
	thump (scene, 0.12 * fabs (speed), 62.0, 0.16, 0.5);
}

static void
on_changed (LrgLivingComponent *living,
            LrgLivingState      state,
            Scene              *scene)
{
	guint i;

	for (i = 0; i < scene->take->n; i++)
		if (scene->who[i].living == living && state == LRG_LIVING_LIES)
			thump (scene, 0.35, 48.0, 0.20, 0.6);
}

static void
on_hit (LrgWoundComponent   *wounds,
        const LrgWoundTrack *track,
        guint                seed,
        Scene               *scene)
{
	guint i;

	for (i = 0; i < scene->take->n; i++)
		if (scene->who[i].wounds == wounds)
			scene->who[i].track = *track;
}

static gboolean
open_scene (Scene       *scene,
            const Take  *take,
            GError     **error)
{
	g_autofree gchar *path = g_strdup_printf ("data/stumble/%s.rlevel", take->level);
	guint             i;

	memset (scene, 0, sizeof *scene);
	scene->take = take;
	scene->thumps = g_array_new (FALSE, FALSE, sizeof (Thump));
	scene->world = lrg_world3d_new ();
	scene->level = lrg_level_load_world3d (path, scene->world, error);
	if (scene->level == NULL)
		return FALSE;
	for (i = 0; i < take->n; i++)
	{
		const Actor      *actor = &take->who[i];
		Person           *who = &scene->who[i];
		g_autofree gchar *look = g_strdup_printf ("data/%s.person.yaml", actor->look);
		const gfloat      turn[4] = { 0.0f, sinf (0.5f * actor->turn), 0.0f, cosf (0.5f * actor->turn) };
		const gfloat      at[3] = { 0.0f, actor->deed == DO_DROP ? actor->much : 0.0f, actor->z };

		who->actor = actor;
		who->entity = lrg_entity3d_new ();
		who->person = lrg_person_component_new (look);
		who->living = lrg_living_component_new ();
		g_object_set (who->person, "wait", TRUE, NULL);
		g_object_set (who->living, "strength", actor->strength, "female", 0.0f, "drama", actor->drama, NULL);
		lrg_entity3d_set_position (who->entity, at);
		lrg_entity3d_set_rotation (who->entity, turn);
		lrg_entity3d_add_component (who->entity, LRG_COMPONENT (who->person));
		if (actor->outfit != NULL)
		{
			g_autofree gchar *outfit = g_strdup_printf ("data/%s.outfit.yaml", actor->outfit);

			who->wounds = lrg_wound_component_new ();
			g_object_set (who->wounds, "outfit-path", outfit, NULL);
			g_signal_connect (who->wounds, "hit", G_CALLBACK (on_hit), scene);
			lrg_entity3d_add_component (who->entity, LRG_COMPONENT (who->wounds));
		}
		lrg_entity3d_add_component (who->entity, LRG_COMPONENT (who->living));
		g_signal_connect (who->living, "stepped", G_CALLBACK (on_stepped), scene);
		g_signal_connect (who->living, "landed", G_CALLBACK (on_landed), scene);
		g_signal_connect (who->living, "changed", G_CALLBACK (on_changed), scene);
		lrg_world3d_add_entity (scene->world, who->entity);
	}
	lrg_world3d_step (scene->world, 1.0f / 60.0f);
	return TRUE;
}

static void
close_scene (Scene *scene)
{
	guint i;

	for (i = 0; i < MOST_PEOPLE; i++)
	{
		if (scene->who[i].living != NULL)
			g_signal_handlers_disconnect_by_data (scene->who[i].living, scene);
		if (scene->who[i].wounds != NULL)
			g_signal_handlers_disconnect_by_data (scene->who[i].wounds, scene);
		g_clear_object (&scene->who[i].wounds);
		g_clear_object (&scene->who[i].living);
		g_clear_object (&scene->who[i].person);
		g_clear_object (&scene->who[i].entity);
	}
	g_clear_object (&scene->level);
	g_clear_object (&scene->world);
	g_clear_pointer (&scene->thumps, g_array_unref);
}

/* An ordinary body: a ball of 5 kg and 22 cm. */
static void
throw_ball (Scene       *scene,
            const Actor *actor)
{
	g_autoptr(LrgEntity3D)              ball = lrg_entity3d_new_with_name ("Ball");
	g_autoptr(LrgRigidBodyComponent)    body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	g_autoptr(LrgColliderComponent3D)   hull = lrg_collider_component3d_new_sphere (0.11f);
	g_autoptr(LrgMeshRendererComponent) seen = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_UV_SPHERE);
	const gfloat                        far = 0.9f;
	const gfloat                        fall = 0.5f * 9.81f * (far / actor->much) * (far / actor->much);
	const gfloat                        at[3] = { -far, 1.27f + fall, actor->z };
	const gfloat                        fast[3] = { actor->much, 0.0f, 0.0f };

	g_object_set (body, "mass", 5.0f, NULL);
	g_object_set (seen, "radius", 0.11f, NULL);
	lrg_mesh_renderer_component_set_color (seen, 0.55f, 0.20f, 0.12f, 1.0f);
	lrg_entity3d_set_position (ball, at);
	lrg_entity3d_add_component (ball, LRG_COMPONENT (seen));
	lrg_entity3d_add_component (ball, LRG_COMPONENT (hull));
	lrg_entity3d_add_component (ball, LRG_COMPONENT (body));
	lrg_world3d_add_entity (scene->world, ball);
	lrg_rigid_body_component_set_linear_velocity (body, fast);
}

static void
begin (Scene *scene)
{
	guint i;

	scene->begun = TRUE;
	for (i = 0; i < scene->take->n; i++)
	{
		Person      *who = &scene->who[i];
		const Actor *actor = who->actor;

		if (actor->limp || actor->deed == DO_DROP)
			(void) lrg_living_component_wake (who->living);
		if (actor->limp && lrg_living_component_get_body (who->living) != NULL)
			g_object_set (lrg_living_component_get_body (who->living), "awake", FALSE, NULL);
		switch (actor->deed)
		{
		case DO_BALL:
			throw_ball (scene, actor);
			break;
		case DO_PUSH:
			scene->pushes = 12;
			break;
		case DO_SHOT:
		{
			const guint  kind = (guint) actor->much;
			const gfloat way[3] = { -1.0f, 0.0f, 0.0f };
			gfloat       from[3] = { 0.0f, 0.0f, 0.0f };
			gfloat       to[3] = { 0.0f, 0.0f, 0.0f };
			LrgLoad      load;
			guint        k;

			(void) lrg_person_component_get_bone_position (who->person, actor->from, from);
			(void) lrg_person_component_get_bone_position (who->person, actor->to, to);
			for (k = 0; k < 3; k++)
				from[k] += actor->share * (to[k] - from[k]);
			from[0] += 3.0f;

			lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, bullets[kind].mass, bullets[kind].diameter, bullets[kind].speed, 0.0);
			load.length = bullets[kind].length;
			thump (scene, 1.0, kind == 0 ? 170.0 : 90.0, kind == 0 ? 0.12 : 0.22, 0.9);
			if (lrg_wound_component_strike (who->wounds, from, way, &load) == 0)
				g_printerr ("stumble: \"%s\": missed\n", scene->take->title);
			who->loss = lrg_living_loss_of_track (&who->track, 0.0);
			break;
		}
		case DO_DROP:
		default:
			break;
		}
	}
}

/* a sixtieth of a second */
static void
advance (Scene *scene)
{
	guint i;

	if (!scene->begun && scene->time >= scene->take->begin)
		begin (scene);
	for (i = 0; scene->pushes > 0 && i < scene->take->n; i++)
	{
		const Actor *actor = scene->who[i].actor;
		const gfloat one[3] = { actor->way[0] * actor->much / 12.0f, 0.0f, actor->way[2] * actor->much / 12.0f };

		if (actor->deed == DO_PUSH)
			(void) lrg_living_component_push (scene->who[i].living, "chest", one, NULL);
	}
	if (scene->pushes > 0)
		scene->pushes--;
	lrg_world3d_step (scene->world, 1.0f / 60.0f);
	scene->time += 1.0 / 60.0;
	for (i = 0; i < scene->take->n; i++)
	{
		Person        *who = &scene->who[i];
		LrgLivingBody *body = lrg_living_component_get_body (who->living);
		gfloat         at[3];

		if (body == NULL)
			continue;
		if (who->down && who->up_at <= 0.0 && lrg_living_body_get_state (body) <= LRG_LIVING_STEPS)
			who->up_at = scene->time - scene->take->begin;
		who->peak = MAX (who->peak, lrg_living_body_get_foot_force (body, 0) + lrg_living_body_get_foot_force (body, 1));
		lrg_living_body_get_balance (body, at, NULL, NULL);
		if (scene->begun && !who->down && (lrg_living_body_get_state (body) == LRG_LIVING_FALLS || lrg_living_body_get_state (body) == LRG_LIVING_LIES || (lrg_living_body_get_state (body) == LRG_LIVING_LIMP && at[1] < 0.55f)))
		{
			who->down = TRUE;
			who->down_at = scene->time - scene->take->begin;
		}
	}
}

/* the numbers of the run, for one of them */
static gchar *
tell (const Person *who)
{
	GString *text = g_string_new (NULL);

	if (who->actor->deed == DO_DROP)
		g_string_append_printf (text, "%.1f m: %.0f N under the feet, %s", who->actor->much, who->peak, who->down ? "goes down" : "stands");
	else if (who->actor->deed == DO_SHOT)
	{
		const gdouble     left = bullets[(guint) who->actor->much].mass * who->track.speed_in - who->track.mass_out * who->track.speed_out;

		g_string_append_printf (text, "%s; %.1f N s stayed: %.0f cm/s; fails: %s; ", who->track.region, left, 100.0 * left / 75.0, (who->loss & LRG_LIVING_LOSS_ALL) != 0 ? "everything" : (who->loss & LRG_LIVING_LOSS_LEGS) != 0 ? "a leg" : who->loss != 0 ? "the arm" : "nothing");
	}
	if (who->actor->deed != DO_DROP)
		g_string_append_printf (text, "%u step%s, %s", who->steps, who->steps == 1 ? "" : "s", who->down ? "" : "stays up");
	if (who->actor->deed != DO_DROP && who->down)
		g_string_append_printf (text, "down after %.1f s", who->down_at);
	if (who->up_at > 0.0)
		g_string_append_printf (text, ", stands again after %.1f s", who->up_at);
	return g_string_free (text, FALSE);
}

static gchar *
tell_all (const Scene *scene)
{
	GString *text = g_string_new (NULL);
	guint    i;

	for (i = 0; scene->begun && i < scene->take->n; i++)
	{
		g_autofree gchar *one = tell (&scene->who[i]);

		g_string_append_printf (text, "%s%s", i > 0 ? "     |     " : "", one);
	}
	return g_string_free (text, FALSE);
}

/* ==========================================================================
 * Pictures and sound
 * ========================================================================== */

typedef struct
{
	GrlWindow          *window;
	GrlRenderTexture   *whole;
	LrgWorld3DRenderer *renderer;
	Font                large;
	Font                small;
	gint                width;
	gint                height;
	FILE               *pipe;
	GArray             *sound;      /* gfloat, mono */
	guint               frames;
} Film;

static Font
load_font (gint size)
{
	g_autofree gchar *name = NULL;
	Font              font = GetFontDefault ();

	/* any sans serif of the system; without one the plain one */
	if (g_spawn_command_line_sync ("fc-match -f %{file} 'Liberation Sans'", &name, NULL, NULL, NULL) && name != NULL && FileExists (name))
		font = LoadFontEx (name, size, NULL, 0);
	SetTextureFilter (font.texture, TEXTURE_FILTER_BILINEAR);
	return font;
}

static void
write_line (Font         font,
            const gchar *text,
            gfloat       x,
            gfloat       y,
            gfloat       size,
            Color        color)
{
	DrawTextEx (font, text, (Vector2) { x, y }, size, 0.0f, color);
}

static void
draw (Film     *film,
      Scene    *scene,
      gboolean  slow,
      gboolean  cut)
{
	g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
	g_autofree gchar      *numbers = tell_all (scene);
	const Take            *take = scene->take;
	const gfloat           unit = (gfloat) film->height / 1080.0f;
	const gfloat           w = (gfloat) film->width;
	const gfloat           h = (gfloat) film->height;
	const Color            white = { 246, 243, 236, 255 };
	const Color            grey = { 206, 204, 198, 255 };

	lrg_camera3d_set_position_xyz (camera, take->eye[0], take->eye[1], take->eye[2]);
	lrg_camera3d_set_target_xyz (camera, take->target[0], take->target[1], take->target[2]);
	lrg_camera3d_set_fovy (camera, 36.0f);
	grl_window_begin_drawing (film->window);
	if (cut)
		lrg_world3d_renderer_reset_history (film->renderer);
	(void) lrg_world3d_renderer_render (film->renderer, scene->world, camera, film->whole, 0, 0);
	rlDrawRenderBatchActive ();
	grl_render_texture_begin (film->whole);
	DrawRectangle (0, (gint) (h - 196.0f * unit), (gint) w, (gint) (196.0f * unit) + 1, (Color) { 14, 15, 17, 205 });
	write_line (film->large, take->title, 32.0f * unit, h - 186.0f * unit, 40.0f * unit, white);
	if (slow)
		write_line (film->large, "again, half as fast", w - 32.0f * unit - MeasureTextEx (film->large, "again, half as fast", 40.0f * unit, 0.0f).x, h - 186.0f * unit, 40.0f * unit, white);
	write_line (film->small, numbers, 32.0f * unit, h - 136.0f * unit, 28.0f * unit, white);
	write_line (film->small, take->what, 32.0f * unit, h - 94.0f * unit, 28.0f * unit, grey);
	write_line (film->small, take->how, 32.0f * unit, h - 52.0f * unit, 28.0f * unit, grey);
	rlDrawRenderBatchActive ();
	grl_render_texture_end (film->whole);
}

static void
keep (Film *film)
{
	if (film->pipe != NULL)
	{
		g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (film->whole);
		Image                 image = LoadImageFromTexture (*(const Texture2D *) grl_texture_get_handle (texture));

		(void) fwrite (image.data, 4, (gsize) image.width * (gsize) image.height, film->pipe);
		UnloadImage (image);
	}
	grl_window_end_drawing (film->window);
	film->frames++;
}

/* The thumps of this step, from the picture that comes now. */
static void
hear (Film  *film,
      Scene *scene,
      GRand *luck)
{
	const guint at = film->frames * (RATE / 60);
	guint       i;
	guint       k;

	for (i = 0; i < scene->thumps->len; i++)
	{
		const Thump *one = &g_array_index (scene->thumps, Thump, i);
		const guint  n = (guint) (5.0 * one->lasts * RATE);
		gdouble      low = 0.0;

		if (film->sound->len < at + n)
			g_array_set_size (film->sound, at + n);
		for (k = 0; k < n; k++)
		{
			const gdouble t = (gdouble) k / RATE;
			const gdouble fade = exp (-t / (0.35 * one->lasts)) * MIN (t * 2000.0, 1.0);

			low += (g_rand_double_range (luck, -1.0, 1.0) - low) * MIN (one->pitch * 2.0 * G_PI * 3.0 / RATE, 1.0);
			g_array_index (film->sound, gfloat, at + k) += (gfloat) (0.8 * one->loud * fade * ((1.0 - one->noise) * sin (2.0 * G_PI * one->pitch * t) + 2.2 * one->noise * low));
		}
	}
	g_array_set_size (scene->thumps, 0);
}

static gboolean
write_wav (const gchar *path,
           GArray      *sound)
{
	const guint32 bytes = sound->len * 2u;
	FILE         *file = fopen (path, "wb");
	guint32       u;
	guint16       s;
	guint         i;

	if (file == NULL)
		return FALSE;
#define U32(v) u = GUINT32_TO_LE (v); fwrite (&u, 4, 1, file)
#define U16(v) s = GUINT16_TO_LE (v); fwrite (&s, 2, 1, file)
	fwrite ("RIFF", 4, 1, file);
	U32 (36u + bytes);
	fwrite ("WAVEfmt ", 8, 1, file);
	U32 (16);
	U16 (1);
	U16 (1);
	U32 (RATE);
	U32 (RATE * 2);
	U16 (2);
	U16 (16);
	fwrite ("data", 4, 1, file);
	U32 (bytes);
	for (i = 0; i < sound->len; i++)
	{
		U16 ((guint16) (gint16) (32000.0f * tanhf (g_array_index (sound, gfloat, i))));
	}
#undef U32
#undef U16
	return fclose (file) == 0;
}

static gboolean
is_chosen (const gchar *list,
           guint        number)
{
	g_auto(GStrv) parts = list != NULL ? g_strsplit (list, ",", -1) : NULL;
	guint         i;

	if (parts == NULL)
		return TRUE;
	for (i = 0; parts[i] != NULL; i++)
		if ((guint) atoi (parts[i]) == number)
			return TRUE;
	return FALSE;
}

static gint
make_film (const gchar *path,
           const gchar *list,
           gint         width,
           gint         height)
{
	g_autofree gchar  *silent = g_strconcat (path, ".pictures.mp4", NULL);
	g_autofree gchar  *heard = g_strconcat (path, ".wav", NULL);
	g_autofree gchar  *quoted = g_shell_quote (silent);
	g_autofree gchar  *command = NULL;
	g_autoptr(GRand)   luck = g_rand_new_with_seed (3);
	const gchar       *join[] = { "ffmpeg", "-loglevel", "error", "-y", "-i", silent, "-i", heard, "-c:v", "copy", "-c:a", "aac", "-b:a", "160k",
	                              "-movflags", "+faststart", path, NULL };
	gint               status = 1;
	Film               film;
	guint              i;

	memset (&film, 0, sizeof film);
	film.width = width;
	film.height = height;
	film.window = grl_window_new (320, 180, "stumble");
	if (film.window == NULL)
	{
		g_printerr ("stumble: no window\n");
		return 1;
	}
	film.whole = grl_render_texture_new (width, height);
	film.renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (film.renderer, "data/stumble");
	film.large = load_font (height * 40 / 1080);
	film.small = load_font (height * 28 / 1080);
	film.sound = g_array_new (FALSE, TRUE, sizeof (gfloat));
	command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - -vf vflip "
	                           "-c:v libx264 -preset veryfast -crf 24 -pix_fmt yuv420p %s", width, height, quoted);
	film.pipe = popen (command, "w");
	for (i = 0; i < G_N_ELEMENTS (takes); i++)
	{
		guint slow;

		for (slow = 0; is_chosen (list, i + 1) && slow <= (guint) takes[i].slowly; slow++)
		{
			g_autoptr(GError) error = NULL;
			Scene             scene;
			gboolean          first = TRUE;

			if (!open_scene (&scene, &takes[i], &error))
			{
				g_printerr ("stumble: %s\n", error->message);
				close_scene (&scene);
				continue;
			}
			/* again and slowly: from shortly before it happens, each step twice */
			while (scene.time < (slow ? MIN (takes[i].until - 0.5, takes[i].begin + 2.5) : takes[i].until))
			{
				const guint times = slow ? 2 : 1;
				guint       k;

				advance (&scene);
				if (slow && scene.time < takes[i].begin - 0.15)
					continue;
				if (first)
				{
					/* what is made at the first picture is ready at the second */
					draw (&film, &scene, slow != 0, TRUE);
					grl_window_end_drawing (film.window);
				}
				hear (&film, &scene, luck);
				for (k = 0; k < times; k++)
				{
					draw (&film, &scene, slow != 0, first);
					first = FALSE;
					keep (&film);
				}
			}
			{
				g_autofree gchar *numbers = tell_all (&scene);

				g_print ("%2u %-46s %s\n", i + 1, takes[i].title, numbers);
			}
			close_scene (&scene);
		}
	}
	if (film.pipe != NULL)
		(void) pclose (film.pipe);
	g_array_set_size (film.sound, film.frames * (RATE / 60));
	(void) write_wav (heard, film.sound);
	if (!g_spawn_sync (NULL, (gchar **) join, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &status, NULL)
	    || !g_spawn_check_wait_status (status, NULL))
		g_printerr ("stumble: the pictures are in %s and the sound in %s\n", silent, heard);
	else
	{
		(void) remove (silent);
		(void) remove (heard);
	}
	g_print ("%.1f s of film\n", film.frames / 60.0);
	g_array_unref (film.sound);
	lrg_world3d_renderer_release (film.renderer);
	g_clear_object (&film.renderer);
	g_clear_object (&film.whole);
	g_clear_object (&film.window);
	return 0;
}

static gint
print_all (const gchar *list)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (takes); i++)
	{
		g_autoptr(GError) error = NULL;
		g_autofree gchar *numbers = NULL;
		Scene             scene;

		if (!is_chosen (list, i + 1))
			continue;
		if (!open_scene (&scene, &takes[i], &error))
		{
			g_printerr ("stumble: %s\n", error->message);
			close_scene (&scene);
			return 1;
		}
		while (scene.time < takes[i].until)
			advance (&scene);
		numbers = tell_all (&scene);
		g_print ("%2u %-46s %s\n", i + 1, takes[i].title, numbers);
		close_scene (&scene);
	}
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = g_option_context_new ("- people who try to stay up");
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *film = NULL;
	g_autofree gchar         *list = NULL;
	gint                      width = 1280;
	gint                      height = 720;
	gint                      done;
	gboolean                  license = FALSE;
	const GOptionEntry        entries[] = {
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film with sound (needs ffmpeg)", "FILE" },
		{ "scene", 's', 0, G_OPTION_ARG_STRING, &list, "Only these: 1,4 (default: all)", "LIST" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "Of the film (default: 1280)", "PIXELS" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "Of the film (default: 720)", "PIXELS" },
		{ "license", 'l', 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context, "Run it from the examples directory.\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("stumble: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("stumble: %s\n", error->message);
		return 1;
	}
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	done = film != NULL ? make_film (film, list, width, height) : print_all (list);
	lrg_engine_shutdown (lrg_engine_get_default ());
	return done;
}
