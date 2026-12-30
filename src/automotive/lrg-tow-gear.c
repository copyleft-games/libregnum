/* lrg-tow-gear.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the towing components share, see lrg-tow-gear-private.h.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-tow-gear-private.h"
#include "../core/lrg-math3d.h"
#include "../save/lrg-save-context.h"
#include "../soft/lrg-soft-level-private.h"
#include "../soft/lrg-soft-rods.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "lrg-tow-anchor-component.h"

#define DRAWN   24                /* pieces of a rope */
#define HANGS   0.6               /* m at most that a slack rope is drawn below its lower end: a guess */
#define PLACES  1e7f              /* m: more than that is no place */

void
_lrg_tow_gear_clear (TowGear *self)
{
	_lrg_tow_gear_let_go (self);
	_lrg_make_forget_target (&self->bodies);
	g_clear_pointer (&self->guid, g_free);
	g_clear_pointer (&self->saved, g_bytes_unref);
	g_clear_pointer (&self->save_id, g_free);
}

/* ==== the two bodies ==== */

/* the first one from @entity upwards that has a body; @body: it, or none while that is not made */
static LrgEntity3D *
find_holder (LrgEntity3D *entity,
             guint       *body)
{
	*body = LRG_PHYSICS_NO_BODY;
	for (; entity != NULL; entity = lrg_entity3d_get_parent (entity))
		if (lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT) != NULL)
		{
			*body = _lrg_make_body_of (entity);
			return entity;
		}
	return NULL;
}

/* a place of an entity as one of the body that it goes with */
static void
find_place (TowGear      *self,
            LrgEntity3D  *entity,
            LrgEntity3D  *holder,
            guint         body,
            const gfloat *at,
            gfloat       *out)
{
	gfloat scale[3], world[3];

	lrg_entity3d_get_scale (entity, scale);
	/* its own: the same numbers, wherever it is */
	if (entity == holder && scale[0] == 1.0f && scale[1] == 1.0f && scale[2] == 1.0f)
	{
		memcpy (out, at, 3 * sizeof *out);
		return;
	}
	lrg_entity3d_transform_point (entity, at, world);
	_lrg_make_to_body (&self->bodies, body, world, out);
}

gboolean
_lrg_tow_gear_find (TowGear      *self,
                    LrgComponent *component,
                    const gfloat *from,
                    const gfloat *to,
                    guint        *body,
                    guint        *other,
                    gfloat        place[2][3])
{
	LrgEntity3D *entity = lrg_component_get_entity (component), *holder;

	*other = LRG_DYNAMICS_WORLD_BODY;
	if (entity == NULL || self->bodies.world == NULL || self->bodies.physics == NULL || !lrg_component_get_enabled (component))
		return FALSE;
	holder = find_holder (entity, body);
	if (holder == NULL || *body == LRG_PHYSICS_NO_BODY)
		return FALSE;
	find_place (self, entity, holder, *body, from, place[0]);
	if (self->guid == NULL || *self->guid == '\0')
	{
		memcpy (place[1], to, 3 * sizeof *to);
		return TRUE;
	}
	if (self->bodies.target == NULL)
	{
		self->bodies.target = lrg_world3d_find_by_guid (self->bodies.world, self->guid);
		if (self->bodies.target == NULL)
			return FALSE;
		g_object_add_weak_pointer (G_OBJECT (self->bodies.target), (gpointer *) &self->bodies.target);
	}
	holder = find_holder (self->bodies.target, other);
	if (holder == NULL)
	{
		*other = LRG_DYNAMICS_WORLD_BODY;
		lrg_entity3d_transform_point (self->bodies.target, to, place[1]);
		return TRUE;
	}
	if (*other == LRG_PHYSICS_NO_BODY || *other == *body)
		return FALSE;
	find_place (self, self->bodies.target, holder, *other, to, place[1]);
	return TRUE;
}

LrgMotorVehicleComponent *
_lrg_tow_gear_find_vehicle (LrgEntity3D *entity)
{
	guint body;

	entity = find_holder (entity, &body);
	return entity != NULL ? (LrgMotorVehicleComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT) : NULL;
}

void
_lrg_tow_gear_let_go (TowGear *self)
{
	guint i;

	for (i = 0; i < 2; i++)
		if (self->felt[i] != NULL)
		{
			_lrg_motor_vehicle_component_feel (self->felt[i], FALSE);
			g_clear_object (&self->felt[i]);
		}
	self->on = FALSE;
}

