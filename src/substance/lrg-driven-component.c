/* lrg-driven-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDrivenComponent.
 *
 * What stands out of the nail is a body that does not give: the solver stops a hammer on
 * it as on a rock, which is stable whatever the two weigh.  What the blow really did is
 * worked out afterwards; the hammer then gets the speed it should have, and what the nail
 * stands in the push.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-sound-bus.h"
#include "../core/lrg-math3d.h"
#include "../lrg-log.h"
#include "../physics/lrg-contact-solver.h"
#include "../physics/lrg-dynamics-private.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../scene/lrg-mesh-data.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-driven-component.h"
#include "lrg-failure-net-private.h"
#include "lrg-fastening-component.h"
#include "lrg-make-level-private.h"
#include "lrg-strike-level-private.h"
#include "lrg-strike-private.h"
#include "lrg-substance-library.h"
#include "lrg-substance-parts.h"
#include "lrg-weight-component.h"

#define NEAR_BY (0.6f)       /* m round its head in which it remembers how fast things came */
#define AROUND  (12u)

/* how a body came, before the solver stopped it */
typedef struct
{
	guint   body;
	guint   age;             /* steps since */
	gdouble place[3];        /* of its middle */
	gdouble velocity[3];     /* m/s of that */
	gdouble gains[3];        /* m/s2: an arm leads it round, or it falls */
	gdouble turns[3];        /* rad/s */
	gdouble reach;           /* s: how far it went that way since, at its speed */
	gdouble lags;            /* s: the solver leads it along where it was a step before */
} Coming;

/* a blow that was heard, and happens with the next step */
typedef struct
{
	StrikeMeeting meeting;
	LrgStriker    tool;
	guint         body;
	gdouble       gap;
} Heard;

struct _LrgDrivenComponent
{
	LrgComponent parent_instance;

	gchar       *made_of;
	gchar       *near_guid;
	gchar       *target_guid;
	gchar       *near_name;
	gchar       *far_name;
	gfloat       diameter;
	gfloat       length;
	gfloat       head;             /* below 0: usual */
	gfloat       point;            /* below 0: usual */
	gfloat       hole;
	gfloat       depth;            /* it begins with */
	gfloat       near_thickness;
	gfloat       far_thickness;
	gfloat       edge;
	gfloat       end;
	gboolean     into_end;
	gboolean     holds;
	gboolean     sounds;

	LrgDriven        *driven;
	LrgWorld3D       *world;
	LrgDynamicsWorld *physics;     /* ref, nullable: whose contacts it hears */
	gulong            hears;
	guint             body;
	gfloat            stands_out;  /* m the shape of @body is made for */
	guint             inside[2];   /* bodies it does not touch */
	gboolean          loose;       /* it is out, and a body like any other */
	gfloat            stood[7];    /* loose: place and turn, in its parent, of its entity when it was in */
	GArray           *coming;      /* Coming */
	GArray           *heard;       /* Heard */
	gdouble           gap;         /* m there were still to go when the solver saw the one that is looked at */

	/* the blow it is in, for as long as that lasts: slow motion */
	gdouble           from;        /* m deep it was before */
	gdouble           from_bend;
	gdouble           clock;
	gdouble           lasts;       /* s; 0: none */
	guint             tool;
	gfloat            way[3];
	gfloat            place[3];
	gdouble           speeds[2];   /* m/s the tool comes with at first and at the end */
	gfloat            lies[3];     /* the way it is bent, in its own space */

	gdouble           shown[3];    /* depth, bend and sinking the mesh was made for */
	gboolean          has_mesh;
	LrgFasteningComponent *joint;  /* ref, nullable */
	gboolean          broken;      /* that joint let go: it is not made again */
	gchar            *past;        /* saved, waits for the level */
	gchar            *joint_past;
	gchar            *save_id;
};

static void lrg_driven_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDrivenComponent, lrg_driven_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_driven_component_saveable_init))

enum
{
	PROP_0,
	PROP_MADE_OF,
	PROP_NEAR_GUID,
	PROP_TARGET_GUID,
	PROP_NEAR_MATERIAL,
	PROP_FAR_MATERIAL,
	PROP_DIAMETER,
	PROP_LENGTH,
	PROP_HEAD,
	PROP_POINT,
	PROP_HOLE,
	PROP_DEPTH,
	PROP_NEAR_THICKNESS,
	PROP_FAR_THICKNESS,
	PROP_EDGE_DISTANCE,
	PROP_END_DISTANCE,
	PROP_INTO_END,
	PROP_HOLDS,
	PROP_SOUNDS,
	PROP_BEND,
	PROP_HOME,
	PROP_HOLD,
	N_PROPS
};

enum
{
	SIGNAL_STRUCK,
	SIGNAL_HOME,
	SIGNAL_OUT,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

static void
heard_clear (gpointer data)
{
	_lrg_strike_meeting_clear (&((Heard *) data)->meeting);
}

/* ==========================================================================
 * What it stands in
 * ========================================================================== */

/* The thing of @guid; without one the nearest above it that says what it is made of.
 * NULL: the level. */
static LrgEntity3D *
find_near (LrgDrivenComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgEntity3D *it;

	if (self->near_guid != NULL && *self->near_guid != '\0')
		return self->world != NULL ? lrg_world3d_find_by_guid (self->world, self->near_guid) : NULL;
	for (it = lrg_entity3d_get_parent (entity); it != NULL; it = lrg_entity3d_get_parent (it))
		if (lrg_entity3d_get_component (it, LRG_TYPE_WEIGHT_COMPONENT) != NULL || _lrg_make_body_of (it) != LRG_PHYSICS_NO_BODY)
			return it;
	return NULL;
}

static LrgEntity3D *
find_far (LrgDrivenComponent *self)
{
	return self->world != NULL && self->target_guid != NULL && *self->target_guid != '\0' ? lrg_world3d_find_by_guid (self->world, self->target_guid) : NULL;
}

static LrgStuff *
stuff_of (const gchar *name,
          LrgEntity3D *entity)
{
	LrgStuff *stuff = name != NULL && *name != '\0' ? lrg_stuff_find (name) : NULL;
	gdouble   state[4];

	if (stuff == NULL)
		stuff = _lrg_make_stuff_of (entity);
	if (stuff == NULL)
		stuff = lrg_stuff_find ("pine");
	if (stuff == NULL)
		stuff = lrg_stuff_new ();
	if (_lrg_make_read_condition (entity, &state[0], &state[1], &state[2], &state[3]))
	{
		lrg_stuff_set_state (stuff, state[0], state[1], state[2]);
		if (isfinite (state[3]))
			lrg_stuff_set_rot (stuff, state[3]);
	}
	return stuff;
}

/* whether something that does not move is behind a body */
static gboolean
lies_on_ground (LrgDrivenComponent *self,
                guint               body)
{
	g_autoptr(GArray) touching = g_array_new (FALSE, FALSE, sizeof (guint));
	guint             i;

	_lrg_world3d_physics_body_contacts (self->world, body, touching);
	for (i = 0; i < touching->len; i++)
	{
		LrgDynamicsBodyKind kind = LRG_DYNAMICS_BODY_DYNAMIC;

		if (g_array_index (touching, guint, i) != self->body && lrg_dynamics_world_get_body_kind (self->physics, g_array_index (touching, guint, i), &kind, NULL) && kind == LRG_DYNAMICS_BODY_STATIC)
			return TRUE;
	}
	return FALSE;
}

/* The nail as it is now in what is there now: wet wood and rotten wood are others than
 * they were. */
static void
make_driven (LrgDrivenComponent *self)
{
	LrgEntity3D         *near = find_near (self);
	LrgEntity3D         *far = find_far (self);
	const guint          body = near != NULL ? _lrg_make_body_of (near) : LRG_PHYSICS_NO_BODY;
	g_autoptr(LrgStuff)  own = lrg_stuff_find (self->made_of != NULL && *self->made_of != '\0' ? self->made_of : "nail-wire");
	g_autoptr(LrgStuff)  first = stuff_of (self->near_name, near);
	g_autoptr(LrgDriven) next = NULL;

	if (own == NULL)
		own = lrg_stuff_new ();
	next = lrg_driven_new (own, self->diameter, self->length);
	(void) lrg_driven_set_number (next, "head", self->head >= 0.0f ? self->head : NAN);
	(void) lrg_driven_set_number (next, "point", self->point >= 0.0f ? self->point : NAN);
	(void) lrg_driven_set_number (next, "hole", self->hole);
	(void) lrg_driven_set_number (next, "edge-distance", self->edge);
	(void) lrg_driven_set_number (next, "end-distance", self->end);
	(void) lrg_driven_add_layer (next, first, self->near_thickness, self->into_end && far == NULL);
	if (far != NULL || (self->far_name != NULL && *self->far_name != '\0'))
	{
		g_autoptr(LrgStuff) second = stuff_of (self->far_name, far);

		(void) lrg_driven_add_layer (next, second, self->far_thickness, self->into_end);
	}
	lrg_driven_set_thing (next, G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self))));
	/* what the board weighs is behind the nail, unless it lies on something */
	if (body != LRG_PHYSICS_NO_BODY && self->physics != NULL)
	{
		LrgDynamicsBodyKind kind = LRG_DYNAMICS_BODY_STATIC;

		if (lrg_dynamics_world_get_body_kind (self->physics, body, &kind, NULL) && kind == LRG_DYNAMICS_BODY_DYNAMIC && !lies_on_ground (self, body))
			(void) lrg_driven_set_number (next, "mass", lrg_dynamics_world_get_mass (self->physics, body));
	}
	/* it stays the same object: somebody may be looking at it */
	if (self->driven != NULL)
		_lrg_driven_become (self->driven, next);
	else
	{
		lrg_driven_set_depth (next, self->depth);
		self->driven = g_steal_pointer (&next);
	}
}

