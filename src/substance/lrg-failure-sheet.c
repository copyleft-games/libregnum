/* lrg-failure-sheet.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <string.h>

#include "lrg-failure-settings-private.h"
#include "lrg-failure-skin-private.h"
#include "../air/lrg-blast.h"
#include "../core/lrg-math3d.h"
#include "../destruction/lrg-destructible.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"

#define STATE_VERSION (2u)
#define TNT           (4.6e6)      /* J/kg */
#define RHO_C         (413.0)      /* of air at room temperature, Pa s / m */

struct _LrgFailureSheet
{
	GObject                 parent_instance;
	gchar                  *id;
	gdouble                 width;
	gdouble                 height;
	gdouble                 thick;
	LrgSubstanceAskFunc     ask;
	gpointer                substance;
	gboolean                held;
	gboolean                backed;
	gdouble                 grain;
	gdouble                 loss;
	gdouble                 temperature;
	gdouble                 wetness;
	LrgDestructionMaterial *material;
	gfloat                  matrix[16];
	GArray                 *scars;       /* FailureScar */
	gboolean                gone;
	guint                   version;
	gboolean                slides;     /* the next hit does, so far, in the frame of the panel */
	gdouble                 slide[3];
	gdouble                 slides_deep;
	LrgFailureSettings     *settings;    /* nullable */
	gdouble                 lost_mass;   /* kg that broke out */

	/* Of several layers, or NULL: sheets of one layer, that at +z first.  They keep the
	 * scars; the whole has none of its own. */
	GPtrArray              *layers;
	gdouble                 offset;      /* z of the middle of a layer in the whole */
	gdouble                 gap;         /* m of air behind it */
	guint                   struck;      /* the layer that tells of a hit */
	gboolean                guest;       /* somebody else says what happens to it */
	gboolean                detached;    /* whom it asked is gone */
	gboolean                rough;       /* it broke into grains when it was last drawn */
	guint                   epoch;       /* another one when scars went that were there */
	guint                   next;        /* the number of the next scar */
	gdouble                 open_sum;    /* m2 open by the first @open_known scars of @open_epoch */
	gdouble                 open_widest;
	guint                   open_known;
	guint                   open_epoch;

	/* On a mesh of any shape, or NULL: the mesh in metres. */
	LrgMeshData            *base;
	gboolean                hollow;
	gdouble                 first;       /* m of the first layer of what is solid, 0: the rest */
	GArray                 *shell;       /* LrgFailureLayer: what is behind the first */
	gfloat                  low[3];
	gfloat                  high[3];
	gdouble                 struck_axes[9];
	gdouble                 struck_deep;
	gdouble                 way_out;     /* m from where it was hit to where the last bullet came out */
};

static void lrg_failure_sheet_destructible_init (LrgDestructibleInterface *iface);
static void lrg_failure_sheet_stateful_init     (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgFailureSheet, lrg_failure_sheet, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_failure_sheet_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DESTRUCTIBLE, lrg_failure_sheet_destructible_init))

enum
{
	SIGNAL_STRUCK,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void on_layer_struck (LrgFailureSheet *layer, const LrgFailureMark *mark, gdouble *point, gdouble *way, LrgFailureSheet *self);

GType
lrg_failure_sheet_slot_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_FAILURE_SHEET_SLOT_SKIN, "LRG_FAILURE_SHEET_SLOT_SKIN", "skin" },
			{ LRG_FAILURE_SHEET_SLOT_INSIDE, "LRG_FAILURE_SHEET_SLOT_INSIDE", "inside" },
			{ LRG_FAILURE_SHEET_SLOT_CRACK, "LRG_FAILURE_SHEET_SLOT_CRACK", "crack" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgFailureSheetSlot", values));
	}
	return (GType) type;
}

static void
lrg_failure_sheet_finalize (GObject *object)
{
	LrgFailureSheet *self = LRG_FAILURE_SHEET (object);

	g_free (self->id);
	g_clear_object (&self->material);
	g_clear_object (&self->settings);
	g_array_unref (self->scars);
	g_clear_pointer (&self->layers, g_ptr_array_unref);
	g_clear_pointer (&self->shell, g_array_unref);
	g_clear_pointer (&self->base, lrg_mesh_data_free);
	G_OBJECT_CLASS (lrg_failure_sheet_parent_class)->finalize (object);
}

static void
lrg_failure_sheet_class_init (LrgFailureSheetClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_failure_sheet_finalize;

	/**
	 * LrgFailureSheet::struck:
	 * @sheet: the sheet
	 * @mark: what happened
	 * @point: (type gpointer): three doubles: where, in the frame of the sheet, on
	 *   the face that was hit
	 * @direction: (type gpointer): three doubles: the flight, a unit vector
	 *
	 * Something left a trace: for pieces, dust and sounds.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_STRUCK] = g_signal_new ("struck", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3,
	                                       LRG_TYPE_FAILURE_MARK | G_SIGNAL_TYPE_STATIC_SCOPE, G_TYPE_POINTER, G_TYPE_POINTER);
}

static void
lrg_failure_sheet_init (LrgFailureSheet *self)
{
	self->held = TRUE;
	self->temperature = 293.15;
	self->scars = g_array_new (FALSE, TRUE, sizeof (FailureScar));
	lrg_math3d_identity (self->matrix);
}

LrgFailureSheet *
lrg_failure_sheet_new (const gchar         *id,
                       gdouble              width,
                       gdouble              height,
                       gdouble              thickness,
                       LrgSubstanceAskFunc  ask,
                       gpointer             substance)
{
	LrgFailureSheet *self;

	g_return_val_if_fail (id != NULL && ask != NULL, NULL);
	self = g_object_new (LRG_TYPE_FAILURE_SHEET, NULL);
	self->id = g_strdup (id);
	self->width = failure_sane (width, 1e-3, 1e4);
	self->height = failure_sane (height, 1e-3, 1e4);
	self->thick = failure_sane (thickness, 1e-5, 1e3);
	self->ask = ask;
	self->substance = substance;
	return self;
}

LrgFailureSheet *
lrg_failure_sheet_new_for_mesh (const gchar         *id,
                                const LrgMeshData   *mesh,
                                gdouble              wall,
                                LrgSubstanceAskFunc  ask,
                                gpointer             substance)
{
	LrgFailureSheet *self;
	gdouble          size[3];
	guint            thin = 0;
	guint            k;

	g_return_val_if_fail (id != NULL && mesh != NULL && ask != NULL, NULL);
	self = lrg_failure_sheet_new (id, 1.0, 1.0, 1.0, ask, substance);
	self->base = lrg_mesh_data_copy (mesh);
	self->hollow = wall > 0.0;
	if (!lrg_mesh_data_get_bounds (self->base, self->low, self->high))
	{
		memset (self->low, 0, sizeof self->low);
		memset (self->high, 0, sizeof self->high);
	}
	for (k = 0; k < 3; k++)
	{
		size[k] = failure_sane ((gdouble) self->high[k] - self->low[k], 1e-4, 1e4);
		if (size[k] < size[thin])
			thin = k;
	}
	/* as large as it is, seen where it is broadest */
	self->width = size[(thin + 1u) % 3u];
	self->height = size[(thin + 2u) % 3u];
	self->thick = self->hollow ? failure_sane (wall, 1e-5, 1e3) : size[thin];
	return self;
}

guint
lrg_failure_sheet_add_layer (LrgFailureSheet     *self,
                             gdouble              gap,
                             gdouble              thickness,
                             LrgSubstanceAskFunc  ask,
                             gpointer             substance)
{
	LrgFailureSheet *layer;
	gdouble          z;
	guint            i;

	g_return_val_if_fail (LRG_IS_FAILURE_SHEET (self) && ask != NULL, 0);
	g_return_val_if_fail (self->scars->len == 0 && !self->gone, 0);
	if (self->base != NULL)
	{
		LrgFailureLayer own;

		memset (&own, 0, sizeof own);
		own.ask = ask;
		own.substance = substance;
		own.thickness = failure_sane (thickness, 1e-5, 1e3);
		own.gap = failure_sane (gap, 0.0, 1e3);      /* before it */
		if (self->shell == NULL)
			self->shell = g_array_new (FALSE, TRUE, sizeof (LrgFailureLayer));
		g_array_append_val (self->shell, own);
		return self->shell->len;
	}
	if (self->layers == NULL)
	{
		self->layers = g_ptr_array_new_with_free_func (g_object_unref);
		layer = lrg_failure_sheet_new (self->id, self->width, self->height, self->thick, self->ask, self->substance);
		g_signal_connect (layer, "struck", G_CALLBACK (on_layer_struck), self);
		g_ptr_array_add (self->layers, layer);
	}
	g_return_val_if_fail (self->layers->len < FAILURE_SHEET_MAX_LAYERS, self->layers->len - 1u);
	((LrgFailureSheet *) g_ptr_array_index (self->layers, self->layers->len - 1u))->gap = failure_sane (gap, 0.0, 1e3);
	layer = lrg_failure_sheet_new (self->id, self->width, self->height, thickness, ask, substance);
	g_signal_connect (layer, "struck", G_CALLBACK (on_layer_struck), self);
	g_ptr_array_add (self->layers, layer);
	/* from the front to the back round the middle of the whole */
	self->thick = 0.0;
	for (i = 0; i < self->layers->len; i++)
	{
		layer = g_ptr_array_index (self->layers, i);
		self->thick += layer->thick + (i + 1u < self->layers->len ? layer->gap : 0.0);
	}
	z = 0.5 * self->thick;
	for (i = 0; i < self->layers->len; i++)
	{
		layer = g_ptr_array_index (self->layers, i);
		layer->offset = z - 0.5 * layer->thick;
		layer->held = self->held;
		layer->grain = self->grain;
		z -= layer->thick + layer->gap;
	}
	self->version++;
	return self->layers->len - 1u;
}

guint
lrg_failure_sheet_get_n_layers (LrgFailureSheet *self)
{
	g_return_val_if_fail (LRG_IS_FAILURE_SHEET (self), 0);
	return self->layers != NULL ? self->layers->len : self->shell != NULL ? self->shell->len + 1u : 1u;
}

gdouble
lrg_failure_sheet_get_lost_mass (LrgFailureSheet *self)
{
	g_return_val_if_fail (LRG_IS_FAILURE_SHEET (self), 0.0);
	return self->lost_mass;
}

static LrgFailureSheet *
layer_of (LrgFailureSheet *self,
          guint            index)
{
	return self->layers != NULL ? g_ptr_array_index (self->layers, index) : self;
}

LrgFailureSheet *
_lrg_failure_sheet_get_struck (LrgFailureSheet *self,
                               guint           *index)
{
	if (index != NULL)
		*index = self->struck;
	return layer_of (self, self->struck);
}

const LrgMeshData *
_lrg_failure_sheet_get_base (LrgFailureSheet *self)
{
	return self->base;
}

guint
_lrg_failure_sheet_get_next (LrgFailureSheet *self)
{
	return self->next;
}

void
_lrg_failure_sheet_set_first (LrgFailureSheet *self,
                              gdouble          thickness)
{
	self->first = failure_sane (thickness, 0.0, 1e3);
}

gdouble
_lrg_failure_sheet_get_way_out (LrgFailureSheet *self)
{
	return self->way_out;
}

/* says nothing of anything */
static gdouble
ask_nobody (gpointer     substance,
            const gchar *property,
            gdouble      temperature,
            gdouble      wetness,
            gdouble      rate)
{
	return NAN;
}

