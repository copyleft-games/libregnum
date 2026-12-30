/* lrg-tow-anchor.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How much an anchor bears.
 *
 * Pickets and buried logs follow what the US Army measured, FM 5-125 "Rigging Techniques,
 * Procedures, and Applications", tables 4-1 and 4-2.  Both are for ordinary, loamy soil.
 * Other soils count by how they hold against a wall that is pushed into them (Rankine's
 * passive earth pressure, Kp g d z + 2 c sqrt (Kp)), compared with loam at the same depth.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-tow-anchor.h"

#define STATE_VERSION 1u
#define GRAVITY 9.80665
#define FOOT 0.3048
#define PSF 47.88026           /* Pa of a pound on a square foot */
#define POUND 4.4482216        /* N */

/* Pa by which wood of a green spruce breaks when it is bent: USDA Wood Handbook, table 5-3,
 * has 32 to 41 MPa for spruces */
#define WOOD 36e6
/* N m for each m3 of the trunk's breast width cubed that turn a spruce over in loam: pulling
 * tests find that uprooting takes less than breaking in most of them; how much is a guess */
#define ROOTS 2.0e6
/* of a rock on soil: a guess */
#define ROCK_FRICTION 0.6
/* the share of its depth that a picket or a log is dragged until nothing holds it, and rad
 * that a tree is tipped by: guesses */
#define TRAVEL 0.25
#define TIPS 0.35

struct _LrgTowAnchor
{
	GObject          parent_instance;
	LrgTowAnchorSpec spec;
	gdouble          dragged;
};

static void lrg_tow_anchor_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTowAnchor, lrg_tow_anchor, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_tow_anchor_stateful_init))
G_DEFINE_QUARK (lrg-towing-error-quark, lrg_towing_error)

GType
lrg_tow_anchor_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_TOW_ANCHOR_KIND_FIRM, "LRG_TOW_ANCHOR_KIND_FIRM", "firm" },
			{ LRG_TOW_ANCHOR_KIND_TREE, "LRG_TOW_ANCHOR_KIND_TREE", "tree" },
			{ LRG_TOW_ANCHOR_KIND_ROCK, "LRG_TOW_ANCHOR_KIND_ROCK", "rock" },
			{ LRG_TOW_ANCHOR_KIND_PICKETS, "LRG_TOW_ANCHOR_KIND_PICKETS", "pickets" },
			{ LRG_TOW_ANCHOR_KIND_DEADMAN, "LRG_TOW_ANCHOR_KIND_DEADMAN", "deadman" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgTowAnchorKind", values));
	}
	return type;
}

void
lrg_tow_anchor_spec_init (LrgTowAnchorSpec  *spec,
                          LrgTowAnchorKind   kind,
                          LrgGroundSoilKind  soil)
{
	g_return_if_fail (spec != NULL);

	memset (spec, 0, sizeof *spec);
	spec->kind = kind;
	lrg_ground_soil_init (&spec->soil, soil);
	spec->width = kind == LRG_TOW_ANCHOR_KIND_TREE ? 0.3 : 1.2;
	spec->depth = kind == LRG_TOW_ANCHOR_KIND_PICKETS ? 3.0 * FOOT : 1.0;
	spec->thickness = 0.25;
	spec->height = 0.3;
	spec->mass = 2000.0;
	spec->pickets = 2;
}

gboolean
lrg_tow_anchor_spec_check (const LrgTowAnchorSpec  *spec,
                           GError                 **error)
{
	const struct { const gchar *name; gdouble value, least, most; } bounds[] = {
		{ "kind", spec != NULL ? (gdouble) spec->kind : -1.0, 0.0, LRG_TOW_ANCHOR_KIND_DEADMAN },
		{ "width", spec != NULL ? spec->width : -1.0, 0.02, 20.0 },
		{ "depth", spec != NULL ? spec->depth : -1.0, 0.05, 20.0 },
		{ "thickness", spec != NULL ? spec->thickness : -1.0, 0.01, 10.0 },
		{ "height", spec != NULL ? spec->height : -1.0, 0.0, 10.0 },
		{ "mass", spec != NULL ? spec->mass : -1.0, 1.0, 1e7 },
		{ "pickets", spec != NULL ? (gdouble) spec->pickets : -1.0, 1.0, 6.0 },
	};
	guint i;

	g_return_val_if_fail (spec != NULL, FALSE);

	for (i = 0; i < G_N_ELEMENTS (bounds); i++)
		if (!(bounds[i].value >= bounds[i].least && bounds[i].value <= bounds[i].most))
		{
			g_set_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_VALUE, "%s of an anchor is %g, not within %g and %g",
			             bounds[i].name, bounds[i].value, bounds[i].least, bounds[i].most);
			return FALSE;
		}
	return lrg_ground_soil_check (&spec->soil, error);
}

