/* lrg-vehicle-net-wire.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The bytes of LrgVehicleNet and LrgVehicleReplica.  Everything is little-endian and rounded;
 * what is read is within its bounds because no byte can say anything else, or it is refused.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-vehicle-net-private.h"

/* the same on every wheel and car, see docs/modules/automotive/net.org#vehicle-net-wire */
#define PLACE_STEPS  256.0      /* a metre */
#define TURN_STEPS   16383.0    /* for 1 / sqrt (2) */
#define SPEED_STEPS  100.0
#define SPIN_STEPS   1000.0
#define RACK_STEPS   32767.0
#define HEIGHT_STEPS 256.0
#define ROLL_STEPS   50.0
#define SLIDE_STEPS  8.0
#define LOAD_STEP    500.0      /* N */
#define THROWN_STEPS 10.0
#define PRESSURE_STEP 4.0       /* kPa */
#define BENT_STEPS   1000.0
#define DENT_STEPS   100.0      /* in a byte: 1.27 m at most, and all of a wreck in a page */
#define RUNS         (0x80u)

/* -------------------------------------------------------------- whole messages ---- */

void
_lrg_vehicle_wire_begin (GByteArray *out,
                         guint8      kind)
{
	const guint8 head[LRG_VEHICLE_WIRE_HEAD] = { 'L', 'v', LRG_VEHICLE_WIRE_VERSION, kind };

	g_byte_array_append (out, head, sizeof head);
}

gboolean
_lrg_vehicle_wire_check (GBytes  *bytes,
                         guint8  *kind,
                         GError **error)
{
	gsize         size = 0;
	const guint8 *data = (const guint8 *) g_bytes_get_data (bytes, &size);

	if (size < LRG_VEHICLE_WIRE_HEAD || data[0] != 'L' || data[1] != 'v')
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "This is no message about vehicles");
		return FALSE;
	}
	if (data[2] != LRG_VEHICLE_WIRE_VERSION)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "The other side speaks version %u about vehicles, this one %u", data[2], LRG_VEHICLE_WIRE_VERSION);
		return FALSE;
	}
	*kind = data[3];
	return TRUE;
}

void
_lrg_vehicle_wire_put (GByteArray *out,
                       guint64     value,
                       guint       n_bytes)
{
	guint8 bytes[8];
	guint  i;

	for (i = 0; i < n_bytes; i++)
		bytes[i] = (guint8) (value >> (8u * i));
	g_byte_array_append (out, bytes, n_bytes);
}

void
_lrg_vehicle_wire_put_count (GByteArray *out,
                             guint32     value)
{
	do
	{
		const guint8 byte = (guint8) ((value & 0x7fu) | (value > 0x7fu ? 0x80u : 0u));

		g_byte_array_append (out, &byte, 1);
		value >>= 7;
	}
	while (value != 0);
}

void
_lrg_vehicle_reader_init (LrgVehicleReader *self,
                          GBytes           *bytes)
{
	self->data = (const guint8 *) g_bytes_get_data (bytes, &self->size);
	self->at = LRG_VEHICLE_WIRE_HEAD;
	self->bad = FALSE;
}

guint64
_lrg_vehicle_reader_get (LrgVehicleReader *self,
                         guint             n_bytes)
{
	guint64 value = 0;
	guint   i;

	if (self->bad || self->size - self->at < n_bytes)
	{
		self->bad = TRUE;
		return 0;
	}
	for (i = 0; i < n_bytes; i++)
		value |= (guint64) self->data[self->at + i] << (8u * i);
	self->at += n_bytes;
	return value;
}

guint32
_lrg_vehicle_reader_get_count (LrgVehicleReader *self)
{
	guint64 value = 0;
	guint   i;

	for (i = 0; i < 5; i++)
	{
		const guint8 byte = (guint8) _lrg_vehicle_reader_get (self, 1);

		value |= (guint64) (byte & 0x7fu) << (7u * i);
		if ((byte & 0x80u) != 0)
			continue;
		/* one way to write each number, and none that is larger */
		if (value > G_MAXUINT32 || (i > 0 && byte == 0))
			self->bad = TRUE;
		return self->bad ? 0 : (guint32) value;
	}
	self->bad = TRUE;
	return 0;
}

