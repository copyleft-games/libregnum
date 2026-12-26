/* lrg-failure-pieces.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <string.h>

#include "lrg-failure-pieces-private.h"
#include "lrg-flight-private.h"
#include "lrg-glance-private.h"
#include "lrg-substance-parts.h"
#include "../air/lrg-air-surface-component.h"
#include "../core/lrg-math3d.h"
#include "../physics/lrg-dynamics.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"

#define BODY_SIZE (0.05f)       /* m: larger ones are bodies */
#define AIR       (1.2)
#define GONE_FAR  (1000.0f)     /* m from where a body began, and it still goes */
#define GONE_FAST (20.0f)       /* as fast as this, m/s: it falls and nothing is there */

typedef struct
{
	LrgEntity3D *entity;        /* ref */
	gboolean     body;
	gboolean     rests;
	gfloat       at[3];         /* of a body: where it began */
	gfloat       turn[4];
	gfloat       v[3];
	gfloat       w[3];
	gfloat       half[3];       /* z is the thinnest */
	gfloat       drag;          /* 1/m */
	gdouble      age;
	gdouble      mass;
	LrgSubstance *made;         /* ref, or NULL */
	guint64      luck;
} Piece;

struct _FailurePieces
{
	gboolean       solid;       /* _lrg_failure_pieces_set_solid() */
	GQueue         pieces;      /* Piece, the oldest first */
	LrgSubstance  *made;        /* ref, or NULL */
	LrgBallistics *rules;       /* as they were at @rules_of, or NULL */
	guint          rules_of;
	guint64        n;           /* there ever were */
};

FailurePieces *
_lrg_failure_pieces_new (void)
{
	FailurePieces *self = g_new0 (FailurePieces, 1);

	g_queue_init (&self->pieces);
	return self;
}

static void
piece_free (gpointer data)
{
	Piece *piece = data;

	g_object_unref (piece->entity);
	g_clear_object (&piece->made);
	g_free (piece);
}

void
_lrg_failure_pieces_free (FailurePieces *self)
{
	if (self == NULL)
		return;
	g_queue_clear_full (&self->pieces, piece_free);
	g_clear_object (&self->made);
	g_clear_pointer (&self->rules, lrg_ballistics_unref);
	g_free (self);
}

void
_lrg_failure_pieces_set_made (FailurePieces *self,
                              LrgSubstance  *made)
{
	g_set_object (&self->made, made);
}

guint
_lrg_failure_pieces_get_count (const FailurePieces *self)
{
	return self->pieces.length;
}

static void
take_out (Piece      *piece,
          LrgWorld3D *world)
{
	/* a game may have swept it up */
	if (world != NULL && lrg_entity3d_get_world (piece->entity) == world)
		(void) lrg_world3d_remove_entity (world, piece->entity);
	piece_free (piece);
}

void
_lrg_failure_pieces_clear (FailurePieces *self,
                           LrgWorld3D    *world)
{
	while (self->pieces.length > 0)
		take_out (g_queue_pop_head (&self->pieces), world);
}

/* ==========================================================================
 * Shapes
 * ========================================================================== */

