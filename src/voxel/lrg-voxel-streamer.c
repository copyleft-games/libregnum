/* lrg-voxel-streamer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Chunk streaming. The world's thread decides what to load, mesh and
 * unload; a GThreadPool does the work on private copies; results come
 * back through a GAsyncQueue and are applied within a budget.
 *
 * A GThreadPool (not libdex fibers) keeps streaming independent of any
 * GLib main loop: games drive it from their own frame loop.
 *
 * Jobs:
 *   LOAD  restore from the region store, else generate (else an empty
 *         chunk); a damaged record counts as failed and is generated
 *   MESH  mesh a chunk from a snapshot world holding copies of it and
 *         its 26 neighbours (exact borders), or a downsampled copy of it
 *         alone for level of detail
 *
 * A job no longer wanted is flagged cancelled: a worker that has not
 * started it skips the work, and its result is dropped.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <string.h>

#include "lrg-voxel-streamer.h"
#include "lrg-voxel-mesher.h"
#include "lrg-voxel-volume.h"
#include "lrg-voxel-private.h"
#include "../debug/lrg-profiler.h"
#include "../lrg-log.h"

typedef enum
{
	JOB_LOAD,
	JOB_MESH
} JobKind;

typedef struct
{
	JobKind              kind;
	gint                 c[3];
	gint64               key;
	gint                 cancelled;
	GAsyncQueue         *results;

	/* load */
	LrgVoxelGenerator   *generator;
	LrgVoxelRegionStore *store;
	LrgVoxelChunk       *chunk;
	gboolean             restored;
	gboolean             failed;

	/* mesh */
	LrgVoxelWorld       *snapshot;
	LrgVoxelChunk       *lod_source;
	LrgVoxelMesher      *mesher;
	guint                lod;
	LrgVoxelMeshData    *opaque;
	LrgVoxelMeshData    *transparent;
} Job;

struct _LrgVoxelStreamer
{
	GObject                parent_instance;

	LrgVoxelWorld         *world;
	LrgVoxelGenerator     *generator;
	LrgVoxelRegionStore   *store;
	LrgVoxelRenderer      *renderer;
	LrgVoxelLighting      *lighting;

	/* a registry copy workers mesh with, rebuilt when the world's changes */
	LrgVoxelBlockRegistry *registry_source;
	guint64                registry_revision;
	LrgVoxelMesher        *mesher;

	guint                  radius;
	guint                  margin;
	gint                   min_cy;
	gint                   max_cy;
	guint                  workers;
	guint                  budget;
	guint                  lod_levels;
	guint                  lod_ring;

	GHashTable            *viewers;      /* id -> gdouble[3] */
	guint                  next_viewer;

	GThreadPool           *pool;
	GAsyncQueue           *results;
	GHashTable            *loads;        /* key -> Job (in flight) */
	GHashTable            *meshes;       /* key -> Job (in flight) */
	GHashTable            *needs_mesh;   /* key set */
	GHashTable            *lod_of;       /* key -> installed lod + 1 */
	guint                  wanted_count;

	LrgVoxelStreamerStats  stats;
};

G_DEFINE_FINAL_TYPE (LrgVoxelStreamer, lrg_voxel_streamer, G_TYPE_OBJECT)

/* ==========================================================================
 * Jobs
 * ========================================================================== */

static void
job_free (Job *job)
{
	g_clear_object (&job->generator);
	g_clear_object (&job->store);
	g_clear_object (&job->chunk);
	g_clear_object (&job->snapshot);
	g_clear_object (&job->lod_source);
	g_clear_object (&job->mesher);
	g_clear_object (&job->opaque);
	g_clear_object (&job->transparent);
	g_clear_pointer (&job->results, g_async_queue_unref);
	g_free (job);
}

static Job *
job_new (LrgVoxelStreamer *self,
         JobKind           kind,
         gint              cx,
         gint              cy,
         gint              cz)
{
	Job *job = g_new0 (Job, 1);

	job->kind = kind;
	job->c[0] = cx;
	job->c[1] = cy;
	job->c[2] = cz;
	job->key = lrg_voxel_chunk_key (cx, cy, cz);
	job->results = g_async_queue_ref (self->results);
	return job;
}

/* run_load:
 * Worker: a stored chunk, else a generated one, else an empty one. */
static void
run_load (Job *job)
{
	if (job->store != NULL)
	{
		g_autoptr(GError) error = NULL;

		if (!lrg_voxel_region_store_load_chunk (job->store, job->c[0], job->c[1], job->c[2], &job->chunk,
		                                        &error))
		{
			job->failed = TRUE;
			lrg_debug (LRG_LOG_DOMAIN_VOXEL, "chunk (%d, %d, %d) could not be restored: %s",
			           job->c[0], job->c[1], job->c[2], error->message);
		}
		else if (job->chunk != NULL)
			job->restored = TRUE;
	}
	if (job->chunk == NULL && job->generator != NULL)
		job->chunk = lrg_voxel_generator_generate (job->generator, job->c[0], job->c[1], job->c[2]);
	if (job->chunk == NULL)
		job->chunk = lrg_voxel_chunk_new ();
}

/* run_mesh:
 * Worker: the chunk's meshes, at full detail or downsampled. */
