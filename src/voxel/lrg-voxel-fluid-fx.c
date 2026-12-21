/* lrg-voxel-fluid-fx.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Splash spray and surface ripples (0.28).
 *
 * Two pools of plain values: droplets (a position in voxel space, a
 * velocity, an age) and rings (a centre on the surface, a drift, an age).
 * Both live on the thread that owns the world, like the renderer.
 *
 * Ambient effects come from the mesher: while it builds a chunk's fluid
 * surfaces it records where falling fluid lands and where a surface runs
 * sideways (LrgVoxelFluidEmitter, in the chunk's mesh data). The renderer
 * hands over the ones near the eye; they are read again four times a
 * second, which is often enough for a waterfall that starts or stops and
 * cheap enough to ignore. Each emitter spawns at a steady average rate
 * (a whole number of spawns per frame, the fraction drawn at random), so
 * the effect does not depend on the frame rate.
 *
 * A droplet dies when the cell it moves into is a solid block, or a fluid
 * whose surface stands above it (then, now and again, it leaves a small
 * ring); a falling column lets it through. Ambient spray starts at the
 * edge of the column it comes from. Nothing here writes the world.
 *
 * Drawing: rings are flat quads on the surface with a generated ring
 * texture; droplets are camera-facing quads with a generated soft dot,
 * turned with the right and up vectors of the current view. Both go
 * through rlgl's batch, blended, without writing depth, shaded on the
 * CPU by the light of their cell. Positions are moved into the
 * renderer's render space (camera-relative rendering) in double first.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-voxel-fluid-fx.h"
#include "lrg-voxel-block-registry.h"
#include "lrg-voxel-fluid.h"
#include "../particles/lrg-particle-system.h"

/* gravity on spray, voxels per second squared */
#define DROP_GRAVITY (16.0f)
/* air drag: the share of speed lost per second */
#define DROP_DRAG (0.6f)
/* how often the ambient emitters are read again, seconds */
#define EMITTER_REFRESH (0.25f)
/* ambient rates, per second per emitter (spray scales with the fill) */
#define SPLASH_DROPS (40.0f)
#define SPLASH_MIST (10.0f)
#define SPLASH_RINGS (2.5f)
#define IMPACT_DROPS (28.0f)
#define IMPACT_MIST (6.0f)
#define FLOW_RINGS (0.35f)
/* a droplet landing in fluid leaves a ring this often */
#define LANDING_RING_CHANCE (0.12f)
/* the highest the mesher draws an open fluid surface (lrg-voxel-mesher.c) */
#define FLUID_SURFACE_TOP (0.92)
/* coordinates beyond this are dropped rather than floored */
#define COORD_LIMIT (1073741824.0)

typedef struct
{
	gdouble  p[3];
	gfloat   v[3];
	gfloat   age;
	gfloat   life;
	gfloat   size;
	gfloat   gravity;   /* share of DROP_GRAVITY: 1 for drops, little for mist */
	guint8   rgba[4];
	gboolean glow;
} Drop;

typedef struct
{
	gdouble  p[3];
	gfloat   drift[2];
	gfloat   age;
	gfloat   life;
	gfloat   size;
	guint8   rgba[4];
	gboolean glow;
} Ring;

struct _LrgVoxelFluidFx
{
	GObject         parent_instance;

	LrgVoxelWorld  *world;
	LrgParticleRng *rng;
	GArray         *drops;      /* Drop */
	GArray         *rings;      /* Ring */
	GArray         *emitters;   /* LrgVoxelFluidEmitter, voxel space */
	guint           max_drops;
	guint           max_rings;
	gdouble         range;
	gboolean        ambient;
	gfloat          daylight;
	gfloat          refresh;    /* seconds until the emitters are read again */

	Texture2D       dot;
	Texture2D       ring;
	gboolean        textures;
};

G_DEFINE_FINAL_TYPE (LrgVoxelFluidFx, lrg_voxel_fluid_fx, G_TYPE_OBJECT)

static void
lrg_voxel_fluid_fx_finalize (GObject *object)
{
	LrgVoxelFluidFx *self = LRG_VOXEL_FLUID_FX (object);

	/* textures exist only after a draw, so a window was open; it may
	 * have closed since, and then the GL objects are gone with it */
	if (self->textures && IsWindowReady ())
	{
		UnloadTexture (self->dot);
		UnloadTexture (self->ring);
	}
	g_array_unref (self->drops);
	g_array_unref (self->rings);
	g_array_unref (self->emitters);
	lrg_particle_rng_free (self->rng);
	g_clear_object (&self->world);

	G_OBJECT_CLASS (lrg_voxel_fluid_fx_parent_class)->finalize (object);
}

