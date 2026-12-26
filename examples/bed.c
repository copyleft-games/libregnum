/* bed.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A bed.  Somebody comes in, catches a foot on a stool, tries to stay up, and falls on the
 * bed: the mattress gives and pushes back, the pillow dents, the blanket folds, long hair
 * falls over it all; and gets up again by way of the edge of the bed.  One take, then the
 * fall once more, slower and from the other side.
 *
 *   bed                              what happens, as text
 *   bed --mattress foam              the same on one of foam
 *   bed --film FILE.mp4              as a film with sound (needs ffmpeg)
 *   bed --film FILE.mp4 --scene 2    only the second take
 *
 * What comes of it hangs on every number in here, as a fall does: another speed is another
 * fall.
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
	"bed - somebody falls on a bed and gets up again\n"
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

#define STEP (1.0f / 60.0f)
#define WALKS_Z (-0.45f)

typedef struct
{
	const gchar *name;
	const gchar *layers;
	const gchar *said;
} Mattress;

static const Mattress mattresses[] = {
	{ "springs", "springs 0.13, seat-foam 0.04, wool-filling", "pocket springs, foam and wool" },
	{ "foam", "seat-foam 0.14, memory-foam", "seat foam under memory foam" }
};

typedef struct
{
	LrgWorld3D          *world;
	LrgLevel            *level;
	const Mattress      *mattress;
	LrgEntity3D         *kim;
	LrgPersonComponent  *person;
	LrgLivingComponent  *living;
	LrgFleshComponent   *flesh;
	LrgCushionComponent *bed;
	LrgCushionComponent *pillow;
	GPtrArray           *things;        /* LrgEntity3D */

	gdouble              time;          /* s since the film begins */
	gdouble              x;             /* m, of who walks */
	gdouble              speed;
	gboolean             tripped;
	LrgLivingState       state;
	gdouble              since;
	guint                holds;         /* a bit a hand */
	gdouble              most_grip;
	gdouble              deepest;       /* m the mattress was pressed at most */
	gdouble              pillow_flat;
	gdouble              stood_at;
	LrgGroomMotion      *hair;          /* not owned; nullable */
	LrgPhysicsShape     *under[2];      /* mattress and pillow, for the hair */
	guint                lies_on[2];
	gboolean             talks;
	FILE                *trace;
} Stage;

static LrgEntity3D *
add_thing (Stage        *stage,
           LrgComponent *seen,
           gfloat        x,
           gfloat        y,
           gfloat        z)
{
	LrgEntity3D *thing = lrg_entity3d_new ();

	lrg_entity3d_set_position_xyz (thing, x, y, z);
	if (seen != NULL)
		lrg_entity3d_add_component (thing, seen);
	g_ptr_array_add (stage->things, thing);
	return thing;
}

static LrgCushionComponent *
add_cushion (Stage       *stage,
             const gfloat *color,
             gfloat       x,
             gfloat       y,
             gfloat       z)
{
	g_autoptr(LrgMeshRendererComponent) seen = lrg_mesh_renderer_component_new ();
	g_autoptr(LrgCushionComponent)      cushion = lrg_cushion_component_new ();
	g_autoptr(LrgMaterial)              cloth = lrg_material_new ();
	LrgEntity3D                        *thing;

	lrg_material_set_base_color (cloth, color[0], color[1], color[2], 1.0f);
	lrg_material_set_roughness (cloth, 0.93f);
	lrg_material_set_metallic (cloth, 0.0f);
	lrg_mesh_renderer_component_set_material (seen, G_OBJECT (cloth));
	thing = add_thing (stage, LRG_COMPONENT (seen), x, y, z);
	lrg_entity3d_add_component (thing, LRG_COMPONENT (cushion));
	return cushion;
}

