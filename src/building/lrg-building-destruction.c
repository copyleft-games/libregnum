/* lrg-building-destruction.c - Placed buildings as members of a destructible structure
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How the bridge is laid out:
 *
 *   levels   one record per level: its base height and, when followed,
 *            its build grid with the two signal handlers;
 *   pieces   one record per building that is a piece, in the order the
 *            buildings were placed; the queued ones (not joined yet) are
 *            the join queue, served front to back;
 *   log      every member operation the structure saw, in order: ADD
 *            (a member joined) and REMOVE (the member of an earlier ADD
 *            left). It is what lrg_building_destruction_save() writes:
 *            replaying it gives a structure with the same part and chunk
 *            indices, which a list of the living pieces alone would not
 *            (members that left keep their part index in the mesh).
 *            A repair is no member operation (0.18.0): the member is
 *            restored in place, which is damage state of the mesh, so
 *            the log does not see it. Logs written by 0.17.0, where a
 *            repair was a REMOVE and an ADD, replay as they always did.
 *
 * What happens to the pieces is not looked up chunk by chunk: the
 * structure reports it (member-state-changed, from
 * lrg_destructible_structure_update() in the step) and keeps each
 * member's integrity.
 *
 * Everything that is iterated is an array in placement order; the hash
 * tables are only looked up, never walked, so nothing depends on hash
 * order. No clock, no random numbers, no libm transcendentals.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_BUILDING
#include "../lrg-log.h"

#include "lrg-building-destruction.h"
#include "../core/lrg-math3d.h"
#include "../physics/lrg-fracture.h"
#include "../destruction/lrg-destructible.h"
#include "../destruction/lrg-destructible-mesh.h"
#include "../destruction/lrg-stress-solver.h"
#include "../substance/lrg-made-of-private.h"
#include "../substance/lrg-substance-parts.h"

/* the saved piece list: "LBD1", then a format version */
#define SAVE_MAGIC   (0x3144424cu)
#define SAVE_VERSION (1u)

/* log operations */
#define OP_ADD    (1)
#define OP_REMOVE (2)

/* the largest size a piece or a cell may have, in metres: keeps the
 * float matrices exact enough for faces to meet */
#define MAX_SIZE (1.0e6)

/* One level: a build layer with a base height and maybe a grid. */
typedef struct
{
	guint         level;
	LrgBuildGrid *grid;        /* owned, NULL when not followed */
	gulong        placed_id;
	gulong        removed_id;
	gboolean      has_base;    /* FALSE: level x level-height */
	gdouble       base;
} Level;

/* One building that is a piece. */
typedef struct
{
	LrgBuildingInstance *instance;  /* owned */
	LrgBuildingDef      *def;       /* owned */
	gchar               *name;      /* member name */
	guint                level;
	gint                 x;
	gint                 y;
	LrgRotation          rotation;
	gdouble              min[3];    /* world box it is (or will be) built as */
	gdouble              max[3];
	gboolean             joined;    /* a member of the structure */
	guint                op;        /* its ADD in the log, when joined */
	gboolean             fallen;    /* its member was reported destroyed; the step takes it out */
} Piece;

/* The user data of the placement check installed by
 * lrg_building_destruction_bind_placement(): which bridge and level a
 * placement system asks about. The bridge is held weakly: a system that
 * outlives the bridge accepts every position again. */
typedef struct
{
	GWeakRef bridge;
	guint    level;
} PlacementBinding;

/* One member operation. */
typedef struct
{
	guint8  kind;      /* OP_ADD or OP_REMOVE */
	guint   level;     /* ADD */
	gint    x;         /* ADD */
	gint    y;         /* ADD */
	guint   rotation;  /* ADD: degrees */
	gchar  *def_id;    /* ADD: owned */
	guint   target;    /* REMOVE: the index of the ADD that left */
} Op;

struct _LrgBuildingDestruction
{
	GObject parent_instance;

	LrgDestructionWorld      *world;
	gchar                    *structure_id;
	LrgDestructibleStructure *structure;
	gboolean                  in_world;      /* the mesh was added to the world */

	gdouble origin[3];
	gdouble cell_size;
	gdouble level_height;
	guint   max_joins;
	gdouble collapse_threshold;

	GArray           *levels;         /* Level */
	GPtrArray        *pieces;         /* Piece*, placement order */
	GHashTable       *by_instance;    /* LrgBuildingInstance* -> Piece* (lookups only) */
	GHashTable       *by_name;        /* member name -> Piece* (lookups only) */
	GArray           *log;            /* Op */

	GHashTable       *piece_defs;     /* def id -> LrgBuildingPiece* */
	LrgBuildingPiece *default_piece;
	GHashTable       *defs;           /* def id -> LrgBuildingDef* */
	GHashTable       *materials;      /* preset name -> LrgDestructionMaterial* */
	GHashTable       *fractures;      /* size/chunks/seed key -> LrgFracture* */

	gboolean loading;                 /* lrg_building_destruction_load() places buildings itself */

	gulong     member_state_id;       /* the structure's member-state-changed */
	guint      fallen_count;          /* pieces marked fallen, not yet taken out */
	GPtrArray *placements;            /* GWeakRef*: the bound placement systems, in binding order */
	gboolean   placements_stale;      /* the pieces changed: bound systems work validity out again */
};

enum
{
	PROP_0,
	PROP_WORLD,
	PROP_STRUCTURE_ID,
	PROP_STRUCTURE,
	PROP_CELL_SIZE,
	PROP_LEVEL_HEIGHT,
	PROP_MAX_JOINS_PER_STEP,
	PROP_COLLAPSE_THRESHOLD,
	N_PROPS
};

enum
{
	SIGNAL_PIECE_JOINED,
	SIGNAL_PIECE_DESTROYED,
	SIGNAL_PIECE_REPAIRED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (LrgBuildingDestruction, lrg_building_destruction, G_TYPE_OBJECT)

/* ==========================================================================
 * LrgBuildingPieceKind, LrgBuildingPiece
 * ========================================================================== */

GType
lrg_building_piece_kind_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_BUILDING_PIECE_FLOOR, "LRG_BUILDING_PIECE_FLOOR", "floor" },
			{ LRG_BUILDING_PIECE_WALL, "LRG_BUILDING_PIECE_WALL", "wall" },
			{ LRG_BUILDING_PIECE_PILLAR, "LRG_BUILDING_PIECE_PILLAR", "pillar" },
			{ LRG_BUILDING_PIECE_BLOCK, "LRG_BUILDING_PIECE_BLOCK", "block" },
			{ 0, NULL, NULL }
		};
		GType id = g_enum_register_static ("LrgBuildingPieceKind", values);

		g_once_init_leave (&type_id, (gsize) id);
	}
	return (GType) type_id;
}

G_DEFINE_BOXED_TYPE (LrgBuildingPiece, lrg_building_piece, lrg_building_piece_copy, lrg_building_piece_free)

LrgBuildingPiece *
lrg_building_piece_new (LrgBuildingPieceKind kind)
{
	LrgBuildingPiece *piece = g_new0 (LrgBuildingPiece, 1);

	/* the defaults of each kind: sizes a person-sized building uses */
	piece->kind = kind;
	piece->seed = 1;
	piece->material = g_strdup ("concrete");
	switch (kind)
	{
	case LRG_BUILDING_PIECE_FLOOR:
		piece->height = 0.2;
		piece->thickness = 0.2;
		piece->chunks = 6;
		break;
	case LRG_BUILDING_PIECE_WALL:
		piece->height = 2.4;
		piece->thickness = 0.2;
		piece->chunks = 8;
		break;
	case LRG_BUILDING_PIECE_PILLAR:
		piece->height = 2.4;
		piece->thickness = 0.3;
		piece->chunks = 3;
		break;
	case LRG_BUILDING_PIECE_BLOCK:
	default:
		piece->kind = LRG_BUILDING_PIECE_BLOCK;
		piece->height = 1.0;
		piece->thickness = 1.0;
		piece->chunks = 4;
		break;
	}
	return piece;
}

LrgBuildingPiece *
lrg_building_piece_copy (const LrgBuildingPiece *piece)
{
	LrgBuildingPiece *copy;

	g_return_val_if_fail (piece != NULL, NULL);

	copy = g_new0 (LrgBuildingPiece, 1);
	*copy = *piece;
	copy->material = g_strdup (piece->material);
	if (piece->material_object != NULL)
		copy->material_object = g_object_ref (piece->material_object);
	return copy;
}

void
lrg_building_piece_free (LrgBuildingPiece *piece)
{
	if (piece == NULL)
		return;
	g_free (piece->material);
	g_clear_object (&piece->material_object);
	g_free (piece);
}

void
lrg_building_piece_set_material (LrgBuildingPiece *piece,
                                 const gchar      *preset)
{
	g_return_if_fail (piece != NULL);

	g_free (piece->material);
	piece->material = g_strdup (preset != NULL ? preset : "concrete");
	g_clear_object (&piece->material_object);
}

void
lrg_building_piece_set_material_object (LrgBuildingPiece       *piece,
                                        LrgDestructionMaterial *material)
{
	g_return_if_fail (piece != NULL);
	g_return_if_fail (material == NULL || LRG_IS_DESTRUCTION_MATERIAL (material));

	if (material != NULL)
		g_object_ref (material);
	g_clear_object (&piece->material_object);
	piece->material_object = material;
}

/* ==========================================================================
 * Records
 * ========================================================================== */

static void
piece_free (Piece *piece)
{
	g_clear_object (&piece->instance);
	g_clear_object (&piece->def);
	g_free (piece->name);
	g_free (piece);
}

static void
op_clear (Op *op)
{
	g_free (op->def_id);
}

/* log_add / log_remove:
 * Append a member operation; log_add() returns its index. */
static guint
log_add (LrgBuildingDestruction *self,
         guint                   level,
         gint                    x,
         gint                    y,
         LrgRotation             rotation,
         const gchar            *def_id)
{
	Op op;

	memset (&op, 0, sizeof op);
	op.kind = OP_ADD;
	op.level = level;
	op.x = x;
	op.y = y;
	op.rotation = (guint) rotation;
	op.def_id = g_strdup (def_id);
	g_array_append_val (self->log, op);
	return self->log->len - 1;
}

