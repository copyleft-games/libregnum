/* lrg-handling.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-handling.h"

G_DEFINE_BOXED_TYPE (LrgHandling, lrg_handling, lrg_handling_copy, lrg_handling_free)
G_DEFINE_BOXED_TYPE (LrgShelf, lrg_shelf, lrg_shelf_copy, lrg_shelf_free)

LrgHandling *
lrg_handling_copy (const LrgHandling *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_handling_free (LrgHandling *self)
{
	g_free (self);
}

LrgShelf *
lrg_shelf_copy (const LrgShelf *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_shelf_free (LrgShelf *self)
{
	g_free (self);
}

/* ==========================================================================
 * A thing that stands
 * ========================================================================== */

gboolean
lrg_handling_init (LrgHandling   *self,
                   const LrgMass *mass,
                   const gdouble *low,
                   const gdouble *high,
                   const gdouble *direction,
                   gdouble        hands,
                   gdouble        friction_at_rest,
                   gdouble        friction,
                   gdouble        gravity)
{
	gdouble x;
	gdouble z;
	gdouble length;
	gdouble foot;
	gdouble up;

	g_return_val_if_fail (self != NULL && mass != NULL && low != NULL && high != NULL && direction != NULL, FALSE);
	memset (self, 0, sizeof *self);
	if (!(mass->mass > 0.0) || !isfinite (mass->mass) || !(gravity > 0.0) || !isfinite (gravity))
		return FALSE;
	x = direction[0];
	z = direction[2];
	length = hypot (x, z);
	x = length > 0.0 && isfinite (length) ? x / length : 1.0;
	z = length > 0.0 && isfinite (length) ? z / length : 0.0;
	/* from the balance point to the far edge of its foot, and to the floor */
	foot = MAX (x * low[0], x * high[0]) + MAX (z * low[2], z * high[2]) - (x * mass->center[0] + z * mass->center[2]);
	foot = MAX (foot, 0.0);
	up = MAX (mass->center[1] - low[1], 0.0);
	self->weight = mass->mass * gravity;
	self->push = self->weight * (friction_at_rest > 0.0 ? friction_at_rest : 0.0);
	self->keep = self->weight * (friction > 0.0 ? friction : 0.0);
	self->tip = hands > 0.0 ? self->weight * foot / hands : INFINITY;
	self->tips = self->tip < self->push;
	self->steepest = atan2 (foot, up);
	self->effort = self->weight * (hypot (foot, up) - up);
	return TRUE;
}

/* ==========================================================================
 * People
 * ========================================================================== */

gdouble
lrg_handling_get_push_force (gdouble  traction,
                             gboolean braced,
                             gdouble  body_mass)
{
	gdouble force;

	if (!(traction > 0.0) || !(body_mass > 0.0))
		return 0.0;
	if (braced)
		force = 500.0;
	else if (traction < 0.3)
		force = 100.0;
	else if (traction < 0.6)
		force = 100.0 + (traction - 0.3) / 0.3 * 100.0;
	else
		force = 200.0 + (MIN (traction, 0.9) - 0.6) / 0.3 * 100.0;
	return MIN (force, traction * body_mass * 9.80665);
}

gdouble
lrg_handling_get_lift_limit (gdouble reach,
                             gdouble height,
                             gdouble distance,
                             gdouble turn)
{
	const gdouble h = MAX (reach, 0.25);
	const gdouble d = MAX (fabs (distance), 0.25);
	const gdouble a = fabs (turn);

	if (!isfinite (reach + height + distance + turn) || h > 0.63 || height < 0.0 || height > 1.75 || d > 1.75 || a > 135.0)
		return 0.0;
	return 23.0 * (0.25 / h) * (1.0 - 0.3 * fabs (height - 0.75)) * (0.82 + 0.045 / d) * (1.0 - 0.0032 * a);
}