static void
lrg_voxel_fluid_fx_class_init (LrgVoxelFluidFxClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_voxel_fluid_fx_finalize;
}

static void
lrg_voxel_fluid_fx_init (LrgVoxelFluidFx *self)
{
	self->drops = g_array_new (FALSE, FALSE, sizeof (Drop));
	self->rings = g_array_new (FALSE, FALSE, sizeof (Ring));
	self->emitters = g_array_new (FALSE, FALSE, sizeof (LrgVoxelFluidEmitter));
	self->rng = lrg_particle_rng_new (1);
	self->max_drops = 2048;
	self->max_rings = 256;
	self->range = 32.0;
	self->ambient = TRUE;
	self->daylight = 1.0f;
}

LrgVoxelFluidFx *
lrg_voxel_fluid_fx_new (LrgVoxelWorld *world)
{
	LrgVoxelFluidFx *self;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), NULL);

	self = g_object_new (LRG_TYPE_VOXEL_FLUID_FX, NULL);
	self->world = g_object_ref (world);
	return self;
}

LrgVoxelWorld *
lrg_voxel_fluid_fx_get_world (LrgVoxelFluidFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_FX (self), NULL);

	return self->world;
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

void
lrg_voxel_fluid_fx_set_seed (LrgVoxelFluidFx *self,
                             guint64          seed)
{
	g_return_if_fail (LRG_IS_VOXEL_FLUID_FX (self));

	lrg_particle_rng_seed (self->rng, seed);
}

void
lrg_voxel_fluid_fx_set_max_particles (LrgVoxelFluidFx *self,
                                      guint            max)
{
	g_return_if_fail (LRG_IS_VOXEL_FLUID_FX (self));

	self->max_drops = max;
}

guint
lrg_voxel_fluid_fx_get_max_particles (LrgVoxelFluidFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_FX (self), 0);

	return self->max_drops;
}

void
lrg_voxel_fluid_fx_set_max_ripples (LrgVoxelFluidFx *self,
                                    guint            max)
{
	g_return_if_fail (LRG_IS_VOXEL_FLUID_FX (self));

	self->max_rings = max;
}

guint
lrg_voxel_fluid_fx_get_max_ripples (LrgVoxelFluidFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_FX (self), 0);

	return self->max_rings;
}

void
lrg_voxel_fluid_fx_set_range (LrgVoxelFluidFx *self,
                              gdouble          range)
{
	g_return_if_fail (LRG_IS_VOXEL_FLUID_FX (self));
	g_return_if_fail (isfinite (range) && range > 0.0);

	self->range = range;
	self->refresh = 0.0f;
}

gdouble
lrg_voxel_fluid_fx_get_range (LrgVoxelFluidFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_FX (self), 0.0);

	return self->range;
}

void
lrg_voxel_fluid_fx_set_ambient (LrgVoxelFluidFx *self,
                                gboolean         ambient)
{
	g_return_if_fail (LRG_IS_VOXEL_FLUID_FX (self));

	self->ambient = ambient;
	if (!ambient)
		g_array_set_size (self->emitters, 0);
	self->refresh = 0.0f;
}

gboolean
lrg_voxel_fluid_fx_get_ambient (LrgVoxelFluidFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_FX (self), FALSE);

	return self->ambient;
}

void
lrg_voxel_fluid_fx_set_daylight (LrgVoxelFluidFx *self,
                                 gfloat           daylight)
{
	g_return_if_fail (LRG_IS_VOXEL_FLUID_FX (self));

	self->daylight = isfinite (daylight) ? CLAMP (daylight, 0.0f, 1.0f) : 1.0f;
}

gfloat
lrg_voxel_fluid_fx_get_daylight (LrgVoxelFluidFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_FX (self), 1.0f);

	return self->daylight;
}

/* ==========================================================================
 * Spawning
 * ========================================================================== */

/* finite_point:
 * Whether a point can be floored into voxel coordinates. */
static gboolean
finite_point (gdouble x,
              gdouble y,
              gdouble z)
{
	return isfinite (x) && isfinite (y) && isfinite (z) &&
	       fabs (x) < COORD_LIMIT && fabs (y) < COORD_LIMIT && fabs (z) < COORD_LIMIT;
}

/* fluid_look:
 * The colour (@ring: paler, for rings) and glow of @block, reading the
 * fluid under the point when @block is air. Unknown fluids are a pale
 * blue. */
