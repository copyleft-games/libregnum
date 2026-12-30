/* lrg-chain-look.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A ladder chain: a ring of links on each sidewall and rungs of links over the tread.  Each
 * link is a bent wire, every other one turned by a quarter.  The mesh does not bend with the
 * tire: where that is flat, the links are in the snow.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <raylib.h>

#include "lrg-chain-look-private.h"
#include "../graphics/lrg-material.h"
#include "../world3d/lrg-entity3d.h"

/* guesses from pictures of chains for cars; larger tires have larger links */
#define LINK        0.11f       /* length of a link, by the radius of the tire */
#define BROAD       0.62f       /* width of a link, by its length */
#define WIRE        0.085f      /* radius of its wire, by its length */
#define PITCH       0.72f       /* from link to link, by the length of one */
#define RUNG        0.62f       /* from rung to rung, by the radius of the tire */
#define ROUND       10u         /* corners of a link, of its wire */
#define SIDES       5u

struct _LrgChainLook
{
	GrlMesh     *mesh;
	LrgMaterial *steel;
	LrgBoundingBox3D box;
	gfloat       is[4];         /* radius, width, rim and twin that it was made for */
};

LrgChainLook *
_lrg_chain_look_new (void)
{
	return g_new0 (LrgChainLook, 1);
}

void
_lrg_chain_look_free (LrgChainLook *self)
{
	if (self == NULL)
		return;
	g_clear_object (&self->mesh);
	g_clear_object (&self->steel);
	g_free (self);
}

static void
cross (const gfloat *a,
       const gfloat *b,
       gfloat       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

/* One link round @middle: @along the chain and @across it, both of length 1. */
static void
add_link (const gfloat *middle,
          const gfloat *along,
          const gfloat *across,
          gfloat        size,
          GArray       *at,
          GArray       *normals,
          GArray       *faces)
{
	const guint  first = at->len / 3;
	const gfloat half = 0.5f * size * (1.0f - BROAD);
	const gfloat bend = 0.5f * size * BROAD - WIRE * size;
	gfloat       up[3];
	guint        i, j, k;

	cross (along, across, up);
	for (i = 0; i < ROUND; i++)
	{
		const gfloat turn = 2.0f * (gfloat) G_PI * ((gfloat) i + 0.5f) / (gfloat) ROUND;
		const gfloat c = cosf (turn), s = sinf (turn);

		for (j = 0; j < SIDES; j++)
		{
			const gfloat round = 2.0f * (gfloat) G_PI * (gfloat) j / (gfloat) SIDES;
			gfloat       out[3], place[3];

			for (k = 0; k < 3; k++)
			{
				out[k] = cosf (round) * (c * along[k] + s * across[k]) + sinf (round) * up[k];
				place[k] = middle[k] + (c > 0.0f ? half : -half) * along[k] + bend * (c * along[k] + s * across[k]) + WIRE * size * out[k];
			}
			g_array_append_vals (at, place, 3);
			g_array_append_vals (normals, out, 3);
		}
	}
	for (i = 0; i < ROUND; i++)
		for (j = 0; j < SIDES; j++)
		{
			const guint16 a = (guint16) (first + i * SIDES + j), b = (guint16) (first + i * SIDES + (j + 1) % SIDES);
			const guint16 c = (guint16) (first + (i + 1) % ROUND * SIDES + j), d = (guint16) (first + (i + 1) % ROUND * SIDES + (j + 1) % SIDES);
			const guint16 six[6] = { a, c, b, b, c, d };

			g_array_append_vals (faces, six, 6);
		}
}

/* A rung at @turn: up one sidewall, over the tread and down the other. */
static void
add_rung (gfloat  turn,
          gfloat  low,
          gfloat  high,
          gfloat  half,
          gfloat  middle,
          gfloat  size,
          GArray *at,
          GArray *normals,
          GArray *faces)
{
	const gfloat out[3] = { cosf (turn), sinf (turn), 0.0f };
	const gfloat round[3] = { -sinf (turn), cosf (turn), 0.0f };
	const gfloat flat = 0.84f * half;       /* the shoulder is round */
	const gfloat places[4][2] = { { low, -half }, { high, -flat }, { high, flat }, { low, half } };
	gfloat       ways[3], all = 0.0f;
	guint        i, k, n;

	for (i = 0; i < 3; i++)
		all += ways[i] = hypotf (places[i + 1][0] - places[i][0], places[i + 1][1] - places[i][1]);
	n = MAX ((guint) lroundf (all / (PITCH * size)), 3u);
	for (i = 0; i < n; i++)
	{
		gfloat way = all * ((gfloat) i + 0.5f) / (gfloat) n;
		gfloat point[3], along[3], across[3];
		guint  part = 0;

		while (part < 2 && way > ways[part])
			way -= ways[part++];
		way /= ways[part];
		for (k = 0; k < 3; k++)
		{
			point[k] = (places[part][0] + (places[part + 1][0] - places[part][0]) * way) * out[k];
			along[k] = (places[part + 1][0] - places[part][0]) / ways[part] * out[k];
		}
		point[2] = middle + places[part][1] + (places[part + 1][1] - places[part][1]) * way;
		along[2] = (places[part + 1][1] - places[part][1]) / ways[part];
		if ((i & 1u) != 0)
			cross (round, along, across);
		else
			memcpy (across, round, sizeof across);
		add_link (point, along, across, size, at, normals, faces);
	}
}

guint
_lrg_chain_look_build (gfloat  radius,
                       gfloat  width,
                       gfloat  rim,
                       gfloat  twin,
                       GArray *at,
                       GArray *normals,
                       GArray *faces)
{
	const gfloat size = LINK * radius;
	const gfloat thick = WIRE * size;
	const gfloat low = radius - 0.55f * (radius - rim);
	const gfloat half = 0.5f * width + 1.5f * thick;
	const guint  n_rungs = MAX ((guint) lroundf (2.0f * (gfloat) G_PI / RUNG), 6u);
	const guint  n_ring = 2u * MAX ((guint) lroundf ((gfloat) G_PI * low / (PITCH * size)), 6u);
	guint        tire, side, i;

	for (tire = 0; tire < (twin > 0.0f ? 2u : 1u); tire++)
	{
		const gfloat middle = twin > 0.0f ? (tire == 0 ? -0.5f : 0.5f) * twin : 0.0f;

		for (side = 0; side < 2; side++)
			for (i = 0; i < n_ring; i++)
			{
				const gfloat turn = 2.0f * (gfloat) G_PI * (gfloat) i / (gfloat) n_ring;
				const gfloat place[3] = { low * cosf (turn), low * sinf (turn), middle + (side == 0 ? -half : half) };
				const gfloat along[3] = { -sinf (turn), cosf (turn), 0.0f };
				const gfloat flat[3] = { cosf (turn), sinf (turn), 0.0f }, upright[3] = { 0.0f, 0.0f, 1.0f };

				add_link (place, along, (i & 1u) != 0 ? upright : flat, size, at, normals, faces);
			}
		for (i = 0; i < n_rungs; i++)
			add_rung (2.0f * (gfloat) G_PI * (gfloat) i / (gfloat) n_rungs, low, radius + thick, half, middle, size, at, normals, faces);
	}
	return faces->len / 3;
}

static gboolean
make_mesh (LrgChainLook *self)
{
	static const gfloat  one[9] = { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f };
	static const guint16 face[3] = { 0, 1, 2 };
	g_autoptr(GArray)    at = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)    normals = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)    faces = g_array_new (FALSE, FALSE, sizeof (guint16));
	const guint          n_faces = _lrg_chain_look_build (self->is[0], self->is[1], self->is[2], self->is[3], at, normals, faces);
	const gfloat         far_out = self->is[0] * (1.0f + LINK), beside = 0.5f * (self->is[1] + self->is[3]) + self->is[0] * LINK;
	Mesh                 made, *mesh;

	/* graylib takes no raylib mesh as it is: a triangle is made and filled with ours */
	self->mesh = grl_mesh_new_custom (one, 3, NULL, face, 3);
	if (self->mesh == NULL)
		return FALSE;
	memset (&made, 0, sizeof made);
	made.vertexCount = (int) (at->len / 3);
	made.triangleCount = (int) n_faces;
	made.vertices = RL_MALLOC (sizeof (float) * at->len);
	made.normals = RL_MALLOC (sizeof (float) * at->len);
	made.texcoords = RL_CALLOC (at->len / 3 * 2, sizeof (float));
	made.indices = RL_MALLOC (sizeof (unsigned short) * faces->len);
	memcpy (made.vertices, at->data, sizeof (float) * at->len);
	memcpy (made.normals, normals->data, sizeof (float) * at->len);
	memcpy (made.indices, faces->data, sizeof (unsigned short) * faces->len);
	mesh = (Mesh *) grl_mesh_get_handle (self->mesh);
	UnloadMesh (*mesh);
	*mesh = made;
	UploadMesh (mesh, FALSE);
	self->box.max.x = self->box.max.y = far_out;
	self->box.min.x = self->box.min.y = -far_out;
	self->box.max.z = beside;
	self->box.min.z = -beside;
	return TRUE;
}

