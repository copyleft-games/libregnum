/* flesh.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The soft parts of people: how they come after the bones on a landing, what a ball does to a
 * belly, how a cheek lies on a pillow and a back on a floor and on a mattress, and the numbers
 * beside what is measured of people.
 *
 *   flesh                            what comes of each scene, as text
 *   flesh --film FILE.mp4            all of it as a film (needs ffmpeg)
 *   flesh --film FILE.mp4 --scene 3,4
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
	"flesh - the soft parts of people\n"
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

#define MOST_PEOPLE (2)
#define PERSON "data/wound/shirt.person.yaml"

typedef enum { DO_LAND, DO_BALL, DO_LIE, DO_CHEEK, DO_FIST, DO_NUMBERS, DO_WORDS } Deed;

typedef struct
{
	Deed         deed;
	const gchar *title;
	const gchar *what;
	const gchar *left;              /* over each of the two, nullable */
	const gchar *right;
	gfloat       lasts;             /* s of the film */
	guint        slow;              /* times as slow */
	gboolean     dots;              /* shows what is pressed */
	gfloat       eye[3];
	gfloat       target[3];
	gfloat       wide;              /* degrees */
} Take;

static const Take takes[] = {
	{ DO_LAND, "The same landing from 0.60 m, 58 kg and 110 kg", "Four times as slow. How thick the fat is follows from height and weight, by ultrasound of 2000 people.",
	  "58 kg", "110 kg", 6.0f, 4, FALSE, { 4.7f, 1.35f, 0.0f }, { 0.0f, 0.93f, 0.0f }, 34.0f },
	{ DO_LAND, "110 kg, from the side", "Belly, thighs and calves come down later than the bones and swing out. Nothing is exaggerated.",
	  NULL, NULL, 6.0f, 4, FALSE, { 0.75f, 1.05f, 2.7f }, { 0.05f, 0.98f, 0.0f }, 30.0f },
	{ DO_BALL, "A ball of 3 kg at 5 m/s into the belly", "Eight times as slow. On the left every muscle is loose, on the right all are tensed: 4.3 times as stiff.",
	  "loose", "tensed", 5.5f, 8, FALSE, { 1.6f, 1.40f, 2.3f }, { 0.12f, 1.22f, -0.05f }, 34.0f },
	{ DO_FIST, "A wooden ball is pressed 5 cm into the belly and taken away", "The dent has the shape of what presses it, comes out beside it, and is gone again.",
	  NULL, NULL, 8.0f, 1, FALSE, { 1.25f, 1.32f, 0.95f }, { 0.08f, 1.10f, 0.0f }, 30.0f },
	{ DO_CHEEK, "A cheek on a pillow of down", "The pillow gives, and the cheek is pressed flat where it lies.",
	  NULL, NULL, 8.0f, 1, FALSE, { 0.95f, 0.47f, 1.50f }, { 0.02f, 0.43f, 1.58f }, 24.0f },
	{ DO_LIE, "Limp, onto a floor and onto a mattress", "The dots are columns of flesh that something presses: the redder, the flatter.",
	  "concrete", "springs and foam", 7.0f, 1, TRUE, { 0.95f, 1.75f, 3.5f }, { 0.90f, 0.12f, 0.05f }, 30.0f },
	{ DO_NUMBERS, "The numbers beside those of people", NULL, NULL, NULL, 12.0f, 1, FALSE, { 3.6f, 1.25f, 0.0f }, { 0.0f, 0.95f, 0.0f }, 34.0f },
	{ DO_WORDS, "What is what", NULL, NULL, NULL, 12.0f, 1, FALSE, { 3.6f, 1.25f, 0.0f }, { 0.0f, 0.95f, 0.0f }, 34.0f }
};

typedef struct
{
	LrgEntity3D        *entity;
	LrgPersonComponent *person;
	LrgLivingComponent *living;     /* nullable */
	LrgFleshComponent  *flesh;
	gfloat              most;       /* share that was pressed at most */
	gfloat              far;        /* m the belly or a thigh was from its place at most */
} Person;

