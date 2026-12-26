/* lrg-groom-live.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Wet hair: strands gather round the strand in the middle of their lock, lie down, get
 * dark and shine.  And the coat on the card in patches: strands whose roots are near
 * each other lie beside each other in the buffers, eight times over so that every
 * eighth of the buffers is an even, thinner coat.
 */

#include "lrg-groom-live-private.h"
#include <raylib.h>
#include <rlgl.h>
#include "../graphics/lrg-gpu-thread-private.h"

#define TIERS (8)

/* ==========================================================================
 * Locks
 * ========================================================================== */

typedef struct
{
	const GroomCoatLayer *layer;
	GroomLocks           *locks;
	guint                 n_leads;
	const gfloat         *cells;     /* 3 each: position */
	guint                 n_cells;
	LrgMeshSurface       *skin;      /* nullable: of hair that lies far beyond its roots */
} LocksJob;

static void
locks_range (guint    first,
             guint    end,
             gpointer data)
{
	const LocksJob *job = (const LocksJob *) data;
	guint           i, k;

	for (i = first; i < end; i++)
	{
		const GroomStrand *s = &job->layer->strands[i];
		gfloat             best = G_MAXFLOAT;

		for (k = 0; k < job->n_leads; k++)
		{
			const GroomStrand *o = &job->layer->strands[k];
			const GroomV3      d = gv_sub (o->root, s->root);
			gfloat             a = gv_dot (d, d);

			/* the other side of a thin part is far away */
			if (gv_dot (o->normal, s->normal) < 0.0f)
				a *= 100.0f;
			/* and so is long hair on the other side of a parting */
			if (job->skin != NULL)
			{
				const GroomCoatLayer *l = job->layer;
				const GroomV3        *own = l->points + (gsize) i * l->n_points, *other = l->points + (gsize) k * l->n_points;
				const GroomV3         e = gv_sub (gv_sub (other[l->n_points / 2], other[0]), gv_sub (own[l->n_points / 2], own[0]));

				a += 0.5f * gv_dot (e, e);
			}
			if (a < best)
			{
				best = a;
				job->locks->lead[i] = k;
			}
		}
		best = G_MAXFLOAT;
		for (k = 0; k < job->n_cells; k++)
		{
			const GroomV3 d = gv_sub (gv_load (job->cells + k * 3), s->root);
			const gfloat  a = gv_dot (d, d);

			if (a < best)
			{
				best = a;
				job->locks->cell[i] = k;
			}
		}
		for (k = 0; job->skin != NULL && k < job->layer->n_points; k++)
		{
			const gsize   at = (gsize) i * job->layer->n_points + k;
			const GroomV3 p = job->layer->points[at];
			gfloat        q[3];
			LrgMeshPoint  below;
			GroomV3       d;
			gfloat        far;

			gv_store (q, p);
			job->locks->up[at] = s->normal;
			if (!lrg_mesh_surface_closest_point (job->skin, q, G_MAXFLOAT, &below))
				continue;
			d = gv_sub (p, gv_load (below.position));
			far = gv_len (d);
			if (gv_dot (d, gv_load (below.normal)) < 0.0f)
			{
				far = -far;
				d = gv_scale (d, -1.0f);
			}
			job->locks->up[at] = fabsf (far) > 1e-4f ? gv_unit_or (d, gv_load (below.normal)) : gv_load (below.normal);
			job->locks->high[at] = far;
		}
	}
}

