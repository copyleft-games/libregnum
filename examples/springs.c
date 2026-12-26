/* springs.c - what bends springs back, on libregnum
 *
 * Copyright 2026 Ben Doty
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
 * Six things one after the other: bars of steel, oak and rubber of one shape; coil springs of
 * different wire, one of them overloaded; blocks of rubber, foam and jelly under an iron
 * ball, slowed down; a crate that falls on a cushion and one that falls on oak; a ball that
 * is pressed and let go; a hundred curled strands.  All of it is rod3d, spring3d and
 * softbody3d of a level with the part "soft" switched on; this program sets it up, films it,
 * and measures what it writes on the picture.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define RATE 48000u
#define STEP (1.0 / 60.0)
#define WIDE 200.0             /* of the mixer, far from where anything is bent */
#define LOUD 144.0             /* dB of a full sample */

static const gchar license_text[] =
	"springs - what bends springs back\n"
	"Copyright 2026 Ben Doty\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n";

typedef struct _Studio Studio;

typedef struct
{
	const gchar *name;
	gdouble      length;           /* s of the film */
	void       (*open)   (Studio *studio);
	gdouble    (*step)   (Studio *studio);        /* before a picture; how many times slower than life */
	void       (*look)   (Studio *studio, gfloat *eye, gfloat *target, gfloat *fov);
	void       (*write)  (Studio *studio);        /* on the picture */
} Scene;

struct _Studio
{
	const Scene     *scene;
	guint            chapter;
	gdouble          in;               /* s of the film in this chapter */
	gdouble          life;             /* s of the level in it */
	gdouble          slower;
	GPtrArray       *props;            /* entities that go with the chapter */
	LrgWorld3D      *world;
	LrgAirComponent *air;
	LrgEntity3D     *ear;
	const gchar     *maps;             /* directory of what is made for this run */
	LrgAudioMixer   *mixer;
	gdouble          time;             /* s of the film */
	LrgMaterial     *wood;
	LrgMaterial     *woods[3];         /* the same in three shades */
	LrgMaterial     *metal;
	LrgMaterial     *stone;
	LrgMaterial     *wall;
	Font             large;
	Font             small;
	gint             width;
	gint             height;
	guint            sounds;
	gdouble          loudest;          /* Pa at 1 m */
};

/* ==========================================================================
 * Things
 * ========================================================================== */

/* A box of so many pieces along x, each corner where @bend puts it; the grain of its
 * texture, of a metre and a half, runs along x. */
typedef void (*BendFunc) (gfloat *point, gfloat *normal, gpointer data);

static LrgMeshData *
make_box (gfloat    x,
          gfloat    y,
          gfloat    z,
          guint     pieces,
          gfloat    shift,             /* of the texture, so that no two are alike */
          BendFunc  bend,
          gpointer  data)
{
	LrgMeshData       *mesh = lrg_mesh_data_new ();
	g_autoptr(GArray)  uvs = g_array_new (FALSE, FALSE, sizeof (gfloat));
	const gfloat       half[3] = { 0.5f * x, 0.5f * y, 0.5f * z };
	guint              side;
	guint              i;

	for (side = 0; side < 6; side++)
	{
		const guint  axis = side / 2u;
		const gfloat sign = side % 2u == 0 ? 1.0f : -1.0f;
		const guint  u = axis == 0 ? 2u : 0;
		const guint  v = axis == 1 ? 2u : 1u;
		const guint  n = u == 0 ? pieces : 1u;

		for (i = 0; i <= n; i++)
		{
			const gfloat s = (gfloat) i / (gfloat) n;
			guint        k;

			for (k = 0; k < 2; k++)
			{
				gfloat p[3];
				gfloat normal[3] = { 0.0f, 0.0f, 0.0f };
				gfloat uv[2];
				guint  vertex;

				p[axis] = sign * half[axis];
				p[u] = (2.0f * s - 1.0f) * half[u];
				p[v] = (k == 0 ? -1.0f : 1.0f) * half[v];
				normal[axis] = sign;
				/* across the grain and along it */
				uv[0] = p[v] / 0.75f + shift + 0.31f * (gfloat) axis;
				uv[1] = axis == 0 ? p[2] / 0.75f : p[0] / 1.5f + 0.7f * shift;
				if (bend != NULL)
					bend (p, normal, data);
				vertex = lrg_mesh_data_add_vertex (mesh, p[0], p[1], p[2]);
				g_array_append_vals (uvs, uv, 2);
				if (i > 0 && k == 1)
				{
					/* seen from outside: which way round depends on the side */
					const gboolean turn = (axis == 1) != (sign < 0.0f);
					const gboolean flip = axis == 0 ? !turn : turn;

					if (flip)
						lrg_mesh_data_add_quad (mesh, vertex - 3u, vertex - 2u, vertex, vertex - 1u);
					else
						lrg_mesh_data_add_quad (mesh, vertex - 3u, vertex - 1u, vertex, vertex - 2u);
				}
			}
		}
	}
	(void) lrg_mesh_data_set_uvs (mesh, (const gfloat *) (gpointer) uvs->data, uvs->len);
	lrg_mesh_data_compute_normals (mesh, 40.0f);
	return mesh;
}

/* Something turned on a lathe about y: a ball, or a cylinder with sharp edges. */
static LrgMeshData *
make_round (gfloat   radius,
            gfloat   height,
            gboolean ball)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	const guint  rings = ball ? 32u : 3u;
	const guint  around = 48u;
	guint        i, j;

	for (i = 0; i <= rings; i++)
	{
		const gfloat a = (gfloat) G_PI * (gfloat) i / (gfloat) rings;
		const gfloat r = ball ? radius * sinf (a) : (i == 0 || i == rings ? 0.0f : radius);
		const gfloat y = ball ? -radius * cosf (a) : (i < 2u ? -0.5f : 0.5f) * height;

		for (j = 0; j <= around; j++)
		{
			const gfloat b = 2.0f * (gfloat) G_PI * (gfloat) j / (gfloat) around;
			const guint  vertex = lrg_mesh_data_add_vertex (mesh, r * cosf (b), y, r * sinf (b));

			if (i > 0 && j > 0)
				lrg_mesh_data_add_quad (mesh, vertex - 1u, vertex, vertex - around - 1u, vertex - around - 2u);
		}
	}
	lrg_mesh_data_compute_normals (mesh, 40.0f);
	return mesh;
}

static LrgEntity3D *
add_entity (Studio      *studio,
            LrgEntity3D *parent,
            const gchar *name,
            gfloat       x,
            gfloat       y,
            gfloat       z)
{
	LrgEntity3D *entity = lrg_entity3d_new_with_name (name);
	const gfloat at[3] = { x, y, z };

	lrg_entity3d_set_position (entity, at);
	if (parent != NULL)
		lrg_entity3d_add_child (parent, entity);
	else
	{
		lrg_world3d_add_entity (studio->world, entity);
		if (studio->props != NULL)
			g_ptr_array_add (studio->props, g_object_ref (entity));
	}
	g_object_unref (entity);
	return entity;
}

static LrgMeshRendererComponent *
add_mesh (LrgEntity3D *entity,
          LrgMeshData *mesh,             /* taken; may be NULL */
          LrgMaterial *material)
{
	LrgMeshRendererComponent *renderer = lrg_mesh_renderer_component_new ();

	if (mesh != NULL)
	{
		lrg_mesh_renderer_component_set_mesh_data (renderer, mesh);
		lrg_mesh_data_free (mesh);
	}
	if (material != NULL)
		lrg_mesh_renderer_component_set_material (renderer, G_OBJECT (material));
	(void) lrg_entity3d_add_component (entity, LRG_COMPONENT (renderer));
	g_object_unref (renderer);
	return renderer;
}

static LrgMaterial *
paint (gfloat red,
       gfloat green,
       gfloat blue,
       gfloat rough,
       gfloat metal)
{
	LrgMaterial *material = lrg_material_new ();

	lrg_material_set_base_color (material, red, green, blue, 1.0f);
	lrg_material_set_roughness (material, rough);
	lrg_material_set_metallic (material, metal);
	return material;
}

