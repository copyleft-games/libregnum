/* lrg-living-save.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A living body as bytes: little-endian numbers, one after the other, in the order in
 * which walk() goes through them, whether it writes or reads.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-dynamics-private.h"
#include "lrg-living-private.h"

#define MAGIC (0x33564c4cu)    /* "LLV3" */

typedef struct
{
	GByteArray   *out;         /* writing, or */
	const guint8 *data;        /* reading */
	gsize         size;
	gsize         at;
	gboolean      bad;
	guint         legs_pass;   /* read, for when all of it is good */
	gfloat        normals[9][3];
} Stream;

static void
word (Stream  *s,
      guint32 *value)
{
	guint32 raw;

	if (s->out != NULL)
	{
		raw = GUINT32_TO_LE (*value);
		g_byte_array_append (s->out, (const guint8 *) &raw, sizeof raw);
		return;
	}
	if (s->bad || s->at + sizeof raw > s->size)
	{
		s->bad = TRUE;
		return;
	}
	memcpy (&raw, s->data + s->at, sizeof raw);
	s->at += sizeof raw;
	*value = GUINT32_FROM_LE (raw);
}

static void
number (Stream *s,
        gfloat *value,
        guint   n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		guint32 raw;

		memcpy (&raw, &value[i], sizeof raw);
		word (s, &raw);
		if (s->out == NULL && !s->bad)
		{
			gfloat read;

			memcpy (&read, &raw, sizeof read);
			if (!isfinite (read) || fabsf (read) > 1e7f)
				s->bad = TRUE;
			else
				value[i] = read;
		}
	}
}

/* a whole number from @least to @most */
static void
whole (Stream *s,
       gint   *value,
       gint    least,
       gint    most)
{
	guint32 raw = (guint32) *value;

	word (s, &raw);
	if (s->out == NULL && !s->bad)
	{
		if ((gint32) raw < least || (gint32) raw > most)
			s->bad = TRUE;
		else
			*value = (gint32) raw;
	}
}

/* one number from @least to @most */
static void
share (Stream *s,
       gfloat *value,
       gfloat  least,
       gfloat  most)
{
	number (s, value, 1);
	if (s->out == NULL && !(*value >= least && *value <= most))
		s->bad = TRUE;
}

#define WHOLE(member, least, most) \
	G_STMT_START { gint value_ = (gint) (member); whole (s, &value_, (least), (most)); (member) = value_; } G_STMT_END

