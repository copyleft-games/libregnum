/* lrg-voxel-vox.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * MagicaVoxel .vox codec. The reader collects the models, palette,
 * materials and scene-graph nodes first, then walks the graph from node
 * 0 composing transforms and turns every visible shape into a model
 * part. All reads go through LrgVoxelReader, which fails instead of
 * reading past the end.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lrg-voxel-vox.h"
#include "lrg-voxel-private.h"
#include "../lrg-log.h"

#define VOX_ID(a, b, c, d) ((guint32) (a) | ((guint32) (b) << 8) | ((guint32) (c) << 16) | ((guint32) (d) << 24))

#define VOX_MAX_DEPTH  (64)
#define VOX_MAX_DICT   (4096)

typedef enum
{
	NODE_TRN,
	NODE_GRP,
	NODE_SHP
} NodeType;

typedef struct
{
	guint32        size[3];
	const guint8  *voxels;   /* 4 bytes each, inside the file's bytes */
	guint32        count;
} VoxModel;

typedef struct
{
	guint32  model;
	gint     frame;
} ShapeModel;

typedef struct
{
	NodeType    type;
	GHashTable *attrs;      /* gchar* -> gchar* */
	GHashTable *frame0;     /* nTRN: first frame's dict */
	gint32      child;      /* nTRN */
	GArray     *children;   /* nGRP: gint32 */
	GArray     *models;     /* nSHP: ShapeModel */
} VoxNode;

/* an integer affine transform: w = R * v + T */
typedef struct
{
	gint r[3][3];
	gint t[3];
} VoxXform;

typedef struct
{
	GPtrArray    *models;   /* VoxModel */
	GHashTable   *nodes;    /* GINT_TO_POINTER (id) -> VoxNode */
	guint8        rgba[256][4];
	gboolean      have_rgba;
	GHashTable   *materials; /* GINT_TO_POINTER (palette index) -> GHashTable dict */
	LrgVoxelModel *out;
	GArray       *parents;   /* gint per emitted part, from _lrg_parent */
	GError      **error;
	gboolean      failed;
} VoxReader;

static void
vox_node_free (gpointer data)
{
	VoxNode *n = data;

	g_clear_pointer (&n->attrs, g_hash_table_unref);
	g_clear_pointer (&n->frame0, g_hash_table_unref);
	g_clear_pointer (&n->children, g_array_unref);
	g_clear_pointer (&n->models, g_array_unref);
	g_free (n);
}

/* vox_fail:
 * Records the first error. */
static void
vox_fail (VoxReader   *vr,
          const gchar *what)
{
	if (!vr->failed)
		g_set_error (vr->error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, ".vox: %s", what);
	vr->failed = TRUE;
}

/* ==========================================================================
 * Reading chunks
 * ========================================================================== */

/* read_string:
 * A .vox STRING (int length + bytes) as a new NUL-terminated string. */
static gchar *
read_string (LrgVoxelReader *r)
{
	guint32       len = lrg_voxel_get_u32 (r);
	const guint8 *p;

	if (r->failed || len > r->size - r->pos)
	{
		r->failed = TRUE;
		return NULL;
	}
	p = lrg_voxel_get_bytes (r, len);
	return g_strndup ((const gchar *) p, len);
}

/* read_dict:
 * A .vox DICT as a string table, or NULL when truncated. */
static GHashTable *
read_dict (LrgVoxelReader *r)
{
	GHashTable *d;
	guint32 n;
	guint32 i;

	n = lrg_voxel_get_u32 (r);
	if (r->failed || n > VOX_MAX_DICT || (gsize) n * 8 > r->size - r->pos)
	{
		r->failed = TRUE;
		return NULL;
	}
	d = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	for (i = 0; i < n; i++)
	{
		gchar *k = read_string (r);
		gchar *v = read_string (r);

		if (k == NULL || v == NULL)
		{
			g_free (k);
			g_free (v);
			g_hash_table_unref (d);
			r->failed = TRUE;
			return NULL;
		}
		g_hash_table_replace (d, k, v);
	}
	return d;
}

/* add_node:
 * Stores a scene node; a repeated id is corrupt. */
static void
add_node (VoxReader *vr,
          gint32     id,
          VoxNode   *node)
{
	if (id < 0 || g_hash_table_contains (vr->nodes, GINT_TO_POINTER (id)))
	{
		vox_node_free (node);
		vox_fail (vr, "repeated or negative scene node id");
		return;
	}
	g_hash_table_insert (vr->nodes, GINT_TO_POINTER (id), node);
}

/* read_chunk:
 * Parses one chunk's content (its children are walked by the caller). */
