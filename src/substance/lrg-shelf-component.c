/* lrg-shelf-component.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A beam (Euler and Bernoulli) with a point load at every contact.  Its moments follow
 * from the loads; for ends that are held the moments there are those of the tables
 * (F a b^2 / L^2); the curve is the moments by E I, integrated twice.  E I is summed over
 * the layers, which lie round it like boxes in boxes.
 *
 * It goes down with its load as fast as that falls, w^2 = g / sag, and does not swing.
 * What falls onto it strains it by more than its weight: 1 + sqrt (1 + v^2 / (g d)) times,
 * where d is how far that weight alone would bend it (Roark, Formulas for Stress and
 * Strain, on dynamic loading).  What touches it slower than TOUCHED was let down by
 * somebody, or stood there when the level began, and counts once.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-ageing-component-private.h"
#include "lrg-make-level-private.h"
#include "lrg-shelf-component.h"
#include "lrg-substance-parts.h"
#include "lrg-weight-component-private.h"
#include "../lrg-log.h"
#include "../physics/lrg-dynamics-private.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../scene/lrg-mesh-data.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-destructible-component.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"

#define STATIONS (33u)       /* where it is worked out, the ends with them */
#define BENDS    (16u)       /* straight pieces its body is made of */
#define TOUCHED  (0.2)       /* m/s */

struct _LrgShelfComponent
{
	LrgComponent   parent_instance;

	LrgShelfEnds   ends;
	gboolean       bends;
	gboolean       breaks;
	gdouble        bend_scale;
	gdouble        strength_scale;

	/* the board, in the coordinates of its entity, metres */
	gboolean       known;
	guint          along;
	guint          up;
	guint          across;
	gdouble        middle[3];
	gdouble        half[3];
	gdouble        top;              /* 1 when up is up, -1 when it hangs upside down */

	gdouble        load[STATIONS];   /* N, as it feels it */
	gdouble        speed[STATIONS];
	gdouble        curve[STATIONS];  /* m down */
	gdouble        sag;
	gdouble        strain;
	gdouble        worst;            /* 0 to 1: where */
	gdouble        carries;          /* kg */

	guint          body;             /* the one that has our shape */
	gboolean       pieces;           /* and is made of straight pieces already */
	gdouble        shown;            /* sag of that shape */
	LrgComponent  *hidden[3];        /* what breaking switched off; weak */
	gboolean       bent_mesh;        /* the renderer shows our mesh */
	gboolean       broken;
	gdouble        broken_at;
	gboolean       to_break;         /* there, as a save says, once there is physics */
	LrgEntity3D   *halves[2];
	gchar         *save_id;
};

static void lrg_shelf_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgShelfComponent, lrg_shelf_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_shelf_component_saveable_init))

enum
{
	PROP_0,
	PROP_ENDS,
	PROP_BENDS,
	PROP_BREAKS,
	PROP_BEND_SCALE,
	PROP_STRENGTH_SCALE,
	PROP_LOAD,
	PROP_SAG,
	PROP_STRAIN,
	PROP_BROKEN,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];
static guint       broke;

GType
lrg_shelf_ends_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SHELF_ENDS_LIE, "LRG_SHELF_ENDS_LIE", "lie" },
			{ LRG_SHELF_ENDS_HELD, "LRG_SHELF_ENDS_HELD", "held" },
			{ LRG_SHELF_ENDS_ONE, "LRG_SHELF_ENDS_ONE", "one" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgShelfEnds", values));
	}
	return type;
}

/* ==========================================================================
 * The beam
 * ========================================================================== */

/* E I of the layers and the stress by curvature at the worst of them, by its strength */
static gdouble
stiffness_of (LrgLayers *layers,
              gdouble    breadth,
              gdouble    thickness,
              gdouble    lost,
              gdouble    wetness,
              gdouble    temperature,
              gdouble   *out_frailty)
{
	gdouble sum = 0.0;
	guint   i;

	*out_frailty = 0.0;
	/* what is lost is gone from the outside, from whatever layer is there */
	for (i = 0; i < lrg_layers_get_n (layers); i++)
	{
		gdouble outer;
		gdouble inner;
		gdouble stiff;
		gdouble strong;
		guint   k;

		/* where this layer begins and ends below the surface */
		for (k = 0, outer = 0.0; k < i; k++)
			outer += lrg_layers_get_thickness (layers, k);
		inner = MIN (outer + lrg_layers_get_thickness (layers, i), 0.5 * MIN (breadth, thickness));
		outer = MAX (outer, lost);
		if (!(inner > outer))
			continue;
		stiff = lrg_layers_ask (layers, i, "stiffness", temperature, wetness, 0.0) * lrg_layers_get_share (layers, i);
		if (!(stiff > 0.0) || !isfinite (stiff))
			continue;
		stiff *= ((breadth - 2.0 * outer) * pow (thickness - 2.0 * outer, 3.0) - (breadth - 2.0 * inner) * pow (thickness - 2.0 * inner, 3.0)) / 12.0;
		sum += stiff;
		strong = lrg_layers_ask (layers, i, "bending-strength", temperature, wetness, 0.0);
		if (!(strong > 0.0) || !isfinite (strong))
			strong = lrg_layers_ask (layers, i, "tensile-strength", temperature, wetness, 0.0);
		if (strong > 0.0 && isfinite (strong))
			*out_frailty = MAX (*out_frailty, lrg_layers_ask (layers, i, "stiffness", temperature, wetness, 0.0) * (0.5 * thickness - outer) / strong);
	}
	return sum;
}