/* A box that is there: seen, and in the way.  @mass 0: it stays where it is. */
static LrgEntity3D *
add_box (Studio      *studio,
         const gchar *name,
         LrgMaterial *material,
         const gchar *sounds_like,
         gfloat       mass,
         gfloat       sx,
         gfloat       sy,
         gfloat       sz,
         gfloat       x,
         gfloat       y,
         gfloat       z)
{
	LrgEntity3D                      *entity = add_entity (studio, NULL, name, x, y, z);
	g_autoptr(LrgColliderComponent3D) collider = lrg_collider_component3d_new_box (0.5f * sx, 0.5f * sy, 0.5f * sz);

	if (material != NULL)
		add_mesh (entity, make_box (sx, sy, sz, 1, x + 0.37f * z, NULL, NULL), material);
	(void) lrg_entity3d_add_component (entity, LRG_COMPONENT (collider));
	if (mass > 0.0f)
	{
		g_autoptr(LrgRigidBodyComponent) body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);

		g_object_set (body, "mass", mass, NULL);
		(void) lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
	}
	if (sounds_like != NULL)
	{
		g_autoptr(LrgAirSurfaceComponent) surface = lrg_air_surface_component_new (sounds_like);

		(void) lrg_entity3d_add_component (entity, LRG_COMPONENT (surface));
	}
	return entity;
}

static LrgLightComponent *
add_lamp (Studio        *studio,
          LrgLight3DKind kind,
          gfloat         x,
          gfloat         y,
          gfloat         z,
          const gfloat  *at,
          gfloat         intensity,
          gfloat         range,
          gboolean       shadows)
{
	LrgEntity3D       *entity = add_entity (studio, NULL, "Lamp", x, y, z);
	LrgLightComponent *light = lrg_light_component_new_with_kind (kind);

	g_object_set (light, "intensity", intensity, "range", range, "cast-shadows", shadows, "inner-angle", 30.0f, "outer-angle", 60.0f, NULL);
	if (at != NULL)
	{
		const gfloat way[3] = { at[0] - x, at[1] - y, at[2] - z };
		const gfloat turn[3] = { atan2f (way[1], hypotf (way[0], way[2])), atan2f (-way[0], -way[2]), 0.0f };

		lrg_entity3d_set_rotation_euler (entity, turn);
	}
	(void) lrg_entity3d_add_component (entity, LRG_COMPONENT (light));
	g_object_unref (light);
	return light;
}

/* ==========================================================================
 * Words
 * ========================================================================== */

static const Color white = { 236, 238, 240, 255 };
static const Color grey = { 168, 174, 180, 255 };
static const Color amber = { 246, 176, 66, 255 };

static void
write_text (Studio      *studio,
            gboolean     big,
            gfloat       x,             /* of a picture of 1920 x 1080 */
            gfloat       y,
            Color        color,
            const gchar *text)
{
	const gfloat  unit = (gfloat) studio->height / 1080.0f;
	const gfloat  size = big ? 54.0f : 30.0f;
	const Vector2 at = { x * unit, y * unit };
	const Vector2 under = { at.x + 2.0f * unit, at.y + 2.0f * unit };

	DrawTextEx (big ? studio->large : studio->small, text, under, size * unit, 0.0f, (Color) { 0, 0, 0, 170 });
	DrawTextEx (big ? studio->large : studio->small, text, at, size * unit, 0.0f, color);
}

G_GNUC_PRINTF (6, 7) static void
write_line (Studio      *studio,
            gboolean     big,
            gfloat       x,
            gfloat       y,
            Color        color,
            const gchar *format,
            ...)
{
	gchar   text[200];
	va_list args;

	va_start (args, format);
	g_vsnprintf (text, sizeof text, format, args);
	va_end (args);
	write_text (studio, big, x, y, color, text);
}

/* Something dark for words to stand on. */
static void
draw_ground (Studio *studio,
             gfloat  x,
             gfloat  y,
             gfloat  width,
             gfloat  height)
{
	const gfloat unit = (gfloat) studio->height / 1080.0f;

	DrawRectangleRec ((Rectangle) { x * unit, y * unit, width * unit, height * unit }, (Color) { 8, 10, 12, 120 });
}

/* ==========================================================================
 * What all chapters share
 * ========================================================================== */

#define SETS 5u

/* What stands there; each chapter uses some of it. */
typedef struct
{
	LrgEntity3D          *bodies[SETS];
	LrgRodComponent      *rods[SETS];
	LrgSpringComponent   *springs[SETS];
	LrgSoftBodyComponent *soft[SETS];
	LrgEntity3D          *weights[SETS];
	gdouble               most[SETS];
	gdouble               last[SETS];
	gdouble               times[SETS][2];
	guint                 count[SETS];
	gdouble               sums[SETS];
	guint                 n_sums;
	gint                  stage;
} Set;

static Set set;

static void
give (LrgEntity3D *entity,
      gpointer     component)
{
	(void) lrg_entity3d_add_component (entity, LRG_COMPONENT (component));
	g_object_unref (component);
}

static gdouble
place_of (LrgEntity3D *entity,
          guint        axis)
{
	gfloat at[3];

	lrg_entity3d_get_world_position (entity, at);
	return at[axis];
}

static gdouble
speed_of (Studio      *studio,
          LrgEntity3D *entity)
{
	LrgRigidBodyComponent *body = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT));
	gfloat                 v[3] = { 0.0f, 0.0f, 0.0f };

	(void) lrg_dynamics_world_get_linear_velocity (lrg_world3d_get_physics (studio->world), lrg_rigid_body_component_get_body_id (body), v, NULL);
	return v[1];
}

/* A part of an entity that draws itself. */
static LrgEntity3D *
add_part (Studio      *studio,
          LrgEntity3D *parent,
          gpointer     component,
          LrgMaterial *material,
          gfloat       x,
          gfloat       y,
          gfloat       z)
{
	LrgEntity3D *entity = add_entity (studio, parent, "Part", x, y, z);

	(void) add_mesh (entity, NULL, material);
	give (entity, component);
	return entity;
}

/* An iron ball. */
static LrgEntity3D *
add_ball (Studio      *studio,
          LrgMaterial *material,
          gfloat       radius,
          gfloat       mass,
          gfloat       x,
          gfloat       y,
          gfloat       z)
{
	LrgEntity3D           *entity = add_entity (studio, NULL, "Ball", x, y, z);
	LrgRigidBodyComponent *body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	LrgAirSurfaceComponent *surface = lrg_air_surface_component_new ("steel");

	(void) add_mesh (entity, make_round (radius, 0.0f, TRUE), material);
	give (entity, lrg_collider_component3d_new_sphere (radius));
	g_object_set (body, "mass", mass, "ccd", TRUE, NULL);
	give (entity, body);
	give (entity, surface);
	return entity;
}

/* What it says it is made of, for friction. */
static void
say (LrgEntity3D *entity,
     const gchar *made_of)
{
	give (entity, lrg_weight_component_new (made_of));
}

static void
write_head (Studio      *studio,
            const gchar *text,
            const gchar *beside)
{
	draw_ground (studio, 50.0f, 46.0f, 1820.0f, 88.0f);
	write_text (studio, TRUE, 80.0f, 64.0f, white, text);
	if (beside != NULL)
		write_text (studio, FALSE, 1480.0f, 78.0f, amber, beside);
}

/* ==========================================================================
 * Bars
 * ========================================================================== */

#define BAR_LONG  1.0
#define BAR_THICK 0.006
#define BAR_WIDE  0.03

static const gchar *const bar_made[3] = { "mild-steel", "oak", "rubber" };
static const gchar *const bar_name[3] = { "steel", "oak", "rubber" };

static void
open_bars (Studio *studio)
{
	LrgMaterial           *looks[3] = { paint (0.42f, 0.44f, 0.47f, 0.32f, 0.9f), paint (0.46f, 0.27f, 0.13f, 0.7f, 0.0f), paint (0.07f, 0.07f, 0.08f, 0.55f, 0.0f) };
	LrgEntity3D           *post = add_box (studio, "Post", studio->wall, "concrete", 0.0f, 0.3f, 1.9f, 1.7f, -0.75f, 0.95f, 0.0f);
	guint                  i;

	for (i = 0; i < 3; i++)
	{
		set.rods[i] = lrg_rod_component_new ();
		g_object_set (set.rods[i], "material", bar_made[i], "to-x", (gfloat) BAR_LONG, "to-y", 0.0f, "radius", (gfloat) (0.5 * BAR_THICK), "flat", (gfloat) (BAR_WIDE / BAR_THICK), "boxed", TRUE,
		              "segments", 24u, NULL);
		(void) add_part (studio, post, set.rods[i], looks[i], 0.15f, 0.5f, 0.55f - 0.55f * (gfloat) i);
		g_object_unref (looks[i]);
	}
}

