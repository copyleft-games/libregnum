/* lrg-action.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One mass on a spring, that a shot throws back.  On its way it pulls the case out, throws it
 * away, cocks the hammer and gets behind the next cartridge; the spring brings it back, and
 * then it pushes that cartridge up.  Each of these takes force or energy.  When there is too
 * little, it stops, and where it stops says what is jammed.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../audio/lrg-audio-dsp-private.h"
#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-action.h"
#include "lrg-cartridge-private.h"

#define STATE_VERSION (1u)
#define DT          (5.0e-5)   /* s */
#define MOST        (200u)     /* cartridges in a magazine */
#define SPRINGS_BACK (0.3)     /* of its speed, from the stop behind: a guess */
#define TAKES_PART  (0.72)     /* of the recoil goes into the slide before the barrel lets go: so that a pistol in .45 has the 6 to 7 m/s that are measured */
#define COCKS_AT    (0.35)     /* of its travel the slide has pushed the hammer down */
#define PORT_CLOSES (0.55)     /* of the way to the ejector a case has to be out to be caught in the port: a guess */
#define THROWS      (1.0)      /* m/s at least for the ejector to throw a case out: a guess */
#define RISES       (0.003)    /* s for the next cartridge to come up: a guess, less than a slide needs */
#define SENSE       (1e6)      /* no number of a state that somebody sent is larger */
#define ALMOST      (0.002)    /* m before it is closed the extractor meets the rim */
#define HAND_PULLS  (180.0)    /* N that a hand does */
#define POUNDS      (4.0)      /* times as much as the extractor holds by itself, when the butt hits the ground: a guess */
#define RESTS       (1e-6)     /* m/s */
#define BELT_STARTS (0.25)     /* of the way to @feeds the bolt has gone when it takes the belt along: a guess */
#define LAYS_BELT   (4.0)      /* s to open the cover, lay a belt in and close it: a guess */

typedef enum
{
	CHAMBER_EMPTY,
	CHAMBER_LIVE,
	CHAMBER_SPENT
} Chamber;

typedef struct
{
	gdouble  x;             /* m back */
	gdouble  v;
	gdouble  farthest;      /* since it was closed */
	gdouble  behind;        /* s since it got behind the magazine */
	gdouble  kick;          /* N s that the gas gives it */
	gdouble  kick_in;       /* s until then */
	gdouble  falling;       /* s until the primer is struck; below 0: the hammer does not fall */
	gdouble  trigger;       /* 0 to 1 */
	gdouble  drum;
	gdouble  hand_time;
	gdouble  chamber_strength;
	gdouble  feed_strength;
	guint32  chamber;       /* Chamber */
	guint32  carries;       /* what the extractor has, Chamber */
	guint32  jam;
	guint32  hand;
	guint32  left;
	guint32  pulled;
	guint32  let_go;        /* the finger, since the last shot */
	guint32  cocked;
	guint32  feeding;
	guint32  held;
	guint32  magazine;
	guint32  open;          /* unlocked, told */
	guint32  bullet;        /* one is in the barrel */
	guint32  by_hand;       /* a hand holds the slide */
	guint32  pounds;
	guint32  has_shot;
	guint32  has_thrown;
	guint32  at;            /* chamber of the drum before the barrel */
	guint32  cooks;         /* it goes off by itself with the next step */
	guint32  link;          /* an empty one is in the tray */
} Now;

struct _LrgAction
{
	GObject          parent_instance;
	LrgActionSpec    spec;
	LrgCartridge    *cartridge;
	LrgCartridgeSpec round;
	LrgActionState   state;
	Now              now;
	gdouble          strengths[MOST];   /* in the magazine from the top; in the drum by chamber, below 0 spent */
	guint64          luck;              /* the dice for what is put in next */
	LrgInteriorShot  shot;
	LrgActionThrown  thrown;
};

static void lrg_action_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgAction, lrg_action, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_action_stateful_init))

