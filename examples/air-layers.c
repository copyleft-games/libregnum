/* air-layers.c - gas that has weight, on libregnum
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
 * A bottle of propane leaks on the ground floor of a house with a cellar.  The
 * gas is heavier than air: it pools on the floor, creeps through the bottom of
 * the doorway and runs down the stairwell, and when it reaches the pilot light
 * of the boiler in the cellar it goes off.  With --gas methane everything is
 * the other way round: it gathers under the ceiling of the ground floor, the
 * pilot light in the cellar never smells it, and the one over the door does.
 *
 * It draws a cut through the house, with the gas in colour, and needs neither a
 * window nor a graphics card: every picture is made on the processor
 * (GrlImage).  --film writes a film of it with ffmpeg.
 */

#include <libregnum.h>
#include <graylib.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define STEP       (1.0 / 30.0)
#define EVERY      6u                  /* steps between pictures: the film runs six times as fast */
#define SCALE      10                  /* pixels of a point of the cut */
#define MARGIN     16
#define LEFT       52                  /* room for the scale of metres */
#define LEGEND     120

static const gchar license_text[] =
	"air-layers - gas that has weight\n"
	"Copyright 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n";

/* A box from corner to corner, of the material @material. */
static guint
box (LrgAirGrid *grid,
     gfloat      x0,
     gfloat      y0,
     gfloat      z0,
     gfloat      x1,
     gfloat      y1,
     gfloat      z1,
     guint       material)
{
	const gfloat half[3] = { 0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.5f * (z1 - z0) };
	gfloat       m[16];

	lrg_math3d_identity (m);
	m[12] = 0.5f * (x0 + x1);
	m[13] = 0.5f * (y0 + y1);
	m[14] = 0.5f * (z0 + z1);
	return lrg_air_grid_add_box (grid, half, m, material);
}

/*
 * The house, in metres: a ground floor of 6 x 3 x 4 m with a window that is
 * open, a cellar of 6 x 2.5 x 4 m under it, and a stairwell of 1 x 1 m through
 * the floor at the far end.  Walls, floor and ceiling are 0.25 m of concrete.
 */
static LrgAirGrid *
make_house (void)
{
	const gfloat              min[3] = { -2.0f, -4.0f, -2.0f };
	const gfloat              size[3] = { 12.0f, 11.0f, 8.0f };
	g_autoptr(LrgAirMaterial) concrete = lrg_air_material_new_preset ("concrete");
	LrgAirGrid               *grid = lrg_air_grid_new (min, size, 0.125f);
	const guint               m = lrg_air_grid_add_material (grid, concrete);

	/* the ground floor */
	box (grid, -0.25f, 3.0f, -0.25f, 6.25f, 3.25f, 4.25f, m);
	box (grid, -0.25f, 0.0f, -0.25f, 0.0f, 3.0f, 4.25f, m);
	box (grid, 0.0f, 0.0f, -0.25f, 6.25f, 3.0f, 0.0f, m);
	box (grid, 0.0f, 0.0f, 4.0f, 6.25f, 3.0f, 4.25f, m);
	/* its far wall, with a window of 1 x 1 m that stands open */
	box (grid, 6.0f, 0.0f, -0.25f, 6.25f, 1.0f, 4.25f, m);
	box (grid, 6.0f, 2.0f, -0.25f, 6.25f, 3.0f, 4.25f, m);
	box (grid, 6.0f, 1.0f, -0.25f, 6.25f, 2.0f, 1.5f, m);
	box (grid, 6.0f, 1.0f, 2.5f, 6.25f, 2.0f, 4.25f, m);
	/* the floor, with the stairwell */
	box (grid, -0.25f, -0.25f, -0.25f, 3.5f, 0.0f, 4.25f, m);
	box (grid, 4.5f, -0.25f, -0.25f, 6.25f, 0.0f, 4.25f, m);
	box (grid, 3.5f, -0.25f, -0.25f, 4.5f, 0.0f, 1.5f, m);
	box (grid, 3.5f, -0.25f, 2.5f, 4.5f, 0.0f, 4.25f, m);
	/* the cellar */
	box (grid, -0.25f, -3.0f, -0.25f, 6.25f, -2.75f, 4.25f, m);
	box (grid, -0.25f, -2.75f, -0.25f, 0.0f, -0.25f, 4.25f, m);
	box (grid, 6.0f, -2.75f, -0.25f, 6.25f, -0.25f, 4.25f, m);
	box (grid, 0.0f, -2.75f, -0.25f, 6.25f, -0.25f, 0.0f, m);
	box (grid, 0.0f, -2.75f, 4.0f, 6.25f, -0.25f, 4.25f, m);
	while (lrg_air_grid_update (grid))
		;
	return grid;
}

