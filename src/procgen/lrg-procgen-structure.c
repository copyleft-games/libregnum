/* lrg-procgen-structure.c - Destructible structures from procgen grids
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Grid cells to boxes to a standing LrgDestructibleMesh, and the seeded
 * building generator on top of it. Everything here is deterministic:
 * the only randomness is an LrgRandomStream seeded by the caller, cells
 * are visited in a fixed order and no libm transcendental is used.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_PROCGEN

#include <math.h>
#include <string.h>

#include "lrg-procgen-structure.h"
#include "../lrg-log.h"
#include "../core/lrg-random-stream.h"
#include "../physics/lrg-fracture.h"

/* how deep the partition split of a storey goes at most */
#define BUILDING_MAX_SPLIT_DEPTH (6)
/* tries for a random outside door before the first fitting place is taken */
#define BUILDING_DOOR_TRIES      (32)
/* stream selector of the building generator ("bldg") */
#define BUILDING_STREAM          (G_GUINT64_CONSTANT (0x626c6467))
/* a cell counts as standing when an attached chunk reaches this far
 * (a fraction of the cell size) into it */
#define WRITE_BACK_INSET         (0.1f)

/* ==========================================================================
 * What a generated mesh remembers (object data on the mesh)
 * ========================================================================== */

typedef struct
{
	gfloat     cell_size;
	gfloat     origin[3];
	GPtrArray *grids;           /* LrgProcgenGrid, one per storey */
	GArray    *parts;           /* LrgProcgenStructurePart, index = mesh part */
	GPtrArray *materials;       /* LrgDestructionMaterial in order of first use */
} StructureInfo;

static void
structure_info_free (gpointer data)
{
	StructureInfo *info = (StructureInfo *) data;

	g_ptr_array_unref (info->grids);
	g_array_unref (info->parts);
	g_ptr_array_unref (info->materials);
	g_free (info);
}

static GQuark
structure_info_quark (void)
{
	return g_quark_from_static_string ("lrg-procgen-structure-info");
}

static StructureInfo *
structure_info_get (LrgDestructibleMesh *mesh)
{
	return (StructureInfo *) g_object_get_qdata (G_OBJECT (mesh), structure_info_quark ());
}

/* ==========================================================================
 * Small helpers
 * ========================================================================== */

/* material_known:
 * Whether @name is one of the built-in material presets. */
static gboolean
material_known (const gchar *name)
{
	const gchar * const *presets = lrg_destruction_material_list_presets ();
	guint                i;

	for (i = 0; presets != NULL && presets[i] != NULL; i++)
	{
		if (g_strcmp0 (presets[i], name) == 0)
			return TRUE;
	}
	return FALSE;
}

/* name_fits:
 * Whether @name is a non-empty string that fits a name field. */
static gboolean
name_fits (const gchar *name)
{
	return name != NULL && name[0] != '\0' && strlen (name) < LRG_PROCGEN_STRUCTURE_NAME_LEN;
}

/* name_terminated:
 * Whether a name field holds a terminated, non-empty string. */
static gboolean
name_terminated (const gchar *field)
{
	return field[0] != '\0' && memchr (field, '\0', LRG_PROCGEN_STRUCTURE_NAME_LEN) != NULL;
}

static gboolean
finite_positive (gdouble v)
{
	return isfinite (v) && v > 0.0;
}

static gboolean
config_error (GError      **error,
              const gchar  *format,
              ...) G_GNUC_PRINTF (2, 3);

/* config_error:
 * Sets LRG_PROCGEN_ERROR_INVALID_CONFIG and returns FALSE. */
static gboolean
config_error (GError      **error,
              const gchar  *format,
              ...)
{
	va_list           args;
	g_autofree gchar *message = NULL;

	va_start (args, format);
	message = g_strdup_vprintf (format, args);
	va_end (args);
	lrg_debug (LRG_LOG_DOMAIN_PROCGEN, "structure: %s", message);
	g_set_error_literal (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_INVALID_CONFIG, message);
	return FALSE;
}

/* ==========================================================================
 * LrgProcgenStructureOptions
 * ========================================================================== */

G_DEFINE_BOXED_TYPE (LrgProcgenStructureOptions, lrg_procgen_structure_options,
                     lrg_procgen_structure_options_copy, lrg_procgen_structure_options_free)

LrgProcgenStructureOptions *
lrg_procgen_structure_options_new (void)
{
	LrgProcgenStructureOptions *self = g_new0 (LrgProcgenStructureOptions, 1);

	lrg_procgen_structure_options_init (self);
	return self;
}

void
lrg_procgen_structure_options_init (LrgProcgenStructureOptions *self)
{
	g_return_if_fail (self != NULL);

	memset (self, 0, sizeof *self);
	self->cell_size = 1.0f;
	self->wall_height = 3.0f;
	self->floor = FALSE;
	self->floor_thickness = 0.2f;
	g_strlcpy (self->floor_material, "concrete", sizeof self->floor_material);
	self->roof = FALSE;
	self->roof_rooms_only = FALSE;
	self->roof_thickness = 0.25f;
	g_strlcpy (self->roof_material, "concrete", sizeof self->roof_material);
	self->max_run = 8;
	self->max_slab_run = 12;
	self->chunk_size = 0.75f;
	self->max_chunks = 48;
	self->hierarchy_depth = 0;
	self->seed = 1;
	self->ground_anchor = TRUE;
	self->strength_scale = 1.0;
	self->prepare = TRUE;
	/* the built-in tags: rock and doors are solid, floors are open */
	lrg_procgen_structure_options_set_wall (self, LRG_PROCGEN_CELL_WALL, "concrete");
	lrg_procgen_structure_options_set_wall (self, LRG_PROCGEN_CELL_DOOR, "wood");
	lrg_procgen_structure_options_set_open (self, LRG_PROCGEN_CELL_FLOOR);
	lrg_procgen_structure_options_set_open (self, LRG_PROCGEN_CELL_CORRIDOR);
}

LrgProcgenStructureOptions *
lrg_procgen_structure_options_copy (const LrgProcgenStructureOptions *self)
{
	g_return_val_if_fail (self != NULL, NULL);

	return (LrgProcgenStructureOptions *) g_memdup2 (self, sizeof *self);
}

void
lrg_procgen_structure_options_free (LrgProcgenStructureOptions *self)
{
	g_free (self);
}

/* rule_slot:
 * The tag's row, or a new one at the end; NULL when the table is full. */
static LrgProcgenStructureRule *
rule_slot (LrgProcgenStructureOptions *self,
           guint8                      tag)
{
	guint i;

	for (i = 0; i < self->n_rules && i < LRG_PROCGEN_STRUCTURE_MAX_RULES; i++)
	{
		if (self->rules[i].tag == tag)
			return &self->rules[i];
	}
	if (self->n_rules >= LRG_PROCGEN_STRUCTURE_MAX_RULES)
		return NULL;
	memset (&self->rules[self->n_rules], 0, sizeof self->rules[0]);
	self->rules[self->n_rules].tag = tag;
	return &self->rules[self->n_rules++];
}

gboolean
lrg_procgen_structure_options_set_wall (LrgProcgenStructureOptions *self,
                                        guint8                      tag,
                                        const gchar                *material)
{
	LrgProcgenStructureRule *rule;

	g_return_val_if_fail (self != NULL, FALSE);

	if (!name_fits (material))
		return FALSE;
	rule = rule_slot (self, tag);
	if (rule == NULL)
		return FALSE;
	rule->role = LRG_PROCGEN_STRUCTURE_ROLE_WALL;
	g_strlcpy (rule->material, material, sizeof rule->material);
	rule->sill = 0.0f;
	rule->lintel = 1.0f;
	return TRUE;
}

