/* lrg-hull-spray.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is seen of water that shoots into a hull and of a hull that falls in: sheets
 * of water from cracks that hold together for as long as LrgHullJet says, the drops
 * they burst into where they hit, mist, bubbles, foam and pieces that sink.
 *
 * Everything small is a soft quad: along its way for what is fast, for a picture
 * shows a sixtieth of a second of it, and round for mist.  What is in the hull
 * moves with it.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "../audio/lrg-audio-dsp-private.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-glsl-private.h"
#include "../graphics/lrg-light-set-private.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "lrg-hull-component-private.h"

#define MOST_DROPS   7000u
#define MOST_STREAKS 4000u         /* of them in rooms */
#define MOST_PIECES  90u
#define MOST_WAYS    20u
#define WAY_POINTS   20u
#define SHUTTER      (1.0f / 60.0f)

enum
{
	DROP_STREAK,                       /* water in the air of a room */
	DROP_MIST,
	DROP_BUBBLE,                       /* in the sea */
	DROP_FOAM
};

typedef struct
{
	gfloat p[3];
	gfloat v[3];
	gfloat size;                       /* m, half of it */
	gfloat thick;                      /* how much it hides */
	gfloat age;
	gfloat life;
	gfloat seed;
	guint8 kind;
	guint8 room;                       /* 0: in the world */
} Drop;

/* The way of one jet. */
typedef struct
{
	gfloat p[WAY_POINTS][3];           /* in the hull */
	guint  n;
	gfloat length;                     /* m of the slit */
	gfloat along[3];
	gfloat wide;                       /* m where it begins */
	gfloat breakup;
	gfloat speed;
	gfloat rate;
	gfloat hit[3];
	gfloat normal[3];                  /* of the wall there */
	gboolean wet;                      /* it goes into water */
	guint  room;
	guint  seed;
} Way;

typedef struct
{
	gfloat p[3];
	gfloat v[3];
	gfloat turn[3];                    /* axis times speed */
	gfloat m[9];                       /* how it is turned */
	gfloat size[2];
	gfloat bent;                       /* 1/m */
	gfloat thick;
	gfloat falls;                      /* m/s at which it sinks */
	gfloat shade;
} Piece;

typedef struct
{
	gfloat place[4];                   /* middle, half as wide */
	gfloat way[4];                     /* half of its length as a vector, kind */
	gfloat light[4];                   /* and how thick */
	gfloat more[4];                    /* seed, metres along, half as long, metres aside */
	gfloat away;
} Quad;

struct _HullSpray
{
	GArray    *drops;
	GArray    *pieces;
	Way        ways[MOST_WAYS];
	guint      n_ways;
	guint64    rng;
	gfloat     pose[16];
	gfloat     down[3];                /* m/s2, in the hull */
	gdouble    time;
	guint      turn;                   /* whose sixth of the drops is looked at */
	gfloat     air;                    /* m3 that are to be bubbles */
	gfloat     last[3];                /* where the hull was */
	gboolean   placed;

	gboolean   tried;
	gboolean   ok;
	Shader     shader;
	guint      vao;
	guint      vbo;
	guint      vbo_room;
	GArray    *quads;
};

static gfloat
unit (HullSpray *self)
{
	return (gfloat) lrg_dsp_rng_unit (&self->rng);
}

static gfloat
both (HullSpray *self)
{
	return 2.0f * unit (self) - 1.0f;
}

HullSpray *
_lrg_hull_spray_new (void)
{
	HullSpray *self = g_new0 (HullSpray, 1);

	self->drops = g_array_new (FALSE, TRUE, sizeof (Drop));
	self->pieces = g_array_new (FALSE, TRUE, sizeof (Piece));
	self->quads = g_array_new (FALSE, TRUE, sizeof (Quad));
	self->rng = lrg_dsp_rng_seed (7);
	lrg_math3d_identity (self->pose);
	return self;
}

void
_lrg_hull_spray_free (HullSpray *self)
{
	if (self == NULL)
		return;
	if (self->tried && IsWindowReady ())
	{
		UnloadShader (self->shader);
		rlUnloadVertexArray (self->vao);
		if (self->vbo != 0)
			rlUnloadVertexBuffer (self->vbo);
	}
	g_array_unref (self->drops);
	g_array_unref (self->pieces);
	g_array_unref (self->quads);
	g_free (self);
}

static void
add_drop (HullSpray    *self,
          guint         kind,
          guint         room,
          const gfloat *p,
          const gfloat *v,
          gfloat        size,
          gfloat        thick,
          gfloat        life)
{
	Drop drop;

	if (self->drops->len >= (room > 0 ? MOST_STREAKS : MOST_DROPS))
		return;
	memset (&drop, 0, sizeof drop);
	memcpy (drop.p, p, sizeof drop.p);
	memcpy (drop.v, v, sizeof drop.v);
	drop.size = size;
	drop.thick = thick;
	drop.life = life;
	drop.seed = 97.0f * unit (self);
	drop.kind = (guint8) kind;
	drop.room = (guint8) room;
	g_array_append_val (self->drops, drop);
}

/* ==========================================================================
 * Jets
 * ========================================================================== */

/* The wall that is nearest to a point of the hull, and the way from it into the
 * room. */
static gfloat
nearest_wall (LrgHull      *hull,
              guint         room,
              const gfloat *at,
              guint         but,
              gfloat       *out_normal)
{
	gfloat best = G_MAXFLOAT;
	guint  i;
	guint  k;

	for (i = 0; i < hull->parts->len; i++)
	{
		const HullPart *part = g_ptr_array_index (hull->parts, i);
		gfloat          u;
		gfloat          v;
		gfloat          d;

		if ((part->from != room && part->to != room) || part->broken || i + 1u == but)
			continue;
		d = _lrg_hull_find_on (part, at, &u, &v);
		if (d >= best)
			continue;
		best = d;
		_lrg_hull_way_in (part, at, out_normal);
		if (part->to != room)
			for (k = 0; k < 3; k++)
				out_normal[k] = -out_normal[k];
	}
	if (best > 1e6f)
	{
		out_normal[0] = out_normal[2] = 0.0f;
		out_normal[1] = 1.0f;
	}
	return best;
}