static GrlColor *
color_of (gfloat r,
          gfloat g,
          gfloat b)
{
	return grl_color_new ((guint8) CLAMP (255.0f * r, 0.0f, 255.0f), (guint8) CLAMP (255.0f * g, 0.0f, 255.0f),
	                      (guint8) CLAMP (255.0f * b, 0.0f, 255.0f), 255);
}

/* Something to point at in the cut: where it is and what it is called. */
typedef struct
{
	gfloat       at[3];
	const gchar *name;
	gboolean     lit;             /* it is a flame that has found the gas */
	gboolean     plain;           /* the name of a room: no ring, no pointer */
} Mark;

/* The cut as a picture: the gas in colour, what is solid in grey, the metres up
 * the side, the bottle and the two flames marked, a bar that says what the
 * colours mean and where flames begin, and what is going on in words. */
static GrlImage *
draw_cut (LrgAirSlice  *slice,
          const gchar  *caption,
          const gchar  *under,
          const gchar  *under_too,
          gfloat        burning_low,
          gfloat        burning_high,
          const gfloat *min,
          gfloat        cell,
          const Mark   *marks,
          guint         n_marks,
          gfloat        limit)         /* the share at which flames begin, in the unit of the bar */
{
	g_autoptr(GrlColor) back = grl_color_new (18, 20, 24, 255);
	g_autoptr(GrlColor) wall = grl_color_new (62, 66, 72, 255);
	g_autoptr(GrlColor) white = grl_color_new (235, 238, 242, 255);
	g_autoptr(GrlColor) grey = grl_color_new (150, 156, 164, 255);
	g_autoptr(GrlColor) flame = grl_color_new (255, 190, 60, 255);
	g_autoptr(GrlImage) small = NULL;
	GrlImage           *out;
	guint               w;
	guint               h;
	gfloat              low;
	gfloat              high;
	gfloat              metre;
	gint                step;
	gint                m;
	guint               x;
	guint               y;
	guint               i;

	lrg_air_slice_get_size (slice, &w, &h);
	lrg_air_slice_get_range (slice, &low, &high);
	small = grl_image_new_color ((gint) w, (gint) h, back);
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			g_autoptr(GrlRectangle) one = grl_rectangle_new ((gfloat) x, (gfloat) (h - 1u - y), 1.0f, 1.0f);
			g_autoptr(GrlColor)     c = NULL;
			gfloat                  value;
			gfloat                  rgb[3];

			if (!lrg_air_slice_get_value (slice, x, y, &value))
			{
				grl_image_draw_rectangle (small, one, wall);
				continue;
			}
			lrg_air_slice_get_color (slice, value, rgb);
			c = color_of (rgb[0], rgb[1], rgb[2]);
			grl_image_draw_rectangle (small, one, c);
		}
	out = grl_image_scaled_nearest (small, (gint) w * SCALE, (gint) h * SCALE);
	{
		g_autoptr(GrlImage) framed = grl_image_new_color ((gint) w * SCALE + LEFT + MARGIN,
		                                                  (gint) h * SCALE + 2 * MARGIN + LEGEND, back);
		g_autoptr(GrlRectangle) from = grl_rectangle_new (0.0f, 0.0f, (gfloat) (w * SCALE), (gfloat) (h * SCALE));
		g_autoptr(GrlRectangle) to = grl_rectangle_new ((gfloat) LEFT, (gfloat) (MARGIN + LEGEND), (gfloat) (w * SCALE),
		                                                (gfloat) (h * SCALE));

		grl_image_draw_image (framed, out, from, to, NULL);
		g_clear_object (&out);
		out = g_object_ref (framed);
	}
