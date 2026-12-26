/* lrg-laminate.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLaminate.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <yaml-glib.h>

#include "../voxel/lrg-voxel-yaml-private.h"
#include "lrg-grain.h"
#include "lrg-laminate.h"
#include "lrg-make-private.h"
#include "lrg-substance-private.h"

typedef enum
{
	LAYER,
	BARS,
	FIBRE,
	MATRIX
} PartKind;

typedef struct
{
	PartKind  kind;
	gchar    *name;
	LrgStuff *stuff;
	gdouble   thickness;            /* m; of a fibre or matrix its share */
	gdouble   angle;
	gdouble   share;                /* how much of its room it fills */
	gdouble   diameter;
	gdouble   spacing;
	gdouble   height;
} Part;

struct _LrgLaminate
{
	GObject     parent_instance;

	gchar      *name;
	GPtrArray  *parts;              /* Part */
	LrgStuff   *known;              /* measured numbers */
	GPtrArray  *known_names;
	GHashTable *worked_out;         /* quark -> gdouble, in the state below */
	gdouble     temperature;
	gdouble     wetness;
	gdouble     rate;
	guint       changes;            /* of the library, when they were worked out */
	gboolean    asking;             /* a composite within itself */
};

/* layers and bars of a file; as many as LrgLayers takes from a text, with their far side */
#define MAX_PARTS (128u)

G_DEFINE_FINAL_TYPE (LrgLaminate, lrg_laminate, G_TYPE_OBJECT)

G_DEFINE_QUARK (lrg-laminate-error-quark, lrg_laminate_error)

static void
part_free (gpointer data)
{
	Part *part = data;

	g_free (part->name);
	lrg_stuff_free (part->stuff);
	g_free (part);
}

static Part *
add_part (LrgLaminate    *self,
          PartKind        kind,
          const gchar    *name,
          const LrgStuff *stuff,
          gdouble         thickness,
          gdouble         angle)
{
	Part *part = g_new0 (Part, 1);

	part->kind = kind;
	part->name = g_strdup (name);
	part->stuff = lrg_stuff_copy (stuff);
	part->thickness = make_within (thickness, 1e-9, 1e4);
	part->angle = isfinite (angle) ? angle : 0.0;
	part->share = 1.0;
	g_ptr_array_add (self->parts, part);
	g_hash_table_remove_all (self->worked_out);
	return part;
}

static void
lrg_laminate_finalize (GObject *object)
{
	LrgLaminate *self = LRG_LAMINATE (object);

	g_free (self->name);
	g_ptr_array_unref (self->parts);
	g_ptr_array_unref (self->known_names);
	lrg_stuff_free (self->known);
	g_hash_table_unref (self->worked_out);
	G_OBJECT_CLASS (lrg_laminate_parent_class)->finalize (object);
}

static void
lrg_laminate_class_init (LrgLaminateClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_laminate_finalize;
}

static void
lrg_laminate_init (LrgLaminate *self)
{
	self->parts = g_ptr_array_new_with_free_func (part_free);
	self->known = lrg_stuff_new ();
	self->known_names = g_ptr_array_new_with_free_func (g_free);
	self->worked_out = g_hash_table_new_full (NULL, NULL, NULL, g_free);
	self->temperature = 293.15;
}

LrgLaminate *
lrg_laminate_new (void)
{
	return g_object_new (LRG_TYPE_LAMINATE, NULL);
}

void
lrg_laminate_add_layer (LrgLaminate    *self,
                        const gchar    *name,
                        const LrgStuff *stuff,
                        gdouble         thickness,
                        gdouble         angle)
{
	g_return_if_fail (LRG_IS_LAMINATE (self) && stuff != NULL);
	add_part (self, LAYER, name, stuff, thickness, angle);
}

/* Something that fills only a part of its room, the rest being air: weight goes with
 * the share; stiffness and strength do at best, when all of it goes one way. */
typedef struct
{
	LrgStuff *stuff;
	gdouble   share;
} Loose;

static gdouble
ask_loose (gpointer     substance,
           const gchar *property,
           gdouble      temperature,
           gdouble      wetness,
           gdouble      rate)
{
	static const gchar *const by_share[] = { "density", "stiffness", "shear-stiffness", "tensile-strength", "yield-strength", "compressive-strength", "shear-strength", NULL };
	const Loose  *loose = substance;
	const gdouble x = _lrg_stuff_ask_at (loose->stuff, property, temperature, wetness, rate);

	if (g_strv_contains (by_share, property))
		return x * loose->share;
	if (g_str_equal (property, "conductivity"))
		return x * loose->share + 0.026 * (1.0 - loose->share);
	return x;
}

static void
free_loose (gpointer data)
{
	lrg_stuff_free (((Loose *) data)->stuff);
	g_free (data);
}

typedef struct
{
	LrgLayers *layers;
	guint      which;
} OfLayers;

static gdouble
ask_of_layers (gpointer     substance,
               const gchar *property,
               gdouble      temperature,
               gdouble      wetness,
               gdouble      rate)
{
	const OfLayers *of = substance;

	return lrg_layers_ask (of->layers, of->which, property, temperature, wetness, rate);
}

static void
free_of_layers (gpointer data)
{
	lrg_layers_unref (((OfLayers *) data)->layers);
	g_free (data);
}

