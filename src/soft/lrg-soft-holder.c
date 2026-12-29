/* lrg-soft-holder.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What cushion3d and inflatable3d share.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-math3d.h"
#include "../lrg-log.h"
#include "../save/lrg-save-context.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "../substance/lrg-substance-parts.h"
#include "lrg-soft-holder-private.h"
#include "lrg-soft-private.h"

#define HELD_BY 0u

static gboolean
is_held (SoftHolder *self)
{
	return g_strcmp0 (self->held, "bottom") == 0 || g_strcmp0 (self->held, "all") == 0;
}

static void
put_away (SoftHolder *self)
{
	if (self->body != NULL && self->bodies.world != NULL)
		(void) lrg_soft_world_remove (lrg_soft_world_get_for_level (self->bodies.world), LRG_SOFT_THING (self->body));
	g_clear_object (&self->body);
	g_clear_pointer (&self->mesh, lrg_mesh_data_free);
	self->drawn = FALSE;
	memset (&self->voice, 0, sizeof self->voice);
}

static void
hold (SoftHolder *self)
{
	gfloat  low[3], high[3];
	gdouble cell;
	guint   k;

	if (!is_held (self) || !lrg_soft_thing_get_bounds (LRG_SOFT_THING (self->body), low, high))
		return;
	(void) lrg_soft_body_get_cage (self->body, &cell);
	for (k = 0; k < 3; k++)
	{
		low[k] -= (gfloat) cell;
		high[k] += (gfloat) cell;
	}
	if (g_strcmp0 (self->held, "bottom") == 0)
		high[1] = low[1] + (gfloat) (1.5 * cell);
	(void) lrg_soft_body_hold (self->body, low, high, HELD_BY);
}

/* its entity goes where it is */
static void
follow (SoftHolder *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (self->component);
	gfloat       at[3], turn[4], scale[3], place[16];

	self->drawn = FALSE;
	if (is_held (self))
		return;
	lrg_soft_body_get_place (self->body, place);
	lrg_math3d_decompose_quat (place, at, turn, scale);
	lrg_entity3d_set_world_position (entity, at);
	lrg_entity3d_set_world_rotation (entity, turn);
	_lrg_soft_level_get_matrix (entity, self->place);
}

gboolean
_lrg_soft_holder_write (SoftHolder     *self,
                        LrgStateBuffer *buffer)
{
	if (self->body == NULL)
		return FALSE;
	lrg_soft_thing_save_state (LRG_SOFT_THING (self->body), buffer);
	if (self->write != NULL)
		self->write (self->component, buffer);
	return TRUE;
}

gboolean
_lrg_soft_holder_read (SoftHolder     *self,
                       LrgStateBuffer *buffer)
{
	g_autoptr(LrgStateBuffer) before = NULL;

	if (self->body == NULL)
		return FALSE;
	/* the body may be good and what comes after it not: then it is again what it was */
	before = lrg_state_buffer_new ();
	lrg_soft_thing_save_state (LRG_SOFT_THING (self->body), before);
	if (!lrg_soft_thing_load_state (LRG_SOFT_THING (self->body), buffer, NULL))
		return FALSE;
	if (self->read != NULL && !self->read (self->component, buffer))
	{
		lrg_state_buffer_rewind (before);
		(void) lrg_soft_thing_load_state (LRG_SOFT_THING (self->body), before, NULL);
		return FALSE;
	}
	follow (self);
	return TRUE;
}

static void
write_past (SoftHolder *self)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	if (!_lrg_soft_holder_write (self, buffer))
		return;
	g_free (self->past);
	self->past = _lrg_make_to_text (buffer);
	self->away = TRUE;
	memcpy (self->left, self->place, sizeof self->left);
}

static void
read_past (SoftHolder *self)
{
	g_autoptr(LrgStateBuffer) buffer = NULL;
	const gboolean            away = self->away;
	gfloat                    place[16];
	gfloat                    off = 0.0f;
	guint                     k;

	if (self->past == NULL)
		return;
	buffer = _lrg_make_from_text (self->past);
	g_clear_pointer (&self->past, g_free);
	self->away = FALSE;
	/* where its entity is by now */
	memcpy (place, self->place, sizeof place);
	if (!_lrg_soft_holder_read (self, buffer))
	{
			lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a %s was saved otherwise than it is described now: it is new", self->tag);
		return;
	}
	for (k = 0; away && k < 16; k++)
		off = MAX (off, fabsf (place[k] - self->left[k]));
	if (off <= 1e-3f)
		return;
	/* somebody put it elsewhere while it was not there: as if it had been */
	if (!is_held (self))
	{
		gfloat at[3], turn[4], scale[3];

		lrg_math3d_decompose_quat (place, at, turn, scale);
		lrg_entity3d_set_world_position (lrg_component_get_entity (self->component), at);
		lrg_entity3d_set_world_rotation (lrg_component_get_entity (self->component), turn);
	}
	memcpy (self->place, place, sizeof place);
	_lrg_soft_body_put (self->body, HELD_BY, place);
}

