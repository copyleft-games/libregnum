/* lrg-substance-value.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * From the lines of files to one value a property: given, taken over, worked
 * out or guessed.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-substance-private.h"

/* A rule asks others, which may follow from rules themselves: so many of them at
 * most, or a file could keep a processor busy for ever */
#define MAX_COST (256u)

static const struct
{
	const gchar *unit;
	gdouble      usual;
	gboolean     logarithmic;
	gdouble      least;
	gdouble      most;
} axes[SUBSTANCE_AXES] = {
	{ "K", LRG_SUBSTANCE_USUAL_TEMPERATURE, FALSE, 0.0, 1e6 },
	{ "1", 0.0, FALSE, 0.0, 1e4 },
	{ "1/s", LRG_SUBSTANCE_USUAL_RATE, TRUE, 1e-12, 1e9 },
	{ "Hz", 1000.0, TRUE, 1e-3, 1e9 }
};

static void
free_curve (SubstanceCurve *self)
{
	if (self == NULL)
		return;
	g_free (self->x);
	g_free (self->y);
	g_free (self);
}

static SubstanceCurve *
copy_curve (const SubstanceCurve *self)
{
	SubstanceCurve *copy;

	if (self == NULL)
		return NULL;
	copy = g_memdup2 (self, sizeof *self);
	copy->x = g_memdup2 (self->x, self->n * sizeof (gdouble));
	copy->y = g_memdup2 (self->y, self->n * sizeof (gdouble));
	return copy;
}

void
_lrg_substance_value_clear (SubstanceValue *self)
{
	guint a;

	for (a = 0; a < SUBSTANCE_AXES; a++)
		free_curve (self->curves[a]);
	_lrg_substance_rule_unref (self->rule);
	memset (self, 0, sizeof *self);
}

static void
free_value (gpointer data)
{
	SubstanceValue *self = data;

	if (self == NULL)
		return;
	_lrg_substance_value_clear (self);
	g_free (self);
}

static gdouble
along (const SubstanceCurve *curve,
       gdouble               x)
{
	guint  low = 0;
	guint  high = curve->n - 1;
	gdouble t;

	if (!(x > curve->x[0]))
		return curve->y[0];
	if (x >= curve->x[high])
		return curve->y[high];
	while (high - low > 1)
	{
		const guint middle = (low + high) / 2;

		if (curve->x[middle] <= x)
			low = middle;
		else
			high = middle;
	}
	if (curve->logarithmic)
		t = log (x / curve->x[low]) / log (curve->x[high] / curve->x[low]);
	else
		t = (x - curve->x[low]) / (curve->x[high] - curve->x[low]);
	return curve->y[low] + t * (curve->y[high] - curve->y[low]);
}

/* The product of its curves at @at, where NaN stands for what is usual, and so
 * does a rate of 0, which others call "slowly". */
gdouble
_lrg_substance_value_curves (const SubstanceValue *self,
                             const gdouble        *at)
{
	gdouble share = 1.0;
	guint   a;

	for (a = 0; a < SUBSTANCE_AXES; a++)
		if (self->curves[a] != NULL)
			share *= along (self->curves[a], isnan (at[a]) || (axes[a].logarithmic && !(at[a] > 0.0)) ? axes[a].usual : at[a]);
	return share;
}

static gboolean
in_range (const LrgSubstanceProperty  *p,
          gdouble                      v,
          const gchar                 *where,
          guint                        line,
          GError                     **error)
{
	g_autofree gchar *is = NULL;
	g_autofree gchar *least = NULL;
	g_autofree gchar *most = NULL;

	if (v >= p->minimum && v <= p->maximum)
		return TRUE;
	is = lrg_substance_format_number (v, p->unit);
	least = lrg_substance_format_number (p->minimum, p->unit);
	most = lrg_substance_format_number (p->maximum, p->unit);
	g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "%s:%u: %s: nothing has %s; it is from %s to %s (%s)", where, line,
	             p->name, is, least, most, p->meaning);
	return FALSE;
}