/* moments and curve of a beam of @length with @loads (N) at its stations and @own (N/m) */
static void
work_out (LrgShelfEnds   ends,
          gdouble        length,
          gdouble        stiff,
          const gdouble *loads,
          gdouble        own,
          gdouble       *moment,
          gdouble       *curve)
{
	const gdouble h = length / (STATIONS - 1u);
	gdouble       left = 0.0;       /* what the end at 0 pushes up with */
	gdouble       held_a = 0.0;
	gdouble       held_b = 0.0;
	gdouble       slope = 0.0;
	gdouble       lean;
	guint         i;
	guint         k;

	if (ends == LRG_SHELF_ENDS_ONE)
	{
		for (i = 0; i < STATIONS; i++)
		{
			const gdouble x = i * h;

			moment[i] = -0.5 * own * (length - x) * (length - x);
			for (k = i + 1u; k < STATIONS; k++)
				moment[i] -= loads[k] * (k - i) * h;
		}
	}
	else
	{
		for (k = 0; k < STATIONS; k++)
		{
			const gdouble a = (gdouble) k / (STATIONS - 1u);
			const gdouble b = 1.0 - a;

			left += loads[k] * b;
			if (ends == LRG_SHELF_ENDS_HELD)
			{
				held_a -= loads[k] * a * b * b * length;
				held_b -= loads[k] * a * a * b * length;
			}
		}
		left += 0.5 * own * length;
		if (ends == LRG_SHELF_ENDS_HELD)
		{
			held_a -= own * length * length / 12.0;
			held_b -= own * length * length / 12.0;
		}
		for (i = 0; i < STATIONS; i++)
		{
			const gdouble x = i * h;

			moment[i] = left * x - 0.5 * own * x * x + held_a + (held_b - held_a) * x / length;
			for (k = 0; k < i; k++)
				moment[i] -= loads[k] * (i - k) * h;
		}
	}
	/* w'' = -M / E I with w down; between stations M is straight but for the own
	 * weight, whose bow over one of them is taken with its mean */
	curve[0] = 0.0;
	for (i = 1; i < STATIONS; i++)
	{
		const gdouble bow = own * h * h / 12.0;
		const gdouble m0 = moment[i - 1u] + bow;
		const gdouble m1 = moment[i] + bow;

		curve[i] = curve[i - 1u] + slope * h - h * h * (2.0 * m0 + m1) / (6.0 * stiff);
		slope -= h * (m0 + m1) / (2.0 * stiff);
	}
	if (ends == LRG_SHELF_ENDS_ONE)
		return;
	lean = curve[STATIONS - 1u];
	for (i = 0; i < STATIONS; i++)
		curve[i] -= lean * i / (STATIONS - 1u);
}

/* ==========================================================================
 * The board
 * ========================================================================== */

static LrgColliderComponent3D *
box_of (LrgEntity3D *entity)
{
	g_autoptr(GPtrArray) all = lrg_entity3d_get_components_of_type (entity, LRG_TYPE_COLLIDER_COMPONENT3D);
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		LrgColliderComponent3D *c = g_ptr_array_index (all, i);

		if (!lrg_collider_component3d_get_trigger (c) && lrg_component_get_enabled (LRG_COMPONENT (c)) &&
		    lrg_collider_component3d_get_kind (c) == LRG_COLLIDER3D_BOX)
			return c;
	}
	return NULL;
}

/* looks at the box and which way it lies */
static gboolean
look (LrgShelfComponent *self,
      LrgEntity3D       *entity,
      const gfloat      *gravity)
{
	LrgColliderComponent3D    *box = box_of (entity);
	g_autoptr(LrgPhysicsShape) shape = NULL;
	gfloat                     scale[3];
	gfloat                     p[3];
	gfloat                     turned[4];
	gfloat                     q[4];
	gfloat                     half[3];
	gfloat                     down[3];
	guint                      k;

	self->known = FALSE;
	if (box == NULL)
		return FALSE;
	lrg_entity3d_get_world_scale (entity, scale);
	shape = lrg_collider_component3d_build_shape (box, scale);
	if (shape == NULL)
		return FALSE;
	lrg_physics_shape_get_half_extents (shape, half);
	lrg_collider_component3d_get_local_transform (box, scale, p, turned);
	/* a box that is turned within its entity would need axes of its own */
	if (fabsf (turned[3]) < 0.9999f)
		return FALSE;
	lrg_entity3d_get_world_rotation (entity, q);
	lrg_dyn_quat_inv_rotate (q, gravity, down);
	self->up = 0;
	for (k = 1; k < 3; k++)
		if (fabsf (down[k]) > fabsf (down[self->up]))
			self->up = k;
	self->top = down[self->up] < 0.0f ? 1.0 : -1.0;
	self->along = (self->up + 1u) % 3u;
	self->across = (self->up + 2u) % 3u;
	if (half[self->across] > half[self->along])
	{
		self->along = self->across;
		self->across = (self->up + 1u) % 3u;
	}
	for (k = 0; k < 3; k++)
	{
		self->half[k] = half[k];
		self->middle[k] = p[k];
	}
	self->known = TRUE;
	return TRUE;
}

static gdouble
curve_at (LrgShelfComponent *self,
          gdouble            x)
{
	const gdouble s = CLAMP (x, 0.0, 1.0) * (STATIONS - 1u);
	const guint   i = MIN ((guint) s, STATIONS - 2u);

	return self->curve[i] + (s - i) * (self->curve[i + 1u] - self->curve[i]);
}