void
_lrg_failure_sheet_detach (LrgFailureSheet *self)
{
	guint i;

	self->detached = TRUE;
	self->ask = ask_nobody;
	self->substance = NULL;
	for (i = 0; self->shell != NULL && i < self->shell->len; i++)
	{
		LrgFailureLayer *own = &g_array_index (self->shell, LrgFailureLayer, i);

		own->ask = ask_nobody;
		own->substance = NULL;
	}
	for (i = 0; self->layers != NULL && i < self->layers->len; i++)
		_lrg_failure_sheet_detach (layer_of (self, i));
}

void
lrg_failure_sheet_set_support (LrgFailureSheet *self,
                               gboolean         held,
                               gboolean         backed,
                               gdouble          grain)
{
	g_return_if_fail (LRG_IS_FAILURE_SHEET (self));
	grain = isfinite (grain) ? fmod (grain, 2.0 * G_PI) : 0.0;
	/* splits run another way: what was worked out for a mesh holds no longer */
	if (grain != self->grain)
		self->epoch++;
	self->held = held;
	self->backed = backed;
	self->grain = grain;
	if (self->layers != NULL)
	{
		guint i;

		for (i = 0; i < self->layers->len; i++)
		{
			layer_of (self, i)->held = held;
			layer_of (self, i)->grain = self->grain;
		}
	}
	self->version++;
}

void
lrg_failure_sheet_set_state (LrgFailureSheet *self,
                             gdouble          loss,
                             gdouble          temperature,
                             gdouble          wetness)
{
	g_return_if_fail (LRG_IS_FAILURE_SHEET (self));
	self->loss = failure_sane (loss, 0.0, self->thick);
	self->temperature = temperature > 0.0 && temperature < 1e6 ? temperature : 293.15;
	self->wetness = failure_sane (wetness, 0.0, 100.0);
	if (self->layers != NULL)
	{
		guint i;

		/* rust and rot begin at the front */
		for (i = 0; i < self->layers->len; i++)
			lrg_failure_sheet_set_state (layer_of (self, i), i == 0 ? loss : 0.0, temperature, wetness);
	}
}

void
lrg_failure_sheet_set_settings (LrgFailureSheet    *self,
                                LrgFailureSettings *settings)
{
	g_return_if_fail (LRG_IS_FAILURE_SHEET (self) && (settings == NULL || LRG_IS_FAILURE_SETTINGS (settings)));
	g_set_object (&self->settings, settings);
	if (self->layers != NULL)
	{
		guint i;

		for (i = 0; i < self->layers->len; i++)
			g_set_object (&layer_of (self, i)->settings, settings);
	}
}

void
lrg_failure_sheet_set_transform (LrgFailureSheet *self,
                                 const gfloat    *matrix)
{
	guint i;

	g_return_if_fail (LRG_IS_FAILURE_SHEET (self) && matrix != NULL);
	for (i = 0; i < 16; i++)
		if (!isfinite (matrix[i]))
			return;
	memcpy (self->matrix, matrix, sizeof self->matrix);
}

void
lrg_failure_sheet_set_material (LrgFailureSheet        *self,
                                LrgDestructionMaterial *material)
{
	g_return_if_fail (LRG_IS_FAILURE_SHEET (self));
	g_set_object (&self->material, material);
}

void
lrg_failure_sheet_get_size (LrgFailureSheet *self,
                            gdouble         *width,
                            gdouble         *height,
                            gdouble         *thickness)
{
	g_return_if_fail (LRG_IS_FAILURE_SHEET (self));
	if (width != NULL)
		*width = self->width;
	if (height != NULL)
		*height = self->height;
	if (thickness != NULL)
		*thickness = self->thick;
}

static void
get_shape (LrgFailureSheet *self,
           FailureShape    *shape)
{
	gdouble stretch = self->ask (self->substance, "strain-at-break", self->temperature, self->wetness, 0.0);
	gdouble tough = self->ask (self->substance, "toughness", self->temperature, self->wetness, 0.0);
	gdouble tensile = self->ask (self->substance, "tensile-strength", self->temperature, self->wetness, 0.0);

	shape->width = self->width;
	shape->height = self->height;
	shape->thick = self->thick;
	shape->grain = self->grain;
	/* the grains one sees in a break are those of the zone that crumbles */
	shape->rough = stretch < 0.01 && pow (tough / tensile, 2.0) > 0.003;
}

/* ==========================================================================
 * What is there
 * ========================================================================== */

static gboolean
open_at (LrgFailureSheet    *self,
         const FailureShape *shape,
         gdouble             x,
         gdouble             y,
         guint               n_scars)
{
	guint i;

	for (i = 0; i < n_scars; i++)
	{
		const FailureScar *scar = &g_array_index (self->scars, FailureScar, i);

		/* petals stand out of the way */
		if (scar->mark.through && scar->mark.petals > 0 && hypot (x - scar->at[0], y - scar->at[1]) < scar->mark.open_radius)
			return TRUE;
	}
	{
		/* a view of the first few alone */
		GArray view = *self->scars;

		view.len = n_scars;
		return _lrg_failure_scars_open (&view, shape, x, y) < 0.0;
	}
}

gdouble
lrg_failure_sheet_get_thickness_at (LrgFailureSheet *self,
                                    gdouble          x,
                                    gdouble          y)
{
	FailureShape shape;
	gdouble      front;
	gdouble      back;

	g_return_val_if_fail (LRG_IS_FAILURE_SHEET (self), 0.0);
	if (self->gone || !(fabs (x) <= 0.5 * self->width) || !(fabs (y) <= 0.5 * self->height))
		return 0.0;
	if (self->layers != NULL)
	{
		gdouble sum = 0.0;
		guint   i;

		for (i = 0; i < self->layers->len; i++)
			sum += lrg_failure_sheet_get_thickness_at (layer_of (self, i), x, y);
		return sum;
	}
	if (self->base != NULL)
		return self->thick;
	get_shape (self, &shape);
	if (open_at (self, &shape, x, y, self->scars->len))
		return 0.0;
	_lrg_failure_scars_missing (self->scars, &shape, x, y, &front, &back);
	return MAX (self->thick - self->loss - MAX (front, 0.0) - MAX (back, 0.0), 0.0);
}

/* a place in a round hole, in one that is long and as large */
static void
stretch_sample (const FailureScar *scar,
                gdouble           *x,
                gdouble           *y)
{
	const gdouble length = hypot (scar->line[0], scar->line[1]);
	gdouble       u;
	gdouble       v;

	if (!(length > 0.0))
		return;
	u = ((*x - scar->at[0]) * scar->line[0] + (*y - scar->at[1]) * scar->line[1]) / length;
	v = ((*y - scar->at[1]) * scar->line[0] - (*x - scar->at[0]) * scar->line[1]) / length;
	u *= 0.9 * length / scar->mark.open_radius + 0.9 * scar->thin * scar->nose;
	v *= 0.7 * scar->thin;
	*x = scar->at[0] + (u * scar->line[0] - v * scar->line[1]) / length;
	*y = scar->at[1] + (u * scar->line[1] + v * scar->line[0]) / length;
}

gdouble
lrg_failure_sheet_get_open_area (LrgFailureSheet *self,
                                 gdouble         *largest)
{
	FailureShape shape;
	gdouble      area = 0.0;
	gdouble      widest = 0.0;
	guint        i;
	guint        ring;
	guint        k;

	g_return_val_if_fail (LRG_IS_FAILURE_SHEET (self), 0.0);
	if (self->gone)
	{
		if (largest != NULL)
			*largest = 0.5 * MIN (self->width, self->height);
		return self->width * self->height;
	}
	if (self->layers != NULL)
	{
		LrgFailureSheet *least = NULL;
		gdouble          smallest = G_MAXDOUBLE;

		/* open is what is open in all of them: the layer with the smallest holes says
		 * where to look */
		for (i = 0; i < self->layers->len; i++)
		{
			const gdouble one = lrg_failure_sheet_get_open_area (layer_of (self, i), NULL);

			if (!layer_of (self, i)->gone && one < smallest)
			{
				smallest = one;
				least = layer_of (self, i);
			}
		}
		if (least == NULL)
			area = self->width * self->height;
		else if (smallest > 0.0)
			for (i = 0; i < least->scars->len; i++)
			{
				const FailureScar *scar = &g_array_index (least->scars, FailureScar, i);
				const gdouble      a = scar->mark.open_radius;
				guint              n_open = 0;

				if (!scar->mark.through || !(a > 0.0))
					continue;
				get_shape (least, &shape);
				for (ring = 0; ring < 6; ring++)
					for (k = 0; k < 12; k++)
					{
						const gdouble at = a * sqrt ((ring + 0.5) / 6.0);
						gdouble       x = scar->at[0] + at * cos (2.0 * G_PI * k / 12.0);
						gdouble       y = scar->at[1] + at * sin (2.0 * G_PI * k / 12.0);

						stretch_sample (scar, &x, &y);

						if (fabs (x) <= 0.5 * self->width && fabs (y) <= 0.5 * self->height && !(i > 0 && open_at (least, &shape, x, y, i))
						    && !(lrg_failure_sheet_get_thickness_at (self, x, y) > 0.0))
							n_open++;
					}
				area += G_PI * a * a * n_open / 72.0;
				if (n_open > 36)
					widest = MAX (widest, a);
			}
		if (largest != NULL)
			*largest = widest;
		return MIN (area, self->width * self->height);
	}
	if (self->base != NULL)
	{
		/* they lie on a shape that turns: one that overlaps another counts for what is
		 * further away from it */
		for (i = 0; i < self->scars->len; i++)
		{
			const FailureScar *scar = &g_array_index (self->scars, FailureScar, i);
			gdouble            fresh = 1.0;

			if (!scar->mark.through || !(scar->mark.open_radius > 0.0))
				continue;
			widest = MAX (widest, scar->mark.open_radius);
			for (k = 0; k < i; k++)
			{
				const FailureScar *old = &g_array_index (self->scars, FailureScar, k);
				gdouble            apart = 0.0;
				guint              c;

				for (c = 0; c < 3; c++)
					apart += (scar->origin[c] - old->origin[c]) * (scar->origin[c] - old->origin[c]);
				if (old->mark.through && old->mark.open_radius > 0.0)
					fresh = MIN (fresh, CLAMP (sqrt (apart) / (scar->mark.open_radius + old->mark.open_radius), 0.0, 1.0));
			}
			area += fresh * G_PI * scar->mark.open_radius * scar->mark.open_radius;
		}
		if (largest != NULL)
			*largest = widest;
		return area;
	}
	get_shape (self, &shape);
	/* only what came since it was asked last has to be looked at */
	if (self->open_epoch != self->epoch || self->open_known > self->scars->len)
	{
		self->open_epoch = self->epoch;
		self->open_known = 0;
		self->open_sum = self->open_widest = 0.0;
	}
	area = self->open_sum;
	widest = self->open_widest;
	for (i = self->open_known; i < self->scars->len; i++)
	{
		const FailureScar *scar = &g_array_index (self->scars, FailureScar, i);
		const gdouble      a = scar->mark.open_radius;

		if (!scar->mark.through || !(a > 0.0))
			continue;
		widest = MAX (widest, a);
		/* what earlier ones had open is not open twice */
		for (ring = 0; ring < 6; ring++)
			for (k = 0; k < 12; k++)
			{
				const gdouble r = a * sqrt ((ring + 0.5) / 6.0);
				gdouble       x = scar->at[0] + r * cos (2.0 * G_PI * k / 12.0);
				gdouble       y = scar->at[1] + r * sin (2.0 * G_PI * k / 12.0);

				stretch_sample (scar, &x, &y);

				if (fabs (x) <= 0.5 * self->width && fabs (y) <= 0.5 * self->height && !(i > 0 && open_at (self, &shape, x, y, i)))
					area += G_PI * a * a / 72.0;
			}
	}
	self->open_sum = area;
	self->open_widest = widest;
	self->open_known = self->scars->len;
	if (largest != NULL)
		*largest = widest;
	return MIN (area, self->width * self->height);
}

