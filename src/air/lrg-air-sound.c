/* lrg-air-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-sound.h"

struct _LrgAirSound
{
	gatomicrefcount  ref;
	LrgAirSoundKind  kind;
	gfloat          *samples;
	guint            n_samples;
	gfloat           position[3];
	gfloat           direction[3];
	gboolean         directional;
	gboolean         grounded;
	gdouble          time;
	gfloat           gains[LRG_AIR_SOUND_ANGLES][LRG_AIR_N_BANDS];
};

G_DEFINE_BOXED_TYPE (LrgAirSound, lrg_air_sound, lrg_air_sound_ref, lrg_air_sound_unref)

GType
lrg_air_sound_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_AIR_SOUND_OTHER, "LRG_AIR_SOUND_OTHER", "other" },
			{ LRG_AIR_SOUND_MUZZLE, "LRG_AIR_SOUND_MUZZLE", "muzzle" },
			{ LRG_AIR_SOUND_CRACK, "LRG_AIR_SOUND_CRACK", "crack" },
			{ LRG_AIR_SOUND_ACTION, "LRG_AIR_SOUND_ACTION", "action" },
			{ LRG_AIR_SOUND_HIT, "LRG_AIR_SOUND_HIT", "hit" },
			{ LRG_AIR_SOUND_RICOCHET, "LRG_AIR_SOUND_RICOCHET", "ricochet" },
			{ LRG_AIR_SOUND_CONTACT, "LRG_AIR_SOUND_CONTACT", "contact" },
			{ LRG_AIR_SOUND_BLAST, "LRG_AIR_SOUND_BLAST", "blast" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgAirSoundKind", values));
	}
	return type;
}

LrgAirSound *
lrg_air_sound_new (LrgAirSoundKind  kind,
                   const gfloat    *samples,
                   guint            n_samples,
                   const gfloat    *position,
                   gdouble          time)
{
	LrgAirSound *self;

	g_return_val_if_fail (samples != NULL && n_samples > 0, NULL);
	g_return_val_if_fail (position != NULL, NULL);

	self = g_new0 (LrgAirSound, 1);
	g_atomic_ref_count_init (&self->ref);
	self->kind = kind;
	self->samples = g_memdup2 (samples, sizeof (gfloat) * n_samples);
	self->n_samples = n_samples;
	memcpy (self->position, position, sizeof self->position);
	self->time = time;
	return self;
}

LrgAirSound *
lrg_air_sound_ref (LrgAirSound *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	g_atomic_ref_count_inc (&self->ref);
	return self;
}

void
lrg_air_sound_unref (LrgAirSound *self)
{
	g_return_if_fail (self != NULL);
	if (!g_atomic_ref_count_dec (&self->ref))
		return;
	g_free (self->samples);
	g_free (self);
}

void
lrg_air_sound_set_directivity (LrgAirSound  *self,
                               const gfloat *direction,
                               const gfloat *gains)
{
	gfloat length;
	guint  i;

	g_return_if_fail (self != NULL && direction != NULL && gains != NULL);

	length = sqrtf (direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	if (length < 1e-6f)
		return;
	for (i = 0; i < 3; i++)
		self->direction[i] = direction[i] / length;
	memcpy (self->gains, gains, sizeof self->gains);
	self->directional = TRUE;
}

void
lrg_air_sound_set_grounded (LrgAirSound *self,
                            gboolean     grounded)
{
	g_return_if_fail (self != NULL);
	self->grounded = grounded;
}

gboolean
lrg_air_sound_get_grounded (LrgAirSound *self)
{
	g_return_val_if_fail (self != NULL, FALSE);
	return self->grounded;
}

LrgAirSoundKind
lrg_air_sound_get_kind (LrgAirSound *self)
{
	g_return_val_if_fail (self != NULL, LRG_AIR_SOUND_OTHER);
	return self->kind;
}

const gfloat *
lrg_air_sound_get_samples (LrgAirSound *self,
                           guint       *out_n_samples)
{
	g_return_val_if_fail (self != NULL, NULL);
	if (out_n_samples != NULL)
		*out_n_samples = self->n_samples;
	return self->samples;
}

void
lrg_air_sound_get_position (LrgAirSound *self,
                            gfloat      *out_position)
{
	g_return_if_fail (self != NULL && out_position != NULL);
	memcpy (out_position, self->position, sizeof self->position);
}

gdouble
lrg_air_sound_get_time (LrgAirSound *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return self->time;
}

gboolean
lrg_air_sound_get_direction (LrgAirSound *self,
                             gfloat      *out_direction)
{
	g_return_val_if_fail (self != NULL && out_direction != NULL, FALSE);
	memcpy (out_direction, self->direction, sizeof self->direction);
	return self->directional;
}

gfloat
lrg_air_sound_get_gain (LrgAirSound *self,
                        gfloat       angle,
                        guint        band)
{
	gfloat at;
	guint  i;

	g_return_val_if_fail (self != NULL && band < LRG_AIR_N_BANDS, 0.0f);
	if (!self->directional)
		return 1.0f;
	at = CLAMP (fabsf (angle) / (gfloat) G_PI, 0.0f, 1.0f) * (LRG_AIR_SOUND_ANGLES - 1);
	i = MIN ((guint) at, LRG_AIR_SOUND_ANGLES - 2);
	at -= (gfloat) i;
	return self->gains[i][band] * (1.0f - at) + self->gains[i + 1][band] * at;
}

void
lrg_air_sound_get_gains_to (LrgAirSound  *self,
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
		out_gains[i] = lrg_air_sound_get_gain (self, angle, i);
}