typedef struct
{
	gdouble x;
	gdouble y;
} Point;

static gint
by_x (gconstpointer a,
      gconstpointer b)
{
	const Point *p = a;
	const Point *q = b;

	return p->x < q->x ? -1 : p->x > q->x;
}

/* @unit: of the values */
static SubstanceCurve *
read_curve (gchar       **texts,
            guint         axis,
            const gchar  *unit,
            GError      **error)
{
	const guint       n = MIN (g_strv_length (texts) / 2, SUBSTANCE_MAX_CURVE);
	Point             points[SUBSTANCE_MAX_CURVE];
	SubstanceCurve   *self;
	guint             i;

	for (i = 0; i < n; i++)
	{
		if (!lrg_substance_parse_number (texts[2 * i], axes[axis].unit, &points[i].x, error) ||
		    !lrg_substance_parse_number (texts[2 * i + 1], unit, &points[i].y, error))
			return NULL;
		if (!(points[i].x >= axes[axis].least && points[i].x <= axes[axis].most))
		{
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "a curve has no point at \"%.40s\"", texts[2 * i]);
			return NULL;
		}
	}
	qsort (points, n, sizeof points[0], by_x);
	for (i = 1; i < n; i++)
		if (points[i].x == points[i - 1].x)
		{
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "a curve has two values at %g %s", points[i].x, axes[axis].unit);
			return NULL;
		}
	self = g_new0 (SubstanceCurve, 1);
	self->logarithmic = axes[axis].logarithmic;
	self->n = n;
	self->x = g_new (gdouble, n);
	self->y = g_new (gdouble, n);
	for (i = 0; i < n; i++)
	{
		self->x[i] = points[i].x;
		self->y[i] = points[i].y;
	}
	return self;
}

static gboolean
read_color (const gchar *text,
            gfloat      *out)
{
	const gsize n = strlen (text);
	const guint wide = n == 7 || n == 9 ? 2 : 1;
	guint       i;

	if (*text != '#' || (n != 4 && n != 7 && n != 9))
		return FALSE;
	for (i = 1; i < n; i++)
		if (!g_ascii_isxdigit (text[i]))
			return FALSE;
	out[3] = 1.0f;
	for (i = 0; i < (guint) (n - 1) / wide; i++)
	{
		const gint high = g_ascii_xdigit_value (text[1 + i * wide]);

		out[i] = (gfloat) (16 * high + (wide == 2 ? g_ascii_xdigit_value (text[2 + i * wide]) : high)) / 255.0f;
	}
	return TRUE;
}

static gboolean
wrong (GError              **error,
       GError               *cause,
       const gchar          *where,
       const SubstanceEntry *entry)
{
	g_prefix_error (&cause, "%s:%u: %s: ", where, entry->line, entry->name);
	g_propagate_error (error, cause);
	return FALSE;
}

