/* lrg-worker-team.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWorkerTeam: a round begins when its number goes up.  Threads look at it
 * for some microseconds, then sleep until they are called.
 *
 * A round is over when all of its work is done, not when every thread has been
 * there: on a machine that has other things to do some of them are not running,
 * and the caller would wait for each of them in each round.  So one may come
 * late, when the next round is on its way.  What is given out and the number of
 * the round are therefore one atomic number: who has an old one gets nothing.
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
	gint          quit;
	guint64       ticket;       /* atomic: number of the round, and the next piece in the low 32 bits */

	LrgWorkerFunc func;
	gpointer      user_data;
	guint         size;
	guint         grain;
	gint          done;         /* of size */
};

#define ROUND(ticket)   ((guint32) ((ticket) >> 32))
#define NEXT(ticket)    ((guint32) (ticket))
#define TICKET(round)   ((guint64) (round) << 32)
#define NOTHING         G_MAXUINT32       /* of that round is given out */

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

static inline guint64
read_ticket (LrgWorkerTeam *team)
{
	return __atomic_load_n (&team->ticket, __ATOMIC_SEQ_CST);
}

/* Takes pieces of the round @number until there are none. */
static void
work (LrgWorkerTeam *team,
      guint32        round,
      guint          number)
{
	guint64 ticket = read_ticket (team);

	for (;;)
	{
		LrgWorkerFunc func;
		gpointer      user_data;
		guint         size;
		guint         grain;
		guint32       first = NEXT (ticket);

		if (ROUND (ticket) != round || first == NOTHING)
			return;
		/* these are of this round if the ticket still is afterwards: they are
		 * only written while there is none to be had */
		func = __atomic_load_n (&team->func, __ATOMIC_RELAXED);
		user_data = __atomic_load_n (&team->user_data, __ATOMIC_RELAXED);
		size = __atomic_load_n (&team->size, __ATOMIC_RELAXED);
		grain = __atomic_load_n (&team->grain, __ATOMIC_RELAXED);
		__atomic_thread_fence (__ATOMIC_ACQUIRE);
		if (first >= size)
			return;
		if (!__atomic_compare_exchange_n (&team->ticket, &ticket, ticket + MIN (grain, size - first), FALSE, __ATOMIC_SEQ_CST,
		                                  __ATOMIC_SEQ_CST))
			continue;
		func (first, first + MIN (grain, size - first), number, user_data);
		g_atomic_int_add (&team->done, (gint) MIN (grain, size - first));
		ticket = read_ticket (team);
	}
}

static gpointer
member_main (gpointer data)
{
	Member        *member = data;
	LrgWorkerTeam *team = member->team;
	guint          number = member->number;
	guint32        seen = 0;

	g_free (member);
	/* the main thread may be kept on a few cores; these are not it */
	(void) _lrg_cpu_affinity_widen ();
	for (;;)
	{
		guint i;

		for (i = 0; i < SPINS && ROUND (read_ticket (team)) == seen; i++)
			relax ();
		if (ROUND (read_ticket (team)) == seen)
		{
			g_mutex_lock (&team->lock);
			g_atomic_int_inc (&team->sleeping);
			while (ROUND (read_ticket (team)) == seen)
				g_cond_wait (&team->wake, &team->lock);
			g_atomic_int_add (&team->sleeping, -1);
			g_mutex_unlock (&team->lock);
		}
		seen = ROUND (read_ticket (team));
		if (g_atomic_int_get (&team->quit))
			return NULL;
		work (team, seen, number);
	}
}

/* Wakes those that sleep. */
static void
call (LrgWorkerTeam *team)
{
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
	__atomic_store_n (&team->ticket, TICKET (ROUND (read_ticket (team)) + 1u) | NOTHING, __ATOMIC_SEQ_CST);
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
	guint32 round;
	guint   spins = 0;

	if (n == 0)
		return;
	grain = MAX (grain, 1u);
	if (team->n == 1 || n <= grain)
	{
		func (0, n, 0, user_data);
		return;
	}
	/* a late one of the round before gets nothing while this is written */
	round = ROUND (read_ticket (team)) + 1u;
	__atomic_store_n (&team->ticket, TICKET (round) | NOTHING, __ATOMIC_SEQ_CST);
	__atomic_thread_fence (__ATOMIC_SEQ_CST);
	__atomic_store_n (&team->func, func, __ATOMIC_RELAXED);
	__atomic_store_n (&team->user_data, user_data, __ATOMIC_RELAXED);
	__atomic_store_n (&team->size, n, __ATOMIC_RELAXED);
	__atomic_store_n (&team->grain, grain, __ATOMIC_RELAXED);
	g_atomic_int_set (&team->done, 0);
	round++;
	__atomic_store_n (&team->ticket, TICKET (round), __ATOMIC_SEQ_CST);
	call (team);
	work (team, round, 0);
	while ((guint) g_atomic_int_get (&team->done) < n)
	{
		/* another program may have our processors: let it finish */
		if (++spins > 20000u)
			g_thread_yield ();
		else
			relax ();
	}
}
