/* lrg-car-leaks-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What leaks out in a step is gathered until it makes a drop.  A drop falls straight down to
 * the first thing below: while a car drives, the wind takes it a little to the back, which
 * nobody could tell.  A puddle is as wide as its liquid spreads there (lrg-sessile.h), but
 * no thinner than what a rough road holds.  It is drawn by a decal of the world, which
 * multiplies what the ground shows: by what its liquid lets through, and by the darkness
 * that all that is wet has.
 *
 * With "burns" what can burn does, in the LrgFireSystem of the level.  A puddle lights when
 * the fire has made the cell above it hot enough, or when another that burns is near.  While
 * it burns it is a heat source like a fire3d, and it gets shallower by the burning rate of pools.
 * All of it then happens in the fixed step, for a fire is no mere look.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>

#include "../core/lrg-detmath-private.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-decal.h"
#include "../destruction/lrg-fire-component.h"
#include "../destruction/lrg-fire-system-private.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "../liquid/lrg-liquid.h"
#include "../physics/lrg-dynamics.h"
#include "../substance/lrg-sessile.h"
#include "../world3d/components/lrg-decal-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-car-leaks.h"
#include "lrg-car-leaks-component.h"
#include "lrg-vehicle-part-private.h"

#define DROP       5e-5         /* l: what falls off an edge, near 0.05 ml for water */
#define REACH      5.0f         /* m that a drop falls at most */
#define THINNEST   0.0007       /* m on asphalt: its texture holds that much.  A guess */
#define WATER_ANGLE 60.0        /* degrees, of water on a road that is not new.  A guess */
#define WIDEST     3.0          /* m: then it runs off somewhere */
#define NEAR       0.02f        /* m from its edge: a drop still splashes into it */
#define DEEP       0.12f        /* m that the box of a decal reaches above and below */
#define WET        0.55f        /* of its light: what wet asphalt still sends back, near Lekner and Dorf 1988 */
#define PICTURE    64           /* texels of the round shape */
#define FLAME      1200.0       /* K of the flames of a pool, near Babrauskas 1983 */
#define ABOVE      0.05         /* m over the ground: there the fire is asked how hot it is */
#define LEAST      1e-4         /* l: with less it goes out, and is gone */

/* What can burn.  @lights: K of a cell of the fire that sets light to it; a flame fills only a
 * part of a cell, so these are guesses, in the order of the flash points.  @rate, @grows: the
 * burning rate of a wide pool, kg/(m2 s), and how it grows with the width, 1/m: Babrauskas,
 * "Estimating large pool fire burning rates", 1983 (engine oil by that of transformer oil,
 * diesel by that of heavy fuel oil, brake fluid as that oil: a guess).  @spreads: m that its
 * flames leap to the next puddle: vapour of petrol does, the others hardly.  A guess.  @runs:
 * m/s that flames cross it: some 2 over vapour that burns already, centimetres over oil that
 * has to be warmed first.  @waits: s in such heat until it burns, or a cell of the fire would
 * carry flames on as fast as steps go.  Orders of size only. */
typedef struct
{
	const gchar *name;
	gdouble      lights, rate, grows, spreads, runs, waits;
} Fuel;

static const Fuel fuels[] = {
	{ "petrol", 420.0, 0.055, 2.1, 0.5, 2.0, 0.3 },
	{ "ethanol", 440.0, 0.015, 100.0, 0.4, 1.5, 0.4 },
	{ "diesel", 560.0, 0.035, 1.7, 0.15, 0.1, 3.0 },
	{ "crude-oil", 560.0, 0.034, 2.8, 0.15, 0.1, 3.0 },
	{ "engine-oil", 680.0, 0.039, 0.7, 0.1, 0.03, 8.0 },
	{ "oil", 680.0, 0.039, 0.7, 0.1, 0.03, 8.0 },
	{ "brake-fluid", 620.0, 0.039, 0.7, 0.1, 0.03, 6.0 }
};

typedef struct
{
	gchar     *name;
	LrgLiquid *is;
	gdouble    angle, capillary;
	gint       fuel;            /* of fuels[], or -1 */
} Kind;

typedef struct
{
	gchar  *name;           /* of the leak */
	gdouble hangs;          /* l that did not fall yet */
} Edge;