static void
read_past (LrgDrivenComponent *self)
{
	g_autoptr(LrgStateBuffer) buffer = NULL;
	g_autoptr(GError)         error = NULL;

	if (self->past == NULL || self->driven == NULL)
		return;
	buffer = _lrg_make_from_text (self->past);
	if (!lrg_driven_load_state (self->driven, buffer, &error))
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a nail was saved otherwise: %s", error->message);
	else
	{
		guint k;

		self->broken = lrg_state_buffer_read_boolean (buffer);
		for (k = 0; k < 3; k++)
		{
			const gfloat side = lrg_state_buffer_read_float (buffer);

			self->lies[k] = isfinite (side) ? CLAMP (side, -1.0f, 1.0f) : 0.0f;
		}
	}
	self->lasts = 0.0;
	g_clear_pointer (&self->past, g_free);
}

/* As it is at first, but the same object. */
static void
make_anew (LrgDrivenComponent *self)
{
	g_autoptr(LrgDriven)      was = g_steal_pointer (&self->driven);
	g_autoptr(LrgStateBuffer) buffer = NULL;

	memset (self->lies, 0, sizeof self->lies);
	if (was == NULL || self->world == NULL)
		return;
	make_driven (self);
	buffer = lrg_state_buffer_new ();
	lrg_driven_save_state (self->driven, buffer);
	_lrg_driven_become (was, self->driven);
	if (lrg_driven_load_state (was, buffer, NULL))
	{
		g_object_unref (self->driven);
		self->driven = g_steal_pointer (&was);
	}
}

/* ==========================================================================
 * How it looks
 * ========================================================================== */

static void
turn_about (const gfloat *axis,
            gdouble       angle,
            const gfloat *in,
            gfloat       *out)
{
	gfloat q[4];

	lrg_math3d_quat_from_axis_angle (axis, (gfloat) angle, q);
	lrg_math3d_quat_rotate_vector (q, in, out);
}

/* a ring of @r at @y along the nail, bent by what of @bend is above the wood */
static guint
add_ring (LrgMeshData  *mesh,
          gdouble       y,
          gdouble       r,
          gdouble       bend,
          const gfloat *axis,
          gdouble       elbow)
{
	const guint first = lrg_mesh_data_get_n_vertices (mesh);
	/* it turns over the first two diameters, not in a point */
	const gdouble part = y > 0.0 ? MIN (y / elbow, 1.0) : 0.0;
	const gdouble turned = bend * part;
	/* along the arc: sum of its little steps */
	const gdouble radius = bend > 1e-4 ? elbow / bend : 0.0;
	guint         i;

	for (i = 0; i < AROUND; i++)
	{
		const gdouble a = 2.0 * G_PI * i / AROUND;
		const gfloat  flat[3] = { (gfloat) (r * cos (a)), 0.0f, (gfloat) (r * sin (a)) };
		const gfloat  up[3] = { 0.0f, 1.0f, 0.0f };
		gfloat        p[3];
		gfloat        tip[3];
		gfloat        side[3];

		/* the way it leans: axis x up */
		side[0] = axis[1] * up[2] - axis[2] * up[1];
		side[1] = axis[2] * up[0] - axis[0] * up[2];
		side[2] = axis[0] * up[1] - axis[1] * up[0];
		turn_about (axis, turned, flat, p);
		turn_about (axis, bend, up, tip);
		if (y <= 0.0 || radius <= 0.0)
			p[1] += (gfloat) y;
		else
		{
			const gdouble far = y - part * elbow;

			p[0] += (gfloat) (side[0] * radius * (1.0 - cos (turned)) + tip[0] * far);
			p[1] += (gfloat) (radius * sin (turned) + tip[1] * far);
			p[2] += (gfloat) (side[2] * radius * (1.0 - cos (turned)) + tip[2] * far);
		}
		(void) lrg_mesh_data_add_vertex (mesh, p[0], p[1], p[2]);
	}
	return first;
}

static void
add_sides (LrgMeshData *mesh,
           guint        low,
           guint        high)
{
	guint i;

	for (i = 0; i < AROUND; i++)
	{
		const guint next = (i + 1u) % AROUND;

		lrg_mesh_data_add_triangle (mesh, low + i, high + i, high + next);
		lrg_mesh_data_add_triangle (mesh, low + i, high + next, low + next);
	}
}

/* depth and bend as they are at this moment of a blow */
static void
present (LrgDrivenComponent *self,
         gdouble            *depth,
         gdouble            *bend)
{
	const gdouble t = self->lasts > 0.0 ? MIN (self->clock / self->lasts, 1.0) : 1.0;
	/* it slows down evenly */
	const gdouble part = 1.0 - (1.0 - t) * (1.0 - t);

	*depth = lrg_driven_get_depth (self->driven);
	*bend = lrg_driven_get_bend (self->driven);
	if (t < 1.0)
	{
		*depth = self->from + part * (*depth - self->from);
		*bend = self->from_bend + part * (*bend - self->from_bend);
	}
}

static void
show (LrgDrivenComponent *self)
{
	LrgEntity3D            *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent           *looks = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	const gdouble           d = lrg_driven_get_number (self->driven, "diameter");
	const gdouble           head = lrg_driven_get_number (self->driven, "head");
	const gdouble           point = MIN (lrg_driven_get_number (self->driven, "point"), 0.5 * self->length);
	const gdouble           sunk = _lrg_driven_get_sunk (self->driven);
	const gdouble           thick = head > d ? 0.35 * d : 0.0;
	const gdouble           elbow = 2.0 * d;
	const gfloat            axis[3] = { self->lies[2], 0.0f, -self->lies[0] };
	g_autoptr(LrgMeshData)  mesh = NULL;
	gdouble                 depth;
	gdouble                 bend;
	gdouble                 top;
	guint                   ring;
	guint                   next;
	guint                   i;

	present (self, &depth, &bend);
	if (self->has_mesh && depth == self->shown[0] && bend == self->shown[1] && sunk == self->shown[2])
		return;
	self->shown[0] = depth;
	self->shown[1] = bend;
	self->shown[2] = sunk;
	if (looks == NULL)
	{
		g_autoptr(LrgMeshRendererComponent) made = NULL;

		/* somebody who only counts needs no picture; whoever wants another gives one */
		made = lrg_mesh_renderer_component_new ();
		lrg_mesh_renderer_component_set_color (made, 0.55f, 0.56f, 0.58f, 1.0f);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (made));
		looks = LRG_COMPONENT (made);
	}
	mesh = lrg_mesh_data_new ();
	top = lrg_driven_is_snapped (self->driven) ? MIN (0.5 * d, self->length - depth) : self->length - depth - sunk;
	/* its point, a cone; its shank; round the elbow; its head */
	ring = add_ring (mesh, -depth, 0.02 * d, bend, axis, elbow);
	next = add_ring (mesh, MIN (point - depth, top), 0.5 * d, bend, axis, elbow);
	add_sides (mesh, ring, next);
	ring = next;
	if (top > 0.0)
	{
		next = add_ring (mesh, MIN (MAX (point - depth, 0.0), top), 0.5 * d, bend, axis, elbow);
		add_sides (mesh, ring, next);
		ring = next;
		for (i = 1; i <= 6 && bend > 0.0; i++)
		{
			const gdouble y = elbow * i / 6.0;

			if (y <= point - depth || y >= top)
				continue;
			next = add_ring (mesh, y, 0.5 * d, bend, axis, elbow);
			add_sides (mesh, ring, next);
			ring = next;
		}
	}
	next = add_ring (mesh, top, 0.5 * d, bend, axis, elbow);
	add_sides (mesh, ring, next);
	if (thick > 0.0 && !lrg_driven_is_snapped (self->driven))
	{
		ring = add_ring (mesh, top, 0.5 * d, bend, axis, elbow);
		next = add_ring (mesh, top, 0.5 * head, bend, axis, elbow);
		add_sides (mesh, ring, next);
		ring = add_ring (mesh, top, 0.5 * head, bend, axis, elbow);
		next = add_ring (mesh, top + thick, 0.5 * head, bend, axis, elbow);
		add_sides (mesh, ring, next);
		top += thick;
		ring = add_ring (mesh, top, 0.5 * head, bend, axis, elbow);
	}
	else
		ring = add_ring (mesh, top, 0.5 * d, bend, axis, elbow);
	next = add_ring (mesh, top, 1e-6, bend, axis, elbow);
	add_sides (mesh, ring, next);
	lrg_mesh_data_compute_normals (mesh, 40.0f);
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (looks), mesh);
	self->has_mesh = TRUE;
}

