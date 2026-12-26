/* lrg-impact.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Impact sounds from mechanics.
 *
 * - The force: a half sine to the power 1.5 (Hertz), as long as
 *   2.87 (m^2 / (R E*^2 v))^(1/5).  Where the softer side yields at its
 *   hardness H it goes in for sqrt (pi m / (8 R H)) (Johnson, Contact
 *   Mechanics, 11.47) and comes back as fast as an elastic one.
 * - A body that is stopped pushes air: the field of an accelerating rigid
 *   sphere of the same volume (Koss and Alfredson, J. Sound Vib. 27, 1973).
 * - The surface: a thin plate driven at a point radiates
 *   rho F / (2 pi m'' r) into the far field below its critical frequency
 *   (Cremer, Heckl and Petersson, Structure-Borne Sound).
 * - Casings: rings going oval, f = n (n^2 - 1) / sqrt (n^2 + 1) h c /
 *   (2 pi sqrt (12) R^2), radiating as cylinders of that order do.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-impact.h"
#include "lrg-impact-private.h"
#include "lrg-air-synth-private.h"
#include "lrg-contact-sounds-private.h"

/* vectorized, also in builds for old processors; as in lrg-air-convolver.c */
#if defined (__GNUC__) && !defined (__clang__) && defined (__x86_64__) && defined (__GLIBC__)
#define AIR_HOT __attribute__ ((optimize ("O3"), target_clones ("arch=x86-64-v3", "default")))
#elif defined (__GNUC__) && !defined (__clang__)
#define AIR_HOT __attribute__ ((optimize ("O3")))
#else
#define AIR_HOT
#endif

typedef struct
{
	const gchar *name;
	const gchar *words;
	gdouble      e;         /* Pa, Young's modulus */
	gdouble      density;   /* kg/m3 */
	gdouble      hardness;  /* Pa, the pressure it yields at */
	gdouble      loss;      /* loss factor of its notes */
	gdouble      sheet;     /* kg/m2 of what is hit as a wall or floor */
	gdouble      panel;     /* Hz, lowest note of that, 0 for none */
	gdouble      depth;     /* m a pistol bullet goes in */
	gdouble      takes;     /* share of a bullet's momentum it takes; thin things let it through */
	gdouble      chips;     /* pieces a bullet breaks off */
	gdouble      chip_mass; /* kg of a usual one */
} Material;

/* E, density and hardness are handbook values (hardness of soil and carpet
 * stands for how they give way); "loss" to "chip_mass" are estimates. */
static const Material materials[] = {
	{ "plaster", "stucco", 5e9, 1300, 1.0e7, 0.03, 200, 0, 0.020, 1.0, 60, 2e-5 },
	{ "tile", "ceramic porcelain marble slate", 6e10, 2300, 6.0e9, 0.004, 120, 0, 0.004, 1.0, 90, 6e-5 },
	{ "concrete", "stone rock cement asphalt granite road pavement", 3e10, 2400, 4.0e8, 0.01, 460, 0, 0.012, 1.0, 50, 5e-5 },
	{ "brick", "masonry clay", 1.5e10, 1800, 1.0e8, 0.015, 240, 0, 0.020, 1.0, 50, 5e-5 },
	{ "gypsum", "drywall plasterboard acoustic", 2.5e9, 800, 1.0e7, 0.03, 10, 70, 0.013, 0.05, 15, 2e-5 },
	{ "wood", "plank oak pine door crate furniture plywood", 1.0e10, 600, 3.0e7, 0.03, 12, 160, 0.10, 0.3, 12, 2e-5 },
	{ "wood-floor", "parquet floorboard", 1.0e10, 600, 3.0e7, 0.04, 15, 110, 0.10, 0.3, 12, 2e-5 },
	{ "metal", "steel iron grille aluminium", 2.0e11, 7850, 1.5e9, 0.002, 47, 180, 0.003, 1.0, 4, 1e-5 },
	{ "glass", "window pane mirror bottle ice", 7.0e10, 2500, 5.5e9, 0.003, 10, 60, 0.004, 0.08, 120, 1e-4 },
	{ "soil", "grass dirt earth sand gravel mud snow water ground", 5e7, 1600, 2.0e6, 0.3, 1000, 0, 0.30, 1.0, 25, 2e-5 },
	{ "carpet", "rug curtain fabric cloth wool foam insulation", 1e7, 200, 3.0e5, 0.4, 460, 0, 0.05, 1.0, 4, 1e-6 },
	{ "linoleum", "vinyl plastic rubber lino", 1e9, 1200, 5.0e7, 0.1, 460, 0, 0.02, 1.0, 10, 2e-5 },
	{ "brass", "casing", 1.0e11, 8500, 1.2e9, 0.002, 40, 0, 0.003, 1.0, 0, 0 },
	{ "lead", "bullet", 1.6e10, 11300, 5.0e7, 0.05, 100, 0, 0.01, 1.0, 0, 0 }
};

/* One blow with what the two are made of: rows of the table above, or numbers of a
 * material of the library. */
typedef struct
{
	LrgImpactBody      body;
	const Material    *a;
	const Material    *b;
	gdouble            mass;
	gdouble            size;
	gdouble            length;
	gdouble            wall;
	gdouble            speed;
	guint64            seed;
	const ImpactStuff *own;       /* of the body, with its sizes; NULL when only the table is known */
	gdouble            area;      /* m2 of the panel that is hit */
} Blow;

/* the share of a half sine to the power 1.5 that is its mean */
#define PULSE_MEAN  (0.5564)
#define MAX_SECONDS (1.5)
/* s: a longer push has nothing in it that can be heard, however heavy the
 * body and soft the ground */
#define MAX_TOUCH   (0.1)
#define MAX_CHIPS   (90u)

G_DEFINE_BOXED_TYPE (LrgImpact, lrg_impact, lrg_impact_copy, lrg_impact_free)

GType
lrg_impact_material_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_IMPACT_MATERIAL_PLASTER, "LRG_IMPACT_MATERIAL_PLASTER", "plaster" },
			{ LRG_IMPACT_MATERIAL_TILE, "LRG_IMPACT_MATERIAL_TILE", "tile" },
			{ LRG_IMPACT_MATERIAL_CONCRETE, "LRG_IMPACT_MATERIAL_CONCRETE", "concrete" },
			{ LRG_IMPACT_MATERIAL_BRICK, "LRG_IMPACT_MATERIAL_BRICK", "brick" },
			{ LRG_IMPACT_MATERIAL_GYPSUM, "LRG_IMPACT_MATERIAL_GYPSUM", "gypsum" },
			{ LRG_IMPACT_MATERIAL_WOOD, "LRG_IMPACT_MATERIAL_WOOD", "wood" },
			{ LRG_IMPACT_MATERIAL_WOOD_FLOOR, "LRG_IMPACT_MATERIAL_WOOD_FLOOR", "wood-floor" },
			{ LRG_IMPACT_MATERIAL_METAL, "LRG_IMPACT_MATERIAL_METAL", "metal" },
			{ LRG_IMPACT_MATERIAL_GLASS, "LRG_IMPACT_MATERIAL_GLASS", "glass" },
			{ LRG_IMPACT_MATERIAL_SOIL, "LRG_IMPACT_MATERIAL_SOIL", "soil" },
			{ LRG_IMPACT_MATERIAL_CARPET, "LRG_IMPACT_MATERIAL_CARPET", "carpet" },
			{ LRG_IMPACT_MATERIAL_LINOLEUM, "LRG_IMPACT_MATERIAL_LINOLEUM", "linoleum" },
			{ LRG_IMPACT_MATERIAL_BRASS, "LRG_IMPACT_MATERIAL_BRASS", "brass" },
			{ LRG_IMPACT_MATERIAL_LEAD, "LRG_IMPACT_MATERIAL_LEAD", "lead" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgImpactMaterial", values));
	}
	return type;
}

