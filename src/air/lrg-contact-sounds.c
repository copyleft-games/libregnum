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

#include "lrg-contact-sounds.h"
#include "lrg-air-surface-component.h"
#include "../destruction/lrg-destruction-material.h"
#include "../destruction/lrg-destruction-world.h"

/* a body somebody said what it is */
typedef struct
{
	LrgImpact as;
	gfloat    v[3];          /* after the last step */
	gboolean  moving;        /* whether that is known */
	gboolean  heard;         /* the physics reported a contact since */
} Known;

typedef struct
{
	LrgImpact blow;
	gfloat    at[3];
	gdouble   time;
	gdouble   strength;
} Pending;

struct _LrgContactSounds
{
	GObject           parent_instance;
	LrgDynamicsWorld *dynamics;
	LrgAirSoundBus   *bus;
	LrgWorld3D       *world;         /* not owned: it owns this one */
	gulong            contact_id;
	gulong            late_id;
	GHashTable       *bodies;        /* id -> Known */
	GHashTable       *last;          /* id of the lighter body -> gdouble */
	GArray           *pending;
	gdouble           time;
	gdouble           min_speed;
	guint             max_per_step;
	guint64           count;
};

G_DEFINE_FINAL_TYPE (LrgContactSounds, lrg_contact_sounds, G_TYPE_OBJECT)

/* the same two bodies are not heard again within this many seconds */
#define PAUSE (0.02)

static gdouble
now (LrgContactSounds *self)
{
	return self->world != NULL ? lrg_world3d_get_fixed_time (self->world) : self->time;
}

/* what a body is: shape, material, sizes; mass 0 when it cannot move */
static void
find_out (LrgContactSounds *self,
          guint             id,
          LrgImpact        *out)
{
	const Known         *known = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (id));
	LrgImpactMaterial    material = LRG_IMPACT_MATERIAL_CONCRETE;
	LrgDynamicsBodyKind  kind = LRG_DYNAMICS_BODY_STATIC;
	gboolean             found = FALSE;
	gfloat               low[3];
	gfloat               high[3];

	if (known == NULL && self->world != NULL)
	{
		LrgEntity3D *entity = lrg_world3d_find_body_entity (self->world, id);
		LrgEntity3D *up;

		for (up = entity; up != NULL && !found; up = lrg_entity3d_get_parent (up))
		{
			LrgComponent *surface = lrg_entity3d_get_component (up, LRG_TYPE_AIR_SURFACE_COMPONENT);

			if (surface != NULL)
			{
				g_autoptr(LrgAirMaterial) m = lrg_air_surface_component_ref_material (LRG_AIR_SURFACE_COMPONENT (surface));

				if (m != NULL)
				{
					material = lrg_impact_material_from_name (lrg_air_material_get_name (m));
					found = TRUE;
				}
			}
		}
		if (!found && lrg_world3d_has_destruction (self->world))
		{
			LrgDestructible *owner = lrg_destruction_world_get_body_owner (lrg_world3d_get_destruction (self->world), id);

			if (owner != NULL && lrg_destructible_get_material (owner) != NULL)
			{
				material = lrg_impact_material_from_name (lrg_destruction_material_get_name (lrg_destructible_get_material (owner)));
				found = TRUE;
			}
		}
		if (!found && entity != NULL)
			material = lrg_impact_material_from_name (lrg_entity3d_get_name (entity));
	}

	lrg_impact_init (out, LRG_IMPACT_BODY_BLOCK, material, LRG_IMPACT_MATERIAL_CONCRETE);
	(void) lrg_dynamics_world_get_body_kind (self->dynamics, id, &kind, NULL);
	out->mass = kind == LRG_DYNAMICS_BODY_DYNAMIC ? lrg_dynamics_world_get_mass (self->dynamics, id) : 0.0;
	if (known != NULL)
	{
		gdouble mass = out->mass;

		*out = known->as;
		out->mass = mass;
	}
	else if (kind == LRG_DYNAMICS_BODY_DYNAMIC && lrg_dynamics_world_get_body_aabb (self->dynamics, id, low, high, NULL))
	{
		gdouble a = high[0] - low[0];
		gdouble b = high[1] - low[1];
		gdouble c = high[2] - low[2];
		gdouble thin = MIN (MIN (a, b), c);
		gdouble large = MAX (MAX (a, b), c);

		out->size = MAX (cbrt (a * b * c), 1e-3);
		if (thin < 0.35 * large && (material == LRG_IMPACT_MATERIAL_GLASS || material == LRG_IMPACT_MATERIAL_TILE ||
		                            material == LRG_IMPACT_MATERIAL_METAL))
		{
			out->body = LRG_IMPACT_BODY_SHARD;
			out->size = MAX (sqrt (a * b * c / MAX (thin, 1e-4)), 1e-3);
			out->wall = MAX (thin, 1e-3);
		}
	}
}

