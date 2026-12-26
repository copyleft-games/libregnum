/* lrg-voxel-block-registry.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Block definitions by id and by name, their YAML document, and the
 * dense entry table meshers and lighting read.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <string.h>

#include "lrg-voxel-block-registry.h"
#include "lrg-voxel-private.h"
#include "lrg-voxel-yaml-private.h"
#include "../lrg-log.h"

struct _LrgVoxelBlockRegistry
{
	GObject     parent_instance;

	GArray     *entries;   /* LrgVoxelBlockEntry, index = id */
	GHashTable *by_name;   /* name -> id + 1 */
	GHashTable *variants;  /* (id << 16 | state) -> visual id + 1 */
	gchar      *atlas_path;
	guint       atlas_tiles_x;
	guint       atlas_tiles_y;
	guint64     revision;
};

G_DEFINE_FINAL_TYPE (LrgVoxelBlockRegistry, lrg_voxel_block_registry, G_TYPE_OBJECT)

G_DEFINE_BOXED_TYPE (LrgVoxelBox, lrg_voxel_box, lrg_voxel_box_copy, lrg_voxel_box_free)

LrgVoxelBox *
lrg_voxel_box_copy (const LrgVoxelBox *box)
{
	g_return_val_if_fail (box != NULL, NULL);

	return g_memdup2 (box, sizeof (*box));
}

void
lrg_voxel_box_free (LrgVoxelBox *box)
{
	g_free (box);
}

/* entry_clear:
 * GArray clear func for an entry: the name and (0.31) the boxes are
 * owned by the entry. */
static void
entry_clear (gpointer data)
{
	LrgVoxelBlockEntry *e = data;

	g_clear_pointer (&e->name, g_free);
	g_clear_pointer (&e->boxes, g_free);
	g_clear_pointer (&e->collision_boxes, g_free);
	g_clear_pointer (&e->made_of, g_free);
}

/* entry_dup_owned:
 * After a struct copy of an entry, gives @e its own copies of what the
 * entry owns (name and boxes), so the original and @e can be freed
 * independently. */
static void
entry_dup_owned (LrgVoxelBlockEntry *e)
{
	e->name = g_strdup (e->name);
	if (e->boxes != NULL)
		e->boxes = g_memdup2 (e->boxes, sizeof (LrgVoxelBox) * e->n_boxes);
	if (e->collision_boxes != NULL)
		e->collision_boxes = g_memdup2 (e->collision_boxes, sizeof (LrgVoxelBox) * e->n_collision_boxes);
	e->made_of = g_strdup (e->made_of);
}

/* mode_defaults:
 * Applies the light opacity and collidability a render mode implies. */
static void
mode_defaults (LrgVoxelBlockEntry *e)
{
	switch (e->mode)
	{
	case LRG_VOXEL_RENDER_OPAQUE:
		e->opacity = 15;
		e->collidable = TRUE;
		break;
	case LRG_VOXEL_RENDER_CUTOUT:
	case LRG_VOXEL_RENDER_TRANSPARENT:
		e->opacity = 1;
		e->collidable = TRUE;
		break;
	case LRG_VOXEL_RENDER_LIQUID:
		e->opacity = 2;
		e->collidable = FALSE;
		break;
	case LRG_VOXEL_RENDER_INVISIBLE:
	default:
		e->opacity = 0;
		e->collidable = TRUE;
		break;
	}
}

/* entry_init:
 * The defaults of a newly added block. */
static void
entry_init (LrgVoxelBlockEntry *e,
            const gchar        *name)
{
	guint f;

	memset (e, 0, sizeof (*e));
	e->name = g_strdup (name);
	e->color[0] = e->color[1] = e->color[2] = e->color[3] = 255;
	e->mode = LRG_VOXEL_RENDER_OPAQUE;
	for (f = 0; f < 6; f++)
		e->tiles[f] = LRG_VOXEL_BLOCK_NO_TILE;
	e->roughness = 0.9f;
	e->metallic = 0.0f;
	mode_defaults (e);
}

/* get_entry:
 * The entry of @id, or NULL. */
static LrgVoxelBlockEntry *
get_entry (LrgVoxelBlockRegistry *self,
           guint16                id)
{
	if (id >= self->entries->len)
		return NULL;
	return &g_array_index (self->entries, LrgVoxelBlockEntry, id);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_voxel_block_registry_finalize (GObject *object)
{
	LrgVoxelBlockRegistry *self = LRG_VOXEL_BLOCK_REGISTRY (object);

	g_clear_pointer (&self->entries, g_array_unref);
	g_clear_pointer (&self->by_name, g_hash_table_unref);
	g_clear_pointer (&self->variants, g_hash_table_unref);
	g_free (self->atlas_path);

	G_OBJECT_CLASS (lrg_voxel_block_registry_parent_class)->finalize (object);
}

static void
lrg_voxel_block_registry_class_init (LrgVoxelBlockRegistryClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_voxel_block_registry_finalize;
}

static void
lrg_voxel_block_registry_init (LrgVoxelBlockRegistry *self)
{
	LrgVoxelBlockEntry air;

	self->entries = g_array_new (FALSE, FALSE, sizeof (LrgVoxelBlockEntry));
	g_array_set_clear_func (self->entries, entry_clear);
	self->by_name = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	self->variants = g_hash_table_new (g_direct_hash, g_direct_equal);

	/* id 0: air */
	entry_init (&air, "air");
	air.mode = LRG_VOXEL_RENDER_INVISIBLE;
	air.opacity = 0;
	air.collidable = FALSE;
	air.color[3] = 0;
	g_array_append_val (self->entries, air);
	g_hash_table_insert (self->by_name, g_strdup ("air"), GUINT_TO_POINTER (1));
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgVoxelBlockRegistry *
lrg_voxel_block_registry_new (void)
{
	return g_object_new (LRG_TYPE_VOXEL_BLOCK_REGISTRY, NULL);
}

LrgVoxelBlockRegistry *
lrg_voxel_block_registry_copy (LrgVoxelBlockRegistry *self)
{
	LrgVoxelBlockRegistry *copy;
	guint i;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), NULL);

	copy = lrg_voxel_block_registry_new ();
	/* drop the default air and copy every entry verbatim */
	g_array_set_size (copy->entries, 0);
	g_hash_table_remove_all (copy->by_name);
	for (i = 0; i < self->entries->len; i++)
	{
		LrgVoxelBlockEntry e = g_array_index (self->entries, LrgVoxelBlockEntry, i);

		entry_dup_owned (&e);
		g_array_append_val (copy->entries, e);
		g_hash_table_insert (copy->by_name, g_strdup (e.name), GUINT_TO_POINTER (i + 1));
	}
	{
		GHashTableIter iter;
		gpointer       k;
		gpointer       v;

		g_hash_table_iter_init (&iter, self->variants);
		while (g_hash_table_iter_next (&iter, &k, &v))
			g_hash_table_insert (copy->variants, k, v);
	}
	copy->atlas_path = g_strdup (self->atlas_path);
	copy->atlas_tiles_x = self->atlas_tiles_x;
	copy->atlas_tiles_y = self->atlas_tiles_y;
	copy->revision = self->revision;
	return copy;
}

guint16
lrg_voxel_block_registry_add (LrgVoxelBlockRegistry  *self,
                              const gchar            *name,
                              GError                **error)
{
	LrgVoxelBlockEntry e;
	guint16 id;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), LRG_VOXEL_AIR);
	g_return_val_if_fail (error == NULL || *error == NULL, LRG_VOXEL_AIR);

	if (name == NULL || *name == '\0' || !g_utf8_validate (name, -1, NULL))
	{
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
		                     "A block needs a non-empty UTF-8 name");
		return LRG_VOXEL_AIR;
	}
	if (g_hash_table_contains (self->by_name, name))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
		             "A block named '%s' is already registered", name);
		return LRG_VOXEL_AIR;
	}
	if (self->entries->len > LRG_VOXEL_MAX_ID)
	{
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
		                     "Every block id is in use");
		return LRG_VOXEL_AIR;
	}
	id = (guint16) self->entries->len;
	entry_init (&e, name);
	g_array_append_val (self->entries, e);
	g_hash_table_insert (self->by_name, g_strdup (name), GUINT_TO_POINTER ((guint) id + 1));
	self->revision++;
	return id;
}

guint16
lrg_voxel_block_registry_lookup (LrgVoxelBlockRegistry *self,
                                 const gchar           *name)
{
	gpointer v;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), LRG_VOXEL_AIR);

	if (name == NULL)
		return LRG_VOXEL_AIR;
	v = g_hash_table_lookup (self->by_name, name);
	return (v == NULL) ? LRG_VOXEL_AIR : (guint16) (GPOINTER_TO_UINT (v) - 1);
}

guint
lrg_voxel_block_registry_get_count (LrgVoxelBlockRegistry *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), 0);

	return self->entries->len;
}

guint64
lrg_voxel_block_registry_get_revision (LrgVoxelBlockRegistry *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), 0);

	return self->revision;
}

const gchar *
lrg_voxel_block_registry_get_name (LrgVoxelBlockRegistry *self,
                                   guint16                id)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), NULL);

	e = get_entry (self, id);
	return (e != NULL) ? e->name : NULL;
}

void
lrg_voxel_block_registry_set_color (LrgVoxelBlockRegistry *self,
                                    guint16                id,
                                    guint8                 r,
                                    guint8                 g,
                                    guint8                 b,
                                    guint8                 a)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));

	e = get_entry (self, id);
	if (e == NULL)
		return;
	e->color[0] = r;
	e->color[1] = g;
	e->color[2] = b;
	e->color[3] = a;
	self->revision++;
}

void
lrg_voxel_block_registry_get_color (LrgVoxelBlockRegistry *self,
                                    guint16                id,
                                    guint8                *out_rgba)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));
	g_return_if_fail (out_rgba != NULL);

	e = get_entry (self, id);
	if (e == NULL)
	{
		out_rgba[0] = 255;
		out_rgba[1] = 0;
		out_rgba[2] = 255;
		out_rgba[3] = 255;
		return;
	}
	memcpy (out_rgba, e->color, 4);
}

void
lrg_voxel_block_registry_set_render_mode (LrgVoxelBlockRegistry *self,
                                          guint16                id,
                                          LrgVoxelRenderMode     mode)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));
	g_return_if_fail (mode <= LRG_VOXEL_RENDER_INVISIBLE);

	e = get_entry (self, id);
	if (e == NULL || id == LRG_VOXEL_AIR)
		return;
	e->mode = mode;
	mode_defaults (e);
	self->revision++;
}

