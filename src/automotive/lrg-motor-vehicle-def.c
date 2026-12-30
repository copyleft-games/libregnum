/* lrg-motor-vehicle-def.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tables say which key is which number of which structure.  A part is read twice: first
 * what makes all of it (the size of a tire, the peaks of an engine, how often springs
 * swing), then every single number, which so has the last word wherever it stands.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <yaml-glib.h>

#include "../graphics/lrg-terrain-asset-private.h"
#include "lrg-car-system-private.h"
#include "lrg-motor-vehicle-def.h"
#include "lrg-vehicle-setup-private.h"

#define ANY 1e12

struct _LrgMotorVehicleDef
{
	GObject             parent_instance;
	gchar              *name;
	LrgMotorVehicleSpec spec;
	LrgDriveAidsSpec    aids;
	gdouble             mass;
	gdouble             centre[3];
	gdouble             inertia[3];
	gboolean            tows;       /* a trailer can hang on it, */
	LrgCouplingKind     tows_by;
	gdouble             tows_at[3];
	gboolean            towed;      /* and it is one itself */
	LrgCouplingSpec     towed_by;
	gdouble             towed_at[3];
	guint               legs[LRG_MOTOR_VEHICLE_LEGS]; /* which shapes of its body it stands on alone */
	gsize               n_legs;
	gdouble             legs_up;    /* m, and how far they go up behind somebody */
	gpointer           *parts;      /* of the systems of a car, one for each row of their table */
	GBytes             *text;       /* of its file, to read the parts again for another setup */
	gchar              *source;
	LrgMotorVehicleDef *base;       /* what this is another setup of, NULL for a file itself */
};

G_DEFINE_FINAL_TYPE (LrgMotorVehicleDef, lrg_motor_vehicle_def, G_TYPE_OBJECT)

typedef enum
{
	FIELD_NUMBER,
	FIELD_COUNT,
	FIELD_SWITCH,
	FIELD_ENUM,
	FIELD_LIST,     /* and how many there are, at @count */
	FIELD_PAIR,     /* two numbers, always */
	FIELD_WHOLE     /* read in the first round, by the reader of the part */
} FieldKind;

typedef struct
{
	const gchar *key;
	FieldKind    kind;
	gsize        at;
	guint        most;      /* of a list */
	gsize        count;
	GType      (*type) (void);
} Field;

#define NUMBER(s, f) { #f, FIELD_NUMBER, G_STRUCT_OFFSET (s, f), 0, 0, NULL }
#define COUNT(s, f) { #f, FIELD_COUNT, G_STRUCT_OFFSET (s, f), 0, 0, NULL }
#define SWITCH(s, f) { #f, FIELD_SWITCH, G_STRUCT_OFFSET (s, f), 0, 0, NULL }
#define ENUM(s, f, t) { #f, FIELD_ENUM, G_STRUCT_OFFSET (s, f), 0, 0, t }
#define PAIR(s, f) { #f, FIELD_PAIR, G_STRUCT_OFFSET (s, f), 2, 0, NULL }
#define LIST(s, f, n) { #f, FIELD_LIST, G_STRUCT_OFFSET (s, f), G_N_ELEMENTS (((s *) 0)->f), G_STRUCT_OFFSET (s, n), NULL }
#define WHOLE(k) { k, FIELD_WHOLE, 0, 0, 0, NULL }
#define END { NULL, FIELD_WHOLE, 0, 0, 0, NULL }

static const Field suspension_fields[] = {
	WHOLE ("kind"),
	ENUM (LrgSuspensionSpec, spring, lrg_suspension_spring_get_type),
	NUMBER (LrgSuspensionSpec, track), NUMBER (LrgSuspensionSpec, spring_base), NUMBER (LrgSuspensionSpec, rate),
	NUMBER (LrgSuspensionSpec, progression), NUMBER (LrgSuspensionSpec, load), NUMBER (LrgSuspensionSpec, friction),
	NUMBER (LrgSuspensionSpec, bump), NUMBER (LrgSuspensionSpec, rebound), NUMBER (LrgSuspensionSpec, knee),
	NUMBER (LrgSuspensionSpec, above), NUMBER (LrgSuspensionSpec, travel_up), NUMBER (LrgSuspensionSpec, travel_down),
	NUMBER (LrgSuspensionSpec, stop_rate), NUMBER (LrgSuspensionSpec, anti_roll), NUMBER (LrgSuspensionSpec, wheel_mass),
	NUMBER (LrgSuspensionSpec, roll_inertia), NUMBER (LrgSuspensionSpec, camber), NUMBER (LrgSuspensionSpec, camber_gain),
	NUMBER (LrgSuspensionSpec, toe), NUMBER (LrgSuspensionSpec, toe_gain),
	END
};

static const Field tire_fields[] = {
	WHOLE ("size"),
	NUMBER (LrgTireSpec, width), NUMBER (LrgTireSpec, sidewall), NUMBER (LrgTireSpec, rim_radius), NUMBER (LrgTireSpec, tread_width),
	NUMBER (LrgTireSpec, mass), NUMBER (LrgTireSpec, inertia), NUMBER (LrgTireSpec, nominal_load), NUMBER (LrgTireSpec, nominal_pressure),
	NUMBER (LrgTireSpec, air_stiffness), NUMBER (LrgTireSpec, carcass_stiffness), NUMBER (LrgTireSpec, damping),
	NUMBER (LrgTireSpec, tread_stiffness), NUMBER (LrgTireSpec, along_share), NUMBER (LrgTireSpec, yaw_stiffness),
	NUMBER (LrgTireSpec, friction), NUMBER (LrgTireSpec, friction_across), NUMBER (LrgTireSpec, load_sensitivity),
	NUMBER (LrgTireSpec, slide_friction), NUMBER (LrgTireSpec, slide_slip), NUMBER (LrgTireSpec, camber_gain),
	NUMBER (LrgTireSpec, rolling_resistance), NUMBER (LrgTireSpec, relaxation_along), NUMBER (LrgTireSpec, relaxation_across),
	NUMBER (LrgTireSpec, tread_depth), NUMBER (LrgTireSpec, wear_rate), NUMBER (LrgTireSpec, cold), NUMBER (LrgTireSpec, hot),
	END
};

