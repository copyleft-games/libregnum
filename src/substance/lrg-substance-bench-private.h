/* lrg-substance-bench-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What bench, tests and editor share.
 */

#pragma once

#include <gio/gio.h>
#include <json-glib/json-glib.h>

#include "lrg-measured-curve.h"
#include "lrg-substance-bench.h"
#include "lrg-substance-test.h"

G_BEGIN_DECLS

/* What is registered is read by workers too: its words are interned, and an option or a
 * kind that was handed out stays in memory when it is taken away. */
typedef struct
{
	const gchar *name;
	const gchar *unit;           /* NULL: a word */
	const gchar *word;
	const gchar *choices;        /* nullable */
	const gchar *meaning;
	gdouble  value;
	gdouble  from;
	gdouble  to;
} SubstanceTestOption;

typedef struct
{
	const gchar *name;           /* for people: "Pillow of down, 600 g" */
	const gchar *material;
	const gchar *settings;       /* "mass=600 g; shape=pillow" */
} SubstanceTestPreset;

typedef struct
{
	const gchar          *name;
	const gchar          *title;
	const gchar          *meaning;
	LrgSubstanceTestFunc  func;
	gpointer              user_data;
	GDestroyNotify        destroy;
	gboolean              of_engine;     /* may run on any thread; one of a game may not */
	GPtrArray            *options;       /* SubstanceTestOption */
	const gchar          *group;
	GPtrArray            *presets;       /* SubstanceTestPreset */
} SubstanceTestKind;

G_GNUC_INTERNAL
const SubstanceTestKind * _lrg_substance_test_find_kind (const gchar *kind);
G_GNUC_INTERNAL
const SubstanceTestOption * _lrg_substance_test_find_option (const SubstanceTestKind *kind,
                                                             const gchar             *option);
/* What does the test @kind, as it is registered now: all three belong together. FALSE when
 * there is none. */
G_GNUC_INTERNAL
gboolean _lrg_substance_test_get_call (const gchar           *kind,
                                       LrgSubstanceTestFunc  *out_func,
                                       gpointer              *out_user_data,
                                       gboolean              *out_of_engine);
G_GNUC_INTERNAL
JsonObject * _lrg_substance_test_to_json (LrgSubstanceTest *self,
                                          guint             points);
/* straight between the points, NaN outside */
G_GNUC_INTERNAL
gdouble _lrg_substance_points_read (const LrgSubstancePoint *points,
                                    guint                    n,
                                    gdouble                  x);

/* How warm @substance is tested: as somebody said, or as warm as a room, or 5 K colder than
 * it melts when a room is too warm for it.  @out_melts: (optional): where that is, NaN when
 * it does not matter; it is above the answer unless somebody said otherwise. */
G_GNUC_INTERNAL
gdouble _lrg_substance_bench_get_warmth (LrgSubstanceBench *bench,
                                         const gchar       *kind,
                                         LrgSubstance      *substance,
                                         gdouble           *out_melts);

/* a number for people, to three digits: "235 MPa", "2.4 mm", "3 days" */
G_GNUC_INTERNAL
gchar * _lrg_substance_say (gdouble      value,
                            const gchar *unit);
/* The unit the values up to @largest of an axis are best shown in; a value is shown as
 * (value - *out_offset) / *out_factor. */
G_GNUC_INTERNAL
const gchar * _lrg_substance_axis_unit (const gchar *unit,
                                        gdouble      largest,
                                        gdouble     *out_factor,
                                        gdouble     *out_offset);

/* The curve of @test a measured one belongs to, by what its axes are called; -1: none.
 * @out_scale: four numbers: x here is x there times the first and plus the second, y
 * likewise with the others. */
G_GNUC_INTERNAL
gint _lrg_substance_bench_match (LrgSubstanceTest *test,
                                 LrgMeasuredCurve *curve,
                                 gdouble          *out_scale);

/* ---- for a worker ---- */

/* Runs a test that has to be on the main thread, from another one, and waits for it. */
typedef gboolean (*SubstanceBenchElsewhere) (LrgSubstanceBench  *bench,
                                             const gchar        *kind,
                                             LrgSubstance       *substance,
                                             LrgSubstanceTest   *result,
                                             gpointer            user_data,
                                             GError            **error);

/* a bench of its own with the same options, for another thread */
G_GNUC_INTERNAL
LrgSubstanceBench * _lrg_substance_bench_copy (LrgSubstanceBench *self);
/* borrowed; nullable */
G_GNUC_INTERNAL
GCancellable * _lrg_substance_bench_get_cancellable (LrgSubstanceBench *self);
/* From now on @bench is used on a worker: tests of a game, and those that ask laws of a
 * game which are for the main thread only, go through @elsewhere. */
G_GNUC_INTERNAL
void _lrg_substance_bench_set_elsewhere (LrgSubstanceBench       *self,
                                         SubstanceBenchElsewhere  elsewhere,
                                         gpointer                 user_data);
/* what @elsewhere does once it is on the main thread: fills @result */
G_GNUC_INTERNAL
gboolean _lrg_substance_bench_call (LrgSubstanceBench  *self,
                                    const gchar        *kind,
                                    LrgSubstance       *substance,
                                    LrgSubstanceTest   *result,
                                    GError            **error);

/* the tests of the engine: lrg-substance-bench-tests.c, lrg-substance-bench-time.c */
G_GNUC_INTERNAL
void _lrg_substance_bench_register_tests (void);
G_GNUC_INTERNAL
void _lrg_substance_bench_register_time (void);
/* the group "soft": ../soft/lrg-soft-bench.c */
G_GNUC_INTERNAL
void _lrg_soft_bench_register (void);

G_END_DECLS
