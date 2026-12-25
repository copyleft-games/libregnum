/* lrg-substance-rule.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Rules: "stiffness / (2 * (1 + poisson-ratio))".  Read once into a list of
 * steps, run on a small stack without allocating.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-substance-private.h"

#define MAX_STEPS (64u)
#define MAX_STACK (16u)
#define MAX_TEXT  (512u)

typedef enum { STEP_NUMBER, STEP_ASK, STEP_ADD, STEP_SUB, STEP_MUL, STEP_DIV, STEP_POW, STEP_NEG, STEP_SQRT, STEP_EXP, STEP_LOG, STEP_MIN, STEP_MAX } StepKind;

typedef struct
{
	StepKind kind;
	gdouble  number;
	guint    property;
} Step;

struct _SubstanceRule
{
	gint   ref_count;
	gchar *text;
	guint  n;
	Step   steps[MAX_STEPS];
	guint  n_inputs;
	guint  inputs[MAX_STEPS];
};

typedef struct
{
	const gchar   *at;
	SubstanceRule *rule;
	guint          depth;      /* of brackets */
	guint          height;     /* of the stack */
	const gchar   *wrong;
} Reader;

static gboolean read_sum (Reader *r);

static gboolean
fail (Reader      *r,
      const gchar *why)
{
	if (r->wrong == NULL)
		r->wrong = why;
	return FALSE;
}

static gboolean
add_step (Reader  *r,
          StepKind kind,
          gdouble  number,
          guint    property)
{
	SubstanceRule *rule = r->rule;

	if (rule->n == MAX_STEPS)
		return fail (r, "it is too long");
	rule->steps[rule->n].kind = kind;
	rule->steps[rule->n].number = number;
	rule->steps[rule->n].property = property;
	rule->n++;
	if (kind == STEP_NUMBER || kind == STEP_ASK)
	{
		if (++r->height > MAX_STACK)
			return fail (r, "it is nested too deeply");
	}
	else if (kind <= STEP_POW || kind == STEP_MIN || kind == STEP_MAX)
		r->height--;
	/* each time it asks, for that is what it costs */
	if (kind == STEP_ASK)
		rule->inputs[rule->n_inputs++] = property;
	return TRUE;
}

static gchar
peek (Reader *r)
{
	while (*r->at == ' ')
		r->at++;
	return *r->at;
}

static gboolean
read_call (Reader  *r,
           StepKind kind)
{
	const gboolean two = kind == STEP_MIN || kind == STEP_MAX;

	r->at++;     /* the bracket */
	if (++r->depth > MAX_STACK)
		return fail (r, "it is nested too deeply");
	if (!read_sum (r))
		return FALSE;
	if (two)
	{
		if (peek (r) != ',')
			return fail (r, "min and max take two things, with a comma between them");
		r->at++;
		if (!read_sum (r))
			return FALSE;
	}
	if (peek (r) != ')')
		return fail (r, "a bracket is not closed");
	r->at++;
	r->depth--;
	return add_step (r, kind, 0.0, 0);
}

static gboolean
read_one (Reader *r)
{
	static const struct
	{
		const gchar *name;
		StepKind     kind;
	} calls[] = {
		{ "sqrt", STEP_SQRT }, { "exp", STEP_EXP }, { "log", STEP_LOG }, { "min", STEP_MIN }, { "max", STEP_MAX }
	};
	const gchar c = peek (r);

	if (c == '(')
	{
		r->at++;
		if (++r->depth > MAX_STACK)
			return fail (r, "it is nested too deeply");
		if (!read_sum (r))
			return FALSE;
		if (peek (r) != ')')
			return fail (r, "a bracket is not closed");
		r->at++;
		r->depth--;
		return TRUE;
	}
	if (c == '-')
	{
		r->at++;
		if (++r->depth > MAX_STACK)
			return fail (r, "it is nested too deeply");
		if (!read_one (r))
			return FALSE;
		r->depth--;
		return add_step (r, STEP_NEG, 0.0, 0);
	}
	if (g_ascii_isdigit (c) || c == '.')
	{
		gchar  *end;
		gdouble v = g_ascii_strtod (r->at, &end);

		if (end == r->at || !isfinite (v))
			return fail (r, "a number in it is none");
		r->at = end;
		return add_step (r, STEP_NUMBER, v, 0);
	}
	if (g_ascii_isalpha (c))
	{
		const gchar      *start = r->at;
		g_autofree gchar *name = NULL;
		guint             i;
		guint             property;

		/* a dash belongs to the name when a letter or digit follows at once */
		while (g_ascii_isalnum (*r->at) || (*r->at == '-' && g_ascii_isalnum (r->at[1])))
			r->at++;
		name = g_strndup (start, (gsize) (r->at - start));
		if (peek (r) == '(')
		{
			for (i = 0; i < G_N_ELEMENTS (calls); i++)
				if (strcmp (calls[i].name, name) == 0)
					return read_call (r, calls[i].kind);
			return fail (r, "it only knows sqrt, exp, log, min and max");
		}
		property = _lrg_substance_property_intern (name);
		if (property == 0)
			return fail (r, "it asks for something that is no name");
		return add_step (r, STEP_ASK, 0.0, property);
	}
	return fail (r, c == '\0' ? "it ends too early" : "a number, a name or a bracket is missing");
}

