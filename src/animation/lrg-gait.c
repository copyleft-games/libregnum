/* lrg-gait.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * In the space of the body x is ahead, y up and z to the right, as in all rigs.  Turns about
 * z are called tilts here: a bone that hangs down and is tilted by a positive angle points
 * ahead.
 *
 * All of it is reckoned in the size of the rig: places of the world are divided by the
 * scale, and with them gravity.
 *
 * It is a drawing, not a part of the simulation: nothing in it is saved.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../scene/lrg-mesh-data.h"
#include "lrg-gait-private.h"

#define BONES(self) ((const LrgRigBone *) (gpointer) (self)->rig->bones->data)
#define GRAVITY    9.81f
#define PI_F       ((gfloat) G_PI)
/* v^2 / (g h): there it goes over into the next gait, and back at a little less */
#define TO_TROT    0.5f
#define TO_GALLOP  2.5f
#define BACK       0.8f
#define SLOW       0.04f    /* m/s for a leg of 1 m: that is standing */
#define FAR_OFF    0.13f    /* of the leg: a foot that far from its place is put back */
#define PUT_BACK   0.32f    /* s that it takes */
#define STEEP      0.65f    /* rad that a body leans at the most */
#define LONGEST    0.78f    /* of the leg: so far the body goes over a foot on the ground */
#define GIVES      0.13f    /* of the leg: so far the body goes down for feet that are far away */
#define CROUCHES   0.24f    /* the same at a walk */
#define BLADE      0.55f    /* how far a shoulder blade goes with its leg */
#define JUMPED     60.0f    /* m/s: it did not run there */

typedef struct
{
	guint    limb;
	gint     bone[3];     /* upper, lower, and that to the hoof */
	gint     hoof;        /* or -1 */
	gint     shoulder;    /* the blade it hangs on, or -1 */
	gfloat   sole[3];     /* at rest */
	gfloat   ankle[3];    /* from the joint of the hoof to the sole, at rest */
	gfloat   toe[3];      /* and from the sole to the toe over which it rolls */
	gfloat   shank[3];    /* from the wrist to the joint of the hoof, at rest */
	gfloat   shank_long;
	gfloat   lean;        /* of the leg at rest, rad */
	gfloat   reach;       /* the upper two bones when they are straight */

	gfloat   at[3];       /* where the sole should be, in the world */
	gfloat   from[3];     /* and was when it was lifted */
	gfloat   to[3];       /* and will be */
	gfloat   ground;      /* the height under it, as the body feels it */
	gfloat   slope;       /* of the ground along the body, rad */
	gfloat   next_slope;
	gboolean down;
	gfloat   air;         /* how much of the time in the air is over, 0 to 1 */
	gfloat   stance;      /* and of that on the ground */
	gboolean looked;      /* it has looked again where it will be put */
	gboolean strains;     /* the leg is as long as it gets */
	gfloat   lifted;      /* at which part of the stride it was lifted */
	gfloat   offset;      /* when in the stride it is put down */
	gfloat   limp;
	gfloat   real[3];     /* where the bones have it */
} Foot;

struct _LrgGait
{
	GObject            parent_instance;

	LrgRig            *rig;
	LrgBonePose       *local;
	LrgBonePose       *world;
	guint              n_bones;
	Foot               feet[LRG_GAIT_FEET];
	gint               neck[4];      /* from the chest to the head, -1 for none */
	gint               spine;
	gint               chest;
	gint               head;
	gfloat             leg;          /* m from the ground to the hip */
	gfloat             half;         /* m from the middle to the hips or the shoulders */
	gfloat             middle;       /* x of that */
	gfloat             belly;        /* m under it */
	gfloat             thick;        /* half as wide as it is */

	LrgGaitGroundFunc  ground;
	gpointer           ground_data;
	GDestroyNotify     ground_free;

	LrgGaitPosture     posture;
	gfloat             graze;        /* 0 to 1, all of them */
	gfloat             watch;
	gfloat             lie;
	gfloat             sleep;
	gfloat             dead;

	gboolean           has_been;
	gfloat             last[3];
	gfloat             turn;         /* about the upright, rad */
	gfloat             way[3];       /* m/s */
	gfloat             turning;      /* rad/s */
	LrgGaitKind        kind;
	gfloat             phase;
	gfloat             duty;
	gfloat             stride;
	gfloat             height;       /* of the body over the entity */
	gfloat             pitch;
	gfloat             drop;         /* so that all feet reach the ground */
	gfloat             time;
	gfloat             bow;          /* rad that it goes down in front to reach the ground */
	gfloat             neck_most;    /* share at which the neck points down */
	gfloat             scale;        /* the world over the rig */
};

G_DEFINE_FINAL_TYPE (LrgGait, lrg_gait, G_TYPE_OBJECT)

GType
lrg_gait_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_GAIT_KIND_STAND, "LRG_GAIT_KIND_STAND", "stand" },
			{ LRG_GAIT_KIND_WALK, "LRG_GAIT_KIND_WALK", "walk" },
			{ LRG_GAIT_KIND_TROT, "LRG_GAIT_KIND_TROT", "trot" },
			{ LRG_GAIT_KIND_GALLOP, "LRG_GAIT_KIND_GALLOP", "gallop" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgGaitKind", values));
	}
	return type;
}

GType
lrg_gait_posture_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_GAIT_POSTURE_UP, "LRG_GAIT_POSTURE_UP", "up" },
			{ LRG_GAIT_POSTURE_GRAZE, "LRG_GAIT_POSTURE_GRAZE", "graze" },
			{ LRG_GAIT_POSTURE_WATCH, "LRG_GAIT_POSTURE_WATCH", "watch" },
			{ LRG_GAIT_POSTURE_LIE, "LRG_GAIT_POSTURE_LIE", "lie" },
			{ LRG_GAIT_POSTURE_SLEEP, "LRG_GAIT_POSTURE_SLEEP", "sleep" },
			{ LRG_GAIT_POSTURE_DEAD, "LRG_GAIT_POSTURE_DEAD", "dead" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgGaitPosture", values));
	}
	return type;
}

