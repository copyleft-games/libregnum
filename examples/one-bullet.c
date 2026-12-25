/* one-bullet.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One bullet, five materials, three thicknesses of each.  What happens to a panel is
 * asked of what it is made of, how thick it is and what hits it; no material has a
 * rule of its own.  data/failure/range.rlevel says "pine", "concrete" and no more.
 *
 *   one-bullet                       what happens to each panel, as text
 *   one-bullet --window              shoot: arrows choose a panel, space fires
 *   one-bullet --film FILE.mp4       each shot at real speed, then slowly from both
 *                                    sides, then what is left, whole and sawn through
 *   one-bullet --film FILE.mp4 --part N   one of its six parts
 *   one-bullet --pictures DIR        one picture of each panel from each side
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const gchar *license_text =
	"one-bullet - what one bullet does to five materials\n"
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
#define N_PANELS   (15)
#define N_WALLS    (5)
#define PITCH      (0.7f)
#define EYE        (1.25f)
#define WALLS_X    (8.5f)
#define WALLS_Z    (2.0f)
#define SPEED      (360.0)          /* m/s as it hits, 9 mm Luger */
#define FULL_SCALE (134.0)          /* dB of a full sample */

static const gchar *const materials[5] = { "Pine", "Mild steel", "Concrete", "Window glass", "Rubber" };
static const gdouble      millimetres[N_PANELS] = { 20, 80, 200, 1, 3, 6, 25, 45, 100, 4, 10, 20, 10, 50, 150 };

typedef struct
{
	LrgWorld3D            *world;
	LrgLevel              *level;
	LrgEntity3D           *muzzle;
	LrgAirGunComponent    *gun;
	LrgAirFreeField       *field;
	LrgFailureComponent   *panels[N_PANELS];
	LrgFailureComponent   *walls[N_WALLS];
	LrgFailureMark         marks[N_PANELS];
	LrgFailureMark         through[N_WALLS];
	gboolean               shot[N_PANELS];
	LrgEntity3D           *bullet;
	LrgAssetManager       *assets;
	LrgEntity3D           *lamps[2];         /* one for each side, they go along */
	LrgEntity3D           *rulers[2];
	LrgEntity3D           *found;            /* the bullet that was picked up */
	LrgEntity3D           *splash;           /* lead on what stopped it */
	LrgEntity3D           *sawn[2];          /* half a panel, and the face the saw left */
	LrgEntity3D           *slug[3];          /* half a bullet, its jacket and its lead */
} Range;

/* ==========================================================================
 * The level
 * ========================================================================== */

static void
on_struck (LrgFailureComponent  *panel,
           const LrgFailureMark *mark,
           const gfloat         *point,
           const gfloat         *way,
           Range                *range)
{
	guint i;

	for (i = 0; i < N_PANELS; i++)
		if (range->panels[i] == panel && !range->shot[i])
		{
			range->marks[i] = *mark;
			range->shot[i] = TRUE;
		}
	for (i = 0; i < N_WALLS; i++)
		if (range->walls[i] == panel)
			range->through[i] = *mark;
}

/* The blast of the pistol and the crack of the bullet are some 130 dB here and would
 * hide what the panels say. */
static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *sound,
          Range          *range)
{
	const LrgAirPulseKind kind = lrg_air_pulse_get_kind (sound);

	if (kind != LRG_AIR_PULSE_MUZZLE && kind != LRG_AIR_PULSE_CRACK && kind != LRG_AIR_PULSE_ACTION)
		(void) lrg_air_free_field_play (range->field, sound);
}

static LrgFailureComponent *
find_panel (Range       *range,
            const gchar *name)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_name (range->world, name);
	LrgComponent *panel = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_FAILURE_COMPONENT) : NULL;

	if (panel == NULL)
		return NULL;
	g_signal_connect (panel, "struck", G_CALLBACK (on_struck), range);
	return LRG_FAILURE_COMPONENT (panel);
}

/* 9 mm full metal jacket with a round nose along -z, of the size it has */
static LrgMeshData *
make_bullet (gdouble width,
             gdouble length)
{
	LrgMeshData  *mesh = lrg_mesh_data_new ();
	const guint   around = 24;
	const guint   along = 14;
	const gdouble r = 0.5 * width;
	const gdouble nose = MIN (0.6 * length, 1.1 * width);
	guint         i;
	guint         k;

	for (i = 0; i <= along; i++)
	{
		/* the base, the body, the nose as half an ellipse with its tip at 0 */
		const gdouble t = i < 2 ? 0.0 : (gdouble) (i - 2) / (along - 2);
		const gdouble z = i < 2 ? length : nose * (1.0 - sin (0.5 * G_PI * t));
		const gdouble rr = i == 0 ? 0.0 : r * cos (0.5 * G_PI * t);

		for (k = 0; k <= around; k++)
		{
			const gdouble a = 2.0 * G_PI * k / around;

			(void) lrg_mesh_data_add_vertex (mesh, (gfloat) (rr * cos (a)), (gfloat) (rr * sin (a)), (gfloat) z);
		}
	}
	for (i = 0; i < along; i++)
		for (k = 0; k < around; k++)
		{
			const guint a = i * (around + 1u) + k;

			lrg_mesh_data_add_triangle (mesh, a, a + 1u, a + around + 1u);
			lrg_mesh_data_add_triangle (mesh, a + 1u, a + around + 2u, a + around + 1u);
		}
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	return mesh;
}

static gboolean
open_range (Range   *range,
            GError **error)
{
	g_autoptr(LrgAirMaterial) ground = lrg_air_material_new_preset ("concrete");
	g_autoptr(LrgShotProfile) profile = lrg_shot_profile_new_preset ("pistol-9mm");
	guint                     i;

	memset (range, 0, sizeof *range);
	range->world = lrg_world3d_new ();
	range->level = lrg_level_load_world3d ("data/failure/range.rlevel", range->world, error);
	if (range->level == NULL)
		return FALSE;
	range->muzzle = lrg_world3d_find_by_name (range->world, "Gun");
	range->gun = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (range->muzzle, LRG_TYPE_AIR_GUN_COMPONENT));
	/* so fast that 360 m/s are left 8 m on */
	lrg_shot_profile_set (profile, "bullet-speed", SPEED * exp (8.0 / lrg_shot_profile_get (profile, "bullet-reach")));
	lrg_air_gun_component_set_shot_profile (range->gun, profile);
	range->field = lrg_air_free_field_new ();
	lrg_air_free_field_set_ground (range->field, 0.0f, ground);
	g_signal_connect (lrg_air_sound_bus_get (range->world), "sound", G_CALLBACK (on_sound), range);
	for (i = 0; i < N_PANELS + N_WALLS; i++)
	{
		g_autofree gchar    *name = i < N_PANELS ? g_strdup_printf ("Panel %02u", i + 1u) : g_strdup_printf ("Wall %u", i - N_PANELS + 1u);
		LrgFailureComponent *panel = find_panel (range, name);

		if (panel == NULL)
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "there is no %s", name);
			return FALSE;
		}
		if (i < N_PANELS)
			range->panels[i] = panel;
		else
			range->walls[i - N_PANELS] = panel;
	}
	/* what a break lays open looks like the inside of such a thing */
	{
		static const gchar *const inside[5] = { "pine-inside.texture.yaml", "steel-inside.rmat", "concrete-inside.texture.yaml", NULL, "rubber-inside.rmat" };

		range->assets = lrg_asset_manager_new ();
		lrg_asset_manager_add_search_path (range->assets, "data/failure");
		for (i = 0; i < N_PANELS; i++)
			if (inside[i / 3u] != NULL)
			{
				g_autoptr(GError) wrong = NULL;
				LrgMaterial      *look = lrg_asset_manager_load_material (range->assets, inside[i / 3u], &wrong);

				if (look == NULL)
					g_printerr ("one-bullet: %s\n", wrong->message);
				g_object_set (range->panels[i], "inside-material", look, NULL);
			}
	}
	lrg_world3d_step (range->world, 1.0f / 60.0f);
	return TRUE;
}

static void
close_range (Range *range)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		g_clear_object (&range->lamps[i]);
		g_clear_object (&range->rulers[i]);
		g_clear_object (&range->sawn[i]);
	}
	for (i = 0; i < G_N_ELEMENTS (range->slug); i++)
		g_clear_object (&range->slug[i]);
	g_clear_object (&range->found);
	g_clear_object (&range->splash);
	g_clear_object (&range->assets);
	g_clear_object (&range->bullet);
	g_clear_object (&range->level);
	g_clear_object (&range->world);
	g_clear_object (&range->field);
}

static void
listen_at (Range        *range,
           const gfloat *ear)
{
	lrg_air_sound_bus_set_listener (lrg_air_sound_bus_get (range->world), ear);
	lrg_air_free_field_set_listener (range->field, ear);
}

static gfloat
panel_x (guint i)
{
	return ((gfloat) i - 7.0f) * PITCH;
}

/* where it is hit: not all in the middle, as no hand does it */
static void
aim_of (guint   i,
        gfloat *out)
{
	out[0] = panel_x (i) + 0.03f * (gfloat) sin (i * 2.1);
	out[1] = EYE + 0.02f * (gfloat) cos (i * 1.7);
	out[2] = 0.0f;
}

