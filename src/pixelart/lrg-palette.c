/* lrg-palette.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPalette: the colour list, built-in palettes, search, order and ramps.
 * Files are in lrg-palette-io.c, extraction and remapping in
 * lrg-palette-image.c.
 */

#include "config.h"
#include "lrg-palette-private.h"

#include <math.h>
#include <stdlib.h>

struct _LrgPalette
{
	GObject   parent_instance;

	gchar    *name;
	guint     columns;
	gint      transparent;
	GArray   *entries;       /* LrgPaletteEntry */
	LrgOklab *labs;          /* cache, NULL when stale */
};

G_DEFINE_TYPE (LrgPalette, lrg_palette, G_TYPE_OBJECT)

G_DEFINE_QUARK (lrg-palette-error-quark, lrg_palette_error)

#define V LRG_PIXELART_ENUM_VALUE
LRG_PIXELART_DEFINE_ENUM (LrgPaletteError, lrg_palette_error,
	V (LRG_PALETTE_ERROR_FORMAT, "format")
	V (LRG_PALETTE_ERROR_LIMIT, "limit")
	V (LRG_PALETTE_ERROR_UNKNOWN, "unknown"))

LRG_PIXELART_DEFINE_ENUM (LrgPaletteFormat, lrg_palette_format,
	V (LRG_PALETTE_FORMAT_AUTO, "auto")
	V (LRG_PALETTE_FORMAT_GPL, "gpl")
	V (LRG_PALETTE_FORMAT_JASC, "jasc")
	V (LRG_PALETTE_FORMAT_RIFF, "riff")
	V (LRG_PALETTE_FORMAT_HEX, "hex")
	V (LRG_PALETTE_FORMAT_ACT, "act"))

LRG_PIXELART_DEFINE_ENUM (LrgPaletteExtraction, lrg_palette_extraction,
	V (LRG_PALETTE_EXTRACTION_MEDIAN_CUT, "median-cut")
	V (LRG_PALETTE_EXTRACTION_KMEANS, "kmeans"))

LRG_PIXELART_DEFINE_ENUM (LrgPaletteSort, lrg_palette_sort,
	V (LRG_PALETTE_SORT_LIGHTNESS, "lightness")
	V (LRG_PALETTE_SORT_HUE, "hue")
	V (LRG_PALETTE_SORT_CHROMA, "chroma"))

LRG_PIXELART_DEFINE_ENUM (LrgPixelDither, lrg_pixel_dither,
	V (LRG_PIXEL_DITHER_NONE, "none")
	V (LRG_PIXEL_DITHER_BAYER_2, "bayer-2")
	V (LRG_PIXEL_DITHER_BAYER_4, "bayer-4")
	V (LRG_PIXEL_DITHER_BAYER_8, "bayer-8")
	V (LRG_PIXEL_DITHER_FLOYD_STEINBERG, "floyd-steinberg")
	V (LRG_PIXEL_DITHER_ATKINSON, "atkinson")
	V (LRG_PIXEL_DITHER_SIERRA_LITE, "sierra-lite"))
#undef V

/* hues closer to grey than this carry no hue */
#define GREY_CHROMA (0.03f)

#define ENTRY(self, i) (&g_array_index ((self)->entries, LrgPaletteEntry, (i)))

static void
entry_clear (gpointer data)
{
	LrgPaletteEntry *entry = data;

	g_clear_pointer (&entry->name, g_free);
}

static void
palette_changed (LrgPalette *self)
{
	g_clear_pointer (&self->labs, g_free);
}

static void
lrg_palette_finalize (GObject *object)
{
	LrgPalette *self = LRG_PALETTE (object);

	g_clear_pointer (&self->name, g_free);
	g_clear_pointer (&self->labs, g_free);
	g_clear_pointer (&self->entries, g_array_unref);

	G_OBJECT_CLASS (lrg_palette_parent_class)->finalize (object);
}

static void
lrg_palette_class_init (LrgPaletteClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_palette_finalize;
}

