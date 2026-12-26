/* lrg-substance-test.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSubstanceTest: what came of a test, and the tests there are.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <json-glib/json-glib.h>

#include "lrg-substance-bench-private.h"
#include "lrg-substance-private.h"
#include "../audio/lrg-audio-encoder.h"

#define MOST_FRAMES (256u)
#define MOST_SHAPES (512u)         /* of a frame */
#define MOST_POINTS (100000u)      /* of a curve */

typedef struct
{
	gchar   *name;
	gchar   *unit;
	gchar   *meaning;
	gdouble  value;
} Number;

typedef struct
{
	gchar  *name;
	gchar  *x;
	gchar  *x_unit;
	gchar  *y;
	gchar  *y_unit;
	GArray *points;             /* LrgSubstancePoint */
} Curve;

typedef struct
{
	guint   curve;
	gdouble x;
	gdouble y;
	gchar  *text;
} Mark;

typedef struct
{
	LrgSubstanceRole role;
	LrgSubstanceForm form;
	gdouble          size;
	gdouble          level;
	guint            first;     /* of the points of the test */
	guint            n;
} Shape;

typedef struct
{
	gdouble at;
	guint   first;              /* of the shapes of the test */
	guint   n;
} Frame;

struct _LrgSubstanceTest
{
	GObject       parent_instance;

	gchar        *kind;
	LrgSubstance *substance;
	gchar        *sentence;
	gchar        *note;
	gboolean      held;
	GPtrArray    *numbers;      /* Number */
	GPtrArray    *curves;       /* Curve */
	GPtrArray    *marks;        /* Mark */
	GArray       *frames;       /* Frame */
	GArray       *shapes;       /* Shape */
	GArray       *points;       /* LrgSubstancePoint, of the shapes */
	LrgAirPulse  *sound;
};

G_DEFINE_FINAL_TYPE (LrgSubstanceTest, lrg_substance_test, G_TYPE_OBJECT)

static LrgSubstancePoint *
point_copy (LrgSubstancePoint *self)
{
	return g_memdup2 (self, sizeof *self);
}

G_DEFINE_BOXED_TYPE (LrgSubstancePoint, lrg_substance_point, point_copy, g_free)

GType
lrg_substance_role_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SUBSTANCE_ROLE_PIECE, "LRG_SUBSTANCE_ROLE_PIECE", "piece" },
			{ LRG_SUBSTANCE_ROLE_OTHER, "LRG_SUBSTANCE_ROLE_OTHER", "other" },
			{ LRG_SUBSTANCE_ROLE_OPEN, "LRG_SUBSTANCE_ROLE_OPEN", "open" },
			{ LRG_SUBSTANCE_ROLE_CRACK, "LRG_SUBSTANCE_ROLE_CRACK", "crack" },
			{ LRG_SUBSTANCE_ROLE_WATER, "LRG_SUBSTANCE_ROLE_WATER", "water" },
			{ LRG_SUBSTANCE_ROLE_FORCE, "LRG_SUBSTANCE_ROLE_FORCE", "force" },
			{ LRG_SUBSTANCE_ROLE_BEFORE, "LRG_SUBSTANCE_ROLE_BEFORE", "before" },
			{ LRG_SUBSTANCE_ROLE_HOT, "LRG_SUBSTANCE_ROLE_HOT", "hot" },
			{ LRG_SUBSTANCE_ROLE_RUST, "LRG_SUBSTANCE_ROLE_RUST", "rust" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSubstanceRole", values));
	}
	return type;
}

GType
lrg_substance_form_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SUBSTANCE_FORM_AREA, "LRG_SUBSTANCE_FORM_AREA", "area" },
			{ LRG_SUBSTANCE_FORM_LINE, "LRG_SUBSTANCE_FORM_LINE", "line" },
			{ LRG_SUBSTANCE_FORM_BALL, "LRG_SUBSTANCE_FORM_BALL", "ball" },
			{ LRG_SUBSTANCE_FORM_ARROW, "LRG_SUBSTANCE_FORM_ARROW", "arrow" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSubstanceForm", values));
	}
	return type;
}

static void
number_free (gpointer data)
{
	Number *self = data;

	g_free (self->name);
	g_free (self->unit);
	g_free (self->meaning);
	g_free (self);
}

static void
curve_free (gpointer data)
{
	Curve *self = data;

	g_free (self->name);
	g_free (self->x);
	g_free (self->x_unit);
	g_free (self->y);
	g_free (self->y_unit);
	g_array_unref (self->points);
	g_free (self);
}

static void
mark_free (gpointer data)
{
	g_free (((Mark *) data)->text);
	g_free (data);
}