static void
run_mesh (Job *job)
{
	job->opaque = lrg_voxel_mesh_data_new ();
	job->transparent = lrg_voxel_mesh_data_new ();
	if (job->lod == 0)
	{
		lrg_voxel_mesher_mesh_chunk (job->mesher, job->snapshot, job->c[0], job->c[1], job->c[2],
		                             job->opaque, job->transparent);
		return;
	}
	{
		g_autoptr(LrgVoxelVolume) full = lrg_voxel_volume_new (LRG_VOXEL_CHUNK_SIZE, LRG_VOXEL_CHUNK_SIZE,
		                                                      LRG_VOXEL_CHUNK_SIZE);
		g_autoptr(LrgVoxelVolume) coarse = NULL;
		guint factor = 1u << job->lod;

		lrg_voxel_chunk_copy_ids (job->lod_source, lrg_voxel_volume_get_data (full, NULL));
		coarse = lrg_voxel_volume_downsample (full, factor);
		lrg_voxel_mesher_mesh_volume (job->mesher, coarse, job->opaque, job->transparent);
		lrg_voxel_mesh_data_transform (job->opaque, (gfloat) factor, 0.0f, 0.0f, 0.0f);
		lrg_voxel_mesh_data_transform (job->transparent, (gfloat) factor, 0.0f, 0.0f, 0.0f);
	}
}

static void
worker (gpointer data,
        gpointer user_data)
{
	Job *job = data;

	if (!g_atomic_int_get (&job->cancelled))
	{
		if (job->kind == JOB_LOAD)
			run_load (job);
		else
			run_mesh (job);
	}
	g_async_queue_push (job->results, job);
}

/* ==========================================================================
 * Geometry helpers
 * ========================================================================== */

/* viewer_chunk:
 * The chunk a world-space position lies in. */
static void
viewer_chunk (LrgVoxelStreamer *self,
              const gdouble    *pos,
              gint             *out)
{
	gdouble span = (gdouble) lrg_voxel_world_get_voxel_size (self->world) * LRG_VOXEL_CHUNK_SIZE;
	guint   a;

	for (a = 0; a < 3; a++)
		out[a] = (gint) floor (pos[a] / span);
}

/* chunk_distance:
 * Horizontal distance in chunks from a chunk to the nearest viewer, and
 * a priority distance that also weighs rows (G_MAXFLOAT without viewers). */
static gfloat
chunk_distance (LrgVoxelStreamer *self,
                gint              cx,
                gint              cy,
                gint              cz,
                gfloat           *out_priority)
{
	GHashTableIter iter;
	gpointer       value;
	gfloat         best = G_MAXFLOAT;
	gfloat         prio = G_MAXFLOAT;

	g_hash_table_iter_init (&iter, self->viewers);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		gint   v[3];
		gfloat dx;
		gfloat dy;
		gfloat dz;
		gfloat h;

		viewer_chunk (self, value, v);
		dx = (gfloat) (cx - v[0]);
		dy = (gfloat) (cy - v[1]);
		dz = (gfloat) (cz - v[2]);
		h = sqrtf (dx * dx + dz * dz);
		best = MIN (best, h);
		prio = MIN (prio, h + 0.5f * fabsf (dy));
	}
	if (out_priority != NULL)
		*out_priority = prio;
	return best;
}

static gboolean
row_ok (LrgVoxelStreamer *self,
        gint              cy)
{
	return cy >= self->min_cy && cy <= self->max_cy;
}

/* lod_for:
 * The level of detail a chunk should use. */
static guint
lod_for (LrgVoxelStreamer *self,
         gfloat            distance)
{
	guint lod;

	if (self->lod_levels == 0 || self->lod_ring == 0 || distance <= (gfloat) self->lod_ring)
		return 0;
	lod = (guint) floorf (distance / (gfloat) self->lod_ring);
	return MIN (lod, self->lod_levels);
}

static void
set_add (GHashTable *set,
         gint64      key)
{
	gint64 *k;

	if (g_hash_table_contains (set, &key))
		return;
	k = g_new (gint64, 1);
	*k = key;
	g_hash_table_add (set, k);
}

/* ensure_mesher:
 * A mesher over a registry snapshot, mirroring the renderer's settings. */
static void
ensure_mesher (LrgVoxelStreamer *self)
{
	LrgVoxelBlockRegistry *reg = lrg_voxel_world_get_registry (self->world);
	LrgVoxelMesher        *src;

	if (self->mesher != NULL && reg == self->registry_source &&
	    lrg_voxel_block_registry_get_revision (reg) == self->registry_revision)
	{
		/* settings may change at any time: copy them every update */
		src = (self->renderer != NULL) ? lrg_voxel_renderer_get_mesher (self->renderer) : NULL;
		if (src != NULL)
		{
			lrg_voxel_mesher_set_greedy (self->mesher, lrg_voxel_mesher_get_greedy (src));
			lrg_voxel_mesher_set_ambient_occlusion (self->mesher, lrg_voxel_mesher_get_ambient_occlusion (src));
			lrg_voxel_mesher_set_ao_strength (self->mesher, lrg_voxel_mesher_get_ao_strength (src));
			lrg_voxel_mesher_set_smooth_lighting (self->mesher, lrg_voxel_mesher_get_smooth_lighting (src));
			lrg_voxel_mesher_set_face_shading (self->mesher, lrg_voxel_mesher_get_face_shading (src));
			lrg_voxel_mesher_set_min_light (self->mesher, lrg_voxel_mesher_get_min_light (src));
		}
		return;
	}
	{
		g_autoptr(LrgVoxelBlockRegistry) copy = lrg_voxel_block_registry_copy (reg);

		g_clear_object (&self->mesher);
		self->mesher = lrg_voxel_mesher_new (copy);
	}
	self->registry_source = reg;
	self->registry_revision = lrg_voxel_block_registry_get_revision (reg);
	/* everything must be re-meshed with the new registry */
	{
		g_autoptr(GArray) coords = lrg_voxel_world_get_chunk_coords (self->world);
		guint i;

		for (i = 0; i + 2 < coords->len; i += 3)
			set_add (self->needs_mesh, lrg_voxel_chunk_key (g_array_index (coords, gint, i),
			                                                g_array_index (coords, gint, i + 1),
			                                                g_array_index (coords, gint, i + 2)));
	}
	ensure_mesher (self);
}

