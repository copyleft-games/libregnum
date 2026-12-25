/* hammers.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hammers of ice, iron, wood and rubber on the same nail in the same board; nails of
 * soft, ordinary and hard steel under the iron one, struck straight and aslant; and a
 * nail that is driven home and then holds a weight.  No pair has a rule of its own: the
 * hammers and nails are "ice", "cast-iron", "nail-wire" and no more.
 *
 * A hammer is a head on an arm that turns on a hinge.  It gets its speed at the top of
 * its swing and is left to the physics from then on.
 *
 *   hammers                       what happens, as text
 *   hammers --film FILE.mp4       the film, with sound (needs ffmpeg and a display)
 *   hammers --film FILE.mp4 --part N   one of its three parts
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const gchar *license_text =
	"hammers - what a hammer and a nail do to each other\n"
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

#define RATE       (LRG_AIR_PULSE_RATE)
#define TICK       (1.0 / 60.0)
#define TABLE      (0.80f)           /* m, the top of the bench */
#define BEAM       (0.08f)           /* m, what the board lies on */
#define BOARD      (0.02f)
#define SURFACE    (TABLE + BEAM + BOARD)
#define ARM        (0.32f)           /* m from the hinge to the head */
#define HEAD_X     (0.04f)
#define HEAD_Y     (0.10f)
#define NAIL       (0.08f)
#define FULL_SCALE (122.0)           /* dB of a full sample */

typedef struct
{
	const gchar *name;           /* in words */
	const gchar *hammer;         /* in the library */
	const gchar *nail;
	gfloat       speed;          /* m/s of the head when it gets there */
	gfloat       depth;          /* m the nail is in before */
	gfloat       aslant;         /* degrees */
} Blow;

/* one place on the bench */
typedef struct
{
	const Blow          *blow;
	gfloat               x;
	LrgEntity3D         *beam;
	LrgEntity3D         *board;
	LrgEntity3D         *place;
	LrgDrivenComponent  *nail;
	LrgEntity3D         *head;
	LrgEntity3D         *handle;
	LrgJoint            *hinge;
	gfloat               pivot[3];
	/* what the first blow did */
	gboolean             struck;
	gdouble              force;
	gdouble              energy;
	gdouble              shares[5];      /* motion, hammer, nail, pieces, heat */
	gdouble              before;         /* m */
	gdouble              after;
	gdouble              bend;           /* degrees */
	gboolean             broke[2];
	gdouble              mass;
	guint                blows;
} Station;

typedef struct
{
	LrgWorld3D      *world;
	LrgLevel        *level;
	LrgAirFreeField *field;
	LrgAssetManager *assets;
	Station          stations[8];
	guint            n;
} Shop;

static const Blow hammers[4] = {
	{ "Ice", "ice", "nail-wire", 5.0f, 0.02f, 0.0f },
	{ "Cast iron", "cast-iron", "nail-wire", 5.0f, 0.02f, 0.0f },
	{ "Wood (beech)", "beech", "nail-wire", 5.0f, 0.02f, 0.0f },
	{ "Rubber", "rubber", "nail-wire", 5.0f, 0.02f, 0.0f }
};

static const Blow nails[6] = {
	{ "soft steel (S235)", "cast-iron", "mild-steel", 5.5f, 0.03f, 0.0f },
	{ "ordinary steel (nail wire)", "cast-iron", "nail-wire", 5.5f, 0.03f, 0.0f },
	{ "hardened steel", "cast-iron", "hard-steel", 5.5f, 0.03f, 0.0f },
	{ "soft steel (S235)", "cast-iron", "mild-steel", 5.5f, 0.03f, 25.0f },
	{ "ordinary steel (nail wire)", "cast-iron", "nail-wire", 5.5f, 0.03f, 25.0f },
	{ "hardened steel", "cast-iron", "hard-steel", 5.5f, 0.03f, 25.0f }
};

static const Blow home[1] = {
	{ "Driven home", "cast-iron", "nail-wire", 6.0f, 0.01f, 0.0f }
};

/* ==========================================================================
 * The shop
 * ========================================================================== */

static LrgMaterial *
plain (gfloat r,
       gfloat g,
       gfloat b,
       gfloat metal,
       gfloat rough)
{
	LrgMaterial *look = lrg_material_new ();

	lrg_material_set_base_color (look, r, g, b, 1.0f);
	lrg_material_set_metallic (look, metal);
	lrg_material_set_roughness (look, rough);
	return look;
}

/* how a thing of @name looks; whoever calls it lets go of it */
static LrgMaterial *
look_of (Shop        *shop,
         const gchar *name)
{
	if (strcmp (name, "ice") == 0)
		return plain (0.72f, 0.87f, 0.95f, 0.0f, 0.16f);
	if (strcmp (name, "cast-iron") == 0)
		return plain (0.16f, 0.165f, 0.175f, 0.75f, 0.45f);
	if (strcmp (name, "beech") == 0)
		return plain (0.77f, 0.56f, 0.36f, 0.0f, 0.6f);
	if (strcmp (name, "rubber") == 0)
		return plain (0.06f, 0.06f, 0.065f, 0.0f, 0.8f);
	if (strcmp (name, "ash") == 0)
		return plain (0.66f, 0.5f, 0.33f, 0.0f, 0.55f);
	if (strcmp (name, "pine") == 0)
	{
		LrgMaterial *look = lrg_asset_manager_load_material (shop->assets, "pine.texture.yaml", NULL);

		if (look != NULL)
			return g_object_ref (look);
	}
	return plain (0.62f, 0.63f, 0.65f, 0.85f, 0.35f);
}

