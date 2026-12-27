/* lrg-electric-part.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The electric things of a level.  Each has an LrgWiringPart to describe it.  While
 * the level runs what it is is in the wiring, and properties are read from there: a
 * game that was loaded changes them.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../lrg-log.h"
#include "../modelling/lrg-mesh-profile.h"
#include "../scene/lrg-mesh-data.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-electric-part-private.h"

typedef struct
{
	LrgWiringPart is;             /* its texts are owned */
	LrgWiring    *wiring;         /* weak */
	guint         id;
	gchar        *name;
	gboolean      failed;         /* cannot be in it as it is */
	gboolean      plugged;        /* from or to was set: a path in them is yet to be looked up */
	gboolean      has_kept;
	LrgWiringKept kept;           /* from when it last was in one */
} LrgElectricPartComponentPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE (LrgElectricPartComponent, lrg_electric_part_component, LRG_TYPE_COMPONENT)

#define PRIV(self) ((LrgElectricPartComponentPrivate *) lrg_electric_part_component_get_instance_private (LRG_ELECTRIC_PART_COMPONENT (self)))

enum
{
	SIGNAL_OPENED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ==========================================================================
 * Properties, by a table
 * ========================================================================== */

typedef enum { AS_FLOAT, AS_UINT, AS_BOOL, AS_TEXT, AS_CURVE, AS_CLOSED } As;

typedef struct
{
	ElectricProps bit;            /* 0: all have it */
	const gchar  *name;
	const gchar  *blurb;
	As            as;
	gsize         offset;
	gfloat        least;
	gfloat        most;
} Row;

#define AT(field) G_STRUCT_OFFSET (LrgWiringPart, field)

static const Row rows[] = {
	{ 0, "from", "What feeds it", AS_TEXT, AT (from), 0, 0 },
	{ 0, "to", "What it leads to", AS_TEXT, AT (to), 0, 0 },
	{ ELECTRIC_CLOSED, "closed", "Current may go through", AS_CLOSED, AT (open), 0, 0 },
	{ ELECTRIC_VOLTS, "volts", "V", AS_FLOAT, AT (volts), 0.0f, 1e6f },
	{ ELECTRIC_OHMS, "ohms", "Of its inside or its contacts", AS_FLOAT, AT (ohms), 0.0f, 1e6f },
	{ ELECTRIC_HERTZ, "hertz", "0 for direct current", AS_FLOAT, AT (hertz), 0.0f, 1e5f },
	{ ELECTRIC_AMPS, "amps", "A it is made for", AS_FLOAT, AT (amps), 0.0f, 1e6f },
	{ ELECTRIC_CURVE, "curve", "How fast it opens", AS_CURVE, AT (curve), 0, 0 },
	{ ELECTRIC_WATTS, "watts", "W", AS_FLOAT, AT (watts), 0.0f, 1e9f },
	{ ELECTRIC_POWER_FACTOR, "power-factor", "Watts by volts and amperes", AS_FLOAT, AT (power_factor), 0.01f, 1.0f },
	{ ELECTRIC_RATIO, "ratio", "Volts behind it for each before it", AS_FLOAT, AT (ratio), 1e-6f, 1e6f },
	{ ELECTRIC_WATT_HOURS, "watt-hours", "Wh it holds when full", AS_FLOAT, AT (watt_hours), 1e-6f, 1e9f },
	{ ELECTRIC_LEVEL, "level", "How full it is, 0 to 1", AS_FLOAT, AT (level), 0.0f, 1.0f },
	{ ELECTRIC_LENGTH, "length", "Metres, 0: the way it goes", AS_FLOAT, AT (length), 0.0f, 1e6f },
	{ ELECTRIC_AREA, "area", "mm2 of each conductor", AS_FLOAT, AT (area), 1e-3f, 1e5f },
	{ ELECTRIC_CORES, "cores", "1 live, 2 with neutral, 3 with earth", AS_UINT, AT (cores), 1, 3 },
	{ ELECTRIC_STUFF, "conductor", "Substance of its conductors", AS_TEXT, AT (conductor), 0, 0 },
	{ ELECTRIC_STUFF, "insulation", "Substance around them, empty: bare", AS_TEXT, AT (insulation), 0, 0 },
	{ ELECTRIC_COOLING, "cooling", "By that on a wall; 0.55 inside one", AS_FLOAT, AT (cooling), 1e-3f, 1e3f },
	{ ELECTRIC_EARTHED, "earthed", "There is an electrode in the ground here", AS_BOOL, AT (earthed), 0, 0 },
	{ ELECTRIC_EARTHED, "earth-ohms", "Of that", AS_FLOAT, AT (earth_ohms), 0.0f, 1e9f }
};

#undef AT

G_STATIC_ASSERT (G_N_ELEMENTS (rows) < ELECTRIC_OWN_PROPS);

/* How it is now: the wiring knows. */
static void
get_now (LrgElectricPartComponent *self,
         LrgWiringPart            *out)
{
	LrgElectricPartComponentPrivate *priv = PRIV (self);
	LrgWiringPart                    there;

	*out = priv->is;
	if (priv->wiring == NULL || !lrg_wiring_get (priv->wiring, priv->id, &there))
		return;
	out->from = there.from;
	out->to = there.to;
	out->open = there.open;
	out->level = there.level;
	if (there.kind == LRG_WIRING_KIND_SOURCE)
		out->volts = there.volts;
	if (there.kind == LRG_WIRING_KIND_LOAD || there.kind == LRG_WIRING_KIND_HEATER)
		out->watts = there.watts;
}

void
_lrg_electric_part_get_property (GObject    *object,
                       guint       prop_id,
                       GValue     *value,
                       GParamSpec *pspec)
{
	const Row     *row = &rows[prop_id - 1];
	LrgWiringPart  now;
	gconstpointer  at;

	if (prop_id == 0 || prop_id > G_N_ELEMENTS (rows))
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	get_now (LRG_ELECTRIC_PART_COMPONENT (object), &now);
	at = G_STRUCT_MEMBER_P (&now, row->offset);
	switch (row->as)
	{
	case AS_FLOAT: g_value_set_float (value, (gfloat) *(const gdouble *) at); break;
	case AS_UINT: g_value_set_uint (value, *(const guint *) at); break;
	case AS_BOOL: g_value_set_boolean (value, *(const gboolean *) at); break;
	case AS_TEXT: g_value_set_string (value, *(const gchar *const *) at); break;
	case AS_CURVE: g_value_set_enum (value, (gint) now.curve); break;
	case AS_CLOSED:
	default: g_value_set_boolean (value, !now.open); break;
	}
}

void
_lrg_electric_part_set_property (GObject      *object,
                       guint         prop_id,
                       const GValue *value,
                       GParamSpec   *pspec)
{
	LrgElectricPartComponent        *self = LRG_ELECTRIC_PART_COMPONENT (object);
	LrgElectricPartComponentPrivate *priv = PRIV (self);
	const Row                       *row = &rows[prop_id - 1];
	gpointer                         at;

	if (prop_id == 0 || prop_id > G_N_ELEMENTS (rows))
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	at = G_STRUCT_MEMBER_P (&priv->is, row->offset);
	if (row->bit == ELECTRIC_CLOSED)
	{
		(void) lrg_electric_part_component_set_closed (self, g_value_get_boolean (value));
		return;
	}
	if (row->bit == 0)
	{
		/* plugged in elsewhere; the wiring does that by itself */
		LrgWiringPart now;

		get_now (self, &now);
		priv->failed = FALSE;
		priv->plugged = TRUE;
		if (priv->wiring != NULL && priv->id != 0)
			(void) lrg_wiring_join (priv->wiring, priv->id, prop_id == 1 ? g_value_get_string (value) : now.from,
			                        prop_id == 2 ? g_value_get_string (value) : now.to);
	}
	switch (row->as)
	{
	case AS_FLOAT:
		{
			const gdouble number = g_value_get_float (value);

			if (!isfinite (number))
				return;
			*(gdouble *) at = number;
			if (priv->wiring != NULL && ((row->bit == ELECTRIC_VOLTS && lrg_wiring_set_volts (priv->wiring, priv->id, number)) ||
			                             (row->bit == ELECTRIC_WATTS && lrg_wiring_set_watts (priv->wiring, priv->id, number))))
				return;
			_lrg_electric_part_changed (self);
			if (row->bit == ELECTRIC_LEVEL)
				priv->kept.now.level = number;
			return;
		}
	case AS_UINT: *(guint *) at = g_value_get_uint (value); break;
	case AS_BOOL: *(gboolean *) at = g_value_get_boolean (value); break;
	case AS_TEXT:
		g_free (*(gchar **) at);
		*(gchar **) at = g_value_dup_string (value);
		if (row->bit == 0)
			return;
		break;
	case AS_CURVE: priv->is.curve = (LrgCircuitCurve) g_value_get_enum (value); break;
	case AS_CLOSED:
	default: break;
	}
	_lrg_electric_part_changed (self);
}

static void
install_row (GObjectClass        *klass,
             guint                i,
             const LrgWiringPart *first)
{
	const Row        *row = &rows[i];
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	gconstpointer     at = first != NULL ? G_STRUCT_MEMBER_P (first, row->offset) : NULL;
	GParamSpec       *spec;

	switch (row->as)
	{
	case AS_FLOAT: spec = g_param_spec_float (row->name, NULL, row->blurb, row->least, row->most, (gfloat) *(const gdouble *) at, flags); break;
	case AS_UINT: spec = g_param_spec_uint (row->name, NULL, row->blurb, (guint) row->least, (guint) row->most, *(const guint *) at, flags); break;
	case AS_BOOL: spec = g_param_spec_boolean (row->name, NULL, row->blurb, *(const gboolean *) at, flags); break;
	case AS_TEXT: spec = g_param_spec_string (row->name, NULL, row->blurb, at != NULL ? *(const gchar *const *) at : NULL, flags); break;
	case AS_CURVE: spec = g_param_spec_enum (row->name, NULL, row->blurb, LRG_TYPE_CIRCUIT_CURVE, (gint) first->curve, flags); break;
	case AS_CLOSED:
	default: spec = g_param_spec_boolean (row->name, NULL, row->blurb, TRUE, flags); break;
	}
	g_object_class_install_property (klass, i + 1, spec);
}

void
_lrg_electric_part_install (GObjectClass  *klass,
                            LrgWiringKind  kind,
                            ElectricProps  which)
{
	LrgWiringPart first;
	guint         i;

	lrg_wiring_part_init (&first, kind);
	if (which & ELECTRIC_LENGTH)
		first.length = 0.0;
	klass->get_property = _lrg_electric_part_get_property;
	klass->set_property = _lrg_electric_part_set_property;
	for (i = 0; i < G_N_ELEMENTS (rows); i++)
		if (rows[i].bit & which)
			install_row (klass, i, &first);
}

void
_lrg_electric_part_begin (LrgElectricPartComponent *self,
                          LrgWiringKind             kind)
{
	LrgElectricPartComponentPrivate *priv = PRIV (self);

	lrg_wiring_part_init (&priv->is, kind);
	priv->is.conductor = g_strdup (priv->is.conductor);
	priv->is.insulation = g_strdup (priv->is.insulation);
}

LrgWiringPart *
_lrg_electric_part_get_part (LrgElectricPartComponent *self)
{
	return &PRIV (self)->is;
}

/* ==========================================================================
 * Being in a wiring
 * ========================================================================== */

gboolean
_lrg_electric_part_is_in (LrgElectricPartComponent *self,
                          LrgWiring                *wiring)
{
	LrgElectricPartComponentPrivate *priv = PRIV (self);

	return priv->wiring == wiring && (priv->failed || lrg_wiring_get_name (wiring, priv->id) != NULL);
}

void
_lrg_electric_part_join (LrgElectricPartComponent *self,
                         LrgWiring                *wiring,
                         const gchar              *name)
{
	LrgElectricPartComponentPrivate *priv = PRIV (self);
	LrgElectricPartComponentClass   *klass = LRG_ELECTRIC_PART_COMPONENT_GET_CLASS (self);
	LrgWiringPart                    part = priv->is;
	g_autoptr(GError)                error = NULL;

	_lrg_electric_part_leave (self);
	if (klass->describe != NULL)
		klass->describe (self, &part);
	priv->id = lrg_wiring_add (wiring, name, &part, &error);
	priv->failed = priv->id == 0;
	g_set_weak_pointer (&priv->wiring, wiring);
	if (name != priv->name)
	{
		g_free (priv->name);
		priv->name = g_strdup (name);
	}
	if (priv->failed)
	{
		g_warning ("%s: %s", G_OBJECT_TYPE_NAME (self), error->message);
		return;
	}
	if (priv->has_kept)
		_lrg_wiring_put_back (wiring, priv->id, &priv->kept);
	if (klass->joined != NULL)
		klass->joined (self, wiring);
}

void
_lrg_electric_part_leave (LrgElectricPartComponent *self)
{
	LrgElectricPartComponentPrivate *priv = PRIV (self);
	LrgElectricPartComponentClass   *klass = LRG_ELECTRIC_PART_COMPONENT_GET_CLASS (self);

	if (priv->wiring != NULL && priv->id != 0)
	{
		g_autoptr(LrgWiring) wiring = g_object_ref (priv->wiring);
		LrgWiringPart        now;

		/* what a loaded game or a script has made of it stays */
		get_now (self, &now);
		if (now.from != priv->is.from)
			g_set_str ((gchar **) &priv->is.from, now.from);
		if (now.to != priv->is.to)
			g_set_str ((gchar **) &priv->is.to, now.to);
		priv->is.volts = now.volts;
		priv->is.watts = now.watts;
		if (klass->leaves != NULL)
			klass->leaves (self, wiring);
		priv->has_kept = _lrg_wiring_keep (wiring, priv->id, &priv->kept);
		(void) lrg_wiring_remove (wiring, priv->id);
	}
	g_clear_weak_pointer (&priv->wiring);
	priv->id = 0;
	priv->failed = FALSE;
}

void
_lrg_electric_part_changed (LrgElectricPartComponent *self)
{
	_lrg_electric_part_leave (self);
}

void
_lrg_electric_part_refind (LrgElectricPartComponent *self)
{
	LrgElectricPartComponentPrivate *priv = PRIV (self);

	if (priv->wiring == NULL || priv->name == NULL)
		return;
	priv->id = lrg_wiring_find (priv->wiring, priv->name);
	priv->failed = FALSE;
}

gboolean
_lrg_electric_part_take_plugged (LrgElectricPartComponent *self)
{
	const gboolean plugged = PRIV (self)->plugged;

	PRIV (self)->plugged = FALSE;
	return plugged;
}

const gchar *
_lrg_electric_part_get_name (LrgElectricPartComponent *self)
{
	return PRIV (self)->name;
}

void
_lrg_electric_part_opened (LrgElectricPartComponent *self,
                           const gchar              *name)
{
	g_signal_emit (self, signals[SIGNAL_OPENED], 0, name);
}

LrgEntity3D *
_lrg_electric_part_find_end (LrgElectricPartComponent *self,
                             const gchar              *name)
{
	LrgWorld3D       *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	g_autofree gchar *text = g_strdup (name);
	gchar            *cut;
	guint             i;

	if (world == NULL || text == NULL || *text == '\0')
		return NULL;
	/* as it is, without the side, and without the part of a file */
	for (i = 0; i < 3; i++)
	{
		LrgEntity3D *entity = lrg_world3d_find_by_name (world, text);

		if (entity == NULL)
			entity = lrg_world3d_find_by_path (world, text);
		if (entity == NULL)
			entity = lrg_world3d_find_by_guid (world, text);
		if (entity != NULL)
			return entity;
		cut = i == 0 ? strrchr (text, '.') : strrchr (text, '/');
		if (cut != NULL && (i > 0 || strcmp (cut, ".in") == 0 || strcmp (cut, ".out") == 0))
			*cut = '\0';
	}
	return NULL;
}

/* ==========================================================================
 * For games
 * ========================================================================== */

LrgWiring *
lrg_electric_part_component_get_wiring (LrgElectricPartComponent *self)
{
	g_return_val_if_fail (LRG_IS_ELECTRIC_PART_COMPONENT (self), NULL);
	return PRIV (self)->wiring;
}

guint
lrg_electric_part_component_get_id (LrgElectricPartComponent *self)
{
	g_return_val_if_fail (LRG_IS_ELECTRIC_PART_COMPONENT (self), 0);
	return PRIV (self)->wiring != NULL ? PRIV (self)->id : 0;
}

gboolean
lrg_electric_part_component_read (LrgElectricPartComponent *self,
                                  LrgWiringReading         *reading)
{
	LrgElectricPartComponentPrivate *priv;

	g_return_val_if_fail (LRG_IS_ELECTRIC_PART_COMPONENT (self), FALSE);
	g_return_val_if_fail (reading != NULL, FALSE);

	priv = PRIV (self);
	memset (reading, 0, sizeof *reading);
	return priv->wiring != NULL && lrg_wiring_read (priv->wiring, priv->id, reading);
}

gboolean
lrg_electric_part_component_set_closed (LrgElectricPartComponent *self,
                                        gboolean                  closed)
{
	LrgElectricPartComponentPrivate *priv;

	g_return_val_if_fail (LRG_IS_ELECTRIC_PART_COMPONENT (self), FALSE);

	priv = PRIV (self);
	if (priv->is.kind == LRG_WIRING_KIND_JUNCTION)
		return FALSE;
	if (priv->wiring != NULL && priv->id != 0)
	{
		if (!lrg_wiring_set_closed (priv->wiring, priv->id, closed))
			return FALSE;
	}
	else if (priv->has_kept)
	{
		if (priv->kept.now.broken)
			return FALSE;
		priv->kept.now.closed = closed;
	}
	priv->is.open = !closed;
	return TRUE;
}

gboolean
lrg_electric_part_component_get_closed (LrgElectricPartComponent *self)
{
	LrgWiringPart now;

	g_return_val_if_fail (LRG_IS_ELECTRIC_PART_COMPONENT (self), FALSE);

	if (PRIV (self)->wiring == NULL && PRIV (self)->has_kept)
		return PRIV (self)->kept.now.closed;
	get_now (self, &now);
	return !now.open;
}

gboolean
lrg_electric_part_component_renew (LrgElectricPartComponent *self)
{
	g_return_val_if_fail (LRG_IS_ELECTRIC_PART_COMPONENT (self), FALSE);
	return PRIV (self)->wiring != NULL && lrg_wiring_renew (PRIV (self)->wiring, PRIV (self)->id);
}

void
_lrg_electric_part_release (LrgElectricPartComponent *self)
{
	LrgElectricPartComponentClass *klass = LRG_ELECTRIC_PART_COMPONENT_GET_CLASS (self);

	_lrg_electric_part_leave (self);
	if (klass->released != NULL)
		klass->released (self);
}

static void
lrg_electric_part_component_world_exited (LrgComponent *component,
                                          LrgWorld3D   *world)
{
	(void) world;
	_lrg_electric_part_release (LRG_ELECTRIC_PART_COMPONENT (component));
}

static void
lrg_electric_part_component_finalize (GObject *object)
{
	LrgElectricPartComponentPrivate *priv = PRIV (object);

	/* what is left of it, when it never left its level */
	if (priv->wiring != NULL)
		(void) lrg_wiring_remove (priv->wiring, priv->id);
	g_clear_weak_pointer (&priv->wiring);
	g_free (priv->name);
	g_free ((gchar *) priv->is.from);
	g_free ((gchar *) priv->is.to);
	g_free ((gchar *) priv->is.conductor);
	g_free ((gchar *) priv->is.insulation);
	G_OBJECT_CLASS (lrg_electric_part_component_parent_class)->finalize (object);
}

static void
lrg_electric_part_component_class_init (LrgElectricPartComponentClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = _lrg_electric_part_get_property;
	object_class->set_property = _lrg_electric_part_set_property;
	object_class->finalize = lrg_electric_part_component_finalize;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_electric_part_component_world_exited;

	/**
	 * LrgElectricPartComponent:from:
	 *
	 * What feeds it: the name of an entity, its path or GUID, or of a part in the
	 * file of an #LrgCircuitComponent. `name.in` is where that one is fed itself.
	 *
	 * Since: 0.42
	 */
	install_row (object_class, 0, NULL);

	/**
	 * LrgElectricPartComponent:to:
	 *
	 * What it leads to, named as in #LrgElectricPartComponent:from.
	 *
	 * Since: 0.42
	 */
	install_row (object_class, 1, NULL);

	/**
	 * LrgElectricPartComponent::opened:
	 * @self: the part
	 * @name: what it is called in the wiring; for an #LrgCircuitComponent this is the
	 *   part of its file
	 *
	 * A fuse has melted, a breaker or residual-current device has opened, a lamp has
	 * burnt out. Emitted after the step; anything may be changed in a handler.
	 *
	 * Since: 0.42
	 */
	signals[SIGNAL_OPENED] = g_signal_new ("opened", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lrg_electric_part_component_init (LrgElectricPartComponent *self)
{
	(void) self;
}

/* ==========================================================================
 * The simple ones
 * ========================================================================== */

/* Sources */

struct _LrgPowerSourceComponent
{
	LrgElectricPartComponent parent_instance;
};

G_DEFINE_FINAL_TYPE (LrgPowerSourceComponent, lrg_power_source_component, LRG_TYPE_ELECTRIC_PART_COMPONENT)

static void
lrg_power_source_component_class_init (LrgPowerSourceComponentClass *klass)
{
	_lrg_electric_part_install (G_OBJECT_CLASS (klass), LRG_WIRING_KIND_SOURCE, ELECTRIC_CLOSED | ELECTRIC_VOLTS | ELECTRIC_OHMS | ELECTRIC_HERTZ | ELECTRIC_EARTHED);
}

static void
lrg_power_source_component_init (LrgPowerSourceComponent *self)
{
	_lrg_electric_part_begin (LRG_ELECTRIC_PART_COMPONENT (self), LRG_WIRING_KIND_SOURCE);
}

LrgPowerSourceComponent *
lrg_power_source_component_new (void)
{
	return g_object_new (LRG_TYPE_POWER_SOURCE_COMPONENT, NULL);
}

/* Batteries */

struct _LrgBatteryComponent
{
	LrgElectricPartComponent parent_instance;
};

G_DEFINE_FINAL_TYPE (LrgBatteryComponent, lrg_battery_component, LRG_TYPE_ELECTRIC_PART_COMPONENT)

static void
lrg_battery_component_class_init (LrgBatteryComponentClass *klass)
{
	_lrg_electric_part_install (G_OBJECT_CLASS (klass), LRG_WIRING_KIND_BATTERY,
	                            ELECTRIC_CLOSED | ELECTRIC_VOLTS | ELECTRIC_OHMS | ELECTRIC_WATT_HOURS | ELECTRIC_LEVEL | ELECTRIC_EARTHED);
}

static void
lrg_battery_component_init (LrgBatteryComponent *self)
{
	_lrg_electric_part_begin (LRG_ELECTRIC_PART_COMPONENT (self), LRG_WIRING_KIND_BATTERY);
}

LrgBatteryComponent *
lrg_battery_component_new (void)
{
	return g_object_new (LRG_TYPE_BATTERY_COMPONENT, NULL);
}

/* Switches */

struct _LrgSwitchComponent
{
	LrgElectricPartComponent parent_instance;
};

G_DEFINE_FINAL_TYPE (LrgSwitchComponent, lrg_switch_component, LRG_TYPE_ELECTRIC_PART_COMPONENT)

static void
lrg_switch_component_class_init (LrgSwitchComponentClass *klass)
{
	_lrg_electric_part_install (G_OBJECT_CLASS (klass), LRG_WIRING_KIND_SWITCH, ELECTRIC_CLOSED | ELECTRIC_OHMS);
}

static void
lrg_switch_component_init (LrgSwitchComponent *self)
{
	_lrg_electric_part_begin (LRG_ELECTRIC_PART_COMPONENT (self), LRG_WIRING_KIND_SWITCH);
}

LrgSwitchComponent *
lrg_switch_component_new (void)
{
	return g_object_new (LRG_TYPE_SWITCH_COMPONENT, NULL);
}

/* Breakers, fuses, residual-current devices */

struct _LrgBreakerComponent
{
	LrgElectricPartComponent parent_instance;

	LrgBreakerKind           kind;
	gfloat                   amps;       /* 0: what is usual */
	LrgCircuitCurve          curve;
};

G_DEFINE_FINAL_TYPE (LrgBreakerComponent, lrg_breaker_component, LRG_TYPE_ELECTRIC_PART_COMPONENT)

enum
{
	BREAKER_KIND = ELECTRIC_OWN_PROPS,
	BREAKER_AMPS,
	BREAKER_CURVE
};

GType
lrg_breaker_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_BREAKER_KIND_BREAKER, "LRG_BREAKER_KIND_BREAKER", "breaker" },
			{ LRG_BREAKER_KIND_FUSE, "LRG_BREAKER_KIND_FUSE", "fuse" },
			{ LRG_BREAKER_KIND_RESIDUAL, "LRG_BREAKER_KIND_RESIDUAL", "residual" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgBreakerKind", values));
	}
	return type;
}

/* What it is by its kind and what was left open. */
static void
describe_breaker (LrgBreakerComponent *self)
{
	LrgWiringPart *part = _lrg_electric_part_get_part (LRG_ELECTRIC_PART_COMPONENT (self));

	part->kind = self->kind == LRG_BREAKER_KIND_FUSE ? LRG_WIRING_KIND_FUSE :
	             self->kind == LRG_BREAKER_KIND_RESIDUAL ? LRG_WIRING_KIND_RESIDUAL : LRG_WIRING_KIND_BREAKER;
	part->amps = self->amps > 0.0f ? self->amps : self->kind == LRG_BREAKER_KIND_RESIDUAL ? 0.03 : 16.0;
	part->curve = self->kind == LRG_BREAKER_KIND_FUSE ? LRG_CIRCUIT_CURVE_GG : self->curve;
}

static void
lrg_breaker_component_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgBreakerComponent *self = LRG_BREAKER_COMPONENT (object);

