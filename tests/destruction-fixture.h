/* destruction-fixture.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * TestBox: a minimal LrgDestructible for the destruction module's tests.
 * An axis-aligned box with health = material toughness x volume. An
 * event's energy at the box (the event centre clamped into the box),
 * scaled by the material, lowers the health; at zero the box is
 * destroyed and, with a dynamics world, throws one sphere of debris.
 * Every apply is appended to test_box_log (the ids, in call order), so
 * tests can check dispatch order. Included by several test programs;
 * every definition is static.
 */

#pragma once

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define TEST_TYPE_BOX (test_box_get_type ())
G_DECLARE_FINAL_TYPE (TestBox, test_box, TEST, BOX, GObject)

struct _TestBox
{
	GObject                 parent_instance;

	gchar                  *id;
	gdouble                 bmin[3];
	gdouble                 bmax[3];
	gboolean                flat;
	LrgDestructionMaterial *material;
	gdouble                 health;
	gdouble                 max_health;
	LrgDestructibleState    state;
	guint                   steps;
	LrgDestructionWorld    *world;      /* weak, set by attach */
	gboolean                fail_next;  /* apply_damage fails once */
	gboolean                fail_load;  /* load_state fails */
	guint                   debris_body;
	gboolean                has_debris;
};

/* the order apply_damage was called in (destructible ids) */
static GPtrArray *test_box_log = NULL;

static void test_box_destructible_init (LrgDestructibleInterface *iface);
static void test_box_sim_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (TestBox, test_box, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, test_box_sim_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DESTRUCTIBLE, test_box_destructible_init))

static void
test_box_finalize (GObject *object)
{
	TestBox *self = TEST_BOX (object);

	g_free (self->id);
	g_clear_object (&self->material);
	G_OBJECT_CLASS (test_box_parent_class)->finalize (object);
}

static void
test_box_class_init (TestBoxClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = test_box_finalize;
}

static void
test_box_init (TestBox *self)
{
}

/* test_box_volume:
 * The box's volume (its area for a flat box). */
static gdouble
test_box_volume (TestBox *self)
{
	gdouble v = (self->bmax[0] - self->bmin[0]) * (self->bmax[1] - self->bmin[1]);

	if (!self->flat)
		v *= self->bmax[2] - self->bmin[2];
	return v;
}

/* test_box_new:
 * A box of @material (a preset name, or NULL for concrete). */
G_GNUC_UNUSED static TestBox *
test_box_new (const gchar   *id,
              const gdouble *bmin,
              const gdouble *bmax,
              const gchar   *material)
{
	TestBox *self = g_object_new (TEST_TYPE_BOX, NULL);

	self->id = g_strdup (id);
	memcpy (self->bmin, bmin, sizeof (self->bmin));
	memcpy (self->bmax, bmax, sizeof (self->bmax));
	self->material = lrg_destruction_material_new_preset (material != NULL ? material : "concrete", NULL);
	self->max_health = lrg_destruction_material_health_for_volume (self->material, test_box_volume (self));
	self->health = self->max_health;
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
	return self;
}

/* test_box_new_flat:
 * A 2D box in the XY plane (bounds Z 0 .. 0). */
G_GNUC_UNUSED static TestBox *
test_box_new_flat (const gchar *id,
                   gdouble      x0,
                   gdouble      y0,
                   gdouble      x1,
                   gdouble      y1)
{
	gdouble  mn[3] = { x0, y0, 0.0 };
	gdouble  mx[3] = { x1, y1, 0.0 };
	TestBox *self = test_box_new (id, mn, mx, "brick");

	self->flat = TRUE;
	self->max_health = lrg_destruction_material_health_for_volume (self->material, test_box_volume (self));
	self->health = self->max_health;
	return self;
}

static const gchar *
box_get_id (LrgDestructible *d)
{
	return TEST_BOX (d)->id;
}

static LrgDestructionDimension
box_get_dimension (LrgDestructible *d)
{
	return TEST_BOX (d)->flat ? LRG_DESTRUCTION_DIMENSION_2D : LRG_DESTRUCTION_DIMENSION_3D;
}

static void
box_get_bounds (LrgDestructible *d,
                gdouble         *min,
                gdouble         *max)
{
	TestBox *self = TEST_BOX (d);

	memcpy (min, self->bmin, sizeof (self->bmin));
	memcpy (max, self->bmax, sizeof (self->bmax));
}

static LrgDestructionMaterial *
box_get_material (LrgDestructible *d)
{
	return TEST_BOX (d)->material;
}

static LrgDestructibleState
box_get_state (LrgDestructible *d)
{
	return TEST_BOX (d)->state;
}

/* box_spawn_debris:
 * One sphere at the box centre, reported as debris. */
static void
box_spawn_debris (TestBox *self)
{
	LrgDynamicsWorld *dyn;
	gfloat            c[3];
	guint             body = 0;
	gdouble           vol = test_box_volume (self);

	if (self->world == NULL || (dyn = lrg_destruction_world_get_dynamics (self->world)) == NULL)
		return;
	c[0] = (gfloat) (0.5 * (self->bmin[0] + self->bmax[0]));
	c[1] = (gfloat) (0.5 * (self->bmin[1] + self->bmax[1]));
	c[2] = (gfloat) (0.5 * (self->bmin[2] + self->bmax[2]));
	if (!lrg_dynamics_world_add_sphere (dyn, LRG_DYNAMICS_BODY_DYNAMIC, 10.0f, 0.25f, c, NULL, &body, NULL))
		return;
	self->debris_body = body;
	self->has_debris = TRUE;
	lrg_destructible_emit_debris_spawned (LRG_DESTRUCTIBLE (self), body, vol, 7);
}

