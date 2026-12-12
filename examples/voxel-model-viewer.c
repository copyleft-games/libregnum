/* voxel-model-viewer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Voxel models with libregnum: a knight built from named parts, rigged
 * to a skeleton made from its part hierarchy (LrgVoxelRig) and animated
 * by everything that poses a skeleton: LrgAnimator clips (idle, walk),
 * an IK chain planting a foot on a step, and a ragdoll falling over. It
 * also plays a flipbook torch (LrgVoxelFrameAnimation), voxelizes a
 * triangle mesh (LrgVoxelizer) and views any .vox, .qb or .rvoxel file.
 *
 * Keys: arrows / right mouse drag orbit, wheel or +/- zoom, Space toggles
 * the turntable, B toggles the bone overlay, Esc quits.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>

/* knight voxels are 1/16 m; the scene is drawn in knight voxels so the
 * ground's blocks and the knight's voxels share one grid */
#define KNIGHT_VOXEL (1.0f / 16.0f)
#define SCENE_SCALE  (16.0f)
#define C_AIR        (0)

static const gchar *license_text =
	"voxel-model-viewer - libregnum voxel model example\n"
	"Copyright (C) 2026  Zach Podbielniak\n\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

typedef enum
{
	VIEW_IDLE,
	VIEW_WALK,
	VIEW_IK,
	VIEW_RAGDOLL,
	VIEW_FLIPBOOK,
	VIEW_VOXELIZE,
	VIEW_FILE
} View;

static const gchar *view_names[] = { "idle", "walk", "ik", "ragdoll", "flipbook", "voxelize", "file" };

/* palette entries of the knight */
enum
{
	C_STEEL = 1,
	C_STEEL_DARK,
	C_GOLD,
	C_TABARD,
	C_LEATHER,
	C_VISOR,
	C_BLADE,
	C_PLUME,
	C_WOOD,
	C_FLAME_RED,
	C_FLAME_ORANGE,
	C_FLAME_YELLOW
};

/* ==========================================================================
 * The knight
 * ========================================================================== */

/* knight_palette:
 * Steel, gold and cloth colours with metal and emissive materials. */
static void
knight_palette (LrgVoxelPalette *p)
{
	lrg_voxel_palette_set_color (p, C_STEEL, 182, 188, 198, 255);
	lrg_voxel_palette_set_material (p, C_STEEL, LRG_VOXEL_MATERIAL_METAL, 0.35f, 0.9f, 0.0f);
	lrg_voxel_palette_set_color (p, C_STEEL_DARK, 104, 110, 124, 255);
	lrg_voxel_palette_set_material (p, C_STEEL_DARK, LRG_VOXEL_MATERIAL_METAL, 0.5f, 0.9f, 0.0f);
	lrg_voxel_palette_set_color (p, C_GOLD, 214, 172, 58, 255);
	lrg_voxel_palette_set_material (p, C_GOLD, LRG_VOXEL_MATERIAL_METAL, 0.3f, 1.0f, 0.0f);
	lrg_voxel_palette_set_color (p, C_TABARD, 150, 28, 36, 255);
	lrg_voxel_palette_set_color (p, C_LEATHER, 96, 62, 36, 255);
	lrg_voxel_palette_set_color (p, C_VISOR, 22, 22, 28, 255);
	lrg_voxel_palette_set_color (p, C_BLADE, 222, 228, 236, 255);
	lrg_voxel_palette_set_material (p, C_BLADE, LRG_VOXEL_MATERIAL_METAL, 0.2f, 1.0f, 0.0f);
	lrg_voxel_palette_set_color (p, C_PLUME, 196, 36, 40, 255);
	lrg_voxel_palette_set_color (p, C_WOOD, 110, 72, 40, 255);
	lrg_voxel_palette_set_color (p, C_FLAME_RED, 226, 70, 30, 255);
	lrg_voxel_palette_set_material (p, C_FLAME_RED, LRG_VOXEL_MATERIAL_EMIT, 1.0f, 0.0f, 0.8f);
	lrg_voxel_palette_set_color (p, C_FLAME_ORANGE, 250, 150, 40, 255);
	lrg_voxel_palette_set_material (p, C_FLAME_ORANGE, LRG_VOXEL_MATERIAL_EMIT, 1.0f, 0.0f, 1.0f);
	lrg_voxel_palette_set_color (p, C_FLAME_YELLOW, 255, 226, 120, 255);
	lrg_voxel_palette_set_material (p, C_FLAME_YELLOW, LRG_VOXEL_MATERIAL_EMIT, 1.0f, 0.0f, 1.0f);
}

/* add_part:
 * Adds a part filled with @fill, with its pivot and parent. Returns
 * its volume (owned by the model) for detailing. */
static LrgVoxelVolume *
add_part (LrgVoxelModel *m,
          const gchar   *name,
          guint          sx,
          guint          sy,
          guint          sz,
          gint           ox,
          gint           oy,
          gint           oz,
          gfloat         px,
          gfloat         py,
          gfloat         pz,
          const gchar   *parent,
          guint16        fill)
{
	g_autoptr(LrgVoxelVolume) v = lrg_voxel_volume_new (sx, sy, sz);
	gint i;

	lrg_voxel_volume_fill (v, fill);
	i = lrg_voxel_model_add_part (m, name, v, ox, oy, oz);
	lrg_voxel_model_set_part_pivot (m, (guint) i, px, py, pz);
	if (parent != NULL)
		lrg_voxel_model_set_part_parent (m, (guint) i, lrg_voxel_model_find_part (m, parent));
	return lrg_voxel_model_get_part_volume (m, (guint) i, 0);
}

/* make_knight:
 * A 39-voxel-tall knight facing +Z: hips, torso, helmeted head, two
 * two-part arms with sword and shield, two three-part legs. Each limb is
 * a part whose pivot is its joint, so the part hierarchy is a skeleton. */