static gboolean
open_stage (Stage           *stage,
            const Mattress  *mattress,
            GError         **error)
{
	static const gfloat linen[3] = { 0.50f, 0.49f, 0.46f }, blue[3] = { 0.36f, 0.42f, 0.50f };

	memset (stage, 0, sizeof *stage);
	stage->mattress = mattress;
	stage->world = lrg_world3d_new ();
	stage->things = g_ptr_array_new_with_free_func (g_object_unref);
	stage->level = lrg_level_load_world3d (g_getenv ("BED_ROOM") ? g_getenv ("BED_ROOM") : "data/bed/room.rlevel", stage->world, error);
	if (stage->level == NULL)
		return FALSE;
	lrg_world3d_set_fixed_step (stage->world, STEP);
	lrg_dynamics_world_set_step_limits (lrg_world3d_get_physics (stage->world), STEP, 8, NULL);
	if (g_getenv ("BED_R")) lrg_soft_world_set_quality (lrg_soft_world_get_for_level (stage->world), atoi (g_getenv ("BED_R")), atoi (strchr (g_getenv ("BED_R"), ',') + 1));
	{ guint a, b; lrg_soft_world_get_quality (lrg_soft_world_get_for_level (stage->world), &a, &b); g_print ("quality %u %u\n", a, b); }
	stage->bed = add_cushion (stage, linen, 0.72f, 0.352f, 0.0f);
	g_object_set (stage->bed, "shape", "box", "layers", mattress->layers, "size-x", 1.38f, "size-y", 0.2f, "size-z", 1.98f, "held", "bottom", NULL);
	lrg_world3d_add_entity (stage->world, g_ptr_array_index (stage->things, 0));
	stage->pillow = add_cushion (stage, blue, 0.80f, 0.54f, -0.68f);
	g_object_set (stage->pillow, "filling", "down", "mass", 0.70f, "size-x", 0.74f, "size-y", 0.17f, "size-z", 0.48f, "shape", "pillow", NULL);
	lrg_world3d_add_entity (stage->world, g_ptr_array_index (stage->things, 1));
	{
		g_autoptr(LrgClothComponent) cloth = lrg_cloth_component_new ();
		LrgEntity3D                 *blanket = add_thing (stage, NULL, -0.02f, 0.62f, -0.18f);
		const gfloat                 flat[4] = { -0.70710678f, 0.0f, 0.0f, 0.70710678f };

		lrg_entity3d_set_rotation (blanket, flat);
		lrg_cloth_component_set_grid (cloth, 25, 21, 1.45f, 1.20f);
		lrg_cloth_component_set_pin_edges (cloth, 0);
		g_object_set (cloth, "density", 0.45f, "friction", 0.7f, "thickness", 0.03f, "color-r", 0.36f, "color-g", 0.11f, "color-b", 0.09f, NULL);
		lrg_entity3d_add_component (blanket, LRG_COMPONENT (cloth));
		lrg_world3d_add_entity (stage->world, blanket);
	}
	stage->x = -2.75;
	stage->speed = 1.5;
	stage->kim = lrg_entity3d_new ();
	stage->person = lrg_person_component_new ("data/bed/kim.person.yaml");
	stage->living = lrg_living_component_new ();
	stage->flesh = lrg_flesh_component_new ();
	g_object_set (stage->person, "wait", TRUE, "body-mass", 72.0f, "middle-distance", 100.0f, "far-distance", 200.0f, NULL);
	g_object_set (stage->living, "female", 0.5f, NULL);
	g_object_set (stage->flesh, "female", 0.5f, NULL);
	lrg_entity3d_set_position_xyz (stage->kim, (gfloat) stage->x, 0.0f, WALKS_Z);
	lrg_entity3d_add_component (stage->kim, LRG_COMPONENT (stage->person));
	lrg_entity3d_add_component (stage->kim, LRG_COMPONENT (stage->living));
	lrg_entity3d_add_component (stage->kim, LRG_COMPONENT (stage->flesh));
	lrg_world3d_add_entity (stage->world, stage->kim);
	return TRUE;
}

static void
close_stage (Stage *stage)
{
	g_clear_object (&stage->under[0]);
	g_clear_object (&stage->under[1]);
	g_clear_object (&stage->flesh);
	g_clear_object (&stage->living);
	g_clear_object (&stage->person);
	g_clear_object (&stage->kim);
	g_clear_pointer (&stage->things, g_ptr_array_unref);
	g_clear_object (&stage->level);
	g_clear_object (&stage->world);
}

