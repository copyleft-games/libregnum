/* lrg-place-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../electric/lrg-electric-part.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-life-private.h"
#include "lrg-place-component-private.h"

struct _LrgPlaceComponent
{
	LrgComponent parent_instance;

	LrgLife *life;        /* weak: whose place it is */
	guint    id;          /* 0 with a life: it is used up */
	gchar   *name;        /* what it is called there */
	guint    users;

	gchar   *kind;
	gfloat   radius;
	guint    seats;
	gfloat   amount;
	gfloat   most;
	gfloat   grows;
	gchar   *owner;
	gchar   *turns_on;
};

G_DEFINE_FINAL_TYPE (LrgPlaceComponent, lrg_place_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_KIND,
	PROP_RADIUS,
	PROP_SEATS,
	PROP_AMOUNT,
	PROP_MOST,
	PROP_GROWS,
	PROP_OWNER,
	PROP_TURNS_ON,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

enum
{
	SIGNAL_OCCUPIED,
	SIGNAL_VACATED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ==========================================================================
 * In a life
 * ========================================================================== */

LrgLife *
_lrg_place_component_get_life (LrgPlaceComponent *self)
{
	return self->life;
}

const gchar *
_lrg_place_component_get_name (LrgPlaceComponent *self)
{
	return self->name;
}

void
_lrg_place_component_join (LrgPlaceComponent *self,
                           LrgLife           *life,
                           guint              id)
{
	g_set_weak_pointer (&self->life, life);
	self->id = life != NULL ? id : 0;
	if (life == NULL)
		self->users = 0;
}

gboolean
_lrg_place_component_enter (LrgPlaceComponent  *self,
                            LrgLife            *life,
                            const gchar        *name,
                            GError            **error)
{
	LrgLifePlace place;
	gfloat       at[3];
	guint        id;

	lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (self)), at);
	memset (&place, 0, sizeof place);
	place.kind = self->kind;
	place.position[0] = (gdouble) at[0];
	place.position[1] = (gdouble) at[1];
	place.position[2] = (gdouble) at[2];
	place.radius = (gdouble) self->radius;
	place.seats = self->seats;
	place.amount = (gdouble) self->amount;
	place.most = MAX ((gdouble) self->most, (gdouble) self->amount);
	place.grows = (gdouble) self->grows;
	place.owner = self->owner != NULL && *self->owner != '\0' ? self->owner : NULL;
	place.name = name;
	id = lrg_life_add_place (life, &place, error);
	/* a wrong one is not tried again at each step */
	_lrg_place_component_join (self, life, id);
	(void) g_set_str (&self->name, name);
	return id != 0;
}

/* Switches what is named, on every entity of the list that has something to switch. */
static void
turn (LrgPlaceComponent *self,
      gboolean           on)
{
	LrgWorld3D    *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	g_auto(GStrv)  names = g_strsplit (self->turns_on != NULL ? self->turns_on : "", ";", -1);
	guint          i;

	for (i = 0; world != NULL && names[i] != NULL; i++)
	{
		LrgEntity3D  *entity = *g_strstrip (names[i]) != '\0' ? lrg_world3d_find_by_name (world, names[i]) : NULL;
		LrgComponent *part = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_ELECTRIC_PART_COMPONENT) : NULL;

		if (part != NULL)
			(void) lrg_electric_part_component_set_closed (LRG_ELECTRIC_PART_COMPONENT (part), on);
	}
}

void
_lrg_place_component_leave (LrgPlaceComponent *self)
{
	const gboolean had = self->users > 0;

	if (self->life != NULL && self->id != 0)
		(void) lrg_life_remove_place (self->life, self->id);
	_lrg_place_component_join (self, NULL, 0);
	/* nobody is at a place that is none any more */
	if (had && lrg_component_get_entity (LRG_COMPONENT (self)) != NULL)
	{
		turn (self, FALSE);
		g_signal_emit (self, signals[SIGNAL_VACATED], 0);
	}
}