LrgLaminate *
lrg_laminate_new_from_layers (LrgLayers *layers,
                              gdouble    whole)
{
	LrgLaminate *self;
	gdouble      known = 0.0;
	gboolean     both = FALSE;
	guint        n;
	guint        i;

	g_return_val_if_fail (layers != NULL, NULL);
	self = lrg_laminate_new ();
	n = lrg_layers_get_n (layers);
	for (i = 0; i < n; i++)
		if (isfinite (lrg_layers_get_thickness (layers, i)))
			known += lrg_layers_get_thickness (layers, i);
		else
			both = TRUE;
	whole = make_within (whole, 0.0, 1e4);
	/* The list goes from the outside in.  When the last layer fills the rest the thing
	 * is solid: its other layers come again on the far side. */
	for (i = 0; i < (both ? 2u * n - 1u : n); i++)
	{
		const guint         which = i < n ? i : 2u * n - 2u - i;
		const gdouble       share = lrg_layers_get_share (layers, which);
		gdouble             thickness = lrg_layers_get_thickness (layers, which);
		OfLayers           *of = g_new (OfLayers, 1);
		g_autoptr(LrgStuff) stuff = NULL;
		Part               *part;

		if (!isfinite (thickness))
			thickness = whole > 0.0 ? whole - 2.0 * known : MAX (2.0 * known, 0.01);
		of->layers = lrg_layers_ref (layers);
		of->which = which;
		stuff = lrg_stuff_new_asking (ask_of_layers, of, free_of_layers);
		if (share < 1.0)
		{
			Loose *loose = g_new (Loose, 1);

			loose->stuff = g_steal_pointer (&stuff);
			loose->share = share;
			stuff = lrg_stuff_new_asking (ask_loose, loose, free_loose);
		}
		/* outer layers as thick as the thing itself leave no room for the inner */
		if (thickness <= 0.0)
			continue;
		part = add_part (self, LAYER, lrg_layers_get_name (layers, which), stuff, thickness, lrg_layers_get_angle (layers, which));
		part->share = share;
	}
	return self;
}

static gdouble
ask_part (gpointer     substance,
          const gchar *property,
          gdouble      temperature,
          gdouble      wetness,
          gdouble      rate)
{
	return _lrg_stuff_ask_at (substance, property, isfinite (temperature) ? temperature : 293.15, isfinite (wetness) ? wetness : 0.0, isfinite (rate) ? rate : 0.0);
}

LrgLayers *
lrg_laminate_get_layers (LrgLaminate *self)
{
	LrgLayers *layers;
	guint      i;

	g_return_val_if_fail (LRG_IS_LAMINATE (self), NULL);
	layers = lrg_layers_new ();
	for (i = 0; i < self->parts->len; i++)
	{
		const Part *part = g_ptr_array_index (self->parts, i);
		LrgStuff   *stuff;

		if (part->kind != LAYER)
			continue;
		stuff = lrg_stuff_copy (part->stuff);
		/* the stuff of a layer that is not full knows that itself */
		lrg_layers_add_asking (layers, part->name != NULL ? part->name : "unnamed", part->thickness, 1.0, ask_part, stuff, (GDestroyNotify) lrg_stuff_free);
		lrg_layers_set_angle (layers, lrg_layers_get_n (layers) - 1u, part->angle);
	}
	return layers;
}

void
lrg_laminate_add_bars (LrgLaminate    *self,
                       const gchar    *name,
                       const LrgStuff *stuff,
                       gdouble         diameter,
                       gdouble         spacing,
                       gdouble         height,
                       gdouble         angle)
{
	Part *part;

	g_return_if_fail (LRG_IS_LAMINATE (self) && stuff != NULL);
	part = add_part (self, BARS, name, stuff, 1.0, angle);
	part->diameter = make_within (diameter, 1e-7, 10.0);
	part->spacing = make_within (spacing, part->diameter, 1e4);
	part->height = isfinite (height) ? height : 0.0;
	part->thickness = 0.25 * G_PI * part->diameter * part->diameter / part->spacing;
}

void
lrg_laminate_set_fibres (LrgLaminate    *self,
                         const gchar    *fibre_name,
                         const LrgStuff *fibre,
                         const gchar    *matrix_name,
                         const LrgStuff *matrix,
                         gdouble         share)
{
	g_return_if_fail (LRG_IS_LAMINATE (self) && fibre != NULL && matrix != NULL);
	g_ptr_array_set_size (self->parts, 0);
	share = make_within (share, 0.0, 0.95);
	add_part (self, FIBRE, fibre_name, fibre, share, 0.0);
	add_part (self, MATRIX, matrix_name, matrix, 1.0 - share, 0.0);
}

void
lrg_laminate_set_number (LrgLaminate *self,
                         const gchar *property,
                         gdouble      value)
{
	guint i;

	g_return_if_fail (LRG_IS_LAMINATE (self) && property != NULL);
	lrg_stuff_set_number (self->known, property, value);
	g_hash_table_remove_all (self->worked_out);
	for (i = 0; i < self->known_names->len; i++)
		if (g_str_equal (g_ptr_array_index (self->known_names, i), property))
			return;
	g_ptr_array_add (self->known_names, g_strdup (property));
}

guint
lrg_laminate_get_n_layers (LrgLaminate *self)
{
	guint n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_LAMINATE (self), 0);
	for (i = 0; i < self->parts->len; i++)
		n += ((Part *) g_ptr_array_index (self->parts, i))->kind == LAYER;
	return n;
}

gdouble
lrg_laminate_get_thickness (LrgLaminate *self)
{
	gdouble sum = 0.0;
	guint   i;

	g_return_val_if_fail (LRG_IS_LAMINATE (self), 0.0);
	for (i = 0; i < self->parts->len; i++)
	{
		const Part *part = g_ptr_array_index (self->parts, i);

		if (part->kind == LAYER)
			sum += part->thickness;
	}
	return sum;
}

/* ==== the theory of layers ==== */

typedef struct
{
	LrgGrain      grain;
	const Part   *part;
	gdouble       low;              /* z of its faces, from the middle of all */
	gdouble       high;
	gdouble       expansion;
	gdouble       expansion_across;
	gboolean      split;            /* only what runs along the fibres is left */
	gboolean      gone;
} Ply;

