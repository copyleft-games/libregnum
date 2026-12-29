/* lrg-soft-level.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The LrgSoftWorld of a level, and what its components share.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../core/lrg-math3d.h"
#include "../air/lrg-air-flow-component-private.h"
#include "../graphics/lrg-camera3d.h"
#include "../substance/lrg-made-of.h"
#include "../substance/lrg-substance-library.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/components/lrg-cloth-component.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-soft-holder-private.h"
#include "lrg-soft-level-private.h"
#include "lrg-soft-net.h"
#include "lrg-soft-private.h"

#define LEVEL_KEY "lrg-soft-level"
#define MADE_KEY  "lrg-soft-made-of"
#define ROUND     (8u)                    /* corners of a round rod that is drawn */

typedef struct
{
	LrgWorld3D   *level;              /* not owned: this goes with it */
	LrgSoftWorld *soft;
	gboolean      asked;
	gboolean      guest;
	guint         generation;
	gdouble       near;               /* m */
	GWeakRef      air;
	guint         air_wait;
	GPtrArray    *cloths;             /* LrgCloth: those that this joined, not those of others */
	guint         cloth_wait;
} Level;

static const LrgPhysicsClientClass client_class;

static void
free_level (gpointer data)
{
	Level *self = data;

	lrg_soft_world_set_friction_func (self->soft, NULL, NULL, NULL);
	lrg_soft_world_set_air_func (self->soft, NULL, NULL, NULL);
	g_object_unref (self->soft);
	g_ptr_array_unref (self->cloths);
	g_weak_ref_clear (&self->air);
	g_free (self);
}

/* ==== friction ==== */

static LrgSubstance *
substance_of_entity (LrgEntity3D *entity)
{
	g_autoptr(LrgMadeOf) made = entity != NULL ? lrg_made_of_find (entity) : NULL;

	return made != NULL ? lrg_made_of_get_outside (made) : NULL;
}

/* the wetter of the two counts for both, and the warmth of the first that knows it */
static void
find_touch_state (LrgSoftThing *thing,
                  gdouble      *wet,
                  gdouble      *temperature)
{
	gdouble own[2] = { NAN, NAN };

	lrg_stuff_get_state (lrg_soft_thing_get_stuff (thing), &own[0], &own[1], NULL);
	if (isfinite (own[1]))
		*wet = MAX (*wet, CLAMP (own[1], 0.0, 1.0));
	if (isfinite (own[0]) && !isfinite (*temperature))
		*temperature = own[0];
}

static void
find_friction (LrgSoftThing *thing,
               LrgSoftThing *other,
               guint         body,
               gdouble      *out_at_rest,
               gdouble      *out_sliding,
               gpointer      user_data)
{
	Level                       *self = user_data;
	LrgSubstance                *one = g_object_get_data (G_OBJECT (thing), MADE_KEY);
	LrgSubstance                *two;
	g_autoptr(LrgSubstancePair)  pair = NULL;
	gdouble                      friction, wet = 0.0, temperature = NAN;

	if (other != NULL)
		two = g_object_get_data (G_OBJECT (other), MADE_KEY);
	else if (body != LRG_DYNAMICS_WORLD_BODY)
		two = substance_of_entity (lrg_world3d_find_body_entity (self->level, body));
	else
		two = NULL;
	/* who does not say it: as the world has it */
	if (one == NULL || two == NULL)
		return;
	pair = lrg_substance_library_get_pair (lrg_substance_library_get_default (), one, two);
	if (pair == NULL)
		return;
	find_touch_state (thing, &wet, &temperature);
	if (other != NULL)
		find_touch_state (other, &wet, &temperature);
	friction = lrg_substance_pair_get_friction_at_rest (pair, wet, temperature);
	if (isfinite (friction) && friction >= 0.0)
		*out_at_rest = friction;
	friction = lrg_substance_pair_get_friction (pair, wet, temperature);
	if (isfinite (friction) && friction >= 0.0)
		*out_sliding = friction;
}

/* ==== the level ==== */