void
_lrg_soft_holder_renew (SoftHolder *self)
{
	put_away (self);
	g_clear_pointer (&self->past, g_free);
}

/* where it came to rest, how flat it is and how often it ripped */
gdouble
_lrg_soft_holder_mark (SoftHolder *self)
{
	guint   ripped = 0, i;
	gdouble all;

	if (self->body == NULL)
		return 0.0;
	all = self->rests + lrg_soft_body_get_hole (self->body, &ripped);
	for (i = 0; i < lrg_soft_body_get_n_fillings (self->body); i++)
	{
		LrgSoftFilling *filling = lrg_soft_body_get_filling (self->body, i);

		all += lrg_soft_filling_get_flat (filling) + lrg_soft_filling_get_worn (filling) + 0.1 * lrg_soft_filling_get_mass (filling);
	}
	return all + ripped + 10.0 * lrg_soft_body_get_gas (self->body);
}

/* ==== the level ==== */

void
_lrg_soft_holder_physics (SoftHolder       *self,
                          LrgDynamicsWorld *physics)
{
	write_past (self);
	put_away (self);
	self->bodies.physics = physics;
}

gboolean
_lrg_soft_holder_begin (SoftHolder       *self,
                        LrgDynamicsWorld *physics,
                        const gchar      *material,
                        const gchar      *otherwise)
{
	LrgEntity3D *entity = lrg_component_get_entity (self->component);
	gfloat       place[16];
	gfloat       off = 0.0f;
	guint        k;

	self->bodies.physics = physics;
	if (_lrg_make_switch_changed (&self->power, G_OBJECT (entity), "soft"))
	{
		const gdouble flattens = MAX (lrg_substance_part_get_setting (G_OBJECT (entity), "soft", "flattening"), 0.0);
		const gdouble wears = MAX (lrg_substance_part_get_setting (G_OBJECT (entity), "soft", "wearing"), 0.0);
		const gdouble slow = MAX (lrg_substance_part_get_setting (G_OBJECT (entity), "soft", "slowness"), 0.0);
		guint         i;

		if (self->body != NULL && !self->power.on)
		{
			write_past (self);
			put_away (self);
		}
		for (i = 0; self->body != NULL && i < lrg_soft_body_get_n_fillings (self->body); i++)
			lrg_soft_filling_set_pace (lrg_soft_body_get_filling (self->body, i), flattens, wears, slow);
	}
	if (!self->power.on)
		return FALSE;
	if (!_lrg_soft_level_is_there (self->component))
	{
		if (self->body != NULL)
			write_past (self);
		put_away (self);
		return FALSE;
	}
	if (self->body == NULL)
	{
		self->body = self->make (self->component);
		if (self->body == NULL)
			return FALSE;
		_lrg_soft_level_get_matrix (entity, self->place);
		lrg_soft_body_place (self->body, self->place);
		lrg_soft_body_set_frame (self->body, HELD_BY, self->place);
		hold (self);
		_lrg_soft_level_add (self->bodies.world, LRG_SOFT_THING (self->body), self->component, material, otherwise);
		for (k = 0; k < 3; k++)
			self->lay[k] = self->place[12 + k];
		self->tick = 0;
		self->power.asked = FALSE;       /* its settings, in the next step */
		read_past (self);
	}
	self->body->guest = _lrg_soft_level_is_guest (self->bodies.world);
	_lrg_soft_level_get_matrix (entity, place);
	for (k = 0; k < 16; k++)
		off = MAX (off, fabsf (place[k] - self->place[k]));
	if (is_held (self))
		lrg_soft_body_set_frame (self->body, HELD_BY, place);
	else if (off > 1e-3f)
		/* somebody put it elsewhere */
		lrg_soft_body_place (self->body, place);
	if (off > 1e-3f)
		memcpy (self->place, place, sizeof place);
	_lrg_soft_level_refresh (self->bodies.world, LRG_SOFT_THING (self->body), self->component, self->tick++);
	return TRUE;
}

void
_lrg_soft_holder_end (SoftHolder *self,
                      gdouble     dt,
                      gboolean    sounds)
{
	if (self->body == NULL)
		return;
	if (sounds)
	{
		LrgEntity3D *entity = lrg_component_get_entity (self->component);

		_lrg_soft_voice_step (&self->voice, self->body, self->bodies.world, self->place + 12, MAX (lrg_substance_part_get_setting (G_OBJECT (entity), "soft", "loudness"), 0.0), dt);
	}
	if (lrg_soft_thing_is_asleep (LRG_SOFT_THING (self->body)))
	{
		const gdouble way[3] = { self->place[12] - self->lay[0], self->place[13] - self->lay[1], self->place[14] - self->lay[2] };
		guint         k;

		if (soft_length (way) > 0.01)
		{
			self->rests++;
			for (k = 0; k < 3; k++)
				self->lay[k] = self->place[12 + k];
		}
		return;
	}
	follow (self);
}

