/* lrg-headwear-component.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * While it is worn it is a part of the person's mesh (lrg-person.c), and here a mass on a head
 * that is held by friction and a strap: wind, the way the head moves and gravity pull at it.
 * When they pull harder than it is held it slides, and when it has slid as far as it sat it is
 * a rigid body.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-headwear-component.h"
#include "lrg-headwear-private.h"
#include "lrg-living-component.h"
#include "lrg-person-component.h"
#include "lrg-person-component-private.h"
#include "lrg-person-near-private.h"
#include "../core/lrg-detmath-private.h"
#include "../air/lrg-air-flow-component.h"
#include "../core/lrg-math3d.h"
#include "../groom/lrg-groom-private.h"
#include "../groom/lrg-hair-style-private.h"
#include "../physics/lrg-living-body.h"
#include "../substance/lrg-anatomy.h"
#include "../substance/lrg-wound-private.h"
#include "../substance/lrg-condition-component.h"
#include "../substance/lrg-layers.h"
#include "../substance/lrg-substance-library.h"
#include "../substance/lrg-weight-component.h"
#include "../substance/lrg-wound-component.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"

#define GRAVITY   (9.81f)
#define AIR       (1.2f)
/* of what pulls sideways how much lifts it off: it goes round the head and has to tilt first.
 * A guess, as is the share of what presses it on that holds it. */
#define SIDEWAYS  (0.5f)
#define PRESSED   (0.4f)
#define LUMP      "polyethylene"
#define HULL      (96u)
#define HULL_ROOM (0.002f)   /* m that corners stick out more: edges between them cut a rim short */
#define BOUNCE    (0.3f)     /* of a head: how much of its speed something leaves it with, a guess */
#define FLIES     (8.0f)     /* s that wind is followed on it after it came off */
#define SEES      (0.2)      /* s in which the same thing does not strike twice */
#define SLOWEST   (1.0f)     /* m/s of something that strikes and does not lean */
#define SKULL_REACH (0.10f)  /* m of a bare head from its middle */
#define FASTEST   (60.0f)    /* m/s: a head that was put elsewhere did not fly there */

struct _LrgHeadwearComponent
{
	LrgComponent        parent_instance;

	gchar              *wears;
	gfloat              fit;
	gfloat              tilt[3];
	gfloat              place[3];
	gfloat              grip, strap;      /* < 0: as it is made */
	gfloat              hat_hair;

	LrgPersonComponent *person;           /* the entity's; weak */
	LrgPerson          *known;            /* whose it was as it looked last */
	LrgOutfit          *outfit;           /* nullable: of their wounds, that it is told as a garment to */
	gint                part;             /* of the person, -1 for nothing */
	LrgHeadwear        *headwear;
	gfloat              middle[3];        /* of its mesh, on the body as it was made */
	gfloat              reach;            /* m from there to its farthest point */
	gfloat              skull[3];         /* the same of a bare head */
	gboolean            has_head;
	LrgEntity3D        *burden;           /* what it weighs while it is worn, a child of the person */
	LrgEntity3D        *thing;            /* after it came off */
	gfloat              flies;            /* s left */
	gfloat              slid, slides;     /* m, m/s */
	gfloat              last[3], speed[3];
	guint               seen;             /* steps the head is known for */
	guint               struck_by;        /* a body */
	gdouble             struck_at, time;
	gint                garment;          /* of the outfit, -1 */
};

G_DEFINE_FINAL_TYPE (LrgHeadwearComponent, lrg_headwear_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_WEARS,
	PROP_FIT,
	PROP_TILT,
	PROP_PLACE,
	PROP_GRIP,
	PROP_STRAP,
	PROP_HAT_HAIR,
	PROP_WORN,
	PROP_FLAT,
	N_PROPS
};

enum
{
	SIGNAL_CAME_OFF,
	SIGNAL_STRUCK,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

/* ==========================================================================
 * What is worn
 * ========================================================================== */

static void
tell_wound (LrgHeadwearComponent *self,
            gboolean              worn)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *wound = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_WOUND_COMPONENT) : NULL;
	LrgOutfit    *outfit = wound != NULL ? lrg_wound_component_get_outfit (LRG_WOUND_COMPONENT (wound)) : NULL;

	if (outfit == NULL || self->headwear == NULL || self->headwear->made_of == NULL || *self->headwear->made_of == '\0')
		return;
	if (self->garment < 0 && worn)
	{
		g_autoptr(GError) error = NULL;
		g_autofree gchar *layers = NULL;
		g_auto(GStrv)     each = g_strsplit (self->headwear->made_of, ",", -1);
		guint             i, n = g_strv_length (each);

		/* an outfit is told from the skin outwards */
		for (i = 0; i < n / 2; i++)
		{
			gchar *one = each[i];

			each[i] = each[n - 1 - i];
			each[n - 1 - i] = one;
		}
		layers = g_strjoinv (",", each);
		self->garment = lrg_outfit_add (outfit, self->headwear->name, layers, "head", lrg_person_get_part_name (self->known, (guint) self->part), &error);
		if (self->garment < 0)
			g_warning ("headwear3d: %s", error->message);
	}
	g_set_object (&self->outfit, outfit);
	if (self->garment >= 0)
		_lrg_outfit_set_worn (outfit, (guint) self->garment, worn);
}

