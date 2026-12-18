/* lrg-sprite-shatter.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSpriteShatter.
 *
 * Pieces: a Voronoi diagram of the seeds clipped to the sprite
 * rectangle. Each cell starts as the rectangle and is cut by the
 * bisector half-plane of its seed against every other seed (Sutherland-
 * Hodgman), so the cells tile the rectangle exactly (their areas sum to
 * width x height). The cells are convex and counter-clockwise, ready to
 * be polygon bodies centred on their centroids.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-sprite-shatter.h"
#include "lrg-destructible.h"
#include "lrg-destructible-private.h"
#include "lrg-destruction-world.h"
#include "lrg-damage-event.h"
#include "../physics/lrg-rigid-body.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-destruction-body2d-private.h"
#include "../core/lrg-detmath-private.h"

#define STATE_MAGIC   (0x4c524453u)   /* "LRDS" */
#define MAX_CORNERS   (260)   /* 4 rectangle corners + one per other seed (256) */

typedef struct
{
	gfloat       *pts;      /* sprite frame, counter-clockwise */
	guint         n;
	gfloat        cx;       /* centroid, sprite frame */
	gfloat        cy;
	LrgRigidBody *body;
	gdouble       age;
} Piece;

struct _LrgSpriteShatter
{
	GObject                 parent_instance;

	gchar                  *id;
	LrgDestructionMaterial *material;
	gfloat                  w;
	gfloat                  h;
	gfloat                  x;
	gfloat                  y;
	gfloat                  rot;
	GrlTexture             *texture;
	GrlRectangle            source;
	gboolean                has_source;
	guint8                 *alpha;
	guint                   aw;
	guint                   ah;
	LrgPhysicsWorld        *physics;
	GPtrArray              *pieces;      /* Piece* */
	gboolean                broken;
	gfloat                  hit[2];      /* sprite frame, for replays */
	gfloat                  speed;

	guint                   n_pieces;
	guint64                 seed;
	gdouble                 depth;
	gdouble                 piece_lifetime;
	gdouble                 units_per_meter;
};

enum
{
	PROP_0,
	PROP_PIECES,
	PROP_SEED,
	PROP_DEPTH,
	PROP_PIECE_LIFETIME,
	PROP_UNITS_PER_METER,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void lrg_sprite_shatter_destructible_init (LrgDestructibleInterface *iface);
static void lrg_sprite_shatter_sim_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgSpriteShatter, lrg_sprite_shatter, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_sprite_shatter_sim_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DESTRUCTIBLE, lrg_sprite_shatter_destructible_init))

static void
piece_free (LrgSpriteShatter *self,
            Piece            *p)
{
	if (p->body != NULL && self->physics != NULL)
		lrg_physics_world_remove_body (self->physics, p->body);
	g_clear_object (&p->body);
	g_free (p->pts);
	g_free (p);
}

