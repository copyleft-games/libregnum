/* making.c - what holds, and what becomes of it, on libregnum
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
 * Three scenes.  --scene straps: a crate of two tonnes hangs on four straps while a
 * ship burns at 3 g; one of them is frayed; the crate goes to the wall behind and
 * bursts there.  --scene planks: three planks each, nailed, screwed and glued, under a
 * press.  --scene blade: a smith hardens a blade in oil and tempers it, and bends three
 * of them.  What tears, slips, breaks, hums, boils and turns blue is worked out; this
 * program switches the parts "joints" and "change" on, sets it up, films it and writes
 * the numbers down.  Of what is heard, the levels of fire, burner and cracks are by ear.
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

static const gchar license_text[] =
	"making - what holds, and what becomes of it\n"
	"Copyright 2026 Zach Podbielniak\n"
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
	gdouble      loud;             /* dB of a full sample */
	gdouble      low;              /* Hz: below this the microphone takes nothing; 0: all */
	void       (*open)   (Studio *studio);
	void       (*step)   (Studio *studio);        /* a sixtieth of a second of the film */
	void       (*look)   (Studio *studio, gfloat *eye, gfloat *target, gfloat *fov);
	void       (*write)  (Studio *studio);        /* on the picture */
	void       (*close)  (Studio *studio);
} Scene;

struct _Studio
{
	const Scene     *scene;
	LrgWorld3D      *world;
	LrgAirComponent *air;
	LrgEntity3D     *ear;
	LrgAirContactsComponent *contacts;
	const gchar     *maps;             /* directory of what is made for this run */
	LrgAudioMixer   *mixer;
	gdouble          time;             /* s of the film */
	LrgMaterial     *wood;
	LrgMaterial     *woods[3];         /* the same in three shades */
	LrgMaterial     *metal;
	LrgMaterial     *stone;
	Font             large;
	Font             small;
	gint             width;
	gint             height;
	gpointer         own;              /* of the scene */
	gdouble          kept[2][2];       /* of the microphone */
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
		lrg_world3d_add_entity (studio->world, entity);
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

static void
emit (Studio      *studio,
      LrgAirPulse *sound)              /* taken */
{
	if (sound == NULL)
		return;
	lrg_air_sound_bus_emit (lrg_air_sound_bus_get (studio->world), sound);
	lrg_air_pulse_unref (sound);
}

/* Whether what hits something is heard; of a heap of boards the three hardest blows of
 * a step. */
static void
listen_to_contacts (Studio   *studio,
                    gboolean  listens)
{
	lrg_contact_sounds_set_limits (lrg_contact_sounds_get (studio->world), listens ? 0.8 : 1e6, listens ? 3 : 1);
}

/* ==========================================================================
 * Words
 * ========================================================================== */

static const Color white = { 236, 238, 240, 255 };
static const Color grey = { 168, 174, 180, 255 };
static const Color amber = { 246, 176, 66, 255 };
static const Color red = { 236, 84, 62, 255 };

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

static void
draw_bar (Studio *studio,
          gfloat  x,
          gfloat  y,
          gfloat  width,
          gfloat  height,
          gdouble share,
          Color   color)
{
	const gfloat unit = (gfloat) studio->height / 1080.0f;

	DrawRectangleRec ((Rectangle) { x * unit, y * unit, width * unit, height * unit }, (Color) { 0, 0, 0, 130 });
	DrawRectangleRec ((Rectangle) { x * unit, y * unit, (gfloat) CLAMP (share, 0.0, 1.0) * width * unit, height * unit }, color);
}

/* ==========================================================================
 * Four straps
 * ========================================================================== */

#define BURNS     3.0          /* s: the engine starts */
#define FULL      10.0         /* s: and gives 3 g */
#define SLOW_FROM 18.5         /* s: from here on once more, slowly */
#define WALL_FROM 27.0         /* s: and the wall */
#define SLOWER    24.0
#define SLOWEST   160.0        /* while the first whips back */
#define AFT       -5.0         /* m: the face of the wall behind the crate */
#define AFT_THICK 0.010        /* m of steel */
#define BOARDS    54u
#define PIECES    160u
#define INGOTS    6u

/* A board of the crate, in its place. */
typedef struct
{
	gfloat       at[3];
	gfloat       turn[3];
	gfloat       size[3];            /* its grain runs along the first */
	guint        shade;
	LrgEntity3D *seen;
} Board;

/* What a strap ends with. */
typedef struct
{
	LrgEntity3D *hook;
	LrgEntity3D *ratchet;
} Fitting;

typedef struct
{
	LrgEntity3D       *crate;
	LrgEntity3D       *rings[4];
	LrgStrapComponent *straps[4];
	Fitting            fittings[4];
	LrgMaterial       *paints[4];
	LrgMaterial       *iron;
	LrgMaterial       *dark;
	Board              boards[BOARDS];
	LrgEntity3D       *pieces[PIECES];   /* what is left of it */
	guint              n_pieces;
	gfloat             goes[PIECES][3];  /* m/s they begin with */
	gboolean           off;              /* they have it */
	gdouble            burn;             /* g */
	gdouble            ship;             /* s of its own clock */
	guint              snapped;
	guint              order[4];
	gdouble            when[4];
	gdouble            seconds;          /* of the ship in the last step */
	guint              again;            /* 1: the straps, 2: the wall */
	guint64            random;
	gdouble            rumble[3];
	guint              pictures;
	/* the wall */
	LrgDeformableMesh       *wall;
	LrgMeshRendererComponent *wall_seen;
	LrgEntity3D             *wall_bodies[5];
	gboolean           burst;
	gdouble            hit;              /* s of the ship */
	gdouble            speed;            /* m/s it came with */
	gfloat             where[3];
	gdouble            dent;             /* m, in the end */
	gdouble            nails;            /* J they took */
	guint              broken;           /* boards */
} Hold;

static gdouble
chance (Hold *hold)
{
	hold->random = hold->random * G_GUINT64_CONSTANT (6364136223846793005) + G_GUINT64_CONSTANT (1442695040888963407);
	return (gdouble) (hold->random >> 40) / 16777216.0;
}

static void
on_snapped (LrgStrapComponent *strap,
            Studio            *studio)
{
	Hold *hold = studio->own;
	guint i;

	for (i = 0; i < 4; i++)
		if (hold->straps[i] == strap && hold->snapped < 4)
		{
			hold->order[hold->snapped] = i;
			hold->when[hold->snapped++] = hold->ship;
			g_print ("strap %u snaps after %.2f s\n", i + 1u, hold->ship);
		}
}

/* A round bar along points. */
static LrgMeshData *
make_bar (const gfloat (*p)[3],
          guint          n,
          gfloat         radius)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	const guint  round = 10u;
	guint        i;
	guint        j;
	guint        k;

	for (i = 0; i < n; i++)
	{
		const gfloat *a = p[i > 0 ? i - 1u : 0];
		const gfloat *b = p[i + 1u < n ? i + 1u : i];
		gfloat        way[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		gfloat        side[3];
		gfloat        up[3];
		const gfloat  length = MAX (sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]), 1e-6f);
		const gfloat  other[3] = { 0.0f, 0.0f, 1.0f };
		const guint   least = fabsf (way[2]) < 0.9f * length ? 2u : 0u;
		gfloat        wide;

		for (k = 0; k < 3; k++)
			way[k] /= length;
		side[0] = way[1] * (least == 2 ? other[2] : 0.0f);
		side[1] = -way[0] * (least == 2 ? other[2] : 0.0f) + (least == 0 ? way[2] : 0.0f);
		side[2] = least == 0 ? -way[1] : 0.0f;
		wide = MAX (sqrtf (side[0] * side[0] + side[1] * side[1] + side[2] * side[2]), 1e-6f);
		for (k = 0; k < 3; k++)
			side[k] /= wide;
		up[0] = way[1] * side[2] - way[2] * side[1];
		up[1] = way[2] * side[0] - way[0] * side[2];
		up[2] = way[0] * side[1] - way[1] * side[0];
		for (j = 0; j < round; j++)
		{
			const gfloat turn = 2.0f * (gfloat) G_PI * (gfloat) j / (gfloat) round;

			(void) lrg_mesh_data_add_vertex (mesh, p[i][0] + radius * (cosf (turn) * side[0] + sinf (turn) * up[0]), p[i][1] + radius * (cosf (turn) * side[1] + sinf (turn) * up[1]),
			                                 p[i][2] + radius * (cosf (turn) * side[2] + sinf (turn) * up[2]));
		}
		for (j = 0; j < round && i > 0; j++)
			lrg_mesh_data_add_quad (mesh, (i - 1u) * round + j, (i - 1u) * round + (j + 1u) % round, i * round + (j + 1u) % round, i * round + j);
	}
	lrg_mesh_data_compute_normals (mesh, 40.0f);
	return mesh;
}

/* A part of a crate or a buckle: seen only. */
static LrgEntity3D *
add_block (Studio      *studio,
           LrgEntity3D *parent,
           LrgMaterial *material,
           gfloat       sx,
           gfloat       sy,
           gfloat       sz,
           gfloat       x,
           gfloat       y,
           gfloat       z)
{
	LrgEntity3D *entity = add_entity (studio, parent, "Part", x, y, z);

	add_mesh (entity, make_box (sx, sy, sz, 1, x + y, NULL, NULL), material);
	return entity;
}

/* A flat hook, and a ratchet that has wound in what was slack; x is the way of the
 * strap, z what its flat side looks to. */
static void
make_fitting (Studio  *studio,
              Fitting *fitting,
              guint    which)
{
	Hold  *hold = studio->own;
	gfloat bend[15][3];
	gfloat drum[2][3] = { { 0.0f, -0.034f, 0.004f }, { 0.0f, 0.034f, 0.004f } };
	gfloat loop[2][3] = { { 0.075f, -0.029f, 0.0f }, { 0.075f, 0.029f, 0.0f } };
	guint  i;
	guint  j;

	fitting->hook = add_entity (studio, NULL, "Hook", 0.0f, 0.0f, 0.0f);
	for (j = 0; j < 2; j++)
	{
		/* two prongs round the bar of the ring */
		for (i = 0; i < 15; i++)
		{
			const gfloat turn = (gfloat) G_PI * (gfloat) (i < 3 ? 0 : i - 3) / 9.0f;

			bend[i][0] = i < 3 ? 0.075f - 0.030f * (gfloat) i : -0.018f * sinf (MIN (turn, (gfloat) G_PI)) + (i > 12 ? 0.014f * (gfloat) (i - 12u) : 0.0f) + 0.008f;
			bend[i][1] = (j == 0 ? -0.016f : 0.016f) + (i == 0 ? (j == 0 ? -0.013f : 0.013f) : 0.0f);
			bend[i][2] = i < 3 ? 0.014f * (gfloat) i / 2.0f : 0.014f * cosf (MIN (turn, (gfloat) G_PI));
		}
		add_mesh (add_entity (studio, fitting->hook, "Prong", 0.0f, 0.0f, 0.0f), make_bar ((const gfloat (*)[3]) bend, 15, 0.0048f), hold->iron);
	}
	add_mesh (add_entity (studio, fitting->hook, "Loop", 0.0f, 0.0f, 0.0f), make_bar ((const gfloat (*)[3]) loop, 2, 0.0055f), hold->iron);
	fitting->ratchet = add_entity (studio, NULL, "Ratchet", 0.0f, 0.0f, 0.0f);
	for (j = 0; j < 2; j++)
	{
		const gfloat side = j == 0 ? -0.0285f : 0.0285f;
		LrgEntity3D *grip = add_block (studio, fitting->ratchet, hold->iron, 0.12f, 0.0035f, 0.022f, 0.045f, side, 0.026f);
		const gfloat up[3] = { 0.0f, -0.16f, 0.0f };

		(void) add_block (studio, fitting->ratchet, hold->iron, 0.125f, 0.004f, 0.032f, -0.02f, side, 0.006f);
		lrg_entity3d_set_rotation_euler (grip, up);
	}
	(void) add_block (studio, fitting->ratchet, hold->dark, 0.035f, 0.062f, 0.016f, 0.10f, 0.0f, 0.036f);
	add_mesh (add_entity (studio, fitting->ratchet, "Drum", 0.0f, 0.0f, 0.0f), make_bar ((const gfloat (*)[3]) drum, 2, 0.010f), hold->iron);
	drum[0][1] = -0.0245f;
	drum[1][1] = 0.0245f;
	add_mesh (add_entity (studio, fitting->ratchet, "Wound", 0.0f, 0.0f, 0.0f), make_bar ((const gfloat (*)[3]) drum, 2, 0.019f), hold->paints[which]);
}

/* Hooks and ratchets go where their straps are. */
static void
lay_fittings (Hold *hold)
{
	guint i;
	guint k;

	for (i = 0; i < 4; i++)
	{
		LrgStrap *strap = lrg_strap_component_get_strap (hold->straps[i]);
		guint     part;
		guint     n;

		if (strap == NULL)
			continue;
		n = lrg_strap_get_n_points (strap);
		for (part = 0; part < 2; part++)
		{
			/* its last point is at the ring */
			const guint at = part == 0 ? n - 1u : n - 7u;
			const guint next = part == 0 ? n - 3u : n - 9u;
			gdouble     a[3];
			gdouble     b[3];
			gfloat      m[16] = { 0.0f };
			gfloat      way[3];
			gfloat      across[3];
			gfloat      length = 0.0f;

			lrg_strap_get_point (strap, at, a, NULL);
			lrg_strap_get_point (strap, next, b, NULL);
			for (k = 0; k < 3; k++)
			{
				way[k] = (gfloat) (b[k] - a[k]);
				length += way[k] * way[k];
			}
			length = MAX (sqrtf (length), 1e-6f);
			for (k = 0; k < 3; k++)
				way[k] /= length;
			/* its breadth is upright */
			length = MAX (sqrtf (way[0] * way[0] + way[2] * way[2]), 1e-6f);
			across[0] = -way[1] * way[0] / length;
			across[1] = length;
			across[2] = -way[1] * way[2] / length;
			for (k = 0; k < 3; k++)
			{
				m[k] = way[k];
				m[4 + k] = across[k];
				m[12 + k] = (gfloat) a[k];
			}
			m[8] = way[1] * across[2] - way[2] * across[1];
			m[9] = way[2] * across[0] - way[0] * across[2];
			m[10] = way[0] * across[1] - way[1] * across[0];
			if (m[10] < 0.0f)
			{
				/* its handle is on the side it is seen from */
				for (k = 0; k < 3; k++)
				{
					m[4 + k] = -m[4 + k];
					m[8 + k] = -m[8 + k];
				}
			}
			m[15] = 1.0f;
			lrg_entity3d_set_world_matrix (part == 0 ? hold->fittings[i].hook : hold->fittings[i].ratchet, m);
		}
	}
}

static void
plan_boards (Hold *hold)
{
	guint n = 0;
	guint i;

	memset (hold->boards, 0, sizeof hold->boards);
	for (i = 0; i < 28; i++, n++)
	{
		/* on its four long sides, a finger apart */
		const guint  face = i / 7u;
		const gfloat off = ((gfloat) (i % 7u) - 3.0f) * 0.1714f;
		const gfloat sign = face % 2u == 0 ? 1.0f : -1.0f;
		Board       *b = &hold->boards[n];

		b->size[0] = 1.4f;
		b->size[1] = 0.160f;
		b->size[2] = 0.02f;
		b->at[1] = face < 2 ? off : sign * 0.59f;
		b->at[2] = face < 2 ? sign * 0.59f : off;
		b->turn[0] = face < 2 ? 0.0f : 0.5f * (gfloat) G_PI;
		b->shade = (i * 5u + i / 3u) % 3u;
	}
	for (i = 0; i < 14; i++, n++)
	{
		/* and its two ends */
		Board *b = &hold->boards[n];

		b->size[0] = 1.18f;
		b->size[1] = 0.160f;
		b->size[2] = 0.02f;
		b->at[0] = i < 7 ? 0.69f : -0.69f;
		b->at[1] = ((gfloat) (i % 7u) - 3.0f) * 0.1714f;
		b->turn[1] = 0.5f * (gfloat) G_PI;
		b->shade = (i * 7u + 1u) % 3u;
	}
	for (i = 0; i < 12; i++, n++)
	{
		/* battens round its edges */
		const guint  axis = i / 4u;
		const gfloat a = i % 2u == 0 ? 1.0f : -1.0f;
		const gfloat s = (i / 2u) % 2u == 0 ? 1.0f : -1.0f;
		Board       *b = &hold->boards[n];

		b->size[0] = axis == 0 ? 1.44f : 1.25f;
		b->size[1] = b->size[2] = 0.10f;
		b->at[0] = axis == 0 ? 0.0f : a * 0.665f;
		b->at[1] = axis == 1 ? 0.0f : axis == 0 ? a * 0.575f : s * 0.575f;
		b->at[2] = axis == 2 ? 0.0f : s * 0.575f;
		b->turn[1] = axis == 2 ? 0.5f * (gfloat) G_PI : 0.0f;
		b->turn[2] = axis == 1 ? 0.5f * (gfloat) G_PI : 0.0f;
		b->shade = 2;
	}
}

