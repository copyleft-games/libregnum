/* lrg-heap-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHeapComponent.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-math3d.h"
#include "../lrg-log.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-heap-component.h"
#include "lrg-make-level-private.h"
#include "lrg-substance-parts.h"

struct _LrgHeapComponent
{
	LrgComponent      parent_instance;

	gchar            *material;
	gfloat            size[2];
	gfloat            cell;
	gfloat            depth;
	gfloat            wetness;
	gboolean          walls;

	LrgWorld3D       *world;
	LrgDynamicsWorld *physics;
	MakeSwitch        power;
	LrgHeap          *heap;
	guint             body;
	GArray           *standing;     /* Stands */
	GArray           *stood;        /* when it was last looked at */
	guint             shaped;       /* revision its body has */
	gfloat           *built;        /* heights its body has */
	guint             waits;        /* steps since it was built */
	guint             drawn;
	gchar            *past;
	gchar            *save_id;
	gboolean          failed;
};

static void lrg_heap_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgHeapComponent, lrg_heap_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_heap_component_saveable_init))

enum
{
	PROP_0,
	PROP_MATERIAL,
	PROP_SIZE_X,
	PROP_SIZE_Z,
	PROP_CELL,
	PROP_DEPTH,
	PROP_WETNESS,
	PROP_WALLS,
	PROP_MASS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
drop_body (LrgHeapComponent *self)
{
	if (self->body != LRG_PHYSICS_NO_BODY && self->physics != NULL)
		_lrg_physics_body_destroy (self->world, self->physics, self->body);
	self->body = LRG_PHYSICS_NO_BODY;
}

static void
read_past (LrgHeapComponent *self)
{
	g_autoptr(LrgStateBuffer) buffer = NULL;
	g_autoptr(GError)         error = NULL;

	if (self->heap == NULL || self->past == NULL)
		return;
	buffer = _lrg_make_from_text (self->past);
	if (!lrg_heap_load_state (self->heap, buffer, &error))
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a heap was saved otherwise: %s", error->message);
	/* what stands there stands on another heap now */
	g_array_set_size (self->stood, 0);
	g_clear_pointer (&self->past, g_free);
}

/* The next step makes another one, as it is at first. */
static void
drop_heap (LrgHeapComponent *self)
{
	drop_body (self);
	g_clear_pointer (&self->built, g_free);
	g_clear_object (&self->heap);
	g_array_set_size (self->stood, 0);
	self->failed = FALSE;
	self->power.asked = FALSE;
}

static gboolean
make_heap (LrgHeapComponent *self)
{
	g_autoptr(LrgStuff) stuff = NULL;

	if (self->heap != NULL)
		return TRUE;
	if (self->failed)
		return FALSE;
	stuff = lrg_stuff_find (self->material);
	if (stuff == NULL)
	{
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a heap of nothing: nobody knows the material \"%s\"", self->material != NULL ? self->material : "");
		self->failed = TRUE;
		return FALSE;
	}
	self->heap = lrg_heap_new (stuff, (guint) MIN (self->size[0] / self->cell + 1.5f, (gfloat) LRG_HEAP_MOST), (guint) MIN (self->size[1] / self->cell + 1.5f, (gfloat) LRG_HEAP_MOST),
	                           self->cell);
	lrg_heap_set_walls (self->heap, self->walls);
	lrg_heap_set_state (self->heap, NAN, self->wetness);
	if (self->depth > 0.0f)
		lrg_heap_fill (self->heap, self->depth);
	self->shaped = self->drawn = lrg_heap_get_revision (self->heap) - 1u;
	read_past (self);
	return TRUE;
}