void
_lrg_tow_gear_hold (TowGear      *self,
                    LrgComponent *component,
                    guint         body,
                    guint         other,
                    gfloat        place[2][3])
{
	LrgEntity3D *ends[2];
	guint        i;

	_lrg_tow_gear_let_go (self);
	self->on = TRUE;
	self->said = FALSE;
	self->body = body;
	self->other = other;
	memcpy (self->place, place, sizeof self->place);
	ends[0] = lrg_component_get_entity (component);
	ends[1] = self->bodies.target;
	for (i = 0; i < 2; i++)
	{
		LrgMotorVehicleComponent *vehicle = ends[i] != NULL ? _lrg_tow_gear_find_vehicle (ends[i]) : NULL;

		if (vehicle == NULL)
			continue;
		self->felt[i] = g_object_ref (vehicle);
		_lrg_motor_vehicle_component_feel (vehicle, TRUE);
	}
}

/* ==== saving ==== */

void
_lrg_tow_gear_write (TowGear        *self,
                     LrgStateBuffer *buffer)
{
	guint i;

	lrg_state_buffer_write_boolean (buffer, self->on);
	for (i = 0; i < 6 && self->on; i++)
		lrg_state_buffer_write_float (buffer, self->place[i / 3][i % 3]);
}

gboolean
_lrg_tow_gear_read (LrgStateBuffer  *buffer,
                    gboolean        *on,
                    gfloat           place[2][3],
                    GError         **error)
{
	gboolean fine = TRUE;
	guint    i;

	*on = lrg_state_buffer_read_boolean (buffer);
	memset (place, 0, 6 * sizeof (gfloat));
	for (i = 0; i < 6 && *on; i++)
	{
		place[i / 3][i % 3] = lrg_state_buffer_read_float (buffer);
		fine = fine && fabsf (place[i / 3][i % 3]) <= PLACES;
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!fine)
		g_set_error_literal (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_STATE, "It cannot have been fastened there");
	return fine;
}

void
_lrg_tow_gear_keep (TowGear        *self,
                    LrgSimStateful *stateful)
{
	g_autoptr(LrgStateBuffer) buffer = NULL;

	if (!self->on || self->saved != NULL)
		return;
	buffer = lrg_state_buffer_new ();
	lrg_sim_stateful_save_state (stateful, buffer);
	self->saved = lrg_state_buffer_to_bytes (buffer);
}

gboolean
_lrg_tow_gear_save (TowGear        *self,
                    LrgSimStateful *stateful,
                    LrgSaveContext *context)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autofree gchar *text = NULL;
	gconstpointer     data;
	gsize             size;

	if (self->saved != NULL)
		bytes = g_bytes_ref (self->saved);
	else
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

		lrg_sim_stateful_save_state (stateful, buffer);
		bytes = lrg_state_buffer_to_bytes (buffer);
	}
	data = g_bytes_get_data (bytes, &size);
	text = g_base64_encode (data, size);
	lrg_save_context_write_string (context, "towing", text);
	return TRUE;
}

gboolean
_lrg_tow_gear_load (TowGear        *self,
                    LrgSaveContext *context)
{
	const gchar *text = lrg_save_context_read_string (context, "towing", NULL);
	guchar      *data;
	gsize        size;

	/* a game that was saved before there was any of this */
	if (text == NULL)
		return TRUE;
	data = g_base64_decode (text, &size);
	g_clear_pointer (&self->saved, g_bytes_unref);
	self->saved = g_bytes_new_take (data, size);
	return TRUE;
}

void
_lrg_tow_gear_put_saved (TowGear        *self,
                         LrgSimStateful *stateful)
{
	g_autoptr(GBytes)         saved = g_steal_pointer (&self->saved);
	g_autoptr(LrgStateBuffer) buffer = NULL;
	g_autoptr(GError)         error = NULL;

	if (saved == NULL)
		return;
	buffer = lrg_state_buffer_new_from_bytes (saved);
	if (!lrg_sim_stateful_load_state (stateful, buffer, &error))
		g_warning ("%s: what was saved does not fit: %s", G_OBJECT_TYPE_NAME (stateful), error->message);
}

/* ==== to look at ==== */

/* Where a slack rope would hang into something, it lies on that.  Seen from the straight line
 * between its ends, and not from where it hangs, which may be below the floor already. */
static void
lay_on_things (TowGear      *self,
               const gfloat *a,
               const gfloat *b,
               gfloat        thick,
               gfloat       *points)
{
	guint i, k;

	for (i = 1; self->bodies.physics != NULL && i < DRAWN; i++)
	{
		const gfloat t = (gfloat) i / DRAWN;
		gfloat       from[3], down[3] = { 0.0f, 0.0f, 0.0f };
		LrgRayHit    hit;

		for (k = 0; k < 3; k++)
			from[k] = a[k] + t * (b[k] - a[k]);
		down[1] = points[3 * i + 1] - thick - from[1];
		if (down[1] < 0.0f && lrg_dynamics_world_raycast (self->bodies.physics, from, down, 1.0f, G_MAXUINT32, self->body, &hit)
		    && (hit.body != self->other || self->other == LRG_DYNAMICS_WORLD_BODY))
			points[3 * i + 1] = MIN (from[1] + hit.fraction * down[1] + thick, from[1]);
	}
}