/* Follows a jet until it is at a wall or in the water. */
static void
follow (HullSpray        *self,
        LrgHull          *hull,
        const LrgHullJet *jet,
        Way              *way)
{
	const HullRoom *room = g_ptr_array_index (hull->rooms, jet->room - 1u);
	gfloat          p[3];
	gfloat          v[3];
	gfloat          world[3];
	gfloat          step;
	guint           i;
	guint           k;

	memset (way, 0, sizeof *way);
	_lrg_hull_to_local (hull, jet->position, p);
	for (k = 0; k < 3; k++)
	{
		world[k] = jet->position[k] + jet->direction[k];
		way->along[k] = hull->pose[4 * k] * jet->along[0] + hull->pose[4 * k + 1] * jet->along[1] + hull->pose[4 * k + 2] * jet->along[2];
	}
	_lrg_hull_to_local (hull, world, v);
	for (k = 0; k < 3; k++)
		v[k] = (v[k] - p[k]) * jet->speed;
	way->length = jet->crack > 0 ? jet->length : 0.0f;
	way->wide = MAX (0.5f * jet->width, 0.0004f);
	way->breakup = jet->breakup;
	way->speed = jet->speed;
	way->rate = jet->rate;
	way->room = jet->room;
	way->seed = jet->part * 31u + jet->crack;
	/* a tenth of a metre at a time, or what it falls in that time */
	step = CLAMP (0.1f / MAX (jet->speed, 0.2f), 0.001f, 0.06f);
	for (i = 0; i < WAY_POINTS * 4u; i++)
	{
		if (i % 4u == 0)
			memcpy (way->p[way->n++], p, sizeof p);
		for (k = 0; k < 3; k++)
		{
			p[k] += v[k] * step;
			v[k] += self->down[k] * step;
		}
		_lrg_hull_to_world (hull, p, world);
		way->wet = world[1] < room->level && room->level > room->bottom + 0.005;
		if (way->wet || (i > 1 && lrg_hull_sample (hull, world, NULL, NULL) != jet->room))
			break;
	}
	if (way->n < WAY_POINTS)
		memcpy (way->p[way->n++], p, sizeof p);
	memcpy (way->hit, p, sizeof p);
	if (way->wet)
		for (k = 0; k < 3; k++)
			way->normal[k] = -self->down[k] / MAX (sqrtf (self->down[0] * self->down[0] + self->down[1] * self->down[1] + self->down[2] * self->down[2]), 1e-6f);
	else
		(void) nearest_wall (hull, jet->room, p, 0, way->normal);
}

/* Drops where a jet hits, and the mist of what it loses. */
static void
burst (HullSpray *self,
       Way       *way,
       gfloat     dt)
{
	const gfloat power = 0.5f * way->rate * way->speed * way->speed;           /* W */
	gfloat       drops = CLAMP (900.0f * powf (way->rate, 0.6f), 30.0f, 2600.0f) * dt;
	gfloat       mist = CLAMP (3.0f * sqrtf (MAX (power, 0.0f)) / 10.0f, 0.0f, 45.0f) * dt;
	gfloat       in[3];
	gfloat       along = 0.0f;
	gfloat       size = 0.0f;
	guint        k;

	for (k = 0; k < 3; k++)
	{
		in[k] = way->hit[k] - way->p[way->n >= 2 ? way->n - 2u : 0][k];
		size += in[k] * in[k];
	}
	size = sqrtf (MAX (size, 1e-9f));
	for (k = 0; k < 3; k++)
	{
		in[k] /= size;
		along += in[k] * way->normal[k];
	}
	drops += unit (self);
	for (; drops >= 1.0f; drops -= 1.0f)
	{
		const gfloat place = way->length * 0.5f * both (self) + 0.03f * both (self);
		const gfloat fast = way->speed * (0.05f + 0.30f * powf (unit (self), 2.5f));
		gfloat       p[3];
		gfloat       v[3];
		gfloat       aside[3] = { both (self), both (self), both (self) };
		gfloat       off = aside[0] * way->normal[0] + aside[1] * way->normal[1] + aside[2] * way->normal[2];

		for (k = 0; k < 3; k++)
		{
			p[k] = way->hit[k] + way->along[k] * place + 0.012f * way->normal[k];
			/* most of it runs along the wall, away from where it came */
			v[k] = fast * (0.8f * (in[k] - along * way->normal[k]) + 0.9f * (aside[k] - off * way->normal[k])
			               + (0.15f + 0.45f * unit (self)) * way->normal[k]);
		}
		add_drop (self, DROP_STREAK, way->room, p, v, 0.0007f + 0.0018f * powf (unit (self), 3.0f), 0.8f, 1.3f);
	}
	/* what the air tears off on the way flies beside it */
	for (drops = CLAMP (260.0f * powf (way->rate, 0.6f), 12.0f, 800.0f) * dt + unit (self); drops >= 1.0f && way->n > 2; drops -= 1.0f)
	{
		const gfloat x = unit (self) * (gfloat) (way->n - 2u);
		const guint  at = (guint) x;
		const gfloat place = way->length * 0.5f * both (self);
		const gfloat fast = way->speed * (0.35f + 0.5f * unit (self));
		gfloat       p[3];
		gfloat       v[3];

		for (k = 0; k < 3; k++)
		{
			p[k] = way->p[at][k] + (x - (gfloat) at) * (way->p[at + 1u][k] - way->p[at][k]) + way->along[k] * place;
			v[k] = fast * (in[k] + 0.09f * both (self));
		}
		add_drop (self, DROP_STREAK, way->room, p, v, 0.0006f + 0.0009f * unit (self), 0.45f, 0.5f);
	}
	mist += unit (self);
	for (; mist >= 1.0f; mist -= 1.0f)
	{
		/* at the wall, and along the way once it has come apart */
		const gfloat place = way->length * 0.5f * both (self);
		const guint  at = unit (self) < 0.7f ? way->n - 1u : (guint) (unit (self) * (gfloat) (way->n - 1u));
		gfloat       p[3];
		gfloat       v[3];

		for (k = 0; k < 3; k++)
		{
			p[k] = way->p[at][k] + way->along[k] * place + 0.06f * way->normal[k] + 0.04f * both (self);
			v[k] = 1.2f * way->normal[k] + 0.9f * both (self) + 0.02f * way->speed * in[k];
		}
		add_drop (self, DROP_MIST, way->room, p, v, 0.05f + 0.05f * unit (self), 0.32f, 1.4f + 1.6f * unit (self));
	}
}

/* ==========================================================================
 * Outside
 * ========================================================================== */

/* Air that leaves into the sea: m3 of it there. */
static void
bubble (HullSpray    *self,
        const gfloat *at,
        gfloat        volume,
        gfloat        spread,
        gfloat        speed,
        gfloat        dt)
{
	/* what is seen of it: caps of some centimetres (Clift, Grace and Weber 1978),
	 * and no more than can be told apart */
	const gfloat most = 900.0f * dt + unit (self);
	guint        i;
	guint        k;

	self->air = MIN (self->air + volume, 0.05f);
	for (i = 0; (gfloat) (i + 1u) <= most && self->air > 0.0f; i++)
	{
		const gfloat r = 0.004f + 0.026f * powf (unit (self), 2.0f);
		const gfloat a = 6.2832f * unit (self);
		const gfloat z = both (self);
		const gfloat ring = sqrtf (1.0f - z * z);
		const gfloat way[3] = { ring * cosf (a), z, ring * sinf (a) };
		const gfloat out = powf (unit (self), 0.33f);
		gfloat       p[3];
		gfloat       v[3];

		if (self->air < 4.19f * r * r * r)
			break;
		self->air -= 4.19f * r * r * r;
		for (k = 0; k < 3; k++)
		{
			p[k] = at[k] + spread * out * way[k];
			v[k] = speed * (0.6f * way[k] + 0.6f * both (self));
		}
		add_drop (self, DROP_BUBBLE, 0, p, v, r, 1.0f, 9.0f + 5.0f * unit (self));
	}
}