/* @still: poses and velocities of the bodies, 13 numbers each */
static void
walk (LrgLivingBody *self,
      Stream        *s,
      gfloat        *still)
{
	guint32 magic = MAGIC;
	guint32 n = self->n;
	guint   i;

	word (s, &magic);
	word (s, &n);
	if (magic != MAGIC || n != self->n)
	{
		s->bad = TRUE;
		return;
	}
	number (s, still, 13u * self->n);
	for (i = 0; i < self->n; i++)
	{
		LivingPart *part = &self->parts[i];
		guint       a;

		number (s, part->act, 3);
		number (s, part->wanted, 4);
		for (a = 0; a < 3; a++)
		{
			share (s, &part->rests[a].active, 0.0f, 1.0f);
			share (s, &part->rests[a].tired, 0.0f, 1.0f);
		}
	}
	/* within what their properties allow */
	share (s, &self->strength, 0.0f, 100.0f);
	share (s, &self->female, 0.0f, 1.0f);
	share (s, &self->body_mass, 0.0f, 1e4f);
	share (s, &self->reaction, 0.0f, 0.5f);
	share (s, &self->help, 0.0f, 1e4f);
	share (s, &self->rise_help, 0.0f, 1.0f);
	share (s, &self->tone_time, 0.0f, 10.0f);
	share (s, &self->tissue, 0.0f, 100.0f);
	share (s, &self->sway, 0.0f, 10.0f);
	share (s, &self->grip, 0.0f, 100.0f);
	for (i = 0; i < 2; i++)
	{
		share (s, &self->grips[i].rest.active, 0.0f, 1.0f);
		share (s, &self->grips[i].rest.tired, 0.0f, 1.0f);
		number (s, &self->grips[i].wait, 1);
	}
	WHOLE (self->sway_seed, 0, G_MAXINT);
	number (s, &self->sway_at[0][0], 4);
	number (s, &self->rise_lifted, 1);
	number (s, self->region, LRG_LIVING_N_REGIONS);
	WHOLE (self->awake, 0, 1);
	WHOLE (self->tires, 0, 1);
	WHOLE (self->rises, 0, 1);
	number (s, self->last_vel, 3);
	number (s, self->expected, 3);
	number (s, &self->surprise[0][0], 3 * LIVING_DELAY);
	WHOLE (self->surprises, 0, G_MAXINT);
	number (s, self->ahead, 3);
	WHOLE (self->state, LRG_LIVING_STANDS, LRG_LIVING_LIMP);
	number (s, &self->since, 1);
	WHOLE (self->swing, -1, 1);
	WHOLE (self->swing_off, 0, 1);
	WHOLE (self->swing_aimed, 0, 1);
	number (s, &self->swing_aim[0][0], 12);
	number (s, &self->swing_done, 1);
	number (s, &self->landed_high, 1);
	WHOLE (self->shift, -1, 1);
	WHOLE (self->swing_dropped, 0, 1);
	{
		guint pass = self->legs_pass;

		WHOLE (pass, 0, 0x1ff);
		WHOLE (self->crossing, 0, 1);
		number (s, &self->passing, 1);
		/* On which side of the other each is.  That is not in the copy a save is tried on, so it waits
		 * until all of it is known to be good. */
		for (i = 0; i < 9; i++)
		{
			if (s->out != NULL)
				memcpy (s->normals[i], self->leg_touch[i]->normal, sizeof s->normals[i]);
			number (s, s->normals[i], 3);
		}
		s->legs_pass = pass;
	}
	number (s, &self->shifted, 1);
	WHOLE (self->swing_calm, 0, 1);
	WHOLE (self->follow, -1, 1);
	number (s, &self->follow_time, 1);
	WHOLE (self->closing, 0, 1);
	WHOLE (self->again, 0, 1);
	WHOLE (self->backwards, 0, 1);
	number (s, &self->hips_turn, 1);
	number (s, &self->hips_turn_to, 1);
	number (s, &self->swing_time, 1);
	number (s, &self->swing_lift, 1);
	number (s, &self->swing_all, 1);
	number (s, self->swing_from, 3);
	number (s, self->swing_to, 3);
	number (s, &self->missing, 1);
	number (s, &self->airborne, 1);
	number (s, &self->steady, 1);
	WHOLE (self->steps, 0, G_MAXINT);
	number (s, self->lean, 2);
	number (s, self->need, 3);
	number (s, &self->lost, 1);
	number (s, &self->sank, 1);
	number (s, &self->carried, 1);
	number (s, &self->worry, 1);
	number (s, &self->arm_way, 1);
	number (s, &self->crouch, 1);
	number (s, self->last_fall, 3);
	number (s, &self->low, 1);
	number (s, &self->stooped, 1);
	number (s, &self->turn_wish, 1);
	number (s, &self->flinch.wait, 1);
	number (s, &self->flinch.left, 1);
	number (s, &self->flinch.hold, 1);
	number (s, &self->flinch.now, 1);
	number (s, &self->flinch.twist, 1);
	number (s, &self->flinch.turn, 1);
	number (s, &self->flinch.bend, 1);
	number (s, self->flinch.drift, 3);
	WHOLE (self->flinch.hand, -1, 1);
	WHOLE (self->flinch.part, 0, (gint) self->n - 1);
	number (s, self->flinch.place, 3);
	WHOLE (self->rise_mirrored, 0, 1);
	WHOLE (self->rise_pose, 0, RISE_POSES);
	WHOLE (self->rise_stage, 0, RISE_STAGES);
	WHOLE (self->rise_front, 0, 1);
	WHOLE (self->rise_again, 0, 1);
	WHOLE (self->rise_turned, 0, 1);
	number (s, &self->rise_turn, 1);
	number (s, self->rise_from, 3);
	number (s, &self->rise_high, 1);
	number (s, &self->rise_hands[0][0], 6);
	number (s, &self->rise_flat, 1);
	number (s, &self->rise_time, 1);
	WHOLE (self->tries, 0, MOST_TRIES);
}