/* The wall as it was made: whole, and even. */
static void
mend_wall (Studio *studio)
{
	Hold                *hold = studio->own;
	g_autoptr(GArray)    points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)    corners = g_array_new (FALSE, FALSE, sizeof (guint32));
	const guint          across = 110u;
	const guint          up = 64u;
	guint                i;
	guint                j;

	for (i = 0; i < 5; i++)
		if (hold->wall_bodies[i] != NULL)
			lrg_world3d_remove_entity (studio->world, hold->wall_bodies[i]);
	memset (hold->wall_bodies, 0, sizeof hold->wall_bodies);
	hold->wall_bodies[0] = add_box (studio, "Aft wall", NULL, "metal", 0.0f, 0.4f, 3.9f, 6.6f, (gfloat) AFT - 0.2f, 1.75f, 0.6f);
	for (j = 0; j <= up; j++)
		for (i = 0; i <= across; i++)
		{
			const gfloat p[3] = { (gfloat) AFT, -0.2f + 3.9f * (gfloat) j / (gfloat) up, -2.7f + 6.6f * (gfloat) i / (gfloat) across };

			g_array_append_vals (points, p, 3);
			if (i > 0 && j > 0)
			{
				const guint32 d = j * (across + 1u) + i;
				const guint32 quad[6] = { d - across - 2u, d, d - across - 1u, d - across - 2u, d - 1u, d };

				g_array_append_vals (corners, quad, 6);
			}
		}
	(void) lrg_deformable_mesh_set_mesh (hold->wall, points->len / 3u, (const gfloat *) (gpointer) points->data, corners->len, (const guint32 *) (gpointer) corners->data, NULL);
	hold->dent = 0.0;
}

static void
draw_wall (Hold *hold)
{
	LrgMeshData      *mesh = lrg_mesh_data_new ();
	g_autoptr(GArray) uvs = g_array_new (FALSE, FALSE, sizeof (gfloat));
	const gfloat     *p;
	const guint32    *t;
	guint          n;
	guint          i;

	p = lrg_deformable_mesh_get_positions (hold->wall, &n);
	for (i = 0; i + 2u < n; i += 3)
	{
		const gfloat uv[2] = { 2.0f * p[i + 2u], 2.0f * p[i + 1u] };

		(void) lrg_mesh_data_add_vertex (mesh, p[i], p[i + 1u], p[i + 2u]);
		g_array_append_vals (uvs, uv, 2);
	}
	(void) lrg_mesh_data_set_uvs (mesh, (const gfloat *) (gpointer) uvs->data, uvs->len);
	t = lrg_deformable_mesh_get_indices (hold->wall, &n);
	for (i = 0; i + 2u < n; i += 3)
		lrg_mesh_data_add_triangle (mesh, t[i], t[i + 1u], t[i + 2u]);
	lrg_mesh_data_compute_normals (mesh, 60.0f);
	lrg_mesh_renderer_component_set_mesh_data (hold->wall_seen, mesh);
	lrg_mesh_data_free (mesh);
}

static void
fill_hold (Studio *studio)
{
	Hold *hold = studio->own;
	guint i;

	for (i = 0; i < hold->n_pieces; i++)
		lrg_world3d_remove_entity (studio->world, hold->pieces[i]);
	hold->n_pieces = 0;
	for (i = 0; i < 4; i++)
	{
		if (hold->rings[i] != NULL)
			lrg_world3d_remove_entity (studio->world, hold->rings[i]);
		if (hold->fittings[i].hook != NULL)
			lrg_world3d_remove_entity (studio->world, hold->fittings[i].hook);
		if (hold->fittings[i].ratchet != NULL)
			lrg_world3d_remove_entity (studio->world, hold->fittings[i].ratchet);
	}
	if (hold->crate != NULL)
		lrg_world3d_remove_entity (studio->world, hold->crate);
	hold->burst = hold->off = FALSE;
	hold->broken = 0;
	hold->snapped = 0;
	hold->ship = 0.0;
	hold->random = 77;
	mend_wall (studio);
	draw_wall (hold);
	/* the crate stands with its face against stops on the bulkhead */
	hold->crate = add_box (studio, "Crate", NULL, "wood", 2000.0f, 1.4f, 1.2f, 1.2f, 0.0f, 1.75f, 0.0f);
	{
		g_autoptr(LrgMaterial) inside = paint (0.03f, 0.022f, 0.015f, 0.95f, 0.0f);

		add_mesh (add_entity (studio, hold->crate, "Inside", 0.0f, 0.0f, 0.0f), make_box (1.36f, 1.16f, 1.16f, 1, 0.0f, NULL, NULL), inside);
	}
	for (i = 0; i < BOARDS; i++)
	{
		Board *b = &hold->boards[i];

		b->seen = add_entity (studio, hold->crate, "Board", b->at[0], b->at[1], b->at[2]);
		lrg_entity3d_set_rotation_euler (b->seen, b->turn);
		add_mesh (b->seen, make_box (b->size[0], b->size[1], b->size[2], 1, 0.23f * (gfloat) i, NULL, NULL), studio->woods[b->shade]);
	}
	for (i = 0; i < 4; i++)
	{
		const gfloat up = i < 2 ? 1.0f : -1.0f;
		const gfloat side = i % 2u == 0 ? 1.0f : -1.0f;
		LrgEntity3D *drawn;

		/* from rings in the bulkhead back to the corners of its far face */
		hold->rings[i] = add_box (studio, "Ring", NULL, "metal", 0.0f, 0.04f, 0.11f, 0.11f, 0.90f, 1.75f + 0.85f * up, 1.36f * side);
		add_mesh (add_entity (studio, hold->rings[i], "Plate", 0.012f, 0.0f, 0.0f), make_box (0.014f, 0.13f, 0.11f, 1, 0.0f, NULL, NULL), hold->dark);
		{
			gfloat arc[11][3];
			guint  k;

			for (k = 0; k < 11; k++)
			{
				const gfloat turn = (gfloat) G_PI * ((gfloat) k / 10.0f - 0.5f);

				arc[k][0] = 0.008f - 0.055f * cosf (turn);
				arc[k][1] = 0.042f * sinf (turn);
				arc[k][2] = 0.0f;
			}
			add_mesh (add_entity (studio, hold->rings[i], "Bow", 0.0f, 0.0f, 0.0f), make_bar ((const gfloat (*)[3]) arc, 11, 0.007f), hold->iron);
		}
		drawn = add_entity (studio, hold->rings[i], "Strap", 0.0f, 0.0f, 0.0f);
		hold->straps[i] = lrg_strap_component_new ();
		g_object_set (hold->straps[i], "material", "polyester-yarn", "target-guid", lrg_entity3d_ensure_guid (hold->crate),
		              "from-x", -0.05f, "from-y", 0.0f, "from-z", 0.0f, "to-x", -0.64f, "to-y", 0.56f * up, "to-z", 0.64f * side, "turn", 90.0f,
		              "width", 0.050f, "thickness", 0.001125f, "preload", 1200.0f, "frayed", i == 0 ? 0.42f : 0.0f, "frayed-at", 0.45f,
		              "shaking-low", 25.0f, "shaking-high", 200.0f, "segments", 24u, "sounds", !hold->again, NULL);
		g_object_set (hold->straps[i], "panel-size", 1.4f, "panel-thickness", 0.006f, "panel-material", "plywood", NULL);
		g_signal_connect (hold->straps[i], "snapped", G_CALLBACK (on_snapped), studio);
		add_mesh (drawn, NULL, hold->paints[i]);
		(void) lrg_entity3d_add_component (drawn, LRG_COMPONENT (hold->straps[i]));
		g_object_unref (hold->straps[i]);
		make_fitting (studio, &hold->fittings[i], i);
	}
}

static void sail (Studio *studio, gdouble seconds);

/* A weave: threads over and under each other, and a dark line along both edges. */
static LrgMaterial *
make_webbing (const gchar *directory)
{
	const gint        size = 256;
	Image             image = GenImageColor (size, size, WHITE);
	LrgMaterial      *material = paint (0.42f, 0.055f, 0.004f, 0.95f, 0.0f);
	g_autofree gchar *path = g_build_filename (directory, "webbing.png", NULL);
	gint              x;
	gint              y;

	for (y = 0; y < size; y++)
		for (x = 0; x < size; x++)
		{
			const gdouble u = (gdouble) x / size;
			const gdouble v = (gdouble) y / size;
			const gdouble a = u * 22.0;
			const gdouble b = v * 16.0;
			const gboolean over = ((gint) floor (a) + (gint) floor (b)) % 2 == 0;
			const gdouble across = fabs (sin (G_PI * a));
			const gdouble along = fabs (sin (G_PI * b));
			gdouble       light = over ? 0.45 + 0.55 * across * (0.6 + 0.4 * along) : 0.30 + 0.45 * along * across;
			guchar        c;

			if (fabs (u - 0.12) < 0.03 || fabs (u - 0.88) < 0.03)
				light *= 0.25;
			c = (guchar) CLAMP (255.0 * light, 0.0, 255.0);
			ImageDrawPixel (&image, x, y, (Color) { c, c, c, 255 });
		}
	ExportImage (image, path);
	UnloadImage (image);
	lrg_material_set_texture_ref (material, LRG_MATERIAL_SLOT_ALBEDO, path);
	return material;
}

/* Plates of half a metre, each with a seam and a line painted across it. */
static LrgMaterial *
make_plates (const gchar *directory)
{
	const gint        size = 512;
	Image             image = GenImageColor (size, size, (Color) { 205, 208, 210, 255 });
	LrgMaterial      *material = paint (0.17f, 0.18f, 0.19f, 0.5f, 0.2f);
	g_autofree gchar *path = g_build_filename (directory, "plates.png", NULL);

	ImageDrawRectangle (&image, 0, 0, size, 14, (Color) { 40, 42, 44, 255 });
	ImageDrawRectangle (&image, 0, 0, 14, size, (Color) { 40, 42, 44, 255 });
	ImageDrawRectangle (&image, 0, size / 2, size, 8, (Color) { 120, 122, 124, 255 });
	ImageDrawRectangle (&image, size / 2, 0, 8, size, (Color) { 120, 122, 124, 255 });
	ExportImage (image, path);
	UnloadImage (image);
	lrg_material_set_texture_ref (material, LRG_MATERIAL_SLOT_ALBEDO, path);
	return material;
}

static void
open_straps (Studio *studio)
{
	Hold                  *hold = g_new0 (Hold, 1);
	g_autoptr(LrgMaterial) dark = paint (0.20f, 0.22f, 0.24f, 0.55f, 0.3f);
	g_autoptr(LrgMaterial) deck = paint (0.13f, 0.14f, 0.15f, 0.75f, 0.2f);
	g_autoptr(LrgMaterial) ring = paint (0.42f, 0.27f, 0.03f, 0.5f, 0.1f);
	g_autoptr(LrgMaterial) aft = make_plates (studio->maps);
	const gfloat           at[3] = { 0.0f, 1.6f, 0.0f };
	const gfloat           back[3] = { (gfloat) AFT, 1.5f, 0.0f };
	guint                  i;

	studio->own = hold;
	hold->iron = paint (0.36f, 0.37f, 0.38f, 0.35f, 0.75f);
	hold->dark = paint (0.03f, 0.03f, 0.035f, 0.6f, 0.1f);
	for (i = 0; i < 4; i++)
		hold->paints[i] = make_webbing (studio->maps);
	plan_boards (hold);
	{
		g_autoptr(LrgDestructionMaterial) steel = lrg_destruction_material_new_preset ("metal", NULL);

		g_object_set (steel, "max-deformation", 1.0, NULL);
		hold->wall = lrg_deformable_mesh_new ("aft", steel);
		hold->wall_seen = add_mesh (add_entity (studio, NULL, "Aft", 0.0f, 0.0f, 0.0f), NULL, aft);
	}
	/* a bay of 6 x 3.5 x 6 m, lined with padded panels but for deck and both ends */
	add_box (studio, "Deck", deck, "metal", 0.0f, 6.4f, 0.2f, 6.6f, -2.1f, -0.1f, 0.6f);
	add_box (studio, "Ceiling", dark, "carpet", 0.0f, 6.4f, 0.2f, 6.6f, -2.1f, 3.6f, 0.6f);
	add_box (studio, "Bulkhead", dark, "metal", 0.0f, 0.2f, 3.9f, 6.6f, 1.02f, 1.75f, 0.6f);
	add_box (studio, "Port", dark, "carpet", 0.0f, 6.4f, 3.9f, 0.2f, -2.1f, 1.75f, -2.7f);
	add_box (studio, "Starboard", NULL, "carpet", 0.0f, 6.4f, 3.9f, 0.2f, -2.1f, 1.75f, 3.9f);
	for (i = 0; i < 4; i++)
	{
		/* stops the crate leans on */
		const gfloat up = i < 2 ? 1.0f : -1.0f;
		const gfloat side = i % 2u == 0 ? 1.0f : -1.0f;

		add_box (studio, "Stop", ring, "metal", 0.0f, 0.215f, 0.12f, 0.12f, 0.8125f, 1.75f + 0.4f * up, 0.4f * side);
	}
	for (i = 0; i < 4; i++)
	{
		/* ribs on the wall behind, and marks on the deck: something to see speed by */
		add_mesh (add_entity (studio, NULL, "Rib", 0.2f - 1.5f * (gfloat) i, 1.75f, -2.55f), make_box (0.12f, 3.5f, 0.12f, 1, 0.0f, NULL, NULL), dark);
		add_mesh (add_entity (studio, NULL, "Mark", 0.2f - 1.5f * (gfloat) i, 0.004f, 0.0f), make_box (0.08f, 0.008f, 3.6f, 1, 0.0f, NULL, NULL), ring);
	}
	add_lamp (studio, LRG_LIGHT3D_SPOT, -1.6f, 3.35f, 1.6f, at, 2.4f, 12.0f, TRUE);
	add_lamp (studio, LRG_LIGHT3D_SPOT, -2.6f, 3.35f, 2.0f, back, 1.7f, 12.0f, TRUE);
	add_lamp (studio, LRG_LIGHT3D_POINT, -3.4f, 3.0f, 0.3f, NULL, 1.0f, 7.0f, FALSE);
	add_lamp (studio, LRG_LIGHT3D_POINT, -0.9f, 2.4f, 2.6f, NULL, 0.7f, 6.0f, FALSE);
	fill_hold (studio);
	/* they were drawn tight long ago */
	for (i = 0; i < 180; i++)
		sail (studio, STEP);
	hold->ship = 0.0;
}

/* What the engine does to the deck, as somebody in the bay hears it: noise that gets
 * weaker above 60 Hz, on a plate of 8 mm, a quarter of a second at a time. */
static void
rumble (Studio *studio)
{
	Hold                *hold = studio->own;
	g_autoptr(LrgStuff)  steel = lrg_stuff_find ("mild-steel");
	LrgSoundingPlate     deck;
	const gfloat         at[3] = { 0.9f, 1.0f, 0.0f };
	gfloat               force[RATE / 4u];
	gfloat               ends[RATE / 4u];
	guint                i;

	lrg_sounding_plate_init (&deck, steel, 2.4, 1.7, 0.008);
	deck.damping = 0.08;
	for (i = 0; i < G_N_ELEMENTS (force); i++)
	{
		const gdouble keep = exp (-2.0 * G_PI * 60.0 / RATE);

		hold->rumble[0] = keep * hold->rumble[0] + (chance (hold) - 0.5);
		hold->rumble[1] = keep * hold->rumble[1] + (1.0 - keep) * hold->rumble[0];
		force[i] = (gfloat) (0.03 * hold->burn * hold->rumble[1]);
	}
	/* pieces of force that end where the next begins: the sum of their sounds is the
	 * sound of all */
	for (i = 0; i < G_N_ELEMENTS (force); i++)
		ends[i] = force[i] - (gfloat) hold->rumble[2];
	hold->rumble[2] = force[G_N_ELEMENTS (force) - 1u];
	emit (studio, lrg_sounding_plate_strike (&deck, ends, G_N_ELEMENTS (force), at, lrg_world3d_get_fixed_time (studio->world)));
}

/* A piece of what was the crate: @matrix says where its middle is. */
static void
add_piece (Studio       *studio,
           const gfloat *matrix,
           const gfloat *size,
           gfloat        off,          /* along its first axis */
           gfloat        mass,
           LrgMaterial  *material,
           const gchar  *sounds_like,
           const gfloat *speed)
{
	Hold                             *hold = studio->own;
	g_autoptr(LrgColliderComponent3D) collider = lrg_collider_component3d_new_box (0.5f * size[0], 0.5f * size[1], 0.5f * size[2]);
	g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	g_autoptr(LrgAirSurfaceComponent) surface = lrg_air_surface_component_new (sounds_like);
	LrgEntity3D                      *piece;
	gfloat             m[16];
	gfloat             goes[3];
	guint              k;

	if (hold->n_pieces >= PIECES)
		return;
	memcpy (m, matrix, sizeof m);
	for (k = 0; k < 3; k++)
		m[12 + k] += off * m[k];
	piece = add_entity (studio, NULL, "Piece", m[12], m[13], m[14]);
	lrg_entity3d_set_world_matrix (piece, m);
	add_mesh (piece, make_box (size[0], size[1], size[2], 1, off + 0.37f * m[13], NULL, NULL), material);
	(void) lrg_entity3d_add_component (piece, LRG_COMPONENT (collider));
	/* a finger of wood stops no sound */
	g_object_set (surface, "solid", FALSE, NULL);
	(void) lrg_entity3d_add_component (piece, LRG_COMPONENT (surface));
	g_object_set (body, "mass", mass, "ccd", TRUE, "restitution", 0.15f, "friction", 0.45f, NULL);
	(void) lrg_entity3d_add_component (piece, LRG_COMPONENT (body));
	for (k = 0; k < 3; k++)
		goes[k] = speed[k] + (gfloat) (0.10 * hold->speed * (chance (hold) - 0.5));
	/* set once the level has made its body */
	memcpy (hold->goes[hold->n_pieces], goes, sizeof goes);
	hold->pieces[hold->n_pieces++] = piece;
}

