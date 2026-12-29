/* lrg-control-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The net has the truth: what a component is described as goes there at the next step, and
 * is read from there, so that a rollback brings it back too.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../world3d/lrg-entity3d.h"
#include "lrg-control-component-private.h"
#include "lrg-electric-part-private.h"

/* ==========================================================================
 * What all have in common
 * ========================================================================== */

typedef struct
{
	LrgControlNet  *net;          /* weak: which it is in */
	gchar          *name;         /* there, and what it was called last */
	LrgControlPart  is;           /* its texts are its own */
	gboolean        dirty;        /* the net does not know all of @is yet */
	gboolean        failed;       /* it cannot be in the net as it is */
} LrgControlPartComponentPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE (LrgControlPartComponent, lrg_control_part_component, LRG_TYPE_COMPONENT)

#define PRIV(self) ((LrgControlPartComponentPrivate *) lrg_control_part_component_get_instance_private (LRG_CONTROL_PART_COMPONENT (self)))

enum
{
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static gboolean
is_there (LrgControlPartComponentPrivate *priv,
          LrgControlPart                 *out)
{
	return priv->net != NULL && !priv->failed && lrg_control_net_get_part (priv->net, priv->name, out);
}

/* What it is now: the net knows, unless it was described anew since. */
static void
get_now (LrgControlPartComponent *self,
         LrgControlPart          *out)
{
	LrgControlPartComponentPrivate *priv = PRIV (self);

	if (priv->dirty || !is_there (priv, out))
		*out = priv->is;
}

/* Before a change of one thing: the others are as they are in the net. */
static LrgControlPart *
begin_change (LrgControlPartComponent *self)
{
	LrgControlPartComponentPrivate *priv = PRIV (self);
	LrgControlPart                  now;

	if (!priv->dirty && is_there (priv, &now))
	{
		if (now.inputs != priv->is.inputs)
			(void) g_set_str ((gchar **) &priv->is.inputs, now.inputs);
		if (now.needs != priv->is.needs)
			(void) g_set_str ((gchar **) &priv->is.needs, now.needs);
		now.inputs = priv->is.inputs;
		now.needs = priv->is.needs;
		priv->is = now;
	}
	priv->dirty = TRUE;
	_lrg_electric_part_note_change ();
	priv->failed = FALSE;
	return &priv->is;
}

static void
describe (LrgControlPartComponent *self,
          LrgControlPart          *out)
{
	LrgControlPartComponentClass *klass = LRG_CONTROL_PART_COMPONENT_GET_CLASS (self);

	*out = PRIV (self)->is;
	if (klass->describe != NULL)
		klass->describe (self, out);
}

/* What a sensor measures is a block of its own. */
static gchar *
name_raw (LrgControlPartComponent *self)
{
	return LRG_IS_SENSOR_COMPONENT (self) ? g_strconcat (PRIV (self)->name, ".raw", NULL) : NULL;
}

const gchar *
_lrg_control_part_get_name (LrgControlPartComponent *self)
{
	return PRIV (self)->name;
}

gboolean
_lrg_control_part_is_in (LrgControlPartComponent *self,
                         LrgControlNet           *net)
{
	LrgControlPartComponentPrivate *priv = PRIV (self);
	LrgControlPart                  part;

	return priv->net == net && (priv->failed || lrg_control_net_get_part (net, priv->name, &part));
}

void
_lrg_control_part_join (LrgControlPartComponent *self,
                        LrgControlNet           *net,
                        const gchar             *name)
{
	LrgControlPartComponentPrivate *priv = PRIV (self);
	g_autofree gchar               *raw = NULL;
	g_autoptr(GError)               error = NULL;
	LrgControlPart                  part;

	_lrg_control_part_leave (self);
	(void) g_set_str (&priv->name, name);
	g_set_weak_pointer (&priv->net, net);
	raw = name_raw (self);
	if (raw != NULL)
	{
		LrgControlPart measured;

		lrg_control_part_init (&measured, LRG_CONTROL_KIND_INPUT);
		priv->failed = !lrg_control_net_add (net, raw, &measured, &error);
	}
	if (!priv->failed)
	{
		describe (self, &part);
		priv->failed = !lrg_control_net_add (net, priv->name, &part, &error);
		if (priv->failed && raw != NULL)
			(void) lrg_control_net_remove (net, raw);
	}
	priv->dirty = FALSE;
	_lrg_electric_part_note_change ();
	if (priv->failed)
		g_warning ("%s: %s", G_OBJECT_TYPE_NAME (self), error->message);
}

void
_lrg_control_part_leave (LrgControlPartComponent *self)
{
	LrgControlPartComponentPrivate *priv = PRIV (self);
	g_autofree gchar               *raw = NULL;

	if (priv->net != NULL && !priv->failed)
	{
		const gboolean dirty = priv->dirty;

		/* what a loaded game or a script has made of it stays */
		(void) begin_change (self);
		priv->dirty = dirty;
		raw = name_raw (self);
		(void) lrg_control_net_remove (priv->net, priv->name);
		if (raw != NULL)
			(void) lrg_control_net_remove (priv->net, raw);
	}
	if (priv->net != NULL || priv->failed)
		_lrg_electric_part_note_change ();
	g_clear_weak_pointer (&priv->net);
	priv->failed = FALSE;
}

gboolean
_lrg_control_part_take_changed (LrgControlPartComponent *self)
{
	LrgControlPartComponentPrivate *priv = PRIV (self);
	g_autoptr(GError)               error = NULL;
	LrgControlPart                  part;

	if (!priv->dirty || priv->net == NULL)
		return FALSE;
	describe (self, &part);
	priv->dirty = FALSE;
	if (!lrg_control_net_change (priv->net, priv->name, &part, &error))
		g_warning ("%s: %s; it stays as it was", G_OBJECT_TYPE_NAME (self), error->message);
	return TRUE;
}

void
_lrg_control_part_forget_changed (LrgControlPartComponent *self)
{
	PRIV (self)->dirty = FALSE;
}

void
_lrg_control_part_emit (LrgControlPartComponent *self,
                        gdouble                  value)
{
	g_signal_emit (self, signals[SIGNAL_CHANGED], 0, value);
}

gdouble
lrg_control_part_component_get_value (LrgControlPartComponent *self)
{
	LrgControlPartComponentPrivate *priv;
	gdouble                         value = 0.0;

	g_return_val_if_fail (LRG_IS_CONTROL_PART_COMPONENT (self), 0.0);

	priv = PRIV (self);
	if (priv->net != NULL && !priv->failed)
		(void) lrg_control_net_get (priv->net, priv->name, &value);
	return value;
}

gboolean
lrg_control_part_component_is_on (LrgControlPartComponent *self)
{
	return lrg_control_part_component_get_value (self) >= 0.5;
}

static void
lrg_control_part_component_world_exited (LrgComponent *component,
                                         LrgWorld3D   *world)
{
	(void) world;
	_lrg_control_part_leave (LRG_CONTROL_PART_COMPONENT (component));
}

/* ----- Properties: numbers and names of the block ----- */

enum
{
	PROP_0,
	PROP_VALUE,
	PROP_BAND,
	PROP_NEEDS,
	PROP_LEAST,
	PROP_OWN
};

static void
part_get_property (GObject    *object,
                   guint       prop_id,
                   GValue     *value,
                   GParamSpec *pspec)
{
	LrgControlPart now;

	get_now (LRG_CONTROL_PART_COMPONENT (object), &now);
	switch (prop_id)
	{
	case PROP_VALUE: g_value_set_double (value, now.value); break;
	case PROP_BAND: g_value_set_double (value, now.band); break;
	case PROP_NEEDS: g_value_set_string (value, now.needs); break;
	case PROP_LEAST: g_value_set_double (value, now.least); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); break;
	}
}

