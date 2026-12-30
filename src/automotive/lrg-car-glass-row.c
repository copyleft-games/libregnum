/* lrg-car-glass-row.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The glass of a motor-vehicle3d: carries things between LrgCarGlass and the vehicle.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-car-glass.h"
#include "lrg-car-system-private.h"
#include "lrg-humid-air-private.h"
#include "lrg-vehicle-systems.h"

/* V below which the motor of the wipers does not turn; a guess */
#define LEAST_VOLTS 7.0
/* kg/m3: rain is in m/s */
#define WATER 1000.0

static const gchar *const keys[] = {
	"windscreen", "rear", "side", "wipers", "wiper_rate", "wiper_pause", "driver", "washer", "washer_pump", "antifreeze", "wires", NULL
};
static const gchar *const pane_keys[] = {
	"width", "height", "top", "tilt", "thickness", "columns", "rows", "vents", "wires", "view", NULL
};
static const gchar *const arm_keys[] = { "pivot", "blade", "park", "sweep", NULL };

static YamlMapping *
get_map (TerrainReader *rd,
         YamlNode      *node,
         const gchar   *path)
{
	if (yaml_node_get_node_type (node) == YAML_NODE_MAPPING)
		return yaml_node_get_mapping (node);
	(void) _lrg_terrain_rd_fail (rd, path, "has to be a map");
	return NULL;
}

/* "none", for what a vehicle does not have */
static gboolean
is_none (YamlNode *node)
{
	return yaml_node_get_node_type (node) == YAML_NODE_SCALAR && g_strcmp0 (yaml_node_get_scalar (node), "none") == 0;
}

static gboolean
read_count (TerrainReader *rd,
            YamlMapping   *map,
            const gchar   *path,
            const gchar   *key,
            guint          least,
            guint          most,
            guint         *out)
{
	g_autofree gchar *place = g_strdup_printf ("%s/%s", path, key);

	return !yaml_mapping_has_member (map, key) || _lrg_terrain_rd_uint (rd, yaml_mapping_get_member (map, key), place, least, most, out);
}

static gboolean
read_pane (TerrainReader *rd,
           YamlMapping   *all,
           const gchar   *key,
           LrgGlassSpec  *pane,
           gboolean      *has)
{
	g_autofree gchar *path = g_strconcat ("/glass/", key, NULL);
	g_autofree gchar *view = g_strconcat (path, "/view", NULL);
	const gdouble     before[2] = { pane->width, pane->height };
	gdouble           tilt = pane->tilt * 180.0 / G_PI;
	YamlNode         *node;
	YamlMapping      *map;
	gfloat            at[4];
	guint             n;

	if (!yaml_mapping_has_member (all, key))
		return TRUE;
	node = yaml_mapping_get_member (all, key);
	if (is_none (node))
	{
		*has = FALSE;
		return TRUE;
	}
	map = get_map (rd, node, path);
	if (map == NULL || !_lrg_car_read_only (rd, map, path, pane_keys) || !_lrg_car_read_number (rd, map, path, "width", 0.02, 20.0, &pane->width) ||
	    !_lrg_car_read_number (rd, map, path, "height", 0.02, 20.0, &pane->height) || !_lrg_car_read_number (rd, map, path, "top", 0.1, 2.0, &pane->top) ||
	    !_lrg_car_read_number (rd, map, path, "tilt", 0.0, 180.0, &tilt) || !_lrg_car_read_number (rd, map, path, "thickness", 0.001, 0.1, &pane->thickness) ||
	    !read_count (rd, map, path, "columns", 4, LRG_GLASS_CELLS, &pane->columns) || !read_count (rd, map, path, "rows", 4, LRG_GLASS_CELLS, &pane->rows) ||
	    !read_count (rd, map, path, "vents", 0, 8, &pane->vents) || !read_count (rd, map, path, "wires", 0, 64, &pane->wires))
		return FALSE;
	pane->tilt = tilt * G_PI / 180.0;
	/* what the driver looks through goes with the size */
	pane->view_x *= pane->width / before[0];
	pane->view_width *= pane->width / before[0];
	pane->view_y *= pane->height / before[1];
	pane->view_height *= pane->height / before[1];
	if (yaml_mapping_has_member (map, "view"))
	{
		if (!_lrg_terrain_rd_numbers (rd, yaml_mapping_get_member (map, "view"), view, 4, 4, at, &n))
			return FALSE;
		pane->view_x = (gdouble) at[0];
		pane->view_y = (gdouble) at[1];
		pane->view_width = (gdouble) at[2];
		pane->view_height = (gdouble) at[3];
	}
	return TRUE;
}