static void
read_chunk (VoxReader     *vr,
            guint32        id,
            const guint8  *content,
            guint32        len,
            guint32       *pending_size,
            gboolean      *have_size)
{
	LrgVoxelReader r;

	lrg_voxel_reader_init (&r, content, len);
	if (id == VOX_ID ('S', 'I', 'Z', 'E'))
	{
		pending_size[0] = lrg_voxel_get_u32 (&r);
		pending_size[1] = lrg_voxel_get_u32 (&r);
		pending_size[2] = lrg_voxel_get_u32 (&r);
		if (r.failed || pending_size[0] == 0 || pending_size[1] == 0 || pending_size[2] == 0 ||
		    pending_size[0] > LRG_VOXEL_VOX_MAX_EDGE * 4 || pending_size[1] > LRG_VOXEL_VOX_MAX_EDGE * 4 ||
		    pending_size[2] > LRG_VOXEL_VOX_MAX_EDGE * 4)
		{
			vox_fail (vr, "bad SIZE chunk");
			return;
		}
		*have_size = TRUE;
	}
	else if (id == VOX_ID ('X', 'Y', 'Z', 'I'))
	{
		VoxModel *m;
		guint32   n = lrg_voxel_get_u32 (&r);

		if (!*have_size)
		{
			vox_fail (vr, "XYZI without SIZE");
			return;
		}
		if (r.failed || (gsize) n * 4 > r.size - r.pos)
		{
			vox_fail (vr, "truncated XYZI chunk");
			return;
		}
		m = g_new0 (VoxModel, 1);
		memcpy (m->size, pending_size, sizeof m->size);
		m->voxels = lrg_voxel_get_bytes (&r, (gsize) n * 4);
		m->count = n;
		g_ptr_array_add (vr->models, m);
		*have_size = FALSE;
	}
	else if (id == VOX_ID ('R', 'G', 'B', 'A'))
	{
		const guint8 *p = lrg_voxel_get_bytes (&r, 1024);

		if (p == NULL)
		{
			vox_fail (vr, "truncated RGBA chunk");
			return;
		}
		memcpy (vr->rgba, p, 1024);
		vr->have_rgba = TRUE;
	}
	else if (id == VOX_ID ('M', 'A', 'T', 'L'))
	{
		gint32      mid = lrg_voxel_get_i32 (&r);
		GHashTable *d = read_dict (&r);

		if (d == NULL)
		{
			vox_fail (vr, "truncated MATL chunk");
			return;
		}
		if (mid >= 1 && mid <= 255)
			g_hash_table_replace (vr->materials, GINT_TO_POINTER (mid), d);
		else
			g_hash_table_unref (d);
	}
	else if (id == VOX_ID ('n', 'T', 'R', 'N'))
	{
		VoxNode *node = g_new0 (VoxNode, 1);
		gint32   nid = lrg_voxel_get_i32 (&r);
		guint32  frames;
		guint32  f;

		node->type = NODE_TRN;
		node->attrs = read_dict (&r);
		node->child = lrg_voxel_get_i32 (&r);
		(void) lrg_voxel_get_i32 (&r);   /* reserved */
		(void) lrg_voxel_get_i32 (&r);   /* layer */
		frames = lrg_voxel_get_u32 (&r);
		for (f = 0; !r.failed && f < frames; f++)
		{
			GHashTable *d = read_dict (&r);

			if (d == NULL)
				break;
			if (f == 0)
				node->frame0 = d;
			else
				g_hash_table_unref (d);
		}
		if (r.failed || node->attrs == NULL)
		{
			vox_node_free (node);
			vox_fail (vr, "truncated nTRN chunk");
			return;
		}
		add_node (vr, nid, node);
	}
	else if (id == VOX_ID ('n', 'G', 'R', 'P'))
	{
		VoxNode *node = g_new0 (VoxNode, 1);
		gint32   nid = lrg_voxel_get_i32 (&r);
		guint32  n;
		guint32  i;

		node->type = NODE_GRP;
		node->attrs = read_dict (&r);
		n = lrg_voxel_get_u32 (&r);
		if (r.failed || node->attrs == NULL || (gsize) n * 4 > r.size - r.pos)
		{
			vox_node_free (node);
			vox_fail (vr, "truncated nGRP chunk");
			return;
		}
		node->children = g_array_sized_new (FALSE, FALSE, sizeof (gint32), n);
		for (i = 0; i < n; i++)
		{
			gint32 c = lrg_voxel_get_i32 (&r);

			g_array_append_val (node->children, c);
		}
		add_node (vr, nid, node);
	}
	else if (id == VOX_ID ('n', 'S', 'H', 'P'))
	{
		VoxNode *node = g_new0 (VoxNode, 1);
		gint32   nid = lrg_voxel_get_i32 (&r);
		guint32  n;
		guint32  i;

		node->type = NODE_SHP;
		node->attrs = read_dict (&r);
		n = lrg_voxel_get_u32 (&r);
		if (r.failed || node->attrs == NULL || n == 0 || (gsize) n * 8 > r.size - r.pos)
		{
			vox_node_free (node);
			vox_fail (vr, "bad nSHP chunk");
			return;
		}
		node->models = g_array_sized_new (FALSE, FALSE, sizeof (ShapeModel), n);
		for (i = 0; i < n; i++)
		{
			ShapeModel  sm;
			GHashTable *d;
			const gchar *fs;

			sm.model = lrg_voxel_get_u32 (&r);
			d = read_dict (&r);
			if (d == NULL)
			{
				vox_node_free (node);
				vox_fail (vr, "truncated nSHP chunk");
				return;
			}
			fs = g_hash_table_lookup (d, "_f");
			sm.frame = (fs != NULL) ? (gint) g_ascii_strtoll (fs, NULL, 10) : (gint) i;
			g_hash_table_unref (d);
			g_array_append_val (node->models, sm);
		}
		add_node (vr, nid, node);
	}
	/* PACK, LAYR, rOBJ, rCAM, NOTE, IMAP and unknown chunks: skipped */
}