static void
part_set_property (GObject      *object,
                   guint         prop_id,
                   const GValue *value,
                   GParamSpec   *pspec)
{
	LrgControlPart *is;

	if (prop_id < PROP_VALUE || prop_id > PROP_LEAST)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	is = begin_change (LRG_CONTROL_PART_COMPONENT (object));
	switch (prop_id)
	{
	case PROP_VALUE: is->value = g_value_get_double (value); break;
	case PROP_BAND: is->band = g_value_get_double (value); break;
	case PROP_NEEDS: (void) g_set_str ((gchar **) &is->needs, g_value_get_string (value)); break;
	case PROP_LEAST:
	default: is->least = g_value_get_double (value); break;
	}
}

static void
lrg_control_part_component_finalize (GObject *object)
{
	LrgControlPartComponentPrivate *priv = PRIV (object);

	/* what is left of it, when it never left its level */
	_lrg_control_part_leave (LRG_CONTROL_PART_COMPONENT (object));
	g_free (priv->name);
	g_free ((gchar *) priv->is.inputs);
	g_free ((gchar *) priv->is.needs);
	G_OBJECT_CLASS (lrg_control_part_component_parent_class)->finalize (object);
}

static void
lrg_control_part_component_class_init (LrgControlPartComponentClass *klass)
{
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = part_get_property;
	object_class->set_property = part_set_property;
	object_class->finalize = lrg_control_part_component_finalize;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_control_part_component_world_exited;

	/**
	 * LrgControlPartComponent:value:
	 *
	 * Of an input its number: 1 presses a button. Of a comparator or a sensor what it
	 * switches at.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, PROP_VALUE,
	                                 g_param_spec_double ("value", NULL, "What an input is, or what it switches at", -1e12, 1e12, 0.0, flags));
	/**
	 * LrgControlPartComponent:band:
	 *
	 * How far a comparator or a sensor has to go back before it switches again.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, PROP_BAND,
	                                 g_param_spec_double ("band", NULL, "How far back until it switches again", 0.0, 1e12, 0.0, flags));
	/**
	 * LrgControlPartComponent:needs:
	 *
	 * What has to be there for it to work, such as `Supply.share`: without it this is
	 * off and forgets.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, PROP_NEEDS,
	                                 g_param_spec_string ("needs", NULL, "What it does not work without", NULL, flags));
	/**
	 * LrgControlPartComponent:least:
	 *
	 * How much of that it needs.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, PROP_LEAST,
	                                 g_param_spec_double ("least", NULL, "How much of that it needs", -1e12, 1e12, 0.5, flags));

	/**
	 * LrgControlPartComponent::changed:
	 * @self: the part
	 * @value: its number now
	 *
	 * It went on or off, or counted. Anything may be changed in a handler.
	 *
	 * Since: 0.42
	 */
	signals[SIGNAL_CHANGED] = g_signal_new ("changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_DOUBLE);
}

static void
lrg_control_part_component_init (LrgControlPartComponent *self)
{
	lrg_control_part_init (&PRIV (self)->is, LRG_CONTROL_KIND_INPUT);
}

/* ==========================================================================
 * control3d
 * ========================================================================== */

struct _LrgControlComponent
{
	LrgControlPartComponent parent_instance;
};

G_DEFINE_FINAL_TYPE (LrgControlComponent, lrg_control_component, LRG_TYPE_CONTROL_PART_COMPONENT)

#define USUAL (-1.0)            /* seconds: what lrg_control_part_init() has for the kind */

enum
{
	CONTROL_KIND = PROP_OWN,
	CONTROL_INPUTS,
	CONTROL_SECONDS,
	CONTROL_SECONDS_OFF
};

static void
lrg_control_component_describe (LrgControlPartComponent *self,
                                LrgControlPart          *part)
{
	LrgControlPart usual;

	(void) self;
	lrg_control_part_init (&usual, part->kind);
	if (part->seconds < 0.0)
		part->seconds = usual.seconds;
	if (part->seconds_off < 0.0)
		part->seconds_off = usual.seconds_off;
}

static void
lrg_control_component_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgControlPart now;

	get_now (LRG_CONTROL_PART_COMPONENT (object), &now);
	switch (prop_id)
	{
	case CONTROL_KIND: g_value_set_enum (value, (gint) now.kind); break;
	case CONTROL_INPUTS: g_value_set_string (value, now.inputs); break;
	case CONTROL_SECONDS: g_value_set_double (value, now.seconds); break;
	case CONTROL_SECONDS_OFF: g_value_set_double (value, now.seconds_off); break;
	default: part_get_property (object, prop_id, value, pspec); break;
	}
}

