/* air-water.c - air and liquid joined, on libregnum
 *
 * Copyright 2026 Zach Podbielniak
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * data/bond/works.rlevel is an ordinary level with one bond3d, brim.rlevel one with a
 * liquid3d.  This program opens taps and valves, lets a bell and a block down and
 * moves the camera; the rest follows.
 *
 *   air-water                         in a window
 *   air-water --film works.mp4        a film of it with its sound (needs ffmpeg)
 *   air-water --picture 20 one.png    one moment
 *   air-water --numbers               no pictures: what the gauges say
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define WIDTH      1920
#define HEIGHT     1080
#define RATE       48000u
#define FULL_SCALE 90.0f        /* dB of a full sample, the same for the whole film */
#define BLOCK      27.0         /* litres of the block on the crane */
#define LIP        1.45         /* height of the lip of the tank */
#define N_BUBBLES  96u

static const gchar license_text[] =
	"air-water - air and liquid joined\n"
	"Copyright 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n";

/* From when on the camera is where, and how many steps go by for a picture. */
typedef struct
{
	gdouble      from;            /* s of the film */
	gfloat       eye[3];
	gfloat       target[3];
	gfloat       fov;
	guint        steps;
	guint        skip;            /* s that go by unseen before it */
	const gchar *title;
} Shot;

enum
{
	SIPHON,
	FLOOD,
	VALVE,
	BELL,
	BRIM,
	OIL,
	KETTLE
};

static const Shot shots[] = {
	{ 0.0, { 11.6f, 1.75f, 4.2f }, { 11.7f, 0.80f, 0.0f }, 40.0f, 8, 0, "A siphon, once it is full, runs by itself" },
	{ 9.0, { -1.6f, 3.3f, 7.4f }, { -1.0f, 1.75f, 0.0f }, 42.0f, 3, 0, "A closed cabin is flooded from below" },
	{ 20.0, { -2.3f, 3.2f, 5.6f }, { -1.9f, 1.95f, 0.0f }, 42.0f, 1, 70, "A valve in its roof is opened" },
	{ 43.0, { 2.6f, 3.5f, 7.2f }, { 1.9f, 2.0f, 0.0f }, 44.0f, 1, 0, "A bell is let down: its air is pressed together" },
	{ 55.0, { 0.62f, 1.80f, 2.75f }, { 0.14f, 1.22f, 0.0f }, 37.0f, 2, 35, "What goes into water pushes as much of it aside" },
	{ 84.0, { 7.2f, 2.3f, 5.6f }, { 7.0f, 0.9f, -0.2f }, 44.0f, 1, 0, "Crude oil burns on water: a millimetre thin it would go out" },
	{ 95.0, { 16.3f, 1.55f, 3.6f }, { 16.5f, 1.3f, 0.0f }, 44.0f, 20, 0, "A kettle on a cold day" }
};
#define FILM_END 109.0

typedef struct
{
	LrgWorld3D       *world;
	LrgLevel         *level;
	LrgBondComponent *bond;        /* NULL in the level with the tank */
	LrgEntity3D      *ear;
	LrgAudioMixer    *mixer;
	LrgLiquidSound   *runs;        /* water that falls into the measuring glass */
	LrgEntity3D      *bubbles[N_BUBBLES];
	guint             shot;
	gboolean          full;        /* the basin was */
	gfloat            bell;        /* m it has been let down */
	gfloat            block;       /* height of its middle */
	gdouble           before;      /* litres in the measuring glass at first */
	gdouble           needle;      /* Pa on the gauge of the cabin, which takes a moment */
} Works;

static LrgComponent *
part (Works       *works,
      const gchar *name,
      GType        type)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_name (works->world, name);
	LrgComponent *found = entity != NULL ? lrg_entity3d_get_component (entity, type) : NULL;

	if (found == NULL)
		g_error ("air-water: the level has no \"%s\"", name);
	return found;
}

/* From when on a level has to run to be right at @time: the bell and the valve need the
 * basin that was filled before, the other things do not know of each other. */
static gdouble
begins_at (gdouble time)
{
	guint i = G_N_ELEMENTS (shots) - 1u;

	while (i > 0 && shots[i].from > time)
		i--;
	return shots[i == VALVE || i == BELL ? FLOOD : i].from;
}

static const Shot *
shot_at (gdouble time)
{
	guint i = G_N_ELEMENTS (shots);

	while (i > 1u && shots[i - 1u].from > time)
		i--;
	return &shots[i - 1u];
}