/* ==========================================================================
 * Update stages
 * ========================================================================== */

static guint
max_in_flight (LrgVoxelStreamer *self)
{
	return self->workers * 3 + 2;
}

/* unload_far:
 * Saves (when edited) and unloads chunks outside every viewer's reach. */
static void
unload_far (LrgVoxelStreamer *self)
{
	g_autoptr(GArray) coords = lrg_voxel_world_get_chunk_coords (self->world);
	gfloat keep = (gfloat) (self->radius + self->margin);
	guint  i;

	if (g_hash_table_size (self->viewers) == 0)
		return;
	for (i = 0; i + 2 < coords->len; i += 3)
	{
		gint   cx = g_array_index (coords, gint, i);
		gint   cy = g_array_index (coords, gint, i + 1);
		gint   cz = g_array_index (coords, gint, i + 2);
		gint64 key;

		if (row_ok (self, cy) && chunk_distance (self, cx, cy, cz, NULL) <= keep)
			continue;
		if (self->store != NULL && lrg_voxel_world_is_chunk_modified (self->world, cx, cy, cz))
		{
			g_autoptr(GError) error = NULL;

			if (lrg_voxel_region_store_save_chunk (self->store, cx, cy, cz,
			                                       lrg_voxel_world_get_chunk (self->world, cx, cy, cz), &error))
				self->stats.saved++;
			else
				lrg_warning (LRG_LOG_DOMAIN_VOXEL, "chunk (%d, %d, %d) not saved: %s", cx, cy, cz,
				             error->message);
		}
		key = lrg_voxel_chunk_key (cx, cy, cz);
		g_hash_table_remove (self->needs_mesh, &key);
		g_hash_table_remove (self->lod_of, &key);
		lrg_voxel_world_remove_chunk (self->world, cx, cy, cz);
		self->stats.unloaded++;
	}
}

/* cancel_unwanted:
 * Flags jobs whose chunk left the reach (or was unloaded). */
static void
cancel_unwanted (LrgVoxelStreamer *self)
{
	gfloat         keep = (gfloat) (self->radius + self->margin);
	GHashTableIter iter;
	gpointer       value;

	g_hash_table_iter_init (&iter, self->loads);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		Job *job = value;

		if (!row_ok (self, job->c[1]) || chunk_distance (self, job->c[0], job->c[1], job->c[2], NULL) > keep)
		{
			g_atomic_int_set (&job->cancelled, 1);
			g_hash_table_iter_remove (&iter);
		}
	}
	g_hash_table_iter_init (&iter, self->meshes);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		Job *job = value;

		if (!lrg_voxel_world_has_chunk (self->world, job->c[0], job->c[1], job->c[2]))
		{
			g_atomic_int_set (&job->cancelled, 1);
			g_hash_table_iter_remove (&iter);
		}
	}
}

typedef struct
{
	gint   c[3];
	gfloat prio;
} Want;

static gint
compare_want (gconstpointer a,
              gconstpointer b)
{
	const Want *wa = a;
	const Want *wb = b;
	guint k;

	if (wa->prio != wb->prio)
		return (wa->prio < wb->prio) ? -1 : 1;
	for (k = 3; k > 0; k--)
		if (wa->c[k - 1] != wb->c[k - 1])
			return (wa->c[k - 1] < wb->c[k - 1]) ? -1 : 1;
	return 0;
}

/* in_flight:
 * Jobs queued or running. */
static guint
in_flight (LrgVoxelStreamer *self)
{
	return g_hash_table_size (self->loads) + g_hash_table_size (self->meshes);
}

/* queue_loads:
 * Every wanted, missing chunk nearest first, up to the in-flight cap. */