static void
fluid_look (LrgVoxelFluidFx *self,
            guint16          block,
            gdouble          x,
            gdouble          y,
            gdouble          z,
            gboolean         ring,
            guint8          *rgba,
            gboolean        *glow)
{
	LrgVoxelBlockRegistry *registry = lrg_voxel_world_get_registry (self->world);
	guint8 c[4] = { 120, 160, 230, 200 };
	gfloat white;
	guint  i;

	if (block == LRG_VOXEL_AIR)
		block = lrg_voxel_fluid_at_point (self->world, x, y - 0.05, z, NULL);
	*glow = FALSE;
	if (registry != NULL && block != LRG_VOXEL_AIR)
	{
		lrg_voxel_block_registry_get_color (registry, block, c);
		*glow = lrg_voxel_block_registry_get_emission (registry, block) > 0;
	}
	/* foam is paler than the body it comes from */
	white = ring ? 0.55f : 0.3f;
	for (i = 0; i < 3; i++)
		rgba[i] = (guint8) ((gfloat) c[i] + ((gfloat) 255 - (gfloat) c[i]) * white);
	rgba[3] = 230;
}

/* add_drop:
 * One droplet, unless the pool is full. */
static void
add_drop (LrgVoxelFluidFx *self,
          const gdouble   *p,
          const gfloat    *v,
          gfloat           size,
          gfloat           life,
          gfloat           gravity,
          const guint8    *rgba,
          gboolean         glow)
{
	Drop d;

	if (self->drops->len >= self->max_drops)
		return;
	memcpy (d.p, p, sizeof (d.p));
	memcpy (d.v, v, sizeof (d.v));
	d.age = 0.0f;
	d.life = life;
	d.size = size;
	d.gravity = gravity;
	memcpy (d.rgba, rgba, 4);
	d.glow = glow;
	g_array_append_val (self->drops, d);
}

/* add_ring:
 * One ring, unless the pool is full. */
static void
add_ring (LrgVoxelFluidFx *self,
          gdouble          x,
          gdouble          y,
          gdouble          z,
          gfloat           size,
          gfloat           drift_x,
          gfloat           drift_z,
          const guint8    *rgba,
          gboolean         glow)
{
	Ring r;

	gdouble cell;

	if (self->rings->len >= self->max_rings)
		return;
	/* a full cell's surface is reported at its top (cy + 1), but the
	 * mesher draws an open surface at most FLUID_SURFACE_TOP high: put
	 * the ring on the surface that is drawn */
	cell = floor (y - 1e-6);
	if (y - cell > FLUID_SURFACE_TOP)
		y = cell + FLUID_SURFACE_TOP;
	r.p[0] = x;
	r.p[1] = y;
	r.p[2] = z;
	r.drift[0] = drift_x;
	r.drift[1] = drift_z;
	r.age = 0.0f;
	r.size = CLAMP (size, 0.1f, 4.0f);
	r.life = 0.7f + 0.35f * r.size;
	memcpy (r.rgba, rgba, 4);
	r.glow = glow;
	g_array_append_val (self->rings, r);
}

/* spray:
 * One droplet thrown from @inner .. @inner + @spread around (@x, @y, @z),
 * upwards at @up_lo .. @up_hi and outwards at @out_lo .. @out_hi. */
static void
spray (LrgVoxelFluidFx *self,
       gdouble          x,
       gdouble          y,
       gdouble          z,
       gfloat           inner,
       gfloat           spread,
       gfloat           up_lo,
       gfloat           up_hi,
       gfloat           out_lo,
       gfloat           out_hi,
       gfloat           size,
       const guint8    *rgba,
       gboolean         glow)
{
	gdouble p[3];
	gfloat  v[3];
	gfloat  a = lrg_particle_rng_range (self->rng, 0.0f, (gfloat) (2.0 * G_PI));
	gfloat  r = inner + spread * sqrtf (lrg_particle_rng_next_float (self->rng));
	gfloat  out = lrg_particle_rng_range (self->rng, out_lo, out_hi);

	p[0] = x + (gdouble) (cosf (a) * r);
	p[1] = y + 0.02;
	p[2] = z + (gdouble) (sinf (a) * r);
	v[0] = cosf (a) * out;
	v[1] = lrg_particle_rng_range (self->rng, up_lo, up_hi);
	v[2] = sinf (a) * out;
	add_drop (self, p, v, size * lrg_particle_rng_range (self->rng, 0.7f, 1.3f),
	          lrg_particle_rng_range (self->rng, 0.8f, 1.6f), 1.0f, rgba, glow);
}

/* mist:
 * One puff of mist from within @spread of (@x, @y, @z): large, faint,
 * slow, hardly falling, short-lived; it makes the foot of a fall read
 * as white water from afar. */