/* ==========================================================================
 * Scene graph
 * ========================================================================== */

static void
xform_identity (VoxXform *x)
{
	memset (x, 0, sizeof *x);
	x->r[0][0] = 1;
	x->r[1][1] = 1;
	x->r[2][2] = 1;
}

/* parse_rotation:
 * Decodes a .vox rotation byte: bits 0-1 the column of row 0's one,
 * bits 2-3 row 1's, bits 4-6 the signs of rows 0-2. */
static gboolean
parse_rotation (const gchar *s,
                gint         out[3][3])
{
	gint64 v = g_ascii_strtoll (s, NULL, 10);
	gint c0;
	gint c1;
	gint c2;

	if (v < 0 || v > 127)
		return FALSE;
	c0 = (gint) (v & 3);
	c1 = (gint) ((v >> 2) & 3);
	if (c0 > 2 || c1 > 2 || c0 == c1)
		return FALSE;
	c2 = 3 - c0 - c1;
	memset (out, 0, sizeof (gint) * 9);
	out[0][c0] = (v & 16) ? -1 : 1;
	out[1][c1] = (v & 32) ? -1 : 1;
	out[2][c2] = (v & 64) ? -1 : 1;
	return TRUE;
}

/* local_xform:
 * An nTRN node's own transform (its first frame). */
static gboolean
local_xform (VoxNode  *n,
             VoxXform *out)
{
	const gchar *t;
	const gchar *r;

	xform_identity (out);
	if (n->frame0 == NULL)
		return TRUE;
	t = g_hash_table_lookup (n->frame0, "_t");
	r = g_hash_table_lookup (n->frame0, "_r");
	if (t != NULL && sscanf (t, "%d %d %d", &out->t[0], &out->t[1], &out->t[2]) != 3)
		return FALSE;
	if (r != NULL && !parse_rotation (r, out->r))
		return FALSE;
	return TRUE;
}

/* compose:
 * out = parent o local (apply local first). */
static void
compose (const VoxXform *parent,
         const VoxXform *local,
         VoxXform       *out)
{
	VoxXform o;
	gint i;
	gint j;
	gint k;

	for (i = 0; i < 3; i++)
	{
		o.t[i] = parent->t[i];
		for (j = 0; j < 3; j++)
		{
			o.r[i][j] = 0;
			for (k = 0; k < 3; k++)
				o.r[i][j] += parent->r[i][k] * local->r[k][j];
			o.t[i] += parent->r[i][j] * local->t[j];
		}
	}
	*out = o;
}

static gint
compare_shape_frames (gconstpointer a,
                      gconstpointer b)
{
	const ShapeModel *x = a;
	const ShapeModel *y = b;

	return (x->frame > y->frame) - (x->frame < y->frame);
}

/* model_to_part_cells:
 * Calls @fn for every voxel of model @m placed by @x, in libregnum
 * space. The model's pivot is floor (size / 2), as MagicaVoxel does. */
typedef void (*CellFn) (gint x, gint y, gint z, guint8 color, gpointer data);

static void
place_model (const VoxModel *m,
             const VoxXform *x,
             CellFn          fn,
             gpointer        data)
{
	gint half[3];
	guint32 i;
	gint a;

	for (a = 0; a < 3; a++)
		half[a] = (gint) (m->size[a] / 2);
	for (i = 0; i < m->count; i++)
	{
		const guint8 *v = m->voxels + (gsize) i * 4;
		gint l[3];
		gint w[3];

		if (v[3] == 0 || v[0] >= m->size[0] || v[1] >= m->size[1] || v[2] >= m->size[2])
			continue;
		l[0] = (gint) v[0] - half[0];
		l[1] = (gint) v[1] - half[1];
		l[2] = (gint) v[2] - half[2];
		for (a = 0; a < 3; a++)
			w[a] = x->r[a][0] * l[0] + x->r[a][1] * l[1] + x->r[a][2] * l[2] + x->t[a];
		/* Z-up to Y-up: (x, y, z) -> (x, z, -y - 1) */
		fn (w[0], w[2], -w[1] - 1, v[3], data);
	}
}

typedef struct
{
	gint     mn[3];
	gint     mx[3];
	gboolean any;
} BoundsAcc;

static void
bounds_fn (gint     x,
           gint     y,
           gint     z,
           guint8   color,
           gpointer data)
{
	BoundsAcc *b = data;
	gint p[3];
	gint a;

	p[0] = x;
	p[1] = y;
	p[2] = z;
	for (a = 0; a < 3; a++)
	{
		if (!b->any || p[a] < b->mn[a])
			b->mn[a] = p[a];
		if (!b->any || p[a] > b->mx[a])
			b->mx[a] = p[a];
	}
	b->any = TRUE;
}

