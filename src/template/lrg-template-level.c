/* lrg-template-level.c - a player of a template who is somebody in a level
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Nothing here is kept longer than a frame but by weak pointers: a level may lose its player,
 * their gun or all of itself at any time, and handlers of the hooks may bind another one.
 */

#include "config.h"

#include "lrg-template-level-private.h"

#include <math.h>
#include <raylib.h>
#include <string.h>

#include "../core/lrg-math3d.h"
#include "../explosive/lrg-grenade-component.h"
#include "../firearm/lrg-shooter-component-private.h"
#include "../input/lrg-input-action.h"
#include "../input/lrg-input-binding.h"
#include "../person/lrg-living-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"

#define RADIUS   (0.25f)     /* m of who walks */
#define UPRIGHT  (1.75f)     /* m */
#define STOOPS   (0.60f)     /* m that a crouch takes off */
#define PACE     (4.5f)      /* m/s2 that people set out with; a guess after sprinters' starts */
#define BRAKE    (7.0f)      /* and stop with */
#define LIES     (1.5f)      /* s on the ground without a living3d; a guess */
#define UP       (0.97f)     /* of the way to the eye: the finger goes to the trigger */
#define PULL     (0.10f)     /* s of a click */
#define LINGER   (1.2f)      /* s that a gun stays up after a shot */
#define TRIES    (8u)        /* then no hand gets it going */
#define THROW    (14.0f)     /* m/s */
#define FAR_AWAY (200.0f)    /* m, where nothing is hit */

/* ==========================================================================
 * Small things
 * ========================================================================== */

/* the right of who looks along @ahead */
static void
find_right (const gfloat *ahead,
            gfloat       *out)
{
	const gfloat size = MAX (hypotf (ahead[0], ahead[2]), 1e-6f);

	out[0] = -ahead[2] / size;
	out[1] = 0.0f;
	out[2] = ahead[0] / size;
}

static guint
own_body (LrgTemplateLevel *self)
{
	LrgComponent *body = lrg_entity3d_get_component (self->player, LRG_TYPE_RIGID_BODY_COMPONENT);

	return body != NULL ? lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body)) : LRG_PHYSICS_NO_BODY;
}

static gboolean
read_action (LrgTemplateLevel *self,
             LrgActionReading *out)
{
	LrgAction *action = self->guns && self->gun != NULL ? lrg_firearm_component_get_action (self->gun) : NULL;

	memset (out, 0, sizeof *out);
	if (action == NULL)
		return FALSE;
	lrg_action_read (action, out);
	return TRUE;
}

/* ==========================================================================
 * Who is who
 * ========================================================================== */

static void
on_slipped (LrgWalkerComponent *walker,
            guint               side,
            LrgTemplateLevel   *self)
{
	(void) walker;
	if (self->steps)
		self->hooks->slipped (self->owner, side);
}

static void
on_fell (LrgWalkerComponent *walker,
         LrgTemplateLevel   *self)
{
	(void) walker;
	if (!self->steps)
		return;
	self->lies = LIES;
	self->hooks->fell (self->owner);
}

static void
on_fired (LrgFirearmComponent *gun,
          gdouble              speed,
          gdouble              time,
          LrgTemplateLevel    *self)
{
	(void) gun;
	(void) speed;
	(void) time;
	if (self->guns)
		self->hooks->fired (self->owner);
}

static void
on_jammed (LrgFirearmComponent *gun,
           LrgActionJam         jam,
           LrgTemplateLevel    *self)
{
	(void) gun;
	if (self->guns)
		self->hooks->jammed (self->owner, jam);
}

static void
take_walker (LrgTemplateLevel   *self,
             LrgWalkerComponent *walker)
{
	if (self->walker == walker)
		return;
	if (self->walker != NULL)
	{
		g_signal_handler_disconnect (self->walker, self->on_slipped);
		g_signal_handler_disconnect (self->walker, self->on_fell);
	}
	g_set_weak_pointer (&self->walker, walker);
	self->lies = 0.0f;
	if (walker == NULL)
		return;
	self->on_slipped = g_signal_connect (walker, "slipped", G_CALLBACK (on_slipped), self);
	self->on_fell = g_signal_connect (walker, "fell", G_CALLBACK (on_fell), self);
}

static void
take_gun (LrgTemplateLevel    *self,
          LrgFirearmComponent *gun)
{
	if (self->gun == gun)
		return;
	if (self->gun != NULL)
	{
		/* nobody's finger is on it any more */
		lrg_firearm_component_set_trigger (self->gun, FALSE);
		g_signal_handler_disconnect (self->gun, self->on_fired);
		g_signal_handler_disconnect (self->gun, self->on_jammed);
	}
	g_set_weak_pointer (&self->gun, gun);
	self->reload = LRG_TEMPLATE_RELOAD_NONE;
	self->wants_shot = FALSE;
	self->pulls = self->lingers = 0.0f;
	if (gun == NULL)
		return;
	self->on_fired = g_signal_connect (gun, "fired", G_CALLBACK (on_fired), self);
	self->on_jammed = g_signal_connect (gun, "jammed", G_CALLBACK (on_jammed), self);
}

static void
let_go (LrgTemplateLevel *self)
{
	take_walker (self, NULL);
	take_gun (self, NULL);
	g_clear_weak_pointer (&self->shooter);
	g_clear_weak_pointer (&self->person);
	g_clear_weak_pointer (&self->player);
	g_clear_weak_pointer (&self->in_hand);
	self->n_grenades = 0;
	self->way[0] = self->way[1] = 0.0f;
	self->climbs = self->low = 0.0f;
	if (self->camera != NULL && self->world != NULL)
		(void) lrg_world3d_unregister_camera (self->world, LRG_CAMERA (self->camera));
	g_clear_object (&self->camera);
}

