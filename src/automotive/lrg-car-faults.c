/* lrg-car-faults.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * All that can break in a car, by name, whichever system it belongs to: what an editor
 * lists, a console types and a game does to a car.  Each system has calls of its own that
 * say more; here every fault is a number from 0, as new, to 1, as bad as it gets.
 *
 * A name is that of the system, a stroke, and the part: "cooling/hose".  What runs out of a
 * part has the same name in the LrgCarLeaks of the car.
 */

#include <math.h>
#include <string.h>

#include "lrg-brakes.h"
#include "lrg-cabin.h"
#include "lrg-car-crumple-private.h"
#include "lrg-car-electrics.h"
#include "lrg-car-glass.h"
#include "lrg-car-wear.h"
#include "lrg-cooling.h"
#include "lrg-lubrication.h"
#include "lrg-motor-vehicle-component.h"
#include "lrg-tire-air.h"
#include "lrg-vehicle-systems.h"

#define CUT       5.0       /* mm2: a brake line that is cut through */
#define BULLET    100.0     /* mm2: the largest hole of a tire that has not burst */
#define PLENTY    1000.0    /* litres: more than goes in */

typedef struct
{
	const gchar *system;    /* what lrg_motor_vehicle_component_get_system () knows it by */
	const gchar *or_else;   /* another switch of the same object, or NULL */
	const gchar *prefix;
	void         (*list)   (GObject     *system,
	                        GPtrArray   *names);
	/* both: @part is one of the names of list () */
	gdouble      (*get)    (GObject     *system,
	                        const gchar *part);
	void         (*set)    (GObject     *system,
	                        const gchar *part,
	                        gdouble      amount);
	void         (*repair) (GObject     *system);
} Kind;

/* index of @part in @names, which it is one of */
static guint
find_part (const gchar *const *names,
           guint               n,
           const gchar        *part)
{
	guint i;

	for (i = 0; i < n; i++)
		if (strcmp (names[i], part) == 0)
			return i;
	g_return_val_if_reached (0);
}

static void
add_all (GPtrArray          *names,
         const gchar *const *from,
         guint               n)
{
	guint i;

	for (i = 0; i < n; i++)
		g_ptr_array_add (names, g_strdup (from[i]));
}

/* "front", "rear" or "axle-2", as the lines of the brakes and the hubs of the models */
static gchar *
name_axle (guint axle,
           guint n_axles)
{
	if (axle == 0)
		return g_strdup ("front");
	return axle == n_axles - 1 ? g_strdup ("rear") : g_strdup_printf ("axle-%u", axle + 1);
}

/* the axle that @name begins with; @rest is what comes behind it */
static guint
find_axle (const gchar  *name,
           guint         n_axles,
           const gchar **rest)
{
	guint i;

	for (i = 0; i < n_axles; i++)
	{
		g_autofree gchar *axle = name_axle (i, n_axles);
		const gsize       size = strlen (axle);

		if (strncmp (name, axle, size) == 0 && (name[size] == '\0' || name[size] == '-'))
		{
			*rest = name + size;
			return i;
		}
	}
	*rest = "";
	g_return_val_if_reached (0);
}

/* -- electrics: broken or not -- */

static void
list_electrics (GObject   *system,
                GPtrArray *names)
{
	g_auto(GStrv) all = lrg_car_electrics_list_possible_faults ();

	(void) system;
	add_all (names, (const gchar *const *) all, g_strv_length (all));
}

static gdouble
get_electrics (GObject     *system,
               const gchar *part)
{
	g_auto(GStrv) broken = lrg_car_electrics_list_faults (LRG_CAR_ELECTRICS (system));

	return g_strv_contains ((const gchar *const *) broken, part) ? 1.0 : 0.0;
}

static void
set_electrics (GObject     *system,
               const gchar *part,
               gdouble      amount)
{
	if (amount >= 0.5)
		(void) lrg_car_electrics_add_fault_by_name (LRG_CAR_ELECTRICS (system), part, NULL);
	else
		(void) lrg_car_electrics_remove_fault_by_name (LRG_CAR_ELECTRICS (system), part, NULL);
}

static void
repair_electrics (GObject *system)
{
	lrg_car_electrics_repair (LRG_CAR_ELECTRICS (system));
}

/* -- cooling, in the order of LrgCoolingPart -- */

static const gchar *const cooling_parts[LRG_COOLING_PART_LAST] = {
	"radiator", "hose", "pump", "thermostat", "fan", "cap", "gasket", "block"
};

