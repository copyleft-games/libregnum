/* sculpt-head.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A head made from a ball with sculpting strokes, in the loop of a game: the
 * entity is an ordinary one, LrgSculptComponent takes rays from the camera,
 * and LrgWorld3DRenderer draws it all the time.
 *
 * Without options a window opens in which you go on sculpting.  With --out
 * the head is drawn from the front, the side and between into a PNG.
 *
 *   left button    sculpt (Shift smooths, Ctrl reverses)
 *   right button   turn the view        wheel      size of the brush
 *   Tab            next brush           [ and ]    strength
 *   X              mirror on or off     D          detail on or off
 *   Z, Y           undo, redo           F5, F9     save, load
 *   Backspace      begin again with a ball
 */

#include <libregnum.h>
#include <math.h>
#include <raylib.h>
#include <string.h>

static gchar    *opt_out = NULL;
static gboolean  opt_steps = FALSE;
static gboolean  opt_license = FALSE;

static GOptionEntry entries[] = {
	{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &opt_out, "Draw the head into a PNG and exit", "FILE" },
	{ "steps", 's', 0, G_OPTION_ARG_NONE, &opt_steps, "With --out: four stages instead of three views", NULL },
	{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
	{ NULL }
};

/* ==========================================================================
 * The head, as strokes
 * ========================================================================== */

/* Where the shape is seen at x, y from the front (or, with @side, at z, y
 * from the right). */
static gboolean
find (LrgMeshSculpt *sculpt,
      gboolean       side,
      gfloat         a,
      gfloat         y,
      gfloat        *out)
{
	const gfloat from[3] = { side ? 9.0f : a, y, side ? a : 9.0f };
	const gfloat way[3] = { side ? -1.0f : 0.0f, 0.0f, side ? 0.0f : -1.0f };
	LrgMeshPoint point;

	if (!lrg_mesh_sculpt_ray_cast (sculpt, from, way, &point))
		return FALSE;
	memcpy (out, point.position, 3 * sizeof (gfloat));
	return TRUE;
}

static void
set_brush (LrgMeshSculpt  *sculpt,
           LrgSculptBrush  brush,
           gfloat          radius,
           gfloat          strength,
           gfloat          detail)
{
	g_autoptr(LrgSculptSettings) settings = lrg_sculpt_settings_new_for_brush (brush);

	g_object_set (settings, "radius", radius, "strength", strength, "detail", detail,
	              "symmetry", LRG_SCULPT_SYMMETRY_X, "front-only", radius < 0.4f, NULL);
	lrg_mesh_sculpt_set_settings (sculpt, settings);
}

/* A line over the face through points given as x, y (or z, y). */
static void
draw_line (LrgMeshSculpt *sculpt,
           gboolean       side,
           const gfloat  *points,
           guint          n)
{
	guint i;
	guint s;

	lrg_mesh_sculpt_begin_stroke (sculpt);
	for (i = 0; i + 1 < n; i++)
		for (s = 0; s <= 8; s++)
		{
			gfloat t = (gfloat) s / 8.0f;
			gfloat at[3];

			if (find (sculpt, side, points[i * 2] + (points[i * 2 + 2] - points[i * 2]) * t,
			          points[i * 2 + 1] + (points[i * 2 + 3] - points[i * 2 + 1]) * t, at))
				lrg_mesh_sculpt_stroke_to (sculpt, at, 1.0f);
		}
	lrg_mesh_sculpt_end_stroke (sculpt);
}

/* @times dabs at one place. */
static void
press (LrgMeshSculpt *sculpt,
       gboolean       side,
       gfloat         a,
       gfloat         y,
       guint          times)
{
	gfloat at[3];

	lrg_mesh_sculpt_begin_stroke (sculpt);
	for (; times > 0; times--)
		if (find (sculpt, side, a, y, at))
			lrg_mesh_sculpt_apply (sculpt, at, NULL);
	lrg_mesh_sculpt_end_stroke (sculpt);
}

static void
pull (LrgMeshSculpt *sculpt,
      gboolean       side,
      gfloat         a,
      gfloat         y,
      gfloat         dx,
      gfloat         dy,
      gfloat         dz)
{
	const gfloat way[3] = { dx, dy, dz };
	gfloat       at[3];

	if (find (sculpt, side, a, y, at))
		lrg_mesh_sculpt_apply (sculpt, at, way);
}

static void
sculpt_skull (LrgMeshSculpt *sculpt)
{
	const gfloat below[3] = { 0.0f, -0.9f, -0.3f };
	const gfloat neck[3] = { 0.0f, -1.1f, -0.12f };

	/* longer than wide, flat at the temples, a jaw */
	set_brush (sculpt, LRG_SCULPT_BRUSH_ELASTIC_GRAB, 0.75f, 1.0f, 0.07f);
	pull (sculpt, TRUE, 0.1f, 0.25f, -0.2f, 0.0f, 0.0f);
	pull (sculpt, TRUE, 0.35f, -0.45f, -0.1f, 0.0f, 0.0f);
	set_brush (sculpt, LRG_SCULPT_BRUSH_ELASTIC_GRAB, 0.55f, 1.0f, 0.07f);
	pull (sculpt, FALSE, 0.0f, -0.7f, 0.0f, -0.32f, 0.14f);
	/* the neck, out of the bottom at the back */
	set_brush (sculpt, LRG_SCULPT_BRUSH_GRAB, 0.62f, 1.0f, 0.06f);
	g_object_set (lrg_mesh_sculpt_get_settings (sculpt), "falloff", LRG_SCULPT_FALLOFF_SPHERE, NULL);
	lrg_mesh_sculpt_apply (sculpt, below, neck);
	set_brush (sculpt, LRG_SCULPT_BRUSH_SMOOTH, 0.7f, 0.7f, 0.06f);
	press (sculpt, TRUE, -0.3f, -1.0f, 4);
	press (sculpt, FALSE, 0.0f, -1.25f, 4);
}

static void
sculpt_face (LrgMeshSculpt *sculpt)
{
	/* hollows for the eyes, the ridge of the brow over them */
	set_brush (sculpt, LRG_SCULPT_BRUSH_DRAW, 0.26f, -0.8f, 0.03f);
	press (sculpt, FALSE, 0.31f, 0.0f, 6);
	set_brush (sculpt, LRG_SCULPT_BRUSH_CLAY, 0.16f, 0.35f, 0.03f);
	draw_line (sculpt, FALSE, (const gfloat[8]) { 0.0f, 0.17f, 0.2f, 0.22f, 0.4f, 0.22f, 0.55f, 0.1f }, 4);

	/* the nose: pulled out, with a bridge and wings */
	set_brush (sculpt, LRG_SCULPT_BRUSH_GRAB, 0.22f, 1.0f, 0.025f);
	pull (sculpt, FALSE, 0.0f, -0.25f, 0.0f, 0.0f, 0.24f);
	set_brush (sculpt, LRG_SCULPT_BRUSH_CLAY, 0.11f, 0.7f, 0.02f);
	draw_line (sculpt, FALSE, (const gfloat[6]) { 0.0f, 0.16f, 0.0f, 0.0f, 0.0f, -0.18f }, 3);
	draw_line (sculpt, FALSE, (const gfloat[6]) { 0.0f, 0.1f, 0.0f, 0.0f, 0.0f, -0.18f }, 3);
	set_brush (sculpt, LRG_SCULPT_BRUSH_SMOOTH, 0.13f, 0.4f, 0.02f);
	draw_line (sculpt, FALSE, (const gfloat[4]) { 0.0f, 0.15f, 0.0f, -0.25f }, 2);
	set_brush (sculpt, LRG_SCULPT_BRUSH_INFLATE, 0.075f, 1.0f, 0.015f);
	press (sculpt, FALSE, 0.095f, -0.28f, 6);

	/* cheekbones, and hollow cheeks under them */
	set_brush (sculpt, LRG_SCULPT_BRUSH_CLAY, 0.22f, 0.3f, 0.03f);
	draw_line (sculpt, FALSE, (const gfloat[6]) { 0.3f, -0.24f, 0.45f, -0.2f, 0.6f, -0.12f }, 3);
	set_brush (sculpt, LRG_SCULPT_BRUSH_DRAW, 0.22f, -0.3f, 0.03f);
	draw_line (sculpt, FALSE, (const gfloat[4]) { 0.42f, -0.48f, 0.5f, -0.56f }, 2);

	/* the mouth: a mound, two lips and the line between them */
	set_brush (sculpt, LRG_SCULPT_BRUSH_DRAW, 0.26f, 0.45f, 0.03f);
	press (sculpt, FALSE, 0.0f, -0.57f, 4);
	set_brush (sculpt, LRG_SCULPT_BRUSH_DRAW, 0.06f, 0.6f, 0.012f);
	draw_line (sculpt, FALSE, (const gfloat[8]) { -0.19f, -0.56f, -0.07f, -0.515f, 0.07f, -0.515f, 0.19f, -0.56f }, 4);
	draw_line (sculpt, FALSE, (const gfloat[8]) { -0.17f, -0.58f, -0.08f, -0.63f, 0.08f, -0.63f, 0.17f, -0.58f }, 4);
	set_brush (sculpt, LRG_SCULPT_BRUSH_CREASE, 0.05f, 0.9f, 0.01f);
	draw_line (sculpt, FALSE, (const gfloat[8]) { -0.21f, -0.57f, -0.1f, -0.565f, 0.1f, -0.565f, 0.21f, -0.57f }, 4);

	/* the chin, and all of it a little softer */
	set_brush (sculpt, LRG_SCULPT_BRUSH_CLAY, 0.2f, 0.6f, 0.03f);
	press (sculpt, FALSE, 0.0f, -0.9f, 4);
}

static void
sculpt_details (LrgMeshSculpt *sculpt)
{
	const gfloat upper[10] = { 0.17f, -0.01f, 0.23f, 0.075f, 0.32f, 0.095f, 0.41f, 0.06f, 0.46f, -0.01f };
	const gfloat lower[8] = { 0.17f, -0.01f, 0.26f, -0.07f, 0.36f, -0.07f, 0.46f, -0.01f };
	const gfloat rim[14] = { 0.05f, -0.2f, 0.0f, 0.0f, -0.02f, 0.14f, -0.12f, 0.2f,
	                         -0.21f, 0.12f, -0.2f, -0.05f, -0.1f, -0.2f };

	/* eyeballs in the hollows, lids around them */
	set_brush (sculpt, LRG_SCULPT_BRUSH_DRAW, 0.15f, 0.8f, 0.015f);
	g_object_set (lrg_mesh_sculpt_get_settings (sculpt), "falloff", LRG_SCULPT_FALLOFF_SPHERE, NULL);
	press (sculpt, FALSE, 0.31f, 0.0f, 6);
	set_brush (sculpt, LRG_SCULPT_BRUSH_CREASE, 0.045f, 0.9f, 0.01f);
	draw_line (sculpt, FALSE, upper, 5);
	draw_line (sculpt, FALSE, lower, 4);
	set_brush (sculpt, LRG_SCULPT_BRUSH_DRAW, 0.035f, 0.8f, 0.01f);
	draw_line (sculpt, FALSE, (const gfloat[10]) { 0.17f, 0.015f, 0.23f, 0.105f, 0.32f, 0.125f, 0.41f, 0.09f, 0.47f,
	                                               0.01f }, 5);

	/* nostrils, and the groove over the lip */
	set_brush (sculpt, LRG_SCULPT_BRUSH_DRAW, 0.035f, -1.0f, 0.01f);
	press (sculpt, FALSE, 0.055f, -0.335f, 8);
	set_brush (sculpt, LRG_SCULPT_BRUSH_CREASE, 0.045f, 0.6f, 0.012f);
	draw_line (sculpt, FALSE, (const gfloat[4]) { 0.0f, -0.4f, 0.0f, -0.48f }, 2);

	/* an ear: pulled out of the side, its rim rolled, its middle hollow */
	set_brush (sculpt, LRG_SCULPT_BRUSH_CLAY, 0.2f, 1.0f, 0.02f);
	press (sculpt, TRUE, -0.08f, 0.0f, 5);
	set_brush (sculpt, LRG_SCULPT_BRUSH_DRAW, 0.06f, 1.0f, 0.012f);
	draw_line (sculpt, TRUE, rim, 7);
	draw_line (sculpt, TRUE, rim, 7);
	set_brush (sculpt, LRG_SCULPT_BRUSH_DRAW, 0.09f, -0.9f, 0.012f);
	draw_line (sculpt, TRUE, (const gfloat[4]) { -0.09f, 0.08f, -0.07f, -0.06f }, 2);
	draw_line (sculpt, TRUE, (const gfloat[4]) { -0.09f, 0.08f, -0.07f, -0.06f }, 2);
}

static void
paint_head (LrgMeshSculpt *sculpt)
{
	LrgSculptSettings *settings;

	lrg_mesh_sculpt_begin_stroke (sculpt);
	set_brush (sculpt, LRG_SCULPT_BRUSH_PAINT, 9.0f, 1.0f, 0.0f);
	settings = lrg_mesh_sculpt_get_settings (sculpt);
	g_object_set (settings, "falloff", LRG_SCULPT_FALLOFF_CONSTANT, "front-only", FALSE, "color-r", 0.72f,
	              "color-g", 0.45f, "color-b", 0.33f, NULL);
	lrg_mesh_sculpt_apply (sculpt, (const gfloat[3]) { 0.0f, 0.0f, 0.0f }, NULL);
	lrg_mesh_sculpt_end_stroke (sculpt);

	/* lips, warm cheeks, eyes */
	set_brush (sculpt, LRG_SCULPT_BRUSH_PAINT, 0.06f, 0.5f, 0.0f);
	g_object_set (lrg_mesh_sculpt_get_settings (sculpt), "color-r", 0.5f, "color-g", 0.16f, "color-b", 0.14f, NULL);
	draw_line (sculpt, FALSE, (const gfloat[6]) { 0.0f, -0.52f, 0.08f, -0.525f, 0.17f, -0.555f }, 3);
	draw_line (sculpt, FALSE, (const gfloat[6]) { 0.0f, -0.61f, 0.08f, -0.605f, 0.16f, -0.58f }, 3);
	set_brush (sculpt, LRG_SCULPT_BRUSH_PAINT, 0.25f, 0.15f, 0.0f);
	g_object_set (lrg_mesh_sculpt_get_settings (sculpt), "color-r", 0.7f, "color-g", 0.28f, "color-b", 0.22f, NULL);
	press (sculpt, FALSE, 0.4f, -0.25f, 2);
	set_brush (sculpt, LRG_SCULPT_BRUSH_PAINT, 0.095f, 1.0f, 0.0f);
	g_object_set (lrg_mesh_sculpt_get_settings (sculpt), "color-r", 0.85f, "color-g", 0.83f, "color-b", 0.8f, NULL);
	draw_line (sculpt, FALSE, (const gfloat[4]) { 0.25f, 0.01f, 0.38f, 0.01f }, 2);
	set_brush (sculpt, LRG_SCULPT_BRUSH_PAINT, 0.06f, 1.0f, 0.0f);
	g_object_set (lrg_mesh_sculpt_get_settings (sculpt), "falloff", LRG_SCULPT_FALLOFF_SPHERE, "color-r", 0.05f,
	              "color-g", 0.1f, "color-b", 0.14f, NULL);
	press (sculpt, FALSE, 0.31f, 0.015f, 2);
}

/* ==========================================================================
 * The game
 * ========================================================================== */

static LrgSculptComponent *
add_head (LrgWorld3D *world)
{
	g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new ();
	g_autoptr(LrgMeshRendererComponent) renderer = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_UV_SPHERE);
	g_autoptr(LrgSculptComponent)       clay = lrg_sculpt_component_new ();

	g_object_set (renderer, "radius", 1.0f, "roughness", 0.55f, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (renderer));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (clay));
	lrg_world3d_add_entity (world, entity);
	return clay;
}

