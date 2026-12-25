/* lrg-paint-outline.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A glyph's outline, flattened to line segments, and from it the distance
 * of every pixel to the nearest edge. Exact over the whole spread, so it
 * needs no widening as raylib's fields do; the encoding is the same.
 */

#include "config.h"

#include "lrg-paint-outline.h"

#ifdef LRG_HAS_HARFBUZZ

#include <math.h>

/* Lines a curve becomes; at the base size each is about a pixel long */
#define QUAD_STEPS  (8)
#define CUBIC_STEPS (12)

/* No glyph has more: a font from anywhere may say otherwise */
#define MAX_SEGMENTS (20000)
#define MAX_SIDE     (512)

typedef struct
{
	gfloat x0;
	gfloat y0;
	gfloat x1;
	gfloat y1;
} Segment;

typedef struct
{
	GArray *segments;
	gfloat  scale;
	gfloat  x;
	gfloat  y;
} Pen;

/* pen_line: pixels, y downwards */
static void
pen_line (Pen    *pen,
          gfloat  x,
          gfloat  y)
{
	Segment s;

	s.x0 = pen->x;
	s.y0 = pen->y;
	s.x1 = x;
	s.y1 = y;
	pen->x = x;
	pen->y = y;
	if (pen->segments->len < MAX_SEGMENTS && (s.x0 != s.x1 || s.y0 != s.y1))
		g_array_append_val (pen->segments, s);
}

static void
on_move (hb_draw_funcs_t *funcs,
         void            *data,
         hb_draw_state_t *state,
         float            x,
         float            y,
         void            *user_data)
{
	Pen *pen = data;

	(void) funcs;
	(void) state;
	(void) user_data;
	pen->x = x * pen->scale;
	pen->y = -y * pen->scale;
}

static void
on_line (hb_draw_funcs_t *funcs,
         void            *data,
         hb_draw_state_t *state,
         float            x,
         float            y,
         void            *user_data)
{
	Pen *pen = data;

	(void) funcs;
	(void) state;
	(void) user_data;
	pen_line (pen, x * pen->scale, -y * pen->scale);
}

static void
on_quad (hb_draw_funcs_t *funcs,
         void            *data,
         hb_draw_state_t *state,
         float            cx,
         float            cy,
         float            x,
         float            y,
         void            *user_data)
{
	Pen   *pen = data;
	gfloat x0 = pen->x;
	gfloat y0 = pen->y;
	gfloat s = pen->scale;
	gint   i;

	(void) funcs;
	(void) state;
	(void) user_data;
	for (i = 1; i <= QUAD_STEPS; i++)
	{
		gfloat t = (gfloat) i / (gfloat) QUAD_STEPS;
		gfloat u = 1.0f - t;

		pen_line (pen, u * u * x0 + 2.0f * u * t * cx * s + t * t * x * s,
		          u * u * y0 - 2.0f * u * t * cy * s - t * t * y * s);
	}
}

static void
on_cubic (hb_draw_funcs_t *funcs,
          void            *data,
          hb_draw_state_t *state,
          float            ax,
          float            ay,
          float            bx,
          float            by,
          float            x,
          float            y,
          void            *user_data)
{
	Pen   *pen = data;
	gfloat x0 = pen->x;
	gfloat y0 = pen->y;
	gfloat s = pen->scale;
	gint   i;

	(void) funcs;
	(void) state;
	(void) user_data;
	for (i = 1; i <= CUBIC_STEPS; i++)
	{
		gfloat t = (gfloat) i / (gfloat) CUBIC_STEPS;
		gfloat u = 1.0f - t;

		pen_line (pen,
		          u * u * u * x0 + 3.0f * u * u * t * ax * s + 3.0f * u * t * t * bx * s + t * t * t * x * s,
		          u * u * u * y0 - 3.0f * u * u * t * ay * s - 3.0f * u * t * t * by * s - t * t * t * y * s);
	}
}

