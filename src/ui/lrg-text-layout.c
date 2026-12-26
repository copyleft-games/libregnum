/* lrg-text-layout.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTextLayout: styled, wrapped, proportional text with hit testing.
 *
 * Text and spans go in, lines of pieces come out. A piece is a stretch
 * of one line drawn with one font, size and colour. The text is never
 * parsed: styling comes only from spans given as byte ranges, so text
 * from an untrusted source cannot style, link or colour itself. Control
 * characters and explicit bidi overrides take no room and draw nothing.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-text-layout.h"
#include "lrg-text-layout-private.h"
#include "../paint/lrg-paint-emoji.h"

/* Smallest and largest font size a span's scale may produce */
#define MIN_SIZE (4.0f)
#define MAX_SIZE (256.0f)

/* A tab is this many digits wide, unless it was said otherwise */
#define TAB_WIDTH (4)

/* Baseline-to-baseline distance as a multiple of the font size */
#define DEFAULT_LINE_HEIGHT (1.4f)

typedef struct
{
	gsize              start;
	gsize              end;
	LrgTextLayoutStyle style;
	gboolean           has_color;
	GrlColor           color;
	gboolean           has_background;
	GrlColor           background;
	gfloat             scale;
	gchar             *link;
	gboolean           object;
	gfloat             width;
	gfloat             height;
	GrlTexture        *texture;
} Span;

/* Attr: what applies to a stretch of text once overlapping spans merge */
typedef struct
{
	gsize              start;
	gsize              end;
	LrgTextLayoutStyle style;
	gint               color;       /* index of the span giving it, -1 none */
	gint               background;
	gint               link;
	gint               object;
	gfloat             scale;
} Attr;

/* Unit: the smallest thing the line breaker moves */
typedef struct
{
	gsize    start;
	gsize    end;
	guint    attr;
	gfloat   width;
	gboolean space;        /* white space: hangs past the edge */
	gboolean blank;        /* draws nothing (tab, control characters) */
	gboolean break_after;
} Unit;

typedef struct
{
	gsize    start;
	gsize    end;
	guint    attr;
	gfloat   x;
	gfloat   width;
	gboolean blank;
	gboolean rtl;
} Piece;

typedef struct
{
	gsize    start;
	gsize    end;
	gfloat   y;
	gfloat   height;
	gfloat   baseline;     /* from the top of the line */
	gfloat   width;
	guint    first;
	guint    n_pieces;
	gboolean rtl;
} Line;

struct _LrgTextLayout
{
	GObject       parent_instance;

	gchar        *text;
	gsize         length;
	GArray       *spans;       /* Span */
	LrgPaintFont *regular;
	LrgPaintFont *bold;
	LrgPaintFont *italic;
	LrgPaintFont *mono;
	gfloat        size;
	gfloat        width;       /* <= 0: never wraps */
	gfloat        line_height;
	guint         max_lines;
	guint         tab_width;
	gboolean      reveal;

	gboolean      valid;
	GArray       *attrs;       /* Attr, covering the text without gaps */
	GArray       *lines;       /* Line */
	GArray       *pieces;      /* Piece */
	gfloat        out_width;
	gfloat        out_height;
	gboolean      ellipsized;
	gfloat        ellipsis_x;
	guint64       measured;    /* bytes given to a font to measure so far */
};

G_DEFINE_FINAL_TYPE (LrgTextLayout, lrg_text_layout, G_TYPE_OBJECT)

GType
lrg_text_layout_style_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GFlagsValue values[] = {
			{ LRG_TEXT_LAYOUT_STYLE_NONE, "LRG_TEXT_LAYOUT_STYLE_NONE", "none" },
			{ LRG_TEXT_LAYOUT_STYLE_BOLD, "LRG_TEXT_LAYOUT_STYLE_BOLD", "bold" },
			{ LRG_TEXT_LAYOUT_STYLE_ITALIC, "LRG_TEXT_LAYOUT_STYLE_ITALIC", "italic" },
			{ LRG_TEXT_LAYOUT_STYLE_MONO, "LRG_TEXT_LAYOUT_STYLE_MONO", "mono" },
			{ LRG_TEXT_LAYOUT_STYLE_UNDERLINE, "LRG_TEXT_LAYOUT_STYLE_UNDERLINE", "underline" },
			{ LRG_TEXT_LAYOUT_STYLE_STRIKE, "LRG_TEXT_LAYOUT_STYLE_STRIKE", "strike" },
			{ LRG_TEXT_LAYOUT_STYLE_CONCEAL, "LRG_TEXT_LAYOUT_STYLE_CONCEAL", "conceal" },
			{ 0, NULL, NULL }
		};
		GType id = g_flags_register_static (g_intern_static_string ("LrgTextLayoutStyle"), values);

		g_once_init_leave (&type, id);
	}
	return type;
}

/* ==========================================================================
 * Characters
 * ========================================================================== */

/* is_extender: joins the character before it (marks, joiners, skin tones) */
static gboolean
is_extender (gunichar c)
{
	GUnicodeType t;

	if (c < 0x300)
		return FALSE;
	if (c == 0x200D || c == 0x200C || (c >= 0xFE00 && c <= 0xFE0F) ||
	    (c >= 0x1F3FB && c <= 0x1F3FF) || (c >= 0xE0020 && c <= 0xE007F))
		return TRUE;
	t = g_unichar_type (c);
	return t == G_UNICODE_NON_SPACING_MARK || t == G_UNICODE_SPACING_MARK || t == G_UNICODE_ENCLOSING_MARK;
}

/* is_invisible: controls, soft hyphens and bidi overrides: no width, no ink */
static gboolean
is_invisible (gunichar c)
{
	return c < 0x20 || (c >= 0x7F && c <= 0x9F) || c == 0x00AD || c == 0x200E || c == 0x200F || c == 0x061C ||
	       c == 0x200B || c == 0xFEFF || (c >= 0x202A && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F);
}

/* is_rtl_char: strong right-to-left letters (Hebrew, Arabic and kin) */
static gboolean
is_rtl_char (gunichar c)
{
	return (c >= 0x0590 && c <= 0x08FF) || (c >= 0xFB1D && c <= 0xFDFF) ||
	       (c >= 0xFE70 && c <= 0xFEFE) || (c >= 0x10800 && c <= 0x10FFF) ||
	       (c >= 0x1E800 && c <= 0x1EFFF);
}

/* is_wide: scripts written without spaces, broken between characters */
static gboolean
is_wide (gunichar c)
{
	return c >= 0x1100 && g_unichar_iswide (c);
}

/* starts_rtl: the first strong character decides the direction */
static gboolean
starts_rtl (const gchar *text,
            gsize        start,
            gsize        end)
{
	const gchar *p;

	for (p = text + start; p < text + end; p = g_utf8_next_char (p))
	{
		gunichar c = g_utf8_get_char (p);

		if (is_rtl_char (c))
			return TRUE;
		if (g_unichar_isalpha (c))
			return FALSE;
	}
	return FALSE;
}

/**
 * lrg_text_next_grapheme:
 * @text: valid UTF-8
 * @index: a byte index at a character boundary
 *
 * The end of the character as a reader sees it: a letter with its
 * marks, a flag, or an emoji family count as one.
 *
 * Returns: the byte index after the grapheme at @index
 */
gsize
lrg_text_next_grapheme (const gchar *text,
                        gsize        index)
{
	const gchar *p;
	gunichar     c;
	gsize        n;

	g_return_val_if_fail (text != NULL, 0);

	p = text + index;
	if (*p == '\0')
		return index;

	n = lrg_paint_emoji_cluster_bytes (p, -1);
	if (n > 0)
		return index + n;

	c = g_utf8_get_char (p);
	p = g_utf8_next_char (p);
	if (c == '\r' && *p == '\n')
		return (gsize) (p + 1 - text);
	if (c == '\n')
		return (gsize) (p - text);
	while (*p != '\0' && is_extender (g_utf8_get_char (p)))
		p = g_utf8_next_char (p);
	return (gsize) (p - text);
}

