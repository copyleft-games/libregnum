/* lrg-vehicle-telemetry.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Rows of floats in a ring.  Which channels there are follows from the number of axles, and
 * read () fills them in the same order; a file that was read has those of its first line.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../physics/lrg-dynamics.h"
#include "lrg-drive-aids.h"
#include "lrg-vehicle-telemetry.h"

#define DEGREES     (180.0 / G_PI)
#define GRAVITY     (9.81)
#define USUAL_BYTES ((gsize) 16 * 1024 * 1024)
#define MOST_NAMES  (512)       /* channels of a file */

typedef struct
{
	const gchar *name;
	const gchar *unit;
} Channel;

static const Channel whole[] = {
	{ "time", "s" },
	{ "way", "m" },
	{ "x", "m" },
	{ "y", "m" },
	{ "z", "m" },
	{ "speed", "km/h" },
	{ "forward", "g" },
	{ "aside", "g" },
	{ "turning", "\302\260/s" },
	{ "rpm", "1/min" },
	{ "gear", "" },
	{ "engine-torque", "N m" },
	{ "motor-torque", "N m" },
	{ "throttle", "%" },
	{ "brake", "%" },
	{ "clutch", "%" },
	{ "hand-brake", "%" },
	{ "steer", "%" },
	{ "fuel", "l" },
	{ "charge", "%" }
};

static const Channel of_wheel[] = {
	{ "steer", "\302\260" },
	{ "spin", "rad/s" },
	{ "slip", "%" },
	{ "slip-angle", "\302\260" },
	{ "grip", "%" },
	{ "load", "N" },
	{ "travel", "mm" },
	{ "drive", "N m" },
	{ "brake", "N m" },
	{ "temperature", "\302\260C" },
	{ "pressure", "kPa" },
	{ "tread", "mm" }
};

struct _LrgVehicleTelemetry
{
	GObject  parent_instance;
	gdouble  rate;
	gsize    most;          /* bytes */
	GArray  *channels;      /* Channel, their strings interned */
	guint    n_axles;
	gfloat  *rows;          /* a ring; it grows until it has all that it may */
	guint    room;          /* rows that fit now, */
	guint    allowed;       /* and at most */
	guint    first;
	guint    n;
	guint64  lost;
	gdouble  time;
	gdouble  way;
	guint64  written;       /* rows since it began: the next is due at written / rate */
};

G_DEFINE_FINAL_TYPE (LrgVehicleTelemetry, lrg_vehicle_telemetry, G_TYPE_OBJECT)

G_DEFINE_QUARK (lrg-vehicle-telemetry-error-quark, lrg_vehicle_telemetry_error)

/* ==========================================================================
 * Rows
 * ========================================================================== */

static void
add_channel (LrgVehicleTelemetry *self,
             const gchar         *name,
             const gchar         *unit)
{
	Channel channel;

	channel.name = g_intern_string (name);
	channel.unit = g_intern_string (unit);
	g_array_append_val (self->channels, channel);
}

/* No rows, with room for as many as may be. */
static void
begin (LrgVehicleTelemetry *self)
{
	const gsize width = MAX (self->channels->len, 1) * sizeof (gfloat);

	g_clear_pointer (&self->rows, g_free);
	self->room = 0;
	self->allowed = (guint) CLAMP (self->most / width, 1, G_MAXINT);
	self->first = self->n = 0;
	self->lost = self->written = 0;
	self->time = self->way = 0.0;
}

static void
name_channels (LrgVehicleTelemetry *self,
               guint                n_axles)
{
	guint i, k, c;

	g_array_set_size (self->channels, 0);
	for (c = 0; c < G_N_ELEMENTS (whole); c++)
		add_channel (self, whole[c].name, whole[c].unit);
	for (i = 0; i < n_axles; i++)
		for (k = 0; k < 2; k++)
			for (c = 0; c < G_N_ELEMENTS (of_wheel); c++)
			{
				g_autofree gchar *name = g_strdup_printf ("axle:%u/%s/%s", i, k == 0 ? "left" : "right", of_wheel[c].name);

				add_channel (self, name, of_wheel[c].unit);
			}
	self->n_axles = n_axles;
	begin (self);
}