static void
list_cooling (GObject   *system,
              GPtrArray *names)
{
	(void) system;
	add_all (names, cooling_parts, G_N_ELEMENTS (cooling_parts));
}

static gdouble
get_cooling (GObject     *system,
             const gchar *part)
{
	return 1.0 - lrg_cooling_get_condition (LRG_COOLING (system), (LrgCoolingPart) find_part (cooling_parts, G_N_ELEMENTS (cooling_parts), part));
}

static void
set_cooling (GObject     *system,
             const gchar *part,
             gdouble      amount)
{
	const LrgCoolingPart is = (LrgCoolingPart) find_part (cooling_parts, G_N_ELEMENTS (cooling_parts), part);

	if (amount == 0.0)
		lrg_cooling_repair (LRG_COOLING (system), is);
	else
		lrg_cooling_set_condition (LRG_COOLING (system), is, 1.0 - amount);
}

static void
repair_cooling (GObject *system)
{
	LrgCoolingOutput is;

	lrg_cooling_read (LRG_COOLING (system), &is);
	lrg_cooling_repair (LRG_COOLING (system), LRG_COOLING_PART_LAST);
	/* as warm as what is in it, or a hot engine would be cold at once */
	(void) lrg_cooling_fill (LRG_COOLING (system), PLENTY, 0.5, is.coolant);
}

/* -- oil, in the order of LrgLubricationPart -- */

static const gchar *const oil_parts[LRG_LUBRICATION_PART_LAST] = { "sump", "filter", "pump", "bearings" };

static void
list_oil (GObject   *system,
          GPtrArray *names)
{
	(void) system;
	add_all (names, oil_parts, G_N_ELEMENTS (oil_parts));
}

static gdouble
get_oil (GObject     *system,
         const gchar *part)
{
	return 1.0 - lrg_lubrication_get_condition (LRG_LUBRICATION (system), (LrgLubricationPart) find_part (oil_parts, G_N_ELEMENTS (oil_parts), part));
}

static void
set_oil (GObject     *system,
         const gchar *part,
         gdouble      amount)
{
	const LrgLubricationPart is = (LrgLubricationPart) find_part (oil_parts, G_N_ELEMENTS (oil_parts), part);

	if (amount == 0.0)
		lrg_lubrication_repair (LRG_LUBRICATION (system), is);
	else
		lrg_lubrication_set_condition (LRG_LUBRICATION (system), is, 1.0 - amount);
}

static void
repair_oil (GObject *system)
{
	lrg_lubrication_repair (LRG_LUBRICATION (system), LRG_LUBRICATION_PART_LAST);
	(void) lrg_lubrication_fill (LRG_LUBRICATION (system), PLENTY);
}

/* -- wear: pads and discs are of an axle -- */

static const gchar *const wear_parts[LRG_CAR_WEAR_PART_LAST] = { "engine", "plugs", "belt", "clutch", "tank", "pads", "discs" };

static guint
count_axles (GObject *system)
{
	return GPOINTER_TO_UINT (g_object_get_data (system, "lrg-car-fault-axles"));
}

static void
list_wear (GObject   *system,
           GPtrArray *names)
{
	guint i, k;

	add_all (names, wear_parts, LRG_CAR_WEAR_PART_PADS);
	for (k = LRG_CAR_WEAR_PART_PADS; k < LRG_CAR_WEAR_PART_LAST; k++)
		for (i = 0; i < count_axles (system); i++)
		{
			g_autofree gchar *axle = name_axle (i, count_axles (system));

			g_ptr_array_add (names, g_strdup_printf ("%s-%s", wear_parts[k], axle));
		}
}

static LrgCarWearPart
find_wear (GObject     *system,
           const gchar *part,
           guint       *axle)
{
	const gchar *rest;
	guint        k;

	*axle = 0;
	for (k = LRG_CAR_WEAR_PART_PADS; k < LRG_CAR_WEAR_PART_LAST; k++)
		if (g_str_has_prefix (part, wear_parts[k]))
		{
			*axle = find_axle (part + strlen (wear_parts[k]) + 1, count_axles (system), &rest);
			return (LrgCarWearPart) k;
		}
	return (LrgCarWearPart) find_part (wear_parts, LRG_CAR_WEAR_PART_PADS, part);
}

static gdouble
get_wear (GObject     *system,
          const gchar *part)
{
	guint                axle;
	const LrgCarWearPart is = find_wear (system, part, &axle);

	return 1.0 - lrg_car_wear_get_condition (LRG_CAR_WEAR (system), is, axle);
}

