/* lrg-substance-bench.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSubstanceBench: where materials are tested, and how: thickness, warmth, what they
 * are dropped on, what they are shot with.
 *
 *   g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
 *   g_autoptr(LrgSubstanceTest)  test = NULL;
 *
 *   lrg_substance_bench_set (bench, "thickness", "4 mm", NULL);
 *   test = lrg_substance_bench_run (bench, "bend", sea_glass, &error);
 *   g_assert_true (lrg_substance_test_get_held (test));
 *   g_assert_cmpfloat (lrg_substance_test_get_number (test, "sag"), <, 0.002);
 *
 * The bench works things out with the modules a game uses (LrgSection, LrgFailurePanel,
 * LrgTouch, LrgDynamicsWorld, LrgCondition, LrgSoundingPlate, ...) and has no laws of its
 * own: what it says is what happens in a level.  It switches nothing on and needs no part
 * to be on.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-measured-curve.h"
#include "lrg-substance.h"
#include "lrg-substance-test.h"

G_BEGIN_DECLS

#define LRG_TYPE_SUBSTANCE_BENCH (lrg_substance_bench_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSubstanceBench, lrg_substance_bench, LRG, SUBSTANCE_BENCH, GObject)

/**
 * lrg_substance_bench_new:
 *
 * Returns: (transfer full): a bench on which all is as usual: a plate of 10 mm at 20 C,
 *   dry
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceBench * lrg_substance_bench_new (void);

/**
 * lrg_substance_bench_set:
 * @self: an #LrgSubstanceBench
 * @option: an option, "thickness", for all tests that have it; or one of a test alone,
 *   "drop.height"
 * @value: (nullable): "4 mm", "concrete"; %NULL for as usual
 * @error: return location for a #GError
 *
 * Returns: %FALSE with @error set, and nothing changed, when no test has it or @value
 *   makes no sense
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_bench_set (LrgSubstanceBench  *self,
                                  const gchar        *option,
                                  const gchar        *value,
                                  GError            **error);

/**
 * lrg_substance_bench_use_preset:
 * @self: an #LrgSubstanceBench
 * @kind: a test
 * @preset: one of lrg_substance_test_list_presets()
 * @error: (nullable): return location for a #GError
 *
 * Sets all options of that test as the preset has them, for that test alone; what it does not
 * name is as usual.
 *
 * Returns: (transfer none) (nullable): the material it is for, %NULL with @error set when there
 *   is no such preset or material
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgSubstance * lrg_substance_bench_use_preset (LrgSubstanceBench  *self,
                                               const gchar        *kind,
                                               const gchar        *preset,
                                               GError            **error);

/**
 * lrg_substance_bench_get_number:
 * @self: an #LrgSubstanceBench
 * @kind: a test
 * @option: one of its options
 *
 * Returns: the number in the unit of the option; %NAN when there is none
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_bench_get_number (LrgSubstanceBench *self,
                                        const gchar       *kind,
                                        const gchar       *option);

/**
 * lrg_substance_bench_get_word:
 * @self: an #LrgSubstanceBench
 * @kind: a test
 * @option: one of its options
 *
 * Returns: (transfer full) (nullable): the word; of a number as people write it, "4 mm"
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_substance_bench_get_word (LrgSubstanceBench *self,
                                      const gchar       *kind,
                                      const gchar       *option);

/**
 * lrg_substance_bench_run:
 * @self: an #LrgSubstanceBench
 * @kind: a test
 * @substance: what is tested
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): what came of it; %NULL with @error set when there
 *   is no such test, or that cannot be tested
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceTest * lrg_substance_bench_run (LrgSubstanceBench  *self,
                                            const gchar        *kind,
                                            LrgSubstance       *substance,
                                            GError            **error);

/**
 * lrg_substance_bench_set_cancellable:
 * @self: an #LrgSubstanceBench
 * @cancellable: (nullable): stops what the bench does once it is cancelled, from any
 *   thread; %NULL for none
 *
 * A test that is stopped gives no result: lrg_substance_bench_run() fails with
 * %G_IO_ERROR_CANCELLED, also when the test had got to its end.
 * lrg_substance_bench_find_doubts() gives what it has found by then, and
 * lrg_substance_bench_get_complete() is %FALSE.
 *
 * A bench is for one thread at a time.  The tests of the engine may run on any thread;
 * those a game has registered may not.
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_bench_set_cancellable (LrgSubstanceBench *self,
                                          GCancellable      *cancellable);

/**
 * lrg_substance_bench_is_cancelled:
 * @self: an #LrgSubstanceBench
 *
 * For a test that takes long: asks for it now and then, and returns %FALSE when it is so.
 * No error has to be set.
 *
 * Returns: whether nobody waits for the result any more
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_bench_is_cancelled (LrgSubstanceBench *self);

typedef struct _LrgSubstanceDoubt LrgSubstanceDoubt;

/**
 * LrgSubstanceDoubt:
 * @property: a property that is only guessed
 * @kind: (nullable): the test it matters most for; %NULL when no test depends on it
 * @number: (nullable): the number of that test that changes most
 * @effect: by how much of itself that changes when the guess is a fifth larger or
 *   smaller: 0.2 for by a fifth
 *
 * How much hangs on a guess.
 *
 * Since: 0.38
 */
