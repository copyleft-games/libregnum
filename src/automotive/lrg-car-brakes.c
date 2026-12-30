/* lrg-car-brakes.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBrakes in a vehicle: `brake-fluid` and `brake-heat`.
 *
 * The pedal that the vehicle gets is what the best wheel has, and the brake share of each
 * wheel what the others have of it: so the ABS works on what is really there.
 */

#include "config.h"

#include <string.h>

#include "lrg-brakes.h"
#include "lrg-car-leaks.h"
#include "lrg-car-system-private.h"

/* kg from which on a vehicle has air brakes unless its file says otherwise: some 26 000
 * pounds, where those of trucks begin */
#define TRUCK 11800.0

/* Rows of the file: in the units of people, and how many of them make one of ours. */
typedef struct
{
	const gchar *key;
	gsize        offset;
	gdouble      least;
	gdouble      most;
	gdouble      unit;
} Row;

#define ROW(key, member, least, most, unit) { key, G_STRUCT_OFFSET (LrgBrakesSpec, member), least, most, unit }

static const Row rows[] = {
	ROW ("pressure", pressure, 100.0, 30000.0, 1e3),
	ROW ("force", force, 10.0, 5000.0, 1.0),
	ROW ("ratio", ratio, 0.5, 20.0, 1.0),
	ROW ("bore", bore, 0.005, 0.2, 1.0),
	ROW ("stroke", stroke, 0.002, 0.2, 1.0),
	ROW ("booster", booster, 0.0, 1e6, 1.0),
	ROW ("reservoir", reservoir, 0.01, 100.0, 1e-3),
	ROW ("water", water, 0.0, 10.0, 1.0),
	ROW ("tank", tank, 0.1, 10000.0, 1e-3),
	ROW ("compressor", compressor, 0.0, 60000.0, 1e-3 / 60.0),
	ROW ("cut_in", cut_in, 100.0, 2000.0, 1e3),
	ROW ("cut_out", cut_out, 100.0, 2000.0, 1e3)
};

/* one for each axle */
static const Row lists[] = {
	ROW ("disc_mass", disc_mass, 0.01, 5000.0, 1.0),
	ROW ("disc_radius", disc_radius, 0.01, 3.0, 1.0),
	ROW ("vented", vented, 0.0, 1.0, 1.0),
	ROW ("chamber", chamber, 0.01, 100.0, 1e-3)
};

static const gchar *const keys[] = {
	"kind", "split", "pads", "fluid", "pressure", "force", "ratio", "bore", "stroke", "booster", "reservoir", "water", "tank", "compressor",
	"cut_in", "cut_out", "disc_mass", "disc_radius", "vented", "chamber", NULL
};

static gboolean
read_enum (TerrainReader *rd,
           YamlMapping   *map,
           const gchar   *key,
           GType          type,
           gint          *out)
{
	g_autofree gchar *place = g_strdup_printf ("/brakes/%s", key);

	return !yaml_mapping_has_member (map, key) || _lrg_terrain_rd_enum (rd, yaml_mapping_get_member (map, key), place, type, out);
}

