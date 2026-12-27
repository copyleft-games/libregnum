/* lrg-drive-train.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * All speeds after a step are found together.  Each torque is the slope of a convex
 * function of the speeds: a bearing, a belt that slips, a fan, a motor.  So there is
 * one answer, whatever the order of the parts, and Newton's way with a line search
 * comes to it.  What does not slip is a very stiff drag that only acts on slip; that
 * gives way a little, so it is done again from the torques that came out, and then what
 * holds does hold.
 *
 * What a torque does is reckoned with the mean of the speeds before and after: the
 * sum of all work is then the change of the kinetic energy to the last bit but
 * rounding, for any step.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../electric/lrg-circuit-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-machine-private.h"

#define STATE_VERSION 1
#define ROUNDS        60
#define AGAIN         20
/* how much stiffer than its masses is what does not slip: more would drown in the
 * rounding, less would creep */
#define STIFF         1e6

#define SLOT(id)         ((id) & 0xffffu)
#define ID(serial, slot) ((guint) (serial) << 16 | (guint) (slot))
#define THING(self, i)   (&g_array_index ((self)->things, Thing, (i)))

typedef enum
{
	NOTHING,
	SHAFT,
	LINK,
	MOTOR
} Which;

typedef struct
{
	Which         which;
	guint16       serial;
	LrgDriveShaft shaft;      /* with its speed now */
	LrgDriveLink  link;
	LrgDriveMotor motor;
	gdouble       turned;
	gdouble       supply;     /* V */
	gdouble       supply_ohms;
	gdouble       torque;     /* of a link on its second side, for its own friction */
	/* of the last step, to be read; and what the step works with */
	LrgDriveReading now;
	guint         place;
	gdouble       next;
	gdouble       stiff;
	/* torques without any slip: of a shaft its bearing and its work, of a link what it
	 * carries and what its other ends lose */
	gdouble       hold[3];
} Thing;

struct _LrgDriveTrain
{
	GObject        parent_instance;

	GArray        *things;    /* Thing; the first is never used */
	guint          lowest;    /* no free one below */
	guint          n_things;
	guint         *shafts;    /* their slots, by place */
	guint          n_shafts;
	LrgSparse     *sparse;
	gboolean       loose;     /* the pattern is not that of the things */
	LrgDriveLedger ledger;
};

static void lrg_drive_train_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDriveTrain, lrg_drive_train, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_drive_train_stateful_init))

G_DEFINE_QUARK (lrg-drive-train-error-quark, lrg_drive_train_error)

GType
lrg_drive_law_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_DRIVE_LAW_CONSTANT, "LRG_DRIVE_LAW_CONSTANT", "constant" },
			{ LRG_DRIVE_LAW_LINEAR, "LRG_DRIVE_LAW_LINEAR", "linear" },
			{ LRG_DRIVE_LAW_FAN, "LRG_DRIVE_LAW_FAN", "fan" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgDriveLaw", values));
	}
	return type;
}

GType
lrg_drive_link_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_DRIVE_LINK_GEAR, "LRG_DRIVE_LINK_GEAR", "gear" },
			{ LRG_DRIVE_LINK_BELT, "LRG_DRIVE_LINK_BELT", "belt" },
			{ LRG_DRIVE_LINK_CLUTCH, "LRG_DRIVE_LINK_CLUTCH", "clutch" },
			{ LRG_DRIVE_LINK_FREEWHEEL, "LRG_DRIVE_LINK_FREEWHEEL", "freewheel" },
			{ LRG_DRIVE_LINK_DIFFERENTIAL, "LRG_DRIVE_LINK_DIFFERENTIAL", "differential" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgDriveLinkKind", values));
	}
	return type;
}

/* ==========================================================================
 * What can be
 * ========================================================================== */

#define MOST_SPEED 1e6            /* rad/s: no shaft turns faster, whatever drives it */

static gboolean
is_from (gdouble value,
         gdouble least,
         gdouble most)
{
	return isfinite (value) && value >= least && value <= most;
}

/* Whether @speed is one that something is given by, or 0 for none: what is divided by it
 * must stay a number. */
static gboolean
is_end (gdouble speed)
{
	return speed == 0.0 || is_from (speed, 1e-9, MOST_SPEED);
}

static gboolean
is_shaft_sane (const LrgDriveShaft *shaft)
{
	return is_from (shaft->inertia, 1e-9, 1e12) && is_from (shaft->speed, -MOST_SPEED, MOST_SPEED) && is_from (shaft->friction, 0.0, 1e12) &&
	       is_from (shaft->drag, 0.0, 1e12) && is_from (shaft->load, 0.0, 1e12) && is_end (shaft->load_speed) &&
	       (guint) shaft->law <= LRG_DRIVE_LAW_FAN && is_from (shaft->drive, -1e12, 1e12) && is_end (shaft->drive_speed) &&
	       is_from (shaft->torque, -1e12, 1e12);
}

static gboolean
is_link_sane (const LrgDriveLink *link)
{
	return (guint) link->kind <= LRG_DRIVE_LINK_DIFFERENTIAL && (link->ratio == 0.0 || is_from (fabs (link->ratio), 1e-6, 1e6)) &&
	       is_from (link->efficiency, 0.0, 1.0) && is_from (link->most, 0.0, 1e12) && is_from (link->engaged, 0.0, 1.0);
}

static gboolean
is_motor_sane (const LrgDriveMotor *motor)
{
	return is_from (motor->volts_by_speed, -1e9, 1e9) && is_from (motor->ohms, 1e-9, 1e12);
}