/* Particles for an entity that has a place for them. */
static gboolean
dress (Works        *works,
       const gchar  *data,
       const gchar  *name,
       const gchar  *file,
       GError      **error)
{
	g_autofree gchar            *path = g_build_filename (data, "bond", file, NULL);
	g_autoptr(LrgParticleAsset)  asset = lrg_particle_asset_new_from_file (path, error);

	if (asset == NULL)
		return FALSE;
	g_object_set (part (works, name, LRG_TYPE_PARTICLE_COMPONENT), "asset", asset, NULL);
	return TRUE;
}

static gboolean
works_open (Works        *works,
            const gchar  *data,
            guint         shot,
            gboolean      sound,
            GError      **error)
{
	g_autofree gchar *path = g_build_filename (data, "bond", shot == BRIM ? "brim.rlevel" : "works.rlevel", NULL);
	guint             i;

	memset (works, 0, sizeof *works);
	works->shot = shot;
	works->block = 2.0f;
	works->world = lrg_world3d_new ();
	works->level = lrg_level_load_world3d (path, works->world, error);
	if (works->level == NULL)
		return FALSE;
	if (shot == BRIM)
	{
		lrg_world3d_ensure_physics (works->world);
		if (sound)
			works->runs = lrg_liquid_sound_new (NULL, RATE, 7);
		{
			LrgLiquidComponent *water = LRG_LIQUID_COMPONENT (part (works, "Water", LRG_TYPE_LIQUID_COMPONENT));
			const GrlColor      ink = { 10, 44, 82, 255 };
			const GrlColor      foam = { 205, 222, 236, 255 };

			/* a drop of ink in it, or 40 cm of water could not be told from air */
			(void) lrg_liquid_component_prepare (water);
			lrg_water_surface_set_colors (lrg_liquid_component_get_surface (water), &ink, &ink, &foam);
			lrg_water_surface_set_absorption (lrg_liquid_component_get_surface (water), 2.6f, 1.1f, 0.5f);
		}
		return TRUE;
	}
	if (!dress (works, data, "Flames", "flames.rparticles", error) || !dress (works, data, "Steam", "steam.rparticles", error))
		return FALSE;
	lrg_world3d_ensure_physics (works->world);
	works->bond = lrg_bond_component_find (works->world);
	works->ear = lrg_entity3d_new_with_name ("Ears");
	lrg_world3d_add_entity (works->world, works->ear);
	lrg_world3d_set_audio_listener (works->world, works->ear);
	if (sound)
	{
		g_autoptr(LrgAirSoundComponent) hears = g_object_new (LRG_TYPE_AIR_SOUND_COMPONENT, "size-x", 27.0f, "size-y", 6.5f, "size-z", 14.0f,
		                                                      "cell", 0.25f, "live-cell", 0.0f, "full-scale", FULL_SCALE, NULL);
		g_autoptr(LrgEntity3D)          place = lrg_entity3d_new_with_name ("Sound");
		const gfloat                    at[3] = { 7.5f, -0.5f, 2.0f };

		works->mixer = lrg_audio_mixer_new (RATE, 2);
		lrg_air_sound_component_set_mixer (hears, works->mixer);
		lrg_entity3d_add_component (place, LRG_COMPONENT (hears));
		lrg_entity3d_set_position (place, at);
		lrg_world3d_add_entity (works->world, place);
	}
	/* bubbles to look at */
	for (i = 0; i < N_BUBBLES; i++)
	{
		g_autoptr(LrgMeshRendererComponent) ball = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_ICO_SPHERE);
		g_autoptr(LrgAirSurfaceComponent)   soft = lrg_air_surface_component_new (NULL);

		g_object_set (ball, "radius", 1.0f, "color-r", 0.85f, "color-g", 0.95f, "color-b", 1.0f, "color-a", 0.55f, "roughness", 0.05f, NULL);
		lrg_air_surface_component_set_solid (soft, FALSE);
		works->bubbles[i] = lrg_entity3d_new ();
		lrg_entity3d_add_component (works->bubbles[i], LRG_COMPONENT (ball));
		lrg_entity3d_add_component (works->bubbles[i], LRG_COMPONENT (soft));
		lrg_entity3d_set_visible (works->bubbles[i], FALSE);
		lrg_world3d_add_entity (works->world, works->bubbles[i]);
	}
	(void) lrg_liquid_component_prepare (LRG_LIQUID_COMPONENT (part (works, "Water", LRG_TYPE_LIQUID_COMPONENT)));
	return TRUE;
}

static void
works_close (Works *works)
{
	guint i;

	for (i = 0; i < N_BUBBLES; i++)
		g_clear_object (&works->bubbles[i]);
	g_clear_object (&works->ear);
	g_clear_object (&works->world);
	g_clear_object (&works->level);
	g_clear_object (&works->mixer);
	g_clear_object (&works->runs);
}