gboolean
lrg_procgen_structure_options_set_opening (LrgProcgenStructureOptions *self,
                                           guint8                      tag,
                                           const gchar                *material,
                                           gfloat                      sill,
                                           gfloat                      lintel)
{
	LrgProcgenStructureRule *rule;

	g_return_val_if_fail (self != NULL, FALSE);

	if (!name_fits (material))
		return FALSE;
	if (!isfinite (sill) || !isfinite (lintel) || sill < 0.0f || sill >= lintel || lintel > 1.0f)
		return FALSE;
	rule = rule_slot (self, tag);
	if (rule == NULL)
		return FALSE;
	rule->role = LRG_PROCGEN_STRUCTURE_ROLE_OPENING;
	g_strlcpy (rule->material, material, sizeof rule->material);
	rule->sill = sill;
	rule->lintel = lintel;
	return TRUE;
}

gboolean
lrg_procgen_structure_options_set_open (LrgProcgenStructureOptions *self,
                                        guint8                      tag)
{
	LrgProcgenStructureRule *rule;

	g_return_val_if_fail (self != NULL, FALSE);

	rule = rule_slot (self, tag);
	if (rule == NULL)
		return FALSE;
	rule->role = LRG_PROCGEN_STRUCTURE_ROLE_OPEN;
	rule->material[0] = '\0';
	rule->sill = 0.0f;
	rule->lintel = 1.0f;
	return TRUE;
}

gboolean
lrg_procgen_structure_options_clear_tag (LrgProcgenStructureOptions *self,
                                         guint8                      tag)
{
	guint i;

	g_return_val_if_fail (self != NULL, FALSE);

	for (i = 0; i < self->n_rules && i < LRG_PROCGEN_STRUCTURE_MAX_RULES; i++)
	{
		if (self->rules[i].tag != tag)
			continue;
		/* keep the order of the other rows: it decides nothing by itself
		 * (walls merge by tag), but a stable table is easier to read */
		memmove (&self->rules[i], &self->rules[i + 1], (self->n_rules - i - 1) * sizeof self->rules[0]);
		self->n_rules--;
		return TRUE;
	}
	return FALSE;
}

const LrgProcgenStructureRule *
lrg_procgen_structure_options_get_rule (const LrgProcgenStructureOptions *self,
                                        guint8                            tag)
{
	guint i;

	g_return_val_if_fail (self != NULL, NULL);

	for (i = 0; i < self->n_rules && i < LRG_PROCGEN_STRUCTURE_MAX_RULES; i++)
	{
		if (self->rules[i].tag == tag)
			return &self->rules[i];
	}
	return NULL;
}

gboolean
lrg_procgen_structure_options_validate (const LrgProcgenStructureOptions  *self,
                                        GError                           **error)
{
	gboolean seen[256];
	guint    i;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!finite_positive (self->cell_size))
		return config_error (error, "cell_size must be a positive number");
	if (!finite_positive (self->wall_height))
		return config_error (error, "wall_height must be a positive number");
	for (i = 0; i < 3; i++)
	{
		if (!isfinite (self->origin[i]))
			return config_error (error, "origin must be finite");
	}
	if (self->floor)
	{
		if (!finite_positive (self->floor_thickness) || self->floor_thickness >= self->wall_height)
			return config_error (error, "floor_thickness must be positive and below wall_height");
		if (!name_terminated (self->floor_material) || !material_known (self->floor_material))
			return config_error (error, "floor_material is not a material preset");
	}
	if (self->roof)
	{
		if (!finite_positive (self->roof_thickness))
			return config_error (error, "roof_thickness must be a positive number");
		if (!name_terminated (self->roof_material) || !material_known (self->roof_material))
			return config_error (error, "roof_material is not a material preset");
	}
	if (self->max_run < 1)
		return config_error (error, "max_run must be at least 1");
	if (self->max_slab_run < 1)
		return config_error (error, "max_slab_run must be at least 1");
	if (!isfinite (self->chunk_size) || self->chunk_size < 0.0f)
		return config_error (error, "chunk_size must be 0 or a positive number");
	if (self->max_chunks < 1 || self->max_chunks > LRG_FRACTURE_MAX_CHUNKS)
		return config_error (error, "max_chunks must be 1..%u", LRG_FRACTURE_MAX_CHUNKS);
	if (self->hierarchy_depth > 4)
		return config_error (error, "hierarchy_depth must be at most 4");
	if (!finite_positive (self->strength_scale))
		return config_error (error, "strength_scale must be a positive number");
	if (self->n_rules > LRG_PROCGEN_STRUCTURE_MAX_RULES)
		return config_error (error, "n_rules exceeds the table");

	memset (seen, 0, sizeof seen);
	for (i = 0; i < self->n_rules; i++)
	{
		const LrgProcgenStructureRule *rule = &self->rules[i];

		if (seen[rule->tag])
			return config_error (error, "tag %u is listed twice", (guint) rule->tag);
		seen[rule->tag] = TRUE;
		switch (rule->role)
		{
		case LRG_PROCGEN_STRUCTURE_ROLE_NONE:
		case LRG_PROCGEN_STRUCTURE_ROLE_OPEN:
			break;
		case LRG_PROCGEN_STRUCTURE_ROLE_OPENING:
			if (!isfinite (rule->sill) || !isfinite (rule->lintel) || rule->sill < 0.0f ||
			    rule->sill >= rule->lintel || rule->lintel > 1.0f)
				return config_error (error, "tag %u: sill and lintel must satisfy 0 <= sill < lintel <= 1",
				                     (guint) rule->tag);
			/* a doorway's floor slab lies under its lintel */
			if (self->floor && rule->sill <= 0.0f && rule->lintel < 1.0f &&
			    rule->lintel * self->wall_height <= self->floor_thickness)
				return config_error (error, "tag %u: the lintel is inside the floor slab", (guint) rule->tag);
			/* openings have a material too */
			G_GNUC_FALLTHROUGH;
		case LRG_PROCGEN_STRUCTURE_ROLE_WALL:
			if (!name_terminated (rule->material) || !material_known (rule->material))
				return config_error (error, "tag %u: not a material preset", (guint) rule->tag);
			break;
		default:
			return config_error (error, "tag %u: unknown role", (guint) rule->tag);
		}
	}
	return TRUE;
}

/* ==========================================================================
 * LrgProcgenBuildingOptions
 * ========================================================================== */

G_DEFINE_BOXED_TYPE (LrgProcgenBuildingOptions, lrg_procgen_building_options,
                     lrg_procgen_building_options_copy, lrg_procgen_building_options_free)

LrgProcgenBuildingOptions *
lrg_procgen_building_options_new (void)
{
	LrgProcgenBuildingOptions *self = g_new0 (LrgProcgenBuildingOptions, 1);

	lrg_procgen_building_options_init (self);
	return self;
}

void
lrg_procgen_building_options_init (LrgProcgenBuildingOptions *self)
{
	g_return_if_fail (self != NULL);

	memset (self, 0, sizeof *self);
	self->width = 16;
	self->depth = 12;
	self->storeys = 2;
	self->cell_size = 0.5f;
	self->storey_height = 3.0f;
	self->slab_thickness = 0.25f;
	self->window_chance = 0.6f;
	self->window_width = 2;
	self->window_sill = 0.3f;
	self->window_lintel = 0.8f;
	self->doors = 1;
	self->door_width = 2;
	self->door_lintel = 0.75f;
	self->min_room = 4;
	self->max_span = 10;
	self->roof = TRUE;
	g_strlcpy (self->wall_material, "brick", sizeof self->wall_material);
	g_strlcpy (self->partition_material, "plaster", sizeof self->partition_material);
	g_strlcpy (self->slab_material, "concrete", sizeof self->slab_material);
	g_strlcpy (self->pillar_material, "concrete", sizeof self->pillar_material);
	self->chunk_size = 0.75f;
	self->max_chunks = 48;
	self->hierarchy_depth = 0;
	self->ground_anchor = TRUE;
	self->strength_scale = 1.0;
	self->prepare = TRUE;
}