/* ==========================================================================
 * Numbers
 * ========================================================================== */

static gfloat
mix (gfloat a,
     gfloat b,
     gfloat t)
{
	return a + (b - a) * t;
}

static gfloat
ease (gfloat t)
{
	t = CLAMP (t, 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

static gfloat
follow (gfloat delta,
        gfloat seconds)
{
	return 1.0f - expf (-delta / seconds);
}

static void
go_to (gfloat *value,
       gfloat  want,
       gfloat  delta,
       gfloat  seconds)
{
	*value += CLAMP (want - *value, -delta / seconds, delta / seconds);
}

static void
tilt (gfloat  angle,
      gfloat *q)
{
	q[0] = q[1] = 0.0f;
	q[2] = sinf (0.5f * angle);
	q[3] = cosf (0.5f * angle);
}

/* From the space of the body into the world, by the turn about the upright, and back. */
static void
to_world (const LrgGait *self,
          const gfloat  *body,
          gfloat        *out)
{
	const gfloat c = cosf (self->turn);
	const gfloat s = sinf (self->turn);
	const gfloat x = body[0];
	const gfloat z = body[2];

	out[0] = self->last[0] + c * x + s * z;
	out[1] = self->last[1] + body[1];
	out[2] = self->last[2] - s * x + c * z;
}

static void
to_body (const LrgGait *self,
         const gfloat  *world,
         gfloat        *out)
{
	const gfloat c = cosf (self->turn);
	const gfloat s = sinf (self->turn);
	const gfloat x = world[0] - self->last[0];
	const gfloat z = world[2] - self->last[2];

	out[0] = c * x - s * z;
	out[1] = world[1] - self->last[1];
	out[2] = s * x + c * z;
}

/* Turns a bone more, about an axis of the body: @q first, in its own place. */
static void
turn_more (LrgGait      *self,
           gint          bone,
           const gfloat *q)
{
	const gint parent = BONES (self)[bone].parent;
	gfloat     base[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat     back[4];
	gfloat     now[4];

	if (parent >= 0)
		memcpy (base, &self->world[parent].rotation_x, sizeof base);
	quat_conjugate (base, back);
	quat_mul (base, &self->local[bone].rotation_x, now);
	quat_mul (q, now, now);
	quat_mul (back, now, &self->local[bone].rotation_x);
	_lrg_rig_to_world (self->rig, self->local, self->world, (guint) bone);
}

/* The far end of a bone, in the space of the body. */
static void
find_end (LrgGait *self,
          gint     bone,
          gfloat  *out)
{
	const LrgRigBone *b = &BONES (self)[bone];
	gfloat            way[3];
	guint             k;

	for (k = 0; k < 3; k++)
		way[k] = b->to[k] - b->at[k];
	quat_rotate (&self->world[bone].rotation_x, way, out);
	for (k = 0; k < 3; k++)
		out[k] += (&self->world[bone].position_x)[k];
}

/* ==========================================================================
 * Feet
 * ========================================================================== */

/* The ground at a place, and how it leans along the body. */
static void
look_at_ground (LrgGait *self,
                gfloat  *at,
                gfloat  *slope)
{
	gfloat height = self->last[1];
	gfloat normal[3] = { 0.0f, 1.0f, 0.0f };

	at[1] = self->last[1];
	if (self->ground != NULL)
	{
		const gfloat place[3] = { at[0] * self->scale, at[1] * self->scale, at[2] * self->scale };

		if (self->ground (place, &height, normal, self->ground_data) && isfinite (height) && isfinite (normal[0] + normal[1] + normal[2]))
			at[1] = height / self->scale;
		else
		{
			normal[0] = normal[2] = 0.0f;
			normal[1] = 1.0f;
		}
	}
	/* ahead in the world is (cos, 0, -sin) */
	*slope = CLAMP (atan2f (-(normal[0] * cosf (self->turn) - normal[2] * sinf (self->turn)), MAX (normal[1], 0.2f)), -0.9f, 0.9f);
}

/* Where a foot will be wanted in the middle of its time on the ground, @ahead seconds on. */
static void
foresee (LrgGait    *self,
         const Foot *foot,
         gfloat      ahead,
         gfloat     *out)
{
	const gfloat turn = self->turn + self->turning * ahead;
	const gfloat c = cosf (turn);
	const gfloat s = sinf (turn);

	out[0] = self->last[0] + self->way[0] * ahead + c * foot->sole[0] + s * foot->sole[2];
	out[2] = self->last[2] + self->way[2] * ahead - s * foot->sole[0] + c * foot->sole[2];
	out[1] = self->last[1];
}

static void
lift (Foot *foot)
{
	foot->down = FALSE;
	foot->air = 0.0f;
	foot->looked = FALSE;
	foot->strains = FALSE;
	foot->lifted = 0.0f;
	memcpy (foot->from, foot->at, sizeof foot->from);
}

/* Puts all four where they belong, at once. */
static void
set_down (LrgGait *self)
{
	guint i;

	for (i = 0; i < LRG_GAIT_FEET; i++)
	{
		Foot *foot = &self->feet[i];

		foresee (self, foot, 0.0f, foot->at);
		look_at_ground (self, foot->at, &foot->slope);
		memcpy (foot->from, foot->at, sizeof foot->from);
		memcpy (foot->to, foot->at, sizeof foot->to);
		foot->ground = foot->at[1];
		foot->down = TRUE;
		foot->air = 0.0f;
		foot->stance = 0.5f;
	}
}

/* A foot in the air on its way, @air of it done; @ahead s until it is wanted. */
static void
swing (LrgGait *self,
       Foot    *foot,
       gfloat   air,
       gfloat   ahead,
       gfloat   high)
{
	const gfloat t = ease (air);
	const gfloat before = foot->to[1];
	const gboolean first = foot->air <= 0.0f;

	foot->air = CLAMP (air, 1e-4f, 1.0f);
	foresee (self, foot, ahead, foot->to);
	/* it looks when it is lifted, and once more when it knows better */
	if (first || (!foot->looked && air > 0.6f))
	{
		look_at_ground (self, foot->to, &foot->next_slope);
		foot->looked = !first;
	}
	else
		foot->to[1] = before;
	foot->at[0] = mix (foot->from[0], foot->to[0], t);
	foot->at[2] = mix (foot->from[2], foot->to[2], t);
	/* over an edge it goes up first and ahead then, down a step the other way about */
	{
		const gfloat rise = foot->to[1] - foot->from[1];
		const gfloat base = rise > 0.0f ? ease (1.7f * air) : ease (1.7f * air - 0.7f);

		foot->at[1] = foot->from[1] + rise * base + high * sinf (PI_F * powf (air, 0.85f));
	}
	foot->ground = mix (foot->from[1], foot->to[1], t);
	foot->slope = mix (foot->slope, foot->next_slope, t * t);
}

static void
land (LrgGait *self,
      Foot    *foot)
{
	if (foot->air > 0.0f && !foot->looked)
		look_at_ground (self, foot->to, &foot->next_slope);
	if (foot->air > 0.0f)
	{
		memcpy (foot->at, foot->to, sizeof foot->at);
		foot->slope = foot->next_slope;
	}
	foot->ground = foot->at[1];
	foot->down = TRUE;
	foot->air = 0.0f;
	foot->stance = 0.0f;
}

/* When feet are put down: walk, trot and gallop, for front left, front right, back left and
 * back right.  In a walk a front foot follows the back foot of its side by a quarter, in a
 * trot by a half (Hildebrand's diagrams); the gallop is one of many, by eye. */
static const gfloat offsets[3][LRG_GAIT_FEET] = {
	{ 0.25f, 0.75f, 0.0f, 0.5f },
	{ 0.50f, 1.00f, 0.0f, 0.5f },
	{ 0.42f, 0.55f, 0.0f, 0.13f }
};

static void
choose_gait (LrgGait *self,
             gfloat   froude,
             gfloat   delta)
{
	LrgGaitKind  kind = self->kind;
	const gfloat quick = follow (delta, 0.12f);
	gfloat       duty;
	guint        i;

	if (kind == LRG_GAIT_KIND_STAND)
		kind = LRG_GAIT_KIND_WALK;
	if (kind == LRG_GAIT_KIND_WALK && froude > TO_TROT)
		kind = LRG_GAIT_KIND_TROT;
	if (kind == LRG_GAIT_KIND_TROT && froude > TO_GALLOP)
		kind = LRG_GAIT_KIND_GALLOP;
	if (kind == LRG_GAIT_KIND_GALLOP && froude < BACK * TO_GALLOP)
		kind = LRG_GAIT_KIND_TROT;
	if (kind == LRG_GAIT_KIND_TROT && froude < BACK * TO_TROT)
		kind = LRG_GAIT_KIND_WALK;
	if (kind == LRG_GAIT_KIND_WALK)
		duty = mix (0.75f, 0.62f, sqrtf (froude / TO_TROT));
	else if (kind == LRG_GAIT_KIND_TROT)
		duty = mix (0.52f, 0.42f, (froude - TO_TROT) / (TO_GALLOP - TO_TROT));
	else
		duty = mix (0.34f, 0.20f, (froude - TO_GALLOP) / 25.0f);
	/* the fit of Alexander and Jayes for running mammals, not shorter than a slow step */
	self->stride = self->leg * MAX (2.4f * powf (froude, 0.34f), 0.55f);
	duty = CLAMP (MIN (duty, LONGEST * self->leg / self->stride), 0.08f, 0.8f);
	if (self->kind == LRG_GAIT_KIND_STAND)
	{
		/* it begins with the foot that is the farthest behind */
		gfloat  least = G_MAXFLOAT;
		gfloat  body[3];

		self->duty = duty;
		for (i = 0; i < LRG_GAIT_FEET; i++)
		{
			self->feet[i].offset = offsets[kind - 1][i];
			to_body (self, self->feet[i].at, body);
			if (body[0] - self->feet[i].sole[0] < least)
			{
				least = body[0] - self->feet[i].sole[0];
				self->phase = self->feet[i].offset + duty - 0.02f;
			}
		}
	}
	self->kind = kind;
	self->duty += (duty - self->duty) * quick;
	for (i = 0; i < LRG_GAIT_FEET; i++)
	{
		const gfloat by = remainderf (offsets[kind - 1][i] - self->feet[i].offset, 1.0f);

		self->feet[i].offset += by * quick;
	}
}

static void
walk (LrgGait *self,
      gfloat   speed,
      gfloat   delta)
{
	const gfloat froude = speed * speed * self->scale / (GRAVITY * self->leg);
	gfloat       lasts;
	gfloat       share;
	guint        i;

	choose_gait (self, froude, delta);
	lasts = self->stride / speed;
	/* a foot is put down once in a step of ours, however long that is */
	self->phase += MIN (delta / lasts, 0.45f);
	self->phase -= floorf (self->phase);
	share = self->kind == LRG_GAIT_KIND_WALK ? 0.42f : self->kind == LRG_GAIT_KIND_TROT ? 0.6f : 0.95f;
	for (i = 0; i < LRG_GAIT_FEET; i++)
	{
		Foot        *foot = &self->feet[i];
		const gfloat duty = self->duty * (1.0f - 0.5f * foot->limp);
		gfloat       p = self->phase - foot->offset;
		gfloat       ahead;

		p -= floorf (p);
		/* put down, or still there; one that is left far behind is lifted before its time */
		if (p < duty && (foot->down ? !(foot->strains && p > 0.4f * duty) : p < foot->lifted))
		{
			if (!foot->down)
				land (self, foot);
			foot->stance = p / duty;
			continue;
		}
		if (foot->down)
		{
			lift (foot);
			foot->lifted = MIN (p, duty);
		}
		else if (p < foot->lifted)
		{
			/* the stride has changed under it */
			land (self, foot);
			foot->stance = p / duty;
			continue;
		}
		ahead = lasts * (1.0f - p + 0.5f * duty);
		p = (p - foot->lifted) / (1.0f - foot->lifted);
		swing (self, foot, MAX (p, 1e-4f), ahead, share * foot->shank_long);
	}
}

/* Feet that are in the air come down, and those that are not under the body are put there. */
static void
stand (LrgGait *self,
       gfloat   delta)
{
	gboolean one = FALSE;
	guint    i;

	self->kind = LRG_GAIT_KIND_STAND;
	self->stride = 0.0f;
	for (i = 0; i < LRG_GAIT_FEET; i++)
	{
		Foot *foot = &self->feet[i];

		if (foot->down)
			continue;
		one = TRUE;
		if (foot->air + delta / PUT_BACK >= 1.0f)
		{
			foresee (self, foot, 0.0f, foot->to);
			foot->looked = FALSE;
			land (self, foot);
			foot->stance = 0.5f;
		}
		else
			swing (self, foot, foot->air + delta / PUT_BACK, 0.0f, 0.3f * foot->shank_long);
	}
	for (i = 0; i < LRG_GAIT_FEET && !one; i++)
	{
		/* a back foot first */
		Foot        *foot = &self->feet[(i + 2) % LRG_GAIT_FEET];
		gfloat       want[3];
		const gfloat far_off = FAR_OFF * self->leg;

		foresee (self, foot, 0.0f, want);
		foot->stance = 0.5f;
		if ((want[0] - foot->at[0]) * (want[0] - foot->at[0]) + (want[2] - foot->at[2]) * (want[2] - foot->at[2]) > far_off * far_off)
		{
			lift (foot);
			one = TRUE;
		}
	}
}

/* ==========================================================================
 * The body over them
 * ========================================================================== */

/* How the body stands over the ground: as high as its feet have it, leaning with them. */
static void
carry (LrgGait *self,
       gfloat   delta)
{
	const gfloat front = 0.5f * (self->feet[0].ground + self->feet[1].ground);
	const gfloat back = 0.5f * (self->feet[2].ground + self->feet[3].ground);
	const gfloat quick = follow (delta, 0.09f);
	const gfloat pitch = CLAMP (atan2f (front - back, 2.0f * self->half), -STEEP, STEEP);
	const gfloat height = CLAMP (0.5f * (front + back) - self->last[1], -self->leg, self->leg);

	self->pitch += (pitch - self->pitch) * quick;
	self->height += (height - self->height) * quick;
}

/* Bones of the trunk: where it is, how it bobs, stretches and bends. */
static void
pose_trunk (LrgGait *self)
{
	const gfloat  round = 2.0f * PI_F * self->phase;
	const gfloat  down = self->lie * MAX (self->belly, 0.0f);
	gfloat        bob = 0.0f;
	gfloat        nod = 0.0f;
	gfloat        flex = 0.0f;
	gfloat        q[4];
	gfloat        roll[4];
	gfloat        r[3];
	LrgBonePose   body;
	LrgBonePose   rest;
	guint         i;

	_lrg_rig_rest (self->rig, self->local);
	if (self->kind == LRG_GAIT_KIND_WALK)
		bob = 0.008f * sinf (2.0f * round);
	else if (self->kind == LRG_GAIT_KIND_TROT)
		bob = 0.018f * sinf (2.0f * round);
	else if (self->kind == LRG_GAIT_KIND_GALLOP)
	{
		bob = 0.035f * sinf (round - 0.6f);
		nod = 0.055f * sinf (round + 0.4f);
		flex = 0.13f * sinf (round + 1.9f);
	}
	else
		/* it breathes */
		bob = 0.002f * sinf (1.6f * self->time);
	/* down in front, to reach the ground with its mouth */
	nod -= self->bow;
	/* who does not stand on a leg dips over it */
	for (i = 0; i < LRG_GAIT_FEET; i++)
		if (self->feet[i].limp > 0.0f && self->feet[i].down && self->kind != LRG_GAIT_KIND_STAND)
			bob -= 0.045f * self->feet[i].limp * sinf (PI_F * self->feet[i].stance);
	tilt (self->pitch * (1.0f - self->dead) + nod, q);
	if (self->dead > 0.0f)
	{
		roll[0] = sinf (0.25f * PI_F * ease (self->dead));
		roll[1] = roll[2] = 0.0f;
		roll[3] = cosf (0.25f * PI_F * ease (self->dead));
		quat_mul (q, roll, q);
	}
	/* about the middle of the trunk */
	rest = self->local[0];
	r[0] = rest.position_x - self->middle;
	r[1] = rest.position_y - self->leg;
	r[2] = rest.position_z;
	quat_rotate (q, r, r);
	body = rest;
	body.position_x = self->middle + r[0];
	body.position_y = mix (self->leg + self->height - self->drop - down + bob * self->leg, self->height + self->thick, ease (self->dead)) + r[1];
	body.position_z = r[2];
	quat_mul (q, &rest.rotation_x, &body.rotation_x);
	self->local[0] = body;
	_lrg_rig_to_world (self->rig, self->local, self->world, 0);
	if (flex != 0.0f && self->spine > 0)
	{
		tilt (flex, q);
		turn_more (self, self->spine, q);
	}
	if (flex != 0.0f && self->chest > 0)
	{
		tilt (-1.6f * flex, q);
		turn_more (self, self->chest, q);
	}
}

/* Bends the neck: 1 all the way down, below 0 up. */
static const gfloat neck_turns[4] = { 1.45f, 0.80f, 0.35f, 0.0f };

static void
bend_neck (LrgGait           *self,
           const LrgBonePose *was,
           gfloat             share)
{
	guint  i;
	gfloat q[4];

	for (i = 0; i < 4 && self->neck[i] >= 0; i++)
	{
		const gint bone = self->neck[i];

		self->local[bone] = was[bone];
		_lrg_rig_to_world (self->rig, self->local, self->world, (guint) bone);
		/* the neck goes down from the breast, and the head is held against it, so that the
		 * nose is ahead of it both high up and at the ground */
		tilt (share * (bone == self->head ? (share > 0.0f ? 1.35f : 1.9f) : -neck_turns[MIN (i, 2)]), q);
		turn_more (self, bone, q);
	}
}

static void
pose_neck (LrgGait *self)
{
	g_autofree LrgBonePose *was = NULL;
	const gfloat            nod = self->kind == LRG_GAIT_KIND_WALK ? 0.035f * sinf (4.0f * PI_F * self->phase + 0.8f) : 0.0f;
	gfloat                  want = nod - 0.22f * self->watch - 0.12f * self->lie * (1.0f - self->sleep);
	const gfloat            down = MAX (ease (self->graze), ease (self->sleep));
	gfloat                  end[3];

	if (self->head < 0 || self->neck[0] < 0)
		return;
	was = g_new (LrgBonePose, self->n_bones);
	memcpy (was, self->local, self->n_bones * sizeof (LrgBonePose));
	if (down > 0.0f)
	{
		/* as far as the mouth is on the ground */
		const gfloat ground = 0.5f * (self->feet[0].ground + self->feet[1].ground) - self->last[1] + 0.02f * self->leg;
		const gfloat rises = tanf (self->pitch);
		gfloat       low = 0.0f;
		gfloat       high = self->neck_most;
		guint        i;

		for (i = 0; i < 9; i++)
		{
			const gfloat half = 0.5f * (low + high);

			bend_neck (self, was, half);
			find_end (self, self->head, end);
			if (end[1] > ground + rises * (end[0] - self->feet[0].sole[0]))
				low = half;
			else
				high = half;
		}
		/* what the neck is too short for, the legs in front do */
		bend_neck (self, was, low);
		find_end (self, self->head, end);
		self->bow = CLAMP (self->bow + 0.15f * ease (self->graze) * (end[1] - ground - rises * (end[0] - self->feet[0].sole[0])) / self->half, 0.0f, 0.45f * ease (self->graze));
		/* it tears off, and looks for the next */
		want = mix (want, low + (self->graze > 0.0f ? 0.012f * sinf (5.0f * self->time) : 0.0f), down);
	}
	else
		self->bow = 0.0f;
	bend_neck (self, was, want * (1.0f - self->dead));
}

/* How a leg stands: the tilt of its last bone, of its hoof, and where its wrist is, all in
 * the space of the body. */
static void
plan_leg (LrgGait *self,
          Foot    *foot,
          gboolean front,
          gfloat  *out_wrist,
          gfloat  *out_shank,
          gfloat  *out_hoof)
{
	const gfloat     *hip = &self->world[foot->bone[0]].position_x;
	gfloat            sole[3];
	gfloat            q[4];
	gfloat            arm[3];
	gfloat            leg[3];
	gfloat            lean;
	gfloat            fold = 0.0f;
	gfloat            roll = 0.0f;
	guint             k;

	to_body (self, foot->at, sole);
	lean = atan2f (sole[0] - hip[0], MAX (hip[1] - sole[1], 0.2f * self->leg)) - foot->lean;
	if (!foot->down)
	{
		const gfloat high = sole[1] + self->last[1] - foot->ground;
		const gfloat part = CLAMP ((front ? 1.0f : 0.6f) * high / foot->shank_long, 0.0f, 1.2f);

		fold = acosf (1.0f - part);
		/* it trails behind, and is flat before it lands */
		roll = (0.9f * fold + 0.35f) * (1.0f - ease (1.6f * foot->air - 0.5f)) * ease (6.0f * foot->air + 0.6f);
	}
	else if (self->kind != LRG_GAIT_KIND_STAND)
		/* off over the toe */
		roll = 0.95f * ease ((foot->stance - 0.6f) / 0.4f);
	*out_shank = CLAMP ((front ? 1.0f : 0.75f) * lean, -0.9f, 0.9f) - fold;
	*out_hoof = foot->slope - roll;

	/* on the ground it turns about the toe, which stays, in the air about the sole */
	tilt (*out_hoof, q);
	for (k = 0; k < 3; k++)
		arm[k] = foot->ankle[k] + (foot->down ? foot->toe[k] : 0.0f);
	quat_rotate (q, arm, arm);
	if (foot->down)
	{
		gfloat toe[3];

		tilt (foot->slope, q);
		quat_rotate (q, foot->toe, toe);
		for (k = 0; k < 3; k++)
			sole[k] += toe[k];
	}
	tilt (*out_shank, q);
	quat_rotate (q, foot->shank, leg);
	for (k = 0; k < 3; k++)
		out_wrist[k] = sole[k] - arm[k] - leg[k];
}

static gfloat
length_of (const gfloat *a,
           const gfloat *b)
{
	const gfloat x = a[0] - b[0];
	const gfloat y = a[1] - b[1];
	const gfloat z = a[2] - b[2];

	return sqrtf (x * x + y * y + z * z);
}

/* The blade goes with the leg. */
static void
pose_blade (LrgGait *self,
            Foot    *foot,
            gfloat   share)
{
	gfloat sole[3];
	gfloat q[4];

	if (foot->shoulder < 0 || share <= 0.0f)
		return;
	to_body (self, foot->at, sole);
	tilt (share * BLADE * CLAMP (atan2f (sole[0] - self->world[foot->bone[0]].position_x, self->leg) - foot->lean, -0.7f, 0.7f), q);
	turn_more (self, foot->shoulder, q);
}

/* The body goes down until legs reach, but not far: feet that are farther away than that are
 * lifted. */
static void
let_down (LrgGait *self)
{
	/* one that goes slowly has the time to crouch, as down a stair */
	const gfloat most = (self->kind == LRG_GAIT_KIND_WALK ? CROUCHES : GIVES) * self->leg;
	guint  round;
	gfloat need = 0.0f;
	guint  i;

	self->drop = 0.0f;
	for (round = 0; round < 4; round++)
	{
		gfloat more = 0.0f;

		pose_trunk (self);
		for (i = 0; i < LRG_GAIT_FEET; i++)
		{
			Foot  *foot = &self->feet[i];
			gfloat wrist[3];
			gfloat shank;
			gfloat hoof;

			if (round == 0)
				foot->strains = FALSE;
			if (!foot->down)
				continue;
			pose_blade (self, foot, 1.0f);
			plan_leg (self, foot, i < 2, wrist, &shank, &hoof);
			{
				const gfloat lacks = length_of (wrist, &self->world[foot->bone[0]].position_x) - 0.997f * foot->reach;

				foot->strains = lacks > 0.0f && need >= most;
				more = MAX (more, lacks);
			}
		}
		if (more <= 0.0f)
			break;
		need = MIN (need + 1.5f * more, most);
		self->drop = need;
	}
	/* with the blades as they were */
	pose_trunk (self);
}

static void
pose_legs (LrgGait *self)
{
	const gfloat on = 1.0f - ease (self->dead);
	const gfloat lie = ease (self->lie);
	guint        i;
	guint        k;

	for (i = 0; i < LRG_GAIT_FEET; i++)
	{
		Foot              *foot = &self->feet[i];
		const gboolean     front = i < 2;
		const LrgRigBone  *bones = BONES (self);
		gfloat             wrist[3];
		gfloat             shank;
		gfloat             hoof;
		gfloat             q[4];
		gfloat             back[4];
		gfloat             want[4];

		pose_blade (self, foot, on * (1.0f - lie));
		plan_leg (self, foot, front, wrist, &shank, &hoof);
		if (lie > 0.0f)
		{
			/* front legs under the breast, the wrist ahead; back legs folded beside the belly */
			const gfloat *hip = &self->world[foot->bone[0]].position_x;
			const gfloat  thick = MAX (bones[foot->bone[2]].radius, 0.02f * self->leg);
			gfloat        there[3];

			there[0] = hip[0] + (front ? 0.62f : -0.10f) * foot->reach;
			there[1] = self->height + thick + tanf (self->pitch) * (there[0] - self->middle);
			there[2] = foot->sole[2] * (front ? 1.05f : 1.75f);
			for (k = 0; k < 3; k++)
				wrist[k] = mix (wrist[k], there[k], lie);
			/* lifted a little on the way, not dragged through the ground */
			wrist[1] += 0.15f * foot->shank_long * sinf (PI_F * lie);
			shank = mix (shank, front ? -0.5f * PI_F * 1.08f : 0.5f * PI_F - atan2f (foot->shank[0], -foot->shank[1]) - 0.1f, lie);
			hoof = mix (hoof, front ? -0.5f * PI_F * 1.1f : 0.25f, lie);
		}
		tilt (shank, q);
		_lrg_rig_reach (self->rig, foot->limb, wrist, NULL, q, on, self->local, self->world);
		if (foot->hoof >= 0)
		{
			const gint parent = bones[foot->hoof].parent;

			tilt (hoof, want);
			quat_conjugate (&self->world[parent].rotation_x, back);
			quat_mul (back, want, want);
			quat_mix (&self->local[foot->hoof].rotation_x, want, on, &self->local[foot->hoof].rotation_x);
			_lrg_rig_to_world (self->rig, self->local, self->world, (guint) foot->hoof);
		}
		/* where that has got it */
		{
			const gint bone = foot->hoof >= 0 ? foot->hoof : foot->bone[2];
			gfloat     arm[3];
			gfloat     toe[3] = { 0.0f, 0.0f, 0.0f };
			gfloat     sole[3];

			/* the toe stays when the heel goes up */
			for (k = 0; k < 3; k++)
				arm[k] = foot->sole[k] - bones[bone].at[k] + (foot->down ? foot->toe[k] : 0.0f);
			quat_rotate (&self->world[bone].rotation_x, arm, sole);
			if (foot->down)
			{
				tilt (foot->slope, q);
				quat_rotate (q, foot->toe, toe);
			}
			for (k = 0; k < 3; k++)
				sole[k] += (&self->world[bone].position_x)[k] - toe[k];
			to_world (self, sole, foot->real);
		}
	}
}

/* ==========================================================================
 * For everybody
 * ========================================================================== */

LrgGait *
lrg_gait_new (LrgRig  *rig,
              GError **error)
{
	static const gchar *const names[LRG_GAIT_FEET] = { "front_foot.L", "front_foot.R", "back_foot.L", "back_foot.R" };
	static const gchar *const neck[] = { "neck", "neck2", "neck3", "head" };
	g_autoptr(LrgGait)        self = NULL;
	const LrgRigBone         *bones;
	guint                     i;
	guint                     k;
	guint                     n = 0;

	g_return_val_if_fail (LRG_IS_RIG (rig), NULL);

	self = g_object_new (LRG_TYPE_GAIT, NULL);
	self->rig = g_object_ref (rig);
	bones = _lrg_rig_get_bones (rig, &self->n_bones);
	self->belly = G_MAXFLOAT;
	for (i = 0; i < LRG_GAIT_FEET; i++)
	{
		Foot             *foot = &self->feet[i];
		const gint        limb = _lrg_rig_find_limb (rig, names[i]);
		const LrgRigLimb *l;
		const gfloat     *joint;

		if (limb < 0 || !g_array_index (rig->limbs, LrgRigLimb, limb).is_foot)
		{
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING, "the rig \"%s\" has no limb \"%s\" with a heel and a ball", lrg_rig_get_name (rig), names[i]);
			return NULL;
		}
		l = &g_array_index (rig->limbs, LrgRigLimb, limb);
		foot->limb = (guint) limb;
		memcpy (foot->bone, l->bones, sizeof foot->bone);
		foot->hoof = l->toes >= 0 && bones[l->toes].parent == l->bones[2] ? l->toes : -1;
		foot->shoulder = i < 2 ? bones[l->bones[0]].parent : -1;
		if (foot->shoulder >= 0 && strstr (bones[foot->shoulder].name, "shoulder") == NULL)
			foot->shoulder = -1;
		for (k = 0; k < 3; k++)
		{
			foot->sole[k] = 0.5f * (l->heel[k] + l->ball[k]);
			foot->toe[k] = 0.5f * (l->ball[k] - l->heel[k]);
		}
		joint = foot->hoof >= 0 ? bones[foot->hoof].at : foot->sole;
		for (k = 0; k < 3; k++)
		{
			foot->ankle[k] = foot->sole[k] - joint[k];
			foot->shank[k] = joint[k] - bones[l->bones[2]].at[k];
		}
		foot->shank_long = MAX (sqrtf (foot->shank[0] * foot->shank[0] + foot->shank[1] * foot->shank[1] + foot->shank[2] * foot->shank[2]), 1e-3f);
		foot->lean = atan2f (foot->sole[0] - bones[l->bones[0]].at[0], bones[l->bones[0]].at[1] - foot->sole[1]);
		foot->reach = length_of (bones[l->bones[0]].at, bones[l->bones[1]].at) + length_of (bones[l->bones[1]].at, bones[l->bones[2]].at);
	}
	self->leg = MAX (0.5f * (bones[self->feet[2].bone[0]].at[1] + bones[self->feet[3].bone[0]].at[1]), 0.01f);
	self->middle = 0.5f * (self->feet[0].sole[0] + self->feet[2].sole[0]);
	self->half = MAX (0.5f * fabsf (self->feet[0].sole[0] - self->feet[2].sole[0]), 0.05f * self->leg);
	self->spine = lrg_rig_find_bone (rig, "spine");
	self->chest = lrg_rig_find_bone (rig, "chest");
	self->head = lrg_rig_find_bone (rig, "head");
	for (i = 0; i < G_N_ELEMENTS (neck); i++)
	{
		const gint bone = lrg_rig_find_bone (rig, neck[i]);

		if (bone >= 0)
			self->neck[n++] = bone;
	}
	while (n < 4)
		self->neck[n++] = -1;
	/* not past the upright: from there on the mouth would go up again */
	self->neck_most = 1.4f;
	{
		gfloat turns = 0.0f;
		gfloat up = 0.0f;

		for (i = 0; i < 4 && self->neck[i] >= 0; i++)
		{
			const LrgRigBone *bone = &bones[self->neck[i]];

			if (self->neck[i] == self->head)
				break;
			turns += neck_turns[MIN (i, 2)];
			up = atan2f (bone->to[1] - bone->at[1], bone->to[0] - bone->at[0]);
		}
		if (turns > 0.0f)
			self->neck_most = CLAMP ((up + 1.15f) / turns, 0.1f, 1.4f);
	}
	/* what is under the trunk when it lies */
	for (i = 0; i < self->n_bones; i++)
		if (strcmp (bones[i].name, "hips") == 0 || strcmp (bones[i].name, "spine") == 0 || strcmp (bones[i].name, "chest") == 0)
		{
			self->belly = MIN (self->belly, MIN (bones[i].at[1], bones[i].to[1]) - bones[i].radius);
			self->thick = MAX (self->thick, bones[i].radius);
		}
	if (self->belly == G_MAXFLOAT)
		self->belly = 0.6f * self->leg;
	self->local = g_new0 (LrgBonePose, self->n_bones);
	self->world = g_new0 (LrgBonePose, self->n_bones);
	_lrg_rig_rest (rig, self->local);
	_lrg_rig_to_world (rig, self->local, self->world, 0);
	set_down (self);
	return g_steal_pointer (&self);
}

void
lrg_gait_set_ground (LrgGait           *self,
                     LrgGaitGroundFunc  func,
                     gpointer           user_data,
                     GDestroyNotify     destroy)
{
	g_return_if_fail (LRG_IS_GAIT (self));

	if (self->ground_free != NULL)
		self->ground_free (self->ground_data);
	self->ground = func;
	self->ground_data = user_data;
	self->ground_free = destroy;
}

void
lrg_gait_set_scale (LrgGait *self,
                    gfloat   scale)
{
	g_return_if_fail (LRG_IS_GAIT (self));
	g_return_if_fail (scale > 0.0f && isfinite (scale));

	if (scale == self->scale)
		return;
	self->scale = scale;
	self->has_been = FALSE;
}

gfloat
lrg_gait_get_scale (LrgGait *self)
{
	g_return_val_if_fail (LRG_IS_GAIT (self), 1.0f);
	return self->scale;
}

void
lrg_gait_set_posture (LrgGait        *self,
                      LrgGaitPosture  posture)
{
	g_return_if_fail (LRG_IS_GAIT (self));
	g_return_if_fail ((guint) posture <= LRG_GAIT_POSTURE_DEAD);

	self->posture = posture;
}

void
lrg_gait_set_limp (LrgGait *self,
                   guint    foot,
                   gfloat   share)
{
	g_return_if_fail (LRG_IS_GAIT (self));
	g_return_if_fail (foot < LRG_GAIT_FEET);

	self->feet[foot].limp = isfinite (share) ? CLAMP (share, 0.0f, 1.0f) : 0.0f;
}

void
lrg_gait_step (LrgGait      *self,
               const gfloat *position,
               const gfloat *rotation,
               gfloat        delta)
{
	gfloat       place[3];
	const gfloat ahead[3] = { 1.0f, 0.0f, 0.0f };
	gfloat       looks[3];
	gfloat       turn;
	gfloat       speed;
	gfloat       way[3];
	gfloat       far = 0.0f;
	gboolean     lies;
	guint        k;

	g_return_if_fail (LRG_IS_GAIT (self));
	g_return_if_fail (position != NULL && rotation != NULL);

	if (!isfinite (position[0]) || !isfinite (position[1]) || !isfinite (position[2]))
		return;
	for (k = 0; k < 3; k++)
		place[k] = position[k] / self->scale;
	position = place;
	delta = isfinite (delta) ? CLAMP (delta, 0.0f, 0.25f) : 0.0f;
	quat_rotate (rotation, ahead, looks);
	turn = isfinite (looks[0]) && isfinite (looks[2]) ? atan2f (-looks[2], looks[0]) : self->turn;
	for (k = 0; k < 3; k++)
	{
		way[k] = self->has_been && delta > 1e-5f ? (position[k] - self->last[k]) / delta : 0.0f;
		far += (position[k] - self->last[k]) * (position[k] - self->last[k]);
	}
	/* what moves in fixed steps goes all of one in a single short frame: that is no jump */
	if (!self->has_been || (far > 4.0f * self->leg * self->leg && way[0] * way[0] + way[1] * way[1] + way[2] * way[2] > JUMPED * JUMPED / (self->scale * self->scale)))
	{
		memcpy (self->last, position, sizeof self->last);
		self->turn = turn;
		memset (self->way, 0, sizeof self->way);
		self->turning = 0.0f;
		self->kind = LRG_GAIT_KIND_STAND;
		self->height = self->pitch = 0.0f;
		set_down (self);
		carry (self, 10.0f);
		if (!self->has_been)
		{
			/* made asleep, it does not lie down first */
			self->lie = self->posture == LRG_GAIT_POSTURE_LIE || self->posture == LRG_GAIT_POSTURE_SLEEP;
			self->sleep = self->posture == LRG_GAIT_POSTURE_SLEEP;
			self->dead = self->posture == LRG_GAIT_POSTURE_DEAD;
		}
		self->has_been = TRUE;
	}
	else if (delta > 1e-5f)
	{
		const gfloat quick = follow (delta, 0.1f);

		for (k = 0; k < 3; k++)
			self->way[k] += (way[k] - self->way[k]) * quick;
		self->turning += (remainderf (turn - self->turn, 2.0f * PI_F) / delta - self->turning) * quick;
		memcpy (self->last, position, sizeof self->last);
		self->turn = turn;
	}
	self->time = fmodf (self->time + delta, 3600.0f);

	/* one that turns on the spot steps about too */
	speed = sqrtf (self->way[0] * self->way[0] + self->way[2] * self->way[2]);
	speed = MAX (speed, 0.8f * fabsf (self->turning) * self->half);
	lies = (self->posture == LRG_GAIT_POSTURE_LIE || self->posture == LRG_GAIT_POSTURE_SLEEP) && speed < 0.3f * self->leg;
	go_to (&self->lie, lies && self->graze <= 0.0f ? 1.0f : 0.0f, delta, speed > 0.3f * self->leg ? 0.5f : 1.8f);
	go_to (&self->sleep, lies && self->posture == LRG_GAIT_POSTURE_SLEEP && self->lie > 0.8f ? 1.0f : 0.0f, delta, 1.6f);
	go_to (&self->graze, self->posture == LRG_GAIT_POSTURE_GRAZE && speed < 0.8f * self->leg ? 1.0f : 0.0f, delta, 1.1f);
	go_to (&self->watch, self->posture == LRG_GAIT_POSTURE_WATCH ? 1.0f : 0.0f, delta, 0.35f);
	go_to (&self->dead, self->posture == LRG_GAIT_POSTURE_DEAD ? 1.0f : 0.0f, delta, 0.9f);

	if (self->lie > 0.5f || self->dead > 0.0f)
	{
		/* nobody stands on them; they are where they belong when it gets up */
		self->kind = LRG_GAIT_KIND_STAND;
		self->stride = 0.0f;
		if (self->feet[0].at[0] != self->feet[0].to[0] || speed > 0.0f)
			set_down (self);
	}
	else if (speed > SLOW * self->leg)
		walk (self, speed, delta);
	else
		stand (self, delta);
	carry (self, delta);
	let_down (self);
	pose_neck (self);
	pose_legs (self);
}

LrgGaitKind
lrg_gait_get_kind (LrgGait *self)
{
	g_return_val_if_fail (LRG_IS_GAIT (self), LRG_GAIT_KIND_STAND);
	return self->kind;
}

gboolean
lrg_gait_get_foot (LrgGait *self,
                   guint    foot,
                   gfloat  *out_position)
{
	g_return_val_if_fail (LRG_IS_GAIT (self), FALSE);
	g_return_val_if_fail (foot < LRG_GAIT_FEET, FALSE);

	if (out_position != NULL)
	{
		guint k;

		for (k = 0; k < 3; k++)
			out_position[k] = self->feet[foot].real[k] * self->scale;
	}
	return self->feet[foot].down && self->lie <= 0.0f && self->dead <= 0.0f;
}

gfloat
lrg_gait_get_stride (LrgGait *self)
{
	g_return_val_if_fail (LRG_IS_GAIT (self), 0.0f);
	return self->stride * self->scale;
}

gboolean
lrg_gait_get_bone (LrgGait     *self,
                   const gchar *name,
                   gfloat      *out_position)
{
	gint  bone;
	guint k;

	g_return_val_if_fail (LRG_IS_GAIT (self), FALSE);
	g_return_val_if_fail (name != NULL && out_position != NULL, FALSE);

	bone = lrg_rig_find_bone (self->rig, name);
	if (bone < 0)
		return FALSE;
	to_world (self, &self->world[bone].position_x, out_position);
	for (k = 0; k < 3; k++)
		out_position[k] *= self->scale;
	return TRUE;
}

const LrgBonePose *
_lrg_gait_get_pose (LrgGait *self)
{
	return self->local;
}

static void
lrg_gait_finalize (GObject *object)
{
	LrgGait *self = LRG_GAIT (object);

	lrg_gait_set_ground (self, NULL, NULL, NULL);
	g_clear_object (&self->rig);
	g_free (self->local);
	g_free (self->world);
	G_OBJECT_CLASS (lrg_gait_parent_class)->finalize (object);
}

static void
lrg_gait_class_init (LrgGaitClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_gait_finalize;
}

static void
lrg_gait_init (LrgGait *self)
{
	self->duty = 0.7f;
	self->scale = 1.0f;
}