void
_lrg_chain_look_collect (LrgChainLook  *self,
                         LrgComponent  *car,
                         LrgEntity3D   *tire,
                         gfloat         radius,
                         gfloat         width,
                         gfloat         rim,
                         gfloat         twin,
                         LrgRenderList *list)
{
	const gfloat  is[4] = { radius, width, rim, twin };
	LrgRenderItem item;

	if (!IsWindowReady ())
		return;
	if (memcmp (is, self->is, sizeof is) != 0)
	{
		g_clear_object (&self->mesh);
		memcpy (self->is, is, sizeof is);
	}
	if (self->mesh == NULL && !make_mesh (self))
		return;
	if (self->steel == NULL)
	{
		self->steel = lrg_material_new ();
		lrg_material_set_metallic (self->steel, 0.9f);
		lrg_material_set_roughness (self->steel, 0.42f);
		lrg_material_set_base_color (self->steel, 0.50f, 0.50f, 0.51f, 1.0f);
	}
	lrg_render_item_init_for_entity (&item, tire, car);
	item.kind = LRG_RENDER_ITEM_MESH;
	item.mesh = self->mesh;
	item.material = self->steel;
	lrg_material_get_base_color (self->steel, item.color);
	item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_RECEIVE_SHADOW | LRG_RENDER_ITEM_FLAG_CAST_SHADOW);
	item.sort_key = ((guint64) item.kind << 56) | ((guint64) (guintptr) self->mesh & G_GUINT64_CONSTANT (0x00ffffffffffffff));
	lrg_render_item_set_local_bounds (&item, &self->box);
	if (lrg_render_list_accepts (list, &item))
		lrg_render_list_add (list, &item);
}