/* the eight corners of the piece from @x to @y (0 to 1), as it hangs */
static void
corners_of (LrgShelfComponent *self,
            gdouble            x,
            gdouble            y,
            gfloat            *out)
{
	guint i;

	for (i = 0; i < 8; i++)
	{
		const gdouble at = (i & 1u) != 0 ? y : x;
		gfloat       *p = out + 3u * i;

		p[self->along] = (gfloat) (self->middle[self->along] + (2.0 * at - 1.0) * self->half[self->along]);
		p[self->across] = (gfloat) (self->middle[self->across] + ((i & 2u) != 0 ? 1.0 : -1.0) * self->half[self->across]);
		p[self->up] = (gfloat) (self->middle[self->up] + ((i & 4u) != 0 ? 1.0 : -1.0) * self->half[self->up] - self->top * curve_at (self, at));
	}
}

/* what stands on it stands on the board as it hangs */
static void
bend_body (LrgShelfComponent *self,
           LrgDynamicsWorld  *physics,
           guint              body)
{
	static const gfloat        nowhere[3] = { 0.0f, 0.0f, 0.0f };
	static const gfloat        straight[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	g_autoptr(LrgPhysicsShape) all = lrg_physics_shape_new_compound ();
	guint                      i;

	for (i = 0; i < BENDS; i++)
	{
		g_autoptr(LrgPhysicsShape) piece = NULL;
		gfloat                     corners[24];

		corners_of (self, (gdouble) i / BENDS, (gdouble) (i + 1u) / BENDS, corners);
		piece = lrg_physics_shape_new_convex_hull (corners, 24, 0.0f, NULL);
		if (piece == NULL)
			return;
		lrg_physics_shape_compound_add_child (all, piece, nowhere, straight);
	}
	/* the first time it is made of these pieces, from then on they only move */
	if (!self->pieces || !lrg_dyn_world_bend_shape (physics, body, all))
		lrg_dynamics_world_set_shape (physics, body, all, NULL);
	self->pieces = TRUE;
}

static LrgMeshRendererComponent *
drawn_of (LrgEntity3D *entity)
{
	return (LrgMeshRendererComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
}

/* a cube that is drawn is drawn bent; a model of its own stays as it is */
static void
bend_mesh (LrgShelfComponent *self,
           LrgEntity3D       *entity)
{
	static const guint8        quads[4][4] = { { 0, 1, 3, 2 }, { 5, 4, 6, 7 }, { 1, 0, 4, 5 }, { 2, 3, 7, 6 } };
	LrgMeshRendererComponent  *drawn = drawn_of (entity);
	g_autoptr(LrgMeshData)     mesh = NULL;
	g_autoptr(GArray)          p = NULL;
	g_autoptr(GArray)          uv = NULL;
	gfloat                     scale[3];
	gboolean                   mirrored;
	guint                      i;
	guint                      k;
	guint                      q;

	if (drawn == NULL ||
	    (!self->bent_mesh && (lrg_mesh_renderer_component_get_mesh_data (drawn) != NULL || lrg_mesh_renderer_component_get_mesh_asset (drawn) != NULL ||
	                          lrg_mesh_renderer_component_get_primitive (drawn) != LRG_PRIMITIVE_CUBE)))
		return;
	lrg_entity3d_get_world_scale (entity, scale);
	/* along, across, up is a left-handed order of axes for some of them */
	mirrored = (self->along + 1u) % 3u != self->across;
	p = g_array_new (FALSE, FALSE, sizeof (gfloat));
	uv = g_array_new (FALSE, FALSE, sizeof (gfloat));
	for (i = 0; i < BENDS; i++)
	{
		gfloat c[24];

		corners_of (self, (gdouble) i / (BENDS), (gdouble) (i + 1u) / (BENDS), c);
		for (k = 0; k < 24; k++)
			c[k] /= scale[k % 3u] != 0.0f ? scale[k % 3u] : 1.0f;
		for (q = 0; q < 4; q++)
		{
			static const guint8 order[6] = { 0, 1, 2, 0, 2, 3 };

			for (k = 0; k < 6; k++)
			{
				const guint8 corner = quads[q][order[mirrored ? k : 5u - k]];
				/* each side has the whole picture, as a cube has it, along the board */
				const gfloat at[2] = { (gfloat) (i + (corner & 1u)) / BENDS, (corner & (q < 2 ? 2u : 4u)) != 0 ? 0.0f : 1.0f };

				g_array_append_vals (p, c + 3u * corner, 3);
				g_array_append_vals (uv, at, 2);
			}
		}
		if (i == 0 || i + 1u == BENDS)
		{
			static const guint8 low[6] = { 0, 2, 6, 0, 6, 4 };
			static const guint8 high[6] = { 1, 5, 7, 1, 7, 3 };
			const guint8       *end = i == 0 ? low : high;

			for (k = 0; k < 6; k++)
			{
				const guint8 corner = end[mirrored ? k : 5u - k];
				const gfloat at[2] = { (corner & 2u) != 0 ? 1.0f : 0.0f, (corner & 4u) != 0 ? 0.0f : 1.0f };

				g_array_append_vals (p, c + 3u * corner, 3);
				g_array_append_vals (uv, at, 2);
			}
		}
	}
	mesh = lrg_mesh_data_new_from_triangles ((const gfloat *) (gpointer) p->data, p->len, NULL, 0, NULL);
	if (mesh == NULL)
		return;
	lrg_mesh_data_set_uvs (mesh, (const gfloat *) (gpointer) uv->data, uv->len);
	lrg_mesh_data_compute_normals (mesh, 30.0f);
	lrg_mesh_renderer_component_set_mesh_data (drawn, mesh);
	self->bent_mesh = TRUE;
}

static void
straighten (LrgShelfComponent *self)
{
	LrgEntity3D           *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgRigidBodyComponent *body = entity != NULL ? (LrgRigidBodyComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT) : NULL;

	memset (self->load, 0, sizeof self->load);
	memset (self->speed, 0, sizeof self->speed);
	memset (self->curve, 0, sizeof self->curve);
	self->sag = self->strain = self->carries = 0.0;
	if (self->shown != 0.0 && body != NULL)
		lrg_rigid_body_component_rebuild (body);
	self->shown = 0.0;
	self->body = LRG_PHYSICS_NO_BODY;
	if (self->bent_mesh && entity != NULL && drawn_of (entity) != NULL)
		lrg_mesh_renderer_component_set_mesh_data (drawn_of (entity), NULL);
	self->bent_mesh = FALSE;
}

/* ==========================================================================
 * Breaking
 * ========================================================================== */

static LrgEntity3D *
make_half (LrgShelfComponent *self,
           LrgEntity3D       *entity,
           LrgWorld3D        *world,
           gdouble            from,
           gdouble            to)
{
	static const gchar *const told[] = { "made-of", "wetness", "lost", "charred", "temperature", "ice" };
	static const gchar *const           parts[] = { "weight", "friction", "sinking", "impacts" };
	LrgEntity3D                        *half = lrg_entity3d_new ();
	LrgWeightComponent                 *weight = _lrg_weight_component_of (entity);
	LrgMeshRendererComponent           *drawn = drawn_of (entity);
	LrgRigidBodyComponent              *body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	g_autoptr(LrgRigidBodyComponent)    moves = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	g_autoptr(LrgColliderComponent3D)   box = NULL;
	g_autofree gchar                   *name = g_strdup_printf ("%s (%s)", lrg_entity3d_get_name (entity) != NULL ? lrg_entity3d_get_name (entity) : "board",
	                                                            from > 0.0 ? "second half" : "first half");
	gfloat                              size[3];
	gfloat                              at[3];
	gfloat                              p[3];
	gfloat                              q[4];
	guint                               k;

	lrg_entity3d_get_world_position (entity, at);
	lrg_entity3d_get_world_rotation (entity, q);
	for (k = 0; k < 3; k++)
	{
		size[k] = (gfloat) self->half[k];
		p[k] = (gfloat) self->middle[k];
	}
	size[self->along] *= (gfloat) (to - from);
	p[self->along] += (gfloat) ((from + to - 1.0) * self->half[self->along]);
	/* where that piece hung, and not a hair into what holds the other one */
	p[self->up] -= (gfloat) (self->top * 0.5 * (curve_at (self, from) + curve_at (self, to)));
	lrg_dyn_quat_rotate (q, p, p);
	for (k = 0; k < 3; k++)
		at[k] += p[k];
	lrg_entity3d_set_name (half, name);
	lrg_entity3d_set_position (half, at);
	lrg_entity3d_set_rotation (half, q);
	box = lrg_collider_component3d_new_box (size[0], size[1], size[2]);
	if (body != NULL)
	{
		g_autofree gchar *layer = NULL;
		gfloat            friction;
		gfloat            bounce;

		g_object_get (body, "layer", &layer, "friction", &friction, "restitution", &bounce, NULL);
		g_object_set (moves, "layer", layer, "friction", friction, "restitution", bounce, NULL);
	}
	lrg_entity3d_add_component (half, LRG_COMPONENT (box));
	lrg_entity3d_add_component (half, LRG_COMPONENT (moves));
	if (weight != NULL)
	{
		g_autoptr(LrgWeightComponent) same = lrg_weight_component_new (NULL);

		for (k = 0; k < G_N_ELEMENTS (told); k++)
		{
			g_auto(GValue) value = G_VALUE_INIT;

			g_object_get_property (G_OBJECT (weight), told[k], &value);
			g_object_set_property (G_OBJECT (same), told[k], &value);
		}
		/* what is said of the board from outside of it holds for its halves too */
		for (k = 0; k < G_N_ELEMENTS (parts); k++)
			lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (half)), parts[k], lrg_substance_part_get_state (G_OBJECT (entity), parts[k]));
		lrg_entity3d_add_component (half, LRG_COMPONENT (same));
	}
	if (drawn != NULL)
	{
		g_autoptr(LrgMeshRendererComponent) seen = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
		gfloat                              color[4];

		g_object_set (seen, "size-x", 2.0f * size[0], "size-y", 2.0f * size[1], "size-z", 2.0f * size[2], NULL);
		lrg_mesh_renderer_component_get_color (drawn, color);
		lrg_mesh_renderer_component_set_color (seen, color[0], color[1], color[2], color[3]);
		lrg_mesh_renderer_component_set_material (seen, lrg_mesh_renderer_component_get_effective_material (drawn));
		lrg_entity3d_add_component (half, LRG_COMPONENT (seen));
	}
	lrg_world3d_add_entity (world, half);
	return half;
}