gboolean
lrg_failure_sheet_is_gone (LrgFailureSheet *self)
{
	g_return_val_if_fail (LRG_IS_FAILURE_SHEET (self), FALSE);
	return self->gone;
}

guint
lrg_failure_sheet_get_n_scars (LrgFailureSheet *self)
{
	guint n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_FAILURE_SHEET (self), 0);
	for (i = 0; i < (self->layers != NULL ? self->layers->len : 1u); i++)
		n += layer_of (self, i)->scars->len;
	return n;
}

const LrgFailureMark *
lrg_failure_sheet_get_scar (LrgFailureSheet *self,
                            guint            index,
                            gdouble         *point,
                            gdouble         *direction)
{
	const FailureScar *scar;
	guint              i;

	g_return_val_if_fail (LRG_IS_FAILURE_SHEET (self), NULL);
	for (i = 0; self->layers != NULL && i < self->layers->len; i++)
	{
		if (index < layer_of (self, i)->scars->len)
			return lrg_failure_sheet_get_scar (layer_of (self, i), index, point, direction);
		index -= layer_of (self, i)->scars->len;
	}
	if (index >= self->scars->len)
		return NULL;
	scar = &g_array_index (self->scars, FailureScar, index);
	if (point != NULL)
		memcpy (point, scar->at, sizeof scar->at);
	if (direction != NULL)
		memcpy (direction, scar->way, sizeof scar->way);
	return &scar->mark;
}

guint
lrg_failure_sheet_get_version (LrgFailureSheet *self)
{
	g_return_val_if_fail (LRG_IS_FAILURE_SHEET (self), 0);
	return self->version;
}

/* what a mesh is made from, taken along to a thread */
FailurePlan *
_lrg_failure_sheet_plan (LrgFailureSheet *self,
                         gdouble          detail)
{
	FailurePlan *plan = g_new0 (FailurePlan, 1);
	const guint  n = self->layers != NULL ? self->layers->len : 1u;
	guint        i;

	plan->layers = g_new0 (FailurePlanLayer, n);
	plan->n_layers = n;
	for (i = 0; i < n; i++)
	{
		LrgFailureSheet *layer = layer_of (self, i);

		get_shape (layer, &plan->layers[i].shape);
		/* made of something else by now, it breaks with other edges */
		if (layer->rough != plan->layers[i].shape.rough)
			layer->epoch++;
		layer->rough = plan->layers[i].shape.rough;
	}
	plan->detail = detail > 0.0 ? detail : 1.0;
	plan->base = self->base != NULL ? lrg_mesh_data_copy (self->base) : NULL;
	plan->wall = self->hollow ? self->thick : 0.0;
	plan->epoch = self->epoch;
	for (i = 0; self->layers != NULL && i < n; i++)
		plan->epoch += 65537u * (i + 1u) * layer_of (self, i)->epoch;
	for (i = 0; i < n; i++)
	{
		LrgFailureSheet *layer = layer_of (self, i);

		plan->layers[i].offset = layer->offset;
		plan->layers[i].gone = self->gone || layer->gone;
		plan->layers[i].scars = g_array_copy (layer->scars);
	}
	return plan;
}

void
_lrg_failure_plan_free (FailurePlan *plan)
{
	guint i;

	if (plan == NULL)
		return;
	for (i = 0; i < plan->n_layers; i++)
	{
		g_array_unref (plan->layers[i].scars);
		_lrg_failure_memo_free (plan->layers[i].memo);
	}
	g_free (plan->layers);
	g_clear_pointer (&plan->base, lrg_mesh_data_free);
	_lrg_failure_skin_free (plan->skin);
	g_free (plan);
}

LrgMeshData *
_lrg_failure_plan_make_mesh (FailurePlan *plan)
{
	LrgMeshData *all;
	guint        i;
	guint        k;

	if (plan->base != NULL)
	{
		if (plan->layers[0].gone)
			return lrg_mesh_data_new ();
		if (plan->skin == NULL)
			plan->skin = _lrg_failure_skin_new (plan->base, plan->wall, plan->detail);
		for (i = _lrg_failure_skin_get_n_scars (plan->skin); i < plan->layers[0].scars->len; i++)
			_lrg_failure_skin_add (plan->skin, &g_array_index (plan->layers[0].scars, FailureScar, i), &plan->layers[0].shape);
		return _lrg_failure_skin_make_mesh (plan->skin);
	}
	if (plan->n_layers == 1)
		return plan->layers[0].gone ? lrg_mesh_data_new () : _lrg_failure_scars_make_mesh (plan->layers[0].scars, &plan->layers[0].shape, plan->detail, plan->layers[0].memo);
	all = lrg_mesh_data_new ();
	for (i = 0; i < plan->n_layers; i++)
	{
		static const gchar *const names[3] = { "skin", "inside", "crack" };
		const FailurePlanLayer   *layer = &plan->layers[i];
		g_autoptr(LrgMeshData)    one = NULL;
		gfloat                    matrix[16];

		/* three slots for each, there or not */
		for (k = 0; k < 3; k++)
		{
			g_autofree gchar *name = i == 0 ? g_strdup (names[k]) : g_strdup_printf ("%s-%u", names[k], i + 1u);

			lrg_mesh_data_set_material_slot_name (all, 3u * i + k, name);
		}
		if (layer->gone)
			continue;
		one = _lrg_failure_scars_make_mesh (layer->scars, &layer->shape, plan->detail, layer->memo);
		for (k = 0; k < 3; k++)
			lrg_mesh_data_set_material_slot_name (one, k, lrg_mesh_data_get_material_slot_name (all, 3u * i + k));
		lrg_math3d_identity (matrix);
		matrix[14] = (gfloat) layer->offset;
		lrg_mesh_data_append (all, one, matrix);
	}
	return all;
}

LrgMeshData *
lrg_failure_sheet_make_mesh (LrgFailureSheet *self,
                             gdouble          detail)
{
	FailurePlan *plan;
	LrgMeshData *mesh;

	g_return_val_if_fail (LRG_IS_FAILURE_SHEET (self), NULL);
	plan = _lrg_failure_sheet_plan (self, detail);
	mesh = _lrg_failure_plan_make_mesh (plan);
	_lrg_failure_plan_free (plan);
	return mesh;
}

static gboolean
is_wide (const FailureScar *scar,
         gdouble            radius)
{
	return scar->mark.through && scar->mark.open_radius >= radius;
}

/* the layer whose holes bodies have to fit through: that with the fewest wide ones */
static LrgFailureSheet *
narrowest (LrgFailureSheet *self,
           gdouble          radius,
           guint           *out_n)
{
	LrgFailureSheet *least = self;
	guint            fewest = G_MAXUINT;
	guint            i;
	guint            k;

	for (i = 0; i < (self->layers != NULL ? self->layers->len : 1u); i++)
	{
		LrgFailureSheet *layer = layer_of (self, i);
		guint            n = 0;

		if (layer->gone)
			continue;
		for (k = 0; k < layer->scars->len; k++)
			n += is_wide (&g_array_index (layer->scars, FailureScar, k), radius) ? 1u : 0u;
		if (n < fewest)
		{
			fewest = n;
			least = layer;
		}
	}
	*out_n = fewest != G_MAXUINT ? fewest : 0u;
	return least;
}

guint
_lrg_failure_sheet_count_holes (LrgFailureSheet *self,
                                gdouble          radius)
{
	guint n;

	(void) narrowest (self, radius, &n);
	return n;
}

LrgMeshData *
_lrg_failure_sheet_make_body (LrgFailureSheet *self,
                              gdouble          radius)
{
	guint             n;
	LrgFailureSheet  *layer = narrowest (self, radius, &n);
	FailurePlan      *plan = _lrg_failure_sheet_plan (layer, 0.2);
	g_autoptr(GArray) wide = g_array_new (FALSE, FALSE, sizeof (FailureScar));
	LrgMeshData      *mesh;
	guint             i;

	for (i = 0; i < layer->scars->len; i++)
		if (is_wide (&g_array_index (layer->scars, FailureScar, i), radius))
			g_array_append_val (wide, g_array_index (layer->scars, FailureScar, i));
	g_array_unref (plan->layers[0].scars);
	plan->layers[0].scars = g_steal_pointer (&wide);
	/* as thick as all of them */
	plan->layers[0].shape.thick = self->thick;
	mesh = _lrg_failure_plan_make_mesh (plan);
	_lrg_failure_plan_free (plan);
	return mesh;
}

/* ==========================================================================
 * What comes
 * ========================================================================== */

/* how much of a scar one sees */
static gdouble
weight_of (const FailureScar *scar)
{
	const LrgFailureMark *mark = &scar->mark;

	return (mark->through ? 1e3 : 1.0) * (MAX (mark->open_radius, MAX (mark->crater_radius, mark->scab_radius)) + mark->dent_depth + 1e-3 * mark->crack_length);
}

static gint
compare_weights (gconstpointer a,
                 gconstpointer b)
{
	const gdouble l = *(const gdouble *) a;
	const gdouble r = *(const gdouble *) b;

	return l < r ? -1 : l > r;
}

/* Adds @scar, which is worked out, as the last one: a host tells its guests of that.  A
 * sheet that is full loses old ones for it. */
static void
append_scar (LrgFailureSheet   *self,
             const FailureScar *scar)
{
	guint i;

	if (self->scars->len >= LRG_FAILURE_SHEET_MAX_SCARS)
	{
		/* An eighth of them at once, those one sees least of the older half: what was
		 * worked out for a mesh begins anew each time some go. */
		const guint       n = self->scars->len / 8u;
		g_autoptr(GArray) weights = g_array_new (FALSE, FALSE, sizeof (gdouble));
		gdouble           limit;
		guint             gone = 0;
		guint             kept = 0;

		for (i = 0; i < self->scars->len / 2u; i++)
		{
			const gdouble w = weight_of (&g_array_index (self->scars, FailureScar, i));

			g_array_append_val (weights, w);
		}
		g_array_sort (weights, compare_weights);
		limit = g_array_index (weights, gdouble, MIN (n, weights->len - 1u));
		for (i = 0; i < self->scars->len; i++)
		{
			const FailureScar old = g_array_index (self->scars, FailureScar, i);

			if (i < self->scars->len / 2u && gone < n && weight_of (&old) <= limit)
			{
				gone++;
				continue;
			}
			g_array_index (self->scars, FailureScar, kept) = old;
			kept++;
		}
		g_array_set_size (self->scars, kept);
		self->epoch++;
	}
	g_array_append_vals (self->scars, scar, 1);
}

static void
keep_scar (LrgFailureSheet *self,
           FailureScar     *scar)
{
	FailureShape shape;

	get_shape (self, &shape);
	_lrg_failure_scar_prepare (scar, &shape);
	scar->number = self->next++;
	append_scar (self, scar);
}

/* What is in the way of something @wide across: the mean over its face, or what is in
 * the middle where that is more.  A ball does not go through a bullet hole. */