static hb_draw_funcs_t *
draw_funcs (void)
{
	static hb_draw_funcs_t *funcs = NULL;

	if (g_once_init_enter_pointer (&funcs))
	{
		hb_draw_funcs_t *made = hb_draw_funcs_create ();

		hb_draw_funcs_set_move_to_func (made, on_move, NULL, NULL);
		hb_draw_funcs_set_line_to_func (made, on_line, NULL, NULL);
		hb_draw_funcs_set_quadratic_to_func (made, on_quad, NULL, NULL);
		hb_draw_funcs_set_cubic_to_func (made, on_cubic, NULL, NULL);
		hb_draw_funcs_make_immutable (made);
		g_once_init_leave_pointer (&funcs, made);
	}
	return funcs;
}

guint8 *
_lrg_paint_outline_render (hb_font_t *font,
                           guint      gid,
                           gfloat     scale,
                           gint       spread,
                           gint      *width,
                           gint      *height,
                           gint      *left,
                           gint      *top)
{
	g_autoptr(GArray) segments = g_array_new (FALSE, FALSE, sizeof (Segment));
	Pen               pen = { segments, scale, 0.0f, 0.0f };
	gfloat            min_x = G_MAXFLOAT;
	gfloat            min_y = G_MAXFLOAT;
	gfloat            max_x = -G_MAXFLOAT;
	gfloat            max_y = -G_MAXFLOAT;
	guint8           *field;
	gint              x;
	gint              y;
	guint             i;

	hb_font_draw_glyph (font, gid, draw_funcs (), &pen);
	if (segments->len == 0)
		return NULL;
	for (i = 0; i < segments->len; i++)
	{
		const Segment *s = &g_array_index (segments, Segment, i);

		min_x = MIN (min_x, MIN (s->x0, s->x1));
		min_y = MIN (min_y, MIN (s->y0, s->y1));
		max_x = MAX (max_x, MAX (s->x0, s->x1));
		max_y = MAX (max_y, MAX (s->y0, s->y1));
	}
	/* also refuses what is no number */
	if (!(max_x - min_x < (gfloat) MAX_SIDE && max_y - min_y < (gfloat) MAX_SIDE && fabsf (min_x) < 1e6f && fabsf (min_y) < 1e6f))
		return NULL;
	*left = (gint) floorf (min_x) - spread;
	*top = (gint) floorf (min_y) - spread;
	*width = (gint) ceilf (max_x) + spread - *left;
	*height = (gint) ceilf (max_y) + spread - *top;
	field = g_malloc ((gsize) *width * (gsize) *height);

	for (y = 0; y < *height; y++)
		for (x = 0; x < *width; x++)
		{
			gfloat px = (gfloat) (*left + x) + 0.5f;
			gfloat py = (gfloat) (*top + y) + 0.5f;
			gfloat best = (gfloat) (spread * spread) * 4.0f;
			gint   winding = 0;
			gfloat d;

			for (i = 0; i < segments->len; i++)
			{
				const Segment *s = &g_array_index (segments, Segment, i);
				gfloat         dx = s->x1 - s->x0;
				gfloat         dy = s->y1 - s->y0;
				gfloat         t = CLAMP (((px - s->x0) * dx + (py - s->y0) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
				gfloat         ex = s->x0 + t * dx - px;
				gfloat         ey = s->y0 + t * dy - py;

				best = MIN (best, ex * ex + ey * ey);
				/* a ray to the right, for the nonzero rule: parts of a
				 * variable font's glyph overlap */
				if ((s->y0 <= py) != (s->y1 <= py) && s->x0 + (py - s->y0) / dy * dx > px)
					winding += dy > 0.0f ? 1 : -1;
			}
			d = MIN (sqrtf (best), (gfloat) spread) * (winding != 0 ? 1.0f : -1.0f);
			field[(gsize) y * (gsize) *width + (gsize) x] =
				(guint8) CLAMP ((gint) (128.0f + d * 127.0f / (gfloat) spread + 0.5f), 0, 255);
		}
	return field;
}

#endif /* LRG_HAS_HARFBUZZ */