static void
drop_burden (LrgHeadwearComponent *self)
{
	if (self->burden != NULL)
		(void) lrg_entity3d_set_parent (self->burden, NULL, FALSE);
	g_clear_object (&self->burden);
}

/* What it weighs is a child of theirs where it sits, for all that asks what they carry. */
static void
make_burden (LrgHeadwearComponent *self)
{
	g_autoptr(LrgWeightComponent)       weight = lrg_weight_component_new (LUMP);
	g_autoptr(LrgMeshRendererComponent) lump = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	LrgSubstance                       *of = lrg_substance_library_get (lrg_substance_library_get_default (), LUMP, NULL);
	const gdouble                       density = of != NULL ? lrg_substance_get (of, lrg_substance_property_find ("density")) : 0.0;

	drop_burden (self);
	self->burden = lrg_entity3d_new_with_name ("(headwear)");
	/* a lump of as many grams, which nobody sees: weight3d weighs what has a shape */
	if (density > 0.0)
	{
		const gfloat side = (gfloat) lrg_det_cbrt (lrg_headwear_get_mass (self->headwear) / density);

		lrg_mesh_renderer_component_set_size (lump, side, side, side);
	}
	lrg_entity3d_add_component (self->burden, LRG_COMPONENT (lump));
	lrg_entity3d_set_visible (self->burden, FALSE);
	lrg_entity3d_add_component (self->burden, LRG_COMPONENT (weight));
	(void) lrg_entity3d_set_parent (self->burden, lrg_component_get_entity (LRG_COMPONENT (self)), FALSE);
}

static void
forget (LrgHeadwearComponent *self)
{
	drop_burden (self);
	/* a helmet that is no more, or that the entity has no component for, stops no bullet */
	if (self->outfit != NULL && self->garment >= 0)
		_lrg_outfit_set_worn (self->outfit, (guint) self->garment, FALSE);
	g_clear_object (&self->outfit);
	g_clear_object (&self->headwear);
	g_clear_object (&self->known);
	self->part = -1;
	self->garment = -1;
	self->seen = 0;
	self->slid = self->slides = 0.0f;
}

/* Looks at the person beside it.  FALSE while there is nothing on their head. */
static gboolean
find_worn (LrgHeadwearComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *beside = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT) : NULL;
	LrgPerson    *person;
	guint         i, k;

	if (beside == NULL)
	{
		g_clear_weak_pointer (&self->person);
		forget (self);
		return FALSE;
	}
	if (self->person != LRG_PERSON_COMPONENT (beside))
	{
		g_set_weak_pointer (&self->person, LRG_PERSON_COMPONENT (beside));
		_lrg_person_component_set_wears (self->person, self->wears != NULL && *self->wears != '\0' ? self->wears : NULL, self->fit, self->tilt, self->place);
	}
	person = lrg_person_component_get_person (self->person);
	if (person == self->known)
		return self->part >= 0;
	forget (self);
	g_set_object (&self->known, person);         /* held: another one could be made at its address */
	self->has_head = FALSE;
	for (i = 0; person != NULL && i < lrg_person_get_n_parts (person) && !self->has_head; i++)
	{
		const LrgMeshData *mesh = g_strcmp0 (lrg_person_get_part_name (person, i), "head") == 0 ? lrg_person_get_part_mesh (person, i, 0) : NULL;
		gfloat             length, width;

		self->has_head = mesh != NULL && _lrg_hair_style_find_skull (mesh, self->skull, &length, &width, NULL);
	}
	for (i = 0; person != NULL && i < lrg_person_get_n_parts (person) && self->part < 0; i++)
	{
		LrgHeadwear       *one = lrg_person_get_part_headwear (person, i);
		const LrgMeshData *mesh = one != NULL ? lrg_person_get_part_mesh (person, i, 0) : NULL;
		gfloat             lo[3], hi[3];

		if (mesh == NULL || !lrg_mesh_data_get_bounds (mesh, lo, hi))
			continue;
		self->part = (gint) i;
		self->headwear = g_object_ref (one);
		self->reach = 0.0f;
		for (k = 0; k < 3; k++)
		{
			self->middle[k] = 0.5f * (lo[k] + hi[k]);
			self->reach = MAX (self->reach, 0.5f * (hi[k] - lo[k]));
		}
	}
	if (self->part < 0)
		return FALSE;
	if (self->thing == NULL)
	{
		make_burden (self);
		tell_wound (self, TRUE);
	}
	else
		/* it lies somewhere, and they were made anew */
		_lrg_person_component_take_off (self->person, (guint) self->part, TRUE, self->hat_hair);
	return TRUE;
}

/* what the skin of the head is moved with, in the world */
static gboolean
head_matrix (LrgHeadwearComponent *self,
             gfloat               *out)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	guint         n;
	const gfloat *palette = self->person != NULL ? _lrg_person_component_get_palette (self->person, &n) : NULL;
	const gint    bone = palette != NULL && self->known != NULL ? lrg_rig_find_bone (lrg_person_get_rig (self->known), "head") : -1;

	if (bone < 0 || (guint) bone >= n)
		return FALSE;
	lrg_math3d_multiply (lrg_entity3d_peek_world_matrix (entity), palette + 16 * (gsize) bone, out);
	return TRUE;
}