static gboolean
read_all (TerrainReader *rd,
          YamlMapping   *map,
          LrgBrakesSpec *spec)
{
	gint  choice;
	guint i, k;

	choice = (gint) spec->split;
	if (!read_enum (rd, map, "split", LRG_TYPE_BRAKES_SPLIT, &choice))
		return FALSE;
	spec->split = (LrgBrakesSplit) choice;
	choice = (gint) spec->pads;
	if (!read_enum (rd, map, "pads", LRG_TYPE_BRAKES_PADS, &choice))
		return FALSE;
	spec->pads = (LrgBrakesPads) choice;
	choice = (gint) spec->fluid;
	if (!read_enum (rd, map, "fluid", LRG_TYPE_BRAKES_FLUID, &choice))
		return FALSE;
	spec->fluid = (LrgBrakesFluid) choice;
	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		gdouble *own = (gdouble *) G_STRUCT_MEMBER_P (spec, rows[i].offset);
		gdouble  value = 0.0;

		if (!yaml_mapping_has_member (map, rows[i].key))
			continue;
		if (!_lrg_car_read_number (rd, map, "/brakes", rows[i].key, rows[i].least, rows[i].most, &value))
			return FALSE;
		*own = value * rows[i].unit;
	}
	for (i = 0; i < G_N_ELEMENTS (lists); i++)
	{
		g_autofree gchar *place = g_strdup_printf ("/brakes/%s", lists[i].key);
		gfloat            values[LRG_BRAKES_AXLES];
		guint             n = 0;

		if (!yaml_mapping_has_member (map, lists[i].key))
			continue;
		if (!_lrg_terrain_rd_numbers (rd, yaml_mapping_get_member (map, lists[i].key), place, spec->n_axles, spec->n_axles, values, &n))
			return FALSE;
		for (k = 0; k < spec->n_axles; k++)
		{
			if (!((gdouble) values[k] >= lists[i].least && (gdouble) values[k] <= lists[i].most))
				return _lrg_terrain_rd_fail (rd, place, "must be from %g to %g", lists[i].least, lists[i].most);
			if (lists[i].offset == G_STRUCT_OFFSET (LrgBrakesSpec, vented))
				spec->vented[k] = values[k] >= 0.5f;
			else
				((gdouble *) G_STRUCT_MEMBER_P (spec, lists[i].offset))[k] = (gdouble) values[k] * lists[i].unit;
		}
	}
	return TRUE;
}

static gpointer
read_part (TerrainReader             *rd,
           YamlNode                  *node,
           const LrgMotorVehicleSpec *spec,
           gdouble                    mass)
{
	g_autofree LrgBrakesSpec *out = g_new0 (LrgBrakesSpec, 1);
	g_autoptr(GError)         error = NULL;
	YamlMapping              *map = NULL;
	gdouble                   torque[LRG_BRAKES_AXLES];
	gint                      kind = mass >= TRUCK ? LRG_BRAKES_KIND_AIR : LRG_BRAKES_KIND_FLUID;
	guint                     i;

	if (node != NULL && (!_lrg_terrain_rd_mapping (rd, node, "/brakes", &map) || !_lrg_car_read_only (rd, map, "/brakes", keys) ||
	                     !read_enum (rd, map, "kind", LRG_TYPE_BRAKES_KIND, &kind)))
		return NULL;
	for (i = 0; i < spec->n_axles; i++)
		torque[i] = CLAMP (spec->axles[i].brake, 0.0, 1e6);
	(void) lrg_brakes_spec_init (out, (LrgBrakesKind) kind, spec->n_axles, torque);
	for (i = 0; i < spec->n_axles; i++)
	{
		const LrgMotorAxleSpec *axle = &spec->axles[i];

		out->along[i] = axle->along;
		out->track[i] = axle->suspension.track;
		out->height[i] = axle->height;
		/* no larger than fits into the rim */
		out->disc_radius[i] = CLAMP (out->disc_radius[i], 0.02, MAX (0.75 * axle->tire.rim_radius, 0.03));
	}
	/* cars that pull in front have it so: half of their weight on the front wheels of a lost
	 * circuit would be too much to lose */
	if (spec->n_axles == 2 && spec->axles[0].driven && !spec->axles[1].driven && kind == LRG_BRAKES_KIND_FLUID)
		out->split = LRG_BRAKES_SPLIT_DIAGONAL;
	if (map != NULL && !read_all (rd, map, out))
		return NULL;
	if (!lrg_brakes_spec_check (out, &error))
	{
		(void) _lrg_terrain_rd_fail (rd, "/brakes", "%s", error->message);
		return NULL;
	}
	return g_steal_pointer (&out);
}

static GObject *
make (LrgCarCase     *of,
      gconstpointer   part,
      GError        **error)
{
	LrgBrakes *made = lrg_brakes_new ((const LrgBrakesSpec *) part, error);

	(void) of;
	return made != NULL ? G_OBJECT (made) : NULL;
}

static void
set_parts (GObject *object,
           guint    parts)
{
	/* LrgBrakesParts has the order of the names */
	lrg_brakes_set_parts (LRG_BRAKES (object), (LrgBrakesParts) parts);
}