static gboolean
is_supply_sane (gdouble volts,
                gdouble ohms)
{
	return is_from (volts, -1e12, 1e12) && ohms >= 0.0;
}

gboolean
lrg_drive_motor_init (LrgDriveMotor *motor,
                      guint          shaft,
                      gdouble        volts,
                      gdouble        watts,
                      gdouble        rpm,
                      gdouble        efficiency)
{
	g_return_val_if_fail (motor != NULL, FALSE);

	memset (motor, 0, sizeof *motor);
	if (!is_from (volts, 1e-3, 1e7) || !is_from (watts, 1e-3, 1e10) || !is_from (rpm, 1e-3, 1e6) || !is_from (efficiency, 0.01, 0.999))
		return FALSE;
	motor->shaft = shaft;
	/* it takes P / (n V) amperes, and what of its volts is not lost in the winding
	 * is made by its turning */
	motor->volts_by_speed = efficiency * volts / (rpm * (2.0 * G_PI / 60.0));
	motor->ohms = efficiency * (1.0 - efficiency) * volts * volts / watts;
	return is_motor_sane (motor);
}

/* ==========================================================================
 * Things
 * ========================================================================== */

static Thing *
find (LrgDriveTrain *self,
      guint          id,
      Which          which)
{
	Thing *thing;

	if (SLOT (id) == 0 || SLOT (id) >= self->things->len)
		return NULL;
	thing = THING (self, SLOT (id));
	return thing->which != NOTHING && ID (thing->serial, SLOT (id)) == id && (which == NOTHING || thing->which == which) ? thing : NULL;
}

/* A new one, or NULL. */
static Thing *
make (LrgDriveTrain  *self,
      Which           which,
      guint          *out_id,
      GError        **error)
{
	Thing  *thing;
	guint16 serial;
	guint   i;

	if (self->n_things >= LRG_DRIVE_TRAIN_MOST)
	{
		g_set_error (error, LRG_DRIVE_TRAIN_ERROR, LRG_DRIVE_TRAIN_ERROR_FULL, "There are %d things in the train already", LRG_DRIVE_TRAIN_MOST);
		return NULL;
	}
	for (i = self->lowest; i < self->things->len && THING (self, i)->which != NOTHING; i++)
		;
	if (i == self->things->len)
		g_array_set_size (self->things, i + 1);
	self->lowest = i + 1;
	thing = THING (self, i);
	serial = thing->serial;
	memset (thing, 0, sizeof *thing);
	thing->serial = serial;
	thing->which = which;
	self->n_things++;
	self->loose = TRUE;
	*out_id = ID (serial, i);
	return thing;
}

static void
drop (LrgDriveTrain *self,
      guint          slot)
{
	THING (self, slot)->which = NOTHING;
	/* its number is not that of what takes its place */
	THING (self, slot)->serial++;
	self->lowest = MIN (self->lowest, slot);
	self->n_things--;
	self->loose = TRUE;
}

static void
refuse (GError      **error,
        const gchar  *what)
{
	g_set_error (error, LRG_DRIVE_TRAIN_ERROR, LRG_DRIVE_TRAIN_ERROR_VALUE, "There can be no such %s", what);
}

guint
lrg_drive_train_add_shaft (LrgDriveTrain        *self,
                           const LrgDriveShaft  *shaft,
                           GError              **error)
{
	Thing *thing;
	guint  id;

	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (self), 0);
	g_return_val_if_fail (shaft != NULL, 0);

	if (!is_shaft_sane (shaft))
	{
		refuse (error, "shaft");
		return 0;
	}
	thing = make (self, SHAFT, &id, error);
	if (thing == NULL)
		return 0;
	thing->shaft = *shaft;
	thing->now.speed = shaft->speed;
	return id;
}

static gboolean
has_ends (LrgDriveTrain      *self,
          const LrgDriveLink *link)
{
	const gboolean two = link->kind == LRG_DRIVE_LINK_DIFFERENTIAL;

	if (find (self, link->a, SHAFT) == NULL || link->a == link->b || (link->b != 0 && find (self, link->b, SHAFT) == NULL))
		return FALSE;
	return two ? link->b != 0 && find (self, link->c, SHAFT) != NULL && link->c != link->a && link->c != link->b : link->c == 0;
}

guint
lrg_drive_train_add_link (LrgDriveTrain       *self,
                          const LrgDriveLink  *link,
                          GError             **error)
{
	Thing *thing;
	guint  id;

	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (self), 0);
	g_return_val_if_fail (link != NULL, 0);

	if (!is_link_sane (link))
	{
		refuse (error, "link");
		return 0;
	}
	if (!has_ends (self, link))
	{
		g_set_error (error, LRG_DRIVE_TRAIN_ERROR, LRG_DRIVE_TRAIN_ERROR_SHAFT, "A link needs shafts that are there, and not one of them twice");
		return 0;
	}
	thing = make (self, LINK, &id, error);
	if (thing == NULL)
		return 0;
	thing->link = *link;
	if (link->ratio == 0.0)
		thing->link.ratio = 1.0;
	if (link->efficiency == 0.0)
		thing->link.efficiency = 1.0;
	return id;
}

