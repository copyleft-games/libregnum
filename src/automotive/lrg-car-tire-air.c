/* lrg-car-tire-air.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTireAir in a vehicle: `tire-air`.
 *
 * What it gives the vehicle is the pressure of each tire, and all else follows from that:
 * a flat one stands on its rim, bends aside and rolls hard.
 */

#include "config.h"

#include <string.h>

#include "../core/lrg-math3d.h"
#include "lrg-car-system-private.h"
#include "lrg-tire-air.h"

/* one number for each axle: in the units of people, and how many of them make one of ours */
typedef struct
{
	const gchar *key;
	gsize        offset;
	gdouble      least;
	gdouble      most;
	gdouble      unit;
} Row;

#define ROW(key, member, least, most, unit) { key, G_STRUCT_OFFSET (LrgTireAirSpec, member), least, most, unit }

static const Row lists[] = {
	ROW ("pressure", pressure, 5.0, 2000.0, 1.0),
	ROW ("volume", volume, 0.01, 50000.0, 1e-3),
	ROW ("burst", burst, 10.0, 10000.0, 1.0),
	ROW ("seat", seat, 1.0, 1e8, 1.0)
};

static const Row rows[] = {
	ROW ("seep", seep, 0.0, 99.0, 0.01),
	ROW ("compressor", compressor, 0.0, 600000.0, 1e-3 / 60.0),
	ROW ("compressor_most", compressor_most, 10.0, 5000.0, 1.0),
	ROW ("valve", valve, 0.0, 10000.0, 1e-6)
};

static const gchar *const keys[] = {
	"pressure", "volume", "burst", "seat", "seep", "compressor", "compressor_most", "valve", "run_flat", "bead_lock", "central", NULL
};