GroomLocks *
_lrg_groom_locks_new (LrgGroomCoat *coat,
                      guint         layer,
                      guint         n_strands,
                      LrgCoatWater *water)
{
	const GroomCoatLayer *l = _lrg_groom_coat_peek_layer (coat, layer);
	GroomLocks           *locks = g_new0 (GroomLocks, 1);
	LrgConditionSurface  *skin = lrg_coat_water_get_surface (water);
	g_autofree gfloat    *cells = NULL;
	LocksJob              job;
	const LrgCoatTraits  *traits = lrg_coat_water_get_traits (water);
	g_autoptr(LrgMeshSurface) surface = NULL;
	gdouble               apart;
	gfloat                longest = 0.0f;
	guint                 i;

	memset (&job, 0, sizeof job);
	locks->n = MIN (n_strands, l->n_strands);
	locks->cell = g_new0 (guint, MAX (locks->n, 1));
	locks->lead = g_new0 (guint, MAX (locks->n, 1));
	job.n_cells = lrg_condition_surface_get_n_cells (skin);
	cells = g_new0 (gfloat, (gsize) job.n_cells * 3);
	for (i = 0; i < job.n_cells; i++)
		(void) lrg_condition_surface_get_cell (skin, i, cells + (gsize) i * 3, NULL);
	(void) lrg_coat_law_get_lock (lrg_coat_water_get_traits (water), NULL, NULL, &apart);
	/* the first strands are evenly spread, so they are the middles of locks.  Hair drawn
	 * with fewer strands than there are has locks of three at least */
	job.n_leads = l->kind == LRG_GROOM_KIND_FEATHERS ? 0 :
	              (guint) CLAMP (l->area / MAX (apart * apart, 1e-12), 1.0, MAX (locks->n / 3.0, 1.0));
	job.layer = l;
	job.locks = locks;
	job.cells = cells;
	/* hair longer than a few depths of the coat lies on other skin than it grows from */
	for (i = 0; l->kind == LRG_GROOM_KIND_HAIR && i < MIN (locks->n, 200u); i++)
		longest = MAX (longest, l->strands[i].length);
	if (longest > 3.0 * traits->depth && longest > 0.04f)
		surface = lrg_mesh_surface_new (_lrg_groom_coat_peek_skin (coat), NULL, NULL);
	if (surface != NULL)
	{
		locks->up = g_new0 (GroomV3, (gsize) locks->n * l->n_points);
		locks->high = g_new0 (gfloat, (gsize) locks->n * l->n_points);
	}
	job.skin = surface;
	_lrg_groom_parallel (locks->n, 64, locks_range, &job);
	for (i = 0; job.n_leads == 0 && i < locks->n; i++)
		locks->lead[i] = i;
	return locks;
}

void
_lrg_groom_locks_free (GroomLocks *locks)
{
	if (locks == NULL)
		return;
	g_free (locks->cell);
	g_free (locks->lead);
	g_free (locks->up);
	g_free (locks->high);
	g_free (locks);
}

void
_lrg_groom_wet_at (LrgCoatWater *water,
                   guint         cell,
                   GroomWet     *wet)
{
	const LrgCoatTraits *t = lrg_coat_water_get_traits (water);
	LrgCoatLook          look;

	lrg_coat_water_get_look (water, cell, &look);
	wet->clump = look.clump;
	wet->dark = look.dark;
	wet->gloss = look.gloss;
	wet->down = (gfloat) (look.flat * t->depth * (1.0 - t->wet_depth));
}

static GroomV3
line_at (const GroomV3 *line,
         guint          n,
         gfloat         t)
{
	const gfloat f = CLAMP (t, 0.0f, 1.0f) * (gfloat) (n - 1);
	const guint  at = MIN ((guint) f, n - 2);

	return gv_mix (line[at], line[at + 1], f - (gfloat) at);
}

