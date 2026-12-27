/* lrg-shock-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Somebody in the wiring of a level.  The body is a star in its circuit: a node in the
 * chest, and from there one resistor for each limb to what it touches.  An LrgElectricComponent
 * calls this around each of its steps, and keeps its state in its own.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../destruction/lrg-damage-event.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../substance/lrg-wound-component.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-electric-part-private.h"
#include "lrg-shock-component-private.h"

#define N_LIMBS     3u
#define STEP_LOW    0.35        /* m: what is lower is stepped on, not grasped */
#define STRIDE      0.7         /* m between the feet of somebody who walks: guess */
#define LEAST_CASE  10.0        /* V on a casing before it is of interest */
#define WET_SHOES   0.05        /* of what dry ones resist: guess */
#define CHANGED     0.02
#define TELL_EVERY  0.5         /* s between two events for a shock that goes on */

typedef enum
{
	TOUCH_NONE,
	TOUCH_METAL,
	TOUCH_GROUND,
	TOUCH_WATER
} TouchKind;

typedef struct
{
	guint32 kind;
	guint   node;               /* of what is touched */
	guint   part;               /* in the circuit: a resistor, for water a source too */
	guint   middle;             /* the node between those two */
	guint   source;
	guint   pool;
	gdouble ohms;               /* as the circuit has it */
	gdouble besides;            /* shoes, ground, water: what is not the body */
} Touch;

typedef struct
{
	guint32 id;                 /* of a part in the wiring, 0 for none */
	guint32 outlet;
	guint32 conductor;
} Grip;

struct _LrgShockState
{
	guint    body;              /* node; 0: nothing is touched */
	Touch    touch[N_LIMBS];
	Grip     grip[N_LIMBS];
	guint    pool;              /* in which it stands, G_MAXUINT for none */
	gfloat   low[2][3];         /* the places in it that lie furthest apart */
	guint32  way;               /* the path between these */
	gdouble  volts;             /* across the body in the last step */
	gdouble  wetness;
	guint    told;              /* the zone that was told of */
	gdouble  told_joules;
	gdouble  wait;
	LrgShock shock;
};

struct _LrgShockComponent
{
	LrgComponent parent_instance;

	LrgWiring    *wiring;       /* weak: which has parts of it */
	LrgShockState now;
	gfloat        height;
	gfloat        radius;
	gfloat        shoes;
	gfloat        wetness;
	gfloat        share;
	gfloat        resilience;
	gboolean      touches;
	gchar        *save_id;
};

static void lrg_shock_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgShockComponent, lrg_shock_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_shock_component_saveable_init))

enum
{
	PROP_0,
	PROP_HEIGHT,
	PROP_RADIUS,
	PROP_SHOES,
	PROP_WETNESS,
	PROP_SHARE,
	PROP_RESILIENCE,
	PROP_TOUCHES,
	N_PROPS
};

enum
{
	SIGNAL_SHOCKED,
	SIGNAL_FELL,
	SIGNAL_HURT,
	N_SIGNALS
};

static GParamSpec *props[N_PROPS];
static guint signals[N_SIGNALS];

GType
lrg_shock_limb_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SHOCK_LIMB_LEFT_HAND, "LRG_SHOCK_LIMB_LEFT_HAND", "left-hand" },
			{ LRG_SHOCK_LIMB_RIGHT_HAND, "LRG_SHOCK_LIMB_RIGHT_HAND", "right-hand" },
			{ LRG_SHOCK_LIMB_FEET, "LRG_SHOCK_LIMB_FEET", "feet" },
			{ 0, NULL, NULL }
		};
		GType registered = g_enum_register_static ("LrgShockLimb", values);

		g_once_init_leave (&type, registered);
	}
	return type;
}

/* ==========================================================================
 * In the circuit
 * ========================================================================== */

/* Takes the body out of the circuit; its grips and its hurts stay. */
static void
take_out (LrgShockState *now,
          LrgWiring     *wiring)
{
	LrgCircuit *circuit = lrg_wiring_get_circuit (wiring);
	guint       i;

	for (i = 0; i < N_LIMBS; i++)
		if (now->touch[i].middle != 0)
			(void) lrg_circuit_remove_node (circuit, now->touch[i].middle);
	if (now->body != 0)
		(void) lrg_circuit_remove_node (circuit, now->body);
	now->body = 0;
	memset (now->touch, 0, sizeof now->touch);
	now->pool = G_MAXUINT;
}

void
_lrg_shock_component_release (LrgShockComponent *self,
                              LrgWiring         *wiring)
{
	if (self->wiring == NULL || (wiring != NULL && self->wiring != wiring))
		return;
	take_out (&self->now, self->wiring);
	self->now.volts = 0.0;
	g_clear_weak_pointer (&self->wiring);
}

/* What the body itself has between the chest and one limb. */
static gdouble
limb_ohms (LrgShockComponent *self,
           guint              limb)
{
	const gdouble whole = lrg_shock_get_body_ohms (self->now.volts, self->now.wetness, (gdouble) self->share);

	/* the figure is for two hands or a hand and a foot; there are two feet */
	return whole * (limb == LRG_SHOCK_LIMB_FEET ? 0.25 : 0.5);
}

