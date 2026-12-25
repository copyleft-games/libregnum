/* lrg-worker-team.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWorkerTeam: a round begins when the counter of rounds goes up.  Threads
 * look at it for some microseconds, then sleep until they are called.
 */

#include "config.h"

#include "lrg-worker-team-private.h"
#include "lrg-cpu-affinity-private.h"

#define MAX_THREADS 64
#define SPINS       4000

struct _LrgWorkerTeam
{
	GThread      *threads[MAX_THREADS];
	guint         n;            /* with the caller */

	GMutex        lock;
	GCond         wake;
	gint          sleeping;     /* threads in g_cond_wait() */
	gint          round;
	gint          quit;

	LrgWorkerFunc func;
	gpointer      user_data;
	guint         size;
	guint         grain;
	gint          next;
	gint          open;         /* whether there is still something to take */
	gint          inside;       /* threads that may be at it */
};

typedef struct
{
	LrgWorkerTeam *team;
	guint          number;
} Member;

static inline void
relax (void)
{
#if defined(__x86_64__) || defined(__i386__)
	__builtin_ia32_pause ();
#endif
}

static void
work (LrgWorkerTeam *team,
      guint          number)
{
	for (;;)
	{
		guint first = (guint) g_atomic_int_add (&team->next, (gint) team->grain);

		if (first >= team->size)
			return;
		team->func (first, MIN (first + team->grain, team->size), number, team->user_data);
	}
}

static gpointer
member_main (gpointer data)
{
	Member        *member = data;
	LrgWorkerTeam *team = member->team;
	guint          number = member->number;
	gint           seen = 0;

	g_free (member);
	/* the main thread may be kept on a few cores; these are not it */
	(void) _lrg_cpu_affinity_widen ();
	for (;;)
	{
		guint i;

		for (i = 0; i < SPINS && g_atomic_int_get (&team->round) == seen; i++)
			relax ();
		if (g_atomic_int_get (&team->round) == seen)
		{
			g_mutex_lock (&team->lock);
			g_atomic_int_inc (&team->sleeping);
			while (g_atomic_int_get (&team->round) == seen)
				g_cond_wait (&team->wake, &team->lock);
			g_atomic_int_add (&team->sleeping, -1);
			g_mutex_unlock (&team->lock);
		}
		seen = g_atomic_int_get (&team->round);
		if (g_atomic_int_get (&team->quit))
			return NULL;
		/* In first, then look: whoever closes the round looks at the same two the
		 * other way round.  A thread that comes when all is done does nothing. */
		g_atomic_int_inc (&team->inside);
		if (g_atomic_int_get (&team->open))
			work (team, number);
		g_atomic_int_add (&team->inside, -1);
	}
}

/* Begins a round. */
static void
call (LrgWorkerTeam *team)
{
	g_atomic_int_inc (&team->round);
	/* a thread that is about to sleep holds the lock and looks again */
	if (g_atomic_int_get (&team->sleeping) > 0)
	{
		g_mutex_lock (&team->lock);
		g_cond_broadcast (&team->wake);
		g_mutex_unlock (&team->lock);
	}
}

LrgWorkerTeam *
_lrg_worker_team_new (guint n_threads)
{
	LrgWorkerTeam *team = g_new0 (LrgWorkerTeam, 1);
	guint          i;

	if (n_threads == 0)
		n_threads = MIN (g_get_num_processors (), 16u);
	n_threads = CLAMP (n_threads, 1u, MAX_THREADS);
	g_mutex_init (&team->lock);
	g_cond_init (&team->wake);
	team->n = 1;
	for (i = 1; i < n_threads; i++)
	{
		Member *member = g_new (Member, 1);

		member->team = team;
		member->number = i;
		team->threads[team->n] = g_thread_try_new ("lrg-team", member_main, member, NULL);
		if (team->threads[team->n] == NULL)
		{
			g_free (member);
			break;
		}
		team->n++;
	}
	return team;
}

void
_lrg_worker_team_free (LrgWorkerTeam *team)
{
	guint i;

	if (team == NULL)
		return;
	g_atomic_int_set (&team->quit, 1);
	g_mutex_lock (&team->lock);
	g_atomic_int_inc (&team->round);
	g_cond_broadcast (&team->wake);
	g_mutex_unlock (&team->lock);
	for (i = 1; i < team->n; i++)
		g_thread_join (team->threads[i]);
	g_mutex_clear (&team->lock);
	g_cond_clear (&team->wake);
	g_free (team);
}

guint
_lrg_worker_team_get_n (LrgWorkerTeam *team)
{
	return team->n;
}

void
_lrg_worker_team_run (LrgWorkerTeam *team,
                      guint          n,
                      guint          grain,
                      LrgWorkerFunc  func,
                      gpointer       user_data)
{
	guint spins = 0;

	if (n == 0)
		return;
	grain = MAX (grain, 1u);
	if (team->n == 1 || n <= grain)
	{
		func (0, n, 0, user_data);
		return;
	}
	team->func = func;
	team->user_data = user_data;
	team->size = n;
	team->grain = grain;
	g_atomic_int_set (&team->next, 0);
	g_atomic_int_set (&team->open, 1);
	call (team);
	work (team, 0);
	/* Everything is taken.  Only those that took some are waited for, not one
	 * that has no processor to wake up on because other programs run. */
	g_atomic_int_set (&team->open, 0);
	while (g_atomic_int_get (&team->inside) > 0)
	{
		/* another program may have our processors: let it finish */
		if (++spins > 20000u)
			g_thread_yield ();
		else
			relax ();
	}
}