static gboolean
read_numbers (SubstanceValue              *self,
              const LrgSubstanceProperty  *p,
              const SubstanceEntry        *entry,
              const SubstanceValue        *old,
              const gchar                 *where,
              GError                     **error)
{
	const gdouble usual[SUBSTANCE_AXES] = { NAN, NAN, NAN, NAN };
	GError       *local = NULL;
	guint         curves = 0;
	guint         last = 0;
	guint         a;
	guint         i;

	for (a = 0; a < SUBSTANCE_AXES; a++)
		if (entry->points[a] != NULL)
		{
			curves++;
			last = a;
		}
	if (g_strcmp0 (entry->value, "none") == 0)
	{
		/* it has none, whatever its class has: stone wool does not burn */
		if (curves > 0)
		{
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s:%u: %s: \"none\" has no curve", where, entry->line, entry->name);
			return FALSE;
		}
		self->base = self->plain = NAN;
		self->text = g_intern_static_string ("none");
		return TRUE;
	}
	if (entry->value != NULL)
	{
		if (!lrg_substance_parse_number (entry->value, p->unit, &self->base, &local))
			return wrong (error, local, where, entry);
		if (!in_range (p, self->base, where, entry->line, error))
			return FALSE;
		for (a = 0; a < SUBSTANCE_AXES; a++)
		{
			if (entry->points[a] == NULL)
				continue;
			/* beside a value the points are shares of it */
			self->curves[a] = read_curve (entry->points[a], a, "1", &local);
			if (self->curves[a] == NULL)
				return wrong (error, local, where, entry);
			for (i = 0; i < self->curves[a]->n; i++)
				/* nothing is left of it: molten, burnt */
				if (!(self->curves[a]->y[i] == 0.0 && p->minimum >= 0.0) &&
				    !in_range (p, self->base * self->curves[a]->y[i], where, entry->line, error))
					return FALSE;
		}
		if (curves == 0 && old != NULL && old->rule == NULL && !isnan (old->base))
		{
			/* only a number: it changes with heat and water as before */
			const gdouble share = _lrg_substance_value_curves (old, usual);

			if (share > 0.0)
			{
				gdouble most = 1.0;
				gdouble least = 1.0;

				for (a = 0; a < SUBSTANCE_AXES; a++)
				{
					gdouble high = 1.0;
					gdouble low = 1.0;

					if (old->curves[a] == NULL)
						continue;
					high = low = old->curves[a]->y[0];
					for (i = 1; i < old->curves[a]->n; i++)
					{
						high = MAX (high, old->curves[a]->y[i]);
						low = MIN (low, old->curves[a]->y[i]);
					}
					most *= high;
					least *= low;
				}
				/* unless that leads out of its range */
				if (self->base / share * most <= p->maximum && self->base / share * least >= p->minimum)
				{
					for (a = 0; a < SUBSTANCE_AXES; a++)
						self->curves[a] = copy_curve (old->curves[a]);
					self->base /= share;
				}
			}
		}
	}
	else
	{
		gdouble most = 0.0;

		if (curves > 1)
		{
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE,
			             "%s:%u: %s: with two curves it needs a \"value\" too, and the curves are shares of that", where, entry->line, entry->name);
			return FALSE;
		}
		self->curves[last] = read_curve (entry->points[last], last, p->unit, &local);
		if (self->curves[last] == NULL)
			return wrong (error, local, where, entry);
		for (i = 0; i < self->curves[last]->n; i++)
		{
			if (!in_range (p, self->curves[last]->y[i], where, entry->line, error))
				return FALSE;
			most = MAX (most, fabs (self->curves[last]->y[i]));
		}
		self->base = most > 0.0 ? most : 1.0;
		for (i = 0; i < self->curves[last]->n; i++)
			self->curves[last]->y[i] /= self->base;
	}
	self->plain = self->base * _lrg_substance_value_curves (self, usual);
	return TRUE;
}

