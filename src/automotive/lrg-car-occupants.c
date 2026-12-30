/* lrg-car-occupants.c - the people on the front seats of a car
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * It tells each LrgOccupant what an accelerometer on its seat shows: how much the speed of
 * that point was changed by the step of the physics, without what gravity did.  The speed
 * before a step is noted in before () and used in after () of the same step, so nothing of
 * that has to be saved, and a car that is put somewhere else between two steps has not
 * crashed.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../core/lrg-math3d.h"
#include "../physics/lrg-dynamics-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-car-occupants-private.h"
#include "lrg-vehicle-systems.h"

#define STATE_VERSION 1u
#define SEATS         ((guint) LRG_OCCUPANT_SEAT_LAST)
#define DEGREES       (180.0 / G_PI)

/* What a file may say of a seat; a bit in Part.said. */
enum
{
	SAID_HIP = 1 << 0,
	SAID_WHEEL = 1 << 1,
	SAID_COLUMN = 1 << 2,
	SAID_BAG_AT = 1 << 3,
	SAID_BAG_RISE = 1 << 4,
	SAID_DASH = 1 << 5,
	SAID_SCREEN = 1 << 6,
	SAID_ROOF = 1 << 7,
	SAID_TILT = 1 << 8
};

/* `occupants:' of a vehicle file. */
typedef struct
{
	LrgOccupantSpec seats[LRG_OCCUPANT_SEAT_LAST];     /* numbers that are not places are right already */
	guint           said[LRG_OCCUPANT_SEAT_LAST];
} Part;

#define CAR_TYPE_OCCUPANTS (car_occupants_get_type ())
G_DECLARE_FINAL_TYPE (CarOccupants, car_occupants, CAR, OCCUPANTS, GObject)

struct _CarOccupants
{
	GObject      parent_instance;
	Part         part;
	LrgOccupant *seats[LRG_OCCUPANT_SEAT_LAST];
	/* within a step only */
	gboolean     noted;
	gfloat       speed[LRG_OCCUPANT_SEAT_LAST][3];
};

static void car_occupants_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (CarOccupants, car_occupants, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, car_occupants_stateful_init))

/* ==== the file ==== */

static const gchar *const seat_names[] = { "driver", "passenger" };

static gboolean
read_map (TerrainReader  *rd,
          YamlMapping    *from,
          const gchar    *path,
          const gchar    *key,
          YamlMapping   **out)
{
	*out = NULL;
	if (!yaml_mapping_has_member (from, key))
		return TRUE;
	if (yaml_node_get_node_type (yaml_mapping_get_member (from, key)) != YAML_NODE_MAPPING)
		return _lrg_terrain_rd_fail (rd, path, "has to be a map");
	*out = yaml_node_get_mapping (yaml_mapping_get_member (from, key));
	return TRUE;
}

static gboolean
read_pair (TerrainReader *rd,
           YamlMapping   *map,
           const gchar   *key,
           gdouble       *out)
{
	g_autofree gchar *path = g_strconcat ("/occupants/", key, NULL);
	gfloat            at[2];
	guint             n;

	if (!yaml_mapping_has_member (map, key))
		return TRUE;
	if (!_lrg_terrain_rd_numbers (rd, yaml_mapping_get_member (map, key), path, 2, 2, at, &n))
		return FALSE;
	if (!(fabsf (at[0]) <= 100.0f && fabsf (at[1]) <= 100.0f))
		return _lrg_terrain_rd_fail (rd, path, "is not on any vehicle");
	out[0] = (gdouble) at[0];
	out[1] = (gdouble) at[1];
	return TRUE;
}

