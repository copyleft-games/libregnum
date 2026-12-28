/* lrg-circuit-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the parts of LrgCircuit share.  Not installed.
 */

#pragma once

#include "lrg-circuit.h"

G_BEGIN_DECLS

/* A symmetric matrix with a fixed pattern, factorised as L D L^T.  The unknowns
 * are given an order once, in which few new entries come up; then values can be
 * put in and factorised as often as they change. */
typedef struct
{
	guint    n;
	guint   *order;         /* order[k]: the unknown that goes k-th */
	guint   *rank;          /* the other way round */
	guint   *a_first;       /* n + 1: columns of the half above the diagonal */
	guint   *a_row;
	gdouble *a;
	gdouble *diagonal;
	gint    *parent;
	guint   *l_first;       /* n + 1 */
	guint   *l_row;
	guint   *l_n;
	gdouble *l;
	gdouble *d;
	gdouble *work;
	gint    *mark;
	gint    *way;
	gdouble *x;             /* of the solution */
	/* what the last factorisation was made of: rows that nothing changed below are
	 * as they were */
	gboolean known;
	gdouble *was_a;
	gdouble *was_diagonal;
	guint8  *stale;
	guint   *way_first;     /* n + 1: the ways of all rows, in their order */
	guint   *way_column;
	guint   *way_at;        /* where the entry of this row is in its column of L */
} LrgSparse;

/* @pairs: 2 n_pairs unknowns that have an entry in common; one may come twice */
LrgSparse * _lrg_sparse_new       (guint            n,
                                   const guint     *pairs,
                                   guint            n_pairs);
void        _lrg_sparse_free      (LrgSparse       *self);
void        _lrg_sparse_clear     (LrgSparse       *self);
/* adds to the entry of @i and @j, of which there is a pair, or to a diagonal one */
void        _lrg_sparse_add       (LrgSparse       *self,
                                   guint            i,
                                   guint            j,
                                   gdouble          value);
/* where _lrg_sparse_add() adds: a number below n is one of the diagonal, by its rank;
 * n and more are entries of a.  It stays so for as long as the pattern lives. */
guint       _lrg_sparse_find      (const LrgSparse *self,
                                   guint            i,
                                   guint            j);
/* FALSE when it is not positive definite.  Only rows that changed since the last
 * time, and those above them in the tree, are worked out. */
gboolean    _lrg_sparse_factorise (LrgSparse       *self);
void        _lrg_sparse_solve     (LrgSparse       *self,
                                   const gdouble   *right,
                                   gdouble         *out);

/* the same in place, of @x by the rank of the unknowns */
void        _lrg_sparse_solve_ranked (const LrgSparse *self,
                                      gdouble         *x);

/* emf of a battery by how full it is, as a share of its volts */
gdouble     _lrg_circuit_battery_volts (gdouble level);
/* K of a filament at the volts it is made for */
#define LRG_CIRCUIT_FILAMENT_KELVIN 2700.0

/* resistance of a filament by its temperature, as a share of that when it glows */
gdouble     _lrg_circuit_filament_ohms (gdouble kelvin);
/* its temperature after @seconds at @volts, a share of those it is made for */
gdouble     _lrg_circuit_filament_step (gdouble kelvin,
                                        gdouble volts,
                                        gdouble seconds);

/* Puts a part into a state it was saved in; FALSE when it cannot be in that. */
G_GNUC_INTERNAL gboolean _lrg_circuit_put (LrgCircuit              *self,
                                           guint                    part,
                                           const LrgCircuitReading *state);

/* What a part has borne, without a look at the circuit: no current changes by it. */
G_GNUC_INTERNAL void     _lrg_circuit_set_worn (LrgCircuit *self,
                                                guint       part,
                                                gdouble     worn);
/* the watts of lrg_circuit_read() of a part with two ends that is no load and no source */
G_GNUC_INTERNAL gdouble  _lrg_circuit_get_watts (LrgCircuit *self,
                                                 guint       part);
/* whether it is closed, and broken; both as they are, FALSE: there is none */
G_GNUC_INTERNAL gboolean _lrg_circuit_get_closed (LrgCircuit *self,
                                                  guint       part,
                                                  gboolean   *closed,
                                                  gboolean   *broken);
/* While @told nothing in it opens or breaks by itself: LrgElectricNet says when. */
G_GNUC_INTERNAL void     _lrg_circuit_set_told (LrgCircuit *self,
                                                gboolean    told);

G_END_DECLS