typedef struct
{
	LrgVoxelVolume *vol;
	const gint     *origin;
} FillAcc;

static void
fill_fn (gint     x,
         gint     y,
         gint     z,
         guint8   color,
         gpointer data)
{
	FillAcc *f = data;

	lrg_voxel_volume_set (f->vol, x - f->origin[0], y - f->origin[1], z - f->origin[2], color);
}

/* emit_shape:
 * Turns a shape node into a model part. */
static void
emit_shape (VoxReader      *vr,
            VoxNode        *shape,
            VoxNode        *trn,
            const VoxXform *x)
{
	g_autoptr(GArray) order = NULL;
	BoundsAcc b;
	const gchar *name = NULL;
	const gchar *s;
	guint i;
	gint part = -1;

	/* frames in "_f" order; every model id must exist */
	order = g_array_copy (shape->models);
	g_array_sort (order, compare_shape_frames);
	memset (&b, 0, sizeof b);
	for (i = 0; i < order->len; i++)
	{
		ShapeModel *sm = &g_array_index (order, ShapeModel, i);

		if (sm->model >= vr->models->len)
		{
			vox_fail (vr, "shape names a missing model");
			return;
		}
		place_model (g_ptr_array_index (vr->models, sm->model), x, bounds_fn, &b);
	}
	if (!b.any)
	{
		/* an empty shape still holds its place in the part list */
		b.mn[0] = x->t[0];
		b.mn[1] = x->t[2];
		b.mn[2] = -x->t[1] - 1;
		memcpy (b.mx, b.mn, sizeof b.mn);
	}
	if ((gint64) b.mx[0] - b.mn[0] >= LRG_VOXEL_VOLUME_MAX_EDGE ||
	    (gint64) b.mx[1] - b.mn[1] >= LRG_VOXEL_VOLUME_MAX_EDGE ||
	    (gint64) b.mx[2] - b.mn[2] >= LRG_VOXEL_VOLUME_MAX_EDGE)
	{
		vox_fail (vr, "a shape is too large");
		return;
	}

	for (i = 0; i < order->len; i++)
	{
		ShapeModel *sm = &g_array_index (order, ShapeModel, i);
		g_autoptr(LrgVoxelVolume) vol = lrg_voxel_volume_new ((guint) (b.mx[0] - b.mn[0] + 1),
		                                                      (guint) (b.mx[1] - b.mn[1] + 1),
		                                                      (guint) (b.mx[2] - b.mn[2] + 1));
		FillAcc f;

		if (vol == NULL)
		{
			vox_fail (vr, "a shape is too large");
			return;
		}
		f.vol = vol;
		f.origin = b.mn;
		place_model (g_ptr_array_index (vr->models, sm->model), x, fill_fn, &f);
		if (i == 0)
			part = lrg_voxel_model_add_part (vr->out, NULL, vol, b.mn[0], b.mn[1], b.mn[2]);
		else if (part >= 0)
			lrg_voxel_model_add_part_frame (vr->out, (guint) part, vol);
	}
	if (part < 0)
	{
		vox_fail (vr, "too many shapes");
		return;
	}

	/* names and libregnum's own attributes */
	if (trn != NULL)
		name = g_hash_table_lookup (trn->attrs, "_name");
	if (name != NULL && g_utf8_validate (name, -1, NULL) && name[0] != '\0')
		lrg_voxel_model_set_part_name (vr->out, (guint) part, name);
	else
	{
		g_autofree gchar *def = g_strdup_printf ("shape-%d", part);

		lrg_voxel_model_set_part_name (vr->out, (guint) part, def);
	}
	{
		gint parent = -1;

		if (trn != NULL && (s = g_hash_table_lookup (trn->attrs, "_lrg_bone")) != NULL &&
		    g_utf8_validate (s, -1, NULL))
			lrg_voxel_model_set_part_bone (vr->out, (guint) part, s);
		if (trn != NULL && (s = g_hash_table_lookup (trn->attrs, "_lrg_parent")) != NULL)
			parent = (gint) g_ascii_strtoll (s, NULL, 10);
		g_array_append_val (vr->parents, parent);
		if (trn != NULL && (s = g_hash_table_lookup (trn->attrs, "_lrg_pivot")) != NULL)
		{
			gchar **parts = g_strsplit (s, " ", 0);

			if (g_strv_length (parts) == 3)
				lrg_voxel_model_set_part_pivot (vr->out, (guint) part, (gfloat) g_ascii_strtod (parts[0], NULL),
				                                (gfloat) g_ascii_strtod (parts[1], NULL),
				                                (gfloat) g_ascii_strtod (parts[2], NULL));
			g_strfreev (parts);
		}
	}
}

/* walk:
 * Visits node @id under transform @x; @trn is the transform node that
 * placed it (names and attributes come from there). */