/* the wind where it is, as their hair has it */
static void
wind_at (LrgHeadwearComponent *self,
         const gfloat         *at,
         gfloat               *out)
{
	LrgWorld3D          *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgAirFlowComponent *air = world != NULL ? lrg_air_flow_component_find (world) : NULL;
	LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	LrgAirSample         s;

	_lrg_person_component_get_wind (self->person, out);
	if (flow != NULL && lrg_air_flow_sample (flow, at, &s))
	{
		out[0] += s.velocity[0];
		out[1] += s.velocity[1];
		out[2] += s.velocity[2];
	}
}

/* ==========================================================================
 * Off
 * ========================================================================== */

/* The corners that stick out farthest each way: all that touches it asks all of them, a head of
 * hair a thousand times in a step. */
static void
set_hull (LrgColliderComponent3D *collider,
          const LrgMeshData      *mesh)
{
	const gfloat *p = lrg_mesh_data_get_positions (mesh, NULL);
	const guint   n = lrg_mesh_data_get_n_vertices (mesh);
	gfloat        corners[HULL * 3];
	guint         i, v, k;

	for (i = 0; i < HULL; i++)
	{
		/* evenly over all directions */
		const gfloat y = 1.0f - 2.0f * ((gfloat) i + 0.5f) / HULL, flat = sqrtf (MAX (1.0f - y * y, 0.0f)), a = 2.39996323f * (gfloat) i;
		const gfloat way[3] = { flat * (gfloat) lrg_det_cos (a), y, flat * (gfloat) lrg_det_sin (a) };
		gfloat       best = -G_MAXFLOAT;

		for (v = 0; v < n; v++)
		{
			const gfloat far = p[3 * v] * way[0] + p[3 * v + 1] * way[1] + p[3 * v + 2] * way[2];

			if (far <= best)
				continue;
			best = far;
			for (k = 0; k < 3; k++)
				corners[3 * i + k] = p[3 * v + k];
		}
		for (k = 0; k < 3; k++)
			corners[3 * i + k] += HULL_ROOM * way[k];
	}
	lrg_collider_component3d_set_mesh_data (collider, corners, HULL * 3, NULL, 0);
}

static LrgEntity3D *
let_go (LrgHeadwearComponent *self,
        const gfloat         *velocity)
{
	LrgWorld3D            *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	const LrgMeshData     *shape;
	g_autoptr(LrgMeshData) mesh = NULL;
	gfloat                 m[16], back[16], at[4], spin[3];
	gdouble                mass;
	guint                  k;

	if (world == NULL || self->part < 0 || self->thing != NULL || !head_matrix (self, m))
		return NULL;
	shape = lrg_person_get_part_mesh (self->known, (guint) self->part, 0);
	if (shape == NULL)
		return NULL;
	mesh = lrg_mesh_data_copy (shape);
	lrg_mesh_data_remove_attribute (mesh, LRG_MESH_ATTRIBUTE_JOINTS);
	lrg_mesh_data_remove_attribute (mesh, LRG_MESH_ATTRIBUTE_WEIGHTS);
	lrg_math3d_identity (back);
	for (k = 0; k < 3; k++)
		back[12 + k] = -self->middle[k];
	lrg_mesh_data_transform (mesh, back);
	mass = lrg_headwear_get_mass (self->headwear);

	self->thing = lrg_entity3d_new_with_name (self->headwear->name != NULL ? self->headwear->name : "headwear");
	{
		/* the entity keeps them */
		g_autoptr(LrgMeshRendererComponent) renderer = lrg_mesh_renderer_component_new_mesh_data (mesh);
		g_autoptr(LrgColliderComponent3D)   collider = lrg_collider_component3d_new (LRG_COLLIDER3D_CONVEX);
		g_autoptr(LrgRigidBodyComponent)    body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
		g_autoptr(LrgWeightComponent)       weight = lrg_weight_component_new (NULL);

		lrg_mesh_renderer_component_set_material (renderer, G_OBJECT (lrg_person_get_part_material (self->known, (guint) self->part)));
		lrg_entity3d_add_component (self->thing, LRG_COMPONENT (renderer));
		set_hull (collider, mesh);
		lrg_entity3d_add_component (self->thing, LRG_COMPONENT (collider));
		lrg_entity3d_add_component (self->thing, LRG_COMPONENT (weight));
		if (self->headwear->made_of != NULL && *self->headwear->made_of != '\0')
		{
			g_autoptr(LrgLayers) layers = lrg_layers_new_from_text (self->headwear->made_of, NULL);

			/* its outside gets wet and dirty */
			if (layers != NULL && lrg_layers_get_n (layers) > 0)
			{
				g_autoptr(LrgConditionComponent) outside = lrg_condition_component_new (lrg_layers_get_name (layers, 0), lrg_layers_get_thickness (layers, 0));

				lrg_entity3d_add_component (self->thing, LRG_COMPONENT (outside));
			}
		}
		lrg_rigid_body_component_set_mass (body, (gfloat) mass);
		lrg_rigid_body_component_set_friction (body, 0.6f);
		/* what is as light as this is stopped by the air as well as by the floor */
		lrg_rigid_body_component_set_damping (body, 0.1f, 1.2f);
		lrg_entity3d_add_component (self->thing, LRG_COMPONENT (body));
		lrg_math3d_transform_point (m, self->middle, at);
		{
			gfloat q[4], where[3], size[3];

			if (lrg_math3d_decompose_quat (m, where, q, size))
			{
				lrg_entity3d_set_rotation (self->thing, q);
				lrg_entity3d_set_scale_xyz (self->thing, size[0], size[1], size[2]);
			}
		}
		lrg_entity3d_set_position_xyz (self->thing, at[0], at[1], at[2]);
		g_object_set_data (G_OBJECT (self->thing), LRG_PERSON_LEAVES_KEY, GINT_TO_POINTER (1));
		lrg_world3d_add_entity (world, self->thing);
		for (k = 0; k < 3; k++)
			at[k] = self->speed[k] + (velocity != NULL ? velocity[k] : 0.0f);
		lrg_rigid_body_component_set_linear_velocity (body, at);
		/* it is lifted at one side first */
		spin[0] = 1.5f * at[2];
		spin[1] = 0.6f;
		spin[2] = -1.5f * at[0];
		lrg_rigid_body_component_set_angular_velocity (body, spin);
	}
	self->flies = FLIES;
	self->slid = self->slides = 0.0f;
	drop_burden (self);
	tell_wound (self, FALSE);
	_lrg_person_component_take_off (self->person, (guint) self->part, TRUE, self->hat_hair);
	g_signal_emit (self, signals[SIGNAL_CAME_OFF], 0, self->thing);
	return self->thing;
}