static LrgVoxelModel *
make_knight (void)
{
	LrgVoxelModel  *m = lrg_voxel_model_new ();
	LrgVoxelVolume *v;
	gint side;
	gint x;
	gint y;
	gint z;

	lrg_voxel_model_set_name (m, "knight");
	lrg_voxel_model_set_voxel_size (m, KNIGHT_VOXEL);
	knight_palette (lrg_voxel_model_get_palette (m));

	/* hips: a leather belt with a gold buckle */
	v = add_part (m, "hips", 8, 3, 4, -4, 15, -2, 0.0f, 16.5f, 0.0f, NULL, C_LEATHER);
	lrg_voxel_volume_fill_box (v, 3, 0, 3, 4, 2, 3, C_GOLD);

	/* torso: steel breastplate, red tabard with a gold cross in front */
	v = add_part (m, "torso", 10, 10, 6, -5, 18, -3, 0.0f, 18.0f, 0.0f, "hips", C_STEEL);
	lrg_voxel_volume_fill_box (v, 2, 0, 5, 7, 8, 5, C_TABARD);
	lrg_voxel_volume_fill_box (v, 4, 2, 5, 5, 7, 5, C_GOLD);
	lrg_voxel_volume_fill_box (v, 3, 5, 5, 6, 5, 5, C_GOLD);
	lrg_voxel_volume_fill_box (v, 0, 9, 0, 9, 9, 5, C_STEEL_DARK);

	/* head: a great helm with a visor slit, gold rim and a red plume */
	v = add_part (m, "head", 8, 11, 8, -4, 28, -4, 0.0f, 28.0f, 0.0f, "torso", C_AIR);
	lrg_voxel_volume_fill_box (v, 0, 0, 0, 7, 7, 7, C_STEEL);
	lrg_voxel_volume_fill_box (v, 1, 4, 7, 6, 4, 7, C_VISOR);
	lrg_voxel_volume_fill_box (v, 3, 1, 7, 4, 3, 7, C_VISOR);
	lrg_voxel_volume_fill_box (v, 0, 0, 0, 7, 0, 7, C_GOLD);
	lrg_voxel_volume_fill_box (v, 3, 8, 1, 4, 10, 6, C_PLUME);

	/* arms: pauldrons and gauntlets; side +1 is .l (+X) */
	for (side = -1; side <= 1; side += 2)
	{
		const gchar *upper = (side > 0) ? "upper_arm.l" : "upper_arm.r";
		const gchar *lower = (side > 0) ? "lower_arm.l" : "lower_arm.r";
		gint         ox = (side > 0) ? 5 : -9;

		v = add_part (m, upper, 4, 6, 4, ox, 21, -2, (gfloat) (side * 7), 27.0f, 0.0f, "torso", C_STEEL);
		lrg_voxel_volume_fill_box (v, 0, 4, 0, 3, 5, 3, C_GOLD);
		v = add_part (m, lower, 4, 7, 4, ox, 14, -2, (gfloat) (side * 7), 21.0f, 0.0f, upper, C_STEEL);
		lrg_voxel_volume_fill_box (v, 0, 0, 0, 3, 2, 3, C_STEEL_DARK);
	}
	/* sword in the right hand, pointing forward */
	v = add_part (m, "sword", 6, 2, 20, -10, 14, 0, -7.0f, 15.0f, 1.0f, "lower_arm.r", C_AIR);
	lrg_voxel_volume_fill_box (v, 2, 0, 0, 3, 1, 3, C_LEATHER);
	lrg_voxel_volume_fill_box (v, 0, 0, 4, 5, 1, 4, C_GOLD);
	lrg_voxel_volume_fill_box (v, 2, 0, 5, 3, 1, 19, C_BLADE);
	/* kite shield on the left forearm, facing out */
	v = add_part (m, "shield", 2, 11, 9, 9, 12, -4, 9.0f, 17.0f, 0.0f, "lower_arm.l", C_TABARD);
	lrg_voxel_volume_fill_box (v, 1, 0, 0, 1, 10, 0, C_GOLD);
	lrg_voxel_volume_fill_box (v, 1, 0, 8, 1, 10, 8, C_GOLD);
	lrg_voxel_volume_fill_box (v, 1, 10, 0, 1, 10, 8, C_GOLD);
	lrg_voxel_volume_fill_box (v, 1, 2, 4, 1, 8, 4, C_GOLD);
	lrg_voxel_volume_fill_box (v, 1, 6, 2, 1, 6, 6, C_GOLD);
	lrg_voxel_volume_fill_box (v, 0, 0, 0, 0, 10, 8, C_STEEL_DARK);
	/* round the shield's bottom corners */
	lrg_voxel_volume_fill_box (v, 0, 0, 0, 1, 1, 1, C_AIR);
	lrg_voxel_volume_fill_box (v, 0, 0, 7, 1, 1, 8, C_AIR);

	/* legs: thigh, shin, foot per side */
	for (side = -1; side <= 1; side += 2)
	{
		const gchar *thigh = (side > 0) ? "thigh.l" : "thigh.r";
		const gchar *shin = (side > 0) ? "shin.l" : "shin.r";
		const gchar *foot = (side > 0) ? "foot.l" : "foot.r";
		gint         ox = (side > 0) ? 0 : -4;
		gfloat       px = (gfloat) (side * 2);

		v = add_part (m, thigh, 4, 7, 4, ox, 8, -2, px, 15.0f, 0.0f, "hips", C_STEEL_DARK);
		lrg_voxel_volume_fill_box (v, 0, 0, 3, 3, 1, 3, C_STEEL);
		v = add_part (m, shin, 4, 6, 4, ox, 2, -2, px, 8.0f, 0.0f, thigh, C_STEEL);
		lrg_voxel_volume_fill_box (v, 0, 5, 0, 3, 5, 3, C_GOLD);
		add_part (m, foot, 4, 2, 6, ox, 0, -2, px, 2.0f, 0.0f, shin, C_STEEL_DARK);
	}

	/* tabard skirt hanging over the hips at the front */
	v = lrg_voxel_model_get_part_volume (m, (guint) lrg_voxel_model_find_part (m, "hips"), 0);
	for (x = 2; x <= 5; x++)
		for (y = 0; y <= 1; y++)
			for (z = 3; z <= 3; z++)
				if (lrg_voxel_volume_get (v, x, y, z) == C_LEATHER)
					lrg_voxel_volume_set (v, x, y, z, C_TABARD);
	return m;
}

/* ==========================================================================
 * The flipbook torch and the voxelized mesh
 * ========================================================================== */

/* make_torch:
 * A wooden post with a four-frame flame; every frame is a part frame. */