static void
move_by (Works       *works,
         const gchar *name,
         gfloat       up)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (works->world, name);
	gfloat       at[3];

	lrg_entity3d_get_world_position (entity, at);
	at[1] += up;
	lrg_entity3d_set_world_position (entity, at);
}

static LrgLiquidFlow *
floors (Works *works)
{
	return lrg_liquid_component_get_flow (LRG_LIQUID_COMPONENT (part (works, "Water", LRG_TYPE_LIQUID_COMPONENT)));
}

static gdouble
surface_at (Works *works,
            gfloat x,
            gfloat y,
            gfloat z)
{
	const gfloat    at[3] = { x, y, z };
	LrgLiquidFlow  *flow = floors (works);
	LrgLiquidSample s;

	return flow != NULL && lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), at, &s) ? s.surface : 0.0;
}

static gdouble
basin_level (Works *works)
{
	/* the mean of its open part, waves aside */
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < 24u; i++)
		sum += surface_at (works, 0.2f + 0.5f * (gfloat) (i % 8u), 0.5f, -1.3f + 1.0f * (gfloat) (i / 8u));
	return sum / 24.0;
}

/* Height of the water in the tank, beside the block. */
static gdouble
tank_level (Works *works)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < 32u; i++)
		sum += surface_at (works, (i % 2u != 0 ? 0.175f : -0.425f) + 0.05f * (gfloat) (i % 4u), 0.9f, -0.175f + 0.05f * (gfloat) (i / 4u));
	return sum / 32.0;
}

/* Litres in the measuring glass. */
static gdouble
glass_volume (Works *works)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < 48u; i++)
	{
		const gdouble high = surface_at (works, 0.625f + 0.05f * (gfloat) (i % 6u), 0.9f, -0.175f + 0.05f * (gfloat) (i / 6u));

		sum += high > 0.85 ? high - 0.85 : 0.0;
	}
	return 1e3 * sum * 0.05 * 0.05;
}

/* Litres of the block that are under water. */
static gdouble
block_volume (Works *works)
{
	return CLAMP ((tank_level (works) - (works->block - 0.15)) / 0.3, 0.0, 1.0) * BLOCK;
}

/* A smooth way from 0 to 1. */
static gfloat
ease (gdouble time,
      gdouble from,
      gdouble until)
{
	const gdouble t = CLAMP ((time - from) / (until - from), 0.0, 1.0);

	return (gfloat) (t * t * (3.0 - 2.0 * t));
}

static void
hang (Works       *works,
      const gchar *name,
      gfloat       high,
      gfloat       length)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (works->world, name);
	gfloat       at[3];

	lrg_entity3d_get_world_position (entity, at);
	at[1] = high;
	lrg_entity3d_set_world_position (entity, at);
	if (length > 0.0f)
		lrg_entity3d_set_scale_xyz (entity, 1.0f, length, 1.0f);
}

/* What somebody does there, @gone seconds of the film into a shot; before 0 for what is
 * not seen. */
static void
direct (Works  *works,
        gdouble gone)
{
	const guint  n = works->shot;
	const gfloat down = n == BELL ? 3.3f * ease (gone, 1.0, 9.0) : 0.0f;

	if (n == BRIM)
	{
		/* poured in until it runs over, and then the measuring glass is emptied */
		g_object_set (part (works, "Tap", LRG_TYPE_LIQUID_SOURCE_COMPONENT), "rate", gone < -34.0 ? 0.02f : 0.0f, NULL);
		g_object_set (part (works, "Drain", LRG_TYPE_LIQUID_SOURCE_COMPONENT), "rate", gone < -0.5 ? -0.02f : 0.0f, NULL);
		works->block = 2.0f - 0.85f * ease (gone, 1.0, 9.5) + 0.85f * ease (gone, 21.0, 28.0);
		hang (works, "Block", works->block, 0.0f);
		hang (works, "Hook", works->block + 0.175f, 0.0f);
		hang (works, "Cable", 0.5f * (works->block + 0.2f + 2.82f), 2.82f - works->block - 0.2f);
		return;
	}
	works->full = works->full || basin_level (works) > 2.85;
	g_object_set (part (works, "Siphon", LRG_TYPE_PIPE_COMPONENT), "open", n > SIPHON || gone >= 1.0 ? 1.0f : 0.0f, NULL);
	g_object_set (part (works, "Main", LRG_TYPE_LIQUID_SOURCE_COMPONENT), "rate", n >= FLOOD && n <= VALVE && !works->full ? 1.2f : 0.0f, NULL);
	g_object_set (part (works, "Vent", LRG_TYPE_PIPE_COMPONENT), "open", n > VALVE || (n == VALVE && gone >= 2.0) ? 1.0f : 0.0f, NULL);
	g_object_set (part (works, "Oil", LRG_TYPE_BOND_SOURCE_COMPONENT), "rate", n == OIL && gone < 1.3 ? 3500.0f : 0.0f, "lit",
	              n == OIL && gone >= 2.0 && gone < 3.0, NULL);
	g_object_set (part (works, "Diver", LRG_TYPE_BOND_SOURCE_COMPONENT), "rate", n == BELL && gone >= 3.0 ? 8.0f : 0.0f, NULL);
	g_object_set (part (works, "Kettle", LRG_TYPE_VESSEL_COMPONENT), "watts", n == KETTLE ? 3000.0f : 0.0f, NULL);
	/* the basin is out of sight by then, and 20 times as fast it would cost the most */
	if (n == KETTLE)
		lrg_component_set_enabled (part (works, "Water", LRG_TYPE_LIQUID_COMPONENT), FALSE);
	if (down > works->bell)
	{
		static const gchar *const parts[] = { "Bell", "Bell glass", "Bell rim", "Bell top", "Bell rope" };
		guint                     i;

		for (i = 0; i < G_N_ELEMENTS (parts); i++)
			move_by (works, parts[i], works->bell - down);
		works->bell = down;
	}
}