void
_lrg_groom_wet_strand (const GroomCoatLayer *l,
                       guint                 strand,
                       const GroomLocks     *locks,
                       const GroomWet       *wet,
                       guint                 n,
                       const gfloat         *uvs,
                       gfloat               *positions,
                       gfloat               *normals,
                       gfloat               *colors)
{
	const GroomStrand *s = &l->strands[strand];
	const guint        lead = locks->lead[strand];
	const GroomV3     *own = l->points + (gsize) strand * l->n_points;
	const GroomV3     *middle = l->points + (gsize) lead * l->n_points;
	guint              i, c;

	if (!(wet->clump > 0.0f) && !(wet->dark > 0.0f) && !(wet->gloss > 0.0f) && !(wet->down > 0.0f))
		return;
	for (i = 0; i < n; i++)
	{
		const gfloat  t = uvs[i * 2];
		const GroomV3 at = line_at (own, l->n_points, t);
		/* roots stay where they grow; tips come together */
		const gfloat  pull = wet->clump * groom_smooth (0.0f, 0.75f, t);
		GroomV3       p = gv_load (positions + i * 3);
		GroomV3       nrm = gv_load (normals + i * 3);
		GroomV3       aside = gv_sub (p, at);
		GroomV3       to = at;
		gfloat        high;

		if (lead != strand)
		{
			to = gv_mix (at, line_at (middle, l->n_points, t), 0.88f * pull);
			/* a lock is round: what lies outside looks outwards */
			nrm = gv_unit_or (gv_mix (nrm, gv_unit_or (gv_sub (at, line_at (middle, l->n_points, t)), nrm), 0.5f * pull), nrm);
		}
		p = gv_mad (to, aside, 1.0f - 0.6f * pull);
		/* and lies down, never into the skin */
		if (locks->up != NULL)
		{
			const gsize   first = (gsize) strand * l->n_points;
			const gfloat  f = CLAMP (t, 0.0f, 1.0f) * (gfloat) (l->n_points - 1);
			const guint   k = MIN ((guint) f, l->n_points - 2);
			const GroomV3 up = gv_unit_or (gv_mix (locks->up[first + k], locks->up[first + k + 1], f - (gfloat) k), s->normal);

			high = locks->high[first + k] + (f - (gfloat) k) * (locks->high[first + k + 1] - locks->high[first + k]) + gv_dot (gv_sub (p, at), up);
			if (high > 0.0f)
				p = gv_mad (p, up, -MIN (wet->down * groom_smooth (0.0f, 0.4f, t), 0.8f * high));
		}
		else if ((high = gv_dot (gv_sub (p, s->root), s->normal)) > 0.0f && wet->down > 0.0f)
			p = gv_mad (p, s->normal, -MIN (wet->down * groom_smooth (0.0f, 0.4f, t), 0.8f * high));
		gv_store (positions + i * 3, p);
		gv_store (normals + i * 3, nrm);
		for (c = 0; c < 3; c++)
			colors[i * 4 + c] *= 1.0f - wet->dark;
		/* the shader for wet hair reads how smooth it is from here */
		colors[i * 4 + 3] = 1.0f - 0.4f * wet->gloss;
	}
}

/* ==========================================================================
 * On the card
 * ========================================================================== */

typedef struct
{
	GrlModel *model;
	guint     first;     /* of its strands in the order */
	guint     n;
	guint     n_vertices;
	guint     buffers[2];  /* whom its vertices follow and how much, 0 where there is none */
} Chunk;

struct _GroomLive
{
	LrgGroomCoat   *coat;
	guint           layer;
	LrgGroomDetail  detail;
	LrgCoatWater   *water;       /* nullable */
	GroomLocks     *locks;       /* nullable */
	LrgGroomMotion *motion;      /* nullable: its strands know whom they follow */
	LrgMeshData    *rest;        /* as it was built, strand after strand */
	guint           n;
	guint          *vertices;    /* n + 1, in @rest */
	gsize          *indices;
	guint          *order;       /* the strand at each place of the buffers */
	guint          *place;       /* where its vertices begin in its chunk */
	GArray         *chunks;      /* Chunk */
	guint32        *seen;        /* stamps of the water */
	guint           n_cells;
	gsize           size;
	gfloat         *work;        /* of the largest strand: 10 floats a vertex */
};

typedef struct
{
	guint tier;
	guint cell;
	guint strand;
} Key;

static gint
compare_keys (gconstpointer a,
              gconstpointer b)
{
	const Key *x = (const Key *) a, *y = (const Key *) b;

	if (x->tier != y->tier)
		return x->tier < y->tier ? -1 : 1;
	if (x->cell != y->cell)
		return x->cell < y->cell ? -1 : 1;
	return x->strand < y->strand ? -1 : x->strand > y->strand;
}