static const Field engine_fields[] = {
	WHOLE ("kind"), WHOLE ("peak_torque"), WHOLE ("peak_power"),
	COUNT (LrgCombustionSpec, cylinders), NUMBER (LrgCombustionSpec, displacement), NUMBER (LrgCombustionSpec, inertia),
	NUMBER (LrgCombustionSpec, idle_rpm), NUMBER (LrgCombustionSpec, limit_rpm), NUMBER (LrgCombustionSpec, limiter_band),
	LIST (LrgCombustionSpec, curve_rpm, n_points), LIST (LrgCombustionSpec, curve_torque, n_points),
	NUMBER (LrgCombustionSpec, friction), NUMBER (LrgCombustionSpec, friction_1), NUMBER (LrgCombustionSpec, friction_2),
	NUMBER (LrgCombustionSpec, pumping), NUMBER (LrgCombustionSpec, boost), NUMBER (LrgCombustionSpec, boost_wake_rpm),
	NUMBER (LrgCombustionSpec, boost_full_rpm), NUMBER (LrgCombustionSpec, spool_time), NUMBER (LrgCombustionSpec, best_consumption),
	NUMBER (LrgCombustionSpec, best_rpm), NUMBER (LrgCombustionSpec, best_load), NUMBER (LrgCombustionSpec, speed_rise),
	NUMBER (LrgCombustionSpec, load_rise), NUMBER (LrgCombustionSpec, idle_consumption), NUMBER (LrgCombustionSpec, heating_value),
	NUMBER (LrgCombustionSpec, coolant_share), NUMBER (LrgCombustionSpec, starter_torque), NUMBER (LrgCombustionSpec, starter_rpm),
	END
};

static const Field motor_fields[] = {
	WHOLE ("peak_torque"), WHOLE ("peak_power"), WHOLE ("limit_rpm"), WHOLE ("battery"),
	NUMBER (LrgTractionSpec, inertia), NUMBER (LrgTractionSpec, loss_torque), NUMBER (LrgTractionSpec, loss_speed),
	NUMBER (LrgTractionSpec, loss_wind), NUMBER (LrgTractionSpec, loss_still), NUMBER (LrgTractionSpec, coast), NUMBER (LrgTractionSpec, recover),
	NUMBER (LrgTractionSpec, volts), NUMBER (LrgTractionSpec, ohms), NUMBER (LrgTractionSpec, charge_power),
	END
};

static const Field gearbox_fields[] = {
	WHOLE ("kind"),
	LIST (LrgGearboxSpec, forward, n_forward), LIST (LrgGearboxSpec, reverse, n_reverse), LIST (LrgGearboxSpec, efficiency, n_forward),
	NUMBER (LrgGearboxSpec, efficiency_reverse), NUMBER (LrgGearboxSpec, shift_time), NUMBER (LrgGearboxSpec, capacity),
	SWITCH (LrgGearboxSpec, automatic_clutch), COUNT (LrgGearboxSpec, start_gear), NUMBER (LrgGearboxSpec, idle_rpm),
	NUMBER (LrgGearboxSpec, limit_rpm), NUMBER (LrgGearboxSpec, launch_rpm), PAIR (LrgGearboxSpec, up_rpm), PAIR (LrgGearboxSpec, down_rpm),
	NUMBER (LrgGearboxSpec, converter_k), LIST (LrgGearboxSpec, speed_ratio, n_points), LIST (LrgGearboxSpec, slip_k, n_points),
	LIST (LrgGearboxSpec, torque_ratio, n_points), COUNT (LrgGearboxSpec, lockup_gear), NUMBER (LrgGearboxSpec, lockup_rpm),
	END
};

static const Field sharing_fields[] = {
	ENUM (LrgMotorSharing, kind, lrg_motor_split_get_type),
	NUMBER (LrgMotorSharing, most), NUMBER (LrgMotorSharing, preload), NUMBER (LrgMotorSharing, bias),
	END
};

static const Field axle_fields[] = {
	WHOLE ("suspension"), WHOLE ("tire"), WHOLE ("sharing"),
	NUMBER (LrgMotorAxleSpec, along), NUMBER (LrgMotorAxleSpec, height), NUMBER (LrgMotorAxleSpec, pressure), NUMBER (LrgMotorAxleSpec, twin),
	NUMBER (LrgMotorAxleSpec, wheel_inertia), NUMBER (LrgMotorAxleSpec, steer), NUMBER (LrgMotorAxleSpec, brake),
	NUMBER (LrgMotorAxleSpec, hand_brake), SWITCH (LrgMotorAxleSpec, driven), NUMBER (LrgMotorAxleSpec, ratio),
	NUMBER (LrgMotorAxleSpec, roll_centre), SWITCH (LrgMotorAxleSpec, paired),
	NUMBER (LrgMotorAxleSpec, housing),
	END
};