static void
lrg_palette_init (LrgPalette *self)
{
	self->entries = g_array_new (FALSE, TRUE, sizeof (LrgPaletteEntry));
	g_array_set_clear_func (self->entries, entry_clear);
	self->transparent = -1;
}

LrgPalette *
lrg_palette_new (const gchar *name)
{
	LrgPalette *self = g_object_new (LRG_TYPE_PALETTE, NULL);

	self->name = g_strdup (name);
	return self;
}

LrgPalette *
lrg_palette_new_from_colors (const gchar    *name,
                             const GrlColor *colors,
                             guint           n_colors)
{
	LrgPalette *self;
	guint i;

	g_return_val_if_fail (colors != NULL || n_colors == 0, NULL);
	g_return_val_if_fail (n_colors <= LRG_PALETTE_MAX_COLORS, NULL);

	self = lrg_palette_new (name);
	for (i = 0; i < n_colors; i++)
		lrg_palette_add_color (self, &colors[i], NULL);
	return self;
}

LrgPalette *
lrg_palette_copy (LrgPalette *self)
{
	LrgPalette *copy;
	guint i;

	g_return_val_if_fail (LRG_IS_PALETTE (self), NULL);

	copy = lrg_palette_new (self->name);
	copy->columns = self->columns;
	copy->transparent = self->transparent;
	for (i = 0; i < self->entries->len; i++)
		lrg_palette_add_color (copy, &ENTRY (self, i)->color, ENTRY (self, i)->name);
	return copy;
}

/* ==========================================================================
 * Built-in palettes
 * ========================================================================== */

typedef struct
{
	const gchar *name;
	const gchar *colors;     /* RRGGBB, back to back; NULL: computed */
	guint        columns;
} BuiltinPalette;

static const BuiltinPalette builtins[] = {
	{ "studio16",
	  "0f0e18515869" "99a6b4f6f5ee" "83263dc6785d" "944d2bd88b0b" "e9d894005c41"
	  "a6b86e323a7d" "0e86d177d4ea" "73348de181b0", 4 },
	{ "studio32",
	  "0f0e182d2f3f5158697c8795b0bdc6f6f5ee" "630c2da72337d45a45e39a78"
	  "6a2118a24e09d28f20e6d491" "04433300783a6fa840cfd991"
	  "272d6b0561ae07a0d087e2ec" "3a1d60713393aa5db3da9ecc"
	  "633b38a26a57d4a281f3d9bd" "f2e3092ad7d7", 8 },
	{ "1bit", "000000ffffff", 2 },
	{ "gray4", "000000555555aaaaaaffffff", 4 },
	{ "gray16", NULL, 16 },
	{ "gameboy", "0f380f306230" "8bac0f9bbc0f", 4 },
	{ "cga",
	  "0000000000aa00aa0000aaaaaa0000aa00aaaa5500aaaaaa"
	  "5555555555ff55ff5555ffffff5555ff55ffffff55ffffff", 8 },
	{ "ega", NULL, 16 },
	{ "zx-spectrum",
	  "0000000000d7d70000d700d700d70000d7d7d7d700d7d7d7"
	  "0000ffff0000ff00ff00ff0000ffffffff00ffffff", 8 },
	{ "teletext", "000000ff000000ff00ffff000000ffff00ff00ffffffffff", 8 },
	{ "websafe", NULL, 18 },
	{ "rgb332", NULL, 16 }
};

const gchar * const *
lrg_palette_list_builtin (void)
{
	static const gchar *names[G_N_ELEMENTS (builtins) + 1];
	static gsize ready = 0;

	if (g_once_init_enter (&ready))
	{
		guint i;

		for (i = 0; i < G_N_ELEMENTS (builtins); i++)
			names[i] = builtins[i].name;
		g_once_init_leave (&ready, 1);
	}
	return names;
}

