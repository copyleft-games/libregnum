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

typedef struct
{
	gchar   *name;
	gchar   *unit;               /* NULL: a word */
	gchar   *word;
	gchar   *choices;            /* nullable */
	gchar   *meaning;
	gdouble  value;
	gdouble  from;
	gdouble  to;
} SubstanceTestOption;

typedef struct
{
	gchar *name;                 /* for people: "Pillow of down, 600 g" */
	gchar *material;
	gchar *settings;             /* "mass=600 g; shape=pillow" */
} SubstanceTestPreset;

typedef struct
{
	gchar                *name;
	gchar                *title;
	gchar                *meaning;
	LrgSubstanceTestFunc  func;
	gpointer              user_data;
	GDestroyNotify        destroy;
	GPtrArray            *options;       /* SubstanceTestOption */
	gchar                *group;
	GPtrArray            *presets;       /* SubstanceTestPreset */
} SubstanceTestKind;

G_GNUC_INTERNAL
const SubstanceTestKind * _lrg_substance_test_find_kind (const gchar *kind);
G_GNUC_INTERNAL
const SubstanceTestOption * _lrg_substance_test_find_option (const SubstanceTestKind *kind,
                                                             const gchar             *option);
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

/* the tests of the engine: lrg-substance-bench-tests.c, lrg-substance-bench-time.c */
G_GNUC_INTERNAL
void _lrg_substance_bench_register_tests (void);
G_GNUC_INTERNAL
void _lrg_substance_bench_register_time (void);
/* the group "soft": ../soft/lrg-soft-bench.c */
G_GNUC_INTERNAL
void _lrg_soft_bench_register (void);

G_END_DECLS