static gboolean
read_power (Reader *r)
{
	if (!read_one (r))
		return FALSE;
	if (peek (r) != '^')
		return TRUE;
	r->at++;
	if (!read_one (r))
		return FALSE;
	return add_step (r, STEP_POW, 0.0, 0);
}

static gboolean
read_product (Reader *r)
{
	if (!read_power (r))
		return FALSE;
	for (;;)
	{
		const gchar c = peek (r);

		if (c != '*' && c != '/')
			return TRUE;
		r->at++;
		if (!read_power (r) || !add_step (r, c == '*' ? STEP_MUL : STEP_DIV, 0.0, 0))
			return FALSE;
	}
}

static gboolean
read_sum (Reader *r)
{
	if (!read_product (r))
		return FALSE;
	for (;;)
	{
		const gchar c = peek (r);

		if (c != '+' && c != '-')
			return TRUE;
		r->at++;
		if (!read_product (r) || !add_step (r, c == '+' ? STEP_ADD : STEP_SUB, 0.0, 0))
			return FALSE;
	}
}

SubstanceRule *
_lrg_substance_rule_new (const gchar  *text,
                         GError      **error)
{
	SubstanceRule *self = g_new0 (SubstanceRule, 1);
	Reader         r = { text, self, 0, 0, NULL };

	self->ref_count = 1;
	self->text = g_strndup (text, MAX_TEXT);
	if (strlen (text) > MAX_TEXT)
		fail (&r, "it is too long");
	else if (read_sum (&r) && peek (&r) != '\0')
		fail (&r, "something is left over at its end");
	if (r.wrong != NULL)
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "the rule \"%.80s\" cannot be read: %s", text, r.wrong);
		_lrg_substance_rule_unref (self);
		return NULL;
	}
	return self;
}

SubstanceRule *
_lrg_substance_rule_ref (SubstanceRule *self)
{
	g_atomic_int_inc (&self->ref_count);
	return self;
}

void
_lrg_substance_rule_unref (SubstanceRule *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test (&self->ref_count))
		return;
	g_free (self->text);
	g_free (self);
}

gdouble
_lrg_substance_rule_run (const SubstanceRule *self,
                         SubstanceRuleAsk     ask,
                         gpointer             data)
{
	gdouble stack[MAX_STACK + 1];
	guint   n = 0;
	guint   i;

	for (i = 0; i < self->n; i++)
	{
		const Step *step = &self->steps[i];

		switch (step->kind)
		{
		case STEP_NUMBER: stack[n++] = step->number; break;
		case STEP_ASK:
			stack[n] = ask (step->property, data);
			/* what is not known gives nothing known */
			if (!isfinite (stack[n]))
				return NAN;
			n++;
			break;
		case STEP_ADD: n--; stack[n - 1] += stack[n]; break;
		case STEP_SUB: n--; stack[n - 1] -= stack[n]; break;
		case STEP_MUL: n--; stack[n - 1] *= stack[n]; break;
		case STEP_DIV: n--; stack[n - 1] /= stack[n]; break;
		case STEP_POW: n--; stack[n - 1] = pow (stack[n - 1], stack[n]); break;
		case STEP_MIN: n--; stack[n - 1] = fmin (stack[n - 1], stack[n]); break;
		case STEP_MAX: n--; stack[n - 1] = fmax (stack[n - 1], stack[n]); break;
		case STEP_NEG: stack[n - 1] = -stack[n - 1]; break;
		case STEP_SQRT: stack[n - 1] = sqrt (stack[n - 1]); break;
		case STEP_EXP: stack[n - 1] = exp (stack[n - 1]); break;
		case STEP_LOG: stack[n - 1] = log (stack[n - 1]); break;
		default: return NAN;
		}
	}
	return n == 1 && isfinite (stack[0]) ? stack[0] : NAN;
}

const guint *
_lrg_substance_rule_get_inputs (const SubstanceRule *self,
                                guint               *out_n)
{
	*out_n = self->n_inputs;
	return self->inputs;
}

const gchar *
_lrg_substance_rule_get_text (const SubstanceRule *self)
{
	return self->text;
}
