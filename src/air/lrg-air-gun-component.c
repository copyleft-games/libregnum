/* lrg-air-gun-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-gun-component.h"
#include "lrg-air-sound-bus.h"
#include "lrg-air-flow-component-private.h"
#include "lrg-air-pane-component.h"
#include "lrg-air-surface-component.h"
#include "lrg-contact-sounds-private.h"
#include "lrg-air-synth-private.h"
#include "../lrg-log.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../graphics/lrg-material.h"
#include "../world3d/components/lrg-light-component.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../core/lrg-detmath-private.h"
#include "../destruction/lrg-destruction-material.h"
#include "../destruction/lrg-destruction-world.h"
#include "../core/lrg-math3d.h"
#include "../firearm/lrg-muzzle-flash-private.h"
#include "lrg-air-gun-burst-private.h"
#include "../flame/lrg-flame-level-private.h"
#include "../flame/lrg-wisp-component.h"
#include "lrg-air-gun-component-private.h"
#include "lrg-air-sound-bus-private.h"
#include "lrg-air-net-private.h"
#include "lrg-air-save-private.h"
#include "../ground/lrg-ground-component.h"
#include "../substance/lrg-gelatin-component.h"
#include "../substance/lrg-failure-component.h"
#include "../substance/lrg-failure-pieces-private.h"
#include "../substance/lrg-failure-voxels-private.h"
#include "../substance/lrg-failure-settings-private.h"
#include "../substance/lrg-wound-world-private.h"
#include "../substance/lrg-substance-bridge.h"
#include "../substance/lrg-flight-private.h"
#include "../substance/lrg-glance-private.h"
#include "../substance/lrg-substance-parts.h"
#include "../liquid/lrg-liquid-component-private.h"

#define FLASH_TIME  (0.030)     /* s a flash is seen: two frames at 60 Hz */
#define FLAME_TIME  (0.004)     /* s that a flame of a firearm3d burns */
#define MAX_BOUNCES (2)
#define MAX_HITS    (8)         /* of one bullet, through things and off them */
#define SLOWEST     (30.0)      /* m/s: a bullet that slow has fallen */

typedef struct
{
	LrgEntity3D *entity;
	guint        body;         /* its body, once the contact sounds know it */
	gboolean     known;
	gboolean     rested;       /* has been on something */
	gfloat       link[2];      /* m, width and length of a link; 0 for a case */
} Casing;

struct _LrgAirGunComponent
{
	LrgComponent    parent_instance;
	gchar          *preset;
	gchar          *file;
	LrgShotProfile *profile;
	gboolean        stale;           /* preset or file changed since */
	gboolean        ready;           /* what takes long about it is done */
	gdouble         range;
	gdouble         damage;
	gdouble         spread;
	guint           max_casings;
	gboolean        flash;
	gboolean        penetrates;
	gboolean        materials;

	guint           rounds;
	gboolean        trigger;
	guint           left;            /* shots still to fire, 0 for no end */
	gdouble         interval;
	gdouble         next;            /* level time of the next shot, < 0: at once */
	guint           count;
	guint64         rng;
	guint           first_shot;      /* two guns do not sound the same */
	GQueue          casings;         /* Casing, oldest first */
	LrgEntity3D       *flash_entity;
	LrgLightComponent *flash_light;     /* of flash_entity */
	gdouble         flash_until;
	LrgBallistics  *rules;           /* of @rules_in, as they were at @rules_of; or NULL */
	guint           rules_of;
	LrgWorld3D     *rules_in;        /* weak */
	gboolean        driven;          /* by a firearm3d: that has the trigger and the cases */
	const AirGunRound *round;        /* while it fires one of that */
	GArray         *flying;          /* Flying, or NULL */
	GPtrArray      *bursts;          /* AirGunBurst, or NULL */
};

G_DEFINE_FINAL_TYPE (LrgAirGunComponent, lrg_air_gun_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_PROFILE,
	PROP_FILE,
	PROP_RANGE,
	PROP_DAMAGE,
	PROP_SPREAD,
	PROP_MAX_CASINGS,
	PROP_FLASH,
	PROP_PENETRATES,
	PROP_MATERIALS,
	PROP_FIRING,
	PROP_ROUNDS,
	N_PROPS
};

enum
{
	SIGNAL_SHOT,
	SIGNAL_HIT,
	SIGNAL_SMOKE,
	SIGNAL_FLIES,
	SIGNAL_GLANCES,
	SIGNAL_GOES_OFF,
	SIGNAL_SPLASHES,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

static gboolean
make_unit (gfloat *v)
{
	gfloat length = sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	guint  k;

	if (!(length >= 1e-9f) || !isfinite (length))
		return FALSE;
	for (k = 0; k < 3; k++)
		v[k] /= length;
	return TRUE;
}

static void
free_casing (Casing *casing)
{
	g_object_unref (casing->entity);
	g_free (casing);
}

/* ==========================================================================
 * One shot
 * ========================================================================== */

static void
emit_samples (LrgAirSoundBus  *bus,
              LrgAirPulseKind  kind,
              gfloat          *samples,
              guint            n,
              const gfloat    *at,
              gdouble          time)
{
	g_autoptr(LrgAirPulse) sound = NULL;

	if (samples == NULL)
		return;
	sound = lrg_air_pulse_new (kind, samples, n, at, time - (gdouble) LRG_AIR_PULSE_LEAD / LRG_AIR_PULSE_RATE);
	lrg_air_sound_bus_emit (bus, sound);
	g_free (samples);
}

/* The moving body of whoever holds the gun, or of the gun: bullets leave it,
 * they do not hit it.  A house it stands in is hit.  G_MAXUINT for none. */
static guint
own_body (LrgWorld3D  *world,
          LrgEntity3D *entity)
{
	LrgEntity3D *up;

	for (up = entity; up != NULL; up = lrg_entity3d_get_parent (up))
	{
		LrgComponent       *body = lrg_entity3d_get_component (up, LRG_TYPE_RIGID_BODY_COMPONENT);
		LrgDynamicsBodyKind kind;
		guint               id;

		if (body == NULL)
			continue;
		id = lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body));
		if (id != G_MAXUINT && lrg_dynamics_world_get_body_kind (lrg_world3d_ensure_physics (world), id, &kind, NULL) &&
		    kind != LRG_DYNAMICS_BODY_STATIC)
			return id;
	}
	return G_MAXUINT;
}

/* what the properties ask for: the file, or the preset without one */
static void
load_profile (LrgAirGunComponent *self)
{
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgShotProfile) profile = NULL;

	if (!self->stale)
		return;
	self->stale = FALSE;
	if (self->file != NULL && *self->file != '\0')
	{
		profile = lrg_shot_profile_new_from_file (self->file, &error);
		if (profile == NULL)
			g_warning ("LrgAirGunComponent: %s: %s", self->file, error != NULL ? error->message : "no shot profile");
	}
	if (profile == NULL)
		profile = lrg_shot_profile_new_preset (self->preset);
	g_set_object (&self->profile, profile);
	self->rounds = (guint) lrg_shot_profile_get (self->profile, "magazine");
	self->ready = FALSE;
}

/* Whether the gun is still where it was: whoever hears of a shot may take it,
 * or all, away. */
static gboolean
still_there (LrgAirGunComponent *self,
             LrgWorld3D         *world,
             LrgEntity3D        *entity)
{
	return lrg_component_get_entity (LRG_COMPONENT (self)) == entity && lrg_entity3d_get_world (entity) == world;
}

/* How thick what was hit is along the flight; 0 when a bullet as @blow does
 * not get through it. */
static gdouble
thickness_of (LrgDynamicsWorld *physics,
              const LrgImpact  *blow,
              const LrgRayHit  *hit,
              const gfloat     *d)
{
	const gdouble     deepest = MIN (lrg_impact_get_depth (blow), 10.0) + 1e-3;
	g_autoptr(GArray) hits = NULL;
	gfloat            from[3];
	gfloat            back[3];
	guint             k;

	/* the last place it could get to, and from there back */
	for (k = 0; k < 3; k++)
	{
		from[k] = hit->point[k] + d[k] * (gfloat) deepest;
		back[k] = -d[k];
	}
	hits = lrg_dynamics_world_raycast_all (physics, from, back, (gfloat) deepest, G_MAXUINT32, G_MAXUINT);
	for (k = 0; hits != NULL && k < hits->len; k++)
	{
		const LrgRayHit *other = &g_array_index (hits, LrgRayHit, k);

		/* at once: that place is still inside */
		if (other->body == hit->body)
			return other->fraction > 1e-5f ? MAX (deepest - other->fraction, 1e-4) : 0.0;
	}
	/* a sheet without a back */
	return hits != NULL ? 1e-3 : 0.0;
}

/* The panel @body is part of, when anything of what happens to it is switched on. */
static LrgFailureComponent *
panel_of (LrgAirGunComponent *self,
          LrgWorld3D         *world,
          guint               body)
{
	LrgEntity3D  *entity = self->materials ? lrg_world3d_find_body_entity (world, body) : NULL;
	LrgComponent *panel = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_FAILURE_COMPONENT) : NULL;

	return panel != NULL && lrg_component_get_enabled (panel)
	       && _lrg_failure_settings_any (_lrg_failure_component_get_rules (LRG_FAILURE_COMPONENT (panel))) ? LRG_FAILURE_COMPONENT (panel) : NULL;
}

typedef enum
{
	MEET_STAYS,          /* the bullet ends there */
	MEET_GOES_ON,        /* with what is left of it */
	MEET_AS_EVER         /* the panel has what it is to have; the bullet knows nothing of it */
} Meet;

/* A bullet meets a panel.  Takes and gives what is left of it. */
static Meet
meet_panel (LrgFailureComponent *panel,
            LrgDynamicsWorld    *physics,
            guint                body,
            LrgLoad             *load,
            gfloat              *from,
            gfloat              *d,
            const LrgRayHit     *hit)
{
	/* whoever hears of the hit may take the thing away */
	g_autoptr(LrgFailureComponent) keep = g_object_ref (panel);
	LrgFailureSettings *rules = _lrg_failure_component_get_rules (panel);
	const gboolean      fares = lrg_failure_settings_is_on (rules, LRG_FAILURE_PART_OUTCOMES);
	const gboolean      goes_on = lrg_failure_settings_is_on (rules, LRG_FAILURE_PART_THROUGH);
	LrgFailureMark      mark;
	gdouble             thick;
	gdouble             into;
	guint               k;

	(void) lrg_failure_component_strike (panel, load, hit->point, d, &mark);
	if (lrg_failure_component_get_sheet (panel) == NULL)
		return MEET_STAYS;
	if (!fares && !(goes_on && mark.through))
		return MEET_AS_EVER;
	lrg_failure_sheet_get_size (lrg_failure_component_get_sheet (panel), NULL, NULL, &thick);
	into = -(d[0] * hit->normal[0] + d[1] * hit->normal[1] + d[2] * hit->normal[2]);
	if (mark.push > 0.0)
	{
		gfloat push[3];

		for (k = 0; k < 3; k++)
			push[k] = d[k] * (gfloat) mark.push;
		(void) lrg_dynamics_world_apply_impulse (physics, body, push, hit->point, NULL);
	}
	if (mark.stuck || !(mark.speed_out > SLOWEST) || !(mark.mass_out > 0.0) || (mark.through && !goes_on))
		return MEET_STAYS;
	lrg_load_follow (load, &mark);
	if (mark.through)
	{
		/* a shape of its own knows where it came out */
		const gdouble way = _lrg_failure_sheet_get_way_out (lrg_failure_component_get_sheet (panel));
		const gfloat  far = (gfloat) ((way > 0.0 ? way : thick / MAX (into, 0.02)) + 1e-3);

		for (k = 0; k < 3; k++)
			from[k] = hit->point[k] + d[k] * far;
		return MEET_GOES_ON;
	}
	{
		/* back from the face, turned towards its normal */
		gfloat side[3];

		for (k = 0; k < 3; k++)
			side[k] = hit->normal[k] + (gfloat) into * d[k];
		if (!make_unit (side))
			memcpy (side, hit->normal, sizeof side);
		for (k = 0; k < 3; k++)
			d[k] = (gfloat) lrg_det_cos (mark.turn) * d[k] + (gfloat) lrg_det_sin (mark.turn) * side[k];
		if (!make_unit (d) || d[0] * hit->normal[0] + d[1] * hit->normal[1] + d[2] * hit->normal[2] <= 0.0f)
			memcpy (d, hit->normal, sizeof side);
		for (k = 0; k < 3; k++)
			from[k] = hit->point[k] + hit->normal[k] * 2e-3f;
	}
	return MEET_GOES_ON;
}

/* A block of gelatine in the way: @load is what comes out of it, at @from.  FALSE: there is
 * none here. */
static gboolean
meet_gelatin (LrgWorld3D       *world,
              LrgDynamicsWorld *physics,
              LrgLoad          *load,
              gfloat           *from,
              const gfloat     *d,
              const LrgRayHit  *hit,
              gdouble          *yaw,
              gdouble          *deep,
              Meet             *meet)
{
	LrgEntity3D    *thing = lrg_world3d_find_body_entity (world, hit->body);
	LrgComponent   *block = thing != NULL ? lrg_entity3d_get_component (thing, LRG_TYPE_GELATIN_COMPONENT) : NULL;
	const gdouble   before = load->mass * load->speed;
	LrgGelatinTrack track;
	gfloat          push[3];
	gint            index;
	guint           k;

	if (block == NULL || !lrg_component_get_enabled (block))
		return FALSE;
	g_object_ref (block);
	index = lrg_gelatin_component_strike (LRG_GELATIN_COMPONENT (block), hit->point, d, load, yaw);
	*meet = MEET_STAYS;
	*deep = 0.0;
	if (index >= 0 && lrg_gelatin_get_track (lrg_gelatin_component_get_gelatin (LRG_GELATIN_COMPONENT (block)), (guint) index, &track))
	{
		*deep = track.depth;
		if (track.through && load->speed > SLOWEST)
			*meet = MEET_GOES_ON;
	}
	else if (index < 0)
		*meet = MEET_GOES_ON;       /* past a corner of it */
	g_object_unref (block);
	for (k = 0; k < 3; k++)
	{
		push[k] = d[k] * (gfloat) MAX (before - load->mass * load->speed, 0.0);
		from[k] = hit->point[k] + d[k] * (gfloat) (*deep + 2e-3);
	}
	if (lrg_world3d_find_body_entity (world, hit->body) != NULL)
		(void) lrg_dynamics_world_apply_impulse (physics, hit->body, push, hit->point, NULL);
	return TRUE;
}

/* The first thing in the way.  Somebody whose wounds are on is not that: bullets go by
 * the body, not by the capsule physics have for it. */
static gboolean
cast (LrgWorld3D       *world,
      LrgDynamicsWorld *physics,
      const gfloat     *from,
      const gfloat     *d,
      gdouble           left,
      guint             ignore,
      LrgRayHit        *hit)
{
	g_autoptr(GArray) all = NULL;
	guint             i;

	if (_lrg_wound_world_peek (world) == NULL)
		return lrg_dynamics_world_raycast (physics, from, d, (gfloat) left, G_MAXUINT32, ignore, hit);
	all = lrg_dynamics_world_raycast_all (physics, from, d, (gfloat) left, G_MAXUINT32, ignore);
	for (i = 0; i < all->len; i++)
	{
		*hit = g_array_index (all, LrgRayHit, i);
		if (!_lrg_wound_is_somebody (lrg_world3d_find_body_entity (world, hit->body)))
			return TRUE;
	}
	return FALSE;
}

/* The same with a world of blocks that says what they are made of; FALSE when there is
 * none, or nothing is switched on. */