LrgProcgenBuildingOptions *
lrg_procgen_building_options_copy (const LrgProcgenBuildingOptions *self)
{
	g_return_val_if_fail (self != NULL, NULL);

	return (LrgProcgenBuildingOptions *) g_memdup2 (self, sizeof *self);
}

void
lrg_procgen_building_options_free (LrgProcgenBuildingOptions *self)
{
	g_free (self);
}

gboolean
lrg_procgen_building_options_validate (const LrgProcgenBuildingOptions  *self,
                                       GError                          **error)
{
	guint i;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (self->width < 5 || self->depth < 5)
	{
		lrg_debug (LRG_LOG_DOMAIN_PROCGEN, "building: footprint %ux%u is too small", self->width, self->depth);
		g_set_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_TOO_SMALL,
		             "a building needs a footprint of at least 5 x 5 cells (got %u x %u)", self->width, self->depth);
		return FALSE;
	}
	if (self->width > 256 || self->depth > 256)
		return config_error (error, "the footprint must be at most 256 x 256 cells");
	if (self->storeys < 1 || self->storeys > LRG_PROCGEN_STRUCTURE_MAX_STOREYS)
		return config_error (error, "storeys must be 1..%d", LRG_PROCGEN_STRUCTURE_MAX_STOREYS);
	if (!finite_positive (self->cell_size))
		return config_error (error, "cell_size must be a positive number");
	if (!finite_positive (self->storey_height))
		return config_error (error, "storey_height must be a positive number");
	if (!finite_positive (self->slab_thickness) || self->slab_thickness >= self->storey_height)
		return config_error (error, "slab_thickness must be positive and below storey_height");
	for (i = 0; i < 3; i++)
	{
		if (!isfinite (self->origin[i]))
			return config_error (error, "origin must be finite");
	}
	if (!isfinite (self->window_chance) || self->window_chance < 0.0f || self->window_chance > 1.0f)
		return config_error (error, "window_chance must be in [0, 1]");
	if (self->window_width < 1 || self->window_width + 2 > MIN (self->width, self->depth))
		return config_error (error, "window_width does not fit the footprint");
	if (!isfinite (self->window_sill) || !isfinite (self->window_lintel) || self->window_sill < 0.0f ||
	    self->window_sill >= self->window_lintel || self->window_lintel > 1.0f)
		return config_error (error, "window_sill and window_lintel must satisfy 0 <= sill < lintel <= 1");
	if (self->door_width < 1 || self->door_width + 2 > MIN (self->width, self->depth))
		return config_error (error, "door_width does not fit the footprint");
	if (!isfinite (self->door_lintel) || self->door_lintel <= 0.0f || self->door_lintel > 1.0f)
		return config_error (error, "door_lintel must be in (0, 1]");
	if (self->min_room < 2)
		return config_error (error, "min_room must be at least 2");
	if (self->max_span < 2)
		return config_error (error, "max_span must be at least 2");
	if (!name_terminated (self->wall_material) || !material_known (self->wall_material))
		return config_error (error, "wall_material is not a material preset");
	if (!name_terminated (self->partition_material) || !material_known (self->partition_material))
		return config_error (error, "partition_material is not a material preset");
	if (!name_terminated (self->slab_material) || !material_known (self->slab_material))
		return config_error (error, "slab_material is not a material preset");
	if (!name_terminated (self->pillar_material) || !material_known (self->pillar_material))
		return config_error (error, "pillar_material is not a material preset");
	if (!isfinite (self->chunk_size) || self->chunk_size < 0.0f)
		return config_error (error, "chunk_size must be 0 or a positive number");
	if (self->max_chunks < 1 || self->max_chunks > LRG_FRACTURE_MAX_CHUNKS)
		return config_error (error, "max_chunks must be 1..%u", LRG_FRACTURE_MAX_CHUNKS);
	if (self->hierarchy_depth > 4)
		return config_error (error, "hierarchy_depth must be at most 4");
	if (!finite_positive (self->strength_scale))
		return config_error (error, "strength_scale must be a positive number");
	return TRUE;
}

/* ==========================================================================
 * The builder: boxes into parts
 * ========================================================================== */

typedef struct
{
	LrgDestructibleMesh *mesh;
	StructureInfo       *info;
	gfloat               chunk_size;
	guint                max_chunks;
	guint                hierarchy_depth;
	guint                seed;
} Builder;

/* A rectangle of cells found by the greedy pass. */
typedef struct
{
	gint  x;
	gint  y;
	gint  width;
	gint  height;
	guint key;
} CellRect;

/* builder_material:
 * The preset @name, made once per structure (parts share materials). */
static LrgDestructionMaterial *
builder_material (Builder      *b,
                  const gchar  *name,
                  GError      **error)
{
	LrgDestructionMaterial *material;
	guint                   i;

	for (i = 0; i < b->info->materials->len; i++)
	{
		material = (LrgDestructionMaterial *) g_ptr_array_index (b->info->materials, i);
		if (g_strcmp0 (lrg_destruction_material_get_name (material), name) == 0)
			return material;
	}
	material = lrg_destruction_material_new_preset (name, error);
	if (material == NULL)
		return NULL;
	g_ptr_array_add (b->info->materials, material);
	return material;
}

/* builder_add_box:
 * One part: the box over the cells (@x, @y) .. (@x + @width, @y +
 * @height) from @y_lo to @y_hi above the origin, fractured into chunks
 * of about the chunk size and placed with a pure translation. */