static gdouble
tip_of (guint i)
{
	LrgSoftRods  *rods = lrg_rod_component_get_rods (set.rods[i]);
	guint         n;
	const gfloat *p = rods != NULL ? lrg_soft_thing_get_points (LRG_SOFT_THING (rods), &n) : NULL;

	return p != NULL ? 1.45 - p[n - 2u] : 0.0;
}

static gdouble
step_bars (Studio *studio)
{
	guint i;

	if (set.stage == 0 && studio->in > 7.0)
	{
		/* a blow on the end of each */
		set.stage = 1;
		for (i = 0; i < 2; i++)
		{
			const gfloat hit[3] = { 0.0f, i == 0 ? -0.35f : -0.10f, 0.0f };

			(void) lrg_soft_thing_push (LRG_SOFT_THING (lrg_rod_component_get_rods (set.rods[i])), 24, hit);
		}
		for (i = 0; i < 3; i++)
		{
			set.last[i] = 0.0;
			set.count[i] = 0;
		}
	}
	for (i = 0; i < 3; i++)
	{
		const gdouble tip = tip_of (i);

		if (set.stage == 0)
		{
			/* steel swings for long: the middle of the last four seconds */
			if (studio->in > 3.0 || i == 2)
			{
				set.sums[i] = i == 2 ? tip : set.sums[i] + tip;
				set.count[i] = i == 2 ? 1 : set.count[i] + 1;
			}
			set.most[i] = set.count[i] > 0 ? set.sums[i] / set.count[i] : tip;
		}
		else if (tip - set.most[i] > 0.0 && set.last[i] <= 0.0)
		{
			/* through the middle on its way down */
			if (set.count[i]++ == 0)
				set.times[i][0] = studio->life;
			set.times[i][1] = studio->life;
		}
		set.last[i] = tip - set.most[i];
	}
	return 1.0;
}

static void
look_bars (Studio *studio,
           gfloat *eye,
           gfloat *target,
           gfloat *fov)
{
	const gfloat s = (gfloat) (studio->in / 14.0);

	eye[0] = 0.70f + 0.45f * s;
	eye[1] = 1.95f;
	eye[2] = 2.15f;
	target[0] = -0.05f;
	target[1] = 1.12f;
	target[2] = 0.0f;
	*fov = 42.0f;
}

static void
write_bars (Studio *studio)
{
	/* what a formula says, where it still holds: w L^4 / 8 E I and 1.8751^2 / 2 pi root (E I / m L^4) */
	guint i;

	write_head (studio, set.stage == 0 ? "One shape, three materials: 1 m x 30 mm x 6 mm" : "A blow on the end of the two that are stiff", NULL);
	draw_ground (studio, 50.0f, 860.0f, 1820.0f, 176.0f);
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgStuff) stuff = lrg_stuff_find (bar_made[i]);
		const gdouble       stiff = lrg_stuff_ask_or (stuff, "stiffness", 1.0);
		const gdouble       dense = lrg_stuff_ask_or (stuff, "density", 1.0);
		const gdouble       sag = 12.0 * dense * 9.81 * pow (BAR_LONG, 4.0) / (8.0 * stiff * BAR_THICK * BAR_THICK);
		const gdouble       note = 3.5160 / (2.0 * G_PI) * sqrt (stiff * BAR_THICK * BAR_THICK / (12.0 * dense * pow (BAR_LONG, 4.0)));
		const gfloat        x = 80.0f + 610.0f * (gfloat) i;

		write_line (studio, FALSE, x, 876.0f, amber, "%s", bar_name[i]);
		if (i == 2)
			write_line (studio, FALSE, x, 922.0f, white, "swings: its end is %.0f mm down", 1e3 * tip_of (i));
		else
			write_line (studio, FALSE, x, 922.0f, white, set.stage == 0 && studio->in < 3.0 ? "hangs down: it still swings" : "hangs down %.1f mm", 1e3 * set.most[i]);
		if (i < 2)
			write_line (studio, FALSE, x, 958.0f, grey, "by formula %.1f mm", 1e3 * sag);
		else
			write_text (studio, FALSE, x, 958.0f, grey, "too far for the formula");
		if (i < 2 && set.stage == 1 && set.count[i] > 3)
			write_line (studio, FALSE, x, 994.0f, white, "%.2f Hz, by formula %.2f", (set.count[i] - 1) / (set.times[i][1] - set.times[i][0]), note);
	}
}

/* ==========================================================================
 * Coils
 * ========================================================================== */

#define COILS      4u
#define COIL_TOP   1.95f
#define COIL_LONG  0.30f
#define LOAD       4.0f
#define TOO_MUCH   10.0f

static const gfloat coil_wire[COILS] = { 0.002f, 0.0025f, 0.003f, 0.002f };

static gdouble
get_load (guint i)
{
	return i == 3u ? TOO_MUCH : LOAD;
}

static void
open_coils (Studio *studio)
{
	g_autoptr(LrgMaterial) steel = paint (0.55f, 0.57f, 0.60f, 0.28f, 0.95f);
	g_autoptr(LrgMaterial) iron = paint (0.10f, 0.10f, 0.11f, 0.55f, 0.6f);
	g_autoptr(LrgMaterial) hot = paint (0.42f, 0.09f, 0.05f, 0.55f, 0.3f);
	LrgEntity3D           *beam = add_box (studio, "Beam", studio->wood, "wood", 0.0f, 1.8f, 0.08f, 0.12f, 0.0f, COIL_TOP + 0.04f, 0.0f);
	guint                  i;

	for (i = 0; i < COILS; i++)
	{
		const gfloat           x = -0.60f + 0.40f * (gfloat) i;
		const gfloat           size = 0.045f * cbrtf ((gfloat) get_load (i) / LOAD);
		LrgEntity3D           *hook = add_entity (studio, NULL, "Hook", x, COIL_TOP - COIL_LONG - 0.01f, 0.0f);
		LrgRigidBodyComponent *body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);

		/* a plate the spring ends at, and the weight on it */
		give (hook, lrg_collider_component3d_new_box (0.03f, 0.01f, 0.03f));
		(void) add_mesh (hook, make_box (0.06f, 0.02f, 0.06f, 1, 0.0f, NULL, NULL), iron);
		g_object_set (body, "mass", 0.1f, "angular-damping", 2.0f, "linear-damping", 0.4f, NULL);
		give (hook, body);
		set.weights[i] = add_entity (studio, hook, "Weight", 0.0f, -0.01f - size, 0.0f);
		(void) add_mesh (set.weights[i], make_round (size, 2.0f * size, FALSE), i == 3u ? hot : iron);
		set.bodies[i] = hook;
		set.springs[i] = lrg_spring_component_new ();
		g_object_set (set.springs[i], "wire", coil_wire[i], "width", 0.03f, "turns", 12.0f, "length", COIL_LONG, "from-y", 0.0f, "to-x", 0.0f, "to-y", 0.01f, "target-guid", lrg_entity3d_ensure_guid (hook),
		              NULL);
		(void) add_part (studio, beam, set.springs[i], steel, x, -0.04f, 0.0f);
	}
}