guint
_lrg_place_component_get_users (LrgPlaceComponent *self)
{
	return self->users;
}

void
_lrg_place_component_set_users (LrgPlaceComponent *self,
                                guint              users)
{
	self->users = users;
}

void
_lrg_place_component_report (LrgPlaceComponent *self)
{
	const gdouble *now;
	gdouble        at[3];
	gfloat         here[3];
	LrgLifePlace   place;

	if (self->life == NULL || self->id == 0)
		return;
	if (!lrg_life_get_place (self->life, self->id, &place))
	{
		self->id = 0;
		return;
	}
	lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (self)), here);
	at[0] = (gdouble) here[0];
	at[1] = (gdouble) here[1];
	at[2] = (gdouble) here[2];
	now = place.position;
	if (at[0] != now[0] || at[1] != now[1] || at[2] != now[2])
		(void) lrg_life_move_place (self->life, self->id, at);
}

void
_lrg_place_component_tell (LrgPlaceComponent *self)
{
	const guint had = self->users;

	self->users = self->life != NULL ? _lrg_life_count_busy (self->life, self->id) : 0;
	if ((had == 0) == (self->users == 0))
		return;
	turn (self, self->users > 0);
	g_signal_emit (self, signals[self->users > 0 ? SIGNAL_OCCUPIED : SIGNAL_VACATED], 0);
}

/* ==========================================================================
 * The object
 * ========================================================================== */

guint
lrg_place_component_get_id (LrgPlaceComponent *self)
{
	g_return_val_if_fail (LRG_IS_PLACE_COMPONENT (self), 0);
	return self->id;
}

guint
lrg_place_component_get_n_users (LrgPlaceComponent *self)
{
	g_return_val_if_fail (LRG_IS_PLACE_COMPONENT (self), 0);
	return self->users;
}

static void
lrg_place_component_world_exited (LrgComponent *component,
                                  LrgWorld3D   *world)
{
	(void) world;
	_lrg_place_component_leave (LRG_PLACE_COMPONENT (component));
}

static void
on_enabled (LrgPlaceComponent *self)
{
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		_lrg_place_component_leave (self);
}