static gboolean
meet_blocks (LrgAirGunComponent *self,
             LrgWorld3D         *world,
             LrgLoad            *load,
             gfloat             *from,
             const gfloat       *d,
             const LrgRayHit    *hit,
             Meet               *meet)
{
	LrgFailureVoxels             *blocks = self->materials ? _lrg_failure_voxels_at (world, hit->point, d) : NULL;
	g_autoptr(LrgFailureSettings) rules = NULL;
	const gdouble                 at[3] = { hit->point[0], hit->point[1], hit->point[2] };
	const gdouble                 way[3] = { d[0], d[1], d[2] };
	gdouble                       out[3];
	LrgFailureMark                mark;
	guint                         k;

	if (blocks == NULL)
		return FALSE;
	rules = _lrg_failure_settings_find_world (world);
	if (!_lrg_failure_settings_any (rules))
		return FALSE;
	g_object_ref (blocks);
	(void) lrg_failure_voxels_strike (blocks, load, rules, at, way, &mark, out);
	g_object_unref (blocks);
	*meet = MEET_STAYS;
	if (!mark.through || !(mark.speed_out > SLOWEST) || !lrg_failure_settings_is_on (rules, LRG_FAILURE_PART_THROUGH))
		return TRUE;
	lrg_load_follow (load, &mark);
	for (k = 0; k < 3; k++)
		from[k] = (gfloat) out[k] + d[k] * 2e-3f;
	*meet = MEET_GOES_ON;
	return TRUE;
}

/* ==========================================================================
 * One shot with the part "ballistics"
 * ========================================================================== */

#define HARD     (1e8)         /* Pa: from soft metals and stone on */
#define GOES_OFF (150.0)       /* m/s below which nothing in it is set off; a guess */

/* What burns or bursts in it does so on what is hard: not on cloth, wood or flesh.  FALSE when
 * who heard of it took the level away, or the gun. */
static gboolean
go_off (LrgAirGunComponent *self,
        LrgWorld3D         *world,
        LrgEntity3D        *entity,
        LrgLoad            *load,
        LrgSubstance       *made,
        const LrgImpact    *blow,
        const gfloat       *at,
        const gfloat       *normal,
        gdouble             time)
{
	/* what nobody said a material of goes by its sound */
	const gboolean hard = made != NULL ? lrg_substance_ask (made, "hardness", NAN, NAN, NAN) > HARD
	                                   : blow->surface == LRG_IMPACT_MATERIAL_METAL || blow->surface == LRG_IMPACT_MATERIAL_CONCRETE;
	gdouble        heat, blast;
	gfloat         place[3];
	guint          k;

	if ((!(load->heat > 0.0) && !(load->blast > 0.0)) || !hard || load->speed < GOES_OFF)
		return TRUE;
	heat = load->heat;
	blast = load->blast;
	load->heat = load->blast = 0.0;
	for (k = 0; k < 3; k++)
		place[k] = at[k] + 0.01f * normal[k];
	if (self->bursts == NULL)
		self->bursts = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_air_gun_burst_free);
	g_ptr_array_add (self->bursts, _lrg_air_gun_burst_new (world, place, normal, heat, blast, (guint32) (load->seed ^ self->count * 2654435761u), time));
	g_signal_emit (self, signals[SIGNAL_GOES_OFF], 0, at, heat, blast, time);
	return still_there (self, world, entity);
}

/* Something on its way: the bullet, or a piece of it. */
typedef struct
{
	LrgFlight flight;
	gfloat    from[3];
	gdouble   time;            /* when it is there */
	gdouble   left;            /* m it may still fly */
	gdouble   reach;           /* m in the air until 1/e of its speed, nose first */
	guint     bounces;
	gboolean  whole;           /* not a fragment */
	gboolean  heard;
	gboolean  ended;           /* it lies somewhere, or is in something */
	gboolean  made;            /* of parts, by its file: water and ground feel it too */
} Shot;

/* One that takes its time. */
typedef struct
{
	Shot              shot;
	LrgTrajectoryBody body;
	LrgTrajectory     now;
	gfloat            was[3];
	gdouble           left;    /* m */
	guint             shooter; /* a body that it does not meet at first */
	gboolean          glows;
} Flying;

#define MOST_FLYING (512u)     /* of one gun, with their fragments */
#define MOST_LEGS (64u)        /* of all that one bullet becomes */
#define WATER_DRAG (0.35)      /* of a bullet in water, by the area it shows (a pistol bullet's nose) */

static void
to_float (const gdouble *v,
          gfloat        *out)
{
	guint k;

	for (k = 0; k < 3; k++)
		out[k] = (gfloat) v[k];
}

/* What the thing it hit is made of.  (transfer full) (nullable) */
static LrgSubstance *
find_made (LrgAirGunComponent *self,
           LrgWorld3D         *world,
           guint               body,
           const gfloat       *point,
           const gfloat       *d)
{
	LrgFailureComponent *panel = panel_of (self, world, body);
	LrgFailureVoxels    *blocks = _lrg_failure_voxels_at (world, point, d);
	LrgSubstance        *of = panel != NULL ? _lrg_failure_component_get_substance (panel) : NULL;

	if (of != NULL)
		return g_object_ref (of);
	return blocks != NULL ? _lrg_failure_voxels_find_made (blocks, point, d) : _lrg_glance_find_made (world, body);
}

/* m along @d until it is in a liquid, at most @length; its density.  G_MAXDOUBLE for none. */
static gdouble
find_water (LrgDynamicsWorld *physics,
            const gfloat     *from,
            const gfloat     *d,
            gdouble           length,
            gfloat           *density)
{
	LrgBuoyancy *buoyancy = _lrg_liquid_floating_peek (physics);
	gdouble      t = 0.0;
	gdouble      dry = 0.0;
	guint        i;

	/* from above alone */
	if (buoyancy == NULL || !(d[1] < -1e-6f))
		return G_MAXDOUBLE;
	for (i = 0; i < 2000 && t <= length; i++)
	{
		const gfloat    p[3] = { from[0] + (gfloat) t * d[0], from[1] + (gfloat) t * d[1], from[2] + (gfloat) t * d[2] };
		LrgLiquidSample sample;
		gdouble         step = 0.5;

		if (_lrg_buoyancy_sample (buoyancy, p, &sample))
		{
			if (p[1] <= sample.surface && p[1] >= sample.floor)
			{
				gdouble wet = t;
				guint   k;

				/* it began in it */
				if (i == 0)
					return G_MAXDOUBLE;
				for (k = 0; k < 24; k++)
				{
					const gdouble middle = 0.5 * (dry + wet);
					const gfloat  q[3] = { from[0] + (gfloat) middle * d[0], from[1] + (gfloat) middle * d[1], from[2] + (gfloat) middle * d[2] };

					if (_lrg_buoyancy_sample (buoyancy, q, &sample) && q[1] <= sample.surface)
						wet = middle;
					else
						dry = middle;
				}
				*density = sample.density;
				return wet;
			}
			/* waves rise no faster than it falls towards them, or nearly (a step of half of it) */
			step = CLAMP (0.5 * (p[1] - sample.surface) / -d[1], 0.02, 5.0);
		}
		dry = t;
		t = t < length ? MIN (t + step, length) : length + 1.0;
	}
	return G_MAXDOUBLE;
}

/* The whine of what turns over by now, as fast as it does. */
static void
whine (LrgAirSoundBus      *bus,
       const LrgImpact     *blow,
       const LrgFlight     *flight,
       const LrgBallistics *rules,
       const gfloat        *at,
       gdouble              time)
{
	const gdouble turning = lrg_flight_get_turning (flight);
	gfloat       *samples;
	guint         n;

	if (!_lrg_air_sound_bus_is_heard (bus) || !(turning > lrg_ballistics_get_constant (rules, "whines-from")) || !lrg_flight_is_tumbling (flight, LRG_FLIGHT_AIR, rules))
		return;
	samples = lrg_impact_make_whine (blow, flight->load.speed, turning, &n);
	emit_samples (bus, LRG_AIR_PULSE_RICOCHET, samples, n, at, time);
}

/* what is left of it after it was @after */
static void
take_parts (LrgFlight     *flight,
            const LrgLoad *after)
{
	flight->load.nose = after->nose;
	flight->load.strength = after->strength;
	flight->load.hollow = after->hollow;
	flight->load.core_mass = after->core_mass;
	flight->load.core_diameter = after->core_diameter;
	flight->load.core_length = after->core_length;
	flight->load.heat = after->heat;
	flight->load.blast = after->blast;
}

/* It has gone through something from @point to where it is now. */
static void
leave (Shot                *shot,
       const LrgLoad       *after,
       const gfloat        *point,
       const gfloat        *normal,
       gdouble              speed_in,
       LrgSubstance        *made,
       gdouble              density,
       const LrgBallistics *rules)
{
	LrgFlightMeeting meeting;
	gdouble          square = 0.0;
	guint            k;

	memset (&meeting, 0, sizeof meeting);
	for (k = 0; k < 3; k++)
	{
		square += (shot->from[k] - point[k]) * (shot->from[k] - point[k]);
		meeting.normal[k] = normal[k];
	}
	meeting.ask = made != NULL ? (LrgSubstanceAskFunc) lrg_substance_ask : NULL;
	meeting.substance = made;
	meeting.density = density;
	meeting.path = sqrt (square);
	meeting.speed_in = speed_in;
	meeting.speed_out = after->speed;
	_lrg_flight_set_shape (&shot->flight, after->mass, after->diameter, after->length);
	take_parts (&shot->flight, after);
	lrg_flight_disturb (&shot->flight, &meeting, rules);
}

/* The fragments of @glance fly from @point. */
static void
let_go (GArray       *shots,
        const Shot   *from,
        const GArray *fragments,
        const gfloat *point,
        const gfloat *normal)
{
	guint i;
	guint k;

	for (i = 0; i < fragments->len; i++)
	{
		const LrgFlight *flight = &g_array_index (fragments, LrgFlight, i);
		Shot             one = *from;
		gfloat           above = 0.0f;

		one.flight = *flight;
		one.whole = one.heard = FALSE;
		one.bounces = G_MAXUINT / 2u;
		/* what is small is slowed sooner, by its mass over its face; and its face has no nose */
		one.reach = from->reach * (flight->load.mass / (flight->load.diameter * flight->load.diameter))
		            / MAX (from->flight.load.mass / (from->flight.load.diameter * from->flight.load.diameter), 1e-9) / 3.0;
		for (k = 0; k < 3; k++)
			above += (gfloat) flight->way[k] * normal[k];
		if (!(above > 0.0f))
			continue;
		for (k = 0; k < 3; k++)
			one.from[k] = point[k] + 2e-3f * normal[k];
		g_array_append_val (shots, one);
	}
}

static void
add_burst (LrgAirGunComponent *self,
           AirGunBurst        *burst)
{
	if (self->bursts == NULL)
		self->bursts = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_air_gun_burst_free);
	g_ptr_array_add (self->bursts, burst);
}

/* Through water from @from along @d for at most @length m: slower, turned, perhaps in pieces,
 * with bubbles behind it.  It is then where it left the water, or stopped. */
static void
swim (LrgAirGunComponent  *self,
      LrgWorld3D          *world,
      Shot                *shot,
      const gfloat        *d,
      gdouble              length,
      gdouble              density,
      gfloat               surface,
      const LrgBallistics *rules)
{
	LrgLoad       load;
	const gdouble before = shot->flight.load.speed;
	gdouble       yaw, went;
	gfloat        from[3];
	guint         k;

	lrg_flight_make_load (&shot->flight, &load);
	yaw = MAX (load.yaw, 0.02);
	went = lrg_load_go_through_liquid (&load, NULL, density, length, &yaw);
	memcpy (from, shot->from, sizeof from);
	for (k = 0; k < 3; k++)
		shot->from[k] += d[k] * (gfloat) went;
	if (went > 1e-4)
	{
		/* what it loses pushes the water aside, against the weight of the air */
		const gdouble lost = 0.5 * MAX (shot->flight.load.mass * before * before - load.mass * load.speed * load.speed, 0.0) / went;
		const gfloat  wide = (gfloat) CLAMP (sqrt (lost / (G_PI * 101325.0)), (gdouble) load.diameter, 0.5);
		const guint32 luck = (guint32) lrg_dsp_rng_next (&self->rng);
		guint         i;

		for (i = self->bursts != NULL ? self->bursts->len : 0u; i > 0; i--)
			if (_lrg_air_gun_wake_add (g_ptr_array_index (self->bursts, i - 1u), from, shot->from, wide, luck, shot->time))
				break;
		if (i == 0)
			add_burst (self, _lrg_air_gun_wake_new (world, from, shot->from, wide, surface, luck, shot->time));
	}
	take_parts (&shot->flight, &load);
	_lrg_flight_set_shape (&shot->flight, load.mass, load.diameter, load.length);
	shot->flight.load.speed = load.speed > 30.0 ? load.speed : 0.0;
	_lrg_flight_leave_tissue (&shot->flight, yaw, MAX (went, 0.001), density, rules);
	shot->time += 2.0 * went / MAX (before + load.speed, 1.0);
	shot->left -= went;
}

/* The height of the water over @at when it is under it, and its density. */
static gboolean
is_under_water (LrgDynamicsWorld *physics,
                const gfloat     *at,
                gfloat           *surface,
                gdouble          *density)
{
	LrgBuoyancy    *buoyancy = _lrg_liquid_floating_peek (physics);
	LrgLiquidSample sample;

	if (buoyancy == NULL || !_lrg_buoyancy_sample (buoyancy, at, &sample) || at[1] > sample.surface || at[1] < sample.floor)
		return FALSE;
	*surface = sample.surface;
	*density = (gdouble) sample.density;
	return TRUE;
}

/* The ground that gives at @at, or NULL: its bodies belong to no entity. */
static LrgGroundComponent *
find_ground (LrgWorld3D   *world,
             const gfloat *at)
{
	g_autoptr(GPtrArray) all = lrg_world3d_find_with_component (world, LRG_TYPE_GROUND_COMPONENT);
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		LrgGroundComponent *one = LRG_GROUND_COMPONENT (lrg_entity3d_get_component (g_ptr_array_index (all, i), LRG_TYPE_GROUND_COMPONENT));
		LrgGround          *ground = lrg_ground_component_get_ground (one);
		gdouble             low[2], high[2];

		if (ground == NULL || !lrg_component_get_enabled (LRG_COMPONENT (one)) || !lrg_ground_component_get_area (one, &low[0], &low[1], &high[0], &high[1]))
			continue;
		if ((gdouble) at[0] < low[0] || (gdouble) at[0] > high[0] || (gdouble) at[2] < low[1] || (gdouble) at[2] > high[1])
			continue;
		if (fabs (lrg_ground_get_height (ground, (gdouble) at[0], (gdouble) at[2]) - (gdouble) at[1]) < 0.15)
			return one;
	}
	return NULL;
}

/* A bullet leaves a thread in the smoke of the level, where the system `flames` is on. */
static void
draw_thread (LrgAirGunComponent *self,
             LrgWorld3D         *world,
             const gfloat       *from,
             const gfloat       *d,
             gdouble             length,
             gdouble             diameter)
{
	const gboolean       on = _lrg_flames_are_on (G_OBJECT (world));
	LrgAirFlowComponent *air = on ? lrg_air_flow_component_find (world) : NULL;
	FlameLevel          *flames = on ? _lrg_flame_level_of (world, FALSE) : NULL;
	LrgAirSmoke         *smoke = air != NULL ? lrg_air_flow_component_get_smoke (air) : NULL;
	gfloat               to[3];
	guint                k;

	(void) self;
	if ((smoke == NULL && flames == NULL) || !(length > 0.0))
		return;
	for (k = 0; k < 3; k++)
		to[k] = from[k] + d[k] * (gfloat) length;
	if (smoke != NULL)
		lrg_air_smoke_wake (smoke, from, to, 0.5f * (gfloat) MAX (diameter, 1e-3));
	if (flames != NULL)
		_lrg_flame_level_thread (flames, from, to, 0.5f * (gfloat) MAX (diameter, 1e-3));
}

/* From where it is to where it stops.  @first: m to the first thing; whether the level, and
 * the gun in it, are still there. */