static void
queue_loads (LrgVoxelStreamer *self)
{
	g_autoptr(GHashTable) seen = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	g_autoptr(GArray)     wants = g_array_new (FALSE, FALSE, sizeof (Want));
	GHashTableIter iter;
	gpointer       value;
	gint           r = (gint) self->radius;
	guint          i;

	self->wanted_count = 0;
	g_hash_table_iter_init (&iter, self->viewers);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		gint v[3];
		gint dx;
		gint dz;
		gint cy;

		viewer_chunk (self, value, v);
		for (dz = -r; dz <= r; dz++)
			for (dx = -r; dx <= r; dx++)
			{
				if (dx * dx + dz * dz > r * r)
					continue;
				for (cy = self->min_cy; cy <= self->max_cy; cy++)
				{
					gint64 key = lrg_voxel_chunk_key (v[0] + dx, cy, v[2] + dz);
					Want   w;

					if (g_hash_table_contains (seen, &key))
						continue;
					set_add (seen, key);
					self->wanted_count++;
					if (lrg_voxel_world_has_chunk (self->world, v[0] + dx, cy, v[2] + dz) ||
					    g_hash_table_contains (self->loads, &key))
						continue;
					w.c[0] = v[0] + dx;
					w.c[1] = cy;
					w.c[2] = v[2] + dz;
					chunk_distance (self, w.c[0], w.c[1], w.c[2], &w.prio);
					g_array_append_val (wants, w);
				}
			}
	}
	g_array_sort (wants, compare_want);
	for (i = 0; i < wants->len && in_flight (self) < max_in_flight (self); i++)
	{
		const Want *w = &g_array_index (wants, Want, i);
		Job        *job = job_new (self, JOB_LOAD, w->c[0], w->c[1], w->c[2]);
		gint64     *k = g_new (gint64, 1);

		if (self->generator != NULL)
			job->generator = g_object_ref (self->generator);
		if (self->store != NULL)
			job->store = g_object_ref (self->store);
		*k = job->key;
		g_hash_table_insert (self->loads, k, job);
		g_thread_pool_push (self->pool, job, NULL);
	}
}

/* neighbours_ready:
 * Whether every neighbour that will load has loaded, so a full-detail
 * mesh will not need redoing when it arrives. */
static gboolean
neighbours_ready (LrgVoxelStreamer *self,
                  const gint       *c)
{
	gfloat keep = (gfloat) self->radius;
	gint   dx;
	gint   dy;
	gint   dz;

	for (dz = -1; dz <= 1; dz++)
		for (dy = -1; dy <= 1; dy++)
			for (dx = -1; dx <= 1; dx++)
			{
				gint n[3] = { c[0] + dx, c[1] + dy, c[2] + dz };

				if (lrg_voxel_world_has_chunk (self->world, n[0], n[1], n[2]))
					continue;
				/* missing: fine only when it is never going to load */
				if (row_ok (self, n[1]) && chunk_distance (self, n[0], n[1], n[2], NULL) <= keep)
					return FALSE;
			}
	return TRUE;
}

/* make_snapshot:
 * A private world holding copies of a chunk and its 26 neighbours. */
static LrgVoxelWorld *
make_snapshot (LrgVoxelStreamer *self,
               const gint       *c)
{
	LrgVoxelWorld *snap = lrg_voxel_world_new ();
	gint dx;
	gint dy;
	gint dz;

	for (dz = -1; dz <= 1; dz++)
		for (dy = -1; dy <= 1; dy++)
			for (dx = -1; dx <= 1; dx++)
			{
				LrgVoxelChunk *src = lrg_voxel_world_get_chunk (self->world, c[0] + dx, c[1] + dy, c[2] + dz);

				if (src != NULL)
				{
					g_autoptr(LrgVoxelChunk) copy = lrg_voxel_chunk_copy (src);

					lrg_voxel_world_insert_chunk (snap, c[0] + dx, c[1] + dy, c[2] + dz, copy);
				}
			}
	return snap;
}

/* queue_meshes:
 * Changed chunks (and chunks whose level of detail changed) nearest
 * first, when their neighbours are ready, up to the in-flight cap. */
static void
queue_meshes (LrgVoxelStreamer *self)
{
	g_autoptr(GArray) coords = NULL;
	g_autoptr(GArray) wants = g_array_new (FALSE, FALSE, sizeof (Want));
	GHashTableIter    iter;
	gpointer          k;
	guint             i;

	if (self->renderer == NULL)
		return;
	ensure_mesher (self);

	/* changes the world reported */
	coords = lrg_voxel_world_take_dirty_chunks (self->world);
	for (i = 0; i + 2 < coords->len; i += 3)
		set_add (self->needs_mesh, lrg_voxel_chunk_key (g_array_index (coords, gint, i),
		                                                g_array_index (coords, gint, i + 1),
		                                                g_array_index (coords, gint, i + 2)));

	/* level-of-detail changes as viewers move */
	if (self->lod_levels > 0)
	{
		g_hash_table_iter_init (&iter, self->lod_of);
		while (g_hash_table_iter_next (&iter, &k, NULL))
		{
			gint64 key = *(gint64 *) k;
			gint   c[3];
			guint  have = GPOINTER_TO_UINT (g_hash_table_lookup (self->lod_of, &key)) - 1;

			lrg_voxel_chunk_key_unpack (key, &c[0], &c[1], &c[2]);
			if (lod_for (self, chunk_distance (self, c[0], c[1], c[2], NULL)) != have)
				set_add (self->needs_mesh, key);
		}
	}

	g_hash_table_iter_init (&iter, self->needs_mesh);
	while (g_hash_table_iter_next (&iter, &k, NULL))
	{
		Want w;

		lrg_voxel_chunk_key_unpack (*(gint64 *) k, &w.c[0], &w.c[1], &w.c[2]);
		chunk_distance (self, w.c[0], w.c[1], w.c[2], &w.prio);
		g_array_append_val (wants, w);
	}
	g_array_sort (wants, compare_want);

	for (i = 0; i < wants->len && in_flight (self) < max_in_flight (self); i++)
	{
		const Want *w = &g_array_index (wants, Want, i);
		gint64      key = lrg_voxel_chunk_key (w->c[0], w->c[1], w->c[2]);
		guint       lod;
		Job        *job;
		gint64     *hk;

		if (!lrg_voxel_world_has_chunk (self->world, w->c[0], w->c[1], w->c[2]))
		{
			g_hash_table_remove (self->needs_mesh, &key);
			continue;
		}
		if (g_hash_table_contains (self->meshes, &key))
			continue;
		lod = lod_for (self, chunk_distance (self, w->c[0], w->c[1], w->c[2], NULL));
		if (lod == 0 && !neighbours_ready (self, w->c))
			continue;

		job = job_new (self, JOB_MESH, w->c[0], w->c[1], w->c[2]);
		job->mesher = g_object_ref (self->mesher);
		job->lod = lod;
		if (lod == 0)
			job->snapshot = make_snapshot (self, w->c);
		else
			job->lod_source = lrg_voxel_chunk_copy (lrg_voxel_world_get_chunk (self->world, w->c[0], w->c[1],
			                                                                   w->c[2]));
		hk = g_new (gint64, 1);
		*hk = key;
		g_hash_table_insert (self->meshes, hk, job);
		g_hash_table_remove (self->needs_mesh, &key);
		g_thread_pool_push (self->pool, job, NULL);
	}
}