static void
walk (VoxReader      *vr,
      gint32          id,
      const VoxXform *x,
      VoxNode        *trn,
      guint           depth)
{
	VoxNode *n;
	guint i;

	if (vr->failed)
		return;
	if (depth > VOX_MAX_DEPTH)
	{
		vox_fail (vr, "scene graph too deep (or a cycle)");
		return;
	}
	n = g_hash_table_lookup (vr->nodes, GINT_TO_POINTER (id));
	if (n == NULL)
	{
		vox_fail (vr, "scene graph names a missing node");
		return;
	}
	if (n->type == NODE_TRN)
	{
		const gchar *hidden = g_hash_table_lookup (n->attrs, "_hidden");
		VoxXform local;
		VoxXform world;

		if (hidden != NULL && g_strcmp0 (hidden, "1") == 0)
			return;
		if (!local_xform (n, &local))
		{
			vox_fail (vr, "bad nTRN transform");
			return;
		}
		compose (x, &local, &world);
		walk (vr, n->child, &world, n, depth + 1);
	}
	else if (n->type == NODE_GRP)
	{
		for (i = 0; i < n->children->len; i++)
			walk (vr, g_array_index (n->children, gint32, i), x, NULL, depth + 1);
	}
	else
		emit_shape (vr, n, trn, x);
}

/* apply_palette:
 * RGBA and MATL into the model's palette. */
static void
apply_palette (VoxReader *vr)
{
	LrgVoxelPalette *pal = lrg_voxel_model_get_palette (vr->out);
	guint i;

	if (vr->have_rgba)
		for (i = 1; i < 256; i++)
			lrg_voxel_palette_set_color (pal, i, vr->rgba[i - 1][0], vr->rgba[i - 1][1], vr->rgba[i - 1][2],
			                             vr->rgba[i - 1][3]);
	for (i = 1; i < 256; i++)
	{
		GHashTable *d = g_hash_table_lookup (vr->materials, GINT_TO_POINTER (i));
		const gchar *type;
		const gchar *s;
		LrgVoxelMaterialKind kind = LRG_VOXEL_MATERIAL_DIFFUSE;
		gfloat rough;
		gfloat metal;
		gfloat emit;

		if (d == NULL)
			continue;
		lrg_voxel_palette_get_material (pal, i, NULL, &rough, &metal, &emit);
		type = g_hash_table_lookup (d, "_type");
		if (g_strcmp0 (type, "_metal") == 0)
			kind = LRG_VOXEL_MATERIAL_METAL;
		else if (g_strcmp0 (type, "_glass") == 0)
			kind = LRG_VOXEL_MATERIAL_GLASS;
		else if (g_strcmp0 (type, "_emit") == 0)
			kind = LRG_VOXEL_MATERIAL_EMIT;
		if ((s = g_hash_table_lookup (d, "_rough")) != NULL)
			rough = (gfloat) CLAMP (g_ascii_strtod (s, NULL), 0.0, 1.0);
		if ((s = g_hash_table_lookup (d, "_metal")) != NULL)
			metal = (gfloat) CLAMP (g_ascii_strtod (s, NULL), 0.0, 1.0);
		if ((s = g_hash_table_lookup (d, "_emit")) != NULL)
			emit = (gfloat) CLAMP (g_ascii_strtod (s, NULL), 0.0, 100.0);
		lrg_voxel_palette_set_material (pal, i, kind, rough, metal, emit);
	}
}