static void
turn_piece (Piece  *piece,
            gfloat  dt)
{
	const gfloat *w = piece->turn;
	guint         k;

	for (k = 0; k < 3; k++)
	{
		gfloat *a = piece->m + 3u * k;
		const gfloat d[3] = { w[1] * a[2] - w[2] * a[1], w[2] * a[0] - w[0] * a[2], w[0] * a[1] - w[1] * a[0] };
		gfloat       length;

		a[0] += d[0] * dt;
		a[1] += d[1] * dt;
		a[2] += d[2] * dt;
		length = MAX (sqrtf (a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), 1e-6f);
		a[0] /= length;
		a[1] /= length;
		a[2] /= length;
	}
}

/* The cloud and the pieces of a shell whose walls have met. */
void
_lrg_hull_spray_implode (HullSpray      *self,
                         LrgHull        *hull,
                         const HullPart *part)
{
	const LrgHullWall *w = &part->wall;
	const gboolean     brittle = w->material.stretch <= 0.0;
	const gfloat       r = (gfloat) w->radius;
	const gfloat       length = w->shape == LRG_HULL_CYLINDER ? (gfloat) w->width : 2.0f * r;
	const guint        n_pieces = brittle ? 60u : 26u;
	guint              i;
	guint              k;

	/* nobody is in the room any more, nor is its air */
	for (i = 0; i < self->drops->len;)
		if (g_array_index (self->drops, Drop, i).room == part->to)
			g_array_remove_index_fast (self->drops, i);
		else
			i++;
	/* foam and bubbles, thrown out by the water that comes back */
	for (i = 0; i < 1100; i++)
	{
		const gfloat u = 0.5f * both (self) * length * 0.9f;
		const gfloat turn = 6.2832f * unit (self);
		const gfloat out = powf (unit (self), 0.5f);
		const gfloat fast = 14.0f * out * (0.3f + unit (self));
		const gfloat local[3] = { r * 0.5f * out * cosf (turn), u, r * 0.5f * out * sinf (turn) };
		const gfloat away[3] = { local[0] + fast * cosf (turn), local[1] + 4.0f * both (self), local[2] + fast * sinf (turn) };
		gfloat       in_hull[2][3];
		gfloat       p[3];
		gfloat       q[3];

		lrg_math3d_transform_point (part->matrix, local, in_hull[0]);
		lrg_math3d_transform_point (part->matrix, away, in_hull[1]);
		_lrg_hull_to_world (hull, in_hull[0], p);
		_lrg_hull_to_world (hull, in_hull[1], q);
		for (k = 0; k < 3; k++)
			q[k] -= p[k];
		if (i % 5u == 0)
			add_drop (self, DROP_FOAM, 0, p, q, 0.10f + 0.22f * r * unit (self), 0.55f, 3.5f + 5.0f * unit (self));
		else
			add_drop (self, DROP_BUBBLE, 0, p, q, 0.004f + 0.035f * powf (unit (self), 3.0f), 1.0f, 8.0f + 8.0f * unit (self));
	}
	for (i = 0; i < n_pieces && self->pieces->len < MOST_PIECES; i++)
	{
		const gfloat u = both (self) * 0.45f * length;
		const gfloat turn = 6.2832f * unit (self);
		const gfloat fast = 6.0f + 8.0f * unit (self);
		const gfloat local[3] = { 0.6f * r * cosf (turn), u, 0.6f * r * sinf (turn) };
		const gfloat away[3] = { local[0] + fast * cosf (turn), local[1] + 2.0f * both (self), local[2] + fast * sinf (turn) };
		gfloat       in_hull[2][3];
		Piece        piece;
		gfloat       area;

		memset (&piece, 0, sizeof piece);
		lrg_math3d_transform_point (part->matrix, local, in_hull[0]);
		lrg_math3d_transform_point (part->matrix, away, in_hull[1]);
		_lrg_hull_to_world (hull, in_hull[0], piece.p);
		_lrg_hull_to_world (hull, in_hull[1], piece.v);
		for (k = 0; k < 3; k++)
		{
			piece.v[k] -= piece.p[k];
			piece.turn[k] = 5.0f * both (self);
			piece.m[3u * k] = both (self);
			piece.m[3u * k + 1u] = both (self);
			piece.m[3u * k + 2u] = both (self);
		}
		/* long ones along the fibres, scraps of steel */
		piece.size[0] = (brittle ? 0.06f + 0.5f * powf (unit (self), 3.0f) : 0.04f + 0.18f * powf (unit (self), 3.0f)) * r;
		piece.size[1] = piece.size[0] * (brittle ? 0.15f + 0.25f * unit (self) : 0.4f + 0.6f * unit (self));
		piece.bent = 1.0f / r * (brittle ? 0.8f : 2.5f * both (self));
		piece.thick = (gfloat) w->thickness * (brittle ? 0.2f + 0.2f * unit (self) : 1.0f);
		piece.shade = brittle ? 0.05f + 0.05f * unit (self) : 0.10f + 0.28f * powf (unit (self), 2.0f);
		area = 1.2f * 1025.0f;
		piece.falls = sqrtf (2.0f * (gfloat) MAX (w->material.density - 1025.0, 50.0) * piece.thick * 9.81f / area);
		turn_piece (&piece, 0.0f);
		g_array_append_val (self->pieces, piece);
	}
}

static void
turn_out (HullSpray    *self,
          const gfloat *v,
          gfloat       *out)
{
	const gfloat *m = self->pose;
	guint         k;

	for (k = 0; k < 3; k++)
		out[k] = m[k] * v[0] + m[4 + k] * v[1] + m[8 + k] * v[2];
}

/* The sea where a hull goes through its surface: foam round about, and drops when it
 * is fast. */