void
_lrg_template_level_init (LrgTemplateLevel            *self,
                          gpointer                     owner,
                          const LrgTemplateLevelHooks *hooks,
                          gboolean                     rolls)
{
	memset (self, 0, sizeof *self);
	self->owner = owner;
	self->hooks = hooks;
	self->rolls = rolls;
	self->steps_level = TRUE;
	self->view_kick = 0.5f;
	self->grip = BRAKE;
}

void
_lrg_template_level_clear (LrgTemplateLevel *self)
{
	let_go (self);
	g_clear_object (&self->controller);
	g_clear_object (&self->world);
	g_clear_pointer (&self->player_name, g_free);
	g_clear_pointer (&self->gun_name, g_free);
}

void
_lrg_template_level_bind (LrgTemplateLevel *self,
                          LrgWorld3D       *world,
                          const gchar      *player,
                          const gchar      *gun)
{
	/* the names may be our own */
	g_autofree gchar *who = g_strdup (player);
	g_autofree gchar *what = gun != NULL && *gun != '\0' ? g_strdup (gun) : NULL;

	/* another gun for the same player leaves them where they stand */
	if (self->world != world || g_strcmp0 (self->player_name, who) != 0)
	{
		let_go (self);
		if (self->controller != NULL)
			lrg_character_controller_set_physics (self->controller, NULL, 0);
	}
	g_set_object (&self->world, world);
	g_free (self->player_name);
	self->player_name = g_steal_pointer (&who);
	g_free (self->gun_name);
	self->gun_name = g_steal_pointer (&what);
}

/* Each grenade that the player carries, below them in the tree, stays in the pocket: it has no
 * body and is not seen.  Returns the first. */
static LrgEntity3D *
pocket (LrgTemplateLevel *self,
        LrgEntity3D      *entity,
        LrgEntity3D      *first)
{
	guint i;

	for (i = 0; i < lrg_entity3d_get_n_children (entity); i++)
	{
		LrgEntity3D  *child = lrg_entity3d_get_child (entity, i);
		LrgComponent *is = lrg_entity3d_get_component (child, LRG_TYPE_GRENADE_COMPONENT);
		gboolean      armed = FALSE;

		if (is == NULL)
		{
			first = pocket (self, child, first);
			continue;
		}
		g_object_get (is, "armed", &armed, NULL);
		if (child == self->in_hand || armed || lrg_grenade_component_has_gone_off (LRG_GRENADE_COMPONENT (is)))
			continue;
		lrg_entity3d_set_active (child, FALSE);
		self->n_grenades++;
		if (first == NULL)
			first = child;
	}
	return first;
}

gboolean
_lrg_template_level_find (LrgTemplateLevel *self,
                          LrgCamera3D      *camera)
{
	LrgEntity3D  *entity;
	LrgComponent *part;

	if (self->world == NULL || self->player_name == NULL || !(self->steps || self->guns || self->grenades || self->body))
	{
		if (self->player != NULL)
			let_go (self);
		return FALSE;
	}
	if (self->player != NULL && (lrg_entity3d_get_world (self->player) != self->world || g_strcmp0 (lrg_entity3d_get_name (self->player), self->player_name) != 0))
		let_go (self);
	if (self->player == NULL)
	{
		entity = lrg_world3d_find_by_name (self->world, self->player_name);
		if (entity == NULL)
			return FALSE;
		g_set_weak_pointer (&self->player, entity);
		self->moved_in = TRUE;
	}
	if (self->camera != camera && camera != NULL)
	{
		if (self->camera != NULL)
			(void) lrg_world3d_unregister_camera (self->world, LRG_CAMERA (self->camera));
		g_set_object (&self->camera, camera);
		/* before those that stand in the level: who plays sees and hears from here */
		lrg_world3d_register_camera (self->world, LRG_CAMERA (camera), G_MAXINT);
	}
	g_set_weak_pointer (&self->person, (LrgPersonComponent *) lrg_entity3d_get_component (self->player, LRG_TYPE_PERSON_COMPONENT));
	take_walker (self, self->steps ? (LrgWalkerComponent *) lrg_entity3d_get_component (self->player, LRG_TYPE_WALKER_COMPONENT) : NULL);
	g_set_weak_pointer (&self->shooter, self->guns ? (LrgShooterComponent *) lrg_entity3d_get_component (self->player, LRG_TYPE_SHOOTER_COMPONENT) : NULL);
	part = NULL;
	if (self->guns && self->gun_name != NULL)
	{
		entity = lrg_world3d_find_by_name (self->world, self->gun_name);
		part = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_FIREARM_COMPONENT) : NULL;
		if (part != NULL && self->shooter != NULL)
		{
			g_autofree gchar *held = NULL;

			g_object_get (self->shooter, "gun", &held, NULL);
			if (g_strcmp0 (held, self->gun_name) != 0)
				g_object_set (self->shooter, "gun", self->gun_name, NULL);
		}
	}
	else if (self->shooter != NULL)
		part = (LrgComponent *) lrg_shooter_component_get_gun (self->shooter);
	take_gun (self, (LrgFirearmComponent *) part);
	self->n_grenades = 0;
	if (self->grenades)
		(void) pocket (self, self->player, NULL);
	return TRUE;
}