static void
add_rgb (LrgPalette *self,
         guint       r,
         guint       g,
         guint       b)
{
	GrlColor c;

	c.r = (guint8) r;
	c.g = (guint8) g;
	c.b = (guint8) b;
	c.a = 255;
	lrg_palette_add_color (self, &c, NULL);
}

static void
builtin_compute (LrgPalette  *self,
                 const gchar *name)
{
	guint i;

	if (g_str_equal (name, "gray16"))
	{
		for (i = 0; i < 16; i++)
			add_rgb (self, i * 17, i * 17, i * 17);
	}
	else if (g_str_equal (name, "ega"))
	{
		/* rgbRGB: the upper three bits add one third, the lower two thirds */
		for (i = 0; i < 64; i++)
			add_rgb (self,
			         ((i >> 5) & 1) * 0x55 + ((i >> 2) & 1) * 0xaa,
			         ((i >> 4) & 1) * 0x55 + ((i >> 1) & 1) * 0xaa,
			         ((i >> 3) & 1) * 0x55 + (i & 1) * 0xaa);
	}
	else if (g_str_equal (name, "websafe"))
	{
		for (i = 0; i < 216; i++)
			add_rgb (self, (i / 36) * 51, ((i / 6) % 6) * 51, (i % 6) * 51);
	}
	else
	{
		for (i = 0; i < 256; i++)
			add_rgb (self, (i >> 5) * 255 / 7, ((i >> 2) & 7) * 255 / 7, (i & 3) * 85);
	}
}

LrgPalette *
lrg_palette_new_builtin (const gchar  *name,
                         GError      **error)
{
	guint i;

	g_return_val_if_fail (name != NULL, NULL);

	for (i = 0; i < G_N_ELEMENTS (builtins); i++)
	{
		LrgPalette *self;
		const gchar *p;

		if (!g_str_equal (builtins[i].name, name))
			continue;
		self = lrg_palette_new (name);
		self->columns = builtins[i].columns;
		if (builtins[i].colors == NULL)
			builtin_compute (self, name);
		else
			for (p = builtins[i].colors; *p != '\0'; p += 6)
				add_rgb (self,
				         (guint) (g_ascii_xdigit_value (p[0]) * 16 + g_ascii_xdigit_value (p[1])),
				         (guint) (g_ascii_xdigit_value (p[2]) * 16 + g_ascii_xdigit_value (p[3])),
				         (guint) (g_ascii_xdigit_value (p[4]) * 16 + g_ascii_xdigit_value (p[5])));
		return self;
	}
	g_set_error (error, LRG_PALETTE_ERROR, LRG_PALETTE_ERROR_UNKNOWN,
	             "there is no built-in palette '%s'", name);
	return NULL;
}

/* ==========================================================================
 * Accessors
 * ========================================================================== */

const gchar *
lrg_palette_get_name (LrgPalette *self)
{
	g_return_val_if_fail (LRG_IS_PALETTE (self), NULL);
	return self->name;
}

void
lrg_palette_set_name (LrgPalette  *self,
                      const gchar *name)
{
	g_return_if_fail (LRG_IS_PALETTE (self));
	g_set_str (&self->name, name);
}

guint
lrg_palette_get_columns (LrgPalette *self)
{
	g_return_val_if_fail (LRG_IS_PALETTE (self), 0);
	return self->columns;
}

void
lrg_palette_set_columns (LrgPalette *self,
                         guint       columns)
{
	g_return_if_fail (LRG_IS_PALETTE (self));
	self->columns = columns;
}

gint
lrg_palette_get_transparent_index (LrgPalette *self)
{
	g_return_val_if_fail (LRG_IS_PALETTE (self), -1);
	return self->transparent;
}

void
lrg_palette_set_transparent_index (LrgPalette *self,
                                   gint        index)
{
	g_return_if_fail (LRG_IS_PALETTE (self));
	g_return_if_fail (index >= -1 && index < LRG_PALETTE_MAX_COLORS);
	self->transparent = index;
}