LrgVoxelRenderMode
lrg_voxel_block_registry_get_render_mode (LrgVoxelBlockRegistry *self,
                                          guint16                id)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), LRG_VOXEL_RENDER_INVISIBLE);

	e = get_entry (self, id);
	return (e != NULL) ? e->mode : LRG_VOXEL_RENDER_INVISIBLE;
}

void
lrg_voxel_block_registry_set_tile (LrgVoxelBlockRegistry *self,
                                   guint16                id,
                                   LrgVoxelFace           face,
                                   guint16                tile)
{
	LrgVoxelBlockEntry *e;
	guint f;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));
	g_return_if_fail (face <= LRG_VOXEL_FACE_NONE);

	e = get_entry (self, id);
	if (e == NULL)
		return;
	if (face == LRG_VOXEL_FACE_NONE)
	{
		for (f = 0; f < 6; f++)
			e->tiles[f] = tile;
	}
	else
		e->tiles[face] = tile;
	self->revision++;
}

guint16
lrg_voxel_block_registry_get_tile (LrgVoxelBlockRegistry *self,
                                   guint16                id,
                                   LrgVoxelFace           face)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), LRG_VOXEL_BLOCK_NO_TILE);

	e = get_entry (self, id);
	if (e == NULL || face >= LRG_VOXEL_FACE_NONE)
		return LRG_VOXEL_BLOCK_NO_TILE;
	return e->tiles[face];
}

void
lrg_voxel_block_registry_set_emission (LrgVoxelBlockRegistry *self,
                                       guint16                id,
                                       guint                  level)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));

	e = get_entry (self, id);
	if (e == NULL)
		return;
	e->emission = (guint8) MIN (level, LRG_VOXEL_LIGHT_MAX);
	self->revision++;
}

guint
lrg_voxel_block_registry_get_emission (LrgVoxelBlockRegistry *self,
                                       guint16                id)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), 0);

	e = get_entry (self, id);
	return (e != NULL) ? e->emission : 0;
}

void
lrg_voxel_block_registry_set_emission_state (LrgVoxelBlockRegistry *self,
                                             guint16                id,
                                             guint16                mask,
                                             guint16                value)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));
	g_return_if_fail (id != LRG_VOXEL_AIR && id < self->entries->len);
	g_return_if_fail ((value & ~mask) == 0);

	/* an unchanged condition keeps the revision, so lighting keeps its
	 * tables and nothing relights */
	e = &g_array_index (self->entries, LrgVoxelBlockEntry, id);
	if (e->emission_mask == mask && e->emission_value == value)
		return;
	e->emission_mask = mask;
	e->emission_value = value;
	self->revision++;
}

gboolean
lrg_voxel_block_registry_get_emission_state (LrgVoxelBlockRegistry *self,
                                             guint16                id,
                                             guint16               *out_mask,
                                             guint16               *out_value)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), FALSE);

	e = get_entry (self, id);
	if (out_mask != NULL)
		*out_mask = (e != NULL) ? e->emission_mask : 0;
	if (out_value != NULL)
		*out_value = (e != NULL) ? e->emission_value : 0;
	return e != NULL && e->emission_mask != 0;
}

guint
lrg_voxel_block_registry_emission_of (LrgVoxelBlockRegistry *self,
                                      guint16                id,
                                      guint16                state)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), 0);

	e = get_entry (self, id);
	return (e != NULL) ? lrg_voxel_block_entry_emission (e, state) : 0;
}

void
lrg_voxel_block_registry_set_light_opacity (LrgVoxelBlockRegistry *self,
                                            guint16                id,
                                            guint                  opacity)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));

	e = get_entry (self, id);
	if (e == NULL)
		return;
	e->opacity = (guint8) MIN (opacity, LRG_VOXEL_LIGHT_MAX);
	self->revision++;
}

guint
lrg_voxel_block_registry_get_light_opacity (LrgVoxelBlockRegistry *self,
                                            guint16                id)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), LRG_VOXEL_LIGHT_MAX);

	e = get_entry (self, id);
	return (e != NULL) ? e->opacity : LRG_VOXEL_LIGHT_MAX;
}

void
lrg_voxel_block_registry_set_collidable (LrgVoxelBlockRegistry *self,
                                         guint16                id,
                                         gboolean               collidable)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));

	e = get_entry (self, id);
	if (e == NULL || id == LRG_VOXEL_AIR)
		return;
	e->collidable = collidable ? TRUE : FALSE;
	self->revision++;
}

gboolean
lrg_voxel_block_registry_is_collidable (LrgVoxelBlockRegistry *self,
                                        guint16                id)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), FALSE);

	e = get_entry (self, id);
	return (e != NULL) ? e->collidable : FALSE;
}

gboolean
lrg_voxel_block_registry_is_opaque (LrgVoxelBlockRegistry *self,
                                    guint16                id)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), FALSE);

	e = get_entry (self, id);
	return (e != NULL) && e->mode == LRG_VOXEL_RENDER_OPAQUE;
}

void
lrg_voxel_block_registry_set_smooth (LrgVoxelBlockRegistry *self,
                                     guint16                id,
                                     gboolean               smooth)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));

	e = get_entry (self, id);
	if (e == NULL || id == LRG_VOXEL_AIR)
		return;
	e->smooth = smooth ? TRUE : FALSE;
	self->revision++;
}

gboolean
lrg_voxel_block_registry_is_smooth (LrgVoxelBlockRegistry *self,
                                    guint16                id)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), FALSE);

	e = get_entry (self, id);
	return (e != NULL) && e->smooth;
}

void
lrg_voxel_block_registry_set_shape (LrgVoxelBlockRegistry *self,
                                    guint16                id,
                                    LrgVoxelShape          shape)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));
	g_return_if_fail (shape == LRG_VOXEL_SHAPE_CUBE || shape == LRG_VOXEL_SHAPE_CROSS ||
	                  shape == LRG_VOXEL_SHAPE_BOXES);

	e = get_entry (self, id);
	if (e == NULL || id == LRG_VOXEL_AIR || e->shape == shape)
		return;
	if (shape == LRG_VOXEL_SHAPE_BOXES)
	{
		/* a box shape needs boxes: start with one filling the cell */
		static const LrgVoxelBox full = { { 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f }, LRG_VOXEL_BOX_NO_TILE };

		lrg_voxel_block_registry_set_boxes (self, id, &full, 1);
		return;
	}
	/* leaving the box shape drops the boxes */
	g_clear_pointer (&e->boxes, g_free);
	g_clear_pointer (&e->collision_boxes, g_free);
	e->n_boxes = 0;
	e->n_collision_boxes = 0;
	e->shape = shape;
	self->revision++;
}

void
lrg_voxel_block_registry_set_fluid_passable (LrgVoxelBlockRegistry *self,
                                             guint16                id,
                                             gboolean               passable)
{
	LrgVoxelBlockEntry *e;
	guint8              v = passable ? LRG_VOXEL_FLUID_PASSABLE_ON : LRG_VOXEL_FLUID_PASSABLE_OFF;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));

	e = get_entry (self, id);
	if (e == NULL || id == LRG_VOXEL_AIR || e->fluid_passable == v)
		return;
	e->fluid_passable = v;
	self->revision++;
}

gboolean
lrg_voxel_block_registry_is_fluid_passable (LrgVoxelBlockRegistry *self,
                                            guint16                id)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), FALSE);

	e = get_entry (self, id);
	return e != NULL && lrg_voxel_block_entry_fluid_passable (e);
}

LrgVoxelShape
lrg_voxel_block_registry_get_shape (LrgVoxelBlockRegistry *self,
                                    guint16                id)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), LRG_VOXEL_SHAPE_CUBE);

	e = get_entry (self, id);
	return (e != NULL) ? e->shape : LRG_VOXEL_SHAPE_CUBE;
}

void
lrg_voxel_block_registry_set_fluid (LrgVoxelBlockRegistry     *self,
                                    guint16                    id,
                                    const LrgVoxelFluidParams *params)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));
	g_return_if_fail (params == NULL || lrg_voxel_fluid_params_validate (params, NULL));

	e = get_entry (self, id);
	if (e == NULL || id == LRG_VOXEL_AIR)
		return;
	if (params == NULL)
	{
		if (!e->fluid)
			return;
		e->fluid = FALSE;
		memset (&e->fluid_params, 0, sizeof (e->fluid_params));
	}
	else
	{
		if (e->fluid && memcmp (&e->fluid_params, params, sizeof (*params)) == 0)
			return;
		e->fluid = TRUE;
		e->fluid_params = *params;
	}
	self->revision++;
}

const LrgVoxelFluidParams *
lrg_voxel_block_registry_get_fluid (LrgVoxelBlockRegistry *self,
                                    guint16                id)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), NULL);

	e = get_entry (self, id);
	return (e != NULL && e->fluid) ? &e->fluid_params : NULL;
}

gboolean
lrg_voxel_block_registry_is_fluid (LrgVoxelBlockRegistry *self,
                                   guint16                id)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), FALSE);

	e = get_entry (self, id);
	return e != NULL && e->fluid;
}

void
lrg_voxel_block_registry_set_material (LrgVoxelBlockRegistry *self,
                                       guint16                id,
                                       gfloat                 roughness,
                                       gfloat                 metallic)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));

	e = get_entry (self, id);
	if (e == NULL)
		return;
	e->roughness = isfinite (roughness) ? CLAMP (roughness, 0.0f, 1.0f) : 0.9f;
	e->metallic = isfinite (metallic) ? CLAMP (metallic, 0.0f, 1.0f) : 0.0f;
	self->revision++;
}

void
lrg_voxel_block_registry_set_made_of (LrgVoxelBlockRegistry *self,
                                      guint16                id,
                                      const gchar           *made_of)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));

	e = get_entry (self, id);
	if (e != NULL && g_set_str (&e->made_of, made_of != NULL && *made_of != '\0' ? made_of : NULL))
		self->revision++;
}

const gchar *
lrg_voxel_block_registry_get_made_of (LrgVoxelBlockRegistry *self,
                                      guint16                id)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), NULL);

	e = get_entry (self, id);
	return e != NULL ? e->made_of : NULL;
}

void
lrg_voxel_block_registry_get_material (LrgVoxelBlockRegistry *self,
                                       guint16                id,
                                       gfloat                *out_roughness,
                                       gfloat                *out_metallic)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));

	e = get_entry (self, id);
	if (out_roughness != NULL)
		*out_roughness = (e != NULL) ? e->roughness : 0.9f;
	if (out_metallic != NULL)
		*out_metallic = (e != NULL) ? e->metallic : 0.0f;
}

