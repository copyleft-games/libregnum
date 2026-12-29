/* lrg-creature-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The join between a creature of LrgLife and an entity of a level.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../lrg-log.h"
#include "../world3d/components/lrg-audio-source-component.h"
#include "../replay/lrg-sim-stateful.h"
#include "../world3d/components/lrg-ai-component.h"
#include "../world3d/components/lrg-nav-agent-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-creature-component-private.h"
#include "lrg-life-brain.h"
#include "lrg-life-private.h"
#include "lrg-life-land-private.h"

#define TURNS     6.0        /* radians a second at most, where an agent takes it: a guess */
#define STEP_UP   0.6f        /* m that it steps up or down in one go */
#define FAR_DOWN  4.0f        /* m that it looks for ground below that */

struct _LrgCreatureComponent
{
	LrgComponent parent_instance;

	gchar      *species;
	gchar      *path;
	gboolean    guided;
	gfloat      lift;
	gfloat      facing;
	gboolean    turns;
	gchar      *routine;
	gchar      *routine_path;

	LrgSpecies *is;
	gchar      *said;             /* the file or name that could not be had */
	gchar      *name;
	LrgLife    *life;             /* weak */
	guint       id;
	gdouble     was[3];           /* where its feet were at the last report */
	gboolean    has_been;
	gdouble     asked[3];         /* where its agent was sent */
	gboolean    has_asked;
	gboolean    bred;             /* made for one of an ecology */
	/* of a guest */
	gboolean    hidden;           /* its entity is off while the server has not told of it */
	gboolean    stilled;          /* and its agent, for the server moves it */
};

G_DEFINE_FINAL_TYPE (LrgCreatureComponent, lrg_creature_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_SPECIES,
	PROP_SPECIES_PATH,
	PROP_GUIDED,
	PROP_LIFT,
	PROP_FACING,
	PROP_TURNS,
	PROP_ROUTINE,
	PROP_ROUTINE_PATH,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

enum
{
	SIGNAL_ACTION,
	SIGNAL_DIED,
	SIGNAL_CALLED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ==========================================================================
 * For life3d
 * ========================================================================== */

/* Reads its routine; all who have the same one share it. */
static void
set_routine (LrgCreatureComponent *self)
{
	const gboolean        by_path = self->routine_path != NULL && *self->routine_path != '\0';
	g_autoptr(LrgRoutine) routine = NULL;
	g_autoptr(GError)     error = NULL;

	if (!by_path && (self->routine == NULL || *self->routine == '\0'))
	{
		(void) lrg_life_set_routine (self->life, self->id, NULL);
		return;
	}
	if (!by_path && lrg_life_set_routine (self->life, self->id, self->routine))
		return;
	routine = by_path ? lrg_routine_new_from_file (self->routine_path, &error) : lrg_routine_new_named (self->routine, &error);
	if (routine == NULL)
	{
		g_warning ("LrgCreatureComponent: %s", error->message);
		return;
	}
	/* one of that name is there already: it is taken for the same */
	(void) lrg_life_add_routine (self->life, routine, NULL);
	(void) lrg_life_set_routine (self->life, self->id, lrg_routine_get_name (routine));
}

void
_lrg_creature_component_enter (LrgCreatureComponent *self,
                               LrgLife              *life,
                               guint                 id)
{
	_lrg_creature_component_join (self, life, id);
	if (self->routine != NULL || self->routine_path != NULL)
		set_routine (self);
}

void
_lrg_creature_component_join (LrgCreatureComponent *self,
                              LrgLife              *life,
                              guint                 id)
{
	g_set_weak_pointer (&self->life, life);
	self->id = life != NULL ? id : 0;
	self->has_been = FALSE;
	self->has_asked = FALSE;
}

const gchar *
_lrg_creature_component_get_name (LrgCreatureComponent *self)
{
	return self->name;
}

void
_lrg_creature_component_set_name (LrgCreatureComponent *self,
                                  const gchar          *name)
{
	(void) g_set_str (&self->name, name);
}

gboolean
_lrg_creature_component_is_bred (LrgCreatureComponent *self)
{
	return self->bred;
}

void
_lrg_creature_component_set_bred (LrgCreatureComponent *self)
{
	self->bred = TRUE;
}

LrgSpecies *
_lrg_creature_component_ensure_species (LrgCreatureComponent *self,
                                        LrgLife              *life)
{
	const gchar       *want = self->path != NULL && *self->path != '\0' ? self->path : self->species;
	g_autoptr(GError)  error = NULL;
	LrgSpecies        *had;

	/* another life may not have it yet, or one of its own by that name */
	if (self->is != NULL)
	{
		had = lrg_life_get_species (life, lrg_species_get_name (self->is));
		if (had == NULL)
			(void) lrg_life_add_species (life, self->is, NULL);
		else
			(void) g_set_object (&self->is, had);
		return self->is;
	}
	if (want == NULL || *want == '\0' || g_strcmp0 (want, self->said) == 0)
		return NULL;
	if (want == self->path)
	{
		g_autoptr(LrgSpecies) read = lrg_species_new_from_file (want, &error);

		/* those of one file are one species */
		if (read != NULL)
		{
			had = lrg_life_get_species (life, lrg_species_get_name (read));
			self->is = had != NULL ? g_object_ref (had) : g_steal_pointer (&read);
		}
	}
	else
	{
		had = lrg_life_get_species (life, want);
		self->is = had != NULL ? g_object_ref (had) : lrg_species_new_named (want, &error);
	}
	if (self->is != NULL && !lrg_life_add_species (life, self->is, &error))
		g_clear_object (&self->is);
	if (self->is == NULL)
	{
		(void) g_set_str (&self->said, want);
		g_warning ("LrgCreatureComponent: %s", error->message);
	}
	return self->is;
}

void
_lrg_creature_component_get_feet (LrgCreatureComponent *self,
                                  gdouble              *out)
{
	gfloat at[3] = { 0.0f, 0.0f, 0.0f };

	lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (self)), at);
	out[0] = (gdouble) at[0];
	out[1] = (gdouble) at[1] - (gdouble) self->lift;
	out[2] = (gdouble) at[2];
}