gdouble
lrg_handling_get_shift (gdouble body_mass,
                        gdouble load,
                        gdouble reach)
{
	if (!(body_mass > 0.0) || !(load > 0.0) || !isfinite (reach) || !isfinite (body_mass + load))
		return 0.0;
	return reach * load / (body_mass + load);
}

GType
lrg_body_segment_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_BODY_SEGMENT_HEAD, "LRG_BODY_SEGMENT_HEAD", "head" },
			{ LRG_BODY_SEGMENT_TRUNK, "LRG_BODY_SEGMENT_TRUNK", "trunk" },
			{ LRG_BODY_SEGMENT_UPPER_ARM, "LRG_BODY_SEGMENT_UPPER_ARM", "upper-arm" },
			{ LRG_BODY_SEGMENT_FOREARM, "LRG_BODY_SEGMENT_FOREARM", "forearm" },
			{ LRG_BODY_SEGMENT_HAND, "LRG_BODY_SEGMENT_HAND", "hand" },
			{ LRG_BODY_SEGMENT_THIGH, "LRG_BODY_SEGMENT_THIGH", "thigh" },
			{ LRG_BODY_SEGMENT_SHANK, "LRG_BODY_SEGMENT_SHANK", "shank" },
			{ LRG_BODY_SEGMENT_FOOT, "LRG_BODY_SEGMENT_FOOT", "foot" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgBodySegment", values));
	}
	return type;
}

#define N_SEGMENTS (8u)

gdouble
lrg_body_segment_get_share (LrgBodySegment segment,
                            gdouble        female)
{
	/* de Leva, J. Biomech. 29 (1996), table 4, per cent: women, men */
	static const gdouble shares[N_SEGMENTS][2] = {
		{ 6.68, 6.94 }, { 42.57, 43.46 }, { 2.55, 2.71 }, { 1.38, 1.62 }, { 0.56, 0.61 }, { 14.78, 14.16 }, { 4.81, 4.33 }, { 1.29, 1.37 }
	};

	g_return_val_if_fail ((guint) segment < N_SEGMENTS, 0.0);
	female = isfinite (female) ? CLAMP (female, 0.0, 1.0) : 0.5;
	return (shares[segment][0] * female + shares[segment][1] * (1.0 - female)) / 100.0;
}

gboolean
lrg_body_segment_from_bone (const gchar    *bone,
                            LrgBodySegment *segment)
{
	/* the first that is found counts: "forearm" before "arm" */
	static const struct
	{
		const gchar    *word;
		LrgBodySegment  segment;
	} words[] = {
		{ "forearm", LRG_BODY_SEGMENT_FOREARM }, { "lowerarm", LRG_BODY_SEGMENT_FOREARM }, { "elbow", LRG_BODY_SEGMENT_FOREARM },
		{ "hand", LRG_BODY_SEGMENT_HAND }, { "wrist", LRG_BODY_SEGMENT_HAND }, { "finger", LRG_BODY_SEGMENT_HAND }, { "thumb", LRG_BODY_SEGMENT_HAND },
		{ "index", LRG_BODY_SEGMENT_HAND }, { "clavicle", LRG_BODY_SEGMENT_TRUNK }, { "collar", LRG_BODY_SEGMENT_TRUNK }, { "shoulder", LRG_BODY_SEGMENT_TRUNK },
		{ "arm", LRG_BODY_SEGMENT_UPPER_ARM }, { "thigh", LRG_BODY_SEGMENT_THIGH }, { "upleg", LRG_BODY_SEGMENT_THIGH }, { "upperleg", LRG_BODY_SEGMENT_THIGH },
		{ "foot", LRG_BODY_SEGMENT_FOOT }, { "toe", LRG_BODY_SEGMENT_FOOT }, { "ankle", LRG_BODY_SEGMENT_FOOT }, { "ball", LRG_BODY_SEGMENT_FOOT },
		{ "calf", LRG_BODY_SEGMENT_SHANK }, { "shin", LRG_BODY_SEGMENT_SHANK }, { "shank", LRG_BODY_SEGMENT_SHANK }, { "knee", LRG_BODY_SEGMENT_SHANK },
		{ "leg", LRG_BODY_SEGMENT_SHANK }, { "head", LRG_BODY_SEGMENT_HEAD }, { "neck", LRG_BODY_SEGMENT_HEAD }, { "jaw", LRG_BODY_SEGMENT_HEAD },
		{ "spine", LRG_BODY_SEGMENT_TRUNK }, { "chest", LRG_BODY_SEGMENT_TRUNK }, { "pelvis", LRG_BODY_SEGMENT_TRUNK }, { "hip", LRG_BODY_SEGMENT_TRUNK },
		{ "torso", LRG_BODY_SEGMENT_TRUNK }, { "trunk", LRG_BODY_SEGMENT_TRUNK }, { "abdomen", LRG_BODY_SEGMENT_TRUNK }, { "waist", LRG_BODY_SEGMENT_TRUNK },
		{ "root", LRG_BODY_SEGMENT_TRUNK }
	};
	g_autoptr(GString) plain = NULL;
	guint              i;

	g_return_val_if_fail (bone != NULL && segment != NULL, FALSE);
	plain = g_string_new (NULL);
	for (; *bone != '\0'; bone++)
		if (g_ascii_isalpha (*bone))
			g_string_append_c (plain, g_ascii_tolower (*bone));
	for (i = 0; i < G_N_ELEMENTS (words); i++)
		if (strstr (plain->str, words[i].word) != NULL)
		{
			*segment = words[i].segment;
			return TRUE;
		}
	return FALSE;
}