/* What it is now, for bodies to lie on.  Where the floor is bare there is nothing. */
static void
make_body (LrgHeapComponent *self)
{
	LrgEntity3D               *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	g_autoptr(LrgPhysicsShape) shape = NULL;
	g_autofree gfloat         *heights = NULL;
	g_autoptr(GError)          error = NULL;
	gdouble                    cell;
	guint                      nx;
	guint                      nz;
	guint                      i;
	guint                      j;
	gboolean                   any = FALSE;
	gfloat                     differs = 0.0f;

	if (self->shaped == lrg_heap_get_revision (self->heap))
		return;
	lrg_heap_get_size (self->heap, &nx, &nz, &cell);
	heights = g_new (gfloat, nx * nz);
	for (j = 0; j < nz; j++)
		for (i = 0; i < nx; i++)
		{
			const gdouble h = lrg_heap_get_column (self->heap, i, j, NULL);
			gboolean      bare = h <= 0.001;

			if (bare)
			{
				/* the foot of the heap runs down to the floor */
				bare = !((i > 0 && lrg_heap_get_column (self->heap, i - 1u, j, NULL) > 0.001) || lrg_heap_get_column (self->heap, i + 1u, j, NULL) > 0.001 ||
				         (j > 0 && lrg_heap_get_column (self->heap, i, j - 1u, NULL) > 0.001) || lrg_heap_get_column (self->heap, i, j + 1u, NULL) > 0.001);
			}
			heights[j * nx + i] = bare ? LRG_PHYSICS_HEIGHTFIELD_HOLE : (gfloat) h;
			any = any || !bare;
			if (self->built != NULL)
				differs = MAX (differs, fabsf (heights[j * nx + i] - self->built[j * nx + i]));
		}
	/* bodies are only told of what is more than two millimetres, or a quarter of a second
	 * old: a shape that is another every step costs more than all the rest */
	if (self->built != NULL && self->body != LRG_PHYSICS_NO_BODY && differs < 0.002f && self->waits++ < 15u)
		return;
	self->waits = 0;
	self->shaped = lrg_heap_get_revision (self->heap);
	g_free (self->built);
	self->built = g_memdup2 (heights, nx * nz * sizeof (gfloat));
	if (!any)
	{
		drop_body (self);
		return;
	}
	shape = lrg_physics_shape_new_heightfield (heights, nx * nz, nx, nz, (gfloat) cell, 1.0f, (gfloat) cell, &error);
	if (shape == NULL)
	{
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a heap cannot be stood on: %s", error->message);
		return;
	}
	if (self->body != LRG_PHYSICS_NO_BODY)
	{
		lrg_dynamics_world_set_shape (self->physics, self->body, shape, NULL);
		return;
	}
	{
		const gfloat corner[3] = { -0.5f * (gfloat) ((nx - 1u) * cell), 0.0f, -0.5f * (gfloat) ((nz - 1u) * cell) };
		gfloat       at[3];
		gfloat       turn[4];

		lrg_entity3d_transform_point (entity, corner, at);
		lrg_entity3d_get_world_rotation (entity, turn);
		if (!lrg_dynamics_world_add_body (self->physics, shape, LRG_DYNAMICS_BODY_STATIC, 0.0f, at, turn, &self->body, &error))
		{
			lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a heap cannot be stood on: %s", error->message);
			self->body = LRG_PHYSICS_NO_BODY;
			return;
		}
		_lrg_world3d_physics_map_body (self->world, self->body, entity);
	}
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *old_physics,
                        LrgDynamicsWorld *new_physics)
{
	LrgHeapComponent *self = LRG_HEAP_COMPONENT (client);

	(void) old_physics;
	drop_body (self);
	self->physics = new_physics;
	if (self->heap != NULL)
		self->shaped = lrg_heap_get_revision (self->heap) - 1u;
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgHeapComponent *self = LRG_HEAP_COMPONENT (client);
	LrgEntity3D      *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gboolean          news;

	self->physics = physics;
	news = _lrg_make_switch_changed (&self->power, G_OBJECT (entity), "loose");
	if (!self->power.on || !lrg_component_get_enabled (LRG_COMPONENT (self)) || !lrg_entity3d_is_active_in_hierarchy (entity))
	{
		drop_body (self);
		if (self->heap != NULL)
			self->shaped = lrg_heap_get_revision (self->heap) - 1u;
		return;
	}
	if (!make_heap (self))
		return;
	if (news)
	{
		LrgPhysicsSettings settings;

		lrg_heap_set_scales (self->heap, lrg_substance_part_get_setting (G_OBJECT (entity), "loose", "angle"),
		                     lrg_substance_part_get_setting (G_OBJECT (entity), "loose", "bearing"));
		lrg_dynamics_world_get_settings (physics, &settings);
		lrg_heap_set_gravity (self->heap, sqrt ((gdouble) settings.gravity[0] * settings.gravity[0] + settings.gravity[1] * settings.gravity[1] + settings.gravity[2] * settings.gravity[2]));
	}
	lrg_heap_step (self->heap, dt);
	make_body (self);
}