/* What a nail of 60 mm takes with it when it is pulled: its hold gets less as it
 * comes out. */
static gdouble
work_of_nail (const LrgStuff *wood)
{
	g_autoptr(LrgFastening) nail = lrg_fastening_new ("nail");
	g_autoptr(LrgFastened)  one = NULL;
	gdouble                 pull = 0.0;

	lrg_fastening_set_number (nail, "length", 0.06);
	one = lrg_fastened_new (nail, wood, 0.02, wood, 0.10);
	lrg_fastened_get_limits (one, NULL, &pull, NULL, NULL, NULL);
	return 0.5 * pull * 0.04;
}

/* It has come to the wall.  What each board gets there is the wave that goes through
 * it, density times the speed of sound in it times its own speed; that breaks those
 * it is too much for.  No nail of it holds; what those take is a share of nothing.
 * The rest goes into the wall, which yields as a thin plate does. */
static void
burst (Studio       *studio,
       const gfloat *speed)
{
	Hold                *hold = studio->own;
	g_autoptr(LrgStuff)  wood = lrg_stuff_find ("pine");
	g_autoptr(LrgStuff)  steel = lrg_stuff_find ("mild-steel");
	const gdouble        density = lrg_stuff_ask_or (wood, "density", 450.0);
	const gdouble        wave = density * sqrt (lrg_stuff_ask_or (wood, "stiffness", 9e9) / density);
	const gdouble        bears = lrg_stuff_ask_or (wood, "compressive-strength", 36e6);
	const gdouble        yields = lrg_stuff_ask_or (steel, "yield-strength", 250e6);
	gdouble              boards = 0.0;
	gdouble              energy;
	guint                i;
	guint                k;

	hold->burst = TRUE;
	hold->hit = hold->ship;
	hold->speed = sqrt (speed[0] * speed[0] + speed[1] * speed[1] + speed[2] * speed[2]);
	lrg_entity3d_get_world_position (hold->crate, hold->where);
	energy = 0.5 * 2000.0 * hold->speed * hold->speed;
	hold->nails = 4.0 * 42.0 * work_of_nail (wood);
	for (i = 0; i < BOARDS; i++)
	{
		Board         *b = &hold->boards[i];
		const gdouble  mass = density * b->size[0] * b->size[1] * b->size[2];
		const gdouble  strikes = wave * hold->speed;
		/* one board is not like another: a fifth more or less */
		const gdouble  own = bears * (0.75 + 0.5 * chance (hold));
		const gboolean first = i >= 35 && i < 42;       /* between the iron and the wall */
		gfloat         m[16];
		gfloat         size[3] = { b->size[0], b->size[1], b->size[2] };

		lrg_entity3d_get_world_matrix (b->seen, m);
		boards += mass;
		if (first || strikes > own)
		{
			const gfloat at = 0.3f + 0.4f * (gfloat) chance (hold);

			hold->broken++;
			size[0] = at * b->size[0];
			add_piece (studio, m, size, 0.5f * (size[0] - b->size[0]), (gfloat) mass * at, studio->woods[b->shade], "wood", speed);
			size[0] = (1.0f - at) * b->size[0];
			add_piece (studio, m, size, 0.5f * (b->size[0] - size[0]), (gfloat) mass * (1.0f - at), studio->woods[b->shade], "wood", speed);
			if (studio->mixer != NULL && !hold->again)
			{
				/* what it held lets go */
				LrgSoundingPlate  plate;
				gfloat            force[96];
				const gdouble     held = lrg_stuff_ask_or (wood, "tensile-strength", 60e6) * b->size[1] * b->size[2] * b->size[2] / 6.0 / (0.25 * b->size[0]);

				lrg_sounding_plate_init (&plate, wood, b->size[0], b->size[1], b->size[2]);
				for (k = 0; k < 96; k++)
					force[k] = (gfloat) (-held * (1.0 - exp (-(gdouble) k / 4.0)));
				emit (studio, lrg_sounding_plate_strike (&plate, force, 96, m + 12, lrg_world3d_get_fixed_time (studio->world) + 0.02 * chance (hold)));
			}
		}
		else
			add_piece (studio, m, size, 0.0f, (gfloat) mass, studio->woods[b->shade], "wood", speed);
	}
	for (i = 0; i < INGOTS; i++)
	{
		/* what was in it: iron, which comes to the wall through boards that are crushed */
		const gfloat place[3] = { 0.0f, ((gfloat) (i / 2u) - 1.0f) * 0.30f, (i % 2u == 0 ? -0.22f : 0.22f) };
		const gfloat size[3] = { 0.92f, 0.22f, 0.20f };
		gfloat       m[16];

		lrg_entity3d_get_world_matrix (hold->crate, m);
		for (k = 0; k < 3; k++)
			m[12 + k] += place[0] * m[k] + place[1] * m[4 + k] + place[2] * m[8 + k];
		add_piece (studio, m, size, 0.0f, (gfloat) ((2000.0 - boards) / INGOTS), hold->iron, "wood", speed);
	}
	/* Boards crushed across their grain take what their strength there times their
	 * volume is; a plate that is pressed in stretches: E = pi t yield depth2 */
	{
		const gdouble crushed = 0.12 * bears * INGOTS * 0.22 * 0.20 * 0.7 * 0.02;
		const gdouble left = MAX (energy - hold->nails - crushed, 0.0);

		hold->dent = sqrt (left / (G_PI * AFT_THICK * yields));
		g_print ("%.2f s: %.1f m/s, %.0f kJ; nails take %.1f, crushed wood %.1f, the wall gives way by %.0f mm; %u boards break\n", hold->ship, hold->speed, 1e-3 * energy,
		         1e-3 * hold->nails, 1e-3 * crushed, 1e3 * hold->dent, hold->broken);
	}
	lrg_world3d_remove_entity (studio->world, hold->crate);
	hold->crate = NULL;
	/* the wall that is met is hollow there from now on */
	{
		const gfloat y = hold->where[1];
		const gfloat z = hold->where[2];
		const gfloat r = 0.62f;
		const gfloat deep = (gfloat) (0.75 * hold->dent);
		const gfloat x = (gfloat) AFT - 0.2f;

		lrg_world3d_remove_entity (studio->world, hold->wall_bodies[0]);
		hold->wall_bodies[0] = add_box (studio, "Aft wall", NULL, "metal", 0.0f, 0.4f, 4.0f, 4.0f, x, 1.75f, z + r + 2.0f);
		hold->wall_bodies[1] = add_box (studio, "Aft wall", NULL, "metal", 0.0f, 0.4f, 4.0f, 4.0f, x, 1.75f, z - r - 2.0f);
		hold->wall_bodies[2] = add_box (studio, "Aft wall", NULL, "metal", 0.0f, 0.4f, 2.0f, 2.0f * r, x, y + r + 1.0f, z);
		hold->wall_bodies[3] = add_box (studio, "Aft wall", NULL, "metal", 0.0f, 0.4f, 2.0f, 2.0f * r, x, y - r - 1.0f, z);
		hold->wall_bodies[4] = add_box (studio, "Aft wall", NULL, "metal", 0.0f, 0.4f, 2.0f * r, 2.0f * r, x - deep, y, z);
	}
	if (studio->mixer != NULL && !hold->again)
	{
		/* Two tonnes push for as long as the wall gives way.  A plate bears 4 pi times
		 * its plastic moment, yield t2 / 4, on one place; what is more bends it and
		 * does not ring it. */
		const gdouble     lasts = 2.0 * hold->dent / MAX (hold->speed, 0.1);
		const gdouble     push = MIN (2000.0 * hold->speed / lasts * 0.5 * G_PI, G_PI * yields * AFT_THICK * AFT_THICK);
		const guint       n = (guint) CLAMP (lasts * RATE, 16.0, 0.2 * RATE);
		g_autofree gfloat *force = g_new (gfloat, n);
		LrgSoundingPlate  plate;
		const gfloat      at[3] = { (gfloat) AFT, hold->where[1], hold->where[2] };

		for (i = 0; i < n; i++)
			force[i] = (gfloat) (push * MIN (3.0 * sin (G_PI * i / n), 1.0));
		lrg_sounding_plate_init (&plate, steel, 6.4, 3.5, AFT_THICK);
		plate.damping = 0.10;
		plate.at_x = 0.42;
		plate.at_y = 0.47;
		emit (studio, lrg_sounding_plate_strike (&plate, force, n, at, lrg_world3d_get_fixed_time (studio->world)));
	}
}

/* The ship goes on by so much; what is loose in it weighs as much as it burns. */
static void
sail (Studio *studio,
      gdouble seconds)
{
	Hold             *hold = studio->own;
	LrgDynamicsWorld *physics = lrg_world3d_ensure_physics (studio->world);
	gfloat            gravity[3] = { 0.0f, 0.0f, 0.0f };
	guint             parts = 1;
	guint             i;

	hold->burn = 3.0 * CLAMP ((hold->ship - BURNS) / (FULL - BURNS), 0.0, 1.0);
	if (hold->burst)
		hold->burn *= CLAMP (1.0 - (hold->ship - hold->hit - 2.2) / 0.8, 0.0, 1.0);
	gravity[0] = (gfloat) (-9.80665 * hold->burn);
	(void) lrg_dynamics_world_set_gravity (physics, gravity, NULL);
	for (i = 0; i < 4; i++)
		g_object_set (hold->straps[i], "shaking", (gfloat) (20.0 * hold->burn), NULL);
	if (!hold->burst)
	{
		LrgComponent *body = lrg_entity3d_get_component (hold->crate, LRG_TYPE_RIGID_BODY_COMPONENT);
		const guint   id = lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body));
		gfloat        speed[3];

		if (id != LRG_PHYSICS_NO_BODY)
		{
			(void) lrg_dynamics_world_wake_body (physics, id, NULL);
			if (hold->snapped == 4 && lrg_dynamics_world_get_linear_velocity (physics, id, speed, NULL))
			{
				gfloat low = G_MAXFLOAT;

				for (i = 0; i < 8; i++)
				{
					const gfloat corner[3] = { i & 1u ? 0.7f : -0.7f, i & 2u ? 0.6f : -0.6f, i & 4u ? 0.6f : -0.6f };
					gfloat       at[3];

					lrg_entity3d_transform_point (hold->crate, corner, at);
					low = MIN (low, at[0]);
				}
				if (low + speed[0] * (gfloat) seconds < (gfloat) AFT + 0.01f)
					burst (studio, speed);
			}
		}
	}
	else if (hold->ship < hold->hit + 1.0)
		parts = 1u + (guint) (seconds / 0.005);
	if (hold->burst && !hold->off)
	{
		hold->off = TRUE;
		for (i = 0; i < hold->n_pieces; i++)
			lrg_rigid_body_component_set_linear_velocity (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (hold->pieces[i], LRG_TYPE_RIGID_BODY_COMPONENT)), hold->goes[i]);
	}
	if (studio->contacts != NULL && !hold->again)
		/* while the wall gives way it is the push of all of them that is heard, not
		 * six blows on something hard */
		listen_to_contacts (studio, !hold->burst || hold->ship > hold->hit + 2.0 * hold->dent / MAX (hold->speed, 0.1) + 0.03);
	lrg_world3d_set_fixed_step (studio->world, (gfloat) (seconds / parts));
	for (i = 0; i < parts; i++)
		lrg_world3d_step (studio->world, (gfloat) (seconds / parts));
	hold->ship += seconds;
	if (hold->burst && hold->ship < hold->hit + 0.3)
	{
		/* what stops the crate gives way, and does so more and more slowly */
		const gdouble part = CLAMP ((hold->ship - hold->hit) / (2.0 * hold->dent / MAX (hold->speed, 0.1)), 0.0, 1.0);
		const gdouble point[3] = { AFT, hold->where[1], hold->where[2] };
		const gdouble way[3] = { -1.0, 0.0, 0.0 };
		const gdouble now = lrg_deformable_mesh_get_max_displacement (hold->wall);
		const gdouble goal = hold->dent * part * (2.0 - part);

		if (goal > now + 1e-4)
		{
			(void) lrg_deformable_mesh_dent (hold->wall, point, way, 1.5, goal - now);
			draw_wall (hold);
		}
	}
	lay_fittings (hold);
}

static void
begin_again (Studio *studio,
             guint   which)
{
	Hold *hold = studio->own;

	/* the same once more: another crate in the same place; up to there nobody has to
	 * look */
	hold->again = which;
	if (studio->contacts != NULL)
		listen_to_contacts (studio, FALSE);
	fill_hold (studio);
	if (which == 1)
		while (hold->snapped == 0 && hold->ship < hold->when[0] - 0.006)
			sail (studio, STEP);
	else
	{
		const gdouble hit = hold->hit;

		while (!hold->burst && hold->ship < hit - 0.030)
			sail (studio, STEP);
	}
}

static void
step_straps (Studio *studio)
{
	Hold *hold = studio->own;

	if (hold->again < 1 && studio->time >= SLOW_FROM)
		begin_again (studio, 1);
	if (hold->again < 2 && studio->time >= WALL_FROM)
		begin_again (studio, 2);
	hold->seconds = STEP;
	if (hold->again == 1)
		hold->seconds = STEP / (hold->snapped > 0 && hold->ship > hold->when[0] + 0.030 ? SLOWER : SLOWEST);
	else if (hold->again == 2)
		hold->seconds = STEP / SLOWER;
	sail (studio, hold->seconds);
	if (!hold->again && hold->burn > 0.0 && studio->mixer != NULL && hold->pictures++ % 15u == 0)
		rumble (studio);
}

static void
look_straps (Studio *studio,
             gfloat *eye,
             gfloat *target,
             gfloat *fov)
{
	Hold         *hold = studio->own;
	const gdouble t = studio->time;
	const gfloat  near = (gfloat) CLAMP ((t - 1.0) / 6.0, 0.0, 1.0);
	const gfloat  slow = near * near * (3.0f - 2.0f * near);

	if (hold->again == 1)
	{
		eye[0] = -0.75f;
		eye[1] = 2.95f;
		eye[2] = 2.45f;
		target[0] = 0.10f;
		target[1] = 2.25f;
		target[2] = 0.75f;
		*fov = 62.0f;
		return;
	}
	if (hold->again == 2)
	{
		eye[0] = -2.3f;
		eye[1] = 2.35f;
		eye[2] = 2.7f;
		target[0] = -4.35f;
		target[1] = 1.65f;
		target[2] = 0.05f;
		*fov = 58.0f;
		return;
	}
	eye[0] = -1.75f + 0.55f * slow;
	eye[1] = 2.72f - 0.1f * slow;
	eye[2] = 2.5f;
	target[0] = 0.12f;
	target[1] = 1.78f;
	target[2] = 0.42f;
	/* the camera looks after it */
	if (hold->snapped == 4)
	{
		const gfloat after = (gfloat) CLAMP ((hold->ship - hold->when[3]) / 0.45, 0.0, 1.0);
		const gfloat s = after * after * (3.0f - 2.0f * after);

		target[0] += s * ((gfloat) AFT + 0.35f - target[0]);
		target[1] += s * (1.55f - target[1]);
		target[2] += s * (0.15f - target[2]);
	}
	*fov = 60.0f;
}

