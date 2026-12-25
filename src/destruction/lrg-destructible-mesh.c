/* lrg-destructible-mesh.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructibleMesh: parts -> chunks -> one stress graph.
 *
 * Chunk life:
 *
 *   ATTACHED  a node of the graph, a static body (when the destruction
 *             world has a dynamics world) and a collision-mesh instance
 *      |  health gone (damage)         -> GONE (dust; or shards when the
 *      |                                  chunk has a child fracture)
 *      |  its island lost every anchor -> FALLING
 *   FALLING   part of a cluster: one dynamic body for the whole island.
 *             A cluster that changes speed by impact-split-speed in one
 *             step (it landed) splits into one body per chunk; a lone
 *             chunk that does it by shatter-speed shatters into its child
 *             fracture's pieces (shards) when it has one.
 *      |  the debris manager removed its body -> GONE
 *
 * Everything runs in step () in index order, so a replay or a rollback
 * peer sees the same pieces.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>

#include "lrg-destructible-mesh.h"
#include "lrg-destructible.h"
#include "lrg-destructible-private.h"
#include "lrg-destruction-world.h"
#include "lrg-debris-manager.h"
#include "lrg-damage-event.h"
#include "../core/lrg-math3d.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-dynamics-private.h"
#include "../physics/lrg-physics-layers.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../core/lrg-detmath-private.h"

#define STATE_MAGIC  (0x4c52444du)   /* "LRDM" */
#define NO_INDEX     (G_MAXUINT)
#define MESH_MAX_VERTS (65535u)

typedef struct
{
	LrgFracture            *fracture;
	LrgDestructionMaterial *material;
	gfloat                  m[16];
	gfloat                  rot[4];
	guint                   first;
	guint                   count;
	guint8                  surface[4];
	guint8                  interior[4];
	guint                   interior_material;
	gboolean                removed;      /* taken out: its chunks never stand again */
	guint                   revision;     /* restore-part: moves when its standing picture changes */
} Part;

typedef struct
{
	guint                    part;
	guint                    local;
	LrgDestructionChunkState state;
	gdouble                  health;
	gdouble                  max_health;
	gdouble                  volume;
	gdouble                  mass;
	gdouble                  carries;      /* kg that stand on it, when that is asked for */
	gfloat                   com[3];       /* world, at rest */
	gdouble                  lo[3];        /* world bounds at rest */
	gdouble                  hi[3];
	gboolean                 has_static;
	guint                    static_body;
	guint                    instance;     /* collision mesh, or invalid */
	gboolean                 in_nav;       /* a solid of the nav rebaker */
	guint                    cluster;      /* NO_INDEX when attached/gone */
	gfloat                   offset[3];    /* centre in the body frame */
	gfloat                   rot[4];       /* orientation in the body frame */
	GrlMesh                 *gpu;
} Chunk;

/* a falling body: a cluster of chunks, or one shard of a child fracture */
typedef struct
{
	gboolean                alive;
	guint                   body;
	guint                   tag;
	gfloat                  prev_v[3];
	gboolean                has_prev;
	guint                   eval_left;     /* steps its stress is still solved */
	GArray                 *chunks;        /* guint; empty for a shard */
	/* shard only */
	LrgFractureChunk       *shard;
	guint                   shard_part;
	guint                   shard_parent;
	guint                   shard_index;
	gfloat                  shard_rot[4];
	GrlMesh                *gpu;
} Body;

struct _LrgDestructibleMesh
{
	GObject              parent_instance;

	gchar               *id;
	GArray              *parts;            /* Part */
	GArray              *chunks;           /* Chunk */
	GPtrArray           *bodies;           /* Body */
	LrgStressSolver     *solver;
	gboolean             prepared;
	LrgDestructibleState state;

	gboolean             ground_anchor;
	gboolean             ground_set;
	gdouble              ground_height;
	GArray              *anchor_boxes;     /* 6 doubles each */

	LrgDestructionWorld *world;            /* weak: the world owns us */
	LrgCollisionMesh    *collision;
	LrgNavRebaker       *rebaker;
	LrgCollisionMesh    *empty_shape;      /* placeholder per chunk shape */
	GPtrArray           *chunk_shapes;     /* LrgCollisionMesh per chunk */
	GrlShader           *shader;
	Material             material;
	Shader               default_shader;
	gboolean             material_ready;

	GArray              *bond_rest;        /* 6 doubles per bond: centroid, normal */
	gboolean             dirty;
	guint                settle;           /* solves left after a change */
	guint                settle_steps;
	guint                cluster_eval_steps;
	guint                next_tag;

	gdouble              strength_scale;
	guint                iterations;
	guint                max_breaks;
	gdouble              split_speed;
	gdouble              shatter_speed;
	gdouble              impulse_duration;
	gdouble              anchor_tolerance;
	gdouble              bond_tolerance;
	guint                debris_layer;
	guint                parts_epoch;      /* restore-part: added to every part's revision */
};

enum
{
	PROP_0,
	PROP_STRENGTH_SCALE,
	PROP_SOLVE_ITERATIONS,
	PROP_MAX_BREAKS,
	PROP_IMPACT_SPLIT_SPEED,
	PROP_SHATTER_SPEED,
	PROP_IMPULSE_DURATION,
	PROP_ANCHOR_TOLERANCE,
	PROP_BOND_TOLERANCE,
	PROP_DEBRIS_LAYER,
	PROP_SETTLE_STEPS,
	PROP_CLUSTER_EVAL_STEPS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void lrg_destructible_mesh_destructible_init (LrgDestructibleInterface *iface);
static void lrg_destructible_mesh_sim_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDestructibleMesh, lrg_destructible_mesh, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL,
                                                      lrg_destructible_mesh_sim_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DESTRUCTIBLE,
                                                      lrg_destructible_mesh_destructible_init))

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static Chunk *
chunk_at (LrgDestructibleMesh *self,
          guint                i)
{
	return &g_array_index (self->chunks, Chunk, i);
}

static Part *
part_at (LrgDestructibleMesh *self,
         guint                i)
{
	return &g_array_index (self->parts, Part, i);
}

static const LrgFractureChunk *
fchunk (LrgDestructibleMesh *self,
        const Chunk         *c)
{
	return lrg_fracture_get_chunk (part_at (self, c->part)->fracture, c->local);
}

static void
body_free (gpointer data)
{
	Body *b = data;

	g_clear_pointer (&b->chunks, g_array_unref);
	g_clear_pointer (&b->shard, lrg_fracture_chunk_unref);
	g_clear_object (&b->gpu);
	g_free (b);
}

static LrgDynamicsWorld *
dynamics_of (LrgDestructibleMesh *self)
{
	return self->world != NULL ? lrg_destruction_world_get_dynamics (self->world) : NULL;
}

/* transform_point:
 * @m * (p, 1) for a column-major matrix. */
static void
transform_point (const gfloat *m,
                 const gfloat *p,
                 gfloat       *out)
{
	gfloat x = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
	gfloat y = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
	gfloat z = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];

	out[0] = x;
	out[1] = y;
	out[2] = z;
}

/* is_rigid:
 * Whether the upper 3x3 of @m is a rotation (unit, orthogonal columns,
 * determinant +1) within 1e-3, and the matrix finite and affine. */
static gboolean
is_rigid (const gfloat *m)
{
	guint i;
	guint j;

	for (i = 0; i < 16; i++)
		if (!isfinite (m[i]))
			return FALSE;
	if (fabsf (m[3]) > 1e-6f || fabsf (m[7]) > 1e-6f || fabsf (m[11]) > 1e-6f || fabsf (m[15] - 1.0f) > 1e-6f)
		return FALSE;
	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++)
		{
			gfloat d = m[4 * i] * m[4 * j] + m[4 * i + 1] * m[4 * j + 1] + m[4 * i + 2] * m[4 * j + 2];

			if (fabsf (d - (i == j ? 1.0f : 0.0f)) > 1e-3f)
				return FALSE;
		}
	return TRUE;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void remove_all_bodies (LrgDestructibleMesh *self);
static void remove_static (LrgDestructibleMesh *self, Chunk *c);
static void ensure_statics (LrgDestructibleMesh *self);
static void sync_collision (LrgDestructibleMesh *self);
static LrgDestructibleState compute_state (LrgDestructibleMesh *self);
static void update_state (LrgDestructibleMesh *self, gboolean emit);
static void grow (LrgDestructibleMesh *self, guint p);
static guint drop_part_chunks (LrgDestructibleMesh *self, guint p);

static void
lrg_destructible_mesh_dispose (GObject *object)
{
	LrgDestructibleMesh *self = LRG_DESTRUCTIBLE_MESH (object);

	remove_all_bodies (self);
	lrg_destructible_mesh_set_collision_mesh (self, NULL);
	lrg_destructible_mesh_set_nav_rebaker (self, NULL);
	G_OBJECT_CLASS (lrg_destructible_mesh_parent_class)->dispose (object);
}

static void
lrg_destructible_mesh_finalize (GObject *object)
{
	LrgDestructibleMesh *self = LRG_DESTRUCTIBLE_MESH (object);
	guint                i;

	lrg_destructible_mesh_release_gpu (self);
	for (i = 0; i < self->parts->len; i++)
	{
		g_clear_object (&part_at (self, i)->fracture);
		g_clear_object (&part_at (self, i)->material);
	}
	g_clear_pointer (&self->parts, g_array_unref);
	g_clear_pointer (&self->chunks, g_array_unref);
	g_clear_pointer (&self->bodies, g_ptr_array_unref);
	g_clear_pointer (&self->anchor_boxes, g_array_unref);
	g_clear_pointer (&self->bond_rest, g_array_unref);
	g_clear_pointer (&self->chunk_shapes, g_ptr_array_unref);
	g_clear_object (&self->empty_shape);
	g_clear_object (&self->solver);
	g_clear_object (&self->shader);
	g_free (self->id);
	G_OBJECT_CLASS (lrg_destructible_mesh_parent_class)->finalize (object);
}

static void
lrg_destructible_mesh_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgDestructibleMesh *self = LRG_DESTRUCTIBLE_MESH (object);

	switch (prop_id)
	{
	case PROP_STRENGTH_SCALE:
		g_value_set_double (value, self->strength_scale);
		break;
	case PROP_SOLVE_ITERATIONS:
		g_value_set_uint (value, self->iterations);
		break;
	case PROP_MAX_BREAKS:
		g_value_set_uint (value, self->max_breaks);
		break;
	case PROP_IMPACT_SPLIT_SPEED:
		g_value_set_double (value, self->split_speed);
		break;
	case PROP_SHATTER_SPEED:
		g_value_set_double (value, self->shatter_speed);
		break;
	case PROP_IMPULSE_DURATION:
		g_value_set_double (value, self->impulse_duration);
		break;
	case PROP_ANCHOR_TOLERANCE:
		g_value_set_double (value, self->anchor_tolerance);
		break;
	case PROP_BOND_TOLERANCE:
		g_value_set_double (value, self->bond_tolerance);
		break;
	case PROP_DEBRIS_LAYER:
		g_value_set_uint (value, self->debris_layer);
		break;
	case PROP_SETTLE_STEPS:
		g_value_set_uint (value, self->settle_steps);
		break;
	case PROP_CLUSTER_EVAL_STEPS:
		g_value_set_uint (value, self->cluster_eval_steps);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destructible_mesh_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgDestructibleMesh *self = LRG_DESTRUCTIBLE_MESH (object);

	switch (prop_id)
	{
	case PROP_STRENGTH_SCALE:
		self->strength_scale = g_value_get_double (value);
		if (self->solver != NULL)
			g_object_set (self->solver, "strength-scale", self->strength_scale, NULL);
		self->dirty = TRUE;
		self->settle = self->settle_steps;
		break;
	case PROP_SOLVE_ITERATIONS:
		self->iterations = g_value_get_uint (value);
		if (self->solver != NULL)
			g_object_set (self->solver, "iterations", self->iterations, NULL);
		break;
	case PROP_MAX_BREAKS:
		self->max_breaks = g_value_get_uint (value);
		if (self->solver != NULL)
			g_object_set (self->solver, "max-breaks", self->max_breaks, NULL);
		break;
	case PROP_IMPACT_SPLIT_SPEED:
		self->split_speed = g_value_get_double (value);
		break;
	case PROP_SHATTER_SPEED:
		self->shatter_speed = g_value_get_double (value);
		break;
	case PROP_IMPULSE_DURATION:
		self->impulse_duration = g_value_get_double (value);
		break;
	case PROP_ANCHOR_TOLERANCE:
		self->anchor_tolerance = g_value_get_double (value);
		break;
	case PROP_BOND_TOLERANCE:
		self->bond_tolerance = g_value_get_double (value);
		break;
	case PROP_DEBRIS_LAYER:
		self->debris_layer = g_value_get_uint (value);
		break;
	case PROP_SETTLE_STEPS:
		self->settle_steps = g_value_get_uint (value);
		break;
	case PROP_CLUSTER_EVAL_STEPS:
		self->cluster_eval_steps = g_value_get_uint (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destructible_mesh_class_init (LrgDestructibleMeshClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GParamFlags   rw = G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_destructible_mesh_dispose;
	object_class->finalize = lrg_destructible_mesh_finalize;
	object_class->get_property = lrg_destructible_mesh_get_property;
	object_class->set_property = lrg_destructible_mesh_set_property;

	/**
	 * LrgDestructibleMesh:strength-scale:
	 *
	 * Multiplies every bond strength (#LrgStressSolver:strength-scale).
	 * 1 is the materials' real strength; games usually want less.
	 *
	 * Since: 0.16
	 */
	properties[PROP_STRENGTH_SCALE] =
		g_param_spec_double ("strength-scale", NULL, NULL, 1.0e-9, 1.0e9, 1.0, rw);

	/**
	 * LrgDestructibleMesh:solve-iterations:
	 *
	 * Stress solver iterations (#LrgStressSolver:iterations) per step in
	 * which something changed.
	 *
	 * Since: 0.16
	 */
	properties[PROP_SOLVE_ITERATIONS] =
		g_param_spec_uint ("solve-iterations", NULL, NULL, 1, 100000, 64, rw);

	/**
	 * LrgDestructibleMesh:max-breaks:
	 *
	 * Bonds broken by overload per step (0 = all at once). A few per
	 * step make a building fail progressively.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MAX_BREAKS] =
		g_param_spec_uint ("max-breaks", NULL, NULL, 0, G_MAXUINT, 4, rw);

	/**
	 * LrgDestructibleMesh:impact-split-speed:
	 *
	 * A falling cluster whose velocity changes by this much (m/s) in one
	 * step splits into its chunks.
	 *
	 * Since: 0.16
	 */
	properties[PROP_IMPACT_SPLIT_SPEED] =
		g_param_spec_double ("impact-split-speed", NULL, NULL, 0.0, 1.0e6, 3.0, rw);

	/**
	 * LrgDestructibleMesh:shatter-speed:
	 *
	 * A lone falling chunk with a child fracture whose velocity changes by
	 * this much (m/s) in one step shatters into the child's pieces.
	 *
	 * Since: 0.16
	 */
	properties[PROP_SHATTER_SPEED] =
		g_param_spec_double ("shatter-speed", NULL, NULL, 0.0, 1.0e6, 6.0, rw);

	/**
	 * LrgDestructibleMesh:impulse-duration:
	 *
	 * The time (s) over which a damage event's impulse is taken to act
	 * when it loads the stress graph: impulse / duration is the force.
	 *
	 * Since: 0.16
	 */
	properties[PROP_IMPULSE_DURATION] =
		g_param_spec_double ("impulse-duration", NULL, NULL, 1.0e-4, 10.0, 0.05, rw);

	/**
	 * LrgDestructibleMesh:anchor-tolerance:
	 *
	 * How close (m) a chunk's bottom must be to the ground anchor.
	 *
	 * Since: 0.16
	 */
	properties[PROP_ANCHOR_TOLERANCE] =
		g_param_spec_double ("anchor-tolerance", NULL, NULL, 0.0, 1.0e3, 0.02, rw);

	/**
	 * LrgDestructibleMesh:bond-tolerance:
	 *
	 * How far apart (m) faces of two parts may be and still bond.
	 *
	 * Since: 0.16
	 */
	properties[PROP_BOND_TOLERANCE] =
		g_param_spec_double ("bond-tolerance", NULL, NULL, 0.0, 1.0, 0.01, rw);

	/**
	 * LrgDestructibleMesh:debris-layer:
	 *
	 * The object layer of falling bodies.
	 *
	 * Since: 0.16
	 */
	properties[PROP_DEBRIS_LAYER] =
		g_param_spec_uint ("debris-layer", NULL, NULL, 0, 31, LRG_PHYSICS_LAYER_DEBRIS, rw);

	/**
	 * LrgDestructibleMesh:settle-steps:
	 *
	 * Steps the stress graph keeps solving after a change (damage,
	 * broken bonds). Each solve continues where the last stopped (warm
	 * start), so a large structure converges over these steps; stopping
	 * after one solve would underestimate its loads.
	 *
	 * Since: 0.16
	 */
	properties[PROP_SETTLE_STEPS] =
		g_param_spec_uint ("settle-steps", NULL, NULL, 1, 10000, 30, rw);

	/**
	 * LrgDestructibleMesh:cluster-eval-steps:
	 *
	 * Steps a falling cluster's own structure is evaluated after it broke
	 * off: anchored where it touches something, solved, split where it
	 * cannot carry itself (0 turns this off).
	 *
	 * Since: 0.16
	 */
	properties[PROP_CLUSTER_EVAL_STEPS] =
		g_param_spec_uint ("cluster-eval-steps", NULL, NULL, 0, 100000, 240, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_destructible_mesh_init (LrgDestructibleMesh *self)
{
	self->parts = g_array_new (FALSE, TRUE, sizeof (Part));
	self->chunks = g_array_new (FALSE, TRUE, sizeof (Chunk));
	self->bodies = g_ptr_array_new_with_free_func (body_free);
	self->anchor_boxes = g_array_new (FALSE, FALSE, sizeof (gdouble));
	self->bond_rest = g_array_new (FALSE, FALSE, sizeof (gdouble));
	self->chunk_shapes = g_ptr_array_new_with_free_func (g_object_unref);
	self->ground_anchor = TRUE;
	self->strength_scale = 1.0;
	self->iterations = 64;
	self->max_breaks = 4;
	self->split_speed = 3.0;
	self->shatter_speed = 6.0;
	self->impulse_duration = 0.05;
	self->anchor_tolerance = 0.02;
	self->bond_tolerance = 0.01;
	self->debris_layer = LRG_PHYSICS_LAYER_DEBRIS;
	self->settle_steps = 30;
	self->cluster_eval_steps = 240;
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
}

LrgDestructibleMesh *
lrg_destructible_mesh_new (const gchar *id)
{
	LrgDestructibleMesh *self;

	g_return_val_if_fail (id != NULL && *id != '\0', NULL);

	self = g_object_new (LRG_TYPE_DESTRUCTIBLE_MESH, NULL);
	self->id = g_strdup (id);
	return self;
}

/* ==========================================================================
 * Parts and anchors
 * ========================================================================== */

guint
lrg_destructible_mesh_add_part (LrgDestructibleMesh     *self,
                                LrgFracture             *fracture,
                                LrgDestructionMaterial  *material,
                                const gfloat            *matrix,
                                GError                 **error)
{
	Part   p;
	guint8 c[4];
	guint  k;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), LRG_STRESS_SOLVER_NONE);
	g_return_val_if_fail (LRG_IS_FRACTURE (fracture), LRG_STRESS_SOLVER_NONE);
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (material), LRG_STRESS_SOLVER_NONE);

	if (!lrg_fracture_is_built (fracture) || lrg_fracture_get_chunk_count (fracture) == 0 ||
	    (matrix != NULL && !is_rigid (matrix)))
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "A part needs a built fracture and a rigid matrix");
		return LRG_STRESS_SOLVER_NONE;
	}
	memset (&p, 0, sizeof (p));
	p.fracture = g_object_ref (fracture);
	p.material = g_object_ref (material);
	if (matrix != NULL)
		memcpy (p.m, matrix, sizeof (p.m));
	else
		lrg_math3d_identity (p.m);
	lrg_math3d_matrix_to_quat (p.m, p.rot);
	g_object_get (fracture, "interior-material", &p.interior_material, NULL);
	lrg_destruction_material_get_debris_color (material, c);
	memcpy (p.surface, c, 4);
	for (k = 0; k < 3; k++)
		p.interior[k] = (guint8) (c[k] * 0.65);
	p.interior[3] = c[3];
	g_array_append_val (self->parts, p);
	/* a standing structure takes the part in at once (0.16.4) */
	if (self->prepared)
		grow (self, self->parts->len - 1);
	return self->parts->len - 1;
}

