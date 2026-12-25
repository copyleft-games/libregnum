/* lrg-level-prepare.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Each thing a level names becomes one job, however often it is named.  A
 * job makes it with the same function the entity will use, which finds it in
 * the asset cache then.  Nothing here touches the window or the world.
 */

#include "config.h"

#include <time.h>

#include "lrg-level-prepare-private.h"
#include "lrg-level.h"
#include "lrg-component-desc.h"
#include "lrg-node.h"
#include "lrg-node-visual.h"
#include "../core/lrg-asset-cache-private.h"
#include "../core/lrg-cpu-affinity.h"
#include "../core/lrg-cpu-affinity-private.h"
#include "../groom/lrg-groom-private.h"
#include "../landscape/lrg-landscape-private.h"
#include "../person/lrg-person-private.h"
#include "../lighting/lrg-backdrop-private.h"
#include "../lighting/lrg-environment.h"
#include "../lrg-log.h"
#include "../modelling/lrg-mesh-recipe.h"

/* what takes longest starts first */
typedef enum
{
	JOB_SKY,
	JOB_PERSON,
	JOB_LANDSCAPE,
	JOB_GROOM,
	JOB_TEXTURE,
	JOB_MESH
} JobKind;

typedef struct
{
	JobKind  kind;
	gchar   *path;
	gchar   *skin;     /* the mesh a groom grows on; the part of a landscape or a person */
} Job;

struct _LrgLevelPrepare
{
	LrgAssetManager     *manager;  /* these three only while the jobs are found */
	const gchar         *base_dir;
	LrgLevelResolveFunc  resolve;
	GThreadPool         *pool;     /* NULL when there is nothing to do */
	gint64               start;
	GHashTable          *known;    /* of what is in @jobs */
	GPtrArray           *jobs;
	GMutex               lock;
	GCond                changed;
	guint                done;
	gboolean             cancelled;
	gboolean             orphan;   /* nobody waits: the last job frees it */
	const Job           *current;  /* started last */
};

typedef struct _LrgLevelPrepare Prepare;

static void
job_free (gpointer data)
{
	Job *job = (Job *) data;

	g_free (job->path);
	g_free (job->skin);
	g_free (job);
}

/* Takes @path and @skin; NULL paths are files that are not there. */
static void
add_job (Prepare *p,
         JobKind  kind,
         gchar   *path,
         gchar   *skin)
{
	gchar *name;
	Job   *job;

	if (path == NULL)
	{
		g_free (skin);
		return;
	}
	name = g_strdup_printf ("%d %s\n%s", (gint) kind, path, skin != NULL ? skin : "");
	job = g_new0 (Job, 1);
	job->kind = kind;
	job->path = path;
	job->skin = skin;
	if (g_hash_table_add (p->known, name))
		g_ptr_array_add (p->jobs, job);
	else
		job_free (job);
}

/* Takes @path. */
static void
add_landscape (Prepare *p,
               gchar   *path)
{
	g_autoptr(LrgLandscape) land = path != NULL ? lrg_landscape_new_from_file (path, NULL) : NULL;
	guint                   n = land != NULL ? _lrg_landscape_get_n_parts (land) : 0;
	guint                   i;

	for (i = 0; i < n; i++)
		add_job (p, JOB_LANDSCAPE, g_strdup (path), g_strdup_printf ("%u", i));
	g_free (path);
}

/* Takes @path. */
static void
add_person (Prepare *p,
            gchar   *path)
{
	g_autoptr(LrgPerson) person = path != NULL ? lrg_person_new_from_file (path, NULL) : NULL;
	guint                n = person != NULL ? _lrg_person_get_n_jobs (person) : 0;
	guint                i;

	/* without a cache nothing would be left of the work */
	for (i = 0; lrg_asset_cache_get_enabled (lrg_asset_cache_get_default ()) && i < n; i++)
		add_job (p, JOB_PERSON, g_strdup (path), g_strdup_printf ("%u", i));
	g_free (path);
}