static void
show_bubbles (Works *works)
{
	guint         n;
	const gfloat *b = lrg_bond_get_bubbles (lrg_bond_component_get_bond (works->bond), &n);
	guint         i;

	for (i = 0; i < N_BUBBLES; i++)
	{
		/* some of each cloud, each at its place in it */
		const guint   cloud = n > 0 ? i % (n / 6u) : 0;
		const gboolean on = n > 0 && i < 4u * (n / 6u);

		lrg_entity3d_set_visible (works->bubbles[i], on);
		if (on)
		{
			const gfloat *c = b + 6u * cloud;
			const gfloat  turn = 2.4f * (gfloat) i;
			const gfloat  off = c[3] * 0.8f * sqrtf ((gfloat) (i % 7u) / 7.0f);
			const gfloat  at[3] = { c[0] + off * cosf (turn), c[1] + 0.05f * sinf (5.0f * turn), c[2] + off * sinf (turn) };
			const gfloat  size = MAX (0.5f * c[4], 0.008f);

			lrg_entity3d_set_position (works->bubbles[i], at);
			lrg_entity3d_set_scale_xyz (works->bubbles[i], size, 0.7f * size, size);
		}
	}
}

/* One step, and what is heard of it, which may be NULL. */
static void
works_step (Works   *works,
            gdouble  gone,
            guint    steps,
            GArray  *heard)
{
	const Shot *shot = &shots[works->shot];
	guint       i;

	direct (works, gone);
	if (works->ear != NULL)
		lrg_entity3d_set_position (works->ear, shot->eye);
	for (i = 0; i < steps; i++)
		lrg_world3d_step (works->world, 1.0f / 60.0f);
	lrg_world3d_update (works->world, 1.0f / 60.0f);
	if (works->bond != NULL)
	{
		const gfloat         cabin[3] = { -2.0f, 2.35f, -0.5f };
		LrgAirFlowComponent *air = lrg_air_flow_component_find (works->world);
		LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
		LrgAirSample         s;

		if (flow != NULL && lrg_air_flow_sample (flow, cabin, &s))
			works->needle += (s.pressure - works->needle) * (works->needle > 0.0 ? 1.0 - exp (-(gdouble) steps / 20.0) : 1.0);
		show_bubbles (works);
	}
	if (works->mixer != NULL)
	{
		gsize              n = 0;
		g_autofree gfloat *piece = lrg_audio_mixer_render (works->mixer, RATE / 60u, &n);

		if (heard != NULL)
			g_array_append_vals (heard, piece, (guint) MIN (n, RATE / 60u * 2u));
	}
	if (works->runs != NULL && floors (works) != NULL)
	{
		const gfloat into[3] = { 0.75f, 1.0f, 0.0f };
		gfloat       piece[RATE / 60u];
		/* pascal at a metre, from as far as the camera is, in samples */
		const gfloat gain = 1.0f / hypotf (shot->eye[0] - into[0], shot->eye[2]) / (2e-5f * powf (10.0f, FULL_SCALE / 20.0f) * (gfloat) G_SQRT2);

		lrg_liquid_sound_listen_to_flow (works->runs, floors (works), into, 1.0f, NULL);
		lrg_liquid_sound_render (works->runs, FALSE, piece, RATE / 60u);
		for (i = 0; heard != NULL && i < RATE / 60u; i++)
		{
			const gfloat both[2] = { piece[i] * gain, piece[i] * gain };

			g_array_append_vals (heard, both, 2);
		}
	}
}