static gdouble
step_coils (Studio *studio)
{
	guint i;

	if (set.stage == 0 && studio->in > 8.5)
	{
		/* somebody takes the weight off */
		set.stage = 1;
		lrg_entity3d_set_visible (set.weights[3], FALSE);
	}
	if (set.stage == 1)
	{
		/* by hand as well, within a second and a half */
		const guint id = lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (set.bodies[3], LRG_TYPE_RIGID_BODY_COMPONENT)));

		(void) lrg_dynamics_world_wake_body (lrg_world3d_get_physics (studio->world), id, NULL);
		(void) lrg_dynamics_world_set_mass (lrg_world3d_get_physics (studio->world), id, (gfloat) (0.3 + (TOO_MUCH - 0.3) * CLAMP (1.0 - (studio->in - 8.5) / 1.5, 0.0, 1.0)), NULL);
	}
	/* and it is let down on three of them by hand, within three seconds; the last one is
	 * dropped */
	for (i = 0; i < COILS && studio->in < 3.2; i++)
	{
		LrgRigidBodyComponent *body = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (set.bodies[i], LRG_TYPE_RIGID_BODY_COMPONENT));
		const gdouble          part = i == 3u ? (studio->in < 1.5 ? 0.0 : 1.0) : CLAMP (studio->in / 3.0, 0.0, 1.0);
		const guint            id = lrg_rigid_body_component_get_body_id (body);

		(void) lrg_dynamics_world_wake_body (lrg_world3d_get_physics (studio->world), id, NULL);
		(void) lrg_dynamics_world_set_mass (lrg_world3d_get_physics (studio->world), id,
		                                    (gfloat) (0.1 + (get_load (i) - 0.1) * part * part * (3.0 - 2.0 * part)), NULL);
	}
	for (i = 0; i < COILS; i++)
	{
		const gdouble longer = COIL_TOP - place_of (set.bodies[i], 1) - 0.01 - COIL_LONG;

		set.most[i] = MAX (set.most[i], longer);
		/* its middle: over the last three seconds before that */
		if (studio->in > 5.0 && studio->in <= 8.4)
			set.sums[i] += longer;
		set.last[i] = longer;
	}
	if (studio->in > 5.0 && studio->in <= 8.4)
		set.n_sums++;
	return 1.0;
}

static void
look_coils (Studio *studio,
            gfloat *eye,
            gfloat *target,
            gfloat *fov)
{
	const gfloat s = (gfloat) (studio->in / 14.0);

	eye[0] = -0.35f + 0.6f * s;
	eye[1] = 1.45f;
	eye[2] = 1.75f;
	target[0] = 0.0f;
	target[1] = 1.40f;
	target[2] = 0.0f;
	*fov = 42.0f;
}

static void
write_coils (Studio *studio)
{
	guint i;

	write_head (studio, set.stage == 0 ? "Springs of hard steel, 12 turns, 30 mm wide" : "The weight is off: what was overloaded stays long", NULL);
	draw_ground (studio, 50.0f, 860.0f, 1820.0f, 176.0f);
	for (i = 0; i < COILS; i++)
	{
		const gfloat x = 80.0f + 450.0f * (gfloat) i;
		gfloat       rate = 0.0f, lost = 0.0f;

		g_object_get (set.springs[i], "rate", &rate, "set", &lost, NULL);
		write_line (studio, FALSE, x, 876.0f, amber, i == 3u && set.stage > 0 ? "wire of %.1f mm, taken off" : i == 3u ? "wire of %.1f mm, %.0f kg dropped" : "wire of %.1f mm, %.0f kg", 1e3 * coil_wire[i], get_load (i));
		write_line (studio, FALSE, x, 922.0f, white, "%.0f mm longer", 1e3 * (studio->in > 8.4 && set.n_sums > 0 && i < 3u ? set.sums[i] / set.n_sums : set.last[i]));
		if (i < 3u)
			write_line (studio, FALSE, x, 958.0f, grey, "m g / k: %.0f mm", 1e3 * LOAD * 9.81 / MAX (rate, 1.0f));
		else
			write_line (studio, FALSE, x, 958.0f, white, "%.0f mm of it for good", 1e3 * MAX (-lost, 0.0));
		write_line (studio, FALSE, x, 994.0f, grey, "%.2f N for a mm", 1e-3 * rate);
	}
}

/* ==========================================================================
 * Blocks under an iron ball
 * ========================================================================== */

#define BLOCK_WIDE 0.24f
#define BLOCK_HIGH 0.14f
#define BALL       0.04f        /* m; of iron it weighs 2.1 kg */
#define BALL_KG    2.1f
#define FELL       0.15f

static const gchar *const block_name[3] = { "rubber", "foam", "jelly" };

static void
open_blocks (Studio *studio)
{
	LrgMaterial           *looks[3] = { paint (0.20f, 0.035f, 0.03f, 0.5f, 0.0f), paint (0.36f, 0.27f, 0.09f, 0.95f, 0.0f), paint (0.03f, 0.17f, 0.06f, 0.12f, 0.0f) };
	g_autoptr(LrgMaterial) iron = paint (0.16f, 0.16f, 0.17f, 0.35f, 0.9f);
	g_autoptr(LrgStuff)    jelly = lrg_stuff_new ();
	guint                  i;

	/* nobody has a file for it: water that holds together */
	lrg_stuff_set_number (jelly, "density", 1040.0);
	lrg_stuff_set_number (jelly, "stiffness", 2.5e4);
	lrg_stuff_set_number (jelly, "poisson-ratio", 0.49);
	lrg_stuff_set_number (jelly, "damping", 0.15);
	(void) add_box (studio, "Table", studio->wood, "wood", 0.0f, 1.5f, 0.06f, 0.6f, 0.0f, 0.77f, 0.0f);
	for (i = 0; i < 3; i++)
	{
		const gfloat x = -0.45f + 0.45f * (gfloat) i;

		set.soft[i] = lrg_soft_body_component_new ();
		g_object_set (set.soft[i], "size-x", BLOCK_WIDE, "size-y", BLOCK_HIGH, "size-z", BLOCK_WIDE, "cell", 0.03f, "material", i == 0 ? "soft-rubber" : "soft-foam", NULL);
		if (i == 2)
			lrg_soft_body_component_set_stuff (set.soft[i], jelly);
		(void) add_part (studio, NULL, set.soft[i], looks[i], x, 0.80f + 0.5f * BLOCK_HIGH + 0.001f, 0.0f);
		g_object_unref (looks[i]);
		set.bodies[i] = add_ball (studio, iron, BALL, BALL_KG, x, 0.80f + BLOCK_HIGH + BALL + FELL, 0.0f);
		set.most[i] = 1e9;
	}
}

static gdouble
step_blocks (Studio *studio)
{
	guint i;

	for (i = 0; i < 3; i++)
	{
		const gdouble low = place_of (set.bodies[i], 1) - BALL - 0.80 - BLOCK_HIGH;
		const gdouble v = speed_of (studio, set.bodies[i]);

		if (set.count[i] == 0)
			set.most[i] = MIN (set.most[i], low);
		/* it turned round: how high it gets again */
		if (set.count[i] == 0 && v > 0.0 && low < 0.02)
			set.count[i] = 1;
		if (set.count[i] == 1)
		{
			set.last[i] = MAX (set.last[i], low);
			if (v < 0.0)
				set.count[i] = 2;
		}
	}
	return studio->life < 0.15 ? 1.0 : studio->life < 0.40 ? 24.0 : studio->life < 1.0 ? 8.0 : 1.0;
}

static void
look_blocks (Studio *studio,
             gfloat *eye,
             gfloat *target,
             gfloat *fov)
{
	const gfloat s = (gfloat) (studio->in / 15.0);

	eye[0] = -0.2f + 0.4f * s;
	eye[1] = 1.26f;
	eye[2] = 1.45f;
	target[0] = 0.0f;
	target[1] = 0.94f;
	target[2] = 0.0f;
	*fov = 42.0f;
}

static void
write_blocks (Studio *studio)
{
	g_autofree gchar *slow = studio->slower > 1.0 ? g_strdup_printf ("%.0f times slower", studio->slower) : NULL;
	guint             i;

	write_head (studio, "An iron ball of 2.1 kg, from 15 cm", slow);
	draw_ground (studio, 50.0f, 860.0f, 1820.0f, 176.0f);
	for (i = 0; i < 3; i++)
	{
		const gfloat x = 80.0f + 610.0f * (gfloat) i;

		write_line (studio, FALSE, x, 876.0f, amber, "%s", block_name[i]);
		if (set.most[i] < 0.0)
			write_line (studio, FALSE, x, 922.0f, white, "goes in %.0f mm of 140", -1e3 * set.most[i]);
		if (set.count[i] > 0)
			write_line (studio, FALSE, x, 958.0f, white, set.last[i] > 0.002 ? "jumps up %.0f mm" : set.count[i] > 1 ? "stays in it" : "", 1e3 * MAX (set.last[i], 0.0));
		write_text (studio, FALSE, x, 994.0f, grey, i == 2 ? "stiffness and damping put in by hand" : "by its material file");
	}
}

/* ==========================================================================
 * Two crates
 * ========================================================================== */

#define CRATE    0.30f
#define CRATE_KG 8.0f
#define CUSHION  0.24f