static void
add_light (LrgWorld3D *world,
           gfloat      x,
           gfloat      y,
           gfloat      z,
           gfloat      warm,
           gfloat      intensity,
           gboolean    shadows)
{
	g_autoptr(LrgEntity3D)       entity = lrg_entity3d_new ();
	g_autoptr(LrgLightComponent) light = lrg_light_component_new_with_kind (LRG_LIGHT3D_POINT);

	lrg_light_component_set_color (light, 1.0f, 0.85f + 0.15f * (1.0f - warm), 0.7f + 0.3f * (1.0f - warm));
	lrg_light_component_set_intensity (light, intensity);
	lrg_light_component_set_range (light, 14.0f);
	lrg_light_component_set_cast_shadows (light, shadows);
	lrg_entity3d_set_position_xyz (entity, x, y, z);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (light));
	lrg_world3d_add_entity (world, entity);
}

/* A camera that looks at the head from @angle. */
static void
place_camera (LrgCamera3D *camera,
              gfloat       angle,
              gfloat       height)
{
	lrg_camera3d_set_position_xyz (camera, 5.2f * sinf (angle) * cosf (height), 5.2f * sinf (height) - 0.2f,
	                               5.2f * cosf (angle) * cosf (height));
	lrg_camera3d_set_target_xyz (camera, 0.0f, -0.35f, 0.0f);
	lrg_camera3d_set_fovy (camera, 32.0f);
}

