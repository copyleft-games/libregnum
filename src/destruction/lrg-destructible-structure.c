/* lrg-destructible-structure.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructibleStructure: named members over the parts of one
 * LrgDestructibleMesh.
 *
 * Part indices never move (a removed part keeps its index in the mesh),
 * so the bookkeeping is two tables:
 *
 *   names    part index -> member name (NULL once the member left)
 *   by_name  member name -> part index + 1 (current members only)
 *
 * Every change to the graph itself is the mesh's (add_part grows a
 * standing mesh, remove_part drops one in place, restore_part repairs
 * one in place); the structure only names them and reports per member.
 *
 * Per member figures (0.17): how much of a member stands and its state
 * are kept in a third table, info (one record per part). A record is
 * computed from the member's chunks and then reused for as long as the
 * mesh reports the same revision for the part
 * (lrg_destructible_mesh_get_part_revision()), so asking costs one
 * comparison for a member nothing happened to and one pass over that
 * member's chunks otherwise. lrg_destructible_structure_update() walks
 * the members once per step and emits member-state-changed for those
 * whose state is not the one last reported.
 */

#include "config.h"

#include <string.h>

#include "lrg-destructible-structure.h"
#include "lrg-stress-solver.h"

struct _LrgDestructibleStructure
{
	GObject              parent_instance;

	gchar               *id;
	LrgDestructibleMesh *mesh;
	GPtrArray           *names;     /* gchar* per part, NULL when removed */
	GHashTable          *by_name;   /* name -> GUINT_TO_POINTER (part + 1) */
	GArray              *info;      /* MemberInfo per part */
};

/* What is known of one member's chunks. */
typedef struct
{
	gboolean             valid;      /* computed at @revision */
	guint                revision;   /* the part's revision it was computed at */
	gdouble              integrity;  /* standing, undamaged share, 0 .. 1 */
	LrgDestructibleState state;      /* from the chunks */
	LrgDestructibleState reported;   /* what member-state-changed last said */
} MemberInfo;

/* One pending member-state-changed emission. */
typedef struct
{
	gchar               *name;
	guint                part;
	LrgDestructibleState old_state;
	LrgDestructibleState new_state;
} MemberChange;

enum
{
	PROP_0,
	PROP_ID,
	PROP_MESH,
	PROP_MEMBER_COUNT,
	N_PROPS
};