typedef struct
{
	LrgWorld3D  *world;
	LrgLevel    *level;
	const Take  *take;
	Person       who[MOST_PEOPLE];
	guint        n;
	GPtrArray   *things;            /* LrgEntity3D */
	LrgEntity3D *moves;             /* what a scene moves by itself */
	gdouble      time;              /* s in the scene */
	gboolean     begun;
} Scene;

/* ==========================================================================
 * The scenes
 * ========================================================================== */

static void
add_person (Scene       *scene,
            const gfloat *at,
            const gfloat *turn,
            gfloat        mass,
            gfloat        tension,
            gboolean      lives)
{
	Person *who = &scene->who[scene->n++];

	who->entity = lrg_entity3d_new ();
	who->person = lrg_person_component_new (PERSON);
	who->flesh = lrg_flesh_component_new ();
	g_object_set (who->person, "wait", TRUE, "body-mass", mass, "middle-distance", 100.0f, "far-distance", 200.0f, NULL);
	g_object_set (who->flesh, "female", 0.0f, "swell", 1.0f, "tension", tension, NULL);
	lrg_entity3d_set_position (who->entity, at);
	if (turn != NULL)
		lrg_entity3d_set_rotation (who->entity, turn);
	lrg_entity3d_add_component (who->entity, LRG_COMPONENT (who->person));
	if (lives)
	{
		who->living = lrg_living_component_new ();
		g_object_set (who->living, "female", 0.0f, "rises", FALSE, NULL);
		lrg_entity3d_add_component (who->entity, LRG_COMPONENT (who->living));
	}
	lrg_entity3d_add_component (who->entity, LRG_COMPONENT (who->flesh));
	lrg_world3d_add_entity (scene->world, who->entity);
}

static LrgEntity3D *
add_thing (Scene        *scene,
           LrgComponent *seen,
           gfloat        x,
           gfloat        y,
           gfloat        z)
{
	LrgEntity3D *thing = lrg_entity3d_new ();

	lrg_entity3d_set_position_xyz (thing, x, y, z);
	if (seen != NULL)
		lrg_entity3d_add_component (thing, seen);
	g_ptr_array_add (scene->things, thing);
	return thing;
}

static LrgEntity3D *
add_ball (Scene               *scene,
          gfloat               x,
          gfloat               y,
          gfloat               z,
          gfloat               radius,
          gfloat               mass,
          LrgDynamicsBodyKind  kind,
          const gfloat        *color)
{
	g_autoptr(LrgRigidBodyComponent)    body = lrg_rigid_body_component_new (kind);
	g_autoptr(LrgColliderComponent3D)   hull = lrg_collider_component3d_new_sphere (radius);
	g_autoptr(LrgMeshRendererComponent) seen = color != NULL ? lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_UV_SPHERE) : NULL;
	LrgEntity3D                        *ball;

	if (seen != NULL)
	{
		g_object_set (seen, "radius", radius, NULL);
		lrg_mesh_renderer_component_set_color (seen, color[0], color[1], color[2], 1.0f);
	}
	ball = add_thing (scene, (LrgComponent *) seen, x, y, z);
	g_object_set (body, "mass", mass, NULL);
	lrg_entity3d_add_component (ball, LRG_COMPONENT (hull));
	lrg_entity3d_add_component (ball, LRG_COMPONENT (body));
	return ball;
}

/* a slab that holds a cushion, or somebody up */
static void
add_slab (Scene  *scene,
          gfloat  x,
          gfloat  y,
          gfloat  z,
          gfloat  wide,
          gfloat  high,
          gfloat  deep)
{
	g_autoptr(LrgRigidBodyComponent)    body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_STATIC);
	g_autoptr(LrgColliderComponent3D)   hull = lrg_collider_component3d_new_box (0.5f * wide, 0.5f * high, 0.5f * deep);
	g_autoptr(LrgMeshRendererComponent) seen = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	LrgEntity3D                        *slab;

	g_object_set (seen, "size-x", wide, "size-y", high, "size-z", deep, NULL);
	lrg_mesh_renderer_component_set_color (seen, 0.35f, 0.24f, 0.15f, 1.0f);
	slab = add_thing (scene, LRG_COMPONENT (seen), x, y, z);
	lrg_entity3d_add_component (slab, LRG_COMPONENT (hull));
	lrg_entity3d_add_component (slab, LRG_COMPONENT (body));
	lrg_world3d_add_entity (scene->world, slab);
}

