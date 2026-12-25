/* lrg-substance-unit.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Numbers with units, as people write them.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-substance-private.h"

#define G0 (9.80665)

typedef struct
{
	const gchar *symbol;
	gdouble      factor;
	gint         dims[6];     /* kg, m, s, K, A, angle; halves */
	gboolean     prefixes;
	gdouble      offset;
} Symbol;

static const Symbol symbols[] = {
	{ "1", 1.0, { 0 }, FALSE, 0.0 },
	{ "%", 0.01, { 0 }, FALSE, 0.0 },
	{ "m", 1.0, { 0, 2 }, TRUE, 0.0 },
	{ "g", 1e-3, { 2 }, TRUE, 0.0 },
	{ "s", 1.0, { 0, 0, 2 }, TRUE, 0.0 },
	{ "K", 1.0, { 0, 0, 0, 2 }, TRUE, 0.0 },
	{ "A", 1.0, { 0, 0, 0, 0, 2 }, TRUE, 0.0 },
	{ "N", 1.0, { 2, 2, -4 }, TRUE, 0.0 },
	{ "Pa", 1.0, { 2, -2, -4 }, TRUE, 0.0 },
	{ "J", 1.0, { 2, 4, -4 }, TRUE, 0.0 },
	{ "W", 1.0, { 2, 4, -6 }, TRUE, 0.0 },
	{ "V", 1.0, { 2, 4, -6, 0, -2 }, TRUE, 0.0 },
	{ "ohm", 1.0, { 2, 4, -6, 0, -4 }, TRUE, 0.0 },
	{ "\316\251", 1.0, { 2, 4, -6, 0, -4 }, TRUE, 0.0 },
	{ "S", 1.0, { -2, -4, 6, 0, 4 }, TRUE, 0.0 },
	{ "Hz", 1.0, { 0, 0, -2 }, TRUE, 0.0 },
	{ "rayl", 1.0, { 2, -4, -2 }, TRUE, 0.0 },
	{ "C", 1.0, { 0, 0, 0, 2 }, FALSE, 273.15 },
	{ "\302\260C", 1.0, { 0, 0, 0, 2 }, FALSE, 273.15 },
	{ "F", 5.0 / 9.0, { 0, 0, 0, 2 }, FALSE, 459.67 * 5.0 / 9.0 },
	{ "\302\260F", 5.0 / 9.0, { 0, 0, 0, 2 }, FALSE, 459.67 * 5.0 / 9.0 },
	{ "bar", 1e5, { 2, -2, -4 }, TRUE, 0.0 },
	{ "psi", 6894.757293, { 2, -2, -4 }, FALSE, 0.0 },
	{ "ksi", 6894757.293, { 2, -2, -4 }, FALSE, 0.0 },
	{ "HB", G0 * 1e6, { 2, -2, -4 }, FALSE, 0.0 },
	{ "HV", G0 * 1e6, { 2, -2, -4 }, FALSE, 0.0 },
	{ "t", 1e3, { 2 }, FALSE, 0.0 },
	{ "lb", 0.45359237, { 2 }, FALSE, 0.0 },
	{ "in", 0.0254, { 0, 2 }, FALSE, 0.0 },
	{ "ft", 0.3048, { 0, 2 }, FALSE, 0.0 },
	{ "l", 1e-3, { 0, 6 }, TRUE, 0.0 },
	{ "L", 1e-3, { 0, 6 }, TRUE, 0.0 },
	{ "min", 60.0, { 0, 0, 2 }, FALSE, 0.0 },
	{ "h", 3600.0, { 0, 0, 2 }, FALSE, 0.0 },
	{ "hour", 3600.0, { 0, 0, 2 }, FALSE, 0.0 },
	{ "day", 86400.0, { 0, 0, 2 }, FALSE, 0.0 },
	{ "year", 31557600.0, { 0, 0, 2 }, FALSE, 0.0 },
	{ "years", 31557600.0, { 0, 0, 2 }, FALSE, 0.0 },
	{ "degrees", 1.0, { 0, 0, 0, 0, 0, 2 }, FALSE, 0.0 },
	{ "deg", 1.0, { 0, 0, 0, 0, 0, 2 }, FALSE, 0.0 },
	{ "\302\260", 1.0, { 0, 0, 0, 0, 0, 2 }, FALSE, 0.0 },
	/* a count, like any other */
	{ "mol", 1.0, { 0 }, FALSE, 0.0 },
	{ "rad", 57.29577951308232, { 0, 0, 0, 0, 0, 2 }, FALSE, 0.0 }
};