static void
clear_pieces (LrgSpriteShatter *self)
{
	guint i;

	for (i = 0; i < self->pieces->len; i++)
		piece_free (self, g_ptr_array_index (self->pieces, i));
	g_ptr_array_set_size (self->pieces, 0);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_sprite_shatter_dispose (GObject *object)
{
	LrgSpriteShatter *self = LRG_SPRITE_SHATTER (object);

	if (self->pieces != NULL)
		clear_pieces (self);
	g_clear_object (&self->physics);
	g_clear_object (&self->texture);
	G_OBJECT_CLASS (lrg_sprite_shatter_parent_class)->dispose (object);
}

static void
lrg_sprite_shatter_finalize (GObject *object)
{
	LrgSpriteShatter *self = LRG_SPRITE_SHATTER (object);

	g_clear_pointer (&self->pieces, g_ptr_array_unref);
	g_clear_object (&self->material);
	g_free (self->alpha);
	g_free (self->id);
	G_OBJECT_CLASS (lrg_sprite_shatter_parent_class)->finalize (object);
}

static void
lrg_sprite_shatter_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgSpriteShatter *self = LRG_SPRITE_SHATTER (object);

	switch (prop_id)
	{
	case PROP_PIECES:
		g_value_set_uint (value, self->n_pieces);
		break;
	case PROP_SEED:
		g_value_set_uint64 (value, self->seed);
		break;
	case PROP_DEPTH:
		g_value_set_double (value, self->depth);
		break;
	case PROP_PIECE_LIFETIME:
		g_value_set_double (value, self->piece_lifetime);
		break;
	case PROP_UNITS_PER_METER:
		g_value_set_double (value, self->units_per_meter);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_sprite_shatter_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgSpriteShatter *self = LRG_SPRITE_SHATTER (object);

	switch (prop_id)
	{
	case PROP_PIECES:
		self->n_pieces = g_value_get_uint (value);
		break;
	case PROP_SEED:
		self->seed = g_value_get_uint64 (value);
		break;
	case PROP_DEPTH:
		self->depth = g_value_get_double (value);
		break;
	case PROP_PIECE_LIFETIME:
		self->piece_lifetime = g_value_get_double (value);
		break;
	case PROP_UNITS_PER_METER:
		self->units_per_meter = g_value_get_double (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_sprite_shatter_class_init (LrgSpriteShatterClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GParamFlags   rw = G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_sprite_shatter_dispose;
	object_class->finalize = lrg_sprite_shatter_finalize;
	object_class->get_property = lrg_sprite_shatter_get_property;
	object_class->set_property = lrg_sprite_shatter_set_property;

	/**
	 * LrgSpriteShatter:pieces:
	 *
	 * How many Voronoi seeds (pieces) a shatter makes.
	 *
	 * Since: 0.16
	 */
	properties[PROP_PIECES] = g_param_spec_uint ("pieces", NULL, NULL, 2, 256, 16, rw);
	/**
	 * LrgSpriteShatter:seed:
	 *
	 * Seeds the piece layout (same seed and hit, same pieces).
	 *
	 * Since: 0.16
	 */
	properties[PROP_SEED] = g_param_spec_uint64 ("seed", NULL, NULL, 0, G_MAXUINT64, 1, rw);
	/**
	 * LrgSpriteShatter:depth:
	 *
	 * Thickness in metres (into the screen): mass and health scale with
	 * it.
	 *
	 * Since: 0.16
	 */
	properties[PROP_DEPTH] = g_param_spec_double ("depth", NULL, NULL, 1e-6, 1e6, 0.01, rw);
	/**
	 * LrgSpriteShatter:piece-lifetime:
	 *
	 * Seconds pieces live (0: until restore).
	 *
	 * Since: 0.16
	 */
	properties[PROP_PIECE_LIFETIME] = g_param_spec_double ("piece-lifetime", NULL, NULL, 0.0, 1e6, 8.0, rw);
	/**
	 * LrgSpriteShatter:units-per-meter:
	 *
	 * World units in a metre: the sprite's size is in world units, its
	 * area, mass and health in metres, and piece speeds are converted
	 * back.
	 *
	 * Since: 0.16
	 */
	properties[PROP_UNITS_PER_METER] = g_param_spec_double ("units-per-meter", NULL, NULL, 1e-6, 1e6, 1.0, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_sprite_shatter_init (LrgSpriteShatter *self)
{
	self->pieces = g_ptr_array_new ();
	self->n_pieces = 16;
	self->seed = 1;
	self->depth = 0.01;
	self->piece_lifetime = 8.0;
	self->units_per_meter = 1.0;
}

LrgSpriteShatter *
lrg_sprite_shatter_new (const gchar            *id,
                        gfloat                  width,
                        gfloat                  height,
                        LrgDestructionMaterial *material)
{
	LrgSpriteShatter *self;

	g_return_val_if_fail (id != NULL && *id != '\0', NULL);
	g_return_val_if_fail (material == NULL || LRG_IS_DESTRUCTION_MATERIAL (material), NULL);
	if (!(width > 0.0f) || !(height > 0.0f) || !isfinite (width) || !isfinite (height))
		return NULL;
	self = g_object_new (LRG_TYPE_SPRITE_SHATTER, NULL);
	self->id = g_strdup (id);
	self->w = width;
	self->h = height;
	self->material = material != NULL ? g_object_ref (material) : lrg_destruction_material_new_preset ("glass", NULL);
	return self;
}

void
lrg_sprite_shatter_set_transform (LrgSpriteShatter *self,
                                  gfloat            x,
                                  gfloat            y,
                                  gfloat            rotation)
{
	g_return_if_fail (LRG_IS_SPRITE_SHATTER (self));
	self->x = x;
	self->y = y;
	self->rot = rotation;
}

void
lrg_sprite_shatter_set_texture (LrgSpriteShatter   *self,
                                GrlTexture         *texture,
                                const GrlRectangle *source)
{
	g_return_if_fail (LRG_IS_SPRITE_SHATTER (self));
	g_return_if_fail (texture == NULL || GRL_IS_TEXTURE (texture));
	g_set_object (&self->texture, texture);
	self->has_source = source != NULL;
	if (source != NULL)
		self->source = *source;
}

void
lrg_sprite_shatter_set_alpha_mask (LrgSpriteShatter *self,
                                   const guint8     *alpha,
                                   gsize             n_alpha,
                                   guint             mask_width,
                                   guint             mask_height)
{
	g_return_if_fail (LRG_IS_SPRITE_SHATTER (self));
	g_clear_pointer (&self->alpha, g_free);
	self->aw = 0;
	self->ah = 0;
	if (alpha == NULL || mask_width == 0 || mask_height == 0 || n_alpha != (gsize) mask_width * mask_height)
		return;
	self->alpha = g_memdup2 (alpha, n_alpha);
	self->aw = mask_width;
	self->ah = mask_height;
}

void
lrg_sprite_shatter_set_physics (LrgSpriteShatter *self,
                                LrgPhysicsWorld  *world)
{
	guint i;

	g_return_if_fail (LRG_IS_SPRITE_SHATTER (self));
	g_return_if_fail (world == NULL || LRG_IS_PHYSICS_WORLD (world));
	if (world == self->physics)
		return;
	for (i = 0; i < self->pieces->len; i++)
	{
		Piece *p = g_ptr_array_index (self->pieces, i);

		if (p->body != NULL && self->physics != NULL)
			lrg_physics_world_remove_body (self->physics, p->body);
		if (p->body != NULL && world != NULL)
			lrg_physics_world_add_body (world, p->body);
	}
	g_set_object (&self->physics, world);
}

/* ==========================================================================
 * Shattering
 * ========================================================================== */

/* clip:
 * Keeps the part of @in (n corners) where (p - m) . d <= 0. */
static guint
clip (const gfloat *in,
      guint         n,
      const gfloat *m,
      const gfloat *d,
      gfloat       *out)
{
	guint k = 0;
	guint i;

	for (i = 0; i < n; i++)
	{
		const gfloat *a = in + 2 * i;
		const gfloat *b = in + 2 * ((i + 1) % n);
		gfloat        da = (a[0] - m[0]) * d[0] + (a[1] - m[1]) * d[1];
		gfloat        db = (b[0] - m[0]) * d[0] + (b[1] - m[1]) * d[1];

		if (da <= 0.0f && k < MAX_CORNERS)
		{
			out[2 * k] = a[0];
			out[2 * k + 1] = a[1];
			k++;
		}
		if (((da < 0.0f && db > 0.0f) || (da > 0.0f && db < 0.0f)) && k < MAX_CORNERS)
		{
			gfloat t = da / (da - db);

			out[2 * k] = a[0] + t * (b[0] - a[0]);
			out[2 * k + 1] = a[1] + t * (b[1] - a[1]);
			k++;
		}
	}
	return k;
}

/* coverage:
 * The share of the alpha mask's opaque texels inside a convex piece. */
static gdouble
coverage (LrgSpriteShatter *self,
          const gfloat     *pts,
          guint             n)
{
	guint inside = 0;
	guint opaque = 0;
	guint x;
	guint y;

	for (y = 0; y < self->ah; y++)
		for (x = 0; x < self->aw; x++)
		{
			gfloat   px = ((x + 0.5f) / self->aw - 0.5f) * self->w;
			gfloat   py = ((y + 0.5f) / self->ah - 0.5f) * self->h;
			gboolean in = TRUE;
			guint    i;

			for (i = 0; i < n && in; i++)
			{
				const gfloat *a = pts + 2 * i;
				const gfloat *b = pts + 2 * ((i + 1) % n);

				if ((b[0] - a[0]) * (py - a[1]) - (b[1] - a[1]) * (px - a[0]) < 0.0f)
					in = FALSE;
			}
			if (!in)
				continue;
			inside++;
			if (self->alpha[y * self->aw + x] >= 128)
				opaque++;
		}
	return inside > 0 ? (gdouble) opaque / inside : 1.0;
}

/* build:
 * The pieces of a shatter at @hit (sprite frame), with bodies when there
 * is a world. */
static guint
build (LrgSpriteShatter *self)
{
	g_autoptr(GRand)   rng = g_rand_new_with_seed ((guint32) (self->seed ^ (self->seed >> 32)));
	g_autofree gfloat *seeds = g_new (gfloat, 2 * (gsize) self->n_pieces);
	gfloat             hw = self->w * 0.5f;
	gfloat             hh = self->h * 0.5f;
	gfloat             c = (gfloat) lrg_det_cos (self->rot);
	gfloat             s = (gfloat) lrg_det_sin (self->rot);
	guint              i;
	guint              j;

	/* seeds: half uniform, half gathered round the hit */
	for (i = 0; i < self->n_pieces; i++)
	{
		if (i % 2 == 0)
		{
			seeds[2 * i] = (gfloat) g_rand_double_range (rng, -hw, hw);
			seeds[2 * i + 1] = (gfloat) g_rand_double_range (rng, -hh, hh);
		}
		else
		{
			gdouble a = g_rand_double_range (rng, 0.0, 2.0 * G_PI);
			gdouble r = g_rand_double (rng) * g_rand_double (rng) * 0.5 * MIN (self->w, self->h);

			seeds[2 * i] = CLAMP (self->hit[0] + (gfloat) (r * lrg_det_cos (a)), -hw * 0.999f, hw * 0.999f);
			seeds[2 * i + 1] = CLAMP (self->hit[1] + (gfloat) (r * lrg_det_sin (a)), -hh * 0.999f, hh * 0.999f);
		}
	}
	for (i = 0; i < self->n_pieces; i++)
	{
		gfloat  a[2 * MAX_CORNERS];
		gfloat  b[2 * MAX_CORNERS];
		gfloat *cur = a;
		gfloat *nxt = b;
		guint   n = 4;
		gdouble area = 0.0;
		gdouble gx = 0.0;
		gdouble gy = 0.0;
		Piece  *p;
		guint   k;

		cur[0] = -hw;
		cur[1] = -hh;
		cur[2] = hw;
		cur[3] = -hh;
		cur[4] = hw;
		cur[5] = hh;
		cur[6] = -hw;
		cur[7] = hh;
		for (j = 0; j < self->n_pieces && n >= 3; j++)
		{
			gfloat  m[2];
			gfloat  d[2];
			gfloat *t;

			if (j == i)
				continue;
			d[0] = seeds[2 * j] - seeds[2 * i];
			d[1] = seeds[2 * j + 1] - seeds[2 * i + 1];
			if (d[0] == 0.0f && d[1] == 0.0f)
			{
				/* coincident seeds: the later one gets nothing */
				if (j < i)
					n = 0;
				continue;
			}
			m[0] = 0.5f * (seeds[2 * i] + seeds[2 * j]);
			m[1] = 0.5f * (seeds[2 * i + 1] + seeds[2 * j + 1]);
			n = clip (cur, n, m, d, nxt);
			t = cur;
			cur = nxt;
			nxt = t;
		}
		if (n < 3)
			continue;
		for (k = 0; k < n; k++)
		{
			const gfloat *p0 = cur + 2 * k;
			const gfloat *p1 = cur + 2 * ((k + 1) % n);
			gdouble       cr = (gdouble) p0[0] * p1[1] - (gdouble) p1[0] * p0[1];

			area += cr;
			gx += (p0[0] + p1[0]) * cr;
			gy += (p0[1] + p1[1]) * cr;
		}
		if (!(area > 1e-9))
			continue;
		if (self->alpha != NULL && coverage (self, cur, n) < 0.05)
			continue;
		p = g_new0 (Piece, 1);
		p->n = n;
		p->pts = g_memdup2 (cur, 2 * sizeof (gfloat) * n);
		p->cx = (gfloat) (gx / (3.0 * area));
		p->cy = (gfloat) (gy / (3.0 * area));
		if (self->physics != NULL)
		{
			gfloat local[2 * MAX_CORNERS];
			gfloat wx;
			gfloat wy;
			gfloat dx;
			gfloat dy;
			gfloat dist;
			gfloat v;

			for (k = 0; k < n; k++)
			{
				local[2 * k] = cur[2 * k] - p->cx;
				local[2 * k + 1] = cur[2 * k + 1] - p->cy;
			}
			p->body = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
			/* pieces are this sprite's state (saved below) */
			lrg_rigid_body_set_transient (p->body, TRUE);
			if (!lrg_rigid_body_set_polygon_shape (p->body, local, 2 * n))
				lrg_rigid_body_set_circle_shape (p->body, 0.25f * sqrtf ((gfloat) area * 0.5f));
			lrg_rigid_body_set_mass (p->body, (gfloat) MAX (0.5 * area / (self->units_per_meter * self->units_per_meter) *
			                                                self->depth *
			                                                lrg_destruction_material_get_density (self->material), 1e-4));
			lrg_rigid_body_set_friction (p->body, (gfloat) lrg_destruction_material_get_friction (self->material));
			lrg_rigid_body_set_restitution (p->body, (gfloat) lrg_destruction_material_get_restitution (self->material));
			wx = self->x + c * p->cx - s * p->cy;
			wy = self->y + s * p->cx + c * p->cy;
			lrg_rigid_body_set_position (p->body, wx, wy);
			lrg_rigid_body_set_rotation (p->body, self->rot);
			/* away from the hit, slower with distance */
			dx = p->cx - self->hit[0];
			dy = p->cy - self->hit[1];
			dist = sqrtf (dx * dx + dy * dy);
			v = self->speed / (1.0f + 2.0f * dist / MAX (MIN (self->w, self->h), 1e-6f));
			if (dist > 1e-6f)
				lrg_rigid_body_set_velocity (p->body, v * (c * dx - s * dy) / dist, v * (s * dx + c * dy) / dist);
			lrg_rigid_body_set_angular_velocity (p->body, (gfloat) g_rand_double_range (rng, -4.0, 4.0));
			lrg_physics_world_add_body (self->physics, p->body);
		}
		g_ptr_array_add (self->pieces, p);
	}
	return self->pieces->len;
}

guint
lrg_sprite_shatter_shatter (LrgSpriteShatter *self,
                            gfloat            x,
                            gfloat            y,
                            gfloat            speed)
{
	gfloat c;
	gfloat s;
	gfloat dx;
	gfloat dy;

	g_return_val_if_fail (LRG_IS_SPRITE_SHATTER (self), 0);
	if (self->broken)
		return 0;
	c = (gfloat) lrg_det_cos (self->rot);
	s = (gfloat) lrg_det_sin (self->rot);
	dx = x - self->x;
	dy = y - self->y;
	/* into the sprite frame, clamped inside it */
	self->hit[0] = CLAMP (c * dx + s * dy, -self->w * 0.5f, self->w * 0.5f);
	self->hit[1] = CLAMP (-s * dx + c * dy, -self->h * 0.5f, self->h * 0.5f);
	self->speed = isfinite (speed) ? MAX (speed, 0.0f) : 0.0f;
	self->broken = TRUE;
	return build (self);
}

gboolean
lrg_sprite_shatter_is_broken (LrgSpriteShatter *self)
{
	g_return_val_if_fail (LRG_IS_SPRITE_SHATTER (self), FALSE);
	return self->broken;
}

guint
lrg_sprite_shatter_get_piece_count (LrgSpriteShatter *self)
{
	g_return_val_if_fail (LRG_IS_SPRITE_SHATTER (self), 0);
	return self->pieces->len;
}

const gfloat *
lrg_sprite_shatter_get_piece (LrgSpriteShatter *self,
                              guint             index,
                              guint            *n_floats)
{
	Piece *p;

	g_return_val_if_fail (LRG_IS_SPRITE_SHATTER (self), NULL);
	g_return_val_if_fail (n_floats != NULL, NULL);
	*n_floats = 0;
	if (index >= self->pieces->len)
		return NULL;
	p = g_ptr_array_index (self->pieces, index);
	*n_floats = 2 * p->n;
	return p->pts;
}

LrgRigidBody *
lrg_sprite_shatter_get_piece_body (LrgSpriteShatter *self,
                                   guint             index)
{
	g_return_val_if_fail (LRG_IS_SPRITE_SHATTER (self), NULL);
	if (index >= self->pieces->len)
		return NULL;
	return ((Piece *) g_ptr_array_index (self->pieces, index))->body;
}

/* ==========================================================================
 * Drawing: textured triangle fans through rlgl
 * ========================================================================== */

static void
draw_poly (LrgSpriteShatter *self,
           const gfloat     *pts,
           guint             n,
           gfloat            ox,
           gfloat            oy,
           gfloat            px,
           gfloat            py,
           gfloat            rot,
           Texture2D        *tex,
           const guint8     *rgba)
{
	gfloat c = (gfloat) lrg_det_cos (rot);
	gfloat s = (gfloat) lrg_det_sin (rot);
	gfloat sx = 0.0f;
	gfloat sy = 0.0f;
	gfloat sw = 1.0f;
	gfloat sh = 1.0f;
	guint  k;

	if (tex != NULL)
	{
		GrlRectangle src = self->source;

		if (!self->has_source)
		{
			src.x = 0.0f;
			src.y = 0.0f;
			src.width = (gfloat) tex->width;
			src.height = (gfloat) tex->height;
		}
		sx = src.x / tex->width;
		sy = src.y / tex->height;
		sw = src.width / tex->width;
		sh = src.height / tex->height;
		rlSetTexture (tex->id);
	}
	rlBegin (RL_TRIANGLES);
	rlColor4ub (rgba[0], rgba[1], rgba[2], rgba[3]);
	for (k = 1; k + 1 < n; k++)
	{
		guint idx[3] = { 0, k + 1, k };
		guint v;

		/* clockwise on screen with y down: raylib culls nothing in 2D, but
		 * keep one winding */
		for (v = 0; v < 3; v++)
		{
			const gfloat *q = pts + 2 * idx[v];
			gfloat        lx = q[0] - ox;
			gfloat        ly = q[1] - oy;

			rlTexCoord2f (sx + (q[0] / self->w + 0.5f) * sw, sy + (q[1] / self->h + 0.5f) * sh);
			rlVertex2f (px + c * lx - s * ly, py + s * lx + c * ly);
		}
	}
	rlEnd ();
	if (tex != NULL)
	{
		/* flush: raylib's untextured triangle shapes (lines, circles)
		 * drawn next would otherwise join this draw call and sample
		 * this texture */
		rlDrawRenderBatchActive ();
		rlSetTexture (0);
	}
}

void
lrg_sprite_shatter_draw (LrgSpriteShatter *self)
{
	Texture2D *tex = NULL;
	guint8     rgba[4] = { 255, 255, 255, 255 };
	guint      i;

	g_return_if_fail (LRG_IS_SPRITE_SHATTER (self));
	if (!IsWindowReady ())
		return;
	if (self->texture != NULL)
		tex = (Texture2D *) grl_texture_get_handle (self->texture);
	else
		lrg_destruction_material_get_debris_color (self->material, rgba);
	if (!self->broken)
	{
		gfloat hw = self->w * 0.5f;
		gfloat hh = self->h * 0.5f;
		gfloat quad[8] = { -hw, -hh, hw, -hh, hw, hh, -hw, hh };

		draw_poly (self, quad, 4, 0.0f, 0.0f, self->x, self->y, self->rot, tex, rgba);
		return;
	}
	for (i = 0; i < self->pieces->len; i++)
	{
		Piece *p = g_ptr_array_index (self->pieces, i);
		gfloat c = (gfloat) lrg_det_cos (self->rot);
		gfloat s = (gfloat) lrg_det_sin (self->rot);
		gfloat x = self->x + c * p->cx - s * p->cy;
		gfloat y = self->y + s * p->cx + c * p->cy;
		gfloat r = self->rot;

		if (p->body != NULL)
		{
			lrg_rigid_body_get_position (p->body, &x, &y);
			r = lrg_rigid_body_get_rotation (p->body);
		}
		draw_poly (self, p->pts, p->n, p->cx, p->cy, x, y, r, tex, rgba);
	}
}

/* ==========================================================================
 * LrgDestructible
 * ========================================================================== */

static const gchar *
ss_get_id (LrgDestructible *d)
{
	return LRG_SPRITE_SHATTER (d)->id;
}

static LrgDestructionDimension
ss_get_dimension (LrgDestructible *d)
{
	return LRG_DESTRUCTION_DIMENSION_2D;
}

static void
ss_get_bounds (LrgDestructible *d,
               gdouble         *min,
               gdouble         *max)
{
	LrgSpriteShatter *self = LRG_SPRITE_SHATTER (d);
	gdouble           r = 0.5 * sqrt ((gdouble) self->w * self->w + (gdouble) self->h * self->h);

	min[0] = self->x - r;
	min[1] = self->y - r;
	min[2] = -1.0;
	max[0] = self->x + r;
	max[1] = self->y + r;
	max[2] = 1.0;
}

static LrgDestructionMaterial *
ss_get_material (LrgDestructible *d)
{
	return LRG_SPRITE_SHATTER (d)->material;
}

static LrgDestructibleState
ss_get_state (LrgDestructible *d)
{
	return LRG_SPRITE_SHATTER (d)->broken ? LRG_DESTRUCTIBLE_STATE_DESTROYED : LRG_DESTRUCTIBLE_STATE_INTACT;
}

/* It breaks when the energy reaching its centre, after its material,
 * reaches its health; pieces fly at the speed the event's impulse gives
 * the whole sprite. */
static gboolean
ss_apply_damage (LrgDestructible       *d,
                 const LrgDamageEvent  *event,
                 LrgDamageResult       *result,
                 GError               **error)
{
	LrgSpriteShatter *self = LRG_SPRITE_SHATTER (d);
	gdouble           at[3] = { self->x, self->y, 0.0 };
	gdouble           energy;
	gdouble           eff;
	gdouble           health;
	gdouble           imp[3];
	gdouble           mass;
	gdouble           area_m2;
	gfloat            hx;
	gfloat            hy;
	guint             n;

	if (self->broken)
		return TRUE;
	area_m2 = (gdouble) self->w * self->h / (self->units_per_meter * self->units_per_meter);
	energy = lrg_damage_event_energy_at (event, at);
	eff = lrg_destruction_material_effective_damage (self->material, event->type, energy);
	health = lrg_destruction_material_health_for_volume (self->material, area_m2 * self->depth);
	if (eff <= 0.0)
		return TRUE;
	result->hit = TRUE;
	result->energy_absorbed += MIN (eff, health);
	result->pieces_damaged++;
	if (eff < health)
		return TRUE;
	lrg_damage_event_impulse_at (event, at, imp);
	mass = MAX (area_m2 * self->depth * lrg_destruction_material_get_density (self->material), 1e-6);
	/* the hit point: the event's position, clamped onto the sprite */
	hx = (gfloat) event->position[0];
	hy = (gfloat) event->position[1];
	n = lrg_sprite_shatter_shatter (self, hx, hy,
	                                (gfloat) (sqrt (imp[0] * imp[0] + imp[1] * imp[1]) / mass * self->units_per_meter));
	memcpy (result->hit_point, event->position, sizeof (result->hit_point));
	result->pieces_broken += n;
	result->volume_removed += area_m2 * self->depth;
	return TRUE;
}

static void
ss_step (LrgDestructible *d,
         gdouble          dt)
{
	LrgSpriteShatter *self = LRG_SPRITE_SHATTER (d);
	guint             i = 0;

	while (i < self->pieces->len)
	{
		Piece *p = g_ptr_array_index (self->pieces, i);

		p->age += dt;
		if (self->piece_lifetime > 0.0 && p->age > self->piece_lifetime)
		{
			piece_free (self, p);
			g_ptr_array_remove_index (self->pieces, i);
			continue;
		}
		i++;
	}
}

static void
ss_restore (LrgDestructible *d)
{
	LrgSpriteShatter *self = LRG_SPRITE_SHATTER (d);

	clear_pieces (self);
	self->broken = FALSE;
}

static void
ss_attach (LrgDestructible     *d,
           LrgDestructionWorld *world)
{
}

static void
ss_detach (LrgDestructible     *d,
           LrgDestructionWorld *world)
{
}

/* how many points a side ss_occupancy() samples */
#define OCCUPANCY_POINTS (8)

/* ss_occupancy:
 * The matter of a sprite is its rectangle while it is whole: the turned
 * width x height quad round its position, less the texels of the alpha
 * mask that are transparent (below 128) when a mask is set. Once it
 * shattered nothing is left: the pieces are bodies of the physics world.
 * The bounds are the circle round the quad, so the corners of the bounds
 * box are air here. The box's XY rectangle is sampled at 8 x 8 points
 * (the middles of its cells), each taken into the sprite's frame; Z is
 * ignored. */
static gdouble
ss_occupancy (LrgDestructible         *d,
              const gdouble           *min,
              const gdouble           *max,
              LrgDestructionMaterial **material)
{
	LrgSpriteShatter *self = LRG_SPRITE_SHATTER (d);
	gdouble           c;
	gdouble           s;
	guint             inside = 0;
	guint             ix;
	guint             iy;

	*material = NULL;
	if (self->broken || !(self->w > 0.0f) || !(self->h > 0.0f))
		return 0.0;
	c = lrg_det_cos ((gdouble) self->rot);
	s = lrg_det_sin ((gdouble) self->rot);
	for (iy = 0; iy < OCCUPANCY_POINTS; iy++)
		for (ix = 0; ix < OCCUPANCY_POINTS; ix++)
		{
			gdouble dx = min[0] + (max[0] - min[0]) * ((gdouble) ix + 0.5) / (gdouble) OCCUPANCY_POINTS - (gdouble) self->x;
			gdouble dy = min[1] + (max[1] - min[1]) * ((gdouble) iy + 0.5) / (gdouble) OCCUPANCY_POINTS - (gdouble) self->y;
			/* the inverse of the sprite's rotation: its transpose */
			gdouble u = (c * dx + s * dy) / (gdouble) self->w + 0.5;
			gdouble v = (c * dy - s * dx) / (gdouble) self->h + 0.5;

			if (u < 0.0 || u >= 1.0 || v < 0.0 || v >= 1.0)
				continue;
			if (self->alpha != NULL)
			{
				guint tx = MIN ((guint) (u * (gdouble) self->aw), self->aw - 1);
				guint ty = MIN ((guint) (v * (gdouble) self->ah), self->ah - 1);

				if (self->alpha[ty * self->aw + tx] < 128)
					continue;
			}
			inside++;
		}
	if (inside > 0)
		*material = self->material;
	return (gdouble) inside / (gdouble) (OCCUPANCY_POINTS * OCCUPANCY_POINTS);
}

static void
lrg_sprite_shatter_destructible_init (LrgDestructibleInterface *iface)
{
	iface->get_destructible_id = ss_get_id;
	iface->get_dimension = ss_get_dimension;
	iface->get_bounds = ss_get_bounds;
	iface->get_material = ss_get_material;
	iface->get_state = ss_get_state;
	iface->apply_damage = ss_apply_damage;
	iface->step = ss_step;
	iface->restore = ss_restore;
	iface->attach = ss_attach;
	iface->detach = ss_detach;
	iface->occupancy = ss_occupancy;
}

/* ==========================================================================
 * LrgSimStateful: broken, the hit, the speed and every live piece
 * (outline, centroid, age and its body's motion: pieces are transient
 * bodies, left out of the physics world's own state)
 * ========================================================================== */

static const gchar *
ss_state_id (LrgSimStateful *s)
{
	return LRG_SPRITE_SHATTER (s)->id;
}

static void
ss_save_state (LrgSimStateful *s,
               LrgStateBuffer *buf)
{
	LrgSpriteShatter *self = LRG_SPRITE_SHATTER (s);
	guint             i;

	lrg_state_buffer_write_uint32 (buf, STATE_MAGIC);
	lrg_state_buffer_write_uint32 (buf, self->broken ? 1u : 0u);
	lrg_state_buffer_write_float (buf, self->hit[0]);
	lrg_state_buffer_write_float (buf, self->hit[1]);
	lrg_state_buffer_write_float (buf, self->speed);
	/* every live piece as it is: outline, centroid, age, motion */
	lrg_state_buffer_write_uint32 (buf, self->pieces->len);
	for (i = 0; i < self->pieces->len; i++)
	{
		Piece *p = g_ptr_array_index (self->pieces, i);
		guint  k;

		lrg_state_buffer_write_uint32 (buf, p->n);
		for (k = 0; k < 2 * p->n; k++)
			lrg_state_buffer_write_float (buf, p->pts[k]);
		lrg_state_buffer_write_float (buf, p->cx);
		lrg_state_buffer_write_float (buf, p->cy);
		lrg_state_buffer_write_double (buf, p->age);
		lrg_state_buffer_write_uint32 (buf, p->body != NULL ? 1u : 0u);
		lrg_body2d_write (buf, p->body);
	}
}

static gboolean
ss_load_state (LrgSimStateful  *s,
               LrgStateBuffer  *buf,
               GError         **error)
{
	LrgSpriteShatter    *self = LRG_SPRITE_SHATTER (s);
	g_autoptr(GPtrArray) read = g_ptr_array_new ();
	guint32              magic = lrg_state_buffer_read_uint32 (buf);
	guint32              broken = lrg_state_buffer_read_uint32 (buf);
	gfloat               hx = lrg_state_buffer_read_float (buf);
	gfloat               hy = lrg_state_buffer_read_float (buf);
	gfloat               speed = lrg_state_buffer_read_float (buf);
	guint32              n = lrg_state_buffer_read_uint32 (buf);
	g_autoptr(GArray)    motion = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)    bodied = g_array_new (FALSE, FALSE, sizeof (guint32));
	guint                i;

	if (!lrg_state_buffer_check (buf, NULL) || magic != STATE_MAGIC || broken > 1 || !isfinite (hx) || !isfinite (hy) ||
	    !isfinite (speed) || n > 256 || (broken == 0 && n > 0))
		goto corrupt;
	for (i = 0; i < n; i++)
	{
		Piece  *p = g_new0 (Piece, 1);
		guint32 nc = lrg_state_buffer_read_uint32 (buf);
		guint32 has_body;
		gfloat  f[LRG_BODY2D_FLOATS];
		guint   k;

		g_ptr_array_add (read, p);
		if (!lrg_state_buffer_check (buf, NULL) || nc < 3 || nc > MAX_CORNERS)
			goto corrupt;
		p->n = nc;
		p->pts = g_new (gfloat, 2 * (gsize) nc);
		for (k = 0; k < 2 * nc; k++)
			if (!isfinite ((p->pts[k] = lrg_state_buffer_read_float (buf))))
				goto corrupt;
		p->cx = lrg_state_buffer_read_float (buf);
		p->cy = lrg_state_buffer_read_float (buf);
		p->age = lrg_state_buffer_read_double (buf);
		has_body = lrg_state_buffer_read_uint32 (buf);
		if (!lrg_state_buffer_check (buf, NULL) || !isfinite (p->cx) || !isfinite (p->cy) || !isfinite (p->age) ||
		    has_body > 1 || !lrg_body2d_read (buf, f))
			goto corrupt;
		g_array_append_vals (motion, f, LRG_BODY2D_FLOATS);
		g_array_append_val (bodied, has_body);
	}

	/* apply: the pieces as saved, bodies where they had them and a
	 * world is there */
	clear_pieces (self);
	self->broken = broken != 0;
	self->hit[0] = hx;
	self->hit[1] = hy;
	self->speed = speed;
	for (i = 0; i < read->len; i++)
	{
		Piece *p = g_ptr_array_index (read, i);

		if (g_array_index (bodied, guint32, i) != 0 && self->physics != NULL)
		{
			g_autofree gfloat *local = g_new (gfloat, 2 * (gsize) p->n);
			guint              k;

			for (k = 0; k < p->n; k++)
			{
				local[2 * k] = p->pts[2 * k] - p->cx;
				local[2 * k + 1] = p->pts[2 * k + 1] - p->cy;
			}
			p->body = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
			if (!lrg_rigid_body_set_polygon_shape (p->body, local, 2 * p->n))
				lrg_rigid_body_set_circle_shape (p->body, 0.1f);
			lrg_body2d_apply (p->body, &g_array_index (motion, gfloat, (gsize) i * LRG_BODY2D_FLOATS));
			lrg_physics_world_add_body (self->physics, p->body);
		}
		g_ptr_array_add (self->pieces, p);
	}
	g_ptr_array_set_size (read, 0);
	return TRUE;

corrupt:
	for (i = 0; i < read->len; i++)
	{
		Piece *p = g_ptr_array_index (read, i);

		g_free (p->pts);
		g_free (p);
	}
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	                     "sprite shatter state is invalid or truncated");
	return FALSE;
}

static void
lrg_sprite_shatter_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = ss_state_id;
	iface->save_state = ss_save_state;
	iface->load_state = ss_load_state;
}