static void
open_crates (Studio *studio)
{
	g_autoptr(LrgMaterial) cloth = paint (0.10f, 0.16f, 0.32f, 0.95f, 0.0f);
	guint                  i;

	set.soft[0] = lrg_soft_body_component_new ();
	g_object_set (set.soft[0], "size-x", 0.6f, "size-y", CUSHION, "size-z", 0.6f, "cell", 0.06f, "material", "soft-foam", NULL);
	(void) add_part (studio, NULL, set.soft[0], cloth, -0.5f, 0.5f * CUSHION + 0.001f, 0.0f);
	say (add_box (studio, "Planks", studio->woods[2], "wood", 0.0f, 0.6f, CUSHION, 0.6f, 0.5f, 0.5f * CUSHION, 0.0f), "oak");
	for (i = 0; i < 2; i++)
	{
		set.bodies[i] = add_box (studio, "Crate", studio->woods[0], "wood", CRATE_KG, CRATE, CRATE, CRATE, i == 0 ? -0.5f : 0.5f, CUSHION + 0.5f * CRATE + 0.8f, 0.0f);
		say (set.bodies[i], "pine");
		{
			const gfloat askew[3] = { 0.06f, 0.4f, 0.05f };

			lrg_entity3d_set_rotation_euler (set.bodies[i], askew);
		}
	}
}

static gdouble
step_crates (Studio *studio)
{
	static const gfloat still[3] = { 0.0f, 0.0f, 0.0f };
	guint i;

	/* held up for a moment */
	for (i = 0; i < 2 && studio->in < 1.5; i++)
	{
		const gfloat at[3] = { i == 0 ? -0.5f : 0.5f, CUSHION + 0.5f * CRATE + 0.8f, 0.0f };

		lrg_entity3d_set_position (set.bodies[i], at);
		lrg_rigid_body_component_set_linear_velocity (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (set.bodies[i], LRG_TYPE_RIGID_BODY_COMPONENT)), still);
	}
	for (i = 0; i < 2; i++)
	{
		const gdouble v = speed_of (studio, set.bodies[i]);
		const gdouble low = place_of (set.bodies[i], 1) - 0.5 * CRATE - CUSHION;

		/* what its middle is stopped by, over a step */
		if (studio->in > 1.6)
			set.most[i] = MAX (set.most[i], (v - set.last[i]) / STEP / 9.81);
		set.last[i] = v;
		set.sums[i] = MIN (set.sums[i], low);
	}
	return 1.0;
}

static void
look_crates (Studio *studio,
             gfloat *eye,
             gfloat *target,
             gfloat *fov)
{
	(void) studio;
	eye[0] = 0.0f;
	eye[1] = 1.15f;
	eye[2] = 2.95f;
	target[0] = 0.0f;
	target[1] = 0.62f;
	target[2] = 0.0f;
	*fov = 42.0f;
}

static void
write_crates (Studio *studio)
{
	write_head (studio, "Two crates of 8 kg fall 80 cm", NULL);
	draw_ground (studio, 50.0f, 860.0f, 1820.0f, 176.0f);
	write_text (studio, FALSE, 80.0f, 876.0f, amber, "on a cushion of soft foam");
	write_text (studio, FALSE, 980.0f, 876.0f, amber, "on oak");
	if (studio->in > 2.6)
	{
		write_line (studio, FALSE, 80.0f, 922.0f, white, "goes in %.0f mm of 240", -1e3 * set.sums[0]);
		write_line (studio, FALSE, 80.0f, 958.0f, white, "stopped by %.0f g at most", set.most[0]);
		write_line (studio, FALSE, 980.0f, 922.0f, white, "stopped by %.0f g or more", set.most[1]);
		write_text (studio, FALSE, 980.0f, 958.0f, grey, "within one step of 1/60 s: how much more is not worked out");
	}
	write_text (studio, FALSE, 80.0f, 994.0f, grey, "the knock on oak is worked out; the cushion makes no sound yet");
}

/* ==========================================================================
 * A ball that is pressed
 * ========================================================================== */

#define ROUND_BALL 0.10f

static void
open_press (Studio *studio)
{
	g_autoptr(LrgMaterial) rubber = paint (0.55f, 0.12f, 0.03f, 0.45f, 0.0f);
	LrgRigidBodyComponent *body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_KINEMATIC);

	(void) add_box (studio, "Table", studio->woods[2], "wood", 0.0f, 0.8f, 0.10f, 0.5f, 0.0f, 0.45f, 0.0f);
	set.soft[0] = lrg_soft_body_component_new ();
	g_object_set (set.soft[0], "shape", "ball", "size-x", 2.0f * ROUND_BALL, "material", "soft-rubber", "cell", 0.025f, NULL);
	set.bodies[1] = add_part (studio, NULL, set.soft[0], rubber, 0.0f, 0.50f + ROUND_BALL + 0.001f, 0.0f);
	set.bodies[0] = add_entity (studio, NULL, "Plate", 0.0f, 0.50f + 2.0f * ROUND_BALL + 0.05f, 0.0f);
	(void) add_mesh (set.bodies[0], make_box (0.36f, 0.04f, 0.36f, 1, 0.0f, NULL, NULL), studio->metal);
	give (set.bodies[0], lrg_collider_component3d_new_box (0.18f, 0.02f, 0.18f));
	give (set.bodies[0], body);
}

static gdouble
step_press (Studio *studio)
{
	gfloat        at[3] = { 0.0f, 0.0f, 0.0f };
	const gdouble t = studio->life;
	const gdouble low = 0.50 + 0.76 * 2.0 * ROUND_BALL + 0.02;
	const gdouble high = 0.50 + 2.0 * ROUND_BALL + 0.05;

	if (t < 4.0)
	{
		const gdouble s = CLAMP ((t - 0.5) / 2.8, 0.0, 1.0);

		at[1] = (gfloat) (high + (low - high) * s * s * (3.0 - 2.0 * s));
		lrg_entity3d_set_position (set.bodies[0], at);
		set.most[0] = 1.0 - (at[1] - 0.02 - 0.50) / (2.0 * ROUND_BALL);
	}
	else if (set.stage == 0)
	{
		/* it is drawn away sideways, faster than the ball can follow */
		set.stage = 1;
		lrg_world3d_remove_entity (studio->world, set.bodies[0]);
	}
	if (set.stage == 1)
		set.last[0] = MAX (set.last[0], place_of (set.bodies[1], 1) - 0.50 - ROUND_BALL);
	return t < 4.0 ? 1.0 : t < 4.05 ? 32.0 : t < 4.15 ? 12.0 : t < 4.3 ? 4.0 : 1.0;
}

static void
look_press (Studio *studio,
            gfloat *eye,
            gfloat *target,
            gfloat *fov)
{
	const gdouble t = studio->life;
	const gfloat  s = (gfloat) CLAMP ((t - 4.0) / 0.3, 0.0, 1.0);
	const gfloat  far = s * s * (3.0f - 2.0f * s);

	eye[0] = 0.25f;
	eye[1] = 0.90f + 0.25f * far;
	eye[2] = 1.05f + 1.95f * far;
	target[0] = 0.0f;
	target[1] = 0.62f + 0.72f * far;
	target[2] = 0.0f;
	*fov = 42.0f;
}

static void
write_press (Studio *studio)
{
	g_autofree gchar *slow = studio->slower > 1.0 ? g_strdup_printf ("%.0f times slower", studio->slower) : NULL;

	write_head (studio, set.stage == 0 ? "A rubber ball of 20 cm under a plate" : "And the plate is gone", slow);
	draw_ground (studio, 50.0f, 860.0f, 1820.0f, 140.0f);
	write_line (studio, FALSE, 80.0f, 880.0f, white, "pressed by %.0f %%", 100.0 * MAX (set.most[0], 0.0));
	if (set.stage == 1)
		write_line (studio, FALSE, 80.0f, 924.0f, white, "jumps %.2f m high", MAX (set.last[0], 0.0));
}

/* ==========================================================================
 * A hundred strands
 * ========================================================================== */

#define STRANDS 100u

