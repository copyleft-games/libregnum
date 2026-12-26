/* lrg-destructible-mesh-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructibleMeshComponent. Joining (first fixed update, or
 * lrg_destructible_mesh_component_join()):
 *
 *   1. the fracture: the one set, the fracture-path cache, or one built
 *      from the entity's cube mesh renderer (size x scale), in the
 *      entity's rigid frame, with the material's pattern and the
 *      component's chunk count and child level;
 *   2. the destructible: without a structure, a new LrgDestructibleMesh
 *      (id = the entity's GUID) added to the world's destruction world at
 *      once; with one, the world's LrgDestructibleStructure of that name
 *      (object data on the world: the structure and its member
 *      components), which the entity joins as a member named by its GUID.
 *      The structure stands from the first fixed update after the tick
 *      its first members joined, when whichever member runs first adds
 *      its mesh to the world; members joining later bond into it at once
 *      (0.16.4). A member leaving the world leaves the structure in place
 *      (its part is removed, the others stand on); the last one out takes
 *      the structure out of the world;
 *   3. the entity's mesh renderer and rigid body are turned off: the
 *      chunks draw (collect_render) and collide (the destructible's
 *      static bodies) instead.
 *
 * Member states (0.18.1). A standing structure is asked once per fixed
 * step which members changed state (lrg_destructible_structure_update()):
 * by the first of its member components to run in that step, in the
 * component phase, which comes before the step's physics and destruction
 * step. So what one fixed step's damage did is reported at the start of
 * the next, with no step, damage delivery or dynamics callback on the
 * stack, and structures are served in the order the entity tree reaches
 * their first member. Each member component listens to its structure and
 * passes its own member's change on as its member-state-changed signal.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <raylib.h>

#include "lrg-destructible-mesh-component.h"
#include "lrg-mesh-renderer-component.h"
#include "lrg-rigid-body-component.h"
#include "../lrg-entity3d.h"
#include "../lrg-world3d.h"
#include "../lrg-world3d-physics-private.h"
#include "../../core/lrg-math3d.h"
#include "../../core/lrg-asset-manager.h"
#include "../../destruction/lrg-destruction-world.h"
#include "../../destruction/lrg-destruction-material.h"
#include "../../destruction/lrg-destructible-structure.h"
#include "../../destruction/lrg-destructible-private.h"
#include "../../graphics/lrg-gpu-thread-private.h"
#include "../../substance/lrg-made-of-private.h"
#include "../../substance/lrg-substance-parts.h"
#include "../../substance/lrg-weight-component-private.h"

#define STRUCTURES_KEY "lrg-destruction-structures"

struct _LrgDestructibleMeshComponent
{
	LrgComponent         parent_instance;

	LrgFracture         *fracture;
	gchar               *fracture_path;
	gchar               *anchors;
	gchar               *material;
	gchar               *structure;
	guint                chunk_count;
	guint                seed;
	guint                hierarchy_depth;
	gboolean             has_pattern;
	LrgFracturePattern   pattern;
	gdouble              strength_scale;

	LrgDestructibleMesh *mesh;            /* owned ref once joined */
	guint                part;
	gboolean             in_structure;    /* a member of its world's structure record */
	gchar               *member;          /* its member name in the structure */
	LrgDestructibleStructure *watched;    /* owned ref: the structure state_handler is on */
	gulong               state_handler;   /* its member-state-changed handler, 0 = none */
	gboolean             material_given;  /* somebody said it */
	gboolean             by_made;         /* its material is what the entity is made of */
	guint                generation;      /* what was said of the parts when that was asked */
	gboolean             join_failed;     /* latched until a property changes */
	LrgWorld3D          *world;           /* weak pointer */
	GPtrArray           *gpu;             /* GrlMesh per chunk of the part */
	GHashTable          *shard_gpu;       /* LrgFractureChunk* -> GrlMesh */
	LrgComponent        *disabled[2];
};

enum
{
	PROP_0,
	PROP_MATERIAL,
	PROP_PATTERN,
	PROP_CHUNK_COUNT,
	PROP_SEED,
	PROP_HIERARCHY_DEPTH,
	PROP_STRUCTURE,
	PROP_STRENGTH_SCALE,
	PROP_FRACTURE_PATH,
	PROP_ANCHORS,
	N_PROPS
};