static void
add_face (LrgMeshData  *mesh,
          const gfloat *a,
          const gfloat *b,
          const gfloat *c)
{
	const gfloat e[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
	const gfloat f[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
	gfloat       n[3] = { e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0] };
	const gfloat length = sqrtf (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	guint        first;
	guint        k;

	if (!(length > 0.0f))
		return;
	for (k = 0; k < 3; k++)
		n[k] /= length;
	first = lrg_mesh_data_add_vertex (mesh, a[0], a[1], a[2]);
	(void) lrg_mesh_data_add_vertex (mesh, b[0], b[1], b[2]);
	(void) lrg_mesh_data_add_vertex (mesh, c[0], c[1], c[2]);
	for (k = 0; k < 3; k++)
		lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_NORMAL, first + k, n);
	lrg_mesh_data_add_triangle (mesh, first, first + 1u, first + 2u);
}

LrgMeshData *
_lrg_failure_pieces_make_prism (const gdouble *points,
                                guint          n,
                                gdouble        thick,
                                gdouble       *middle,
                                gdouble       *area)
{
	LrgMeshData *mesh;
	gdouble      sum = 0.0;
	gdouble      cx = 0.0;
	gdouble      cy = 0.0;
	guint        i;

	for (i = 0; i < n; i++)
	{
		const gdouble *a = points + 2u * i;
		const gdouble *b = points + 2u * ((i + 1u) % n);
		const gdouble  cross = a[0] * b[1] - a[1] * b[0];

		sum += 0.5 * cross;
		cx += (a[0] + b[0]) * cross / 6.0;
		cy += (a[1] + b[1]) * cross / 6.0;
	}
	*area = sum;
	if (!(sum > 1e-8))
		return NULL;
	middle[0] = cx / sum;
	middle[1] = cy / sum;
	mesh = lrg_mesh_data_new ();
	for (i = 0; i < n; i++)
	{
		const gdouble *a = points + 2u * i;
		const gdouble *b = points + 2u * ((i + 1u) % n);
		const gfloat   h = (gfloat) (0.5 * thick);
		const gfloat   at[3] = { (gfloat) (a[0] - middle[0]), (gfloat) (a[1] - middle[1]), h };
		const gfloat   bt[3] = { (gfloat) (b[0] - middle[0]), (gfloat) (b[1] - middle[1]), h };
		const gfloat   al[3] = { at[0], at[1], -h };
		const gfloat   bl[3] = { bt[0], bt[1], -h };
		const gfloat   top[3] = { 0.0f, 0.0f, h };
		const gfloat   low[3] = { 0.0f, 0.0f, -h };

		add_face (mesh, top, at, bt);
		add_face (mesh, low, bl, al);
		add_face (mesh, al, bl, bt);
		add_face (mesh, al, bt, at);
	}
	return mesh;
}

/* A box with its corners knocked about: a chip.  Splinters run out to points, a plug
 * is round. */
LrgMeshData *
_lrg_failure_pieces_make_shape (const LrgFailurePiece *piece,
                                guint64                seed)
{
	static const guint quads[6][4] = { { 0, 2, 3, 1 }, { 4, 5, 7, 6 }, { 0, 1, 5, 4 }, { 2, 6, 7, 3 }, { 0, 4, 6, 2 }, { 1, 3, 7, 5 } };
	LrgMeshData       *mesh;
	gfloat             corner[8][3];
	guint              i;
	guint              k;

	if (piece->kind == LRG_FAILURE_PIECE_PLUG)
	{
		gdouble round[2 * 20];
		gdouble middle[2];
		gdouble area;

		for (i = 0; i < 20; i++)
		{
			round[2u * i] = 0.5 * piece->size[0] * cos (2.0 * G_PI * i / 20.0);
			round[2u * i + 1u] = 0.5 * piece->size[1] * sin (2.0 * G_PI * i / 20.0);
		}
		return _lrg_failure_pieces_make_prism (round, 20, piece->size[2], middle, &area);
	}
	mesh = lrg_mesh_data_new ();
	for (i = 0; i < 8; i++)
	{
		const gdouble much = piece->kind == LRG_FAILURE_PIECE_SPLINTER ? 0.75 : 0.45;

		for (k = 0; k < 3; k++)
		{
			const gdouble side = (i >> k) & 1u ? 0.5 : -0.5;

			corner[i][k] = (gfloat) (side * piece->size[k] * (1.0 - (piece->kind == LRG_FAILURE_PIECE_SPLINTER && k == 0 ? 0.35 : much) * failure_unit (&seed)));
		}
	}
	for (i = 0; i < 6; i++)
	{
		add_face (mesh, corner[quads[i][0]], corner[quads[i][1]], corner[quads[i][2]]);
		add_face (mesh, corner[quads[i][0]], corner[quads[i][2]], corner[quads[i][3]]);
	}
	return mesh;
}

/* ==========================================================================
 * In the level
 * ========================================================================== */

static void
put (const Piece *piece)
{
	const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
	gfloat       matrix[16];

	lrg_math3d_compose_quat (piece->at, piece->turn, one, matrix);
	lrg_entity3d_set_local_matrix (piece->entity, matrix);
}

void
_lrg_failure_pieces_set_solid (FailurePieces *self,
                               gboolean       solid)
{
	self->solid = solid;
}

void
_lrg_failure_pieces_add (FailurePieces     *self,
                         LrgWorld3D        *world,
                         const LrgMeshData *mesh,
                         GObject           *material,
                         const gfloat      *color,
                         const gfloat      *matrix,
                         const gfloat      *size,
                         gdouble            mass,
                         const gfloat      *velocity,
                         const gfloat      *spin,
                         const gchar       *name,
                         guint              most)
{
	g_autoptr(LrgMeshRendererComponent) looks = NULL;
	g_autoptr(LrgAirSurfaceComponent)   surface = NULL;
	Piece                              *piece;
	gfloat                              scale[3];
	gfloat                              middle;

	if (most == 0 || !(mass > 0.0))
		return;
	while (self->pieces.length >= most)
		take_out (g_queue_pop_head (&self->pieces), world);
	piece = g_new0 (Piece, 1);
	piece->mass = mass;
	piece->made = self->made != NULL ? g_object_ref (self->made) : NULL;
	piece->luck = self->n++;
	piece->entity = lrg_entity3d_new_with_name (name);
	lrg_math3d_decompose_quat (matrix, piece->at, piece->turn, scale);
	memcpy (piece->v, velocity, sizeof piece->v);
	memcpy (piece->w, spin, sizeof piece->w);
	piece->half[0] = 0.5f * size[0];
	piece->half[1] = 0.5f * size[1];
	piece->half[2] = 0.5f * size[2];
	middle = MAX (MAX (MIN (size[0], size[1]), MIN (size[1], size[2])), MIN (size[0], size[2]));
	/* a tumbling box shows half of its sides: 1.1 rho c A / 2 m */
	piece->drag = (gfloat) (0.5 * AIR * 1.1 * 0.5 * (size[0] * size[1] + size[1] * size[2] + size[0] * size[2]) / mass);
	piece->body = self->solid || middle >= BODY_SIZE;

	looks = lrg_mesh_renderer_component_new_mesh_data (mesh);
	lrg_mesh_renderer_component_set_color (looks, color[0], color[1], color[2], color[3]);
	if (material != NULL)
		lrg_mesh_renderer_component_set_material (looks, material);
	lrg_entity3d_add_component (piece->entity, LRG_COMPONENT (looks));
	/* no wall for the air */
	surface = lrg_air_surface_component_new (NULL);
	lrg_air_surface_component_set_solid (surface, FALSE);
	lrg_entity3d_add_component (piece->entity, LRG_COMPONENT (surface));
	put (piece);
	if (piece->body)
	{
		g_autoptr(LrgColliderComponent3D) collider = lrg_collider_component3d_new_box (piece->half[0], piece->half[1], MAX (piece->half[2], 0.004f));
		g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);

		if (self->solid)
		{
			gsize                n = 0;
			const gfloat        *p = lrg_mesh_data_get_positions (mesh, &n);
			g_autofree gfloat   *hull = g_new (gfloat, MAX (n, 1u));
			gsize                i;

			/* a hair smaller, so that they begin beside each other */
			for (i = 0; i < n; i++)
				hull[i] = 0.96f * p[i];
			lrg_collider_component3d_set_kind (collider, LRG_COLLIDER3D_CONVEX);
			lrg_collider_component3d_set_mesh_data (collider, hull, (guint) n, NULL, 0);
		}
		lrg_rigid_body_component_set_mass (body, (gfloat) mass);
		lrg_rigid_body_component_set_friction (body, 0.5f);
		lrg_rigid_body_component_set_restitution (body, 0.15f);
		lrg_entity3d_add_component (piece->entity, LRG_COMPONENT (collider));
		lrg_entity3d_add_component (piece->entity, LRG_COMPONENT (body));
		lrg_world3d_add_entity (world, piece->entity);
		lrg_rigid_body_component_set_linear_velocity (body, piece->v);
		lrg_rigid_body_component_set_angular_velocity (body, piece->w);
	}
	else
		lrg_world3d_add_entity (world, piece->entity);
	g_queue_push_tail (&self->pieces, piece);
}

