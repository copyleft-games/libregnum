/* lrg-tow-anchor-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * `tow-anchor3d`, see docs/modules/automotive/towing.org.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../save/lrg-save-context.h"
#include "lrg-tow-anchor-component.h"
#include "lrg-tow-gear-private.h"

#define STATE_VERSION 1

struct _LrgTowAnchorComponent
{
	LrgComponent parent_instance;

	LrgTowAnchorKind  kind;
	LrgGroundSoilKind soil;
	gfloat            size[5];     /* width, depth, thickness, height, mass; 0: what is usual */
	guint             pickets;
	LrgTowAnchor     *anchor;
	gboolean          bad;         /* there is none like that */
	TowGear           gear;        /* only what is for saving */
};

static void lrg_tow_anchor_component_saveable_init (LrgSaveableInterface *iface);
static void lrg_tow_anchor_component_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTowAnchorComponent, lrg_tow_anchor_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_tow_anchor_component_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_tow_anchor_component_stateful_init))

enum
{
	PROP_0,
	PROP_KIND,
	PROP_SOIL,
	PROP_WIDTH,
	PROP_DEPTH,
	PROP_THICKNESS,
	PROP_HEIGHT,
	PROP_MASS,
	PROP_PICKETS,
	PROP_STRENGTH,
	PROP_DRAGGED,
	PROP_OUT,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
forget (LrgTowAnchorComponent *self)
{
	g_clear_object (&self->anchor);
	self->bad = FALSE;
}

static gboolean
ensure (LrgTowAnchorComponent *self)
{
	g_autoptr(GError) error = NULL;
	LrgTowAnchorSpec  spec;
	gdouble          *is[5];
	guint             i;

	if (self->anchor != NULL || self->bad)
		return self->anchor != NULL;
	lrg_tow_anchor_spec_init (&spec, self->kind, self->soil);
	is[0] = &spec.width;
	is[1] = &spec.depth;
	is[2] = &spec.thickness;
	is[3] = &spec.height;
	is[4] = &spec.mass;
	for (i = 0; i < 5; i++)
		if (self->size[i] > 0.0f)
			*is[i] = (gdouble) self->size[i];
	if (self->pickets > 0)
		spec.pickets = self->pickets;
	self->anchor = lrg_tow_anchor_new (&spec, &error);
	self->bad = self->anchor == NULL;
	if (self->bad)
		g_warning ("tow-anchor3d: %s", error->message);
	return !self->bad;
}

LrgTowAnchor *
lrg_tow_anchor_component_get_anchor (LrgTowAnchorComponent *self)
{
	g_return_val_if_fail (LRG_IS_TOW_ANCHOR_COMPONENT (self), NULL);

	return ensure (self) ? self->anchor : NULL;
}

/* ==== saving ==== */

static void
lrg_tow_anchor_component_save_state (LrgSimStateful *stateful,
                                     LrgStateBuffer *buffer)
{
	LrgTowAnchorComponent *self = LRG_TOW_ANCHOR_COMPONENT (stateful);
	LrgEntity3D           *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const gboolean         there = ensure (self);
	gfloat                 at[3] = { 0.0f, 0.0f, 0.0f };
	guint                  k;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_boolean (buffer, there);
	if (entity != NULL)
		lrg_entity3d_get_position (entity, at);
	for (k = 0; k < 3; k++)
		lrg_state_buffer_write_float (buffer, at[k]);
	if (there)
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->anchor), buffer);
}

static gboolean
lrg_tow_anchor_component_load_state (LrgSimStateful  *stateful,
                                     LrgStateBuffer  *buffer,
                                     GError         **error)
{
	LrgTowAnchorComponent *self = LRG_TOW_ANCHOR_COMPONENT (stateful);
	LrgEntity3D           *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const guint32          version = lrg_state_buffer_read_uint32 (buffer);
	const gboolean         there = lrg_state_buffer_read_boolean (buffer);
	gfloat                 at[3];
	gboolean               fine = TRUE;
	guint                  k;

	for (k = 0; k < 3; k++)
	{
		at[k] = lrg_state_buffer_read_float (buffer);
		fine = fine && fabsf (at[k]) <= 1e7f;
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!fine || version != STATE_VERSION || there != ensure (self))
	{
		g_set_error_literal (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_STATE, "This is not the state of this anchor");
		return FALSE;
	}
	if (there && !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->anchor), buffer, error))
		return FALSE;
	if (entity != NULL)
		lrg_entity3d_set_position (entity, at);
	return TRUE;
}