/* The place for one more row; the oldest makes room when there is none. */
static gfloat *
add_row (LrgVehicleTelemetry *self)
{
	const guint width = self->channels->len;
	guint       at;

	if (self->n == self->room && self->room < self->allowed)
	{
		/* a ring that still grows has never turned, so it is in order */
		self->room = MIN (MAX (self->room, 32) * 2, self->allowed);
		self->rows = g_renew (gfloat, self->rows, (gsize) self->room * width);
	}
	if (self->n == self->room)
	{
		at = self->first;
		self->first = (self->first + 1) % self->room;
		self->lost++;
	}
	else
		at = (self->first + self->n++) % self->room;
	self->written++;
	return self->rows + (gsize) at * width;
}

static const gfloat *
get_row (LrgVehicleTelemetry *self,
         guint                i)
{
	return self->rows + (gsize) ((self->first + i) % self->room) * self->channels->len;
}

/* ==========================================================================
 * A vehicle
 * ========================================================================== */

static void
read_vehicle (LrgVehicleTelemetry   *self,
              LrgMotorVehicle       *vehicle,
              const LrgMotorReading *reading,
              gfloat                *out)
{
	LrgDynamicsWorld *world = NULL;
	const guint       body = lrg_motor_vehicle_get_body (vehicle, &world);
	LrgMotorControls  controls;
	gfloat            at[3] = { 0.0f }, spins[3] = { 0.0f };
	guint             i, k, n = 0;

	if (world != NULL)
	{
		(void) lrg_dynamics_world_get_position (world, body, at, NULL);
		(void) lrg_dynamics_world_get_angular_velocity (world, body, spins, NULL);
	}
	lrg_motor_vehicle_get_controls (vehicle, &controls);
	/* in the order of whole[] */
	out[n++] = (gfloat) self->time;
	out[n++] = (gfloat) self->way;
	out[n++] = at[0];
	out[n++] = at[1];
	out[n++] = at[2];
	out[n++] = (gfloat) (reading->speed * 3.6);
	out[n++] = (gfloat) (reading->forward / GRAVITY);
	out[n++] = (gfloat) (reading->aside / GRAVITY);
	out[n++] = (gfloat) (-(gdouble) spins[1] * DEGREES);
	out[n++] = (gfloat) reading->rpm;
	out[n++] = (gfloat) reading->gear;
	out[n++] = (gfloat) reading->engine_torque;
	out[n++] = (gfloat) reading->motor_torque;
	out[n++] = (gfloat) (100.0 * controls.throttle);
	out[n++] = (gfloat) (100.0 * controls.brake);
	out[n++] = (gfloat) (100.0 * controls.clutch);
	out[n++] = (gfloat) (100.0 * controls.hand_brake);
	out[n++] = (gfloat) (100.0 * controls.steer);
	out[n++] = (gfloat) reading->fuel;
	out[n++] = (gfloat) (100.0 * reading->charge);
	for (i = 0; i < self->n_axles; i++)
		for (k = 0; k < 2; k++)
		{
			LrgTire      *tire = lrg_motor_vehicle_get_tire (vehicle, i, k);
			LrgMotorWheel wheel;

			/* and of of_wheel[] */
			(void) lrg_motor_vehicle_get_wheel (vehicle, i, k, &wheel);
			out[n++] = (gfloat) (wheel.steer * DEGREES);
			out[n++] = (gfloat) wheel.spin;
			out[n++] = (gfloat) (100.0 * wheel.slip);
			out[n++] = (gfloat) (wheel.slip_angle * DEGREES);
			out[n++] = (gfloat) (100.0 * wheel.grip);
			out[n++] = (gfloat) wheel.load;
			out[n++] = (gfloat) (1000.0 * wheel.height);
			out[n++] = (gfloat) wheel.drive;
			out[n++] = (gfloat) wheel.brake;
			out[n++] = (gfloat) lrg_tire_get_temperature (tire);
			out[n++] = (gfloat) lrg_tire_get_pressure (tire);
			out[n++] = (gfloat) (1000.0 * lrg_tire_get_tread_depth (tire));
		}
}