	switch (prop_id)
	{
	case BREAKER_KIND: g_value_set_enum (value, (gint) self->kind); break;
	case BREAKER_AMPS: g_value_set_float (value, self->amps); break;
	case BREAKER_CURVE: g_value_set_enum (value, (gint) self->curve); break;
	default: _lrg_electric_part_get_property (object, prop_id, value, pspec);
	}
}

static void
lrg_breaker_component_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgBreakerComponent *self = LRG_BREAKER_COMPONENT (object);

	switch (prop_id)
	{
	case BREAKER_KIND: self->kind = (LrgBreakerKind) g_value_get_enum (value); break;
	case BREAKER_AMPS: self->amps = isfinite (g_value_get_float (value)) ? g_value_get_float (value) : self->amps; break;
	case BREAKER_CURVE: self->curve = (LrgCircuitCurve) g_value_get_enum (value); break;
	default:
		_lrg_electric_part_set_property (object, prop_id, value, pspec);
		return;
	}
	_lrg_electric_part_changed (LRG_ELECTRIC_PART_COMPONENT (self));
	describe_breaker (self);
}

static void
lrg_breaker_component_class_init (LrgBreakerComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	_lrg_electric_part_install (object_class, LRG_WIRING_KIND_BREAKER, ELECTRIC_CLOSED | ELECTRIC_OHMS);
	object_class->get_property = lrg_breaker_component_get_property;
	object_class->set_property = lrg_breaker_component_set_property;

	/**
	 * LrgBreakerComponent:kind:
	 *
	 * What it is.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, BREAKER_KIND,
	                                 g_param_spec_enum ("kind", NULL, "Breaker, fuse or residual", LRG_TYPE_BREAKER_KIND, LRG_BREAKER_KIND_BREAKER, rw));

	/**
	 * LrgBreakerComponent:amps:
	 *
	 * What it is made for; of a residual-current device how much may go astray. 0 is
	 * the usual: 16 A, and 0.03 A.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, BREAKER_AMPS, g_param_spec_float ("amps", NULL, "A, 0: 16, or 0.03 astray", 0.0f, 1e6f, 0.0f, rw));

	/**
	 * LrgBreakerComponent:curve:
	 *
	 * How fast a breaker opens; a fuse has one of its own.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, BREAKER_CURVE,
	                                 g_param_spec_enum ("curve", NULL, "B, C or D of a breaker", LRG_TYPE_CIRCUIT_CURVE, LRG_CIRCUIT_CURVE_B, rw));
}

static void
lrg_breaker_component_init (LrgBreakerComponent *self)
{
	_lrg_electric_part_begin (LRG_ELECTRIC_PART_COMPONENT (self), LRG_WIRING_KIND_BREAKER);
	self->curve = LRG_CIRCUIT_CURVE_B;
}

LrgBreakerComponent *
lrg_breaker_component_new (LrgBreakerKind kind)
{
	return g_object_new (LRG_TYPE_BREAKER_COMPONENT, "kind", kind, NULL);
}

/* Sockets */

struct _LrgSocketComponent
{
	LrgElectricPartComponent parent_instance;
};

G_DEFINE_FINAL_TYPE (LrgSocketComponent, lrg_socket_component, LRG_TYPE_ELECTRIC_PART_COMPONENT)

static void
lrg_socket_component_class_init (LrgSocketComponentClass *klass)
{
	_lrg_electric_part_install (G_OBJECT_CLASS (klass), LRG_WIRING_KIND_JUNCTION, ELECTRIC_EARTHED);
}

static void
lrg_socket_component_init (LrgSocketComponent *self)
{
	_lrg_electric_part_begin (LRG_ELECTRIC_PART_COMPONENT (self), LRG_WIRING_KIND_JUNCTION);
}

LrgSocketComponent *
lrg_socket_component_new (void)
{
	return g_object_new (LRG_TYPE_SOCKET_COMPONENT, NULL);
}

/* Transformers */

struct _LrgTransformerComponent
{
	LrgElectricPartComponent parent_instance;
};

G_DEFINE_FINAL_TYPE (LrgTransformerComponent, lrg_transformer_component, LRG_TYPE_ELECTRIC_PART_COMPONENT)

static void
lrg_transformer_component_class_init (LrgTransformerComponentClass *klass)
{
	_lrg_electric_part_install (G_OBJECT_CLASS (klass), LRG_WIRING_KIND_TRANSFORMER,
	                            ELECTRIC_CLOSED | ELECTRIC_VOLTS | ELECTRIC_OHMS | ELECTRIC_WATTS | ELECTRIC_RATIO | ELECTRIC_EARTHED);
}

static void
lrg_transformer_component_init (LrgTransformerComponent *self)
{
	_lrg_electric_part_begin (LRG_ELECTRIC_PART_COMPONENT (self), LRG_WIRING_KIND_TRANSFORMER);
}

LrgTransformerComponent *
lrg_transformer_component_new (gfloat ratio)
{
	return g_object_new (LRG_TYPE_TRANSFORMER_COMPONENT, "ratio", ratio, NULL);
}

/* ==========================================================================
 * Files
 * ========================================================================== */

struct _LrgCircuitComponent
{
	LrgElectricPartComponent parent_instance;

	gchar                   *path;
	GPtrArray               *names;        /* of the parts it has put there */
};

G_DEFINE_FINAL_TYPE (LrgCircuitComponent, lrg_circuit_component, LRG_TYPE_ELECTRIC_PART_COMPONENT)

enum
{
	CIRCUIT_PATH = ELECTRIC_OWN_PROPS
};

static void
lrg_circuit_component_joined (LrgElectricPartComponent *part,
                              LrgWiring                *wiring)
{
	LrgCircuitComponent *self = LRG_CIRCUIT_COMPONENT (part);
	const gchar         *name = _lrg_electric_part_get_name (part);
	g_autoptr(GError)    error = NULL;
	g_autofree guint    *before = NULL;
	g_autofree guint    *after = NULL;
	g_autoptr(GHashTable) old = g_hash_table_new (NULL, NULL);
	guint                n = 0;
	guint                i;

	if (self->path == NULL || *self->path == '\0')
		return;
	before = lrg_wiring_list (wiring, &n);
	for (i = 0; i < n; i++)
		(void) g_hash_table_add (old, GUINT_TO_POINTER (before[i]));
	if (!lrg_wiring_load_file (wiring, self->path, name, name, &error))
	{
		g_warning ("LrgCircuitComponent: %s", error->message);
		return;
	}
	after = lrg_wiring_list (wiring, &n);
	for (i = 0; i < n; i++)
		if (!g_hash_table_contains (old, GUINT_TO_POINTER (after[i])))
			g_ptr_array_add (self->names, g_strdup (lrg_wiring_get_name (wiring, after[i])));
}

static void
lrg_circuit_component_leaves (LrgElectricPartComponent *part,
                              LrgWiring                *wiring)
{
	LrgCircuitComponent *self = LRG_CIRCUIT_COMPONENT (part);
	guint                i;

	for (i = 0; i < self->names->len; i++)
		(void) lrg_wiring_remove (wiring, lrg_wiring_find (wiring, g_ptr_array_index (self->names, i)));
	g_ptr_array_set_size (self->names, 0);
}

static void
lrg_circuit_component_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	if (prop_id == CIRCUIT_PATH)
		g_value_set_string (value, LRG_CIRCUIT_COMPONENT (object)->path);
	else
		_lrg_electric_part_get_property (object, prop_id, value, pspec);
}

