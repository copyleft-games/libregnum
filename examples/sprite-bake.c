/* sprite-bake.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A command line for LrgSpriteBaker: turns a glTF or voxel model and its
 * animations into a pixel art sprite sheet seen from several directions,
 * with an .rsprite file, optional normal and emissive sheets and an enlarged
 * preview.  Without a model it bakes a small dragon built and animated
 * by this file.  Headless: no window, no GL.
 *
 * Run:   ./build/release/examples/sprite-bake --size 32 --zoom 6
 *        ./build/release/examples/sprite-bake --list hero.glb
 *        ./build/release/examples/sprite-bake --size 64 --clip walk=Walking:8 \
 *            --clip idle=Idle:4@6 --view isometric --colors 16 hero.glb
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <libregnum.h>

static gchar    *opt_out = NULL;
static gchar    *opt_name = NULL;
static gchar    *opt_size = NULL;
static gchar    *opt_view = NULL;
static gchar   **opt_clips = NULL;
static gchar    *opt_palette = NULL;
static gchar    *opt_outline = NULL;
static gchar    *opt_outline_color = NULL;
static gchar    *opt_angles = NULL;
static gint      opt_directions = 8;
static gint      opt_colors = 24;
static gint      opt_bands = 3;
static gint      opt_zoom = 0;
static gint      opt_threads = 0;
static gdouble   opt_dither = 0.0;
static gdouble   opt_front = 0.0;
static gdouble   opt_scale = 0.0;
static gboolean  opt_list = FALSE;
static gboolean  opt_shadows = FALSE;
static gboolean  opt_normals = FALSE;
static gboolean  opt_emissive = FALSE;
static gboolean  opt_license = FALSE;

static GOptionEntry entries[] = {
	{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &opt_out, "Folder for the files (default: current folder)", "DIR" },
	{ "name", 'n', 0, G_OPTION_ARG_STRING, &opt_name, "Name of the sheet (default: the model's)", "NAME" },
	{ "size", 's', 0, G_OPTION_ARG_STRING, &opt_size, "Frame size (default: 64)", "N or WxH" },
	{ "scale", 0, 0, G_OPTION_ARG_DOUBLE, &opt_scale, "Pixels per model unit (default: fill the frame)", "N" },
	{ "view", 'v', 0, G_OPTION_ARG_STRING, &opt_view,
	  "side, three-quarter (default), isometric, top-down or a pitch in degrees", "VIEW" },
	{ "directions", 'd', 0, G_OPTION_ARG_INT, &opt_directions, "Directions, 4, 8, 16, ... (default: 8)", "N" },
	{ "angles", 0, 0, G_OPTION_ARG_STRING, &opt_angles, "Directions in degrees instead: 0 south, 90 east", "A,B,..." },
	{ "front", 0, 0, G_OPTION_ARG_DOUBLE, &opt_front, "Yaw of the model's front (0 is +Z, 180 is -Z)", "DEG" },
	{ "clip", 'c', 0, G_OPTION_ARG_STRING_ARRAY, &opt_clips,
	  "A clip: NAME[=SOURCE][:FRAMES[@FPS]], a final ! plays it once; repeatable (default: all, 8 frames)", "CLIP" },
	{ "list", 'l', 0, G_OPTION_ARG_NONE, &opt_list, "List the model's clips and exit", NULL },
	{ "colors", 0, 0, G_OPTION_ARG_INT, &opt_colors, "Colours to extract, 0 for no limit (default: 24)", "N" },
	{ "palette", 'p', 0, G_OPTION_ARG_FILENAME, &opt_palette, "Use the colours of a .hex file (RRGGBB lines)", "FILE" },
	{ "bands", 'b', 0, G_OPTION_ARG_INT, &opt_bands, "Levels of light, 0 for smooth (default: 3)", "N" },
	{ "dither", 0, 0, G_OPTION_ARG_DOUBLE, &opt_dither, "Dither between the levels, 0 .. 1 (default: 0)", "N" },
	{ "shadows", 0, 0, G_OPTION_ARG_NONE, &opt_shadows, "The model casts shadows on itself", NULL },
	{ "outline", 0, 0, G_OPTION_ARG_STRING, &opt_outline, "none, outer (default) or inner", "KIND" },
	{ "outline-color", 0, 0, G_OPTION_ARG_STRING, &opt_outline_color, "One colour for every line", "RRGGBB" },
	{ "normals", 0, 0, G_OPTION_ARG_NONE, &opt_normals, "Also write NAME-normal.png", NULL },
	{ "emissive", 0, 0, G_OPTION_ARG_NONE, &opt_emissive, "Also write NAME-emissive.png", NULL },
	{ "zoom", 'z', 0, G_OPTION_ARG_INT, &opt_zoom, "Also write NAME-preview.png, enlarged", "N" },
	{ "threads", 'j', 0, G_OPTION_ARG_INT, &opt_threads, "Threads (default: one per processor)", "N" },
	{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
	{ NULL }
};

/* ==========================================================================
 * The dragon: ellipsoids and cones, posed by a function
 * ========================================================================== */