gboolean
_lrg_template_level_is_on (LrgTemplateLevel *self)
{
	return self->player != NULL && self->world != NULL && (self->steps || self->guns || self->grenades || self->body);
}

gboolean
_lrg_template_level_has_gun (LrgTemplateLevel *self)
{
	return self->guns && self->gun != NULL && _lrg_template_level_is_on (self);
}

/* ==========================================================================
 * Input
 * ========================================================================== */

typedef struct
{
	const gchar     *name;
	GrlKey           key[2];
	gint             mouse;       /* a button of it, -1 for none */
	GrlGamepadButton button;
	gint             axis;        /* -1 for none */
	gboolean         positive;
	guint            whom;        /* 1 first person, 2 third person, 3 both */
	guint            what;        /* 0 always, 1 with guns, 2 with grenades */
} Binding;

static const Binding bindings[] = {
	{ "move-forward", { GRL_KEY_W, 0 }, -1, GRL_GAMEPAD_BUTTON_UNKNOWN, GRL_GAMEPAD_AXIS_LEFT_Y, FALSE, 3, 0 },
	{ "move-back", { GRL_KEY_S, 0 }, -1, GRL_GAMEPAD_BUTTON_UNKNOWN, GRL_GAMEPAD_AXIS_LEFT_Y, TRUE, 3, 0 },
	{ "move-left", { GRL_KEY_A, 0 }, -1, GRL_GAMEPAD_BUTTON_UNKNOWN, GRL_GAMEPAD_AXIS_LEFT_X, FALSE, 3, 0 },
	{ "move-right", { GRL_KEY_D, 0 }, -1, GRL_GAMEPAD_BUTTON_UNKNOWN, GRL_GAMEPAD_AXIS_LEFT_X, TRUE, 3, 0 },
	{ "jump", { GRL_KEY_SPACE, 0 }, -1, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN, -1, FALSE, 3, 0 },
	{ "sprint", { GRL_KEY_LEFT_SHIFT, 0 }, -1, GRL_GAMEPAD_BUTTON_LEFT_TRIGGER_1, -1, FALSE, 3, 0 },
	{ "crouch", { GRL_KEY_C, GRL_KEY_LEFT_CONTROL }, -1, GRL_GAMEPAD_BUTTON_RIGHT_FACE_RIGHT, -1, FALSE, 1, 0 },
	/* left control rolls there */
	{ "crouch", { GRL_KEY_C, 0 }, -1, GRL_GAMEPAD_BUTTON_RIGHT_THUMB, -1, FALSE, 2, 0 },
	{ "dodge", { GRL_KEY_LEFT_CONTROL, 0 }, -1, GRL_GAMEPAD_BUTTON_RIGHT_FACE_RIGHT, -1, FALSE, 2, 0 },
	{ "sneak", { GRL_KEY_LEFT_ALT, 0 }, -1, GRL_GAMEPAD_BUTTON_LEFT_FACE_DOWN, -1, FALSE, 3, 0 },
	{ "fire", { 0, 0 }, GRL_MOUSE_BUTTON_LEFT, GRL_GAMEPAD_BUTTON_UNKNOWN, GRL_GAMEPAD_AXIS_RIGHT_TRIGGER, TRUE, 3, 1 },
	{ "aim", { 0, 0 }, GRL_MOUSE_BUTTON_RIGHT, GRL_GAMEPAD_BUTTON_UNKNOWN, GRL_GAMEPAD_AXIS_LEFT_TRIGGER, TRUE, 3, 1 },
	{ "reload", { GRL_KEY_R, 0 }, -1, GRL_GAMEPAD_BUTTON_RIGHT_FACE_LEFT, -1, FALSE, 3, 1 },
	{ "hold-breath", { GRL_KEY_LEFT_SHIFT, 0 }, -1, GRL_GAMEPAD_BUTTON_LEFT_THUMB, -1, FALSE, 3, 1 },
	{ "grenade", { GRL_KEY_G, 0 }, -1, GRL_GAMEPAD_BUTTON_RIGHT_TRIGGER_1, -1, FALSE, 3, 2 },
};

/* An action that the game has already, with keys of its own, stays as it is. */
void
_lrg_template_level_add_actions (LrgTemplateLevel *self,
                                 LrgInputMap      *map)
{
	guint i, k;

	if (map == NULL || self->world == NULL || !(self->steps || self->guns || self->grenades || self->body))
		return;
	for (i = 0; i < G_N_ELEMENTS (bindings); i++)
	{
		const Binding             *binding = &bindings[i];
		g_autoptr(LrgInputAction)  action = NULL;

		if ((binding->whom & (self->rolls ? 2u : 1u)) == 0 || (binding->what == 1u && !self->guns) || (binding->what == 2u && !self->grenades)
		    || lrg_input_map_has_action (map, binding->name))
			continue;
		action = lrg_input_action_new (binding->name);
		for (k = 0; k < G_N_ELEMENTS (binding->key); k++)
			if (binding->key[k] != 0)
			{
				g_autoptr(LrgInputBinding) key = lrg_input_binding_new_keyboard (binding->key[k], LRG_INPUT_MODIFIER_NONE);

				lrg_input_action_add_binding (action, key);
			}
		if (binding->mouse >= 0)
		{
			g_autoptr(LrgInputBinding) mouse = lrg_input_binding_new_mouse_button ((GrlMouseButton) binding->mouse, LRG_INPUT_MODIFIER_NONE);

			lrg_input_action_add_binding (action, mouse);
		}
		if (binding->button != GRL_GAMEPAD_BUTTON_UNKNOWN)
		{
			g_autoptr(LrgInputBinding) button = lrg_input_binding_new_gamepad_button (0, binding->button);

			lrg_input_action_add_binding (action, button);
		}
		if (binding->axis >= 0)
		{
			g_autoptr(LrgInputBinding) axis = lrg_input_binding_new_gamepad_axis (0, (GrlGamepadAxis) binding->axis, 0.2f, binding->positive);

			lrg_input_action_add_binding (action, axis);
		}
		lrg_input_map_add_action (map, action);
	}
}