static LrgCushionComponent *
add_cushion (Scene  *scene,
             gfloat  x,
             gfloat  y,
             gfloat  z)
{
	g_autoptr(LrgMeshRendererComponent) seen = lrg_mesh_renderer_component_new ();
	g_autoptr(LrgCushionComponent)      cushion = lrg_cushion_component_new ();
	LrgEntity3D                        *thing;

	lrg_mesh_renderer_component_set_color (seen, 0.50f, 0.55f, 0.64f, 1.0f);
	g_object_set (cushion, "sounds", FALSE, NULL);
	thing = add_thing (scene, LRG_COMPONENT (seen), x, y, z);
	lrg_entity3d_add_component (thing, LRG_COMPONENT (cushion));
	return cushion;
}

#define CHEEK_HIGH (0.47f)

static gboolean
open_scene (Scene       *scene,
            const Take  *take,
            GError     **error)
{
	static const gfloat leather[3] = { 0.55f, 0.20f, 0.12f }, wood[3] = { 0.55f, 0.38f, 0.20f };
	guint i;

	memset (scene, 0, sizeof *scene);
	scene->take = take;
	scene->world = lrg_world3d_new ();
	scene->things = g_ptr_array_new_with_free_func (g_object_unref);
	scene->level = lrg_level_load_world3d ("data/flesh/hall.rlevel", scene->world, error);
	if (scene->level == NULL)
		return FALSE;
	switch (take->deed)
	{
	case DO_LAND:
		for (i = take->left != NULL ? 0 : 1; i < 2; i++)
		{
			const gfloat at[3] = { 0.0f, 0.60f, take->left == NULL ? 0.0f : i == 0 ? 0.55f : -0.55f };

			add_person (scene, at, NULL, i == 0 ? 58.0f : 110.0f, -1.0f, TRUE);
		}
		break;
	case DO_BALL:
		for (i = 0; i < 2; i++)
		{
			const gfloat at[3] = { 0.0f, 0.0f, i == 0 ? 0.55f : -0.55f };

			add_person (scene, at, NULL, 90.0f, i == 0 ? 0.0f : 1.0f, TRUE);
		}
		break;
	case DO_FIST:
	{
		const gfloat at[3] = { 0.0f, 0.0f, 0.0f };

		add_person (scene, at, NULL, 95.0f, 0.0f, FALSE);
		scene->moves = add_ball (scene, 0.6f, 1.11f, 0.0f, 0.06f, 1.0f, LRG_DYNAMICS_BODY_KINEMATIC, wood);
		lrg_world3d_add_entity (scene->world, scene->moves);
		break;
	}
	case DO_CHEEK:
	{
		/* on the right side: the head at +z, the face to +x and turned down by 38 degrees */
		const gfloat         at[3] = { 0.0f, CHEEK_HIGH + 0.14f, 0.0f }, turn[4] = { 0.6675f, -0.2331f, -0.2331f, 0.6675f };
		LrgCushionComponent *pillow = add_cushion (scene, 0.0f, 0.32f, 1.66f);

		add_person (scene, at, turn, 90.0f, 0.0f, FALSE);
		g_object_set (pillow, "filling", "down", "mass", 0.55f, "size-x", 0.62f, "size-y", 0.17f, "size-z", 0.46f, "shape", "pillow", "cell", 0.035f, NULL);
		add_slab (scene, 0.0f, 0.11f, 1.70f, 0.8f, 0.22f, 0.6f);
		lrg_world3d_add_entity (scene->world, g_ptr_array_index (scene->things, 0));
		/* the skull, which the pillow feels; the cheek is outside of it */
		scene->moves = add_ball (scene, 0.0f, 0.0f, 1.62f, 0.069f, 5.0f, LRG_DYNAMICS_BODY_KINEMATIC, NULL);
		(void) lrg_entity3d_set_parent (scene->moves, scene->who[0].entity, FALSE);
		lrg_entity3d_set_position_xyz (scene->moves, -0.002f, 1.625f, 0.0f);
		break;
	}
	case DO_LIE:
		for (i = 0; i < 2; i++)
		{
			const gfloat at[3] = { 0.0f, i == 0 ? 0.35f : 0.55f, i == 0 ? 0.75f : -0.75f };
			const gfloat turn[4] = { 0.0f, 0.0f, -sqrtf (0.5f), sqrtf (0.5f) };

			add_person (scene, at, turn, 90.0f, -1.0f, TRUE);
		}
		{
			LrgCushionComponent *bed = add_cushion (scene, 0.9f, 0.16f, -0.75f);

			g_object_set (bed, "shape", "box", "layers", "springs 0.13, seat-foam 0.04, wool-filling", "size-x", 2.0f, "size-y", 0.2f, "size-z", 1.0f, "held", "bottom", NULL);
			add_slab (scene, 0.9f, 0.03f, -0.75f, 2.04f, 0.06f, 1.04f);
			lrg_world3d_add_entity (scene->world, g_ptr_array_index (scene->things, 0));
		}
		break;
	case DO_NUMBERS:
	case DO_WORDS:
	default:
		break;
	}
	(void) leather;
	lrg_world3d_step (scene->world, 1.0f / 60.0f);
	g_object_set (scene->world, "fixed-step", 1.0f / (60.0f * (gfloat) take->slow), NULL);
	lrg_dynamics_world_set_step_limits (lrg_world3d_get_physics (scene->world), 1.0f / (60.0f * (gfloat) take->slow), 8, NULL);
	return TRUE;
}