static gboolean
let_fly (LrgAirGunComponent  *self,
         LrgWorld3D          *world,
         LrgEntity3D         *entity,
         LrgAirSoundBus      *bus,
         const LrgBallistics *rules,
         GArray              *shots,
         guint                index,
         guint                shooter,
         guint               *legs,
         gdouble             *first)
{
	LrgDynamicsWorld *physics = lrg_world3d_ensure_physics (world);
	const guint       most = (guint) lrg_ballistics_get_constant (rules, "bounces");
	const gboolean    guest = _lrg_air_net_is_guest (world);
	Shot              shot = g_array_index (shots, Shot, index);
	gboolean          flown = FALSE;             /* as far as it was to, with nothing in the way */
	guint             hits = 0;
	guint             behind_it = G_MAXUINT;     /* it has just come through this body */

	/* whoever leaves early has stopped it; the end of this function says otherwise */
	g_array_index (shots, Shot, index).ended = TRUE;
	while (shot.flight.load.speed > SLOWEST && (*legs)++ < MOST_LEGS)
	{
		g_autoptr(LrgSubstance) made = NULL;
		g_autoptr(GArray)       fragments = NULL;
		/* who hears of the hit may take away what was hit */
		g_autoptr(LrgFailureComponent) panel = NULL;
		g_autoptr(LrgComponent) pane = NULL;
		LrgGlanceCase           about;
		LrgGlance               glance;
		LrgRayHit               hit;
		LrgImpact               blow;
		LrgLoad                 load;
		LrgLoad                 before;
		gfloat                  d[3];
		gdouble                 normal[3];
		gdouble                 along = 0.0;
		gdouble                 radius = 0.0;
		gdouble                 gone = 0.0;
		gdouble                 wet;
		gdouble                 into;
		gdouble                 thick = 0.0;
		gfloat                  density = 0.0f;
		gboolean                met;
		guint                   n;
		guint                   k;

		to_float (shot.flight.way, d);
		if (!make_unit (d))
			break;
		/* until it is too slow, were it to fly nose first */
		shot.left = MIN (shot.left, shot.reach * lrg_det_log (shot.flight.load.speed / SLOWEST));
		if (!(shot.left > 1e-3))
		{
			flown = TRUE;
			break;
		}
		met = cast (world, physics, shot.from, d, shot.left, shot.whole && hits == 0 ? shooter : G_MAXUINT, &hit);
		hits++;
		/* the physics has bodies of 2 mm and more; what is thinner has one that is thicker
		 * than it, and the bullet begins in it */
		if (met && hit.body == behind_it && hit.fraction < 5e-3f)
		{
			for (k = 0; k < 3; k++)
				shot.from[k] += d[k] * (hit.fraction + 1e-3f);
			continue;
		}
		behind_it = G_MAXUINT;
		if (shot.made && !guest)
		{
			gfloat  surface;
			gdouble heavy;

			/* it begins in it, or came into it a step ago */
			if (is_under_water (physics, shot.from, &surface, &heavy))
			{
				gdouble length = met ? MAX (hit.fraction - 1e-3, 0.0) : shot.left;

				if (d[1] > 1e-4f)
					length = MIN (length, (gdouble) ((surface - shot.from[1]) / d[1]) + 1e-3);
				if (length > 1e-4)
				{
					const gboolean all = !met && length >= shot.left - 1e-6;

					swim (self, world, &shot, d, length, heavy, surface, rules);
					if (!(shot.flight.load.speed > SLOWEST))
						break;
					if (all)
					{
						flown = TRUE;
						break;
					}
					continue;
				}
			}
		}
		{
			const gdouble length = met ? hit.fraction : shot.left;

			wet = find_water (physics, shot.from, d, length, &density);
			/* people first: to where they begin, through them, and on from behind them */
			if (!guest && _lrg_wound_find_near (world, shot.from, d, MIN (length, wet), &along, &radius))
			{
				const gdouble to = CLAMP (along - radius, 0.0, MIN (length, wet));
				const gdouble through = MIN (MAX (along + radius - to, 0.0), MIN (length, wet) - to) + 1e-4;

				draw_thread (self, world, shot.from, d, to + through, shot.flight.load.diameter);
				g_signal_emit (self, signals[SIGNAL_FLIES], 0, &shot.flight, shot.from, to + through, shot.time);
				if (!still_there (self, world, entity))
					return FALSE;
				shot.time += lrg_flight_advance (&shot.flight, to, shot.reach, LRG_FLIGHT_AIR, rules);
				/* across it is slowed more than nose first: it fell before it was there */
				if (!(shot.flight.load.speed > SLOWEST))
					break;
				for (k = 0; k < 3; k++)
					shot.from[k] += d[k] * (gfloat) to;
				shot.left -= to;
				if (index == 0 && *first == self->range)
					*first = MIN (*first, length);
				lrg_flight_make_load (&shot.flight, &load);
				load.yaw = MAX (load.yaw, 1e-4);
				before = load;
				if (_lrg_wound_meet (world, shot.from, d, through, shot.reach, &load) || !still_there (self, world, entity))
					return still_there (self, world, entity);
				if (load.speed != before.speed || load.mass != before.mass)
				{
					/* deep: what it lost says that, by the ram pressure of flesh on its nose */
					const gdouble deep = MIN (through, 2.0 * before.mass / (1060.0 * 0.35 * 0.25 * G_PI * before.diameter * before.diameter) * lrg_det_log (MAX (before.speed / MAX (load.speed, 1.0), 1.0 + 1e-6)));

					take_parts (&shot.flight, &load);
					_lrg_flight_set_shape (&shot.flight, load.mass, load.diameter, load.length);
					shot.flight.load.speed = load.speed;
					_lrg_flight_leave_tissue (&shot.flight, load.yaw, MAX (deep, 0.01), 1060.0, rules);
				}
				(void) lrg_flight_advance (&shot.flight, through, load.speed != before.speed ? 0.0 : shot.reach, LRG_FLIGHT_AIR, rules);
				for (k = 0; k < 3; k++)
					shot.from[k] += d[k] * (gfloat) through;
				shot.left -= through;
				continue;
			}
			draw_thread (self, world, shot.from, d, MIN (length, wet), shot.flight.load.diameter);
			g_signal_emit (self, signals[SIGNAL_FLIES], 0, &shot.flight, shot.from, MIN (length, wet), shot.time);
			if (!still_there (self, world, entity))
				return FALSE;
			if (index == 0 && *first == self->range)
				*first = MIN (length, wet);
			gone = MIN (length, wet);
			shot.time += lrg_flight_advance (&shot.flight, gone, shot.reach, LRG_FLIGHT_AIR, rules);
			shot.left -= gone;
			if (!(shot.flight.load.speed > SLOWEST))
				break;
		}
		if (wet < G_MAXDOUBLE)
		{
			/* the face of a liquid: off it, or in and slower until the ground or the end */
			const gfloat  up[3] = { 0.0f, 1.0f, 0.0f };
			gfloat        point[3];
			gdouble       under = met ? hit.fraction - wet : shot.left;
			gfloat        way[3];

			for (k = 0; k < 3; k++)
			{
				point[k] = shot.from[k] + d[k] * (gfloat) wet;
				normal[k] = up[k];
				way[k] = d[k];
			}
			lrg_flight_make_load (&shot.flight, &load);
			(void) lrg_glance_case_init (&about, &load, NULL, "water", 0.0);
			about.struck.density = density;
			about.rules = rules;
			about.gravity = 9.81;
			before = load;
			if (shot.bounces < most && lrg_flight_glance (&shot.flight, &about, normal, &glance, NULL))
			{
				shot.bounces++;
				g_signal_emit (self, signals[SIGNAL_GLANCES], 0, &glance, point, up, way, G_MAXUINT, shot.time);
				if (!still_there (self, world, entity))
					return FALSE;
				lrg_impact_init (&blow, LRG_IMPACT_BODY_BULLET, LRG_IMPACT_MATERIAL_LEAD, LRG_IMPACT_MATERIAL_SOIL);
				blow.mass = load.mass;
				blow.size = load.diameter;
				blow.length = load.length;
				blow.speed = load.speed;
				blow.seed = lrg_dsp_rng_next (&self->rng);
				if (shot.heard)
					whine (bus, &blow, &shot.flight, rules, point, shot.time);
				for (k = 0; k < 3; k++)
					shot.from[k] = point[k] + 2e-3f * up[k];
				continue;
			}
			if (shot.made && !guest)
			{
				const gfloat push[3] = { d[0] * (gfloat) (load.mass * load.speed), d[1] * (gfloat) (load.mass * load.speed), d[2] * (gfloat) (load.mass * load.speed) };

				add_burst (self, _lrg_air_gun_splash_new (world, point, lrg_load_get_energy (&load), (guint32) lrg_dsp_rng_next (&self->rng), shot.time));
				_lrg_buoyancy_push (_lrg_liquid_floating_peek (physics), point, 0.05f, push);
				g_signal_emit (self, signals[SIGNAL_SPLASHES], 0, point, lrg_load_get_energy (&load), shot.time);
				if (!still_there (self, world, entity))
					return FALSE;
				/* the rest of its way under water is that of what began in it */
				for (k = 0; k < 3; k++)
					shot.from[k] = point[k] + d[k] * 2e-3f;
				shot.left = MAX (shot.left - 2e-3, 2e-3);
				continue;
			}
			under = MIN (under, 50.0);
			for (k = 0; k < 3; k++)
				shot.from[k] = point[k] + d[k] * (gfloat) MAX (under - 1e-3, 0.0);
			load.speed *= lrg_det_exp (-0.5 * density * WATER_DRAG * lrg_flight_get_shown (&shot.flight) / load.mass * under);
			if (!met || !(load.speed > SLOWEST))
				break;
			leave (&shot, &load, point, up, before.speed, NULL, density, rules);
			shot.left = MAX (shot.left - under, 0.01);
			continue;
		}
		if (!met)
		{
			flown = TRUE;
			for (k = 0; k < 3; k++)
				shot.from[k] += d[k] * (gfloat) gone;
			break;
		}

		lrg_flight_make_load (&shot.flight, &load);
		before = load;
		for (k = 0; k < 3; k++)
			normal[k] = hit.normal[k];
		into = -(d[0] * hit.normal[0] + d[1] * hit.normal[1] + d[2] * hit.normal[2]);
		g_set_object (&panel, panel_of (self, world, hit.body));
		made = find_made (self, world, hit.body, hit.point, d);
		lrg_impact_init (&blow, LRG_IMPACT_BODY_BULLET, LRG_IMPACT_MATERIAL_LEAD, _lrg_air_body_material (world, hit.body));
		if (panel != NULL && made != NULL)
			blow.surface = lrg_substance_get_impact_material (made);
		blow.mass = load.mass;
		/* it meets the thing with what it shows of itself */
		blow.size = 2.0 * sqrt (lrg_flight_get_shown (&shot.flight) / G_PI);
		blow.length = load.length;
		blow.speed = load.speed;
		blow.seed = (self->first_shot + self->count) * 64u + hits + (lrg_dsp_rng_next (&self->rng) & 31u);
		if (shot.heard && _lrg_air_sound_bus_is_heard (bus))
		{
			gfloat *samples = lrg_impact_synthesize (&blow, &n);

			emit_samples (bus, LRG_AIR_PULSE_HIT, samples, n, hit.point, shot.time);
		}
		g_signal_emit (self, signals[SIGNAL_HIT], 0, &blow, hit.point, hit.normal, hit.body, shot.time);
		if (!still_there (self, world, entity) || panel_of (self, world, hit.body) != panel)
			return still_there (self, world, entity);
		if (!guest && (load.heat > 0.0 || load.blast > 0.0))
		{
			if (!go_off (self, world, entity, &load, made, &blow, hit.point, hit.normal, shot.time) || panel_of (self, world, hit.body) != panel)
				return still_there (self, world, entity);
			before.heat = load.heat;
			before.blast = load.blast;
			shot.flight.load.heat = load.heat;
			shot.flight.load.blast = load.blast;
		}
		{
			/* only now: the handlers may have taken it away */
			LrgEntity3D  *thing = lrg_world3d_find_body_entity (world, hit.body);
			LrgComponent *there = thing != NULL ? lrg_entity3d_get_component (thing, LRG_TYPE_AIR_PANE_COMPONENT) : NULL;

			if (there != NULL && lrg_component_get_enabled (there))
				pane = g_object_ref (there);
		}

		if (!guest)
		{
			Meet    meet = MEET_AS_EVER;
			gdouble yaw = MAX (load.yaw, 0.02);
			gdouble deep = 0.0;

			load.seed = blow.seed;
			if (meet_gelatin (world, physics, &load, shot.from, d, &hit, &yaw, &deep, &meet))
			{
				if (meet == MEET_STAYS || !still_there (self, world, entity))
				{
					shot.flight.load.speed = 0.0;
					if (!still_there (self, world, entity))
						return FALSE;
					break;
				}
				take_parts (&shot.flight, &load);
				_lrg_flight_set_shape (&shot.flight, load.mass, load.diameter, load.length);
				shot.flight.load.speed = load.speed;
				_lrg_flight_leave_tissue (&shot.flight, yaw, MAX (deep, 0.01), 1030.0, rules);
				shot.time += 2.0 * deep / MAX (before.speed + load.speed, 1.0);
				shot.left -= deep;
				behind_it = hit.body;
				continue;
			}
		}

		if (shot.made && !guest)
		{
			LrgGroundComponent *ground = into > 0.17 ? find_ground (world, hit.point) : NULL;

			/* a crater and a cone of spray: a third of its energy lifts earth (a guess), and it goes in
			 * for some calibres before that */
			if (ground != NULL)
			{
				const gdouble charge = 0.33 * lrg_load_get_energy (&load) * into * into / 4.6e6;
				gdouble       place[3];

				for (k = 0; k < 3; k++)
					place[k] = (gdouble) (hit.point[k] - hit.normal[k] * 0.5f * (gfloat) load.length);
				(void) lrg_ground_component_blast (ground, place, charge, NULL);
				break;
			}
		}

		/* does it glance off? */
		(void) _lrg_glance_case_init_with (&about, &load, NULL, made, 0.0);
		about.rules = rules;
		if (made != NULL && about.ask != NULL)
		{
			LrgLoad straight = load;

			straight.speed = load.speed * CLAMP (into, 0.0, 1.0);
			straight.angle = straight.yaw = 0.0;
			/* at a slant it is not its point that meets the face */
			straight.nose = LRG_LOAD_NOSE_ROUND;
			straight.seed = blow.seed;
			if (panel != NULL)
			{
				gdouble size = 0.0;

				if (lrg_failure_component_get_sheet (panel) != NULL)
					lrg_failure_sheet_get_size (lrg_failure_component_get_sheet (panel), NULL, NULL, &size);
				about.thickness = size;
				if (_lrg_failure_component_graze (panel, &straight, hit.point, hit.normal, NULL, 0.0))
					about.limit = 1e-3;
			}
			else if (pane != NULL)
			{
				g_autoptr(LrgFailurePanel) glass = lrg_failure_panel_new (1.0, 1.0, TRUE);
				g_autoptr(GArray)          marks = NULL;
				gfloat                     size = 0.004f;

				g_object_get (pane, "thickness", &size, NULL);
				(void) lrg_failure_panel_add_layer (glass, (LrgSubstanceAskFunc) lrg_substance_ask, made, size, 0.0);
				marks = lrg_failure_panel_strike (glass, &straight);
				about.thickness = size;
				if (g_array_index (marks, LrgFailureMark, 0).through)
					about.limit = 1e-3;
			}
			else if (self->penetrates)
			{
				LrgImpact flat = blow;

				thick = thickness_of (physics, &blow, &hit, d);
				flat.speed = straight.speed;
				if (thick > 0.0 && lrg_impact_get_speed_through (&flat, thick * CLAMP (into, 0.02, 1.0)) > 0.0)
					about.limit = 1e-3;
			}
			fragments = g_array_new (FALSE, FALSE, sizeof (LrgFlight));
			/* what has broken off flies on until it hits something */
			if (shot.bounces < most && lrg_flight_glance (&shot.flight, &about, normal, &glance, fragments))
			{
				gfloat push[3];

				shot.bounces++;
				if (panel != NULL)
				{
					gdouble slide[3];
					gdouble level = 0.0;

					for (k = 0; k < 3; k++)
					{
						slide[k] = d[k] + into * hit.normal[k];
						level += slide[k] * slide[k];
					}
					for (k = 0; k < 3; k++)
						slide[k] *= level > 1e-12 ? glance.length / sqrt (level) : 0.0;
					(void) _lrg_failure_component_graze (panel, &straight, hit.point, hit.normal, slide, glance.depth);
				}
				else if (self->damage > 0.0 && lrg_world3d_has_destruction (world) && !guest)
				{
					gdouble                   origin[3];
					gdouble                   line[3];
					g_autoptr(LrgDamageEvent) event = NULL;

					for (k = 0; k < 3; k++)
					{
						origin[k] = hit.point[k] + hit.normal[k] * 0.05;
						line[k] = -hit.normal[k];
					}
					event = lrg_damage_event_new_projectile (origin, line, load.mass, load.speed, 0.03, 0.12);
					if (event != NULL)
					{
						event->energy = self->damage * glance.energy_face;
						event->seed = lrg_dsp_rng_next (&self->rng);
						(void) lrg_destruction_world_queue_damage (lrg_world3d_get_destruction (world), event, NULL);
					}
				}
				for (k = 0; k < 3; k++)
					push[k] = (gfloat) (-glance.across * hit.normal[k] + glance.along * (d[k] + into * hit.normal[k]) / MAX (sqrt (1.0 - MIN (into * into, 1.0 - 1e-9)), 1e-4));
				(void) lrg_dynamics_world_apply_impulse (physics, hit.body, push, hit.point, NULL);
				g_signal_emit (self, signals[SIGNAL_GLANCES], 0, &glance, hit.point, hit.normal, d, hit.body, shot.time);
				if (!still_there (self, world, entity))
					return FALSE;
				let_go (shots, &shot, fragments, hit.point, hit.normal);
				if (!(glance.mass_out > 0.0))
					break;
				if (shot.heard)
					whine (bus, &blow, &shot.flight, rules, hit.point, shot.time);
				for (k = 0; k < 3; k++)
					shot.from[k] = hit.point[k] + hit.normal[k] * 2e-3f;
				continue;
			}
		}

		/* no: into it, as ever, only that what comes may be turned */
		if (panel != NULL)
		{
			Meet meet = MEET_AS_EVER;

			load.seed = lrg_dsp_rng_next (&self->rng);
			if (!guest)
				meet = meet_panel (panel, physics, hit.body, &load, shot.from, d, &hit);
			else if (lrg_failure_settings_is_on (_lrg_failure_component_get_rules (panel), LRG_FAILURE_PART_OUTCOMES))
				break;
			if (!still_there (self, world, entity))
				return FALSE;
			if (meet == MEET_STAYS)
				break;
			if (meet == MEET_GOES_ON)
			{
				const gboolean came_back = d[0] * hit.normal[0] + d[1] * hit.normal[1] + d[2] * hit.normal[2] > 0.0f;

				if (came_back)
				{
					/* it fell or sprang back from it */
					_lrg_flight_set_shape (&shot.flight, load.mass, load.diameter, load.length);
					if (load.core_mass > 0.0 || shot.flight.load.core_mass > 0.0)
						take_parts (&shot.flight, &load);
					for (k = 0; k < 3; k++)
						shot.flight.way[k] = d[k];
					shot.flight.load.speed = load.speed;
				}
				else
				{
					leave (&shot, &load, hit.point, hit.normal, before.speed, made, made != NULL ? lrg_substance_ask (made, "density", NAN, NAN, NAN) : 1000.0, rules);
					behind_it = hit.body;
					if (shot.heard)
						whine (bus, &blow, &shot.flight, rules, shot.from, shot.time);
				}
				continue;
			}
		}
		{
			Meet meet = MEET_AS_EVER;

			if (panel == NULL && meet_blocks (self, world, &load, shot.from, d, &hit, &meet))
			{
				if (meet == MEET_STAYS)
					break;
				leave (&shot, &load, hit.point, hit.normal, before.speed, made, made != NULL ? lrg_substance_ask (made, "density", NAN, NAN, NAN) : 1000.0, rules);
				continue;
			}
		}
		{
			gdouble behind = 0.0;
			gfloat  push[3];

			if (self->penetrates && pane == NULL)
			{
				thick = thick > 0.0 ? thick : thickness_of (physics, &blow, &hit, d);
				behind = thick > 0.0 ? lrg_impact_get_speed_through (&blow, thick) : 0.0;
			}
			else if (pane != NULL)
				behind = 0.95 * load.speed;
			for (k = 0; k < 3; k++)
				push[k] = d[k] * (gfloat) (load.mass * (load.speed - behind));
			(void) lrg_dynamics_world_apply_impulse (physics, hit.body, push, hit.point, NULL);
			if (self->damage > 0.0 && panel == NULL && lrg_world3d_has_destruction (world) && !guest)
			{
				gdouble                   origin[3];
				gdouble                   line[3];
				g_autoptr(LrgDamageEvent) event = NULL;

				for (k = 0; k < 3; k++)
				{
					origin[k] = hit.point[k] - d[k] * 0.05;
					line[k] = d[k];
				}
				event = lrg_damage_event_new_projectile (origin, line, load.mass, load.speed, 0.03, 0.12);
				if (event != NULL)
				{
					event->energy *= self->damage * (1.0 - behind * behind / (load.speed * load.speed));
					event->seed = lrg_dsp_rng_next (&self->rng);
					(void) lrg_destruction_world_queue_damage (lrg_world3d_get_destruction (world), event, NULL);
				}
			}
			if (pane != NULL && !guest)
				lrg_air_pane_component_break (LRG_AIR_PANE_COMPONENT (pane));
			if (!(behind > SLOWEST) || !still_there (self, world, entity))
				return still_there (self, world, entity);
			if (pane != NULL)
				thick = MAX (about.thickness / MAX (into, 0.1), 1e-3);
			for (k = 0; k < 3; k++)
				shot.from[k] = hit.point[k] + d[k] * (gfloat) thick;
			load.speed = behind;
			shot.time += thick * 2.0 / (before.speed + behind);
			shot.left -= thick;
			leave (&shot, &load, hit.point, hit.normal, before.speed, made, made != NULL ? lrg_substance_ask (made, "density", NAN, NAN, NAN) : 2500.0, rules);
			for (k = 0; k < 3; k++)
				shot.from[k] += d[k] * (pane != NULL ? 0.03f : 1e-3f);
			if (shot.heard)
				whine (bus, &blow, &shot.flight, rules, shot.from, shot.time);
		}
	}
	/* for who lets it fly on from here */
	shot.ended = !flown || !(shot.flight.load.speed > SLOWEST);
	g_array_index (shots, Shot, index) = shot;
	return still_there (self, world, entity);
}