enum
{
	SIGNAL_MEMBER_ADDED,
	SIGNAL_MEMBER_REMOVED,
	SIGNAL_MEMBER_STATE_CHANGED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (LrgDestructibleStructure, lrg_destructible_structure, G_TYPE_OBJECT)

static void
lrg_destructible_structure_finalize (GObject *object)
{
	LrgDestructibleStructure *self = LRG_DESTRUCTIBLE_STRUCTURE (object);

	g_clear_object (&self->mesh);
	g_clear_pointer (&self->names, g_ptr_array_unref);
	g_clear_pointer (&self->by_name, g_hash_table_unref);
	g_clear_pointer (&self->info, g_array_unref);
	g_free (self->id);
	G_OBJECT_CLASS (lrg_destructible_structure_parent_class)->finalize (object);
}

static void
lrg_destructible_structure_constructed (GObject *object)
{
	LrgDestructibleStructure *self = LRG_DESTRUCTIBLE_STRUCTURE (object);

	G_OBJECT_CLASS (lrg_destructible_structure_parent_class)->constructed (object);
	/* the mesh carries the structure's id: the destruction world, the
	 * debris manager and saved states know it by that */
	if (self->id == NULL)
		self->id = g_strdup ("structure");
	self->mesh = lrg_destructible_mesh_new (self->id);
}

static void
lrg_destructible_structure_get_property (GObject    *object,
                                         guint       prop_id,
                                         GValue     *value,
                                         GParamSpec *pspec)
{
	LrgDestructibleStructure *self = LRG_DESTRUCTIBLE_STRUCTURE (object);

	switch (prop_id)
	{
	case PROP_ID:
		g_value_set_string (value, self->id);
		break;
	case PROP_MESH:
		g_value_set_object (value, self->mesh);
		break;
	case PROP_MEMBER_COUNT:
		g_value_set_uint (value, g_hash_table_size (self->by_name));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_destructible_structure_set_property (GObject      *object,
                                         guint         prop_id,
                                         const GValue *value,
                                         GParamSpec   *pspec)
{
	LrgDestructibleStructure *self = LRG_DESTRUCTIBLE_STRUCTURE (object);

	switch (prop_id)
	{
	case PROP_ID:
		g_free (self->id);
		self->id = g_value_dup_string (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_destructible_structure_class_init (LrgDestructibleStructureClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->constructed = lrg_destructible_structure_constructed;
	object_class->finalize = lrg_destructible_structure_finalize;
	object_class->get_property = lrg_destructible_structure_get_property;
	object_class->set_property = lrg_destructible_structure_set_property;

	/**
	 * LrgDestructibleStructure:id:
	 *
	 * The structure's id, which is its mesh's destructible id.
	 *
	 * Since: 0.16.4
	 */
	properties[PROP_ID] = g_param_spec_string ("id", NULL, "Id", NULL,
	                                           G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructibleStructure:mesh:
	 *
	 * The #LrgDestructibleMesh that carries every member.
	 *
	 * Since: 0.16.4
	 */
	properties[PROP_MESH] = g_param_spec_object ("mesh", NULL, "Mesh", LRG_TYPE_DESTRUCTIBLE_MESH,
	                                             G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgDestructibleStructure:member-count:
	 *
	 * The current members.
	 *
	 * Since: 0.16.4
	 */
	properties[PROP_MEMBER_COUNT] = g_param_spec_uint ("member-count", NULL, "Member count", 0, G_MAXUINT, 0,
	                                                   G_PARAM_READABLE | G_PARAM_STATIC_STRINGS |
	                                                   G_PARAM_EXPLICIT_NOTIFY);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgDestructibleStructure::member-added:
	 * @self: the structure
	 * @name: the member's name
	 * @part: its part index in the mesh
	 *
	 * A member joined (lrg_destructible_structure_add_member()).
	 *
	 * Since: 0.16.4
	 */
	signals[SIGNAL_MEMBER_ADDED] = g_signal_new ("member-added", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0,
	                                             NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_UINT);

	/**
	 * LrgDestructibleStructure::member-removed:
	 * @self: the structure
	 * @name: the member's name
	 * @part: its part index in the mesh (removed now)
	 *
	 * A member left (lrg_destructible_structure_remove_member()).
	 *
	 * Since: 0.16.4
	 */
	signals[SIGNAL_MEMBER_REMOVED] = g_signal_new ("member-removed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0,
	                                               NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_UINT);

	/**
	 * LrgDestructibleStructure::member-state-changed:
	 * @self: the structure
	 * @name: the member's name
	 * @old_state: the state last reported for the member
	 * @new_state: its state now
	 *
	 * A member's state (lrg_destructible_structure_get_member_state())
	 * is no longer the one last reported. Emitted only by
	 * lrg_destructible_structure_update(), which the owner calls once
	 * per fixed step after lrg_destruction_world_step(): never while
	 * damage is being applied, a step is running or a dynamics callback
	 * is on the stack. All changes of one update are found first and
	 * emitted afterwards, in the order the members joined, so a handler
	 * may add, remove, damage or restore members (a member that left in
	 * an earlier handler is skipped). A member starts
	 * %LRG_DESTRUCTIBLE_STATE_INTACT; states passed through between two
	 * updates are not reported.
	 *
	 * Since: 0.18
	 */
	signals[SIGNAL_MEMBER_STATE_CHANGED] =
		g_signal_new ("member-state-changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 3, G_TYPE_STRING, LRG_TYPE_DESTRUCTIBLE_STATE, LRG_TYPE_DESTRUCTIBLE_STATE);
}

static void
lrg_destructible_structure_init (LrgDestructibleStructure *self)
{
	self->names = g_ptr_array_new_with_free_func (g_free);
	self->by_name = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	self->info = g_array_new (FALSE, TRUE, sizeof (MemberInfo));
}

/* member_info:
 * The record of part @part, current: computed again from the member's
 * chunks when the mesh's revision of the part moved (or it never was),
 * otherwise as it is. Before the structure stands there are no chunks:
 * the member is whole. */
static MemberInfo *
member_info (LrgDestructibleStructure *self,
             guint                     part)
{
	MemberInfo *info;
	guint       revision;
	guint       first = 0;
	guint       count = 0;
	guint       standing = 0;
	gboolean    damaged = FALSE;
	gdouble     have = 0.0;
	gdouble     whole = 0.0;
	guint       i;

	if (self->info->len <= part)
		g_array_set_size (self->info, part + 1);
	info = &g_array_index (self->info, MemberInfo, part);

	if (!lrg_destructible_mesh_get_part_chunks (self->mesh, part, &first, &count) || count == 0)
	{
		info->valid = FALSE;
		info->integrity = 1.0;
		info->state = LRG_DESTRUCTIBLE_STATE_INTACT;
		return info;
	}
	revision = lrg_destructible_mesh_get_part_revision (self->mesh, part);
	if (info->valid && info->revision == revision)
		return info;

	/* the health of the chunks that stand over the health of all of
	 * them when whole. A chunk's full health is toughness x volume, so
	 * the sums weigh chunks by volume. */
	for (i = first; i < first + count; i++)
	{
		gdouble full = 0.0;
		gdouble health = lrg_destructible_mesh_get_chunk_health (self->mesh, i, &full);

		whole += full;
		if (lrg_destructible_mesh_get_chunk_state (self->mesh, i) != LRG_DESTRUCTION_CHUNK_ATTACHED)
			continue;
		standing++;
		have += CLAMP (health, 0.0, full);
		damaged = damaged || health < full;
	}
	info->valid = TRUE;
	info->revision = revision;
	if (whole > 0.0)
		info->integrity = CLAMP (have / whole, 0.0, 1.0);
	else
		info->integrity = (gdouble) standing / (gdouble) count;
	/* the mesh's own rule (compute_state ()), for one part */
	if (standing == 0)
		info->state = LRG_DESTRUCTIBLE_STATE_DESTROYED;
	else if (standing < count)
		info->state = LRG_DESTRUCTIBLE_STATE_BROKEN;
	else
		info->state = damaged ? LRG_DESTRUCTIBLE_STATE_DAMAGED : LRG_DESTRUCTIBLE_STATE_INTACT;
	return info;
}

static void
member_change_clear (MemberChange *change)
{
	g_free (change->name);
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgDestructibleStructure *
lrg_destructible_structure_new (const gchar *id)
{
	g_return_val_if_fail (id != NULL, NULL);
	return g_object_new (LRG_TYPE_DESTRUCTIBLE_STRUCTURE, "id", id, NULL);
}

const gchar *
lrg_destructible_structure_get_id (LrgDestructibleStructure *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), NULL);
	return self->id;
}

LrgDestructibleMesh *
lrg_destructible_structure_get_mesh (LrgDestructibleStructure *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), NULL);
	return self->mesh;
}

gboolean
lrg_destructible_structure_is_standing (LrgDestructibleStructure *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), FALSE);
	return lrg_destructible_mesh_is_prepared (self->mesh);
}

gboolean
lrg_destructible_structure_add_member (LrgDestructibleStructure  *self,
                                       const gchar               *name,
                                       LrgFracture               *fracture,
                                       LrgDestructionMaterial    *material,
                                       const gfloat              *matrix,
                                       GError                   **error)
{
	guint part;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), FALSE);
	g_return_val_if_fail (LRG_IS_FRACTURE (fracture), FALSE);
	g_return_val_if_fail (LRG_IS_DESTRUCTION_MATERIAL (material), FALSE);

	/* the name first: nothing changes when it is refused */
	if (name == NULL || *name == '\0' || !g_utf8_validate (name, -1, NULL))
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "A structure member needs a non-empty UTF-8 name");
		return FALSE;
	}
	if (g_hash_table_contains (self->by_name, name))
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE,
		             "Structure '%s' already has a member '%s'", self->id, name);
		return FALSE;
	}

	/* the mesh takes the part (and grows when it stands) */
	part = lrg_destructible_mesh_add_part (self->mesh, fracture, material, matrix, error);
	if (part == LRG_STRESS_SOLVER_NONE)
		return FALSE;
	while (self->names->len <= part)
		g_ptr_array_add (self->names, NULL);
	g_free (g_ptr_array_index (self->names, part));
	g_ptr_array_index (self->names, part) = g_strdup (name);
	g_hash_table_insert (self->by_name, g_strdup (name), GUINT_TO_POINTER (part + 1));
	/* a new member is whole, and that is what was last "reported" */
	if (self->info->len <= part)
		g_array_set_size (self->info, part + 1);
	memset (&g_array_index (self->info, MemberInfo, part), 0, sizeof (MemberInfo));
	g_array_index (self->info, MemberInfo, part).integrity = 1.0;

	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_MEMBER_COUNT]);
	g_signal_emit (self, signals[SIGNAL_MEMBER_ADDED], 0, name, part);
	return TRUE;
}