static const struct
{
	const gchar *symbol;
	gdouble      factor;
} prefixes[] = {
	{ "T", 1e12 }, { "G", 1e9 }, { "M", 1e6 }, { "k", 1e3 }, { "h", 1e2 }, { "d", 1e-1 }, { "c", 1e-2 }, { "m", 1e-3 },
	{ "u", 1e-6 }, { "\302\265", 1e-6 }, { "\316\274", 1e-6 }, { "n", 1e-9 }, { "p", 1e-12 }
};

typedef struct
{
	const gchar *at;
	guint        depth;
	guint        terms;
	gchar       *unknown;      /* a symbol nobody knows */
} Reader;

static const Symbol *
find_symbol (const gchar *text,
             gsize        n,
             gdouble     *out_prefix)
{
	guint i;
	guint k;

	*out_prefix = 1.0;
	for (i = 0; i < G_N_ELEMENTS (symbols); i++)
		if (strlen (symbols[i].symbol) == n && strncmp (symbols[i].symbol, text, n) == 0)
			return &symbols[i];
	for (k = 0; k < G_N_ELEMENTS (prefixes); k++)
	{
		const gsize p = strlen (prefixes[k].symbol);

		if (n <= p || strncmp (prefixes[k].symbol, text, p) != 0)
			continue;
		for (i = 0; i < G_N_ELEMENTS (symbols); i++)
			if (symbols[i].prefixes && strlen (symbols[i].symbol) == n - p && strncmp (symbols[i].symbol, text + p, n - p) == 0)
			{
				*out_prefix = prefixes[k].factor;
				return &symbols[i];
			}
	}
	return NULL;
}

static void
skip_blanks (Reader *r)
{
	while (*r->at == ' ')
		r->at++;
}

/* The exponent behind a symbol, in halves: 3, ^3, ^-1, ^1/2, ^0.5 and the small
 * raised 2 and 3.  FALSE for one that is none. */
static gboolean
read_exponent (Reader *r,
               gint   *out_halves)
{
	gboolean raised = FALSE;
	gint     sign = 1;
	gint     n = 0;
	guint    digits = 0;

	*out_halves = 2;
	if (g_str_has_prefix (r->at, "\302\262") || g_str_has_prefix (r->at, "\302\263"))
	{
		*out_halves = r->at[1] == '\262' ? 4 : 6;
		r->at += 2;
		return TRUE;
	}
	if (*r->at == '^')
	{
		raised = TRUE;
		r->at++;
	}
	if (*r->at == '-' && g_ascii_isdigit (r->at[1]))
	{
		sign = -1;
		r->at++;
	}
	while (g_ascii_isdigit (*r->at) && digits < 3)
	{
		n = 10 * n + (*r->at++ - '0');
		digits++;
	}
	if (digits == 0)
		return !raised;
	if (n > 12)
		return FALSE;
	*out_halves = 2 * sign * n;
	if (raised && g_str_has_prefix (r->at, "/2") && !g_ascii_isdigit (r->at[2]))
	{
		*out_halves = sign * n;
		r->at += 2;
	}
	else if (raised && g_str_has_prefix (r->at, ".5"))
	{
		*out_halves = sign * (2 * n + 1);
		r->at += 2;
	}
	return TRUE;
}

static gboolean read_product (Reader        *r,
                              SubstanceUnit *out);