/* Stiffness of a ply under plane stress, turned by its angle. */
static void
turn_ply (const Ply *ply,
          gdouble    q[3][3])
{
	const LrgGrain *g = &ply->grain;
	const gdouble   weak = ply->split ? 1e-6 : 1.0;
	const gdouble   e2 = (ply->part->kind == BARS ? 1e-6 : weak) * g->stiffness_across;
	const gdouble   g12 = (ply->part->kind == BARS ? 1e-6 : weak) * g->shear_stiffness;
	const gdouble   below = 1.0 - g->poisson_ratio * g->poisson_ratio * e2 / g->stiffness;
	const gdouble   q11 = g->stiffness / below;
	const gdouble   q22 = e2 / below;
	const gdouble   q12 = g->poisson_ratio * e2 / below;
	const gdouble   c = cos (ply->part->angle);
	const gdouble   s = sin (ply->part->angle);
	const gdouble   c2 = c * c;
	const gdouble   s2 = s * s;
	const gdouble   dead = ply->gone ? 1e-9 : 1.0;

	q[0][0] = dead * (q11 * c2 * c2 + 2.0 * (q12 + 2.0 * g12) * s2 * c2 + q22 * s2 * s2);
	q[1][1] = dead * (q11 * s2 * s2 + 2.0 * (q12 + 2.0 * g12) * s2 * c2 + q22 * c2 * c2);
	q[0][1] = q[1][0] = dead * ((q11 + q22 - 4.0 * g12) * s2 * c2 + q12 * (s2 * s2 + c2 * c2));
	q[2][2] = dead * ((q11 + q22 - 2.0 * q12 - 2.0 * g12) * s2 * c2 + g12 * (s2 * s2 + c2 * c2));
	q[0][2] = q[2][0] = dead * ((q11 - q12 - 2.0 * g12) * c2 * c * s - (q22 - q12 - 2.0 * g12) * c * s2 * s);
	q[1][2] = q[2][1] = dead * ((q11 - q12 - 2.0 * g12) * c * s2 * s - (q22 - q12 - 2.0 * g12) * c2 * c * s);
}

/* @m x = @b for three unknowns. */
static gboolean
solve_three (gdouble        m[3][3],
             const gdouble *b,
             gdouble       *x)
{
	const gdouble det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
	                    m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
	guint         k;

	if (fabs (det) < 1e-280 || !isfinite (det))
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		gdouble t[3][3];
		guint   i;

		memcpy (t, m, sizeof t);
		for (i = 0; i < 3; i++)
			t[i][k] = b[i];
		x[k] = (t[0][0] * (t[1][1] * t[2][2] - t[1][2] * t[2][1]) - t[0][1] * (t[1][0] * t[2][2] - t[1][2] * t[2][0]) +
		        t[0][2] * (t[1][0] * t[2][1] - t[1][1] * t[2][0])) / det;
	}
	return TRUE;
}

static Ply *
make_plies (LrgLaminate *self,
            guint       *out_n,
            gdouble     *out_thickness)
{
	const gdouble all = lrg_laminate_get_thickness (self);
	Ply          *plies = g_new0 (Ply, self->parts->len + 1u);
	gdouble       z = -0.5 * all;
	guint         n = 0;
	guint         i;

	for (i = 0; i < self->parts->len; i++)
	{
		const Part *part = g_ptr_array_index (self->parts, i);
		Ply        *ply = &plies[n];

		if (part->kind != LAYER && part->kind != BARS)
			continue;
		ply->part = part;
		lrg_grain_read (&ply->grain, part->stuff);
		ply->expansion = lrg_stuff_ask_or (part->stuff, "expansion", 0.0);
		ply->expansion_across = lrg_stuff_ask_or (part->stuff, "expansion-across", ply->expansion);
		if (part->kind == LAYER)
		{
			ply->low = z;
			z += part->thickness;
			ply->high = z;
		}
		else
		{
			ply->low = part->height - 0.5 * all - 0.5 * part->thickness;
			ply->high = ply->low + part->thickness;
		}
		n++;
	}
	*out_n = n;
	*out_thickness = MAX (all, 1e-9);
	return plies;
}

/* A of the plane, or D of bending round the middle that does not stretch. */
static void
sum_plies (const Ply *plies,
           guint      n,
           gboolean   bending,
           gdouble    m[3][3])
{
	gdouble a[3][3] = { { 0.0 } };
	gdouble b[3][3] = { { 0.0 } };
	gdouble d[3][3] = { { 0.0 } };
	gdouble q[3][3];
	gdouble x[3][3];
	guint   i;
	guint   j;
	guint   k;

	for (i = 0; i < n; i++)
	{
		const gdouble l = plies[i].low;
		const gdouble h = plies[i].high;

		turn_ply (&plies[i], q);
		for (j = 0; j < 3; j++)
			for (k = 0; k < 3; k++)
			{
				a[j][k] += q[j][k] * (h - l);
				b[j][k] += 0.5 * q[j][k] * (h * h - l * l);
				d[j][k] += q[j][k] * (h * h * h - l * l * l) / 3.0;
			}
	}
	memcpy (m, a, sizeof a);
	if (!bending)
		return;
	/* D - B A^-1 B */
	for (k = 0; k < 3; k++)
	{
		const gdouble column[3] = { b[0][k], b[1][k], b[2][k] };
		gdouble       y[3] = { 0.0, 0.0, 0.0 };

		solve_three (a, column, y);
		for (j = 0; j < 3; j++)
			x[j][k] = y[j];
	}
	for (j = 0; j < 3; j++)
		for (k = 0; k < 3; k++)
			m[j][k] = d[j][k] - b[j][0] * x[0][k] - b[j][1] * x[1][k] - b[j][2] * x[2][k];
}

/* Pulls, presses (@way 0) or shears (@way 2) it until nothing more is borne:
 * a ply that splits keeps its fibres, one whose fibres tear is gone. */