GType
lrg_impact_body_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_IMPACT_BODY_BLOCK, "LRG_IMPACT_BODY_BLOCK", "block" },
			{ LRG_IMPACT_BODY_SHARD, "LRG_IMPACT_BODY_SHARD", "shard" },
			{ LRG_IMPACT_BODY_CASING, "LRG_IMPACT_BODY_CASING", "casing" },
			{ LRG_IMPACT_BODY_BULLET, "LRG_IMPACT_BODY_BULLET", "bullet" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgImpactBody", values));
	}
	return type;
}

LrgImpact *
lrg_impact_copy (const LrgImpact *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_impact_free (LrgImpact *self)
{
	g_free (self);
}

static const Material *
material_of (LrgImpactMaterial material)
{
	return &materials[(guint) material < G_N_ELEMENTS (materials) ? (guint) material : LRG_IMPACT_MATERIAL_CONCRETE];
}

/* not a number is the least */
static gdouble
within (gdouble x,
        gdouble low,
        gdouble high)
{
	return x > low ? MIN (x, high) : low;
}

/* What a game or a level says may be anything: sizes and speeds that things
 * have, so that no time, memory or sample is without end. */
static Blow
make_sane (const LrgImpact *self)
{
	Blow out;

	memset (&out, 0, sizeof out);
	out.body = self->body;
	out.a = material_of (self->material);
	out.b = material_of (self->surface);
	out.seed = self->seed;
	out.area = 0.8;
	out.mass = within (self->mass, 1e-9, 1e7);
	out.size = within (self->size, 1e-5, 1e3);
	out.length = within (self->length, 0.0, 1e3);
	out.wall = within (self->wall, 0.0, 0.5 * out.size);
	out.speed = within (self->speed, 0.0, 1e4);
	return out;
}

void
lrg_impact_init (LrgImpact         *self,
                 LrgImpactBody      body,
                 LrgImpactMaterial  material,
                 LrgImpactMaterial  surface)
{
	const Material *m = material_of (material);

	g_return_if_fail (self != NULL);

	memset (self, 0, sizeof *self);
	self->body = body;
	self->material = material;
	self->surface = surface;
	self->speed = 3.0;
	switch (body)
	{
	case LRG_IMPACT_BODY_SHARD:
		self->size = 0.04;
		self->wall = 0.006;
		self->mass = m->density * self->size * self->size * self->wall * 0.6;
		break;
	case LRG_IMPACT_BODY_CASING:
		self->size = 0.0096;
		self->length = 0.019;
		self->wall = 0.00035;
		self->mass = 0.0039;
		break;
	case LRG_IMPACT_BODY_BULLET:
		self->size = 0.009;
		self->length = 0.015;
		self->mass = 0.008;
		self->speed = 360.0;
		break;
	case LRG_IMPACT_BODY_BLOCK:
	default:
		self->size = 0.03;
		self->mass = m->density * 0.5 * self->size * self->size * self->size;
		break;
	}
}

/* Whether @token is @word, or that with an ending: tiles, wooden, brickwall.
 * No other beginning counts: a panel is no pane, and there is no ice in an
 * office. */
static gboolean
is_word (const gchar *token,
         const gchar *word)
{
	static const gchar *const endings[] = { "", "s", "es", "en", "ed", "y", "n", "wall", "work", "floor", "board", "boards" };
	gsize                     length = strlen (word);
	guint                     i;

	if (strncmp (token, word, length) != 0)
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS (endings); i++)
		if (g_str_equal (token + length, endings[i]))
			return TRUE;
	return FALSE;
}

/* the words of materials[], once */
static const GStrv *
material_words (guint pass)
{
	static GStrv words[2][G_N_ELEMENTS (materials)];
	static gsize made = 0;

	if (g_once_init_enter (&made))
	{
		guint i;

		for (i = 0; i < G_N_ELEMENTS (materials); i++)
		{
			words[0][i] = g_strsplit (materials[i].name, " ", -1);
			words[1][i] = g_strsplit (materials[i].words, " ", -1);
		}
		g_once_init_leave (&made, 1);
	}
	return words[pass];
}

/* Metal_Door02 is metal, door */
static GStrv
words_of (const gchar *name)
{
	g_autoptr(GString) out = g_string_new (NULL);
	const gchar       *p;

	for (p = name; *p != '\0'; p++)
	{
		if (!g_ascii_isalpha (*p))
			g_string_append_c (out, ' ');
		else
		{
			if (p != name && g_ascii_isupper (*p) && g_ascii_islower (p[-1]))
				g_string_append_c (out, ' ');
			g_string_append_c (out, g_ascii_tolower (*p));
		}
	}
	return g_strsplit (out->str, " ", -1);
}

void
_lrg_impact_material_get_numbers (LrgImpactMaterial  material,
                                  gdouble           *out)
{
	const Material *m = &materials[MIN ((guint) material, G_N_ELEMENTS (materials) - 1u)];

	out[0] = m->e;
	out[1] = m->density;
	out[2] = m->hardness;
	out[3] = m->loss;
}

LrgImpactMaterial
lrg_impact_material_from_name (const gchar *name)
{
	g_auto(GStrv) tokens = NULL;
	guint         pass;
	guint         t;
	guint         i;

	if (name == NULL || *name == '\0')
		return LRG_IMPACT_MATERIAL_CONCRETE;
	tokens = words_of (name);
	/* soft tiles and wool are named after what they are for */
	for (t = 0; tokens[t] != NULL; t++)
		if (g_str_equal (tokens[t], "acoustic"))
			return LRG_IMPACT_MATERIAL_GYPSUM;
	/* materials before things usually made of them: a glass door is glass */
	for (pass = 0; pass < 2; pass++)
		for (t = 0; tokens[t] != NULL; t++)
			for (i = 0; i < G_N_ELEMENTS (materials); i++)
			{
				const GStrv words = material_words (pass)[i];
				guint       w;

				for (w = 0; words[w] != NULL; w++)
				{
					guint k;

					if (!is_word (tokens[t], words[w]))
						continue;
					if (i != LRG_IMPACT_MATERIAL_WOOD)
						return (LrgImpactMaterial) i;
					for (k = 0; tokens[k] != NULL; k++)
						if (g_str_has_suffix (tokens[k], "floor"))
							return LRG_IMPACT_MATERIAL_WOOD_FLOOR;
					return LRG_IMPACT_MATERIAL_WOOD;
				}
			}
	return LRG_IMPACT_MATERIAL_CONCRETE;
}

/* ==========================================================================
 * Mechanics
 * ========================================================================== */