gboolean
_lrg_substance_value_init (SubstanceValue        *self,
                           const SubstanceEntry  *entry,
                           const SubstanceValue  *old,
                           const gchar           *where,
                           GError               **error)
{
	const guint                 property = _lrg_substance_property_intern (entry->name);
	const LrgSubstanceProperty *p = lrg_substance_property_get (property);
	LrgSubstanceProperty        loose;
	GError                     *local = NULL;
	guint                       a;

	memset (self, 0, sizeof *self);
	if (p == NULL)
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "%s:%u: %s: there are too many properties", where, entry->line, entry->name);
		return FALSE;
	}
	self->property = property;
	self->kind = p->kind;
	self->guess = entry->guess;
	self->source = g_intern_string (entry->source);
	self->plain = self->base = NAN;
	if (p->worked_out)
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s:%u: %s is never written, it follows from %s", where, entry->line,
		             p->name, p->rule);
		return FALSE;
	}
	if (entry->rule != NULL && entry->value == NULL)
	{
		for (a = 0; a < SUBSTANCE_AXES; a++)
			if (entry->points[a] != NULL)
			{
				g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s:%u: %s: either a rule or a curve", where, entry->line, p->name);
				return FALSE;
			}
		if (p->declared && p->kind != LRG_SUBSTANCE_KIND_NUMBER)
		{
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s:%u: %s is no number, it has no rule", where, entry->line, p->name);
			return FALSE;
		}
		self->rule = _lrg_substance_rule_new (entry->rule, &local);
		return self->rule != NULL || wrong (error, local, where, entry);
	}
	if (!p->declared && entry->value != NULL)
	{
		SubstanceUnit unit;
		const gchar  *at = entry->value;

		/* nobody said what it is: a number, a number with a unit, a colour, a word */
		if (read_color (entry->value, self->color))
		{
			self->kind = LRG_SUBSTANCE_KIND_COLOR;
			self->text = g_intern_string (entry->value);
			return TRUE;
		}
		loose = *p;
		while (*at != '\0' && (g_ascii_isdigit (*at) || strchr ("+-.eE", *at) != NULL))
			at++;
		while (*at == ' ')
			at++;
		loose.unit = (gchar *) at;
		if (lrg_substance_parse_number (entry->value, at, &self->base, NULL) &&
		    (*at == '\0' || _lrg_substance_unit_parse (at, &unit, NULL)))
		{
			SubstanceValue again;

			if (*at != '\0')
			{
				/* kept in SI units */
				self->plain = self->base = self->base * unit.factor + unit.offset;
				self->text = g_intern_string (entry->value);
				return TRUE;
			}
			again = *self;
			if (!read_numbers (&again, &loose, entry, old, where, error))
			{
				*self = again;
				return FALSE;
			}
			*self = again;
			return TRUE;
		}
		self->base = NAN;
		self->kind = LRG_SUBSTANCE_KIND_TEXT;
		self->text = g_intern_string (entry->value);
		return TRUE;
	}
	if (p->kind == LRG_SUBSTANCE_KIND_NUMBER)
		return read_numbers (self, p, entry, old, where, error);
	if (entry->value == NULL)
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s:%u: %s has no curve", where, entry->line, p->name);
		return FALSE;
	}
	self->text = g_intern_string (entry->value);
	if (p->kind == LRG_SUBSTANCE_KIND_COLOR && !read_color (entry->value, self->color))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s:%u: %s: \"%.40s\" is no colour; write \"#8c6440\", with the quotes",
		             where, entry->line, p->name, entry->value);
		return FALSE;
	}
	return TRUE;
}

/* ==========================================================================
 * All of them
 * ========================================================================== */

typedef struct
{
	guint            n;           /* handles */
	SubstanceValue **own;         /* from its files */
	SubstanceValue **of_class;    /* from those of its class */
	SubstanceRule  **class_rules;
	gchar          **rule_from;   /* the class such a rule stands in */
	gboolean        *known;
	guint           *cost;
} Build;

static gdouble
ask_known (guint    property,
           gpointer data)
{
	Build *b = data;

	return property < b->n && b->known[property] && b->own[property]->kind == LRG_SUBSTANCE_KIND_NUMBER ? b->own[property]->plain : NAN;
}

/* Works @property out by @rule when all it needs is known. */
static gboolean
work_out (Build         *b,
          guint          property,
          SubstanceRule *rule,
          gboolean       exact,
          const gchar   *from)
{
	const LrgSubstanceProperty *p = lrg_substance_property_get (property);
	SubstanceValue             *v = b->own[property];
	const guint                *inputs;
	gboolean                    guess = !exact;
	gdouble                     plain;
	guint                       cost = 1;
	guint                       n;
	guint                       i;

	if (rule == NULL)
		return FALSE;
	inputs = _lrg_substance_rule_get_inputs (rule, &n);
	for (i = 0; i < n; i++)
	{
		if (inputs[i] >= b->n || !b->known[inputs[i]])
			return FALSE;
		cost += b->cost[inputs[i]];
		guess = guess || b->own[inputs[i]]->guess;
	}
	if (cost > MAX_COST)
		return FALSE;
	plain = _lrg_substance_rule_run (rule, ask_known, b);
	if (!isfinite (plain) || plain < p->minimum || plain > p->maximum)
		return FALSE;
	if (v == NULL)
	{
		v = b->own[property] = g_new0 (SubstanceValue, 1);
		v->property = property;
		v->rule = _lrg_substance_rule_ref (rule);
		v->source = g_intern_string (_lrg_substance_rule_get_text (rule));
		v->from = g_intern_string (from);
	}
	else if (v->source == NULL)
		v->source = g_intern_string (_lrg_substance_rule_get_text (rule));
	v->kind = LRG_SUBSTANCE_KIND_NUMBER;
	v->origin = LRG_SUBSTANCE_ORIGIN_WORKED_OUT;
	v->guess = v->guess || guess;
	v->plain = v->base = plain;
	b->known[property] = TRUE;
	b->cost[property] = cost;
	return TRUE;
}

