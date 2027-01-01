/* lrg-ground-spray.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Lumps are one mesh of 80 triangles that each of them dents in its own way.  They fly as
 * stones do, come down on the ground and stay, until the ring that they are kept in needs
 * their place.  Dust is a particle system for each soil that makes any, drawn as balls that
 * let light through.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "../core/lrg-prewarm.h"
#include "../core/lrg-prewarmable.h"
#include "../graphics/lrg-glsl-private.h"
#include "../graphics/lrg-gpu-thread-private.h"
#include "../graphics/lrg-light-set-private.h"
#include "../graphics/lrg-material-private.h"
#include "../graphics/lrg-scene-copy-private.h"
#include "../particles/lrg-particle-asset.h"
#include "../particles/lrg-particle-system.h"
#include "lrg-ground-glsl-private.h"
#include "lrg-ground-private.h"
#include "lrg-ground-renderer-private.h"
#include "lrg-ground-spray-private.h"
#include "lrg-ground-weather.h"

#define SOILS    ((guint) LRG_GROUND_SOILS)
#define CORNERS  (42)
#define FACES    (80)
#define AT_ONCE  (40u)                  /* lumps of one throw */
#define LOOKS_AT (96u)                  /* lumps that lie, looked after in each step */

typedef struct
{
	gfloat place[3];
	gfloat velocity[3];
	gfloat axis[3];
	gfloat turn;                    /* rad */
	gfloat spin;                    /* rad/s */
	gfloat size;                    /* m, radius */
	gfloat seed;
	guint8 soil;
	guint8 state;                   /* 0 none, 1 flies, 2 lies */
	guint8 bounced;
	guint8 wet;
} Lump;

typedef struct
{
	gfloat place[4];                /* and radius */
	gfloat turn[4];                 /* quaternion */
	gfloat more[4];                 /* soil, seed, longer, flat */
} LumpInstance;

typedef struct
{
	gdouble place[3];
	gfloat  turn[4];
	gfloat  size;
	gfloat  seed;
	guint   soil;
} Carried;

typedef struct
{
	gfloat place[4];                /* and radius */
	gfloat light[4];                /* and how thick */
	gfloat color[4];                /* and seed */
	gfloat away;
} Puff;

#define BULLET (0.3)        /* m: a crater that is no wider is that of a bullet, or of a pinch of powder */

typedef enum
{
	DUST_WHEEL,
	DUST_BLAST,
	DUST_BULLET
} DustKind;

struct _LrgGroundSpray
{
	GObject            parent_instance;

	LrgGroundRenderer *renderer;
	LrgParticleRng     rng;
	guint64            seed;
	Lump              *lumps;
	guint              room;
	guint              next;
	guint              looked;
	guint              flying;
	guint              lying;
	gdouble            owed[SOILS];         /* kg that wait to be thrown */
	gdouble            dust_owed[SOILS];
	guint              puff_room;
	LrgParticleSystem *dust[SOILS];
	LrgParticleSystem *cloud[2u * SOILS];   /* that of blasts: larger puffs, and slower; then that of bullets */
	LrgParticleModule *sizes[SOILS];        /* of the puffs of bullets */
	LrgParticleModule *winds[SOILS];
	gfloat             wind[3];
	GArray            *carried;             /* Carried */

	gboolean           tried;
	gboolean           ok;
	GrlShader         *picture;
	GrlShader         *depth;
	Shader             dust_shader;
	LrgLightSet       *lights;
	guint              vao;
	guint              vbo;
	guint              index;
	guint              stream;
	guint              stream_room;
	guint              puff_vao;
	guint              puff_vbo;
	guint              puff_vbo_room;
	GArray            *instances;
	GArray            *puffs;
	SceneCopy          scene;
};

static void lrg_ground_spray_prewarmable_init (LrgPrewarmableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgGroundSpray, lrg_ground_spray, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE, lrg_ground_spray_prewarmable_init))

/* How a soil comes apart: guesses. */
typedef struct
{
	gfloat   small;         /* m, radius of the smallest lump that is drawn */
	gfloat   large;
	gfloat   share;         /* of what is thrown, that is lumps to be seen */
	gfloat   bounce;
	gfloat   splat;         /* how flat it lies */
	gfloat   longer;        /* how much its speed draws it out */
} Pieces;

static const Pieces pieces[] = {
	{ 0.0018f, 0.0050f, 0.05f, 0.0f, 0.4f, 0.3f },          /* sand */
	{ 0.0040f, 0.0140f, 0.60f, 0.35f, 0.0f, 0.0f },         /* gravel */
	{ 0.0040f, 0.0260f, 0.60f, 0.15f, 0.1f, 0.0f },         /* loam */
	{ 0.0050f, 0.0320f, 0.80f, 0.08f, 0.2f, 0.1f },         /* clay */
	{ 0.0030f, 0.0170f, 0.70f, 0.0f, 0.75f, 0.9f },         /* mud */
	{ 0.0040f, 0.0260f, 0.35f, 0.0f, 0.2f, 0.0f }           /* snow */
};

/* ==== the object ==== */

static void
drop_dust (LrgGroundSpray *self)
{
	guint i;

	for (i = 0; i < SOILS; i++)
	{
		g_clear_object (&self->winds[i]);
		g_clear_object (&self->dust[i]);
		g_clear_object (&self->cloud[i]);
		g_clear_object (&self->cloud[SOILS + i]);
		g_clear_object (&self->sizes[i]);
	}
}

static void
lrg_ground_spray_finalize (GObject *object)
{
	LrgGroundSpray *self = LRG_GROUND_SPRAY (object);

	lrg_ground_spray_release_gpu (self);
	drop_dust (self);
	g_free (self->lumps);
	g_array_unref (self->instances);
	g_array_unref (self->puffs);
	g_array_unref (self->carried);
	g_clear_object (&self->renderer);
	G_OBJECT_CLASS (lrg_ground_spray_parent_class)->finalize (object);
}

static void
lrg_ground_spray_class_init (LrgGroundSprayClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_ground_spray_finalize;
}

static void
lrg_ground_spray_init (LrgGroundSpray *self)
{
	self->room = 3000;
	self->puff_room = 300;
	self->seed = 1;
	lrg_particle_rng_seed (&self->rng, self->seed);
	self->instances = g_array_new (FALSE, FALSE, sizeof (LumpInstance));
	self->puffs = g_array_new (FALSE, FALSE, sizeof (Puff));
	self->carried = g_array_new (FALSE, FALSE, sizeof (Carried));
	lrg_prewarm_track (LRG_PREWARMABLE (self));
}

LrgGroundSpray *
lrg_ground_spray_new (LrgGroundRenderer *renderer)
{
	LrgGroundSpray *self;

	g_return_val_if_fail (LRG_IS_GROUND_RENDERER (renderer), NULL);
	self = g_object_new (LRG_TYPE_GROUND_SPRAY, NULL);
	self->renderer = g_object_ref (renderer);
	return self;
}

void
lrg_ground_spray_clear (LrgGroundSpray *self)
{
	g_return_if_fail (LRG_IS_GROUND_SPRAY (self));
	g_clear_pointer (&self->lumps, g_free);
	self->next = self->looked = self->flying = self->lying = 0;
	memset (self->owed, 0, sizeof self->owed);
	memset (self->dust_owed, 0, sizeof self->dust_owed);
	drop_dust (self);
}