/* The vertices of one strand as they look now: 3 positions, 3 normals, 4 colours each,
 * one kind after the other in @work. */
static guint
shape_strand (GroomLive *self,
              guint      strand)
{
	const guint   v = self->vertices[strand], n = self->vertices[strand + 1] - v;
	const gfloat *uvs = lrg_mesh_data_get_uvs (self->rest, NULL);

	memcpy (self->work, lrg_mesh_data_get_positions (self->rest, NULL) + (gsize) v * 3, (gsize) n * 3 * sizeof (gfloat));
	memcpy (self->work + (gsize) n * 3, lrg_mesh_data_get_normals (self->rest, NULL) + (gsize) v * 3, (gsize) n * 3 * sizeof (gfloat));
	memcpy (self->work + (gsize) n * 6, lrg_mesh_data_get_colors (self->rest, NULL) + (gsize) v * 4, (gsize) n * 4 * sizeof (gfloat));
	if (self->locks != NULL)
	{
		GroomWet wet;

		_lrg_groom_wet_at (self->water, self->locks->cell[strand], &wet);
		_lrg_groom_wet_strand (_lrg_groom_coat_peek_layer (self->coat, self->layer), strand, self->locks, &wet, n,
		                       uvs + (gsize) v * 2, self->work, self->work + (gsize) n * 3, self->work + (gsize) n * 6);
	}
	return n;
}

/* Whom a strand follows: its own four guides, and as far as it is drawn into a lock those of
 * the hair in the middle of that, or the lock would fray where it bends. */
static void
follows_whom (GroomLive *self,
              guint      strand,
              guint8    *guides,
              gfloat    *much)
{
	guint8   who[8];
	gfloat   weight[8], sum = 0.0f;
	GroomWet wet = { 0 };
	guint    n = 4, i, k;

	lrg_groom_motion_get_guides (self->motion, strand, who, weight);
	if (self->locks != NULL && self->locks->lead[strand] != strand)
		_lrg_groom_wet_at (self->water, self->locks->cell[strand], &wet);
	if (!(wet.clump > 0.0f))
	{
		memcpy (guides, who, 4);
		memcpy (much, weight, 4 * sizeof (gfloat));
		return;
	}
	lrg_groom_motion_get_guides (self->motion, self->locks->lead[strand], who + 4, weight + 4);
	for (i = 0; i < 4; i++)
		weight[i] *= 1.0f - MIN (wet.clump, 1.0f);
	for (i = 4; i < 8; i++)
	{
		const gfloat w = weight[i] * MIN (wet.clump, 1.0f);

		for (k = 0; k < n && who[k] != who[i]; k++)
			;
		if (k == n)
		{
			who[n] = who[i];
			weight[n++] = 0.0f;
		}
		weight[k] += w;
	}
	/* the four that count most */
	for (i = 0; i < 4; i++)
	{
		guint best = i;

		for (k = i + 1; k < n; k++)
			if (weight[k] > weight[best])
				best = k;
		guides[i] = who[best];
		much[i] = weight[best];
		who[best] = who[i];
		weight[best] = weight[i];
		sum += much[i];
	}
	for (i = 0; i < 4; i++)
		much[i] /= MAX (sum, 1e-9f);
}

