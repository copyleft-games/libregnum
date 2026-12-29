/* lrg-contact-sounds.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Contacts are collected while the physics reports them and made into sounds
 * afterwards, the strongest first.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-contact-sounds-private.h"
#include "lrg-air-surface-component-private.h"
#include "lrg-impact-private.h"
#include "../destruction/lrg-destruction-material.h"
#include "../destruction/lrg-destruction-world.h"
#include "../person/lrg-living-component.h"
#include "../physics/lrg-dynamics-private.h"
#include "../physics/lrg-living-body.h"
#include "../physics/lrg-ragdoll.h"
#include "../substance/lrg-failure-component.h"
#include "../substance/lrg-made-of.h"
#include "../substance/lrg-substance-bridge.h"

/* a body somebody said what it is */
typedef struct
{
	LrgImpact as;
	ImpactStuff stuff;
	gboolean  made;          /* @stuff is known */
	gfloat    v[3];          /* after the last step */
	gboolean  moving;        /* whether that is known */
	gboolean  heard;         /* the physics reported a contact since */
} Known;

typedef struct
{
	LrgImpact blow;
	ImpactStuff stuff[2];    /* of what hits and of what is hit */
	gboolean  made[2];
	gfloat    at[3];
	gdouble   time;
	gdouble   strength;
	gdouble   others;        /* strength of those that sound with it */
} Pending;

/* the last blow of a body */
typedef struct
{
	gdouble time;
	gdouble strength;
	guint64 flush;           /* the step it waits for, */
	guint   at;              /* and where in it */
} Last;

struct _LrgContactSounds
{
	GObject           parent_instance;
	LrgDynamicsWorld *dynamics;
	LrgAirSoundBus   *bus;
	LrgWorld3D       *world;         /* a weak pointer: it owns this one */
	gulong            contact_id;
	gulong            late_id;
	GHashTable       *bodies;        /* id -> Known */
	GHashTable       *last;          /* id of the lighter body -> Last */
	GArray           *pending;
	gdouble           time;
	gdouble           min_speed;
	guint             max_per_step;
	guint64           count;
	guint64           flushes;
};

G_DEFINE_FINAL_TYPE (LrgContactSounds, lrg_contact_sounds, G_TYPE_OBJECT)

/* the same two bodies are not heard again within this many seconds */
#define PAUSE (0.02)
/* but for one this much stronger */
#define HARDER (4.0)
/* contacts kept for one step: more only if nobody flushes */
#define MAX_PENDING (4096)
/* samples made in one step before the rest joins what sounds already: some
 * 1.5 ms of ringing panes */
#define MAX_SAMPLES (250000u)

static gdouble
now (LrgContactSounds *self)
{
	return self->world != NULL ? lrg_world3d_get_fixed_time (self->world) : self->time;
}

gboolean
_lrg_air_surface_is_said (LrgEntity3D *entity)
{
	for (; entity != NULL; entity = lrg_entity3d_get_parent (entity))
	{
		LrgComponent             *surface = lrg_entity3d_get_component (entity, LRG_TYPE_AIR_SURFACE_COMPONENT);
		g_autoptr(LrgAirMaterial) said = surface != NULL ? lrg_air_surface_component_ref_material (LRG_AIR_SURFACE_COMPONENT (surface)) : NULL;

		if (said != NULL && !_lrg_air_surface_component_is_made (LRG_AIR_SURFACE_COMPONENT (surface)))
			return TRUE;
	}
	return FALSE;
}