gboolean
lrg_vehicle_telemetry_record (LrgVehicleTelemetry *self,
                              LrgMotorVehicle     *vehicle,
                              gdouble              seconds)
{
	LrgMotorVehicleSpec spec;
	LrgMotorReading     reading;

	g_return_val_if_fail (LRG_IS_VEHICLE_TELEMETRY (self), FALSE);
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (vehicle), FALSE);
	g_return_val_if_fail (seconds >= 0.0, FALSE);

	lrg_motor_vehicle_get_spec (vehicle, &spec);
	if (spec.n_axles != self->n_axles)
		name_channels (self, spec.n_axles);
	lrg_motor_vehicle_read (vehicle, &reading);
	self->time += seconds;
	self->way += reading.speed * seconds;
	/* half a step early is nearer than half a step late */
	if (self->time + 0.5 * seconds < self->written / self->rate)
		return FALSE;
	/* with steps that are longer than a row, nothing is to be made up for */
	if (self->time * self->rate > (gdouble) self->written + 1.0)
		self->written = (guint64) (self->time * self->rate);
	read_vehicle (self, vehicle, &reading, add_row (self));
	return TRUE;
}

/* ==========================================================================
 * CSV
 * ========================================================================== */

gchar *
lrg_vehicle_telemetry_write (LrgVehicleTelemetry *self)
{
	GString *out;
	guint    i, c;

	g_return_val_if_fail (LRG_IS_VEHICLE_TELEMETRY (self), NULL);

	out = g_string_new (NULL);
	for (c = 0; c < self->channels->len; c++)
	{
		const Channel *channel = &g_array_index (self->channels, Channel, c);

		g_string_append_printf (out, "%s%s", c > 0 ? "," : "", channel->name);
		if (*channel->unit != '\0')
			g_string_append_printf (out, " [%s]", channel->unit);
	}
	g_string_append_c (out, '\n');
	for (i = 0; i < self->n; i++)
	{
		const gfloat *row = get_row (self, i);

		for (c = 0; c < self->channels->len; c++)
		{
			gchar text[G_ASCII_DTOSTR_BUF_SIZE];

			/* short where that is the same float, and else all that it takes */
			(void) g_ascii_formatd (text, sizeof text, "%.6g", (gdouble) row[c]);
			if ((gfloat) g_ascii_strtod (text, NULL) != row[c])
				(void) g_ascii_formatd (text, sizeof text, "%.9g", (gdouble) row[c]);
			if (c > 0)
				g_string_append_c (out, ',');
			g_string_append (out, text);
		}
		g_string_append_c (out, '\n');
	}
	return g_string_free (out, FALSE);
}