static const Field vehicle_fields[] = {
	WHOLE ("version"), WHOLE ("name"), WHOLE ("mass"), WHOLE ("center"), WHOLE ("inertia"), WHOLE ("hertz"),
	WHOLE ("tows"), WHOLE ("towed"),
	WHOLE ("engine"), WHOLE ("motor"), WHOLE ("gearbox"), WHOLE ("axles"), WHOLE ("aids"), WHOLE ("centre_split"),
	SWITCH (LrgMotorVehicleSpec, transverse), NUMBER (LrgMotorVehicleSpec, low_ratio), NUMBER (LrgMotorVehicleSpec, shaft_inertia),
	NUMBER (LrgMotorVehicleSpec, steer_time), NUMBER (LrgMotorVehicleSpec, ackermann), NUMBER (LrgMotorVehicleSpec, drag_area),
	NUMBER (LrgMotorVehicleSpec, lift_front), NUMBER (LrgMotorVehicleSpec, lift_rear), NUMBER (LrgMotorVehicleSpec, tank),
	END
};

static const Field tows_fields[] = {
	WHOLE ("hitch"), WHOLE ("kind"),
	END
};

static const Field towed_fields[] = {
	WHOLE ("hitch"), WHOLE ("kind"), WHOLE ("legs"), ENUM (LrgCouplingSpec, brake, lrg_coupling_brake_get_type),
	NUMBER (LrgCouplingSpec, strength), NUMBER (LrgCouplingSpec, moment), NUMBER (LrgCouplingSpec, yaw), NUMBER (LrgCouplingSpec, pitch),
	NUMBER (LrgCouplingSpec, roll), NUMBER (LrgCouplingSpec, reach), NUMBER (LrgCouplingSpec, gain), NUMBER (LrgCouplingSpec, delay),
	NUMBER (LrgCouplingSpec, push_least), NUMBER (LrgCouplingSpec, push_full),
	END
};

static const Field legs_fields[] = {
	WHOLE ("shapes"), WHOLE ("up"),
	END
};

static const Field aid_fields[] = {
	SWITCH (LrgDriveAidsSpec, anti_lock), SWITCH (LrgDriveAidsSpec, traction), SWITCH (LrgDriveAidsSpec, stability), SWITCH (LrgDriveAidsSpec, launch),
	NUMBER (LrgDriveAidsSpec, steer_help), NUMBER (LrgDriveAidsSpec, brake_slip), NUMBER (LrgDriveAidsSpec, drive_slip),
	NUMBER (LrgDriveAidsSpec, strength), NUMBER (LrgDriveAidsSpec, steady_speed), NUMBER (LrgDriveAidsSpec, launch_rpm),
	END
};

/* ==========================================================================
 * Reading
 * ========================================================================== */

/* As the reader of terrains does it, but none of the digits is lost. */
static gboolean
read_double (TerrainReader *rd,
             YamlNode      *node,
             const gchar   *path,
             gdouble       *out)
{
	gfloat coarse;

	if (!_lrg_terrain_rd_number (rd, node, path, -ANY, ANY, &coarse))
		return FALSE;
	*out = g_ascii_strtod (yaml_node_get_scalar (node), NULL);
	return TRUE;
}

static gboolean
read_doubles (TerrainReader *rd,
              YamlNode      *node,
              const gchar   *path,
              guint          least,
              guint          most,
              gdouble       *out,
              guint         *count)
{
	YamlSequence *list;
	guint         i, n;

	if (!_lrg_terrain_rd_sequence (rd, node, path, &list))
		return FALSE;
	n = yaml_sequence_get_length (list);
	if (n < least || n > most)
		return _lrg_terrain_rd_fail (rd, path, "expected %u to %u numbers, got %u", least, most, n);
	for (i = 0; i < n; i++)
	{
		g_autofree gchar *p = g_strdup_printf ("%s[%u]", path, i);

		if (!read_double (rd, yaml_sequence_get_element (list, i), p, &out[i]))
			return FALSE;
	}
	if (count != NULL)
		*count = n;
	return TRUE;
}

/* All of @node that is in @fields goes into @thing; what is in none is an error. */
static gboolean
read_fields (TerrainReader *rd,
             YamlNode      *node,
             const gchar   *path,
             const Field   *fields,
             gpointer       thing)
{
	YamlMapping *map;
	guint        i, counted[8], n_counted = 0;
	gsize        counts[8];

	if (!_lrg_terrain_rd_mapping (rd, node, path, &map))
		return FALSE;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *member = yaml_mapping_get_value (map, i);
		g_autofree gchar *p = g_strdup_printf ("%s/%s", path, key);
		const Field      *field;
		gpointer          to;
		gboolean          good = TRUE;

		for (field = fields; field->key != NULL && !g_str_equal (field->key, key); field++)
			;
		/* read by the system that it is of */
		if (field->key == NULL && fields == vehicle_fields && _lrg_car_system_is_key (key))
			continue;
		if (field->key == NULL)
			return _lrg_terrain_rd_fail (rd, p, "unknown key");
		to = G_STRUCT_MEMBER_P (thing, field->at);
		switch (field->kind)
		{
		case FIELD_NUMBER:
			good = read_double (rd, member, p, (gdouble *) to);
			break;
		case FIELD_COUNT:
			good = _lrg_terrain_rd_uint (rd, member, p, 0, 1000, (guint *) to);
			break;
		case FIELD_SWITCH:
			good = _lrg_terrain_rd_boolean (rd, member, p, (gboolean *) to);
			break;
		case FIELD_ENUM:
			good = _lrg_terrain_rd_enum (rd, member, p, field->type (), (gint *) to);
			break;
		case FIELD_PAIR:
			good = read_doubles (rd, member, p, 2, 2, (gdouble *) to, NULL);
			break;
		case FIELD_LIST:
		{
			guint n = 0, k;

			good = read_doubles (rd, member, p, 1, field->most, (gdouble *) to, &n);
			/* lists that go side by side are of one length */
			for (k = 0; good && k < n_counted; k++)
				if (counts[k] == field->count && counted[k] != n)
					good = _lrg_terrain_rd_fail (rd, p, "has %u numbers, and the list beside it %u", n, counted[k]);
			if (good)
			{
				if (n_counted < G_N_ELEMENTS (counts))
				{
					counts[n_counted] = field->count;
					counted[n_counted++] = n;
				}
				G_STRUCT_MEMBER (guint, thing, field->count) = n;
			}
			break;
		}
		case FIELD_WHOLE:
			break;
		}
		if (!good)
			return FALSE;
	}
	return TRUE;
}