void
lrg_voxel_block_registry_set_atlas (LrgVoxelBlockRegistry *self,
                                    const gchar           *path,
                                    guint                  tiles_x,
                                    guint                  tiles_y)
{
	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));

	g_free (self->atlas_path);
	self->atlas_path = g_strdup (path);
	self->atlas_tiles_x = (path != NULL) ? MAX (tiles_x, 1u) : 0;
	self->atlas_tiles_y = (path != NULL) ? MAX (tiles_y, 1u) : 0;
	self->revision++;
}

const gchar *
lrg_voxel_block_registry_get_atlas (LrgVoxelBlockRegistry *self,
                                    guint                 *out_tiles_x,
                                    guint                 *out_tiles_y)
{
	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), NULL);

	if (out_tiles_x != NULL)
		*out_tiles_x = self->atlas_tiles_x;
	if (out_tiles_y != NULL)
		*out_tiles_y = self->atlas_tiles_y;
	return self->atlas_path;
}

/* ==========================================================================
 * Box shapes (0.31)
 * ========================================================================== */

/* box_valid:
 * Whether @b lies inside the cell, has min < max on every axis and a
 * tile the meshers can draw. */
static gboolean
box_valid (const LrgVoxelBox *b)
{
	guint a;

	for (a = 0; a < 3; a++)
	{
		if (!isfinite (b->min[a]) || !isfinite (b->max[a]))
			return FALSE;
		if (b->min[a] < 0.0f || b->max[a] > 1.0f || !(b->min[a] < b->max[a]))
			return FALSE;
	}
	return b->tile == LRG_VOXEL_BOX_NO_TILE || (b->tile >= 0 && b->tile < (gint) LRG_VOXEL_BLOCK_NO_TILE);
}

/* boxes_valid:
 * box_valid() for every one of @n boxes (and a sane count). */
static gboolean
boxes_valid (const LrgVoxelBox *boxes,
             guint              n)
{
	guint i;

	if (n > LRG_VOXEL_BOX_MAX || (n > 0 && boxes == NULL))
		return FALSE;
	for (i = 0; i < n; i++)
		if (!box_valid (&boxes[i]))
			return FALSE;
	return TRUE;
}

/* boxes_equal:
 * Whether two box lists hold the same boxes. */
static gboolean
boxes_equal (const LrgVoxelBox *a,
             guint              na,
             const LrgVoxelBox *b,
             guint              nb)
{
	return na == nb && (na == 0 || memcmp (a, b, sizeof (LrgVoxelBox) * na) == 0);
}

void
lrg_voxel_box_rotate (const LrgVoxelBox *in,
                      guint              facing,
                      LrgVoxelBox       *out)
{
	LrgVoxelBox r = *in;

	/*
	 * Facings turn clockwise seen from above (+X east, +Z south): the
	 * north side (-Z) goes east (+X) at facing 1. A point (x, z) of the
	 * cell moves to (1 - z, x) per quarter turn; the corners of a box
	 * then swap which is min and which is max on the turned axes.
	 */
	switch (facing & 3u)
	{
	case 1:
		r.min[0] = 1.0f - in->max[2];
		r.max[0] = 1.0f - in->min[2];
		r.min[2] = in->min[0];
		r.max[2] = in->max[0];
		break;
	case 2:
		r.min[0] = 1.0f - in->max[0];
		r.max[0] = 1.0f - in->min[0];
		r.min[2] = 1.0f - in->max[2];
		r.max[2] = 1.0f - in->min[2];
		break;
	case 3:
		r.min[0] = in->min[2];
		r.max[0] = in->max[2];
		r.min[2] = 1.0f - in->max[0];
		r.max[2] = 1.0f - in->min[0];
		break;
	default:
		break;
	}
	*out = r;
}

guint
lrg_voxel_block_entry_boxes (const LrgVoxelBlockEntry *e,
                             guint                     facing,
                             gboolean                  collision,
                             LrgVoxelBox              *out)
{
	const LrgVoxelBox *src;
	guint              n;
	guint              i;

	if (e->shape != LRG_VOXEL_SHAPE_BOXES || e->n_boxes == 0)
		return 0;
	if (collision && e->collision_boxes != NULL)
	{
		src = e->collision_boxes;
		n = e->n_collision_boxes;
	}
	else
	{
		src = e->boxes;
		n = e->n_boxes;
	}
	for (i = 0; i < n; i++)
		lrg_voxel_box_rotate (&src[i], facing, &out[i]);
	return n;
}

void
lrg_voxel_block_registry_set_boxes (LrgVoxelBlockRegistry *self,
                                    guint16                id,
                                    const LrgVoxelBox     *boxes,
                                    guint                  n_boxes)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));
	g_return_if_fail (id != LRG_VOXEL_AIR && id < self->entries->len);
	g_return_if_fail (boxes_valid (boxes, n_boxes));

	e = &g_array_index (self->entries, LrgVoxelBlockEntry, id);
	if (n_boxes == 0)
	{
		/* back to a cube: the collision boxes go with the shape */
		if (e->shape != LRG_VOXEL_SHAPE_BOXES)
			return;
		g_clear_pointer (&e->boxes, g_free);
		g_clear_pointer (&e->collision_boxes, g_free);
		e->n_boxes = 0;
		e->n_collision_boxes = 0;
		e->shape = LRG_VOXEL_SHAPE_CUBE;
		self->revision++;
		return;
	}
	if (e->shape == LRG_VOXEL_SHAPE_BOXES && boxes_equal (e->boxes, e->n_boxes, boxes, n_boxes))
		return;
	g_free (e->boxes);
	e->boxes = g_memdup2 (boxes, sizeof (LrgVoxelBox) * n_boxes);
	e->n_boxes = (guint8) n_boxes;
	e->shape = LRG_VOXEL_SHAPE_BOXES;
	self->revision++;
}

const LrgVoxelBox *
lrg_voxel_block_registry_get_boxes (LrgVoxelBlockRegistry *self,
                                    guint16                id,
                                    guint                 *out_n_boxes)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), NULL);
	g_return_val_if_fail (out_n_boxes != NULL, NULL);

	*out_n_boxes = 0;
	e = get_entry (self, id);
	if (e == NULL || e->shape != LRG_VOXEL_SHAPE_BOXES)
		return NULL;
	*out_n_boxes = e->n_boxes;
	return e->boxes;
}

guint
lrg_voxel_block_entry_connected_boxes (const LrgVoxelBlockEntry *entries,
                                       guint                     n_entries,
                                       const LrgVoxelBlockEntry *e,
                                       const guint16            *near,
                                       LrgVoxelBox              *out)
{
	const LrgVoxelBox *core = &e->boxes[0];
	gboolean           joined[6];
	gint               through = -1;
	guint              n = 0;
	gint               f;

	for (f = 0; f < 6; f++)
	{
		joined[f] = near[f] < n_entries && (entries[near[f]].connects & e->connects) != 0;
		/* the core belongs to the first axis with an arm; the others start
		 * at its sides, so no two faces lie in one plane */
		if (joined[f] && through < 0)
			through = f / 2;
	}
	out[n] = *core;
	if (through >= 0)
	{
		if (joined[through * 2])
			out[n].max[through] = 1.0f;
		if (joined[through * 2 + 1])
			out[n].min[through] = 0.0f;
	}
	n++;
	for (f = 0; f < 6; f++)
	{
		gint d = f / 2;

		if (!joined[f] || d == through)
			continue;
		if ((f % 2 == 0) ? core->max[d] >= 1.0f : core->min[d] <= 0.0f)
			continue;
		out[n] = *core;
		if (f % 2 == 0)
		{
			out[n].min[d] = core->max[d];
			out[n].max[d] = 1.0f;
		}
		else
		{
			out[n].min[d] = 0.0f;
			out[n].max[d] = core->min[d];
		}
		n++;
	}
	return n;
}

void
lrg_voxel_block_registry_set_connects (LrgVoxelBlockRegistry *self,
                                       guint16                id,
                                       guint32                networks,
                                       gboolean               reaches)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));
	g_return_if_fail (id != LRG_VOXEL_AIR && id < self->entries->len);

	e = &g_array_index (self->entries, LrgVoxelBlockEntry, id);
	reaches = reaches != FALSE && networks != 0;
	if (e->connects == networks && e->reaches == reaches)
		return;
	e->connects = networks;
	e->reaches = reaches;
	self->revision++;
}

guint32
lrg_voxel_block_registry_get_connects (LrgVoxelBlockRegistry *self,
                                       guint16                id)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), 0);

	e = get_entry (self, id);
	return (e != NULL) ? e->connects : 0;
}

void
lrg_voxel_block_registry_set_collision_boxes (LrgVoxelBlockRegistry *self,
                                              guint16                id,
                                              const LrgVoxelBox     *boxes,
                                              guint                  n_boxes)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));
	g_return_if_fail (id != LRG_VOXEL_AIR && id < self->entries->len);
	g_return_if_fail (boxes_valid (boxes, n_boxes));

	e = &g_array_index (self->entries, LrgVoxelBlockEntry, id);
	g_return_if_fail (e->shape == LRG_VOXEL_SHAPE_BOXES);
	if (boxes_equal (e->collision_boxes, e->n_collision_boxes, boxes, n_boxes))
		return;
	g_clear_pointer (&e->collision_boxes, g_free);
	e->n_collision_boxes = (guint8) n_boxes;
	if (n_boxes > 0)
		e->collision_boxes = g_memdup2 (boxes, sizeof (LrgVoxelBox) * n_boxes);
	self->revision++;
}

const LrgVoxelBox *
lrg_voxel_block_registry_get_collision_boxes (LrgVoxelBlockRegistry *self,
                                              guint16                id,
                                              guint                 *out_n_boxes)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), NULL);
	g_return_val_if_fail (out_n_boxes != NULL, NULL);

	*out_n_boxes = 0;
	e = get_entry (self, id);
	if (e == NULL || e->shape != LRG_VOXEL_SHAPE_BOXES)
		return NULL;
	if (e->collision_boxes != NULL)
	{
		*out_n_boxes = e->n_collision_boxes;
		return e->collision_boxes;
	}
	*out_n_boxes = e->n_boxes;
	return e->boxes;
}

guint
lrg_voxel_block_registry_boxes_of (LrgVoxelBlockRegistry *self,
                                   guint16                id,
                                   guint16                state,
                                   gboolean               collision,
                                   LrgVoxelBox           *out_boxes)
{
	LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), 0);
	g_return_val_if_fail (out_boxes != NULL, 0);

	e = get_entry (self, id);
	if (e == NULL)
		return 0;
	return lrg_voxel_block_entry_boxes (e, lrg_voxel_block_entry_facing (e, state), collision, out_boxes);
}