G_GNUC_PRINTF (2, 3)
static void
tell (Stage       *stage,
      const gchar *format,
      ...)
{
	va_list            args;
	g_autofree gchar  *text = NULL;

	if (!stage->talks)
		return;
	va_start (args, format);
	text = g_strdup_vprintf (format, args);
	va_end (args);
	g_print ("%6.2f s  %s\n", stage->time, text);
}

/* m the highest place of a cushion within @reach of (@x, @z) is over the floor */
static gdouble
top_at (LrgCushionComponent *cushion,
        gdouble              x,
        gdouble              z,
        gdouble              reach)
{
	LrgSoftBody  *body = lrg_cushion_component_get_body (cushion);
	const gfloat *points;
	gdouble       best = 0.0;
	guint         n, i;

	if (body == NULL)
		return 0.0;
	points = lrg_soft_thing_get_points (LRG_SOFT_THING (body), &n);
	for (i = 0; i + 2 < n; i += 3)
		if (hypot (points[i] - x, points[i + 2] - z) < reach)
			best = MAX (best, points[i + 1]);
	return best;
}

/* Hair has a solver of its own, which knows nothing of the level: it gets a box each for mattress and
 * pillow, as high as they are under the head just now. */
static void
lay_hair (Stage *stage)
{
	gfloat head[3], m[16] = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };
	guint  i;

	if (stage->hair == NULL)
	{
		g_autoptr(GPtrArray) children = lrg_entity3d_get_children (stage->kim);

		for (i = 0; i < children->len && stage->hair == NULL; i++)
		{
			LrgComponent *groom = lrg_entity3d_get_component (g_ptr_array_index (children, i), LRG_TYPE_GROOM_COMPONENT);

			if (groom != NULL && g_getenv ("BED_G"))
				g_object_set (groom, "guides", atoi (g_getenv ("BED_G")), NULL);
			if (groom != NULL)
				stage->hair = lrg_groom_component_get_motion (LRG_GROOM_COMPONENT (groom));
		}
		if (stage->hair == NULL)
			return;
		stage->under[0] = lrg_physics_shape_new_box (0.69f, 0.10f, 0.99f);
		stage->under[1] = lrg_physics_shape_new_box (0.31f, 0.05f, 0.19f);
		for (i = 0; i < 2; i++)
		{
			m[13] = -2.0f - (gfloat) i;
			stage->lies_on[i] = lrg_groom_motion_add_collider (stage->hair, stage->under[i], m);
		}
	}
	if (!lrg_person_component_get_bone_position (stage->person, "head", head))
		return;
	for (i = 0; i < 2; i++)
	{
		const gdouble top = top_at (i == 0 ? stage->bed : stage->pillow, head[0], head[2], 0.10);

		m[12] = i == 0 ? 0.72f : 0.80f;
		m[13] = top > 0.0 ? (gfloat) top - (i == 0 ? 0.10f : 0.05f) : i == 0 ? 0.352f : -2.0f;
		m[14] = i == 0 ? 0.0f : -0.68f;
		(void) lrg_groom_motion_move_collider (stage->hair, stage->lies_on[i], m);
	}
}

static const gchar *
name_of (LrgLivingState state)
{
	static const gchar *const names[] = { "stands", "steps", "flies", "falls", "lies", "gets up", "is limp" };

	return (guint) state < G_N_ELEMENTS (names) ? names[state] : "?";
}