static void
work_out_all (Build *b)
{
	gboolean more = TRUE;
	guint    i;

	while (more)
	{
		more = FALSE;
		for (i = 1; i < b->n; i++)
		{
			if (b->known[i])
				continue;
			/* a rule in its own file, the class's, that for everything */
			if (b->own[i] != NULL)
				more = work_out (b, i, b->own[i]->rule, TRUE, NULL) || more;
			else if (work_out (b, i, b->class_rules[i], FALSE, b->rule_from[i]) ||
			         work_out (b, i, _lrg_substance_property_get_rule (i), lrg_substance_property_get (i)->exact, NULL))
				more = TRUE;
		}
	}
}

static gboolean
read_docs (Build         *b,
           GPtrArray     *docs,
           gboolean       classes,
           GError       **error)
{
	SubstanceValue **to = classes ? b->of_class : b->own;
	guint            d;
	guint            i;

	for (d = docs->len; d > 0; d--)
	{
		const SubstanceDoc *doc = g_ptr_array_index (docs, d - 1);
		const gchar        *where = doc->path != NULL ? doc->path : doc->name;

		for (i = 0; i < doc->entries->len; i++)
		{
			const SubstanceEntry *entry = g_ptr_array_index (doc->entries, i);
			const guint           property = _lrg_substance_property_intern (entry->name);
			SubstanceValue       *v = g_new0 (SubstanceValue, 1);

			if (!_lrg_substance_value_init (v, entry, property < b->n ? to[property] : NULL, where, error) || property >= b->n)
			{
				free_value (v);
				if (error != NULL && *error == NULL)
					g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "%s: too many properties", where);
				return FALSE;
			}
			v->from = g_intern_string (doc->name);
			if (classes)
			{
				v->origin = LRG_SUBSTANCE_ORIGIN_GUESSED;
				v->guess = TRUE;
				if (entry->rule != NULL)
				{
					g_autoptr(SubstanceRule) rule = _lrg_substance_rule_new (entry->rule, error);

					if (rule == NULL)
					{
						free_value (v);
						return FALSE;
					}
					_lrg_substance_rule_unref (b->class_rules[property]);
					b->class_rules[property] = g_steal_pointer (&rule);
					g_set_str (&b->rule_from[property], doc->name);
				}
				if (entry->value == NULL && entry->rule != NULL)
				{
					free_value (v);
					v = NULL;
				}
			}
			else
				v->origin = v->rule != NULL ? LRG_SUBSTANCE_ORIGIN_WORKED_OUT : d == 1 ? LRG_SUBSTANCE_ORIGIN_GIVEN : LRG_SUBSTANCE_ORIGIN_TAKEN_OVER;
			if (v != NULL)
			{
				free_value (to[property]);
				to[property] = v;
			}
		}
	}
	return TRUE;
}

/* A strength written anew beside one taken over: no thing stays bent above where
 * it breaks.  FALSE when a file says so itself. */