/* What stands on it: one body, with all the places it touches at. */
typedef struct
{
	guint   body;
	gdouble impulse;                /* N s */
	gdouble speed;                  /* m/s it came with */
	gfloat  low[3];                 /* of the places, in the space of the heap */
	gfloat  high[3];
} Stands;

static void
reach (Stands       *it,
       const gfloat *at)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		it->low[k] = MIN (it->low[k], at[k]);
		it->high[k] = MAX (it->high[k], at[k]);
	}
}

/* The side it stands on: what is lowest of its shape, seen a little askew from all
 * round.  A box has its whole base there, a ball a small round spot. */
static void
find_base (LrgHeapComponent *self,
           Stands           *it)
{
	LrgPhysicsShape *shape = lrg_dynamics_world_get_shape (self->physics, it->body);
	LrgEntity3D     *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat           turn[4];
	gfloat           at[3];
	guint            i;
	guint            k;

	if (shape == NULL || !lrg_physics_shape_is_convex (shape) || !lrg_dynamics_world_get_orientation (self->physics, it->body, turn, NULL) ||
	    !lrg_dynamics_world_get_position (self->physics, it->body, at, NULL))
		return;
	for (i = 0; i < 8; i++)
	{
		const gfloat a = 0.25f * (gfloat) G_PI * (gfloat) i + 0.4f;
		const gfloat down[3] = { 0.1f * cosf (a), -1.0f, 0.1f * sinf (a) };
		const gfloat back[4] = { -turn[0], -turn[1], -turn[2], turn[3] };
		gfloat       way[3];
		gfloat       corner[3];
		gfloat       world[3];
		gfloat       local[3];

		lrg_math3d_quat_rotate_vector (back, down, way);
		if (!lrg_physics_shape_support (shape, way, corner))
			return;
		lrg_math3d_quat_rotate_vector (turn, corner, world);
		for (k = 0; k < 3; k++)
			world[k] += at[k];
		lrg_entity3d_inverse_transform_point (entity, world, local);
		reach (it, local);
	}
}

/* Loose stuff gives nothing back: what the solver pushed upwards, to get a body out of a
 * shape that is another every step, is taken away again. */
static void
calm (LrgDynamicsWorld *physics,
      guint             body,
      gfloat            dt)
{
	gfloat v[3];
	gfloat w[3];
	guint  k;

	if (lrg_dynamics_world_get_linear_velocity (physics, body, v, NULL) && v[1] > 0.0f)
	{
		v[1] = 0.0f;
		lrg_dynamics_world_set_linear_velocity (physics, body, v, NULL);
	}
	if (!lrg_dynamics_world_get_angular_velocity (physics, body, w, NULL))
		return;
	for (k = 0; k < 3; k++)
		w[k] *= MAX (1.0f - 6.0f * dt, 0.0f);
	lrg_dynamics_world_set_angular_velocity (physics, body, w, NULL);
}