static gboolean
read_bag (TerrainReader   *rd,
          YamlMapping     *seat,
          const gchar     *above,
          LrgOccupantSpec *spec,
          guint           *said)
{
	static const gchar *const keys[] = { "volume", "depth", "radius", "at", "rise", "time", "pressure", "vent", NULL };
	g_autofree gchar         *path = g_strconcat (above, "/airbag", NULL);
	YamlMapping              *map;
	gdouble                   litres = 1000.0 * spec->bag_volume, rise = 0.0, ms = 1000.0 * spec->bag_time, kpa = 0.001 * spec->bag_pressure, cm2 = 1e4 * spec->bag_vent;

	if (!read_map (rd, seat, path, "airbag", &map))
		return FALSE;
	if (map == NULL)
		return TRUE;
	if (!_lrg_car_read_only (rd, map, path, keys) || !_lrg_car_read_number (rd, map, path, "volume", 0.0, 400.0, &litres) ||
	    !_lrg_car_read_number (rd, map, path, "depth", 0.05, 0.8, &spec->bag_depth) || !_lrg_car_read_number (rd, map, path, "radius", 0.05, 0.6, &spec->bag_radius) ||
	    !_lrg_car_read_place (rd, map, path, "at", spec->bag_at) || !_lrg_car_read_number (rd, map, path, "rise", -90.0, 90.0, &rise) ||
	    !_lrg_car_read_number (rd, map, path, "time", 5.0, 200.0, &ms) || !_lrg_car_read_number (rd, map, path, "pressure", 0.0, 200.0, &kpa) ||
	    !_lrg_car_read_number (rd, map, path, "vent", 0.0, 500.0, &cm2))
		return FALSE;
	spec->bag_volume = 0.001 * litres;
	spec->bag_time = 0.001 * ms;
	spec->bag_pressure = 1000.0 * kpa;
	spec->bag_vent = 1e-4 * cm2;
	if (yaml_mapping_has_member (map, "at"))
		*said |= SAID_BAG_AT;
	if (yaml_mapping_has_member (map, "rise"))
	{
		spec->bag_rise = rise / DEGREES;
		*said |= SAID_BAG_RISE;
	}
	return TRUE;
}