static void
fire_at (Range        *range,
         const gfloat *at)
{
	const gfloat muzzle[3] = { at[0], at[1], at[2] + 8.0f };

	lrg_entity3d_set_position (range->muzzle, muzzle);
	lrg_air_gun_component_reload (range->gun);
	(void) lrg_air_gun_component_fire (range->gun, 1, 0.0);
}

/* The level goes on by @seconds in one step. */
static void
advance (Range   *range,
         gdouble  seconds)
{
	lrg_world3d_set_fixed_step (range->world, (gfloat) seconds);
	lrg_world3d_step (range->world, (gfloat) seconds);
}

/* Fires, and gives the pistol the time it needs for the next one. */
static void
fire_and_wait (Range        *range,
               const gfloat *at)
{
	guint k;

	fire_at (range, at);
	for (k = 0; k < 6; k++)
		advance (range, 1.0 / 60.0);
}

/* Shoots the bullet of the film to @at (its nose), or takes it away. */
static void
show_bullet (Range        *range,
             const gfloat *at,
             gdouble       wide,
             gdouble       length)
{
	const gfloat scale[3] = { (gfloat) (wide / 0.00901), (gfloat) (wide / 0.00901), (gfloat) (length / 0.015) };

	if (range->bullet == NULL && at != NULL)
	{
		g_autoptr(LrgMeshData)              mesh = make_bullet (0.00901, 0.015);
		g_autoptr(LrgMeshRendererComponent) looks = lrg_mesh_renderer_component_new_mesh_data (mesh);
		g_autoptr(LrgMaterial)              copper = lrg_material_new ();

		lrg_material_set_base_color (copper, 0.72f, 0.43f, 0.24f, 1.0f);
		lrg_material_set_metallic (copper, 1.0f);
		lrg_material_set_roughness (copper, 0.35f);
		lrg_mesh_renderer_component_set_material (looks, G_OBJECT (copper));
		range->bullet = lrg_entity3d_new_with_name ("Flying bullet");
		lrg_entity3d_add_component (range->bullet, LRG_COMPONENT (looks));
	}
	if (range->bullet == NULL)
		return;
	if (at != NULL)
	{
		lrg_entity3d_set_position (range->bullet, at);
		lrg_entity3d_set_scale (range->bullet, scale);
		if (lrg_entity3d_get_world (range->bullet) == NULL)
			lrg_world3d_add_entity (range->world, range->bullet);
	}
	else if (lrg_entity3d_get_world (range->bullet) != NULL)
		(void) lrg_world3d_remove_entity (range->world, range->bullet);
}

/* ==========================================================================
 * Words
 * ========================================================================== */

/* What happened, in the words of the numbers. */
static gchar *
tell (const LrgFailureMark *mark,
      gboolean              shot)
{
	if (!shot)
		return g_strdup ("held, no trace");
	switch (mark->way)
	{
	case LRG_FAILURE_WAY_DENT:
		return g_strdup_printf ("stopped: a dent %.1f mm deep, the bullet %.0f mm wide", 1e3 * mark->dent_depth, 1e3 * mark->diameter_out);
	case LRG_FAILURE_WAY_HOLE:
		if (mark->petals > 0)
			return g_strdup_printf ("through at %.0f m/s: a hole of %.0f mm, %u petals", mark->speed_out, 2e3 * mark->open_radius, mark->petals);
		return g_strdup_printf ("through at %.0f m/s: closes again but for %.1f mm", mark->speed_out, 2e3 * mark->open_radius);
	case LRG_FAILURE_WAY_SPLINTER:
		if (mark->through)
			return g_strdup_printf ("through at %.0f m/s: splinters %.0f mm along the grain", mark->speed_out, 1e3 * mark->split_length);
		return g_strdup_printf ("stopped after %.0f mm", 1e3 * mark->depth);
	case LRG_FAILURE_WAY_CRATER:
		if (mark->through)
			return g_strdup_printf ("through at %.0f m/s: craters of %.0f and %.0f mm", mark->speed_out, 2e3 * mark->crater_radius, 2e3 * mark->scab_radius);
		if (mark->scab_depth > 0.0)
			return g_strdup_printf ("stopped: but %.0f g break off behind", 1e3 * mark->back_mass);
		return g_strdup_printf ("stopped: a crater %.0f mm wide", 2e3 * mark->crater_radius);
	case LRG_FAILURE_WAY_CRACK:
	case LRG_FAILURE_WAY_SHATTER:
		if (mark->through)
			return g_strdup_printf ("through at %.0f m/s: a cone of %.0f mm, %u cracks", mark->speed_out, 2e3 * mark->exit_radius, mark->cracks);
		return g_strdup_printf ("stopped: crushed %.0f mm wide, %u cracks", 2e3 * mark->crater_radius, mark->cracks);
	default:
		return g_strdup ("held");
	}
}

/* What others measured or reckon for the same, worked out by their rules for 9 mm of 8 g
 * at 360 m/s: UFC 4-023-07, equations 5-4, 5-7 to 5-9. */
static gchar *
published (guint i)
{
	const gdouble t = millimetres[i];

	switch (i / 3u)
	{
	case 0:
		return g_strdup (t <= 100.0 ? "Measured: goes through 100 mm of fir at 331 m/s (DAAAM 2022)"
		                            : "Measured: 120 to 160 mm into spruce at 312 m/s (BioResources)");
	case 1:
	{
		const gdouble limit = 1.1275 * pow (t / 9.0, 0.8) * 27.0 * log10 (130.0) / sqrt (0.008);

		return limit < SPEED ? g_strdup_printf ("Rule from tests: through at %.0f m/s (UFC 4-023-07)", sqrt (SPEED * SPEED - limit * limit))
		                     : g_strdup_printf ("Rule from tests: stops up to %.0f m/s (UFC 4-023-07)", limit);
	}
	case 2:
	{
		const gdouble deep = 56.6 * pow (0.008 / 729.0, 0.075) * 0.91 * 0.008 * pow (SPEED, 1.8) / (81.0 * sqrt (33.0)) * pow (9.0 / 19.0, 0.15) + 9.0;
		const gdouble whole = 1.239 * deep + 1.132 * 9.0;
		const gdouble quiet = 1.375 * deep + 2.0 * 9.0;

		if (t < whole)
			return g_strdup_printf ("Rule from tests: through at %.0f m/s (UFC 4-023-07)", SPEED * pow (1.0 - t / whole, 0.733));
		return g_strdup_printf ("Rule from tests: %.0f mm stop it, %.0f do not break off behind (UFC 4-023-07)", whole, quiet);
	}
	case 3:
		return g_strdup ("No measurement found for 9 mm on plain glass");
	default:
		return g_strdup ("No measurement found for 9 mm on rubber");
	}
}

static int
print_table (void)
{
	g_autoptr(GError) error = NULL;
	Range             range;
	guint             i;

	if (!open_range (&range, &error))
	{
		g_printerr ("one-bullet: %s\n", error->message);
		return 1;
	}
	g_print ("9 mm Luger, 8.0 g, %.0f m/s, on panels of 50 x 50 cm held at their edges\n\n", SPEED);
	for (i = 0; i < N_PANELS; i++)
	{
		gfloat at[3];

		aim_of (i, at);
		fire_and_wait (&range, at);
		{
			g_autofree gchar *words = tell (&range.marks[i], range.shot[i]);
			g_autofree gchar *others = published (i);

			g_print ("%-13s %4.0f mm  %-58s %s\n", materials[i / 3u], millimetres[i], words, others);
		}
	}
	{
		const gfloat at[3] = { WALLS_X, EYE, WALLS_Z };
		static const gchar *const names[N_WALLS] = { "12.5 mm of plasterboard", "1 mm of steel", "20 mm of pine", "4 mm of glass", "60 mm of concrete" };

		fire_and_wait (&range, at);
		g_print ("\nOne bullet, one wall behind the other:\n");
		for (i = 0; i < N_WALLS; i++)
		{
			g_autofree gchar *words = tell (&range.through[i], range.through[i].energy_in > 0.0);

			g_print ("%-24s %4.0f J in  %s\n", names[i], range.through[i].energy_in, words);
		}
	}
	close_range (&range);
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
	GrlRenderTexture   *sides[2];
	LrgWorld3DRenderer *renderers[2];
	Font                large;
	Font                small;
} Stage;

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

static gboolean
open_stage (Stage *stage,
            gint   width,
            gint   height)
{
	guint i;

	memset (stage, 0, sizeof *stage);
	stage->width = width;
	stage->height = height;
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	stage->window = grl_window_new (640, 360, "one-bullet");
	if (!IsWindowReady ())
		return FALSE;
	stage->whole = grl_render_texture_new (width, height);
	for (i = 0; i < 2; i++)
	{
		stage->sides[i] = grl_render_texture_new (width / 2, height);
		stage->renderers[i] = lrg_world3d_renderer_new ();
		lrg_world3d_renderer_set_base_dir (stage->renderers[i], "data/failure");
	}
	stage->large = load_font (height * 40 / 1080);
	stage->small = load_font (height * 28 / 1080);
	return TRUE;
}