/* The shot at @time, with all that has to be there: a level of its own where it needs
 * one, and what goes by unseen. */
static gboolean
works_enter (Works        *works,
             const gchar  *data,
             guint         shot,
             gboolean      sound,
             GError      **error)
{
	guint i;

	if ((shot == BRIM) != (works->shot == BRIM) || works->world == NULL)
	{
		if (works->world != NULL)
			works_close (works);
		if (!works_open (works, data, shot, sound, error))
			return FALSE;
	}
	works->shot = shot;
	for (i = shots[shot].skip * 60u; i > 0; i--)
		works_step (works, -(gdouble) i / 60.0, 1, NULL);
	if (shot == BRIM)
		works->before = glass_volume (works);
	return TRUE;
}

/* What the instruments say. */
static void
gauges (Works *works,
        gchar *out,
        gsize  size)
{
	LrgAirFlowComponent *air = lrg_air_flow_component_find (works->world);
	LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	const guint          n = works->shot;
	LrgBondVessel        v;
	LrgBondVessel        w;
	LrgBondFlow          f;
	LrgAirSample         s;
	const gfloat         kitchen[3] = { 16.5f, 2.2f, -1.5f };

	*out = '\0';
	if (n == SIPHON && lrg_vessel_component_get_state (LRG_VESSEL_COMPONENT (part (works, "Tank", LRG_TYPE_VESSEL_COMPONENT)), &v)
	    && lrg_vessel_component_get_state (LRG_VESSEL_COMPONENT (part (works, "Can", LRG_TYPE_VESSEL_COMPONENT)), &w)
	    && lrg_pipe_component_get_flow (LRG_PIPE_COMPONENT (part (works, "Siphon", LRG_TYPE_PIPE_COMPONENT)), &f))
		g_snprintf (out, size, "%.2f litres a second,  %.0f above,  %.0f below", 1e3 * f.liquid, 1e3 * v.liquid_volume, 1e3 * w.liquid_volume);
	else if ((n == FLOOD || n == VALVE) && lrg_pipe_component_get_flow (LRG_PIPE_COMPONENT (part (works, "Vent", LRG_TYPE_PIPE_COMPONENT)), &f))
	{
		const gdouble high = CLAMP (surface_at (works, -2.8f, 1.05f, -0.8f) - 1.0, 0.0, 1.5);

		if (n == VALVE && high > 1.497)
			g_snprintf (out, size, "Outside %.2f m,  the cabin is full,  %.0f hPa", basin_level (works), 1e-2 * works->needle);
		else
			g_snprintf (out, size, "Outside %.2f m,  in the cabin %.2f m of 1.50,  air at %.0f hPa,  %.0f g/s leave", basin_level (works), high,
			            1e-2 * works->needle, 1e3 * MAX (f.gas, 0.0));
	}
	else if (n == BELL && lrg_vessel_component_get_state (LRG_VESSEL_COMPONENT (part (works, "Bell", LRG_TYPE_VESSEL_COMPONENT)), &v))
		g_snprintf (out, size, "Mouth %.2f m under water,  %.0f hPa,  air %.0f %% of the bell,  the basin stands at %.3f m",
		            MAX (basin_level (works) - (gdouble) v.position[1], 0.0), 1e-2 * v.air.pressure, 100.0 * v.gas_volume / (v.area * v.height),
		            basin_level (works));
	else if (n == BRIM)
		g_snprintf (out, size, "Under water %.1f litres of the block,  ran over %.1f litres,  level %+.1f mm", block_volume (works),
		            MAX (glass_volume (works) - works->before, 0.0), 1e3 * (tank_level (works) - LIP));
	else if (n == OIL)
	{
		GArray *all = lrg_bond_get_slicks (lrg_bond_component_get_bond (works->bond));

		if (all->len > 0)
		{
			const LrgBondSlick *one = &g_array_index (all, LrgBondSlick, 0);

			g_snprintf (out, size, "%.1f kg,  %.1f mm thick,  %.1f m across,  %.2f MW", one->mass, 1e3 * one->thickness, 2.0 * one->radius, 1e-6 * one->fire);
		}
	}
	else if (n == KETTLE && flow != NULL && lrg_air_flow_sample (flow, kitchen, &s)
	         && lrg_vessel_component_get_state (LRG_VESSEL_COMPONENT (part (works, "Kettle", LRG_TYPE_VESSEL_COMPONENT)), &v))
	{
		g_autoptr(LrgVolatility) water = lrg_volatility_new_preset (NULL);

		g_snprintf (out, size, "Water %.0f \302\260C,  air %.0f \302\260C and %.0f %% humid,  window %.0f %% white", v.temperature - 273.15,
		            s.temperature - 273.15,
		            100.0 * lrg_air_sample_get_fraction (&s, LRG_AIR_WATER_VAPOUR) * s.pressure / lrg_volatility_get_pressure (water, s.temperature),
		            100.0 * lrg_dew_component_get_fog (LRG_DEW_COMPONENT (part (works, "Window", LRG_TYPE_DEW_COMPONENT))));
	}
}