static LrgNavAgentComponent *
find_agent (LrgCreatureComponent *self)
{
	LrgComponent *agent = lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (self)), LRG_TYPE_NAV_AGENT_COMPONENT);

	return agent != NULL && lrg_component_get_enabled (agent) && lrg_nav_agent_get_mesh (lrg_nav_agent_component_get_agent (LRG_NAV_AGENT_COMPONENT (agent))) != NULL
	       ? LRG_NAV_AGENT_COMPONENT (agent)
	       : NULL;
}

gboolean
_lrg_creature_component_is_hidden (LrgCreatureComponent *self)
{
	return self->hidden;
}

/* What the server moves goes by no agent; who is out of sight is not there. */
void
_lrg_creature_component_obey (LrgCreatureComponent *self,
                              gboolean              told)
{
	g_autoptr(LrgEntity3D)  entity = NULL;
	g_autoptr(LrgComponent) agent = NULL;
	gboolean                hide;

	/* who hears that something is switched off may take all of it away */
	if (lrg_component_get_entity (LRG_COMPONENT (self)) == NULL || (!told && !self->hidden && !self->stilled))
		return;
	entity = g_object_ref (lrg_component_get_entity (LRG_COMPONENT (self)));
	agent = lrg_entity3d_get_component (entity, LRG_TYPE_NAV_AGENT_COMPONENT);
	if (agent != NULL)
		(void) g_object_ref (agent);
	told = told && !self->guided && self->life != NULL;
	if (told && agent != NULL && lrg_component_get_enabled (agent))
	{
		self->stilled = TRUE;
		lrg_component_set_enabled (agent, FALSE);
	}
	hide = told && self->life != NULL && _lrg_life_find_creature (self->life, self->id) == NULL;
	if (hide != self->hidden)
	{
		/* before it is off: the level lets those go that somebody else switched off */
		self->hidden = hide;
		lrg_entity3d_set_active (entity, !hide);
	}
	if (told || !self->stilled)
		return;
	self->stilled = FALSE;
	if (agent != NULL)
	{
		lrg_component_set_enabled (agent, TRUE);
		_lrg_creature_component_set_down (self);
	}
}