/* one step of the level */
static void
advance (Stage *stage)
{
	LrgLivingBody *body;
	guint          i, k;

	if (stage->time >= 0.0 && !stage->tripped)
	{
		gfloat toe = -10.0f, low = 1.0f;

		stage->x += stage->speed * STEP;
		lrg_entity3d_set_position_xyz (stage->kim, (gfloat) stage->x, 0.0f, WALKS_Z);
		/* a foot meets the stool: from here on physics has them, and nothing is pushed */
		for (i = 0; i < 2; i++)
		{
			gfloat at[3];

			if (lrg_person_component_get_bone_position (stage->person, i == 0 ? "toes.L" : "toes.R", at) && at[0] > toe)
			{
				toe = at[0];
				low = at[1];
			}
		}
		if (toe > (g_getenv ("BED_S") ? atof (g_getenv ("BED_S")) : -0.55f) - 0.28f && low < 0.17f)
		{
			stage->tripped = lrg_living_component_wake (stage->living);
			tell (stage, "a foot meets the stool, %.2f m/s", stage->speed);
		}
	}
	lay_hair (stage);
	lrg_world3d_step (stage->world, STEP);
	stage->time += STEP;
	if (g_getenv ("BED_STOOL") && ((int) (stage->time * 60 + 0.5)) % 60 == 30 && stage->time > 1) { LrgEntity3D *st = lrg_world3d_find_by_name (stage->world, "Stool"); gfloat q[3], h[3] = {0}; lrg_entity3d_get_world_position (st, q); lrg_person_component_get_bone_position (stage->person, "hips", h); g_print ("  s  STOOL %.1f at %.2f %.2f %.2f, hips %.2f %.2f %.2f\n", stage->time, q[0], q[1], q[2], h[0], h[1], h[2]); }
	body = lrg_living_component_get_body (stage->living);
	if (body != NULL)
	{
		const LrgLivingState now = lrg_living_body_get_state (body);
		guint                holds = 0;

		if (now != stage->state)
		{
			gfloat at[3];

			lrg_living_body_get_balance (body, at, NULL, NULL);
			tell (stage, "%s (%.2f %.2f %.2f)", name_of (now), at[0], at[1], at[2]);
			stage->state = now;
			stage->since = stage->time;
			if (now <= LRG_LIVING_STEPS && stage->stood_at <= 0.0 && lrg_living_body_get_rise_help_used (body) > 0.0f)
			{
				stage->stood_at = stage->time;
				tell (stage, "up again, with %.0f N s from nowhere", lrg_living_body_get_rise_help_used (body));
			}
		}
		for (i = 0; i < 2; i++)
		{
			gfloat at[3], force;

			if (!lrg_living_body_get_hold (body, i, NULL, at, &force))
				continue;
			holds |= 1u << i;
			stage->most_grip = MAX (stage->most_grip, force);
			if ((stage->holds & (1u << i)) == 0)
				tell (stage, "the %s hand holds on at %.2f %.2f %.2f", i == 0 ? "left" : "right", at[0], at[1], at[2]);
		}
		for (i = 0; i < 2; i++)
			if ((stage->holds & ~holds & (1u << i)) != 0)
				tell (stage, "the %s hand lets go", i == 0 ? "left" : "right");
		stage->holds = holds;
		if (stage->trace != NULL)
		{
			LrgRagdoll *doll = lrg_living_body_get_ragdoll (body);

			fprintf (stage->trace, "F %g %d hold%u\n", stage->time, now, holds);
			for (k = 0; k < lrg_ragdoll_get_part_count (doll); k++)
			{
				gfloat p[3], q[4];

				lrg_dynamics_world_get_position (lrg_world3d_get_physics (stage->world), lrg_ragdoll_get_body (doll, k), p, NULL);
				lrg_dynamics_world_get_orientation (lrg_world3d_get_physics (stage->world), lrg_ragdoll_get_body (doll, k), q, NULL);
				fprintf (stage->trace, "%g %g %g %g %g %g %g\n", p[0], p[1], p[2], q[0], q[1], q[2], q[3]);
			}
		}
	}
	{
		gfloat at[3], flat = 0.0f;

		if (stage->tripped && lrg_person_component_get_bone_position (stage->person, "chest", at) && at[0] > 0.1f)
			stage->deepest = MAX (stage->deepest, 0.452 - top_at (stage->bed, at[0], at[2], 0.05));
		g_object_get (stage->pillow, "flat", &flat, NULL);
		stage->pillow_flat = MAX (stage->pillow_flat, flat);
	}
}

/* pillow and blanket come to rest before the film begins */
static void
settle (Stage *stage)
{
	stage->time = -3.0;
	while (stage->time < 0.0)
		advance (stage);
	stage->time = 0.0;
	stage->pillow_flat = 0.0;
}

/* ==========================================================================
 * The film
 * ========================================================================== */

#define RATE (48000u)
#define LOUD (56.0)            /* dB of gain: what a step in a room is */