guint
lrg_drive_train_add_motor (LrgDriveTrain        *self,
                           const LrgDriveMotor  *motor,
                           GError              **error)
{
	Thing *thing;
	guint  id;

	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (self), 0);
	g_return_val_if_fail (motor != NULL, 0);

	if (!is_motor_sane (motor))
	{
		refuse (error, "motor");
		return 0;
	}
	if (find (self, motor->shaft, SHAFT) == NULL)
	{
		g_set_error (error, LRG_DRIVE_TRAIN_ERROR, LRG_DRIVE_TRAIN_ERROR_SHAFT, "A motor needs a shaft that is there");
		return 0;
	}
	thing = make (self, MOTOR, &id, error);
	if (thing == NULL)
		return 0;
	thing->motor = *motor;
	thing->supply_ohms = INFINITY;
	return id;
}

gboolean
lrg_drive_train_remove (LrgDriveTrain *self,
                        guint          id)
{
	Thing *thing;
	guint  i;

	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (self), FALSE);

	thing = find (self, id, NOTHING);
	if (thing == NULL)
		return FALSE;
	if (thing->which == SHAFT)
		for (i = 1; i < self->things->len; i++)
		{
			const Thing *other = THING (self, i);

			if ((other->which == LINK && (other->link.a == id || other->link.b == id || other->link.c == id)) ||
			    (other->which == MOTOR && other->motor.shaft == id))
				drop (self, i);
		}
	drop (self, SLOT (id));
	return TRUE;
}

/* ==========================================================================
 * Changing things
 * ========================================================================== */

gboolean
lrg_drive_train_get_shaft (LrgDriveTrain *self,
                           guint          id,
                           LrgDriveShaft *out)
{
	const Thing *thing;

	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	thing = find (self, id, SHAFT);
	if (thing != NULL)
		*out = thing->shaft;
	return thing != NULL;
}

gboolean
lrg_drive_train_set_shaft (LrgDriveTrain       *self,
                           guint                id,
                           const LrgDriveShaft *shaft)
{
	Thing *thing;

	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (self), FALSE);
	g_return_val_if_fail (shaft != NULL, FALSE);

	thing = find (self, id, SHAFT);
	if (thing == NULL || !is_shaft_sane (shaft))
		return FALSE;
	thing->shaft = *shaft;
	thing->now.speed = shaft->speed;
	return TRUE;
}

gboolean
lrg_drive_train_get_link (LrgDriveTrain *self,
                          guint          id,
                          LrgDriveLink  *out)
{
	const Thing *thing;

	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	thing = find (self, id, LINK);
	if (thing != NULL)
		*out = thing->link;
	return thing != NULL;
}

gboolean
lrg_drive_train_set_engaged (LrgDriveTrain *self,
                             guint          id,
                             gdouble        engaged)
{
	Thing *thing;

	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (self), FALSE);

	thing = find (self, id, LINK);
	if (thing == NULL || !isfinite (engaged))
		return FALSE;
	thing->link.engaged = CLAMP (engaged, 0.0, 1.0);
	return TRUE;
}

gboolean
lrg_drive_train_set_ratio (LrgDriveTrain *self,
                           guint          id,
                           gdouble        ratio)
{
	Thing *thing;

	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (self), FALSE);

	thing = find (self, id, LINK);
	if (thing == NULL || !is_from (fabs (ratio), 1e-6, 1e6))
		return FALSE;
	thing->link.ratio = ratio;
	return TRUE;
}

gboolean
lrg_drive_train_set_supply (LrgDriveTrain *self,
                            guint          id,
                            gdouble        volts,
                            gdouble        ohms)
{
	Thing *thing;

	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (self), FALSE);

	thing = find (self, id, MOTOR);
	if (thing == NULL || !is_supply_sane (volts, ohms))
		return FALSE;
	thing->supply = volts;
	thing->supply_ohms = ohms;
	return TRUE;
}

gboolean
lrg_drive_train_set_motor (LrgDriveTrain       *self,
                           guint                id,
                           const LrgDriveMotor *motor)
{
	Thing *thing;

	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (self), FALSE);
	g_return_val_if_fail (motor != NULL, FALSE);

	thing = find (self, id, MOTOR);
	if (thing == NULL || !is_motor_sane (motor))
		return FALSE;
	thing->motor.volts_by_speed = motor->volts_by_speed;
	thing->motor.ohms = motor->ohms;
	return TRUE;
}

/* ==========================================================================
 * Torques
 * ========================================================================== */

/* What resists @speed with up to @most: all of it, or as much as it takes to stand,
 * which is about @hold. */
static gdouble
rub (gdouble  speed,
     gdouble  most,
     gdouble  stiff,
     gdouble  hold,
     gdouble *slope)
{
	const gdouble torque = hold + stiff * speed;

	if (fabs (torque) <= most)
	{
		*slope = stiff;
		return torque;
	}
	*slope = 0.0;
	return torque > 0.0 ? most : -most;
}

/* The shafts of a link and how each takes part in what slips, which is the speed that
 * the first would give the second less the one that has. */
static guint
get_sides (LrgDriveTrain *self,
           const Thing   *thing,
           Thing        **at,
           gdouble       *by)
{
	const LrgDriveLink *link = &thing->link;
	guint               n = 1;

	at[0] = THING (self, SLOT (link->a));
	by[0] = link->ratio;
	if (link->b != 0)
	{
		at[n] = THING (self, SLOT (link->b));
		by[n++] = link->kind == LRG_DRIVE_LINK_DIFFERENTIAL ? -0.5 : -1.0;
	}
	if (link->c != 0)
	{
		at[n] = THING (self, SLOT (link->c));
		by[n++] = -0.5;
	}
	return n;
}

