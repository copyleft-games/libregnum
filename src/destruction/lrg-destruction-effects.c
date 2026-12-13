/* lrg-destruction-effects.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructionEffects: maps destruction signals to effect requests and
 * performs them (particles, decals, foley sounds, screen shake).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <graylib.h>
#include <raylib.h>

#include "lrg-destruction-effects.h"
#include "lrg-destruction-private.h"

G_DEFINE_BOXED_TYPE (LrgDestructionEffect, lrg_destruction_effect,
                     lrg_destruction_effect_copy, lrg_destruction_effect_free)

/* number of LrgDestructionEffectKind values */
#define N_KINDS (LRG_DESTRUCTION_EFFECT_SHAKE + 1)
/* variants of each synthesized clip kept for variety */
#define SOUND_VARIANTS (3)
/* number of LrgFoleyKind values the cache covers */
#define N_FOLEY (LRG_FOLEY_COLLAPSE + 1)

/* The synthesized WAV images, shared between the effects handler and its
 * preload thread: either side may finish first, so it is reference
 * counted and every slot is read and written under the lock. */
typedef struct
{
	gint     ref_count;
	GMutex   lock;
	gint     cancelled;                               /* atomic */
	gint     preloading;                              /* atomic: a thread runs */
	GBytes  *wav[N_FOLEY][SOUND_VARIANTS];
} SoundCache;

static SoundCache *
sound_cache_new (void)
{
	SoundCache *c = g_new0 (SoundCache, 1);

	c->ref_count = 1;
	g_mutex_init (&c->lock);
	return c;
}

static SoundCache *
sound_cache_ref (SoundCache *c)
{
	g_atomic_int_inc (&c->ref_count);
	return c;
}

static void
sound_cache_unref (SoundCache *c)
{
	guint k;
	guint v;

	if (!g_atomic_int_dec_and_test (&c->ref_count))
		return;
	for (k = 0; k < N_FOLEY; k++)
		for (v = 0; v < SOUND_VARIANTS; v++)
			g_clear_pointer (&c->wav[k][v], g_bytes_unref);
	g_mutex_clear (&c->lock);
	g_free (c);
}

/* sound_cache_get:
 * The WAV of a clip, synthesizing it here when it is not there yet. */
static GBytes *
sound_cache_get (SoundCache   *c,
                 LrgFoleyKind  kind,
                 guint         v)
{
	GBytes *wav;

	g_mutex_lock (&c->lock);
	wav = c->wav[kind][v] != NULL ? g_bytes_ref (c->wav[kind][v]) : NULL;
	g_mutex_unlock (&c->lock);
	if (wav != NULL)
		return wav;

	/* not preloaded (yet): make it now, keep it for next time */
	wav = lrg_foley_synthesize (kind, v, 0, NULL);
	if (wav == NULL)
		return NULL;
	g_mutex_lock (&c->lock);
	if (c->wav[kind][v] == NULL)
		c->wav[kind][v] = g_bytes_ref (wav);
	g_mutex_unlock (&c->lock);
	return wav;
}

/* preload_thread:
 * Synthesizes every destruction clip into the cache, most used first,
 * stopping early when cancelled. */
static gpointer
preload_thread (gpointer data)
{
	static const LrgFoleyKind order[] = {
		LRG_FOLEY_IMPACT_STONE, LRG_FOLEY_BREAK_STONE, LRG_FOLEY_EXPLOSION,
		LRG_FOLEY_IMPACT_WOOD, LRG_FOLEY_BREAK_WOOD, LRG_FOLEY_IMPACT_GLASS,
		LRG_FOLEY_SHATTER_GLASS, LRG_FOLEY_IMPACT_METAL, LRG_FOLEY_BREAK_METAL,
		LRG_FOLEY_COLLAPSE, LRG_FOLEY_FOOTSTEP_DIRT
	};
	SoundCache *c = data;
	guint       v;
	guint       i;

	for (v = 0; v < SOUND_VARIANTS; v++)
		for (i = 0; i < G_N_ELEMENTS (order); i++)
		{
			GBytes  *wav;
			gboolean have;

			if (g_atomic_int_get (&c->cancelled))
				goto out;
			g_mutex_lock (&c->lock);
			have = c->wav[order[i]][v] != NULL;
			g_mutex_unlock (&c->lock);
			if (have)
				continue;
			wav = lrg_foley_synthesize (order[i], v, 0, NULL);
			g_mutex_lock (&c->lock);
			if (c->wav[order[i]][v] == NULL)
				c->wav[order[i]][v] = wav;
			else
				g_clear_pointer (&wav, g_bytes_unref);
			g_mutex_unlock (&c->lock);
		}
out:
	g_atomic_int_set (&c->preloading, 0);
	sound_cache_unref (c);
	return NULL;
}