static void
close_stage (Stage *stage)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		if (stage->renderers[i] != NULL)
			lrg_world3d_renderer_release (stage->renderers[i]);
		g_clear_object (&stage->renderers[i]);
		g_clear_object (&stage->sides[i]);
	}
	g_clear_object (&stage->whole);
	g_clear_object (&stage->window);
}

static LrgCamera3D *
look (const gfloat *eye,
      const gfloat *target,
      gfloat        fov)
{
	LrgCamera3D *camera = lrg_camera3d_new ();

	lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
	lrg_camera3d_set_target_xyz (camera, target[0], target[1], target[2]);
	lrg_camera3d_set_fovy (camera, fov);
	return camera;
}

static void
put_texture (GrlRenderTexture *from,
             gfloat            x,
             gfloat            width,
             gfloat            height)
{
	g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (from);
	const Texture2D      *t = grl_texture_get_handle (texture);

	/* a picture that was drawn stands on its head */
	DrawTexturePro (*t, (Rectangle) { 0.0f, 0.0f, (gfloat) t->width, -(gfloat) t->height }, (Rectangle) { x, 0.0f, width, height },
	                (Vector2) { 0.0f, 0.0f }, 0.0f, WHITE);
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

/* One picture of one or two cameras with words under it. */
static void
draw (Stage       *stage,
      Range       *range,
      LrgCamera3D *left,
      LrgCamera3D *right,
      const gchar *title,
      const gchar *what,
      const gchar *others,
      const gchar *how,
      gboolean     cut)
{
	const gfloat unit = (gfloat) stage->height / 1080.0f;
	const Color  white = { 246, 243, 236, 255 };
	const Color  grey = { 206, 204, 198, 255 };
	gfloat       w = (gfloat) stage->width;
	gfloat       h = (gfloat) stage->height;
	guint        i;

	grl_window_begin_drawing (stage->window);
	for (i = 0; i < (right != NULL ? 2u : 1u); i++)
	{
		if (cut)
			lrg_world3d_renderer_reset_history (stage->renderers[i]);
		(void) lrg_world3d_renderer_render (stage->renderers[i], range->world, i == 0 ? left : right, right != NULL ? stage->sides[i] : stage->whole, 0, 0);
		rlDrawRenderBatchActive ();
	}
	grl_render_texture_begin (stage->whole);
	if (right != NULL)
	{
		put_texture (stage->sides[0], 0.0f, 0.5f * w, h);
		put_texture (stage->sides[1], 0.5f * w, 0.5f * w, h);
		DrawRectangle ((gint) (0.5f * w) - 1, 0, 3, (gint) h, (Color) { 16, 17, 19, 255 });
		write_line (stage->small, "from the front", 32.0f * unit, 24.0f * unit, 28.0f * unit, white);
		write_line (stage->small, "from behind", 0.5f * w + 32.0f * unit, 24.0f * unit, 28.0f * unit, white);
	}
	DrawRectangle (0, (gint) (h - 142.0f * unit), (gint) w, (gint) (142.0f * unit) + 1, (Color) { 14, 15, 17, 205 });
	write_line (stage->large, title, 32.0f * unit, h - 126.0f * unit, 40.0f * unit, white);
	if (what != NULL)
		write_line (stage->large, what, 520.0f * unit, h - 126.0f * unit, 40.0f * unit, white);
	if (others != NULL)
		write_line (stage->small, others, 520.0f * unit, h - 64.0f * unit, 28.0f * unit, grey);
	if (how != NULL)
		write_line (stage->small, how, 32.0f * unit, h - 64.0f * unit, 28.0f * unit, grey);
	rlDrawRenderBatchActive ();
	grl_render_texture_end (stage->whole);
}

static Image
take (Stage *stage)
{
	g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (stage->whole);

	return LoadImageFromTexture (*(const Texture2D *) grl_texture_get_handle (texture));
}

static gboolean
save_picture (Stage       *stage,
              const gchar *path)
{
	Image    image = take (stage);
	gboolean good;

	ImageFlipVertical (&image);
	ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
	good = ExportImage (image, path);
	UnloadImage (image);
	return good;
}

/* the camera on panel @i, from the side of the gun or from behind */
static LrgCamera3D *
look_at_panel (gdouble  i,
               gboolean behind,
               gdouble  near_by)
{
	const gfloat  x = ((gfloat) i - 7.0f) * PITCH;
	const guint   one = (guint) CLAMP (floor (i), 0.0, N_PANELS - 1.0);
	const guint   two = MIN (one + 1u, N_PANELS - 1u);
	const gdouble t = i - floor (i);
	const gfloat  thick = (gfloat) (1e-3 * ((1.0 - t) * millimetres[one] + t * millimetres[two]));
	gfloat        eye[3];
	gfloat        target[3] = { x, EYE - 0.02f, behind ? -thick : 0.0f };

	eye[0] = x + (behind ? 0.34f : -0.34f) * (gfloat) near_by;
	eye[1] = EYE + 0.10f * (gfloat) near_by;
	eye[2] = behind ? -thick - 0.72f * (gfloat) near_by : 0.72f * (gfloat) near_by;
	return look (eye, target, 40.0f);
}

static int
write_pictures (const gchar *directory,
                gint         width,
                gint         height)
{
	g_autoptr(GError) error = NULL;
	Range             range;
	Stage             stage;
	guint             i;
	guint             k;

	if (!open_stage (&stage, width, height))
		return 1;
	if (!open_range (&range, &error))
	{
		g_printerr ("one-bullet: %s\n", error->message);
		return 1;
	}
	g_mkdir_with_parents (directory, 0755);
	for (i = 0; i < N_PANELS; i++)
	{
		gfloat at[3];

		aim_of (i, at);
		fire_and_wait (&range, at);
	}
	for (k = 0; k < 180; k++)
		advance (&range, 1.0 / 60.0);
	for (i = 0; i < N_PANELS; i++)
	{
		g_autoptr(LrgCamera3D) left = look_at_panel (i, FALSE, 0.45);
		g_autoptr(LrgCamera3D) right = look_at_panel (i, TRUE, 0.45);
		g_autofree gchar      *title = g_strdup_printf ("%s, %.0f mm", materials[i / 3u], millimetres[i]);
		g_autofree gchar      *what = tell (&range.marks[i], range.shot[i]);
		g_autofree gchar      *others = published (i);
		g_autofree gchar      *path = g_strdup_printf ("%s/panel-%02u.png", directory, i + 1u);

		for (k = 0; k < 14; k++)
		{
			draw (&stage, &range, left, right, title, what, others, "9 mm, 8 g, 360 m/s", k == 0);
			if (k == 13)
				(void) save_picture (&stage, path);
			grl_window_end_drawing (stage.window);
		}
	}
	close_range (&range);
	close_stage (&stage);
	return 0;
}

/* ==========================================================================
 * The film
 * ========================================================================== */

typedef struct
{
	Stage   *stage;
	FILE    *pipe;
	GArray  *sound;          /* gfloat, mono */
	guint    frames;
} Film;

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

/* A sixtieth of a second of the film has passed; the level went on by @seconds.  Sound
 * is heard while both are the same: slowed 200 times it is below all hearing. */
static void
keep_frame (Film    *film,
            Range   *range,
            gdouble  seconds)
{
	const guint   n = RATE / 60;
	const guint   samples = (guint) floor (seconds * RATE + 0.5);
	gfloat        heard[RATE / 60];
	const gdouble gain = 1.0 / (20e-6 * pow (10.0, FULL_SCALE / 20.0));
	guint         i;

	memset (heard, 0, sizeof heard);
	if (samples > 0)
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (range->field), heard, MIN (samples, n), 1, RATE);
	for (i = 0; i < n; i++)
	{
		gfloat v = seconds > 0.9 / 60.0 ? (gfloat) (heard[i] * gain) : 0.0f;

		/* 1 of the field is a pascal; what is louder than full scale bends over */
		v = v > 0.8f || v < -0.8f ? (v > 0.0f ? 1.0f : -1.0f) * (0.8f + 0.2f * tanhf ((fabsf (v) - 0.8f) / 0.2f)) : v;
		g_array_append_val (film->sound, v);
	}
	if (film->pipe != NULL)
	{
		Image image = take (film->stage);

		(void) fwrite (image.data, 4, (gsize) image.width * (gsize) image.height, film->pipe);
		UnloadImage (image);
	}
	grl_window_end_drawing (film->stage->window);
	film->frames++;
}

static gdouble
smooth (gdouble t)
{
	t = CLAMP (t, 0.0, 1.0);
	return t * t * (3.0 - 2.0 * t);
}

/* ---- what stands beside a panel ---- */