GBytes *
lrg_living_body_save (LrgLivingBody *self)
{
	Stream s = { NULL, NULL, 0, 0, FALSE, 0, { { 0.0f } } };
	gfloat still[13 * LIVING_MAX_PARTS];
	guint  i;

	g_return_val_if_fail (LRG_IS_LIVING_BODY (self), NULL);
	memset (still, 0, sizeof still);
	for (i = 0; i < self->n; i++)
	{
		gfloat *one = still + 13 * i;

		lrg_dynamics_world_get_position (self->world, self->parts[i].body, one, NULL);
		lrg_dynamics_world_get_orientation (self->world, self->parts[i].body, one + 3, NULL);
		lrg_dynamics_world_get_linear_velocity (self->world, self->parts[i].body, one + 7, NULL);
		lrg_dynamics_world_get_angular_velocity (self->world, self->parts[i].body, one + 10, NULL);
	}
	s.out = g_byte_array_new ();
	walk (self, &s, still);
	return g_byte_array_free_to_bytes (s.out);
}

gboolean
lrg_living_body_load (LrgLivingBody  *self,
                      GBytes         *data,
                      GError        **error)
{
	/* only what the bytes write to, tried on a copy */
	g_autofree LrgLivingBody *trial = NULL;
	Stream                    s = { NULL, NULL, 0, 0, FALSE, 0, { { 0.0f } } };
	gfloat                    still[13 * LIVING_MAX_PARTS];
	guint                     i;

	g_return_val_if_fail (LRG_IS_LIVING_BODY (self), FALSE);
	g_return_val_if_fail (data != NULL, FALSE);
	memset (still, 0, sizeof still);
	trial = g_new (LrgLivingBody, 1);
	memcpy (trial, self, sizeof *trial);
	s.data = g_bytes_get_data (data, &s.size);
	walk (trial, &s, still);
	for (i = 0; !s.bad && i < self->n; i++)
	{
		const gfloat *q = still + 13 * i + 3;
		const gfloat *w = trial->parts[i].wanted;

		s.bad = fabsf (q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3] - 1.0f) > 1e-2f
		        || fabsf (w[0] * w[0] + w[1] * w[1] + w[2] * w[2] + w[3] * w[3] - 1.0f) > 1e-2f;
	}
	if (s.bad || s.at != s.size)
	{
		g_set_error (error, LRG_RAGDOLL_ERROR, LRG_RAGDOLL_ERROR_FORMAT, "this is no save of a living body with %u parts", self->n);
		return FALSE;
	}
	/* A save does not say what they held: they take hold again.  Else it hung on to what it had here. */
	for (i = 0; i < 2; i++)
	{
		_living_let_go (self, i);
		trial->grips[i].hold = NULL;
		trial->grips[i].reaches = FALSE;
		trial->grips[i].looked = trial->grips[i].calm = 0.0f;
	}
	memcpy (self, trial, sizeof *self);
	self->weighed = 0.0f;                /* its build is worked out again */
	_living_let_legs_pass (self, s.legs_pass);
	for (i = 0; i < 9; i++)
		memcpy (self->leg_touch[i]->normal, s.normals[i], sizeof self->leg_touch[i]->normal);
	for (i = 0; i < self->n; i++)
	{
		const gfloat *one = still + 13 * i;

		lrg_dynamics_world_set_pose (self->world, self->parts[i].body, one, one + 3, NULL);
		lrg_dynamics_world_set_linear_velocity (self->world, self->parts[i].body, one + 7, NULL);
		lrg_dynamics_world_set_angular_velocity (self->world, self->parts[i].body, one + 10, NULL);
		lrg_dynamics_world_wake_body (self->world, self->parts[i].body, NULL);
	}
	return TRUE;
}