static void
report_leaks (LrgBrakes  *brakes,
              LrgCarCase *of)
{
	LrgCarLeaks *leaks = of->entity != NULL ? lrg_car_leaks_peek (G_OBJECT (of->entity)) : NULL;
	guint        i;

	if (leaks == NULL)
		return;
	for (i = 0; i < 2 + 2 * of->spec->n_axles; i++)
	{
		g_autofree gchar *line = NULL;
		g_autofree gchar *name = NULL;
		gdouble           place[3];

		if (lrg_brakes_get_leak (brakes, i) <= 0.0)
			continue;
		line = lrg_brakes_get_line_name (brakes, i);
		name = g_strconcat ("brakes/", line, NULL);
		(void) lrg_brakes_get_line_place (brakes, i, place);
		(void) lrg_car_leaks_set (leaks, name, "brake-fluid", place, lrg_brakes_get_lost (brakes, i));
	}
}

static void
before (GObject    *object,
        LrgCarCase *of,
        gdouble     seconds)
{
	LrgBrakes      *brakes = LRG_BRAKES (object);
	const gboolean  lines = (lrg_brakes_get_parts (brakes) & LRG_BRAKES_PART_LINES) != 0;
	const gboolean  no_engine = of->spec->power == LRG_MOTOR_POWER_ELECTRIC || of->spec->power == LRG_MOTOR_POWER_NONE;
	LrgCarReading  *reading = of->reading;
	LrgBrakesInput  in = { 0 };
	LrgBrakesOutput out;
	LrgBrakesSpec   spec;
	guint           i;

	lrg_brakes_get_spec (brakes, &spec);
	in.brake = of->controls->brake;
	in.hand_brake = of->controls->hand_brake;
	/* a trailer gets its air from what pulls it, as long as that is on */
	in.running = no_engine ? of->controls->ignition : reading->motor.running;
	in.rpm = no_engine ? 2000.0 : reading->motor.rpm;
	in.speed = reading->motor.speed;
	in.outside = reading->outside_temperature;
	lrg_brakes_step (brakes, &in, seconds, &out);

	of->controls->brake = out.brake;
	of->controls->hand_brake = out.hand_brake;
	for (i = 0; i < 2 * of->spec->n_axles; i++)
		lrg_motor_vehicle_set_brake_share (of->vehicle, i / 2, i % 2, out.share[i]);

	reading->brake_heat = out.hottest;
	if (!lines)
		return;
	reading->brake_pressure[0] = out.pressure[0] * 1e-3;
	reading->brake_pressure[1] = out.pressure[1] * 1e-3;
	reading->brake_fluid = out.fluid;
	reading->brake_air = out.air * 1e-3;
	if (out.low || out.lost || out.hand_brake > 0.05)
		reading->warnings |= LRG_CAR_WARNING_BRAKES;
	if (out.low_air)
		reading->warnings |= LRG_CAR_WARNING_AIR;
	if (spec.kind == LRG_BRAKES_KIND_FLUID)
		report_leaks (brakes, of);
}

/* What the wheels did, for the next step: the vehicle does not save it.  While
 * its body sleeps the numbers stay as they are here, where they are saved. */
static void
after (GObject    *object,
       LrgCarCase *of,
       gdouble     seconds)
{
	guint i;

	(void) seconds;
	if (!of->stepped)
		return;
	for (i = 0; i < 2 * of->spec->n_axles; i++)
	{
		LrgMotorWheel wheel;

		if (lrg_motor_vehicle_get_wheel (of->vehicle, i / 2, i % 2, &wheel))
			(void) lrg_brakes_set_wheel (LRG_BRAKES (object), i / 2, i % 2, wheel.brake, wheel.spin);
	}
}

static void
drop (GObject    *object,
      LrgCarCase *of)
{
	LrgCarLeaks *leaks = of->entity != NULL ? lrg_car_leaks_peek (G_OBJECT (of->entity)) : NULL;
	guint        i;

	(void) object;
	for (i = 0; i < 2 * of->spec->n_axles; i++)
		lrg_motor_vehicle_set_brake_share (of->vehicle, i / 2, i % 2, 1.0);
	if (leaks != NULL)
		lrg_car_leaks_forget (leaks, "brakes/");
}

const LrgCarSystemClass _lrg_car_brakes_class = {
	{ "brake-fluid", "brake-heat", NULL },
	"brakes",
	read_part,
	g_free,
	make,
	set_parts,
	before,
	after,
	drop,
	NULL,
	NULL
};