enum
{
	SIGNAL_MEMBER_STATE_CHANGED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (LrgDestructibleMeshComponent, lrg_destructible_mesh_component, LRG_TYPE_COMPONENT)

static void
unref_nullable (gpointer object)
{
	if (object != NULL)
		g_object_unref (object);
}

/* rigid_matrix:
 * The entity's world matrix without scale, and the scale. */
static void
rigid_matrix (LrgEntity3D *entity,
              gfloat      *rigid,
              gfloat      *scale)
{
	const gfloat *m = lrg_entity3d_peek_world_matrix (entity);
	guint         c;

	memcpy (rigid, m, 16 * sizeof (gfloat));
	for (c = 0; c < 3; c++)
	{
		gfloat len = sqrtf (m[4 * c] * m[4 * c] + m[4 * c + 1] * m[4 * c + 1] + m[4 * c + 2] * m[4 * c + 2]);

		scale[c] = len;
		if (len > 0.0f)
		{
			rigid[4 * c] /= len;
			rigid[4 * c + 1] /= len;
			rigid[4 * c + 2] /= len;
		}
	}
}

/* load_material:
 * A preset name or a .rdmat path. */
static LrgDestructionMaterial *
load_material (const gchar  *name,
               GError      **error)
{
	if (name == NULL)
		name = "concrete";
	if (g_str_has_suffix (name, ".rdmat"))
		return lrg_destruction_material_new_from_file (name, error);
	return lrg_destruction_material_new_preset (name, error);
}

/* A structure record: the LrgDestructibleStructure every entity naming
 * it joins, and its member components (weak: they take themselves out).
 * It stands (its mesh is added to the destruction world) from the first
 * fixed update after the one its first members joined in. */
typedef struct
{
	LrgDestructibleStructure *structure;
	GPtrArray                *members;   /* LrgDestructibleMeshComponent*, not owned */
	gboolean                  standing;
	gboolean                  updated;     /* lrg_destructible_structure_update() ran at least once */
	gdouble                   updated_at;  /* the world's fixed time of the step it last ran in */
} Structure;

static void
structure_free (gpointer data)
{
	Structure *st = data;

	g_clear_object (&st->structure);
	g_ptr_array_unref (st->members);
	g_free (st);
}

/* structures:
 * @world's structure records by name (object data on the world). */
static GHashTable *
structures (LrgWorld3D *world)
{
	GHashTable *t = g_object_get_data (G_OBJECT (world), STRUCTURES_KEY);

	if (t == NULL)
	{
		t = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, structure_free);
		g_object_set_data_full (G_OBJECT (world), STRUCTURES_KEY, t, (GDestroyNotify) g_hash_table_unref);
	}
	return t;
}

/* member_name:
 * The entity's member name: its GUID (levels give every node one), else
 * its name when no member has it yet, else "member-<part>". */
static gchar *
member_name (LrgDestructibleStructure *structure,
             LrgEntity3D              *entity,
             LrgDestructibleMesh      *mesh)
{
	const gchar *guid = lrg_entity3d_get_guid (entity);
	const gchar *name = lrg_entity3d_get_name (entity);

	if (guid != NULL && *guid != '\0')
		return g_strdup (guid);
	if (name != NULL && *name != '\0' && !lrg_destructible_structure_has_member (structure, name))
		return g_strdup (name);
	return g_strdup_printf ("member-%u", lrg_destructible_mesh_get_part_count (mesh));
}

/* on_member_state_changed:
 * The structure reports a member: the component whose member it is tells
 * its own listeners. Every member component of the structure gets the
 * call; all but one return here. */
static void
on_member_state_changed (LrgDestructibleStructure *structure,
                         const gchar              *name,
                         LrgDestructibleState      old_state,
                         LrgDestructibleState      new_state,
                         gpointer                  user_data)
{
	LrgDestructibleMeshComponent *self = LRG_DESTRUCTIBLE_MESH_COMPONENT (user_data);

	if (!self->in_structure || g_strcmp0 (self->member, name) != 0)
		return;
	g_signal_emit (self, signals[SIGNAL_MEMBER_STATE_CHANGED], 0, old_state, new_state);
}

/* build_fracture:
 * The component's fracture, built from the cube when not given. */