/* ==========================================================================
 * What it touches
 * ========================================================================== */

typedef struct
{
	Touch   touch;
	gdouble volts;
} Find;

static void
offer (LrgShockComponent *self,
       Find              *found,
       LrgCircuit        *circuit,
       guint              limb,
       guint              node)
{
	const gdouble volts = fabs (lrg_circuit_get_volts (circuit, node, LRG_CIRCUIT_EARTH));

	if (node == 0 || (found[limb].touch.kind == TOUCH_METAL && found[limb].volts >= volts))
		return;
	memset (&found[limb].touch, 0, sizeof found[limb].touch);
	found[limb].touch.kind = TOUCH_METAL;
	found[limb].touch.node = node;
	found[limb].touch.besides = limb == LRG_SHOCK_LIMB_FEET ? (gdouble) self->shoes * (self->now.wetness > 0.5 ? WET_SHOES : 1.0) : 0.0;
	found[limb].volts = volts;
}

/* With what it touches something there. */
static guint
which_limb (LrgEntity3D  *entity,
            const gfloat *low,
            const gfloat *at)
{
	gfloat local[3];

	if (at[1] - low[1] < (gfloat) STEP_LOW)
		return LRG_SHOCK_LIMB_FEET;
	lrg_entity3d_inverse_transform_point (entity, at, local);
	/* somebody looks along -z, so the left hand is at -x */
	return local[0] < 0.0f ? LRG_SHOCK_LIMB_LEFT_HAND : LRG_SHOCK_LIMB_RIGHT_HAND;
}

/* All bare or live metal that is in reach. */
static void
find_metal (LrgShockComponent *self,
            LrgWiring         *wiring,
            GPtrArray         *parts,
            const gfloat      *low,
            Find              *found)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgCircuit   *circuit = lrg_wiring_get_circuit (wiring);
	const gfloat  high = low[1] + self->height;
	const gdouble reach = (gdouble) self->radius;
	guint         i;

	for (i = 0; i < parts->len; i++)
	{
		LrgElectricPartComponent *part = g_ptr_array_index (parts, i);
		const guint               id = lrg_electric_part_component_get_id (part);
		LrgWiringReading          reading;
		LrgWiringPart             what;
		gfloat                    at[3];
		gdouble                   share;
		guint                     side;
		gboolean                  cut;

		if (lrg_component_get_entity (LRG_COMPONENT (part)) == entity || !lrg_wiring_read (wiring, id, &reading) || !lrg_wiring_get (wiring, id, &what))
			continue;
		if (!LRG_IS_WIRE_COMPONENT (part))
		{
			gdouble x;
			gdouble y;
			gdouble z;

			/* a casing that has come alive */
			if (!(fabs (reading.casing) >= LEAST_CASE))
				continue;
			lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (part)), at);
			x = (gdouble) at[0] - (gdouble) low[0];
			y = (gdouble) at[1] - (gdouble) CLAMP (at[1], low[1], high);
			z = (gdouble) at[2] - (gdouble) low[2];
			if (sqrt (x * x + y * y + z * z) <= reach + 0.3)
				offer (self, found, circuit, which_limb (entity, low, at), lrg_wiring_get_node (wiring, id, FALSE, 2));
			continue;
		}
		cut = (reading.harm & LRG_WIRING_HARM_CUT) != 0;
		/* a bare wire anywhere on its way */
		if ((what.insulation == NULL || *what.insulation == '\0') &&
		    _lrg_wire_get_near (LRG_WIRE_COMPONENT (part), low, high, at, &share) <= reach)
			offer (self, found, circuit, which_limb (entity, low, at),
			       cut ? lrg_wiring_get_end (wiring, id, share > reading.where, 0) : lrg_wiring_get_node (wiring, id, FALSE, 0));
		if (!cut)
			continue;
		for (side = 0; side < 2; side++)
			if (lrg_wire_component_get_end (LRG_WIRE_COMPONENT (part), side == 1, at))
			{
				const gdouble x = (gdouble) at[0] - (gdouble) low[0];
				const gdouble y = (gdouble) at[1] - (gdouble) CLAMP (at[1], low[1], high);
				const gdouble z = (gdouble) at[2] - (gdouble) low[2];

				if (sqrt (x * x + y * y + z * z) <= reach)
					offer (self, found, circuit, which_limb (entity, low, at), lrg_wiring_get_end (wiring, id, side == 1, 0));
			}
	}
}

/* Where in the water the most volts are across it: up along the body, or from foot to foot
 * towards where the current comes from. */