enum
{
	SKIN,
	BELLY,
	HORN,
	WING,
	EYE,
	PUPIL,
	FLAME,
	N_SLOTS
};

/* display colours */
static const gfloat dragon_colors[N_SLOTS][3] = {
	{ 0.24f, 0.62f, 0.42f },
	{ 0.93f, 0.83f, 0.56f },
	{ 0.95f, 0.91f, 0.80f },
	{ 0.80f, 0.33f, 0.24f },
	{ 0.98f, 0.98f, 0.94f },
	{ 0.10f, 0.08f, 0.14f },
	{ 1.00f, 0.62f, 0.16f }
};

typedef struct
{
	LrgMeshData *ball;       /* radius 1 */
	LrgMeshData *cone;       /* radius 1, height 1 */
} Dragon;

static void
dragon_free (gpointer data)
{
	Dragon *dragon = data;

	lrg_mesh_data_free (dragon->ball);
	lrg_mesh_data_free (dragon->cone);
	g_free (dragon);
}

static LrgMeshData *
primitive (LrgPrimitiveType type,
           gfloat           radius,
           gfloat           height)
{
	gfloat               params[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgUvMesh) mesh = NULL;

	params[0] = radius;
	params[1] = height;
	mesh = lrg_uv_mesh_new_primitive (type, params);
	return lrg_mesh_data_new_from_uv_mesh (mesh);
}

static Dragon *
dragon_new (void)
{
	Dragon *dragon = g_new0 (Dragon, 1);

	dragon->ball = primitive (LRG_PRIMITIVE_UV_SPHERE, 1.0f, 0.0f);
	dragon->cone = primitive (LRG_PRIMITIVE_CONE, 1.0f, 1.0f);
	return dragon;
}

/* adds a shape in a frame: placed, turned (degrees, X then Y then Z), sized */
static void
add_shape (LrgMeshData       *out,
           const LrgMeshData *shape,
           const gchar       *name,
           guint              slot,
           const gfloat      *frame,
           gfloat x, gfloat y, gfloat z,
           gfloat rx, gfloat ry, gfloat rz,
           gfloat sx, gfloat sy, gfloat sz)
{
	gfloat position[3];
	gfloat euler[3];
	gfloat scale[3];
	gfloat matrix[16];

	position[0] = x;
	position[1] = y;
	position[2] = z;
	euler[0] = rx * (gfloat) (G_PI / 180.0);
	euler[1] = ry * (gfloat) (G_PI / 180.0);
	euler[2] = rz * (gfloat) (G_PI / 180.0);
	scale[0] = sx;
	scale[1] = sy;
	scale[2] = sz;
	lrg_math3d_compose (position, euler, scale, matrix);
	lrg_math3d_multiply (frame, matrix, matrix);
	lrg_mesh_data_begin_submesh (out, name, slot);
	lrg_mesh_data_append (out, shape, matrix);
}

static void
make_frame (const gfloat *parent,
            gfloat x, gfloat y, gfloat z,
            gfloat rx, gfloat ry, gfloat rz,
            gfloat       *out)
{
	static const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
	gfloat position[3];
	gfloat euler[3];
	gfloat matrix[16];

	position[0] = x;
	position[1] = y;
	position[2] = z;
	euler[0] = rx * (gfloat) (G_PI / 180.0);
	euler[1] = ry * (gfloat) (G_PI / 180.0);
	euler[2] = rz * (gfloat) (G_PI / 180.0);
	lrg_math3d_compose (position, euler, one, matrix);
	lrg_math3d_multiply (parent, matrix, out);
}