#define TO_X(wx) ((gfloat) LEFT + ((wx) - min[0]) / cell * (gfloat) SCALE)
#define TO_Y(wy) ((gfloat) (MARGIN + LEGEND) + ((gfloat) h - ((wy) - min[1]) / cell) * (gfloat) SCALE)
	/* the metres up the side, 0 where the ground floor is */
	metre = 1.0f / cell * (gfloat) SCALE;
	step = metre < 24.0f ? 2 : 1;
	for (m = (gint) ceilf (min[1]); (gfloat) m < min[1] + (gfloat) h * cell; m++)
	{
		g_autofree gchar       *text = NULL;
		g_autoptr(GrlVector2)   from = grl_vector2_new ((gfloat) LEFT - 6.0f, TO_Y ((gfloat) m));
		g_autoptr(GrlVector2)   to = grl_vector2_new ((gfloat) LEFT, TO_Y ((gfloat) m));

		if (m % step != 0)
			continue;
		grl_image_draw_line_ex (out, from, to, 1, grey);
		text = g_strdup_printf ("%d m", m);
		grl_image_draw_text_bitmap (out, text, 4, (gint) TO_Y ((gfloat) m) - 5, 12, grey);
	}
	/* what burns, as a band across the cut */
	if (burning_high > burning_low)
	{
		const gfloat top = TO_Y (burning_high);
		const gfloat bottom = TO_Y (burning_low);
		g_autoptr(GrlRectangle) band = grl_rectangle_new ((gfloat) LEFT, top, (gfloat) (w * SCALE), MAX (bottom - top, 2.0f));

		grl_image_draw_rectangle_lines (out, band, 3, flame);
	}
	/* the bottle and the flames that wait for it */
	for (i = 0; i < n_marks; i++)
	{
		const GrlColor *ink = marks[i].lit ? flame : white;
		const gint      x0 = (gint) TO_X (marks[i].at[0]);
		const gint      y0 = (gint) TO_Y (marks[i].at[1]);
		g_autoptr(GrlVector2) size = grl_image_measure_text_bitmap (marks[i].name, 12);
		/* the name goes on the side where there is room for it */
		const gboolean  left = x0 > (gint) (LEFT + w * SCALE / 2u);
		const gint      text = left ? x0 - 11 - (gint) grl_vector2_get_x (size) : x0 + 11;

		if (marks[i].plain)
		{
			grl_image_draw_text_bitmap (out, marks[i].name, x0, y0 - 5, 12, grey);
			continue;
		}
		grl_image_draw_circle_lines (out, x0, y0, 7, 2, ink);
		grl_image_draw_text_bitmap (out, marks[i].name, text, y0 - 5, 12, ink);
	}
	/* the bar of colours, with the mark where flames begin */
	for (i = 0; i < 128; i++)
	{
		g_autoptr(GrlRectangle) bit = grl_rectangle_new ((gfloat) LEFT + 2.0f * (gfloat) i, 44.0f, 2.0f, 15.0f);
		g_autoptr(GrlColor)     c = NULL;
		gfloat                  rgb[3];

		lrg_air_slice_get_color (slice, low + ((gfloat) i + 0.5f) / 128.0f * (high - low), rgb);
		c = color_of (rgb[0], rgb[1], rgb[2]);
		grl_image_draw_rectangle (out, bit, c);
	}
	if (limit > low && limit < high)
	{
		const gfloat          where = (gfloat) LEFT + 256.0f * (limit - low) / (high - low);
		g_autoptr(GrlVector2) from = grl_vector2_new (where, 40.0f);
		g_autoptr(GrlVector2) to = grl_vector2_new (where, 62.0f);
		g_autofree gchar     *text = g_strdup_printf ("flames from %.1f %%", (gdouble) limit);

		grl_image_draw_line_ex (out, from, to, 2, flame);
		grl_image_draw_text_bitmap (out, text, (gint) where + 6, 64, 12, flame);
	}
	{
		g_autofree gchar *scale_text = g_strdup_printf ("0 to %.1f %s of gas in the air", (gdouble) high,
		                                                lrg_air_slice_get_unit (slice));

		grl_image_draw_text_bitmap (out, caption, LEFT, 8, 20, white);
		grl_image_draw_text_bitmap (out, scale_text, LEFT + 266, 44, 13, white);
		grl_image_draw_text_bitmap (out, under, LEFT, 84, 13, white);
		grl_image_draw_text_bitmap (out, under_too, LEFT, 102, 13, white);
	}
#undef TO_X
#undef TO_Y
	return out;
}