/* wind goes on taking hold of it, by how it lies in it on the mean */
static void
blow_on (LrgHeadwearComponent *self,
         gfloat                delta)
{
	LrgComponent *body = lrg_entity3d_get_component (self->thing, LRG_TYPE_RIGID_BODY_COMPONENT);
	const gfloat *m = lrg_entity3d_peek_world_matrix (self->thing);
	gfloat        wind[3], v[3], force[3], l;
	guint         k;

	if (body == NULL || !(self->flies > 0.0f))
		return;
	self->flies -= delta;
	wind_at (self, m + 12, wind);
	lrg_rigid_body_component_get_linear_velocity (LRG_RIGID_BODY_COMPONENT (body), v);
	for (k = 0; k < 3; k++)
		v[k] = wind[k] - v[k];
	l = sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	if (l < 0.5f)
		return;
	for (k = 0; k < 3; k++)
		force[k] = 0.5f * AIR * self->headwear->sail * l * v[k];
	/* and lifts it a little, as anything flat */
	force[1] += 0.25f * 0.5f * AIR * self->headwear->sail * (v[0] * v[0] + v[2] * v[2]);
	lrg_rigid_body_component_apply_force (LRG_RIGID_BODY_COMPONENT (body), force);
}

/* ==========================================================================
 * On
 * ========================================================================== */

static gfloat
holds (LrgHeadwearComponent *self)
{
	return (self->grip >= 0.0f ? self->grip : self->headwear->grip) + (self->strap >= 0.0f ? self->strap : self->headwear->strap);
}

/* what the way of the head, gravity and wind do with it in a step */
static void
pull (LrgHeadwearComponent *self,
      const gfloat         *m,
      gfloat                delta)
{
	const gfloat mass = (gfloat) lrg_headwear_get_mass (self->headwear), up_l = sqrtf (m[4] * m[4] + m[5] * m[5] + m[6] * m[6]);
	gfloat       at[4], now[3], wind[3], f[3], up[3], lifts = 0.0f, aside, l = 0.0f, held, pulls, w = 0.0f;
	guint        k;

	lrg_math3d_transform_point (m, self->middle, at);
	for (k = 0; k < 3; k++)
	{
		now[k] = (at[k] - self->last[k]) / delta;
		l += now[k] * now[k];
	}
	if (self->seen == 0 || l > FASTEST * FASTEST)
	{
		memcpy (self->last, at, sizeof self->last);
		memset (self->speed, 0, sizeof self->speed);
		self->seen = self->seen == 0 ? 1 : self->seen;
		return;
	}
	wind_at (self, at, wind);
	for (k = 0; k < 3; k++)
	{
		const gfloat faster = self->seen > 1 ? (now[k] - self->speed[k]) / delta : 0.0f;

		up[k] = m[4 + k] / MAX (up_l, 1e-6f);
		f[k] = -mass * faster - (k == 1 ? mass * GRAVITY : 0.0f);
		wind[k] -= now[k];
		w += wind[k] * wind[k];
	}
	memcpy (self->last, at, sizeof self->last);
	memcpy (self->speed, now, sizeof self->speed);
	self->seen = MIN (self->seen + 1, 3);
	if (self->seen < 3)
		return;
	for (k = 0; k < 3; k++)
		lifts += f[k] * up[k];
	aside = sqrtf (MAX (f[0] * f[0] + f[1] * f[1] + f[2] * f[2] - lifts * lifts, 0.0f));
	/* wind lifts what it blows on, whichever way it comes (LrgHeadwear:sail has both) */
	pulls = MAX (lifts, 0.0f) + SIDEWAYS * aside + (gfloat) lrg_headwear_get_pull (self->headwear, sqrtf (w));
	held = holds (self) + PRESSED * MAX (-lifts, 0.0f);
	/* friction stops it as well as it holds it */
	self->slides = MAX (self->slides + (pulls - held) / mass * delta, 0.0f);
	self->slid += self->slides * delta;
	if (self->slides == 0.0f)
		/* they put it straight */
		self->slid *= (gfloat) lrg_det_exp (-delta / 1.0f);
	if (self->slid > self->headwear->sits)
	{
		gfloat away[3];

		for (k = 0; k < 3; k++)
			away[k] = self->slides * up[k];
		(void) let_go (self, away);
	}
}