static void
log_remove (LrgBuildingDestruction *self,
            guint                   target)
{
	Op op;

	memset (&op, 0, sizeof op);
	op.kind = OP_REMOVE;
	op.target = target;
	g_array_append_val (self->log, op);
}

/* member_name:
 * The stable name of a piece: level, cell and definition, never a
 * pointer, so two peers (and a saved base) name the same piece alike. */
static gchar *
member_name (guint        level,
             gint         x,
             gint         y,
             const gchar *def_id)
{
	return g_strdup_printf ("L%u:%d,%d:%s", level, x, y, def_id);
}

/* ==========================================================================
 * Levels and the mapping
 * ========================================================================== */

/* find_level:
 * The level's record, or NULL. Levels are few: a linear search. */
static Level *
find_level (LrgBuildingDestruction *self,
            guint                   level)
{
	guint i;

	for (i = 0; i < self->levels->len; i++)
	{
		Level *l = &g_array_index (self->levels, Level, i);

		if (l->level == level)
			return l;
	}
	return NULL;
}

static Level *
ensure_level (LrgBuildingDestruction *self,
              guint                   level)
{
	Level *l = find_level (self, level);
	Level  fresh;

	if (l != NULL)
		return l;
	memset (&fresh, 0, sizeof fresh);
	fresh.level = level;
	g_array_append_val (self->levels, fresh);
	return &g_array_index (self->levels, Level, self->levels->len - 1);
}

static Level *
find_level_of_grid (LrgBuildingDestruction *self,
                    LrgBuildGrid           *grid)
{
	guint i;

	for (i = 0; i < self->levels->len; i++)
	{
		Level *l = &g_array_index (self->levels, Level, i);

		if (l->grid == grid)
			return l;
	}
	return NULL;
}

/* level_grid:
 * The grid a level follows, or NULL. */
static LrgBuildGrid *
level_grid (LrgBuildingDestruction *self,
            guint                   level)
{
	Level *l = find_level (self, level);

	return l != NULL ? l->grid : NULL;
}

static gdouble
level_base (LrgBuildingDestruction *self,
            guint                   level)
{
	Level *l = find_level (self, level);

	if (l != NULL && l->has_base)
		return l->base;
	return (gdouble) level * self->level_height;
}

/* rotated_footprint:
 * A definition's footprint in cells under a rotation: width and height
 * swap at 90 and 270 degrees (as lrg_building_instance_get_effective_*). */
static void
rotated_footprint (LrgBuildingDef *def,
                   LrgRotation     rotation,
                   gint           *w,
                   gint           *h)
{
	gint dw = MAX (1, lrg_building_def_get_width (def));
	gint dh = MAX (1, lrg_building_def_get_height (def));

	if (rotation == LRG_ROTATION_90 || rotation == LRG_ROTATION_270)
	{
		*w = dh;
		*h = dw;
	}
	else
	{
		*w = dw;
		*h = dh;
	}
}

/* piece_box:
 * The world box of a piece. The footprint is the rectangle of cells
 * [x, x + w) x [y, y + h); grid x runs along world +X and grid y along
 * world +Z. Vertically every kind starts at the level's base and is
 * `height` tall. Horizontally:
 *
 *   floor, block  the whole footprint;
 *   wall          a strip `thickness` wide inside the footprint, on its
 *                 low Z edge at 0 degrees and then clockwise seen from
 *                 above with Z towards the viewer: high X at 90, high Z
 *                 at 180, low X at 270;
 *   pillar        a square of side `thickness` centred in the footprint.
 *
 * Every box is axis-aligned whatever the rotation, so a piece's matrix
 * is a plain translation and faces of neighbours meet exactly. */
static void
piece_box (LrgBuildingDestruction *self,
           const LrgBuildingPiece *cfg,
           LrgBuildingDef         *def,
           gint                    x,
           gint                    y,
           LrgRotation             rotation,
           guint                   level,
           gdouble                *min,
           gdouble                *max)
{
	gint    w;
	gint    h;
	gdouble x0;
	gdouble x1;
	gdouble z0;
	gdouble z1;
	gdouble t;

	rotated_footprint (def, rotation, &w, &h);
	x0 = self->origin[0] + (gdouble) x * self->cell_size;
	x1 = self->origin[0] + (gdouble) (x + w) * self->cell_size;
	z0 = self->origin[2] + (gdouble) y * self->cell_size;
	z1 = self->origin[2] + (gdouble) (y + h) * self->cell_size;

	min[1] = self->origin[1] + level_base (self, level);
	max[1] = min[1] + cfg->height;
	min[0] = x0;
	max[0] = x1;
	min[2] = z0;
	max[2] = z1;

	switch (cfg->kind)
	{
	case LRG_BUILDING_PIECE_WALL:
		if (rotation == LRG_ROTATION_90 || rotation == LRG_ROTATION_270)
		{
			/* the wall runs along Z: thin in X */
			t = MIN (cfg->thickness, x1 - x0);
			if (rotation == LRG_ROTATION_90)
				min[0] = x1 - t;
			else
				max[0] = x0 + t;
		}
		else
		{
			/* the wall runs along X: thin in Z */
			t = MIN (cfg->thickness, z1 - z0);
			if (rotation == LRG_ROTATION_180)
				min[2] = z1 - t;
			else
				max[2] = z0 + t;
		}
		break;
	case LRG_BUILDING_PIECE_PILLAR:
		t = MIN (cfg->thickness, MIN (x1 - x0, z1 - z0));
		min[0] = 0.5 * (x0 + x1) - 0.5 * t;
		max[0] = min[0] + t;
		min[2] = 0.5 * (z0 + z1) - 0.5 * t;
		max[2] = min[2] + t;
		break;
	case LRG_BUILDING_PIECE_FLOOR:
	case LRG_BUILDING_PIECE_BLOCK:
	default:
		break;
	}
}

/* ==========================================================================
 * Materials and fractures
 * ========================================================================== */

/* resolve_material:
 * The material of a piece: its own object, or the preset of its name
 * (made once and shared by every piece of that name). */
static LrgDestructionMaterial *
resolve_material (LrgBuildingDestruction  *self,
                  const LrgBuildingPiece  *cfg,
                  GError                 **error)
{
	const gchar            *name = cfg->material != NULL ? cfg->material : "concrete";
	LrgDestructionMaterial *material;

	if (cfg->material_object != NULL)
		return cfg->material_object;
	material = g_hash_table_lookup (self->materials, name);
	if (material != NULL)
		return material;
	material = lrg_destruction_material_new_preset (name, NULL);
	if (material == NULL)
	{
		/* no preset: a material of the library, "pine 20 mm", while breaking is on */
		LrgWorld3D          *world = _lrg_made_of_get_world (G_OBJECT (self->world));
		const gdouble        thick = cfg->kind == LRG_BUILDING_PIECE_FLOOR ? cfg->height : MIN (cfg->thickness, cfg->height);
		g_autofree gchar    *key = g_strdup_printf ("%s|%g", name, thick);
		g_autoptr(LrgMadeOf) made = NULL;

		material = g_hash_table_lookup (self->materials, key);
		if (material != NULL)
			return material;
		if (lrg_substance_parts_get_generation () != 0 && lrg_substance_part_is_on (world != NULL ? G_OBJECT (world) : NULL, "breaking"))
			made = lrg_made_of_new (name, thick, NULL);
		if (made != NULL)
		{
			material = lrg_made_of_make_destruction_material (made);
			g_hash_table_insert (self->materials, g_steal_pointer (&key), material);
			return material;
		}
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND,
		             "Unknown destruction material preset '%s'", name);
		return NULL;
	}
	g_hash_table_insert (self->materials, g_strdup (name), material);
	return material;
}

/* get_fracture:
 * A built box fracture of the given half extents. Fracturing is the
 * expensive part of a join, and a base is built from a handful of
 * sizes, so fractures are shared: the key is the exact float bits of
 * the half extents plus the chunk hint and the seed. A fracture is not
 * changed by the mesh that uses it. */
static LrgFracture *
get_fracture (LrgBuildingDestruction  *self,
              const gfloat            *half,
              guint                    chunks,
              guint                    seed,
              GError                 **error)
{
	guint32           bits[3];
	g_autofree gchar *key = NULL;
	LrgFracture      *fracture;

	memcpy (bits, half, sizeof bits);
	key = g_strdup_printf ("%08x:%08x:%08x:%u:%u", bits[0], bits[1], bits[2], chunks, seed);
	fracture = g_hash_table_lookup (self->fractures, key);
	if (fracture != NULL)
		return fracture;

	/* a jittered grid of cells: bricks rather than shards, as the
	 * destructible-mesh3d component fractures its boxes */
	fracture = lrg_fracture_new ();
	g_object_set (fracture, "chunk-count", chunks, "seed", seed, "seed-mode", LRG_FRACTURE_SEED_GRID,
	              "grid-jitter", 0.3f, NULL);
	if (!lrg_fracture_set_box (fracture, half, error) || !lrg_fracture_build (fracture, error))
	{
		g_object_unref (fracture);
		return NULL;
	}
	g_hash_table_insert (self->fractures, g_steal_pointer (&key), fracture);
	return fracture;
}

static gboolean
size_ok (gdouble v)
{
	/* also FALSE for NaN (every comparison with it is) and infinity */
	return v > 0.0 && v <= MAX_SIZE;
}

/* check_piece:
 * Everything a piece must fulfil before a bridge takes it. */
static gboolean
check_piece (LrgBuildingDestruction  *self,
             const LrgBuildingPiece  *cfg,
             GError                 **error)
{
	if ((guint) cfg->kind > (guint) LRG_BUILDING_PIECE_BLOCK || !size_ok (cfg->height) || !size_ok (cfg->thickness))
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "A building piece needs a known kind and a positive, finite height and thickness");
		return FALSE;
	}
	if (cfg->chunks < 1 || cfg->chunks > LRG_FRACTURE_MAX_CHUNKS)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		             "A building piece breaks into 1 to %u chunks, not %u", LRG_FRACTURE_MAX_CHUNKS, cfg->chunks);
		return FALSE;
	}
	return resolve_material (self, cfg, error) != NULL;
}

/* ==========================================================================
 * Joining and leaving the structure
 * ========================================================================== */

/* join_member:
 * Builds a piece's box and makes it a member of the structure: the one
 * place members are added (placement and loading both come here; a
 * repair restores the member it has). The first member makes the structure stand: the mesh gets its
 * ground anchor at the origin's height and joins the destruction world
 * (which prepares it); every later member grows the standing graph and
 * bonds to the attached chunks its faces lie on. */