/* a thing with a mesh of its own and nothing else to it */
static LrgEntity3D *
add_thing (Range       *range,
           const gchar *name,
           LrgMeshData *mesh,
           LrgMaterial *look)
{
	LrgEntity3D                        *entity = lrg_entity3d_new_with_name (name);
	g_autoptr(LrgMeshRendererComponent) looks = lrg_mesh_renderer_component_new_mesh_data (mesh);
	g_autoptr(LrgAirSurfaceComponent)   surface = lrg_air_surface_component_new (NULL);

	lrg_mesh_renderer_component_set_material (looks, G_OBJECT (look));
	/* no wall for the sound */
	lrg_air_surface_component_set_solid (surface, FALSE);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (looks));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (surface));
	lrg_world3d_add_entity (range->world, entity);
	return entity;
}

static void
take_away (Range        *range,
           LrgEntity3D **thing)
{
	if (*thing == NULL)
		return;
	if (lrg_entity3d_get_world (*thing) != NULL)
		(void) lrg_world3d_remove_entity (range->world, *thing);
	g_clear_object (thing);
}

/* a plate @w by @h, seen from +z, its picture on it */
static LrgMeshData *
make_card (gfloat w,
           gfloat h)
{
	const gfloat corners[4][2] = { { -0.5f, -0.5f }, { 0.5f, -0.5f }, { 0.5f, 0.5f }, { -0.5f, 0.5f } };
	LrgMeshData *mesh = lrg_mesh_data_new ();
	gfloat       uvs[8];
	guint        i;

	for (i = 0; i < 4; i++)
	{
		(void) lrg_mesh_data_add_vertex (mesh, corners[i][0] * w, corners[i][1] * h, 0.0f);
		uvs[2u * i] = corners[i][0] + 0.5f;
		uvs[2u * i + 1u] = 0.5f - corners[i][1];
	}
	lrg_mesh_data_add_quad (mesh, 0, 1, 2, 3);
	(void) lrg_mesh_data_set_uvs (mesh, uvs, 8);
	lrg_mesh_data_compute_normals (mesh, 10.0f);
	return mesh;
}

/* thirty centimetres of folding rule: marks each 5 mm, numbers each centimetre */
static LrgMaterial *
make_ruler_look (void)
{
	LrgMaterial          *look = lrg_material_new ();
	Image                 image = GenImageColor (2400, 200, (Color) { 236, 196, 58, 255 });
	Font                  font = LoadFontEx ("/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf", 60, NULL, 0);
	g_autoptr(GrlTexture) texture = NULL;
	guint                 i;

	/* no millimetres: they are finer than the pixels of the film, and flicker */
	for (i = 0; i <= 300; i += 5)
	{
		const gint x = (gint) (i * 8);
		const gint high = i % 10u == 0 ? 92 : 58;

		ImageDrawRectangle (&image, x - (i % 10u == 0 ? 4 : 3), 0, i % 10u == 0 ? 9 : 6, high, (Color) { 24, 22, 18, 255 });
	}
	for (i = 1; i < 30; i++)
	{
		g_autofree gchar *text = g_strdup_printf ("%u", i);
		const Vector2     size = MeasureTextEx (font, text, 60.0f, 0.0f);

		ImageDrawTextEx (&image, font, text, (Vector2) { (gfloat) (i * 80) - 0.5f * size.x, 112.0f }, 60.0f, 0.0f, i % 10u == 0 ? (Color) { 176, 24, 20, 255 } : (Color) { 24, 22, 18, 255 });
	}
	/* through a file: that is how a picture becomes a texture of the engine */
	{
		g_autofree gchar *path = g_build_filename (g_get_tmp_dir (), "one-bullet-rule.png", NULL);

		if (ExportImage (image, path))
			texture = grl_texture_new_from_file (path);
		(void) remove (path);
	}
	UnloadImage (image);
	UnloadFont (font);
	lrg_material_set_texture (look, LRG_MATERIAL_SLOT_ALBEDO, texture);
	lrg_material_set_roughness (look, 0.55f);
	lrg_material_set_metallic (look, 0.0f);
	return look;
}

static gdouble
thickness_of (guint i)
{
	return 1e-3 * millimetres[i];
}

/* Lamps low over both faces, so that a dent of a millimetre throws a shadow, and a rule
 * under the place that is hit. */
static void
stand_beside (Range        *range,
              guint         i,
              const gfloat *at)
{
	const gfloat thick = (gfloat) thickness_of (i);
	guint        side;

	for (side = 0; side < 2; side++)
	{
		const gfloat sign = side == 0 ? 1.0f : -1.0f;
		const gfloat face = side == 0 ? 0.0f : -thick;
		const gfloat lamp[3] = { at[0] - sign * 0.62f, at[1] + 0.42f, face + sign * 0.13f };
		const gfloat rule[3] = { at[0] + sign * 0.02f, at[1] - 0.062f, face + sign * 0.0025f };
		const gfloat turned[3] = { 0.0f, side == 0 ? 0.0f : (gfloat) G_PI, 0.0f };

		if (range->lamps[side] == NULL)
		{
			g_autoptr(LrgLightComponent) light = lrg_light_component_new ();

			range->lamps[side] = lrg_entity3d_new_with_name ("Lamp");
			g_object_set (light, "kind", LRG_LIGHT3D_POINT, "intensity", side == 0 ? 2.6f : 2.6f, "range", 5.0f, NULL);
			lrg_entity3d_add_component (range->lamps[side], LRG_COMPONENT (light));
			lrg_world3d_add_entity (range->world, range->lamps[side]);
		}
		if (range->rulers[side] == NULL)
		{
			g_autoptr(LrgMeshData) card = make_card (0.30f, 0.025f);
			g_autoptr(LrgMaterial) look = make_ruler_look ();

			range->rulers[side] = add_thing (range, "Rule", card, look);
		}
		lrg_entity3d_set_position (range->lamps[side], lamp);
		lrg_entity3d_set_position (range->rulers[side], rule);
		lrg_entity3d_set_rotation_euler (range->rulers[side], turned);
	}
}

/* Lead on a face that stopped a bullet: a thin grey smear that lies in the dent, thinner
 * and torn at its edge. */
static void
splash_lead (Range                *range,
             const gfloat         *at,
             const LrgFailureMark *mark)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMaterial) lead = lrg_material_new ();
	const guint            around = 96;
	const guint            rings = 10;
	guint                  i;
	guint                  k;

	for (i = 0; i <= rings; i++)
		for (k = 0; k <= around; k++)
		{
			const gdouble a = 2.0 * G_PI * k / around;
			const gdouble t = (gdouble) i / rings;
			const gdouble edge = 1.0 + 0.07 * sin (3.0 * a + 1.0) + 0.05 * sin (7.0 * a + 2.0) + 0.05 * t * sin (23.0 * a + 2.0 * sin (5.0 * a));
			const gdouble r = 0.5 * mark->diameter_out * edge * t;
			const gdouble q = MIN (r / MAX (mark->dent_radius, 1e-6), 1.0);
			/* the shape of a dent, as the panel has it */
			const gdouble deep = mark->dent_depth * (0.4 * pow (1.0 - q * q, 2.0) + 0.6 * pow (1.0 - q, 3.0) * (1.0 + 1.5 * q));

			(void) lrg_mesh_data_add_vertex (mesh, (gfloat) (r * cos (a)), (gfloat) (r * sin (a)), (gfloat) (0.00025 * (1.0 - 0.6 * t) - deep));
		}
	for (i = 0; i < rings; i++)
		for (k = 0; k < around; k++)
		{
			const guint a = i * (around + 1u) + k;

			lrg_mesh_data_add_triangle (mesh, a, a + around + 1u, a + 1u);
			lrg_mesh_data_add_triangle (mesh, a + 1u, a + around + 1u, a + around + 2u);
		}
	lrg_mesh_data_compute_normals (mesh, 60.0f);
	lrg_material_set_base_color (lead, 0.2f, 0.2f, 0.215f, 1.0f);
	lrg_material_set_metallic (lead, 0.3f);
	lrg_material_set_roughness (lead, 0.7f);
	range->splash = add_thing (range, "Lead", mesh, lead);
	lrg_entity3d_set_position (range->splash, at);
}

/* A dent of a millimetre is seen by a lamp that is all but in the plane of the panel, and
 * by no other light. */
static void
light_low (Range        *range,
           guint         i,
           const gfloat *at)
{
	const gfloat thick = (gfloat) thickness_of (i);
	LrgEntity3D *sun = lrg_world3d_find_by_name (range->world, "Sun");
	guint        side;

	if (sun != NULL)
		lrg_light_component_set_intensity (LRG_LIGHT_COMPONENT (lrg_entity3d_get_component (sun, LRG_TYPE_LIGHT_COMPONENT)), 0.05f);
	for (side = 0; side < 2; side++)
	{
		const gfloat lamp[3] = { at[0] + (side == 0 ? -0.42f : 0.42f), at[1] + 0.16f, side == 0 ? 0.045f : -thick - 0.045f };

		lrg_entity3d_set_position (range->lamps[side], lamp);
		lrg_light_component_set_intensity (LRG_LIGHT_COMPONENT (lrg_entity3d_get_component (range->lamps[side], LRG_TYPE_LIGHT_COMPONENT)), 7.0f);
	}
}

