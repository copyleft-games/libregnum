/* lrg-weight.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A part is worked out in its own coordinates, layer by layer, when something about
 * it has changed, and kept as sums over matter in those of the thing.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-weight.h"
#include "../core/lrg-detmath-private.h"
#include "lrg-substance-private.h"
#include "lrg-weight-private.h"

/* K: what a density is asked at.  A thing does not get lighter by getting warm. */
#define USUAL_TEMPERATURE (293.15)
#define WATER_DENSITY     (998.2)
/* cos of half a degree */
#define SAME_WAY          (0.99996)
#define REST_ANGLE        (35.0)

typedef struct
{
	gboolean          used;
	gchar            *name;
	/* a shape with layers, or a known mass */
	WeightSolid      *solid;
	LrgLayers        *layers;
	gdouble           position[3];
	gdouble           rotation[4];
	LrgMass           item;
	/* what it has been through */
	gdouble           water;
	gdouble           lost;
	gdouble           charred;
	gdouble           load;
	gdouble           squeezed;     /* times as dense since it was dented; 1: as new */
	/* what is in it */
	LrgLayers        *filling;
	gdouble           level;
	LrgWeightFilling  kind;
	GArray           *room;         /* triangles in the coordinates of the thing */
	gdouble           room_volume;
	gdouble           down[3];
	gdouble           height;
	/* worked out */
	gboolean          dirty;
	gboolean          fill_dirty;
	Moments           matter;
	Moments           inside;
	gdouble           dry;
} Part;

struct _LrgWeight
{
	GObject  parent_instance;

	GArray  *parts;
	Moments  gone;
	gdouble  down[3];
	gboolean dirty;
	LrgMass  total;
	guint    version;
	guint    changes;        /* of the materials it was worked out with */
};

G_DEFINE_FINAL_TYPE (LrgWeight, lrg_weight, G_TYPE_OBJECT)
G_DEFINE_BOXED_TYPE (LrgWeightLine, lrg_weight_line, lrg_weight_line_copy, lrg_weight_line_free)

GType
lrg_weight_filling_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_WEIGHT_FILLING_FIXED, "LRG_WEIGHT_FILLING_FIXED", "fixed" },
			{ LRG_WEIGHT_FILLING_LIQUID, "LRG_WEIGHT_FILLING_LIQUID", "liquid" },
			{ LRG_WEIGHT_FILLING_LOOSE, "LRG_WEIGHT_FILLING_LOOSE", "loose" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgWeightFilling", values));
	}
	return type;
}

GType
lrg_weight_line_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_WEIGHT_LINE_PART, "LRG_WEIGHT_LINE_PART", "part" },
			{ LRG_WEIGHT_LINE_LAYER, "LRG_WEIGHT_LINE_LAYER", "layer" },
			{ LRG_WEIGHT_LINE_WATER, "LRG_WEIGHT_LINE_WATER", "water" },
			{ LRG_WEIGHT_LINE_LOAD, "LRG_WEIGHT_LINE_LOAD", "load" },
			{ LRG_WEIGHT_LINE_FILLING, "LRG_WEIGHT_LINE_FILLING", "filling" },
			{ LRG_WEIGHT_LINE_GONE, "LRG_WEIGHT_LINE_GONE", "gone" },
			{ LRG_WEIGHT_LINE_WARNING, "LRG_WEIGHT_LINE_WARNING", "warning" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgWeightLineKind", values));
	}
	return type;
}

LrgWeightLine *
lrg_weight_line_copy (const LrgWeightLine *self)
{
	LrgWeightLine *copy;

	g_return_val_if_fail (self != NULL, NULL);
	copy = g_memdup2 (self, sizeof *self);
	copy->text = g_strdup (self->text);
	return copy;
}

void
lrg_weight_line_free (LrgWeightLine *self)
{
	if (self == NULL)
		return;
	g_free (self->text);
	g_free (self);
}

/* ==========================================================================
 * Parts
 * ========================================================================== */

static void
clear_part (gpointer data)
{
	Part *part = data;

	g_clear_pointer (&part->name, g_free);
	g_clear_pointer (&part->solid, _lrg_weight_solid_free);
	g_clear_pointer (&part->layers, lrg_layers_unref);
	g_clear_pointer (&part->filling, lrg_layers_unref);
	g_clear_pointer (&part->room, g_array_unref);
	part->used = FALSE;
}

static void
lrg_weight_finalize (GObject *object)
{
	g_array_unref (LRG_WEIGHT (object)->parts);
	G_OBJECT_CLASS (lrg_weight_parent_class)->finalize (object);
}

static void
lrg_weight_class_init (LrgWeightClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_weight_finalize;
}

static void
lrg_weight_init (LrgWeight *self)
{
	self->parts = g_array_new (FALSE, TRUE, sizeof (Part));
	g_array_set_clear_func (self->parts, clear_part);
	self->down[1] = -1.0;
	self->version = 1;
	self->changes = _lrg_substance_get_changes ();
}

LrgWeight *
lrg_weight_new (void)
{
	return g_object_new (LRG_TYPE_WEIGHT, NULL);
}