/* how far it is pushed, 0 to 1; a key is all of it */
static gfloat
read_push (LrgInputMap *map,
           const gchar *name)
{
	const gfloat value = lrg_input_map_is_down (map, name) ? lrg_input_map_get_value (map, name) : 0.0f;

	return lrg_input_map_is_down (map, name) ? (value > 0.0f ? MIN (value, 1.0f) : 1.0f) : 0.0f;
}

void
_lrg_template_level_read_input (LrgTemplateLevel      *self,
                                LrgInputMap           *map,
                                LrgTemplateLevelInput *out)
{
	memset (out, 0, sizeof *out);
	if (map == NULL)
		return;
	_lrg_template_level_add_actions (self, map);
	out->ahead = read_push (map, "move-forward") - read_push (map, "move-back");
	out->right = read_push (map, "move-right") - read_push (map, "move-left");
	{
		const gfloat size = hypotf (out->ahead, out->right);

		if (size > 1.0f)
		{
			out->ahead /= size;
			out->right /= size;
		}
	}
	out->jump = lrg_input_map_is_pressed (map, "jump");
	out->sprint = lrg_input_map_is_down (map, "sprint");
	out->crouch = lrg_input_map_is_down (map, "crouch");
	out->sneak = lrg_input_map_is_down (map, "sneak");
	out->dodge = self->rolls && lrg_input_map_is_pressed (map, "dodge");
	if (self->guns)
	{
		out->fire = lrg_input_map_is_down (map, "fire");
		out->aim = lrg_input_map_is_down (map, "aim");
		out->breath = out->aim && lrg_input_map_is_down (map, "hold-breath");
		out->reload = lrg_input_map_is_pressed (map, "reload");
	}
	if (self->grenades)
		out->grenade = lrg_input_map_is_down (map, "grenade");
}

/* ==========================================================================
 * Hands
 * ========================================================================== */

gboolean
_lrg_template_level_start_reload (LrgTemplateLevel *self)
{
	LrgActionReading now;
	LrgActionSpec    spec;
	LrgAction       *action;

	if (!read_action (self, &now) || self->reload != LRG_TEMPLATE_RELOAD_NONE)
		return FALSE;
	action = lrg_firearm_component_get_action (self->gun);
	lrg_action_get_spec (action, &spec);
	self->tries = 0;
	switch (lrg_action_get_remedy (action))
	{
	case LRG_ACTION_HAND_NONE:
		if (now.magazine && now.left >= spec.capacity)
			return FALSE;
		self->reload = now.magazine ? LRG_TEMPLATE_RELOAD_DROP : LRG_TEMPLATE_RELOAD_INSERT;
		break;
	case LRG_ACTION_HAND_RACK:
	case LRG_ACTION_HAND_TAP:
	case LRG_ACTION_HAND_PUSH:
	case LRG_ACTION_HAND_DROP:
	case LRG_ACTION_HAND_INSERT:
	case LRG_ACTION_HAND_RELEASE:
	case LRG_ACTION_HAND_POUND:
	case LRG_ACTION_HAND_ROD:
	default:
		/* something is wrong, or it is empty: the action knows what comes first */
		self->reload = LRG_TEMPLATE_RELOAD_REMEDY;
		break;
	}
	return TRUE;
}

/* the next thing that a hand does, once it is done with the last */
static void
go_on_reloading (LrgTemplateLevel       *self,
                 const LrgActionReading *now)
{
	LrgAction    *action = lrg_firearm_component_get_action (self->gun);
	LrgActionHand next;

	if (self->reload == LRG_TEMPLATE_RELOAD_NONE || now->hand != LRG_ACTION_HAND_NONE)
		return;
	switch (self->reload)
	{
	case LRG_TEMPLATE_RELOAD_DROP:
		if (now->magazine)
			(void) lrg_action_do (action, LRG_ACTION_HAND_DROP);
		self->reload = LRG_TEMPLATE_RELOAD_INSERT;
		break;
	case LRG_TEMPLATE_RELOAD_INSERT:
		if (!now->magazine)
			(void) lrg_action_do (action, LRG_ACTION_HAND_INSERT);
		self->reload = LRG_TEMPLATE_RELOAD_REMEDY;
		break;
	case LRG_TEMPLATE_RELOAD_REMEDY:
	case LRG_TEMPLATE_RELOAD_NONE:
	default:
		next = lrg_action_get_remedy (action);
		if (next == LRG_ACTION_HAND_NONE || self->tries++ >= TRIES)
			self->reload = LRG_TEMPLATE_RELOAD_NONE;
		else
			(void) lrg_action_do (action, next);
		break;
	}
}