/* A rope of @length m between two places: a parabola, which hangs down by
 * sqrt (3 d (l - d) / 8), d being how far they are apart. */
void
_lrg_tow_gear_draw (TowGear      *self,
                    LrgComponent *component,
                    LrgTowLine   *line,
                    gdouble       radius)
{
	LrgEntity3D            *entity = lrg_component_get_entity (component);
	LrgComponent           *renderer = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	g_autoptr(LrgSoftRods)  rods = NULL;
	g_autoptr(LrgStuff)     stuff = NULL;
	LrgMeshData            *mesh;
	gfloat                  a[3], b[3], points[3 * (DRAWN + 1)];
	const gfloat           *m;
	const gfloat            thick = (gfloat) MAX (radius, 0.001);
	gdouble                 apart = 0.0, length, sag, mark = 0.0;
	guint                   i, k;

	/* a body draws itself; a rope needs an entity of its own */
	if (renderer == NULL || lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT) != NULL)
		return;
	if (line == NULL || lrg_tow_line_is_loose (line))
	{
		/* also the first time: what the entity came with is no rope */
		if (self->bare)
			return;
		self->bare = TRUE;
		self->seen = 0.0;
		mesh = lrg_mesh_data_new ();
		lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer), mesh);
		lrg_mesh_data_free (mesh);
		return;
	}
	lrg_tow_line_get_ends (line, a, b);
	for (k = 0; k < 3; k++)
		apart += (gdouble) (b[k] - a[k]) * (gdouble) (b[k] - a[k]);
	apart = sqrt (apart);
	{
		LrgTowLineSpec spec;

		lrg_tow_line_get_spec (line, &spec);
		length = lrg_tow_line_get_length (line) / MAX (spec.falls, 1u);
	}
	sag = length > apart ? sqrt (0.375 * apart * (length - apart)) : 0.0;
	sag = MIN (sag, 0.5 * (gdouble) fabsf (a[1] - b[1]) + HANGS);
	for (i = 0; i <= DRAWN; i++)
	{
		const gdouble t = (gdouble) i / DRAWN;

		for (k = 0; k < 3; k++)
			points[3 * i + k] = (gfloat) ((gdouble) a[k] + t * (gdouble) (b[k] - a[k]) - (k == 1 ? 4.0 * sag * t * (1.0 - t) : 0.0));
	}
	m = lrg_entity3d_peek_world_matrix (entity);
	for (i = 0; i < G_N_ELEMENTS (points); i++)
		mark += (gdouble) points[i] * (1.0 + 0.37 * (i % 7u));
	for (i = 0; i < 16; i++)
		mark += (gdouble) m[i] * (1.0 + 0.61 * i);
	if (fabs (mark - self->seen) < 1e-5)
		return;
	self->seen = mark;
	self->bare = FALSE;
	if (sag > 0.0)
		lay_on_things (self, a, b, thick, points);
	/* only its shape is asked for */
	stuff = lrg_stuff_find ("hemp-rope");
	if (stuff == NULL)
		return;
	rods = lrg_soft_rods_new (stuff);
	if (lrg_soft_rods_add (rods, points, DRAWN + 1, &thick, 1) == LRG_SOFT_NO_STRAND)
		return;
	mesh = _lrg_soft_level_draw (rods, entity, FALSE, 1.0);
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer), mesh);
	lrg_mesh_data_free (mesh);
}

void
_lrg_tow_gear_lead_anchor (TowGear    *self,
                           LrgTowLine *line)
{
	LrgEntity3D *target = self->bodies.target;
	gfloat       end[3], other[3], is[3], at[3];
	gdouble      off = 0.0;
	guint        k;

	if (target == NULL || line == NULL || self->other != LRG_DYNAMICS_WORLD_BODY || lrg_tow_line_get_anchor (line) == NULL)
		return;
	lrg_tow_line_get_ends (line, end, other);
	lrg_entity3d_transform_point (target, self->to, is);
	lrg_entity3d_get_world_position (target, at);
	for (k = 0; k < 3; k++)
	{
		at[k] += other[k] - is[k];
		off += (gdouble) fabsf (other[k] - is[k]);
	}
	if (off > 1e-3)
		lrg_entity3d_set_world_position (target, at);
}