static void
mist (LrgVoxelFluidFx *self,
      gdouble          x,
      gdouble          y,
      gdouble          z,
      gfloat           spread,
      const guint8    *rgba,
      gboolean         glow)
{
	gdouble p[3];
	gfloat  v[3];
	guint8  faint[4];
	gfloat  a = lrg_particle_rng_range (self->rng, 0.0f, (gfloat) (2.0 * G_PI));
	gfloat  r = spread * sqrtf (lrg_particle_rng_next_float (self->rng));
	gfloat  out = lrg_particle_rng_range (self->rng, 0.2f, 0.6f);

	memcpy (faint, rgba, 4);
	faint[3] = 110;
	p[0] = x + (gdouble) (cosf (a) * r);
	p[1] = y + 0.05;
	p[2] = z + (gdouble) (sinf (a) * r);
	v[0] = cosf (a) * out;
	v[1] = lrg_particle_rng_range (self->rng, 0.3f, 0.9f);
	v[2] = sinf (a) * out;
	add_drop (self, p, v, lrg_particle_rng_range (self->rng, 0.25f, 0.45f),
	          lrg_particle_rng_range (self->rng, 0.35f, 0.7f), 0.1f, faint, glow);
}

void
lrg_voxel_fluid_fx_splash (LrgVoxelFluidFx *self,
                           gdouble          x,
                           gdouble          y,
                           gdouble          z,
                           guint16          block,
                           gfloat           strength)
{
	guint8   rgba[4];
	guint8   ring_rgba[4];
	gboolean glow;
	gdouble  surface = y;
	gfloat   root;
	guint    n;
	guint    i;

	g_return_if_fail (LRG_IS_VOXEL_FLUID_FX (self));

	if (!finite_point (x, y, z) || !isfinite (strength) || strength <= 0.0f)
		return;
	strength = MIN (strength, 4.0f);
	root = sqrtf (strength);
	fluid_look (self, block, x, y, z, FALSE, rgba, &glow);
	fluid_look (self, block, x, y, z, TRUE, ring_rgba, &glow);
	n = MIN ((guint) (4.0f + 10.0f * strength), 48u);
	for (i = 0; i < n; i++)
		spray (self, x, y, z, 0.0f, 0.25f * MIN (strength, 2.0f),
		       2.0f * (0.6f + 0.4f * root), 4.5f * (0.6f + 0.4f * root),
		       0.4f * (0.5f + 0.5f * root), 1.6f * (0.5f + 0.5f * root),
		       0.11f * (0.8f + 0.2f * MIN (strength, 2.0f)), rgba, glow);
	/* and a puff of mist */
	n = (guint) (2.0f + 3.0f * strength);
	for (i = 0; i < n; i++)
		mist (self, x, y, z, 0.25f * MIN (strength, 2.0f), rgba, glow);
	/* a ring where it broke the surface (none on dry ground) */
	if (lrg_voxel_fluid_at_point (self->world, x, y - 0.05, z, &surface) != LRG_VOXEL_AIR)
		add_ring (self, x, surface, z, 0.5f + 0.45f * strength, 0.0f, 0.0f, ring_rgba, glow);
}

void
lrg_voxel_fluid_fx_ripple (LrgVoxelFluidFx *self,
                           gdouble          x,
                           gdouble          y,
                           gdouble          z,
                           guint16          block,
                           gfloat           size)
{
	guint8   rgba[4];
	gboolean glow;

	g_return_if_fail (LRG_IS_VOXEL_FLUID_FX (self));

	if (!finite_point (x, y, z) || !isfinite (size) || size <= 0.0f)
		return;
	fluid_look (self, block, x, y, z, TRUE, rgba, &glow);
	add_ring (self, x, y, z, size, 0.0f, 0.0f, rgba, glow);
}

/* spawns:
 * How many of something happening @rate times a second happen in @dt:
 * the whole part, plus one more with the chance of the fraction. */
static guint
spawns (LrgVoxelFluidFx *self,
        gfloat           rate,
        gfloat           dt)
{
	gfloat n = rate * dt;
	guint  whole;

	if (!(n > 0.0f))
		return 0;
	n = MIN (n, 64.0f);
	whole = (guint) n;
	if (lrg_particle_rng_next_float (self->rng) < n - (gfloat) whole)
		whole++;
	return whole;
}

/* play_emitters:
 * The ambient effects of one update. */