static gboolean
box_apply_damage (LrgDestructible       *d,
                  const LrgDamageEvent  *event,
                  LrgDamageResult       *result,
                  GError               **error)
{
	TestBox *self = TEST_BOX (d);
	gdouble  p[3];
	gdouble  energy;
	gdouble  dmg;
	guint    i;

	if (test_box_log != NULL)
		g_ptr_array_add (test_box_log, g_strdup (self->id));
	if (self->fail_next)
	{
		self->fail_next = FALSE;
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_FAILED, "test failure");
		return FALSE;
	}
	if (self->state == LRG_DESTRUCTIBLE_STATE_DESTROYED)
		return TRUE;

	/* the event centre pulled into the box: the point it hits */
	for (i = 0; i < 3; i++)
		p[i] = CLAMP (event->position[i], self->bmin[i], self->bmax[i]);
	if (self->flat)
		p[2] = event->position[2];
	energy = lrg_damage_event_energy_at (event, p);
	dmg = lrg_destruction_material_effective_damage (self->material, event->type, energy);
	if (dmg <= 0.0)
		return TRUE;

	result->energy_absorbed = MIN (dmg, self->health);
	result->hit = TRUE;
	memcpy (result->hit_point, p, sizeof (p));
	result->hit_normal[1] = 1.0;
	self->health -= dmg;
	if (self->health <= 0.0)
	{
		self->health = 0.0;
		self->state = LRG_DESTRUCTIBLE_STATE_DESTROYED;
		result->pieces_broken = 1;
		result->volume_removed = test_box_volume (self);
		box_spawn_debris (self);
		if (self->has_debris)
			result->pieces_detached = 1;
	}
	else
	{
		self->state = LRG_DESTRUCTIBLE_STATE_DAMAGED;
		result->pieces_damaged = 1;
	}
	return TRUE;
}

static void
box_step (LrgDestructible *d,
          gdouble          dt)
{
	TEST_BOX (d)->steps++;
}

static void
box_restore (LrgDestructible *d)
{
	TestBox *self = TEST_BOX (d);

	self->health = self->max_health;
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
	if (self->world != NULL)
		lrg_debris_manager_remove_owner (lrg_destruction_world_get_debris_manager (self->world), self->id);
	self->has_debris = FALSE;
}

static void
box_attach (LrgDestructible     *d,
            LrgDestructionWorld *world)
{
	TEST_BOX (d)->world = world;
}

static void
box_detach (LrgDestructible     *d,
            LrgDestructionWorld *world)
{
	TEST_BOX (d)->world = NULL;
}

static void
test_box_destructible_init (LrgDestructibleInterface *iface)
{
	iface->get_destructible_id = box_get_id;
	iface->get_dimension = box_get_dimension;
	iface->get_bounds = box_get_bounds;
	iface->get_material = box_get_material;
	iface->get_state = box_get_state;
	iface->apply_damage = box_apply_damage;
	iface->step = box_step;
	iface->restore = box_restore;
	iface->attach = box_attach;
	iface->detach = box_detach;
}

static const gchar *
box_state_id (LrgSimStateful *s)
{
	return TEST_BOX (s)->id;
}

static void
box_save_state (LrgSimStateful *s,
                LrgStateBuffer *b)
{
	TestBox *self = TEST_BOX (s);

	lrg_state_buffer_write_double (b, self->health);
	lrg_state_buffer_write_uint32 (b, (guint32) self->state);
	lrg_state_buffer_write_uint32 (b, self->steps);
}

static gboolean
box_load_state (LrgSimStateful  *s,
                LrgStateBuffer  *b,
                GError         **error)
{
	TestBox *self = TEST_BOX (s);
	gdouble  health;
	guint32  state;
	guint32  steps;

	if (self->fail_load)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT, "test load failure");
		return FALSE;
	}
	health = lrg_state_buffer_read_double (b);
	state = lrg_state_buffer_read_uint32 (b);
	steps = lrg_state_buffer_read_uint32 (b);
	if (!lrg_state_buffer_check (b, error))
		return FALSE;
	if (state > LRG_DESTRUCTIBLE_STATE_DESTROYED || !isfinite (health))
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT, "bad box state");
		return FALSE;
	}
	self->health = health;
	self->state = (LrgDestructibleState) state;
	self->steps = steps;
	return TRUE;
}

static void
test_box_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = box_state_id;
	iface->save_state = box_save_state;
	iface->load_state = box_load_state;
}

/* test_box_log_reset:
 * Empties (creating) the apply log. */
G_GNUC_UNUSED static void
test_box_log_reset (void)
{
	if (test_box_log == NULL)
		test_box_log = g_ptr_array_new_with_free_func (g_free);
	g_ptr_array_set_size (test_box_log, 0);
}

/* test_box_log_free:
 * Frees the apply log (call at the end of main). */
G_GNUC_UNUSED static void
test_box_log_free (void)
{
	g_clear_pointer (&test_box_log, g_ptr_array_unref);
}