static gboolean
join_member (LrgBuildingDestruction  *self,
             const gchar             *name,
             LrgBuildingDef          *def,
             gint                     x,
             gint                     y,
             LrgRotation              rotation,
             guint                    level,
             gdouble                 *out_min,
             gdouble                 *out_max,
             GError                 **error)
{
	const LrgBuildingPiece *cfg = lrg_building_destruction_get_piece (self, lrg_building_def_get_id (def));
	LrgDestructibleMesh    *mesh = lrg_destructible_structure_get_mesh (self->structure);
	LrgDestructionMaterial *material;
	LrgFracture            *fracture;
	gdouble                 min[3];
	gdouble                 max[3];
	gfloat                  half[3];
	gfloat                  matrix[16];
	guint                   i;

	piece_box (self, cfg, def, x, y, rotation, level, min, max);
	for (i = 0; i < 3; i++)
	{
		half[i] = (gfloat) (0.5 * (max[i] - min[i]));
		if (!(half[i] > 0.0f))
		{
			g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
			             "Piece '%s' has no size", name);
			return FALSE;
		}
	}
	material = resolve_material (self, cfg, error);
	if (material == NULL)
		return FALSE;
	fracture = get_fracture (self, half, cfg->chunks, cfg->seed, error);
	if (fracture == NULL)
		return FALSE;

	/* an anchored piece holds where it is: an anchor box round it,
	 * added before the member so that its chunks are anchored as they
	 * join. The box is drawn in a little (a centimetre, less for thin
	 * pieces) so that it reaches every chunk of this piece but not a
	 * neighbour whose face merely touches. */
	if (cfg->anchored)
	{
		gdouble amin[3];
		gdouble amax[3];

		for (i = 0; i < 3; i++)
		{
			gdouble inset = MIN (0.01, 0.25 * (max[i] - min[i]));

			amin[i] = min[i] + inset;
			amax[i] = max[i] - inset;
		}
		lrg_destructible_mesh_add_anchor_box (mesh, amin, amax);
	}

	/* the ground: fixed once, before the structure first stands (the
	 * mesh would otherwise take the lowest point of its first member,
	 * and a base begun on an upper level would hang in the air) */
	if (!self->in_world && !lrg_destructible_mesh_is_prepared (mesh))
		lrg_destructible_mesh_set_ground_anchor (mesh, TRUE, self->origin[1]);

	/* the box fracture is centred on its origin: a translation to the
	 * box's centre places it */
	lrg_math3d_identity (matrix);
	matrix[12] = (gfloat) (0.5 * (min[0] + max[0]));
	matrix[13] = (gfloat) (0.5 * (min[1] + max[1]));
	matrix[14] = (gfloat) (0.5 * (min[2] + max[2]));
	if (!lrg_destructible_structure_add_member (self->structure, name, fracture, material, matrix, error))
		return FALSE;

	if (!self->in_world)
	{
		if (!lrg_destruction_world_add (self->world, LRG_DESTRUCTIBLE (mesh), error))
		{
			lrg_destructible_structure_remove_member (self->structure, name);
			return FALSE;
		}
		self->in_world = TRUE;
	}

	if (out_min != NULL)
		memcpy (out_min, min, sizeof min);
	if (out_max != NULL)
		memcpy (out_max, max, sizeof max);
	return TRUE;
}

/* join_piece:
 * A queued piece joins: the member, its ADD in the log, the signal. */
static gboolean
join_piece (LrgBuildingDestruction  *self,
            Piece                   *piece,
            GError                 **error)
{
	if (!join_member (self, piece->name, piece->def, piece->x, piece->y, piece->rotation, piece->level,
	                  piece->min, piece->max, error))
		return FALSE;
	piece->joined = TRUE;
	piece->op = log_add (self, piece->level, piece->x, piece->y, piece->rotation,
	                     lrg_building_def_get_id (piece->def));
	return TRUE;
}

/* leave_piece:
 * A joined piece's member leaves the structure in place. */
static void
leave_piece (LrgBuildingDestruction *self,
             Piece                  *piece)
{
	if (!piece->joined)
		return;
	lrg_destructible_structure_remove_member (self->structure, piece->name);
	log_remove (self, piece->op);
	piece->joined = FALSE;
}

/* forget_piece:
 * Takes a piece's record out of the tables (the record is freed). */
static void
forget_piece (LrgBuildingDestruction *self,
              Piece                  *piece)
{
	g_hash_table_remove (self->by_instance, piece->instance);
	g_hash_table_remove (self->by_name, piece->name);
	if (piece->fallen)
		self->fallen_count--;
	/* a spot it took or held up is judged anew */
	self->placements_stale = TRUE;
	/* ordered: the rest keeps its placement order */
	g_ptr_array_remove (self->pieces, piece);
}

/* on_member_state_changed:
 * The structure reports a member whose state changed (from
 * lrg_destructible_structure_update(), which the step calls: never
 * inside a damage or dynamics callback). A piece none of whose chunks
 * stands is marked; the step takes the marked pieces out afterwards, in
 * placement order. Nothing else happens here, so the structure's other
 * handlers see the piece as it was. */
static void
on_member_state_changed (LrgDestructibleStructure *structure,
                         const gchar              *name,
                         LrgDestructibleState      old_state,
                         LrgDestructibleState      new_state,
                         gpointer                  user_data)
{
	LrgBuildingDestruction *self = LRG_BUILDING_DESTRUCTION (user_data);
	Piece                  *piece;

	if (new_state != LRG_DESTRUCTIBLE_STATE_DESTROYED || self->by_name == NULL)
		return;
	piece = g_hash_table_lookup (self->by_name, name);
	if (piece == NULL || !piece->joined || piece->fallen)
		return;
	piece->fallen = TRUE;
	self->fallen_count++;
}

/* revalidate_placements:
 * The bound placement systems work validity out again when the pieces
 * changed since the last time: a ghost standing still over a spot that
 * just gained or lost its support changes colour. Systems that are gone
 * are dropped from the list. */
static void
revalidate_placements (LrgBuildingDestruction *self)
{
	guint i;

	if (!self->placements_stale)
		return;
	self->placements_stale = FALSE;
	for (i = 0; i < self->placements->len; )
	{
		g_autoptr(LrgPlacementSystem) system = g_weak_ref_get (g_ptr_array_index (self->placements, i));

		if (system == NULL)
		{
			g_ptr_array_remove_index (self->placements, i);
			continue;
		}
		lrg_placement_system_revalidate (system);
		i++;
	}
}

/* destroy_piece:
 * A piece that no longer stands: its member leaves (falling chunks
 * stay debris), its building leaves its grid, the game is told. */
static void
destroy_piece (LrgBuildingDestruction *self,
               Piece                  *piece)
{
	g_autoptr(LrgBuildingInstance) instance = g_object_ref (piece->instance);
	Level                         *l = find_level (self, piece->level);
	gint                           x = piece->x;
	gint                           y = piece->y;
	guint                          level = piece->level;

	lrg_debug (LRG_LOG_DOMAIN_BUILDING, "Piece '%s' was destroyed", piece->name);
	leave_piece (self, piece);
	/* the record goes first: the grid's building-removed handler then
	 * finds no piece and does nothing */
	forget_piece (self, piece);

	/* free the cells, when the level's grid holds this building there */
	if (l != NULL && l->grid != NULL && lrg_build_grid_get_building_at (l->grid, x, y) == instance)
		lrg_build_grid_remove_building (l->grid, instance);

	g_signal_emit (self, signals[SIGNAL_PIECE_DESTROYED], 0, instance, level);
}

/* ==========================================================================
 * Grid signals
 * ========================================================================== */

static void
on_building_placed (LrgBuildGrid        *grid,
                    LrgBuildingInstance *instance,
                    gpointer             user_data)
{
	LrgBuildingDestruction *self = LRG_BUILDING_DESTRUCTION (user_data);
	Level                  *l = find_level_of_grid (self, grid);
	g_autoptr(GError)       error = NULL;

	/* a load places its buildings itself */
	if (self->loading || l == NULL)
		return;
	if (!lrg_building_destruction_add_instance (self, instance, l->level, &error))
		lrg_debug (LRG_LOG_DOMAIN_BUILDING, "Placed building is not a piece: %s", error->message);
}

static void
on_building_removed (LrgBuildGrid        *grid,
                     LrgBuildingInstance *instance,
                     gpointer             user_data)
{
	LrgBuildingDestruction *self = LRG_BUILDING_DESTRUCTION (user_data);

	lrg_building_destruction_remove_instance (self, instance);
}