static void
lrg_circuit_component_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgCircuitComponent *self = LRG_CIRCUIT_COMPONENT (object);

	if (prop_id != CIRCUIT_PATH)
		_lrg_electric_part_set_property (object, prop_id, value, pspec);
	else if (g_set_str (&self->path, g_value_get_string (value)))
		_lrg_electric_part_changed (LRG_ELECTRIC_PART_COMPONENT (self));
}

static void
lrg_circuit_component_finalize (GObject *object)
{
	LrgCircuitComponent *self = LRG_CIRCUIT_COMPONENT (object);

	_lrg_electric_part_leave (LRG_ELECTRIC_PART_COMPONENT (self));
	g_free (self->path);
	g_ptr_array_unref (self->names);
	G_OBJECT_CLASS (lrg_circuit_component_parent_class)->finalize (object);
}

static void
lrg_circuit_component_class_init (LrgCircuitComponentClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	_lrg_electric_part_install (object_class, LRG_WIRING_KIND_JUNCTION, ELECTRIC_EARTHED);
	object_class->get_property = lrg_circuit_component_get_property;
	object_class->set_property = lrg_circuit_component_set_property;
	object_class->finalize = lrg_circuit_component_finalize;
	LRG_ELECTRIC_PART_COMPONENT_CLASS (klass)->joined = lrg_circuit_component_joined;
	LRG_ELECTRIC_PART_COMPONENT_CLASS (klass)->leaves = lrg_circuit_component_leaves;

	/**
	 * LrgCircuitComponent:circuit-path:
	 *
	 * The `.rcircuit` file.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, CIRCUIT_PATH,
	                                 g_param_spec_string ("circuit-path", NULL, "Circuit file (.rcircuit)", NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
}

static void
lrg_circuit_component_init (LrgCircuitComponent *self)
{
	_lrg_electric_part_begin (LRG_ELECTRIC_PART_COMPONENT (self), LRG_WIRING_KIND_JUNCTION);
	self->names = g_ptr_array_new_with_free_func (g_free);
}

LrgCircuitComponent *
lrg_circuit_component_new (const gchar *path)
{
	return g_object_new (LRG_TYPE_CIRCUIT_COMPONENT, "circuit-path", path, NULL);
}

/* ==========================================================================
 * Cables
 * ========================================================================== */

#define PIECES 12u           /* of a line that hangs through */

struct _LrgWireComponent
{
	LrgElectricPartComponent parent_instance;

	gfloat                   slack;
	GArray                  *drawn;        /* the way that is drawn now */
	gdouble                  drawn_area;
	gfloat    drawn_in[4][3];   /* where its entity was then: its middle and its axes */
};

G_DEFINE_FINAL_TYPE (LrgWireComponent, lrg_wire_component, LRG_TYPE_ELECTRIC_PART_COMPONENT)

enum
{
	WIRE_SLACK = ELECTRIC_OWN_PROPS
};

typedef struct
{
	gfloat at[3];
} Point;

/* Where it goes in the level: from what feeds it by the children of its entity to what
 * it leads to.  An end that is not there is where its entity is. */
static GArray *
find_way (LrgWireComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgEntity3D  *end;
	GArray       *way = g_array_new (FALSE, FALSE, sizeof (Point));
	LrgWiringPart now;
	Point         p;
	guint         i;

	if (entity == NULL)
		return way;
	get_now (LRG_ELECTRIC_PART_COMPONENT (self), &now);
	end = _lrg_electric_part_find_end (LRG_ELECTRIC_PART_COMPONENT (self), now.from);
	if (end != NULL || lrg_entity3d_get_n_children (entity) == 0)
	{
		lrg_entity3d_get_world_position (end != NULL ? end : entity, p.at);
		g_array_append_val (way, p);
	}
	for (i = 0; i < lrg_entity3d_get_n_children (entity); i++)
	{
		lrg_entity3d_get_world_position (lrg_entity3d_get_child (entity, i), p.at);
		g_array_append_val (way, p);
	}
	end = _lrg_electric_part_find_end (LRG_ELECTRIC_PART_COMPONENT (self), now.to);
	if (end != NULL)
	{
		lrg_entity3d_get_world_position (end, p.at);
		g_array_append_val (way, p);
	}
	return way;
}

static gdouble
far (const Point *a,
     const Point *b)
{
	const gdouble x = (gdouble) b->at[0] - (gdouble) a->at[0];
	const gdouble y = (gdouble) b->at[1] - (gdouble) a->at[1];
	const gdouble z = (gdouble) b->at[2] - (gdouble) a->at[2];

	return sqrt (x * x + y * y + z * z);
}

gdouble
lrg_wire_component_measure (LrgWireComponent *self)
{
	g_autoptr(GArray) way = NULL;
	gdouble           length;
	guint             i;

	g_return_val_if_fail (LRG_IS_WIRE_COMPONENT (self), 0.0);

	length = _lrg_electric_part_get_part (LRG_ELECTRIC_PART_COMPONENT (self))->length;
	if (length > 0.0)
		return length;
	way = find_way (self);
	for (i = 1; i < way->len; i++)
		length += far (&g_array_index (way, Point, i - 1), &g_array_index (way, Point, i));
	return length * (1.0 + (gdouble) self->slack);
}

static void
lrg_wire_component_describe (LrgElectricPartComponent *part,
                             LrgWiringPart            *out)
{
	out->length = MAX (lrg_wire_component_measure (LRG_WIRE_COMPONENT (part)), 0.01);
}

/* Draws it when it or what it is fastened to has moved. */
static void
lrg_wire_component_late_update (LrgComponent *component,
                                gfloat        delta)
{
	LrgWireComponent         *self = LRG_WIRE_COMPONENT (component);
	LrgEntity3D              *entity = lrg_component_get_entity (component);
	LrgComponent             *renderer = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	const LrgWiringPart      *is = _lrg_electric_part_get_part (LRG_ELECTRIC_PART_COMPONENT (self));
	g_autoptr(GArray)         way = NULL;
	g_autoptr(LrgMeshPath)    path = NULL;
	g_autoptr(LrgMeshProfile) profile = NULL;
	LrgMeshData              *mesh;
	gdouble                   across;
	guint                     i;
	guint                     k;
	gfloat                    in[4][3];

	(void) delta;
	if (renderer == NULL)
		return;
	way = find_way (self);
	for (i = 0; i < 4; i++)
	{
		const gfloat at[3] = { i == 1 ? 1.0f : 0.0f, i == 2 ? 1.0f : 0.0f, i == 3 ? 1.0f : 0.0f };

		lrg_entity3d_inverse_transform_point (entity, at, in[i]);
	}
	if (self->drawn != NULL && self->drawn->len == way->len && self->drawn_area == is->area && way->len > 0 &&
	    memcmp (self->drawn->data, way->data, way->len * sizeof (Point)) == 0 && memcmp (self->drawn_in, in, sizeof in) == 0)
		return;
	g_clear_pointer (&self->drawn, g_array_unref);
	self->drawn = g_steal_pointer (&way);
	self->drawn_area = is->area;
	memcpy (self->drawn_in, in, sizeof in);
	if (self->drawn->len < 2)
		return;
	/* round all its cores with their insulation */
	across = 1e-3 * (2.0 * sqrt (is->area / G_PI) + (is->insulation != NULL && *is->insulation != '\0' ? 1.2 + 0.22 * sqrt (is->area) : 0.0)) *
	         (is->cores < 2 ? 1.0 : 2.15);
	path = lrg_mesh_path_new (FALSE);
	for (i = 1; i < self->drawn->len; i++)
	{
		const Point  *a = &g_array_index (self->drawn, Point, i - 1);
		const Point  *b = &g_array_index (self->drawn, Point, i);
		const gdouble chord = far (a, b);
		const gdouble level = sqrt (pow ((gdouble) (b->at[0] - a->at[0]), 2.0) + pow ((gdouble) (b->at[2] - a->at[2]), 2.0));
		/* a flat bow that is longer than its chord by the slack; none where it goes
		 * straight up */
		const gdouble deep = chord > 0.0 ? level * sqrt (0.375 * (gdouble) self->slack) : 0.0;
		const guint   n = deep > 1e-3 ? PIECES : 1u;

		if (chord < 1e-4)
			continue;
		for (k = lrg_mesh_path_get_n_points (path) == 0 ? 0 : 1; k <= n; k++)
		{
			const gfloat s = (gfloat) k / (gfloat) n;
			gfloat       world[3];
			gfloat       local[3];
			guint        j;

			for (j = 0; j < 3; j++)
				world[j] = a->at[j] + s * (b->at[j] - a->at[j]);
			world[1] -= (gfloat) (4.0 * deep) * s * (1.0f - s);
			lrg_entity3d_inverse_transform_point (entity, world, local);
			lrg_mesh_path_add_point (path, local[0], local[1], local[2], FALSE);
		}
	}
	if (lrg_mesh_path_get_n_points (path) < 2)
		return;
	profile = lrg_mesh_profile_new_circle ((gfloat) (0.5 * across), 8);
	mesh = lrg_mesh_data_new_sweep (profile, path, TRUE, NULL);
	if (mesh == NULL)
		return;
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer), mesh);
	lrg_mesh_data_free (mesh);
}