void
_lrg_creature_component_report (LrgCreatureComponent *self,
                                gdouble               step)
{
	gdouble  feet[3];
	gdouble  velocity[3] = { 0.0, 0.0, 0.0 };
	gdouble  heading[3];
	gfloat   ahead[3] = { 0.0f, 0.0f, 0.0f };
	gfloat   rotation[4];
	gdouble  around;
	guint    k;

	/* what another one did may have taken it out of the life */
	if (self->life == NULL)
		return;
	/* the server moves it, unless the game has put it somewhere itself */
	if (!self->guided && _lrg_life_is_told (self->life))
		return;
	if (!self->guided && find_agent (self) == NULL)
	{
		/* its agent may have been taken from it */
		_lrg_life_set_guided (self->life, self->id, FALSE);
		return;
	}
	_lrg_creature_component_get_feet (self, feet);
	for (k = 0; self->has_been && k < 3; k++)
		velocity[k] = (feet[k] - self->was[k]) / step;
	/* set down somewhere else it did not run there */
	if (velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2] > 100.0 * 100.0)
		memset (velocity, 0, sizeof velocity);
	memcpy (self->was, feet, sizeof self->was);
	self->has_been = TRUE;
	/* where its agent takes it, it turns by itself */
	if (!self->guided && self->turns)
	{
		const Creature *c = _lrg_life_find_creature (self->life, self->id);

		if (!lrg_life_put (self->life, self->id, feet, velocity, c != NULL ? c->heading : NULL) && !lrg_life_is_away (self->life, self->id))
			_lrg_creature_component_join (self, NULL, 0);
		return;
	}
	/* forward is -Z, turned by what the model has askew */
	lrg_entity3d_get_world_rotation (lrg_component_get_entity (LRG_COMPONENT (self)), rotation);
	ahead[0] = -2.0f * (rotation[0] * rotation[2] + rotation[3] * rotation[1]);
	ahead[2] = -(1.0f - 2.0f * (rotation[0] * rotation[0] + rotation[1] * rotation[1]));
	around = -(gdouble) self->facing * LRG_DET_PI / 180.0;
	heading[0] = (gdouble) ahead[0] * lrg_det_cos (around) + (gdouble) ahead[2] * lrg_det_sin (around);
	heading[1] = 0.0;
	heading[2] = -(gdouble) ahead[0] * lrg_det_sin (around) + (gdouble) ahead[2] * lrg_det_cos (around);
	/* one that was sent away comes back to this body */
	if (!lrg_life_put (self->life, self->id, feet, velocity, heading) && !lrg_life_is_away (self->life, self->id))
		_lrg_creature_component_join (self, NULL, 0);
}

/* The ground under a place, or @y where there is none near. */
static gdouble
find_ground (LrgCreatureComponent *self,
             LrgDynamicsWorld     *physics,
             const gdouble        *at)
{
	const gfloat from[3] = { (gfloat) at[0], (gfloat) at[1] + STEP_UP, (gfloat) at[2] };
	const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	LrgWorld3D  *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	guint        own = G_MAXUINT;
	guint        round;
	LrgRayHit    hit;
	gfloat       land;
	const gboolean has_land = world != NULL && _lrg_life_land_height (world, (gfloat) at[0], (gfloat) at[2], &land);

	for (round = 0; round < 3 && physics != NULL; round++)
	{
		LrgEntity3D *what;

		if (!lrg_dynamics_world_raycast (physics, from, down, STEP_UP + FAR_DOWN, G_MAXUINT32, own, &hit))
			break;
		what = lrg_world3d_find_body_entity (world, hit.body);
		if (what == NULL || lrg_entity3d_get_component (what, LRG_TYPE_CREATURE_COMPONENT) == NULL)
		{
			const gfloat y = from[1] - hit.fraction;

			/* a bridge is over the land, a cellar under it */
			return (gdouble) (has_land && land > y && land <= from[1] ? land : y);
		}
		/* not onto its own back */
		own = hit.body;
	}
	/* with nothing else to stand on the land has it, however wrong its height was; but in
	 * the first steps of a level the floors are not there yet */
	return has_land && self->life->steps > 2u ? (gdouble) land : at[1];
}