static void
hide (LrgShelfComponent *self,
      LrgEntity3D       *entity)
{
	const GType kinds[2] = { LRG_TYPE_MESH_RENDERER_COMPONENT, LRG_TYPE_RIGID_BODY_COMPONENT };
	guint       i;

	for (i = 0; i < 2; i++)
	{
		LrgComponent *c = lrg_entity3d_get_component (entity, kinds[i]);

		if (c == NULL || !lrg_component_get_enabled (c))
			continue;
		lrg_component_set_enabled (c, FALSE);
		g_set_weak_pointer (&self->hidden[i], c);
	}
	/* a collider without a body would stand there by itself */
	{
		LrgColliderComponent3D *box = box_of (entity);

		if (box != NULL)
		{
			lrg_component_set_enabled (LRG_COMPONENT (box), FALSE);
			g_set_weak_pointer (&self->hidden[2], LRG_COMPONENT (box));
		}
	}
}

gboolean
lrg_shelf_component_break (LrgShelfComponent *self,
                           gdouble            where)
{
	LrgEntity3D              *entity;
	LrgWorld3D               *world;
	LrgDynamicsWorld         *physics;
	LrgDestructibleComponent *pieces;
	gfloat                    gravity[3];
	gfloat                    p[3];
	gfloat                    q[4];
	gfloat                    at[3];
	guint                     k;

	g_return_val_if_fail (LRG_IS_SHELF_COMPONENT (self), FALSE);
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	if (self->broken || entity == NULL || physics == NULL)
		return FALSE;
	lrg_dyn_world_get_gravity (physics, gravity);
	if (!self->known && !look (self, entity, gravity))
		return FALSE;
	/* no piece is a splinter */
	where = isfinite (where) ? CLAMP (where, 0.02, 0.98) : 0.5;
	for (k = 0; k < 3; k++)
		p[k] = (gfloat) self->middle[k];
	p[self->along] += (gfloat) ((2.0 * where - 1.0) * self->half[self->along]);
	lrg_entity3d_get_world_position (entity, at);
	lrg_entity3d_get_world_rotation (entity, q);
	lrg_dyn_quat_rotate (q, p, p);
	for (k = 0; k < 3; k++)
		at[k] += p[k];
	pieces = (LrgDestructibleComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_DESTRUCTIBLE_COMPONENT);
	self->broken = TRUE;
	self->to_break = FALSE;
	self->broken_at = where;
	if (pieces == NULL || !lrg_destructible_component_fracture (pieces, at, NULL, NULL))
	{
		self->halves[0] = make_half (self, entity, world, 0.0, where);
		self->halves[1] = make_half (self, entity, world, where, 1.0);
		hide (self, entity);
	}
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_BROKEN]);
	g_signal_emit (self, broke, 0, where);
	return TRUE;
}