static void
lrg_wire_component_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	if (prop_id == WIRE_SLACK)
		g_value_set_float (value, LRG_WIRE_COMPONENT (object)->slack);
	else
		_lrg_electric_part_get_property (object, prop_id, value, pspec);
}

static void
lrg_wire_component_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgWireComponent *self = LRG_WIRE_COMPONENT (object);

	if (prop_id != WIRE_SLACK)
	{
		_lrg_electric_part_set_property (object, prop_id, value, pspec);
		return;
	}
	if (!isfinite (g_value_get_float (value)))
		return;
	self->slack = g_value_get_float (value);
	g_clear_pointer (&self->drawn, g_array_unref);
	_lrg_electric_part_changed (LRG_ELECTRIC_PART_COMPONENT (self));
}

static void
lrg_wire_component_finalize (GObject *object)
{
	g_clear_pointer (&LRG_WIRE_COMPONENT (object)->drawn, g_array_unref);
	G_OBJECT_CLASS (lrg_wire_component_parent_class)->finalize (object);
}

static void
lrg_wire_component_class_init (LrgWireComponentClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	_lrg_electric_part_install (object_class, LRG_WIRING_KIND_CABLE,
	                            ELECTRIC_CLOSED | ELECTRIC_LENGTH | ELECTRIC_AREA | ELECTRIC_CORES | ELECTRIC_STUFF | ELECTRIC_COOLING);
	object_class->get_property = lrg_wire_component_get_property;
	object_class->set_property = lrg_wire_component_set_property;
	object_class->finalize = lrg_wire_component_finalize;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_wire_component_late_update;
	LRG_ELECTRIC_PART_COMPONENT_CLASS (klass)->describe = lrg_wire_component_describe;

	/**
	 * LrgWireComponent:slack:
	 *
	 * How much longer it is than the way it goes; by that it hangs through between
	 * two points. 0 is taut.
	 *
	 * Since: 0.42
	 */
	g_object_class_install_property (object_class, WIRE_SLACK,
	                                 g_param_spec_float ("slack", NULL, "Longer than its way by this share", 0.0f, 1.0f, 0.01f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));
}

static void
lrg_wire_component_init (LrgWireComponent *self)
{
	_lrg_electric_part_begin (LRG_ELECTRIC_PART_COMPONENT (self), LRG_WIRING_KIND_CABLE);
	_lrg_electric_part_get_part (LRG_ELECTRIC_PART_COMPONENT (self))->length = 0.0;
	self->slack = 0.01f;
}

LrgWireComponent *
lrg_wire_component_new (const gchar *from,
                        const gchar *to)
{
	return g_object_new (LRG_TYPE_WIRE_COMPONENT, "from", from, "to", to, NULL);
}