static gdouble
part_volume (const LrgPhysicsAssetPart *part)
{
	const gdouble r = part->radius;

	switch (part->shape)
	{
	case LRG_PHYSICS_ASSET_SHAPE_BOX:
		return 8.0 * part->half_extents[0] * part->half_extents[1] * part->half_extents[2];
	case LRG_PHYSICS_ASSET_SHAPE_SPHERE:
		return 4.0 / 3.0 * G_PI * r * r * r;
	case LRG_PHYSICS_ASSET_SHAPE_CAPSULE:
	default:
		return G_PI * r * r * (2.0 * part->half_height + 4.0 / 3.0 * r);
	}
}

/* left and right are two of a segment: by the letters names use for it */
static guint
side_of (const gchar *bone)
{
	const gsize n = strlen (bone);
	g_autofree gchar *low = g_ascii_strdown (bone, -1);

	if (strstr (low, "left") != NULL || g_str_has_prefix (low, "l_") || (n > 1 && low[n - 1] == 'l' && !g_ascii_isalpha (low[n - 2])))
		return 0;
	if (strstr (low, "right") != NULL || g_str_has_prefix (low, "r_") || (n > 1 && low[n - 1] == 'r' && !g_ascii_isalpha (low[n - 2])))
		return 1;
	return 2;
}

gboolean
lrg_physics_asset_set_person_mass (LrgPhysicsAsset *self,
                                   gdouble          mass,
                                   gdouble          female)
{
	const guint n = lrg_physics_asset_get_part_count (self);
	gdouble     volume[N_SEGMENTS][3];
	gdouble     sum = 0.0;
	guint       i;

	g_return_val_if_fail (LRG_IS_PHYSICS_ASSET (self), FALSE);
	if (!(mass > 0.0) || !isfinite (mass) || n == 0)
		return FALSE;
	memset (volume, 0, sizeof volume);
	for (i = 0; i < n; i++)
	{
		const LrgPhysicsAssetPart *part = lrg_physics_asset_get_part (self, i);
		LrgBodySegment             segment;

		if (part->bone == NULL || !lrg_body_segment_from_bone (part->bone, &segment))
			return FALSE;
		volume[segment][side_of (part->bone)] += MAX (part_volume (part), 1e-9);
	}
	for (i = 0; i < N_SEGMENTS * 3u; i++)
		if (volume[i / 3u][i % 3u] > 0.0)
			sum += lrg_body_segment_get_share ((LrgBodySegment) (i / 3u), female);
	for (i = 0; i < n; i++)
	{
		g_autoptr(LrgPhysicsAssetPart) part = lrg_physics_asset_part_copy (lrg_physics_asset_get_part (self, i));
		LrgBodySegment                 segment;

		lrg_body_segment_from_bone (part->bone, &segment);
		part->mass = (gfloat) (mass * lrg_body_segment_get_share (segment, female) / sum * MAX (part_volume (part), 1e-9) / volume[segment][side_of (part->bone)]);
		lrg_physics_asset_set_part (self, i, part, NULL);
	}
	return TRUE;
}