typedef struct
{
	guint     kind;
	gfloat    at[3];
	gfloat    up[3];
	gdouble   litres;
	gfloat    radius;
	guint     burns;            /* 1: it does; 2: from this step on, within burn() */
	gdouble   age;              /* s that it has burned */
	gdouble   hot;              /* s that it was hot enough to */
	LrgDecal *decal;
} Puddle;

struct _LrgCarLeaksComponent
{
	LrgComponent parent_instance;

	guint        max_puddles;
	gfloat       strength;
	gboolean     burns;

	GArray      *kinds;      /* Kind */
	GArray      *edges;      /* Edge */
	GArray      *puddles;    /* Puddle, the oldest first */
	LrgDecalSet *set;        /* ref */
	GrlTexture  *round;
};

G_DEFINE_FINAL_TYPE (LrgCarLeaksComponent, lrg_car_leaks_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_STRENGTH,
	PROP_MAX_PUDDLES,
	PROP_BURNS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
kind_clear (gpointer data)
{
	Kind *kind = (Kind *) data;

	g_clear_pointer (&kind->name, g_free);
	g_clear_pointer (&kind->is, lrg_liquid_free);
}

static void
edge_clear (gpointer data)
{
	g_clear_pointer (&((Edge *) data)->name, g_free);
}

static void
remove_puddle (LrgCarLeaksComponent *self,
               guint                 index)
{
	Puddle *p = &g_array_index (self->puddles, Puddle, index);

	if (p->decal != NULL && self->set != NULL)
		lrg_decal_set_remove (self->set, p->decal);
	g_clear_object (&p->decal);
	g_array_remove_index (self->puddles, index);
}

void
lrg_car_leaks_component_clear (LrgCarLeaksComponent *self)
{
	g_return_if_fail (LRG_IS_CAR_LEAKS_COMPONENT (self));

	while (self->puddles->len > 0)
		remove_puddle (self, self->puddles->len - 1);
}

/* The number of a liquid in the list, or -1 for a name that is none. */
static gint
find_kind (LrgCarLeaksComponent *self,
           const gchar          *name)
{
	Kind  kind = { 0 };
	guint i;

	for (i = 0; i < self->kinds->len; i++)
		if (strcmp (g_array_index (self->kinds, Kind, i).name, name) == 0)
			return (gint) i;
	kind.is = lrg_liquid_new_preset (name);
	if (kind.is == NULL)
		return -1;
	kind.name = g_strdup (name);
	kind.fuel = -1;
	for (i = 0; i < G_N_ELEMENTS (fuels); i++)
		if (strcmp (fuels[i].name, name) == 0)
			kind.fuel = (gint) i;
	kind.angle = lrg_sessile_get_angle_of (kind.is, WATER_ANGLE);
	kind.capillary = lrg_sessile_get_capillary_length (kind.is, 9.81);
	g_array_append_val (self->kinds, kind);
	return (gint) self->kinds->len - 1;
}

/* A round patch whose edge is not quite a circle, white with its cover in alpha. */
static GrlTexture *
get_round (LrgCarLeaksComponent *self)
{
	guint8              pixels[PICTURE * PICTURE * 4];
	g_autoptr(GrlImage) image = NULL;
	gint                x, y;

	if (self->round != NULL || !IsWindowReady ())
		return self->round;
	for (y = 0; y < PICTURE; y++)
		for (x = 0; x < PICTURE; x++)
		{
			const gfloat u = ((gfloat) x + 0.5f) / (PICTURE * 0.5f) - 1.0f;
			const gfloat v = ((gfloat) y + 0.5f) / (PICTURE * 0.5f) - 1.0f;
			const gfloat a = atan2f (v, u);
			const gfloat edge = 0.88f + 0.05f * sinf (3.0f * a + 1.0f) + 0.03f * sinf (5.0f * a + 4.0f) + 0.02f * sinf (9.0f * a);
			const gfloat in = CLAMP ((edge - sqrtf (u * u + v * v)) / 0.06f, 0.0f, 1.0f);
			guint8      *to = &pixels[(y * PICTURE + x) * 4];

			to[0] = to[1] = to[2] = 255;
			to[3] = (guint8) (in * 255.0f + 0.5f);
		}
	image = grl_image_new_from_pixels (PICTURE, PICTURE, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
	if (image != NULL)
		self->round = grl_texture_new_from_image (image);
	return self->round;
}

/* How wide it lies, and what of the ground is seen through it. */
static void
shape_puddle (LrgCarLeaksComponent *self,
              Puddle               *p)
{
	const Kind   *kind = &g_array_index (self->kinds, Kind, p->kind);
	const gdouble volume = p->litres * 1e-3;
	const gfloat  up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat        turn[4], cross[3], size[3], color[3];
	gdouble       radius, deep, length;
	guint         k;

	lrg_sessile_get_shape (volume, kind->angle, kind->capillary, &radius, NULL);
	radius = MIN (radius, sqrt (volume / (G_PI * THINNEST)));
	radius = MIN (radius, WIDEST);
	/* a pool that burns gets shallower and not narrower */
	p->radius = p->burns ? MAX (p->radius, (gfloat) radius) : (gfloat) radius;
	if (p->decal == NULL)
		return;

	/* the box stands on the ground: turned from upright to its normal */
	cross[0] = up[1] * p->up[2] - up[2] * p->up[1];
	cross[1] = up[2] * p->up[0] - up[0] * p->up[2];
	cross[2] = up[0] * p->up[1] - up[1] * p->up[0];
	turn[0] = cross[0];
	turn[1] = cross[1];
	turn[2] = cross[2];
	turn[3] = 1.0f + p->up[1];
	length = sqrt ((gdouble) (turn[0] * turn[0] + turn[1] * turn[1] + turn[2] * turn[2] + turn[3] * turn[3]));
	if (length > 1e-3)
		for (k = 0; k < 4; k++)
			turn[k] = (gfloat) (turn[k] / length);
	else
	{
		turn[0] = 1.0f;
		turn[1] = turn[2] = turn[3] = 0.0f;
	}
	/* each lies another way round, or a trail is seen to be one picture many times */
	{
		const gfloat half = 1.7f * (p->at[0] + 2.3f * p->at[2]);
		const gfloat was[4] = { turn[0], turn[1], turn[2], turn[3] };
		const gfloat c = cosf (half);
		const gfloat n = sinf (half);

		turn[0] = was[0] * c - was[2] * n;
		turn[1] = was[1] * c + was[3] * n;
		turn[2] = was[2] * c + was[0] * n;
		turn[3] = was[3] * c - was[1] * n;
	}
	/* the picture is a little smaller than its square */
	size[0] = size[2] = 2.0f * p->radius / 0.88f;
	size[1] = DEEP * 2.0f;
	lrg_decal_set_trs (p->decal, p->at, turn, size);

	/* light goes through it down and up again */
	deep = volume / (G_PI * p->radius * p->radius);
	for (k = 0; k < 3; k++)
		color[k] = WET * (gfloat) exp (-2.0 * deep * kind->is->absorption[k]);
	lrg_decal_set_color (p->decal, color[0], color[1], color[2], 1.0f);
	lrg_decal_set_opacity (p->decal, self->strength);
}

/* The smallest of the older half goes: otherwise a car that drips as it drives off would
 * take the puddle away that it stood over. */
static void
make_room (LrgCarLeaksComponent *self,
           guint                 most)
{
	while (self->puddles->len > most)
	{
		guint i, least = 0;

		for (i = 1; i < (self->puddles->len + 1) / 2; i++)
			if (g_array_index (self->puddles, Puddle, i).litres < g_array_index (self->puddles, Puddle, least).litres)
				least = i;
		remove_puddle (self, least);
	}
}

static void
land (LrgCarLeaksComponent *self,
      LrgWorld3D           *world,
      guint                 kind,
      const gfloat         *at,
      const gfloat         *up,
      gdouble               litres)
{
	Puddle new_one = { 0 };
	guint  i;

	/* the newest first: that is where the last drop fell */
	for (i = self->puddles->len; i-- > 0;)
	{
		Puddle      *p = &g_array_index (self->puddles, Puddle, i);
		const gfloat d[3] = { at[0] - p->at[0], at[1] - p->at[1], at[2] - p->at[2] };

		if (p->kind != kind || sqrtf (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) > p->radius + NEAR)
			continue;
		p->litres += litres;
		shape_puddle (self, p);
		return;
	}
	if (self->max_puddles == 0)
		return;
	make_room (self, self->max_puddles - 1);
	new_one.kind = kind;
	new_one.litres = litres;
	memcpy (new_one.at, at, sizeof new_one.at);
	memcpy (new_one.up, up, sizeof new_one.up);
	/* a square without its picture would be worse than nothing */
	if (get_round (self) != NULL)
	{
		LrgDecalSet *set = lrg_decal_component_get_world_set (world);

		if (self->set != set)
			g_set_object (&self->set, set);
		new_one.decal = lrg_decal_new ();
		lrg_decal_set_albedo_texture (new_one.decal, self->round);
		lrg_decal_set_blend (new_one.decal, LRG_DECAL_BLEND_MULTIPLY);
		lrg_decal_set_channels (new_one.decal, LRG_DECAL_CHANNEL_ALBEDO | LRG_DECAL_CHANNEL_ROUGHNESS);
		lrg_decal_set_roughness (new_one.decal, 0.08f);
		shape_puddle (self, &new_one);
		lrg_decal_set_add (self->set, new_one.decal);
	}
	else
		shape_puddle (self, &new_one);
	g_array_append_val (self->puddles, new_one);
}

static Edge *
find_edge (LrgCarLeaksComponent *self,
           const gchar          *name)
{
	Edge  edge = { 0 };
	guint i;

	for (i = 0; i < self->edges->len; i++)
		if (strcmp (g_array_index (self->edges, Edge, i).name, name) == 0)
			return &g_array_index (self->edges, Edge, i);
	/* names that come and go for ever must not fill the memory */
	if (self->edges->len >= 2 * LRG_CAR_LEAKS_MOST)
		g_array_remove_index (self->edges, 0);
	edge.name = g_strdup (name);
	g_array_append_val (self->edges, edge);
	return &g_array_index (self->edges, Edge, self->edges->len - 1);
}

/* What ran out in @delta seconds falls. */
static void
leak_out (LrgComponent *component,
          gfloat        delta)
{
	LrgCarLeaksComponent *self = LRG_CAR_LEAKS_COMPONENT (component);
	LrgDynamicsWorld     *physics = NULL;
	LrgEntity3D          *entity = NULL;
	LrgMotorVehicle      *vehicle = _lrg_vehicle_part_find (component, &entity);
	LrgWorld3D           *world = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	LrgCarLeaks          *list;
	gfloat                m[16];
	guint                 body, i, n;

	if (vehicle == NULL || world == NULL || !(delta > 0.0f))
		return;
	list = lrg_car_leaks_ensure (G_OBJECT (entity));
	n = lrg_car_leaks_get_count (list);
	body = lrg_motor_vehicle_get_body (vehicle, &physics);
	if (n == 0 || physics == NULL)
		return;
	lrg_entity3d_get_world_matrix (entity, m);
	for (i = 0; i < n; i++)
	{
		const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
		LrgCarLeak   leak;
		LrgRayHit    hit;
		Edge        *edge;
		gfloat       from[3], at[3];
		gdouble      falls;
		gint         kind;
		guint        k;

		if (!lrg_car_leaks_get (list, i, &leak))
			continue;
		edge = find_edge (self, leak.name);
		edge->hangs += leak.rate * (gdouble) delta;
		if (edge->hangs < DROP)
			continue;
		falls = edge->hangs;
		edge->hangs = 0.0;
		kind = find_kind (self, leak.liquid);
		if (kind < 0)
			continue;
		for (k = 0; k < 3; k++)
			from[k] = (gfloat) ((gdouble) m[k] * leak.place[0] + (gdouble) m[4 + k] * leak.place[1] + (gdouble) m[8 + k] * leak.place[2]) + m[12 + k];
		if (!lrg_dynamics_world_raycast (physics, from, down, REACH, G_MAXUINT32, body, &hit))
			continue;
		memcpy (at, from, sizeof at);
		at[1] -= hit.fraction;
		land (self, world, (guint) kind, at, hit.normal, falls);
	}
}

static const Fuel *
fuel_of (LrgCarLeaksComponent *self,
         const Puddle         *p)
{
	const gint fuel = g_array_index (self->kinds, Kind, p->kind).fuel;

	return fuel >= 0 ? &fuels[fuel] : NULL;
}

/* One step of all that burns. */
static void
burn (LrgCarLeaksComponent *self,
      LrgFireSystem        *fire,
      gdouble               seconds)
{
	guint i, k;

	/* what lights in this step does so by what burned before it, whatever the order */
	for (i = 0; i < self->puddles->len; i++)
	{
		Puddle       *p = &g_array_index (self->puddles, Puddle, i);
		const Fuel   *fuel = fuel_of (self, p);
		const gdouble at[3] = { (gdouble) p->at[0], (gdouble) p->at[1] + ABOVE, (gdouble) p->at[2] };

		if (fuel == NULL || p->burns)
			continue;
		p->hot = lrg_fire_system_sample_temperature (fire, at) >= fuel->lights ? p->hot + seconds : 0.0;
		if (p->hot >= fuel->waits)
		{
			p->burns = 2;
			p->age = 0.0;
			continue;
		}
		for (k = 0; k < self->puddles->len && p->burns == 0; k++)
		{
			const Puddle *other = &g_array_index (self->puddles, Puddle, k);
			const gdouble x = (gdouble) (p->at[0] - other->at[0]), y = (gdouble) (p->at[1] - other->at[1]), z = (gdouble) (p->at[2] - other->at[2]);
			/* no further than flames have come since it burns */
			const gdouble reach = MIN ((gdouble) (p->radius + other->radius) + fuel->spreads, fuel->runs * other->age);

			if (other->burns == 1 && x * x + y * y + z * z < reach * reach)
			{
				p->burns = 2;
				p->age = 0.0;
			}
		}
	}
	for (i = self->puddles->len; i-- > 0;)
	{
		Puddle       *p = &g_array_index (self->puddles, Puddle, i);
		const Fuel   *fuel = fuel_of (self, p);
		const gdouble at[3] = { (gdouble) p->at[0], (gdouble) p->at[1] + ABOVE, (gdouble) p->at[2] };
		const gdouble r = (gdouble) p->radius;
		gdouble       kilograms;

		if (!p->burns)
			continue;
		p->burns = 1;
		p->age += seconds;
		(void) lrg_fire_system_ignite (fire, at, r, FLAME);
		kilograms = fuel->rate * (1.0 - lrg_det_exp (-fuel->grows * 2.0 * r)) * G_PI * r * r * seconds;
		p->litres -= kilograms / (gdouble) g_array_index (self->kinds, Kind, p->kind).is->density * 1e3;
		if (p->litres < LEAST)
			remove_puddle (self, i);
		else
			shape_puddle (self, p);
	}
}

typedef struct
{
	LrgFireSystem *fire;
	LrgFirePool   *pools;
	guint          n;
	gfloat         eye[3];
} Flames;

static void
flames_free (gpointer data)
{
	Flames *flames = (Flames *) data;

	g_clear_object (&flames->fire);
	g_free (flames->pools);
	g_free (flames);
}

static void
draw_flames (const LrgRenderItem *item,
             LrgRenderCategory    category,
             gpointer             pass_data)
{
	const Flames         *flames = (const Flames *) item->user_data;
	g_autoptr(GrlVector3) eye = grl_vector3_new (flames->eye[0], flames->eye[1], flames->eye[2]);

	(void) category;
	(void) pass_data;
	_lrg_fire_system_draw_pools (flames->fire, flames->pools, flames->n, eye);
}

/* The fire of the level shows only what has a cell of its own to burn; these have none. */
static void
lrg_car_leaks_component_collect_render (LrgComponent  *component,
                                        LrgRenderList *list)
{
	LrgCarLeaksComponent *self = LRG_CAR_LEAKS_COMPONENT (component);
	LrgWorld3D           *world = lrg_component_get_world3d (component);
	const guint           n = self->burns && world != NULL ? lrg_car_leaks_component_get_n_burning (self) : 0;
	LrgFireSystem        *fire = n > 0 ? lrg_fire_component_find (world) : NULL;
	LrgRenderItem         item;
	Flames               *flames;
	guint                 i, k;

	if (fire == NULL || !(self->strength > 0.0f))
		return;
	lrg_render_item_init_for_entity (&item, lrg_component_get_entity (component), component);
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED);
	item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | 0x204u;
	if (!lrg_render_list_accepts (list, &item))
		return;
	lrg_fire_system_set_time (fire, lrg_world3d_get_time (world));
	flames = g_new0 (Flames, 1);
	flames->fire = g_object_ref (fire);
	flames->pools = g_new0 (LrgFirePool, n);
	for (i = 0; i < self->puddles->len; i++)
	{
		const Puddle *p = &g_array_index (self->puddles, Puddle, i);

		if (!p->burns)
			continue;
		for (k = 0; k < 3; k++)
			flames->pools[flames->n].at[k] = p->at[k];
		flames->pools[flames->n++].radius = p->radius;
	}
	lrg_render_list_get_eye (list, flames->eye);
	item.draw_func = draw_flames;
	item.user_data = flames;
	item.user_data_destroy = flames_free;
	lrg_render_list_add (list, &item);
}

/* Without a fire these are only looks, and a picture is often enough for them. */
static void
lrg_car_leaks_component_late_update (LrgComponent *component,
                                     gfloat        delta)
{
	if (!LRG_CAR_LEAKS_COMPONENT (component)->burns)
		leak_out (component, delta);
}

static void
lrg_car_leaks_component_fixed_update (LrgComponent *component,
                                      gfloat        step)
{
	LrgCarLeaksComponent *self = LRG_CAR_LEAKS_COMPONENT (component);
	LrgWorld3D           *world = lrg_component_get_world3d (component);
	LrgFireSystem        *fire;

	if (!self->burns || world == NULL || !(step > 0.0f))
		return;
	leak_out (component, step);
	fire = self->puddles->len > 0 ? lrg_fire_component_find (world) : NULL;
	if (fire != NULL)
	{
		g_autoptr(LrgFireSystem) keep = g_object_ref (fire);

		burn (self, keep, (gdouble) step);
	}
}

guint
lrg_car_leaks_component_light (LrgCarLeaksComponent *self,
                               const gfloat         *position,
                               gfloat                radius)
{
	guint i, n = 0;

	g_return_val_if_fail (LRG_IS_CAR_LEAKS_COMPONENT (self), 0);
	g_return_val_if_fail (position != NULL, 0);

	for (i = 0; self->burns && i < self->puddles->len; i++)
	{
		Puddle      *p = &g_array_index (self->puddles, Puddle, i);
		const gfloat x = p->at[0] - position[0], y = p->at[1] - position[1], z = p->at[2] - position[2];

		if (p->burns || fuel_of (self, p) == NULL || sqrtf (x * x + y * y + z * z) > p->radius + MAX (radius, 0.0f))
			continue;
		p->burns = 1;
		p->age = 0.0;
		n++;
	}
	return n;
}

guint
lrg_car_leaks_component_get_n_burning (LrgCarLeaksComponent *self)
{
	guint i, n = 0;

	g_return_val_if_fail (LRG_IS_CAR_LEAKS_COMPONENT (self), 0);
	for (i = 0; i < self->puddles->len; i++)
		n += g_array_index (self->puddles, Puddle, i).burns ? 1u : 0u;
	return n;
}

guint
lrg_car_leaks_component_get_n_puddles (LrgCarLeaksComponent *self)
{
	g_return_val_if_fail (LRG_IS_CAR_LEAKS_COMPONENT (self), 0);
	return self->puddles->len;
}

gboolean
lrg_car_leaks_component_get_puddle (LrgCarLeaksComponent  *self,
                                    guint                  index,
                                    const gchar          **out_liquid,
                                    gfloat                *out_position,
                                    gfloat                *out_radius,
                                    gdouble               *out_litres)
{
	const Puddle *p;

	g_return_val_if_fail (LRG_IS_CAR_LEAKS_COMPONENT (self), FALSE);

	if (index >= self->puddles->len)
		return FALSE;
	p = &g_array_index (self->puddles, Puddle, index);
	if (out_liquid != NULL)
		*out_liquid = g_array_index (self->kinds, Kind, p->kind).name;
	if (out_position != NULL)
		memcpy (out_position, p->at, sizeof p->at);
	if (out_radius != NULL)
		*out_radius = p->radius;
	if (out_litres != NULL)
		*out_litres = p->litres;
	return TRUE;
}

/* The systems report from the first step on, not only once something was drawn. */
static void
lrg_car_leaks_component_world_entered (LrgComponent *component,
                                       LrgWorld3D   *world)
{
	LrgEntity3D *entity = NULL;

	(void) world;
	if (_lrg_vehicle_part_find (component, &entity) != NULL && entity != NULL)
		(void) lrg_car_leaks_ensure (G_OBJECT (entity));
}

static void
lrg_car_leaks_component_world_exited (LrgComponent *component,
                                      LrgWorld3D   *world)
{
	LrgCarLeaksComponent *self = LRG_CAR_LEAKS_COMPONENT (component);

	(void) world;
	lrg_car_leaks_component_clear (self);
	g_clear_object (&self->set);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_car_leaks_component_finalize (GObject *object)
{
	LrgCarLeaksComponent *self = LRG_CAR_LEAKS_COMPONENT (object);

	lrg_car_leaks_component_clear (self);
	g_clear_object (&self->set);
	g_clear_object (&self->round);
	g_clear_pointer (&self->kinds, g_array_unref);
	g_clear_pointer (&self->edges, g_array_unref);
	g_clear_pointer (&self->puddles, g_array_unref);
	G_OBJECT_CLASS (lrg_car_leaks_component_parent_class)->finalize (object);
}

static void
lrg_car_leaks_component_get_property (GObject    *object,
                                      guint       id,
                                      GValue     *value,
                                      GParamSpec *pspec)
{
	LrgCarLeaksComponent *self = LRG_CAR_LEAKS_COMPONENT (object);

	switch (id)
	{
	case PROP_STRENGTH:
		g_value_set_float (value, self->strength);
		break;
	case PROP_MAX_PUDDLES:
		g_value_set_uint (value, self->max_puddles);
		break;
	case PROP_BURNS:
		g_value_set_boolean (value, self->burns);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_car_leaks_component_set_property (GObject      *object,
                                      guint         id,
                                      const GValue *value,
                                      GParamSpec   *pspec)
{
	LrgCarLeaksComponent *self = LRG_CAR_LEAKS_COMPONENT (object);
	guint                 i;

	switch (id)
	{
	case PROP_STRENGTH:
		self->strength = g_value_get_float (value);
		for (i = 0; i < self->puddles->len; i++)
			if (g_array_index (self->puddles, Puddle, i).decal != NULL)
				lrg_decal_set_opacity (g_array_index (self->puddles, Puddle, i).decal, self->strength);
		break;
	case PROP_MAX_PUDDLES:
		self->max_puddles = g_value_get_uint (value);
		make_room (self, self->max_puddles);
		break;
	case PROP_BURNS:
		self->burns = g_value_get_boolean (value);
		for (i = 0; !self->burns && i < self->puddles->len; i++)
			g_array_index (self->puddles, Puddle, i).burns = 0;
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_car_leaks_component_class_init (LrgCarLeaksComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);

	object_class->finalize = lrg_car_leaks_component_finalize;
	object_class->get_property = lrg_car_leaks_component_get_property;
	object_class->set_property = lrg_car_leaks_component_set_property;
	component_class->collect_render = lrg_car_leaks_component_collect_render;
	component_class->fixed_update = lrg_car_leaks_component_fixed_update;
	component_class->late_update = lrg_car_leaks_component_late_update;
	component_class->world_entered = lrg_car_leaks_component_world_entered;
	component_class->world_exited = lrg_car_leaks_component_world_exited;

	/**
	 * LrgCarLeaksComponent:strength:
	 *
	 * How much of the puddles is seen: 0 nothing, 1 all.
	 *
	 * Since: 0.48
	 */
	properties[PROP_STRENGTH] = g_param_spec_float ("strength", NULL, "How much of the puddles is seen", 0.0f, 1.0f, 1.0f,
	                                                G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgCarLeaksComponent:max-puddles:
	 *
	 * How many there are at most; then the smallest of the older half goes.
	 *
	 * Since: 0.48
	 */
	properties[PROP_MAX_PUDDLES] = g_param_spec_uint ("max-puddles", NULL, "How many puddles there are at most", 0, 512, 96,
	                                                  G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgCarLeaksComponent:burns:
	 *
	 * Whether puddles of what can burn catch fire from the #LrgFireSystem of the level, and
	 * feed it.  A level without a `fire3d` has none, and nothing burns there.
	 *
	 * Since: 0.50.1
	 */
	properties[PROP_BURNS] = g_param_spec_boolean ("burns", NULL, "Whether fuel on the ground can burn", FALSE,
	                                               G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_car_leaks_component_init (LrgCarLeaksComponent *self)
{
	self->kinds = g_array_new (FALSE, FALSE, sizeof (Kind));
	g_array_set_clear_func (self->kinds, kind_clear);
	self->edges = g_array_new (FALSE, FALSE, sizeof (Edge));
	g_array_set_clear_func (self->edges, edge_clear);
	self->puddles = g_array_new (FALSE, FALSE, sizeof (Puddle));
}

LrgCarLeaksComponent *
lrg_car_leaks_component_new (void)
{
	return (LrgCarLeaksComponent *) g_object_new (LRG_TYPE_CAR_LEAKS_COMPONENT, NULL);
}