gboolean
lrg_destructible_mesh_remove_part (LrgDestructibleMesh *self,
                                   guint                part)
{
	Part *p;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), FALSE);

	if (part >= self->parts->len || part_at (self, part)->removed)
		return FALSE;
	p = part_at (self, part);
	p->removed = TRUE;
	if (!self->prepared)
		return TRUE;
	/* the rest carries on without it: what hung from it falls at the
	 * next step */
	if (drop_part_chunks (self, part) > 0)
	{
		lrg_stress_solver_update_islands (self->solver);
		self->dirty = TRUE;
		self->settle = self->settle_steps;
	}
	sync_collision (self);
	update_state (self, TRUE);
	if (self->world != NULL)
		lrg_destruction_world_refresh_private (self->world, LRG_DESTRUCTIBLE (self));
	return TRUE;
}

gboolean
lrg_destructible_mesh_is_part_removed (LrgDestructibleMesh *self,
                                       guint                part)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), FALSE);
	return part < self->parts->len && part_at (self, part)->removed;
}

gboolean
lrg_destructible_mesh_get_part_chunks (LrgDestructibleMesh *self,
                                       guint                part,
                                       guint               *first,
                                       guint               *count)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), FALSE);

	if (!self->prepared || part >= self->parts->len)
		return FALSE;
	if (first != NULL)
		*first = part_at (self, part)->first;
	if (count != NULL)
		*count = part_at (self, part)->count;
	return TRUE;
}

guint
lrg_destructible_mesh_get_part_count (LrgDestructibleMesh *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), 0);
	return self->parts->len;
}

LrgFracture *
lrg_destructible_mesh_get_part_fracture (LrgDestructibleMesh *self,
                                         guint                part)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), NULL);
	return part < self->parts->len ? part_at (self, part)->fracture : NULL;
}

LrgDestructionMaterial *
lrg_destructible_mesh_get_part_material (LrgDestructibleMesh *self,
                                         guint                part)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), NULL);
	return part < self->parts->len ? part_at (self, part)->material : NULL;
}

void
lrg_destructible_mesh_set_ground_anchor (LrgDestructibleMesh *self,
                                         gboolean             enabled,
                                         gdouble              height)
{
	g_return_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self));
	g_return_if_fail (!self->prepared);
	self->ground_anchor = enabled;
	self->ground_set = TRUE;
	self->ground_height = isfinite (height) ? height : 0.0;
}

void
lrg_destructible_mesh_add_anchor_box (LrgDestructibleMesh *self,
                                      const gdouble       *min,
                                      const gdouble       *max)
{
	g_return_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self));
	g_return_if_fail (min != NULL && max != NULL);
	/* after preparing, a box anchors the parts added from then on */
	g_array_append_vals (self->anchor_boxes, min, 3);
	g_array_append_vals (self->anchor_boxes, max, 3);
}

void
lrg_destructible_mesh_clear_anchors (LrgDestructibleMesh *self)
{
	g_return_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self));
	g_return_if_fail (!self->prepared);
	g_array_set_size (self->anchor_boxes, 0);
	self->ground_anchor = FALSE;
	self->ground_set = TRUE;
}

/* ==========================================================================
 * Prepare
 * ========================================================================== */

/* chunk_world_bounds:
 * The world box of a chunk's source bounds under its part's matrix. */
static void
chunk_world_bounds (const Part             *p,
                    const LrgFractureChunk *fc,
                    gdouble                *lo,
                    gdouble                *hi)
{
	gfloat bl[3];
	gfloat bh[3];
	guint  i;
	guint  k;

	lrg_fracture_chunk_get_bounds (fc, bl, bh);
	for (k = 0; k < 3; k++)
	{
		lo[k] = G_MAXDOUBLE;
		hi[k] = -G_MAXDOUBLE;
	}
	for (i = 0; i < 8; i++)
	{
		gfloat c[3] = { (i & 1) ? bh[0] : bl[0], (i & 2) ? bh[1] : bl[1], (i & 4) ? bh[2] : bl[2] };
		gfloat w[3];

		transform_point (p->m, c, w);
		for (k = 0; k < 3; k++)
		{
			lo[k] = MIN (lo[k], (gdouble) w[k]);
			hi[k] = MAX (hi[k], (gdouble) w[k]);
		}
	}
}

static gboolean
boxes_touch (const gdouble *alo,
             const gdouble *ahi,
             const gdouble *blo,
             const gdouble *bhi,
             gdouble        tol)
{
	guint k;

	for (k = 0; k < 3; k++)
		if (ahi[k] + tol < blo[k] || bhi[k] + tol < alo[k])
			return FALSE;
	return TRUE;
}

static void
rotate_vector (const gfloat *m,
               const gfloat *v,
               gdouble      *out)
{
	out[0] = (gdouble) m[0] * v[0] + (gdouble) m[4] * v[1] + (gdouble) m[8] * v[2];
	out[1] = (gdouble) m[1] * v[0] + (gdouble) m[5] * v[1] + (gdouble) m[9] * v[2];
	out[2] = (gdouble) m[2] * v[0] + (gdouble) m[6] * v[1] + (gdouble) m[10] * v[2];
}

/* add_part_chunks:
 * Appends part @p's chunks and their stress nodes (mass from the part's
 * material density). @lowest is lowered to the lowest chunk bottom. */
static void
add_part_chunks (LrgDestructibleMesh *self,
                 guint                p,
                 gdouble             *lowest)
{
	Part   *part = part_at (self, p);
	gdouble density = lrg_destruction_material_get_density (part->material);
	guint   i;
	guint   k;

	part->first = self->chunks->len;
	part->count = lrg_fracture_get_chunk_count (part->fracture);
	for (i = 0; i < part->count; i++)
	{
		const LrgFractureChunk *fc = lrg_fracture_get_chunk (part->fracture, i);
		Chunk                   c;
		gfloat                  com[3];
		gdouble                 pos[3];
		gdouble                 side;

		memset (&c, 0, sizeof (c));
		c.part = p;
		c.local = i;
		c.state = LRG_DESTRUCTION_CHUNK_ATTACHED;
		c.volume = lrg_fracture_chunk_get_volume (fc);
		c.mass = MAX (density * c.volume, 1.0e-6);
		c.max_health = lrg_destruction_material_health_for_volume (part->material, c.volume);
		c.health = c.max_health;
		c.instance = LRG_COLLISION_MESH_INVALID_INSTANCE;
		c.cluster = NO_INDEX;
		c.rot[3] = 1.0f;
		lrg_fracture_chunk_get_center_of_mass (fc, com);
		transform_point (part->m, com, c.com);
		chunk_world_bounds (part, fc, c.lo, c.hi);
		*lowest = MIN (*lowest, c.lo[1]);
		for (k = 0; k < 3; k++)
			pos[k] = c.com[k];
		side = lrg_det_cbrt (MAX (c.volume, 1.0e-12));
		lrg_stress_solver_add_node (self->solver, pos, c.mass, c.mass * side * side / 6.0, FALSE);
		g_array_append_val (self->chunks, c);
	}
}

/* bond_part:
 * The bonds inside part @p: its fracture's bonds, moved into the world. */
static void
bond_part (LrgDestructibleMesh *self,
           guint                p)
{
	Part   *part = part_at (self, p);
	gdouble t = lrg_destruction_material_get_tensile_strength (part->material);
	gdouble cs = lrg_destruction_material_get_compressive_strength (part->material);
	gdouble sh = lrg_destruction_material_get_shear_strength (part->material);
	guint   i;
	guint   k;

	for (i = 0; i < lrg_fracture_get_bond_count (part->fracture); i++)
	{
		guint   a;
		guint   b;
		gfloat  area;
		gfloat  centroid[3];
		gfloat  normal[3];
		gfloat  wc[3];
		gdouble c[3];
		gdouble n[3];

		if (!lrg_fracture_get_bond (part->fracture, i, &a, &b, &area, centroid, normal))
			continue;
		transform_point (part->m, centroid, wc);
		rotate_vector (part->m, normal, n);
		for (k = 0; k < 3; k++)
			c[k] = wc[k];
		lrg_stress_solver_add_bond (self->solver, part->first + a, part->first + b, c, n, area, t, cs, sh);
	}
}

/* bond_touching:
 * Bonds between chunks of different parts whose faces lie on each other,
 * with the weaker material's strengths, for every pair (i, j), i < j,
 * where j >= @start: @start 0 bonds everything (prepare), the first new
 * chunk bonds a part added later to what stands. Only attached chunks
 * bond (a chunk that broke off or fell has left its rest place). The
 * pair order is the one prepare always used, so the graph of a structure
 * built at once is unchanged.
 *
 * restore-part (0.17): a pair one of whose chunks is down while its part
 * still belongs to the structure (damage, not an edit) gets its bond
 * record all the same, broken from the start (a latent bond). It carries
 * nothing, so the structure behaves as before, but the graph of a part
 * that joined beside damage is now the graph it would have had joining
 * beside whole neighbours: lrg_destructible_mesh_restore_part() and
 * lrg_destructible_restore() can bond the pair when the chunk stands
 * again without growing the graph (which would refuse every state saved
 * before), and a structure rebuilt from its member list has the bonds of
 * the original whatever was damaged when a member joined. Chunks of a
 * removed part never stand again and get no record, as before. */
static void
bond_touching (LrgDestructibleMesh *self,
               guint                start)
{
	guint i;
	guint j;
	guint k;

	for (i = 0; i < self->chunks->len; i++)
	{
		for (j = MAX (i + 1, start); j < self->chunks->len; j++)
		{
			Chunk  *ci = chunk_at (self, i);
			Chunk  *cj = chunk_at (self, j);
			Part   *pi;
			Part   *pj;
			gfloat  area;
			gfloat  centroid[3];
			gfloat  normal[3];
			gdouble c[3];
			gdouble n[3];
			guint   bond;

			if (ci->part == cj->part ||
			    !boxes_touch (ci->lo, ci->hi, cj->lo, cj->hi, self->bond_tolerance))
				continue;
			pi = part_at (self, ci->part);
			pj = part_at (self, cj->part);
			/* restore-part: a chunk that is down bonds (latently) only
			 * while its part belongs */
			if ((ci->state != LRG_DESTRUCTION_CHUNK_ATTACHED && pi->removed) ||
			    (cj->state != LRG_DESTRUCTION_CHUNK_ATTACHED && pj->removed))
				continue;
			area = lrg_fracture_chunk_get_contact (fchunk (self, ci), pi->m, fchunk (self, cj), pj->m,
			                                       (gfloat) self->bond_tolerance, centroid, normal);
			if (!(area > 1.0e-6f))
				continue;
			for (k = 0; k < 3; k++)
			{
				c[k] = centroid[k];
				n[k] = normal[k];
			}
			bond = lrg_stress_solver_add_bond (self->solver, i, j, c, n, area,
			                                   MIN (lrg_destruction_material_get_tensile_strength (pi->material),
			                                        lrg_destruction_material_get_tensile_strength (pj->material)),
			                                   MIN (lrg_destruction_material_get_compressive_strength (pi->material),
			                                        lrg_destruction_material_get_compressive_strength (pj->material)),
			                                   MIN (lrg_destruction_material_get_shear_strength (pi->material),
			                                        lrg_destruction_material_get_shear_strength (pj->material)));
			/* restore-part: latent while one of the two is down */
			if (bond != LRG_STRESS_SOLVER_NONE && (ci->state != LRG_DESTRUCTION_CHUNK_ATTACHED ||
			                                       cj->state != LRG_DESTRUCTION_CHUNK_ATTACHED))
				lrg_stress_solver_break_bond (self->solver, bond);
		}
	}
}

/* anchor_chunks:
 * Anchors chunks @start.. on the ground or in an anchor box. */
static void
anchor_chunks (LrgDestructibleMesh *self,
               guint                start)
{
	guint i;
	guint j;

	for (i = start; i < self->chunks->len; i++)
	{
		Chunk   *c = chunk_at (self, i);
		gboolean anchored = self->ground_anchor && c->lo[1] <= self->ground_height + self->anchor_tolerance;

		for (j = 0; !anchored && j + 5 < self->anchor_boxes->len; j += 6)
		{
			const gdouble *box = &g_array_index (self->anchor_boxes, gdouble, j);

			anchored = boxes_touch (c->lo, c->hi, box, box + 3, 0.0);
		}
		lrg_stress_solver_set_node_anchored (self->solver, i, anchored);
	}
}

/* record_bond_rest:
 * The frames of bonds @first.. where the structure stands: falling
 * clusters move them with their bodies. */
static void
record_bond_rest (LrgDestructibleMesh *self,
                  guint                first)
{
	guint i;

	g_array_set_size (self->bond_rest, 6 * lrg_stress_solver_get_bond_count (self->solver));
	for (i = first; i < lrg_stress_solver_get_bond_count (self->solver); i++)
		lrg_stress_solver_get_bond_frame (self->solver, i, &g_array_index (self->bond_rest, gdouble, 6 * i),
		                                  &g_array_index (self->bond_rest, gdouble, 6 * i + 3), NULL);
}

/* drop_part_chunks:
 * Takes a removed part's attached chunks out of the structure: gone
 * without debris, their nodes (and so their bonds) out of the graph,
 * their static bodies out of the world. Chunks already falling stay
 * debris. */
static guint
drop_part_chunks (LrgDestructibleMesh *self,
                  guint                p)
{
	Part  *part = part_at (self, p);
	guint  i;
	guint  dropped = 0;

	for (i = part->first; i < part->first + part->count; i++)
	{
		Chunk *c = chunk_at (self, i);

		if (c->state != LRG_DESTRUCTION_CHUNK_ATTACHED)
			continue;
		c->state = LRG_DESTRUCTION_CHUNK_GONE;
		c->health = 0.0;
		part->revision++;
		lrg_stress_solver_remove_node (self->solver, i);
		remove_static (self, c);
		dropped++;
	}
	return dropped;
}

gboolean
lrg_destructible_mesh_prepare (LrgDestructibleMesh  *self,
                               GError              **error)
{
	gdouble lowest = G_MAXDOUBLE;
	gdouble ignored = G_MAXDOUBLE;
	guint   p;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), FALSE);

	if (self->prepared)
		return TRUE;
	if (self->parts->len == 0)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "A destructible mesh needs at least one part");
		return FALSE;
	}

	self->solver = lrg_stress_solver_new ();
	g_object_set (self->solver, "iterations", self->iterations, "strength-scale", self->strength_scale,
	              "max-breaks", self->max_breaks, NULL);

	/* chunks and nodes, bonds inside each part, bonds between touching
	 * parts, anchors */
	for (p = 0; p < self->parts->len; p++)
		add_part_chunks (self, p, part_at (self, p)->removed ? &ignored : &lowest);
	for (p = 0; p < self->parts->len; p++)
		bond_part (self, p);
	bond_touching (self, 0);
	/* the default ground: the lowest point of the parts that stand */
	if (!self->ground_set)
		self->ground_height = lowest < G_MAXDOUBLE ? lowest : 0.0;
	anchor_chunks (self, 0);
	record_bond_rest (self, 0);
	/* parts removed before preparing keep their indices but never stand */
	for (p = 0; p < self->parts->len; p++)
		if (part_at (self, p)->removed)
			drop_part_chunks (self, p);
	lrg_stress_solver_update_islands (self->solver);
	self->prepared = TRUE;
	self->dirty = TRUE;
	self->settle = self->settle_steps;
	self->state = compute_state (self);
	return TRUE;
}

/* grow:
 * Builds part @p (just added to a prepared destructible) into the
 * standing structure: its chunks, nodes and bonds, bonds to the attached
 * chunks it touches, anchors, then statics and collision. */
static void
grow (LrgDestructibleMesh *self,
      guint                p)
{
	gdouble lowest = G_MAXDOUBLE;
	guint   start = self->chunks->len;
	guint   first_bond = lrg_stress_solver_get_bond_count (self->solver);

	add_part_chunks (self, p, &lowest);
	bond_part (self, p);
	bond_touching (self, start);
	anchor_chunks (self, start);
	record_bond_rest (self, first_bond);
	lrg_stress_solver_update_islands (self->solver);
	self->dirty = TRUE;
	self->settle = self->settle_steps;
	ensure_statics (self);
	sync_collision (self);
	update_state (self, TRUE);
	/* the bounds grew: the world's index sees the new part at once (an
	 * event queued this tick must reach it), not after the next step */
	if (self->world != NULL)
		lrg_destruction_world_refresh_private (self->world, LRG_DESTRUCTIBLE (self));
}

gboolean
lrg_destructible_mesh_is_prepared (LrgDestructibleMesh *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), FALSE);
	return self->prepared;
}

LrgStressSolver *
lrg_destructible_mesh_get_stress_solver (LrgDestructibleMesh *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), NULL);
	return self->solver;
}

/* ==========================================================================
 * Chunk queries
 * ========================================================================== */

guint
lrg_destructible_mesh_get_chunk_count (LrgDestructibleMesh *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), 0);
	return self->chunks->len;
}