/**
 * lrg_text_previous_grapheme:
 * @text: valid UTF-8
 * @index: a byte index at a character boundary
 *
 * Returns: the byte index where the grapheme before @index starts
 */
gsize
lrg_text_previous_grapheme (const gchar *text,
                            gsize        index)
{
	const gchar *start;
	const gchar *p;
	gsize        at;
	gsize        next;

	g_return_val_if_fail (text != NULL, 0);

	if (index == 0)
		return 0;

	/* Clusters only parse forwards: back up to a character that always
	 * starts one (a line start or plain ASCII), then walk up to @index */
	start = p = text + index;
	do
	{
		p = g_utf8_prev_char (p);
	}
	while (p > text && (gsize) (start - p) < 128 &&
	       ((guchar) *p >= 0x80 || (guchar) p[-1] >= 0x80 || *p == '\n'));

	at = (gsize) (p - text);
	for (;;)
	{
		next = lrg_text_next_grapheme (text, at);
		if (next >= index || next == at)
			return at;
		at = next;
	}
}

/* char_class: words are runs of one class: letters, spaces, the rest */
static gint
char_class (gunichar c)
{
	if (g_unichar_isspace (c))
		return 0;
	if (g_unichar_isalnum (c) || c == '_' || is_extender (c))
		return 1;
	return 2;
}

/**
 * lrg_text_word_bounds:
 * @text: valid UTF-8
 * @index: a byte index at a character boundary
 * @start: (out): start of the word around @index
 * @end: (out): its end
 *
 * What a double click selects: the run of letters and digits, of
 * punctuation, or of white space at @index.
 */
void
lrg_text_word_bounds (const gchar *text,
                      gsize        index,
                      gsize       *start,
                      gsize       *end)
{
	const gchar *p;
	const gchar *q;
	gint         cls;

	g_return_if_fail (text != NULL);

	p = text + index;
	if (*p == '\0' && index > 0)
		p = g_utf8_prev_char (p);
	q = p;
	if (*p != '\0')
	{
		cls = char_class (g_utf8_get_char (p));
		while (p > text)
		{
			const gchar *b = g_utf8_prev_char (p);

			if (*b == '\n' || char_class (g_utf8_get_char (b)) != cls)
				break;
			p = b;
		}
		while (*q != '\0' && *q != '\n' && char_class (g_utf8_get_char (q)) == cls)
			q = g_utf8_next_char (q);
	}
	if (start != NULL)
		*start = (gsize) (p - text);
	if (end != NULL)
		*end = (gsize) (q - text);
}

/* ==========================================================================
 * Fonts and measuring
 * ========================================================================== */

static void
span_clear (gpointer data)
{
	Span *s = data;

	g_clear_pointer (&s->link, g_free);
	g_clear_object (&s->texture);
}

static void
invalidate (LrgTextLayout *self)
{
	self->valid = FALSE;
}

/* font_for: the face of @style; *@thicken when bold must be faked */
static LrgPaintFont *
font_for (LrgTextLayout      *self,
          LrgTextLayoutStyle  style,
          gboolean           *thicken)
{
	LrgPaintFont *regular = self->regular != NULL ? self->regular : lrg_paint_font_get_default ();
	gboolean      bold = (style & LRG_TEXT_LAYOUT_STYLE_BOLD) != 0;

	if (thicken != NULL)
		*thicken = FALSE;
	if ((style & LRG_TEXT_LAYOUT_STYLE_MONO) && self->mono != NULL)
	{
		if (thicken != NULL)
			*thicken = bold;
		return self->mono;
	}
	if (bold && self->bold != NULL)
		return self->bold;
	if (thicken != NULL)
		*thicken = bold;
	if ((style & LRG_TEXT_LAYOUT_STYLE_ITALIC) && self->italic != NULL)
		return self->italic;
	return regular;
}

static gfloat
attr_size (LrgTextLayout *self,
           const Attr    *a)
{
	return CLAMP (self->size * a->scale, MIN_SIZE, MAX_SIZE);
}

/* measure: advance of a byte range drawn with @a */
static gfloat
measure (LrgTextLayout *self,
         const Attr    *a,
         gsize          start,
         gsize          end)
{
	LrgPaintFont *font;
	gfloat        w = 0.0f;

	if (end <= start)
		return 0.0f;
	if (a->object >= 0)
		return g_array_index (self->spans, Span, a->object).width;
	self->measured += end - start;
	font = font_for (self, a->style, NULL);
	if (font == NULL)
		return (gfloat) g_utf8_strlen (self->text + start, (gssize) (end - start)) * attr_size (self, a) * 0.5f;
	lrg_paint_font_measure_text (font, self->text + start, (gssize) (end - start), attr_size (self, a), 0.0f,
	                             LRG_TEXT_DIRECTION_AUTO, &w, NULL);
	return w;
}

/* tab_column: a digit's advance: one column of a fixed-width font */
static gfloat
tab_column (LrgTextLayout *self,
            const Attr    *a)
{
	LrgPaintFont *font = font_for (self, a->style, NULL);
	gfloat        w = 0.0f;

	if (font == NULL)
		return attr_size (self, a) * 0.5f;
	lrg_paint_font_measure_text (font, "0", 1, attr_size (self, a), 0.0f, LRG_TEXT_DIRECTION_LTR, &w, NULL);
	return w;
}

/* piece_measure: @end may lie anywhere inside the piece */
static gfloat
piece_prefix (LrgTextLayout *self,
              const Piece   *p,
              gsize          end)
{
	if (end >= p->end)
		return p->width;
	if (p->blank || end <= p->start)
		return 0.0f;
	return measure (self, &g_array_index (self->attrs, Attr, p->attr), p->start, end);
}

/* ==========================================================================
 * Layout
 * ========================================================================== */

static gint
compare_sizes (gconstpointer a,
               gconstpointer b)
{
	gsize x = *(const gsize *) a;
	gsize y = *(const gsize *) b;

	return x < y ? -1 : x > y;
}

typedef struct
{
	gsize start;
	guint index;
} SpanRef;

static gint
compare_refs (gconstpointer a,
              gconstpointer b)
{
	const SpanRef *x = a;
	const SpanRef *y = b;

	if (x->start != y->start)
		return x->start < y->start ? -1 : 1;
	return x->index < y->index ? -1 : x->index > y->index;
}

static gint
compare_uints (gconstpointer a,
               gconstpointer b)
{
	guint x = *(const guint *) a;
	guint y = *(const guint *) b;

	return x < y ? -1 : x > y;
}

/*
 * build_attrs:
 *
 * Merges the spans into consecutive stretches. A sweep over the span
 * edges with the set of open spans, so many small spans (highlighted
 * code) stay cheap. Where spans overlap, styles add up and the span
 * added last gives colour, background and link; scales multiply.
 */