/* Whether the same bodies stand where they stood, with no more weight than then. */
static gboolean
as_before (LrgHeapComponent *self)
{
	gboolean same = self->stood->len == self->standing->len;
	guint    i;
	guint    k;

	for (i = 0; i < self->standing->len && same; i++)
	{
		Stands       *a = &g_array_index (self->standing, Stands, i);
		const Stands *b = &g_array_index (self->stood, Stands, i);
		gboolean      there = a->body == b->body;

		for (k = 0; k < 3 && there; k++)
			there = fabsf (a->low[k] - b->low[k]) < 1e-3f && fabsf (a->high[k] - b->high[k]) < 1e-3f;
		same = there && a->speed <= 0.7 && a->impulse <= 1.02 * b->impulse;
		/* what it has borne there it bears again: solvers never rest quite */
		if (there)
			a->impulse = MAX (a->impulse, b->impulse);
	}
	if (!same)
	{
		g_array_set_size (self->stood, 0);
		if (self->standing->len > 0)
			g_array_append_vals (self->stood, self->standing->data, self->standing->len);
	}
	return same;
}

/* Whatever lies on it sinks in as far as it has to. */
static void
client_post_step (GObject          *client,
                  LrgDynamicsWorld *physics,
                  gfloat            dt)
{
	LrgHeapComponent *self = LRG_HEAP_COMPONENT (client);
	LrgEntity3D      *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gdouble           cell;
	guint             n;
	guint             i;

	if (self->body == LRG_PHYSICS_NO_BODY || self->heap == NULL)
		return;
	lrg_heap_get_size (self->heap, NULL, NULL, &cell);
	g_array_set_size (self->standing, 0);
	n = lrg_dynamics_world_get_contact_count (physics);
	for (i = 0; i < n; i++)
	{
		LrgDynamicsContact contact;
		Stands            *it = NULL;
		guint              other;
		guint              p;

		if (!lrg_dynamics_world_get_contact_info (physics, i, &contact, NULL) || (contact.body_a != self->body && contact.body_b != self->body))
			continue;
		other = contact.body_a == self->body ? contact.body_b : contact.body_a;
		for (p = 0; p < self->standing->len && it == NULL; p++)
			if (g_array_index (self->standing, Stands, p).body == other)
				it = &g_array_index (self->standing, Stands, p);
		if (it == NULL)
		{
			const Stands none = { other, 0.0, 0.0, { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT }, { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT } };

			g_array_append_val (self->standing, none);
			it = &g_array_index (self->standing, Stands, self->standing->len - 1u);
		}
		it->impulse += contact.normal_impulse;
		it->speed = MAX (it->speed, contact.relative_speed);
		for (p = 0; p < contact.n_points; p++)
		{
			gfloat points[2][3];
			gfloat local[3];

			if (!lrg_dynamics_world_get_contact_point (physics, i, p, points[0], points[1], NULL, NULL, NULL))
				continue;
			lrg_entity3d_inverse_transform_point (entity, contact.body_a == self->body ? points[1] : points[0], local);
			reach (it, local);
		}
	}
	for (i = 0; i < self->standing->len; i++)
		find_base (self, &g_array_index (self->standing, Stands, i));
	/* nothing comes, goes or moves: then nothing slides either */
	if (as_before (self))
		return;
	lrg_heap_uncover (self->heap);
	for (i = 0; i < self->standing->len; i++)
	{
		Stands *it = &g_array_index (self->standing, Stands, i);
		gdouble half[2];
		gdouble wider;
		gdouble sank = 0.0;
		gdouble x;
		gdouble z;
		guint   p;

		if (it->low[0] > it->high[0])
			continue;
		x = 0.5 * (it->low[0] + it->high[0]);
		z = 0.5 * (it->low[2] + it->high[2]);
		/* A column wider than it is, or it would lean on the walls of its own print; the
		 * pressure is that on what it really stands on. */
		for (p = 0; p < 2; p++)
			half[p] = 0.5 * (it->high[2u * p] - it->low[2u * p]) + 1.01 * cell;
		wider = half[0] * half[1] / ((half[0] - 0.51 * cell) * (half[1] - 0.51 * cell));
		if (it->impulse > 0.0)
		{
			const gdouble m = lrg_dynamics_world_get_mass (physics, it->body);

			sank = it->speed > 0.7 ? lrg_heap_strike (self->heap, x, z, half[0], half[1], 0.0, wider * 0.5 * m * it->speed * it->speed)
			                       : lrg_heap_press (self->heap, x, z, half[0], half[1], 0.0, wider * it->impulse / dt);
			if (sank > 1e-5 || it->speed > 0.7)
				calm (physics, it->body, dt);
		}
		lrg_heap_cover (self->heap, x, z, half[0], half[1], 0.0, it->low[1]);
		if (sank > 1e-5)
			lrg_dynamics_world_wake_body (physics, it->body, NULL);
	}
}