gboolean
lrg_voxel_block_registry_box_overlaps (LrgVoxelBlockRegistry *self,
                                       guint16                id,
                                       guint16                state,
                                       const gfloat          *local_min,
                                       const gfloat          *local_max)
{
	LrgVoxelBlockEntry *e;
	LrgVoxelBox         boxes[LRG_VOXEL_BOX_MAX];
	guint               n;
	guint               i;
	guint               a;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), FALSE);
	g_return_val_if_fail (local_min != NULL && local_max != NULL, FALSE);

	e = get_entry (self, id);
	if (e == NULL || id == LRG_VOXEL_AIR || !e->collidable)
		return FALSE;
	n = lrg_voxel_block_entry_boxes (e, lrg_voxel_block_entry_facing (e, state), TRUE, boxes);
	if (n == 0)
	{
		/* a cube (or a cross): the whole cell */
		boxes[0].min[0] = boxes[0].min[1] = boxes[0].min[2] = 0.0f;
		boxes[0].max[0] = boxes[0].max[1] = boxes[0].max[2] = 1.0f;
		n = 1;
	}
	for (i = 0; i < n; i++)
	{
		gboolean overlap = TRUE;

		/* open intervals: boxes that only touch do not overlap */
		for (a = 0; a < 3 && overlap; a++)
			overlap = local_min[a] < boxes[i].max[a] && local_max[a] > boxes[i].min[a];
		if (overlap)
			return TRUE;
	}
	return FALSE;
}

/* variant_key:
 * The variants table key of (@id, @state); never 0 since @id > 0. */
static inline gpointer
variant_key (guint16 id,
             guint16 state)
{
	return GUINT_TO_POINTER (((guint) id << 16) | (guint) state);
}

void
lrg_voxel_block_registry_set_variant (LrgVoxelBlockRegistry *self,
                                      guint16                id,
                                      guint16                state,
                                      guint16                visual_id)
{
	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));
	g_return_if_fail (id != LRG_VOXEL_AIR && id < self->entries->len);
	g_return_if_fail (state != 0);
	g_return_if_fail (visual_id < self->entries->len);

	if (visual_id == id)
	{
		if (g_hash_table_remove (self->variants, variant_key (id, state)))
			self->revision++;
		return;
	}
	if (GPOINTER_TO_UINT (g_hash_table_lookup (self->variants, variant_key (id, state))) ==
	    (guint) visual_id + 1)
		return;
	g_hash_table_insert (self->variants, variant_key (id, state),
	                     GUINT_TO_POINTER ((guint) visual_id + 1));
	self->revision++;
}

guint16
lrg_voxel_block_registry_get_variant (LrgVoxelBlockRegistry *self,
                                      guint16                id,
                                      guint16                state)
{
	guint v;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), id);

	if (id < self->entries->len)
	{
		const LrgVoxelBlockEntry *e = &g_array_index (self->entries, LrgVoxelBlockEntry, id);

		/* the facing bits turn the block; they do not pick a variant */
		if (e->facing)
			state &= (guint16) ~(3u << e->facing_shift);
	}
	if (state == 0 || id == LRG_VOXEL_AIR)
		return id;
	v = GPOINTER_TO_UINT (g_hash_table_lookup (self->variants, variant_key (id, state)));
	return (v == 0) ? id : (guint16) (v - 1);
}

guint
lrg_voxel_block_registry_get_variant_count (LrgVoxelBlockRegistry *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), 0);

	return g_hash_table_size (self->variants);
}

void
lrg_voxel_block_registry_set_facing (LrgVoxelBlockRegistry *self,
                                     guint16                id,
                                     gboolean               facing,
                                     guint                  shift)
{
	LrgVoxelBlockEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self));
	g_return_if_fail (id != LRG_VOXEL_AIR && id < self->entries->len);
	g_return_if_fail (shift <= 14);

	e = &g_array_index (self->entries, LrgVoxelBlockEntry, id);
	facing = facing ? TRUE : FALSE;
	if (!facing)
		shift = 0;
	if (e->facing == facing && e->facing_shift == shift)
		return;
	e->facing = facing;
	e->facing_shift = (guint8) shift;
	self->revision++;
}

gboolean
lrg_voxel_block_registry_get_facing (LrgVoxelBlockRegistry *self,
                                     guint16                id,
                                     guint                 *out_shift)
{
	const LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), FALSE);

	if (out_shift != NULL)
		*out_shift = 0;
	if (id >= self->entries->len)
		return FALSE;
	e = &g_array_index (self->entries, LrgVoxelBlockEntry, id);
	if (out_shift != NULL)
		*out_shift = e->facing_shift;
	return e->facing;
}

guint
lrg_voxel_block_registry_facing_of (LrgVoxelBlockRegistry *self,
                                    guint16                id,
                                    guint16                state)
{
	const LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), 0);

	if (id >= self->entries->len)
		return 0;
	e = &g_array_index (self->entries, LrgVoxelBlockEntry, id);
	return e->facing ? ((guint) state >> e->facing_shift) & 3u : 0;
}

guint16
lrg_voxel_block_registry_state_with_facing (LrgVoxelBlockRegistry *self,
                                            guint16                id,
                                            guint16                state,
                                            guint                  facing)
{
	const LrgVoxelBlockEntry *e;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), state);

	if (id >= self->entries->len)
		return state;
	e = &g_array_index (self->entries, LrgVoxelBlockEntry, id);
	if (!e->facing)
		return state;
	return (guint16) (((guint) state & ~(3u << e->facing_shift)) | ((facing & 3u) << e->facing_shift));
}

guint
lrg_voxel_facing_toward (gdouble dx,
                         gdouble dz)
{
	if (fabs (dx) >= fabs (dz))
		return (dx >= 0.0) ? LRG_VOXEL_FACING_EAST : LRG_VOXEL_FACING_WEST;
	return (dz >= 0.0) ? LRG_VOXEL_FACING_SOUTH : LRG_VOXEL_FACING_NORTH;
}

LrgVoxelFace
lrg_voxel_facing_source_face (guint        facing,
                              LrgVoxelFace face)
{
	/* the side faces in facing order (clockwise from above): the face a
	 * facing-f front looks out of is ring[f] */
	static const LrgVoxelFace ring[4] = {
		LRG_VOXEL_FACE_NEG_Z, LRG_VOXEL_FACE_POS_X, LRG_VOXEL_FACE_POS_Z, LRG_VOXEL_FACE_NEG_X
	};
	guint w;

	for (w = 0; w < 4; w++)
		if (ring[w] == face)
			return ring[(w + 4 - (facing & 3u)) & 3u];
	return face;
}

/* compare_uint_keys:
 * Orders variant keys (as pointers) numerically: by id, then state. */
static gint
compare_uint_keys (gconstpointer a,
                   gconstpointer b)
{
	guint ua = GPOINTER_TO_UINT (a);
	guint ub = GPOINTER_TO_UINT (b);

	return (ua < ub) ? -1 : (ua > ub) ? 1 : 0;
}

/* sorted_variant_keys:
 * The variant keys in (id, state) order, for output that must not
 * depend on hash order. */
static GList *
sorted_variant_keys (LrgVoxelBlockRegistry *self)
{
	return g_list_sort (g_hash_table_get_keys (self->variants), compare_uint_keys);
}

const LrgVoxelBlockEntry *
lrg_voxel_block_registry_peek_entries (LrgVoxelBlockRegistry *self,
                                       guint                 *out_count)
{
	if (out_count != NULL)
		*out_count = self->entries->len;
	return (const LrgVoxelBlockEntry *) self->entries->data;
}

/* ==========================================================================
 * YAML
 * ========================================================================== */

/* face_by_key:
 * The faces a `tiles:` key names (bitmask over LrgVoxelFace), 0 if unknown. */
static guint
face_by_key (const gchar *key)
{
	if (g_strcmp0 (key, "all") == 0)
		return 0x3f;
	if (g_strcmp0 (key, "top") == 0 || g_strcmp0 (key, "pos-y") == 0)
		return 1u << LRG_VOXEL_FACE_POS_Y;
	if (g_strcmp0 (key, "bottom") == 0 || g_strcmp0 (key, "neg-y") == 0)
		return 1u << LRG_VOXEL_FACE_NEG_Y;
	if (g_strcmp0 (key, "side") == 0)
		return (1u << LRG_VOXEL_FACE_POS_X) | (1u << LRG_VOXEL_FACE_NEG_X) |
		       (1u << LRG_VOXEL_FACE_POS_Z) | (1u << LRG_VOXEL_FACE_NEG_Z);
	if (g_strcmp0 (key, "pos-x") == 0)
		return 1u << LRG_VOXEL_FACE_POS_X;
	if (g_strcmp0 (key, "neg-x") == 0)
		return 1u << LRG_VOXEL_FACE_NEG_X;
	if (g_strcmp0 (key, "pos-z") == 0)
		return 1u << LRG_VOXEL_FACE_POS_Z;
	/* front/back: the faces a facing block shows at facing 0 */
	if (g_strcmp0 (key, "neg-z") == 0 || g_strcmp0 (key, "front") == 0)
		return 1u << LRG_VOXEL_FACE_NEG_Z;
	if (g_strcmp0 (key, "back") == 0)
		return 1u << LRG_VOXEL_FACE_POS_Z;
	return 0;
}

/* parse_block:
 * Reads one `blocks:` item into @e (named), validating every key. */
/* parse_fluid:
 * A block's `fluid:` key: a boolean (water's parameters) or a mapping
 * overriding them one by one. */
