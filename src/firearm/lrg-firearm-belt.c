/* lrg-firearm-belt.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Cartridges in a row on a line that never changes: they go along it as far as the bolt pulls
 * them.  An entity stays with its cartridge from the box to the tray.  All of this is only
 * seen: nothing in the simulation reads it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "lrg-cartridge-private.h"
#include "lrg-firearm-belt-private.h"

#define FINE (12u)          /* pieces of the line from one point to the next */
#define MOST (48u)          /* cartridges that are seen */
#define OPENS (0.2)         /* of the time that hands take, for the cover: LRG_FIREARM_MOTION_COVER */

typedef struct
{
	LrgEntity3D *entity;    /* owned */
	LrgEntity3D *tip;       /* of a tracer, or NULL */
} Round;

struct _FirearmBelt
{
	LrgFirearm      *gun;
	LrgCartridgeSpec round;
	LrgActionSpec    action;
	LrgMeshData     *link;
	LrgMeshData     *tip;
	LrgMaterial     *steel;
	LrgMaterial     *paint;
	GArray          *line;  /* x, y, z and the way up to there */
	gfloat           length;
	gfloat           pitch;
	Round            rounds[MOST];
	guint            n;
	LrgEntity3D     *loose; /* the link in the tray */
};

typedef struct
{
	gfloat at[3];
	gfloat way;
} Point;

static LrgEntity3D *
make_piece (const gchar *name,
            LrgMeshData *mesh,
            LrgMaterial *material)
{
	LrgEntity3D                        *made = lrg_entity3d_new_with_name (name);
	g_autoptr(LrgMeshRendererComponent) renderer = lrg_mesh_renderer_component_new_mesh_data (mesh);

	lrg_mesh_renderer_component_set_material (renderer, G_OBJECT (material));
	lrg_entity3d_add_component (made, LRG_COMPONENT (renderer));
	return made;
}

/* a smooth line through all points (Catmull and Rom) */
static void
draw_line (FirearmBelt  *self,
           const gfloat *points,
           guint         n)
{
	Point one;
	guint i, k, s;

	memcpy (one.at, points, sizeof one.at);
	one.way = 0.0f;
	g_array_append_val (self->line, one);
	for (i = 0; i + 1u < n; i++)
	{
		const gfloat *b = points + 3u * i, *c = b + 3;

		for (s = 1; s <= FINE; s++)
		{
			const gfloat t = (gfloat) s / FINE;
			const Point  before = g_array_index (self->line, Point, self->line->len - 1u);
			gfloat       step = 0.0f;

			for (k = 0; k < 3u; k++)
			{
				/* the ends go on straight */
				const gfloat a = i > 0u ? b[(gint) k - 3] : 2.0f * b[k] - c[k];
				const gfloat d = i + 2u < n ? c[k + 3u] : 2.0f * c[k] - b[k];

				one.at[k] = 0.5f * (2.0f * b[k] + (c[k] - a) * t + (2.0f * a - 5.0f * b[k] + 4.0f * c[k] - d) * t * t + (3.0f * b[k] - a - 3.0f * c[k] + d) * t * t * t);
				step += (one.at[k] - before.at[k]) * (one.at[k] - before.at[k]);
			}
			one.way = before.way + sqrtf (step);
			g_array_append_val (self->line, one);
		}
	}
	self->length = one.way;
}

/* the place @way along the line, before its beginning too, and which way it goes there */
static void
find_place (FirearmBelt *self,
            gfloat       way,
            gfloat      *at,
            gfloat      *along)
{
	const Point *a, *b;
	gfloat       size;
	guint        i = 1;
	guint        k;

	while (i + 1u < self->line->len && g_array_index (self->line, Point, i).way < way)
		i++;
	a = &g_array_index (self->line, Point, i - 1u);
	b = &g_array_index (self->line, Point, i);
	size = MAX (b->way - a->way, 1e-6f);
	for (k = 0; k < 3u; k++)
	{
		along[k] = (b->at[k] - a->at[k]) / size;
		at[k] = a->at[k] + (way - a->way) * along[k];
	}
}