GType
lrg_action_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_ACTION_KIND_BLOWBACK, "LRG_ACTION_KIND_BLOWBACK", "blowback" },
			{ LRG_ACTION_KIND_RECOIL, "LRG_ACTION_KIND_RECOIL", "recoil" },
			{ LRG_ACTION_KIND_GAS, "LRG_ACTION_KIND_GAS", "gas" },
			{ LRG_ACTION_KIND_BOLT, "LRG_ACTION_KIND_BOLT", "bolt" },
			{ LRG_ACTION_KIND_PUMP, "LRG_ACTION_KIND_PUMP", "pump" },
			{ LRG_ACTION_KIND_REVOLVER, "LRG_ACTION_KIND_REVOLVER", "revolver" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgActionKind", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

GType
lrg_action_jam_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_ACTION_JAM_NONE, "LRG_ACTION_JAM_NONE", "none" },
			{ LRG_ACTION_JAM_NO_FIRE, "LRG_ACTION_JAM_NO_FIRE", "no-fire" },
			{ LRG_ACTION_JAM_SQUIB, "LRG_ACTION_JAM_SQUIB", "squib" },
			{ LRG_ACTION_JAM_STOVEPIPE, "LRG_ACTION_JAM_STOVEPIPE", "stovepipe" },
			{ LRG_ACTION_JAM_FEED, "LRG_ACTION_JAM_FEED", "feed" },
			{ LRG_ACTION_JAM_DOUBLE_FEED, "LRG_ACTION_JAM_DOUBLE_FEED", "double-feed" },
			{ LRG_ACTION_JAM_STUCK_CASE, "LRG_ACTION_JAM_STUCK_CASE", "stuck-case" },
			{ LRG_ACTION_JAM_NOT_CLOSED, "LRG_ACTION_JAM_NOT_CLOSED", "not-closed" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgActionJam", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

GType
lrg_action_hand_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_ACTION_HAND_NONE, "LRG_ACTION_HAND_NONE", "none" },
			{ LRG_ACTION_HAND_RACK, "LRG_ACTION_HAND_RACK", "rack" },
			{ LRG_ACTION_HAND_TAP, "LRG_ACTION_HAND_TAP", "tap" },
			{ LRG_ACTION_HAND_PUSH, "LRG_ACTION_HAND_PUSH", "push" },
			{ LRG_ACTION_HAND_DROP, "LRG_ACTION_HAND_DROP", "drop" },
			{ LRG_ACTION_HAND_INSERT, "LRG_ACTION_HAND_INSERT", "insert" },
			{ LRG_ACTION_HAND_RELEASE, "LRG_ACTION_HAND_RELEASE", "release" },
			{ LRG_ACTION_HAND_POUND, "LRG_ACTION_HAND_POUND", "pound" },
			{ LRG_ACTION_HAND_ROD, "LRG_ACTION_HAND_ROD", "rod" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgActionHand", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

GType
lrg_action_event_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GFlagsValue values[] = {
			{ LRG_ACTION_EVENT_CLICK, "LRG_ACTION_EVENT_CLICK", "click" },
			{ LRG_ACTION_EVENT_FIRED, "LRG_ACTION_EVENT_FIRED", "fired" },
			{ LRG_ACTION_EVENT_UNLOCKED, "LRG_ACTION_EVENT_UNLOCKED", "unlocked" },
			{ LRG_ACTION_EVENT_EXTRACTED, "LRG_ACTION_EVENT_EXTRACTED", "extracted" },
			{ LRG_ACTION_EVENT_EJECTED, "LRG_ACTION_EVENT_EJECTED", "ejected" },
			{ LRG_ACTION_EVENT_BACK, "LRG_ACTION_EVENT_BACK", "back" },
			{ LRG_ACTION_EVENT_FED, "LRG_ACTION_EVENT_FED", "fed" },
			{ LRG_ACTION_EVENT_CLOSED, "LRG_ACTION_EVENT_CLOSED", "closed" },
			{ LRG_ACTION_EVENT_HELD_OPEN, "LRG_ACTION_EVENT_HELD_OPEN", "held-open" },
			{ LRG_ACTION_EVENT_JAMMED, "LRG_ACTION_EVENT_JAMMED", "jammed" },
			{ LRG_ACTION_EVENT_HAND, "LRG_ACTION_EVENT_HAND", "hand" },
			{ LRG_ACTION_EVENT_LINK, "LRG_ACTION_EVENT_LINK", "link" },
			{ 0, NULL, NULL }
		};
		const GType made = g_flags_register_static ("LrgActionEvent", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

/* ==========================================================================
 * What it is like
 * ========================================================================== */

void
lrg_action_spec_init (LrgActionSpec *spec,
                      LrgActionKind  kind)
{
	/* Weights, ways and springs of common guns of each kind, as makers of parts sell them; a
	 * recoil spring of 71 N is the 16 pounds of a pistol in .45.  The forces to strip and to
	 * close, and what an extractor holds, are guesses. */
	static const LrgActionSpec known[] = {
		/* kind barrel moving along locked travel ejects feeds | spring preload rubs port piston | strips closes holds hammer falls | capacity open auto hand gap | open-bolt belt pulls */
		{ LRG_ACTION_KIND_BLOWBACK, 0.150, 0.62, 0.0, 0.0, 0.075, 0.050, 0.062, 420.0, 28.0, 3.0, 0.0, 0.0, 14.0, 0.15, 110.0, 0.6, 0.008, 25, FALSE, TRUE, 0.6, 0.0, FALSE, FALSE, 0.0 },
		{ LRG_ACTION_KIND_RECOIL, 0.127, 0.37, 0.10, 0.0035, 0.052, 0.038, 0.046, 790.0, 30.0, 3.0, 0.0, 0.0, 15.0, 0.25, 110.0, 0.7, 0.006, 7, TRUE, FALSE, 0.6, 0.0, FALSE, FALSE, 0.0 },
		{ LRG_ACTION_KIND_GAS, 0.508, 0.42, 0.0, 0.006, 0.095, 0.070, 0.080, 260.0, 30.0, 4.0, 0.33, 1.1e-4, 25.0, 0.5, 220.0, 1.2, 0.008, 30, TRUE, FALSE, 0.8, 0.0, FALSE, FALSE, 0.0 },
		{ LRG_ACTION_KIND_BOLT, 0.610, 0.35, 0.0, 0.0, 0.088, 0.075, 0.080, 0.0, 0.0, 3.0, 0.0, 0.0, 25.0, 0.5, 350.0, 1.5, 0.004, 5, FALSE, FALSE, 1.1, 0.0, FALSE, FALSE, 0.0 },
		{ LRG_ACTION_KIND_PUMP, 0.470, 0.55, 0.0, 0.0, 0.095, 0.080, 0.088, 0.0, 0.0, 6.0, 0.0, 0.0, 20.0, 0.5, 250.0, 1.3, 0.010, 6, FALSE, FALSE, 0.6, 0.0, FALSE, FALSE, 0.0 },
		{ LRG_ACTION_KIND_REVOLVER, 0.145, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.9, 0.012, 6, FALSE, FALSE, 0.3, 1.0e-6, FALSE, FALSE, 0.0 },
	};

	g_return_if_fail (spec != NULL);
	*spec = known[CLAMP ((gint) kind, 0, (gint) G_N_ELEMENTS (known) - 1)];
}

/* whether the recoil or the gas works it */
static gboolean
is_automatic (const LrgActionSpec *spec)
{
	return spec->kind <= LRG_ACTION_KIND_GAS;
}

gboolean
lrg_action_spec_check (const LrgActionSpec  *spec,
                       GError              **error)
{
	static const struct { const gchar *name; gsize offset; gdouble least; gdouble most; } numbers[] = {
		{ "barrel", G_STRUCT_OFFSET (LrgActionSpec, barrel), 0.02, 5.0 },
		{ "moving", G_STRUCT_OFFSET (LrgActionSpec, moving), 0.0, 50.0 },
		{ "along", G_STRUCT_OFFSET (LrgActionSpec, along), 0.0, 50.0 },
		{ "locked", G_STRUCT_OFFSET (LrgActionSpec, locked), 0.0, 0.1 },
		{ "travel", G_STRUCT_OFFSET (LrgActionSpec, travel), 0.0, 0.5 },
		{ "ejects", G_STRUCT_OFFSET (LrgActionSpec, ejects), 0.0, 0.5 },
		{ "feeds", G_STRUCT_OFFSET (LrgActionSpec, feeds), 0.0, 0.5 },
		{ "spring", G_STRUCT_OFFSET (LrgActionSpec, spring), 0.0, 1e5 },
		{ "preload", G_STRUCT_OFFSET (LrgActionSpec, preload), 0.0, 5e3 },
		{ "rubs", G_STRUCT_OFFSET (LrgActionSpec, rubs), 0.0, 1e3 },
		{ "port", G_STRUCT_OFFSET (LrgActionSpec, port), 0.0, 5.0 },
		{ "piston", G_STRUCT_OFFSET (LrgActionSpec, piston), 0.0, 1e-2 },
		{ "strips", G_STRUCT_OFFSET (LrgActionSpec, strips), 0.0, 1e3 },
		{ "closes", G_STRUCT_OFFSET (LrgActionSpec, closes), 0.0, 100.0 },
		{ "holds", G_STRUCT_OFFSET (LrgActionSpec, holds), 0.0, 1e4 },
		{ "hammer", G_STRUCT_OFFSET (LrgActionSpec, hammer), 0.0, 100.0 },
		{ "falls", G_STRUCT_OFFSET (LrgActionSpec, falls), 0.0, 1.0 },
		{ "hand", G_STRUCT_OFFSET (LrgActionSpec, hand), 0.05, 10.0 },
		{ "gap", G_STRUCT_OFFSET (LrgActionSpec, gap), 0.0, 1e-3 },
		{ "pulls", G_STRUCT_OFFSET (LrgActionSpec, pulls), 0.0, 1e3 }
	};
	guint i;

	g_return_val_if_fail (spec != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if ((gint) spec->kind < LRG_ACTION_KIND_BLOWBACK || (gint) spec->kind > LRG_ACTION_KIND_REVOLVER)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC, "there is no action %d", (gint) spec->kind);
		return FALSE;
	}
	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
	{
		const gdouble value = G_STRUCT_MEMBER (gdouble, spec, numbers[i].offset);

		if (value >= numbers[i].least && value <= numbers[i].most)
			continue;
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC, "%s of an action is %g, not within %g and %g", numbers[i].name, value, numbers[i].least,
		             numbers[i].most);
		return FALSE;
	}
	if (spec->capacity < 1u || spec->capacity > MOST)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC, "a magazine holds 1 to %u cartridges, not %u", MOST, spec->capacity);
		return FALSE;
	}
	if ((spec->open_bolt || spec->belt) && !is_automatic (spec))
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC, "a belt or an open bolt needs a bolt that the shot moves");
		return FALSE;
	}
	if (spec->kind == LRG_ACTION_KIND_REVOLVER)
		return TRUE;
	if (!(spec->travel > 0.005) || !(spec->moving > 0.0) || !(spec->ejects > spec->locked) || !(spec->feeds >= spec->ejects) || !(spec->travel > spec->feeds))
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC,
		             "an action has a weight and goes back over locked %g, ejects %g, feeds %g and travel %g m, in that order", spec->locked, spec->ejects,
		             spec->feeds, spec->travel);
		return FALSE;
	}
	if (is_automatic (spec) && !(spec->preload > 0.0))
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC, "without a spring that pushes it stays open");
		return FALSE;
	}
	if (spec->kind == LRG_ACTION_KIND_GAS && !(spec->port > 0.0 && spec->port < spec->barrel && spec->piston > 0.0))
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC, "gas needs a port within the barrel of %g m and a piston", spec->barrel);
		return FALSE;
	}
	return TRUE;
}