/* It lies on its broad side on what it came to rest on. */
static void
lie_down (Piece        *piece,
          const gfloat *normal,
          const gfloat *on)
{
	gfloat own[3] = { 0.0f, 0.0f, 1.0f };
	gfloat axis[3];
	gfloat now[3];
	gfloat turn[4];
	gfloat out[4];
	gfloat dot;
	guint  k;

	lrg_math3d_quat_rotate_vector (piece->turn, own, now);
	dot = now[0] * normal[0] + now[1] * normal[1] + now[2] * normal[2];
	if (dot < 0.0f)
	{
		for (k = 0; k < 3; k++)
			now[k] = -now[k];
		dot = -dot;
	}
	axis[0] = now[1] * normal[2] - now[2] * normal[1];
	axis[1] = now[2] * normal[0] - now[0] * normal[2];
	axis[2] = now[0] * normal[1] - now[1] * normal[0];
	lrg_math3d_quat_from_axis_angle (axis, acosf (CLAMP (dot, -1.0f, 1.0f)), turn);
	lrg_math3d_quat_multiply (turn, piece->turn, out);
	lrg_math3d_quat_normalize (out, out);
	memcpy (piece->turn, out, sizeof out);
	for (k = 0; k < 3; k++)
		piece->at[k] = on[k] + normal[k] * piece->half[2];
	piece->rests = TRUE;
}