LrgVoxelModel *
lrg_voxel_model_new_from_vox (GBytes  *bytes,
                              GError **error)
{
	g_autoptr(LrgVoxelModel) model = NULL;
	VoxReader      vr;
	LrgVoxelReader r;
	const guint8  *data;
	gsize          size;
	guint32        version;
	guint32        main_content;
	guint32        main_children;
	guint32        pending_size[3] = { 0, 0, 0 };
	gboolean       have_size = FALSE;
	gsize          end;
	guint          i;

	g_return_val_if_fail (bytes != NULL, NULL);

	data = g_bytes_get_data (bytes, &size);
	lrg_voxel_reader_init (&r, data, size);
	if (lrg_voxel_get_u32 (&r) != VOX_ID ('V', 'O', 'X', ' '))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, ".vox: not a MagicaVoxel file");
		return NULL;
	}
	version = lrg_voxel_get_u32 (&r);
	if (r.failed || version < 150 || version > 255)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_VERSION, ".vox: version %u is not supported",
		             version);
		return NULL;
	}
	if (lrg_voxel_get_u32 (&r) != VOX_ID ('M', 'A', 'I', 'N'))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, ".vox: no MAIN chunk");
		return NULL;
	}
	main_content = lrg_voxel_get_u32 (&r);
	main_children = lrg_voxel_get_u32 (&r);
	if (r.failed || lrg_voxel_get_bytes (&r, main_content) == NULL || main_children > r.size - r.pos)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, ".vox: truncated MAIN chunk");
		return NULL;
	}

	model = lrg_voxel_model_new ();
	memset (&vr, 0, sizeof vr);
	vr.models = g_ptr_array_new_with_free_func (g_free);
	vr.nodes = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, vox_node_free);
	vr.materials = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL,
	                                      (GDestroyNotify) g_hash_table_unref);
	vr.parents = g_array_new (FALSE, FALSE, sizeof (gint));
	vr.out = model;
	vr.error = error;

	/* --- every child chunk of MAIN, in order --- */
	end = r.pos + main_children;
	while (!vr.failed && r.pos < end)
	{
		guint32       id = lrg_voxel_get_u32 (&r);
		guint32       n = lrg_voxel_get_u32 (&r);
		guint32       m = lrg_voxel_get_u32 (&r);
		const guint8 *content;

		if (r.failed || n > end - r.pos || m > end - r.pos - n)
		{
			vox_fail (&vr, "truncated chunk");
			break;
		}
		content = lrg_voxel_get_bytes (&r, n);
		read_chunk (&vr, id, content, n, pending_size, &have_size);
		/* children of non-MAIN chunks are not used by any known chunk */
		(void) lrg_voxel_get_bytes (&r, m);
	}

	/* --- place the shapes --- */
	if (!vr.failed)
	{
		VoxXform id;

		xform_identity (&id);
		if (g_hash_table_contains (vr.nodes, GINT_TO_POINTER (0)))
			walk (&vr, 0, &id, NULL, 0);
		else
		{
			/* no scene graph: each model at the origin, its own pivot undone */
			for (i = 0; !vr.failed && i < vr.models->len; i++)
			{
				VoxModel *vm = g_ptr_array_index (vr.models, i);
				VoxNode   shape;
				ShapeModel sm;
				VoxXform  x;

				xform_identity (&x);
				x.t[0] = (gint) (vm->size[0] / 2);
				x.t[1] = (gint) (vm->size[1] / 2);
				x.t[2] = (gint) (vm->size[2] / 2);
				memset (&shape, 0, sizeof shape);
				shape.type = NODE_SHP;
				shape.models = g_array_new (FALSE, FALSE, sizeof (ShapeModel));
				sm.model = i;
				sm.frame = 0;
				g_array_append_val (shape.models, sm);
				emit_shape (&vr, &shape, NULL, &x);
				g_array_unref (shape.models);
			}
		}
	}
	if (!vr.failed)
	{
		apply_palette (&vr);
		/* parents restored once every part exists */
		for (i = 0; i < vr.parents->len; i++)
		{
			gint p = g_array_index (vr.parents, gint, i);

			if (p >= 0)
				lrg_voxel_model_set_part_parent (model, i, p);
		}
	}

	g_ptr_array_unref (vr.models);
	g_hash_table_unref (vr.nodes);
	g_hash_table_unref (vr.materials);
	g_array_unref (vr.parents);
	if (vr.failed)
		return NULL;
	return g_steal_pointer (&model);
}

/* ==========================================================================
 * Writing
 * ========================================================================== */

/* chunk_begin:
 * Writes a chunk header with placeholder sizes; returns its position. */
static guint
chunk_begin (GByteArray  *out,
             const gchar *id)
{
	guint at = out->len;

	g_byte_array_append (out, (const guint8 *) id, 4);
	lrg_voxel_put_u32 (out, 0);
	lrg_voxel_put_u32 (out, 0);
	return at;
}

/* patch_u32:
 * Overwrites a little-endian u32 at @at. */
static void
patch_u32 (GByteArray *out,
           guint       at,
           guint32     v)
{
	out->data[at] = (guint8) (v & 0xff);
	out->data[at + 1] = (guint8) ((v >> 8) & 0xff);
	out->data[at + 2] = (guint8) ((v >> 16) & 0xff);
	out->data[at + 3] = (guint8) (v >> 24);
}

/* chunk_end:
 * Fills in the content size of a chunk without children. */
static void
chunk_end (GByteArray *out,
           guint       at)
{
	patch_u32 (out, at + 4, out->len - at - 12);
}

static void
put_string (GByteArray  *out,
            const gchar *s)
{
	lrg_voxel_put_u32 (out, (guint32) strlen (s));
	g_byte_array_append (out, (const guint8 *) s, (guint) strlen (s));
}

/* put_dict:
 * Writes key/value pairs from a NULL-terminated list. */
static void
put_dict (GByteArray         *out,
          const gchar *const *kv)
{
	guint n = 0;

	while (kv[n * 2] != NULL)
		n++;
	lrg_voxel_put_u32 (out, n);
	for (n = 0; kv[n * 2] != NULL; n++)
	{
		put_string (out, kv[n * 2]);
		put_string (out, kv[n * 2 + 1]);
	}
}