LrgWeight *
lrg_weight_new_simple (LrgPhysicsShape  *shape,
                       const gchar      *made_of,
                       GError          **error)
{
	g_autoptr(LrgLayers) layers = NULL;
	LrgWeight           *self;

	g_return_val_if_fail (LRG_IS_PHYSICS_SHAPE (shape), NULL);
	g_return_val_if_fail (made_of != NULL, NULL);
	layers = lrg_layers_new_from_text (made_of, error);
	if (layers == NULL)
		return NULL;
	self = lrg_weight_new ();
	lrg_weight_add_part (self, NULL, shape, layers, NULL, NULL);
	return self;
}

static Part *
get_part (LrgWeight *self,
          guint      part)
{
	Part *p = part < self->parts->len ? &g_array_index (self->parts, Part, part) : NULL;

	return p != NULL && p->used ? p : NULL;
}

static void
touch (LrgWeight *self,
       Part      *part)
{
	if (part != NULL)
	{
		part->dirty = TRUE;
		part->fill_dirty = TRUE;
	}
	self->dirty = TRUE;
	self->version++;
}

static Part *
new_part (LrgWeight   *self,
          const gchar *name)
{
	Part *part;

	g_array_set_size (self->parts, self->parts->len + 1u);
	part = &g_array_index (self->parts, Part, self->parts->len - 1u);
	memset (part, 0, sizeof *part);
	part->used = TRUE;
	part->name = g_strdup (name);
	part->rotation[3] = 1.0;
	part->squeezed = 1.0;
	part->height = NAN;
	memcpy (part->down, self->down, sizeof part->down);
	touch (self, part);
	return part;
}

guint
lrg_weight_add_part (LrgWeight       *self,
                     const gchar     *name,
                     LrgPhysicsShape *shape,
                     LrgLayers       *layers,
                     const gdouble   *position,
                     const gdouble   *rotation)
{
	Part *part;
	guint k;

	g_return_val_if_fail (LRG_IS_WEIGHT (self), LRG_WEIGHT_NO_PART);
	g_return_val_if_fail (LRG_IS_PHYSICS_SHAPE (shape), LRG_WEIGHT_NO_PART);
	g_return_val_if_fail (layers != NULL, LRG_WEIGHT_NO_PART);
	part = new_part (self, name);
	part->solid = _lrg_weight_solid_new_shape (shape);
	part->layers = lrg_layers_ref (layers);
	for (k = 0; k < 3 && position != NULL; k++)
		part->position[k] = isfinite (position[k]) ? position[k] : 0.0;
	if (rotation != NULL)
	{
		gdouble n = 0.0;

		for (k = 0; k < 4; k++)
			n += rotation[k] * rotation[k];
		for (k = 0; k < 4 && isfinite (n) && n > 1e-12; k++)
			part->rotation[k] = rotation[k] / sqrt (n);
	}
	return self->parts->len - 1u;
}

guint
lrg_weight_add_mesh (LrgWeight    *self,
                     const gchar  *name,
                     const gfloat *positions,
                     guint         n_floats,
                     const guint  *indices,
                     guint         n_indices,
                     LrgLayers    *layers)
{
	Part *part;

	g_return_val_if_fail (LRG_IS_WEIGHT (self), LRG_WEIGHT_NO_PART);
	g_return_val_if_fail (positions != NULL && layers != NULL, LRG_WEIGHT_NO_PART);
	part = new_part (self, name);
	part->solid = _lrg_weight_solid_new_mesh (positions, n_floats / 3u, indices, n_indices);
	part->layers = lrg_layers_ref (layers);
	return self->parts->len - 1u;
}

guint
lrg_weight_add_item (LrgWeight     *self,
                     const gchar   *name,
                     const LrgMass *mass)
{
	g_return_val_if_fail (LRG_IS_WEIGHT (self), LRG_WEIGHT_NO_PART);
	g_return_val_if_fail (mass != NULL, LRG_WEIGHT_NO_PART);
	new_part (self, name);
	lrg_weight_set_item (self, self->parts->len - 1u, mass);
	return self->parts->len - 1u;
}

/* a point has no inertia and is good all the same */
static gboolean
can_be_item (const LrgMass *mass)
{
	guint k;

	if (!isfinite (mass->mass) || mass->mass < 0.0 || !isfinite (mass->volume))
		return FALSE;
	for (k = 0; k < 6; k++)
		if (!isfinite (mass->inertia[k]) || (k < 3 && !isfinite (mass->center[k])))
			return FALSE;
	return TRUE;
}

void
lrg_weight_set_item (LrgWeight     *self,
                     guint          part,
                     const LrgMass *mass)
{
	Part *p;

	g_return_if_fail (LRG_IS_WEIGHT (self) && mass != NULL);
	p = get_part (self, part);
	if (p == NULL || p->layers != NULL)
		return;
	if (can_be_item (mass))
		p->item = *mass;
	else
		memset (&p->item, 0, sizeof p->item);
	touch (self, p);
}

void
lrg_weight_remove_part (LrgWeight *self,
                        guint      part)
{
	Part *p;

	g_return_if_fail (LRG_IS_WEIGHT (self));
	p = get_part (self, part);
	if (p == NULL)
		return;
	clear_part (p);
	touch (self, NULL);
}