static gboolean
parse_fluid (YamlNode            *node,
             LrgVoxelBlockEntry  *e,
             GError             **error)
{
	static const gchar *const keys[] = {
		"density", "viscosity", "min-level", "evaporation", "momentum", "interval", "current", NULL
	};
	LrgVoxelFluidParams p;
	YamlMapping        *fm;
	gdouble             d;
	guint64             u;

	lrg_voxel_fluid_params_init (&p);
	if (yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
	{
		gboolean on = FALSE;

		if (!lrg_voxel_yaml_bool (node, "blocks[].fluid", &on, error))
			return FALSE;
		e->fluid = on;
		if (on)
			e->fluid_params = p;
		return TRUE;
	}
	fm = lrg_voxel_yaml_mapping (node, "blocks[].fluid", error);
	if (fm == NULL || !lrg_voxel_yaml_check_keys (fm, keys, "blocks[].fluid", error))
		return FALSE;
	if (yaml_mapping_has_member (fm, "density"))
	{
		if (!lrg_voxel_yaml_double (yaml_mapping_get_member (fm, "density"), "blocks[].fluid.density",
		                            0.001, 1.0e6, &d, error))
			return FALSE;
		p.density = d;
	}
	if (yaml_mapping_has_member (fm, "viscosity"))
	{
		if (!lrg_voxel_yaml_double (yaml_mapping_get_member (fm, "viscosity"), "blocks[].fluid.viscosity",
		                            0.001, 1.0, &d, error))
			return FALSE;
		p.viscosity = d;
	}
	if (yaml_mapping_has_member (fm, "min-level"))
	{
		if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (fm, "min-level"), "blocks[].fluid.min-level",
		                          LRG_VOXEL_FLUID_FULL, &u, error))
			return FALSE;
		p.min_level = (guint) u;
	}
	if (yaml_mapping_has_member (fm, "evaporation"))
	{
		if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (fm, "evaporation"), "blocks[].fluid.evaporation",
		                          LRG_VOXEL_FLUID_FULL, &u, error))
			return FALSE;
		p.evaporation = (guint) u;
	}
	if (yaml_mapping_has_member (fm, "momentum"))
	{
		if (!lrg_voxel_yaml_double (yaml_mapping_get_member (fm, "momentum"), "blocks[].fluid.momentum",
		                            0.0, 1.0, &d, error))
			return FALSE;
		p.momentum = d;
	}
	if (yaml_mapping_has_member (fm, "interval"))
	{
		if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (fm, "interval"), "blocks[].fluid.interval",
		                          1000, &u, error))
			return FALSE;
		p.interval = (guint) u;
	}
	if (yaml_mapping_has_member (fm, "current"))
	{
		if (!lrg_voxel_yaml_double (yaml_mapping_get_member (fm, "current"), "blocks[].fluid.current",
		                            0.0, 1000.0, &d, error))
			return FALSE;
		p.current = d;
	}
	if (!lrg_voxel_fluid_params_validate (&p, error))
		return FALSE;
	e->fluid = TRUE;
	e->fluid_params = p;
	return TRUE;
}

/* parse_state_bits:
 * A 16-bit block state value: decimal, or hexadecimal with a 0x prefix
 * (state bits read best in hex). */
static gboolean
parse_state_bits (YamlNode     *node,
                  const gchar  *what,
                  guint16      *out,
                  GError      **error)
{
	const gchar *text = lrg_voxel_yaml_scalar (node);
	guint64      v;
	gboolean     ok;

	if (text != NULL && (g_str_has_prefix (text, "0x") || g_str_has_prefix (text, "0X")))
		ok = g_ascii_string_to_unsigned (text + 2, 16, 0, G_MAXUINT16, &v, NULL);
	else
		ok = text != NULL && g_ascii_string_to_unsigned (text, 10, 0, G_MAXUINT16, &v, NULL);
	if (!ok)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
		             "%s: expected a block state 0..65535 (decimal or 0x hex)", what);
		return FALSE;
	}
	*out = (guint16) v;
	return TRUE;
}

/* parse_emission_state:
 * A block's `emission-state:` mapping (0.29): `mask` (required) and
 * `value` (default: the mask, "emits while every masked bit is set").
 * A value with bits outside the mask could never match: refused. */
static gboolean
parse_emission_state (YamlNode            *node,
                      LrgVoxelBlockEntry  *e,
                      GError             **error)
{
	static const gchar *const keys[] = { "mask", "value", NULL };
	YamlMapping *sm;
	guint16      mask;
	guint16      value;

	sm = lrg_voxel_yaml_mapping (node, "blocks[].emission-state", error);
	if (sm == NULL || !lrg_voxel_yaml_check_keys (sm, keys, "blocks[].emission-state", error))
		return FALSE;
	if (!yaml_mapping_has_member (sm, "mask"))
	{
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
		                     "blocks[].emission-state: needs a mask");
		return FALSE;
	}
	if (!parse_state_bits (yaml_mapping_get_member (sm, "mask"), "blocks[].emission-state.mask", &mask, error))
		return FALSE;
	value = mask;
	if (yaml_mapping_has_member (sm, "value") &&
	    !parse_state_bits (yaml_mapping_get_member (sm, "value"), "blocks[].emission-state.value", &value, error))
		return FALSE;
	if ((value & ~mask) != 0)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
		             "blocks[].emission-state: value 0x%x has bits outside mask 0x%x",
		             (guint) value, (guint) mask);
		return FALSE;
	}
	e->emission_mask = mask;
	e->emission_value = value;
	return TRUE;
}

/* parse_box_list:
 * A `boxes:` or `collision-boxes:` sequence (0.31): 1..16 items of six
 * numbers 0..16 in sixteenths of a block, [x0, y0, z0, x1, y1, z1],
 * min below max on every axis, plus (when @tiles) an optional seventh,
 * the atlas tile all faces of that box show. Errors name the item and
 * element (`blocks[].boxes[2][4]`). */
static gboolean
parse_box_list (YamlNode     *node,
                const gchar  *what,
                gboolean      tiles,
                LrgVoxelBox  *out,
                guint        *out_n,
                GError      **error)
{
	static const gchar axis_names[3] = { 'x', 'y', 'z' };
	YamlSequence *seq;
	guint         n;
	guint         i;

	seq = lrg_voxel_yaml_sequence (node, what, error);
	if (seq == NULL)
		return FALSE;
	n = yaml_sequence_get_length (seq);
	if (n == 0 || n > LRG_VOXEL_BOX_MAX)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
		             "%s: expected 1 to %u boxes, got %u", what, (guint) LRG_VOXEL_BOX_MAX, n);
		return FALSE;
	}
	for (i = 0; i < n; i++)
	{
		g_autofree gchar *item = g_strdup_printf ("%s[%u]", what, i);
		YamlSequence     *bs;
		guint             len;
		guint             j;
		gdouble           v[6];

		bs = lrg_voxel_yaml_sequence (yaml_sequence_get_element (seq, i), item, error);
		if (bs == NULL)
			return FALSE;
		len = yaml_sequence_get_length (bs);
		if (len != 6 && !(tiles && len == 7))
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
			             tiles ? "%s: expected [x0, y0, z0, x1, y1, z1] or [x0, y0, z0, x1, y1, z1, tile]"
			                   : "%s: expected [x0, y0, z0, x1, y1, z1]",
			             item);
			return FALSE;
		}
		for (j = 0; j < 6; j++)
		{
			g_autofree gchar *elem = g_strdup_printf ("%s[%u]", item, j);

			if (!lrg_voxel_yaml_double (yaml_sequence_get_element (bs, j), elem, 0.0, 16.0, &v[j], error))
				return FALSE;
		}
		for (j = 0; j < 3; j++)
		{
			if (!(v[j] < v[j + 3]))
			{
				g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
				             "%s: %c0 must be less than %c1", item, axis_names[j], axis_names[j]);
				return FALSE;
			}
			out[i].min[j] = (gfloat) (v[j] / 16.0);
			out[i].max[j] = (gfloat) (v[j + 3] / 16.0);
		}
		out[i].tile = LRG_VOXEL_BOX_NO_TILE;
		if (len == 7)
		{
			g_autofree gchar *elem = g_strdup_printf ("%s[6]", item);
			guint64           t;

			/* a tile index, as `tile:` and `tiles:` take them */
			if (!lrg_voxel_yaml_uint (yaml_sequence_get_element (bs, 6), elem,
			                          LRG_VOXEL_BLOCK_NO_TILE - 1, &t, error))
				return FALSE;
			out[i].tile = (gint) t;
		}
	}
	*out_n = n;
	return TRUE;
}

/* parse_block_boxes:
 * A block's `boxes:` and `collision-boxes:` (0.31). `boxes:` makes the
 * block a box block (`shape: boxes` may be given or left out; any other
 * shape is refused); `shape: boxes` without boxes is refused, so is
 * `collision-boxes:` without `boxes:`. */
static gboolean
parse_block_boxes (YamlMapping         *m,
                   LrgVoxelBlockEntry  *e,
                   GError             **error)
{
	LrgVoxelBox boxes[LRG_VOXEL_BOX_MAX];
	guint       n = 0;

	if (!yaml_mapping_has_member (m, "boxes"))
	{
		if (e->shape == LRG_VOXEL_SHAPE_BOXES)
		{
			g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
			                     "blocks[].shape: boxes needs a boxes: list");
			return FALSE;
		}
		if (yaml_mapping_has_member (m, "collision-boxes"))
		{
			g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
			                     "blocks[].collision-boxes: only a block with boxes: has collision boxes");
			return FALSE;
		}
		return TRUE;
	}
	if (yaml_mapping_has_member (m, "shape") && e->shape != LRG_VOXEL_SHAPE_BOXES)
	{
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
		                     "blocks[].boxes: only a block of shape boxes has boxes");
		return FALSE;
	}
	if (!parse_box_list (yaml_mapping_get_member (m, "boxes"), "blocks[].boxes", TRUE, boxes, &n, error))
		return FALSE;
	e->shape = LRG_VOXEL_SHAPE_BOXES;
	e->boxes = g_memdup2 (boxes, sizeof (LrgVoxelBox) * n);
	e->n_boxes = (guint8) n;
	if (yaml_mapping_has_member (m, "collision-boxes"))
	{
		if (!parse_box_list (yaml_mapping_get_member (m, "collision-boxes"), "blocks[].collision-boxes",
		                     FALSE, boxes, &n, error))
			return FALSE;
		e->collision_boxes = g_memdup2 (boxes, sizeof (LrgVoxelBox) * n);
		e->n_collision_boxes = (guint8) n;
	}
	return TRUE;
}

