/* lrg-voxel-mesher.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Greedy blocky meshing and surface nets.
 *
 * Both meshers read a padded box: the region plus one cell on every
 * side. Padded index of region cell (x, y, z), each in -1 .. size, is
 * (x + 1) + P0 * ((y + 1) + P1 * (z + 1)).
 *
 * Greedy: for each of the six face directions and each slice, build a
 * mask of the visible faces keyed by everything that affects their look
 * (block, the ambient occlusion of the four corners, the light of the
 * four corners), then cover the mask with the largest rectangles of equal
 * keys. Corners are numbered c0 (0, 0), c1 (1, 0), c2 (1, 1), c3 (0, 1)
 * in the slice's (u, v) axes, where (d, u, v) is a cyclic permutation of
 * (x, y, z) so u x v = d and c0..c3 run counter-clockwise seen from +d.
 *
 * Cross blocks (0.23, LRG_VOXEL_SHAPE_CROSS): plants. They get no cube
 * faces, count as open for every neighbour (no face culling, ambient
 * occlusion or corner light), and are drawn by their own pass as two
 * vertical quads along the cell's diagonals, each emitted once per side
 * with that side's normal, lit by the cell's own light. They never enter
 * the greedy mask, so they never merge.
 *
 * Box blocks (0.31, LRG_VOXEL_SHAPE_BOXES): a few axis-aligned boxes
 * inside the cell. Like crosses they are open for every neighbour and
 * never enter the greedy mask; their own pass (mesh_boxes) emits each
 * box's six faces, turned by the cell's facing, lit flat by the cell's
 * own light, with texture coordinates cropped to the part of the tile
 * the face covers (measured in the box's authored frame, so the texture
 * turns with the block). A box face is culled only when it lies on the
 * cell's boundary against an opaque full cube.
 *
 * Surface nets: density samples sit at voxel centres. Each cell between
 * eight samples that straddle the iso level gets one vertex, the mean of
 * its edge crossings. Each sample edge with a sign change gets a quad
 * joining the four cells around it. A region emits the edges whose lower
 * end lies inside it; the cells those quads use reach one cell into the
 * padding, and are computed from the same samples on both sides of a
 * region border, so neighbouring regions meet exactly.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <string.h>

#include "lrg-voxel-mesher.h"
#include "lrg-voxel-private.h"
#include "../lrg-log.h"

#define MAX_REGION_EDGE  (256)
#define TILE_INSET       (0.002f)

struct _LrgVoxelMesher
{
	GObject                parent_instance;

	LrgVoxelBlockRegistry *registry;
	gboolean               greedy;
	gboolean               texture_array;
	gboolean               ao;
	gboolean               smooth_light;
	gboolean               face_shading;
	gboolean               glow;     /* 0.36 */
	gfloat                 ao_strength;
	gfloat                 min_light;
};

G_DEFINE_FINAL_TYPE (LrgVoxelMesher, lrg_voxel_mesher, G_TYPE_OBJECT)

/* A block meshers draw for ids the registry does not know: opaque magenta. */
static const LrgVoxelBlockEntry unknown_block = {
	(gchar *) "unknown", { 255, 0, 255, 255 }, LRG_VOXEL_RENDER_OPAQUE,
	{ LRG_VOXEL_BLOCK_NO_TILE, LRG_VOXEL_BLOCK_NO_TILE, LRG_VOXEL_BLOCK_NO_TILE,
	  LRG_VOXEL_BLOCK_NO_TILE, LRG_VOXEL_BLOCK_NO_TILE, LRG_VOXEL_BLOCK_NO_TILE },
	0, 15, TRUE, FALSE, 0.9f, 0.0f, FALSE, 0, LRG_VOXEL_SHAPE_CUBE,
	FALSE, { 0.0, 0.0, 0, 0, 0.0, 0, 0.0 }, 0, 0, 0, 0, NULL, NULL, 0, 0, FALSE, NULL
};

/* ambient occlusion levels 0 (fully occluded) .. 3 (open) */
static const gfloat ao_curve[4] = { 0.50f, 0.68f, 0.84f, 1.0f };

typedef struct
{
	LrgVoxelMesher           *self;
	const LrgVoxelBlockEntry *blocks;
	guint                     n_blocks;
	const guint16            *ids;
	const guint16            *visual;   /* the block drawn per cell, or NULL: the ids */
	const guint8             *facing;   /* each cell's facing (0..3), or NULL: all 0 */
	const guint16            *states;   /* 0.26: block states when fluids are drawn, or NULL */
	const guint16            *fluid_ids;    /* 0.32: the fluid per cell (fluid blocks and
	                                         * waterlogged cells): @ids when none is waterlogged */
	const guint16            *fluid_states; /* 0.32: their states: @states when none is */
	const guint8             *light;
	const guint8             *density;
	gint                      S[3];
	gint                      P[3];
	gboolean                  atlas;
	gboolean                  array;    /* texture-array mode with an atlas */
	guint                     tiles_x;
	guint                     rows;
	gfloat                    white_layer;
	gfloat                    light_lut[16];
} Ctx;

/* ==========================================================================
 * GObject and properties
 * ========================================================================== */

static void
lrg_voxel_mesher_finalize (GObject *object)
{
	LrgVoxelMesher *self = LRG_VOXEL_MESHER (object);

	g_clear_object (&self->registry);

	G_OBJECT_CLASS (lrg_voxel_mesher_parent_class)->finalize (object);
}

static void
lrg_voxel_mesher_class_init (LrgVoxelMesherClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_voxel_mesher_finalize;
}

static void
lrg_voxel_mesher_init (LrgVoxelMesher *self)
{
	self->greedy = TRUE;
	self->ao = TRUE;
	self->smooth_light = TRUE;
	self->face_shading = FALSE;
	self->ao_strength = 1.0f;
	self->min_light = 0.08f;
}

LrgVoxelMesher *
lrg_voxel_mesher_new (LrgVoxelBlockRegistry *registry)
{
	LrgVoxelMesher *self;

	g_return_val_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (registry), NULL);

	self = g_object_new (LRG_TYPE_VOXEL_MESHER, NULL);
	self->registry = g_object_ref (registry);
	return self;
}

LrgVoxelBlockRegistry *
lrg_voxel_mesher_get_registry (LrgVoxelMesher *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESHER (self), NULL);

	return self->registry;
}

void
lrg_voxel_mesher_set_registry (LrgVoxelMesher        *self,
                               LrgVoxelBlockRegistry *registry)
{
	g_return_if_fail (LRG_IS_VOXEL_MESHER (self));
	g_return_if_fail (LRG_IS_VOXEL_BLOCK_REGISTRY (registry));

	g_set_object (&self->registry, registry);
}

void
lrg_voxel_mesher_set_greedy (LrgVoxelMesher *self,
                             gboolean        greedy)
{
	g_return_if_fail (LRG_IS_VOXEL_MESHER (self));

	self->greedy = greedy ? TRUE : FALSE;
}

void
lrg_voxel_mesher_set_texture_array (LrgVoxelMesher *self,
                                    gboolean        texture_array)
{
	g_return_if_fail (LRG_IS_VOXEL_MESHER (self));

	self->texture_array = texture_array ? TRUE : FALSE;
}

gboolean
lrg_voxel_mesher_get_texture_array (LrgVoxelMesher *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESHER (self), FALSE);

	return self->texture_array;
}

gboolean
lrg_voxel_mesher_get_greedy (LrgVoxelMesher *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESHER (self), FALSE);

	return self->greedy;
}

void
lrg_voxel_mesher_set_ambient_occlusion (LrgVoxelMesher *self,
                                        gboolean        enabled)
{
	g_return_if_fail (LRG_IS_VOXEL_MESHER (self));

	self->ao = enabled ? TRUE : FALSE;
}

gboolean
lrg_voxel_mesher_get_ambient_occlusion (LrgVoxelMesher *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESHER (self), FALSE);

	return self->ao;
}

void
lrg_voxel_mesher_set_ao_strength (LrgVoxelMesher *self,
                                  gfloat          strength)
{
	g_return_if_fail (LRG_IS_VOXEL_MESHER (self));

	self->ao_strength = isfinite (strength) ? CLAMP (strength, 0.0f, 1.0f) : 1.0f;
}

gfloat
lrg_voxel_mesher_get_ao_strength (LrgVoxelMesher *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESHER (self), 1.0f);

	return self->ao_strength;
}

void
lrg_voxel_mesher_set_smooth_lighting (LrgVoxelMesher *self,
                                      gboolean        smooth)
{
	g_return_if_fail (LRG_IS_VOXEL_MESHER (self));

	self->smooth_light = smooth ? TRUE : FALSE;
}

gboolean
lrg_voxel_mesher_get_smooth_lighting (LrgVoxelMesher *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESHER (self), FALSE);

	return self->smooth_light;
}

void
lrg_voxel_mesher_set_face_shading (LrgVoxelMesher *self,
                                   gboolean        enabled)
{
	g_return_if_fail (LRG_IS_VOXEL_MESHER (self));

	self->face_shading = enabled ? TRUE : FALSE;
}

gboolean
lrg_voxel_mesher_get_face_shading (LrgVoxelMesher *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESHER (self), FALSE);

	return self->face_shading;
}

void
lrg_voxel_mesher_set_min_light (LrgVoxelMesher *self,
                                gfloat          level)
{
	g_return_if_fail (LRG_IS_VOXEL_MESHER (self));

	self->min_light = isfinite (level) ? CLAMP (level, 0.0f, 1.0f) : 0.08f;
}

gfloat
lrg_voxel_mesher_get_min_light (LrgVoxelMesher *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESHER (self), 0.08f);

	return self->min_light;
}

void
lrg_voxel_mesher_set_glow (LrgVoxelMesher *self,
                           gboolean        glow)
{
	g_return_if_fail (LRG_IS_VOXEL_MESHER (self));

	self->glow = glow ? TRUE : FALSE;
}

gboolean
lrg_voxel_mesher_get_glow (LrgVoxelMesher *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESHER (self), FALSE);

	return self->glow;
}

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static inline gsize
pidx (const Ctx *c,
      gint       x,
      gint       y,
      gint       z)
{
	return (gsize) (x + 1) + (gsize) c->P[0] * ((gsize) (y + 1) + (gsize) c->P[1] * (gsize) (z + 1));
}