/* a layer texture (feathers) has coloured the mesh already: colours are of the mesh */
static LrgMeshData *
build_chunk (GroomLive *self,
             guint      first,
             guint      n)
{
	LrgMeshData         *mesh = lrg_mesh_data_new ();
	gsize                n_uvs, n_uv2, n_tangents;
	const gfloat        *uvs = lrg_mesh_data_get_uvs (self->rest, &n_uvs);
	const gfloat        *uv2 = lrg_mesh_data_get_uv2 (self->rest, &n_uv2);
	const gfloat        *tangents = lrg_mesh_data_get_tangents (self->rest, &n_tangents);
	const guint32       *indices = lrg_mesh_data_get_indices (self->rest, NULL);
	g_autofree gfloat   *zeros = NULL;
	g_autofree guint32  *moved = NULL;
	gfloat              *out[6];
	gsize                n_vertices = 0, n_indices = 0, at = 0, k, w = 0;
	guint                i;

	for (i = first; i < first + n; i++)
	{
		n_vertices += self->vertices[self->order[i] + 1] - self->vertices[self->order[i]];
		n_indices += self->indices[self->order[i] + 1] - self->indices[self->order[i]];
	}
	zeros = g_new0 (gfloat, n_vertices * 3);
	moved = g_new (guint32, MAX (n_indices, 1));
	lrg_mesh_data_add_vertices (mesh, zeros, n_vertices * 3);
	out[0] = lrg_mesh_data_edit_positions (mesh);
	out[1] = lrg_mesh_data_edit_normals (mesh);
	out[2] = lrg_mesh_data_edit_colors (mesh);
	out[3] = lrg_mesh_data_edit_uvs (mesh);
	out[4] = lrg_mesh_data_edit_uv2 (mesh);
	out[5] = lrg_mesh_data_edit_tangents (mesh);
	for (i = first; i < first + n; i++)
	{
		const guint strand = self->order[i];
		const guint v = self->vertices[strand];
		const guint m = shape_strand (self, strand);

		self->place[strand] = (guint) at;
		memcpy (out[0] + at * 3, self->work, (gsize) m * 3 * sizeof (gfloat));
		memcpy (out[1] + at * 3, self->work + (gsize) m * 3, (gsize) m * 3 * sizeof (gfloat));
		memcpy (out[2] + at * 4, self->work + (gsize) m * 6, (gsize) m * 4 * sizeof (gfloat));
		memcpy (out[3] + at * 2, uvs + (gsize) v * 2, (gsize) m * 2 * sizeof (gfloat));
		memcpy (out[4] + at * 2, uv2 + (gsize) v * 2, (gsize) m * 2 * sizeof (gfloat));
		memcpy (out[5] + at * 4, tangents + (gsize) v * 4, (gsize) m * 4 * sizeof (gfloat));
		for (k = self->indices[strand]; k < self->indices[strand + 1]; k++)
			moved[w++] = indices[k] - v + (guint32) at;
		at += m;
	}
	lrg_mesh_data_add_indices (mesh, moved, w);
	if (self->motion != NULL)
	{
		/* the card reads the guides of a vertex where a body has its bones */
		guint16 *joints = lrg_mesh_data_edit_joints (mesh);
		gfloat  *weights = lrg_mesh_data_edit_weights (mesh);

		for (i = first; i < first + n; i++)
		{
			const guint strand = self->order[i], m = self->vertices[strand + 1] - self->vertices[strand];
			guint8      guides[4];
			gfloat      much[4];
			guint       v, j;

			follows_whom (self, strand, guides, much);
			for (v = self->place[strand]; v < self->place[strand] + m; v++)
				for (j = 0; j < 4; j++)
				{
					joints[(gsize) v * 4 + j] = guides[j];
					weights[(gsize) v * 4 + j] = much[j];
				}
		}
	}
	return mesh;
}

/* The guides of the vertices, into the vertex array of the mesh where a shader looks for
 * bones.  raylib is built without skinning of its own and does not send them. */