static void
find_field (LrgShockComponent *self,
            LrgElectricLeaks  *leaks,
            LrgWorld3D        *world,
            const gfloat      *low)
{
	LrgShockState *now = &self->now;
	gfloat         aim[3];
	gfloat         pair[2][2][3];
	gdouble        volts[2];
	gdouble        far;
	guint          k;

	for (k = 0; k < 2; k++)
	{
		memcpy (pair[0][k], low, sizeof pair[0][k]);
		memcpy (pair[1][k], low, sizeof pair[1][k]);
	}
	/* as high as it is under water */
	for (k = 8; k > 0; k--)
	{
		pair[0][1][1] = low[1] + self->height * (gfloat) k / 8.0f;
		if (_lrg_electric_leaks_find (leaks, world, pair[0][1]) == now->pool)
			break;
	}
	if (k == 0)
		pair[0][1][1] = low[1];
	if (_lrg_electric_leaks_aim (leaks, now->pool, low, aim))
	{
		const gfloat x = aim[0] - low[0];
		const gfloat z = aim[2] - low[2];
		const gfloat stride = (gfloat) STRIDE * self->height / 1.75f;

		far = sqrt ((gdouble) (x * x + z * z));
		if (far > 1e-3)
			for (k = 0; k < 2; k++)
			{
				const gfloat s = (k == 0 ? -0.5f : 0.5f) * stride / (gfloat) far;

				pair[1][k][0] += s * x;
				pair[1][k][2] += s * z;
			}
	}
	for (k = 0; k < 2; k++)
		volts[k] = fabs (_lrg_electric_leaks_get_volts (leaks, now->pool, pair[k][0]) - _lrg_electric_leaks_get_volts (leaks, now->pool, pair[k][1]));
	/* what goes from foot to foot hardly meets the heart, but who swims lies in it */
	{
		const gboolean swims = pair[0][1][1] - low[1] > 0.7f * self->height;
		const guint    level = swims ? LRG_SHOCK_PATH_HANDS_TO_FEET : LRG_SHOCK_PATH_FOOT_TO_FOOT;
		const guint    best = volts[1] * lrg_shock_path_get_factor ((LrgShockPath) level) > volts[0] ? 1 : 0;

		memcpy (now->low, pair[best], sizeof now->low);
		now->way = best ? level : LRG_SHOCK_PATH_HANDS_TO_FEET;
	}
}

void
_lrg_shock_component_look (LrgShockComponent *self,
                           LrgWiring         *wiring,
                           LrgElectricLeaks  *leaks,
                           LrgWorld3D        *world,
                           GPtrArray         *parts,
                           gdouble            soil)
{
	LrgShockState *now = &self->now;
	LrgCircuit    *circuit = lrg_wiring_get_circuit (wiring);
	LrgEntity3D   *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	Find           found[N_LIMBS];
	gfloat         low[3];
	gboolean       same = TRUE;
	gboolean       any = FALSE;
	guint          i;

	if (self->wiring != wiring)
	{
		_lrg_shock_component_release (self, NULL);
		g_set_weak_pointer (&self->wiring, wiring);
	}
	memset (found, 0, sizeof found);
	lrg_entity3d_get_world_position (entity, low);
	{
		/* a little above the ground, or a floor of the grid is not reached */
		const gfloat foot[3] = { low[0], low[1] + 0.02f, low[2] };

		now->pool = _lrg_electric_leaks_find (leaks, world, foot);
		now->wetness = now->pool != G_MAXUINT ? 1.0 : (gdouble) self->wetness;
		if (now->pool != G_MAXUINT)
			find_field (self, leaks, world, foot);
	}
	if (self->touches)
		find_metal (self, wiring, parts, low, found);
	for (i = 0; i < N_LIMBS; i++)
	{
		const Grip *grip = &now->grip[i];
		const guint node = grip->id != 0 ? lrg_wiring_get_node (wiring, grip->id, grip->outlet != 0, grip->conductor) : 0;

		if (node != 0)
		{
			found[i].touch.kind = TOUCH_NONE;
			offer (self, found, circuit, i, node);
		}
		/* a hand that cannot open keeps what it has */
		else if (now->shock.held && i != LRG_SHOCK_LIMB_FEET && now->touch[i].kind == TOUCH_METAL && found[i].touch.kind == TOUCH_NONE &&
		         lrg_circuit_has_node (circuit, now->touch[i].node))
			offer (self, found, circuit, i, now->touch[i].node);
		any = any || found[i].touch.kind == TOUCH_METAL;
	}
	/* it stands on something, when there is anything to it */
	if (any && found[LRG_SHOCK_LIMB_FEET].touch.kind == TOUCH_NONE)
	{
		Touch *feet = &found[LRG_SHOCK_LIMB_FEET].touch;

		if (now->pool != G_MAXUINT)
		{
			feet->kind = TOUCH_WATER;
			feet->pool = now->pool;
			feet->node = _lrg_electric_leaks_get_node (leaks, now->pool);
			feet->besides = 10.0;       /* wet skin in water: next to nothing */
		}
		else
		{
			/* two feet of 8 cm on the ground, IEEE 80: 1.5 times its ohm metres */
			feet->kind = TOUCH_GROUND;
			feet->node = LRG_CIRCUIT_EARTH;
			feet->besides = 1.5 * soil + (gdouble) self->shoes * (now->wetness > 0.5 ? WET_SHOES : 1.0);
		}
	}
	if (!any)
	{
		const guint pool = now->pool;

		if (now->body != 0)
			take_out (now, wiring);
		now->pool = pool;
		return;
	}
	same = now->body != 0 && lrg_circuit_has_node (circuit, now->body);
	for (i = 0; i < N_LIMBS && same; i++)
	{
		LrgCircuitPart part;

		same = now->touch[i].kind == found[i].touch.kind && now->touch[i].node == found[i].touch.node &&
		       (found[i].touch.kind == TOUCH_NONE || lrg_circuit_get (circuit, now->touch[i].part, &part));
	}
	if (same)
	{
		for (i = 0; i < N_LIMBS; i++)
		{
			now->touch[i].besides = found[i].touch.besides;
			now->touch[i].pool = found[i].touch.pool;
		}
		return;
	}
	{
		const guint pool = now->pool;

		take_out (now, wiring);
		now->pool = pool;
	}
	now->body = lrg_circuit_add_node (circuit);
	if (now->body == 0)
		return;
	for (i = 0; i < N_LIMBS; i++)
	{
		Touch *touch = &now->touch[i];

		*touch = found[i].touch;
		if (touch->kind == TOUCH_NONE)
			continue;
		touch->ohms = limb_ohms (self, i) + touch->besides;
		if (touch->kind == TOUCH_WATER)
		{
			/* where it stands the water has other volts than the pool as a whole */
			touch->middle = lrg_circuit_add_node (circuit);
			touch->source = lrg_circuit_add_source (circuit, touch->middle, touch->node, 0.0, 1.0, lrg_circuit_get_hertz (circuit, touch->node));
		}
		touch->part = lrg_circuit_add_resistor (circuit, touch->middle != 0 ? touch->middle : touch->node, now->body, touch->ohms);
	}
}