LrgImpactMaterial
_lrg_air_body_material (LrgWorld3D *world,
                        guint       body)
{
	LrgEntity3D *entity = lrg_world3d_find_body_entity (world, body);
	LrgEntity3D *up;
	g_autoptr(LrgMadeOf) made = entity != NULL ? lrg_made_of_find_for (entity, "impacts") : NULL;

	for (up = entity; up != NULL; up = lrg_entity3d_get_parent (up))
	{
		LrgComponent *surface = lrg_entity3d_get_component (up, LRG_TYPE_AIR_SURFACE_COMPONENT);

		if (surface != NULL)
		{
			g_autoptr(LrgAirMaterial) m = lrg_air_surface_component_ref_material (LRG_AIR_SURFACE_COMPONENT (surface));

			if (m != NULL && (made == NULL || !_lrg_air_surface_component_is_made (LRG_AIR_SURFACE_COMPONENT (surface))))
				return lrg_impact_material_from_name (lrg_air_material_get_name (m));
		}
	}
	if (made != NULL)
		return lrg_substance_get_impact_material (lrg_made_of_get_outside (made));
	/* a thing that breaks by what it is made of sounds like that when it is hit, also where
	 * the air knows it by other means than the surface that breaking gives it */
	{
		LrgComponent *panel = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_FAILURE_COMPONENT) : NULL;

		/* one whose choices are all off is as if it were not there */
		if (panel != NULL && lrg_failure_component_get_sheet (LRG_FAILURE_COMPONENT (panel)) != NULL)
			made = lrg_made_of_find_for (entity, "breaking");
	}
	if (made != NULL)
		return lrg_impact_material_from_name (lrg_substance_get_name (lrg_made_of_get_main (made)));
	if (lrg_world3d_has_destruction (world))
	{
		LrgDestructible *owner = lrg_destruction_world_get_body_owner (lrg_world3d_get_destruction (world), body);

		if (owner != NULL && lrg_destructible_get_material (owner) != NULL)
			return lrg_impact_material_from_name (lrg_destruction_material_get_name (lrg_destructible_get_material (owner)));
	}
	return lrg_impact_material_from_name (entity != NULL ? lrg_entity3d_get_name (entity) : NULL);
}

/* 0 when it cannot move */
static gdouble
mass_of (LrgContactSounds *self,
         guint             id)
{
	LrgDynamicsBodyKind kind = LRG_DYNAMICS_BODY_STATIC;
	gdouble             mass;

	if (!lrg_dynamics_world_get_body_kind (self->dynamics, id, &kind, NULL) || kind != LRG_DYNAMICS_BODY_DYNAMIC)
		return 0.0;
	mass = lrg_dynamics_world_get_mass (self->dynamics, id);
	return mass > 0.0 && isfinite (mass) ? mass : 0.0;
}

/* what a body is: shape, material, sizes; mass 0 when it cannot move */
static void
find_out (LrgContactSounds *self,
          guint             id,
          LrgImpact        *out)
{
	const Known         *known = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (id));
	LrgImpactMaterial    material = LRG_IMPACT_MATERIAL_CONCRETE;
	gdouble              mass = mass_of (self, id);
	gfloat               low[3];
	gfloat               high[3];

	if (known == NULL && self->world != NULL)
		material = _lrg_air_body_material (self->world, id);

	lrg_impact_init (out, LRG_IMPACT_BODY_BLOCK, material, LRG_IMPACT_MATERIAL_CONCRETE);
	out->mass = mass;
	if (known != NULL)
	{
		*out = known->as;
		out->mass = mass;
	}
	else if (mass > 0.0)
	{
		/* its own box, however it lies: a crate on its corner is no larger */
		LrgPhysicsShape *shape = lrg_dynamics_world_get_shape (self->dynamics, id);
		gdouble          volume = 0.0;
		gdouble          a;
		gdouble          b;
		gdouble          c;
		gdouble          thin;
		gdouble          large;

		if (shape != NULL)
		{
			lrg_physics_shape_get_local_bounds (shape, low, high);
			volume = lrg_physics_shape_get_volume (shape);
		}
		else if (!lrg_dynamics_world_get_body_aabb (self->dynamics, id, low, high, NULL))
			return;
		a = high[0] - low[0];
		b = high[1] - low[1];
		c = high[2] - low[2];
		thin = MIN (MIN (a, b), c);
		large = MAX (MAX (a, b), c);
		if (!(volume > 0.0))
			volume = a * b * c;
		if (!isfinite (volume))
			return;
		out->size = MAX (cbrt (volume), 1e-3);
		if (thin < 0.35 * large && (material == LRG_IMPACT_MATERIAL_GLASS || material == LRG_IMPACT_MATERIAL_TILE ||
		                            material == LRG_IMPACT_MATERIAL_METAL))
		{
			out->body = LRG_IMPACT_BODY_SHARD;
			out->size = MAX (sqrt (a * b * c / MAX (thin, 1e-4)), 1e-3);
			out->wall = MAX (thin, 1e-3);
		}
		else
			out->wall = _lrg_impact_find_wall (material, mass, out->size);
	}
}

/* Whether a blow of body @id is one to hear.  In a rattle only what is
 * stronger than what was heard counts. */