/* integrate:
 * Applies finished jobs within the budget. */
static void
integrate (LrgVoxelStreamer *self)
{
	guint n;

	for (n = 0; n < self->budget; n++)
	{
		Job *job = g_async_queue_try_pop (self->results);
		Job *current;

		if (job == NULL)
			break;
		current = g_hash_table_lookup ((job->kind == JOB_LOAD) ? self->loads : self->meshes, &job->key);
		if (g_atomic_int_get (&job->cancelled) || current != job)
		{
			self->stats.cancelled++;
			job_free (job);
			continue;
		}
		g_hash_table_remove ((job->kind == JOB_LOAD) ? self->loads : self->meshes, &job->key);

		if (job->kind == JOB_LOAD)
		{
			/* a chunk edited into existence meanwhile wins over the load */
			if (!lrg_voxel_world_has_chunk (self->world, job->c[0], job->c[1], job->c[2]))
			{
				lrg_voxel_world_insert_chunk (self->world, job->c[0], job->c[1], job->c[2], job->chunk);
				if (job->restored)
					lrg_voxel_world_set_chunk_modified (self->world, job->c[0], job->c[1], job->c[2], TRUE);
			}
			if (job->restored)
				self->stats.restored++;
			else
				self->stats.generated++;
			if (job->failed)
				self->stats.failed++;
		}
		else if (lrg_voxel_world_has_chunk (self->world, job->c[0], job->c[1], job->c[2]) &&
		         self->renderer != NULL)
		{
			gint64 *k = g_new (gint64, 1);

			lrg_voxel_renderer_set_chunk_mesh (self->renderer, job->c[0], job->c[1], job->c[2], job->opaque,
			                                   job->transparent);
			*k = job->key;
			g_hash_table_replace (self->lod_of, k, GUINT_TO_POINTER (job->lod + 1));
			self->stats.meshed++;
		}
		job_free (job);
	}
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
cancel_all (GHashTable *jobs)
{
	GHashTableIter iter;
	gpointer       value;

	g_hash_table_iter_init (&iter, jobs);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		g_atomic_int_set (&((Job *) value)->cancelled, 1);
	g_hash_table_remove_all (jobs);
}

static void
lrg_voxel_streamer_dispose (GObject *object)
{
	LrgVoxelStreamer *self = LRG_VOXEL_STREAMER (object);

	/* stop the workers: unstarted jobs see the flag and return at once */
	if (self->loads != NULL)
		cancel_all (self->loads);
	if (self->meshes != NULL)
		cancel_all (self->meshes);
	if (self->pool != NULL)
	{
		g_thread_pool_free (self->pool, FALSE, TRUE);
		self->pool = NULL;
	}
	if (self->results != NULL)
	{
		Job *job;

		while ((job = g_async_queue_try_pop (self->results)) != NULL)
			job_free (job);
	}
	g_clear_object (&self->world);
	g_clear_object (&self->generator);
	g_clear_object (&self->store);
	g_clear_object (&self->renderer);
	g_clear_object (&self->lighting);
	g_clear_object (&self->mesher);

	G_OBJECT_CLASS (lrg_voxel_streamer_parent_class)->dispose (object);
}

static void
lrg_voxel_streamer_finalize (GObject *object)
{
	LrgVoxelStreamer *self = LRG_VOXEL_STREAMER (object);

	g_clear_pointer (&self->results, g_async_queue_unref);
	g_clear_pointer (&self->loads, g_hash_table_unref);
	g_clear_pointer (&self->meshes, g_hash_table_unref);
	g_clear_pointer (&self->needs_mesh, g_hash_table_unref);
	g_clear_pointer (&self->lod_of, g_hash_table_unref);
	g_clear_pointer (&self->viewers, g_hash_table_unref);

	G_OBJECT_CLASS (lrg_voxel_streamer_parent_class)->finalize (object);
}

static void
lrg_voxel_streamer_class_init (LrgVoxelStreamerClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = lrg_voxel_streamer_dispose;
	object_class->finalize = lrg_voxel_streamer_finalize;
}

static void
lrg_voxel_streamer_init (LrgVoxelStreamer *self)
{
	self->radius = 6;
	self->margin = 2;
	self->min_cy = -2;
	self->max_cy = 3;
	self->workers = MAX (g_get_num_processors () - 1, 1u);
	self->budget = 16;
	self->viewers = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_free);
	self->next_viewer = 1;
	self->results = g_async_queue_new ();
	self->loads = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	self->meshes = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	self->needs_mesh = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	self->lod_of = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	self->pool = g_thread_pool_new (worker, NULL, (gint) self->workers, FALSE, NULL);
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgVoxelStreamer *
lrg_voxel_streamer_new (LrgVoxelWorld     *world,
                        LrgVoxelGenerator *generator)
{
	LrgVoxelStreamer *self;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), NULL);
	g_return_val_if_fail (generator == NULL || LRG_IS_VOXEL_GENERATOR (generator), NULL);

	self = g_object_new (LRG_TYPE_VOXEL_STREAMER, NULL);
	self->world = g_object_ref (world);
	if (generator != NULL)
		self->generator = g_object_ref (generator);
	return self;
}