void
_lrg_shock_component_prepare (LrgShockComponent *self,
                              LrgWiring         *wiring,
                              LrgElectricLeaks  *leaks)
{
	LrgShockState *now = &self->now;
	LrgCircuit    *circuit = lrg_wiring_get_circuit (wiring);
	guint          i;

	if (self->wiring != wiring || now->body == 0)
		return;
	for (i = 0; i < N_LIMBS; i++)
	{
		Touch        *touch = &now->touch[i];
		const gdouble ohms = limb_ohms (self, i) + touch->besides;

		if (touch->kind == TOUCH_NONE)
			continue;
		if (fabs (ohms - touch->ohms) > CHANGED * touch->ohms && lrg_circuit_set_ohms (circuit, touch->part, ohms))
			touch->ohms = ohms;
		if (touch->kind == TOUCH_WATER)
			(void) lrg_circuit_set_volts (circuit, touch->source, _lrg_electric_leaks_get_volts (leaks, touch->pool, now->low[0]));
	}
}

/* ==========================================================================
 * What it does
 * ========================================================================== */

/* The way through the body by what each limb carries. */
static LrgShockPath
path_of (const gdouble *amps,
         gdouble        whole)
{
	const gdouble left = fabs (amps[LRG_SHOCK_LIMB_LEFT_HAND]);
	const gdouble right = fabs (amps[LRG_SHOCK_LIMB_RIGHT_HAND]);

	if (fabs (amps[LRG_SHOCK_LIMB_FEET]) < 0.5 * whole)
		return LRG_SHOCK_PATH_HAND_TO_HAND;
	if (left > 0.25 * whole && right > 0.25 * whole)
		return LRG_SHOCK_PATH_HANDS_TO_FEET;
	return left >= right ? LRG_SHOCK_PATH_LEFT_HAND_TO_FEET : LRG_SHOCK_PATH_RIGHT_HAND_TO_FEET;
}

static void
tell_hurt (LrgShockComponent *self)
{
	LrgShockState             *now = &self->now;
	LrgEntity3D               *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	g_autoptr(LrgDamageEvent)  event = lrg_damage_event_new (LRG_DAMAGE_KIND_IMPACT, LRG_DAMAGE_TYPE_ELECTRIC);
	gfloat                     at[3] = { 0.0f, 0.0f, 0.0f };

	if (entity != NULL)
		lrg_entity3d_get_world_position (entity, at);
	event->position[0] = (gdouble) at[0];
	event->position[1] = (gdouble) at[1] + 0.7 * (gdouble) self->height;
	event->position[2] = (gdouble) at[2];
	event->radius = (gdouble) self->radius;
	event->energy = now->shock.joules - now->told_joules;
	now->told_joules = now->shock.joules;
	now->wait = TELL_EVERY;
	g_signal_emit (self, signals[SIGNAL_HURT], 0, event);
}

