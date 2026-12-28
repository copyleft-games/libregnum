/* lrg-sparse.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * L D L^T of a sparse symmetric matrix, row by row along the tree of
 * elimination (Liu 1990, "The role of elimination trees in sparse
 * factorization").  The order is by least degree, the first of equals: it
 * follows from the pattern alone, so that it is the same everywhere.
 */

#include <string.h>
#include "lrg-circuit-private.h"

static gint
compare_guint (gconstpointer a,
               gconstpointer b)
{
	const guint x = *(const guint *) a;
	const guint y = *(const guint *) b;

	return x < y ? -1 : x > y;
}

/* Sorts, and leaves out what comes twice. */
static void
tidy (GArray *list)
{
	guint kept = 0;
	guint i;

	g_array_sort (list, compare_guint);
	for (i = 0; i < list->len; i++)
		if (i == 0 || g_array_index (list, guint, i) != g_array_index (list, guint, kept - 1))
			g_array_index (list, guint, kept++) = g_array_index (list, guint, i);
	g_array_set_size (list, kept);
}

/* Takes the unknowns out one after the other, always one with the fewest
 * neighbours left; its neighbours become each other's. */
static void
find_order (LrgSparse  *self,
            GArray    **beside)
{
	g_autofree guint8 *gone = g_new0 (guint8, self->n);
	guint              from = 0;
	guint              k;

	for (k = 0; k < self->n; k++)
	{
		guint best = G_MAXUINT;
		guint least = G_MAXUINT;
		guint tried;
		guint i;
		guint j;

		/* one with a single neighbour makes nothing new: no need to look on */
		for (tried = 0, i = from; tried < self->n && least > 1; tried++, i = i + 1 == self->n ? 0 : i + 1)
			if (!gone[i] && beside[i]->len < least)
			{
				best = i;
				least = beside[i]->len;
			}
		from = best;
		gone[best] = 1;
		self->order[k] = best;
		self->rank[best] = k;
		for (i = 0; i < beside[best]->len; i++)
		{
			const guint  one = g_array_index (beside[best], guint, i);
			GArray      *list = beside[one];
			guint        kept = 0;

			for (j = 0; j < list->len; j++)
				if (g_array_index (list, guint, j) != best)
					g_array_index (list, guint, kept++) = g_array_index (list, guint, j);
			g_array_set_size (list, kept);
			if (beside[best]->len == 1)
				continue;
			for (j = 0; j < beside[best]->len; j++)
				if (j != i)
					g_array_append_val (list, g_array_index (beside[best], guint, j));
			tidy (list);
		}
	}
}

/* Which rows meet in the elimination, and how many entries each column of L gets. */
static void
find_tree (LrgSparse *self)
{
	guint k;
	guint p;

	for (k = 0; k < self->n; k++)
	{
		self->parent[k] = -1;
		self->mark[k] = (gint) k;
		self->l_n[k] = 0;
		for (p = self->a_first[k]; p < self->a_first[k + 1]; p++)
		{
			guint i = self->a_row[p];

			while (self->mark[i] != (gint) k)
			{
				if (self->parent[i] < 0)
					self->parent[i] = (gint) k;
				self->l_n[i]++;
				self->mark[i] = (gint) k;
				i = (guint) self->parent[i];
			}
		}
	}
	for (k = 0; k < self->n; k++)
		self->l_first[k + 1] = self->l_first[k] + self->l_n[k];
}

/* Finds the way of each row, which follows from the pattern alone. */
static void
find_ways (LrgSparse *self)
{
	guint n_all = 0;
	guint k;
	guint p;

	for (k = 0; k < self->n; k++)
	{
		self->mark[k] = -1;
		self->l_n[k] = 0;
	}
	for (k = 0; k < self->n; k++)
	{
		guint top = self->n;

		/* row k of L has entries where its own lead in the tree, in the order in
		 * which they have to be worked out */
		self->mark[k] = (gint) k;
		for (p = self->a_first[k]; p < self->a_first[k + 1]; p++)
		{
			gint  i = (gint) self->a_row[p];
			guint length = 0;

			for (; self->mark[i] != (gint) k; i = self->parent[i])
			{
				self->way[length++] = i;
				self->mark[i] = (gint) k;
			}
			while (length > 0)
				self->way[--top] = self->way[--length];
		}
		self->way_first[k] = n_all;
		for (; top < self->n; top++)
		{
			const guint i = (guint) self->way[top];
			const guint at = self->l_first[i] + self->l_n[i]++;

			self->l_row[at] = k;
			self->way_column[n_all] = i;
			self->way_at[n_all++] = at;
		}
	}
	self->way_first[self->n] = n_all;
}

