/* ricochet.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Bullets that keep their balance, lose it, and glance off: paper behind a good barrel and
 * a worn one, a branch in the way, five beds at falling angles, a plate of steel, a wall
 * with a board behind it, and a pebble on a pond, which goes by the same law.  Nothing is
 * told to tumble: data/ballistics/range.rlevel says what things are made of, and that the
 * parts "breaking" and "ballistics" are on.
 *
 *   ricochet                       what comes off what at which angle, as text
 *   ricochet --film FILE.mp4       all of it, with sound (needs ffmpeg)
 *   ricochet --film FILE.mp4 --part N   one of its six parts
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const gchar *license_text =
	"ricochet - bullets that turn over and glance off\n"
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
#define FRAMES     (60)
#define FULL_SCALE (146.0)          /* dB of a full sample */
#define N_SHEETS   (5)
#define N_BEDS     (5)
#define N_ANGLES   (6)
#define MOST_LEGS  (64)
#define DEGREES    (180.0 / G_PI)

static const gdouble      sheets_at[N_SHEETS] = { 1, 3, 5, 10, 20 };
static const gchar *const bed_words[N_BEDS] = { "Steel, 20 mm", "Concrete", "Pine, 10 cm", "Soil", "Water, 40 cm deep" };
static const gdouble      angles[N_ANGLES] = { 40, 25, 17, 12, 8, 5 };

/* one stretch of a flight, as the gun tells it */
typedef struct
{
	LrgFlight flight;
	gdouble   from[3];
	gdouble   length;
	gdouble   time;
	gboolean  whole;             /* of the bullet, not of a piece of it */
} Leg;

typedef struct
{
	LrgWorld3D         *world;
	LrgLevel           *level;
	LrgEntity3D        *muzzle;
	LrgAirGunComponent *gun;
	LrgAirFreeField    *field;
	LrgEntity3D        *bullet;
	LrgEntity3D        *ruler[2];
	LrgEntity3D        *lamps[2];
	LrgEntity3D        *dark[2];
	LrgMaterial        *rule_look;
	GPtrArray          *lines;           /* LrgEntity3D */
	Leg                 legs[MOST_LEGS]; /* of the last shot */
	guint               n_legs;
	LrgGlance           glance;          /* its first one */
	guint               n_glances;
	guint               n_hits;
	gdouble             fired;           /* when */
} Range;

/* ==========================================================================
 * The level
 * ========================================================================== */

static void
on_flies (LrgAirGunComponent *gun,
          LrgFlight          *flight,
          gfloat             *from,
          gdouble             length,
          gdouble             time,
          Range              *range)
{
	Leg  *leg;
	guint k;

	if (range->n_legs >= MOST_LEGS)
		return;
	leg = &range->legs[range->n_legs];
	leg->flight = *flight;
	for (k = 0; k < 3; k++)
		leg->from[k] = from[k];
	leg->length = length;
	leg->time = time;
	/* the bullet first, to its end; then what broke off it, from where that was */
	leg->whole = range->n_legs == 0 || (range->legs[range->n_legs - 1].whole && time >= range->legs[range->n_legs - 1].time && range->glance.mass_out > 0.0)
	             || (range->n_glances == 0);
	range->n_legs++;
}

static void
on_glances (LrgAirGunComponent *gun,
            LrgGlance          *glance,
            gfloat             *point,
            gfloat             *normal,
            gfloat             *way,
            guint               body,
            gdouble             time,
            Range              *range)
{
	/* off the first thing it comes to, not off what lies below a bed */
	if (range->n_hits <= 1 && point[1] > -0.09f && range->n_glances++ == 0)
		range->glance = *glance;
}

static void
on_hit (LrgAirGunComponent *gun,
        LrgImpact          *blow,
        gfloat             *point,
        gfloat             *normal,
        guint               body,
        gdouble             time,
        Range              *range)
{
	range->n_hits++;
}

static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *sound,
          Range          *range)
{
	(void) lrg_air_free_field_play (range->field, sound);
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

static LrgFailureComponent *
find_panel (Range       *range,
            const gchar *name)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_name (range->world, name);
	LrgComponent *panel = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_FAILURE_COMPONENT) : NULL;

	return panel != NULL ? LRG_FAILURE_COMPONENT (panel) : NULL;
}

static void
advance (Range   *range,
         gdouble  seconds)
{
	lrg_world3d_set_fixed_step (range->world, (gfloat) seconds);
	lrg_world3d_step (range->world, (gfloat) seconds);
}

static gboolean
open_range (Range *range)
{
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgAirMaterial) ground = lrg_air_material_new_preset ("concrete");
	guint                     i;

	memset (range, 0, sizeof *range);
	range->world = lrg_world3d_new ();
	range->level = lrg_level_load_world3d ("data/ballistics/range.rlevel", range->world, &error);
	if (range->level == NULL)
	{
		g_printerr ("ricochet: %s\n", error->message);
		return FALSE;
	}
	range->muzzle = lrg_world3d_find_by_name (range->world, "Gun");
	range->gun = LRG_AIR_GUN_COMPONENT (lrg_entity3d_get_component (range->muzzle, LRG_TYPE_AIR_GUN_COMPONENT));
	range->field = lrg_air_free_field_new ();
	range->lines = g_ptr_array_new_with_free_func (g_object_unref);
	lrg_air_free_field_set_ground (range->field, -0.5f, ground);
	g_signal_connect (range->gun, "flies", G_CALLBACK (on_flies), range);
	g_signal_connect (range->gun, "glances", G_CALLBACK (on_glances), range);
	g_signal_connect (range->gun, "hit", G_CALLBACK (on_hit), range);
	g_signal_connect (lrg_air_sound_bus_get (range->world), "sound", G_CALLBACK (on_sound), range);
	/* until the water lies still */
	for (i = 0; i < 30; i++)
		advance (range, 1.0 / 60.0);
	return TRUE;
}