static LrgEntity3D *
add_box (Shop                *shop,
         const gchar         *name,
         LrgDynamicsBodyKind  kind,
         const gfloat        *at,
         const gfloat        *size,
         const gchar         *made_of,
         gboolean             breaks)
{
	LrgEntity3D                        *entity = lrg_entity3d_new_with_name (name);
	g_autoptr(LrgMeshRendererComponent) looks = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	g_autoptr(LrgColliderComponent3D)   box = lrg_collider_component3d_new_box (0.5f * size[0], 0.5f * size[1], 0.5f * size[2]);
	g_autoptr(LrgRigidBodyComponent)    body = lrg_rigid_body_component_new (kind);
	g_autoptr(LrgWeightComponent)       weight = lrg_weight_component_new (made_of);
	g_autoptr(LrgMaterial)              look = look_of (shop, made_of);

	lrg_mesh_renderer_component_set_size (looks, size[0], size[1], size[2]);
	lrg_mesh_renderer_component_set_material (looks, G_OBJECT (look));
	lrg_entity3d_set_position (entity, at);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (looks));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (box));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (weight));
	if (breaks)
	{
		g_autoptr(LrgFailureComponent) gives = lrg_failure_component_new (made_of);

		g_object_set (gives, "waits", TRUE, "max-pieces", 90u, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (gives));
	}
	lrg_world3d_add_entity (shop->world, entity);
	return entity;
}

static void
on_struck (LrgDrivenComponent *nail,
           LrgStrike          *strike,
           Station            *station)
{
	gfloat depth;
	gfloat bend;

	g_object_get (nail, "depth", &depth, "bend", &bend, NULL);
	station->after = depth;
	station->bend = bend;
	station->blows++;
	if (station->struck)
		return;
	station->struck = TRUE;
	station->force = lrg_strike_get_force (strike);
	station->energy = lrg_strike_get_energy (strike, &station->shares[0], &station->shares[1], &station->shares[2], &station->shares[3], &station->shares[4]);
	station->broke[0] = lrg_strike_is_broken (strike, 0);
	station->broke[1] = lrg_strike_is_broken (strike, 1);
}

static LrgRigidBodyComponent *
body_of (LrgEntity3D *entity)
{
	return LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT));
}

static void
turned (gdouble  angle,
        gfloat  *out)
{
	const gfloat axis[3] = { 0.0f, 0.0f, 1.0f };

	lrg_math3d_quat_from_axis_angle (axis, (gfloat) angle, out);
}

/* The head at @angle from level, about its hinge: that is as high as its face, so that the
 * face comes down square and not in towards the hand. */
static void
hold_hammer (Station *station,
             gdouble  angle)
{
	gfloat at[3];
	gfloat rotation[4];

	at[0] = station->pivot[0] + ARM * (gfloat) cos (angle) - 0.5f * HEAD_Y * (gfloat) sin (angle);
	at[1] = station->pivot[1] + ARM * (gfloat) sin (angle) + 0.5f * HEAD_Y * (gfloat) cos (angle);
	at[2] = station->pivot[2];
	turned (angle, rotation);
	lrg_entity3d_set_position (station->head, at);
	lrg_entity3d_set_rotation (station->head, rotation);
}

/* rad/s about the hinge */
static void
swing (Station *station,
       gdouble  angle,
       gdouble  turns)
{
	LrgRigidBodyComponent *body = body_of (station->head);
	const gfloat           w[3] = { 0.0f, 0.0f, (gfloat) turns };
	const gdouble          x = ARM * cos (angle) - 0.5 * HEAD_Y * sin (angle);
	const gdouble          y = ARM * sin (angle) + 0.5 * HEAD_Y * cos (angle);
	const gfloat           v[3] = { (gfloat) (-turns * y), (gfloat) (turns * x), 0.0f };

	lrg_rigid_body_component_set_linear_velocity (body, v);
	lrg_rigid_body_component_set_angular_velocity (body, w);
}

static void
add_station (Shop       *shop,
             const Blow *blow,
             gfloat      x,
             gdouble     from)
{
	Station               *station = &shop->stations[shop->n++];
	const gfloat           beam_at[3] = { x, TABLE + 0.5f * BEAM, 0.0f };
	const gfloat           beam_size[3] = { 0.30f, BEAM, 0.12f };
	const gfloat           board_at[3] = { x, TABLE + BEAM + 0.5f * BOARD, 0.0f };
	const gfloat           board_size[3] = { 0.42f, BOARD, 0.12f };
	const gfloat           head_size[3] = { HEAD_X, HEAD_Y, HEAD_X };
	const gfloat           top[3] = { 0.0f, 0.5f * BOARD, 0.0f };
	const gdouble          droops = atan (0.5 * HEAD_Y / ARM);
	const gfloat           stick[3] = { ARM + 0.05f, 0.026f, 0.018f };
	const gfloat           behind[3] = { -0.5f * (ARM + 0.05f) * (gfloat) cos (droops), -0.5f * (ARM + 0.05f) * (gfloat) sin (droops), 0.0f };
	const gfloat           nowhere[3] = { x, SURFACE + 0.6f, 0.0f };
	const gdouble          lean = blow->aslant * G_PI / 180.0;

	memset (station, 0, sizeof *station);
	station->blow = blow;
	station->x = x;
	station->before = station->after = blow->depth;
	station->beam = add_box (shop, "Beam", LRG_DYNAMICS_BODY_STATIC, beam_at, beam_size, "pine", FALSE);
	station->board = add_box (shop, "Board", LRG_DYNAMICS_BODY_STATIC, board_at, board_size, "pine", FALSE);
	station->place = lrg_entity3d_new_with_name ("Nail");
	station->nail = lrg_driven_component_new (blow->nail);
	g_object_set (station->nail, "depth", blow->depth, "length", NAIL, "target-guid", lrg_entity3d_ensure_guid (station->beam), "far-thickness", BEAM, NULL);
	{
		g_autoptr(LrgMeshRendererComponent) looks = lrg_mesh_renderer_component_new ();
		g_autoptr(LrgMaterial)              look = plain (0.66f, 0.67f, 0.69f, 0.9f, 0.3f);

		lrg_mesh_renderer_component_set_material (looks, G_OBJECT (look));
		lrg_entity3d_add_component (station->place, LRG_COMPONENT (looks));
	}
	lrg_entity3d_add_component (station->place, LRG_COMPONENT (station->nail));
	lrg_entity3d_set_position (station->place, top);
	lrg_entity3d_add_child (station->board, station->place);
	g_signal_connect (station->nail, "struck", G_CALLBACK (on_struck), station);

	/* the hinge is where the face of the head comes down on the nail at that angle */
	station->pivot[0] = x - ARM * (gfloat) cos (lean);
	station->pivot[1] = SURFACE + NAIL - blow->depth + 0.001f - ARM * (gfloat) sin (lean);
	station->pivot[2] = 0.0f;
	station->head = add_box (shop, "Head", LRG_DYNAMICS_BODY_DYNAMIC, nowhere, head_size, blow->hammer, TRUE);
	g_object_set (body_of (station->head), "ccd", TRUE, NULL);
	station->mass = lrg_substance_ask (lrg_substance_library_get (lrg_substance_library_get_default (), blow->hammer, NULL), "density", NAN, 0.0, 0.0) * HEAD_X * HEAD_X * HEAD_Y;
	hold_hammer (station, lean + from);
	/* its handle is a picture: the arm weighs nothing here */
	{
		g_autoptr(LrgMeshRendererComponent) looks = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
		g_autoptr(LrgMaterial)              look = look_of (shop, "ash");
		gfloat                              tilt[4];

		station->handle = lrg_entity3d_new_with_name ("Handle");
		lrg_mesh_renderer_component_set_size (looks, stick[0], stick[1], stick[2]);
		lrg_mesh_renderer_component_set_material (looks, G_OBJECT (look));
		lrg_entity3d_add_component (station->handle, LRG_COMPONENT (looks));
		lrg_entity3d_set_position (station->handle, behind);
		turned (droops, tilt);
		lrg_entity3d_set_rotation (station->handle, tilt);
		lrg_entity3d_add_child (station->head, station->handle);
	}
}