gboolean
lrg_destructible_structure_remove_member (LrgDestructibleStructure *self,
                                          const gchar              *name)
{
	g_autofree gchar *copy = NULL;
	guint             part;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), FALSE);

	if (name == NULL || (part = GPOINTER_TO_UINT (g_hash_table_lookup (self->by_name, name))) == 0)
		return FALSE;
	part--;

	/* forget the name first (a handler may add a member of that name
	 * again), then take the part out of the mesh */
	copy = g_strdup (name);
	g_hash_table_remove (self->by_name, copy);
	g_clear_pointer (&g_ptr_array_index (self->names, part), g_free);
	lrg_destructible_mesh_remove_part (self->mesh, part);

	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_MEMBER_COUNT]);
	g_signal_emit (self, signals[SIGNAL_MEMBER_REMOVED], 0, copy, part);
	return TRUE;
}

gboolean
lrg_destructible_structure_has_member (LrgDestructibleStructure *self,
                                       const gchar              *name)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), FALSE);
	return name != NULL && g_hash_table_contains (self->by_name, name);
}

guint
lrg_destructible_structure_get_member_count (LrgDestructibleStructure *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), 0);
	return g_hash_table_size (self->by_name);
}

gchar **
lrg_destructible_structure_list_members (LrgDestructibleStructure *self)
{
	GPtrArray *out;
	guint      i;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), NULL);

	/* part order is joining order */
	out = g_ptr_array_new ();
	for (i = 0; i < self->names->len; i++)
		if (g_ptr_array_index (self->names, i) != NULL)
			g_ptr_array_add (out, g_strdup (g_ptr_array_index (self->names, i)));
	g_ptr_array_add (out, NULL);
	return (gchar **) g_ptr_array_free (out, FALSE);
}