static void
add_node (Prepare *p,
          LrgNode *node)
{
	LrgNodeVisual *visual = lrg_node_get_visual (node);
	GPtrArray     *list = lrg_node_get_components (node);
	const gchar   *asset = visual != NULL ? lrg_node_visual_get_asset (visual) : NULL;
	const gchar   *material = visual != NULL ? lrg_node_visual_get_material_ref (visual) : NULL;
	guint          i;

	if (material != NULL && g_str_has_suffix (material, ".texture.yaml"))
		add_job (p, JOB_TEXTURE, p->resolve (p->manager, p->base_dir, material), NULL);
	if (asset == NULL || lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_MESH_ASSET ||
	    !lrg_mesh_recipe_is_mesh_file (asset))
		asset = NULL;
	if (asset != NULL)
		add_job (p, JOB_MESH, p->resolve (p->manager, p->base_dir, asset), NULL);
	for (i = 0; list != NULL && i < list->len; i++)
	{
		LrgComponentDesc *desc = (LrgComponentDesc *) g_ptr_array_index (list, i);
		const GValue     *land = lrg_component_desc_get_value (desc, "landscape-path");
		const GValue     *person = lrg_component_desc_get_value (desc, "person-path");

		if (g_strcmp0 (lrg_component_desc_get_type_name (desc), "landscape3d") == 0 && land != NULL &&
		    G_VALUE_HOLDS_STRING (land))
			add_landscape (p, p->resolve (p->manager, p->base_dir, g_value_get_string (land)));
		else if (g_strcmp0 (lrg_component_desc_get_type_name (desc), "person3d") == 0 && person != NULL &&
		         G_VALUE_HOLDS_STRING (person))
			add_person (p, p->resolve (p->manager, p->base_dir, g_value_get_string (person)));
	}
	for (i = 0; asset != NULL && list != NULL && i < list->len; i++)
	{
		LrgComponentDesc *desc = (LrgComponentDesc *) g_ptr_array_index (list, i);
		const GValue     *groom = lrg_component_desc_get_value (desc, "groom-path");

		if (g_strcmp0 (lrg_component_desc_get_type_name (desc), "groom3d") == 0 && groom != NULL &&
		    G_VALUE_HOLDS_STRING (groom))
			add_job (p, JOB_GROOM, p->resolve (p->manager, p->base_dir, g_value_get_string (groom)),
			         p->resolve (p->manager, p->base_dir, asset));
	}
	list = lrg_node_get_children (node);
	for (i = 0; list != NULL && i < list->len; i++)
		add_node (p, (LrgNode *) g_ptr_array_index (list, i));
}

/* The coat, and the two details it is drawn in. */
static void
make_groom (const Job *job)
{
	static const LrgGroomDetail details[2] = { LRG_GROOM_DETAIL_CARD, LRG_GROOM_DETAIL_SIMPLE };
	g_autoptr(LrgMeshData)      skin = job->skin != NULL ? lrg_mesh_recipe_load_mesh (job->skin, NULL) : NULL;
	g_autoptr(LrgGroomCoat)     coat = skin != NULL ? _lrg_groom_grow_file (job->path, skin, NULL) : NULL;
	guint                       i;
	guint                       d;

	for (i = 0; coat != NULL && i < lrg_groom_coat_get_n_layers (coat); i++)
		for (d = 0; d < G_N_ELEMENTS (details); d++)
		{
			g_autoptr(LrgMeshData) mesh = NULL;
			g_autoptr(GrlImage)    cards = NULL;

			mesh = _lrg_groom_coat_prepare_layer (coat, i, details[d], &cards);
		}
}

static void
prepare_free (Prepare *p)
{
	g_ptr_array_unref (p->jobs);
	g_hash_table_unref (p->known);
	g_cond_clear (&p->changed);
	g_mutex_clear (&p->lock);
	g_free (p);
}

/* A job is over, or need not be done any more. */
static void
count_done (Prepare *p)
{
	gboolean last;

	g_mutex_lock (&p->lock);
	p->done++;
	last = p->orphan && p->done == p->jobs->len;
	g_cond_signal (&p->changed);
	g_mutex_unlock (&p->lock);
	if (last)
		prepare_free (p);
}