static void
close_scene (Scene *scene)
{
	guint i;

	for (i = 0; i < MOST_PEOPLE; i++)
	{
		g_clear_object (&scene->who[i].flesh);
		g_clear_object (&scene->who[i].living);
		g_clear_object (&scene->who[i].person);
		g_clear_object (&scene->who[i].entity);
	}
	g_clear_pointer (&scene->things, g_ptr_array_unref);
	g_clear_object (&scene->level);
	g_clear_object (&scene->world);
}

static gdouble
ease (gdouble x)
{
	x = CLAMP (x, 0.0, 1.0);
	return x * x * (3.0 - 2.0 * x);
}

static void
begin (Scene *scene)
{
	static const gfloat leather[3] = { 0.55f, 0.20f, 0.12f };
	guint i;

	scene->begun = TRUE;
	for (i = 0; i < scene->n; i++)
	{
		Person *who = &scene->who[i];

		if (scene->take->deed == DO_LAND || scene->take->deed == DO_LIE)
			(void) lrg_living_component_wake (who->living);
		if (scene->take->deed == DO_LIE && lrg_living_component_get_body (who->living) != NULL)
			g_object_set (lrg_living_component_get_body (who->living), "awake", FALSE, NULL);
		if (scene->take->deed == DO_BALL)
		{
			LrgEntity3D  *ball = add_ball (scene, 0.55f, 1.13f, i == 0 ? 0.55f : -0.55f, 0.11f, 3.0f, LRG_DYNAMICS_BODY_DYNAMIC, leather);
			const gfloat  fast[3] = { -5.0f, 0.3f, 0.0f };

			lrg_world3d_add_entity (scene->world, ball);
			lrg_rigid_body_component_set_linear_velocity (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (ball, LRG_TYPE_RIGID_BODY_COMPONENT)), fast);
		}
	}
}