/* things that fly at their head */
/* N s that a blow gave the head, by the mass and the speed that this had after it */
static gfloat
momentum_of (const LrgHeadBlow *blow)
{
	return blow->acceleration > 0.0 ? (gfloat) (blow->force / blow->acceleration * blow->speed) : 0.0f;
}

/* whether physics has a body of theirs, that is struck by itself */
static gboolean
has_body (LrgHeadwearComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *living = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_LIVING_COMPONENT) : NULL;

	return (living != NULL && lrg_living_component_get_body (LRG_LIVING_COMPONENT (living)) != NULL) ||
	       (self->person != NULL && lrg_person_component_get_ragdoll (self->person) != NULL);
}

static void
look_for_blows (LrgHeadwearComponent *self,
                const gfloat         *m,
                gfloat                delta)
{
	LrgWorld3D        *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgDynamicsWorld  *physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	LrgEntity3D       *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	g_autoptr(GArray)  near_by = NULL;
	const gboolean     worn = self->part >= 0 && self->thing == NULL;
	const gfloat       reach = worn ? self->reach : SKULL_REACH;
	gfloat             at[4], lo[3], hi[3];
	guint              i, k;

	if (physics == NULL || (!worn && !self->has_head))
		return;
	lrg_math3d_transform_point (m, worn ? self->middle : self->skull, at);
	for (k = 0; k < 3; k++)
	{
		lo[k] = at[k] - reach;
		hi[k] = at[k] + reach;
	}
	near_by = lrg_dynamics_world_overlap_aabb (physics, lo, hi, G_MAXUINT32);
	for (i = 0; i < near_by->len; i++)
	{
		const guint         id = g_array_index (near_by, guint, i);
		LrgDynamicsBodyKind kind;
		LrgEntity3D        *whose = lrg_world3d_find_body_entity (world, id);
		LrgEntity3D        *e;
		gfloat              v[3], b_lo[3], b_hi[3], way[3], speed, l, comes, radius;

		if (!lrg_dynamics_world_get_body_kind (physics, id, &kind, NULL) || kind != LRG_DYNAMICS_BODY_DYNAMIC || (id == self->struck_by && self->time - self->struck_at < SEES))
			continue;
		/* All they carry is theirs.  Limbs of a ragdoll belong to no entity: a fist is told of
		 * with lrg_headwear_component_strike (). */
		for (e = whose; e != NULL && e != entity; e = lrg_entity3d_get_parent (e))
			;
		if (whose == NULL || e == entity || whose == self->thing || !lrg_dynamics_world_get_linear_velocity (physics, id, v, NULL) || !lrg_dynamics_world_get_body_aabb (physics, id, b_lo, b_hi, NULL))
			continue;
		radius = G_MAXFLOAT;
		for (k = 0; k < 3; k++)
		{
			v[k] -= self->speed[k];
			way[k] = at[k] - 0.5f * (b_lo[k] + b_hi[k]);
			radius = MIN (radius, 0.5f * (b_hi[k] - b_lo[k]));
		}
		l = sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
		speed = sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
		comes = l > 1e-4f ? (v[0] * way[0] + v[1] * way[1] + v[2] * way[2]) / l : speed;
		/* it is there with the next step, and goes towards them */
		if (comes < SLOWEST || l > radius + reach + comes * delta)
			continue;
		self->struck_by = id;
		self->struck_at = self->time;
		{
			const gfloat mass = lrg_dynamics_world_get_mass (physics, id);
			LrgHeadBlow  got;

			lrg_headwear_component_strike (self, v, mass, comes, radius, &got);
			/* a head that physics has not got throws nothing back by itself */
			if (!has_body (self))
				for (k = 0; k < 3; k++)
					v[k] = -(1.0f + BOUNCE) * momentum_of (&got) * way[k] / MAX (l, 1e-4f);
			else
				memset (v, 0, sizeof v);
			(void) lrg_dynamics_world_apply_impulse (physics, id, v, NULL, NULL);
			/* a blow may have thrown it off, and the rest is of the next step */
			return;
		}
	}
}