static gboolean
is_news (LrgContactSounds *self,
         guint             id,
         gdouble           strength,
         gdouble           time)
{
	const Last *last = g_hash_table_lookup (self->last, GUINT_TO_POINTER (id));

	/* the clock may have been set back: a level begun anew */
	if (last == NULL || !(fabs (time - last->time) < PAUSE))
		return TRUE;
	/* not out yet: the stronger one is taken in its place */
	if (last->flush == self->flushes)
		return strength > last->strength;
	return strength > HARDER * last->strength;
}

static void
find_stuff (LrgContactSounds *self,
            guint             id,
            ImpactStuff      *out,
            gboolean         *made)
{
	const Known *known = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (id));

	*made = known != NULL && known->made;
	if (*made)
		*out = known->stuff;
	else
		memset (out, 0, sizeof *out);
}

/* One blow of @a against @b, bodies @id and @other.  @b's mass is 0 when it cannot move. */
static void
add_blow (LrgContactSounds *self,
          guint             id,
          guint             other,
          const LrgImpact  *a,
          const LrgImpact  *b,
          const gfloat     *at,
          gdouble           speed,
          gdouble           time)
{
	Pending  p;
	Last    *last = g_hash_table_lookup (self->last, GUINT_TO_POINTER (id));
	gboolean instead = last != NULL && last->flush == self->flushes && fabs (time - last->time) < PAUSE;

	p.blow = *a;
	p.blow.surface = b->material;
	/* two bodies in flight share the blow */
	if (b->mass > 0.0)
		p.blow.mass = a->mass * b->mass / (a->mass + b->mass);
	p.blow.speed = speed;
	p.blow.seed = ++self->count;
	memcpy (p.at, at, sizeof p.at);
	p.time = time;
	p.strength = p.blow.mass * speed * speed;
	p.others = 0.0;
	/* before @b was looked up it was as good as anything */
	find_stuff (self, id, &p.stuff[0], &p.made[0]);
	find_stuff (self, other, &p.stuff[1], &p.made[1]);
	if (!(p.strength > 0.0) || !isfinite (p.strength) || !isfinite (time) || !isfinite (at[0] + at[1] + at[2]))
		return;
	if (last == NULL)
	{
		last = g_new0 (Last, 1);
		g_hash_table_insert (self->last, GUINT_TO_POINTER (id), last);
	}
	if (!instead)
	{
		if (self->pending->len >= MAX_PENDING)
			return;
		last->at = self->pending->len;
		g_array_append_val (self->pending, p);
	}
	else
		g_array_index (self->pending, Pending, last->at) = p;
	last->time = time;
	last->strength = p.strength;
	last->flush = self->flushes;
}

/* Both are parts of one person who is worked out by the part `living`: an arm that falls on
 * its own side is flesh and cloth on flesh and cloth, and not two sticks. */
static gboolean
is_one_person (LrgContactSounds *self,
               guint             a,
               guint             b)
{
	g_autoptr(GPtrArray) people = NULL;
	guint                i, k, n;

	/* mostly there is nobody; what has an entity of its own is a thing */
	if (self->world == NULL)
		return FALSE;
	people = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_LIVING_COMPONENT);
	if (people->len == 0 || lrg_world3d_find_body_entity (self->world, a) != NULL || lrg_world3d_find_body_entity (self->world, b) != NULL)
		return FALSE;
	for (i = 0; i < people->len; i++)
	{
		LrgLivingBody *body = lrg_living_component_get_body (g_ptr_array_index (people, i));
		LrgRagdoll    *ragdoll = body != NULL ? lrg_living_body_get_ragdoll (body) : NULL;
		guint          both = 0;

		n = ragdoll != NULL ? lrg_ragdoll_get_part_count (ragdoll) : 0;
		for (k = 0; k < n; k++)
			both |= (lrg_ragdoll_get_body (ragdoll, k) == a ? 1u : 0u) | (lrg_ragdoll_get_body (ragdoll, k) == b ? 2u : 0u);
		if (both != 0)
			return both == 3u;
	}
	return FALSE;
}