static LrgFracture *
build_fracture (LrgDestructibleMeshComponent  *self,
                LrgEntity3D                   *entity,
                LrgDestructionMaterial        *material,
                GError                       **error)
{
	g_autoptr(LrgFracture)    f = NULL;
	LrgMeshRendererComponent *mesh;
	g_autofree gchar         *resolved = NULL;
	gfloat                    rigid[16];
	gfloat                    scale[3];
	gfloat                    size[3];
	gfloat                    half[3];
	gfloat                    grain[3];
	guint                     k;

	if (self->fracture != NULL && lrg_fracture_is_built (self->fracture))
		return g_object_ref (self->fracture);
	if (self->fracture != NULL)
	{
		if (!lrg_fracture_build (self->fracture, error))
			return NULL;
		return g_object_ref (self->fracture);
	}
	mesh = (LrgMeshRendererComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	/* a relative fracture-path is an asset name: found through the mesh
	 * renderer's asset manager (the project's search paths), else
	 * relative to the working directory */
	if (self->fracture_path != NULL && !g_path_is_absolute (self->fracture_path) && mesh != NULL &&
	    lrg_mesh_renderer_component_get_asset_manager (mesh) != NULL)
		resolved = lrg_asset_manager_resolve_path (lrg_mesh_renderer_component_get_asset_manager (mesh),
		                                           self->fracture_path);
	if (resolved == NULL && self->fracture_path != NULL)
		resolved = g_strdup (self->fracture_path);
	if (resolved != NULL && g_file_test (resolved, G_FILE_TEST_EXISTS))
		return lrg_fracture_new_from_file (resolved, error);

	if (mesh == NULL || lrg_mesh_renderer_component_get_mesh_asset (mesh) != NULL ||
	    lrg_mesh_renderer_component_get_mesh_data (mesh) != NULL ||
	    lrg_mesh_renderer_component_get_primitive (mesh) != LRG_PRIMITIVE_CUBE)
	{
		g_set_error_literal (error, LRG_FRACTURE_ERROR, LRG_FRACTURE_ERROR_NO_SOURCE,
		                     "destructible-mesh3d needs a fracture, a fracture-path or a cube mesh renderer");
		return NULL;
	}
	rigid_matrix (entity, rigid, scale);
	lrg_mesh_renderer_component_get_size (mesh, size);
	for (k = 0; k < 3; k++)
		half[k] = 0.5f * size[k] * scale[k];
	f = lrg_fracture_new ();
	{
		gdouble g[3];

		lrg_destruction_material_get_grain_axis (material, g);
		for (k = 0; k < 3; k++)
			grain[k] = (gfloat) g[k];
	}
	lrg_fracture_set_grain_axis (f, grain);
	g_object_set (f, "chunk-count", self->chunk_count, "seed", self->seed, "seed-mode", LRG_FRACTURE_SEED_GRID,
	              "grid-jitter", 0.35f, "pattern",
	              self->has_pattern ? self->pattern : lrg_destruction_material_get_pattern (material),
	              "density", (gfloat) lrg_destruction_material_get_density (material), NULL);
	if (!lrg_fracture_set_box (f, half, error))
		return NULL;
	if (resolved != NULL)
	{
		if (!lrg_fracture_load_or_build (f, resolved, error))
			return NULL;
	}
	else if (!lrg_fracture_build (f, error))
		return NULL;
	if (self->hierarchy_depth > 0 && !lrg_fracture_build_hierarchy (f, self->hierarchy_depth, error))
		return NULL;
	return g_steal_pointer (&f);
}

/* apply_anchors:
 * The anchors value as world boxes round the entity's boxes. The first
 * member with boxes turns the shared mesh's ground anchor off. */
static void
apply_anchors (LrgDestructibleMeshComponent *self,
               const gfloat                 *rigid,
               gboolean                      standing)
{
	g_auto(GStrv) parts = NULL;
	guint         i;

	if (self->anchors == NULL || *self->anchors == '\0')
		return;
	parts = g_strsplit (self->anchors, ";", -1);
	for (i = 0; parts[i] != NULL; i++)
	{
		gdouble v[6];
		gdouble lo[3] = { G_MAXDOUBLE, G_MAXDOUBLE, G_MAXDOUBLE };
		gdouble hi[3] = { -G_MAXDOUBLE, -G_MAXDOUBLE, -G_MAXDOUBLE };
		gchar  *p = parts[i];
		guint   k;
		guint   c;

		for (k = 0; k < 6; k++)
		{
			gchar *end = NULL;

			v[k] = g_ascii_strtod (p, &end);
			if (end == p || !isfinite (v[k]))
				break;
			p = end;
		}
		if (k < 6)
			continue;
		for (c = 0; c < 8; c++)
		{
			gdouble q[3] = { (c & 1) ? v[3] : v[0], (c & 2) ? v[4] : v[1], (c & 4) ? v[5] : v[2] };

			for (k = 0; k < 3; k++)
			{
				gdouble w = rigid[k] * q[0] + rigid[4 + k] * q[1] + rigid[8 + k] * q[2] + rigid[12 + k];

				lo[k] = MIN (lo[k], w);
				hi[k] = MAX (hi[k], w);
			}
		}
		/* a late joiner's boxes anchor its own part only: the standing
		 * structure keeps its ground anchor */
		if (!standing && g_object_get_data (G_OBJECT (self->mesh), "lrg-anchor-boxes") == NULL)
		{
			lrg_destructible_mesh_clear_anchors (self->mesh);
			g_object_set_data (G_OBJECT (self->mesh), "lrg-anchor-boxes", GINT_TO_POINTER (1));
		}
		lrg_destructible_mesh_add_anchor_box (self->mesh, lo, hi);
	}
}

/* press_on:
 * What presses on a static body of a chunk, from the list that the world makes once a
 * step for all who ask: a building of many parts asks for each of them. */
static gdouble
press_on (guint         body,
          const gfloat *down,
          gpointer      user_data)
{
	LrgWorld3D     *world = user_data;
	const LrgPress *press;
	gdouble         sum = 0.0;

	for (press = _lrg_world3d_get_presses (world, body); press != NULL; press = _lrg_world3d_next_press (world, press))
		sum += press->force[0] * down[0] + press->force[1] * down[1] + press->force[2] * down[2];
	return sum;
}

/* weigh:
 * With weight on, the chunks weigh their share of what the entity is made
 * of, wet or dry, and carry what stands on them. */
static void
weigh (LrgDestructibleMeshComponent *self,
       gdouble                       elapsed)
{
	LrgWeightComponent *weight = _lrg_weight_component_of (lrg_component_get_entity (LRG_COMPONENT (self)));
	LrgFracture        *fracture = weight != NULL ? lrg_destructible_mesh_get_part_fracture (self->mesh, self->part) : NULL;
	gdouble             volume = 0.0;
	guint               i;

	if (fracture == NULL)
		return;
	for (i = 0; i < lrg_fracture_get_chunk_count (fracture); i++)
		volume += lrg_fracture_chunk_get_volume (lrg_fracture_get_chunk (fracture, i));
	if (volume > 0.0)
		lrg_destructible_mesh_weigh_private (self->mesh, self->part, _lrg_weight_component_get_matter (weight) / volume, elapsed,
		                                     self->world != NULL ? press_on : NULL, self->world);
}

gboolean
lrg_destructible_mesh_component_join (LrgDestructibleMeshComponent  *self,
                                      GError                       **error)
{
	LrgEntity3D                      *entity;
	LrgWorld3D                       *world;
	LrgDestructionWorld              *dw;
	g_autoptr(LrgDestructionMaterial) material = NULL;
	g_autoptr(LrgFracture)            fracture = NULL;
	gfloat                            rigid[16];
	gfloat                            scale[3];
	GType                             off[2];
	Structure                        *st = NULL;
	guint                             i;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH_COMPONENT (self), FALSE);

	if (self->mesh != NULL)
		return TRUE;
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	if (entity == NULL || world == NULL)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "destructible-mesh3d joins once its entity is in a world");
		return FALSE;
	}
	/* a material given by hand counts, then what the entity is made of */
	if (!self->material_given)
		material = _lrg_made_of_breaks_as (entity);
	self->by_made = material != NULL;
	self->generation = lrg_substance_parts_get_generation ();
	if (material == NULL)
		material = load_material (self->material, error);
	if (material == NULL)
		return FALSE;
	_lrg_made_of_note_entity (G_OBJECT (material), entity);
	if ((fracture = build_fracture (self, entity, material, error)) == NULL)
		return FALSE;
	rigid_matrix (entity, rigid, scale);
	dw = lrg_world3d_get_destruction (world);

	if (self->structure != NULL)
	{
		gboolean fresh = FALSE;

		st = g_hash_table_lookup (structures (world), self->structure);
		if (st == NULL)
		{
			/* the first of the structure */
			st = g_new0 (Structure, 1);
			st->structure = lrg_destructible_structure_new (self->structure);
			st->members = g_ptr_array_new ();
			g_hash_table_insert (structures (world), g_strdup (self->structure), st);
			fresh = TRUE;
		}
		self->mesh = g_object_ref (lrg_destructible_structure_get_mesh (st->structure));
		g_free (self->member);
		self->member = member_name (st->structure, entity, self->mesh);
		/* refusals that change nothing first: a name in use */
		if (lrg_destructible_structure_has_member (st->structure, self->member))
		{
			g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE,
			             "Structure '%s' already has a member '%s'", self->structure, self->member);
			g_clear_pointer (&self->member, g_free);
			g_clear_object (&self->mesh);
			return FALSE;
		}
		/* a standing mesh anchors a new part as it takes it: its boxes go
		 * in first (they only anchor parts added from now on) */
		if (st->standing)
			apply_anchors (self, rigid, TRUE);
		if (!lrg_destructible_structure_add_member (st->structure, self->member, fracture, material, rigid, error))
		{
			g_clear_pointer (&self->member, g_free);
			g_clear_object (&self->mesh);
			if (fresh)
				g_hash_table_remove (structures (world), self->structure);
			return FALSE;
		}
		/* before it stands: anchors and strength as for any part (the
		 * structure keeps the strength it stood with) */
		if (!st->standing)
		{
			apply_anchors (self, rigid, FALSE);
			g_object_set (self->mesh, "strength-scale", self->strength_scale, NULL);
		}
		self->part = lrg_destructible_structure_get_member_part (st->structure, self->member);
		g_ptr_array_add (st->members, self);
		self->in_structure = TRUE;
		/* its member's state changes, passed on by the component; the
		 * reference keeps the structure for the disconnect in release() */
		self->watched = g_object_ref (st->structure);
		self->state_handler = g_signal_connect (self->watched, "member-state-changed",
		                                        G_CALLBACK (on_member_state_changed), self);
	}
	else
	{
		const gchar *guid = lrg_entity3d_get_guid (entity);

		self->mesh = lrg_destructible_mesh_new (guid != NULL ? guid : "entity");
		self->part = lrg_destructible_mesh_add_part (self->mesh, fracture, material, rigid, error);
		if (self->part == LRG_STRESS_SOLVER_NONE)
		{
			g_clear_object (&self->mesh);
			return FALSE;
		}
		g_object_set (self->mesh, "strength-scale", self->strength_scale, NULL);
		apply_anchors (self, rigid, FALSE);
		if (!lrg_destruction_world_add (dw, LRG_DESTRUCTIBLE (self->mesh), error))
		{
			g_clear_object (&self->mesh);
			return FALSE;
		}
	}

	weigh (self, 0.0);
	/* the chunks draw and collide instead */
	off[0] = LRG_TYPE_MESH_RENDERER_COMPONENT;
	off[1] = LRG_TYPE_RIGID_BODY_COMPONENT;
	for (i = 0; i < 2; i++)
	{
		LrgComponent *c = lrg_entity3d_get_component (entity, off[i]);

		if (c != NULL && lrg_component_get_enabled (c))
		{
			lrg_component_set_enabled (c, FALSE);
			self->disabled[i] = c;
		}
	}
	self->world = world;
	g_object_add_weak_pointer (G_OBJECT (world), (gpointer *) &self->world);
	return TRUE;
}