/* The wind of the air of the level, where it has any; else it is still. */
void
_lrg_soft_level_blow (const gfloat *points,
                      gfloat       *velocities,
                      guint         n_floats,
                      gpointer      level)
{
	Level               *self = g_object_get_data (G_OBJECT (level), LEVEL_KEY);
	LrgAirFlowComponent *home = self != NULL ? _lrg_air_flow_component_seek (&self->air, &self->air_wait, level) : NULL;
	LrgAirFlow          *flow = home != NULL ? lrg_air_flow_component_get_flow (home) : NULL;
	guint                i;

	for (i = 0; flow != NULL && i + 2u < n_floats; i += 3)
		lrg_air_flow_get_velocity (points + i, velocities + i, flow);
}

/* Cloth of a level lies on what is soft in it, without anybody saying so. */
static void
join_cloth (Level *self)
{
	g_autoptr(GPtrArray) found = NULL;
	guint                i, j;

	if (self->cloth_wait++ % 30u != 0)
		return;
	found = lrg_world3d_find_with_component (self->level, LRG_TYPE_CLOTH_COMPONENT);
	/* those that are gone, or are not to be */
	for (i = self->cloths->len; i-- > 0;)
	{
		LrgCloth *cloth = g_ptr_array_index (self->cloths, i);

		for (j = 0; j < found->len; j++)
			if (lrg_cloth_component_get_cloth (LRG_CLOTH_COMPONENT (lrg_entity3d_get_component (g_ptr_array_index (found, j), LRG_TYPE_CLOTH_COMPONENT))) == cloth &&
			    lrg_substance_part_is_on (g_ptr_array_index (found, j), "soft"))
				break;
		if (j < found->len)
			continue;
		(void) lrg_soft_world_remove_cloth (self->soft, cloth);
		g_ptr_array_remove_index (self->cloths, i);
	}
	if (lrg_soft_world_get_n_things (self->soft) == 0)
		return;
	for (j = 0; j < found->len; j++)
	{
		LrgCloth *cloth = lrg_cloth_component_get_cloth (LRG_CLOTH_COMPONENT (lrg_entity3d_get_component (g_ptr_array_index (found, j), LRG_TYPE_CLOTH_COMPONENT)));

		if (cloth == NULL || !lrg_substance_part_is_on (g_ptr_array_index (found, j), "soft") || g_ptr_array_find (self->cloths, cloth, NULL))
			continue;
		lrg_soft_world_add_cloth (self->soft, cloth);
		g_ptr_array_add (self->cloths, g_object_ref (cloth));
	}
}

static Level *
level_of (LrgWorld3D *level)
{
	Level *self = g_object_get_data (G_OBJECT (level), LEVEL_KEY);

	if (self != NULL)
		return self;
	self = g_new0 (Level, 1);
	self->level = level;
	self->soft = lrg_soft_world_new ();
	self->near = 10.0;
	g_weak_ref_init (&self->air, NULL);
	self->cloths = g_ptr_array_new_with_free_func (g_object_unref);
	g_object_set_data_full (G_OBJECT (level), LEVEL_KEY, self, free_level);
	g_object_set_data (G_OBJECT (self->soft), LEVEL_KEY, self);
	lrg_soft_world_set_friction_func (self->soft, find_friction, self, NULL);
	lrg_soft_world_set_air_func (self->soft, _lrg_soft_level_blow, level, NULL);
	_lrg_world3d_physics_add_client (level, G_OBJECT (self->soft), LRG_PHYSICS_CLIENT_JOINT + 1, &client_class);
	return self;
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *old_physics,
                        LrgDynamicsWorld *new_physics)
{
	(void) old_physics;
	lrg_soft_world_set_physics (LRG_SOFT_WORLD (client), new_physics, G_MAXUINT32);
}