/* m/s: what comes slower hops and lies down as it always did */
#define GLANCES_FROM (5.0f)

/* With the part "ballistics": by the law of two materials that meet at a slant.  FALSE when
 * that does not say what becomes of it, or says that it stays there. */
static gboolean
glance (Piece               *piece,
        LrgWorld3D          *world,
        const LrgBallistics *rules,
        const LrgRayHit     *hit)
{
	g_autoptr(LrgSubstance) struck = piece->made != NULL ? _lrg_glance_find_made (world, hit->body) : NULL;
	const gfloat            own[3] = { 1.0f, 0.0f, 0.0f };
	const gdouble           normal[3] = { hit->normal[0], hit->normal[1], hit->normal[2] };
	LrgGlanceCase           about;
	LrgGlance               what;
	LrgFlight               flight;
	LrgLoad                 load;
	gfloat                  axis[3];
	gdouble                 along;
	gdouble                 across;
	guint                   k;

	if (struck == NULL)
		return FALSE;
	memset (&flight, 0, sizeof flight);
	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_FLAT, piece->mass, 2.0 * sqrtf (piece->half[1] * piece->half[2]), 0.0, 0.0);
	load.length = 2.0 * piece->half[0];
	lrg_math3d_quat_rotate_vector (piece->turn, own, axis);
	flight.load = load;
	flight.luck = piece->luck;
	_lrg_flight_inertia (&load, &along, &across);
	for (k = 0; k < 3; k++)
	{
		flight.way[k] = piece->v[k];
		flight.axis[k] = axis[k];
		flight.momentum[k] = across * piece->w[k];
	}
	flight.load.speed = sqrt (flight_dot (flight.way, flight.way));
	if (!flight_unit (flight.way) || !flight_unit (flight.axis) || !_lrg_glance_case_init_with (&about, &flight.load, piece->made, struck, 0.0))
		return FALSE;
	about.rules = rules;
	about.gravity = 9.81 * MAX (hit->normal[1], 0.0f);
	if (!lrg_flight_glance (&flight, &about, normal, &what, NULL))
		return FALSE;
	piece->luck = flight.luck;
	for (k = 0; k < 3; k++)
	{
		piece->at[k] = hit->point[k] + hit->normal[k] * (piece->half[2] + 1e-4f);
		piece->v[k] = (gfloat) (flight.way[k] * flight.load.speed);
		piece->w[k] = (gfloat) CLAMP (flight.momentum[k] / across, -1e4, 1e4);
	}
	return TRUE;
}