static void
set_wear (GObject     *system,
          const gchar *part,
          gdouble      amount)
{
	guint                axle;
	const LrgCarWearPart is = find_wear (system, part, &axle);

	if (amount == 0.0)
		lrg_car_wear_repair (LRG_CAR_WEAR (system), is, axle);
	else
		lrg_car_wear_set_condition (LRG_CAR_WEAR (system), is, axle, 1.0 - amount);
}

static void
repair_wear (GObject *system)
{
	lrg_car_wear_repair (LRG_CAR_WEAR (system), LRG_CAR_WEAR_PART_LAST, LRG_CAR_WEAR_AXLES);
	lrg_car_wear_dry (LRG_CAR_WEAR (system));
}

/* -- brakes: holes in lines; half a fault is a quarter of the hole, as small ones matter -- */

static void
list_brakes (GObject   *system,
             GPtrArray *names)
{
	LrgBrakes *brakes = LRG_BRAKES (system);
	gchar     *name;
	guint      i;

	if ((lrg_brakes_get_parts (brakes) & LRG_BRAKES_PART_LINES) == 0)
		return;
	for (i = 0; (name = lrg_brakes_get_line_name (brakes, i)) != NULL; i++)
		g_ptr_array_add (names, name);
}

static gdouble
get_brakes (GObject     *system,
            const gchar *part)
{
	LrgBrakes *brakes = LRG_BRAKES (system);

	return sqrt (MIN (lrg_brakes_get_leak (brakes, (guint) lrg_brakes_find_line (brakes, part)) / CUT, 1.0));
}

static void
set_brakes (GObject     *system,
            const gchar *part,
            gdouble      amount)
{
	LrgBrakes  *brakes = LRG_BRAKES (system);
	const guint line = (guint) lrg_brakes_find_line (brakes, part);

	if (amount == 0.0)
		(void) lrg_brakes_replace_line (brakes, line);
	else
		(void) lrg_brakes_set_leak (brakes, line, CUT * amount * amount);
}

static void
repair_brakes (GObject *system)
{
	lrg_brakes_repair (LRG_BRAKES (system));
}

/* -- tires: a hole, and a burst for 1 -- */

static void
list_tires (GObject   *system,
            GPtrArray *names)
{
	LrgTireAirSpec spec;
	guint          i;

	lrg_tire_air_get_spec (LRG_TIRE_AIR (system), &spec);
	for (i = 0; i < 2 * spec.n_axles; i++)
	{
		g_autofree gchar *axle = name_axle (i / 2, spec.n_axles);

		g_ptr_array_add (names, g_strdup_printf ("%s-%s", axle, i % 2 == 0 ? "left" : "right"));
	}
}

static guint
find_tire (GObject     *system,
           const gchar *part)
{
	LrgTireAirSpec spec;
	const gchar   *side;
	guint          axle;

	lrg_tire_air_get_spec (LRG_TIRE_AIR (system), &spec);
	axle = find_axle (part, spec.n_axles, &side);
	return 2 * axle + (strcmp (side, "-right") == 0 ? 1 : 0);
}

static gdouble
get_tires (GObject     *system,
           const gchar *part)
{
	const guint      wheel = find_tire (system, part);
	LrgTireAirOutput is;

	lrg_tire_air_read (LRG_TIRE_AIR (system), &is);
	if (is.state[wheel] == LRG_TIRE_AIR_STATE_TORN)
		return 1.0;
	return MIN (sqrt (lrg_tire_air_get_hole (LRG_TIRE_AIR (system), wheel / 2, wheel % 2) / BULLET), 0.999);
}

static void
set_tires (GObject     *system,
           const gchar *part,
           gdouble      amount)
{
	LrgTireAir *air = LRG_TIRE_AIR (system);
	const guint wheel = find_tire (system, part);

	/* a hole in a torn one is a hole in another one */
	if (amount == 0.0 || (amount < 1.0 && get_tires (system, part) == 1.0))
		(void) lrg_tire_air_replace (air, wheel / 2, wheel % 2);
	if (amount == 1.0)
		(void) lrg_tire_air_burst (air, wheel / 2, wheel % 2);
	else if (amount > 0.0)
		(void) lrg_tire_air_set_hole (air, wheel / 2, wheel % 2, BULLET * amount * amount);
}