void
lrg_action_state_init (LrgActionState *state)
{
	g_return_if_fail (state != NULL);
	memset (state, 0, sizeof *state);
	state->sticks = 25.0;
	state->wall = 300.0;
	state->spring = state->extractor = state->lips = 1.0;
	state->primer = 0.35;
}

/* ==========================================================================
 * Parts
 * ========================================================================== */

static void
jam (LrgAction      *self,
     LrgActionJam    what,
     LrgActionEvent *events)
{
	self->now.jam = (guint32) what;
	self->now.v = 0.0;
	*events |= LRG_ACTION_EVENT_JAMMED;
}

/* N that the spring pushes it forward with */
static gdouble
find_spring (LrgAction *self)
{
	return MAX (self->state.spring, 0.0) * (self->spec.preload + self->spec.spring * self->now.x);
}

static gdouble
find_drag (LrgAction *self)
{
	return self->spec.rubs + MAX (self->state.drag, 0.0);
}

/* m back where the sear of an open bolt holds it: behind the next cartridge */
static gdouble
find_sear (const LrgActionSpec *spec)
{
	return 0.5 * (spec->feeds + spec->travel);
}

/* the finger holds the sear down */
static gboolean
is_let_go (LrgAction *self)
{
	return self->now.trigger >= 1.0 && (self->now.let_go || self->spec.full_auto) && self->now.hand == LRG_ACTION_HAND_NONE;
}

/* 0 to 1: how much of the way to the next cartridge a bolt at @x has pulled the belt */
static gdouble
find_pulled (const LrgActionSpec *spec,
             gdouble              x)
{
	return CLAMP ((x / spec->feeds - BELT_STARTS) / (1.0 - BELT_STARTS), 0.0, 1.0);
}

/* throws away what the extractor has */
static void
throw_out (LrgAction      *self,
           gdouble         speed,
           LrgActionEvent *events)
{
	self->thrown.live = self->now.carries == CHAMBER_LIVE;
	self->thrown.speed = speed;
	/* the ejector hits its edge */
	self->thrown.spin = 1.5 * speed / self->round.case_length;
	self->thrown.hot = self->thrown.live ? 293.0 : 293.0 + 70.0 * CLAMP (self->now.chamber_strength, 0.0, 1.0);
	self->now.has_thrown = TRUE;
	self->now.carries = CHAMBER_EMPTY;
	*events |= LRG_ACTION_EVENT_EJECTED;
}

/* The primer is struck. */
static void
strike (LrgAction      *self,
        LrgActionEvent *events)
{
	Now             *now = &self->now;
	LrgInteriorSetup setup;
	gdouble          hits = self->spec.hammer * (1.0 - MIN (MAX (self->state.drag, 0.0) / 250.0, 0.7));

	now->falling = -1.0;
	now->cocked = FALSE;
	now->let_go = FALSE;
	if (now->chamber != CHAMBER_LIVE || now->x > 0.0)
	{
		*events |= LRG_ACTION_EVENT_CLICK;
		if (now->chamber == CHAMBER_SPENT && self->spec.kind <= LRG_ACTION_KIND_GAS)
			jam (self, LRG_ACTION_JAM_NO_FIRE, events);
		return;
	}
	if ((hits < self->state.primer && !now->cooks) || now->chamber_strength <= 0.0)
	{
		*events |= LRG_ACTION_EVENT_CLICK;
		/* the next chamber of a drum is as good as any */
		if (self->spec.kind != LRG_ACTION_KIND_REVOLVER)
			jam (self, LRG_ACTION_JAM_NO_FIRE, events);
		return;
	}
	lrg_interior_setup_init (&setup, self->spec.barrel);
	setup.port = self->spec.port;
	setup.gap = self->spec.gap;
	setup.strength = now->chamber_strength;
	setup.drag = self->state.bore;
	/* a bullet that is stuck goes along, if anything does */
	setup.block = self->state.block + (now->bullet ? self->round.bullet_mass : 0.0);
	setup.wall = self->state.wall;
	lrg_interior_fire (self->cartridge, &setup, &self->shot);
	now->has_shot = TRUE;
	now->chamber = CHAMBER_SPENT;
	if (self->spec.kind == LRG_ACTION_KIND_REVOLVER)
		self->strengths[now->at] = -1.0;
	now->cooks = FALSE;
	*events |= LRG_ACTION_EVENT_FIRED;
	now->bullet = self->shot.stuck;
	if (self->shot.stuck)
	{
		jam (self, LRG_ACTION_JAM_SQUIB, events);
		return;
	}
	now->farthest = 0.0;
	switch (self->spec.kind)
	{
	case LRG_ACTION_KIND_BLOWBACK:
		now->kick = self->shot.push;
		break;
	case LRG_ACTION_KIND_RECOIL:
		/* the slide keeps the speed that it had together with the barrel */
		now->kick = TAKES_PART * self->shot.push * self->spec.moving / (self->spec.moving + self->spec.along);
		break;
	case LRG_ACTION_KIND_GAS:
		now->kick = self->shot.port * self->spec.piston * self->shot.port_time;
		break;
	case LRG_ACTION_KIND_BOLT:
	case LRG_ACTION_KIND_PUMP:
	case LRG_ACTION_KIND_REVOLVER:
	default:
		now->kick = 0.0;
		break;
	}
	now->kick_in = self->shot.time;
}