static const LrgPhysicsClientClass client_class = {
	client_physics_changed,
	client_pre_step,
	client_post_step,
	NULL
};

static void
lrg_heap_component_late_update (LrgComponent *component,
                                gfloat        delta)
{
	LrgHeapComponent *self = LRG_HEAP_COMPONENT (component);
	LrgEntity3D      *entity = lrg_component_get_entity (component);
	LrgComponent     *renderer = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	LrgMeshData      *mesh;
	gdouble           cell;
	guint             nx;
	guint             nz;
	guint             i;
	guint             j;

	(void) delta;
	if (renderer == NULL || self->heap == NULL || !self->power.on || self->drawn == lrg_heap_get_revision (self->heap))
		return;
	self->drawn = lrg_heap_get_revision (self->heap);
	lrg_heap_get_size (self->heap, &nx, &nz, &cell);
	mesh = lrg_mesh_data_new ();
	for (j = 0; j < nz; j++)
		for (i = 0; i < nx; i++)
		{
			const gdouble h = lrg_heap_get_column (self->heap, i, j, NULL);

			/* what is bare lies just below the floor */
			lrg_mesh_data_add_vertex (mesh, (gfloat) ((i - 0.5 * (nx - 1u)) * cell), h > 1e-4 ? (gfloat) h : -0.01f, (gfloat) ((j - 0.5 * (nz - 1u)) * cell));
		}
	for (j = 0; j + 1u < nz; j++)
		for (i = 0; i + 1u < nx; i++)
		{
			const guint a = j * nx + i;

			if (lrg_heap_get_column (self->heap, i, j, NULL) <= 1e-4 && lrg_heap_get_column (self->heap, i + 1u, j, NULL) <= 1e-4 &&
			    lrg_heap_get_column (self->heap, i, j + 1u, NULL) <= 1e-4 && lrg_heap_get_column (self->heap, i + 1u, j + 1u, NULL) <= 1e-4)
				continue;
			lrg_mesh_data_add_quad (mesh, a, a + nx, a + nx + 1u, a + 1u);
		}
	lrg_mesh_data_set_smooth (mesh, TRUE);
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer), mesh);
	lrg_mesh_data_free (mesh);
}

static void
lrg_heap_component_world_entered (LrgComponent *component,
                                  LrgWorld3D   *world)
{
	LrgHeapComponent *self = LRG_HEAP_COMPONENT (component);

	self->world = world;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_COLLIDER, &client_class);
}

static void
lrg_heap_component_world_exited (LrgComponent *component,
                                 LrgWorld3D   *world)
{
	LrgHeapComponent *self = LRG_HEAP_COMPONENT (component);

	drop_body (self);
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	self->world = NULL;
	self->physics = NULL;
}

LrgHeapComponent *
lrg_heap_component_new (const gchar *material)
{
	return g_object_new (LRG_TYPE_HEAP_COMPONENT, "material", material, NULL);
}

LrgHeap *
lrg_heap_component_get_heap (LrgHeapComponent *self)
{
	g_return_val_if_fail (LRG_IS_HEAP_COMPONENT (self), NULL);
	return self->heap;
}