static void
hang_hammers (Shop *shop)
{
	LrgDynamicsWorld *physics = lrg_world3d_ensure_physics (shop->world);
	const gfloat      axis[3] = { 0.0f, 0.0f, 1.0f };
	guint             i;

	for (i = 0; i < shop->n; i++)
	{
		Station          *station = &shop->stations[i];
		g_autoptr(GError) error = NULL;

		station->hinge = lrg_joint_new_hinge (physics, lrg_rigid_body_component_get_body_id (body_of (station->head)), LRG_DYNAMICS_WORLD_BODY, station->pivot, axis, &error);
		if (station->hinge == NULL || !lrg_dynamics_world_add_constraint (physics, LRG_PHYSICS_CONSTRAINT (station->hinge), NULL, &error))
			g_printerr ("hammers: %s\n", error->message);
	}
}

static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *sound,
          Shop           *shop)
{
	(void) bus;
	(void) lrg_air_free_field_play (shop->field, sound);
}

static void
advance (Shop    *shop,
         gdouble  seconds)
{
	lrg_world3d_set_fixed_step (shop->world, (gfloat) seconds);
	(void) lrg_dynamics_world_set_step_limits (lrg_world3d_ensure_physics (shop->world), (gfloat) seconds, 1, NULL);
	lrg_world3d_step (shop->world, (gfloat) seconds);
}

static gboolean
open_shop (Shop       *shop,
           const Blow *blows,
           guint       n,
           guint       times,
           gdouble     from,
           GError    **error)
{
	g_autoptr(LrgAirMaterial) ground = lrg_air_material_new_preset ("concrete");
	guint                     i;

	memset (shop, 0, sizeof *shop);
	shop->world = lrg_world3d_new ();
	shop->level = lrg_level_load_world3d ("data/hammers/bench.rlevel", shop->world, error);
	if (shop->level == NULL)
		return FALSE;
	shop->assets = lrg_asset_manager_new ();
	lrg_asset_manager_add_search_path (shop->assets, "data/failure");
	shop->field = lrg_air_free_field_new ();
	lrg_air_free_field_set_ground (shop->field, 0.0f, ground);
	g_signal_connect (lrg_air_sound_bus_get (shop->world), "sound", G_CALLBACK (on_sound), shop);
	for (i = 0; i < n * times; i++)
		add_station (shop, &blows[i / times], ((gfloat) i - 0.5f * (gfloat) (n * times - 1u)) * 0.95f, from);
	/* their bodies come with the first step, and the hinges after them */
	advance (shop, 1e-4);
	hang_hammers (shop);
	return TRUE;
}

static void
close_shop (Shop *shop)
{
	guint i;

	for (i = 0; i < shop->n; i++)
	{
		Station *station = &shop->stations[i];

		g_signal_handlers_disconnect_by_data (station->nail, station);
		g_clear_object (&station->hinge);
		g_clear_object (&station->handle);
		g_clear_object (&station->head);
		g_clear_object (&station->nail);
		g_clear_object (&station->place);
		g_clear_object (&station->board);
		g_clear_object (&station->beam);
	}
	g_clear_object (&shop->assets);
	g_clear_object (&shop->level);
	g_clear_object (&shop->world);
	g_clear_object (&shop->field);
}

/* Swings the hammer of @station from @from above level, so that it gets there with the
 * speed it should have: gravity gives the rest. */
static void
let_go (Station *station,
        gdouble  from,
        gdouble  speed)
{
	const gdouble lean = station->blow->aslant * G_PI / 180.0;
	const gdouble falls = 2.0 * 9.81 * ARM * (sin (lean + from) - sin (lean));
	const gdouble v = sqrt (MAX (speed * speed - falls, 0.01));

	hold_hammer (station, lean + from);
	swing (station, lean + from, -v / ARM);
}

/* where the others wait: they do not move */
static void
hold_others (Shop *shop,
             guint but,
             gdouble from)
{
	guint i;

	for (i = 0; i < shop->n; i++)
		if (i != but && !shop->stations[i].struck)
		{
			hold_hammer (&shop->stations[i], shop->stations[i].blow->aslant * G_PI / 180.0 + from);
			swing (&shop->stations[i], 0.0, 0.0);
		}
}

/* ==========================================================================
 * As text
 * ========================================================================== */