guint
lrg_weight_get_n_parts (LrgWeight *self)
{
	g_return_val_if_fail (LRG_IS_WEIGHT (self), 0);
	return self->parts->len;
}

void
lrg_weight_set_layers (LrgWeight *self,
                       guint      part,
                       LrgLayers *layers)
{
	Part *p;

	g_return_if_fail (LRG_IS_WEIGHT (self) && layers != NULL);
	p = get_part (self, part);
	if (p == NULL || p->layers == NULL)
		return;
	lrg_layers_ref (layers);
	lrg_layers_unref (p->layers);
	p->layers = layers;
	p->squeezed = 1.0;
	g_clear_pointer (&p->room, g_array_unref);
	touch (self, p);
}

LrgLayers *
lrg_weight_get_layers (LrgWeight *self,
                       guint      part)
{
	Part *p;

	g_return_val_if_fail (LRG_IS_WEIGHT (self), NULL);
	p = get_part (self, part);
	return p != NULL ? p->layers : NULL;
}

/* ==========================================================================
 * Working out
 * ========================================================================== */

/* into the coordinates of the thing */
static void
place (const Part *part,
       Moments    *m)
{
	LrgMass mass;

	if (!(m->m > 0.0))
		return;
	_lrg_moments_to_mass (m, &mass);
	lrg_mass_transform (&mass, part->position, part->rotation);
	_lrg_moments_from_mass (m, &mass);
}

typedef struct
{
	gdouble volume;
	gdouble mass;        /* dry, with what is char */
	gdouble density;
	gdouble capacity;    /* kg of water */
} LayerSum;

/* the layers of a part in its own coordinates; @water is what they drink */
static void
sum_layers (const Part *part,
            Moments    *out,
            gdouble    *out_dry,
            gdouble    *out_capacity,
            LayerSum   *sums)
{
	const guint n = lrg_layers_get_n (part->layers);
	gdouble     left = part->water;
	gdouble     from = 0.0;
	guint       i;

	memset (out, 0, sizeof *out);
	*out_dry = 0.0;
	*out_capacity = 0.0;
	for (i = 0; i < n; i++)
	{
		const gdouble to = from + lrg_layers_get_thickness (part->layers, i);
		const gdouble density = lrg_layers_ask (part->layers, i, "density", USUAL_TEMPERATURE, 0.0, 0.0);
		const gdouble real = density > 0.0 && isfinite (density) ? density * lrg_layers_get_share (part->layers, i) : 0.0;
		gdouble       char_share = part->charred > 0.0 ? lrg_layers_ask (part->layers, i, "char-share", USUAL_TEMPERATURE, 0.0, 0.0) : 1.0;
		gdouble       capacity = lrg_layers_ask (part->layers, i, "water-capacity", USUAL_TEMPERATURE, 0.0, 0.0);
		const gdouble burnt = part->lost + part->charred;
		Moments       fresh;
		Moments       coal;
		Moments       layer;
		gdouble       drunk;

		capacity = capacity > 0.0 && isfinite (capacity) ? capacity : 0.0;
		char_share = char_share >= 0.0 && char_share <= 1.0 ? char_share : 0.0;
		memset (&layer, 0, sizeof layer);
		_lrg_weight_solid_between (part->solid, MAX (from, burnt), to, &fresh);
		_lrg_moments_add (&layer, &fresh, real * part->squeezed);
		if (part->charred > 0.0)
		{
			_lrg_weight_solid_between (part->solid, MAX (from, part->lost), MIN (to, burnt), &coal);
			_lrg_moments_add (&layer, &coal, real * part->squeezed * char_share);
			fresh.volume += coal.volume;
		}
		layer.volume = fresh.volume * lrg_layers_get_share (part->layers, i);
		*out_dry += layer.m;
		drunk = CLAMP (left, 0.0, capacity * layer.m);
		left -= drunk;
		*out_capacity += capacity * layer.m;
		if (sums != NULL)
		{
			sums[i].volume = layer.volume;
			sums[i].mass = layer.m;
			sums[i].density = real;
			sums[i].capacity = capacity * layer.m;
		}
		if (layer.m > 0.0)
		{
			const gdouble volume = layer.volume;

			_lrg_moments_add (out, &layer, 1.0 + drunk / layer.m);
			out->volume += volume - volume * (1.0 + drunk / layer.m);
		}
		from = to;
	}
	/* what stands or lies on it: a thin skin */
	if (left > 0.0 || part->load > 0.0)
	{
		const gdouble thin = 1e-3 * MAX (_lrg_weight_solid_get_depth (part->solid), 1e-3);
		Moments       skin;

		_lrg_weight_solid_between (part->solid, part->lost, part->lost + thin, &skin);
		if (skin.m > 0.0)
		{
			skin.volume = 0.0;
			_lrg_moments_add (out, &skin, (MAX (left, 0.0) + part->load) / skin.m);
		}
	}
}

static void
work_out (Part *part)
{
	gdouble capacity;

	if (!part->dirty)
		return;
	part->dirty = FALSE;
	memset (&part->matter, 0, sizeof part->matter);
	part->dry = 0.0;
	if (part->layers == NULL)
	{
		_lrg_moments_from_mass (&part->matter, &part->item);
		part->dry = part->item.mass;
	}
	else if (part->solid != NULL)
	{
		sum_layers (part, &part->matter, &part->dry, &capacity, NULL);
		place (part, &part->matter);
	}
}