LrgSparse *
_lrg_sparse_new (guint        n,
                 const guint *pairs,
                 guint        n_pairs)
{
	LrgSparse          *self = g_new0 (LrgSparse, 1);
	g_autofree GArray **beside = g_new0 (GArray *, MAX (n, 1));
	g_autoptr(GArray)   entries = g_array_new (FALSE, FALSE, sizeof (guint));
	GArray             *column = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autofree guint   *first = NULL;
	g_autofree guint   *rows = NULL;
	guint               i;
	guint               k;

	self->n = n;
	self->order = g_new0 (guint, MAX (n, 1));
	self->rank = g_new0 (guint, MAX (n, 1));
	self->a_first = g_new0 (guint, n + 1);
	self->diagonal = g_new0 (gdouble, MAX (n, 1));
	self->parent = g_new0 (gint, MAX (n, 1));
	self->l_first = g_new0 (guint, n + 1);
	self->l_n = g_new0 (guint, MAX (n, 1));
	self->d = g_new0 (gdouble, MAX (n, 1));
	self->work = g_new0 (gdouble, MAX (n, 1));
	self->mark = g_new0 (gint, MAX (n, 1));
	self->way = g_new0 (gint, MAX (n, 1));
	self->x = g_new0 (gdouble, MAX (n, 1));
	self->was_diagonal = g_new0 (gdouble, MAX (n, 1));
	self->stale = g_new0 (guint8, MAX (n, 1));
	self->way_first = g_new0 (guint, n + 1);

	for (i = 0; i < n; i++)
		beside[i] = g_array_new (FALSE, FALSE, sizeof (guint));
	for (i = 0; i < n_pairs; i++)
		if (pairs[2 * i] != pairs[2 * i + 1])
		{
			g_array_append_val (beside[pairs[2 * i]], pairs[2 * i + 1]);
			g_array_append_val (beside[pairs[2 * i + 1]], pairs[2 * i]);
		}
	for (i = 0; i < n; i++)
		tidy (beside[i]);
	/* the order uses the lists up: they are needed once more for the pattern */
	first = g_new0 (guint, n + 1);
	for (i = 0; i < n; i++)
	{
		g_array_append_vals (entries, beside[i]->data, beside[i]->len);
		first[i + 1] = entries->len;
	}
	rows = (guint *) (gpointer) g_array_free (g_steal_pointer (&entries), FALSE);
	find_order (self, beside);

	entries = g_array_new (FALSE, FALSE, sizeof (guint));
	for (k = 0; k < n; k++)
	{
		const guint one = self->order[k];

		g_array_set_size (column, 0);
		for (i = first[one]; i < first[one + 1]; i++)
			if (self->rank[rows[i]] < k)
				g_array_append_val (column, self->rank[rows[i]]);
		g_array_sort (column, compare_guint);
		g_array_append_vals (entries, column->data, column->len);
		self->a_first[k + 1] = entries->len;
	}
	self->a = g_new0 (gdouble, MAX (entries->len, 1));
	self->was_a = g_new0 (gdouble, MAX (entries->len, 1));
	self->a_row = (guint *) (gpointer) g_array_free (g_steal_pointer (&entries), FALSE);
	find_tree (self);
	self->l_row = g_new0 (guint, MAX (self->l_first[n], 1));
	self->l = g_new0 (gdouble, MAX (self->l_first[n], 1));
	self->way_column = g_new0 (guint, MAX (self->l_first[n], 1));
	self->way_at = g_new0 (guint, MAX (self->l_first[n], 1));
	find_ways (self);

	for (i = 0; i < n; i++)
		g_array_unref (beside[i]);
	g_array_unref (column);
	return self;
}

void
_lrg_sparse_free (LrgSparse *self)
{
	if (self == NULL)
		return;
	g_free (self->order);
	g_free (self->rank);
	g_free (self->a_first);
	g_free (self->a_row);
	g_free (self->a);
	g_free (self->diagonal);
	g_free (self->parent);
	g_free (self->l_first);
	g_free (self->l_row);
	g_free (self->l_n);
	g_free (self->l);
	g_free (self->d);
	g_free (self->work);
	g_free (self->mark);
	g_free (self->way);
	g_free (self->x);
	g_free (self->was_a);
	g_free (self->was_diagonal);
	g_free (self->stale);
	g_free (self->way_first);
	g_free (self->way_column);
	g_free (self->way_at);
	g_free (self);
}

