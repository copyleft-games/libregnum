/* lrg-hull-mount-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHullMountComponent.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-math3d.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "lrg-hull-component-private.h"
#include "lrg-hull-mount-component.h"

#define PIECES 24u
#define ROUND  8u

struct _LrgHullMountComponent
{
	LrgComponent     parent_instance;

	LrgHullMountKind kind;
	gfloat           to[3];
	gfloat           radius;
	gfloat           holds;

	gboolean         begun;
	gboolean         off;
	gfloat           home[3];          /* where it was put, beside its parent */
	gfloat           at[3];            /* a thing that comes off: where that was, in the hull */
	gfloat           length;           /* m between the ends when it was made */
	gfloat           sag;
	gfloat           shown;
	gfloat           moved[2][3];      /* what its ends have gone, in the space of its parent */
	gfloat           fall[3];          /* a thing that has come off, m/s */
	gfloat           fallen[3];        /* m, in the hull */
	gboolean         rests;
};

G_DEFINE_FINAL_TYPE (LrgHullMountComponent, lrg_hull_mount_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_KIND,
	PROP_TO_X,
	PROP_TO_Y,
	PROP_TO_Z,
	PROP_RADIUS,
	PROP_HOLDS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

GType
lrg_hull_mount_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_HULL_MOUNT_THING, "LRG_HULL_MOUNT_THING", "thing" },
			{ LRG_HULL_MOUNT_STRING, "LRG_HULL_MOUNT_STRING", "string" },
			{ LRG_HULL_MOUNT_PIPE, "LRG_HULL_MOUNT_PIPE", "pipe" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgHullMountKind", values));
	}
	return type;
}

gdouble
lrg_hull_string_sag (gdouble length,
                     gdouble slack)
{
	return length > 0.0 && slack > 0.0 && isfinite (length) && isfinite (slack) ? sqrt (0.375 * length * slack) : 0.0;
}

static LrgHullComponent *
hull_above (LrgHullMountComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	for (entity = entity != NULL ? lrg_entity3d_get_parent (entity) : NULL; entity != NULL; entity = lrg_entity3d_get_parent (entity))
	{
		LrgComponent *hull = lrg_entity3d_get_component (entity, LRG_TYPE_HULL_COMPONENT);

		if (hull != NULL)
			return LRG_HULL_COMPONENT (hull);
	}
	return NULL;
}

/* A round bar along points, in the space of the entity. */
static LrgMeshData *
make_bar (gfloat (*p)[3],
          guint    n,
          gfloat   radius,
          guint    gap)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        i;
	guint        j;
	guint        k;

	for (i = 0; i < n; i++)
	{
		const gfloat *a = p[i > 0 ? i - 1u : 0];
		const gfloat *b = p[i + 1u < n ? i + 1u : n - 1u];
		gfloat        way[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		gfloat        side[3];
		gfloat        up[3];
		gfloat        length = MAX (sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]), 1e-9f);
		guint         thin = 0;

		for (k = 0; k < 3; k++)
		{
			way[k] /= length;
			if (fabsf (way[k]) < fabsf (way[thin]))
				thin = k;
		}
		for (k = 0; k < 3; k++)
			side[k] = (k == thin ? 1.0f : 0.0f) - way[thin] * way[k];
		length = MAX (sqrtf (side[0] * side[0] + side[1] * side[1] + side[2] * side[2]), 1e-9f);
		for (k = 0; k < 3; k++)
			side[k] /= length;
		up[0] = way[1] * side[2] - way[2] * side[1];
		up[1] = way[2] * side[0] - way[0] * side[2];
		up[2] = way[0] * side[1] - way[1] * side[0];
		for (j = 0; j <= ROUND; j++)
		{
			const gfloat turn = 2.0f * (gfloat) G_PI * (gfloat) j / (gfloat) ROUND;
			const guint  vertex = lrg_mesh_data_add_vertex (mesh, p[i][0] + radius * (cosf (turn) * side[0] + sinf (turn) * up[0]),
			                                                p[i][1] + radius * (cosf (turn) * side[1] + sinf (turn) * up[1]),
			                                                p[i][2] + radius * (cosf (turn) * side[2] + sinf (turn) * up[2]));

			if (i > 0 && j > 0 && i != gap)
				lrg_mesh_data_add_quad (mesh, vertex - ROUND - 2u, vertex - ROUND - 1u, vertex, vertex - 1u);
		}
	}
	_lrg_hull_smooth (mesh);
	return mesh;
}