/* --------------------------------------------------------------------- numbers ---- */

static void
put_steps (GByteArray *out,
           gdouble     value,
           gdouble     steps,
           guint       n_bytes,
           gboolean    has_sign)
{
	const gdouble most = (gdouble) ((G_GUINT64_CONSTANT (1) << (8u * n_bytes - (has_sign ? 1u : 0u))) - 1u);
	gdouble       is = floor (value * steps + 0.5);

	if (isnan (is))
		is = 0.0;
	is = CLAMP (is, has_sign ? -most : 0.0, most);
	_lrg_vehicle_wire_put (out, (guint64) (gint64) is, n_bytes);
}

static gdouble
get_steps (LrgVehicleReader *in,
           gdouble           steps,
           guint             n_bytes,
           gboolean          has_sign)
{
	const guint   n_bits = 8u * n_bytes;
	const guint64 bits = _lrg_vehicle_reader_get (in, n_bytes);
	gint64        is = (gint64) bits;

	if (has_sign && (bits >> (n_bits - 1u)) != 0)
		is -= (gint64) 1 << n_bits;
	return (gdouble) is / steps;
}

/* The three smaller ones of the four, each 15 bits, and which one is left out. */
static void
put_turn (GByteArray    *out,
          const gdouble *turn)
{
	guint64 bits = 0;
	guint   largest = 0, i, n = 0;
	gdouble length = 0.0, sign;

	for (i = 0; i < 4; i++)
	{
		length += turn[i] * turn[i];
		if (fabs (turn[i]) > fabs (turn[largest]))
			largest = i;
	}
	length = sqrt (length);
	if (!(length > 1e-6) || !isfinite (length))
	{
		/* no turn at all */
		_lrg_vehicle_wire_put (out, (guint64) 3u | G_GUINT64_CONSTANT (0x4000) << 2 | G_GUINT64_CONSTANT (0x4000) << 17 | G_GUINT64_CONSTANT (0x4000) << 32, 6);
		return;
	}
	sign = turn[largest] < 0.0 ? -1.0 / length : 1.0 / length;
	for (i = 0; i < 4; i++)
		if (i != largest)
		{
			const gdouble step = floor (turn[i] * sign * G_SQRT2 * TURN_STEPS + 0.5);

			bits |= (guint64) (gint64) (CLAMP (step, -TURN_STEPS, TURN_STEPS) + 16384.0) << (2u + 15u * n++);
		}
	_lrg_vehicle_wire_put (out, bits | largest, 6);
}

static void
get_turn (LrgVehicleReader *in,
          gdouble          *turn)
{
	const guint64 bits = _lrg_vehicle_reader_get (in, 6);
	const guint   largest = (guint) (bits & 3u);
	gdouble       left = 1.0;
	guint         i, n = 0;

	for (i = 0; i < 4; i++)
		if (i != largest)
		{
			turn[i] = ((gdouble) (bits >> (2u + 15u * n++) & 0x7fffu) - 16384.0) / (TURN_STEPS * G_SQRT2);
			left -= turn[i] * turn[i];
		}
	/* the largest of four has at least a quarter of it, but for what was rounded */
	if (!(left > 0.249) || bits >> 47 != 0)
	{
		in->bad = TRUE;
		left = 1.0;
	}
	turn[largest] = sqrt (left);
}

/* --------------------------------------------------------------------- records ---- */