const LrgFractureChunk *
lrg_destructible_mesh_get_chunk (LrgDestructibleMesh *self,
                                 guint                chunk,
                                 guint               *part)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), NULL);
	if (chunk >= self->chunks->len)
		return NULL;
	if (part != NULL)
		*part = chunk_at (self, chunk)->part;
	return fchunk (self, chunk_at (self, chunk));
}

LrgDestructionChunkState
lrg_destructible_mesh_get_chunk_state (LrgDestructibleMesh *self,
                                       guint                chunk)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), LRG_DESTRUCTION_CHUNK_GONE);
	return chunk < self->chunks->len ? chunk_at (self, chunk)->state : LRG_DESTRUCTION_CHUNK_GONE;
}

gdouble
lrg_destructible_mesh_get_chunk_health (LrgDestructibleMesh *self,
                                        guint                chunk,
                                        gdouble             *max_health)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), 0.0);
	if (chunk >= self->chunks->len)
		return 0.0;
	if (max_health != NULL)
		*max_health = chunk_at (self, chunk)->max_health;
	return chunk_at (self, chunk)->health;
}

gboolean
lrg_destructible_mesh_get_chunk_body (LrgDestructibleMesh *self,
                                      guint                chunk,
                                      guint               *body)
{
	Chunk *c;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), FALSE);
	if (chunk >= self->chunks->len)
		return FALSE;
	c = chunk_at (self, chunk);
	if (c->state == LRG_DESTRUCTION_CHUNK_ATTACHED && c->has_static)
	{
		if (body != NULL)
			*body = c->static_body;
		return TRUE;
	}
	if (c->state == LRG_DESTRUCTION_CHUNK_FALLING && c->cluster != NO_INDEX)
	{
		Body *b = g_ptr_array_index (self->bodies, c->cluster);

		if (b->alive && dynamics_of (self) != NULL)
		{
			if (body != NULL)
				*body = b->body;
			return TRUE;
		}
	}
	return FALSE;
}

/* rest_matrix:
 * A chunk's centred mesh where it stands: the part matrix moved to the
 * chunk's centre. */
static void
rest_matrix (LrgDestructibleMesh *self,
             const Chunk         *c,
             gfloat              *out)
{
	memcpy (out, part_at (self, c->part)->m, 16 * sizeof (gfloat));
	out[12] = c->com[0];
	out[13] = c->com[1];
	out[14] = c->com[2];
}

/* body_matrix:
 * A body's matrix times a local placement (offset, rotation). FALSE
 * when the body is not in the dynamics world. */
static gboolean
body_matrix (LrgDestructibleMesh *self,
             const Body          *b,
             const gfloat        *offset,
             const gfloat        *rot,
             gfloat              *out)
{
	LrgDynamicsWorld *dyn = dynamics_of (self);
	gfloat            bm[16];
	gfloat            local[16];
	gfloat            one[3] = { 1.0f, 1.0f, 1.0f };

	if (dyn == NULL || !b->alive || !lrg_dynamics_world_get_transform (dyn, b->body, bm, NULL))
		return FALSE;
	lrg_math3d_compose_quat (offset, rot, one, local);
	lrg_math3d_multiply (bm, local, out);
	return TRUE;
}

gboolean
lrg_destructible_mesh_get_chunk_matrix (LrgDestructibleMesh *self,
                                        guint                chunk,
                                        gfloat              *out)
{
	Chunk *c;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	if (chunk >= self->chunks->len)
		return FALSE;
	c = chunk_at (self, chunk);
	if (c->state == LRG_DESTRUCTION_CHUNK_GONE)
		return FALSE;
	if (c->state == LRG_DESTRUCTION_CHUNK_FALLING && c->cluster != NO_INDEX &&
	    body_matrix (self, g_ptr_array_index (self->bodies, c->cluster), c->offset, c->rot, out))
		return TRUE;
	rest_matrix (self, c, out);
	return TRUE;
}

guint
lrg_destructible_mesh_count_chunks (LrgDestructibleMesh      *self,
                                    LrgDestructionChunkState  state)
{
	guint i;
	guint n = 0;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), 0);
	for (i = 0; i < self->chunks->len; i++)
		n += chunk_at (self, i)->state == state ? 1 : 0;
	return n;
}

guint
lrg_destructible_mesh_get_shard_count (LrgDestructibleMesh *self)
{
	guint i;
	guint n = 0;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), 0);
	for (i = 0; i < self->bodies->len; i++)
	{
		Body *b = g_ptr_array_index (self->bodies, i);

		n += b->alive && b->shard != NULL ? 1 : 0;
	}
	return n;
}

const LrgFractureChunk *
lrg_destructible_mesh_get_shard (LrgDestructibleMesh *self,
                                 guint                index,
                                 guint               *part,
                                 gfloat              *matrix)
{
	guint i;
	guint n = 0;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), NULL);
	for (i = 0; i < self->bodies->len; i++)
	{
		Body *b = g_ptr_array_index (self->bodies, i);

		if (!b->alive || b->shard == NULL)
			continue;
		if (n++ != index)
			continue;
		if (part != NULL)
			*part = b->shard_part;
		if (matrix != NULL)
		{
			gfloat zero[3] = { 0.0f, 0.0f, 0.0f };
			gfloat ident[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

			if (!body_matrix (self, b, zero, ident, matrix))
				lrg_math3d_identity (matrix);
		}
		return b->shard;
	}
	return NULL;
}

guint
lrg_destructible_mesh_get_cluster_count (LrgDestructibleMesh *self)
{
	guint i;
	guint n = 0;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), 0);
	for (i = 0; i < self->bodies->len; i++)
	{
		Body *b = g_ptr_array_index (self->bodies, i);

		n += b->alive && b->chunks != NULL && b->chunks->len > 1 ? 1 : 0;
	}
	return n;
}

/* ==========================================================================
 * Collision mesh and static bodies
 * ========================================================================== */

/* chunk_shape:
 * The chunk's triangles in its centred frame, as a collision mesh
 * (cached). */
static LrgCollisionMesh *
chunk_shape (LrgDestructibleMesh *self,
             guint                i)
{
	const LrgFractureChunk *fc;
	g_autofree gfloat      *tri = NULL;
	LrgCollisionMesh       *shape;
	const gfloat           *pos;
	const guint32          *idx;
	gfloat                  com[3];
	guint                   ni;
	guint                   t;
	guint                   k;

	while (self->chunk_shapes->len <= i)
		g_ptr_array_add (self->chunk_shapes, NULL);
	if (g_ptr_array_index (self->chunk_shapes, i) != NULL)
		return g_ptr_array_index (self->chunk_shapes, i);

	fc = fchunk (self, chunk_at (self, i));
	pos = lrg_fracture_chunk_get_positions (fc, NULL);
	idx = lrg_fracture_chunk_get_indices (fc, &ni);
	lrg_fracture_chunk_get_center_of_mass (fc, com);
	tri = g_new (gfloat, 3 * (gsize) MAX (ni, 1u));
	for (t = 0; t < ni; t++)
		for (k = 0; k < 3; k++)
			tri[3 * t + k] = pos[3 * idx[t] + k] - com[k];
	shape = lrg_collision_mesh_new ();
	lrg_collision_mesh_set_triangles (shape, tri, 3 * ni, NULL, NULL);
	g_ptr_array_index (self->chunk_shapes, i) = shape;
	return shape;
}

/* nav_key:
 * The rebaker key of a chunk: the id's hash and the chunk index. */
static guint64
nav_key (LrgDestructibleMesh *self,
         guint                chunk)
{
	guint64      h = G_GUINT64_CONSTANT (0xcbf29ce484222325);
	const gchar *p;

	/* FNV-1a over the id, then the chunk mixed in: distinct ids collide
	 * with a probability of about 2^-64 */
	for (p = self->id; *p != '\0'; p++)
	{
		h ^= (guint8) *p;
		h *= G_GUINT64_CONSTANT (0x100000001b3);
	}
	h ^= (guint64) chunk + G_GUINT64_CONSTANT (0x9e3779b97f4a7c15) + (h << 6) + (h >> 2);
	return h;
}

/* sync_nav:
 * Attached chunks are rebaker solids, the rest are not. */
static void
sync_nav (LrgDestructibleMesh *self)
{
	guint i;

	if (self->rebaker == NULL)
		return;
	for (i = 0; i < self->chunks->len; i++)
	{
		Chunk   *c = chunk_at (self, i);
		gboolean want = c->state == LRG_DESTRUCTION_CHUNK_ATTACHED;

		if (!want && c->in_nav)
		{
			lrg_nav_rebaker_remove_solid (self->rebaker, nav_key (self, i));
			c->in_nav = FALSE;
		}
		else if (want && !c->in_nav)
		{
			const LrgFractureChunk *fc = fchunk (self, c);
			const Part             *p = part_at (self, c->part);
			const gfloat           *pos = lrg_fracture_chunk_get_positions (fc, NULL);
			guint                   ni;
			const guint32          *idx = lrg_fracture_chunk_get_indices (fc, &ni);
			g_autofree gfloat      *tri = g_new (gfloat, 3 * (gsize) MAX (ni, 1u));
			guint                   t;

			for (t = 0; t < ni; t++)
				transform_point (p->m, pos + 3 * idx[t], tri + 3 * t);
			lrg_nav_rebaker_set_solid (self->rebaker, nav_key (self, i), tri, 3 * ni);
			c->in_nav = TRUE;
		}
	}
}

void
lrg_destructible_mesh_set_nav_rebaker (LrgDestructibleMesh *self,
                                       LrgNavRebaker       *rebaker)
{
	guint i;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self));
	if (rebaker == self->rebaker)
		return;
	for (i = 0; self->rebaker != NULL && i < self->chunks->len; i++)
	{
		if (chunk_at (self, i)->in_nav)
			lrg_nav_rebaker_remove_solid (self->rebaker, nav_key (self, i));
		chunk_at (self, i)->in_nav = FALSE;
	}
	g_set_object (&self->rebaker, rebaker);
	sync_nav (self);
}

/* sync_collision:
 * One collision-mesh instance per attached chunk, none for the rest (and
 * the nav rebaker's solids likewise). */
static void
sync_collision (LrgDestructibleMesh *self)
{
	guint i;

	sync_nav (self);

	for (i = 0; i < self->chunks->len; i++)
	{
		Chunk   *c = chunk_at (self, i);
		gboolean want = self->collision != NULL && c->state == LRG_DESTRUCTION_CHUNK_ATTACHED;

		if (!want && c->instance != LRG_COLLISION_MESH_INVALID_INSTANCE)
		{
			if (self->collision != NULL)
				lrg_collision_mesh_remove_instance (self->collision, c->instance);
			c->instance = LRG_COLLISION_MESH_INVALID_INSTANCE;
		}
		else if (want && c->instance == LRG_COLLISION_MESH_INVALID_INSTANCE)
		{
			gfloat m[16];

			rest_matrix (self, c, m);
			c->instance = lrg_collision_mesh_add_instance (self->collision, chunk_shape (self, i), m, (guint64) i);
		}
	}
}

void
lrg_destructible_mesh_set_collision_mesh (LrgDestructibleMesh *self,
                                          LrgCollisionMesh    *mesh)
{
	guint i;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self));
	if (mesh == self->collision)
		return;
	if (self->collision != NULL)
	{
		for (i = 0; i < self->chunks->len; i++)
		{
			Chunk *c = chunk_at (self, i);

			if (c->instance != LRG_COLLISION_MESH_INVALID_INSTANCE)
				lrg_collision_mesh_remove_instance (self->collision, c->instance);
			c->instance = LRG_COLLISION_MESH_INVALID_INSTANCE;
		}
	}
	g_set_object (&self->collision, mesh);
	sync_collision (self);
}

/* remove_static:
 * Takes a chunk's static body out of the dynamics world. */
static void
remove_static (LrgDestructibleMesh *self,
               Chunk               *c)
{
	LrgDynamicsWorld *dyn = dynamics_of (self);

	if (!c->has_static)
		return;
	if (dyn != NULL)
	{
		lrg_destruction_world_unbind_body (self->world, c->static_body);
		lrg_dynamics_world_remove_body (dyn, c->static_body, NULL);
	}
	c->has_static = FALSE;
}

/* ensure_statics:
 * Every attached chunk without a static body gets one (contacts on it
 * become damage). */
static void
ensure_statics (LrgDestructibleMesh *self)
{
	LrgDynamicsWorld *dyn = dynamics_of (self);
	guint             i;

	if (dyn == NULL || !self->prepared)
		return;
	for (i = 0; i < self->chunks->len; i++)
	{
		Chunk                     *c = chunk_at (self, i);
		Part                      *p = part_at (self, c->part);
		g_autoptr(LrgPhysicsShape) shape = NULL;
		guint                      body;

		if (c->state != LRG_DESTRUCTION_CHUNK_ATTACHED || c->has_static)
			continue;
		shape = lrg_fracture_chunk_create_shape (fchunk (self, c), NULL);
		if (shape == NULL ||
		    !lrg_dynamics_world_add_body (dyn, shape, LRG_DYNAMICS_BODY_STATIC, 0.0f, c->com, p->rot, &body, NULL))
			continue;
		lrg_dynamics_world_set_body_material (dyn, body,
		                                      (gfloat) lrg_destruction_material_get_friction (p->material),
		                                      (gfloat) lrg_destruction_material_get_restitution (p->material), NULL);
		c->has_static = TRUE;
		c->static_body = body;
		lrg_destruction_world_bind_body (self->world, body, LRG_DESTRUCTIBLE (self));
	}
}

/* remove_body:
 * Takes a falling body out of the world (and its debris record). */
static void
remove_body (LrgDestructibleMesh *self,
             Body                *b)
{
	LrgDynamicsWorld *dyn = dynamics_of (self);

	if (!b->alive)
		return;
	if (self->world != NULL)
	{
		LrgDebrisManager *debris = lrg_destruction_world_get_debris_manager (self->world);
		guint             piece = lrg_debris_manager_find_piece (debris, self->id, b->tag);

		if (piece != 0)
			lrg_debris_manager_remove_piece (debris, piece, TRUE);
		else if (dyn != NULL)
			lrg_dynamics_world_remove_body (dyn, b->body, NULL);
	}
	b->alive = FALSE;
}

static void
remove_all_bodies (LrgDestructibleMesh *self)
{
	guint i;

	if (self->chunks == NULL)
		return;
	for (i = 0; i < self->chunks->len; i++)
		remove_static (self, chunk_at (self, i));
	for (i = 0; self->bodies != NULL && i < self->bodies->len; i++)
		remove_body (self, g_ptr_array_index (self->bodies, i));
}

/* ==========================================================================
 * Spawning falling bodies
 * ========================================================================== */

typedef struct
{
	GHashTable *chunks;      /* static body -> number of the chunk + 1 */
	gdouble    *load;        /* N by chunk, along gravity */
	gfloat      down[3];
} Carried;

static void
add_carried (guint         on,
             guint         by,
             const gfloat *force,
             const gfloat *point,
             gfloat        closing,
             gpointer      user_data)
{
	Carried    *sum = user_data;
	const guint chunk = GPOINTER_TO_UINT (g_hash_table_lookup (sum->chunks, GUINT_TO_POINTER (on)));

	(void) by;
	(void) point;
	(void) closing;
	if (chunk != 0)
		sum->load[chunk - 1u] += force[0] * sum->down[0] + force[1] * sum->down[1] + force[2] * sum->down[2];
}

void
lrg_destructible_mesh_weigh_private (LrgDestructibleMesh *self,
                                     guint                part,
                                     gdouble              density,
                                     gdouble              elapsed)
{
	Part             *p;
	LrgDynamicsWorld *dyn;
	Carried           sum;
	gfloat            gravity[3] = { 0.0f, 0.0f, 0.0f };
	gdouble           g = 0.0;
	guint             i;
	guint             k;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self));
	if (part >= self->parts->len)
		return;
	p = part_at (self, part);
	/* what breaks off later takes it from the material, shards too */
	if (density > 0.0 && isfinite (density) && fabs (density - lrg_destruction_material_get_density (p->material)) > 1e-3 * density)
		g_object_set (p->material, "density", density, NULL);
	if (!self->prepared)
		return;
	density = lrg_destruction_material_get_density (p->material);
	dyn = dynamics_of (self);
	if (dyn != NULL && elapsed > 0.0)
	{
		lrg_dyn_world_get_gravity (dyn, gravity);
		g = sqrt ((gdouble) gravity[0] * gravity[0] + (gdouble) gravity[1] * gravity[1] + (gdouble) gravity[2] * gravity[2]);
	}
	memset (&sum, 0, sizeof sum);
	if (g > 0.0)
	{
		sum.chunks = g_hash_table_new (g_direct_hash, g_direct_equal);
		sum.load = g_new0 (gdouble, p->count + 1u);
		for (k = 0; k < 3; k++)
			sum.down[k] = (gfloat) (gravity[k] / g);
		for (i = 0; i < p->count; i++)
		{
			const Chunk *c = chunk_at (self, p->first + i);

			if (c->has_static && c->state == LRG_DESTRUCTION_CHUNK_ATTACHED)
				g_hash_table_insert (sum.chunks, GUINT_TO_POINTER (c->static_body), GUINT_TO_POINTER (i + 1u));
		}
		lrg_dyn_world_foreach_press (dyn, add_carried, &sum);
	}
	for (i = 0; i < p->count; i++)
	{
		Chunk        *c = chunk_at (self, p->first + i);
		const gdouble own = MAX (density * c->volume, 1.0e-6);
		gdouble       now;

		if (c->state != LRG_DESTRUCTION_CHUNK_ATTACHED)
			continue;
		c->mass = own;
		if (g > 0.0)
			c->carries += (MAX (sum.load[i] / g, 0.0) - c->carries) * MIN (elapsed / 0.1, 1.0);
		now = lrg_stress_solver_get_node_mass (self->solver, p->first + i);
		if (fabs (own + c->carries - now) <= 0.01 * now)
			continue;
		lrg_stress_solver_set_node_mass (self->solver, p->first + i, own + c->carries);
		self->dirty = TRUE;
		self->settle = self->settle_steps;
	}
	g_clear_pointer (&sum.chunks, g_hash_table_unref);
	g_free (sum.load);
}

/* spawn_cluster:
 * Turns the chunks in @list (attached, or members of a body being
 * split, given their current matrices) into one dynamic body moving at
 * @velocity. A one-chunk list makes a lone chunk. */