static gboolean
read_two (TerrainReader *rd,
          YamlMapping   *map,
          const gchar   *path,
          const gchar   *key,
          gdouble       *first,
          gdouble       *second)
{
	g_autofree gchar *place = g_strdup_printf ("%s/%s", path, key);
	gfloat            at[2];
	guint             n;

	if (!yaml_mapping_has_member (map, key))
		return TRUE;
	if (!_lrg_terrain_rd_numbers (rd, yaml_mapping_get_member (map, key), place, 2, 2, at, &n))
		return FALSE;
	*first = (gdouble) at[0];
	*second = (gdouble) at[1];
	return TRUE;
}

static gboolean
read_wipers (TerrainReader *rd,
             YamlNode      *node,
             LrgWiperSpec  *spec)
{
	YamlSequence *list;
	guint         i;

	if (is_none (node))
	{
		spec->n_arms = 0;
		return TRUE;
	}
	if (yaml_node_get_node_type (node) != YAML_NODE_SEQUENCE)
		return _lrg_terrain_rd_fail (rd, "/glass/wipers", "has to be a list of arms, or none");
	list = yaml_node_get_sequence (node);
	if (yaml_sequence_get_length (list) < 1 || yaml_sequence_get_length (list) > LRG_WIPER_ARMS)
		return _lrg_terrain_rd_fail (rd, "/glass/wipers", "has to have 1 to %d arms", LRG_WIPER_ARMS);
	spec->n_arms = yaml_sequence_get_length (list);
	for (i = 0; i < spec->n_arms; i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/glass/wipers/%u", i);
		LrgWiperArm      *arm = &spec->arms[i];
		YamlMapping      *map = get_map (rd, yaml_sequence_get_element (list, i), path);
		gdouble           park, sweep;

		if (map == NULL)
			return FALSE;
		if (i >= 2)
			*arm = spec->arms[1];
		park = arm->park * 180.0 / G_PI;
		sweep = arm->sweep * 180.0 / G_PI;
		if (!_lrg_car_read_only (rd, map, path, arm_keys) || !read_two (rd, map, path, "pivot", &arm->pivot_x, &arm->pivot_y) ||
		    !read_two (rd, map, path, "blade", &arm->inner, &arm->outer) || !_lrg_car_read_number (rd, map, path, "park", -360.0, 360.0, &park) ||
		    !_lrg_car_read_number (rd, map, path, "sweep", -177.0, 177.0, &sweep))
			return FALSE;
		arm->park = park * G_PI / 180.0;
		arm->sweep = sweep * G_PI / 180.0;
	}
	return TRUE;
}

static gpointer
read_part (TerrainReader             *rd,
           YamlNode                  *node,
           const LrgMotorVehicleSpec *spec,
           gdouble                    mass)
{
	g_autofree LrgCarGlassSpec *part = g_new0 (LrgCarGlassSpec, 1);
	g_autoptr(GError)           error = NULL;
	LrgGlassSpec               *screen = &part->panes[LRG_CAR_PANE_WINDSCREEN];
	YamlMapping                *map;
	YamlNode                   *driver;
	guint                       i;

	(void) mass;
	/* a windscreen is some 0.9 of the way between the wheels */
	(void) lrg_car_glass_spec_init (part, CLAMP (0.9 * spec->axles[0].suspension.track, 0.5, 3.0));
	if (node == NULL)
		return g_steal_pointer (&part);
	map = get_map (rd, node, "/glass");
	if (map == NULL || !_lrg_car_read_only (rd, map, "/glass", keys) ||
	    !read_pane (rd, map, "windscreen", screen, &part->has[LRG_CAR_PANE_WINDSCREEN]) ||
	    !read_pane (rd, map, "rear", &part->panes[LRG_CAR_PANE_REAR], &part->has[LRG_CAR_PANE_REAR]) ||
	    !read_pane (rd, map, "side", &part->panes[LRG_CAR_PANE_LEFT], &part->has[LRG_CAR_PANE_LEFT]))
		return NULL;
	part->panes[LRG_CAR_PANE_RIGHT] = part->panes[LRG_CAR_PANE_LEFT];
	part->has[LRG_CAR_PANE_RIGHT] = part->has[LRG_CAR_PANE_LEFT];
	(void) lrg_wiper_spec_init (&part->wipers, screen, FALSE);
	if (yaml_mapping_has_member (map, "driver"))
	{
		driver = yaml_mapping_get_member (map, "driver");
		if (yaml_node_get_node_type (driver) != YAML_NODE_SCALAR ||
		    (g_strcmp0 (yaml_node_get_scalar (driver), "left") != 0 && g_strcmp0 (yaml_node_get_scalar (driver), "right") != 0))
		{
			(void) _lrg_terrain_rd_fail (rd, "/glass/driver", "has to be left or right");
			return NULL;
		}
		if (g_strcmp0 (yaml_node_get_scalar (driver), "right") == 0)
		{
			/* all the other way round */
			screen->view_x = -screen->view_x;
			for (i = 0; i < part->wipers.n_arms; i++)
			{
				LrgWiperArm *arm = &part->wipers.arms[i];

				arm->pivot_x = -arm->pivot_x;
				arm->park = G_PI - arm->park;
				arm->sweep = -arm->sweep;
			}
		}
	}
	if (yaml_mapping_has_member (map, "wipers") && !read_wipers (rd, yaml_mapping_get_member (map, "wipers"), &part->wipers))
		return NULL;
	if (!_lrg_car_read_number (rd, map, "/glass", "wiper_rate", 0.05, 10.0, &part->wipers.rate) ||
	    !_lrg_car_read_number (rd, map, "/glass", "wiper_pause", 0.0, 3600.0, &part->wipers.pause) ||
	    !_lrg_car_read_number (rd, map, "/glass", "washer", 0.0, 1000.0, &part->tank) ||
	    !_lrg_car_read_number (rd, map, "/glass", "washer_pump", 0.0, 10.0, &part->washer) ||
	    !_lrg_car_read_number (rd, map, "/glass", "antifreeze", 0.0, 1.0, &part->antifreeze) ||
	    !_lrg_car_read_number (rd, map, "/glass", "wires", 0.0, 1e5, &part->wire_watts))
		return NULL;
	if (!lrg_car_glass_spec_check (part, &error))
	{
		(void) _lrg_terrain_rd_fail (rd, "/glass", "%s", error->message);
		return NULL;
	}
	return g_steal_pointer (&part);
}