static void
handle_gun (LrgTemplateLevel            *self,
            const LrgTemplateLevelInput *input,
            const gfloat                *aim_at,
            LrgAimStance                 stance,
            gfloat                       delta)
{
	const gboolean   runs = input->sprint && !input->aim && !input->fire && hypotf (input->ahead, input->right) > 0.1f;
	const gboolean   lies = self->lies > 0.0f;
	LrgActionReading now;
	gboolean         busy, up, pulled;

	/* the hand that has a grenade is not on the gun */
	const gboolean   fire = input->fire && self->in_hand == NULL && !lies;

	if (!read_action (self, &now))
		return;
	if (input->reload)
		(void) _lrg_template_level_start_reload (self);
	go_on_reloading (self, &now);
	busy = self->reload != LRG_TEMPLATE_RELOAD_NONE || now.hand != LRG_ACTION_HAND_NONE;
	if (fire && !self->fire_was)
		self->wants_shot = TRUE;
	self->fire_was = fire;
	if (busy || lies)
		self->wants_shot = FALSE;
	/* without somebody whose arms lift it, it is always up */
	up = self->shooter == NULL || self->person == NULL || _lrg_shooter_component_get_high (self->shooter) > UP;
	if (self->wants_shot && up)
	{
		self->wants_shot = FALSE;
		self->pulls = PULL;
	}
	pulled = !busy && !lies && ((fire && up) || self->pulls > 0.0f);
	self->pulls = MAX (self->pulls - delta, 0.0f);
	self->lingers = pulled ? LINGER : runs || lies ? 0.0f : MAX (self->lingers - delta, 0.0f);
	lrg_firearm_component_set_trigger (self->gun, pulled);
	if (self->shooter == NULL)
		return;
	self->raised = !lies && !runs && self->in_hand == NULL && (input->aim || fire || self->wants_shot || self->lingers > 0.0f || (self->rolls && !self->body));
	g_object_set (self->shooter, "raised", self->raised, "stance", stance, "holds-breath", input->breath, NULL);
	lrg_shooter_component_aim_at (self->shooter, aim_at);
}

gint
_lrg_template_level_get_rounds (LrgTemplateLevel *self)
{
	guint rounds = 0;

	if (self->gun != NULL)
		g_object_get (self->gun, "rounds", &rounds, NULL);
	return (gint) rounds;
}

/* The magazine gets what is not in the chamber. */
void
_lrg_template_level_set_rounds (LrgTemplateLevel *self,
                                gint              rounds)
{
	LrgActionReading now;

	if (read_action (self, &now))
		lrg_action_load (lrg_firearm_component_get_action (self->gun), NULL, (guint) MAX (rounds - (now.loaded ? 1 : 0), 0));
}

LrgActionJam
_lrg_template_level_get_jam (LrgTemplateLevel *self)
{
	LrgActionReading now;

	return read_action (self, &now) ? now.jam : LRG_ACTION_JAM_NONE;
}

void
_lrg_template_level_get_kick (LrgTemplateLevel *self,
                              gfloat           *out_left,
                              gfloat           *out_up)
{
	const gfloat share = self->view_kick * (gfloat) (180.0 / G_PI);
	LrgAim       aim;

	*out_left = *out_up = 0.0f;
	if (!self->guns || self->shooter == NULL || self->gun == NULL)
		return;
	lrg_shooter_component_get_aim (self->shooter, &aim);
	*out_left = share * (gfloat) aim.left;
	*out_up = share * (gfloat) aim.up;
}

/* ==========================================================================
 * Grenades
 * ========================================================================== */

/* where a hand holds it, or lets it go */
static void
find_hand (const gfloat *eye,
           const gfloat *ahead,
           gfloat        far,
           gfloat        above,
           gfloat       *out)
{
	gfloat right[3];
	guint  k;

	find_right (ahead, right);
	for (k = 0; k < 3; k++)
		out[k] = eye[k] + far * ahead[k] - 0.17f * right[k];
	out[1] += above;
}

static void
take_out (LrgTemplateLevel *self,
          LrgEntity3D      *grenade)
{
	LrgComponent *body = lrg_entity3d_get_component (grenade, LRG_TYPE_RIGID_BODY_COMPONENT);

	lrg_entity3d_set_active (grenade, TRUE);
	lrg_entity3d_set_visible (grenade, TRUE);
	/* what is held does not fall */
	if (body != NULL)
		lrg_rigid_body_component_set_gravity_factor (LRG_RIGID_BODY_COMPONENT (body), 0.0f);
	g_set_weak_pointer (&self->in_hand, grenade);
	self->takes = self->throws = 0.0f;
}