static gdouble
thickness_under (LrgFailureSheet *self,
                 const gdouble   *point,
                 gdouble          wide)
{
	const gdouble middle = lrg_failure_sheet_get_thickness_at (self, point[0], point[1]);
	const gdouble r = 0.35 * CLAMP (wide, 0.0, MIN (self->width, self->height));
	gdouble       sum = middle;
	guint         i;

	if (self->scars->len == 0)
		return middle;
	for (i = 0; i < 8; i++)
		sum += lrg_failure_sheet_get_thickness_at (self, point[0] + r * cos (0.25 * G_PI * i), point[1] + r * sin (0.25 * G_PI * i));
	return MAX (sum / 9.0, middle);
}

/* as if nothing were there */
static void
pass_by (const LrgLoad  *load,
         LrgFailureMark *mark)
{
	memset (mark, 0, sizeof *mark);
	mark->through = load->kind == LRG_LOAD_PROJECTILE || load->kind == LRG_LOAD_BLOW;
	mark->mass_out = load->mass;
	mark->speed_out = load->speed;
	mark->diameter_out = load->diameter;
	mark->length_out = load->length;
	mark->energy_in = mark->energy_out = lrg_load_get_energy (load);
}

/* what goes on after @mark; FALSE when nothing does */
static gboolean
go_on (const LrgFailureMark *mark,
       const LrgLoad        *first,
       LrgLoad              *load)
{
	if (!mark->through || !(mark->mass_out > 0.0) || !(mark->speed_out > 0.0) || mark->turn > 0.5 * G_PI)
		return FALSE;
	lrg_load_follow (load, mark);
	/* what is a flat disc now has a flat front */
	if (mark->diameter_out > 1.3 * first->diameter)
		load->nose = LRG_LOAD_NOSE_FLAT;
	return TRUE;
}

/* what all of it did, one after the other */
static void
sum_up (LrgFailureMark       *all,
        const LrgFailureMark *one,
        gboolean              first)
{
	LrgFailureMark sum = *one;

	if (first)
	{
		*all = *one;
		return;
	}
	sum.energy_in = all->energy_in;
	sum.energy_layer += all->energy_layer;
	sum.energy_projectile += all->energy_projectile;
	sum.energy_pieces += all->energy_pieces;
	sum.front_mass += all->front_mass;
	sum.back_mass += all->back_mass;
	sum.depth += all->depth;
	sum.cost += all->cost;
	sum.push += all->push;
	*all = sum;
}

void
_lrg_failure_sheet_set_slide (LrgFailureSheet *self,
                              const gdouble   *line,
                              gdouble          deep)
{
	guint i;

	self->slides = line != NULL;
	self->slides_deep = deep;
	for (i = 0; line != NULL && i < 3; i++)
		self->slide[i] = line[i];
	for (i = 0; self->layers != NULL && i < self->layers->len; i++)
		_lrg_failure_sheet_set_slide (layer_of (self, i), line, deep);
}

/* What came was turned, or slid: gives @scar its line.  @way, @axis and @slide are in the
 * frame of the scar, whose face is z. */
static void
lengthen (FailureScar   *scar,
          const LrgLoad *load,
          const gdouble *way,
          const gdouble *axis,
          const gdouble *slide,
          gdouble        deep)
{
	const gdouble length = load->length > 0.0 ? load->length : load->mass / (1e4 * 0.25 * G_PI * MAX (load->diameter * load->diameter, 1e-12));
	const gdouble a = MAX (scar->mark.open_radius, scar->mark.radius);

	scar->thin = scar->nose = 1.0;
	if (slide != NULL)
	{
		scar->line[0] = 0.5 * slide[0];
		scar->line[1] = 0.5 * slide[1];
		scar->at[0] += scar->line[0];
		scar->at[1] += scar->line[1];
		scar->mark.petals = 0;
		/* the bullet is gone: none lies there flattened */
		scar->mark.limit = 0.0;
		if (deep > 0.0 && !scar->mark.through)
		{
			/* it ploughed a groove, and no bore: as wide as it was under, as deep as it was */
			const gdouble half = MIN (deep, 0.5 * load->diameter);

			scar->mark.stuck = FALSE;
			scar->mark.radius = scar->mark.depth = 0.0;
			scar->mark.crater_depth = deep;
			scar->mark.crater_radius = sqrt (MAX (load->diameter * half - half * half, 0.0));
		}
		return;
	}
	if (load->kind != LRG_LOAD_PROJECTILE || !(load->yaw > 0.05) || !(length > 1.1 * load->diameter) || !(a > 0.0))
		return;
	{
		/* its two ends, along its way onto the face */
		const gdouble down = fabs (way[2]) > 0.05 ? axis[2] / way[2] : 0.0;
		const gdouble half = 0.5 * (length - load->diameter);
		const gdouble x = half * (axis[0] - down * way[0]);
		const gdouble y = half * (axis[1] - down * way[1]);
		const gdouble l = hypot (x, y);

		if (!(l > 0.05 * load->diameter) || !(l < 100.0 * length))
			return;
		scar->line[0] = x;
		scar->line[1] = y;
		/* as large as the round one: pi a^2 = pi r^2 + 4 r l */
		scar->thin = CLAMP ((sqrt (16.0 * l * l + 4.0 * G_PI * G_PI * a * a) - 4.0 * l) / (2.0 * G_PI * a), 0.05, 1.0);
		scar->nose = load->nose == LRG_LOAD_NOSE_POINTED ? 0.4 : load->nose == LRG_LOAD_NOSE_ROUND ? 0.8 : 1.0;
		scar->mark.petals = 0;
	}
}

static gboolean strike_layers (LrgFailureSheet *self, const LrgLoad *load, const gdouble *point, const gdouble *direction, LrgFailureMark *mark);
/* Armour of ceramic is rubble for some way round a hit, though it stays where it is: how
 * much of it still counts at @point. */
static gdouble
ceramic_left (LrgFailureSheet *self,
              const gdouble   *point)
{
	const gdouble within = _lrg_failure_settings_k (self->settings, FAILURE_K_CERAMIC_SPACING);
	guint         i;

	if (self->scars->len == 0 || !(self->ask (self->substance, "compressive-strength", self->temperature, self->wetness, NAN) > 1.5e9)
	    || !(self->ask (self->substance, "toughness", self->temperature, self->wetness, NAN) < 2e7))
		return 1.0;
	for (i = 0; i < self->scars->len; i++)
	{
		const FailureScar *scar = &g_array_index (self->scars, FailureScar, i);

		if ((scar->mark.through || scar->mark.cracks > 0) && hypot (scar->at[0] - point[0], scar->at[1] - point[1]) < within)
			return 1.0 / 3.0;
	}
	return 1.0;
}

static gboolean strike_mesh   (LrgFailureSheet *self, const LrgLoad *load, const gdouble *point, const gdouble *direction, LrgFailureMark *mark);

gboolean
lrg_failure_sheet_strike (LrgFailureSheet *self,
                          const LrgLoad   *load,
                          const gdouble   *point,
                          const gdouble   *direction,
                          LrgFailureMark  *mark)
{
	g_autoptr(LrgFailurePanel) panel = NULL;
	g_autoptr(GArray)          marks = NULL;
	FailureScar                scar;
	LrgLoad                    now;
	gdouble                    length;
	gdouble                    here;
	gboolean                   spot;
	guint                      layer;

	g_return_val_if_fail (LRG_IS_FAILURE_SHEET (self) && load != NULL && point != NULL && direction != NULL, FALSE);
	if (self->detached)
	{
		if (mark != NULL)
			pass_by (load, mark);
		return FALSE;
	}
	if (self->layers != NULL || self->base != NULL)
	{
		/* whoever hears of a hit may take the thing away, and there is more to do */
		g_autoptr(LrgFailureSheet) keep = g_object_ref (self);
		LrgFailureMark             own;

		pass_by (load, &own);
		if (mark != NULL)
			*mark = own;
		if (self->gone || !(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2] > 1e-24) || !isfinite (direction[0])
		    || !isfinite (direction[1]) || !isfinite (direction[2]) || !isfinite (point[0]) || !isfinite (point[1]))
			return FALSE;
		return (self->layers != NULL ? strike_layers : strike_mesh) (self, load, point, direction, mark != NULL ? mark : &own);
	}
	now = *load;
	spot = load->kind == LRG_LOAD_PROJECTILE || load->kind == LRG_LOAD_BLOW;
	length = sqrt (direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	memset (&scar, 0, sizeof scar);
	if (mark != NULL)
		pass_by (load, mark);
	if (self->gone || !(length > 1e-12) || !isfinite (length) || !isfinite (point[0]) || !isfinite (point[1])
	    || fabs (point[0]) > 0.5 * self->width || fabs (point[1]) > 0.5 * self->height)
		return FALSE;
	scar.at[0] = point[0];
	scar.at[1] = point[1];
	scar.way[0] = direction[0] / length;
	scar.way[1] = direction[1] / length;
	scar.way[2] = direction[2] / length;
	scar.side = scar.way[2] < 0.0 ? 1.0 : -1.0;
	scar.seed = load->seed;
	now.angle = acos (CLAMP (fabs (scar.way[2]), 0.0, 1.0));
	/* a pressure and heat find what is there in the mean, a hit what is at its place */
	here = spot ? thickness_under (self, point, load->diameter) : self->thick - self->loss;
	if (!(here > 1e-6 * self->thick))
		return FALSE;
	if (load->kind == LRG_LOAD_PROJECTILE)
		here *= ceramic_left (self, point);

	panel = lrg_failure_panel_new (self->width, self->height, self->held);
	lrg_failure_panel_set_backed (panel, self->backed);
	lrg_failure_panel_set_settings (panel, self->settings);
	layer = lrg_failure_panel_add_layer (panel, self->ask, self->substance, here, 0.0);
	lrg_failure_panel_set_state (panel, layer, here, self->temperature, self->wetness);
	marks = lrg_failure_panel_strike (panel, &now);
	scar.mark = g_array_index (marks, LrgFailureMark, 0);
	if (mark != NULL)
		*mark = scar.mark;
	if (spot && (self->slides || load->yaw > 0.0))
	{
		lengthen (&scar, load, scar.way, load->axis, self->slides ? self->slide : NULL, self->slides_deep);
		scar.at[0] = CLAMP (scar.at[0], -0.5 * self->width, 0.5 * self->width);
		scar.at[1] = CLAMP (scar.at[1], -0.5 * self->height, 0.5 * self->height);
	}
	if (spot)
	{
		/* it began at the bottom of what was gone already */
		FailureShape shape;
		gdouble      front;
		gdouble      back;

		get_shape (self, &shape);
		_lrg_failure_scars_missing (self->scars, &shape, point[0], point[1], &front, &back);
		if (scar.mark.crater_depth > 0.0)
			scar.mark.crater_depth += MAX (scar.side > 0.0 ? front : back, 0.0);
		if (scar.mark.scab_depth > 0.0)
			scar.mark.scab_depth += MAX (scar.side > 0.0 ? back : front, 0.0);
	}
	if (scar.mark.way == LRG_FAILURE_WAY_NOTHING && !scar.mark.stuck && !scar.mark.through)
		return FALSE;
	/* it is known what will happen, and it happens when the host says so */
	if (self->guest)
		return TRUE;
	if (self->settings == NULL || lrg_failure_settings_is_on (self->settings, LRG_FAILURE_PART_SCARS))
	{
		if (scar.mark.through && (scar.mark.way == LRG_FAILURE_WAY_SHATTER || !spot))
			self->gone = TRUE;
		self->lost_mass += scar.mark.front_mass + scar.mark.back_mass;
		keep_scar (self, &scar);
		self->version++;
	}
	{
		gdouble at[3] = { scar.at[0], scar.at[1], scar.side * 0.5 * self->thick };

		g_signal_emit (self, signals[SIGNAL_STRUCK], 0, &scar.mark, at, scar.way);
	}
	return TRUE;
}