/* The torque of a link on its second side for so much slip. */
static gdouble
grip (const Thing *thing,
      gdouble      slip,
      gdouble     *slope)
{
	const LrgDriveLink *link = &thing->link;
	const gdouble       most = link->engaged <= 0.0 ? 0.0 : link->most > 0.0 ? link->engaged * link->most / fabs (link->ratio) : INFINITY;

	*slope = 0.0;
	if (most <= 0.0 || (link->kind == LRG_DRIVE_LINK_FREEWHEEL && thing->hold[0] + thing->stiff * slip <= 0.0))
		return 0.0;
	return rub (slip, most, thing->stiff, thing->hold[0], slope);
}

/* What the teeth or the bending of a belt take, by what they had to carry before. */
static gdouble
get_own_friction (const Thing *thing)
{
	return thing->link.engaged > 0.0 ? (1.0 - thing->link.efficiency) * fabs (thing->torque) : 0.0;
}

/* All that acts on a shaft alone, by its speed; @slope how much less it gets with
 * more speed. */
typedef struct
{
	gdouble rub;
	gdouble drag;
	gdouble load;
	gdouble drive;
	gdouble slope;
} Own;

static void
get_own (const Thing *thing,
         gdouble      speed,
         Own         *out)
{
	const LrgDriveShaft *is = &thing->shaft;
	gdouble              slope;

	out->rub = -rub (speed, is->friction, thing->stiff, thing->hold[0], &slope);
	out->slope = slope + is->drag;
	out->drag = -is->drag * speed;
	out->load = 0.0;
	if (is->load > 0.0 && (is->law == LRG_DRIVE_LAW_CONSTANT || is->load_speed > 0.0))
	{
		if (is->law == LRG_DRIVE_LAW_CONSTANT)
		{
			out->load = -rub (speed, is->load, thing->stiff, thing->hold[1], &slope);
			out->slope += slope;
		}
		else
		{
			const gdouble by = is->load / is->load_speed;

			if (is->law == LRG_DRIVE_LAW_LINEAR)
			{
				out->load = -by * speed;
				out->slope += by;
			}
			else
			{
				out->load = -by / is->load_speed * speed * fabs (speed);
				out->slope += 2.0 * by / is->load_speed * fabs (speed);
			}
		}
	}
	out->drive = is->drive;
	if (is->drive_speed > 0.0)
	{
		/* its end speed is on the side to which it turns */
		out->drive -= fabs (is->drive) * speed / is->drive_speed;
		out->slope += fabs (is->drive) / is->drive_speed;
	}
}

static gdouble
get_motor_slope (const Thing *thing)
{
	const gdouble ohms = thing->supply_ohms + thing->motor.ohms;

	return isfinite (ohms) ? thing->motor.volts_by_speed * thing->motor.volts_by_speed / ohms : 0.0;
}

static gdouble
get_amps (const Thing *thing,
          gdouble      speed)
{
	const gdouble ohms = thing->supply_ohms + thing->motor.ohms;

	return isfinite (ohms) ? (thing->supply - thing->motor.volts_by_speed * speed) / ohms : 0.0;
}

/* ==========================================================================
 * Finding the speeds
 * ========================================================================== */

static void
find_places (LrgDriveTrain *self)
{
	g_autoptr(GArray) pairs = g_array_new (FALSE, FALSE, sizeof (guint));
	guint             i;
	guint             j;
	guint             k;

	g_free (self->shafts);
	self->shafts = g_new (guint, self->things->len);
	self->n_shafts = 0;
	for (i = 1; i < self->things->len; i++)
		if (THING (self, i)->which == SHAFT)
		{
			THING (self, i)->place = self->n_shafts;
			self->shafts[self->n_shafts++] = i;
		}
	for (i = 1; i < self->things->len; i++)
	{
		Thing  *at[3];
		gdouble by[3];
		guint   n;

		if (THING (self, i)->which != LINK)
			continue;
		n = get_sides (self, THING (self, i), at, by);
		for (j = 0; j < n; j++)
			for (k = j + 1; k < n; k++)
			{
				g_array_append_val (pairs, at[j]->place);
				g_array_append_val (pairs, at[k]->place);
			}
	}
	g_clear_pointer (&self->sparse, _lrg_sparse_free);
	self->sparse = _lrg_sparse_new (self->n_shafts, (const guint *) (gpointer) pairs->data, pairs->len / 2);
	self->loose = FALSE;
}

/* What is left over at each shaft at the speeds `next`: the torque it would take beyond
 * what there is.  With @fill the matrix of the slopes as well. */
static void
find_rest (LrgDriveTrain *self,
           gdouble        seconds,
           gdouble       *rest,
           gboolean       fill)
{
	guint i;
	guint j;
	guint k;

	if (fill)
		_lrg_sparse_clear (self->sparse);
	for (i = 0; i < self->n_shafts; i++)
	{
		const Thing *thing = THING (self, self->shafts[i]);
		Own          own;

		get_own (thing, thing->next, &own);
		rest[i] = thing->shaft.inertia / seconds * (thing->next - thing->shaft.speed) - own.rub - own.drag - own.load - own.drive - thing->shaft.torque;
		if (fill)
			_lrg_sparse_add (self->sparse, i, i, thing->shaft.inertia / seconds + own.slope);
	}
	for (i = 1; i < self->things->len; i++)
	{
		const Thing *thing = THING (self, i);

		if (thing->which == MOTOR)
		{
			const Thing *shaft = THING (self, SLOT (thing->motor.shaft));

			rest[shaft->place] -= thing->motor.volts_by_speed * get_amps (thing, shaft->next);
			if (fill)
				_lrg_sparse_add (self->sparse, shaft->place, shaft->place, get_motor_slope (thing));
		}
		else if (thing->which == LINK)
		{
			Thing        *at[3];
			gdouble       by[3];
			const guint   n = get_sides (self, thing, at, by);
			const gdouble own = get_own_friction (thing);
			gdouble       slip = 0.0;
			gdouble       torque;
			gdouble       slope;

			for (j = 0; j < n; j++)
				slip += by[j] * at[j]->next;
			torque = grip (thing, slip, &slope);
			for (j = 0; j < n; j++)
			{
				rest[at[j]->place] += by[j] * torque;
				for (k = j; fill && slope > 0.0 && k < n; k++)
					_lrg_sparse_add (self->sparse, at[j]->place, at[k]->place, slope * by[j] * by[k]);
			}
			for (j = 1; own > 0.0 && j < n; j++)
			{
				rest[at[j]->place] += rub (at[j]->next, -by[j] * own, at[j]->stiff, thing->hold[j], &slope);
				if (fill)
					_lrg_sparse_add (self->sparse, at[j]->place, at[j]->place, slope);
			}
		}
	}
}