gboolean
_lrg_template_level_throw (LrgTemplateLevel *self,
                           const gfloat     *eye,
                           const gfloat     *ahead,
                           gfloat            speed)
{
	g_autoptr(LrgEntity3D) grenade = NULL;
	LrgGrenadeComponent   *is;
	LrgComponent          *body;
	gfloat                 from[3], way[3], velocity[3], far = 0.0f;
	guint                  k;

	if (!self->grenades || !_lrg_template_level_is_on (self))
		return FALSE;
	if (self->in_hand == NULL)
	{
		LrgEntity3D *next;

		self->n_grenades = 0;
		next = pocket (self, self->player, NULL);
		if (next == NULL)
			return FALSE;
		take_out (self, next);
	}
	grenade = g_object_ref (self->in_hand);
	g_clear_weak_pointer (&self->in_hand);
	is = (LrgGrenadeComponent *) lrg_entity3d_get_component (grenade, LRG_TYPE_GRENADE_COMPONENT);
	if (is == NULL || lrg_grenade_component_has_gone_off (is))
		return FALSE;
	find_hand (eye, ahead, 0.55f, 0.08f, from);
	/* not through a wall that they stand at */
	for (k = 0; k < 3; k++)
	{
		way[k] = from[k] - eye[k];
		far += way[k] * way[k];
	}
	far = MAX (sqrtf (far), 1e-3f);
	for (k = 0; k < 3; k++)
		way[k] /= far;
	if (_lrg_template_level_look (self, eye, way, 0.0f, far + 0.1f, from))
		for (k = 0; k < 3; k++)
			from[k] -= 0.1f * way[k];
	(void) lrg_entity3d_set_parent (grenade, lrg_world3d_get_root (self->world), TRUE);
	lrg_entity3d_set_world_position (grenade, from);
	body = lrg_entity3d_get_component (grenade, LRG_TYPE_RIGID_BODY_COMPONENT);
	if (body != NULL)
		lrg_rigid_body_component_set_gravity_factor (LRG_RIGID_BODY_COMPONENT (body), 1.0f);
	for (k = 0; k < 3; k++)
		velocity[k] = speed * ahead[k];
	/* people throw a little up, and with the way they go */
	velocity[0] += self->way[0];
	velocity[1] += 0.15f * speed;
	velocity[2] += self->way[1];
	(void) lrg_grenade_component_throw (is, velocity);
	self->throws = 0.35f;
	self->hooks->thrown (self->owner, grenade);
	return TRUE;
}

static void
handle_grenade (LrgTemplateLevel            *self,
                const LrgTemplateLevelInput *input,
                const gfloat                *eye,
                const gfloat                *ahead,
                gfloat                       delta)
{
	const gboolean pressed = input->grenade && !self->grenade_was;
	gfloat         at[3];

	self->grenade_was = input->grenade;
	if (self->throws > 0.0f)
	{
		self->throws -= delta;
		find_hand (eye, ahead, 0.62f, 0.05f, at);
		if (self->person != NULL)
			(void) lrg_person_component_reach (self->person, "hand.L", self->throws > 0.0f ? at : NULL, self->throws > 0.0f ? 0.1f : 0.3f);
	}
	if (!self->grenades)
		return;
	if (pressed && self->in_hand == NULL && self->lies <= 0.0f)
	{
		LrgEntity3D *next;

		self->n_grenades = 0;
		next = pocket (self, self->player, NULL);
		if (next != NULL)
			take_out (self, next);
	}
	if (self->in_hand == NULL)
		return;
	{
		LrgGrenadeComponent *is = (LrgGrenadeComponent *) lrg_entity3d_get_component (self->in_hand, LRG_TYPE_GRENADE_COMPONENT);

		if (is == NULL || lrg_grenade_component_has_gone_off (is))
		{
			g_clear_weak_pointer (&self->in_hand);
			self->throws = 0.01f;
			return;
		}
		/* the finger that would shoot lets the lever go: the fuse burns in the hand */
		if (input->fire)
			(void) lrg_grenade_component_arm (is);
	}
	self->takes += delta;
	if (!input->grenade)
	{
		(void) _lrg_template_level_throw (self, eye, ahead, THROW);
		return;
	}
	find_hand (eye, ahead, 0.42f, -0.13f, at);
	if (self->person != NULL)
	{
		(void) lrg_person_component_reach (self->person, "hand.L", at, 0.2f);
		/* it comes with the hand */
		lrg_entity3d_set_visible (self->in_hand, self->takes > 0.2f);
	}
	{
		LrgComponent *body = lrg_entity3d_get_component (self->in_hand, LRG_TYPE_RIGID_BODY_COMPONENT);
		const gfloat  still[3] = { 0.0f, 0.0f, 0.0f };

		if (body != NULL)
			lrg_rigid_body_component_set_linear_velocity (LRG_RIGID_BODY_COMPONENT (body), still);
	}
	lrg_entity3d_set_world_position (self->in_hand, at);
}

void
_lrg_template_level_handle (LrgTemplateLevel            *self,
                            const LrgTemplateLevelInput *input,
                            const gfloat                *eye,
                            const gfloat                *ahead,
                            const gfloat                *aim_at,
                            LrgAimStance                 stance,
                            gfloat                       delta)
{
	handle_gun (self, input, aim_at, stance, delta);
	handle_grenade (self, input, eye, ahead, delta);
}

/* ==========================================================================
 * Feet
 * ========================================================================== */

static void
run_level (LrgTemplateLevel *self,
           gfloat            delta)
{
	g_autoptr(LrgWorld3D) world = self->steps_level && self->world != NULL ? g_object_ref (self->world) : NULL;

	self->stepped += (gdouble) delta;
	if (world != NULL)
		lrg_world3d_step (world, delta);
}

/* whether physics has them, after a fall with a living3d */
static gboolean
is_held (LrgTemplateLevel *self)
{
	LrgComponent *living = lrg_entity3d_get_component (self->player, LRG_TYPE_LIVING_COMPONENT);

	return living != NULL && lrg_living_component_get_body (LRG_LIVING_COMPONENT (living)) != NULL;
}