static void
level_unfollow (Level *l)
{
	if (l->grid == NULL)
		return;
	g_signal_handler_disconnect (l->grid, l->placed_id);
	g_signal_handler_disconnect (l->grid, l->removed_id);
	g_clear_object (&l->grid);
	l->placed_id = 0;
	l->removed_id = 0;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_building_destruction_dispose (GObject *object)
{
	LrgBuildingDestruction *self = LRG_BUILDING_DESTRUCTION (object);
	guint                   i;

	if (self->levels != NULL)
		for (i = 0; i < self->levels->len; i++)
			level_unfollow (&g_array_index (self->levels, Level, i));
	if (self->structure != NULL && self->member_state_id != 0)
		g_signal_handler_disconnect (self->structure, self->member_state_id);
	self->member_state_id = 0;

	/* the structure leaves the world with the bridge */
	if (self->in_world && self->world != NULL && self->structure != NULL)
		lrg_destruction_world_remove (self->world,
		                              LRG_DESTRUCTIBLE (lrg_destructible_structure_get_mesh (self->structure)));
	self->in_world = FALSE;

	g_clear_pointer (&self->by_instance, g_hash_table_unref);
	g_clear_pointer (&self->by_name, g_hash_table_unref);
	g_clear_pointer (&self->pieces, g_ptr_array_unref);
	g_clear_object (&self->structure);
	g_clear_object (&self->world);

	G_OBJECT_CLASS (lrg_building_destruction_parent_class)->dispose (object);
}

static void
lrg_building_destruction_finalize (GObject *object)
{
	LrgBuildingDestruction *self = LRG_BUILDING_DESTRUCTION (object);

	g_clear_pointer (&self->levels, g_array_unref);
	g_clear_pointer (&self->log, g_array_unref);
	g_clear_pointer (&self->piece_defs, g_hash_table_unref);
	g_clear_pointer (&self->defs, g_hash_table_unref);
	g_clear_pointer (&self->materials, g_hash_table_unref);
	g_clear_pointer (&self->fractures, g_hash_table_unref);
	g_clear_pointer (&self->placements, g_ptr_array_unref);
	g_clear_pointer (&self->default_piece, lrg_building_piece_free);
	g_free (self->structure_id);

	G_OBJECT_CLASS (lrg_building_destruction_parent_class)->finalize (object);
}

static void
lrg_building_destruction_constructed (GObject *object)
{
	LrgBuildingDestruction *self = LRG_BUILDING_DESTRUCTION (object);

	G_OBJECT_CLASS (lrg_building_destruction_parent_class)->constructed (object);
	if (self->structure_id == NULL)
		self->structure_id = g_strdup ("base");
	self->structure = lrg_destructible_structure_new (self->structure_id);
	self->member_state_id = g_signal_connect (self->structure, "member-state-changed",
	                                          G_CALLBACK (on_member_state_changed), self);
}

static void
lrg_building_destruction_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgBuildingDestruction *self = LRG_BUILDING_DESTRUCTION (object);

	switch (prop_id)
	{
	case PROP_WORLD:
		g_value_set_object (value, self->world);
		break;
	case PROP_STRUCTURE_ID:
		g_value_set_string (value, self->structure_id);
		break;
	case PROP_STRUCTURE:
		g_value_set_object (value, self->structure);
		break;
	case PROP_CELL_SIZE:
		g_value_set_double (value, self->cell_size);
		break;
	case PROP_LEVEL_HEIGHT:
		g_value_set_double (value, self->level_height);
		break;
	case PROP_MAX_JOINS_PER_STEP:
		g_value_set_uint (value, self->max_joins);
		break;
	case PROP_COLLAPSE_THRESHOLD:
		g_value_set_double (value, self->collapse_threshold);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_building_destruction_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgBuildingDestruction *self = LRG_BUILDING_DESTRUCTION (object);

	switch (prop_id)
	{
	case PROP_WORLD:
		self->world = g_value_dup_object (value);
		break;
	case PROP_STRUCTURE_ID:
		g_free (self->structure_id);
		self->structure_id = g_value_dup_string (value);
		break;
	case PROP_CELL_SIZE:
		lrg_building_destruction_set_cell_size (self, g_value_get_double (value));
		break;
	case PROP_LEVEL_HEIGHT:
		lrg_building_destruction_set_level_height (self, g_value_get_double (value));
		break;
	case PROP_MAX_JOINS_PER_STEP:
		lrg_building_destruction_set_max_joins_per_step (self, g_value_get_uint (value));
		break;
	case PROP_COLLAPSE_THRESHOLD:
		lrg_building_destruction_set_collapse_threshold (self, g_value_get_double (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_building_destruction_class_init (LrgBuildingDestructionClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GParamFlags   rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->constructed = lrg_building_destruction_constructed;
	object_class->dispose = lrg_building_destruction_dispose;
	object_class->finalize = lrg_building_destruction_finalize;
	object_class->get_property = lrg_building_destruction_get_property;
	object_class->set_property = lrg_building_destruction_set_property;

	/**
	 * LrgBuildingDestruction:world:
	 *
	 * The destruction world the structure lives in.
	 *
	 * Since: 0.17
	 */
	properties[PROP_WORLD] = g_param_spec_object ("world", NULL, "World", LRG_TYPE_DESTRUCTION_WORLD,
	                                              G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
	                                              G_PARAM_STATIC_STRINGS);

	/**
	 * LrgBuildingDestruction:structure-id:
	 *
	 * The id of the bridge's structure (its mesh's destructible id).
	 *
	 * Since: 0.17
	 */
	properties[PROP_STRUCTURE_ID] = g_param_spec_string ("structure-id", NULL, "Structure id", NULL,
	                                                     G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
	                                                     G_PARAM_STATIC_STRINGS);

	/**
	 * LrgBuildingDestruction:structure:
	 *
	 * The #LrgDestructibleStructure the pieces are members of.
	 *
	 * Since: 0.17
	 */
	properties[PROP_STRUCTURE] = g_param_spec_object ("structure", NULL, "Structure",
	                                                  LRG_TYPE_DESTRUCTIBLE_STRUCTURE,
	                                                  G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgBuildingDestruction:cell-size:
	 *
	 * The side of a grid cell in metres.
	 *
	 * Since: 0.17
	 */
	properties[PROP_CELL_SIZE] = g_param_spec_double ("cell-size", NULL, "Cell size", 1.0e-3, MAX_SIZE, 1.0, rw);

	/**
	 * LrgBuildingDestruction:level-height:
	 *
	 * Metres between the bases of consecutive levels without a base of
	 * their own.
	 *
	 * Since: 0.17
	 */
	properties[PROP_LEVEL_HEIGHT] = g_param_spec_double ("level-height", NULL, "Level height", 1.0e-3, MAX_SIZE,
	                                                     3.0, rw);

	/**
	 * LrgBuildingDestruction:max-joins-per-step:
	 *
	 * The pieces that may join in one lrg_building_destruction_step()
	 * (0: no limit).
	 *
	 * Since: 0.17
	 */
	properties[PROP_MAX_JOINS_PER_STEP] = g_param_spec_uint ("max-joins-per-step", NULL, "Joins per step", 0,
	                                                         G_MAXUINT, 4, rw);

	/**
	 * LrgBuildingDestruction:collapse-threshold:
	 *
	 * The integrity at or below which a piece counts as destroyed.
	 *
	 * Since: 0.17
	 */
	properties[PROP_COLLAPSE_THRESHOLD] = g_param_spec_double ("collapse-threshold", NULL, "Collapse threshold",
	                                                           0.0, 1.0, 0.0, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgBuildingDestruction::piece-joined:
	 * @self: the bridge
	 * @instance: the building
	 *
	 * A piece joined the structure as a new part (it bonds and carries
	 * from the next destruction step): a queued piece in
	 * lrg_building_destruction_step() or lrg_building_destruction_flush(),
	 * every piece of a loaded base. A repair does not emit it any more
	 * (0.18.0): the piece keeps its part; see
	 * #LrgBuildingDestruction::piece-repaired.
	 *
	 * Since: 0.17
	 */
	signals[SIGNAL_PIECE_JOINED] = g_signal_new ("piece-joined", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0,
	                                             NULL, NULL, NULL, G_TYPE_NONE, 1, LRG_TYPE_BUILDING_INSTANCE);

	/**
	 * LrgBuildingDestruction::piece-destroyed:
	 * @self: the bridge
	 * @instance: the building
	 * @level: the level it stood on
	 *
	 * A piece was destroyed (shot away or fallen): it is no piece any
	 * more, and its building was removed from its level's grid (the
	 * building still knows its cell and rotation). Emitted once per
	 * piece, from lrg_building_destruction_step().
	 *
	 * Since: 0.17
	 */
	signals[SIGNAL_PIECE_DESTROYED] = g_signal_new ("piece-destroyed", G_TYPE_FROM_CLASS (klass),
	                                                G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2,
	                                                LRG_TYPE_BUILDING_INSTANCE, G_TYPE_UINT);

	/**
	 * LrgBuildingDestruction::piece-repaired:
	 * @self: the bridge
	 * @instance: the building
	 *
	 * A joined piece was repaired in place by
	 * lrg_building_destruction_repair(): the same member, the same part
	 * of the mesh, whole again. Emitted from that call.
	 *
	 * Since: 0.18
	 */
	signals[SIGNAL_PIECE_REPAIRED] = g_signal_new ("piece-repaired", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
	                                               0, NULL, NULL, NULL, G_TYPE_NONE, 1, LRG_TYPE_BUILDING_INSTANCE);
}

static void
weak_ref_free (gpointer data)
{
	GWeakRef *ref = data;

	g_weak_ref_clear (ref);
	g_free (ref);
}

static void
lrg_building_destruction_init (LrgBuildingDestruction *self)
{
	self->cell_size = 1.0;
	self->level_height = 3.0;
	self->max_joins = 4;
	self->levels = g_array_new (FALSE, TRUE, sizeof (Level));
	self->pieces = g_ptr_array_new_with_free_func ((GDestroyNotify) piece_free);
	self->by_instance = g_hash_table_new (g_direct_hash, g_direct_equal);
	self->by_name = g_hash_table_new (g_str_hash, g_str_equal);
	self->log = g_array_new (FALSE, TRUE, sizeof (Op));
	g_array_set_clear_func (self->log, (GDestroyNotify) op_clear);
	self->piece_defs = g_hash_table_new_full (g_str_hash, g_str_equal, g_free,
	                                          (GDestroyNotify) lrg_building_piece_free);
	self->defs = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_object_unref);
	self->materials = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_object_unref);
	self->fractures = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_object_unref);
	self->default_piece = lrg_building_piece_new (LRG_BUILDING_PIECE_BLOCK);
	self->placements = g_ptr_array_new_with_free_func (weak_ref_free);
}

/* ==========================================================================
 * Public API: construction and mapping
 * ========================================================================== */

LrgBuildingDestruction *
lrg_building_destruction_new (LrgDestructionWorld *world,
                              const gchar         *structure_id)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (world), NULL);
	g_return_val_if_fail (structure_id != NULL, NULL);

	return g_object_new (LRG_TYPE_BUILDING_DESTRUCTION, "world", world, "structure-id", structure_id, NULL);
}

LrgDestructionWorld *
lrg_building_destruction_get_world (LrgBuildingDestruction *self)
{
	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), NULL);
	return self->world;
}

LrgDestructibleStructure *
lrg_building_destruction_get_structure (LrgBuildingDestruction *self)
{
	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), NULL);
	return self->structure;
}

void
lrg_building_destruction_set_origin (LrgBuildingDestruction *self,
                                     gdouble                 x,
                                     gdouble                 y,
                                     gdouble                 z)
{
	g_return_if_fail (LRG_IS_BUILDING_DESTRUCTION (self));

	self->origin[0] = x;
	self->origin[1] = y;
	self->origin[2] = z;
}