static gboolean
read_all (TerrainReader  *rd,
          YamlMapping    *map,
          LrgTireAirSpec *spec)
{
	const struct
	{
		const gchar *key;
		gboolean    *own;
	} switches[] = { { "run_flat", &spec->run_flat }, { "bead_lock", &spec->bead_lock }, { "central", &spec->central } };
	guint i, k;

	for (i = 0; i < G_N_ELEMENTS (switches); i++)
	{
		gdouble value = *switches[i].own ? 1.0 : 0.0;

		if (!_lrg_car_read_number (rd, map, "/tire_air", switches[i].key, 0.0, 1.0, &value))
			return FALSE;
		*switches[i].own = value >= 0.5;
	}
	/* lines to the wheels are fed by the compressor for the brakes, or one as large, and
	 * have wide valves: guesses, with which a truck goes down by a third in some minutes */
	if (spec->central)
	{
		spec->compressor = 0.5 / 60.0;
		spec->compressor_most = 3000.0;
		spec->valve = 2e-5;
	}
	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		gdouble *own = (gdouble *) G_STRUCT_MEMBER_P (spec, rows[i].offset);
		gdouble  value = 0.0;

		if (!yaml_mapping_has_member (map, rows[i].key))
			continue;
		if (!_lrg_car_read_number (rd, map, "/tire_air", rows[i].key, rows[i].least, rows[i].most, &value))
			return FALSE;
		*own = value * rows[i].unit;
	}
	for (i = 0; i < G_N_ELEMENTS (lists); i++)
	{
		g_autofree gchar *place = g_strdup_printf ("/tire_air/%s", lists[i].key);
		gfloat            values[LRG_TIRE_AIR_AXLES];
		guint             n = 0;

		if (!yaml_mapping_has_member (map, lists[i].key))
			continue;
		if (!_lrg_terrain_rd_numbers (rd, yaml_mapping_get_member (map, lists[i].key), place, spec->n_axles, spec->n_axles, values, &n))
			return FALSE;
		for (k = 0; k < spec->n_axles; k++)
		{
			if (!((gdouble) values[k] >= lists[i].least && (gdouble) values[k] <= lists[i].most))
				return _lrg_terrain_rd_fail (rd, place, "must be from %g to %g", lists[i].least, lists[i].most);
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
	g_autofree LrgTireAirSpec *out = g_new0 (LrgTireAirSpec, 1);
	g_autoptr(GError)          error = NULL;
	YamlMapping               *map = NULL;
	guint                      i;

	(void) mass;
	if (node != NULL && (!_lrg_terrain_rd_mapping (rd, node, "/tire_air", &map) || !_lrg_car_read_only (rd, map, "/tire_air", keys)))
		return NULL;
	(void) lrg_tire_air_spec_init (out, spec->n_axles);
	for (i = 0; i < spec->n_axles; i++)
	{
		const LrgTireSpec *tire = &spec->axles[i].tire;
		const gdouble      pressure = spec->axles[i].pressure > 0.0 ? spec->axles[i].pressure : tire->nominal_pressure;

		(void) lrg_tire_air_spec_set_size (out, i, tire->width, tire->sidewall, tire->rim_radius, CLAMP (pressure, 5.0, 2000.0), CLAMP (tire->nominal_load, 10.0, 1e7));
		out->mass[i] = CLAMP (tire->mass, 0.01, 1e5);
		out->rolling[i] = CLAMP (tire->rolling_resistance, 0.0, 1.0);
	}
	if (map != NULL && !read_all (rd, map, out))
		return NULL;
	if (!lrg_tire_air_spec_check (out, &error))
	{
		(void) _lrg_terrain_rd_fail (rd, "/tire_air", "%s", error->message);
		return NULL;
	}
	return g_steal_pointer (&out);
}

static GObject *
make (LrgCarCase     *of,
      gconstpointer   part,
      GError        **error)
{
	LrgTireAir *made = lrg_tire_air_new ((const LrgTireAirSpec *) part, error);
	guint       i;

	if (made == NULL)
		return NULL;
	/* it stood outside until now */
	for (i = 0; i < 2 * of->spec->n_axles; i++)
		(void) lrg_tire_air_set_temperature (made, i / 2, i % 2, of->outside.temperature - 273.15);
	return G_OBJECT (made);
}

/* The electric system comes first, so it has to know of the compressor before.  Without that
 * system there is always current. */
static void
ask (GObject    *object,
     LrgCarCase *of)
{
	if (!lrg_tire_air_wants_compressor (LRG_TIRE_AIR (object)))
		return;
	of->lit_by[LRG_CAR_LOAD_COMPRESSOR] = TRUE;
	of->reading->lit[LRG_CAR_LOAD_COMPRESSOR] = 1.0;
}

static void
before (GObject    *object,
        LrgCarCase *of,
        gdouble     seconds)
{
	LrgCarReading   *reading = of->reading;
	LrgTireAirOutput out;
	guint            i;

	lrg_tire_air_step (LRG_TIRE_AIR (object), of->outside.temperature - 273.15, of->pressure, reading->lit[LRG_CAR_LOAD_COMPRESSOR], seconds, &out);
	for (i = 0; i < 2 * of->spec->n_axles; i++)
	{
		(void) lrg_tire_set_pressure (lrg_motor_vehicle_get_tire (of->vehicle, i / 2, i % 2), MIN (out.pressure[i], 2000.0));
		reading->tire_pressure[i] = out.pressure[i];
	}
	if (out.low)
		reading->warnings |= LRG_CAR_WARNING_TIRES;
}

/* What the wheels did, for the next step: the vehicle does not save it.  While
 * its body sleeps the numbers stay as they are here, where they are saved. */
static void
after (GObject    *object,
       LrgCarCase *of,
       gdouble     seconds)
{
	guint i, k;

	(void) seconds;
	if (!of->stepped)
		return;
	for (i = 0; i < 2 * of->spec->n_axles; i++)
	{
		const gfloat  across[3] = { 0.0f, 0.0f, 1.0f };
		LrgMotorWheel wheel;
		LrgTire      *tire = lrg_motor_vehicle_get_tire (of->vehicle, i / 2, i % 2);
		gfloat        axis[3];
		gdouble       side = 0.0, up = 0.0;

		if (!lrg_motor_vehicle_get_wheel (of->vehicle, i / 2, i % 2, &wheel))
			continue;
		/* along its axle, without what only bears it up */
		lrg_math3d_quat_rotate_vector (wheel.orientation, across, axis);
		for (k = 0; k < 3; k++)
			up += (gdouble) (axis[k] * wheel.normal[k]);
		for (k = 0; k < 3; k++)
			side += (gdouble) wheel.force[k] * ((gdouble) axis[k] - up * (gdouble) wheel.normal[k]);
		(void) lrg_tire_air_set_wheel (LRG_TIRE_AIR (object), i / 2, i % 2, wheel.on_ground ? wheel.load : 0.0, wheel.on_ground ? side : 0.0,
		                               wheel.spin * lrg_tire_get_radius (tire));
	}
}

static void
drop (GObject    *object,
      LrgCarCase *of)
{
	guint i;

	(void) object;
	for (i = 0; i < 2 * of->spec->n_axles; i++)
	{
		const LrgMotorAxleSpec *axle = &of->spec->axles[i / 2];

		(void) lrg_tire_set_pressure (lrg_motor_vehicle_get_tire (of->vehicle, i / 2, i % 2), axle->pressure > 0.0 ? axle->pressure : axle->tire.nominal_pressure);
	}
}

const LrgCarSystemClass _lrg_car_tire_air_class = {
	{ "tire-air", NULL },
	"tire_air",
	read_part,
	g_free,
	make,
	NULL,
	before,
	after,
	drop,
	ask,
	NULL
};