static gdouble
look_along (LrgDriveTrain *self,
            gdouble        seconds,
            const gdouble *from,
            const gdouble *way,
            gdouble        far,
            gdouble       *rest)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < self->n_shafts; i++)
		THING (self, self->shafts[i])->next = from[i] + far * way[i];
	find_rest (self, seconds, rest, FALSE);
	for (i = 0; i < self->n_shafts; i++)
		sum += rest[i] * way[i];
	return sum;
}

/* The size of the speeds that a step has to do with: rounding is by that, also where
 * everything comes to a stand. */
static gdouble
get_size (LrgDriveTrain *self,
          gdouble        seconds)
{
	gdouble size = 0.0;
	guint   i;

	for (i = 1; i < self->things->len; i++)
	{
		const Thing *thing = THING (self, i);

		if (thing->which == SHAFT)
			size = MAX (size, fabs (thing->shaft.speed) + (fabs (thing->shaft.drive) + fabs (thing->shaft.torque)) * seconds / thing->shaft.inertia);
		else if (thing->which == MOTOR)
			size = MAX (size, fabs (thing->motor.volts_by_speed * get_amps (thing, 0.0)) * seconds / THING (self, SLOT (thing->motor.shaft))->shaft.inertia);
	}
	return size;
}

/* From the speeds in `next`, which are any, to those after the step. */
static gboolean
settle (LrgDriveTrain *self,
        gdouble        seconds,
        gdouble        size)
{
	const guint         n = self->n_shafts;
	g_autofree gdouble *rest = g_new (gdouble, n);
	g_autofree gdouble *way = g_new (gdouble, n);
	g_autofree gdouble *from = g_new (gdouble, n);
	guint               round;
	guint               i;
	guint               k;

	for (round = 0; round < ROUNDS; round++)
	{
		gdouble begin = 0.0;
		gdouble end;
		gdouble low = 0.0;
		gdouble high = 1.0;
		gdouble far = 0.0;
		gdouble all = size;

		find_rest (self, seconds, rest, TRUE);
		if (!_lrg_sparse_factorise (self->sparse))
			return FALSE;
		for (i = 0; i < n; i++)
			rest[i] = -rest[i];
		_lrg_sparse_solve (self->sparse, rest, way);
		for (i = 0; i < n; i++)
		{
			from[i] = THING (self, self->shafts[i])->next;
			begin -= rest[i] * way[i];
			far = MAX (far, fabs (way[i]));
			all = MAX (all, fabs (from[i] + way[i]));
		}
		/* where what is left points along the way is where the least is: as far as that
		 * and no farther */
		end = look_along (self, seconds, from, way, 1.0, rest);
		if (far <= 1e-13 * all)
			return TRUE;
		if (end <= 0.5 * fabs (begin))
			continue;
		for (k = 0; k < 60; k++)
		{
			const gdouble middle = 0.5 * (low + high);

			end = look_along (self, seconds, from, way, middle, rest);
			if (fabs (end) <= 1e-3 * fabs (begin))
				break;
			if (end > 0.0)
				high = middle;
			else
				low = middle;
		}
	}
	return FALSE;
}

/* Takes the torques at the speeds that came out for those that hold.  Returns by how
 * much something gave way that they did not hold. */
static gdouble
hold_on (LrgDriveTrain *self)
{
	gdouble gave = 0.0;
	guint   i;
	guint   j;

	for (i = 1; i < self->things->len; i++)
	{
		Thing  *thing = THING (self, i);
		gdouble slope;

		if (thing->which == SHAFT)
		{
			const gdouble was = thing->hold[0] + thing->hold[1];

			thing->hold[0] = rub (thing->next, thing->shaft.friction, thing->stiff, thing->hold[0], &slope);
			thing->hold[1] = thing->shaft.law == LRG_DRIVE_LAW_CONSTANT ? rub (thing->next, thing->shaft.load, thing->stiff, thing->hold[1], &slope) : 0.0;
			gave = MAX (gave, fabs (thing->hold[0] + thing->hold[1] - was) / thing->stiff);
		}
		else if (thing->which == LINK)
		{
			Thing        *at[3];
			gdouble       by[3];
			const guint   n = get_sides (self, thing, at, by);
			const gdouble own = get_own_friction (thing);
			gdouble       slip = 0.0;
			gdouble       was = thing->hold[0];

			for (j = 0; j < n; j++)
				slip += by[j] * at[j]->next;
			thing->hold[0] = grip (thing, slip, &slope);
			gave = MAX (gave, fabs (thing->hold[0] - was) / thing->stiff);
			for (j = 1; j < n; j++)
			{
				was = thing->hold[j];
				thing->hold[j] = rub (at[j]->next, -by[j] * own, at[j]->stiff, thing->hold[j], &slope);
				gave = MAX (gave, fabs (thing->hold[j] - was) / at[j]->stiff);
			}
		}
	}
	return gave;
}