static LrgVoxelModel *
make_torch (void)
{
	LrgVoxelModel *m = lrg_voxel_model_new ();
	static const gint heights[4][9] = {
		{ 1, 3, 1, 3, 6, 3, 1, 3, 1 },
		{ 2, 2, 1, 4, 5, 2, 1, 3, 2 },
		{ 1, 3, 2, 2, 7, 4, 1, 2, 1 },
		{ 2, 4, 1, 3, 5, 3, 2, 2, 1 }
	};
	g_autoptr(LrgVoxelVolume) post = lrg_voxel_volume_new (3, 12, 3);
	guint f;
	gint  flame;

	lrg_voxel_model_set_name (m, "torch");
	lrg_voxel_model_set_voxel_size (m, KNIGHT_VOXEL);
	knight_palette (lrg_voxel_model_get_palette (m));
	lrg_voxel_volume_fill_box (post, 1, 0, 1, 1, 11, 1, C_WOOD);
	lrg_voxel_volume_fill_box (post, 0, 10, 0, 2, 11, 2, C_STEEL_DARK);
	lrg_voxel_model_add_part (m, "post", post, -1, 0, -1);

	/* the flame: columns of a 3 x 3 grid, height per frame */
	for (f = 0; f < 4; f++)
	{
		g_autoptr(LrgVoxelVolume) v = lrg_voxel_volume_new (3, 8, 3);
		guint c;

		for (c = 0; c < 9; c++)
		{
			gint h = heights[f][c];
			gint y;

			for (y = 0; y < h; y++)
				lrg_voxel_volume_set (v, (gint) (c % 3), y, (gint) (c / 3),
				                      (y >= h - 1 && h > 2) ? C_FLAME_RED
				                      : (y == 0 ? C_FLAME_YELLOW : C_FLAME_ORANGE));
		}
		if (f == 0)
		{
			flame = lrg_voxel_model_add_part (m, "flame", v, -1, 12, -1);
			lrg_voxel_model_set_part_parent (m, (guint) flame, 0);
		}
		else
			lrg_voxel_model_add_part_frame (m, 1, v);
	}
	return m;
}

/* make_voxelized:
 * A blue-to-white sphere wearing an orange cone hat, as raw triangles
 * with vertex colours, turned into voxels. */
static LrgVoxelModel *
make_voxelized (GError **error)
{
	g_autoptr(LrgVoxelizer) vz = lrg_voxelizer_new ();
	g_autoptr(GArray)       pos = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)       col = g_array_new (FALSE, FALSE, sizeof (guint8));
	g_autoptr(GArray)       idx = g_array_new (FALSE, FALSE, sizeof (guint32));
	const guint rings = 24;
	const guint segs = 32;
	guint r;
	guint s;
	guint base;

	/* sphere of radius 1 m centred at y = 1, outward winding */
	for (r = 0; r <= rings; r++)
		for (s = 0; s <= segs; s++)
		{
			gfloat th = (gfloat) G_PI * (gfloat) r / (gfloat) rings;
			gfloat ph = 2.0f * (gfloat) G_PI * (gfloat) s / (gfloat) segs;
			gfloat p[3] = { sinf (th) * cosf (ph), 1.0f + cosf (th), sinf (th) * sinf (ph) };
			gfloat t = (p[1] - 0.0f) / 2.0f;
			guint8 c[4] = { (guint8) (40 + 200 * t), (guint8) (90 + 160 * t), 230, 255 };

			g_array_append_vals (pos, p, 3);
			g_array_append_vals (col, c, 4);
		}
	for (r = 0; r < rings; r++)
		for (s = 0; s < segs; s++)
		{
			guint32 a = r * (segs + 1) + s;
			guint32 b = a + segs + 1;
			guint32 tri[6] = { a, a + 1, b, a + 1, b + 1, b };

			g_array_append_vals (idx, tri, 6);
		}
	/* cone hat: apex at y = 2.9, base ring at y = 1.8 */
	base = pos->len / 3;
	{
		gfloat  apex[3] = { 0.0f, 2.9f, 0.0f };
		guint8  orange[4] = { 245, 140, 40, 255 };
		guint32 k;

		g_array_append_vals (pos, apex, 3);
		g_array_append_vals (col, orange, 4);
		for (s = 0; s < segs; s++)
		{
			gfloat ph = 2.0f * (gfloat) G_PI * (gfloat) s / (gfloat) segs;
			gfloat p[3] = { 0.75f * cosf (ph), 1.8f, 0.75f * sinf (ph) };
			guint8 c[4] = { 220, (guint8) (90 + (s % 4) * 20), 30, 255 };

			g_array_append_vals (pos, p, 3);
			g_array_append_vals (col, c, 4);
		}
		for (k = 0; k < segs; k++)
		{
			guint32 tri[3] = { base, base + 1 + (k + 1) % segs, base + 1 + k };
			guint32 cap[3] = { base + 1 + k, base + 1 + (k + 1) % segs, base + 1 };

			g_array_append_vals (idx, tri, 3);
			if (k > 0 && k + 1 < segs)
				g_array_append_vals (idx, cap, 3);
		}
	}
	lrg_voxelizer_set_voxel_size (vz, KNIGHT_VOXEL);
	if (!lrg_voxelizer_add_triangles (vz, (gfloat *) pos->data, pos->len / 3, (guint32 *) idx->data, idx->len,
	                                  (guint8 *) col->data, NULL, NULL, NULL, error))
		return NULL;
	return lrg_voxelizer_voxelize (vz, error);
}

/* ==========================================================================
 * Animation clips
 * ========================================================================== */

/* key:
 * A keyframe of bone @bone at @t: its bind translation plus a rotation of
 * @ax, @ay, @az radians (applied X, then Y, then Z). */
static void
key (LrgAnimationClip *clip,
     LrgSkeleton      *sk,
     const gchar      *bone,
     gfloat            t,
     gfloat            ax,
     gfloat            ay,
     gfloat            az)
{
	LrgBone              *b = lrg_skeleton_get_bone_by_name (sk, bone);
	const LrgBonePose    *bind;
	LrgBonePose           pose;
	LrgAnimationKeyframe *kf;
	gint                  track;

	if (b == NULL)
		return;
	bind = lrg_bone_get_bind_pose (b);
	pose = *bind;
	/* q = qz * qy * qx (X applied first), built by hand so the axes are
	 * exactly the ones named */
	{
		gfloat sx = sinf (ax * 0.5f);
		gfloat cx = cosf (ax * 0.5f);
		gfloat sy = sinf (ay * 0.5f);
		gfloat cy = cosf (ay * 0.5f);
		gfloat sz = sinf (az * 0.5f);
		gfloat cz = cosf (az * 0.5f);
		gfloat yx[4];

		/* qy * qx */
		yx[0] = cy * sx;
		yx[1] = sy * cx;
		yx[2] = -sy * sx;
		yx[3] = cy * cx;
		/* qz * (qy * qx) */
		pose.rotation_x = cz * yx[0] - sz * yx[1];
		pose.rotation_y = cz * yx[1] + sz * yx[0];
		pose.rotation_z = cz * yx[2] + sz * yx[3];
		pose.rotation_w = cz * yx[3] - sz * yx[2];
	}
	track = lrg_animation_clip_find_track (clip, bone);
	if (track < 0)
		track = (gint) lrg_animation_clip_add_track (clip, bone);
	kf = lrg_animation_keyframe_new_with_pose (t, &pose);
	lrg_animation_clip_add_keyframe (clip, (guint) track, kf);
	lrg_animation_keyframe_free (kf);
}