/* Turns the entity to where the creature looks. */
static void
show_heading (LrgCreatureComponent *self,
              LrgEntity3D          *entity,
              const gdouble        *heading)
{
	/* forward is -Z */
	const gdouble half = 0.5 * (lrg_det_atan2 (-heading[0], -heading[2]) + (gdouble) self->facing * LRG_DET_PI / 180.0);
	const gfloat  rotation[4] = { 0.0f, (gfloat) lrg_det_sin (half), 0.0f, (gfloat) lrg_det_cos (half) };

	lrg_entity3d_set_world_rotation (entity, rotation);
}

/* An agent has its entity look along +Z where it goes, a creature along -Z and with a model
 * that may be askew: so the creature turns itself to where its agent takes it. */
static void
turn_with (LrgCreatureComponent *self,
           LrgEntity3D          *entity,
           LrgNavAgentComponent *agent,
           const Creature       *c,
           gdouble               step)
{
	gboolean by_agent = FALSE;
	gfloat   velocity[3];
	gdouble  heading[3] = { c->heading[0], 0.0, c->heading[2] };
	gdouble  speed;

	g_object_get (agent, "update-rotation", &by_agent, NULL);
	if (by_agent)
		g_object_set (agent, "update-rotation", FALSE, NULL);
	lrg_nav_agent_get_velocity (lrg_nav_agent_component_get_agent (agent), velocity);
	speed = sqrt ((gdouble) velocity[0] * (gdouble) velocity[0] + (gdouble) velocity[2] * (gdouble) velocity[2]);
	if (speed > 0.1)
	{
		const gdouble way[2] = { (gdouble) velocity[0] / speed, (gdouble) velocity[2] / speed };
		const gdouble off = lrg_det_atan2 (heading[0] * way[1] - heading[2] * way[0], heading[0] * way[0] + heading[2] * way[1]);
		const gdouble by = CLAMP (off, -TURNS * step, TURNS * step);
		const gdouble x = heading[0];
		const gdouble is = lrg_det_cos (by);
		const gdouble over = lrg_det_sin (by);
		gdouble       length;

		heading[0] = x * is - heading[2] * over;
		heading[2] = x * over + heading[2] * is;
		length = sqrt (heading[0] * heading[0] + heading[2] * heading[2]);
		heading[0] /= length;
		heading[2] /= length;
		_lrg_life_set_heading (self->life, self->id, heading);
	}
	show_heading (self, entity, heading);
}

void
_lrg_creature_component_follow (LrgCreatureComponent *self,
                                gdouble               step,
                                LrgDynamicsWorld     *physics)
{
	LrgEntity3D          *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgNavAgentComponent *agent;
	const Creature       *c;
	guint                 k;

	if (self->life == NULL || entity == NULL)
		return;
	c = _lrg_life_find_creature (self->life, self->id);
	if (c == NULL || self->guided)
		return;
	agent = find_agent (self);
	if (agent != NULL)
	{
		gfloat goal[3];

		/* those who live together do not block a door for good */
		if (!lrg_nav_agent_get_right_of_way (lrg_nav_agent_component_get_agent (agent)))
			lrg_nav_agent_set_right_of_way (lrg_nav_agent_component_get_agent (agent), TRUE);
		if (self->turns && c->alive)
			turn_with (self, entity, agent, c, step);
		if (!(c->pace > 0.0))
		{
			if (self->has_asked)
				lrg_nav_agent_component_stop (agent);
			self->has_asked = FALSE;
			return;
		}
		lrg_nav_agent_set_max_speed (lrg_nav_agent_component_get_agent (agent), c->held > 0.0 ? 0.0f : (gfloat) c->pace);
		/* a goal that moved a little is no new one: finding a way costs */
		if (self->has_asked && life_far (self->asked, c->goal) < 0.5)
			return;
		for (k = 0; k < 3; k++)
			goal[k] = (gfloat) c->goal[k];
		if (lrg_nav_agent_component_set_destination (agent, goal))
		{
			memcpy (self->asked, c->goal, sizeof self->asked);
			self->has_asked = TRUE;
		}
		return;
	}
	{
		gdouble at[3];
		gfloat  place[3];

		memcpy (at, c->at, sizeof at);
		at[1] = find_ground (self, physics, at);
		_lrg_life_set_level (self->life, self->id, at[1]);
		place[0] = (gfloat) at[0];
		place[1] = (gfloat) at[1] + self->lift;
		place[2] = (gfloat) at[2];
		lrg_entity3d_set_world_position (entity, place);
		if (self->turns && c->alive)
			show_heading (self, entity, c->heading);
	}
}