static gdouble
find_strength (Ply      *plies,
               guint     n,
               gdouble   thickness,
               guint     way,
               gdouble   sign,
               gdouble  *out_first)
{
	gdouble most = 0.0;
	gdouble soft = 0.0;
	guint   round;

	*out_first = 0.0;
	for (round = 0; round < 2u * n + 1u; round++)
	{
		gdouble       load[3] = { 0.0, 0.0, 0.0 };
		gdouble       strain[3];
		gdouble       m[3][3];
		gdouble       worst = 0.0;
		LrgGrainBreak how = LRG_GRAIN_BREAK_ACROSS;
		guint         which = 0;
		guint         i;

		load[way] = sign * thickness;   /* 1 Pa of the whole */
		sum_plies (plies, n, FALSE, m);
		if (!solve_three (m, load, strain))
			break;
		/* what is left hardly resists: it has come apart */
		if (round == 0)
			soft = strain[way];
		else if (fabs (strain[way]) > 1e3 * fabs (soft))
			break;
		for (i = 0; i < n; i++)
		{
			const gdouble c = cos (plies[i].part->angle);
			const gdouble s = sin (plies[i].part->angle);
			const gdouble e1 = c * c * strain[0] + s * s * strain[1] + s * c * strain[2];
			const gdouble e2 = s * s * strain[0] + c * c * strain[1] - s * c * strain[2];
			const gdouble g12 = 2.0 * s * c * (strain[1] - strain[0]) + (c * c - s * s) * strain[2];
			const LrgGrain *g = &plies[i].grain;
			const gdouble below = 1.0 - g->poisson_ratio * g->poisson_ratio * g->stiffness_across / g->stiffness;
			const gdouble whole = plies[i].split || plies[i].part->kind == BARS ? 0.0 : 1.0;
			LrgGrainBreak so;
			gdouble       now;

			if (plies[i].gone)
				continue;
			now = lrg_grain_get_load (g, g->stiffness * (whole > 0.0 ? (e1 + g->poisson_ratio * g->stiffness_across / g->stiffness * e2) / below : e1),
			                          whole * g->stiffness_across * (e2 + g->poisson_ratio * e1) / below, whole * g->shear_stiffness * g12, &so);
			if (now > worst)
			{
				worst = now;
				which = i;
				how = so;
			}
		}
		if (worst <= 0.0)
			break;
		if (round == 0)
			*out_first = 1.0 / worst;
		most = MAX (most, 1.0 / worst);
		if (how == LRG_GRAIN_BREAK_ACROSS || plies[which].split || plies[which].grain.tension_across > 0.99 * plies[which].grain.tension)
			plies[which].gone = TRUE;
		else
			plies[which].split = TRUE;
	}
	return most;
}

/* ==== numbers of the whole ==== */

static const gchar *const by_theory[] = { "stiffness", "grain-stiffness", "poisson-ratio", "shear-stiffness", "bending-stiffness", "expansion", "tensile-strength",
	                                      "compressive-strength", "first-crack", "shear-strength", "grain-ratio", NULL };

gboolean
_lrg_laminate_works_out (const gchar *property)
{
	return g_strv_contains (by_theory, property) || g_str_equal (property, "density") || g_str_equal (property, "conductivity") || g_str_equal (property, "bending-strength");
}

static gdouble
mean_by_mass (LrgLaminate *self,
              const gchar *property)
{
	gdouble sum = 0.0;
	gdouble mass = 0.0;
	guint   i;

	for (i = 0; i < self->parts->len; i++)
	{
		const Part   *part = g_ptr_array_index (self->parts, i);
		const gdouble m = part->thickness * lrg_stuff_ask_or (part->stuff, "density", 1000.0);
		const gdouble x = lrg_stuff_ask (part->stuff, property);

		if (isfinite (x))
		{
			sum += m * x;
			mass += m;
		}
	}
	return mass > 0.0 ? sum / mass : NAN;
}

/* by volume, for what is per m3 or stands side by side */
static gdouble
mean_by_volume (LrgLaminate *self,
                const gchar *property,
                gboolean     after_each_other)
{
	gdouble sum = 0.0;
	gdouble all = 0.0;
	gdouble bars = 0.0;
	guint   i;

	for (i = 0; i < self->parts->len; i++)
	{
		const Part *part = g_ptr_array_index (self->parts, i);

		if (part->kind == BARS)
			bars += part->thickness;
		else
			all += part->thickness;
	}
	bars = MIN (bars / MAX (all, 1e-9), 1.0);
	for (i = 0; i < self->parts->len; i++)
	{
		const Part   *part = g_ptr_array_index (self->parts, i);
		const gdouble x = lrg_stuff_ask (part->stuff, property);
		const gdouble share = part->kind == BARS ? part->thickness : part->thickness * (1.0 - bars);

		if (!isfinite (x) || (after_each_other && (x <= 0.0 || part->kind == BARS)))
		{
			if (part->kind == BARS)
				continue;
			return NAN;
		}
		sum += after_each_other ? part->thickness / x : share * x;
	}
	if (all <= 0.0)
		return NAN;
	return after_each_other ? all / sum : sum / all;
}

static gdouble
halpin_tsai (gdouble fibre,
             gdouble matrix,
             gdouble share,
             gdouble shape)
{
	const gdouble eta = (fibre / matrix - 1.0) / (fibre / matrix + shape);

	return matrix * (1.0 + shape * eta * share) / (1.0 - eta * share);
}