static inline gsize
pidx3 (const Ctx *c,
       const gint *p)
{
	return pidx (c, p[0], p[1], p[2]);
}

static inline const LrgVoxelBlockEntry *
block_of (const Ctx *c,
          guint16    id)
{
	return (id < c->n_blocks) ? &c->blocks[id] : &unknown_block;
}

/* visual_at:
 * The block whose looks padded cell @i is drawn with: a registry
 * variant for its state, else its own id. Culling, AO and smoothness
 * keep reading the ids. */
static inline guint16
visual_at (const Ctx *c,
           gsize      i)
{
	return (c->visual != NULL) ? c->visual[i] : c->ids[i];
}

/* glow_at:
 * What is added to the layer of the vertices of padded cell @i (0.36): how
 * strongly its block shines in its state, in three steps, above any layer
 * there can be.  0 without the glow switch, so the meshes stay as they are. */
static inline gfloat
glow_at (const Ctx *c,
         gsize      i)
{
	guint16 state;
	guint   e;

	if (!c->array || !c->self->glow)
		return 0.0f;
	state = (c->states != NULL) ? c->states[i] : 0;
	e = lrg_voxel_block_entry_emission (block_of (c, c->ids[i]), state);
	return (gfloat) ((e + 4) / 5) * LRG_VOXEL_GLOW_LAYER;
}

/* occluder:
 * Whether a block hides its neighbours' faces and darkens their corners. */
static inline gboolean
occluder (const LrgVoxelBlockEntry *e)
{
	/* a cross block is a plant, a box block (0.31) fills only part of its
	 * cell: both are open, whatever their mode says */
	return e->mode == LRG_VOXEL_RENDER_OPAQUE && e->shape == LRG_VOXEL_SHAPE_CUBE;
}

/* face_visible:
 * Whether block @a shows its face towards neighbour @b. */
static gboolean
face_visible (const Ctx *c,
              guint16    a,
              guint16    b)
{
	const LrgVoxelBlockEntry *ea = block_of (c, a);
	const LrgVoxelBlockEntry *eb = block_of (c, b);

	/* cross blocks draw their own quads (mesh_cross) and box blocks their
	 * boxes (mesh_boxes), never cube faces; fluids draw their surfaces
	 * (mesh_fluid) */
	if (ea->mode == LRG_VOXEL_RENDER_INVISIBLE || ea->smooth || ea->shape != LRG_VOXEL_SHAPE_CUBE ||
	    ea->fluid)
		return FALSE;
	/* a smooth neighbour's surface sits inside its cell, so it cannot
	 * hide a blocky face: the face would leave a gap */
	if (occluder (eb) && !eb->smooth)
		return FALSE;
	if (ea->mode == LRG_VOXEL_RENDER_OPAQUE || ea->mode == LRG_VOXEL_RENDER_CUTOUT)
		return TRUE;
	/* transparent and liquid: no faces between equal ids */
	return a != b;
}

/* light_factor:
 * Brightness of a packed light byte. */
static inline gfloat
light_factor (const Ctx *c,
              guint8     l)
{
	return MAX (c->light_lut[l >> 4], c->light_lut[l & 15]);
}

/* light_at:
 * Packed light of a padded cell (full sky light without a light array). */
static inline guint8
light_at (const Ctx *c,
          gsize      i)
{
	return (c->light != NULL) ? c->light[i] : 0xf0;
}

/* ==========================================================================
 * Greedy blocky mesher
 * ========================================================================== */

/* corner_data:
 * Ambient occlusion (2 bits per corner) and light (8 bits per corner)
 * of the face of the cell at @p (slice axis @d, side @s) whose corners
 * look into layer @p + s e_d. */
static void
corner_data (const Ctx *c,
             const gint *p,
             gint        d,
             gint        s,
             guint      *out_ao,
             guint32    *out_light)
{
	static const gint cu_of[4] = { 0, 1, 1, 0 };
	static const gint cv_of[4] = { 0, 0, 1, 1 };
	gint  u = (d + 1) % 3;
	gint  v = (d + 2) % 3;
	gint  q[3];
	guint ao = 0;
	guint32 light = 0;
	gint  k;

	q[0] = p[0];
	q[1] = p[1];
	q[2] = p[2];
	q[d] += s;
	for (k = 0; k < 4; k++)
	{
		gint du = cu_of[k] ? 1 : -1;
		gint dv = cv_of[k] ? 1 : -1;
		gint a[3];
		gint b[3];
		gint e[3];
		gboolean s1;
		gboolean s2;
		gboolean cr;
		guint level;
		guint8 lc;

		memcpy (a, q, sizeof (a));
		memcpy (b, q, sizeof (b));
		memcpy (e, q, sizeof (e));
		a[u] += du;
		b[v] += dv;
		e[u] += du;
		e[v] += dv;
		s1 = occluder (block_of (c, c->ids[pidx3 (c, a)]));
		s2 = occluder (block_of (c, c->ids[pidx3 (c, b)]));
		cr = occluder (block_of (c, c->ids[pidx3 (c, e)]));

		/* ambient occlusion: two sides close the corner completely */
		if (!c->self->ao)
			level = 3;
		else if (s1 && s2)
			level = 0;
		else
			level = 3 - ((guint) s1 + (guint) s2 + (guint) cr);
		ao |= level << (k * 2);

		/* light: the open cells around the corner, or the front cell */
		if (c->light == NULL)
			lc = 0xf0;
		else if (!c->self->smooth_light)
			lc = light_at (c, pidx3 (c, q));
		else
		{
			guint sky = 0;
			guint blk = 0;
			guint n = 0;
			const gint *cells[4];
			guint m;

			cells[0] = q;
			cells[1] = a;
			cells[2] = b;
			cells[3] = e;
			for (m = 0; m < 4; m++)
			{
				gsize i;

				/* a closed corner cell does not leak light round the corner */
				if (m == 3 && s1 && s2)
					continue;
				i = pidx3 (c, cells[m]);
				if (occluder (block_of (c, c->ids[i])))
					continue;
				sky += light_at (c, i) >> 4;
				blk += light_at (c, i) & 15;
				n++;
			}
			if (n == 0)
				lc = light_at (c, pidx3 (c, q));
			else
				lc = (guint8) ((((sky + n / 2) / n) << 4) | ((blk + n / 2) / n));
		}
		light |= ((guint32) lc) << (k * 8);
	}
	*out_ao = ao;
	*out_light = light;
}

/* face_shade:
 * Fixed directional tint of a face. */
static gfloat
face_shade (const Ctx *c,
            gint       d,
            gint       s)
{
	if (!c->self->face_shading)
		return 1.0f;
	if (d == 1)
		return (s > 0) ? 1.0f : 0.6f;
	return (d == 0) ? 0.8f : 0.9f;
}

/* side_mirrored:
 * Whether the axis a side face takes its texture's U from runs from right
 * to left for someone looking at that face: on +X (U follows Z) and on -Z
 * (U follows X). Those faces count U the other way, so that a picture on a
 * block's side (a sign, a machine's front) reads the same from every side. */
static inline gboolean
side_mirrored (gint d,
               gint s)
{
	return (d == 0 && s > 0) || (d == 2 && s < 0);
}

/* tile_uv:
 * Atlas UV of tile @tile at fractions (@fx, @fy_up). */
static void
tile_uv (const Ctx *c,
         guint      tile,
         gfloat     fx,
         gfloat     fy_up,
         gfloat    *out_u,
         gfloat    *out_v)
{
	gfloat tx = (gfloat) (tile % c->tiles_x);
	gfloat ty = (gfloat) (tile / c->tiles_x);
	gfloat ix = TILE_INSET + fx * (1.0f - 2.0f * TILE_INSET);
	gfloat iy = TILE_INSET + (1.0f - fy_up) * (1.0f - 2.0f * TILE_INSET);

	*out_u = (tx + ix) / (gfloat) c->tiles_x;
	*out_v = (ty + iy) / (gfloat) c->rows;
}

/* emit_quad:
 * Adds one (possibly merged) face. */