static const gchar *
lrg_tow_anchor_component_get_state_id (LrgSimStateful *stateful)
{
	LrgTowAnchorComponent *self = LRG_TOW_ANCHOR_COMPONENT (stateful);

	return _lrg_make_save_id (LRG_COMPONENT (self), "tow-anchor", &self->gear.save_id);
}

static void
lrg_tow_anchor_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_tow_anchor_component_get_state_id;
	iface->save_state = lrg_tow_anchor_component_save_state;
	iface->load_state = lrg_tow_anchor_component_load_state;
}

static const gchar *
lrg_tow_anchor_component_get_save_id (LrgSaveable *saveable)
{
	return lrg_tow_anchor_component_get_state_id (LRG_SIM_STATEFUL (saveable));
}

static gboolean
lrg_tow_anchor_component_save (LrgSaveable     *saveable,
                               LrgSaveContext  *context,
                               GError         **error)
{
	(void) error;
	return _lrg_tow_gear_save (&LRG_TOW_ANCHOR_COMPONENT (saveable)->gear, LRG_SIM_STATEFUL (saveable), context);
}

static gboolean
lrg_tow_anchor_component_load (LrgSaveable     *saveable,
                               LrgSaveContext  *context,
                               GError         **error)
{
	(void) error;
	/* it hangs on nothing, so nothing has to be waited for */
	(void) _lrg_tow_gear_load (&LRG_TOW_ANCHOR_COMPONENT (saveable)->gear, context);
	_lrg_tow_gear_put_saved (&LRG_TOW_ANCHOR_COMPONENT (saveable)->gear, LRG_SIM_STATEFUL (saveable));
	return TRUE;
}

static void
lrg_tow_anchor_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_tow_anchor_component_get_save_id;
	iface->save = lrg_tow_anchor_component_save;
	iface->load = lrg_tow_anchor_component_load;
}

/* ==== the object ==== */

LrgTowAnchorComponent *
lrg_tow_anchor_component_new (void)
{
	return g_object_new (LRG_TYPE_TOW_ANCHOR_COMPONENT, NULL);
}

static void
lrg_tow_anchor_component_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgTowAnchorComponent *self = LRG_TOW_ANCHOR_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_KIND: g_value_set_enum (value, self->kind); break;
	case PROP_SOIL: g_value_set_enum (value, self->soil); break;
	case PROP_WIDTH: g_value_set_float (value, self->size[0]); break;
	case PROP_DEPTH: g_value_set_float (value, self->size[1]); break;
	case PROP_THICKNESS: g_value_set_float (value, self->size[2]); break;
	case PROP_HEIGHT: g_value_set_float (value, self->size[3]); break;
	case PROP_MASS: g_value_set_float (value, self->size[4]); break;
	case PROP_PICKETS: g_value_set_uint (value, self->pickets); break;
	case PROP_STRENGTH: g_value_set_float (value, ensure (self) ? (gfloat) MIN (lrg_tow_anchor_get_strength (self->anchor, 0.0), 1e30) : 0.0f); break;
	case PROP_DRAGGED: g_value_set_float (value, self->anchor != NULL ? (gfloat) lrg_tow_anchor_get_dragged (self->anchor) : 0.0f); break;
	case PROP_OUT: g_value_set_boolean (value, self->anchor != NULL && lrg_tow_anchor_is_out (self->anchor)); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_tow_anchor_component_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgTowAnchorComponent *self = LRG_TOW_ANCHOR_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_KIND: self->kind = (LrgTowAnchorKind) g_value_get_enum (value); forget (self); break;
	case PROP_SOIL: self->soil = (LrgGroundSoilKind) g_value_get_enum (value); forget (self); break;
	case PROP_WIDTH: self->size[0] = g_value_get_float (value); forget (self); break;
	case PROP_DEPTH: self->size[1] = g_value_get_float (value); forget (self); break;
	case PROP_THICKNESS: self->size[2] = g_value_get_float (value); forget (self); break;
	case PROP_HEIGHT: self->size[3] = g_value_get_float (value); forget (self); break;
	case PROP_MASS: self->size[4] = g_value_get_float (value); forget (self); break;
	case PROP_PICKETS: self->pickets = g_value_get_uint (value); forget (self); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_tow_anchor_component_finalize (GObject *object)
{
	LrgTowAnchorComponent *self = LRG_TOW_ANCHOR_COMPONENT (object);

	forget (self);
	_lrg_tow_gear_clear (&self->gear);
	G_OBJECT_CLASS (lrg_tow_anchor_component_parent_class)->finalize (object);
}