/* ==========================================================================
 * The way back
 * ========================================================================== */

/* what happens at the places that it has come by, going back from @before */
static void
go_back (LrgAction      *self,
         gdouble         before,
         LrgActionEvent *events)
{
	Now                 *now = &self->now;
	const LrgActionSpec *spec = &self->spec;

	now->farthest = MAX (now->farthest, now->x);
	if (!now->open && now->x >= spec->locked)
	{
		now->open = TRUE;
		*events |= LRG_ACTION_EVENT_UNLOCKED;
		if (now->chamber != CHAMBER_EMPTY && now->carries == CHAMBER_EMPTY)
		{
			const gdouble grips = now->chamber == CHAMBER_SPENT ? MAX (self->state.sticks, 0.0) : 5.0;

			if (grips <= spec->holds * MAX (self->state.extractor, 0.0) * (now->pounds ? POUNDS : 1.0))
			{
				now->carries = now->chamber;
				now->chamber = CHAMBER_EMPTY;
				*events |= LRG_ACTION_EVENT_EXTRACTED;
				/* it is torn loose over a millimetre or so */
				if (now->v > 0.0)
					now->v = sqrt (MAX (now->v * now->v - 2.0 * grips * 1.5e-3 / spec->moving, 0.0));
			}
		}
	}
	/* the bolt is the hammer of a gun that fires from an open one */
	if (!spec->open_bolt && before < COCKS_AT * spec->travel && now->x >= COCKS_AT * spec->travel && !now->cocked)
	{
		now->cocked = TRUE;
		if (now->v > 0.0 && !now->by_hand)
			now->v = sqrt (MAX (now->v * now->v - 2.0 * spec->hammer / spec->moving, 0.0));
	}
	/* the next cartridge pushes the empty link out of the tray */
	if (now->link && now->left > 0 && find_pulled (spec, now->x) > 0.5)
	{
		now->link = FALSE;
		*events |= LRG_ACTION_EVENT_LINK;
	}
	if (now->carries != CHAMBER_EMPTY && now->x >= spec->ejects && (now->v >= THROWS || now->by_hand))
		throw_out (self, now->by_hand ? 1.5 : CLAMP (0.7 * now->v, THROWS, 9.0), events);
	/* a cartridge that was half way in falls out when it is pulled back */
	if (now->feeding && now->x >= spec->ejects)
	{
		now->feeding = FALSE;
		now->carries = CHAMBER_LIVE;
		throw_out (self, 1.0, events);
	}
	if (before < spec->feeds && now->x >= spec->feeds)
		now->behind = 0.0;
	if (now->x >= spec->travel)
	{
		now->x = spec->travel;
		now->v = now->by_hand ? 0.0 : -SPRINGS_BACK * now->v;
		*events |= LRG_ACTION_EVENT_BACK;
	}
}

/* takes the next cartridge from the magazine */
static gboolean
take_round (LrgAction *self)
{
	Now  *now = &self->now;
	guint i;

	if (!now->magazine || now->left == 0)
		return FALSE;
	now->feed_strength = self->strengths[0];
	now->left--;
	for (i = 0; i < now->left; i++)
		self->strengths[i] = self->strengths[i + 1u];
	now->feeding = TRUE;
	now->link = self->spec.belt;
	return TRUE;
}

/* and going forward */
static void
go_forward (LrgAction      *self,
            gdouble         before,
            LrgActionEvent *events)
{
	Now                 *now = &self->now;
	const LrgActionSpec *spec = &self->spec;

	if (spec->open_bolt && before >= find_sear (spec) && now->x < find_sear (spec) && !is_let_go (self))
	{
		now->x = find_sear (spec);
		now->v = 0.0;
		now->held = TRUE;
		*events |= LRG_ACTION_EVENT_HELD_OPEN;
		return;
	}
	/* an empty magazine lifts the catch */
	if (spec->holds_open && now->magazine && now->left == 0 && !now->feeding && before >= spec->feeds && now->x < spec->feeds)
	{
		now->x = spec->feeds;
		now->v = 0.0;
		now->held = TRUE;
		*events |= LRG_ACTION_EVENT_HELD_OPEN;
		return;
	}
	/* the empty case that nobody threw out */
	if (now->carries != CHAMBER_EMPTY && now->x < PORT_CLOSES * spec->ejects && now->farthest >= PORT_CLOSES * spec->ejects)
	{
		now->x = PORT_CLOSES * spec->ejects;
		jam (self, LRG_ACTION_JAM_STOVEPIPE, events);
		return;
	}
	if (before >= spec->feeds && now->x < spec->feeds && !now->feeding && (spec->belt || now->behind * MAX (self->state.lips, 0.01) >= RISES) && take_round (self))
		*events |= LRG_ACTION_EVENT_FED;
	/* there is something where it wants to go */
	if (now->feeding && now->chamber != CHAMBER_EMPTY && now->x < 0.6 * self->round.case_length)
	{
		now->x = 0.6 * self->round.case_length;
		jam (self, LRG_ACTION_JAM_DOUBLE_FEED, events);
		return;
	}
	if (now->feeding && before >= ALMOST && now->x < ALMOST)
	{
		/* by hand on a bolt there is always enough */
		const gdouble energy = now->by_hand ? G_MAXDOUBLE : 0.5 * spec->moving * now->v * now->v + (find_spring (self) - find_drag (self)) * ALMOST;

		if (energy < spec->closes)
		{
			now->x = ALMOST;
			jam (self, LRG_ACTION_JAM_NOT_CLOSED, events);
			return;
		}
		now->v = -sqrt (MAX (now->v * now->v - 2.0 * spec->closes / spec->moving, 0.0));
	}
	if (now->x > 0.0)
		return;
	now->x = 0.0;
	now->v = 0.0;
	now->open = FALSE;
	if (now->feeding)
	{
		now->feeding = FALSE;
		now->chamber = CHAMBER_LIVE;
		now->chamber_strength = now->feed_strength;
	}
	else if (now->carries != CHAMBER_EMPTY)
	{
		/* it went back so little that the case went in again */
		now->chamber = now->carries;
		now->carries = CHAMBER_EMPTY;
	}
	/* a case that nobody could pull out is told of as that */
	if (spec->open_bolt && !(now->chamber == CHAMBER_SPENT && now->farthest >= spec->ejects))
		now->falling = spec->falls;
	*events |= LRG_ACTION_EVENT_CLOSED;
}