/* The dragon faces +Z and stands on y = 0; "walk", "idle" and "flap". */
static LrgMeshData *
dragon_pose (const gchar *clip,
             gdouble      time,
             gpointer     user_data)
{
	const Dragon *d = user_data;
	LrgMeshData  *out = lrg_mesh_data_new ();
	gboolean      walk = strcmp (clip, "walk") == 0;
	gboolean      flap = strcmp (clip, "flap") == 0;
	gfloat        turn = (gfloat) (time * 2.0 * G_PI);
	gfloat        identity[16];
	gfloat        body[16];
	gfloat        head[16];
	gfloat        link[16];
	gfloat        lift = 0.0f;
	gfloat        wing;
	gint          side;
	gint          i;

	if (walk)
		lift = 0.035f * fabsf (sinf (turn));
	else if (flap)
		lift = 0.35f + 0.10f * sinf (turn);
	else
		lift = 0.012f * sinf (turn);
	wing = flap ? 45.0f * sinf (turn) : (walk ? 8.0f * sinf (turn * 2.0f) : 5.0f * sinf (turn));

	lrg_math3d_identity (identity);
	make_frame (identity, 0.0f, 0.62f + lift, 0.0f, -14.0f, 0.0f, walk ? 3.0f * sinf (turn) : 0.0f, body);
	add_shape (out, d->ball, "body", SKIN, body, 0.0f, 0.0f, 0.0f, 0, 0, 0, 0.40f, 0.44f, 0.42f);
	add_shape (out, d->ball, "belly", BELLY, body, 0.0f, -0.04f, 0.11f, 0, 0, 0, 0.32f, 0.37f, 0.36f);

	/* the head: big, on a short neck */
	make_frame (body, 0.0f, 0.52f, 0.16f, 14.0f + (walk ? 3.0f * cosf (turn * 2.0f) : 3.0f * sinf (turn)), 0, 0, head);
	add_shape (out, d->ball, "neck", SKIN, body, 0.0f, 0.32f, 0.08f, 0, 0, 0, 0.22f, 0.26f, 0.22f);
	add_shape (out, d->ball, "head", SKIN, head, 0.0f, 0.12f, 0.02f, 0, 0, 0, 0.36f, 0.32f, 0.34f);
	add_shape (out, d->ball, "snout", BELLY, head, 0.0f, 0.02f, 0.28f, 0, 0, 0, 0.23f, 0.15f, 0.22f);
	for (side = -1; side <= 1; side += 2)
	{
		gfloat s = (gfloat) side;
		gfloat step = walk ? sinf (turn + (side > 0 ? 0.0f : (gfloat) G_PI)) : 0.0f;
		gfloat raise = walk ? MAX (cosf (turn + (side > 0 ? 0.0f : (gfloat) G_PI)), 0.0f) : 0.0f;

		add_shape (out, d->ball, "eye", EYE, head, s * 0.18f, 0.15f, 0.27f, 0, 0, 0, 0.085f, 0.115f, 0.07f);
		add_shape (out, d->ball, "pupil", PUPIL, head, s * 0.150f, 0.15f, 0.31f, 0, 0, 0, 0.05f, 0.09f, 0.05f);
		add_shape (out, d->cone, "horn", HORN, head, s * 0.18f, 0.50f, -0.06f, -16.0f, 0, -s * 14.0f,
		           0.085f, 0.34f, 0.085f);
		/* wings: flat cones hinged at the shoulders */
		make_frame (body, s * 0.22f, 0.18f, -0.26f, 0, s * 28.0f, s * (28.0f + wing), link);
		add_shape (out, d->cone, "wing", WING, link, s * 0.36f, 0.06f, 0.0f, 0, 0, -s * 72.0f, 0.27f, 0.74f, 0.035f);
		add_shape (out, d->ball, "arm", SKIN, body, s * 0.36f, -0.02f, 0.20f, -50.0f - step * 22.0f, 0, s * 14.0f,
		           0.085f, 0.18f, 0.085f);
		/* legs stay with the ground, not the body */
		if (flap)
		{
			add_shape (out, d->ball, "foot", SKIN, body, s * 0.21f, -0.46f, 0.02f, 40.0f, 0, 0, 0.14f, 0.12f, 0.21f);
		}
		else
		{
			add_shape (out, d->ball, "leg", SKIN, identity, s * 0.21f, 0.26f + raise * 0.05f, step * 0.10f,
			           0, 0, 0, 0.16f, 0.22f, 0.18f);
			add_shape (out, d->ball, "foot", SKIN, identity, s * 0.22f, 0.09f + raise * 0.12f, 0.07f + step * 0.20f,
			           raise * 24.0f, 0, 0, 0.15f, 0.09f, 0.22f);
		}
	}

	/* spikes down the back and a tail of shrinking links */
	for (i = 0; i < 3; i++)
		add_shape (out, d->cone, "spike", WING, body, 0.0f, 0.36f - 0.20f * (gfloat) i, -0.33f - 0.07f * (gfloat) i,
		           -50.0f - 18.0f * (gfloat) i, 0, 0, 0.06f, 0.20f, 0.09f);
	make_frame (body, 0.0f, -0.24f, -0.30f, -8.0f, 0, 0, link);
	for (i = 0; i < 6; i++)
	{
		gfloat size = 0.20f - 0.026f * (gfloat) i;

		add_shape (out, d->ball, "tail", SKIN, link, 0.0f, 0.0f, 0.0f, 0, 0, 0, size, size, size * 1.15f);
		make_frame (link, 0.0f, 0.0f, -size * 0.95f, i < 2 ? 4.0f : 17.0f,
		            (walk ? 9.0f : 6.0f) * sinf (turn - 0.6f * (gfloat) i), 0, link);
	}
	add_shape (out, d->ball, "flame", FLAME, link, 0.0f, 0.03f, -0.02f, 0, 0, 0, 0.10f,
	           0.15f + 0.03f * sinf (turn * 2.0f), 0.10f);
	return out;
}