static gboolean
builder_add_box (Builder                      *b,
                 LrgProcgenStructurePartKind   kind,
                 guint                         storey,
                 guint8                        tag,
                 const CellRect               *rect,
                 gfloat                        y_lo,
                 gfloat                        y_hi,
                 const gchar                  *material_name,
                 GError                      **error)
{
	g_autoptr(LrgFracture)   fracture = lrg_fracture_new ();
	g_autoptr(GError)        local = NULL;
	LrgDestructionMaterial  *material;
	LrgProcgenStructurePart  part;
	gfloat                   half[3];
	gfloat                   grain[3];
	gdouble                  axis[3];
	gfloat                   matrix[16];
	gdouble                  edge;
	gdouble                  volume;
	gdouble                  wanted;
	guint                    chunks;
	guint                    index;
	guint                    k;
	gfloat                   cs = b->info->cell_size;

	material = builder_material (b, material_name, error);
	if (material == NULL)
		return FALSE;

	/* the box: half sizes and world corners. Corners are computed from
	 * cell indices (not accumulated), so two boxes that share a cell
	 * boundary get bit-identical coordinates for it. */
	half[0] = (gfloat) rect->width * cs * 0.5f;
	half[1] = (y_hi - y_lo) * 0.5f;
	half[2] = (gfloat) rect->height * cs * 0.5f;
	memset (&part, 0, sizeof part);
	part.kind = kind;
	part.storey = storey;
	part.tag = tag;
	part.x = rect->x;
	part.y = rect->y;
	part.width = rect->width;
	part.height = rect->height;
	part.min[0] = b->info->origin[0] + (gfloat) rect->x * cs;
	part.min[1] = b->info->origin[1] + y_lo;
	part.min[2] = b->info->origin[2] + (gfloat) rect->y * cs;
	part.max[0] = b->info->origin[0] + (gfloat) (rect->x + rect->width) * cs;
	part.max[1] = b->info->origin[1] + y_hi;
	part.max[2] = b->info->origin[2] + (gfloat) (rect->y + rect->height) * cs;

	/* chunk count: the box volume over the volume of one chunk */
	edge = b->chunk_size > 0.0f ? (gdouble) b->chunk_size : lrg_destruction_material_get_chunk_size (material);
	if (!(edge > 0.0))
		edge = 0.75;
	volume = 8.0 * (gdouble) half[0] * (gdouble) half[1] * (gdouble) half[2];
	wanted = floor (volume / (edge * edge * edge) + 0.5);
	chunks = wanted < 1.0 ? 1u : (wanted > (gdouble) b->max_chunks ? b->max_chunks : (guint) wanted);

	lrg_destruction_material_get_grain_axis (material, axis);
	for (k = 0; k < 3; k++)
		grain[k] = (gfloat) axis[k];
	lrg_fracture_set_grain_axis (fracture, grain);
	index = b->info->parts->len;
	/* one fracture seed per part: the structure seed mixed with the part
	 * index (Knuth's multiplicative hash keeps neighbours apart) */
	g_object_set (fracture,
	              "chunk-count", chunks,
	              "seed", (guint) (b->seed * 2654435761u + index),
	              "seed-mode", LRG_FRACTURE_SEED_GRID,
	              "grid-jitter", 0.35f,
	              "pattern", lrg_destruction_material_get_pattern (material),
	              NULL);
	if (!lrg_fracture_set_box (fracture, half, &local) ||
	    !lrg_fracture_build (fracture, &local) ||
	    (b->hierarchy_depth > 0 && !lrg_fracture_build_hierarchy (fracture, b->hierarchy_depth, &local)))
	{
		lrg_debug (LRG_LOG_DOMAIN_PROCGEN, "structure: part %u: %s", index, local->message);
		g_set_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_FAILED, "part %u could not be fractured: %s", index,
		             local->message);
		return FALSE;
	}

	/* a column-major translation to the box centre */
	memset (matrix, 0, sizeof matrix);
	matrix[0] = matrix[5] = matrix[10] = matrix[15] = 1.0f;
	matrix[12] = (part.min[0] + part.max[0]) * 0.5f;
	matrix[13] = (part.min[1] + part.max[1]) * 0.5f;
	matrix[14] = (part.min[2] + part.max[2]) * 0.5f;
	if (lrg_destructible_mesh_add_part (b->mesh, fracture, material, matrix, &local) != index)
	{
		lrg_debug (LRG_LOG_DOMAIN_PROCGEN, "structure: part %u: %s", index,
		           local != NULL ? local->message : "unexpected part index");
		g_set_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_FAILED, "part %u could not be added: %s", index,
		             local != NULL ? local->message : "unexpected part index");
		return FALSE;
	}
	g_array_append_val (b->info->parts, part);
	return TRUE;
}

/* greedy_rects:
 * The merge. @keys holds one class per cell (0: not in this pass); it is
 * consumed. Cells are visited row by row, left to right; an unclaimed
 * cell starts a rectangle that first grows to the right over cells of
 * its class, then downwards while the whole next row is of its class,
 * each at most @max_run cells. Rectangles never overlap (claimed cells
 * are zeroed) and together cover exactly the non-zero cells. */
static GArray *
greedy_rects (guint *keys,
              gint   grid_w,
              gint   grid_h,
              gint   max_run)
{
	GArray *rects = g_array_new (FALSE, FALSE, sizeof (CellRect));
	gint    x;
	gint    y;

	for (y = 0; y < grid_h; y++)
	{
		for (x = 0; x < grid_w; x++)
		{
			CellRect rect;
			guint    key = keys[y * grid_w + x];
			gint     i;
			gint     j;

			if (key == 0)
				continue;
			rect.x = x;
			rect.y = y;
			rect.key = key;
			rect.width = 1;
			while (x + rect.width < grid_w && rect.width < max_run && keys[y * grid_w + x + rect.width] == key)
				rect.width++;
			rect.height = 1;
			while (y + rect.height < grid_h && rect.height < max_run)
			{
				gboolean whole = TRUE;

				for (i = 0; i < rect.width && whole; i++)
					whole = keys[(y + rect.height) * grid_w + x + i] == key;
				if (!whole)
					break;
				rect.height++;
			}
			for (j = 0; j < rect.height; j++)
			{
				for (i = 0; i < rect.width; i++)
					keys[(y + j) * grid_w + x + i] = 0;
			}
			g_array_append_val (rects, rect);
		}
	}
	return rects;
}

/* builder_add_storey:
 * Walls, floors and the roof of one grid, standing at @y0 above the
 * origin. The order of the passes is the order of the part indices. */
static gboolean
builder_add_storey (Builder                           *b,
                    LrgProcgenGrid                    *grid,
                    guint                              storey,
                    gfloat                             y0,
                    const LrgProcgenStructureOptions  *o,
                    GError                           **error)
{
	const LrgProcgenStructureRule *by_tag[256];
	g_autofree guint              *keys = NULL;
	gint                           grid_w = (gint) lrg_procgen_grid_get_width (grid);
	gint                           grid_h = (gint) lrg_procgen_grid_get_height (grid);
	gint                           x;
	gint                           y;
	guint                          i;

	memset (by_tag, 0, sizeof by_tag);
	for (i = 0; i < o->n_rules; i++)
		by_tag[o->rules[i].tag] = &o->rules[i];
	keys = g_new0 (guint, (gsize) grid_w * (gsize) grid_h);

	/* pass 1, walls: one class per tag, so only cells of one tag merge */
	{
		g_autoptr(GArray) rects = NULL;

		for (y = 0; y < grid_h; y++)
		{
			for (x = 0; x < grid_w; x++)
			{
				guint8                         tag = lrg_procgen_grid_get_cell (grid, x, y);
				const LrgProcgenStructureRule *rule = by_tag[tag];

				if (rule != NULL && (rule->role == LRG_PROCGEN_STRUCTURE_ROLE_WALL ||
				                     rule->role == LRG_PROCGEN_STRUCTURE_ROLE_OPENING))
					keys[y * grid_w + x] = (guint) tag + 1;
			}
		}
		rects = greedy_rects (keys, grid_w, grid_h, (gint) MIN (o->max_run, (guint) G_MAXINT));
		for (i = 0; i < rects->len; i++)
		{
			const CellRect                *rect = &g_array_index (rects, CellRect, i);
			guint8                         tag = (guint8) (rect->key - 1);
			const LrgProcgenStructureRule *rule = by_tag[tag];

			if (rule->role == LRG_PROCGEN_STRUCTURE_ROLE_WALL)
			{
				if (!builder_add_box (b, LRG_PROCGEN_STRUCTURE_PART_WALL, storey, tag, rect, y0, y0 + o->wall_height,
				                      rule->material, error))
					return FALSE;
				continue;
			}
			/* an opening: the wall below it, then the wall above it */
			if (rule->sill > 0.0f &&
			    !builder_add_box (b, LRG_PROCGEN_STRUCTURE_PART_SILL, storey, tag, rect, y0,
			                      y0 + rule->sill * o->wall_height, rule->material, error))
				return FALSE;
			if (rule->lintel < 1.0f &&
			    !builder_add_box (b, LRG_PROCGEN_STRUCTURE_PART_LINTEL, storey, tag, rect,
			                      y0 + rule->lintel * o->wall_height, y0 + o->wall_height, rule->material, error))
				return FALSE;
		}
	}

	/* pass 2, floors: slabs under the open cells and the doorways, lying
	 * between the walls (their sides touch the walls' sides) */
	if (o->floor)
	{
		g_autoptr(GArray) rects = NULL;

		for (y = 0; y < grid_h; y++)
		{
			for (x = 0; x < grid_w; x++)
			{
				const LrgProcgenStructureRule *rule = by_tag[lrg_procgen_grid_get_cell (grid, x, y)];

				if (rule != NULL && (rule->role == LRG_PROCGEN_STRUCTURE_ROLE_OPEN ||
				                     (rule->role == LRG_PROCGEN_STRUCTURE_ROLE_OPENING && rule->sill <= 0.0f)))
					keys[y * grid_w + x] = 1;
			}
		}
		rects = greedy_rects (keys, grid_w, grid_h, (gint) MIN (o->max_slab_run, (guint) G_MAXINT));
		for (i = 0; i < rects->len; i++)
		{
			const CellRect *rect = &g_array_index (rects, CellRect, i);

			if (!builder_add_box (b, LRG_PROCGEN_STRUCTURE_PART_FLOOR, storey,
			                      lrg_procgen_grid_get_cell (grid, rect->x, rect->y), rect, y0,
			                      y0 + o->floor_thickness, o->floor_material, error))
				return FALSE;
		}
	}

	/* pass 3, the roof: slabs on top of the walls */
	if (o->roof)
	{
		g_autoptr(GArray) rects = NULL;
		guint             n_rooms = lrg_procgen_grid_get_room_count (grid);
		gboolean          rooms_only = o->roof_rooms_only && n_rooms > 0;

		for (y = 0; y < grid_h; y++)
		{
			for (x = 0; x < grid_w; x++)
			{
				const LrgProcgenStructureRule *rule = by_tag[lrg_procgen_grid_get_cell (grid, x, y)];
				gboolean                       covered;

				if (rule == NULL || rule->role == LRG_PROCGEN_STRUCTURE_ROLE_NONE)
					continue;
				covered = !rooms_only;
				for (i = 0; i < n_rooms && !covered; i++)
				{
					const LrgProcgenRoom *room = lrg_procgen_grid_get_room (grid, i);

					/* the room and the ring of cells round it (its walls) */
					covered = x >= room->x - 1 && x <= room->x + room->width &&
					          y >= room->y - 1 && y <= room->y + room->height;
				}
				if (covered)
					keys[y * grid_w + x] = 1;
			}
		}
		rects = greedy_rects (keys, grid_w, grid_h, (gint) MIN (o->max_slab_run, (guint) G_MAXINT));
		for (i = 0; i < rects->len; i++)
		{
			const CellRect *rect = &g_array_index (rects, CellRect, i);

			if (!builder_add_box (b, LRG_PROCGEN_STRUCTURE_PART_ROOF, storey,
			                      lrg_procgen_grid_get_cell (grid, rect->x, rect->y), rect, y0 + o->wall_height,
			                      y0 + o->wall_height + o->roof_thickness, o->roof_material, error))
				return FALSE;
		}
	}

	g_ptr_array_add (b->info->grids, lrg_procgen_grid_copy (grid));
	return TRUE;
}