/* ---- several layers ---- */

/* What a layer that is spread over all of it bears of a pressure, by the others: brick
 * takes nearly all of what comes at brick and plaster. */
static gdouble
bearing_share (LrgFailureSheet *self,
               guint            index)
{
	gdouble all = 0.0;
	gdouble own = 0.0;
	guint   i;

	for (i = 0; i < self->layers->len; i++)
	{
		LrgFailureSheet *layer = layer_of (self, i);
		const gdouble    tensile = layer->ask (layer->substance, "tensile-strength", layer->temperature, layer->wetness, 0.0);
		const gdouble    here = layer->gone ? 0.0 : failure_sane (tensile, 1.0, 1e13) * layer->thick * layer->thick;

		all += here;
		if (i == index)
			own = here;
	}
	return all > 0.0 ? own / all : 0.0;
}

static gboolean
strike_layers (LrgFailureSheet *self,
               const LrgLoad   *load,
               const gdouble   *point,
               const gdouble   *direction,
               LrgFailureMark  *mark)
{
	const gboolean spot = load->kind == LRG_LOAD_PROJECTILE || load->kind == LRG_LOAD_BLOW;
	const gboolean front = direction[2] < 0.0;
	const guint    n = self->layers->len;
	const gdouble  length = sqrt (direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	const gdouble  way[3] = { direction[0] / length, direction[1] / length, direction[2] / length };
	gdouble        at[2] = { point[0], point[1] };
	gdouble        last = front ? 0.5 * self->thick : -0.5 * self->thick;
	gdouble        shares[32];
	LrgLoad        now = *load;
	gboolean       any = FALSE;
	guint          n_through = 0;
	guint          n_gone = 0;
	guint          i;

	/* before any of them gives way */
	for (i = 0; i < n; i++)
		shares[i] = spot ? 1.0 : bearing_share (self, i);
	for (i = 0; i < n; i++)
	{
		const guint      index = front ? i : n - 1u - i;
		LrgFailureSheet *layer = layer_of (self, index);
		const gboolean   is_last = i + 1u == n;
		const gdouble    face = layer->offset + (front ? 0.5 : -0.5) * layer->thick;
		LrgFailureMark   one;
		LrgLoad          own = now;
		gdouble          there[3];

		if (layer->gone)
		{
			n_through++;
			continue;
		}
		if (spot && fabs (way[2]) > 1e-6)
		{
			at[0] += way[0] * (face - last) / way[2];
			at[1] += way[1] * (face - last) / way[2];
		}
		last = face;
		there[0] = at[0];
		there[1] = at[1];
		there[2] = 0.0;
		/* what lies right behind it holds it; a wall of its own behind a gap does not */
		if (is_last || !spot)
			layer->backed = is_last && self->backed;
		else
		{
			LrgFailureSheet *next = layer_of (self, front ? index + 1u : index - 1u);

			layer->backed = !next->gone && !((front ? layer : next)->gap > 0.0);
		}
		if (!spot)
		{
			/* together they bear it: none leans on the other */
			own.pressure *= shares[index];
			own.force *= shares[index];
			if (load->kind == LRG_LOAD_HEAT && i > 0)
				break;
		}
		own.seed = load->seed ^ ((guint64) index * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15));
		self->struck = index;
		if (!lrg_failure_sheet_strike (layer, &own, there, way, &one))
		{
			/* there was a hole already */
			if (one.through)
			{
				n_through++;
				continue;
			}
			/* or it left no trace */
			sum_up (mark, &one, !any);
			if (spot)
				break;
			continue;
		}
		sum_up (mark, &one, !any);
		any = TRUE;
		/* somebody heard of it and took the thing away */
		if (self->detached)
			break;
		if (!spot)
			continue;
		if (!go_on (&one, load, &now))
			break;
		n_through++;
	}
	mark->through = spot ? n_through == n : any && mark->through;
	self->lost_mass = 0.0;
	for (i = 0; i < n; i++)
	{
		self->lost_mass += layer_of (self, i)->lost_mass;
		n_gone += layer_of (self, i)->gone ? 1u : 0u;
	}
	self->gone = n_gone == n;
	self->version += any ? 1u : 0u;
	return any;
}

static void
on_layer_struck (LrgFailureSheet      *layer,
                 const LrgFailureMark *mark,
                 gdouble              *point,
                 gdouble              *way,
                 LrgFailureSheet      *self)
{
	gdouble at[3] = { point[0], point[1], point[2] + layer->offset };

	g_signal_emit (self, signals[SIGNAL_STRUCK], 0, mark, at, way);
}

/* ---- on a mesh ---- */

/* The frame of a hit on a mesh: along its grain, across, and out of it. */
static void
make_axes (LrgFailureSheet *self,
           const gdouble   *normal,
           gdouble         *axes)
{
	/* the grain runs along the longest side, turned by what was said */
	const gdouble size[3] = { (gdouble) self->high[0] - self->low[0], (gdouble) self->high[1] - self->low[1], (gdouble) self->high[2] - self->low[2] };
	guint         axis = size[0] >= size[1] ? (size[0] >= size[2] ? 0u : 2u) : size[1] >= size[2] ? 1u : 2u;
	gdouble       along[3] = { 1.0, 0.0, 0.0 };
	gdouble       across[3];
	gdouble       length = 1.0;
	guint         i;
	guint         k;

	for (i = 0; i < 3; i++, axis = (axis + 1u) % 3u)
	{
		length = 0.0;
		for (k = 0; k < 3; k++)
		{
			along[k] = (k == axis ? 1.0 : 0.0) - normal[axis] * normal[k];
			length += along[k] * along[k];
		}
		if (length > 0.05)
			break;
	}
	length = sqrt (MAX (length, 1e-12));
	for (k = 0; k < 3; k++)
		along[k] /= length;
	across[0] = normal[1] * along[2] - normal[2] * along[1];
	across[1] = normal[2] * along[0] - normal[0] * along[2];
	across[2] = normal[0] * along[1] - normal[1] * along[0];
	for (k = 0; k < 3; k++)
	{
		axes[k] = cos (self->grain) * along[k] + sin (self->grain) * across[k];
		axes[3u + k] = cos (self->grain) * across[k] - sin (self->grain) * along[k];
		axes[6u + k] = normal[k];
	}
}

/* what earlier scars left of @thick at @at; 0 where they are open */
static gdouble
left_of (LrgFailureSheet *self,
         const gdouble   *at,
         gdouble          thick)
{
	FailureShape shape;
	gdouble      gone = 0.0;
	guint        i;

	get_shape (self, &shape);
	shape.grain = 0.0;
	for (i = 0; i < self->scars->len; i++)
	{
		const FailureScar *scar = &g_array_index (self->scars, FailureScar, i);
		FailureScar        own;
		gdouble            q[3];
		gdouble            hit;
		gdouble            far;
		guint              k;

		for (k = 0; k < 3; k++)
			q[k] = (at[0] - scar->origin[0]) * scar->axes[3u * k] + (at[1] - scar->origin[1]) * scar->axes[3u * k + 1u]
			       + (at[2] - scar->origin[2]) * scar->axes[3u * k + 2u];
		if (fabs (q[0]) > scar->reach || fabs (q[1]) > scar->reach || q[2] > scar->reach || q[2] < -scar->deep - scar->reach)
			continue;
		own = *scar;
		shape.thick = MAX (own.deep, 1e-6);
		own.at[0] = own.at[1] = 0.0;
		if (_lrg_failure_scar_open (&own, &shape, q[0], q[1]) < 0.0)
			return 0.0;
		_lrg_failure_scar_missing (&own, &shape, q[0], q[1], &hit, &far);
		gone = MAX (gone, MAX (hit, 0.0) + MAX (far, 0.0));
	}
	return thick - gone;
}

/* One wall of it with all its layers, of which one scar shows. */
static gboolean
strike_wall (LrgFailureSheet *self,
             const LrgLoad   *load,
             FailureScar     *scar,
             gdouble          thick,
             LrgFailureMark  *mark)
{
	g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (self->width, self->height, self->held);
	g_autoptr(GArray)          marks = NULL;
	const guint                n = self->shell != NULL ? self->shell->len : 0u;
	gdouble                    behind = 0.0;
	guint                      i;

	/* one of a solid thing fills the rest: the first when nothing is said of it, else
	 * the one that is endless */
	for (i = 0; i < n; i++)
		if (g_array_index (self->shell, LrgFailureLayer, i).thickness < 1e3)
			behind += g_array_index (self->shell, LrgFailureLayer, i).thickness;
	behind += self->first;
	lrg_failure_panel_set_backed (panel, self->backed);
	lrg_failure_panel_set_settings (panel, self->settings);
	/* a hollow thing has them behind its shell; in a solid one they are a part of it */
	for (i = 0; i <= n; i++)
	{
		const guint            index = scar->inside_out ? n - i : i;
		const LrgFailureLayer *own = index > 0 ? &g_array_index (self->shell, LrgFailureLayer, index - 1u) : NULL;
		const LrgFailureLayer *between = scar->inside_out ? own : index < n ? &g_array_index (self->shell, LrgFailureLayer, index) : NULL;
		const gdouble          rest = self->hollow || n == 0 ? thick : MAX (thick - behind, 0.05 * thick);
		const gdouble          said = own != NULL ? own->thickness : self->first;
		const gdouble          here = said > 0.0 && said < 1e3 && n > 0 ? MIN (said, thick) : rest;
		const guint            layer = lrg_failure_panel_add_layer (panel, own != NULL ? own->ask : self->ask, own != NULL ? own->substance : self->substance,
		                                                            here, between != NULL && i < n ? between->gap : 0.0);

		lrg_failure_panel_set_state (panel, layer, here, self->temperature, self->wetness);
	}
	marks = lrg_failure_panel_strike (panel, load);
	for (i = 0; i < marks->len; i++)
		sum_up (mark, &g_array_index (marks, LrgFailureMark, i), i == 0);
	mark->through = marks->len == n + 1u && mark->through;
	scar->mark = g_array_index (marks, LrgFailureMark, 0);
	if (n > 0)
	{
		const LrgFailureMark *last = &g_array_index (marks, LrgFailureMark, marks->len - 1u);
		const gboolean        all = marks->len == n + 1u;

		/* the face is that of the first layer, the back that of the last */
		scar->mark.through = mark->through;
		scar->mark.stuck = mark->stuck;
		scar->mark.depth = MIN (mark->depth, thick);
		scar->mark.open_radius = mark->through ? MIN (scar->mark.open_radius, last->open_radius) : 0.0;
		scar->mark.scab_radius = all ? last->scab_radius : 0.0;
		scar->mark.scab_depth = all ? MIN (last->scab_depth, 0.5 * thick) : 0.0;
		scar->mark.split_length = all ? last->split_length : 0.0;
		scar->mark.split_width = all ? last->split_width : 0.0;
		scar->mark.front_mass = mark->front_mass;
		scar->mark.back_mass = mark->back_mass;
	}
	return scar->mark.way != LRG_FAILURE_WAY_NOTHING || scar->mark.stuck || scar->mark.through;
}