static void
find_room (Part *part)
{
	const gdouble zero[3] = { 0.0, -1.0, 0.0 };
	const gdouble wall = part->layers != NULL ? lrg_layers_get_wall (part->layers) : INFINITY;
	WeightCut     all;
	guint         i;

	if (part->room != NULL)
		return;
	part->room = g_array_new (FALSE, FALSE, sizeof (gdouble));
	part->room_volume = 0.0;
	part->height = NAN;
	if (part->solid == NULL || !isfinite (wall) || lrg_layers_get_n (part->layers) == 0 ||
	    !_lrg_weight_solid_cavity (part->solid, wall, part->room))
	{
		g_array_set_size (part->room, 0);
		return;
	}
	for (i = 0; i + 2u < part->room->len; i += 3u)
	{
		LrgMass point;
		guint   k;

		lrg_mass_init_point (&point, 1.0, &g_array_index (part->room, gdouble, i));
		lrg_mass_transform (&point, part->position, part->rotation);
		for (k = 0; k < 3; k++)
			g_array_index (part->room, gdouble, i + k) = point.center[k];
	}
	_lrg_weight_cut ((const gdouble *) (gpointer) part->room->data, part->room->len / 9u, zero, -INFINITY, &all);
	part->room_volume = MAX (all.inside.m, 0.0);
}

static gdouble
filling_density (const Part *part)
{
	const gdouble density = part->filling != NULL ? lrg_layers_ask (part->filling, 0, "density", USUAL_TEMPERATURE, 0.0, 0.0) : 0.0;

	return density > 0.0 && isfinite (density) ? density : 0.0;
}

gboolean
_lrg_weight_settle (LrgWeight     *self,
                    guint          part,
                    const gdouble *down,
                    gdouble       *height,
                    LrgMass       *mass,
                    WeightCut     *cut)
{
	Part   *p = get_part (self, part);
	gdouble density;

	if (p == NULL || p->filling == NULL || !(p->level > 0.0))
		return FALSE;
	find_room (p);
	density = filling_density (p);
	if (!(p->room_volume > 0.0) || !(density > 0.0))
		return FALSE;
	if (p->level >= 1.0)
	{
		_lrg_weight_cut ((const gdouble *) (gpointer) p->room->data, p->room->len / 9u, down, -INFINITY, cut);
		cut->area = 0.0;
	}
	else
		*height = _lrg_weight_fill ((const gdouble *) (gpointer) p->room->data, p->room->len / 9u, down, p->level * p->room_volume, *height, cut);
	_lrg_moments_to_mass (&cut->inside, mass);
	lrg_mass_scale (mass, density);
	return mass->mass > 0.0;
}

gboolean
_lrg_weight_part_moves (LrgWeight        *self,
                        guint             part,
                        LrgWeightFilling *out_kind,
                        gdouble          *out_rest_angle,
                        gdouble          *out_thickness)
{
	const Part *p = get_part (self, part);
	gdouble     angle;

	if (p == NULL || p->filling == NULL || p->kind == LRG_WEIGHT_FILLING_FIXED || !(p->level > 0.0) || p->level >= 1.0)
		return FALSE;
	angle = p->kind == LRG_WEIGHT_FILLING_LOOSE ? lrg_layers_ask (p->filling, 0, "rest-angle", USUAL_TEMPERATURE, 0.0, 0.0) : 0.0;
	*out_kind = p->kind;
	if (out_thickness != NULL)
	{
		/* m2/s; of what does not say it, water's */
		const gdouble thick = lrg_layers_ask (p->filling, 0, "viscosity", USUAL_TEMPERATURE, 0.0, 0.0) / filling_density (p);

		*out_thickness = thick > 0.0 && isfinite (thick) ? thick : 1.0e-6;
	}
	*out_rest_angle = isfinite (angle) ? CLAMP (angle, 0.0, 90.0) : NAN;
	return TRUE;
}

static void
settle (LrgWeight *self,
        guint      index)
{
	Part     *part = &g_array_index (self->parts, Part, index);
	LrgMass   mass;
	WeightCut cut;

	if (!part->fill_dirty)
		return;
	part->fill_dirty = FALSE;
	memset (&part->inside, 0, sizeof part->inside);
	if (_lrg_weight_settle (self, index, part->down, &part->height, &mass, &cut))
		_lrg_moments_from_mass (&part->inside, &mass);
}

/* a material file was changed while the game runs: everything is asked again */
static void
follow_materials (LrgWeight *self)
{
	const guint changes = _lrg_substance_get_changes ();
	guint       i;

	if (G_LIKELY (self->changes == changes))
		return;
	self->changes = changes;
	for (i = 0; i < self->parts->len; i++)
	{
		Part *part = &g_array_index (self->parts, Part, i);

		if (!part->used || part->layers == NULL)
			continue;
		part->dirty = TRUE;
		part->fill_dirty = TRUE;
	}
	self->dirty = TRUE;
	self->version++;
}