/* One blow of @a against @b.  @b's mass is 0 when it cannot move. */
static void
add_blow (LrgContactSounds *self,
          guint             id,
          const LrgImpact  *a,
          const LrgImpact  *b,
          const gfloat     *at,
          gdouble           speed,
          gdouble           time)
{
	Pending  p;
	gdouble *last = g_hash_table_lookup (self->last, GUINT_TO_POINTER (id));

	if (last != NULL && time - *last < PAUSE)
		return;
	if (last == NULL)
	{
		last = g_new (gdouble, 1);
		g_hash_table_insert (self->last, GUINT_TO_POINTER (id), last);
	}
	*last = time;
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
	g_array_append_val (self->pending, p);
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

	if (!(contact->relative_speed > self->min_speed))
		return;
	find_out (self, contact->body_a, &a);
	find_out (self, contact->body_b, &b);
	if (a.mass <= 0.0 && b.mass <= 0.0)
		return;
	/* how deep it is says how long ago in the step they met */
	into = CLAMP (contact->depth / contact->relative_speed, 0.0, step);
	time = now (self) + step - into;
	if ((known = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (contact->body_a))) != NULL)
		known->heard = TRUE;
	if ((known = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (contact->body_b))) != NULL)
		known->heard = TRUE;
	if (b.mass <= 0.0 || (a.mass > 0.0 && a.mass <= b.mass))
		add_blow (self, contact->body_a, &a, &b, contact->point, contact->relative_speed, time);
	else
		add_blow (self, contact->body_b, &b, &a, contact->point, contact->relative_speed, time);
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
		if (change < 0.35f + (gfloat) self->min_speed)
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
		add_blow (self, id, &a, &b, hit.point, speed, time);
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

guint
lrg_contact_sounds_flush (LrgContactSounds *self)
{
	guint n;
	guint i;

	g_return_val_if_fail (LRG_IS_CONTACT_SOUNDS (self), 0);

	look_for_turns (self);
	g_array_sort (self->pending, strongest_first);
	n = MIN (self->pending->len, self->max_per_step);
	for (i = 0; i < n; i++)
	{
		const Pending         *p = &g_array_index (self->pending, Pending, i);
		guint                  n_samples;
		g_autofree gfloat     *samples = lrg_impact_synthesize (&p->blow, &n_samples);
		g_autoptr(LrgAirPulse) sound = NULL;

		if (samples == NULL)
			continue;
		sound = lrg_air_pulse_new (LRG_AIR_PULSE_CONTACT, samples, n_samples, p->at,
		                           p->time - (gdouble) LRG_AIR_PULSE_LEAD / LRG_AIR_PULSE_RATE);
		lrg_air_sound_bus_emit (self->bus, sound);
	}
	g_array_set_size (self->pending, 0);
	/* bodies come and go */
	if (g_hash_table_size (self->last) > 4096)
		g_hash_table_remove_all (self->last);
	return n;
}

static void
on_late (LrgWorld3D       *world,
         gfloat            delta,
         LrgContactSounds *self)
{
	(void) lrg_contact_sounds_flush (self);
}

static void
lrg_contact_sounds_dispose (GObject *object)
{
	LrgContactSounds *self = LRG_CONTACT_SOUNDS (object);

	if (self->dynamics != NULL)
		g_clear_signal_handler (&self->contact_id, self->dynamics);
	g_clear_object (&self->dynamics);
	g_clear_object (&self->bus);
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
		self->world = world;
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