static void
lrg_place_component_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgPlaceComponent *self = LRG_PLACE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_KIND:
		g_value_set_string (value, self->kind);
		break;
	case PROP_RADIUS:
		g_value_set_float (value, self->radius);
		break;
	case PROP_SEATS:
		g_value_set_uint (value, self->seats);
		break;
	case PROP_AMOUNT:
		g_value_set_float (value, self->amount);
		break;
	case PROP_MOST:
		g_value_set_float (value, self->most);
		break;
	case PROP_GROWS:
		g_value_set_float (value, self->grows);
		break;
	case PROP_OWNER:
		g_value_set_string (value, self->owner);
		break;
	case PROP_TURNS_ON:
		g_value_set_string (value, self->turns_on);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_place_component_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgPlaceComponent *self = LRG_PLACE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_KIND:
		(void) g_set_str (&self->kind, g_value_get_string (value));
		break;
	case PROP_RADIUS:
		self->radius = g_value_get_float (value);
		break;
	case PROP_SEATS:
		self->seats = g_value_get_uint (value);
		break;
	case PROP_AMOUNT:
		self->amount = g_value_get_float (value);
		break;
	case PROP_MOST:
		self->most = g_value_get_float (value);
		break;
	case PROP_GROWS:
		self->grows = g_value_get_float (value);
		break;
	case PROP_OWNER:
		(void) g_set_str (&self->owner, g_value_get_string (value));
		break;
	case PROP_TURNS_ON:
		(void) g_set_str (&self->turns_on, g_value_get_string (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	/* another place from the next step on; what it switches is no matter of the life */
	if (prop_id != PROP_TURNS_ON)
		_lrg_place_component_leave (self);
}

static void
lrg_place_component_dispose (GObject *object)
{
	_lrg_place_component_leave (LRG_PLACE_COMPONENT (object));
	G_OBJECT_CLASS (lrg_place_component_parent_class)->dispose (object);
}

static void
lrg_place_component_finalize (GObject *object)
{
	LrgPlaceComponent *self = LRG_PLACE_COMPONENT (object);

	g_free (self->name);
	g_free (self->kind);
	g_free (self->owner);
	g_free (self->turns_on);
	G_OBJECT_CLASS (lrg_place_component_parent_class)->finalize (object);
}

static void
lrg_place_component_class_init (LrgPlaceComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);

	object_class->get_property = lrg_place_component_get_property;
	object_class->set_property = lrg_place_component_set_property;
	object_class->dispose = lrg_place_component_dispose;
	object_class->finalize = lrg_place_component_finalize;
	component_class->world_exited = lrg_place_component_world_exited;

	/**
	 * LrgPlaceComponent:kind:
	 *
	 * What it is for: "bed", "water", "shelter", "work", a food as "grass", or a word of the
	 * game's own that a routine asks for.
	 *
	 * Since: 0.43
	 */
	props[PROP_KIND] = g_param_spec_string ("kind", NULL, "What it is for", "bed", G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgPlaceComponent:radius:
	 *
	 * How large it is, m: whoever is that near is there.
	 *
	 * Since: 0.43
	 */
	props[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "How large it is, m", 0.01f, 1e4f, 1.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgPlaceComponent:seats:
	 *
	 * How many can use it at once; 0 for any number.
	 *
	 * Since: 0.43
	 */
	props[PROP_SEATS] = g_param_spec_uint ("seats", NULL, "How many can use it at once, 0 for any number", 0, G_MAXUINT, 1, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgPlaceComponent:amount:
	 *
	 * How much of it there is, kg; below 0 it never ends.
	 *
	 * Since: 0.43
	 */
	props[PROP_AMOUNT] = g_param_spec_float ("amount", NULL, "How much there is, kg; below 0 for no end", -1.0f, 1e9f, -1.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgPlaceComponent:most:
	 *
	 * How much there can be, kg; 0 for as much as there is at the start.
	 *
	 * Since: 0.43
	 */
	props[PROP_MOST] = g_param_spec_float ("most", NULL, "How much there can be, kg; 0 for what is there", 0.0f, 1e9f, 0.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgPlaceComponent:grows:
	 *
	 * How much comes back in a day of the game, kg.
	 *
	 * Since: 0.43
	 */
	props[PROP_GROWS] = g_param_spec_float ("grows", NULL, "How much comes back in a day, kg", -1e9f, 1e9f, 0.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgPlaceComponent:owner:
	 *
	 * The only creature or species that may use it, by name.
	 *
	 * Since: 0.43
	 */
	props[PROP_OWNER] = g_param_spec_string ("owner", NULL, "The only creature or species that may use it", NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgPlaceComponent:turns-on:
	 *
	 * The names of entities with a `switch3d`, a `breaker3d` or another electric part, with ;
	 * between them: they are on while somebody is about it here, and off after.
	 *
	 * Since: 0.43
	 */
	props[PROP_TURNS_ON] = g_param_spec_string ("turns-on", NULL, "Switches that are on while it is used (names, ; between)", NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, props);

	/**
	 * LrgPlaceComponent::occupied:
	 * @self: an #LrgPlaceComponent
	 *
	 * The first one is there and about it.
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_OCCUPIED] = g_signal_new ("occupied", LRG_TYPE_PLACE_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	/**
	 * LrgPlaceComponent::vacated:
	 * @self: an #LrgPlaceComponent
	 *
	 * The last one has gone.
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_VACATED] = g_signal_new ("vacated", LRG_TYPE_PLACE_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_place_component_init (LrgPlaceComponent *self)
{
	self->kind = g_strdup ("bed");
	self->radius = 1.0f;
	self->seats = 1;
	self->amount = -1.0f;
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgPlaceComponent *
lrg_place_component_new (const gchar *kind)
{
	return g_object_new (LRG_TYPE_PLACE_COMPONENT, "kind", kind, NULL);
}