gboolean
_lrg_soft_level_is_guest (LrgWorld3D *level)
{
	LrgSoftNet *net = level != NULL ? g_object_get_data (G_OBJECT (level), SOFT_NET_KEY) : NULL;

	return net != NULL && !lrg_soft_net_is_host (net);
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	Level              *self = g_object_get_data (client, LEVEL_KEY);
	const gboolean      guest = _lrg_soft_level_is_guest (self->level);
	GObject            *thing = G_OBJECT (self->level);     /* what counts for all is said by the level, not by one of its things */

	(void) dt;
	(void) physics;
	join_cloth (self);
	_lrg_soft_net_catch_up (self->level);
	if (self->asked && self->generation == lrg_substance_parts_get_generation () && self->guest == guest)
		return;
	self->asked = TRUE;
	self->guest = guest;
	self->generation = lrg_substance_parts_get_generation ();
	lrg_soft_world_set_laws (self->soft, MAX (lrg_substance_part_get_setting (thing, "soft", "damping"), 0.0),
	                         guest ? 0.0 : CLAMP (lrg_substance_part_get_setting (thing, "soft", "yielding"), 0.0, 1.0),
	                         MAX (lrg_substance_part_get_setting (thing, "soft", "comes-back"), 0.0));
	lrg_soft_world_set_quality (self->soft, (guint) CLAMP (lrg_substance_part_get_setting (thing, "soft", "steps"), 1.0, (gdouble) LRG_SOFT_MAX_SUBSTEPS), 60);
	self->near = MAX (lrg_substance_part_get_setting (thing, "soft", "near"), 0.01);
}

static const LrgPhysicsClientClass client_class = {
	client_physics_changed,
	client_pre_step,
	NULL,
	NULL
};

LrgSoftWorld *
lrg_soft_world_get_for_level (LrgWorld3D *level)
{
	g_return_val_if_fail (LRG_IS_WORLD3D (level), NULL);
	return level_of (level)->soft;
}

/* ==== for the components ==== */

gboolean
_lrg_soft_level_is_there (LrgComponent *component)
{
	LrgEntity3D *entity = lrg_component_get_entity (component);

	return entity != NULL && lrg_component_get_enabled (component) && lrg_entity3d_is_active_in_hierarchy (entity);
}

LrgEntity3D *
_lrg_soft_level_find_holder (LrgComponent *component,
                             guint        *out_body)
{
	LrgEntity3D *entity = lrg_component_get_entity (component);

	for (; entity != NULL; entity = lrg_entity3d_get_parent (entity))
		if (lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT) != NULL ||
		    lrg_entity3d_get_component (entity, LRG_TYPE_COLLIDER_COMPONENT3D) != NULL)
			break;
	*out_body = entity != NULL ? _lrg_make_body_of (entity) : LRG_PHYSICS_NO_BODY;
	return entity;
}

void
_lrg_soft_level_get_matrix (LrgEntity3D *entity,
                            gfloat      *out)
{
	static const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
	gfloat              at[3], turn[4];

	lrg_entity3d_get_world_position (entity, at);
	lrg_entity3d_get_world_rotation (entity, turn);
	lrg_math3d_compose_quat (at, turn, one, out);
}

static void
get_state (LrgEntity3D *entity,
           gdouble     *out)
{
	guint k;

	for (k = 0; k < 4; k++)
		out[k] = NAN;
	(void) _lrg_make_read_condition (entity, &out[0], &out[1], &out[2], &out[3]);
}

LrgStuff *
_lrg_soft_level_find_stuff (LrgComponent   *component,
                            const LrgStuff *given,
                            const gchar    *material,
                            const gchar    *otherwise,
                            gdouble         factor)
{
	LrgEntity3D *entity = lrg_component_get_entity (component);
	LrgStuff    *stuff = NULL;
	gdouble      state[4];

	if (given != NULL)
		stuff = lrg_stuff_copy (given);
	if (stuff == NULL && material != NULL && *material != '\0')
		stuff = lrg_stuff_find (material);
	if (stuff == NULL)
		stuff = _lrg_make_stuff_of (entity);
	if (stuff == NULL)
		stuff = lrg_stuff_find (otherwise);
	if (stuff == NULL)
		stuff = lrg_stuff_new ();
	get_state (entity, state);
	if (isfinite (state[0]) || isfinite (state[1]))
		lrg_stuff_set_state (stuff, isfinite (state[0]) ? state[0] : 293.15, isfinite (state[1]) ? state[1] : 0.0, 0.0);
	if (factor != 1.0 && factor > 0.0)
	{
		/* only what makes it stiff: it weighs and bears what it did */
		const gdouble stiffness = lrg_stuff_ask (stuff, "stiffness");
		const gdouble shear = lrg_stuff_ask (stuff, "shear-stiffness");

		if (isfinite (stiffness))
			lrg_stuff_set_number (stuff, "stiffness", factor * stiffness);
		if (isfinite (shear))
			lrg_stuff_set_number (stuff, "shear-stiffness", factor * shear);
	}
	return stuff;
}