/* builder_begin:
 * An empty mesh with its bookkeeping. */
static void
builder_begin (Builder                          *b,
               const gchar                      *id,
               const LrgProcgenStructureOptions *o)
{
	guint k;

	memset (b, 0, sizeof *b);
	b->mesh = lrg_destructible_mesh_new (id);
	b->info = g_new0 (StructureInfo, 1);
	b->info->cell_size = o->cell_size;
	for (k = 0; k < 3; k++)
		b->info->origin[k] = o->origin[k];
	b->info->grids = g_ptr_array_new_with_free_func (g_object_unref);
	b->info->parts = g_array_new (FALSE, TRUE, sizeof (LrgProcgenStructurePart));
	b->info->materials = g_ptr_array_new_with_free_func (g_object_unref);
	b->chunk_size = o->chunk_size;
	b->max_chunks = o->max_chunks;
	b->hierarchy_depth = o->hierarchy_depth;
	b->seed = o->seed;
}

/* builder_abandon:
 * Drops a half-built mesh. */
static void
builder_abandon (Builder *b)
{
	g_clear_object (&b->mesh);
	if (b->info != NULL)
		structure_info_free (b->info);
	b->info = NULL;
}

/* builder_finish:
 * Anchors, strength, the bookkeeping handed to the mesh, and (when
 * asked) the stress graph. Returns the mesh or NULL. */
static LrgDestructibleMesh *
builder_finish (Builder                           *b,
                const LrgProcgenStructureOptions  *o,
                GError                           **error)
{
	g_autoptr(GError) local = NULL;

	if (b->info->parts->len == 0)
	{
		lrg_debug (LRG_LOG_DOMAIN_PROCGEN, "structure: no cell builds anything");
		g_set_error_literal (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_FAILED,
		                     "no cell of the grid builds anything with these options");
		builder_abandon (b);
		return NULL;
	}
	lrg_destructible_mesh_set_ground_anchor (b->mesh, o->ground_anchor, (gdouble) o->origin[1]);
	g_object_set (b->mesh, "strength-scale", o->strength_scale, NULL);
	g_object_set_qdata_full (G_OBJECT (b->mesh), structure_info_quark (), b->info, structure_info_free);
	b->info = NULL;
	if (o->prepare && !lrg_destructible_mesh_prepare (b->mesh, &local))
	{
		lrg_debug (LRG_LOG_DOMAIN_PROCGEN, "structure: prepare: %s", local->message);
		g_set_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_FAILED, "the structure could not be prepared: %s",
		             local->message);
		builder_abandon (b);
		return NULL;
	}
	return g_steal_pointer (&b->mesh);
}

/* id_valid:
 * Destructible ids are non-empty UTF-8. */
static gboolean
id_valid (const gchar  *id,
          GError      **error)
{
	if (id == NULL || id[0] == '\0' || !g_utf8_validate (id, -1, NULL))
		return config_error (error, "the id must be a non-empty UTF-8 string");
	return TRUE;
}