void
_lrg_shock_component_finish (LrgShockComponent *self,
                             LrgWiring         *wiring,
                             LrgElectricLeaks  *leaks,
                             gdouble            step)
{
	LrgShockState *now = &self->now;
	LrgCircuit    *circuit = lrg_wiring_get_circuit (wiring);
	LrgEntity3D   *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent  *wounds;
	LrgShockPath   path = LRG_SHOCK_PATH_HAND_TO_HAND;
	gdouble        amps[N_LIMBS] = { 0.0, 0.0, 0.0 };
	gdouble        whole = 0.0;
	gdouble        volts = 0.0;
	gboolean       fell;
	guint          i;

	if (self->wiring != wiring)
		return;
	for (i = 0; i < N_LIMBS && now->body != 0; i++)
	{
		LrgCircuitReading reading;

		if (now->touch[i].kind != TOUCH_NONE && lrg_circuit_read (circuit, now->touch[i].part, &reading))
			amps[i] = reading.amps;
		whole += 0.5 * fabs (amps[i]);
	}
	if (whole > 0.0)
	{
		path = path_of (amps, whole);
		volts = whole * lrg_shock_get_body_ohms (now->volts, now->wetness, (gdouble) self->share);
	}
	if (now->pool != G_MAXUINT)
	{
		/* and what goes through the body besides the water around it */
		const gdouble across = fabs (_lrg_electric_leaks_get_volts (leaks, now->pool, now->low[0]) - _lrg_electric_leaks_get_volts (leaks, now->pool, now->low[1]));
		const gdouble through = across / lrg_shock_get_body_ohms (across, 1.0, (gdouble) self->share);

		if (through * lrg_shock_path_get_factor ((LrgShockPath) now->way) > whole * lrg_shock_path_get_factor (path))
		{
			whole = through;
			path = (LrgShockPath) now->way;
			volts = across;
		}
	}
	now->volts = volts;
	fell = lrg_shock_step (&now->shock, whole, volts, path, (gdouble) self->resilience, step);
	now->wait = MAX (now->wait - step, 0.0);
	wounds = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_WOUND_COMPONENT) : NULL;
	if (wounds != NULL)
		lrg_bleeding_set_beating (lrg_wound_component_get_bleeding (LRG_WOUND_COMPONENT (wounds)), !now->shock.fibrillating);
	/* from here on anybody may do anything */
	if (now->shock.zone > now->told)
	{
		now->told = now->shock.zone;
		if (now->told >= 2)
			g_signal_emit (self, signals[SIGNAL_SHOCKED], 0, now->told);
	}
	else if (now->shock.zone == 0 && now->shock.seconds <= 0.0)
		now->told = 0;
	if (fell)
		g_signal_emit (self, signals[SIGNAL_FELL], 0);
	/* what cramps hurts */
	if (now->shock.zone >= 3 && now->wait <= 0.0)
		tell_hurt (self);
}

/* ==========================================================================
 * State
 * ========================================================================== */

void
_lrg_shock_component_save (LrgShockComponent *self,
                           LrgStateBuffer    *buffer)
{
	const LrgShockState *now = &self->now;
	guint                i;
	guint                k;

	lrg_state_buffer_write_uint32 (buffer, now->body);
	for (i = 0; i < N_LIMBS; i++)
	{
		const Touch *touch = &now->touch[i];

		lrg_state_buffer_write_uint32 (buffer, touch->kind);
		lrg_state_buffer_write_uint32 (buffer, touch->node);
		lrg_state_buffer_write_uint32 (buffer, touch->part);
		lrg_state_buffer_write_uint32 (buffer, touch->middle);
		lrg_state_buffer_write_uint32 (buffer, touch->source);
		lrg_state_buffer_write_uint32 (buffer, touch->pool);
		lrg_state_buffer_write_double (buffer, touch->ohms);
		lrg_state_buffer_write_double (buffer, touch->besides);
		lrg_state_buffer_write_uint32 (buffer, now->grip[i].id);
		lrg_state_buffer_write_uint32 (buffer, now->grip[i].outlet);
		lrg_state_buffer_write_uint32 (buffer, now->grip[i].conductor);
	}
	lrg_state_buffer_write_uint32 (buffer, now->pool);
	for (i = 0; i < 2; i++)
		for (k = 0; k < 3; k++)
			lrg_state_buffer_write_float (buffer, now->low[i][k]);
	lrg_state_buffer_write_uint32 (buffer, now->way);
	lrg_state_buffer_write_double (buffer, now->volts);
	lrg_state_buffer_write_double (buffer, now->wetness);
	lrg_state_buffer_write_uint32 (buffer, now->told);
	lrg_state_buffer_write_double (buffer, now->told_joules);
	lrg_state_buffer_write_double (buffer, now->wait);
	lrg_state_buffer_write_double (buffer, now->shock.amps);
	lrg_state_buffer_write_double (buffer, now->shock.seconds);
	lrg_state_buffer_write_double (buffer, now->shock.square);
	lrg_state_buffer_write_double (buffer, now->shock.pause);
	lrg_state_buffer_write_uint32 (buffer, now->shock.zone);
	lrg_state_buffer_write_uint32 (buffer, now->shock.worst);
	lrg_state_buffer_write_boolean (buffer, now->shock.held);
	lrg_state_buffer_write_double (buffer, now->shock.breathless);
	lrg_state_buffer_write_boolean (buffer, now->shock.fibrillating);
	lrg_state_buffer_write_double (buffer, now->shock.lost);
	lrg_state_buffer_write_double (buffer, now->shock.joules);
}