static void
lrg_substance_test_finalize (GObject *object)
{
	LrgSubstanceTest *self = LRG_SUBSTANCE_TEST (object);

	g_free (self->kind);
	g_free (self->sentence);
	g_free (self->note);
	g_clear_object (&self->substance);
	g_ptr_array_unref (self->numbers);
	g_ptr_array_unref (self->curves);
	g_ptr_array_unref (self->marks);
	g_array_unref (self->frames);
	g_array_unref (self->shapes);
	g_array_unref (self->points);
	g_clear_pointer (&self->sound, lrg_air_pulse_unref);
	G_OBJECT_CLASS (lrg_substance_test_parent_class)->finalize (object);
}

static void
lrg_substance_test_class_init (LrgSubstanceTestClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_substance_test_finalize;
}

static void
lrg_substance_test_init (LrgSubstanceTest *self)
{
	self->held = TRUE;
	self->sentence = g_strdup ("");
	self->numbers = g_ptr_array_new_with_free_func (number_free);
	self->curves = g_ptr_array_new_with_free_func (curve_free);
	self->marks = g_ptr_array_new_with_free_func (mark_free);
	self->frames = g_array_new (FALSE, TRUE, sizeof (Frame));
	self->shapes = g_array_new (FALSE, TRUE, sizeof (Shape));
	self->points = g_array_new (FALSE, TRUE, sizeof (LrgSubstancePoint));
}

/* ==========================================================================
 * Filling it
 * ========================================================================== */

LrgSubstanceTest *
lrg_substance_test_new (const gchar  *kind,
                        LrgSubstance *substance)
{
	LrgSubstanceTest *self;

	g_return_val_if_fail (kind != NULL, NULL);
	g_return_val_if_fail (LRG_IS_SUBSTANCE (substance), NULL);
	self = g_object_new (LRG_TYPE_SUBSTANCE_TEST, NULL);
	self->kind = g_strdup (kind);
	self->substance = g_object_ref (substance);
	return self;
}

void
lrg_substance_test_set_sentence (LrgSubstanceTest *self,
                                 const gchar      *sentence,
                                 gboolean          held)
{
	g_return_if_fail (LRG_IS_SUBSTANCE_TEST (self));
	g_set_str (&self->sentence, sentence != NULL ? sentence : "");
	self->held = held;
}

static Number *
find_number (LrgSubstanceTest *self,
             const gchar      *name)
{
	guint i;

	for (i = 0; i < self->numbers->len; i++)
	{
		Number *each = g_ptr_array_index (self->numbers, i);

		if (strcmp (each->name, name) == 0)
			return each;
	}
	return NULL;
}

void
lrg_substance_test_add_number (LrgSubstanceTest *self,
                               const gchar      *name,
                               gdouble           value,
                               const gchar      *unit,
                               const gchar      *meaning)
{
	Number *number;

	g_return_if_fail (LRG_IS_SUBSTANCE_TEST (self));
	g_return_if_fail (_lrg_substance_name_is_good (name));
	number = find_number (self, name);
	if (number == NULL)
	{
		number = g_new0 (Number, 1);
		number->name = g_strdup (name);
		g_ptr_array_add (self->numbers, number);
	}
	number->value = value;
	g_set_str (&number->unit, unit != NULL && *unit != '\0' ? unit : "1");
	g_set_str (&number->meaning, meaning != NULL ? meaning : "");
}

static Curve *
get_curve (LrgSubstanceTest *self,
           guint             curve)
{
	return curve < self->curves->len ? g_ptr_array_index (self->curves, curve) : NULL;
}

guint
lrg_substance_test_add_curve (LrgSubstanceTest *self,
                              const gchar      *name,
                              const gchar      *x,
                              const gchar      *x_unit,
                              const gchar      *y,
                              const gchar      *y_unit)
{
	Curve *curve;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), 0);
	g_return_val_if_fail (name != NULL && x != NULL && y != NULL, 0);
	curve = g_new0 (Curve, 1);
	curve->name = g_strdup (name);
	curve->x = g_strdup (x);
	curve->x_unit = g_strdup (x_unit != NULL && *x_unit != '\0' ? x_unit : "1");
	curve->y = g_strdup (y);
	curve->y_unit = g_strdup (y_unit != NULL && *y_unit != '\0' ? y_unit : "1");
	curve->points = g_array_new (FALSE, FALSE, sizeof (LrgSubstancePoint));
	g_ptr_array_add (self->curves, curve);
	return self->curves->len - 1;
}

void
lrg_substance_test_add_point (LrgSubstanceTest *self,
                              guint             curve,
                              gdouble           x,
                              gdouble           y)
{
	Curve            *c;
	LrgSubstancePoint point;

	g_return_if_fail (LRG_IS_SUBSTANCE_TEST (self));
	c = get_curve (self, curve);
	g_return_if_fail (c != NULL);
	if (!isfinite (x) || !isfinite (y) || c->points->len >= MOST_POINTS)
		return;
	point.x = x;
	point.y = y;
	g_array_append_val (c->points, point);
}

