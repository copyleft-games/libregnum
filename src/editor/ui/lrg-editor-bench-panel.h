/* lrg-editor-bench-panel.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorBenchPanel: the test bench.  Choose or make a material, see at once what it
 * does (pulled, bent, dropped, struck, shot at, soaked, scratched), up to four side by
 * side and beside what was measured; change it by slider, by typing or by its curves;
 * compare all of them in a chart; and the switches of all parts of the material system.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../substance/lrg-substance-test.h"
#include "../../ui/lrg-container.h"
#include "lrg-editor-app.h"

G_BEGIN_DECLS

#define LRG_EDITOR_BENCH_PANEL_ID "bench"

/**
 * LrgEditorBenchPage:
 * @LRG_EDITOR_BENCH_PAGE_TESTS: the tests
 * @LRG_EDITOR_BENCH_PAGE_VALUES: all numbers of a material, to be changed
 * @LRG_EDITOR_BENCH_PAGE_CHART: two properties of all materials against each other
 * @LRG_EDITOR_BENCH_PAGE_SWITCHES: the parts of the material system
 * @LRG_EDITOR_BENCH_PAGE_SOFT: what is made of soft materials: cushions, rods, mattresses,
 *   hair, coats and people who are pushed.  Since: 0.39
 *
 * The pages of the test bench.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_EDITOR_BENCH_PAGE_TESTS,
	LRG_EDITOR_BENCH_PAGE_VALUES,
	LRG_EDITOR_BENCH_PAGE_CHART,
	LRG_EDITOR_BENCH_PAGE_SWITCHES,
	LRG_EDITOR_BENCH_PAGE_SOFT
} LrgEditorBenchPage;

LRG_AVAILABLE_IN_ALL
GType lrg_editor_bench_page_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_EDITOR_BENCH_PAGE (lrg_editor_bench_page_get_type ())

#define LRG_TYPE_EDITOR_BENCH_PANEL (lrg_editor_bench_panel_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEditorBenchPanel, lrg_editor_bench_panel, LRG, EDITOR_BENCH_PANEL, LrgContainer)

/**
 * lrg_editor_bench_panel_new:
 * @app: the editor application
 *
 * No material is read and nothing is tested before the panel is seen.
 *
 * Returns: (transfer full): the panel
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgEditorBenchPanel * lrg_editor_bench_panel_new (LrgEditorApp *app);

/**
 * lrg_editor_bench_panel_get_page:
 * @self: an #LrgEditorBenchPanel
 *
 * Returns: the page that is seen
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgEditorBenchPage lrg_editor_bench_panel_get_page (LrgEditorBenchPanel *self);

/**
 * lrg_editor_bench_panel_set_page:
 * @self: an #LrgEditorBenchPanel
 * @page: a page
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_editor_bench_panel_set_page (LrgEditorBenchPanel *self,
                                      LrgEditorBenchPage   page);

/**
 * lrg_editor_bench_panel_set_materials:
 * @self: an #LrgEditorBenchPanel
 * @names: (array zero-terminated=1): one to four names of materials
 * @error: return location for a #GError
 *
 * Puts them side by side; the first is the one whose values are shown.
 *
 * Returns: %FALSE with @error set, and nothing changed, when one is not there
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_bench_panel_set_materials (LrgEditorBenchPanel  *self,
                                               const gchar *const   *names,
                                               GError              **error);

/**
 * lrg_editor_bench_panel_list_materials:
 * @self: an #LrgEditorBenchPanel
 *
 * Returns: (transfer full) (array zero-terminated=1): those on the bench
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_editor_bench_panel_list_materials (LrgEditorBenchPanel *self);

/**
 * lrg_editor_bench_panel_set_test:
 * @self: an #LrgEditorBenchPanel
 * @kind: a test: "bend"
 * @error: return location for a #GError
 *
 * Returns: %FALSE with @error set when there is none
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_bench_panel_set_test (LrgEditorBenchPanel  *self,
                                          const gchar          *kind,
                                          GError              **error);

/**
 * lrg_editor_bench_panel_set_option:
 * @self: an #LrgEditorBenchPanel
 * @option: as for lrg_substance_bench_set()
 * @value: (nullable): as for lrg_substance_bench_set()
 * @error: return location for a #GError
 *
 * Returns: %FALSE with @error set when it makes no sense
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_bench_panel_set_option (LrgEditorBenchPanel  *self,
                                            const gchar          *option,
                                            const gchar          *value,
                                            GError              **error);

/**
 * lrg_editor_bench_panel_use_preset:
 * @self: an #LrgEditorBenchPanel
 * @preset: one of lrg_substance_test_list_presets() of the test that is chosen
 * @error: (nullable): return location for a #GError
 *
 * Puts the material of the preset on the bench and sets all options as it has them.
 *
 * Returns: %FALSE with @error set when there is no such preset
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_bench_panel_use_preset (LrgEditorBenchPanel  *self,
                                            const gchar          *preset,
                                            GError              **error);

/**
 * lrg_editor_bench_panel_get_result:
 * @self: an #LrgEditorBenchPanel
 * @place: which of the materials side by side, from 0
 *
 * Returns: (transfer none) (nullable): what came of the test that is shown, %NULL when
 *   it could not be done
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceTest * lrg_editor_bench_panel_get_result (LrgEditorBenchPanel *self,
                                                      guint                place);

/**
 * lrg_editor_bench_panel_make_like:
 * @self: an #LrgEditorBenchPanel
 * @title: what the new one is called: "Sea glass"
 * @error: return location for a #GError
 *
 * Writes a file of three lines for a material like the one whose values are shown, into
 * the folder materials/ of the project, and puts it beside that one.  Can be undone.
 *
 * Returns: (transfer full) (nullable): the path of the file, %NULL with @error set
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_editor_bench_panel_make_like (LrgEditorBenchPanel  *self,
                                          const gchar          *title,
                                          GError              **error);

/**
 * lrg_editor_bench_panel_set_value:
 * @self: an #LrgEditorBenchPanel
 * @property: a property
 * @value: (nullable): as in a file, "2.4 g/cm3"; %NULL takes its line out
 * @source: (nullable): where it is from; "guess" for a guess
 * @error: return location for a #GError
 *
 * Changes the material whose values are shown, in its file.  Can be undone.
 *
 * Returns: %FALSE with @error set when it makes no sense, or the material belongs to the
 *   engine
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_editor_bench_panel_set_value (LrgEditorBenchPanel  *self,
                                           const gchar          *property,
                                           const gchar          *value,
                                           const gchar          *source,
                                           GError              **error);

G_END_DECLS

#ifdef LRG_EDITOR_PANEL_INTERNAL
/* Shows the panel; @material: nullable, put on it.  For the older panels, which lead
 * here. */
G_GNUC_INTERNAL void editor_bench_panel_open (LrgEditorApp *app, LrgEditorBenchPage page, const gchar *material);
#endif