LrgDestructibleMesh *
lrg_procgen_structure_build (LrgProcgenGrid                    *grid,
                             const gchar                       *id,
                             const LrgProcgenStructureOptions  *options,
                             GError                           **error)
{
	LrgProcgenStructureOptions defaults;
	Builder                    b;

	g_return_val_if_fail (LRG_IS_PROCGEN_GRID (grid), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (options == NULL)
	{
		lrg_procgen_structure_options_init (&defaults);
		options = &defaults;
	}
	if (!id_valid (id, error) || !lrg_procgen_structure_options_validate (options, error))
		return NULL;

	builder_begin (&b, id, options);
	if (!builder_add_storey (&b, grid, 0, 0.0f, options, error))
	{
		builder_abandon (&b);
		return NULL;
	}
	return builder_finish (&b, options, error);
}

/* ==========================================================================
 * The building generator: floor plans
 * ========================================================================== */

typedef struct
{
	LrgProcgenGrid                  *grid;
	LrgRandomStream                 *rng;
	const LrgProcgenBuildingOptions *o;
} Plan;

/* plan_is:
 * Whether the cell exists and holds @tag. */
static gboolean
plan_is (Plan   *p,
         gint    x,
         gint    y,
         guint8  tag)
{
	return lrg_procgen_grid_in_bounds (p->grid, x, y) && lrg_procgen_grid_get_cell (p->grid, x, y) == tag;
}

/* plan_leaf:
 * A finished room: recorded on the grid, with pillars when it is wider
 * than the longest span. The room is cut into ceil (side / max_span)
 * bays along each side that is too long and a pillar stands at every
 * bay corner; a side that is short enough has its pillars on its middle
 * line. */
static void
plan_leaf (Plan *p,
           gint  x,
           gint  y,
           gint  w,
           gint  h)
{
	LrgProcgenRoom room;
	gint           span = (gint) p->o->max_span;
	gint           bays_x = w > span ? (w + span - 1) / span : 1;
	gint           bays_y = h > span ? (h + span - 1) / span : 1;
	gint           i;
	gint           j;

	room.x = x;
	room.y = y;
	room.width = w;
	room.height = h;
	lrg_procgen_grid_add_room (p->grid, &room);
	if (bays_x == 1 && bays_y == 1)
		return;
	for (j = (bays_y > 1 ? 1 : 0); j < (bays_y > 1 ? bays_y : 1); j++)
	{
		gint py = bays_y > 1 ? y + (h * j) / bays_y : y + h / 2;

		for (i = (bays_x > 1 ? 1 : 0); i < (bays_x > 1 ? bays_x : 1); i++)
		{
			gint px = bays_x > 1 ? x + (w * i) / bays_x : x + w / 2;

			if (plan_is (p, px, py, LRG_PROCGEN_CELL_FLOOR))
				lrg_procgen_grid_set_cell (p->grid, px, py, LRG_PROCGEN_BUILDING_CELL_PILLAR);
		}
	}
}

/* plan_split:
 * The binary split of the floor rectangle (@x, @y, @w, @h): a partition
 * wall across the longer side at a random place that leaves min_room
 * cells on both sides, a doorway somewhere in it, then the same for both
 * halves. A wall never ends on a doorway of the wall it meets (that
 * would close the doorway), so every room stays reachable. */
static void
plan_split (Plan *p,
            gint  x,
            gint  y,
            gint  w,
            gint  h,
            gint  depth)
{
	gint     min_room = (gint) p->o->min_room;
	gboolean can_v = w >= 2 * min_room + 1;      /* a wall along rows: splits the width */
	gboolean can_h = h >= 2 * min_room + 1;      /* a wall along columns: splits the depth */
	gboolean vertical;
	gint     length;                             /* cells the wall may stand on */
	gint     first;
	gint     tries;
	gint     at = -1;
	gint     door;
	gint     door_w;
	gint     i;

	if (depth >= BUILDING_MAX_SPLIT_DEPTH || (!can_v && !can_h))
	{
		plan_leaf (p, x, y, w, h);
		return;
	}
	/* rooms that are already small stop early now and then, so plans are
	 * not all cut down to the smallest rooms */
	if (depth > 0 && w < 3 * min_room && h < 3 * min_room && lrg_random_stream_bounded (p->rng, 100) < 35)
	{
		plan_leaf (p, x, y, w, h);
		return;
	}
	if (can_v && can_h)
		vertical = w > h ? TRUE : (h > w ? FALSE : lrg_random_stream_bounded (p->rng, 2) == 0);
	else
		vertical = can_v;

	/* the wall's place: a random candidate, then the next ones in turn
	 * until one does not end on a doorway */
	length = (vertical ? w : h) - 2 * min_room;
	first = (gint) lrg_random_stream_bounded (p->rng, (guint32) length);
	for (tries = 0; tries < length && at < 0; tries++)
	{
		gint c = (vertical ? x : y) + min_room + (first + tries) % length;

		if (vertical ? (!plan_is (p, c, y - 1, LRG_PROCGEN_BUILDING_CELL_DOORWAY) &&
		                !plan_is (p, c, y + h, LRG_PROCGEN_BUILDING_CELL_DOORWAY))
		             : (!plan_is (p, x - 1, c, LRG_PROCGEN_BUILDING_CELL_DOORWAY) &&
		                !plan_is (p, x + w, c, LRG_PROCGEN_BUILDING_CELL_DOORWAY)))
			at = c;
	}
	if (at < 0)
	{
		plan_leaf (p, x, y, w, h);
		return;
	}

	/* the wall, then the doorway cut into it */
	length = vertical ? h : w;
	door_w = MIN ((gint) p->o->door_width, length);
	door = (gint) lrg_random_stream_bounded (p->rng, (guint32) (length - door_w + 1));
	for (i = 0; i < length; i++)
	{
		guint8 tag = (i >= door && i < door + door_w) ? LRG_PROCGEN_BUILDING_CELL_DOORWAY
		                                               : LRG_PROCGEN_BUILDING_CELL_PARTITION;

		if (vertical)
			lrg_procgen_grid_set_cell (p->grid, at, y + i, tag);
		else
			lrg_procgen_grid_set_cell (p->grid, x + i, at, tag);
	}
	if (vertical)
	{
		plan_split (p, x, y, at - x, h, depth + 1);
		plan_split (p, at + 1, y, x + w - at - 1, h, depth + 1);
	}
	else
	{
		plan_split (p, x, y, w, at - y, depth + 1);
		plan_split (p, x, at + 1, w, y + h - at - 1, depth + 1);
	}
}

/* plan_side_cell:
 * Cell @i along outer side @side (0 north, 1 south, 2 west, 3 east) and
 * the cell just inside it. */
static void
plan_side_cell (Plan *p,
                gint  side,
                gint  i,
                gint *x,
                gint *y,
                gint *inner_x,
                gint *inner_y)
{
	gint w = (gint) p->o->width;
	gint d = (gint) p->o->depth;

	switch (side)
	{
	case 0:
		*x = i; *y = 0; *inner_x = i; *inner_y = 1;
		break;
	case 1:
		*x = i; *y = d - 1; *inner_x = i; *inner_y = d - 2;
		break;
	case 2:
		*x = 0; *y = i; *inner_x = 1; *inner_y = i;
		break;
	default:
		*x = w - 1; *y = i; *inner_x = w - 2; *inner_y = i;
		break;
	}
}

/* plan_span_free:
 * Whether cells @i .. @i + @n - 1 of an outer side are plain wall with
 * floor behind them and plain wall on both ends (the piers). */
static gboolean
plan_span_free (Plan *p,
                gint  side,
                gint  i,
                gint  n)
{
	gint length = (side < 2) ? (gint) p->o->width : (gint) p->o->depth;
	gint x;
	gint y;
	gint ix;
	gint iy;
	gint k;

	if (i < 1 || i + n > length - 1)
		return FALSE;
	for (k = -1; k <= n; k++)
	{
		plan_side_cell (p, side, i + k, &x, &y, &ix, &iy);
		if (!plan_is (p, x, y, LRG_PROCGEN_CELL_WALL))
			return FALSE;
		/* the piers (k = -1, n) may have anything behind them */
		if (k >= 0 && k < n && !plan_is (p, ix, iy, LRG_PROCGEN_CELL_FLOOR))
			return FALSE;
	}
	return TRUE;
}

/* plan_mark_span:
 * Writes @tag over cells @i .. @i + @n - 1 of an outer side. */
static void
plan_mark_span (Plan   *p,
                gint    side,
                gint    i,
                gint    n,
                guint8  tag)
{
	gint x;
	gint y;
	gint ix;
	gint iy;
	gint k;

	for (k = 0; k < n; k++)
	{
		plan_side_cell (p, side, i + k, &x, &y, &ix, &iy);
		lrg_procgen_grid_set_cell (p->grid, x, y, tag);
	}
}

/* plan_storey:
 * One storey's floor plan, drawing from the plan's random stream: the
 * outer wall ring, the partition split, outside doors (ground storey
 * only), then windows in what is left of the outer walls. */
static LrgProcgenGrid *
plan_storey (LrgRandomStream                 *rng,
             const LrgProcgenBuildingOptions *o,
             guint                            storey)
{
	Plan  p;
	gint  w = (gint) o->width;
	gint  d = (gint) o->depth;
	gint  side;
	guint n;

	p.grid = lrg_procgen_grid_new (o->width, o->depth);
	p.rng = rng;
	p.o = o;
	lrg_procgen_grid_fill (p.grid, LRG_PROCGEN_CELL_WALL);
	lrg_procgen_grid_fill_rect (p.grid, 1, 1, w - 2, d - 2, LRG_PROCGEN_CELL_FLOOR);
	lrg_procgen_grid_set_tag_walkable (p.grid, LRG_PROCGEN_BUILDING_CELL_DOORWAY, TRUE);

	plan_split (&p, 1, 1, w - 2, d - 2, 0);

	/* outside doors: random places first, then the first place that fits */
	for (n = 0; storey == 0 && n < o->doors; n++)
	{
		gint     door_w = (gint) o->door_width;
		gboolean placed = FALSE;
		gint     tries;
		gint     i;

		for (tries = 0; tries < BUILDING_DOOR_TRIES && !placed; tries++)
		{
			gint length;

			side = (gint) lrg_random_stream_bounded (rng, 4);
			length = (side < 2) ? w : d;
			i = 1 + (gint) lrg_random_stream_bounded (rng, (guint32) (length - 1 - door_w));
			if (plan_span_free (&p, side, i, door_w))
			{
				plan_mark_span (&p, side, i, door_w, LRG_PROCGEN_BUILDING_CELL_DOORWAY);
				placed = TRUE;
			}
		}
		for (side = 0; side < 4 && !placed; side++)
		{
			gint length = (side < 2) ? w : d;

			for (i = 1; i + door_w <= length - 1 && !placed; i++)
			{
				if (plan_span_free (&p, side, i, door_w))
				{
					plan_mark_span (&p, side, i, door_w, LRG_PROCGEN_BUILDING_CELL_DOORWAY);
					placed = TRUE;
				}
			}
		}
	}

	/* windows: walk each side; every place a window fits is a slot that
	 * gets one with the window chance, with a pier of at least one cell
	 * between two windows */
	for (side = 0; side < 4; side++)
	{
		gint length = (side < 2) ? w : d;
		gint win_w = (gint) o->window_width;
		gint i = 1;

		while (i + win_w <= length - 1)
		{
			if (plan_span_free (&p, side, i, win_w) &&
			    lrg_random_stream_next_double (rng) < (gdouble) o->window_chance)
			{
				plan_mark_span (&p, side, i, win_w, LRG_PROCGEN_BUILDING_CELL_WINDOW);
				i += win_w + 1;
			}
			else
			{
				i++;
			}
		}
	}
	return p.grid;
}

/* plan_building:
 * The floor plans of storeys 0 .. @count - 1, drawn in order from one
 * stream, so storey n's plan does not depend on how many storeys are
 * asked for after it. */
static GPtrArray *
plan_building (guint64                          seed,
               const LrgProcgenBuildingOptions *o,
               guint                            count)
{
	g_autoptr(LrgRandomStream) rng = lrg_random_stream_new (seed, BUILDING_STREAM);
	GPtrArray                 *grids = g_ptr_array_new_with_free_func (g_object_unref);
	guint                      s;

	for (s = 0; s < count; s++)
		g_ptr_array_add (grids, plan_storey (rng, o, s));
	return grids;
}

LrgProcgenGrid *
lrg_procgen_building_generate_grid (guint64                           seed,
                                    const LrgProcgenBuildingOptions  *options,
                                    guint                             storey,
                                    GError                          **error)
{
	LrgProcgenBuildingOptions defaults;
	g_autoptr(GPtrArray)      grids = NULL;

	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (options == NULL)
	{
		lrg_procgen_building_options_init (&defaults);
		options = &defaults;
	}
	if (!lrg_procgen_building_options_validate (options, error))
		return NULL;
	if (storey >= options->storeys)
	{
		config_error (error, "storey %u is out of range (the building has %u)", storey, options->storeys);
		return NULL;
	}
	grids = plan_building (seed, options, storey + 1);
	return (LrgProcgenGrid *) g_object_ref (g_ptr_array_index (grids, storey));
}

LrgDestructibleMesh *
lrg_procgen_building_generate (const gchar                      *id,
                               guint64                           seed,
                               const LrgProcgenBuildingOptions  *options,
                               GError                          **error)
{
	LrgProcgenBuildingOptions  defaults;
	LrgProcgenStructureOptions so;
	g_autoptr(GPtrArray)       grids = NULL;
	Builder                    b;
	guint                      s;
	guint                      k;

	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (options == NULL)
	{
		lrg_procgen_building_options_init (&defaults);
		options = &defaults;
	}
	if (!id_valid (id, error) || !lrg_procgen_building_options_validate (options, error))
		return NULL;

	/* the building's cell table for the structure builder */
	lrg_procgen_structure_options_init (&so);
	so.n_rules = 0;
	so.cell_size = options->cell_size;
	so.wall_height = options->storey_height;
	for (k = 0; k < 3; k++)
		so.origin[k] = options->origin[k];
	so.floor = FALSE;
	so.roof = TRUE;
	so.roof_rooms_only = FALSE;
	so.roof_thickness = options->slab_thickness;
	g_strlcpy (so.roof_material, options->slab_material, sizeof so.roof_material);
	so.chunk_size = options->chunk_size;
	so.max_chunks = options->max_chunks;
	so.hierarchy_depth = options->hierarchy_depth;
	/* the fracture seeds follow the building seed (both halves of it) */
	so.seed = (guint) (seed ^ (seed >> 32)) | 1u;
	so.ground_anchor = options->ground_anchor;
	so.strength_scale = options->strength_scale;
	so.prepare = options->prepare;
	lrg_procgen_structure_options_set_wall (&so, LRG_PROCGEN_CELL_WALL, options->wall_material);
	lrg_procgen_structure_options_set_wall (&so, LRG_PROCGEN_BUILDING_CELL_PARTITION, options->partition_material);
	lrg_procgen_structure_options_set_wall (&so, LRG_PROCGEN_BUILDING_CELL_PILLAR, options->pillar_material);
	lrg_procgen_structure_options_set_opening (&so, LRG_PROCGEN_BUILDING_CELL_WINDOW, options->wall_material,
	                                           options->window_sill, options->window_lintel);
	if (options->door_lintel < 1.0f)
		lrg_procgen_structure_options_set_opening (&so, LRG_PROCGEN_BUILDING_CELL_DOORWAY, options->wall_material,
		                                           0.0f, options->door_lintel);
	else
		lrg_procgen_structure_options_set_open (&so, LRG_PROCGEN_BUILDING_CELL_DOORWAY);
	lrg_procgen_structure_options_set_open (&so, LRG_PROCGEN_CELL_FLOOR);
	if (!lrg_procgen_structure_options_validate (&so, error))
		return NULL;

	grids = plan_building (seed, options, options->storeys);
	builder_begin (&b, id, &so);
	for (s = 0; s < options->storeys; s++)
	{
		/* every storey stands on the slab of the one below */
		gfloat y0 = (gfloat) s * (options->storey_height + options->slab_thickness);

		so.roof = s + 1 < options->storeys || options->roof;
		if (!builder_add_storey (&b, (LrgProcgenGrid *) g_ptr_array_index (grids, s), s, y0, &so, error))
		{
			builder_abandon (&b);
			return NULL;
		}
	}
	return builder_finish (&b, &so, error);
}

/* ==========================================================================
 * Reading a generated structure back
 * ========================================================================== */

guint
lrg_procgen_structure_get_storey_count (LrgDestructibleMesh *mesh)
{
	StructureInfo *info;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (mesh), 0);

	info = structure_info_get (mesh);
	return info != NULL ? info->grids->len : 0;
}