static void
lrg_headwear_component_late_update (LrgComponent *component,
                                    gfloat        delta)
{
	LrgHeadwearComponent *self = LRG_HEADWEAR_COMPONENT (component);
	gfloat                m[16];

	gboolean              worn;

	if (!isfinite (delta) || !(delta > 0.0f))
		return;
	worn = find_worn (self);
	self->time += delta;
	if (self->thing != NULL)
		blow_on (self, delta);
	if (!head_matrix (self, m))
		return;
	if (self->thing != NULL && g_object_get_data (G_OBJECT (self->thing), LRG_PERSON_LEAVES_KEY) != NULL)
	{
		const gfloat *is = lrg_entity3d_peek_world_matrix (self->thing);
		gfloat        at[4], far = 0.0f;
		guint         k;

		lrg_math3d_transform_point (m, self->middle, at);
		for (k = 0; k < 3; k++)
			far += (is[12 + k] - at[k]) * (is[12 + k] - at[k]);
		/* clear of the head and of the hair on it */
		if (far > (self->reach + 0.14f) * (self->reach + 0.14f))
			g_object_set_data (G_OBJECT (self->thing), LRG_PERSON_LEAVES_KEY, NULL);
	}
	if (!worn || self->thing != NULL)
	{
		look_for_blows (self, m, delta);
		return;
	}
	if (self->burden != NULL)
	{
		gfloat       at[4];
		guint        n;
		const gfloat *palette = _lrg_person_component_get_palette (self->person, &n);
		const gint   bone = lrg_rig_find_bone (lrg_person_get_rig (self->known), "head");

		lrg_math3d_transform_point (palette + 16 * (gsize) bone, self->middle, at);
		lrg_entity3d_set_position_xyz (self->burden, at[0], at[1], at[2]);
	}
	look_for_blows (self, m, delta);
	/* a blow may have taken it */
	if (self->thing == NULL)
		pull (self, m, delta);
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgHeadwearComponent *
lrg_headwear_component_new (const gchar *wears)
{
	return (LrgHeadwearComponent *) g_object_new (LRG_TYPE_HEADWEAR_COMPONENT, "wears", wears, NULL);
}

LrgHeadwear *
lrg_headwear_component_get_headwear (LrgHeadwearComponent *self)
{
	g_return_val_if_fail (LRG_IS_HEADWEAR_COMPONENT (self), NULL);
	return self->headwear;
}

gboolean
lrg_headwear_component_is_worn (LrgHeadwearComponent *self)
{
	g_return_val_if_fail (LRG_IS_HEADWEAR_COMPONENT (self), FALSE);
	return self->part >= 0 && self->thing == NULL;
}

LrgEntity3D *
lrg_headwear_component_get_entity (LrgHeadwearComponent *self)
{
	g_return_val_if_fail (LRG_IS_HEADWEAR_COMPONENT (self), NULL);
	return self->thing;
}

LrgEntity3D *
lrg_headwear_component_take_off (LrgHeadwearComponent *self,
                                 const gfloat         *velocity)
{
	g_return_val_if_fail (LRG_IS_HEADWEAR_COMPONENT (self), NULL);
	return find_worn (self) ? let_go (self, velocity) : NULL;
}

gboolean
lrg_headwear_component_put_on (LrgHeadwearComponent *self)
{
	LrgWorld3D *world;

	g_return_val_if_fail (LRG_IS_HEADWEAR_COMPONENT (self), FALSE);
	if (!find_worn (self) || self->thing == NULL)
		return FALSE;
	world = lrg_entity3d_get_world (self->thing);
	if (world != NULL)
		(void) lrg_world3d_remove_entity (world, self->thing);
	g_clear_object (&self->thing);
	self->seen = 0;
	make_burden (self);
	tell_wound (self, TRUE);
	_lrg_person_component_take_off (self->person, (guint) self->part, FALSE, self->hat_hair);
	return TRUE;
}

void
lrg_headwear_component_strike (LrgHeadwearComponent *self,
                               const gfloat         *direction,
                               gdouble               mass,
                               gdouble               speed,
                               gdouble               radius,
                               LrgHeadBlow          *blow)
{
	LrgHeadBlow   got;
	LrgEntity3D  *entity;
	LrgComponent *living;
	gfloat        way[3], m[16], up[3], l, share;
	gboolean      worn;
	guint         k;

	g_return_if_fail (LRG_IS_HEADWEAR_COMPONENT (self) && direction != NULL);
	worn = find_worn (self) && self->thing == NULL;
	lrg_headwear_take_blow (worn ? self->headwear : NULL, mass, speed, radius, &got);
	if (blow != NULL)
		*blow = got;
	l = sqrtf (direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	if (!(l > 1e-6f) || !(got.force > 0.0) || entity == NULL)
		return;
	for (k = 0; k < 3; k++)
		way[k] = direction[k] / l;
	living = lrg_entity3d_get_component (entity, LRG_TYPE_LIVING_COMPONENT);
	if (living != NULL)
	{
		gfloat impulse[3];

		/* what the striker lost, whether through a helmet or not */
		for (k = 0; k < 3; k++)
			impulse[k] = momentum_of (&got) * way[k];
		if (lrg_living_component_push (LRG_LIVING_COMPONENT (living), "head", impulse, NULL) && got.dazes > 0.5 &&
		    lrg_living_component_get_body (LRG_LIVING_COMPONENT (living)) != NULL)
			lrg_living_body_lose (lrg_living_component_get_body (LRG_LIVING_COMPONENT (living)), LRG_LIVING_LOSS_ALL);
	}
	else if (self->person != NULL && self->known != NULL)
	{
		const gint   bone = lrg_rig_find_bone (lrg_person_get_rig (self->known), "neck");
		const gfloat turn = CLAMP ((gfloat) got.speed / 0.15f, 0.0f, 12.0f), spin[3] = { way[2] * turn, 0.0f, -way[0] * turn };

		if (bone >= 0)
			_lrg_person_component_push_bone (self->person, (guint) bone, spin);
	}
	g_signal_emit (self, signals[SIGNAL_STRUCK], 0, got.force, got.dazes, worn);
	/* What goes across the head or up drags it along; what presses it on does not.  It gets the
	 * share of the blow that its own mass is of all that is struck, and more of a soft blow,
	 * which it slides away from: half of it, a guess. */
	if (!worn || !head_matrix (self, m))
		return;
	l = sqrtf (m[4] * m[4] + m[5] * m[5] + m[6] * m[6]);
	share = 0.0f;
	for (k = 0; k < 3; k++)
	{
		up[k] = m[4 + k] / MAX (l, 1e-6f);
		share += way[k] * up[k];
	}
	{
		const gfloat own = (gfloat) lrg_headwear_get_mass (self->headwear), across = sqrtf (MAX (1.0f - share * share, 0.0f)) + MAX (share, 0.0f);
		const gfloat gets = 0.5f * (gfloat) (mass * fabs (speed)) / (own + (gfloat) mass) * across;
		/* friction and strap take their work out of it over the way it sits */
		const gfloat costs = 2.0f * holds (self) * self->headwear->sits / own;

		if (gets * gets > costs)
		{
			const gfloat left = sqrtf (gets * gets - costs);
			gfloat       v[3];

			for (k = 0; k < 3; k++)
				v[k] = left * (way[k] + 0.3f * up[k]);
			(void) let_go (self, v);
		}
	}
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_headwear_component_detached (LrgComponent *component,
                                 LrgEntity3D  *entity)
{
	LrgHeadwearComponent *self = LRG_HEADWEAR_COMPONENT (component);

	(void) entity;
	g_clear_weak_pointer (&self->person);
	forget (self);
}

/* Before the first step, whichever of the two comes first: a body that is made anew later has
 * hair that begins to settle later. */
static void
lrg_headwear_component_world_entered (LrgComponent *component,
                                      LrgWorld3D   *world)
{
	(void) world;
	(void) find_worn (LRG_HEADWEAR_COMPONENT (component));
}

static void
lrg_headwear_component_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgHeadwearComponent *self = LRG_HEADWEAR_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_WEARS:    g_value_set_string (value, self->wears); break;
	case PROP_FIT:      g_value_set_float (value, self->fit); break;
	case PROP_TILT:     g_value_take_string (value, _lrg_groom_numbers_to_text (self->tilt, 3)); break;
	case PROP_PLACE:    g_value_take_string (value, _lrg_groom_numbers_to_text (self->place, 3)); break;
	case PROP_GRIP:     g_value_set_float (value, self->grip); break;
	case PROP_STRAP:    g_value_set_float (value, self->strap); break;
	case PROP_HAT_HAIR: g_value_set_float (value, self->hat_hair); break;
	case PROP_WORN:     g_value_set_boolean (value, self->part >= 0 && self->thing == NULL); break;
	case PROP_FLAT:     g_value_set_float (value, self->person != NULL ? _lrg_person_component_get_flat (self->person) : 0.0f); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); break;
	}
}