void
lrg_substance_test_add_mark (LrgSubstanceTest *self,
                             guint             curve,
                             gdouble           x,
                             gdouble           y,
                             const gchar      *text)
{
	Mark *mark;

	g_return_if_fail (LRG_IS_SUBSTANCE_TEST (self));
	g_return_if_fail (curve < self->curves->len && text != NULL);
	if (!isfinite (x) || !isfinite (y))
		return;
	mark = g_new0 (Mark, 1);
	mark->curve = curve;
	mark->x = x;
	mark->y = y;
	mark->text = g_strdup (text);
	g_ptr_array_add (self->marks, mark);
}

void
lrg_substance_test_begin_frame (LrgSubstanceTest *self,
                                gdouble           at)
{
	Frame frame = { 0 };

	g_return_if_fail (LRG_IS_SUBSTANCE_TEST (self));
	if (self->frames->len >= MOST_FRAMES)
		return;
	frame.at = isfinite (at) ? at : 0.0;
	frame.first = self->shapes->len;
	g_array_append_val (self->frames, frame);
}

void
lrg_substance_test_add_shape (LrgSubstanceTest        *self,
                              LrgSubstanceRole         role,
                              LrgSubstanceForm         form,
                              const LrgSubstancePoint *points,
                              guint                    n_points,
                              gdouble                  size,
                              gdouble                  level)
{
	Shape  shape = { 0 };
	Frame *frame;
	guint  i;

	g_return_if_fail (LRG_IS_SUBSTANCE_TEST (self));
	g_return_if_fail (points != NULL || n_points == 0);
	if (self->frames->len == 0 || n_points == 0)
		return;
	frame = &g_array_index (self->frames, Frame, self->frames->len - 1);
	if (frame->n >= MOST_SHAPES || n_points > 4096)
		return;
	for (i = 0; i < n_points; i++)
		if (!isfinite (points[i].x) || !isfinite (points[i].y))
			return;
	shape.role = role;
	shape.form = form;
	shape.size = isfinite (size) ? MAX (size, 0.0) : 0.0;
	shape.level = isfinite (level) ? CLAMP (level, 0.0, 1.0) : 0.0;
	shape.first = self->points->len;
	shape.n = n_points;
	g_array_append_vals (self->points, points, n_points);
	g_array_append_val (self->shapes, shape);
	frame->n++;
}

void
lrg_substance_test_set_note (LrgSubstanceTest *self,
                             const gchar      *note)
{
	g_return_if_fail (LRG_IS_SUBSTANCE_TEST (self));
	g_set_str (&self->note, note);
}

void
lrg_substance_test_set_sound (LrgSubstanceTest *self,
                              LrgAirPulse      *sound)
{
	g_return_if_fail (LRG_IS_SUBSTANCE_TEST (self));
	if (sound != NULL)
		lrg_air_pulse_ref (sound);
	g_clear_pointer (&self->sound, lrg_air_pulse_unref);
	self->sound = sound;
}

/* ==========================================================================
 * Reading it
 * ========================================================================== */

const gchar *
lrg_substance_test_get_kind (LrgSubstanceTest *self)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), NULL);
	return self->kind;
}

LrgSubstance *
lrg_substance_test_get_substance (LrgSubstanceTest *self)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), NULL);
	return self->substance;
}

const gchar *
lrg_substance_test_get_sentence (LrgSubstanceTest *self)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), NULL);
	return self->sentence;
}

gboolean
lrg_substance_test_get_held (LrgSubstanceTest *self)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), FALSE);
	return self->held;
}

const gchar *
lrg_substance_test_get_note (LrgSubstanceTest *self)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), NULL);
	return self->note;
}

LrgAirPulse *
lrg_substance_test_get_sound (LrgSubstanceTest *self)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), NULL);
	return self->sound;
}

gdouble
lrg_substance_test_get_number (LrgSubstanceTest *self,
                               const gchar      *name)
{
	Number *number;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), NAN);
	g_return_val_if_fail (name != NULL, NAN);
	number = find_number (self, name);
	return number != NULL ? number->value : NAN;
}

gchar **
lrg_substance_test_list_numbers (LrgSubstanceTest *self)
{
	gchar **names;
	guint   i;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), NULL);
	names = g_new0 (gchar *, self->numbers->len + 1u);
	for (i = 0; i < self->numbers->len; i++)
		names[i] = g_strdup (((Number *) g_ptr_array_index (self->numbers, i))->name);
	return names;
}