static int
run_numbers (const gchar *data,
             gdouble      from,
             gdouble      until)
{
	g_autoptr(GError) error = NULL;
	Works             works = { NULL };
	const Shot       *last = NULL;
	guint             frame;

	for (frame = (guint) (60.0 * begins_at (from)); frame < (guint) (until * 60.0); frame++)
	{
		const gdouble time = frame / 60.0;
		const Shot   *shot = shot_at (time);
		gchar         text[256];

		if (shot != last && !works_enter (&works, data, (guint) (shot - shots), FALSE, &error))
		{
			g_printerr ("air-water: %s\n", error->message);
			return 1;
		}
		last = shot;
		works_step (&works, time - shot->from, shot->steps, NULL);
		if (frame % 30u != 0 || time < from)
			continue;
		gauges (&works, text, sizeof text);
		g_print ("%5.1f  %s\n", time, text);
	}
	works_close (&works);
	return 0;
}

/* Letters large enough to read, from where systems have them. */
static Font
load_font (gint size)
{
	static const gchar *const places[] = {
		"/usr/share/fonts/rsms-inter-vf-fonts/InterVariable.ttf", "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
		"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/liberation-sans-fonts/LiberationSans-Regular.ttf",
		"/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf"
	};
	Font  font = GetFontDefault ();
	int   letters[224];
	guint i;

	/* Latin, for the sign of a degree */
	for (i = 0; i < G_N_ELEMENTS (letters); i++)
		letters[i] = (int) i + 32;
	for (i = 0; i < G_N_ELEMENTS (places); i++)
		if (g_file_test (places[i], G_FILE_TEST_EXISTS))
		{
			font = LoadFontEx (places[i], size, letters, G_N_ELEMENTS (letters));
			break;
		}
	SetTextureFilter (font.texture, TEXTURE_FILTER_BILINEAR);
	return font;
}

/* Numbers beside the marks of the two scales, where the picture has them. */
static void
write_scales (const Camera3D *camera,
              Font            font,
              gint            width,
              gint            height)
{
	const gfloat unit = (gfloat) height / 1080.0f;
	gint         i;

	for (i = -1; i <= 1; i++)
	{
		const Vector2 at = GetWorldToScreenEx ((Vector3) { -0.355f, (gfloat) LIP + 0.05f * (gfloat) i, 0.2525f }, *camera, width, height);

		DrawTextEx (font, i == 0 ? "lip" : i > 0 ? "+50 mm" : "-50 mm", (Vector2) { at.x, at.y - 13.0f * unit }, 26.0f * unit, 0.0f,
		            (Color) { 250, 250, 246, 255 });
	}
	for (i = 0; i <= 3; i++)
	{
		const Vector2    at = GetWorldToScreenEx ((Vector3) { 0.695f, 0.85f + (gfloat) i / 12.0f, 0.2525f }, *camera, width, height);
		g_autofree gchar *text = g_strdup_printf ("%d l", 10 * i);

		DrawTextEx (font, text, (Vector2) { at.x, at.y - 13.0f * unit }, 26.0f * unit, 0.0f, (Color) { 250, 250, 246, 255 });
	}
}

/* What is seen, what the instruments say, and what a full sample is. */
static void
write_caption (Works       *works,
               gdouble      gone,
               const gchar *more,
               Font         large,
               Font         small,
               gint         width,
               gint         height)
{
	const Shot       *shot = &shots[works->shot];
	const gfloat      unit = (gfloat) height / 1080.0f;
	const guchar      seen = (guchar) (255.0f * CLAMP (gone / 0.35, 0.0, 1.0));
	const Color       white = { 246, 243, 236, seen };
	const Color       grey = { 208, 205, 198, seen };
	const gfloat      left = 64.0f * unit;
	g_autofree gchar *title = shot->steps > 1 ? g_strdup_printf ("%s (%u times as fast)", shot->title, shot->steps) : g_strdup (shot->title);
	g_autofree gchar *gain = g_strdup_printf ("Volume: %.0f dB is full scale", (gdouble) FULL_SCALE);
	const Vector2     size = MeasureTextEx (small, gain, 34.0f * unit, 0.0f);

	DrawRectangleGradientV (0, height - (gint) (230.0f * unit), width, (gint) (230.0f * unit), (Color) { 0, 0, 0, 0 }, (Color) { 0, 0, 0, 200 });
	DrawTextEx (large, title, (Vector2) { left, (gfloat) height - 150.0f * unit }, 56.0f * unit, 0.0f, white);
	DrawTextEx (small, more, (Vector2) { left, (gfloat) height - 82.0f * unit }, 34.0f * unit, 0.0f, grey);
	DrawTextEx (small, gain, (Vector2) { (gfloat) width - left - size.x, (gfloat) height - 82.0f * unit }, 34.0f * unit, 0.0f, grey);
}