/* A bar of what the library knows: long, and thin both ways. */
static gboolean
is_bar (const ImpactStuff *stuff)
{
	return stuff->wall <= 0.0 && stuff->side[0] > 3.0 * stuff->side[1] && stuff->side[1] > 0.0;
}

/* the radius of the edge or corner that touches */
static gdouble
corner_of (const Blow *self)
{
	/* a box lands on the edge of a board */
	if (self->own != NULL && self->own->wall > 0.0)
		return MAX (self->own->wall, 1e-4);
	switch (self->body)
	{
	case LRG_IMPACT_BODY_CASING: return 0.001;
	case LRG_IMPACT_BODY_SHARD:  return MAX (0.25 * self->wall, 1e-4);
	default:                     return MAX (0.1 * self->size, 1e-4);
	}
}

/* A block that has walls is a box: how thick they are, or 0 for a solid one. */
static gdouble
box_wall (const Blow *self)
{
	return self->body == LRG_IMPACT_BODY_BLOCK ? self->wall : 0.0;
}

/* What is far lighter than its material is hollow. */
gdouble
_lrg_impact_find_wall (LrgImpactMaterial material,
                       gdouble           mass,
                       gdouble           size)
{
	const gdouble full = mass / (material_of (material)->density * size * size * size);

	return full > 0.0 && full < 0.35 ? 0.5 * size * (1.0 - cbrt (1.0 - full)) : 0.0;
}

/* N m: how stiff a sheet is to bend */
static gdouble
bend_stiffness (const Material *m,
                gdouble         thick)
{
	return m->e * thick * thick * thick / (12.0 * (1.0 - 0.09));
}

/* The mass a blow at the end of something long feels, which turns away from
 * it: m / (1 + x^2 / k^2), x from its middle and k its radius of gyration. */
static gdouble
mass_at_end (const Blow *self)
{
	gdouble half = 0.5 * MAX (self->length, self->size);
	gdouble gyration;

	if (self->body == LRG_IMPACT_BODY_CASING)
		gyration = self->length * self->length / 12.0 + self->size * self->size / 8.0;
	else if (self->body == LRG_IMPACT_BODY_SHARD)
		gyration = self->size * self->size / 12.0;
	else
		return self->mass;
	return self->mass / (1.0 + half * half / MAX (gyration, 1e-12));
}

static gdouble
contact_time (const Blow *self)
{
	const Material *a;
	const Material *b;
	gdouble         mass;
	gdouble         radius;
	gdouble         stiff;
	gdouble         yield;
	gdouble         v;
	gdouble         elastic;
	gdouble         plastic;

	a = self->a;
	b = self->b;
	v = MAX (self->speed, 0.01);
	if (self->body == LRG_IMPACT_BODY_BULLET)
	{
		/* flattens on hard things, is stopped along its way in soft ones;
		 * the way grows with the energy */
		gdouble way = MAX (b->depth * MIN (self->mass * v * v / (0.008 * 360.0 * 360.0), 4.0), self->length);

		return 2.0 * way / v;
	}
	mass = mass_at_end (self);
	radius = corner_of (self);
	stiff = 1.0 / (0.92 / a->e + 0.92 / b->e);
	yield = MIN (a->hardness, b->hardness);
	elastic = 2.87 * pow (mass * mass / (radius * stiff * stiff * v), 0.2);
	plastic = sqrt (G_PI * mass / (8.0 * radius * yield)) + 0.5 * elastic;
	/* The wall of a box bends before it dents: half a swing on a clamped
	 * square plate, w = 0.0056 F a^2 / D (Timoshenko). */
	if (box_wall (self) > 0.0 && self->own == NULL)
	{
		const gdouble spring = bend_stiffness (a, box_wall (self)) / (0.0056 * self->size * self->size);

		return MAX (MAX (elastic, plastic), G_PI * sqrt (mass / MAX (spring, 1e-9)));
	}
	return MAX (elastic, plastic);
}

gdouble
lrg_impact_get_contact_time (const LrgImpact *self)
{
	Blow sane;

	g_return_val_if_fail (self != NULL, 0.0);

	sane = make_sane (self);
	return contact_time (&sane);
}

/* the ovalling frequency of order @order of a tube */
static gdouble
ring_frequency (gdouble e,
                gdouble density,
                gdouble radius,
                gdouble wall,
                guint   order)
{
	gdouble n = order;

	return n * (n * n - 1.0) / sqrt (n * n + 1.0) * wall / (sqrt (12.0) * radius * radius) *
	       sqrt (e / density) / (2.0 * G_PI);
}

static gdouble
note_of (const Blow *self)
{
	const Material *m = self->a;

	if (self->body == LRG_IMPACT_BODY_CASING)
		return ring_frequency (m->e, m->density, 0.5 * (self->size - self->wall), self->wall, 2);
	/* a bar with free ends: 1.028 t / L^2 times the speed of sound in it */
	if (self->body == LRG_IMPACT_BODY_SHARD && self->own != NULL && is_bar (self->own))
		return 1.028 * self->own->side[2] / (self->own->side[0] * self->own->side[0]) * sqrt (self->own->along / m->density);
	if (self->body == LRG_IMPACT_BODY_SHARD && self->own != NULL)
		return 13.49 / (2.0 * G_PI * self->size * self->size) * sqrt (self->own->bends / self->own->sheet);
	if (self->body == LRG_IMPACT_BODY_SHARD)
		/* a square plate with free edges: Leissa's 13.49 */
		return 13.49 / (2.0 * G_PI * self->size * self->size) *
		       sqrt (m->e * self->wall * self->wall / (12.0 * m->density * (1.0 - 0.05)));
	return 0.0;
}

gdouble
lrg_impact_get_ring_frequency (const LrgImpact *self)
{
	Blow sane;

	g_return_val_if_fail (self != NULL, 0.0);

	sane = make_sane (self);
	return note_of (&sane);
}

/* how well a cylinder shaking in @order waves round it radiates, 1 as a wall */
static gdouble
cylinder_efficiency (guint   order,
                     gdouble ka)
{
	gdouble dj = 0.5 * (jn ((gint) order - 1, ka) - jn ((gint) order + 1, ka));
	gdouble dy = 0.5 * (yn ((gint) order - 1, ka) - yn ((gint) order + 1, ka));

	/* far too slow for the air: yn() has no end there */
	if (ka < 1e-4)
		return 0.0;
	return 2.0 / (G_PI * ka * (dj * dj + dy * dy));
}

/* The loss factor of a panel that is held: its own, a hundredth or more at
 * its edges, and what it hands on to what holds it, m'' / (485 sqrt (f))
 * (EN 12354-1, annex C). */
static gdouble
panel_loss (const Material *m,
            gdouble         hz)
{
	return m->loss + 0.01 + m->sheet / (485.0 * sqrt (hz));
}

#define LANES (16)

/* A note that is left alone, from @re, @im on: LANES samples at a time, each
 * turned by the angle of LANES samples.  Until its square is below @least. */
