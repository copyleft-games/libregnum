/* lrg-nav-rebaker.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgNavRebaker: debounced nav mesh rebakes on a worker thread.
 *
 * The main thread owns the input. Starting a bake builds a brand new
 * LrgNavPolyMesh there (agent properties copied, every input staged in a
 * fixed order: static triangles as added, then dynamic solids by key), so
 * the worker only ever touches an object nobody else can see; it bakes
 * and raises a flag. update () joins the thread and swaps the mesh in.
 */

#include "config.h"

#include <string.h>

#include "lrg-nav-rebaker.h"

typedef struct
{
	gfloat  *vertices;
	guint    n_floats;
	gint     kind;          /* 0 walkable, 1 not walkable, 2 solid */
} Input;

typedef struct
{
	LrgNavPolyMesh *mesh;
	GError         *error;
	gint            done;   /* atomic */
} Job;

struct _LrgNavRebaker
{
	GObject         parent_instance;

	LrgNavPolyMesh *settings;
	GArray         *statics;      /* Input */
	GHashTable     *solids;       /* guint64* -> Input* */
	LrgNavPolyMesh *current;
	GThread        *thread;
	Job            *job;
	gboolean        changed;      /* input differs from the mesh in use */
	gboolean        changed_in_job; /* changed again since the running job started */
	gboolean        failed;       /* the last bake failed: wait for a change */
	gdouble         quiet;        /* seconds since the last change */
	gdouble         debounce;
	guint           bakes;
};

enum
{
	PROP_0,
	PROP_DEBOUNCE,
	N_PROPS
};