static gdouble
ask_fibres (LrgLaminate *self,
            const gchar *property)
{
	const Part   *fibre = g_ptr_array_index (self->parts, 0);
	const Part   *matrix = g_ptr_array_index (self->parts, 1);
	const gdouble v = fibre->thickness;
	const gdouble em = lrg_stuff_ask_or (matrix->stuff, "stiffness", 3e9);
	LrgGrain      f;
	LrgGrain      m;
	gdouble       along;

	lrg_grain_read (&f, fibre->stuff);
	lrg_grain_read (&m, matrix->stuff);
	along = v * f.stiffness + (1.0 - v) * m.stiffness;
	if (g_str_equal (property, "density") || g_str_equal (property, "conductivity-along"))
		return mean_by_volume (self, g_str_equal (property, "density") ? property : "conductivity", FALSE);
	if (g_str_equal (property, "conductivity"))
	{
		const gdouble a = lrg_stuff_ask (fibre->stuff, property);
		const gdouble b = lrg_stuff_ask (matrix->stuff, property);

		return a > 0.0 && b > 0.0 ? halpin_tsai (a, b, v, 1.0) : NAN;
	}
	if (g_str_equal (property, "stiffness"))
		return along;
	if (g_str_equal (property, "grain-stiffness"))
		return halpin_tsai (f.stiffness_across, m.stiffness, v, 2.0) / along;
	if (g_str_equal (property, "shear-stiffness"))
		return halpin_tsai (f.shear_stiffness, m.shear_stiffness, v, 1.0);
	if (g_str_equal (property, "poisson-ratio"))
		return v * f.poisson_ratio + (1.0 - v) * m.poisson_ratio;
	/* the fibres tear first; what is round them bears what it does at that
	 * strain */
	if (g_str_equal (property, "tensile-strength"))
		return v * f.tension + (1.0 - v) * MIN (m.tension, em * f.tension / f.stiffness);
	if (g_str_equal (property, "strain-at-break"))
		return f.tension / f.stiffness;
	if (g_str_equal (property, "grain-ratio"))
	{
		/* Chamis (1984): the matrix with holes in it */
		const gdouble across = m.tension * (1.0 - (sqrt (v) - v) * (1.0 - m.stiffness / f.stiffness_across));

		return MIN (across / (v * f.tension + (1.0 - v) * MIN (m.tension, em * f.tension / f.stiffness)), 1.0);
	}
	if (g_str_equal (property, "shear-strength"))
		return m.shear * (1.0 - (sqrt (v) - v) * (1.0 - m.shear_stiffness / f.shear_stiffness));
	if (g_str_equal (property, "compressive-strength"))
		/* fibres buckle at something like 0.6 of what they are torn at; no better
		 * rule goes without knowing how straight they are */
		return MIN (0.6 * v * f.tension + (1.0 - v) * m.compression, m.shear_stiffness / MAX (1.0 - v, 0.05));
	if (g_str_equal (property, "expansion"))
	{
		const gdouble a = lrg_stuff_ask (fibre->stuff, property);
		const gdouble b = lrg_stuff_ask (matrix->stuff, property);

		return (v * f.stiffness * a + (1.0 - v) * m.stiffness * b) / along;   /* Schapery 1968 */
	}
	return mean_by_mass (self, property);
}

static gdouble
work_out (LrgLaminate *self,
          const gchar *property)
{
	static const gchar *const outer[] = { "hardness", "water-angle", "water-angle-spread", "water-uptake", "corrosion-rate", "rot-rate",
	                                      "roughness-depth", "ignition-point", NULL };
	const Part        *last = g_ptr_array_index (self->parts, 0);
	g_autofree Ply    *plies = NULL;
	gdouble            m[3][3];
	gdouble            load[3] = { 1.0, 0.0, 0.0 };
	gdouble            x[3] = { 0.0, 0.0, 0.0 };
	gdouble            h;
	gdouble            first;
	guint              n;
	guint              i;

	if (last->kind == FIBRE)
		return ask_fibres (self, property);
	if (g_str_equal (property, "thickness"))
		return lrg_laminate_get_thickness (self);
	if (g_str_equal (property, "density"))
		return mean_by_volume (self, property, FALSE);
	if (g_str_equal (property, "conductivity"))
		return mean_by_volume (self, property, TRUE);
	if (g_str_equal (property, "conductivity-along"))
		return mean_by_volume (self, "conductivity", FALSE);
	if (g_strv_contains (outer, property))
	{
		for (i = 0; i < self->parts->len; i++)
			if (((const Part *) g_ptr_array_index (self->parts, i))->kind == LAYER)
				last = g_ptr_array_index (self->parts, i);
		return lrg_stuff_ask (last->stuff, property);
	}
	if (g_str_equal (property, "bending-strength"))
	{
		g_autoptr(LrgSection) section = lrg_laminate_make_section (self, 1.0, 0.0);

		h = lrg_section_get_thickness (section);
		return h > 0.0 ? 6.0 * lrg_section_get_strength (section, NULL) / (h * h) : NAN;
	}
	if (!g_strv_contains (by_theory, property))
		return mean_by_mass (self, property);
	/* a layer nobody knows the stiffness of leaves the whole unknown */
	for (i = 0; i < self->parts->len; i++)
		if (!isfinite (lrg_stuff_ask (((const Part *) g_ptr_array_index (self->parts, i))->stuff, "stiffness")))
			return NAN;
	plies = make_plies (self, &n, &h);
	if (g_str_equal (property, "tensile-strength"))
		return find_strength (plies, n, h, 0, 1.0, &first);
	if (g_str_equal (property, "compressive-strength"))
		return find_strength (plies, n, h, 0, -1.0, &first);
	if (g_str_equal (property, "shear-strength"))
		return find_strength (plies, n, h, 2, 1.0, &first);
	if (g_str_equal (property, "first-crack"))
	{
		find_strength (plies, n, h, 0, 1.0, &first);
		return first;
	}
	if (g_str_equal (property, "grain-ratio"))
	{
		const gdouble along = find_strength (plies, n, h, 0, 1.0, &first);

		for (i = 0; i < n; i++)
			plies[i].split = plies[i].gone = FALSE;
		return along > 0.0 ? MIN (find_strength (plies, n, h, 1, 1.0, &first) / along, 1.0) : NAN;
	}
	sum_plies (plies, n, g_str_equal (property, "bending-stiffness"), m);
	if (g_str_equal (property, "expansion"))
	{
		gdouble q[3][3];

		load[0] = 0.0;
		for (i = 0; i < n; i++)
		{
			const gdouble c = cos (plies[i].part->angle);
			const gdouble s = sin (plies[i].part->angle);
			const gdouble a1 = plies[i].expansion;
			const gdouble a2 = plies[i].expansion_across;
			const gdouble a[3] = { c * c * a1 + s * s * a2, s * s * a1 + c * c * a2, 2.0 * s * c * (a1 - a2) };
			guint         j;

			turn_ply (&plies[i], q);
			for (j = 0; j < 3; j++)
				load[j] += (q[j][0] * a[0] + q[j][1] * a[1] + q[j][2] * a[2]) * (plies[i].high - plies[i].low);
		}
		return solve_three (m, load, x) ? x[0] : NAN;
	}
	if (!solve_three (m, load, x) || x[0] <= 0.0)
		return NAN;
	if (g_str_equal (property, "bending-stiffness"))
		return 12.0 / (h * h * h * x[0]);
	if (g_str_equal (property, "poisson-ratio"))
		return -x[1] / x[0];
	first = 1.0 / (h * x[0]);
	if (g_str_equal (property, "stiffness"))
		return first;
	load[0] = 0.0;
	i = g_str_equal (property, "grain-stiffness") ? 1 : 2;
	load[i] = 1.0;
	if (!solve_three (m, load, x) || x[i] <= 0.0)
		return NAN;
	return i == 1 ? MIN (1.0 / (h * x[1]) / first, 1.0) : 1.0 / (h * x[2]);
}