static void
use_dragon (LrgSpriteBaker *baker)
{
	guint i;

	lrg_sprite_baker_set_pose_func (baker, dragon_pose, dragon_new (), dragon_free);
	lrg_sprite_baker_set_pivot (baker, 0.0f, 0.0f, 0.0f);
	for (i = 0; i < N_SLOTS; i++)
	{
		g_autoptr(LrgMaterial) material = lrg_material_new ();
		const gfloat          *c = dragon_colors[i];

		lrg_material_set_base_color (material, c[0], c[1], c[2], 1.0f);
		if (i == FLAME)
		{
			lrg_material_set_emission_color (material, 1.0f, 0.55f, 0.12f);
			lrg_material_set_emission_strength (material, 0.8f);
		}
		lrg_sprite_baker_set_slot_material (baker, i, material);
	}
	/* eyes are smaller than a pixel at 32 */
	lrg_sprite_baker_set_slot_priority (baker, EYE, 1.5f);
	lrg_sprite_baker_set_slot_priority (baker, PUPIL, 2.0f);
}

/* ==========================================================================
 * Options
 * ========================================================================== */

static gboolean
parse_hex (const gchar *text,
           guint8      *rgb)
{
	gint i;

	if (*text == '#')
		text++;
	for (i = 0; i < 6; i++)
		if (!g_ascii_isxdigit (text[i]))
			return FALSE;
	for (i = 0; i < 3; i++)
		rgb[i] = (guint8) (g_ascii_xdigit_value (text[i * 2]) * 16 + g_ascii_xdigit_value (text[i * 2 + 1]));
	return TRUE;
}

static gboolean
load_palette (LrgSpriteBaker  *baker,
              const gchar     *path,
              GError         **error)
{
	g_autofree gchar     *text = NULL;
	g_auto(GStrv)         lines = NULL;
	g_autoptr(GByteArray) rgb = g_byte_array_new ();
	g_autoptr(GBytes)     bytes = NULL;
	guint                 i;

	if (!g_file_get_contents (path, &text, NULL, error))
		return FALSE;
	lines = g_strsplit_set (text, "\r\n", -1);
	for (i = 0; lines[i] != NULL; i++)
	{
		guint8 color[3];

		if (parse_hex (g_strstrip (lines[i]), color))
			g_byte_array_append (rgb, color, 3);
	}
	bytes = g_byte_array_free_to_bytes (g_steal_pointer (&rgb));
	return lrg_sprite_baker_set_palette (baker, bytes, error);
}