struct _LrgDestructionEffects
{
	GObject              parent_instance;

	LrgDestructionWorld *world;
	gulong               damaged_handler;
	gulong               applied_handler;
	gulong               state_handler;

	LrgParticleSystem   *dust;
	LrgParticleSystem   *shards;
	LrgScreenShake      *shake;

	gboolean             has_listener;
	gdouble              listener[3];

	gboolean             sound_enabled;
	gdouble              sound_volume;
	gdouble              range;
	GrlSound            *sounds[N_FOLEY][SOUND_VARIANTS];
	gboolean             sound_failed[N_FOLEY][SOUND_VARIANTS];
	SoundCache          *cache;       /* WAV bytes, shared with the preload thread */
	guint                sound_turn;

	GPtrArray           *decals;      /* LrgDecal*, oldest first */
	LrgDecalSet         *decal_set;   /* mirrors decals when set */
	guint                max_decals;

	guint                counts[N_KINDS];
};

G_DEFINE_FINAL_TYPE (LrgDestructionEffects, lrg_destruction_effects, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_SOUND_ENABLED,
	PROP_SOUND_VOLUME,
	PROP_RANGE,
	PROP_MAX_DECALS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_EFFECT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ==========================================================================
 * LrgDestructionEffect
 * ========================================================================== */

LrgDestructionEffect *
lrg_destruction_effect_copy (const LrgDestructionEffect *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	return g_memdup2 (self, sizeof (LrgDestructionEffect));
}

void
lrg_destruction_effect_free (LrgDestructionEffect *self)
{
	g_free (self);
}

LrgFoleyKind
lrg_destruction_sound_for (LrgDestructionSound sound,
                           gboolean            breaking)
{
	switch (sound)
	{
	case LRG_DESTRUCTION_SOUND_WOOD:
		return breaking ? LRG_FOLEY_BREAK_WOOD : LRG_FOLEY_IMPACT_WOOD;
	case LRG_DESTRUCTION_SOUND_GLASS:
		return breaking ? LRG_FOLEY_SHATTER_GLASS : LRG_FOLEY_IMPACT_GLASS;
	case LRG_DESTRUCTION_SOUND_METAL:
		return breaking ? LRG_FOLEY_BREAK_METAL : LRG_FOLEY_IMPACT_METAL;
	case LRG_DESTRUCTION_SOUND_DIRT:
		return breaking ? LRG_FOLEY_BREAK_STONE : LRG_FOLEY_FOOTSTEP_DIRT;
	case LRG_DESTRUCTION_SOUND_STONE:
	case LRG_DESTRUCTION_SOUND_NONE:
	default:
		return breaking ? LRG_FOLEY_BREAK_STONE : LRG_FOLEY_IMPACT_STONE;
	}
}

/* ==========================================================================
 * Performing effects (the class handler of ::effect)
 * ========================================================================== */

/* distance_gain:
 * 1 at the listener falling linearly to 0 at the range; 1 without a
 * listener. */
static gdouble
distance_gain (LrgDestructionEffects *self,
               const gdouble         *p)
{
	gdouble dx;
	gdouble dy;
	gdouble dz;
	gdouble d;

	if (!self->has_listener || self->range <= 0.0)
		return 1.0;
	dx = p[0] - self->listener[0];
	dy = p[1] - self->listener[1];
	dz = p[2] - self->listener[2];
	d = sqrt (dx * dx + dy * dy + dz * dz);
	return d >= self->range ? 0.0 : 1.0 - d / self->range;
}

/* emit_particles:
 * A burst coloured @rgba from @system's first emitter. */
static void
emit_particles (LrgParticleSystem          *system,
                const LrgDestructionEffect *e,
                guint                       count)
{
	GList *emitters;

	if (system == NULL || count == 0)
		return;
	emitters = lrg_particle_system_get_emitters (system);
	if (emitters != NULL)
	{
		LrgParticleEmitter *em = emitters->data;
		gfloat r = (gfloat) e->color[0] / 255.0f;
		gfloat g = (gfloat) e->color[1] / 255.0f;
		gfloat b = (gfloat) e->color[2] / 255.0f;
		gfloat a = (gfloat) e->color[3] / 255.0f;
		gfloat s0[4];
		gfloat s1[4];

		/* colour this burst, then give the game its emitter colours back */
		lrg_particle_emitter_get_start_color (em, &s0[0], &s0[1], &s0[2], &s0[3]);
		lrg_particle_emitter_get_end_color (em, &s1[0], &s1[1], &s1[2], &s1[3]);
		lrg_particle_emitter_set_start_color (em, r, g, b, a);
		lrg_particle_emitter_set_end_color (em, r, g, b, 0.0f);
		lrg_particle_system_emit_at (system, (gfloat) e->position[0], (gfloat) e->position[1],
		                             (gfloat) e->position[2], count);
		lrg_particle_emitter_set_start_color (em, s0[0], s0[1], s0[2], s0[3]);
		lrg_particle_emitter_set_end_color (em, s1[0], s1[1], s1[2], s1[3]);
		return;
	}
	lrg_particle_system_emit_at (system, (gfloat) e->position[0], (gfloat) e->position[1],
	                             (gfloat) e->position[2], count);
}

/* quat_from_up:
 * The unit quaternion turning +Y onto @n (decals project along their
 * local Y axis). */
static void
quat_from_up (const gdouble *n,
              gfloat        *q)
{
	gdouble x = n[0];
	gdouble y = n[1];
	gdouble z = n[2];
	gdouble l = sqrt (x * x + y * y + z * z);
	gdouble w;
	gdouble cx;
	gdouble cz;
	gdouble ql;

	if (!(l > 1.0e-9))
	{
		q[0] = q[1] = q[2] = 0.0f;
		q[3] = 1.0f;
		return;
	}
	x /= l;
	y /= l;
	z /= l;
	if (y < -0.999999)
	{
		/* straight down: half a turn about X */
		q[0] = 1.0f;
		q[1] = q[2] = q[3] = 0.0f;
		return;
	}
	/* (0,1,0) x n = (z, 0, -x); w = 1 + dot */
	cx = z;
	cz = -x;
	w = 1.0 + y;
	ql = sqrt (cx * cx + cz * cz + w * w);
	q[0] = (gfloat) (cx / ql);
	q[1] = 0.0f;
	q[2] = (gfloat) (cz / ql);
	q[3] = (gfloat) (w / ql);
}

/* drop_oldest_decal:
 * Removes the oldest decal (also from the decal set). */
static void
drop_oldest_decal (LrgDestructionEffects *self)
{
	if (self->decals->len == 0)
		return;
	if (self->decal_set != NULL)
		lrg_decal_set_remove (self->decal_set, g_ptr_array_index (self->decals, 0));
	g_ptr_array_remove_index (self->decals, 0);
}

/* add_decal:
 * A crack or scorch decal on the surface; the oldest goes past the cap. */
static void
add_decal (LrgDestructionEffects      *self,
           const LrgDestructionEffect *e)
{
	g_autoptr(LrgDecal) decal = NULL;
	gfloat pos[3];
	gfloat rot[4];
	gfloat size[3];
	gfloat r;

	if (self->max_decals == 0)
		return;
	decal = lrg_decal_new ();
	r = (gfloat) MAX (e->size, 0.05);
	pos[0] = (gfloat) e->position[0];
	pos[1] = (gfloat) e->position[1];
	pos[2] = (gfloat) e->position[2];
	quat_from_up (e->normal, rot);
	size[0] = 2.0f * r;
	size[1] = MAX (0.5f * r, 0.2f);
	size[2] = 2.0f * r;
	lrg_decal_set_trs (decal, pos, rot, size);
	if (e->kind == LRG_DESTRUCTION_EFFECT_SCORCH)
		lrg_decal_set_color (decal, 0.06f, 0.05f, 0.045f, 0.85f);
	else
		lrg_decal_set_color (decal, (gfloat) e->color[0] / 510.0f, (gfloat) e->color[1] / 510.0f,
		                     (gfloat) e->color[2] / 510.0f, 0.9f);
	lrg_decal_set_opacity (decal, (gfloat) CLAMP (0.4 + 0.6 * e->intensity, 0.0, 1.0));

	while (self->decals->len >= self->max_decals)
		drop_oldest_decal (self);
	if (self->decal_set != NULL)
		lrg_decal_set_add (self->decal_set, decal);
	g_ptr_array_add (self->decals, g_steal_pointer (&decal));
}

/* audio_ready:
 * Whether the game already opened the audio device. Never opens it:
 * grl_audio_device_get_default() would, and effects must stay silent
 * (and off the sound card) in headless runs and tests. */
static gboolean
audio_ready (void)
{
	return IsAudioDeviceReady ();
}

/* sound_clip:
 * The cached clip of @kind, variant @v, synthesized on first use. */
static GrlSound *
sound_clip (LrgDestructionEffects *self,
            LrgFoleyKind           kind,
            guint                  v)
{
	g_autoptr(GBytes) wav = NULL;
	gconstpointer     data;
	gsize             size = 0;

	if ((guint) kind >= N_FOLEY || v >= SOUND_VARIANTS || self->sound_failed[kind][v] ||
	    self->cache == NULL)
		return NULL;
	if (self->sounds[kind][v] != NULL)
		return self->sounds[kind][v];

	wav = sound_cache_get (self->cache, kind, v);
	if (wav != NULL)
	{
		data = g_bytes_get_data (wav, &size);
		self->sounds[kind][v] = grl_sound_new_from_memory (".wav", data, size, NULL);
	}
	if (self->sounds[kind][v] == NULL)
		self->sound_failed[kind][v] = TRUE;
	return self->sounds[kind][v];
}

/* play_sound:
 * Plays a variant of the clip, quieter with distance. */
static void
play_sound (LrgDestructionEffects      *self,
            const LrgDestructionEffect *e)
{
	GrlSound *clip;
	gdouble   gain;

	if (!self->sound_enabled || self->sound_volume <= 0.0)
		return;
	gain = distance_gain (self, e->position) * CLAMP (e->intensity, 0.0, 1.0) * self->sound_volume;
	if (gain <= 0.01 || !audio_ready ())
		return;
	clip = sound_clip (self, e->sound, self->sound_turn++ % SOUND_VARIANTS);
	if (clip == NULL)
		return;
	grl_sound_set_volume (clip, (gfloat) MIN (gain, 1.0));
	grl_sound_play (clip);
}

/* real_effect:
 * The class handler: performs a request with the sinks we have. */
static void
real_effect (LrgDestructionEffects      *self,
             const LrgDestructionEffect *e)
{
	switch (e->kind)
	{
	case LRG_DESTRUCTION_EFFECT_DUST:
		emit_particles (self->dust, e, (guint) (6.0 + 60.0 * CLAMP (e->intensity, 0.0, 1.0)));
		break;
	case LRG_DESTRUCTION_EFFECT_SHARDS:
		emit_particles (self->shards != NULL ? self->shards : self->dust, e,
		                (guint) (4.0 + 40.0 * CLAMP (e->intensity, 0.0, 1.0)));
		break;
	case LRG_DESTRUCTION_EFFECT_CRACK:
	case LRG_DESTRUCTION_EFFECT_SCORCH:
		add_decal (self, e);
		break;
	case LRG_DESTRUCTION_EFFECT_SOUND:
		play_sound (self, e);
		break;
	case LRG_DESTRUCTION_EFFECT_SHAKE:
		if (self->shake != NULL)
			lrg_screen_shake_add_trauma (self->shake,
			                             (gfloat) (CLAMP (e->intensity, 0.0, 1.0) * distance_gain (self, e->position)));
		break;
	default:
		break;
	}
}

/* ==========================================================================
 * From destruction signals to requests
 * ========================================================================== */

/* intensity_of:
 * 0.05 .. 1 on a log scale of the energy: 10 J is a tap, 1 MJ a wall
 * coming down. */
static gdouble
intensity_of (gdouble energy)
{
	gdouble v;

	if (!(energy > 0.0))
		return 0.05;
	v = log10 (1.0 + energy) / 6.0;
	return CLAMP (v, 0.05, 1.0);
}

/* fill_request:
 * A request of @kind at @pos / @normal with the material's colours. */
static void
fill_request (LrgDestructionEffect     *e,
              LrgDestructionEffectKind  kind,
              const gdouble            *pos,
              const gdouble            *normal,
              LrgDestructionMaterial   *material,
              gdouble                   intensity,
              gdouble                   size)
{
	memset (e, 0, sizeof (*e));
	e->kind = kind;
	memcpy (e->position, pos, sizeof (e->position));
	memcpy (e->normal, normal, sizeof (e->normal));
	e->intensity = intensity;
	e->size = size;
	if (material != NULL)
	{
		if (kind == LRG_DESTRUCTION_EFFECT_DUST)
			lrg_destruction_material_get_dust_color (material, e->color);
		else
			lrg_destruction_material_get_debris_color (material, e->color);
	}
	else
	{
		e->color[0] = 160;
		e->color[1] = 156;
		e->color[2] = 150;
		e->color[3] = 200;
	}
}

/* clamp_into:
 * @p moved into the box (an event centre outside a wall becomes a point on
 * its face). */
static void
clamp_into (const gdouble *p,
            const gdouble *bmin,
            const gdouble *bmax,
            gdouble       *out)
{
	guint i;

	for (i = 0; i < 3; i++)
		out[i] = CLAMP (p[i], bmin[i], bmax[i]);
}

static void
on_damaged (LrgDestructionWorld   *world,
            LrgDestructible       *destructible,
            const LrgDamageEvent  *event,
            const LrgDamageResult *result,
            gpointer               user_data)
{
	LrgDestructionEffects  *self = LRG_DESTRUCTION_EFFECTS (user_data);
	LrgDestructionMaterial *material = lrg_destructible_get_material (destructible);
	LrgDestructionEffect    e;
	gdouble                 pos[3];
	gdouble                 normal[3];
	gdouble                 intensity;
	gboolean                broke;
	LrgDestructionSound     family;

	/* where: the reported hit, or the event centre pulled onto the bounds */
	if (result->hit)
	{
		memcpy (pos, result->hit_point, sizeof (pos));
		memcpy (normal, result->hit_normal, sizeof (normal));
	}
	else
	{
		gdouble bmin[3];
		gdouble bmax[3];

		lrg_destructible_get_bounds (destructible, bmin, bmax);
		clamp_into (event->position, bmin, bmax, pos);
		normal[0] = -event->direction[0];
		normal[1] = -event->direction[1];
		normal[2] = -event->direction[2];
		if (normal[0] == 0.0 && normal[1] == 0.0 && normal[2] == 0.0)
			normal[1] = 1.0;
	}

	intensity = intensity_of (result->energy_absorbed > 0.0 ? result->energy_absorbed : event->energy);
	broke = result->pieces_broken > 0 || result->pieces_detached > 0 || result->volume_removed > 0.0;
	family = material != NULL ? lrg_destruction_material_get_sound (material) : LRG_DESTRUCTION_SOUND_STONE;

	if (broke)
	{
		gdouble size = 0.3 + 2.0 * cbrt (MAX (result->volume_removed, 0.0));

		fill_request (&e, LRG_DESTRUCTION_EFFECT_DUST, pos, normal, material, intensity, size);
		lrg_destruction_effects_request (self, &e);
		fill_request (&e, LRG_DESTRUCTION_EFFECT_SHARDS, pos, normal, material, intensity, size);
		lrg_destruction_effects_request (self, &e);
		if (family != LRG_DESTRUCTION_SOUND_NONE)
		{
			fill_request (&e, LRG_DESTRUCTION_EFFECT_SOUND, pos, normal, material, intensity, size);
			e.sound = lrg_destruction_sound_for (family, TRUE);
			lrg_destruction_effects_request (self, &e);
		}
		if (event->kind == LRG_DAMAGE_KIND_EXPLOSION && family != LRG_DESTRUCTION_SOUND_GLASS)
		{
			fill_request (&e, LRG_DESTRUCTION_EFFECT_SCORCH, pos, normal, material, intensity,
			              MAX (0.25, event->radius * 0.35));
			lrg_destruction_effects_request (self, &e);
		}
		return;
	}

	/* a hit that held: a knock, a little dust, maybe a crack */
	fill_request (&e, LRG_DESTRUCTION_EFFECT_DUST, pos, normal, material, intensity * 0.5, 0.2);
	lrg_destruction_effects_request (self, &e);
	if (family != LRG_DESTRUCTION_SOUND_NONE)
	{
		fill_request (&e, LRG_DESTRUCTION_EFFECT_SOUND, pos, normal, material, intensity, 0.2);
		e.sound = lrg_destruction_sound_for (family, FALSE);
		lrg_destruction_effects_request (self, &e);
	}
	if (material != NULL && lrg_destruction_material_get_leaves_cracks (material) &&
	    result->energy_absorbed > 0.0)
	{
		gdouble size = lrg_destruction_material_get_chunk_size (material) * (0.5 + intensity);

		fill_request (&e, LRG_DESTRUCTION_EFFECT_CRACK, pos, normal, material, intensity, size);
		lrg_destruction_effects_request (self, &e);
	}
}

static void
on_event_applied (LrgDestructionWorld  *world,
                  const LrgDamageEvent *event,
                  guint                 changed,
                  gpointer              user_data)
{
	LrgDestructionEffects *self = LRG_DESTRUCTION_EFFECTS (user_data);
	LrgDestructionEffect   e;
	gdouble                up[3] = { 0.0, 1.0, 0.0 };
	gdouble                intensity;

	/* a blast is felt and heard once, whatever it hit */
	if (event->kind != LRG_DAMAGE_KIND_EXPLOSION)
		return;
	intensity = intensity_of (event->energy);
	fill_request (&e, LRG_DESTRUCTION_EFFECT_SOUND, event->position, up, NULL, intensity, event->radius);
	e.sound = LRG_FOLEY_EXPLOSION;
	lrg_destruction_effects_request (self, &e);
	fill_request (&e, LRG_DESTRUCTION_EFFECT_SHAKE, event->position, up, NULL, intensity, event->radius);
	lrg_destruction_effects_request (self, &e);
	fill_request (&e, LRG_DESTRUCTION_EFFECT_DUST, event->position, up, NULL, intensity, event->radius * 0.5);
	e.color[0] = 120;
	e.color[1] = 112;
	e.color[2] = 104;
	e.color[3] = 180;
	lrg_destruction_effects_request (self, &e);
}

static void
on_state_changed (LrgDestructionWorld  *world,
                  LrgDestructible      *destructible,
                  LrgDestructibleState  old_state,
                  LrgDestructibleState  new_state,
                  gpointer              user_data)
{
	LrgDestructionEffects  *self = LRG_DESTRUCTION_EFFECTS (user_data);
	LrgDestructionMaterial *material;
	LrgDestructionEffect    e;
	gdouble                 bmin[3];
	gdouble                 bmax[3];
	gdouble                 base[3];
	gdouble                 up[3] = { 0.0, 1.0, 0.0 };
	gdouble                 extent;

	/* only a fall to destroyed is a collapse; restores are silent */
	if (new_state != LRG_DESTRUCTIBLE_STATE_DESTROYED || old_state == LRG_DESTRUCTIBLE_STATE_DESTROYED)
		return;
	material = lrg_destructible_get_material (destructible);
	lrg_destructible_get_bounds (destructible, bmin, bmax);
	base[0] = 0.5 * (bmin[0] + bmax[0]);
	base[1] = bmin[1];
	base[2] = 0.5 * (bmin[2] + bmax[2]);
	extent = MAX (bmax[0] - bmin[0], MAX (bmax[1] - bmin[1], bmax[2] - bmin[2]));

	fill_request (&e, LRG_DESTRUCTION_EFFECT_SOUND, base, up, material, CLAMP (extent / 10.0, 0.3, 1.0), extent);
	e.sound = LRG_FOLEY_COLLAPSE;
	lrg_destruction_effects_request (self, &e);
	fill_request (&e, LRG_DESTRUCTION_EFFECT_SHAKE, base, up, material, CLAMP (extent / 20.0, 0.1, 0.6), extent);
	lrg_destruction_effects_request (self, &e);
	fill_request (&e, LRG_DESTRUCTION_EFFECT_DUST, base, up, material, 1.0, extent * 0.5);
	lrg_destruction_effects_request (self, &e);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
release_sounds (LrgDestructionEffects *self)
{
	guint k;
	guint v;

	for (k = 0; k < N_FOLEY; k++)
		for (v = 0; v < SOUND_VARIANTS; v++)
			g_clear_object (&self->sounds[k][v]);
}

static void
lrg_destruction_effects_dispose (GObject *object)
{
	LrgDestructionEffects *self = LRG_DESTRUCTION_EFFECTS (object);

	lrg_destruction_effects_detach (self);
	g_clear_object (&self->dust);
	g_clear_object (&self->shards);
	g_clear_object (&self->shake);
	if (self->decals != NULL)
	{
		while (self->decals->len > 0)
			drop_oldest_decal (self);
	}
	g_clear_object (&self->decal_set);
	release_sounds (self);
	if (self->cache != NULL)
	{
		/* a running preload stops at its next clip and drops its own ref */
		g_atomic_int_set (&self->cache->cancelled, 1);
		g_clear_pointer (&self->cache, sound_cache_unref);
	}
	G_OBJECT_CLASS (lrg_destruction_effects_parent_class)->dispose (object);
}

static void
lrg_destruction_effects_finalize (GObject *object)
{
	LrgDestructionEffects *self = LRG_DESTRUCTION_EFFECTS (object);

	g_clear_pointer (&self->decals, g_ptr_array_unref);
	G_OBJECT_CLASS (lrg_destruction_effects_parent_class)->finalize (object);
}

static void
lrg_destruction_effects_get_property (GObject    *object,
                                      guint       prop_id,
                                      GValue     *value,
                                      GParamSpec *pspec)
{
	LrgDestructionEffects *self = LRG_DESTRUCTION_EFFECTS (object);

	switch (prop_id)
	{
	case PROP_SOUND_ENABLED: g_value_set_boolean (value, self->sound_enabled); break;
	case PROP_SOUND_VOLUME:  g_value_set_double (value, self->sound_volume); break;
	case PROP_RANGE:         g_value_set_double (value, self->range); break;
	case PROP_MAX_DECALS:    g_value_set_uint (value, self->max_decals); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destruction_effects_set_property (GObject      *object,
                                      guint         prop_id,
                                      const GValue *value,
                                      GParamSpec   *pspec)
{
	LrgDestructionEffects *self = LRG_DESTRUCTION_EFFECTS (object);

	switch (prop_id)
	{
	case PROP_SOUND_ENABLED: self->sound_enabled = g_value_get_boolean (value); break;
	case PROP_SOUND_VOLUME:  self->sound_volume = g_value_get_double (value); break;
	case PROP_RANGE:         self->range = g_value_get_double (value); break;
	case PROP_MAX_DECALS:
		self->max_decals = g_value_get_uint (value);
		while (self->decals->len > self->max_decals)
			drop_oldest_decal (self);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destruction_effects_class_init (LrgDestructionEffectsClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = lrg_destruction_effects_dispose;
	object_class->finalize = lrg_destruction_effects_finalize;
	object_class->get_property = lrg_destruction_effects_get_property;
	object_class->set_property = lrg_destruction_effects_set_property;

	/**
	 * LrgDestructionEffects:sound-enabled:
	 *
	 * Whether sound requests are played (they are always counted).
	 *
	 * Since: 0.16
	 */
	properties[PROP_SOUND_ENABLED] =
		g_param_spec_boolean ("sound-enabled", "Sound enabled", "Play sounds", TRUE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionEffects:sound-volume:
	 *
	 * Master volume of destruction sounds.
	 *
	 * Since: 0.16
	 */
	properties[PROP_SOUND_VOLUME] =
		g_param_spec_double ("sound-volume", "Sound volume", "0 .. 1", 0.0, 1.0, 1.0,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionEffects:range:
	 *
	 * Distance in m from the listener at which sounds and shake fade to
	 * nothing (0 = no falloff).
	 *
	 * Since: 0.16
	 */
	properties[PROP_RANGE] =
		g_param_spec_double ("range", "Range", "m", 0.0, G_MAXDOUBLE, 60.0,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructionEffects:max-decals:
	 *
	 * The most crack and scorch decals kept; the oldest go first.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MAX_DECALS] =
		g_param_spec_uint ("max-decals", "Max decals", "Decal cap", 0, 65536, 64,
		                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgDestructionEffects::effect:
	 * @self: the effects handler
	 * @effect: the request
	 *
	 * An effect was requested. The default handler (run last) performs
	 * it; connect to add your own, or stop the emission
	 * (g_signal_stop_emission_by_name()) to replace it.
	 *
	 * Since: 0.16
	 */
	signals[SIGNAL_EFFECT] =
		g_signal_new_class_handler ("effect", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		                            G_CALLBACK (real_effect), NULL, NULL, NULL,
		                            G_TYPE_NONE, 1,
		                            LRG_TYPE_DESTRUCTION_EFFECT | G_SIGNAL_TYPE_STATIC_SCOPE);
}

static void
lrg_destruction_effects_init (LrgDestructionEffects *self)
{
	self->sound_enabled = TRUE;
	self->sound_volume = 1.0;
	self->range = 60.0;
	self->max_decals = 64;
	self->decals = g_ptr_array_new_with_free_func (g_object_unref);
	self->cache = sound_cache_new ();
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgDestructionEffects *
lrg_destruction_effects_new (void)
{
	return g_object_new (LRG_TYPE_DESTRUCTION_EFFECTS, NULL);
}

void
lrg_destruction_effects_attach (LrgDestructionEffects *self,
                                LrgDestructionWorld   *world)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_EFFECTS (self));
	g_return_if_fail (LRG_IS_DESTRUCTION_WORLD (world));

	if (self->world == world)
		return;
	lrg_destruction_effects_detach (self);
	self->world = g_object_ref (world);
	self->damaged_handler = g_signal_connect (world, "damaged", G_CALLBACK (on_damaged), self);
	self->applied_handler = g_signal_connect (world, "event-applied", G_CALLBACK (on_event_applied), self);
	self->state_handler = g_signal_connect (world, "state-changed", G_CALLBACK (on_state_changed), self);
}

void
lrg_destruction_effects_detach (LrgDestructionEffects *self)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_EFFECTS (self));

	if (self->world == NULL)
		return;
	g_clear_signal_handler (&self->damaged_handler, self->world);
	g_clear_signal_handler (&self->applied_handler, self->world);
	g_clear_signal_handler (&self->state_handler, self->world);
	g_clear_object (&self->world);
}

LrgDestructionWorld *
lrg_destruction_effects_get_world (LrgDestructionEffects *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_EFFECTS (self), NULL);
	return self->world;
}

void
lrg_destruction_effects_set_dust_particles (LrgDestructionEffects *self,
                                            LrgParticleSystem     *particles)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_EFFECTS (self));
	g_return_if_fail (particles == NULL || LRG_IS_PARTICLE_SYSTEM (particles));
	g_set_object (&self->dust, particles);
}

void
lrg_destruction_effects_set_shard_particles (LrgDestructionEffects *self,
                                             LrgParticleSystem     *particles)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_EFFECTS (self));
	g_return_if_fail (particles == NULL || LRG_IS_PARTICLE_SYSTEM (particles));
	g_set_object (&self->shards, particles);
}

void
lrg_destruction_effects_set_screen_shake (LrgDestructionEffects *self,
                                          LrgScreenShake        *shake)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_EFFECTS (self));
	g_return_if_fail (shake == NULL || LRG_IS_SCREEN_SHAKE (shake));
	g_set_object (&self->shake, shake);
}