static void
write_straps (Studio *studio)
{
	Hold *hold = studio->own;
	guint i;

	draw_ground (studio, 50.0f, 46.0f, 1820.0f, hold->again || hold->burst ? 134.0f : 88.0f);
	if (hold->again < 2 && !hold->burst)
		draw_ground (studio, 50.0f, 852.0f, 1150.0f, 200.0f);
	if (hold->again)
	{
		write_line (studio, TRUE, 80.0f, 64.0f, white, "Once more, %.0f times slower", STEP / hold->seconds);
		if (hold->again == 1 && hold->snapped > 0)
			write_line (studio, FALSE, 80.0f, 132.0f, grey, "%.0f ms after the first gave way", 1e3 * (hold->ship - hold->when[0]));
		if (hold->again == 2 && hold->burst)
			write_line (studio, FALSE, 80.0f, 132.0f, grey, "%.0f ms after it came to the wall", 1e3 * (hold->ship - hold->hit));
	}
	else if (hold->burst)
	{
		write_line (studio, TRUE, 80.0f, 64.0f, white, "Two tonnes at %.0f km/h", 3.6 * hold->speed);
		write_line (studio, FALSE, 80.0f, 132.0f, grey, "%.0f kJ: %u boards break, no nail holds, 10 mm of steel are dented by %.0f cm", 1.0 * hold->speed * hold->speed, hold->broken, 100.0 * hold->dent);
	}
	else if (hold->snapped == 0)
		write_text (studio, TRUE, 80.0f, 64.0f, white, hold->burn <= 0.0 ? "Two tonnes on four straps, weightless.  One is frayed" : "The engine burns: the crate gets heavy");
	else
		write_line (studio, TRUE, 80.0f, 64.0f, white, hold->snapped == 4 ? "The rest followed within %.2f s" : "It snaps", hold->when[3] - hold->when[0]);
	write_line (studio, FALSE, 1700.0f, 74.0f, hold->burn > 0.0 ? amber : grey, "%.1f g", hold->burn);
	for (i = 0; i < 4 && hold->again < 2 && !hold->burst; i++)
	{
		static const gchar *const names[] = { "near, above (frayed)", "far, above", "near, below", "far, below" };
		LrgStrap                 *strap = lrg_strap_component_get_strap (hold->straps[i]);
		const gfloat              y = 868.0f + 44.0f * (gfloat) i;
		gdouble                   tension;
		gdouble                   strength;

		if (strap == NULL)
			continue;
		tension = lrg_strap_get_tension (strap);
		strength = lrg_strap_get_strength (strap);
		if (lrg_strap_get_snapped (strap, NULL))
			write_line (studio, FALSE, 80.0f, y, red, "%s: snapped", names[i]);
		else
		{
			write_line (studio, FALSE, 80.0f, y, white, "%s", names[i]);
			draw_bar (studio, 400.0f, y + 6.0f, 360.0f, 20.0f, tension / strength, tension > 0.85 * strength ? red : amber);
			write_line (studio, FALSE, 780.0f, y, white, "%4.1f of %4.1f kN, hums at %.0f Hz", 1e-3 * tension, 1e-3 * strength, lrg_strap_get_note (strap, 1));
		}
	}
	write_line (studio, FALSE, 1370.0f, 1000.0f, grey, hold->again ? "Without sound" : "%.0f dB is full volume, from 80 Hz", studio->scene->loud);
}

static void
close_straps (Studio *studio)
{
	Hold *hold = studio->own;
	guint i;

	for (i = 0; i < 4; i++)
		g_clear_object (&hold->paints[i]);
	g_clear_object (&hold->iron);
	g_clear_object (&hold->dark);
	g_clear_object (&hold->wall);
	g_free (hold);
}

/* ==========================================================================
 * Nailed, screwed, glued
 * ========================================================================== */

#define SPAN   2.4
#define WIDTH  0.145
#define THICK  0.028
#define OVER   0.12            /* m a plank sticks out over its supports */
#define HEIGHT 0.95            /* of the supports */
#define PLANKS 3u

typedef struct
{
	LrgJoinedBeam            *beam;
	LrgEntity3D              *entity;
	LrgMeshRendererComponent *planks[PLANKS];
	LrgMeshRendererComponent *heads;
	LrgEntity3D              *press;
	gdouble                   most;          /* kg it bore */
	gdouble                   sag;           /* m of its middle, then */
	gdouble                   fell;          /* s since it came down; below 0: it stands */
	gdouble                   drop;          /* m its middle hangs below the supports */
	gdouble                   speed;
	guint                     broken;
	guint                     drawn;
	guint                     plank;         /* that is being bent */
	gdouble                   at;            /* 0 to 1, where it broke */
	gfloat                    z;
} Stack;

typedef struct
{
	Stack   stacks[3];
	gdouble load;                  /* N of each press */
} Shop;

/* How far down a plank is at x, from its middle; the beam does not know what sticks
 * out, so that goes on straight. */
static gdouble
hangs (const Stack *stack,
       gdouble      x,
       gdouble     *slope)
{
	const gdouble s = x / SPAN + 0.5;
	const gdouble in = CLAMP (s, 0.0, 1.0);
	const gdouble d = 0.002;
	gdouble       w;

	if (stack->fell >= 0.0)
	{
		/* two halves that turn on their supports */
		const gdouble left = stack->at * SPAN;
		const gdouble right = SPAN - left;
		const gdouble from = s < stack->at ? left : right;
		const gdouble away = s < stack->at ? s * SPAN : (1.0 - s) * SPAN;
		const gdouble steep = stack->drop / from;

		*slope = s < stack->at ? steep : -steep;
		return away * steep;
	}
	w = lrg_joined_beam_get_deflection (stack->beam, in);
	*slope = (lrg_joined_beam_get_deflection (stack->beam, MIN (in + d, 1.0)) - lrg_joined_beam_get_deflection (stack->beam, MAX (in - d, 0.0))) /
	         ((MIN (in + d, 1.0) - MAX (in - d, 0.0)) * SPAN);
	return w + (s - in) * SPAN * *slope;
}

static void
bend_plank (gfloat  *p,
            gfloat  *normal,
            gpointer data)
{
	const Stack  *stack = data;
	const gdouble x = p[0];
	const gdouble s = CLAMP (x / SPAN + 0.5, 0.0, 1.0);
	gdouble       slope;
	gdouble       w = hangs (stack, x, &slope);
	const gdouble turn = atan (slope);
	const gdouble shift = stack->fell >= 0.0 ? 0.0 : lrg_joined_beam_get_shift (stack->beam, stack->plank, s);
	/* planks that have no friction with each other lie on each other: heights are
	 * across the line of the stack */
	const gdouble up = (stack->plank + 0.5) * THICK + p[1];

	/* two halves meet with their upper edges, and gape below */
	p[0] = (gfloat) (x + shift + (up - (stack->fell >= 0.0 ? PLANKS * THICK : 0.0)) * sin (turn));
	p[1] = (gfloat) (up * cos (turn) - w + (stack->fell >= 0.0 ? PLANKS * THICK * fabs (sin (turn) * tan (turn)) : 0.0));
	{
		const gfloat nx = normal[0];
		const gfloat ny = normal[1];

		normal[0] = (gfloat) (nx * cos (turn) + ny * sin (turn));
		normal[1] = (gfloat) (ny * cos (turn) - nx * sin (turn));
	}
}

/* One half of a broken plank, with an end of long splinters. */
static void
add_half (LrgMeshData *mesh,
          GArray      *uvs,
          Stack       *stack,
          guint        plank,
          gboolean     right)
{
	const guint  across = 14u;
	const guint  along = 20u;
	const gfloat from = right ? 0.5f * (gfloat) SPAN + (gfloat) OVER : -0.5f * (gfloat) SPAN - (gfloat) OVER;
	guint        face;
	guint        i;
	guint        j;

	stack->plank = plank;
	for (face = 0; face < 2; face++)
	{
		for (j = 0; j <= across; j++)
		{
			const gfloat z = ((gfloat) j / (gfloat) across - 0.5f) * (gfloat) WIDTH;
			/* the lower side tears with long splinters, the upper one is crushed short */
			const gfloat noise = sinf (12.9f * (gfloat) j + 37.0f * (gfloat) plank + 7.0f * stack->z) * 43758.5f;
			const gfloat tooth = (noise - floorf (noise)) * (face == 0 ? 0.17f : 0.05f) * (right ? 1.0f : -1.0f);
			const gfloat to = ((gfloat) stack->at - 0.5f) * (gfloat) SPAN + (gfloat) (plank * 0.05 - 0.05) - tooth * (j % 2u == 0 ? 0.5f : -0.6f);

			for (i = 0; i <= along; i++)
			{
				gfloat p[3] = { from + (to - from) * (gfloat) i / (gfloat) along, face == 0 ? -0.5f * (gfloat) THICK : 0.5f * (gfloat) THICK, z };
				gfloat n[3] = { 0.0f, 1.0f, 0.0f };
				gfloat uv[2];
				guint  vertex;

				uv[0] = z / 0.75f + 0.33f * (gfloat) plank + stack->z;
				uv[1] = p[0] / 1.5f + 0.4f * (gfloat) plank;
				bend_plank (p, n, stack);
				vertex = lrg_mesh_data_add_vertex (mesh, p[0], p[1], p[2] + stack->z);
				g_array_append_vals (uvs, uv, 2);
				if (i > 0 && j > 0)
				{
					const guint a = vertex - along - 2u;

					if ((face == 1) == !right)
						lrg_mesh_data_add_quad (mesh, a, vertex - 1u, vertex, a + 1u);
					else
						lrg_mesh_data_add_quad (mesh, a, a + 1u, vertex, vertex - 1u);
				}
			}
		}
	}
	/* its two edges, and the end that was sawn */
	for (j = 0; j < 3; j++)
	{
		const guint n = j < 2 ? along : 1u;

		for (i = 0; i <= n; i++)
		{
			guint k;

			for (k = 0; k < 2; k++)
			{
				const gfloat x = j < 2 ? from + (((gfloat) stack->at - 0.5f) * (gfloat) SPAN + (gfloat) (plank * 0.05 - 0.05) - from) * (gfloat) i / (gfloat) n : from;
				const gfloat z = j < 2 ? ((gfloat) j - 0.5f) * (gfloat) WIDTH : ((gfloat) i - 0.5f) * (gfloat) WIDTH;
				gfloat       p[3] = { x, ((gfloat) k - 0.5f) * (gfloat) THICK, z };
				gfloat       n3[3] = { 0.0f, 0.0f, j == 0 ? -1.0f : 1.0f };
				gfloat       uv[2];
				guint        vertex;
				gboolean     turn;

				uv[0] = p[1] / 0.75f + 0.33f * (gfloat) plank + 0.17f + (j == 2 ? z / 0.75f : 0.0f);
				uv[1] = j < 2 ? x / 1.5f : z / 0.75f;
				bend_plank (p, n3, stack);
				vertex = lrg_mesh_data_add_vertex (mesh, p[0], p[1], p[2] + stack->z);
				g_array_append_vals (uvs, uv, 2);
				if (i == 0 || k == 0)
					continue;
				turn = j < 2 ? (j == 1) != right : !right;
				if (turn)
					lrg_mesh_data_add_quad (mesh, vertex - 3u, vertex - 1u, vertex, vertex - 2u);
				else
					lrg_mesh_data_add_quad (mesh, vertex - 3u, vertex - 2u, vertex, vertex - 1u);
			}
		}
	}
}

static void
draw_stack (Studio *studio,
            Stack  *stack)
{
	guint i;

	(void) studio;
	for (i = 0; i < PLANKS; i++)
	{
		LrgMeshData *mesh;

		stack->plank = i;
		if (lrg_joined_beam_plank_is_broken (stack->beam, i))
		{
			g_autoptr(GArray) uvs = g_array_new (FALSE, FALSE, sizeof (gfloat));
			const gfloat      z = stack->z;

			mesh = lrg_mesh_data_new ();
			stack->z = 0.0f;
			add_half (mesh, uvs, stack, i, FALSE);
			add_half (mesh, uvs, stack, i, TRUE);
			stack->z = z;
			(void) lrg_mesh_data_set_uvs (mesh, (const gfloat *) (gpointer) uvs->data, uvs->len);
			lrg_mesh_data_compute_normals (mesh, 40.0f);
		}
		else
			mesh = make_box ((gfloat) (SPAN + 2.0 * OVER), (gfloat) THICK, (gfloat) WIDTH, 48, 0.33f * (gfloat) i + stack->z, bend_plank, stack);
		lrg_mesh_renderer_component_set_mesh_data (stack->planks[i], mesh);
		lrg_mesh_data_free (mesh);
	}
	if (stack->heads != NULL)
	{
		/* the heads of its nails or screws, where they are now */
		LrgMeshData *mesh = lrg_mesh_data_new ();
		guint        column;
		guint        row;

		stack->plank = PLANKS - 1u;
		for (column = 0; column < 12; column++)
			for (row = 0; row < 2; row++)
			{
				gdouble at;
				guint   middle;

				(void) lrg_joined_beam_get_fastened (stack->beam, PLANKS - 2u, column, &at, NULL, NULL);
				middle = 0;
				for (i = 0; i <= 10; i++)
				{
					const gfloat turn = 2.0f * (gfloat) G_PI * (gfloat) i / 10.0f;
					gfloat       p[3] = { (gfloat) ((at - 0.5) * SPAN) + (i == 0 ? 0.0f : 0.0055f * cosf (turn)), 0.5f * (gfloat) THICK + 0.0015f,
						                  (row == 0 ? -0.04f : 0.04f) + (i == 0 ? 0.0f : 0.0055f * sinf (turn)) };
					gfloat       n[3] = { 0.0f, 1.0f, 0.0f };
					guint        vertex;

					bend_plank (p, n, stack);
					vertex = lrg_mesh_data_add_vertex (mesh, p[0], p[1], p[2]);
					if (i == 0)
						middle = vertex;
					else if (i > 1)
						lrg_mesh_data_add_triangle (mesh, middle, vertex, vertex - 1u);
				}
				lrg_mesh_data_add_triangle (mesh, middle, middle + 1u, middle + 10u);
			}
		lrg_mesh_data_compute_normals (mesh, 40.0f);
		lrg_mesh_renderer_component_set_mesh_data (stack->heads, mesh);
		lrg_mesh_data_free (mesh);
	}
}

static void
open_planks (Studio *studio)
{
	static const gchar *const laws[] = { "nail", "screw", "glue" };
	Shop                     *shop = g_new0 (Shop, 1);
	g_autoptr(LrgStuff)       wood = lrg_stuff_find ("pine");
	g_autoptr(LrgMaterial)    wall = paint (0.33f, 0.34f, 0.33f, 0.95f, 0.0f);
	g_autoptr(LrgMaterial)    frame = paint (0.05f, 0.11f, 0.17f, 0.5f, 0.2f);
	g_autoptr(LrgMaterial)    rod = paint (0.42f, 0.43f, 0.45f, 0.35f, 0.4f);
	g_autoptr(LrgMaterial)    blocks = paint (0.27f, 0.26f, 0.25f, 0.95f, 0.0f);
	g_autoptr(LrgMaterial)    ground = paint (0.20f, 0.20f, 0.20f, 0.85f, 0.0f);
	g_autoptr(LrgMaterial)    zinc = paint (0.10f, 0.10f, 0.11f, 0.45f, 0.3f);
	const gfloat              at[3] = { 0.0f, 0.8f, 0.0f };
	guint                     i;
	guint                     j;

	studio->own = shop;
	add_box (studio, "Floor", ground, "concrete", 0.0f, 7.0f, 0.2f, 6.0f, 0.0f, -0.1f, 0.0f);
	add_box (studio, "Wall", wall, "concrete", 0.0f, 7.0f, 3.4f, 0.2f, 0.0f, 1.6f, -2.6f);
	add_box (studio, "Left", wall, "concrete", 0.0f, 0.2f, 3.4f, 6.0f, -3.4f, 1.6f, 0.0f);
	add_box (studio, "Right", wall, "concrete", 0.0f, 0.2f, 3.4f, 6.0f, 3.4f, 1.6f, 0.0f);
	add_box (studio, "Front", NULL, "concrete", 0.0f, 7.0f, 3.4f, 0.2f, 0.0f, 1.6f, 3.1f);
	add_box (studio, "Ceiling", NULL, "plaster", 0.0f, 7.0f, 0.2f, 6.0f, 0.0f, 3.4f, 0.0f);
	/* the girder the presses hang from, from wall to wall */
	add_mesh (add_entity (studio, NULL, "Girder", 0.0f, 2.62f, 0.0f), make_box (0.22f, 0.26f, 5.0f, 1, 0.0f, NULL, NULL), frame);
	for (j = 0; j < 2; j++)
	{
		/* supports: a steel bar on a wall of blocks */
		const gfloat x = (j == 0 ? -0.5f : 0.5f) * (gfloat) SPAN;

		add_mesh (add_entity (studio, NULL, "Support", x, 0.5f * (gfloat) HEIGHT - 0.05f, 0.0f), make_box (0.12f, (gfloat) HEIGHT - 0.10f, 3.0f, 1, 0.3f, NULL, NULL), blocks);
		add_mesh (add_entity (studio, NULL, "Edge", x, (gfloat) HEIGHT - 0.05f, 0.0f), make_box (0.03f, 0.10f, 3.0f, 1, 0.0f, NULL, NULL), rod);
	}
	for (i = 0; i < 3; i++)
	{
		Stack                  *stack = &shop->stacks[i];
		g_autoptr(LrgFastening) fastening = lrg_fastening_new (laws[i]);

		stack->z = 1.0f - 1.0f * (gfloat) i;
		stack->fell = -1.0;
		stack->beam = lrg_joined_beam_new (SPAN, WIDTH);
		for (j = 0; j < PLANKS; j++)
			lrg_joined_beam_add_plank (stack->beam, wood, THICK);
		if (i < 2)
			lrg_fastening_set_number (fastening, "length", 0.08);
		lrg_joined_beam_set_fastening (stack->beam, fastening, i < 2 ? 12 : 48, i < 2 ? 2 : 1);
		stack->entity = add_entity (studio, NULL, laws[i], 0.0f, (gfloat) HEIGHT, stack->z);
		for (j = 0; j < PLANKS; j++)
			stack->planks[j] = add_mesh (add_entity (studio, stack->entity, "Plank", 0.0f, 0.0f, 0.0f), NULL, studio->woods[j == 1 ? 1 : 0]);
		if (i < 2)
			stack->heads = add_mesh (add_entity (studio, stack->entity, "Heads", 0.0f, 0.0f, 0.0f), NULL, zinc);
		stack->press = add_entity (studio, NULL, "Press", 0.0f, (gfloat) (HEIGHT + PLANKS * THICK), stack->z);
		add_mesh (add_entity (studio, stack->press, "Shoe", 0.0f, 0.03f, 0.0f), make_box (0.10f, 0.06f, 0.18f, 1, 0.0f, NULL, NULL), frame);
		add_mesh (add_entity (studio, stack->press, "Rod", 0.0f, 0.86f, 0.0f), make_box (0.05f, 1.6f, 0.05f, 1, 0.0f, NULL, NULL), rod);
		add_mesh (add_entity (studio, NULL, "Cylinder", 0.0f, 2.12f, stack->z), make_box (0.13f, 0.76f, 0.13f, 1, 0.0f, NULL, NULL), frame);
		draw_stack (studio, stack);
	}
	add_lamp (studio, LRG_LIGHT3D_SPOT, 1.7f, 3.2f, 2.3f, at, 4.6f, 12.0f, TRUE);
	add_lamp (studio, LRG_LIGHT3D_POINT, -2.4f, 2.7f, 1.8f, NULL, 0.9f, 9.0f, FALSE);
	add_lamp (studio, LRG_LIGHT3D_POINT, 1.2f, 2.3f, 2.4f, NULL, 0.8f, 7.0f, FALSE);
}