/* release:
 * Gives up the destructible: the entity's own renderer and body come
 * back, and the next fixed update joins again. */
static void
release (LrgDestructibleMeshComponent *self)
{
	guint i;

	if (self->watched != NULL && self->state_handler != 0)
		g_signal_handler_disconnect (self->watched, self->state_handler);
	self->state_handler = 0;
	g_clear_object (&self->watched);
	g_clear_object (&self->mesh);
	self->part = LRG_STRESS_SOLVER_NONE;
	self->in_structure = FALSE;
	g_clear_pointer (&self->member, g_free);
	g_ptr_array_set_size (self->gpu, 0);
	g_hash_table_remove_all (self->shard_gpu);
	for (i = 0; i < 2; i++)
	{
		if (self->disabled[i] != NULL)
			lrg_component_set_enabled (self->disabled[i], TRUE);
		self->disabled[i] = NULL;
	}
	if (self->world != NULL)
		g_object_remove_weak_pointer (G_OBJECT (self->world), (gpointer *) &self->world);
	self->world = NULL;
}

static void leave (LrgDestructibleMeshComponent *self,
                   LrgWorld3D                   *world);

static void
lrg_destructible_mesh_component_fixed_update (LrgComponent *component,
                                              gfloat        delta)
{
	LrgDestructibleMeshComponent *self = LRG_DESTRUCTIBLE_MESH_COMPONENT (component);
	g_autoptr(GError)             error = NULL;

	if (self->mesh == NULL)
	{
		/* a failure stays failed until a property changes (no file read
		 * and fracture build every tick) */
		if (!self->join_failed && !lrg_destructible_mesh_component_join (self, &error))
		{
			self->join_failed = TRUE;
			g_debug ("destructible-mesh3d: %s", error->message);
		}
		return;
	}
	if (!self->material_given && self->generation != lrg_substance_parts_get_generation ())
	{
		LrgEntity3D         *entity = lrg_component_get_entity (component);
		g_autoptr(LrgMadeOf) made = lrg_made_of_find_for (entity, "breaking");

		/* switched while nothing has happened to it: begin anew.  Members of a structure
		 * stand as they stood when it was built. */
		self->generation = lrg_substance_parts_get_generation ();
		if ((made != NULL) != self->by_made && !self->in_structure &&
		    lrg_destructible_get_state (LRG_DESTRUCTIBLE (self->mesh)) == LRG_DESTRUCTIBLE_STATE_INTACT)
		{
			leave (self, self->world);
			return;
		}
	}
	weigh (self, delta);
	if (self->in_structure && self->world != NULL)
	{
		Structure *st = g_hash_table_lookup (structures (self->world), self->structure);

		/* the first member to run after the joining tick: it stands now */
		if (st != NULL && lrg_destructible_structure_get_mesh (st->structure) == self->mesh && !st->standing)
		{
			st->standing = TRUE;
			if (!lrg_destruction_world_add (lrg_world3d_get_destruction (self->world), LRG_DESTRUCTIBLE (self->mesh),
			                                &error))
				g_debug ("destructible-mesh3d: %s", error->message);
		}
		/* member states, once per structure per fixed step: the first
		 * member to run in the step asks (the world's fixed time is the
		 * step's stamp; it moves after every step's physics). The
		 * world's destruction step of the previous fixed step is over
		 * and this step's has not begun, so no damage is being applied.
		 * Handlers may despawn members, this one included, and free the
		 * record: nothing of @st or @self is read after the call. */
		if (st != NULL && lrg_destructible_structure_get_mesh (st->structure) == self->mesh && st->standing)
		{
			gdouble now = lrg_world3d_get_fixed_time (self->world);

			if (!st->updated || st->updated_at != now)
			{
				g_autoptr(LrgDestructibleStructure) structure = g_object_ref (st->structure);

				st->updated = TRUE;
				st->updated_at = now;
				lrg_destructible_structure_update (structure);
			}
		}
	}
}