/* what is at @key, or NULL */
static YamlNode *
find (YamlMapping *map,
      const gchar *key)
{
	return yaml_mapping_has_member (map, key) ? yaml_mapping_get_member (map, key) : NULL;
}

static gboolean
read_engine (TerrainReader     *rd,
             YamlNode          *node,
             LrgCombustionSpec *engine)
{
	YamlMapping *map;
	YamlNode    *torque, *power, *size;
	gint         kind = LRG_COMBUSTION_KIND_PETROL;

	if (!_lrg_terrain_rd_mapping (rd, node, "/engine", &map))
		return FALSE;
	if (find (map, "kind") != NULL && !_lrg_terrain_rd_enum (rd, find (map, "kind"), "/engine/kind", LRG_TYPE_COMBUSTION_KIND, &kind))
		return FALSE;
	lrg_combustion_spec_init (engine, (LrgCombustionKind) kind);
	torque = find (map, "peak_torque");
	power = find (map, "peak_power");
	size = find (map, "displacement");
	if (torque != NULL || power != NULL)
	{
		g_autoptr(GError) wrong = NULL;
		gdouble           pull[2], work[2], liters = 0.0;

		if (torque == NULL || power == NULL || size == NULL)
			return _lrg_terrain_rd_fail (rd, "/engine", "peak_torque, peak_power and displacement go together");
		if (!read_doubles (rd, torque, "/engine/peak_torque", 2, 2, pull, NULL) || !read_doubles (rd, power, "/engine/peak_power", 2, 2, work, NULL) ||
		    !read_double (rd, size, "/engine/displacement", &liters))
			return FALSE;
		if (!lrg_combustion_spec_from_peaks (engine, (LrgCombustionKind) kind, liters, pull[0], pull[1], work[0] * 1000.0, work[1], &wrong))
			return _lrg_terrain_rd_fail (rd, "/engine", "%s", wrong->message);
	}
	return read_fields (rd, node, "/engine", engine_fields, engine);
}

/* An electric motor, by itself or beside an engine. */
static gboolean
read_motor (TerrainReader   *rd,
            YamlNode        *node,
            LrgTractionSpec *motor)
{
	static const gchar *const needs[] = { "peak_torque", "peak_power", "limit_rpm", "battery" };
	g_autoptr(GError)         wrong = NULL;
	YamlMapping              *map;
	gdouble                   says[G_N_ELEMENTS (needs)] = { 0.0 };
	guint                     i;

	if (!_lrg_terrain_rd_mapping (rd, node, "/motor", &map))
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS (needs); i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/motor/%s", needs[i]);

		if (find (map, needs[i]) == NULL)
			return _lrg_terrain_rd_fail (rd, path, "missing");
		if (!read_double (rd, find (map, needs[i]), path, &says[i]))
			return FALSE;
	}
	if (!lrg_traction_spec_init (motor, says[0], says[1] * 1000.0, says[2], says[3], &wrong))
		return _lrg_terrain_rd_fail (rd, "/motor", "%s", wrong->message);
	return read_fields (rd, node, "/motor", motor_fields, motor);
}

static gboolean
read_gearbox (TerrainReader       *rd,
              YamlNode            *node,
              LrgMotorVehicleSpec *spec)
{
	YamlMapping *map;
	gint         kind = spec->power == LRG_MOTOR_POWER_ELECTRIC ? LRG_GEARBOX_KIND_SINGLE : LRG_GEARBOX_KIND_MANUAL;
	guint        i, n;

	if (!_lrg_terrain_rd_mapping (rd, node, "/gearbox", &map))
		return FALSE;
	if (find (map, "kind") != NULL && !_lrg_terrain_rd_enum (rd, find (map, "kind"), "/gearbox/kind", LRG_TYPE_GEARBOX_KIND, &kind))
		return FALSE;
	/* it would stall at the first touch of the pedal, and nobody would know why */
	if (kind == LRG_GEARBOX_KIND_SINGLE && spec->power != LRG_MOTOR_POWER_ELECTRIC)
		return _lrg_terrain_rd_fail (rd, "/gearbox/kind", "single has no clutch, so an engine that burns fuel stalls; take sequential for a gearbox that works its own clutch");
	if (kind != LRG_GEARBOX_KIND_SINGLE && spec->power == LRG_MOTOR_POWER_ELECTRIC)
		return _lrg_terrain_rd_fail (rd, "/gearbox/kind", "an electric motor has one fixed gear: single");
	lrg_gearbox_spec_init (&spec->gearbox, (LrgGearboxKind) kind);
	lrg_gearbox_spec_fit (&spec->gearbox, &spec->engine);
	n = spec->gearbox.n_forward;
	if (!read_fields (rd, node, "/gearbox", gearbox_fields, &spec->gearbox))
		return FALSE;
	/* gears more than it had lose as much as the last one */
	if (find (map, "efficiency") == NULL)
		for (i = MAX (n, 1); i < spec->gearbox.n_forward; i++)
			spec->gearbox.efficiency[i] = spec->gearbox.efficiency[i - 1];
	return TRUE;
}