LrgVoxelWorld *
lrg_voxel_streamer_get_world (LrgVoxelStreamer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_STREAMER (self), NULL);

	return self->world;
}

void
lrg_voxel_streamer_set_region_store (LrgVoxelStreamer    *self,
                                     LrgVoxelRegionStore *store)
{
	g_return_if_fail (LRG_IS_VOXEL_STREAMER (self));
	g_return_if_fail (store == NULL || LRG_IS_VOXEL_REGION_STORE (store));

	g_set_object (&self->store, store);
}

LrgVoxelRegionStore *
lrg_voxel_streamer_get_region_store (LrgVoxelStreamer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_STREAMER (self), NULL);

	return self->store;
}

void
lrg_voxel_streamer_set_renderer (LrgVoxelStreamer *self,
                                 LrgVoxelRenderer *renderer)
{
	g_return_if_fail (LRG_IS_VOXEL_STREAMER (self));
	g_return_if_fail (renderer == NULL || LRG_IS_VOXEL_RENDERER (renderer));

	if (!g_set_object (&self->renderer, renderer))
		return;
	if (renderer != NULL)
	{
		g_autoptr(GArray) coords = lrg_voxel_world_get_chunk_coords (self->world);
		guint i;

		lrg_voxel_renderer_set_auto_mesh (renderer, FALSE);
		for (i = 0; i + 2 < coords->len; i += 3)
			set_add (self->needs_mesh, lrg_voxel_chunk_key (g_array_index (coords, gint, i),
			                                                g_array_index (coords, gint, i + 1),
			                                                g_array_index (coords, gint, i + 2)));
	}
}

void
lrg_voxel_streamer_set_lighting (LrgVoxelStreamer *self,
                                 LrgVoxelLighting *lighting)
{
	g_return_if_fail (LRG_IS_VOXEL_STREAMER (self));
	g_return_if_fail (lighting == NULL || LRG_IS_VOXEL_LIGHTING (lighting));
	g_return_if_fail (lighting == NULL || lrg_voxel_lighting_get_world (lighting) == self->world);

	g_set_object (&self->lighting, lighting);
}

LrgVoxelLighting *
lrg_voxel_streamer_get_lighting (LrgVoxelStreamer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_STREAMER (self), NULL);

	return self->lighting;
}

LrgVoxelRenderer *
lrg_voxel_streamer_get_renderer (LrgVoxelStreamer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_STREAMER (self), NULL);

	return self->renderer;
}

void
lrg_voxel_streamer_set_load_radius (LrgVoxelStreamer *self,
                                    guint             chunks)
{
	g_return_if_fail (LRG_IS_VOXEL_STREAMER (self));

	self->radius = CLAMP (chunks, 1u, 64u);
}

guint
lrg_voxel_streamer_get_load_radius (LrgVoxelStreamer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_STREAMER (self), 0);

	return self->radius;
}

void
lrg_voxel_streamer_set_unload_margin (LrgVoxelStreamer *self,
                                      guint             chunks)
{
	g_return_if_fail (LRG_IS_VOXEL_STREAMER (self));

	self->margin = MIN (chunks, 64u);
}

guint
lrg_voxel_streamer_get_unload_margin (LrgVoxelStreamer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_STREAMER (self), 0);

	return self->margin;
}

void
lrg_voxel_streamer_set_height_range (LrgVoxelStreamer *self,
                                     gint              min_cy,
                                     gint              max_cy)
{
	g_return_if_fail (LRG_IS_VOXEL_STREAMER (self));

	self->min_cy = MIN (min_cy, max_cy);
	self->max_cy = MAX (min_cy, max_cy);
}