/* Pa by which a soil holds against a wall at some depth, as Rankine has it */
static gdouble
get_passive (const LrgGroundSoil *soil,
             gdouble              depth)
{
	const gdouble t = lrg_det_tan (0.25 * G_PI + 0.5 * soil->angle);

	return t * t * soil->density * GRAVITY * depth + 2.0 * soil->cohesion * t;
}

/* how a soil holds beside that of the tables */
static gdouble
compare_soil (const LrgGroundSoil *soil,
              gdouble              depth)
{
	LrgGroundSoil loam;

	lrg_ground_soil_init (&loam, LRG_GROUND_SOIL_LOAM);
	return get_passive (soil, depth) / get_passive (&loam, depth);
}

/* FM 5-125, table 4-2: Pa on the face of a buried log by the depth of its middle in feet and
 * how far up it is pulled */
static gdouble
get_deadman (gdouble depth,
             gdouble rise)
{
	static const gdouble rises[5] = { 14.0, 18.5, 26.5, 45.0, 90.0 };
	static const gdouble table[5][5] = {
		/* 1:4, 1:3, 1:2, 1:1, straight up; 3 to 7 feet */
		{ 1500.0, 1450.0, 1300.0, 950.0, 600.0 },
		{ 2700.0, 2600.0, 2200.0, 1750.0, 1050.0 },
		{ 4100.0, 4000.0, 3600.0, 2800.0, 1700.0 },
		{ 6000.0, 5800.0, 5100.0, 3800.0, 2400.0 },
		{ 8400.0, 8000.0, 7000.0, 5100.0, 3200.0 },
	};
	const gdouble feet = CLAMP (depth / FOOT, 0.0, 7.0);
	const gdouble angle = CLAMP (rise * 180.0 / G_PI, rises[0], 90.0);
	gdouble       at[5], share;
	guint         i, k = 0;

	while (k < 3 && angle > rises[k + 1])
		k++;
	share = (angle - rises[k]) / (rises[k + 1] - rises[k]);
	for (i = 0; i < 5; i++)
		at[i] = PSF * (table[i][k] + share * (table[i][k + 1] - table[i][k]));
	/* less than 3 feet: by the square of the depth, which is how the table goes too */
	if (feet <= 3.0)
		return at[0] * feet * feet / 9.0;
	i = MIN ((guint) (feet - 3.0), 3u);
	return at[i] + (feet - 3.0 - i) * (at[i + 1] - at[i]);
}

gdouble
lrg_tow_anchor_spec_get_strength (const LrgTowAnchorSpec *spec,
                                  gdouble                 rise)
{
	/* FM 5-125, table 4-1: 1, 1-1, 2-1 and 3-2-1 pickets three feet deep in loam; four and
	 * five lie between them */
	static const gdouble pickets[6] = { 700.0, 1400.0, 2000.0, 2667.0, 3333.0, 4000.0 };

	g_return_val_if_fail (spec != NULL, 0.0);

	rise = isfinite (rise) ? CLAMP (rise, 0.0, 0.5 * G_PI) : 0.0;
	switch (spec->kind)
	{
	case LRG_TOW_ANCHOR_KIND_TREE:
	{
		const gdouble cube = spec->width * spec->width * spec->width;
		/* the roots let go, or the trunk breaks */
		const gdouble moment = MIN (ROOTS * compare_soil (&spec->soil, 0.6), WOOD * G_PI / 32.0) * cube;

		/* a rope at the very foot still tips it about its roots */
		return moment / MAX (spec->height, 0.2);
	}
	case LRG_TOW_ANCHOR_KIND_ROCK:
		/* pulled up, it is lighter on the ground too */
		return ROCK_FRICTION * spec->mass * GRAVITY / (lrg_det_cos (rise) + ROCK_FRICTION * lrg_det_sin (rise));
	case LRG_TOW_ANCHOR_KIND_PICKETS:
	{
		const gdouble deep = spec->depth / (3.0 * FOOT);

		/* deeper by the square, as earth pressure on a pole grows; up they are only held by
		 * what rubs, half of it is a guess */
		return POUND * pickets[CLAMP (spec->pickets, 1u, 6u) - 1] * deep * deep * compare_soil (&spec->soil, 0.5 * spec->depth) * (1.0 - 0.5 * lrg_det_sin (rise));
	}
	case LRG_TOW_ANCHOR_KIND_DEADMAN:
		return get_deadman (spec->depth, rise) * spec->width * spec->thickness * compare_soil (&spec->soil, spec->depth);
	case LRG_TOW_ANCHOR_KIND_FIRM:
	default:
		return G_MAXDOUBLE;
	}
}