/* What the part says in this level now. */
static const LrgBallistics *
rules_for (LrgAirGunComponent *self,
           LrgWorld3D         *world)
{
	const guint now = lrg_substance_parts_get_generation ();

	/* nobody has said a word about materials */
	if (now == 0)
		return NULL;
	if (self->rules == NULL || self->rules_of != now || self->rules_in != world)
	{
		g_clear_pointer (&self->rules, lrg_ballistics_unref);
		self->rules = lrg_ballistics_new_for (G_OBJECT (world));
		self->rules_of = now;
		g_set_weak_pointer (&self->rules_in, world);
	}
	return lrg_ballistics_is_on (self->rules) ? self->rules : NULL;
}

/* Bullets that take their time keep their balance too, whether the part is on or not. */
static const LrgBallistics *
rules_anyway (LrgAirGunComponent *self,
              LrgWorld3D         *world)
{
	if (rules_for (self, world) == NULL && self->rules == NULL)
	{
		self->rules = lrg_ballistics_new_for (G_OBJECT (world));
		self->rules_of = lrg_substance_parts_get_generation ();
		g_set_weak_pointer (&self->rules_in, world);
	}
	return self->rules;
}

/* fly() with the part on */
static gdouble
fly_balanced (LrgAirGunComponent  *self,
              LrgWorld3D          *world,
              LrgEntity3D         *entity,
              LrgAirSoundBus      *bus,
              const LrgBallistics *said,
              const LrgLoad       *load,
              const gfloat        *muzzle,
              const gfloat        *direction,
              gdouble              time,
              guint                shooter,
              gboolean             heard)
{
	g_autoptr(LrgBallistics) rules = lrg_ballistics_ref ((LrgBallistics *) said);
	g_autoptr(GArray)        shots = g_array_new (FALSE, FALSE, sizeof (Shot));
	const gdouble            way[3] = { direction[0], direction[1], direction[2] };
	gdouble                  first = self->range;
	guint                    legs = 0;
	guint                    i;
	Shot                     shot;

	memset (&shot, 0, sizeof shot);
	lrg_flight_init (&shot.flight, load, way, lrg_shot_profile_get (self->profile, "twist") * 1e-3, lrg_shot_profile_get (self->profile, "barrel-wear"),
	                 rules, lrg_dsp_rng_next (&self->rng));
	memcpy (shot.from, muzzle, sizeof shot.from);
	shot.time = time;
	shot.left = self->range;
	shot.reach = lrg_shot_profile_get (self->profile, "bullet-reach");
	shot.whole = TRUE;
	shot.made = self->round != NULL && self->round->load != NULL;
	shot.heard = heard;
	g_array_append_val (shots, shot);
	for (i = 0; i < shots->len; i++)
		if (!let_fly (self, world, entity, bus, rules, shots, i, shooter, &legs, &first))
			break;
	return first;
}

/* one bullet from the muzzle to where it stops; returns how far it flies
 * first */
static gdouble
fly (LrgAirGunComponent *self,
     LrgWorld3D         *world,
     LrgEntity3D        *entity,
     LrgAirSoundBus     *bus,
     const gfloat       *muzzle,
     const gfloat       *direction,
     gdouble             time,
     guint               shooter,
     gboolean            heard)
{
	LrgDynamicsWorld *physics = lrg_world3d_ensure_physics (world);
	gdouble           reach = lrg_shot_profile_get (self->profile, "bullet-reach");
	gdouble           v = lrg_shot_profile_get (self->profile, "bullet-speed");
	gdouble           mass = lrg_shot_profile_get (self->profile, "bullet-mass") * 1e-3;
	gdouble           first = self->range;
	gfloat            from[3];
	gfloat            d[3];
	gdouble           left = self->range;
	guint             bounces = 0;
	guint             bounce;
	guint             k;
	LrgLoad           load;

	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, mass, lrg_shot_profile_get (self->profile, "bullet-diameter") * 1e-3, v,
	                          lrg_shot_profile_get (self->profile, "bullet-strength") * 1e6);
	load.length = lrg_shot_profile_get (self->profile, "bullet-length") * 1e-3;
	/* what is slender is drawn out to a point */
	if (load.length > 2.5 * load.diameter)
		load.nose = LRG_LOAD_NOSE_POINTED;
	if (self->round != NULL && self->round->load != NULL)
	{
		load = *self->round->load;
		load.speed = v;
	}
	/* a blank */
	if (v < 1.0)
		return 0.0;
	if (self->round != NULL && self->round->flies)
	{
		Flying one;

		memset (&one, 0, sizeof one);
		one.body = self->round->body;
		one.shot.whole = TRUE;
		one.shot.made = self->round->load != NULL;
		one.shot.heard = heard;
		one.shot.time = time;
		one.left = self->range;
		one.shooter = shooter;
		memcpy (one.was, muzzle, sizeof one.was);
		{
			const gdouble way[3] = { direction[0], direction[1], direction[2] };
			const gdouble at[3] = { muzzle[0], muzzle[1], muzzle[2] };
			const gdouble velocity[3] = { v * way[0], v * way[1], v * way[2] };

			lrg_trajectory_init (&one.now, &one.body, at, velocity, self->round->twist);
			lrg_flight_init (&one.shot.flight, &load, way, self->round->twist, lrg_shot_profile_get (self->profile, "barrel-wear"), rules_anyway (self, world),
			                 lrg_dsp_rng_next (&self->rng));
		}
		if (self->flying == NULL)
			self->flying = g_array_new (FALSE, FALSE, sizeof (Flying));
		if (self->flying->len < MOST_FLYING)
			g_array_append_val (self->flying, one);
		/* how far it is to the first thing, for its crack */
		{
			LrgRayHit hit;

			return cast (world, physics, muzzle, direction, self->range, shooter, &hit) ? (gdouble) hit.fraction : self->range;
		}
	}
	/* what is made of parts keeps its balance as well, for water and ground ask for it */
	if (rules_for (self, world) != NULL || (self->round != NULL && self->round->load != NULL))
		return fly_balanced (self, world, entity, bus, rules_anyway (self, world), &load, muzzle, direction, time, shooter, heard);
	memcpy (from, muzzle, sizeof from);
	memcpy (d, direction, sizeof d);
	for (bounce = 0; bounce < MAX_HITS && v > SLOWEST; bounce++)
	{
		LrgRayHit hit;
		LrgImpact blow;
		gdouble   length;
		gdouble   into;
		gdouble   behind;
		gdouble   thick;
		gfloat    out[3];
		guint     n;
		gboolean  struck = FALSE;      /* a panel has had its part of it */
		gboolean  met;

		/* until it is too slow: exp (range / reach) has no end otherwise */
		left = MIN (left, reach * log (v / SLOWEST));
		if (!(left > 1e-3))
			break;
		met = cast (world, physics, from, d, left, bounce == 0 ? shooter : G_MAXUINT, &hit);
		draw_thread (self, world, from, d, met ? (gdouble) hit.fraction : left, load.diameter);
		if (_lrg_wound_world_peek (world) != NULL && !_lrg_air_net_is_guest (world))
		{
			load.speed = v;
			load.mass = mass;
			if (_lrg_wound_meet (world, from, d, met ? hit.fraction : left, reach, &load) || !still_there (self, world, entity))
				break;
			v = load.speed;
			mass = load.mass;
			if (!(v > SLOWEST) || !(mass > 0.0))
				break;
		}
		if (!met)
			break;
		length = hit.fraction;
		left -= length;
		if (bounce == 0)
			first = length;
		time += reach / v * (exp (length / reach) - 1.0);
		v *= exp (-length / reach);

		lrg_impact_init (&blow, LRG_IMPACT_BODY_BULLET, LRG_IMPACT_MATERIAL_LEAD, _lrg_air_body_material (world, hit.body));
		if (panel_of (self, world, hit.body) != NULL)
		{
			LrgSubstance *made = _lrg_failure_component_get_substance (panel_of (self, world, hit.body));

			if (made != NULL)
				blow.surface = lrg_substance_get_impact_material (made);
		}
		blow.mass = mass;
		blow.size = load.diameter;
		blow.length = load.length;
		blow.speed = v;
		blow.seed = (self->first_shot + self->count) * 64u + bounce + (lrg_dsp_rng_next (&self->rng) & 31u);
		if (heard && _lrg_air_sound_bus_is_heard (bus))
		{
			gfloat *samples = lrg_impact_synthesize (&blow, &n);

			emit_samples (bus, LRG_AIR_PULSE_HIT, samples, n, hit.point, time);
		}
		into = -(d[0] * hit.normal[0] + d[1] * hit.normal[1] + d[2] * hit.normal[2]);
		if (!_lrg_air_net_is_guest (world))
		{
			Meet    meet = MEET_AS_EVER;
			gdouble yaw = 0.02;
			gdouble deep;
			LrgLoad in = load;

			in.mass = mass;
			in.speed = v;
			in.seed = blow.seed;
			if (meet_gelatin (world, physics, &in, from, d, &hit, &yaw, &deep, &meet))
			{
				g_signal_emit (self, signals[SIGNAL_HIT], 0, &blow, hit.point, hit.normal, hit.body, time);
				if (!still_there (self, world, entity) || meet == MEET_STAYS)
					break;
				load = in;
				mass = in.mass;
				v = in.speed;
				left -= deep;
				continue;
			}
		}
		if (panel_of (self, world, hit.body) != NULL)
		{
			LrgFailureComponent *panel = panel_of (self, world, hit.body);
			Meet                 meet = MEET_AS_EVER;

			g_signal_emit (self, signals[SIGNAL_HIT], 0, &blow, hit.point, hit.normal, hit.body, time);
			if (!still_there (self, world, entity) || panel_of (self, world, hit.body) != panel)
				break;
			load.speed = v;
			if (!_lrg_air_net_is_guest (world) && (!go_off (self, world, entity, &load, _lrg_failure_component_get_substance (panel), &blow, hit.point, hit.normal, time) || panel_of (self, world, hit.body) != panel))
				break;
			load.seed = lrg_dsp_rng_next (&self->rng);
			/* a guest is told what its host's bullets did */
			if (!_lrg_air_net_is_guest (world))
				meet = meet_panel (panel, physics, hit.body, &load, from, d, &hit);
			else if (lrg_failure_settings_is_on (_lrg_failure_component_get_rules (panel), LRG_FAILURE_PART_OUTCOMES))
				break;
			if (!still_there (self, world, entity) || meet == MEET_STAYS)
				break;
			if (meet == MEET_GOES_ON)
			{
				mass = load.mass;
				v = load.speed;
				continue;
			}
			struck = TRUE;
		}
		{
			Meet meet = MEET_AS_EVER;

			load.speed = v;
			if (!struck && meet_blocks (self, world, &load, from, d, &hit, &meet))
			{
				g_signal_emit (self, signals[SIGNAL_HIT], 0, &blow, hit.point, hit.normal, hit.body, time);
				if (!still_there (self, world, entity) || meet == MEET_STAYS)
					break;
				mass = load.mass;
				v = load.speed;
				continue;
			}
		}
		thick = 0.0;
		behind = 0.0;
		if (self->penetrates && !lrg_impact_can_ricochet (&blow, asin (CLAMP (into, -1.0, 1.0))))
		{
			thick = thickness_of (physics, &blow, &hit, d);
			behind = thick > 0.0 ? lrg_impact_get_speed_through (&blow, thick) : 0.0;
		}
		if (!struck)
			g_signal_emit (self, signals[SIGNAL_HIT], 0, &blow, hit.point, hit.normal, hit.body, time);
		if (!still_there (self, world, entity))
			break;
		load.speed = v;
		if (!struck && !_lrg_air_net_is_guest (world) && !go_off (self, world, entity, &load, NULL, &blow, hit.point, hit.normal, time))
			break;

		{
			gfloat push[3];

			for (k = 0; k < 3; k++)
				push[k] = d[k] * (gfloat) (mass * (v - behind));
			(void) lrg_dynamics_world_apply_impulse (physics, hit.body, push, hit.point, NULL);
		}
		if (self->damage > 0.0 && !struck && lrg_world3d_has_destruction (world))
		{
			gdouble                   origin[3];
			gdouble                   line[3];
			g_autoptr(LrgDamageEvent) event = NULL;

			for (k = 0; k < 3; k++)
			{
				/* from just before the surface to a little behind it: what is
				 * further back is not hit through it */
				origin[k] = hit.point[k] - d[k] * 0.05;
				line[k] = d[k];
			}
			event = lrg_damage_event_new_projectile (origin, line, mass, v, 0.03, 0.12);
			if (event != NULL)
			{
				/* what flies on takes its own along */
				event->energy *= self->damage * (1.0 - behind * behind / (v * v));
				event->seed = lrg_dsp_rng_next (&self->rng);
				/* what breaks is the host's to say */
				if (!_lrg_air_net_is_guest (world))
					(void) lrg_destruction_world_queue_damage (lrg_world3d_get_destruction (world), event, NULL);
			}
		}

		{
			/* glass is no wall to it: it takes the pane and flies on */
			LrgEntity3D  *entity = lrg_world3d_find_body_entity (world, hit.body);
			LrgComponent *pane = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_AIR_PANE_COMPONENT) : NULL;

			if (pane != NULL && lrg_component_get_enabled (pane))
			{
				if (!_lrg_air_net_is_guest (world))
					lrg_air_pane_component_break (LRG_AIR_PANE_COMPONENT (pane));
				v *= 0.95;
				for (k = 0; k < 3; k++)
					from[k] = hit.point[k] + d[k] * 0.03f;
				continue;
			}
		}

		if (behind > 0.0)
		{
			time += thick * 2.0 / (v + behind);
			v = behind;
			left -= thick;
			for (k = 0; k < 3; k++)
				from[k] = hit.point[k] + d[k] * (gfloat) (thick + 1e-3);
			continue;
		}
		if (bounces + 1 >= MAX_BOUNCES)
			break;
		bounces++;
		if (!lrg_impact_can_ricochet (&blow, asin (CLAMP (into, -1.0, 1.0))))
			break;
		/* it leaves flatter than it came and with most of its speed */
		for (k = 0; k < 3; k++)
			out[k] = d[k] + hit.normal[k] * (gfloat) (into * 1.5);
		(void) make_unit (out);
		v *= 0.7;
		if (heard && _lrg_air_sound_bus_is_heard (bus))
		{
			gfloat *samples = lrg_impact_make_ricochet (&blow, v, &n);

			emit_samples (bus, LRG_AIR_PULSE_RICOCHET, samples, n, hit.point, time);
		}
		for (k = 0; k < 3; k++)
		{
			d[k] = out[k];
			from[k] = hit.point[k] + out[k] * 0.01f;
		}
	}
	return first;
}