static void
spawn_cluster (LrgDestructibleMesh *self,
               GArray              *list,
               const gfloat        *matrices,
               const gfloat        *velocity)
{
	LrgDynamicsWorld          *dyn = dynamics_of (self);
	g_autoptr(LrgPhysicsShape) shape = NULL;
	Body                      *b;
	gdouble                    mass = 0.0;
	gdouble                    volume = 0.0;
	gdouble                    origin[3] = { 0.0, 0.0, 0.0 };
	gfloat                     o[3];
	gfloat                     orient[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	guint                      idx = self->bodies->len;
	guint                      i;
	guint                      k;

	b = g_new0 (Body, 1);
	b->chunks = g_array_copy (list);
	b->tag = self->next_tag++;
	b->eval_left = list->len > 1 ? self->cluster_eval_steps : 0;
	g_ptr_array_add (self->bodies, b);

	for (i = 0; i < list->len; i++)
	{
		Chunk *c = chunk_at (self, g_array_index (list, guint, i));

		c->state = LRG_DESTRUCTION_CHUNK_FALLING;
		c->cluster = idx;
		part_at (self, c->part)->revision++;
		/* the node stays in the graph with its bonds to the rest of the
		 * cluster: the cluster still carries itself, and breaks where it
		 * cannot (see evaluate_clusters ()) */
		lrg_stress_solver_set_node_anchored (self->solver, g_array_index (list, guint, i), FALSE);
		/* what stood on it goes its own way */
		if (c->carries > 0.0)
			lrg_stress_solver_set_node_mass (self->solver, g_array_index (list, guint, i), c->mass);
		c->carries = 0.0;
		remove_static (self, c);
		mass += c->mass;
		volume += c->volume;
		for (k = 0; k < 3; k++)
			origin[k] += c->mass * matrices[16 * i + 12 + k];
	}
	for (k = 0; k < 3; k++)
		o[k] = (gfloat) (origin[k] / mass);

	/* a lone chunk is placed at its pose; a cluster at its centre of
	 * mass with identity orientation, each chunk at its pose inside */
	if (list->len == 1)
	{
		Chunk *c = chunk_at (self, g_array_index (list, guint, 0));

		lrg_math3d_matrix_to_quat (matrices, orient);
		memset (c->offset, 0, sizeof (c->offset));
		c->rot[0] = c->rot[1] = c->rot[2] = 0.0f;
		c->rot[3] = 1.0f;
		shape = lrg_fracture_chunk_create_shape (fchunk (self, c), NULL);
	}
	else
	{
		shape = lrg_physics_shape_new_compound ();
		for (i = 0; i < list->len; i++)
		{
			Chunk                     *c = chunk_at (self, g_array_index (list, guint, i));
			g_autoptr(LrgPhysicsShape) child = lrg_fracture_chunk_create_shape (fchunk (self, c), NULL);

			for (k = 0; k < 3; k++)
				c->offset[k] = matrices[16 * i + 12 + k] - o[k];
			lrg_math3d_matrix_to_quat (matrices + 16 * i, c->rot);
			if (child != NULL)
				lrg_physics_shape_compound_add_child (shape, child, c->offset, c->rot);
		}
	}

	if (dyn == NULL || shape == NULL ||
	    !lrg_dynamics_world_add_body (dyn, shape, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) mass, o, orient, &b->body, NULL))
	{
		/* no physics: the chunks keep their place, marked falling */
		return;
	}
	b->alive = TRUE;
	lrg_dynamics_world_set_body_layer (dyn, b->body, self->debris_layer, LRG_PHYSICS_LAYERS_ALL, NULL);
	if (velocity != NULL)
		lrg_dynamics_world_set_linear_velocity (dyn, b->body, velocity, NULL);
	lrg_destructible_emit_debris_spawned (LRG_DESTRUCTIBLE (self), b->body, volume, b->tag);
}

/* spawn_shards:
 * Replaces chunk @ci (gone now) with the pieces of its child fracture,
 * placed under @matrix (the chunk's current centred matrix) and moving
 * at @velocity plus a push away from @push_from (when given). Pieces
 * smaller than the material's minimum debris volume become dust only. */
static void
spawn_shards (LrgDestructibleMesh *self,
              guint                ci,
              const gfloat        *matrix,
              const gfloat        *velocity,
              const gdouble       *push_from,
              gdouble              push_speed)
{
	LrgDynamicsWorld *dyn = dynamics_of (self);
	Chunk            *c = chunk_at (self, ci);
	Part             *p = part_at (self, c->part);
	LrgFracture      *child = lrg_fracture_get_child (p->fracture, c->local);
	gdouble           min_volume = lrg_destruction_material_get_min_debris_volume (p->material);
	gdouble           density = lrg_destruction_material_get_density (p->material);
	gfloat            com[3];
	gfloat            src[16];
	gfloat            rot[4];
	guint             i;
	guint             k;

	if (child == NULL || dyn == NULL)
		return;
	/* the child lives in the chunk's source frame: undo the centring */
	lrg_fracture_chunk_get_center_of_mass (fchunk (self, c), com);
	memcpy (src, matrix, sizeof (src));
	for (k = 0; k < 3; k++)
		src[12 + k] = matrix[12 + k] - (matrix[k] * com[0] + matrix[4 + k] * com[1] + matrix[8 + k] * com[2]);
	lrg_math3d_matrix_to_quat (src, rot);

	for (i = 0; i < lrg_fracture_get_chunk_count (child); i++)
	{
		const LrgFractureChunk    *sc = lrg_fracture_get_chunk (child, i);
		g_autoptr(LrgPhysicsShape) shape = NULL;
		gdouble                    vol = lrg_fracture_chunk_get_volume (sc);
		gfloat                     scom[3];
		gfloat                     pos[3];
		gfloat                     v[3];
		Body                      *b;

		if (vol < min_volume)
			continue;
		shape = lrg_fracture_chunk_create_shape (sc, NULL);
		lrg_fracture_chunk_get_center_of_mass (sc, scom);
		transform_point (src, scom, pos);
		b = g_new0 (Body, 1);
		b->tag = self->next_tag++;
		b->shard = lrg_fracture_chunk_ref ((LrgFractureChunk *) sc);
		b->shard_part = c->part;
		b->shard_parent = ci;
		b->shard_index = i;
		memcpy (b->shard_rot, rot, sizeof (rot));
		g_ptr_array_add (self->bodies, b);
		if (shape == NULL ||
		    !lrg_dynamics_world_add_body (dyn, shape, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) MAX (density * vol, 1.0e-3),
		                                  pos, rot, &b->body, NULL))
			continue;
		b->alive = TRUE;
		for (k = 0; k < 3; k++)
			v[k] = velocity != NULL ? velocity[k] : 0.0f;
		if (push_from != NULL)
		{
			gdouble d[3];
			gdouble len;

			for (k = 0; k < 3; k++)
				d[k] = pos[k] - push_from[k];
			len = sqrt (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
			if (len > 1.0e-6)
				for (k = 0; k < 3; k++)
					v[k] += (gfloat) (push_speed * d[k] / len);
		}
		lrg_dynamics_world_set_body_layer (dyn, b->body, self->debris_layer, LRG_PHYSICS_LAYERS_ALL, NULL);
		lrg_dynamics_world_set_linear_velocity (dyn, b->body, v, NULL);
		lrg_destructible_emit_debris_spawned (LRG_DESTRUCTIBLE (self), b->body, vol, b->tag);
	}
}

/* ==========================================================================
 * LrgDestructible
 * ========================================================================== */

static const gchar *
mesh_get_id (LrgDestructible *d)
{
	return LRG_DESTRUCTIBLE_MESH (d)->id;
}

static LrgDestructionDimension
mesh_get_dimension (LrgDestructible *d)
{
	return LRG_DESTRUCTION_DIMENSION_3D;
}

static void
mesh_get_bounds (LrgDestructible *d,
                 gdouble         *min,
                 gdouble         *max)
{
	LrgDestructibleMesh *self = LRG_DESTRUCTIBLE_MESH (d);
	gboolean             any = FALSE;
	guint                i;
	guint                k;

	for (k = 0; k < 3; k++)
	{
		min[k] = G_MAXDOUBLE;
		max[k] = -G_MAXDOUBLE;
	}
	/* the standing chunks; with none standing (or before preparing) the
	 * whole of every part */
	for (i = 0; i < self->chunks->len; i++)
	{
		Chunk *c = chunk_at (self, i);

		if (c->state != LRG_DESTRUCTION_CHUNK_ATTACHED)
			continue;
		any = TRUE;
		for (k = 0; k < 3; k++)
		{
			min[k] = MIN (min[k], c->lo[k]);
			max[k] = MAX (max[k], c->hi[k]);
		}
	}
	if (any)
		return;
	for (i = 0; i < self->parts->len; i++)
	{
		Part  *p = part_at (self, i);
		guint  j;

		if (p->removed)
			continue;
		for (j = 0; j < lrg_fracture_get_chunk_count (p->fracture); j++)
		{
			gdouble lo[3];
			gdouble hi[3];

			chunk_world_bounds (p, lrg_fracture_get_chunk (p->fracture, j), lo, hi);
			for (k = 0; k < 3; k++)
			{
				min[k] = MIN (min[k], lo[k]);
				max[k] = MAX (max[k], hi[k]);
			}
		}
	}
	if (min[0] > max[0])
		for (k = 0; k < 3; k++)
			min[k] = max[k] = 0.0;
}

static LrgDestructionMaterial *
mesh_get_material (LrgDestructible *d)
{
	LrgDestructibleMesh *self = LRG_DESTRUCTIBLE_MESH (d);
	guint                i;

	/* the first part still in it (part 0 when all were removed) */
	for (i = 0; i < self->parts->len; i++)
		if (!part_at (self, i)->removed)
			return part_at (self, i)->material;
	return self->parts->len > 0 ? part_at (self, 0)->material : NULL;
}

static LrgDestructibleState
mesh_get_state (LrgDestructible *d)
{
	return LRG_DESTRUCTIBLE_MESH (d)->state;
}

/* compute_state:
 * The overall state from the chunks. */
static LrgDestructibleState
compute_state (LrgDestructibleMesh *self)
{
	guint    i;
	guint    attached = 0;
	guint    members = 0;
	gboolean damaged = FALSE;

	/* a removed part's chunks are not the structure's any more */
	for (i = 0; i < self->chunks->len; i++)
	{
		Chunk *c = chunk_at (self, i);

		if (part_at (self, c->part)->removed)
			continue;
		members++;
		if (c->state == LRG_DESTRUCTION_CHUNK_ATTACHED)
		{
			attached++;
			damaged = damaged || c->health < c->max_health;
		}
	}
	if (self->chunks->len == 0)
		return self->state;
	if (attached == 0)
		return LRG_DESTRUCTIBLE_STATE_DESTROYED;
	if (attached < members)
		return LRG_DESTRUCTIBLE_STATE_BROKEN;
	return damaged ? LRG_DESTRUCTIBLE_STATE_DAMAGED : LRG_DESTRUCTIBLE_STATE_INTACT;
}

/* update_state:
 * Recomputes the state; emits state-changed when asked to. */
static void
update_state (LrgDestructibleMesh *self,
              gboolean             emit)
{
	LrgDestructibleState old = self->state;

	self->state = compute_state (self);
	if (emit && old != self->state)
		lrg_destructible_emit_state_changed (LRG_DESTRUCTIBLE (self), old, self->state);
}

static gboolean
mesh_apply_damage (LrgDestructible       *d,
                   const LrgDamageEvent  *event,
                   LrgDamageResult       *result,
                   GError               **error)
{
	LrgDestructibleMesh *self = LRG_DESTRUCTIBLE_MESH (d);
	gdouble              best = G_MAXDOUBLE;
	guint                i;
	guint                k;

	if (!self->prepared && !lrg_destructible_mesh_prepare (self, error))
		return FALSE;

	for (i = 0; i < self->chunks->len; i++)
	{
		Chunk                  *c = chunk_at (self, i);
		Part                   *p;
		gdouble                 pt[3];
		gdouble                 energy;
		gdouble                 dmg;
		gdouble                 imp[3];
		gdouble                 dist;

		if (c->state != LRG_DESTRUCTION_CHUNK_ATTACHED)
			continue;
		p = part_at (self, c->part);
		/* the event centre pulled into the chunk's box: where it hits */
		for (k = 0; k < 3; k++)
			pt[k] = CLAMP (event->position[k], c->lo[k], c->hi[k]);
		energy = lrg_damage_event_energy_at (event, pt);
		dmg = lrg_destruction_material_effective_damage (p->material, event->type, energy);
		lrg_damage_event_impulse_at (event, pt, imp);
		if (dmg <= 0.0 && imp[0] == 0.0 && imp[1] == 0.0 && imp[2] == 0.0)
			continue;

		/* the push loads the structure for the next solve */
		if (imp[0] != 0.0 || imp[1] != 0.0 || imp[2] != 0.0)
		{
			gdouble f[3];

			for (k = 0; k < 3; k++)
				f[k] = imp[k] / self->impulse_duration;
			lrg_stress_solver_set_node_force (self->solver, i, f);
			self->dirty = TRUE;
			self->settle = self->settle_steps;
		}
		if (dmg <= 0.0)
			continue;

		dist = lrg_damage_event_distance_to (event, pt);
		if (dist < best)
		{
			best = dist;
			result->hit = TRUE;
			memcpy (result->hit_point, pt, sizeof (pt));
			for (k = 0; k < 3; k++)
				result->hit_normal[k] = event->position[k] - pt[k];
			{
				gdouble len = sqrt (result->hit_normal[0] * result->hit_normal[0] +
				                    result->hit_normal[1] * result->hit_normal[1] +
				                    result->hit_normal[2] * result->hit_normal[2]);

				if (len > 1.0e-9)
					for (k = 0; k < 3; k++)
						result->hit_normal[k] /= len;
				else
				{
					result->hit_normal[0] = result->hit_normal[2] = 0.0;
					result->hit_normal[1] = 1.0;
				}
			}
		}
		result->energy_absorbed += MIN (dmg, c->health);
		c->health -= dmg;
		p->revision++;
		self->dirty = TRUE;
		self->settle = self->settle_steps;
		if (c->health > 0.0)
		{
			result->pieces_damaged++;
			continue;
		}

		/* broken: dust, or shards of its child fracture flying off */
		c->health = 0.0;
		result->pieces_broken++;
		result->volume_removed += c->volume;
		c->state = LRG_DESTRUCTION_CHUNK_GONE;
		lrg_stress_solver_remove_node (self->solver, i);
		remove_static (self, c);
		{
			gfloat  m[16];
			gfloat  v[3];
			gdouble speed = sqrt (imp[0] * imp[0] + imp[1] * imp[1] + imp[2] * imp[2]) / MAX (c->mass, 1.0e-6);

			rest_matrix (self, c, m);
			for (k = 0; k < 3; k++)
				v[k] = (gfloat) (imp[k] / MAX (c->mass, 1.0e-6));
			spawn_shards (self, i, m, v, event->position, MIN (speed, 20.0) * 0.3);
		}
	}
	sync_collision (self);
	update_state (self, FALSE);
	return TRUE;
}

/* detach_unsupported:
 * Every island without an anchor falls as one body. */
static guint
detach_unsupported (LrgDestructibleMesh *self)
{
	g_autoptr(GArray) list = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(GArray) mats = g_array_new (FALSE, FALSE, sizeof (gfloat));
	guint             islands = lrg_stress_solver_update_islands (self->solver);
	guint             detached = 0;
	guint             is;
	guint             i;

	for (is = 0; is < islands; is++)
	{
		if (lrg_stress_solver_is_island_supported (self->solver, is))
			continue;
		g_array_set_size (list, 0);
		g_array_set_size (mats, 0);
		for (i = 0; i < self->chunks->len; i++)
		{
			Chunk *c = chunk_at (self, i);
			gfloat m[16];

			if (c->state != LRG_DESTRUCTION_CHUNK_ATTACHED || lrg_stress_solver_get_island (self->solver, i) != is)
				continue;
			rest_matrix (self, c, m);
			g_array_append_val (list, i);
			g_array_append_vals (mats, m, 16);
		}
		if (list->len == 0)
			continue;
		spawn_cluster (self, list, (const gfloat *) mats->data, NULL);
		detached += list->len;
	}
	return detached;
}

/* step_bodies:
 * Landed clusters split; hard-landing lone chunks shatter; bodies the
 * debris manager removed are gone. */
static void
step_bodies (LrgDestructibleMesh *self)
{
	LrgDynamicsWorld *dyn = dynamics_of (self);
	LrgDebrisManager *debris = self->world != NULL ? lrg_destruction_world_get_debris_manager (self->world) : NULL;
	guint             n = self->bodies->len;
	guint             i;
	guint             k;

	for (i = 0; i < n; i++)
	{
		Body   *b = g_ptr_array_index (self->bodies, i);
		gfloat  v[3];
		gdouble dv = 0.0;

		if (!b->alive)
			continue;
		if (debris != NULL && lrg_debris_manager_find_piece (debris, self->id, b->tag) == 0)
		{
			/* faded or culled: the manager removed the body */
			b->alive = FALSE;
			for (k = 0; b->chunks != NULL && k < b->chunks->len; k++)
			{
				Chunk *c = chunk_at (self, g_array_index (b->chunks, guint, k));

				c->state = LRG_DESTRUCTION_CHUNK_GONE;
				c->cluster = NO_INDEX;
				lrg_stress_solver_remove_node (self->solver, g_array_index (b->chunks, guint, k));
			}
			continue;
		}
		if (dyn == NULL || !lrg_dynamics_world_get_linear_velocity (dyn, b->body, v, NULL))
			continue;
		if (b->has_prev)
			for (k = 0; k < 3; k++)
				dv += ((gdouble) v[k] - b->prev_v[k]) * ((gdouble) v[k] - b->prev_v[k]);
		dv = sqrt (dv);
		memcpy (b->prev_v, v, sizeof (v));
		b->has_prev = TRUE;
		if (b->chunks == NULL || b->chunks->len == 0)
			continue;

		if (b->chunks->len > 1 && dv >= self->split_speed && self->split_speed > 0.0)
		{
			g_autoptr(GArray) members = g_array_copy (b->chunks);
			g_autoptr(GArray) one = g_array_new (FALSE, FALSE, sizeof (guint));
			g_autofree gfloat *mats = g_new (gfloat, 16 * (gsize) members->len);

			for (k = 0; k < members->len; k++)
			{
				Chunk *c = chunk_at (self, g_array_index (members, guint, k));

				body_matrix (self, b, c->offset, c->rot, mats + 16 * k);
			}
			remove_body (self, b);
			/* a hard landing: the cluster comes apart completely */
			for (k = 0; k < members->len; k++)
				lrg_stress_solver_remove_node (self->solver, g_array_index (members, guint, k));
			for (k = 0; k < members->len; k++)
			{
				g_array_set_size (one, 0);
				g_array_append_val (one, g_array_index (members, guint, k));
				spawn_cluster (self, one, mats + 16 * k, v);
			}
		}
		else if (b->chunks->len == 1 && dv >= self->shatter_speed && self->shatter_speed > 0.0)
		{
			guint  ci = g_array_index (b->chunks, guint, 0);
			Chunk *c = chunk_at (self, ci);
			gfloat m[16];

			if (lrg_fracture_get_child (part_at (self, c->part)->fracture, c->local) == NULL)
				continue;
			body_matrix (self, b, c->offset, c->rot, m);
			remove_body (self, b);
			c->state = LRG_DESTRUCTION_CHUNK_GONE;
			c->cluster = NO_INDEX;
			lrg_stress_solver_remove_node (self->solver, ci);
			spawn_shards (self, ci, m, v, NULL, 0.0);
		}
	}
}