static void
lrg_destructible_mesh_component_collect_render (LrgComponent  *component,
                                                LrgRenderList *list)
{
	LrgDestructibleMeshComponent *self = LRG_DESTRUCTIBLE_MESH_COMPONENT (component);
	LrgEntity3D                  *entity = lrg_component_get_entity (component);
	LrgMeshRendererComponent     *source;
	guint                         i;

	if (self->mesh == NULL || entity == NULL)
		return;
	source = (LrgMeshRendererComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	for (i = 0; i < lrg_destructible_mesh_get_chunk_count (self->mesh); i++)
	{
		guint                   part = 0;
		const LrgFractureChunk *chunk = lrg_destructible_mesh_get_chunk (self->mesh, i, &part);
		LrgRenderItem           item;
		LrgBoundingBox3D        box;
		gfloat                  lo[3];
		gfloat                  hi[3];
		gfloat                  com[3];
		guint                   local;
		guint                   k;

		if (part != self->part || chunk == NULL)
			continue;
		lrg_render_item_init_for_entity (&item, entity, component);
		if (!lrg_destructible_mesh_get_chunk_matrix (self->mesh, i, item.world_matrix))
			continue;
		local = lrg_fracture_chunk_get_index (chunk);
		while (self->gpu->len <= local)
			g_ptr_array_add (self->gpu, NULL);
		if (g_ptr_array_index (self->gpu, local) == NULL && IsWindowReady ())
			g_ptr_array_index (self->gpu, local) = lrg_fracture_chunk_create_mesh (chunk, TRUE, NULL);
		if (g_ptr_array_index (self->gpu, local) == NULL)
			continue;
		item.kind = LRG_RENDER_ITEM_MESH;
		item.mesh = g_ptr_array_index (self->gpu, local);
		item.color[0] = item.color[1] = item.color[2] = item.color[3] = 1.0f;
		if (source != NULL)
		{
			lrg_mesh_renderer_component_get_color (source, item.color);
			item.material = lrg_mesh_renderer_component_get_effective_material (source);
			item.flags = (LrgRenderItemFlags) lrg_mesh_renderer_component_get_flags (source);
		}
		else
			item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_CAST_SHADOW | LRG_RENDER_ITEM_FLAG_RECEIVE_SHADOW);
		item.sort_key = ((guint64) item.kind << 56) | (guint64) i;
		lrg_fracture_chunk_get_bounds (chunk, lo, hi);
		lrg_fracture_chunk_get_center_of_mass (chunk, com);
		for (k = 0; k < 3; k++)
		{
			lo[k] -= com[k];
			hi[k] -= com[k];
		}
		box.min.x = lo[0]; box.min.y = lo[1]; box.min.z = lo[2];
		box.max.x = hi[0]; box.max.y = hi[1]; box.max.z = hi[2];
		lrg_render_item_set_local_bounds (&item, &box);
		if (lrg_render_list_accepts (list, &item))
			lrg_render_list_add (list, &item);
	}

	/* the shards of this part's chunks */
	for (i = 0; i < lrg_destructible_mesh_get_shard_count (self->mesh); i++)
	{
		guint                   part = 0;
		LrgRenderItem           item;
		LrgBoundingBox3D        box;
		gfloat                  lo[3];
		gfloat                  hi[3];
		gfloat                  com[3];
		GrlMesh                *gpu;
		const LrgFractureChunk *shard;
		guint                   k;

		lrg_render_item_init_for_entity (&item, entity, component);
		shard = lrg_destructible_mesh_get_shard (self->mesh, i, &part, item.world_matrix);
		if (shard == NULL || part != self->part)
			continue;
		gpu = g_hash_table_lookup (self->shard_gpu, shard);
		if (gpu == NULL && IsWindowReady ())
		{
			gpu = lrg_fracture_chunk_create_mesh (shard, TRUE, NULL);
			g_hash_table_insert (self->shard_gpu, (gpointer) shard, gpu);
		}
		if (gpu == NULL)
			continue;
		item.kind = LRG_RENDER_ITEM_MESH;
		item.mesh = gpu;
		item.color[0] = item.color[1] = item.color[2] = item.color[3] = 1.0f;
		if (source != NULL)
		{
			lrg_mesh_renderer_component_get_color (source, item.color);
			item.material = lrg_mesh_renderer_component_get_effective_material (source);
			item.flags = (LrgRenderItemFlags) lrg_mesh_renderer_component_get_flags (source);
		}
		item.sort_key = ((guint64) item.kind << 56) | (guint64) (lrg_destructible_mesh_get_chunk_count (self->mesh) + i);
		lrg_fracture_chunk_get_bounds (shard, lo, hi);
		lrg_fracture_chunk_get_center_of_mass (shard, com);
		for (k = 0; k < 3; k++)
		{
			lo[k] -= com[k];
			hi[k] -= com[k];
		}
		box.min.x = lo[0]; box.min.y = lo[1]; box.min.z = lo[2];
		box.max.x = hi[0]; box.max.y = hi[1]; box.max.z = hi[2];
		lrg_render_item_set_local_bounds (&item, &box);
		if (lrg_render_list_accepts (list, &item))
			lrg_render_list_add (list, &item);
	}
}