/* The first round is what makes all of a part, the second its numbers. */
/* Where a trailer hangs on, and by what: the same of both. */
static gboolean
read_hitch (TerrainReader   *rd,
            YamlNode        *node,
            const gchar     *path,
            gdouble         *at,
            LrgCouplingKind *kind)
{
	g_autofree gchar *where = g_strdup_printf ("%s/hitch", path);
	g_autofree gchar *which = g_strdup_printf ("%s/kind", path);
	YamlMapping      *map;
	gint              is = LRG_COUPLING_KIND_BALL;
	guint             i;

	if (!_lrg_terrain_rd_mapping (rd, node, path, &map))
		return FALSE;
	if (find (map, "hitch") == NULL)
		return _lrg_terrain_rd_fail (rd, path, "it needs hitch: where it is, as [ahead, up, right]");
	if (!read_doubles (rd, find (map, "hitch"), where, 3, 3, at, NULL))
		return FALSE;
	for (i = 0; i < 3; i++)
		if (!(fabs (at[i]) <= 50.0))
			return _lrg_terrain_rd_fail (rd, where, "a hitch cannot be there");
	if (find (map, "kind") != NULL && !_lrg_terrain_rd_enum (rd, find (map, "kind"), which, LRG_TYPE_COUPLING_KIND, &is))
		return FALSE;
	*kind = (LrgCouplingKind) is;
	return TRUE;
}

/* what a trailer stands on while nobody holds its nose */
static gboolean
read_legs (LrgMotorVehicleDef *self,
           TerrainReader      *rd,
           YamlNode           *node)
{
	YamlMapping *map;
	gdouble      which[LRG_MOTOR_VEHICLE_LEGS];
	guint        i, n = 0;

	if (!read_fields (rd, node, "/towed/legs", legs_fields, self) || !_lrg_terrain_rd_mapping (rd, node, "/towed/legs", &map))
		return FALSE;
	if (find (map, "shapes") == NULL || find (map, "up") == NULL)
		return _lrg_terrain_rd_fail (rd, "/towed/legs", "it needs shapes: which of the shapes of its body, and up: how far, in m");
	if (!read_doubles (rd, find (map, "shapes"), "/towed/legs/shapes", 1, LRG_MOTOR_VEHICLE_LEGS, which, &n) ||
	    !read_double (rd, find (map, "up"), "/towed/legs/up", &self->legs_up))
		return FALSE;
	for (i = 0; i < n; i++)
	{
		if (!(which[i] >= 0.0 && which[i] < 1000.0 && which[i] == floor (which[i])))
			return _lrg_terrain_rd_fail (rd, "/towed/legs/shapes", "the shapes of a body are counted from 0");
		self->legs[i] = (guint) which[i];
	}
	if (!(self->legs_up > 0.0 && self->legs_up <= 5.0))
		return _lrg_terrain_rd_fail (rd, "/towed/legs/up", "legs go up by more than 0 and at most 5 m");
	self->n_legs = n;
	return TRUE;
}

static gboolean
read_axle (LrgMotorVehicleDef *self,
           TerrainReader      *rd,
           YamlNode           *node,
           guint               i,
           guint               round)
{
	LrgMotorAxleSpec *axle = &self->spec.axles[i];
	g_autofree gchar *path = g_strdup_printf ("/axles[%u]", i);
	g_autofree gchar *springs = g_strdup_printf ("%s/suspension", path);
	g_autofree gchar *rubber = g_strdup_printf ("%s/tire", path);
	g_autofree gchar *shares = g_strdup_printf ("%s/sharing", path);
	YamlMapping      *map, *part;
	YamlNode         *suspension, *tire;

	if (!_lrg_terrain_rd_mapping (rd, node, path, &map))
		return FALSE;
	if (!read_fields (rd, node, path, axle_fields, axle))
		return FALSE;
	suspension = find (map, "suspension");
	tire = find (map, "tire");
	if (round == 0)
	{
		if (find (map, "along") == NULL)
			return _lrg_terrain_rd_fail (rd, path, "an axle needs along: how far ahead it is");
		if (suspension != NULL)
		{
			gint kind = LRG_SUSPENSION_KIND_INDEPENDENT;

			if (!_lrg_terrain_rd_mapping (rd, suspension, springs, &part))
				return FALSE;
			if (find (part, "kind") != NULL)
			{
				g_autofree gchar *p = g_strdup_printf ("%s/kind", springs);
				const gdouble     track = axle->suspension.track;

				if (!_lrg_terrain_rd_enum (rd, find (part, "kind"), p, LRG_TYPE_SUSPENSION_KIND, &kind))
					return FALSE;
				(void) lrg_suspension_spec_init (&axle->suspension, (LrgSuspensionKind) kind,
				                                 CLAMP (self->mass * 9.80665 / (2.0 * self->spec.n_axles), 100.0, 1e5), 1.4);
				axle->suspension.track = track;
			}
		}
		if (tire != NULL)
		{
			g_autoptr(GError) wrong = NULL;
			const gchar      *size = NULL;

			/* a size alone is a tire */
			if (yaml_node_get_node_type (tire) != YAML_NODE_MAPPING)
			{
				if (!_lrg_terrain_rd_string (rd, tire, rubber, &size))
					return FALSE;
			}
			else if (!_lrg_terrain_rd_mapping (rd, tire, rubber, &part))
				return FALSE;
			else if (find (part, "size") != NULL && !_lrg_terrain_rd_string (rd, find (part, "size"), rubber, &size))
				return FALSE;
			if (size != NULL && !lrg_tire_spec_parse (size, &axle->tire, &wrong))
				return _lrg_terrain_rd_fail (rd, rubber, "%s", wrong->message);
		}
	}
	if (suspension != NULL && !read_fields (rd, suspension, springs, suspension_fields, &axle->suspension))
		return FALSE;
	if (tire != NULL && yaml_node_get_node_type (tire) == YAML_NODE_MAPPING && !read_fields (rd, tire, rubber, tire_fields, &axle->tire))
		return FALSE;
	if (find (map, "sharing") != NULL && !read_fields (rd, find (map, "sharing"), shares, sharing_fields, &axle->sharing))
		return FALSE;
	return TRUE;
}