static void
on_contact (LrgDynamicsWorld         *dynamics,
            const LrgDynamicsContact *contact,
            LrgContactSounds         *self)
{
	LrgImpact a;
	LrgImpact b;
	Known    *known;
	gdouble   into;
	gdouble   time;
	gdouble   step = self->world != NULL ? lrg_world3d_get_fixed_step (self->world) : 1.0 / 60.0;
	gdouble   mass_a;
	gdouble   mass_b;
	gboolean  first;
	guint     id;
	gfloat    braked = lrg_dyn_world_get_approach_speed (dynamics, contact->body_a, contact->body_b);
	gfloat    speed = MAX (contact->relative_speed, braked);

	if (!(speed > self->min_speed))
		return;
	mass_a = mass_of (self, contact->body_a);
	mass_b = mass_of (self, contact->body_b);
	if (mass_a <= 0.0 && mass_b <= 0.0)
		return;
	/* how deep it is says how long ago in the step they met */
	into = braked > contact->relative_speed ? step : CLAMP (contact->depth / speed, 0.0, step);
	time = now (self) + step - into;
	if ((known = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (contact->body_a))) != NULL)
		known->heard = TRUE;
	if ((known = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (contact->body_b))) != NULL)
		known->heard = TRUE;
	first = mass_b <= 0.0 || (mass_a > 0.0 && mass_a <= mass_b);
	id = first ? contact->body_a : contact->body_b;
	/* before what they are is looked up: piles touch thousands of times */
	if (!is_news (self, id, (mass_a > 0.0 && mass_b > 0.0 ? mass_a * mass_b / (mass_a + mass_b) : MAX (mass_a, mass_b)) *
	              speed * speed, time))
		return;
	if (mass_a > 0.0 && mass_b > 0.0 && is_one_person (self, contact->body_a, contact->body_b))
		return;
	find_out (self, contact->body_a, &a);
	find_out (self, contact->body_b, &b);
	if (first)
		add_blow (self, id, contact->body_b, &a, &b, contact->point, speed, time);
	else
		add_blow (self, id, contact->body_a, &b, &a, contact->point, speed, time);
}

/* Fast small bodies swept through a step (CCD) turn round before they touch,
 * and the physics reports no new contact.  Those somebody named are looked
 * after: a sudden change of velocity is a blow from where it points. */
static void
look_for_turns (LrgContactSounds *self)
{
	GHashTableIter iter;
	gpointer       key;
	gpointer       value;
	gdouble        time = now (self);

	g_hash_table_iter_init (&iter, self->bodies);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		Known     *known = value;
		guint      id = GPOINTER_TO_UINT (key);
		gfloat     v[3];
		gfloat     at[3];
		gfloat     n[3];
		gfloat     towards[3];
		gfloat     change = 0.0f;
		gdouble    speed = 0.0;
		gdouble    reach;
		LrgRayHit  hit;
		LrgImpact  a;
		LrgImpact  b;
		gboolean   heard = known->heard;
		gboolean   moving = known->moving;
		gfloat     before[3];
		guint      k;
		LrgDynamicsBodyKind kind;

		known->heard = FALSE;
		/* a body that is gone; its number may come back as something else */
		if (!lrg_dynamics_world_get_body_kind (self->dynamics, id, &kind, NULL))
		{
			g_hash_table_iter_remove (&iter);
			continue;
		}
		if (!lrg_dynamics_world_get_linear_velocity (self->dynamics, id, v, NULL))
			continue;
		memcpy (before, known->v, sizeof before);
		memcpy (known->v, v, sizeof v);
		known->moving = TRUE;
		if (heard || !moving)
			continue;
		for (k = 0; k < 3; k++)
		{
			n[k] = v[k] - before[k];
			change += n[k] * n[k];
		}
		change = sqrtf (change);
		/* a third of a metre a second is what gravity does in two steps */
		if (!(change >= 0.35f + (gfloat) self->min_speed) || !isfinite (change))
			continue;
		reach = 0.05 + 2.0 * MAX (known->as.size, known->as.length);
		for (k = 0; k < 3; k++)
		{
			n[k] /= change;
			speed -= before[k] * n[k];
			towards[k] = -n[k];
		}
		if (speed < self->min_speed || !lrg_dynamics_world_get_position (self->dynamics, id, at, NULL) ||
		    !lrg_dynamics_world_raycast (self->dynamics, at, towards, (gfloat) (reach + speed / 60.0), G_MAXUINT32, id, &hit))
			continue;
		find_out (self, id, &a);
		find_out (self, hit.body, &b);
		if (!is_news (self, id, (b.mass > 0.0 ? a.mass * b.mass / (a.mass + b.mass) : a.mass) * speed * speed, time))
			continue;
		add_blow (self, id, hit.body, &a, &b, hit.point, speed, time);
	}
}

static gint
strongest_first (gconstpointer a,
                 gconstpointer b)
{
	gdouble x = ((const Pending *) a)->strength;
	gdouble y = ((const Pending *) b)->strength;

	return x > y ? -1 : x < y;
}