/* ==========================================================================
 * What bears
 * ========================================================================== */

gboolean
lrg_shelf_init (LrgShelf  *self,
                LrgLayers *layers,
                gdouble    length,
                gdouble    depth,
                gdouble    thickness,
                gdouble    load,
                gdouble    gravity)
{
	gdouble stiffness;
	gdouble strength;
	gdouble density;
	gdouble own;
	gdouble moment;

	g_return_val_if_fail (self != NULL && layers != NULL, FALSE);
	memset (self, 0, sizeof *self);
	self->bears = NAN;
	self->holds = TRUE;
	stiffness = lrg_layers_ask (layers, 0, "stiffness", 293.15, 0.0, 0.0);
	strength = lrg_layers_ask (layers, 0, "bending-strength", 293.15, 0.0, 0.0);
	if (!(strength > 0.0))
		strength = lrg_layers_ask (layers, 0, "tensile-strength", 293.15, 0.0, 0.0);
	density = lrg_layers_ask (layers, 0, "density", 293.15, 0.0, 0.0);
	if (!(stiffness > 0.0) || !(length > 0.0) || !(depth > 0.0) || !(thickness > 0.0) || !(gravity > 0.0) || !isfinite (length * depth * thickness * gravity))
		return FALSE;
	own = density > 0.0 ? density * length * depth * thickness : 0.0;
	load = load > 0.0 && isfinite (load) ? load : 0.0;
	moment = depth * thickness * thickness * thickness / 12.0;
	self->sag = 5.0 / 384.0 * (own + load) * gravity * length * length * length / (stiffness * moment);
	self->stress = (own + load) * gravity * length / 8.0 * (0.5 * thickness) / moment;
	if (strength > 0.0)
	{
		self->bears = MAX (strength * 8.0 * moment / (0.5 * thickness * length * gravity) - own, 0.0);
		self->holds = self->stress < strength;
	}
	return TRUE;
}

gdouble
lrg_handling_get_rope_pull (gdouble mass,
                            gdouble length,
                            gdouble across,
                            gdouble up,
                            gdouble gravity)
{
	gdouble want;
	gdouble x;
	gdouble a;
	gdouble arc;
	guint   i;

	across = fabs (across);
	if (!(mass > 0.0) || !(gravity > 0.0) || !(length > 0.0) || !isfinite (mass * gravity * length * (1.0 + across + fabs (up))))
		return 0.0;
	if (length <= hypot (across, up))
		return INFINITY;
	if (across < 1e-6 * length)
		/* both strands hang down: the higher end holds its own */
		return mass * gravity * 0.5 * (length + fabs (up));
	/* sqrt (L^2 - up^2) = 2 a sinh (across / 2 a); x = across / 2 a */
	want = sqrt (length * length - up * up) / across;
	x = want < 3.0 ? sqrt (6.0 * (want - 1.0)) : log (2.0 * want) + log (log (2.0 * want));
	for (i = 0; i < 50; i++)
	{
		const gdouble miss = sinh (x) / x - want;
		const gdouble by = miss / ((cosh (x) - sinh (x) / x) / x);

		x = MAX (x - by, 0.1 * x);
		if (fabs (by) < 1e-13 * x)
			break;
	}
	a = across / (2.0 * x);
	/* T = w (height above the directrix): at the ends a cosh (m +- x) */
	arc = x + atanh (CLAMP (fabs (up) / length, 0.0, 1.0 - 1e-15));
	return mass * gravity * a * cosh (arc);
}