static void
build_attrs (LrgTextLayout *self)
{
	g_autoptr(GArray) edges = g_array_new (FALSE, FALSE, sizeof (gsize));
	g_autoptr(GArray) refs = g_array_new (FALSE, FALSE, sizeof (SpanRef));
	g_autoptr(GArray) open = g_array_new (FALSE, FALSE, sizeof (guint));
	gsize             zero = 0;
	guint             next = 0;
	guint             i;

	g_array_set_size (self->attrs, 0);
	g_array_append_val (edges, zero);
	g_array_append_val (edges, self->length);
	for (i = 0; i < self->spans->len; i++)
	{
		Span   *s = &g_array_index (self->spans, Span, i);
		SpanRef r;

		r.start = s->start;
		r.index = i;
		g_array_append_val (refs, r);
		g_array_append_val (edges, s->start);
		g_array_append_val (edges, s->end);
	}
	g_array_sort (edges, compare_sizes);
	g_array_sort (refs, compare_refs);

	for (i = 0; i + 1 < edges->len; i++)
	{
		gsize start = g_array_index (edges, gsize, i);
		gsize end = g_array_index (edges, gsize, i + 1);
		Attr  a;
		guint k;

		if (start == end)
			continue;

		/* Close what ended, open what starts here */
		for (k = open->len; k > 0; k--)
			if (g_array_index (self->spans, Span, g_array_index (open, guint, k - 1)).end <= start)
				g_array_remove_index (open, k - 1);
		while (next < refs->len && g_array_index (refs, SpanRef, next).start <= start)
		{
			guint index = g_array_index (refs, SpanRef, next).index;

			if (g_array_index (self->spans, Span, index).end > start)
				g_array_append_val (open, index);
			next++;
		}
		g_array_sort (open, compare_uints);

		memset (&a, 0, sizeof (a));
		a.start = start;
		a.end = end;
		a.color = a.background = a.link = a.object = -1;
		a.scale = 1.0f;
		for (k = 0; k < open->len; k++)
		{
			guint index = g_array_index (open, guint, k);
			Span *s = &g_array_index (self->spans, Span, index);

			a.style |= s->style;
			a.scale *= s->scale;
			if (s->has_color)
				a.color = (gint) index;
			if (s->has_background)
				a.background = (gint) index;
			if (s->link != NULL)
				a.link = (gint) index;
			if (s->object)
				a.object = (gint) index;
		}
		g_array_append_val (self->attrs, a);
	}
}

/* add_unit: measured, except for blanks */
static void
add_unit (LrgTextLayout *self,
          GArray        *units,
          gsize          start,
          gsize          end,
          guint          attr,
          gboolean       space,
          gboolean       blank,
          gboolean       break_after)
{
	Unit u;

	u.start = start;
	u.end = end;
	u.attr = attr;
	u.space = space;
	u.blank = blank;
	u.break_after = break_after;
	u.width = blank ? 0.0f : measure (self, &g_array_index (self->attrs, Attr, attr), start, end);
	g_array_append_val (units, u);
}

/*
 * build_units:
 *
 * Splits the paragraph [@start, @end) into words, spaces and blanks.
 * Lines may break after white space, after a hyphen or slash inside a
 * word, and around characters of scripts written without spaces.
 */
static void
build_units (LrgTextLayout *self,
             gsize          start,
             gsize          end,
             guint         *attr,
             GArray        *units)
{
	gsize pos = start;

	g_array_set_size (units, 0);
	while (pos < end)
	{
		Attr       *a;
		gsize       stop;
		gsize       at;
		gunichar    c;
		gboolean    space;

		while (g_array_index (self->attrs, Attr, *attr).end <= pos)
			(*attr)++;
		a = &g_array_index (self->attrs, Attr, *attr);
		stop = MIN (end, a->end);

		if (a->object >= 0)
		{
			add_unit (self, units, pos, stop, *attr, FALSE, FALSE, TRUE);
			pos = stop;
			continue;
		}

		c = g_utf8_get_char (self->text + pos);
		if (c == '\t')
		{
			add_unit (self, units, pos, pos + 1, *attr, TRUE, TRUE, TRUE);
			g_array_index (units, Unit, units->len - 1).width =
				(gfloat) self->tab_width * tab_column (self, a);
			pos++;
			continue;
		}
		if (is_invisible (c))
		{
			gsize n = (gsize) (g_utf8_next_char (self->text + pos) - self->text);

			add_unit (self, units, pos, n, *attr, FALSE, TRUE, FALSE);
			pos = n;
			continue;
		}

		space = g_unichar_isspace (c) && c != 0xA0 && c != 0x202F;
		at = pos;
		while (at < stop)
		{
			gunichar d = g_utf8_get_char (self->text + at);
			gboolean s = g_unichar_isspace (d) && d != 0xA0 && d != 0x202F;
			gboolean wide = is_wide (d);

			if (d == '\t' || is_invisible (d) || s != space || (wide && at > pos))
				break;
			at = MIN (stop, lrg_text_next_grapheme (self->text, at));
			if (wide || ((d == '-' || d == '/') && at - pos > 1))
				break;
		}
		{
			gunichar last = g_utf8_get_char (g_utf8_prev_char (self->text + at));
			gboolean brk = space || is_wide (c) || last == '-' || last == '/' ||
			               (at < end && is_wide (g_utf8_get_char (self->text + at)));

			add_unit (self, units, pos, at, *attr, space, FALSE, brk);
		}
		pos = at;
	}
}

/* line_begin: opens a line at the current end of the pieces */
static void
line_begin (LrgTextLayout *self,
            Line          *line,
            gsize          start,
            gfloat         y,
            gboolean       rtl)
{
	memset (line, 0, sizeof (*line));
	line->start = line->end = start;
	line->y = y;
	line->first = self->pieces->len;
	line->rtl = rtl;
}

/* line_add: appends a stretch, merging it with the piece before it */
static void
line_add (LrgTextLayout *self,
          Line          *line,
          const Unit    *u,
          gsize          start,
          gsize          end)
{
	Piece p;

	line->end = end;
	if (self->pieces->len > line->first && !u->blank)
	{
		Piece *last = &g_array_index (self->pieces, Piece, self->pieces->len - 1);

		if (last->attr == u->attr && !last->blank && last->end == start &&
		    g_array_index (self->attrs, Attr, u->attr).object < 0)
		{
			last->end = end;
			return;
		}
	}
	p.start = start;
	p.end = end;
	p.attr = u->attr;
	p.blank = u->blank;
	p.x = 0.0f;
	p.width = u->blank ? u->width : 0.0f;
	p.rtl = FALSE;
	g_array_append_val (self->pieces, p);
}

/*
 * line_finish:
 *
 * Measures the merged pieces, places them (from the right in a
 * right-to-left paragraph) and works out the line's height.
 */
static void
line_finish (LrgTextLayout *self,
             Line          *line)
{
	LrgPaintFont *base = font_for (self, LRG_TEXT_LAYOUT_STYLE_NONE, NULL);
	gfloat        ascent = base != NULL ? lrg_paint_font_get_ascent (base, self->size) : self->size * 0.8f;
	gfloat        height = self->size * self->line_height;
	gfloat        above = ascent;
	gfloat        below = self->size - ascent;
	gfloat        x = 0.0f;
	guint         i;

	line->n_pieces = self->pieces->len - line->first;
	for (i = 0; i < line->n_pieces; i++)
	{
		Piece *p = &g_array_index (self->pieces, Piece, line->first + i);
		Attr  *a = &g_array_index (self->attrs, Attr, p->attr);

		if (!p->blank)
		{
			p->width = measure (self, a, p->start, p->end);
			p->rtl = starts_rtl (self->text, p->start, p->end);
		}
		p->x = x;
		x += p->width;

		if (a->object >= 0)
		{
			gfloat h = g_array_index (self->spans, Span, a->object).height;

			/* Pictures no taller than a line sit centred on the text */
			if (h <= height)
				continue;
			above = MAX (above, h - below);
		}
		else if (a->scale != 1.0f)
		{
			LrgPaintFont *f = font_for (self, a->style, NULL);
			gfloat        s = attr_size (self, a);
			gfloat        up = f != NULL ? lrg_paint_font_get_ascent (f, s) : s * 0.8f;

			above = MAX (above, up);
			below = MAX (below, s - up);
			height = MAX (height, s * self->line_height);
		}
	}
	line->width = x;
	line->height = MAX (height, above + below + (self->line_height - 1.0f) * self->size);
	line->baseline = (line->height - above - below) * 0.5f + above;

	if (line->rtl)
	{
		gfloat right = self->width > 0.0f ? MAX (self->width, x) : x;

		for (i = 0; i < line->n_pieces; i++)
		{
			Piece *p = &g_array_index (self->pieces, Piece, line->first + i);

			p->x = right - p->x - p->width;
		}
	}
	line->height = ceilf (line->height);
	g_array_append_val (self->lines, *line);
}