gchar *
lrg_substance_test_describe_number (LrgSubstanceTest  *self,
                                    const gchar       *name,
                                    const gchar      **out_unit,
                                    const gchar      **out_meaning)
{
	Number *number;

	if (out_unit != NULL)
		*out_unit = NULL;
	if (out_meaning != NULL)
		*out_meaning = NULL;
	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), NULL);
	g_return_val_if_fail (name != NULL, NULL);
	number = find_number (self, name);
	if (number == NULL)
		return NULL;
	if (out_unit != NULL)
		*out_unit = number->unit;
	if (out_meaning != NULL)
		*out_meaning = number->meaning;
	return _lrg_substance_say (number->value, number->unit);
}

guint
lrg_substance_test_get_n_curves (LrgSubstanceTest *self)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), 0);
	return self->curves->len;
}

const LrgSubstancePoint *
lrg_substance_test_get_curve (LrgSubstanceTest *self,
                              guint             curve,
                              guint            *out_n_points)
{
	Curve *c;

	g_return_val_if_fail (out_n_points != NULL, NULL);
	*out_n_points = 0;
	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), NULL);
	c = get_curve (self, curve);
	if (c == NULL)
		return NULL;
	*out_n_points = c->points->len;
	return (const LrgSubstancePoint *) (gpointer) c->points->data;
}

const gchar *
lrg_substance_test_describe_curve (LrgSubstanceTest  *self,
                                   guint              curve,
                                   const gchar      **out_x,
                                   const gchar      **out_x_unit,
                                   const gchar      **out_y,
                                   const gchar      **out_y_unit)
{
	Curve *c;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), NULL);
	c = get_curve (self, curve);
	if (out_x != NULL)
		*out_x = c != NULL ? c->x : NULL;
	if (out_x_unit != NULL)
		*out_x_unit = c != NULL ? c->x_unit : NULL;
	if (out_y != NULL)
		*out_y = c != NULL ? c->y : NULL;
	if (out_y_unit != NULL)
		*out_y_unit = c != NULL ? c->y_unit : NULL;
	return c != NULL ? c->name : NULL;
}

gdouble
_lrg_substance_points_read (const LrgSubstancePoint *points,
                            guint                    n,
                            gdouble                  x)
{
	guint i;

	for (i = 0; i + 1 < n; i++)
	{
		const LrgSubstancePoint a = points[i];
		const LrgSubstancePoint b = points[i + 1];

		if (x < MIN (a.x, b.x) || x > MAX (a.x, b.x))
			continue;
		return a.x == b.x ? a.y : a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x);
	}
	return n == 1 && points[0].x == x ? points[0].y : NAN;
}

gdouble
lrg_substance_test_read_curve (LrgSubstanceTest *self,
                               guint             curve,
                               gdouble           x)
{
	Curve *c;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), NAN);
	c = get_curve (self, curve);
	if (c == NULL || !isfinite (x))
		return NAN;
	return _lrg_substance_points_read ((const LrgSubstancePoint *) (gpointer) c->points->data, c->points->len, x);
}

guint
lrg_substance_test_get_n_marks (LrgSubstanceTest *self)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), 0);
	return self->marks->len;
}

const gchar *
lrg_substance_test_get_mark (LrgSubstanceTest *self,
                             guint             mark,
                             guint            *out_curve,
                             gdouble          *out_x,
                             gdouble          *out_y)
{
	const Mark *m;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), NULL);
	m = mark < self->marks->len ? g_ptr_array_index (self->marks, mark) : NULL;
	if (out_curve != NULL)
		*out_curve = m != NULL ? m->curve : 0;
	if (out_x != NULL)
		*out_x = m != NULL ? m->x : 0.0;
	if (out_y != NULL)
		*out_y = m != NULL ? m->y : 0.0;
	return m != NULL ? m->text : NULL;
}

guint
lrg_substance_test_get_n_frames (LrgSubstanceTest *self)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), 0);
	return self->frames->len;
}

guint
lrg_substance_test_get_frame (LrgSubstanceTest *self,
                              guint             frame,
                              gdouble          *out_at)
{
	const Frame *f;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), 0);
	f = frame < self->frames->len ? &g_array_index (self->frames, Frame, frame) : NULL;
	if (out_at != NULL)
		*out_at = f != NULL ? f->at : 0.0;
	return f != NULL ? f->n : 0;
}

const LrgSubstancePoint *
lrg_substance_test_get_shape (LrgSubstanceTest *self,
                              guint             frame,
                              guint             shape,
                              LrgSubstanceRole *out_role,
                              LrgSubstanceForm *out_form,
                              gdouble          *out_size,
                              gdouble          *out_level,
                              guint            *out_n_points)
{
	const Frame *f;
	const Shape *s;

	g_return_val_if_fail (out_n_points != NULL, NULL);
	*out_n_points = 0;
	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), NULL);
	f = frame < self->frames->len ? &g_array_index (self->frames, Frame, frame) : NULL;
	if (f == NULL || shape >= f->n)
		return NULL;
	s = &g_array_index (self->shapes, Shape, f->first + shape);
	if (out_role != NULL)
		*out_role = s->role;
	if (out_form != NULL)
		*out_form = s->form;
	if (out_size != NULL)
		*out_size = s->size;
	if (out_level != NULL)
		*out_level = s->level;
	*out_n_points = s->n;
	return &g_array_index (self->points, LrgSubstancePoint, s->first);
}

