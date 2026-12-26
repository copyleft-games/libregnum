/* lrg-substance-test.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSubstanceTest: what came of pulling, bending, dropping or shooting at a piece of a
 * material: numbers, curves, a picture of the piece and a sentence.
 *
 * A test is a function with a name.  The engine brings some; a game adds its own with
 * lrg_substance_test_register(), and editor, command line and reports show it at once.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../air/lrg-air-pulse.h"
#include "lrg-substance.h"

G_BEGIN_DECLS

typedef struct _LrgSubstanceBench LrgSubstanceBench;

#define LRG_TYPE_SUBSTANCE_TEST (lrg_substance_test_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSubstanceTest, lrg_substance_test, LRG, SUBSTANCE_TEST, GObject)

typedef struct _LrgSubstancePoint LrgSubstancePoint;

/**
 * LrgSubstancePoint:
 * @x: how far along
 * @y: what was measured there
 *
 * A point of a curve, both in the units of the curve.
 *
 * Since: 0.38
 */
struct _LrgSubstancePoint
{
	gdouble x;
	gdouble y;
};

LRG_AVAILABLE_IN_ALL
GType lrg_substance_point_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SUBSTANCE_POINT (lrg_substance_point_get_type ())

/**
 * LrgSubstanceRole:
 * @LRG_SUBSTANCE_ROLE_PIECE: the piece itself, in the colour of its material
 * @LRG_SUBSTANCE_ROLE_OTHER: what it stands on, is held by or is hit with
 * @LRG_SUBSTANCE_ROLE_OPEN: where nothing of it is left: a hole, a crater
 * @LRG_SUBSTANCE_ROLE_CRACK: a crack
 * @LRG_SUBSTANCE_ROLE_WATER: water, on it or in it
 * @LRG_SUBSTANCE_ROLE_FORCE: an arrow or a weight that pulls or presses
 * @LRG_SUBSTANCE_ROLE_BEFORE: how it was at first
 * @LRG_SUBSTANCE_ROLE_HOT: what glows or burns
 * @LRG_SUBSTANCE_ROLE_RUST: rust, rot, char
 *
 * What a shape of the picture of a test stands for; whoever draws it chooses the colour.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_SUBSTANCE_ROLE_PIECE,
	LRG_SUBSTANCE_ROLE_OTHER,
	LRG_SUBSTANCE_ROLE_OPEN,
	LRG_SUBSTANCE_ROLE_CRACK,
	LRG_SUBSTANCE_ROLE_WATER,
	LRG_SUBSTANCE_ROLE_FORCE,
	LRG_SUBSTANCE_ROLE_BEFORE,
	LRG_SUBSTANCE_ROLE_HOT,
	LRG_SUBSTANCE_ROLE_RUST
} LrgSubstanceRole;

LRG_AVAILABLE_IN_ALL
GType lrg_substance_role_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SUBSTANCE_ROLE (lrg_substance_role_get_type ())

/**
 * LrgSubstanceForm:
 * @LRG_SUBSTANCE_FORM_AREA: a filled shape without dents, its corners in turn
 * @LRG_SUBSTANCE_FORM_LINE: a line through its points, as thick as its size
 * @LRG_SUBSTANCE_FORM_BALL: a circle around its point, its size the radius
 * @LRG_SUBSTANCE_FORM_ARROW: from its first point to its second
 *
 * How the points of a shape are meant.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_SUBSTANCE_FORM_AREA,
	LRG_SUBSTANCE_FORM_LINE,
	LRG_SUBSTANCE_FORM_BALL,
	LRG_SUBSTANCE_FORM_ARROW
} LrgSubstanceForm;

LRG_AVAILABLE_IN_ALL
GType lrg_substance_form_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SUBSTANCE_FORM (lrg_substance_form_get_type ())

/* ---- what came of it ---- */