static void
emit_quad (const Ctx                *c,
           LrgVoxelMeshData         *out,
           const LrgVoxelBlockEntry *e,
           gint                      d,
           gint                      s,
           gint                      k,
           gint                      iu,
           gint                      iv,
           gint                      w,
           gint                      h,
           guint                     ao,
           guint32                   light,
           gboolean                  textured,
           guint                     tile,
           gfloat                    glow)
{
	static const gint cu_of[4] = { 0, 1, 1, 0 };
	static const gint cv_of[4] = { 0, 0, 1, 1 };
	static const gint order_pos[4] = { 0, 1, 2, 3 };
	static const gint order_neg[4] = { 0, 3, 2, 1 };
	const gint *order = (s > 0) ? order_pos : order_neg;
	gint   u = (d + 1) % 3;
	gint   v = (d + 2) % 3;
	guint  base;
	guint  a[4];
	gfloat n[3] = { 0.0f, 0.0f, 0.0f };
	gfloat shade;
	gint   j;

	n[d] = (gfloat) s;
	shade = face_shade (c, d, s);
	base = lrg_voxel_mesh_data_get_vertex_count (out);
	for (j = 0; j < 4; j++)
	{
		gint   corner = order[j];
		gint   cu = cu_of[corner];
		gint   cv = cv_of[corner];
		gfloat pos[3];
		gfloat f;
		gfloat tu;
		gfloat tv;
		guint  lvl = (ao >> (corner * 2)) & 3;
		guint8 lc = (guint8) ((light >> (corner * 8)) & 0xff);
		guint8 rgb[3];
		guint  ch;

		pos[d] = (gfloat) ((s > 0) ? k + 1 : k);
		pos[u] = (gfloat) (iu + cu * w);
		pos[v] = (gfloat) (iv + cv * h);

		f = (1.0f - c->self->ao_strength * (1.0f - ao_curve[lvl])) * light_factor (c, lc) * shade;
		for (ch = 0; ch < 3; ch++)
			rgb[ch] = (guint8) CLAMP ((gint) lrintf ((gfloat) e->color[ch] * f), 0, 255);

		/* texture coordinates: side textures keep world Y as "up" */
		if (c->array)
		{
			gfloat layer = c->white_layer;

			tu = 0.5f;
			tv = 0.5f;
			if (textured)
			{
				gfloat fx;
				gfloat fy;
				gfloat span;

				/*
				 * Tile units across the merged quad: the layer repeats
				 * once per block. V runs down the image (row 0 at the
				 * top), so it counts from the quad's upper edge.
				 */
				if (d == 0)
				{
					fx = (gfloat) (cv * h);
					fy = (gfloat) (cu * w);
					span = (gfloat) w;
				}
				else
				{
					fx = (gfloat) (cu * w);
					fy = (gfloat) (cv * h);
					span = (gfloat) h;
				}
				if (side_mirrored (d, s))
					fx = (gfloat) ((d == 0) ? h : w) - fx;
				tu = fx;
				tv = span - fy;
				layer = (gfloat) tile;
			}
			a[j] = lrg_voxel_mesh_data_add_vertex_layered (out, pos[0], pos[1], pos[2],
			                                               n[0], n[1], n[2], tu, tv, layer + glow,
			                                               rgb[0], rgb[1], rgb[2], e->color[3]);
			continue;
		}
		if (textured)
		{
			gfloat fx;
			gfloat fy;

			if (d == 0)
			{
				fx = (gfloat) cv;
				fy = (gfloat) cu;
			}
			else
			{
				fx = (gfloat) cu;
				fy = (gfloat) cv;
			}
			if (side_mirrored (d, s))
				fx = 1.0f - fx;
			tile_uv (c, tile, fx, fy, &tu, &tv);
		}
		else if (c->atlas)
			/* the white tile the renderer appends below the atlas */
			tile_uv (c, c->tiles_x * (c->rows - 1), 0.5f, 0.5f, &tu, &tv);
		else
		{
			tu = (gfloat) (cu * w);
			tv = (gfloat) (cv * h);
		}

		a[j] = lrg_voxel_mesh_data_add_vertex (out, pos[0], pos[1], pos[2], n[0], n[1], n[2],
		                                       tu, tv, rgb[0], rgb[1], rgb[2], e->color[3]);
	}
	(void) base;

	/*
	 * Split along the diagonal joining the brighter pair of corners (the
	 * "anisotropy" fix): a dark corner then darkens one triangle instead
	 * of smearing a dark stripe across both. a[] is in emission order and
	 * the occlusion levels are read for the same corners.
	 */
	{
		guint l0 = (ao >> (order[0] * 2)) & 3;
		guint l1 = (ao >> (order[1] * 2)) & 3;
		guint l2 = (ao >> (order[2] * 2)) & 3;
		guint l3 = (ao >> (order[3] * 2)) & 3;

		if (l0 + l2 > l1 + l3)
		{
			lrg_voxel_mesh_data_add_triangle (out, a[0], a[1], a[2]);
			lrg_voxel_mesh_data_add_triangle (out, a[0], a[2], a[3]);
		}
		else
		{
			lrg_voxel_mesh_data_add_triangle (out, a[1], a[2], a[3]);
			lrg_voxel_mesh_data_add_triangle (out, a[1], a[3], a[0]);
		}
	}
}

/* mesh_blocky:
 * The greedy mesher over every axis and side. */
static void
mesh_blocky (const Ctx        *c,
             LrgVoxelMeshData *opaque,
             LrgVoxelMeshData *transparent)
{
	gint d;

	for (d = 0; d < 3; d++)
	{
		gint u = (d + 1) % 3;
		gint v = (d + 2) % 3;
		gint su = c->S[u];
		gint sv = c->S[v];
		g_autofree guint64 *mask = g_new0 (guint64, (gsize) su * sv);
		gint s;

		for (s = 1; s >= -1; s -= 2)
		{
			gint face = d * 2 + ((s > 0) ? 0 : 1);
			gint k;

			for (k = 0; k < c->S[d]; k++)
			{
				gint iu;
				gint iv;
				gboolean any = FALSE;

				/* the face mask of this slice */
				for (iv = 0; iv < sv; iv++)
					for (iu = 0; iu < su; iu++)
					{
						gint     p[3];
						gint     q[3];
						guint16  a;
						guint16  b;
						guint    ao;
						guint32  light;
						gboolean textured;
						guint    fc;
						gint     tf;
						const LrgVoxelBlockEntry *e;

						p[d] = k;
						p[u] = iu;
						p[v] = iv;
						memcpy (q, p, sizeof (q));
						q[d] += s;
						a = c->ids[pidx3 (c, p)];
						b = c->ids[pidx3 (c, q)];
						if (!face_visible (c, a, b))
							continue;
						/* the face looks like the cell's variant; the key
						 * carries it so faces of different looks never merge */
						a = visual_at (c, pidx3 (c, p));
						e = block_of (c, a);
						corner_data (c, p, d, s, &ao, &light);
						/* a facing block shows a turned side tile here; the
						 * facing joins the key so turned faces never merge
						 * with unturned ones */
						fc = (c->facing != NULL) ? c->facing[pidx3 (c, p)] : 0;
						tf = (fc != 0) ? (gint) lrg_voxel_facing_source_face (fc, (LrgVoxelFace) face) : face;
						textured = c->atlas && e->tiles[tf] != LRG_VOXEL_BLOCK_NO_TILE;
						mask[iu + su * iv] = (((guint64) 1) << 63) | (guint64) a |
						                     ((guint64) ao << 16) | ((guint64) light << 24) |
						                     ((guint64) (textured ? 1 : 0) << 56) |
						                     ((guint64) (fc & 3u) << 57) |
						                     ((guint64) (glow_at (c, pidx3 (c, p)) / LRG_VOXEL_GLOW_LAYER) << 59);
						any = TRUE;
					}
				if (!any)
					continue;

				/* cover the mask with rectangles of equal keys */
				for (iv = 0; iv < sv; iv++)
					for (iu = 0; iu < su; )
					{
						guint64  key = mask[iu + su * iv];
						gboolean textured;
						guint    fc;
						gint     tf;
						gint     w;
						gint     h;
						gint     x;
						gint     y;
						const LrgVoxelBlockEntry *e;
						LrgVoxelMeshData *out;

						if (key == 0)
						{
							iu++;
							continue;
						}
						textured = (key >> 56) & 1;
						w = 1;
						h = 1;
						if (c->self->greedy && (!textured || c->array))
						{
							while (iu + w < su && mask[iu + w + su * iv] == key)
								w++;
							while (iv + h < sv)
							{
								gboolean row = TRUE;

								for (x = 0; x < w; x++)
									if (mask[iu + x + su * (iv + h)] != key)
									{
										row = FALSE;
										break;
									}
								if (!row)
									break;
								h++;
							}
						}
						e = block_of (c, (guint16) (key & 0xffff));
						fc = (guint) ((key >> 57) & 3u);
						tf = (fc != 0) ? (gint) lrg_voxel_facing_source_face (fc, (LrgVoxelFace) face) : face;
						out = (e->mode == LRG_VOXEL_RENDER_TRANSPARENT || e->mode == LRG_VOXEL_RENDER_LIQUID)
						      ? transparent : opaque;
						if (out != NULL)
							emit_quad (c, out, e, d, s, k, iu, iv, w, h,
							           (guint) ((key >> 16) & 0xff),
							           (guint32) ((key >> 24) & 0xffffffffu), textured,
							           e->tiles[tf],
							           (gfloat) ((key >> 59) & 3u) * LRG_VOXEL_GLOW_LAYER);
						for (y = 0; y < h; y++)
							for (x = 0; x < w; x++)
								mask[iu + x + su * (iv + y)] = 0;
						iu += w;
					}
			}
		}
	}
}

/* ==========================================================================
 * Cross blocks (0.23)
 * ========================================================================== */

/* cross_tile:
 * The tile a cross block shows: its first side tile (YAML `side:` and
 * `all:` set all four), or LRG_VOXEL_BLOCK_NO_TILE to draw its colour. */
static guint16
cross_tile (const LrgVoxelBlockEntry *e)
{
	static const LrgVoxelFace sides[4] = {
		LRG_VOXEL_FACE_POS_X, LRG_VOXEL_FACE_NEG_X, LRG_VOXEL_FACE_POS_Z, LRG_VOXEL_FACE_NEG_Z
	};
	guint i;

	for (i = 0; i < 4; i++)
		if (e->tiles[sides[i]] != LRG_VOXEL_BLOCK_NO_TILE)
			return e->tiles[sides[i]];
	return LRG_VOXEL_BLOCK_NO_TILE;
}

/* emit_cross:
 * The two diagonal planes of the cross block in cell (@x, @y, @z), each
 * as two quads (one per side, opposite windings and normals): 8
 * triangles, 16 vertices. Plane 0 runs from the cell's (x0, z0) corner
 * to (x1, z1), plane 1 from (x0, z1) to (x1, z0). Corners are listed
 * counter-clockwise seen from the side the normal points to, as
 * emit_quad() does. The texture's U runs along the plane, its V down
 * from the top; the back side shows it mirrored, as a sheet would. */