static void
work_out_all (LrgWeight *self)
{
	Moments sum;
	guint   i;

	follow_materials (self);
	if (!self->dirty)
		return;
	self->dirty = FALSE;
	memset (&sum, 0, sizeof sum);
	for (i = 0; i < self->parts->len; i++)
	{
		Part *part = &g_array_index (self->parts, Part, i);

		if (!part->used)
			continue;
		work_out (part);
		settle (self, i);
		_lrg_moments_add (&sum, &part->matter, 1.0);
		_lrg_moments_add (&sum, &part->inside, 1.0);
	}
	_lrg_moments_add (&sum, &self->gone, -1.0);
	_lrg_moments_to_mass (&sum, &self->total);
}

gboolean
lrg_weight_get_mass (LrgWeight *self,
                     LrgMass   *mass)
{
	g_return_val_if_fail (LRG_IS_WEIGHT (self) && mass != NULL, FALSE);
	work_out_all (self);
	*mass = self->total;
	return self->total.mass > 0.0;
}

gboolean
lrg_weight_get_part_mass (LrgWeight *self,
                          guint      part,
                          LrgMass   *mass)
{
	Part   *p;
	Moments sum;

	g_return_val_if_fail (LRG_IS_WEIGHT (self) && mass != NULL, FALSE);
	memset (mass, 0, sizeof *mass);
	p = get_part (self, part);
	if (p == NULL)
		return FALSE;
	work_out_all (self);
	sum = p->matter;
	_lrg_moments_add (&sum, &p->inside, 1.0);
	_lrg_moments_to_mass (&sum, mass);
	return mass->mass > 0.0;
}

guint
lrg_weight_get_version (LrgWeight *self)
{
	g_return_val_if_fail (LRG_IS_WEIGHT (self), 0);
	follow_materials (self);
	return self->version;
}

/* ==========================================================================
 * What it has been through
 * ========================================================================== */

static void
set_number (LrgWeight *self,
            Part      *part,
            gdouble   *field,
            gdouble    value)
{
	value = isfinite (value) ? MAX (value, 0.0) : 0.0;
	if (*field == value)
		return;
	*field = value;
	part->dirty = TRUE;
	self->dirty = TRUE;
	self->version++;
}

/* other faces round the same stuff */
static void
reshape (LrgWeight   *self,
         Part        *p,
         WeightSolid *solid)
{
	WeightSolid *old = p->solid;
	Moments      m;
	gdouble      before;
	gdouble      now;
	gdouble      capacity;
	gdouble      held = 0.0;

	work_out (p);
	before = p->dry;
	if (p->filling != NULL)
	{
		find_room (p);
		held = p->level * p->room_volume;
	}
	p->solid = solid;
	p->squeezed = 1.0;
	sum_layers (p, &m, &now, &capacity, NULL);
	/* from nothing nothing can be pressed together */
	if (before > 0.0 && now > 0.0)
		p->squeezed = before / now;
	_lrg_weight_solid_free (old);
	g_clear_pointer (&p->room, g_array_unref);
	if (p->filling != NULL)
	{
		/* as much is in it as was, as far as there still is room */
		find_room (p);
		p->level = p->room_volume > 0.0 ? CLAMP (held / p->room_volume, 0.0, 1.0) : 0.0;
	}
	touch (self, p);
}

void
lrg_weight_set_dented (LrgWeight    *self,
                       guint         part,
                       const gfloat *positions,
                       guint         n_floats,
                       const guint  *indices,
                       guint         n_indices)
{
	Part        *p;
	WeightSolid *solid;

	g_return_if_fail (LRG_IS_WEIGHT (self) && positions != NULL);
	p = get_part (self, part);
	if (p == NULL || p->layers == NULL)
		return;
	solid = _lrg_weight_solid_new_mesh (positions, n_floats / 3u, indices, n_indices);
	if (solid != NULL)
		reshape (self, p, solid);
}

gdouble
_lrg_weight_part_get_area (LrgWeight *self,
                           guint      part)
{
	const Part *p = get_part (self, part);

	return p != NULL && p->solid != NULL ? _lrg_weight_solid_get_area (p->solid) : 0.0;
}

void
_lrg_weight_set_dented_shape (LrgWeight       *self,
                              guint            part,
                              LrgPhysicsShape *shape)
{
	Part        *p = get_part (self, part);
	WeightSolid *solid = p != NULL && p->layers != NULL && shape != NULL ? _lrg_weight_solid_new_shape (shape) : NULL;

	if (solid != NULL)
		reshape (self, p, solid);
}

void
lrg_weight_set_water (LrgWeight *self,
                      guint      part,
                      gdouble    water)
{
	Part *p;

	g_return_if_fail (LRG_IS_WEIGHT (self));
	p = get_part (self, part);
	if (p != NULL && p->layers != NULL)
		set_number (self, p, &p->water, water);
}

gdouble
lrg_weight_get_water (LrgWeight *self,
                      guint      part)
{
	const Part *p;

	g_return_val_if_fail (LRG_IS_WEIGHT (self), 0.0);
	p = get_part (self, part);
	return p != NULL ? p->water : 0.0;
}

void
lrg_weight_set_wetness (LrgWeight *self,
                        guint      part,
                        gdouble    wetness)
{
	Part *p;

	g_return_if_fail (LRG_IS_WEIGHT (self));
	p = get_part (self, part);
	if (p == NULL || p->layers == NULL)
		return;
	follow_materials (self);
	work_out (p);
	set_number (self, p, &p->water, wetness * p->dry);
}