void
_lrg_sparse_clear (LrgSparse *self)
{
	memset (self->diagonal, 0, sizeof (gdouble) * self->n);
	memset (self->a, 0, sizeof (gdouble) * self->a_first[self->n]);
}

guint
_lrg_sparse_find (const LrgSparse *self,
                  guint            i,
                  guint            j)
{
	const guint x = MIN (self->rank[i], self->rank[j]);
	const guint y = MAX (self->rank[i], self->rank[j]);
	guint       low = self->a_first[y];
	guint       high = self->a_first[y + 1];

	if (x == y)
		return x;
	while (low + 1 < high)
	{
		const guint middle = low + (high - low) / 2;

		if (self->a_row[middle] <= x)
			low = middle;
		else
			high = middle;
	}
	return self->n + low;
}

void
_lrg_sparse_add (LrgSparse *self,
                 guint      i,
                 guint      j,
                 gdouble    value)
{
	const guint at = _lrg_sparse_find (self, i, j);

	if (at < self->n)
		self->diagonal[at] += value;
	else
		self->a[at - self->n] += value;
}

gboolean
_lrg_sparse_factorise (LrgSparse *self)
{
	guint k;
	guint p;
	guint q;

	memset (self->stale, self->known ? 0 : 1, self->n);
	if (!self->known)
		memset (self->work, 0, sizeof (gdouble) * self->n);
	for (k = 0; k < self->n; k++)
	{
		const guint first = self->a_first[k];
		const guint end = self->a_first[k + 1];

		if (!self->stale[k] && self->diagonal[k] == self->was_diagonal[k])
		{
			for (p = first; p < end && self->a[p] == self->was_a[p]; p++)
				;
			if (p == end)
				continue;
		}
		/* what a row changes is seen by those above it, and by no other */
		if (self->parent[k] >= 0)
			self->stale[self->parent[k]] = 1;
		for (p = first; p < end; p++)
			self->work[self->a_row[p]] += self->a[p];
		self->d[k] = self->diagonal[k];
		for (q = self->way_first[k]; q < self->way_first[k + 1]; q++)
		{
			const guint   i = self->way_column[q];
			const guint   at = self->way_at[q];
			const gdouble y = self->work[i];
			const gdouble share = y / self->d[i];

			self->work[i] = 0.0;
			for (p = self->l_first[i]; p < at; p++)
				self->work[self->l_row[p]] -= self->l[p] * y;
			self->d[k] -= share * y;
			self->l[at] = share;
		}
		if (!(self->d[k] > 0.0))
		{
			self->known = FALSE;
			return FALSE;
		}
	}
	memcpy (self->was_a, self->a, sizeof (gdouble) * self->a_first[self->n]);
	memcpy (self->was_diagonal, self->diagonal, sizeof (gdouble) * self->n);
	self->known = TRUE;
	return TRUE;
}

void
_lrg_sparse_solve_ranked (const LrgSparse *self,
                          gdouble         *x)
{
	const guint   *first = self->l_first;
	const guint   *row = self->l_row;
	const gdouble *l = self->l;
	const gdouble *d = self->d;
	const guint    n = self->n;
	guint          k;
	guint          p;

	for (k = 0, p = 0; k < n; k++)
	{
		const gdouble it = x[k];
		const guint   end = first[k + 1];

		for (; p < end; p++)
			x[row[p]] -= l[p] * it;
	}
	for (k = n; k-- > 0;)
	{
		const guint end = first[k + 1];
		gdouble     it = x[k] / d[k];

		for (p = first[k]; p < end; p++)
			it -= l[p] * x[row[p]];
		x[k] = it;
	}
}

void
_lrg_sparse_solve (LrgSparse     *self,
                   const gdouble *right,
                   gdouble       *out)
{
	gdouble *x = self->x;
	guint    k;

	for (k = 0; k < self->n; k++)
		x[k] = right[self->order[k]];
	_lrg_sparse_solve_ranked (self, x);
	for (k = 0; k < self->n; k++)
		out[self->order[k]] = x[k];
}