static void
close_range (Range *range)
{
	guint i;

	g_clear_pointer (&range->lines, g_ptr_array_unref);
	for (i = 0; i < 2; i++)
	{
		g_clear_object (&range->ruler[i]);
		g_clear_object (&range->lamps[i]);
		g_clear_object (&range->dark[i]);
	}
	g_clear_object (&range->rule_look);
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

/* The weapon, and how worn its barrel is; @speed: m/s where it leaves, 0 as it comes. */
static void
take_gun (Range       *range,
          const gchar *preset,
          gdouble      wear,
          gdouble      speed)
{
	g_autoptr(LrgShotProfile) profile = lrg_shot_profile_new_preset (preset);

	lrg_shot_profile_set (profile, "barrel-wear", wear);
	lrg_shot_profile_set (profile, "spread", 0.0);
	if (speed > 0.0)
		lrg_shot_profile_set (profile, "bullet-speed", speed);
	lrg_air_gun_component_set_shot_profile (range->gun, profile);
}

/* Fires from @from, down by @pitch and to the right by @turn radians. */
static void
fire (Range        *range,
      const gfloat *from,
      gdouble       pitch,
      gdouble       turn)
{
	const gfloat turned[3] = { (gfloat) -pitch, (gfloat) -turn, 0.0f };

	lrg_entity3d_set_position (range->muzzle, from);
	lrg_entity3d_set_rotation_euler (range->muzzle, turned);
	range->n_legs = range->n_glances = range->n_hits = 0;
	memset (&range->glance, 0, sizeof range->glance);
	lrg_air_gun_component_reload (range->gun);
	(void) lrg_air_gun_component_fire (range->gun, 1, 0.0);
	range->fired = lrg_world3d_get_fixed_time (range->world);
}

static void
settle (Range *range,
        guint  steps)
{
	guint i;

	for (i = 0; i < steps; i++)
		advance (range, 1.0 / 60.0);
}

/* The flight at @t seconds after the first leg began, and where; FALSE after its end. */
static gboolean
flight_at (const Range *range,
           gdouble      t,
           LrgFlight   *flight,
           gdouble     *at)
{
	guint i;
	guint k;

	for (i = 0; i < range->n_legs && range->legs[i].whole; i++)
	{
		const Leg    *leg = &range->legs[i];
		const gdouble begin = leg->time - range->legs[0].time;
		const gdouble end = i + 1 < range->n_legs && range->legs[i + 1].whole ? range->legs[i + 1].time - range->legs[0].time : INFINITY;
		gdouble       way;

		if (t > end)
			continue;
		way = MAX (t - begin, 0.0) * leg->flight.load.speed;
		if (way > leg->length)
		{
			if (end < INFINITY)
				way = leg->length;
			else
				return FALSE;
		}
		*flight = leg->flight;
		(void) lrg_flight_advance (flight, way, 0.0, LRG_FLIGHT_AIR, NULL);
		for (k = 0; k < 3; k++)
			at[k] = leg->from[k] + way * leg->flight.way[k];
		return TRUE;
	}
	return FALSE;
}

/* yaw where a leg ends, degrees */
static gdouble
yaw_at_end (const Leg *leg)
{
	LrgFlight flight = leg->flight;

	(void) lrg_flight_advance (&flight, leg->length, 0.0, LRG_FLIGHT_AIR, NULL);
	return DEGREES * lrg_flight_get_yaw (&flight);
}

/* The longest way across the hole at @x, @y of a panel, and across that, mm. */
static void
measure_hole (LrgFailureComponent *panel,
              gdouble              x,
              gdouble              y,
              gdouble             *longest,
              gdouble             *across)
{
	LrgFailureSheet *sheet = lrg_failure_component_get_sheet (panel);
	guint            a;

	*longest = 0.0;
	*across = 1e3;
	for (a = 0; sheet != NULL && a < 24; a++)
	{
		const gdouble c = cos (G_PI * a / 24.0);
		const gdouble s = sin (G_PI * a / 24.0);
		gdouble       open = 0.0;
		gint          i;

		for (i = -200; i <= 200; i++)
			open += lrg_failure_sheet_get_thickness_at (sheet, x + 2e-4 * i * c, y + 2e-4 * i * s) > 0.0 ? 0.0 : 0.2;
		*longest = MAX (*longest, open);
		*across = MIN (*across, open);
	}
}

/* ==========================================================================
 * As text
 * ========================================================================== */

/* from where a bullet comes down on a bed at so many degrees; each beside the one before */
static void
above_bed (guint    bed,
           guint    shot,
           gdouble  degrees,
           gfloat  *from)
{
	const gdouble a = degrees / DEGREES;

	from[0] = (gfloat) (8.0 + 1.6 * bed - 0.35 + 0.14 * shot);
	from[1] = (gfloat) (1.8 * sin (a));
	from[2] = (gfloat) (-0.6 + 1.8 * cos (a));
}

static gchar *
tell_glance (const Range *range,
             gdouble      degrees)
{
	const LrgGlance *g = &range->glance;

	if (range->n_glances == 0)
		return g_strdup_printf ("%2.0f deg: goes in", degrees);
	if (!(g->mass_out > 0.0))
		return g_strdup_printf ("%2.0f deg: breaks up, nothing stays whole", degrees);
	if (g->way == LRG_GLANCE_WAY_BREAK)
		return g_strdup_printf ("%2.0f deg: %.0f %% breaks off; leaves at %.1f deg with %.0f m/s", degrees, 100.0 * g->mass_broken / (g->mass_broken + g->mass_out), DEGREES * g->rise, g->speed);
	return g_strdup_printf ("%2.0f deg: leaves at %.1f deg with %.0f m/s", degrees, DEGREES * g->rise, g->speed);
}

static int
print_table (void)
{
	Range range;
	guint i;
	guint k;

	if (!open_range (&range))
		return 1;
	take_gun (&range, "pistol-9mm", 0.0, 360.0);
	for (i = 0; i < N_BEDS; i++)
	{
		g_print ("9 mm at 360 m/s on %s\n", bed_words[i]);
		for (k = 0; k < N_ANGLES; k++)
		{
			g_autofree gchar *line = NULL;
			gfloat            from[3];

			above_bed (i, k, angles[k], from);
			fire (&range, from, angles[k] / DEGREES, 0.0);
			settle (&range, 6);
			line = tell_glance (&range, angles[k]);
			g_print ("  %s\n", line);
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

typedef struct
{
	Stage  *stage;
	FILE   *pipe;
	GArray *sound;           /* gfloat, mono */
	guint   frames;
} Film;

/* what is written on a picture */
typedef struct
{
	const gchar *title;
	const gchar *what;       /* worked out in this run */
	const gchar *how;        /* what was put in */
	const gchar *left;       /* over the two halves */
	const gchar *right;
	gchar       *list[N_ANGLES + 1];
} Words;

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
	stage->window = grl_window_new (640, 360, "ricochet");
	if (!IsWindowReady ())
		return FALSE;
	stage->whole = grl_render_texture_new (width, height);
	for (i = 0; i < 2; i++)
	{
		stage->sides[i] = grl_render_texture_new (width / 2, height);
		stage->renderers[i] = lrg_world3d_renderer_new ();
		lrg_world3d_renderer_set_base_dir (stage->renderers[i], "data/ballistics");
	}
	stage->large = load_font (height * 40 / 1080);
	stage->small = load_font (height * 30 / 1080);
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
      const Words *words,
      gboolean     cut)
{
	const gfloat unit = (gfloat) stage->height / 1080.0f;
	const Color  white = { 246, 243, 236, 255 };
	const Color  grey = { 200, 198, 192, 255 };
	const Color  found = { 255, 214, 120, 255 };
	const gfloat w = (gfloat) stage->width;
	const gfloat h = (gfloat) stage->height;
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
	}
	for (i = 0; i < 2; i++)
	{
		const gchar *text = i == 0 ? words->left : words->right;

		if (text == NULL)
			continue;
		DrawRectangle ((gint) (i * 0.5f * w), 0, (gint) (0.5f * w), (gint) (64.0f * unit), (Color) { 14, 15, 17, 170 });
		write_line (stage->small, text, i * 0.5f * w + 28.0f * unit, 17.0f * unit, 30.0f * unit, white);
	}
	if (words->list[0] != NULL)
	{
		for (i = 0; words->list[i] != NULL; i++)
			;
		DrawRectangle (0, 0, (gint) (760.0f * unit), (gint) ((24.0f + 42.0f * i) * unit), (Color) { 14, 15, 17, 185 });
		for (i = 0; words->list[i] != NULL; i++)
			write_line (stage->small, words->list[i], 28.0f * unit, (14.0f + 42.0f * i) * unit, 30.0f * unit, found);
	}
	DrawRectangle (0, (gint) (h - 176.0f * unit), (gint) w, (gint) (176.0f * unit) + 1, (Color) { 14, 15, 17, 215 });
	write_line (stage->large, words->title, 32.0f * unit, h - 164.0f * unit, 40.0f * unit, white);
	if (words->what != NULL)
		write_line (stage->small, words->what, 32.0f * unit, h - 108.0f * unit, 30.0f * unit, found);
	if (words->how != NULL)
		write_line (stage->small, words->how, 32.0f * unit, h - 58.0f * unit, 30.0f * unit, grey);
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

/* A sixtieth of a second of the film has passed; the level went on by @seconds.  Sound is
 * heard while both are the same. */
static void
keep_frame (Film    *film,
            Range   *range,
            gdouble  seconds)
{
	const guint   n = RATE / FRAMES;
	const guint   samples = (guint) floor (seconds * RATE + 0.5);
	gfloat        heard[RATE / FRAMES];
	const gdouble gain = 1.0 / (20e-6 * pow (10.0, FULL_SCALE / 20.0));
	guint         i;

	memset (heard, 0, sizeof heard);
	if (samples > 0)
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (range->field), heard, MIN (samples, n), 1, RATE);
	for (i = 0; i < n; i++)
	{
		gfloat v = seconds > 0.9 / FRAMES ? (gfloat) (heard[i] * gain) : 0.0f;

		/* what is louder than full scale bends over, as in a camera */
		v = v > 0.7f || v < -0.7f ? (v > 0.0f ? 1.0f : -1.0f) * (0.7f + 0.3f * tanhf ((fabsf (v) - 0.7f) / 0.3f)) : v;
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

/* The same picture for @seconds; the level goes on. */
static void
hold (Film        *film,
      Range       *range,
      LrgCamera3D *left,
      LrgCamera3D *right,
      const Words *words,
      gdouble      seconds,
      gboolean     cut)
{
	const guint n = (guint) (seconds * FRAMES + 0.5);
	guint       i;

	for (i = 0; i < n; i++)
	{
		advance (range, 1.0 / FRAMES);
		draw (film->stage, range, left, right, words, cut && i == 0);
		keep_frame (film, range, 1.0 / FRAMES);
	}
}

/* ---- things of the film ---- */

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
		g_autofree gchar *path = g_build_filename (g_get_tmp_dir (), "ricochet-rule.png", NULL);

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

/* a turn that brings z to @way */
static void
turn_to (const gdouble *way,
         gfloat        *out)
{
	const gfloat z[3] = { 0.0f, 0.0f, 1.0f };
	gfloat       axis[3] = { (gfloat) -way[1], (gfloat) way[0], 0.0f };
	const gfloat c = (gfloat) CLAMP (way[2], -1.0, 1.0);

	(void) z;
	if (hypotf (axis[0], axis[1]) < 1e-6f)
	{
		axis[0] = 1.0f;
		axis[1] = 0.0f;
	}
	lrg_math3d_quat_from_axis_angle (axis, acosf (c), out);
}

/* a line of light from @a to @b */
static void
add_line (Range         *range,
          const gdouble *a,
          const gdouble *b,
          gdouble        radius,
          const gfloat  *color)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMaterial) glow = lrg_material_new ();
	gdouble                way[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
	const gdouble          length = sqrt (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
	const gfloat           at[3] = { (gfloat) a[0], (gfloat) a[1], (gfloat) a[2] };
	gfloat                 turn[4];
	guint                  k;
	LrgEntity3D           *line;

	if (!(length > 1e-4))
		return;
	for (k = 0; k < 3; k++)
		way[k] /= length;
	for (k = 0; k <= 8; k++)
	{
		const gdouble r = 2.0 * G_PI * k / 8.0;

		(void) lrg_mesh_data_add_vertex (mesh, (gfloat) (radius * cos (r)), (gfloat) (radius * sin (r)), 0.0f);
		(void) lrg_mesh_data_add_vertex (mesh, (gfloat) (radius * cos (r)), (gfloat) (radius * sin (r)), (gfloat) length);
	}
	for (k = 0; k < 8; k++)
	{
		lrg_mesh_data_add_triangle (mesh, 2u * k, 2u * k + 2u, 2u * k + 1u);
		lrg_mesh_data_add_triangle (mesh, 2u * k + 1u, 2u * k + 2u, 2u * k + 3u);
	}
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	lrg_material_set_shading_model (glow, LRG_SHADING_MODEL_UNLIT);
	lrg_material_set_base_color (glow, color[0], color[1], color[2], 1.0f);
	line = add_thing (range, "Trace", mesh, glow);
	turn_to (way, turn);
	lrg_entity3d_set_position (line, at);
	lrg_entity3d_set_rotation (line, turn);
	g_ptr_array_add (range->lines, line);
}

static void
clear_lines (Range *range)
{
	guint i;

	for (i = 0; i < range->lines->len; i++)
		(void) lrg_world3d_remove_entity (range->world, g_ptr_array_index (range->lines, i));
	g_ptr_array_set_size (range->lines, 0);
}

/* The way of the last shot, no further than @most m after it glanced off. */
static void
trace (Range        *range,
       gdouble       radius,
       gdouble       most,
       const gfloat *color)
{
	guint i;

	/* where it goes in one does not see it any more */
	for (i = 0; i < (range->n_glances > 0 || most > 50.0 ? range->n_legs : MIN (range->n_legs, 1u)); i++)
	{
		const Leg    *leg = &range->legs[i];
		const gdouble length = i == 0 ? leg->length : MIN (leg->length, most);
		const gdouble to[3] = { leg->from[0] + length * leg->flight.way[0], leg->from[1] + length * leg->flight.way[1], leg->from[2] + length * leg->flight.way[2] };

		add_line (range, leg->from, to, leg->whole ? radius : 0.4 * radius, color);
	}
}

/* The bullet of the film at @at (its middle) as @flight has it; NULL takes it away. */
static void
show_bullet (Range           *range,
             const gdouble   *at,
             const LrgFlight *flight)
{
	if (range->bullet == NULL && at != NULL)
	{
		g_autoptr(LrgMeshData) mesh = make_bullet (0.00901, 0.015);
		g_autoptr(LrgMaterial) copper = lrg_material_new ();

		lrg_material_set_base_color (copper, 0.80f, 0.46f, 0.25f, 1.0f);
		lrg_material_set_metallic (copper, 0.9f);
		lrg_material_set_roughness (copper, 0.32f);
		range->bullet = add_thing (range, "Flying bullet", mesh, copper);
	}
	if (range->bullet == NULL)
		return;
	if (at == NULL)
	{
		const gfloat away[3] = { 0.0f, -50.0f, 0.0f };

		lrg_entity3d_set_position (range->bullet, away);
		return;
	}
	{
		/* its mesh has the nose at 0 and its base at +z */
		const gdouble back[3] = { -flight->axis[0], -flight->axis[1], -flight->axis[2] };
		const gfloat  wide = (gfloat) (flight->load.diameter / 0.00901);
		const gfloat  scale[3] = { wide, wide, (gfloat) (flight->load.length / 0.015) };
		gfloat        nose[3];
		gfloat        turn[4];
		guint         k;

		for (k = 0; k < 3; k++)
			nose[k] = (gfloat) (at[k] + 0.5 * flight->load.length * flight->axis[k]);
		turn_to (back, turn);
		lrg_entity3d_set_position (range->bullet, nose);
		lrg_entity3d_set_rotation (range->bullet, turn);
		lrg_entity3d_set_scale (range->bullet, scale);
	}
}

/* A rule under @at, on the side of +z, a lamp beside it, and something dark behind the hole,
 * or one would not see it before the next sheet. */
static void
lay_ruler (Range         *range,
           guint          which,
           const gdouble *at,
           gdouble        below)
{
	static const gfloat color[3] = { 1.0f, 0.96f, 0.9f };
	const gfloat        place[3] = { (gfloat) at[0] + 0.10f, (gfloat) (at[1] - below), (gfloat) at[2] + 0.006f };
	const gfloat        behind[3] = { (gfloat) at[0], (gfloat) at[1], (gfloat) at[2] - 0.05f };
	const gfloat        lamp[3] = { (gfloat) at[0] - 0.35f, (gfloat) at[1] + 0.35f, (gfloat) at[2] + 0.35f };

	if (range->ruler[which] == NULL)
	{
		g_autoptr(LrgMeshData)       card = make_card (0.30f, 0.025f);
		g_autoptr(LrgMeshData)       cloth = make_card (0.16f, 0.12f);
		g_autoptr(LrgMaterial)       black = lrg_material_new ();
		g_autoptr(LrgLightComponent) light = lrg_light_component_new_with_kind (LRG_LIGHT3D_POINT);

		if (range->rule_look == NULL)
			range->rule_look = make_ruler_look ();
		range->ruler[which] = add_thing (range, "Rule", card, range->rule_look);
		lrg_material_set_base_color (black, 0.012f, 0.012f, 0.014f, 1.0f);
		lrg_material_set_roughness (black, 1.0f);
		range->dark[which] = add_thing (range, "Dark cloth", cloth, black);
		range->lamps[which] = lrg_entity3d_new_with_name ("Lamp");
		lrg_light_component_set_color (light, color[0], color[1], color[2]);
		lrg_light_component_set_range (light, 1.5f);
		lrg_light_component_set_intensity (light, 0.7f);
		lrg_light_component_set_cast_shadows (light, FALSE);
		lrg_entity3d_add_component (range->lamps[which], LRG_COMPONENT (light));
		lrg_world3d_add_entity (range->world, range->lamps[which]);
	}
	lrg_entity3d_set_position (range->ruler[which], place);
	lrg_entity3d_set_position (range->lamps[which], lamp);
	lrg_entity3d_set_position (range->dark[which], behind);
}

/* face on, @far m from it */
static LrgCamera3D *
face_on (const gdouble *at,
         gdouble        far)
{
	const gfloat eye[3] = { (gfloat) at[0] + 0.002f, (gfloat) at[1] - 0.008f, (gfloat) (at[2] + far) };
	const gfloat target[3] = { (gfloat) at[0] + 0.002f, (gfloat) at[1] - 0.012f, (gfloat) at[2] };

	return look (eye, target, 24.0f);
}

/* ---- the scenes ---- */

/* Five sheets of paper behind a good barrel and a worn one. */
static void
play_paper (Film  *film,
            Range *range)
{
	const gfloat           ear[3] = { 0.5f, 1.6f, 2.2f };
	const gfloat           eye[3] = { 2.7f, 2.35f, 2.0f };
	const gfloat           target[3] = { 0.35f, 1.15f, -4.5f };
	const gfloat           green[3] = { 0.25f, 1.0f, 0.45f };
	const gfloat           red[3] = { 1.0f, 0.42f, 0.2f };
	g_autoptr(LrgCamera3D) wide = look (eye, target, 50.0f);
	gdouble                yaw[2][N_SHEETS];
	gdouble                at[2][N_SHEETS][3];
	Words                  words = { "One bullet through five sheets of paper: 1, 3, 5, 10 and 20 m", NULL,
		                         "Put in: 9 mm, 360 m/s. Left a good barrel, one turn in 25 cm; right one that is worn and gives a tenth of that", NULL, NULL, { NULL } };
	guint                  w;
	guint                  i;

	memset (yaw, 0, sizeof yaw);
	memset (at, 0, sizeof at);
	listen_at (range, ear);
	hold (film, range, wide, NULL, &words, 1.0, TRUE);
	for (w = 0; w < 2; w++)
	{
		const gfloat from[3] = { (gfloat) w, 1.4f, 0.0f };

		take_gun (range, "pistol-9mm", w == 0 ? 0.0 : 0.9, 0.0);
		fire (range, from, 0.0, 0.0);
		advance (range, 1.0 / FRAMES);
		trace (range, 0.006, 100.0, w == 0 ? green : red);
		for (i = 0; i < MIN (N_SHEETS, range->n_legs); i++)
		{
			const Leg *leg = &range->legs[i];
			guint      k;

			yaw[w][i] = yaw_at_end (leg);
			for (k = 0; k < 3; k++)
				at[w][i][k] = leg->from[k] + leg->length * leg->flight.way[k];
		}
		draw (film->stage, range, wide, NULL, &words, FALSE);
		keep_frame (film, range, 1.0 / FRAMES);
		hold (film, range, wide, NULL, &words, 1.6, FALSE);
	}
	clear_lines (range);
	for (i = 0; i < N_SHEETS; i++)
	{
		g_autoptr(LrgCamera3D) left = NULL;
		g_autoptr(LrgCamera3D) right = NULL;
		g_autofree gchar      *title = g_strdup_printf ("The sheet at %.0f m, seen from the gun; numbers of the rule are centimetres", sheets_at[i]);
		g_autofree gchar      *what = NULL;
		gdouble                hole[2][2];

		for (w = 0; w < 2; w++)
		{
			g_autofree gchar    *name = g_strdup_printf ("%s %u", w == 0 ? "Good" : "Worn", i + 1u);
			LrgFailureComponent *panel = find_panel (range, name);

			lay_ruler (range, w, at[w][i], 0.030);
			measure_hole (panel, at[w][i][0] - w, at[w][i][1] - 1.4, &hole[w][0], &hole[w][1]);
		}
		left = face_on (at[0][i], 0.26);
		right = face_on (at[1][i], 0.26);
		what = g_strdup_printf ("Worked out: left turned by %.0f degrees, a hole of %.0f x %.0f mm; right turned by %.0f degrees, %.0f x %.0f mm", yaw[0][i], hole[0][0], hole[0][1],
		                        yaw[1][i], hole[1][0], hole[1][1]);
		words.title = title;
		words.what = what;
		words.left = "a good barrel";
		words.right = "a worn barrel";
		hold (film, range, left, right, &words, 2.7, TRUE);
	}
}

/* Beside the bullet from @begin to @end s of its flight, in @seconds of the film. @twin has
 * flown it already; @range shoots when it reaches the thing, at @hit. */
static void
follow (Film        *film,
        Range       *range,
        const Range *twin,
        const gchar *title,
        const gchar *how,
        gdouble      begin,
        gdouble      end,
        gdouble      hit,
        gdouble      seconds,
        const gfloat *from,
        gdouble      pitch,
        gdouble      turn,
        const gfloat *beside,
        const gfloat *face,
        const gfloat *face_normal)
{
	const guint n = (guint) (seconds * FRAMES + 0.5);
	gboolean    shot = FALSE;
	guint       i;

	for (i = 0; i < n; i++)
	{
		const gdouble          t = begin + (end - begin) * i / n;
		g_autofree gchar      *what = NULL;
		g_autoptr(LrgCamera3D) camera = NULL;
		Words                  words = { title, NULL, how, NULL, NULL, { NULL } };
		LrgFlight              flight;
		gdouble                at[3];
		gfloat                 eye[3];
		gfloat                 target[3];
		guint                  k;

		if (!shot && t >= hit)
		{
			fire (range, from, pitch, turn);
			shot = TRUE;
		}
		advance (range, MAX ((end - begin) / n, 1e-7));
		if (!flight_at (twin, t, &flight, at))
			break;
		if (face != NULL)
		{
			/* The flight is that of its middle, which left right at the face; it is drawn so
			 * far off that no end of it is in the wall. */
			gdouble off = 0.0;
			gdouble along = 0.0;

			for (k = 0; k < 3; k++)
			{
				off += (at[k] - face[k]) * face_normal[k];
				along += flight.axis[k] * face_normal[k];
			}
			off = 0.5 * (flight.load.length * fabs (along) + flight.load.diameter * sqrt (1.0 - MIN (along * along, 1.0))) - off;
			for (k = 0; k < 3 && off > 0.0; k++)
				at[k] += off * face_normal[k];
		}
		show_bullet (range, at, &flight);
		for (k = 0; k < 3; k++)
		{
			target[k] = (gfloat) at[k];
			eye[k] = target[k] + beside[k];
		}
		camera = look (eye, target, 26.0f);
		what = g_strdup_printf ("Worked out: %.0f m/s, turned by %.0f degrees, turning %.0f times a second; %.0f times slower than life", flight.load.speed, DEGREES * lrg_flight_get_yaw (&flight),
		                        lrg_flight_get_turning (&flight) / (2.0 * G_PI), seconds / (end - begin));
		words.what = what;
		draw (film->stage, range, camera, NULL, &words, i == 0);
		keep_frame (film, range, 0.0);
	}
	show_bullet (range, NULL, NULL);
}

/* The hole in @name behind it, face on. */
static void
show_hole (Film        *film,
           Range       *range,
           const Range *twin,
           const gchar *name,
           const gfloat *middle,
           guint        leg,
           const gchar *title,
           const gchar *how,
           gdouble      seconds)
{
	const Leg             *last = &twin->legs[leg];
	const gdouble          at[3] = { last->from[0] + last->length * last->flight.way[0], last->from[1] + last->length * last->flight.way[1], last->from[2] + last->length * last->flight.way[2] };
	g_autoptr(LrgCamera3D) camera = face_on (at, 0.26);
	g_autofree gchar      *what = NULL;
	Words                  words = { title, NULL, how, NULL, NULL, { NULL } };
	gdouble                longest;
	gdouble                across;

	settle (range, 4);
	measure_hole (find_panel (range, name), at[0] - middle[0], at[1] - middle[1], &longest, &across);
	lay_ruler (range, 0, at, 0.036);
	what = g_strdup_printf ("Worked out: it came turned by %.0f degrees; a hole of %.0f x %.0f mm", yaw_at_end (last), longest, across);
	words.what = what;
	hold (film, range, camera, NULL, &words, seconds, TRUE);
}

static void
play_branch (Film  *film,
             Range *range)
{
	const gfloat from[3] = { 4.004f, 1.4198f, 1.5f };
	const gfloat beside[3] = { -0.17f, 0.035f, 0.10f };
	const gfloat edge[3] = { 4.0f, 1.42f, -1.5f };
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat paper[3] = { 4.0f, 1.77f, -2.7f };
	Range        twin;
	gdouble      hit;

	if (!open_range (&twin))
		return;
	take_gun (&twin, "rifle-556", 0.0, 0.0);
	take_gun (range, "rifle-556", 0.0, 0.0);
	fire (&twin, from, 0.0, 0.0);
	settle (&twin, 2);
	hit = twin.legs[1].time - twin.legs[0].time;
	g_print ("branch: %u legs, off at %.1f degrees (way %.3f %.3f %.3f), turned by %.1f degrees after %.2f m\n", twin.n_legs, DEGREES * twin.glance.rise, twin.legs[1].flight.way[0], twin.legs[1].flight.way[1],
	         twin.legs[1].flight.way[2], yaw_at_end (&twin.legs[1]), twin.legs[1].length);
	follow (film, range, &twin, "A rifle bullet grazes a branch", "Put in: 5.56 mm, 930 m/s, one turn in 18 cm; pine, 4 cm thick, touched 0.2 mm under its upper edge",
	        hit - 0.45 / 930.0, hit + twin.legs[1].length / twin.legs[1].flight.load.speed - 1e-6, hit, 9.0, from, 0.0, 0.0, beside, edge, up);
	show_hole (film, range, &twin, "Behind branch", paper, 1, "The paper 1.2 m behind the branch", "Put in: nothing about turning over; the numbers of the rule are centimetres", 3.0);
	close_range (&twin);
}

static void
play_beds (Film  *film,
           Range *range)
{
	static const gfloat colors[4][3] = { { 0.25f, 1.0f, 0.45f }, { 1.0f, 0.75f, 0.15f }, { 1.0f, 0.3f, 0.2f }, { 0.35f, 0.7f, 1.0f } };
	guint               i;
	guint               k;

	take_gun (range, "pistol-9mm", 0.0, 360.0);
	for (i = 0; i < N_BEDS; i++)
	{
		const gfloat           x = 8.0f + 1.6f * (gfloat) i;
		const gfloat           eye[3] = { x - 1.9f, 0.80f, -1.0f };
		const gfloat           target[3] = { x, 0.02f, -1.05f };
		g_autoptr(LrgCamera3D) camera = look (eye, target, 50.0f);
		g_autofree gchar      *title = g_strdup_printf ("%s: 9 mm at falling angles", bed_words[i]);
		Words                  words = { title, NULL, "Put in: 360 m/s, and what the bed is made of. Green glances off whole, yellow breaks up in part, red goes in or bursts", NULL, NULL, { NULL } };

		listen_at (range, eye);
		clear_lines (range);
		hold (film, range, camera, NULL, &words, 0.4, TRUE);
		for (k = 0; k < N_ANGLES; k++)
		{
			gfloat       from[3];
			const gfloat *color;

			above_bed (i, k, angles[k], from);
			fire (range, from, angles[k] / DEGREES, 0.0);
			advance (range, 1.0 / FRAMES);
			words.list[k] = tell_glance (range, angles[k]);
			color = range->n_glances == 0 || !(range->glance.mass_out > 0.0) ? colors[2] : range->glance.way == LRG_GLANCE_WAY_BREAK ? colors[1] : colors[0];
			trace (range, 0.004, 1.6, color);
			draw (film->stage, range, camera, NULL, &words, FALSE);
			keep_frame (film, range, 1.0 / FRAMES);
			hold (film, range, camera, NULL, &words, 0.62, FALSE);
		}
		hold (film, range, camera, NULL, &words, 1.3, FALSE);
		for (k = 0; k < N_ANGLES; k++)
			g_clear_pointer (&words.list[k], g_free);
	}
	clear_lines (range);
}

static void
play_plate (Film  *film,
            Range *range)
{
	const gdouble          a = 35.0 / DEGREES;
	const gfloat           from[3] = { 20.0f, (gfloat) (1.5 * sin (a)), (gfloat) (-1.4 + 1.5 * cos (a)) };
	const gfloat           eye[3] = { 19.05f, 0.62f, -0.55f };
	const gfloat           target[3] = { 20.05f, 0.12f, -1.85f };
	const gfloat           color[3] = { 1.0f, 0.62f, 0.2f };
	g_autoptr(LrgCamera3D) camera = look (eye, target, 46.0f);
	g_autofree gchar      *what = NULL;
	Words                  words = { "A plate of steel at 35 degrees: what breaks off flies along it", NULL, "Put in: 9 mm, 360 m/s, 20 mm of steel, card that stands 0.8 m behind", NULL, NULL, { NULL } };
	const guint            n = 5 * FRAMES;
	const gdouble          slow = 700.0;
	guint                  i;
	guint                  k;
	guint                  pieces = 0;
	gdouble                steepest = 0.0;
	gboolean               shot = FALSE;
	Range                  twin;

	take_gun (range, "pistol-9mm", 0.0, 360.0);
	if (!open_range (&twin))
		return;
	take_gun (&twin, "pistol-9mm", 0.0, 360.0);
	listen_at (range, eye);
	fire (&twin, from, a, 0.0);
	advance (&twin, 1.0 / FRAMES);
	for (i = 0; i < twin.n_legs; i++)
		if (!twin.legs[i].whole && twin.legs[i].time < twin.legs[0].time + 0.0065)
		{
			pieces++;
			steepest = MAX (steepest, asin (twin.legs[i].flight.way[1]) * DEGREES);
		}
	what = g_strdup_printf ("Worked out: %.0f %% of it breaks up; %u pieces are followed, none rises steeper than %.0f degrees; %.0f times slower than life", 100.0 * twin.glance.mass_broken / 0.008, pieces, steepest, slow);
	words.what = what;
	hold (film, range, camera, NULL, &words, 0.3, TRUE);
	for (i = 0; i < n; i++)
	{
		/* from where it is 10 cm before the plate */
		const gdouble t = 1.4 / 360.0 + i / (slow * FRAMES);

		clear_lines (range);
		if (!shot && t > twin.legs[0].length / 360.0 + 0.0023)
		{
			fire (range, from, a, 0.0);
			shot = TRUE;
		}
		for (k = 0; k < twin.n_legs; k++)
		{
			const Leg    *leg = &twin.legs[k];
			const gdouble way = MIN ((t - (leg->time - twin.legs[0].time)) * leg->flight.load.speed, leg->length);
			const gdouble to[3] = { leg->from[0] + way * leg->flight.way[0], leg->from[1] + way * leg->flight.way[1], leg->from[2] + way * leg->flight.way[2] };

			if (way > 0.0)
				add_line (range, leg->from, to, k == 0 ? 0.004 : 0.0022, color);
		}
		advance (range, 1.0 / FRAMES);
		draw (film->stage, range, camera, NULL, &words, FALSE);
		keep_frame (film, range, 0.0);
	}
	hold (film, range, camera, NULL, &words, 1.0, FALSE);
	{
		const gfloat           close[3] = { 19.75f, 0.30f, -1.55f };
		const gfloat           card[3] = { 20.02f, 0.10f, -2.2f };
		g_autoptr(LrgCamera3D) near_by = look (close, card, 34.0f);

		clear_lines (range);
		words.title = "The card behind it: holes close above the plate";
		hold (film, range, near_by, NULL, &words, 2.6, TRUE);
	}
	close_range (&twin);
}

static void
play_wall (Film  *film,
           Range *range)
{
	const gdouble a = 8.0 / DEGREES;
	const gfloat  from[3] = { (gfloat) (24.0 - 3.0 * sin (a)), 1.4f, (gfloat) (-1.9 + 3.0 * cos (a)) };
	const gfloat  beside[3] = { -0.20f, 0.07f, 0.09f };
	const gfloat  board[3] = { 23.6f, 1.4f, -3.9f };
	const gfloat  wall[3] = { 24.0f, 1.4f, -2.0f };
	const gfloat  off_wall[3] = { -1.0f, 0.0f, 0.0f };
	Range         twin;
	gdouble       hit;
	guint         last;

	if (!open_range (&twin))
		return;
	take_gun (&twin, "rifle-308", 0.0, 0.0);
	take_gun (range, "rifle-308", 0.0, 0.0);
	fire (&twin, from, 0.0, a);
	settle (&twin, 2);
	for (last = 1; last + 1 < twin.n_legs && last < 1; last++)
		;
	g_print ("wall: %u legs, %u glances (way %d), off at %.1f degrees with %.0f m/s, broken %.2f g, turned by %.0f at the board\n", twin.n_legs, twin.n_glances, twin.glance.way,
	         DEGREES * twin.glance.rise, twin.glance.speed, 1e3 * twin.glance.mass_broken, yaw_at_end (&twin.legs[last]));
	hit = twin.legs[1].time - twin.legs[0].time;
	follow (film, range, &twin, "Off a wall of concrete at 8 degrees, and on into a board", "Put in: 7.62 mm, 800 m/s, 8 degrees, concrete, 6 mm of plywood 2 m on",
	        hit - 0.4 / 800.0, hit + twin.legs[last].length / twin.legs[last].flight.load.speed - 1e-6, hit, 9.0, from, 0.0, a, beside, wall, off_wall);
	show_hole (film, range, &twin, "Board", board, last, "The board it went through", "Put in: nothing about how it lies; the numbers of the rule are centimetres", 3.2);
	close_range (&twin);
}

/* A pebble, which nobody shot: thrown, and off the water by the same law. */
static void
play_pond (Film  *film,
           Range *range)
{
	const gfloat           x = 14.4f;
	const gfloat           color[3] = { 0.35f, 0.75f, 1.0f };
	g_autoptr(LrgMeshRendererComponent) round = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_UV_SPHERE);
	g_autoptr(LrgMaterial) grey = lrg_material_new ();
	LrgEntity3D           *pebble;
	LrgFlight              flight;
	LrgLoad                load;
	gdouble                at[3] = { x, 0.11, 1.35 };
	const gdouble          way[3] = { 0.0, -0.05, -1.0 };
	gdouble                v[3];
	const gdouble          slow = 12.0;
	const gdouble          step = 1.0 / (FRAMES * slow * 20.0);
	GString               *said = g_string_new ("Worked out: ");
	guint                  hops = 0;
	guint                  i;
	guint                  k;

	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 2700.0 * 4.0 / 3.0 * G_PI * 8e-6, 0.04, 20.0, 0.0);
	load.length = 0.04;
	lrg_flight_init (&flight, &load, way, 0.0, 0.0, NULL, 7);
	for (k = 0; k < 3; k++)
		v[k] = flight.way[k] * load.speed;
	lrg_material_set_base_color (grey, 0.46f, 0.44f, 0.42f, 1.0f);
	lrg_material_set_roughness (grey, 0.7f);
	g_object_set (round, "radius", 0.02f, NULL);
	lrg_mesh_renderer_component_set_material (round, G_OBJECT (grey));
	pebble = lrg_entity3d_new_with_name ("Pebble");
	lrg_entity3d_add_component (pebble, LRG_COMPONENT (round));
	lrg_world3d_add_entity (range->world, pebble);
	clear_lines (range);
	for (i = 0; i < 6 * FRAMES; i++)
	{
		const gdouble before[3] = { at[0], at[1], at[2] };
		Words         words = { "No bullet: a pebble of granite on a pond, by the same law", said->str, "Put in: 4 cm, 90 g, 20 m/s; twelve times slower than life. The water itself is not moved by it here", NULL, NULL, { NULL } };
		const gfloat  place[3] = { (gfloat) at[0], (gfloat) at[1], (gfloat) at[2] };
		const gfloat  eye[3] = { x - 1.6f, 0.50f, (gfloat) at[2] + 0.45f };
		const gfloat  target[3] = { x, -0.06f, (gfloat) at[2] + 0.1f };
		g_autoptr(LrgCamera3D) camera = look (eye, target, 42.0f);
		guint         s;

		for (s = 0; s < 20 && at[1] > -0.3 && at[2] > -4.4; s++)
		{
			v[1] -= 9.81 * step;
			for (k = 0; k < 3; k++)
				at[k] += v[k] * step;
			if (at[1] - 0.02 <= 0.0 && v[1] < 0.0 && at[1] > 0.0)
			{
				const gdouble up[3] = { 0.0, 1.0, 0.0 };
				LrgGlanceCase about;
				LrgGlance     glance;
				gdouble       comes;

				flight.load.speed = sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
				for (k = 0; k < 3; k++)
					flight.way[k] = v[k] / flight.load.speed;
				comes = DEGREES * asin (-flight.way[1]);
				(void) lrg_glance_case_init (&about, &flight.load, "granite", "water", 0.0);
				about.gravity = 9.81;
				if (lrg_flight_glance (&flight, &about, up, &glance, NULL))
				{
					for (k = 0; k < 3; k++)
						v[k] = flight.way[k] * flight.load.speed;
					g_string_append_printf (said, "%s%.0f deg to %.0f deg, %.1f m/s", hops > 0 ? ";  " : "", comes, DEGREES * glance.rise, glance.speed);
					hops++;
				}
				else
				{
					g_string_append_printf (said, "%sat %.0f deg it goes in", hops > 0 ? ";  " : "", comes);
					/* and sinks */
					for (k = 0; k < 3; k++)
						v[k] *= 0.15;
				}
				at[1] = MAX (at[1], 0.0) + (v[1] > 0.0 ? 1e-4 : -0.021);
			}
		}
		words.what = hops > 0 ? said->str : NULL;
		add_line (range, before, at, 0.003, color);
		lrg_entity3d_set_position (pebble, place);
		advance (range, 1.0 / FRAMES);
		draw (film->stage, range, camera, NULL, &words, i == 0);
		keep_frame (film, range, 0.0);
	}
	g_print ("pebble: %s\n", said->str);
	g_string_free (said, TRUE);
	clear_lines (range);
	(void) lrg_world3d_remove_entity (range->world, pebble);
	g_object_unref (pebble);
}

static int
make_film (const gchar *path,
           gint         part,
           gint         width,
           gint         height)
{
	static void (*const plays[]) (Film *, Range *) = { play_paper, play_branch, play_beds, play_plate, play_wall, play_pond };
	g_autofree gchar *silent = g_strconcat (path, ".pictures.mp4", NULL);
	g_autofree gchar *heard = g_strconcat (path, ".wav", NULL);
	g_autofree gchar *quoted = g_shell_quote (silent);
	g_autofree gchar *command = NULL;
	const gchar      *join[] = { "ffmpeg", "-loglevel", "error", "-y", "-i", silent, "-i", heard, "-c:v", "copy", "-c:a", "aac", "-b:a", "192k",
	                             "-movflags", "+faststart", path, NULL };
	gint              status = 1;
	Stage             stage;
	Film              film;
	guint             i;

	if (!open_stage (&stage, width, height))
	{
		g_printerr ("ricochet: no window\n");
		return 1;
	}
	command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r %d -i - -vf vflip "
	                           "-c:v libx264 -preset veryfast -crf 21 -pix_fmt yuv420p %s", width, height, FRAMES, quoted);
	memset (&film, 0, sizeof film);
	film.stage = &stage;
	film.sound = g_array_new (FALSE, FALSE, sizeof (gfloat));
	film.pipe = popen (command, "w");
	for (i = 0; i < G_N_ELEMENTS (plays); i++)
	{
		Range range;

		if (part > 0 && (guint) part != i + 1u)
			continue;
		if (!open_range (&range))
			return 1;
		plays[i] (&film, &range);
		close_range (&range);
	}
	if (film.pipe != NULL)
		(void) pclose (film.pipe);
	(void) write_wav (heard, film.sound);
	if (!g_spawn_sync (NULL, (gchar **) join, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &status, NULL) || !g_spawn_check_wait_status (status, NULL))
		g_printerr ("ricochet: the pictures are in %s and the sound in %s\n", silent, heard);
	else
	{
		(void) remove (silent);
		(void) remove (heard);
	}
	g_print ("%u pictures\n", film.frames);
	g_array_unref (film.sound);
	close_stage (&stage);
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = g_option_context_new ("- bullets that turn over and glance off");
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *film = NULL;
	gint                      part = 0;
	gint                      width = 1280;
	gint                      height = 720;
	gboolean                  license = FALSE;
	const GOptionEntry        entries[] = {
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film with sound (needs ffmpeg)", "FILE" },
		{ "part", 'p', 0, G_OPTION_ARG_INT, &part, "1 paper, 2 a branch, 3 five beds, 4 a plate, 5 a wall and a board, 6 a pebble (default: all)", "N" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "Of the film (default: 1280)", "PIXELS" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "Of the film (default: 720)", "PIXELS" },
		{ "license", 'l', 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Run it from the examples directory.\n\nExamples:\n"
		"  ricochet\n"
		"  ricochet --film /tmp/ricochet.mp4\n"
		"  ricochet --film /tmp/beds.mp4 --part 3\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("ricochet: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("ricochet: %s\n", error->message);
		return 1;
	}
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	width = CLAMP (width, 320, 7680) / 2 * 2;
	height = CLAMP (height, 180, 4320) / 2 * 2;
	return film != NULL ? make_film (film, part, width, height) : print_table ();
}