void
_lrg_creature_component_set_down (LrgCreatureComponent *self)
{
	LrgEntity3D          *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	const Creature       *c = self->life != NULL ? _lrg_life_find_creature (self->life, self->id) : NULL;
	LrgNavAgentComponent *agent;
	gfloat                place[3];

	if (entity == NULL || c == NULL)
		return;
	place[0] = (gfloat) c->at[0];
	place[1] = (gfloat) c->at[1];
	place[2] = (gfloat) c->at[2];
	agent = find_agent (self);
	if (agent != NULL)
	{
		lrg_nav_agent_component_stop (agent);
		(void) lrg_nav_agent_warp (lrg_nav_agent_component_get_agent (agent), place);
	}
	place[1] += self->lift;
	lrg_entity3d_set_world_position (entity, place);
	self->has_been = FALSE;
	self->has_asked = FALSE;
}

void
_lrg_creature_component_save (LrgCreatureComponent *self,
                              LrgStateBuffer       *buffer,
                              gboolean              frames)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *tree = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_AI_COMPONENT) : NULL;
	guint         k;

	lrg_state_buffer_write_uint8 (buffer, (guint8) ((self->has_been ? 1 : 0) | (self->has_asked ? 2 : 0)));
	for (k = 0; k < 3; k++)
		lrg_state_buffer_write_double (buffer, self->has_been ? self->was[k] : 0.0);
	for (k = 0; k < 3; k++)
		lrg_state_buffer_write_double (buffer, self->has_asked ? self->asked[k] : 0.0);
	if (tree != NULL && (frames || lrg_ai_component_get_use_fixed_update (LRG_AI_COMPONENT (tree))))
	{
		g_autoptr(LrgStateBuffer) own = lrg_state_buffer_new ();
		const guint8             *data;
		gsize                     size;

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (tree), own);
		data = lrg_state_buffer_get_data (own, &size);
		lrg_state_buffer_write_data (buffer, data, size);
	}
	else
		lrg_state_buffer_write_data (buffer, NULL, 0);
}

gboolean
_lrg_creature_component_load (LrgCreatureComponent  *self,
                              LrgStateBuffer        *buffer,
                              GError               **error)
{
	const guint8       flags = lrg_state_buffer_read_uint8 (buffer);
	g_autoptr(GBytes)  thinks = NULL;
	LrgEntity3D       *entity = self != NULL ? lrg_component_get_entity (LRG_COMPONENT (self)) : NULL;
	LrgComponent      *tree = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_AI_COMPONENT) : NULL;
	gdouble            places[6];
	gboolean           ok = flags < 4;
	guint              k;

	for (k = 0; k < 6; k++)
	{
		places[k] = lrg_state_buffer_read_double (buffer);
		ok = ok && isfinite (places[k]);
	}
	thinks = lrg_state_buffer_read_data (buffer);
	if (!ok || thinks == NULL)
	{
		g_set_error_literal (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE, "the state of a creature in the level is damaged");
		return FALSE;
	}
	if (self == NULL)
		return TRUE;
	self->has_been = (flags & 1) != 0;
	self->has_asked = (flags & 2) != 0;
	memcpy (self->was, places, sizeof self->was);
	memcpy (self->asked, places + 3, sizeof self->asked);
	if (tree != NULL && g_bytes_get_size (thinks) > 0)
	{
		g_autoptr(LrgStateBuffer) own = lrg_state_buffer_new_from_bytes (thinks);
		g_autoptr(GError)         why = NULL;

		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (tree), own, &why))
		{
			g_set_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE, "the tree of %s: %s", self->name != NULL ? self->name : "a creature", why->message);
			return FALSE;
		}
	}
	return TRUE;
}

void
_lrg_creature_component_tell (LrgCreatureComponent *self,
                              const gchar          *signal,
                              LrgLifeAction         action,
                              const gchar          *cause)
{
	if (strcmp (signal, "action-changed") == 0)
		g_signal_emit (self, signals[SIGNAL_ACTION], 0, action);
	else if (strcmp (signal, "died") == 0)
		g_signal_emit (self, signals[SIGNAL_DIED], 0, cause);
	else
	{
		LrgComponent *voice = lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (self)), LRG_TYPE_AUDIO_SOURCE_COMPONENT);

		if (voice != NULL && lrg_component_get_enabled (voice))
			(void) lrg_audio_source_component_play (LRG_AUDIO_SOURCE_COMPONENT (voice));
		g_signal_emit (self, signals[SIGNAL_CALLED], 0);
	}
}