LrgProcgenGrid *
lrg_procgen_structure_get_grid (LrgDestructibleMesh *mesh,
                                guint                storey)
{
	StructureInfo *info;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (mesh), NULL);

	info = structure_info_get (mesh);
	if (info == NULL || storey >= info->grids->len)
		return NULL;
	return (LrgProcgenGrid *) g_ptr_array_index (info->grids, storey);
}

gfloat
lrg_procgen_structure_get_cell_size (LrgDestructibleMesh *mesh,
                                     gfloat              *origin)
{
	StructureInfo *info;
	guint          k;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (mesh), 0.0f);

	info = structure_info_get (mesh);
	for (k = 0; k < 3 && origin != NULL; k++)
		origin[k] = info != NULL ? info->origin[k] : 0.0f;
	return info != NULL ? info->cell_size : 0.0f;
}

gboolean
lrg_procgen_structure_get_part_cells (LrgDestructibleMesh     *mesh,
                                      guint                    part,
                                      LrgProcgenStructurePart *out)
{
	StructureInfo *info;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (mesh), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	info = structure_info_get (mesh);
	if (info == NULL || part >= info->parts->len)
	{
		memset (out, 0, sizeof *out);
		return FALSE;
	}
	*out = g_array_index (info->parts, LrgProcgenStructurePart, part);
	return TRUE;
}