static void
send_guides (Chunk             *chunk,
             const LrgMeshData *mesh)
{
	const Model       *model = (const Model *) grl_model_get_handle (chunk->model);
	const guint16     *joints = lrg_mesh_data_get_joints (mesh, NULL);
	const gfloat      *weights = lrg_mesh_data_get_weights (mesh, NULL);
	const gsize        n = (gsize) lrg_mesh_data_get_n_vertices (mesh) * 4;
	g_autofree guint8 *small = NULL;
	gsize              i;

	if (joints == NULL || weights == NULL || model->meshCount != 1 || model->meshes[0].vaoId == 0 || !rlEnableVertexArray (model->meshes[0].vaoId))
		return;
	small = g_new (guint8, n);
	for (i = 0; i < n; i++)
		small[i] = (guint8) joints[i];
	chunk->buffers[0] = rlLoadVertexBuffer (small, (gint) n, false);
	rlSetVertexAttribute (RL_DEFAULT_SHADER_ATTRIB_LOCATION_BONEINDICES, 4, RL_UNSIGNED_BYTE, false, 0, 0);
	rlEnableVertexAttribute (RL_DEFAULT_SHADER_ATTRIB_LOCATION_BONEINDICES);
	chunk->buffers[1] = rlLoadVertexBuffer (weights, (gint) (n * sizeof (gfloat)), false);
	rlSetVertexAttribute (RL_DEFAULT_SHADER_ATTRIB_LOCATION_BONEWEIGHTS, 4, RL_FLOAT, false, 0, 0);
	rlEnableVertexAttribute (RL_DEFAULT_SHADER_ATTRIB_LOCATION_BONEWEIGHTS);
	rlDisableVertexArray ();
}

gboolean
_lrg_groom_live_follows (GroomLive *self)
{
	return self->chunks->len > 0 && g_array_index (self->chunks, Chunk, 0).buffers[1] != 0;
}

GroomLive *
_lrg_groom_live_new (LrgGroomCoat   *coat,
                     guint           layer,
                     LrgGroomDetail  detail,
                     LrgCoatWater   *water,
                     LrgGroomMotion *motion)
{
	GroomLive      *self;
	g_autofree Key *keys = NULL;
	guint           i, first, most = 0;

	if (!IsWindowReady () || _lrg_groom_coat_peek_layer (coat, layer) == NULL)
		return NULL;
	self = g_new0 (GroomLive, 1);
	self->coat = (LrgGroomCoat *) g_object_ref (coat);
	self->layer = layer;
	self->detail = detail;
	self->motion = motion != NULL ? (LrgGroomMotion *) g_object_ref (motion) : NULL;
	self->water = water != NULL ? (LrgCoatWater *) g_object_ref (water) : NULL;
	self->chunks = g_array_new (FALSE, TRUE, sizeof (Chunk));
	self->rest = lrg_groom_coat_layer_to_mesh (coat, layer, detail);
	self->n = _lrg_groom_coat_get_units (coat, layer, detail, &self->vertices, &self->indices);
	if (lrg_mesh_data_get_n_vertices (self->rest) == 0 || self->n == 0)
	{
		_lrg_groom_live_free (self);
		return NULL;
	}
	if (water != NULL)
	{
		const guint32 *stamps = lrg_coat_water_get_stamps (water, &self->n_cells);

		self->locks = _lrg_groom_locks_new (coat, layer, self->n, water);
		self->seen = (guint32 *) g_memdup2 (stamps, (gsize) self->n_cells * sizeof (guint32));
	}
	keys = g_new (Key, self->n);
	for (i = 0; i < self->n; i++)
	{
		keys[i].tier = (guint) ((guint64) i * TIERS / self->n);
		/* without water: by place, in cubes along a curve that is none; good enough */
		keys[i].cell = self->locks != NULL ? self->locks->cell[i] : _lrg_groom_coat_peek_layer (coat, layer)->strands[i].triangle;
		keys[i].strand = i;
		most = MAX (most, self->vertices[i + 1] - self->vertices[i]);
	}
	qsort (keys, self->n, sizeof (Key), compare_keys);
	self->order = g_new (guint, self->n);
	self->place = g_new0 (guint, self->n);
	self->work = g_new (gfloat, (gsize) most * 10);
	for (i = 0; i < self->n; i++)
		self->order[i] = keys[i].strand;
	/* a chunk ends where the next strand would not fit */
	for (first = 0; first < self->n && most <= LRG_MESH_DATA_MAX_CHUNK_VERTICES;)
	{
		g_autoptr(LrgMeshData) mesh = NULL;
		g_autoptr(GError)      error = NULL;
		Chunk                  chunk = { 0 };
		guint                  n = 0;

		for (i = first; i < self->n; i++)
		{
			const guint m = self->vertices[self->order[i] + 1] - self->vertices[self->order[i]];

			if (n + m > LRG_MESH_DATA_MAX_CHUNK_VERTICES)
				break;
			n += m;
		}
		chunk.first = first;
		chunk.n = i - first;
		chunk.n_vertices = n;
		mesh = build_chunk (self, first, chunk.n);
		chunk.model = lrg_mesh_data_to_model (mesh, &error);
		if (chunk.model == NULL)
		{
			g_warning ("LrgGroomComponent: %s", error->message);
			break;
		}
		if (self->motion != NULL)
			send_guides (&chunk, mesh);
		self->size += (gsize) n * (chunk.buffers[1] != 0 ? 48 : 28);
		g_array_append_val (self->chunks, chunk);
		first = i;
	}
	return self;
}