static void
step_planks (Studio *studio)
{
	Shop *shop = studio->own;
	guint i;

	/* forty-five kilos a second more on each */
	shop->load = 9.80665 * 45.0 * MAX (studio->time - 3.0, 0.0);
	for (i = 0; i < 3; i++)
	{
		Stack       *stack = &shop->stacks[i];
		const gfloat place[3] = { 0.0f, (gfloat) HEIGHT, stack->z };
		gfloat       at[3];

		if (stack->fell < 0.0)
		{
			gdouble broke;

			lrg_joined_beam_set_load (stack->beam, shop->load, 0.5, 0.10, 0.0);
			(void) lrg_joined_beam_step (stack->beam, STEP);
			stack->broken = lrg_joined_beam_get_broken (stack->beam, &broke);
			if (stack->broken < PLANKS)
			{
				stack->most = shop->load / 9.80665;
				stack->sag = lrg_joined_beam_get_deflection (stack->beam, 0.5);
			}
			else
			{
				stack->fell = 0.0;
				stack->at = broke;
				stack->drop = stack->sag;
				/* what it had stored throws it down */
				stack->speed = 1.0;
				g_print ("%s: down at %.0f kg, bent by %.0f mm\n", lrg_entity3d_get_name (stack->entity), stack->most, 1e3 * stack->sag);
			}
			if (stack->broken > 0 && stack->at <= 0.0)
				stack->at = broke;
		}
		else if (stack->drop < 0.9)
		{
			/* a bar that turns on its end falls with 3/2 g at the other */
			stack->fell += STEP;
			stack->speed += 1.5 * 9.80665 * STEP;
			stack->drop += stack->speed * STEP;
			if (stack->drop >= 0.9)
			{
				LrgImpact               blow;
				g_autofree gfloat      *samples = NULL;
				guint                   n;

				stack->drop = 0.9;
				/* its ends hit the floor */
				lrg_impact_init (&blow, LRG_IMPACT_BODY_BLOCK, LRG_IMPACT_MATERIAL_WOOD, LRG_IMPACT_MATERIAL_CONCRETE);
				blow.mass = 420.0 * SPAN * WIDTH * THICK * PLANKS / 3.0;
				blow.size = 0.14;
				blow.speed = stack->speed;
				samples = lrg_impact_synthesize (&blow, &n);
				emit (studio, lrg_air_pulse_new (LRG_AIR_PULSE_CONTACT, samples, n, place, lrg_world3d_get_fixed_time (studio->world)));
			}
		}
		/* ten times a second is enough for creaking; what breaks is heard at once */
		if (stack->fell == 0.0 || (guint) (studio->time * 60.0 + 0.5) % 6u == i)
			emit (studio, lrg_joined_beam_make_sound (stack->beam, place, lrg_world3d_get_fixed_time (studio->world)));
		if (stack->drawn != 2u)
			draw_stack (studio, stack);
		if (stack->fell >= 0.0 && stack->drop >= 0.9)
			stack->drawn = 2u;
		at[0] = 0.0f;
		/* the press stops where the beam gave way */
		at[1] = (gfloat) (HEIGHT + PLANKS * THICK - stack->sag);
		at[2] = stack->z;
		lrg_entity3d_set_position (stack->press, at);
	}
	lrg_world3d_step (studio->world, (gfloat) STEP);
}

static void
look_planks (Studio *studio,
             gfloat *eye,
             gfloat *target,
             gfloat *fov)
{
	const gfloat s = (gfloat) CLAMP (studio->time / studio->scene->length, 0.0, 1.0);

	eye[0] = 1.95f - 0.75f * s;
	eye[1] = 1.45f + 0.38f * s;
	eye[2] = 2.28f;
	target[0] = 0.20f - 0.12f * s;
	target[1] = 0.84f - 0.14f * s;
	target[2] = 0.30f;
	*fov = 56.0f;
}

static void
write_planks (Studio *studio)
{
	static const gchar *const names[] = { "nailed", "screwed", "glued" };
	Shop                     *shop = studio->own;
	const gdouble             kilos = shop->load / 9.80665;
	guint                     down = 0;
	guint                     i;

	for (i = 0; i < 3; i++)
		down += shop->stacks[i].fell >= 0.0;
	draw_ground (studio, 50.0f, 46.0f, 1820.0f, 88.0f);
	draw_ground (studio, 50.0f, 884.0f, 1080.0f, 148.0f);
	write_text (studio, TRUE, 80.0f, 64.0f, white, studio->time < 3.0 ? "Three planks each: nailed, screwed, glued" :
	            down == 0 ? "The same load on all three: nails and screws give" : down == 1 ? "Nailed it is down" : down == 2 ? "Glued, the three are one" : "Until they are not");
	if (down < 3 && studio->time >= 3.0)
		write_line (studio, TRUE, 1560.0f, 64.0f, amber, "%.0f kg", kilos);
	for (i = 0; i < 3; i++)
	{
		const Stack *stack = &shop->stacks[i];
		const gfloat y = 900.0f + 44.0f * (gfloat) i;
		gdouble      slides = 0.0;

		if (stack->fell >= 0.0)
		{
			write_line (studio, FALSE, 80.0f, y, red, "%s: broke at %.0f kg, bent by %.0f mm", names[i], stack->most, 1e3 * stack->sag);
			continue;
		}
		slides = fabs (lrg_joined_beam_get_shift (stack->beam, PLANKS - 1u, 0.0) - lrg_joined_beam_get_shift (stack->beam, 0, 0.0) +
		               2.0 * THICK * (lrg_joined_beam_get_deflection (stack->beam, 0.002) / (0.002 * SPAN)));
		write_line (studio, FALSE, 80.0f, y, white, "%s: bent by %.0f mm, planks slid by %.1f mm, %.0f %% of its strength", names[i], 1e3 * stack->sag, 1e3 * slides,
		            100.0 * fabs (lrg_joined_beam_get_stress (stack->beam, 0, 0.5)));
	}
	write_line (studio, FALSE, 1330.0f, 1000.0f, grey, "%.0f dB is full volume", studio->scene->loud);
}

static void
close_planks (Studio *studio)
{
	Shop *shop = studio->own;
	guint i;

	for (i = 0; i < 3; i++)
		g_clear_object (&shop->stacks[i].beam);
	g_free (shop);
}

/* ==========================================================================
 * A blade
 * ========================================================================== */

#define BLADE_LONG  0.30
#define BLADE_WIDE  0.030
#define BLADE_THICK 0.003
#define BLOCK       0.17               /* m of the round block they are bent over */
#define JOINTS      40u

typedef enum { HEAT, QUENCH, TEMPER, BEND } Part;

typedef struct
{
	LrgChanging              *steel;
	LrgEntity3D              *entity;
	LrgMeshRendererComponent *seen;
	LrgMaterial              *bright;
	LrgSection               *strips[JOINTS];
	gdouble                   curve[JOINTS];         /* 1/m */
	gint                      snapped;               /* joint, -1: whole */
	gdouble                   since;                 /* s since it snapped */
	gfloat                    x;
	gfloat                    out[3];                /* where the piece that flew off is */
	gfloat                    fly[3];
	gfloat                    spin;
	gfloat                    angle;
} Blade;

#define PUFFS 60u
#define OIL   -0.140f                  /* m: its surface */

typedef struct
{
	LrgEntity3D *entity;
	LrgMaterial *look;
	gfloat       at[3];
	gfloat       goes[3];
	gfloat       turn;
	gfloat       age;
	gboolean     lives;
} Puff;

typedef struct
{
	Blade              blades[3];            /* cooled in air, quenched, quenched and tempered */
	gdouble            in_part;              /* s since it began */
	Part               part;
	gdouble            faster;               /* how much faster than it is time goes */
	LrgLightComponent *fire;
	LrgLightComponent *glow;
	LrgEntity3D       *bench;                /* what belongs to the last part */
	LrgEntity3D       *forge;
	LrgEntity3D       *plate;
	LrgMaterial       *embers[3];
	LrgLightComponent *lamps[2];
	gdouble            front;                /* 0 to 1: how much of them is bent */
	LrgEntity3D       *tongs;
	LrgLiquidSound    *hiss;
	LrgMeshRendererComponent *foam;
	Puff               puffs[PUFFS];
	guint              next_puff;
	gdouble            smokes;               /* puffs that are due */
	gdouble            boils;                /* m3/s of vapour */
	guint64            random;
	gdouble            noise[2];
	gdouble            slipped;              /* m the plate has moved on its feet */
	gdouble            next_slip;
	guint              pictures;
	guint              sounded;
} Smithy;

static void look_blade (Studio *studio, gfloat *eye, gfloat *target, gfloat *fov);

/* The strip as a line of short pieces, each with its curve. */
static void
draw_blade (Blade   *blade,
            gboolean upright)
{
	LrgMeshData  *mesh = lrg_mesh_data_new ();
	const gdouble l = BLADE_LONG / JOINTS;
	gdouble       x = 0.0;
	gdouble       y = 0.0;
	gdouble       angle = 0.0;
	guint         i;
	guint         ring[2] = { 0, 0 };

	for (i = 0; i <= JOINTS; i++)
	{
		const gfloat s = (gfloat) i / (gfloat) JOINTS;
		/* the point of a knife */
		const gfloat wide = (gfloat) BLADE_WIDE * (s < 0.72f ? 1.0f : 1.0f - 0.92f * (s - 0.72f) * (s - 0.72f) / (0.28f * 0.28f));
		const gfloat edge[4][2] = { { 0.5f * (gfloat) BLADE_THICK, 0.5f * (gfloat) BLADE_WIDE }, { 0.5f * (gfloat) BLADE_THICK, 0.5f * (gfloat) BLADE_WIDE - wide },
			                        { -0.5f * (gfloat) BLADE_THICK, 0.5f * (gfloat) BLADE_WIDE - wide }, { -0.5f * (gfloat) BLADE_THICK, 0.5f * (gfloat) BLADE_WIDE } };
		gboolean     torn = blade->snapped >= 0 && i == (guint) blade->snapped + 1u;
		guint        pass;

		if (i > 0)
		{
			angle += 0.5 * l * blade->curve[i - 1u];
			x += l * sin (angle);
			y += l * cos (angle);
			angle += 0.5 * l * blade->curve[i - 1u];
		}
		for (pass = 0; pass < (torn ? 2u : 1u); pass++)
		{
			gfloat place[3] = { (gfloat) x, (gfloat) y, 0.0f };
			gdouble turn = angle;
			guint  j;

			if (blade->snapped >= 0 && (i > (guint) blade->snapped + 1u || pass == 1))
			{
				/* the piece that is gone turns round its lower end */
				gint    k = blade->snapped + 1;
				gdouble a = 0.0;
				gdouble px = 0.0;
				gdouble py = 0.0;
				gint    m;

				for (m = 0; m < k; m++)
				{
					a += 0.5 * l * blade->curve[m];
					px += l * sin (a);
					py += l * cos (a);
					a += 0.5 * l * blade->curve[m];
				}
				{
					const gdouble dx = x - px;
					const gdouble dy = y - py;
					const gdouble c = cos (blade->angle);
					const gdouble sn = sin (blade->angle);

					place[0] = (gfloat) (px + dx * c + dy * sn) + blade->out[0];
					place[1] = (gfloat) (py - dx * sn + dy * c) + blade->out[1];
					place[2] = blade->out[2];
				}
				turn = angle + blade->angle;
			}
			for (j = 0; j < 4; j++)
			{
				guint k;

				for (k = 0; k < 2; k++)
				{
					/* twice each, for sharp edges */
					const gfloat *e = edge[(j + k) % 4u];
					const gfloat  px = place[0] + e[0] * (gfloat) cos (turn);
					const gfloat  py = place[1] - e[0] * (gfloat) sin (turn);
					const guint   vertex = upright ? lrg_mesh_data_add_vertex (mesh, px, py, place[2] + e[1]) :
					                                 lrg_mesh_data_add_vertex (mesh, py, px, e[1]);

					if (j == 0 && k == 0)
					{
						ring[0] = ring[1];
						ring[1] = vertex;
					}
					if (k == 1 && i > 0 && !(pass == 1))
					{
						const guint a = ring[0] + 2u * j;
						const guint b = ring[1] + 2u * j;

						if (upright)
							lrg_mesh_data_add_quad (mesh, a, b, b + 1u, a + 1u);
						else
							lrg_mesh_data_add_quad (mesh, a, a + 1u, b + 1u, b);
					}
				}
			}
			if (i == 0 || i == JOINTS || torn)
			{
				if ((i == 0 || pass == 1) == upright)
					lrg_mesh_data_add_quad (mesh, ring[1], ring[1] + 6u, ring[1] + 4u, ring[1] + 2u);
				else
					lrg_mesh_data_add_quad (mesh, ring[1], ring[1] + 2u, ring[1] + 4u, ring[1] + 6u);
			}
		}
	}
	lrg_mesh_data_compute_normals (mesh, 30.0f);
	lrg_mesh_renderer_component_set_mesh_data (blade->seen, mesh);
	lrg_mesh_data_free (mesh);
}

static void
color_blade (Blade *blade)
{
	gdouble color[3];
	gfloat  glow[3];
	gfloat  bright;
	guint   k;

	lrg_changing_get_color (blade->steel, 0.0, color);
	lrg_material_set_base_color (blade->bright, (gfloat) color[0], (gfloat) color[1], (gfloat) color[2], 1.0f);
	lrg_liquid_get_glow ((gfloat) lrg_changing_get_temperature (blade->steel, 0.0), glow);
	bright = MAX (glow[0], MAX (glow[1], glow[2]));
	for (k = 0; k < 3; k++)
		glow[k] = bright > 0.0f ? glow[k] / bright : 0.0f;
	/* A camera that is set for the fire: what has 1100 K is as bright as a lit wall,
	 * and of what is hotter it takes less, as film does. */
	{
		gfloat red_hot[3];

		lrg_liquid_get_glow (1100.0f, red_hot);
		bright = bright > 0.0f ? 0.75f * powf (bright / red_hot[0], 0.7f) : 0.0f;
	}
	lrg_material_set_emission_color (blade->bright, glow[0], glow[1], glow[2]);
	lrg_material_set_emission_strength (blade->bright, bright);
}

/* ---- what boils, smokes and is heard ---- */

static gdouble
toss (Smithy *smithy)
{
	smithy->random = smithy->random * G_GUINT64_CONSTANT (6364136223846793005) + G_GUINT64_CONSTANT (1442695040888963407);
	return (gdouble) (smithy->random >> 40) / 16777216.0;
}

/* Noise between two notes: what flames and breath sound like.  Pieces of a tenth of a
 * second that follow each other. */
static void
breathe (Studio  *studio,
         gdouble  low,
         gdouble  high,
         gdouble  pascal,
         gfloat   x,
         gfloat   y)
{
	Smithy       *smithy = studio->own;
	const gdouble keep[2] = { exp (-2.0 * G_PI * low / RATE), exp (-2.0 * G_PI * high / RATE) };
	const gdouble scale = pascal * sqrt (12.0 * RATE / (G_PI * 2.0 * (high - low)));
	const gfloat  at[3] = { x, y, 0.0f };
	gfloat        s[RATE / 10u];
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (s); i++)
	{
		smithy->noise[0] += (1.0 - keep[1]) * (toss (smithy) - 0.5 - smithy->noise[0]);
		smithy->noise[1] += (1.0 - keep[0]) * (smithy->noise[0] - smithy->noise[1]);
		s[i] = (gfloat) (scale * (smithy->noise[0] - smithy->noise[1]));
	}
	emit (studio, lrg_air_pulse_new (LRG_AIR_PULSE_CONTACT, s, G_N_ELEMENTS (s), at, lrg_world3d_get_fixed_time (studio->world)));
}