void
_lrg_vehicle_shown_write (const LrgVehicleShown *self,
                          GByteArray            *out)
{
	guint8 input[LRG_MOTOR_INPUT_SIZE];
	guint  i;

	_lrg_vehicle_wire_put (out, self->n_wheels / 2u | (self->running ? RUNS : 0u), 1);
	for (i = 0; i < 3; i++)
		put_steps (out, self->at[i], PLACE_STEPS, 3, TRUE);
	put_turn (out, self->turn);
	for (i = 0; i < 3; i++)
		put_steps (out, self->speed[i], SPEED_STEPS, 2, TRUE);
	for (i = 0; i < 3; i++)
		put_steps (out, self->spin[i], SPIN_STEPS, 2, TRUE);
	put_steps (out, self->rack, RACK_STEPS, 2, TRUE);
	put_steps (out, self->rpm, 1.0, 2, FALSE);
	put_steps (out, self->gear, 1.0, 1, TRUE);
	lrg_motor_input_pack (&self->input, input);
	g_byte_array_append (out, input, sizeof input);
	for (i = 0; i < self->n_wheels; i++)
	{
		const LrgVehicleShownWheel *wheel = &self->wheels[i];

		put_steps (out, wheel->height, HEIGHT_STEPS, 1, TRUE);
		put_steps (out, wheel->spin, ROLL_STEPS, 2, TRUE);
		put_steps (out, wheel->slides, SLIDE_STEPS, 1, FALSE);
		/* 0 is a wheel in the air */
		put_steps (out, wheel->on_ground ? MAX (wheel->load, LOAD_STEP) : 0.0, 1.0 / LOAD_STEP, 1, FALSE);
		put_steps (out, wheel->thrown, THROWN_STEPS, 1, FALSE);
	}
}

gboolean
_lrg_vehicle_shown_read (LrgVehicleShown  *self,
                         LrgVehicleReader *reader)
{
	guint8 input[LRG_MOTOR_INPUT_SIZE];
	guint  first, i;

	memset (self, 0, sizeof *self);
	first = (guint) _lrg_vehicle_reader_get (reader, 1);
	self->running = (first & RUNS) != 0;
	self->n_wheels = 2u * (first & ~RUNS);
	if (self->n_wheels == 0 || self->n_wheels > LRG_VEHICLE_WIRE_WHEELS)
	{
		reader->bad = TRUE;
		return FALSE;
	}
	for (i = 0; i < 3; i++)
		self->at[i] = get_steps (reader, PLACE_STEPS, 3, TRUE);
	get_turn (reader, self->turn);
	for (i = 0; i < 3; i++)
		self->speed[i] = get_steps (reader, SPEED_STEPS, 2, TRUE);
	for (i = 0; i < 3; i++)
		self->spin[i] = get_steps (reader, SPIN_STEPS, 2, TRUE);
	self->rack = get_steps (reader, RACK_STEPS, 2, TRUE);
	self->rack = MAX (self->rack, -1.0);
	self->rpm = get_steps (reader, 1.0, 2, FALSE);
	self->gear = (gint) get_steps (reader, 1.0, 1, TRUE);
	for (i = 0; i < sizeof input; i++)
		input[i] = (guint8) _lrg_vehicle_reader_get (reader, 1);
	if (reader->bad || ABS (self->gear) > LRG_GEARBOX_FORWARD || !lrg_motor_input_unpack (&self->input, input))
		reader->bad = TRUE;
	for (i = 0; i < self->n_wheels; i++)
	{
		LrgVehicleShownWheel *wheel = &self->wheels[i];

		wheel->height = get_steps (reader, HEIGHT_STEPS, 1, TRUE);
		wheel->spin = get_steps (reader, ROLL_STEPS, 2, TRUE);
		wheel->slides = get_steps (reader, SLIDE_STEPS, 1, FALSE);
		wheel->load = get_steps (reader, 1.0 / LOAD_STEP, 1, FALSE);
		wheel->on_ground = wheel->load > 0.0;
		wheel->thrown = get_steps (reader, THROWN_STEPS, 1, FALSE);
	}
	return !reader->bad;
}