gboolean
lrg_substance_test_get_bounds (LrgSubstanceTest  *self,
                               LrgSubstancePoint *out_low,
                               LrgSubstancePoint *out_high)
{
	guint i;
	guint k;

	g_return_val_if_fail (out_low != NULL && out_high != NULL, FALSE);
	out_low->x = out_low->y = 0.0;
	out_high->x = out_high->y = 0.0;
	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), FALSE);
	if (self->points->len == 0)
		return FALSE;
	out_low->x = out_low->y = HUGE_VAL;
	out_high->x = out_high->y = -HUGE_VAL;
	for (i = 0; i < self->shapes->len; i++)
	{
		const Shape  *s = &g_array_index (self->shapes, Shape, i);
		const gdouble wide = s->form == LRG_SUBSTANCE_FORM_BALL ? s->size : s->form == LRG_SUBSTANCE_FORM_LINE ? 0.5 * s->size : 0.0;

		for (k = 0; k < s->n; k++)
		{
			const LrgSubstancePoint p = g_array_index (self->points, LrgSubstancePoint, s->first + k);

			out_low->x = MIN (out_low->x, p.x - wide);
			out_low->y = MIN (out_low->y, p.y - wide);
			out_high->x = MAX (out_high->x, p.x + wide);
			out_high->y = MAX (out_high->y, p.y + wide);
		}
	}
	return TRUE;
}

/* ==========================================================================
 * Handing it on
 * ========================================================================== */

gboolean
lrg_substance_test_save_sound (LrgSubstanceTest  *self,
                               const gchar       *path,
                               gdouble            loudest,
                               GError           **error)
{
	g_autofree gfloat *scaled = NULL;
	g_autoptr(GError)  local = NULL;
	const gfloat      *samples;
	gdouble            most = 0.0;
	gdouble            scale;
	guint              n;
	guint              i;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	if (self->sound == NULL)
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "the test \"%s\" makes no sound", self->kind);
		return FALSE;
	}
	samples = lrg_air_pulse_get_samples (self->sound, &n);
	for (i = 0; i < n; i++)
		most = MAX (most, fabs (samples[i]));
	scale = loudest > 0.0 && most > 0.0 ? MIN (loudest, 1.0) / most : 1.0 / 20.0;
	scaled = g_new (gfloat, MAX (n, 1u));
	scaled[0] = 0.0f;
	for (i = 0; i < n; i++)
		scaled[i] = (gfloat) CLAMP (scale * samples[i], -1.0, 1.0);
	if (!lrg_audio_encode_samples (scaled, MAX (n, 1u), 1, LRG_AIR_PULSE_RATE, LRG_AUDIO_FILE_FORMAT_WAV, NULL, path, NULL, &local))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_IO, "%s", local->message);
		return FALSE;
	}
	return TRUE;
}

JsonObject *
_lrg_substance_test_to_json (LrgSubstanceTest *self,
                             guint             points)
{
	JsonObject *root = json_object_new ();
	JsonArray  *numbers = json_array_new ();
	JsonArray  *curves = json_array_new ();
	guint       i;
	guint       k;

	json_object_set_string_member (root, "test", self->kind);
	json_object_set_string_member (root, "material", lrg_substance_get_name (self->substance));
	json_object_set_boolean_member (root, "held", self->held);
	json_object_set_string_member (root, "sentence", self->sentence);
	for (i = 0; i < self->numbers->len; i++)
	{
		const Number     *number = g_ptr_array_index (self->numbers, i);
		JsonObject       *o = json_object_new ();
		g_autofree gchar *shown = _lrg_substance_say (number->value, number->unit);

		json_object_set_string_member (o, "name", number->name);
		/* JSON has no word for "not known" but null */
		if (isfinite (number->value))
			json_object_set_double_member (o, "value", number->value);
		else
			json_object_set_null_member (o, "value");
		json_object_set_string_member (o, "unit", number->unit);
		json_object_set_string_member (o, "text", shown);
		json_object_set_string_member (o, "meaning", number->meaning);
		json_array_add_object_element (numbers, o);
	}
	json_object_set_array_member (root, "numbers", numbers);
	for (i = 0; points > 0 && i < self->curves->len; i++)
	{
		const Curve *curve = g_ptr_array_index (self->curves, i);
		JsonObject  *o = json_object_new ();
		JsonArray   *a = json_array_new ();
		JsonArray   *marks = json_array_new ();
		const guint  n = MIN (points, curve->points->len);

		json_object_set_string_member (o, "name", curve->name);
		json_object_set_string_member (o, "x", curve->x);
		json_object_set_string_member (o, "x_unit", curve->x_unit);
		json_object_set_string_member (o, "y", curve->y);
		json_object_set_string_member (o, "y_unit", curve->y_unit);
		for (k = 0; k < n; k++)
		{
			const guint             at = n < 2 ? 0 : (guint) ((guint64) k * (curve->points->len - 1u) / (n - 1u));
			const LrgSubstancePoint p = g_array_index (curve->points, LrgSubstancePoint, at);
			JsonArray              *pair = json_array_new ();

			json_array_add_double_element (pair, p.x);
			json_array_add_double_element (pair, p.y);
			json_array_add_array_element (a, pair);
		}
		json_object_set_array_member (o, "points", a);
		for (k = 0; k < self->marks->len; k++)
		{
			const Mark *mark = g_ptr_array_index (self->marks, k);
			JsonObject *m;

			if (mark->curve != i)
				continue;
			m = json_object_new ();
			json_object_set_double_member (m, "x", mark->x);
			json_object_set_double_member (m, "y", mark->y);
			json_object_set_string_member (m, "text", mark->text);
			json_array_add_object_element (marks, m);
		}
		json_object_set_array_member (o, "marks", marks);
		json_array_add_object_element (curves, o);
	}
	if (points > 0)
		json_object_set_array_member (root, "curves", curves);
	else
		json_array_unref (curves);
	if (self->sound != NULL)
		json_object_set_boolean_member (root, "sounds", TRUE);
	return root;
}