static void
run_job (gpointer data,
         gpointer user_data)
{
	const Job *job = (const Job *) data;
	Prepare   *p = (Prepare *) user_data;
	gint64     start = g_get_monotonic_time ();
	gboolean   cancelled;

	/* threads of the pool may come from a thread that was pinned */
	(void) _lrg_cpu_affinity_widen ();
	g_mutex_lock (&p->lock);
	cancelled = p->cancelled;
	if (!cancelled)
		p->current = job;
	g_mutex_unlock (&p->lock);
	if (cancelled)
	{
		count_done (p);
		return;
	}
	switch (job->kind)
	{
	case JOB_SKY:
	{
		g_autoptr(LrgHdrImage) image = _lrg_backdrop_load_image (job->path, NULL);

		break;
	}
	case JOB_LANDSCAPE:
		_lrg_landscape_prepare (job->path, (guint) g_ascii_strtoull (job->skin, NULL, 10));
		break;
	case JOB_PERSON:
		_lrg_person_prepare (job->path, (guint) g_ascii_strtoull (job->skin, NULL, 10));
		break;
	case JOB_GROOM:
		make_groom (job);
		break;
	case JOB_TEXTURE:
		g_free (_lrg_bake_texture_material (job->path, NULL));
		break;
	case JOB_MESH:
	{
		g_autoptr(LrgMeshData) mesh = lrg_mesh_recipe_load_mesh (job->path, NULL);

		break;
	}
	default:
		break;
	}
	lrg_debug (LRG_LOG_DOMAIN_CORE, "prepared %s %s in %.2f s", job->path, job->skin != NULL ? job->skin : "",
	           (gdouble) (g_get_monotonic_time () - start) / 1e6);
	count_done (p);
}

static gint
compare_jobs (gconstpointer a,
              gconstpointer b)
{
	const Job *x = *(const Job *const *) a;
	const Job *y = *(const Job *const *) b;

	return (gint) x->kind - (gint) y->kind;
}

/* Finds what is to be made, on the thread of the level and the asset manager. */
static Prepare *
prepare_new (LrgLevel            *level,
             LrgAssetManager     *manager,
             const gchar         *base_dir,
             LrgLevelResolveFunc  resolve)
{
	LrgEnvironment *look = lrg_level_get_environment (level);
	Prepare        *p = g_new0 (Prepare, 1);

	p->start = g_get_monotonic_time ();
	p->manager = manager;
	p->base_dir = base_dir;
	p->resolve = resolve;
	p->known = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	p->jobs = g_ptr_array_new_with_free_func (job_free);
	g_mutex_init (&p->lock);
	g_cond_init (&p->changed);

	if (look != NULL && lrg_environment_get_sky_source (look) == LRG_ENVIRONMENT_SKY_EQUIRECT &&
	    lrg_environment_get_sky_path (look) != NULL && lrg_environment_get_equirect (look) == NULL &&
	    g_str_has_suffix (lrg_environment_get_sky_path (look), ".backdrop.yaml"))
		add_job (p, JOB_SKY, resolve (manager, base_dir, lrg_environment_get_sky_path (look)), NULL);
	add_node (p, lrg_level_get_root (level));
	g_ptr_array_sort (p->jobs, compare_jobs);
	p->manager = NULL;
	p->base_dir = NULL;
	return p;
}

static void
prepare_run (Prepare *p,
             guint    n_threads)
{
	guint i;

	p->pool = p->jobs->len > 0 ? g_thread_pool_new (run_job, p, (gint) n_threads, FALSE, NULL) : NULL;
	for (i = 0; p->pool != NULL && i < p->jobs->len; i++)
		(void) g_thread_pool_push (p->pool, g_ptr_array_index (p->jobs, i), NULL);
}