static void
play_emitters (LrgVoxelFluidFx *self,
               gfloat           dt)
{
	guint i;

	for (i = 0; i < self->emitters->len; i++)
	{
		const LrgVoxelFluidEmitter *em = &g_array_index (self->emitters, LrgVoxelFluidEmitter, i);
		guint8   rgba[4];
		guint8   ring_rgba[4];
		gboolean glow;
		gfloat   fill = CLAMP (em->strength, 0.0f, 1.0f);
		guint    n;
		guint    k;
		guint    m;

		switch (em->kind)
		{
		case LRG_VOXEL_FLUID_EMITTER_SPLASH:
			n = spawns (self, SPLASH_DROPS * fill, dt);
			k = spawns (self, SPLASH_RINGS, dt);
			m = spawns (self, SPLASH_MIST * fill, dt);
			if (n == 0 && k == 0 && m == 0)
				break;
			fluid_look (self, em->block, em->x, em->y, em->z, FALSE, rgba, &glow);
			fluid_look (self, em->block, em->x, em->y, em->z, TRUE, ring_rgba, &glow);
			while (n-- > 0)
				spray (self, em->x, em->y, em->z, 0.45f, 0.2f, 1.5f, 3.5f, 0.4f, 1.4f, 0.1f, rgba, glow);
			while (m-- > 0)
				mist (self, em->x, em->y, em->z, 0.6f, rgba, glow);
			while (k-- > 0)
				add_ring (self,
				          em->x + (gdouble) lrg_particle_rng_range (self->rng, -0.15f, 0.15f),
				          em->y,
				          em->z + (gdouble) lrg_particle_rng_range (self->rng, -0.15f, 0.15f),
				          lrg_particle_rng_range (self->rng, 0.8f, 1.5f), 0.0f, 0.0f, ring_rgba, glow);
			break;

		case LRG_VOXEL_FLUID_EMITTER_IMPACT:
			n = spawns (self, IMPACT_DROPS * fill, dt);
			m = spawns (self, IMPACT_MIST * fill, dt);
			if (n == 0 && m == 0)
				break;
			fluid_look (self, em->block, em->x, em->y, em->z, FALSE, rgba, &glow);
			while (n-- > 0)
				spray (self, em->x, em->y, em->z, 0.45f, 0.2f, 1.2f, 2.8f, 0.5f, 1.6f, 0.1f, rgba, glow);
			while (m-- > 0)
				mist (self, em->x, em->y, em->z, 0.6f, rgba, glow);
			break;

		case LRG_VOXEL_FLUID_EMITTER_FLOW:
		default:
			k = spawns (self, FLOW_RINGS * MIN (em->strength, 2.0f), dt);
			/* a wide river has hundreds of running cells: its rings may
			 * take 60% of the pool, so splashes always find room */
			if (k == 0 || self->rings->len * 5 >= self->max_rings * 3)
				break;
			fluid_look (self, em->block, em->x, em->y, em->z, TRUE, ring_rgba, &glow);
			while (k-- > 0)
				add_ring (self,
				          em->x + (gdouble) lrg_particle_rng_range (self->rng, -0.4f, 0.4f),
				          em->y,
				          em->z + (gdouble) lrg_particle_rng_range (self->rng, -0.4f, 0.4f),
				          lrg_particle_rng_range (self->rng, 0.45f, 0.8f),
				          em->flow_x * em->strength * 0.5f, em->flow_z * em->strength * 0.5f,
				          ring_rgba, glow);
			break;
		}
	}
}

/* ==========================================================================
 * Update
 * ========================================================================== */

/* drop_lands:
 * Whether a droplet at @p (falling when @falling) has hit something: a
 * solid block (a box block only where its collision boxes are), or a
 * fluid whose surface is above it (then *@out_surface is that surface
 * and *@out_fluid the fluid). The fluid may be a waterlogged cell's
 * (0.32): the drop dies on its surface, or on the block's boxes above
 * it. */
static gboolean
drop_lands (LrgVoxelFluidFx *self,
            const gdouble   *p,
            gboolean         falling,
            gdouble         *out_surface,
            guint16         *out_fluid)
{
	LrgVoxelBlockRegistry *registry = lrg_voxel_world_get_registry (self->world);
	guint16 id;
	guint16 fluid;
	guint16 fluid_state;
	gint    cell[3];
	guint   a;

	*out_fluid = LRG_VOXEL_AIR;
	for (a = 0; a < 3; a++)
		cell[a] = (gint) floor (p[a]);
	id = lrg_voxel_world_get_voxel (self->world, cell[0], cell[1], cell[2]);
	if (id == LRG_VOXEL_AIR || registry == NULL)
		return FALSE;
	if (lrg_voxel_world_get_fluid (self->world, cell[0], cell[1], cell[2], &fluid, &fluid_state))
	{
		/* rising out of the spray it came from is fine, and a falling
		 * column is mostly air and spray: drops pass through it */
		if (falling && lrg_voxel_fluid_state_get_flow (fluid_state) != LRG_VOXEL_FLUID_FLOW_DOWN)
		{
			*out_fluid = lrg_voxel_fluid_at_point (self->world, p[0], p[1], p[2], out_surface);
			if (*out_fluid != LRG_VOXEL_AIR)
				return TRUE;
		}
		/* a fluid block holds nothing else; a waterlogged cell its block */
		if (lrg_voxel_block_registry_is_fluid (registry, id))
			return FALSE;
	}
	if (!lrg_voxel_block_registry_is_collidable (registry, id) ||
	    lrg_voxel_block_registry_get_render_mode (registry, id) == LRG_VOXEL_RENDER_INVISIBLE)
		return FALSE;
	if (lrg_voxel_block_registry_get_shape (registry, id) == LRG_VOXEL_SHAPE_BOXES)
	{
		gfloat lo[3];
		gfloat hi[3];

		for (a = 0; a < 3; a++)
		{
			lo[a] = (gfloat) (p[a] - (gdouble) cell[a]);
			hi[a] = lo[a] + 1e-3f;
		}
		return lrg_voxel_block_registry_box_overlaps (registry, id,
		                                              lrg_voxel_world_get_state (self->world, cell[0], cell[1],
		                                                                         cell[2]),
		                                              lo, hi);
	}
	return TRUE;
}