gchar *
lrg_substance_test_to_json (LrgSubstanceTest *self,
                            guint             points)
{
	JsonNode *node;
	gchar    *text;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_TEST (self), NULL);
	node = json_node_new (JSON_NODE_OBJECT);
	json_node_take_object (node, _lrg_substance_test_to_json (self, points));
	text = json_to_string (node, TRUE);
	json_node_unref (node);
	return text;
}

/* ==========================================================================
 * The tests there are
 * ========================================================================== */

/* what a test is of when nobody says otherwise */
#define GROUP "material"

/* Read by workers of the editor too, while a game may register on the main thread: the
 * lock is for the lists and for what of a kind belongs together. */
static GRecMutex  lock;
static GPtrArray *kinds;         /* SubstanceTestKind */
static GPtrArray *gone;          /* those that were taken away: a worker may still look at one */
static gboolean   of_engine;     /* the engine registers its own just now */

/* with the lock held */
static GPtrArray *
all_kinds (void)
{
	if (kinds == NULL)
	{
		kinds = g_ptr_array_new ();
		gone = g_ptr_array_new ();
		of_engine = TRUE;
		_lrg_substance_bench_register_tests ();
		of_engine = FALSE;
	}
	return kinds;
}

const SubstanceTestKind *
_lrg_substance_test_find_kind (const gchar *kind)
{
	const SubstanceTestKind *found = NULL;
	GPtrArray               *all;
	guint                    i;

	g_rec_mutex_lock (&lock);
	all = all_kinds ();
	for (i = 0; kind != NULL && found == NULL && i < all->len; i++)
		if (strcmp (((SubstanceTestKind *) g_ptr_array_index (all, i))->name, kind) == 0)
			found = g_ptr_array_index (all, i);
	g_rec_mutex_unlock (&lock);
	return found;
}

const SubstanceTestOption *
_lrg_substance_test_find_option (const SubstanceTestKind *kind,
                                 const gchar             *option)
{
	const SubstanceTestOption *found = NULL;
	guint                      i;

	if (kind == NULL || option == NULL)
		return NULL;
	g_rec_mutex_lock (&lock);
	for (i = 0; found == NULL && i < kind->options->len; i++)
		if (strcmp (((SubstanceTestOption *) g_ptr_array_index (kind->options, i))->name, option) == 0)
			found = g_ptr_array_index (kind->options, i);
	g_rec_mutex_unlock (&lock);
	return found;
}

gboolean
_lrg_substance_test_get_call (const gchar           *kind,
                              LrgSubstanceTestFunc  *out_func,
                              gpointer              *out_user_data,
                              gboolean              *out_of_engine)
{
	const SubstanceTestKind *self;

	g_rec_mutex_lock (&lock);
	self = _lrg_substance_test_find_kind (kind);
	if (self != NULL)
	{
		*out_func = self->func;
		*out_user_data = self->user_data;
		*out_of_engine = self->of_engine;
	}
	g_rec_mutex_unlock (&lock);
	return self != NULL;
}