/**
 * lrg_substance_test_get_kind:
 * @self: an #LrgSubstanceTest
 *
 * Returns: the name of the test: "pull"
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_test_get_kind (LrgSubstanceTest *self);

/**
 * lrg_substance_test_get_substance:
 * @self: an #LrgSubstanceTest
 *
 * Returns: (transfer none): what was tested
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstance * lrg_substance_test_get_substance (LrgSubstanceTest *self);

/**
 * lrg_substance_test_get_sentence:
 * @self: an #LrgSubstanceTest
 *
 * Returns: what happened and why, for people: "Bent for good at 235 MPa; 20 mm would
 *   have held."
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_test_get_sentence (LrgSubstanceTest *self);

/**
 * lrg_substance_test_get_held:
 * @self: an #LrgSubstanceTest
 *
 * Returns: whether the piece came out of it as it went in; %FALSE when it stayed bent,
 *   dented, cracked or broke
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_test_get_held (LrgSubstanceTest *self);

/**
 * lrg_substance_test_get_number:
 * @self: an #LrgSubstanceTest
 * @name: one of lrg_substance_test_list_numbers()
 *
 * Returns: the number in SI units, %NAN when the test has none of that name or it is not
 *   known
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_test_get_number (LrgSubstanceTest *self,
                                       const gchar      *name);

/**
 * lrg_substance_test_list_numbers:
 * @self: an #LrgSubstanceTest
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of its numbers, the most
 *   telling one first
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_substance_test_list_numbers (LrgSubstanceTest *self);

/**
 * lrg_substance_test_describe_number:
 * @self: an #LrgSubstanceTest
 * @name: one of its numbers
 * @out_unit: (out) (optional) (transfer none): the unit of
 *   lrg_substance_test_get_number()
 * @out_meaning: (out) (optional) (transfer none): what it is, for people
 *
 * Returns: (transfer full) (nullable): the number as people write it, "235 MPa"; %NULL
 *   when there is none of that name
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_substance_test_describe_number (LrgSubstanceTest  *self,
                                            const gchar       *name,
                                            const gchar      **out_unit,
                                            const gchar      **out_meaning);

/**
 * lrg_substance_test_get_n_curves:
 * @self: an #LrgSubstanceTest
 *
 * Returns: how many curves it has
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_substance_test_get_n_curves (LrgSubstanceTest *self);

/**
 * lrg_substance_test_get_curve:
 * @self: an #LrgSubstanceTest
 * @curve: which one, from 0
 * @out_n_points: (out): how many points
 *
 * Returns: (transfer none) (array length=out_n_points) (nullable): its points, in SI
 *   units; valid as long as @self
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const LrgSubstancePoint * lrg_substance_test_get_curve (LrgSubstanceTest *self,
                                                        guint             curve,
                                                        guint            *out_n_points);

/**
 * lrg_substance_test_describe_curve:
 * @self: an #LrgSubstanceTest
 * @curve: which one, from 0
 * @out_x: (out) (optional) (transfer none): what goes along, "strain"
 * @out_x_unit: (out) (optional) (transfer none): its unit
 * @out_y: (out) (optional) (transfer none): what goes up, "stress"
 * @out_y_unit: (out) (optional) (transfer none): its unit
 *
 * Returns: (nullable): the name of the curve, %NULL when there is none
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_test_describe_curve (LrgSubstanceTest  *self,
                                                 guint              curve,
                                                 const gchar      **out_x,
                                                 const gchar      **out_x_unit,
                                                 const gchar      **out_y,
                                                 const gchar      **out_y_unit);

/**
 * lrg_substance_test_read_curve:
 * @self: an #LrgSubstanceTest
 * @curve: which one, from 0
 * @x: how far along
 *
 * Returns: the curve at @x, straight between its points; %NAN outside them
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_test_read_curve (LrgSubstanceTest *self,
                                       guint             curve,
                                       gdouble           x);

/**
 * lrg_substance_test_get_n_marks:
 * @self: an #LrgSubstanceTest
 *
 * Returns: how many spots of its curves have a name
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_substance_test_get_n_marks (LrgSubstanceTest *self);

/**
 * lrg_substance_test_get_mark:
 * @self: an #LrgSubstanceTest
 * @mark: which one, from 0
 * @out_curve: (out) (optional): of which curve
 * @out_x: (out) (optional): where along it
 * @out_y: (out) (optional): how high
 *
 * Returns: (nullable): what is there: "bends for good"
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_test_get_mark (LrgSubstanceTest *self,
                                           guint             mark,
                                           guint            *out_curve,
                                           gdouble          *out_x,
                                           gdouble          *out_y);

/**
 * lrg_substance_test_get_sound:
 * @self: an #LrgSubstanceTest
 *
 * Returns: (transfer none) (nullable): what is heard 1 m away, %NULL when the test makes
 *   no sound
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgAirPulse * lrg_substance_test_get_sound (LrgSubstanceTest *self);

/**
 * lrg_substance_test_save_sound:
 * @self: an #LrgSubstanceTest with a sound
 * @path: (type filename): a file, ".wav"
 * @loudest: 0 to 1: how loud its loudest sample is in the file; 0 keeps the pressure:
 *   1 is then 20 Pa, 120 dB
 * @error: return location for a #GError
 *
 * Returns: %FALSE with @error set when there is no sound or no file could be written
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_test_save_sound (LrgSubstanceTest  *self,
                                        const gchar       *path,
                                        gdouble            loudest,
                                        GError           **error);

/**
 * lrg_substance_test_to_json:
 * @self: an #LrgSubstanceTest
 * @points: most points of a curve; 0 for no curves
 *
 * Returns: (transfer full): all of it but picture and sound, as a JSON text
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_substance_test_to_json (LrgSubstanceTest *self,
                                    guint             points);

/* ---- the picture ---- */