void
_lrg_soft_level_add (LrgWorld3D   *level,
                     LrgSoftThing *thing,
                     LrgComponent *component,
                     const gchar  *material,
                     const gchar  *otherwise)
{
	LrgSubstanceLibrary *library = lrg_substance_library_get_default ();
	LrgSubstance        *made = material != NULL && *material != '\0' ? lrg_substance_library_get (library, material, NULL) : NULL;

	if (made == NULL)
		made = substance_of_entity (lrg_component_get_entity (component));
	if (made == NULL)
		made = lrg_substance_library_get (library, otherwise, NULL);
	if (made != NULL)
		g_object_set_data_full (G_OBJECT (thing), MADE_KEY, g_object_ref (made), g_object_unref);
	lrg_soft_world_add (level_of (level)->soft, thing);
}

void
_lrg_soft_level_refresh (LrgWorld3D   *level,
                         LrgSoftThing *thing,
                         LrgComponent *component,
                         guint         tick)
{
	LrgCamera *camera;
	gfloat     low[3], high[3];
	gdouble    state[4];
	gdouble    far = 0.0;
	guint      k;

	if (tick % 16u != 0)
		return;
	camera = lrg_world3d_get_active_camera (level);
	if (LRG_IS_CAMERA3D (camera) && lrg_soft_thing_get_bounds (thing, low, high))
	{
		g_autoptr(GrlVector3) eye = lrg_camera3d_get_position (LRG_CAMERA3D (camera));
		const gdouble         at[3] = { eye->x, eye->y, eye->z };

		for (k = 0; k < 3; k++)
			far += lrg_det_square (MAX (MAX (low[k] - at[k], at[k] - high[k]), 0.0));
		far = sqrt (far);
	}
	lrg_soft_thing_set_detail (thing, far > level_of (level)->near ? level_of (level)->near / far : 1.0);
	get_state (lrg_component_get_entity (component), state);
	{
		const gdouble share = _lrg_make_ask_losses (G_OBJECT (lrg_component_get_entity (component)));

		if (share != lrg_soft_thing_get_warms (thing))
			lrg_soft_thing_set_warms (thing, share);
		if (share > 0.0 && isfinite (state[0]))
		{
			/* then what is remembered of its warmth is the air about it: how warm it is, it knows itself */
			lrg_soft_thing_set_surroundings (thing, state[0]);
			state[0] = lrg_soft_thing_get_temperature (thing, NULL, NULL);
		}
	}
	if (isfinite (state[0]) || isfinite (state[1]))
	{
		gdouble had[2] = { 293.15, 0.0 };
		gdouble now[2];

		lrg_stuff_get_state (lrg_soft_thing_get_stuff (thing), &had[0], &had[1], NULL);
		now[0] = isfinite (state[0]) ? state[0] : had[0];
		now[1] = isfinite (state[1]) ? state[1] : had[1];
		/* another stiffness wakes it: not for nothing */
		if (fabs (now[0] - had[0]) > 1.0 || fabs (now[1] - had[1]) > 0.01)
			lrg_soft_thing_set_state (thing, now[0], now[1]);
	}
}

/* ==== how rods look ==== */