static void
wash (HullSpray *self,
      LrgHull   *hull,
      gfloat     dt)
{
	gfloat v[3];
	gfloat speed = 0.0f;
	guint  i;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		v[k] = self->placed ? (hull->pose[12 + k] - self->last[k]) / dt : 0.0f;
		self->last[k] = hull->pose[12 + k];
		speed += v[k] * v[k];
	}
	self->placed = TRUE;
	speed = sqrtf (speed);
	/* nothing that is put somewhere else makes waves */
	if (!(speed > 0.15f && speed < 40.0f) || fabs (hull->pose[13] - hull->surface) > 60.0)
		return;
	for (i = 0; i < 48; i++)
	{
		const HullPart *part = hull->parts->len > 0 ? g_ptr_array_index (hull->parts, (guint) (unit (self) * (gfloat) hull->parts->len) % hull->parts->len) : NULL;
		gfloat          local[3];
		gfloat          p[3];
		gfloat          way[3];
		gfloat          out[3];
		gfloat          q[3];

		if (part == NULL || part->from != LRG_HULL_SEA)
			continue;
		_lrg_hull_point_on (part, part->share < 0.75 ? 0.5 + 0.5 * unit (self) : unit (self), unit (self), local);
		_lrg_hull_to_world (hull, local, p);
		if (fabs (p[1] - hull->surface) > 0.12 + 0.1 * speed)
			continue;
		_lrg_hull_way_in (part, local, way);
		turn_out (self, way, out);
		for (k = 0; k < 3; k++)
			q[k] = 0.35f * v[k] - (0.3f + 0.5f * speed * unit (self)) * out[k] + 0.2f * both (self);
		q[1] = 0.0f;
		p[1] = (gfloat) hull->surface + 0.03f;
		if (unit (self) < MIN (0.5f * speed, 0.9f) * dt * 60.0f)
			add_drop (self, DROP_FOAM, 0, p, q, 0.07f + 0.12f * unit (self), 0.35f, 2.0f + 2.5f * unit (self));
		if (speed > 0.8f && unit (self) < 0.6f * dt * 60.0f)
		{
			q[1] = speed * (0.5f + 1.1f * unit (self));
			add_drop (self, DROP_STREAK, 0, p, q, 0.004f + 0.008f * unit (self), 0.7f, 1.5f);
		}
	}
}

/* Pieces, as a mesh in the space of the hull. */
LrgMeshData *
_lrg_hull_spray_make_pieces (HullSpray *self,
                             LrgHull   *hull)
{
	LrgMeshData      *mesh = lrg_mesh_data_new ();
	g_autoptr(GArray) tints = g_array_new (FALSE, FALSE, sizeof (gfloat));
	guint             n;

	for (n = 0; n < self->pieces->len; n++)
	{
		const Piece *piece = &g_array_index (self->pieces, Piece, n);
		const gfloat *a = piece->m;
		gfloat        b[3];
		gfloat        c[3];
		gfloat        length;
		guint         first[2];
		guint         side;
		guint         i;
		guint         j;
		guint         k;

		/* a, b along it, c through it */
		c[0] = a[1] * a[5] - a[2] * a[4];
		c[1] = a[2] * a[3] - a[0] * a[5];
		c[2] = a[0] * a[4] - a[1] * a[3];
		length = MAX (sqrtf (c[0] * c[0] + c[1] * c[1] + c[2] * c[2]), 1e-6f);
		for (k = 0; k < 3; k++)
			c[k] /= length;
		b[0] = c[1] * a[2] - c[2] * a[1];
		b[1] = c[2] * a[0] - c[0] * a[2];
		b[2] = c[0] * a[1] - c[1] * a[0];
		for (side = 0; side < 2; side++)
			for (i = 0; i < 5; i++)
				for (j = 0; j < 3; j++)
				{
					/* paint on some of it, bare and burnt where it was torn */
					const gfloat own = 97.0f * piece->shade;
					const gfloat bare = 0.75f + 0.25f * sinf (own + 2.0f * (gfloat) i + 3.0f * (gfloat) j);
					const gfloat tint[4] = { piece->shade * bare, piece->shade * bare * 0.93f, piece->shade * bare * 0.84f, 1.0f };
					/* its edge is torn */
					const gfloat s = ((gfloat) i / 2.0f - 1.0f + 0.20f * sinf (own + 5.1f * (gfloat) i + 9.7f * (gfloat) j)) * piece->size[0];
					const gfloat t = ((gfloat) j - 1.0f + 0.32f * sinf (2.0f * own + 7.3f * (gfloat) i + 4.1f * (gfloat) j)) * piece->size[1]
					                 * (1.0f - 0.25f * fabsf ((gfloat) i / 2.0f - 1.0f) * (1.0f + sinf (own)));
					const gfloat u = 0.5f * piece->bent * s * s + (side == 0 ? 0.5f : -0.5f) * MAX (piece->thick, 0.004f);
					gfloat       p[3];
					gfloat       local[3];
					guint        vertex;

					for (k = 0; k < 3; k++)
						p[k] = piece->p[k] + s * a[k] + t * b[k] + u * c[k];
					_lrg_hull_to_local (hull, p, local);
					vertex = lrg_mesh_data_add_vertex (mesh, local[0], local[1], local[2]);
					g_array_append_vals (tints, tint, 4);
					if (i == 0 && j == 0)
						first[side] = vertex;
				}
		for (side = 0; side < 2; side++)
			for (i = 0; i < 4; i++)
				for (j = 0; j < 2; j++)
				{
					const guint at = first[side] + 3u * i + j;

					if (side == 0)
						lrg_mesh_data_add_quad (mesh, at, at + 3u, at + 4u, at + 1u);
					else
						lrg_mesh_data_add_quad (mesh, at, at + 1u, at + 4u, at + 3u);
				}
	}
	if (tints->len > 0)
		(void) lrg_mesh_data_set_colors (mesh, (const gfloat *) (gpointer) tints->data, tints->len);
	return mesh;
}

guint
_lrg_hull_spray_get_n_pieces (HullSpray *self)
{
	return self->pieces->len;
}

/* ==========================================================================
 * A step
 * ========================================================================== */

/* How hard the water of a room is beaten, W for each m2 of it. */
gfloat
_lrg_hull_spray_get_beat (HullSpray *self,
                          guint      room,
                          gfloat    *out_at)
{
	gfloat sum = 0.0f;
	gfloat most = 0.0f;
	guint  i;

	for (i = 0; i < self->n_ways; i++)
	{
		const Way   *way = &self->ways[i];
		const gfloat power = 0.5f * way->rate * way->speed * way->speed;

		if (way->room != room)
			continue;
		sum += power;
		if (power > most)
		{
			most = power;
			memcpy (out_at, way->hit, 3 * sizeof (gfloat));
		}
	}
	return sum;
}