/* The bullet that dropped, as it was picked up: a disc with a rim, on the rule. */
static void
show_found (Range                *range,
            const LrgFailureMark *mark,
            const gfloat         *at)
{
	const gfloat           lies[3] = { 0.0f, -1.15f, 0.0f };
	g_autoptr(LrgMeshData) mesh = make_bullet (mark->diameter_out, MAX (mark->length_out, 0.004));
	g_autoptr(LrgMaterial) copper = lrg_material_new ();
	const gfloat           place[3] = { at[0] + 0.055f, at[1] - 0.049f + 0.5f * (gfloat) mark->diameter_out, 0.006f };

	lrg_material_set_base_color (copper, 0.62f, 0.42f, 0.28f, 1.0f);
	lrg_material_set_metallic (copper, 0.9f);
	lrg_material_set_roughness (copper, 0.45f);
	range->found = add_thing (range, "Bullet that was found", mesh, copper);
	lrg_entity3d_set_position (range->found, place);
	lrg_entity3d_set_rotation_euler (range->found, lies);
}

/* ---- a panel sawn through ---- */

typedef struct
{
	gdouble y;
	gdouble z;
} Crossing;

static gint
compare_crossings (gconstpointer a,
                   gconstpointer b)
{
	const gdouble l = *(const gdouble *) a;
	const gdouble r = *(const gdouble *) b;

	return l < r ? -1 : l > r;
}

/* What lies at x < @cut of a mesh, and the face the saw left, as a mesh of its own. */
static LrgMeshData *
saw (const LrgMeshData *mesh,
     gdouble            cut,
     LrgMeshData      **out_face)
{
	LrgMeshData       *half = lrg_mesh_data_new ();
	LrgMeshData       *face = lrg_mesh_data_new ();
	gsize              n_floats;
	const gfloat      *p = lrg_mesh_data_get_positions (mesh, &n_floats);
	const gfloat      *m = lrg_mesh_data_get_normals (mesh, &n_floats);
	const gfloat      *uv = lrg_mesh_data_get_uvs (mesh, &n_floats);
	const gfloat      *light = lrg_mesh_data_get_colors (mesh, &n_floats);
	const guint32     *t = lrg_mesh_data_get_indices (mesh, &n_floats);
	g_autoptr(GArray)  edges = g_array_new (FALSE, FALSE, 2 * sizeof (Crossing));
	g_autoptr(GArray)  positions = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)  normals = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)  uvs = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)  colors = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GPtrArray) parts = g_ptr_array_new_with_free_func ((GDestroyNotify) g_array_unref);
	const guint        rows = 1400;
	guint              part;
	guint              i;
	guint              k;

	for (i = 0; i < 3; i++)
		lrg_mesh_data_set_material_slot_name (half, i, i == 0 ? "skin" : i == 1 ? "inside" : "crack");
	for (part = 0; part < lrg_mesh_data_get_n_submeshes (mesh); part++)
	{
		GArray           *indices = g_array_new (FALSE, FALSE, sizeof (guint32));
		guint             slot = 0;
		gsize             first = 0;
		gsize             n = 0;
		gsize             at;

		g_ptr_array_add (parts, indices);
		(void) lrg_mesh_data_get_submesh (mesh, part, NULL, &slot, &first, &n);
		for (at = first; at + 2u < first + n; at += 3u)
		{
			gfloat   kept[4][9];
			guint    n_kept = 0;

			for (k = 0; k < 3; k++)
			{
				const guint32 a = t[at + k];
				const guint32 b = t[at + (k + 1u) % 3u];
				const gdouble da = p[3u * a] - cut;
				const gdouble db = p[3u * b] - cut;

				if (da < 0.0)
				{
					memcpy (kept[n_kept], p + 3u * a, 12);
					memcpy (kept[n_kept] + 3, m + 3u * a, 12);
					kept[n_kept][6] = uv != NULL ? uv[2u * a] : 0.0f;
					kept[n_kept][7] = uv != NULL ? uv[2u * a + 1u] : 0.0f;
					kept[n_kept][8] = light != NULL ? light[4u * a] : 1.0f;
					n_kept++;
				}
				if ((da < 0.0) != (db < 0.0))
				{
					const gfloat s = (gfloat) (da / (da - db));
					guint        c;

					for (c = 0; c < 8; c++)
					{
						const gfloat va = c < 3 ? p[3u * a + c] : c < 6 ? m[3u * a + c - 3u] : uv != NULL ? uv[2u * a + c - 6u] : 0.0f;
						const gfloat vb = c < 3 ? p[3u * b + c] : c < 6 ? m[3u * b + c - 3u] : uv != NULL ? uv[2u * b + c - 6u] : 0.0f;

						kept[n_kept][c] = va + s * (vb - va);
					}
					kept[n_kept][8] = light != NULL ? light[4u * a] + s * (light[4u * b] - light[4u * a]) : 1.0f;
					n_kept++;
				}
			}
			for (k = 2; k < n_kept; k++)
			{
				const guint32 begin = positions->len / 3u;
				const guint   corner[3] = { 0, k - 1u, k };
				guint         c;

				for (c = 0; c < 3; c++)
				{
					const guint32 index = begin + c;
					const gfloat  l = kept[corner[c]][8];
					const gfloat  color[4] = { l, l, l, 1.0f };

					g_array_append_vals (positions, kept[corner[c]], 3);
					g_array_append_vals (normals, kept[corner[c]] + 3, 3);
					g_array_append_vals (uvs, kept[corner[c]] + 6, 2);
					g_array_append_vals (colors, color, 4);
					g_array_append_val (indices, index);
				}
			}
			/* the two places where the saw went through it */
			{
				Crossing pair[2];
				guint    found = 0;

				for (k = 0; k < 3; k++)
				{
					const guint32 a = t[at + k];
					const guint32 b = t[at + (k + 1u) % 3u];
					const gdouble da = p[3u * a] - cut;
					const gdouble db = p[3u * b] - cut;

					if ((da < 0.0) != (db < 0.0) && found < 2)
					{
						const gdouble s = da / (da - db);

						pair[found].y = p[3u * a + 1u] + s * (p[3u * b + 1u] - p[3u * a + 1u]);
						pair[found].z = p[3u * a + 2u] + s * (p[3u * b + 2u] - p[3u * a + 2u]);
						found++;
					}
				}
				/* cracks are drawn on it and are no part of its shape */
				if (found == 2 && slot != LRG_FAILURE_SHEET_SLOT_CRACK)
					g_array_append_vals (edges, pair, 1);
			}
		}
	}
	/* the corners first: no triangle may name one that is not there */
	(void) lrg_mesh_data_add_vertices (half, (const gfloat *) positions->data, positions->len);
	for (part = 0; part < parts->len; part++)
	{
		const GArray *indices = g_ptr_array_index (parts, part);
		guint         slot = 0;

		(void) lrg_mesh_data_get_submesh (mesh, part, NULL, &slot, NULL, NULL);
		if (indices->len > 0)
		{
			(void) lrg_mesh_data_begin_submesh (half, NULL, slot);
			if (!lrg_mesh_data_add_indices (half, (const guint32 *) indices->data, indices->len))
				g_error ("the saw lost a part of the panel");
		}
	}
	(void) lrg_mesh_data_set_normals (half, (const gfloat *) normals->data, normals->len);
	(void) lrg_mesh_data_set_uvs (half, (const gfloat *) uvs->data, uvs->len);
	(void) lrg_mesh_data_set_colors (half, (const gfloat *) colors->data, colors->len);

	/* the face: row by row, between the first and second crossing, the third and fourth */
	{
		g_autoptr(GArray) flat = g_array_new (FALSE, FALSE, sizeof (gfloat));
		gdouble           low = G_MAXDOUBLE;
		gdouble           high = -G_MAXDOUBLE;

		for (i = 0; i < edges->len; i++)
			for (k = 0; k < 2; k++)
			{
				const Crossing *c = &((const Crossing *) edges->data)[2u * i + k];

				low = MIN (low, c->y);
				high = MAX (high, c->y);
			}
		for (i = 0; i < rows; i++)
		{
			const gdouble     y = low + (high - low) * (i + 0.5) / rows;
			const gfloat      y0 = (gfloat) (low + (high - low) * i / rows);
			const gfloat      y1 = (gfloat) (low + (high - low) * (i + 1.0) / rows);
			g_autoptr(GArray) z = g_array_new (FALSE, FALSE, sizeof (gdouble));

			for (k = 0; k < edges->len; k++)
			{
				const Crossing *c = &((const Crossing *) edges->data)[2u * k];

				if ((c[0].y < y) != (c[1].y < y))
				{
					const gdouble here = c[0].z + (y - c[0].y) / (c[1].y - c[0].y) * (c[1].z - c[0].z);

					g_array_append_val (z, here);
				}
			}
			g_array_sort (z, compare_crossings);
			for (k = 0; k + 1u < z->len; k += 2u)
			{
				const gfloat  a = (gfloat) g_array_index (z, gdouble, k);
				const gfloat  b = (gfloat) g_array_index (z, gdouble, k + 1u);
				const gfloat  x = (gfloat) cut;
				const gfloat  quad[12] = { x, y0, a, x, y0, b, x, y1, b, x, y1, a };

				g_array_append_vals (flat, quad, 12);
			}
		}
		for (i = 0; i < flat->len / 12u; i++)
		{
			const gfloat *q = (const gfloat *) flat->data + 12u * i;

			for (k = 0; k < 4; k++)
				(void) lrg_mesh_data_add_vertex (face, q[3u * k], q[3u * k + 1u], q[3u * k + 2u]);
			lrg_mesh_data_add_quad (face, 4u * i, 4u * i + 3u, 4u * i + 2u, 4u * i + 1u);
		}
		{
			const guint        n = lrg_mesh_data_get_n_vertices (face);
			const gfloat      *q = lrg_mesh_data_get_positions (face, &n_floats);
			g_autofree gfloat *all = g_new (gfloat, 2u * MAX (n, 1u));
			g_autofree gfloat *out = g_new0 (gfloat, 3u * MAX (n, 1u));

			for (i = 0; i < n; i++)
			{
				/* half a metre of its picture */
				all[2u * i] = 2.0f * q[3u * i + 2u];
				all[2u * i + 1u] = 2.0f * q[3u * i + 1u];
				out[3u * i] = 1.0f;
			}
			(void) lrg_mesh_data_set_uvs (face, all, 2u * n);
			(void) lrg_mesh_data_set_normals (face, out, 3u * n);
		}
	}
	*out_face = face;
	return half;
}