void
lrg_substance_test_register (const gchar          *kind,
                             const gchar          *title,
                             const gchar          *meaning,
                             LrgSubstanceTestFunc  func,
                             gpointer              user_data,
                             GDestroyNotify        destroy)
{
	SubstanceTestKind *self;
	GDestroyNotify     old_destroy = NULL;
	gpointer           old_data = NULL;

	g_return_if_fail (_lrg_substance_name_is_good (kind));
	g_return_if_fail (title != NULL && meaning != NULL && func != NULL);
	g_rec_mutex_lock (&lock);
	(void) all_kinds ();
	self = (SubstanceTestKind *) _lrg_substance_test_find_kind (kind);
	if (self == NULL)
	{
		self = g_new0 (SubstanceTestKind, 1);
		self->name = g_intern_string (kind);
		self->options = g_ptr_array_new ();
		self->presets = g_ptr_array_new ();
		self->group = GROUP;
		g_ptr_array_add (kinds, self);
	}
	else
	{
		old_destroy = self->destroy;
		old_data = self->user_data;
	}
	self->title = g_intern_string (title);
	self->meaning = g_intern_string (meaning);
	self->func = func;
	self->user_data = user_data;
	self->destroy = destroy;
	self->of_engine = of_engine;
	g_rec_mutex_unlock (&lock);
	if (old_destroy != NULL)
		old_destroy (old_data);
}

gboolean
lrg_substance_test_unregister (const gchar *kind)
{
	SubstanceTestKind *self;
	GDestroyNotify     old_destroy = NULL;

	g_return_val_if_fail (kind != NULL, FALSE);
	g_rec_mutex_lock (&lock);
	self = (SubstanceTestKind *) _lrg_substance_test_find_kind (kind);
	if (self != NULL)
	{
		g_ptr_array_remove (kinds, self);
		g_ptr_array_add (gone, self);
		old_destroy = g_steal_pointer (&self->destroy);
	}
	g_rec_mutex_unlock (&lock);
	if (old_destroy != NULL)
		old_destroy (self->user_data);
	return self != NULL;
}

/* with the lock held */
static SubstanceTestOption *
ensure_option (const gchar *kind,
               const gchar *option)
{
	const SubstanceTestKind *self = _lrg_substance_test_find_kind (kind);
	SubstanceTestOption     *o = (SubstanceTestOption *) _lrg_substance_test_find_option (self, option);

	if (self == NULL || o != NULL)
		return o;
	o = g_new0 (SubstanceTestOption, 1);
	o->name = g_intern_string (option);
	g_ptr_array_add (self->options, o);
	return o;
}

void
lrg_substance_test_register_option (const gchar *kind,
                                    const gchar *option,
                                    const gchar *unit,
                                    gdouble      value,
                                    gdouble      from,
                                    gdouble      to,
                                    const gchar *meaning)
{
	SubstanceTestOption *self;

	g_return_if_fail (kind != NULL && _lrg_substance_name_is_good (option));
	g_return_if_fail (from <= value && value <= to);
	g_rec_mutex_lock (&lock);
	self = ensure_option (kind, option);
	if (self != NULL)
	{
		self->word = NULL;
		self->choices = NULL;
		self->unit = g_intern_string (unit != NULL && *unit != '\0' ? unit : "1");
		self->meaning = g_intern_string (meaning != NULL ? meaning : "");
		self->value = value;
		self->from = from;
		self->to = to;
	}
	g_rec_mutex_unlock (&lock);
	g_return_if_fail (self != NULL);
}

void
lrg_substance_test_register_word (const gchar *kind,
                                  const gchar *option,
                                  const gchar *value,
                                  const gchar *choices,
                                  const gchar *meaning)
{
	SubstanceTestOption *self;

	g_return_if_fail (kind != NULL && _lrg_substance_name_is_good (option) && value != NULL);
	g_rec_mutex_lock (&lock);
	self = ensure_option (kind, option);
	if (self != NULL)
	{
		self->unit = NULL;
		self->word = g_intern_string (value);
		self->choices = g_intern_string (choices);
		self->meaning = g_intern_string (meaning != NULL ? meaning : "");
	}
	g_rec_mutex_unlock (&lock);
	g_return_if_fail (self != NULL);
}

gchar **
lrg_substance_test_list_kinds (void)
{
	return lrg_substance_test_list_group (GROUP);
}

void
lrg_substance_test_set_group (const gchar *kind,
                              const gchar *group)
{
	SubstanceTestKind *self;

	g_return_if_fail (kind != NULL && _lrg_substance_name_is_good (group));
	g_rec_mutex_lock (&lock);
	self = (SubstanceTestKind *) _lrg_substance_test_find_kind (kind);
	if (self != NULL)
		self->group = g_intern_string (group);
	g_rec_mutex_unlock (&lock);
	g_return_if_fail (self != NULL);
}

const gchar *
lrg_substance_test_get_group (const gchar *kind)
{
	const SubstanceTestKind *self = _lrg_substance_test_find_kind (kind);

	return self != NULL ? self->group : NULL;
}