int
main (int   argc,
      char *argv[])
{
	static gchar            *film = NULL;
	static gchar            *pictures = NULL;
	static gchar            *gas_name = NULL;
	static gboolean          license = FALSE;
	static gdouble           seconds = 240.0;
	static gdouble           rate = 12.0;
	const GOptionEntry       entries[] = {
		{ "gas", 'g', 0, G_OPTION_ARG_STRING, &gas_name, "propane (sinks) or methane (rises)", "NAME" },
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film to PATH.mp4 (needs ffmpeg)", "PATH" },
		{ "pictures", 'p', 0, G_OPTION_ARG_FILENAME, &pictures, "Write a picture every ten seconds into DIR", "DIR" },
		{ "seconds", 's', 0, G_OPTION_ARG_DOUBLE, &seconds, "How long it leaks and spreads (240)", "S" },
		{ "rate", 'r', 0, G_OPTION_ARG_DOUBLE, &rate, "Grams a second out of the bottle (12)", "G" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Print the license and exit", NULL },
		{ NULL, 0, 0, 0, NULL, NULL, NULL }
	};
	g_autoptr(GOptionContext) context = g_option_context_new ("- gas that has weight");
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgAirGrid)     grid = NULL;
	g_autoptr(LrgAirFlow)     flow = NULL;
	g_autoptr(LrgAirSnapshot) snap = NULL;
	LrgAirLayers             *layers;
	LrgAirSpecies             species = LRG_AIR_PROPANE;
	const gfloat              bottle[3] = { 1.2f, 1.1f, 2.0f };          /* the valve of the bottle */
	const gfloat              pilot[3] = { 1.0f, -2.5f, 2.0f };          /* the boiler in the cellar */
	const gfloat              over_door[3] = { 5.0f, 2.8f, 2.0f };       /* and a lamp over the door upstairs */
	const gfloat              min[3] = { -0.5f, -3.25f, 2.0f };
	const gfloat              max[3] = { 6.5f, 3.5f, 2.1f };
	gfloat                    lit_low = 0.0f;
	gfloat                    lit_high = 0.0f;
	FILE                     *pipe = NULL;
	gdouble                   went_off = -1.0;
	guint                     cellar;
	guint                     room;
	guint                     source;
	guint                     frame;

	g_option_context_add_main_entries (context, entries, NULL);
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("air-layers: %s\n", error->message);
		return 1;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (gas_name != NULL && g_ascii_strcasecmp (gas_name, "methane") == 0)
		species = LRG_AIR_METHANE;
	else if (gas_name != NULL && g_ascii_strcasecmp (gas_name, "propane") != 0)
	{
		g_printerr ("air-layers: --gas is propane or methane, not \"%s\"\n", gas_name);
		return 1;
	}

	grid = make_house ();
	snap = lrg_air_grid_ref_snapshot (grid);
	room = lrg_air_snapshot_get_room_at (snap, bottle);
	cellar = lrg_air_snapshot_get_room_at (snap, pilot);
	if (room == 0 || cellar == 0 || room == cellar)
	{
		g_printerr ("air-layers: the house has no ground floor and cellar (%u, %u)\n", room, cellar);
		return 1;
	}
	flow = lrg_air_flow_new (grid);
	lrg_air_flow_set_layered (flow, TRUE);
	layers = lrg_air_flow_get_layers (flow);
	source = lrg_air_gas_add_source (lrg_air_flow_get_gas (flow), bottle, species, 1e-3 * rate, 288.0, 0.0);
	g_print ("air-layers: %s out of a bottle at %.1f m, %.0f g/s; ground floor %u, cellar %u, %u and %u layers\n",
	         species == LRG_AIR_PROPANE ? "propane" : "methane", (gdouble) bottle[1], rate, room, cellar,
	         lrg_air_layers_get_n_layers (layers, room), lrg_air_layers_get_n_layers (layers, cellar));
	if (pictures != NULL)
		g_mkdir_with_parents (pictures, 0755);

	for (frame = 0; (gdouble) frame * STEP < seconds; frame++)
	{
		const gdouble time = (gdouble) frame * STEP;
		LrgAirSample  air;
		gdouble       limit[2] = { 0.0, 0.0 };
		gdouble       band[2] = { 0.0, 0.0 };
		gdouble       hot = 0.0;

		lrg_air_flow_step (flow, STEP);
		/* the pilot light of the boiler and the lamp over the door: both try */
		if (lrg_air_layers_get_at (layers, cellar, (gdouble) pilot[1], &air))
			limit[0] = lrg_air_sample_get_flammability (&air, NULL);
		if (lrg_air_layers_get_at (layers, room, (gdouble) over_door[1], &air))
			limit[1] = lrg_air_sample_get_flammability (&air, NULL);
		if (went_off < 0.0 && lrg_air_layers_ignite (layers, cellar, (gdouble) pilot[1]))
		{
			went_off = time;
			g_print ("air-layers: %.1f s - the pilot light in the cellar lights it\n", time);
		}
		if (went_off < 0.0 && lrg_air_layers_ignite (layers, room, (gdouble) over_door[1]))
		{
			went_off = time;
			g_print ("air-layers: %.1f s - the lamp over the door lights it\n", time);
		}
		if (lrg_air_layers_get_burning (layers, cellar, &band[0], &band[1])
		    || lrg_air_layers_get_burning (layers, room, &band[0], &band[1]))
		{
			lit_low = (gfloat) band[0];
			lit_high = (gfloat) band[1];
		}
		if (frame % EVERY == 0)
		{
			g_autoptr(LrgAirState) state = lrg_air_flow_ref_state (flow);
			g_autoptr(LrgAirSlice) slice = lrg_air_slice_new (state, LRG_AIR_QUANTITY_GAS, species, min, max, 2, 2.0f, 0.125f);
			g_autoptr(GrlImage)    picture = NULL;
			g_autofree gchar      *caption = NULL;
			g_autofree gchar      *under = NULL;
			g_autofree gchar      *under_too = NULL;
			gdouble                down = 0.0;
			gdouble                up = 0.0;

			if (lrg_air_layers_get_at (layers, cellar, -2.6, &air))
			{
				down = 100.0 * lrg_air_sample_get_fraction (&air, species);
				hot = (gdouble) air.temperature - 273.15;
			}
			if (lrg_air_layers_get_at (layers, room, 2.8, &air))
			{
				up = 100.0 * lrg_air_sample_get_fraction (&air, species);
				hot = MAX (hot, (gdouble) air.temperature - 273.15);
			}
			/* the same colours from frame to frame: up to twice the lower limit
			 * of flames, which is 2.1 % for propane and 5 % for methane */
			lrg_air_slice_set_range (slice, 0.0f, species == LRG_AIR_PROPANE ? 4.2f : 10.0f);
			caption = g_strdup_printf ("%s, %.3g g/s at %.1f m%s   %3.0f s", species == LRG_AIR_PROPANE ? "Propane" : "Methane",
			                           rate, (gdouble) bottle[1], went_off >= 0.0 ? "   IT WENT OFF" : "", time);
			under = g_strdup_printf ("%s in the air: %.2f %% on the cellar floor, %.2f %% under the ceiling upstairs",
			                         species == LRG_AIR_PROPANE ? "Propane" : "Methane", down, up);
			under_too = g_strdup_printf ("the pilot light in the cellar has %.2f of what it needs to catch;"
			                             " the air is %.0f C", limit[0], hot);
			{
				const Mark marks[] = {
					{ { bottle[0], bottle[1], bottle[2] }, species == LRG_AIR_PROPANE ? "the bottle leaks here"
					                                                                    : "the pipe leaks here", FALSE, FALSE },
					{ { pilot[0], pilot[1], pilot[2] }, "boiler's pilot light", limit[0] >= 1.0, FALSE },
					{ { over_door[0], over_door[1], over_door[2] }, "lamp over the door", limit[1] >= 1.0, FALSE },
					{ { 0.2f, 2.65f, 2.0f }, "GROUND FLOOR", FALSE, TRUE },
					{ { 0.2f, -0.45f, 2.0f }, "CELLAR", FALSE, TRUE }
				};

				picture = draw_cut (slice, caption, under, under_too, lit_low, lit_high, min, 0.125f, marks, G_N_ELEMENTS (marks),
				                    species == LRG_AIR_PROPANE ? 2.1f : 5.0f);
			}
			if (film != NULL && pipe == NULL)
			{
				g_autofree gchar *quoted = g_shell_quote (film);
				g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f image2pipe -framerate 30 -i - "
				                                             "-vf 'crop=trunc(iw/2)*2:trunc(ih/2)*2' -c:v libx264 -crf 18 "
				                                             "-pix_fmt yuv420p %s", quoted);

				pipe = popen (command, "w");
				if (pipe == NULL)
					g_printerr ("air-layers: cannot start ffmpeg\n");
			}
			if (pipe != NULL)
			{
				gsize   size = 0;
				guint8 *data = grl_image_export_to_memory (picture, ".png", &size);

				if (data != NULL)
					(void) fwrite (data, 1, size, pipe);
				g_free (data);
			}
			if (pictures != NULL && frame % (EVERY * 50u) == 0)
			{
				g_autofree gchar *path = g_strdup_printf ("%s/%s-%03.0fs.png", pictures,
				                                          species == LRG_AIR_PROPANE ? "propane" : "methane", time);

				if (!grl_image_export (picture, path))
					g_printerr ("air-layers: cannot write %s\n", path);
			}
		}
		/* a few seconds of the fire are enough to see */
		if (went_off >= 0.0 && time > went_off + 4.0)
			break;
	}
	lrg_air_gas_remove (lrg_air_flow_get_gas (flow), source);
	if (pipe != NULL)
		pclose (pipe);
	if (went_off < 0.0)
		g_print ("air-layers: nothing went off in %.0f s\n", seconds);
	return 0;
}