void
lrg_voxel_streamer_get_height_range (LrgVoxelStreamer *self,
                                     gint             *out_min_cy,
                                     gint             *out_max_cy)
{
	g_return_if_fail (LRG_IS_VOXEL_STREAMER (self));

	if (out_min_cy != NULL)
		*out_min_cy = self->min_cy;
	if (out_max_cy != NULL)
		*out_max_cy = self->max_cy;
}

void
lrg_voxel_streamer_set_worker_count (LrgVoxelStreamer *self,
                                     guint             workers)
{
	g_return_if_fail (LRG_IS_VOXEL_STREAMER (self));

	self->workers = CLAMP (workers, 1u, 64u);
	g_thread_pool_set_max_threads (self->pool, (gint) self->workers, NULL);
}

guint
lrg_voxel_streamer_get_worker_count (LrgVoxelStreamer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_STREAMER (self), 0);

	return self->workers;
}

void
lrg_voxel_streamer_set_integrate_budget (LrgVoxelStreamer *self,
                                         guint             results)
{
	g_return_if_fail (LRG_IS_VOXEL_STREAMER (self));

	self->budget = MAX (results, 1u);
}

guint
lrg_voxel_streamer_get_integrate_budget (LrgVoxelStreamer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_STREAMER (self), 0);

	return self->budget;
}

void
lrg_voxel_streamer_set_lod (LrgVoxelStreamer *self,
                            guint             levels,
                            guint             ring)
{
	g_return_if_fail (LRG_IS_VOXEL_STREAMER (self));

	self->lod_levels = MIN (levels, (guint) LRG_VOXEL_STREAMER_MAX_LOD);
	self->lod_ring = ring;
}

void
lrg_voxel_streamer_get_lod (LrgVoxelStreamer *self,
                            guint            *out_levels,
                            guint            *out_ring)
{
	g_return_if_fail (LRG_IS_VOXEL_STREAMER (self));

	if (out_levels != NULL)
		*out_levels = self->lod_levels;
	if (out_ring != NULL)
		*out_ring = self->lod_ring;
}

guint
lrg_voxel_streamer_add_viewer (LrgVoxelStreamer *self,
                               gdouble           x,
                               gdouble           y,
                               gdouble           z)
{
	gdouble *pos;
	guint    id;

	g_return_val_if_fail (LRG_IS_VOXEL_STREAMER (self), 0);

	pos = g_new (gdouble, 3);
	pos[0] = x;
	pos[1] = y;
	pos[2] = z;
	id = self->next_viewer++;
	g_hash_table_insert (self->viewers, GUINT_TO_POINTER (id), pos);
	return id;
}

void
lrg_voxel_streamer_set_viewer (LrgVoxelStreamer *self,
                               guint             viewer,
                               gdouble           x,
                               gdouble           y,
                               gdouble           z)
{
	gdouble *pos;

	g_return_if_fail (LRG_IS_VOXEL_STREAMER (self));

	pos = g_hash_table_lookup (self->viewers, GUINT_TO_POINTER (viewer));
	if (pos == NULL)
		return;
	pos[0] = x;
	pos[1] = y;
	pos[2] = z;
}

void
lrg_voxel_streamer_remove_viewer (LrgVoxelStreamer *self,
                                  guint             viewer)
{
	g_return_if_fail (LRG_IS_VOXEL_STREAMER (self));

	g_hash_table_remove (self->viewers, GUINT_TO_POINTER (viewer));
}

void
lrg_voxel_streamer_update (LrgVoxelStreamer *self)
{
	LrgProfiler *profiler;

	g_return_if_fail (LRG_IS_VOXEL_STREAMER (self));

	/* one section in the engine's profiler covers the world-thread work */
	profiler = lrg_profiler_get_default ();
	lrg_profiler_begin_section (profiler, "voxel-stream");
	unload_far (self);
	cancel_unwanted (self);
	integrate (self);
	queue_loads (self);
	/* meshes are built with settled light */
	if (self->lighting != NULL)
		lrg_voxel_lighting_update (self->lighting);
	if (self->lighting == NULL || lrg_voxel_lighting_is_idle (self->lighting))
		queue_meshes (self);
	lrg_profiler_end_section (profiler, "voxel-stream");
}

gboolean
lrg_voxel_streamer_is_idle (LrgVoxelStreamer *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_STREAMER (self), TRUE);

	if (in_flight (self) > 0 || g_async_queue_length (self->results) > 0)
		return FALSE;
	if (self->lighting != NULL && !lrg_voxel_lighting_is_idle (self->lighting))
		return FALSE;
	if (self->renderer != NULL &&
	    (g_hash_table_size (self->needs_mesh) > 0 || lrg_voxel_world_get_dirty_count (self->world) > 0))
		return FALSE;
	/* queue_loads() counts the wanted chunks; all of them must be loaded */
	{
		GHashTableIter iter;
		gpointer       value;
		gint           r = (gint) self->radius;

		g_hash_table_iter_init (&iter, self->viewers);
		while (g_hash_table_iter_next (&iter, NULL, &value))
		{
			gint v[3];
			gint dx;
			gint dz;
			gint cy;

			viewer_chunk (self, value, v);
			for (dz = -r; dz <= r; dz++)
				for (dx = -r; dx <= r; dx++)
				{
					if (dx * dx + dz * dz > r * r)
						continue;
					for (cy = self->min_cy; cy <= self->max_cy; cy++)
						if (!lrg_voxel_world_has_chunk (self->world, v[0] + dx, cy, v[2] + dz))
							return FALSE;
				}
		}
	}
	return TRUE;
}