/* Gives those from @n on to the first @n, each to the nearest of the same
 * two materials, else to the nearest: as many blows at once have the sum of
 * their energies, nothing is missing. */
static void
join (GArray *blows,
      guint   n)
{
	guint i;

	for (i = n; i < blows->len; i++)
	{
		const Pending *p = &g_array_index (blows, Pending, i);
		Pending       *to = NULL;
		gdouble        best = G_MAXDOUBLE;
		guint          k;

		for (k = 0; k < n; k++)
		{
			Pending *q = &g_array_index (blows, Pending, k);
			gdouble  x = (gdouble) q->at[0] - p->at[0];
			gdouble  y = (gdouble) q->at[1] - p->at[1];
			gdouble  z = (gdouble) q->at[2] - p->at[2];
			gdouble  away = x * x + y * y + z * z;

			if (q->blow.surface != p->blow.surface || q->blow.material != p->blow.material)
				away += 1e12;
			if (away < best)
			{
				best = away;
				to = q;
			}
		}
		if (to != NULL)
			to->others += p->strength;
	}
}

guint
lrg_contact_sounds_flush (LrgContactSounds *self)
{
	g_autoptr(GArray)         blows = NULL;
	g_autoptr(LrgAirSoundBus) bus = NULL;
	guint                     n;
	guint                     i;
	guint                     k;
	guint                     work = 0;

	g_return_val_if_fail (LRG_IS_CONTACT_SOUNDS (self), 0);

	look_for_turns (self);
	/* whoever hears of them may do what makes others, or end this */
	blows = self->pending;
	self->pending = g_array_new (FALSE, FALSE, sizeof (Pending));
	self->flushes++;
	/* bodies come and go */
	if (g_hash_table_size (self->last) > MAX_PENDING)
		g_hash_table_remove_all (self->last);
	bus = g_object_ref (self->bus);

	g_array_sort (blows, strongest_first);
	for (n = 0; n < MIN (blows->len, self->max_per_step); n++)
	{
		const Pending *p = &g_array_index (blows, Pending, n);

		work += p->made[0] || p->made[1] ? _lrg_impact_count_samples_of (&p->blow, p->made[0] ? &p->stuff[0] : NULL, p->made[1] ? &p->stuff[1] : NULL)
		                                 : _lrg_impact_count_samples (&p->blow);
		if (n > 0 && work > MAX_SAMPLES)
			break;
	}
	join (blows, n);
	for (i = 0; i < n; i++)
	{
		const Pending         *p = &g_array_index (blows, Pending, i);
		guint                  n_samples;
		g_autofree gfloat     *samples = p->made[0] || p->made[1]
		                                     ? _lrg_impact_synthesize_of (&p->blow, p->made[0] ? &p->stuff[0] : NULL, p->made[1] ? &p->stuff[1] : NULL, &n_samples)
		                                     : lrg_impact_synthesize (&p->blow, &n_samples);
		g_autoptr(LrgAirPulse) sound = NULL;

		if (samples == NULL)
			continue;
		if (p->others > 0.0)
		{
			const gfloat gain = (gfloat) sqrt (1.0 + p->others / p->strength);

			for (k = 0; k < n_samples; k++)
				samples[k] *= gain;
		}
		sound = lrg_air_pulse_new (LRG_AIR_PULSE_CONTACT, samples, n_samples, p->at,
		                           p->time - (gdouble) LRG_AIR_PULSE_LEAD / LRG_AIR_PULSE_RATE);
		if (sound != NULL)
			lrg_air_sound_bus_emit (bus, sound);
	}
	return n;
}

static void
on_late (LrgWorld3D       *world,
         gfloat            delta,
         LrgContactSounds *self)
{
	g_object_ref (self);
	(void) lrg_contact_sounds_flush (self);
	g_object_unref (self);
}

static void
lrg_contact_sounds_dispose (GObject *object)
{
	LrgContactSounds *self = LRG_CONTACT_SOUNDS (object);

	if (self->dynamics != NULL)
		g_clear_signal_handler (&self->contact_id, self->dynamics);
	g_clear_object (&self->dynamics);
	g_clear_object (&self->bus);
	g_clear_weak_pointer (&self->world);
	G_OBJECT_CLASS (lrg_contact_sounds_parent_class)->dispose (object);
}