/* Coal that cracks: gas gets out at once, some small, a few loud. */
static void
crackle (Studio *studio)
{
	Smithy *smithy = studio->own;

	while (toss (smithy) < 0.12)
	{
		const gfloat  at[3] = { (gfloat) (-0.42 + 0.5 * (toss (smithy) - 0.5)), -0.03f, (gfloat) (0.4 * (toss (smithy) - 0.5)) };
		const gdouble loud = 0.02 * pow (1.0 - toss (smithy), -0.8);
		const gdouble lasts = 0.0002 + 0.0015 * toss (smithy) * toss (smithy);
		gfloat        s[720];
		guint         i;

		for (i = 0; i < G_N_ELEMENTS (s); i++)
			s[i] = (gfloat) (MIN (loud, 0.5) * 2.0 * (toss (smithy) - 0.5) * exp (-(gdouble) i / (RATE * lasts)) * MIN (i / 4.0, 1.0));
		emit (studio, lrg_air_pulse_new (LRG_AIR_PULSE_CONTACT, s, G_N_ELEMENTS (s), at, lrg_world3d_get_fixed_time (studio->world) + STEP * toss (smithy)));
	}
}

/* The plate gets longer on what it lies on, and sticks until it slips. */
static void
tick (Studio *studio,
      gdouble kelvin)
{
	Smithy             *smithy = studio->own;
	g_autoptr(LrgStuff) steel = lrg_stuff_find ("mild-steel");
	const gdouble       longer = 0.46 * lrg_stuff_ask_or (steel, "expansion", 12e-6) * (kelvin - 293.15);

	while (longer - smithy->slipped > smithy->next_slip)
	{
		const gfloat     at[3] = { (gfloat) (0.4 * (toss (smithy) - 0.5)), -0.13f, 0.08f };
		LrgSoundingPlate plate;
		gfloat           force[96];
		guint            k;

		lrg_sounding_plate_init (&plate, steel, 0.46, 0.20, 0.012);
		plate.damping = 0.004;
		plate.at_x = 0.1 + 0.3 * toss (smithy);
		plate.at_y = 0.1;
		for (k = 0; k < G_N_ELEMENTS (force); k++)
			/* it holds with a third of its weight on that foot until it lets go */
			force[k] = (gfloat) (-0.3 * 45.0 * (1.0 - exp (-(gdouble) k / 5.0)));
		emit (studio, lrg_sounding_plate_strike (&plate, force, G_N_ELEMENTS (force), at, lrg_world3d_get_fixed_time (studio->world) + STEP * toss (smithy)));
		smithy->slipped += smithy->next_slip;
		smithy->next_slip = 20e-6 + 60e-6 * toss (smithy);
	}
}

/* Oil that boils on the blade, by the heat that the blade gave in this step. */
static void
boil (Studio *studio,
      gdouble joule)
{
	Smithy             *smithy = studio->own;
	g_autoptr(LrgLiquid) oil = lrg_liquid_new_preset ("oil");
	/* a third of it makes vapour; the rest warms the oil */
	const gdouble       gas = 0.33 * MAX (joule, 0.0) / (MAX (oil->latent_heat, 1e4) * MAX (oil->vapour_density, 0.1));
	const gdouble       wide = 0.0007;
	const gdouble       many = gas / (4.19 * wide * wide * wide);
	const guint         n = (guint) MIN (many, 45.0);
	guint               i;

	smithy->boils = gas / STEP;
	for (i = 0; i < n; i++)
	{
		const gdouble r = wide * (0.35 + 2.2 * toss (smithy) * toss (smithy) * toss (smithy));

		(void) lrg_liquid_sound_add_bubble (smithy->hiss, (gfloat) r, (gfloat) (0.006 * sqrt (MAX (many / n, 1.0))), (gfloat) (STEP * toss (smithy)));
	}
	/* what is seen of it: smoke, as much as there is vapour */
	smithy->smokes += gas * 4500.0;
	while (smithy->smokes > 1.0)
	{
		Puff *puff = &smithy->puffs[smithy->next_puff++ % PUFFS];

		smithy->smokes -= 1.0;
		puff->at[0] = (gfloat) (0.36 + 0.28 * toss (smithy));
		puff->at[1] = -0.13f;
		puff->at[2] = (gfloat) (0.03 * (toss (smithy) - 0.5));
		puff->goes[0] = (gfloat) (0.10 * (toss (smithy) - 0.5));
		puff->goes[1] = (gfloat) (0.30 + 0.20 * toss (smithy));
		puff->goes[2] = (gfloat) (0.10 * (toss (smithy) - 0.5));
		puff->turn = (gfloat) (6.28 * toss (smithy));
		puff->age = 0.0f;
		puff->lives = TRUE;
	}
}

/* Bubbles that come up along the blade, and the smoke, turned to the eye. */
static void
draw_boiling (Studio *studio)
{
	Smithy      *smithy = studio->own;
	const guint  n = (guint) MIN (9e4 * smithy->boils, 240.0);
	gfloat       eye[3];
	gfloat       target[3];
	gfloat       fov;
	gfloat       to[3];
	gfloat       side[3];
	gfloat       up[3];
	gfloat       length;
	guint        i;
	guint        k;

	if (smithy->pictures == 0 || (smithy->part == QUENCH && smithy->pictures % 3u == 0))
	{
		LrgMeshData *mesh = lrg_mesh_data_new ();

		for (i = 0; i < n; i++)
		{
			const gfloat r = (gfloat) (0.0012 + 0.0058 * toss (smithy) * toss (smithy));
			const gfloat x = (gfloat) (0.35 + 0.30 * toss (smithy));
			const gfloat z = (gfloat) (0.05 * (toss (smithy) + toss (smithy) - 1.0));
			const guint  first = lrg_mesh_data_get_n_vertices (mesh);
			guint        a;
			guint        b;

			for (a = 0; a <= 4; a++)
				for (b = 0; b < 8; b++)
				{
					const gfloat th = 0.5f * (gfloat) G_PI * (gfloat) a / 4.0f;
					const gfloat ph = 2.0f * (gfloat) G_PI * (gfloat) b / 8.0f;

					(void) lrg_mesh_data_add_vertex (mesh, x + r * sinf (th) * cosf (ph), OIL + 0.6f * r * cosf (th), z + r * sinf (th) * sinf (ph));
				}
			for (a = 0; a < 4; a++)
				for (b = 0; b < 8; b++)
					lrg_mesh_data_add_quad (mesh, first + a * 8u + b, first + a * 8u + (b + 1u) % 8u, first + (a + 1u) * 8u + (b + 1u) % 8u, first + (a + 1u) * 8u + b);
		}
		if (n == 0)
			(void) lrg_mesh_data_add_vertex (mesh, 0.5f, OIL, 0.0f);
		lrg_mesh_data_compute_normals (mesh, 60.0f);
		lrg_mesh_renderer_component_set_mesh_data (smithy->foam, mesh);
		lrg_mesh_data_free (mesh);
	}
	smithy->pictures++;
	look_blade (studio, eye, target, &fov);
	length = 0.0f;
	for (k = 0; k < 3; k++)
	{
		to[k] = eye[k] - target[k];
		length += to[k] * to[k];
	}
	length = MAX (sqrtf (length), 1e-6f);
	for (k = 0; k < 3; k++)
		to[k] /= length;
	length = MAX (hypotf (to[0], to[2]), 1e-6f);
	side[0] = to[2] / length;
	side[1] = 0.0f;
	side[2] = -to[0] / length;
	up[0] = to[1] * side[2];
	up[1] = to[2] * side[0] - to[0] * side[2];
	up[2] = -to[1] * side[0];
	for (i = 0; i < PUFFS; i++)
	{
		Puff *puff = &smithy->puffs[i];
		gfloat m[16] = { 0.0f };
		gfloat r;

		if (!puff->lives)
			continue;
		/* it rises, gets wider with the air it takes in, and thinner by that */
		puff->age += (gfloat) STEP;
		for (k = 0; k < 3; k++)
			puff->at[k] += puff->goes[k] * (gfloat) STEP;
		puff->goes[1] *= 1.0f - 0.25f * (gfloat) STEP;
		r = 0.018f + 0.10f * puff->age;
		if (puff->age > 3.0f)
		{
			puff->lives = FALSE;
			lrg_entity3d_set_active (puff->entity, FALSE);
			continue;
		}
		lrg_entity3d_set_active (puff->entity, TRUE);
		for (k = 0; k < 3; k++)
		{
			m[k] = 2.0f * r * (cosf (puff->turn) * side[k] + sinf (puff->turn) * up[k]);
			m[4 + k] = 2.0f * r * (cosf (puff->turn) * up[k] - sinf (puff->turn) * side[k]);
			m[8 + k] = to[k];
			m[12 + k] = puff->at[k];
		}
		m[15] = 1.0f;
		lrg_entity3d_set_world_matrix (puff->entity, m);
		lrg_material_set_base_color (puff->look, 0.62f, 0.61f, 0.58f, MIN (puff->age / 0.1f, 1.0f) * 0.55f * powf (0.018f / r, 0.75f) * (1.0f - puff->age / 3.0f));
	}
}

static void
make_smoke (Studio *studio)
{
	Smithy           *smithy = studio->own;
	const gint        size = 128;
	Image             image = GenImageColor (size, size, BLANK);
	g_autofree gchar *path = g_build_filename (studio->maps, "smoke.png", NULL);
	gint              x;
	gint              y;
	guint             i;

	for (y = 0; y < size; y++)
		for (x = 0; x < size; x++)
		{
			const gfloat u = 2.0f * (gfloat) x / (gfloat) size - 1.0f;
			const gfloat v = 2.0f * (gfloat) y / (gfloat) size - 1.0f;
			const gfloat away = u * u + v * v;
			const gfloat curl = 0.5f + 0.5f * lrg_noise_fbm2 (2.2f * u + 5.0f, 2.2f * v + 3.0f, 4, 2.0f, 0.5f, 0.0f, 7);
			const gfloat thick = MAX (1.0f - away, 0.0f) * MAX (1.0f - away, 0.0f) * CLAMP (1.6f * curl - 0.15f, 0.0f, 1.0f);

			ImageDrawPixel (&image, x, y, (Color) { 255, 255, 255, (guchar) (255.0f * thick) });
		}
	ExportImage (image, path);
	UnloadImage (image);
	for (i = 0; i < PUFFS; i++)
	{
		Puff *puff = &smithy->puffs[i];

		puff->entity = add_entity (studio, NULL, "Smoke", 0.0f, 0.0f, 0.0f);
		puff->look = paint (0.6f, 0.6f, 0.6f, 1.0f, 0.0f);
		lrg_material_set_texture_ref (puff->look, LRG_MATERIAL_SLOT_ALBEDO, path);
		lrg_material_set_blend_mode (puff->look, LRG_MATERIAL_BLEND_ALPHA);
		lrg_material_set_depth_write (puff->look, FALSE);
		lrg_material_set_double_sided (puff->look, TRUE);
		{
			LrgMeshData *mesh = lrg_mesh_data_new ();
			const gfloat uvs[8] = { 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f };

			(void) lrg_mesh_data_add_vertex (mesh, -0.5f, -0.5f, 0.0f);
			(void) lrg_mesh_data_add_vertex (mesh, 0.5f, -0.5f, 0.0f);
			(void) lrg_mesh_data_add_vertex (mesh, 0.5f, 0.5f, 0.0f);
			(void) lrg_mesh_data_add_vertex (mesh, -0.5f, 0.5f, 0.0f);
			lrg_mesh_data_add_quad (mesh, 0, 1, 2, 3);
			(void) lrg_mesh_data_set_uvs (mesh, uvs, 8);
			lrg_mesh_data_compute_normals (mesh, 30.0f);
			g_object_set (add_mesh (puff->entity, mesh, puff->look), "cast-shadows", FALSE, NULL);
		}
		lrg_entity3d_set_active (puff->entity, FALSE);
	}
}

/* Tongs that hold the blade by its end; x is the way the blade points. */
static LrgEntity3D *
make_tongs (Studio      *studio,
            LrgEntity3D *blade,
            LrgMaterial *iron)
{
	LrgEntity3D *tongs = add_entity (studio, blade, "Tongs", 0.0f, 0.0f, 0.0f);
	guint        i;

	for (i = 0; i < 2; i++)
	{
		const gfloat s = i == 0 ? 1.0f : -1.0f;
		const gfloat p[7][3] = { { 0.035f, 0.004f, 0.0055f * s }, { 0.0f, 0.006f, 0.0065f * s }, { -0.03f, 0.014f, 0.013f * s }, { -0.07f, 0.030f, 0.0f },
			                     { -0.11f, 0.052f, -0.016f * s }, { -0.30f, 0.160f, -0.028f * s }, { -0.62f, 0.350f, -0.034f * s } };

		add_mesh (add_entity (studio, tongs, "Jaw", 0.0f, 0.0f, 0.0f), make_bar (p, 7, 0.005f), iron);
	}
	return tongs;
}

static void
treat (LrgChanging *steel,
       gdouble      temperature,
       gdouble      film,
       gdouble      seconds)
{
	LrgChangeAround around;

	lrg_change_around_init (&around);
	around.temperature = temperature;
	around.film = film;
	lrg_changing_step (steel, &around, seconds);
}

static void
set_part (Studio *studio,
          Part    part)
{
	Smithy *smithy = studio->own;
	guint   i;

	smithy->part = part;
	smithy->in_part = 0.0;
	lrg_entity3d_set_active (smithy->forge, part == HEAT || part == QUENCH);
	lrg_entity3d_set_active (smithy->plate, part == TEMPER);
	lrg_entity3d_set_active (smithy->bench, part == BEND);
	g_object_set (smithy->fire, "intensity", part <= QUENCH ? 0.6f : 0.0f, NULL);
	lrg_entity3d_set_active (smithy->tongs, part <= QUENCH);
	g_object_set (smithy->lamps[0], "intensity", part <= QUENCH ? 1.7f : 2.6f, NULL);
	g_object_set (smithy->lamps[1], "intensity", part <= QUENCH ? 1.2f : 0.7f, NULL);
	for (i = 0; i < 3; i++)
		lrg_entity3d_set_active (smithy->blades[i].entity, i == 2 || part == BEND);
	if (part == TEMPER)
		/* he rubs it bright, to see its colours come */
		lrg_changing_polish (smithy->blades[2].steel);
	if (part == BEND)
	{
		guint j;

		for (i = 0; i < 3; i++)
		{
			Blade       *blade = &smithy->blades[i];
			const gfloat none[3] = { 0.0f, 0.0f, 0.0f };
			const gfloat at[3] = { -0.02f, 0.0f, 0.24f - 0.24f * (gfloat) i };

			/* all three are cold, and rubbed bright but for the colour of the last */
			treat (blade->steel, 293.15, 30.0, 7200.0);
			if (i < 2)
				lrg_changing_polish (blade->steel);
			lrg_entity3d_set_rotation_euler (blade->entity, none);
			lrg_entity3d_set_position (blade->entity, at);
			for (j = 0; j < JOINTS; j++)
				blade->strips[j] = lrg_changing_make_section (blade->steel, BLADE_WIDE);
			g_print ("%s: %.0f HV\n", i == 0 ? "cooled in air" : i == 1 ? "quenched" : "tempered", lrg_changing_ask (blade->steel, "hardness", 0.0) / 9.80665e6);
		}
	}
}