static AIR_HOT void
ring_down (gfloat *out,
           guint   n,
           gdouble re,
           gdouble im,
           gdouble cr,
           gdouble ci,
           gdouble gain,
           gdouble least)
{
	gfloat a[LANES];
	gfloat b[LANES];
	gfloat turn_r;
	gfloat turn_i;
	gfloat scale = (gfloat) gain;
	guint  i;
	guint  j;

	/* a[0], b[0] is @re, @im; after the loop they are LANES samples on */
	{
		const gdouble r0 = re;
		const gdouble i0 = im;
		gdouble       pr = 1.0;
		gdouble       pi = 0.0;

		for (j = 0; j < LANES; j++)
		{
			const gdouble x = pr * cr - pi * ci;

			a[j] = (gfloat) (r0 * pr - i0 * pi);
			b[j] = (gfloat) (r0 * pi + i0 * pr);
			pi = pr * ci + pi * cr;
			pr = x;
		}
		turn_r = (gfloat) pr;
		turn_i = (gfloat) pi;
	}
	for (i = 0; i + LANES <= n; i += LANES)
	{
		for (j = 0; j < LANES; j++)
			out[i + j] += scale * a[j];
		for (j = 0; j < LANES; j++)
		{
			const gfloat x = a[j] * turn_r - b[j] * turn_i;

			b[j] = a[j] * turn_i + b[j] * turn_r;
			a[j] = x;
		}
		if (a[0] * a[0] + b[0] * b[0] <= (gfloat) least)
			return;
	}
	for (j = 0; i < n; i++, j++)
		out[i] += scale * a[j];
}

/* One note driven by a force: adds @gain times its velocity, until it is
 * 80 dB below its strongest. */
static void
add_note (const gfloat *force,
          guint         n_force,
          gdouble       hz,
          gdouble       loss,
          gdouble       mass,
          gdouble       gain,
          gfloat       *out,
          guint         n)
{
	gdouble turn = 2.0 * G_PI * hz / LRG_SYNTH_RATE;
	gdouble keep = exp (-0.5 * loss * turn);
	gdouble cr = keep * cos (turn);
	gdouble ci = keep * sin (turn);
	gdouble re = 0.0;
	gdouble im = 0.0;
	gdouble most = 0.0;
	guint   i;

	if (hz <= 0.0 || hz > 0.42 * LRG_SYNTH_RATE)
		return;
	for (i = 0; i < MIN (n, n_force); i++)
	{
		gdouble r = re * cr - im * ci + force[i] / (mass * LRG_SYNTH_RATE);

		im = re * ci + im * cr;
		re = r;
		most = MAX (most, re * re + im * im);
		out[i] += (gfloat) (gain * re);
	}
	if (i < n)
		ring_down (out + i, n - i, re * cr - im * ci, re * ci + im * cr, cr, ci, gain, 1e-8 * most);
}

/* A note of something that is hit. */
typedef struct
{
	gdouble hz;
	gdouble loss;
	gdouble mass;
	gdouble gain;                /* Pa at 1 m for a m/s of it */
	gdouble part;                /* of the force that drives it, or of it that is heard: -1 .. 1 */
} Note;

/* @out += @tap * @in, for one tap of the filter below */
static AIR_HOT void
add_scaled (gfloat       *__restrict__ out,
            const gfloat *__restrict__ in,
            gfloat        tap,
            guint         n)
{
	guint i;

	for (i = 0; i < n; i++)
		out[i] += tap * in[i];
}

/* Tap by tap over all of the output, not output by output over the taps:
 * the first is what processors do sixteen at a time.  @fine is taken apart
 * into its eight phases for that. */
void
lrg_synth_decimate (const gdouble *fine,
                    guint          n_fine,
                    gfloat        *out,
                    guint          n_out)
{
	const gdouble     *taps = lrg_synth_taps ();
	/* phase p of output i and tap 8 m + p is fine[8 (i - LEAD + m) + p]:
	 * from 2 LEAD before the first to the last output */
	const guint        before = 2 * LRG_AIR_PULSE_LEAD;
	const guint        n = n_out + before;
	g_autofree gfloat *phases = g_new0 (gfloat, (gsize) n * LRG_SYNTH_OVER);
	const guint        whole = MIN (n_fine, n_out * LRG_SYNTH_OVER);
	guint              i;
	gint               k;

	for (i = 0; i < whole; i++)
		phases[(i % LRG_SYNTH_OVER) * n + before + i / LRG_SYNTH_OVER] = (gfloat) fine[i];
	for (k = 0; k <= 2 * LRG_SYNTH_HALF; k++)
	{
		const guint phase = (guint) k % LRG_SYNTH_OVER;
		const guint m = (guint) k / LRG_SYNTH_OVER;

		/* the last tap reaches one phase sample past the output */
		add_scaled (out, phases + phase * n + m, (gfloat) taps[k], MIN (n_out, n - m));
	}
}

/* What a blow of @impulse leaves in the things that met: a body of @mass that
 * comes back with @bounce of its speed has lost the rest of its energy. */
static gdouble
energy_left (gdouble impulse,
             gdouble mass,
             gdouble bounce)
{
	return impulse * impulse / (2.0 * mass) * (1.0 - bounce) / (1.0 + bounce);
}

/* The notes driven by @force together.  They share what the blow has left,
 * @energy in joules, and lose by what they send out as well as by what they
 * are made of: nothing rings louder than it was hit. */
static void
add_notes (const gfloat *force,
           guint         n_force,
           const Note   *notes,
           guint         n_notes,
           gdouble       energy,
           gfloat       *out,
           guint         n)
{
	gdouble taken = 0.0;
	gdouble share;
	guint   k;
	guint   i;

	for (k = 0; k < n_notes; k++)
	{
		const gdouble turn = 2.0 * G_PI * notes[k].hz / LRG_SYNTH_RATE;
		const gdouble cr = cos (turn);
		const gdouble ci = sin (turn);
		gdouble       re = 0.0;
		gdouble       im = 0.0;

		if (notes[k].hz <= 0.0 || notes[k].hz > 0.42 * LRG_SYNTH_RATE)
			continue;
		for (i = 0; i < n_force; i++)
		{
			const gdouble x = re * cr - im * ci + force[i] / LRG_SYNTH_RATE;

			im = re * ci + im * cr;
			re = x;
		}
		taken += (re * re + im * im) / (2.0 * notes[k].mass);
	}
	share = taken > energy ? sqrt (energy / taken) : 1.0;
	for (k = 0; k < n_notes; k++)
	{
		const gdouble sent = 4.0 * G_PI * notes[k].gain * notes[k].gain /
		                     (LRG_AIR_RHO * LRG_AIR_C * 2.0 * G_PI * MAX (notes[k].hz, 1.0) * notes[k].mass);

		add_note (force, n_force, notes[k].hz, notes[k].loss + sent, notes[k].mass, share * notes[k].part * notes[k].gain, out, n);
	}
}

/* Notes of one kind of blow at most: those of the three kinds of boards of a box. */
#define BOARD_NOTES (24u)
#define MAX_NOTES   (3u * BOARD_NOTES)
/* The boards of a box, held at their edges: their lowest notes up to @highest Hz
 * (Leissa 1969), each as loud as Wallace (1972) has it.  They are driven through the
 * edges, all of them. */