/* compact_bodies:
 * Drops the records of bodies that are gone (split, shattered, faded)
 * once they are many, renumbering the chunks' clusters; the order of
 * the living ones is kept, so the result is deterministic. */
static void
compact_bodies (LrgDestructibleMesh *self)
{
	g_autofree guint *map = NULL;
	gpointer         *old;
	guint             n = self->bodies->len;
	guint             dead = 0;
	guint             w = 0;
	guint             i;

	for (i = 0; i < n; i++)
		dead += ((Body *) g_ptr_array_index (self->bodies, i))->alive ? 0 : 1;
	if (dead < 32 && dead * 2 <= n)
		return;
	map = g_new (guint, MAX (n, 1u));
	old = g_ptr_array_steal (self->bodies, NULL);
	for (i = 0; i < n; i++)
	{
		Body *b = old[i];

		if (b->alive)
		{
			map[i] = w++;
			g_ptr_array_add (self->bodies, b);
		}
		else
		{
			map[i] = NO_INDEX;
			body_free (b);
		}
	}
	g_free (old);
	for (i = 0; i < self->chunks->len; i++)
	{
		Chunk *c = chunk_at (self, i);

		if (c->cluster != NO_INDEX)
			c->cluster = map[c->cluster];
	}
}

/* evaluate_clusters:
 * The structure of every young falling cluster: its nodes and bonds are
 * moved to where its body is, the chunks it rests on something through
 * (its contacts) hold, and the stress solve breaks what it cannot carry.
 * A cluster that falls apart that way splits into one body per piece.
 * This is what makes a building cut off its foundation fold instead of
 * standing as one rigid block. */
static void
evaluate_clusters (LrgDestructibleMesh *self)
{
	LrgDynamicsWorld *dyn = dynamics_of (self);
	g_autoptr(GArray) anchored = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(GArray) evaluated = g_array_new (FALSE, FALSE, sizeof (guint));
	guint             n_contacts;
	guint             n = self->bodies->len;
	guint             i;
	guint             j;
	guint             k;

	if (dyn == NULL)
		return;
	n_contacts = lrg_dynamics_world_get_contact_count (dyn);
	for (i = 0; i < n; i++)
	{
		Body   *b = g_ptr_array_index (self->bodies, i);
		Chunk  *first;
		gfloat  mc[16];
		gfloat  rest[16];
		gfloat  rest_inv[16];
		gfloat  d[16];
		gboolean any = FALSE;

		if (!b->alive || b->chunks == NULL || b->chunks->len < 2 || b->eval_left == 0)
			continue;
		b->eval_left--;
		/* the cluster's motion since it stood: D = now * rest^-1 */
		first = chunk_at (self, g_array_index (b->chunks, guint, 0));
		if (!body_matrix (self, b, first->offset, first->rot, mc))
			continue;
		rest_matrix (self, first, rest);
		lrg_math3d_invert (rest, rest_inv);
		lrg_math3d_multiply (mc, rest_inv, d);
		for (k = 0; k < b->chunks->len; k++)
		{
			guint   ci = g_array_index (b->chunks, guint, k);
			Chunk  *c = chunk_at (self, ci);
			gfloat  w[3];
			gdouble x[3];

			transform_point (d, c->com, w);
			x[0] = w[0];
			x[1] = w[1];
			x[2] = w[2];
			lrg_stress_solver_set_node_position (self->solver, ci, x);
		}
		for (j = 0; j < lrg_stress_solver_get_bond_count (self->solver); j++)
		{
			guint          a;
			guint          bb;
			const gdouble *rc = &g_array_index (self->bond_rest, gdouble, 6 * j);
			gfloat         fc[3];
			gfloat         w[3];
			gdouble        c[3];
			gdouble        nn[3];

			if (lrg_stress_solver_is_bond_broken (self->solver, j) ||
			    !lrg_stress_solver_get_bond_nodes (self->solver, j, &a, &bb) ||
			    chunk_at (self, a)->cluster != i || chunk_at (self, bb)->cluster != i)
				continue;
			for (k = 0; k < 3; k++)
				fc[k] = (gfloat) rc[k];
			transform_point (d, fc, w);
			for (k = 0; k < 3; k++)
			{
				c[k] = w[k];
				nn[k] = d[k] * rc[3] + d[4 + k] * rc[4] + d[8 + k] * rc[5];
			}
			lrg_stress_solver_set_bond_frame (self->solver, j, c, nn);
		}
		/* its supports: the chunk nearest to each contact point holds */
		for (j = 0; j < n_contacts; j++)
		{
			LrgDynamicsContact ct;
			guint              best = NO_INDEX;
			gdouble            best_d = G_MAXDOUBLE;

			if (!lrg_dynamics_world_get_contact_info (dyn, j, &ct, NULL) ||
			    (ct.body_a != b->body && ct.body_b != b->body))
				continue;
			for (k = 0; k < b->chunks->len; k++)
			{
				guint   ci = g_array_index (b->chunks, guint, k);
				gdouble x[3];
				gdouble dd;

				lrg_stress_solver_get_node_position (self->solver, ci, x);
				dd = (x[0] - ct.point[0]) * (x[0] - ct.point[0]) + (x[1] - ct.point[1]) * (x[1] - ct.point[1]) +
				     (x[2] - ct.point[2]) * (x[2] - ct.point[2]);
				if (dd < best_d)
				{
					best_d = dd;
					best = ci;
				}
			}
			if (best != NO_INDEX && !lrg_stress_solver_is_node_anchored (self->solver, best))
			{
				lrg_stress_solver_set_node_anchored (self->solver, best, TRUE);
				g_array_append_val (anchored, best);
				any = TRUE;
			}
		}
		if (any)
			g_array_append_val (evaluated, i);
	}
	if (evaluated->len == 0)
		return;

	lrg_stress_solver_solve (self->solver);
	/* the solve covers the standing structure too: what it breaks there
	 * has to settle (and may cut islands loose) like any other change */
	if (lrg_stress_solver_break_overloaded (self->solver, NULL) > 0)
	{
		self->dirty = TRUE;
		self->settle = self->settle_steps;
	}
	for (k = 0; k < anchored->len; k++)
		lrg_stress_solver_set_node_anchored (self->solver, g_array_index (anchored, guint, k), FALSE);
	lrg_stress_solver_update_islands (self->solver);

	/* split every evaluated cluster that came apart */
	for (i = 0; i < evaluated->len; i++)
	{
		Body             *b = g_ptr_array_index (self->bodies, g_array_index (evaluated, guint, i));
		g_autoptr(GArray) members = NULL;
		g_autoptr(GArray) islands = g_array_new (FALSE, FALSE, sizeof (guint));
		g_autofree gfloat *mats = NULL;
		gfloat            v[3] = { 0.0f, 0.0f, 0.0f };

		for (k = 0; k < b->chunks->len; k++)
		{
			guint is = lrg_stress_solver_get_island (self->solver, g_array_index (b->chunks, guint, k));
			gboolean seen = FALSE;

			for (j = 0; j < islands->len && !seen; j++)
				seen = g_array_index (islands, guint, j) == is;
			if (!seen)
				g_array_append_val (islands, is);
		}
		if (islands->len < 2)
			continue;
		members = g_array_copy (b->chunks);
		mats = g_new (gfloat, 16 * (gsize) members->len);
		for (k = 0; k < members->len; k++)
		{
			Chunk *c = chunk_at (self, g_array_index (members, guint, k));

			body_matrix (self, b, c->offset, c->rot, mats + 16 * k);
		}
		lrg_dynamics_world_get_linear_velocity (dyn, b->body, v, NULL);
		remove_body (self, b);
		for (j = 0; j < islands->len; j++)
		{
			g_autoptr(GArray) list = g_array_new (FALSE, FALSE, sizeof (guint));
			g_autoptr(GArray) lm = g_array_new (FALSE, FALSE, sizeof (gfloat));

			for (k = 0; k < members->len; k++)
			{
				guint ci = g_array_index (members, guint, k);

				if (lrg_stress_solver_get_island (self->solver, ci) != g_array_index (islands, guint, j))
					continue;
				g_array_append_val (list, ci);
				g_array_append_vals (lm, mats + 16 * k, 16);
			}
			spawn_cluster (self, list, (const gfloat *) lm->data, v);
		}
	}
}

void
_lrg_destructible_mesh_disturb (LrgDestructibleMesh *self)
{
	g_return_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self));
	self->dirty = TRUE;
	self->settle = self->settle_steps;
}

static void
mesh_step (LrgDestructible *d,
           gdouble          dt)
{
	LrgDestructibleMesh *self = LRG_DESTRUCTIBLE_MESH (d);

	if (!self->prepared)
		return;
	ensure_statics (self);
	if (self->dirty)
	{
		guint broke;

		/* islands cut loose by destroyed chunks fall before the solve;
		 * then the loads, breaks, and whatever those cut loose */
		detach_unsupported (self);
		lrg_stress_solver_solve (self->solver);
		lrg_stress_solver_clear_forces (self->solver);
		broke = lrg_stress_solver_break_overloaded (self->solver, NULL);
		detach_unsupported (self);
		/* while bonds keep breaking the load keeps moving; otherwise keep
		 * converging for the settle steps */
		if (broke > 0)
			self->settle = self->settle_steps;
		else if (self->settle > 0)
			self->settle--;
		self->dirty = self->settle > 0;
		sync_collision (self);
	}
	evaluate_clusters (self);
	step_bodies (self);
	compact_bodies (self);
	update_state (self, TRUE);
}

static void
mesh_restore (LrgDestructible *d)
{
	LrgDestructibleMesh *self = LRG_DESTRUCTIBLE_MESH (d);
	guint                i;

	remove_all_bodies (self);
	if (self->world != NULL)
		lrg_debris_manager_remove_owner (lrg_destruction_world_get_debris_manager (self->world), self->id);
	g_ptr_array_set_size (self->bodies, 0);
	self->next_tag = 0;
	self->parts_epoch++;
	for (i = 0; i < self->chunks->len; i++)
	{
		Chunk *c = chunk_at (self, i);

		c->state = LRG_DESTRUCTION_CHUNK_ATTACHED;
		c->health = c->max_health;
		c->cluster = NO_INDEX;
	}
	if (self->solver != NULL)
		lrg_stress_solver_reset (self->solver);
	/* removed parts stay removed: restoring undoes damage, not edits */
	for (i = 0; self->prepared && i < self->parts->len; i++)
		if (part_at (self, i)->removed)
			drop_part_chunks (self, i);
	if (self->solver != NULL)
		lrg_stress_solver_update_islands (self->solver);
	ensure_statics (self);
	sync_collision (self);
	self->dirty = self->prepared;
	self->settle = self->settle_steps;
	self->state = self->prepared ? compute_state (self) : LRG_DESTRUCTIBLE_STATE_INTACT;
}

static void
mesh_attach (LrgDestructible     *d,
             LrgDestructionWorld *world)
{
	LrgDestructibleMesh *self = LRG_DESTRUCTIBLE_MESH (d);

	self->world = world;
	if (self->parts->len > 0)
		lrg_destructible_mesh_prepare (self, NULL);
	ensure_statics (self);
}

static void
mesh_detach (LrgDestructible     *d,
             LrgDestructionWorld *world)
{
	LrgDestructibleMesh *self = LRG_DESTRUCTIBLE_MESH (d);
	guint                i;
	guint                k;

	remove_all_bodies (self);
	/* falling pieces lose their bodies with the world: they are gone */
	for (i = 0; i < self->bodies->len; i++)
	{
		Body *b = g_ptr_array_index (self->bodies, i);

		for (k = 0; b->chunks != NULL && k < b->chunks->len; k++)
		{
			Chunk *c = chunk_at (self, g_array_index (b->chunks, guint, k));

			if (c->state == LRG_DESTRUCTION_CHUNK_FALLING)
			{
				c->state = LRG_DESTRUCTION_CHUNK_GONE;
				c->cluster = NO_INDEX;
				lrg_stress_solver_remove_node (self->solver, g_array_index (b->chunks, guint, k));
			}
		}
	}
	self->world = NULL;
}

/* --- occupancy (0.17) --- */

/* point_in_chunk:
 * Whether the point @p (in the fracture's source frame) lies inside the
 * closed surface of @fc: the parity of the triangles a ray from @p
 * crosses (Moeller-Trumbore). The ray's direction is fixed, and its
 * components have no simple ratio to each other: sample points on a
 * regular grid would send a ray along (1, 1, 0) or (3, 2, 1) exactly
 * through the edges of an axis-aligned chunk, where parity is lost. The
 * length of the direction does not matter. */
static gboolean
point_in_chunk (const LrgFractureChunk *fc,
                const gdouble          *p)
{
	static const gdouble dir[3] = { 0.6180339887498949, 0.5235987755982988, 0.5864142135623731 };
	const gfloat        *pos;
	const guint32       *idx;
	guint                n_idx = 0;
	guint                crossings = 0;
	guint                t;

	pos = lrg_fracture_chunk_get_positions (fc, NULL);
	idx = lrg_fracture_chunk_get_indices (fc, &n_idx);
	if (pos == NULL || idx == NULL)
		return FALSE;
	for (t = 0; t + 2 < n_idx; t += 3)
	{
		const gfloat *a = pos + 3 * idx[t];
		const gfloat *b = pos + 3 * idx[t + 1];
		const gfloat *c = pos + 3 * idx[t + 2];
		gdouble       e1[3];
		gdouble       e2[3];
		gdouble       h[3];
		gdouble       s[3];
		gdouble       q[3];
		gdouble       det;
		gdouble       u;
		gdouble       v;
		gdouble       dist;
		guint         k;

		for (k = 0; k < 3; k++)
		{
			e1[k] = (gdouble) b[k] - (gdouble) a[k];
			e2[k] = (gdouble) c[k] - (gdouble) a[k];
			s[k] = p[k] - (gdouble) a[k];
		}
		/* h = dir x e2; det = e1 . h (0: the ray is parallel to the face) */
		h[0] = dir[1] * e2[2] - dir[2] * e2[1];
		h[1] = dir[2] * e2[0] - dir[0] * e2[2];
		h[2] = dir[0] * e2[1] - dir[1] * e2[0];
		det = e1[0] * h[0] + e1[1] * h[1] + e1[2] * h[2];
		if (det == 0.0)
			continue;
		u = (s[0] * h[0] + s[1] * h[1] + s[2] * h[2]) / det;
		if (u < 0.0 || u >= 1.0)
			continue;
		/* q = s x e1 */
		q[0] = s[1] * e1[2] - s[2] * e1[1];
		q[1] = s[2] * e1[0] - s[0] * e1[2];
		q[2] = s[0] * e1[1] - s[1] * e1[0];
		v = (dir[0] * q[0] + dir[1] * q[1] + dir[2] * q[2]) / det;
		if (v < 0.0 || u + v >= 1.0)
			continue;
		dist = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
		if (dist > 0.0)
			crossings++;
	}
	return (crossings & 1u) != 0;
}

/* a chunk within this of the asked box on every side lies inside it */
#define OCCUPANCY_INSIDE_TOLERANCE (1.0e-5)
/* cells a side of the grid laid over a chunk's box */
#define OCCUPANCY_GRID             (4)

/* chunk_point_inside:
 * Whether the world point @w lies inside chunk @fc of part @p. The part
 * matrix is rigid, so its inverse is the transposed rotation. */
static gboolean
chunk_point_inside (const Part             *p,
                    const LrgFractureChunk *fc,
                    const gdouble          *w)
{
	gdouble d[3];
	gdouble s[3];
	guint   k;

	for (k = 0; k < 3; k++)
		d[k] = w[k] - (gdouble) p->m[12 + k];
	for (k = 0; k < 3; k++)
		s[k] = (gdouble) p->m[4 * k] * d[0] + (gdouble) p->m[4 * k + 1] * d[1] + (gdouble) p->m[4 * k + 2] * d[2];
	return point_in_chunk (fc, s);
}

/* mesh_occupancy:
 * The matter of a fractured mesh is its standing (attached) chunks;
 * pieces that came loose are debris bodies and are not counted (they
 * move, and LrgFireSystem, which wants them as fuel, reads them itself).
 *
 * Per standing chunk whose rest box meets the asked box, one of three
 * ways, by how the two compare:
 *
 *   - the chunk lies inside the asked box: its exact volume;
 *   - the part the boxes share is smaller than one cell of a 4 x 4 x 4
 *     grid over the chunk's box (a probe on a line of sight): that part,
 *     times the share of 1 to 3 points a side in it that lie inside the
 *     chunk's own closed surface. For a small probe this is a true
 *     inside/outside test at its middle, where "the chunk's bounding box
 *     is here" would close a hole again, the boxes of the irregular
 *     chunks round it reaching into it;
 *   - otherwise the chunk's volume, times the share of it in the asked
 *     box: over the cells of that grid whose middle lies inside the
 *     chunk, the part of each cell inside the asked box, divided by the
 *     number of such cells. Normalising by the chunk's own cells keeps
 *     the sum over a wall equal to the wall's volume.
 *
 * The material is that of the part with the most volume in the box (the
 * lowest part on ties). */