gdouble
lrg_heap_component_pour (LrgHeapComponent *self,
                         const gfloat     *position,
                         gdouble           radius,
                         gdouble           mass)
{
	gfloat local[3];

	g_return_val_if_fail (LRG_IS_HEAP_COMPONENT (self) && position != NULL, 0.0);
	if (self->heap == NULL)
		return 0.0;
	lrg_entity3d_inverse_transform_point (lrg_component_get_entity (LRG_COMPONENT (self)), position, local);
	return lrg_heap_pour (self->heap, local[0], local[2], radius, mass);
}

gdouble
lrg_heap_component_tread (LrgHeapComponent *self,
                          const gfloat     *position,
                          gdouble           heading,
                          gdouble           length,
                          gdouble           width,
                          gdouble           force)
{
	gfloat local[3];
	gfloat turn[4];

	g_return_val_if_fail (LRG_IS_HEAP_COMPONENT (self) && position != NULL, 0.0);
	if (self->heap == NULL)
		return 0.0;
	lrg_entity3d_inverse_transform_point (lrg_component_get_entity (LRG_COMPONENT (self)), position, local);
	lrg_entity3d_get_world_rotation (lrg_component_get_entity (LRG_COMPONENT (self)), turn);
	/* about y; x goes towards z in the heap's plan the other way round */
	return lrg_heap_press (self->heap, local[0], local[2], 0.5 * length, 0.5 * width, -(heading - 2.0 * atan2 (turn[1], turn[3])), force);
}

/* ==== the object ==== */

static const gchar *
lrg_heap_component_get_save_id (LrgSaveable *saveable)
{
	LrgHeapComponent *self = (LrgHeapComponent *) saveable;

	return _lrg_make_save_id (LRG_COMPONENT (saveable), "heap", &self->save_id);
}

static gboolean
lrg_heap_component_save (LrgSaveable     *saveable,
                         LrgSaveContext  *context,
                         GError         **error)
{
	LrgHeapComponent *self = (LrgHeapComponent *) saveable;

	(void) error;
	if (self->heap != NULL)
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		g_autofree gchar         *text = NULL;

		lrg_heap_save_state (self->heap, buffer);
		text = _lrg_make_to_text (buffer);
		lrg_save_context_write_string (context, "past", text);
	}
	else if (self->past != NULL)
		lrg_save_context_write_string (context, "past", self->past);
	return TRUE;
}

static gboolean
lrg_heap_component_load (LrgSaveable     *saveable,
                         LrgSaveContext  *context,
                         GError         **error)
{
	LrgHeapComponent *self = (LrgHeapComponent *) saveable;

	(void) error;
	g_free (self->past);
	self->past = g_strdup (lrg_save_context_read_string (context, "past", NULL));
	/* it was saved before anybody had touched it */
	if (self->past == NULL)
		drop_heap (self);
	read_past (self);
	return TRUE;
}

static void
lrg_heap_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_heap_component_get_save_id;
	iface->save = lrg_heap_component_save;
	iface->load = lrg_heap_component_load;
}

static void
lrg_heap_component_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgHeapComponent *self = LRG_HEAP_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MATERIAL: g_value_set_string (value, self->material); break;
	case PROP_SIZE_X: g_value_set_float (value, self->size[0]); break;
	case PROP_SIZE_Z: g_value_set_float (value, self->size[1]); break;
	case PROP_CELL: g_value_set_float (value, self->cell); break;
	case PROP_DEPTH: g_value_set_float (value, self->depth); break;
	case PROP_WETNESS: g_value_set_float (value, self->wetness); break;
	case PROP_WALLS: g_value_set_boolean (value, self->walls); break;
	case PROP_MASS: g_value_set_float (value, self->heap != NULL ? (gfloat) lrg_heap_get_mass (self->heap, NULL) : 0.0f); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_heap_component_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgHeapComponent *self = LRG_HEAP_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_MATERIAL: g_free (self->material); self->material = g_value_dup_string (value); break;
	case PROP_SIZE_X: self->size[0] = g_value_get_float (value); break;
	case PROP_SIZE_Z: self->size[1] = g_value_get_float (value); break;
	case PROP_CELL: self->cell = g_value_get_float (value); break;
	case PROP_DEPTH: self->depth = g_value_get_float (value); break;
	case PROP_WETNESS:
		self->wetness = g_value_get_float (value);
		if (self->heap != NULL)
			lrg_heap_set_state (self->heap, NAN, self->wetness);
		return;
	case PROP_WALLS:
		self->walls = g_value_get_boolean (value);
		if (self->heap != NULL)
			lrg_heap_set_walls (self->heap, self->walls);
		return;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	/* another heap than before */
	drop_heap (self);
}