/* leave:
 * Takes the component's destructible out of the world. A structure
 * member leaves the structure in place (its part is removed; the other
 * members stand on); the last one out takes the structure out of the
 * world and drops the record. */
static void
leave (LrgDestructibleMeshComponent *self,
       LrgWorld3D                   *world)
{
	gboolean take_out = self->mesh != NULL;

	if (self->in_structure && world != NULL)
	{
		GHashTable *table = structures (world);
		Structure  *st = g_hash_table_lookup (table, self->structure);

		if (st != NULL && lrg_destructible_structure_get_mesh (st->structure) == self->mesh)
		{
			/* decide before removing the member: its signals may run
			 * handlers that make other members leave (and free @st) */
			g_ptr_array_remove (st->members, self);
			take_out = st->members->len == 0;
			lrg_destructible_structure_remove_member (st->structure, self->member);
		}
	}
	if (take_out && world != NULL && lrg_world3d_has_destruction (world))
	{
		LrgDestructionWorld *dw = lrg_world3d_get_destruction (world);

		if (lrg_destruction_world_lookup (dw, lrg_destructible_get_destructible_id (LRG_DESTRUCTIBLE (self->mesh))) ==
		    LRG_DESTRUCTIBLE (self->mesh))
			lrg_destruction_world_remove (dw, LRG_DESTRUCTIBLE (self->mesh));
	}
	if (take_out && self->in_structure && world != NULL)
	{
		Structure *st = g_hash_table_lookup (structures (world), self->structure);

		if (st != NULL && lrg_destructible_structure_get_mesh (st->structure) == self->mesh)
			g_hash_table_remove (structures (world), self->structure);
	}
	release (self);
}

static void
lrg_destructible_mesh_component_world_exited (LrgComponent *component,
                                              LrgWorld3D   *world)
{
	leave (LRG_DESTRUCTIBLE_MESH_COMPONENT (component), world);
}

static void
lrg_destructible_mesh_component_finalize (GObject *object)
{
	LrgDestructibleMeshComponent *self = LRG_DESTRUCTIBLE_MESH_COMPONENT (object);

	if (self->mesh != NULL)
		leave (self, self->world);
	g_clear_pointer (&self->shard_gpu, g_hash_table_unref);
	g_clear_object (&self->fracture);
	g_clear_pointer (&self->gpu, g_ptr_array_unref);
	g_free (self->fracture_path);
	g_free (self->anchors);
	g_free (self->material);
	g_free (self->structure);
	g_free (self->member);
	G_OBJECT_CLASS (lrg_destructible_mesh_component_parent_class)->finalize (object);
}