/* Draws the world into a square picture, twice as large and made smaller. */
static GrlImage *
take_picture (LrgWorld3DRenderer *renderer,
              LrgWorld3D         *world,
              gfloat              angle)
{
	g_autoptr(GrlRenderTexture) target = grl_render_texture_new (1280, 1280);
	g_autoptr(GrlTexture)       texture = NULL;
	g_autoptr(LrgCamera3D)      camera = lrg_camera3d_new ();
	GrlImage                   *image;

	place_camera (camera, angle, 0.05f);
	lrg_world3d_renderer_render (renderer, world, camera, target, 0, 0);
	texture = grl_render_texture_get_texture (target);
	image = grl_texture_to_image (texture);
	grl_image_flip_vertical (image);
	grl_image_resize (image, 640, 640);
	return image;
}

static gboolean
save_pictures (LrgWorld3DRenderer *renderer,
               LrgWorld3D         *world,
               LrgMeshSculpt      *sculpt)
{
	static void       (*const steps[4]) (LrgMeshSculpt *) = { sculpt_skull, sculpt_face, sculpt_details, paint_head };
	static const gfloat angles[3] = { 0.0f, 0.65f, 1.5707964f };
	const guint         n = opt_steps ? 4 : 3;
	g_autoptr(GrlColor)  black = grl_color_new (0, 0, 0, 255);
	g_autoptr(GrlImage)  sheet = grl_image_new_color ((gint) n * 640, 640, black);
	guint               i;

	for (i = 0; i < 4 && !opt_steps; i++)
		steps[i] (sculpt);
	for (i = 0; i < n; i++)
	{
		g_autoptr(GrlImage)     image = NULL;
		g_autoptr(GrlRectangle) from = grl_rectangle_new (0, 0, 640, 640);
		g_autoptr(GrlRectangle) to = grl_rectangle_new ((gfloat) i * 640, 0, 640, 640);

		if (opt_steps)
			steps[i] (sculpt);
		image = take_picture (renderer, world, opt_steps ? 0.45f : angles[i]);
		grl_image_draw_image (sheet, image, from, to, NULL);
	}
	g_print ("%u vertices, %u triangles\n", lrg_mesh_data_get_n_vertices (lrg_mesh_sculpt_get_mesh (sculpt)),
	         lrg_mesh_data_get_n_triangles (lrg_mesh_sculpt_get_mesh (sculpt)));
	return grl_image_export (sheet, opt_out);
}