guint
lrg_procgen_structure_write_back (LrgDestructibleMesh *mesh,
                                  guint                storey,
                                  LrgProcgenGrid      *grid,
                                  guint8               floor_tag)
{
	StructureInfo *info;
	guint          changed = 0;
	guint          p;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (mesh), 0);
	g_return_val_if_fail (LRG_IS_PROCGEN_GRID (grid), 0);

	info = structure_info_get (mesh);
	if (info == NULL || !lrg_destructible_mesh_is_prepared (mesh))
		return 0;

	for (p = 0; p < info->parts->len; p++)
	{
		const LrgProcgenStructurePart *part = &g_array_index (info->parts, LrgProcgenStructurePart, p);
		gfloat                         centre[3];
		gfloat                         inset = info->cell_size * WRITE_BACK_INSET;
		guint                          first = 0;
		guint                          count = 0;
		gint                           cx;
		gint                           cy;
		guint                          k;

		if (part->kind != LRG_PROCGEN_STRUCTURE_PART_WALL || part->storey != storey)
			continue;
		if (!lrg_destructible_mesh_get_part_chunks (mesh, p, &first, &count))
			continue;
		for (k = 0; k < 3; k++)
			centre[k] = (part->min[k] + part->max[k]) * 0.5f;

		for (cy = part->y; cy < part->y + part->height; cy++)
		{
			for (cx = part->x; cx < part->x + part->width; cx++)
			{
				/* the cell's square on the ground, shrunk a little so a
				 * chunk that only touches its edge does not count */
				gfloat   lo_x = info->origin[0] + (gfloat) cx * info->cell_size + inset;
				gfloat   hi_x = info->origin[0] + (gfloat) (cx + 1) * info->cell_size - inset;
				gfloat   lo_z = info->origin[2] + (gfloat) cy * info->cell_size + inset;
				gfloat   hi_z = info->origin[2] + (gfloat) (cy + 1) * info->cell_size - inset;
				gboolean standing = FALSE;
				guint    c;

				if (!lrg_procgen_grid_in_bounds (grid, cx, cy) || lrg_procgen_grid_get_cell (grid, cx, cy) != part->tag)
					continue;
				for (c = first; c < first + count && !standing; c++)
				{
					const LrgFractureChunk *chunk;
					gfloat                  lo[3];
					gfloat                  hi[3];

					if (lrg_destructible_mesh_get_chunk_state (mesh, c) != LRG_DESTRUCTION_CHUNK_ATTACHED)
						continue;
					chunk = lrg_destructible_mesh_get_chunk (mesh, c, NULL);
					if (chunk == NULL)
						continue;
					/* chunk boxes are in the part's frame: the box centre */
					lrg_fracture_chunk_get_bounds (chunk, lo, hi);
					standing = lo[0] + centre[0] < hi_x && hi[0] + centre[0] > lo_x &&
					           lo[2] + centre[2] < hi_z && hi[2] + centre[2] > lo_z;
				}
				if (!standing)
				{
					lrg_procgen_grid_set_cell (grid, cx, cy, floor_tag);
					changed++;
				}
			}
		}
	}
	return changed;
}

/* FNV-1a, 64 bit, fed byte by byte in a fixed (little-endian) order. */
#define FNV_OFFSET (G_GUINT64_CONSTANT (0xcbf29ce484222325))
#define FNV_PRIME  (G_GUINT64_CONSTANT (0x100000001b3))

static guint64
hash_u32 (guint64 h,
          guint32 v)
{
	guint k;

	for (k = 0; k < 4; k++)
	{
		h ^= (guint64) ((v >> (8 * k)) & 0xffu);
		h *= FNV_PRIME;
	}
	return h;
}

static guint64
hash_float (guint64 h,
            gfloat  v)
{
	guint32 bits;

	memcpy (&bits, &v, sizeof bits);
	return hash_u32 (h, bits);
}

guint64
lrg_procgen_structure_hash (LrgDestructibleMesh *mesh)
{
	StructureInfo *info;
	guint64        h = FNV_OFFSET;
	guint          p;
	guint          k;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_MESH (mesh), 0);

	info = structure_info_get (mesh);
	if (info == NULL)
		return 0;

	h = hash_u32 (h, info->grids->len);
	h = hash_u32 (h, info->parts->len);
	h = hash_float (h, info->cell_size);
	for (p = 0; p < info->parts->len; p++)
	{
		const LrgProcgenStructurePart *part = &g_array_index (info->parts, LrgProcgenStructurePart, p);
		LrgFracture                   *fracture = lrg_destructible_mesh_get_part_fracture (mesh, p);
		LrgDestructionMaterial        *material = lrg_destructible_mesh_get_part_material (mesh, p);
		const gchar                   *name = material != NULL ? lrg_destruction_material_get_name (material) : "";
		guint                          n = fracture != NULL ? lrg_fracture_get_chunk_count (fracture) : 0;
		guint                          c;

		h = hash_u32 (h, (guint32) part->kind);
		h = hash_u32 (h, part->storey);
		h = hash_u32 (h, part->tag);
		h = hash_u32 (h, (guint32) part->x);
		h = hash_u32 (h, (guint32) part->y);
		h = hash_u32 (h, (guint32) part->width);
		h = hash_u32 (h, (guint32) part->height);
		for (k = 0; k < 3; k++)
		{
			h = hash_float (h, part->min[k]);
			h = hash_float (h, part->max[k]);
		}
		for (k = 0; name[k] != '\0'; k++)
		{
			h ^= (guint64) (guchar) name[k];
			h *= FNV_PRIME;
		}
		h = hash_u32 (h, n);
		for (c = 0; c < n; c++)
		{
			const LrgFractureChunk *chunk = lrg_fracture_get_chunk (fracture, c);
			gfloat                  com[3];

			lrg_fracture_chunk_get_center_of_mass (chunk, com);
			h = hash_float (h, lrg_fracture_chunk_get_volume (chunk));
			for (k = 0; k < 3; k++)
				h = hash_float (h, com[k]);
		}
	}
	return h;
}

/* ==========================================================================
 * 2D
 * ========================================================================== */

LrgDestructibleTilemap *
lrg_procgen_structure_build_tilemap (LrgProcgenGrid          *grid,
                                     const gchar             *id,
                                     LrgProcgenTileRules     *rules,
                                     LrgTileset              *tileset,
                                     LrgDestructionMaterial  *material,
                                     gdouble                  units_per_meter,
                                     GError                 **error)
{
	g_autoptr(LrgTilemap)   map = NULL;
	LrgDestructibleTilemap *result;

	g_return_val_if_fail (LRG_IS_PROCGEN_GRID (grid), NULL);
	g_return_val_if_fail (LRG_IS_PROCGEN_TILE_RULES (rules), NULL);
	g_return_val_if_fail (LRG_IS_TILESET (tileset), NULL);
	g_return_val_if_fail (material == NULL || LRG_IS_DESTRUCTION_MATERIAL (material), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!id_valid (id, error))
		return NULL;
	if (!finite_positive (units_per_meter))
	{
		config_error (error, "units_per_meter must be a positive number");
		return NULL;
	}
	map = lrg_procgen_tile_rules_build_tilemap (rules, grid, tileset);
	result = map != NULL ? lrg_destructible_tilemap_new (id, map, 0, material) : NULL;
	if (result == NULL)
	{
		lrg_debug (LRG_LOG_DOMAIN_PROCGEN, "structure: the tilemap of '%s' could not be made destructible", id);
		g_set_error (error, LRG_PROCGEN_ERROR, LRG_PROCGEN_ERROR_FAILED,
		             "the tilemap of '%s' could not be made destructible", id);
		return NULL;
	}
	g_object_set (result, "units-per-meter", units_per_meter, NULL);
	return result;
}
