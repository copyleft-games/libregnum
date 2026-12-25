/* lrg-make-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What joints and straps of a level share.
 */

#include "config.h"

#include <string.h>

#include "../air/lrg-air-sound-bus.h"
#include "../core/lrg-math3d.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-make-level-private.h"

guint
_lrg_make_body_of (LrgEntity3D *entity)
{
	LrgComponent         *rigid = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	g_autoptr(GPtrArray)  colliders = NULL;
	guint                 i;

	if (rigid != NULL)
		return lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (rigid));
	colliders = lrg_entity3d_get_components_of_type (entity, LRG_TYPE_COLLIDER_COMPONENT3D);
	for (i = 0; i < colliders->len; i++)
		if (!lrg_collider_component3d_get_trigger (g_ptr_array_index (colliders, i)))
			return lrg_collider_component3d_get_body_id (g_ptr_array_index (colliders, i));
	return LRG_PHYSICS_NO_BODY;
}

gboolean
_lrg_make_find_bodies (MakeBodies   *self,
                       LrgComponent *component,
                       const gchar  *guid)
{
	LrgEntity3D *entity = lrg_component_get_entity (component);

	self->near = self->far = LRG_DYNAMICS_WORLD_BODY;
	if (entity == NULL || self->world == NULL || self->physics == NULL)
		return FALSE;
	if (guid != NULL && *guid != '\0')
	{
		if (self->target == NULL)
		{
			self->target = lrg_world3d_find_by_guid (self->world, guid);
			if (self->target == NULL)
				return FALSE;
			g_object_add_weak_pointer (G_OBJECT (self->target), (gpointer *) &self->target);
		}
		self->far = _lrg_make_body_of (self->target);
		if (self->far == LRG_PHYSICS_NO_BODY)
			return FALSE;
	}
	self->near = _lrg_make_body_of (entity);
	return self->near != LRG_PHYSICS_NO_BODY && self->near != self->far;
}

void
_lrg_make_forget_target (MakeBodies *self)
{
	if (self->target != NULL)
		g_object_remove_weak_pointer (G_OBJECT (self->target), (gpointer *) &self->target);
	self->target = NULL;
}

void
_lrg_make_body_point (MakeBodies   *self,
                      guint         body,
                      const gfloat *local,
                      gdouble      *out)
{
	gfloat at[3] = { 0.0f, 0.0f, 0.0f };
	gfloat turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat turned[3];
	guint  k;

	if (body != LRG_DYNAMICS_WORLD_BODY)
	{
		lrg_dynamics_world_get_position (self->physics, body, at, NULL);
		lrg_dynamics_world_get_orientation (self->physics, body, turn, NULL);
	}
	lrg_math3d_quat_rotate_vector (turn, local, turned);
	for (k = 0; k < 3; k++)
		out[k] = (gdouble) at[k] + turned[k];
}

void
_lrg_make_to_body (MakeBodies   *self,
                   guint         body,
                   const gfloat *world,
                   gfloat       *out)
{
	gfloat at[3] = { 0.0f, 0.0f, 0.0f };
	gfloat turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat d[3];
	guint  k;

	if (body != LRG_DYNAMICS_WORLD_BODY)
	{
		lrg_dynamics_world_get_position (self->physics, body, at, NULL);
		lrg_dynamics_world_get_orientation (self->physics, body, turn, NULL);
	}
	for (k = 0; k < 3; k++)
	{
		d[k] = world[k] - at[k];
		turn[k] = -turn[k];
	}
	lrg_math3d_quat_rotate_vector (turn, d, out);
}

LrgAirPulse *
_lrg_make_louder (LrgAirPulse *sound,
                  gdouble      by)
{
	const gfloat      *samples;
	g_autofree gfloat *louder = NULL;
	gfloat             at[3];
	LrgAirPulse       *made;
	guint              n;
	guint              i;

	samples = lrg_air_pulse_get_samples (sound, &n);
	louder = g_new (gfloat, MAX (n, 1u));
	for (i = 0; i < n; i++)
		louder[i] = (gfloat) (by * samples[i]);
	lrg_air_pulse_get_position (sound, at);
	made = lrg_air_pulse_new (lrg_air_pulse_get_kind (sound), louder, n, at, lrg_air_pulse_get_time (sound));
	lrg_air_pulse_unref (sound);
	return made;
}

void
_lrg_make_emit (LrgWorld3D  *world,
                LrgAirPulse *sound)
{
	if (sound == NULL)
		return;
	if (world != NULL)
		lrg_air_sound_bus_emit (lrg_air_sound_bus_get (world), sound);
	lrg_air_pulse_unref (sound);
}

const gchar *
_lrg_make_save_id (LrgComponent  *component,
                   const gchar   *tag,
                   gchar        **kept)
{
	LrgEntity3D          *entity = lrg_component_get_entity (component);
	g_autoptr(GPtrArray)  same = NULL;
	guint                 index = 0;

	if (entity == NULL)
		return tag;
	/* there may be some of them on one entity */
	same = lrg_entity3d_get_components_of_type (entity, G_OBJECT_TYPE (component));
	g_ptr_array_find (same, component, &index);
	g_free (*kept);
	*kept = g_strdup_printf ("%s-%s-%u", tag, lrg_entity3d_ensure_guid (entity), index);
	return *kept;
}

gchar *
_lrg_make_to_text (LrgStateBuffer *buffer)
{
	gsize         size;
	const guint8 *data = lrg_state_buffer_get_data (buffer, &size);

	return g_base64_encode (data, size);
}

LrgStateBuffer *
_lrg_make_from_text (const gchar *text)
{
	gsize              size;
	g_autofree guchar *data = g_base64_decode (text, &size);

	return lrg_state_buffer_new_from_data (data, size);
}