LrgMeshData *
_lrg_soft_level_draw (LrgSoftRods *rods,
                      LrgEntity3D *entity,
                      gboolean     boxed,
                      gdouble      flat)
{
	LrgMeshData      *mesh = lrg_mesh_data_new ();
	const gfloat     *points = lrg_soft_thing_get_points (LRG_SOFT_THING (rods), NULL);
	const gfloat     *frames = lrg_soft_rods_get_frames (rods, NULL);
	const gfloat     *radii = lrg_soft_rods_get_radii (rods, NULL);
	const guint       corners = boxed ? 8u : ROUND;
	g_autoptr(GArray) at = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray) normals = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray) uvs = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray) faces = g_array_new (FALSE, FALSE, sizeof (guint32));
	gfloat            into[16], back[16];
	guint             s, i, j, k, n = 0;

	_lrg_soft_level_get_matrix (entity, back);
	lrg_entity3d_get_world_matrix (entity, into);
	if (points == NULL || frames == NULL || !lrg_math3d_invert (into, into))
		return mesh;
	for (s = 0; s < lrg_soft_rods_get_n_strands (rods); s++)
	{
		guint  first, count;
		gfloat gone = 0.0f;

		if (!lrg_soft_rods_get_strand (rods, s, &first, &count) || count < 2u)
			continue;
		for (i = 0; i < count; i++)
		{
			const gfloat *p = points + 3u * (first + i);
			const gfloat  r = radii[first + i];

			if (i > 0)
				gone += sqrtf ((p[0] - p[-3]) * (p[0] - p[-3]) + (p[1] - p[-2]) * (p[1] - p[-2]) + (p[2] - p[-1]) * (p[2] - p[-1]));
			for (j = 0; j < corners; j++)
			{
				const gfloat turn = 2.0f * (gfloat) G_PI * (gfloat) j / (gfloat) corners;
				gfloat       own[3] = { 0.0f, 0.0f, 0.0f };
				gfloat       out[3] = { 0.0f, 0.0f, 0.0f };
				gfloat       world[3], turned[3], normal[3];
				const gfloat uv[2] = { (gfloat) j / (gfloat) corners, gone / MAX (2.0f * (gfloat) G_PI * r, 1e-6f) };
				gfloat       size;

				if (boxed)
				{
					/* each edge twice, so that it is sharp */
					const guint edge = ((j + 1u) / 2u) % 4u;
					const guint side = j / 2u;

					own[0] = (edge == 0 || edge == 3u ? 1.0f : -1.0f) * r * (gfloat) flat;
					own[1] = (edge < 2u ? 1.0f : -1.0f) * r;
					out[0] = side == 1u ? -1.0f : (side == 3u ? 1.0f : 0.0f);
					out[1] = side == 0 ? 1.0f : (side == 2u ? -1.0f : 0.0f);
				}
				else
				{
					own[0] = (gfloat) lrg_det_cos (turn) * r * (gfloat) flat;
					own[1] = (gfloat) lrg_det_sin (turn) * r;
					out[0] = (gfloat) lrg_det_cos (turn);
					out[1] = (gfloat) lrg_det_sin (turn) * (gfloat) flat;
				}
				lrg_math3d_quat_rotate_vector (frames + 4u * (first + i), own, turned);
				for (k = 0; k < 3; k++)
					world[k] = p[k] + turned[k];
				lrg_math3d_transform_point (into, world, own);
				lrg_math3d_quat_rotate_vector (frames + 4u * (first + i), out, turned);
				lrg_math3d_transform_direction (into, turned, normal);
				size = MAX (sqrtf (normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]), 1e-9f);
				for (k = 0; k < 3; k++)
					normal[k] /= size;
				g_array_append_vals (at, own, 3);
				g_array_append_vals (normals, normal, 3);
				g_array_append_vals (uvs, uv, 2);
			}
			for (j = 0; i > 0 && j < corners; j++)
			{
				const guint   next = (j + 1u) % corners;
				const guint32 a = n + (i - 1u) * corners;
				const guint32 b = n + i * corners;
				const guint32 two[6] = { a + j, a + next, b + next, a + j, b + next, b + j };

				if (!boxed || j % 2u == 0)
					g_array_append_vals (faces, two, 6);
			}
		}
		/* its ends */
		for (j = 1; j + 1u < corners; j++)
		{
			const guint32 a = n;
			const guint32 b = n + (count - 1u) * corners;
			const guint32 two[6] = { a, a + j + 1u, a + j, b, b + j, b + j + 1u };

			g_array_append_vals (faces, two, 6);
		}
		n += count * corners;
	}
	if (n == 0)
		return mesh;
	(void) lrg_mesh_data_set_positions (mesh, (const gfloat *) (gpointer) at->data, at->len);
	(void) lrg_mesh_data_set_normals (mesh, (const gfloat *) (gpointer) normals->data, normals->len);
	(void) lrg_mesh_data_set_uvs (mesh, (const gfloat *) (gpointer) uvs->data, uvs->len);
	(void) lrg_mesh_data_set_indices (mesh, (const guint32 *) (gpointer) faces->data, faces->len);
	return mesh;
}