/* one small step of the slide by itself */
static void
move (LrgAction      *self,
      LrgActionEvent *events)
{
	Now                 *now = &self->now;
	const LrgActionSpec *spec = &self->spec;
	const gdouble        before = now->x;
	const gdouble        drag = find_drag (self);
	const gdouble        strips = now->feeding ? spec->strips + (self->state.lips < 1.0 ? 40.0 * (1.0 - self->state.lips) : 0.0) : 0.0;
	gdouble              force = -find_spring (self);

	if (now->v > 0.0)
	{
		force -= drag;
		/* the belt goes one cartridge on while the bolt goes from there to behind the next */
		if (spec->belt && now->left > 0 && now->x < spec->feeds && now->x > BELT_STARTS * spec->feeds)
			force -= spec->pulls * LRG_BELT_PITCH * self->round.case_width / ((1.0 - BELT_STARTS) * spec->feeds);
	}
	else if (now->v < 0.0)
		force += drag + strips;
	else if (now->x <= 0.0)
		return;
	else
	{
		/* it stands: does the spring get it going? */
		if (-force <= drag + strips)
		{
			if (now->x <= 0.006)
				jam (self, LRG_ACTION_JAM_NOT_CLOSED, events);
			else
				jam (self, now->feeding ? LRG_ACTION_JAM_FEED : now->carries != CHAMBER_EMPTY ? LRG_ACTION_JAM_STOVEPIPE : LRG_ACTION_JAM_NOT_CLOSED, events);
			return;
		}
		force += drag + strips;
	}
	{
		const gdouble was = now->v;
		/* the barrel goes along as long as they are locked */
		const gdouble mass = spec->moving + (now->x < spec->locked ? spec->along : 0.0);

		now->v += force / mass * DT;
		/* friction stops it and does not turn it round */
		if (was != 0.0 && was * now->v < 0.0)
			now->v = 0.0;
	}
	now->x += now->v * DT;
	if (now->v > 0.0)
		go_back (self, before, events);
	else if (now->v < 0.0)
		go_forward (self, before, events);
}

/* ==========================================================================
 * Hands
 * ========================================================================== */

static gdouble
find_time (LrgAction     *self,
           LrgActionHand  what)
{
	switch (what)
	{
	case LRG_ACTION_HAND_RACK: return self->spec.hand;
	case LRG_ACTION_HAND_TAP: return 0.25;
	case LRG_ACTION_HAND_PUSH: return 0.3;
	case LRG_ACTION_HAND_DROP: return self->spec.kind == LRG_ACTION_KIND_REVOLVER ? 1.0 : 0.6;
	case LRG_ACTION_HAND_INSERT: return self->spec.belt ? LAYS_BELT : self->spec.kind == LRG_ACTION_KIND_REVOLVER ? 2.2 : self->spec.kind == LRG_ACTION_KIND_PUMP ? 0.6 * self->spec.capacity : 1.0;
	case LRG_ACTION_HAND_RELEASE: return 0.15;
	case LRG_ACTION_HAND_POUND: return 1.2;
	case LRG_ACTION_HAND_ROD: return 5.0;
	case LRG_ACTION_HAND_NONE:
	default: return 0.0;
	}
}

/* a cartridge as they come out of the box: twelve dice make a bell */
static gdouble
draw_strength (LrgAction *self)
{
	gdouble sum = -6.0;
	guint   i;

	if (!(self->round.varies > 0.0))
		return 1.0;
	for (i = 0; i < 12u; i++)
		sum += lrg_dsp_rng_unit (&self->luck);
	return CLAMP (1.0 + self->round.varies * sum, 0.0, 2.0);
}

static void
fill (LrgAction     *self,
      const gdouble *strengths,
      guint          n)
{
	guint i;

	n = MIN (n, self->spec.capacity);
	for (i = 0; i < self->spec.capacity; i++)
		self->strengths[i] = i < n ? (strengths != NULL && isfinite (strengths[i]) ? CLAMP (strengths[i], 0.0, 2.0) : draw_strength (self)) : -1.0;
	self->now.left = n;
	self->now.magazine = TRUE;
}

/* the slide is where the hand has it: @part of the pull is done */
static void
pull_by_hand (LrgAction      *self,
              gdouble         part,
              LrgActionEvent *events)
{
	Now          *now = &self->now;
	const gdouble before = now->x;
	const gdouble ease = part * part * (3.0 - 2.0 * part);

	now->by_hand = TRUE;
	now->held = FALSE;
	now->jam = LRG_ACTION_JAM_NONE;
	now->x = MAX (now->x, ease * self->spec.travel);
	now->v = 0.0;
	now->behind = RISES * 10.0;
	/* what did not come out before is pulled at again */
	if (now->chamber != CHAMBER_EMPTY && now->carries == CHAMBER_EMPTY && now->hand_time < 2.0 * DT)
		now->open = FALSE;
	if (now->x > before || !now->open)
		go_back (self, before, events);
	now->behind = RISES * 1000.0;
}

/* a hand that pushes a bolt or a pump forward */
static void
push_by_hand (LrgAction      *self,
              gdouble         part,
              LrgActionEvent *events)
{
	Now          *now = &self->now;
	const gdouble before = now->x;
	const gdouble ease = part * part * (3.0 - 2.0 * part);

	if (now->x <= 0.0 || now->jam != LRG_ACTION_JAM_NONE)
		return;
	/* as hard as a hand can */
	if (now->feeding && find_drag (self) + self->spec.strips > HAND_PULLS)
	{
		jam (self, LRG_ACTION_JAM_FEED, events);
		return;
	}
	now->by_hand = TRUE;
	now->x = MIN (now->x, (1.0 - ease) * self->spec.travel);
	now->v = 0.0;
	if (now->x < before)
		go_forward (self, before, events);
}

/* the last link, that no cartridge pushes out */
static void
sweep (LrgAction      *self,
       LrgActionEvent *events)
{
	if (!self->now.link)
		return;
	self->now.link = FALSE;
	*events |= LRG_ACTION_EVENT_LINK;
}

static void
finish_hand (LrgAction      *self,
             LrgActionEvent *events)
{
	Now  *now = &self->now;
	guint i;

	switch ((LrgActionHand) now->hand)
	{
	case LRG_ACTION_HAND_TAP:
		self->state.lips = MAX (self->state.lips, 1.0);
		break;
	case LRG_ACTION_HAND_PUSH:
		/* a palm does some joules */
		if (now->x > 0.0 && now->x <= 0.01 && find_drag (self) < HAND_PULLS)
		{
			const gdouble before = now->x;

			now->jam = LRG_ACTION_JAM_NONE;
			now->by_hand = TRUE;
			now->x = 0.0;
			go_forward (self, before, events);
		}
		break;
	case LRG_ACTION_HAND_DROP:
		now->magazine = FALSE;
		now->left = 0;
		sweep (self, events);
		for (i = 0; i < MOST; i++)
			self->strengths[i] = -1.0;
		if (self->spec.kind == LRG_ACTION_KIND_REVOLVER)
			now->chamber = CHAMBER_EMPTY;
		break;
	case LRG_ACTION_HAND_INSERT:
		fill (self, NULL, self->spec.capacity);
		sweep (self, events);
		break;
	case LRG_ACTION_HAND_RELEASE:
		now->held = FALSE;
		now->behind = RISES * 1000.0;
		break;
	case LRG_ACTION_HAND_ROD:
		now->bullet = FALSE;
		if (now->jam == LRG_ACTION_JAM_SQUIB)
			now->jam = LRG_ACTION_JAM_NONE;
		break;
	case LRG_ACTION_HAND_NONE:
	case LRG_ACTION_HAND_RACK:
	case LRG_ACTION_HAND_POUND:
	default:
		break;
	}
	now->by_hand = FALSE;
	now->pounds = FALSE;
	now->hand = LRG_ACTION_HAND_NONE;
	now->hand_time = 0.0;
	*events |= LRG_ACTION_EVENT_HAND;
}