/* ==========================================================================
 * Its body
 * ========================================================================== */

static void
drop_body (LrgDrivenComponent *self)
{
	if (self->body != LRG_PHYSICS_NO_BODY && self->physics != NULL)
	{
		if (self->world != NULL)
			_lrg_world3d_physics_unmap_body (self->world, self->body);
		(void) lrg_dynamics_world_remove_body (self->physics, self->body, NULL);
	}
	self->body = LRG_PHYSICS_NO_BODY;
	self->inside[0] = self->inside[1] = LRG_PHYSICS_NO_BODY;
}

/* Out, as long as it is, and as heavy: from there on it falls. */
static void
make_loose_body (LrgDrivenComponent *self)
{
	LrgEntity3D               *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const gdouble              d = self->diameter;
	g_autoptr(LrgStuff)        own = lrg_stuff_find (self->made_of != NULL && *self->made_of != '\0' ? self->made_of : "nail-wire");
	const gdouble              density = own != NULL ? make_within (lrg_stuff_ask_or (own, "density", 7850.0), 1.0, 1e5) : 7850.0;
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_cylinder (0.5f * (gfloat) d, 0.5f * self->length);
	gfloat                     position[3];
	gfloat                     rotation[4];
	const gfloat               middle[3] = { 0.0f, 0.5f * self->length, 0.0f };

	lrg_entity3d_transform_point (entity, middle, position);
	lrg_entity3d_get_world_rotation (entity, rotation);
	drop_body (self);
	if (lrg_dynamics_world_add_body (self->physics, shape, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) (0.25 * G_PI * d * d * self->length * density), position, rotation, &self->body, NULL))
		_lrg_world3d_physics_map_body (self->world, self->body, entity);
	else
		self->body = LRG_PHYSICS_NO_BODY;
}

/* where its entity is in its parent, for when it is put back there by a save */
static void
remember_place (LrgDrivenComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	lrg_entity3d_get_position (entity, self->stood);
	lrg_entity3d_get_rotation (entity, self->stood + 3);
}

/* m its body goes on below the surface */
static gdouble
root_of (LrgDrivenComponent *self)
{
	return 2.0 * MAX (lrg_driven_get_number (self->driven, "head"), (gdouble) self->diameter);
}

/* the middle of its body, and how long that is: what stands out with its head, and a root */
static gfloat
find_pose (LrgDrivenComponent *self,
           gfloat             *position,
           gfloat             *rotation)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const gfloat  axis[3] = { self->lies[2], 0.0f, -self->lies[0] };
	const gfloat  up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat        turned[3];
	gfloat        lean[4];
	gfloat        world[4];
	gfloat        middle[3];
	gdouble       depth;
	gdouble       bend;
	gdouble       out;
	gdouble       foot;
	guint         k;

	present (self, &depth, &bend);
	out = lrg_driven_is_snapped (self->driven) ? 0.0 : self->length - depth;
	out = MAX (out - _lrg_driven_get_sunk (self->driven), 0.0) + MAX (0.35 * self->diameter, 0.001);
	turn_about (axis, bend, up, turned);
	/* it goes on a little in the wood, where nothing touches it: a disc that is flatter than
	 * it is wide is hard to hit */
	foot = root_of (self);
	for (k = 0; k < 3; k++)
		middle[k] = 0.5f * (gfloat) (out - foot) * turned[k];
	lrg_entity3d_transform_point (entity, middle, position);
	lrg_entity3d_get_world_rotation (entity, world);
	lrg_math3d_quat_from_axis_angle (axis, (gfloat) bend, lean);
	lrg_math3d_quat_multiply (world, lean, rotation);
	return (gfloat) (out + foot);
}

static LrgPhysicsShape *
make_shape (LrgDrivenComponent *self,
            gfloat              out)
{
	const gfloat r = 0.5f * (gfloat) MAX (lrg_driven_get_number (self->driven, "head"), self->diameter);

	return lrg_physics_shape_new_cylinder (MAX (r, 5e-4f), MAX (0.5f * out, 2.5e-4f));
}

static void
on_contact (LrgDynamicsWorld   *dynamics,
            LrgDynamicsContact *contact,
            LrgDrivenComponent *self)
{
	Heard        heard;
	LrgEntity3D *tool;

	if (self->loose || self->driven == NULL || self->world == NULL || (contact->body_a != self->body && contact->body_b != self->body) || self->heard->len >= 8 || self->lasts > 0.0
	    || _lrg_failure_net_is_guest (self->world))
		return;
	memset (&heard, 0, sizeof heard);
	heard.body = contact->body_a == self->body ? contact->body_b : contact->body_a;
	tool = lrg_world3d_find_body_entity (self->world, heard.body);
	if (tool == NULL)
		return;
	make_driven (self);
	self->gap = heard.gap = CLAMP (-contact->depth, 0.0f, 1.0f);
	if (!_lrg_strike_meet (self->world, dynamics, contact, self->body, &heard.meeting) || heard.meeting.strike == NULL)
	{
		_lrg_strike_meeting_clear (&heard.meeting);
		return;
	}
	/* the tool as it was for that */
	heard.tool = *_lrg_strike_peek_striker (heard.meeting.strike, 0);
	g_array_append_val (self->heard, heard);
}

static void
listen_to (LrgDrivenComponent *self,
           LrgDynamicsWorld   *physics)
{
	if (physics == self->physics)
		return;
	drop_body (self);
	if (self->physics != NULL && self->hears != 0)
	{
		g_signal_handler_disconnect (self->physics, self->hears);
		lrg_dyn_world_unwatch_coming (self->physics, (LrgDynMissedFunc) on_contact, self);
	}
	self->hears = 0;
	g_array_set_size (self->heard, 0);
	g_array_set_size (self->coming, 0);
	g_set_object (&self->physics, physics);
	if (physics != NULL)
	{
		self->hears = g_signal_connect (physics, "contact-added", G_CALLBACK (on_contact), self);
		lrg_dyn_world_watch_coming (physics, (LrgDynMissedFunc) on_contact, self);
	}
}

/* It is inside of what it stands in, whose bodies may come later than it, or anew. */
static void
pass_through (LrgDrivenComponent *self)
{
	LrgEntity3D *beside[2] = { find_near (self), find_far (self) };
	guint        i;

	for (i = 0; i < 2; i++)
	{
		const guint other = beside[i] != NULL ? _lrg_make_body_of (beside[i]) : LRG_PHYSICS_NO_BODY;

		if (other == self->inside[i])
			continue;
		self->inside[i] = other;
		if (other != LRG_PHYSICS_NO_BODY)
			(void) lrg_dynamics_world_set_collision_between (self->physics, self->body, other, FALSE, NULL);
	}
}

/* its body where it is seen, moved there within the step so that what lies on it follows */
static void
place_body (LrgDrivenComponent *self,
            gfloat              dt)
{
	gfloat                     position[3];
	gfloat                     rotation[4];
	const gfloat               out = find_pose (self, position, rotation);
	g_autoptr(LrgPhysicsShape) shape = NULL;
	g_autoptr(GError)          error = NULL;
	LrgEntity3D               *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	if (self->body == LRG_PHYSICS_NO_BODY)
	{
		shape = make_shape (self, out);
		if (!lrg_dynamics_world_add_body (self->physics, shape, LRG_DYNAMICS_BODY_KINEMATIC, 0.0f, position, rotation, &self->body, &error))
		{
			g_debug ("driven3d: %s", error->message);
			self->body = LRG_PHYSICS_NO_BODY;
			return;
		}
		self->stands_out = out;
		lrg_dynamics_world_set_user_data (self->physics, self->body, (guint64) (guintptr) entity);
		_lrg_world3d_physics_map_body (self->world, self->body, entity);
		pass_through (self);
		return;
	}
	pass_through (self);
	if (fabsf (out - self->stands_out) > 1e-6f)
	{
		shape = make_shape (self, out);
		(void) lrg_dynamics_world_set_shape (self->physics, self->body, shape, NULL);
		self->stands_out = out;
	}
	(void) lrg_dynamics_world_move_kinematic (self->physics, self->body, position, rotation, MAX (dt, 1e-5f), NULL);
}

/* ==========================================================================
 * Blows
 * ========================================================================== */

/* where its head is and the way it is driven, in the world */
static void
find_head (LrgDrivenComponent *self,
           gfloat             *head,
           gfloat             *axis)
{
	gfloat       rotation[4];
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat       turned[3];
	gfloat       out = find_pose (self, head, rotation);
	guint        k;

	lrg_math3d_quat_rotate_vector (rotation, up, turned);
	for (k = 0; k < 3; k++)
		head[k] += 0.5f * out * turned[k];
	/* what is in the wood is straight: that is the way it goes */
	lrg_entity3d_get_world_rotation (lrg_component_get_entity (LRG_COMPONENT (self)), rotation);
	lrg_math3d_quat_rotate_vector (rotation, up, turned);
	for (k = 0; k < 3; k++)
		axis[k] = -turned[k];
}