void
lrg_shelf_component_restore (LrgShelfComponent *self)
{
	LrgEntity3D              *entity;
	LrgDestructibleComponent *pieces;
	guint                     i;

	g_return_if_fail (LRG_IS_SHELF_COMPONENT (self));
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	for (i = 0; i < 2; i++)
	{
		if (self->halves[i] != NULL && lrg_entity3d_get_world (self->halves[i]) != NULL)
			lrg_world3d_remove_entity (lrg_entity3d_get_world (self->halves[i]), self->halves[i]);
		g_clear_object (&self->halves[i]);
	}
	for (i = 0; i < G_N_ELEMENTS (self->hidden); i++)
	{
		if (self->hidden[i] != NULL && lrg_component_get_entity (self->hidden[i]) == entity)
			lrg_component_set_enabled (self->hidden[i], TRUE);
		g_clear_weak_pointer (&self->hidden[i]);
	}
	pieces = entity != NULL ? (LrgDestructibleComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_DESTRUCTIBLE_COMPONENT) : NULL;
	if (self->broken && pieces != NULL)
		lrg_destructible_component_restore (pieces);
	straighten (self);
	self->to_break = FALSE;
	if (self->broken)
	{
		self->broken = FALSE;
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_BROKEN]);
	}
}

/* ==========================================================================
 * Blows
 * ========================================================================== */

/* A thing of @weight (N) has just come down on the board at @speed: @share of it did so
 * at @x, and strains it for this moment by more than it weighs. */
static void
add_blow (LrgShelfComponent *self,
          gdouble            weight,
          gdouble            speed,
          gdouble            x,
          gdouble            length,
          gdouble            stiff,
          gdouble            g,
          gdouble            share,
          gdouble           *loads)
{
	const guint i = MIN ((guint) x, STATIONS - 2u);
	gdouble     alone[STATIONS] = { 0.0 };
	gdouble     moment[STATIONS];
	gdouble     curve[STATIONS];
	gdouble     force;
	gdouble     gives;

	alone[i] = weight * (1.0 - (x - i));
	alone[i + 1u] = weight * (x - i);
	work_out (self->ends, length, stiff, alone, 0.0, moment, curve);
	gives = curve[i] + (x - i) * (curve[i + 1u] - curve[i]);
	force = 1.0 + sqrt (1.0 + speed * speed / (g * MAX (gives, 1e-9)));
	loads[i] += alone[i] * force * share;
	loads[i + 1u] += alone[i + 1u] * force * share;
}

/* the share of @press in all that its body does to ours */
static gdouble
share_of (LrgWorld3D     *world,
          guint           id,
          const LrgPress *press)
{
	const LrgPress *other;
	gdouble         mine = sqrt (press->force[0] * press->force[0] + press->force[1] * press->force[1] + press->force[2] * press->force[2]);
	gdouble         sum = 0.0;

	for (other = _lrg_world3d_get_presses (world, id); other != NULL; other = _lrg_world3d_next_press (world, other))
		if (other->by == press->by)
			sum += sqrt (other->force[0] * other->force[0] + other->force[1] * other->force[1] + other->force[2] * other->force[2]);
	return sum > 0.0 ? mine / sum : 0.0;
}

/* ==========================================================================
 * Each step
 * ========================================================================== */