static void
lrg_heap_component_finalize (GObject *object)
{
	LrgHeapComponent *self = LRG_HEAP_COMPONENT (object);

	g_clear_object (&self->heap);
	g_free (self->built);
	g_array_unref (self->standing);
	g_array_unref (self->stood);
	g_free (self->material);
	g_free (self->past);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_heap_component_parent_class)->finalize (object);
}

static void
lrg_heap_component_class_init (LrgHeapComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_heap_component_finalize;
	object_class->get_property = lrg_heap_component_get_property;
	object_class->set_property = lrg_heap_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_heap_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_heap_component_world_exited;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_heap_component_late_update;

	/**
	 * LrgHeapComponent:material:
	 *
	 * What it is: sand, gravel, soil, fresh-snow, or a material of the game.
	 *
	 * Since: 0.38
	 */
	properties[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "What it is", "sand", flags);

	/**
	 * LrgHeapComponent:size-x:
	 *
	 * Metres of floor it may lie on, along x, with its entity in the middle.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "Metres along x", 0.01f, 5000.0f, 4.0f, flags);

	/**
	 * LrgHeapComponent:size-z:
	 *
	 * Metres of floor along z.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Metres along z", 0.01f, 5000.0f, 4.0f, flags);

	/**
	 * LrgHeapComponent:cell:
	 *
	 * Metres from one column to the next: how fine its shape is.  Footprints need 2 to 4
	 * cm.
	 *
	 * Since: 0.38
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "Metres", 0.001f, 100.0f, 0.1f, flags);

	/**
	 * LrgHeapComponent:depth:
	 *
	 * Metres of it that lie there evenly at first.
	 *
	 * Since: 0.38
	 */
	properties[PROP_DEPTH] = g_param_spec_float ("depth", NULL, "Metres at first", 0.0f, 1000.0f, 0.0f, flags);

	/**
	 * LrgHeapComponent:wetness:
	 *
	 * Kilograms of water by kilogram of dry stuff.
	 *
	 * Since: 0.38
	 */
	properties[PROP_WETNESS] = g_param_spec_float ("wetness", NULL, "kg/kg of water", 0.0f, 100.0f, 0.0f, flags);

	/**
	 * LrgHeapComponent:walls:
	 *
	 * Whether there are walls all round: a sandpit.
	 *
	 * Since: 0.38
	 */
	properties[PROP_WALLS] = g_param_spec_boolean ("walls", NULL, "Walls all round", FALSE, flags);

	/**
	 * LrgHeapComponent:mass:
	 *
	 * Kilograms that lie there.
	 *
	 * Since: 0.38
	 */
	properties[PROP_MASS] = g_param_spec_float ("mass", NULL, "Kilograms", 0.0f, G_MAXFLOAT, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_heap_component_init (LrgHeapComponent *self)
{
	self->material = g_strdup ("sand");
	self->size[0] = self->size[1] = 4.0f;
	self->cell = 0.1f;
	self->body = LRG_PHYSICS_NO_BODY;
	self->standing = g_array_new (FALSE, FALSE, sizeof (Stands));
	self->stood = g_array_new (FALSE, FALSE, sizeof (Stands));
}