/**
 * lrg_substance_test_get_n_frames:
 * @self: an #LrgSubstanceTest
 *
 * The picture of a test is a cut through the piece, in metres, y upwards; several
 * frames show how it went.
 *
 * Returns: how many frames there are
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_substance_test_get_n_frames (LrgSubstanceTest *self);

/**
 * lrg_substance_test_get_frame:
 * @self: an #LrgSubstanceTest
 * @frame: which one, from 0
 * @out_at: (out) (optional): where on its first curve that is, along
 *
 * Returns: how many shapes the frame has
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_substance_test_get_frame (LrgSubstanceTest *self,
                                    guint             frame,
                                    gdouble          *out_at);

/**
 * lrg_substance_test_get_shape:
 * @self: an #LrgSubstanceTest
 * @frame: which frame, from 0
 * @shape: which shape of it, from 0; later ones lie on top
 * @out_role: (out) (optional): what it stands for
 * @out_form: (out) (optional): how its points are meant
 * @out_size: (out) (optional): m, of a line or a ball
 * @out_level: (out) (optional): 0 to 1, how much of it there is: how wet, how hot
 * @out_n_points: (out): how many points
 *
 * Returns: (transfer none) (array length=out_n_points) (nullable): its points
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const LrgSubstancePoint * lrg_substance_test_get_shape (LrgSubstanceTest *self,
                                                        guint             frame,
                                                        guint             shape,
                                                        LrgSubstanceRole *out_role,
                                                        LrgSubstanceForm *out_form,
                                                        gdouble          *out_size,
                                                        gdouble          *out_level,
                                                        guint            *out_n_points);

/**
 * lrg_substance_test_get_bounds:
 * @self: an #LrgSubstanceTest
 * @out_low: (out caller-allocates): the lower left corner of all frames
 * @out_high: (out caller-allocates): the upper right one
 *
 * Returns: %FALSE when it has no picture
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_test_get_bounds (LrgSubstanceTest  *self,
                                        LrgSubstancePoint *out_low,
                                        LrgSubstancePoint *out_high);

/**
 * lrg_substance_test_get_note:
 * @self: an #LrgSubstanceTest
 *
 * Returns: (nullable): what has to be known of the picture: "bent 20 times as far as in
 *   life"
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_test_get_note (LrgSubstanceTest *self);

/* ---- for whoever writes a test ---- */

