/* tsan-glib.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tells ThreadSanitizer what GLib's locks order.  A GLib of a distribution is not
 * instrumented and locks with futexes of its own, so without this every use of a GMutex
 * looks like a race.  To be preloaded (docs/building.org):
 *
 *   gcc -shared -fPIC tsan-glib.c -o tsan-glib.so $(pkg-config --cflags --libs gobject-2.0) -ldl
 *   LD_PRELOAD=./tsan-glib.so setarch -R a-program-built-with-TSAN=1
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <glib-object.h>

/* weak: also a program without the runtime can be started with this */
void __tsan_acquire (void *address) __attribute__ ((weak));
void __tsan_release (void *address) __attribute__ ((weak));

static void
acquire (void *address)
{
	if (__tsan_acquire != NULL)
		__tsan_acquire (address);
}

static void
release (void *address)
{
	if (__tsan_release != NULL)
		__tsan_release (address);
}

#define REAL(type, name, ...) \
	static type (*real) (__VA_ARGS__); \
	if (real == NULL) \
		*(void **) &real = dlsym (RTLD_NEXT, name)

#undef g_mutex_lock
#undef g_mutex_unlock
#undef g_mutex_trylock

void
g_mutex_lock (GMutex *mutex)
{
	REAL (void, "g_mutex_lock", GMutex *);
	real (mutex);
	acquire (mutex);
}

gboolean
g_mutex_trylock (GMutex *mutex)
{
	REAL (gboolean, "g_mutex_trylock", GMutex *);
	if (!real (mutex))
		return FALSE;
	acquire (mutex);
	return TRUE;
}

void
g_mutex_unlock (GMutex *mutex)
{
	REAL (void, "g_mutex_unlock", GMutex *);
	release (mutex);
	real (mutex);
}

void
g_rec_mutex_lock (GRecMutex *mutex)
{
	REAL (void, "g_rec_mutex_lock", GRecMutex *);
	real (mutex);
	acquire (mutex);
}

void
g_rec_mutex_unlock (GRecMutex *mutex)
{
	REAL (void, "g_rec_mutex_unlock", GRecMutex *);
	release (mutex);
	real (mutex);
}

void
g_cond_wait (GCond  *cond,
             GMutex *mutex)
{
	REAL (void, "g_cond_wait", GCond *, GMutex *);
	release (mutex);
	real (cond, mutex);
	acquire (mutex);
}

gboolean
g_cond_wait_until (GCond  *cond,
                   GMutex *mutex,
                   gint64  end_time)
{
	gboolean woken;

	REAL (gboolean, "g_cond_wait_until", GCond *, GMutex *, gint64);
	release (mutex);
	woken = real (cond, mutex, end_time);
	acquire (mutex);
	return woken;
}

gboolean
(g_once_init_enter) (volatile void *location)
{
	REAL (gboolean, "g_once_init_enter", volatile void *);
	const gboolean first = real (location);

	acquire ((void *) location);
	return first;
}

void
(g_once_init_leave) (volatile void *location,
                     gsize          result)
{
	REAL (void, "g_once_init_leave", volatile void *, gsize);
	release ((void *) location);
	real (location, result);
}

gboolean
(g_once_init_enter_pointer) (void *location)
{
	REAL (gboolean, "g_once_init_enter_pointer", void *);
	const gboolean first = real (location);

	acquire (location);
	return first;
}

void
(g_once_init_leave_pointer) (void     *location,
                             gpointer  result)
{
	REAL (void, "g_once_init_leave_pointer", void *, gpointer);
	release (location);
	real (location, result);
}

/* The class of a type is made by the first who needs it, before anybody else has one: said
 * once for each type, or it would order all who make things of one kind. */
gpointer
(g_object_new) (GType        type,
                const gchar *first,
                ...)
{
	static GMutex      lock;
	static GHashTable *known = NULL;
	va_list            args;
	gpointer           made;

	va_start (args, first);
	made = g_object_new_valist (type, first, args);
	va_end (args);
	g_mutex_lock (&lock);
	if (known == NULL)
		known = g_hash_table_new (NULL, NULL);
	if (g_hash_table_add (known, (gpointer) type))
		release ((void *) (type + 1));
	g_mutex_unlock (&lock);
	acquire ((void *) (type + 1));
	return made;
}

/* Whoever lets go last frees it, after all that the others did with it: the count is atomic,
 * and orders just this. */
void
(g_object_unref) (gpointer object)
{
	REAL (void, "g_object_unref", gpointer);
	release (object);
	acquire (object);
	real (object);
}

/* What is pushed into a pool happens before it is worked on. */
typedef struct
{
	GFunc    func;
	gpointer user_data;
	GThreadPool *real;
} Pool;

static void
run (gpointer data,
     gpointer user_data)
{
	Pool *pool = user_data;

	acquire (data);
	pool->func (data, pool->user_data);
	release (pool);
}

GThreadPool *
g_thread_pool_new (GFunc     func,
                   gpointer  user_data,
                   gint      max_threads,
                   gboolean  exclusive,
                   GError  **error)
{
	REAL (GThreadPool *, "g_thread_pool_new", GFunc, gpointer, gint, gboolean, GError **);
	Pool *pool = g_new (Pool, 1);

	pool->func = func;
	pool->user_data = user_data;
	pool->real = real (run, pool, max_threads, exclusive, error);
	return pool->real;
}

/* Waits for all that was pushed, when asked to: what they did is before what follows. */
void
g_thread_pool_free (GThreadPool *pool,
                    gboolean     immediate,
                    gboolean     wait_)
{
	REAL (void, "g_thread_pool_free", GThreadPool *, gboolean, gboolean);
	Pool *mine = pool->user_data;

	real (pool, immediate, wait_);
	if (wait_)
		acquire (mine);
}

gboolean
g_thread_pool_push (GThreadPool  *pool,
                    gpointer      data,
                    GError      **error)
{
	REAL (gboolean, "g_thread_pool_push", GThreadPool *, gpointer, GError **);
	release (data);
	return real (pool, data, error);
}