static void
lrg_shelf_component_fixed_update (LrgComponent *component,
                                  gfloat        dt)
{
	LrgShelfComponent     *self = LRG_SHELF_COMPONENT (component);
	LrgEntity3D           *entity = lrg_component_get_entity (component);
	LrgWorld3D            *world = lrg_component_get_world3d (component);
	LrgDynamicsWorld      *physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	LrgWeightComponent    *weight;
	LrgRigidBodyComponent *body;
	LrgLayers             *layers;
	const LrgPress        *press;
	gdouble                loads[STATIONS] = { 0.0 };
	gdouble                moment[STATIONS];
	gdouble                struck[STATIONS] = { 0.0 };
	gdouble                blows[STATIONS] = { 0.0 };
	gboolean               hit = FALSE;
	gfloat                 gravity[3];
	gfloat                 at[3];
	gfloat                 q[4];
	gdouble                g;
	gdouble                length;
	gdouble                stiff;
	gdouble                frailty;
	gdouble                own;
	gdouble                sum = 0.0;
	gdouble                still;
	gdouble                w;
	gdouble                lost;
	gdouble                charred;
	gdouble                wetness;
	gdouble                temperature;
	gdouble                left_stiff;
	gdouble                left_moment;
	gboolean               weaker;
	guint                  id;
	guint                  i;

	if (self->to_break && world != NULL && entity != NULL)
	{
		(void) lrg_world3d_ensure_physics (world);
		if (lrg_shelf_component_break (self, self->broken_at))
			return;
	}
	if (self->broken || entity == NULL || physics == NULL)
		return;
	weight = lrg_component_get_enabled (component) ? _lrg_weight_component_of (entity) : NULL;
	body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	layers = weight != NULL ? lrg_weight_get_layers (lrg_weight_component_get_weight (weight), 0) : NULL;
	if (layers == NULL || body == NULL || lrg_rigid_body_component_get_body_kind (body) == LRG_DYNAMICS_BODY_DYNAMIC)
	{
		/* switched off: as it was */
		if (self->known)
			straighten (self);
		self->known = FALSE;
		return;
	}
	id = lrg_rigid_body_component_get_body_id (body);
	lrg_dyn_world_get_gravity (physics, gravity);
	g = sqrt ((gdouble) gravity[0] * gravity[0] + (gdouble) gravity[1] * gravity[1] + (gdouble) gravity[2] * gravity[2]);
	if (id == LRG_PHYSICS_NO_BODY || !(g > 0.0) || !look (self, entity, gravity))
		return;
	if (id != self->body)
	{
		/* a body made anew is straight */
		self->body = id;
		self->pieces = FALSE;
		self->shown = 0.0;
	}
	length = 2.0 * self->half[self->along];
	g_object_get (weight, "lost", &lost, "charred", &charred, "wetness", &wetness, "temperature", &temperature, NULL);
	/* an ageing3d beside it knows better than a thickness that is gone all round: how rotten
	 * it is, how warm in each layer, how far charred */
	weaker = _lrg_ageing_level_get_left (entity, &left_stiff, &left_moment);
	if (weaker)
	{
		lost = charred = 0.0;
		temperature = 293.15;
	}
	stiff = stiffness_of (layers, 2.0 * self->half[self->across], 2.0 * self->half[self->up], lost + charred, wetness, temperature, &frailty) /
	        MAX (self->bend_scale, 1e-6);
	if (weaker && stiff > 0.0)
	{
		if (!(left_moment > 1e-6) || !(left_stiff > 1e-6))
		{
			/* nothing holds it together any more */
			if (self->breaks)
				(void) lrg_shelf_component_break (self, 0.5);
			return;
		}
		/* stress by moment is @frailty by @stiff, and it bears so much less */
		stiff *= left_stiff;
		frailty *= left_stiff / left_moment;
	}
	if (!(stiff > 0.0) || !isfinite (stiff))
		return;

	/* who stands where */
	lrg_entity3d_get_world_position (entity, at);
	lrg_entity3d_get_world_rotation (entity, q);
	for (press = _lrg_world3d_get_presses (world, id); press != NULL; press = _lrg_world3d_next_press (world, press))
	{
		gdouble       force = (press->force[0] * gravity[0] + press->force[1] * gravity[1] + press->force[2] * gravity[2]) / g;
		gfloat        p[3];
		gdouble       x;
		gdouble       mass;

		p[0] = press->point[0] - at[0];
		p[1] = press->point[1] - at[1];
		p[2] = press->point[2] - at[2];
		lrg_dyn_quat_inv_rotate (q, p, p);
		x = CLAMP ((p[self->along] - self->middle[self->along]) / length + 0.5, 0.0, 1.0) * (STATIONS - 1u);
		i = MIN ((guint) x, STATIONS - 2u);
		mass = press->closing > TOUCHED ? lrg_dynamics_world_get_mass (physics, press->by) : 0.0;
		if (mass > 0.0)
		{
			const gdouble share = share_of (world, id, press);

			/* the force of a blow goes by the length of a step, its weight does not */
			force = CLAMP (force, 0.0, share * mass * g);
			add_blow (self, mass * g, press->closing, x, length, stiff, g, share, blows);
			hit = TRUE;
		}
		loads[i] += force * (1.0 - (x - i));
		loads[i + 1u] += force * (x - i);
		sum += force;
	}
	own = _lrg_weight_component_get_matter (weight) * g / length;

	/* as it would hang if all that stood still */
	work_out (self->ends, length, stiff, loads, own, moment, self->curve);
	for (still = 0.0, i = 0; i < STATIONS; i++)
		still = MAX (still, fabs (self->curve[i]));
	/* it goes there as fast as things fall, without swinging back; what is quicker than
	 * the steps of the world takes some of them */
	w = MIN (sqrt (g / MAX (still, 1e-9)), 0.3 / dt);
	for (i = 0; i < STATIONS; i++)
	{
		self->speed[i] = (self->speed[i] + dt * w * w * (loads[i] - self->load[i])) / (1.0 + 2.0 * w * dt + w * w * dt * dt);
		self->load[i] += dt * self->speed[i];
	}
	if (hit)
	{
		/* for this one moment it bears more than it carries */
		for (i = 0; i < STATIONS; i++)
			blows[i] += self->load[i];
		work_out (self->ends, length, stiff, blows, own, struck, self->curve);
	}
	work_out (self->ends, length, stiff, self->load, own, moment, self->curve);
	for (i = 0; i < STATIONS; i++)
		if (fabs (struck[i]) > fabs (moment[i]))
			moment[i] = struck[i];
	self->carries = MAX (sum / g, 0.0);
	self->sag = 0.0;
	self->strain = 0.0;
	for (i = 0; i < STATIONS; i++)
	{
		const gdouble strain = fabs (moment[i]) / stiff * frailty / MAX (self->bend_scale, 1e-6) / MAX (self->strength_scale, 1e-6);

		self->sag = MAX (self->sag, self->curve[i]);
		if (strain > self->strain)
		{
			self->strain = strain;
			self->worst = (gdouble) i / (STATIONS - 1u);
		}
	}
	if (self->breaks && self->strain >= 1.0)
	{
		lrg_shelf_component_break (self, self->worst);
		return;
	}
	/* small steps: what stands on it goes down with it and does not fall after it */
	if (self->bends && fabs (self->sag - self->shown) > 0.00003)
	{
		/* the theory is one of small bends: beyond a tenth of its length it only looks
		 * like it */
		const gdouble most = 0.25 * length;

		if (self->sag > most)
			for (i = 0; i < STATIONS; i++)
				self->curve[i] *= most / self->sag;
		self->shown = self->sag;
		/* another shape has other contacts, which those that sleep would not look for */
		for (press = _lrg_world3d_get_presses (world, id); press != NULL; press = _lrg_world3d_next_press (world, press))
			lrg_dynamics_world_wake_body (physics, press->by, NULL);
		bend_body (self, physics, id);
		bend_mesh (self, entity);
	}
}