static void
use_hands (LrgAction      *self,
           gdouble         seconds,
           LrgActionEvent *events)
{
	Now                *now = &self->now;
	const LrgActionHand what = (LrgActionHand) now->hand;
	const gdouble       all = find_time (self, what);
	gdouble             part;

	now->hand_time += seconds;
	part = MIN (now->hand_time / all, 1.0);
	if ((what == LRG_ACTION_HAND_RACK || what == LRG_ACTION_HAND_POUND) && self->spec.kind != LRG_ACTION_KIND_REVOLVER)
	{
		const gdouble turn = is_automatic (&self->spec) ? 0.8 : 0.5;

		now->pounds = what == LRG_ACTION_HAND_POUND;
		if (part <= turn)
			pull_by_hand (self, part / turn, events);
		else if (now->by_hand && now->farthest < self->spec.travel)
			pull_by_hand (self, 1.0, events);
		else if (is_automatic (&self->spec))
			/* lets go */
			now->by_hand = FALSE;
		else
			push_by_hand (self, (part - turn) / (1.0 - turn), events);
	}
	if (part >= 1.0)
		finish_hand (self, events);
}

void
lrg_action_cook_off (LrgAction *self)
{
	g_return_if_fail (LRG_IS_ACTION (self));
	if (self->now.chamber != CHAMBER_LIVE || self->now.x > 0.0 || !(self->now.chamber_strength > 0.0))
		return;
	self->now.jam = LRG_ACTION_JAM_NONE;
	self->now.cooks = TRUE;
	self->now.falling = 0.0;
}

gboolean
lrg_action_do (LrgAction     *self,
               LrgActionHand  what)
{
	g_return_val_if_fail (LRG_IS_ACTION (self), FALSE);
	g_return_val_if_fail ((gint) what >= 0 && what <= LRG_ACTION_HAND_ROD, FALSE);

	if (self->now.hand != LRG_ACTION_HAND_NONE)
		return FALSE;
	self->now.hand = (guint32) what;
	self->now.hand_time = 0.0;
	self->now.farthest = self->now.x;
	return TRUE;
}

LrgActionHand
lrg_action_get_remedy (LrgAction *self)
{
	const Now *now;
	gboolean   drum;
	guint      i;

	g_return_val_if_fail (LRG_IS_ACTION (self), LRG_ACTION_HAND_NONE);

	now = &self->now;
	drum = self->spec.kind == LRG_ACTION_KIND_REVOLVER;
	if (now->bullet)
		/* out of the chamber first */
		return !drum && now->chamber == CHAMBER_SPENT ? (now->magazine ? LRG_ACTION_HAND_DROP : LRG_ACTION_HAND_RACK) : LRG_ACTION_HAND_ROD;
	if (drum)
	{
		for (i = 0; i < self->spec.capacity; i++)
			if (self->strengths[i] >= 0.0)
				return LRG_ACTION_HAND_NONE;
		return now->magazine ? LRG_ACTION_HAND_DROP : LRG_ACTION_HAND_INSERT;
	}
	switch ((LrgActionJam) now->jam)
	{
	case LRG_ACTION_JAM_NOT_CLOSED:
		/* one that closes would fire */
		return self->spec.open_bolt ? LRG_ACTION_HAND_RACK : LRG_ACTION_HAND_PUSH;
	case LRG_ACTION_JAM_DOUBLE_FEED:
	case LRG_ACTION_JAM_STUCK_CASE:
		if (now->magazine)
			return LRG_ACTION_HAND_DROP;
		return self->state.sticks > self->spec.holds * self->state.extractor ? LRG_ACTION_HAND_POUND : LRG_ACTION_HAND_RACK;
	case LRG_ACTION_JAM_NO_FIRE:
	case LRG_ACTION_JAM_STOVEPIPE:
	case LRG_ACTION_JAM_FEED:
		return LRG_ACTION_HAND_RACK;
	case LRG_ACTION_JAM_SQUIB:
	case LRG_ACTION_JAM_NONE:
	default:
		break;
	}
	if (now->chamber == CHAMBER_SPENT && self->state.sticks > self->spec.holds * self->state.extractor)
		return LRG_ACTION_HAND_POUND;
	if (self->spec.open_bolt)
	{
		if (now->falling >= 0.0 || now->kick_in >= 0.0 || (now->x > 0.0 && !now->held))
			return LRG_ACTION_HAND_NONE;
		if (!now->magazine || now->left == 0)
			/* nothing is left of a belt that is empty */
			return now->magazine && !self->spec.belt ? LRG_ACTION_HAND_DROP : LRG_ACTION_HAND_INSERT;
		return now->held ? LRG_ACTION_HAND_NONE : LRG_ACTION_HAND_RACK;
	}
	if (now->held)
		return !now->magazine ? LRG_ACTION_HAND_INSERT : now->left > 0 ? LRG_ACTION_HAND_RELEASE : LRG_ACTION_HAND_DROP;
	if (now->x > 0.0 || now->chamber == CHAMBER_LIVE)
		return LRG_ACTION_HAND_NONE;
	if (!now->magazine)
		return LRG_ACTION_HAND_INSERT;
	return now->left > 0 || now->chamber == CHAMBER_SPENT ? LRG_ACTION_HAND_RACK : LRG_ACTION_HAND_DROP;
}

/* ==========================================================================
 * Steps
 * ========================================================================== */

/* finger, sear and hammer */
static void
use_trigger (LrgAction      *self,
             gdouble         seconds,
             LrgActionEvent *events)
{
	Now                 *now = &self->now;
	const LrgActionSpec *spec = &self->spec;

	now->trigger = CLAMP (now->trigger + (now->pulled ? seconds : -seconds) / 0.04, 0.0, 1.0);
	if (!now->pulled)
		now->let_go = TRUE;
	if (now->falling >= 0.0)
	{
		now->falling -= seconds;
		if (now->falling <= 0.0)
			strike (self, events);
		return;
	}
	if (now->trigger < 1.0 || !(now->let_go || spec->full_auto) || now->hand != LRG_ACTION_HAND_NONE)
		return;
	if (spec->kind == LRG_ACTION_KIND_REVOLVER)
	{
		/* the finger turns the drum and cocks it */
		now->let_go = FALSE;
		now->at = (now->at + 1u) % spec->capacity;
		now->drum += 1.0 / spec->capacity;
		now->chamber = !now->magazine ? CHAMBER_EMPTY : self->strengths[now->at] >= 0.0 ? CHAMBER_LIVE : CHAMBER_SPENT;
		now->chamber_strength = MAX (self->strengths[now->at], 0.0);
		now->cocked = TRUE;
		now->falling = spec->falls;
		return;
	}
	if (spec->open_bolt)
	{
		now->held = FALSE;
		return;
	}
	if (now->cocked && now->x <= 0.0 && now->jam == LRG_ACTION_JAM_NONE)
		now->falling = spec->falls;
}