static void
lrg_contact_sounds_finalize (GObject *object)
{
	LrgContactSounds *self = LRG_CONTACT_SOUNDS (object);

	g_hash_table_unref (self->bodies);
	g_hash_table_unref (self->last);
	g_array_unref (self->pending);
	G_OBJECT_CLASS (lrg_contact_sounds_parent_class)->finalize (object);
}

static void
lrg_contact_sounds_class_init (LrgContactSoundsClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_contact_sounds_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_contact_sounds_finalize;
}

static void
lrg_contact_sounds_init (LrgContactSounds *self)
{
	self->bodies = g_hash_table_new_full (NULL, NULL, NULL, g_free);
	self->last = g_hash_table_new_full (NULL, NULL, NULL, g_free);
	self->pending = g_array_new (FALSE, FALSE, sizeof (Pending));
	self->min_speed = 0.25;
	self->max_per_step = 8;
}

LrgContactSounds *
lrg_contact_sounds_new (LrgDynamicsWorld *dynamics,
                        LrgAirSoundBus   *bus)
{
	LrgContactSounds *self;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (dynamics) && LRG_IS_AIR_SOUND_BUS (bus), NULL);

	self = g_object_new (LRG_TYPE_CONTACT_SOUNDS, NULL);
	self->dynamics = g_object_ref (dynamics);
	self->bus = g_object_ref (bus);
	self->contact_id = g_signal_connect (dynamics, "contact-added", G_CALLBACK (on_contact), self);
	return self;
}

LrgContactSounds *
lrg_contact_sounds_get (LrgWorld3D *world)
{
	LrgContactSounds *self;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);

	self = g_object_get_data (G_OBJECT (world), "lrg-contact-sounds");
	if (self == NULL)
	{
		self = lrg_contact_sounds_new (lrg_world3d_ensure_physics (world), lrg_air_sound_bus_get (world));
		g_set_weak_pointer (&self->world, world);
		/* goes with the world, and its handler with it */
		self->late_id = g_signal_connect_object (world, "late-updated", G_CALLBACK (on_late), self, 0);
		g_object_set_data_full (G_OBJECT (world), "lrg-contact-sounds", self, g_object_unref);
	}
	return self;
}

void
lrg_contact_sounds_set_body (LrgContactSounds *self,
                             guint             body_id,
                             const LrgImpact  *as)
{
	g_return_if_fail (LRG_IS_CONTACT_SOUNDS (self));

	if (as == NULL)
		g_hash_table_remove (self->bodies, GUINT_TO_POINTER (body_id));
	else
	{
		Known *known = g_new0 (Known, 1);

		known->as = *as;
		g_hash_table_insert (self->bodies, GUINT_TO_POINTER (body_id), known);
	}
}

void
_lrg_contact_sounds_set_stuff (LrgContactSounds  *self,
                               guint              body_id,
                               const LrgImpact   *as,
                               const ImpactStuff *stuff)
{
	Known *known;

	lrg_contact_sounds_set_body (self, body_id, as);
	known = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (body_id));
	if (known == NULL)
		return;
	known->stuff = *stuff;
	known->made = TRUE;
}

void
lrg_contact_sounds_set_time (LrgContactSounds *self,
                             gdouble           time)
{
	g_return_if_fail (LRG_IS_CONTACT_SOUNDS (self));
	self->time = time;
}

void
lrg_contact_sounds_set_limits (LrgContactSounds *self,
                               gdouble           min_speed,
                               guint             max_per_step)
{
	g_return_if_fail (LRG_IS_CONTACT_SOUNDS (self));
	self->min_speed = MAX (min_speed, 0.0);
	self->max_per_step = max_per_step;
}

/* ==========================================================================
 * The component
 * ========================================================================== */

struct _LrgAirContactsComponent
{
	LrgComponent parent_instance;
};

G_DEFINE_FINAL_TYPE (LrgAirContactsComponent, lrg_air_contacts_component, LRG_TYPE_COMPONENT)

static void
lrg_air_contacts_component_world_entered (LrgComponent *component,
                                          LrgWorld3D   *world)
{
	(void) lrg_contact_sounds_get (world);
}

static void
lrg_air_contacts_component_class_init (LrgAirContactsComponentClass *klass)
{
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_air_contacts_component_world_entered;
}

static void
lrg_air_contacts_component_init (LrgAirContactsComponent *self)
{
}

LrgAirContactsComponent *
lrg_air_contacts_component_new (void)
{
	return g_object_new (LRG_TYPE_AIR_CONTACTS_COMPONENT, NULL);
}