void
_lrg_groom_live_free (GroomLive *self)
{
	guint i;

	if (self == NULL)
		return;
	for (i = 0; i < self->chunks->len; i++)
	{
		Chunk *chunk = &g_array_index (self->chunks, Chunk, i);

		if (IsWindowReady ())
		{
			rlUnloadVertexBuffer (chunk->buffers[0]);
			rlUnloadVertexBuffer (chunk->buffers[1]);
		}
		g_clear_object (&chunk->model);
	}
	g_array_unref (self->chunks);
	_lrg_groom_locks_free (self->locks);
	g_clear_object (&self->coat);
	g_clear_object (&self->water);
	g_clear_object (&self->motion);
	lrg_mesh_data_free (self->rest);
	g_free (self->vertices);
	g_free (self->indices);
	g_free (self->order);
	g_free (self->place);
	g_free (self->seen);
	g_free (self->work);
	g_free (self);
}

static guint8
to_byte (gfloat value)
{
	return value > 0.0f ? (guint8) (MIN (value, 1.0f) * 255.0f + 0.5f) : 0;
}

/* Sends the strands for which @changed says so, neighbours in one go. */
static gsize
send_changed (GroomLive    *self,
              const guint8 *changed)
{
	g_autoptr(GArray) whom = g_array_new (FALSE, FALSE, 4), much = g_array_new (FALSE, FALSE, 4 * sizeof (gfloat));
	gsize             bytes = 0;
	guint             c, i, k, j;

	for (c = 0; c < self->chunks->len; c++)
	{
		const Chunk *chunk = &g_array_index (self->chunks, Chunk, c);
		Mesh        *mesh = &((Model *) grl_model_get_handle (chunk->model))->meshes[0];

		for (i = chunk->first; i < chunk->first + chunk->n;)
		{
			guint from, to;

			if (!changed[self->order[i]])
			{
				i++;
				continue;
			}
			from = to = self->place[self->order[i]];
			g_array_set_size (whom, 0);
			g_array_set_size (much, 0);
			for (; i < chunk->first + chunk->n && changed[self->order[i]]; i++)
			{
				const guint   n = shape_strand (self, self->order[i]);
				const gfloat *colors = self->work + (gsize) n * 6;

				memcpy (mesh->vertices + (gsize) to * 3, self->work, (gsize) n * 3 * sizeof (gfloat));
				memcpy (mesh->normals + (gsize) to * 3, self->work + (gsize) n * 3, (gsize) n * 3 * sizeof (gfloat));
				for (k = 0; k < n; k++)
				{
					gfloat display[4];

					lrg_mesh_data_color_to_srgb (colors + (gsize) k * 4, display);
					for (j = 0; j < 4; j++)
						mesh->colors[((gsize) to + k) * 4 + j] = to_byte (display[j]);
				}
				if (chunk->buffers[1] != 0 && self->locks != NULL)
				{
					guint8 guides[4];
					gfloat weights[4];

					follows_whom (self, self->order[i], guides, weights);
					for (k = 0; k < n; k++)
					{
						g_array_append_vals (whom, guides, 1);
						g_array_append_vals (much, weights, 1);
					}
				}
				to += n;
			}
			if (whom->len > 0)
			{
				rlUpdateVertexBuffer (chunk->buffers[0], whom->data, (gint) whom->len * 4, (gint) from * 4);
				rlUpdateVertexBuffer (chunk->buffers[1], much->data, (gint) (much->len * 4 * sizeof (gfloat)), (gint) (from * 4 * sizeof (gfloat)));
				bytes += (gsize) whom->len * 20;
			}
			/* raylib's places: 0 positions, 2 normals, 3 colours */
			UpdateMeshBuffer (*mesh, 0, mesh->vertices + (gsize) from * 3, (gint) ((to - from) * 3 * sizeof (gfloat)), (gint) (from * 3 * sizeof (gfloat)));
			UpdateMeshBuffer (*mesh, 2, mesh->normals + (gsize) from * 3, (gint) ((to - from) * 3 * sizeof (gfloat)), (gint) (from * 3 * sizeof (gfloat)));
			UpdateMeshBuffer (*mesh, 3, mesh->colors + (gsize) from * 4, (gint) ((to - from) * 4), (gint) (from * 4));
			bytes += (gsize) (to - from) * 28;
		}
	}
	return bytes;
}