gboolean
lrg_layers_fill_destruction_material (LrgLayers              *self,
                                      guint                   layer,
                                      LrgDestructionMaterial *material)
{
	gdouble density;

	g_return_val_if_fail (self != NULL && LRG_IS_DESTRUCTION_MATERIAL (material), FALSE);
	density = lrg_layers_ask (self, layer, "density", 293.15, 0.0, 0.0) * lrg_layers_get_share (self, layer);
	if (!(density > 0.0) || !isfinite (density))
		return FALSE;
	g_object_set (material, "density", density, NULL);
	return TRUE;
}

/* ==========================================================================
 * Pushing
 * ========================================================================== */

struct _LrgPusher
{
	LrgPhysicsConstraint  parent_instance;

	LrgDynamicsWorld     *world;        /* weak */
	guint                 body;
	gfloat                local[3];     /* where the hands are on it */
	gfloat                direction[3];
	gfloat                speed;
	gfloat                force;
	gfloat                point[3];
	gfloat                mass;
	gfloat                impulse;
	gfloat                last;
};

G_DEFINE_FINAL_TYPE (LrgPusher, lrg_pusher, LRG_TYPE_PHYSICS_CONSTRAINT)

static void
lrg_pusher_setup (LrgPhysicsConstraint *constraint,
                  LrgSolverBody        *a,
                  LrgSolverBody        *b,
                  gfloat                dt)
{
	LrgPusher *self = LRG_PUSHER (constraint);
	gfloat     k;

	(void) b;
	(void) dt;
	lrg_solver_body_local_to_world (a, self->local, self->point);
	k = lrg_solver_body_get_effective_mass_inv (a, self->point, self->direction);
	self->mass = k > 0.0f ? 1.0f / k : 0.0f;
	self->impulse = 0.0f;
}

static gboolean
lrg_pusher_solve_velocity (LrgPhysicsConstraint *constraint,
                           LrgSolverBody        *a,
                           LrgSolverBody        *b,
                           gfloat                dt)
{
	LrgPusher *self = LRG_PUSHER (constraint);
	gfloat     v[3];
	gfloat     j[3];
	gfloat     now;
	gfloat     next;
	guint      k;

	(void) b;
	lrg_solver_body_get_point_velocity (a, self->point, v);
	now = v[0] * self->direction[0] + v[1] * self->direction[1] + v[2] * self->direction[2];
	next = CLAMP (self->impulse + (self->speed - now) * self->mass, 0.0f, self->force * dt);
	for (k = 0; k < 3; k++)
		j[k] = (next - self->impulse) * self->direction[k];
	self->impulse = next;
	lrg_solver_body_apply_impulse (a, j, self->point);
	return TRUE;
}

static void
lrg_pusher_post_solve (LrgPhysicsConstraint *constraint,
                       LrgSolverBody        *a,
                       LrgSolverBody        *b,
                       gfloat                dt)
{
	LrgPusher *self = LRG_PUSHER (constraint);

	(void) a;
	(void) b;
	self->last = dt > 0.0f ? self->impulse / dt : 0.0f;
}

static void
lrg_pusher_dispose (GObject *object)
{
	LrgPusher *self = LRG_PUSHER (object);

	if (self->world != NULL)
		g_object_remove_weak_pointer (G_OBJECT (self->world), (gpointer *) &self->world);
	self->world = NULL;
	G_OBJECT_CLASS (lrg_pusher_parent_class)->dispose (object);
}