static void
lrg_destructible_mesh_component_get_property (GObject    *object,
                                              guint       prop_id,
                                              GValue     *value,
                                              GParamSpec *pspec)
{
	LrgDestructibleMeshComponent *self = LRG_DESTRUCTIBLE_MESH_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MATERIAL:
		g_value_set_string (value, self->material);
		break;
	case PROP_PATTERN:
		g_value_set_enum (value, self->pattern);
		break;
	case PROP_CHUNK_COUNT:
		g_value_set_uint (value, self->chunk_count);
		break;
	case PROP_SEED:
		g_value_set_uint (value, self->seed);
		break;
	case PROP_HIERARCHY_DEPTH:
		g_value_set_uint (value, self->hierarchy_depth);
		break;
	case PROP_STRUCTURE:
		g_value_set_string (value, self->structure);
		break;
	case PROP_STRENGTH_SCALE:
		g_value_set_double (value, self->strength_scale);
		break;
	case PROP_FRACTURE_PATH:
		g_value_set_string (value, self->fracture_path);
		break;
	case PROP_ANCHORS:
		g_value_set_string (value, self->anchors);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destructible_mesh_component_set_property (GObject      *object,
                                              guint         prop_id,
                                              const GValue *value,
                                              GParamSpec   *pspec)
{
	LrgDestructibleMeshComponent *self = LRG_DESTRUCTIBLE_MESH_COMPONENT (object);

	self->join_failed = FALSE;
	switch (prop_id)
	{
	case PROP_MATERIAL:
		g_free (self->material);
		self->material = g_value_dup_string (value);
		self->material_given = self->material != NULL && *self->material != '\0';
		break;
	case PROP_PATTERN:
		self->pattern = (LrgFracturePattern) g_value_get_enum (value);
		self->has_pattern = TRUE;
		break;
	case PROP_CHUNK_COUNT:
		self->chunk_count = g_value_get_uint (value);
		break;
	case PROP_SEED:
		self->seed = g_value_get_uint (value);
		break;
	case PROP_HIERARCHY_DEPTH:
		self->hierarchy_depth = g_value_get_uint (value);
		break;
	case PROP_STRUCTURE:
		g_free (self->structure);
		self->structure = g_value_dup_string (value);
		if (self->structure != NULL && *self->structure == '\0')
			g_clear_pointer (&self->structure, g_free);
		break;
	case PROP_STRENGTH_SCALE:
		self->strength_scale = g_value_get_double (value);
		if (self->mesh != NULL)
			g_object_set (self->mesh, "strength-scale", self->strength_scale, NULL);
		break;
	case PROP_FRACTURE_PATH:
		g_free (self->fracture_path);
		self->fracture_path = g_value_dup_string (value);
		break;
	case PROP_ANCHORS:
		g_free (self->anchors);
		self->anchors = g_value_dup_string (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destructible_mesh_component_class_init (LrgDestructibleMeshComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	GParamFlags        rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->finalize = lrg_destructible_mesh_component_finalize;
	object_class->get_property = lrg_destructible_mesh_component_get_property;
	object_class->set_property = lrg_destructible_mesh_component_set_property;
	component_class->fixed_update = lrg_destructible_mesh_component_fixed_update;
	component_class->collect_render = lrg_destructible_mesh_component_collect_render;
	component_class->world_exited = lrg_destructible_mesh_component_world_exited;

	/**
	 * LrgDestructibleMeshComponent:material:
	 *
	 * A destruction material preset name ("concrete", "brick", "wood",
	 * ...) or a .rdmat path.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "Destruction material", "concrete", rw);
	/**
	 * LrgDestructibleMeshComponent:pattern:
	 *
	 * The breaking pattern (default: the material's).
	 *
	 * Since: 0.16
	 */
	properties[PROP_PATTERN] = g_param_spec_enum ("pattern", NULL, "Breaking pattern", LRG_TYPE_FRACTURE_PATTERN,
	                                              LRG_FRACTURE_PATTERN_VORONOI, rw);
	/**
	 * LrgDestructibleMeshComponent:chunk-count:
	 *
	 * Seeds of the derived fracture.
	 *
	 * Since: 0.16
	 */
	properties[PROP_CHUNK_COUNT] = g_param_spec_uint ("chunk-count", NULL, "Chunks", 1, LRG_FRACTURE_MAX_CHUNKS, 16, rw);
	/**
	 * LrgDestructibleMeshComponent:seed:
	 *
	 * Seed of the derived fracture.
	 *
	 * Since: 0.16
	 */
	properties[PROP_SEED] = g_param_spec_uint ("seed", NULL, "Seed", 0, G_MAXUINT, 1, rw);
	/**
	 * LrgDestructibleMeshComponent:hierarchy-depth:
	 *
	 * Child fracture levels (0..4): how often a falling chunk can shatter
	 * again.
	 *
	 * Since: 0.16
	 */
	properties[PROP_HIERARCHY_DEPTH] = g_param_spec_uint ("hierarchy-depth", NULL, "Child levels", 0, 4, 0, rw);
	/**
	 * LrgDestructibleMeshComponent:structure:
	 *
	 * Entities with the same structure name are members of one
	 * #LrgDestructibleStructure: one destructible with one stress graph.
	 * The members that join in the same tick stand together from the
	 * next fixed update; since 0.16.4 an entity joining later bonds into
	 * the standing structure (its anchors apply to its own part; the
	 * structure keeps the strength scale it stood with), and a member
	 * leaving the world takes only its own part out.
	 *
	 * Since: 0.16
	 */
	properties[PROP_STRUCTURE] = g_param_spec_string ("structure", NULL, "Structure", NULL, rw);
	/**
	 * LrgDestructibleMeshComponent:strength-scale:
	 *
	 * The destructible's #LrgDestructibleMesh:strength-scale.
	 *
	 * Since: 0.16
	 */
	properties[PROP_STRENGTH_SCALE] = g_param_spec_double ("strength-scale", NULL, "Strength scale", 1.0e-9, 1.0e9,
	                                                       1.0, rw);
	/**
	 * LrgDestructibleMeshComponent:fracture-path:
	 *
	 * A .rfracture cache: loaded when it exists, written by the first
	 * derived build (lrg_fracture_load_or_build()).
	 *
	 * Since: 0.16
	 */
	properties[PROP_FRACTURE_PATH] = g_param_spec_string ("fracture-path", NULL, "Fracture cache", NULL, rw);
	/**
	 * LrgDestructibleMeshComponent:anchors:
	 *
	 * Anchor boxes in metres in the entity's frame without its scale
	 * (its position and rotation only):
	 * "x0 y0 z0 x1 y1 z1" separated by ";". Chunks overlapping a box hold
	 * what rests on them (a wall built into a cliff). Without boxes the
	 * destructible is held at its lowest point; with any, only by the
	 * boxes (of every member of its structure). The editor's Destruction
	 * panel paints them.
	 *
	 * Since: 0.16
	 */
	properties[PROP_ANCHORS] = g_param_spec_string ("anchors", NULL, "Anchor boxes", NULL, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgDestructibleMeshComponent::member-state-changed:
	 * @self: the component
	 * @old_state: the state last reported for this entity's member
	 * @new_state: its state now
	 *
	 * This entity's member of its #LrgDestructibleStructure changed state
	 * (#LrgDestructibleStructure::member-state-changed for the member
	 * lrg_destructible_mesh_component_get_member_name() names): intact,
	 * damaged, broken (some of its chunks are down) or destroyed (none
	 * stands), and back when it is restored. Only components with a
	 * #LrgDestructibleMeshComponent:structure emit it; a component with
	 * a destructible of its own watches that destructible's
	 * #LrgDestructible::state-changed.
	 *
	 * The world asks each standing structure once per fixed step, in the
	 * component phase: a change made by one fixed step's damage is
	 * reported at the start of the next fixed step, never while damage is
	 * applied or the destruction or dynamics world steps. Structures are
	 * served in the order the entity tree reaches their first active
	 * member, members in the order they joined. A handler may despawn
	 * entities, damage or restore members. A structure none of whose
	 * member entities is active is not asked until one is.
	 *
	 * Since: 0.18
	 */
	signals[SIGNAL_MEMBER_STATE_CHANGED] =
		g_signal_new ("member-state-changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 2, LRG_TYPE_DESTRUCTIBLE_STATE, LRG_TYPE_DESTRUCTIBLE_STATE);
}

static void
lrg_destructible_mesh_component_init (LrgDestructibleMeshComponent *self)
{
	self->material = g_strdup ("concrete");
	self->chunk_count = 16;
	self->seed = 1;
	self->strength_scale = 1.0;
	self->part = LRG_STRESS_SOLVER_NONE;
	self->gpu = g_ptr_array_new_with_free_func (unref_nullable);
	self->shard_gpu = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, unref_nullable);
}

LrgDestructibleMeshComponent *
lrg_destructible_mesh_component_new (void)
{
	return g_object_new (LRG_TYPE_DESTRUCTIBLE_MESH_COMPONENT, NULL);
}

void
lrg_destructible_mesh_component_set_fracture (LrgDestructibleMeshComponent *self,
                                              LrgFracture                  *fracture)
{
	g_return_if_fail (LRG_IS_DESTRUCTIBLE_MESH_COMPONENT (self));
	g_set_object (&self->fracture, fracture);
	self->join_failed = FALSE;
}

LrgDestructibleMesh *
lrg_destructible_mesh_component_get_destructible (LrgDestructibleMeshComponent *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH_COMPONENT (self), NULL);
	return self->mesh;
}

guint
lrg_destructible_mesh_component_get_part (LrgDestructibleMeshComponent *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH_COMPONENT (self), LRG_STRESS_SOLVER_NONE);
	return self->part;
}

LrgDestructibleStructure *
lrg_destructible_mesh_component_get_destructible_structure (LrgDestructibleMeshComponent *self)
{
	Structure *st;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH_COMPONENT (self), NULL);

	if (!self->in_structure || self->world == NULL)
		return NULL;
	st = g_hash_table_lookup (structures (self->world), self->structure);
	if (st == NULL || lrg_destructible_structure_get_mesh (st->structure) != self->mesh)
		return NULL;
	return st->structure;
}

const gchar *
lrg_destructible_mesh_component_get_member_name (LrgDestructibleMeshComponent *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH_COMPONENT (self), NULL);
	return self->in_structure ? self->member : NULL;
}