gdouble
lrg_weight_get_water_capacity (LrgWeight *self,
                               guint      part)
{
	const Part *p;
	Moments     m;
	gdouble     dry;
	gdouble     capacity = 0.0;

	g_return_val_if_fail (LRG_IS_WEIGHT (self), 0.0);
	p = get_part (self, part);
	if (p != NULL && p->layers != NULL && p->solid != NULL)
		sum_layers (p, &m, &dry, &capacity, NULL);
	return capacity;
}

void
lrg_weight_set_loss (LrgWeight *self,
                     guint      part,
                     gdouble    lost,
                     gdouble    charred)
{
	Part *p;

	g_return_if_fail (LRG_IS_WEIGHT (self));
	p = get_part (self, part);
	if (p == NULL || p->layers == NULL)
		return;
	set_number (self, p, &p->lost, lost);
	set_number (self, p, &p->charred, charred);
}

void
lrg_weight_set_load (LrgWeight *self,
                     guint      part,
                     gdouble    load)
{
	Part *p;

	g_return_if_fail (LRG_IS_WEIGHT (self));
	p = get_part (self, part);
	if (p != NULL && p->layers != NULL)
		set_number (self, p, &p->load, load);
}

gboolean
lrg_weight_take_away (LrgWeight     *self,
                      const LrgMass *piece)
{
	LrgMass rest;
	Moments m;

	g_return_val_if_fail (LRG_IS_WEIGHT (self) && piece != NULL, FALSE);
	if (!can_be_item (piece))
		return FALSE;
	lrg_weight_get_mass (self, &rest);
	if (!lrg_mass_subtract (&rest, piece))
		return FALSE;
	_lrg_moments_from_mass (&m, piece);
	_lrg_moments_add (&self->gone, &m, 1.0);
	touch (self, NULL);
	return TRUE;
}

/* ==========================================================================
 * Fillings
 * ========================================================================== */

void
lrg_weight_set_filling_layers (LrgWeight        *self,
                               guint             part,
                               LrgLayers        *substance,
                               gdouble           level,
                               LrgWeightFilling  kind)
{
	Part *p;

	g_return_if_fail (LRG_IS_WEIGHT (self));
	p = get_part (self, part);
	if (p == NULL || p->layers == NULL)
		return;
	if (substance != NULL)
		lrg_layers_ref (substance);
	g_clear_pointer (&p->filling, lrg_layers_unref);
	p->filling = substance;
	p->level = isfinite (level) && substance != NULL ? CLAMP (level, 0.0, 1.0) : 0.0;
	p->kind = kind;
	p->height = NAN;
	memcpy (p->down, self->down, sizeof p->down);
	p->fill_dirty = TRUE;
	touch (self, NULL);
}

void
lrg_weight_set_filling (LrgWeight        *self,
                        guint             part,
                        const gchar      *substance,
                        gdouble           level,
                        LrgWeightFilling  kind)
{
	g_autoptr(LrgLayers) layers = NULL;

	g_return_if_fail (LRG_IS_WEIGHT (self));
	if (substance != NULL && *substance != '\0')
	{
		layers = lrg_layers_new ();
		lrg_layers_add (layers, substance, LRG_LAYERS_REST, 1.0);
	}
	lrg_weight_set_filling_layers (self, part, layers, level, kind);
}

gdouble
lrg_weight_pour (LrgWeight *self,
                 guint      part,
                 gdouble    amount)
{
	Part   *p;
	gdouble full;
	gdouble before;

	g_return_val_if_fail (LRG_IS_WEIGHT (self), 0.0);
	p = get_part (self, part);
	if (p == NULL || p->filling == NULL || !isfinite (amount) || amount == 0.0)
		return 0.0;
	find_room (p);
	full = p->room_volume * filling_density (p);
	if (!(full > 0.0))
		return 0.0;
	before = p->level;
	p->level = CLAMP (before + amount / full, 0.0, 1.0);
	if (p->level == before)
		return 0.0;
	p->fill_dirty = TRUE;
	touch (self, NULL);
	return (p->level - before) * full;
}

gdouble
lrg_weight_get_room (LrgWeight *self,
                     guint      part)
{
	Part *p;

	g_return_val_if_fail (LRG_IS_WEIGHT (self), 0.0);
	p = get_part (self, part);
	if (p == NULL)
		return 0.0;
	find_room (p);
	return p->room_volume;
}

gdouble
lrg_weight_get_level (LrgWeight *self,
                      guint      part)
{
	const Part *p;

	g_return_val_if_fail (LRG_IS_WEIGHT (self), 0.0);
	p = get_part (self, part);
	return p != NULL ? p->level : 0.0;
}

gboolean
lrg_weight_get_filling (LrgWeight *self,
                        guint      part,
                        LrgMass   *mass)
{
	const Part *p;

	g_return_val_if_fail (LRG_IS_WEIGHT (self) && mass != NULL, FALSE);
	memset (mass, 0, sizeof *mass);
	p = get_part (self, part);
	if (p == NULL)
		return FALSE;
	work_out_all (self);
	_lrg_moments_to_mass (&p->inside, mass);
	return mass->mass > 0.0;
}