static void
lrg_control_component_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgControlPartComponent *self = LRG_CONTROL_PART_COMPONENT (object);

	switch (prop_id)
	{
	case CONTROL_KIND: begin_change (self)->kind = (LrgControlKind) g_value_get_enum (value); break;
	case CONTROL_INPUTS:
		{
			LrgControlPart *is = begin_change (self);

			(void) g_set_str ((gchar **) &is->inputs, g_value_get_string (value));
			break;
		}
	case CONTROL_SECONDS: begin_change (self)->seconds = g_value_get_double (value); break;
	case CONTROL_SECONDS_OFF: begin_change (self)->seconds_off = g_value_get_double (value); break;
	default: part_set_property (object, prop_id, value, pspec); break;
	}
}

static void
lrg_control_component_class_init (LrgControlComponentClass *klass)
{
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_control_component_get_property;
	object_class->set_property = lrg_control_component_set_property;
	LRG_CONTROL_PART_COMPONENT_CLASS (klass)->describe = lrg_control_component_describe;

	/**
	 * LrgControlComponent:kind:
	 *
	 * What it does.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, CONTROL_KIND,
	                                 g_param_spec_enum ("kind", NULL, "What it does", LRG_TYPE_CONTROL_KIND, LRG_CONTROL_KIND_INPUT, flags));
	/**
	 * LrgControlComponent:inputs:
	 *
	 * What it asks: names with commas between, with an exclamation mark in front of one
	 * that is to be turned over.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, CONTROL_INPUTS,
	                                 g_param_spec_string ("inputs", NULL, "What it asks, with commas between", NULL, flags));
	/**
	 * LrgControlComponent:seconds:
	 *
	 * How long until a delay goes on, how long a pulse or a blink is on. Less than 0 is
	 * the usual 1 s.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, CONTROL_SECONDS,
	                                 g_param_spec_double ("seconds", NULL, "Until it is on, or how long; -1: the usual", -1.0, 1e12, USUAL, flags));
	/**
	 * LrgControlComponent:seconds-off:
	 *
	 * How long until a delay goes off, and how long a blink is off. Less than 0 is the
	 * usual: 0 for a delay and 1 s for a blink.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, CONTROL_SECONDS_OFF,
	                                 g_param_spec_double ("seconds-off", NULL, "Until it is off, or how long; -1: the usual", -1.0, 1e12, USUAL, flags));
}

static void
lrg_control_component_init (LrgControlComponent *self)
{
	PRIV (self)->is.seconds = USUAL;
	PRIV (self)->is.seconds_off = USUAL;
}

LrgControlComponent *
lrg_control_component_new (LrgControlKind  kind,
                           const gchar    *inputs)
{
	return g_object_new (LRG_TYPE_CONTROL_COMPONENT, "kind", kind, "inputs", inputs, NULL);
}

gboolean
lrg_control_component_set (LrgControlComponent *self,
                           gdouble              value)
{
	LrgControlPart now;

	g_return_val_if_fail (LRG_IS_CONTROL_COMPONENT (self), FALSE);

	get_now (LRG_CONTROL_PART_COMPONENT (self), &now);
	if (now.kind != LRG_CONTROL_KIND_INPUT || !isfinite (value) || fabs (value) > 1e12)
		return FALSE;
	g_object_set (self, "value", value, NULL);
	return TRUE;
}

/* ==========================================================================
 * sensor3d
 * ========================================================================== */

struct _LrgSensorComponent
{
	LrgControlPartComponent parent_instance;

	LrgSensorKind           senses;
	gboolean                below;
	gfloat                  range;
	gfloat                  angle;
	gchar                  *asks;         /* its block that has what is measured */
};

G_DEFINE_FINAL_TYPE (LrgSensorComponent, lrg_sensor_component, LRG_TYPE_CONTROL_PART_COMPONENT)

enum
{
	SENSOR_SENSES = PROP_OWN,
	SENSOR_BELOW,
	SENSOR_RANGE,
	SENSOR_ANGLE
};

GType
lrg_sensor_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SENSOR_KIND_LIGHT, "LRG_SENSOR_KIND_LIGHT", "light" },
			{ LRG_SENSOR_KIND_HEAT, "LRG_SENSOR_KIND_HEAT", "heat" },
			{ LRG_SENSOR_KIND_WATER, "LRG_SENSOR_KIND_WATER", "water" },
			{ LRG_SENSOR_KIND_MOTION, "LRG_SENSOR_KIND_MOTION", "motion" },
			{ LRG_SENSOR_KIND_WEIGHT, "LRG_SENSOR_KIND_WEIGHT", "weight" },
			{ LRG_SENSOR_KIND_PRESSURE, "LRG_SENSOR_KIND_PRESSURE", "pressure" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSensorKind", values));
	}
	return (GType) type;
}