static void
lrg_shelf_component_world_exited (LrgComponent *component,
                                  LrgWorld3D   *world)
{
	LrgShelfComponent *self = LRG_SHELF_COMPONENT (component);

	(void) world;
	/* its halves lie there still: lrg_shelf_component_restore() takes them out */
	self->body = LRG_PHYSICS_NO_BODY;
	self->shown = 0.0;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

gdouble
lrg_shelf_component_get_load (LrgShelfComponent *self)
{
	g_return_val_if_fail (LRG_IS_SHELF_COMPONENT (self), 0.0);
	return self->carries;
}

gdouble
lrg_shelf_component_get_sag (LrgShelfComponent *self)
{
	g_return_val_if_fail (LRG_IS_SHELF_COMPONENT (self), 0.0);
	return self->sag;
}

gdouble
lrg_shelf_component_get_strain (LrgShelfComponent *self)
{
	g_return_val_if_fail (LRG_IS_SHELF_COMPONENT (self), 0.0);
	return self->strain;
}

gboolean
lrg_shelf_component_is_broken (LrgShelfComponent *self)
{
	g_return_val_if_fail (LRG_IS_SHELF_COMPONENT (self), FALSE);
	return self->broken;
}

static void
lrg_shelf_component_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgShelfComponent *self = LRG_SHELF_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_ENDS:
		g_value_set_enum (value, (gint) self->ends);
		break;
	case PROP_BENDS:
		g_value_set_boolean (value, self->bends);
		break;
	case PROP_BREAKS:
		g_value_set_boolean (value, self->breaks);
		break;
	case PROP_BEND_SCALE:
		g_value_set_double (value, self->bend_scale);
		break;
	case PROP_STRENGTH_SCALE:
		g_value_set_double (value, self->strength_scale);
		break;
	case PROP_LOAD:
		g_value_set_double (value, self->carries);
		break;
	case PROP_SAG:
		g_value_set_double (value, self->sag);
		break;
	case PROP_STRAIN:
		g_value_set_double (value, self->strain);
		break;
	case PROP_BROKEN:
		g_value_set_boolean (value, self->broken);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_shelf_component_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgShelfComponent *self = LRG_SHELF_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_ENDS:
		self->ends = (LrgShelfEnds) g_value_get_enum (value);
		break;
	case PROP_BENDS:
		self->bends = g_value_get_boolean (value);
		break;
	case PROP_BREAKS:
		self->breaks = g_value_get_boolean (value);
		break;
	case PROP_BEND_SCALE:
		self->bend_scale = g_value_get_double (value);
		break;
	case PROP_STRENGTH_SCALE:
		self->strength_scale = g_value_get_double (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_shelf_component_finalize (GObject *object)
{
	LrgShelfComponent *self = LRG_SHELF_COMPONENT (object);
	guint              i;

	g_clear_object (&self->halves[0]);
	g_clear_object (&self->halves[1]);
	for (i = 0; i < G_N_ELEMENTS (self->hidden); i++)
		g_clear_weak_pointer (&self->hidden[i]);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_shelf_component_parent_class)->finalize (object);
}

static void
lrg_shelf_component_class_init (LrgShelfComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	const GParamFlags ro = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_shelf_component_finalize;
	object_class->get_property = lrg_shelf_component_get_property;
	object_class->set_property = lrg_shelf_component_set_property;
	LRG_COMPONENT_CLASS (klass)->fixed_update = lrg_shelf_component_fixed_update;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_shelf_component_world_exited;

	/**
	 * LrgShelfComponent:ends:
	 *
	 * What holds it.
	 *
	 * Since: 0.38
	 */
	properties[PROP_ENDS] = g_param_spec_enum ("ends", NULL, "What holds it", LRG_TYPE_SHELF_ENDS, LRG_SHELF_ENDS_LIE, rw);
	/**
	 * LrgShelfComponent:bends:
	 *
	 * Whether it is seen and felt to bend.  Its sag is worked out all the same.
	 *
	 * Since: 0.38
	 */
	properties[PROP_BENDS] = g_param_spec_boolean ("bends", NULL, "Bends", TRUE, rw);
	/**
	 * LrgShelfComponent:breaks:
	 *
	 * Whether it breaks when it bears too much.
	 *
	 * Since: 0.38
	 */
	properties[PROP_BREAKS] = g_param_spec_boolean ("breaks", NULL, "Breaks", TRUE, rw);
	/**
	 * LrgShelfComponent:bend-scale:
	 *
	 * Times as far as in nature.
	 *
	 * Since: 0.38
	 */
	properties[PROP_BEND_SCALE] = g_param_spec_double ("bend-scale", NULL, "Times as far as in nature", 0.0, 1000.0, 1.0, rw);
	/**
	 * LrgShelfComponent:strength-scale:
	 *
	 * Times as strong as in nature.
	 *
	 * Since: 0.38
	 */
	properties[PROP_STRENGTH_SCALE] = g_param_spec_double ("strength-scale", NULL, "Times as strong as in nature", 0.001, 1000.0, 1.0, rw);
	/**
	 * LrgShelfComponent:load:
	 *
	 * What stands on it, kg.
	 *
	 * Since: 0.38
	 */
	properties[PROP_LOAD] = g_param_spec_double ("load", NULL, "Stands on it (kg)", 0.0, G_MAXDOUBLE, 0.0, ro);
	/**
	 * LrgShelfComponent:sag:
	 *
	 * How far it hangs down, m.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SAG] = g_param_spec_double ("sag", NULL, "Hangs down (m)", 0.0, G_MAXDOUBLE, 0.0, ro);
	/**
	 * LrgShelfComponent:strain:
	 *
	 * How near it is to breaking: at 1 it does.
	 *
	 * Since: 0.38
	 */
	properties[PROP_STRAIN] = g_param_spec_double ("strain", NULL, "Breaks at 1", 0.0, G_MAXDOUBLE, 0.0, ro);
	/**
	 * LrgShelfComponent:broken:
	 *
	 * Whether it broke.
	 *
	 * Since: 0.38
	 */
	properties[PROP_BROKEN] = g_param_spec_boolean ("broken", NULL, "It broke", FALSE, ro);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgShelfComponent::broke:
	 * @self: the board
	 * @where: 0 at one end, 1 at the other
	 *
	 * It broke.
	 *
	 * Since: 0.38
	 */
	broke = g_signal_new ("broke", LRG_TYPE_SHELF_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_DOUBLE);
}

static void
lrg_shelf_component_init (LrgShelfComponent *self)
{
	self->bends = TRUE;
	self->breaks = TRUE;
	self->bend_scale = 1.0;
	self->strength_scale = 1.0;
	self->body = LRG_PHYSICS_NO_BODY;
}

LrgShelfComponent *
lrg_shelf_component_new (void)
{
	return g_object_new (LRG_TYPE_SHELF_COMPONENT, NULL);
}

/* ==========================================================================
 * LrgSaveable: whether and where it broke
 * ========================================================================== */

static const gchar *
lrg_shelf_component_get_save_id (LrgSaveable *saveable)
{
	return _lrg_make_save_id (LRG_COMPONENT (saveable), "shelf", &LRG_SHELF_COMPONENT (saveable)->save_id);
}

static gboolean
lrg_shelf_component_save (LrgSaveable     *saveable,
                          LrgSaveContext  *context,
                          GError         **error)
{
	LrgShelfComponent *self = LRG_SHELF_COMPONENT (saveable);
	gchar              number[G_ASCII_DTOSTR_BUF_SIZE];

	(void) error;
	/* a whole one has nothing to tell: the load bends it again */
	if (self->broken || self->to_break)
		lrg_save_context_write_string (context, "broken-at", g_ascii_dtostr (number, sizeof number, self->broken_at));
	return TRUE;
}

static gboolean
lrg_shelf_component_load (LrgSaveable     *saveable,
                          LrgSaveContext  *context,
                          GError         **error)
{
	LrgShelfComponent *self = LRG_SHELF_COMPONENT (saveable);
	const gchar       *text = lrg_save_context_read_string (context, "broken-at", NULL);

	(void) error;
	if (self->broken)
		lrg_shelf_component_restore (self);
	self->to_break = FALSE;
	if (text != NULL)
	{
		const gdouble where = g_ascii_strtod (text, NULL);

		/* a level that is not running yet has nothing for its halves to fall by */
		if (!lrg_shelf_component_break (self, where))
		{
			self->to_break = TRUE;
			self->broken_at = isfinite (where) ? where : 0.5;
		}
	}
	return TRUE;
}

static void
lrg_shelf_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_shelf_component_get_save_id;
	iface->save = lrg_shelf_component_save;
	iface->load = lrg_shelf_component_load;
}