/* how far beside its middle the face of @tool ends before it: 0 while it covers it */
static gdouble
find_offset (LrgDrivenComponent *self,
             LrgEntity3D        *tool,
             const gfloat       *head,
             const gfloat       *way)
{
	const guint      body = tool != NULL ? _lrg_make_body_of (tool) : LRG_PHYSICS_NO_BODY;
	LrgPhysicsShape *shape = body != LRG_PHYSICS_NO_BODY && self->physics != NULL ? lrg_dynamics_world_get_shape (self->physics, body) : NULL;
	gfloat           at[3];
	gfloat           turn[4];
	gfloat           d[3];
	gfloat           local[3];
	gfloat           into[3];
	gfloat           low[3];
	gfloat           high[3];
	gdouble          over = 0.0;
	guint            face = 0;
	guint            k;

	if (shape == NULL || lrg_physics_shape_get_kind (shape) != LRG_PHYSICS_SHAPE_KIND_BOX)
		return 0.0;
	(void) lrg_dynamics_world_get_position (self->physics, body, at, NULL);
	(void) lrg_dynamics_world_get_orientation (self->physics, body, turn, NULL);
	for (k = 0; k < 3; k++)
	{
		d[k] = head[k] - at[k];
		turn[k] = -turn[k];
	}
	lrg_math3d_quat_rotate_vector (turn, d, local);
	lrg_math3d_quat_rotate_vector (turn, way, into);
	lrg_physics_shape_get_local_bounds (shape, low, high);
	for (k = 1; k < 3; k++)
		if (fabsf (into[k]) > fabsf (into[face]))
			face = k;
	for (k = 0; k < 3; k++)
		if (k != face)
			over = MAX (over, MAX ((gdouble) low[k] - local[k], (gdouble) local[k] - high[k]));
	return MIN (MAX (over, 0.0), 0.5 * lrg_driven_get_number (self->driven, "head"));
}

/* the friction of what strikes it */
static void
find_grip (LrgDrivenComponent *self,
           const LrgStriker   *other)
{
	LrgSubstanceLibrary         *library = lrg_substance_library_get_default ();
	LrgSubstance                *own = lrg_substance_library_get (library, self->made_of != NULL && *self->made_of != '\0' ? self->made_of : "nail-wire", NULL);
	g_autoptr(LrgSubstancePair)  pair = NULL;

	if (own == NULL || other->ask != (LrgSubstanceAskFunc) lrg_substance_ask || other->substance == NULL)
		return;
	pair = lrg_substance_library_get_pair (library, own, LRG_SUBSTANCE (other->substance));
	if (pair != NULL)
		(void) lrg_driven_set_number (self->driven, "grip", lrg_substance_pair_get_friction_at_rest (pair, 0.0, NAN));
}

/* s it would have taken to get from where it was looked at to @position */
static gdouble
gone_since (const Coming *coming,
            const gfloat *position)
{
	gdouble way = 0.0;
	guint   k;

	for (k = 0; k < 3; k++)
		way += (position[k] - coming->place[k]) * coming->velocity[k];
	return way / MAX (coming->velocity[0] * coming->velocity[0] + coming->velocity[1] * coming->velocity[1] + coming->velocity[2] * coming->velocity[2], 1e-9);
}

/* m/s of @coming at @point as it was when it got there: a hammer on an arm turns by some
 * degrees in a step, and that counts for a nail.  It has gone as far since as its middle
 * has. */
static void
come_with (LrgDrivenComponent *self,
           const Coming       *coming,
           const gfloat       *point,
           gdouble            *out)
{
	LrgSolverBody now;
	gdouble       since = 0.0;
	const gdouble speed = make_length (coming->velocity);
	guint         k;

	memcpy (out, coming->velocity, 3u * sizeof *out);
	if (!lrg_dynamics_world_get_solver_body (self->physics, coming->body, &now, NULL))
		return;
	if (speed > 1e-3)
		/* sent back before it touched: it would have gone on for the rest of the way */
		since = CLAMP (MAX (gone_since (coming, now.position), coming->reach) + self->gap / speed, 0.0, 0.05);
	for (k = 0; k < 3; k++)
	{
		const guint i = (k + 1u) % 3u;
		const guint j = (k + 2u) % 3u;

		out[k] += coming->gains[k] * (since + coming->lags) + coming->turns[i] * (point[j] - coming->place[j] - coming->velocity[j] * since)
		          - coming->turns[j] * (point[i] - coming->place[i] - coming->velocity[i] * since);
	}
}

/* The blow of @other that goes along @velocity: how far aslant, which way it bends. */
static LrgStrike *
strike_with (LrgDrivenComponent *self,
             const LrgStriker   *other,
             LrgEntity3D        *tool,
             const gdouble      *velocity,
             const gfloat       *way,
             gdouble             speed,
             gboolean            happens)
{
	gfloat  head[3];
	gfloat  axis[3];
	gfloat  side[3];
	gfloat  turn[4];
	gfloat  local[3];
	gdouble along = 0.0;
	gdouble all = 0.0;
	gdouble pushed = 0.0;
	gdouble lean;
	gdouble length;
	guint   k;

	find_head (self, head, axis);
	find_grip (self, other);
	for (k = 0; k < 3; k++)
	{
		along += velocity[k] * axis[k];
		all += velocity[k] * velocity[k];
		pushed += way[k] * axis[k];
	}
	all = sqrt (all);
	lean = all > 1e-9 ? acos (CLAMP (along / all, -1.0, 1.0)) : 0.0;
	/* it was not its head that was hit: that pushes it over, and nothing has to rub */
	if (pushed < 0.5)
	{
		lean = MAX (lean, acos (CLAMP (pushed, 0.0, 1.0)));
		(void) lrg_driven_set_number (self->driven, "grip", 10.0);
	}
	lean = MIN (lean, 0.5 * G_PI);
	g_debug ("driven3d: %.2f m/s, %.3g kg, %.1f degrees aslant, pushed %.2f along itself, %.2g m beside its middle, %.1f mm stand out", speed, other->mass, lean * 180.0 / G_PI, pushed, find_offset (self, tool, head, way),
	         1e3 * lrg_driven_get_free_length (self->driven));
	if (!happens)
		return _lrg_driven_try (self->driven, other, speed, lean, find_offset (self, tool, head, way));
	/* the way its head is taken along, in its own space */
	if (lrg_driven_get_bend (self->driven) < 1e-3)
	{
		for (k = 0; k < 3; k++)
			side[k] = (gfloat) (velocity[k] - along * axis[k]);
		lrg_entity3d_get_world_rotation (lrg_component_get_entity (LRG_COMPONENT (self)), turn);
		for (k = 0; k < 3; k++)
			turn[k] = -turn[k];
		lrg_math3d_quat_rotate_vector (turn, side, local);
		length = hypot (local[0], local[2]);
		self->lies[0] = length > 1e-6 ? (gfloat) (local[0] / length) : 1.0f;
		self->lies[1] = 0.0f;
		self->lies[2] = length > 1e-6 ? (gfloat) (local[2] / length) : 0.0f;
	}
	return lrg_driven_strike (self->driven, other, speed, lean, find_offset (self, tool, head, way));
}

void
_lrg_driven_component_get_head (LrgEntity3D *entity,
                                gfloat      *out)
{
	LrgDrivenComponent *self = LRG_DRIVEN_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_DRIVEN_COMPONENT));
	gfloat              axis[3];

	if (self == NULL)
		return;
	if (self->driven == NULL)
		make_driven (self);
	find_head (self, out, axis);
}

gboolean
_lrg_driven_component_strike_as (LrgEntity3D      *entity,
                                 const LrgStriker *other,
                                 LrgEntity3D      *tool,
                                 const gfloat     *point,
                                 const gfloat     *way,
                                 gdouble           speed,
                                 gboolean          happens,
                                 LrgStrike       **out)
{
	LrgDrivenComponent *self = LRG_DRIVEN_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_DRIVEN_COMPONENT));
	const guint         body = tool != NULL ? _lrg_make_body_of (tool) : LRG_PHYSICS_NO_BODY;
	gdouble             velocity[3];
	guint               i;
	guint               k;

	if (self == NULL || self->loose || self->world == NULL)
		return FALSE;
	if (happens && _lrg_failure_net_is_guest (self->world))
		return FALSE;
	if (self->driven == NULL || happens)
		make_driven (self);
	for (k = 0; k < 3; k++)
		velocity[k] = way[k];
	/* who moves it by hand says the way; the solver has stopped the others by now */
	for (i = 0; !happens && i < self->coming->len; i++)
		if (g_array_index (self->coming, Coming, i).body == body)
			come_with (self, &g_array_index (self->coming, Coming, i), point, velocity);
	if (!happens)
	{
		*out = strike_with (self, other, tool, velocity, way, speed, FALSE);
		return TRUE;
	}
	*out = lrg_driven_component_strike (self, other, way, speed);
	return *out != NULL;
}