void
lrg_ground_spray_set_room (LrgGroundSpray *self,
                           guint           lumps,
                           guint           puffs)
{
	g_return_if_fail (LRG_IS_GROUND_SPRAY (self));
	lrg_ground_spray_clear (self);
	self->room = MIN (lumps, 20000u);
	self->puff_room = MIN (puffs, 2000u);
}

void
lrg_ground_spray_set_seed (LrgGroundSpray *self,
                           guint64         seed)
{
	g_return_if_fail (LRG_IS_GROUND_SPRAY (self));
	self->seed = seed;
	lrg_particle_rng_seed (&self->rng, seed);
}

void
lrg_ground_spray_set_wind (LrgGroundSpray *self,
                           const gfloat   *wind)
{
	GrlVector3 v;
	guint      i;

	g_return_if_fail (LRG_IS_GROUND_SPRAY (self));
	g_return_if_fail (wind != NULL);
	for (i = 0; i < 3; i++)
		self->wind[i] = isfinite (wind[i]) ? CLAMP (wind[i], -100.0f, 100.0f) : 0.0f;
	v.x = self->wind[0];
	v.y = self->wind[1];
	v.z = self->wind[2];
	for (i = 0; i < SOILS; i++)
		if (self->winds[i] != NULL)
			g_object_set (self->winds[i], "velocity", &v, NULL);
}

void
lrg_ground_spray_count (LrgGroundSpray *self,
                        guint          *out_flying,
                        guint          *out_lying,
                        guint          *out_puffs)
{
	guint i;

	g_return_if_fail (LRG_IS_GROUND_SPRAY (self));
	if (out_flying != NULL)
		*out_flying = self->flying;
	if (out_lying != NULL)
		*out_lying = self->lying;
	if (out_puffs == NULL)
		return;
	*out_puffs = 0;
	for (i = 0; i < SOILS; i++)
		if (self->dust[i] != NULL)
			*out_puffs += lrg_particle_system_get_active_count (self->dust[i]);
	for (i = 0; i < 2u * SOILS; i++)
		if (self->cloud[i] != NULL)
			*out_puffs += lrg_particle_system_get_active_count (self->cloud[i]);
}

/* ==== throwing ==== */

static gfloat
between (LrgGroundSpray *self,
         gfloat          low,
         gfloat          high)
{
	return lrg_particle_rng_range (&self->rng, low, high);
}

static void
set_range (LrgParticleModule *module,
           const gchar       *name,
           gfloat             low,
           gfloat             high)
{
	GrlVector2 v;

	v.x = low;
	v.y = high;
	g_object_set (module, name, &v, NULL);
}

/* Puffs of a wheel, those over a crater, larger ones that hang longer, or those of a bullet.  How
 * long is a guess. */
static void
make_dust (LrgGroundSpray *self,
           guint           soil,
           DustKind        kind)
{
	const gboolean               blast = kind == DUST_BLAST;
	const gboolean               spurt = kind == DUST_BULLET;
	g_autoptr(LrgParticleModule) shape = lrg_particle_module_new ("shape");
	g_autoptr(LrgParticleModule) speed = lrg_particle_module_new ("velocity");
	g_autoptr(LrgParticleModule) life = lrg_particle_module_new ("lifetime");
	g_autoptr(LrgParticleModule) size = lrg_particle_module_new ("size");
	g_autoptr(LrgParticleModule) falls = lrg_particle_module_new ("gravity");
	g_autoptr(LrgParticleModule) swirls = lrg_particle_module_new ("turbulence");
	LrgParticleSystem           *system = lrg_particle_system_new (self->puff_room);
	GrlVector3                   v;

	if (self->winds[soil] == NULL)
		self->winds[soil] = lrg_particle_module_new ("wind");
	g_object_set (shape, "radius", spurt ? 0.01f : 0.05f, NULL);
	set_range (speed, "speed", 0.05f, spurt ? 0.15f : 0.5f);
	set_range (life, "lifetime", blast ? 2.5f : spurt ? 0.4f : 0.9f, blast ? 8.0f : spurt ? 1.5f : 2.6f);
	set_range (size, "size", blast ? 2.0f : 0.7f, blast ? 4.5f : 1.3f);
	/* grains sink slowly through the air */
	v.x = 0.0f;
	v.y = -0.35f;
	v.z = 0.0f;
	g_object_set (falls, "gravity", &v, NULL);
	g_object_set (swirls, "amplitude", spurt ? 0.25f : 0.8f, "frequency", 0.9f, "scroll-speed", 0.3f, "octaves", 2u, NULL);
	v.x = self->wind[0];
	v.y = self->wind[1];
	v.z = self->wind[2];
	g_object_set (self->winds[soil], "velocity", &v, "strength", 2.6f, NULL);
	lrg_particle_system_add_module (system, shape);
	lrg_particle_system_add_module (system, speed);
	lrg_particle_system_add_module (system, life);
	lrg_particle_system_add_module (system, size);
	lrg_particle_system_add_module (system, falls);
	lrg_particle_system_add_module (system, swirls);
	lrg_particle_system_add_module (system, self->winds[soil]);
	lrg_particle_system_set_seed (system, self->seed + soil + (blast ? 101u : spurt ? 211u : 1u));
	lrg_particle_system_play (system);
	if (blast)
		self->cloud[soil] = system;
	else if (spurt)
	{
		self->cloud[SOILS + soil] = system;
		self->sizes[soil] = g_steal_pointer (&size);
	}
	else
		self->dust[soil] = system;
}