static gboolean
check_strengths (Build        *b,
                 const gchar  *where,
                 GError      **error)
{
	const guint     yield = lrg_substance_property_find ("yield-strength");
	const guint     tensile = lrg_substance_property_find ("tensile-strength");
	SubstanceValue *low;
	SubstanceValue *high;
	SubstanceValue *follows;
	guint           round;
	guint           i;

	if (!b->known[yield] || !b->known[tensile])
		return TRUE;
	low = b->own[yield];
	high = b->own[tensile];
	if (!(low->plain > high->plain * 1.0001))
		return TRUE;
	if (low->origin == high->origin && low->origin == LRG_SUBSTANCE_ORIGIN_GIVEN)
	{
		g_autofree gchar *y = lrg_substance_format_number (low->plain, "Pa");
		g_autofree gchar *t = lrg_substance_format_number (high->plain, "Pa");

		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE,
		             "%s: yield-strength is %s, above tensile-strength, %s: it would break before it bends", where, y, t);
		return FALSE;
	}
	/* the one its own file gives wins, or the one that is no guess */
	if (low->origin == LRG_SUBSTANCE_ORIGIN_GIVEN || (high->origin != LRG_SUBSTANCE_ORIGIN_GIVEN && high->guess && !low->guess))
		follows = high;
	else
		follows = low;
	if (follows->plain > 0.0)
		follows->base *= (follows == high ? low : high)->plain / follows->plain;
	else
	{
		/* none at all has no share to go by, and no curve to keep */
		for (i = 0; i < SUBSTANCE_AXES; i++)
			g_clear_pointer (&follows->curves[i], free_curve);
		follows->base = (follows == high ? low : high)->plain;
	}
	follows->plain = (follows == high ? low : high)->plain;
	follows->guess = TRUE;
	follows->origin = LRG_SUBSTANCE_ORIGIN_WORKED_OUT;
	g_clear_pointer (&follows->rule, _lrg_substance_rule_unref);
	follows->source = follows == high ? "not below its yield strength" : "not above its tensile strength";
	/* what follows from it follows again; rules stand on each other a few deep */
	for (round = 0; round < 4; round++)
		for (i = 1; i < b->n; i++)
		{
			gdouble v;

			if (!b->known[i] || b->own[i]->rule == NULL)
				continue;
			v = _lrg_substance_rule_run (b->own[i]->rule, ask_known, b);
			if (isfinite (v) && v >= lrg_substance_property_get (i)->minimum && v <= lrg_substance_property_get (i)->maximum)
				b->own[i]->plain = b->own[i]->base = v;
		}
	return TRUE;
}

static void
add_hash (guint64       *hash,
          gconstpointer  data,
          gsize          n)
{
	const guint8 *at = data;
	gsize         i;

	for (i = 0; i < n; i++)
		*hash = (*hash ^ at[i]) * G_GUINT64_CONSTANT (0x100000001b3);
	*hash = (*hash ^ 0xffu) * G_GUINT64_CONSTANT (0x100000001b3);
}

static void
add_text (guint64     *hash,
          const gchar *text)
{
	add_hash (hash, text != NULL ? text : "\1", text != NULL ? strlen (text) : 1);
}

static guint64
hash_value (guint64               hash,
            const SubstanceValue *v)
{
	const gint flags[4] = { (gint) v->property, (gint) v->kind, (gint) v->origin, v->guess };
	guint      a;

	add_hash (&hash, flags, sizeof flags);
	add_hash (&hash, &v->base, sizeof v->base);
	add_hash (&hash, &v->plain, sizeof v->plain);
	add_hash (&hash, v->color, sizeof v->color);
	add_text (&hash, v->text);
	add_text (&hash, v->source);
	add_text (&hash, v->from);
	add_text (&hash, v->rule != NULL ? _lrg_substance_rule_get_text (v->rule) : NULL);
	for (a = 0; a < SUBSTANCE_AXES; a++)
	{
		add_hash (&hash, &a, sizeof a);
		if (v->curves[a] == NULL)
			continue;
		add_hash (&hash, v->curves[a]->x, v->curves[a]->n * sizeof (gdouble));
		add_hash (&hash, v->curves[a]->y, v->curves[a]->n * sizeof (gdouble));
	}
	return hash;
}

/* The same list for the same words, for ever: lrg_substance_get_lineage() hands it
 * out.  There are as many as there are families. */