/* a board that is struck by a nail: as loud as the force and as sharp as it is short */
static void
sound_of (LrgDrivenComponent *self,
          const LrgStrike    *strike)
{
	LrgEntity3D         *near = find_near (self);
	LrgAirSoundBus      *bus = lrg_air_sound_bus_get (self->world);
	g_autoptr(LrgStuff)  stuff = NULL;
	g_autofree gfloat   *force = NULL;
	LrgSoundingPlate     plate;
	gfloat               head[3];
	gfloat               axis[3];
	gdouble              loudness;
	const gdouble        time = CLAMP (lrg_strike_get_time (strike), 2e-4, 0.02);
	guint                n = (guint) (time * LRG_AIR_PULSE_RATE) + 2u;
	guint                i;

	loudness = lrg_substance_part_get_setting (G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self))), STRIKE_PART, "loudness");
	/* a sound takes most of a millisecond to be made: not for nobody */
	if (!self->sounds || !(loudness > 0.0) || !g_signal_has_handler_pending (bus, g_signal_lookup ("sound", LRG_TYPE_AIR_SOUND_BUS), 0, TRUE))
		return;
	stuff = stuff_of (self->near_name, near);
	find_head (self, head, axis);
	lrg_sounding_plate_init (&plate, stuff, 0.8, 0.3, MAX (self->near_thickness, 0.002f));
	force = g_new0 (gfloat, n);
	/* it is there within a tenth of a millisecond, and falls as the hammer slows down */
	for (i = 0; i + 1u < n; i++)
	{
		const gdouble t = (gdouble) i / LRG_AIR_PULSE_RATE;

		force[i] = (gfloat) (loudness * lrg_strike_get_force (strike) * (1.0 - exp (-t / 5e-5)) * MAX (1.0 - t / time, 0.0));
	}
	_lrg_make_emit (self->world, lrg_sounding_plate_strike (&plate, force, n, head, lrg_world3d_get_fixed_time (self->world)));
}

/* it happened: tells whoever listens */
static void
tell (LrgDrivenComponent *self,
      const LrgStrike    *strike,
      gboolean            was_home)
{
	sound_of (self, strike);
	g_signal_emit (self, signals[SIGNAL_STRUCK], 0, strike);
	if (!was_home && self->driven != NULL && lrg_driven_is_home (self->driven))
		g_signal_emit (self, signals[SIGNAL_HOME], 0);
}

LrgStrike *
lrg_driven_component_strike (LrgDrivenComponent *self,
                             const LrgStriker   *striker,
                             const gfloat       *direction,
                             gdouble             speed)
{
	gdouble    velocity[3];
	LrgStrike *strike;
	gboolean   was_home;
	guint      k;

	g_return_val_if_fail (LRG_IS_DRIVEN_COMPONENT (self) && striker != NULL && direction != NULL, NULL);
	if (self->world == NULL || self->loose || !lrg_substance_part_is_on (G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self))), STRIKE_PART) || _lrg_failure_net_is_guest (self->world))
		return NULL;
	make_driven (self);
	was_home = lrg_driven_is_home (self->driven);
	for (k = 0; k < 3; k++)
		velocity[k] = direction[k];
	self->from = lrg_driven_get_depth (self->driven);
	self->from_bend = lrg_driven_get_bend (self->driven);
	strike = strike_with (self, striker, NULL, velocity, direction, speed, TRUE);
	self->clock = 0.0;
	self->lasts = lrg_strike_get_time (strike);
	self->tool = LRG_PHYSICS_NO_BODY;
	tell (self, strike, was_home);
	return strike;
}

/* What was heard in the last step happens: @heard.meeting was only a look at it. */
static void
take_blow (LrgDrivenComponent *self,
           Heard              *heard)
{
	LrgEntity3D          *tool = lrg_world3d_find_body_entity (self->world, heard->body);
	LrgEntity3D          *near = find_near (self);
	g_autoptr(LrgStrike)  strike = NULL;
	gdouble               velocity[3];
	gboolean              was_home;
	guint                 i;
	guint                 k;

	if (tool == NULL)
		return;
	was_home = lrg_driven_is_home (self->driven);
	self->gap = heard->gap;
	for (k = 0; k < 3; k++)
		velocity[k] = -heard->meeting.way[k];
	for (i = 0; i < self->coming->len; i++)
		if (g_array_index (self->coming, Coming, i).body == heard->body)
			come_with (self, &g_array_index (self->coming, Coming, i), heard->meeting.point, velocity);
	for (k = 0; k < 3; k++)
	{
		self->way[k] = -heard->meeting.way[k];
		self->place[k] = heard->meeting.point[k];
	}
	self->from = lrg_driven_get_depth (self->driven);
	self->from_bend = lrg_driven_get_bend (self->driven);
	strike = strike_with (self, &heard->tool, tool, velocity, self->way, heard->meeting.speed, TRUE);
	self->clock = 0.0;
	self->lasts = lrg_strike_get_time (strike);
	self->tool = heard->body;
	self->speeds[0] = heard->meeting.speed;
	self->speeds[1] = lrg_strike_get_speed_after (strike);
	lrg_dyn_world_forget_coming (self->physics, self->body, heard->body);
	/* what the nail stands in gets the push */
	if (near != NULL)
	{
		const guint         body = _lrg_make_body_of (near);
		LrgDynamicsBodyKind kind = LRG_DYNAMICS_BODY_STATIC;
		gfloat              push[3];

		for (k = 0; k < 3; k++)
			push[k] = (gfloat) (_lrg_strike_get_mass (strike) * (self->speeds[0] - self->speeds[1]) * self->way[k]);
		if (body != LRG_PHYSICS_NO_BODY && lrg_dynamics_world_get_body_kind (self->physics, body, &kind, NULL) && kind == LRG_DYNAMICS_BODY_DYNAMIC)
			(void) lrg_dynamics_world_apply_impulse (self->physics, body, push, self->place, NULL);
	}
	tell (self, strike, was_home);
}

/* While a blow lasts the hammer goes along with the nail, slower and slower. */
static void
go_on (LrgDrivenComponent *self,
       gfloat              dt)
{
	gdouble part;

	if (!(self->lasts > 0.0))
		return;
	self->clock += dt;
	part = MIN (self->clock / self->lasts, 1.0);
	if (self->tool != LRG_PHYSICS_NO_BODY)
	{
		_lrg_strike_set_approach (self->physics, self->body, self->tool, self->place, self->way,
		                          part < 1.0 ? self->speeds[0] * (1.0 - part) + MAX (self->speeds[1], 0.0) * part : self->speeds[1]);
		/* that is this blow still, and not another */
		lrg_dyn_world_forget_coming (self->physics, self->body, self->tool);
	}
	if (part >= 1.0)
	{
		self->lasts = 0.0;
		self->tool = LRG_PHYSICS_NO_BODY;
	}
}

/* ==========================================================================
 * As a joint
 * ========================================================================== */

static void
on_joint_broken (LrgFasteningComponent *joint,
                 LrgDrivenComponent    *self)
{
	self->broken = TRUE;
}

static void
drop_joint (LrgDrivenComponent *self)
{
	LrgEntity3D *entity;

	if (self->joint == NULL)
		return;
	g_signal_handlers_disconnect_by_data (self->joint, self);
	entity = lrg_component_get_entity (LRG_COMPONENT (self->joint));
	if (entity != NULL)
	{
		const guint body = _lrg_make_body_of (entity);

		lrg_entity3d_remove_component (entity, LRG_COMPONENT (self->joint));
		/* it may have fallen asleep on the nail */
		if (self->physics != NULL && body != LRG_PHYSICS_NO_BODY)
			(void) lrg_dynamics_world_wake_body (self->physics, body, NULL);
	}
	g_clear_object (&self->joint);
}

/* Home, and through the one into the other: it holds them. */
static void
see_to_joint (LrgDrivenComponent *self)
{
	LrgEntity3D            *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgEntity3D            *near;
	g_autoptr(LrgFastening) nail = NULL;
	g_autoptr(LrgStuff)     own = NULL;
	const gfloat            down[3] = { 0.0f, -1.0f, 0.0f };
	const gfloat            between[3] = { 0.0f, -self->near_thickness, 0.0f };
	gfloat                  world[3];
	gfloat                  anchor[3];
	gfloat                  rotation[4];
	gfloat                  axis[3];
	gfloat                  local[3];
	guint                   k;

	if (self->joint != NULL || self->broken || !self->holds || !lrg_driven_is_home (self->driven) || !(self->length > self->near_thickness) || find_far (self) == NULL)
		return;
	near = find_near (self);
	if (near == NULL)
		return;
	lrg_entity3d_transform_point (entity, between, world);
	lrg_entity3d_inverse_transform_point (near, world, anchor);
	lrg_entity3d_get_world_rotation (entity, rotation);
	lrg_math3d_quat_rotate_vector (rotation, down, axis);
	lrg_entity3d_get_world_rotation (near, rotation);
	for (k = 0; k < 3; k++)
		rotation[k] = -rotation[k];
	lrg_math3d_quat_rotate_vector (rotation, axis, local);
	self->joint = lrg_fastening_component_new ("nail");
	g_object_set (self->joint, "target-guid", self->target_guid, "anchor-x", anchor[0], "anchor-y", anchor[1], "anchor-z", anchor[2],
	              "axis-x", local[0], "axis-y", local[1], "axis-z", local[2], "columns", 1u, "rows", 1u, "width", 4.0f * self->diameter, "height", 4.0f * self->diameter,
	              "near-thickness", self->near_thickness, "far-thickness", self->far_thickness, "near-material", self->near_name, "far-material", self->far_name,
	              "edge-distance", self->edge, "end-distance", self->end, "into-end", self->into_end, "sounds", self->sounds, NULL);
	nail = lrg_fastening_new ("nail");
	own = lrg_stuff_find (self->made_of != NULL && *self->made_of != '\0' ? self->made_of : "nail-wire");
	if (own != NULL)
		lrg_fastening_set_stuff (nail, NULL, own);
	lrg_fastening_set_number (nail, "diameter", self->diameter);
	lrg_fastening_set_number (nail, "length", self->length);
	lrg_fastening_set_number (nail, "head", MAX (lrg_driven_get_number (self->driven, "head"), (gdouble) self->diameter));
	if (self->hole > 0.0f)
		lrg_fastening_set_number (nail, "drilled", 1.0);
	_lrg_fastening_component_set_kind (self->joint, nail);
	if (self->joint_past != NULL)
		_lrg_fastening_component_set_past (self->joint, self->joint_past);
	g_clear_pointer (&self->joint_past, g_free);
	g_signal_connect (self->joint, "broken", G_CALLBACK (on_joint_broken), self);
	lrg_entity3d_add_component (near, LRG_COMPONENT (self->joint));
}