void
lrg_voxel_fluid_fx_update (LrgVoxelFluidFx  *self,
                           gfloat            dt,
                           LrgVoxelRenderer *renderer,
                           gdouble           eye_x,
                           gdouble           eye_y,
                           gdouble           eye_z)
{
	gfloat drag;
	guint  i;

	g_return_if_fail (LRG_IS_VOXEL_FLUID_FX (self));
	g_return_if_fail (renderer == NULL || LRG_IS_VOXEL_RENDERER (renderer));

	if (!isfinite (dt) || dt <= 0.0f)
		return;
	dt = MIN (dt, 0.1f);

	/* 1. the ambient emitters near the eye, read again now and then */
	if (self->ambient && renderer != NULL)
	{
		self->refresh -= dt;
		if (self->refresh <= 0.0f && finite_point (eye_x, eye_y, eye_z))
		{
			g_array_unref (self->emitters);
			self->emitters = lrg_voxel_renderer_collect_fluid_emitters (renderer, eye_x, eye_y, eye_z,
			                                                            self->range);
			self->refresh = EMITTER_REFRESH;
		}
		play_emitters (self, dt);
	}

	/* 2. droplets: gravity, drag, and where they land. Removal swaps the
	 * last one in, so walk backwards */
	drag = MAX (0.0f, 1.0f - DROP_DRAG * dt);
	for (i = self->drops->len; i-- > 0;)
	{
		Drop    *d = &g_array_index (self->drops, Drop, i);
		gdouble  surface = 0.0;
		guint16  fluid = LRG_VOXEL_AIR;
		guint    a;

		d->v[1] -= DROP_GRAVITY * d->gravity * dt;
		for (a = 0; a < 3; a++)
		{
			d->v[a] *= drag;
			d->p[a] += (gdouble) (d->v[a] * dt);
		}
		d->age += dt;
		if (d->age < d->life && finite_point (d->p[0], d->p[1], d->p[2]) &&
		    !drop_lands (self, d->p, d->v[1] < 0.0f, &surface, &fluid))
			continue;
		/* some drops leave a small ring where they fall back in */
		if (d->age < d->life && fluid != LRG_VOXEL_AIR &&
		    lrg_particle_rng_next_float (self->rng) < LANDING_RING_CHANCE)
		{
			guint8   rgba[4];
			gboolean glow;

			fluid_look (self, fluid, d->p[0], surface, d->p[2], TRUE, rgba, &glow);
			add_ring (self, d->p[0], surface, d->p[2], 0.25f, 0.0f, 0.0f, rgba, glow);
		}
		g_array_remove_index_fast (self->drops, i);
	}

	/* 3. rings spread (by their age, when drawn), drift and fade out */
	for (i = self->rings->len; i-- > 0;)
	{
		Ring *r = &g_array_index (self->rings, Ring, i);

		r->age += dt;
		r->p[0] += (gdouble) (r->drift[0] * dt);
		r->p[2] += (gdouble) (r->drift[1] * dt);
		if (r->age >= r->life)
			g_array_remove_index_fast (self->rings, i);
	}
}

void
lrg_voxel_fluid_fx_clear (LrgVoxelFluidFx *self)
{
	g_return_if_fail (LRG_IS_VOXEL_FLUID_FX (self));

	g_array_set_size (self->drops, 0);
	g_array_set_size (self->rings, 0);
	g_array_set_size (self->emitters, 0);
	self->refresh = 0.0f;
}

guint
lrg_voxel_fluid_fx_get_particle_count (LrgVoxelFluidFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_FX (self), 0);

	return self->drops->len;
}

guint
lrg_voxel_fluid_fx_get_ripple_count (LrgVoxelFluidFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_FX (self), 0);

	return self->rings->len;
}

guint
lrg_voxel_fluid_fx_get_emitter_count (LrgVoxelFluidFx *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_FX (self), 0);

	return self->emitters->len;
}

/* ring_now:
 * A ring's radius and opacity at its age: it spreads fast, then slows,
 * and fades as it spreads. */