static guint
add_boards (const ImpactStuff *box,
            guint64           *rng,
            gdouble            highest,
            Note              *out)
{
	static const guint sides[3][2] = { { 0, 1 }, { 0, 2 }, { 1, 2 } };
	guint              n_notes = 0;
	guint              face;

	highest = CLAMP (highest, 400.0, 0.3 * LRG_SYNTH_RATE);
	for (face = 0; face < 3; face++)
	{
		const gdouble w = box->side[sides[face][0]];
		const gdouble h = box->side[sides[face][1]];
		const gdouble area = w * h;
		const gdouble base = 0.5 * G_PI * sqrt (box->bends / box->sheet);
		guint         found[BOARD_NOTES][2];
		gdouble       pitch[BOARD_NOTES];
		guint         n = 0;
		guint         i;
		guint         j;
		guint         k;

		if (!(area > 0.0) || !(base > 0.0))
			continue;
		for (i = 1; i <= 16; i++)
			for (j = 1; j <= 16; j++)
			{
				const gdouble hz = base * (i * i / (w * w) + j * j / (h * h));

				if (!(hz < highest))
					break;
				/* the lowest, in order */
				for (k = MIN (n, BOARD_NOTES - 1u); k > 0 && pitch[k - 1u] > hz; k--)
				{
					pitch[k] = pitch[k - 1u];
					memcpy (found[k], found[k - 1u], sizeof found[k]);
				}
				if (n == BOARD_NOTES && k == BOARD_NOTES - 1u && pitch[k] <= hz)
					continue;
				pitch[k] = hz;
				found[k][0] = i;
				found[k][1] = j;
				n = MIN (n + 1u, BOARD_NOTES);
			}
		for (k = 0; k < n; k++)
		{
			const gdouble hz = pitch[k] * (1.0 + 0.03 * lrg_dsp_rng_noise (rng));
			const gdouble wave = 2.0 * G_PI * hz / LRG_AIR_C;
			const gdouble mn = (gdouble) found[k][0] * found[k][1];
			gdouble       sounds = 32.0 * wave * wave * area / (mn * mn * pow (G_PI, 5.0));

			/* what swings against itself is heard less */
			if (found[k][0] % 2u == 0)
				sounds *= wave * wave * w * w / 12.0;
			if (found[k][1] % 2u == 0)
				sounds *= wave * wave * h * h / 12.0;
			out[n_notes].hz = hz;
			/* joints take more than most stuff does: some 0.03 (a guess) */
			out[n_notes].loss = box->loss + 0.03;
			out[n_notes].mass = 0.25 * box->sheet * area;
			/* there are two of each */
			out[n_notes].gain = M_SQRT2 * LRG_AIR_RHO * LRG_AIR_C * sqrt (area * MIN (sounds, 1.0) / (8.0 * G_PI));
			out[n_notes++].part = lrg_dsp_rng_noise (rng);
		}
	}
	return n_notes;
}

/* How long the body itself takes to stop.  A box gives: its largest boards go on for half a
 * swing when the edge it landed on has stopped. */
static gdouble
stop_time (const Blow *self,
           gdouble     touch)
{
	const ImpactStuff *box = self->own;
	gdouble            hz;

	if (box == NULL || !(box->wall > 0.0) || !(box->side[1] > 0.0))
		return touch;
	hz = 0.5 * G_PI * sqrt (box->bends / box->sheet) * (1.0 / (box->side[0] * box->side[0]) + 1.0 / (box->side[1] * box->side[1]));
	return MAX (touch, MIN (0.5 / MAX (hz, 1.0), MAX_TOUCH));
}

/* One contact beginning at sample @at of @out, with the impulse and time
 * given.  Its force is added to @all, for what is hit. */