static gboolean
read_vehicle (LrgMotorVehicleDef *self,
              TerrainReader      *rd,
              YamlNode           *root)
{
	g_autoptr(GError) wrong = NULL;
	LrgMotorAxleSpec  first, rest;
	YamlMapping      *map;
	YamlSequence     *axles;
	YamlNode         *node;
	const gchar      *text;
	gdouble           hertz = 1.4, length, width = 0.0;
	guint             version, i, round;

	if (!_lrg_terrain_rd_mapping (rd, root, "", &map) || !read_fields (rd, root, "", vehicle_fields, &self->spec))
		return FALSE;
	if ((node = find (map, "version")) != NULL && !_lrg_terrain_rd_uint (rd, node, "/version", 1, LRG_MOTOR_VEHICLE_FORMAT_VERSION, &version))
		return FALSE;
	if ((node = find (map, "name")) != NULL)
	{
		if (!_lrg_terrain_rd_string (rd, node, "/name", &text))
			return FALSE;
		self->name = g_strdup (text);
	}
	if ((node = find (map, "mass")) == NULL)
		return _lrg_terrain_rd_fail (rd, "/mass", "missing");
	if (!read_double (rd, node, "/mass", &self->mass))
		return FALSE;
	if (!(self->mass >= 10.0 && self->mass <= 1e6))
		return _lrg_terrain_rd_fail (rd, "/mass", "a vehicle weighs 10 to 1000000 kg");
	if ((node = find (map, "center")) == NULL)
		return _lrg_terrain_rd_fail (rd, "/center", "missing");
	if (!read_doubles (rd, node, "/center", 3, 3, self->centre, NULL))
		return FALSE;
	if (!(self->centre[1] > 0.0 && self->centre[1] <= 20.0 && fabs (self->centre[0]) <= 100.0 && fabs (self->centre[2]) <= 10.0))
		return _lrg_terrain_rd_fail (rd, "/center", "a balance point cannot be there");
	if ((node = find (map, "hertz")) != NULL && !read_double (rd, node, "/hertz", &hertz))
		return FALSE;
	if ((node = find (map, "tows")) != NULL)
	{
		if (!read_fields (rd, node, "/tows", tows_fields, self) || !read_hitch (rd, node, "/tows", self->tows_at, &self->tows_by))
			return FALSE;
		self->tows = TRUE;
	}
	if ((node = find (map, "towed")) != NULL)
	{
		LrgCouplingKind kind;
		YamlMapping    *part;

		if (!read_hitch (rd, node, "/towed", self->towed_at, &kind))
			return FALSE;
		/* what is ahead of it is not known here */
		lrg_coupling_spec_init (&self->towed_by, kind, (kind == LRG_COUPLING_KIND_BALL ? 2.0 : 1.0) * self->mass, self->mass);
		if (!read_fields (rd, node, "/towed", towed_fields, &self->towed_by))
			return FALSE;
		if (_lrg_terrain_rd_mapping (rd, node, "/towed", &part) && find (part, "delay") == NULL)
			lrg_coupling_spec_set_brake (&self->towed_by, self->towed_by.brake);
		if (find (part, "legs") != NULL && !read_legs (self, rd, find (part, "legs")))
			return FALSE;
		if (!lrg_coupling_spec_check (&self->towed_by, &wrong))
			return _lrg_terrain_rd_fail (rd, "/towed", "%s", wrong->message);
		self->towed = TRUE;
	}
	if ((node = find (map, "engine")) != NULL && !read_engine (rd, node, &self->spec.engine))
		return FALSE;
	if (find (map, "motor") != NULL)
	{
		if (!read_motor (rd, find (map, "motor"), &self->spec.motor))
			return FALSE;
		/* beside an engine it helps, by itself it drives */
		self->spec.power = find (map, "engine") != NULL ? LRG_MOTOR_POWER_HYBRID : LRG_MOTOR_POWER_ELECTRIC;
		if (self->spec.power == LRG_MOTOR_POWER_ELECTRIC)
			lrg_gearbox_spec_init (&self->spec.gearbox, LRG_GEARBOX_KIND_SINGLE);
	}
	/* a trailer without either has none */
	else if (self->towed && find (map, "engine") == NULL)
	{
		self->spec.power = LRG_MOTOR_POWER_NONE;
		self->spec.tank = 0.0;
	}
	/* also without a gearbox of its own: the one there is is for another engine */
	lrg_gearbox_spec_fit (&self->spec.gearbox, &self->spec.engine);
	if ((node = find (map, "gearbox")) != NULL && !read_gearbox (rd, node, &self->spec))
		return FALSE;
	if ((node = find (map, "centre_split")) != NULL && !read_fields (rd, node, "/centre_split", sharing_fields, &self->spec.centre))
		return FALSE;
	if ((node = find (map, "aids")) != NULL)
	{
		if (!read_fields (rd, node, "/aids", aid_fields, &self->aids))
			return FALSE;
		if (!lrg_drive_aids_spec_check (&self->aids, &wrong))
			return _lrg_terrain_rd_fail (rd, "/aids", "%s", wrong->message);
	}

	if ((node = find (map, "axles")) == NULL)
		return _lrg_terrain_rd_fail (rd, "/axles", "missing");
	if (!_lrg_terrain_rd_sequence (rd, node, "/axles", &axles))
		return FALSE;
	self->spec.n_axles = yaml_sequence_get_length (axles);
	if (self->spec.n_axles < 1 || self->spec.n_axles > LRG_MOTOR_VEHICLE_AXLES)
		return _lrg_terrain_rd_fail (rd, "/axles", "a vehicle has 1 to %d axles", LRG_MOTOR_VEHICLE_AXLES);
	first = self->spec.axles[0];
	rest = self->spec.axles[1];
	/* a file says itself which are driven */
	first.driven = rest.driven = FALSE;
	if (self->spec.power == LRG_MOTOR_POWER_NONE)
		first.steer = 0.0;
	for (i = 0; i < self->spec.n_axles; i++)
		self->spec.axles[i] = i == 0 ? first : rest;
	for (round = 0; round < 2; round++)
	{
		for (i = 0; i < self->spec.n_axles; i++)
			if (!read_axle (self, rd, yaml_sequence_get_element (axles, i), i, round))
				return FALSE;
		/* springs that carry it, before the numbers that change them */
		if (round == 0 && !(self->towed ? lrg_motor_vehicle_spec_fit_towed (&self->spec, self->mass, self->centre[0], self->towed_at[0], hertz, &wrong)
		                                : lrg_motor_vehicle_spec_fit (&self->spec, self->mass, self->centre[0], hertz, &wrong)))
			return _lrg_terrain_rd_fail (rd, "/axles", "%s", wrong->message);
	}
	if (!lrg_motor_vehicle_spec_check (&self->spec, &wrong))
		return _lrg_terrain_rd_fail (rd, "/", "%s", wrong->message);

	/* that of a box as long as it is between its axles and their wheels, and 1.4 of high */
	length = self->spec.axles[0].along - self->spec.axles[self->spec.n_axles - 1].along + 1.2;
	/* that of a trailer reaches almost to its hitch: a guess */
	if (self->towed)
		length = 0.8 * (self->towed_at[0] - self->spec.axles[self->spec.n_axles - 1].along) + 1.2;
	for (i = 0; i < self->spec.n_axles; i++)
		width = MAX (width, self->spec.axles[i].suspension.track + self->spec.axles[i].tire.width);
	self->inertia[0] = self->mass * (width * width + 1.4 * 1.4) / 12.0;
	self->inertia[1] = self->mass * (width * width + length * length) / 12.0;
	self->inertia[2] = self->mass * (length * length + 1.4 * 1.4) / 12.0;
	if ((node = find (map, "inertia")) != NULL)
	{
		if (!read_doubles (rd, node, "/inertia", 3, 3, self->inertia, NULL))
			return FALSE;
		for (i = 0; i < 3; i++)
			if (!(self->inertia[i] > 0.0) || self->inertia[i] >= self->inertia[(i + 1) % 3] + self->inertia[(i + 2) % 3])
				return _lrg_terrain_rd_fail (rd, "/inertia", "no body has these: each is less than the other two together");
	}
	self->parts = _lrg_car_system_read_parts (rd, map, &self->spec, self->mass);
	return self->parts != NULL;
}