typedef struct
{
	const gchar *title;
	const gchar *what;
	guint        mattress;
	gdouble      from;              /* s of the level */
	gdouble      until;
	guint        slow;              /* each step is seen so often */
	gfloat       eye[2][3];         /* at the beginning and at the end */
	gfloat       target[2][3];
	gfloat       wide;
	gboolean     words;
} Take;

static const Take takes[] = {
	{ "A foot meets a stool", "One take. Nothing pushes him: he walks in at 1.5 m/s, and all from the stool on is worked out.",
	  0, 0.0, 15.5, 1, { { -1.75f, 1.55f, 2.70f }, { -1.35f, 1.50f, 2.45f } }, { { -0.45f, 0.80f, -0.45f }, { -0.15f, 0.70f, -0.55f } }, 44.0f, FALSE },
	{ "The same fall, half as fast", "The same run, seen from the other side of the bed.",
	  0, 0.8, 4.4, 2, { { 1.72f, 1.30f, 0.75f }, { 1.72f, 1.18f, 0.55f } }, { { -0.25f, 0.72f, -0.50f }, { 0.35f, 0.50f, -0.60f } }, 50.0f, FALSE },
	{ "The same steps onto a mattress of foam", "Seat foam under memory foam in place of springs: another fall, for no two are alike.",
	  1, 0.0, 9.0, 1, { { -1.75f, 1.55f, 2.70f }, { -1.35f, 1.50f, 2.45f } }, { { -0.45f, 0.80f, -0.45f }, { -0.15f, 0.70f, -0.55f } }, 44.0f, FALSE },
	{ "What is what", NULL, 0, 0.0, 14.0, 1, { { 0.0f } }, { { 0.0f } }, 40.0f, TRUE }
};

static const gchar *const words[] = {
	"Worked out: every movement from the stool on, by muscles as strong as people's and what feet, hands and bed give back;",
	"      mattress of springs, foam and wool, pillow of 700 g of down, blanket, flesh, and 120 hairs which the others follow.",
	"      Hands take hold by themselves of what is in reach, as hard as a hand can.",
	"Put in by hand: the walk up to the stool is an animation; where the stool stands and how fast he comes were tried",
	"      until he fell on the bed. Blanket and pillow were laid out and came to rest before the film begins.",
	"      The hair lies on two boxes that are as high as mattress and pillow are under the head.",
	"From nowhere: while he gets up, a force of at most 0.3 of his weight (rise-help). By muscles alone nobody gets up yet.",
	"Fitted: how he goes about getting up, by a search over falls on a floor. Never on a bed.",
	"Off: the side of a hip is too soft in a fast blow; on a cushion flesh does not swing.",
	"      Clothes are a part of the body's mesh and do not fold. Fingers do not close round what they hold."
};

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
	GArray             *sound;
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

static gdouble
ease (gdouble x)
{
	x = CLAMP (x, 0.0, 1.0);
	return x * x * (3.0 - 2.0 * x);
}