/* who lies there gets up: by themselves with a living3d, else after a while */
static void
get_up (LrgTemplateLevel *self,
        gfloat            delta)
{
	LrgComponent *living = lrg_entity3d_get_component (self->player, LRG_TYPE_LIVING_COMPONENT);

	if (self->lies <= 0.0f || self->walker == NULL)
		return;
	if (lrg_walker_component_get_speed (self->walker, 1.0) > 0.0)
	{
		self->lies = 0.0f;
		return;
	}
	if (living != NULL && lrg_component_get_enabled (living))
	{
		/* it may not be switched on in this level; then nobody else ends it */
		if (is_held (self))
			self->lies = LIES;
	}
	self->lies -= delta;
	if (self->lies <= 0.0f)
	{
		self->lies = 0.0f;
		lrg_walker_component_get_up (self->walker);
	}
}

static LrgCharacterController *
ensure_controller (LrgTemplateLevel *self,
                   LrgDynamicsWorld *physics)
{
	if (self->controller == NULL)
		self->controller = lrg_character_controller_new (RADIUS, UPRIGHT);
	if (lrg_character_controller_get_physics (self->controller) != physics)
		lrg_character_controller_set_physics (self->controller, physics, LRG_PHYSICS_LAYERS_ALL);
	lrg_character_controller_set_ignore_body (self->controller, own_body (self));
	return self->controller;
}

gboolean
_lrg_template_level_can_stand (LrgTemplateLevel *self,
                               const gfloat     *pos)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (self->world);

	if (!self->steps || physics == NULL)
		return TRUE;
	return lrg_character_controller_can_stand (ensure_controller (self, physics), pos, UPRIGHT);
}

/* What soles and ground hold: on ice nobody sets out, turns or stops at once.  While both feet
 * are in the air it is that of the last one. */
static gfloat
find_grip (LrgTemplateLevel *self)
{
	LrgStride *stride = self->walker != NULL ? lrg_walker_component_get_stride (self->walker) : NULL;
	gdouble    holds = 0.0;
	gfloat     mass = 75.0f;
	guint      i, n = 0;

	if (stride == NULL)
		return BRAKE;
	for (i = 0; i < 2u; i++)
	{
		LrgStrideFoot foot;

		if (!lrg_stride_get_foot (stride, i, &foot) || !foot.down)
			continue;
		holds += foot.holds;
		n++;
	}
	if (n == 0)
		return self->grip;
	g_object_get (self->walker, "mass", &mass, NULL);
	/* clothes hold better than soles that slide */
	return MAX ((gfloat) holds / mass, self->lies > 0.0f ? 2.5f : 0.3f);
}

/* a step on the feet of the level */
static void
take_steps (LrgTemplateLevel *self,
            LrgDynamicsWorld *physics,
            gfloat           *pos,
            gfloat           *fall,
            gboolean         *grounded,
            const gfloat     *wish,
            gfloat            gravity,
            gfloat            delta)
{
	LrgCharacterController *controller = ensure_controller (self, physics);
	const gfloat            wanted = hypotf (wish[0], wish[1]);
	const gfloat            gets = self->walker != NULL ? (gfloat) lrg_walker_component_get_speed (self->walker, (gdouble) wanted) : wanted;
	const gboolean          was = *grounded;
	const gfloat            y = pos[1];
	gfloat                  more[2], motion[3], size, most;
	LrgCharacterMove        moved;
	guint                   k;

	/* nobody is at once as fast as they want, and nobody turns round in the air */
	for (k = 0; k < 2; k++)
		more[k] = (wanted > 1e-4f ? wish[k] / wanted * gets : 0.0f) - self->way[k];
	size = hypotf (more[0], more[1]);
	if (was)
		self->grip = find_grip (self);
	most = (!was ? 1.0f : MIN (gets < hypotf (self->way[0], self->way[1]) ? BRAKE : PACE, self->grip)) * delta;
	for (k = 0; k < 2; k++)
		self->way[k] += more[k] * (size > most ? most / size : 1.0f);
	*fall = was && *fall <= 0.0f ? -gravity * delta : *fall - gravity * delta;
	motion[0] = self->way[0] * delta;
	motion[1] = *fall * delta;
	motion[2] = self->way[1] * delta;
	lrg_character_controller_set_height (controller, UPRIGHT - STOOPS * self->low);
	memset (&moved, 0, sizeof moved);
	if (!lrg_character_controller_move (controller, pos, motion, was && *fall <= 0.0f, &moved))
		return;
	if (moved.hit_wall && delta > 0.0f)
	{
		/* who runs into a wall does not go on beyond its end as fast as before */
		self->way[0] = (moved.position[0] - pos[0]) / delta;
		self->way[1] = (moved.position[2] - pos[2]) / delta;
	}
	memcpy (pos, moved.position, 3 * sizeof (gfloat));
	*grounded = moved.grounded;
	if (moved.grounded || (moved.hit_ceiling && *fall > 0.0f))
		*fall = moved.grounded ? MIN (*fall, 0.0f) : 0.0f;
	/* the body goes smoothly up what the feet take at once */
	if (was && moved.grounded)
		self->climbs = CLAMP (self->climbs + pos[1] - y, -0.4f, 0.4f);
	self->climbs *= expf (-12.0f * delta);
}