static void
lrg_tow_anchor_component_class_init (LrgTowAnchorComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS, shows = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_tow_anchor_component_finalize;
	object_class->get_property = lrg_tow_anchor_component_get_property;
	object_class->set_property = lrg_tow_anchor_component_set_property;

	/**
	 * LrgTowAnchorComponent:kind:
	 *
	 * What holds: `firm`, `tree`, `rock`, `pickets` or `deadman`, a log in a trench.
	 *
	 * Since: 0.49
	 */
	properties[PROP_KIND] = g_param_spec_enum ("kind", NULL, "What it is", LRG_TYPE_TOW_ANCHOR_KIND, LRG_TOW_ANCHOR_KIND_TREE, flags);

	/**
	 * LrgTowAnchorComponent:soil:
	 *
	 * The ground that it stands in or lies on.
	 *
	 * Since: 0.49
	 */
	properties[PROP_SOIL] = g_param_spec_enum ("soil", NULL, "What it stands in", LRG_TYPE_GROUND_SOIL_KIND, LRG_GROUND_SOIL_LOAM, flags);

	/**
	 * LrgTowAnchorComponent:width:
	 *
	 * m: the thickness of a tree's trunk, or the length of a buried log. 0: what is usual.
	 *
	 * Since: 0.49
	 */
	properties[PROP_WIDTH] = g_param_spec_float ("width", NULL, "m, 0: what is usual", 0.0f, 100.0f, 0.0f, flags);

	/**
	 * LrgTowAnchorComponent:depth:
	 *
	 * m that pickets are driven in, or that a log lies deep. 0: what is usual.
	 *
	 * Since: 0.49
	 */
	properties[PROP_DEPTH] = g_param_spec_float ("depth", NULL, "m in the ground, 0: what is usual", 0.0f, 20.0f, 0.0f, flags);

	/**
	 * LrgTowAnchorComponent:thickness:
	 *
	 * m that a buried log is thick. 0: what is usual.
	 *
	 * Since: 0.49
	 */
	properties[PROP_THICKNESS] = g_param_spec_float ("thickness", NULL, "m of a buried log, 0: what is usual", 0.0f, 10.0f, 0.0f, flags);

	/**
	 * LrgTowAnchorComponent:height:
	 *
	 * m over the ground at which the rope is tied to a tree: the lower, the more it bears. 0:
	 * what is usual.
	 *
	 * Since: 0.49
	 */
	properties[PROP_HEIGHT] = g_param_spec_float ("height", NULL, "m over the ground that the rope is at a tree, 0: what is usual", 0.0f, 20.0f, 0.0f, flags);

	/**
	 * LrgTowAnchorComponent:mass:
	 *
	 * kg of a rock. 0: what is usual.
	 *
	 * Since: 0.49
	 */
	properties[PROP_MASS] = g_param_spec_float ("mass", NULL, "kg of a rock, 0: what is usual", 0.0f, 1000000.0f, 0.0f, flags);

	/**
	 * LrgTowAnchorComponent:pickets:
	 *
	 * How many pickets stand in it. 0: what is usual.
	 *
	 * Since: 0.49
	 */
	properties[PROP_PICKETS] = g_param_spec_uint ("pickets", NULL, "How many, 0: what is usual", 0, 1000, 0, flags);

	/**
	 * LrgTowAnchorComponent:strength:
	 *
	 * N that it bears as it is now, by a rope that is level.
	 *
	 * Since: 0.49
	 */
	properties[PROP_STRENGTH] = g_param_spec_float ("strength", NULL, "N that it bears now, pulled level", 0.0f, G_MAXFLOAT, 0.0f, shows);

	/**
	 * LrgTowAnchorComponent:dragged:
	 *
	 * m that it gave way so far.
	 *
	 * Since: 0.49
	 */
	properties[PROP_DRAGGED] = g_param_spec_float ("dragged", NULL, "m that it gave way", 0.0f, G_MAXFLOAT, 0.0f, shows);

	/**
	 * LrgTowAnchorComponent:out:
	 *
	 * Whether it came out: it holds nothing any more. lrg_tow_anchor_reset() sets it anew.
	 *
	 * Since: 0.49
	 */
	properties[PROP_OUT] = g_param_spec_boolean ("out", NULL, "It came out", FALSE, shows);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_tow_anchor_component_init (LrgTowAnchorComponent *self)
{
	self->kind = LRG_TOW_ANCHOR_KIND_TREE;
	self->soil = LRG_GROUND_SOIL_LOAM;
}