void
lrg_building_destruction_get_origin (LrgBuildingDestruction *self,
                                     gdouble                *x,
                                     gdouble                *y,
                                     gdouble                *z)
{
	g_return_if_fail (LRG_IS_BUILDING_DESTRUCTION (self));

	if (x != NULL)
		*x = self->origin[0];
	if (y != NULL)
		*y = self->origin[1];
	if (z != NULL)
		*z = self->origin[2];
}

void
lrg_building_destruction_set_cell_size (LrgBuildingDestruction *self,
                                        gdouble                 cell_size)
{
	g_return_if_fail (LRG_IS_BUILDING_DESTRUCTION (self));
	g_return_if_fail (size_ok (cell_size));

	if (self->cell_size == cell_size)
		return;
	self->cell_size = cell_size;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_CELL_SIZE]);
}

gdouble
lrg_building_destruction_get_cell_size (LrgBuildingDestruction *self)
{
	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), 1.0);
	return self->cell_size;
}

void
lrg_building_destruction_set_level_height (LrgBuildingDestruction *self,
                                           gdouble                 level_height)
{
	g_return_if_fail (LRG_IS_BUILDING_DESTRUCTION (self));
	g_return_if_fail (size_ok (level_height));

	if (self->level_height == level_height)
		return;
	self->level_height = level_height;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_LEVEL_HEIGHT]);
}

gdouble
lrg_building_destruction_get_level_height (LrgBuildingDestruction *self)
{
	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), 3.0);
	return self->level_height;
}

void
lrg_building_destruction_set_level_base (LrgBuildingDestruction *self,
                                         guint                   level,
                                         gdouble                 base)
{
	Level *l;

	g_return_if_fail (LRG_IS_BUILDING_DESTRUCTION (self));
	g_return_if_fail (base >= -MAX_SIZE && base <= MAX_SIZE);

	l = ensure_level (self, level);
	l->has_base = TRUE;
	l->base = base;
}

gdouble
lrg_building_destruction_get_level_base (LrgBuildingDestruction *self,
                                         guint                   level)
{
	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), 0.0);
	return level_base (self, level);
}

void
lrg_building_destruction_cell_to_world (LrgBuildingDestruction *self,
                                        gint                    x,
                                        gint                    y,
                                        guint                   level,
                                        gdouble                *out)
{
	g_return_if_fail (LRG_IS_BUILDING_DESTRUCTION (self));
	g_return_if_fail (out != NULL);

	/* grid x -> world X, the level -> world Y, grid y -> world Z */
	out[0] = self->origin[0] + (gdouble) x * self->cell_size;
	out[1] = self->origin[1] + level_base (self, level);
	out[2] = self->origin[2] + (gdouble) y * self->cell_size;
}

void
lrg_building_destruction_world_to_cell (LrgBuildingDestruction *self,
                                        gdouble                 world_x,
                                        gdouble                 world_z,
                                        gint                   *x,
                                        gint                   *y)
{
	g_return_if_fail (LRG_IS_BUILDING_DESTRUCTION (self));

	/* floor(), not a cast: -0.5 cells is cell -1, not cell 0 */
	if (x != NULL)
		*x = (gint) floor ((world_x - self->origin[0]) / self->cell_size);
	if (y != NULL)
		*y = (gint) floor ((world_z - self->origin[2]) / self->cell_size);
}

void
lrg_building_destruction_get_piece_bounds (LrgBuildingDestruction *self,
                                           LrgBuildingDef         *definition,
                                           gint                    x,
                                           gint                    y,
                                           LrgRotation             rotation,
                                           guint                   level,
                                           gdouble                *min,
                                           gdouble                *max)
{
	g_return_if_fail (LRG_IS_BUILDING_DESTRUCTION (self));
	g_return_if_fail (LRG_IS_BUILDING_DEF (definition));
	g_return_if_fail (min != NULL && max != NULL);

	piece_box (self, lrg_building_destruction_get_piece (self, lrg_building_def_get_id (definition)), definition,
	           x, y, rotation, level, min, max);
}

/* ==========================================================================
 * Public API: pieces, definitions, grids
 * ========================================================================== */

gboolean
lrg_building_destruction_set_piece (LrgBuildingDestruction  *self,
                                    const gchar             *def_id,
                                    const LrgBuildingPiece  *piece,
                                    GError                 **error)
{
	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), FALSE);
	g_return_val_if_fail (def_id != NULL, FALSE);

	if (piece == NULL)
	{
		g_hash_table_remove (self->piece_defs, def_id);
		return TRUE;
	}
	if (!check_piece (self, piece, error))
		return FALSE;
	g_hash_table_insert (self->piece_defs, g_strdup (def_id), lrg_building_piece_copy (piece));
	return TRUE;
}

const LrgBuildingPiece *
lrg_building_destruction_get_piece (LrgBuildingDestruction *self,
                                    const gchar            *def_id)
{
	const LrgBuildingPiece *piece = NULL;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), NULL);

	if (def_id != NULL)
		piece = g_hash_table_lookup (self->piece_defs, def_id);
	return piece != NULL ? piece : self->default_piece;
}

gboolean
lrg_building_destruction_set_default_piece (LrgBuildingDestruction  *self,
                                            const LrgBuildingPiece  *piece,
                                            GError                 **error)
{
	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), FALSE);
	g_return_val_if_fail (piece != NULL, FALSE);

	if (!check_piece (self, piece, error))
		return FALSE;
	lrg_building_piece_free (self->default_piece);
	self->default_piece = lrg_building_piece_copy (piece);
	return TRUE;
}

const LrgBuildingPiece *
lrg_building_destruction_get_default_piece (LrgBuildingDestruction *self)
{
	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), NULL);
	return self->default_piece;
}

void
lrg_building_destruction_add_def (LrgBuildingDestruction *self,
                                  LrgBuildingDef         *definition)
{
	const gchar *id;

	g_return_if_fail (LRG_IS_BUILDING_DESTRUCTION (self));
	g_return_if_fail (LRG_IS_BUILDING_DEF (definition));

	id = lrg_building_def_get_id (definition);
	g_return_if_fail (id != NULL);
	if (g_hash_table_lookup (self->defs, id) != definition)
		g_hash_table_insert (self->defs, g_strdup (id), g_object_ref (definition));
}

LrgBuildingDef *
lrg_building_destruction_lookup_def (LrgBuildingDestruction *self,
                                     const gchar            *def_id)
{
	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), NULL);
	return def_id != NULL ? g_hash_table_lookup (self->defs, def_id) : NULL;
}

gboolean
lrg_building_destruction_add_grid (LrgBuildingDestruction  *self,
                                   LrgBuildGrid            *grid,
                                   guint                    level,
                                   GError                 **error)
{
	Level *l;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), FALSE);
	g_return_val_if_fail (LRG_IS_BUILD_GRID (grid), FALSE);

	l = find_level (self, level);
	if ((l != NULL && l->grid != NULL) || find_level_of_grid (self, grid) != NULL)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE,
		             "Level %u has a grid already, or the grid has a level", level);
		return FALSE;
	}
	l = ensure_level (self, level);
	l->grid = g_object_ref (grid);
	l->placed_id = g_signal_connect (grid, "building-placed", G_CALLBACK (on_building_placed), self);
	l->removed_id = g_signal_connect (grid, "building-removed", G_CALLBACK (on_building_removed), self);
	return TRUE;
}

LrgBuildGrid *
lrg_building_destruction_get_grid (LrgBuildingDestruction *self,
                                   guint                   level)
{
	Level *l;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), NULL);

	l = find_level (self, level);
	return l != NULL ? l->grid : NULL;
}

gboolean
lrg_building_destruction_remove_grid (LrgBuildingDestruction *self,
                                      guint                   level)
{
	Level *l;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), FALSE);

	l = find_level (self, level);
	if (l == NULL || l->grid == NULL)
		return FALSE;
	level_unfollow (l);
	return TRUE;
}

/* ==========================================================================
 * Public API: placing and removing
 * ========================================================================== */

gboolean
lrg_building_destruction_add_instance (LrgBuildingDestruction  *self,
                                       LrgBuildingInstance     *instance,
                                       guint                    level,
                                       GError                 **error)
{
	LrgBuildingDef   *def;
	g_autofree gchar *name = NULL;
	Piece            *piece;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), FALSE);
	g_return_val_if_fail (LRG_IS_BUILDING_INSTANCE (instance), FALSE);

	def = lrg_building_instance_get_definition (instance);
	g_return_val_if_fail (LRG_IS_BUILDING_DEF (def), FALSE);

	name = member_name (level, lrg_building_instance_get_grid_x (instance),
	                    lrg_building_instance_get_grid_y (instance), lrg_building_def_get_id (def));
	if (g_hash_table_contains (self->by_instance, instance) || g_hash_table_contains (self->by_name, name))
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE,
		             "Piece '%s' is placed already", name);
		return FALSE;
	}

	/* the record: position and rotation are read now, so a building
	 * that is moved later does not move its piece */
	piece = g_new0 (Piece, 1);
	piece->instance = g_object_ref (instance);
	piece->def = g_object_ref (def);
	piece->level = level;
	piece->x = lrg_building_instance_get_grid_x (instance);
	piece->y = lrg_building_instance_get_grid_y (instance);
	piece->rotation = lrg_building_instance_get_rotation (instance);
	piece->name = g_steal_pointer (&name);
	piece_box (self, lrg_building_destruction_get_piece (self, lrg_building_def_get_id (def)), def, piece->x,
	           piece->y, piece->rotation, level, piece->min, piece->max);

	g_ptr_array_add (self->pieces, piece);
	g_hash_table_insert (self->by_instance, instance, piece);
	g_hash_table_insert (self->by_name, piece->name, piece);
	lrg_building_destruction_add_def (self, def);
	/* the spot is taken, and what it can hold up is there */
	self->placements_stale = TRUE;
	return TRUE;
}

gboolean
lrg_building_destruction_remove_instance (LrgBuildingDestruction *self,
                                          LrgBuildingInstance    *instance)
{
	Piece *piece;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), FALSE);

	if (instance == NULL || self->by_instance == NULL)
		return FALSE;
	piece = g_hash_table_lookup (self->by_instance, instance);
	if (piece == NULL)
		return FALSE;
	leave_piece (self, piece);
	forget_piece (self, piece);
	return TRUE;
}

