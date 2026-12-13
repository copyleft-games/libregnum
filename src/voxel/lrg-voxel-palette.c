/* lrg-voxel-palette.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * 256-entry voxel art palette with per-entry materials.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <string.h>

#include "lrg-voxel-palette.h"
#include "lrg-voxel-private.h"
#include "../lrg-log.h"

typedef struct
{
	guint8               rgba[4];
	LrgVoxelMaterialKind kind;
	gfloat               roughness;
	gfloat               metallic;
	gfloat               emission;
} PaletteEntry;

struct _LrgVoxelPalette
{
	GObject      parent_instance;

	PaletteEntry entries[LRG_VOXEL_PALETTE_SIZE];
};

G_DEFINE_FINAL_TYPE (LrgVoxelPalette, lrg_voxel_palette, G_TYPE_OBJECT)

/* earth, foliage and skin tones for entries 241..255 */
static const guint8 extra_tones[15][3] = {
	{ 0x8b, 0x5a, 0x2b }, { 0x6b, 0x44, 0x23 }, { 0x4a, 0x2f, 0x1a },
	{ 0xc2, 0xa2, 0x6b }, { 0xe0, 0xc8, 0x8a }, { 0x5d, 0x8a, 0x3a },
	{ 0x3e, 0x6b, 0x2a }, { 0x2a, 0x4a, 0x1e }, { 0x9c, 0xc4, 0x5a },
	{ 0xf1, 0xc2, 0x9b }, { 0xd9, 0xa0, 0x76 }, { 0xa8, 0x6f, 0x4c },
	{ 0x70, 0x47, 0x30 }, { 0x4b, 0x8f, 0xd6 }, { 0xd8, 0x4b, 0x3a }
};

static void
lrg_voxel_palette_class_init (LrgVoxelPaletteClass *klass)
{
}

static void
lrg_voxel_palette_init (LrgVoxelPalette *self)
{
	guint i;

	/* every entry diffuse; 0 transparent */
	for (i = 0; i < LRG_VOXEL_PALETTE_SIZE; i++)
	{
		PaletteEntry *e = &self->entries[i];

		e->rgba[0] = e->rgba[1] = e->rgba[2] = 0;
		e->rgba[3] = (i == 0) ? 0 : 255;
		e->kind = LRG_VOXEL_MATERIAL_DIFFUSE;
		e->roughness = 0.9f;
		e->metallic = 0.0f;
		e->emission = 0.0f;
	}

	/* 1..216: 6x6x6 colour cube */
	for (i = 0; i < 216; i++)
	{
		PaletteEntry *e = &self->entries[1 + i];

		e->rgba[0] = (guint8) ((i % 6) * 51);
		e->rgba[1] = (guint8) (((i / 6) % 6) * 51);
		e->rgba[2] = (guint8) ((i / 36) * 51);
	}

	/* 217..240: 24 greys from near black to white */
	for (i = 0; i < 24; i++)
	{
		PaletteEntry *e = &self->entries[217 + i];
		guint8 v = (guint8) (8 + (i * 247) / 23);

		e->rgba[0] = e->rgba[1] = e->rgba[2] = v;
	}

	/* 241..255: tones */
	for (i = 0; i < 15; i++)
		memcpy (self->entries[241 + i].rgba, extra_tones[i], 3);
}

LrgVoxelPalette *
lrg_voxel_palette_new (void)
{
	return g_object_new (LRG_TYPE_VOXEL_PALETTE, NULL);
}

LrgVoxelPalette *
lrg_voxel_palette_copy (LrgVoxelPalette *self)
{
	LrgVoxelPalette *copy;

	g_return_val_if_fail (LRG_IS_VOXEL_PALETTE (self), NULL);

	copy = lrg_voxel_palette_new ();
	memcpy (copy->entries, self->entries, sizeof (self->entries));
	return copy;
}

void
lrg_voxel_palette_set_color (LrgVoxelPalette *self,
                             guint            index,
                             guint8           r,
                             guint8           g,
                             guint8           b,
                             guint8           a)
{
	g_return_if_fail (LRG_IS_VOXEL_PALETTE (self));

	if (index == 0 || index >= LRG_VOXEL_PALETTE_SIZE)
		return;
	self->entries[index].rgba[0] = r;
	self->entries[index].rgba[1] = g;
	self->entries[index].rgba[2] = b;
	self->entries[index].rgba[3] = a;
}

void
lrg_voxel_palette_get_color (LrgVoxelPalette *self,
                             guint            index,
                             guint8          *out_rgba)
{
	g_return_if_fail (LRG_IS_VOXEL_PALETTE (self));
	g_return_if_fail (out_rgba != NULL);

	if (index >= LRG_VOXEL_PALETTE_SIZE)
		index = 0;
	memcpy (out_rgba, self->entries[index].rgba, 4);
}