static gchar *
tell_nail (const Station *station)
{
	if (!station->struck)
		return g_strdup ("");
	if (station->broke[0])
		return g_strdup_printf ("The hammer breaks; the nail goes %.1f mm", 1e3 * (station->after - station->before));
	if (station->bend > 1.0)
		return g_strdup_printf ("The nail bends by %.0f degrees and goes %.1f mm", station->bend, 1e3 * (station->after - station->before));
	if (station->broke[1])
		return g_strdup_printf ("The nail snaps");
	return g_strdup_printf ("The nail goes %.1f mm into the wood", 1e3 * (station->after - station->before));
}

static gchar *
tell_energy (const Station *station)
{
	if (!station->struck)
		return g_strdup ("");
	return g_strdup_printf ("%.1f J came: %.1f into nail and wood, %.1f into the hammer, %.1f go on or back, %.1f pieces, sound and warmth; at most %.0f N",
	                        station->energy, station->shares[2], station->shares[1], station->shares[0], station->shares[3] + station->shares[4], station->force);
}

static int
print_table (void)
{
	const Blow *const sets[3] = { hammers, nails, home };
	const guint       counts[3] = { 4, 6, 1 };
	guint             s;
	guint             i;
	guint             k;

	for (s = 0; s < 3; s++)
	{
		g_autoptr(GError) error = NULL;
		Shop              shop;

		if (!open_shop (&shop, sets[s], counts[s], 1, 0.7, &error))
		{
			g_printerr ("hammers: %s\n", error->message);
			return 1;
		}
		for (i = 0; i < shop.n; i++)
		{
			Station          *station = &shop.stations[i];
			g_autofree gchar *what = NULL;
			g_autofree gchar *energy = NULL;

			let_go (station, 0.7, station->blow->speed);
			for (k = 0; k < 400 && !station->struck; k++)
			{
				hold_others (&shop, i, 0.7);
				advance (&shop, 1e-3);
			}
			what = tell_nail (station);
			energy = tell_energy (station);
			g_print ("%-20s hammer of %-10s %.2f kg, %.1f m/s, %2.0f degrees: %s\n%20s %s\n", station->blow->name, station->blow->hammer, station->mass, station->blow->speed,
			         station->blow->aslant, station->struck ? what : "it missed", "", energy);
		}
		close_shop (&shop);
	}
	return 0;
}

/* ==========================================================================
 * Pictures
 * ========================================================================== */

typedef struct
{
	gint                width;
	gint                height;
	GrlWindow          *window;
	GrlRenderTexture   *whole;
	LrgWorld3DRenderer *renderer;
	Font                large;
	Font                small;
	FILE               *pipe;
	GArray             *sound;          /* gfloat, mono */
	guint               frames;
} Film;