guint
lrg_palette_get_n_colors (LrgPalette *self)
{
	g_return_val_if_fail (LRG_IS_PALETTE (self), 0);
	return self->entries->len;
}

gboolean
lrg_palette_get_color (LrgPalette *self,
                       guint       index,
                       GrlColor   *out_color)
{
	g_return_val_if_fail (LRG_IS_PALETTE (self), FALSE);

	if (index >= self->entries->len)
		return FALSE;
	if (out_color != NULL)
		*out_color = ENTRY (self, index)->color;
	return TRUE;
}

gboolean
lrg_palette_set_color (LrgPalette     *self,
                       guint           index,
                       const GrlColor *color)
{
	g_return_val_if_fail (LRG_IS_PALETTE (self), FALSE);
	g_return_val_if_fail (color != NULL, FALSE);

	if (index >= self->entries->len)
		return FALSE;
	ENTRY (self, index)->color = *color;
	palette_changed (self);
	return TRUE;
}

gint
lrg_palette_add_color (LrgPalette     *self,
                       const GrlColor *color,
                       const gchar    *name)
{
	LrgPaletteEntry entry;

	g_return_val_if_fail (LRG_IS_PALETTE (self), -1);
	g_return_val_if_fail (color != NULL, -1);

	if (self->entries->len >= LRG_PALETTE_MAX_COLORS)
		return -1;
	entry.color = *color;
	entry.name = g_strdup (name);
	g_array_append_val (self->entries, entry);
	palette_changed (self);
	return (gint) self->entries->len - 1;
}

gboolean
lrg_palette_remove_color (LrgPalette *self,
                          guint       index)
{
	g_return_val_if_fail (LRG_IS_PALETTE (self), FALSE);

	if (index >= self->entries->len)
		return FALSE;
	g_array_remove_index (self->entries, index);
	if (self->transparent == (gint) index)
		self->transparent = -1;
	else if (self->transparent > (gint) index)
		self->transparent--;
	palette_changed (self);
	return TRUE;
}

void
lrg_palette_clear (LrgPalette *self)
{
	g_return_if_fail (LRG_IS_PALETTE (self));
	g_array_set_size (self->entries, 0);
	self->transparent = -1;
	palette_changed (self);
}

const gchar *
lrg_palette_get_color_name (LrgPalette *self,
                            guint       index)
{
	g_return_val_if_fail (LRG_IS_PALETTE (self), NULL);
	return index < self->entries->len ? ENTRY (self, index)->name : NULL;
}

void
lrg_palette_set_color_name (LrgPalette  *self,
                            guint        index,
                            const gchar *name)
{
	g_return_if_fail (LRG_IS_PALETTE (self));
	g_return_if_fail (index < self->entries->len);
	g_set_str (&ENTRY (self, index)->name, name);
}

/* ==========================================================================
 * Search
 * ========================================================================== */

const LrgPaletteEntry *
_lrg_palette_get_entry (LrgPalette *self,
                        guint       index)
{
	return ENTRY (self, index);
}

const LrgOklab *
_lrg_palette_get_labs (LrgPalette *self)
{
	LrgOklab *labs = g_atomic_pointer_get (&self->labs);
	guint i;

	if (labs != NULL)
		return labs;
	labs = g_new (LrgOklab, MAX (self->entries->len, 1));
	for (i = 0; i < self->entries->len; i++)
		_lrg_oklab_from_rgb (&ENTRY (self, i)->color.r, &labs[i]);
	/* threads may read one palette at the same time: the first one's stays */
	if (g_atomic_pointer_compare_and_exchange (&self->labs, NULL, labs))
		return labs;
	g_free (labs);
	return g_atomic_pointer_get (&self->labs);
}

gint
_lrg_palette_nearest_lab (LrgPalette     *self,
                          const LrgOklab *lab)
{
	const LrgOklab *labs = _lrg_palette_get_labs (self);
	gfloat best = G_MAXFLOAT;
	gint found = -1;
	guint i;

	for (i = 0; i < self->entries->len; i++)
	{
		gfloat d;

		if ((gint) i == self->transparent || ENTRY (self, i)->color.a == 0)
			continue;
		d = _lrg_oklab_dist2 (&labs[i], lab);
		if (d < best)
		{
			best = d;
			found = (gint) i;
		}
	}
	return found;
}