static void
lrg_sensor_component_describe (LrgControlPartComponent *part,
                               LrgControlPart          *out)
{
	LrgSensorComponent *self = LRG_SENSOR_COMPONENT (part);

	g_free (self->asks);
	self->asks = name_raw (part);
	out->kind = self->below ? LRG_CONTROL_KIND_BELOW : LRG_CONTROL_KIND_ABOVE;
	out->inputs = self->asks;
}

static void
lrg_sensor_component_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgSensorComponent *self = LRG_SENSOR_COMPONENT (object);

	switch (prop_id)
	{
	case SENSOR_SENSES: g_value_set_enum (value, (gint) self->senses); break;
	case SENSOR_BELOW: g_value_set_boolean (value, self->below); break;
	case SENSOR_RANGE: g_value_set_float (value, self->range); break;
	case SENSOR_ANGLE: g_value_set_float (value, self->angle); break;
	default: part_get_property (object, prop_id, value, pspec); break;
	}
}

static void
lrg_sensor_component_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgSensorComponent *self = LRG_SENSOR_COMPONENT (object);

	switch (prop_id)
	{
	case SENSOR_SENSES: self->senses = (LrgSensorKind) g_value_get_enum (value); break;
	case SENSOR_BELOW:
		(void) begin_change (LRG_CONTROL_PART_COMPONENT (self));
		self->below = g_value_get_boolean (value);
		break;
	case SENSOR_RANGE: self->range = g_value_get_float (value); break;
	case SENSOR_ANGLE: self->angle = g_value_get_float (value); break;
	default: part_set_property (object, prop_id, value, pspec); break;
	}
}