static gdouble
mesh_occupancy (LrgDestructible         *d,
                const gdouble           *min,
                const gdouble           *max,
                LrgDestructionMaterial **material)
{
	LrgDestructibleMesh *self = LRG_DESTRUCTIBLE_MESH (d);
	gdouble              box_volume = (max[0] - min[0]) * (max[1] - min[1]) * (max[2] - min[2]);
	gdouble              total = 0.0;
	gdouble              best = 0.0;
	gdouble              run = 0.0;
	guint                run_part = NO_INDEX;
	guint                best_part = NO_INDEX;
	guint                i;
	guint                k;

	*material = NULL;
	if (!self->prepared)
	{
		/* not fractured into the world yet: the whole of every part, as
		 * its bounds say */
		gdouble lo[3];
		gdouble hi[3];
		gdouble f = 1.0;

		mesh_get_bounds (d, lo, hi);
		for (k = 0; k < 3; k++)
		{
			gdouble shared = MIN (max[k], hi[k]) - MAX (min[k], lo[k]);

			if (!(shared > 0.0))
				return 0.0;
			f *= shared / (max[k] - min[k]);
		}
		*material = mesh_get_material (d);
		return f;
	}

	for (i = 0; i <= self->chunks->len; i++)
	{
		const Chunk            *c = i < self->chunks->len ? chunk_at (self, i) : NULL;
		const Part             *p;
		const LrgFractureChunk *fc;
		gdouble                 olo[3];
		gdouble                 ohi[3];
		gdouble                 shared = 1.0;
		gdouble                 chunk_box = 1.0;
		gdouble                 amount;
		gboolean                inside_box = TRUE;
		guint                   ix;
		guint                   iy;
		guint                   iz;

		/* chunks of one part are stored together: close a part's run when
		 * the part changes (and after the last chunk) */
		if (c == NULL || c->part != run_part)
		{
			if (run > best)
			{
				best = run;
				best_part = run_part;
			}
			run = 0.0;
			if (c == NULL)
				break;
			run_part = c->part;
		}
		if (c->state != LRG_DESTRUCTION_CHUNK_ATTACHED)
			continue;

		for (k = 0; k < 3; k++)
		{
			olo[k] = MAX (min[k], c->lo[k]);
			ohi[k] = MIN (max[k], c->hi[k]);
			if (!(ohi[k] > olo[k]))
				break;
			shared *= ohi[k] - olo[k];
			chunk_box *= c->hi[k] - c->lo[k];
			if (c->lo[k] < min[k] - OCCUPANCY_INSIDE_TOLERANCE || c->hi[k] > max[k] + OCCUPANCY_INSIDE_TOLERANCE)
				inside_box = FALSE;
		}
		if (k < 3)
			continue;
		p = part_at (self, c->part);
		fc = fchunk (self, c);

		if (inside_box)
			amount = c->volume;
		else if (shared * (gdouble) (OCCUPANCY_GRID * OCCUPANCY_GRID * OCCUPANCY_GRID) < chunk_box)
		{
			/* a small probe: points in the shared part */
			guint n[3];
			guint hits = 0;

			for (k = 0; k < 3; k++)
			{
				gdouble extent = c->hi[k] - c->lo[k];
				gdouble part_of = extent > 0.0 ? (ohi[k] - olo[k]) / extent : 1.0;

				n[k] = part_of < 0.25 ? 1 : (part_of < 0.5 ? 2 : 3);
			}
			for (iz = 0; iz < n[2]; iz++)
				for (iy = 0; iy < n[1]; iy++)
					for (ix = 0; ix < n[0]; ix++)
					{
						gdouble w[3];

						w[0] = olo[0] + (ohi[0] - olo[0]) * ((gdouble) ix + 0.5) / (gdouble) n[0];
						w[1] = olo[1] + (ohi[1] - olo[1]) * ((gdouble) iy + 0.5) / (gdouble) n[1];
						w[2] = olo[2] + (ohi[2] - olo[2]) * ((gdouble) iz + 0.5) / (gdouble) n[2];
						if (chunk_point_inside (p, fc, w))
							hits++;
					}
			amount = shared * (gdouble) hits / (gdouble) (n[0] * n[1] * n[2]);
		}
		else
		{
			/* the chunk's own cells, each by its part in the asked box */
			gdouble cell[3];
			gdouble in_box = 0.0;
			guint   in_chunk = 0;

			for (k = 0; k < 3; k++)
				cell[k] = (c->hi[k] - c->lo[k]) / (gdouble) OCCUPANCY_GRID;
			for (iz = 0; iz < OCCUPANCY_GRID; iz++)
				for (iy = 0; iy < OCCUPANCY_GRID; iy++)
					for (ix = 0; ix < OCCUPANCY_GRID; ix++)
					{
						guint   at[3];
						gdouble w[3];
						gdouble part_in = 1.0;

						at[0] = ix;
						at[1] = iy;
						at[2] = iz;
						for (k = 0; k < 3; k++)
						{
							gdouble lo = c->lo[k] + cell[k] * (gdouble) at[k];
							gdouble overlap = MIN (max[k], lo + cell[k]) - MAX (min[k], lo);

							w[k] = lo + 0.5 * cell[k];
							part_in *= cell[k] > 0.0 ? CLAMP (overlap / cell[k], 0.0, 1.0) : 0.0;
						}
						if (!chunk_point_inside (p, fc, w))
							continue;
						in_chunk++;
						in_box += part_in;
					}
			amount = in_chunk > 0 ? c->volume * in_box / (gdouble) in_chunk : 0.0;
		}
		total += amount;
		run += amount;
	}

	if (best_part != NO_INDEX && best > 0.0)
		*material = part_at (self, best_part)->material;
	return box_volume > 0.0 ? total / box_volume : 0.0;
}

/* the snapshot pair is defined with the state code further down */
static GBytes  *mesh_save_snapshot (LrgDestructible  *d);
static gboolean mesh_load_snapshot (LrgDestructible  *d,
                                    GBytes           *bytes,
                                    GError          **error);

static void
lrg_destructible_mesh_destructible_init (LrgDestructibleInterface *iface)
{
	iface->get_destructible_id = mesh_get_id;
	iface->get_dimension = mesh_get_dimension;
	iface->get_bounds = mesh_get_bounds;
	iface->get_material = mesh_get_material;
	iface->get_state = mesh_get_state;
	iface->apply_damage = mesh_apply_damage;
	iface->step = mesh_step;
	iface->restore = mesh_restore;
	iface->attach = mesh_attach;
	iface->detach = mesh_detach;
	iface->save_snapshot = mesh_save_snapshot;
	iface->load_snapshot = mesh_load_snapshot;
	iface->occupancy = mesh_occupancy;
}

/* respawn_body:
 * Builds a falling body again from its record (a loaded state): its
 * shape from its chunks (or its shard), @pose = position (3),
 * orientation (4), linear and angular velocity (3 + 3). Its debris
 * record is made anew (debris-spawned with its tag). */
static void
respawn_body (LrgDestructibleMesh *self,
              Body                *b,
              const gfloat        *pose)
{
	LrgDynamicsWorld          *dyn = dynamics_of (self);
	g_autoptr(LrgPhysicsShape) shape = NULL;
	gdouble                    mass = 0.0;
	gdouble                    volume = 0.0;
	guint                      k;

	b->alive = FALSE;
	if (dyn == NULL)
		return;
	if (b->shard != NULL)
	{
		Part *p = part_at (self, b->shard_part);

		volume = lrg_fracture_chunk_get_volume (b->shard);
		mass = MAX (lrg_destruction_material_get_density (p->material) * volume, 1.0e-3);
		shape = lrg_fracture_chunk_create_shape (b->shard, NULL);
	}
	else if (b->chunks != NULL && b->chunks->len == 1)
	{
		Chunk *c = chunk_at (self, g_array_index (b->chunks, guint, 0));

		mass = c->mass;
		volume = c->volume;
		shape = lrg_fracture_chunk_create_shape (fchunk (self, c), NULL);
	}
	else if (b->chunks != NULL && b->chunks->len > 1)
	{
		shape = lrg_physics_shape_new_compound ();
		for (k = 0; k < b->chunks->len; k++)
		{
			Chunk                     *c = chunk_at (self, g_array_index (b->chunks, guint, k));
			g_autoptr(LrgPhysicsShape) child = lrg_fracture_chunk_create_shape (fchunk (self, c), NULL);

			mass += c->mass;
			volume += c->volume;
			if (child != NULL)
				lrg_physics_shape_compound_add_child (shape, child, c->offset, c->rot);
		}
	}
	if (shape == NULL ||
	    !lrg_dynamics_world_add_body (dyn, shape, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) mass, pose, pose + 3, &b->body, NULL))
		return;
	b->alive = TRUE;
	lrg_dynamics_world_set_body_layer (dyn, b->body, self->debris_layer, LRG_PHYSICS_LAYERS_ALL, NULL);
	lrg_dynamics_world_set_linear_velocity (dyn, b->body, pose + 7, NULL);
	lrg_dynamics_world_set_angular_velocity (dyn, b->body, pose + 10, NULL);
	if (self->world != NULL)
	{
		LrgDebrisManager *debris = lrg_destruction_world_get_debris_manager (self->world);
		guint             piece = lrg_debris_manager_find_piece (debris, self->id, b->tag);

		/* the loaded debris state has this piece (its id, age, sleep):
		 * give it the new body instead of a new piece, or a run that
		 * loaded would part from one that did not */
		if (piece != 0)
		{
			lrg_debris_manager_rebind_piece (debris, piece, b->body);
			return;
		}
	}
	lrg_destructible_emit_debris_spawned (LRG_DESTRUCTIBLE (self), b->body, volume, b->tag);
}

/* ==========================================================================
 * LrgSimStateful
 * ========================================================================== */

static const gchar *
mesh_state_id (LrgSimStateful *s)
{
	return LRG_DESTRUCTIBLE_MESH (s)->id;
}

static void
mesh_save_state (LrgSimStateful *s,
                 LrgStateBuffer *buf)
{
	LrgDestructibleMesh *self = LRG_DESTRUCTIBLE_MESH (s);
	guint                i;
	guint                k;

	lrg_state_buffer_write_uint32 (buf, STATE_MAGIC);
	lrg_state_buffer_write_uint32 (buf, self->chunks->len);
	lrg_state_buffer_write_uint32 (buf, (guint32) self->state);
	lrg_state_buffer_write_uint32 (buf, self->next_tag);
	lrg_state_buffer_write_boolean (buf, self->dirty);
	lrg_state_buffer_write_uint32 (buf, self->settle);
	for (i = 0; i < self->chunks->len; i++)
	{
		const Chunk *c = chunk_at (self, i);

		lrg_state_buffer_write_uint8 (buf, (guint8) c->state);
		lrg_state_buffer_write_double (buf, c->health);
		lrg_state_buffer_write_uint32 (buf, c->cluster);
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_float (buf, c->offset[k]);
		for (k = 0; k < 4; k++)
			lrg_state_buffer_write_float (buf, c->rot[k]);
	}
	lrg_state_buffer_write_uint32 (buf, self->bodies->len);
	for (i = 0; i < self->bodies->len; i++)
	{
		const Body       *b = g_ptr_array_index (self->bodies, i);
		LrgDynamicsWorld *dyn = dynamics_of (self);
		gfloat            pose[13];
		guint             quiet = 0;
		gboolean          sleeping = FALSE;
		gboolean          frozen = FALSE;

		/* the body's pose and velocities: a load builds it again */
		memset (pose, 0, sizeof (pose));
		pose[6] = 1.0f;
		if (b->alive && dyn != NULL)
		{
			lrg_dynamics_world_get_position (dyn, b->body, pose, NULL);
			lrg_dynamics_world_get_orientation (dyn, b->body, pose + 3, NULL);
			lrg_dynamics_world_get_linear_velocity (dyn, b->body, pose + 7, NULL);
			lrg_dynamics_world_get_angular_velocity (dyn, b->body, pose + 10, NULL);
			lrg_dyn_get_body_rest (dyn, b->body, &quiet, &sleeping, &frozen);
		}
		lrg_state_buffer_write_boolean (buf, b->alive);
		for (k = 0; k < 13; k++)
			lrg_state_buffer_write_float (buf, pose[k]);
		/* how long it has been still, asleep, frozen by the debris
		 * manager: the rebuilt body rests as this one did */
		lrg_state_buffer_write_uint32 (buf, quiet);
		lrg_state_buffer_write_boolean (buf, sleeping);
		lrg_state_buffer_write_boolean (buf, frozen);
		lrg_state_buffer_write_uint32 (buf, b->tag);
		lrg_state_buffer_write_boolean (buf, b->has_prev);
		lrg_state_buffer_write_uint32 (buf, b->eval_left);
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_float (buf, b->prev_v[k]);
		lrg_state_buffer_write_boolean (buf, b->shard != NULL);
		if (b->shard != NULL)
		{
			lrg_state_buffer_write_uint32 (buf, b->shard_parent);
			lrg_state_buffer_write_uint32 (buf, b->shard_index);
			for (k = 0; k < 4; k++)
				lrg_state_buffer_write_float (buf, b->shard_rot[k]);
		}
		else
		{
			lrg_state_buffer_write_uint32 (buf, b->chunks->len);
			for (k = 0; k < b->chunks->len; k++)
				lrg_state_buffer_write_uint32 (buf, g_array_index (b->chunks, guint, k));
		}
	}
	if (self->solver != NULL)
		lrg_stress_solver_save_state (self->solver, buf);
}

static gboolean
mesh_load_state (LrgSimStateful  *s,
                 LrgStateBuffer  *buf,
                 GError         **error)
{
	LrgDestructibleMesh *self = LRG_DESTRUCTIBLE_MESH (s);
	g_autoptr(GArray)    chunks = NULL;
	g_autoptr(GPtrArray) bodies = NULL;
	g_autofree gfloat   *poses = NULL;
	g_autofree guint    *rests = NULL;
	guint32              magic;
	guint32              n;
	guint32              state;
	guint32              next_tag;
	guint32              nb;
	gboolean             dirty;
	guint32              settle;
	guint                i;
	guint                k;

	magic = lrg_state_buffer_read_uint32 (buf);
	n = lrg_state_buffer_read_uint32 (buf);
	state = lrg_state_buffer_read_uint32 (buf);
	next_tag = lrg_state_buffer_read_uint32 (buf);
	dirty = lrg_state_buffer_read_boolean (buf);
	settle = lrg_state_buffer_read_uint32 (buf);
	if (!lrg_state_buffer_check (buf, NULL) || magic != STATE_MAGIC || n != self->chunks->len ||
	    state > LRG_DESTRUCTIBLE_STATE_DESTROYED || (self->solver == NULL && n > 0))
		goto corrupt;

	/* read into copies; the live state changes only once all is valid */
	chunks = g_array_copy (self->chunks);
	for (i = 0; i < n; i++)
	{
		Chunk  *c = &g_array_index (chunks, Chunk, i);
		guint8  st = lrg_state_buffer_read_uint8 (buf);

		c->health = lrg_state_buffer_read_double (buf);
		c->cluster = lrg_state_buffer_read_uint32 (buf);
		c->has_static = FALSE;
		for (k = 0; k < 3; k++)
			c->offset[k] = lrg_state_buffer_read_float (buf);
		for (k = 0; k < 4; k++)
			c->rot[k] = lrg_state_buffer_read_float (buf);
		c->gpu = NULL;
		if (st > LRG_DESTRUCTION_CHUNK_GONE || !isfinite (c->health))
			goto corrupt;
		/* saved before its part was removed: another membership */
		if (part_at (self, c->part)->removed && st == LRG_DESTRUCTION_CHUNK_ATTACHED)
			goto corrupt;
		c->state = (LrgDestructionChunkState) st;
	}
	nb = lrg_state_buffer_read_uint32 (buf);
	if (!lrg_state_buffer_check (buf, NULL) || nb > 16u * (n + 1u) * 64u)
		goto corrupt;
	bodies = g_ptr_array_new_with_free_func (body_free);
	poses = g_new0 (gfloat, 13 * (gsize) MAX (nb, 1u));
	rests = g_new0 (guint, 3 * (gsize) MAX (nb, 1u));
	for (i = 0; i < nb; i++)
	{
		Body *b = g_new0 (Body, 1);

		g_ptr_array_add (bodies, b);
		b->alive = lrg_state_buffer_read_boolean (buf);
		for (k = 0; k < 13; k++)
			poses[13 * i + k] = lrg_state_buffer_read_float (buf);
		rests[3 * i] = lrg_state_buffer_read_uint32 (buf);
		rests[3 * i + 1] = lrg_state_buffer_read_boolean (buf);
		rests[3 * i + 2] = lrg_state_buffer_read_boolean (buf);
		b->tag = lrg_state_buffer_read_uint32 (buf);
		b->has_prev = lrg_state_buffer_read_boolean (buf);
		b->eval_left = lrg_state_buffer_read_uint32 (buf);
		for (k = 0; k < 3; k++)
			b->prev_v[k] = lrg_state_buffer_read_float (buf);
		if (lrg_state_buffer_read_boolean (buf))
		{
			Chunk       *pc;
			LrgFracture *child;

			b->shard_parent = lrg_state_buffer_read_uint32 (buf);
			b->shard_index = lrg_state_buffer_read_uint32 (buf);
			for (k = 0; k < 4; k++)
				b->shard_rot[k] = lrg_state_buffer_read_float (buf);
			if (!lrg_state_buffer_check (buf, NULL) || b->shard_parent >= n)
				goto corrupt;
			pc = &g_array_index (chunks, Chunk, b->shard_parent);
			child = lrg_fracture_get_child (part_at (self, pc->part)->fracture, pc->local);
			if (child == NULL || b->shard_index >= lrg_fracture_get_chunk_count (child))
				goto corrupt;
			b->shard_part = pc->part;
			b->shard = lrg_fracture_chunk_ref ((LrgFractureChunk *) lrg_fracture_get_chunk (child, b->shard_index));
		}
		else
		{
			guint32 m = lrg_state_buffer_read_uint32 (buf);

			if (!lrg_state_buffer_check (buf, NULL) || m > n)
				goto corrupt;
			b->chunks = g_array_new (FALSE, FALSE, sizeof (guint));
			for (k = 0; k < m; k++)
			{
				guint32 ci = lrg_state_buffer_read_uint32 (buf);

				if (ci >= n)
					goto corrupt;
				g_array_append_val (b->chunks, ci);
			}
		}
	}
	if (!lrg_state_buffer_check (buf, NULL))
		goto corrupt;
	for (i = 0; i < n; i++)
	{
		Chunk *c = &g_array_index (chunks, Chunk, i);

		if (c->cluster != NO_INDEX && c->cluster >= nb)
			goto corrupt;
	}
	for (i = 0; i < 13 * nb; i++)
		if (!isfinite (poses[i]))
			goto corrupt;
	if (self->solver != NULL && !lrg_stress_solver_load_state (self->solver, buf, error))
		return FALSE;

	/* the bodies of now go: statics, and the falling bodies (the debris
	 * manager's own state was loaded first: its records of them are
	 * already gone, so they are removed from the dynamics world here) */
	for (i = 0; i < self->chunks->len; i++)
		remove_static (self, chunk_at (self, i));
	for (i = 0; i < self->bodies->len; i++)
	{
		Body             *b = g_ptr_array_index (self->bodies, i);
		LrgDynamicsWorld *dyn = dynamics_of (self);

		if (b->alive && dyn != NULL)
			lrg_dynamics_world_remove_body (dyn, b->body, NULL);
		b->alive = FALSE;
	}

	/* commit (GPU meshes and collision instances are not state) */
	for (i = 0; i < n; i++)
	{
		Chunk *live = chunk_at (self, i);
		Chunk *c = &g_array_index (chunks, Chunk, i);

		c->gpu = live->gpu;
		c->instance = live->instance;
		c->in_nav = live->in_nav;
		*live = *c;
	}
	g_ptr_array_unref (self->bodies);
	self->bodies = g_steal_pointer (&bodies);
	self->state = (LrgDestructibleState) state;
	self->next_tag = next_tag;
	self->dirty = dirty;
	self->settle = settle;
	self->parts_epoch++;

	/* the bodies of then, built again where they were, moving as they
	 * moved; statics for the attached chunks */
	for (i = 0; i < self->bodies->len; i++)
	{
		Body *b = g_ptr_array_index (self->bodies, i);

		if (b->alive)
		{
			respawn_body (self, b, poses + 13 * i);
			if (b->alive && dynamics_of (self) != NULL)
				lrg_dyn_set_body_rest (dynamics_of (self), b->body, rests[3 * i], rests[3 * i + 1],
				                       rests[3 * i + 2]);
		}
	}
	ensure_statics (self);
	sync_collision (self);
	return TRUE;

corrupt:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	                     "Destructible mesh state is invalid or truncated");
	return FALSE;
}