static void
emit_cross (const Ctx                *c,
            LrgVoxelMeshData         *out,
            const LrgVoxelBlockEntry *e,
            gint                      x,
            gint                      y,
            gint                      z,
            guint8                    light,
            gfloat                    glow)
{
	/* per plane: the horizontal start and end corner (x, z) in the cell */
	static const gfloat ends[2][4] = {
		{ 0.0f, 0.0f, 1.0f, 1.0f },
		{ 0.0f, 1.0f, 1.0f, 0.0f }
	};
	static const gint cu_of[4] = { 0, 1, 1, 0 };
	static const gint cv_of[4] = { 0, 0, 1, 1 };
	guint16  tile = cross_tile (e);
	gboolean textured = c->atlas && tile != LRG_VOXEL_BLOCK_NO_TILE;
	gfloat   f = light_factor (c, light);
	guint8   rgb[3];
	guint    ch;
	gint     plane;

	for (ch = 0; ch < 3; ch++)
		rgb[ch] = (guint8) CLAMP ((gint) lrintf ((gfloat) e->color[ch] * f), 0, 255);

	for (plane = 0; plane < 2; plane++)
	{
		gfloat dx = ends[plane][2] - ends[plane][0];
		gfloat dz = ends[plane][3] - ends[plane][1];
		gint   side;

		for (side = 0; side < 2; side++)
		{
			/* front: corners c0 c1 c2 c3, normal (along x up); back:
			 * the same corners reversed and the normal negated */
			static const gint order_front[4] = { 0, 1, 2, 3 };
			static const gint order_back[4] = { 0, 3, 2, 1 };
			const gint *order = (side == 0) ? order_front : order_back;
			gfloat sign = (side == 0) ? 1.0f : -1.0f;
			gfloat n[3];
			guint  a[4];
			gint   j;

			/* (dx, 0, dz) x (0, 1, 0) = (-dz, 0, dx), normalised */
			n[0] = sign * -dz * (gfloat) G_SQRT2 * 0.5f;
			n[1] = 0.0f;
			n[2] = sign * dx * (gfloat) G_SQRT2 * 0.5f;
			for (j = 0; j < 4; j++)
			{
				gint   corner = order[j];
				gfloat fu = (gfloat) cu_of[corner];
				gfloat fv = (gfloat) cv_of[corner];
				gfloat px = (gfloat) x + ends[plane][0] + fu * dx;
				gfloat py = (gfloat) y + fv;
				gfloat pz = (gfloat) z + ends[plane][1] + fu * dz;
				gfloat tu;
				gfloat tv;

				if (c->array)
				{
					gfloat layer = textured ? (gfloat) tile : c->white_layer;

					/* one tile per quad; V runs down the image */
					tu = textured ? fu : 0.5f;
					tv = textured ? 1.0f - fv : 0.5f;
					a[j] = lrg_voxel_mesh_data_add_vertex_layered (out, px, py, pz, n[0], n[1], n[2],
					                                               tu, tv, layer + glow,
					                                               rgb[0], rgb[1], rgb[2], e->color[3]);
					continue;
				}
				if (textured)
					tile_uv (c, tile, fu, fv, &tu, &tv);
				else if (c->atlas)
					tile_uv (c, c->tiles_x * (c->rows - 1), 0.5f, 0.5f, &tu, &tv);
				else
				{
					tu = fu;
					tv = fv;
				}
				a[j] = lrg_voxel_mesh_data_add_vertex (out, px, py, pz, n[0], n[1], n[2], tu, tv,
				                                       rgb[0], rgb[1], rgb[2], e->color[3]);
			}
			lrg_voxel_mesh_data_add_triangle (out, a[0], a[1], a[2]);
			lrg_voxel_mesh_data_add_triangle (out, a[0], a[2], a[3]);
		}
	}
}

/* mesh_cross:
 * Every cross block of the region. The shape comes from the cell's id
 * (what the block is), the looks from its visual (a state's variant),
 * as cube faces do. Opaque and cutout crosses go to @opaque (the
 * alpha-tested pass), transparent and liquid ones to @transparent,
 * invisible ones nowhere. */
static void
mesh_cross (const Ctx        *c,
            LrgVoxelMeshData *opaque,
            LrgVoxelMeshData *transparent)
{
	gboolean any = FALSE;
	guint    i;
	gint     x;
	gint     y;
	gint     z;

	/* most regions hold no cross block at all: skip them early */
	for (i = 0; i < c->n_blocks && !any; i++)
		any = c->blocks[i].shape == LRG_VOXEL_SHAPE_CROSS;
	if (!any)
		return;
	for (z = 0; z < c->S[2]; z++)
		for (y = 0; y < c->S[1]; y++)
			for (x = 0; x < c->S[0]; x++)
			{
				gsize i3 = pidx (c, x, y, z);
				const LrgVoxelBlockEntry *e = block_of (c, c->ids[i3]);
				LrgVoxelMeshData *out;

				if (e->shape != LRG_VOXEL_SHAPE_CROSS)
					continue;
				e = block_of (c, visual_at (c, i3));
				if (e->mode == LRG_VOXEL_RENDER_INVISIBLE)
					continue;
				out = (e->mode == LRG_VOXEL_RENDER_TRANSPARENT || e->mode == LRG_VOXEL_RENDER_LIQUID)
				      ? transparent : opaque;
				if (out != NULL)
					emit_cross (c, out, e, x, y, z, light_at (c, i3), glow_at (c, i3));
			}
}

/* ==========================================================================
 * Box blocks (0.31)
 * ========================================================================== */

/* world_face:
 * The world face a block's own face @f (as authored, facing 0) looks out
 * of when the block has @facing: the inverse of
 * lrg_voxel_facing_source_face(). */
static gint
world_face (guint facing,
            gint  f)
{
	gint w;

	for (w = 0; w < 6; w++)
		if ((gint) lrg_voxel_facing_source_face (facing, (LrgVoxelFace) w) == f)
			return w;
	return f;
}

/* turn_point:
 * Turns a cell-local point (x, z) by @facing quarter turns clockwise
 * seen from above about the cell's vertical centre axis, as
 * lrg_voxel_box_rotate() turns boxes. */
static void
turn_point (guint   facing,
            gfloat *p)
{
	guint i;

	for (i = 0; i < (facing & 3u); i++)
	{
		gfloat x = p[0];

		p[0] = 1.0f - p[2];
		p[2] = x;
	}
}

/* emit_box:
 * The visible faces of one box (@box as authored) of the box block in
 * cell (@x, @y, @z) whose looks are @look, turned by @facing. Each face
 * is a quad in the authored frame (corners counter-clockwise seen from
 * outside, as emit_quad() winds them) whose texture coordinates are the
 * authored corner positions on the face's plane, in the same axes a cube
 * face uses, so a face 4/16 wide shows 4/16 of its tile. The quad is
 * then turned into the world; a turn about Y keeps the winding. A face
 * on the cell's boundary is dropped when the neighbour there is an
 * opaque full cube. */
static void
emit_box (const Ctx                *c,
          LrgVoxelMeshData         *out,
          const LrgVoxelBlockEntry *look,
          const LrgVoxelBox        *box,
          guint                     facing,
          gint                      x,
          gint                      y,
          gint                      z,
          guint8                    light,
          gfloat                    glow)
{
	static const gint cu_of[4] = { 0, 1, 1, 0 };
	static const gint cv_of[4] = { 0, 0, 1, 1 };
	static const gint order_pos[4] = { 0, 1, 2, 3 };
	static const gint order_neg[4] = { 0, 3, 2, 1 };
	LrgVoxelBox turned;
	gfloat      bright = light_factor (c, light);
	gint        f;

	lrg_voxel_box_rotate (box, facing, &turned);
	for (f = 0; f < 6; f++)
	{
		gint        d = f / 2;
		gint        s = (f % 2 == 0) ? 1 : -1;
		gint        u = (d + 1) % 3;
		gint        v = (d + 2) % 3;
		gint        wf = world_face (facing, f);
		gint        wd = wf / 2;
		gint        ws = (wf % 2 == 0) ? 1 : -1;
		const gint *order = (s > 0) ? order_pos : order_neg;
		guint16     tile;
		gboolean    textured;
		gfloat      n[3] = { 0.0f, 0.0f, 0.0f };
		gfloat      shade;
		guint8      rgb[3];
		guint       a[4];
		guint       ch;
		gint        j;

		/* culled only on the cell's boundary against an opaque full cube */
		if ((ws > 0) ? turned.max[wd] >= 1.0f : turned.min[wd] <= 0.0f)
		{
			gint q[3];
			const LrgVoxelBlockEntry *nb;

			q[0] = x;
			q[1] = y;
			q[2] = z;
			q[wd] += ws;
			nb = block_of (c, c->ids[pidx3 (c, q)]);
			if (occluder (nb) && !nb->smooth)
				continue;
		}

		/* the box's own tile overrides all six faces; else the block's
		 * tile for this (authored) face */
		tile = (box->tile != LRG_VOXEL_BOX_NO_TILE) ? (guint16) box->tile : look->tiles[f];
		textured = c->atlas && tile != LRG_VOXEL_BLOCK_NO_TILE;
		n[wd] = (gfloat) ws;
		shade = face_shade (c, wd, ws);
		for (ch = 0; ch < 3; ch++)
			rgb[ch] = (guint8) CLAMP ((gint) lrintf ((gfloat) look->color[ch] * bright * shade), 0, 255);

		for (j = 0; j < 4; j++)
		{
			gint   corner = order[j];
			gfloat p[3];
			gfloat fx;
			gfloat fy;
			gfloat tu;
			gfloat tv;

			/* the corner in the authored frame */
			p[d] = (s > 0) ? box->max[d] : box->min[d];
			p[u] = cu_of[corner] ? box->max[u] : box->min[u];
			p[v] = cv_of[corner] ? box->max[v] : box->min[v];
			/* tile fractions along the axes a cube face of this axis uses */
			if (d == 0)
			{
				fx = p[2];
				fy = p[1];
			}
			else if (d == 1)
			{
				fx = p[2];
				fy = p[0];
			}
			else
			{
				fx = p[0];
				fy = p[1];
			}
			if (side_mirrored (d, s))
				fx = 1.0f - fx;
			turn_point (facing, p);
			p[0] += (gfloat) x;
			p[1] += (gfloat) y;
			p[2] += (gfloat) z;

			if (c->array)
			{
				gfloat layer = textured ? (gfloat) tile : c->white_layer;

				/* one tile per block; V runs down the image */
				tu = textured ? fx : 0.5f;
				tv = textured ? 1.0f - fy : 0.5f;
				a[j] = lrg_voxel_mesh_data_add_vertex_layered (out, p[0], p[1], p[2], n[0], n[1], n[2],
				                                               tu, tv, layer + glow,
				                                               rgb[0], rgb[1], rgb[2], look->color[3]);
				continue;
			}
			if (textured)
				tile_uv (c, tile, fx, fy, &tu, &tv);
			else if (c->atlas)
				/* the white tile the renderer appends below the atlas */
				tile_uv (c, c->tiles_x * (c->rows - 1), 0.5f, 0.5f, &tu, &tv);
			else
			{
				tu = fx;
				tv = fy;
			}
			a[j] = lrg_voxel_mesh_data_add_vertex (out, p[0], p[1], p[2], n[0], n[1], n[2], tu, tv,
			                                       rgb[0], rgb[1], rgb[2], look->color[3]);
		}
		lrg_voxel_mesh_data_add_triangle (out, a[0], a[1], a[2]);
		lrg_voxel_mesh_data_add_triangle (out, a[0], a[2], a[3]);
	}
}

/* mesh_boxes:
 * Every box block of the region. The boxes come from the cell's id (what
 * the block is), the looks from its visual (a state's variant), as for
 * crosses; the facing turns both. Opaque and cutout boxes go to @opaque
 * (which the shadow casters pass draws too), transparent and liquid ones
 * to @transparent, invisible ones nowhere. */