LrgLevelPrepare *
_lrg_level_prepare_start (LrgLevel            *level,
                          LrgAssetManager     *manager,
                          const gchar         *base_dir,
                          LrgLevelResolveFunc  resolve)
{
	Prepare    *p = prepare_new (level, manager, base_dir, resolve);
	const guint n = g_get_num_processors ();

	/* leaves room for who goes on meanwhile */
	prepare_run (p, n > 3 ? n - 2u : 1u);
	return p;
}

gboolean
_lrg_level_prepare_is_done (LrgLevelPrepare *self)
{
	gboolean done;

	g_mutex_lock (&self->lock);
	done = self->done >= self->jobs->len;
	g_mutex_unlock (&self->lock);
	return done;
}

void
_lrg_level_prepare_end (LrgLevelPrepare *self,
                        gboolean         wait)
{
	GThreadPool *pool = self->pool;
	gboolean     done;

	if (wait && pool != NULL)
	{
		g_thread_pool_free (pool, FALSE, TRUE);
		prepare_free (self);
		return;
	}
	/* one job may take ten seconds: they are left to themselves */
	g_mutex_lock (&self->lock);
	self->cancelled = TRUE;
	done = self->done >= self->jobs->len;
	self->orphan = !done;
	g_mutex_unlock (&self->lock);
	if (pool != NULL)
		g_thread_pool_free (pool, FALSE, FALSE);
	if (done)
		prepare_free (self);
}

gboolean
_lrg_level_prepare (LrgLevel             *level,
                    LrgAssetManager      *manager,
                    const gchar          *base_dir,
                    LrgLevelResolveFunc   resolve,
                    LrgLevelProgressFunc  func,
                    gpointer              user_data)
{
	Prepare  *p = prepare_new (level, manager, base_dir, resolve);
	gboolean  land = FALSE;
	gboolean  pinned;
	gboolean  done;
	guint     step = 0;
	guint     i;

	/* the engine keeps the main thread on a few fast cores; this wants all */
	pinned = _lrg_cpu_affinity_widen ();
	for (i = 0; i < p->jobs->len; i++)
		land = land || ((const Job *) g_ptr_array_index (p->jobs, i))->kind == JOB_LANDSCAPE;
	prepare_run (p, g_get_num_processors ());
	g_mutex_lock (&p->lock);
	while (p->pool != NULL && p->done < p->jobs->len)
	{
		g_autofree gchar *name = NULL;
		gfloat            share = (gfloat) p->done / (gfloat) p->jobs->len;
		gboolean          go_on;

		/* a first start: the driver has not seen the programs either */
		if (land && !p->cancelled && g_get_monotonic_time () - p->start > 400 * G_TIME_SPAN_MILLISECOND)
		{
			g_mutex_unlock (&p->lock);
			land = _lrg_landscape_warm_programs (step++);
			g_mutex_lock (&p->lock);
			if (p->done >= p->jobs->len)
				break;
		}
		if (func == NULL || p->cancelled)
		{
			g_cond_wait (&p->changed, &p->lock);
			continue;
		}
		name = p->current != NULL ? g_path_get_basename (p->current->path) : NULL;
		g_mutex_unlock (&p->lock);
		go_on = func (share, name, user_data);
		g_mutex_lock (&p->lock);
		p->cancelled = !go_on;
		if (go_on && p->done < p->jobs->len)
			(void) g_cond_wait_until (&p->changed, &p->lock, g_get_monotonic_time () + 33 * G_TIME_SPAN_MILLISECOND);
	}
	g_mutex_unlock (&p->lock);
	if (p->pool != NULL)
		g_thread_pool_free (p->pool, FALSE, TRUE);
	if (pinned)
		(void) lrg_cpu_affinity_pin_to_performance_cores (NULL);
	lrg_debug (LRG_LOG_DOMAIN_CORE, "prepared %u things in %.2f s, processor time so far %.1f s", p->jobs->len,
	           (gdouble) (g_get_monotonic_time () - p->start) / 1e6, (gdouble) clock () / CLOCKS_PER_SEC);
	if (func != NULL && !p->cancelled)
		p->cancelled = !func (1.0f, NULL, user_data);
	done = !p->cancelled;
	prepare_free (p);
	return done;
}