gfloat
_lrg_template_level_walk (LrgTemplateLevel *self,
                          gfloat           *pos,
                          gfloat           *fall,
                          gboolean         *grounded,
                          const gfloat     *wish,
                          gfloat            turn,
                          gboolean          crouch,
                          gboolean          sneak,
                          gfloat            gravity,
                          gfloat            delta)
{
	const gfloat axis[3] = { 0.0f, 1.0f, 0.0f };
	gfloat       landed = 0.0f, scale, step;
	guint        n = 1, i;

	if (!_lrg_template_level_is_on (self) || !(delta > 0.0f))
		return 0.0f;
	/* nobody walks in a level that stands still, and all go slower in one that does */
	scale = !self->steps_level ? 1.0f : lrg_world3d_get_paused (self->world) ? 0.0f : lrg_world3d_get_time_scale (self->world);
	/* a slow picture has more than one step of the level: feet want to see each, not one
	 * that jumps and one that stands */
	if (self->steps_level && scale > 0.0f)
		n = MAX ((guint) ceilf (delta * scale / lrg_world3d_get_fixed_step (self->world) - 0.01f), 1u);
	step = delta / (gfloat) n;
	for (i = 0; i < n && _lrg_template_level_is_on (self); i++)
	{
		LrgDynamicsWorld *physics = lrg_world3d_get_physics (self->world);
		const gfloat      dt = step * scale;

		self->low += CLAMP ((crouch ? 1.0f : 0.0f) - self->low, -3.5f * dt, 3.5f * dt);
		if (self->walker != NULL)
			g_object_set (self->walker, "crouch", self->low * self->low * (3.0f - 2.0f * self->low), "care", sneak ? 1.0f : crouch ? 0.4f : 0.0f, NULL);
		get_up (self, dt);
		if (is_held (self))
		{
			/* they are where physics has them */
			lrg_entity3d_get_world_position (self->player, pos);
			self->way[0] = self->way[1] = self->climbs = 0.0f;
			*fall = 0.0f;
			*grounded = TRUE;
		}
		else
		{
			const gboolean was = *grounded;
			const gfloat   falls = *fall;
			gfloat         q[4], at[3];

			if (self->steps && physics != NULL)
				take_steps (self, physics, pos, fall, grounded, wish, gravity, dt);
			else
			{
				/* as a template does it alone: at once, on a floor at 0 */
				self->way[0] = wish[0];
				self->way[1] = wish[1];
				pos[0] += wish[0] * dt;
				pos[2] += wish[1] * dt;
				*fall -= gravity * dt;
				pos[1] += *fall * dt;
				*grounded = pos[1] <= 0.0f;
				if (*grounded)
					pos[1] = *fall = 0.0f;
			}
			if (*grounded && !was)
				landed = MAX (landed, -falls);
			lrg_math3d_quat_from_axis_angle (axis, (turn - 90.0f) * (gfloat) (G_PI / 180.0), q);
			memcpy (at, pos, sizeof at);
			at[1] -= self->climbs;
			lrg_entity3d_set_world_position (self->player, at);
			lrg_entity3d_set_world_rotation (self->player, q);
		}
		run_level (self, step);
	}
	return landed;
}

void
_lrg_template_level_finish (LrgTemplateLevel *self,
                            gfloat            delta)
{
	const gdouble left = (gdouble) delta - self->stepped;

	if (left > 1e-5)
		run_level (self, (gfloat) left);
	self->stepped = 0.0;
	self->moved_in = FALSE;
}

/* ==========================================================================
 * Eyes
 * ========================================================================== */

gboolean
_lrg_template_level_get_eye (LrgTemplateLevel *self,
                             gfloat           *out)
{
	/* the right one: that is where a shooter3d has the sights */
	return self->person != NULL && lrg_person_component_get_bone_position (self->person, "eye.R", out);
}

gboolean
_lrg_template_level_look (LrgTemplateLevel *self,
                          const gfloat     *from,
                          const gfloat     *ahead,
                          gfloat            skip,
                          gfloat            far,
                          gfloat           *out)
{
	LrgDynamicsWorld *physics = self->world != NULL ? lrg_world3d_get_physics (self->world) : NULL;
	gfloat            start[3];
	LrgRayHit         hit;
	gboolean          is;
	guint             k;

	if (!(far > 0.0f))
		far = FAR_AWAY;
	for (k = 0; k < 3; k++)
		start[k] = from[k] + skip * ahead[k];
	is = physics != NULL && far > skip && lrg_dynamics_world_raycast (physics, start, ahead, far - skip, LRG_PHYSICS_LAYERS_ALL, self->player != NULL ? own_body (self) : LRG_PHYSICS_NO_BODY, &hit);
	for (k = 0; k < 3; k++)
		out[k] = from[k] + (is ? skip + hit.fraction : far) * ahead[k];
	return is;
}

void
_lrg_template_level_draw_hands (LrgTemplateLevel *self,
                                gboolean          rounds)
{
	const gint width = GetScreenWidth ();
	const gint height = GetScreenHeight ();
	gchar      text[32];

	if (!_lrg_template_level_is_on (self))
		return;
	if (rounds && _lrg_template_level_has_gun (self))
	{
		g_snprintf (text, sizeof text, "%d", _lrg_template_level_get_rounds (self));
		DrawText (text, width - 100, height - 80, 32, WHITE);
	}
	if (self->grenades && (self->n_grenades > 0 || self->in_hand != NULL))
	{
		g_snprintf (text, sizeof text, "grenades %u", self->n_grenades + (self->in_hand != NULL ? 1u : 0u));
		DrawText (text, width - 40 - MeasureText (text, 20), height - 112, 20, WHITE);
	}
	if (_lrg_template_level_has_gun (self) && self->reload == LRG_TEMPLATE_RELOAD_NONE && _lrg_template_level_get_jam (self) != LRG_ACTION_JAM_NONE)
		DrawText ("JAMMED", (width - MeasureText ("JAMMED", 20)) / 2, height / 2 + 40, 20, ORANGE);
}