/**
 * lrg_substance_test_new:
 * @kind: a name
 * @substance: what is tested
 *
 * An empty result, to be filled.  A function given to lrg_substance_test_register() gets
 * one and needs not make it.
 *
 * Returns: (transfer full): a new #LrgSubstanceTest
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceTest * lrg_substance_test_new (const gchar  *kind,
                                           LrgSubstance *substance);

/**
 * lrg_substance_test_set_sentence:
 * @self: an #LrgSubstanceTest
 * @sentence: what happened and why
 * @held: whether the piece came out of it as it went in
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_test_set_sentence (LrgSubstanceTest *self,
                                      const gchar      *sentence,
                                      gboolean          held);

/**
 * lrg_substance_test_add_number:
 * @self: an #LrgSubstanceTest
 * @name: lower case, with dashes
 * @value: in @unit; %NAN for "not known"
 * @unit: (nullable): a unit as in material files, %NULL for a plain number
 * @meaning: a few words for people
 *
 * Adds a number, or changes the one of that name.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_test_add_number (LrgSubstanceTest *self,
                                    const gchar      *name,
                                    gdouble           value,
                                    const gchar      *unit,
                                    const gchar      *meaning);

/**
 * lrg_substance_test_add_curve:
 * @self: an #LrgSubstanceTest
 * @name: a few words for people
 * @x: what goes along, "strain"
 * @x_unit: (nullable): its unit
 * @y: what goes up, "stress"
 * @y_unit: (nullable): its unit
 *
 * Returns: its number, for lrg_substance_test_add_point()
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_substance_test_add_curve (LrgSubstanceTest *self,
                                    const gchar      *name,
                                    const gchar      *x,
                                    const gchar      *x_unit,
                                    const gchar      *y,
                                    const gchar      *y_unit);

/**
 * lrg_substance_test_add_point:
 * @self: an #LrgSubstanceTest
 * @curve: a curve
 * @x: how far along
 * @y: how high
 *
 * What is no number is left out.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_test_add_point (LrgSubstanceTest *self,
                                   guint             curve,
                                   gdouble           x,
                                   gdouble           y);

/**
 * lrg_substance_test_add_mark:
 * @self: an #LrgSubstanceTest
 * @curve: a curve
 * @x: how far along
 * @y: how high
 * @text: two or three words: "breaks"
 *
 * Names a spot of a curve.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_test_add_mark (LrgSubstanceTest *self,
                                  guint             curve,
                                  gdouble           x,
                                  gdouble           y,
                                  const gchar      *text);

/**
 * lrg_substance_test_begin_frame:
 * @self: an #LrgSubstanceTest
 * @at: where on the first curve this is, along
 *
 * Begins another frame of the picture; 256 at most.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_test_begin_frame (LrgSubstanceTest *self,
                                     gdouble           at);

/**
 * lrg_substance_test_add_shape:
 * @self: an #LrgSubstanceTest
 * @role: what it stands for
 * @form: how its points are meant
 * @points: (array length=n_points): in metres, y upwards
 * @n_points: how many
 * @size: m: how thick a line, the radius of a ball
 * @level: 0 to 1, how much of it there is
 *
 * Adds a shape to the frame that was begun last.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_test_add_shape (LrgSubstanceTest        *self,
                                   LrgSubstanceRole         role,
                                   LrgSubstanceForm         form,
                                   const LrgSubstancePoint *points,
                                   guint                    n_points,
                                   gdouble                  size,
                                   gdouble                  level);

/**
 * lrg_substance_test_set_note:
 * @self: an #LrgSubstanceTest
 * @note: (nullable): what has to be known of the picture
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_test_set_note (LrgSubstanceTest *self,
                                  const gchar      *note);

/**
 * lrg_substance_test_set_sound:
 * @self: an #LrgSubstanceTest
 * @sound: (nullable): what is heard 1 m away
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_test_set_sound (LrgSubstanceTest *self,
                                   LrgAirPulse      *sound);

/* ---- the tests there are ---- */

/**
 * LrgSubstanceTestFunc:
 * @bench: how it is to be tested: lrg_substance_bench_get_number()
 * @substance: what
 * @result: an empty result, to be filled
 * @user_data: data
 * @error: return location for a #GError
 *
 * A test.  It does not change @substance, and gives the same for the same.
 *
 * Returns: %FALSE with @error set when that cannot be tested: "it has no hardness"
 *
 * Since: 0.38
 */
typedef gboolean (*LrgSubstanceTestFunc) (LrgSubstanceBench  *bench,
                                          LrgSubstance       *substance,
                                          LrgSubstanceTest   *result,
                                          gpointer            user_data,
                                          GError            **error);