/* make_idle:
 * Two seconds of breathing: the torso and head sway, the sword arm rests
 * raised, the shield arm hangs. */
static LrgAnimationClip *
make_idle (LrgSkeleton *sk)
{
	LrgAnimationClip *c = lrg_animation_clip_new ("idle");
	static const gfloat ts[] = { 0.0f, 1.0f, 2.0f };
	guint i;

	lrg_animation_clip_set_duration (c, 2.0f);
	lrg_animation_clip_set_loop_mode (c, LRG_ANIMATION_LOOP_REPEAT);
	for (i = 0; i < 3; i++)
	{
		gfloat b = (i == 1) ? 1.0f : 0.0f;

		key (c, sk, "torso", ts[i], 0.04f * b, 0.0f, 0.0f);
		key (c, sk, "head", ts[i], -0.05f * b, 0.12f - 0.24f * b, 0.0f);
		key (c, sk, "upper_arm.r", ts[i], -0.35f - 0.05f * b, 0.0f, -0.15f);
		key (c, sk, "lower_arm.r", ts[i], -0.6f, 0.0f, 0.0f);
		key (c, sk, "upper_arm.l", ts[i], -0.1f, 0.0f, 0.12f + 0.04f * b);
		key (c, sk, "lower_arm.l", ts[i], -0.9f, 0.0f, 0.0f);
	}
	return c;
}

/* make_walk:
 * A one-second walk cycle in place: legs swing in opposition with knee
 * bend on the passing pose, arms counter-swing, the torso twists. */
static LrgAnimationClip *
make_walk (LrgSkeleton *sk)
{
	LrgAnimationClip *c = lrg_animation_clip_new ("walk");
	/* thigh swing (negative is forward) and knee bend over the cycle */
	static const gfloat thigh[5] = { -0.55f, 0.0f, 0.55f, 0.0f, -0.55f };
	static const gfloat knee[5] = { 0.15f, 0.25f, 0.3f, 1.0f, 0.15f };
	guint i;

	lrg_animation_clip_set_duration (c, 1.0f);
	lrg_animation_clip_set_loop_mode (c, LRG_ANIMATION_LOOP_REPEAT);
	for (i = 0; i < 5; i++)
	{
		gfloat t = (gfloat) i * 0.25f;
		guint  o = (i + 2) % 4;   /* the other leg is half a cycle behind */

		key (c, sk, "thigh.l", t, thigh[i], 0.0f, 0.0f);
		key (c, sk, "shin.l", t, knee[i], 0.0f, 0.0f);
		key (c, sk, "thigh.r", t, thigh[o], 0.0f, 0.0f);
		key (c, sk, "shin.r", t, knee[o], 0.0f, 0.0f);
		key (c, sk, "upper_arm.l", t, -0.7f * thigh[o], 0.0f, 0.08f);
		key (c, sk, "lower_arm.l", t, -0.5f, 0.0f, 0.0f);
		key (c, sk, "upper_arm.r", t, -0.25f - 0.5f * thigh[i], 0.0f, -0.08f);
		key (c, sk, "lower_arm.r", t, -0.5f, 0.0f, 0.0f);
		key (c, sk, "torso", t, 0.06f, 0.12f * thigh[i], 0.0f);
		key (c, sk, "hips", t, 0.0f, -0.08f * thigh[i], 0.0f);
	}
	return c;
}

/* ==========================================================================
 * The ground
 * ========================================================================== */

typedef struct
{
	guint16 grass;
	guint16 moss;
	guint16 stone;
	guint16 dirt;
} Ground;

/* build_ground:
 * A 96 x 96 plaza of stone flags inside grass, three voxels deep, its top
 * at y = 0; with @step, a stone step 4 voxels high in front of the left
 * foot. One ground voxel is one knight voxel. */
static void
build_ground (LrgVoxelWorld *world,
              gboolean       step)
{
	LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (world);
	Ground g;
	gint   x;
	gint   z;
	gint   y;

	g.grass = lrg_voxel_block_registry_add (reg, "grass", NULL);
	lrg_voxel_block_registry_set_color (reg, g.grass, 96, 150, 64, 255);
	g.moss = lrg_voxel_block_registry_add (reg, "moss", NULL);
	lrg_voxel_block_registry_set_color (reg, g.moss, 80, 132, 56, 255);
	g.stone = lrg_voxel_block_registry_add (reg, "stone", NULL);
	lrg_voxel_block_registry_set_color (reg, g.stone, 150, 146, 140, 255);
	g.dirt = lrg_voxel_block_registry_add (reg, "dirt", NULL);
	lrg_voxel_block_registry_set_color (reg, g.dirt, 112, 82, 54, 255);

	lrg_voxel_world_begin_batch (world);
	for (z = -48; z < 48; z++)
		for (x = -48; x < 48; x++)
		{
			gboolean plaza = ABS (x) < 22 && ABS (z) < 22;
			/* flags of 6 x 6 with one-voxel mortar lines */
			gboolean mortar = plaza && (((x + 66) % 7) == 0 || ((z + 66) % 7) == 0);
			guint32  h = (guint32) x * 73856093u ^ (guint32) z * 19349663u;
			guint16  top = plaza ? g.stone : (((h >> 7) % 5) == 0 ? g.moss : g.grass);

			for (y = -3; y < 0; y++)
				lrg_voxel_world_set_voxel (world, x, y, z, (y == -1) ? (mortar ? g.dirt : top) : g.dirt);
		}
	if (step)
		for (z = 2; z < 10; z++)
			for (x = -2; x < 8; x++)
				for (y = 0; y < 4; y++)
					lrg_voxel_world_set_voxel (world, x, y, z, g.stone);
	lrg_voxel_world_end_batch (world);
}

/* ==========================================================================
 * Camera
 * ========================================================================== */

typedef struct
{
	gfloat   target[3];
	gfloat   yaw;
	gfloat   pitch;
	gfloat   distance;
	gboolean spin;
} Orbit;

static void
orbit_update (Orbit  *o,
              gfloat  delta)
{
	if (IsKeyPressed (KEY_SPACE))
		o->spin = !o->spin;
	if (o->spin)
		o->yaw += 0.4f * delta;
	if (IsKeyDown (KEY_LEFT))
		o->yaw -= 1.2f * delta;
	if (IsKeyDown (KEY_RIGHT))
		o->yaw += 1.2f * delta;
	if (IsKeyDown (KEY_UP))
		o->pitch += 0.8f * delta;
	if (IsKeyDown (KEY_DOWN))
		o->pitch -= 0.8f * delta;
	if (IsMouseButtonDown (MOUSE_BUTTON_RIGHT))
	{
		Vector2 md = GetMouseDelta ();

		o->yaw += md.x * 0.005f;
		o->pitch += md.y * 0.005f;
	}
	o->distance *= 1.0f - 0.1f * GetMouseWheelMove ();
	if (IsKeyDown (KEY_EQUAL) || IsKeyDown (KEY_KP_ADD))
		o->distance *= 1.0f - delta;
	if (IsKeyDown (KEY_MINUS) || IsKeyDown (KEY_KP_SUBTRACT))
		o->distance *= 1.0f + delta;
	o->pitch = CLAMP (o->pitch, -0.2f, 1.45f);
	o->distance = CLAMP (o->distance, 10.0f, 600.0f);
}