enum
{
	SIGNAL_REBAKED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (LrgNavRebaker, lrg_nav_rebaker, G_TYPE_OBJECT)

static void
input_clear (gpointer data)
{
	g_free (((Input *) data)->vertices);
}

static void
input_free (gpointer data)
{
	input_clear (data);
	g_free (data);
}

static void
job_free (Job *job)
{
	g_clear_object (&job->mesh);
	g_clear_error (&job->error);
	g_free (job);
}

/* join:
 * Waits for the worker (when one runs); the job stays for update (). */
static void
join (LrgNavRebaker *self)
{
	if (self->thread != NULL)
	{
		g_thread_join (self->thread);
		self->thread = NULL;
	}
}

static void
lrg_nav_rebaker_finalize (GObject *object)
{
	LrgNavRebaker *self = LRG_NAV_REBAKER (object);

	join (self);
	g_clear_pointer (&self->job, job_free);
	g_clear_object (&self->settings);
	g_clear_object (&self->current);
	g_clear_pointer (&self->statics, g_array_unref);
	g_clear_pointer (&self->solids, g_hash_table_unref);
	G_OBJECT_CLASS (lrg_nav_rebaker_parent_class)->finalize (object);
}

static void
lrg_nav_rebaker_get_property (GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	LrgNavRebaker *self = LRG_NAV_REBAKER (object);

	switch (prop_id)
	{
	case PROP_DEBOUNCE:
		g_value_set_double (value, self->debounce);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_nav_rebaker_set_property (GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	LrgNavRebaker *self = LRG_NAV_REBAKER (object);

	switch (prop_id)
	{
	case PROP_DEBOUNCE:
		self->debounce = g_value_get_double (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_nav_rebaker_class_init (LrgNavRebakerClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_nav_rebaker_finalize;
	object_class->get_property = lrg_nav_rebaker_get_property;
	object_class->set_property = lrg_nav_rebaker_set_property;

	/**
	 * LrgNavRebaker:debounce:
	 *
	 * Seconds the input must stay unchanged before a bake starts (a
	 * collapse changes it many times in a row).
	 *
	 * Since: 0.16
	 */
	properties[PROP_DEBOUNCE] =
		g_param_spec_double ("debounce", NULL, NULL, 0.0, 3600.0, 0.5,
		                     G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgNavRebaker::rebaked:
	 * @self: the rebaker
	 * @mesh: the new mesh in use
	 *
	 * A freshly baked mesh was swapped in (agents re-path on it).
	 *
	 * Since: 0.16
	 */
	signals[SIGNAL_REBAKED] =
		g_signal_new ("rebaked", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 1, LRG_TYPE_NAV_POLY_MESH);
}

static void
lrg_nav_rebaker_init (LrgNavRebaker *self)
{
	self->statics = g_array_new (FALSE, FALSE, sizeof (Input));
	g_array_set_clear_func (self->statics, input_clear);
	self->solids = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, input_free);
	self->debounce = 0.5;
}

LrgNavRebaker *
lrg_nav_rebaker_new (void)
{
	return g_object_new (LRG_TYPE_NAV_REBAKER, NULL);
}

/* touched:
 * The input changed: restart the quiet time. */
static void
touched (LrgNavRebaker *self)
{
	self->changed = TRUE;
	self->failed = FALSE;
	self->quiet = 0.0;
	if (self->thread != NULL || self->job != NULL)
		self->changed_in_job = TRUE;
}

void
lrg_nav_rebaker_set_agent (LrgNavRebaker  *self,
                           LrgNavPolyMesh *settings)
{
	g_return_if_fail (LRG_IS_NAV_REBAKER (self));
	g_return_if_fail (LRG_IS_NAV_POLY_MESH (settings));

	g_set_object (&self->settings, settings);
	touched (self);
}

void
lrg_nav_rebaker_add_triangles (LrgNavRebaker *self,
                               const gfloat  *vertices,
                               guint          n_floats,
                               gboolean       walkable)
{
	Input in;

	g_return_if_fail (LRG_IS_NAV_REBAKER (self));
	g_return_if_fail (vertices != NULL || n_floats == 0);
	if (n_floats == 0 || n_floats % 9 != 0)
		return;
	in.vertices = g_memdup2 (vertices, sizeof (gfloat) * n_floats);
	in.n_floats = n_floats;
	in.kind = walkable ? 0 : 1;
	g_array_append_val (self->statics, in);
	touched (self);
}

void
lrg_nav_rebaker_set_solid (LrgNavRebaker *self,
                           guint64        key,
                           const gfloat  *vertices,
                           guint          n_floats)
{
	Input   *in;
	guint64 *k;

	g_return_if_fail (LRG_IS_NAV_REBAKER (self));
	g_return_if_fail (vertices != NULL || n_floats == 0);
	if (n_floats == 0 || n_floats % 9 != 0)
		return;
	in = g_new0 (Input, 1);
	in->vertices = g_memdup2 (vertices, sizeof (gfloat) * n_floats);
	in->n_floats = n_floats;
	in->kind = 2;
	k = g_new (guint64, 1);
	*k = key;
	g_hash_table_replace (self->solids, k, in);
	touched (self);
}

gboolean
lrg_nav_rebaker_remove_solid (LrgNavRebaker *self,
                              guint64        key)
{
	g_return_val_if_fail (LRG_IS_NAV_REBAKER (self), FALSE);
	if (!g_hash_table_remove (self->solids, &key))
		return FALSE;
	touched (self);
	return TRUE;
}

guint
lrg_nav_rebaker_get_solid_count (LrgNavRebaker *self)
{
	g_return_val_if_fail (LRG_IS_NAV_REBAKER (self), 0);
	return g_hash_table_size (self->solids);
}

static gint
key_compare (gconstpointer a,
             gconstpointer b)
{
	guint64 x = **(const guint64 * const *) a;
	guint64 y = **(const guint64 * const *) b;

	return x < y ? -1 : (x > y ? 1 : 0);
}

/* build_mesh:
 * A new mesh with the agent's properties and every input staged in a
 * fixed order (main thread). */
static LrgNavPolyMesh *
build_mesh (LrgNavRebaker *self)
{
	LrgNavPolyMesh   *mesh = lrg_nav_poly_mesh_new ();
	g_autoptr(GPtrArray) keys = g_ptr_array_new ();
	GHashTableIter    it;
	gpointer          key;
	guint             i;

	if (self->settings != NULL)
	{
		g_autofree GParamSpec **specs = NULL;
		guint                   n = 0;

		specs = g_object_class_list_properties (G_OBJECT_GET_CLASS (self->settings), &n);
		for (i = 0; i < n; i++)
		{
			GValue v = G_VALUE_INIT;

			if ((specs[i]->flags & G_PARAM_READWRITE) != G_PARAM_READWRITE ||
			    (specs[i]->flags & G_PARAM_CONSTRUCT_ONLY) != 0)
				continue;
			g_value_init (&v, specs[i]->value_type);
			g_object_get_property (G_OBJECT (self->settings), specs[i]->name, &v);
			g_object_set_property (G_OBJECT (mesh), specs[i]->name, &v);
			g_value_unset (&v);
		}
	}
	for (i = 0; i < self->statics->len; i++)
	{
		const Input *in = &g_array_index (self->statics, Input, i);

		lrg_nav_poly_mesh_add_triangles (mesh, in->vertices, in->n_floats, in->kind == 0);
	}
	g_hash_table_iter_init (&it, self->solids);
	while (g_hash_table_iter_next (&it, &key, NULL))
		g_ptr_array_add (keys, key);
	g_ptr_array_sort (keys, key_compare);
	for (i = 0; i < keys->len; i++)
	{
		const Input *in = g_hash_table_lookup (self->solids, g_ptr_array_index (keys, i));

		lrg_nav_poly_mesh_add_solid (mesh, in->vertices, in->n_floats);
	}
	return mesh;
}

static gpointer
bake_thread (gpointer data)
{
	Job *job = data;

	lrg_nav_poly_mesh_bake (job->mesh, &job->error);
	g_atomic_int_set (&job->done, 1);
	return NULL;
}

/* swap:
 * Puts a finished job's mesh in use. */
static gboolean
swap (LrgNavRebaker *self)
{
	Job     *job = self->job;
	gboolean ok;

	self->job = NULL;
	ok = job->error == NULL;
	if (ok)
	{
		g_set_object (&self->current, job->mesh);
		self->bakes++;
		if (!self->changed_in_job)
			self->changed = FALSE;
		g_signal_emit (self, signals[SIGNAL_REBAKED], 0, self->current);
	}
	else
	{
		/* the same input would fail again: wait for the next change */
		g_debug ("nav rebake failed: %s", job->error->message);
		if (!self->changed_in_job)
			self->failed = TRUE;
	}
	self->changed_in_job = FALSE;
	job_free (job);
	return ok;
}

gboolean
lrg_nav_rebaker_update (LrgNavRebaker *self,
                        gdouble        dt)
{
	gboolean swapped = FALSE;

	g_return_val_if_fail (LRG_IS_NAV_REBAKER (self), FALSE);

	if (self->job != NULL && g_atomic_int_get (&self->job->done))
	{
		join (self);
		swapped = swap (self);
	}
	if (self->changed && dt > 0.0)
		self->quiet += dt;
	if (self->changed && !self->failed && self->job == NULL && self->quiet >= self->debounce)
	{
		self->job = g_new0 (Job, 1);
		self->job->mesh = build_mesh (self);
		self->changed_in_job = FALSE;
		self->thread = g_thread_new ("lrg-nav-rebake", bake_thread, self->job);
	}
	return swapped;
}

gboolean
lrg_nav_rebaker_bake_now (LrgNavRebaker  *self,
                          GError        **error)
{
	g_autoptr(LrgNavPolyMesh) mesh = NULL;

	g_return_val_if_fail (LRG_IS_NAV_REBAKER (self), FALSE);

	if (self->job != NULL)
	{
		join (self);
		swap (self);
	}
	mesh = build_mesh (self);
	if (!lrg_nav_poly_mesh_bake (mesh, error))
	{
		self->failed = TRUE;
		return FALSE;
	}
	g_set_object (&self->current, mesh);
	self->bakes++;
	self->changed = FALSE;
	self->quiet = 0.0;
	g_signal_emit (self, signals[SIGNAL_REBAKED], 0, self->current);
	return TRUE;
}

void
lrg_nav_rebaker_wait (LrgNavRebaker *self)
{
	g_return_if_fail (LRG_IS_NAV_REBAKER (self));
	join (self);
}

gboolean
lrg_nav_rebaker_is_baking (LrgNavRebaker *self)
{
	g_return_val_if_fail (LRG_IS_NAV_REBAKER (self), FALSE);
	return self->job != NULL;
}

gboolean
lrg_nav_rebaker_is_pending (LrgNavRebaker *self)
{
	g_return_val_if_fail (LRG_IS_NAV_REBAKER (self), FALSE);
	return self->changed;
}

LrgNavPolyMesh *
lrg_nav_rebaker_get_nav_mesh (LrgNavRebaker *self)
{
	g_return_val_if_fail (LRG_IS_NAV_REBAKER (self), NULL);
	return self->current;
}

guint
lrg_nav_rebaker_get_bake_count (LrgNavRebaker *self)
{
	g_return_val_if_fail (LRG_IS_NAV_REBAKER (self), 0);
	return self->bakes;
}