/*
 * fit:
 *
 * How much of [@start, @end) fits @room (at least one grapheme). The
 * search starts at *@guess graphemes, what fitted the line before this
 * one, and leaves there what it found. It never measures much more than
 * what it returns, so breaking a word of any length into lines costs in
 * proportion to the word: the text may come from a stranger.
 */
static gsize
fit (LrgTextLayout *self,
     const Attr    *a,
     gsize          start,
     gsize          end,
     gfloat         room,
     guint         *guess)
{
	g_autoptr(GArray) cuts = g_array_new (FALSE, FALSE, sizeof (gsize));
	gsize             at = MIN (end, lrg_text_next_grapheme (self->text, start));
	gfloat            low_width = 0.0f;
	gfloat            high_width = 0.0f;
	guint             step = MAX (*guess, 1);
	guint             low = 0;       /* the last cut known to fit */
	guint             high = 0;      /* one known not to, 0: none yet */
	guint             round;

	g_array_append_val (cuts, at);

	/* Forwards in growing steps until something is too wide */
	while (high == 0 && at < end)
	{
		guint  want = low + step;
		gfloat w;

		while (cuts->len <= want && at < end)
		{
			at = MIN (end, lrg_text_next_grapheme (self->text, at));
			g_array_append_val (cuts, at);
		}
		w = measure (self, a, start, at);
		if (w > room)
		{
			high = cuts->len - 1;
			high_width = w;
		}
		else
		{
			step = low == 0 ? MAX (step / 8, 1) : step * 2;
			low = cuts->len - 1;
			low_width = w;
		}
	}

	/* Between the two: where the widths say the edge is, and every third
	 * time in the middle, for text whose widths say little */
	for (round = 0; high > low + 1; round++)
	{
		guint  mid = low + (high - low) / 2;
		gfloat w;

		if (round % 3 != 2 && high_width > low_width)
		{
			gfloat part = (room - low_width) / (high_width - low_width);

			mid = low + (guint) (CLAMP (part, 0.0f, 1.0f) * (gfloat) (high - low));
			mid = CLAMP (mid, low + 1, high - 1);
		}
		w = measure (self, a, start, g_array_index (cuts, gsize, mid));
		if (w > room)
		{
			high = mid;
			high_width = w;
		}
		else
		{
			low = mid;
			low_width = w;
		}
	}
	*guess = low + 1;
	return g_array_index (cuts, gsize, low);
}

/*
 * apply_max_lines:
 *
 * Drops the lines past the limit and shortens the last one so an
 * ellipsis fits behind it.
 */
static void
apply_max_lines (LrgTextLayout *self)
{
	LrgPaintFont *font = font_for (self, LRG_TEXT_LAYOUT_STYLE_NONE, NULL);
	Line         *last;
	gfloat        dots = 0.0f;
	gfloat        room;
	guint         guess = 1;

	self->ellipsized = FALSE;
	if (self->max_lines == 0 || self->lines->len <= self->max_lines)
		return;

	g_array_set_size (self->lines, self->max_lines);
	last = &g_array_index (self->lines, Line, self->max_lines - 1);
	g_array_set_size (self->pieces, last->first + last->n_pieces);
	self->ellipsized = TRUE;
	if (font != NULL)
		lrg_paint_font_measure_text (font, "\xe2\x80\xa6", -1, self->size, 0.0f, LRG_TEXT_DIRECTION_LTR,
		                             &dots, NULL);
	room = self->width > 0.0f ? MAX (0.0f, self->width - dots) : G_MAXFLOAT;

	/* Right-to-left lines keep their text and put the mark on the left */
	if (last->rtl)
	{
		self->ellipsis_x = MAX (0.0f, self->width - last->width - dots);
		return;
	}
	while (last->n_pieces > 0)
	{
		Piece *p = &g_array_index (self->pieces, Piece, last->first + last->n_pieces - 1);

		if (p->x + p->width <= room)
			break;
		if (p->x < room && !p->blank && g_array_index (self->attrs, Attr, p->attr).object < 0)
		{
			p->end = fit (self, &g_array_index (self->attrs, Attr, p->attr), p->start, p->end, room - p->x,
			              &guess);
			p->width = measure (self, &g_array_index (self->attrs, Attr, p->attr), p->start, p->end);
			if (p->x + p->width <= room)
				break;
		}
		last->n_pieces--;
		g_array_set_size (self->pieces, last->first + last->n_pieces);
	}
	if (last->n_pieces > 0)
	{
		Piece *p = &g_array_index (self->pieces, Piece, last->first + last->n_pieces - 1);

		self->ellipsis_x = p->x + p->width;
		last->end = p->end;
	}
	else
	{
		self->ellipsis_x = 0.0f;
		last->end = last->start;
	}
	last->width = self->ellipsis_x + dots;
}

/* past_max_lines: more lines than are shown are there: the rest of the
 * text, the one paragraph it may be included, needs no laying out */
static gboolean
past_max_lines (LrgTextLayout *self)
{
	return self->max_lines > 0 && self->lines->len > self->max_lines;
}