static void
orbit_apply (const Orbit *o,
             LrgCamera3D *camera,
             gfloat      *eye)
{
	eye[0] = o->target[0] + o->distance * cosf (o->pitch) * sinf (o->yaw);
	eye[1] = o->target[1] + o->distance * sinf (o->pitch);
	eye[2] = o->target[2] + o->distance * cosf (o->pitch) * cosf (o->yaw);
	lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
	lrg_camera3d_set_target_xyz (camera, o->target[0], o->target[1], o->target[2]);
}

/* ==========================================================================
 * Character state
 * ========================================================================== */

typedef struct
{
	LrgVoxelModel    *model;
	LrgSkeleton      *skeleton;
	LrgVoxelRig      *rig;
	LrgSkinnedMesh   *mesh;
	LrgAnimator      *animator;
	LrgIKChain       *leg;
	LrgIKSolver      *solver;
	LrgDynamicsWorld *physics;
	LrgRagdoll       *ragdoll;
	gfloat            physics_time;
} Character;

static void
character_clear (Character *c)
{
	g_clear_object (&c->ragdoll);
	g_clear_object (&c->physics);
	g_clear_object (&c->solver);
	g_clear_object (&c->leg);
	g_clear_object (&c->animator);
	g_clear_object (&c->mesh);
	g_clear_object (&c->rig);
	g_clear_object (&c->skeleton);
	g_clear_object (&c->model);
}

/* character_init:
 * Rigs the knight: skeleton from parts, a rig, its skinned mesh, an
 * animator with both clips, a two-bone IK chain on the left leg. */
static gboolean
character_init (Character  *c,
                GError    **error)
{
	memset (c, 0, sizeof *c);
	c->model = make_knight ();
	c->skeleton = lrg_voxel_rig_build_skeleton (c->model);
	if (c->skeleton == NULL)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_FAILED, "could not build the knight's skeleton");
		return FALSE;
	}
	c->rig = lrg_voxel_rig_new (c->model, c->skeleton);
	c->mesh = lrg_voxel_rig_build_skinned_mesh (c->rig, 0, error);
	if (c->mesh == NULL)
		return FALSE;
	c->animator = lrg_animator_new (c->skeleton);
	{
		g_autoptr(LrgAnimationClip) idle = make_idle (c->skeleton);
		g_autoptr(LrgAnimationClip) walk = make_walk (c->skeleton);

		lrg_animator_add_clip (c->animator, "idle", idle);
		lrg_animator_add_clip (c->animator, "walk", walk);
	}
	c->leg = lrg_ik_chain_new (c->skeleton);
	lrg_ik_chain_add_bone (c->leg, "thigh.l");
	lrg_ik_chain_add_bone (c->leg, "shin.l");
	lrg_ik_chain_set_effector_bone (c->leg, "foot.l");
	lrg_ik_chain_set_bone_axis (c->leg, 0.0f, -1.0f, 0.0f);
	c->solver = LRG_IK_SOLVER (lrg_ik_solver_two_bone_new ());
	return TRUE;
}

/* character_pose_ik:
 * Idle upper body, then the left foot planted on the step (4 voxels up,
 * 5 forward) with the knee pointing forward, the right foot down. */
static void
character_pose_ik (Character *c)
{
	lrg_skeleton_calculate_world_poses (c->skeleton);
	lrg_ik_chain_set_target_position (c->leg, 2.0f * KNIGHT_VOXEL, 6.0f * KNIGHT_VOXEL, 5.0f * KNIGHT_VOXEL);
	lrg_ik_chain_set_pole_position (c->leg, 2.0f * KNIGHT_VOXEL, 10.0f * KNIGHT_VOXEL, 14.0f * KNIGHT_VOXEL);
	lrg_ik_solver_solve (c->solver, c->leg, 20, 1e-4f);
	lrg_ik_chain_apply_to_skeleton (c->leg);
}

/* character_start_ragdoll:
 * Capsules from the skeleton, a ground plane, a shove backwards. */
static gboolean
character_start_ragdoll (Character  *c,
                         GError    **error)
{
	g_autoptr(LrgPhysicsAsset) asset = NULL;
	g_autoptr(LrgPhysicsShape) plane = NULL;
	gfloat      g[3] = { 0.0f, -9.81f, 0.0f };
	gfloat      n[3] = { 0.0f, 1.0f, 0.0f };
	gfloat      o[3] = { 0.0f, 0.0f, 0.0f };
	gfloat      push[3] = { 0.0f, 0.4f, -2.2f };
	LrgBonePose root;
	guint       id;

	lrg_skeleton_reset_to_bind (c->skeleton);
	lrg_skeleton_calculate_world_poses (c->skeleton);
	asset = lrg_physics_asset_new_from_skeleton (c->skeleton, 90.0f, 0.3f);
	c->ragdoll = lrg_ragdoll_new (asset, c->skeleton, error);
	if (c->ragdoll == NULL)
		return FALSE;
	c->physics = lrg_dynamics_world_new ();
	if (!lrg_dynamics_world_set_gravity (c->physics, g, error) ||
	    !lrg_dynamics_world_set_step_limits (c->physics, 1.0f / 120.0f, 8, error) ||
	    !lrg_dynamics_world_set_material (c->physics, 0.0f, 0.8f, error))
		return FALSE;
	plane = lrg_physics_shape_new_plane (n, 0.0f);
	if (!lrg_dynamics_world_add_body (c->physics, plane, LRG_DYNAMICS_BODY_STATIC, 0.0f, o, NULL, &id, error))
		return FALSE;
	lrg_bone_pose_set_identity (&root);
	lrg_ragdoll_set_root_transform (c->ragdoll, &root);
	if (!lrg_ragdoll_add_to_world (c->ragdoll, c->physics, error))
		return FALSE;
	lrg_ragdoll_set_linear_velocity (c->ragdoll, push);
	return TRUE;
}

/* character_step_ragdoll:
 * Fixed 1/120 s steps for @delta seconds, then the pose write-back. */