static void
draw (Film       *film,
      Stage      *stage,          /* nullable */
      const Take *take,
      gdouble     share,
      gboolean    cut)
{
	const gfloat unit = (gfloat) film->height / 1080.0f;
	const gfloat h = (gfloat) film->height;
	const Color  white = { 246, 243, 236, 255 }, grey = { 206, 204, 198, 255 }, dark = { 14, 15, 17, 255 };
	guint        i;

	grl_window_begin_drawing (film->window);
	if (stage != NULL)
	{
		g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
		const gfloat           t = (gfloat) ease (share);
		gfloat                 eye[3], target[3];

		for (i = 0; i < 3; i++)
		{
			eye[i] = take->eye[0][i] + (take->eye[1][i] - take->eye[0][i]) * t;
			target[i] = take->target[0][i] + (take->target[1][i] - take->target[0][i]) * t;
		}
		lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
		lrg_camera3d_set_target_xyz (camera, target[0], target[1], target[2]);
		lrg_camera3d_set_fovy (camera, take->wide);
		if (cut)
			lrg_world3d_renderer_reset_history (film->renderer);
		(void) lrg_world3d_renderer_render (film->renderer, stage->world, camera, film->whole, 0, 0);
	}
	rlDrawRenderBatchActive ();
	grl_render_texture_begin (film->whole);
	if (stage == NULL)
	{
		DrawRectangle (0, 0, film->width, film->height, dark);
		write_line (film->large, take->title, 80.0f * unit, 70.0f * unit, 56.0f * unit, white);
		for (i = 0; i < G_N_ELEMENTS (words); i++)
			write_line (film->small, words[i], 80.0f * unit, (190.0f + 80.0f * (gfloat) i) * unit, 33.0f * unit, words[i][0] == ' ' ? grey : white);
	}
	else if (share * (take->until - take->from) * take->slow < 5.0)
	{
		DrawRectangle (0, (gint) (h - 118.0f * unit), film->width, (gint) (118.0f * unit) + 1, (Color) { 14, 15, 17, 190 });
		write_line (film->large, take->title, 32.0f * unit, h - 108.0f * unit, 42.0f * unit, white);
		write_line (film->small, take->what, 32.0f * unit, h - 54.0f * unit, 29.0f * unit, grey);
	}
	rlDrawRenderBatchActive ();
	grl_render_texture_end (film->whole);
}

static void
keep (Film *film)
{
	g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (film->whole);
	Image                 image = LoadImageFromTexture (*(const Texture2D *) grl_texture_get_handle (texture));

	(void) fwrite (image.data, 4, (gsize) image.width * (gsize) image.height, film->pipe);
	UnloadImage (image);
	film->frames++;
}

/* what is heard: air of a quiet room and what knocks on what */
static LrgAudioMixer *
listen_to (Stage *stage)
{
	g_autoptr(LrgAirComponent) air = lrg_air_component_new (LRG_AIR_QUALITY_LOW);
	LrgAudioMixer             *mixer = lrg_audio_mixer_new (RATE, 2);
	LrgEntity3D               *ears = add_thing (stage, NULL, -1.4f, 1.5f, 2.3f);

	lrg_world3d_add_entity (stage->world, ears);
	lrg_world3d_set_audio_listener (stage->world, ears);
	g_object_set (air, "smoke", FALSE, "flow", FALSE, NULL);
	lrg_world3d_add_entity (stage->world, add_thing (stage, LRG_COMPONENT (air), 0.0f, 0.0f, 0.5f));
	lrg_air_component_set_offline (air, TRUE);
	(void) lrg_air_component_prepare (air);
	lrg_contact_sounds_set_limits (lrg_contact_sounds_get (stage->world), 0.8, 3);
	g_object_set (lrg_air_component_get_sound_component (air), "full-scale", 200.0f, NULL);
	lrg_air_sound_component_set_mixer (lrg_air_component_get_sound_component (air), mixer);
	return mixer;
}