static void
open_blade (Studio *studio)
{
	Smithy                *smithy = g_new0 (Smithy, 1);
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgChange)   rule = lrg_change_new_from_file ("../data/changes/steel.change.yaml", &error);
	g_autoptr(LrgMaterial) brick = paint (0.26f, 0.13f, 0.09f, 0.95f, 0.0f);
	g_autoptr(LrgMaterial) bench = paint (0.16f, 0.10f, 0.06f, 0.8f, 0.0f);
	g_autoptr(LrgMaterial) oak = paint (0.30f, 0.18f, 0.09f, 0.7f, 0.0f);
	g_autoptr(LrgMaterial) iron = paint (0.055f, 0.055f, 0.06f, 0.6f, 0.2f);
	g_autoptr(LrgMaterial) oil = paint (0.16f, 0.075f, 0.012f, 0.08f, 0.0f);
	g_autoptr(LrgMaterial) flame = paint (0.0f, 0.0f, 0.0f, 1.0f, 0.0f);
	g_autoptr(LrgMaterial) brown = paint (0.035f, 0.018f, 0.006f, 0.6f, 0.0f);
	g_autoptr(LrgMaterial) froth = paint (0.20f, 0.12f, 0.045f, 0.10f, 0.0f);
	g_autoptr(LrgMaterial) tin = paint (0.16f, 0.165f, 0.17f, 0.5f, 0.4f);
	g_autoptr(LrgMaterial) wall = paint (0.20f, 0.18f, 0.16f, 0.95f, 0.0f);
	const gfloat           at[3] = { 0.0f, 0.1f, 0.0f };
	guint                  i;

	if (rule == NULL)
		g_error ("%s", error->message);
	studio->own = smithy;
	add_box (studio, "Floor", studio->stone, "concrete", 0.0f, 5.0f, 0.2f, 5.0f, 0.0f, -1.0f, 0.0f);
	add_box (studio, "Wall", wall, "brick", 0.0f, 5.0f, 3.2f, 0.2f, 0.0f, 0.5f, -1.6f);
	add_box (studio, "Front", NULL, "brick", 0.0f, 5.0f, 3.2f, 0.2f, 0.0f, 0.5f, 2.4f);
	add_box (studio, "Left", NULL, "brick", 0.0f, 0.2f, 3.2f, 5.0f, -2.4f, 0.5f, 0.0f);
	add_box (studio, "Right", NULL, "brick", 0.0f, 0.2f, 3.2f, 5.0f, 2.4f, 0.5f, 0.0f);
	add_box (studio, "Ceiling", NULL, "wood", 0.0f, 5.0f, 0.2f, 5.0f, 0.0f, 2.2f, 0.0f);
	/* forge: a hearth of brick with coals; beside it a trough of oil */
	smithy->forge = add_entity (studio, NULL, "Forge", 0.0f, 0.0f, 0.0f);
	add_mesh (add_entity (studio, smithy->forge, "Hearth", -0.42f, -0.50f, 0.0f), make_box (0.80f, 0.80f, 0.70f, 1, 0.1f, NULL, NULL), brick);
	add_mesh (add_entity (studio, smithy->forge, "Rim", -0.42f, -0.07f, -0.31f), make_box (0.80f, 0.10f, 0.08f, 1, 0.1f, NULL, NULL), brick);
	add_mesh (add_entity (studio, smithy->forge, "Rim", -0.42f, -0.07f, 0.31f), make_box (0.80f, 0.10f, 0.08f, 1, 0.1f, NULL, NULL), brick);
	add_mesh (add_entity (studio, smithy->forge, "Rim", -0.80f, -0.07f, 0.0f), make_box (0.06f, 0.10f, 0.70f, 1, 0.1f, NULL, NULL), brick);
	add_mesh (add_entity (studio, smithy->forge, "Rim", -0.04f, -0.07f, 0.0f), make_box (0.06f, 0.10f, 0.70f, 1, 0.1f, NULL, NULL), brick);
	{
		GRand *rand = g_rand_new_with_seed (4);
		guint  heat;

		/* lumps of coal: those in the middle white hot, then red, dark at the rim */
		for (heat = 0; heat < 3; heat++)
		{
			LrgMeshData *heap = lrg_mesh_data_new ();

			for (i = 0; i < 520; i++)
			{
				const gfloat away = (heat == 0 ? 0.42f : heat == 1 ? 0.75f : 1.0f) * sqrtf ((gfloat) g_rand_double (rand));
				const gfloat round = (gfloat) g_rand_double_range (rand, 0.0, 2.0 * G_PI);
				const gfloat cx = 0.37f * away * cosf (round) * 1.05f;
				const gfloat cz = 0.27f * away * sinf (round) * 1.05f;
				const gfloat cy = -0.030f * away * away + (gfloat) g_rand_double_range (rand, -0.022, 0.006) - (heat == 0 ? 0.010f : 0.0f);
				const gfloat r = (gfloat) g_rand_double_range (rand, 0.012, 0.024);
				guint        first = 0;
				guint        a;
				guint        b;

				for (a = 0; a <= 5; a++)
					for (b = 0; b <= 7; b++)
					{
						const gfloat th = (gfloat) G_PI * (gfloat) a / 5.0f;
						const gfloat ph = 2.0f * (gfloat) G_PI * (gfloat) (b % 7u) / 7.0f + (gfloat) i;
						const gfloat q = r * (0.8f + 0.25f * sinf (3.0f * th + (gfloat) i) * cosf (2.0f * ph));
						const guint  vertex = lrg_mesh_data_add_vertex (heap, cx + q * sinf (th) * cosf (ph), cy + 0.8f * q * cosf (th), cz + q * sinf (th) * sinf (ph));

						if (a == 0 && b == 0)
							first = vertex;
						if (a > 0 && b > 0)
							lrg_mesh_data_add_quad (heap, first + (a - 1u) * 8u + b - 1u, first + (a - 1u) * 8u + b, vertex, vertex - 1u);
					}
			}
			lrg_mesh_data_compute_normals (heap, 25.0f);
			smithy->embers[heat] = paint (0.045f, 0.035f, 0.032f, 0.95f, 0.0f);
			add_mesh (add_entity (studio, smithy->forge, "Coals", -0.42f, -0.062f, 0.0f), heap, smithy->embers[heat]);
		}
		g_rand_free (rand);
	}
	add_mesh (add_entity (studio, smithy->forge, "Trough", 0.50f, -0.30f, 0.17f), make_box (0.52f, 0.40f, 0.02f, 1, 0.0f, NULL, NULL), tin);
	add_mesh (add_entity (studio, smithy->forge, "Trough", 0.50f, -0.30f, -0.17f), make_box (0.52f, 0.40f, 0.02f, 1, 0.0f, NULL, NULL), tin);
	add_mesh (add_entity (studio, smithy->forge, "Trough", 0.25f, -0.30f, 0.0f), make_box (0.02f, 0.40f, 0.36f, 1, 0.0f, NULL, NULL), tin);
	add_mesh (add_entity (studio, smithy->forge, "Trough", 0.75f, -0.30f, 0.0f), make_box (0.02f, 0.40f, 0.36f, 1, 0.0f, NULL, NULL), tin);
	/* oil is clear for as deep as the blade goes, and dark below */
	lrg_material_set_blend_mode (oil, LRG_MATERIAL_BLEND_ALPHA);
	lrg_material_set_base_color (oil, 0.16f, 0.075f, 0.012f, 0.26f);
	add_mesh (add_entity (studio, smithy->forge, "Bottom", 0.50f, -0.40f, 0.0f), make_box (0.48f, 0.40f, 0.32f, 1, 0.0f, NULL, NULL), brown);
	g_object_set (add_mesh (add_entity (studio, smithy->forge, "Oil", 0.50f, OIL - 0.001f, 0.0f), make_box (0.48f, 0.002f, 0.32f, 1, 0.0f, NULL, NULL), oil), "cast-shadows", FALSE, NULL);
	smithy->foam = add_mesh (add_entity (studio, smithy->forge, "Froth", 0.0f, 0.0f, 0.0f), NULL, froth);
	/* a hot plate */
	smithy->plate = add_entity (studio, NULL, "Plate", 0.0f, 0.0f, 0.0f);
	add_mesh (add_entity (studio, smithy->plate, "Plate", 0.0f, -0.13f, 0.0f), make_box (0.46f, 0.025f, 0.20f, 1, 0.0f, NULL, NULL), iron);
	add_mesh (add_entity (studio, smithy->plate, "Table", 0.0f, -0.53f, 0.0f), make_box (1.2f, 0.60f, 0.7f, 1, 0.4f, NULL, NULL), studio->woods[2]);
	for (i = 0; i < 4; i++)
		add_mesh (add_entity (studio, smithy->plate, "Foot", i % 2u == 0 ? -0.20f : 0.20f, -0.186f, i < 2 ? -0.08f : 0.08f), make_box (0.02f, 0.09f, 0.02f, 1, 0.0f, NULL, NULL), iron);
	add_mesh (add_entity (studio, smithy->plate, "Burner", 0.0f, -0.215f, 0.0f), make_box (0.34f, 0.02f, 0.05f, 1, 0.0f, NULL, NULL), tin);
	lrg_material_set_emission_color (flame, 0.10f, 0.32f, 1.0f);
	lrg_material_set_emission_strength (flame, 1.6f);
	for (i = 0; i < 28; i++)
	{
		const gfloat tongue[3][3] = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.016f, 0.002f }, { 0.0f, 0.030f, 0.004f } };

		g_object_set (add_mesh (add_entity (studio, smithy->plate, "Flame", -0.155f + 0.0239f * (gfloat) (i % 14u), -0.205f, i < 14 ? 0.022f : -0.022f), make_bar (tongue, 3, 0.0035f), flame), "cast-shadows", FALSE, NULL);
	}
	/* a bench with the round block, and clamps */
	smithy->bench = add_entity (studio, NULL, "Bench", 0.0f, 0.0f, 0.0f);
	add_mesh (add_entity (studio, smithy->bench, "Table", 0.05f, -0.10f, 0.0f), make_box (1.3f, 0.08f, 1.0f, 1, 0.4f, NULL, NULL), bench);
	{
		LrgMeshData *block = lrg_mesh_data_new ();
		const guint  n = 24;

		for (i = 0; i <= n; i++)
		{
			const gfloat turn = 0.5f * (gfloat) G_PI * (gfloat) i / (gfloat) n;
			const gfloat x = (gfloat) BLOCK * (1.0f - cosf (turn));
			const gfloat y = (gfloat) BLOCK * sinf (turn);
			const guint  a = lrg_mesh_data_add_vertex (block, x, y, -0.40f);

			(void) lrg_mesh_data_add_vertex (block, x, y, 0.40f);
			(void) lrg_mesh_data_add_vertex (block, x, y, 0.40f);
			(void) lrg_mesh_data_add_vertex (block, x, 0.0f, 0.40f);
			if (i > 0)
			{
				lrg_mesh_data_add_quad (block, a - 4u, a - 3u, a + 1u, a);
				lrg_mesh_data_add_quad (block, a - 2u, a - 1u, a + 3u, a + 2u);
			}
		}
		lrg_mesh_data_compute_normals (block, 30.0f);
		add_mesh (add_entity (studio, smithy->bench, "Block", (gfloat) (0.5 * BLADE_THICK) - 0.0160f, -0.0025f, 0.0f), block, oak);
	}
	add_mesh (add_entity (studio, smithy->bench, "Clamp", -0.045f, -0.02f, 0.0f), make_box (0.045f, 0.07f, 0.80f, 1, 0.0f, NULL, NULL), iron);
	for (i = 0; i < 3; i++)
	{
		Blade *blade = &smithy->blades[i];

		blade->snapped = -1;
		blade->steel = lrg_changing_new (rule, LRG_CHANGING_PLATE, BLADE_THICK, 6);
		blade->entity = add_entity (studio, NULL, "Blade", 0.0f, 0.0f, 0.0f);
		{
			blade->bright = paint (0.3f, 0.31f, 0.33f, 0.38f, 0.25f);
			blade->seen = add_mesh (blade->entity, NULL, blade->bright);
		}
		draw_blade (blade, i < 2);
	}
	/* two that are ready when the film begins: treated alike, up to a point */
	for (i = 0; i < 2; i++)
	{
		treat (smithy->blades[i].steel, 1120.0, 120.0, 900.0);
		if (i == 0)
			treat (smithy->blades[i].steel, 293.15, 12.0, 7200.0);
		else
			treat (smithy->blades[i].steel, 320.0, 1500.0, 60.0);
	}
	smithy->tongs = make_tongs (studio, smithy->blades[2].entity, iron);
	make_smoke (studio);
	smithy->random = 11;
	smithy->next_slip = 3e-5;
	{
		g_autoptr(LrgLiquid) quench = lrg_liquid_new_preset ("oil");

		smithy->hiss = lrg_liquid_sound_new (quench, RATE, 5);
	}
	smithy->fire = add_lamp (studio, LRG_LIGHT3D_POINT, -0.42f, 0.10f, 0.0f, NULL, 5.0f, 2.6f, FALSE);
	g_object_set (smithy->fire, "color-r", 1.0f, "color-g", 0.36f, "color-b", 0.09f, NULL);
	smithy->glow = add_lamp (studio, LRG_LIGHT3D_POINT, 0.0f, 0.1f, 0.05f, NULL, 0.0f, 1.2f, FALSE);
	g_object_set (smithy->glow, "color-r", 1.0f, "color-g", 0.42f, "color-b", 0.12f, NULL);
	smithy->lamps[0] = add_lamp (studio, LRG_LIGHT3D_SPOT, -1.1f, 1.5f, 1.2f, at, 1.6f, 6.0f, TRUE);
	smithy->lamps[1] = add_lamp (studio, LRG_LIGHT3D_POINT, 1.2f, 1.2f, 1.0f, NULL, 0.35f, 5.0f, FALSE);
	set_part (studio, HEAT);
}

/* Where the blade in the smith's hand is, lying along x. */
static void
carry (Smithy *smithy)
{
	Blade        *blade = &smithy->blades[2];
	const gdouble t = smithy->in_part;
	gfloat        at[3] = { -0.57f, -0.040f, 0.0f };
	gfloat        turn[3] = { 0.0f, 0.0f, 0.0f };

	if (smithy->part == QUENCH)
	{
		/* out of the fire, over, and down on edge into the oil, within a second and a
		 * half */
		const gfloat over = (gfloat) CLAMP (t / 0.9, 0.0, 1.0);
		const gfloat s = over * over * (3.0f - 2.0f * over);
		const gfloat down = (gfloat) CLAMP ((t - 0.9) / 0.35, 0.0, 1.0);
		const gfloat out = (gfloat) CLAMP ((t - 12.0) / 1.2, 0.0, 1.0);

		at[0] = -0.57f + s * 0.92f;
		at[1] = -0.040f + 0.15f * sinf ((gfloat) G_PI * 0.5f * s) - 0.285f * down * (1.0f - out);
	}
	else if (smithy->part == TEMPER)
	{
		at[0] = -0.15f;
		at[1] = -0.114f;
		/* flat on the plate, one face up */
		turn[0] = 0.0f;
	}
	lrg_entity3d_set_position (blade->entity, at);
	lrg_entity3d_set_rotation_euler (blade->entity, turn);
}

static void
bend_blades (Studio *studio)
{
	Smithy       *smithy = studio->own;
	const gdouble t = smithy->in_part;
	const gdouble l = BLADE_LONG / JOINTS;
	/* pressed on to the block from the bottom up within five seconds, held for two,
	 * and let go */
	const gdouble front = CLAMP ((t - 3.0) / 5.0, 0.0, 1.0) * 0.80 * BLADE_LONG;
	const gdouble loose = CLAMP ((t - 10.0) / 0.5, 0.0, 1.0);
	guint         b;
	guint         i;

	smithy->front = front / BLADE_LONG;
	for (b = 0; b < 3; b++)
	{
		Blade *blade = &smithy->blades[b];

		for (i = 0; i < JOINTS && (blade->snapped < 0 || (gint) i <= blade->snapped); i++)
		{
			const gdouble round = 1.0 / BLOCK * CLAMP ((front - i * l) / (2.0 * l), 0.0, 1.0);
			gdouble       broke = 0.0;

			if (loose <= 0.0 && blade->snapped < 0)
			{
				if (round <= blade->curve[i] + 1e-9)
					continue;
				(void) lrg_section_bend (blade->strips[i], round, 0.0, &broke);
				blade->curve[i] = round;
				if (broke > 0.3)
				{
					/* what it held lets go: the sound of a strip that is struck by that */
					LrgSoundingPlate   strip;
					g_autoptr(LrgStuff) steel = lrg_changing_get_stuff (blade->steel, -1.0);
					const gdouble      moment = 0.5 * 2.05e11 * BLADE_WIDE * pow (BLADE_THICK, 3.0) / 6.0 * round;
					gfloat             force[64];
					gfloat             at[3];
					guint              k;

					blade->snapped = (gint) i;
					blade->since = 0.0;
					/* its own bend throws the free piece off: half of the energy it holds,
					 * M2 l / 2 E I, into moving it */
					{
						const gdouble ei = 2.05e11 * BLADE_WIDE * pow (BLADE_THICK, 3.0) / 12.0;
						const gdouble energy = 0.5 * ei * round * round * MAX (i, 1u) * l;
						const gdouble mass = 7800.0 * BLADE_WIDE * BLADE_THICK * (BLADE_LONG - i * l);
						const gdouble speed = MIN (sqrt (energy / mass), 7.0);

						blade->fly[0] = (gfloat) (-0.55 * speed);
						blade->fly[1] = (gfloat) (0.65 * speed);
						blade->fly[2] = 0.35f;
						blade->spin = (gfloat) (-2.2 * speed / (BLADE_LONG - i * l));
						g_print ("%.2f s: a blade snaps at joint %u, radius %.0f mm; its end leaves at %.1f m/s\n", studio->time, i, 1e3 / round, speed);
					}
					lrg_sounding_plate_init (&strip, steel, BLADE_LONG - i * l, BLADE_WIDE, BLADE_THICK);
					strip.damping = 0.004;
					strip.at_x = 0.05;
					strip.at_y = 0.4;
					for (k = 0; k < 64; k++)
						force[k] = (gfloat) (-moment / 0.05 * (1.0 - exp (-(gdouble) k / 2.0)));
					lrg_entity3d_get_world_position (blade->entity, at);
					emit (studio, lrg_sounding_plate_strike (&strip, force, 64, at, lrg_world3d_get_fixed_time (studio->world)));
				}
			}
			else if (loose > 0.0 || blade->snapped >= 0)
			{
				const gdouble rest = lrg_section_get_broken (blade->strips[i]) > 0.3 ? 0.0 : lrg_section_get_curvature (blade->strips[i], 0.0, NULL);
				const gdouble back = blade->snapped >= 0 ? CLAMP (blade->since / 0.03, 0.0, 1.0) : loose * loose * (3.0 - 2.0 * loose);

				if (blade->curve[i] != rest && back > 0.0)
					blade->curve[i] = back >= 1.0 ? rest : rest + (blade->curve[i] - rest) * (1.0 - 0.35 * back);
			}
		}
		if (blade->snapped >= 0)
		{
			const gfloat floor = 0.0f - 0.06f;

			blade->since += STEP;
			if (blade->out[1] > floor - 0.4f && blade->fly[1] > -90.0f)
			{
				guint k;

				blade->fly[1] -= 9.81f * (gfloat) STEP;
				for (k = 0; k < 3; k++)
					blade->out[k] += blade->fly[k] * (gfloat) STEP;
				blade->angle += blade->spin * (gfloat) STEP;
				if (blade->out[0] < -0.9f)
					blade->fly[1] = -100.0f;
			}
		}
		draw_blade (blade, TRUE);
	}
}

