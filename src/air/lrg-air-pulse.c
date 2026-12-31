/* lrg-air-pulse.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-pulse.h"

struct _LrgAirPulse
{
	gatomicrefcount  ref;
	LrgAirPulseKind  kind;
	gfloat          *samples;
	guint            n_samples;
	gfloat           position[3];
	gfloat           direction[3];
	gboolean         directional;
	gboolean         grounded;
	gdouble          time;
	gfloat           gains[LRG_AIR_PULSE_ANGLES][LRG_AIR_N_BANDS];
};

G_DEFINE_BOXED_TYPE (LrgAirPulse, lrg_air_pulse, lrg_air_pulse_ref, lrg_air_pulse_unref)

GType
lrg_air_pulse_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_AIR_PULSE_OTHER, "LRG_AIR_PULSE_OTHER", "other" },
			{ LRG_AIR_PULSE_MUZZLE, "LRG_AIR_PULSE_MUZZLE", "muzzle" },
			{ LRG_AIR_PULSE_CRACK, "LRG_AIR_PULSE_CRACK", "crack" },
			{ LRG_AIR_PULSE_ACTION, "LRG_AIR_PULSE_ACTION", "action" },
			{ LRG_AIR_PULSE_HIT, "LRG_AIR_PULSE_HIT", "hit" },
			{ LRG_AIR_PULSE_RICOCHET, "LRG_AIR_PULSE_RICOCHET", "ricochet" },
			{ LRG_AIR_PULSE_CONTACT, "LRG_AIR_PULSE_CONTACT", "contact" },
			{ LRG_AIR_PULSE_BLAST, "LRG_AIR_PULSE_BLAST", "blast" },
			{ LRG_AIR_PULSE_FOOTSTEP, "LRG_AIR_PULSE_FOOTSTEP", "footstep" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgAirPulseKind", values));
	}
	return type;
}

LrgAirPulse *
lrg_air_pulse_new (LrgAirPulseKind  kind,
                   const gfloat    *samples,
                   guint            n_samples,
                   const gfloat    *position,
                   gdouble          time)
{
	LrgAirPulse *self;
	guint        i;

	g_return_val_if_fail (samples != NULL && n_samples > 0, NULL);
	g_return_val_if_fail (position != NULL, NULL);
	g_return_val_if_fail (isfinite (position[0]) && isfinite (position[1]) && isfinite (position[2]) && isfinite (time), NULL);

	self = g_new0 (LrgAirPulse, 1);
	g_atomic_ref_count_init (&self->ref);
	self->kind = kind;
	self->samples = g_memdup2 (samples, sizeof (gfloat) * n_samples);
	/* one that is no number would silence every filter behind it for good */
	for (i = 0; i < n_samples; i++)
		if (!isfinite (self->samples[i]))
			self->samples[i] = 0.0f;
	self->n_samples = n_samples;
	memcpy (self->position, position, sizeof self->position);
	self->time = time;
	return self;
}

LrgAirPulse *
lrg_air_pulse_ref (LrgAirPulse *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	g_atomic_ref_count_inc (&self->ref);
	return self;
}

void
lrg_air_pulse_unref (LrgAirPulse *self)
{
	g_return_if_fail (self != NULL);
	if (!g_atomic_ref_count_dec (&self->ref))
		return;
	g_free (self->samples);
	g_free (self);
}

void
lrg_air_pulse_set_directivity (LrgAirPulse  *self,
                               const gfloat *direction,
                               const gfloat *gains)
{
	gfloat length;
	guint  i;

	g_return_if_fail (self != NULL && direction != NULL && gains != NULL);

	length = sqrtf (direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	if (!(length >= 1e-6f) || !isfinite (length))
		return;
	for (i = 0; i < 3; i++)
		self->direction[i] = direction[i] / length;
	memcpy (self->gains, gains, sizeof self->gains);
	self->directional = TRUE;
}

void
lrg_air_pulse_set_grounded (LrgAirPulse *self,
                            gboolean     grounded)
{
	g_return_if_fail (self != NULL);
	self->grounded = grounded;
}

gboolean
lrg_air_pulse_get_grounded (LrgAirPulse *self)
{
	g_return_val_if_fail (self != NULL, FALSE);
	return self->grounded;
}

LrgAirPulseKind
lrg_air_pulse_get_kind (LrgAirPulse *self)
{
	g_return_val_if_fail (self != NULL, LRG_AIR_PULSE_OTHER);
	return self->kind;
}

const gfloat *
lrg_air_pulse_get_samples (LrgAirPulse *self,
                           guint       *out_n_samples)
{
	g_return_val_if_fail (self != NULL, NULL);
	if (out_n_samples != NULL)
		*out_n_samples = self->n_samples;
	return self->samples;
}

void
lrg_air_pulse_get_position (LrgAirPulse *self,
                            gfloat      *out_position)
{
	g_return_if_fail (self != NULL && out_position != NULL);
	memcpy (out_position, self->position, sizeof self->position);
}

gdouble
lrg_air_pulse_get_time (LrgAirPulse *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return self->time;
}

gboolean
lrg_air_pulse_get_direction (LrgAirPulse *self,
                             gfloat      *out_direction)
{
	g_return_val_if_fail (self != NULL && out_direction != NULL, FALSE);
	memcpy (out_direction, self->direction, sizeof self->direction);
	return self->directional;
}

gfloat
lrg_air_pulse_get_gain (LrgAirPulse *self,
                        gfloat       angle,
                        guint        band)
{
	gfloat at;
	guint  i;

	g_return_val_if_fail (self != NULL && band < LRG_AIR_N_BANDS, 0.0f);
	if (!self->directional)
		return 1.0f;
	at = CLAMP (fabsf (angle) / (gfloat) G_PI, 0.0f, 1.0f) * (LRG_AIR_PULSE_ANGLES - 1);
	i = MIN ((guint) at, LRG_AIR_PULSE_ANGLES - 2);
	at -= (gfloat) i;
	return self->gains[i][band] * (1.0f - at) + self->gains[i + 1][band] * at;
}

void
lrg_air_pulse_get_gains_to (LrgAirPulse  *self,
                            const gfloat *point,
                            gfloat       *out_gains)
{
	gfloat d[3];
	gfloat length;
	gfloat angle = 0.0f;
	guint  i;

	g_return_if_fail (self != NULL && point != NULL && out_gains != NULL);

	for (i = 0; i < 3; i++)
		d[i] = point[i] - self->position[i];
	length = sqrtf (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	if (self->directional && length > 1e-6f)
		angle = acosf (CLAMP ((d[0] * self->direction[0] + d[1] * self->direction[1] + d[2] * self->direction[2]) / length,
		                      -1.0f, 1.0f));
	for (i = 0; i < LRG_AIR_N_BANDS; i++)
		out_gains[i] = lrg_air_pulse_get_gain (self, angle, i);
}