gchar **
lrg_substance_test_list_group (const gchar *group)
{
	GPtrArray *all;
	gchar    **names;
	guint      i;
	guint      n = 0;

	g_rec_mutex_lock (&lock);
	all = all_kinds ();
	names = g_new0 (gchar *, all->len + 1u);
	for (i = 0; i < all->len; i++)
	{
		const SubstanceTestKind *self = g_ptr_array_index (all, i);

		if (group == NULL || strcmp (self->group, group) == 0)
			names[n++] = g_strdup (self->name);
	}
	g_rec_mutex_unlock (&lock);
	return names;
}

/* with the lock held */
static SubstanceTestPreset *
find_preset (const SubstanceTestKind *self,
             const gchar             *preset)
{
	guint i;

	for (i = 0; self != NULL && preset != NULL && i < self->presets->len; i++)
		if (g_ascii_strcasecmp (((SubstanceTestPreset *) g_ptr_array_index (self->presets, i))->name, preset) == 0)
			return g_ptr_array_index (self->presets, i);
	return NULL;
}

void
lrg_substance_test_register_preset (const gchar *kind,
                                    const gchar *preset,
                                    const gchar *material,
                                    const gchar *settings)
{
	const SubstanceTestKind *self;
	SubstanceTestPreset     *one;

	g_return_if_fail (kind != NULL && preset != NULL && *preset != '\0' && material != NULL && settings != NULL);
	g_rec_mutex_lock (&lock);
	self = _lrg_substance_test_find_kind (kind);
	one = find_preset (self, preset);
	if (self != NULL && one == NULL)
	{
		one = g_new0 (SubstanceTestPreset, 1);
		one->name = g_intern_string (preset);
		g_ptr_array_add (self->presets, one);
	}
	if (one != NULL)
	{
		one->material = g_intern_string (material);
		one->settings = g_intern_string (settings);
	}
	g_rec_mutex_unlock (&lock);
	g_return_if_fail (self != NULL);
}

gchar **
lrg_substance_test_list_presets (const gchar *kind)
{
	const SubstanceTestKind *self;
	gchar                  **names;
	guint                    n;
	guint                    i;

	g_rec_mutex_lock (&lock);
	self = _lrg_substance_test_find_kind (kind);
	n = self != NULL ? self->presets->len : 0;
	names = g_new0 (gchar *, n + 1u);
	for (i = 0; i < n; i++)
		names[i] = g_strdup (((SubstanceTestPreset *) g_ptr_array_index (self->presets, i))->name);
	g_rec_mutex_unlock (&lock);
	return names;
}

const gchar *
lrg_substance_test_describe_preset (const gchar  *kind,
                                    const gchar  *preset,
                                    const gchar **out_material)
{
	const SubstanceTestPreset *one;
	const gchar               *settings;

	g_rec_mutex_lock (&lock);
	one = find_preset (_lrg_substance_test_find_kind (kind), preset);
	settings = one != NULL ? one->settings : NULL;
	if (out_material != NULL)
		*out_material = one != NULL ? one->material : NULL;
	g_rec_mutex_unlock (&lock);
	return settings;
}

const gchar *
lrg_substance_test_describe_kind (const gchar  *kind,
                                  const gchar **out_meaning)
{
	const SubstanceTestKind *self = _lrg_substance_test_find_kind (kind);

	if (out_meaning != NULL)
		*out_meaning = self != NULL ? self->meaning : NULL;
	return self != NULL ? self->title : NULL;
}

gchar **
lrg_substance_test_list_options (const gchar *kind)
{
	const SubstanceTestKind *self;
	gchar                  **names;
	guint                    n;
	guint                    i;

	g_rec_mutex_lock (&lock);
	self = _lrg_substance_test_find_kind (kind);
	n = self != NULL ? self->options->len : 0;
	names = g_new0 (gchar *, n + 1u);
	for (i = 0; i < n; i++)
		names[i] = g_strdup (((SubstanceTestOption *) g_ptr_array_index (self->options, i))->name);
	g_rec_mutex_unlock (&lock);
	return names;
}

const gchar *
lrg_substance_test_describe_option (const gchar  *kind,
                                    const gchar  *option,
                                    const gchar **out_unit,
                                    gdouble      *out_from,
                                    gdouble      *out_to,
                                    const gchar **out_choices)
{
	const SubstanceTestOption *self = _lrg_substance_test_find_option (_lrg_substance_test_find_kind (kind), option);

	if (out_unit != NULL)
		*out_unit = self != NULL ? self->unit : NULL;
	if (out_from != NULL)
		*out_from = self != NULL && self->unit != NULL ? self->from : NAN;
	if (out_to != NULL)
		*out_to = self != NULL && self->unit != NULL ? self->to : NAN;
	if (out_choices != NULL)
		*out_choices = self != NULL ? self->choices : NULL;
	return self != NULL ? self->meaning : NULL;
}