static Font
load_font (gint size)
{
	static const gchar *const places[] = {
		"/usr/share/fonts/rsms-inter-vf-fonts/InterVariable.ttf", "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
		"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/liberation-sans-fonts/LiberationSans-Regular.ttf",
		"/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf"
	};
	Font  font = GetFontDefault ();
	guint i;

	for (i = 0; i < G_N_ELEMENTS (places); i++)
		if (g_file_test (places[i], G_FILE_TEST_EXISTS))
		{
			font = LoadFontEx (places[i], size, NULL, 0);
			break;
		}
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

/* words[0]: what it is; [1]: how fast time goes; [2]: what came of it; [3]: in numbers;
 * [4]: what is worked out and what is not */
static void
draw (Film          *film,
      Shop          *shop,
      const gfloat  *eye,
      const gfloat  *target,
      gfloat         fov,
      const gchar  **words,
      gboolean       cut)
{
	g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
	const gfloat           unit = (gfloat) film->height / 1080.0f;
	const Color            white = { 246, 243, 236, 255 };
	const Color            grey = { 206, 204, 198, 255 };
	const Color            gold = { 240, 205, 120, 255 };
	const gfloat           h = (gfloat) film->height;

	lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
	lrg_camera3d_set_target_xyz (camera, target[0], target[1], target[2]);
	lrg_camera3d_set_fovy (camera, fov);
	grl_window_begin_drawing (film->window);
	if (cut)
		lrg_world3d_renderer_reset_history (film->renderer);
	(void) lrg_world3d_renderer_render (film->renderer, shop->world, camera, film->whole, 0, 0);
	rlDrawRenderBatchActive ();
	grl_render_texture_begin (film->whole);
	DrawRectangle (0, (gint) (h - 226.0f * unit), film->width, (gint) (226.0f * unit) + 1, (Color) { 14, 15, 17, 208 });
	write_line (film->large, words[0], 36.0f * unit, h - 210.0f * unit, 42.0f * unit, white);
	if (words[1] != NULL)
	{
		const Vector2 size = MeasureTextEx (film->small, words[1], 30.0f * unit, 0.0f);

		write_line (film->small, words[1], (gfloat) film->width - size.x - 36.0f * unit, h - 204.0f * unit, 30.0f * unit, gold);
	}
	if (words[2] != NULL)
		write_line (film->large, words[2], 36.0f * unit, h - 156.0f * unit, 42.0f * unit, gold);
	if (words[3] != NULL)
		write_line (film->small, words[3], 36.0f * unit, h - 98.0f * unit, 30.0f * unit, white);
	if (words[4] != NULL)
		write_line (film->small, words[4], 36.0f * unit, h - 52.0f * unit, 30.0f * unit, grey);
	rlDrawRenderBatchActive ();
	grl_render_texture_end (film->whole);
}

/* A sixtieth of a second of the film has passed; the level went on by @seconds.  Sound is
 * heard while both are the same. */
static void
keep_frame (Film    *film,
            Shop    *shop,
            gdouble  seconds)
{
	const guint   n = RATE / 60;
	gfloat        heard[RATE / 60];
	const gdouble gain = 1.0 / (20e-6 * pow (10.0, FULL_SCALE / 20.0));
	guint         i;

	memset (heard, 0, sizeof heard);
	if (seconds > 0.9 * TICK)
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (shop->field), heard, n, 1, RATE);
	for (i = 0; i < n; i++)
	{
		gfloat v = (gfloat) (heard[i] * gain);

		/* what is louder than full scale bends over */
		v = v > 0.8f || v < -0.8f ? (v > 0.0f ? 1.0f : -1.0f) * (0.8f + 0.2f * tanhf ((fabsf (v) - 0.8f) / 0.2f)) : v;
		g_array_append_val (film->sound, v);
	}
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

/* ==========================================================================
 * The film
 * ========================================================================== */

static const gchar words_law[] = "Worked out: who gives way, how far, what bends. Put in: speed, sizes, the arm without weight.";
static const gchar words_guess[] = "Guessed: how a dent splits a head apart, haste of wood under a blow. Measured by others: force on a nail.";

/* One blow on station @i: the whole hammer at real speed. */
static void
play_real (Film  *film,
           Shop  *shop,
           guint  i,
           guint  frames)
{
	Station         *station = &shop->stations[i];
	const gfloat     eye[3] = { station->x + 0.32f, SURFACE + 0.42f, 1.05f };
	const gfloat     target[3] = { station->x - 0.10f, SURFACE + 0.05f, 0.0f };
	const gfloat     ear[3] = { station->x + 0.3f, 1.5f, 0.8f };
	g_autofree gchar *title = g_strdup_printf ("%s, %.2f kg", station->blow->name, station->mass);
	guint            k;

	lrg_air_sound_bus_set_listener (lrg_air_sound_bus_get (shop->world), ear);
	lrg_air_free_field_set_listener (shop->field, ear);
	for (k = 0; k < frames; k++)
	{
		g_autofree gchar *what = NULL;
		const gchar      *words[5] = { title, "real speed", NULL, NULL, NULL };
		guint             part;

		if (k == 22)
			let_go (station, 1.1, station->blow->speed);
		for (part = 0; part < 8; part++)
		{
			hold_others (shop, k >= 22 ? i : G_MAXUINT, 1.1);
			advance (shop, TICK / 8.0);
		}
		what = tell_nail (station);
		words[2] = what;
		words[3] = "A nail of 3.1 x 80 mm, 20 mm deep in pine; the head comes with 5.0 m/s";
		draw (film, shop, eye, target, 34.0f, words, k == 0);
		keep_frame (film, shop, TICK);
	}
}

/* The same close up, a hundredth as fast. */
static void
play_slow (Film        *film,
           Shop        *shop,
           guint        i,
           const gchar *title,
           const gchar *how,
           guint        frames,
           const gchar *last)
{
	Station      *station = &shop->stations[i];
	const gfloat  middle = SURFACE + 0.5f * (NAIL - station->blow->depth) + 0.012f;
	const gfloat  eye[3] = { station->x + 0.16f, middle + 0.07f, 0.34f };
	const gfloat  target[3] = { station->x, middle, 0.0f };
	const gdouble slow = 1.5e-4;            /* s of each picture */
	const gdouble near_by = 0.085;          /* radians above it where it begins: 27 mm */
	guint         k;

	let_go (station, near_by, station->blow->speed);
	for (k = 0; k < frames; k++)
	{
		g_autofree gchar *what = NULL;
		g_autofree gchar *energy = NULL;
		const gchar      *words[5] = { title, "slowed 111 times", NULL, NULL, last };

		hold_others (shop, i, 1.1);
		/* when it is over time may go on a little faster */
		advance (shop, k > frames * 3 / 4 ? 4.0 * slow : slow);
		if (k > frames * 3 / 4)
			words[1] = "slowed 28 times";
		what = tell_nail (station);
		energy = tell_energy (station);
		words[2] = station->struck ? what : how;
		words[3] = station->struck ? energy : NULL;
		draw (film, shop, eye, target, 30.0f, words, k == 0);
		keep_frame (film, shop, slow);
	}
}

static void
play_hammers (Film *film,
              guint only)
{
	guint i;

	for (i = 0; i < 4; i++)
	{
		g_autoptr(GError) error = NULL;
		g_autofree gchar *title = NULL;
		Shop              shop;

		if (only > 0 && only != i + 1u)
			continue;
		/* two of each: one for the ear and one for the eye */
		if (!open_shop (&shop, &hammers[i], 1, 2, 1.1, &error))
		{
			g_printerr ("hammers: %s\n", error->message);
			return;
		}
		play_real (film, &shop, 0, 100);
		title = g_strdup_printf ("%s, %.2f kg, %.1f m/s", hammers[i].name, shop.stations[1].mass, hammers[i].speed);
		play_slow (film, &shop, 1, title, "The same nail in the same board", i == 0 ? 330 : 210, i % 2u == 0 ? words_law : words_guess);
		close_shop (&shop);
	}
}

static void
play_nails (Film *film,
            guint only)
{
	guint i;

	for (i = 0; i < 6; i++)
	{
		g_autoptr(GError) error = NULL;
		g_autofree gchar *title = g_strdup_printf ("A nail of %s, struck %s", nails[i].name, nails[i].aslant > 0.0f ? "25 degrees aslant" : "straight");
		Shop              shop;

		if (only > 0 && only != i + 1u)
			continue;
		if (!open_shop (&shop, &nails[i], 1, 1, 1.1, &error))
		{
			g_printerr ("hammers: %s\n", error->message);
			return;
		}
		play_slow (film, &shop, 0, title, "The iron hammer, 1.15 kg, 5.5 m/s; 50 mm of the nail stand out", 230,
		           "Worked out: what the nail bears before it buckles (Johnson) or folds. Put in: the angle.");
		close_shop (&shop);
	}
}

/* marks each 5 mm beside the nail, 0 where its head comes to lie */
static LrgEntity3D *
add_ruler (Shop   *shop,
           gfloat  x)
{
	const gfloat           corners[4][2] = { { -0.5f, -0.5f }, { 0.5f, -0.5f }, { 0.5f, 0.5f }, { -0.5f, 0.5f } };
	const gfloat           at[3] = { x + 0.035f, SURFACE + 0.045f, -0.012f };
	Image                  image = GenImageColor (180, 900, (Color) { 236, 196, 58, 255 });
	Font                   font = load_font (58);
	g_autoptr(LrgMaterial) look = plain (1.0f, 1.0f, 1.0f, 0.0f, 0.55f);
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	g_autoptr(GrlTexture)  texture = NULL;
	g_autoptr(LrgMeshRendererComponent) looks = NULL;
	LrgEntity3D           *entity = lrg_entity3d_new_with_name ("Ruler");
	gfloat                 uvs[8];
	guint                  i;

	for (i = 0; i <= 90; i += 5)
	{
		const gint y = 900 - (gint) (i * 10u);

		ImageDrawRectangle (&image, 0, y - (i % 10u == 0 ? 4 : 3), i % 10u == 0 ? 78 : 46, i % 10u == 0 ? 8 : 6, (Color) { 24, 22, 18, 255 });
		if (i % 10u == 0 && i > 0 && i < 90)
		{
			g_autofree gchar *text = g_strdup_printf ("%u", i);

			ImageDrawTextEx (&image, font, text, (Vector2) { 92.0f, (gfloat) y - 29.0f }, 58.0f, 0.0f, (Color) { 24, 22, 18, 255 });
		}
	}
	{
		g_autofree gchar *path = g_build_filename (g_get_tmp_dir (), "hammers-ruler.png", NULL);

		if (ExportImage (image, path))
			texture = grl_texture_new_from_file (path);
		(void) remove (path);
	}
	UnloadImage (image);
	lrg_material_set_texture (look, LRG_MATERIAL_SLOT_ALBEDO, texture);
	for (i = 0; i < 4; i++)
	{
		(void) lrg_mesh_data_add_vertex (mesh, corners[i][0] * 0.018f, corners[i][1] * 0.09f, 0.0f);
		uvs[2u * i] = corners[i][0] + 0.5f;
		uvs[2u * i + 1u] = 0.5f - corners[i][1];
	}
	lrg_mesh_data_add_quad (mesh, 0, 1, 2, 3);
	(void) lrg_mesh_data_set_uvs (mesh, uvs, 8);
	lrg_mesh_data_compute_normals (mesh, 10.0f);
	looks = lrg_mesh_renderer_component_new_mesh_data (mesh);
	lrg_mesh_renderer_component_set_material (looks, G_OBJECT (look));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (looks));
	lrg_entity3d_set_position (entity, at);
	lrg_world3d_add_entity (shop->world, entity);
	return entity;
}