/* one picture later */
static void
advance (Scene *scene)
{
	const gfloat dt = 1.0f / (60.0f * (gfloat) scene->take->slow);
	guint        i, k;

	if (!scene->begun && scene->time >= (scene->take->deed == DO_LIE ? 0.3 : 0.05))
		begin (scene);
	if (scene->take->deed == DO_FIST)
	{
		const gdouble in = ease ((scene->time - 0.5) / 2.0) - ease ((scene->time - 4.5) / 0.5);

		lrg_entity3d_set_position_xyz (scene->moves, (gfloat) (0.27 - 0.12 * in), 1.11f, 0.0f);
	}
	if (scene->take->deed == DO_CHEEK)
	{
		const gdouble in = ease ((scene->time - 0.6) / 1.6) - ease ((scene->time - 5.6) / 1.2);

		lrg_entity3d_set_position_xyz (scene->who[0].entity, 0.0f, (gfloat) (CHEEK_HIGH + 0.14 - 0.14 * in), 0.0f);
	}
	lrg_world3d_step (scene->world, dt);
	scene->time += dt;
	for (i = 0; i < scene->n; i++)
	{
		Person   *who = &scene->who[i];
		LrgFlesh *flesh = lrg_flesh_component_get_flesh (who->flesh);

		for (k = 0; flesh != NULL && scene->begun && k < lrg_flesh_get_n_pads (flesh); k++)
		{
			LrgFleshPad pad;

			lrg_flesh_get_pad (flesh, k, &pad);
			if (pad.touches)
				who->most = MAX (who->most, pad.pressed);
			else
				who->far = MAX (who->far, sqrtf (pad.moved[0] * pad.moved[0] + pad.moved[1] * pad.moved[1] + pad.moved[2] * pad.moved[2]));
		}
	}
}

/* the numbers of the run */
static gchar *
tell (const Scene *scene)
{
	GString *text = g_string_new (NULL);
	guint    i;

	for (i = 0; scene->begun && i < scene->n; i++)
	{
		const Person *who = &scene->who[i];
		LrgFlesh     *flesh = lrg_flesh_component_get_flesh (who->flesh);
		LrgFleshPad   pad;
		guint         k, touching = 0;

		if (flesh == NULL)
			continue;
		for (k = 0; k < lrg_flesh_get_n_pads (flesh); k++)
			if (lrg_flesh_get_pad (flesh, k, &pad) && pad.touches)
				touching++;
		lrg_flesh_get_pad (flesh, 12, &pad);
		if (i > 0)
			g_string_append (text, "     |     ");
		switch (scene->take->deed)
		{
		case DO_LAND:
			g_string_append_printf (text, "belly: %.0f mm of fat, at most %.0f mm behind its bones", 1000.0f * pad.fat, 1000.0f * who->far);
			break;
		case DO_BALL:
		case DO_FIST:
			g_string_append_printf (text, "pressed by at most %.0f %% of its thickness", 100.0f * who->most);
			break;
		default:
			g_string_append_printf (text, "at most %.0f %% pressed, now %u columns touch", 100.0f * who->most, touching);
			break;
		}
	}
	return g_string_free (text, FALSE);
}