static void
mesh_boxes (const Ctx        *c,
            LrgVoxelMeshData *opaque,
            LrgVoxelMeshData *transparent)
{
	gboolean any = FALSE;
	guint    i;
	gint     x;
	gint     y;
	gint     z;

	/* most registries have no box block at all: skip them early */
	for (i = 0; i < c->n_blocks && !any; i++)
		any = c->blocks[i].shape == LRG_VOXEL_SHAPE_BOXES;
	if (!any)
		return;
	for (z = 0; z < c->S[2]; z++)
		for (y = 0; y < c->S[1]; y++)
			for (x = 0; x < c->S[0]; x++)
			{
				gsize i3 = pidx (c, x, y, z);
				const LrgVoxelBlockEntry *e = block_of (c, c->ids[i3]);
				const LrgVoxelBlockEntry *look;
				LrgVoxelMeshData *out;
				guint facing;
				guint b;

				if (e->shape != LRG_VOXEL_SHAPE_BOXES)
					continue;
				look = block_of (c, visual_at (c, i3));
				if (look->mode == LRG_VOXEL_RENDER_INVISIBLE)
					continue;
				out = (look->mode == LRG_VOXEL_RENDER_TRANSPARENT || look->mode == LRG_VOXEL_RENDER_LIQUID)
				      ? transparent : opaque;
				if (out == NULL)
					continue;
				/* 0.35: a pipe reaches for the neighbours it joins */
				if (e->reaches && e->n_boxes > 0)
				{
					LrgVoxelBox joined[LRG_VOXEL_BOX_MAX];
					guint16     near[6];
					guint       n;
					gint        f;

					for (f = 0; f < 6; f++)
					{
						gint q[3];

						q[0] = x;
						q[1] = y;
						q[2] = z;
						q[f / 2] += (f % 2 == 0) ? 1 : -1;
						near[f] = c->ids[pidx3 (c, q)];
					}
					n = lrg_voxel_block_entry_connected_boxes (c->blocks, c->n_blocks, e, near, joined);
					for (b = 0; b < n; b++)
						emit_box (c, out, look, &joined[b], 0, x, y, z, light_at (c, i3), glow_at (c, i3));
					continue;
				}
				facing = (c->facing != NULL) ? c->facing[i3] : 0;
				for (b = 0; b < e->n_boxes; b++)
					emit_box (c, out, look, &e->boxes[b], facing, x, y, z, light_at (c, i3), glow_at (c, i3));
			}
}

/* ==========================================================================
 * Fluid surfaces (0.26)
 * ========================================================================== */

/* the highest a surface with nothing of its fluid above it stands, so it
 * never meets the top of the blocks around it (no z-fighting at shores) */
#define FLUID_SURFACE_TOP (0.92f)
/* the lowest a visible film stands */
#define FLUID_SURFACE_MIN (0.03f)
/* scrolls are whole sixteenths of a tile per second, so a renderer whose
 * clock wraps every 16 x 16 = 256 seconds loops every surface seamlessly */
#define FLUID_SCROLL_STEP (16.0f)
/* still surfaces drift this slowly (tiles per second): never quite dead */
#define FLUID_SCROLL_STILL (1.0f / 16.0f)

/* fluid_scroll:
 * @speed tiles per second, rounded to whole sixteenths. */
static inline gfloat
fluid_scroll (gdouble speed)
{
	return roundf ((gfloat) speed * FLUID_SCROLL_STEP) / FLUID_SCROLL_STEP;
}

/* fluid_state:
 * The block state of padded cell @i (0 without states). */
static inline guint16
fluid_state (const Ctx *c,
             gsize      i)
{
	return (c->fluid_states != NULL) ? c->fluid_states[i] : 0;
}

/* fluid_corner:
 * The height (0..1 over the cell's floor) of the fluid surface at the
 * corner (@x + @i, @z + @k) of layer @y, shared by the four cells
 * around the corner so neighbouring surfaces meet without gaps: full
 * when any of them has the same fluid above it, else the mean level of
 * those holding the fluid. */
static gfloat
fluid_corner (const Ctx *c,
              gint       x,
              gint       y,
              gint       z,
              gint       i,
              gint       k,
              guint16    fluid)
{
	gfloat sum = 0.0f;
	gint   n = 0;
	gint   dx;
	gint   dz;

	for (dz = k - 1; dz <= k; dz++)
		for (dx = i - 1; dx <= i; dx++)
		{
			gsize ci = pidx (c, x + dx, y, z + dz);

			if (c->fluid_ids[ci] != fluid)
				continue;
			if (c->fluid_ids[pidx (c, x + dx, y + 1, z + dz)] == fluid)
				return 1.0f;
			sum += (gfloat) lrg_voxel_fluid_state_get_level (fluid_state (c, ci));
			n++;
		}
	if (n == 0)
		return FLUID_SURFACE_MIN;
	return CLAMP (MIN (sum / (gfloat) n, FLUID_SURFACE_TOP), FLUID_SURFACE_MIN, 1.0f);
}

/* emit_fluid_quad:
 * One fluid quad through the four corners @p (any winding: it is turned
 * to face @want) with texture fractions @uv (u across, v up), one
 * brightness and @tile (or the colour when untextured). In texture-array
 * mode a textured quad's vertices carry @scroll (0.27, tiles per second
 * added to V: the renderer moves the texture with time); atlas tiles
 * cannot wrap inside the atlas, so there nothing scrolls. */