/* A nail is driven home blow by blow, and then what it holds is hung on it. */
static void
play_home (Film *film)
{
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgEntity3D) ruler = NULL;
	Shop                   shop;
	Station               *station;
	const gfloat           ear[3] = { 0.3f, 1.5f, 0.8f };
	guint                  k;
	guint                  waits = 20;
	gfloat                 is_home = 0;
	guint                  blows = 0;
	guint                  swings = 0;

	if (!open_shop (&shop, home, 1, 1, 0.9, &error))
	{
		g_printerr ("hammers: %s\n", error->message);
		return;
	}
	station = &shop.stations[0];
	ruler = add_ruler (&shop, station->x);
	lrg_air_sound_bus_set_listener (lrg_air_sound_bus_get (shop.world), ear);
	lrg_air_free_field_set_listener (shop.field, ear);
	for (k = 0; k < 620; k++)
	{
		const gfloat      eye[3] = { station->x + 0.20f, SURFACE + 0.19f, 0.52f };
		const gfloat      target[3] = { station->x + 0.0f, SURFACE + 0.045f, 0.0f };
		g_autofree gchar *what = NULL;
		g_autofree gchar *numbers = NULL;
		const gchar      *words[5] = { "One nail, blow by blow, 1.15 kg at 6.0 m/s", "real speed", NULL, NULL, NULL };
		LrgDriven        *nail = lrg_driven_component_get_driven (station->nail);
		const gdouble     depth = lrg_driven_get_depth (nail);
		guint             part;

		is_home += lrg_driven_is_home (nail) ? 1.0f : 0.0f;
		if (is_home > 70.0f)
			break;
		/* an arm lifts it and swings it again */
		if (waits > 0)
			waits--;
		if (is_home == 0.0f && waits == 0 && station->blows == blows)
		{
			/* the hinge goes down with the nail, as a hand does */
			station->pivot[1] = SURFACE + NAIL - (gfloat) depth + 0.001f;
			(void) lrg_dynamics_world_remove_constraint (lrg_world3d_ensure_physics (shop.world), LRG_PHYSICS_CONSTRAINT (station->hinge));
			g_clear_object (&station->hinge);
			hold_hammer (station, 0.9);
			advance (&shop, 1e-4);
			hang_hammers (&shop);
			let_go (station, 0.9, station->blow->speed);
			swings++;
			waits = 200;
		}
		if (station->blows != blows)
		{
			blows = station->blows;
			waits = 26;
			/* up again: as much as takes it to where it came from */
			swing (station, 0.0, sqrt (2.0 * 9.81 * sin (0.9) / ARM));
		}
		for (part = 0; part < 8; part++)
			advance (&shop, TICK / 8.0);
		what = g_strdup_printf ("Blow %u: %.0f mm in, %.0f mm still stand out", swings, 1e3 * depth, 1e3 * (NAIL - depth));
		numbers = g_strdup_printf ("%.0f N to go on, %.0f N to pull it out", lrg_driven_get_resistance (nail, depth, 0.0), lrg_driven_get_hold (nail));
		words[2] = what;
		words[3] = numbers;
		words[4] = "The force on a nail: Arima and others 1989, pressed slowly; for a blow a guess adds a quarter.";
		draw (film, &shop, eye, target, 30.0f, words, k == 0);
		keep_frame (film, &shop, TICK);
	}
	close_shop (&shop);
}

/* A board under a beam, held by nothing but one nail that is driven through it from
 * below, and a stone on a hook. */