static gboolean
parse_block (YamlMapping         *m,
             LrgVoxelBlockEntry  *e,
             GError             **error)
{
	static const gchar *const keys[] = {
		"name", "color", "mode", "tile", "tiles", "emission", "light-opacity",
		"collidable", "smooth", "roughness", "metallic", "variants", "facing", "facing-shift", "shape",
		"fluid", "emission-state", "boxes", "collision-boxes", "fluid-passable", "connects", "reaches", "made-of", NULL
	};
	const gchar *name;

	/* the caller clears @e on failure, so it must always be valid */
	memset (e, 0, sizeof (*e));
	if (!lrg_voxel_yaml_check_keys (m, keys, "blocks[]", error))
		return FALSE;
	name = lrg_voxel_yaml_scalar (yaml_mapping_get_member (m, "name"));
	if (name == NULL || *name == '\0')
	{
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
		                     "blocks[].name: every block needs a name");
		return FALSE;
	}
	entry_init (e, name);

	/* the mode first: it sets the opacity/collision defaults */
	if (yaml_mapping_has_member (m, "mode"))
	{
		gint mode;

		if (!lrg_voxel_yaml_enum (yaml_mapping_get_member (m, "mode"), LRG_TYPE_VOXEL_RENDER_MODE,
		                          "blocks[].mode", &mode, error))
			return FALSE;
		e->mode = (LrgVoxelRenderMode) mode;
		mode_defaults (e);
	}
	if (yaml_mapping_has_member (m, "color") &&
	    !lrg_voxel_yaml_color (yaml_mapping_get_member (m, "color"), "blocks[].color", e->color, error))
		return FALSE;
	if (yaml_mapping_has_member (m, "tile"))
	{
		guint64 t;
		guint   f;

		if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (m, "tile"), "blocks[].tile",
		                          LRG_VOXEL_BLOCK_NO_TILE - 1, &t, error))
			return FALSE;
		for (f = 0; f < 6; f++)
			e->tiles[f] = (guint16) t;
	}
	if (yaml_mapping_has_member (m, "tiles"))
	{
		YamlMapping *tm;
		g_autoptr(GList) tkeys = NULL;
		GList *l;
		guint  pass;

		tm = lrg_voxel_yaml_mapping (yaml_mapping_get_member (m, "tiles"), "blocks[].tiles", error);
		if (tm == NULL)
			return FALSE;
		tkeys = yaml_mapping_get_members (tm);
		/* "all" and "side" first, then single faces override them */
		for (pass = 0; pass < 2; pass++)
		{
			for (l = tkeys; l != NULL; l = l->next)
			{
				const gchar *key = l->data;
				guint        mask = face_by_key (key);
				gboolean     broad = (mask == 0x3f) || g_strcmp0 (key, "side") == 0;
				guint64      t;
				guint        f;

				if (mask == 0)
				{
					g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
					             "blocks[].tiles: unknown face '%s'", key);
					return FALSE;
				}
				if ((pass == 0) != broad)
					continue;
				if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (tm, key), "blocks[].tiles",
				                          LRG_VOXEL_BLOCK_NO_TILE - 1, &t, error))
					return FALSE;
				for (f = 0; f < 6; f++)
					if (mask & (1u << f))
						e->tiles[f] = (guint16) t;
			}
		}
	}
	if (yaml_mapping_has_member (m, "emission"))
	{
		guint64 v;

		if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (m, "emission"), "blocks[].emission",
		                          LRG_VOXEL_LIGHT_MAX, &v, error))
			return FALSE;
		e->emission = (guint8) v;
	}
	/* 0.29: emission-state: { mask, value } */
	if (yaml_mapping_has_member (m, "emission-state") &&
	    !parse_emission_state (yaml_mapping_get_member (m, "emission-state"), e, error))
		return FALSE;
	if (yaml_mapping_has_member (m, "light-opacity"))
	{
		guint64 v;

		if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (m, "light-opacity"),
		                          "blocks[].light-opacity", LRG_VOXEL_LIGHT_MAX, &v, error))
			return FALSE;
		e->opacity = (guint8) v;
	}
	if (yaml_mapping_has_member (m, "collidable") &&
	    !lrg_voxel_yaml_bool (yaml_mapping_get_member (m, "collidable"), "blocks[].collidable",
	                          &e->collidable, error))
		return FALSE;
	if (yaml_mapping_has_member (m, "smooth") &&
	    !lrg_voxel_yaml_bool (yaml_mapping_get_member (m, "smooth"), "blocks[].smooth",
	                          &e->smooth, error))
		return FALSE;
	if (yaml_mapping_has_member (m, "made-of"))
		g_set_str (&e->made_of, lrg_voxel_yaml_scalar (yaml_mapping_get_member (m, "made-of")));
	if (yaml_mapping_has_member (m, "roughness"))
	{
		gdouble v;

		if (!lrg_voxel_yaml_double (yaml_mapping_get_member (m, "roughness"), "blocks[].roughness",
		                            0.0, 1.0, &v, error))
			return FALSE;
		e->roughness = (gfloat) v;
	}
	if (yaml_mapping_has_member (m, "metallic"))
	{
		gdouble v;

		if (!lrg_voxel_yaml_double (yaml_mapping_get_member (m, "metallic"), "blocks[].metallic",
		                            0.0, 1.0, &v, error))
			return FALSE;
		e->metallic = (gfloat) v;
	}
	/* 0.35: connects: [0, 3], the networks (0..31) a pipe or machine joins */
	if (yaml_mapping_has_member (m, "connects"))
	{
		YamlSequence *seq = lrg_voxel_yaml_sequence (yaml_mapping_get_member (m, "connects"),
		                                             "blocks[].connects", error);
		guint i;

		if (seq == NULL)
			return FALSE;
		for (i = 0; i < yaml_sequence_get_length (seq); i++)
		{
			guint64 v;

			if (!lrg_voxel_yaml_uint (yaml_sequence_get_element (seq, i), "blocks[].connects[]", 31, &v, error))
				return FALSE;
			e->connects |= 1u << (guint) v;
		}
	}
	/* 0.35: reaches: true, a pipe or cable, drawn with arms to its network */
	if (yaml_mapping_has_member (m, "reaches"))
	{
		if (!lrg_voxel_yaml_bool (yaml_mapping_get_member (m, "reaches"), "blocks[].reaches", &e->reaches, error))
			return FALSE;
		if (e->reaches && (e->connects == 0 || !yaml_mapping_has_member (m, "boxes")))
		{
			g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
			                     "blocks[].reaches: needs connects: and boxes:");
			return FALSE;
		}
	}
	/* 0.20: facing: none | horizontal, facing-shift: the state bits */
	if (yaml_mapping_has_member (m, "facing"))
	{
		const gchar *f = lrg_voxel_yaml_scalar (yaml_mapping_get_member (m, "facing"));

		if (g_strcmp0 (f, "horizontal") == 0)
			e->facing = TRUE;
		else if (g_strcmp0 (f, "none") != 0)
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
			             "blocks[].facing: '%s' is not none or horizontal", f != NULL ? f : "");
			return FALSE;
		}
	}
	if (yaml_mapping_has_member (m, "facing-shift"))
	{
		guint64 v;

		if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (m, "facing-shift"), "blocks[].facing-shift",
		                          14, &v, error))
			return FALSE;
		e->facing_shift = (guint8) v;
	}
	if (!e->facing)
		e->facing_shift = 0;
	/* 0.23: shape: cube | cross */
	if (yaml_mapping_has_member (m, "shape"))
	{
		gint shape;

		if (!lrg_voxel_yaml_enum (yaml_mapping_get_member (m, "shape"), LRG_TYPE_VOXEL_SHAPE,
		                          "blocks[].shape", &shape, error))
			return FALSE;
		e->shape = (LrgVoxelShape) shape;
	}
	/* 0.31: shape: boxes with boxes: [[x0, y0, z0, x1, y1, z1(, tile)], ...]
	 * and optional collision-boxes: in the same form (without tiles) */
	if (!parse_block_boxes (m, e, error))
		return FALSE;
	/* 0.32: fluid-passable: true | false, only on a box block */
	if (yaml_mapping_has_member (m, "fluid-passable"))
	{
		gboolean passable;

		if (e->shape != LRG_VOXEL_SHAPE_BOXES)
		{
			g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
			                     "blocks[].fluid-passable: only a block with boxes: holds fluid");
			return FALSE;
		}
		if (!lrg_voxel_yaml_bool (yaml_mapping_get_member (m, "fluid-passable"), "blocks[].fluid-passable",
		                          &passable, error))
			return FALSE;
		e->fluid_passable = passable ? LRG_VOXEL_FLUID_PASSABLE_ON : LRG_VOXEL_FLUID_PASSABLE_OFF;
	}
	/* 0.26: fluid: true | { density, viscosity, ... } */
	if (yaml_mapping_has_member (m, "fluid") &&
	    !parse_fluid (yaml_mapping_get_member (m, "fluid"), e, error))
		return FALSE;
	return TRUE;
}

/* PendingVariant:
 * A `variants:` entry read before the blocks are committed: the block's
 * index in the document, the state; the target name sits in a parallel
 * array. */
typedef struct
{
	guint   block;
	guint16 state;
} PendingVariant;

/* parse_variants:
 * Reads a block's `variants:` mapping (state -> block name) into
 * @variants / @variant_names; the names are resolved by the caller. */
static gboolean
parse_variants (YamlNode   *node,
                guint       block,
                GArray     *variants,
                GPtrArray  *variant_names,
                GError    **error)
{
	YamlMapping      *vm;
	g_autoptr(GList)  keys = NULL;
	GList            *l;

	vm = lrg_voxel_yaml_mapping (node, "blocks[].variants", error);
	if (vm == NULL)
		return FALSE;
	keys = yaml_mapping_get_members (vm);
	for (l = keys; l != NULL; l = l->next)
	{
		const gchar   *key = l->data;
		const gchar   *target = lrg_voxel_yaml_scalar (yaml_mapping_get_member (vm, key));
		guint64        state = 0;
		PendingVariant pv;

		if (!g_ascii_string_to_unsigned (key, 10, 1, G_MAXUINT16, &state, NULL))
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
			             "blocks[].variants: '%s' is not a block state (1..65535)", key);
			return FALSE;
		}
		if (target == NULL || *target == '\0')
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
			             "blocks[].variants.%s: needs a block name", key);
			return FALSE;
		}
		pv.block = block;
		pv.state = (guint16) state;
		g_array_append_val (variants, pv);
		g_ptr_array_add (variant_names, g_strdup (target));
	}
	return TRUE;
}