void
lrg_destruction_effects_set_decal_set (LrgDestructionEffects *self,
                                       LrgDecalSet           *decals)
{
	guint i;

	g_return_if_fail (LRG_IS_DESTRUCTION_EFFECTS (self));
	g_return_if_fail (decals == NULL || LRG_IS_DECAL_SET (decals));

	if (self->decal_set == decals)
		return;
	/* move the live decals from the old set to the new one */
	for (i = 0; i < self->decals->len; i++)
	{
		if (self->decal_set != NULL)
			lrg_decal_set_remove (self->decal_set, g_ptr_array_index (self->decals, i));
		if (decals != NULL)
			lrg_decal_set_add (decals, g_ptr_array_index (self->decals, i));
	}
	g_set_object (&self->decal_set, decals);
}

void
lrg_destruction_effects_preload_sounds (LrgDestructionEffects *self)
{
	GThread *thread;

	g_return_if_fail (LRG_IS_DESTRUCTION_EFFECTS (self));

	if (self->cache == NULL || lrg_destruction_effects_get_sounds_ready (self) ||
	    !g_atomic_int_compare_and_exchange (&self->cache->preloading, 0, 1))
		return;
	thread = g_thread_new ("lrg-destruction-sounds", preload_thread, sound_cache_ref (self->cache));
	g_thread_unref (thread);
}