static void
repair_tires (GObject *system)
{
	lrg_tire_air_repair (LRG_TIRE_AIR (system));
}

/* -- cabin, in the order of LrgCabinFault -- */

static const gchar *const cabin_parts[LRG_CABIN_FAULT_LAST] = { "heater", "cooler", "filter", "seals" };

static void
list_cabin (GObject   *system,
            GPtrArray *names)
{
	(void) system;
	add_all (names, cabin_parts, G_N_ELEMENTS (cabin_parts));
}

static gdouble
get_cabin (GObject     *system,
           const gchar *part)
{
	return lrg_cabin_get_fault (LRG_CABIN (system), (LrgCabinFault) find_part (cabin_parts, G_N_ELEMENTS (cabin_parts), part));
}

static void
set_cabin (GObject     *system,
           const gchar *part,
           gdouble      amount)
{
	lrg_cabin_set_fault (LRG_CABIN (system), (LrgCabinFault) find_part (cabin_parts, G_N_ELEMENTS (cabin_parts), part), amount);
}

static void
repair_cabin (GObject *system)
{
	lrg_cabin_repair (LRG_CABIN (system));
}

/* -- glass: only its blades wear -- */

static void
list_glass (GObject   *system,
            GPtrArray *names)
{
	(void) system;
	g_ptr_array_add (names, g_strdup ("blades"));
}

static gdouble
get_glass (GObject     *system,
           const gchar *part)
{
	(void) part;
	return lrg_wiper_get_wear (lrg_car_glass_get_wiper (LRG_CAR_GLASS (system)));
}

static void
set_glass (GObject     *system,
           const gchar *part,
           gdouble      amount)
{
	(void) part;
	lrg_wiper_set_wear (lrg_car_glass_get_wiper (LRG_CAR_GLASS (system)), amount);
}

static void
repair_glass (GObject *system)
{
	set_glass (system, "blades", 0.0);
	/* and the washer is filled with more of the same */
	(void) lrg_car_glass_fill_washer (LRG_CAR_GLASS (system), PLENTY, lrg_car_glass_get_antifreeze (LRG_CAR_GLASS (system)));
}

/* -- the body: doors that jam, panes that break -- */

static void
list_body (GObject   *system,
           GPtrArray *names)
{
	const gchar *const *all = _lrg_car_crumple_get_names (system);
	guint               i;

	for (i = 0; all[i] != NULL; i++)
		if (g_str_has_prefix (all[i], "body/"))
			g_ptr_array_add (names, g_strdup (all[i] + 5));
}

static gdouble
get_body (GObject     *system,
          const gchar *part)
{
	g_autofree gchar *name = g_strconcat ("body/", part, NULL);

	return _lrg_car_crumple_get_broken (system, name);
}

static void
set_body (GObject     *system,
          const gchar *part,
          gdouble      amount)
{
	g_autofree gchar *name = g_strconcat ("body/", part, NULL);

	_lrg_car_crumple_set_broken (system, name, amount);
}

/* in the order of the list; electrics has more than all others together, so it comes last */
static const Kind kinds[] = {
	{ LRG_VEHICLE_SYSTEM_CRUMPLE, NULL, "body", list_body, get_body, set_body, _lrg_car_crumple_repair },
	{ LRG_VEHICLE_SYSTEM_BRAKE_FLUID, LRG_VEHICLE_SYSTEM_BRAKE_HEAT, "brakes", list_brakes, get_brakes, set_brakes, repair_brakes },
	{ LRG_VEHICLE_SYSTEM_TIRE_AIR, NULL, "tires", list_tires, get_tires, set_tires, repair_tires },
	{ LRG_VEHICLE_SYSTEM_COOLING, NULL, "cooling", list_cooling, get_cooling, set_cooling, repair_cooling },
	{ LRG_VEHICLE_SYSTEM_OIL, NULL, "oil", list_oil, get_oil, set_oil, repair_oil },
	{ LRG_VEHICLE_SYSTEM_WEAR, NULL, "wear", list_wear, get_wear, set_wear, repair_wear },
	{ LRG_VEHICLE_SYSTEM_CABIN, NULL, "cabin", list_cabin, get_cabin, set_cabin, repair_cabin },
	{ LRG_VEHICLE_SYSTEM_GLASS, NULL, "glass", list_glass, get_glass, set_glass, repair_glass },
	{ LRG_VEHICLE_SYSTEM_ELECTRIC, NULL, "electric", list_electrics, get_electrics, set_electrics, repair_electrics }
};