static void
lrg_destructible_mesh_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = mesh_state_id;
	iface->save_state = mesh_save_state;
	iface->load_state = mesh_load_state;
}

/* ==========================================================================
 * Snapshot (0.17): LrgDestructible::save_snapshot / load_snapshot
 *
 * The state above rebuilds every falling body where it was, moving and
 * resting as it did. For a rollback or a save that is the whole story:
 * the debris manager's own state is loaded beside it. A snapshot goes to
 * another process alone (a late joiner in an MMO), and there two things
 * are missing:
 *
 * - each piece's record in the world's LrgDebrisManager (age, sleep
 *   time, settled flag, lifetime). The receiver's manager never saw
 *   these pieces: without the records they would start a new life and
 *   be frozen, fade and vanish later than the sender's;
 * - the bodies' poses to the bit. The state holds the public pose
 *   (origin and quaternion), and a body built from it can sit one ulp
 *   beside the original (see lrg_dyn_get_body_exact_pose()): invisible,
 *   but another checksum and the start of a slightly different run.
 *
 * The snapshot therefore is
 *
 *   magic "LRMS" (u32), version (u32),
 *   own state      (u32 length + the LrgSimStateful bytes above),
 *   debris records (u32 length + lrg_debris_manager_save_owner() of this
 *                   mesh's id; length 0 when the mesh is in no world),
 *   exact poses    (u32 count, then per living body in body order its
 *                   tag (u32), centre of mass (3 f32) and orientation
 *                   (4 f32) exactly as the dynamics world stores them),
 *   contacts       (version 2 only, see below),
 *   FNV-1a 64 of everything before it.
 *
 * Version 2 (0.18.1) adds what was still missing for rubble that is
 * moving in contact when the snapshot is taken: the dynamics world's
 * contact state of this mesh's bodies (lrg_dyn_save_contact_state():
 * the persistent manifolds with their warm-start impulses, which body of
 * a pair is A, the order the pairs are solved in, sleep groups). Without
 * it the receiver's pile is the same bodies in the same places, solved
 * from a cold start in another order: equal on the tick of the snapshot,
 * off in the low bits from the next step until everything sleeps. The
 * contacts block is
 *
 *   falling bodies (u32 count, then the tag (u32) of each living body
 *                   the dynamics world still holds, in body order),
 *   static bodies  (u32 count, then the chunk index (u32) of each chunk
 *                   that has a static body, ascending),
 *   contact state  (u32 length + lrg_dyn_save_contact_state() for those
 *                   bodies in that order: falling, then static; length 0
 *                   when the mesh is in no dynamics world).
 *
 * Bodies of other owners that this mesh's pieces touch are named by
 * their state (the built-in name): the ground and every body that is in
 * step on the receiving side are found, the contacts with others start
 * cold there.
 *
 * A version 1 snapshot (what 0.18.0 writes) still loads, exactly as
 * 0.18.0 loaded it.
 * ========================================================================== */

#define SNAPSHOT_MAGIC       (0x534d524cu)   /* "LRMS", little-endian */
#define SNAPSHOT_VERSION_1   (1u)            /* 0.18.0: no contacts block */
#define SNAPSHOT_VERSION     (2u)
#define SNAPSHOT_POSE_BYTES  (32u)           /* tag + 7 floats */

/* one living body's exact pose, as read from a snapshot */
typedef struct
{
	guint32 tag;
	gfloat  center[3];
	gfloat  orientation[4];
} SnapshotPose;

/* snapshot_fnv1a:
 * 64-bit FNV-1a: catches truncation and damage, not forgery. */
static guint64
snapshot_fnv1a (const guint8 *data,
                gsize         size)
{
	guint64 h = G_GUINT64_CONSTANT (0xcbf29ce484222325);
	gsize   i;

	for (i = 0; i < size; i++)
	{
		h ^= data[i];
		h *= G_GUINT64_CONSTANT (0x100000001b3);
	}
	return h;
}

/* snapshot_contact_bodies:
 * The bodies whose contact state travels, in the order both sides list
 * them: every living falling body the dynamics world still holds (its
 * tag goes to @tags), then every chunk's static body (its chunk index
 * goes to @statics). Returns the dynamics ids in that order. */
static GArray *
snapshot_contact_bodies (LrgDestructibleMesh *self,
                         GArray              *tags,
                         GArray              *statics)
{
	LrgDynamicsWorld *dyn = dynamics_of (self);
	GArray           *ids = g_array_new (FALSE, FALSE, sizeof (guint));
	guint             i;

	for (i = 0; dyn != NULL && i < self->bodies->len; i++)
	{
		const Body *b = g_ptr_array_index (self->bodies, i);
		gfloat      pose[7];
		guint32     tag = b->tag;

		/* a body the debris manager removed in the last step is still
		 * "alive" here until this mesh's next step, but it is in no
		 * dynamics world any more */
		if (!b->alive || !lrg_dyn_get_body_exact_pose (dyn, b->body, pose, pose + 3))
			continue;
		g_array_append_val (ids, b->body);
		g_array_append_val (tags, tag);
	}
	for (i = 0; dyn != NULL && i < self->chunks->len; i++)
	{
		const Chunk *c = chunk_at (self, i);
		guint32      index = i;

		if (!c->has_static)
			continue;
		g_array_append_val (ids, c->static_body);
		g_array_append_val (statics, index);
	}
	return ids;
}

static GBytes *
mesh_save_snapshot (LrgDestructible *d)
{
	LrgDestructibleMesh       *self = LRG_DESTRUCTIBLE_MESH (d);
	LrgDynamicsWorld          *dyn = dynamics_of (self);
	g_autoptr(LrgStateBuffer)  buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)  own = lrg_state_buffer_new ();
	g_autoptr(GBytes)          records = NULL;
	g_autoptr(GArray)          contact_tags = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GArray)          contact_statics = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GArray)          contact_ids = NULL;
	g_autoptr(GByteArray)      contacts = g_byte_array_new ();
	const guint8              *data;
	gsize                      size = 0;
	guint32                    living = 0;
	guint                      i;
	guint                      k;

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self), own);
	if (self->world != NULL)
		records = lrg_debris_manager_save_owner (lrg_destruction_world_get_debris_manager (self->world), self->id);

	lrg_state_buffer_write_uint32 (buffer, SNAPSHOT_MAGIC);
	lrg_state_buffer_write_uint32 (buffer, SNAPSHOT_VERSION);
	data = lrg_state_buffer_get_data (own, &size);
	lrg_state_buffer_write_data (buffer, data, size);
	data = records != NULL ? g_bytes_get_data (records, &size) : NULL;
	lrg_state_buffer_write_data (buffer, data, data != NULL ? size : 0);

	/* the living bodies' poses as stored, in body order (the order the
	 * own state lists them in and a load rebuilds them in) */
	for (i = 0; dyn != NULL && i < self->bodies->len; i++)
		if (((const Body *) g_ptr_array_index (self->bodies, i))->alive)
			living++;
	lrg_state_buffer_write_uint32 (buffer, living);
	for (i = 0; dyn != NULL && i < self->bodies->len; i++)
	{
		const Body *b = g_ptr_array_index (self->bodies, i);
		gfloat      pose[7] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };

		if (!b->alive)
			continue;
		lrg_dyn_get_body_exact_pose (dyn, b->body, pose, pose + 3);
		lrg_state_buffer_write_uint32 (buffer, b->tag);
		for (k = 0; k < 7; k++)
			lrg_state_buffer_write_float (buffer, pose[k]);
	}

	/* the contacts block (version 2): whose contact state it is, then
	 * the dynamics world's bytes */
	contact_ids = snapshot_contact_bodies (self, contact_tags, contact_statics);
	if (dyn == NULL ||
	    !lrg_dyn_save_contact_state (dyn, (const guint *) (gpointer) contact_ids->data, contact_ids->len, NULL, NULL,
	                                 contacts))
		g_byte_array_set_size (contacts, 0);
	lrg_state_buffer_write_uint32 (buffer, contact_tags->len);
	for (i = 0; i < contact_tags->len; i++)
		lrg_state_buffer_write_uint32 (buffer, g_array_index (contact_tags, guint32, i));
	lrg_state_buffer_write_uint32 (buffer, contact_statics->len);
	for (i = 0; i < contact_statics->len; i++)
		lrg_state_buffer_write_uint32 (buffer, g_array_index (contact_statics, guint32, i));
	lrg_state_buffer_write_data (buffer, contacts->data, contacts->len);

	data = lrg_state_buffer_get_data (buffer, &size);
	lrg_state_buffer_write_uint64 (buffer, snapshot_fnv1a (data, size));
	return lrg_state_buffer_to_bytes (buffer);
}

/* snapshot_load:
 * The loader. With @guarded the state of now is kept as a snapshot of
 * its own first and put back when the load fails after it began to
 * change things, so that a refused snapshot changes nothing; the undo
 * itself runs unguarded. */
static gboolean
snapshot_load (LrgDestructibleMesh  *self,
               GBytes               *bytes,
               gboolean              guarded,
               GError              **error)
{
	LrgDynamicsWorld          *dyn = dynamics_of (self);
	g_autoptr(LrgStateBuffer)  buffer = NULL;
	g_autoptr(LrgStateBuffer)  own_buffer = NULL;
	g_autoptr(GBytes)          own = NULL;
	g_autoptr(GBytes)          records = NULL;
	g_autoptr(GBytes)          undo = NULL;
	g_autofree SnapshotPose   *poses = NULL;
	g_autoptr(GArray)          contact_tags = NULL;
	g_autoptr(GArray)          contact_statics = NULL;
	g_autoptr(GBytes)          contacts = NULL;
	const guint8              *data;
	gsize                      size = 0;
	guint32                    magic;
	guint32                    version;
	guint32                    n_poses;
	guint64                    sum;
	gboolean                   has_records;
	guint                      next = 0;
	guint                      i;
	guint                      k;

	/* 1. the container, before anything changes: magic, version, the two
	 *    blocks, a pose list whose count fits what is left exactly, and
	 *    the checksum over all of it */
	data = g_bytes_get_data (bytes, &size);
	if (data == NULL || size < 28)
		goto corrupt;
	buffer = lrg_state_buffer_new_from_bytes (bytes);
	magic = lrg_state_buffer_read_uint32 (buffer);
	version = lrg_state_buffer_read_uint32 (buffer);
	if (magic != SNAPSHOT_MAGIC || (version != SNAPSHOT_VERSION_1 && version != SNAPSHOT_VERSION))
		goto corrupt;
	own = lrg_state_buffer_read_data (buffer);
	records = lrg_state_buffer_read_data (buffer);
	n_poses = lrg_state_buffer_read_uint32 (buffer);
	/* version 1 ends with the pose list; version 2 has at least the
	 * three counts of an empty contacts block after it */
	if (own == NULL || records == NULL || !lrg_state_buffer_check (buffer, NULL) ||
	    (version == SNAPSHOT_VERSION_1
	         ? lrg_state_buffer_get_remaining (buffer) != (gsize) n_poses * SNAPSHOT_POSE_BYTES + 8
	         : lrg_state_buffer_get_remaining (buffer) < (gsize) n_poses * SNAPSHOT_POSE_BYTES + 12 + 8))
		goto corrupt;
	poses = g_new0 (SnapshotPose, MAX (n_poses, 1u));
	for (i = 0; i < n_poses; i++)
	{
		gdouble length2 = 0.0;

		poses[i].tag = lrg_state_buffer_read_uint32 (buffer);
		for (k = 0; k < 3; k++)
			poses[i].center[k] = lrg_state_buffer_read_float (buffer);
		for (k = 0; k < 4; k++)
		{
			poses[i].orientation[k] = lrg_state_buffer_read_float (buffer);
			length2 += (gdouble) poses[i].orientation[k] * poses[i].orientation[k];
		}
		/* finite, and a rotation up to rounding (NaN fails both tests) */
		if (!isfinite (poses[i].center[0]) || !isfinite (poses[i].center[1]) || !isfinite (poses[i].center[2]) ||
		    !(length2 > 0.9995 && length2 < 1.0005))
			goto corrupt;
	}
	if (version != SNAPSHOT_VERSION_1)
	{
		guint32 n_tags;
		guint32 n_statics;
		guint   at = 0;

		/* the falling bodies named are living bodies of the pose list, in
		 * its order, none twice (the list is in body order on both sides) */
		n_tags = lrg_state_buffer_read_uint32 (buffer);
		if (!lrg_state_buffer_check (buffer, NULL) || n_tags > n_poses ||
		    lrg_state_buffer_get_remaining (buffer) < (gsize) n_tags * 4 + 8 + 8)
			goto corrupt;
		contact_tags = g_array_sized_new (FALSE, FALSE, sizeof (guint32), n_tags);
		for (i = 0; i < n_tags; i++)
		{
			guint32 tag = lrg_state_buffer_read_uint32 (buffer);

			while (at < n_poses && poses[at].tag != tag)
				at++;
			if (at == n_poses)
				goto corrupt;
			at++;
			g_array_append_val (contact_tags, tag);
		}
		/* the chunks with a static body: of this mesh, ascending */
		n_statics = lrg_state_buffer_read_uint32 (buffer);
		if (!lrg_state_buffer_check (buffer, NULL) || n_statics > self->chunks->len ||
		    lrg_state_buffer_get_remaining (buffer) < (gsize) n_statics * 4 + 4 + 8)
			goto corrupt;
		contact_statics = g_array_sized_new (FALSE, FALSE, sizeof (guint32), n_statics);
		for (i = 0; i < n_statics; i++)
		{
			guint32 index = lrg_state_buffer_read_uint32 (buffer);

			if (index >= self->chunks->len ||
			    (i > 0 && index <= g_array_index (contact_statics, guint32, i - 1)))
				goto corrupt;
			g_array_append_val (contact_statics, index);
		}
		/* the dynamics world's own bytes, checked by it now (for that
		 * many bodies): a block that passes cannot fail to load later */
		contacts = lrg_state_buffer_read_data (buffer);
		if (contacts == NULL || !lrg_state_buffer_check (buffer, NULL))
			goto corrupt;
		if (g_bytes_get_size (contacts) > 0)
		{
			gsize         contacts_size = 0;
			const guint8 *contacts_data = g_bytes_get_data (contacts, &contacts_size);

			if (!lrg_dyn_check_contact_state (contacts_data, contacts_size, n_tags + n_statics))
				goto corrupt;
		}
	}
	sum = lrg_state_buffer_read_uint64 (buffer);
	if (!lrg_state_buffer_check (buffer, NULL) || lrg_state_buffer_get_remaining (buffer) != 0 ||
	    sum != snapshot_fnv1a (data, size - 8))
		goto corrupt;

	/* 2. the debris records are checked now too: a block that passes
	 *    cannot fail to load in step 5 */
	has_records = g_bytes_get_size (records) > 0;
	if (has_records && !lrg_debris_manager_check_owner_state (records, NULL, error))
		return FALSE;

	/* 3. the own state, all or nothing by itself. It removes this mesh's
	 *    bodies of now and builds the snapshot's; each rebuilt body is
	 *    handed to the debris piece with its tag when this side has one,
	 *    or makes a new piece (debris-spawned) when it does not */
	if (guarded)
		undo = mesh_save_snapshot (LRG_DESTRUCTIBLE (self));
	own_buffer = lrg_state_buffer_new_from_bytes (own);
	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self), own_buffer, error))
		return FALSE;

	/* 4. the exact poses: one per living body, in order, same tag, and
	 *    within rounding of the pose the state just gave that body (a
	 *    pose list that does not belong to this state is refused) */
	for (i = 0; dyn != NULL && i < self->bodies->len; i++)
	{
		Body   *b = g_ptr_array_index (self->bodies, i);
		gfloat    now[7];
		gfloat    tolerance;
		guint     quiet = 0;
		gboolean  sleeping = FALSE;
		gboolean  frozen = FALSE;

		if (!b->alive)
			continue;
		if (next >= n_poses || poses[next].tag != b->tag ||
		    !lrg_dyn_get_body_exact_pose (dyn, b->body, now, now + 3))
			goto mismatch;
		tolerance = 1.0e-3f * (1.0f + fabsf (now[0]) + fabsf (now[1]) + fabsf (now[2]));
		for (k = 0; k < 3; k++)
			if (!(fabsf (poses[next].center[k] - now[k]) <= tolerance))
				goto mismatch;
		for (k = 0; k < 4; k++)
			if (!(fabsf (poses[next].orientation[k] - now[3 + k]) <= 1.0e-3f))
				goto mismatch;
		/* the rest the state gave the body survives the exact pose */
		lrg_dyn_get_body_rest (dyn, b->body, &quiet, &sleeping, &frozen);
		if (!lrg_dyn_set_body_exact_pose (dyn, b->body, poses[next].center, poses[next].orientation))
			goto mismatch;
		lrg_dyn_set_body_rest (dyn, b->body, quiet, sleeping, frozen);
		next++;
	}
	if (dyn != NULL && next != n_poses)
		goto mismatch;

	/* 5. the records, matched to the pieces by tag: every piece gets the
	 *    sender's age, sleep time, settled flag and lifetime and keeps the
	 *    body step 3 gave it; pieces of tags the snapshot does not have
	 *    (bodies step 3 removed) are dropped */
	if (has_records && self->world != NULL &&
	    !lrg_debris_manager_load_owner (lrg_destruction_world_get_debris_manager (self->world), self->id, records,
	                                    error))
	{
		if (undo != NULL)
			snapshot_load (self, undo, FALSE, NULL);
		return FALSE;
	}

	/* 6. a body the state calls living whose piece the sender's manager
	 *    had already removed (it faded in the sender's last step; the
	 *    sender's mesh notes that in its next one): the sender's dynamics
	 *    world no longer has that body, so this one's must not either.
	 *    The record stays "alive" until the next step, as the sender's */
	for (i = 0; has_records && dyn != NULL && self->world != NULL && i < self->bodies->len; i++)
	{
		Body *b = g_ptr_array_index (self->bodies, i);

		if (b->alive &&
		    lrg_debris_manager_find_piece (lrg_destruction_world_get_debris_manager (self->world), self->id, b->tag) == 0)
			lrg_dynamics_world_remove_body (dyn, b->body, NULL);
	}

	/* 7. the contact state (version 2), last: every body is where it was
	 *    and rests as it did, so the manifolds find the bodies they were
	 *    saved with. This side's list is made the way the sender made
	 *    its own; when the two do not name the same bodies (the sender's
	 *    world held a body this one does not, or the other way round) the
	 *    snapshot is still good and the pile starts cold, as a version 1
	 *    snapshot's does */
	if (dyn != NULL && contacts != NULL && g_bytes_get_size (contacts) > 0)
	{
		g_autoptr(GArray)  my_tags = g_array_new (FALSE, FALSE, sizeof (guint32));
		g_autoptr(GArray)  my_statics = g_array_new (FALSE, FALSE, sizeof (guint32));
		g_autoptr(GArray)  ids = snapshot_contact_bodies (self, my_tags, my_statics);
		gsize              contacts_size = 0;
		const guint8      *contacts_data = g_bytes_get_data (contacts, &contacts_size);
		gboolean           same;

		same = my_tags->len == contact_tags->len && my_statics->len == contact_statics->len &&
		       (my_tags->len == 0 ||
		        memcmp (my_tags->data, contact_tags->data, (gsize) my_tags->len * sizeof (guint32)) == 0) &&
		       (my_statics->len == 0 ||
		        memcmp (my_statics->data, contact_statics->data, (gsize) my_statics->len * sizeof (guint32)) == 0);
		if (same && !lrg_dyn_load_contact_state (dyn, (const guint *) (gpointer) ids->data, ids->len, contacts_data,
		                                         contacts_size, NULL, NULL, NULL, NULL))
			goto mismatch;
	}
	return TRUE;