static void
lrg_sensor_component_finalize (GObject *object)
{
	/* the parent asks for its name, not for this */
	g_clear_pointer (&LRG_SENSOR_COMPONENT (object)->asks, g_free);
	G_OBJECT_CLASS (lrg_sensor_component_parent_class)->finalize (object);
}

static void
lrg_sensor_component_class_init (LrgSensorComponentClass *klass)
{
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_sensor_component_get_property;
	object_class->set_property = lrg_sensor_component_set_property;
	object_class->finalize = lrg_sensor_component_finalize;
	LRG_CONTROL_PART_COMPONENT_CLASS (klass)->describe = lrg_sensor_component_describe;

	/**
	 * LrgSensorComponent:senses:
	 *
	 * What it measures.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, SENSOR_SENSES,
	                                 g_param_spec_enum ("senses", NULL, "What it measures", LRG_TYPE_SENSOR_KIND, LRG_SENSOR_KIND_LIGHT, flags));
	/**
	 * LrgSensorComponent:below:
	 *
	 * On from the value down and not up, as a lamp that comes on when it gets dark.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, SENSOR_BELOW,
	                                 g_param_spec_boolean ("below", NULL, "On from the value down, not up", FALSE, flags));
	/**
	 * LrgSensorComponent:range:
	 *
	 * How far one for motion sees, in metres.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, SENSOR_RANGE,
	                                 g_param_spec_float ("range", NULL, "Metres in which it sees motion", 0.0f, 1e4f, 12.0f, flags));
	/**
	 * LrgSensorComponent:angle:
	 *
	 * The whole angle one for motion sees, around where its entity faces.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, SENSOR_ANGLE,
	                                 g_param_spec_float ("angle", NULL, "Degrees in which it sees motion", 0.0f, 360.0f, 110.0f, flags));
}

static void
lrg_sensor_component_init (LrgSensorComponent *self)
{
	self->range = 12.0f;
	self->angle = 110.0f;
}

LrgSensorComponent *
lrg_sensor_component_new (LrgSensorKind senses,
                          gfloat        value)
{
	return g_object_new (LRG_TYPE_SENSOR_COMPONENT, "senses", senses, "value", (gdouble) value, NULL);
}

void
_lrg_sensor_put (LrgSensorComponent *self,
                 gdouble             now)
{
	LrgControlPartComponentPrivate *priv = PRIV (self);
	g_autofree gchar               *raw = name_raw (LRG_CONTROL_PART_COMPONENT (self));

	if (priv->net != NULL && !priv->failed)
		(void) lrg_control_net_set (priv->net, raw, now);
}

gdouble
lrg_sensor_component_measure (LrgSensorComponent *self)
{
	LrgControlPartComponentPrivate *priv;
	g_autofree gchar               *raw = NULL;
	LrgControlPart                  part;

	g_return_val_if_fail (LRG_IS_SENSOR_COMPONENT (self), 0.0);

	priv = PRIV (self);
	if (priv->net == NULL || priv->failed)
		return 0.0;
	raw = name_raw (LRG_CONTROL_PART_COMPONENT (self));
	return lrg_control_net_get_part (priv->net, raw, &part) ? part.value : 0.0;
}