/* ==========================================================================
 * Pictures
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

/* where a place of the world is in the picture */
static gboolean
to_picture (const Film   *film,
            const Take   *take,
            const gfloat *at,
            Vector2      *out)
{
	const Vector3 eye = { take->eye[0], take->eye[1], take->eye[2] };
	gfloat        f[3], r[3], u[3], d[3], l, depth, scale;
	guint         k;

	for (k = 0; k < 3; k++)
		f[k] = take->target[k] - take->eye[k];
	l = sqrtf (f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
	for (k = 0; k < 3; k++)
		f[k] /= l;
	/* across it and level */
	l = sqrtf (f[0] * f[0] + f[2] * f[2]);
	r[0] = -f[2] / l;
	r[1] = 0.0f;
	r[2] = f[0] / l;
	u[0] = r[1] * f[2] - r[2] * f[1];
	u[1] = r[2] * f[0] - r[0] * f[2];
	u[2] = r[0] * f[1] - r[1] * f[0];
	d[0] = at[0] - eye.x;
	d[1] = at[1] - eye.y;
	d[2] = at[2] - eye.z;
	depth = d[0] * f[0] + d[1] * f[1] + d[2] * f[2];
	if (depth < 0.05f)
		return FALSE;
	scale = 0.5f * (gfloat) film->height / tanf (0.5f * take->wide * (gfloat) G_PI / 180.0f) / depth;
	out->x = 0.5f * (gfloat) film->width + scale * (d[0] * r[0] + d[1] * r[1] + d[2] * r[2]);
	out->y = 0.5f * (gfloat) film->height - scale * (d[0] * u[0] + d[1] * u[1] + d[2] * u[2]);
	return TRUE;
}

static void
draw_dots (Film        *film,
           const Scene *scene)
{
	guint i, k;

	for (i = 0; i < scene->n; i++)
	{
		LrgFlesh *flesh = lrg_flesh_component_get_flesh (scene->who[i].flesh);

		for (k = 0; flesh != NULL && k < lrg_flesh_get_n_pads (flesh); k++)
		{
			LrgFleshPad pad;
			gfloat      at[3];
			Vector2     p;

			lrg_flesh_get_pad (flesh, k, &pad);
			if (!pad.touches || !lrg_flesh_get_pad_position (flesh, k, at) || !to_picture (film, scene->take, at, &p))
				continue;
			DrawCircleV (p, (4.0f + 8.0f * pad.pressed) * (gfloat) film->height / 1080.0f * 1.5f,
			             (Color) { 255, (guchar) (225.0f * (1.0f - MIN (1.25f * pad.pressed, 1.0f))), 40, 215 });
		}
	}
}

typedef struct
{
	const gchar *what;
	const gchar *here;
	const gchar *people;
	const gchar *verdict;
} Row;

/* from tests/test-flesh.c; docs/modules/air/physics.org has all of them */
static const Row rows[] = {
	{ "", "here", "people", "" },
	{ "a relaxed thigh swings after a tap", "14.7 Hz", "12.6 Hz", "agrees" },
	{ "a tensed thigh", "25.7 Hz", "16.4 Hz", "off" },
	{ "a calf after the heel strikes", "8.6 Hz", "10.5 Hz", "agrees" },
	{ "and its swing dies away with", "39 1/s", "61 1/s", "off" },
	{ "a seat, sitting upright, loses", "66 %", "64 %", "agrees" },
	{ "a seat under 21 kg loses", "65 %", "47 %", "off" },
	{ "a belly goes up and down with", "3.6 Hz", "4 to 6 Hz", "off" },
	{ "and in a jump by", "106 mm", "87 mm", "agrees" },
	{ "the side of a hip, 26 mm deep, bears", "3700 N", "1000 N", "off" },
	{ "landing from 0.30 m, with flesh", "33.1 N/kg", "26.4 N/kg", "off" },
	{ "landing from 0.60 m, with flesh", "42.2 N/kg", "34.1 N/kg", "agrees" }
};

static const gchar *const words[] = {
	"Measured, and put in: how thick fat is by weight and height; how stiff fat and muscle are, loose and tensed;",
	"      how much harder they get when pressed; how fast a calf in running comes to rest.",
	"Worked out from that: how fast each part swings, how far it lags, waves, dents, what a floor gets to bear.",
	"      The weight of flesh is a part of the body's and is never added to it.",
	"Guessed: how thick the wall of the belly is; bowels as firm as liver, and firmer behind a tensed wall;",
	"      fat of calves, seat, cheeks and of men's hips and arms; how tense muscles are in somebody who just stands.",
	"Left out: skin as a layer of its own; one's own arm on one's own belly; flesh at the front of the chest and pelvis.",
	"Off: tensed muscles swing too fast, a hip is too hard in a fast blow, a belly too slow.",
	"      On a cushion bones sink in as without flesh; there the flesh is pressed for its looks.",
	"      Flesh does not soften landings on the feet: they are 5 % harder with it."
};

static void
draw_page (Film       *film,
           const Take *take)
{
	const gfloat unit = (gfloat) film->height / 1080.0f;
	const Color  white = { 246, 243, 236, 255 }, grey = { 206, 204, 198, 255 }, amber = { 255, 190, 90, 255 }, green = { 150, 220, 150, 255 };
	guint        i;

	DrawRectangle (0, 0, film->width, film->height, (Color) { 14, 15, 17, 255 });
	write_line (film->large, take->title, 80.0f * unit, 70.0f * unit, 56.0f * unit, white);
	if (take->deed == DO_NUMBERS)
	{
		for (i = 0; i < G_N_ELEMENTS (rows); i++)
		{
			const gfloat y = (160.0f + 64.0f * (gfloat) i) * unit;

			write_line (film->small, rows[i].what, 80.0f * unit, y, 38.0f * unit, white);
			write_line (film->small, rows[i].here, 960.0f * unit, y, 38.0f * unit, i == 0 ? grey : white);
			write_line (film->small, rows[i].people, 1270.0f * unit, y, 38.0f * unit, i == 0 ? grey : white);
			write_line (film->small, rows[i].verdict, 1590.0f * unit, y, 38.0f * unit, g_str_equal (rows[i].verdict, "off") ? amber : green);
		}
		write_line (film->small, "How far off each may be was written down before the first of them was worked out.", 80.0f * unit, 970.0f * unit, 34.0f * unit, grey);
	}
	else
		for (i = 0; i < G_N_ELEMENTS (words); i++)
			write_line (film->small, words[i], 80.0f * unit, (180.0f + 78.0f * (gfloat) i) * unit, 34.0f * unit, words[i][0] == ' ' ? grey : white);
}

static void
draw (Film     *film,
      Scene    *scene,
      gboolean  cut)
{
	g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
	g_autofree gchar      *numbers = tell (scene);
	const Take            *take = scene->take;
	const gfloat           unit = (gfloat) film->height / 1080.0f;
	const gfloat           h = (gfloat) film->height;
	const Color            white = { 246, 243, 236, 255 };
	const Color            grey = { 206, 204, 198, 255 };
	guint                  i;

	lrg_camera3d_set_position_xyz (camera, take->eye[0], take->eye[1], take->eye[2]);
	lrg_camera3d_set_target_xyz (camera, take->target[0], take->target[1], take->target[2]);
	lrg_camera3d_set_fovy (camera, take->wide);
	grl_window_begin_drawing (film->window);
	if (take->deed != DO_NUMBERS && take->deed != DO_WORDS)
	{
		if (cut)
			lrg_world3d_renderer_reset_history (film->renderer);
		(void) lrg_world3d_renderer_render (film->renderer, scene->world, camera, film->whole, 0, 0);
	}
	rlDrawRenderBatchActive ();
	grl_render_texture_begin (film->whole);
	if (take->deed == DO_NUMBERS || take->deed == DO_WORDS)
		draw_page (film, take);
	else
	{
		if (take->dots)
			draw_dots (film, scene);
		for (i = 0; i < scene->n; i++)
		{
			const gchar *name = i == 0 ? take->left : take->right;
			gfloat       head[3];
			Vector2      p;

			if (name == NULL || !lrg_person_component_get_bone_position (scene->who[i].person, "head", head))
				continue;
			head[1] = 1.86f;
			if (take->deed == DO_LIE)
			{
				head[0] = -0.45f;
				head[1] = i == 0 ? 0.15f : 0.30f;
				head[2] = i == 0 ? 0.75f : -0.75f;
			}
			if (take->deed == DO_LAND)
				head[1] = 1.0f, head[0] = 0.0f;
			if (to_picture (film, take, head, &p))
				write_line (film->large, name, p.x - (take->deed == DO_LAND ? 0.27f * h : 0.5f * MeasureTextEx (film->large, name, 40.0f * unit, 0.0f).x), p.y, 40.0f * unit, white);
		}
		DrawRectangle (0, (gint) (h - 150.0f * unit), film->width, (gint) (150.0f * unit) + 1, (Color) { 14, 15, 17, 205 });
		write_line (film->large, take->title, 32.0f * unit, h - 142.0f * unit, 40.0f * unit, white);
		write_line (film->small, take->what, 32.0f * unit, h - 92.0f * unit, 28.0f * unit, grey);
		write_line (film->small, numbers, 32.0f * unit, h - 50.0f * unit, 28.0f * unit, white);
	}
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
	g_autofree gchar *quoted = g_shell_quote (path);
	g_autofree gchar *command = NULL;
	Film              film;
	guint             i;

	memset (&film, 0, sizeof film);
	film.width = width;
	film.height = height;
	film.window = grl_window_new (320, 180, "flesh");
	if (film.window == NULL)
	{
		g_printerr ("flesh: no window\n");
		return 1;
	}
	film.whole = grl_render_texture_new (width, height);
	film.renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (film.renderer, "data/flesh");
	film.large = load_font (height * 56 / 1080);
	film.small = load_font (height * 38 / 1080);
	command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - -vf vflip "
	                           "-c:v libx264 -preset veryfast -crf 22 -pix_fmt yuv420p -movflags +faststart %s", width, height, quoted);
	film.pipe = popen (command, "w");
	for (i = 0; i < G_N_ELEMENTS (takes); i++)
	{
		g_autoptr(GError) error = NULL;
		g_autofree gchar *numbers = NULL;
		Scene             scene;
		guint             n;

		if (!is_chosen (list, i + 1))
			continue;
		if (!open_scene (&scene, &takes[i], &error))
		{
			g_printerr ("flesh: %s\n", error->message);
			close_scene (&scene);
			continue;
		}
		for (n = 0; n < (guint) (60.0f * takes[i].lasts); n++)
		{
			advance (&scene);
			if (n == 0)
			{
				/* what is made at the first picture is ready at the second */
				draw (&film, &scene, TRUE);
				grl_window_end_drawing (film.window);
			}
			draw (&film, &scene, n == 0);
			keep (&film);
		}
		numbers = tell (&scene);
		g_print ("%2u %-60s %s\n", i + 1, takes[i].title, numbers);
		close_scene (&scene);
	}
	if (film.pipe != NULL)
		(void) pclose (film.pipe);
	g_print ("%.1f s of film\n", film.frames / 60.0);
	lrg_world3d_renderer_release (film.renderer);
	g_clear_object (&film.renderer);
	g_clear_object (&film.whole);
	g_clear_object (&film.window);
	return 0;
}