struct _LrgSubstanceDoubt
{
	gchar   *property;
	gchar   *kind;
	gchar   *number;
	gdouble  effect;
};

LRG_AVAILABLE_IN_ALL
GType lrg_substance_doubt_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SUBSTANCE_DOUBT (lrg_substance_doubt_get_type ())

/**
 * lrg_substance_doubt_copy:
 * @self: an #LrgSubstanceDoubt
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceDoubt * lrg_substance_doubt_copy (const LrgSubstanceDoubt *self);

/**
 * lrg_substance_doubt_free:
 * @self: (transfer full) (nullable): an #LrgSubstanceDoubt
 *
 * Frees it.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_doubt_free (LrgSubstanceDoubt *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgSubstanceDoubt, lrg_substance_doubt_free)

/**
 * lrg_substance_bench_find_doubts:
 * @self: an #LrgSubstanceBench
 * @substance: a material
 * @kind: (nullable): for one test alone, %NULL for all
 *
 * What matters most and is only guessed: each guess is made a fifth larger and smaller,
 * and all tests are done again.  That takes a second or two for all of them, and much
 * longer for a thick piece in a fire: see lrg_substance_bench_set_patience().
 *
 * Returns: (transfer full) (element-type LrgSubstanceDoubt): all guesses that change
 *   something, the worst first
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GPtrArray * lrg_substance_bench_find_doubts (LrgSubstanceBench *self,
                                             LrgSubstance      *substance,
                                             const gchar       *kind);

/**
 * lrg_substance_bench_set_patience:
 * @self: an #LrgSubstanceBench
 * @seconds: how long, 0 or more; %INFINITY, which is usual, for as long as it takes
 *
 * How long lrg_substance_bench_find_doubts(), and lrg_substance_bench_report() with it, may
 * look for guesses that matter.  After that they go on with what they have.  The test that
 * is being done at that moment is finished first.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_bench_set_patience (LrgSubstanceBench *self,
                                       gdouble            seconds);

/**
 * lrg_substance_bench_get_complete:
 * @self: an #LrgSubstanceBench
 *
 * Returns: %FALSE when the last lrg_substance_bench_find_doubts() ran out of time, so that
 *   guesses it does not list may matter too
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_bench_get_complete (LrgSubstanceBench *self);

/**
 * lrg_substance_bench_report:
 * @self: an #LrgSubstanceBench
 * @substance: a material
 *
 * All there is to say about a material, for a file or a terminal: what it is, what all
 * tests say of it, what is measured of it, what in it is only guessed and matters, and
 * its numbers with their sources.
 *
 * Returns: (transfer full): an org text
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_substance_bench_report (LrgSubstanceBench *self,
                                    LrgSubstance      *substance);

/**
 * lrg_substance_bench_find_curves:
 * @self: an #LrgSubstanceBench
 * @kind: a test
 * @substance: a material
 *
 * The measured curves that fit: of that test, and of that material or one it is based
 * on.  They are the files `*.measured.yaml` in the folders materials are searched in.
 *
 * Returns: (transfer full) (element-type LrgMeasuredCurve): the curves, those of the
 *   material itself first
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GPtrArray * lrg_substance_bench_find_curves (LrgSubstanceBench *self,
                                             const gchar       *kind,
                                             LrgSubstance      *substance);

/**
 * lrg_substance_bench_compare:
 * @self: an #LrgSubstanceBench
 * @test: a test that was done
 * @curve: a measured curve
 *
 * The curve of @test is taken whose axes are called as those of the measured one:
 * "strain" and "stress".
 *
 * Returns: how far that is from the measured one: the mean of the distances by the
 *   largest value that was measured, 0.1 for a tenth; %NAN when they have nothing in
 *   common
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_bench_compare (LrgSubstanceBench *self,
                                     LrgSubstanceTest  *test,
                                     LrgMeasuredCurve  *curve);

G_END_DECLS