static gpointer
read_part (TerrainReader             *rd,
           YamlNode                  *node,
           const LrgMotorVehicleSpec *spec,
           gdouble                    mass)
{
	static const gchar *const keys[] = { "driver", "passenger", "dash", "screen", "tilt", "roof", NULL };
	static const gchar *const seat_keys[] = { "hip", "wheel", "column", "radius", "mass", "recline", "knees", "door", "belt", "airbag", NULL };
	static const gchar *const belt_keys[] = { "slack", "limit", "pull", NULL };
	g_autofree Part          *part = g_new0 (Part, 1);
	YamlMapping              *map, *one, *belt;
	gdouble                   dash[2] = { 0.0, 0.0 }, screen[2] = { 0.0, 0.0 }, tilt = 0.0, roof = 0.0;
	guint                     i, all = 0;

	(void) spec;
	(void) mass;
	for (i = 0; i < SEATS; i++)
		lrg_occupant_spec_init (&part->seats[i], (LrgOccupantSeat) i, NULL);
	if (node == NULL)
		return g_steal_pointer (&part);
	if (yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
	{
		(void) _lrg_terrain_rd_fail (rd, "/occupants", "has to be a map");
		return NULL;
	}
	map = yaml_node_get_mapping (node);
	if (!_lrg_car_read_only (rd, map, "/occupants", keys) || !_lrg_car_read_number (rd, map, "/occupants", "tilt", 6.0, 90.0, &tilt) ||
	    !_lrg_car_read_number (rd, map, "/occupants", "roof", -100.0, 100.0, &roof) || !read_pair (rd, map, "dash", dash) ||
	    !read_pair (rd, map, "screen", screen))
		return NULL;
	all |= yaml_mapping_has_member (map, "dash") ? SAID_DASH : 0;
	all |= yaml_mapping_has_member (map, "screen") ? SAID_SCREEN : 0;
	all |= yaml_mapping_has_member (map, "roof") ? SAID_ROOF : 0;
	all |= yaml_mapping_has_member (map, "tilt") ? SAID_TILT : 0;
	for (i = 0; i < SEATS; i++)
	{
		g_autofree gchar *path = g_strconcat ("/occupants/", seat_names[i], NULL), *strap = g_strconcat (path, "/belt", NULL);
		LrgOccupantSpec  *is = &part->seats[i];
		gdouble           column = 0.0, recline = DEGREES * is->recline;

		part->said[i] = all;
		memcpy (is->dash, dash, sizeof dash);
		memcpy (is->screen, screen, sizeof screen);
		is->roof = roof;
		if ((all & SAID_TILT) != 0)
			is->screen_tilt = tilt / DEGREES;
		if (!read_map (rd, map, path, seat_names[i], &one))
			return NULL;
		if (one == NULL)
			continue;
		if (!_lrg_car_read_only (rd, one, path, seat_keys) || !_lrg_car_read_place (rd, one, path, "hip", is->hip) || !_lrg_car_read_place (rd, one, path, "wheel", is->wheel) ||
		    !_lrg_car_read_number (rd, one, path, "column", -10.0, 80.0, &column) || !_lrg_car_read_number (rd, one, path, "radius", 0.05, 0.4, &is->wheel_radius) ||
		    !_lrg_car_read_number (rd, one, path, "mass", 30.0, 200.0, &is->mass) || !_lrg_car_read_number (rd, one, path, "recline", 0.0, 50.0, &recline) ||
		    !_lrg_car_read_number (rd, one, path, "knees", 0.0, 1.0, &is->knee_gap) || !_lrg_car_read_number (rd, one, path, "door", 0.0, 2.0, &is->door_gap) ||
		    !read_map (rd, one, strap, "belt", &belt) || !read_bag (rd, one, path, is, &part->said[i]))
			return NULL;
		is->recline = recline / DEGREES;
		if (belt != NULL && (!_lrg_car_read_only (rd, belt, strap, belt_keys) || !_lrg_car_read_number (rd, belt, strap, "slack", 0.0, 0.3, &is->slack) ||
		                     !_lrg_car_read_number (rd, belt, strap, "limit", 0.0, 20000.0, &is->limit) || !_lrg_car_read_number (rd, belt, strap, "pull", 0.0, 5000.0, &is->pretension)))
			return NULL;
		part->said[i] |= yaml_mapping_has_member (one, "hip") ? SAID_HIP : 0;
		if (yaml_mapping_has_member (one, "wheel"))
		{
			part->said[i] |= SAID_WHEEL;
			is->has_wheel = TRUE;
		}
		if (yaml_mapping_has_member (one, "column"))
		{
			part->said[i] |= SAID_COLUMN;
			is->column = column / DEGREES;
		}
	}
	return g_steal_pointer (&part);
}

/* ==== where things are ==== */

/* Where the entity @name is in the frame of the car, and where its y axis points; by its
 * places in its parents, so it does not matter where in the world the car is. */
static gboolean
find_thing (LrgCarCase  *of,
            const gchar *name,
            gdouble     *at,
            gdouble     *up)
{
	LrgEntity3D *is = of->entity != NULL ? lrg_entity3d_find_child (of->entity, name, TRUE) : NULL;
	gfloat       place[3] = { 0.0f, 0.0f, 0.0f }, way[3] = { 0.0f, 1.0f, 0.0f };
	guint        k;

	if (is == NULL)
		return FALSE;
	for (; is != NULL && is != of->entity; is = lrg_entity3d_get_parent (is))
	{
		gfloat by[3], turn[4], size[3];

		lrg_entity3d_get_position (is, by);
		lrg_entity3d_get_rotation (is, turn);
		lrg_entity3d_get_scale (is, size);
		for (k = 0; k < 3; k++)
			place[k] *= size[k];
		lrg_math3d_quat_rotate_vector (turn, place, place);
		lrg_math3d_quat_rotate_vector (turn, way, way);
		for (k = 0; k < 3; k++)
			place[k] += by[k];
	}
	for (k = 0; k < 3; k++)
	{
		at[k] = (gdouble) place[k];
		up[k] = (gdouble) way[k];
	}
	return TRUE;
}

/* What the file says comes first, then what is seen of the car, then what is usual about
 * the hips. */
static void
place_seat (const Part      *part,
            LrgCarCase      *of,
            guint            seat,
            LrgOccupantSpec *out)
{
	const LrgOccupantSpec *is = &part->seats[seat];
	const guint            said = part->said[seat];
	LrgOccupantSpec        usual;
	gdouble                hip[3], at[3], up[3];

	memcpy (hip, is->hip, sizeof hip);
	if ((said & SAID_HIP) == 0)
	{
		if (find_thing (of, "driver", at, up))
			memcpy (hip, at, sizeof hip);
		else if ((part->said[0] & SAID_HIP) != 0)
			memcpy (hip, part->seats[0].hip, sizeof hip);
		else
			hip[2] = part->seats[0].hip[2];
		/* the passenger sits beside, on the other side */
		if (seat == LRG_OCCUPANT_SEAT_PASSENGER)
			hip[2] = -hip[2];
	}
	lrg_occupant_spec_init (&usual, (LrgOccupantSeat) seat, hip);
	*out = *is;
	memcpy (out->hip, hip, sizeof hip);
	memcpy (out->belt_upper, usual.belt_upper, sizeof usual.belt_upper);
	memcpy (out->belt_outer, usual.belt_outer, sizeof usual.belt_outer);
	memcpy (out->belt_buckle, usual.belt_buckle, sizeof usual.belt_buckle);
	if ((said & SAID_WHEEL) == 0)
		memcpy (out->wheel, usual.wheel, sizeof usual.wheel);
	if (seat == LRG_OCCUPANT_SEAT_DRIVER && (said & (SAID_WHEEL | SAID_COLUMN)) != (SAID_WHEEL | SAID_COLUMN) && find_thing (of, "steering-wheel", at, up))
	{
		if ((said & SAID_WHEEL) == 0)
			memcpy (out->wheel, at, sizeof at);
		if ((said & SAID_COLUMN) == 0 && up[0] < -0.1)
			out->column = lrg_det_atan2 (up[1], -up[0]);
	}
	if ((said & SAID_DASH) == 0)
	{
		memcpy (out->dash, usual.dash, sizeof usual.dash);
		if (find_thing (of, "dashboard", at, up))
			memcpy (out->dash, at, sizeof out->dash);
	}
	if ((said & SAID_SCREEN) == 0)
	{
		memcpy (out->screen, usual.screen, sizeof usual.screen);
		if (find_thing (of, "windscreen", at, up))
			memcpy (out->screen, at, sizeof out->screen);
	}
	if ((said & SAID_ROOF) == 0)
		out->roof = usual.roof;
	if ((said & SAID_BAG_AT) == 0)
	{
		out->bag_at[0] = out->has_wheel ? out->wheel[0] : out->dash[0];
		out->bag_at[1] = out->has_wheel ? out->wheel[1] : out->dash[1];
		out->bag_at[2] = out->has_wheel ? out->wheel[2] : out->hip[2];
	}
	if ((said & SAID_BAG_RISE) == 0)
		out->bag_rise = out->has_wheel ? out->column : usual.bag_rise;
}

/* ==== steps ==== */

/* People get in and out, and put their belts on.  Nobody rides on a trailer. */
static void
seat_people (CarOccupants *self,
             LrgCarCase   *of)
{
	guint i;

	for (i = 0; i < SEATS; i++)
	{
		if ((of->people & (1u << i)) == 0 || of->spec->power == LRG_MOTOR_POWER_NONE)
			g_clear_object (&self->seats[i]);
		else if (self->seats[i] == NULL)
		{
			g_autoptr(GError) error = NULL;
			LrgOccupantSpec   spec;

			place_seat (&self->part, of, i, &spec);
			self->seats[i] = lrg_occupant_new (&spec, &error);
			if (self->seats[i] == NULL)
			{
				/* a car whose parts are where nobody can sit: say so, and sit as usual */
				g_warning ("motor-vehicle3d: the %s: %s", seat_names[i], error->message);
				lrg_occupant_spec_init (&spec, (LrgOccupantSeat) i, NULL);
				self->seats[i] = lrg_occupant_new (&spec, NULL);
			}
		}
		if (self->seats[i] != NULL)
			lrg_occupant_set_belted (self->seats[i], (of->unbelted & (1u << i)) == 0);
	}
}

/* How fast the seat goes, in the world; its place on it is the hips. */
static gboolean
note_speeds (CarOccupants *self,
             LrgCarCase   *of,
             gfloat        out[LRG_OCCUPANT_SEAT_LAST][3],
             gfloat       *turn)
{
	LrgDynamicsWorld *world = NULL;
	const guint       body = lrg_motor_vehicle_get_body (of->vehicle, &world);
	LrgSolverBody     solid;
	gfloat            speed[3], spin[3], at[3];
	guint             i, k;

	if (body == LRG_PHYSICS_NO_BODY || !lrg_dynamics_world_get_linear_velocity (world, body, speed, NULL) || !lrg_dynamics_world_get_angular_velocity (world, body, spin, NULL) ||
	    !lrg_dynamics_world_get_orientation (world, body, turn, NULL) || !lrg_dynamics_world_get_solver_body (world, body, &solid, NULL))
		return FALSE;
	for (i = 0; i < SEATS; i++)
	{
		LrgOccupantSpec spec;

		memcpy (out[i], speed, sizeof speed);
		if (self->seats[i] == NULL)
			continue;
		lrg_occupant_get_spec (self->seats[i], &spec);
		for (k = 0; k < 3; k++)
			at[k] = (gfloat) spec.hip[k] - solid.com_local[k];
		lrg_math3d_quat_rotate_vector (turn, at, at);
		out[i][0] += spin[1] * at[2] - spin[2] * at[1];
		out[i][1] += spin[2] * at[0] - spin[0] * at[2];
		out[i][2] += spin[0] * at[1] - spin[1] * at[0];
	}
	return TRUE;
}

static void
before (GObject    *object,
        LrgCarCase *of,
        gdouble     seconds)
{
	CarOccupants *self = CAR_OCCUPANTS (object);
	gfloat        turn[4];

	(void) seconds;
	seat_people (self, of);
	self->noted = note_speeds (self, of, self->speed, turn);
	if (self->seats[LRG_OCCUPANT_SEAT_DRIVER] != NULL && of->controls->ignition && !lrg_occupant_get_belted (self->seats[LRG_OCCUPANT_SEAT_DRIVER]))
		of->reading->warnings |= LRG_CAR_WARNING_BELT;
}

static void
after (GObject    *object,
       LrgCarCase *of,
       gdouble     seconds)
{
	CarOccupants     *self = CAR_OCCUPANTS (object);
	LrgDynamicsWorld *world = NULL;
	gfloat            speed[LRG_OCCUPANT_SEAT_LAST][3], turn[4], back[4], down[3] = { 0.0f, -9.81f, 0.0f };
	guint             i, k;

	if (!self->noted || !(seconds > 0.0) || !note_speeds (self, of, speed, turn))
		return;
	self->noted = FALSE;
	(void) lrg_motor_vehicle_get_body (of->vehicle, &world);
	lrg_dyn_world_get_gravity (world, down);
	lrg_math3d_quat_invert (turn, back);
	for (i = 0; i < SEATS; i++)
	{
		gfloat  felt[3];
		gdouble by[3];

		if (self->seats[i] == NULL)
			continue;
		for (k = 0; k < 3; k++)
			felt[k] = (speed[i][k] - self->speed[i][k]) / (gfloat) seconds - down[k];
		lrg_math3d_quat_rotate_vector (back, felt, felt);
		for (k = 0; k < 3; k++)
			by[k] = (gdouble) felt[k];
		lrg_occupant_step (self->seats[i], by, MIN (seconds, 1.0));
	}
}

static GObject *
make (LrgCarCase     *of,
      gconstpointer   data,
      GError        **error)
{
	CarOccupants *self = (CarOccupants *) g_object_new (CAR_TYPE_OCCUPANTS, NULL);

	(void) error;
	self->part = *(const Part *) data;
	seat_people (self, of);
	return G_OBJECT (self);
}

const LrgCarSystemClass _lrg_car_occupants_row = {
	{ LRG_VEHICLE_SYSTEM_OCCUPANTS },
	"occupants",
	read_part,
	g_free,
	make,
	NULL,
	before,
	after,
	NULL,
	NULL,
	NULL
};

LrgOccupant *
_lrg_car_occupants_get (GObject        *object,
                        LrgOccupantSeat seat)
{
	return CAR_IS_OCCUPANTS (object) && (guint) seat < SEATS ? CAR_OCCUPANTS (object)->seats[seat] : NULL;
}

/* ==== state ==== */

static const gchar *
car_occupants_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "car-occupants";
}