gdouble
lrg_laminate_ask (LrgLaminate *self,
                  const gchar *property,
                  gdouble      temperature,
                  gdouble      wetness,
                  gdouble      rate)
{
	gdouble *kept;
	gdouble  value;
	guint    i;

	g_return_val_if_fail (LRG_IS_LAMINATE (self) && property != NULL, NAN);
	/* not said is as usual */
	temperature = isfinite (temperature) ? temperature : 293.15;
	wetness = isfinite (wetness) ? wetness : 0.0;
	rate = isfinite (rate) ? rate : 0.0;
	value = lrg_stuff_ask (self->known, property);
	if (isfinite (value) || self->parts->len == 0 || self->asking)
		return value;
	if (self->changes != _lrg_substance_get_changes () || temperature != self->temperature || wetness != self->wetness || rate != self->rate)
	{
		g_hash_table_remove_all (self->worked_out);
		self->changes = _lrg_substance_get_changes ();
		self->temperature = temperature;
		self->wetness = wetness;
		self->rate = rate;
		for (i = 0; i < self->parts->len; i++)
		{
			LrgStuff *stuff = ((Part *) g_ptr_array_index (self->parts, i))->stuff;

			lrg_stuff_set_state (stuff, temperature, wetness, NAN);
			lrg_stuff_set_rate (stuff, rate);
		}
	}
	kept = g_hash_table_lookup (self->worked_out, GUINT_TO_POINTER (g_quark_from_string (property)));
	if (kept != NULL)
		return *kept;
	self->asking = TRUE;
	value = work_out (self, property);
	self->asking = FALSE;
	kept = g_new (gdouble, 1);
	*kept = value;
	g_hash_table_insert (self->worked_out, GUINT_TO_POINTER (g_quark_from_string (property)), kept);
	return value;
}

static gdouble
ask_laminate (gpointer     substance,
              const gchar *property,
              gdouble      temperature,
              gdouble      wetness,
              gdouble      rate)
{
	return lrg_laminate_ask (substance, property, temperature, wetness, rate);
}

LrgStuff *
lrg_laminate_get_stuff (LrgLaminate *self)
{
	g_return_val_if_fail (LRG_IS_LAMINATE (self), NULL);
	return lrg_stuff_new_asking (ask_laminate, g_object_ref (self), g_object_unref);
}

LrgSection *
lrg_laminate_make_section (LrgLaminate *self,
                           gdouble      width,
                           gdouble      angle)
{
	LrgSection *section;
	guint       i;

	g_return_val_if_fail (LRG_IS_LAMINATE (self), NULL);
	section = lrg_section_new ();
	for (i = 0; i < self->parts->len; i++)
	{
		const Part *part = g_ptr_array_index (self->parts, i);

		if (part->kind == LAYER)
			lrg_section_add_layer (section, part->stuff, part->thickness, width, part->angle - angle);
	}
	for (i = 0; i < self->parts->len; i++)
	{
		const Part   *part = g_ptr_array_index (self->parts, i);
		const gdouble along = cos (part->angle - angle);

		/* bars count by the part of their force that goes along */
		if (part->kind == BARS && fabs (along) > 0.05)
			lrg_section_add_bars (section, part->stuff, part->height, part->thickness * width * along * along);
	}
	return section;
}

/* ==== files ==== */

static LrgStuff *
find_stuff (YamlMapping       *map,
            const gchar       *key,
            LrgStuffFindFunc   find,
            gpointer           user_data,
            const gchar      **out_name,
            GError           **error)
{
	LrgStuff *stuff;

	*out_name = lrg_voxel_yaml_scalar (yaml_mapping_get_member (map, key));
	if (*out_name == NULL)
	{
		g_set_error (error, LRG_LAMINATE_ERROR, LRG_LAMINATE_ERROR_INVALID, "a part does not say what it is of (\"%s\")", key);
		return NULL;
	}
	stuff = find != NULL ? find (*out_name, user_data) : lrg_stuff_find (*out_name);
	if (stuff == NULL)
		g_set_error (error, LRG_LAMINATE_ERROR, LRG_LAMINATE_ERROR_UNKNOWN, "nobody knows the material \"%s\"", *out_name);
	return stuff;
}

static gboolean
read_number (YamlMapping  *map,
             const gchar  *key,
             gdouble       low,
             gdouble       high,
             gdouble      *value,
             GError      **error)
{
	YamlNode *node = yaml_mapping_get_member (map, key);

	return node == NULL || lrg_voxel_yaml_double (node, key, low, high, value, error);
}