static void
add_contact (const Blow *self,
             guint64         *rng,
             gdouble          impulse,
             gdouble          touch,
             gdouble          bounce,
             guint            at,
             gfloat          *out,
             gfloat          *all,
             guint            n)
{
	const Material *a = self->a;
	const Material *b = self->b;
	guint           n_touch = (guint) MAX (touch * LRG_SYNTH_FINE, 2.0);
	guint           n_stop = MAX ((guint) (stop_time (self, touch) * LRG_SYNTH_FINE), n_touch);
	/* the air rings down with the body's size, the surface with its weight;
	 * chips are too small for either */
	guint           n_fine = n_stop + LRG_SYNTH_FINE / (self->mass < 1e-3 ? 2000 : 250);
	g_autofree gdouble *force = NULL;
	g_autofree gdouble *late = NULL;      /* that of what is behind the edge of a box */
	g_autofree gdouble *p = NULL;
	g_autofree gfloat  *slow = NULL;
	guint               n_out;
	gdouble             peak = impulse / (PULSE_MEAN * n_touch / LRG_SYNTH_FINE);
	gdouble             radius;
	gdouble             tilt;
	Note                notes[MAX_NOTES];
	guint               n_notes = 0;
	guint               i;
	guint               k;

	if (at >= n)
		return;
	/* whole samples of the output, so that notes see all of the force */
	n_out = MIN (n_fine / LRG_SYNTH_OVER + 2u * LRG_AIR_PULSE_LEAD, n - at);
	force = g_new0 (gdouble, n_fine);
	p = g_new0 (gdouble, n_fine);
	slow = g_new0 (gfloat, n_out);
	for (i = 0; i < n_touch; i++)
	{
		gdouble x = sin (G_PI * (i + 0.5) / n_touch);

		force[i] = peak * x * sqrt (x);
	}
	if (n_stop > n_touch)
	{
		late = g_new0 (gdouble, n_fine);
		for (i = 0; i < n_stop; i++)
		{
			const gdouble x = sin (G_PI * (i + 0.5) / n_stop);

			late[i] = peak * n_touch / n_stop * x * sqrt (x);
		}
	}

	/* the body, as a sphere of its volume (a hollow one: of its outside) */
	radius = self->body == LRG_IMPACT_BODY_CASING ? cbrt (3.0 / 16.0 * self->size * self->size * self->length)
	                                              : cbrt (3.0 / (4.0 * G_PI) * (box_wall (self) > 0.0 ? self->size * self->size * self->size
	                                                                                                  : self->mass / a->density));
	tilt = 0.5 + 0.4 * lrg_dsp_rng_unit (rng);          /* cosine to the listener */
	if (self->body != LRG_IMPACT_BODY_BULLET)
	{
		/* rho a^3 A' cos / (c (2 + 2 s T + s^2 T^2)), T = a / c */
		gdouble           t = radius / LRG_AIR_C;
		gdouble           g = 2.0 * LRG_SYNTH_FINE;
		gdouble           a0 = 2.0 + 2.0 * g * t + g * g * t * t;
		gdouble           scale = LRG_AIR_RHO * radius * radius * radius * tilt / (LRG_AIR_C * self->mass) * g / a0;
		LrgDspBiquadCoef  c;
		LrgDspBiquadState z = { 0.0, 0.0 };

		c.b0 = scale;
		c.b1 = 0.0;
		c.b2 = -scale;
		c.a1 = (4.0 - 2.0 * g * g * t * t) / a0;
		c.a2 = (2.0 - 2.0 * g * t + g * g * t * t) / a0;
		for (i = 0; i < n_fine; i++)
			p[i] += lrg_dsp_biquad_tick (&c, &z, late != NULL ? late[i] : force[i]);
	}
	/* The surface around the point that is hit: rho F / (2 pi m''), without
	 * what is below rho c / m''.  A panel is held at its edges: pushed more
	 * slowly than its lowest note it bends like a spring, which moves air
	 * with the square of the frequency. */
	{
		gdouble low = 0.0;
		gdouble lower = 0.0;
		gdouble step = 1.0 - exp (-MAX (LRG_AIR_RHO * LRG_AIR_C / b->sheet, 2.0 * G_PI * b->panel) / LRG_SYNTH_FINE);

		for (i = 0; i < n_fine; i++)
		{
			/* the boards that stand on edge stop at once, those that lie bend first: half of
			 * it each (a guess) */
			const gdouble f = late != NULL ? 0.5 * (force[i] + late[i]) : force[i];
			gdouble       x;

			low += (f - low) * step;
			x = f - low;
			if (b->panel > 0.0)
			{
				lower += (x - lower) * step;
				x -= lower;
			}
			p[i] += LRG_AIR_RHO / (2.0 * G_PI * b->sheet) * x;
		}
	}
	for (i = 0; i < (n_fine - n_stop) / 2; i++)
		p[n_fine - 1 - i] *= (gdouble) i / ((n_fine - n_stop) / 2);
	lrg_synth_decimate (p, n_fine, out + at, n_out);
	lrg_synth_decimate (force, n_touch, slow, n_out);
	for (i = 0; i < n_out; i++)
		all[at + i] += slow[i];

	/* the notes of the body */
	if (self->body == LRG_IMPACT_BODY_CASING)
	{
		gdouble r = 0.5 * (self->size - self->wall);
		gdouble area = 2.0 * G_PI * r * self->length;

		for (k = 2; k <= 4; k++)
		{
			gdouble f = ring_frequency (a->e, a->density, r, self->wall, k);
			guint   twin;

			/* no tube is quite round: each note is two, a little apart.  The
			 * closed end holds the rest of it, so a quarter moves. */
			for (twin = 0; twin < 2; twin++)
			{
				gdouble hz = f * (1.0 + 0.03 * twin + 0.01 * lrg_dsp_rng_noise (rng));
				gdouble ka = 2.0 * G_PI * hz * r / LRG_AIR_C;
				gdouble gain = LRG_AIR_RHO * LRG_AIR_C * sqrt (cylinder_efficiency (k, ka) * area / (8.0 * G_PI));

				notes[n_notes].hz = hz;
				notes[n_notes].loss = a->loss * (1.0 + 3.0 * b->loss);
				notes[n_notes].mass = 0.25 * self->mass;
				notes[n_notes].gain = gain;
				notes[n_notes++].part = lrg_dsp_rng_noise (rng);
			}
		}
	}
	else if (self->body == LRG_IMPACT_BODY_SHARD)
	{
		/* free square plate (Leissa): 13.49, 19.79, 24.43, 35.02, 61.53; free bar: 4.730^2,
		 * 7.853^2, 10.996^2, 14.137^2, 17.279^2 */
		static const gdouble plate[] = { 1.0, 1.467, 1.811, 2.596, 4.561 };
		static const gdouble bar[] = { 1.0, 2.757, 5.404, 8.933, 13.344 };
		const gboolean       long_one = self->own != NULL && is_bar (self->own);
		const gdouble       *ratio = long_one ? bar : plate;
		const gdouble        wide = long_one ? self->own->side[1] : self->size;
		gdouble              f = note_of (self) * (1.0 + 0.15 * lrg_dsp_rng_noise (rng));
		gdouble              area = 2.0 * self->size * wide;

		for (k = 0; k < G_N_ELEMENTS (plate); k++)
		{
			gdouble hz = f * ratio[k] * (1.0 + 0.04 * lrg_dsp_rng_noise (rng));
			gdouble x = pow (G_PI * hz * wide / LRG_AIR_C, 4.0);

			notes[n_notes].hz = hz;
			notes[n_notes].loss = a->loss;
			notes[n_notes].mass = 0.25 * self->mass;
			notes[n_notes].gain = LRG_AIR_RHO * LRG_AIR_C * sqrt (x / (1.0 + x) * area / (8.0 * G_PI));
			notes[n_notes++].part = lrg_dsp_rng_noise (rng);
		}
	}
	else if (self->own != NULL && box_wall (self) > 0.0)
		n_notes = add_boards (self->own, rng, 3.0 / touch, notes);
	else if (box_wall (self) > 0.0)
	{
		/* a clamped square plate (Leissa): 35.99, 73.41, 108.27, 131.64 */
		static const gdouble ratio[] = { 1.0, 2.04, 3.01, 3.66 };
		const gdouble        wall = box_wall (self);
		const gdouble        area = self->size * self->size;
		const gdouble        f = 35.99 / (2.0 * G_PI * area) * sqrt (bend_stiffness (a, wall) / (a->density * wall));

		for (k = 0; k < G_N_ELEMENTS (ratio); k++)
		{
			const gdouble hz = f * ratio[k] * (1.0 + 0.08 * lrg_dsp_rng_noise (rng));

			/* what it is nailed to takes as much as it does itself; the
			 * air it moves as for a panel, all round */
			notes[n_notes].hz = hz;
			notes[n_notes].loss = 2.0 * a->loss + 0.01;
			notes[n_notes].mass = 0.25 * a->density * wall * area;
			notes[n_notes].gain = LRG_AIR_RHO * 0.5 * 1.62 / (G_PI * G_PI) * area * hz / (k == 0 ? 1.0 : 2.0 * ratio[k]);
			notes[n_notes++].part = lrg_dsp_rng_noise (rng);
		}
	}
	for (k = 0; k < n_notes && notes[k].hz > 0.42 * LRG_SYNTH_RATE; k++)
		;
	if (k == n_notes)
		return;                      /* none that can be heard */
	add_notes (slow, n_out, notes, n_notes,
	           energy_left (impulse, mass_at_end (self), bounce) * (self->own != NULL && self->own->wall > 0.0 ? CLAMP (self->own->into_boards, 0.0, 1.0) : 1.0), out + at, n - at);
}

/* The notes of a panel between its supports, driven by all blows on it: only
 * the uneven ones move air, Q' / (2 pi r) in front of it. */
static void
add_panel (const Material *b,
           gdouble         area,
           guint64        *rng,
           const gfloat   *force,
           gdouble         mass,
           gdouble         bounce,
           gfloat         *out,
           guint           n)
{
	Note          notes[8];
	gdouble       impulse = 0.0;
	guint         n_force = n;
	guint         k;

	while (n_force > 0 && force[n_force - 1] == 0.0f)
		n_force--;
	for (k = 1; k <= 8; k++)
	{
		gdouble hz = b->panel * ((gdouble) k * k + 1.0) * 0.5 * (1.0 + 0.1 * lrg_dsp_rng_noise (rng));
		/* A plate's note of m by n waves is as high as m^2 + n^2, and its
		 * hills and valleys leave 1 / (m n) of the air of one hill, at
		 * least 2 / (m^2 + n^2); nothing unless both are odd, which one
		 * in four is: half as much, as energies add. */
		gdouble moved = 1.62 / (G_PI * G_PI) * area * (k == 1 ? 1.0 : 1.0 / ((gdouble) k * k + 1.0));

		/* pressure follows acceleration: velocity times 2 pi f, a quarter
		 * turn on, which no ear can tell */
		notes[k - 1].hz = hz;
		notes[k - 1].loss = panel_loss (b, hz);
		notes[k - 1].mass = 0.25 * b->sheet * area;
		notes[k - 1].gain = LRG_AIR_RHO * moved * hz;
		notes[k - 1].part = lrg_dsp_rng_noise (rng);
	}
	for (k = 0; k < n_force; k++)
		impulse += force[k] / LRG_SYNTH_RATE;
	add_notes (force, n_force, notes, 8, energy_left (impulse, mass, bounce), out, n);
}