/* What hangs or is bent between two ends, one of them the entity's own place. */
static void
show_between (LrgHullMountComponent *self,
              const gfloat          *down,
              gfloat                 now)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *drawn = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	const guint   middle = PIECES / 2u;
	gfloat        p[PIECES + 1u][3];
	LrgMeshData  *mesh;
	guint         i;
	guint         k;

	if (drawn == NULL)
		return;
	for (i = 0; i <= PIECES; i++)
	{
		const gfloat x = (gfloat) i / (gfloat) PIECES;
		const gfloat arc = self->kind == LRG_HULL_MOUNT_STRING ? 4.0f * x * (1.0f - x) : 0.5f - 0.5f * cosf (2.0f * (gfloat) G_PI * x);

		for (k = 0; k < 3; k++)
		{
			const gfloat a = self->moved[0][k];
			const gfloat b = self->to[k] + self->moved[1][k];

			if (self->off)
			{
				/* two halves that hang down from their ends */
				const gboolean first = i < middle;
				const gfloat   far = (first ? x : 1.0f - x) * now;
				const gfloat   away = self->kind == LRG_HULL_MOUNT_STRING ? 0.04f : 0.75f;

				p[i][k] = (first ? a : b) + far * (away * (first ? b - a : a - b) / MAX (now, 1e-6f) + sqrtf (1.0f - away * away) * down[k]);
			}
			else
				p[i][k] = a + x * (b - a) + arc * self->sag * down[k];
		}
	}
	mesh = make_bar (p, PIECES + 1u, self->radius, self->off ? middle : G_MAXUINT);
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (drawn), mesh);
	lrg_mesh_data_free (mesh);
}

/* Where the space of its parent is in the hull, whatever is between the two, and the
 * way back.  FALSE when there is none. */
static gboolean
find_parent (LrgHullMountComponent *self,
             LrgHullComponent      *home,
             gfloat                *out,
             gfloat                *out_back)
{
	LrgEntity3D *entity = lrg_entity3d_get_parent (lrg_component_get_entity (LRG_COMPONENT (self)));
	LrgEntity3D *top = lrg_component_get_entity (LRG_COMPONENT (home));
	gfloat       m[16];
	gfloat       scale[3];
	guint        i;
	guint        k;

	/* step by step and not by way of the world: far from its middle a float has
	 * millimetres left */
	lrg_math3d_identity (out);
	for (; entity != NULL && entity != top; entity = lrg_entity3d_get_parent (entity))
	{
		lrg_entity3d_get_local_matrix (entity, m);
		lrg_math3d_multiply (m, out, out);
	}
	/* the metres of a hull are those of the world */
	lrg_entity3d_get_world_scale (top, scale);
	for (i = 0; i < 4; i++)
		for (k = 0; k < 3; k++)
			out[4 * i + k] *= scale[k];
	return lrg_math3d_invert (out, out_back);
}

/* Puts it @away from its place: a way in the hull. */
static void
put_away (LrgHullMountComponent *self,
          const gfloat          *back,
          const gfloat          *away)
{
	gfloat at[3];
	guint  k;

	for (k = 0; k < 3; k++)
		at[k] = self->home[k] + back[k] * away[0] + back[4 + k] * away[1] + back[8 + k] * away[2];
	lrg_entity3d_set_position (lrg_component_get_entity (LRG_COMPONENT (self)), at);
}

/* A thing that has come off falls to the lowest wall of its room. */
static void
let_fall (LrgHullMountComponent *self,
          LrgHull               *hull,
          const gfloat          *back,
          const gfloat          *down,
          gfloat                 step)
{
	gfloat at[3];
	gfloat world[3];
	guint  k;

	for (k = 0; k < 3; k++)
	{
		self->fall[k] += 9.81f * down[k] * step;
		self->fallen[k] += self->fall[k] * step;
		at[k] = self->at[k] + self->fallen[k] + 0.08f * down[k];
	}
	_lrg_hull_to_world (hull, at, world);
	if (lrg_hull_sample (hull, world, NULL, NULL) == 0)
	{
		for (k = 0; k < 3; k++)
			self->fallen[k] -= self->fall[k] * step;
		self->rests = TRUE;
	}
	put_away (self, back, self->fallen);
}