LrgActionEvent
lrg_action_step (LrgAction *self,
                 gdouble    seconds)
{
	LrgActionEvent events = 0;
	Now           *now;

	g_return_val_if_fail (LRG_IS_ACTION (self), 0);

	now = &self->now;
	seconds = seconds > 0.0 ? MIN (seconds, 1.0) : 0.0;
	while (seconds > 1e-9)
	{
		const gdouble dt = MIN (seconds, DT);
		const gboolean calm = now->v == 0.0 && now->falling < 0.0 && now->kick_in < 0.0 && (now->x <= 0.0 || now->held || now->jam != LRG_ACTION_JAM_NONE || now->by_hand);

		/* nothing moves by itself: hands and finger need no such small steps */
		if (calm && now->hand == LRG_ACTION_HAND_NONE && (!now->pulled || now->trigger >= 1.0) && (now->pulled || now->trigger <= 0.0) &&
		    !(now->pulled && (now->let_go || self->spec.full_auto) && (now->cocked || (self->spec.open_bolt && now->held) || self->spec.kind == LRG_ACTION_KIND_REVOLVER)))
			break;
		seconds -= dt;
		now->behind += dt;
		if (now->hand != LRG_ACTION_HAND_NONE)
			use_hands (self, dt, &events);
		use_trigger (self, dt, &events);
		if (now->kick_in >= 0.0)
		{
			now->kick_in -= dt;
			if (now->kick_in < 0.0 && now->kick > 0.0)
			{
				now->v = now->kick / self->spec.moving;
				now->kick = 0.0;
			}
		}
		if (is_automatic (&self->spec) && !now->by_hand && !now->held && now->jam == LRG_ACTION_JAM_NONE && (now->v != 0.0 || now->x > 0.0))
			move (self, &events);
	}
	/* somebody took the case out of the way: a stuck one shows when the slide is home */
	if ((events & LRG_ACTION_EVENT_CLOSED) && now->chamber == CHAMBER_SPENT && now->jam == LRG_ACTION_JAM_NONE && is_automatic (&self->spec) && now->farthest >= self->spec.ejects)
	{
		now->jam = LRG_ACTION_JAM_STUCK_CASE;
		events |= LRG_ACTION_EVENT_JAMMED;
	}
	return events;
}

/* ==========================================================================
 * Asking
 * ========================================================================== */

void
lrg_action_read (LrgAction        *self,
                 LrgActionReading *out)
{
	const Now           *now;
	const LrgActionSpec *spec;

	g_return_if_fail (LRG_IS_ACTION (self));
	g_return_if_fail (out != NULL);

	now = &self->now;
	spec = &self->spec;
	memset (out, 0, sizeof *out);
	out->slide = now->x;
	out->speed = now->v;
	out->barrel = spec->kind == LRG_ACTION_KIND_RECOIL ? MIN (now->x, 1.6 * spec->locked) : 0.0;
	if (spec->kind == LRG_ACTION_KIND_RECOIL)
		out->unlocked = CLAMP ((now->x - 0.6 * spec->locked) / MAX (spec->locked, 1e-6), 0.0, 1.0);
	else if (spec->locked > 0.0)
		out->unlocked = CLAMP (now->x / spec->locked, 0.0, 1.0);
	else if (now->hand == LRG_ACTION_HAND_RACK)
	{
		const gdouble part = MIN (now->hand_time / find_time (self, LRG_ACTION_HAND_RACK), 1.0);

		/* a hand turns the bolt before it pulls and after it has pushed */
		out->unlocked = MIN (MIN (part, 1.0 - part) / 0.12, 1.0);
	}
	if (now->falling >= 0.0)
		out->hammer = CLAMP (now->falling / MAX (spec->falls, 1e-6), 0.0, 1.0);
	else
		out->hammer = now->cocked ? 1.0 : spec->travel > 0.0 ? MIN (now->x / (COCKS_AT * spec->travel), 1.0) : 0.0;
	out->trigger = now->trigger;
	out->drum = now->drum;
	out->loaded = now->chamber == CHAMBER_LIVE;
	out->spent = now->chamber == CHAMBER_SPENT;
	out->held_open = now->held;
	out->magazine = now->magazine;
	out->left = now->left;
	if (spec->kind == LRG_ACTION_KIND_REVOLVER)
	{
		guint i;

		out->left = 0;
		for (i = 0; i < spec->capacity; i++)
			out->left += self->strengths[i] >= 0.0 ? 1u : 0u;
	}
	out->case_back = now->carries != CHAMBER_EMPTY ? now->x : 0.0;
	out->round_up = now->feeding ? CLAMP (1.0 - now->x / spec->feeds, 0.0, 1.0) : 0.0;
	if (spec->belt && now->left > 0)
	{
		/* pawls hold it only once it has gone all of the way */
		if (now->feeding || (now->x <= 0.0 && now->chamber != CHAMBER_EMPTY))
			out->belt = 1.0;
		else if (now->farthest < spec->feeds)
			out->belt = 1.0 - find_pulled (spec, now->x);
	}
	out->link = now->link != 0;
	out->jam = (LrgActionJam) now->jam;
	out->hand = (LrgActionHand) now->hand;
	out->hand_part = now->hand != LRG_ACTION_HAND_NONE ? MIN (now->hand_time / find_time (self, (LrgActionHand) now->hand), 1.0) : 0.0;
}