/* ensure: lays the text out when anything changed since the last time */
static void
ensure (LrgTextLayout *self)
{
	g_autoptr(GArray) units = NULL;
	gfloat            limit = self->width > 0.0f ? self->width : G_MAXFLOAT;
	gfloat            y = 0.0f;
	gsize             pos = 0;
	guint             attr = 0;
	guint             guess = 1;
	guint             i;

	if (self->valid)
		return;
	self->valid = TRUE;
	g_array_set_size (self->lines, 0);
	g_array_set_size (self->pieces, 0);
	build_attrs (self);
	units = g_array_new (FALSE, FALSE, sizeof (Unit));

	/* One paragraph per newline; a trailing one leaves an empty line */
	for (;;)
	{
		const gchar *nl = memchr (self->text + pos, '\n', self->length - pos);
		gsize        end = nl != NULL ? (gsize) (nl - self->text) : self->length;
		gboolean     rtl = starts_rtl (self->text, pos, end);
		gfloat       x = 0.0f;
		Line         line;
		guint        u = 0;

		build_units (self, pos, end, &attr, units);
		line_begin (self, &line, pos, y, rtl);
		while (u < units->len)
		{
			Unit  *first = &g_array_index (units, Unit, u);
			gfloat word = 0.0f;
			guint  n = u;

			if (first->space)
			{
				line_add (self, &line, first, first->start, first->end);
				x += first->width;
				u++;
				continue;
			}

			/* A word is everything up to the next place to break */
			while (n < units->len && !g_array_index (units, Unit, n).space)
			{
				word += g_array_index (units, Unit, n).width;
				if (g_array_index (units, Unit, n++).break_after)
					break;
			}
			if (x > 0.0f && x + word > limit)
			{
				line_finish (self, &line);
				if (past_max_lines (self))
					goto laid_out;
				y += g_array_index (self->lines, Line, self->lines->len - 1).height;
				line_begin (self, &line, first->start, y, rtl);
				x = 0.0f;
			}
			for (; u < n; u++)
			{
				Unit *w = &g_array_index (units, Unit, u);
				Attr *a = &g_array_index (self->attrs, Attr, w->attr);
				gsize at = w->start;

				if (w->blank || a->object >= 0 || x + w->width <= limit)
				{
					line_add (self, &line, w, w->start, w->end);
					x += w->width;
					continue;
				}

				/* Longer than a whole line: break between graphemes */
				while (at < w->end)
				{
					gsize cut;

					if (x > 0.0f && x + measure (self, a, at, MIN (w->end, lrg_text_next_grapheme (self->text, at))) > limit)
						cut = at;
					else
						cut = fit (self, a, at, w->end, limit - x, &guess);
					if (cut > at)
						line_add (self, &line, w, at, cut);
					if (cut >= w->end)
					{
						x += measure (self, a, at, cut);
						break;
					}
					line_finish (self, &line);
					if (past_max_lines (self))
						goto laid_out;
					y += g_array_index (self->lines, Line, self->lines->len - 1).height;
					line_begin (self, &line, cut, y, rtl);
					x = 0.0f;
					at = cut;
				}
			}
		}
		line_finish (self, &line);
		y += g_array_index (self->lines, Line, self->lines->len - 1).height;
		if (nl == NULL || past_max_lines (self))
			break;
		pos = end + 1;
	}

laid_out:
	apply_max_lines (self);
	self->out_width = 0.0f;
	self->out_height = 0.0f;
	for (i = 0; i < self->lines->len; i++)
	{
		Line *l = &g_array_index (self->lines, Line, i);

		self->out_width = MAX (self->out_width, l->rtl && self->width > 0.0f ? self->width : l->width);
		self->out_height = l->y + l->height;
	}
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_text_layout_finalize (GObject *object)
{
	LrgTextLayout *self = LRG_TEXT_LAYOUT (object);

	g_clear_pointer (&self->text, g_free);
	g_clear_pointer (&self->spans, g_array_unref);
	g_clear_pointer (&self->attrs, g_array_unref);
	g_clear_pointer (&self->lines, g_array_unref);
	g_clear_pointer (&self->pieces, g_array_unref);
	g_clear_object (&self->regular);
	g_clear_object (&self->bold);
	g_clear_object (&self->italic);
	g_clear_object (&self->mono);

	G_OBJECT_CLASS (lrg_text_layout_parent_class)->finalize (object);
}

static void
lrg_text_layout_class_init (LrgTextLayoutClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_text_layout_finalize;
}

static void
lrg_text_layout_init (LrgTextLayout *self)
{
	self->text = g_strdup ("");
	self->spans = g_array_new (FALSE, TRUE, sizeof (Span));
	g_array_set_clear_func (self->spans, span_clear);
	self->attrs = g_array_new (FALSE, FALSE, sizeof (Attr));
	self->lines = g_array_new (FALSE, FALSE, sizeof (Line));
	self->pieces = g_array_new (FALSE, FALSE, sizeof (Piece));
	self->size = 15.0f;
	self->line_height = DEFAULT_LINE_HEIGHT;
	self->tab_width = TAB_WIDTH;
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

/**
 * lrg_text_layout_new:
 * @text: (nullable): the text
 *
 * Returns: (transfer full): a new layout of @text without spans
 */
LrgTextLayout *
lrg_text_layout_new (const gchar *text)
{
	LrgTextLayout *self = g_object_new (LRG_TYPE_TEXT_LAYOUT, NULL);

	if (text != NULL)
		lrg_text_layout_set_text (self, text);
	return self;
}

/**
 * lrg_text_layout_get_text:
 * @self: an #LrgTextLayout
 *
 * Returns: (transfer none): the text; byte indices refer to it
 */
const gchar *
lrg_text_layout_get_text (LrgTextLayout *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_LAYOUT (self), NULL);
	return self->text;
}

/**
 * lrg_text_layout_set_text:
 * @self: an #LrgTextLayout
 * @text: (nullable): the new text
 *
 * Replaces the text and drops all spans. Invalid UTF-8 is replaced by
 * U+FFFD first, so indices then refer to the repaired text.
 */
void
lrg_text_layout_set_text (LrgTextLayout *self,
                          const gchar   *text)
{
	gchar *copy;

	g_return_if_fail (LRG_IS_TEXT_LAYOUT (self));

	copy = g_utf8_make_valid (text != NULL ? text : "", -1);
	g_free (self->text);
	self->text = copy;
	self->length = strlen (copy);
	g_array_set_size (self->spans, 0);
	invalidate (self);
}

/**
 * lrg_text_layout_clear_spans:
 * @self: an #LrgTextLayout
 *
 * Removes every span and object.
 */
void
lrg_text_layout_clear_spans (LrgTextLayout *self)
{
	g_return_if_fail (LRG_IS_TEXT_LAYOUT (self));
	g_array_set_size (self->spans, 0);
	invalidate (self);
}

/* snap: a byte index inside the text, moved back to a character start */
static gsize
snap (LrgTextLayout *self,
      gsize          index)
{
	index = MIN (index, self->length);
	while (index > 0 && ((guchar) self->text[index] & 0xC0) == 0x80)
		index--;
	return index;
}

/**
 * lrg_text_layout_add_span:
 * @self: an #LrgTextLayout
 * @start: first byte
 * @end: byte after the last
 * @style: how the range is drawn
 * @color: (nullable): text colour, or %NULL to keep it
 * @background: (nullable): colour behind the text, or %NULL
 * @scale: font size factor (1 keeps it)
 * @link: (nullable): what lrg_text_layout_link_at() reports, or %NULL
 *
 * Styles a byte range. Out-of-range indices are clamped, empty ranges
 * ignored. Overlapping spans combine: styles add up, scales multiply,
 * and the span added last decides colour, background and link.
 */
void
lrg_text_layout_add_span (LrgTextLayout      *self,
                          gsize               start,
                          gsize               end,
                          LrgTextLayoutStyle  style,
                          const GrlColor     *color,
                          const GrlColor     *background,
                          gfloat              scale,
                          const gchar        *link)
{
	Span s;

	g_return_if_fail (LRG_IS_TEXT_LAYOUT (self));

	memset (&s, 0, sizeof (s));
	s.start = snap (self, start);
	s.end = snap (self, end);
	if (s.start >= s.end)
		return;
	s.style = style;
	s.scale = scale > 0.0f ? scale : 1.0f;
	if (color != NULL)
	{
		s.has_color = TRUE;
		s.color = *color;
	}
	if (background != NULL)
	{
		s.has_background = TRUE;
		s.background = *background;
	}
	s.link = g_strdup (link);
	g_array_append_val (self->spans, s);
	invalidate (self);
}

/**
 * lrg_text_layout_add_object:
 * @self: an #LrgTextLayout
 * @start: first byte of the text the picture stands for
 * @end: byte after the last
 * @width: width in the line
 * @height: height in the line
 * @texture: (nullable): the picture, or %NULL to only reserve the room
 *
 * Shows a picture in place of a byte range (a custom emoji and its
 * `:shortcode:`). Copying the range still gives the text.
 */
void
lrg_text_layout_add_object (LrgTextLayout *self,
                            gsize          start,
                            gsize          end,
                            gfloat         width,
                            gfloat         height,
                            GrlTexture    *texture)
{
	Span s;

	g_return_if_fail (LRG_IS_TEXT_LAYOUT (self));
	g_return_if_fail (texture == NULL || GRL_IS_TEXTURE (texture));

	memset (&s, 0, sizeof (s));
	s.start = snap (self, start);
	s.end = snap (self, end);
	if (s.start >= s.end)
		return;
	s.scale = 1.0f;
	s.object = TRUE;
	s.width = MAX (0.0f, width);
	s.height = MAX (0.0f, height);
	s.texture = texture != NULL ? g_object_ref (texture) : NULL;
	g_array_append_val (self->spans, s);
	invalidate (self);
}

/**
 * lrg_text_layout_get_n_spans:
 * @self: an #LrgTextLayout
 *
 * Returns: how many spans and objects were added
 */
guint
lrg_text_layout_get_n_spans (LrgTextLayout *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_LAYOUT (self), 0);
	return self->spans->len;
}