static FILE *
open_film (const gchar *path)
{
	g_autofree gchar *quoted = g_shell_quote (path);
	g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - -vf vflip "
	                                             "-c:v libx264 -preset veryfast -crf 17 -pix_fmt yuv420p -movflags +faststart %s",
	                                             WIDTH, HEIGHT, quoted);

	return popen (command, "w");
}

static gboolean
join_sound (const gchar *pictures,
            const gchar *sound,
            const gchar *film)
{
	const gchar *const argv[] = { "ffmpeg", "-loglevel", "error", "-y", "-i", pictures, "-i", sound, "-c:v", "copy", "-c:a", "aac",
	                              "-b:a", "256k", "-shortest", "-movflags", "+faststart", film, NULL };
	gint               status = 1;

	return g_spawn_sync (NULL, (gchar **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &status, NULL)
	       && g_spawn_check_wait_status (status, NULL);
}

static int
run_pictures (const gchar *data,
              const gchar *film,
              const gchar *wav,
              const gchar *picture,
              gdouble      moment,
              gdouble      from,
              gdouble      until)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GrlRenderTexture)   canvas = NULL;
	g_autoptr(GArray)             sound = g_array_new (FALSE, TRUE, sizeof (gfloat));
	g_autofree gchar             *silent = film != NULL ? g_strconcat (film, ".pictures.mp4", NULL) : NULL;
	g_autofree gchar             *heard = wav != NULL ? g_strdup (wav) : film != NULL ? g_strconcat (film, ".wav", NULL) : NULL;
	const gboolean                live = film == NULL && picture == NULL;
	const gint                    width = live ? 1280 : WIDTH;
	const gint                    height = live ? 720 : HEIGHT;
	const Shot                   *last = NULL;
	FILE                         *pipe = NULL;
	Works                         works = { NULL };
	Font                          large;
	Font                          small;
	guint                         frame;
	guint                         k;
	int                           status = 0;

	SetTraceLogLevel (LOG_WARNING);
	if (!live)
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	window = grl_window_new (width, height, "air-water");
	if (!IsWindowReady ())
	{
		g_printerr ("air-water: no window\n");
		return 1;
	}
	large = load_font (height * 56 / 1080);
	small = load_font (height * 34 / 1080);
	renderer = lrg_world3d_renderer_new ();
	if (!live)
		canvas = grl_render_texture_new (width, height);
	if (film != NULL)
		pipe = open_film (silent);
	for (frame = (guint) (60.0 * begins_at (picture != NULL ? moment : from)); frame < (guint) (until * 60.0) && status == 0; frame++)
	{
		const gdouble time = frame / 60.0;
		const Shot   *shot = shot_at (time);
		const gdouble gone = time - shot->from;
		const guint   begun = sound->len;
		gboolean      seen = picture != NULL ? time >= moment : time >= from;

		if (live && WindowShouldClose ())
			break;
		if (shot != last && !works_enter (&works, data, (guint) (shot - shots), film != NULL, &error))
		{
			g_printerr ("air-water: %s\n", error->message);
			status = 1;
			break;
		}
		last = shot;
		works_step (&works, gone, shot->steps, time >= from ? sound : NULL);
		/* a picture may jump, a sound has to go out and come in */
		for (k = begun; k < sound->len; k++)
			g_array_index (sound, gfloat, k) *= (gfloat) CLAMP (gone / 0.3, 0.0, 1.0);
		if (!seen)
			continue;
		{
			g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
			const gfloat           drift = 0.008f * (gfloat) gone;
			const Camera3D         lens = { { shot->eye[0] + drift, shot->eye[1], shot->eye[2] - drift },
				                            { shot->target[0], shot->target[1], shot->target[2] }, { 0.0f, 1.0f, 0.0f }, shot->fov, CAMERA_PERSPECTIVE };
			gchar                  text[256];

			lrg_camera3d_set_position_xyz (camera, lens.position.x, lens.position.y, lens.position.z);
			lrg_camera3d_set_target_xyz (camera, lens.target.x, lens.target.y, lens.target.z);
			lrg_camera3d_set_fovy (camera, lens.fovy);
			BeginDrawing ();
			lrg_world3d_renderer_render (renderer, works.world, camera, canvas, live ? 0 : width, live ? 0 : height);
			rlDrawRenderBatchActive ();
			gauges (&works, text, sizeof text);
			if (canvas != NULL)
				grl_render_texture_begin (canvas);
			if (works.shot == BRIM)
				write_scales (&lens, small, width, height);
			write_caption (&works, gone, text, large, small, width, height);
			rlDrawRenderBatchActive ();
			if (pipe != NULL || picture != NULL)
			{
				unsigned char *pixels = rlReadScreenPixels (width, height);
				gint           y;

				/* rlReadScreenPixels() has turned it round */
				for (y = 0; y < height && pipe != NULL && status == 0; y++)
					if (fwrite (pixels + (gsize) (height - 1 - y) * (gsize) width * 4u, 4u, (gsize) width, pipe) != (gsize) width)
						status = 1;
				if (picture != NULL)
				{
					const Image shot_image = { pixels, width, height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };

					status = ExportImage (shot_image, picture) ? 0 : 1;
				}
				RL_FREE (pixels);
			}
			if (canvas != NULL)
				grl_render_texture_end (canvas);
			EndDrawing ();
		}
		if (picture != NULL)
			break;
	}
	if (pipe != NULL)
		status = pclose (pipe) != 0 || status != 0;
	if (film != NULL && status == 0)
	{
		g_autoptr(LrgWaveData) wave = lrg_wave_data_new_from_samples (RATE, 32, 2, (const guint8 *) sound->data, (gsize) sound->len * sizeof (gfloat));
		gfloat                 peak = 0.0f;

		for (k = 0; k < sound->len; k++)
			peak = MAX (peak, fabsf (g_array_index (sound, gfloat, k)));
		g_print ("loudest: %.2f of a full sample\n", (gdouble) peak);
		if (wave == NULL || !lrg_wave_data_export_wav (wave, heard, &error) || !join_sound (silent, heard, film))
		{
			g_printerr ("air-water: no sound: %s\n", error != NULL ? error->message : "ffmpeg");
			status = 1;
		}
		else
			(void) remove (silent);
	}
	if (works.world != NULL)
		works_close (&works);
	lrg_world3d_renderer_release (renderer);
	return status;
}