static void
car_occupants_save_state (LrgSimStateful *stateful,
                          LrgStateBuffer *buffer)
{
	CarOccupants *self = CAR_OCCUPANTS (stateful);
	guint         i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	for (i = 0; i < SEATS; i++)
	{
		lrg_state_buffer_write_boolean (buffer, self->seats[i] != NULL);
		if (self->seats[i] != NULL)
			lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->seats[i]), buffer);
	}
}

static gboolean
car_occupants_load_state (LrgSimStateful  *stateful,
                          LrgStateBuffer  *buffer,
                          GError         **error)
{
	CarOccupants  *self = CAR_OCCUPANTS (stateful);
	const guint32  version = lrg_state_buffer_read_uint32 (buffer);
	LrgOccupant   *seats[LRG_OCCUPANT_SEAT_LAST] = { NULL };
	gboolean       good = TRUE;
	guint          i;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION)
	{
		g_set_error_literal (error, LRG_OCCUPANT_ERROR, LRG_OCCUPANT_ERROR_STATE, "the state of the people in a car is damaged or of another version");
		return FALSE;
	}
	/* all of them, or none */
	for (i = 0; i < SEATS && good; i++)
	{
		LrgOccupantSpec spec;

		if (!lrg_state_buffer_read_boolean (buffer))
			continue;
		lrg_occupant_spec_init (&spec, (LrgOccupantSeat) i, NULL);
		seats[i] = lrg_occupant_new (&spec, NULL);
		good = lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (seats[i]), buffer, error);
	}
	good = good && lrg_state_buffer_check (buffer, error);
	for (i = 0; i < SEATS; i++)
	{
		if (good)
			g_set_object (&self->seats[i], seats[i]);
		g_clear_object (&seats[i]);
	}
	return good;
}

static void
car_occupants_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = car_occupants_get_state_id;
	iface->save_state = car_occupants_save_state;
	iface->load_state = car_occupants_load_state;
}

static void
car_occupants_finalize (GObject *object)
{
	CarOccupants *self = CAR_OCCUPANTS (object);
	guint         i;

	for (i = 0; i < SEATS; i++)
		g_clear_object (&self->seats[i]);
	G_OBJECT_CLASS (car_occupants_parent_class)->finalize (object);
}

static void
car_occupants_class_init (CarOccupantsClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = car_occupants_finalize;
}

static void
car_occupants_init (CarOccupants *self)
{
	(void) self;
}