/* NAME[=SOURCE][:FRAMES[@FPS]][!] */
static gboolean
add_clip (LrgSpriteBaker *baker,
          const gchar    *text)
{
	g_autofree gchar *name = g_strdup (text);
	gchar            *source;
	gchar            *frames;
	gchar            *fps = NULL;
	gboolean          loop = TRUE;
	gsize             length = strlen (name);

	if (length > 0 && name[length - 1] == '!')
	{
		loop = FALSE;
		name[length - 1] = '\0';
	}
	frames = strrchr (name, ':');
	if (frames != NULL)
	{
		*frames++ = '\0';
		fps = strchr (frames, '@');
		if (fps != NULL)
			*fps++ = '\0';
	}
	source = strchr (name, '=');
	if (source != NULL)
		*source++ = '\0';
	if (*name == '\0')
		return FALSE;
	return lrg_sprite_baker_add_clip (baker, name, source, frames != NULL ? (guint) MAX (atoi (frames), 0) : 8,
	                                  fps != NULL ? (gfloat) g_ascii_strtod (fps, NULL) : 0.0f, loop);
}

static gboolean
apply_options (LrgSpriteBaker  *baker,
               GError         **error)
{
	gint width = 64;
	gint height = 64;

	if (opt_size != NULL)
	{
		gchar *end = NULL;

		width = (gint) g_ascii_strtoll (opt_size, &end, 10);
		height = *end == 'x' ? atoi (end + 1) : width;
	}
	if (width < 0 || height < 0 || width > LRG_SPRITE_BAKER_MAX_FRAME_SIZE || height > LRG_SPRITE_BAKER_MAX_FRAME_SIZE
	    || opt_directions < 1 || opt_directions > LRG_SPRITE_BAKER_MAX_DIRECTIONS || opt_colors < 0 || opt_colors > 256
	    || opt_bands < 0 || opt_bands > 16)
	{
		g_set_error_literal (error, G_OPTION_ERROR, G_OPTION_ERROR_BAD_VALUE,
		                     "--size, --directions, --colors or --bands is out of range");
		return FALSE;
	}
	g_object_set (baker, "frame-width", (guint) width, "frame-height", (guint) height,
	              "pixels-per-unit", (gfloat) MAX (opt_scale, 0.0), "palette-size", (guint) opt_colors,
	              "bands", (guint) opt_bands, "dither", (gfloat) CLAMP (opt_dither, 0.0, 1.0),
	              "shadows", opt_shadows, "front", (gfloat) CLAMP (opt_front, -360.0, 360.0),
	              "normal-map", opt_normals, "emissive-map", opt_emissive,
	              "threads", (guint) CLAMP (opt_threads, 0, 256), NULL);
	lrg_sprite_baker_set_directions (baker, (guint) opt_directions);
	if (opt_angles != NULL)
	{
		g_auto(GStrv) parts = g_strsplit (opt_angles, ",", LRG_SPRITE_BAKER_MAX_DIRECTIONS);
		gfloat        angles[LRG_SPRITE_BAKER_MAX_DIRECTIONS];
		guint         n;

		for (n = 0; parts[n] != NULL; n++)
		{
			gchar *end = NULL;

			angles[n] = (gfloat) g_ascii_strtod (parts[n], &end);
			if (end == parts[n] || *end != '\0' || !isfinite (angles[n]))
			{
				g_set_error (error, G_OPTION_ERROR, G_OPTION_ERROR_BAD_VALUE, "'%s' is not a list of 1 to %d angles",
				             opt_angles, LRG_SPRITE_BAKER_MAX_DIRECTIONS);
				return FALSE;
			}
		}
		if (n > 0)
			lrg_sprite_baker_set_direction_angles (baker, angles, n);
	}
	if (opt_view != NULL)
	{
		GEnumClass *klass = g_type_class_ref (LRG_TYPE_SPRITE_BAKER_VIEW);
		GEnumValue *value = g_enum_get_value_by_nick (klass, opt_view);

		if (value != NULL)
			g_object_set (baker, "view", value->value, NULL);
		else if (g_ascii_isdigit (*opt_view))
			g_object_set (baker, "pitch", (gfloat) CLAMP (g_ascii_strtod (opt_view, NULL), 0.0, 90.0), NULL);
		else
			g_set_error (error, G_OPTION_ERROR, G_OPTION_ERROR_BAD_VALUE, "Unknown view '%s'", opt_view);
		g_type_class_unref (klass);
		if (value == NULL && !g_ascii_isdigit (*opt_view))
			return FALSE;
	}
	if (opt_outline != NULL)
	{
		GEnumClass *klass = g_type_class_ref (LRG_TYPE_SPRITE_BAKER_OUTLINE);
		GEnumValue *value = g_enum_get_value_by_nick (klass, opt_outline);

		if (value != NULL)
			g_object_set (baker, "outline", value->value, NULL);
		g_type_class_unref (klass);
		if (value == NULL)
		{
			g_set_error (error, G_OPTION_ERROR, G_OPTION_ERROR_BAD_VALUE, "Unknown outline '%s'", opt_outline);
			return FALSE;
		}
	}
	if (opt_outline_color != NULL)
	{
		guint8   rgb[3];
		GrlColor color;

		if (!parse_hex (opt_outline_color, rgb))
		{
			g_set_error (error, G_OPTION_ERROR, G_OPTION_ERROR_BAD_VALUE, "'%s' is not RRGGBB", opt_outline_color);
			return FALSE;
		}
		color.r = rgb[0];
		color.g = rgb[1];
		color.b = rgb[2];
		color.a = 255;
		g_object_set (baker, "outline-color", &color, "outline-tint", 0.0f, NULL);
	}
	return opt_palette == NULL || load_palette (baker, opt_palette, error);
}