static gboolean
read_term (Reader        *r,
           SubstanceUnit *out)
{
	const gchar  *start = r->at;
	const Symbol *symbol;
	gdouble       prefix;
	gint          halves;
	guint         i;

	if (++r->terms > 16)
		return FALSE;
	if (*r->at == '(')
	{
		if (++r->depth > 4)
			return FALSE;
		r->at++;
		if (!read_product (r, out) || *r->at != ')')
			return FALSE;
		r->at++;
		r->depth--;
		return TRUE;
	}
	if (*r->at == '1' || *r->at == '%')
		r->at++;
	else
	{
		/* letters, the degree sign, Greek; not the raised digits */
		while (g_ascii_isalpha (*r->at) || ((guchar) *r->at >= 0x80 && !g_str_has_prefix (r->at, "\302\262") &&
		                                    !g_str_has_prefix (r->at, "\302\263") && !g_str_has_prefix (r->at, "\302\267")))
			r->at++;
	}
	if (r->at == start)
		return FALSE;
	symbol = find_symbol (start, (gsize) (r->at - start), &prefix);
	if (symbol == NULL)
	{
		r->unknown = g_strndup (start, MIN ((gsize) (r->at - start), 32));
		return FALSE;
	}
	if (*start == '1' || *start == '%')
		halves = 2;
	else if (!read_exponent (r, &halves))
		return FALSE;
	out->factor = pow (prefix * symbol->factor, 0.5 * halves);
	for (i = 0; i < 6; i++)
		out->dims[i] = symbol->dims[i] * halves / 2;
	/* a half of an odd half is no unit anybody means */
	for (i = 0; i < 6; i++)
		if (symbol->dims[i] * halves % 2 != 0)
			return FALSE;
	out->offset = halves == 2 ? symbol->offset : 0.0;
	return TRUE;
}

static gboolean
read_product (Reader        *r,
              SubstanceUnit *out)
{
	gboolean first = TRUE;

	memset (out, 0, sizeof *out);
	out->factor = 1.0;
	for (;;)
	{
		SubstanceUnit one;
		gint          sign = 1;
		guint         i;

		skip_blanks (r);
		if (*r->at == '\0' || *r->at == ')')
			return !first;
		if (*r->at == '/' && !first)
		{
			sign = -1;
			r->at++;
		}
		else if (*r->at == '*' && !first)
			r->at++;
		else if (g_str_has_prefix (r->at, "\302\267") && !first)
			r->at += 2;
		skip_blanks (r);
		if (!read_term (r, &one))
			return FALSE;
		out->factor *= sign > 0 ? one.factor : 1.0 / one.factor;
		for (i = 0; i < 6; i++)
			out->dims[i] += sign * one.dims[i];
		/* a scale of temperature only stands alone */
		out->offset = first ? one.offset : 0.0;
		first = FALSE;
	}
}

/* "gpa" is GPa and "KG" kg: the unit that is written alike but for large and small. */
static gchar *
meant_unit (const gchar *text)
{
	const guint n = (guint) strlen (text);
	guint       i;
	guint       k;

	for (i = 0; i < G_N_ELEMENTS (symbols); i++)
	{
		if (g_ascii_strcasecmp (symbols[i].symbol, text) == 0)
			return g_strdup (symbols[i].symbol);
		for (k = 0; symbols[i].prefixes && k < G_N_ELEMENTS (prefixes); k++)
		{
			g_autofree gchar *whole = g_strconcat (prefixes[k].symbol, symbols[i].symbol, NULL);

			if (strlen (whole) == n && g_ascii_strcasecmp (whole, text) == 0)
				return g_steal_pointer (&whole);
		}
	}
	return NULL;
}

gboolean
_lrg_substance_unit_parse (const gchar    *text,
                           SubstanceUnit  *out,
                           GError        **error)
{
	Reader            r = { text, 0, 0, NULL };
	g_autofree gchar *unknown = NULL;
	gboolean          good;

	good = strlen (text) <= 64 && read_product (&r, out) && *r.at == '\0' && isfinite (out->factor) && out->factor > 0.0;
	unknown = r.unknown;
	if (good)
		return TRUE;
	if (unknown != NULL)
	{
		g_autofree gchar *meant = meant_unit (unknown);

		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_UNIT, "there is no unit \"%s\"%s%s%s", unknown, meant != NULL ? "; did you mean \"" : "",
		             meant != NULL ? meant : "", meant != NULL ? "\"?" : "");
	}
	else
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_UNIT, "\"%.40s\" is no unit", text);
	return FALSE;
}