static void
lrg_hull_mount_component_late_update (LrgComponent *component,
                                      gfloat        delta)
{
	LrgHullMountComponent *self = LRG_HULL_MOUNT_COMPONENT (component);
	LrgEntity3D           *entity = lrg_component_get_entity (component);
	LrgHullComponent      *home = hull_above (self);
	LrgHull               *hull = home != NULL ? lrg_hull_component_get_hull (home) : NULL;
	gfloat                 ends[2][3];
	gfloat                 place[16];
	gfloat                 parent[16];
	gfloat                 back[16];
	gfloat                 down[3];
	gfloat                 now = 0.0f;
	guint                  i;
	guint                  k;

	if (hull == NULL || entity == NULL)
		return;
	if (!self->begun)
	{
		self->begun = TRUE;
		lrg_entity3d_get_position (entity, self->home);
		self->length = sqrtf (self->to[0] * self->to[0] + self->to[1] * self->to[1] + self->to[2] * self->to[2]);
		self->shown = -1.0f;
	}
	if (self->rests)
		return;
	for (k = 0; k < 3; k++)
		down[k] = -hull->pose[4 * k + 1];
	if (self->kind == LRG_HULL_MOUNT_THING && !find_parent (self, home, parent, back))
		return;
	if (self->kind == LRG_HULL_MOUNT_THING && self->off)
	{
		let_fall (self, hull, back, down, MIN (delta, 0.05f));
		return;
	}
	/* where its ends are in the hull, from where they were put */
	if (!_lrg_hull_entity_place (entity, lrg_component_get_entity (LRG_COMPONENT (home)), place))
		return;
	for (k = 0; k < 3; k++)
	{
		/* a thing has been moved since it was put there */
		ends[0][k] = self->kind != LRG_HULL_MOUNT_THING ? place[12 + k]
		             : parent[k] * self->home[0] + parent[4 + k] * self->home[1] + parent[8 + k] * self->home[2] + parent[12 + k];
		ends[1][k] = place[12 + k] + place[k] * self->to[0] + place[4 + k] * self->to[1] + place[8 + k] * self->to[2];
	}
	for (i = 0; i < 2; i++)
	{
		gfloat gone[3];
		gfloat move[3] = { 0.0f, 0.0f, 0.0f };

		if (lrg_hull_component_move_point (home, ends[i], gone))
			for (k = 0; k < 3; k++)
				move[k] = gone[k] - ends[i][k];
		/* into the space of the entity */
		for (k = 0; k < 3; k++)
			self->moved[i][k] = place[4 * k] * move[0] + place[4 * k + 1] * move[1] + place[4 * k + 2] * move[2];
	}
	if (self->kind == LRG_HULL_MOUNT_THING)
	{
		gfloat gone[3];

		for (k = 0; k < 3; k++)
		{
			const gfloat turned = place[k] * self->moved[0][0] + place[4 + k] * self->moved[0][1] + place[8 + k] * self->moved[0][2];

			now += turned * turned;
			gone[k] = turned;
		}
		self->sag = sqrtf (now);
		if (self->holds > 0.0f && self->sag > self->holds)
		{
			self->off = TRUE;
			memcpy (self->at, ends[0], sizeof self->at);
		}
		else if (fabsf (self->sag - self->shown) > 2e-4f)
		{
			put_away (self, back, gone);
			self->shown = self->sag;
		}
		return;
	}
	for (k = 0; k < 3; k++)
	{
		const gfloat d = self->to[k] + self->moved[1][k] - self->moved[0][k];

		now += d * d;
	}
	now = sqrtf (now);
	if (self->off)
		return;
	{
		const gfloat slack = self->length - now;

		if (self->kind == LRG_HULL_MOUNT_STRING)
		{
			self->sag = (gfloat) lrg_hull_string_sag (now, slack);
			/* a string tears when it is a fiftieth longer */
			self->off = slack < -0.02f * self->length;
		}
		else
		{
			/* it is pressed shorter up to Euler's load and gives way to the side
			 * then; both ends are held */
			const gfloat turn = 2.0f * (gfloat) G_PI * self->radius / MAX (self->length, 1e-3f);
			const gfloat elastic = 0.5f * turn * turn * self->length;

			self->sag = slack > elastic ? 2.0f / (gfloat) G_PI * sqrtf (self->length * (slack - elastic)) : 0.0f;
			self->off = self->holds > 0.0f && self->sag > self->holds;
		}
		/* anything but an arc when it has to go through itself */
		self->off = self->off || self->sag > 0.8f * self->length;
	}
	if (self->off || fabsf (self->sag - self->shown) > 5e-4f)
	{
		gfloat turned[3];

		for (k = 0; k < 3; k++)
			turned[k] = place[4 * k] * down[0] + place[4 * k + 1] * down[1] + place[4 * k + 2] * down[2];
		show_between (self, turned, MAX (now, 0.3f * self->length));
		self->shown = self->sag;
	}
}