static void
put (FirearmBelt *self,
     LrgEntity3D *entity,
     gfloat       way)
{
	gfloat at[3], along[3], turn[3] = { 0.0f, 0.0f, 0.0f };

	find_place (self, way, at, along);
	/* a link holds what is nearer to the gun: its +X looks back along the line */
	turn[2] = atan2f (-along[1], -along[0]);
	lrg_entity3d_set_position (entity, at);
	lrg_entity3d_set_rotation_euler (entity, turn);
}

FirearmBelt *
_lrg_firearm_belt_new (LrgEntity3D  *root,
                       LrgFirearm   *gun,
                       const gfloat *points,
                       guint         n,
                       LrgMaterial  *brass,
                       LrgMaterial  *copper)
{
	FirearmBelt            *self = g_new0 (FirearmBelt, 1);
	LrgCartridge           *cartridge = lrg_firearm_get_cartridge (gun);
	g_autoptr(LrgMeshData)  shell = lrg_cartridge_make_mesh (cartridge, LRG_CARTRIDGE_PIECE_CASE);
	g_autoptr(LrgMeshData)  bullet = lrg_cartridge_make_mesh (cartridge, LRG_CARTRIDGE_PIECE_BULLET);
	guint                   i;

	self->gun = g_object_ref (gun);
	lrg_cartridge_get_spec (cartridge, &self->round);
	lrg_firearm_get_action (gun, &self->action);
	self->pitch = (gfloat) (LRG_BELT_PITCH * self->round.case_width);
	self->link = lrg_cartridge_make_mesh (cartridge, LRG_CARTRIDGE_PIECE_LINK);
	self->tip = lrg_cartridge_make_mesh (cartridge, LRG_CARTRIDGE_PIECE_TIP);
	self->steel = lrg_material_new ();
	lrg_material_set_base_color (self->steel, 0.16f, 0.16f, 0.165f, 1.0f);
	lrg_material_set_metallic (self->steel, 0.9f);
	lrg_material_set_roughness (self->steel, 0.45f);
	self->paint = lrg_material_new ();
	lrg_material_set_base_color (self->paint, 0.85f, 0.20f, 0.03f, 1.0f);
	lrg_material_set_roughness (self->paint, 0.5f);
	self->line = g_array_new (FALSE, FALSE, sizeof (Point));
	draw_line (self, points, n);
	self->n = MIN (MIN ((guint) (self->length / self->pitch) + 2u, MOST), self->action.capacity);
	for (i = 0; i < self->n; i++)
	{
		Round                 *one = &self->rounds[i];
		g_autoptr(LrgEntity3D) a = shell != NULL ? make_piece ("Case", shell, brass) : NULL;
		g_autoptr(LrgEntity3D) b = bullet != NULL ? make_piece ("Bullet", bullet, copper) : NULL;
		g_autoptr(LrgEntity3D) c = make_piece ("Link", self->link, self->steel);
		g_autoptr(LrgEntity3D) d = _lrg_firearm_belt_make_tip (self);

		one->entity = lrg_entity3d_new_with_name ("Belt cartridge");
		if (a != NULL)
			lrg_entity3d_add_child (one->entity, a);
		if (b != NULL)
			lrg_entity3d_add_child (one->entity, b);
		lrg_entity3d_add_child (one->entity, c);
		if (d != NULL)
			lrg_entity3d_add_child (one->entity, d);
		one->tip = d;
		lrg_entity3d_set_visible (one->entity, FALSE);
		lrg_entity3d_add_child (root, one->entity);
	}
	self->loose = make_piece ("Loose link", self->link, self->steel);
	lrg_entity3d_set_visible (self->loose, FALSE);
	lrg_entity3d_add_child (root, self->loose);
	return self;
}