void
_lrg_hull_spray_step (HullSpray *self,
                      LrgHull   *hull,
                      gfloat     dt,
                      gboolean   jets)
{
	g_autoptr(GArray) all = NULL;
	guint             i;
	guint             k;

	self->time += dt;
	self->turn++;
	memcpy (self->pose, hull->pose, sizeof self->pose);
	for (k = 0; k < 3; k++)
		self->down[k] = -(gfloat) hull->gravity * hull->pose[4 * k + 1];
	self->n_ways = 0;
	all = lrg_hull_get_jets (hull);
	for (i = 0; i < all->len && jets && self->n_ways < MOST_WAYS; i++)
	{
		const LrgHullJet *jet = &g_array_index (all, LrgHullJet, i);
		const HullRoom   *room = jet->room > 0 && jet->room <= hull->rooms->len ? g_ptr_array_index (hull->rooms, jet->room - 1u) : NULL;

		if (room == NULL || room->shape == NULL || jet->under || !(jet->rate > 1e-5f) || jet->part == 0)
			continue;
		follow (self, hull, jet, &self->ways[self->n_ways]);
		burst (self, &self->ways[self->n_ways], MIN (dt, 0.05f));
		self->n_ways++;
	}
	if (jets && dt > 0.0f)
		wash (self, hull, dt);
	/* air on its way out */
	for (i = 0; i < hull->links->len && jets; i++)
	{
		const HullLink *l = &g_array_index (hull->links, HullLink, i);
		const gdouble   gas = l->b < 0 ? l->gas[0] : l->a < 0 ? l->gas[1] : 0.0;
		gfloat          at[3];

		if (!(gas > 0.0))
			continue;
		_lrg_hull_to_world (hull, l->at, at);
		if (at[1] < hull->surface - 0.02)
			bubble (self, at, (gfloat) (gas * 287.0 * 283.0 / lrg_sea_column_get_pressure (hull->sea, hull->surface - at[1])),
			        0.03f + 0.4f * sqrtf ((gfloat) l->area), 0.9f, dt);
	}
	for (i = 0; i < self->drops->len;)
	{
		Drop        *drop = &g_array_index (self->drops, Drop, i);
		const gfloat still = drop->kind == DROP_STREAK ? 0.6f : drop->kind == DROP_MIST ? 3.0f : 5.0f;
		const gfloat keep = expf (-still * dt);
		gboolean     over;

		drop->age += dt;
		over = drop->age > drop->life;
		switch (drop->kind)
		{
		case DROP_STREAK:
		case DROP_MIST:
			for (k = 0; k < 3; k++)
				drop->v[k] = drop->v[k] * keep + (drop->room > 0 ? self->down[k] : k == 1 ? -(gfloat) hull->gravity : 0.0f) * (drop->kind == DROP_STREAK ? 1.0f : 0.03f) * dt;
			break;
		default:
			/* bubbles go up as fast as their size lets them; a ragged way */
			{
				const gfloat up = drop->kind == DROP_FOAM && drop->p[1] > hull->surface - 0.1 ? 0.0f : drop->kind == DROP_BUBBLE ? 0.22f + 0.7f * sqrtf (9.81f * drop->size) : 0.25f;

				for (k = 0; k < 3; k++)
					drop->v[k] = drop->v[k] * keep + (k == 1 ? up : 0.15f * sinf (drop->seed + 7.0f * drop->age + 2.0f * (gfloat) k)) * (1.0f - keep);
			}
			break;
		}
		for (k = 0; k < 3; k++)
			drop->p[k] += drop->v[k] * dt;
		if (drop->kind == DROP_MIST)
			drop->size += (0.16f / (1.0f + 1.5f * drop->age)) * dt;
		else if (drop->kind == DROP_FOAM)
			drop->size += 0.22f / (1.0f + drop->age) * dt;
		if (drop->room == 0 && drop->kind == DROP_FOAM)
			drop->p[1] = MIN (drop->p[1], (gfloat) hull->surface + 0.03f);
		else if (drop->room == 0 && i % 6u == self->turn % 6u && lrg_hull_sample (hull, drop->p, NULL, NULL) != 0)
			/* the hull has come where it is */
			over = TRUE;
		else if (drop->room == 0)
			over = over || (drop->kind == DROP_STREAK ? drop->p[1] < hull->surface - 0.05 : drop->p[1] > hull->surface);
		else if (drop->room <= hull->rooms->len && drop->kind == DROP_STREAK)
		{
			const HullRoom *room = g_ptr_array_index (hull->rooms, drop->room - 1u);
			gfloat          world[3];

			_lrg_hull_to_world (hull, drop->p, world);
			over = over || (world[1] < room->level && room->level > room->bottom + 0.005)
			       || lrg_hull_sample (hull, world, NULL, NULL) != drop->room;
		}
		if (over || !isfinite (drop->p[0] + drop->p[1] + drop->p[2]))
			g_array_remove_index_fast (self->drops, i);
		else
			i++;
	}
	for (i = 0; i < self->pieces->len;)
	{
		Piece       *piece = &g_array_index (self->pieces, Piece, i);
		const gfloat keep = expf (-dt * 5.0f);

		for (k = 0; k < 3; k++)
		{
			piece->v[k] = piece->v[k] * keep - (k == 1 ? piece->falls * (1.0f - keep) : 0.0f);
			piece->p[k] += piece->v[k] * dt;
			piece->turn[k] *= expf (-0.5f * dt);
		}
		turn_piece (piece, dt);
		if (!isfinite (piece->p[1]) || fabsf (piece->p[1] - self->pose[13]) > 200.0f)
			g_array_remove_index_fast (self->pieces, i);
		else
			i++;
	}
}

/* ==========================================================================
 * How it looks
 * ========================================================================== */

static const gchar spray_vs[] =
	LRG_GLSL_HEADER
	"layout(location = 0) in vec4 place;\n"
	"layout(location = 1) in vec4 way;\n"
	"layout(location = 2) in vec4 light;\n"
	"layout(location = 3) in vec4 more;\n"
	"uniform mat4 view;\n"
	"uniform mat4 projection;\n"
	"uniform float height;\n"
	"out vec2 corner;\n"
	"out float away;\n"
	"flat out vec4 lit;\n"
	"flat out vec4 how;\n"
	"flat out float stretched;\n"
	"out float aside;\n"
	"void main() {\n"
	"    int k = gl_VertexID;\n"
	"    corner = vec2(k == 1 || k == 2 || k == 4 ? 1.0 : -1.0, k == 2 || k == 4 || k == 5 ? 1.0 : -1.0);\n"
	"    vec4 c = view * vec4(place.xyz, 1.0);\n"
	"    vec3 w = mat3(view) * way.xyz;\n"
	"    float deep = max(projection[2][3] * c.z + projection[3][3], 1e-4);\n"
	"    float pixel = deep / (projection[1][1] * 0.5 * height);\n"
	/* thinner than a pixel it covers less of one */
	"    float r = max(place.w, 0.6 * pixel);\n"
	"    lit = vec4(light.rgb, light.a * min(place.w / r, 1.0));\n"
	"    how = vec4(way.w, more.x, more.y, more.z);\n"
	"    vec3 q = c.xyz;\n"
	"    if (way.w < 0.5 || way.w > 3.5) {\n"
	/* a quad along its way that looks at the eye */
	"        float flat_length = length(w.xy);\n"
	"        vec3 side = cross(w, c.xyz);\n"
	"        float size = length(side);\n"
	"        side = size > 1e-8 ? side / size : vec3(1.0, 0.0, 0.0);\n"
	"        vec3 on = length(w) > 1e-6 ? normalize(w) : vec3(0.0, 1.0, 0.0);\n"
	"        q += side * r * corner.x + (w + on * (way.w > 3.5 ? 0.0 : r)) * corner.y;\n"
	"        stretched = (length(w) + r) / r;\n"
	"    } else {\n"
	"        q.xy += corner * r;\n"
	"        stretched = 1.0;\n"
	"    }\n"
	"    aside = more.w + corner.x * r;\n"
	"    away = length(q);\n"
	"    gl_Position = projection * vec4(q, 1.0);\n"
	"}\n";

