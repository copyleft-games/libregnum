/* lrg-failure-sheet.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <string.h>

#include "lrg-failure-sheet-private.h"
#include "../air/lrg-blast.h"
#include "../core/lrg-math3d.h"
#include "../destruction/lrg-destructible.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"

#define STATE_VERSION (1u)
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
	LrgFailureSettings     *settings;    /* nullable */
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
	 * Since: 0.36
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

void
lrg_failure_sheet_set_support (LrgFailureSheet *self,
                               gboolean         held,
                               gboolean         backed,
                               gdouble          grain)
{
	g_return_if_fail (LRG_IS_FAILURE_SHEET (self));
	self->held = held;
	self->backed = backed;
	self->grain = isfinite (grain) ? fmod (grain, 2.0 * G_PI) : 0.0;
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
}

void
lrg_failure_sheet_set_settings (LrgFailureSheet    *self,
                                LrgFailureSettings *settings)
{
	g_return_if_fail (LRG_IS_FAILURE_SHEET (self) && (settings == NULL || LRG_IS_FAILURE_SETTINGS (settings)));
	g_set_object (&self->settings, settings);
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
	get_shape (self, &shape);
	if (open_at (self, &shape, x, y, self->scars->len))
		return 0.0;
	_lrg_failure_scars_missing (self->scars, &shape, x, y, &front, &back);
	return MAX (self->thick - self->loss - MAX (front, 0.0) - MAX (back, 0.0), 0.0);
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
	get_shape (self, &shape);
	for (i = 0; i < self->scars->len; i++)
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
				const gdouble x = scar->at[0] + r * cos (2.0 * G_PI * k / 12.0);
				const gdouble y = scar->at[1] + r * sin (2.0 * G_PI * k / 12.0);

				if (fabs (x) <= 0.5 * self->width && fabs (y) <= 0.5 * self->height && !(i > 0 && open_at (self, &shape, x, y, i)))
					area += G_PI * a * a / 72.0;
			}
	}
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
	g_return_val_if_fail (LRG_IS_FAILURE_SHEET (self), 0);
	return self->scars->len;
}