/* one step of sound; slowed down it is left out, for half as fast is an octave lower */
static void
hear (Film          *film,
      LrgAudioMixer *mixer,
      gboolean       silent,
      gdouble        fade)
{
	gsize              n = 0;
	g_autofree gfloat *part = mixer != NULL ? lrg_audio_mixer_render (mixer, RATE / 60u, &n) : NULL;
	const gdouble      gain = pow (10.0, 0.05 * LOUD) * fade;
	const guint        at = film->sound->len;
	guint              i;

	g_array_set_size (film->sound, at + 2u * (RATE / 60u));
	for (i = 0; i < 2u * (RATE / 60u); i++)
		g_array_index (film->sound, gfloat, at + i) = silent || i >= n ? 0.0f : (gfloat) (gain * part[i]);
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

static gboolean
join_sound (const gchar *pictures,
            const gchar *sound,
            const gchar *film)
{
	const gchar *const argv[] = { "ffmpeg", "-loglevel", "error", "-y", "-i", pictures, "-i", sound, "-c:v", "copy", "-c:a", "aac",
	                              "-b:a", "192k", "-shortest", "-movflags", "+faststart", film, NULL };
	gint               status = 1;

	return g_spawn_sync (NULL, (gchar **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &status, NULL)
	       && g_spawn_check_wait_status (status, NULL);
}

static gint
make_film (const gchar *path,
           const gchar *list,
           gint         width,
           gint         height)
{
	g_autofree gchar *silent = g_strconcat (path, ".pictures.mp4", NULL);
	g_autofree gchar *heard = g_strconcat (path, ".wav", NULL);
	g_autofree gchar *quoted = g_shell_quote (silent);
	g_autofree gchar *command = NULL;
	Film              film;
	guint             i, k;

	memset (&film, 0, sizeof film);
	film.width = width;
	film.height = height;
	film.sound = g_array_new (FALSE, TRUE, sizeof (gfloat));
	film.window = grl_window_new (320, 180, "bed");
	if (film.window == NULL)
	{
		g_printerr ("bed: no window\n");
		return 1;
	}
	film.whole = grl_render_texture_new (width, height);
	film.renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (film.renderer, "data/bed");
	film.large = load_font (height * 56 / 1080);
	film.small = load_font (height * 38 / 1080);
	command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - -vf vflip "
	                           "-c:v libx264 -preset veryfast -crf 20 -pix_fmt yuv420p -movflags +faststart %s", width, height, quoted);
	film.pipe = popen (command, "w");
	for (i = 0; i < G_N_ELEMENTS (takes); i++)
	{
		const Take               *take = &takes[i];
		g_autoptr(GError)         error = NULL;
		g_autoptr(LrgAudioMixer)  mixer = NULL;
		Stage                     stage;
		gboolean                  cut = TRUE;

		if (!is_chosen (list, i + 1))
			continue;
		if (take->words)
		{
			for (k = 0; k < (guint) (60.0 * take->until); k++)
			{
				draw (&film, NULL, take, 0.0, FALSE);
				keep (&film);
				grl_window_end_drawing (film.window);
				hear (&film, NULL, TRUE, 0.0);
			}
			continue;
		}
		if (!open_stage (&stage, &mattresses[take->mattress], &error))
		{
			g_printerr ("bed: %s\n", error->message);
			close_stage (&stage);
			break;
		}
		stage.talks = TRUE;
		mixer = take->slow == 1 ? listen_to (&stage) : NULL;
		settle (&stage);
		while (stage.time < take->until)
		{
			const gdouble share = (stage.time - take->from) / (take->until - take->from);

			advance (&stage);
			if (stage.time < take->from - 0.10)
				continue;
			/* light and shadow come from the pictures before */
			draw (&film, &stage, take, MAX (share, 0.0), cut);
			cut = FALSE;
			for (k = 0; k < take->slow && share >= 0.0; k++)
			{
				keep (&film);
				hear (&film, mixer, FALSE, CLAMP (MIN (stage.time - take->from, take->until - stage.time) / 0.25, 0.0, 1.0));
			}
			grl_window_end_drawing (film.window);
		}
		close_stage (&stage);
	}
	if (film.pipe != NULL)
		(void) pclose (film.pipe);
	{
		gfloat                *x = (gfloat *) (gpointer) film.sound->data;
		g_autoptr(LrgWaveData) wave = NULL;
		gfloat                 most = 0.0f;

		for (k = 0; k < film.sound->len; k++)
		{
			most = MAX (most, fabsf (x[k]));
			x[k] = CLAMP (x[k], -1.0f, 1.0f);
		}
		g_print ("%.1f s of film; the loudest sample is %.2f\n", film.frames / 60.0, most);
		wave = lrg_wave_data_new_from_samples (RATE, 32, 2, (const guint8 *) film.sound->data, (gsize) film.sound->len * sizeof (gfloat));
		if (wave == NULL || !lrg_wave_data_export_wav (wave, heard, NULL) || !join_sound (silent, heard, path))
			g_printerr ("bed: the pictures are in %s and the sound in %s\n", silent, heard);
		else
		{
			(void) remove (silent);
			(void) remove (heard);
		}
	}
	lrg_world3d_renderer_release (film.renderer);
	g_clear_object (&film.renderer);
	g_clear_object (&film.whole);
	g_clear_object (&film.window);
	g_array_unref (film.sound);
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = g_option_context_new ("- somebody falls on a bed and gets up again");
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *film = NULL;
	g_autofree gchar         *mattress = NULL;
	g_autofree gchar         *list = NULL;
	gint                      width = 1280;
	gint                      height = 720;
	const Mattress           *chosen = &mattresses[0];
	gboolean                  license = FALSE;
	gdouble                   lasts = 24.0;
	Stage                     stage;
	guint                     i;
	const GOptionEntry        entries[] = {
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film (needs ffmpeg)", "FILE" },
		{ "mattress", 'm', 0, G_OPTION_ARG_STRING, &mattress, "springs or foam", "NAME" },
		{ "scene", 's', 0, G_OPTION_ARG_STRING, &list, "Of the film only these: 1,3 (default: all)", "LIST" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "Of the film (default: 1280)", "PIXELS" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "Of the film (default: 720)", "PIXELS" },
		{ "seconds", 0, 0, G_OPTION_ARG_DOUBLE, &lasts, "How long (default: 24)", "S" },
		{ "license", 'l', 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context, "Run it from the examples directory.\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("bed: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	for (i = 0; mattress != NULL && i < G_N_ELEMENTS (mattresses); i++)
		if (g_str_equal (mattresses[i].name, mattress))
			chosen = &mattresses[i];
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("bed: %s\n", error->message);
		return 1;
	}
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	if (film != NULL)
	{
		i = (guint) make_film (film, list, width, height);
		lrg_engine_shutdown (lrg_engine_get_default ());
		return (gint) i;
	}
	if (!open_stage (&stage, chosen, &error))
	{
		g_printerr ("bed: %s\n", error->message);
		return 1;
	}
	stage.talks = TRUE;
	if (g_getenv ("BED_V") != NULL)
		stage.speed = atof (g_getenv ("BED_V"));
	if (g_getenv ("BED_X") != NULL)
		stage.x = atof (g_getenv ("BED_X"));
	{
		gint64 t0 = g_get_monotonic_time ();

		settle (&stage);
		if (g_getenv ("BED_TRACE") != NULL)
		{
			g_autoptr(LrgRig) rig = lrg_rig_new_from_file ("data/photoreal-game/people/person.rig.yaml", NULL);
			g_autoptr(LrgPhysicsAsset) asset = lrg_physics_asset_new_for_person (rig, 72, 0.5, NULL);

			stage.trace = fopen (g_getenv ("BED_TRACE"), "w");
			for (i = 0; i < lrg_physics_asset_get_part_count (asset); i++)
			{
				const LrgPhysicsAssetPart *p = lrg_physics_asset_get_part (asset, i);

				fprintf (stage.trace, "P %s %d %g %g %g %g %g %g\n", p->bone, p->shape, p->radius, p->half_height, p->half_extents[0], p->half_extents[1], p->half_extents[2], p->mass);
			}
			fprintf (stage.trace, "B 0.72 0.35 0 0.69 0.1 0.99\nB 0.72 0.18 0 0.7 0.07 1\nB -0.92 0.085 -0.45 0.15 0.085 0.2\nB -0.36 0.27 -1.22 0.22 0.27 0.2\n");
		}
		g_print ("settled: %.1f ms a step\n", (g_get_monotonic_time () - t0) / 1000.0 / (3.0 / STEP));
		t0 = g_get_monotonic_time () - (gint64) (3000 / STEP);
		{ gint64 t1 = g_get_monotonic_time (); int n = 0;
		while (stage.time < lasts)
		{ advance (&stage); if (++n % 60 == 0) { g_print ("second %.0f: %.0f ms a step\n", stage.time, (g_get_monotonic_time () - t1) / 60e3); t1 = g_get_monotonic_time (); } } }
		if (stage.trace != NULL)
			fclose (stage.trace);
		g_print ("mattress at most %.0f mm deep under the chest, pillow at most %.0f %% flat, a hand pulled with at most %.0f N; %.1f ms a step\n", 1000.0 * stage.deepest, 100.0 * stage.pillow_flat, stage.most_grip,
		         (g_get_monotonic_time () - t0) / 1000.0 / ((lasts + 3.0) / STEP));
	}
	close_stage (&stage);
	lrg_engine_shutdown (lrg_engine_get_default ());
	return 0;
}