static GObject *
make (LrgCarCase     *of,
      gconstpointer   data,
      GError        **error)
{
	return (GObject *) lrg_car_glass_new (data, of->outside.temperature, error);
}

static void
ask (GObject    *object,
     LrgCarCase *of)
{
	of->has_glass = TRUE;
	/* on their way to where they park they want current too */
	if (of->controls->ignition && lrg_car_glass_is_wiping (LRG_CAR_GLASS (object)))
	{
		of->lit_by[LRG_CAR_LOAD_WIPERS] = TRUE;
		if (!(of->reading->lit[LRG_CAR_LOAD_WIPERS] > 0.0))
			of->reading->lit[LRG_CAR_LOAD_WIPERS] = 0.65;
	}
}

static void
before (GObject    *object,
        LrgCarCase *of,
        gdouble     seconds)
{
	const LrgConditions *out = &of->outside;
	LrgCarGlassInput     in;
	LrgCarGlassOutput    did;

	lrg_car_glass_input_init (&in);
	in.air.temperature = out->temperature;
	in.air.humidity = out->humidity;
	in.air.pressure = of->pressure;
	in.air.rain = WATER * out->rain;
	in.air.sun = out->sun;
	in.air.clouds = MAX (out->clouds, out->indoors);
	in.speed = of->reading->motor.speed;
	/* dry dust of the road; a guess: a pane is half dull after some 500 km */
	in.air.dust = out->rain > 0.0 ? 0.0 : 3e-9 * fabs (in.speed);
	in.air.inside = of->reading->cabin_temperature + HUMID_ZERO;
	in.wind = sqrt (out->wind[0] * out->wind[0] + out->wind[2] * out->wind[2]);
	if (of->has_cabin)
	{
		in.air.vapour = of->cabin_vapour;
		in.air.vent_temperature = of->vent_temperature;
		in.air.vent_vapour = of->vent_vapour;
		in.screen_flow = of->screen_flow;
	}
	else
	{
		/* a car that is aired: 2 g/m3 more than outside, by whoever breathes in it */
		const gdouble outside = out->humidity * _lrg_humid_over_water (out->temperature);

		in.air.vapour = MIN (outside + 0.002, of->reading->cabin_humidity * _lrg_humid_over_water (in.air.inside));
		in.air.vent_temperature = in.air.inside + 25.0 * of->switches->warmth;
		in.air.vent_vapour = outside;
		in.screen_flow = 0.09 * of->reading->lit[LRG_CAR_LOAD_BLOWER] * of->switches->screen;
	}
	in.rear_heater = of->reading->lit[LRG_CAR_LOAD_REAR_HEATER];
	in.wipers = of->controls->ignition ? of->switches->wipers : 0;
	in.wiper_power = of->reading->volts >= LEAST_VOLTS ? of->reading->lit[LRG_CAR_LOAD_WIPERS] : 0.0;
	in.washer = of->reading->lit[LRG_CAR_LOAD_WASHER];
	lrg_car_glass_step (LRG_CAR_GLASS (object), &in, seconds, &did);
	of->glass_joules = did.joules;
	of->glass_water = did.vapour;
	of->reading->clearness = did.clearness;
}

const LrgCarSystemClass _lrg_car_glass_class = {
	.names = { LRG_VEHICLE_SYSTEM_GLASS, NULL },
	.key = "glass",
	.read_part = read_part,
	.free_part = g_free,
	.make = make,
	.before = before,
	.ask = ask
};