gdouble
lrg_hull_mount_component_get_sag (LrgHullMountComponent *self,
                                  gboolean              *out_off)
{
	g_return_val_if_fail (LRG_IS_HULL_MOUNT_COMPONENT (self), 0.0);
	if (out_off != NULL)
		*out_off = self->off;
	return self->sag;
}

static void
lrg_hull_mount_component_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgHullMountComponent *self = LRG_HULL_MOUNT_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_KIND:   g_value_set_enum (value, self->kind); break;
	case PROP_TO_X:   g_value_set_float (value, self->to[0]); break;
	case PROP_TO_Y:   g_value_set_float (value, self->to[1]); break;
	case PROP_TO_Z:   g_value_set_float (value, self->to[2]); break;
	case PROP_RADIUS: g_value_set_float (value, self->radius); break;
	case PROP_HOLDS:  g_value_set_float (value, self->holds); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_hull_mount_component_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgHullMountComponent *self = LRG_HULL_MOUNT_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && isnan (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_KIND:   self->kind = g_value_get_enum (value); break;
	case PROP_TO_X:   self->to[0] = g_value_get_float (value); break;
	case PROP_TO_Y:   self->to[1] = g_value_get_float (value); break;
	case PROP_TO_Z:   self->to[2] = g_value_get_float (value); break;
	case PROP_RADIUS: self->radius = g_value_get_float (value); break;
	case PROP_HOLDS:  self->holds = g_value_get_float (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	self->length = sqrtf (self->to[0] * self->to[0] + self->to[1] * self->to[1] + self->to[2] * self->to[2]);
	self->shown = -1.0f;
}

static void
lrg_hull_mount_component_class_init (LrgHullMountComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_hull_mount_component_get_property;
	object_class->set_property = lrg_hull_mount_component_set_property;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_hull_mount_component_late_update;

	/**
	 * LrgHullMountComponent:kind:
	 *
	 * A thing on a wall, a string or a pipe between two of them.
	 *
	 * Since: 0.36
	 */
	properties[PROP_KIND] = g_param_spec_enum ("kind", NULL, "What it is", LRG_TYPE_HULL_MOUNT_KIND, LRG_HULL_MOUNT_THING, flags);

	/**
	 * LrgHullMountComponent:to-x:
	 *
	 * The other end of a string or pipe, from its entity and in its space, in
	 * metres.
	 *
	 * Since: 0.36
	 */
	properties[PROP_TO_X] = g_param_spec_float ("to-x", NULL, "The other end, x", -1000.0f, 1000.0f, 1.0f, flags);

	/**
	 * LrgHullMountComponent:to-y:
	 *
	 * The other end, y.
	 *
	 * Since: 0.36
	 */
	properties[PROP_TO_Y] = g_param_spec_float ("to-y", NULL, "The other end, y", -1000.0f, 1000.0f, 0.0f, flags);

	/**
	 * LrgHullMountComponent:to-z:
	 *
	 * The other end, z.
	 *
	 * Since: 0.36
	 */
	properties[PROP_TO_Z] = g_param_spec_float ("to-z", NULL, "The other end, z", -1000.0f, 1000.0f, 0.0f, flags);

	/**
	 * LrgHullMountComponent:radius:
	 *
	 * Metres of a string or pipe.
	 *
	 * Since: 0.36
	 */
	properties[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "Metres", 1e-4f, 10.0f, 0.002f, flags);

	/**
	 * LrgHullMountComponent:holds:
	 *
	 * Metres its wall may move or a pipe may bend before it comes off, 0 for any.
	 *
	 * Since: 0.36
	 */
	properties[PROP_HOLDS] = g_param_spec_float ("holds", NULL, "How far it gives until it comes off, metres", 0.0f, 100.0f, 0.05f, flags);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_hull_mount_component_init (LrgHullMountComponent *self)
{
	self->to[0] = 1.0f;
	self->length = 1.0f;
	self->radius = 0.002f;
	self->holds = 0.05f;
	self->shown = -1.0f;
}

LrgHullMountComponent *
lrg_hull_mount_component_new (LrgHullMountKind kind)
{
	return g_object_new (LRG_TYPE_HULL_MOUNT_COMPONENT, "kind", kind, NULL);
}