gboolean
lrg_destruction_effects_get_sounds_ready (LrgDestructionEffects *self)
{
	gboolean ready = TRUE;
	guint    k;
	guint    v;

	g_return_val_if_fail (LRG_IS_DESTRUCTION_EFFECTS (self), FALSE);

	if (self->cache == NULL)
		return FALSE;   /* disposed */
	g_mutex_lock (&self->cache->lock);
	for (v = 0; v < SOUND_VARIANTS && ready; v++)
		for (k = LRG_FOLEY_IMPACT_STONE; k <= LRG_FOLEY_COLLAPSE && ready; k++)
			ready = self->cache->wav[k][v] != NULL;
	if (ready)
	{
		for (v = 0; v < SOUND_VARIANTS && ready; v++)
			ready = self->cache->wav[LRG_FOLEY_FOOTSTEP_DIRT][v] != NULL;
	}
	g_mutex_unlock (&self->cache->lock);
	return ready;
}

void
lrg_destruction_effects_set_listener (LrgDestructionEffects *self,
                                      const gdouble         *position)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_EFFECTS (self));

	if (position == NULL || !lrg_destruction_all_finite (position, 3))
	{
		self->has_listener = FALSE;
		return;
	}
	memcpy (self->listener, position, sizeof (self->listener));
	self->has_listener = TRUE;
}