/* the sheet @zoom times larger on two greys, for looking at */
static gboolean
write_preview (GrlImage     *image,
               const gchar  *path,
               gint          zoom,
               GError      **error)
{
	const guint8      *in = grl_image_get_pixels (image, NULL);
	gint               w = grl_image_get_width (image);
	gint               h = grl_image_get_height (image);
	g_autofree guint8 *out = g_new (guint8, (gsize) (w * zoom) * (gsize) (h * zoom) * 4);
	gint               x;
	gint               y;
	gint               c;

	for (y = 0; y < h * zoom; y++)
	{
		for (x = 0; x < w * zoom; x++)
		{
			const guint8 *p = in + ((gsize) (y / zoom) * (gsize) w + (gsize) (x / zoom)) * 4;
			guint8       *q = out + ((gsize) y * (gsize) (w * zoom) + (gsize) x) * 4;

			for (c = 0; c < 3; c++)
				q[c] = p[3] > 0 ? p[c] : (guint8) (((x / zoom / 8) + (y / zoom / 8)) % 2 != 0 ? 122 : 112);
			q[3] = 255;
		}
	}
	return lrg_screenshot_write_png (path, out, w * zoom, h * zoom, w * zoom * 4, error);
}

static int
fail (const GError *error)
{
	g_printerr ("sprite-bake: %s\n", error->message);
	return 1;
}