gboolean
lrg_voxel_block_registry_load_from_data (LrgVoxelBlockRegistry  *self,
                                         const gchar            *data,
                                         gssize                  length,
                                         const gchar            *base_dir,
                                         GError                **error)
{
	static const gchar *const root_keys[] = { "atlas", "blocks", NULL };
	static const gchar *const atlas_keys[] = { "path", "tiles-x", "tiles-y", NULL };
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GArray)     parsed = NULL;
	g_autoptr(GHashTable) names = NULL;
	g_autoptr(GArray)     variants = NULL;
	g_autoptr(GPtrArray)  variant_names = NULL;
	g_autofree gchar     *atlas_path = NULL;
	guint64               atlas_x = 0;
	guint64               atlas_y = 0;
	gboolean              have_atlas = FALSE;
	YamlMapping          *root;
	guint                 first_new;
	guint                 i;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), FALSE);
	g_return_val_if_fail (data != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	parser = yaml_parser_new ();
	root = lrg_voxel_yaml_load_root (parser, data, length, "block registry", error);
	if (root == NULL || !lrg_voxel_yaml_check_keys (root, root_keys, "block registry", error))
		return FALSE;

	/* atlas */
	if (yaml_mapping_has_member (root, "atlas"))
	{
		YamlMapping *am;
		const gchar *path;

		am = lrg_voxel_yaml_mapping (yaml_mapping_get_member (root, "atlas"), "atlas", error);
		if (am == NULL || !lrg_voxel_yaml_check_keys (am, atlas_keys, "atlas", error))
			return FALSE;
		path = lrg_voxel_yaml_scalar (yaml_mapping_get_member (am, "path"));
		if (path == NULL || *path == '\0')
		{
			g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
			                     "atlas.path: missing");
			return FALSE;
		}
		if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (am, "tiles-x"), "atlas.tiles-x", 4096,
		                          &atlas_x, error) ||
		    !lrg_voxel_yaml_uint (yaml_mapping_get_member (am, "tiles-y"), "atlas.tiles-y", 4096,
		                          &atlas_y, error))
			return FALSE;
		if (atlas_x == 0 || atlas_y == 0)
		{
			g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
			                     "atlas: tiles-x and tiles-y must be at least 1");
			return FALSE;
		}
		if (base_dir != NULL && !g_path_is_absolute (path))
			atlas_path = g_build_filename (base_dir, path, NULL);
		else
			atlas_path = g_strdup (path);
		have_atlas = TRUE;
	}

	/* blocks: parse every entry before adding any */
	parsed = g_array_new (FALSE, FALSE, sizeof (LrgVoxelBlockEntry));
	g_array_set_clear_func (parsed, entry_clear);
	names = g_hash_table_new (g_str_hash, g_str_equal);
	variants = g_array_new (FALSE, FALSE, sizeof (PendingVariant));
	variant_names = g_ptr_array_new_with_free_func (g_free);
	if (yaml_mapping_has_member (root, "blocks"))
	{
		YamlSequence *seq;

		seq = lrg_voxel_yaml_sequence (yaml_mapping_get_member (root, "blocks"), "blocks", error);
		if (seq == NULL)
			return FALSE;
		for (i = 0; i < yaml_sequence_get_length (seq); i++)
		{
			LrgVoxelBlockEntry e;
			YamlMapping       *m;

			m = lrg_voxel_yaml_mapping (yaml_sequence_get_element (seq, i), "blocks[]", error);
			if (m == NULL)
				return FALSE;
			if (!parse_block (m, &e, error))
			{
				entry_clear (&e);
				return FALSE;
			}
			if (g_hash_table_contains (self->by_name, e.name) ||
			    g_hash_table_contains (names, e.name))
			{
				g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
				             "blocks[].name: '%s' is defined twice", e.name);
				entry_clear (&e);
				return FALSE;
			}
			g_array_append_val (parsed, e);
			g_hash_table_add (names, g_array_index (parsed, LrgVoxelBlockEntry, parsed->len - 1).name);
			if (yaml_mapping_has_member (m, "variants") &&
			    !parse_variants (yaml_mapping_get_member (m, "variants"), parsed->len - 1,
			                     variants, variant_names, error))
				return FALSE;
		}
	}

	/* variants name blocks of the registry or of this document */
	for (i = 0; i < variants->len; i++)
	{
		const gchar *target = g_ptr_array_index (variant_names, i);

		if (!g_hash_table_contains (self->by_name, target) && !g_hash_table_contains (names, target))
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
			             "blocks[].variants: no block named '%s'", target);
			return FALSE;
		}
	}
	if (self->entries->len + parsed->len > (guint) LRG_VOXEL_MAX_ID + 1)
	{
		g_set_error_literal (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
		                     "blocks: more blocks than voxel ids");
		return FALSE;
	}

	/* commit */
	first_new = self->entries->len;
	if (have_atlas)
		lrg_voxel_block_registry_set_atlas (self, atlas_path, (guint) atlas_x, (guint) atlas_y);
	for (i = 0; i < parsed->len; i++)
	{
		LrgVoxelBlockEntry *src = &g_array_index (parsed, LrgVoxelBlockEntry, i);
		LrgVoxelBlockEntry  e = *src;
		guint16             id;

		entry_dup_owned (&e);
		id = (guint16) self->entries->len;
		g_array_append_val (self->entries, e);
		g_hash_table_insert (self->by_name, g_strdup (e.name), GUINT_TO_POINTER ((guint) id + 1));
	}
	/* the variants, once every block has its id */
	for (i = 0; i < variants->len; i++)
	{
		const PendingVariant *pv = &g_array_index (variants, PendingVariant, i);
		guint16 id = (guint16) (first_new + pv->block);
		guint16 visual = lrg_voxel_block_registry_lookup (self, g_ptr_array_index (variant_names, i));

		if (visual != id)
			g_hash_table_insert (self->variants, variant_key (id, pv->state),
			                     GUINT_TO_POINTER ((guint) visual + 1));
	}
	self->revision++;
	return TRUE;
}

gboolean
lrg_voxel_block_registry_load_from_file (LrgVoxelBlockRegistry  *self,
                                         const gchar            *path,
                                         GError                **error)
{
	g_autofree gchar *data = NULL;
	g_autofree gchar *dir = NULL;
	gsize             len;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);

	if (!g_file_get_contents (path, &data, &len, &local))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO,
		             "Cannot read block registry '%s': %s", path, local->message);
		return FALSE;
	}
	dir = g_path_get_dirname (path);
	return lrg_voxel_block_registry_load_from_data (self, data, (gssize) len, dir, error);
}

/* append_box_list:
 * Writes @n boxes as a `@key:` list in sixteenths, with the tile as a
 * seventh element when a box has one (0.31). */
static void
append_box_list (GString           *out,
                 const gchar       *key,
                 const LrgVoxelBox *boxes,
                 guint              n)
{
	guint i;
	guint j;

	g_string_append_printf (out, "    %s:\n", key);
	for (i = 0; i < n; i++)
	{
		g_string_append (out, "      - [");
		for (j = 0; j < 6; j++)
		{
			gchar  num[G_ASCII_DTOSTR_BUF_SIZE];
			gfloat v = (j < 3) ? boxes[i].min[j] : boxes[i].max[j - 3];

			g_string_append_printf (out, "%s%s", (j > 0) ? ", " : "",
			                        g_ascii_dtostr (num, sizeof (num), (gdouble) v * 16.0));
		}
		if (boxes[i].tile != LRG_VOXEL_BOX_NO_TILE)
			g_string_append_printf (out, ", %d", boxes[i].tile);
		g_string_append (out, "]\n");
	}
}

gchar *
lrg_voxel_block_registry_to_data (LrgVoxelBlockRegistry *self)
{
	g_autoptr(GEnumClass) modes = NULL;
	GString *out;
	guint    i;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), NULL);

	modes = g_type_class_ref (LRG_TYPE_VOXEL_RENDER_MODE);
	out = g_string_new ("# libregnum voxel block registry\n");
	if (self->atlas_path != NULL)
	{
		g_autofree gchar *quoted = g_strescape (self->atlas_path, NULL);

		g_string_append_printf (out, "atlas:\n  path: \"%s\"\n  tiles-x: %u\n  tiles-y: %u\n",
		                        quoted, self->atlas_tiles_x, self->atlas_tiles_y);
	}
	g_string_append (out, "blocks:\n");
	for (i = 1; i < self->entries->len; i++)
	{
		LrgVoxelBlockEntry *e = &g_array_index (self->entries, LrgVoxelBlockEntry, i);
		g_autofree gchar   *quoted = g_strescape (e->name, NULL);
		gchar rough[G_ASCII_DTOSTR_BUF_SIZE];
		gchar metal[G_ASCII_DTOSTR_BUF_SIZE];
		guint f;

		g_string_append_printf (out, "  - name: \"%s\"\n", quoted);
		g_string_append_printf (out, "    mode: %s\n",
		                        g_enum_get_value (modes, e->mode)->value_nick);
		g_string_append_printf (out, "    color: \"#%02x%02x%02x%02x\"\n",
		                        e->color[0], e->color[1], e->color[2], e->color[3]);
		g_string_append (out, "    tiles:\n");
		for (f = 0; f < 6; f++)
		{
			static const gchar *const face_keys[] = {
				"pos-x", "neg-x", "pos-y", "neg-y", "pos-z", "neg-z"
			};

			if (e->tiles[f] != LRG_VOXEL_BLOCK_NO_TILE)
				g_string_append_printf (out, "      %s: %u\n", face_keys[f], (guint) e->tiles[f]);
		}
		if (out->str[out->len - 2] == ':')
			g_string_truncate (out, out->len - strlen ("    tiles:\n"));
		g_string_append_printf (out, "    emission: %u\n", (guint) e->emission);
		if (e->emission_mask != 0)
			g_string_append_printf (out, "    emission-state:\n      mask: 0x%x\n      value: 0x%x\n",
			                        (guint) e->emission_mask, (guint) e->emission_value);
		g_string_append_printf (out, "    light-opacity: %u\n", (guint) e->opacity);
		g_string_append_printf (out, "    collidable: %s\n", e->collidable ? "true" : "false");
		if (e->smooth)
			g_string_append (out, "    smooth: true\n");
		g_string_append_printf (out, "    roughness: %s\n",
		                        g_ascii_dtostr (rough, sizeof (rough), (gdouble) e->roughness));
		g_string_append_printf (out, "    metallic: %s\n",
		                        g_ascii_dtostr (metal, sizeof (metal), (gdouble) e->metallic));
		if (e->made_of != NULL)
		{
			g_autofree gchar *made = g_strescape (e->made_of, NULL);

			g_string_append_printf (out, "    made-of: \"%s\"\n", made);
		}
		if (e->facing)
			g_string_append_printf (out, "    facing: horizontal\n    facing-shift: %u\n",
			                        (guint) e->facing_shift);
		if (e->connects != 0)
		{
			const gchar *sep = "";
			guint        bit;

			g_string_append (out, "    connects: [");
			for (bit = 0; bit < 32; bit++)
				if ((e->connects & (1u << bit)) != 0)
				{
					g_string_append_printf (out, "%s%u", sep, bit);
					sep = ", ";
				}
			g_string_append (out, "]\n");
			if (e->reaches)
				g_string_append (out, "    reaches: true\n");
		}
		if (e->shape == LRG_VOXEL_SHAPE_CROSS)
			g_string_append (out, "    shape: cross\n");
		if (e->shape == LRG_VOXEL_SHAPE_BOXES)
		{
			g_string_append (out, "    shape: boxes\n");
			append_box_list (out, "boxes", e->boxes, e->n_boxes);
			if (e->collision_boxes != NULL)
				append_box_list (out, "collision-boxes", e->collision_boxes, e->n_collision_boxes);
			/* 0.32: only when set, so automatic stays automatic */
			if (e->fluid_passable != LRG_VOXEL_FLUID_PASSABLE_AUTO)
				g_string_append_printf (out, "    fluid-passable: %s\n",
				                        (e->fluid_passable == LRG_VOXEL_FLUID_PASSABLE_ON) ? "true" : "false");
		}
		if (e->fluid)
		{
			gchar dens[G_ASCII_DTOSTR_BUF_SIZE];
			gchar visc[G_ASCII_DTOSTR_BUF_SIZE];
			gchar mom[G_ASCII_DTOSTR_BUF_SIZE];
			gchar cur[G_ASCII_DTOSTR_BUF_SIZE];

			g_string_append_printf (out,
			                        "    fluid:\n      density: %s\n      viscosity: %s\n"
			                        "      min-level: %u\n      evaporation: %u\n      momentum: %s\n"
			                        "      interval: %u\n      current: %s\n",
			                        g_ascii_dtostr (dens, sizeof (dens), e->fluid_params.density),
			                        g_ascii_dtostr (visc, sizeof (visc), e->fluid_params.viscosity),
			                        e->fluid_params.min_level, e->fluid_params.evaporation,
			                        g_ascii_dtostr (mom, sizeof (mom), e->fluid_params.momentum),
			                        e->fluid_params.interval,
			                        g_ascii_dtostr (cur, sizeof (cur), e->fluid_params.current));
		}

		/* this block's variants, by state */
		{
			g_autoptr(GList) vkeys = sorted_variant_keys (self);
			GList           *l;
			gboolean         first = TRUE;

			for (l = vkeys; l != NULL; l = l->next)
			{
				guint             k = GPOINTER_TO_UINT (l->data);
				guint             visual;
				g_autofree gchar *vq = NULL;

				if ((k >> 16) != i)
					continue;
				visual = GPOINTER_TO_UINT (g_hash_table_lookup (self->variants, l->data)) - 1;
				if (first)
					g_string_append (out, "    variants:\n");
				first = FALSE;
				vq = g_strescape (g_array_index (self->entries, LrgVoxelBlockEntry, visual).name, NULL);
				g_string_append_printf (out, "      %u: \"%s\"\n", k & 0xffffu, vq);
			}
		}
	}
	return g_string_free (out, FALSE);
}