const gchar **
_lrg_substance_intern_list (GPtrArray *words)
{
	static GMutex      lock;
	static GHashTable *lists;
	g_autoptr(GString) key = g_string_new (NULL);
	const gchar      **list;
	guint              i;

	for (i = 0; i < words->len; i++)
		g_string_append_printf (key, "%s\n", (const gchar *) g_ptr_array_index (words, i));
	g_mutex_lock (&lock);
	if (lists == NULL)
		lists = g_hash_table_new (g_str_hash, g_str_equal);
	list = g_hash_table_lookup (lists, key->str);
	if (list == NULL)
	{
		list = g_new0 (const gchar *, words->len + 1);
		for (i = 0; i < words->len; i++)
			list[i] = g_ptr_array_index (words, i);
		g_hash_table_insert (lists, g_strdup (key->str), list);
	}
	g_mutex_unlock (&lock);
	return list;
}

static SubstanceData *
finish (Build       *b,
        GPtrArray   *docs,
        GPtrArray   *classes,
        const gchar *class_name)
{
	SubstanceData           *self = g_new0 (SubstanceData, 1);
	g_autoptr(GPtrArray)     lineage = g_ptr_array_new ();
	guint                    i;

	self->class_name = g_intern_string (class_name);
	self->n_slots = b->n;
	self->slots = g_new0 (guint16, b->n);
	for (i = 1; i < b->n; i++)
		self->n_values += b->known[i] ? 1 : 0;
	self->values = g_new0 (SubstanceValue, self->n_values);
	self->n_values = 0;
	self->stamp = G_GUINT64_CONSTANT (0xcbf29ce484222325);
	for (i = 1; i < b->n; i++)
	{
		if (!b->known[i])
			continue;
		self->values[self->n_values] = *b->own[i];
		g_free (b->own[i]);
		b->own[i] = NULL;
		self->stamp = hash_value (self->stamp, &self->values[self->n_values]);
		self->slots[i] = (guint16) ++self->n_values;
	}
	for (i = 0; i < docs->len; i++)
	{
		const gchar *name = ((SubstanceDoc *) g_ptr_array_index (docs, i))->name;

		/* oak may be based on the oak below it */
		if (i == 0 || strcmp (name, ((SubstanceDoc *) g_ptr_array_index (docs, i - 1))->name) != 0)
			g_ptr_array_add (lineage, (gpointer) g_intern_string (name));
	}
	for (i = 0; i < classes->len; i++)
		g_ptr_array_add (lineage, (gpointer) g_intern_string (((SubstanceDoc *) g_ptr_array_index (classes, i))->name));
	if (classes->len == 0 && class_name != NULL)
		g_ptr_array_add (lineage, (gpointer) g_intern_string (class_name));
	self->lineage = _lrg_substance_intern_list (lineage);
	for (i = 0; self->lineage[i] != NULL; i++)
		add_text (&self->stamp, self->lineage[i]);
	/* what it is based on may be put together from parts */
	for (i = 0; i < docs->len && self->parts == NULL; i++)
		self->parts = g_strdup (((SubstanceDoc *) g_ptr_array_index (docs, i))->parts);
	if (self->parts != NULL)
		add_text (&self->stamp, self->parts);
	return self;
}