static guint
count_samples (const Blow *self,
               gdouble          touch)
{
	const Material *b = self->b;
	const gdouble   f = note_of (self);
	gdouble         ring = 0.02;

	/* until the notes are 60 dB down: 2.2 / (f loss) */
	if (f > 0.0)
		ring = MAX (ring, 2.2 / (f * self->a->loss));
	if (box_wall (self) > 0.0)
		ring = MAX (ring, 0.15);
	if (b->panel > 0.0)
		ring = MAX (ring, 2.2 / (b->panel * panel_loss (b, b->panel)));
	if (self->body == LRG_IMPACT_BODY_BULLET)
		ring = MAX (ring, 0.35);
	return (guint) (MIN (touch + ring + 0.02, MAX_SECONDS) * LRG_SYNTH_RATE) + 4u * LRG_AIR_PULSE_LEAD;
}

guint
_lrg_impact_count_samples (const LrgImpact *self)
{
	const Blow sane = make_sane (self);

	return count_samples (&sane, MIN (contact_time (&sane), MAX_TOUCH));
}

static gfloat *
synthesize (const Blow *self,
            guint      *out_n_samples)
{
	const Material *b = self->b;
	guint64         rng;
	gdouble         touch;
	gdouble         bounce;
	gdouble         push;
	gfloat         *out;
	g_autofree gfloat *all = NULL;
	guint           n;
	guint           k;
	guint           again;
	guint           fade;

	rng = lrg_dsp_rng_seed (self->seed);
	touch = MIN (contact_time (self), MAX_TOUCH);
	n = count_samples (self, touch);
	out = g_new0 (gfloat, n);
	all = g_new0 (gfloat, n);

	/* what comes back less the more the contact yields */
	bounce = self->body == LRG_IMPACT_BODY_BULLET || b->loss > 0.2 ? 0.05 : 0.4;
	push = mass_at_end (self) * self->speed * (1.0 + bounce);
	if (self->body == LRG_IMPACT_BODY_BULLET)
		push *= b->takes;
	add_contact (self, &rng, push, touch, bounce, 0, out, all, n);

	/* long and flat things land on one end first and slap down with the
	 * other */
	if (self->body == LRG_IMPACT_BODY_CASING || self->body == LRG_IMPACT_BODY_SHARD)
	{
		gdouble span = MAX (self->length, self->size);
		gdouble at = 0.0;
		gdouble left = 0.5;

		again = 1u + (guint) (lrg_dsp_rng_next (&rng) % 2u);
		for (k = 0; k < again; k++)
		{
			left *= 0.4 + 0.4 * lrg_dsp_rng_unit (&rng);
			at += span / MAX (self->speed, 0.2) * (0.3 + 0.7 * lrg_dsp_rng_unit (&rng));
			add_contact (self, &rng, push * left, touch, bounce, (guint) (at * LRG_SYNTH_RATE), out, all, n);
		}
	}

	/* a bullet breaks pieces off, which fly and knock about: each a small
	 * blow of its own */
	if (self->body == LRG_IMPACT_BODY_BULLET)
	{
		gdouble energy = 0.5 * self->mass * self->speed * self->speed;
		guint   wanted = (guint) (b->chips * CLAMP (sqrt (energy / 500.0), 0.2, 3.0));
		/* more of them in a seventh of a second are a rustle: so many
		 * stand for all, with all their energy */
		guint   chips = MIN (wanted, MAX_CHIPS);
		gdouble each = chips > 0 ? sqrt ((gdouble) wanted / chips) : 0.0;

		for (k = 0; k < chips; k++)
		{
			Blow      chip = *self;
			gdouble   later = -0.02 * log (1.0 - 0.999 * lrg_dsp_rng_unit (&rng));

			chip.body = LRG_IMPACT_BODY_SHARD;
			chip.a = b;
			chip.own = NULL;
			chip.mass = b->chip_mass * exp (lrg_synth_gauss (&rng));
			chip.size = cbrt (4.0 * chip.mass / b->density);
			chip.wall = 0.25 * chip.size;
			chip.speed = 12.0 * exp (0.6 * lrg_synth_gauss (&rng)) * exp (-later / 0.03);
			add_contact (&chip, &rng, each * 0.3 * chip.mass * chip.speed * 1.3, CLAMP (contact_time (&chip), 6e-6, MAX_TOUCH),
			             0.3, (guint) (later * LRG_SYNTH_RATE), out, all, n);
		}
	}
	if (b->panel > 0.0)
		add_panel (b, self->area, &rng, all, mass_at_end (self), bounce, out, n);
	/* long notes that are cut off go out slowly */
	fade = MAX (n / 6, 1u);
	for (k = 0; k < fade; k++)
		out[n - 1 - k] *= (gfloat) k / fade;
	*out_n_samples = n;
	return out;
}

/* @rows: room for two */
static Blow
make_own (const LrgImpact   *impact,
          const ImpactStuff *body,
          const ImpactStuff *surface,
          Material          *rows)
{
	Blow  out = make_sane (impact);
	guint i;

	for (i = 0; i < 2; i++)
	{
		const ImpactStuff *stuff = i == 0 ? body : surface;

		if (stuff == NULL)
			continue;
		rows[i] = *material_of (stuff->nearest);
		rows[i].e = within (stuff->stiffness, 1e3, 2e12);
		rows[i].density = within (stuff->density, 0.5, 3e4);
		rows[i].hardness = within (stuff->hardness, 1e2, 1e12);
		rows[i].loss = within (stuff->loss, 1e-4, 1.0);
		rows[i].sheet = within (stuff->sheet, 0.02, 1e5);
	}
	if (body != NULL)
	{
		out.a = &rows[0];
		out.own = body;
	}
	if (surface != NULL)
	{
		const gdouble w = surface->side[0];
		const gdouble h = surface->side[1];

		out.b = &rows[1];
		rows[1].panel = 0.0;
		if (w > 0.0 && h > 0.0 && (surface->wall > 0.0 || surface->side[2] < 0.35 * h))
		{
			const gdouble hz = 0.5 * G_PI * sqrt (surface->bends / rows[1].sheet) * (1.0 / (w * w) + 1.0 / (h * h));

			/* what swings more slowly is felt and not heard */
			if (hz < 2000.0)
				rows[1].panel = MAX (hz, 20.0);
			/* no larger than the part of it that moves air the same way */
			out.area = CLAMP (w * h, 0.01, 2.0);
		}
	}
	return out;
}

void
_lrg_impact_shape (LrgImpact         *impact,
                   const ImpactStuff *stuff)
{
	const gdouble *side = stuff->side;

	impact->material = stuff->nearest;
	impact->body = LRG_IMPACT_BODY_BLOCK;
	impact->wall = 0.0;
	if (!(side[2] > 0.0))
		return;
	impact->size = cbrt (side[0] * side[1] * side[2]);
	if (stuff->wall > 0.0)
		impact->wall = stuff->wall;
	else if (side[2] < 0.35 * side[0])
	{
		impact->body = LRG_IMPACT_BODY_SHARD;
		impact->size = is_bar (stuff) ? side[0] : sqrt (side[0] * side[1]);
		impact->wall = side[2];
	}
}