gboolean
lrg_substance_parse_number (const gchar  *text,
                            const gchar  *unit,
                            gdouble      *out_value,
                            GError      **error)
{
	SubstanceUnit has;
	SubstanceUnit wants;
	const gchar  *at;
	const gchar  *digits;
	gchar        *end;
	gdouble       v;
	gboolean      same;

	g_return_val_if_fail (text != NULL && out_value != NULL, FALSE);
	*out_value = NAN;
	at = text;
	while (*at == ' ')
		at++;
	digits = at + (*at == '-' || *at == '+' ? 1 : 0);
	/* strtod also takes "nan", "inf" and 0x10, which are not meant */
	if (!g_ascii_isdigit (*digits == '.' ? digits[1] : *digits) || (*digits == '0' && (digits[1] == 'x' || digits[1] == 'X')))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "\"%.40s\" is no number", text);
		return FALSE;
	}
	v = g_ascii_strtod (at, &end);
	if (!isfinite (v) || *end == ',' || *end == '_')
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "\"%.40s\" is no number%s", text,
		             isfinite (v) ? "; write 3200 or 3.2, without commas" : "");
		return FALSE;
	}
	while (*end == ' ')
		end++;
	if (*end == '\0')
	{
		*out_value = v;
		return TRUE;
	}
	if (!_lrg_substance_unit_parse (end, &has, error))
	{
		if (unit != NULL)
			g_prefix_error (error, "\"%.40s\": ", text);
		return FALSE;
	}
	if (unit == NULL || *unit == '\0')
		unit = "1";
	if (!_lrg_substance_unit_parse (unit, &wants, error))
		return FALSE;
	same = memcmp (has.dims, wants.dims, sizeof has.dims) == 0;
	if (!same)
	{
		if (strcmp (unit, "1") == 0)
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_UNIT, "\"%.40s\": this is a number without a unit", text);
		else
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_UNIT, "\"%.40s\": \"%.40s\" does not measure this, the unit is %s", text, end, unit);
		return FALSE;
	}
	v = (v * has.factor + has.offset - wants.offset) / wants.factor;
	if (!isfinite (v))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "\"%.40s\" is out of all bounds", text);
		return FALSE;
	}
	*out_value = v;
	return TRUE;
}

gchar *
lrg_substance_format_number (gdouble      value,
                             const gchar *unit)
{
	static const struct
	{
		const gchar *unit;
		const gchar *shown;
		gdouble      least;     /* from here on */
		gdouble      factor;
	} shown[] = {
		{ "Pa", "GPa", 1e9, 1e9 },
		{ "Pa", "MPa", 1e5, 1e6 },
		{ "Pa", "kPa", 1e3, 1e3 },
		{ "Pa m^1/2", "MPa m^1/2", 1e4, 1e6 },
		{ "J/kg", "MJ/kg", 1e6, 1e6 },
		{ "J/kg", "kJ/kg", 1e3, 1e3 },
		{ "m", "m", 1.0, 1.0 },
		{ "m", "mm", 1e-4, 1e-3 },
		{ "m", "um", 0.0, 1e-6 },
		{ "m/s", "m/s", 1e-3, 1.0 },
		{ "m/s", "mm/year", 0.0, 1e-3 / 31557600.0 },
		{ "1/s", "1/s", 1e-3, 1.0 },
		{ "1/s", "1/year", 0.0, 1.0 / 31557600.0 }
	};
	gchar number[G_ASCII_DTOSTR_BUF_SIZE];
	guint i;

	if (!isfinite (value))
		return g_strdup ("not known");
	if (unit == NULL || *unit == '\0' || strcmp (unit, "1") == 0)
		return g_strdup (g_ascii_formatd (number, sizeof number, "%.6g", value));
	if (strcmp (unit, "K") == 0)
	{
		g_ascii_formatd (number, sizeof number, "%.7g", value - 273.15);
		return g_strdup_printf ("%s C", number);
	}
	for (i = 0; value != 0.0 && i < G_N_ELEMENTS (shown); i++)
		if (strcmp (unit, shown[i].unit) == 0 && fabs (value) >= shown[i].least)
			return g_strdup_printf ("%s %s", g_ascii_formatd (number, sizeof number, "%.6g", value / shown[i].factor), shown[i].shown);
	return g_strdup_printf ("%s %s", g_ascii_formatd (number, sizeof number, "%.6g", value), unit);
}