static void
step_blade (Studio *studio)
{
	static const gdouble lasts[] = { 11.0, 15.0, 13.0, 1e9 };
	Smithy              *smithy = studio->own;
	Blade               *blade = &smithy->blades[2];
	gfloat               at[3];
	gdouble              heat;

	if (smithy->in_part >= lasts[smithy->part])
	{
		if (smithy->part == QUENCH)
			/* out of the oil and wiped */
			treat (blade->steel, 293.15, 30.0, 3600.0);
		set_part (studio, (Part) (smithy->part + 1));
	}
	smithy->faster = 1.0;
	switch (smithy->part)
	{
	case HEAT:
		/* coals of 1450 K round it; he takes it out when it is cherry red */
		smithy->faster = 16.0;
		if (lrg_changing_get_temperature (blade->steel, 1.0) < 1095.0)
			treat (blade->steel, 1300.0, 40.0, smithy->faster * STEP);
		else
			treat (blade->steel, 1100.0, 400.0, smithy->faster * STEP);
		break;
	case QUENCH:
		if (smithy->in_part < 1.1)
			treat (blade->steel, 293.15, 20.0, STEP);
		else
		{
			const gdouble before = lrg_changing_get_heat (blade->steel);

			treat (blade->steel, 320.0, 1500.0, STEP);
			/* oil boils on what is hotter than some 350 degrees Celsius */
			boil (studio, lrg_changing_get_temperature (blade->steel, 0.0) > 620.0 ? BLADE_LONG * BLADE_WIDE * BLADE_THICK * 7800.0 * (before - lrg_changing_get_heat (blade->steel)) : 0.0);
		}
		break;
	case TEMPER:
		/* on a plate that is slowly made hotter, up to 320 degrees Celsius */
		smithy->faster = 240.0;
		treat (blade->steel, 293.15 + (593.0 - 293.15) * CLAMP (smithy->in_part / 10.0, 0.0, 1.0), 90.0, smithy->faster * STEP);
		break;
	case BEND:
	default:
		bend_blades (studio);
		break;
	}
	if (smithy->part != BEND)
		carry (smithy);
	draw_boiling (studio);
	if (studio->mixer != NULL)
	{
		const gfloat trough[3] = { 0.5f, OIL, 0.0f };
		const guint  picture = smithy->sounded++;

		if (smithy->part <= QUENCH)
			crackle (studio);
		if (smithy->part <= QUENCH && picture % 6u == 0)
			breathe (studio, 80.0, 500.0, 0.012, -0.42f, 0.0f);
		if (smithy->part == TEMPER)
			tick (studio, 293.15 + 300.0 * CLAMP (smithy->in_part / 10.0, 0.0, 1.0));
		if (smithy->part == TEMPER && picture % 6u == 0)
			breathe (studio, 700.0, 4000.0, 0.004, 0.0f, -0.2f);
		if (smithy->part == QUENCH && picture % 6u == 0)
		{
			gfloat s[RATE / 10u];

			lrg_liquid_sound_render (smithy->hiss, FALSE, s, G_N_ELEMENTS (s));
			emit (studio, lrg_air_pulse_new (LRG_AIR_PULSE_CONTACT, s, G_N_ELEMENTS (s), trough, lrg_world3d_get_fixed_time (studio->world)));
		}
	}
	{
		guint i;

		for (i = 0; i < 3; i++)
			color_blade (&smithy->blades[i]);
	}
	/* what glows lights what is near it */
	heat = CLAMP ((lrg_changing_get_temperature (blade->steel, 0.0) - 850.0) / 250.0, 0.0, 1.0);
	lrg_entity3d_get_position (blade->entity, at);
	at[0] += 0.15f;
	at[1] += 0.05f;
	lrg_entity3d_set_position (lrg_component_get_entity (LRG_COMPONENT (smithy->glow)), at);
	g_object_set (smithy->glow, "intensity", (gfloat) (1.6 * heat * heat), NULL);
	{
		const gfloat flicker = 1.0f + 0.06f * sinf (17.0f * (gfloat) studio->time) + 0.05f * sinf (29.3f * (gfloat) studio->time);

		if (smithy->part <= QUENCH)
			g_object_set (smithy->fire, "intensity", 0.6f * flicker, NULL);
		lrg_material_set_emission_color (smithy->embers[0], 1.0f, 0.13f, 0.015f);
		lrg_material_set_emission_strength (smithy->embers[0], 0.24f * flicker);
		lrg_material_set_emission_color (smithy->embers[1], 1.0f, 0.07f, 0.008f);
		lrg_material_set_emission_strength (smithy->embers[1], 0.08f * (2.0f - flicker));
	}
	smithy->in_part += STEP;
	lrg_world3d_step (studio->world, (gfloat) STEP);
}

static void
look_blade (Studio *studio,
            gfloat *eye,
            gfloat *target,
            gfloat *fov)
{
	Smithy      *smithy = studio->own;
	const gfloat s = (gfloat) CLAMP (smithy->in_part / 12.0, 0.0, 1.0);

	switch (smithy->part)
	{
	case HEAT:
	case QUENCH:
	{
		const gfloat over = smithy->part == QUENCH ? (gfloat) CLAMP (smithy->in_part / 0.9, 0.0, 1.0) : 0.0f;
		const gfloat f = over * over * (3.0f - 2.0f * over);

		eye[0] = -0.40f + 0.84f * f;
		eye[1] = 0.33f - 0.06f * f;
		eye[2] = 0.58f;
		target[0] = -0.42f + 0.90f * f;
		target[1] = -0.05f - 0.03f * f;
		target[2] = 0.0f;
		*fov = 42.0f;
		break;
	}
	case TEMPER:
		eye[0] = 0.10f - 0.06f * s;
		eye[1] = 0.17f;
		eye[2] = 0.40f;
		target[0] = 0.0f;
		target[1] = -0.115f;
		target[2] = 0.0f;
		*fov = 40.0f;
		break;
	case BEND:
	default:
		eye[0] = -0.62f;
		eye[1] = 0.36f;
		eye[2] = 0.70f;
		target[0] = 0.03f;
		target[1] = 0.115f;
		target[2] = 0.0f;
		*fov = 42.0f;
		break;
	}
}

static void
write_blade (Studio *studio)
{
	Smithy      *smithy = studio->own;
	const Blade *blade = &smithy->blades[2];
	const gdouble kelvin = lrg_changing_get_temperature (blade->steel, 0.0);

	draw_ground (studio, 50.0f, 46.0f, 1820.0f, smithy->faster > 1.0 && smithy->part != BEND ? 134.0f : 88.0f);
	draw_ground (studio, 50.0f, 884.0f, 900.0f, 148.0f);
	switch (smithy->part)
	{
	case HEAT:
		write_text (studio, TRUE, 80.0f, 64.0f, white, "A knife of plain steel, made cherry red");
		break;
	case QUENCH:
		write_text (studio, TRUE, 80.0f, 64.0f, white, smithy->in_part < 2.2 ? "Into the oil" :
		            lrg_changing_get_share (blade->steel, "martensite", -1.0) < 0.5 ? "It must be cold before it can be hard" : "Hard as glass, and as brittle");
		break;
	case TEMPER:
		write_text (studio, TRUE, 80.0f, 64.0f, white, "Rubbed bright and warmed until it turns blue");
		break;
	case BEND:
	default:
		write_text (studio, TRUE, 80.0f, 64.0f, white, smithy->in_part < 3.0 ? "Three alike, but for what was done to them" :
		            smithy->in_part < 10.0 ? "Bent round the same block" : "And let go");
	}
	if (smithy->part != BEND)
	{
		static const struct { const gchar *phase; const gchar *name; } phases[] = {
			{ "pearlite", "soft (pearlite)" }, { "austenite", "of the heat (austenite)" }, { "martensite", "hard (martensite)" }
		};
		guint i;

		write_line (studio, TRUE, 1420.0f, 64.0f, kelvin > 800.0 ? amber : white, "%.0f \302\260C", kelvin - 273.15);
		for (i = 0; i < 3; i++)
		{
			const gfloat  y = 900.0f + 44.0f * (gfloat) i;
			const gdouble share = lrg_changing_get_share (blade->steel, phases[i].phase, -1.0);

			write_line (studio, FALSE, 80.0f, y, white, "%s", phases[i].name);
			draw_bar (studio, 400.0f, y + 6.0f, 360.0f, 20.0f, share, amber);
			write_line (studio, FALSE, 780.0f, y, white, "%.0f %%", 100.0 * share);
		}
		if (smithy->faster > 1.0)
			write_line (studio, FALSE, 1420.0f, 132.0f, grey, "%.0f times as fast", smithy->faster);
		write_line (studio, FALSE, 1420.0f, 988.0f, white, "%.0f Vickers", lrg_changing_ask (blade->steel, "hardness", 0.0) / 9.80665e6);
	}
	else
	{
		static const gchar *const names[] = { "near: cooled in air", "middle: quenched", "far: quenched and tempered" };
		guint                     i;

		for (i = 0; i < 3; i++)
		{
			const Blade *one = &smithy->blades[i];
			const gfloat y = 900.0f + 44.0f * (gfloat) i;
			const gchar *how = "";

			if (one->snapped >= 0)
				how = ", snapped";
			else if (smithy->in_part > 10.8)
				how = fabs (one->curve[4]) * BLOCK > 0.3 ? ", stays bent" : ", springs back";
			write_line (studio, FALSE, 80.0f, y, one->snapped >= 0 ? red : white, "%s, %.0f Vickers%s", names[i], lrg_changing_ask (one->steel, "hardness", 0.0) / 9.80665e6, how);
		}
		write_line (studio, FALSE, 1330.0f, 1000.0f, grey, "%.0f dB is full volume", studio->scene->loud);
	}
}

static void
close_blade (Studio *studio)
{
	Smithy *smithy = studio->own;
	guint   i;
	guint   j;

	for (i = 0; i < 3; i++)
	{
		g_clear_object (&smithy->blades[i].steel);
		g_clear_object (&smithy->blades[i].bright);
		g_clear_object (&smithy->embers[i]);
		for (j = 0; j < JOINTS; j++)
			lrg_section_free (smithy->blades[i].strips[j]);
	}
	for (i = 0; i < PUFFS; i++)
		g_clear_object (&smithy->puffs[i].look);
	g_clear_object (&smithy->hiss);
	g_free (smithy);
}

static const Scene scenes[] = {
	{ "straps", 35.5, 167.0, 80.0, open_straps, step_straps, look_straps, write_straps, close_straps },
	{ "planks", 53.0, 119.0, 0.0, open_planks, step_planks, look_planks, write_planks, close_planks },
	{ "blade", 51.0, 104.0, 0.0, open_blade, step_blade, look_blade, write_blade, close_blade }
};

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
	if (g_getenv ("MAKING_SOUNDS") != NULL && most > 1.0)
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
	const gfloat                       none[3] = { 0.0f, 0.0f, 0.0f };

	studio->maps = maps;
	/* nothing of this happens in a level that does not ask for it */
	{
		g_autoptr(GError) error = NULL;

		if (!lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "joints: { strap-creaks: 0.1 }, change: on", &error))
			g_error ("%s", error->message);
	}
	studio->world = lrg_world3d_new ();
	(void) lrg_dynamics_world_set_gravity (lrg_world3d_ensure_physics (studio->world), none, NULL);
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
	studio->scene->open (studio);
	g_signal_connect (lrg_air_sound_bus_get (studio->world), "sound", G_CALLBACK (on_sound), studio);
	studio->ear = add_entity (studio, NULL, "Ears", 0.0f, 1.0f, 0.0f);
	lrg_world3d_set_audio_listener (studio->world, studio->ear);
	if (!hears)
		return;
	/* the rooms are heard, too: walls send back what they are made of */
	g_object_set (air, "flow", FALSE, "smoke", FALSE, NULL);
	studio->air = air;
	studio->contacts = contacts;
	listen_to_contacts (studio, TRUE);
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
	const gdouble      gain = pow (10.0, 0.05 * (WIDE - studio->scene->loud)) * fade;
	guint              i;

	g_array_set_size (sound, at + RATE / 60u * 2u);
	for (i = 0; i < RATE / 60u * 2u && i < n; i++)
	{
		gdouble x = gain * part[i];
		guint   k;

		for (k = 0; k < 2 && studio->scene->low > 0.0; k++)
		{
			gdouble *kept = &studio->kept[i % 2u][k];

			*kept += (1.0 - exp (-2.0 * G_PI * studio->scene->low / RATE)) * (x - *kept);
			x -= *kept;
		}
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
     gdouble      until)
{
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(GrlRenderTexture)   canvas = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(GArray)             sound = g_array_new (FALSE, TRUE, sizeof (gfloat));
	g_autofree gchar             *maps = g_dir_make_tmp ("lrg-making-XXXXXX", NULL);
	g_autofree gchar             *silent = film != NULL ? g_strconcat (film, ".pictures.mp4", NULL) : NULL;
	g_autofree gchar             *heard = keep_sound != NULL ? g_strdup (keep_sound) : film != NULL ? g_strconcat (film, ".wav", NULL) : NULL;
	const gboolean                live = film == NULL && pictures == NULL && keep_sound == NULL;
	const gboolean                draws = live || film != NULL || pictures != NULL;
	const guint                   last = (guint) (MIN (until, studio->scene->length) * 60.0);
	FILE                         *pipe = NULL;
	gdouble                       spent[2] = { 0.0, 0.0 };
	guint                         drawn = 0;
	guint                         frame;

	SetTraceLogLevel (LOG_WARNING);
	if (draws)
	{
		if (!live)
			SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (live ? studio->width : 640, live ? studio->height : 360, "making");
		if (!IsWindowReady ())
		{
			g_printerr ("making: no window\n");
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
		studio->scene->step (studio);
		studio->time += STEP;
		studio->scene->look (studio, eye, target, &fov);
		lrg_entity3d_set_position (studio->ear, eye);
		if (studio->mixer != NULL)
		{
			if (shown)
				hear (studio, sound, CLAMP (MIN (studio->time, studio->scene->length - studio->time) / 0.3, 0.0, 1.0));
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
					g_autofree gchar *path = g_strdup_printf ("%s/%s-%02u.png", pictures, studio->scene->name, frame / 60u);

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
	if (heard != NULL && !mute && !save_sound (heard, sound, studio->scene->loud))
		g_printerr ("making: cannot write %s\n", heard);
	if (pipe != NULL)
	{
		if (pclose (pipe) != 0 || (mute ? rename (silent, film) != 0 : !join_sound (silent, heard, film)))
			g_printerr ("making: the pictures are in %s and the sound in %s\n", silent, heard);
		else if (!mute)
		{
			(void) remove (silent);
			if (keep_sound == NULL)
				(void) remove (heard);
		}
	}
	if (renderer != NULL)
		lrg_world3d_renderer_release (renderer);
	studio->scene->close (studio);
	g_clear_object (&studio->world);
	g_clear_object (&studio->mixer);
	g_clear_object (&studio->wood);
	for (frame = 0; frame < 3; frame++)
		g_clear_object (&studio->woods[frame]);
	g_clear_object (&studio->metal);
	g_clear_object (&studio->stone);
	{
		/* the maps were for this run only */
		static const gchar *const files[] = { "wood-albedo.png", "wood-normal.png", "wood-orm.png", "metal-albedo.png", "metal-normal.png", "metal-orm.png",
		                                      "stone-albedo.png", "stone-normal.png", "stone-orm.png", "webbing.png", "plates.png", "smoke.png" };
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
	g_autoptr(GOptionContext) context = g_option_context_new ("- what holds, and what becomes of it");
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
		{ "scene", 's', 0, G_OPTION_ARG_STRING, &name, "straps, planks or blade (straps)", "NAME" },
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
	g_option_context_set_description (context, "Examples:\n  making --scene planks\n  making --scene straps --film /tmp/straps.mp4\n  making --scene blade --pictures /tmp/blade\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("making: %s\n", error->message);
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
	studio.scene = &scenes[0];
	for (i = 0; i < G_N_ELEMENTS (scenes); i++)
		if (g_strcmp0 (name, scenes[i].name) == 0)
			studio.scene = &scenes[i];
	if (name != NULL && g_strcmp0 (name, studio.scene->name) != 0)
	{
		g_printerr ("making: there is no scene \"%s\"\n", name);
		return 2;
	}
	return run (&studio, film, sound, pictures, mute, from, until);
}