static void
emit_fluid_quad (const Ctx                *c,
                 LrgVoxelMeshData         *out,
                 const LrgVoxelBlockEntry *e,
                 gfloat                    p[4][3],
                 gfloat                    uv[4][2],
                 const gfloat             *want,
                 gfloat                    bright,
                 guint16                   tile,
                 gfloat                    scroll,
                 gfloat                    glow)
{
	gboolean textured = c->atlas && tile != LRG_VOXEL_BLOCK_NO_TILE;
	gfloat   e1[3];
	gfloat   e2[3];
	gfloat   n[3];
	gfloat   len;
	guint    order[4] = { 0, 1, 2, 3 };
	guint    a[4];
	guint8   rgb[3];
	guint    ch;
	guint    j;

	/* the normal of the quad as given; flip the winding if it points away */
	for (j = 0; j < 3; j++)
	{
		e1[j] = p[2][j] - p[0][j];
		e2[j] = p[3][j] - p[1][j];
	}
	n[0] = e1[1] * e2[2] - e1[2] * e2[1];
	n[1] = e1[2] * e2[0] - e1[0] * e2[2];
	n[2] = e1[0] * e2[1] - e1[1] * e2[0];
	if (n[0] * want[0] + n[1] * want[1] + n[2] * want[2] < 0.0f)
	{
		order[1] = 3;
		order[3] = 1;
		for (j = 0; j < 3; j++)
			n[j] = -n[j];
	}
	len = sqrtf (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (len <= 1e-6f)
		return;
	for (j = 0; j < 3; j++)
		n[j] /= len;

	for (ch = 0; ch < 3; ch++)
		rgb[ch] = (guint8) CLAMP ((gint) lrintf ((gfloat) e->color[ch] * bright), 0, 255);
	for (j = 0; j < 4; j++)
	{
		guint  q = order[j];
		gfloat tu;
		gfloat tv;

		if (c->array)
		{
			tu = textured ? uv[q][0] : 0.5f;
			tv = textured ? 1.0f - uv[q][1] : 0.5f;
			if (textured && scroll != 0.0f)
				a[j] = lrg_voxel_mesh_data_add_vertex_scrolled (out, p[q][0], p[q][1], p[q][2],
				                                                n[0], n[1], n[2], tu, tv, (gfloat) tile + glow, scroll,
				                                                rgb[0], rgb[1], rgb[2], e->color[3]);
			else
				a[j] = lrg_voxel_mesh_data_add_vertex_layered (out, p[q][0], p[q][1], p[q][2],
				                                               n[0], n[1], n[2], tu, tv,
				                                               (textured ? (gfloat) tile : c->white_layer) + glow,
				                                               rgb[0], rgb[1], rgb[2], e->color[3]);
			continue;
		}
		if (textured)
			tile_uv (c, tile, CLAMP (uv[q][0], 0.0f, 1.0f), CLAMP (uv[q][1], 0.0f, 1.0f), &tu, &tv);
		else if (c->atlas)
			tile_uv (c, c->tiles_x * (c->rows - 1), 0.5f, 0.5f, &tu, &tv);
		else
		{
			tu = uv[q][0];
			tv = uv[q][1];
		}
		a[j] = lrg_voxel_mesh_data_add_vertex (out, p[q][0], p[q][1], p[q][2], n[0], n[1], n[2],
		                                       tu, tv, rgb[0], rgb[1], rgb[2], e->color[3]);
	}
	lrg_voxel_mesh_data_add_triangle (out, a[0], a[1], a[2]);
	lrg_voxel_mesh_data_add_triangle (out, a[0], a[2], a[3]);
}

/* fluid_open:
 * Whether a fluid cell shows a face towards padded cell @n: not when the
 * neighbour holds the same fluid (as a fluid block or, 0.32, beside the
 * box block of a waterlogged cell) or is a solid occluder. */
static inline gboolean
fluid_open (const Ctx *c,
            gsize      n,
            guint16    fluid)
{
	guint16 id = c->ids[n];

	if (c->fluid_ids[n] == fluid)
		return FALSE;
	return !occluder (block_of (c, id)) || block_of (c, id)->smooth;
}

/* fluid_emitters:
 * 0.28: the places where the fluid of cell (@x, @y, @z) shows movement,
 * recorded in @out for #LrgVoxelFluidFx. A falling cell whose fluid
 * lands (on a body of fluid: a splash; on a solid block: an impact; in
 * the open it is still falling) and a surface running sideways (a flow,
 * at the surface's mean height, with the way it runs). */
static void
fluid_emitters (const Ctx              *c,
                LrgVoxelMeshData       *out,
                const LrgVoxelBlockEntry *e,
                gint                    x,
                gint                    y,
                gint                    z,
                guint16                 fluid,
                gboolean                top,
                gfloat                  top_height)
{
	gsize                i3 = pidx (c, x, y, z);
	LrgVoxelFluidFlow    flow = lrg_voxel_fluid_state_get_flow (fluid_state (c, i3));
	LrgVoxelFluidEmitter em;

	memset (&em, 0, sizeof (em));
	em.block = fluid;
	em.x = (gdouble) x + 0.5;
	em.z = (gdouble) z + 0.5;
	if (flow == LRG_VOXEL_FLUID_FLOW_DOWN)
	{
		gsize                    b = pidx (c, x, y - 1, z);
		guint16                  below = c->fluid_ids[b];
		const LrgVoxelBlockEntry *be = block_of (c, below);

		/* how much is falling (a trickle or a full column), not how high
		 * it stands: a falling cell always stands full height */
		em.strength = MIN ((gfloat) lrg_voxel_fluid_state_get_amount (fluid_state (c, i3)) /
		                   (gfloat) LRG_VOXEL_FLUID_FULL, 1.0f);
		if (be->fluid)
		{
			/* more falling fluid under it: the column goes on */
			if (below == fluid &&
			    lrg_voxel_fluid_state_get_flow (fluid_state (c, b)) == LRG_VOXEL_FLUID_FLOW_DOWN)
				return;
			em.kind = LRG_VOXEL_FLUID_EMITTER_SPLASH;
			/* the pool's surface: a full pool shows at its drawn top */
			em.y = (gdouble) y - 1.0 +
			       (gdouble) MIN ((gfloat) lrg_voxel_fluid_state_get_level (fluid_state (c, b)),
			                      FLUID_SURFACE_TOP);
		}
		else if ((below = c->ids[b]) != LRG_VOXEL_AIR &&
		         (be = block_of (c, below))->collidable && be->mode != LRG_VOXEL_RENDER_INVISIBLE)
		{
			em.kind = LRG_VOXEL_FLUID_EMITTER_IMPACT;
			em.y = (gdouble) y;
		}
		else
			return;     /* still in the air */
		lrg_voxel_mesh_data_add_fluid_emitter (out, &em);
		return;
	}
	if (!top || flow == LRG_VOXEL_FLUID_FLOW_NONE || e->fluid_params.current <= 0.0)
		return;
	em.kind = LRG_VOXEL_FLUID_EMITTER_FLOW;
	em.y = (gdouble) y + (gdouble) top_height;
	em.strength = (gfloat) e->fluid_params.current;
	switch (flow)
	{
	case LRG_VOXEL_FLUID_FLOW_POS_X: em.flow_x = 1.0f; break;
	case LRG_VOXEL_FLUID_FLOW_NEG_X: em.flow_x = -1.0f; break;
	case LRG_VOXEL_FLUID_FLOW_POS_Z: em.flow_z = 1.0f; break;
	case LRG_VOXEL_FLUID_FLOW_NEG_Z: em.flow_z = -1.0f; break;
	case LRG_VOXEL_FLUID_FLOW_NONE:
	case LRG_VOXEL_FLUID_FLOW_DOWN:
	default:
		return;
	}
	lrg_voxel_mesh_data_add_fluid_emitter (out, &em);
}

/* mesh_fluid:
 * Every fluid cell of the region: its top surface at the corner heights
 * (sloping between neighbours, turned with the flow and drawn from both
 * sides so it shows from under water), the sides it shows to the open
 * up to those heights, and its underside over open cells. Fluids go to
 * @transparent when they are blended, else to @opaque. */
static void
mesh_fluid (const Ctx        *c,
            LrgVoxelMeshData *opaque,
            LrgVoxelMeshData *transparent)
{
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	static const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	gboolean any = FALSE;
	guint    i;
	gint     x;
	gint     y;
	gint     z;

	for (i = 0; i < c->n_blocks && !any; i++)
		any = c->blocks[i].fluid;
	if (!any)
		return;
	for (z = 0; z < c->S[2]; z++)
		for (y = 0; y < c->S[1]; y++)
			for (x = 0; x < c->S[0]; x++)
			{
				gsize    i3 = pidx (c, x, y, z);
				guint16  fluid = c->fluid_ids[i3];
				const LrgVoxelBlockEntry *e = block_of (c, fluid);
				LrgVoxelMeshData *out;
				gfloat   h[2][2];
				gfloat   bright;
				gfloat   glow;
				gfloat   fx = (gfloat) x;
				gfloat   fy = (gfloat) y;
				gfloat   fz = (gfloat) z;
				gint     side;
				gboolean falling;

				if (!e->fluid || e->mode == LRG_VOXEL_RENDER_INVISIBLE)
					continue;
				falling = lrg_voxel_fluid_state_get_flow (fluid_state (c, i3)) == LRG_VOXEL_FLUID_FLOW_DOWN;
				out = (e->mode == LRG_VOXEL_RENDER_TRANSPARENT || e->mode == LRG_VOXEL_RENDER_LIQUID)
				      ? transparent : opaque;
				if (out == NULL)
					continue;
				h[0][0] = fluid_corner (c, x, y, z, 0, 0, fluid);
				h[1][0] = fluid_corner (c, x, y, z, 1, 0, fluid);
				h[0][1] = fluid_corner (c, x, y, z, 0, 1, fluid);
				h[1][1] = fluid_corner (c, x, y, z, 1, 1, fluid);
				bright = light_factor (c, light_at (c, i3));
				/* (water in the cell of a lamp does not shine) */
				glow = (c->ids[i3] == fluid) ? glow_at (c, i3) : 0.0f;
				/* 0.28: splashes and running surfaces for #LrgVoxelFluidFx */
				fluid_emitters (c, out, e, x, y, z, fluid,
				                c->fluid_ids[pidx (c, x, y + 1, z)] != fluid,
				                (h[0][0] + h[1][0] + h[0][1] + h[1][1]) * 0.25f);

				/* top: the surface, unless more fluid sits on it */
				if (c->fluid_ids[pidx (c, x, y + 1, z)] != fluid)
				{
					LrgVoxelFluidFlow flow = lrg_voxel_fluid_state_get_flow (fluid_state (c, i3));
					gfloat p[4][3] = {
						{ fx, fy + h[0][0], fz },
						{ fx, fy + h[0][1], fz + 1.0f },
						{ fx + 1.0f, fy + h[1][1], fz + 1.0f },
						{ fx + 1.0f, fy + h[1][0], fz }
					};
					gfloat uv[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
					gfloat back[4][3];
					gfloat top_scroll;
					guint  j;

					/* the texture's "up" points the way the fluid runs */
					for (j = 0; j < 4; j++)
					{
						gfloat u = uv[j][0];
						gfloat v = uv[j][1];

						switch (flow)
						{
						case LRG_VOXEL_FLUID_FLOW_POS_X: uv[j][0] = 1.0f - v; uv[j][1] = u; break;
						case LRG_VOXEL_FLUID_FLOW_NEG_X: uv[j][0] = v; uv[j][1] = 1.0f - u; break;
						case LRG_VOXEL_FLUID_FLOW_NEG_Z: uv[j][0] = 1.0f - u; uv[j][1] = 1.0f - v; break;
						case LRG_VOXEL_FLUID_FLOW_POS_Z:
						case LRG_VOXEL_FLUID_FLOW_DOWN:
						case LRG_VOXEL_FLUID_FLOW_NONE:
						default:
							break;
						}
					}
					/* the texture runs the way the fluid does (its "up" was
					 * turned to the flow above); still fluid drifts slowly */
					top_scroll = (flow == LRG_VOXEL_FLUID_FLOW_NONE) ? FLUID_SCROLL_STILL
					             : MAX (fluid_scroll (e->fluid_params.current), FLUID_SCROLL_STILL);
					emit_fluid_quad (c, out, e, p, uv, up, bright * face_shade (c, 1, 1),
					                 e->tiles[LRG_VOXEL_FACE_POS_Y], top_scroll, glow);
					/* its underside, seen by a swimmer */
					if (out == transparent)
					{
						memcpy (back, p, sizeof (back));
						emit_fluid_quad (c, out, e, back, uv, down, bright * face_shade (c, 1, -1),
						                 e->tiles[LRG_VOXEL_FACE_POS_Y], top_scroll, glow);
					}
				}

				/* bottom, over an open cell */
				if (fluid_open (c, pidx (c, x, y - 1, z), fluid))
				{
					gfloat p[4][3] = {
						{ fx, fy, fz }, { fx + 1.0f, fy, fz },
						{ fx + 1.0f, fy, fz + 1.0f }, { fx, fy, fz + 1.0f }
					};
					gfloat uv[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };

					emit_fluid_quad (c, out, e, p, uv, down, bright * face_shade (c, 1, -1),
					                 e->tiles[LRG_VOXEL_FACE_NEG_Y], 0.0f, glow);
				}

				/* sides, from the floor up to the corner heights */
				for (side = 0; side < 4; side++)
				{
					static const gint dir[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
					static const LrgVoxelFace faces[4] = {
						LRG_VOXEL_FACE_POS_X, LRG_VOXEL_FACE_NEG_X,
						LRG_VOXEL_FACE_POS_Z, LRG_VOXEL_FACE_NEG_Z
					};
					gfloat want[3] = { (gfloat) dir[side][0], 0.0f, (gfloat) dir[side][1] };
					gfloat p[4][3];
					gfloat uv[4][2];
					gfloat ha;
					gfloat hb;
					gfloat ax;
					gfloat az;
					gfloat bx;
					gfloat bz;

					if (!fluid_open (c, pidx (c, x + dir[side][0], y, z + dir[side][1]), fluid))
						continue;
					/* the edge's two corners, a then b */
					if (dir[side][0] != 0)
					{
						gint i0 = (dir[side][0] > 0) ? 1 : 0;

						ax = bx = fx + (gfloat) i0;
						az = fz;
						bz = fz + 1.0f;
						ha = h[i0][0];
						hb = h[i0][1];
					}
					else
					{
						gint k0 = (dir[side][1] > 0) ? 1 : 0;

						az = bz = fz + (gfloat) k0;
						ax = fx;
						bx = fx + 1.0f;
						ha = h[0][k0];
						hb = h[1][k0];
					}
					p[0][0] = ax; p[0][1] = fy;      p[0][2] = az;
					p[1][0] = bx; p[1][1] = fy;      p[1][2] = bz;
					p[2][0] = bx; p[2][1] = fy + hb; p[2][2] = bz;
					p[3][0] = ax; p[3][1] = fy + ha; p[3][2] = az;
					uv[0][0] = 0.0f; uv[0][1] = 0.0f;
					uv[1][0] = 1.0f; uv[1][1] = 0.0f;
					uv[2][0] = 1.0f; uv[2][1] = hb;
					uv[3][0] = 0.0f; uv[3][1] = ha;
					/* a falling column's sides pour downwards (V counts down the
					 * image, so down is a negative scroll), twice the current */
					emit_fluid_quad (c, out, e, p, uv, want,
					                 bright * face_shade (c, (dir[side][0] != 0) ? 0 : 2, 1),
					                 e->tiles[faces[side]], falling ? -fluid_scroll (2.0 * e->fluid_params.current) : 0.0f, glow);
				}
			}
}

/* ==========================================================================
 * Surface nets
 * ========================================================================== */

/* sample_density:
 * Density of a padded cell for the smooth surface. Smooth blocks are
 * inside (their stored density, else 255); air keeps a stored density
 * below the iso level so the surface lands between samples where it was
 * sculpted; every other block is outside. */
static inline guint8
sample_density (const Ctx *c,
                gsize      i)
{
	guint16 id = c->ids[i];
	const LrgVoxelBlockEntry *e;

	if (id == LRG_VOXEL_AIR)
		return (c->density != NULL) ? MIN (c->density[i], LRG_VOXEL_DENSITY_ISO - 1) : 0;
	e = block_of (c, id);
	/* a cross or box block is never part of the smooth surface */
	if (!e->smooth || e->shape != LRG_VOXEL_SHAPE_CUBE)
		return 0;
	return (c->density != NULL) ? MAX (c->density[i], LRG_VOXEL_DENSITY_ISO) : 255;
}

/* mesh_smooth:
 * Surface nets over the padded density. */
static void
mesh_smooth (const Ctx        *c,
             LrgVoxelMeshData *out)
{
	static const gint corner_off[8][3] = {
		{ 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 1, 1, 0 },
		{ 0, 0, 1 }, { 1, 0, 1 }, { 0, 1, 1 }, { 1, 1, 1 }
	};
	static const gint edges[12][2] = {
		{ 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 },
		{ 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 },
		{ 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 }
	};
	g_autofree guint8  *dens = NULL;
	g_autofree guint32 *vert = NULL;
	gsize n_padded;
	gsize i;
	gint  C[3];
	gint  x;
	gint  y;
	gint  z;
	gboolean any = FALSE;

	/* densities of the whole padded box; skip regions without smooth blocks */
	n_padded = (gsize) c->P[0] * c->P[1] * c->P[2];
	dens = g_new (guint8, n_padded);
	for (i = 0; i < n_padded; i++)
	{
		dens[i] = sample_density (c, i);
		if (dens[i] >= LRG_VOXEL_DENSITY_ISO)
			any = TRUE;
	}
	if (!any)
		return;

	/* cells c in -1 .. S-1 on each axis: index c + 1 */
	C[0] = c->S[0] + 1;
	C[1] = c->S[1] + 1;
	C[2] = c->S[2] + 1;
	vert = g_new (guint32, (gsize) C[0] * C[1] * C[2]);
	for (i = 0; i < (gsize) C[0] * C[1] * C[2]; i++)
		vert[i] = G_MAXUINT32;

	/* one vertex per cell whose corners straddle the iso level */
	for (z = -1; z < c->S[2]; z++)
		for (y = -1; y < c->S[1]; y++)
			for (x = -1; x < c->S[0]; x++)
			{
				gfloat  dc[8];
				guint   mask = 0;
				gfloat  sum[3] = { 0.0f, 0.0f, 0.0f };
				guint   n = 0;
				gfloat  g[3];
				gfloat  len;
				gint    k;
				gint    best = 0;
				gint    worst = 0;
				const LrgVoxelBlockEntry *e;
				gfloat  lf;
				gsize   ci;

				best = -1;
				for (k = 0; k < 8; k++)
				{
					dc[k] = (gfloat) dens[pidx (c, x + corner_off[k][0], y + corner_off[k][1],
					                             z + corner_off[k][2])];
					if (dc[k] >= LRG_VOXEL_DENSITY_ISO)
					{
						mask |= 1u << k;
						/* the colour comes from the uppermost inside corner (the
						 * densest of those): grass and moss on top, rock below */
						if (best < 0 || corner_off[k][1] > corner_off[best][1] ||
						    (corner_off[k][1] == corner_off[best][1] && dc[k] > dc[best]))
							best = k;
					}
					if (dc[k] < dc[worst])
						worst = k;
				}
				if (mask == 0 || mask == 0xff)
					continue;

				/* the mean of the edge crossings, in cell-local [0, 1] */
				for (k = 0; k < 12; k++)
				{
					gint   a = edges[k][0];
					gint   b = edges[k][1];
					gfloat t;
					gint   m;

					if (((mask >> a) & 1) == ((mask >> b) & 1))
						continue;
					t = ((gfloat) LRG_VOXEL_DENSITY_ISO - dc[a]) / (dc[b] - dc[a]);
					for (m = 0; m < 3; m++)
						sum[m] += (gfloat) corner_off[a][m] +
						          t * (gfloat) (corner_off[b][m] - corner_off[a][m]);
					n++;
				}

				/* outward normal: down the density gradient */
				g[0] = (dc[1] + dc[3] + dc[5] + dc[7]) - (dc[0] + dc[2] + dc[4] + dc[6]);
				g[1] = (dc[2] + dc[3] + dc[6] + dc[7]) - (dc[0] + dc[1] + dc[4] + dc[5]);
				g[2] = (dc[4] + dc[5] + dc[6] + dc[7]) - (dc[0] + dc[1] + dc[2] + dc[3]);
				len = sqrtf (g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
				if (len > 1e-6f)
				{
					g[0] = -g[0] / len;
					g[1] = -g[1] / len;
					g[2] = -g[2] / len;
				}
				else
				{
					g[0] = 0.0f;
					g[1] = 1.0f;
					g[2] = 0.0f;
				}

				/* colour of the uppermost inside corner, light of the emptiest */
				e = block_of (c, visual_at (c, pidx (c, x + corner_off[best][0], y + corner_off[best][1],
				                                     z + corner_off[best][2])));
				lf = light_factor (c, light_at (c, pidx (c, x + corner_off[worst][0],
				                                          y + corner_off[worst][1],
				                                          z + corner_off[worst][2])));
				if (c->self->face_shading)
					lf *= 0.7f + 0.3f * MAX (g[1], 0.0f);
				ci = (gsize) (x + 1) + (gsize) C[0] * ((gsize) (y + 1) + (gsize) C[1] * (gsize) (z + 1));
				{
					gfloat tu = 0.0f;
					gfloat tv = 0.0f;

					/* smooth surfaces are untextured: the white tile (layer) */
					gfloat px = (gfloat) x + 0.5f + sum[0] / (gfloat) n;
					gfloat py = (gfloat) y + 0.5f + sum[1] / (gfloat) n;
					gfloat pz = (gfloat) z + 0.5f + sum[2] / (gfloat) n;
					guint8 cr = (guint8) CLAMP ((gint) lrintf (e->color[0] * lf), 0, 255);
					guint8 cg = (guint8) CLAMP ((gint) lrintf (e->color[1] * lf), 0, 255);
					guint8 cb = (guint8) CLAMP ((gint) lrintf (e->color[2] * lf), 0, 255);

					if (c->array)
						vert[ci] = lrg_voxel_mesh_data_add_vertex_layered (out, px, py, pz, g[0], g[1], g[2],
						                                                   0.5f, 0.5f, c->white_layer,
						                                                   cr, cg, cb, 255);
					else
					{
						if (c->atlas)
							tile_uv (c, c->tiles_x * (c->rows - 1), 0.5f, 0.5f, &tu, &tv);
						vert[ci] = lrg_voxel_mesh_data_add_vertex (out, px, py, pz, g[0], g[1], g[2],
						                                           tu, tv, cr, cg, cb, 255);
					}
				}
			}

	/* one quad per sign-changing sample edge whose lower end is inside */
	for (z = 0; z < c->S[2]; z++)
		for (y = 0; y < c->S[1]; y++)
			for (x = 0; x < c->S[0]; x++)
			{
				gint     p[3] = { x, y, z };
				gboolean in0 = dens[pidx (c, x, y, z)] >= LRG_VOXEL_DENSITY_ISO;
				gint     a;

				for (a = 0; a < 3; a++)
				{
					gint     q[3];
					gint     b = (a + 1) % 3;
					gint     cc = (a + 2) % 3;
					gboolean in1;
					guint32  vq[4];
					gint     j;
					gboolean ok = TRUE;

					memcpy (q, p, sizeof (q));
					q[a] += 1;
					in1 = dens[pidx3 (c, q)] >= LRG_VOXEL_DENSITY_ISO;
					if (in0 == in1)
						continue;

					/* the four cells around the edge, counter-clockwise from +a */
					for (j = 0; j < 4; j++)
					{
						static const gint ob[4] = { 0, 1, 1, 0 };
						static const gint oc[4] = { 0, 0, 1, 1 };
						gint cell[3];
						gsize ci;

						memcpy (cell, p, sizeof (cell));
						cell[b] -= ob[j];
						cell[cc] -= oc[j];
						ci = (gsize) (cell[0] + 1) + (gsize) C[0] *
						     ((gsize) (cell[1] + 1) + (gsize) C[1] * (gsize) (cell[2] + 1));
						vq[j] = vert[ci];
						if (vq[j] == G_MAXUINT32)
							ok = FALSE;
					}
					if (!ok)
						continue;
					/*
					 * The cells sit at (+,+), (-,+), (-,-), (+,-) in (b, c), which
					 * is counter-clockwise seen from +a (b x c = a). Solid on the
					 * low side means the surface faces +a: keep that order;
					 * otherwise reverse it.
					 */
					if (in0)
					{
						lrg_voxel_mesh_data_add_triangle (out, vq[0], vq[1], vq[2]);
						lrg_voxel_mesh_data_add_triangle (out, vq[0], vq[2], vq[3]);
					}
					else
					{
						lrg_voxel_mesh_data_add_triangle (out, vq[0], vq[3], vq[2]);
						lrg_voxel_mesh_data_add_triangle (out, vq[0], vq[2], vq[1]);
					}
				}
			}
}

/* ==========================================================================
 * Entry points
 * ========================================================================== */

/* mesh_padded:
 * lrg_voxel_mesher_mesh_padded() with an optional padded array of the
 * block drawn per cell (registry variants of block states). */
static gboolean
mesh_padded (LrgVoxelMesher   *self,
             const guint16    *ids,
             const guint16    *visual,
             const guint8     *facing,
             const guint16    *states,
             const guint16    *fluid_ids,
             const guint16    *fluid_states,
             const guint8     *light,
             const guint8     *density,
             guint             size_x,
             guint             size_y,
             guint             size_z,
             LrgVoxelMeshData *opaque,
             LrgVoxelMeshData *transparent)
{
	Ctx   c;
	guint tiles_y;
	guint l;

	if (size_x == 0 || size_y == 0 || size_z == 0 ||
	    size_x > MAX_REGION_EDGE || size_y > MAX_REGION_EDGE || size_z > MAX_REGION_EDGE)
		return FALSE;

	memset (&c, 0, sizeof (c));
	c.self = self;
	c.blocks = lrg_voxel_block_registry_peek_entries (self->registry, &c.n_blocks);
	c.ids = ids;
	c.visual = visual;
	c.facing = facing;
	c.states = states;
	/* 0.32: without waterlogged cells the fluids are the fluid blocks */
	c.fluid_ids = (fluid_ids != NULL) ? fluid_ids : ids;
	c.fluid_states = (fluid_ids != NULL) ? fluid_states : states;
	c.light = light;
	c.density = density;
	c.S[0] = (gint) size_x;
	c.S[1] = (gint) size_y;
	c.S[2] = (gint) size_z;
	c.P[0] = c.S[0] + 2;
	c.P[1] = c.S[1] + 2;
	c.P[2] = c.S[2] + 2;
	c.atlas = lrg_voxel_block_registry_get_atlas (self->registry, &c.tiles_x, &tiles_y) != NULL;
	c.rows = tiles_y + 1;
	c.array = c.atlas && self->texture_array;
	c.white_layer = (gfloat) (c.tiles_x * tiles_y);

	/* brightness of light levels 0..15: a gentle curve above the floor */
	for (l = 0; l < 16; l++)
		c.light_lut[l] = self->min_light +
		                 (1.0f - self->min_light) * powf ((gfloat) l / 15.0f, 1.4f);

	mesh_blocky (&c, opaque, transparent);
	mesh_cross (&c, opaque, transparent);
	mesh_boxes (&c, opaque, transparent);
	mesh_fluid (&c, opaque, transparent);
	if (opaque != NULL)
		mesh_smooth (&c, opaque);
	return TRUE;
}

gboolean
lrg_voxel_mesher_mesh_padded (LrgVoxelMesher   *self,
                              const guint16    *ids,
                              const guint8     *light,
                              const guint8     *density,
                              guint             size_x,
                              guint             size_y,
                              guint             size_z,
                              LrgVoxelMeshData *opaque,
                              LrgVoxelMeshData *transparent)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESHER (self), FALSE);
	g_return_val_if_fail (ids != NULL, FALSE);

	return mesh_padded (self, ids, NULL, NULL, NULL, NULL, NULL, light, density, size_x, size_y, size_z,
	                    opaque, transparent);
}

/* any_facing:
 * Whether any registered block turns with its state. */
static gboolean
any_facing (LrgVoxelMesher *self)
{
	const LrgVoxelBlockEntry *blocks;
	guint n;
	guint i;

	blocks = lrg_voxel_block_registry_peek_entries (self->registry, &n);
	for (i = 0; i < n; i++)
		if (blocks[i].facing)
			return TRUE;
	return FALSE;
}

/* any_fluid:
 * Whether any registered block is a fluid. */
static gboolean
any_fluid (LrgVoxelMesher *self)
{
	const LrgVoxelBlockEntry *blocks;
	guint n;
	guint i;

	blocks = lrg_voxel_block_registry_peek_entries (self->registry, &n);
	for (i = 0; i < n; i++)
		if (blocks[i].fluid)
			return TRUE;
	return FALSE;
}

/* visual_ids:
 * The block drawn per cell of a padded box of @world, or %NULL when no
 * cell's state has a variant, and (0.20) each cell's facing in
 * @out_facing, or %NULL when every cell faces 0, and (0.26) the states
 * themselves in @out_states when the registry has fluids (their amounts
 * shape the surfaces) or its lamps are to glow, else %NULL. The common case (no variants, no
 * facing blocks, no fluids) copies no states at all. */
static guint16 *
visual_ids (LrgVoxelMesher *self,
            LrgVoxelWorld  *world,
            const guint16  *ids,
            gint            x0,
            gint            y0,
            gint            z0,
            guint           px,
            guint           py,
            guint           pz,
            guint8        **out_facing,
            guint16       **out_states)
{
	g_autofree guint16 *states = NULL;
	guint16            *visual = NULL;
	guint8             *facing = NULL;
	gsize               n = (gsize) px * py * pz;
	gboolean            variants;
	gboolean            facings;
	gboolean            fluids;
	gboolean            glows;
	gsize               i;

	*out_facing = NULL;
	*out_states = NULL;
	variants = lrg_voxel_block_registry_get_variant_count (self->registry) > 0;
	facings = any_facing (self);
	fluids = any_fluid (self);
	/* 0.36: whether a lamp shines is in its state */
	glows = self->glow && self->texture_array;
	if (!variants && !facings && !fluids && !glows)
		return NULL;
	states = g_new (guint16, n);
	if (!lrg_voxel_world_copy_states (world, x0, y0, z0, px, py, pz, states))
		return NULL;
	if (fluids || glows)
		*out_states = g_memdup2 (states, sizeof (guint16) * n);
	if (!variants && !facings)
		return NULL;
	for (i = 0; i < n; i++)
	{
		guint16 v;

		if (states[i] == 0)
			continue;
		if (facings)
		{
			guint f = lrg_voxel_block_registry_facing_of (self->registry, ids[i], states[i]);

			if (f != 0)
			{
				if (facing == NULL)
					facing = g_new0 (guint8, n);
				facing[i] = (guint8) f;
			}
		}
		if (!variants)
			continue;
		v = lrg_voxel_block_registry_get_variant (self->registry, ids[i], states[i]);
		if (v == ids[i])
			continue;
		if (visual == NULL)
			visual = g_memdup2 (ids, sizeof (guint16) * n);
		visual[i] = v;
	}
	*out_facing = facing;
	return visual;
}

gboolean
lrg_voxel_mesher_mesh_region (LrgVoxelMesher   *self,
                              LrgVoxelSource   *source,
                              gint              x0,
                              gint              y0,
                              gint              z0,
                              guint             size_x,
                              guint             size_y,
                              guint             size_z,
                              LrgVoxelMeshData *opaque,
                              LrgVoxelMeshData *transparent)
{
	g_autofree guint16 *ids = NULL;
	g_autofree guint16 *visual = NULL;
	g_autofree guint8  *facing = NULL;
	g_autofree guint16 *states = NULL;
	g_autofree guint16 *fluid_ids = NULL;
	g_autofree guint16 *fluid_states = NULL;
	g_autofree guint8  *light = NULL;
	g_autofree guint8  *density = NULL;
	guint px;
	guint py;
	guint pz;

	g_return_val_if_fail (LRG_IS_VOXEL_MESHER (self), FALSE);
	g_return_val_if_fail (LRG_IS_VOXEL_SOURCE (source), FALSE);

	if (size_x == 0 || size_y == 0 || size_z == 0 ||
	    size_x > MAX_REGION_EDGE || size_y > MAX_REGION_EDGE || size_z > MAX_REGION_EDGE)
		return FALSE;
	px = size_x + 2;
	py = size_y + 2;
	pz = size_z + 2;
	ids = g_new (guint16, (gsize) px * py * pz);
	lrg_voxel_source_copy_region (source, x0 - 1, y0 - 1, z0 - 1, px, py, pz, ids);
	density = g_new (guint8, (gsize) px * py * pz);
	if (LRG_IS_VOXEL_WORLD (source))
	{
		light = g_new (guint8, (gsize) px * py * pz);
		lrg_voxel_world_copy_channels (LRG_VOXEL_WORLD (source), x0 - 1, y0 - 1, z0 - 1,
		                               px, py, pz, light, density);
		visual = visual_ids (self, LRG_VOXEL_WORLD (source), ids, x0 - 1, y0 - 1, z0 - 1, px, py, pz,
		                     &facing, &states);
		/* 0.32: the fluids of waterlogged cells, only when some chunk has one */
		if (any_fluid (self))
			lrg_voxel_world_copy_fluids (LRG_VOXEL_WORLD (source), x0 - 1, y0 - 1, z0 - 1, px, py, pz,
			                             ids, states, &fluid_ids, &fluid_states);
	}
	else
	{
		guint x;
		guint y;
		guint z;
		gsize i = 0;

		for (z = 0; z < pz; z++)
			for (y = 0; y < py; y++)
				for (x = 0; x < px; x++)
					density[i++] = lrg_voxel_source_get_density (source, x0 - 1 + (gint) x,
					                                             y0 - 1 + (gint) y, z0 - 1 + (gint) z);
	}
	return mesh_padded (self, ids, visual, facing, states, fluid_ids, fluid_states, light, density,
	                    size_x, size_y, size_z, opaque, transparent);
}

gboolean
lrg_voxel_mesher_mesh_chunk (LrgVoxelMesher   *self,
                             LrgVoxelWorld    *world,
                             gint              cx,
                             gint              cy,
                             gint              cz,
                             LrgVoxelMeshData *opaque,
                             LrgVoxelMeshData *transparent)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESHER (self), FALSE);
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), FALSE);

	return lrg_voxel_mesher_mesh_region (self, LRG_VOXEL_SOURCE (world),
	                                     cx * LRG_VOXEL_CHUNK_SIZE, cy * LRG_VOXEL_CHUNK_SIZE,
	                                     cz * LRG_VOXEL_CHUNK_SIZE, LRG_VOXEL_CHUNK_SIZE,
	                                     LRG_VOXEL_CHUNK_SIZE, LRG_VOXEL_CHUNK_SIZE,
	                                     opaque, transparent);
}

gboolean
lrg_voxel_mesher_mesh_volume (LrgVoxelMesher   *self,
                              LrgVoxelVolume   *volume,
                              LrgVoxelMeshData *opaque,
                              LrgVoxelMeshData *transparent)
{
	guint sx;
	guint sy;
	guint sz;

	g_return_val_if_fail (LRG_IS_VOXEL_MESHER (self), FALSE);
	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (volume), FALSE);

	lrg_voxel_volume_get_size (volume, &sx, &sy, &sz);
	return lrg_voxel_mesher_mesh_region (self, LRG_VOXEL_SOURCE (volume), 0, 0, 0, sx, sy, sz,
	                                     opaque, transparent);
}