static gboolean
read_parts (LrgLaminate       *self,
            YamlNode          *node,
            gboolean           bars,
            LrgStuffFindFunc   find,
            gpointer           user_data,
            GError           **error)
{
	static const gchar *const layer_keys[] = { "of", "thickness", "angle", "share", NULL };
	static const gchar *const bar_keys[] = { "of", "diameter", "spacing", "height", "angle", NULL };
	YamlSequence             *list = lrg_voxel_yaml_sequence (node, bars ? "bars" : "layers", error);
	guint                     i;

	if (list == NULL)
		return FALSE;
	/* working out the strength of the whole goes by the square of their number */
	if (yaml_sequence_get_length (list) > MAX_PARTS || self->parts->len + yaml_sequence_get_length (list) > MAX_PARTS)
	{
		g_set_error (error, LRG_LAMINATE_ERROR, LRG_LAMINATE_ERROR_INVALID, "%s: more than %u layers and bars are too many", bars ? "bars" : "layers", MAX_PARTS);
		return FALSE;
	}
	for (i = 0; i < yaml_sequence_get_length (list); i++)
	{
		YamlMapping        *map = lrg_voxel_yaml_mapping (yaml_sequence_get_element (list, i), "a layer", error);
		g_autoptr(LrgStuff) stuff = NULL;
		const gchar        *name;
		gdouble             thickness = NAN;
		gdouble             angle = 0.0;
		gdouble             diameter = NAN;
		gdouble             spacing = NAN;
		gdouble             height = NAN;
		gdouble             share = 1.0;

		if (map == NULL || !lrg_voxel_yaml_check_keys (map, bars ? bar_keys : layer_keys, "a layer", error) ||
		    (stuff = find_stuff (map, "of", find, user_data, &name, error)) == NULL ||
		    !read_number (map, "thickness", 1e-9, 1e4, &thickness, error) || !read_number (map, "angle", -360.0, 360.0, &angle, error) ||
		    !read_number (map, "diameter", 1e-7, 10.0, &diameter, error) || !read_number (map, "spacing", 1e-7, 1e4, &spacing, error) ||
		    !read_number (map, "height", 0.0, 1e4, &height, error) || !read_number (map, "share", 1e-6, 1.0, &share, error))
			return FALSE;
		if (bars ? isnan (diameter) || isnan (spacing) || isnan (height) : isnan (thickness))
		{
			g_set_error (error, LRG_LAMINATE_ERROR, LRG_LAMINATE_ERROR_INVALID, "%s of \"%s\": %s", bars ? "bars" : "a layer", name,
			             bars ? "diameter, spacing and height are needed" : "thickness is needed");
			return FALSE;
		}
		if (bars)
			lrg_laminate_add_bars (self, name, stuff, diameter, spacing, height, angle * G_PI / 180.0);
		else
		{
			if (share < 1.0)
			{
				Loose *loose = g_new (Loose, 1);

				loose->stuff = g_steal_pointer (&stuff);
				loose->share = share;
				stuff = lrg_stuff_new_asking (ask_loose, loose, free_loose);
			}
			add_part (self, LAYER, name, stuff, thickness, angle * G_PI / 180.0)->share = share;
		}
	}
	return TRUE;
}

LrgLaminate *
lrg_laminate_new_from_data (const gchar       *text,
                            gssize             length,
                            LrgStuffFindFunc   find,
                            gpointer           user_data,
                            GError           **error)
{
	static const gchar *const fibre_keys[] = { "of", "in", "share", NULL };
	g_autoptr(YamlParser)     parser = yaml_parser_new ();
	g_autoptr(LrgLaminate)    self = lrg_laminate_new ();
	YamlMapping              *root;
	guint                     i;

	g_return_val_if_fail (text != NULL, NULL);
	root = lrg_voxel_yaml_load_root (parser, text, length, "a material", error);
	if (root == NULL)
		return NULL;
	for (i = 0; i < yaml_mapping_get_size (root); i++)
	{
		const gchar *key = yaml_mapping_get_key (root, i);
		YamlNode    *value = yaml_mapping_get_value (root, i);
		const gchar *word = lrg_voxel_yaml_scalar (value);

		if (g_str_equal (key, "type"))
		{
			if (g_strcmp0 (word, "material") != 0)
			{
				g_set_error (error, LRG_LAMINATE_ERROR, LRG_LAMINATE_ERROR_INVALID, "this is no material but \"%s\"", word != NULL ? word : "?");
				return NULL;
			}
		}
		else if (g_str_equal (key, "name"))
		{
			g_free (self->name);
			self->name = g_strdup (word);
		}
		else if (g_str_equal (key, "layers") && word != NULL && strcspn (word, "0123456789") > 0)
		{
			/* as LrgLayers has them */
			g_autoptr(LrgLayers)   layers = lrg_layers_new_from_text (word, error);
			g_autoptr(LrgLaminate) read = NULL;
			gdouble                whole = 0.0;
			guint                  j;

			if (layers == NULL)
				return NULL;
			if (!read_number (root, "thickness", 1e-9, 1e4, &whole, error))
				return NULL;
			if (!isfinite (lrg_layers_get_wall (layers)) && whole <= 0.0)
			{
				g_set_error_literal (error, LRG_LAMINATE_ERROR, LRG_LAMINATE_ERROR_INVALID, "layers: one fills the rest, but of what? \"thickness:\" of the whole is needed");
				return NULL;
			}
			read = lrg_laminate_new_from_layers (layers, whole);
			for (j = 0; j < read->parts->len; j++)
			{
				const Part         *part = g_ptr_array_index (read->parts, j);
				g_autoptr(LrgStuff) stuff = find != NULL ? find (part->name, user_data) : lrg_stuff_find (part->name);

				if (stuff == NULL)
				{
					g_set_error (error, LRG_LAMINATE_ERROR, LRG_LAMINATE_ERROR_UNKNOWN, "nobody knows the material \"%s\"", part->name);
					return NULL;
				}
				if (part->share < 1.0)
				{
					Loose *loose = g_new (Loose, 1);

					loose->stuff = g_steal_pointer (&stuff);
					loose->share = part->share;
					stuff = lrg_stuff_new_asking (ask_loose, loose, free_loose);
				}
				add_part (self, LAYER, part->name, stuff, part->thickness, part->angle)->share = part->share;
			}
		}
		else if ((g_str_equal (key, "layers") && word == NULL) || g_str_equal (key, "bars"))
		{
			if (!read_parts (self, value, *key == 'b', find, user_data, error))
				return NULL;
		}
		else if (g_str_equal (key, "fibres"))
		{
			YamlMapping        *map = lrg_voxel_yaml_mapping (value, "fibres", error);
			g_autoptr(LrgStuff) fibre = NULL;
			g_autoptr(LrgStuff) matrix = NULL;
			const gchar        *names[2];
			gdouble             share = 0.5;

			if (map == NULL || !lrg_voxel_yaml_check_keys (map, fibre_keys, "fibres", error) ||
			    (fibre = find_stuff (map, "of", find, user_data, &names[0], error)) == NULL ||
			    (matrix = find_stuff (map, "in", find, user_data, &names[1], error)) == NULL || !read_number (map, "share", 0.0, 0.95, &share, error))
				return NULL;
			lrg_laminate_set_fibres (self, names[0], fibre, names[1], matrix, share);
		}
		else if (word != NULL)
		{
			/* a number of this material; words (class, notes) are not for here */
			gchar  *end = NULL;
			gdouble number = g_ascii_strtod (word, &end);

			if (end != word && *end == '\0')
			{
				if (!isfinite (number))
				{
					g_set_error (error, LRG_LAMINATE_ERROR, LRG_LAMINATE_ERROR_INVALID, "%s is no number", key);
					return NULL;
				}
				lrg_laminate_set_number (self, key, number);
			}
		}
	}
	for (i = 0; i < self->parts->len; i++)
	{
		const PartKind kind = ((const Part *) g_ptr_array_index (self->parts, i))->kind;

		if ((kind == BARS && lrg_laminate_get_n_layers (self) == 0) ||
		    (kind == FIBRE && self->parts->len != 2))
		{
			g_set_error_literal (error, LRG_LAMINATE_ERROR, LRG_LAMINATE_ERROR_INVALID, "bars need layers to lie in, and fibres go without layers");
			return NULL;
		}
	}
	return g_steal_pointer (&self);
}