/* Whether what was read can be a body. */
static gboolean
is_shock (const LrgShock *shock)
{
	const gdouble numbers[] = { shock->amps, shock->seconds, shock->square, shock->pause, shock->breathless, shock->lost, shock->joules };
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
		if (!isfinite (numbers[i]) || numbers[i] < 0.0)
			return FALSE;
	return shock->zone <= 4 && shock->worst <= 4;
}

LrgShockState *
_lrg_shock_state_load (LrgStateBuffer *buffer)
{
	LrgShockState *now = g_new0 (LrgShockState, 1);
	gboolean       good = TRUE;
	guint          i;
	guint          k;

	now->body = lrg_state_buffer_read_uint32 (buffer);
	for (i = 0; i < N_LIMBS; i++)
	{
		Touch *touch = &now->touch[i];

		touch->kind = lrg_state_buffer_read_uint32 (buffer);
		touch->node = lrg_state_buffer_read_uint32 (buffer);
		touch->part = lrg_state_buffer_read_uint32 (buffer);
		touch->middle = lrg_state_buffer_read_uint32 (buffer);
		touch->source = lrg_state_buffer_read_uint32 (buffer);
		touch->pool = lrg_state_buffer_read_uint32 (buffer);
		touch->ohms = lrg_state_buffer_read_double (buffer);
		touch->besides = lrg_state_buffer_read_double (buffer);
		now->grip[i].id = lrg_state_buffer_read_uint32 (buffer);
		now->grip[i].outlet = lrg_state_buffer_read_uint32 (buffer);
		now->grip[i].conductor = lrg_state_buffer_read_uint32 (buffer);
		good = good && touch->kind <= TOUCH_WATER && isfinite (touch->ohms) && touch->ohms >= 0.0 && isfinite (touch->besides) && touch->besides >= 0.0 &&
		       now->grip[i].conductor < 3;
	}
	now->pool = lrg_state_buffer_read_uint32 (buffer);
	for (i = 0; i < 2; i++)
		for (k = 0; k < 3; k++)
		{
			now->low[i][k] = lrg_state_buffer_read_float (buffer);
			good = good && isfinite (now->low[i][k]);
		}
	now->way = lrg_state_buffer_read_uint32 (buffer);
	now->volts = lrg_state_buffer_read_double (buffer);
	now->wetness = lrg_state_buffer_read_double (buffer);
	now->told = lrg_state_buffer_read_uint32 (buffer);
	now->told_joules = lrg_state_buffer_read_double (buffer);
	now->wait = lrg_state_buffer_read_double (buffer);
	now->shock.amps = lrg_state_buffer_read_double (buffer);
	now->shock.seconds = lrg_state_buffer_read_double (buffer);
	now->shock.square = lrg_state_buffer_read_double (buffer);
	now->shock.pause = lrg_state_buffer_read_double (buffer);
	now->shock.zone = lrg_state_buffer_read_uint32 (buffer);
	now->shock.worst = lrg_state_buffer_read_uint32 (buffer);
	now->shock.held = lrg_state_buffer_read_boolean (buffer);
	now->shock.breathless = lrg_state_buffer_read_double (buffer);
	now->shock.fibrillating = lrg_state_buffer_read_boolean (buffer);
	now->shock.lost = lrg_state_buffer_read_double (buffer);
	now->shock.joules = lrg_state_buffer_read_double (buffer);
	if (good && lrg_state_buffer_check (buffer, NULL) && is_shock (&now->shock) && isfinite (now->volts) && isfinite (now->wetness) &&
	    isfinite (now->told_joules) && isfinite (now->wait) && now->told <= 4)
		return now;
	g_free (now);
	return NULL;
}

void
_lrg_shock_state_free (LrgShockState *state)
{
	g_free (state);
}

void
_lrg_shock_component_take (LrgShockComponent   *self,
                           const LrgShockState *state,
                           LrgWiring           *wiring)
{
	/* what it had in the circuit went with the circuit's own state */
	if (state != NULL)
		self->now = *state;
	else
	{
		memset (&self->now, 0, sizeof self->now);
		self->now.pool = G_MAXUINT;
	}
	g_set_weak_pointer (&self->wiring, wiring);
}