/* Bullets that take their time go on for @step seconds, through all that a bullet meets.
 * FALSE: the level, or the gun, went away over it. */
static gboolean
let_go_on (LrgAirGunComponent *self,
           LrgWorld3D         *world,
           LrgEntity3D        *entity,
           gdouble             time,
           gdouble             step)
{
	LrgAirSoundBus      *bus = lrg_air_sound_bus_get (world);
	LrgAirFlowComponent *flow = lrg_air_flow_component_find (world);
	const LrgBallistics *rules = rules_anyway (self, world);
	const guint          n = self->flying->len;
	guint                i;

	for (i = 0; i < n; i++)
	{
		g_autoptr(GArray) shots = NULL;
		Flying            one = g_array_index (self->flying, Flying, i);
		LrgTrajectoryAir  air;
		LrgTrajectory     then = one.now;
		const gdouble     begins = MAX (time - step, one.shot.time);
		gdouble           way[3];
		gdouble           far = 0.0;
		gdouble           first = self->range;
		guint             legs = 0;
		guint             k;

		if (one.shot.ended || !(time - begins > 1e-9))
			continue;
		lrg_trajectory_air_init (&air);
		if (flow != NULL)
		{
			const gfloat at[3] = { (gfloat) one.now.position[0], (gfloat) one.now.position[1], (gfloat) one.now.position[2] };
			gfloat       wind[3] = { 0.0f, 0.0f, 0.0f };

			if (lrg_air_flow_component_get_flow (flow) != NULL)
				lrg_air_flow_get_velocity (at, wind, lrg_air_flow_component_get_flow (flow));
			for (k = 0; k < 3; k++)
				air.wind[k] = (gdouble) wind[k];
		}
		one.glows = lrg_trajectory_step (&then, &one.body, &air, time - begins);
		for (k = 0; k < 3; k++)
		{
			one.was[k] = (gfloat) one.now.position[k];
			way[k] = then.position[k] - one.now.position[k];
			far += way[k] * way[k];
		}
		far = sqrt (far);
		if (!(far > 1e-6))
		{
			one.shot.ended = TRUE;
			g_array_index (self->flying, Flying, i) = one;
			continue;
		}
		for (k = 0; k < 3; k++)
		{
			way[k] /= far;
			/* its nose goes the way that it goes */
			one.shot.flight.axis[k] += way[k] - one.shot.flight.way[k];
			one.shot.flight.way[k] = way[k];
			one.shot.from[k] = one.was[k];
		}
		{
			const gdouble size = sqrt (one.shot.flight.axis[0] * one.shot.flight.axis[0] + one.shot.flight.axis[1] * one.shot.flight.axis[1] + one.shot.flight.axis[2] * one.shot.flight.axis[2]);

			for (k = 0; k < 3; k++)
				one.shot.flight.axis[k] = size > 1e-6 ? one.shot.flight.axis[k] / size : way[k];
		}
		one.shot.flight.load.speed = sqrt (then.velocity[0] * then.velocity[0] + then.velocity[1] * then.velocity[1] + then.velocity[2] * then.velocity[2]);
		one.shot.time = begins;
		/* what the air takes is in the trajectory already */
		one.shot.reach = 1e9;
		one.shot.left = far;
		one.left -= far;
		shots = g_array_new (FALSE, FALSE, sizeof (Shot));
		g_array_append_val (shots, one.shot);
		{
			const gdouble before = one.shot.flight.load.speed;
			const guint   bounces = one.shot.bounces;
			const gdouble mass = one.shot.flight.load.mass;

			if (!let_fly (self, world, entity, bus, rules, shots, 0, one.now.time <= 0.0 ? one.shooter : G_MAXUINT, &legs, &first))
				return FALSE;
			/* a handler may have taken all of them away */
			if (self->flying == NULL || i >= self->flying->len)
				return TRUE;
			one.shot = g_array_index (shots, Shot, 0);
			one.now = then;
			/* the routine rounds a little: only what is more than that is something it met */
			if (fabs (one.shot.flight.load.speed - before) > 1e-5 * before || one.shot.bounces != bounces || one.shot.flight.load.mass != mass)
				for (k = 0; k < 3; k++)
				{
					one.now.position[k] = (gdouble) one.shot.from[k];
					one.now.velocity[k] = one.shot.flight.way[k] * one.shot.flight.load.speed;
				}
			if (one.shot.flight.load.mass != mass)
			{
				one.body.mass = one.now.mass = one.shot.flight.load.mass;
				one.body.coefficient = 0.0;
				one.body.diameter = MAX (one.shot.flight.load.diameter, 1e-4);
				one.body.curve = LRG_DRAG_CURVE_ROUGH;
			}
		}
		one.shot.time = time;
		one.shot.ended = one.shot.ended || !(one.left > 0.0) || one.now.position[1] < -1e4;
		g_array_index (self->flying, Flying, i) = one;
		/* its fragments fly on by themselves */
		for (k = 1; k < shots->len && self->flying->len < MOST_FLYING; k++)
		{
			Flying        piece = one;
			const Shot   *shot = &g_array_index (shots, Shot, k);
			const gdouble at[3] = { shot->from[0], shot->from[1], shot->from[2] };
			gdouble       velocity[3];
			guint         c;

			piece.shot = *shot;
			piece.shot.ended = FALSE;
			piece.shot.time = time;
			piece.body.mass = shot->flight.load.mass;
			piece.body.diameter = MAX (shot->flight.load.diameter, 1e-4);
			piece.body.length = 0.0;
			piece.body.curve = LRG_DRAG_CURVE_ROUGH;
			piece.body.coefficient = 0.0;
			piece.body.tracer = 0.0;
			piece.glows = FALSE;
			for (c = 0; c < 3; c++)
				velocity[c] = shot->flight.way[c] * shot->flight.load.speed;
			lrg_trajectory_init (&piece.now, &piece.body, at, velocity, 0.0);
			/* not the muzzle any more */
			piece.now.time = 1e-6;
			piece.left = MIN (one.left, 200.0);
			g_array_append_val (self->flying, piece);
		}
	}
	for (i = self->flying->len; i > 0; i--)
		if (g_array_index (self->flying, Flying, i - 1u).shot.ended)
			g_array_remove_index_fast (self->flying, i - 1u);
	return TRUE;
}

/* takes the oldest casings away when there are too many */
static void
make_room (LrgAirGunComponent *self,
           LrgWorld3D         *world)
{
	while (g_queue_get_length (&self->casings) >= self->max_casings)
	{
		Casing *oldest = g_queue_pop_head (&self->casings);

		if (oldest->known)
			lrg_contact_sounds_set_body (lrg_contact_sounds_get (world), oldest->body, NULL);
		(void) lrg_world3d_remove_entity (world, oldest->entity);
		free_casing (oldest);
	}
}

static void
eject (LrgAirGunComponent *self,
       LrgWorld3D         *world,
       LrgEntity3D        *entity)
{
	g_autoptr(LrgColliderComponent3D)   collider = NULL;
	g_autoptr(LrgRigidBodyComponent)    body = NULL;
	g_autoptr(LrgMeshRendererComponent) mesh = NULL;
	Casing                             *casing;
	gfloat                              radius = (gfloat) lrg_shot_profile_get (self->profile, "casing-diameter") * 0.5e-3f;
	gfloat                              half = (gfloat) lrg_shot_profile_get (self->profile, "casing-length") * 0.5e-3f;
	gfloat                              mass = (gfloat) lrg_shot_profile_get (self->profile, "casing-mass") * 1e-3f;
	gfloat                              at[3];
	gfloat                              right[3];
	gfloat                              up[3];
	gfloat                              forward[3];
	gfloat                              v[3];
	gfloat                              w[3];
	gfloat                              spin[3];
	guint                               k;

	if (mass <= 0.0f || self->max_casings == 0)
		return;
	make_room (self, world);

	lrg_entity3d_get_world_position (entity, at);
	lrg_entity3d_get_right (entity, right);
	lrg_entity3d_get_up (entity, up);
	lrg_entity3d_get_forward (entity, forward);
	casing = g_new0 (Casing, 1);
	casing->entity = lrg_entity3d_new_with_name ("Casing");
	/* the port is behind the muzzle; to the right, up and a little back */
	for (k = 0; k < 3; k++)
	{
		at[k] += -0.12f * forward[k] + 0.03f * right[k] + 0.02f * up[k];
		v[k] = right[k] * (2.4f + 0.6f * (gfloat) lrg_dsp_rng_noise (&self->rng)) +
		       up[k] * (1.8f + 0.5f * (gfloat) lrg_dsp_rng_noise (&self->rng)) -
		       forward[k] * (0.6f + 0.4f * (gfloat) lrg_dsp_rng_noise (&self->rng));
		w[k] = 25.0f * (gfloat) lrg_dsp_rng_noise (&self->rng);
		spin[k] = (gfloat) G_PI * (gfloat) lrg_dsp_rng_noise (&self->rng);
	}
	lrg_entity3d_set_position (casing->entity, at);
	lrg_entity3d_set_rotation_euler (casing->entity, spin);

	collider = lrg_collider_component3d_new (LRG_COLLIDER3D_CYLINDER);
	lrg_collider_component3d_set_radius (collider, radius);
	lrg_collider_component3d_set_half_height (collider, half);
	body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	lrg_rigid_body_component_set_mass (body, mass);
	lrg_rigid_body_component_set_friction (body, 0.35f);
	lrg_rigid_body_component_set_restitution (body, 0.45f);
	lrg_rigid_body_component_set_damping (body, 0.1f, 2.0f);      /* rolls to a stop */
	lrg_rigid_body_component_set_ccd (body, TRUE);
	mesh = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CYLINDER);
	g_object_set (mesh, "radius", radius, "height", 2.0f * half, "metallic", 0.45f, "roughness", 0.3f, NULL);
	lrg_mesh_renderer_component_set_color (mesh, 0.83f, 0.62f, 0.25f, 1.0f);
	lrg_entity3d_add_component (casing->entity, LRG_COMPONENT (mesh));
	lrg_entity3d_add_component (casing->entity, LRG_COMPONENT (collider));
	lrg_entity3d_add_component (casing->entity, LRG_COMPONENT (body));
	lrg_world3d_add_entity (world, casing->entity);
	lrg_rigid_body_component_set_linear_velocity (body, v);
	lrg_rigid_body_component_set_angular_velocity (body, w);
	g_queue_push_tail (&self->casings, casing);
}

/* tells the contact sounds what casings are, once they have a body */
static void
introduce_casings (LrgAirGunComponent *self,
                   LrgWorld3D         *world)
{
	GList *l;

	for (l = self->casings.tail; l != NULL; l = l->prev)
	{
		Casing       *casing = l->data;
		LrgComponent *body;
		LrgImpact     as;
		gfloat        at[3];

		if (casing->known)
			break;
		body = lrg_entity3d_get_component (casing->entity, LRG_TYPE_RIGID_BODY_COMPONENT);
		if (body == NULL || lrg_rigid_body_component_get_physics (LRG_RIGID_BODY_COMPONENT (body)) == NULL)
			continue;
		casing->body = lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body));
		/* one that was thrown in this very step has none before the next */
		if (!lrg_dynamics_world_get_position (lrg_rigid_body_component_get_physics (LRG_RIGID_BODY_COMPONENT (body)), casing->body, at, NULL))
			continue;
		casing->known = TRUE;
		lrg_impact_init (&as, LRG_IMPACT_BODY_CASING, LRG_IMPACT_MATERIAL_BRASS, LRG_IMPACT_MATERIAL_CONCRETE);
		as.size = lrg_shot_profile_get (self->profile, "casing-diameter") * 1e-3;
		as.length = lrg_shot_profile_get (self->profile, "casing-length") * 1e-3;
		as.wall = lrg_shot_profile_get (self->profile, "casing-wall") * 1e-3;
		if (casing->link[0] > 0.0f)
		{
			lrg_impact_init (&as, LRG_IMPACT_BODY_CASING, LRG_IMPACT_MATERIAL_METAL, LRG_IMPACT_MATERIAL_CONCRETE);
			as.size = (gdouble) casing->link[0];
			as.length = (gdouble) casing->link[1];
			as.wall = 0.6e-3;
		}
		lrg_contact_sounds_set_body (lrg_contact_sounds_get (world), casing->body, &as);
	}
}