gdouble
lrg_tow_anchor_spec_get_travel (const LrgTowAnchorSpec *spec)
{
	g_return_val_if_fail (spec != NULL, 0.0);

	switch (spec->kind)
	{
	case LRG_TOW_ANCHOR_KIND_TREE:
		return TIPS * MAX (spec->height + 0.5, 0.5);
	case LRG_TOW_ANCHOR_KIND_PICKETS:
	case LRG_TOW_ANCHOR_KIND_DEADMAN:
		return TRAVEL * spec->depth;
	case LRG_TOW_ANCHOR_KIND_FIRM:
	case LRG_TOW_ANCHOR_KIND_ROCK:
	default:
		return G_MAXDOUBLE;
	}
}

static void
lrg_tow_anchor_class_init (LrgTowAnchorClass *klass)
{
	(void) klass;
}

static void
lrg_tow_anchor_init (LrgTowAnchor *self)
{
	lrg_tow_anchor_spec_init (&self->spec, LRG_TOW_ANCHOR_KIND_FIRM, LRG_GROUND_SOIL_LOAM);
}

LrgTowAnchor *
lrg_tow_anchor_new (const LrgTowAnchorSpec  *spec,
                    GError                 **error)
{
	LrgTowAnchor *self;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_tow_anchor_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_TOW_ANCHOR, NULL);
	self->spec = *spec;
	return self;
}

void
lrg_tow_anchor_get_spec (LrgTowAnchor     *self,
                         LrgTowAnchorSpec *out)
{
	g_return_if_fail (LRG_IS_TOW_ANCHOR (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

gdouble
lrg_tow_anchor_get_strength (LrgTowAnchor *self,
                             gdouble       rise)
{
	gdouble travel;

	g_return_val_if_fail (LRG_IS_TOW_ANCHOR (self), 0.0);

	travel = lrg_tow_anchor_spec_get_travel (&self->spec);
	if (travel >= G_MAXDOUBLE)
		return lrg_tow_anchor_spec_get_strength (&self->spec, rise);
	return lrg_tow_anchor_spec_get_strength (&self->spec, rise) * MAX (1.0 - self->dragged / travel, 0.0);
}

gboolean
lrg_tow_anchor_drag (LrgTowAnchor *self,
                     gdouble       way)
{
	const gboolean was = lrg_tow_anchor_is_out (self);

	g_return_val_if_fail (LRG_IS_TOW_ANCHOR (self), FALSE);

	if (self->spec.kind == LRG_TOW_ANCHOR_KIND_FIRM || !(way > 0.0) || !isfinite (way))
		return FALSE;
	self->dragged = MIN (self->dragged + way, 1e6);
	return !was && lrg_tow_anchor_is_out (self);
}

gdouble
lrg_tow_anchor_get_dragged (LrgTowAnchor *self)
{
	g_return_val_if_fail (LRG_IS_TOW_ANCHOR (self), 0.0);

	return self->dragged;
}

gboolean
lrg_tow_anchor_is_out (LrgTowAnchor *self)
{
	g_return_val_if_fail (LRG_IS_TOW_ANCHOR (self), FALSE);

	return self->dragged >= lrg_tow_anchor_spec_get_travel (&self->spec);
}

void
lrg_tow_anchor_reset (LrgTowAnchor *self)
{
	g_return_if_fail (LRG_IS_TOW_ANCHOR (self));

	self->dragged = 0.0;
}

static const gchar *
lrg_tow_anchor_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "tow-anchor";
}

static void
lrg_tow_anchor_save_state (LrgSimStateful *stateful,
                           LrgStateBuffer *buffer)
{
	LrgTowAnchor *self = LRG_TOW_ANCHOR (stateful);

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, (guint32) self->spec.kind);
	lrg_state_buffer_write_double (buffer, self->dragged);
}

static gboolean
lrg_tow_anchor_load_state (LrgSimStateful  *stateful,
                           LrgStateBuffer  *buffer,
                           GError         **error)
{
	LrgTowAnchor *self = LRG_TOW_ANCHOR (stateful);
	const guint32 version = lrg_state_buffer_read_uint32 (buffer);
	const guint32 kind = lrg_state_buffer_read_uint32 (buffer);
	const gdouble dragged = lrg_state_buffer_read_double (buffer);

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || kind != (guint32) self->spec.kind || !(dragged >= 0.0 && dragged <= 1e6) ||
	    (self->spec.kind == LRG_TOW_ANCHOR_KIND_FIRM && dragged != 0.0))
	{
		g_set_error_literal (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_STATE, "This is not the state of this anchor");
		return FALSE;
	}
	self->dragged = dragged;
	return TRUE;
}

static void
lrg_tow_anchor_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_tow_anchor_get_state_id;
	iface->save_state = lrg_tow_anchor_save_state;
	iface->load_state = lrg_tow_anchor_load_state;
}