GBytes *
lrg_voxel_model_to_vox (LrgVoxelModel  *self,
                        GError        **error)
{
	g_autoptr(GByteArray) out = NULL;
	LrgVoxelPalette *pal;
	guint n_parts;
	guint p;
	guint i;
	guint model_index;
	guint main_at;
	guint at;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), NULL);

	n_parts = lrg_voxel_model_get_part_count (self);
	pal = lrg_voxel_model_get_palette (self);

	/* --- check every frame fits the format first --- */
	for (p = 0; p < n_parts; p++)
	{
		guint nf = lrg_voxel_model_get_part_frame_count (self, p);
		guint f;

		for (f = 0; f < nf; f++)
		{
			LrgVoxelVolume *v = lrg_voxel_model_get_part_volume (self, p, f);
			const guint16  *ids;
			gsize           n;
			guint           sx;
			guint           sy;
			guint           sz;
			gsize           c;

			lrg_voxel_volume_get_size (v, &sx, &sy, &sz);
			if (sx > LRG_VOXEL_VOX_MAX_EDGE || sy > LRG_VOXEL_VOX_MAX_EDGE || sz > LRG_VOXEL_VOX_MAX_EDGE)
			{
				g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNSUPPORTED,
				             ".vox: part %u is larger than %u on an edge", p, LRG_VOXEL_VOX_MAX_EDGE);
				return NULL;
			}
			ids = lrg_voxel_volume_get_data (v, &n);
			for (c = 0; c < n; c++)
				if (ids[c] > 255)
				{
					g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNSUPPORTED,
					             ".vox: part %u holds voxel id %u (palette indices stop at 255)", p, ids[c]);
					return NULL;
				}
		}
	}

	out = g_byte_array_new ();
	g_byte_array_append (out, (const guint8 *) "VOX ", 4);
	lrg_voxel_put_u32 (out, 200);
	main_at = chunk_begin (out, "MAIN");

	/* --- models: SIZE + XYZI per part frame, padded to the part's largest
	 * frame so every frame shares one pivot --- */
	for (p = 0; p < n_parts; p++)
	{
		guint nf = lrg_voxel_model_get_part_frame_count (self, p);
		guint mx[3] = { 1, 1, 1 };
		guint f;

		for (f = 0; f < nf; f++)
		{
			guint s[3];

			lrg_voxel_volume_get_size (lrg_voxel_model_get_part_volume (self, p, f), &s[0], &s[1], &s[2]);
			mx[0] = MAX (mx[0], s[0]);
			mx[1] = MAX (mx[1], s[1]);
			mx[2] = MAX (mx[2], s[2]);
		}
		for (f = 0; f < nf; f++)
		{
			LrgVoxelVolume *v = lrg_voxel_model_get_part_volume (self, p, f);
			const guint16  *ids = lrg_voxel_volume_get_data (v, NULL);
			guint           sx;
			guint           sy;
			guint           sz;
			guint           x;
			guint           y;
			guint           z;
			guint           count_at;
			guint32         count = 0;

			lrg_voxel_volume_get_size (v, &sx, &sy, &sz);
			/* libregnum (x, y, z) in a (X, Y, Z) box is .vox (x, Z - 1 - z, y) */
			at = chunk_begin (out, "SIZE");
			lrg_voxel_put_u32 (out, mx[0]);
			lrg_voxel_put_u32 (out, mx[2]);
			lrg_voxel_put_u32 (out, mx[1]);
			chunk_end (out, at);
			at = chunk_begin (out, "XYZI");
			count_at = out->len;
			lrg_voxel_put_u32 (out, 0);
			for (z = 0; z < sz; z++)
				for (y = 0; y < sy; y++)
					for (x = 0; x < sx; x++)
					{
						guint16 id = ids[x + sx * (y + sy * z)];

						if (id == 0)
							continue;
						lrg_voxel_put_u8 (out, (guint8) x);
						lrg_voxel_put_u8 (out, (guint8) (mx[2] - 1 - z));
						lrg_voxel_put_u8 (out, (guint8) y);
						lrg_voxel_put_u8 (out, (guint8) id);
						count++;
					}
			patch_u32 (out, count_at, count);
			chunk_end (out, at);
		}
	}

	/* --- scene graph: nTRN 0 -> nGRP 1 -> (nTRN, nSHP) per part --- */
	at = chunk_begin (out, "nTRN");
	lrg_voxel_put_i32 (out, 0);
	{
		static const gchar *const none[] = { NULL };

		put_dict (out, none);
		lrg_voxel_put_i32 (out, 1);
		lrg_voxel_put_i32 (out, -1);
		lrg_voxel_put_i32 (out, -1);
		lrg_voxel_put_u32 (out, 1);
		put_dict (out, none);
	}
	chunk_end (out, at);
	at = chunk_begin (out, "nGRP");
	lrg_voxel_put_i32 (out, 1);
	{
		static const gchar *const none[] = { NULL };

		put_dict (out, none);
	}
	lrg_voxel_put_u32 (out, n_parts);
	for (p = 0; p < n_parts; p++)
		lrg_voxel_put_i32 (out, (gint32) (2 + p * 2));
	chunk_end (out, at);

	model_index = 0;
	for (p = 0; p < n_parts; p++)
	{
		guint nf = lrg_voxel_model_get_part_frame_count (self, p);
		guint mx[3] = { 1, 1, 1 };
		gint  off[3];
		gfloat piv[3];
		gchar t[64];
		gchar par[16];
		gchar pv[3 * G_ASCII_DTOSTR_BUF_SIZE + 2];
		gchar b1[G_ASCII_DTOSTR_BUF_SIZE];
		gchar b2[G_ASCII_DTOSTR_BUF_SIZE];
		gchar b3[G_ASCII_DTOSTR_BUF_SIZE];
		const gchar *kv[11];
		guint k = 0;
		guint f;
		static const gchar *const none[] = { NULL };

		for (f = 0; f < nf; f++)
		{
			guint s[3];

			lrg_voxel_volume_get_size (lrg_voxel_model_get_part_volume (self, p, f), &s[0], &s[1], &s[2]);
			mx[0] = MAX (mx[0], s[0]);
			mx[1] = MAX (mx[1], s[1]);
			mx[2] = MAX (mx[2], s[2]);
		}
		lrg_voxel_model_get_part_offset (self, p, off);
		lrg_voxel_model_get_part_pivot (self, p, piv);
		/* translation that puts the model's floor(size/2) pivot back where
		 * the part's cells sit (see the reader's mapping) */
		g_snprintf (t, sizeof t, "%d %d %d", off[0] + (gint) (mx[0] / 2), -off[2] - (gint) mx[2] + (gint) (mx[2] / 2),
		            off[1] + (gint) (mx[1] / 2));
		g_snprintf (par, sizeof par, "%d", lrg_voxel_model_get_part_parent (self, p));
		g_snprintf (pv, sizeof pv, "%s %s %s", g_ascii_dtostr (b1, sizeof b1, piv[0]),
		            g_ascii_dtostr (b2, sizeof b2, piv[1]), g_ascii_dtostr (b3, sizeof b3, piv[2]));

		at = chunk_begin (out, "nTRN");
		lrg_voxel_put_i32 (out, (gint32) (2 + p * 2));
		kv[k++] = "_name";
		kv[k++] = lrg_voxel_model_get_part_name (self, p);
		kv[k++] = "_lrg_parent";
		kv[k++] = par;
		kv[k++] = "_lrg_pivot";
		kv[k++] = pv;
		if (lrg_voxel_model_get_part_bone (self, p) != NULL)
		{
			kv[k++] = "_lrg_bone";
			kv[k++] = lrg_voxel_model_get_part_bone (self, p);
		}
		kv[k] = NULL;
		put_dict (out, kv);
		lrg_voxel_put_i32 (out, (gint32) (3 + p * 2));
		lrg_voxel_put_i32 (out, -1);
		lrg_voxel_put_i32 (out, 0);
		lrg_voxel_put_u32 (out, 1);
		{
			const gchar *tk[] = { "_t", t, NULL };

			put_dict (out, tk);
		}
		chunk_end (out, at);

		at = chunk_begin (out, "nSHP");
		lrg_voxel_put_i32 (out, (gint32) (3 + p * 2));
		put_dict (out, none);
		lrg_voxel_put_u32 (out, nf);
		for (f = 0; f < nf; f++)
		{
			gchar fs[16];
			const gchar *fk[] = { "_f", fs, NULL };

			g_snprintf (fs, sizeof fs, "%u", f);
			lrg_voxel_put_u32 (out, model_index++);
			put_dict (out, fk);
		}
		chunk_end (out, at);
	}

	/* --- palette and materials --- */
	at = chunk_begin (out, "RGBA");
	for (i = 1; i <= 256; i++)
	{
		guint8 c[4] = { 0, 0, 0, 0 };

		if (i < 256)
			lrg_voxel_palette_get_color (pal, i, c);
		g_byte_array_append (out, c, 4);
	}
	chunk_end (out, at);
	for (i = 1; i < 256; i++)
	{
		static const gchar *const types[] = { "_diffuse", "_metal", "_glass", "_emit" };
		LrgVoxelMaterialKind kind;
		gfloat rough;
		gfloat metal;
		gfloat emit;
		gchar  b1[G_ASCII_DTOSTR_BUF_SIZE];
		gchar  b2[G_ASCII_DTOSTR_BUF_SIZE];
		gchar  b3[G_ASCII_DTOSTR_BUF_SIZE];
		const gchar *kv[9];

		lrg_voxel_palette_get_material (pal, i, &kind, &rough, &metal, &emit);
		kv[0] = "_type";
		kv[1] = types[CLAMP ((gint) kind, 0, 3)];
		kv[2] = "_rough";
		kv[3] = g_ascii_dtostr (b1, sizeof b1, rough);
		kv[4] = "_metal";
		kv[5] = g_ascii_dtostr (b2, sizeof b2, metal);
		kv[6] = "_emit";
		kv[7] = g_ascii_dtostr (b3, sizeof b3, emit);
		kv[8] = NULL;
		at = chunk_begin (out, "MATL");
		lrg_voxel_put_i32 (out, (gint32) i);
		put_dict (out, kv);
		chunk_end (out, at);
	}

	/* MAIN has no content; its children are everything after its header */
	patch_u32 (out, main_at + 8, out->len - main_at - 12);
	return g_byte_array_free_to_bytes (g_steal_pointer (&out));
}