static void
take_away (LrgEntity3D *entity)
{
	if (lrg_entity3d_get_parent (entity) != NULL)
		lrg_entity3d_remove_child (lrg_entity3d_get_parent (entity), entity);
	g_object_unref (entity);
}

void
_lrg_firearm_belt_free (FirearmBelt *self)
{
	guint i;

	for (i = 0; i < self->n; i++)
		take_away (self->rounds[i].entity);
	take_away (self->loose);
	g_array_unref (self->line);
	g_clear_pointer (&self->link, lrg_mesh_data_free);
	g_clear_pointer (&self->tip, lrg_mesh_data_free);
	g_object_unref (self->steel);
	g_object_unref (self->paint);
	g_object_unref (self->gun);
	g_free (self);
}

LrgEntity3D *
_lrg_firearm_belt_make_tip (FirearmBelt *self)
{
	return self->tip != NULL ? make_piece ("Tip", self->tip, self->paint) : NULL;
}

LrgEntity3D *
_lrg_firearm_belt_make_link (FirearmBelt *self,
                             gfloat      *width,
                             gfloat      *length)
{
	LrgEntity3D            *made = lrg_entity3d_new_with_name ("Link");
	g_autoptr(LrgEntity3D)  piece = make_piece ("Piece", self->link, self->steel);
	gfloat                  low[3], high[3], middle[3];

	if (!lrg_mesh_data_get_bounds (self->link, low, high))
		memset (low, 0, sizeof low), memset (high, 0, sizeof high);
	*width = high[1] - low[1];
	*length = high[2] - low[2];
	/* as a case that lies in it: its head at the origin */
	middle[0] = -0.5f * (low[0] + high[0]);
	middle[1] = -0.5f * (low[1] + high[1]);
	middle[2] = -high[2];
	lrg_entity3d_set_position (piece, middle);
	lrg_entity3d_add_child (made, piece);
	return made;
}

void
_lrg_firearm_belt_pose (FirearmBelt            *self,
                        const LrgActionReading *now,
                        gboolean                hidden)
{
	guint  left = now->magazine ? now->left : 0u;
	gfloat off = (gfloat) now->belt;
	guint  shown;
	guint  i;

	if (now->hand == LRG_ACTION_HAND_INSERT || now->hand == LRG_ACTION_HAND_DROP)
	{
		/* between the opening of the cover and its closing it is pulled in, or out */
		const gfloat part = (gfloat) CLAMP ((now->hand_part - OPENS) / (1.0 - 2.0 * OPENS), 0.0, 1.0);
		const gfloat ease = part * part * (3.0f - 2.0f * part);

		if (now->hand == LRG_ACTION_HAND_INSERT)
		{
			left = self->action.capacity;
			off = now->held_open ? 0.0f : 1.0f;
		}
		off += (now->hand == LRG_ACTION_HAND_INSERT ? 1.0f - ease : ease) * (self->length / self->pitch + 1.0f);
	}
	for (i = 0; i < self->n; i++)
		lrg_entity3d_set_visible (self->rounds[i].entity, FALSE);
	shown = hidden ? 0u : MIN (left, self->n);
	for (i = 0; i < shown; i++)
	{
		/* counted from the end of the belt, a cartridge is always the same one */
		const Round *one = &self->rounds[(left - i) % self->n];
		const gfloat way = ((gfloat) i + off) * self->pitch;

		if (way > self->length)
			break;
		put (self, one->entity, way);
		if (one->tip != NULL)
			lrg_entity3d_set_visible (one->tip, lrg_firearm_is_tracer (self->gun, left - i - 1u));
		lrg_entity3d_set_visible (one->entity, TRUE);
	}
	lrg_entity3d_set_visible (self->loose, !hidden && now->link);
	if (now->link)
		put (self, self->loose, ((now->left > 0 ? (gfloat) now->belt : 1.0f) - 1.0f) * self->pitch);
}