/* The keys and buttons of one frame. */
static void
sculpt_with_mouse (LrgSculptComponent  *clay,
                   LrgCamera3D         *camera,
                   LrgSculptBrush      *brush,
                   GBytes             **saved)
{
	static gboolean     down = FALSE;
	static gboolean     mirror = TRUE;
	static gboolean     detail = TRUE;
	static gfloat       radius = 0.15f;
	static gfloat       strength = 0.7f;
	g_autoptr(GrlVector3) eye = lrg_camera3d_get_position (camera);
	g_autoptr(GrlVector3) target = lrg_camera3d_get_target (camera);
	const gfloat        origin[3] = { eye->x, eye->y, eye->z };
	const Camera3D      view = { { eye->x, eye->y, eye->z }, { target->x, target->y, target->z }, { 0, 1, 0 },
	                             lrg_camera3d_get_fovy (camera), CAMERA_PERSPECTIVE };
	const Ray           ray = GetScreenToWorldRay (GetMousePosition (), view);
	const gfloat        way[3] = { ray.direction.x, ray.direction.y, ray.direction.z };

	if (IsMouseButtonPressed (MOUSE_BUTTON_LEFT))
	{
		LrgSculptBrush               now = IsKeyDown (KEY_LEFT_SHIFT) ? LRG_SCULPT_BRUSH_SMOOTH : *brush;
		g_autoptr(LrgSculptSettings) settings = lrg_sculpt_settings_new_for_brush (now);

		g_object_set (settings, "radius", radius, "strength", IsKeyDown (KEY_LEFT_CONTROL) ? -strength : strength,
		              "symmetry", mirror ? LRG_SCULPT_SYMMETRY_X : 0, "detail", detail ? radius * 0.15f : 0.0f,
		              "front-only", TRUE, "color-g", 0.2f, "color-b", 0.15f, NULL);
		lrg_sculpt_component_set_settings (clay, settings);
		down = lrg_sculpt_component_begin_stroke (clay, origin, way, 1.0f);
	}
	else if (down)
		lrg_sculpt_component_continue_stroke (clay, origin, way, 1.0f);
	if (down && !IsMouseButtonDown (MOUSE_BUTTON_LEFT))
	{
		lrg_sculpt_component_end_stroke (clay);
		down = FALSE;
	}
	if (down)
		return;
	radius = CLAMP (radius * (1.0f + 0.1f * GetMouseWheelMove ()), 0.02f, 1.0f);
	if (IsKeyPressed (KEY_LEFT_BRACKET))
		strength = MAX (strength - 0.1f, 0.1f);
	if (IsKeyPressed (KEY_RIGHT_BRACKET))
		strength = MIN (strength + 0.1f, 1.0f);
	if (IsKeyPressed (KEY_TAB))
		*brush = (LrgSculptBrush) ((*brush + 1) % LRG_SCULPT_N_BRUSHES);
	mirror ^= IsKeyPressed (KEY_X);
	detail ^= IsKeyPressed (KEY_D);
	if (IsKeyPressed (KEY_Z))
		lrg_sculpt_component_undo (clay);
	if (IsKeyPressed (KEY_Y))
		lrg_sculpt_component_redo (clay);
	if (IsKeyPressed (KEY_F5))
	{
		g_clear_pointer (saved, g_bytes_unref);
		*saved = lrg_sculpt_component_save (clay);
	}
	if (IsKeyPressed (KEY_F9) && *saved != NULL)
		lrg_sculpt_component_load (clay, *saved, NULL);
	if (IsKeyPressed (KEY_BACKSPACE))
	{
		lrg_sculpt_component_set_sculpt (clay, NULL);
		lrg_sculpt_component_start (clay, NULL);
	}
}