static void
ring_now (const Ring *r,
          gfloat     *radius,
          gfloat     *alpha)
{
	gfloat t = CLAMP (r->age / r->life, 0.0f, 1.0f);
	gfloat left = 1.0f - t;

	*radius = r->size * (0.2f + 0.8f * (1.0f - left * left));
	*alpha = powf (left, 1.5f) * 0.6f;
}

gboolean
lrg_voxel_fluid_fx_get_particle (LrgVoxelFluidFx *self,
                                 guint            index,
                                 gdouble         *out_position,
                                 gfloat          *out_velocity)
{
	const Drop *d;

	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_FX (self), FALSE);

	if (index >= self->drops->len)
		return FALSE;
	d = &g_array_index (self->drops, Drop, index);
	if (out_position != NULL)
		memcpy (out_position, d->p, sizeof (d->p));
	if (out_velocity != NULL)
		memcpy (out_velocity, d->v, sizeof (d->v));
	return TRUE;
}

gboolean
lrg_voxel_fluid_fx_get_ripple (LrgVoxelFluidFx *self,
                               guint            index,
                               gdouble         *out_position,
                               gfloat          *out_radius,
                               gfloat          *out_alpha)
{
	const Ring *r;
	gfloat      radius;
	gfloat      alpha;

	g_return_val_if_fail (LRG_IS_VOXEL_FLUID_FX (self), FALSE);

	if (index >= self->rings->len)
		return FALSE;
	r = &g_array_index (self->rings, Ring, index);
	ring_now (r, &radius, &alpha);
	if (out_position != NULL)
		memcpy (out_position, r->p, sizeof (r->p));
	if (out_radius != NULL)
		*out_radius = radius;
	if (out_alpha != NULL)
		*out_alpha = alpha;
	return TRUE;
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

/* make_texture:
 * A white RGBA texture of @size x @size whose alpha is @shape at each
 * pixel's distance from the centre (0 centre .. 1 edge). */
static Texture2D
make_texture (gint     size,
              gfloat (*shape) (gfloat d))
{
	Image   img;
	guint8 *px;
	gint    x;
	gint    y;
	Texture2D tex;

	px = (guint8 *) MemAlloc ((unsigned int) (size * size * 4));
	for (y = 0; y < size; y++)
		for (x = 0; x < size; x++)
		{
			gfloat dx = ((gfloat) x + 0.5f) / (gfloat) size * 2.0f - 1.0f;
			gfloat dy = ((gfloat) y + 0.5f) / (gfloat) size * 2.0f - 1.0f;
			gfloat a = CLAMP (shape (sqrtf (dx * dx + dy * dy)), 0.0f, 1.0f);
			guint8 *o = px + ((gsize) y * (gsize) size + (gsize) x) * 4;

			o[0] = 255;
			o[1] = 255;
			o[2] = 255;
			o[3] = (guint8) (a * 255.0f + 0.5f);
		}
	img.data = px;
	img.width = size;
	img.height = size;
	img.mipmaps = 1;
	img.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
	tex = LoadTextureFromImage (img);
	UnloadImage (img);
	SetTextureFilter (tex, TEXTURE_FILTER_BILINEAR);
	return tex;
}

/* dot_shape: a soft round droplet */
static gfloat
dot_shape (gfloat d)
{
	return (d >= 1.0f) ? 0.0f : 1.0f - d * d * d;
}

/* ring_shape: a bright rim and a faint inner wave */
static gfloat
ring_shape (gfloat d)
{
	gfloat rim = (d - 0.82f) / 0.08f;
	gfloat inner = (d - 0.55f) / 0.12f;

	if (d >= 1.0f)
		return 0.0f;
	return expf (-rim * rim) + 0.25f * expf (-inner * inner);
}

/* shade:
 * The brightness (0.08 .. 1) of a voxel-space point: its cell's block
 * light or sky light times daylight, whichever is brighter. */
static gfloat
shade (LrgVoxelFluidFx *self,
       const gdouble   *p,
       gboolean         glow)
{
	guint8 l;
	gfloat sky;
	gfloat blk;

	if (glow)
		return 1.0f;
	l = lrg_voxel_world_get_light (self->world, (gint) floor (p[0]), (gint) floor (p[1]),
	                               (gint) floor (p[2]));
	sky = (gfloat) (l >> 4) / 15.0f * self->daylight;
	blk = (gfloat) (l & 15) / 15.0f;
	return MAX (MAX (sky, blk), 0.08f);
}

/* colour:
 * Sets the vertex colour of a droplet or ring at brightness @b, opacity
 * @a. */
static void
colour (const guint8 *rgba,
        gfloat        b,
        gfloat        a)
{
	rlColor4ub ((unsigned char) ((gfloat) rgba[0] * b), (unsigned char) ((gfloat) rgba[1] * b),
	            (unsigned char) ((gfloat) rgba[2] * b),
	            (unsigned char) CLAMP ((gfloat) rgba[3] * a, 0.0f, 255.0f));
}

/* quad:
 * One textured quad through four render-space corners. */
static void
quad (guint         texture,
      const gfloat  c[4][3])
{
	static const gfloat uv[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
	guint i;

	rlCheckRenderBatchLimit (4);
	rlSetTexture (texture);
	rlBegin (RL_QUADS);
	for (i = 0; i < 4; i++)
	{
		rlTexCoord2f (uv[i][0], uv[i][1]);
		rlVertex3f (c[i][0], c[i][1], c[i][2]);
	}
	rlEnd ();
}

void
lrg_voxel_fluid_fx_draw (LrgVoxelFluidFx  *self,
                         LrgVoxelRenderer *renderer)
{
	Matrix  mv;
	gdouble origin[3] = { 0.0, 0.0, 0.0 };
	gdouble s;
	gfloat  right[3];
	gfloat  up[3];
	guint   i;

	g_return_if_fail (LRG_IS_VOXEL_FLUID_FX (self));
	g_return_if_fail (renderer == NULL || LRG_IS_VOXEL_RENDERER (renderer));

	if ((self->drops->len == 0 && self->rings->len == 0) || !IsWindowReady ())
		return;
	if (!self->textures)
	{
		self->dot = make_texture (16, dot_shape);
		self->ring = make_texture (64, ring_shape);
		self->textures = TRUE;
	}
	if (renderer != NULL)
		lrg_voxel_renderer_get_origin (renderer, &origin[0], &origin[1], &origin[2]);
	s = (gdouble) lrg_voxel_world_get_voxel_size (self->world);
	/* the camera's right and up, from the rows of the view matrix */
	mv = rlGetMatrixModelview ();
	right[0] = mv.m0;
	right[1] = mv.m4;
	right[2] = mv.m8;
	up[0] = mv.m1;
	up[1] = mv.m5;
	up[2] = mv.m9;

	rlDrawRenderBatchActive ();
	rlDisableDepthMask ();
	rlDisableBackfaceCulling ();

	/* rings: flat on the surface, a hair above it */
	for (i = 0; i < self->rings->len; i++)
	{
		const Ring *r = &g_array_index (self->rings, Ring, i);
		gfloat radius;
		gfloat alpha;
		gfloat cx = (gfloat) (r->p[0] * s - origin[0]);
		gfloat cy = (gfloat) ((r->p[1] + 0.015) * s - origin[1]);
		gfloat cz = (gfloat) (r->p[2] * s - origin[2]);
		gfloat rr;
		gfloat c[4][3];

		ring_now (r, &radius, &alpha);
		rr = radius * (gfloat) s;
		c[0][0] = cx - rr; c[0][1] = cy; c[0][2] = cz - rr;
		c[1][0] = cx - rr; c[1][1] = cy; c[1][2] = cz + rr;
		c[2][0] = cx + rr; c[2][1] = cy; c[2][2] = cz + rr;
		c[3][0] = cx + rr; c[3][1] = cy; c[3][2] = cz - rr;
		colour (r->rgba, shade (self, r->p, r->glow), alpha);
		quad (self->ring.id, c);
	}

	/* droplets: facing the camera, shrinking a little as they age */
	for (i = 0; i < self->drops->len; i++)
	{
		const Drop *d = &g_array_index (self->drops, Drop, i);
		gfloat h = d->size * (gfloat) s * (1.0f - 0.4f * CLAMP (d->age / d->life, 0.0f, 1.0f));
		gfloat cx = (gfloat) (d->p[0] * s - origin[0]);
		gfloat cy = (gfloat) (d->p[1] * s - origin[1]);
		gfloat cz = (gfloat) (d->p[2] * s - origin[2]);
		gfloat c[4][3];
		guint  a;

		for (a = 0; a < 3; a++)
		{
			gfloat m = (a == 0) ? cx : (a == 1) ? cy : cz;

			c[0][a] = m - right[a] * h + up[a] * h;
			c[1][a] = m - right[a] * h - up[a] * h;
			c[2][a] = m + right[a] * h - up[a] * h;
			c[3][a] = m + right[a] * h + up[a] * h;
		}
		/* fading out over the last third of its life */
		colour (d->rgba, shade (self, d->p, d->glow), MIN (1.0f, (1.0f - d->age / d->life) * 3.0f));
		quad (self->dot.id, c);
	}

	rlDrawRenderBatchActive ();
	rlSetTexture (0);
	rlEnableBackfaceCulling ();
	rlEnableDepthMask ();
}