/* Shares as bytes, a run of what is well as a single number: most cars are well. */
static void
put_shares (GByteArray    *out,
            const gdouble *shares,
            guint          n)
{
	guint i, last = 0;

	for (i = 0; i < n; i++)
	{
		if (!(shares[i] > 0.0))
			continue;
		_lrg_vehicle_wire_put_count (out, i - last + 1u);
		put_steps (out, MAX (shares[i], 1.0 / 255.0), 255.0, 1, FALSE);
		last = i + 1u;
	}
	_lrg_vehicle_wire_put_count (out, 0);
}

static void
get_shares (LrgVehicleReader *in,
            gdouble          *shares,
            guint             n)
{
	guint next = 0;

	for (;;)
	{
		const guint over = _lrg_vehicle_reader_get_count (in);

		if (in->bad || over == 0)
			return;
		if (over > n - next)
		{
			in->bad = TRUE;
			return;
		}
		next += over;
		shares[next - 1u] = get_steps (in, 255.0, 1, FALSE);
	}
}

void
_lrg_vehicle_slow_write (const LrgVehicleSlow *self,
                         GByteArray           *out)
{
	guint i, k, bent = 0;

	put_steps (out, self->fuel, 255.0, 1, FALSE);
	put_steps (out, self->charge, 255.0, 1, FALSE);
	_lrg_vehicle_wire_put (out, self->n_wheels, 1);
	for (i = 0; i < self->n_wheels; i++)
		put_steps (out, self->pressure[i], 1.0 / PRESSURE_STEP, 1, FALSE);
	for (i = 0; i < self->n_wheels; i++)
		for (k = 0; k < 5; k++)
			if (fabs (self->bent[i][k]) >= 0.5 / BENT_STEPS)
				bent |= 1u << i;
	_lrg_vehicle_wire_put (out, bent, 2);
	for (i = 0; i < self->n_wheels; i++)
		for (k = 0; k < 5 && (bent & 1u << i) != 0; k++)
			put_steps (out, self->bent[i][k], BENT_STEPS, 2, TRUE);
	_lrg_vehicle_wire_put (out, self->n_faults, 1);
	put_shares (out, self->faults, self->n_faults);
	_lrg_vehicle_wire_put (out, self->n_dents, 1);
	for (i = 0; i < self->n_dents; i++)
		for (k = 0; k < 3; k++)
			put_steps (out, self->dents[i][k], DENT_STEPS, 1, TRUE);
}

gboolean
_lrg_vehicle_slow_read (LrgVehicleSlow   *self,
                        LrgVehicleReader *reader)
{
	guint i, k, bent;

	memset (self, 0, sizeof *self);
	self->fuel = get_steps (reader, 255.0, 1, FALSE);
	self->charge = get_steps (reader, 255.0, 1, FALSE);
	self->n_wheels = (guint) _lrg_vehicle_reader_get (reader, 1);
	if (self->n_wheels == 0 || self->n_wheels > LRG_VEHICLE_WIRE_WHEELS || self->n_wheels % 2 != 0)
	{
		reader->bad = TRUE;
		return FALSE;
	}
	for (i = 0; i < self->n_wheels; i++)
		self->pressure[i] = get_steps (reader, 1.0 / PRESSURE_STEP, 1, FALSE);
	bent = (guint) _lrg_vehicle_reader_get (reader, 2);
	if (bent >> self->n_wheels != 0)
		reader->bad = TRUE;
	for (i = 0; i < self->n_wheels; i++)
		for (k = 0; k < 5 && (bent & 1u << i) != 0; k++)
			self->bent[i][k] = get_steps (reader, BENT_STEPS, 2, TRUE);
	self->n_faults = (guint) _lrg_vehicle_reader_get (reader, 1);
	if (self->n_faults > LRG_VEHICLE_WIRE_FAULTS)
	{
		reader->bad = TRUE;
		return FALSE;
	}
	get_shares (reader, self->faults, self->n_faults);
	self->n_dents = (guint) _lrg_vehicle_reader_get (reader, 1);
	for (i = 0; i < self->n_dents && !reader->bad; i++)
		for (k = 0; k < 3; k++)
			self->dents[i][k] = get_steps (reader, DENT_STEPS, 1, TRUE);
	return !reader->bad;
}