gboolean
lrg_building_destruction_has_instance (LrgBuildingDestruction *self,
                                       LrgBuildingInstance    *instance)
{
	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), FALSE);
	return instance != NULL && g_hash_table_contains (self->by_instance, instance);
}

gboolean
lrg_building_destruction_is_joined (LrgBuildingDestruction *self,
                                    LrgBuildingInstance    *instance)
{
	Piece *piece;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), FALSE);

	piece = instance != NULL ? g_hash_table_lookup (self->by_instance, instance) : NULL;
	return piece != NULL && piece->joined;
}

gboolean
lrg_building_destruction_get_instance_level (LrgBuildingDestruction *self,
                                             LrgBuildingInstance    *instance,
                                             guint                  *level)
{
	Piece *piece;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), FALSE);

	piece = instance != NULL ? g_hash_table_lookup (self->by_instance, instance) : NULL;
	if (piece == NULL)
		return FALSE;
	if (level != NULL)
		*level = piece->level;
	return TRUE;
}

const gchar *
lrg_building_destruction_get_member_name (LrgBuildingDestruction *self,
                                          LrgBuildingInstance    *instance)
{
	Piece *piece;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), NULL);

	piece = instance != NULL ? g_hash_table_lookup (self->by_instance, instance) : NULL;
	return piece != NULL ? piece->name : NULL;
}

LrgBuildingInstance *
lrg_building_destruction_lookup_instance (LrgBuildingDestruction *self,
                                          const gchar            *member_name)
{
	Piece *piece;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), NULL);

	piece = member_name != NULL ? g_hash_table_lookup (self->by_name, member_name) : NULL;
	return piece != NULL ? piece->instance : NULL;
}

guint
lrg_building_destruction_get_piece_count (LrgBuildingDestruction *self)
{
	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), 0);
	return self->pieces->len;
}

guint
lrg_building_destruction_get_pending_count (LrgBuildingDestruction *self)
{
	guint n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), 0);

	for (i = 0; i < self->pieces->len; i++)
		if (!((Piece *) g_ptr_array_index (self->pieces, i))->joined)
			n++;
	return n;
}

/* ==========================================================================
 * Public API: the fixed step
 * ========================================================================== */

void
lrg_building_destruction_set_max_joins_per_step (LrgBuildingDestruction *self,
                                                 guint                   max_joins)
{
	g_return_if_fail (LRG_IS_BUILDING_DESTRUCTION (self));

	if (self->max_joins == max_joins)
		return;
	self->max_joins = max_joins;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_MAX_JOINS_PER_STEP]);
}

guint
lrg_building_destruction_get_max_joins_per_step (LrgBuildingDestruction *self)
{
	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), 0);
	return self->max_joins;
}

void
lrg_building_destruction_set_collapse_threshold (LrgBuildingDestruction *self,
                                                 gdouble                 threshold)
{
	g_return_if_fail (LRG_IS_BUILDING_DESTRUCTION (self));
	g_return_if_fail (threshold >= 0.0 && threshold <= 1.0);

	if (self->collapse_threshold == threshold)
		return;
	self->collapse_threshold = threshold;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_COLLAPSE_THRESHOLD]);
}

gdouble
lrg_building_destruction_get_collapse_threshold (LrgBuildingDestruction *self)
{
	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), 0.0);
	return self->collapse_threshold;
}

/* join_queued:
 * Joins up to @limit queued pieces (0: all), front of the queue first.
 * Signal handlers may place or remove pieces while this runs, so the
 * queue is searched again after every join instead of walked by index. */
static guint
join_queued (LrgBuildingDestruction *self,
             guint                   limit)
{
	guint joined = 0;

	while (limit == 0 || joined < limit)
	{
		g_autoptr(LrgBuildingInstance) instance = NULL;
		g_autoptr(GError)              error = NULL;
		Piece                         *piece = NULL;
		guint                          i;

		for (i = 0; i < self->pieces->len; i++)
		{
			Piece *p = g_ptr_array_index (self->pieces, i);

			if (!p->joined)
			{
				piece = p;
				break;
			}
		}
		if (piece == NULL)
			break;

		instance = g_object_ref (piece->instance);
		if (!join_piece (self, piece, &error))
		{
			/* a piece that cannot be built (a material or a size
			 * changed under it) is no piece; the queue moves on */
			lrg_debug (LRG_LOG_DOMAIN_BUILDING, "Piece '%s' could not join: %s", piece->name, error->message);
			forget_piece (self, piece);
			continue;
		}
		joined++;
		g_signal_emit (self, signals[SIGNAL_PIECE_JOINED], 0, instance);
	}
	return joined;
}

guint
lrg_building_destruction_step (LrgBuildingDestruction *self)
{
	g_autoptr(GPtrArray) fallen = NULL;
	guint                joined;
	guint                i;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), 0);

	/* 1. what was destroyed since the last step. The structure says
	 * which members changed (its update emits member-state-changed; the
	 * handler above marks the pieces none of whose chunks stands), so
	 * no chunk is read here for a piece nothing happened to. With a
	 * collapse threshold the integrity of every joined piece is asked
	 * as well: the structure keeps it per member, so that costs a
	 * lookup per piece and a pass over the chunks of the pieces that
	 * changed. The destroyed pieces are collected first (with a
	 * reference each), in placement order, and handled after: a
	 * piece-destroyed handler may place, remove or repair pieces. */
	if (self->in_world)
	{
		lrg_destructible_structure_update (self->structure);
		if (self->fallen_count > 0 || self->collapse_threshold > 0.0)
		{
			for (i = 0; i < self->pieces->len; i++)
			{
				Piece *piece = g_ptr_array_index (self->pieces, i);

				if (!piece->joined)
					continue;
				if (piece->fallen ||
				    (self->collapse_threshold > 0.0 &&
				     lrg_destructible_structure_get_member_integrity (self->structure, piece->name) <=
				     self->collapse_threshold))
				{
					if (fallen == NULL)
						fallen = g_ptr_array_new_with_free_func (g_object_unref);
					g_ptr_array_add (fallen, g_object_ref (piece->instance));
				}
			}
		}
		for (i = 0; fallen != NULL && i < fallen->len; i++)
		{
			Piece *piece = g_hash_table_lookup (self->by_instance, g_ptr_array_index (fallen, i));

			/* still a joined piece that is down (an earlier handler
			 * may have removed or repaired it) */
			if (piece != NULL && piece->joined &&
			    (piece->fallen ||
			     (self->collapse_threshold > 0.0 &&
			      lrg_destructible_structure_get_member_integrity (self->structure, piece->name) <=
			      self->collapse_threshold)))
				destroy_piece (self, piece);
		}
	}

	/* 2. the join queue, within the budget */
	joined = join_queued (self, self->max_joins);

	/* 3. placement ghosts over spots whose support changed */
	revalidate_placements (self);
	return joined;
}

guint
lrg_building_destruction_flush (LrgBuildingDestruction *self)
{
	guint joined;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), 0);

	joined = join_queued (self, 0);
	revalidate_placements (self);
	return joined;
}

/* ==========================================================================
 * Public API: damage, repair, support
 * ========================================================================== */

gdouble
lrg_building_destruction_get_integrity (LrgBuildingDestruction *self,
                                        LrgBuildingInstance    *instance)
{
	Piece *piece;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), 0.0);

	piece = instance != NULL ? g_hash_table_lookup (self->by_instance, instance) : NULL;
	if (piece == NULL)
		return 0.0;
	/* a queued piece has not been built yet: whole */
	if (!piece->joined)
		return 1.0;
	/* the structure keeps it per member: no chunk is read unless the
	 * piece changed since it was last asked */
	return lrg_destructible_structure_get_member_integrity (self->structure, piece->name);
}

gboolean
lrg_building_destruction_repair (LrgBuildingDestruction  *self,
                                 LrgBuildingInstance     *instance,
                                 GError                 **error)
{
	Piece *piece;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), FALSE);

	piece = instance != NULL ? g_hash_table_lookup (self->by_instance, instance) : NULL;
	if (piece == NULL)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND,
		                     "The building is not a piece of this structure");
		return FALSE;
	}
	if (!piece->joined)
		return TRUE;

	/* the member is restored in place: the same part and chunks, whole,
	 * its debris removed, bonded to what stands now. No member joins or
	 * leaves, so the log (and with it the saved piece list) does not
	 * change and the mesh gains no part, however often a base is
	 * repaired. */
	if (!lrg_destructible_structure_restore_member (self->structure, piece->name, error))
		return FALSE;
	/* a piece that was down but not taken out yet stands again */
	if (piece->fallen)
	{
		piece->fallen = FALSE;
		self->fallen_count--;
	}
	g_signal_emit (self, signals[SIGNAL_PIECE_REPAIRED], 0, instance);
	return TRUE;
}

/* placement_check:
 * The LrgPlacementCheck of a bound placement system: the support rule
 * for the system's level. */
static gboolean
placement_check (LrgBuildingDef *definition,
                 gint            grid_x,
                 gint            grid_y,
                 LrgRotation     rotation,
                 gpointer        user_data)
{
	PlacementBinding                 *binding = user_data;
	g_autoptr(LrgBuildingDestruction) self = g_weak_ref_get (&binding->bridge);

	/* the bridge is gone: no rule */
	if (self == NULL)
		return TRUE;
	return lrg_building_destruction_can_place_supported (self, definition, grid_x, grid_y, rotation, binding->level);
}

static void
placement_binding_free (gpointer data)
{
	PlacementBinding *binding = data;

	g_weak_ref_clear (&binding->bridge);
	g_free (binding);
}

/* find_placement:
 * The index of @system in the bound list, or the list's length. */
static guint
find_placement (LrgBuildingDestruction *self,
                LrgPlacementSystem     *system)
{
	guint i;

	for (i = 0; i < self->placements->len; i++)
	{
		g_autoptr(LrgPlacementSystem) bound = g_weak_ref_get (g_ptr_array_index (self->placements, i));

		if (bound == system)
			break;
	}
	return i;
}