static void
character_step_ragdoll (Character *c,
                        gfloat     delta)
{
	c->physics_time += delta;
	while (c->physics_time >= 1.0f / 120.0f)
	{
		lrg_dynamics_world_step (c->physics, 1.0f / 120.0f, NULL, NULL);
		c->physics_time -= 1.0f / 120.0f;
	}
	lrg_ragdoll_write_pose (c->ragdoll);
}

/* draw_bones:
 * Lines from every bone to its parent and a dot per joint, in scene
 * units, on top of the mesh. */
static void
draw_bones (LrgSkeleton *sk)
{
	guint n = lrg_skeleton_get_bone_count (sk);
	guint i;

	rlDrawRenderBatchActive ();
	rlDisableDepthTest ();
	for (i = 0; i < n; i++)
	{
		LrgBone           *b = lrg_skeleton_get_bone (sk, (gint) i);
		const LrgBonePose *w = lrg_bone_get_world_pose (b);
		gint               p = lrg_bone_get_parent_index (b);
		Vector3            a = { w->position_x * SCENE_SCALE, w->position_y * SCENE_SCALE,
		                         w->position_z * SCENE_SCALE };

		DrawSphere (a, 0.6f, (Color) { 255, 220, 60, 255 });
		if (p >= 0)
		{
			const LrgBonePose *pw = lrg_bone_get_world_pose (lrg_skeleton_get_bone (sk, p));
			Vector3 bpos = { pw->position_x * SCENE_SCALE, pw->position_y * SCENE_SCALE,
			                 pw->position_z * SCENE_SCALE };

			DrawLine3D (a, bpos, (Color) { 255, 220, 60, 255 });
		}
	}
	rlDrawRenderBatchActive ();
	rlEnableDepthTest ();
}

/* ==========================================================================
 * Self test (headless)
 * ========================================================================== */

/* self_test:
 * Builds every asset, writes and reloads it in each format, rigs and
 * animates the knight on the CPU and writes a YAML report. */
static gint
self_test (const gchar *out_dir)
{
	g_autoptr(GError)        error = NULL;
	g_autoptr(GString)       report = g_string_new ("# voxel-model-viewer self test\n");
	g_autoptr(LrgVoxelModel) torch = make_torch ();
	g_autoptr(LrgVoxelModel) blob = NULL;
	g_autoptr(LrgVoxelFrameAnimation) anim = NULL;
	g_autofree gfloat       *posed = NULL;
	g_autofree gchar        *report_path = NULL;
	Character                c;
	static const gchar *const formats[] = { "knight.vox", "knight.qb", "knight.rvoxel" };
	guint i;
	gsize count;

	if (g_mkdir_with_parents (out_dir, 0755) != 0)
	{
		g_printerr ("voxel-model-viewer: cannot create %s\n", out_dir);
		return 1;
	}
	if (!character_init (&c, &error))
	{
		g_printerr ("voxel-model-viewer: %s\n", error->message);
		return 1;
	}
	count = lrg_voxel_model_count_voxels (c.model, 0);
	g_string_append_printf (report, "knight:\n  parts: %u\n  voxels: %" G_GSIZE_FORMAT "\n  bones: %u\n"
	                        "  skinned-vertices: %u\n",
	                        lrg_voxel_model_get_part_count (c.model), count,
	                        lrg_skeleton_get_bone_count (c.skeleton), lrg_skinned_mesh_get_vertex_count (c.mesh));

	/* every format round trips the voxel count */
	g_string_append (report, "formats:\n");
	for (i = 0; i < G_N_ELEMENTS (formats); i++)
	{
		g_autofree gchar        *path = g_build_filename (out_dir, formats[i], NULL);
		g_autoptr(LrgVoxelModel) back = NULL;

		if (!lrg_voxel_model_save_to_file (c.model, path, &error) ||
		    (back = lrg_voxel_model_new_from_file (path, &error)) == NULL)
		{
			g_printerr ("voxel-model-viewer: %s: %s\n", formats[i], error->message);
			character_clear (&c);
			return 1;
		}
		if (lrg_voxel_model_count_voxels (back, 0) != count)
		{
			g_printerr ("voxel-model-viewer: %s lost voxels\n", formats[i]);
			character_clear (&c);
			return 1;
		}
		g_string_append_printf (report, "  %s: %" G_GSIZE_FORMAT "\n", formats[i],
		                        lrg_voxel_model_count_voxels (back, 0));
	}

	/* walk a quarter cycle and skin on the CPU */
	lrg_animator_play (c.animator, "walk");
	lrg_animator_update (c.animator, 0.25f);
	lrg_skeleton_calculate_world_poses (c.skeleton);
	lrg_skinned_mesh_apply_skeleton (c.mesh, c.skeleton);
	posed = g_new (gfloat, lrg_skinned_mesh_get_vertex_count (c.mesh) * 3);
	lrg_skinned_mesh_skin (c.mesh, posed, NULL);
	{
		gfloat mn[3];
		gfloat mx[3];

		lrg_skinned_mesh_get_skinned_bounds (c.mesh, mn, mx);
		g_string_append_printf (report, "walk-bounds-height: %.3f\n", (gdouble) (mx[1] - mn[1]));
	}

	/* flipbook and voxelizer */
	anim = lrg_voxel_frame_animation_new (torch);
	g_string_append_printf (report, "torch-frames: %u\n", lrg_voxel_model_get_frame_count (torch));
	g_string_append_printf (report, "torch-frame-0-indices: %u\n",
	                        lrg_voxel_mesh_data_get_index_count (lrg_voxel_frame_animation_get_mesh (anim, 0, NULL)));
	blob = make_voxelized (&error);
	if (blob == NULL)
	{
		g_printerr ("voxel-model-viewer: %s\n", error->message);
		character_clear (&c);
		return 1;
	}
	g_string_append_printf (report, "voxelized: %" G_GSIZE_FORMAT "\n", lrg_voxel_model_count_voxels (blob, 0));

	report_path = g_build_filename (out_dir, "voxel-model-viewer-report.yaml", NULL);
	if (!g_file_set_contents (report_path, report->str, -1, &error))
	{
		g_printerr ("voxel-model-viewer: %s\n", error->message);
		character_clear (&c);
		return 1;
	}
	g_print ("%s", report->str);
	character_clear (&c);
	return 0;
}

/* ==========================================================================
 * main
 * ========================================================================== */

/* parse_view:
 * A view name to its enum, or -1. */
static gint
parse_view (const gchar *name)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (view_names); i++)
		if (g_strcmp0 (name, view_names[i]) == 0)
			return (gint) i;
	return -1;
}

/* model_to_gpu:
 * A model frame as a drawable raylib model (NULL when empty). */