static void
play_holds (Film *film)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgEntity3D)        beam = NULL;
	g_autoptr(LrgEntity3D)        board = NULL;
	g_autoptr(LrgEntity3D)        place = NULL;
	g_autoptr(LrgDrivenComponent) nail = lrg_driven_component_new (NULL);
	LrgEntity3D                  *weights[3] = { NULL, NULL, NULL };
	const gfloat                  beam_at[3] = { 0.0f, 1.50f, 0.0f };
	const gfloat                  beam_size[3] = { 1.2f, 0.08f, 0.12f };
	const gfloat                  board_at[3] = { 0.0f, 1.45f, 0.0f };
	const gfloat                  board_size[3] = { 0.5f, 0.02f, 0.12f };
	const gfloat                  under[3] = { 0.0f, -0.01f, 0.0f };
	const gfloat                  flip[3] = { (gfloat) G_PI, 0.0f, 0.0f };
	const gfloat                  ear[3] = { 0.4f, 1.5f, 1.2f };
	const gdouble                 kilograms[3] = { 40.0, 60.0, 90.0 };
	gdouble                       hangs = 0.0;
	gdouble                       holds = 0.0;
	LrgJoint                     *ropes[3] = { NULL, NULL, NULL };
	Shop                          shop;
	guint                         k;
	guint                         i;

	if (!open_shop (&shop, home, 0, 1, 0.9, &error))
	{
		g_printerr ("hammers: %s\n", error->message);
		return;
	}
	lrg_air_sound_bus_set_listener (lrg_air_sound_bus_get (shop.world), ear);
	lrg_air_free_field_set_listener (shop.field, ear);
	beam = add_box (&shop, "Beam", LRG_DYNAMICS_BODY_STATIC, beam_at, beam_size, "pine", FALSE);
	board = add_box (&shop, "Board", LRG_DYNAMICS_BODY_DYNAMIC, board_at, board_size, "pine", FALSE);
	{
		g_autoptr(LrgSubstancePartsComponent) whole = lrg_substance_parts_component_new ("breaking: off");
		g_autoptr(LrgSubstancePartsComponent) too = lrg_substance_parts_component_new ("breaking: off");

		lrg_entity3d_add_component (board, LRG_COMPONENT (whole));
		lrg_entity3d_add_component (beam, LRG_COMPONENT (too));
	}
	place = lrg_entity3d_new_with_name ("Nail");
	g_object_set (nail, "length", NAIL, "depth", NAIL, "target-guid", lrg_entity3d_ensure_guid (beam), "far-thickness", BEAM, NULL);
	lrg_entity3d_add_component (place, LRG_COMPONENT (nail));
	lrg_entity3d_set_position (place, under);
	lrg_entity3d_set_rotation_euler (place, flip);
	lrg_entity3d_add_child (board, place);
	for (k = 0; k < 400; k++)
	{
		const gfloat      eye[3] = { 0.50f, 1.32f, 1.70f };
		const gfloat      target[3] = { 0.0f, 1.12f, 0.0f };
		g_autofree gchar *what = NULL;
		const gchar      *words[5] = { "The same nail, driven through a board into a beam", "real speed", NULL, NULL, NULL };
		LrgComponent     *joint = lrg_entity3d_get_component (board, LRG_TYPE_FASTENING_COMPONENT);
		LrgFastened      *held = joint != NULL ? lrg_fastening_component_get_fastened (LRG_FASTENING_COMPONENT (joint)) : NULL;
		guint             part;

		if (held != NULL && holds == 0.0)
			holds = lrg_fastened_get_strength (held, TRUE);
		for (i = 0; i < 3; i++)
			if (k == 60u + 110u * i)
			{
				/* a block of iron on a rope: heavier each time */
				const gfloat      side = (gfloat) cbrt (kilograms[i] / 7200.0);
				const gfloat      at[3] = { 0.0f, 1.44f - 0.24f - 0.5f * side, 0.0f };
				const gfloat      size[3] = { side, side, side };
				const gfloat      hook[3] = { 0.0f, 1.44f, 0.0f };
				const gfloat      eyelet[3] = { 0.0f, 1.44f - 0.24f, 0.0f };
				LrgDynamicsWorld *physics = lrg_world3d_ensure_physics (shop.world);

				if (i > 0)
				{
					(void) lrg_dynamics_world_remove_constraint (physics, LRG_PHYSICS_CONSTRAINT (ropes[i - 1u]));
					g_clear_object (&ropes[i - 1u]);
					(void) lrg_world3d_remove_entity (shop.world, weights[i - 1u]);
					g_clear_object (&weights[i - 1u]);
				}
				weights[i] = add_box (&shop, "Weight", LRG_DYNAMICS_BODY_DYNAMIC, at, size, "cast-iron", FALSE);
				{
					g_autoptr(LrgSubstancePartsComponent)  whole = lrg_substance_parts_component_new ("breaking: off");
					g_autoptr(LrgMeshRendererComponent)    looks = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
					g_autoptr(LrgMaterial)                 look = look_of (&shop, "steel");
					g_autoptr(LrgEntity3D)                 rope = lrg_entity3d_new_with_name ("Rope");
					const gfloat                           up[3] = { 0.0f, 0.5f * side + 0.12f, 0.0f };

					lrg_entity3d_add_component (weights[i], LRG_COMPONENT (whole));
					lrg_mesh_renderer_component_set_size (looks, 0.006f, 0.24f, 0.006f);
					lrg_mesh_renderer_component_set_material (looks, G_OBJECT (look));
					lrg_entity3d_add_component (rope, LRG_COMPONENT (looks));
					lrg_entity3d_set_position (rope, up);
					lrg_entity3d_add_child (weights[i], rope);
				}
				advance (&shop, 1e-4);
				ropes[i] = lrg_joint_new_point (physics, lrg_rigid_body_component_get_body_id (body_of (weights[i])), lrg_rigid_body_component_get_body_id (body_of (board)), hook, NULL);
				(void) eyelet;
				if (ropes[i] != NULL)
					(void) lrg_dynamics_world_add_constraint (physics, LRG_PHYSICS_CONSTRAINT (ropes[i]), NULL, NULL);
				hangs = kilograms[i];
			}
		for (part = 0; part < 4; part++)
			advance (&shop, TICK / 4.0);
		if (joint == NULL)
			what = g_strdup (k > 60 ? "It is pulled out" : "");
		else
			what = hangs > 0.0 ? g_strdup_printf ("%.0f kg hang on it, %.0f N", hangs, 9.81 * hangs) : g_strdup ("It holds the board");
		if (held != NULL && lrg_fastened_get_left (held) == 0)
		{
			g_free (what);
			what = g_strdup_printf ("%.0f kg, %.0f N: %s", hangs, 9.81 * hangs, lrg_fastened_get_way (held));
		}
		{
			g_autofree gchar *numbers = g_strdup_printf ("It bears %.0f N: 60 mm of it are in the beam", holds);

			words[2] = what;
			words[3] = holds > 0.0 ? numbers : NULL;
			words[4] = "What it holds: Wood Handbook 2010, Eurocode 5. Each weight is let go at once, and pulls up to twice as hard for that.";
			draw (film, &shop, eye, target, 34.0f, words, k == 0);
		}
		keep_frame (film, &shop, TICK);
	}
	for (i = 0; i < 3; i++)
	{
		g_clear_object (&ropes[i]);
		g_clear_object (&weights[i]);
	}
	close_shop (&shop);
}