/* The physics lets things sink in by up to its penetration slop, 2 cm at
 * first: nothing for a crate, more than a casing is thick.  Those that did are
 * put back on what they lie on. */
static void
lift_casings (LrgAirGunComponent *self,
              LrgWorld3D         *world)
{
	LrgDynamicsWorld *physics = lrg_world3d_ensure_physics (world);
	GList            *l;

	for (l = self->casings.head; l != NULL; l = l->next)
	{
		const Casing *casing = l->data;
		const gfloat  down[3] = { 0.0f, -1.0f, 0.0f };
		gfloat        low[3];
		gfloat        high[3];
		gfloat        at[3];
		gfloat        turn[4];
		gfloat        from[3];
		gboolean      asleep = FALSE;
		gfloat        in;
		LrgRayHit     hit;

		if (!casing->known || (casing->rested && lrg_dynamics_world_get_sleeping (physics, casing->body, &asleep, NULL) && asleep) ||
		    !lrg_dynamics_world_get_body_aabb (physics, casing->body, low, high, NULL) ||
		    !lrg_dynamics_world_get_position (physics, casing->body, at, NULL) ||
		    !lrg_dynamics_world_get_orientation (physics, casing->body, turn, NULL))
			continue;
		memcpy (from, at, sizeof from);
		from[1] += 0.05f;
		if (!lrg_dynamics_world_raycast (physics, from, down, 0.1f, G_MAXUINT32, casing->body, &hit) || hit.normal[1] < 0.7f)
			continue;
		((Casing *) l->data)->rested = TRUE;
		in = hit.point[1] - low[1];
		if (in > 0.001f)
		{
			at[1] += in;
			(void) lrg_dynamics_world_set_pose (physics, casing->body, at, turn, NULL);
			/* or it would fall again, and be heard */
			if (lrg_dynamics_world_get_linear_velocity (physics, casing->body, from, NULL) && from[1] < 0.0f)
			{
				from[1] = 0.0f;
				(void) lrg_dynamics_world_set_linear_velocity (physics, casing->body, from, NULL);
			}
		}
	}
}

/* A flame as long as the gas of this shot makes it, for some milliseconds. */
static void
show_flame (LrgAirGunComponent *self,
            LrgEntity3D        *entity,
            gdouble             time)
{
	const gfloat           length = (gfloat) self->round->flash;
	g_autoptr(LrgMeshData) mesh = NULL;
	gfloat                 scale[3] = { length, length, length };
	gfloat                 turn[3] = { 0.0f, 0.0f, 0.0f };

	if (!self->flash || !(length > 0.01f))
		return;
	mesh = _lrg_muzzle_flash_make_mesh ((guint32) (lrg_dsp_rng_next (&self->rng) & 0xffffu));
	if (self->flash_entity == NULL)
	{
		g_autoptr(LrgLightComponent)        light = lrg_light_component_new_with_kind (LRG_LIGHT3D_POINT);
		g_autoptr(LrgMeshRendererComponent) fire = lrg_mesh_renderer_component_new_mesh_data (mesh);
		g_autoptr(LrgMaterial)              glow = lrg_material_new ();
		g_autoptr(LrgAirSurfaceComponent)   surface = lrg_air_surface_component_new (NULL);

		self->flash_light = light;
		self->flash_entity = lrg_entity3d_new_with_name ("Muzzle flash");
		lrg_light_component_set_color (light, 1.0f, 0.68f, 0.34f);
		lrg_light_component_set_range (light, 8.0f);
		lrg_light_component_set_cast_shadows (light, FALSE);
		lrg_material_set_shading_model (glow, LRG_SHADING_MODEL_UNLIT);
		lrg_material_set_blend_mode (glow, LRG_MATERIAL_BLEND_ADDITIVE);
		/* its sheets lie across each other, and none hides another */
		lrg_material_set_depth_write (glow, FALSE);
		lrg_material_set_double_sided (glow, TRUE);
		lrg_material_set_base_color (glow, 1.0f, 1.0f, 1.0f, 1.0f);
		lrg_mesh_renderer_component_set_material (fire, G_OBJECT (glow));
		g_object_set (fire, "cast-shadows", FALSE, NULL);
		lrg_air_surface_component_set_solid (surface, FALSE);
		lrg_entity3d_add_component (self->flash_entity, LRG_COMPONENT (surface));
		lrg_entity3d_add_component (self->flash_entity, LRG_COMPONENT (light));
		lrg_entity3d_add_component (self->flash_entity, LRG_COMPONENT (fire));
		lrg_entity3d_add_child (entity, self->flash_entity);
	}
	else
		lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (self->flash_entity, LRG_TYPE_MESH_RENDERER_COMPONENT)), mesh);
	turn[2] = 6.2831853f * (gfloat) lrg_dsp_rng_unit (&self->rng);
	lrg_entity3d_set_rotation_euler (self->flash_entity, turn);
	lrg_entity3d_set_scale (self->flash_entity, scale);
	/* it lights hands and walls by its size */
	lrg_light_component_set_intensity (self->flash_light, 40.0f * length * length);
	lrg_entity3d_set_active (self->flash_entity, TRUE);
	lrg_entity3d_set_visible (self->flash_entity, TRUE);
	self->flash_until = time + FLAME_TIME;
}

static void
show_flash (LrgAirGunComponent *self,
            LrgEntity3D        *entity,
            gdouble             time)
{
	/* light goes with the pressure that comes out: 4500 Pa is a rifle */
	gfloat strength = (gfloat) CLAMP (lrg_shot_profile_get (self->profile, "blast") / 4500.0, 0.0, 1.5);

	if (!self->flash || strength < 0.1f)
		return;
	if (self->flash_entity == NULL)
	{
		g_autoptr(LrgLightComponent)        light = lrg_light_component_new_with_kind (LRG_LIGHT3D_POINT);
		g_autoptr(LrgMeshRendererComponent) fire = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CONE);
		g_autoptr(LrgMaterial)              glow = lrg_material_new ();
		g_autoptr(LrgAirSurfaceComponent)   surface = lrg_air_surface_component_new (NULL);
		gfloat                              at[3] = { 0.0f, 0.0f, -0.1f };
		gfloat                              turn[3] = { (gfloat) -G_PI / 2.0f, 0.0f, 0.0f };

		self->flash_light = light;
		self->flash_entity = lrg_entity3d_new_with_name ("Muzzle flash");
		lrg_light_component_set_color (light, 1.0f, 0.72f, 0.38f);
		lrg_light_component_set_range (light, 8.0f);
		lrg_light_component_set_cast_shadows (light, FALSE);
		g_object_set (fire, "radius", 0.035f, "height", 0.2f, "cast-shadows", FALSE, NULL);
		/* it shines by itself: no light falls on it */
		lrg_material_set_shading_model (glow, LRG_SHADING_MODEL_UNLIT);
		lrg_material_set_base_color (glow, 1.0f, 0.93f, 0.72f, 1.0f);
		/* burning gas of some 2000 K: far brighter than what it lights */
		lrg_material_set_emission_color (glow, 1.0f, 0.62f, 0.26f);
		lrg_material_set_emission_strength (glow, 30.0f);
		lrg_mesh_renderer_component_set_material (fire, G_OBJECT (glow));
		/* nor is it a wall in front of the muzzle */
		lrg_air_surface_component_set_solid (surface, FALSE);
		lrg_entity3d_add_component (self->flash_entity, LRG_COMPONENT (surface));
		lrg_entity3d_add_component (self->flash_entity, LRG_COMPONENT (light));
		lrg_entity3d_add_component (self->flash_entity, LRG_COMPONENT (fire));
		lrg_entity3d_set_position (self->flash_entity, at);
		lrg_entity3d_set_rotation_euler (self->flash_entity, turn);
		lrg_entity3d_add_child (entity, self->flash_entity);
	}
	{
		gfloat size = 0.8f + 0.4f * (gfloat) lrg_dsp_rng_unit (&self->rng);
		gfloat scale[3] = { size, size, size };

		lrg_entity3d_set_scale (self->flash_entity, scale);
	}
	lrg_light_component_set_intensity (self->flash_light, 6.0f * strength);
	lrg_entity3d_set_active (self->flash_entity, TRUE);
	lrg_entity3d_set_visible (self->flash_entity, TRUE);
	self->flash_until = time + FLASH_TIME;
}

static void
shoot (LrgAirGunComponent *self,
       LrgWorld3D         *world,
       LrgEntity3D        *entity,
       gdouble             time,
       const AirNetShot   *told)
{
	LrgAirSoundBus      *bus = lrg_air_sound_bus_get (world);
	guint                pellets = (guint) lrg_shot_profile_get (self->profile, "pellets");
	gdouble              cone = (self->spread + lrg_shot_profile_get (self->profile, "spread")) * G_PI / 180.0;
	gdouble              range = self->range;
	gfloat               at[3];
	gfloat               ahead[3];
	gfloat               right[3];
	gfloat               up[3];
	gfloat               ear[3];
	gboolean             listens;
	g_autoptr(GPtrArray) sounds = NULL;
	guint                shooter = own_body (world, entity);
	guint                i;
	guint                k;

	lrg_entity3d_get_world_position (entity, at);
	lrg_entity3d_get_forward (entity, ahead);
	lrg_entity3d_get_right (entity, right);
	lrg_entity3d_get_up (entity, up);
	if (told != NULL)
	{
		/* as it was on the host: this gun may lag a little behind that one */
		memcpy (at, told->at, sizeof at);
		memcpy (ahead, told->ahead, sizeof ahead);
		memcpy (up, told->up, sizeof up);
		right[0] = ahead[1] * up[2] - ahead[2] * up[1];
		right[1] = ahead[2] * up[0] - ahead[0] * up[2];
		right[2] = ahead[0] * up[1] - ahead[1] * up[0];
	}
	else
	{
		AirNetShot shot;

		shot.time = time;
		shot.number = self->count;
		shot.rounds = self->rounds;
		shot.first = self->first_shot;
		shot.luck = self->rng;
		memcpy (shot.at, at, sizeof at);
		memcpy (shot.ahead, ahead, sizeof ahead);
		memcpy (shot.up, up, sizeof up);
		/* a firearm3d tells of its shots itself, with all that belongs to them */
		if (!self->driven || !_lrg_air_net_tells (world))
			_lrg_air_net_tell_shot (world, entity, &shot);
	}
	if (!isfinite (at[0] + at[1] + at[2]))
		return;
	for (i = 0; i < pellets; i++)
	{
		gfloat  d[3];
		gdouble r = cone * sqrt (lrg_dsp_rng_unit (&self->rng));
		gdouble a = 2.0 * G_PI * lrg_dsp_rng_unit (&self->rng);
		gdouble flown;

		for (k = 0; k < 3; k++)
		{
			d[k] = ahead[k] + (gfloat) (lrg_det_tan (r) * lrg_det_cos (a)) * right[k] + (gfloat) (lrg_det_tan (r) * lrg_det_sin (a)) * up[k];
			/* where the barrel looks beside the line of the muzzle */
			if (self->round != NULL)
				d[k] += (gfloat) lrg_det_tan (self->round->up) * up[k] - (gfloat) lrg_det_tan (self->round->left) * right[k];
		}
		if (!make_unit (d))
			return;      /* scaled to nothing: it points nowhere */
		/* a load of shot hits as one: three of its sounds are enough */
		flown = fly (self, world, entity, bus, at, d, time, shooter, i < 3);
		if (!still_there (self, world, entity))
			return;
		if (i == 0)
			range = flown;
	}
	listens = lrg_air_sound_bus_get_listener (bus, ear);
	/* a bang takes milliseconds to make */
	if (_lrg_air_sound_bus_is_heard (bus))
		sounds = lrg_shot_profile_make_sounds (self->profile, at, ahead, range, listens ? ear : NULL, time,
		                                       self->first_shot + self->count);
	for (i = 0; sounds != NULL && i < sounds->len; i++)
		lrg_air_sound_bus_emit (bus, g_ptr_array_index (sounds, i));
	if (!still_there (self, world, entity))
		return;

	if (self->round != NULL)
		show_flame (self, entity, time);
	else
		show_flash (self, entity, time);
	if (!self->driven)
		eject (self, world, entity);
	{
		LrgAirFlowComponent *air = lrg_air_flow_component_find (world);
		const gdouble        v = lrg_shot_profile_get (self->profile, "bullet-speed");
		const gdouble        energy = 0.5e-3 * lrg_shot_profile_get (self->profile, "bullet-mass") * pellets * v * v;

		/* Of what the powder gives a bullet gets some 30 % and the gas keeps
		 * some 34 % (Hatcher's Notebook, 1947).  The jet takes air along: 20
		 * m/s in a ball of 15 cm is the momentum of a pistol's gas. */
		if (air != NULL && energy > 1.0)
		{
			gfloat velocity[3];
			gfloat middle[3];

			for (k = 0; k < 3; k++)
			{
				velocity[k] = ahead[k] * (gfloat) CLAMP (20.0 * sqrt (energy / 500.0), 3.0, 60.0);
				middle[k] = at[k] + 0.15f * ahead[k];
			}
			_lrg_air_flow_component_burst (air, middle, 0.15f, velocity, (gfloat) (2e-5 * energy / 1700.0), (gfloat) (1.1 * energy));
		}
	}
	/* powder is a third to a half of a rifle's bullet by weight, a twentieth
	 * of a pistol's; its gas carries what is left of its heat */
	g_signal_emit (self, signals[SIGNAL_SMOKE], 0, at, ahead,
	               1e-7 * lrg_shot_profile_get (self->profile, "blast") * lrg_shot_profile_get (self->profile, "positive") * 10.0,
	               1200.0);
	g_signal_emit (self, signals[SIGNAL_SHOT], 0, self->count, time);
	self->count++;
}

/* ==========================================================================
 * The component
 * ========================================================================== */

static void
lrg_air_gun_component_fixed_update (LrgComponent *component,
                                    gfloat        step)
{
	LrgAirGunComponent *self = LRG_AIR_GUN_COMPONENT (component);
	LrgEntity3D        *entity = lrg_component_get_entity (component);
	LrgWorld3D         *world = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	gdouble             time;
	g_autoptr(LrgAirGunComponent) keep = NULL;
	g_autoptr(LrgEntity3D)        keep_entity = NULL;
	g_autoptr(LrgWorld3D)         keep_world = NULL;

	if (world == NULL)
		return;
	/* its signals may end any of them */
	keep = g_object_ref (self);
	keep_entity = g_object_ref (entity);
	keep_world = g_object_ref (world);
	load_profile (self);
	if (!self->ready)
	{
		gfloat gains[LRG_AIR_PULSE_ANGLES * LRG_AIR_N_BANDS];

		/* while the level begins, not at the first shot */
		lrg_shot_profile_get_directivity (self->profile, gains);
		self->ready = TRUE;
	}
	time = lrg_world3d_get_fixed_time (world);
	if (self->flying != NULL && self->flying->len > 0 && !let_go_on (self, world, entity, time, (gdouble) step))
		return;
	introduce_casings (self, world);
	lift_casings (self, world);
	{
		guint i;

		for (i = self->bursts != NULL ? self->bursts->len : 0u; i > 0; i--)
			if (!_lrg_air_gun_burst_step (g_ptr_array_index (self->bursts, i - 1u), time))
				g_ptr_array_remove_index (self->bursts, i - 1u);
	}
	/* a clock that began anew: another level, or the same once more */
	if (self->next > time + self->interval)
		self->next = time;
	if (self->flash_until > time + step + FLASH_TIME)
		self->flash_until = time;
	if (self->flash_entity != NULL && time >= self->flash_until)
	{
		/* a light that is not active any more keeps shining */
		lrg_light_component_set_intensity (self->flash_light, 0.0f);
		lrg_entity3d_set_active (self->flash_entity, FALSE);
		lrg_entity3d_set_visible (self->flash_entity, FALSE);
	}
	if (_lrg_air_net_is_guest (world))
	{
		AirNetShot told;

		self->trigger = FALSE;
		if (self->driven && _lrg_air_net_is_told (component))
			return;
		while (_lrg_air_net_next_shot (world, entity, time + step, &told))
		{
			self->count = told.number;
			self->rounds = told.rounds;
			self->first_shot = told.first;
			self->rng = told.luck;
			shoot (self, world, entity, told.time, &told);
			if (!still_there (self, world, entity))
				return;
		}
		return;
	}
	if (self->trigger && self->next < time)
		self->next = time;
	while (self->trigger && !self->driven && self->next < time + step)
	{
		if (self->rounds == 0)
		{
			self->trigger = FALSE;
			break;
		}
		self->rounds--;
		shoot (self, world, entity, self->next, NULL);
		if (!still_there (self, world, entity))
			return;
		self->next += self->interval;
		if (self->left > 0 && --self->left == 0)
			self->trigger = FALSE;
	}
}