SubstanceData *
_lrg_substance_data_new (GPtrArray  *docs,
                         GPtrArray  *classes,
                         GError    **error)
{
	const SubstanceDoc *first = g_ptr_array_index (docs, 0);
	const gchar        *class_name = NULL;
	SubstanceData      *self = NULL;
	Build               b = { 0 };
	GPtrArray          *both[2] = { docs, classes };
	guint               i;
	guint               k;

	/* every name has its handle before the tables are made: also those rules ask for */
	for (k = 0; k < 2; k++)
		for (i = 0; i < both[k]->len; i++)
		{
			const SubstanceDoc *doc = g_ptr_array_index (both[k], i);
			guint               e;

			if (k == 0 && class_name == NULL)
				class_name = doc->class_name;
			for (e = 0; e < doc->entries->len; e++)
			{
				const SubstanceEntry     *entry = g_ptr_array_index (doc->entries, e);
				g_autoptr(SubstanceRule)  rule = entry->rule != NULL ? _lrg_substance_rule_new (entry->rule, NULL) : NULL;

				_lrg_substance_property_intern (entry->name);
			}
		}
	b.n = lrg_substance_property_get_count () + 1;
	b.own = g_new0 (SubstanceValue *, b.n);
	b.of_class = g_new0 (SubstanceValue *, b.n);
	b.class_rules = g_new0 (SubstanceRule *, b.n);
	b.rule_from = g_new0 (gchar *, b.n);
	b.known = g_new0 (gboolean, b.n);
	b.cost = g_new0 (guint, b.n);
	if (!read_docs (&b, docs, FALSE, error) || !read_docs (&b, classes, TRUE, error))
		goto out;
	for (i = 1; i < b.n; i++)
	{
		b.known[i] = b.own[i] != NULL && b.own[i]->rule == NULL;
		b.cost[i] = 1;
	}
	if (class_name != NULL)
	{
		const guint property = lrg_substance_property_find ("class");

		if (b.own[property] == NULL)
		{
			b.own[property] = g_new0 (SubstanceValue, 1);
			b.own[property]->property = property;
			b.own[property]->kind = LRG_SUBSTANCE_KIND_TEXT;
			b.own[property]->origin = first->class_name != NULL ? LRG_SUBSTANCE_ORIGIN_GIVEN : LRG_SUBSTANCE_ORIGIN_TAKEN_OVER;
			b.own[property]->text = g_intern_string (class_name);
			for (i = 0; i < docs->len && b.own[property]->from == NULL; i++)
				if (((SubstanceDoc *) g_ptr_array_index (docs, i))->class_name != NULL)
					b.own[property]->from = g_intern_string (((SubstanceDoc *) g_ptr_array_index (docs, i))->name);
			b.own[property]->plain = b.own[property]->base = NAN;
		}
		b.known[property] = TRUE;
	}
	/* first what follows from numbers that are known, then what is usual in the
	 * class, then what follows from that; what still is open is what is usual for
	 * anything */
	work_out_all (&b);
	for (i = 1; i < b.n; i++)
		if (!b.known[i] && b.own[i] == NULL && b.of_class[i] != NULL)
		{
			b.own[i] = g_steal_pointer (&b.of_class[i]);
			b.known[i] = TRUE;
		}
	work_out_all (&b);
	for (i = 1; i < b.n; i++)
	{
		const LrgSubstanceProperty *p = lrg_substance_property_get (i);

		if (b.known[i] || p->kind != LRG_SUBSTANCE_KIND_NUMBER || !isfinite (p->fallback))
			continue;
		free_value (b.own[i]);
		b.own[i] = g_new0 (SubstanceValue, 1);
		b.own[i]->property = i;
		b.own[i]->origin = LRG_SUBSTANCE_ORIGIN_GUESSED;
		b.own[i]->guess = TRUE;
		b.own[i]->base = b.own[i]->plain = p->fallback;
		b.known[i] = TRUE;
	}
	work_out_all (&b);
	if (check_strengths (&b, first->path != NULL ? first->path : first->name, error))
		self = finish (&b, docs, classes, class_name);
out:
	for (i = 0; i < b.n; i++)
	{
		free_value (b.own[i]);
		free_value (b.of_class[i]);
		_lrg_substance_rule_unref (b.class_rules[i]);
		g_free (b.rule_from[i]);
	}
	g_free (b.own);
	g_free (b.of_class);
	g_free (b.class_rules);
	g_free (b.rule_from);
	g_free (b.known);
	g_free (b.cost);
	return self;
}

void
_lrg_substance_data_free (SubstanceData *self)
{
	guint i;

	if (self == NULL)
		return;
	for (i = 0; i < self->n_values; i++)
		_lrg_substance_value_clear (&self->values[i]);
	g_free (self->values);
	g_free (self->slots);
	g_free (self->parts);
	g_free (self);
}