static gboolean
write_wav (const gchar *path,
           GArray      *sound)
{
	const guint32 bytes = sound->len * 4u;
	FILE         *file = fopen (path, "wb");
	guint32       u;
	guint16       s;

	if (file == NULL)
		return FALSE;
#define U32(v) u = GUINT32_TO_LE (v); fwrite (&u, 4, 1, file)
#define U16(v) s = GUINT16_TO_LE (v); fwrite (&s, 2, 1, file)
	fwrite ("RIFF", 4, 1, file);
	U32 (36u + bytes);
	fwrite ("WAVEfmt ", 8, 1, file);
	U32 (16);
	U16 (3);
	U16 (1);
	U32 (RATE);
	U32 (RATE * 4);
	U16 (4);
	U16 (32);
	fwrite ("data", 4, 1, file);
	U32 (bytes);
	fwrite (sound->data, 4, sound->len, file);
#undef U32
#undef U16
	return fclose (file) == 0;
}

static int
make_film (const gchar *path,
           gint         part,
           guint        only,
           gint         width,
           gint         height)
{
	g_autofree gchar *silent = g_strconcat (path, ".pictures.mp4", NULL);
	g_autofree gchar *heard = g_strconcat (path, ".wav", NULL);
	g_autofree gchar *quoted = g_shell_quote (silent);
	g_autofree gchar *command = NULL;
	const gchar      *join[] = { "ffmpeg", "-loglevel", "error", "-y", "-i", silent, "-i", heard, "-c:v", "copy", "-c:a", "aac", "-b:a", "192k",
	                             "-movflags", "+faststart", path, NULL };
	gint              status = 1;
	Film              film;
	gint64            start = g_get_monotonic_time ();

	memset (&film, 0, sizeof film);
	film.width = width;
	film.height = height;
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	film.window = grl_window_new (640, 360, "hammers");
	if (!IsWindowReady ())
	{
		g_printerr ("hammers: no window\n");
		return 1;
	}
	film.whole = grl_render_texture_new (width, height);
	film.renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (film.renderer, "data/hammers");
	film.large = load_font (height * 42 / 1080);
	film.small = load_font (height * 30 / 1080);
	film.sound = g_array_new (FALSE, FALSE, sizeof (gfloat));
	command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - -vf vflip "
	                           "-c:v libx264 -preset veryfast -crf 22 -pix_fmt yuv420p %s", width, height, quoted);
	film.pipe = popen (command, "w");
	if (part <= 0 || part == 1)
		play_hammers (&film, only);
	if (part <= 0 || part == 2)
		play_nails (&film, only);
	if ((part <= 0 || part == 3) && only != 2)
		play_home (&film);
	if ((part <= 0 || part == 3) && only != 1)
		play_holds (&film);
	if (film.pipe != NULL)
		(void) pclose (film.pipe);
	(void) write_wav (heard, film.sound);
	if (!g_spawn_sync (NULL, (gchar **) join, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &status, NULL)
	    || !g_spawn_check_wait_status (status, NULL))
		g_printerr ("hammers: the pictures are in %s and the sound in %s\n", silent, heard);
	else
	{
		(void) remove (silent);
		(void) remove (heard);
	}
	g_print ("%u pictures in %.0f s\n", film.frames, (g_get_monotonic_time () - start) * 1e-6);
	g_array_unref (film.sound);
	lrg_world3d_renderer_release (film.renderer);
	g_clear_object (&film.renderer);
	g_clear_object (&film.whole);
	g_clear_object (&film.window);
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = g_option_context_new ("- what a hammer and a nail do to each other");
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *film = NULL;
	gint                      part = 0;
	gint                      only = 0;
	gint                      width = 1280;
	gint                      height = 720;
	gboolean                  license = FALSE;
	const GOptionEntry        entries[] = {
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film with sound (needs ffmpeg)", "FILE" },
		{ "part", 'p', 0, G_OPTION_ARG_INT, &part, "1 hammers, 2 nails, 3 driven home (default: all)", "N" },
		{ "only", 'n', 0, G_OPTION_ARG_INT, &only, "Of that part only this one", "N" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "Of the film (default: 1280)", "PIXELS" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "Of the film (default: 720)", "PIXELS" },
		{ "license", 'l', 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context, "Run it from the examples directory.\n\nExamples:\n  hammers\n  hammers --film /tmp/hammers.mp4\n  hammers --film /tmp/ice.mp4 --part 1 --only 1\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("hammers: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("hammers: %s\n", error->message);
		return 1;
	}
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	width = CLAMP (width, 320, 7680) / 2 * 2;
	height = CLAMP (height, 180, 4320) / 2 * 2;
	return film != NULL ? make_film (film, part, (guint) MAX (only, 0), width, height) : print_table ();
}