static void
open_strands (Studio *studio)
{
	g_autoptr(LrgMaterial) skin = paint (0.50f, 0.46f, 0.42f, 0.7f, 0.0f);
	g_autoptr(LrgMaterial) hair = paint (0.33f, 0.13f, 0.04f, 0.42f, 0.0f);
	LrgRigidBodyComponent *body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_KINEMATIC);

	set.bodies[0] = add_entity (studio, NULL, "Head", 0.0f, 1.45f, 0.0f);
	(void) add_mesh (set.bodies[0], make_round (0.10f, 0.0f, TRUE), skin);
	give (set.bodies[0], lrg_collider_component3d_new_sphere (0.10f));
	give (set.bodies[0], body);
	set.rods[0] = lrg_rod_component_new ();
	g_object_set (set.rods[0], "material", "hair", "radius", 0.0005f, "end-radius", 0.0003f, "strands", STRANDS, "spread", 0.05f, "fan", 1.2f, "curl", 0.012f, "curl-turns", 4.0f, "segments", 40u,
	              "from-y", -0.095f, "to-y", -0.46f, NULL);
	(void) add_part (studio, set.bodies[0], set.rods[0], hair, 0.0f, 0.0f, 0.0f);
}

static gdouble
step_strands (Studio *studio)
{
	const gdouble t = studio->life;
	const gdouble part = CLAMP ((t - 1.5) / 1.0, 0.0, 1.0) * CLAMP ((8.6 - t) / 0.4, 0.0, 1.0);
	const gfloat  at[3] = { (gfloat) (0.22 * part * sin (4.6 * (t - 1.5))), 1.45f, 0.0f };
	const gfloat  turn[3] = { 0.0f, (gfloat) (0.7 * part * sin (2.9 * (t - 1.5))), 0.0f };

	lrg_entity3d_set_position (set.bodies[0], at);
	lrg_entity3d_set_rotation_euler (set.bodies[0], turn);
	return 1.0;
}

static void
look_strands (Studio *studio,
              gfloat *eye,
              gfloat *target,
              gfloat *fov)
{
	(void) studio;
	eye[0] = 0.0f;
	eye[1] = 1.32f;
	eye[2] = 1.25f;
	target[0] = 0.0f;
	target[1] = 1.24f;
	target[2] = 0.0f;
	*fov = 40.0f;
}

static void
write_strands (Studio *studio)
{
	LrgSoftReport report;

	lrg_soft_world_get_report (lrg_soft_world_get_for_level (studio->world), &report);
	write_head (studio, "A hundred curled strands, each worked out", NULL);
	draw_ground (studio, 50.0f, 860.0f, 1820.0f, 140.0f);
	write_line (studio, FALSE, 80.0f, 880.0f, white, "%u strands of 40 pieces, 1 mm thick, of hair", lrg_soft_rods_get_n_strands (lrg_rod_component_get_rods (set.rods[0])));
	write_text (studio, FALSE, 80.0f, 924.0f, grey, "real hair is 0.07 mm; the way of the ball is put in, theirs is not");
}

/* ==========================================================================
 * What it was
 * ========================================================================== */

static gdouble
step_words (Studio *studio)
{
	(void) studio;
	return 1.0;
}

static void
open_words (Studio *studio)
{
	(void) studio;
}

static void
look_words (Studio *studio,
            gfloat *eye,
            gfloat *target,
            gfloat *fov)
{
	look_crates (studio, eye, target, fov);
}

static void
write_words (Studio *studio)
{
	static const gchar *const lines[] = {
		"Worked out: how far they bend, swing, stretch, stay long, dent, jump and rub,",
		"from stiffness, density, damping and strength of the materials, by one solver.",
		"Guessed: in some material files stiffness and damping of rubber, foam and hair;",
		"that a dent in foam goes back within seconds.",
		"Put in: shapes, weights, blows, how the plate and the ball move, the jelly.",
		"Not there yet: soft things that tear, and the sound they make."
	};
	guint i;

	draw_ground (studio, 50.0f, 46.0f, 1820.0f, 600.0f);
	write_text (studio, TRUE, 80.0f, 70.0f, white, "What bends springs back");
	for (i = 0; i < G_N_ELEMENTS (lines); i++)
		write_text (studio, FALSE, 80.0f, 190.0f + 72.0f * (gfloat) i, i == 2 || i == 3 ? amber : white, lines[i]);
}

static const Scene scenes[] = {
	{ "bars", 14.0, open_bars, step_bars, look_bars, write_bars },
	{ "coils", 14.0, open_coils, step_coils, look_coils, write_coils },
	{ "blocks", 15.0, open_blocks, step_blocks, look_blocks, write_blocks },
	{ "crates", 9.0, open_crates, step_crates, look_crates, write_crates },
	{ "press", 11.0, open_press, step_press, look_press, write_press },
	{ "strands", 11.0, open_strands, step_strands, look_strands, write_strands },
	{ "words", 7.0, open_words, step_words, look_words, write_words }
};

/* The next one: what stood there is taken away. */
static void
begin (Studio *studio,
       guint   chapter)
{
	guint i;

	for (i = studio->props->len; i > 0; i--)
		if (lrg_entity3d_get_world (g_ptr_array_index (studio->props, i - 1u)) != NULL)
			lrg_world3d_remove_entity (studio->world, g_ptr_array_index (studio->props, i - 1u));
	g_ptr_array_set_size (studio->props, 0);
	memset (&set, 0, sizeof set);
	studio->chapter = chapter;
	studio->scene = &scenes[chapter];
	studio->in = studio->life = 0.0;
	studio->scene->open (studio);
}

/* The room all of it is in. */
static void
open_room (Studio *studio)
{
	g_autoptr(LrgMaterial) ground = paint (0.20f, 0.20f, 0.20f, 0.85f, 0.0f);
	const gfloat           at[3] = { 0.0f, 0.9f, 0.0f };

	studio->wall = paint (0.33f, 0.34f, 0.35f, 0.95f, 0.0f);
	add_box (studio, "Floor", ground, "concrete", 0.0f, 7.0f, 0.2f, 6.4f, 0.0f, -0.1f, 0.2f);
	add_box (studio, "Wall", studio->wall, "concrete", 0.0f, 7.0f, 3.4f, 0.2f, 0.0f, 1.6f, -2.0f);
	add_box (studio, "Left", studio->wall, "concrete", 0.0f, 0.2f, 3.4f, 6.4f, -3.4f, 1.6f, 0.2f);
	add_box (studio, "Right", studio->wall, "concrete", 0.0f, 0.2f, 3.4f, 6.4f, 3.4f, 1.6f, 0.2f);
	add_box (studio, "Front", NULL, "concrete", 0.0f, 7.0f, 3.4f, 0.2f, 0.0f, 1.6f, 3.3f);
	add_box (studio, "Ceiling", NULL, "plaster", 0.0f, 7.0f, 0.2f, 6.4f, 0.0f, 3.4f, 0.2f);
	add_lamp (studio, LRG_LIGHT3D_SPOT, 1.5f, 3.2f, 2.4f, at, 4.6f, 12.0f, TRUE);
	add_lamp (studio, LRG_LIGHT3D_POINT, -2.4f, 2.7f, 1.8f, NULL, 1.0f, 9.0f, FALSE);
	add_lamp (studio, LRG_LIGHT3D_POINT, 1.2f, 2.3f, 2.4f, NULL, 0.8f, 7.0f, FALSE);
}

/* ==========================================================================
 * The film
 * ========================================================================== */

static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *sound,
          Studio         *studio)
{
	const gfloat *s;
	gdouble       most = 0.0;
	guint         n;
	guint         i;

	studio->sounds++;
	s = lrg_air_pulse_get_samples (sound, &n);
	for (i = 0; i < n; i++)
		most = MAX (most, fabs (s[i]));
	studio->loudest = MAX (studio->loudest, most);
	if (g_getenv ("SPRINGS_SOUNDS") != NULL && most > 1.0)
	{
		gfloat at[3];

		lrg_air_pulse_get_position (sound, at);
		g_print ("%.2f s: %.1f Pa at %.2f %.2f %.2f\n", lrg_air_pulse_get_time (sound), most, at[0], at[1], at[2]);
	}
}

static LrgMaterial *
load_material (LrgProceduralPreset  preset,
               const gchar         *directory)
{
	g_autoptr(LrgProceduralTexture) texture = lrg_procedural_texture_new_preset (preset);
	g_autoptr(GError)               error = NULL;
	LrgMaterial                    *material;

	lrg_procedural_texture_set_tileable (texture, TRUE);
	material = lrg_procedural_texture_save_material (texture, directory, 1024, 1024, &error);
	if (material == NULL)
		g_error ("%s", error->message);
	return material;
}

