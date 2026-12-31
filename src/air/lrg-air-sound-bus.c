/* lrg-air-sound-bus.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-sound-bus-private.h"

struct _LrgAirSoundBus
{
	GObject          parent_instance;
	LrgAirFreeField *field;
	gfloat           listener[3];
	gboolean         has_listener;
};

G_DEFINE_FINAL_TYPE (LrgAirSoundBus, lrg_air_sound_bus, G_TYPE_OBJECT)

enum
{
	SIGNAL_SOUND,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lrg_air_sound_bus_finalize (GObject *object)
{
	g_clear_object (&LRG_AIR_SOUND_BUS (object)->field);
	G_OBJECT_CLASS (lrg_air_sound_bus_parent_class)->finalize (object);
}

static void
lrg_air_sound_bus_class_init (LrgAirSoundBusClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_air_sound_bus_finalize;

	/**
	 * LrgAirSoundBus::sound:
	 * @bus: the bus
	 * @sound: the sound; keep a reference to play it later
	 *
	 * Something makes a sound.  Emitted on the level's thread, for times
	 * within the step that is being done.
	 *
	 * Since: 0.36
	 */
	signals[SIGNAL_SOUND] =
		g_signal_new ("sound", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1,
		              LRG_TYPE_AIR_PULSE);
}

static void
lrg_air_sound_bus_init (LrgAirSoundBus *self)
{
}

LrgAirSoundBus *
lrg_air_sound_bus_new (void)
{
	return g_object_new (LRG_TYPE_AIR_SOUND_BUS, NULL);
}

LrgAirSoundBus *
lrg_air_sound_bus_get (LrgWorld3D *world)
{
	LrgAirSoundBus *self;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);

	self = g_object_get_data (G_OBJECT (world), "lrg-air-sound-bus");
	if (self == NULL)
	{
		self = lrg_air_sound_bus_new ();
		g_object_set_data_full (G_OBJECT (world), "lrg-air-sound-bus", self, g_object_unref);
	}
	return self;
}

gboolean
_lrg_air_sound_bus_is_heard (LrgAirSoundBus *self)
{
	return self->field != NULL || g_signal_has_handler_pending (self, signals[SIGNAL_SOUND], 0, TRUE);
}

void
lrg_air_sound_bus_emit (LrgAirSoundBus *self,
                        LrgAirPulse    *sound)
{
	g_return_if_fail (LRG_IS_AIR_SOUND_BUS (self) && sound != NULL);

	if (self->field != NULL)
		(void) lrg_air_free_field_play (self->field, sound);
	g_signal_emit (self, signals[SIGNAL_SOUND], 0, sound);
}

void
lrg_air_sound_bus_set_listener (LrgAirSoundBus *self,
                                const gfloat   *position)
{
	g_return_if_fail (LRG_IS_AIR_SOUND_BUS (self));
	g_return_if_fail (position == NULL || (isfinite (position[0]) && isfinite (position[1]) && isfinite (position[2])));

	self->has_listener = position != NULL;
	if (position == NULL)
		return;
	memcpy (self->listener, position, sizeof self->listener);
	if (self->field != NULL)
		lrg_air_free_field_set_listener (self->field, position);
}

gboolean
lrg_air_sound_bus_get_listener (LrgAirSoundBus *self,
                                gfloat         *out_position)
{
	g_return_val_if_fail (LRG_IS_AIR_SOUND_BUS (self) && out_position != NULL, FALSE);
	memcpy (out_position, self->listener, sizeof self->listener);
	return self->has_listener;
}

void
lrg_air_sound_bus_set_field (LrgAirSoundBus  *self,
                             LrgAirFreeField *field)
{
	g_return_if_fail (LRG_IS_AIR_SOUND_BUS (self));
	g_return_if_fail (field == NULL || LRG_IS_AIR_FREE_FIELD (field));

	g_set_object (&self->field, field);
	if (field != NULL && self->has_listener)
		lrg_air_free_field_set_listener (field, self->listener);
}