gboolean
lrg_voxel_streamer_wait_idle (LrgVoxelStreamer *self,
                              guint             timeout_ms)
{
	gint64 start;

	g_return_val_if_fail (LRG_IS_VOXEL_STREAMER (self), FALSE);

	start = g_get_monotonic_time ();
	for (;;)
	{
		lrg_voxel_streamer_update (self);
		if (lrg_voxel_streamer_is_idle (self))
			return TRUE;
		if (timeout_ms > 0 && g_get_monotonic_time () - start > (gint64) timeout_ms * 1000)
			return FALSE;
		g_usleep (500);
	}
}

gboolean
lrg_voxel_streamer_save (LrgVoxelStreamer  *self,
                         GError           **error)
{
	g_autoptr(GArray) modified = NULL;

	g_return_val_if_fail (LRG_IS_VOXEL_STREAMER (self), FALSE);

	if (self->store == NULL)
		return TRUE;
	modified = lrg_voxel_world_get_modified_chunks (self->world);
	if (!lrg_voxel_region_store_save_world (self->store, self->world, error))
		return FALSE;
	self->stats.saved += modified->len / 3;
	return TRUE;
}

gint
lrg_voxel_streamer_get_chunk_lod (LrgVoxelStreamer *self,
                                  gint              cx,
                                  gint              cy,
                                  gint              cz)
{
	gint64   key;
	gpointer v;

	g_return_val_if_fail (LRG_IS_VOXEL_STREAMER (self), -1);

	key = lrg_voxel_chunk_key (cx, cy, cz);
	v = g_hash_table_lookup (self->lod_of, &key);
	return (v == NULL) ? -1 : (gint) GPOINTER_TO_UINT (v) - 1;
}

void
lrg_voxel_streamer_get_stats (LrgVoxelStreamer      *self,
                              LrgVoxelStreamerStats *out_stats)
{
	GHashTableIter iter;
	gpointer       value;

	g_return_if_fail (LRG_IS_VOXEL_STREAMER (self));
	g_return_if_fail (out_stats != NULL);

	*out_stats = self->stats;
	out_stats->loaded = lrg_voxel_world_get_chunk_count (self->world);
	out_stats->wanted = self->wanted_count;
	out_stats->in_flight = in_flight (self);
	out_stats->lod_chunks = 0;
	g_hash_table_iter_init (&iter, self->lod_of);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		if (GPOINTER_TO_UINT (value) > 1)
			out_stats->lod_chunks++;
}

LrgVoxelVolume *
lrg_voxel_volume_downsample (LrgVoxelVolume *volume,
                             guint           factor)
{
	LrgVoxelVolume *out;
	g_autoptr(GHashTable) counts = NULL;
	guint s[3];
	guint o[3];
	guint x;
	guint y;
	guint z;

	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (volume), NULL);

	if (factor == 0 || (factor & (factor - 1)) != 0)
		return NULL;
	lrg_voxel_volume_get_size (volume, &s[0], &s[1], &s[2]);
	o[0] = MAX ((s[0] + factor - 1) / factor, 1u);
	o[1] = MAX ((s[1] + factor - 1) / factor, 1u);
	o[2] = MAX ((s[2] + factor - 1) / factor, 1u);
	out = lrg_voxel_volume_new (o[0], o[1], o[2]);
	counts = g_hash_table_new (g_direct_hash, g_direct_equal);

	for (z = 0; z < o[2]; z++)
		for (y = 0; y < o[1]; y++)
			for (x = 0; x < o[0]; x++)
			{
				GHashTableIter iter;
				gpointer       k;
				gpointer       v;
				guint          solid = 0;
				guint          total = 0;
				guint          best_n = 0;
				guint16        best = LRG_VOXEL_AIR;
				guint          i;
				guint          j;
				guint          l;

				g_hash_table_remove_all (counts);
				for (l = 0; l < factor; l++)
					for (j = 0; j < factor; j++)
						for (i = 0; i < factor; i++)
						{
							guint16 id = lrg_voxel_volume_get (volume, (gint) (x * factor + i),
							                                   (gint) (y * factor + j), (gint) (z * factor + l));

							total++;
							if (id == LRG_VOXEL_AIR)
								continue;
							solid++;
							g_hash_table_insert (counts, GUINT_TO_POINTER ((guint) id),
							                     GUINT_TO_POINTER (GPOINTER_TO_UINT (
							                         g_hash_table_lookup (counts, GUINT_TO_POINTER ((guint) id))) + 1));
						}
				if (solid * 2 < total)
					continue;
				g_hash_table_iter_init (&iter, counts);
				while (g_hash_table_iter_next (&iter, &k, &v))
				{
					guint   n = GPOINTER_TO_UINT (v);
					guint16 id = (guint16) GPOINTER_TO_UINT (k);

					if (n > best_n || (n == best_n && id < best))
					{
						best_n = n;
						best = id;
					}
				}
				lrg_voxel_volume_set (out, (gint) x, (gint) y, (gint) z, best);
			}
	return out;
}