guint
lrg_destructible_structure_get_member_part (LrgDestructibleStructure *self,
                                            const gchar              *name)
{
	guint part;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), LRG_STRESS_SOLVER_NONE);

	if (name == NULL || (part = GPOINTER_TO_UINT (g_hash_table_lookup (self->by_name, name))) == 0)
		return LRG_STRESS_SOLVER_NONE;
	return part - 1;
}

const gchar *
lrg_destructible_structure_get_part_member (LrgDestructibleStructure *self,
                                            guint                     part)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), NULL);
	return part < self->names->len ? g_ptr_array_index (self->names, part) : NULL;
}

const gchar *
lrg_destructible_structure_get_chunk_member (LrgDestructibleStructure *self,
                                             guint                     chunk)
{
	guint part = 0;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), NULL);

	if (lrg_destructible_mesh_get_chunk (self->mesh, chunk, &part) == NULL)
		return NULL;
	return lrg_destructible_structure_get_part_member (self, part);
}

guint
lrg_destructible_structure_count_member_chunks (LrgDestructibleStructure *self,
                                                const gchar              *name,
                                                LrgDestructionChunkState  state)
{
	guint part;
	guint first = 0;
	guint count = 0;
	guint n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), 0);

	part = lrg_destructible_structure_get_member_part (self, name);
	if (part == LRG_STRESS_SOLVER_NONE || !lrg_destructible_mesh_get_part_chunks (self->mesh, part, &first, &count))
		return 0;
	for (i = first; i < first + count; i++)
		if (lrg_destructible_mesh_get_chunk_state (self->mesh, i) == state)
			n++;
	return n;
}