/* Takes panel @i away and puts the half of it there that is left of the bullet's way. */
static void
saw_through (Range        *range,
             guint         i,
             const gfloat *at)
{
	LrgFailureSheet          *sheet = lrg_failure_component_get_sheet (range->panels[i]);
	LrgEntity3D              *panel = lrg_component_get_entity (LRG_COMPONENT (range->panels[i]));
	LrgMeshRendererComponent *looks = LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (panel, LRG_TYPE_MESH_RENDERER_COMPONENT));
	g_autoptr(LrgMeshData)    whole = lrg_failure_sheet_make_mesh (sheet, 3.0);
	LrgMeshData              *face = NULL;
	g_autoptr(LrgMeshData)    half = saw (whole, at[0] - panel_x (i) + 1e-5, &face);
	g_autoptr(LrgMeshData)    cut = face;
	gfloat                    place[3];
	guint                     slot;

	lrg_entity3d_get_world_position (panel, place);
	lrg_component_set_enabled (LRG_COMPONENT (looks), FALSE);
	range->sawn[0] = add_thing (range, "Half", half, LRG_MATERIAL (lrg_mesh_renderer_component_get_effective_material (looks)));
	for (slot = 1; slot < 3; slot++)
	{
		LrgMaterial *look = lrg_mesh_renderer_component_get_slot_material (looks, slot);

		if (look != NULL)
			lrg_mesh_renderer_component_set_slot_material (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (range->sawn[0], LRG_TYPE_MESH_RENDERER_COMPONENT)), slot, look);
	}
	{
		LrgMaterial *inside = lrg_mesh_renderer_component_get_slot_material (looks, LRG_FAILURE_SHEET_SLOT_INSIDE);

		range->sawn[1] = add_thing (range, "Cut", cut, inside != NULL ? inside : LRG_MATERIAL (lrg_mesh_renderer_component_get_effective_material (looks)));
	}
	lrg_entity3d_set_position (range->sawn[0], place);
	lrg_entity3d_set_position (range->sawn[1], place);
}

/* The bullet that is stuck in it went under the same saw: lead in a thin jacket. */
static void
saw_bullet (Range                *range,
            const LrgFailureMark *mark,
            const gfloat         *at)
{
	const gdouble jacket = 0.0009;
	guint         i;

	for (i = 0; i < 2; i++)
	{
		const gdouble          less = i * jacket;
		const gdouble          length = MAX (mark->length_out, 0.004);
		g_autoptr(LrgMeshData) whole = make_bullet (mark->diameter_out - 2.0 * less, length - less);
		LrgMeshData           *face = NULL;
		g_autoptr(LrgMeshData) half = saw (whole, 1e-6, &face);
		g_autoptr(LrgMeshData) cut = face;
		g_autoptr(LrgMaterial) look = lrg_material_new ();
		/* the faces stand a hair before that of the panel, the lead before the jacket */
		const gfloat           place[3] = { at[0] + 0.0002f + 0.0002f * (gfloat) i, at[1], (gfloat) (-mark->depth + less) };

		if (i == 0)
			lrg_material_set_base_color (look, 0.86f, 0.40f, 0.14f, 1.0f);
		else
			lrg_material_set_base_color (look, 0.62f, 0.64f, 0.68f, 1.0f);
		lrg_material_set_metallic (look, 0.1f);
		lrg_material_set_roughness (look, 0.5f);
		if (i == 0)
		{
			range->slug[0] = add_thing (range, "Half a bullet", half, look);
			lrg_entity3d_set_position (range->slug[0], place);
		}
		range->slug[1 + i] = add_thing (range, i == 0 ? "Jacket" : "Lead core", cut, look);
		lrg_entity3d_set_position (range->slug[1 + i], place);
	}
}

/* ---- one panel ---- */

static const gchar *const gain_words = "Sound as it is 1.2 m beside the panel, full scale 134 dB; the report of the pistol and the crack of the bullet are left out";

/* The camera before panel @i, @away from it, and behind it. */
static LrgCamera3D *
stand_at (guint         i,
          const gfloat *at,
          gboolean      behind,
          gdouble       away)
{
	const gfloat thick = (gfloat) thickness_of (i);
	const gfloat sign = behind ? -1.0f : 1.0f;
	const gfloat face = behind ? -thick : 0.0f;
	const gfloat d = (gfloat) away;
	const gfloat eye[3] = { at[0] + sign * 0.42f * d, at[1] + 0.20f * d, face + sign * 0.90f * d };
	const gfloat target[3] = { at[0], at[1] - 0.045f * MIN (d, 1.0f) - 0.012f, face };

	return look (eye, target, 36.0f);
}

/* At real speed from two steps away. */
static void
play_real (Film  *film,
           Range *range,
           guint  i)
{
	const guint each = 96;
	gfloat      at[3];
	guint       k;

	aim_of (i, at);
	stand_beside (range, i, at);
	for (k = 0; k < each; k++)
	{
		g_autoptr(LrgCamera3D) left = stand_at (i, at, FALSE, 1.35);
		g_autoptr(LrgCamera3D) right = stand_at (i, at, TRUE, 1.35 + 0.5 * thickness_of (i));
		g_autofree gchar      *title = g_strdup_printf ("%s, %.0f mm", materials[i / 3u], millimetres[i]);
		const gfloat           ear[3] = { panel_x (i) - 0.5f, 1.5f, 1.05f };

		listen_at (range, ear);
		if (k == 24)
			fire_at (range, at);
		advance (range, 1.0 / 60.0);
		draw (film->stage, range, left, right, title, "9 mm Luger, 8.0 g, 360 m/s; the panel is 50 cm wide", gain_words, "real speed", k == 0);
		keep_frame (film, range, 1.0 / 60.0);
	}
}

/* The bullet of the film @since seconds after its tip touched panel @i. */
static void
follow_bullet (Range        *range,
               guint         i,
               const gfloat *at,
               gdouble       since)
{
	const LrgFailureMark *mark = &range->marks[i];
	const gdouble         thick = thickness_of (i);
	const gdouble         mean = MAX (0.5 * (SPEED + mark->speed_out), 1.0);
	gfloat                nose[3] = { at[0], at[1], 0.0f };

	if (since < 0.0)
	{
		nose[2] = (gfloat) (-since * SPEED);
		show_bullet (range, nose, 0.00901, 0.015);
	}
	else if (range->shot[i] && mark->through)
	{
		const gdouble inside = thick / mean;
		const gdouble part = CLAMP (since / MAX (inside, 1e-9), 0.0, 1.0);

		nose[2] = (gfloat) (since < inside ? -thick * part : -thick - (since - inside) * mark->speed_out);
		show_bullet (range, nose, 0.00901 + part * (mark->diameter_out - 0.00901), 0.015 + part * (mark->length_out - 0.015));
	}
	else if (range->shot[i] && mark->stuck)
	{
		/* slower and slower down to where it is found */
		const gdouble takes = 2.0 * mark->depth / SPEED;
		const gdouble part = CLAMP (since / MAX (takes, 1e-9), 0.0, 1.0);

		nose[2] = (gfloat) (-mark->depth * (2.0 * part - part * part));
		show_bullet (range, nose, 0.00901 + part * (mark->diameter_out - 0.00901), 0.015 + part * (mark->length_out - 0.015));
	}
	else if (since < 0.018 / SPEED)
	{
		/* its back still comes while its tip has stopped: it gets short and wide */
		const gdouble part = since * SPEED / 0.018;

		nose[2] = (gfloat) -mark->depth * (gfloat) part;
		show_bullet (range, nose, 0.00901 + part * (mark->diameter_out - 0.00901), 0.015 + part * (mark->length_out - 0.015));
	}
	else
		show_bullet (range, NULL, 1.0, 1.0);
}