static const gchar spray_fs[] =
	LRG_GLSL_HEADER
	"in vec2 corner;\n"
	"in float away;\n"
	"flat in vec4 lit;\n"
	"flat in vec4 how;\n"
	"flat in float stretched;\n"
	"in float aside;\n"
	"uniform vec4 fog;\n"                        /* colour, 1/m */
	"uniform float linearOut;\n"
	"out vec4 finalColor;\n"
	"float hash(vec3 p) { return fract(sin(dot(p, vec3(12.9898, 78.233, 37.719))) * 43758.5453); }\n"
	"float noise(vec3 p) {\n"
	"    vec3 i = floor(p);\n"
	"    vec3 f = fract(p);\n"
	"    f = f * f * (3.0 - 2.0 * f);\n"
	"    return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),\n"
	"               mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);\n"
	"}\n"
	"void main() {\n"
	"    float r2 = dot(corner, corner);\n"
	"    vec3 c = lit.rgb;\n"
	"    float a = lit.a;\n"
	"    if (how.x < 0.5) {\n"
	/* a drop that a sixtieth of a second has drawn out */
	"        float ends = 1.0 - smoothstep(0.55, 1.0, abs(corner.y));\n"
	"        a *= (1.0 - corner.x * corner.x) * ends / (1.0 + 0.06 * stretched);\n"
	"    } else if (how.x < 1.5 || (how.x > 2.5 && how.x < 3.5)) {\n"
	"        if (r2 > 1.0) discard;\n"
	"        vec3 p = vec3(corner * 1.6, how.y);\n"
	"        float rags = 0.6 * noise(p) + 0.28 * noise(p * 2.6 + 5.0) + 0.12 * noise(p * 6.1 + 9.0);\n"
	"        float soft = (1.0 - r2) * (1.0 - r2);\n"
	"        a = 1.0 - exp(-a * soft * smoothstep(0.18, 0.80, rags + 0.25 * (1.0 - r2)) * 1.6);\n"
	"    } else if (how.x < 2.5) {\n"
	"        if (r2 > 1.0) discard;\n"
	"        float rim = smoothstep(0.55, 0.92, sqrt(r2));\n"
	"        float top = max(dot(vec3(corner, sqrt(1.0 - r2)), vec3(-0.3, 0.8, 0.5)), 0.0);\n"
	"        a *= 0.16 + 0.7 * rim * (0.4 + 0.6 * smoothstep(-0.4, 0.8, corner.y));\n"
	"        c *= 1.0 + 1.8 * pow(top, 24.0);\n"
	"    } else {\n"
	/* a strand of a jet: glass as long as it holds together, white threads after */
	"        float along = how.z + corner.y * how.w;\n"
	"        float torn = max(how.y, 0.0);\n"
	/* it does not begin with an edge */
	"        if (how.y < 0.0) a *= smoothstep(-1.0, -0.3, corner.y);\n"
	/* the same threads whichever strand draws them, long as a sixtieth of a second */
	"        float thread = 0.6 * noise(vec3(aside * 210.0, along * 1.3, 1.0)) + 0.4 * noise(vec3(aside * 560.0, along * 2.1, 7.0));\n"
	"        float across = 1.0 - corner.x * corner.x;\n"
	"        float white = across * mix(1.0, smoothstep(0.10, 0.62, thread), 0.70);\n"
	"        float sheet = across * (0.45 + 0.75 * smoothstep(0.25, 0.7, thread));\n"
	"        a *= mix(sheet, white, torn);\n"
	"    }\n"
	/* what is at the eye is not seen as something */
	"    a *= smoothstep(0.12, 0.75, away);\n"
	"    float clear = exp(-fog.w * away);\n"
	"    c = mix(fog.rgb, c, clear);\n"
	"    if (a < 0.002) discard;\n"
	"    finalColor = vec4(linearOut > 0.5 ? c : pow(max(c, vec3(0.0)), vec3(1.0 / 2.2)), min(a, 1.0));\n"
	"}\n";

static gboolean
ensure_shader (HullSpray *self)
{
	if (self->tried)
		return self->ok;
	if (!IsWindowReady ())
		return FALSE;
	self->tried = TRUE;
	self->shader = lrg_glsl_load_shader (spray_vs, spray_fs);
	self->ok = self->shader.id != rlGetShaderIdDefault ();
	if (!self->ok)
		g_warning ("hull3d: the shader of its spray did not compile");
	self->vao = rlLoadVertexArray ();
	return self->ok;
}

/* What falls on white water at a place: drops scatter light on all sides, most of
 * it on. */
static void
light_at (GPtrArray    *lights,
          const gfloat *ambient,
          const gfloat *p,
          gfloat       *out)
{
	guint i;
	guint k;

	memcpy (out, ambient, 3 * sizeof (gfloat));
	for (i = 0; lights != NULL && i < lights->len; i++)
	{
		const LrgLight3DDesc *l = g_ptr_array_index (lights, i);
		gfloat                strong;

		if (!l->enabled)
			continue;
		if (l->kind == LRG_LIGHT3D_DIRECTIONAL)
			strong = 0.35f * l->intensity;
		else
		{
			const gfloat d[3] = { p[0] - l->position[0], p[1] - l->position[1], p[2] - l->position[2] };
			const gfloat r2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
			const gfloat edge = r2 / MAX (l->range * l->range, 1e-6f);
			const gfloat fade = MAX (1.0f - edge * edge, 0.0f);

			strong = 0.75f * l->intensity * fade * fade / (r2 + 0.25f);
			if (l->kind == LRG_LIGHT3D_SPOT)
			{
				const gfloat r = sqrtf (MAX (r2, 1e-9f));
				const gfloat c = (d[0] * l->direction[0] + d[1] * l->direction[1] + d[2] * l->direction[2]) / r;

				strong *= CLAMP ((c - cosf (l->outer_angle)) / MAX (cosf (l->inner_angle) - cosf (l->outer_angle), 1e-3f), 0.0f, 1.0f);
			}
		}
		for (k = 0; k < 3; k++)
			out[k] += strong * l->color[k];
	}
}

static void
add_quad (HullSpray    *self,
          guint         kind,
          const gfloat *p,
          const gfloat *half,
          gfloat        size,
          const gfloat *light,
          gfloat        thick,
          gfloat        seed,
          gfloat        along,
          gfloat        long_by,
          gfloat        aside)
{
	Quad q;

	memset (&q, 0, sizeof q);
	memcpy (q.place, p, 3 * sizeof (gfloat));
	q.place[3] = size;
	memcpy (q.way, half, 3 * sizeof (gfloat));
	q.way[3] = (gfloat) kind;
	memcpy (q.light, light, 3 * sizeof (gfloat));
	q.light[3] = thick;
	q.more[0] = seed;
	q.more[1] = along;
	q.more[2] = long_by;
	q.more[3] = aside;
	g_array_append_val (self->quads, q);
}