gboolean
lrg_driven_component_pull (LrgDrivenComponent *self,
                           gdouble             force)
{
	g_return_val_if_fail (LRG_IS_DRIVEN_COMPONENT (self), FALSE);
	if (self->driven == NULL || self->loose || self->world == NULL || _lrg_failure_net_is_guest (self->world) || !(lrg_driven_pull (self->driven, force) > 0.0))
		return FALSE;
	drop_joint (self);
	remember_place (self);
	self->loose = TRUE;
	self->lasts = 0.0;
	if (self->physics != NULL && self->body != LRG_PHYSICS_NO_BODY)
		make_loose_body (self);
	show (self);
	g_signal_emit (self, signals[SIGNAL_OUT], 0);
	return TRUE;
}

/* ==========================================================================
 * In the level
 * ========================================================================== */

/* how fast what is near comes, while nobody has stopped it yet */
static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgDrivenComponent *self = LRG_DRIVEN_COMPONENT (client);
	g_autoptr(GArray)   near = NULL;
	gfloat              head[3];
	gfloat              axis[3];
	gfloat              low[3];
	gfloat              high[3];
	guint               i;
	guint               k;

	if (self->body == LRG_PHYSICS_NO_BODY || self->loose || self->driven == NULL || physics != self->physics)
	{
		g_array_set_size (self->coming, 0);
		return;
	}
	/* what was swept to it is stopped a step before the two touch */
	for (i = self->coming->len; i > 0; i--)
		if (++g_array_index (self->coming, Coming, i - 1u).age > 4u)
			g_array_remove_index (self->coming, i - 1u);
	find_head (self, head, axis);
	for (k = 0; k < 3; k++)
	{
		low[k] = head[k] - NEAR_BY;
		high[k] = head[k] + NEAR_BY;
	}
	near = lrg_dynamics_world_overlap_aabb (physics, low, high, G_MAXUINT32);
	for (i = 0; i < near->len && self->coming->len < 32u; i++)
	{
		Coming              one;
		Coming             *last;
		LrgSolverBody       it;
		LrgDynamicsBodyKind kind = LRG_DYNAMICS_BODY_STATIC;

		one.body = g_array_index (near, guint, i);
		if (one.body == self->body || !lrg_dynamics_world_get_body_kind (physics, one.body, &kind, NULL) || kind == LRG_DYNAMICS_BODY_STATIC)
			continue;
		if (!lrg_dynamics_world_get_solver_body (physics, one.body, &it, NULL))
			continue;
		one.age = 0;
		one.lags = dt;
		one.reach = 0.0;
		for (k = 0; k < 3; k++)
		{
			one.place[k] = it.position[k];
			one.velocity[k] = it.linear_velocity[k];
			one.turns[k] = it.angular_velocity[k];
			one.gains[k] = 0.0;
		}
		for (k = 0; k < self->coming->len && g_array_index (self->coming, Coming, k).body != one.body; k++)
			;
		if (k == self->coming->len)
		{
			g_array_append_val (self->coming, one);
			continue;
		}
		last = &g_array_index (self->coming, Coming, k);
		/* what is stopped, or sent back, was so by the nail: it came as it did before */
		if (one.velocity[0] * last->velocity[0] + one.velocity[1] * last->velocity[1] + one.velocity[2] * last->velocity[2] >=
		    0.5 * (last->velocity[0] * last->velocity[0] + last->velocity[1] * last->velocity[1] + last->velocity[2] * last->velocity[2]))
		{
			gdouble change[3];

			for (k = 0; k < 3; k++)
				change[k] = one.velocity[k] - last->velocity[k];
			/* an arm or its weight changes it by a little; more than that was a blow */
			for (k = 0; k < 3 && last->age == 1 && make_length (change) < 0.3 * make_length (one.velocity); k++)
				one.gains[k] = change[k] / MAX (dt, 1e-6f);
			*last = one;
		}
		else
			last->reach = MAX (last->reach, gone_since (last, it.position));
	}
}

/* out of what it stood in, its entity goes with its body */
static void
client_post_step (GObject          *client,
                  LrgDynamicsWorld *physics,
                  gfloat            dt)
{
	LrgDrivenComponent *self = LRG_DRIVEN_COMPONENT (client);
	LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat              position[3];
	gfloat              rotation[4];
	const gfloat        middle[3] = { 0.0f, 0.5f * self->length, 0.0f };
	gfloat              turned[3];
	guint               k;

	(void) dt;
	if (!self->loose || self->body == LRG_PHYSICS_NO_BODY || entity == NULL)
		return;
	if (!lrg_dynamics_world_get_position (physics, self->body, position, NULL) || !lrg_dynamics_world_get_orientation (physics, self->body, rotation, NULL))
		return;
	lrg_math3d_quat_rotate_vector (rotation, middle, turned);
	for (k = 0; k < 3; k++)
		position[k] -= turned[k];
	lrg_entity3d_set_world_position (entity, position);
	lrg_entity3d_set_world_rotation (entity, rotation);
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *old_physics,
                        LrgDynamicsWorld *new_physics)
{
	(void) old_physics;
	(void) new_physics;
	listen_to (LRG_DRIVEN_COMPONENT (client), NULL);
}

static const LrgPhysicsClientClass client_class = {
	client_physics_changed,
	client_pre_step,
	client_post_step,
	NULL
};

static void
lrg_driven_component_fixed_update (LrgComponent *component,
                                   gfloat        delta)
{
	LrgDrivenComponent *self = LRG_DRIVEN_COMPONENT (component);
	LrgEntity3D        *entity = lrg_component_get_entity (component);
	LrgWorld3D         *world = self->world;
	gboolean            on;

	if (world == NULL || entity == NULL || (self->loose && self->body != LRG_PHYSICS_NO_BODY && self->has_mesh))
		return;
	on = lrg_substance_part_is_on (G_OBJECT (entity), STRIKE_PART);
	/* off: a picture of a nail, and nothing hears anything */
	if (self->driven == NULL)
	{
		make_driven (self);
		read_past (self);
	}
	if (self->loose)
	{
		/* it was saved like that, or the level has other physics now */
		if (on && self->body == LRG_PHYSICS_NO_BODY)
		{
			listen_to (self, lrg_world3d_ensure_physics (world));
			make_loose_body (self);
		}
		show (self);
		return;
	}
	if (!on)
	{
		listen_to (self, NULL);
		show (self);
		return;
	}
	listen_to (self, lrg_world3d_ensure_physics (world));
	if (self->heard->len > 0)
	{
		/* the hardest of them: a face that touches in three points is one hammer */
		Heard *best = &g_array_index (self->heard, Heard, 0);
		guint  i;

		for (i = 1; i < self->heard->len; i++)
			if (g_array_index (self->heard, Heard, i).meeting.speed > best->meeting.speed)
				best = &g_array_index (self->heard, Heard, i);
		{
			Heard one = *best;

			memset (&best->meeting, 0, sizeof best->meeting);
			g_array_set_size (self->heard, 0);
			g_object_ref (self);
			take_blow (self, &one);
			_lrg_strike_meeting_clear (&one.meeting);
			/* whoever heard of it may have taken the level apart, or pulled it out */
			if (self->world != world || self->physics == NULL || self->loose || lrg_component_get_entity (component) != entity)
			{
				g_object_unref (self);
				return;
			}
			g_object_unref (self);
		}
	}
	go_on (self, delta);
	place_body (self, delta);
	show (self);
	if (!(self->lasts > 0.0))
		see_to_joint (self);
}

static void
lrg_driven_component_world_entered (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	LrgDrivenComponent *self = LRG_DRIVEN_COMPONENT (component);

	self->world = world;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT, &client_class);
}