void
lrg_building_destruction_bind_placement (LrgBuildingDestruction *self,
                                         LrgPlacementSystem     *system,
                                         guint                   level)
{
	PlacementBinding *binding;

	g_return_if_fail (LRG_IS_BUILDING_DESTRUCTION (self));
	g_return_if_fail (LRG_IS_PLACEMENT_SYSTEM (system));

	binding = g_new0 (PlacementBinding, 1);
	g_weak_ref_init (&binding->bridge, self);
	binding->level = level;
	/* replaces a check the system had (also an earlier binding: its
	 * data is freed by the system) and works validity out at once */
	lrg_placement_system_set_placement_check (system, placement_check, binding, placement_binding_free);

	if (find_placement (self, system) == self->placements->len)
	{
		GWeakRef *ref = g_new0 (GWeakRef, 1);

		g_weak_ref_init (ref, system);
		g_ptr_array_add (self->placements, ref);
	}
}

gboolean
lrg_building_destruction_unbind_placement (LrgBuildingDestruction *self,
                                           LrgPlacementSystem     *system)
{
	guint i;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), FALSE);
	g_return_val_if_fail (LRG_IS_PLACEMENT_SYSTEM (system), FALSE);

	i = find_placement (self, system);
	if (i == self->placements->len)
		return FALSE;
	g_ptr_array_remove_index (self->placements, i);
	lrg_placement_system_set_placement_check (system, NULL, NULL, NULL);
	return TRUE;
}

gboolean
lrg_building_destruction_can_place_supported (LrgBuildingDestruction *self,
                                              LrgBuildingDef         *definition,
                                              gint                    x,
                                              gint                    y,
                                              LrgRotation             rotation,
                                              guint                   level)
{
	const LrgBuildingPiece *cfg;
	LrgDestructibleMesh    *mesh;
	gdouble                 min[3];
	gdouble                 max[3];
	gdouble                 bond_tol = 0.01;
	gdouble                 anchor_tol = 0.02;
	gboolean                supported;
	guint                   i;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), FALSE);
	g_return_val_if_fail (LRG_IS_BUILDING_DEF (definition), FALSE);

	cfg = lrg_building_destruction_get_piece (self, lrg_building_def_get_id (definition));
	mesh = lrg_destructible_structure_get_mesh (self->structure);
	g_object_get (mesh, "bond-tolerance", &bond_tol, "anchor-tolerance", &anchor_tol, NULL);
	piece_box (self, cfg, definition, x, y, rotation, level, min, max);

	/* the ground holds what stands on it (the mesh anchors chunks whose
	 * bottom is within its anchor tolerance of the ground), and an
	 * anchored piece holds itself */
	supported = cfg->anchored || min[1] <= self->origin[1] + anchor_tol;

	for (i = 0; i < self->pieces->len; i++)
	{
		Piece *piece = g_ptr_array_index (self->pieces, i);
		guint  inside = 0;   /* axes on which the boxes overlap */
		guint  touching = 0; /* axes on which their faces meet */
		guint  a;

		/* per axis: how far the two boxes reach into each other.
		 * More than the bond tolerance: they overlap there; within it
		 * (either way): their faces meet; less: they are apart. */
		for (a = 0; a < 3; a++)
		{
			gdouble reach = MIN (max[a], piece->max[a]) - MAX (min[a], piece->min[a]);

			if (reach > bond_tol)
				inside++;
			else if (reach >= -bond_tol)
				touching++;
		}
		/* overlapping on all three axes: the space is taken */
		if (inside == 3)
			return FALSE;
		/* faces meeting on one axis and overlapping on the other two:
		 * a contact with area, which the mesh bonds. Edge and corner
		 * contacts (two or three touching axes) carry nothing. */
		if (inside == 2 && touching == 1)
			supported = TRUE;
	}
	return supported;
}

/* ==========================================================================
 * Public API: state
 * ========================================================================== */

/* little-endian writers */
static void
put_u32 (GByteArray *out,
         guint32     v)
{
	guint8 b[4];

	b[0] = (guint8) (v & 0xff);
	b[1] = (guint8) ((v >> 8) & 0xff);
	b[2] = (guint8) ((v >> 16) & 0xff);
	b[3] = (guint8) ((v >> 24) & 0xff);
	g_byte_array_append (out, b, 4);
}

static void
put_add (GByteArray  *out,
         guint        level,
         gint         x,
         gint         y,
         guint        rotation,
         const gchar *def_id)
{
	guint8 kind = OP_ADD;
	gsize  len = strlen (def_id);

	g_byte_array_append (out, &kind, 1);
	put_u32 (out, (guint32) level);
	put_u32 (out, (guint32) x);
	put_u32 (out, (guint32) y);
	put_u32 (out, (guint32) rotation);
	put_u32 (out, (guint32) len);
	g_byte_array_append (out, (const guint8 *) def_id, (guint) len);
}

GBytes *
lrg_building_destruction_save (LrgBuildingDestruction *self)
{
	GByteArray *out;
	guint       pending;
	guint       i;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), NULL);

	/* header: magic, version, number of operations; then the log as it
	 * happened, then the queue as joins that are about to happen */
	pending = lrg_building_destruction_get_pending_count (self);
	out = g_byte_array_new ();
	put_u32 (out, SAVE_MAGIC);
	put_u32 (out, SAVE_VERSION);
	put_u32 (out, (guint32) (self->log->len + pending));

	for (i = 0; i < self->log->len; i++)
	{
		const Op *op = &g_array_index (self->log, Op, i);

		if (op->kind == OP_ADD)
			put_add (out, op->level, op->x, op->y, op->rotation, op->def_id);
		else
		{
			guint8 kind = OP_REMOVE;

			g_byte_array_append (out, &kind, 1);
			put_u32 (out, (guint32) op->target);
		}
	}
	for (i = 0; i < self->pieces->len; i++)
	{
		Piece *piece = g_ptr_array_index (self->pieces, i);

		if (!piece->joined)
			put_add (out, piece->level, piece->x, piece->y, (guint) piece->rotation,
			         lrg_building_def_get_id (piece->def));
	}
	return g_byte_array_free_to_bytes (out);
}

/* a reader over the saved bytes */
typedef struct
{
	const guint8 *data;
	gsize         size;
	gsize         pos;
} Reader;

static gboolean
get_u32 (Reader  *r,
         guint32 *v)
{
	if (r->size - r->pos < 4)
		return FALSE;
	*v = (guint32) r->data[r->pos] | ((guint32) r->data[r->pos + 1] << 8) |
	     ((guint32) r->data[r->pos + 2] << 16) | ((guint32) r->data[r->pos + 3] << 24);
	r->pos += 4;
	return TRUE;
}

static gboolean
corrupt (GError      **error,
         const gchar  *what)
{
	g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT, "Saved pieces are corrupt: %s", what);
	return FALSE;
}

/* parse_ops:
 * The bytes as operations, checked for form only (sizes, kinds,
 * rotations, UTF-8 ids, no bytes left over). */
static gboolean
parse_ops (GBytes  *bytes,
           GArray  *ops,
           GError **error)
{
	Reader  r;
	guint32 magic = 0;
	guint32 version = 0;
	guint32 count = 0;
	guint32 i;

	r.data = g_bytes_get_data (bytes, &r.size);
	r.pos = 0;
	if (!get_u32 (&r, &magic) || magic != SAVE_MAGIC)
		return corrupt (error, "not a piece list");
	if (!get_u32 (&r, &version))
		return corrupt (error, "truncated header");
	if (version != SAVE_VERSION)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_VERSION,
		             "Saved pieces have format version %u, this build reads %u", version, SAVE_VERSION);
		return FALSE;
	}
	if (!get_u32 (&r, &count))
		return corrupt (error, "truncated header");
	/* every operation takes at least five bytes: a count the bytes
	 * cannot hold is refused before anything is allocated for it */
	if ((gsize) count > (r.size - r.pos) / 5)
		return corrupt (error, "more operations than bytes");

	for (i = 0; i < count; i++)
	{
		Op      op;
		guint32 v[5];
		guint   k;

		memset (&op, 0, sizeof op);
		if (r.pos >= r.size)
			return corrupt (error, "truncated operation");
		op.kind = r.data[r.pos++];
		if (op.kind == OP_REMOVE)
		{
			if (!get_u32 (&r, &v[0]))
				return corrupt (error, "truncated operation");
			op.target = v[0];
		}
		else if (op.kind == OP_ADD)
		{
			for (k = 0; k < 5; k++)
				if (!get_u32 (&r, &v[k]))
					return corrupt (error, "truncated operation");
			if (v[3] != 0 && v[3] != 90 && v[3] != 180 && v[3] != 270)
				return corrupt (error, "a rotation that is none");
			if (v[4] == 0 || (gsize) v[4] > r.size - r.pos)
				return corrupt (error, "a definition id that does not fit");
			if (!g_utf8_validate ((const gchar *) r.data + r.pos, (gssize) v[4], NULL) ||
			    memchr (r.data + r.pos, 0, v[4]) != NULL)
				return corrupt (error, "a definition id that is not text");
			op.level = v[0];
			op.x = (gint) v[1];
			op.y = (gint) v[2];
			op.rotation = v[3];
			op.def_id = g_strndup ((const gchar *) r.data + r.pos, v[4]);
			r.pos += v[4];
		}
		else
			return corrupt (error, "an unknown operation");
		g_array_append_val (ops, op);
	}
	if (r.pos != r.size)
		return corrupt (error, "bytes after the last operation");
	return TRUE;
}

/* footprint_cells:
 * Calls @mark for every cell key of a footprint; the keys are
 * "level:x:y" strings of a set that simulates the grids. With @test
 * the set is only read: FALSE when a cell is taken. */
static gboolean
footprint_cells (GHashTable     *taken,
                 guint           level,
                 gint            x,
                 gint            y,
                 gint            w,
                 gint            h,
                 gint            mode) /* 0 test, 1 take, 2 release */
{
	gint cx;
	gint cy;

	for (cy = y; cy < y + h; cy++)
	{
		for (cx = x; cx < x + w; cx++)
		{
			gchar *key = g_strdup_printf ("%u:%d:%d", level, cx, cy);

			if (mode == 0)
			{
				gboolean hit = g_hash_table_contains (taken, key);

				g_free (key);
				if (hit)
					return FALSE;
			}
			else if (mode == 1)
				g_hash_table_add (taken, key);
			else
			{
				g_hash_table_remove (taken, key);
				g_free (key);
			}
		}
	}
	return TRUE;
}

/* check_ops:
 * Replays the operations on paper: every definition and level is
 * known, every footprint lies on free, buildable cells of its grid at
 * the moment it is placed, every REMOVE names an earlier ADD that still
 * stands. Fills @alive (one gboolean per operation: an ADD whose member
 * still stands at the end). Changes nothing in the bridge. */