gboolean
lrg_drive_train_step (LrgDriveTrain *self,
                      gdouble        seconds)
{
	const LrgDriveLedger before = self != NULL ? self->ledger : (LrgDriveLedger) { 0 };
	gboolean             good;
	gboolean             held = FALSE;
	gdouble              gave = INFINITY;
	gdouble              size;
	guint    i;
	guint    j;

	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (self), FALSE);
	g_return_val_if_fail (isfinite (seconds) && seconds >= 0.0, FALSE);

	if (seconds <= 0.0)
		return TRUE;
	if (self->loose)
		find_places (self);
	if (self->n_shafts == 0)
		return TRUE;
	for (i = 0; i < self->n_shafts; i++)
	{
		Thing *thing = THING (self, self->shafts[i]);

		thing->stiff = STIFF * thing->shaft.inertia / seconds;
		thing->next = thing->shaft.speed;
		memset (thing->hold, 0, sizeof thing->hold);
	}
	for (i = 1; i < self->things->len; i++)
	{
		Thing  *thing = THING (self, i);
		Thing  *at[3];
		gdouble by[3];
		gdouble light = 0.0;
		guint   n;

		if (thing->which != LINK)
			continue;
		/* as stiff as the mass that it has to move asks for */
		n = get_sides (self, thing, at, by);
		for (j = 0; j < n; j++)
			light += by[j] * by[j] / at[j]->shaft.inertia;
		thing->stiff = STIFF / (light * seconds);
		memset (thing->hold, 0, sizeof thing->hold);
	}
	size = get_size (self, seconds);
	good = settle (self, seconds, size);
	for (i = 0; good && i < AGAIN && gave > 1e-10 * size; i++)
	{
		gave = hold_on (self);
		good = settle (self, seconds, size);
	}

	/* numbers so far apart that none came out: then nothing changes its speed */
	for (i = 0; i < self->n_shafts && isfinite (THING (self, self->shafts[i])->next); i++)
		;
	if (i < self->n_shafts)
	{
		good = FALSE;
		for (i = 1; i < self->things->len; i++)
		{
			Thing *thing = THING (self, i);

			memset (thing->hold, 0, sizeof thing->hold);
			if (thing->which == SHAFT)
				thing->next = thing->shaft.speed;
		}
	}

	/* what is left of something that was stopped is no speed, and slow to reckon with */
	for (i = 0; i < self->n_shafts; i++)
	{
		Thing *thing = THING (self, self->shafts[i]);

		if (fabs (thing->next) < 1e-30)
			thing->next = 0.0;
		/* nothing turns faster than can be said of a shaft */
		if (fabs (thing->next) > MOST_SPEED)
		{
			thing->next = CLAMP (thing->next, -MOST_SPEED, MOST_SPEED);
			held = TRUE;
		}
	}

	/* what each has done, and with it the books */
	for (i = 0; i < self->n_shafts; i++)
	{
		Thing        *thing = THING (self, self->shafts[i]);
		const gdouble was = thing->shaft.speed;
		const gdouble mean = 0.5 * (was + thing->next);
		Own           own;

		get_own (thing, thing->next, &own);
		thing->now.speed = thing->next;
		thing->now.torque = thing->shaft.inertia * (thing->next - was) / seconds;
		thing->now.watts = -own.load * mean;
		thing->now.heat = -(own.rub + own.drag) * mean;
		self->ledger.given += (own.drive + thing->shaft.torque) * mean * seconds;
		self->ledger.stored += thing->now.torque * mean * seconds;
		self->ledger.used += thing->now.watts * seconds;
		self->ledger.heat += thing->now.heat * seconds;
	}
	for (i = 1; i < self->things->len; i++)
	{
		Thing *thing = THING (self, i);

		if (thing->which == MOTOR)
		{
			const Thing  *shaft = THING (self, SLOT (thing->motor.shaft));
			const gdouble amps = get_amps (thing, shaft->next);
			const gdouble mean = 0.5 * (shaft->shaft.speed + shaft->next);

			thing->now.speed = shaft->next;
			thing->now.amps = amps;
			thing->now.volts = thing->motor.volts_by_speed * shaft->next;
			thing->now.torque = thing->motor.volts_by_speed * amps;
			thing->now.watts = thing->now.torque * mean;
			/* its circuit sees the volts after the step and its shaft the mean of the
			 * speeds: what is between them is no work of this train */
			thing->now.heat = thing->now.torque * (shaft->next - mean);
			self->ledger.given += thing->now.watts * seconds;
		}
		else if (thing->which == LINK)
		{
			Thing        *at[3];
			gdouble       by[3];
			const guint   n = get_sides (self, thing, at, by);
			const gdouble own = get_own_friction (thing);
			gdouble       slip = 0.0;
			gdouble       mean = 0.0;
			gdouble       torque;
			gdouble       slope;

			for (j = 0; j < n; j++)
			{
				slip += by[j] * at[j]->next;
				mean += by[j] * 0.5 * (at[j]->shaft.speed + at[j]->next);
			}
			torque = grip (thing, slip, &slope);
			thing->now.speed = slip;
			thing->now.slips = torque != 0.0 && slope == 0.0;
			thing->now.torque = by[0] * torque;
			thing->now.watts = thing->now.torque * 0.5 * (at[0]->shaft.speed + at[0]->next);
			thing->now.heat = torque * mean;
			for (j = 1; own > 0.0 && j < n; j++)
				thing->now.heat += rub (at[j]->next, -by[j] * own, at[j]->stiff, thing->hold[j], &slope) * 0.5 * (at[j]->shaft.speed + at[j]->next);
			self->ledger.heat += thing->now.heat * seconds;
			thing->torque = torque;
		}
	}
	for (i = 0; i < self->n_shafts; i++)
	{
		Thing *thing = THING (self, self->shafts[i]);

		thing->turned += 0.5 * (thing->shaft.speed + thing->next) * seconds;
		thing->now.turned = thing->turned;
		thing->shaft.speed = thing->next;
	}
	/* what would have made it faster still is heat */
	if (held)
		self->ledger.heat += (self->ledger.given - before.given) - (self->ledger.stored - before.stored) - (self->ledger.used - before.used) -
		                     (self->ledger.heat - before.heat);
	return good;
}