/* The same slowly: as slow as it takes to see it go through, then faster and faster until
 * it is as fast as it was. */
static void
play_slow (Film    *film,
           Range   *range,
           guint    i,
           gboolean dented)
{
	const gdouble thick = thickness_of (i);
	/* so slow that it takes a second and a half through the panel and out of it */
	const gdouble slowest = CLAMP (1.6 * 0.6 * SPEED / (thick + 0.035), 700.0, 3500.0);
	const guint   until = 330;
	gdouble       since = -0.16 / SPEED;
	gdouble       slower = 420.0;
	gfloat        at[3];
	gboolean      fired = FALSE;
	gdouble       done;
	guint         after = 0;
	guint         k;

	aim_of (i, at);
	stand_beside (range, i, at);
	if (dented)
		light_low (range, i, at);
	g_object_set (range->panels[i], "unfolds", TRUE, NULL);
	/* what is over: the bullet has been stopped, or is 25 cm on */
	done = thick / (0.6 * SPEED) + 2.5e-4;
	for (k = 0; k < until; k++)
	{
		gdouble                seconds;
		const gdouble          away = 0.46;
		g_autoptr(LrgCamera3D) left = stand_at (i, at, FALSE, away);
		g_autoptr(LrgCamera3D) right = stand_at (i, at, TRUE, away);
		g_autofree gchar      *title = g_strdup_printf ("%s, %.0f mm", materials[i / 3u], millimetres[i]);
		g_autofree gchar      *how = NULL;
		g_autofree gchar      *what = NULL;
		g_autofree gchar      *others = NULL;

		if (since > done)
		{
			after++;
			slower = MAX (slower * 0.955, 1.0);
		}
		else if (since > -0.03 / SPEED)
			slower += 0.35 * (slowest - slower);
		seconds = 1.0 / 60.0 / slower;
		/* its tip touches the face on a picture */
		if (!fired && since + seconds >= 0.0)
		{
			seconds = MAX (-since, 1e-7);
			since = 0.0;
			fire_at (range, at);
			fired = TRUE;
		}
		else
			since += seconds;
		advance (range, seconds);
		follow_bullet (range, i, at, since);
		if (after > 20)
		{
			what = tell (&range->marks[i], range->shot[i]);
			others = published (i);
		}
		how = slower > 1.5 ? g_strdup_printf ("slowed %.0f times", slower > 100.0 ? 50.0 * floor (slower / 50.0 + 0.5) : slower) : g_strdup ("real speed");
		draw (film->stage, range, left, right, title, what != NULL ? what : "9 mm Luger, 8.0 g, 360 m/s", others, how, k == 0);
		keep_frame (film, range, slower < 1.5 ? 1.0 / 60.0 : seconds);
	}
	show_bullet (range, NULL, 1.0, 1.0);
	g_object_set (range->panels[i], "unfolds", FALSE, NULL);
}

/* What is left: close in from both sides, then sawn through. */
static void
play_after (Film  *film,
            Range *range,
            guint  i)
{
	const LrgFailureMark *mark = &range->marks[i];
	const gdouble         thick = thickness_of (i);
	g_autofree gchar     *title = g_strdup_printf ("%s, %.0f mm", materials[i / 3u], millimetres[i]);
	g_autofree gchar     *what = tell (mark, range->shot[i]);
	g_autofree gchar     *others = published (i);
	/* a hole that closed again but for a millimetre is seen from near by only */
	const gboolean        slit = mark->through && mark->open_radius < 0.002;
	gfloat                at[3];
	guint                 k;

	aim_of (i, at);
	if (!mark->through && !mark->stuck)
	{
		/* on a face that held; not in glass that was crushed */
		if (mark->dent_depth > 0.0)
			splash_lead (range, at, mark);
		show_found (range, mark, at);
	}
	if (mark->dent_depth > 0.0)
		light_low (range, i, at);
	for (k = 0; k < 100; k++)
	{
		const gdouble          away = 0.46 - (slit ? 0.37 : 0.20) * smooth (k / 60.0);
		g_autoptr(LrgCamera3D) left = stand_at (i, at, FALSE, away);
		g_autoptr(LrgCamera3D) right = stand_at (i, at, TRUE, away);

		advance (range, 1.0 / 60.0);
		draw (film->stage, range, left, right, title, what, others, !mark->through && !mark->stuck ? "what is left, and the bullet as it was found" : "what is left; the rule is in centimetres", k == 0);
		keep_frame (film, range, 1.0 / 60.0);
	}
	/* the saw went where the bullet did; the rule begins at the face that was hit */
	saw_through (range, i, at);
	{
		const gfloat rule[3] = { at[0] + 0.0015f, at[1] - 0.062f, -0.15f };
		const gfloat turned[3] = { 0.0f, (gfloat) (0.5 * G_PI), 0.0f };
		const gfloat lamp[3] = { at[0] + 0.35f, at[1] + 0.45f, (gfloat) (-0.5 * thick) + 0.25f };

		lrg_entity3d_set_position (range->rulers[0], rule);
		lrg_entity3d_set_rotation_euler (range->rulers[0], turned);
		take_away (range, &range->rulers[1]);
		/* and a plain wall behind it */
		{
			static const gchar *const  hidden[] = { "Panel", "Rail", "Stand", "Post" };
			g_autoptr(GPtrArray)       all = lrg_world3d_find_with_component (range->world, LRG_TYPE_MESH_RENDERER_COMPONENT);
			guint                      n;
			guint                      m;

			for (n = 0; n < all->len; n++)
				for (m = 0; m < G_N_ELEMENTS (hidden); m++)
					if (g_str_has_prefix (lrg_entity3d_get_name (g_ptr_array_index (all, n)), hidden[m]))
						lrg_component_set_enabled (lrg_entity3d_get_component (g_ptr_array_index (all, n), LRG_TYPE_MESH_RENDERER_COMPONENT), FALSE);
		}
		lrg_light_component_set_intensity (LRG_LIGHT_COMPONENT (lrg_entity3d_get_component (range->lamps[0], LRG_TYPE_LIGHT_COMPONENT)), 0.9f);
		lrg_light_component_set_intensity (LRG_LIGHT_COMPONENT (lrg_entity3d_get_component (range->lamps[1], LRG_TYPE_LIGHT_COMPONENT)), 0.0f);
		lrg_entity3d_set_position (range->lamps[0], lamp);
	}
	take_away (range, &range->found);
	take_away (range, &range->splash);
	if (mark->stuck)
		saw_bullet (range, mark, at);
	/* where a bullet is stuck the camera goes there */
	for (k = 0; k < (mark->stuck || slit ? 165u : 105u); k++)
	{
		const gfloat           near_it = mark->stuck || slit ? (gfloat) smooth ((k - 45.0) / 55.0) : 0.0f;
		const gfloat           there = (gfloat) (slit ? -MIN (0.5 * thick, 0.02) : 0.008 - mark->depth);
		const gfloat           close_up = slit ? 0.05f : 0.085f;
		const gfloat           all = (gfloat) MAX (0.135, 1.55 * thick + 0.05);
		const gfloat           wide = all + near_it * (close_up - all);
		const gfloat           turn = 0.42f - 0.16f * (gfloat) smooth (MIN (k / 104.0, 1.0));
		const gfloat           middle = (gfloat) (-0.5 * thick);
		const gfloat           target[3] = { at[0], at[1] - 0.012f * (1.0f - near_it), middle + near_it * (there - middle) };
		const gfloat           eye[3] = { at[0] + 1.45f * wide * cosf (turn), at[1] + 0.35f * wide, target[2] + 1.45f * wide * sinf (turn) };
		g_autoptr(LrgCamera3D) camera = look (eye, target, 36.0f);

		advance (range, 1.0 / 60.0);
		draw (film->stage, range, camera, NULL, title, what, "Sawn through along the way of the bullet, which came from the left", "what is left, inside", k == 0);
		keep_frame (film, range, 1.0 / 60.0);
	}
	show_bullet (range, NULL, 1.0, 1.0);
	take_away (range, &range->splash);
	take_away (range, &range->sawn[0]);
	take_away (range, &range->sawn[1]);
	for (k = 0; k < G_N_ELEMENTS (range->slug); k++)
		take_away (range, &range->slug[k]);
}

/* The three panels of one material. */
static void
play_material (Film  *film,
               Range *range,
               guint  which,
               gint   only)
{
	guint i;

	for (i = 3u * which; i < 3u * which + 3u; i++)
	{
		g_autoptr(GError) error = NULL;
		Range             fresh;

		if (only > 0 && (guint) only != i + 1u)
			continue;
		play_real (film, range, i);
		/* a panel that is whole, shot at once more */
		if (!open_range (&fresh, &error))
			return;
		play_slow (film, &fresh, i, range->marks[i].dent_depth > 0.0);
		play_after (film, &fresh, i);
		close_range (&fresh);
	}
}