static void
read_three (GParamSpec   *pspec,
            const GValue *value,
            gfloat       *out)
{
	g_autoptr(GArray) numbers = g_array_new (FALSE, FALSE, sizeof (gfloat));
	const gchar      *text = g_value_get_string (value);

	if (text == NULL || *text == '\0')
		memset (out, 0, 3 * sizeof *out);
	else if (_lrg_groom_numbers_from_text (text, numbers) && numbers->len == 3)
		memcpy (out, numbers->data, 3 * sizeof *out);
	else
		g_warning ("headwear3d: %s is three numbers, not \"%s\"", pspec->name, text);
}

static void
lrg_headwear_component_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgHeadwearComponent *self = LRG_HEADWEAR_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_WEARS:    g_set_str (&self->wears, g_value_get_string (value)); g_clear_weak_pointer (&self->person); break;
	case PROP_FIT:      self->fit = g_value_get_float (value); g_clear_weak_pointer (&self->person); break;
	case PROP_TILT:     read_three (pspec, value, self->tilt); g_clear_weak_pointer (&self->person); break;
	case PROP_PLACE:    read_three (pspec, value, self->place); g_clear_weak_pointer (&self->person); break;
	case PROP_GRIP:     self->grip = g_value_get_float (value); break;
	case PROP_STRAP:    self->strap = g_value_get_float (value); break;
	case PROP_HAT_HAIR: self->hat_hair = g_value_get_float (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); break;
	}
}