gint
lrg_palette_find_color (LrgPalette     *self,
                        const GrlColor *color)
{
	guint i;

	g_return_val_if_fail (LRG_IS_PALETTE (self), -1);
	g_return_val_if_fail (color != NULL, -1);

	for (i = 0; i < self->entries->len; i++)
		if (memcmp (&ENTRY (self, i)->color, color, sizeof (GrlColor)) == 0)
			return (gint) i;
	return -1;
}

gint
lrg_palette_find_nearest (LrgPalette     *self,
                          const GrlColor *color)
{
	const LrgOklab *labs;
	LrgOklab lab;
	gfloat best = G_MAXFLOAT;
	gint found = -1;
	guint i;

	g_return_val_if_fail (LRG_IS_PALETTE (self), -1);
	g_return_val_if_fail (color != NULL, -1);

	if (color->a == 0)
	{
		if (self->transparent >= 0 && self->transparent < (gint) self->entries->len)
			return self->transparent;
		for (i = 0; i < self->entries->len; i++)
			if (ENTRY (self, i)->color.a == 0)
				return (gint) i;
	}
	labs = _lrg_palette_get_labs (self);
	_lrg_oklab_from_rgb (&color->r, &lab);
	for (i = 0; i < self->entries->len; i++)
	{
		gfloat da = ((gfloat) ENTRY (self, i)->color.a - (gfloat) color->a) / 255.0f;
		gfloat d;

		if ((gint) i == self->transparent || ENTRY (self, i)->color.a == 0)
			continue;
		d = _lrg_oklab_dist2 (&labs[i], &lab) + da * da;
		if (d < best)
		{
			best = d;
			found = (gint) i;
		}
	}
	return found;
}

/* ==========================================================================
 * Order and ramps
 * ========================================================================== */

typedef struct
{
	gfloat key[2];
	guint  index;
} SortKey;

static int
sort_key_compare (const void *pa,
                  const void *pb)
{
	const SortKey *a = pa;
	const SortKey *b = pb;

	if (a->key[0] != b->key[0])
		return a->key[0] < b->key[0] ? -1 : 1;
	if (a->key[1] != b->key[1])
		return a->key[1] < b->key[1] ? -1 : 1;
	return a->index < b->index ? -1 : (a->index > b->index ? 1 : 0);
}

static gfloat
lab_chroma (const LrgOklab *lab)
{
	return sqrtf (lab->a * lab->a + lab->b * lab->b);
}

/* degrees, 0 to 360 */
static gfloat
lab_hue (const LrgOklab *lab)
{
	gfloat h = atan2f (lab->b, lab->a) * 180.0f / (gfloat) G_PI;

	return h < 0.0f ? h + 360.0f : h;
}

void
lrg_palette_sort (LrgPalette     *self,
                  LrgPaletteSort  order)
{
	g_autofree SortKey *keys = NULL;
	g_autofree LrgPaletteEntry *old = NULL;
	const LrgOklab *labs;
	gint transparent;
	guint n;
	guint i;

	g_return_if_fail (LRG_IS_PALETTE (self));

	n = self->entries->len;
	if (n < 2)
		return;
	labs = _lrg_palette_get_labs (self);
	keys = g_new0 (SortKey, n);
	for (i = 0; i < n; i++)
	{
		gfloat chroma = lab_chroma (&labs[i]);

		keys[i].index = i;
		keys[i].key[1] = labs[i].l;
		if (order == LRG_PALETTE_SORT_LIGHTNESS)
			keys[i].key[0] = labs[i].l;
		else if (order == LRG_PALETTE_SORT_CHROMA)
			keys[i].key[0] = chroma;
		else
			keys[i].key[0] = chroma < GREY_CHROMA ? -1.0f : lab_hue (&labs[i]);
	}
	qsort (keys, n, sizeof (SortKey), sort_key_compare);

	old = g_memdup2 (self->entries->data, n * sizeof (LrgPaletteEntry));
	transparent = self->transparent;
	for (i = 0; i < n; i++)
	{
		*ENTRY (self, i) = old[keys[i].index];
		if (transparent == (gint) keys[i].index)
			self->transparent = (gint) i;
	}
	palette_changed (self);
}