/* ==========================================================================
 * The class
 * ========================================================================== */

static void
lrg_motor_vehicle_def_finalize (GObject *object)
{
	g_free (LRG_MOTOR_VEHICLE_DEF (object)->name);
	_lrg_car_system_free_parts (LRG_MOTOR_VEHICLE_DEF (object)->parts);
	g_clear_pointer (&LRG_MOTOR_VEHICLE_DEF (object)->text, g_bytes_unref);
	g_free (LRG_MOTOR_VEHICLE_DEF (object)->source);
	g_clear_object (&LRG_MOTOR_VEHICLE_DEF (object)->base);
	G_OBJECT_CLASS (lrg_motor_vehicle_def_parent_class)->finalize (object);
}

static void
lrg_motor_vehicle_def_class_init (LrgMotorVehicleDefClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_motor_vehicle_def_finalize;
}

static void
lrg_motor_vehicle_def_init (LrgMotorVehicleDef *self)
{
	lrg_motor_vehicle_spec_init (&self->spec);
	lrg_drive_aids_spec_init (&self->aids, TRUE);
}

LrgMotorVehicleDef *
lrg_motor_vehicle_def_new_from_data (const gchar  *data,
                                     gssize        length,
                                     const gchar  *source,
                                     GError      **error)
{
	g_autoptr(LrgMotorVehicleDef) self = NULL;
	g_autoptr(YamlParser)         parser = yaml_parser_new ();
	g_autoptr(GError)             local = NULL;
	TerrainReader                 rd;

	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	rd.source = source != NULL ? source : "<data>";
	rd.domain = LRG_MOTOR_VEHICLE_ERROR;
	rd.code = LRG_MOTOR_VEHICLE_ERROR_FILE;
	rd.error = error;
	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		g_set_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_FILE, "%s: %s", rd.source, local->message);
		return NULL;
	}
	self = g_object_new (LRG_TYPE_MOTOR_VEHICLE_DEF, NULL);
	if (!read_vehicle (self, &rd, yaml_parser_get_root (parser)))
		return NULL;
	self->text = g_bytes_new (data, length < 0 ? strlen (data) : (gsize) length);
	self->source = g_strdup (rd.source);
	return g_steal_pointer (&self);
}