static void
lrg_headwear_component_dispose (GObject *object)
{
	LrgHeadwearComponent *self = LRG_HEADWEAR_COMPONENT (object);

	g_clear_weak_pointer (&self->person);
	forget (self);
	/* it lies in the level, and stays there */
	g_clear_object (&self->thing);
	G_OBJECT_CLASS (lrg_headwear_component_parent_class)->dispose (object);
}

static void
lrg_headwear_component_finalize (GObject *object)
{
	g_free (LRG_HEADWEAR_COMPONENT (object)->wears);
	G_OBJECT_CLASS (lrg_headwear_component_parent_class)->finalize (object);
}

static void
lrg_headwear_component_class_init (LrgHeadwearComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS, ro = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_headwear_component_dispose;
	object_class->finalize = lrg_headwear_component_finalize;
	object_class->get_property = lrg_headwear_component_get_property;
	object_class->set_property = lrg_headwear_component_set_property;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_headwear_component_late_update;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_headwear_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->detached_entity = lrg_headwear_component_detached;

	/**
	 * LrgHeadwearComponent:wears:
	 *
	 * `hat:cap` for one of the engine, `FILE#NAME` for one of a file, `none`; empty for what
	 * the person's file says.
	 *
	 * Since: 0.45
	 */
	properties[PROP_WEARS] = g_param_spec_string ("wears", NULL, "What is on the head", NULL, rw);
	/**
	 * LrgHeadwearComponent:fit:
	 *
	 * Metres of room on all sides, for much hair or something too large; below 0 it is tight.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FIT] = g_param_spec_float ("fit", NULL, "Room on all sides (m)", -0.02f, 0.2f, 0.0f, rw);
	/**
	 * LrgHeadwearComponent:tilt:
	 *
	 * Degrees about x (aside), y (round the head) and z (into the neck).
	 *
	 * Since: 0.45
	 */
	properties[PROP_TILT] = g_param_spec_string ("tilt", NULL, "Degrees it is turned (x y z)", "0 0 0", rw);
	/**
	 * LrgHeadwearComponent:place:
	 *
	 * Metres it is moved from where it would sit.
	 *
	 * Since: 0.45
	 */
	properties[PROP_PLACE] = g_param_spec_string ("place", NULL, "Metres it is moved (x y z)", "0 0 0", rw);
	/**
	 * LrgHeadwearComponent:grip:
	 *
	 * Newtons by which its fit holds it; -1: as it is made.
	 *
	 * Since: 0.45
	 */
	properties[PROP_GRIP] = g_param_spec_float ("grip", NULL, "Held by its fit (N, -1: as made)", -1.0f, 1e4f, -1.0f, rw);
	/**
	 * LrgHeadwearComponent:strap:
	 *
	 * Newtons its strap bears; 0: it is open, -1: as it is made.
	 *
	 * Since: 0.45
	 */
	properties[PROP_STRAP] = g_param_spec_float ("strap", NULL, "Held by its strap (N, 0: open, -1: as made)", -1.0f, 1e5f, -1.0f, rw);
	/**
	 * LrgHeadwearComponent:hat-hair:
	 *
	 * Seconds after which hair that lay under it is up again but for a third.  Real hair takes
	 * until it is washed; the default is a guess for games.
	 *
	 * Since: 0.45
	 */
	properties[PROP_HAT_HAIR] = g_param_spec_float ("hat-hair", NULL, "Hair stays pressed (s)", 0.0f, 1e6f, 90.0f, rw);
	/**
	 * LrgHeadwearComponent:worn:
	 *
	 * Whether it is on the head.
	 *
	 * Since: 0.45
	 */
	properties[PROP_WORN] = g_param_spec_boolean ("worn", NULL, "It is on the head", FALSE, ro);
	/**
	 * LrgHeadwearComponent:flat:
	 *
	 * How much of being pressed is left in the hair, 1 .. 0, after it came off.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FLAT] = g_param_spec_float ("flat", NULL, "Hair is still pressed", 0.0f, 1.0f, 0.0f, ro);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgHeadwearComponent::came-off:
	 * @self: the component
	 * @thing: the #LrgEntity3D it is now
	 *
	 * It was taken, blown or knocked off.
	 *
	 * Since: 0.45
	 */
	signals[SIGNAL_CAME_OFF] = g_signal_new ("came-off", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LRG_TYPE_ENTITY3D);
	/**
	 * LrgHeadwearComponent::struck:
	 * @self: the component
	 * @force: N on the head
	 * @dazes: 0 .. 1, how likely they lose consciousness
	 * @was_worn: whether something was on it
	 *
	 * Their head got a blow.
	 *
	 * Since: 0.45
	 */
	signals[SIGNAL_STRUCK] = g_signal_new ("struck", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_BOOLEAN);
}

static void
lrg_headwear_component_init (LrgHeadwearComponent *self)
{
	self->part = -1;
	self->garment = -1;
	self->grip = self->strap = -1.0f;
	self->hat_hair = 90.0f;
	self->struck_by = G_MAXUINT;
}