/* A jet is as many strands as its slit is long, side by side; each gets wider and
 * thinner on its way. */
static void
draw_way (HullSpray    *self,
          const Way    *way,
          GPtrArray    *lights,
          const gfloat *ambient)
{
	const guint strands = way->length > 0.0f ? (guint) CLAMP (way->length / 0.018f, 3.0f, 26.0f) : 1u;
	const guint envelope = 2u;
	guint       s;
	guint       i;
	guint       k;
	guint       pass;

	for (s = 0; s < strands; s++)
	{
		const gfloat place = strands > 1 ? (gfloat) s / (gfloat) (strands - 1u) * 2.0f - 1.0f : 0.0f;
		const gfloat own = sinf (12.9f * (gfloat) (s + way->seed));
		/* the slit is an ellipse: there is less at its ends */
		const gfloat share = sqrtf (MAX (1.0f - 0.9f * place * place, 0.05f));
		gfloat       gone = 0.0f;

		for (i = 0; i + 1u < way->n; i++)
		{
			gfloat a[3];
			gfloat b[3];
			gfloat p[3];
			gfloat q[3];
			gfloat middle[3];
			gfloat half[3];
			gfloat light[3];
			gfloat length = 0.0f;
			gfloat torn;

			for (k = 0; k < 3; k++)
			{
				/* a fan: the ends go apart a little, and no strand keeps still */
				const gfloat shake = 0.012f * sinf (31.0f * (gfloat) self->time * (1.0f + 0.3f * own) + 9.0f * own + 2.0f * (gfloat) k);
				const gfloat fan0 = 1.0f + 0.35f * (gfloat) i / (gfloat) WAY_POINTS;
				const gfloat fan1 = 1.0f + 0.35f * (gfloat) (i + 1u) / (gfloat) WAY_POINTS;

				a[k] = way->p[i][k] + way->along[k] * 0.5f * way->length * place * fan0 + shake * gone;
				b[k] = way->p[i + 1u][k] + way->along[k] * 0.5f * way->length * place * fan1 + shake * gone;
				length += (b[k] - a[k]) * (b[k] - a[k]);
			}
			length = sqrtf (length);
			if (!(length > 1e-5f))
				continue;
			lrg_math3d_transform_point (self->pose, a, p);
			lrg_math3d_transform_point (self->pose, b, q);
			for (k = 0; k < 3; k++)
			{
				middle[k] = 0.5f * (p[k] + q[k]);
				half[k] = 0.5f * (q[k] - p[k]);
			}
			light_at (lights, ambient, middle, light);
			torn = CLAMP ((gone + 0.5f * length) / MAX (way->breakup, 1e-3f) - 0.3f, 0.0f, 1.0f);
			for (pass = 0; pass < envelope; pass++)
			{
				/* the water, and the drops the air has torn off round about: half as
				 * wide as a tenth of the way (Rajaratnam 1994) */
				const gfloat apart = strands > 1 ? 0.6f * way->length / (gfloat) (strands - 1u) : 0.0f;
				const gfloat wide = pass == 0 ? apart + way->wide + 0.003f + 0.012f * (gone + 0.5f * length)
				                              : apart + way->wide + 0.050f * (gone + 0.5f * length);
				const gfloat thick = pass == 0 ? share * (strands > 1 ? 0.62f : 0.95f) / (1.0f + 0.15f * gone)
				                               : (strands > 1 ? 0.10f : 0.20f) * share * torn;

				if (thick > 0.004f)
					add_quad (self, 4u, middle, half, wide, light, thick, i == 0 ? -1.0f : pass == 0 ? torn : 1.0f,
					          gone + 0.5f * length - way->speed * (gfloat) fmod (self->time, 60.0) * 0.21f, 0.5f * length,
					          0.5f * way->length * place + 3.0f * (gfloat) (way->seed % 17u));
			}
			gone += length;
		}
	}
}

static gint
by_distance (gconstpointer a,
             gconstpointer b)
{
	const gfloat x = ((const Quad *) a)->away;
	const gfloat y = ((const Quad *) b)->away;

	return x > y ? -1 : x < y;
}

static guint
collect (HullSpray  *self,
         LrgWorld3D *world,
         gboolean    inside,
         Matrix      view)
{
	g_autoptr(GPtrArray) lights = world != NULL ? lrg_world3d_get_lights (world) : NULL;
	LrgEnvironment      *environment = world != NULL ? lrg_world3d_get_environment (world) : NULL;
	gfloat               ambient[3] = { 0.03f, 0.035f, 0.04f };
	guint                i;
	guint                k;

	if (environment != NULL && !inside)
	{
		gfloat color[3];
		gfloat strong;

		lrg_environment_get_ambient (environment, color, &strong);
		for (k = 0; k < 3; k++)
			ambient[k] = 0.02f + color[k] * strong;
	}
	g_array_set_size (self->quads, 0);
	for (i = 0; i < self->n_ways && inside; i++)
		draw_way (self, &self->ways[i], lights, ambient);
	for (i = 0; i < self->drops->len; i++)
	{
		const Drop  *drop = &g_array_index (self->drops, Drop, i);
		const gfloat fade = CLAMP ((drop->life - drop->age) / (0.35f * drop->life), 0.0f, 1.0f);
		const gfloat in = CLAMP (drop->age / 0.08f, 0.0f, 1.0f);
		gfloat       p[3];
		gfloat       half[3] = { 0.0f, 0.0f, 0.0f };
		gfloat       light[3];

		if ((drop->room > 0) != inside)
			continue;
		if (drop->room > 0)
		{
			lrg_math3d_transform_point (self->pose, drop->p, p);
			turn_out (self, drop->v, half);
		}
		else
		{
			memcpy (p, drop->p, sizeof p);
			memcpy (half, drop->v, sizeof half);
		}
		for (k = 0; k < 3; k++)
			half[k] *= drop->kind == DROP_STREAK ? 0.5f * SHUTTER : 0.0f;
		light_at (lights, ambient, p, light);
		switch (drop->kind)
		{
		case DROP_STREAK:
			add_quad (self, 0, p, half, drop->size, light, drop->thick, drop->seed, 0.0f, 0.0f, 0.0f);
			break;
		case DROP_MIST:
			add_quad (self, 1, p, half, drop->size, light, drop->thick * in * fade / (1.0f + 1.2f * drop->age), drop->seed + 0.4f * drop->age, 0.0f, 0.0f, 0.0f);
			break;
		case DROP_FOAM:
			add_quad (self, 3, p, half, drop->size, light, 2.2f * drop->thick * fade / (1.0f + 0.35f * drop->age), drop->seed + 0.2f * drop->age, 0.0f, 0.0f, 0.0f);
			break;
		default:
			add_quad (self, 2, p, half, drop->size, light, MIN (fade * 3.0f, 1.0f), drop->seed, 0.0f, 0.0f, 0.0f);
			break;
		}
	}
	for (i = 0; i < self->quads->len; i++)
	{
		Quad *q = &g_array_index (self->quads, Quad, i);

		q->away = -(view.m2 * q->place[0] + view.m6 * q->place[1] + view.m10 * q->place[2] + view.m14);
	}
	g_array_sort (self->quads, by_distance);
	return self->quads->len;
}