static gboolean
check_ops (LrgBuildingDestruction  *self,
           GArray                  *ops,
           GArray                  *alive,
           GError                 **error)
{
	g_autoptr(GHashTable) taken = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	guint                 i;

	g_array_set_size (alive, ops->len);
	for (i = 0; i < ops->len; i++)
	{
		const Op *op = &g_array_index (ops, Op, i);

		g_array_index (alive, gboolean, i) = FALSE;
		if (op->kind == OP_ADD)
		{
			LrgBuildingDef *def = g_hash_table_lookup (self->defs, op->def_id);
			Level          *l = find_level (self, op->level);
			gint            w;
			gint            h;
			gint            cx;
			gint            cy;

			if (def == NULL)
			{
				g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND,
				             "Saved pieces use the unknown building definition '%s'", op->def_id);
				return FALSE;
			}
			if (l == NULL || l->grid == NULL)
			{
				g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND,
				             "Saved pieces use level %u, which has no grid", op->level);
				return FALSE;
			}
			rotated_footprint (def, (LrgRotation) op->rotation, &w, &h);
			/* coordinates far outside any grid would overflow x + w */
			if (op->x < 0 || op->y < 0 || op->x > G_MAXINT - w || op->y > G_MAXINT - h)
				return corrupt (error, "a piece outside its grid");
			for (cy = op->y; cy < op->y + h; cy++)
			{
				for (cx = op->x; cx < op->x + w; cx++)
				{
					if (!lrg_build_grid_is_valid_cell (l->grid, cx, cy))
						return corrupt (error, "a piece outside its grid");
					if (lrg_build_grid_is_blocked (l->grid, cx, cy) ||
					    (lrg_build_grid_get_terrain (l->grid, cx, cy) &
					     lrg_building_def_get_buildable_on (def)) == 0)
					{
						g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_FAILED,
						             "Cell (%d, %d) of level %u cannot take '%s'", cx, cy, op->level,
						             op->def_id);
						return FALSE;
					}
				}
			}
			if (!footprint_cells (taken, op->level, op->x, op->y, w, h, 0))
				return corrupt (error, "two pieces on one cell");
			footprint_cells (taken, op->level, op->x, op->y, w, h, 1);
			g_array_index (alive, gboolean, i) = TRUE;
		}
		else
		{
			const Op       *target;
			LrgBuildingDef *def;
			gint            w;
			gint            h;

			if (op->target >= i || g_array_index (ops, Op, op->target).kind != OP_ADD ||
			    !g_array_index (alive, gboolean, op->target))
				return corrupt (error, "a piece that left without having joined");
			target = &g_array_index (ops, Op, op->target);
			def = g_hash_table_lookup (self->defs, target->def_id);
			rotated_footprint (def, (LrgRotation) target->rotation, &w, &h);
			footprint_cells (taken, target->level, target->x, target->y, w, h, 2);
			g_array_index (alive, gboolean, op->target) = FALSE;
		}
	}
	return TRUE;
}

/* unref_if_set:
 * The free function of an array of objects with holes. */
static void
unref_if_set (gpointer object)
{
	if (object != NULL)
		g_object_unref (object);
}

gboolean
lrg_building_destruction_load (LrgBuildingDestruction  *self,
                               GBytes                  *bytes,
                               GError                 **error)
{
	g_autoptr(GArray)    ops = NULL;
	g_autoptr(GArray)    alive = NULL;
	g_autoptr(GPtrArray) instances = NULL;  /* per operation, NULL unless alive */
	gboolean             ok = TRUE;
	guint                i;

	g_return_val_if_fail (LRG_IS_BUILDING_DESTRUCTION (self), FALSE);
	g_return_val_if_fail (bytes != NULL, FALSE);

	/* part indices must come out as saved: only a structure that never
	 * had a member can be rebuilt */
	if (self->pieces->len != 0 || self->log->len != 0 ||
	    lrg_destructible_mesh_get_part_count (lrg_destructible_structure_get_mesh (self->structure)) != 0)
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "Pieces load into a fresh bridge only");
		return FALSE;
	}

	/* 1. read and check everything; nothing has changed yet */
	ops = g_array_new (FALSE, TRUE, sizeof (Op));
	g_array_set_clear_func (ops, (GDestroyNotify) op_clear);
	alive = g_array_new (FALSE, TRUE, sizeof (gboolean));
	if (!parse_ops (bytes, ops, error) || !check_ops (self, ops, alive, error))
		return FALSE;
	if (ops->len != 0 && !self->in_world &&
	    lrg_destruction_world_lookup (self->world, self->structure_id) != NULL)
	{
		g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_DUPLICATE,
		             "The destruction world has a destructible '%s' already", self->structure_id);
		return FALSE;
	}

	/* 2. the buildings that stand at the end go onto their grids. A
	 * grid can still refuse one (a building of the game's on the cell,
	 * a definition's can_build()): then the placements made are undone
	 * and nothing has changed. The grid is asked first, because
	 * lrg_build_grid_place_building() warns when it refuses. */
	self->loading = TRUE;
	instances = g_ptr_array_new_with_free_func (unref_if_set);
	g_ptr_array_set_size (instances, (gint) ops->len);
	for (i = 0; ok && i < ops->len; i++)
	{
		const Op            *op = &g_array_index (ops, Op, i);
		LrgBuildingDef      *def;
		LrgBuildGrid        *grid;
		LrgBuildingInstance *instance;

		if (!g_array_index (alive, gboolean, i))
			continue;
		def = g_hash_table_lookup (self->defs, op->def_id);
		grid = level_grid (self, op->level);
		if (grid == NULL || !lrg_build_grid_can_place (grid, def, op->x, op->y, (LrgRotation) op->rotation))
		{
			g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_FAILED,
			             "The grid of level %u refuses '%s' at (%d, %d)", op->level, op->def_id, op->x, op->y);
			ok = FALSE;
			break;
		}
		instance = lrg_building_instance_new (def, op->x, op->y);
		lrg_building_instance_set_rotation (instance, (LrgRotation) op->rotation);
		g_ptr_array_index (instances, i) = instance;
		if (!lrg_build_grid_place_building (grid, instance))
		{
			/* not on the grid: nothing of it to undo */
			g_clear_object (&g_ptr_array_index (instances, i));
			g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_FAILED,
			             "The grid of level %u refuses '%s' at (%d, %d)", op->level, op->def_id, op->x, op->y);
			ok = FALSE;
			break;
		}
	}
	if (!ok)
	{
		guint placed_until = i;

		for (i = 0; i < placed_until; i++)
		{
			LrgBuildingInstance *instance = g_ptr_array_index (instances, i);
			const Op            *op = &g_array_index (ops, Op, i);

			LrgBuildGrid        *grid = level_grid (self, op->level);

			if (instance != NULL && grid != NULL)
				lrg_build_grid_remove_building (grid, instance);
		}
		self->loading = FALSE;
		return FALSE;
	}

	/* 3. replay the members in the saved order. Members that left are
	 * added and removed again, so that every part and chunk gets the
	 * index it had. */
	for (i = 0; ok && i < ops->len; i++)
	{
		const Op *op = &g_array_index (ops, Op, i);

		if (op->kind == OP_ADD)
		{
			LrgBuildingDef   *def = g_hash_table_lookup (self->defs, op->def_id);
			g_autofree gchar *name = member_name (op->level, op->x, op->y, op->def_id);
			gdouble           min[3];
			gdouble           max[3];

			if (!join_member (self, name, def, op->x, op->y, (LrgRotation) op->rotation, op->level, min, max,
			                  error))
			{
				ok = FALSE;
				break;
			}
			log_add (self, op->level, op->x, op->y, (LrgRotation) op->rotation, op->def_id);
			if (g_array_index (alive, gboolean, i))
			{
				Piece *piece = g_new0 (Piece, 1);

				piece->instance = g_object_ref (g_ptr_array_index (instances, i));
				piece->def = g_object_ref (def);
				piece->name = g_steal_pointer (&name);
				piece->level = op->level;
				piece->x = op->x;
				piece->y = op->y;
				piece->rotation = (LrgRotation) op->rotation;
				memcpy (piece->min, min, sizeof min);
				memcpy (piece->max, max, sizeof max);
				piece->joined = TRUE;
				piece->op = i;
				g_ptr_array_add (self->pieces, piece);
				g_hash_table_insert (self->by_instance, piece->instance, piece);
				g_hash_table_insert (self->by_name, piece->name, piece);
			}
		}
		else
		{
			const Op         *target = &g_array_index (ops, Op, op->target);
			g_autofree gchar *name = member_name (target->level, target->x, target->y, target->def_id);

			lrg_destructible_structure_remove_member (self->structure, name);
			log_remove (self, op->target);
		}
	}
	self->loading = FALSE;

	if (!ok)
	{
		/* a member could not be built although everything checked out
		 * (a piece whose box has no size, a fracture that fails): the
		 * buildings leave their grids and the pieces are forgotten.
		 * The structure keeps the removed parts of what was replayed,
		 * so the bridge is no longer fresh. */
		for (i = 0; i < instances->len; i++)
		{
			LrgBuildingInstance *instance = g_ptr_array_index (instances, i);
			Piece               *piece = instance != NULL ? g_hash_table_lookup (self->by_instance, instance) : NULL;
			LrgBuildGrid        *grid;

			if (piece != NULL)
			{
				leave_piece (self, piece);
				forget_piece (self, piece);
			}
			grid = level_grid (self, g_array_index (ops, Op, i).level);
			if (instance != NULL && grid != NULL)
				lrg_build_grid_remove_building (grid, instance);
		}
		return FALSE;
	}

	/* the pieces that stand: tell the game, in order (from a copy of
	 * the list: handlers may change it) */
	{
		g_autoptr(GPtrArray) joined = g_ptr_array_new_with_free_func (g_object_unref);

		for (i = 0; i < self->pieces->len; i++)
			g_ptr_array_add (joined, g_object_ref (((Piece *) g_ptr_array_index (self->pieces, i))->instance));
		for (i = 0; i < joined->len; i++)
			g_signal_emit (self, signals[SIGNAL_PIECE_JOINED], 0, g_ptr_array_index (joined, i));
	}
	self->placements_stale = TRUE;
	revalidate_placements (self);
	return TRUE;
}