gboolean
lrg_action_get_shot (LrgAction       *self,
                     LrgInteriorShot *out)
{
	g_return_val_if_fail (LRG_IS_ACTION (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	*out = self->shot;
	return self->now.has_shot;
}

gboolean
lrg_action_get_thrown (LrgAction       *self,
                       LrgActionThrown *out)
{
	g_return_val_if_fail (LRG_IS_ACTION (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	*out = self->thrown;
	return self->now.has_thrown;
}

void
lrg_action_get_spec (LrgAction     *self,
                     LrgActionSpec *out)
{
	g_return_if_fail (LRG_IS_ACTION (self));
	g_return_if_fail (out != NULL);
	*out = self->spec;
}

LrgCartridge *
lrg_action_get_cartridge (LrgAction *self)
{
	g_return_val_if_fail (LRG_IS_ACTION (self), NULL);
	return self->cartridge;
}

void
lrg_action_set_state (LrgAction            *self,
                      const LrgActionState *state)
{
	g_return_if_fail (LRG_IS_ACTION (self));

	if (state != NULL)
		self->state = *state;
	else
		lrg_action_state_init (&self->state);
}

void
lrg_action_set_seed (LrgAction *self,
                     guint64    seed)
{
	g_return_if_fail (LRG_IS_ACTION (self));
	/* its dice do not roll from 0 */
	self->luck = seed ^ G_GUINT64_CONSTANT (0x9e3779b97f4a7c15);
}

void
lrg_action_load (LrgAction     *self,
                 const gdouble *strengths,
                 guint          n)
{
	g_return_if_fail (LRG_IS_ACTION (self));
	fill (self, strengths, n);
}

void
lrg_action_set_trigger (LrgAction *self,
                        gboolean   pulled)
{
	g_return_if_fail (LRG_IS_ACTION (self));
	self->now.pulled = pulled ? 1u : 0u;
}

LrgAction *
lrg_action_new (const LrgActionSpec  *spec,
                LrgCartridge         *cartridge,
                GError              **error)
{
	LrgAction *self;

	g_return_val_if_fail (spec != NULL, NULL);
	g_return_val_if_fail (LRG_IS_CARTRIDGE (cartridge), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!lrg_action_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_ACTION, NULL);
	self->spec = *spec;
	self->cartridge = g_object_ref (cartridge);
	lrg_cartridge_get_spec (cartridge, &self->round);
	lrg_action_set_seed (self, 0);
	fill (self, NULL, spec->capacity);
	/* the first chamber of a drum comes with the first pull */
	self->now.at = spec->capacity - 1u;
	return self;
}

/* ==========================================================================
 * State
 * ========================================================================== */

#define NOW_NUMBERS (12u)
#define NOW_WORDS   (20u)

static const gchar *
lrg_action_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "action";
}

/* all numbers beside those of Now, in one order */
static void
list_numbers (LrgAction *self,
              gdouble  **out)
{
	gdouble *const list[] = {
		&self->state.drag, &self->state.sticks, &self->state.bore, &self->state.block, &self->state.wall, &self->state.spring, &self->state.extractor,
		&self->state.lips, &self->state.primer, &self->shot.speed, &self->shot.time, &self->shot.peak, &self->shot.port, &self->shot.port_time, &self->shot.muzzle,
		&self->shot.hot, &self->shot.burnt, &self->shot.heat, &self->shot.where, &self->shot.push, &self->thrown.speed, &self->thrown.spin, &self->thrown.hot
	};

	G_STATIC_ASSERT (G_N_ELEMENTS (list) == 23);
	memcpy (out, list, sizeof list);
}

static void
lrg_action_save_state (LrgSimStateful *stateful,
                       LrgStateBuffer *buffer)
{
	LrgAction *self = LRG_ACTION (stateful);
	gdouble   *others[23];
	gdouble    numbers[NOW_NUMBERS];
	guint32    words[NOW_WORDS];
	guint      i;

	G_STATIC_ASSERT (sizeof (Now) == sizeof numbers + sizeof words);
	memcpy (numbers, &self->now, sizeof numbers);
	memcpy (words, &self->now.chamber, sizeof words);
	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	for (i = 0; i < NOW_NUMBERS; i++)
		lrg_state_buffer_write_double (buffer, numbers[i]);
	for (i = 0; i < NOW_WORDS; i++)
		lrg_state_buffer_write_uint32 (buffer, words[i]);
	for (i = 0; i < self->spec.capacity; i++)
		lrg_state_buffer_write_double (buffer, self->strengths[i]);
	list_numbers (self, others);
	for (i = 0; i < G_N_ELEMENTS (others); i++)
		lrg_state_buffer_write_double (buffer, *others[i]);
	lrg_state_buffer_write_uint64 (buffer, self->luck);
	lrg_state_buffer_write_uint8 (buffer, (self->shot.stuck ? 1u : 0u) | (self->thrown.live ? 2u : 0u));
}

static gboolean
lrg_action_load_state (LrgSimStateful  *stateful,
                       LrgStateBuffer  *buffer,
                       GError         **error)
{
	LrgAction    *self = LRG_ACTION (stateful);
	const guint32 version = lrg_state_buffer_read_uint32 (buffer);
	gdouble       numbers[NOW_NUMBERS];
	gdouble       strengths[MOST];
	gdouble       others[23];
	gdouble      *to[23];
	guint32       words[NOW_WORDS];
	guint64       luck;
	guint8        flags;
	Now           now;
	gboolean      good = version == STATE_VERSION;
	guint         i;

	for (i = 0; i < NOW_NUMBERS; i++)
		good = fabs (numbers[i] = lrg_state_buffer_read_double (buffer)) <= SENSE && good;
	for (i = 0; i < NOW_WORDS; i++)
		words[i] = lrg_state_buffer_read_uint32 (buffer);
	for (i = 0; i < self->spec.capacity; i++)
		good = fabs (strengths[i] = lrg_state_buffer_read_double (buffer)) <= SENSE && good;
	for (i = 0; i < G_N_ELEMENTS (others); i++)
		good = fabs (others[i] = lrg_state_buffer_read_double (buffer)) <= 1e11 && good;
	luck = lrg_state_buffer_read_uint64 (buffer);
	flags = lrg_state_buffer_read_uint8 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	memcpy (&now, numbers, sizeof numbers);
	memcpy (&now.chamber, words, sizeof words);
	/* what indexes something, or is a kind of something */
	good = good && now.chamber <= CHAMBER_SPENT && now.carries <= CHAMBER_SPENT && now.jam <= LRG_ACTION_JAM_NOT_CLOSED && now.hand <= LRG_ACTION_HAND_ROD &&
	       now.left <= self->spec.capacity && now.at < self->spec.capacity && now.x >= 0.0 && now.x <= self->spec.travel && fabs (now.v) <= 1e3 && now.link <= 1u && flags <= 3u;
	if (!good)
	{
		g_set_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE, "this is no state of such an action");
		return FALSE;
	}
	self->now = now;
	memcpy (self->strengths, strengths, self->spec.capacity * sizeof (gdouble));
	list_numbers (self, to);
	for (i = 0; i < G_N_ELEMENTS (others); i++)
		*to[i] = others[i];
	self->luck = luck;
	self->shot.stuck = (flags & 1u) != 0;
	self->thrown.live = (flags & 2u) != 0;
	return TRUE;
}

static void
lrg_action_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_action_get_state_id;
	iface->save_state = lrg_action_save_state;
	iface->load_state = lrg_action_load_state;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_action_finalize (GObject *object)
{
	LrgAction *self = LRG_ACTION (object);

	g_clear_object (&self->cartridge);
	G_OBJECT_CLASS (lrg_action_parent_class)->finalize (object);
}

static void
lrg_action_class_init (LrgActionClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_action_finalize;
}

static void
lrg_action_init (LrgAction *self)
{
	guint i;

	lrg_action_state_init (&self->state);
	self->now.falling = -1.0;
	self->now.kick_in = -1.0;
	self->now.let_go = TRUE;
	for (i = 0; i < MOST; i++)
		self->strengths[i] = -1.0;
}