void
lrg_voxel_palette_set_material (LrgVoxelPalette      *self,
                                guint                 index,
                                LrgVoxelMaterialKind  kind,
                                gfloat                roughness,
                                gfloat                metallic,
                                gfloat                emission)
{
	PaletteEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_PALETTE (self));
	g_return_if_fail (kind <= LRG_VOXEL_MATERIAL_EMIT);

	if (index == 0 || index >= LRG_VOXEL_PALETTE_SIZE)
		return;
	e = &self->entries[index];
	e->kind = kind;
	e->roughness = isfinite (roughness) ? CLAMP (roughness, 0.0f, 1.0f) : 0.9f;
	e->metallic = isfinite (metallic) ? CLAMP (metallic, 0.0f, 1.0f) : 0.0f;
	e->emission = (isfinite (emission) && emission > 0.0f) ? emission : 0.0f;
}

void
lrg_voxel_palette_get_material (LrgVoxelPalette      *self,
                                guint                 index,
                                LrgVoxelMaterialKind *out_kind,
                                gfloat               *out_roughness,
                                gfloat               *out_metallic,
                                gfloat               *out_emission)
{
	PaletteEntry *e;

	g_return_if_fail (LRG_IS_VOXEL_PALETTE (self));

	if (index >= LRG_VOXEL_PALETTE_SIZE)
		index = 0;
	e = &self->entries[index];
	if (out_kind != NULL)
		*out_kind = e->kind;
	if (out_roughness != NULL)
		*out_roughness = e->roughness;
	if (out_metallic != NULL)
		*out_metallic = e->metallic;
	if (out_emission != NULL)
		*out_emission = e->emission;
}

guint8
lrg_voxel_palette_find_nearest (LrgVoxelPalette *self,
                                guint8           r,
                                guint8           g,
                                guint8           b,
                                guint8           a)
{
	guint   best;
	guint64 best_d;
	guint   i;

	g_return_val_if_fail (LRG_IS_VOXEL_PALETTE (self), 1);

	best = 1;
	best_d = G_MAXUINT64;
	for (i = 1; i < LRG_VOXEL_PALETTE_SIZE; i++)
	{
		const guint8 *c = self->entries[i].rgba;
		gint64 dr = (gint64) c[0] - r;
		gint64 dg = (gint64) c[1] - g;
		gint64 db = (gint64) c[2] - b;
		gint64 da = (gint64) c[3] - a;
		guint64 d = (guint64) (2 * dr * dr + 4 * dg * dg + 3 * db * db + 2 * da * da);

		if (d < best_d)
		{
			best_d = d;
			best = i;
		}
	}
	return (guint8) best;
}

LrgVoxelBlockRegistry *
lrg_voxel_palette_to_registry (LrgVoxelPalette *self)
{
	LrgVoxelBlockRegistry *reg;
	guint i;

	g_return_val_if_fail (LRG_IS_VOXEL_PALETTE (self), NULL);

	reg = lrg_voxel_block_registry_new ();
	for (i = 1; i < LRG_VOXEL_PALETTE_SIZE; i++)
	{
		const PaletteEntry *e = &self->entries[i];
		g_autofree gchar   *name = g_strdup_printf ("color-%u", i);
		guint16             id;

		id = lrg_voxel_block_registry_add (reg, name, NULL);
		g_assert (id == i);
		if (e->kind == LRG_VOXEL_MATERIAL_GLASS || e->rgba[3] < 255)
			lrg_voxel_block_registry_set_render_mode (reg, id, LRG_VOXEL_RENDER_TRANSPARENT);
		lrg_voxel_block_registry_set_color (reg, id, e->rgba[0], e->rgba[1], e->rgba[2], e->rgba[3]);
		lrg_voxel_block_registry_set_material (reg, id, e->roughness,
		                                       (e->kind == LRG_VOXEL_MATERIAL_METAL) ? e->metallic : 0.0f);
		if (e->kind == LRG_VOXEL_MATERIAL_EMIT && e->emission > 0.0f)
			lrg_voxel_block_registry_set_emission (reg, id,
			                                       (guint) MIN (lrintf (e->emission * 15.0f), 15L));
	}
	return reg;
}

guint64
lrg_voxel_palette_checksum (LrgVoxelPalette *self)
{
	guint64 h;
	guint   i;

	g_return_val_if_fail (LRG_IS_VOXEL_PALETTE (self), 0);

	h = LRG_VOXEL_FNV64_OFFSET;
	for (i = 0; i < LRG_VOXEL_PALETTE_SIZE; i++)
	{
		const PaletteEntry *e = &self->entries[i];
		guint8 b[8];

		memcpy (b, e->rgba, 4);
		b[4] = (guint8) e->kind;
		b[5] = (guint8) lrintf (e->roughness * 255.0f);
		b[6] = (guint8) lrintf (e->metallic * 255.0f);
		b[7] = (guint8) MIN (lrintf (e->emission * 32.0f), 255L);
		h = lrg_voxel_fnv64 (h, b, sizeof (b));
	}
	return h;
}