/**
 * lrg_text_layout_set_fonts:
 * @self: an #LrgTextLayout
 * @regular: (nullable): the text face, or %NULL for the default font
 * @bold: (nullable): the bold face, or %NULL to thicken @regular
 * @italic: (nullable): the italic face, or %NULL to use @regular
 * @mono: (nullable): the monospace face, or %NULL to use @regular
 */
void
lrg_text_layout_set_fonts (LrgTextLayout *self,
                           LrgPaintFont  *regular,
                           LrgPaintFont  *bold,
                           LrgPaintFont  *italic,
                           LrgPaintFont  *mono)
{
	gboolean changed = FALSE;

	g_return_if_fail (LRG_IS_TEXT_LAYOUT (self));

	changed |= g_set_object (&self->regular, regular);
	changed |= g_set_object (&self->bold, bold);
	changed |= g_set_object (&self->italic, italic);
	changed |= g_set_object (&self->mono, mono);
	if (changed)
		invalidate (self);
}

/**
 * lrg_text_layout_get_font_size:
 * @self: an #LrgTextLayout
 *
 * Returns: the font size
 */
gfloat
lrg_text_layout_get_font_size (LrgTextLayout *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_LAYOUT (self), 0.0f);
	return self->size;
}

/**
 * lrg_text_layout_set_font_size:
 * @self: an #LrgTextLayout
 * @size: font size in canvas units
 */
void
lrg_text_layout_set_font_size (LrgTextLayout *self,
                               gfloat         size)
{
	g_return_if_fail (LRG_IS_TEXT_LAYOUT (self));

	size = CLAMP (size, MIN_SIZE, MAX_SIZE);
	if (self->size == size)
		return;
	self->size = size;
	invalidate (self);
}

/**
 * lrg_text_layout_get_tab_width:
 * @self: an #LrgTextLayout
 *
 * Returns: how many digits a tab is wide
 *
 * Since: 0.36.1
 */
guint
lrg_text_layout_get_tab_width (LrgTextLayout *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_LAYOUT (self), 0);
	return self->tab_width;
}

/**
 * lrg_text_layout_set_tab_width:
 * @self: an #LrgTextLayout
 * @columns: 1 to 16; it is 4 at first
 *
 * How far a tab goes, in digits of the font it is written in.
 *
 * Since: 0.36.1
 */
void
lrg_text_layout_set_tab_width (LrgTextLayout *self,
                               guint          columns)
{
	g_return_if_fail (LRG_IS_TEXT_LAYOUT (self));

	columns = CLAMP (columns, 1, 16);
	if (self->tab_width == columns)
		return;
	self->tab_width = columns;
	invalidate (self);
}

/**
 * lrg_text_layout_get_width:
 * @self: an #LrgTextLayout
 *
 * Returns: the width lines wrap at; 0 or less when they do not
 */
gfloat
lrg_text_layout_get_width (LrgTextLayout *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_LAYOUT (self), 0.0f);
	return self->width;
}

/**
 * lrg_text_layout_set_width:
 * @self: an #LrgTextLayout
 * @width: width to wrap at; 0 or less never wraps
 */
void
lrg_text_layout_set_width (LrgTextLayout *self,
                           gfloat         width)
{
	g_return_if_fail (LRG_IS_TEXT_LAYOUT (self));

	if (self->width == width)
		return;
	self->width = width;
	invalidate (self);
}

/**
 * lrg_text_layout_set_line_height:
 * @self: an #LrgTextLayout
 * @factor: line height as a multiple of the font size (default 1.4)
 */
void
lrg_text_layout_set_line_height (LrgTextLayout *self,
                                 gfloat         factor)
{
	g_return_if_fail (LRG_IS_TEXT_LAYOUT (self));

	factor = MAX (1.0f, factor);
	if (self->line_height == factor)
		return;
	self->line_height = factor;
	invalidate (self);
}

/**
 * lrg_text_layout_set_max_lines:
 * @self: an #LrgTextLayout
 * @max_lines: lines shown at most, 0 for all
 *
 * Text that needs more ends in an ellipsis.
 */
void
lrg_text_layout_set_max_lines (LrgTextLayout *self,
                               guint          max_lines)
{
	g_return_if_fail (LRG_IS_TEXT_LAYOUT (self));

	if (self->max_lines == max_lines)
		return;
	self->max_lines = max_lines;
	invalidate (self);
}

/**
 * lrg_text_layout_is_ellipsized:
 * @self: an #LrgTextLayout
 *
 * Returns: whether text was cut off at the line limit
 */
gboolean
lrg_text_layout_is_ellipsized (LrgTextLayout *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_LAYOUT (self), FALSE);
	ensure (self);
	return self->ellipsized;
}

/**
 * lrg_text_layout_set_reveal:
 * @self: an #LrgTextLayout
 * @reveal: whether concealed spans show their text
 */
void
lrg_text_layout_set_reveal (LrgTextLayout *self,
                            gboolean       reveal)
{
	g_return_if_fail (LRG_IS_TEXT_LAYOUT (self));
	self->reveal = reveal;
}

/**
 * lrg_text_layout_get_size:
 * @self: an #LrgTextLayout
 * @width: (out) (optional): widest line
 * @height: (out) (optional): height of all lines
 */
void
lrg_text_layout_get_size (LrgTextLayout *self,
                          gfloat        *width,
                          gfloat        *height)
{
	g_return_if_fail (LRG_IS_TEXT_LAYOUT (self));

	ensure (self);
	if (width != NULL)
		*width = self->out_width;
	if (height != NULL)
		*height = self->out_height;
}

/**
 * lrg_text_layout_get_n_lines:
 * @self: an #LrgTextLayout
 *
 * Returns: the number of lines; empty text has one
 */
guint
lrg_text_layout_get_n_lines (LrgTextLayout *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_LAYOUT (self), 0);
	ensure (self);
	return self->lines->len;
}

/**
 * lrg_text_layout_get_line:
 * @self: an #LrgTextLayout
 * @line: line number
 * @start: (out) (optional): its first byte
 * @end: (out) (optional): the byte after its last (before a newline)
 * @y: (out) (optional): its top
 * @height: (out) (optional): its height
 *
 * Returns: %FALSE when there is no such line
 */
gboolean
lrg_text_layout_get_line (LrgTextLayout *self,
                          guint          line,
                          gsize         *start,
                          gsize         *end,
                          gfloat        *y,
                          gfloat        *height)
{
	Line *l;

	g_return_val_if_fail (LRG_IS_TEXT_LAYOUT (self), FALSE);

	ensure (self);
	if (line >= self->lines->len)
		return FALSE;
	l = &g_array_index (self->lines, Line, line);
	if (start != NULL)
		*start = l->start;
	if (end != NULL)
		*end = l->end;
	if (y != NULL)
		*y = l->y;
	if (height != NULL)
		*height = l->height;
	return TRUE;
}

/**
 * lrg_text_layout_get_line_at:
 * @self: an #LrgTextLayout
 * @index: a byte index
 *
 * Returns: the line holding @index; where a line wrapped, the later one
 */
guint
lrg_text_layout_get_line_at (LrgTextLayout *self,
                             gsize          index)
{
	guint lo = 0;
	guint hi;

	g_return_val_if_fail (LRG_IS_TEXT_LAYOUT (self), 0);

	ensure (self);
	hi = self->lines->len;
	while (hi - lo > 1)
	{
		guint mid = (lo + hi) / 2;

		if (g_array_index (self->lines, Line, mid).start <= index)
			lo = mid;
		else
			hi = mid;
	}
	return lo;
}