static void
add_lab (LrgPalette     *self,
         const LrgOklab *lab)
{
	guint8 rgb[3];

	_lrg_oklab_to_rgb (lab, rgb);
	add_rgb (self, rgb[0], rgb[1], rgb[2]);
}

LrgPalette *
lrg_palette_new_ramp (const GrlColor *base,
                      guint           n_colors,
                      gfloat          contrast,
                      gfloat          hue_shift)
{
	LrgPalette *self;
	LrgOklab lab;
	gfloat chroma;
	gfloat hue;
	gfloat lo;
	gfloat hi;
	guint i;

	g_return_val_if_fail (base != NULL, NULL);
	g_return_val_if_fail (n_colors >= 2 && n_colors <= 256, NULL);

	_lrg_oklab_from_rgb (&base->r, &lab);
	chroma = lab_chroma (&lab);
	hue = atan2f (lab.b, lab.a);
	contrast = CLAMP (contrast, 0.0f, 0.95f);
	/* centred on the base, shifted to stay between black and white */
	lo = lab.l - contrast * 0.5f;
	hi = lab.l + contrast * 0.5f;
	if (lo < 0.04f)
	{
		hi += 0.04f - lo;
		lo = 0.04f;
	}
	if (hi > 0.99f)
	{
		lo -= hi - 0.99f;
		hi = 0.99f;
	}
	self = lrg_palette_new (NULL);
	for (i = 0; i < n_colors; i++)
	{
		gfloat t = (gfloat) i / (gfloat) (n_colors - 1);
		gfloat h = hue + hue_shift * (t - 0.5f) * (gfloat) G_PI / 180.0f;
		gfloat c;
		LrgOklab step;

		step.l = lo + (hi - lo) * t;
		/* dark and light ends carry less chroma */
		c = chroma * (1.0f - 0.45f * (2.0f * t - 1.0f) * (2.0f * t - 1.0f));
		step.a = c * cosf (h);
		step.b = c * sinf (h);
		add_lab (self, &step);
	}
	return self;
}

LrgPalette *
lrg_palette_new_blend (const GrlColor *from,
                       const GrlColor *to,
                       guint           n_colors)
{
	LrgPalette *self;
	LrgOklab a;
	LrgOklab b;
	guint i;

	g_return_val_if_fail (from != NULL && to != NULL, NULL);
	g_return_val_if_fail (n_colors >= 2 && n_colors <= LRG_PALETTE_MAX_COLORS, NULL);

	_lrg_oklab_from_rgb (&from->r, &a);
	_lrg_oklab_from_rgb (&to->r, &b);
	self = lrg_palette_new (NULL);
	for (i = 0; i < n_colors; i++)
	{
		gfloat t = (gfloat) i / (gfloat) (n_colors - 1);
		GrlColor c;
		LrgOklab step;

		step.l = a.l + (b.l - a.l) * t;
		step.a = a.a + (b.a - a.a) * t;
		step.b = a.b + (b.b - a.b) * t;
		_lrg_oklab_to_rgb (&step, &c.r);
		c.a = (guint8) ((gfloat) from->a + ((gfloat) to->a - (gfloat) from->a) * t + 0.5f);
		if (i == 0)
			c = *from;
		else if (i == n_colors - 1)
			c = *to;
		lrg_palette_add_color (self, &c, NULL);
	}
	return self;
}

/* the cost of following A with the lighter colour B in a ramp, or a
 * negative number when they do not belong together */