int
main (int   argc,
      char *argv[])
{
	static gchar      *film = NULL;
	static gchar      *wav = NULL;
	static gchar      *data = NULL;
	static gdouble     moment = -1.0;
	static gdouble     from = 0.0;
	static gdouble     until = FILM_END;
	static gboolean    numbers = FALSE;
	static gboolean    license = FALSE;
	static gchar     **rest = NULL;
	const GOptionEntry entries[] = {
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film with its sound to FILE.mp4 (needs ffmpeg)", "FILE" },
		{ "sound", 's', 0, G_OPTION_ARG_FILENAME, &wav, "Keep the sound of the film in FILE.wav", "FILE" },
		{ "from", 0, 0, G_OPTION_ARG_DOUBLE, &from, "Begin the film or the numbers at SECONDS", "SECONDS" },
		{ "until", 0, 0, G_OPTION_ARG_DOUBLE, &until, "End it at SECONDS", "SECONDS" },
		{ "picture", 'p', 0, G_OPTION_ARG_DOUBLE, &moment, "Write the picture after SECONDS to the file named last", "SECONDS" },
		{ "numbers", 'n', 0, G_OPTION_ARG_NONE, &numbers, "Print what the gauges say, without pictures", NULL },
		{ "data", 'd', 0, G_OPTION_ARG_FILENAME, &data, "Where the levels are (data)", "DIR" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Print the license and exit", NULL },
		{ G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_FILENAME_ARRAY, &rest, NULL, "[PICTURE]" },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	g_autoptr(GOptionContext) context = g_option_context_new ("- air and liquid joined");
	g_autoptr(GError)         error = NULL;

	g_option_context_set_description (context,
		"Examples:\n"
		"  air-water\n"
		"  air-water --film /tmp/works.mp4\n"
		"  air-water --picture 20 /tmp/cabin.png\n"
		"  air-water --numbers\n");
	g_option_context_add_main_entries (context, entries, NULL);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("air-water: %s\n", error->message);
		return 2;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (moment >= 0.0 && (rest == NULL || rest[0] == NULL))
	{
		g_printerr ("air-water: --picture needs a file\n");
		return 2;
	}
	if (!lrg_engine_startup (lrg_engine_get_default (), &error))
	{
		g_printerr ("air-water: %s\n", error->message);
		return 1;
	}
	if (data == NULL)
		data = g_strdup ("data");
	if (numbers)
		return run_numbers (data, from, until);
	return run_pictures (data, film, wav, moment >= 0.0 ? rest[0] : NULL, moment, from, until);
}