static void
lrg_driven_component_world_exited (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	LrgDrivenComponent *self = LRG_DRIVEN_COMPONENT (component);

	drop_joint (self);
	listen_to (self, NULL);
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	self->world = NULL;
	self->lasts = 0.0;
	self->has_mesh = FALSE;
}

LrgDrivenComponent *
lrg_driven_component_new (const gchar *made_of)
{
	return g_object_new (LRG_TYPE_DRIVEN_COMPONENT, "made-of", made_of, NULL);
}

LrgDriven *
lrg_driven_component_get_driven (LrgDrivenComponent *self)
{
	g_return_val_if_fail (LRG_IS_DRIVEN_COMPONENT (self), NULL);
	if (self->driven == NULL && self->world != NULL)
	{
		make_driven (self);
		read_past (self);
	}
	return self->driven;
}

/* ==========================================================================
 * Saves
 * ========================================================================== */

static const gchar *
lrg_driven_component_get_save_id (LrgSaveable *saveable)
{
	return _lrg_make_save_id (LRG_COMPONENT (saveable), "driven", &((LrgDrivenComponent *) saveable)->save_id);
}

static gboolean
lrg_driven_component_save (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	LrgDrivenComponent *self = (LrgDrivenComponent *) saveable;

	(void) error;
	if (self->driven != NULL)
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		guint                     k;

		lrg_driven_save_state (self->driven, buffer);
		lrg_state_buffer_write_boolean (buffer, self->broken);
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_float (buffer, self->lies[k]);
		g_free (self->past);
		self->past = _lrg_make_to_text (buffer);
	}
	if (self->past != NULL)
		lrg_save_context_write_string (context, "past", self->past);
	if (self->driven != NULL)
		g_clear_pointer (&self->past, g_free);
	if (self->loose && lrg_component_get_entity (LRG_COMPONENT (self)) != NULL)
	{
		/* where it lies: a level saves no places */
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		g_autofree gchar         *text = NULL;
		gfloat                    lies[7];
		guint                     k;

		lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (self)), lies);
		lrg_entity3d_get_world_rotation (lrg_component_get_entity (LRG_COMPONENT (self)), lies + 3);
		for (k = 0; k < 7; k++)
			lrg_state_buffer_write_float (buffer, lies[k]);
		text = _lrg_make_to_text (buffer);
		lrg_save_context_write_string (context, "loose", text);
	}
	if (self->joint != NULL)
	{
		g_autofree gchar *joint = _lrg_fastening_component_get_past (self->joint);

		if (joint != NULL)
			lrg_save_context_write_string (context, "joint", joint);
	}
	return TRUE;
}

/* Out or in, as it was saved: @loose is where it lay, NULL when it was in. */
static void
put_back (LrgDrivenComponent *self,
          const gchar        *loose)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat       lies[7];
	gboolean     good = FALSE;

	drop_body (self);
	g_array_set_size (self->heard, 0);
	g_array_set_size (self->coming, 0);
	self->lasts = 0.0;
	self->tool = LRG_PHYSICS_NO_BODY;
	self->has_mesh = FALSE;
	if (loose != NULL)
	{
		g_autoptr(LrgStateBuffer) buffer = _lrg_make_from_text (loose);
		guint                     k;

		good = TRUE;
		for (k = 0; k < 7; k++)
		{
			lies[k] = lrg_state_buffer_read_float (buffer);
			good = good && isfinite (lies[k]);
		}
		good = lrg_state_buffer_check (buffer, NULL) && good && fabsf (lies[3] * lies[3] + lies[4] * lies[4] + lies[5] * lies[5] + lies[6] * lies[6] - 1.0f) < 0.01f;
		if (!good)
			lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "where a nail lay was saved otherwise");
	}
	if (entity != NULL && self->loose && !good)
	{
		lrg_entity3d_set_position (entity, self->stood);
		lrg_entity3d_set_rotation (entity, self->stood + 3);
	}
	if (entity != NULL && good)
	{
		if (!self->loose)
			remember_place (self);
		lrg_entity3d_set_world_position (entity, lies);
		lrg_entity3d_set_world_rotation (entity, lies + 3);
	}
	/* the next step makes its body, whichever it is */
	self->loose = good;
}

static gboolean
lrg_driven_component_load (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	LrgDrivenComponent *self = (LrgDrivenComponent *) saveable;

	(void) error;
	g_free (self->past);
	self->past = g_strdup (lrg_save_context_read_string (context, "past", NULL));
	g_free (self->joint_past);
	self->joint_past = g_strdup (lrg_save_context_read_string (context, "joint", NULL));
	drop_joint (self);
	self->broken = FALSE;
	put_back (self, lrg_save_context_read_string (context, "loose", NULL));
	/* it was saved before anybody had struck it */
	if (self->past == NULL)
		make_anew (self);
	read_past (self);
	return TRUE;
}

static void
lrg_driven_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_driven_component_get_save_id;
	iface->save = lrg_driven_component_save;
	iface->load = lrg_driven_component_load;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_driven_component_finalize (GObject *object)
{
	LrgDrivenComponent *self = LRG_DRIVEN_COMPONENT (object);

	listen_to (self, NULL);
	g_clear_object (&self->joint);
	g_clear_object (&self->driven);
	g_array_unref (self->coming);
	g_array_unref (self->heard);
	g_free (self->made_of);
	g_free (self->near_guid);
	g_free (self->target_guid);
	g_free (self->near_name);
	g_free (self->far_name);
	g_free (self->past);
	g_free (self->joint_past);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_driven_component_parent_class)->finalize (object);
}

static void
lrg_driven_component_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgDrivenComponent *self = LRG_DRIVEN_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MADE_OF:
		g_value_set_string (value, self->made_of);
		break;
	case PROP_NEAR_GUID:
		g_value_set_string (value, self->near_guid);
		break;
	case PROP_TARGET_GUID:
		g_value_set_string (value, self->target_guid);
		break;
	case PROP_NEAR_MATERIAL:
		g_value_set_string (value, self->near_name);
		break;
	case PROP_FAR_MATERIAL:
		g_value_set_string (value, self->far_name);
		break;
	case PROP_DIAMETER:
		g_value_set_float (value, self->diameter);
		break;
	case PROP_LENGTH:
		g_value_set_float (value, self->length);
		break;
	case PROP_HEAD:
		g_value_set_float (value, self->head);
		break;
	case PROP_POINT:
		g_value_set_float (value, self->point);
		break;
	case PROP_HOLE:
		g_value_set_float (value, self->hole);
		break;
	case PROP_DEPTH:
		g_value_set_float (value, self->driven != NULL ? (gfloat) lrg_driven_get_depth (self->driven) : self->depth);
		break;
	case PROP_NEAR_THICKNESS:
		g_value_set_float (value, self->near_thickness);
		break;
	case PROP_FAR_THICKNESS:
		g_value_set_float (value, self->far_thickness);
		break;
	case PROP_EDGE_DISTANCE:
		g_value_set_float (value, self->edge);
		break;
	case PROP_END_DISTANCE:
		g_value_set_float (value, self->end);
		break;
	case PROP_INTO_END:
		g_value_set_boolean (value, self->into_end);
		break;
	case PROP_HOLDS:
		g_value_set_boolean (value, self->holds);
		break;
	case PROP_SOUNDS:
		g_value_set_boolean (value, self->sounds);
		break;
	case PROP_BEND:
		g_value_set_float (value, self->driven != NULL ? (gfloat) (lrg_driven_get_bend (self->driven) * 180.0 / G_PI) : 0.0f);
		break;
	case PROP_HOME:
		g_value_set_boolean (value, self->driven != NULL && lrg_driven_is_home (self->driven));
		break;
	case PROP_HOLD:
		g_value_set_float (value, self->driven != NULL ? (gfloat) lrg_driven_get_hold (self->driven) : 0.0f);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_driven_component_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgDrivenComponent *self = LRG_DRIVEN_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MADE_OF:
		g_set_str (&self->made_of, g_value_get_string (value));
		break;
	case PROP_NEAR_GUID:
		g_set_str (&self->near_guid, g_value_get_string (value));
		drop_body (self);
		break;
	case PROP_TARGET_GUID:
		g_set_str (&self->target_guid, g_value_get_string (value));
		drop_body (self);
		break;
	case PROP_NEAR_MATERIAL:
		g_set_str (&self->near_name, g_value_get_string (value));
		break;
	case PROP_FAR_MATERIAL:
		g_set_str (&self->far_name, g_value_get_string (value));
		break;
	case PROP_DIAMETER:
		self->diameter = g_value_get_float (value);
		break;
	case PROP_LENGTH:
		self->length = g_value_get_float (value);
		break;
	case PROP_HEAD:
		self->head = g_value_get_float (value);
		break;
	case PROP_POINT:
		self->point = g_value_get_float (value);
		break;
	case PROP_HOLE:
		self->hole = g_value_get_float (value);
		break;
	case PROP_DEPTH:
		self->depth = g_value_get_float (value);
		if (self->driven != NULL)
		{
			lrg_driven_set_depth (self->driven, self->depth);
			drop_joint (self);
			self->broken = FALSE;
			self->lasts = 0.0;
		}
		break;
	case PROP_NEAR_THICKNESS:
		self->near_thickness = g_value_get_float (value);
		break;
	case PROP_FAR_THICKNESS:
		self->far_thickness = g_value_get_float (value);
		break;
	case PROP_EDGE_DISTANCE:
		self->edge = g_value_get_float (value);
		break;
	case PROP_END_DISTANCE:
		self->end = g_value_get_float (value);
		break;
	case PROP_INTO_END:
		self->into_end = g_value_get_boolean (value);
		break;
	case PROP_HOLDS:
		self->holds = g_value_get_boolean (value);
		if (!self->holds)
			drop_joint (self);
		break;
	case PROP_SOUNDS:
		self->sounds = g_value_get_boolean (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	/* its sizes are others now, and so is what it looks like */
	if (self->driven != NULL && self->world != NULL && prop_id != PROP_DEPTH && prop_id != PROP_SOUNDS && prop_id != PROP_HOLDS)
	{
		make_driven (self);
		self->has_mesh = FALSE;
	}
}