static gfloat
ramp_cost (const LrgOklab *a,
           const LrgOklab *b)
{
	gfloat dl = b->l - a->l;
	gfloat ca = lab_chroma (a);
	gfloat cb = lab_chroma (b);
	gfloat turn = 0.0f;

	if (dl < 0.02f || dl > 0.35f)
		return -1.0f;
	if (ca >= GREY_CHROMA && cb >= GREY_CHROMA)
	{
		turn = fabsf (lab_hue (a) - lab_hue (b));
		if (turn > 180.0f)
			turn = 360.0f - turn;
		if (turn > 40.0f)
			return -1.0f;
	}
	else if (fabsf (ca - cb) > 0.03f)
		return -1.0f;
	return dl + turn / 100.0f + fabsf (ca - cb) * 1.5f;
}

GPtrArray *
lrg_palette_find_ramps (LrgPalette *self,
                        guint       min_length)
{
	g_autoptr(LrgPalette) sorted = NULL;
	g_autofree gboolean *used = NULL;
	const LrgOklab *labs;
	GPtrArray *ramps;
	guint n;
	guint i;

	g_return_val_if_fail (LRG_IS_PALETTE (self), NULL);

	min_length = MAX (min_length, 2);
	ramps = g_ptr_array_new_with_free_func (g_object_unref);
	sorted = lrg_palette_copy (self);
	lrg_palette_sort (sorted, LRG_PALETTE_SORT_LIGHTNESS);
	labs = _lrg_palette_get_labs (sorted);
	n = sorted->entries->len;
	used = g_new0 (gboolean, MAX (n, 1));
	for (i = 0; i < n; i++)
	{
		g_autoptr(GArray) chain = NULL;
		guint at = i;
		guint k;

		if (used[i] || (gint) i == sorted->transparent || ENTRY (sorted, i)->color.a == 0)
			continue;
		chain = g_array_new (FALSE, FALSE, sizeof (guint));
		g_array_append_val (chain, at);
		while (TRUE)
		{
			gfloat best = G_MAXFLOAT;
			guint next = n;

			for (k = at + 1; k < n; k++)
			{
				gfloat cost;

				if (used[k] || (gint) k == sorted->transparent
				    || ENTRY (sorted, k)->color.a == 0)
					continue;
				cost = ramp_cost (&labs[at], &labs[k]);
				if (cost >= 0.0f && cost < best)
				{
					best = cost;
					next = k;
				}
			}
			if (next == n)
				break;
			at = next;
			g_array_append_val (chain, at);
		}
		if (chain->len >= min_length)
		{
			LrgPalette *ramp = lrg_palette_new (NULL);

			for (k = 0; k < chain->len; k++)
			{
				guint index = g_array_index (chain, guint, k);

				used[index] = TRUE;
				lrg_palette_add_color (ramp, &ENTRY (sorted, index)->color,
				                       ENTRY (sorted, index)->name);
			}
			g_ptr_array_add (ramps, ramp);
		}
	}
	return ramps;
}

gboolean
lrg_palette_step_color (LrgPalette     *self,
                        const GrlColor *color,
                        gint            steps,
                        GrlColor       *out_color)
{
	guint i;

	g_return_val_if_fail (LRG_IS_PALETTE (self), FALSE);
	g_return_val_if_fail (color != NULL && out_color != NULL, FALSE);

	*out_color = *color;
	if (color->a == 0)
		return FALSE;
	for (i = 0; i < self->entries->len; i++)
	{
		const GrlColor *c = &ENTRY (self, i)->color;
		gint64 to;

		if (c->r != color->r || c->g != color->g || c->b != color->b)
			continue;
		to = CLAMP ((gint64) i + steps, 0, (gint64) self->entries->len - 1);
		c = &ENTRY (self, (guint) to)->color;
		out_color->r = c->r;
		out_color->g = c->g;
		out_color->b = c->b;
		return TRUE;
	}
	return FALSE;
}