static const gchar *
lrg_shock_component_get_save_id (LrgSaveable *saveable)
{
	LrgShockComponent *self = LRG_SHOCK_COMPONENT (saveable);
	LrgEntity3D       *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "shock";
	g_free (self->save_id);
	self->save_id = g_strconcat ("shock-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_shock_component_save (LrgSaveable     *saveable,
                          LrgSaveContext  *context,
                          GError         **error)
{
	const LrgShock *shock = &LRG_SHOCK_COMPONENT (saveable)->now.shock;

	(void) error;
	lrg_save_context_write_uint (context, "worst", shock->worst);
	lrg_save_context_write_boolean (context, "fibrillating", shock->fibrillating);
	lrg_save_context_write_double (context, "lost", shock->lost);
	lrg_save_context_write_double (context, "breathless", shock->breathless);
	lrg_save_context_write_double (context, "joules", shock->joules);
	return TRUE;
}

static gboolean
lrg_shock_component_load (LrgSaveable     *saveable,
                          LrgSaveContext  *context,
                          GError         **error)
{
	LrgShockComponent *self = LRG_SHOCK_COMPONENT (saveable);
	LrgShock           shock = { 0 };

	(void) error;
	shock.worst = MIN ((guint) lrg_save_context_read_uint (context, "worst", 0), 4u);
	shock.fibrillating = lrg_save_context_read_boolean (context, "fibrillating", FALSE);
	shock.lost = lrg_save_context_read_double (context, "lost", 0.0);
	shock.breathless = lrg_save_context_read_double (context, "breathless", 0.0);
	shock.joules = lrg_save_context_read_double (context, "joules", 0.0);
	if (!is_shock (&shock))
		return TRUE;            /* damaged: as it is */
	self->now.shock = shock;
	self->now.told = 0;
	self->now.told_joules = shock.joules;
	return TRUE;
}

static void
lrg_shock_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_shock_component_get_save_id;
	iface->save = lrg_shock_component_save;
	iface->load = lrg_shock_component_load;
}

/* ==========================================================================
 * Public
 * ========================================================================== */

const LrgShock *
lrg_shock_component_get_shock (LrgShockComponent *self)
{
	g_return_val_if_fail (LRG_IS_SHOCK_COMPONENT (self), NULL);
	return &self->now.shock;
}

gboolean
lrg_shock_component_touch (LrgShockComponent        *self,
                           LrgShockLimb              limb,
                           LrgElectricPartComponent *part,
                           gboolean                  outlet,
                           guint                     conductor)
{
	LrgWiring *wiring;
	guint      id;

	g_return_val_if_fail (LRG_IS_SHOCK_COMPONENT (self), FALSE);
	g_return_val_if_fail (LRG_IS_ELECTRIC_PART_COMPONENT (part), FALSE);
	g_return_val_if_fail ((guint) limb < N_LIMBS, FALSE);

	wiring = lrg_electric_part_component_get_wiring (part);
	id = lrg_electric_part_component_get_id (part);
	if (wiring == NULL || conductor > 2 || lrg_wiring_get_node (wiring, id, outlet, conductor) == 0)
		return FALSE;
	self->now.grip[limb].id = id;
	self->now.grip[limb].outlet = outlet != FALSE;
	self->now.grip[limb].conductor = conductor;
	return TRUE;
}

gboolean
lrg_shock_component_let_go (LrgShockComponent *self,
                            LrgShockLimb       limb)
{
	g_return_val_if_fail (LRG_IS_SHOCK_COMPONENT (self), FALSE);
	g_return_val_if_fail ((guint) limb < N_LIMBS, FALSE);

	if (self->now.shock.held && limb != LRG_SHOCK_LIMB_FEET && self->now.touch[limb].kind == TOUCH_METAL)
		return FALSE;
	memset (&self->now.grip[limb], 0, sizeof self->now.grip[limb]);
	return TRUE;
}

gboolean
lrg_shock_component_is_touching (LrgShockComponent *self,
                                 LrgShockLimb       limb)
{
	g_return_val_if_fail (LRG_IS_SHOCK_COMPONENT (self), FALSE);
	return (guint) limb < N_LIMBS && self->now.touch[limb].kind == TOUCH_METAL;
}

void
lrg_shock_component_revive (LrgShockComponent *self)
{
	g_return_if_fail (LRG_IS_SHOCK_COMPONENT (self));
	lrg_shock_revive (&self->now.shock);
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_shock_component_world_exited (LrgComponent *component,
                                  LrgWorld3D   *world)
{
	(void) world;
	_lrg_shock_component_release (LRG_SHOCK_COMPONENT (component), NULL);
}

static void
lrg_shock_component_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgShockComponent *self = LRG_SHOCK_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_HEIGHT: g_value_set_float (value, self->height); break;
	case PROP_RADIUS: g_value_set_float (value, self->radius); break;
	case PROP_SHOES: g_value_set_float (value, self->shoes); break;
	case PROP_WETNESS: g_value_set_float (value, self->wetness); break;
	case PROP_SHARE: g_value_set_float (value, self->share); break;
	case PROP_RESILIENCE: g_value_set_float (value, self->resilience); break;
	case PROP_TOUCHES: g_value_set_boolean (value, self->touches); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); break;
	}
}