LrgMotorVehicleDef *
_lrg_motor_vehicle_def_get_base (LrgMotorVehicleDef *self)
{
	return self->base != NULL ? self->base : self;
}

/* The file is read once more, for what the systems of the car take from the vehicle: how much
 * their brakes hold, how full their tires are. */
LrgMotorVehicleDef *
_lrg_motor_vehicle_def_tune (LrgMotorVehicleDef         *self,
                             const LrgMotorVehicleSpec  *spec,
                             const LrgDriveAidsSpec     *aids,
                             GError                    **error)
{
	g_autoptr(LrgMotorVehicleDef) next = NULL;
	g_autoptr(YamlParser)         parser = yaml_parser_new ();
	YamlMapping                  *map;
	TerrainReader                 rd;

	if (!lrg_motor_vehicle_spec_check (spec, error) || !lrg_drive_aids_spec_check (aids, error))
		return NULL;
	next = lrg_motor_vehicle_def_new_from_data (g_bytes_get_data (self->text, NULL), (gssize) g_bytes_get_size (self->text), self->source, error);
	if (next == NULL || !yaml_parser_load_from_data (parser, g_bytes_get_data (self->text, NULL), (gssize) g_bytes_get_size (self->text), error))
		return NULL;
	rd.source = self->source;
	rd.domain = LRG_MOTOR_VEHICLE_ERROR;
	rd.code = LRG_MOTOR_VEHICLE_ERROR_FILE;
	rd.error = error;
	if (!_lrg_terrain_rd_mapping (&rd, yaml_parser_get_root (parser), "", &map))
		return NULL;
	next->spec = *spec;
	next->aids = *aids;
	g_clear_pointer (&next->parts, _lrg_car_system_free_parts);
	next->parts = _lrg_car_system_read_parts (&rd, map, &next->spec, next->mass);
	if (next->parts == NULL)
		return NULL;
	next->base = g_object_ref (_lrg_motor_vehicle_def_get_base (self));
	return g_steal_pointer (&next);
}

LrgMotorVehicleDef *
lrg_motor_vehicle_def_new_from_file (const gchar  *path,
                                     GError      **error)
{
	g_autofree gchar *data = NULL;
	gsize             length;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &data, &length, error))
		return NULL;
	return lrg_motor_vehicle_def_new_from_data (data, (gssize) length, path, error);
}

const gchar *
lrg_motor_vehicle_def_get_name (LrgMotorVehicleDef *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_DEF (self), NULL);

	return self->name;
}

void
lrg_motor_vehicle_def_get_spec (LrgMotorVehicleDef  *self,
                                LrgMotorVehicleSpec *spec)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE_DEF (self));
	g_return_if_fail (spec != NULL);

	*spec = self->spec;
}

void
lrg_motor_vehicle_def_get_aids (LrgMotorVehicleDef *self,
                                LrgDriveAidsSpec   *aids)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE_DEF (self));
	g_return_if_fail (aids != NULL);

	*aids = self->aids;
}

gconstpointer
_lrg_motor_vehicle_def_get_part (LrgMotorVehicleDef *self,
                                 guint               row)
{
	return self->parts != NULL ? self->parts[row] : NULL;
}

gdouble
lrg_motor_vehicle_def_get_mass (LrgMotorVehicleDef *self,
                                gfloat             *centre,
                                gfloat             *inertia)
{
	guint i;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_DEF (self), 0.0);

	for (i = 0; i < 3; i++)
	{
		if (centre != NULL)
			centre[i] = (gfloat) self->centre[i];
		if (inertia != NULL)
			inertia[i] = (gfloat) self->inertia[i];
	}
	return self->mass;
}

gboolean
lrg_motor_vehicle_def_get_tows (LrgMotorVehicleDef *self,
                                gfloat             *place,
                                LrgCouplingKind    *kind)
{
	guint i;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_DEF (self), FALSE);

	for (i = 0; place != NULL && i < 3; i++)
		place[i] = (gfloat) self->tows_at[i];
	if (kind != NULL)
		*kind = self->tows_by;
	return self->tows;
}

gboolean
lrg_motor_vehicle_def_get_towed (LrgMotorVehicleDef *self,
                                 gfloat             *place,
                                 LrgCouplingSpec    *coupling)
{
	guint i;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_DEF (self), FALSE);

	for (i = 0; place != NULL && i < 3; i++)
		place[i] = (gfloat) self->towed_at[i];
	if (coupling != NULL)
	{
		if (self->towed)
			*coupling = self->towed_by;
		else
			lrg_coupling_spec_init (coupling, LRG_COUPLING_KIND_BALL, self->mass, 750.0);
	}
	return self->towed;
}

guint
lrg_motor_vehicle_def_get_legs (LrgMotorVehicleDef *self,
                                guint              *shapes,
                                gfloat             *up)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_DEF (self), 0);

	if (shapes != NULL)
		memcpy (shapes, self->legs, self->n_legs * sizeof *shapes);
	if (up != NULL)
		*up = (gfloat) self->legs_up;
	return (guint) self->n_legs;
}

gboolean
lrg_motor_vehicle_def_prepare_body (LrgMotorVehicleDef  *self,
                                    LrgDynamicsWorld    *world,
                                    guint                body,
                                    GError             **error)
{
	gfloat centre[3], about[3], inertia[9] = { 0.0f };

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_DEF (self), FALSE);
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (world), FALSE);

	(void) lrg_motor_vehicle_def_get_mass (self, centre, about);
	inertia[0] = about[0];
	inertia[4] = about[1];
	inertia[8] = about[2];
	return lrg_dynamics_world_set_mass_properties (world, body, (gfloat) self->mass, centre, inertia, error);
}
