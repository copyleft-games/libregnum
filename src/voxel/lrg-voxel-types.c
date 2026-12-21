/* lrg-voxel-types.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Error domain, enum GTypes and coordinate helpers of the voxel module.
 */

#include "config.h"

#include "lrg-voxel-types.h"

/* 21 bits per axis in a packed chunk key */
#define KEY_BITS  (21)
#define KEY_MASK  ((((gint64) 1) << KEY_BITS) - 1)
#define KEY_MIN   (-(1 << (KEY_BITS - 1)))
#define KEY_MAX   ((1 << (KEY_BITS - 1)) - 1)

GQuark
lrg_voxel_error_quark (void)
{
	return g_quark_from_static_string ("lrg-voxel-error-quark");
}

/* register_enum:
 * Registers @values as an enum GType named @name once. */
static GType
register_enum (gsize            *once,
               const gchar      *name,
               const GEnumValue *values)
{
	if (g_once_init_enter (once))
	{
		GType type;

		type = g_enum_register_static (g_intern_static_string (name), values);
		g_once_init_leave (once, type);
	}
	return (GType) *once;
}

GType
lrg_voxel_error_get_type (void)
{
	static gsize once = 0;
	static const GEnumValue values[] = {
		{ LRG_VOXEL_ERROR_FAILED, "LRG_VOXEL_ERROR_FAILED", "failed" },
		{ LRG_VOXEL_ERROR_INVALID_ARGUMENT, "LRG_VOXEL_ERROR_INVALID_ARGUMENT", "invalid-argument" },
		{ LRG_VOXEL_ERROR_CORRUPT, "LRG_VOXEL_ERROR_CORRUPT", "corrupt" },
		{ LRG_VOXEL_ERROR_VERSION, "LRG_VOXEL_ERROR_VERSION", "version" },
		{ LRG_VOXEL_ERROR_PARSE, "LRG_VOXEL_ERROR_PARSE", "parse" },
		{ LRG_VOXEL_ERROR_IO, "LRG_VOXEL_ERROR_IO", "io" },
		{ LRG_VOXEL_ERROR_UNSUPPORTED, "LRG_VOXEL_ERROR_UNSUPPORTED", "unsupported" },
		{ LRG_VOXEL_ERROR_STALE, "LRG_VOXEL_ERROR_STALE", "stale" },
		{ LRG_VOXEL_ERROR_UNKNOWN_BLOCK, "LRG_VOXEL_ERROR_UNKNOWN_BLOCK", "unknown-block" },
		{ 0, NULL, NULL }
	};

	return register_enum (&once, "LrgVoxelError", values);
}

GType
lrg_voxel_face_get_type (void)
{
	static gsize once = 0;
	static const GEnumValue values[] = {
		{ LRG_VOXEL_FACE_POS_X, "LRG_VOXEL_FACE_POS_X", "pos-x" },
		{ LRG_VOXEL_FACE_NEG_X, "LRG_VOXEL_FACE_NEG_X", "neg-x" },
		{ LRG_VOXEL_FACE_POS_Y, "LRG_VOXEL_FACE_POS_Y", "pos-y" },
		{ LRG_VOXEL_FACE_NEG_Y, "LRG_VOXEL_FACE_NEG_Y", "neg-y" },
		{ LRG_VOXEL_FACE_POS_Z, "LRG_VOXEL_FACE_POS_Z", "pos-z" },
		{ LRG_VOXEL_FACE_NEG_Z, "LRG_VOXEL_FACE_NEG_Z", "neg-z" },
		{ LRG_VOXEL_FACE_NONE, "LRG_VOXEL_FACE_NONE", "none" },
		{ 0, NULL, NULL }
	};

	return register_enum (&once, "LrgVoxelFace", values);
}

GType
lrg_voxel_render_mode_get_type (void)
{
	static gsize once = 0;
	static const GEnumValue values[] = {
		{ LRG_VOXEL_RENDER_OPAQUE, "LRG_VOXEL_RENDER_OPAQUE", "opaque" },
		{ LRG_VOXEL_RENDER_CUTOUT, "LRG_VOXEL_RENDER_CUTOUT", "cutout" },
		{ LRG_VOXEL_RENDER_TRANSPARENT, "LRG_VOXEL_RENDER_TRANSPARENT", "transparent" },
		{ LRG_VOXEL_RENDER_LIQUID, "LRG_VOXEL_RENDER_LIQUID", "liquid" },
		{ LRG_VOXEL_RENDER_INVISIBLE, "LRG_VOXEL_RENDER_INVISIBLE", "invisible" },
		{ 0, NULL, NULL }
	};

	return register_enum (&once, "LrgVoxelRenderMode", values);
}

GType
lrg_voxel_material_kind_get_type (void)
{
	static gsize once = 0;
	static const GEnumValue values[] = {
		{ LRG_VOXEL_MATERIAL_DIFFUSE, "LRG_VOXEL_MATERIAL_DIFFUSE", "diffuse" },
		{ LRG_VOXEL_MATERIAL_METAL, "LRG_VOXEL_MATERIAL_METAL", "metal" },
		{ LRG_VOXEL_MATERIAL_GLASS, "LRG_VOXEL_MATERIAL_GLASS", "glass" },
		{ LRG_VOXEL_MATERIAL_EMIT, "LRG_VOXEL_MATERIAL_EMIT", "emit" },
		{ 0, NULL, NULL }
	};

	return register_enum (&once, "LrgVoxelMaterialKind", values);
}