gfloat *
_lrg_impact_synthesize_of (const LrgImpact   *impact,
                           const ImpactStuff *body,
                           const ImpactStuff *surface,
                           guint             *out_n_samples)
{
	Material rows[2];
	Blow     blow;

	*out_n_samples = 0;
	if (!(impact->mass > 0.0) || !(impact->size > 0.0))
		return NULL;
	blow = make_own (impact, body, surface, rows);
	return synthesize (&blow, out_n_samples);
}

guint
_lrg_impact_count_samples_of (const LrgImpact   *impact,
                              const ImpactStuff *body,
                              const ImpactStuff *surface)
{
	Material    rows[2];
	const Blow  blow = make_own (impact, body, surface, rows);
	const guint n = count_samples (&blow, MIN (contact_time (&blow), MAX_TOUCH));

	/* a box has nine times as many notes as a shard */
	return body != NULL && body->wall > 0.0 ? 3u * n : n;
}

gfloat *
lrg_impact_synthesize (const LrgImpact *impact,
                       guint           *out_n_samples)
{
	Blow sane;

	g_return_val_if_fail (impact != NULL && out_n_samples != NULL, NULL);
	*out_n_samples = 0;
	g_return_val_if_fail (impact->mass > 0.0 && impact->size > 0.0, NULL);

	sane = make_sane (impact);
	return synthesize (&sane, out_n_samples);
}

/* ==========================================================================
 * Through things
 * ========================================================================== */

/* Pa: what a bullet has to press aside: hardness, but no more than stone has.
 * Tiles and panes break out in front of it long before they dent; for glass
 * twice its strength in bending, an estimate. */
static gdouble
resistance_of (const Material *m)
{
	if (m == &materials[LRG_IMPACT_MATERIAL_GLASS])
		return 1.0e8;
	if (m == &materials[LRG_IMPACT_MATERIAL_TILE])
		return 4.0e8;
	return m->hardness;
}

gdouble
lrg_impact_get_speed_through (const LrgImpact *self,
                              gdouble          thickness)
{
	const Material *b;
	Blow            sane;
	gdouble         area;
	gdouble         still;
	gdouble         square;

	g_return_val_if_fail (self != NULL, 0.0);

	sane = make_sane (self);
	b = sane.b;
	area = 0.25 * G_PI * sane.size * sane.size;
	/* m v dv/dx = -A (H + rho v^2 / 2), solved */
	still = 2.0 * resistance_of (b) / b->density;
	square = (sane.speed * sane.speed + still) * exp (-b->density * area * within (thickness, 0.0, 1e6) / sane.mass) - still;
	return square > 0.0 ? MIN (sqrt (square), sane.speed) : 0.0;
}

gdouble
lrg_impact_get_depth (const LrgImpact *self)
{
	const Material *b;
	Blow            sane;

	g_return_val_if_fail (self != NULL, 0.0);

	sane = make_sane (self);
	b = sane.b;
	return 4.0 * sane.mass / (G_PI * b->density * sane.size * sane.size) *
	       log1p (0.5 * b->density * sane.speed * sane.speed / resistance_of (b));
}

/* ==========================================================================
 * Ricochets
 * ========================================================================== */

gboolean
lrg_impact_can_ricochet (const LrgImpact *self,
                         gdouble          grazing)
{
	gdouble limit;

	g_return_val_if_fail (self != NULL, FALSE);

	switch (self->surface)
	{
	case LRG_IMPACT_MATERIAL_METAL:
	case LRG_IMPACT_MATERIAL_CONCRETE:
		limit = 30.0;
		break;
	case LRG_IMPACT_MATERIAL_TILE:
	case LRG_IMPACT_MATERIAL_BRICK:
		limit = 20.0;
		break;
	case LRG_IMPACT_MATERIAL_GLASS:
	case LRG_IMPACT_MATERIAL_SOIL:
	case LRG_IMPACT_MATERIAL_WOOD:
	case LRG_IMPACT_MATERIAL_WOOD_FLOOR:
		limit = 10.0;
		break;
	default:
		return FALSE;
	}
	return fabs (grazing) < limit * G_PI / 180.0;
}

/* @turns: a second; below 0 for some that are usual */
static gfloat *
make_whine (const LrgImpact *self,
            gdouble          speed,
            gdouble          turns,
            guint           *out_n_samples)
{
	const guint n = (guint) (0.9 * LRG_SYNTH_RATE);
	Blow        sane;
	guint64     rng;
	gdouble     tumble;
	gdouble     turn = 0.0;
	gdouble     phase = 0.0;
	gdouble     wander = 0.0;
	gdouble     v;
	gfloat     *out;
	guint       i;

	sane = make_sane (self);
	speed = within (speed, 0.0, 1e4);
	v = speed;
	rng = lrg_dsp_rng_seed (self->seed + 77u);
	tumble = speed / 1.5 * exp (0.3 * lrg_synth_gauss (&rng));       /* a turn every metre and a half */
	if (turns >= 0.0)
		tumble = MIN (turns, 0.25 * LRG_SYNTH_RATE);
	out = g_new0 (gfloat, n);
	for (i = 0; i < n; i++)
	{
		gdouble t = (gdouble) i / LRG_SYNTH_RATE;
		gdouble side = fabs (sin (turn));
		gdouble width = sane.size + (sane.length - sane.size) * side;
		gdouble u;
		gdouble p;

		/* drag of a tumbling body, half its reach nose on */
		v -= v * v / 150.0 / LRG_SYNTH_RATE;
		turn += 2.0 * G_PI * tumble * v / MAX (speed, 1.0) / LRG_SYNTH_RATE;
		wander += (lrg_dsp_rng_noise (&rng) - wander) * 0.02;
		phase += 2.0 * G_PI * MIN (0.2 * v / width * (1.0 + 0.8 * wander), 18000.0) / LRG_SYNTH_RATE;
		/* sound of the shed eddies (Curle): p = 0.2 rho v^3 St l / (4 r c) */
		u = v / LRG_AIR_C;
		p = LRG_AIR_RHO * u * v * v * 0.2 * sane.length * 0.25 * (0.3 + 0.7 * side) * 0.3;
		out[i] = (gfloat) (p * (sin (phase) + 0.5 * wander) * MIN (t / 0.004, 1.0) * MIN ((n - i) / 4800.0, 1.0));
	}
	*out_n_samples = n;
	return out;
}

gfloat *
lrg_impact_make_ricochet (const LrgImpact *self,
                          gdouble          speed,
                          guint           *out_n_samples)
{
	g_return_val_if_fail (self != NULL && out_n_samples != NULL, NULL);
	return make_whine (self, speed, -1.0, out_n_samples);
}

gfloat *
lrg_impact_make_whine (const LrgImpact *self,
                       gdouble          speed,
                       gdouble          turning,
                       guint           *out_n_samples)
{
	g_return_val_if_fail (self != NULL && out_n_samples != NULL, NULL);
	return make_whine (self, speed, within (turning, 0.0, 1e7) / (2.0 * G_PI), out_n_samples);
}