/* Where the texture lies: as it was sewn, from above and below, a metre of cloth by one of it. */
static void
lay_texture (SoftHolder   *self,
             const gfloat *points,
             const gfloat *normals,
             guint         n)
{
	g_autofree gfloat *uvs = g_new (gfloat, 2 * (n / 3u));
	gfloat             low[3], high[3];
	guint              i;

	(void) lrg_soft_thing_get_bounds (LRG_SOFT_THING (self->body), low, high);
	for (i = 0; i < n / 3u; i++)
	{
		const gfloat *p = points + 3 * i, *w = normals + 3 * i;

		/* the sides go on where the top ends */
		uvs[2 * i] = p[0] - low[0] + (fabsf (w[0]) > 0.7f ? high[1] - p[1] : 0.0f);
		uvs[2 * i + 1] = p[2] - low[2] + (fabsf (w[0]) <= 0.7f && fabsf (w[2]) > 0.7f ? high[1] - p[1] : 0.0f);
	}
	(void) lrg_mesh_data_set_uvs (self->mesh, uvs, 2 * (n / 3u));
}

void
_lrg_soft_holder_draw (SoftHolder *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (self->component);
	LrgComponent *renderer = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	const gfloat *points;
	const gfloat *normals;
	gfloat       *to[2];
	gfloat        into[16];
	guint         n, i, k;

	if (renderer == NULL || self->body == NULL || self->drawn)
		return;
	self->drawn = TRUE;
	points = lrg_soft_thing_get_points (LRG_SOFT_THING (self->body), &n);
	normals = lrg_soft_body_get_normals (self->body, NULL);
	if (points == NULL || normals == NULL)
		return;
	if (self->mesh == NULL)
	{
		guint          n_indices;
		const guint32 *faces = lrg_soft_body_get_triangles (self->body, &n_indices);

		self->mesh = lrg_mesh_data_new ();
		(void) lrg_mesh_data_set_positions (self->mesh, points, n);
		(void) lrg_mesh_data_set_indices (self->mesh, faces, n_indices);
		(void) lrg_mesh_data_set_normals (self->mesh, normals, n);
		lay_texture (self, points, normals, n);
	}
	lrg_entity3d_get_world_matrix (entity, into);
	if (!lrg_math3d_invert (into, into))
		return;
	to[0] = lrg_mesh_data_edit_positions (self->mesh);
	to[1] = lrg_mesh_data_edit_normals (self->mesh);
	for (i = 0; i < n; i += 3)
	{
		gfloat size;

		lrg_math3d_transform_point (into, points + i, to[0] + i);
		lrg_math3d_transform_direction (into, normals + i, to[1] + i);
		size = MAX (sqrtf (to[1][i] * to[1][i] + to[1][i + 1u] * to[1][i + 1u] + to[1][i + 2u] * to[1][i + 2u]), 1e-9f);
		for (k = 0; k < 3; k++)
			to[1][i + k] /= size;
	}
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer), self->mesh);
}

void
_lrg_soft_holder_enter (SoftHolder                  *self,
                        LrgWorld3D                  *world,
                        const LrgPhysicsClientClass *klass)
{
	self->bodies.world = world;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self->component), LRG_PHYSICS_CLIENT_JOINT, klass);
}

void
_lrg_soft_holder_leave (SoftHolder *self,
                        LrgWorld3D *world)
{
	put_away (self);
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self->component));
	self->bodies.world = NULL;
	self->bodies.physics = NULL;
	_lrg_make_forget_target (&self->bodies);
}

void
_lrg_soft_holder_clear (SoftHolder *self)
{
	put_away (self);
	_lrg_make_forget_target (&self->bodies);
	g_clear_pointer (&self->past, g_free);
	g_clear_pointer (&self->save_id, g_free);
	g_clear_pointer (&self->held, g_free);
}

/* ==== saving ==== */

const gchar *
_lrg_soft_holder_save_id (SoftHolder *self)
{
	return _lrg_make_save_id (self->component, self->tag, &self->save_id);
}

void
_lrg_soft_holder_save (SoftHolder *self,
                       gpointer    context)
{
	write_past (self);
	if (self->past != NULL)
		lrg_save_context_write_string (context, "past", self->past);
	if (self->body != NULL)
		g_clear_pointer (&self->past, g_free);
}

void
_lrg_soft_holder_load (SoftHolder *self,
                       gpointer    context)
{
	g_autofree gchar *past = g_strdup (lrg_save_context_read_string (context, "past", NULL));

	/* as new, and then as it was; what is not made yet waits for that */
	_lrg_soft_holder_renew (self);
	self->past = g_steal_pointer (&past);
	/* a save says where it was, wherever its entity is */
	self->away = FALSE;
}