mismatch:
	/* the state went in before the pose list proved wrong: back to what
	 * it was */
	if (undo != NULL)
		snapshot_load (self, undo, FALSE, NULL);
	/* fall through */
corrupt:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	                     "Destructible mesh snapshot is invalid or truncated");
	return FALSE;
}

static gboolean
mesh_load_snapshot (LrgDestructible  *d,
                    GBytes           *bytes,
                    GError          **error)
{
	return snapshot_load (LRG_DESTRUCTIBLE_MESH (d), bytes, TRUE, error);
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

void
lrg_destructible_mesh_set_colors (LrgDestructibleMesh *self,
                                  guint                part,
                                  const guint8        *surface,
                                  const guint8        *interior)
{
	Part *p;
	guint i;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self));
	g_return_if_fail (surface != NULL && interior != NULL);
	if (part >= self->parts->len)
		return;
	p = part_at (self, part);
	memcpy (p->surface, surface, 4);
	memcpy (p->interior, interior, 4);
	/* the meshes of that part are rebuilt with the new colours */
	for (i = 0; i < self->chunks->len; i++)
		if (chunk_at (self, i)->part == part)
			g_clear_object (&chunk_at (self, i)->gpu);
	for (i = 0; i < self->bodies->len; i++)
	{
		Body *b = g_ptr_array_index (self->bodies, i);

		if (b->shard != NULL && b->shard_part == part)
			g_clear_object (&b->gpu);
	}
}

void
lrg_destructible_mesh_set_shader (LrgDestructibleMesh *self,
                                  GrlShader           *shader)
{
	g_return_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self));
	g_set_object (&self->shader, shader);
}

/* build_gpu_mesh:
 * A centred, vertex-coloured mesh of @fc: @surface on the original
 * faces, @interior on the cut ones. */
static GrlMesh *
build_gpu_mesh (const LrgFractureChunk *fc,
                const Part             *p)
{
	static const gfloat  tri_vertices[9] = { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f };
	static const guint16 tri_indices[3] = { 0, 1, 2 };
	GrlMesh             *wrapper;
	Mesh                *handle;
	Mesh                 m;
	const gfloat        *pos;
	const gfloat        *nrm;
	const gfloat        *uv;
	const guint32       *idx;
	const guint32       *mats;
	gfloat               com[3];
	guint                nv;
	guint                ni;
	guint                i;
	guint                k;

	pos = lrg_fracture_chunk_get_positions (fc, &nv);
	nv /= 3;
	nrm = lrg_fracture_chunk_get_normals (fc, NULL);
	uv = lrg_fracture_chunk_get_texcoords (fc, NULL);
	idx = lrg_fracture_chunk_get_indices (fc, &ni);
	mats = lrg_fracture_chunk_get_triangle_materials (fc, NULL);
	if (nv == 0 || nv > MESH_MAX_VERTS || ni == 0)
		return NULL;
	lrg_fracture_chunk_get_center_of_mass (fc, com);

	memset (&m, 0, sizeof (m));
	m.vertexCount = (int) nv;
	m.triangleCount = (int) (ni / 3);
	m.vertices = RL_MALLOC (3 * sizeof (float) * nv);
	m.normals = RL_MALLOC (3 * sizeof (float) * nv);
	m.texcoords = RL_MALLOC (2 * sizeof (float) * nv);
	m.colors = RL_MALLOC (4 * nv);
	m.indices = RL_MALLOC (sizeof (unsigned short) * ni);
	for (i = 0; i < nv; i++)
		for (k = 0; k < 3; k++)
		{
			m.vertices[3 * i + k] = pos[3 * i + k] - com[k];
			m.normals[3 * i + k] = nrm != NULL ? nrm[3 * i + k] : 0.0f;
		}
	for (i = 0; i < 2 * nv; i++)
		m.texcoords[i] = uv != NULL ? uv[i] : 0.0f;
	for (i = 0; i < ni; i++)
	{
		const guint8 *col = (mats != NULL && mats[i / 3] == p->interior_material) ? p->interior : p->surface;

		m.indices[i] = (unsigned short) idx[i];
		memcpy (m.colors + 4 * idx[i], col, 4);
	}

	wrapper = grl_mesh_new_custom (tri_vertices, 3, NULL, tri_indices, 3);
	if (wrapper == NULL)
	{
		UnloadMesh (m);
		return NULL;
	}
	handle = (Mesh *) grl_mesh_get_handle (wrapper);
	UnloadMesh (*handle);
	*handle = m;
	UploadMesh (handle, false);
	return wrapper;
}

/* draw_one:
 * Draws a GPU mesh with a column-major matrix. */
static void
draw_one (LrgDestructibleMesh *self,
          GrlMesh             *mesh,
          const gfloat        *f)
{
	Matrix mx;

	mx.m0 = f[0];   mx.m1 = f[1];   mx.m2 = f[2];   mx.m3 = f[3];
	mx.m4 = f[4];   mx.m5 = f[5];   mx.m6 = f[6];   mx.m7 = f[7];
	mx.m8 = f[8];   mx.m9 = f[9];   mx.m10 = f[10]; mx.m11 = f[11];
	mx.m12 = f[12]; mx.m13 = f[13]; mx.m14 = f[14]; mx.m15 = f[15];
	DrawMesh (*(Mesh *) grl_mesh_get_handle (mesh), self->material, mx);
}

void
lrg_destructible_mesh_draw (LrgDestructibleMesh *self)
{
	guint i;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self));
	if (!IsWindowReady ())
		return;
	if (!self->material_ready)
	{
		self->material = LoadMaterialDefault ();
		self->default_shader = self->material.shader;
		self->material_ready = TRUE;
	}
	self->material.shader = self->shader != NULL ? *(Shader *) grl_shader_get_handle (self->shader)
	                                             : self->default_shader;

	for (i = 0; i < self->chunks->len; i++)
	{
		Chunk *c = chunk_at (self, i);
		gfloat m[16];

		if (!lrg_destructible_mesh_get_chunk_matrix (self, i, m))
			continue;
		if (c->gpu == NULL)
			c->gpu = build_gpu_mesh (fchunk (self, c), part_at (self, c->part));
		if (c->gpu != NULL)
			draw_one (self, c->gpu, m);
	}
	for (i = 0; i < self->bodies->len; i++)
	{
		Body  *b = g_ptr_array_index (self->bodies, i);
		gfloat m[16];
		gfloat zero[3] = { 0.0f, 0.0f, 0.0f };
		gfloat ident[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

		if (b->shard == NULL || !body_matrix (self, b, zero, ident, m))
			continue;
		if (b->gpu == NULL)
			b->gpu = build_gpu_mesh (b->shard, part_at (self, b->shard_part));
		if (b->gpu != NULL)
			draw_one (self, b->gpu, m);
	}
}

void
lrg_destructible_mesh_release_gpu (LrgDestructibleMesh *self)
{
	guint i;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self));
	for (i = 0; self->chunks != NULL && i < self->chunks->len; i++)
		g_clear_object (&chunk_at (self, i)->gpu);
	for (i = 0; self->bodies != NULL && i < self->bodies->len; i++)
		g_clear_object (&((Body *) g_ptr_array_index (self->bodies, i))->gpu);
	if (self->material_ready && IsWindowReady ())
	{
		/* the default material's shader and texture belong to raylib */
		MemFree (self->material.maps);
	}
	self->material_ready = FALSE;
}

/* ==========================================================================
 * restore-part (0.17): one part back to intact, in place
 *
 * This block belongs to lrg_destructible_mesh_restore_part() and
 * lrg_destructible_mesh_get_part_revision(). Outside it the feature has
 * three kinds of lines, each marked "restore-part": the latent bonds in
 * bond_touching(), Part.revision / LrgDestructibleMesh.parts_epoch, and
 * the places that move them.
 * ========================================================================== */

/* chunk_rest_anchored:
 * Whether a chunk standing at its rest place is anchored: on the ground
 * or in an anchor box. The rule of anchor_chunks(), for one chunk. */
static gboolean
chunk_rest_anchored (LrgDestructibleMesh *self,
                     const Chunk         *c)
{
	gboolean anchored = self->ground_anchor && c->lo[1] <= self->ground_height + self->anchor_tolerance;
	guint    j;

	for (j = 0; !anchored && j + 5 < self->anchor_boxes->len; j += 6)
	{
		const gdouble *box = &g_array_index (self->anchor_boxes, gdouble, j);

		anchored = boxes_touch (c->lo, c->hi, box, box + 3, 0.0);
	}
	return anchored;
}

/* restore_part_solver:
 * Puts the nodes of chunks @first .. @end - 1 and every bond that ends
 * at one of them back into the stress graph as a part joining now would
 * have them:
 *
 *   node  not removed, at its rest place, no pending push, anchored by
 *         the rule of anchor_chunks();
 *   bond  at its rest frame without accumulated impulse; whole when the
 *         chunk at its other end is attached (or is of the part too),
 *         broken when that chunk is gone or falling.
 *
 * 0.18.0 did this by saving the solver's state, rewriting these fields
 * in the bytes and loading them. 0.18.1 asks the solver: restore_node()
 * for each node, then per bond reset_bond() and mend_bond() or
 * break_bond(), then the islands, as a load computes them. The result
 * is the same bit for bit (tests/test-stress-solver.c keeps the rewrite
 * as its reference; tests/test-destructible-structure.c compares the
 * mesh's bytes with 0.18.0's), and the mesh no longer depends on the
 * layout of the solver's state. The solver's rest position and frame are
 * what add_part_chunks() and the bond builders gave it (the node at the
 * chunk's centre of mass, the frame that record_bond_rest() copied).
 * Nothing changes when it refuses. */
static gboolean
restore_part_solver (LrgDestructibleMesh  *self,
                     guint                 first,
                     guint                 end,
                     GError              **error)
{
	guint nb = lrg_stress_solver_get_bond_count (self->solver);
	guint i;

	if (lrg_stress_solver_get_node_count (self->solver) != self->chunks->len || 6 * (gsize) nb != self->bond_rest->len)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_FAILED,
		                     "The stress graph does not match the destructible's chunks");
		return FALSE;
	}

	/* the nodes first: a bond is mended only between present nodes */
	for (i = first; i < end; i++)
		lrg_stress_solver_restore_node (self->solver, i, chunk_rest_anchored (self, chunk_at (self, i)));
	for (i = 0; i < nb; i++)
	{
		guint    a = 0;
		guint    b = 0;
		gboolean a_mine;
		gboolean b_mine;

		lrg_stress_solver_get_bond_nodes (self->solver, i, &a, &b);
		a_mine = a >= first && a < end;
		b_mine = b >= first && b < end;
		if (!a_mine && !b_mine)
			continue;
		lrg_stress_solver_reset_bond (self->solver, i);
		/* the part's chunks all stand after this call; the other end as
		 * it is now. A bond the solver will not mend (its other node is
		 * out of the graph, which an attached chunk's never is) stays
		 * broken. */
		if (!((a_mine || chunk_at (self, a)->state == LRG_DESTRUCTION_CHUNK_ATTACHED) &&
		      (b_mine || chunk_at (self, b)->state == LRG_DESTRUCTION_CHUNK_ATTACHED)) ||
		    !lrg_stress_solver_mend_bond (self->solver, i))
			lrg_stress_solver_break_bond (self->solver, i);
	}
	lrg_stress_solver_update_islands (self->solver);
	return TRUE;
}

gboolean
lrg_destructible_mesh_restore_part (LrgDestructibleMesh  *self,
                                    guint                 part,
                                    GError              **error)
{
	g_autoptr(GPtrArray) regroup = NULL;   /* GArray of guint: chunks of clusters to form again */
	g_autoptr(GArray)    regroup_mats = NULL;
	g_autoptr(GArray)    regroup_v = NULL;
	Part                *p;
	guint                first;
	guint                end;
	guint                n_bodies;
	guint                i;
	guint                j;
	guint                k;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), FALSE);

	if (part >= self->parts->len)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND,
		             "Destructible '%s' has no part %u", self->id, part);
		return FALSE;
	}
	p = part_at (self, part);
	if (p->removed)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		             "Part %u of '%s' was removed: a removed part never stands again", part, self->id);
		return FALSE;
	}
	/* nothing is built yet: every part is whole */
	if (!self->prepared)
		return TRUE;
	first = p->first;
	end = first + p->count;

	/* 1. the stress graph, first: it is the one step that can refuse,
	 * and nothing else has changed yet. It reads the other chunks'
	 * states, which the steps below leave alone. */
	if (!restore_part_solver (self, first, end, error))
		return FALSE;

	/* 2. the part's debris goes, in body order. A shard of one of its
	 * chunks and a body made only of its chunks are removed through the
	 * debris manager. A cluster that also holds chunks of other parts
	 * cannot lose some of its chunks (a body's shape and mass are fixed),
	 * so it is removed and the others' chunks are formed again below,
	 * where they are and moving as the cluster moved. Bodies spawned by
	 * this call are not looked at (n_bodies). */
	regroup = g_ptr_array_new_with_free_func ((GDestroyNotify) g_array_unref);
	regroup_mats = g_array_new (FALSE, FALSE, sizeof (gfloat));
	regroup_v = g_array_new (FALSE, FALSE, sizeof (gfloat));
	n_bodies = self->bodies->len;
	for (i = 0; i < n_bodies; i++)
	{
		Body             *b = g_ptr_array_index (self->bodies, i);
		g_autoptr(GArray) others = NULL;
		guint             own = 0;

		if (b->shard != NULL)
		{
			if (b->shard_part == part)
				remove_body (self, b);
			continue;
		}
		if (b->chunks == NULL)
			continue;
		others = g_array_new (FALSE, FALSE, sizeof (guint));
		for (k = 0; k < b->chunks->len; k++)
		{
			guint ci = g_array_index (b->chunks, guint, k);

			/* a record that was split keeps its list: only chunks that
			 * still fall with this body count */
			if (chunk_at (self, ci)->cluster != i || chunk_at (self, ci)->state != LRG_DESTRUCTION_CHUNK_FALLING)
				continue;
			if (ci >= first && ci < end)
				own++;
			else
				g_array_append_val (others, ci);
		}
		if (own == 0)
			continue;
		if (others->len > 0 && b->alive)
		{
			gfloat v[3] = { 0.0f, 0.0f, 0.0f };

			for (k = 0; k < others->len; k++)
			{
				Chunk *c = chunk_at (self, g_array_index (others, guint, k));
				gfloat m[16];

				if (!body_matrix (self, b, c->offset, c->rot, m))
					rest_matrix (self, c, m);
				g_array_append_vals (regroup_mats, m, 16);
			}
			if (dynamics_of (self) != NULL)
				lrg_dynamics_world_get_linear_velocity (dynamics_of (self), b->body, v, NULL);
			g_array_append_vals (regroup_v, v, 3);
			g_ptr_array_add (regroup, g_steal_pointer (&others));
		}
		/* a body without physics (no dynamics world) has nothing to
		 * remove: its other chunks stay marked falling with it */
		remove_body (self, b);
	}

	/* 3. the part's chunks stand again, whole, as add_part_chunks()
	 * made them */
	for (i = first; i < end; i++)
	{
		Chunk *c = chunk_at (self, i);

		c->state = LRG_DESTRUCTION_CHUNK_ATTACHED;
		c->health = c->max_health;
		c->cluster = NO_INDEX;
		memset (c->offset, 0, sizeof (c->offset));
		c->rot[0] = c->rot[1] = c->rot[2] = 0.0f;
		c->rot[3] = 1.0f;
	}
	p->revision++;

	/* 4. what is left of the mixed clusters: one body per island of the
	 * graph (the bonds to the restored chunks are broken now, so a
	 * cluster they held together comes apart), in the order the islands
	 * appear in the cluster */
	for (i = 0, k = 0; i < regroup->len; i++)
	{
		GArray           *members = g_ptr_array_index (regroup, i);
		const gfloat     *mats = &g_array_index (regroup_mats, gfloat, 16 * k);
		const gfloat     *v = &g_array_index (regroup_v, gfloat, 3 * i);
		g_autoptr(GArray) islands = g_array_new (FALSE, FALSE, sizeof (guint));
		guint             m;

		for (m = 0; m < members->len; m++)
		{
			guint    is = lrg_stress_solver_get_island (self->solver, g_array_index (members, guint, m));
			gboolean seen = FALSE;

			for (j = 0; j < islands->len && !seen; j++)
				seen = g_array_index (islands, guint, j) == is;
			if (!seen)
				g_array_append_val (islands, is);
		}
		for (j = 0; j < islands->len; j++)
		{
			g_autoptr(GArray) list = g_array_new (FALSE, FALSE, sizeof (guint));
			g_autoptr(GArray) lm = g_array_new (FALSE, FALSE, sizeof (gfloat));

			for (m = 0; m < members->len; m++)
			{
				guint ci = g_array_index (members, guint, m);

				if (lrg_stress_solver_get_island (self->solver, ci) != g_array_index (islands, guint, j))
					continue;
				g_array_append_val (list, ci);
				g_array_append_vals (lm, mats + 16 * m, 16);
			}
			spawn_cluster (self, list, (const gfloat *) lm->data, v);
		}
		k += members->len;
	}

	/* 5. bodies, collision, the overall state; the structure settles
	 * again as after any change */
	self->dirty = TRUE;
	self->settle = self->settle_steps;
	ensure_statics (self);
	sync_collision (self);
	update_state (self, TRUE);
	if (self->world != NULL)
		lrg_destruction_world_refresh_private (self->world, LRG_DESTRUCTIBLE (self));
	return TRUE;
}

guint
lrg_destructible_mesh_get_part_revision (LrgDestructibleMesh *self,
                                         guint                part)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (self), 0);
	return part < self->parts->len ? part_at (self, part)->revision + self->parts_epoch : 0;
}

/* end of restore-part */