gboolean
lrg_drive_train_read (LrgDriveTrain   *self,
                      guint            id,
                      LrgDriveReading *out)
{
	const Thing *thing;

	g_return_val_if_fail (LRG_IS_DRIVE_TRAIN (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	memset (out, 0, sizeof *out);
	thing = find (self, id, NOTHING);
	if (thing != NULL)
		*out = thing->now;
	return thing != NULL;
}

void
lrg_drive_train_get_ledger (LrgDriveTrain  *self,
                            LrgDriveLedger *out)
{
	g_return_if_fail (LRG_IS_DRIVE_TRAIN (self));
	g_return_if_fail (out != NULL);

	*out = self->ledger;
}

gboolean
_lrg_drive_train_put (LrgDriveTrain *self,
                      guint          shaft,
                      gdouble        speed,
                      gdouble        turned)
{
	Thing *thing = find (self, shaft, SHAFT);

	if (thing == NULL || !is_from (speed, -MOST_SPEED, MOST_SPEED) || !isfinite (turned))
		return FALSE;
	thing->shaft.speed = thing->now.speed = speed;
	thing->turned = thing->now.turned = turned;
	return TRUE;
}

/* ==========================================================================
 * State
 * ========================================================================== */

static const gchar *
lrg_drive_train_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "drive-train";
}

/* The numbers of a thing that are kept, one after the other. */
static guint
list_numbers (Thing    *thing,
              gdouble **out)
{
	guint n = 0;

	switch (thing->which)
	{
	case SHAFT:
		out[n++] = &thing->shaft.inertia;
		out[n++] = &thing->shaft.speed;
		out[n++] = &thing->shaft.friction;
		out[n++] = &thing->shaft.drag;
		out[n++] = &thing->shaft.load;
		out[n++] = &thing->shaft.load_speed;
		out[n++] = &thing->shaft.drive;
		out[n++] = &thing->shaft.drive_speed;
		out[n++] = &thing->shaft.torque;
		out[n++] = &thing->turned;
		break;
	case LINK:
		out[n++] = &thing->link.ratio;
		out[n++] = &thing->link.efficiency;
		out[n++] = &thing->link.most;
		out[n++] = &thing->link.engaged;
		out[n++] = &thing->torque;
		break;
	case MOTOR:
		out[n++] = &thing->motor.volts_by_speed;
		out[n++] = &thing->motor.ohms;
		out[n++] = &thing->supply;
		out[n++] = &thing->supply_ohms;
		break;
	case NOTHING:
	default:
		return 0;
	}
	/* what is read before the next step is what was read before */
	out[n++] = &thing->now.speed;
	out[n++] = &thing->now.torque;
	out[n++] = &thing->now.watts;
	out[n++] = &thing->now.heat;
	out[n++] = &thing->now.amps;
	out[n++] = &thing->now.volts;
	return n;
}

#define MOST_NUMBERS 16

static void
lrg_drive_train_save_state (LrgSimStateful *stateful,
                            LrgStateBuffer *buffer)
{
	LrgDriveTrain *self = LRG_DRIVE_TRAIN (stateful);
	gdouble       *numbers[MOST_NUMBERS];
	guint          i;
	guint          k;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->things->len);
	for (i = 1; i < self->things->len; i++)
	{
		Thing      *thing = THING (self, i);
		const guint n = list_numbers (thing, numbers);

		lrg_state_buffer_write_uint32 (buffer, (guint32) thing->serial << 8 | (guint32) thing->which);
		if (thing->which == SHAFT)
			lrg_state_buffer_write_uint8 (buffer, (guint8) thing->shaft.law);
		else if (thing->which == LINK)
		{
			lrg_state_buffer_write_uint8 (buffer, (guint8) ((guint) thing->link.kind | (thing->now.slips ? 0x80u : 0u)));
			lrg_state_buffer_write_uint32 (buffer, thing->link.a);
			lrg_state_buffer_write_uint32 (buffer, thing->link.b);
			lrg_state_buffer_write_uint32 (buffer, thing->link.c);
		}
		else if (thing->which == MOTOR)
			lrg_state_buffer_write_uint32 (buffer, thing->motor.shaft);
		for (k = 0; k < n; k++)
			lrg_state_buffer_write_double (buffer, *numbers[k]);
	}
	lrg_state_buffer_write_double (buffer, self->ledger.given);
	lrg_state_buffer_write_double (buffer, self->ledger.stored);
	lrg_state_buffer_write_double (buffer, self->ledger.used);
	lrg_state_buffer_write_double (buffer, self->ledger.heat);
}