typedef struct
{
	LrgComponent *owner;               /* keeps the spray */
	HullSpray    *spray;
	gboolean      inside;
} SprayDraw;

static void
spray_draw_free (gpointer data)
{
	g_object_unref (((SprayDraw *) data)->owner);
	g_free (data);
}

static void
draw_spray (const LrgRenderItem *item,
            LrgRenderCategory    category,
            gpointer             pass_data)
{
	const SprayDraw    *d = item->user_data;
	HullSpray          *self = d->spray;
	LrgWorld3DRenderer *renderer = LRG_IS_WORLD3D_RENDERER (pass_data) ? LRG_WORLD3D_RENDERER (pass_data) : NULL;
	LrgLightSet        *lights = renderer != NULL ? lrg_world3d_renderer_get_light_set (renderer) : NULL;
	LrgWorld3D         *world = lrg_component_get_world3d (d->owner);
	LrgEnvironment     *environment = world != NULL ? lrg_world3d_get_environment (world) : NULL;
	const Matrix        view = rlGetMatrixModelview ();
	const Matrix        projection = rlGetMatrixProjection ();
	const gfloat        height = (gfloat) MAX (rlGetFramebufferHeight (), 1);
	const gfloat        linear = lights != NULL && lrg_light_set_get_output_linear (lights) ? 1.0f : 0.0f;
	gfloat              fog[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	guint               n;
	guint               i;

	if (category != LRG_RENDER_CATEGORY_TRANSPARENT || (renderer != NULL && lrg_world3d_renderer_is_depth_pass (renderer)) || !ensure_shader (self))
		return;
	n = collect (self, world, d->inside, view);
	if (n == 0)
		return;
	if (environment != NULL)
	{
		gfloat color[4];
		gfloat density;

		if (lrg_environment_get_fog (environment, NULL, color, &density, NULL, NULL))
		{
			memcpy (fog, color, 3 * sizeof (gfloat));
			fog[3] = density;
		}
	}
	rlDrawRenderBatchActive ();
	if (self->vbo_room < n)
	{
		if (self->vbo != 0)
			rlUnloadVertexBuffer (self->vbo);
		self->vbo_room = n + n / 2;
		self->vbo = rlLoadVertexBuffer (NULL, (gint) (self->vbo_room * sizeof (Quad)), TRUE);
	}
	rlUpdateVertexBuffer (self->vbo, self->quads->data, (gint) (n * sizeof (Quad)), 0);
	rlEnableVertexArray (self->vao);
	rlEnableVertexBuffer (self->vbo);
	for (i = 0; i < 4; i++)
	{
		rlSetVertexAttribute (i, 4, RL_FLOAT, FALSE, sizeof (Quad), (gint) i * 16);
		rlEnableVertexAttribute (i);
		rlSetVertexAttributeDivisor (i, 1);
	}
	rlDisableVertexBuffer ();
	rlEnableShader (self->shader.id);
	rlSetUniformMatrix (GetShaderLocation (self->shader, "view"), view);
	rlSetUniformMatrix (GetShaderLocation (self->shader, "projection"), projection);
	SetShaderValue (self->shader, GetShaderLocation (self->shader, "height"), &height, SHADER_UNIFORM_FLOAT);
	SetShaderValue (self->shader, GetShaderLocation (self->shader, "linearOut"), &linear, SHADER_UNIFORM_FLOAT);
	SetShaderValue (self->shader, GetShaderLocation (self->shader, "fog"), fog, SHADER_UNIFORM_VEC4);
	rlEnableShader (self->shader.id);
	rlEnableDepthTest ();
	rlDisableDepthMask ();
	rlEnableColorBlend ();
	rlSetBlendMode (RL_BLEND_ALPHA);
	rlDisableBackfaceCulling ();
	rlEnableVertexArray (self->vao);
	rlDrawVertexArrayInstanced (0, 6, (gint) n);
	rlDisableVertexArray ();
	rlEnableBackfaceCulling ();
	rlEnableDepthMask ();
	rlDisableShader ();
}

void
_lrg_hull_spray_collect (HullSpray     *self,
                         LrgComponent  *owner,
                         LrgHull       *hull,
                         LrgRenderList *list)
{
	LrgEntity3D *entity = lrg_component_get_entity (owner);
	guint        pass;

	if (entity == NULL || (self->drops->len == 0 && self->n_ways == 0))
		return;
	/* what is outside first: a picture from a room looks through it */
	for (pass = 0; pass < 2; pass++)
	{
		LrgRenderItem    item;
		LrgBoundingBox3D local;
		SprayDraw       *d;
		gfloat           lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
		gfloat           hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
		guint            i;
		guint            k;

		for (i = 0; i < self->drops->len; i++)
		{
			const Drop *drop = &g_array_index (self->drops, Drop, i);
			gfloat      p[3];

			if ((drop->room > 0) != (pass == 1))
				continue;
			if (drop->room > 0)
				lrg_math3d_transform_point (self->pose, drop->p, p);
			else
				memcpy (p, drop->p, sizeof p);
			for (k = 0; k < 3; k++)
			{
				lo[k] = MIN (lo[k], p[k] - drop->size);
				hi[k] = MAX (hi[k], p[k] + drop->size);
			}
		}
		for (i = 0; i < self->n_ways * 2u && pass == 1; i++)
		{
			const Way *way = &self->ways[i / 2u];
			gfloat     p[3];

			lrg_math3d_transform_point (self->pose, i % 2u == 0 ? way->p[0] : way->hit, p);
			for (k = 0; k < 3; k++)
			{
				lo[k] = MIN (lo[k], p[k] - 0.6f * way->length - 0.2f);
				hi[k] = MAX (hi[k], p[k] + 0.6f * way->length + 0.2f);
			}
		}
		if (lo[0] > hi[0])
			continue;
		lrg_render_item_init_for_entity (&item, entity, owner);
		lrg_math3d_identity (item.world_matrix);
		local.min.x = lo[0];
		local.min.y = lo[1];
		local.min.z = lo[2];
		local.max.x = hi[0];
		local.max.y = hi[1];
		local.max.z = hi[2];
		item.kind = LRG_RENDER_ITEM_CUSTOM;
		item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED);
		item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | (pass == 0 ? 0x204u : 0x205u);
		lrg_render_item_set_local_bounds (&item, &local);
		if (!lrg_render_list_accepts (list, &item))
			continue;
		d = g_new0 (SprayDraw, 1);
		d->owner = g_object_ref (owner);
		d->spray = self;
		d->inside = pass == 1;
		item.draw_func = draw_spray;
		item.user_data = d;
		item.user_data_destroy = spray_draw_free;
		lrg_render_list_add (list, &item);
	}
}