static void
throw_lump (LrgGroundSpray *self,
            const gdouble  *place,
            const gdouble  *velocity,
            gfloat          size,
            guint           soil,
            const Pieces   *how)
{
	Lump        *lump = &self->lumps[self->next];
	const gfloat fast = (gfloat) sqrt (velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
	const gfloat much = powf (between (self, 0.05f, 1.0f), 0.6f);
	guint        k;

	self->next = (self->next + 1u) % self->room;
	self->flying -= lump->state == 1;
	self->lying -= lump->state == 2;
	memset (lump, 0, sizeof *lump);
	for (k = 0; k < 3; k++)
	{
		lump->place[k] = (gfloat) place[k] + between (self, -0.06f, 0.06f);
		lump->velocity[k] = (gfloat) velocity[k] * much + fast * between (self, -0.13f, 0.13f);
	}
	lrg_particle_rng_unit_vector (&self->rng, lump->axis);
	lump->turn = between (self, 0.0f, 6.28f);
	lump->spin = between (self, -9.0f, 9.0f) * (1.0f + 0.3f * fast) * (1.0f - how->longer);
	lump->size = size;
	lump->seed = between (self, 0.0f, 100.0f);
	lump->soil = (guint8) soil;
	lump->state = 1;
	self->flying++;
}

/* What is wet does not blow away: how much of the dust of @soil there is at a place. */
static gfloat
get_dry (LrgGroundSpray *self,
         gdouble         x,
         gdouble         z,
         guint           soil)
{
	LrgGround    *ground = lrg_ground_renderer_get_ground (self->renderer);
	LrgGroundDamp damp;

	if (!lrg_ground_has_weather (ground) || !lrg_ground_get_damp (ground, x, z, &damp))
		return 1.0f;
	return CLAMP (1.0f - ((gfloat) damp.wetness - _lrg_ground_get_natural_wetness (ground, soil)) / 0.15f, 0.0f, 1.0f) *
	       (damp.water > 0.0 ? 0.0f : 1.0f);
}

void
lrg_ground_spray_throw (LrgGroundSpray *self,
                        const gdouble  *place,
                        const gdouble  *velocity,
                        gdouble         mass,
                        guint           soil)
{
	LrgGroundLook look;
	LrgGroundSoil is;
	const Pieces *how;
	guint         n;

	g_return_if_fail (LRG_IS_GROUND_SPRAY (self));
	g_return_if_fail (place != NULL && velocity != NULL);
	if (!(mass > 0.0) || !isfinite (place[0] + place[1] + place[2]) || !(fabs (velocity[0]) + fabs (velocity[1]) + fabs (velocity[2]) < 1000.0) ||
	    !lrg_ground_get_soil (lrg_ground_renderer_get_ground (self->renderer), soil, &is) ||
	    !lrg_ground_renderer_get_look (self->renderer, soil, &look))
		return;
	how = &pieces[look.grain];
	mass = MIN (mass, 100.0);
	if (self->room > 0)
	{
		if (self->lumps == NULL)
			self->lumps = g_new0 (Lump, self->room);
		self->owed[soil] = MIN (self->owed[soil] + mass * how->share, 2.0);
		for (n = 0; n < AT_ONCE && self->owed[soil] > 0.0; n++)
		{
			/* many small ones and few large ones */
			const gfloat chance = lrg_particle_rng_next_float (&self->rng);
			const gfloat size = how->small + (how->large - how->small) * chance * chance * chance;

			self->owed[soil] -= 4.19 * (gdouble) size * size * size * is.density;
			throw_lump (self, place, velocity, size, soil, how);
		}
	}
	if (self->puff_room > 0 && look.dust > 0.0f)
	{
		gfloat from[3];
		gfloat goes[3];
		guint  k;

		self->dust_owed[soil] = MIN (self->dust_owed[soil] + mass * (gdouble) (look.dust * get_dry (self, place[0], place[2], soil)) * 14.0, 6.0);
		for (k = 0; k < 3; k++)
		{
			from[k] = (gfloat) place[k];
			/* the air stops it at once */
			goes[k] = 0.33f * (gfloat) velocity[k];
		}
		if (self->dust_owed[soil] >= 1.0 && self->dust[soil] == NULL)
			make_dust (self, soil, DUST_WHEEL);
		for (; self->dust_owed[soil] >= 1.0; self->dust_owed[soil] -= 1.0)
			(void) lrg_particle_system_spawn (self->dust[soil], from, goes, 1);
	}
}

void
_lrg_ground_spray_burst (LrgGroundSpray *self,
                         const gdouble  *place,
                         const gdouble  *velocity,
                         gfloat          radius,
                         guint           soil,
                         guint           of,
                         gfloat          much)
{
	LrgGroundLook look;
	const gfloat  fast = (gfloat) sqrt (velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
	guint         n;
	guint         i;
	guint         k;

	if (self->room == 0 || !lrg_ground_renderer_get_look (self->renderer, soil, &look))
		return;
	if (self->lumps == NULL)
		self->lumps = g_new0 (Lump, self->room);
	/* two blasts of the largest kind fit in */
	n = (guint) (much * (gfloat) CLAMP (self->room / (2u * MAX (of, 1u)), 1u, 24u) + 0.5f);
	for (i = 0; i < n; i++)
	{
		const guint  at = self->next;
		const gfloat chance = lrg_particle_rng_next_float (&self->rng);
		/* few large ones: a third of the clod at most, and never below what is seen from afar */
		const gfloat size = CLAMP (radius * (0.05f + 0.30f * chance * chance * chance), 0.012f, 0.25f);
		/* what is behind in the jet is slower */
		const gfloat pace = between (self, 0.55f, 1.0f);

		throw_lump (self, place, velocity, size, soil, &pieces[look.grain]);
		for (k = 0; k < 3; k++)
			self->lumps[at].velocity[k] = (gfloat) velocity[k] * pace + fast * between (self, -0.07f, 0.07f);
	}
}

void
_lrg_ground_spray_cloud (LrgGroundSpray *self,
                         const gdouble  *place,
                         const gdouble  *masses,
                         gdouble         radius,
                         gfloat          much)
{
	const gboolean small = radius < BULLET;
	gdouble        all = 0.0;
	guint          soil;
	guint          i;

	for (soil = 0; soil < SOILS; soil++)
		all += masses[soil];
	for (soil = 0; soil < SOILS && all > 0.0; soil++)
	{
		const guint   which = small ? SOILS + soil : soil;
		LrgGroundLook look;
		guint         n;

		if (!(masses[soil] > 0.0) || !lrg_ground_renderer_get_look (self->renderer, soil, &look))
			continue;
		/* wet ground too: smoke and steam carry some of it */
		n = MIN ((guint) (much * MAX (look.dust * get_dry (self, place[0], place[2], soil), 0.25f) * masses[soil] / all * MIN (60.0 + 60.0 * radius, 260.0)), self->puff_room);
		if (small)
			/* a spurt that is as wide as a few of its craters */
			n = MIN ((n + 2u) / 3u, 24u);
		if (n > 0 && self->cloud[which] == NULL)
			make_dust (self, soil, small ? DUST_BULLET : DUST_BLAST);
		if (n > 0 && small)
			set_range (self->sizes[soil], "size", 2.0f * (gfloat) radius, 6.0f * (gfloat) radius);
		for (i = 0; i < n; i++)
		{
			const gfloat turn = between (self, 0.0f, 6.2832f);
			const gfloat out = (gfloat) radius * sqrtf (lrg_particle_rng_next_float (&self->rng));
			const gfloat up = between (self, 0.3f, 1.0f);
			const gfloat from[3] = { (gfloat) place[0] + out * cosf (turn), (gfloat) place[1] + (small ? (gfloat) radius : 0.2f), (gfloat) place[2] + out * sinf (turn) };
			const gfloat aside = small ? 1.2f : 5.0f;
			/* a column in the middle, a ring that rolls along the ground around it */
			const gfloat goes[3] = {
				(1.0f - up) * aside * cosf (turn), up * (2.0f + 4.5f * sqrtf ((gfloat) radius)) * (1.0f - 0.7f * out / (gfloat) MAX (radius, 0.01)),
				(1.0f - up) * aside * sinf (turn)
			};

			(void) lrg_particle_system_spawn (self->cloud[which], from, goes, 1);
		}
	}
}

void
_lrg_ground_spray_fall (LrgGroundSpray *self,
                        const gdouble  *place,
                        gdouble         mass,
                        guint           soil)
{
	/* guesses: 1.5 to 6 cm, and a quarter of it is seen as lumps */
	static const gdouble velocity[3] = { 0.0, -0.8, 0.0 };
	LrgGround    *ground = lrg_ground_renderer_get_ground (self->renderer);
	LrgGroundLook look;
	LrgGroundSoil is;
	guint         n;

	if (!(mass > 0.0) || !isfinite (place[0] + place[1] + place[2]) || !lrg_ground_get_soil (ground, soil, &is) ||
	    !lrg_ground_renderer_get_look (self->renderer, soil, &look))
		return;
	if (self->room > 0)
	{
		if (self->lumps == NULL)
			self->lumps = g_new0 (Lump, self->room);
		self->owed[soil] = MIN (self->owed[soil] + 0.25 * mass, 3.0);
		for (n = 0; n < AT_ONCE && self->owed[soil] > 0.0; n++)
		{
			const gfloat  chance = lrg_particle_rng_next_float (&self->rng);
			const gfloat  size = 0.015f + 0.045f * chance * chance * chance;
			const gdouble from[3] = { place[0] + (gdouble) between (self, -0.12f, 0.12f), place[1] + (gdouble) between (self, -0.06f, 0.06f), place[2] + (gdouble) between (self, -0.12f, 0.12f) };

			self->owed[soil] -= 4.19 * (gdouble) (size * size * size) * is.density;
			throw_lump (self, from, velocity, size, soil, &pieces[look.grain]);
		}
	}
	if (self->puff_room > 0 && look.dust > 0.0f)
	{
		self->dust_owed[soil] = MIN (self->dust_owed[soil] + mass * (gdouble) look.dust * 0.08, 2.0);
		if (self->dust_owed[soil] >= 1.0)
		{
			gfloat from[3], goes[3];

			from[0] = (gfloat) place[0] + between (self, -0.4f, 0.4f);
			from[2] = (gfloat) place[2] + between (self, -0.4f, 0.4f);
			from[1] = (gfloat) lrg_ground_get_height (ground, (gdouble) from[0], (gdouble) from[2]) + 0.05f;
			goes[0] = 1.5f * (from[0] - (gfloat) place[0]);
			goes[1] = 0.1f;
			goes[2] = 1.5f * (from[2] - (gfloat) place[2]);
			if (self->dust[soil] == NULL)
				make_dust (self, soil, DUST_WHEEL);
			(void) lrg_particle_system_spawn (self->dust[soil], from, goes, 1);
			self->dust_owed[soil] -= 1.0;
		}
	}
}

guint
_lrg_ground_spray_get_carried (LrgGroundSpray *self)
{
	return self->carried->len;
}

void
_lrg_ground_spray_carry_none (LrgGroundSpray *self)
{
	g_array_set_size (self->carried, 0);
}

void
_lrg_ground_spray_carry (LrgGroundSpray *self,
                         const gdouble  *place,
                         const gfloat   *turn,
                         gfloat          size,
                         guint           soil,
                         gfloat          seed)
{
	Carried one;

	memcpy (one.place, place, sizeof one.place);
	memcpy (one.turn, turn, sizeof one.turn);
	one.size = size;
	one.seed = seed;
	one.soil = soil;
	g_array_append_val (self->carried, one);
}

static void
land (Lump         *lump,
      gfloat        height,
      const Pieces *how)
{
	const gfloat down = -lump->velocity[1];

	if (how->bounce > 0.0f && down * how->bounce > 0.35f && lump->bounced < 3)
	{
		lump->bounced++;
		lump->place[1] = height + 0.6f * lump->size;
		lump->velocity[0] *= 0.55f;
		lump->velocity[1] = down * how->bounce;
		lump->velocity[2] *= 0.55f;
		lump->spin *= 0.6f;
		return;
	}
	/* it lies a little in the ground */
	lump->place[1] = height + lump->size * (0.35f - 0.25f * how->splat);
	memset (lump->velocity, 0, sizeof lump->velocity);
	lump->spin = 0.0f;
	lump->state = 2;
}

void
lrg_ground_spray_step (LrgGroundSpray *self,
                       gdouble         seconds)
{
	LrgGround    *ground;
	LrgGroundLook looks[SOILS];
	const gfloat  dt = (gfloat) CLAMP (seconds, 0.0, 0.1);
	guint         i;
	guint         k;

	g_return_if_fail (LRG_IS_GROUND_SPRAY (self));
	if (!(seconds > 0.0))
		return;
	ground = lrg_ground_renderer_get_ground (self->renderer);
	for (i = 0; i < SOILS; i++)
	{
		if (self->dust[i] != NULL)
			lrg_particle_system_update (self->dust[i], dt);
		if (self->cloud[i] != NULL)
			lrg_particle_system_update (self->cloud[i], dt);
		if (self->cloud[SOILS + i] != NULL)
			lrg_particle_system_update (self->cloud[SOILS + i], dt);
	}
	if (self->flying + self->lying == 0)
		return;
	for (i = 0; i < SOILS; i++)
		if (!lrg_ground_renderer_get_look (self->renderer, i, &looks[i]))
			lrg_ground_look_init (&looks[i], LRG_GROUND_SOIL_LOAM);
	for (i = 0; self->flying > 0 && i < self->room; i++)
	{
		Lump  *lump = &self->lumps[i];
		gfloat drag;
		gfloat height;

		if (lump->state != 1)
			continue;
		lump->velocity[1] -= 9.81f * dt;
		/* air: small ones are stopped sooner */
		drag = 1.0f / (1.0f + dt * 0.0011f / lump->size * hypotf (hypotf (lump->velocity[0], lump->velocity[1]), lump->velocity[2]) * 0.25f);
		for (k = 0; k < 3; k++)
		{
			lump->velocity[k] *= drag;
			lump->place[k] += lump->velocity[k] * dt;
		}
		lump->turn += lump->spin * dt;
		if (lump->velocity[1] > 0.0f)
			continue;
		height = (gfloat) lrg_ground_get_height (ground, (gdouble) lump->place[0], (gdouble) lump->place[2]);
		if (lump->place[1] - 0.5f * lump->size > height)
			continue;
		land (lump, height, &pieces[looks[lump->soil].grain]);
		if (lump->state == 2)
		{
			self->flying--;
			self->lying++;
		}
	}
	/* those that lie go up and down with the ground, some in each step */
	for (i = 0; self->lying > 0 && i < MIN (LOOKS_AT, self->room); i++)
	{
		Lump        *lump = &self->lumps[self->looked];
		const Pieces *how = &pieces[looks[lump->soil].grain];

		self->looked = (self->looked + 1u) % self->room;
		if (lump->state == 2)
			lump->place[1] = (gfloat) lrg_ground_get_height (ground, (gdouble) lump->place[0], (gdouble) lump->place[2]) +
			                 lump->size * (0.35f - 0.25f * how->splat);
	}
}

/* ==== drawing ==== */

#define LUMP_VERTEX_GLSL \
	"layout(location = 0) in vec3 corner;\n" \
	"layout(location = 1) in vec4 place;\n" \
	"layout(location = 2) in vec4 turn;\n" \
	"layout(location = 3) in vec4 more;\n" \
	"uniform mat4 view;\n" \
	"uniform mat4 projection;\n" \
	"out vec3 fragPosition;\n" \
	"out vec3 onLump;\n" \
	"flat out vec2 kind;\n" \
	"void main() {\n" \
	/* dents, and one way longer than the other */ \
	"    vec3 q = corner * vec3(1.0, 0.70 + 0.2 * sin(more.y * 7.0), 0.82 + 0.15 * sin(more.y * 3.0));\n" \
	"    q *= 1.0 + 0.24 * sin(dot(corner, vec3(3.1, 1.7, 2.3)) + more.y * 5.0) + 0.18 * sin(dot(corner, vec3(-2.2, 4.1, 1.3)) + more.y * 11.0);\n" \
	"    onLump = q * place.w;\n" \
	"    q.x *= 1.0 + more.z;\n" \
	"    q.yz /= sqrt(1.0 + more.z);\n" \
	"    q = q + 2.0 * cross(turn.xyz, cross(turn.xyz, q) + turn.w * q);\n" \
	"    q *= vec3(1.0 + 0.5 * more.w, 1.0 - 0.8 * more.w, 1.0 + 0.5 * more.w);\n" \
	"    fragPosition = place.xyz + q * place.w;\n" \
	"    kind = more.xy;\n" \
	"    gl_Position = projection * view * vec4(fragPosition, 1.0);\n" \
	"}\n"

static const gchar lump_vs[] =
	LRG_GLSL_HEADER
	LUMP_VERTEX_GLSL;

static const gchar lump_depth_fs[] =
	LRG_GLSL_HEADER
	"in vec3 fragPosition;\n"
	"uniform mat4 view;\n"
	"uniform int groundPass;\n"
	"uniform vec4 groundLight;\n"
	"out vec4 finalColor;\n"
	"void main() {\n"
	"    if (groundPass == 0) {\n"
	"        vec3 n = mat3(view) * normalize(cross(dFdy(fragPosition), dFdx(fragPosition)));\n"
	"        if (dot(n, (view * vec4(fragPosition, 1.0)).xyz) > 0.0) n = -n;\n"
	"        finalColor = vec4(n * 0.5 + 0.5, 1.0);\n"
	"    } else {\n"
	"        float d = groundPass == 2 ? length(fragPosition - groundLight.xyz) / groundLight.w : gl_FragCoord.z;\n"
	"        finalColor = vec4(d, 0.0, 0.0, 1.0);\n"
	"    }\n"
	"}\n";

#define LUMP_VARYINGS_GLSL \
	"in vec3 fragPosition;\n" \
	"in vec3 onLump;\n" \
	"flat in vec2 kind;\n"

static const gchar lump_shade_glsl[] =
	GROUND_LOOKS_GLSL
	"uniform vec3 lumpEye;\n"
	"void main() {\n"
	"    vec3 n = normalize(cross(dFdx(fragPosition), dFdy(fragPosition)));\n"
	"    if (dot(n, lumpEye - fragPosition) < 0.0) n = -n;\n"
	"    int k = clamp(int(kind.x + 0.5), 0, 15);\n"
	"    vec4 A = groundLookA[k], B = groundLookB[k], C = groundLookC[k];\n"
	"    vec2 at = (onLump.xy + onLump.zx * 0.7) * C.y + kind.y;\n"
	"    vec4 g = texture(groundGrain, vec3(at, C.x));\n"
	"    float wet = clamp(max(B.z, groundWet), 0.0, 1.0);\n"
	"    float own = fract(kind.y * 7.31);\n"
	"    LrgSurface s;\n"
	"    s.albedo = vec4(A.rgb * (0.66 + 0.68 * g.w) * mix(B.x, 1.0, 0.3 * own) * (0.8 + 0.4 * own) * mix(1.0, 0.52, wet), 1.0);\n"
	"    s.normal = normalize(n + 0.5 * B.w * vec3(g.x - 0.498, 0.0, g.y - 0.498) * 2.0);\n"
	"    s.metallic = 0.0;\n"
	"    s.roughness = mix(A.w, 0.22, wet * wet);\n"
	"    s.occlusion = 0.75 + 0.25 * n.y;\n"
	"    s.emission = vec3(0.0);\n"
	"    finalColor = lrg_light_surface(fragPosition, n, at, s);\n"
	"}\n";

static const gchar dust_vs[] =
	LRG_GLSL_HEADER
	"layout(location = 0) in vec4 place;\n"
	"layout(location = 1) in vec4 light;\n"
	"layout(location = 2) in vec4 color;\n"
	"uniform mat4 view;\n"
	"uniform mat4 projection;\n"
	"out vec2 corner;\n"
	"out vec3 world;\n"
	"flat out vec4 lit;\n"
	"flat out vec4 soil;\n"
	"flat out vec2 ball;\n"
	"void main() {\n"
	"    int k = gl_VertexID;\n"
	"    corner = vec2(k == 1 || k == 2 || k == 4 ? 1.0 : -1.0, k == 2 || k == 4 || k == 5 ? 1.0 : -1.0);\n"
	"    vec3 c = (view * vec4(place.xyz, 1.0)).xyz;\n"
	"    lit = light;\n"
	"    soil = color;\n"
	"    ball = vec2(-c.z, place.w);\n"
	"    world = place.xyz;\n"
	"    vec3 q = c + vec3(corner * place.w, 0.0);\n"
	/* where the ball begins, at the same place in the picture */
	"    if (projection[3][3] > 0.5) q.z += place.w;\n"
	"    else q *= max(-c.z - place.w, 0.1) / max(-c.z, 0.1);\n"
	"    gl_Position = projection * vec4(q, 1.0);\n"
	"}\n";

static const gchar dust_fs[] =
	LRG_GLSL_HEADER
	LRG_FOG_GLSL
	"in vec2 corner;\n"
	"in vec3 world;\n"
	"flat in vec4 lit;\n"
	"flat in vec4 soil;\n"
	"flat in vec2 ball;\n"
	"uniform mat4 projection;\n"
	"uniform mat4 view;\n"
	"uniform sampler2D sceneDepth;\n"
	"uniform vec4 screen;\n"
	"uniform vec3 sunWay;\n"
	"uniform vec3 sunColor;\n"
	"out vec4 finalColor;\n"
	"float hash(vec3 p) { return fract(sin(dot(p, vec3(12.9898, 78.233, 37.719))) * 43758.5453); }\n"
	"float noise(vec3 p) {\n"
	"    vec3 i = floor(p);\n"
	"    vec3 f = fract(p);\n"
	"    f = f * f * (3.0 - 2.0 * f);\n"
	"    return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),\n"
	"               mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);\n"
	"}\n"
	"float view_dist(float d) {\n"
	"    float z = d * 2.0 - 1.0;\n"
	"    return projection[3][3] > 0.5 ? (projection[3][2] - z) / projection[2][2] : projection[3][2] / (z + projection[2][2]);\n"
	"}\n"
	"void main() {\n"
	"    float r2 = dot(corner, corner);\n"
	"    if (r2 > 1.0) discard;\n"
	"    float half_way = sqrt(1.0 - r2);\n"
	"    float seen = 1.0;\n"
	"    if (screen.z > 0.5) {\n"
	"        float deep = view_dist(texture(sceneDepth, gl_FragCoord.xy / screen.xy).r);\n"
	"        seen = clamp((deep - ball.x) / max(2.0 * half_way * ball.y, 1e-3) + 0.5, 0.0, 1.0);\n"
	"    }\n"
	"    vec3 p = vec3(corner * 1.8, soil.a);\n"
	"    p.xy += 0.8 * (vec2(noise(p + 21.0), noise(p + 47.0)) - 0.5);\n"
	"    float rags = 0.45 * noise(p) + 0.30 * noise(p * 2.4 + 5.0) + 0.25 * noise(p * 6.1 + 9.0);\n"
	"    float body = half_way * (1.0 - r2) * smoothstep(0.32, 0.80, rags + 0.14 * (1.0 - r2));\n"
	"    float a = 1.0 - exp(-lit.a * body * seen * 1.7);\n"
	"    a *= smoothstep(0.15, 0.9, ball.x);\n"
	"    if (a < 0.002) discard;\n"
	"    vec3 n = normalize(vec3(corner + 0.5 * (rags - 0.5), half_way + 0.15));\n"
	"    float side = 0.5 + 0.5 * dot(n, sunWay);\n"
	"    float glow = pow(max(-sunWay.z, 0.0), 4.0) * 0.5;\n"
	"    float up = 0.5 + 0.5 * dot(n, (view * vec4(0.0, 1.0, 0.0, 0.0)).xyz);\n"
	"    vec3 c = soil.rgb * (lit.rgb * (0.5 + 0.5 * up) + sunColor * (0.10 + 0.45 * side * side + glow));\n"
	"    c = mix(c, fogColor.rgb, lrg_fog_amount(world));\n"
	"    finalColor = vec4(screen.w > 0.5 ? c : pow(max(c, vec3(0.0)), vec3(1.0 / 2.2)), a);\n"
	"}\n";

/* A ball of 42 corners and 80 triangles: each side of an icosahedron in four. */
static void
make_ball (gfloat  (*corners)[3],
           guint16 (*faces)[3])
{
	static const guint8 first[20][3] = {
		{ 0, 11, 5 }, { 0, 5, 1 }, { 0, 1, 7 }, { 0, 7, 10 }, { 0, 10, 11 }, { 1, 5, 9 }, { 5, 11, 4 },
		{ 11, 10, 2 }, { 10, 7, 6 }, { 7, 1, 8 }, { 3, 9, 4 }, { 3, 4, 2 }, { 3, 2, 6 }, { 3, 6, 8 },
		{ 3, 8, 9 }, { 4, 9, 5 }, { 2, 4, 11 }, { 6, 2, 10 }, { 8, 6, 7 }, { 9, 8, 1 }
	};
	const gfloat t = 1.618034f;
	const gfloat start[12][3] = {
		{ -1, t, 0 }, { 1, t, 0 }, { -1, -t, 0 }, { 1, -t, 0 }, { 0, -1, t }, { 0, 1, t },
		{ 0, -1, -t }, { 0, 1, -t }, { t, 0, -1 }, { t, 0, 1 }, { -t, 0, -1 }, { -t, 0, 1 }
	};
	guint8 between_them[12][12];
	guint  n = 12;
	guint  i;
	guint  k;

	memset (between_them, 0, sizeof between_them);
	for (i = 0; i < 12; i++)
		for (k = 0; k < 3; k++)
			corners[i][k] = start[i][k] / sqrtf (1.0f + t * t);
	for (i = 0; i < 20; i++)
	{
		guint16 middle[3];

		for (k = 0; k < 3; k++)
		{
			const guint a = MIN (first[i][k], first[i][(k + 1) % 3]);
			const guint b = MAX (first[i][k], first[i][(k + 1) % 3]);

			if (between_them[a][b] == 0)
			{
				gfloat size = 0.0f;
				guint  c;

				for (c = 0; c < 3; c++)
				{
					corners[n][c] = corners[a][c] + corners[b][c];
					size += corners[n][c] * corners[n][c];
				}
				for (c = 0; c < 3; c++)
					corners[n][c] /= sqrtf (size);
				between_them[a][b] = (guint8) n++;
			}
			middle[k] = between_them[a][b];
		}
		for (k = 0; k < 3; k++)
		{
			faces[i * 4 + k][0] = first[i][k];
			faces[i * 4 + k][1] = middle[k];
			faces[i * 4 + k][2] = middle[(k + 2) % 3];
			faces[i * 4 + 3][k] = middle[k];
		}
	}
}

static guint
id_of (GrlShader *shader)
{
	return ((const Shader *) grl_shader_get_handle (shader))->id;
}

static gboolean
ensure_gpu (LrgGroundSpray *self)
{
	g_autofree gchar *fragment = NULL;
	g_autoptr(GError) error = NULL;
	gfloat            corners[CORNERS][3];
	guint16           faces[FACES][3];

	if (self->tried)
		return self->ok;
	if (!IsWindowReady ())
		return FALSE;
	self->tried = TRUE;
	fragment = _lrg_ground_make_lit_source (LUMP_VARYINGS_GLSL, lump_shade_glsl);
	self->picture = lrg_glsl_shader_new_from_memory (lump_vs, fragment, &error);
	if (self->picture != NULL)
		self->depth = lrg_glsl_shader_new_from_memory (lump_vs, lump_depth_fs, &error);
	self->dust_shader = lrg_glsl_load_shader (dust_vs, dust_fs);
	self->ok = self->picture != NULL && self->depth != NULL && self->dust_shader.id != rlGetShaderIdDefault ();
	if (!self->ok)
	{
		g_warning ("LrgGroundSpray: %s", error != NULL ? error->message : "its shader did not compile");
		return FALSE;
	}
	make_ball (corners, faces);
	self->vao = rlLoadVertexArray ();
	rlEnableVertexArray (self->vao);
	self->vbo = rlLoadVertexBuffer (corners, sizeof corners, FALSE);
	rlSetVertexAttribute (0, 3, RL_FLOAT, FALSE, 0, 0);
	rlEnableVertexAttribute (0);
	self->index = rlLoadVertexBufferElement (faces, sizeof faces, FALSE);
	rlDisableVertexArray ();
	rlDisableVertexBuffer ();
	rlDisableVertexBufferElement ();
	self->puff_vao = rlLoadVertexArray ();
	return TRUE;
}

static gboolean
lrg_ground_spray_prewarm (LrgPrewarmable *prewarmable)
{
	return ensure_gpu (LRG_GROUND_SPRAY (prewarmable));
}

static void
lrg_ground_spray_prewarmable_init (LrgPrewarmableInterface *iface)
{
	iface->prewarm = lrg_ground_spray_prewarm;
}

static void
forget_lights (LrgGroundSpray *self)
{
	if (self->lights != NULL && self->picture != NULL)
		lrg_light_set_forget_shader (self->lights, self->picture);
	g_clear_object (&self->lights);
}

void
lrg_ground_spray_release_gpu (LrgGroundSpray *self)
{
	g_return_if_fail (LRG_IS_GROUND_SPRAY (self));
	forget_lights (self);
	if (self->tried && IsWindowReady ())
	{
		if (self->dust_shader.id != 0 && self->dust_shader.id != rlGetShaderIdDefault ())
			UnloadShader (self->dust_shader);
		if (self->vao != 0)
			rlUnloadVertexArray (self->vao);
		if (self->puff_vao != 0)
			rlUnloadVertexArray (self->puff_vao);
		if (self->vbo != 0)
			rlUnloadVertexBuffer (self->vbo);
		if (self->index != 0)
			rlUnloadVertexBuffer (self->index);
		if (self->stream != 0)
			rlUnloadVertexBuffer (self->stream);
		if (self->puff_vbo != 0)
			rlUnloadVertexBuffer (self->puff_vbo);
		_lrg_scene_copy_free (&self->scene);
	}
	g_clear_object (&self->picture);
	g_clear_object (&self->depth);
	memset (&self->dust_shader, 0, sizeof self->dust_shader);
	memset (&self->scene, 0, sizeof self->scene);
	self->vao = self->vbo = self->index = self->stream = self->stream_room = 0;
	self->puff_vao = self->puff_vbo = self->puff_vbo_room = 0;
	self->tried = self->ok = FALSE;
}

/* All lumps, in draw space; FALSE when there are none. */
static gboolean
send_lumps (LrgGroundSpray *self)
{
	gdouble origin[3];
	guint   i;
	guint   k;

	_lrg_ground_renderer_get_origin (self->renderer, origin);
	g_array_set_size (self->instances, 0);
	for (i = 0; self->lumps != NULL && i < self->room; i++)
	{
		const Lump   *lump = &self->lumps[i];
		LrgGroundLook look;
		const Pieces *how;
		LumpInstance  one;

		if (lump->state == 0 || !lrg_ground_renderer_get_look (self->renderer, lump->soil, &look))
			continue;
		how = &pieces[look.grain];
		for (k = 0; k < 3; k++)
		{
			one.place[k] = (gfloat) ((gdouble) lump->place[k] - origin[k]);
			one.turn[k] = lump->axis[k] * sinf (0.5f * lump->turn);
		}
		one.place[3] = lump->size;
		one.turn[3] = cosf (0.5f * lump->turn);
		one.more[0] = (gfloat) lump->soil;
		one.more[1] = lump->seed;
		one.more[2] = 0.0f;
		one.more[3] = lump->state == 2 ? how->splat : 0.0f;
		if (lump->state == 1 && how->longer > 0.0f)
		{
			const gfloat fast = sqrtf (lump->velocity[0] * lump->velocity[0] + lump->velocity[1] * lump->velocity[1] + lump->velocity[2] * lump->velocity[2]);

			if (fast > 0.1f)
			{
				/* a drop is drawn out along its way: x is turned to there */
				const gfloat w = 1.0f + lump->velocity[0] / fast;
				const gfloat y = -lump->velocity[2] / fast;
				const gfloat z = lump->velocity[1] / fast;
				const gfloat size = sqrtf (w * w + y * y + z * z);

				one.more[2] = how->longer * MIN (0.25f * fast, 2.0f);
				if (size > 1e-3f)
				{
					one.turn[0] = 0.0f;
					one.turn[1] = y / size;
					one.turn[2] = z / size;
					one.turn[3] = w / size;
				}
			}
		}
		g_array_append_val (self->instances, one);
	}
	for (i = 0; i < self->carried->len; i++)
	{
		const Carried *is = &g_array_index (self->carried, Carried, i);
		LumpInstance   one = { { 0.0f, 0.0f, 0.0f, is->size }, { is->turn[0], is->turn[1], is->turn[2], is->turn[3] }, { (gfloat) is->soil, is->seed, 0.0f, 0.0f } };

		for (k = 0; k < 3; k++)
			one.place[k] = (gfloat) (is->place[k] - origin[k]);
		g_array_append_val (self->instances, one);
	}
	if (self->instances->len == 0)
		return FALSE;
	if (self->instances->len > self->stream_room)
	{
		if (self->stream != 0)
			rlUnloadVertexBuffer (self->stream);
		self->stream_room = self->instances->len + self->instances->len / 2u + 64u;
		self->stream = rlLoadVertexBuffer (NULL, (gint) (self->stream_room * sizeof (LumpInstance)), TRUE);
	}
	rlUpdateVertexBuffer (self->stream, self->instances->data, (gint) (self->instances->len * sizeof (LumpInstance)), 0);
	return TRUE;
}

static void
draw_lumps (LrgGroundSpray *self,
            guint           id)
{
	guint k;

	rlSetUniformMatrix (rlGetLocationUniform (id, "view"), rlGetMatrixModelview ());
	rlSetUniformMatrix (rlGetLocationUniform (id, "projection"), rlGetMatrixProjection ());
	rlEnableDepthTest ();
	rlDisableBackfaceCulling ();
	rlEnableVertexArray (self->vao);
	rlEnableVertexBuffer (self->stream);
	for (k = 0; k < 3; k++)
	{
		rlSetVertexAttribute (k + 1u, 4, RL_FLOAT, FALSE, sizeof (LumpInstance), (gint) (k * 16u));
		rlEnableVertexAttribute (k + 1u);
		rlSetVertexAttributeDivisor (k + 1u, 1);
	}
	rlEnableVertexBufferElement (self->index);
	rlDrawVertexArrayElementsInstanced (0, FACES * 3, NULL, (gint) self->instances->len);
	rlDisableVertexArray ();
	rlDisableVertexBuffer ();
	rlDisableVertexBufferElement ();
	rlEnableBackfaceCulling ();
}

typedef struct
{
	LrgGroundSpray *self;
	Matrix          view;
	gdouble         origin[3];
	gfloat          color[3];
	gfloat          light[3];
} Gather;

static void
gather_puff (const LrgParticle *particle,
             gpointer           user_data)
{
	Gather      *gather = user_data;
	const gfloat left = particle->max_life > 0.0f ? 1.0f - particle->age / particle->max_life : 0.0f;
	const gfloat radius = particle->start_size * (0.10f + 0.42f * powf (MAX (particle->age, 0.0f), 0.65f));
	Puff         puff;

	memset (&puff, 0, sizeof puff);
	puff.place[0] = (gfloat) ((gdouble) particle->position_x - gather->origin[0]);
	puff.place[1] = (gfloat) ((gdouble) particle->position_y - gather->origin[1]);
	puff.place[2] = (gfloat) ((gdouble) particle->position_z - gather->origin[2]);
	puff.place[3] = radius;
	memcpy (puff.light, gather->light, sizeof gather->light);
	puff.light[3] = 1.1f * powf (0.10f * MAX (particle->start_size, 1.0f) / radius, 0.8f) * CLAMP (left / 0.6f, 0.0f, 1.0f) * MIN (particle->age / 0.05f + 0.2f, 1.0f);
	memcpy (puff.color, gather->color, sizeof gather->color);
	puff.color[3] = 64.0f * particle->random + 0.35f * particle->age;
	puff.away = -(gather->view.m2 * puff.place[0] + gather->view.m6 * puff.place[1] + gather->view.m10 * puff.place[2] + gather->view.m14);
	if (isfinite (puff.place[0] + puff.place[1] + puff.place[2] + radius) && puff.light[3] > 0.003f && puff.away + radius > 0.05f)
		g_array_append_val (gather->self->puffs, puff);
}

static gint
by_distance (gconstpointer a,
             gconstpointer b)
{
	const gfloat x = ((const Puff *) a)->away;
	const gfloat y = ((const Puff *) b)->away;

	return x > y ? -1 : x < y;
}

static void
draw_dust (LrgGroundSpray *self,
           LrgLightSet    *lights)
{
	g_autoptr(GrlVector3)   at = grl_vector3_new (0.0f, 0.0f, 0.0f);
	g_autoptr(GrlVector3)   from_sun = NULL;
	const Matrix            view = rlGetMatrixModelview ();
	const Matrix            projection = rlGetMatrixProjection ();
	const guint             target = rlGetActiveFramebuffer ();
	const gint              width = MAX (rlGetFramebufferWidth (), 1);
	const gint              height = MAX (rlGetFramebufferHeight (), 1);
	const guint             id = self->dust_shader.id;
	LrgLightSetFogLocations fog;
	Gather                  gather;
	gfloat                  sun[3] = { 0.0f, -1.0f, 0.0f };
	gfloat                  bright[3] = { 0.0f, 0.0f, 0.0f };
	gfloat                  way[3];
	gfloat                  screen[4];
	gint                    unit = 0;
	guint                   i;
	guint                   k;

	(void) lrg_light_set_get_directional (lights, sun, bright);
	memset (&gather, 0, sizeof gather);
	gather.self = self;
	gather.view = view;
	_lrg_ground_renderer_get_origin (self->renderer, gather.origin);
	/* a side that the sun does not reach: what is left is the sky and the lamps */
	from_sun = grl_vector3_new (sun[0], sun[1], sun[2]);
	g_array_set_size (self->puffs, 0);
	for (i = 0; i < SOILS; i++)
	{
		LrgGroundLook look;

		if ((self->dust[i] == NULL && self->cloud[i] == NULL && self->cloud[SOILS + i] == NULL) || !lrg_ground_renderer_get_look (self->renderer, i, &look))
			continue;
		for (k = 0; k < 3; k++)
			gather.color[k] = powf (look.color[k], 2.2f);
		if (self->dust[i] != NULL)
			lrg_particle_system_foreach_active (self->dust[i], gather_puff, &gather);
		if (self->cloud[i] != NULL)
			lrg_particle_system_foreach_active (self->cloud[i], gather_puff, &gather);
		if (self->cloud[SOILS + i] != NULL)
			lrg_particle_system_foreach_active (self->cloud[SOILS + i], gather_puff, &gather);
	}
	if (self->puffs->len == 0)
		return;
	for (i = 0; i < self->puffs->len; i++)
	{
		Puff *puff = &g_array_index (self->puffs, Puff, i);

		at->x = puff->place[0];
		at->y = puff->place[1];
		at->z = puff->place[2];
		lrg_light_set_sample (lights, at, from_sun, puff->light);
		for (k = 0; k < 3; k++)
			puff->light[k] = powf (MAX (puff->light[k], 0.0f), 2.2f);
	}
	for (k = 0; k < 3; k++)
		bright[k] = powf (bright[k], 2.2f);
	g_array_sort (self->puffs, by_distance);
	if (self->puff_vbo_room < self->puffs->len)
	{
		if (self->puff_vbo != 0)
			rlUnloadVertexBuffer (self->puff_vbo);
		self->puff_vbo_room = self->puffs->len + self->puffs->len / 2u;
		self->puff_vbo = rlLoadVertexBuffer (NULL, (gint) (self->puff_vbo_room * sizeof (Puff)), TRUE);
	}
	rlUpdateVertexBuffer (self->puff_vbo, self->puffs->data, (gint) (self->puffs->len * sizeof (Puff)), 0);
	self->scene.only_depth = TRUE;
	screen[2] = _lrg_scene_copy_take (&self->scene, target, width, height) && self->scene.depth != 0 ? 1.0f : 0.0f;
	rlEnableFramebuffer (target);
	rlBindFramebuffer (0x8D40, target);
	screen[0] = (gfloat) width;
	screen[1] = (gfloat) height;
	screen[3] = lrg_light_set_get_output_linear (lights) ? 1.0f : 0.0f;
	way[0] = -(view.m0 * sun[0] + view.m4 * sun[1] + view.m8 * sun[2]);
	way[1] = -(view.m1 * sun[0] + view.m5 * sun[1] + view.m9 * sun[2]);
	way[2] = -(view.m2 * sun[0] + view.m6 * sun[1] + view.m10 * sun[2]);

	rlEnableVertexArray (self->puff_vao);
	rlEnableVertexBuffer (self->puff_vbo);
	for (k = 0; k < 3; k++)
	{
		rlSetVertexAttribute (k, 4, RL_FLOAT, FALSE, sizeof (Puff), (gint) (k * 16u));
		rlEnableVertexAttribute (k);
		rlSetVertexAttributeDivisor (k, 1);
	}
	rlDisableVertexBuffer ();
	rlSetBlendMode (RL_BLEND_ALPHA);
	lrg_light_set_fog_locations (self->dust_shader, &fog);
	lrg_light_set_upload_fog (lights, self->dust_shader, &fog);
	rlEnableShader (id);
	rlSetUniformMatrix (rlGetLocationUniform (id, "view"), view);
	rlSetUniformMatrix (rlGetLocationUniform (id, "projection"), projection);
	rlSetUniform (rlGetLocationUniform (id, "screen"), screen, RL_SHADER_UNIFORM_VEC4, 1);
	rlSetUniform (rlGetLocationUniform (id, "sunWay"), way, RL_SHADER_UNIFORM_VEC3, 1);
	rlSetUniform (rlGetLocationUniform (id, "sunColor"), bright, RL_SHADER_UNIFORM_VEC3, 1);
	rlSetUniform (rlGetLocationUniform (id, "sceneDepth"), &unit, RL_SHADER_UNIFORM_INT, 1);
	rlActiveTextureSlot (0);
	rlEnableTexture (self->scene.depth);
	rlEnableDepthTest ();
	rlDisableDepthMask ();
	rlEnableColorBlend ();
	rlDisableBackfaceCulling ();
	rlEnableVertexArray (self->puff_vao);
	rlDrawVertexArrayInstanced (0, 6, (gint) self->puffs->len);
	rlDisableVertexArray ();
	rlDisableTexture ();
	rlEnableDepthMask ();
	rlEnableBackfaceCulling ();
	rlDisableShader ();
}

void
lrg_ground_spray_draw (LrgGroundSpray *self,
                       LrgLightSet    *lights)
{
	guint puffs;

	g_return_if_fail (LRG_IS_GROUND_SPRAY (self));
	g_return_if_fail (LRG_IS_LIGHT_SET (lights));
	lrg_ground_spray_count (self, NULL, NULL, &puffs);
	if ((self->flying + self->lying + puffs + self->carried->len == 0) || !ensure_gpu (self))
		return;
	rlDrawRenderBatchActive ();
	if (self->lights != lights)
	{
		forget_lights (self);
		self->lights = g_object_ref (lights);
	}
	if (send_lumps (self) && lrg_light_set_bind_shader (lights, self->picture))
	{
		void       (*bind) (guint, guint) = (void (*) (guint, guint)) rlGetProcAddress ("glBindTexture");
		const Matrix  view = rlGetMatrixModelview ();
		const guint   id = id_of (self->picture);
		const guint   grain = _lrg_ground_renderer_get_grain (self->renderer);
		const gint    unit = 1;
		gfloat        eye[3];

		eye[0] = -(view.m0 * view.m12 + view.m1 * view.m13 + view.m2 * view.m14);
		eye[1] = -(view.m4 * view.m12 + view.m5 * view.m13 + view.m6 * view.m14);
		eye[2] = -(view.m8 * view.m12 + view.m9 * view.m13 + view.m10 * view.m14);
		lrg_material_reset_uniforms (id);
		rlEnableShader (id);
		_lrg_ground_renderer_set_looks (self->renderer, id);
		rlSetUniform (rlGetLocationUniform (id, "lumpEye"), eye, RL_SHADER_UNIFORM_VEC3, 1);
		rlSetUniform (rlGetLocationUniform (id, "groundGrain"), &unit, RL_SHADER_UNIFORM_INT, 1);
		rlActiveTextureSlot (unit);
		bind (0x8C1A, grain);
		draw_lumps (self, id);
		rlActiveTextureSlot (unit);
		bind (0x8C1A, 0);
		rlActiveTextureSlot (0);
		rlDisableShader ();
	}
	if (puffs > 0)
		draw_dust (self, lights);
}

void
lrg_ground_spray_draw_depth (LrgGroundSpray    *self,
                             LrgShadowRenderer *shadows)
{
	gfloat light[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gint   mode = 0;
	guint  id;

	g_return_if_fail (LRG_IS_GROUND_SPRAY (self));
	if (self->flying + self->lying + self->carried->len == 0 || !ensure_gpu (self))
		return;
	if (shadows != NULL)
	{
		if (!lrg_shadow_renderer_get_pass_state (shadows, &mode, light, NULL))
			return;
		mode++;
	}
	rlDrawRenderBatchActive ();
	if (!send_lumps (self))
		return;
	id = id_of (self->depth);
	rlEnableShader (id);
	rlSetUniform (rlGetLocationUniform (id, "groundPass"), &mode, RL_SHADER_UNIFORM_INT, 1);
	rlSetUniform (rlGetLocationUniform (id, "groundLight"), light, RL_SHADER_UNIFORM_VEC4, 1);
	draw_lumps (self, id);
	rlDisableShader ();
}