static gboolean
strike_mesh (LrgFailureSheet *self,
             const LrgLoad   *load,
             const gdouble   *point,
             const gdouble   *direction,
             LrgFailureMark  *mark)
{
	const gboolean    spot = load->kind == LRG_LOAD_PROJECTILE || load->kind == LRG_LOAD_BLOW;
	const gboolean    keeps = self->settings == NULL || lrg_failure_settings_is_on (self->settings, LRG_FAILURE_PART_SCARS);
	const gdouble     length = sqrt (direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	const gdouble     way[3] = { direction[0] / length, direction[1] / length, direction[2] / length };
	const gdouble     large = sqrt (pow ((gdouble) self->high[0] - self->low[0], 2.0) + pow ((gdouble) self->high[1] - self->low[1], 2.0)
	                                + pow ((gdouble) self->high[2] - self->low[2], 2.0));
	g_autoptr(GArray) crossings = NULL;
	LrgLoad           now = *load;
	gdouble           from[3];
	gdouble           begin = spot ? -1e-3 - 0.02 * large : -G_MAXDOUBLE;
	gboolean          any = FALSE;
	gboolean          met = FALSE;
	guint             i;
	guint             k;

	self->way_out = 0.0;
	if (!isfinite (point[2]))
		return FALSE;
	/* a pressure comes from all over: the middle of what faces it tells */
	for (k = 0; k < 3; k++)
		from[k] = spot ? point[k] : 0.5 * ((gdouble) self->low[k] + self->high[k]) - way[k] * large;
	crossings = _lrg_failure_mesh_cross (self->base, from, way);
	for (i = 0; i < crossings->len && self->scars->len < 100000u; i++)
	{
		const FailureCrossing *c = &g_array_index (crossings, FailureCrossing, i);
		FailureScar            scar;
		LrgFailureMark         one;
		FailureShape           shape;
		gdouble                into;
		gdouble                thick;
		gdouble                path;
		gdouble                here;
		gdouble                at[3];

		/* its collider need not be where one sees it: a little before counts too */
		if (c->way < begin || (!c->enters && !self->hollow))
			continue;
		memset (&scar, 0, sizeof scar);
		scar.inside_out = !c->enters;
		into = MAX (fabs (way[0] * c->normal[0] + way[1] * c->normal[1] + way[2] * c->normal[2]), 0.05);
		if (self->hollow)
		{
			thick = self->thick;
			path = thick / into;
		}
		else
		{
			/* to where it comes out again */
			for (k = i + 1u; k < crossings->len && g_array_index (crossings, FailureCrossing, k).enters; k++)
				;
			if (k >= crossings->len)
				break;
			path = g_array_index (crossings, FailureCrossing, k).way - c->way;
			thick = path * into;
		}
		if (!(thick > 1e-6))
			continue;
		for (k = 0; k < 3; k++)
			at[k] = scar.origin[k] = from[k] + way[k] * c->way;
		{
			gdouble normal[3] = { c->normal[0], c->normal[1], c->normal[2] };

			/* its frame looks at who shoots, and lies on the inner face */
			for (k = 0; k < 3 && scar.inside_out; k++)
			{
				normal[k] = -normal[k];
				scar.origin[k] += normal[k] * thick;
			}
			make_axes (self, normal, scar.axes);
		}
		for (k = 0; k < 3; k++)
			scar.way[k] = way[0] * scar.axes[3u * k] + way[1] * scar.axes[3u * k + 1u] + way[2] * scar.axes[3u * k + 2u];
		scar.side = 1.0;
		scar.deep = thick;
		scar.seed = load->seed + i;
		now.angle = acos (CLAMP (into, 0.0, 1.0));
		now.seed = scar.seed;
		here = left_of (self, scar.origin, thick) - (met ? 0.0 : self->loss);
		if (!(here > 1e-4 * thick))
		{
			/* there is a hole already */
			self->way_out = c->way + path;
			continue;
		}
		if (!strike_wall (self, &now, &scar, here, &one))
		{
			sum_up (mark, &one, !met);
			met = TRUE;
			break;
		}
		sum_up (mark, &one, !met);
		met = any = TRUE;
		/* it began at the bottom of what was gone */
		if (scar.mark.crater_depth > 0.0)
			scar.mark.crater_depth = MIN (scar.mark.crater_depth + thick - here, thick);
		self->way_out = c->way + path;
		if (self->guest)
		{
			if (!spot || !go_on (&one, load, &now))
				break;
			continue;
		}
		if (spot && (self->slides || now.yaw > 0.0))
		{
			gdouble turned[3];
			gdouble slid[3];

			for (k = 0; k < 3; k++)
			{
				turned[k] = now.axis[0] * scar.axes[3u * k] + now.axis[1] * scar.axes[3u * k + 1u] + now.axis[2] * scar.axes[3u * k + 2u];
				slid[k] = self->slide[0] * scar.axes[3u * k] + self->slide[1] * scar.axes[3u * k + 1u] + self->slide[2] * scar.axes[3u * k + 2u];
			}
			/* a shape is not flat: a groove of three calibres is nearly on it, a long one
			 * would leave it at both ends */
			{
				const gdouble length = hypot (slid[0], slid[1]);
				const gdouble most = 3.0 * now.diameter;

				for (k = 0; k < 2 && length > most; k++)
					slid[k] *= most / length;
			}
			lengthen (&scar, &now, scar.way, turned, self->slides ? slid : NULL, self->slides_deep);
			/* on a mesh a scar is where its origin is */
			scar.at[0] = scar.at[1] = 0.0;
		}
		if (keeps)
		{
			get_shape (self, &shape);
			shape.thick = thick;
			shape.grain = 0.0;
			if (scar.mark.through && (scar.mark.way == LRG_FAILURE_WAY_SHATTER || !spot))
				self->gone = TRUE;
			self->lost_mass += scar.mark.front_mass + scar.mark.back_mass;
			_lrg_failure_scar_prepare (&scar, &shape);
			append_scar (self, &scar);
			self->version++;
		}
		memcpy (self->struck_axes, scar.axes, sizeof self->struck_axes);
		self->struck_deep = thick;
		g_signal_emit (self, signals[SIGNAL_STRUCK], 0, &scar.mark, at, way);
		if (self->detached || self->gone || !spot || !go_on (&one, load, &now))
			break;
	}
	if (!met)
		pass_by (load, mark);
	return any;
}

/* the frame of the hit that is being told of, on a mesh */
void
_lrg_failure_sheet_get_struck_frame (LrgFailureSheet *self,
                                     gdouble         *axes,
                                     gdouble         *deep)
{
	memcpy (axes, self->struck_axes, sizeof self->struck_axes);
	*deep = self->struck_deep;
}

/* ==========================================================================
 * LrgDestructible: what the destruction world hands on
 * ========================================================================== */

static const gchar *
sheet_get_id (LrgDestructible *d)
{
	return LRG_FAILURE_SHEET (d)->id;
}

static LrgDestructionDimension
sheet_get_dimension (LrgDestructible *d)
{
	return LRG_DESTRUCTION_DIMENSION_3D;
}

static void
sheet_get_bounds (LrgDestructible *d,
                  gdouble         *min,
                  gdouble         *max)
{
	LrgFailureSheet *self = LRG_FAILURE_SHEET (d);
	const gfloat    *m = self->matrix;
	guint            k;

	for (k = 0; self->base != NULL && k < 3; k++)
	{
		const gdouble size[3] = { (gdouble) self->high[0] - self->low[0], (gdouble) self->high[1] - self->low[1], (gdouble) self->high[2] - self->low[2] };
		const gdouble half = 0.5 * (fabs (m[k]) * size[0] + fabs (m[4 + k]) * size[1] + fabs (m[8 + k]) * size[2]);
		const gdouble at = m[12 + k] + m[k] * (self->low[0] + 0.5 * size[0]) + m[4 + k] * (self->low[1] + 0.5 * size[1]) + m[8 + k] * (self->low[2] + 0.5 * size[2]);

		min[k] = at - half;
		max[k] = at + half;
	}
	for (k = 0; self->base == NULL && k < 3; k++)
	{
		const gdouble half = 0.5 * (fabs (m[k]) * self->width + fabs (m[4 + k]) * self->height + fabs (m[8 + k]) * self->thick);

		min[k] = m[12 + k] - half;
		max[k] = m[12 + k] + half;
	}
}

static LrgDestructionMaterial *
sheet_get_material (LrgDestructible *d)
{
	return LRG_FAILURE_SHEET (d)->material;
}

static LrgDestructibleState
sheet_get_state (LrgDestructible *d)
{
	LrgFailureSheet *self = LRG_FAILURE_SHEET (d);

	return self->gone ? LRG_DESTRUCTIBLE_STATE_DESTROYED : lrg_failure_sheet_get_n_scars (self) > 0 ? LRG_DESTRUCTIBLE_STATE_DAMAGED : LRG_DESTRUCTIBLE_STATE_INTACT;
}

static void
to_local (LrgFailureSheet *self,
          const gdouble   *world,
          gboolean         is_point,
          gdouble         *out)
{
	const gfloat *m = self->matrix;
	gdouble       v[3];
	guint         k;

	for (k = 0; k < 3; k++)
		v[k] = world[k] - (is_point ? m[12 + k] : 0.0);
	/* it has no scale: its inverse is its transpose */
	for (k = 0; k < 3; k++)
		out[k] = m[4 * k] * v[0] + m[4 * k + 1] * v[1] + m[4 * k + 2] * v[2];
}

static gboolean
sheet_apply_damage (LrgDestructible       *d,
                    const LrgDamageEvent  *event,
                    LrgDamageResult       *result,
                    GError               **error)
{
	LrgFailureSheet           *self = LRG_FAILURE_SHEET (d);
	/* who hears of it may take it out of the world that asks */
	g_autoptr(LrgFailureSheet) keep = g_object_ref (self);
	const gdouble              area = self->width * self->height;
	gdouble                    at[3];
	gdouble                    way[3];
	LrgLoad                    load;
	LrgFailureMark             mark;

	if (self->gone)
		return TRUE;
	to_local (self, event->position, TRUE, at);
	to_local (self, event->direction, FALSE, way);
	switch (event->kind)
	{
	case LRG_DAMAGE_KIND_PROJECTILE:
	case LRG_DAMAGE_KIND_IMPACT:
	{
		/* mass and speed of what has this energy and this momentum */
		if (!(event->energy > 0.0))
			return TRUE;
		lrg_load_init (&load, event->kind == LRG_DAMAGE_KIND_PROJECTILE ? LRG_LOAD_PROJECTILE : LRG_LOAD_BLOW);
		load.mass = event->impulse > 0.0 ? event->impulse * event->impulse / (2.0 * event->energy) : 1.0;
		load.speed = sqrt (2.0 * event->energy / load.mass);
		load.diameter = MAX (2.0 * event->radius, 1e-3);
		if (event->kind == LRG_DAMAGE_KIND_PROJECTILE)
		{
			/* the radius of an event is that of its effect; a body of lead this
			 * heavy is half as long again as a ball */
			load.diameter = MIN (load.diameter, cbrt (load.mass / (1e4 * 0.25 * G_PI * 1.9)));
			load.strength = 1e8;
			/* on a mesh it finds its face itself */
			if (self->base != NULL)
				break;
			if (fabs (way[2]) < 1e-9)
				return TRUE;
			/* on to the face it hits */
			{
				const gdouble t = ((way[2] < 0.0 ? 0.5 : -0.5) * self->thick - at[2]) / way[2];

				if (t < -0.1 * self->thick / fabs (way[2]) || (event->length > 0.0 && t > event->length))
					return TRUE;
				at[0] += t * way[0];
				at[1] += t * way[1];
			}
		}
		else if (self->base == NULL && fabs (way[2]) < 1e-3)
			way[2] = at[2] > 0.0 ? -1.0 : 1.0;
		break;
	}
	case LRG_DAMAGE_KIND_EXPLOSION:
	{
		gdouble near_by[3];
		gdouble apart = 0.0;
		guint   k;
		const gdouble half[3] = { 0.5 * self->width, 0.5 * self->height, 0.5 * self->thick };

		lrg_load_init (&load, LRG_LOAD_BLAST);
		for (k = 0; k < 3; k++)
		{
			near_by[k] = self->base != NULL ? CLAMP (at[k], self->low[k], self->high[k]) : CLAMP (at[k], -half[k], half[k]);
			apart += (at[k] - near_by[k]) * (at[k] - near_by[k]);
		}
		apart = sqrt (apart);
		if (event->falloff == LRG_DAMAGE_FALLOFF_CONSTANT && event->impulse > 0.0)
		{
			/* from an LrgBlastField: J by m2 and N s on a patch of 0.3 m, of which
			 * a triangle has the same */
			const gdouble patch = pow (MIN (sqrt (area), 0.3), 2.0);
			const gdouble impulse = event->impulse / patch;
			const gdouble work = event->energy / MIN (area, 1.0);

			load.pressure = 1.5 * RHO_C * work / impulse;
			load.duration = 2.0 * impulse / load.pressure;
		}
		else
		{
			/* so much energy is so much TNT */
			LrgBlastWave wave;

			if (!(event->energy > 0.0) || apart > MAX (event->radius, 0.0))
				return TRUE;
			(void) lrg_blast_wave_init (&wave, event->energy / TNT, MAX (apart, 0.05), LRG_BLAST_BURST_AIR);
			load.pressure = wave.reflected;
			load.duration = wave.reflected > 0.0 ? 2.0 * wave.reflected_impulse / wave.reflected : 0.0;
		}
		if (self->base != NULL)
		{
			/* from where it was to the middle of it */
			gdouble far = 0.0;

			for (k = 0; k < 3; k++)
			{
				way[k] = 0.5 * ((gdouble) self->low[k] + self->high[k]) - at[k];
				far += way[k] * way[k];
			}
			if (!(far > 1e-12))
				way[1] = 1.0;
			break;
		}
		if (!(fabs (way[2]) > 1e-6))
			way[2] = at[2] > 0.0 ? -1.0 : 1.0;
		way[0] = way[1] = 0.0;
		at[0] = at[1] = 0.0;
		break;
	}
	case LRG_DAMAGE_KIND_CRUSH:
		/* what lies on it presses on all of it */
		lrg_load_init (&load, LRG_LOAD_PRESSURE);
		load.pressure = event->force / area;
		if (self->base != NULL)
			break;
		if (fabs (way[2]) < 1e-3)
			return TRUE;
		at[0] = at[1] = 0.0;
		break;
	default:
		return TRUE;
	}
	load.seed = lrg_damage_event_derive_seed (event, 0);
	if (!lrg_failure_sheet_strike (self, &load, at, way, &mark))
		return TRUE;
	result->hit = TRUE;
	result->energy_absorbed += mark.energy_layer;
	result->pieces_damaged++;
	result->pieces_broken += self->gone ? 1u : 0u;
	{
		const gdouble density = self->ask (self->substance, "density", self->temperature, self->wetness, 0.0);

		if (density > 0.0)
			result->volume_removed += (mark.front_mass + mark.back_mass) / density;
	}
	memcpy (result->hit_point, event->position, sizeof result->hit_point);
	return TRUE;
}

static void
sheet_restore (LrgDestructible *d)
{
	LrgFailureSheet *self = LRG_FAILURE_SHEET (d);
	guint            i;

	g_array_set_size (self->scars, 0);
	for (i = 0; self->layers != NULL && i < self->layers->len; i++)
		sheet_restore (LRG_DESTRUCTIBLE (layer_of (self, i)));
	self->lost_mass = 0.0;
	self->epoch++;
	self->gone = FALSE;
	self->version++;
}

static gdouble
sheet_occupancy (LrgDestructible         *d,
                 const gdouble           *min,
                 const gdouble           *max,
                 LrgDestructionMaterial **material)
{
	LrgFailureSheet *self = LRG_FAILURE_SHEET (d);
	const guint      n = 6;
	guint            inside = 0;
	guint            i;
	guint            k;
	gdouble          low[3];
	gdouble          high[3];
	gdouble          share = 1.0;

	*material = NULL;
	if (self->gone)
		return 0.0;
	/* only where it can be, or a large box finds nothing of a thin sheet */
	sheet_get_bounds (d, low, high);
	for (k = 0; k < 3; k++)
	{
		low[k] = MAX (low[k], min[k]);
		high[k] = MIN (high[k], max[k]);
		if (!(high[k] > low[k]))
			return 0.0;
		share *= (high[k] - low[k]) / (max[k] - min[k]);
	}
	for (i = 0; i < n * n * n; i++)
	{
		const guint c[3] = { i % n, i / n % n, i / (n * n) };
		gdouble     world[3];
		gdouble     at[3];

		for (k = 0; k < 3; k++)
			world[k] = low[k] + (high[k] - low[k]) * (c[k] + 0.5) / n;
		to_local (self, world, TRUE, at);
		if (self->base != NULL)
		{
			/* inside is where a line goes out through more faces than in */
			static const gdouble up[3] = { 0.0123, 0.9998, 0.0157 };
			g_autoptr(GArray)    faces = NULL;
			gint                 count = 0;
			guint                f;

			/* one in eight is enough for a shape */
			if (((c[0] | c[1] | c[2]) & 1u) != 0 || self->hollow)
				continue;
			faces = _lrg_failure_mesh_cross (self->base, at, up);
			for (f = 0; f < faces->len; f++)
				if (g_array_index (faces, FailureCrossing, f).way > 0.0)
					count += g_array_index (faces, FailureCrossing, f).enters ? -1 : 1;
			inside += count > 0 ? 8u : 0u;
			continue;
		}
		if (fabs (at[2]) <= 0.5 * self->thick && lrg_failure_sheet_get_thickness_at (self, at[0], at[1]) > 0.0)
			inside++;
	}
	if (inside > 0)
		*material = self->material;
	return share * inside / (gdouble) (n * n * n);
}

static void
lrg_failure_sheet_destructible_init (LrgDestructibleInterface *iface)
{
	iface->get_destructible_id = sheet_get_id;
	iface->get_dimension = sheet_get_dimension;
	iface->get_bounds = sheet_get_bounds;
	iface->get_material = sheet_get_material;
	iface->get_state = sheet_get_state;
	iface->apply_damage = sheet_apply_damage;
	iface->restore = sheet_restore;
	iface->occupancy = sheet_occupancy;
}

/* ==========================================================================
 * LrgSimStateful: the scars
 * ========================================================================== */

#define AT(field) G_STRUCT_OFFSET (LrgFailureMark, field)

static const gsize mark_doubles[] = {
	AT (cost), AT (limit), AT (depth), AT (radius), AT (exit_radius), AT (open_radius), AT (dent_depth), AT (dent_radius), AT (crater_radius),
	AT (crater_depth), AT (scab_radius), AT (scab_depth), AT (crack_length), AT (split_length), AT (split_width), AT (fragment_size), AT (opening),
	AT (front_mass), AT (front_speed), AT (back_mass), AT (back_speed), AT (piece_size), AT (mass_out), AT (speed_out), AT (turn), AT (diameter_out),
	AT (length_out), AT (energy_in), AT (energy_layer), AT (energy_projectile), AT (energy_pieces), AT (energy_out), AT (push)
};

static const gchar *
sheet_state_id (LrgSimStateful *s)
{
	return LRG_FAILURE_SHEET (s)->id;
}

/* a scar that is not round has a bit in its flags and its shape behind it: files and
 * messages without one are what they were */
#define SCAR_IS_LONG (4u)

static void
write_scar (LrgFailureSheet   *self,
            const FailureScar *scar,
            LrgStateBuffer    *buffer)
{
	guint k;

	lrg_state_buffer_write_string (buffer, scar->mark.name);
	lrg_state_buffer_write_uint32 (buffer, scar->mark.way);
	lrg_state_buffer_write_uint32 (buffer, (scar->mark.through ? 1u : 0u) | (scar->mark.stuck ? 2u : 0u) | (failure_scar_is_long (scar) ? SCAR_IS_LONG : 0u));
	lrg_state_buffer_write_uint32 (buffer, scar->mark.petals);
	lrg_state_buffer_write_uint32 (buffer, scar->mark.cracks);
	lrg_state_buffer_write_uint32 (buffer, scar->mark.rings);
	for (k = 0; k < G_N_ELEMENTS (mark_doubles); k++)
		lrg_state_buffer_write_double (buffer, G_STRUCT_MEMBER (gdouble, &scar->mark, mark_doubles[k]));
	lrg_state_buffer_write_double (buffer, scar->at[0]);
	lrg_state_buffer_write_double (buffer, scar->at[1]);
	for (k = 0; k < 3; k++)
		lrg_state_buffer_write_double (buffer, scar->way[k]);
	lrg_state_buffer_write_uint64 (buffer, scar->seed);
	if (self->base != NULL)
	{
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_double (buffer, scar->origin[k]);
		for (k = 0; k < 9; k++)
			lrg_state_buffer_write_double (buffer, scar->axes[k]);
		lrg_state_buffer_write_double (buffer, scar->deep);
		lrg_state_buffer_write_boolean (buffer, scar->inside_out);
	}
	if (failure_scar_is_long (scar))
	{
		lrg_state_buffer_write_double (buffer, scar->line[0]);
		lrg_state_buffer_write_double (buffer, scar->line[1]);
		lrg_state_buffer_write_double (buffer, scar->thin);
		lrg_state_buffer_write_double (buffer, scar->nose);
	}
}

static void
sheet_save_state (LrgSimStateful *s,
                  LrgStateBuffer *buffer)
{
	LrgFailureSheet *self = LRG_FAILURE_SHEET (s);
	guint            i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_boolean (buffer, self->gone);
	lrg_state_buffer_write_double (buffer, self->loss);
	lrg_state_buffer_write_double (buffer, self->temperature);
	lrg_state_buffer_write_double (buffer, self->wetness);
	lrg_state_buffer_write_double (buffer, self->lost_mass);
	lrg_state_buffer_write_uint32 (buffer, self->scars->len);
	for (i = 0; i < self->scars->len; i++)
		write_scar (self, &g_array_index (self->scars, FailureScar, i), buffer);
	/* its layers, each as if it were one of its own */
	lrg_state_buffer_write_uint32 (buffer, self->layers != NULL ? self->layers->len : 0u);
	for (i = 0; self->layers != NULL && i < self->layers->len; i++)
		sheet_save_state (LRG_SIM_STATEFUL (layer_of (self, i)), buffer);
}

/* kg: no thing here weighs as much, and what is reckoned with it stays a number */
#define MOST_MASS (1e12)
#define MOST_LOST (1e15)

/* The heaviest a piece out of @self can be: four times all of it, for it may be wetter
 * there than here, and a bound is all this is. */
static gdouble
heaviest (LrgFailureSheet *self)
{
	gdouble density = self->ask (self->substance, "density", self->temperature, self->wetness, 0.0);
	gdouble thick = self->thick;
	guint   i;

	if (!(density > 0.0) || !isfinite (density))
		density = 1000.0;
	for (i = 0; self->shell != NULL && i < self->shell->len; i++)
	{
		const LrgFailureLayer *own = &g_array_index (self->shell, LrgFailureLayer, i);
		const gdouble          one = own->ask (own->substance, "density", self->temperature, self->wetness, 0.0);

		if (one > density && isfinite (one))
			density = one;
		thick += own->thickness < 1e3 ? own->thickness : 0.0;
	}
	return MIN (4.0 * density * self->width * self->height * thick, MOST_MASS);
}

/* What a mark from outside can say at most: what flies off by it are bodies, and its
 * weight is added up. */
static void
clamp_mark (LrgFailureSheet *self,
            LrgFailureMark  *mark)
{
	const gdouble most = 2.0 * (self->width + self->height + self->thick);
	const gdouble mass = heaviest (self);
	const struct
	{
		gdouble *value;
		gdouble  most;
	} all[] = {
		/* no mark is larger than twice the thing it is on */
		{ &mark->radius, most }, { &mark->exit_radius, most }, { &mark->open_radius, most }, { &mark->dent_depth, most }, { &mark->dent_radius, most },
		{ &mark->crater_radius, most }, { &mark->crater_depth, most }, { &mark->scab_radius, most }, { &mark->scab_depth, most },
		{ &mark->crack_length, most }, { &mark->split_length, most }, { &mark->split_width, most }, { &mark->fragment_size, most },
		{ &mark->piece_size, most }, { &mark->opening, most * most },
		{ &mark->depth, 1e5 }, { &mark->diameter_out, 1e5 }, { &mark->length_out, 1e5 },
		{ &mark->front_mass, mass }, { &mark->back_mass, mass }, { &mark->mass_out, MOST_MASS },
		{ &mark->front_speed, 1e5 }, { &mark->back_speed, 1e5 }, { &mark->speed_out, 1e5 }, { &mark->turn, G_PI },
		{ &mark->limit, 1e9 }, { &mark->cost, 1e30 }, { &mark->energy_in, 1e30 }, { &mark->energy_layer, 1e30 },
		{ &mark->energy_projectile, 1e30 }, { &mark->energy_pieces, 1e30 }, { &mark->energy_out, 1e30 }, { &mark->push, 1e30 }
	};
	guint         i;

	G_STATIC_ASSERT (G_N_ELEMENTS (all) == G_N_ELEMENTS (mark_doubles));
	for (i = 0; i < G_N_ELEMENTS (all); i++)
		*all[i].value = MIN (*all[i].value, all[i].most);
}

/* FALSE when it makes no sense */
static gboolean
read_scar (LrgFailureSheet *self,
           LrgStateBuffer  *buffer,
           guint            version,
           FailureScar     *scar)
{
	g_autofree gchar *name = NULL;
	guint32           flags;
	gboolean          good;
	guint             k;

	memset (scar, 0, sizeof *scar);
	name = lrg_state_buffer_read_string (buffer);
	g_strlcpy (scar->mark.name, name != NULL ? name : "", sizeof scar->mark.name);
	scar->mark.way = lrg_state_buffer_read_uint32 (buffer);
	flags = lrg_state_buffer_read_uint32 (buffer);
	scar->mark.through = (flags & 1u) != 0;
	scar->mark.stuck = (flags & 2u) != 0;
	scar->mark.petals = lrg_state_buffer_read_uint32 (buffer);
	scar->mark.cracks = lrg_state_buffer_read_uint32 (buffer);
	scar->mark.rings = lrg_state_buffer_read_uint32 (buffer);
	good = (guint) scar->mark.way <= LRG_FAILURE_WAY_OTHER && scar->mark.petals <= 24u && scar->mark.cracks <= 200u && scar->mark.rings <= 20u;
	for (k = 0; k < G_N_ELEMENTS (mark_doubles); k++)
	{
		const gdouble value = lrg_state_buffer_read_double (buffer);

		good = good && value >= 0.0 && value <= G_MAXDOUBLE;
		G_STRUCT_MEMBER (gdouble, &scar->mark, mark_doubles[k]) = value;
	}
	good = good && scar->mark.dent_depth <= 1e5 && MAX (scar->mark.radius, scar->mark.open_radius) <= 1e5;
	for (k = 0; k < 2; k++)
	{
		scar->at[k] = lrg_state_buffer_read_double (buffer);
		good = good && fabs (scar->at[k]) <= 0.5 * (k == 0 ? self->width : self->height);
	}
	for (k = 0; k < 3; k++)
	{
		scar->way[k] = lrg_state_buffer_read_double (buffer);
		good = good && fabs (scar->way[k]) <= 1.0 + 1e-9;
	}
	scar->seed = lrg_state_buffer_read_uint64 (buffer);
	scar->side = scar->way[2] < 0.0 ? 1.0 : -1.0;
	if (self->base != NULL && version >= 2u)
	{
		for (k = 0; k < 3; k++)
		{
			scar->origin[k] = lrg_state_buffer_read_double (buffer);
			good = good && fabs (scar->origin[k]) <= 1e6;
		}
		for (k = 0; k < 9; k++)
		{
			scar->axes[k] = lrg_state_buffer_read_double (buffer);
			good = good && fabs (scar->axes[k]) <= 1.0 + 1e-6;
		}
		scar->deep = lrg_state_buffer_read_double (buffer);
		good = good && scar->deep > 0.0 && scar->deep <= 1e5;
		scar->inside_out = lrg_state_buffer_read_boolean (buffer);
	}
	if ((flags & SCAR_IS_LONG) != 0)
	{
		scar->line[0] = lrg_state_buffer_read_double (buffer);
		scar->line[1] = lrg_state_buffer_read_double (buffer);
		scar->thin = lrg_state_buffer_read_double (buffer);
		scar->nose = lrg_state_buffer_read_double (buffer);
		good = good && hypot (scar->line[0], scar->line[1]) <= self->width + self->height + self->thick && scar->thin > 0.0 && scar->thin <= 1.0
		       && scar->nose > 0.0 && scar->nose <= 1.0;
	}
	if (good)
		clamp_mark (self, &scar->mark);
	return good;
}

/* ---- one scar for guests ---- */

void
_lrg_failure_sheet_write_last (LrgFailureSheet *self,
                               LrgStateBuffer  *buffer)
{
	lrg_state_buffer_write_boolean (buffer, self->gone);
	write_scar (self, &g_array_index (self->scars, FailureScar, self->scars->len - 1u), buffer);
}

gboolean
_lrg_failure_sheet_put_scar (LrgFailureSheet *self,
                             guint            index,
                             LrgStateBuffer  *buffer)
{
	LrgFailureSheet *layer;
	FailureScar      scar;
	FailureShape     shape;
	gboolean         gone;
	gdouble          at[3];
	gdouble          way[3];
	guint            k;

	if (index >= (self->layers != NULL ? self->layers->len : 1u))
		return FALSE;
	layer = layer_of (self, index);
	gone = lrg_state_buffer_read_boolean (buffer);
	if (!read_scar (layer, buffer, STATE_VERSION, &scar) || !lrg_state_buffer_check (buffer, NULL) || layer->gone)
		return FALSE;
	layer->gone = gone;
	layer->lost_mass += scar.mark.front_mass + scar.mark.back_mass;
	if (layer->base == NULL)
	{
		keep_scar (layer, &scar);
		at[0] = scar.at[0];
		at[1] = scar.at[1];
		at[2] = scar.side * 0.5 * layer->thick + layer->offset;
		memcpy (way, scar.way, sizeof way);
	}
	else
	{
		get_shape (layer, &shape);
		shape.thick = scar.deep;
		shape.grain = 0.0;
		_lrg_failure_scar_prepare (&scar, &shape);
		append_scar (layer, &scar);
		memcpy (layer->struck_axes, scar.axes, sizeof layer->struck_axes);
		layer->struck_deep = scar.deep;
		for (k = 0; k < 3; k++)
		{
			at[k] = scar.origin[k];
			way[k] = scar.way[0] * scar.axes[k] + scar.way[1] * scar.axes[3u + k] + scar.way[2] * scar.axes[6u + k];
		}
	}
	layer->version++;
	if (layer != self)
	{
		guint n_gone = 0;

		self->version++;
		self->lost_mass += scar.mark.front_mass + scar.mark.back_mass;
		for (k = 0; k < self->layers->len; k++)
			n_gone += layer_of (self, k)->gone ? 1u : 0u;
		self->gone = n_gone == self->layers->len;
	}
	self->struck = index;
	/* for pieces and dust */
	g_signal_emit (self, signals[SIGNAL_STRUCK], 0, &scar.mark, at, way);
	return TRUE;
}

void
_lrg_failure_sheet_set_guest (LrgFailureSheet *self,
                              gboolean         guest)
{
	guint i;

	self->guest = guest;
	for (i = 0; self->layers != NULL && i < self->layers->len; i++)
		layer_of (self, i)->guest = guest;
}

static gboolean
sheet_load_state (LrgSimStateful  *s,
                  LrgStateBuffer  *buffer,
                  GError         **error)
{
	LrgFailureSheet  *self = LRG_FAILURE_SHEET (s);
	g_autoptr(GArray) scars = g_array_new (FALSE, TRUE, sizeof (FailureScar));
	FailureShape      shape;
	gboolean          gone;
	gboolean          good;
	gdouble           state[3];
	guint32           n;
	guint32           version;
	gdouble           lost_mass = 0.0;
	guint             i;
	guint             k;

	version = lrg_state_buffer_read_uint32 (buffer);
	good = version == 1u || version == STATE_VERSION;
	gone = lrg_state_buffer_read_boolean (buffer);
	for (k = 0; k < 3; k++)
	{
		state[k] = lrg_state_buffer_read_double (buffer);
		good = good && isfinite (state[k]) && state[k] >= 0.0;
	}
	if (version >= 2u)
	{
		lost_mass = lrg_state_buffer_read_double (buffer);
		good = good && lost_mass >= 0.0 && isfinite (lost_mass);
	}
	n = lrg_state_buffer_read_uint32 (buffer);
	good = good && n <= LRG_FAILURE_SHEET_MAX_SCARS;
	get_shape (self, &shape);
	for (i = 0; good && i < n; i++)
	{
		FailureScar scar;

		good = read_scar (self, buffer, version, &scar);
		if (good)
		{
			if (self->base != NULL)
			{
				shape.thick = scar.deep;
				shape.grain = 0.0;
			}
			scar.number = i;
			_lrg_failure_scar_prepare (&scar, &shape);
			g_array_append_val (scars, scar);
		}
	}
	if (version >= 2u && good)
	{
		n = lrg_state_buffer_read_uint32 (buffer);
		good = n == (self->layers != NULL ? self->layers->len : 0u);
		/* a wall whose saved layers make no sense is left with those before them */
		for (i = 0; good && i < n; i++)
			if (!sheet_load_state (LRG_SIM_STATEFUL (layer_of (self, i)), buffer, error))
				return FALSE;
	}
	if (!good || !lrg_state_buffer_check (buffer, error))
	{
		if (error != NULL && *error == NULL)
			g_set_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT, "the state of sheet \"%s\" makes no sense", self->id);
		return FALSE;
	}
	g_array_unref (self->scars);
	self->scars = g_steal_pointer (&scars);
	self->gone = gone;
	self->lost_mass = MIN (lost_mass, MOST_LOST);
	self->next = self->scars->len;
	self->epoch++;
	self->loss = MIN (state[0], self->thick);
	/* as lrg_failure_sheet_set_state() has them */
	self->temperature = state[1] > 0.0 && state[1] < 1e6 ? state[1] : 293.15;
	self->wetness = MIN (state[2], 100.0);
	self->version++;
	return TRUE;
}

static void
lrg_failure_sheet_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = sheet_state_id;
	iface->save_state = sheet_save_state;
	iface->load_state = sheet_load_state;
}