GType
lrg_voxel_shape_get_type (void)
{
	static gsize once = 0;
	static const GEnumValue values[] = {
		{ LRG_VOXEL_SHAPE_CUBE, "LRG_VOXEL_SHAPE_CUBE", "cube" },
		{ LRG_VOXEL_SHAPE_CROSS, "LRG_VOXEL_SHAPE_CROSS", "cross" },
		{ LRG_VOXEL_SHAPE_BOXES, "LRG_VOXEL_SHAPE_BOXES", "boxes" },
		{ 0, NULL, NULL }
	};

	return register_enum (&once, "LrgVoxelShape", values);
}

gint
lrg_voxel_floor_div (gint  value,
                     guint shift)
{
	/*
	 * An arithmetic right shift is floor division by a power of two for
	 * negative values on every compiler libregnum supports (gcc and
	 * clang define it); shift through gint64 so 31 is safe.
	 */
	return (gint) (((gint64) value) >> shift);
}

void
lrg_voxel_world_to_chunk (gint  x,
                          gint  y,
                          gint  z,
                          gint *out_cx,
                          gint *out_cy,
                          gint *out_cz,
                          gint *out_lx,
                          gint *out_ly,
                          gint *out_lz)
{
	if (out_cx != NULL)
		*out_cx = lrg_voxel_floor_div (x, LRG_VOXEL_CHUNK_SHIFT);
	if (out_cy != NULL)
		*out_cy = lrg_voxel_floor_div (y, LRG_VOXEL_CHUNK_SHIFT);
	if (out_cz != NULL)
		*out_cz = lrg_voxel_floor_div (z, LRG_VOXEL_CHUNK_SHIFT);
	/* two's complement masking gives the positive remainder */
	if (out_lx != NULL)
		*out_lx = x & LRG_VOXEL_CHUNK_MASK;
	if (out_ly != NULL)
		*out_ly = y & LRG_VOXEL_CHUNK_MASK;
	if (out_lz != NULL)
		*out_lz = z & LRG_VOXEL_CHUNK_MASK;
}

gint64
lrg_voxel_chunk_key (gint cx,
                     gint cy,
                     gint cz)
{
	guint64 key;

	key = ((guint64) (cx & KEY_MASK)) |
	      (((guint64) (cy & KEY_MASK)) << KEY_BITS) |
	      (((guint64) (cz & KEY_MASK)) << (2 * KEY_BITS));
	return (gint64) key;
}

/* sign_extend:
 * Sign-extends a KEY_BITS wide field. */
static gint
sign_extend (guint64 field)
{
	field &= (guint64) KEY_MASK;
	if (field & (((guint64) 1) << (KEY_BITS - 1)))
		return (gint) ((gint64) field - (((gint64) 1) << KEY_BITS));
	return (gint) field;
}

void
lrg_voxel_chunk_key_unpack (gint64  key,
                            gint   *out_cx,
                            gint   *out_cy,
                            gint   *out_cz)
{
	guint64 k;

	k = (guint64) key;
	if (out_cx != NULL)
		*out_cx = sign_extend (k);
	if (out_cy != NULL)
		*out_cy = sign_extend (k >> KEY_BITS);
	if (out_cz != NULL)
		*out_cz = sign_extend (k >> (2 * KEY_BITS));
}

gboolean
lrg_voxel_chunk_coord_is_valid (gint cx,
                                gint cy,
                                gint cz)
{
	return cx >= KEY_MIN && cx <= KEY_MAX &&
	       cy >= KEY_MIN && cy <= KEY_MAX &&
	       cz >= KEY_MIN && cz <= KEY_MAX;
}

void
lrg_voxel_face_get_normal (LrgVoxelFace  face,
                           gint         *out_nx,
                           gint         *out_ny,
                           gint         *out_nz)
{
	gint n[3] = { 0, 0, 0 };

	switch (face)
	{
	case LRG_VOXEL_FACE_POS_X: n[0] = 1; break;
	case LRG_VOXEL_FACE_NEG_X: n[0] = -1; break;
	case LRG_VOXEL_FACE_POS_Y: n[1] = 1; break;
	case LRG_VOXEL_FACE_NEG_Y: n[1] = -1; break;
	case LRG_VOXEL_FACE_POS_Z: n[2] = 1; break;
	case LRG_VOXEL_FACE_NEG_Z: n[2] = -1; break;
	case LRG_VOXEL_FACE_NONE:
	default:
		break;
	}
	if (out_nx != NULL)
		*out_nx = n[0];
	if (out_ny != NULL)
		*out_ny = n[1];
	if (out_nz != NULL)
		*out_nz = n[2];
}

LrgVoxelFace
lrg_voxel_face_opposite (LrgVoxelFace face)
{
	switch (face)
	{
	case LRG_VOXEL_FACE_POS_X: return LRG_VOXEL_FACE_NEG_X;
	case LRG_VOXEL_FACE_NEG_X: return LRG_VOXEL_FACE_POS_X;
	case LRG_VOXEL_FACE_POS_Y: return LRG_VOXEL_FACE_NEG_Y;
	case LRG_VOXEL_FACE_NEG_Y: return LRG_VOXEL_FACE_POS_Y;
	case LRG_VOXEL_FACE_POS_Z: return LRG_VOXEL_FACE_NEG_Z;
	case LRG_VOXEL_FACE_NEG_Z: return LRG_VOXEL_FACE_POS_Z;
	case LRG_VOXEL_FACE_NONE:
	default:
		return LRG_VOXEL_FACE_NONE;
	}
}