static gboolean
read_thing (LrgStateBuffer *buffer,
            Thing          *thing)
{
	gdouble    *numbers[MOST_NUMBERS];
	const guint it = lrg_state_buffer_read_uint32 (buffer);
	guint       n;
	guint       k;

	thing->which = (Which) (it & 0xffu);
	thing->serial = (guint16) (it >> 8);
	if (it >> 24 != 0 || (guint) thing->which > MOTOR)
		return FALSE;
	if (thing->which == SHAFT)
		thing->shaft.law = (LrgDriveLaw) lrg_state_buffer_read_uint8 (buffer);
	else if (thing->which == LINK)
	{
		const guint8 kind = lrg_state_buffer_read_uint8 (buffer);

		thing->link.kind = (LrgDriveLinkKind) (kind & 0x7fu);
		thing->now.slips = (kind & 0x80u) != 0;
		thing->link.a = lrg_state_buffer_read_uint32 (buffer);
		thing->link.b = lrg_state_buffer_read_uint32 (buffer);
		thing->link.c = lrg_state_buffer_read_uint32 (buffer);
	}
	else if (thing->which == MOTOR)
		thing->motor.shaft = lrg_state_buffer_read_uint32 (buffer);
	n = list_numbers (thing, numbers);
	for (k = 0; k < n; k++)
	{
		*numbers[k] = lrg_state_buffer_read_double (buffer);
		/* what runs over in the next step was never reckoned */
		if (!(fabs (*numbers[k]) <= 1e60) && numbers[k] != &thing->supply_ohms)
			return FALSE;
	}
	thing->now.turned = thing->turned;
	return thing->which == NOTHING || (thing->which == SHAFT && is_shaft_sane (&thing->shaft)) ||
	       (thing->which == LINK && is_link_sane (&thing->link) && thing->link.ratio != 0.0 && thing->link.efficiency > 0.0 && fabs (thing->torque) <= 1e24) ||
	       (thing->which == MOTOR && is_motor_sane (&thing->motor) && is_supply_sane (thing->supply, thing->supply_ohms));
}

static gboolean
lrg_drive_train_load_state (LrgSimStateful  *stateful,
                            LrgStateBuffer  *buffer,
                            GError         **error)
{
	LrgDriveTrain           *self = LRG_DRIVE_TRAIN (stateful);
	const guint32            version = lrg_state_buffer_read_uint32 (buffer);
	const guint32            n = lrg_state_buffer_read_uint32 (buffer);
	g_autoptr(LrgDriveTrain) read = lrg_drive_train_new ();
	LrgDriveLedger           ledger;
	gboolean                 sane;
	guint                    i;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	sane = version == STATE_VERSION && n >= 1 && n <= LRG_DRIVE_TRAIN_MOST + 1 && 4 * ((gsize) n - 1) <= lrg_state_buffer_get_remaining (buffer);
	for (i = 1; sane && i < n; i++)
	{
		Thing thing;

		memset (&thing, 0, sizeof thing);
		sane = read_thing (buffer, &thing);
		g_array_append_val (read->things, thing);
		read->n_things += thing.which != NOTHING ? 1 : 0;
	}
	ledger.given = lrg_state_buffer_read_double (buffer);
	ledger.stored = lrg_state_buffer_read_double (buffer);
	ledger.used = lrg_state_buffer_read_double (buffer);
	ledger.heat = lrg_state_buffer_read_double (buffer);
	if (sane && !lrg_state_buffer_check (buffer, error))
		return FALSE;
	for (i = 1; sane && i < n; i++)
	{
		const Thing *thing = THING (read, i);

		sane = thing->which == LINK ? has_ends (read, &thing->link) : thing->which != MOTOR || find (read, thing->motor.shaft, SHAFT) != NULL;
	}
	if (!sane || !(fabs (ledger.given) <= 1e60) || !(fabs (ledger.stored) <= 1e60) || !(fabs (ledger.used) <= 1e60) || !(fabs (ledger.heat) <= 1e60))
	{
		g_set_error (error, LRG_DRIVE_TRAIN_ERROR, LRG_DRIVE_TRAIN_ERROR_STATE, "The state of a drive train is damaged, or of version %u and not %u",
		             version, STATE_VERSION);
		return FALSE;
	}
	g_array_unref (self->things);
	self->things = g_steal_pointer (&read->things);
	self->n_things = read->n_things;
	self->lowest = 1;
	self->ledger = ledger;
	self->loose = TRUE;
	return TRUE;
}

static void
lrg_drive_train_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_drive_train_get_state_id;
	iface->save_state = lrg_drive_train_save_state;
	iface->load_state = lrg_drive_train_load_state;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_drive_train_finalize (GObject *object)
{
	LrgDriveTrain *self = LRG_DRIVE_TRAIN (object);

	g_clear_pointer (&self->things, g_array_unref);
	g_clear_pointer (&self->sparse, _lrg_sparse_free);
	g_free (self->shafts);
	G_OBJECT_CLASS (lrg_drive_train_parent_class)->finalize (object);
}

static void
lrg_drive_train_class_init (LrgDriveTrainClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_drive_train_finalize;
}

static void
lrg_drive_train_init (LrgDriveTrain *self)
{
	self->things = g_array_new (FALSE, TRUE, sizeof (Thing));
	g_array_set_size (self->things, 1);
	self->lowest = 1;
	self->loose = TRUE;
}

LrgDriveTrain *
lrg_drive_train_new (void)
{
	return g_object_new (LRG_TYPE_DRIVE_TRAIN, NULL);
}