int
main (int    argc,
      char **argv)
{
	g_autoptr(GOptionContext)  context = g_option_context_new ("[MODEL]");
	g_autoptr(LrgSpriteBaker)  baker = NULL;
	g_autoptr(LrgSpriteSheet)  sheet = NULL;
	g_autoptr(GBytes)          palette = NULL;
	g_autoptr(GError)          error = NULL;
	g_autofree gchar          *name = NULL;
	g_autofree gchar          *png = NULL;
	g_autofree gchar          *rsprite = NULL;
	g_auto(GStrv)              clips = NULL;
	gint                       width;
	gint                       height;
	gint                       pivot_x;
	gint                       pivot_y;
	gfloat                     scale;
	gint64                     start;
	guint                      i;

	g_option_context_set_summary (context,
		"Renders a .glb, .gltf, .vox, .qb or .rvoxel model as a pixel art sprite sheet.\n"
		"Without a model it bakes a small dragon.");
	g_option_context_set_description (context,
		"Examples:\n"
		"  sprite-bake --size 32 --zoom 6\n"
		"  sprite-bake --list hero.glb\n"
		"  sprite-bake --size 64 --clip walk=Walking:8 --clip 'hit=Punch:6@12!' hero.glb\n"
		"  sprite-bake --view side --angles 90 --normals --emissive hero.glb\n");
	g_option_context_add_main_entries (context, entries, NULL);
	if (!g_option_context_parse (context, &argc, &argv, &error))
		return fail (error);
	if (opt_license)
	{
		g_print ("sprite-bake - 3D models to pixel art sprite sheets\n"
		         "Copyright (C) 2026  Zach Podbielniak\n"
		         "License AGPL-3.0-or-later: GNU Affero General Public License version 3 or later\n"
		         "This program comes with ABSOLUTELY NO WARRANTY.\n");
		return 0;
	}

	baker = lrg_sprite_baker_new ();
	if (!apply_options (baker, &error))
		return fail (error);
	if (argc > 1)
	{
		if (!lrg_sprite_baker_set_model_file (baker, argv[1], &error))
			return fail (error);
		clips = lrg_sprite_baker_get_source_clips (baker);
	}
	else
	{
		use_dragon (baker);
		clips = g_strsplit ("walk idle flap", " ", 0);
	}
	if (opt_list)
	{
		for (i = 0; clips[i] != NULL; i++)
			g_print ("%s\n", clips[i]);
		return 0;
	}
	for (i = 0; opt_clips != NULL && opt_clips[i] != NULL; i++)
	{
		if (!add_clip (baker, opt_clips[i]))
		{
			g_printerr ("sprite-bake: '%s' is not a clip or its name is taken\n", opt_clips[i]);
			return 1;
		}
	}
	for (i = 0; opt_clips == NULL && clips[i] != NULL; i++)
		lrg_sprite_baker_add_clip (baker, clips[i], NULL, strcmp (clips[i], "frames") == 0 ? 0 : 8,
		                           argc > 1 ? 0.0f : 8.0f, TRUE);

	if (opt_name != NULL)
		name = g_strdup (opt_name);
	else if (argc > 1)
	{
		gchar *dot;

		name = g_path_get_basename (argv[1]);
		dot = strrchr (name, '.');
		if (dot != NULL)
			*dot = '\0';
	}
	else
		name = g_strdup ("dragon");

	start = g_get_monotonic_time ();
	sheet = lrg_sprite_baker_bake (baker, name, NULL, &error);
	if (sheet == NULL)
		return fail (error);

	if (opt_out != NULL)
		g_mkdir_with_parents (opt_out, 0755);
	png = g_strdup_printf ("%s%s%s.png", opt_out != NULL ? opt_out : ".", G_DIR_SEPARATOR_S, name);
	rsprite = g_strdup_printf ("%s%s%s.rsprite", opt_out != NULL ? opt_out : ".", G_DIR_SEPARATOR_S, name);
	if (!lrg_sprite_baker_save (baker, sheet, png, rsprite, &error))
		return fail (error);
	if (opt_zoom > 0)
	{
		g_autofree gchar *preview = g_strdup_printf ("%s%s%s-preview.png", opt_out != NULL ? opt_out : ".",
		                                             G_DIR_SEPARATOR_S, name);

		if (!write_preview (lrg_sprite_baker_get_image (baker), preview, MIN (opt_zoom, 32), &error))
			return fail (error);
	}

	scale = lrg_sprite_baker_get_layout (baker, &width, &height, &pivot_x, &pivot_y);
	palette = lrg_sprite_baker_get_palette (baker);
	g_print ("%s: %u frames of %dx%d, pivot %d,%d, %.2f pixels per unit, %u colours, %.1f s\n", png,
	         lrg_sprite_sheet_get_frame_count (sheet), width, height, pivot_x, pivot_y, (gdouble) scale,
	         palette != NULL ? (guint) (g_bytes_get_size (palette) / 3) : 0,
	         (gdouble) (g_get_monotonic_time () - start) / G_USEC_PER_SEC);
	return 0;
}