gsize
_lrg_groom_live_update (GroomLive *self)
{
	g_autofree guint8 *cells = NULL;
	g_autofree guint8 *strands = NULL;
	const guint32     *stamps;
	gboolean           any = FALSE;
	guint              n, i;

	if (self->water == NULL)
		return 0;
	stamps = lrg_coat_water_get_stamps (self->water, &n);
	if (memcmp (stamps, self->seen, (gsize) n * sizeof (guint32)) == 0)
		return 0;
	cells = g_new0 (guint8, n);
	for (i = 0; i < n; i++)
		if (stamps[i] != self->seen[i])
		{
			cells[i] = 1;
			self->seen[i] = stamps[i];
			any = TRUE;
		}
	if (!any)
		return 0;
	strands = g_new (guint8, self->n);
	for (i = 0; i < self->n; i++)
		strands[i] = cells[self->locks->cell[i]];
	return send_changed (self, strands);
}

gboolean
_lrg_groom_live_set_coat (GroomLive    *self,
                          LrgGroomCoat *coat,
                          const gfloat *center,
                          gfloat        radius,
                          gsize        *out_bytes)
{
	const GroomCoatLayer  *l = _lrg_groom_coat_peek_layer (coat, self->layer);
	g_autofree guint      *vertices = NULL;
	g_autofree gsize      *indices = NULL;
	g_autofree guint8     *strands = NULL;
	g_autoptr(LrgMeshData) mesh = NULL;
	guint                  n, i;

	*out_bytes = 0;
	if (l == NULL)
		return FALSE;
	n = _lrg_groom_coat_get_units (coat, self->layer, self->detail, &vertices, &indices);
	if (n != self->n || memcmp (vertices, self->vertices, ((gsize) n + 1) * sizeof (guint)) != 0)
		return FALSE;
	mesh = lrg_groom_coat_layer_to_mesh (coat, self->layer, self->detail);
	strands = g_new0 (guint8, n);
	for (i = 0; i < n; i++)
	{
		const GroomV3 d = gv_sub (l->strands[i].root, gv_load (center));

		strands[i] = gv_dot (d, d) <= radius * radius;
	}
	lrg_mesh_data_free (self->rest);
	self->rest = (LrgMeshData *) g_steal_pointer (&mesh);
	g_set_object (&self->coat, coat);
	*out_bytes = send_changed (self, strands);
	return TRUE;
}

guint
_lrg_groom_live_get_n (GroomLive *self)
{
	return self->chunks->len;
}

GrlModel *
_lrg_groom_live_get (GroomLive *self,
                     guint      i)
{
	return g_array_index (self->chunks, Chunk, i).model;
}

gsize
_lrg_groom_live_get_size (GroomLive *self)
{
	return self->size;
}