static gint
print_all (const gchar *list)
{
	guint i, n;

	for (i = 0; i < G_N_ELEMENTS (takes); i++)
	{
		g_autoptr(GError) error = NULL;
		g_autofree gchar *numbers = NULL;
		Scene             scene;

		if (!is_chosen (list, i + 1) || takes[i].deed == DO_NUMBERS || takes[i].deed == DO_WORDS)
			continue;
		if (!open_scene (&scene, &takes[i], &error))
		{
			g_printerr ("flesh: %s\n", error->message);
			close_scene (&scene);
			return 1;
		}
		for (n = 0; n < (guint) (60.0f * takes[i].lasts); n++)
			advance (&scene);
		numbers = tell (&scene);
		g_print ("%2u %-60s %s\n", i + 1, takes[i].title, numbers);
		close_scene (&scene);
	}
	for (i = 1; i < G_N_ELEMENTS (rows); i++)
		g_print ("   %-40s %10s, people %10s: %s\n", rows[i].what, rows[i].here, rows[i].people, rows[i].verdict);
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = g_option_context_new ("- the soft parts of people");
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *film = NULL;
	g_autofree gchar         *list = NULL;
	gint                      width = 1280;
	gint                      height = 720;
	gint                      done;
	gboolean                  license = FALSE;
	const GOptionEntry        entries[] = {
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film (needs ffmpeg)", "FILE" },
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
		g_printerr ("flesh: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("flesh: %s\n", error->message);
		return 1;
	}
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	done = film != NULL ? make_film (film, list, width, height) : print_all (list);
	lrg_engine_shutdown (lrg_engine_get_default ());
	return done;
}