guint64
lrg_voxel_block_registry_checksum (LrgVoxelBlockRegistry *self)
{
	guint64 h;
	guint   i;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (self), 0);

	h = LRG_VOXEL_FNV64_OFFSET;
	for (i = 0; i < self->entries->len; i++)
	{
		LrgVoxelBlockEntry *e = &g_array_index (self->entries, LrgVoxelBlockEntry, i);
		guint8 b[24];
		guint  f;

		h = lrg_voxel_fnv64 (h, e->name, strlen (e->name) + 1);
		memcpy (b, e->color, 4);
		b[4] = (guint8) e->mode;
		b[5] = e->emission;
		b[6] = e->opacity;
		b[7] = (guint8) (e->collidable ? 1 : 0);
		for (f = 0; f < 6; f++)
		{
			b[8 + f * 2] = (guint8) (e->tiles[f] & 0xff);
			b[9 + f * 2] = (guint8) (e->tiles[f] >> 8);
		}
		b[20] = (guint8) lrintf (e->roughness * 255.0f);
		b[21] = (guint8) lrintf (e->metallic * 255.0f);
		b[22] = (guint8) (e->smooth ? 1 : 0);
		b[23] = 0;
		h = lrg_voxel_fnv64 (h, b, sizeof (b));
	}
	/* facing blocks only when there are any (registries without hash as
	 * they did before 0.20) */
	for (i = 0; i < self->entries->len; i++)
	{
		LrgVoxelBlockEntry *e = &g_array_index (self->entries, LrgVoxelBlockEntry, i);

		if (e->facing)
		{
			guint8 b[4];

			b[0] = (guint8) (i & 0xff);
			b[1] = (guint8) (i >> 8);
			b[2] = 1;
			b[3] = e->facing_shift;
			h = lrg_voxel_fnv64 (h, b, sizeof (b));
		}
	}
	/* what blocks are made of, only where it is said (0.38); the 36 below is a mark
	 * in the checksum and no version, it stays */
	for (i = 0; i < self->entries->len; i++)
	{
		LrgVoxelBlockEntry *e = &g_array_index (self->entries, LrgVoxelBlockEntry, i);

		if (e->made_of != NULL)
		{
			guint8 b[4];

			b[0] = (guint8) (i & 0xff);
			b[1] = (guint8) (i >> 8);
			b[2] = 36;
			b[3] = 0;
			h = lrg_voxel_fnv64 (h, b, sizeof (b));
			h = lrg_voxel_fnv64 (h, e->made_of, strlen (e->made_of) + 1);
		}
	}
	/* cross blocks only when there are any (registries without hash as
	 * they did before 0.23) */
	for (i = 0; i < self->entries->len; i++)
	{
		LrgVoxelBlockEntry *e = &g_array_index (self->entries, LrgVoxelBlockEntry, i);

		if (e->shape != LRG_VOXEL_SHAPE_CUBE)
		{
			guint8 b[4];

			b[0] = (guint8) (i & 0xff);
			b[1] = (guint8) (i >> 8);
			b[2] = 2;
			b[3] = (guint8) e->shape;
			h = lrg_voxel_fnv64 (h, b, sizeof (b));
		}
	}
	/* connecting blocks only when there are any (0.35) */
	for (i = 0; i < self->entries->len; i++)
	{
		LrgVoxelBlockEntry *e = &g_array_index (self->entries, LrgVoxelBlockEntry, i);

		if (e->connects != 0)
		{
			guint8 b[8];
			guint  k;

			b[0] = (guint8) (i & 0xff);
			b[1] = (guint8) (i >> 8);
			b[2] = 34;
			b[3] = (guint8) (e->reaches ? 1 : 0);
			for (k = 0; k < 4; k++)
				b[4 + k] = (guint8) (e->connects >> (k * 8));
			h = lrg_voxel_fnv64 (h, b, sizeof (b));
		}
	}
	/* box shapes (0.31): only box blocks hash their boxes, in
	 * sixty-fourths of a block, so registries without them hash as they
	 * did before */
	for (i = 0; i < self->entries->len; i++)
	{
		LrgVoxelBlockEntry *e = &g_array_index (self->entries, LrgVoxelBlockEntry, i);
		guint               set;

		if (e->shape != LRG_VOXEL_SHAPE_BOXES)
			continue;
		for (set = 0; set < 2; set++)
		{
			const LrgVoxelBox *bx = (set == 0) ? e->boxes : e->collision_boxes;
			guint              n = (set == 0) ? e->n_boxes : e->n_collision_boxes;
			guint              k;

			for (k = 0; bx != NULL && k < n; k++)
			{
				guint8 b[13];
				guint  a;

				b[0] = (guint8) (i & 0xff);
				b[1] = (guint8) (i >> 8);
				b[2] = (guint8) (5 + set);
				for (a = 0; a < 3; a++)
				{
					b[3 + a] = (guint8) lrintf (bx[k].min[a] * 64.0f);
					b[6 + a] = (guint8) lrintf (bx[k].max[a] * 64.0f);
				}
				b[9] = (guint8) (bx[k].tile & 0xff);
				b[10] = (guint8) ((bx[k].tile >> 8) & 0xff);
				b[11] = (guint8) ((bx[k].tile >> 16) & 0xff);
				b[12] = (guint8) k;
				h = lrg_voxel_fnv64 (h, b, sizeof (b));
			}
		}
	}
	/* fluid-passable (0.32) only where it is set, so registries without
	 * the setting hash as they did before */
	for (i = 0; i < self->entries->len; i++)
	{
		LrgVoxelBlockEntry *e = &g_array_index (self->entries, LrgVoxelBlockEntry, i);

		if (e->fluid_passable != LRG_VOXEL_FLUID_PASSABLE_AUTO)
		{
			guint8 b[4];

			b[0] = (guint8) (i & 0xff);
			b[1] = (guint8) (i >> 8);
			b[2] = 7;
			b[3] = e->fluid_passable;
			h = lrg_voxel_fnv64 (h, b, sizeof (b));
		}
	}
	/* fluids only when there are any (registries without hash as they
	 * did before 0.26); the parameters in a fixed little-endian form */
	for (i = 0; i < self->entries->len; i++)
	{
		LrgVoxelBlockEntry *e = &g_array_index (self->entries, LrgVoxelBlockEntry, i);

		if (e->fluid)
		{
			guint64 v[7];
			guint8  b[3 + sizeof (v)];
			guint   j;

			v[0] = (guint64) llround (e->fluid_params.density * 1000.0);
			v[1] = (guint64) llround (e->fluid_params.viscosity * 1.0e6);
			v[2] = e->fluid_params.min_level;
			v[3] = e->fluid_params.evaporation;
			v[4] = (guint64) llround (e->fluid_params.momentum * 1.0e6);
			v[5] = e->fluid_params.interval;
			v[6] = (guint64) llround (e->fluid_params.current * 1.0e6);
			b[0] = (guint8) (i & 0xff);
			b[1] = (guint8) (i >> 8);
			b[2] = 3;
			for (j = 0; j < sizeof (v); j++)
				b[3 + j] = (guint8) (v[j / 8] >> ((j % 8) * 8));
			h = lrg_voxel_fnv64 (h, b, sizeof (b));
		}
	}
	/* emission conditions only when there are any (registries without
	 * hash as they did before 0.29) */
	for (i = 0; i < self->entries->len; i++)
	{
		LrgVoxelBlockEntry *e = &g_array_index (self->entries, LrgVoxelBlockEntry, i);

		if (e->emission_mask != 0)
		{
			guint8 b[7];

			b[0] = (guint8) (i & 0xff);
			b[1] = (guint8) (i >> 8);
			b[2] = 4;
			b[3] = (guint8) (e->emission_mask & 0xff);
			b[4] = (guint8) (e->emission_mask >> 8);
			b[5] = (guint8) (e->emission_value & 0xff);
			b[6] = (guint8) (e->emission_value >> 8);
			h = lrg_voxel_fnv64 (h, b, sizeof (b));
		}
	}
	/* variants only when there are any: registries without them hash as
	 * they did before 0.19 */
	if (g_hash_table_size (self->variants) > 0)
	{
		g_autoptr(GList) vkeys = sorted_variant_keys (self);
		GList           *l;

		for (l = vkeys; l != NULL; l = l->next)
		{
			guint  k = GPOINTER_TO_UINT (l->data);
			guint  v = GPOINTER_TO_UINT (g_hash_table_lookup (self->variants, l->data)) - 1;
			guint8 b[6];

			b[0] = (guint8) ((k >> 16) & 0xff);
			b[1] = (guint8) (k >> 24);
			b[2] = (guint8) (k & 0xff);
			b[3] = (guint8) ((k >> 8) & 0xff);
			b[4] = (guint8) (v & 0xff);
			b[5] = (guint8) (v >> 8);
			h = lrg_voxel_fnv64 (h, b, sizeof (b));
		}
	}
	return h;
}