/* what works out @kind in this car, or NULL while it is off */
static GObject *
get_object (LrgMotorVehicleComponent *self,
            const Kind               *kind)
{
	GObject             *system = lrg_motor_vehicle_component_get_system (self, kind->system);
	LrgMotorVehicleSpec  spec;

	if (system == NULL && kind->or_else != NULL)
		system = lrg_motor_vehicle_component_get_system (self, kind->or_else);
	/* wear knows as many axles as there can be, not as there are */
	if (system != NULL && kind->list == list_wear)
	{
		lrg_motor_vehicle_def_get_spec (lrg_motor_vehicle_component_get_def (self), &spec);
		g_object_set_data (system, "lrg-car-fault-axles", GUINT_TO_POINTER (MIN (spec.n_axles, LRG_CAR_WEAR_AXLES)));
	}
	return system;
}

/* the one that @name is of, or NULL; @part is what it is called there */
static const Kind *
find_fault (LrgMotorVehicleComponent  *self,
            const gchar               *name,
            GObject                  **system,
            const gchar              **part,
            GError                   **error)
{
	const gchar *stroke = strchr (name, '/');
	guint        i, k;

	for (i = 0; stroke != NULL && i < G_N_ELEMENTS (kinds); i++)
	{
		g_autoptr(GPtrArray) names = NULL;

		if (strlen (kinds[i].prefix) != (gsize) (stroke - name) || strncmp (name, kinds[i].prefix, (gsize) (stroke - name)) != 0)
			continue;
		*system = get_object (self, &kinds[i]);
		if (*system == NULL)
		{
			g_set_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE,
			             "'%s' cannot break: the system %s of this vehicle is off", name, kinds[i].system);
			return NULL;
		}
		names = g_ptr_array_new_with_free_func (g_free);
		kinds[i].list (*system, names);
		for (k = 0; k < names->len; k++)
			if (strcmp (g_ptr_array_index (names, k), stroke + 1) == 0)
			{
				*part = stroke + 1;
				return &kinds[i];
			}
	}
	g_set_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE, "This vehicle has nothing called '%s' that can break", name);
	return NULL;
}

gchar **
lrg_motor_vehicle_component_list_faults (LrgMotorVehicleComponent *self)
{
	GPtrArray *out;
	guint      i, k;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self), NULL);

	out = g_ptr_array_new ();
	for (i = 0; i < G_N_ELEMENTS (kinds); i++)
	{
		GObject              *system = get_object (self, &kinds[i]);
		g_autoptr(GPtrArray)  names = NULL;

		if (system == NULL)
			continue;
		names = g_ptr_array_new_with_free_func (g_free);
		kinds[i].list (system, names);
		for (k = 0; k < names->len; k++)
			g_ptr_array_add (out, g_strconcat (kinds[i].prefix, "/", g_ptr_array_index (names, k), NULL));
	}
	g_ptr_array_add (out, NULL);
	return (gchar **) g_ptr_array_free (out, FALSE);
}

gdouble
lrg_motor_vehicle_component_get_fault (LrgMotorVehicleComponent *self,
                                       const gchar              *name)
{
	const Kind  *kind;
	const gchar *part;
	GObject     *system;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self), 0.0);
	g_return_val_if_fail (name != NULL, 0.0);

	kind = find_fault (self, name, &system, &part, NULL);
	return kind != NULL ? CLAMP (kind->get (system, part), 0.0, 1.0) : 0.0;
}

gboolean
lrg_motor_vehicle_component_set_fault (LrgMotorVehicleComponent  *self,
                                       const gchar               *name,
                                       gdouble                    amount,
                                       GError                   **error)
{
	const Kind  *kind;
	const gchar *part;
	GObject     *system;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!(amount >= 0.0 && amount <= 1.0))
	{
		g_set_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE, "How badly '%s' is broken goes from 0 to 1", name);
		return FALSE;
	}
	kind = find_fault (self, name, &system, &part, error);
	if (kind == NULL)
		return FALSE;
	kind->set (system, part, amount);
	return TRUE;
}

void
lrg_motor_vehicle_component_repair (LrgMotorVehicleComponent *self)
{
	guint i;

	g_return_if_fail (LRG_IS_MOTOR_VEHICLE_COMPONENT (self));

	for (i = 0; i < G_N_ELEMENTS (kinds); i++)
	{
		GObject *system = get_object (self, &kinds[i]);

		if (system != NULL)
			kinds[i].repair (system);
	}
}