static void
lrg_driven_component_class_init (LrgDrivenComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	const GParamFlags read = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_driven_component_finalize;
	object_class->get_property = lrg_driven_component_get_property;
	object_class->set_property = lrg_driven_component_set_property;
	LRG_COMPONENT_CLASS (klass)->fixed_update = lrg_driven_component_fixed_update;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_driven_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_driven_component_world_exited;

	/**
	 * LrgDrivenComponent:made-of:
	 *
	 * What it is made of; empty: "nail-wire".
	 *
	 * Since: 0.38
	 */
	properties[PROP_MADE_OF] = g_param_spec_string ("made-of", NULL, "What it is made of", NULL, flags);

	/**
	 * LrgDrivenComponent:near-guid:
	 *
	 * The first thing it goes into; empty: the nearest one above its entity in the tree.
	 *
	 * Since: 0.38
	 */
	properties[PROP_NEAR_GUID] = g_param_spec_string ("near-guid", NULL, "The first thing it goes into", NULL, flags);

	/**
	 * LrgDrivenComponent:target-guid:
	 *
	 * The second thing it goes into, which it holds the first to when it is home; empty:
	 * none.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TARGET_GUID] = g_param_spec_string ("target-guid", NULL, "The second thing it goes into", NULL, flags);

	/**
	 * LrgDrivenComponent:near-material:
	 *
	 * What the first is made of; empty: what its weight3d says, else pine.
	 *
	 * Since: 0.38
	 */
	properties[PROP_NEAR_MATERIAL] = g_param_spec_string ("near-material", NULL, "What the first is made of", NULL, flags);

	/**
	 * LrgDrivenComponent:far-material:
	 *
	 * What the second is made of; empty: what its weight3d says.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FAR_MATERIAL] = g_param_spec_string ("far-material", NULL, "What the second is made of", NULL, flags);

	/**
	 * LrgDrivenComponent:diameter:
	 *
	 * Metres across its shank.
	 *
	 * Since: 0.38
	 */
	properties[PROP_DIAMETER] = g_param_spec_float ("diameter", NULL, "Metres across its shank", 0.0001f, 1.0f, 0.0031f, flags);

	/**
	 * LrgDrivenComponent:length:
	 *
	 * Metres from under its head to its point.
	 *
	 * Since: 0.38
	 */
	properties[PROP_LENGTH] = g_param_spec_float ("length", NULL, "Metres", 0.001f, 10.0f, 0.08f, flags);

	/**
	 * LrgDrivenComponent:head:
	 *
	 * Metres across its head; 0: it has none, as a stake; below 0: that of a common nail.
	 *
	 * Since: 0.38
	 */
	properties[PROP_HEAD] = g_param_spec_float ("head", NULL, "Metres across its head, below 0: usual", -1.0f, 1.0f, -1.0f, flags);

	/**
	 * LrgDrivenComponent:point:
	 *
	 * Metres its point is long; below 0: that of a common nail.
	 *
	 * Since: 0.38
	 */
	properties[PROP_POINT] = g_param_spec_float ("point", NULL, "Metres of point, below 0: usual", -1.0f, 1.0f, -1.0f, flags);

	/**
	 * LrgDrivenComponent:hole:
	 *
	 * Metres across a hole that was drilled for it; 0: none.
	 *
	 * Since: 0.38
	 */
	properties[PROP_HOLE] = g_param_spec_float ("hole", NULL, "Metres of a drilled hole", 0.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgDrivenComponent:depth:
	 *
	 * Metres its point is in.  Setting it puts the nail there, straight.
	 *
	 * Since: 0.38
	 */
	properties[PROP_DEPTH] = g_param_spec_float ("depth", NULL, "Metres its point is in", 0.0f, 10.0f, 0.0f, flags);

	/**
	 * LrgDrivenComponent:near-thickness:
	 *
	 * Metres of the first thing along the nail.
	 *
	 * Since: 0.38
	 */
	properties[PROP_NEAR_THICKNESS] = g_param_spec_float ("near-thickness", NULL, "Metres of the first", 0.0f, 100.0f, 0.02f, flags);

	/**
	 * LrgDrivenComponent:far-thickness:
	 *
	 * Metres of the second one.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FAR_THICKNESS] = g_param_spec_float ("far-thickness", NULL, "Metres of the second", 0.0f, 100.0f, 0.1f, flags);

	/**
	 * LrgDrivenComponent:edge-distance:
	 *
	 * Metres to the edge of the wood; 0: enough.  Too near, it splits.
	 *
	 * Since: 0.38
	 */
	properties[PROP_EDGE_DISTANCE] = g_param_spec_float ("edge-distance", NULL, "Metres, 0: far", 0.0f, 100.0f, 0.0f, flags);

	/**
	 * LrgDrivenComponent:end-distance:
	 *
	 * Metres to the end of the board; 0: enough.
	 *
	 * Since: 0.38
	 */
	properties[PROP_END_DISTANCE] = g_param_spec_float ("end-distance", NULL, "Metres, 0: far", 0.0f, 100.0f, 0.0f, flags);

	/**
	 * LrgDrivenComponent:into-end:
	 *
	 * Whether it goes into the end of the last board, along its grain.
	 *
	 * Since: 0.38
	 */
	properties[PROP_INTO_END] = g_param_spec_boolean ("into-end", NULL, "Into the end of a board", FALSE, flags);

	/**
	 * LrgDrivenComponent:holds:
	 *
	 * Whether it holds the two together when it is home; "joints" has to be on too.
	 *
	 * Since: 0.38
	 */
	properties[PROP_HOLDS] = g_param_spec_boolean ("holds", NULL, "Holds the two when home", TRUE, flags);

	/**
	 * LrgDrivenComponent:sounds:
	 *
	 * Whether a blow on it is heard, where the level has air.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SOUNDS] = g_param_spec_boolean ("sounds", NULL, "Is heard", TRUE, flags);

	/**
	 * LrgDrivenComponent:bend:
	 *
	 * Degrees that what stands out is bent by.
	 *
	 * Since: 0.38
	 */
	properties[PROP_BEND] = g_param_spec_float ("bend", NULL, "Degrees", 0.0f, 90.0f, 0.0f, read);

	/**
	 * LrgDrivenComponent:home:
	 *
	 * Whether it is in up to its head.
	 *
	 * Since: 0.38
	 */
	properties[PROP_HOME] = g_param_spec_boolean ("home", NULL, "In up to its head", FALSE, read);

	/**
	 * LrgDrivenComponent:hold:
	 *
	 * Newtons to pull it out as it is.
	 *
	 * Since: 0.38
	 */
	properties[PROP_HOLD] = g_param_spec_float ("hold", NULL, "N to pull it out", 0.0f, G_MAXFLOAT, 0.0f, read);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgDrivenComponent::struck:
	 * @self: an #LrgDrivenComponent
	 * @strike: what came of it, the nail as the second
	 *
	 * Something struck it.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_STRUCK] = g_signal_new ("struck", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LRG_TYPE_STRIKE | G_SIGNAL_TYPE_STATIC_SCOPE);

	/**
	 * LrgDrivenComponent::home:
	 * @self: an #LrgDrivenComponent
	 *
	 * It is in up to its head.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_HOME] = g_signal_new ("home", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);

	/**
	 * LrgDrivenComponent::out:
	 * @self: an #LrgDrivenComponent
	 *
	 * It was pulled out.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_OUT] = g_signal_new ("out", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_driven_component_init (LrgDrivenComponent *self)
{
	self->diameter = 0.0031f;
	self->length = 0.08f;
	self->head = self->point = -1.0f;
	self->near_thickness = 0.02f;
	self->far_thickness = 0.1f;
	self->holds = self->sounds = TRUE;
	self->body = LRG_PHYSICS_NO_BODY;
	self->tool = LRG_PHYSICS_NO_BODY;
	self->inside[0] = self->inside[1] = LRG_PHYSICS_NO_BODY;
	self->lies[0] = 1.0f;
	self->coming = g_array_new (FALSE, FALSE, sizeof (Coming));
	self->heard = g_array_new (FALSE, FALSE, sizeof (Heard));
	g_array_set_clear_func (self->heard, heard_clear);
}