/* line_at_y: the line at @y, the nearest one outside the text */
static Line *
line_at_y (LrgTextLayout *self,
           gfloat         y)
{
	guint i;

	for (i = 0; i + 1 < self->lines->len; i++)
	{
		Line *l = &g_array_index (self->lines, Line, i);

		if (y < l->y + l->height)
			return l;
	}
	return &g_array_index (self->lines, Line, self->lines->len - 1);
}

/**
 * lrg_text_layout_index_at:
 * @self: an #LrgTextLayout
 * @x: position relative to the layout
 * @y: position relative to the layout
 *
 * Returns: the byte index nearest to the point, always between graphemes
 */
gsize
lrg_text_layout_index_at (LrgTextLayout *self,
                          gfloat         x,
                          gfloat         y)
{
	Line  *l;
	Piece *best = NULL;
	gfloat distance = G_MAXFLOAT;
	gfloat into;
	gsize  at;
	guint  i;
	guint  low = 0;
	guint  high;
	g_autoptr(GArray) cuts = NULL;

	g_return_val_if_fail (LRG_IS_TEXT_LAYOUT (self), 0);

	ensure (self);
	l = line_at_y (self, y);
	for (i = 0; i < l->n_pieces; i++)
	{
		Piece *p = &g_array_index (self->pieces, Piece, l->first + i);
		gfloat d = x < p->x ? p->x - x : (x > p->x + p->width ? x - p->x - p->width : 0.0f);

		if (d < distance)
		{
			distance = d;
			best = p;
		}
	}
	if (best == NULL)
		return l->start;

	into = best->rtl ? best->x + best->width - x : x - best->x;
	if (best->blank || g_array_index (self->attrs, Attr, best->attr).object >= 0)
		return into * 2.0f < best->width ? best->start : best->end;

	/* The first grapheme whose middle is past the point: halving, since a
	 * line that does not wrap may be as long as the text */
	cuts = g_array_new (FALSE, FALSE, sizeof (gsize));
	for (at = best->start; at < best->end; at = MIN (best->end, lrg_text_next_grapheme (self->text, at)))
		g_array_append_val (cuts, at);
	high = cuts->len;
	g_array_append_val (cuts, best->end);
	while (low < high)
	{
		guint  mid = low + (high - low) / 2;
		gfloat before = piece_prefix (self, best, g_array_index (cuts, gsize, mid));
		gfloat after = piece_prefix (self, best, g_array_index (cuts, gsize, mid + 1));

		if (into < (before + after) * 0.5f)
			high = mid;
		else
			low = mid + 1;
	}
	return g_array_index (cuts, gsize, low);
}

/**
 * lrg_text_layout_get_cursor:
 * @self: an #LrgTextLayout
 * @index: a byte index
 * @x: (out) (optional): where a caret before that byte stands
 * @y: (out) (optional): top of its line
 * @height: (out) (optional): height of its line
 */
void
lrg_text_layout_get_cursor (LrgTextLayout *self,
                            gsize          index,
                            gfloat        *x,
                            gfloat        *y,
                            gfloat        *height)
{
	Line  *l;
	gfloat at;
	guint  i;

	g_return_if_fail (LRG_IS_TEXT_LAYOUT (self));

	ensure (self);
	index = snap (self, index);
	l = &g_array_index (self->lines, Line, lrg_text_layout_get_line_at (self, index));
	at = l->rtl && self->width > 0.0f ? self->width : 0.0f;
	for (i = 0; i < l->n_pieces; i++)
	{
		Piece *p = &g_array_index (self->pieces, Piece, l->first + i);
		gfloat into;

		if (index < p->start)
			break;
		into = piece_prefix (self, p, index);
		at = p->rtl ? p->x + p->width - into : p->x + into;
		if (index < p->end)
			break;
	}
	if (x != NULL)
		*x = at;
	if (y != NULL)
		*y = l->y;
	if (height != NULL)
		*height = l->height;
}

/**
 * lrg_text_layout_link_at:
 * @self: an #LrgTextLayout
 * @x: position relative to the layout
 * @y: position relative to the layout
 *
 * Returns: (transfer none) (nullable): the link of the text under the
 *   point, or %NULL
 */
const gchar *
lrg_text_layout_link_at (LrgTextLayout *self,
                         gfloat         x,
                         gfloat         y)
{
	Line *l;
	guint i;

	g_return_val_if_fail (LRG_IS_TEXT_LAYOUT (self), NULL);

	ensure (self);
	if (y < 0.0f || y >= self->out_height)
		return NULL;
	l = line_at_y (self, y);
	for (i = 0; i < l->n_pieces; i++)
	{
		Piece *p = &g_array_index (self->pieces, Piece, l->first + i);
		Attr  *a = &g_array_index (self->attrs, Attr, p->attr);

		/* what is covered cannot be followed: nobody saw where it leads */
		if (x >= p->x && x < p->x + p->width)
			return a->link >= 0 && (self->reveal || !(a->style & LRG_TEXT_LAYOUT_STYLE_CONCEAL)) ? g_array_index (self->spans, Span, a->link).link : NULL;
	}
	return NULL;
}

/**
 * lrg_text_layout_foreach_rect:
 * @self: an #LrgTextLayout
 * @start: first byte
 * @end: byte after the last
 * @func: (scope call): called for every rectangle
 * @user_data: user data for @func
 *
 * The area a byte range covers, for drawing selections and highlights.
 */
void
lrg_text_layout_foreach_rect (LrgTextLayout         *self,
                              gsize                  start,
                              gsize                  end,
                              LrgTextLayoutRectFunc  func,
                              gpointer               user_data)
{
	guint i;

	g_return_if_fail (LRG_IS_TEXT_LAYOUT (self));
	g_return_if_fail (func != NULL);

	ensure (self);
	for (i = 0; i < self->lines->len && start < end; i++)
	{
		Line  *l = &g_array_index (self->lines, Line, i);
		gfloat left = G_MAXFLOAT;
		gfloat right = -G_MAXFLOAT;
		guint  k;

		if (l->end < start || l->start >= end)
			continue;
		for (k = 0; k < l->n_pieces; k++)
		{
			Piece *p = &g_array_index (self->pieces, Piece, l->first + k);
			gfloat a;
			gfloat b;

			if (p->end <= start || p->start >= end)
				continue;
			a = piece_prefix (self, p, MAX (start, p->start));
			b = piece_prefix (self, p, MIN (end, p->end));
			if (p->rtl)
			{
				left = MIN (left, p->x + p->width - b);
				right = MAX (right, p->x + p->width - a);
			}
			else
			{
				left = MIN (left, p->x + a);
				right = MAX (right, p->x + b);
			}
		}

		/* A selected line break shows as a sliver after the text */
		if (end > l->end && l->end < self->length && self->text[l->end] == '\n')
		{
			if (right < left)
			{
				left = l->rtl ? MAX (0.0f, self->width - self->size * 0.4f) : l->width;
				right = left;
			}
			right += self->size * 0.4f;
		}
		if (right > left)
			func (left, l->y, right - left, l->height, user_data);
	}
}

/*
 * paint_chips:
 *
 * The backgrounds of a line's spans, under all of its text. Words of one
 * span that touch share a chip: one a word would overlap at the spaces,
 * where a see-through colour then shows twice.
 */