static void
play (LrgWorld3DRenderer *renderer,
      LrgWorld3D         *world,
      LrgSculptComponent *clay)
{
	g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();
	g_autoptr(GBytes)      saved = NULL;
	g_autoptr(GEnumClass)  names = (GEnumClass *) g_type_class_ref (LRG_TYPE_SCULPT_BRUSH);
	LrgSculptBrush         brush = LRG_SCULPT_BRUSH_CLAY;
	gfloat                 angle = 0.4f;
	gfloat                 height = 0.05f;

	SetTargetFPS (60);
	while (!WindowShouldClose ())
	{
		if (IsMouseButtonDown (MOUSE_BUTTON_RIGHT))
		{
			angle -= GetMouseDelta ().x * 0.006f;
			height = CLAMP (height + GetMouseDelta ().y * 0.006f, -1.2f, 1.2f);
		}
		place_camera (camera, angle, height);
		sculpt_with_mouse (clay, camera, &brush, &saved);
		lrg_world3d_step (world, GetFrameTime ());
		BeginDrawing ();
		lrg_world3d_renderer_render (renderer, world, camera, NULL, 0, 0);
		DrawText (TextFormat ("%s   %u vertices", g_enum_get_value (names, (gint) brush)->value_nick,
		                      lrg_mesh_data_get_n_vertices (lrg_mesh_sculpt_get_mesh (
		                      lrg_sculpt_component_get_sculpt (clay)))), 16, 16, 20, RAYWHITE);
		EndDrawing ();
	}
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext)     context = g_option_context_new ("- a head sculpted from a ball");
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	LrgSculptComponent           *clay;
	gboolean                      ok = TRUE;

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
	                                  "Examples:\n"
	                                  "  sculpt-head\n"
	                                  "  sculpt-head --out head.png\n"
	                                  "  sculpt-head --out stages.png --steps\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("sculpt-head: %s\n", error->message);
		return 2;
	}
	if (opt_license)
	{
		g_print ("sculpt-head - Copyright (C) 2026 Zach Podbielniak\n"
		         "Licensed under the GNU Affero General Public License, version 3 or later.\n");
		return 0;
	}
	/* raylib aborts when there is no display at all: ask first */
	if (g_getenv ("DISPLAY") == NULL && g_getenv ("WAYLAND_DISPLAY") == NULL)
	{
		g_printerr ("sculpt-head: no display; run it under build-aux/xrun.sh\n");
		return 1;
	}
	SetTraceLogLevel (LOG_WARNING);
	if (opt_out != NULL)
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (opt_out != NULL ? 64 : 1280, opt_out != NULL ? 64 : 800, "Sculpt");
	if (!IsWindowReady ())
		return 1;

	world = lrg_world3d_new ();
	clay = add_head (world);
	add_light (world, -2.8f, 3.0f, 4.0f, 0.6f, 1.5f, TRUE);
	add_light (world, 4.0f, 0.5f, 2.5f, 0.0f, 0.45f, FALSE);
	add_light (world, 1.5f, 3.0f, -4.0f, 0.2f, 1.0f, FALSE);
	renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_flags (renderer, LRG_WORLD3D_RENDER_FLAG_CLEAR | LRG_WORLD3D_RENDER_FLAG_SHADOWS |
	                                LRG_WORLD3D_RENDER_FLAG_POST);
	lrg_world3d_renderer_set_ssao_enabled (renderer, TRUE);
	if (!lrg_sculpt_component_start (clay, &error))
	{
		g_printerr ("sculpt-head: %s\n", error->message);
		return 1;
	}
	if (opt_out != NULL)
		ok = save_pictures (renderer, world, lrg_sculpt_component_get_sculpt (clay));
	else
	{
		LrgMeshSculpt *sculpt = lrg_sculpt_component_get_sculpt (clay);

		sculpt_skull (sculpt);
		sculpt_face (sculpt);
		sculpt_details (sculpt);
		paint_head (sculpt);
		play (renderer, world, clay);
	}
	lrg_world3d_renderer_release (renderer);
	g_clear_object (&renderer);
	g_clear_object (&world);
	CloseWindow ();
	return ok ? 0 : 1;
}