/**
 * lrg_substance_test_register:
 * @kind: a name: lower case, digits and dashes
 * @title: two or three words for people: "Pull it"
 * @meaning: a sentence: what is done to the piece
 * @func: (scope notified) (closure user_data) (destroy destroy): does it
 * @user_data: given to @func
 * @destroy: (nullable): frees @user_data
 *
 * Adds a test, or replaces the one of that name; its options stay.  Main thread only, as
 * all of the bench.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_test_register (const gchar          *kind,
                                  const gchar          *title,
                                  const gchar          *meaning,
                                  LrgSubstanceTestFunc  func,
                                  gpointer              user_data,
                                  GDestroyNotify        destroy);

/**
 * lrg_substance_test_unregister:
 * @kind: a name
 *
 * Takes a test away, one of the engine too.
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_test_unregister (const gchar *kind);

/**
 * lrg_substance_test_register_option:
 * @kind: a test, registered before
 * @option: a name: lower case, digits and dashes
 * @unit: (nullable): of a bare number, %NULL for a plain number
 * @value: what it is when nobody says anything
 * @from: the least that makes sense
 * @to: the most
 * @meaning: a few words for people
 *
 * Says what of a test can be changed.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_test_register_option (const gchar *kind,
                                         const gchar *option,
                                         const gchar *unit,
                                         gdouble      value,
                                         gdouble      from,
                                         gdouble      to,
                                         const gchar *meaning);

/**
 * lrg_substance_test_register_word:
 * @kind: a test, registered before
 * @option: a name: lower case, digits and dashes
 * @value: what it is when nobody says anything
 * @choices: (nullable): what it can be, with blanks between; %NULL for the name of any
 *   material
 * @meaning: a few words for people
 *
 * The same for a word: what it is dropped on, which bullet.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_test_register_word (const gchar *kind,
                                       const gchar *option,
                                       const gchar *value,
                                       const gchar *choices,
                                       const gchar *meaning);

/**
 * lrg_substance_test_list_kinds:
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of all tests of a piece of
 *   material, in the order they were registered; those of another group, such as "soft", are
 *   in lrg_substance_test_list_group()
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_substance_test_list_kinds (void);

/**
 * lrg_substance_test_set_group:
 * @kind: a test that was registered
 * @group: "material", which every test is of at first: it is in reports and in the search for
 *   guesses, and tried with every material; "soft" for things that are made of one: pillows,
 *   rods, hair, coats and people; or another name
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_test_set_group (const gchar *kind,
                                   const gchar *group);

/**
 * lrg_substance_test_get_group:
 * @kind: a test
 *
 * Returns: (transfer none) (nullable): its group, %NULL when there is no such test
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_test_get_group (const gchar *kind);

/**
 * lrg_substance_test_list_group:
 * @group: (nullable): a group, or %NULL for the tests of all
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of its tests, in the order
 *   they were registered
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_substance_test_list_group (const gchar *group);

/**
 * lrg_substance_test_register_preset:
 * @kind: a test that was registered
 * @preset: what it is, for people: "Pillow of down, 600 g"
 * @material: the name of the material it is for
 * @settings: options and what they are set to: "mass=600 g; shape=pillow"
 *
 * Something to begin with.  One of the same name is replaced.
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_test_register_preset (const gchar *kind,
                                         const gchar *preset,
                                         const gchar *material,
                                         const gchar *settings);

/**
 * lrg_substance_test_list_presets:
 * @kind: a test
 *
 * Returns: (transfer full) (array zero-terminated=1): what there is to begin with
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_substance_test_list_presets (const gchar *kind);

/**
 * lrg_substance_test_describe_preset:
 * @kind: a test
 * @preset: one of its presets, in any case of letters
 * @out_material: (out) (optional) (nullable) (transfer none): the material it is for
 *
 * Returns: (transfer none) (nullable): its settings, %NULL when there is no such preset
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_test_describe_preset (const gchar  *kind,
                                                  const gchar  *preset,
                                                  const gchar **out_material);

/**
 * lrg_substance_test_describe_kind:
 * @kind: a test
 * @out_meaning: (out) (optional) (transfer none): what is done to the piece
 *
 * Returns: (transfer none) (nullable): its title, %NULL when there is none
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_test_describe_kind (const gchar  *kind,
                                                const gchar **out_meaning);

/**
 * lrg_substance_test_list_options:
 * @kind: a test
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of its options
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_substance_test_list_options (const gchar *kind);

/**
 * lrg_substance_test_describe_option:
 * @kind: a test
 * @option: one of its options
 * @out_unit: (out) (optional) (nullable) (transfer none): its unit; %NULL for a word
 * @out_from: (out) (optional): the least that makes sense
 * @out_to: (out) (optional): the most
 * @out_choices: (out) (optional) (nullable) (transfer none): of a word: what it can be,
 *   with blanks between; %NULL for the name of any material
 *
 * Returns: (transfer none) (nullable): what it means, %NULL when there is none
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_test_describe_option (const gchar  *kind,
                                                  const gchar  *option,
                                                  const gchar **out_unit,
                                                  gdouble      *out_from,
                                                  gdouble      *out_to,
                                                  const gchar **out_choices);

G_END_DECLS