gboolean
lrg_weight_set_down (LrgWeight     *self,
                     const gdouble *down)
{
	gdouble  d[3];
	gdouble  length;
	gboolean moved = FALSE;
	guint    i;
	guint    k;

	g_return_val_if_fail (LRG_IS_WEIGHT (self) && down != NULL, FALSE);
	length = sqrt (down[0] * down[0] + down[1] * down[1] + down[2] * down[2]);
	if (!isfinite (length) || !(length > 0.0))
		return FALSE;
	for (k = 0; k < 3; k++)
		d[k] = down[k] / length;
	memcpy (self->down, d, sizeof d);
	for (i = 0; i < self->parts->len; i++)
	{
		Part            *part = &g_array_index (self->parts, Part, i);
		LrgWeightFilling kind;
		gdouble          rest;
		gdouble          dot;

		if (!part->used || !_lrg_weight_part_moves (self, i, &kind, &rest, NULL))
			continue;
		dot = d[0] * part->down[0] + d[1] * part->down[1] + d[2] * part->down[2];
		if (dot >= SAME_WAY)
			continue;
		if (kind == LRG_WEIGHT_FILLING_LOOSE)
		{
			/* it slides until it is no steeper than it stays */
			const gdouble angle = lrg_det_acos (CLAMP (dot, -1.0, 1.0));
			const gdouble keep = (isnan (rest) ? REST_ANGLE : rest) * G_PI / 180.0;
			const gdouble s = lrg_det_sin (angle);
			gdouble       n = 0.0;

			if (angle <= keep)
				continue;
			for (k = 0; k < 3; k++)
			{
				part->down[k] = s > 1e-6 ? (lrg_det_sin (keep) * part->down[k] + lrg_det_sin (angle - keep) * d[k]) / s : d[k];
				n += part->down[k] * part->down[k];
			}
			for (k = 0; k < 3; k++)
				part->down[k] /= sqrt (n);
		}
		else
			memcpy (part->down, d, sizeof d);
		part->fill_dirty = TRUE;
		moved = TRUE;
	}
	if (moved)
		touch (self, NULL);
	return moved;
}

/* ==========================================================================
 * Why
 * ========================================================================== */

static void
add_line (GPtrArray         *lines,
          LrgWeightLineKind  kind,
          guint              part,
          gchar             *text,
          gdouble            thickness,
          gdouble            volume,
          gdouble            density,
          gdouble            mass)
{
	LrgWeightLine *line = g_new0 (LrgWeightLine, 1);

	line->kind = kind;
	line->part = part;
	line->text = text;
	line->thickness = thickness;
	line->volume = volume;
	line->density = density;
	line->mass = mass;
	g_ptr_array_add (lines, line);
}

G_GNUC_PRINTF (3, 4) static void
warn (GPtrArray   *lines,
      guint        part,
      const gchar *format,
      ...)
{
	va_list args;

	va_start (args, format);
	add_line (lines, LRG_WEIGHT_LINE_WARNING, part, g_strdup_vprintf (format, args), 0.0, 0.0, 0.0, 0.0);
	va_end (args);
}