const LrgFailureMark *
lrg_failure_sheet_get_scar (LrgFailureSheet *self,
                            guint            index,
                            gdouble         *point,
                            gdouble         *direction)
{
	const FailureScar *scar;

	g_return_val_if_fail (LRG_IS_FAILURE_SHEET (self), NULL);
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

LrgMeshData *
lrg_failure_sheet_make_mesh (LrgFailureSheet *self,
                             gdouble          detail)
{
	FailureShape shape;

	g_return_val_if_fail (LRG_IS_FAILURE_SHEET (self), NULL);
	if (self->gone)
		return lrg_mesh_data_new ();
	get_shape (self, &shape);
	return _lrg_failure_scars_make_mesh (self->scars, &shape, detail > 0.0 ? detail : 1.0);
}

GArray *
_lrg_failure_sheet_copy_scars (LrgFailureSheet *self,
                               FailureShape    *shape)
{
	get_shape (self, shape);
	return g_array_copy (self->scars);
}

static gboolean
is_wide (const FailureScar *scar,
         gdouble            radius)
{
	return scar->mark.through && scar->mark.open_radius >= radius;
}

guint
_lrg_failure_sheet_count_holes (LrgFailureSheet *self,
                                gdouble          radius)
{
	guint n = 0;
	guint i;

	for (i = 0; i < self->scars->len; i++)
		n += is_wide (&g_array_index (self->scars, FailureScar, i), radius) ? 1u : 0u;
	return n;
}

LrgMeshData *
_lrg_failure_sheet_make_body (LrgFailureSheet *self,
                              gdouble          radius)
{
	g_autoptr(GArray) wide = g_array_new (FALSE, FALSE, sizeof (FailureScar));
	FailureShape      shape;
	guint             i;

	get_shape (self, &shape);
	for (i = 0; i < self->scars->len; i++)
		if (is_wide (&g_array_index (self->scars, FailureScar, i), radius))
			g_array_append_val (wide, g_array_index (self->scars, FailureScar, i));
	return _lrg_failure_scars_make_mesh (wide, &shape, 0.2);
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

static void
keep_scar (LrgFailureSheet *self,
           FailureScar     *scar)
{
	FailureShape shape;
	guint        i;

	get_shape (self, &shape);
	_lrg_failure_scar_prepare (scar, &shape);
	if (self->scars->len >= LRG_FAILURE_SHEET_MAX_SCARS)
	{
		guint   least = 0;
		gdouble weight = G_MAXDOUBLE;

		for (i = 0; i < self->scars->len; i++)
		{
			const gdouble w = weight_of (&g_array_index (self->scars, FailureScar, i));

			if (w < weight)
			{
				weight = w;
				least = i;
			}
		}
		if (weight_of (scar) < weight)
			return;
		g_array_remove_index (self->scars, least);
	}
	g_array_append_val (self->scars, *scar);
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
	now = *load;
	spot = load->kind == LRG_LOAD_PROJECTILE || load->kind == LRG_LOAD_BLOW;
	length = sqrt (direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	memset (&scar, 0, sizeof scar);
	if (mark != NULL)
	{
		memset (mark, 0, sizeof *mark);
		mark->through = spot;
		mark->mass_out = load->mass;
		mark->speed_out = load->speed;
		mark->diameter_out = load->diameter;
		mark->length_out = load->length;
		mark->energy_in = mark->energy_out = lrg_load_get_energy (load);
	}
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

	panel = lrg_failure_panel_new (self->width, self->height, self->held);
	lrg_failure_panel_set_backed (panel, self->backed);
	lrg_failure_panel_set_settings (panel, self->settings);
	layer = lrg_failure_panel_add_layer (panel, self->ask, self->substance, here, 0.0);
	lrg_failure_panel_set_state (panel, layer, here, self->temperature, self->wetness);
	marks = lrg_failure_panel_strike (panel, &now);
	scar.mark = g_array_index (marks, LrgFailureMark, 0);
	if (mark != NULL)
		*mark = scar.mark;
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
	if (self->settings == NULL || lrg_failure_settings_is_on (self->settings, LRG_FAILURE_PART_SCARS))
	{
		if (scar.mark.through && (scar.mark.way == LRG_FAILURE_WAY_SHATTER || !spot))
			self->gone = TRUE;
		keep_scar (self, &scar);
		self->version++;
	}
	{
		gdouble at[3] = { scar.at[0], scar.at[1], scar.side * 0.5 * self->thick };

		g_signal_emit (self, signals[SIGNAL_STRUCK], 0, &scar.mark, at, scar.way);
	}
	return TRUE;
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

	for (k = 0; k < 3; k++)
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

	return self->gone ? LRG_DESTRUCTIBLE_STATE_DESTROYED : self->scars->len > 0 ? LRG_DESTRUCTIBLE_STATE_DAMAGED : LRG_DESTRUCTIBLE_STATE_INTACT;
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
	LrgFailureSheet *self = LRG_FAILURE_SHEET (d);
	const gdouble    area = self->width * self->height;
	gdouble          at[3];
	gdouble          way[3];
	LrgLoad          load;
	LrgFailureMark   mark;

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
		else if (fabs (way[2]) < 1e-3)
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
			near_by[k] = CLAMP (at[k], -half[k], half[k]);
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

	g_array_set_size (self->scars, 0);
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

static void
sheet_save_state (LrgSimStateful *s,
                  LrgStateBuffer *buffer)
{
	LrgFailureSheet *self = LRG_FAILURE_SHEET (s);
	guint            i;
	guint            k;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_boolean (buffer, self->gone);
	lrg_state_buffer_write_double (buffer, self->loss);
	lrg_state_buffer_write_double (buffer, self->temperature);
	lrg_state_buffer_write_double (buffer, self->wetness);
	lrg_state_buffer_write_uint32 (buffer, self->scars->len);
	for (i = 0; i < self->scars->len; i++)
	{
		const FailureScar *scar = &g_array_index (self->scars, FailureScar, i);

		lrg_state_buffer_write_string (buffer, scar->mark.name);
		lrg_state_buffer_write_uint32 (buffer, scar->mark.way);
		lrg_state_buffer_write_uint32 (buffer, (scar->mark.through ? 1u : 0u) | (scar->mark.stuck ? 2u : 0u));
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
	}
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
	guint             i;
	guint             k;

	good = lrg_state_buffer_read_uint32 (buffer) == STATE_VERSION;
	gone = lrg_state_buffer_read_boolean (buffer);
	for (k = 0; k < 3; k++)
	{
		state[k] = lrg_state_buffer_read_double (buffer);
		good = good && isfinite (state[k]) && state[k] >= 0.0;
	}
	n = lrg_state_buffer_read_uint32 (buffer);
	good = good && n <= LRG_FAILURE_SHEET_MAX_SCARS;
	get_shape (self, &shape);
	for (i = 0; good && i < n; i++)
	{
		FailureScar       scar;
		g_autofree gchar *name = NULL;
		guint32           flags;

		memset (&scar, 0, sizeof scar);
		name = lrg_state_buffer_read_string (buffer);
		g_strlcpy (scar.mark.name, name != NULL ? name : "", sizeof scar.mark.name);
		scar.mark.way = lrg_state_buffer_read_uint32 (buffer);
		flags = lrg_state_buffer_read_uint32 (buffer);
		scar.mark.through = (flags & 1u) != 0;
		scar.mark.stuck = (flags & 2u) != 0;
		scar.mark.petals = lrg_state_buffer_read_uint32 (buffer);
		scar.mark.cracks = lrg_state_buffer_read_uint32 (buffer);
		scar.mark.rings = lrg_state_buffer_read_uint32 (buffer);
		good = (guint) scar.mark.way <= LRG_FAILURE_WAY_OTHER && scar.mark.petals <= 24u && scar.mark.cracks <= 200u && scar.mark.rings <= 20u;
		for (k = 0; k < G_N_ELEMENTS (mark_doubles); k++)
		{
			const gdouble value = lrg_state_buffer_read_double (buffer);

			good = good && value >= 0.0 && value <= G_MAXDOUBLE;
			G_STRUCT_MEMBER (gdouble, &scar.mark, mark_doubles[k]) = value;
		}
		good = good && scar.mark.dent_depth <= 1e5 && MAX (scar.mark.radius, scar.mark.open_radius) <= 1e5;
		for (k = 0; k < 2; k++)
		{
			scar.at[k] = lrg_state_buffer_read_double (buffer);
			good = good && fabs (scar.at[k]) <= 0.5 * (k == 0 ? self->width : self->height);
		}
		for (k = 0; k < 3; k++)
		{
			scar.way[k] = lrg_state_buffer_read_double (buffer);
			good = good && fabs (scar.way[k]) <= 1.0 + 1e-9;
		}
		scar.seed = lrg_state_buffer_read_uint64 (buffer);
		scar.side = scar.way[2] < 0.0 ? 1.0 : -1.0;
		if (good)
		{
			_lrg_failure_scar_prepare (&scar, &shape);
			g_array_append_val (scars, scar);
		}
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
	self->loss = MIN (state[0], self->thick);
	self->temperature = state[1];
	self->wetness = state[2];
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