gboolean
lrg_vehicle_telemetry_save (LrgVehicleTelemetry  *self,
                            const gchar          *path,
                            GError              **error)
{
	g_autofree gchar *text = NULL;

	g_return_val_if_fail (LRG_IS_VEHICLE_TELEMETRY (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	text = lrg_vehicle_telemetry_write (self);
	return g_file_set_contents (path, text, -1, error);
}

static gboolean G_GNUC_PRINTF (4, 5)
fail (GError      **error,
      const gchar  *source,
      guint         line,
      const gchar  *format,
      ...)
{
	g_autofree gchar *what = NULL;
	va_list           args;

	va_start (args, format);
	what = g_strdup_vprintf (format, args);
	va_end (args);
	g_set_error (error, LRG_VEHICLE_TELEMETRY_ERROR, LRG_VEHICLE_TELEMETRY_ERROR_FILE, "%s: line %u: %s", source, line, what);
	return FALSE;
}

/* "name [unit]", "name" */
static gboolean
read_names (LrgVehicleTelemetry  *self,
            const gchar          *line,
            const gchar          *source,
            GError              **error)
{
	g_auto(GStrv) names = g_strsplit (line, ",", MOST_NAMES + 1);
	guint         i;

	if (g_strv_length (names) > MOST_NAMES)
		return fail (error, source, 1, "more than %d channels", MOST_NAMES);
	for (i = 0; names[i] != NULL; i++)
	{
		gchar *name = g_strstrip (names[i]);
		gchar *unit = g_strrstr (name, " [");
		gsize  size = strlen (name);

		if (unit != NULL && size > 0 && name[size - 1] == ']')
		{
			name[size - 1] = '\0';
			*unit = '\0';
			unit += 2;
		}
		else
			unit = NULL;
		if (*name == '\0' || strchr (name, '"') != NULL)
			return fail (error, source, 1, "channel %u has no name", i + 1);
		if (lrg_vehicle_telemetry_find (self, name) >= 0)
			return fail (error, source, 1, "there are two channels \"%s\"", name);
		add_channel (self, name, unit != NULL ? unit : "");
	}
	return names[0] != NULL ? TRUE : fail (error, source, 1, "it is empty");
}

static gboolean
read_row (LrgVehicleTelemetry  *self,
          const gchar          *line,
          const gchar          *source,
          guint                 number,
          GError              **error)
{
	gfloat *row;
	guint   c;

	if (self->n >= self->allowed)
	{
		g_set_error (error, LRG_VEHICLE_TELEMETRY_ERROR, LRG_VEHICLE_TELEMETRY_ERROR_SIZE, "%s: line %u: more than the %" G_GSIZE_FORMAT " bytes it may take",
		             source, number, self->most);
		return FALSE;
	}
	row = add_row (self);
	for (c = 0; c < self->channels->len; c++)
	{
		gchar        *end = NULL;
		const gdouble value = g_ascii_strtod (line, &end);

		if (end == line)
			return fail (error, source, number, "channel %u is no number", c + 1);
		if (!isfinite (value) || !isfinite ((gfloat) value))
			return fail (error, source, number, "channel %u is out of all bounds", c + 1);
		row[c] = (gfloat) value;
		while (*end == ' ')
			end++;
		if (*end != (c + 1 < self->channels->len ? ',' : '\0'))
			return fail (error, source, number, "expected %u numbers with commas between them", self->channels->len);
		line = end + 1;
	}
	return TRUE;
}

LrgVehicleTelemetry *
lrg_vehicle_telemetry_new_from_data (const gchar  *data,
                                     gssize        length,
                                     gsize         most_bytes,
                                     const gchar  *source,
                                     GError      **error)
{
	g_autoptr(LrgVehicleTelemetry) self = NULL;
	const gchar                   *end;
	guint                          number = 0;

	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	self = lrg_vehicle_telemetry_new (60.0, most_bytes);
	source = source != NULL ? source : "<data>";
	end = data + (length < 0 ? strlen (data) : (gsize) length);
	while (data < end)
	{
		const gchar      *stop = memchr (data, '\n', (gsize) (end - data));
		const gsize       size = (gsize) ((stop != NULL ? stop : end) - data);
		g_autofree gchar *line = g_strndup (data, size);

		number++;
		if (strlen (line) != size || !g_utf8_validate (line, -1, NULL))
			return fail (error, source, number, "this is no text"), NULL;
		g_strchomp (line);
		if (number == 1)
		{
			if (!read_names (self, line, source, error))
				return NULL;
			begin (self);
		}
		else if (*line != '\0' && !read_row (self, line, source, number, error))
			return NULL;
		data = stop != NULL ? stop + 1 : end;
	}
	if (number == 0)
		return fail (error, source, 1, "it is empty"), NULL;
	return g_steal_pointer (&self);
}

LrgVehicleTelemetry *
lrg_vehicle_telemetry_new_from_file (const gchar  *path,
                                     gsize         most_bytes,
                                     GError      **error)
{
	g_autofree gchar *data = NULL;
	gsize             length;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &data, &length, error))
		return NULL;
	return lrg_vehicle_telemetry_new_from_data (data, (gssize) length, most_bytes, path, error);
}