void
lrg_destruction_effects_request (LrgDestructionEffects      *self,
                                 const LrgDestructionEffect *effect)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_EFFECTS (self));
	g_return_if_fail (effect != NULL);

	if ((guint) effect->kind >= N_KINDS)
		return;
	/* a request somewhere undefined (a destructible with empty or
	 * infinite bounds) is dropped; a non-finite strength counts as 0 */
	if (!lrg_destruction_all_finite (effect->position, 3))
		return;
	self->counts[effect->kind]++;
	if (!isfinite (effect->intensity) || !isfinite (effect->size) ||
	    !lrg_destruction_all_finite (effect->normal, 3))
	{
		LrgDestructionEffect clean = *effect;

		if (!isfinite (clean.intensity))
			clean.intensity = 0.0;
		if (!isfinite (clean.size))
			clean.size = 0.0;
		if (!lrg_destruction_all_finite (clean.normal, 3))
		{
			clean.normal[0] = clean.normal[2] = 0.0;
			clean.normal[1] = 1.0;
		}
		g_signal_emit (self, signals[SIGNAL_EFFECT], 0, &clean);
		return;
	}
	g_signal_emit (self, signals[SIGNAL_EFFECT], 0, effect);
}

guint
lrg_destruction_effects_get_count (LrgDestructionEffects    *self,
                                   LrgDestructionEffectKind  kind)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_EFFECTS (self), 0);

	if ((guint) kind >= N_KINDS)
		return 0;
	return self->counts[kind];
}

guint
lrg_destruction_effects_get_decal_count (LrgDestructionEffects *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_EFFECTS (self), 0);
	return self->decals->len;
}

LrgDecal *
lrg_destruction_effects_get_decal (LrgDestructionEffects *self,
                                   guint                  index)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_EFFECTS (self), NULL);

	if (index >= self->decals->len)
		return NULL;
	return g_ptr_array_index (self->decals, index);
}

void
lrg_destruction_effects_clear (LrgDestructionEffects *self)
{
	g_return_if_fail (LRG_IS_DESTRUCTION_EFFECTS (self));

	while (self->decals->len > 0)
		drop_oldest_decal (self);
	memset (self->counts, 0, sizeof (self->counts));
}