static void
lrg_pusher_class_init (LrgPusherClass *klass)
{
	LrgPhysicsConstraintClass *constraint_class = LRG_PHYSICS_CONSTRAINT_CLASS (klass);

	G_OBJECT_CLASS (klass)->dispose = lrg_pusher_dispose;
	constraint_class->setup = lrg_pusher_setup;
	constraint_class->solve_velocity = lrg_pusher_solve_velocity;
	constraint_class->post_solve = lrg_pusher_post_solve;
}

static void
lrg_pusher_init (LrgPusher *self)
{
	self->body = LRG_PHYSICS_NO_BODY;
}

LrgPusher *
lrg_pusher_new (LrgDynamicsWorld *world)
{
	LrgPusher *self;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (world), NULL);
	self = g_object_new (LRG_TYPE_PUSHER, NULL);
	g_set_weak_pointer (&self->world, world);
	return self;
}

void
lrg_pusher_release (LrgPusher *self)
{
	g_return_if_fail (LRG_IS_PUSHER (self));
	if (self->world != NULL && lrg_physics_constraint_get_in_world (LRG_PHYSICS_CONSTRAINT (self)))
		lrg_dynamics_world_remove_constraint (self->world, LRG_PHYSICS_CONSTRAINT (self));
	self->body = LRG_PHYSICS_NO_BODY;
	self->last = 0.0f;
}

void
lrg_pusher_push (LrgPusher    *self,
                 guint         body,
                 const gfloat *point,
                 const gfloat *velocity,
                 gfloat        force)
{
	LrgDynamicsBodyKind kind;
	LrgSolverBody       at;
	gfloat              size;
	guint               k;

	g_return_if_fail (LRG_IS_PUSHER (self) && point != NULL && velocity != NULL);
	size = sqrtf (velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
	if (self->world == NULL || !(size > 0.0f) || !isfinite (size) || !(force > 0.0f) || !isfinite (force) ||
	    !isfinite (point[0] + point[1] + point[2]) || !lrg_dynamics_world_get_body_kind (self->world, body, &kind, NULL) ||
	    kind != LRG_DYNAMICS_BODY_DYNAMIC || !lrg_dynamics_world_get_solver_body (self->world, body, &at, NULL))
	{
		lrg_pusher_release (self);
		return;
	}
	if (self->body != body)
	{
		lrg_pusher_release (self);
		lrg_physics_constraint_set_bodies (LRG_PHYSICS_CONSTRAINT (self), body, G_MAXUINT);
		if (!lrg_dynamics_world_add_constraint (self->world, LRG_PHYSICS_CONSTRAINT (self), NULL, NULL))
			return;
		self->body = body;
	}
	{
		/* into the frame of the body */
		const gfloat q[4] = { -at.orientation[0], -at.orientation[1], -at.orientation[2], at.orientation[3] };
		const gfloat d[3] = { point[0] - at.position[0], point[1] - at.position[1], point[2] - at.position[2] };
		const gfloat t[3] = { 2.0f * (q[1] * d[2] - q[2] * d[1]), 2.0f * (q[2] * d[0] - q[0] * d[2]), 2.0f * (q[0] * d[1] - q[1] * d[0]) };

		self->local[0] = d[0] + q[3] * t[0] + q[1] * t[2] - q[2] * t[1] + at.com_local[0];
		self->local[1] = d[1] + q[3] * t[1] + q[2] * t[0] - q[0] * t[2] + at.com_local[1];
		self->local[2] = d[2] + q[3] * t[2] + q[0] * t[1] - q[1] * t[0] + at.com_local[2];
	}
	for (k = 0; k < 3; k++)
		self->direction[k] = velocity[k] / size;
	self->speed = size;
	self->force = force;
	lrg_dynamics_world_wake_body (self->world, body, NULL);
}

gfloat
lrg_pusher_get_force (LrgPusher *self)
{
	g_return_val_if_fail (LRG_IS_PUSHER (self), 0.0f);
	return self->last;
}