static void
explain_part (LrgWeight *self,
              guint      index,
              GPtrArray *lines)
{
	Part               *part = &g_array_index (self->parts, Part, index);
	const gchar        *name = part->name != NULL ? part->name : "it";
	const guint         n = part->layers != NULL ? lrg_layers_get_n (part->layers) : 0;
	g_autofree LayerSum *sums = g_new0 (LayerSum, n + 1u);
	Moments             all = part->matter;
	Moments             m;
	gdouble             dry = 0.0;
	gdouble             capacity = 0.0;
	gdouble             wall;
	gdouble             room;
	guint               i;

	_lrg_moments_add (&all, &part->inside, 1.0);
	add_line (lines, LRG_WEIGHT_LINE_PART, index, g_strdup (name), 0.0, all.volume, all.volume > 0.0 ? all.m / all.volume : 0.0, all.m);
	if (part->layers == NULL)
		return;
	if (part->solid == NULL)
	{
		warn (lines, index, "%s: its shape has no volume: a plane, a height field, or triangles that cannot be read", name);
		return;
	}
	wall = lrg_layers_get_wall (part->layers);
	sum_layers (part, &m, &dry, &capacity, sums);
	for (i = 0; i < n; i++)
	{
		add_line (lines, LRG_WEIGHT_LINE_LAYER, index, g_strdup (lrg_layers_get_name (part->layers, i)),
		          lrg_layers_get_thickness (part->layers, i), sums[i].volume, sums[i].density, sums[i].mass);
		if (!lrg_layers_is_known (part->layers, i))
			warn (lines, index, "%s: nobody knows what \"%s\" is", name, lrg_layers_get_name (part->layers, i));
		else if (!(sums[i].density > 0.0) && lrg_layers_get_share (part->layers, i) > 0.0)
			warn (lines, index, "%s: \"%s\" has no density", name, lrg_layers_get_name (part->layers, i));
		else if (sums[i].density > 23000.0)
			warn (lines, index, "%s: %.0f kg/m3 is more than any material weighs", name, sums[i].density);
		else if (!(sums[i].volume > 0.0) && _lrg_weight_solid_get_mesh (part->solid) != LRG_MASS_MESH_FLAT && !(part->lost > 0.0))
			warn (lines, index, "%s: no room is left for \"%s\"", name, lrg_layers_get_name (part->layers, i));
	}
	if (part->water > 0.0)
	{
		add_line (lines, LRG_WEIGHT_LINE_WATER, index, g_strdup ("water"), 0.0, part->water / WATER_DENSITY, WATER_DENSITY, part->water);
		if (part->water > capacity * (1.0 + 1e-6))
			warn (lines, index, "%s: %.3g kg of water are more than the %.3g kg it holds: the rest will run off", name, part->water, capacity);
	}
	if (part->load > 0.0)
		add_line (lines, LRG_WEIGHT_LINE_LOAD, index, g_strdup ("on its surface"), 0.0, 0.0, 0.0, part->load);
	if (part->filling != NULL && part->level > 0.0)
	{
		add_line (lines, LRG_WEIGHT_LINE_FILLING, index, g_strdup (lrg_layers_get_name (part->filling, 0)), 0.0,
		          part->inside.volume, filling_density (part), part->inside.m);
		if (!(part->room_volume > 0.0))
			warn (lines, index, "%s: there is no room in it for \"%s\": its last layer fills it", name, lrg_layers_get_name (part->filling, 0));
		else if (!(filling_density (part) > 0.0))
			warn (lines, index, "%s: nobody knows what \"%s\" weighs", name, lrg_layers_get_name (part->filling, 0));
	}

	switch (_lrg_weight_solid_get_mesh (part->solid))
	{
	case LRG_MASS_MESH_FLAT:
		if (!isfinite (wall))
			warn (lines, index, "%s: a shell without a thickness: it has no inside to fill; give each layer one", name);
		break;
	case LRG_MASS_MESH_CAPPED:
		if (!isfinite (wall))
			warn (lines, index, "%s: its mesh has holes; they were closed to find its volume", name);
		break;
	case LRG_MASS_MESH_INSIDE_OUT:
		warn (lines, index, "%s: the faces of its mesh look inwards", name);
		break;
	case LRG_MASS_MESH_CLOSED:
	default:
		break;
	}
	room = _lrg_weight_solid_get_depth (part->solid);
	if (isfinite (wall) && room > 0.0 && wall >= room)
		warn (lines, index, "%s: its wall of %.3g m is as thick as itself", name, wall);
	else if (isinf (wall) && all.volume > 0.1 && all.m > 1000.0)
		warn (lines, index, "%s: solid through and through it weighs %.3g t; if it is hollow, give its wall a thickness", name, all.m / 1000.0);
	{
		gdouble low[3];
		gdouble high[3];
		gdouble size;

		_lrg_weight_solid_get_box (part->solid, low, high);
		size = MAX (MAX (high[0] - low[0], high[1] - low[1]), high[2] - low[2]);
		if (size > 1000.0 || size < 1e-4)
			warn (lines, index, "%s: %.3g m across: is its size in metres?", name, size);
	}
}

GPtrArray *
lrg_weight_explain (LrgWeight *self)
{
	GPtrArray *lines = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_weight_line_free);
	guint      i;

	g_return_val_if_fail (LRG_IS_WEIGHT (self), lines);
	work_out_all (self);
	for (i = 0; i < self->parts->len; i++)
		if (g_array_index (self->parts, Part, i).used)
			explain_part (self, i, lines);
	if (self->gone.m > 0.0)
		add_line (lines, LRG_WEIGHT_LINE_GONE, LRG_WEIGHT_NO_PART, g_strdup ("broken off"), 0.0, -self->gone.volume, 0.0, -self->gone.m);
	return lines;
}

gchar *
lrg_weight_to_text (LrgWeight *self)
{
	g_autoptr(GPtrArray) lines = NULL;
	GString             *text = g_string_new (NULL);
	guint                i;

	g_return_val_if_fail (LRG_IS_WEIGHT (self), g_string_free (text, FALSE));
	lines = lrg_weight_explain (self);
	for (i = 0; i < lines->len; i++)
	{
		const LrgWeightLine *line = g_ptr_array_index (lines, i);

		if (line->kind == LRG_WEIGHT_LINE_WARNING)
		{
			g_string_append_printf (text, "  ! %s\n", line->text);
			continue;
		}
		g_string_append_printf (text, "%s%-24s %10.4g kg", line->kind == LRG_WEIGHT_LINE_PART ? "" : "  ", line->text, line->mass);
		if (line->volume > 0.0)
			g_string_append_printf (text, "  %.4g l", line->volume * 1000.0);
		if (line->density > 0.0)
			g_string_append_printf (text, " of %.4g kg/m3", line->density);
		if (line->thickness > 0.0 && isfinite (line->thickness))
			g_string_append_printf (text, ", %.4g mm thick", line->thickness * 1000.0);
		g_string_append_c (text, '\n');
	}
	g_string_append_printf (text, "%-24s %10.4g kg, %.4g N; balances at %.4g, %.4g, %.4g m\n", "all", self->total.mass,
	                        self->total.mass * 9.80665, self->total.center[0], self->total.center[1], self->total.center[2]);
	return g_string_free (text, FALSE);
}