static GrlModel *
model_to_gpu (LrgVoxelModel *m,
              guint          frame)
{
	g_autoptr(LrgVoxelMeshData) o = lrg_voxel_mesh_data_new ();
	g_autoptr(GrlMesh)          mesh = NULL;

	lrg_voxel_model_mesh (m, frame, NULL, o, o);
	mesh = lrg_voxel_mesh_data_create_grl_mesh (o);
	return (mesh != NULL) ? grl_model_new_from_mesh (mesh) : NULL;
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext)   ctx = NULL;
	g_autoptr(GError)           error = NULL;
	g_autoptr(GrlWindow)        window = NULL;
	g_autoptr(LrgCamera3D)      camera = NULL;
	g_autoptr(LrgVoxelWorld)    ground = NULL;
	g_autoptr(LrgVoxelRenderer) ground_renderer = NULL;
	g_autoptr(LrgVoxelModel)    shown = NULL;
	g_autoptr(LrgVoxelFrameAnimation) flipbook = NULL;
	g_autoptr(GPtrArray)        gpu_frames = NULL;
	g_autofree gchar           *opt_view = NULL;
	g_autofree gchar           *opt_export = NULL;
	g_autofree gchar           *opt_screenshot = NULL;
	g_autofree gchar           *opt_out = NULL;
	gint                        opt_frames = 60;
	gint                        opt_width = 1920;
	gint                        opt_height = 1080;
	gboolean                    opt_license = FALSE;
	gboolean                    opt_bones = FALSE;
	gboolean                    opt_self_test = FALSE;
	Character                   ch;
	gboolean                    have_character = FALSE;
	Orbit                       orbit;
	View                        view;
	gint                        frame = 0;
	gint                        v;

	GOptionEntry entries[] = {
		{ "view", 'v', 0, G_OPTION_ARG_STRING, &opt_view,
		  "idle, walk (default), ik, ragdoll, flipbook or voxelize; a FILE argument shows that file", "NAME" },
		{ "bones", 'B', 0, G_OPTION_ARG_NONE, &opt_bones, "Draw the skeleton over the knight", NULL },
		{ "export", 'e', 0, G_OPTION_ARG_FILENAME, &opt_export,
		  "Write the shown model (.rvoxel, .vox or .qb by extension) and exit unless --screenshot", "PATH" },
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot,
		  "Save a PNG after --frames frames (fixed 1/60 s steps) and exit", "PATH" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames, "Frames before the screenshot (default 60)", "N" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &opt_width, "Window width (default 1920)", "W" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &opt_height, "Window height (default 1080)", "H" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test,
		  "Headless: build, export, reload, rig and animate every asset; write a report", NULL },
		{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &opt_out, "Directory of the self test (default .)", "DIR" },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
		{ NULL }
	};

	ctx = g_option_context_new ("[FILE.vox|FILE.qb|FILE.rvoxel] - libregnum voxel model viewer");
	g_option_context_add_main_entries (ctx, entries, NULL);
	g_option_context_set_description (ctx,
		"A voxel knight rigged from its parts and animated by clips, IK and a ragdoll;\n"
		"a flipbook torch; a voxelized mesh; or any voxel model file.\n\n"
		"Keys: arrows / right mouse drag orbit, wheel or +/- zoom, Space turntable,\n"
		"B bones, Esc quit.\n\n"
		"Examples:\n"
		"  voxel-model-viewer\n"
		"  voxel-model-viewer --view ik --bones\n"
		"  voxel-model-viewer --view ragdoll --frames 150 --screenshot ragdoll.png\n"
		"  voxel-model-viewer --export data/voxel/knight.vox\n"
		"  voxel-model-viewer data/voxel/knight.vox\n"
		"  voxel-model-viewer --self-test --out /tmp/voxel-models\n");
	if (!g_option_context_parse (ctx, &argc, &argv, &error))
	{
		g_printerr ("voxel-model-viewer: %s\n", error->message);
		return 1;
	}
	if (opt_license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (opt_self_test)
		return self_test (opt_out != NULL ? opt_out : ".");

	/* --- what to show --- */
	v = parse_view (opt_view != NULL ? opt_view : "walk");
	if (v < 0 || v == VIEW_FILE)
	{
		g_printerr ("voxel-model-viewer: unknown view '%s'\n", opt_view);
		return 1;
	}
	view = (argc > 1) ? VIEW_FILE : (View) v;
	if (view == VIEW_FILE)
	{
		shown = lrg_voxel_model_new_from_file (argv[1], &error);
		if (shown == NULL)
		{
			g_printerr ("voxel-model-viewer: %s\n", error->message);
			return 1;
		}
	}
	else if (view == VIEW_FLIPBOOK)
		shown = make_torch ();
	else if (view == VIEW_VOXELIZE)
	{
		shown = make_voxelized (&error);
		if (shown == NULL)
		{
			g_printerr ("voxel-model-viewer: %s\n", error->message);
			return 1;
		}
	}
	else
		shown = make_knight ();
	if (opt_export != NULL)
	{
		if (!lrg_voxel_model_save_to_file (shown, opt_export, &error))
		{
			g_printerr ("voxel-model-viewer: %s\n", error->message);
			return 1;
		}
		g_print ("wrote %s (%" G_GSIZE_FORMAT " voxels, %u parts)\n", opt_export,
		         lrg_voxel_model_count_voxels (shown, 0), lrg_voxel_model_get_part_count (shown));
		if (opt_screenshot == NULL)
			return 0;
	}

	/* --- window, camera, ground --- */
	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (opt_width, opt_height, "libregnum - voxel model viewer");
	grl_window_set_target_fps (window, 60);
	camera = lrg_camera3d_new ();
	lrg_camera3d_set_fovy (camera, 40.0f);
	ground = lrg_voxel_world_new ();
	build_ground (ground, view == VIEW_IK);
	ground_renderer = lrg_voxel_renderer_new (ground);
	lrg_voxel_renderer_set_mesh_budget (ground_renderer, 64);
	lrg_voxel_mesher_set_face_shading (lrg_voxel_renderer_get_mesher (ground_renderer), TRUE);

	memset (&orbit, 0, sizeof orbit);
	orbit.target[1] = 18.0f;
	orbit.yaw = 0.65f;
	orbit.pitch = 0.22f;
	orbit.distance = 95.0f;

	/* --- per view --- */
	if (view <= VIEW_RAGDOLL)
	{
		if (!character_init (&ch, &error))
		{
			g_printerr ("voxel-model-viewer: %s\n", error->message);
			return 1;
		}
		have_character = TRUE;
		if (view == VIEW_IDLE)
			lrg_animator_play (ch.animator, "idle");
		else if (view == VIEW_WALK)
		{
			/* from the side, where the legs swing */
			lrg_animator_play (ch.animator, "walk");
			orbit.yaw = 1.35f;
			orbit.pitch = 0.12f;
		}
		else if (view == VIEW_IK)
		{
			lrg_animator_play (ch.animator, "idle");
			orbit.yaw = 1.15f;
			orbit.target[1] = 14.0f;
		}
		else if (!character_start_ragdoll (&ch, &error))
		{
			g_printerr ("voxel-model-viewer: %s\n", error->message);
			character_clear (&ch);
			return 1;
		}
		if (view == VIEW_RAGDOLL)
		{
			/* the shove topples him backwards onto the flags */
			orbit.target[1] = 4.0f;
			orbit.target[2] = -16.0f;
			orbit.yaw = 0.9f;
			orbit.pitch = 0.5f;
			orbit.distance = 80.0f;
		}
	}
	else
	{
		gint mn[3];
		gint mx[3];
		guint n = MAX (lrg_voxel_model_get_frame_count (shown), 1u);
		guint f;
		gfloat s = lrg_voxel_model_get_voxel_size (shown) * SCENE_SCALE;

		/* frame meshes on the GPU, the camera framing the model */
		flipbook = lrg_voxel_frame_animation_new (shown);
		gpu_frames = g_ptr_array_new_with_free_func (g_object_unref);
		for (f = 0; f < n; f++)
		{
			GrlModel *gm = model_to_gpu (shown, f);

			if (gm != NULL)
				g_ptr_array_add (gpu_frames, gm);
		}
		if (lrg_voxel_model_get_bounds (shown, 0, mn, mx))
		{
			gfloat size = (gfloat) MAX (mx[0] - mn[0], MAX (mx[1] - mn[1], mx[2] - mn[2])) * s;

			orbit.target[0] = (gfloat) (mn[0] + mx[0]) * 0.5f * s;
			orbit.target[1] = (gfloat) (mn[1] + mx[1]) * 0.5f * s;
			orbit.target[2] = (gfloat) (mn[2] + mx[2]) * 0.5f * s;
			orbit.distance = MAX (size * 2.4f, 30.0f);
		}
		orbit.spin = (view != VIEW_FLIPBOOK);
	}

	/* --- frame loop --- */
	while (!grl_window_should_close (window))
	{
		gfloat delta = (opt_screenshot != NULL) ? 1.0f / 60.0f : GetFrameTime ();
		gfloat eye[3];

		if (IsKeyPressed (KEY_B))
			opt_bones = !opt_bones;
		orbit_update (&orbit, delta);
		orbit_apply (&orbit, camera, eye);
		lrg_voxel_renderer_update (ground_renderer, eye[0], eye[1], eye[2]);

		/* pose: clips, then IK on top, or physics */
		if (have_character)
		{
			if (view == VIEW_RAGDOLL)
				character_step_ragdoll (&ch, delta);
			else
			{
				lrg_animator_update (ch.animator, delta);
				lrg_skeleton_calculate_world_poses (ch.skeleton);
				if (view == VIEW_IK)
					character_pose_ik (&ch);
			}
			lrg_skinned_mesh_apply_skeleton (ch.mesh, ch.skeleton);
		}
		else if (flipbook != NULL)
			lrg_voxel_frame_animation_update (flipbook, delta);

		grl_window_begin_drawing (window);
		ClearBackground ((Color) { 168, 198, 228, 255 });
		lrg_camera_begin (LRG_CAMERA (camera));
		lrg_voxel_renderer_draw (ground_renderer);
		if (have_character)
		{
			g_autoptr(GrlMatrix) scale = grl_matrix_new_scale (SCENE_SCALE, SCENE_SCALE, SCENE_SCALE);

			lrg_skinned_mesh_draw (ch.mesh, scale);
			if (opt_bones)
				draw_bones (ch.skeleton);
		}
		else if (gpu_frames != NULL && gpu_frames->len > 0)
		{
			g_autoptr(GrlVector3) at = grl_vector3_new (0.0f, 0.0f, 0.0f);
			g_autoptr(GrlColor)   white = grl_color_new (255, 255, 255, 255);
			guint f = lrg_voxel_frame_animation_get_frame (flipbook) % gpu_frames->len;

			grl_model_draw (g_ptr_array_index (gpu_frames, f), at, SCENE_SCALE, white);
		}
		lrg_camera_end (LRG_CAMERA (camera));

		DrawRectangle (12, 12, 640, 64, (Color) { 0, 0, 0, 120 });
		if (have_character)
		{
			DrawText (TextFormat ("knight: %u parts, %u bones, %u vertices  view: %s", lrg_voxel_model_get_part_count (ch.model),
			                      lrg_skeleton_get_bone_count (ch.skeleton), lrg_skinned_mesh_get_vertex_count (ch.mesh),
			                      view_names[view]),
			          24, 22, 18, RAYWHITE);
			DrawText (view == VIEW_RAGDOLL ? "LrgRagdoll capsules from the skeleton, written back each step"
			          : view == VIEW_IK ? "LrgIKChain two-bone solve: left foot planted on the step"
			          : "LrgAnimator clip on a skeleton built from the model's parts",
			          24, 46, 18, RAYWHITE);
		}
		else
		{
			DrawText (TextFormat ("%s: %" G_GSIZE_FORMAT " voxels, %u parts, frame %u / %u",
			                      lrg_voxel_model_get_name (shown) != NULL ? lrg_voxel_model_get_name (shown) : "model",
			                      lrg_voxel_model_count_voxels (shown, 0), lrg_voxel_model_get_part_count (shown),
			                      lrg_voxel_frame_animation_get_frame (flipbook) + 1,
			                      MAX (lrg_voxel_model_get_frame_count (shown), 1u)),
			          24, 22, 18, RAYWHITE);
			DrawText (view == VIEW_VOXELIZE ? "LrgVoxelizer: triangles with vertex colours to voxels"
			          : view == VIEW_FLIPBOOK ? "LrgVoxelFrameAnimation: a four-frame flipbook flame"
			          : "loaded from file",
			          24, 46, 18, RAYWHITE);
		}

		if (opt_screenshot != NULL && frame + 1 >= opt_frames)
		{
			Image shot;

			rlDrawRenderBatchActive ();
			shot = LoadImageFromScreen ();
			if (!ExportImage (shot, opt_screenshot))
				g_printerr ("voxel-model-viewer: could not write %s\n", opt_screenshot);
			UnloadImage (shot);
			grl_window_end_drawing (window);
			break;
		}
		grl_window_end_drawing (window);
		frame++;
	}

	/* GPU resources before the window */
	if (have_character)
	{
		lrg_skinned_mesh_unload (ch.mesh);
		character_clear (&ch);
	}
	g_clear_pointer (&gpu_frames, g_ptr_array_unref);
	lrg_voxel_renderer_release_gpu (ground_renderer);
	return 0;
}