static void
lrg_air_gun_component_world_entered (LrgComponent *component,
                                     LrgWorld3D   *world)
{
	LrgAirGunComponent *self = LRG_AIR_GUN_COMPONENT (component);
	LrgEntity3D        *entity = lrg_component_get_entity (component);
	const gchar        *name = entity != NULL ? lrg_entity3d_get_name (entity) : NULL;
	guint64             seed;
	gfloat              at[3] = { 0.0f, 0.0f, 0.0f };

	/* Two guns of a level differ, and the same level is the same each time:
	 * by name and place. */
	if (entity != NULL)
		lrg_entity3d_get_world_position (entity, at);
	seed = 0x67756e + (name != NULL ? g_str_hash (name) : 0u) + (guint64) (gint64) floor (at[0] * 1000.0f) * 7919u +
	       (guint64) (gint64) floor (at[1] * 1000.0f) * 104729u + (guint64) (gint64) floor (at[2] * 1000.0f) * 1299709u;
	self->rng = lrg_dsp_rng_seed (seed);
	self->first_shot = (guint) (lrg_dsp_rng_next (&self->rng) & 0xffffffu);
	/* casings are heard, and bullets need something to hit */
	(void) lrg_contact_sounds_get (world);
}

static void
lrg_air_gun_component_world_exited (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	LRG_AIR_GUN_COMPONENT (component)->trigger = FALSE;
	/* casings stay where they are; they are only no longer counted.  The flash
	 * may be burning. */
	if (LRG_AIR_GUN_COMPONENT (component)->flash_entity != NULL)
	{
		lrg_light_component_set_intensity (LRG_AIR_GUN_COMPONENT (component)->flash_light, 0.0f);
		lrg_entity3d_set_visible (LRG_AIR_GUN_COMPONENT (component)->flash_entity, FALSE);
	}
	g_queue_clear_full (&LRG_AIR_GUN_COMPONENT (component)->casings, (GDestroyNotify) free_casing);
	g_clear_pointer (&LRG_AIR_GUN_COMPONENT (component)->flying, g_array_unref);
	g_clear_pointer (&LRG_AIR_GUN_COMPONENT (component)->bursts, g_ptr_array_unref);
}

static void
lrg_air_gun_component_finalize (GObject *object)
{
	LrgAirGunComponent *self = LRG_AIR_GUN_COMPONENT (object);

	g_clear_pointer (&self->rules, lrg_ballistics_unref);
	g_clear_weak_pointer (&self->rules_in);
	g_queue_clear_full (&self->casings, (GDestroyNotify) free_casing);
	g_clear_object (&self->flash_entity);
	g_clear_pointer (&self->flying, g_array_unref);
	g_clear_pointer (&self->bursts, g_ptr_array_unref);
	g_clear_object (&self->profile);
	g_free (self->preset);
	g_free (self->file);
	G_OBJECT_CLASS (lrg_air_gun_component_parent_class)->finalize (object);
}