gboolean
lrg_destructible_structure_restore_member (LrgDestructibleStructure  *self,
                                           const gchar               *name,
                                           GError                   **error)
{
	guint part;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), FALSE);

	part = lrg_destructible_structure_get_member_part (self, name);
	if (part == LRG_STRESS_SOLVER_NONE)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND,
		             "Structure '%s' has no member '%s'", self->id, name != NULL ? name : "(null)");
		return FALSE;
	}
	/* the mesh does all of it; the member's figures follow through the
	 * part's revision, and the state change is reported by the next
	 * lrg_destructible_structure_update () */
	return lrg_destructible_mesh_restore_part (self->mesh, part, error);
}

gdouble
lrg_destructible_structure_get_member_integrity (LrgDestructibleStructure *self,
                                                 const gchar              *name)
{
	guint part;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), 0.0);

	part = lrg_destructible_structure_get_member_part (self, name);
	return part != LRG_STRESS_SOLVER_NONE ? member_info (self, part)->integrity : 0.0;
}

LrgDestructibleState
lrg_destructible_structure_get_member_state (LrgDestructibleStructure *self,
                                             const gchar              *name)
{
	guint part;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), LRG_DESTRUCTIBLE_STATE_DESTROYED);

	part = lrg_destructible_structure_get_member_part (self, name);
	return part != LRG_STRESS_SOLVER_NONE ? member_info (self, part)->state : LRG_DESTRUCTIBLE_STATE_DESTROYED;
}

guint
lrg_destructible_structure_update (LrgDestructibleStructure *self)
{
	g_autoptr(GArray) changes = NULL;
	guint             emitted = 0;
	guint             part;
	guint             i;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_STRUCTURE (self), 0);

	/* 1. find every change, in part order (the order the members
	 * joined), and note it as reported. Nothing is emitted yet: the
	 * list is a snapshot, so what handlers do cannot change which
	 * members are reported or in what order. */
	for (part = 0; part < self->names->len; part++)
	{
		const gchar *name = g_ptr_array_index (self->names, part);
		MemberInfo  *info;
		MemberChange change;

		if (name == NULL)
			continue;
		info = member_info (self, part);
		if (info->state == info->reported)
			continue;
		if (changes == NULL)
		{
			changes = g_array_new (FALSE, FALSE, sizeof (MemberChange));
			g_array_set_clear_func (changes, (GDestroyNotify) member_change_clear);
		}
		change.name = g_strdup (name);
		change.part = part;
		change.old_state = info->reported;
		change.new_state = info->state;
		g_array_append_val (changes, change);
		info->reported = info->state;
	}
	if (changes == NULL)
		return 0;

	/* 2. tell. A handler may drop the last reference to the structure
	 * or remove members: a member that is no longer this part is
	 * skipped. */
	g_object_ref (self);
	for (i = 0; i < changes->len; i++)
	{
		const MemberChange *change = &g_array_index (changes, MemberChange, i);

		if (change->part >= self->names->len ||
		    g_strcmp0 (g_ptr_array_index (self->names, change->part), change->name) != 0)
			continue;
		g_signal_emit (self, signals[SIGNAL_MEMBER_STATE_CHANGED], 0, change->name, change->old_state,
		               change->new_state);
		emitted++;
	}
	g_object_unref (self);
	return emitted;
}