/* ==========================================================================
 * What there is
 * ========================================================================== */

void
lrg_vehicle_telemetry_clear (LrgVehicleTelemetry *self)
{
	g_return_if_fail (LRG_IS_VEHICLE_TELEMETRY (self));

	begin (self);
}

guint
lrg_vehicle_telemetry_get_n_channels (LrgVehicleTelemetry *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_TELEMETRY (self), 0);

	return self->channels->len;
}

const gchar *
lrg_vehicle_telemetry_get_channel (LrgVehicleTelemetry  *self,
                                   guint                 channel,
                                   const gchar         **unit)
{
	const gboolean there = LRG_IS_VEHICLE_TELEMETRY (self) && channel < self->channels->len;

	g_return_val_if_fail (LRG_IS_VEHICLE_TELEMETRY (self), NULL);

	if (unit != NULL)
		*unit = there ? g_array_index (self->channels, Channel, channel).unit : "";
	return there ? g_array_index (self->channels, Channel, channel).name : NULL;
}

gint
lrg_vehicle_telemetry_find (LrgVehicleTelemetry *self,
                            const gchar         *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_VEHICLE_TELEMETRY (self), -1);
	g_return_val_if_fail (name != NULL, -1);

	for (i = 0; i < self->channels->len; i++)
		if (g_str_equal (g_array_index (self->channels, Channel, i).name, name))
			return (gint) i;
	return -1;
}

guint
lrg_vehicle_telemetry_get_n_rows (LrgVehicleTelemetry *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_TELEMETRY (self), 0);

	return self->n;
}

guint64
lrg_vehicle_telemetry_get_n_lost (LrgVehicleTelemetry *self)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_TELEMETRY (self), 0);

	return self->lost;
}

gdouble
lrg_vehicle_telemetry_get_value (LrgVehicleTelemetry *self,
                                 guint                row,
                                 guint                channel)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_TELEMETRY (self), 0.0);

	return row < self->n && channel < self->channels->len ? (gdouble) get_row (self, row)[channel] : 0.0;
}

gfloat *
lrg_vehicle_telemetry_get_values (LrgVehicleTelemetry *self,
                                  guint                channel,
                                  guint               *n)
{
	gfloat *out;
	guint   i;

	g_return_val_if_fail (LRG_IS_VEHICLE_TELEMETRY (self), NULL);
	g_return_val_if_fail (n != NULL, NULL);

	*n = 0;
	if (self->n == 0 || channel >= self->channels->len)
		return NULL;
	out = g_new (gfloat, self->n);
	for (i = 0; i < self->n; i++)
		out[i] = get_row (self, i)[channel];
	*n = self->n;
	return out;
}

/* ==========================================================================
 * The class
 * ========================================================================== */

LrgVehicleTelemetry *
lrg_vehicle_telemetry_new (gdouble rate,
                           gsize   most_bytes)
{
	LrgVehicleTelemetry *self;

	g_return_val_if_fail (rate >= 0.1 && rate <= 1000.0, NULL);

	self = g_object_new (LRG_TYPE_VEHICLE_TELEMETRY, NULL);
	self->rate = rate;
	self->most = most_bytes > 0 ? most_bytes : USUAL_BYTES;
	return self;
}

static void
lrg_vehicle_telemetry_finalize (GObject *object)
{
	LrgVehicleTelemetry *self = LRG_VEHICLE_TELEMETRY (object);

	g_array_unref (self->channels);
	g_free (self->rows);
	G_OBJECT_CLASS (lrg_vehicle_telemetry_parent_class)->finalize (object);
}

static void
lrg_vehicle_telemetry_class_init (LrgVehicleTelemetryClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_vehicle_telemetry_finalize;
}

static void
lrg_vehicle_telemetry_init (LrgVehicleTelemetry *self)
{
	self->channels = g_array_new (FALSE, FALSE, sizeof (Channel));
	self->rate = 60.0;
	self->most = USUAL_BYTES;
}