static void
open_studio (Studio      *studio,
             const gchar *maps,
             gboolean     hears)
{
	g_autoptr(LrgAirComponent)         air = lrg_air_component_new (LRG_AIR_QUALITY_HIGH);
	g_autoptr(LrgAirContactsComponent) contacts = lrg_air_contacts_component_new ();
	const gfloat                       down[3] = { 0.0f, -9.81f, 0.0f };

	studio->maps = maps;
	/* nothing of this happens in a level that does not ask for it */
	{
		g_autoptr(GError) error = NULL;

		if (!lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "soft: on", &error))
			g_error ("%s", error->message);
	}
	studio->world = lrg_world3d_new ();
	(void) lrg_dynamics_world_set_gravity (lrg_world3d_ensure_physics (studio->world), down, NULL);
	studio->wood = load_material (LRG_PROCEDURAL_PRESET_WOOD, maps);
	{
		guint i;

		for (i = 0; i < 3; i++)
		{
			const gfloat shade = 0.46f - 0.11f * (gfloat) i;

			studio->woods[i] = lrg_material_copy (studio->wood);
			lrg_material_set_base_color (studio->woods[i], shade, 0.92f * shade, 0.84f * shade, 1.0f);
		}
		lrg_material_set_base_color (studio->wood, 0.42f, 0.39f, 0.36f, 1.0f);
	}
	studio->metal = load_material (LRG_PROCEDURAL_PRESET_METAL, maps);
	studio->stone = load_material (LRG_PROCEDURAL_PRESET_STONE, maps);
	open_room (studio);
	g_signal_connect (lrg_air_sound_bus_get (studio->world), "sound", G_CALLBACK (on_sound), studio);
	studio->ear = add_entity (studio, NULL, "Ears", 0.0f, 1.0f, 0.0f);
	lrg_world3d_set_audio_listener (studio->world, studio->ear);
	if (!hears)
		return;
	/* the rooms are heard, too: walls send back what they are made of */
	g_object_set (air, "flow", FALSE, "smoke", FALSE, NULL);
	studio->air = air;
	lrg_contact_sounds_set_limits (lrg_contact_sounds_get (studio->world), 0.8, 3);
	lrg_entity3d_add_component (add_entity (studio, NULL, "Air", 0.0f, 0.0f, 0.0f), LRG_COMPONENT (air));
	lrg_entity3d_add_component (add_entity (studio, NULL, "Contacts", 0.0f, 0.0f, 0.0f), LRG_COMPONENT (contacts));
	lrg_air_component_set_offline (air, TRUE);
	(void) lrg_air_component_prepare (air);
	studio->mixer = lrg_audio_mixer_new (RATE, 2);
	g_object_set (lrg_air_component_get_sound_component (air), "full-scale", (gfloat) WIDE, NULL);
	lrg_air_sound_component_set_mixer (lrg_air_component_get_sound_component (air), studio->mixer);
}

static void
hear (Studio *studio,
      GArray *sound,
      gdouble fade)
{
	gsize              n = 0;
	g_autofree gfloat *part = lrg_audio_mixer_render (studio->mixer, RATE / 60u, &n);
	const guint        at = sound->len;
	const gdouble      gain = pow (10.0, 0.05 * (WIDE - LOUD)) * fade;
	guint              i;

	g_array_set_size (sound, at + RATE / 60u * 2u);
	for (i = 0; i < RATE / 60u * 2u && i < n; i++)
	{
		const gdouble x = gain * part[i];

		g_array_index (sound, gfloat, at + i) = (gfloat) x;
	}
}

static gboolean
save_sound (const gchar *path,
            GArray      *sound,
            gdouble      loud)
{
	g_autoptr(LrgWaveData) wave = NULL;
	gfloat                *x = (gfloat *) (gpointer) sound->data;
	gfloat                 most = 0.0f;
	guint                  cut = 0;
	guint                  i;

	for (i = 0; i < sound->len; i++)
	{
		most = MAX (most, fabsf (x[i]));
		cut += fabsf (x[i]) > 1.0f;
		x[i] = CLAMP (x[i], -1.0f, 1.0f);
	}
	g_print ("sound: a full sample is %.0f dB, the largest is %.1f dB of it, %u are cut off\n", loud, 20.0 * log10 (MAX (most, 1e-9f)), cut);
	wave = lrg_wave_data_new_from_samples (RATE, 32, 2, (const guint8 *) sound->data, (gsize) sound->len * sizeof (gfloat));
	return wave != NULL && lrg_wave_data_export_wav (wave, path, NULL);
}

static Font
load_font (gint size)
{
	static const gchar *const places[] = {
		"/usr/share/fonts/rsms-inter-vf-fonts/InterVariable.ttf", "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
		"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/liberation-sans-fonts/LiberationSans-Regular.ttf"
	};
	Font  font = GetFontDefault ();
	gint  signs[96 + 1];
	guint i;

	for (i = 0; i < 95; i++)
		signs[i] = 32 + (gint) i;
	signs[95] = 0xb0;               /* degrees */
	for (i = 0; i < G_N_ELEMENTS (places); i++)
		if (g_file_test (places[i], G_FILE_TEST_EXISTS))
		{
			font = LoadFontEx (places[i], size, signs, 96);
			break;
		}
	SetTextureFilter (font.texture, TEXTURE_FILTER_BILINEAR);
	return font;
}