static void
lrg_shock_component_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgShockComponent *self = LRG_SHOCK_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_HEIGHT: self->height = g_value_get_float (value); break;
	case PROP_RADIUS: self->radius = g_value_get_float (value); break;
	case PROP_SHOES: self->shoes = g_value_get_float (value); break;
	case PROP_WETNESS: self->wetness = g_value_get_float (value); break;
	case PROP_SHARE: self->share = g_value_get_float (value); break;
	case PROP_RESILIENCE: self->resilience = g_value_get_float (value); break;
	case PROP_TOUCHES: self->touches = g_value_get_boolean (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); break;
	}
}

static void
lrg_shock_component_finalize (GObject *object)
{
	LrgShockComponent *self = LRG_SHOCK_COMPONENT (object);

	_lrg_shock_component_release (self, NULL);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_shock_component_parent_class)->finalize (object);
}

static void
lrg_shock_component_class_init (LrgShockComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_shock_component_get_property;
	object_class->set_property = lrg_shock_component_set_property;
	object_class->finalize = lrg_shock_component_finalize;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_shock_component_world_exited;

	/**
	 * LrgShockComponent:height:
	 *
	 * How tall it is, m; its entity is where its feet are.
	 *
	 * Since: 0.42
	 */
	props[PROP_HEIGHT] = g_param_spec_float ("height", NULL, "How tall, m", 0.05f, 100.0f, 1.75f, flags);
	/**
	 * LrgShockComponent:radius:
	 *
	 * How far from its middle it touches what is bare, m.
	 *
	 * Since: 0.42
	 */
	props[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "How far from its middle it touches things, m", 0.01f, 100.0f, 0.35f, flags);
	/**
	 * LrgShockComponent:shoes:
	 *
	 * Ohms of what is under its feet, dry; wet it is a twentieth of that. 0 is barefoot,
	 * or a cow.
	 *
	 * Since: 0.42
	 */
	props[PROP_SHOES] = g_param_spec_float ("shoes", NULL, "Ohms of dry shoes, 0: barefoot", 0.0f, 1e9f, 20000.0f, flags);
	/**
	 * LrgShockComponent:wetness:
	 *
	 * Of its skin, 0 to 1: sweat, rain. Who stands in live water is wet.
	 *
	 * Since: 0.42
	 */
	props[PROP_WETNESS] = g_param_spec_float ("wetness", NULL, "Of its skin, 0 to 1", 0.0f, 1.0f, 0.0f, flags);
	/**
	 * LrgShockComponent:share:
	 *
	 * How many of all people have a body that resists less, 0.05 to 0.95.
	 *
	 * Since: 0.42
	 */
	props[PROP_SHARE] = g_param_spec_float ("share", NULL, "Of people whose body resists less", 0.05f, 0.95f, 0.5f, flags);
	/**
	 * LrgShockComponent:resilience:
	 *
	 * Its heart gives in when that is likelier than this: 0.05 for a weak one, 0.5 for
	 * the middle one, 1 for one that never does.
	 *
	 * Since: 0.42
	 */
	props[PROP_RESILIENCE] = g_param_spec_float ("resilience", NULL, "Of its heart, 0 to 1", 0.0f, 1.0f, 0.5f, flags);
	/**
	 * LrgShockComponent:touches:
	 *
	 * Whether it touches what is bare and in reach by itself; else only what
	 * lrg_shock_component_touch() says. Water it stands in counts anyway.
	 *
	 * Since: 0.42
	 */
	props[PROP_TOUCHES] = g_param_spec_boolean ("touches", NULL, "Whether it touches bare metal in reach by itself", TRUE, flags);
	g_object_class_install_properties (object_class, N_PROPS, props);

	/**
	 * LrgShockComponent::shocked:
	 * @self: the body
	 * @zone: 2 felt, 3 cramps, 4 the heart is in danger
	 *
	 * Current goes through it, or it has become worse. Anything may be changed in a
	 * handler.
	 *
	 * Since: 0.42
	 */
	signals[SIGNAL_SHOCKED] = g_signal_new ("shocked", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
	/**
	 * LrgShockComponent::fell:
	 * @self: the body
	 *
	 * Its heart fibrillates: without help it is dead in minutes.
	 *
	 * Since: 0.42
	 */
	signals[SIGNAL_FELL] = g_signal_new ("fell", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	/**
	 * LrgShockComponent::hurt:
	 * @self: the body
	 * @event: of %LRG_DAMAGE_TYPE_ELECTRIC, with the joules since the last one
	 *
	 * From zone 3 on, twice a second: for whoever counts health, or for
	 * lrg_destruction_world_queue_damage().
	 *
	 * Since: 0.42
	 */
	signals[SIGNAL_HURT] = g_signal_new ("hurt", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LRG_TYPE_DAMAGE_EVENT);
}

static void
lrg_shock_component_init (LrgShockComponent *self)
{
	self->height = 1.75f;
	self->radius = 0.35f;
	self->shoes = 20000.0f;
	self->share = 0.5f;
	self->resilience = 0.5f;
	self->touches = TRUE;
	self->now.pool = G_MAXUINT;
}

LrgShockComponent *
lrg_shock_component_new (void)
{
	return g_object_new (LRG_TYPE_SHOCK_COMPONENT, NULL);
}