LrgLaminate *
lrg_laminate_new_from_file (const gchar       *path,
                            LrgStuffFindFunc   find,
                            gpointer           user_data,
                            GError           **error)
{
	g_autofree gchar *text = NULL;
	gsize             length = 0;
	LrgLaminate      *self;

	g_return_val_if_fail (path != NULL, NULL);
	text = _lrg_substance_read_file (path, &length, error);
	if (text == NULL)
		return NULL;
	self = lrg_laminate_new_from_data (text, (gssize) length, find, user_data, error);
	if (self == NULL)
		g_prefix_error (error, "%s: ", path);
	return self;
}

static void
write_number (GString     *text,
              const gchar *before,
              const gchar *key,
              gdouble      value)
{
	gchar number[G_ASCII_DTOSTR_BUF_SIZE];

	g_string_append_printf (text, "%s%s: %s", before, key, g_ascii_formatd (number, sizeof number, "%.12g", value));
}

gchar *
lrg_laminate_to_data (LrgLaminate *self)
{
	GString *text;
	gboolean begun = FALSE;
	guint    i;

	g_return_val_if_fail (LRG_IS_LAMINATE (self), NULL);
	text = g_string_new ("type: material\n");
	if (self->name != NULL)
		g_string_append_printf (text, "name: %s\n", self->name);
	for (i = 0; i < self->parts->len; i++)
	{
		const Part *part = g_ptr_array_index (self->parts, i);
		const gchar *of = part->name != NULL ? part->name : "unnamed";

		if (part->kind == FIBRE)
			g_string_append_printf (text, "fibres: { of: %s, in: ", of);
		else if (part->kind == MATRIX)
		{
			g_string_append (text, of);
			write_number (text, ", ", "share", 1.0 - part->thickness);
			g_string_append (text, " }\n");
		}
		else if (part->kind == LAYER)
		{
			g_string_append_printf (text, "%s  - { of: %s", begun ? "" : "layers:\n", of);
			write_number (text, ", ", "thickness", part->thickness);
			if (part->angle != 0.0)
				write_number (text, ", ", "angle", part->angle * 180.0 / G_PI);
			if (part->share < 1.0)
				write_number (text, ", ", "share", part->share);
			g_string_append (text, " }\n");
			begun = TRUE;
		}
	}
	for (i = 0, begun = FALSE; i < self->parts->len; i++)
	{
		const Part *part = g_ptr_array_index (self->parts, i);

		if (part->kind != BARS)
			continue;
		g_string_append_printf (text, "%s  - { of: %s", begun ? "" : "bars:\n", part->name != NULL ? part->name : "unnamed");
		write_number (text, ", ", "diameter", part->diameter);
		write_number (text, ", ", "spacing", part->spacing);
		write_number (text, ", ", "height", part->height);
		if (part->angle != 0.0)
			write_number (text, ", ", "angle", part->angle * 180.0 / G_PI);
		g_string_append (text, " }\n");
		begun = TRUE;
	}
	for (i = 0; i < self->known_names->len; i++)
	{
		const gchar  *name = g_ptr_array_index (self->known_names, i);
		const gdouble value = lrg_stuff_ask (self->known, name);

		if (isfinite (value))
		{
			write_number (text, "", name, value);
			g_string_append_c (text, '\n');
		}
	}
	return g_string_free (text, FALSE);
}