static FILE *
open_film (const gchar *path,
           gint         width,
           gint         height)
{
	g_autofree gchar *quoted = g_shell_quote (path);
	g_autofree gchar *command = g_strdup_printf ("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r 60 -i - -vf vflip "
	                                             "-c:v libx264 -preset veryfast -crf 19 -pix_fmt yuv420p -movflags +faststart %s",
	                                             width, height, quoted);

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
run (Studio      *studio,
     const gchar *film,
     const gchar *keep_sound,
     const gchar *pictures,
     gboolean     mute,
     gdouble      from,
     gdouble      until,
     guint        only)                /* G_N_ELEMENTS (scenes): all of them */
{
	gdouble                       length = 0.0;
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(GrlRenderTexture)   canvas = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GArray)             sound = g_array_new (FALSE, TRUE, sizeof (gfloat));
	g_autofree gchar             *maps = g_dir_make_tmp ("lrg-springs-XXXXXX", NULL);
	g_autofree gchar             *silent = film != NULL ? g_strconcat (film, ".pictures.mp4", NULL) : NULL;
	g_autofree gchar             *heard = keep_sound != NULL ? g_strdup (keep_sound) : film != NULL ? g_strconcat (film, ".wav", NULL) : NULL;
	const gboolean                live = film == NULL && pictures == NULL && keep_sound == NULL;
	const gboolean                draws = live || film != NULL || pictures != NULL;
	guint                         last;
	FILE                         *pipe = NULL;
	gdouble                       spent[2] = { 0.0, 0.0 };
	guint                         drawn = 0;
	guint                         frame;

	for (frame = 0; frame < G_N_ELEMENTS (scenes); frame++)
		length += only == G_N_ELEMENTS (scenes) || only == frame ? scenes[frame].length : 0.0;
	last = (guint) (MIN (until, length) * 60.0);
	SetTraceLogLevel (LOG_WARNING);
	if (draws)
	{
		if (!live)
			SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (live ? studio->width : 640, live ? studio->height : 360, "springs");
		if (!IsWindowReady ())
		{
			g_printerr ("springs: no window\n");
			return 1;
		}
		if (live)
			grl_window_set_target_fps (window, 60);
		else
			canvas = grl_render_texture_new (studio->width, studio->height);
		studio->large = load_font (studio->height * 76 / 1080);
		studio->small = load_font (studio->height * 40 / 1080);
		renderer = lrg_world3d_renderer_new ();
		{
			g_autoptr(LrgRenderQuality) looks = lrg_render_quality_new (LRG_RENDER_QUALITY_LEVEL_HIGH);

			lrg_world3d_renderer_set_quality (renderer, looks);
		}
		lrg_world3d_renderer_set_fallback_sun (renderer, FALSE);
	}
	open_studio (studio, maps, !mute && (film != NULL || keep_sound != NULL));
	studio->props = g_ptr_array_new_with_free_func (g_object_unref);
	begin (studio, only < G_N_ELEMENTS (scenes) ? only : 0);
	if (renderer != NULL)
	{
		g_autoptr(LrgEnvironment) environment = lrg_environment_new ();
		const gfloat              above[3] = { 0.10f, 0.105f, 0.115f };
		const gfloat              middle[4] = { 0.075f, 0.075f, 0.08f, 1.0f };
		const gfloat              below[3] = { 0.03f, 0.03f, 0.03f };

		lrg_environment_set_gradient (environment, above, middle, below);
		lrg_world3d_renderer_set_environment (renderer, environment);
	}
	if (pictures != NULL)
		g_mkdir_with_parents (pictures, 0755);
	if (film != NULL)
		pipe = open_film (silent, studio->width, studio->height);
	for (frame = 0; frame < last || live; frame++)
	{
		const gboolean shown = frame >= (guint) (from * 60.0);
		const gboolean keep = shown && (film != NULL || (pictures != NULL && frame % 60u == 30u));
		gint64         start = g_get_monotonic_time ();
		gfloat         eye[3];
		gfloat         target[3];
		gfloat         fov;

		if (live && grl_window_should_close (window))
			break;
		if (studio->in >= studio->scene->length - 0.5 * STEP)
		{
			if (studio->chapter + 1u >= G_N_ELEMENTS (scenes) || only < G_N_ELEMENTS (scenes))
				begin (studio, only < G_N_ELEMENTS (scenes) ? only : 0);
			else
				begin (studio, studio->chapter + 1u);
		}
		studio->slower = studio->scene->step (studio);
		lrg_world3d_set_fixed_step (studio->world, (gfloat) (STEP / studio->slower));
		lrg_world3d_step (studio->world, (gfloat) (STEP / studio->slower));
		studio->life += STEP / studio->slower;
		studio->in += STEP;
		studio->time += STEP;
		studio->scene->look (studio, eye, target, &fov);
		lrg_entity3d_set_position (studio->ear, eye);
		if (studio->mixer != NULL)
		{
			if (shown)
				hear (studio, sound, CLAMP (MIN (studio->time, length - studio->time) / 0.3, 0.0, 1.0));
			else
			{
				gsize n;

				g_free (lrg_audio_mixer_render (studio->mixer, RATE / 60u, &n));
			}
		}
		spent[0] += (gdouble) (g_get_monotonic_time () - start) * 1e-3;
		/* light and shadow come from the pictures before */
		if (!draws || !(live || keep || (shown && film != NULL) || (pictures != NULL && frame % 60u > 22u && frame % 60u < 30u)))
			continue;
		start = g_get_monotonic_time ();
		{
			g_autoptr(LrgCamera3D) camera = lrg_camera3d_new ();

			lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
			lrg_camera3d_set_target_xyz (camera, target[0], target[1], target[2]);
			lrg_camera3d_set_fovy (camera, fov);
			grl_window_begin_drawing (window);
			lrg_world3d_renderer_render (renderer, studio->world, camera, canvas, 0, 0);
			rlDrawRenderBatchActive ();
			if (canvas != NULL)
				grl_render_texture_begin (canvas);
			studio->scene->write (studio);
			rlDrawRenderBatchActive ();
			if (canvas != NULL)
				grl_render_texture_end (canvas);
			if (keep)
			{
				g_autoptr(GrlTexture) texture = grl_render_texture_get_texture (canvas);
				Image                 image = LoadImageFromTexture (*(const Texture2D *) grl_texture_get_handle (texture));

				drawn++;
				if (pipe != NULL)
					(void) fwrite (image.data, 4, (gsize) studio->width * (gsize) studio->height, pipe);
				if (pictures != NULL && frame % 60u == 30u)
				{
					g_autofree gchar *path = g_strdup_printf ("%s/%02u-%s.png", pictures, frame / 60u, studio->scene->name);

					ImageFlipVertical (&image);
					ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
					ExportImage (image, path);
				}
				UnloadImage (image);
			}
			grl_window_end_drawing (window);
		}
		spent[1] += (gdouble) (g_get_monotonic_time () - start) * 1e-3;
	}
	g_print ("%u steps of %.2f ms, %u pictures of %.2f ms; %u sounds, the loudest %.3g Pa 1 m away\n", frame, spent[0] / MAX (frame, 1u), drawn, spent[1] / MAX (drawn, 1u),
	         studio->sounds, studio->loudest);
	if (heard != NULL && !mute && !save_sound (heard, sound, LOUD))
		g_printerr ("springs: cannot write %s\n", heard);
	if (pipe != NULL)
	{
		if (pclose (pipe) != 0 || (mute ? rename (silent, film) != 0 : !join_sound (silent, heard, film)))
			g_printerr ("springs: the pictures are in %s and the sound in %s\n", silent, heard);
		else if (!mute)
		{
			(void) remove (silent);
			if (keep_sound == NULL)
				(void) remove (heard);
		}
	}
	if (renderer != NULL)
		lrg_world3d_renderer_release (renderer);
	g_clear_pointer (&studio->props, g_ptr_array_unref);
	g_clear_object (&studio->world);
	g_clear_object (&studio->wall);
	g_clear_object (&studio->mixer);
	g_clear_object (&studio->wood);
	for (frame = 0; frame < 3; frame++)
		g_clear_object (&studio->woods[frame]);
	g_clear_object (&studio->metal);
	g_clear_object (&studio->stone);
	{
		/* the maps were for this run only */
		static const gchar *const files[] = { "wood-albedo.png", "wood-normal.png", "wood-orm.png", "metal-albedo.png", "metal-normal.png", "metal-orm.png",
		                                      "stone-albedo.png", "stone-normal.png", "stone-orm.png" };
		guint                     i;

		for (i = 0; i < G_N_ELEMENTS (files); i++)
		{
			g_autofree gchar *path = g_build_filename (maps, files[i], NULL);

			(void) remove (path);
		}
		(void) remove (maps);
	}
	return 0;
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = g_option_context_new ("- what bends springs back");
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *name = NULL;
	g_autofree gchar         *film = NULL;
	g_autofree gchar         *sound = NULL;
	g_autofree gchar         *pictures = NULL;
	gdouble                   from = 0.0;
	gdouble                   until = 1e9;
	gint                      width = 1280;
	gint                      height = 720;
	gboolean                  license = FALSE;
	gboolean                  mute = FALSE;
	Studio                    studio;
	guint                     i;
	const GOptionEntry        entries[] = {
		{ "scene", 's', 0, G_OPTION_ARG_STRING, &name, "bars, coils, blocks, crates, press, strands or words (all of them)", "NAME" },
		{ "film", 'f', 0, G_OPTION_ARG_FILENAME, &film, "Write a film with its sound", "FILE.mp4" },
		{ "sound", 0, 0, G_OPTION_ARG_FILENAME, &sound, "Write the sound alone, or beside the film", "FILE.wav" },
		{ "mute", 0, 0, G_OPTION_ARG_NONE, &mute, "A film without sound: much faster", NULL },
		{ "pictures", 'p', 0, G_OPTION_ARG_FILENAME, &pictures, "Write a picture of each second", "DIRECTORY" },
		{ "from", 0, 0, G_OPTION_ARG_DOUBLE, &from, "Begin the film there", "SECONDS" },
		{ "until", 0, 0, G_OPTION_ARG_DOUBLE, &until, "And end it there", "SECONDS" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &width, "Of the picture (1280)", "PIXELS" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &height, "Of the picture (720)", "PIXELS" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &license, "Show the license", NULL },
		G_OPTION_ENTRY_NULL
	};

	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_summary (context, "Run it in examples/.  Without --film, --sound or --pictures it plays in a window, without sound.");
	g_option_context_set_description (context, "Examples:\n  springs --scene coils\n  springs --film /tmp/springs.mp4\n  springs --scene blocks --pictures /tmp/blocks\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("springs: %s\n", error->message);
		return 2;
	}
	if (license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	memset (&studio, 0, sizeof studio);
	studio.width = CLAMP (width, 64, 7680);
	studio.height = CLAMP (height, 64, 4320);
	for (i = 0; name != NULL && i < G_N_ELEMENTS (scenes); i++)
		if (strcmp (name, scenes[i].name) == 0)
			break;
	if (name == NULL)
		i = G_N_ELEMENTS (scenes);
	else if (i == G_N_ELEMENTS (scenes))
	{
		g_printerr ("springs: there is no scene \"%s\"\n", name);
		return 2;
	}
	return run (&studio, film, sound, pictures, mute, from, until, i);
}