/* ==========================================================================
 * For everybody
 * ========================================================================== */

LrgLife *
lrg_creature_component_get_life (LrgCreatureComponent *self)
{
	g_return_val_if_fail (LRG_IS_CREATURE_COMPONENT (self), NULL);
	return self->life;
}

guint
lrg_creature_component_get_id (LrgCreatureComponent *self)
{
	g_return_val_if_fail (LRG_IS_CREATURE_COMPONENT (self), 0);
	return self->life != NULL ? self->id : 0;
}

gboolean
lrg_creature_component_read (LrgCreatureComponent *self,
                             LrgLifeReading       *out)
{
	g_return_val_if_fail (LRG_IS_CREATURE_COMPONENT (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	return self->life != NULL && lrg_life_read (self->life, self->id, out);
}

/* It is no more part of the level, or of another species: it leaves the life. */
void
_lrg_creature_component_leave (LrgCreatureComponent *self)
{
	if (self->life != NULL && self->id != 0)
		(void) lrg_life_remove (self->life, self->id);
	_lrg_creature_component_join (self, NULL, 0);
}

static void
lrg_creature_component_world_exited (LrgComponent *component,
                                     LrgWorld3D   *world)
{
	(void) world;
	_lrg_creature_component_leave (LRG_CREATURE_COMPONENT (component));
}

static void
on_enabled (LrgCreatureComponent *self)
{
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		_lrg_creature_component_leave (self);
}

static void
lrg_creature_component_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgCreatureComponent *self = LRG_CREATURE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SPECIES:
		g_value_set_string (value, self->species);
		break;
	case PROP_SPECIES_PATH:
		g_value_set_string (value, self->path);
		break;
	case PROP_GUIDED:
		g_value_set_boolean (value, self->guided);
		break;
	case PROP_LIFT:
		g_value_set_float (value, self->lift);
		break;
	case PROP_FACING:
		g_value_set_float (value, self->facing);
		break;
	case PROP_TURNS:
		g_value_set_boolean (value, self->turns);
		break;
	case PROP_ROUTINE:
		g_value_set_string (value, self->routine);
		break;
	case PROP_ROUTINE_PATH:
		g_value_set_string (value, self->routine_path);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_creature_component_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgCreatureComponent *self = LRG_CREATURE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SPECIES:
	case PROP_SPECIES_PATH:
		if (g_set_str (prop_id == PROP_SPECIES ? &self->species : &self->path, g_value_get_string (value)))
		{
			_lrg_creature_component_leave (self);
			g_clear_object (&self->is);
			g_clear_pointer (&self->said, g_free);
		}
		break;
	case PROP_GUIDED:
		if (self->guided != g_value_get_boolean (value))
		{
			/* a guided one of a life is never let go: it comes in again */
			_lrg_creature_component_leave (self);
			self->guided = g_value_get_boolean (value);
		}
		break;
	case PROP_LIFT:
		self->lift = g_value_get_float (value);
		break;
	case PROP_FACING:
		self->facing = g_value_get_float (value);
		break;
	case PROP_TURNS:
		self->turns = g_value_get_boolean (value);
		break;
	case PROP_ROUTINE:
	case PROP_ROUTINE_PATH:
		if (g_set_str (prop_id == PROP_ROUTINE ? &self->routine : &self->routine_path, g_value_get_string (value)) && self->life != NULL)
			set_routine (self);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_creature_component_dispose (GObject *object)
{
	_lrg_creature_component_leave (LRG_CREATURE_COMPONENT (object));
	G_OBJECT_CLASS (lrg_creature_component_parent_class)->dispose (object);
}

static void
lrg_creature_component_finalize (GObject *object)
{
	LrgCreatureComponent *self = LRG_CREATURE_COMPONENT (object);

	g_clear_object (&self->is);
	g_free (self->species);
	g_free (self->path);
	g_free (self->routine);
	g_free (self->routine_path);
	g_free (self->said);
	g_free (self->name);
	G_OBJECT_CLASS (lrg_creature_component_parent_class)->finalize (object);
}

static void
lrg_creature_component_class_init (LrgCreatureComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);

	/* a level with creatures may have trees for them */
	lrg_life_brain_register_node_types ();
	object_class->get_property = lrg_creature_component_get_property;
	object_class->set_property = lrg_creature_component_set_property;
	object_class->dispose = lrg_creature_component_dispose;
	object_class->finalize = lrg_creature_component_finalize;
	component_class->world_exited = lrg_creature_component_world_exited;

	/**
	 * LrgCreatureComponent:species:
	 *
	 * What it is: the name of a species that the level has already, or that
	 * lrg_species_new_named() finds.
	 *
	 * Since: 0.43
	 */
	props[PROP_SPECIES] = g_param_spec_string ("species", NULL, "What it is, by name", NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgCreatureComponent:species-path:
	 *
	 * What it is: a `.creature.yaml` file.  It goes before #LrgCreatureComponent:species.
	 *
	 * Since: 0.43
	 */
	props[PROP_SPECIES_PATH] = g_param_spec_string ("species-path", NULL, "What it is (.creature.yaml)", NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgCreatureComponent:guided:
	 *
	 * Whether the game moves it: a player, a cow on a cart.  It says where it wants to go
	 * all the same.
	 *
	 * Since: 0.43
	 */
	props[PROP_GUIDED] = g_param_spec_boolean ("guided", NULL, "Whether the game moves it", FALSE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgCreatureComponent:lift:
	 *
	 * How high the origin of its entity is over its feet, m.
	 *
	 * Since: 0.43
	 */
	props[PROP_LIFT] = g_param_spec_float ("lift", NULL, "Metres from its feet to its origin", -100.0f, 100.0f, 0.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgCreatureComponent:facing:
	 *
	 * How its model is turned, degrees: 0 when it looks along -Z, 180 along +Z.
	 *
	 * Since: 0.43
	 */
	props[PROP_FACING] = g_param_spec_float ("facing", NULL, "Degrees that its model is turned", -360.0f, 360.0f, 0.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgCreatureComponent:turns:
	 *
	 * Whether its entity is turned to where it looks.
	 *
	 * Since: 0.43
	 */
	props[PROP_TURNS] = g_param_spec_boolean ("turns", NULL, "Whether it is turned to where it looks", TRUE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgCreatureComponent:routine:
	 *
	 * What it does all day: the name of a routine that the level has already, or that
	 * lrg_routine_new_named() finds.
	 *
	 * Since: 0.43
	 */
	props[PROP_ROUTINE] = g_param_spec_string ("routine", NULL, "What it does all day, by name", NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgCreatureComponent:routine-path:
	 *
	 * What it does all day: a `.routine.yaml` file.  It goes before
	 * #LrgCreatureComponent:routine.
	 *
	 * Since: 0.43
	 */
	props[PROP_ROUTINE_PATH] = g_param_spec_string ("routine-path", NULL, "What it does all day (.routine.yaml)", NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, props);

	/**
	 * LrgCreatureComponent::action-changed:
	 * @self: an #LrgCreatureComponent
	 * @action: the #LrgLifeAction that it does now
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_ACTION] = g_signal_new ("action-changed", LRG_TYPE_CREATURE_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LRG_TYPE_LIFE_ACTION);
	/**
	 * LrgCreatureComponent::died:
	 * @self: an #LrgCreatureComponent
	 * @cause: of what, as #LrgLife::died says it
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_DIED] = g_signal_new ("died", LRG_TYPE_CREATURE_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
	/**
	 * LrgCreatureComponent::called:
	 * @self: an #LrgCreatureComponent
	 *
	 * It cries out.  An `audio-source3d` on its entity plays by itself then.
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_CALLED] = g_signal_new ("called", LRG_TYPE_CREATURE_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_creature_component_init (LrgCreatureComponent *self)
{
	self->turns = TRUE;
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgCreatureComponent *
lrg_creature_component_new (const gchar *species)
{
	return g_object_new (LRG_TYPE_CREATURE_COMPONENT, "species", species, NULL);
}