static void
fly (Piece               *piece,
     LrgWorld3D          *world,
     const LrgBallistics *rules,
     LrgDynamicsWorld    *physics,
     gfloat               dt)
{
	const gfloat speed = sqrtf (piece->v[0] * piece->v[0] + piece->v[1] * piece->v[1] + piece->v[2] * piece->v[2]);
	const gfloat slows = 1.0f / (1.0f + piece->drag * speed * dt);
	gfloat       way[3];
	gfloat       far;
	gfloat       angle;
	LrgRayHit    hit;
	guint        k;

	for (k = 0; k < 3; k++)
		piece->v[k] *= slows;
	piece->v[1] -= 9.81f * dt;
	for (k = 0; k < 3; k++)
		way[k] = piece->v[k] * dt;
	far = sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
	if (far > 1e-9f)
	{
		for (k = 0; k < 3; k++)
			way[k] /= far;
		if (lrg_dynamics_world_raycast (physics, piece->at, way, far + piece->half[2], G_MAXUINT32, G_MAXUINT, &hit))
		{
			const gfloat into = piece->v[0] * hit.normal[0] + piece->v[1] * hit.normal[1] + piece->v[2] * hit.normal[2];
			gfloat       left = 0.0f;

			if (rules != NULL && speed > GLANCES_FROM && glance (piece, world, rules, &hit))
				return;
			for (k = 0; k < 3; k++)
			{
				const gfloat along = piece->v[k] - into * hit.normal[k];

				piece->at[k] = hit.point[k] + hit.normal[k] * (piece->half[2] + 1e-4f);
				/* small things hop little and slide less */
				piece->v[k] = 0.55f * along - 0.22f * into * hit.normal[k];
				piece->w[k] *= 0.5f;
				left += piece->v[k] * piece->v[k];
			}
			if (hit.normal[1] > 0.6f && left < 0.25f * 0.25f)
				lie_down (piece, hit.normal, hit.point);
			return;
		}
	}
	for (k = 0; k < 3; k++)
		piece->at[k] += way[k] * far;
	angle = sqrtf (piece->w[0] * piece->w[0] + piece->w[1] * piece->w[1] + piece->w[2] * piece->w[2]);
	if (angle > 1e-4f)
	{
		gfloat turn[4];
		gfloat out[4];

		lrg_math3d_quat_from_axis_angle (piece->w, fmodf (angle * dt, (gfloat) (2.0 * G_PI)), turn);
		lrg_math3d_quat_multiply (turn, piece->turn, out);
		lrg_math3d_quat_normalize (out, out);
		memcpy (piece->turn, out, sizeof out);
	}
}

/* A body has no age, for one that lies somewhere stays; one that fell off the world
 * would fall for ever. */
static gboolean
is_lost (const Piece *piece)
{
	LrgComponent *body = lrg_entity3d_get_component (piece->entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	gfloat        now[3];
	gfloat        v[3] = { 0.0f, 0.0f, 0.0f };
	gfloat        far = 0.0f;
	gfloat        fast = 0.0f;
	guint         k;

	lrg_entity3d_get_world_position (piece->entity, now);
	if (body != NULL)
		lrg_rigid_body_component_get_linear_velocity (LRG_RIGID_BODY_COMPONENT (body), v);
	for (k = 0; k < 3; k++)
	{
		far += (now[k] - piece->at[k]) * (now[k] - piece->at[k]);
		fast += v[k] * v[k];
	}
	return !isfinite (far) || !isfinite (fast) || (far > GONE_FAR * GONE_FAR && fast > GONE_FAST * GONE_FAST);
}

void
_lrg_failure_pieces_step (FailurePieces *self,
                          LrgWorld3D    *world,
                          gdouble        dt)
{
	LrgDynamicsWorld    *physics;
	const LrgBallistics *rules;
	const guint          n = (guint) CLAMP (ceil (dt * 60.0), 1.0, 60.0);
	GList               *l;
	guint                i;

	if (self->pieces.length == 0 || !(dt > 0.0))
		return;
	physics = lrg_world3d_ensure_physics (world);
	if (self->rules == NULL || self->rules_of != lrg_substance_parts_get_generation ())
	{
		g_clear_pointer (&self->rules, lrg_ballistics_unref);
		self->rules = lrg_ballistics_new_for (G_OBJECT (world));
		self->rules_of = lrg_substance_parts_get_generation ();
	}
	rules = lrg_ballistics_is_on (self->rules) ? self->rules : NULL;
	for (l = self->pieces.head; l != NULL; )
	{
		Piece *piece = l->data;
		GList *next = l->next;

		piece->age += dt;
		if (!piece->body && !piece->rests)
		{
			for (i = 0; i < n && !piece->rests; i++)
				fly (piece, world, rules, physics, (gfloat) (MIN (dt, 1.0) / n));
			/* it fell off the world */
			if (!isfinite (piece->at[0] + piece->at[1] + piece->at[2]) || piece->age > 20.0)
			{
				g_queue_delete_link (&self->pieces, l);
				take_out (piece, world);
			}
			else
				put (piece);
		}
		else if (piece->body && is_lost (piece))
		{
			g_queue_delete_link (&self->pieces, l);
			take_out (piece, world);
		}
		l = next;
	}
}