static void
lrg_air_gun_component_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgAirGunComponent *self = LRG_AIR_GUN_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_PROFILE:     g_value_set_string (value, self->preset); break;
	case PROP_FILE:        g_value_set_string (value, self->file); break;
	case PROP_RANGE:       g_value_set_double (value, self->range); break;
	case PROP_DAMAGE:      g_value_set_double (value, self->damage); break;
	case PROP_SPREAD:      g_value_set_double (value, self->spread); break;
	case PROP_MAX_CASINGS: g_value_set_uint (value, self->max_casings); break;
	case PROP_FLASH:       g_value_set_boolean (value, self->flash); break;
	case PROP_PENETRATES:  g_value_set_boolean (value, self->penetrates); break;
	case PROP_MATERIALS:   g_value_set_boolean (value, self->materials); break;
	case PROP_FIRING:      g_value_set_boolean (value, self->trigger); break;
	case PROP_ROUNDS:      g_value_set_uint (value, lrg_air_gun_component_get_rounds (self)); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_gun_component_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgAirGunComponent *self = LRG_AIR_GUN_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_PROFILE:
	{
		const gchar              *name = g_value_get_string (value);
		g_autoptr(LrgShotProfile) known = name != NULL ? lrg_shot_profile_new_preset (name) : NULL;

		if (known == NULL)
		{
			g_warning ("LrgAirGunComponent: no preset is called \"%s\"", name != NULL ? name : "");
			break;
		}
		g_free (self->preset);
		self->preset = g_strdup (name);
		self->stale = TRUE;
		break;
	}
	case PROP_FILE:
		/* read when it is needed: a level makes the name absolute first */
		g_free (self->file);
		self->file = g_value_dup_string (value);
		self->stale = TRUE;
		break;
	case PROP_RANGE:       self->range = g_value_get_double (value); break;
	case PROP_DAMAGE:      self->damage = g_value_get_double (value); break;
	case PROP_SPREAD:      self->spread = g_value_get_double (value); break;
	case PROP_MAX_CASINGS: self->max_casings = g_value_get_uint (value); break;
	case PROP_FLASH:       self->flash = g_value_get_boolean (value); break;
	case PROP_PENETRATES:  self->penetrates = g_value_get_boolean (value); break;
	case PROP_MATERIALS:   self->materials = g_value_get_boolean (value); break;
	case PROP_FIRING:
		if (!g_value_get_boolean (value))
			lrg_air_gun_component_release (self);
		else if (!self->trigger)
			(void) lrg_air_gun_component_fire (self, 0, 0.0);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_gun_component_class_init (LrgAirGunComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);

	object_class->finalize = lrg_air_gun_component_finalize;
	object_class->get_property = lrg_air_gun_component_get_property;
	object_class->set_property = lrg_air_gun_component_set_property;
	component_class->fixed_update = lrg_air_gun_component_fixed_update;
	component_class->world_entered = lrg_air_gun_component_world_entered;
	component_class->world_exited = lrg_air_gun_component_world_exited;

	/**
	 * LrgAirGunComponent:profile:
	 *
	 * A preset of #LrgShotProfile (lrg_shot_profile_list_presets()).
	 *
	 * Since: 0.36
	 */
	properties[PROP_PROFILE] = g_param_spec_string ("profile", NULL, "Preset of the weapon", "pistol-9mm",
	                                                G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirGunComponent:profile-path:
	 *
	 * A data file with a `shot-profile`, instead of a preset.  In a level it
	 * is found like every other file: beside the level or as an asset.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FILE] = g_param_spec_string ("profile-path", NULL, "Data file of the weapon", NULL,
	                                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirGunComponent:range:
	 *
	 * How far bullets fly, in m.
	 *
	 * Since: 0.36
	 */
	properties[PROP_RANGE] = g_param_spec_double ("range", NULL, "How far bullets fly", 1.0, 1e5, 500.0,
	                                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirGunComponent:damage:
	 *
	 * Joules of damage to destructibles for each joule of the bullet; 0 for
	 * none.
	 *
	 * Since: 0.36
	 */
	properties[PROP_DAMAGE] = g_param_spec_double ("damage", NULL, "Damage for the energy of a bullet", 0.0, 1e6, 1.0,
	                                               G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirGunComponent:spread:
	 *
	 * Half angle bullets stray in, in degrees, on top of the weapon's own.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SPREAD] = g_param_spec_double ("spread", NULL, "How far bullets stray", 0.0, 45.0, 0.0,
	                                               G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirGunComponent:max-casings:
	 *
	 * Casings that lie about at most; the oldest go first.  0 for none.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MAX_CASINGS] = g_param_spec_uint ("max-casings", NULL, "Most casings that lie about", 0, 4096, 60,
	                                                  G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirGunComponent:flash:
	 *
	 * Whether the muzzle flashes.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FLASH] = g_param_spec_boolean ("flash", NULL, "Whether the muzzle flashes", TRUE,
	                                               G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirGunComponent:penetrates:
	 *
	 * Whether bullets go through what is thin or soft enough, by
	 * lrg_impact_get_speed_through() and the thickness of the body along the
	 * flight.  Panes (`air-pane3d`) let them through in any case.
	 *
	 * Since: 0.36
	 */
	properties[PROP_PENETRATES] = g_param_spec_boolean ("penetrates", NULL, "Whether bullets go through thin things", FALSE,
	                                                    G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirGunComponent:materials:
	 *
	 * Whether its bullets have to do with what is switched on for a panel
	 * (`failure-panel3d`, #LrgFailureSettings).  Nothing is unless a panel, its level or
	 * its project says so; %FALSE keeps this gun as ever even then.
	 *
	 * Since: 0.38
	 */
	properties[PROP_MATERIALS] = g_param_spec_boolean ("materials", NULL, "Whether its bullets have to do with what is switched on for panels", TRUE,
	                                                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirGunComponent:firing:
	 *
	 * Whether the trigger is held: lrg_air_gun_component_fire() until it is let go,
	 * for scripts, timelines and levels that only know properties.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FIRING] = g_param_spec_boolean ("firing", NULL, "Whether the trigger is held", FALSE,
	                                                G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirGunComponent:rounds:
	 *
	 * Rounds that are left.
	 *
	 * Since: 0.36
	 */
	properties[PROP_ROUNDS] = g_param_spec_uint ("rounds", NULL, "Rounds that are left", 0, G_MAXUINT, 0,
	                                             G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgAirGunComponent::shot:
	 * @gun: the gun
	 * @number: which shot, from 0
	 * @time: when, on the level's fixed clock
	 *
	 * It fired: recoil, animation, score.
	 *
	 * Since: 0.36
	 */
	signals[SIGNAL_SHOT] = g_signal_new ("shot", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                     G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_DOUBLE);

	/**
	 * LrgAirGunComponent::hit:
	 * @gun: the gun
	 * @blow: the bullet and what it hit
	 * @point: (type gpointer): three floats: where
	 * @normal: (type gpointer): three floats: of the surface
	 * @body: the body it hit
	 * @time: when, on the level's fixed clock
	 *
	 * A bullet hit something: decals, dust, blood.
	 *
	 * Since: 0.36
	 */
	signals[SIGNAL_HIT] = g_signal_new ("hit", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                    G_TYPE_NONE, 5, LRG_TYPE_IMPACT | G_SIGNAL_TYPE_STATIC_SCOPE, G_TYPE_POINTER,
	                                    G_TYPE_POINTER, G_TYPE_UINT, G_TYPE_DOUBLE);

	/**
	 * LrgAirGunComponent::smoke:
	 * @gun: the gun
	 * @point: (type gpointer): three floats: the muzzle
	 * @direction: (type gpointer): three floats: the line of fire
	 * @mass: of the gas, in kg (an estimate from the blast)
	 * @temperature: of the gas, in K
	 *
	 * Hot gas leaves the muzzle: for whatever makes smoke.
	 *
	 * Since: 0.36
	 */
	signals[SIGNAL_SMOKE] = g_signal_new ("smoke", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                      G_TYPE_NONE, 4, G_TYPE_POINTER, G_TYPE_POINTER, G_TYPE_DOUBLE, G_TYPE_DOUBLE);

	/**
	 * LrgAirGunComponent::flies:
	 * @gun: the gun
	 * @flight: the bullet, or a fragment of one, as it begins
	 * @from: where from, 3 floats
	 * @length: m to the next thing in its way, or to where it is too slow
	 * @time: when it begins, on lrg_world3d_get_fixed_time()
	 *
	 * One stretch of a flight, while the part `ballistics` is on: for tracers, and for
	 * whoever wants to follow a bullet, which lrg_flight_advance() on a copy does.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_FLIES] = g_signal_new ("flies", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                      G_TYPE_NONE, 4, LRG_TYPE_FLIGHT | G_SIGNAL_TYPE_STATIC_SCOPE, G_TYPE_POINTER, G_TYPE_DOUBLE, G_TYPE_DOUBLE);

	/**
	 * LrgAirGunComponent::glances:
	 * @gun: the gun
	 * @glance: how it went
	 * @point: where, 3 floats
	 * @normal: of the face, 3 floats
	 * @way: it came by, a unit vector, 3 floats: the groove or smear begins at @point and
	 *   goes on along it for #LrgGlance.length
	 * @body: what it glanced off, %G_MAXUINT for a liquid
	 * @time: when, on lrg_world3d_get_fixed_time()
	 *
	 * A bullet glanced off something, while the part `ballistics` is on: for marks,
	 * sparks and splashes.  #LrgAirGunComponent::hit came just before, but for a liquid.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_GLANCES] = g_signal_new ("glances", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                        G_TYPE_NONE, 6, LRG_TYPE_GLANCE | G_SIGNAL_TYPE_STATIC_SCOPE, G_TYPE_POINTER, G_TYPE_POINTER,
	                                        G_TYPE_POINTER, G_TYPE_UINT, G_TYPE_DOUBLE);

	/**
	 * LrgAirGunComponent::goes-off:
	 * @gun: the gun
	 * @point: where, 3 floats
	 * @heat: J that burn there
	 * @blast: J that burst there
	 * @time: when, on lrg_world3d_get_fixed_time()
	 *
	 * An incendiary or an explosive bullet hit something hard.  Its flash is seen, its wave
	 * is that of an `air-charge3d`, and the fire of the level is lit.
	 *
	 * Since: 0.53
	 */
	signals[SIGNAL_GOES_OFF] = g_signal_new ("goes-off", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                         G_TYPE_NONE, 4, G_TYPE_POINTER, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE);

	/**
	 * LrgAirGunComponent::splashes:
	 * @gun: the gun
	 * @point: where, 3 floats
	 * @energy: J it came with
	 * @time: when, on lrg_world3d_get_fixed_time()
	 *
	 * A bullet that is made of parts (#LRG_FIREARM_SYSTEM_PROJECTILES) went into a liquid.
	 *
	 * Since: 0.53
	 */
	signals[SIGNAL_SPLASHES] = g_signal_new ("splashes", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_POINTER,
	                                         G_TYPE_DOUBLE, G_TYPE_DOUBLE);
}

static void
lrg_air_gun_component_init (LrgAirGunComponent *self)
{
	self->materials = TRUE;
	self->preset = g_strdup ("pistol-9mm");
	self->profile = lrg_shot_profile_new ();
	self->rounds = (guint) lrg_shot_profile_get (self->profile, "magazine");
	self->range = 500.0;
	self->damage = 1.0;
	self->max_casings = 60;
	self->flash = TRUE;
	self->rng = lrg_dsp_rng_seed (0x67756e);
	g_queue_init (&self->casings);
}

LrgAirGunComponent *
lrg_air_gun_component_new (const gchar *profile)
{
	return g_object_new (LRG_TYPE_AIR_GUN_COMPONENT, "profile", profile != NULL ? profile : "pistol-9mm", NULL);
}

LrgShotProfile *
lrg_air_gun_component_get_shot_profile (LrgAirGunComponent *self)
{
	g_return_val_if_fail (LRG_IS_AIR_GUN_COMPONENT (self), NULL);
	load_profile (self);
	return self->profile;
}

void
lrg_air_gun_component_set_shot_profile (LrgAirGunComponent *self,
                                        LrgShotProfile     *profile)
{
	g_return_if_fail (LRG_IS_AIR_GUN_COMPONENT (self) && LRG_IS_SHOT_PROFILE (profile));
	g_set_object (&self->profile, profile);
	self->stale = FALSE;
	self->ready = FALSE;
	lrg_air_gun_component_reload (self);
}

gboolean
lrg_air_gun_component_fire (LrgAirGunComponent *self,
                            guint               shots,
                            gdouble             interval)
{
	gdouble fastest;

	g_return_val_if_fail (LRG_IS_AIR_GUN_COMPONENT (self), FALSE);

	load_profile (self);
	if (self->rounds == 0 || _lrg_air_net_is_guest (lrg_component_get_world3d (LRG_COMPONENT (self))))
		return FALSE;
	fastest = 60.0 / lrg_shot_profile_get (self->profile, "rate");
	self->interval = MAX (interval, fastest);
	self->left = shots;
	/* self->next stays: nobody pulls a trigger faster than the action works */
	self->trigger = TRUE;
	return TRUE;
}

void
lrg_air_gun_component_release (LrgAirGunComponent *self)
{
	g_return_if_fail (LRG_IS_AIR_GUN_COMPONENT (self));
	self->trigger = FALSE;
}

void
lrg_air_gun_component_reload (LrgAirGunComponent *self)
{
	g_return_if_fail (LRG_IS_AIR_GUN_COMPONENT (self));
	load_profile (self);
	self->rounds = (guint) lrg_shot_profile_get (self->profile, "magazine");
}

guint
lrg_air_gun_component_get_rounds (LrgAirGunComponent *self)
{
	g_return_val_if_fail (LRG_IS_AIR_GUN_COMPONENT (self), 0);
	load_profile (self);
	return self->rounds;
}

void
_lrg_air_gun_component_get_state (LrgAirGunComponent *self,
                                  AirGunState        *out)
{
	load_profile (self);
	out->rounds = self->rounds;
	out->count = self->count;
	out->first = self->first_shot;
	out->luck = self->rng;
}

void
_lrg_air_gun_component_set_state (LrgAirGunComponent *self,
                                  const AirGunState  *state)
{
	load_profile (self);
	self->trigger = FALSE;
	self->rounds = state->rounds;
	self->count = state->count;
	self->first_shot = state->first;
	self->rng = state->luck;
}

void
_lrg_air_gun_component_set_driven (LrgAirGunComponent *self,
                                   gboolean            driven)
{
	self->driven = driven;
	if (driven)
		self->trigger = FALSE;
}

gboolean
_lrg_air_gun_component_shoot (LrgAirGunComponent *self,
                              const AirGunRound  *round,
                              gdouble             time)
{
	LrgEntity3D                  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgWorld3D                   *world = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	g_autoptr(LrgAirGunComponent) keep = g_object_ref (self);
	g_autoptr(LrgEntity3D)        keep_entity = NULL;
	g_autoptr(LrgWorld3D)         keep_world = NULL;

	if (world == NULL)
		return FALSE;
	keep_entity = g_object_ref (entity);
	keep_world = g_object_ref (world);
	load_profile (self);
	/* sound, blows and holes go by what really comes out */
	lrg_shot_profile_set (self->profile, "bullet-speed", round->speed);
	lrg_shot_profile_set (self->profile, "bullet-mass", round->body.mass * 1e3);
	lrg_shot_profile_set (self->profile, "bullet-diameter", round->body.diameter * 1e3);
	lrg_shot_profile_set (self->profile, "pellets", round->pellets);
	lrg_shot_profile_set (self->profile, "spread", round->spread * 180.0 / G_PI);
	self->round = round;
	{
		g_autoptr(LrgShotProfile) profile = g_object_ref (self->profile);
		/* a suppressor takes from all of the wave: its height, its first spike, its trough */
		static const gchar *const wave[3] = { "blast", "spike", "negative" };
		const gdouble             share = pow (10.0, -0.05 * MAX (round->quiet, 0.0));
		gdouble                   loud[3];
		guint                     k;

		for (k = 0; k < G_N_ELEMENTS (wave); k++)
		{
			loud[k] = lrg_shot_profile_get (profile, wave[k]);
			if (round->quiet > 0.0)
				lrg_shot_profile_set (profile, wave[k], loud[k] * share);
		}
		shoot (self, world, entity, time, round->told);
		if (round->quiet > 0.0)
			for (k = 0; k < G_N_ELEMENTS (wave); k++)
				lrg_shot_profile_set (profile, wave[k], loud[k]);
	}
	self->round = NULL;
	return still_there (self, world, entity);
}

gboolean
_lrg_air_gun_component_fragment (LrgAirGunComponent *self,
                                 const LrgLoad      *load,
                                 gdouble             reach,
                                 const gfloat       *from,
                                 const gfloat       *way,
                                 guint               shooter,
                                 gdouble             time,
                                 gboolean            heard)
{
	LrgEntity3D                  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgWorld3D                   *world = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	g_autoptr(LrgAirGunComponent) keep = g_object_ref (self);
	g_autoptr(LrgEntity3D)        keep_entity = NULL;
	g_autoptr(LrgWorld3D)         keep_world = NULL;

	if (world == NULL)
		return FALSE;
	keep_entity = g_object_ref (entity);
	keep_world = g_object_ref (world);
	load_profile (self);
	lrg_shot_profile_set (self->profile, "bullet-reach", reach);
	(void) fly_balanced (self, world, entity, lrg_air_sound_bus_get (world), rules_anyway (self, world), load, from, way, time, shooter, heard);
	return still_there (self, world, entity);
}

guint
_lrg_air_gun_component_get_flying (LrgAirGunComponent *self,
                                   guint               index,
                                   AirGunFlying       *out)
{
	const guint n = self->flying != NULL ? self->flying->len : 0u;

	if (out != NULL && index < n)
	{
		const Flying *one = &g_array_index (self->flying, Flying, index);

		out->now = one->now;
		out->glows = one->glows;
		memcpy (out->was, one->was, sizeof out->was);
	}
	return n;
}

void
_lrg_air_gun_component_throw (LrgAirGunComponent *self,
                              const AirGunCase   *what)
{
	LrgEntity3D                      *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgWorld3D                       *world = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	g_autoptr(LrgColliderComponent3D) collider = NULL;
	g_autoptr(LrgRigidBodyComponent)  body = NULL;
	Casing                           *casing;
	/* a cylinder stands along Y, a cartridge looks along -Z */
	static const gfloat               across[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat                      middle[3] = { 0.0f, -0.5f * what->length, 0.0f };
	gfloat                            lies[4];
	gfloat                            stands[4];
	gfloat                            turn[4];
	gfloat                            m[16];
	gfloat                            at[3];
	guint                             k;

	if (world == NULL || self->max_casings == 0 || !(what->mass > 0.0f))
		return;
	make_room (self, world);
	lrg_math3d_quat_from_axis_angle (across, (gfloat) (0.5 * G_PI), stands);
	lrg_math3d_quat_from_axis_angle (across, (gfloat) (-0.5 * G_PI), lies);
	lrg_math3d_quat_multiply (what->turn, lies, turn);
	lrg_math3d_quat_to_matrix (what->turn, m);
	for (k = 0; k < 3; k++)
		at[k] = what->at[k] - 0.5f * what->length * m[8 + k];
	casing = g_new0 (Casing, 1);
	casing->entity = lrg_entity3d_new_with_name (what->link ? "Link" : "Casing");
	if (what->link)
	{
		casing->link[0] = 2.0f * what->radius;
		casing->link[1] = what->length;
	}
	lrg_entity3d_set_position (casing->entity, at);
	lrg_entity3d_set_rotation (casing->entity, turn);
	lrg_entity3d_set_position (what->look, middle);
	lrg_entity3d_set_rotation (what->look, stands);
	lrg_entity3d_add_child (casing->entity, what->look);
	collider = lrg_collider_component3d_new (LRG_COLLIDER3D_CYLINDER);
	lrg_collider_component3d_set_radius (collider, what->radius);
	lrg_collider_component3d_set_half_height (collider, 0.5f * what->length);
	body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	lrg_rigid_body_component_set_mass (body, what->mass);
	lrg_rigid_body_component_set_friction (body, 0.55f);
	lrg_rigid_body_component_set_restitution (body, 0.45f);
	lrg_rigid_body_component_set_damping (body, 0.1f, 6.0f);      /* a rough floor and an open mouth: it does not roll far */
	lrg_rigid_body_component_set_ccd (body, TRUE);
	lrg_entity3d_add_component (casing->entity, LRG_COMPONENT (collider));
	lrg_entity3d_add_component (casing->entity, LRG_COMPONENT (body));
	if (what->smokes > 0.0f)
	{
		g_autoptr(LrgEntity3D)      mouth = lrg_entity3d_new_with_name ("Mouth");
		g_autoptr(LrgWispComponent) wisp = lrg_wisp_component_new (what->smokes);
		const gfloat                open[3] = { 0.0f, 0.5f * what->length, 0.0f };

		g_object_set (wisp, "strength", 0.45f, "radius", 0.6f * what->radius, NULL);
		lrg_entity3d_add_component (mouth, LRG_COMPONENT (wisp));
		lrg_entity3d_set_position (mouth, open);
		lrg_entity3d_add_child (casing->entity, mouth);
	}
	lrg_world3d_add_entity (world, casing->entity);
	lrg_rigid_body_component_set_linear_velocity (body, what->velocity);
	lrg_rigid_body_component_set_angular_velocity (body, what->spin);
	g_queue_push_tail (&self->casings, casing);
}

/* all numbers of a bullet in the air, in one order */
#define FLYING_NUMBERS (51u)

static void
list_flying (Flying   *one,
             gdouble **out)
{
	LrgLoad       *load = &one->shot.flight.load;
	gdouble *const list[] = {
		&load->mass, &load->diameter, &load->length, &load->speed, &load->angle, &load->strength, &load->yaw, &load->axis[0], &load->axis[1], &load->axis[2],
		&one->shot.flight.way[0], &one->shot.flight.way[1], &one->shot.flight.way[2], &one->shot.flight.axis[0], &one->shot.flight.axis[1], &one->shot.flight.axis[2],
		&one->shot.flight.momentum[0], &one->shot.flight.momentum[1], &one->shot.flight.momentum[2], &one->shot.time, &one->shot.left, &one->shot.reach,
		&one->body.mass, &one->body.diameter, &one->body.length, &one->body.coefficient, &one->body.tracer, &one->body.burns, &one->body.dark,
		&one->now.position[0], &one->now.position[1], &one->now.position[2], &one->now.velocity[0], &one->now.velocity[1], &one->now.velocity[2],
		&one->now.spin, &one->now.time, &one->now.mass, &one->left, &load->pressure, &load->duration, &load->flux, &load->force,
		&load->hollow, &load->core_mass, &load->core_diameter, &load->core_length, &load->core_strength, &load->core_hardness, &load->heat, &load->blast
	};

	G_STATIC_ASSERT (G_N_ELEMENTS (list) == FLYING_NUMBERS);
	memcpy (out, list, sizeof list);
}

void
_lrg_air_gun_component_save_dice (LrgAirGunComponent *self,
                                  LrgStateBuffer     *buffer)
{
	lrg_state_buffer_write_uint64 (buffer, self->rng);
	lrg_state_buffer_write_uint32 (buffer, self->count);
	lrg_state_buffer_write_uint32 (buffer, self->first_shot);
}

void
_lrg_air_gun_component_load_dice (LrgAirGunComponent *self,
                                  LrgStateBuffer     *buffer)
{
	const guint64 rng = lrg_state_buffer_read_uint64 (buffer);
	const guint32 count = lrg_state_buffer_read_uint32 (buffer);
	const guint32 first = lrg_state_buffer_read_uint32 (buffer);

	if (!lrg_state_buffer_check (buffer, NULL))
		return;
	self->rng = rng;
	self->count = count;
	self->first_shot = first;
}

void
_lrg_air_gun_component_save_flying (LrgAirGunComponent *self,
                                    LrgStateBuffer     *buffer)
{
	const guint n = self->flying != NULL ? self->flying->len : 0u;
	guint       i;
	guint       k;

	_lrg_air_gun_component_save_dice (self, buffer);
	lrg_state_buffer_write_uint32 (buffer, n);
	for (i = 0; i < n; i++)
	{
		Flying   one = g_array_index (self->flying, Flying, i);
		gdouble *numbers[FLYING_NUMBERS];

		list_flying (&one, numbers);
		for (k = 0; k < FLYING_NUMBERS; k++)
			lrg_state_buffer_write_double (buffer, *numbers[k]);
		lrg_state_buffer_write_uint64 (buffer, one.shot.flight.load.seed);
		lrg_state_buffer_write_uint64 (buffer, one.shot.flight.luck);
		lrg_state_buffer_write_uint32 (buffer, one.shot.bounces);
		lrg_state_buffer_write_uint32 (buffer, (guint32) one.shot.flight.load.kind | (guint32) one.shot.flight.load.nose << 8u | (guint32) one.body.curve << 16u |
		                                               (one.shot.whole ? 1u << 24u : 0u) | (one.shot.heard ? 1u << 25u : 0u) | (one.shot.made ? 1u << 26u : 0u));
	}
}

gboolean
_lrg_air_gun_component_load_flying (LrgAirGunComponent *self,
                                    LrgStateBuffer     *buffer)
{
	LrgEntity3D      *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgWorld3D       *world = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	g_autoptr(GArray) flying = g_array_new (FALSE, FALSE, sizeof (Flying));
	const guint64     rng = lrg_state_buffer_read_uint64 (buffer);
	const guint32     count = lrg_state_buffer_read_uint32 (buffer);
	const guint32     first = lrg_state_buffer_read_uint32 (buffer);
	const guint32     n = lrg_state_buffer_read_uint32 (buffer);
	guint             i;
	guint             k;

	if (n > MOST_FLYING)
		return FALSE;
	for (i = 0; i < n; i++)
	{
		Flying   one;
		gdouble *numbers[FLYING_NUMBERS];
		guint32  kinds;

		memset (&one, 0, sizeof one);
		list_flying (&one, numbers);
		for (k = 0; k < FLYING_NUMBERS; k++)
		{
			*numbers[k] = lrg_state_buffer_read_double (buffer);
			if (!(fabs (*numbers[k]) <= 1e12))
				return FALSE;
		}
		one.shot.flight.load.seed = lrg_state_buffer_read_uint64 (buffer);
		one.shot.flight.luck = lrg_state_buffer_read_uint64 (buffer);
		one.shot.bounces = lrg_state_buffer_read_uint32 (buffer);
		kinds = lrg_state_buffer_read_uint32 (buffer);
		if ((kinds & 0xffu) > (guint32) LRG_LOAD_SQUEEZE || (kinds >> 8u & 0xffu) > (guint32) LRG_LOAD_NOSE_POINTED ||
		    (kinds >> 16u & 0xffu) > (guint32) LRG_DRAG_CURVE_ROUGH || !(one.body.mass > 0.0) || !(one.body.diameter > 0.0) || !(one.now.mass > 0.0))
			return FALSE;
		one.shot.flight.load.kind = (LrgLoadKind) (kinds & 0xffu);
		one.shot.flight.load.nose = (LrgLoadNose) (kinds >> 8u & 0xffu);
		one.body.curve = (LrgDragCurve) (kinds >> 16u & 0xffu);
		one.shot.whole = (kinds & 1u << 24u) != 0;
		one.shot.heard = (kinds & 1u << 25u) != 0;
		one.shot.made = (kinds & 1u << 26u) != 0;
		/* one that has just left the muzzle does not meet who fired it, after going back neither */
		one.shooter = world != NULL && one.now.time <= 0.0 ? own_body (world, entity) : G_MAXUINT;
		for (k = 0; k < 3; k++)
			one.was[k] = one.shot.from[k] = (gfloat) one.now.position[k];
		g_array_append_val (flying, one);
	}
	if (!lrg_state_buffer_check (buffer, NULL))
		return FALSE;
	self->rng = rng;
	self->count = count;
	self->first_shot = first;
	g_clear_pointer (&self->flying, g_array_unref);
	self->flying = g_steal_pointer (&flying);
	return TRUE;
}