/* Five walls one behind the other. */
static void
play_walls (Film  *film,
            Range *range)
{
	static const gchar *const names[N_WALLS] = { "plasterboard, 12.5 mm", "steel, 1 mm", "pine, 20 mm", "glass, 4 mm", "concrete, 60 mm" };
	const gfloat  at[3] = { WALLS_X, EYE, WALLS_Z };
	const gdouble tick = 1.0 / 60.0 / 600.0;
	const gdouble gap = 0.45;
	gdouble       nose = -0.45;          /* m past the first face */
	gdouble       watched = -0.2;        /* where the camera looks */
	gdouble       speed = SPEED;
	gdouble       wide = 0.00901;
	gdouble       length = 0.015;
	gboolean      stopped = FALSE;
	guint         after = 0;
	guint         next = 0;
	guint         k;

	/* A gun sends its bullet through everything in one step.  To see it on its way the
	 * film lets each wall be hit in its turn, by what the one before left. */
	for (k = 0; k < 480; k++)
	{
		const gfloat  eye[3] = { WALLS_X + 0.56f, EYE + 0.10f, (gfloat) (WALLS_Z - watched + 0.36) };
		const gfloat  target[3] = { WALLS_X, EYE - 0.03f, (gfloat) (WALLS_Z - watched - 0.05) };
		const gfloat  ear[3] = { WALLS_X + 1.2f, 1.5f, WALLS_Z - 0.9f };
		g_autoptr(LrgCamera3D) camera = look (eye, target, 44.0f);
		const gdouble seconds = stopped && after > 40 ? 1.0 / 60.0 : tick;
		g_autofree gchar *words = NULL;
		g_autofree gchar *what = NULL;
		gfloat        place[3] = { at[0], at[1], 0.0f };

		listen_at (range, ear);
		if (!stopped)
		{
			nose += speed * tick;
			if (next < N_WALLS && nose >= gap * next)
			{
				LrgLoad      load;
				const gfloat face[3] = { at[0], at[1], (gfloat) (WALLS_Z - gap * next) };
				const gfloat way[3] = { 0.0f, 0.0f, -1.0f };

				lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.008, wide, speed, 1e8);
				load.length = length;
				load.seed = 4711u + next;
				(void) lrg_failure_component_strike (range->walls[next], &load, face, way, NULL);
				speed = range->through[next].speed_out;
				wide = range->through[next].diameter_out;
				length = range->through[next].length_out;
				stopped = !range->through[next].through;
				next++;
			}
		}
		else
			after++;
		place[2] = (gfloat) (WALLS_Z - nose);
		watched += 0.06 * (CLAMP (nose, -0.2, 1.75) - watched);
		show_bullet (range, stopped ? NULL : place, wide, length);
		advance (range, seconds);
		if (next > 0)
		{
			words = tell (&range->through[next - 1u], TRUE);
			what = g_strdup_printf ("%s: %s", names[next - 1u], words);
		}
		draw (film->stage, range, camera, NULL, "One bullet, five walls", what, "Each wall meets what the one before let through; switched on by one line in the level",
		      seconds > tick * 1.5 ? "real speed" : "slowed 600 times", k == 0);
		keep_frame (film, range, seconds);
	}
}

static int
make_film (const gchar *path,
           gint         part,
           gint         panel,
           gint         width,
           gint         height)
{
	g_autofree gchar *silent = g_strconcat (path, ".pictures.mp4", NULL);
	g_autofree gchar *heard = g_strconcat (path, ".wav", NULL);
	g_autofree gchar *quoted = g_shell_quote (silent);
	g_autofree gchar *command = NULL;
	const gchar      *join[] = { "ffmpeg", "-loglevel", "error", "-y", "-i", silent, "-i", heard, "-c:v", "copy", "-c:a", "aac", "-b:a", "256k",
	                             "-movflags", "+faststart", path, NULL };
	gint              status = 1;
	Stage             stage;
	Film              film;
	gint64            start = g_get_monotonic_time ();
	guint             i;

	if (!open_stage (&stage, width, height))
	{
		g_printerr ("one-bullet: no window\n");
		return 1;
	}
	command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - -vf vflip "
	                           "-c:v libx264 -preset veryfast -crf 21 -pix_fmt yuv420p %s", width, height, quoted);
	memset (&film, 0, sizeof film);
	film.stage = &stage;
	film.sound = g_array_new (FALSE, FALSE, sizeof (gfloat));
	film.pipe = popen (command, "w");
	for (i = 0; i < 6; i++)
	{
		g_autoptr(GError) error = NULL;
		Range             range;

		if (part > 0 && (guint) part != i + 1u)
			continue;
		if (!open_range (&range, &error))
		{
			g_printerr ("one-bullet: %s\n", error->message);
			return 1;
		}
		if (i < 5)
			play_material (&film, &range, i, panel);
		else
			play_walls (&film, &range);
		close_range (&range);
	}
	if (film.pipe != NULL)
		(void) pclose (film.pipe);
	(void) write_wav (heard, film.sound);
	if (!g_spawn_sync (NULL, (gchar **) join, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &status, NULL)
	    || !g_spawn_check_wait_status (status, NULL))
		g_printerr ("one-bullet: the pictures are in %s and the sound in %s\n", silent, heard);
	else
	{
		(void) remove (silent);
		(void) remove (heard);
	}
	g_print ("%u pictures in %.0f s\n", film.frames, (g_get_monotonic_time () - start) * 1e-6);
	g_array_unref (film.sound);
	close_stage (&stage);
	return 0;
}

/* ==========================================================================
 * By hand
 * ========================================================================== */

static int
run_window (void)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	Range                         range;
	gint                          panel = 0;
	gboolean                      behind = FALSE;

	window = grl_window_new (1280, 720, "one-bullet");
	if (!open_range (&range, &error))
	{
		g_printerr ("one-bullet: %s\n", error->message);
		return 1;
	}
	renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_base_dir (renderer, "data/failure");
	grl_window_set_target_fps (window, 60);
	while (!grl_window_should_close (window))
	{
		g_autoptr(LrgCamera3D) camera = NULL;
		g_autofree gchar      *title = NULL;
		g_autofree gchar      *what = NULL;

		if (IsKeyPressed (KEY_RIGHT))
			panel = MIN (panel + 1, N_PANELS - 1);
		if (IsKeyPressed (KEY_LEFT))
			panel = MAX (panel - 1, 0);
		if (IsKeyPressed (KEY_TAB))
			behind = !behind;
		if (IsKeyPressed (KEY_SPACE))
		{
			gfloat at[3] = { panel_x ((guint) panel) + (gfloat) g_random_double_range (-0.18, 0.18), EYE + (gfloat) g_random_double_range (-0.18, 0.18), 0.0f };

			range.shot[panel] = FALSE;
			fire_at (&range, at);
		}
		advance (&range, 1.0 / 60.0);
		camera = look_at_panel (panel, behind, 1.0);
		title = g_strdup_printf ("%s, %.0f mm   arrows: panel   space: fire   tab: other side", materials[panel / 3], millimetres[panel]);
		what = range.shot[panel] ? tell (&range.marks[panel], TRUE) : g_strdup ("");
		grl_window_begin_drawing (window);
		(void) lrg_world3d_renderer_render (renderer, range.world, camera, NULL, 0, 0);
		DrawText (title, 12, 10, 20, RAYWHITE);
		DrawText (what, 12, 36, 20, RAYWHITE);
		grl_window_end_drawing (window);
	}
	lrg_world3d_renderer_release (renderer);
	close_range (&range);
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = g_option_context_new ("- what one bullet does to five materials");
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *film = NULL;
	g_autofree gchar         *pictures = NULL;
	gint                      part = 0;
	gint                      panel = 0;
	gint                      width = 1280;
	gint                      height = 720;
	gboolean                  window = FALSE;
	gboolean                  license = FALSE;
	const GOptionEntry        entries[] = {
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film with sound (needs ffmpeg)", "FILE" },
		{ "part", 'p', 0, G_OPTION_ARG_INT, &part, "1 to 5 the materials, 6 five walls one behind the other (default: all)", "N" },
		{ "panel", 'n', 0, G_OPTION_ARG_INT, &panel, "Of a film only this panel, 1 to 15", "N" },
		{ "pictures", 'o', 0, G_OPTION_ARG_FILENAME, &pictures, "Write a picture of each panel", "DIR" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "Of films and pictures (default: 1280)", "PIXELS" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "Of films and pictures (default: 720)", "PIXELS" },
		{ "window", 'w', 0, G_OPTION_ARG_NONE, &window, "Shoot yourself", NULL },
		{ "license", 'l', 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Run it from the examples directory.\n\nExamples:\n"
		"  one-bullet\n"
		"  one-bullet --film /tmp/one-bullet.mp4\n"
		"  one-bullet --pictures /tmp/panels\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("one-bullet: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("one-bullet: %s\n", error->message);
		return 1;
	}
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	width = CLAMP (width, 320, 7680) / 2 * 2;
	height = CLAMP (height, 180, 4320) / 2 * 2;
	if (film != NULL)
		return make_film (film, panel > 0 ? (panel - 1) / 3 + 1 : part, panel, width, height);
	if (pictures != NULL)
		return write_pictures (pictures, width, height);
	return window ? run_window () : print_table ();
}