static void
paint_chips (LrgTextLayout  *self,
             LrgPaintList   *list,
             const Line     *l,
             gfloat          x,
             gfloat          y,
             gsize           start,
             gsize           end,
             const GrlColor *color)
{
	gint   span = -1;
	gfloat left = 0.0f;
	gfloat right = 0.0f;
	guint  k;

	for (k = 0; k <= l->n_pieces; k++)
	{
		const Piece *p = k < l->n_pieces ? &g_array_index (self->pieces, Piece, l->first + k) : NULL;
		const Attr  *a = p != NULL ? &g_array_index (self->attrs, Attr, p->attr) : NULL;
		gint         mine = -1;
		gfloat       from = 0.0f;
		gfloat       to = 0.0f;

		if (p != NULL && p->end > start && p->start < end && !p->blank && a->object < 0)
		{
			gfloat f = piece_prefix (self, p, MAX (start, p->start));
			gfloat t = piece_prefix (self, p, MIN (end, p->end));

			from = p->rtl ? p->x + p->width - t : p->x + f;
			to = from + t - f;
			mine = t > f ? a->background : -1;
		}
		if (mine >= 0 && mine == span && from <= right + 1.0f && to >= left - 1.0f)
		{
			left = MIN (left, from);
			right = MAX (right, to);
			continue;
		}
		if (span >= 0)
		{
			GrlColor bg = g_array_index (self->spans, Span, span).background;

			bg.a = (guint8) ((guint) bg.a * color->a / 255);
			lrg_paint_list_rect (list, x + left - 3.0f, y + l->y + 1.0f, right - left + 6.0f, l->height - 2.0f, 5.0f, &bg);
		}
		span = mine;
		left = from;
		right = to;
	}
}

/*
 * paint_piece:
 *
 * One piece: its text, then the lines over and under it.
 */
static void
paint_piece (LrgTextLayout  *self,
             LrgPaintList   *list,
             const Line     *l,
             const Piece    *p,
             gfloat          x,
             gfloat          y,
             gsize           start,
             gsize           end,
             const GrlColor *color)
{
	Attr             *a = &g_array_index (self->attrs, Attr, p->attr);
	LrgPaintTextStyle style;
	LrgPaintFont     *font;
	GrlColor          ink = *color;
	gboolean          thicken;
	gfloat            size = attr_size (self, a);
	gfloat            from = piece_prefix (self, p, start);
	gfloat            to = piece_prefix (self, p, end);
	gfloat            left = x + (p->rtl ? p->x + p->width - to : p->x + from);
	gfloat            w = to - from;
	gfloat            base = y + l->y + l->baseline;
	gfloat            up;

	if (p->blank || w <= 0.0f)
		return;
	if (a->object >= 0)
	{
		Span *s = &g_array_index (self->spans, Span, a->object);

		if (s->texture != NULL)
			lrg_paint_list_image (list, s->texture, NULL, left,
			                      s->height <= l->height ? y + l->y + (l->height - s->height) * 0.5f
			                                             : base - s->height + (self->size * 0.2f),
			                      s->width, s->height, 0.0f, NULL);
		return;
	}

	if (a->color >= 0)
	{
		ink = g_array_index (self->spans, Span, a->color).color;
		ink.a = (guint8) ((guint) ink.a * color->a / 255);
	}
	if ((a->style & LRG_TEXT_LAYOUT_STYLE_CONCEAL) && !self->reveal)
	{
		lrg_paint_list_rect (list, left, y + l->y + 2.0f, w, l->height - 4.0f, 4.0f, &ink);
		return;
	}

	font = font_for (self, a->style, &thicken);
	if (font == NULL)
		return;
	up = lrg_paint_font_get_ascent (font, size);
	lrg_paint_text_style_init (&style, &ink);
	style.direction = LRG_TEXT_DIRECTION_AUTO;
	if (thicken)
	{
		style.outline_width = MIN (size * 0.035f, lrg_paint_font_get_max_effect (font, size));
		style.outline_color = ink;
	}
	lrg_paint_font_draw_text (font, list, self->text + start, (gssize) (end - start), left, base - up, size, &style);

	if (a->style & LRG_TEXT_LAYOUT_STYLE_UNDERLINE)
		lrg_paint_list_rect (list, left, roundf (base + size * 0.12f), w, MAX (1.0f, roundf (size / 15.0f)), 0.0f, &ink);
	if (a->style & LRG_TEXT_LAYOUT_STYLE_STRIKE)
		lrg_paint_list_rect (list, left, roundf (base - size * 0.28f), w, MAX (1.0f, roundf (size / 15.0f)), 0.0f, &ink);
}

/**
 * lrg_text_layout_paint_range:
 * @self: an #LrgTextLayout
 * @list: the paint list
 * @x: left edge of the layout
 * @y: top edge of the layout
 * @start: first byte drawn
 * @end: byte after the last one drawn
 * @color: colour of text without a colour of its own; its alpha applies
 *   to everything
 *
 * Draws part of the text where lrg_text_layout_paint() would put it.
 */
void
lrg_text_layout_paint_range (LrgTextLayout  *self,
                             LrgPaintList   *list,
                             gfloat          x,
                             gfloat          y,
                             gsize           start,
                             gsize           end,
                             const GrlColor *color)
{
	gfloat cy = 0.0f;
	gfloat ch = 0.0f;
	guint  i;

	g_return_if_fail (LRG_IS_TEXT_LAYOUT (self));
	g_return_if_fail (LRG_IS_PAINT_LIST (list));
	g_return_if_fail (color != NULL);

	ensure (self);
	lrg_paint_list_get_clip (list, NULL, &cy, NULL, &ch);
	for (i = 0; i < self->lines->len; i++)
	{
		Line *l = &g_array_index (self->lines, Line, i);
		guint k;

		/* Lines outside the clip cost nothing */
		if (y + l->y + l->height < cy)
			continue;
		if (y + l->y > cy + ch)
			break;
		paint_chips (self, list, l, x, y, start, end, color);
		for (k = 0; k < l->n_pieces; k++)
		{
			Piece *p = &g_array_index (self->pieces, Piece, l->first + k);

			if (p->end > start && p->start < end)
				paint_piece (self, list, l, p, x, y, MAX (start, p->start), MIN (end, p->end), color);
		}
	}

	if (self->ellipsized && end >= self->length && self->lines->len > 0)
	{
		Line             *l = &g_array_index (self->lines, Line, self->lines->len - 1);
		LrgPaintFont     *font = font_for (self, LRG_TEXT_LAYOUT_STYLE_NONE, NULL);
		LrgPaintTextStyle style;

		lrg_paint_text_style_init (&style, color);
		if (font != NULL)
			lrg_paint_font_draw_text (font, list, "\xe2\x80\xa6", -1, x + self->ellipsis_x,
			                          y + l->y + l->baseline - lrg_paint_font_get_ascent (font, self->size),
			                          self->size, &style);
	}
}

/**
 * lrg_text_layout_paint:
 * @self: an #LrgTextLayout
 * @list: the paint list
 * @x: left edge
 * @y: top edge
 * @color: colour of text without a colour of its own; its alpha applies
 *   to everything
 *
 * Draws the text. Lines outside the list's clip are skipped.
 */
void
lrg_text_layout_paint (LrgTextLayout  *self,
                       LrgPaintList   *list,
                       gfloat          x,
                       gfloat          y,
                       const GrlColor *color)
{
	lrg_text_layout_paint_range (self, list, x, y, 0, G_MAXSIZE, color);
}

void
_lrg_text_layout_copy_look (LrgTextLayout *self,
                            LrgTextLayout *from)
{
	lrg_text_layout_set_fonts (self, from->regular, from->bold, from->italic, from->mono);
	lrg_text_layout_set_font_size (self, from->size);
	lrg_text_layout_set_line_height (self, from->line_height);
	lrg_text_layout_set_width (self, from->width);
	lrg_text_layout_set_tab_width (self, from->tab_width);
}

/* _lrg_text_layout_get_measured: the bytes measured since @self was made,
 * for the tests: laying out has to cost in proportion to the text */
guint64
_lrg_text_layout_get_measured (LrgTextLayout *self)
{
	g_return_val_if_fail (LRG_IS_TEXT_LAYOUT (self), 0);

	return self->measured;
}
