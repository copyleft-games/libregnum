/* cushions.c - what is in a pillow, on libregnum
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
 * Eight things one after the other: a head on pillows of down, cotton and foam; a pillow that
 * is flattened and shaken; somebody who falls on a mattress of springs and one of foam, and
 * the dents they leave; a blanket; a pillow that rips in the draught of a fan, on scales; one
 * ball pumped up three times; an air bed with a hole.  All of it is cushion3d,
 * inflatable3d and cloth3d of a level with the part "soft" switched on; this program sets it
 * up, films it, and measures what it writes on the picture.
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
	"cushions - what is in a pillow\n"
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
	LrgMaterial     *felt;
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

#define SETS 3u

/* What stands there; each chapter uses some of it. */
typedef struct
{
	LrgEntity3D            *bodies[SETS];
	LrgCushionComponent    *cushions[SETS];
	LrgInflatableComponent *blown[SETS];
	LrgEntity3D            *weights[SETS];
	LrgPersonComponent     *people[SETS];
	LrgEntity3D            *who[SETS];
	gdouble                 most[SETS];
	gdouble                 last[SETS];
	gdouble                 lowest[SETS];
	gdouble                 at[SETS];
	gdouble                 before;
	gdouble                 out;
	guint                   shakes;
	guint                   jet;
	gint                    stage;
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
 * What chapters share
 * ========================================================================== */

#define HEAD 0.092              /* m: a ball as wide as a head */

/* Cloth: one colour, a little rough, with a nap. */
static LrgMaterial *
dye (Studio *studio,
     gfloat  red,
     gfloat  green,
     gfloat  blue)
{
	(void) studio;
	/* the lamps are bright: what is white in a room sends back a third of that */
	return paint (0.5f * red, 0.5f * green, 0.5f * blue, 0.92f, 0.0f);
}

/* @cushion is described by the caller, and stands with its foot at @y. */
static LrgEntity3D *
add_soft (Studio      *studio,
          gpointer     component,
          LrgMaterial *cloth,          /* taken */
          gfloat       x,
          gfloat       y,
          gfloat       z)
{
	LrgEntity3D *entity = add_entity (studio, NULL, "Soft", x, y, z);

	(void) add_mesh (entity, NULL, cloth);
	give (entity, component);
	g_object_unref (cloth);
	return entity;
}

static gfloat
ask (gpointer     object,
     const gchar *name)
{
	gfloat value = 0.0f;

	g_object_get (object, name, &value, NULL);
	return value;
}

/* m above @floor of its highest point within @reach of a place, or the lowest there */
static gdouble
top_at (LrgSoftBody *body,
        gdouble      x,
        gdouble      z,
        gdouble      reach,
        gdouble      floor)
{
	const gfloat *points;
	const gfloat *normals;
	gdouble       sum = 0.0;
	guint         n, i, m = 0;

	if (body == NULL)
		return 0.0;
	points = lrg_soft_thing_get_points (LRG_SOFT_THING (body), &n);
	normals = lrg_soft_body_get_normals (body, NULL);
	for (i = 0; i < n; i += 3)
		if (hypot (points[i] - x, points[i + 2] - z) < reach && normals[i + 1] > 0.3f)
		{
			sum += points[i + 1];
			m++;
		}
	return m > 0 ? sum / m - floor : 0.0;
}

static gdouble
push_at (LrgSoftBody *body,
         gdouble      x,
         gdouble      y,
         gdouble      z)
{
	const gfloat at[3] = { (gfloat) x, (gfloat) y, (gfloat) z };

	return body != NULL ? lrg_soft_body_probe (body, at, NULL) : 0.0;
}

static void
take_away (Studio       *studio,
           LrgEntity3D **entity)
{
	if (*entity != NULL && lrg_entity3d_get_world (*entity) != NULL)
		lrg_world3d_remove_entity (studio->world, *entity);
	*entity = NULL;
}

/* ==========================================================================
 * A head on three pillows
 * ========================================================================== */

#define BENCH 0.45

static const gchar *const head_in[3] = { "down", "cotton-filling", "seat-foam" };
static const gchar *const head_name[3] = { "down", "cotton", "foam" };
static const gdouble      head_x[3] = { -0.85, 0.0, 0.85 };

static void
open_heads (Studio *studio)
{
	static const gfloat    colors[3][3] = { { 0.62f, 0.68f, 0.78f }, { 0.80f, 0.74f, 0.62f }, { 0.76f, 0.62f, 0.30f } };
	static const gfloat    mass[3] = { 0.55f, 1.3f, 0.0f };
	guint                  i;

	add_box (studio, "Bench", studio->woods[1], "wood", 0.0f, 2.9f, 0.08f, 0.75f, 0.0f, (gfloat) BENCH - 0.04f, 0.0f);
	add_box (studio, "Leg", studio->woods[2], "wood", 0.0f, 0.08f, 0.37f, 0.6f, -1.3f, 0.185f, 0.0f);
	add_box (studio, "Leg", studio->woods[2], "wood", 0.0f, 0.08f, 0.37f, 0.6f, 1.3f, 0.185f, 0.0f);
	for (i = 0; i < 3; i++)
	{
		set.cushions[i] = lrg_cushion_component_new ();
		g_object_set (set.cushions[i], "filling", head_in[i], "mass", mass[i], "size-x", 0.62f, "size-y", 0.17f, "size-z", 0.46f, "shape", "pillow", NULL);
		set.bodies[i] = add_soft (studio, set.cushions[i], dye (studio, colors[i][0], colors[i][1], colors[i][2]), (gfloat) head_x[i], (gfloat) BENCH + 0.087f, 0.0f);
	}
}

static gdouble
step_heads (Studio *studio)
{
	guint i;

	if (set.stage == 0 && studio->in > 2.5)
	{
		g_autoptr(LrgMaterial) wood = paint (0.55f, 0.34f, 0.24f, 0.45f, 0.0f);

		set.stage = 1;
		for (i = 0; i < 3; i++)
		{
			set.at[i] = top_at (lrg_cushion_component_get_body (set.cushions[i]), head_x[i], 0.0, 0.08, BENCH);
			set.weights[i] = add_ball (studio, wood, (gfloat) HEAD, 5.0f, (gfloat) head_x[i], (gfloat) (BENCH + set.at[i] + HEAD + 0.06), 0.0f);
			/* a head does not roll off: it has a neck */
			g_object_set (lrg_entity3d_get_component (set.weights[i], LRG_TYPE_RIGID_BODY_COMPONENT), "angular-damping", 30.0f, NULL);
		}
	}
	if (set.stage == 1 && studio->in > 9.5)
	{
		set.stage = 2;
		for (i = 0; i < 3; i++)
			take_away (studio, &set.weights[i]);
	}
	for (i = 0; i < 3 && set.stage == 1; i++)
	{
		LrgSoftBody *body = lrg_cushion_component_get_body (set.cushions[i]);

		set.last[i] = place_of (set.weights[i], 1) - HEAD - BENCH;
		set.most[i] = push_at (body, head_x[i], BENCH + 0.5 * set.last[i], 0.0);
	}
	if (set.stage == 2)
		for (i = 0; i < 3; i++)
			set.lowest[i] = top_at (lrg_cushion_component_get_body (set.cushions[i]), head_x[i], 0.0, 0.05, BENCH);
	return 1.0;
}

static void
look_heads (Studio *studio,
            gfloat *eye,
            gfloat *target,
            gfloat *fov)
{
	eye[0] = 0.25f - 0.03f * (gfloat) studio->in;
	eye[1] = 1.12f;
	eye[2] = 2.15f;
	target[0] = 0.0f;
	target[1] = 0.47f;
	target[2] = 0.0f;
	*fov = 42.0f;
}

static void
write_heads (Studio *studio)
{
	guint i;

	write_head (studio, "What is in a pillow", "a ball as a head: 5 kg");
	draw_ground (studio, 50.0f, 830.0f, 1820.0f, 206.0f);
	for (i = 0; i < 3; i++)
	{
		const gfloat x = 90.0f + 610.0f * (gfloat) i;

		write_line (studio, TRUE, x, 846.0f, amber, "%s, %.0f g", head_name[i], 1e3 * lrg_soft_filling_get_mass (lrg_soft_body_get_filling (lrg_cushion_component_get_body (set.cushions[i]), 0)));
		if (set.stage == 0)
			write_line (studio, FALSE, x, 916.0f, white, "%.0f mm high", 1e3 * top_at (lrg_cushion_component_get_body (set.cushions[i]), head_x[i], 0.0, 0.08, BENCH));
		else if (set.stage == 1)
		{
			write_line (studio, FALSE, x, 916.0f, white, "the head lies %.0f mm high of %.0f", 1e3 * MAX (MIN (set.last[i], set.at[i]), 0.0), 1e3 * set.at[i]);
			write_line (studio, FALSE, x, 956.0f, white, "%.1f kPa under it", 1e-3 * set.most[i]);
		}
		else
			write_line (studio, FALSE, x, 916.0f, white, "its dent: %.0f mm high of %.0f", 1e3 * set.lowest[i], 1e3 * set.at[i]);
	}
	write_text (studio, FALSE, 90.0f, 996.0f, grey, "from measured curves of down and foam; cotton by van Wyk's law, its loft is a guess");
}

/* ==========================================================================
 * Flattened and shaken
 * ========================================================================== */

static void
open_shake (Studio *studio)
{
	add_box (studio, "Bench", studio->woods[1], "wood", 0.0f, 1.6f, 0.08f, 0.9f, 0.0f, (gfloat) BENCH - 0.04f, 0.0f);
	set.cushions[0] = lrg_cushion_component_new ();
	g_object_set (set.cushions[0], "filling", "feathers", "mass", 0.16f, "size-x", 0.75f, "size-y", 0.2f, "size-z", 0.55f, NULL);
	set.bodies[0] = add_soft (studio, set.cushions[0], dye (studio, 0.62f, 0.68f, 0.78f), 0.0f, (gfloat) BENCH + 0.1f, 0.0f);
}

static gdouble
step_shake (Studio *studio)
{
	LrgSoftBody *body = lrg_cushion_component_get_body (set.cushions[0]);
	const gdouble high = top_at (body, 0.0, 0.0, 0.12, BENCH);

	if (set.stage == 0)
	{
		set.at[0] = high;
		if (studio->in > 1.6)
		{
			set.stage = 1;
			set.weights[0] = add_box (studio, "Crate", studio->woods[0], "wood", 14.0f, 0.42f, 0.16f, 0.34f, 0.0f, (gfloat) (BENCH + set.at[0] + 0.09), 0.0f);
		}
	}
	if (set.stage == 1 && studio->in > 4.6)
	{
		set.stage = 2;
		take_away (studio, &set.weights[0]);
	}
	if (set.stage == 2)
	{
		set.at[1] = high;
		if (studio->in > 7.0)
			set.stage = 3;
	}
	/* taken by its sides, up and down, three times */
	if (set.stage == 3 && body != NULL)
	{
		const gdouble t = (studio->in - 7.0) / 0.45;

		if (t >= 2.0 * set.shakes && set.shakes < 3)
		{
			const gfloat up[3] = { 0.0f, 2.3f, 0.0f }, spin[3] = { set.shakes % 2u == 0 ? 2.0f : -2.0f, 0.0f, 0.0f };

			lrg_soft_body_set_velocity (body, up, spin);
			lrg_cushion_component_shake (set.cushions[0], 1.0);
			set.shakes++;
		}
		/* not while it is in the air */
		if (studio->in > 9.6)
			set.at[2] = high;
	}
	return 1.0;
}

static void
look_shake (Studio *studio,
            gfloat *eye,
            gfloat *target,
            gfloat *fov)
{
	(void) studio;
	eye[0] = -0.7f;
	eye[1] = 1.15f;
	eye[2] = 1.75f;
	target[0] = 0.0f;
	target[1] = 0.62f;
	target[2] = 0.0f;
	*fov = 40.0f;
}

static void
write_shake (Studio *studio)
{
	write_head (studio, "Feathers flatten until somebody shakes them", "an old one: 160 g of feathers");
	draw_ground (studio, 50.0f, 846.0f, 1820.0f, 150.0f);
	write_line (studio, FALSE, 90.0f, 862.0f, white, "new: %.0f mm", 1e3 * set.at[0]);
	if (set.stage == 1)
		write_text (studio, FALSE, 460.0f, 862.0f, white, "a crate of 14 kg lies on it");
	if (set.stage >= 2)
		write_line (studio, FALSE, 460.0f, 862.0f, amber, "pressed flat once: %.0f mm", 1e3 * set.at[1]);
	if (set.stage >= 3 && set.at[2] <= 0.0)
		write_line (studio, FALSE, 1010.0f, 862.0f, amber, "shaken: %u", set.shakes);
	else if (set.stage >= 3)
		write_line (studio, FALSE, 1010.0f, 862.0f, amber, "shaken %u times: %.0f mm", set.shakes, 1e3 * set.at[2]);
	write_line (studio, FALSE, 90.0f, 908.0f, white, "%.0f %% of its loft is gone; it keeps in %.1f K m2/W", 100.0 * ask (set.cushions[0], "flat"), ask (set.cushions[0], "warmth"));
	write_text (studio, FALSE, 90.0f, 954.0f, grey, "how much it loses was measured (a patent of 2010); how it lies after that is worked out");
}

/* ==========================================================================
 * Two beds
 * ========================================================================== */

static const gdouble      bed_x[2] = { -0.75, 0.75 };
static const gchar *const bed_layers[2] = { "springs 0.15, seat-foam 0.04, wool-filling", "seat-foam 0.14, memory-foam" };
static const gchar *const bed_name[2] = { "pocket springs, foam, wool", "foam, memory foam" };

static void
open_beds (Studio *studio)
{
	guint i;

	/* limbs that knock on each other are made to sound like boxes: not what this is about */
	lrg_contact_sounds_set_limits (lrg_contact_sounds_get (studio->world), 50.0, 1);
	for (i = 0; i < 2; i++)
	{
		add_box (studio, "Bed", studio->woods[2], "wood", 0.0f, 1.0f, 0.2f, 2.05f, (gfloat) bed_x[i], 0.1f, 0.0f);
		set.cushions[i] = lrg_cushion_component_new ();
		g_object_set (set.cushions[i], "shape", "box", "layers", bed_layers[i], "size-x", 0.92f, "size-y", 0.2f, "size-z", 1.95f, "held", "bottom", NULL);
		set.bodies[i] = add_soft (studio, set.cushions[i], i == 0 ? dye (studio, 0.70f, 0.70f, 0.72f) : dye (studio, 0.72f, 0.66f, 0.56f), (gfloat) bed_x[i], 0.302f, 0.0f);
	}
}

static gdouble
step_beds (Studio *studio)
{
	guint i;

	if (set.stage == 0 && studio->in > 2.0)
	{
		/* on their backs, a hand's breadth or two above it */
		const gfloat lying[3] = { -0.5f * (gfloat) G_PI, 0.0f, 0.0f };

		set.stage = 1;
		for (i = 0; i < 2; i++)
		{
			set.who[i] = add_entity (studio, NULL, "Sam", (gfloat) bed_x[i], 0.95f, 0.85f);
			set.people[i] = lrg_person_component_new ("data/wound/shirt.person.yaml");
			g_object_set (set.people[i], "wait", TRUE, NULL);
			(void) lrg_entity3d_add_component (set.who[i], LRG_COMPONENT (set.people[i]));
			g_object_unref (set.people[i]);
			lrg_entity3d_set_rotation_euler (set.who[i], lying);
		}
	}
	/* nobody holds anything any more */
	if (set.stage == 1 && studio->in > 2.6)
	{
		set.stage = 2;
		for (i = 0; i < 2; i++)
			g_object_set (set.people[i], "strength", 0.0f, NULL);
	}
	if (set.stage == 2)
		for (i = 0; i < 2; i++)
		{
			gfloat hips[3] = { (gfloat) bed_x[i], 0.4f, 0.0f };

			(void) lrg_person_component_get_bone_position (set.people[i], "hips", hips);
			{
				/* over a hand's breadth and half a second, as a mat would show it */
				gdouble sum = 0.0;
				guint   k;

				for (k = 0; k < 25; k++)
					sum += push_at (lrg_cushion_component_get_body (set.cushions[i]), hips[0] + 0.04 * ((gint) (k % 5u) - 2), 0.36, hips[2] + 0.04 * ((gint) (k / 5u) - 2)) / 25.0;
				set.last[i] += (sum - set.last[i]) / 30.0;
			}
			set.most[i] = hips[1];
			set.at[i] = hips[2];
		}
	if (set.stage == 2 && studio->in > 10.0)
	{
		set.stage = 3;
		for (i = 0; i < 2; i++)
			take_away (studio, &set.who[i]);
	}
	if (set.stage == 3)
		for (i = 0; i < 2; i++)
		{
			LrgSoftBody *body = lrg_cushion_component_get_body (set.cushions[i]);

			/* where the hips lay, below what is beside it */
			set.lowest[i] = MAX (top_at (body, bed_x[i] + 0.38, set.at[i], 0.08, 0.0) - top_at (body, bed_x[i] + set.before, set.at[i], 0.08, 0.0), 0.0);
		}
	return 1.0;
}

static void
look_beds (Studio *studio,
           gfloat *eye,
           gfloat *target,
           gfloat *fov)
{
	const gfloat round = 0.5f - 0.05f * (gfloat) studio->in;
	const gfloat near = CLAMP (((gfloat) studio->in - 10.0f) / 1.5f, 0.0f, 1.0f), by = near * near * (3.0f - 2.0f * near);

	eye[0] = 2.6f * sinf (round);
	eye[1] = 1.75f;
	eye[2] = 2.75f * cosf (round);
	/* down to the edge of the beds, where a dent shows */
	eye[1] -= by * 0.95f;
	eye[2] += by * 0.1f;
	target[0] = 0.0f;
	target[1] = 0.32f + 0.05f * by;
	target[2] = -0.05f;
	*fov = 46.0f - 8.0f * by;
}

static void
write_beds (Studio *studio)
{
	guint i;

	write_head (studio, "Two beds", "75 kg, limp");
	draw_ground (studio, 50.0f, 846.0f, 1820.0f, 190.0f);
	for (i = 0; i < 2; i++)
	{
		const gfloat x = 90.0f + 900.0f * (gfloat) i;

		write_text (studio, FALSE, x, 862.0f, amber, bed_name[i]);
		write_line (studio, FALSE, x, 902.0f, white, lrg_soft_body_get_n_springs (lrg_cushion_component_get_body (set.cushions[i])) > 0 ? "%.0f kg, %u springs" : "%.0f kg, no springs", ask (set.cushions[i], "weight"), lrg_soft_body_get_n_springs (lrg_cushion_component_get_body (set.cushions[i])));
		if (set.stage == 2)
			write_line (studio, FALSE, x, 942.0f, white, "%.1f kPa under the hips", 1e-3 * set.last[i]);
		if (set.stage == 3)
			write_line (studio, FALSE, x, 942.0f, white, "the dent: %.0f mm deep, %.0f s after", 1e3 * set.lowest[i], studio->in - 10.0);
	}
	write_text (studio, FALSE, 90.0f, 990.0f, grey, "foam by measured curves; how long memory foam takes is a guess within 1 to 20 s");
}

/* ==========================================================================
 * A blanket
 * ========================================================================== */

static void
open_blanket (Studio *studio)
{
	lrg_contact_sounds_set_limits (lrg_contact_sounds_get (studio->world), 0.8, 3);
	add_box (studio, "Bed", studio->woods[2], "wood", 0.0f, 1.5f, 0.2f, 2.05f, 0.0f, 0.1f, 0.0f);
	set.cushions[0] = lrg_cushion_component_new ();
	g_object_set (set.cushions[0], "shape", "box", "layers", bed_layers[0], "size-x", 1.4f, "size-y", 0.2f, "size-z", 1.95f, NULL);
	set.bodies[0] = add_soft (studio, set.cushions[0], dye (studio, 0.70f, 0.70f, 0.72f), 0.0f, 0.302f, 0.0f);
	set.cushions[1] = lrg_cushion_component_new ();
	g_object_set (set.cushions[1], "filling", "down", "mass", 0.55f, "size-x", 0.66f, "size-y", 0.17f, "size-z", 0.45f, NULL);
	set.bodies[1] = add_soft (studio, set.cushions[1], dye (studio, 0.62f, 0.68f, 0.78f), 0.0f, 0.49f, -0.62f);
}

static gdouble
step_blanket (Studio *studio)
{
	if (set.stage == 0 && studio->in > 0.8)
	{
		LrgClothComponent *cloth = lrg_cloth_component_new ();
		LrgEntity3D       *entity = add_entity (studio, NULL, "Blanket", -0.95f, 0.98f, -0.45f);
		const gfloat       flat[4] = { -0.70710678f, 0.0f, 0.0f, 0.70710678f };

		set.stage = 1;
		lrg_entity3d_set_rotation (entity, flat);
		lrg_cloth_component_set_grid (cloth, 65, 52, 1.9f, 1.5f);
		lrg_cloth_component_set_pin_edges (cloth, 0);
		g_object_set (cloth, "density", 0.45f, "friction", 0.7f, "thickness", 0.04f, "color-r", 0.13f, "color-g", 0.035f, "color-b", 0.04f, NULL);
		give (entity, cloth);
		set.who[0] = entity;
	}
	return 1.0;
}

static void
look_blanket (Studio *studio,
              gfloat *eye,
              gfloat *target,
              gfloat *fov)
{
	eye[0] = 1.9f;
	eye[1] = 1.5f;
	eye[2] = 2.1f - 0.05f * (gfloat) studio->in;
	target[0] = 0.0f;
	target[1] = 0.38f;
	target[2] = -0.1f;
	*fov = 44.0f;
}

static void
write_blanket (Studio *studio)
{
	write_head (studio, "A blanket finds the bed by itself", "cloth3d on cushion3d");
	draw_ground (studio, 50.0f, 900.0f, 1820.0f, 100.0f);
	write_line (studio, FALSE, 90.0f, 916.0f, white, "%.1f kg of wool on a mattress and a pillow; both of them say \"soft\" in the level, and that is all", 0.45 * 1.9 * 1.5);
	write_text (studio, FALSE, 90.0f, 956.0f, grey, "a blanket presses with its weight; it does not hold down what is under it");
}

/* ==========================================================================
 * A pillow that rips
 * ========================================================================== */

static void
open_rip (Studio *studio)
{
	LrgAirFlowComponent *air;

	add_box (studio, "Bench", studio->woods[1], "wood", 0.0f, 1.3f, 0.08f, 0.8f, -0.7f, (gfloat) BENCH + 0.31f, 0.0f);
	add_box (studio, "Leg", studio->woods[2], "wood", 0.0f, 0.1f, 0.72f, 0.6f, -0.7f, 0.36f, 0.0f);
	{
		g_autoptr(LrgMaterial) metal = paint (0.22f, 0.24f, 0.26f, 0.4f, 0.8f);

		add_box (studio, "Fan", metal, "steel", 0.0f, 0.10f, 0.42f, 0.42f, -2.2f, 1.05f, 0.0f);
	}
	set.cushions[0] = lrg_cushion_component_new ();
	g_object_set (set.cushions[0], "filling", "down", "mass", 0.6f, "size-x", 0.62f, "size-y", 0.2f, "size-z", 0.5f, NULL);
	set.bodies[0] = add_soft (studio, set.cushions[0], dye (studio, 0.62f, 0.68f, 0.78f), -0.7f, (gfloat) BENCH + 0.452f, 0.0f);
	/* this chapter alone needs the wind of the room */
	g_object_set (studio->air, "flow", TRUE, "cell", 0.2f, NULL);
	(void) lrg_air_component_prepare (studio->air);
	if (studio->mixer != NULL)
	{
		/* it is made anew with that, and has to be told again where it plays */
		g_object_set (lrg_air_component_get_sound_component (studio->air), "full-scale", (gfloat) WIDE, NULL);
		lrg_air_sound_component_set_mixer (lrg_air_component_get_sound_component (studio->air), studio->mixer);
	}
	air = lrg_air_flow_component_find (studio->world);
	if (air != NULL && lrg_air_flow_component_get_flow (air) != NULL)
	{
		const gfloat from[3] = { -2.1f, 1.05f, 0.0f }, way[3] = { 1.0f, 0.08f, 0.0f };

		set.jet = lrg_air_flow_add_jet (lrg_air_flow_component_get_flow (air), from, way, 0.12f, 3.0f);
	}
}

static gdouble
step_rip (Studio *studio)
{
	LrgSoftBody *body = lrg_cushion_component_get_body (set.cushions[0]);

	if (set.stage == 0 && studio->in > 0.8)
		set.before = ask (set.cushions[0], "weight");
	if (set.stage == 0 && studio->in > 2.5)
	{
		const gfloat seam[3] = { -0.40f, (gfloat) BENCH + 0.45f, 0.1f };

		set.stage = 1;
		(void) lrg_cushion_component_rip (set.cushions[0], seam, 0.35);
	}
	if (set.stage == 1 && studio->in > 3.6 && set.shakes < 5 && studio->in > 3.6 + 1.1 * set.shakes)
	{
		const gfloat up[3] = { 0.0f, 1.7f, 0.0f }, spin[3] = { 0.0f, 0.0f, set.shakes % 2u == 0 ? 1.5f : -1.5f };

		if (body != NULL)
			lrg_soft_body_set_velocity (body, up, spin);
		lrg_cushion_component_shake (set.cushions[0], 1.0);
		set.shakes++;
	}
	if (set.stage == 1 && studio->in > 12.0)
	{
		const gfloat all[3] = { 0.0f, 0.0f, 0.0f };

		set.stage = 2;
		set.out = ask (set.cushions[0], "spilled");
		(void) lrg_cushion_component_restuff (set.cushions[0], all, 100.0);
		lrg_cushion_component_sew (set.cushions[0]);
	}
	return 1.0;
}

static void
look_rip (Studio *studio,
          gfloat *eye,
          gfloat *target,
          gfloat *fov)
{
	eye[0] = 0.1f + 0.03f * (gfloat) studio->in;
	eye[1] = 1.45f;
	eye[2] = 2.55f;
	target[0] = 0.05f;
	target[1] = 0.85f;
	target[2] = 0.0f;
	*fov = 50.0f;
}

static void
write_rip (Studio *studio)
{
	LrgSoftFluff *fluff = lrg_cushion_component_get_fluff (set.cushions[0]);
	gdouble       flying = 0.0, all = fluff != NULL ? lrg_soft_fluff_get_mass (fluff, &flying) : 0.0;

	write_head (studio, "What was in it comes out, and no more", "a fan blows with 3 m/s");
	/* twice, for feathers lie behind it */
	draw_ground (studio, 50.0f, 846.0f, 1820.0f, 190.0f);
	draw_ground (studio, 50.0f, 846.0f, 1820.0f, 190.0f);
	if (set.before > 0.0)
		write_line (studio, FALSE, 90.0f, 862.0f, white, "before: %.1f g with its cover", 1e3 * set.before);
	write_line (studio, FALSE, 90.0f, 902.0f, amber, "now: %.1f g", 1e3 * ask (set.cushions[0], "weight"));
	write_line (studio, FALSE, 560.0f, 902.0f, amber, "+ %.1f g outside, %.1f g of that in the air", 1e3 * all, 1e3 * flying);
	write_line (studio, FALSE, 1330.0f, 902.0f, amber, "= %.1f g", 1e3 * (ask (set.cushions[0], "weight") + all));
	if (set.stage == 0)
		write_text (studio, FALSE, 90.0f, 942.0f, white, "600 g of down");
	else if (set.stage == 1)
		write_line (studio, FALSE, 90.0f, 942.0f, white, "its seam is open for %.0f cm; shaken %u times", 100.0 * ask (set.cushions[0], "hole"), set.shakes);
	else
		write_line (studio, FALSE, 90.0f, 942.0f, white, "%.1f g gathered up, put back in, and sewn up", 1e3 * set.out);
	write_text (studio, FALSE, 90.0f, 990.0f, grey, "the wind is worked out; how readily it comes out of a slit, and how fast down sinks, are guesses");
}

/* ==========================================================================
 * Three balls
 * ========================================================================== */

static const gdouble ball_x[3] = { -0.8, 0.0, 0.8 };
static const gfloat  ball_kpa[3] = { 7.0f, 21.0f, 55.0f };

static void
open_balls (Studio *studio)
{
	guint i;

	g_object_set (studio->air, "flow", FALSE, NULL);

	for (i = 0; i < 3; i++)
	{
		LrgMaterial *skin = paint (0.62f, 0.25f, 0.09f, 0.6f, 0.0f);

		set.blown[i] = lrg_inflatable_component_new ();
		g_object_set (set.blown[i], "shape", "ball", "material", "ball-rubber", "size-x", 0.235f, "cell", 0.03f, "skin", 0.0031f, "pressure", 1e3f * ball_kpa[i], "gives", 0.0f, "skin-keeps", 5516.0f, "skin-eats",
		              32200.0f, NULL);
		set.bodies[i] = add_soft (studio, set.blown[i], skin, (gfloat) ball_x[i], 1.6f + 0.1175f, 0.0f);
	}
}

static gdouble
step_balls (Studio *studio)
{
	guint i;

	(void) studio;
	for (i = 0; i < 3; i++)
	{
		LrgSoftBody *body = lrg_inflatable_component_get_body (set.blown[i]);
		gfloat       low[3], high[3];

		if (body == NULL || !lrg_soft_thing_get_bounds (LRG_SOFT_THING (body), low, high))
			continue;
		if (low[1] < 0.03f)
			set.last[i] = 1.0;
		/* the first time it comes back up */
		if (set.last[i] > 0.0 && set.at[i] <= 0.0)
		{
			if (low[1] >= set.most[i])
				set.most[i] = low[1];
			else if (set.most[i] > 0.05)
				set.at[i] = set.most[i];
		}
		set.lowest[i] = low[1];
	}
	return 1.0;
}

static void
look_balls (Studio *studio,
            gfloat *eye,
            gfloat *target,
            gfloat *fov)
{
	(void) studio;
	eye[0] = 0.0f;
	eye[1] = 0.95f;
	eye[2] = 2.95f;
	target[0] = 0.0f;
	target[1] = 0.62f;
	target[2] = 0.0f;
	*fov = 48.0f;
}

static void
write_balls (Studio *studio)
{
	guint i;

	write_head (studio, "One ball, pumped up three times", "from 1.6 m");
	draw_ground (studio, 50.0f, 846.0f, 1820.0f, 150.0f);
	for (i = 0; i < 3; i++)
	{
		const gfloat x = 90.0f + 610.0f * (gfloat) i;

		write_line (studio, FALSE, x, 862.0f, amber, "%.0f kPa", ball_kpa[i]);
		if (set.at[i] > 0.0)
			write_line (studio, FALSE, x, 902.0f, white, "came back to %.2f m; measured: %.2f", set.at[i], 1.6 * (ball_kpa[i] + 5.516) / (ball_kpa[i] + 32.2));
		else
			write_line (studio, FALSE, x, 902.0f, white, "%.2f m", MAX (set.lowest[i], 0.0));
	}
	write_text (studio, FALSE, 90.0f, 950.0f, grey, "what a bounce takes was put in, from Allen and Allen 2022, who measured a basketball");
}

/* ==========================================================================
 * An air bed
 * ========================================================================== */

static void
open_airbed (Studio *studio)
{
	set.blown[0] = lrg_inflatable_component_new ();
	g_object_set (set.blown[0], "size-x", 0.8f, "size-y", 0.2f, "size-z", 1.9f, "pressure", 3000.0f, NULL);
	set.bodies[0] = add_soft (studio, set.blown[0], paint (0.10f, 0.22f, 0.42f, 0.35f, 0.0f), 0.0f, 0.105f, 0.0f);
}

static gdouble
step_airbed (Studio *studio)
{
	guint i;

	if (set.stage == 0 && studio->in > 1.6)
	{
		set.stage = 1;
		for (i = 0; i < 3; i++)
			set.weights[i] = add_box (studio, "Crate", studio->woods[i], "wood", i == 1 ? 35.0f : 18.0f, 0.42f, 0.24f, 0.42f, 0.0f, 0.42f, -0.62f + 0.62f * (gfloat) i);
	}
	if (set.stage == 1 && studio->in > 4.0)
	{
		set.stage = 2;
		lrg_inflatable_component_puncture (set.blown[0], 5e-4);
	}
	for (i = 0; i < 3 && set.stage > 0; i++)
		set.last[i] = place_of (set.weights[i], 1) - 0.12;
	return 1.0;
}

static void
look_airbed (Studio *studio,
             gfloat *eye,
             gfloat *target,
             gfloat *fov)
{
	eye[0] = 1.75f;
	eye[1] = 0.95f - 0.02f * (gfloat) studio->in;
	eye[2] = 1.7f;
	target[0] = 0.0f;
	target[1] = 0.17f;
	target[2] = 0.0f;
	*fov = 42.0f;
}

static void
write_airbed (Studio *studio)
{
	write_head (studio, "An air bed with a hole", set.stage == 2 ? "a hole of 5 cm2" : "it is tight");
	draw_ground (studio, 50.0f, 846.0f, 1820.0f, 150.0f);
	write_line (studio, FALSE, 90.0f, 862.0f, amber, "%.0f Pa in it, %.0f g of air", ask (set.blown[0], "gas"), 1e3 * ask (set.blown[0], "gas-mass"));
	if (set.stage > 0)
		write_line (studio, FALSE, 760.0f, 862.0f, white, "18, 35 and 18 kg lie %.0f, %.0f and %.0f mm above the floor", 1e3 * MAX (set.last[0], 0.0), 1e3 * MAX (set.last[1], 0.0), 1e3 * MAX (set.last[2], 0.0));
	write_text (studio, FALSE, 90.0f, 908.0f, white, "gas leaves as through a sharp edge (Saint-Venant and Wantzel, 0.61 of the hole)");
	write_text (studio, FALSE, 90.0f, 950.0f, grey, "the film is soft PVC of 0.4 mm; how far it stretches was put in");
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
	guint i;

	for (i = 0; i < 3; i++)
	{
		set.cushions[i] = lrg_cushion_component_new ();
		g_object_set (set.cushions[i], "filling", head_in[i], "size-x", 0.62f, "size-y", 0.17f, "size-z", 0.46f, NULL);
		(void) add_soft (studio, set.cushions[i], dye (studio, 0.5f, 0.5f - 0.05f * (gfloat) i, 0.52f - 0.12f * (gfloat) i), 1.1f + 0.1f * (gfloat) i, 0.1f + 0.24f * (gfloat) i, -0.6f);
	}
}

static void
look_words (Studio *studio,
            gfloat *eye,
            gfloat *target,
            gfloat *fov)
{
	(void) studio;
	eye[0] = 0.0f;
	eye[1] = 1.1f;
	eye[2] = 2.9f;
	target[0] = 0.0f;
	target[1] = 0.7f;
	target[2] = 0.0f;
	*fov = 46.0f;
}

static void
write_words (Studio *studio)
{
	static const gchar *const lines[] = {
		"measured, and held against: down under a load, foams, pillows, a basketball, lying on foam",
		"worked out: where the weight goes, what tears, what leaks, where feathers fly, the sound",
		"guessed: how cotton packs, how filling moves within, how it streams from a slit, wear",
		"off, and known: under light loads pillows give in too far; light foam pressed flat is too soft",
		"put in: the fan, the slit, the hole, the shaking, what a bounce of the ball takes",
	};
	guint i;

	write_head (studio, "What is what", NULL);
	draw_ground (studio, 50.0f, 170.0f, 1820.0f, 410.0f);
	for (i = 0; i < G_N_ELEMENTS (lines); i++)
		write_text (studio, FALSE, 80.0f, 196.0f + 72.0f * (gfloat) i, i == 2 || i == 3 ? amber : white, lines[i]);
}

static const Scene scenes[] = {
	{ "heads", 13.0, open_heads, step_heads, look_heads, write_heads },
	{ "shake", 11.0, open_shake, step_shake, look_shake, write_shake },
	{ "beds", 15.0, open_beds, step_beds, look_beds, write_beds },
	{ "blanket", 7.0, open_blanket, step_blanket, look_blanket, write_blanket },
	{ "rip", 15.0, open_rip, step_rip, look_rip, write_rip },
	{ "balls", 9.0, open_balls, step_balls, look_balls, write_balls },
	{ "airbed", 17.0, open_airbed, step_airbed, look_airbed, write_airbed },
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
	if (g_getenv ("CUSHIONS_SOUNDS") != NULL && most > 1.0)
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
	g_autoptr(LrgAirComponent)         air = lrg_air_component_new (LRG_AIR_QUALITY_LOW);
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
	studio->felt = load_material (LRG_PROCEDURAL_PRESET_FELT, maps);
	open_room (studio);
	g_signal_connect (lrg_air_sound_bus_get (studio->world), "sound", G_CALLBACK (on_sound), studio);
	studio->ear = add_entity (studio, NULL, "Ears", 0.0f, 1.0f, 0.0f);
	lrg_world3d_set_audio_listener (studio->world, studio->ear);
	/* wind, and the rooms are heard, too: walls send back what they are made of */
	g_object_set (air, "smoke", FALSE, "flow", FALSE, NULL);
	studio->air = air;
	if (!hears)
		g_object_set (air, "sound", FALSE, NULL);
	lrg_entity3d_add_component (add_entity (studio, NULL, "Air", 0.0f, 0.0f, 0.0f), LRG_COMPONENT (air));
	lrg_air_component_set_offline (air, TRUE);
	(void) lrg_air_component_prepare (air);
	if (!hears)
		return;
	lrg_contact_sounds_set_limits (lrg_contact_sounds_get (studio->world), 0.8, 3);
	lrg_entity3d_add_component (add_entity (studio, NULL, "Contacts", 0.0f, 0.0f, 0.0f), LRG_COMPONENT (contacts));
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
	g_autofree gchar             *maps = g_dir_make_tmp ("lrg-cushions-XXXXXX", NULL);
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
		window = grl_window_new (live ? studio->width : 640, live ? studio->height : 360, "cushions");
		if (!IsWindowReady ())
		{
			g_printerr ("cushions: no window\n");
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
		g_printerr ("cushions: cannot write %s\n", heard);
	if (pipe != NULL)
	{
		if (pclose (pipe) != 0 || (mute ? rename (silent, film) != 0 : !join_sound (silent, heard, film)))
			g_printerr ("cushions: the pictures are in %s and the sound in %s\n", silent, heard);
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
	g_clear_object (&studio->felt);
	{
		/* the maps were for this run only */
		static const gchar *const files[] = { "wood-albedo.png", "wood-normal.png", "wood-orm.png", "metal-albedo.png", "metal-normal.png", "metal-orm.png",
		                                      "stone-albedo.png", "stone-normal.png", "stone-orm.png", "felt-albedo.png", "felt-normal.png", "felt-orm.png" };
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
	g_autoptr(GOptionContext) context = g_option_context_new ("- what is in a pillow");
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
		{ "scene", 's', 0, G_OPTION_ARG_STRING, &name, "heads, shake, beds, blanket, rip, balls, airbed or words (all of them)", "NAME" },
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
	g_option_context_set_description (context, "Examples:\n  cushions --scene heads\n  cushions --film /tmp/cushions.mp4\n  cushions --scene rip --pictures /tmp/rip\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("cushions: %s\n", error->message);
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
		g_printerr ("cushions: there is no scene \"%s\"\n", name);
		return 2;
	}
	return run (&studio, film, sound, pictures, mute, from, until, i);
}
