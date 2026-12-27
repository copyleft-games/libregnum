/* lrg-door-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-door-component.h"
#include "lrg-life-component.h"
#include "lrg-life-private.h"

struct _LrgDoorComponent
{
	LrgComponent parent_instance;

	gboolean  known;       /* the pose below is that of the closed door */
	gfloat    at[3];
	gfloat    rotation[4];

	gdouble   open;        /* 0 to 1 */
	gdouble   left;        /* s until it closes by itself */
	gboolean  wanted;      /* is to be open */
	GArray   *refused;     /* guint: whom it kept out in the last step */

	gfloat    turn;
	gfloat    slide[3];
	gfloat    width;
	gfloat    seconds;
	gfloat    stays;
	gfloat    reach;
	gboolean  locked;
	gchar    *opens_for;
};

static void lrg_door_component_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDoorComponent, lrg_door_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_door_component_stateful_init))

enum
{
	PROP_0,
	PROP_TURN,
	PROP_SLIDE_X,
	PROP_SLIDE_Y,
	PROP_SLIDE_Z,
	PROP_WIDTH,
	PROP_SECONDS,
	PROP_STAYS,
	PROP_REACH,
	PROP_LOCKED,
	PROP_OPENS_FOR,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

enum
{
	SIGNAL_OPENED,
	SIGNAL_CLOSED,
	SIGNAL_REFUSED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ==========================================================================
 * How it stands
 * ========================================================================== */

/* @way turned by @q */
static void
rotate (const gfloat  *q,
        const gdouble *way,
        gdouble       *out)
{
	const gdouble x = (gdouble) q[0];
	const gdouble y = (gdouble) q[1];
	const gdouble z = (gdouble) q[2];
	const gdouble w = (gdouble) q[3];
	const gdouble a = 2.0 * (y * way[2] - z * way[1]);
	const gdouble b = 2.0 * (z * way[0] - x * way[2]);
	const gdouble c = 2.0 * (x * way[1] - y * way[0]);

	out[0] = way[0] + w * a + y * c - z * b;
	out[1] = way[1] + w * b + z * a - x * c;
	out[2] = way[2] + w * c + x * b - y * a;
}

static void
learn (LrgDoorComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	/* a closed one may be hung elsewhere, or go with a ship */
	if (entity == NULL || (self->known && self->open > 0.0))
		return;
	lrg_entity3d_get_position (entity, self->at);
	lrg_entity3d_get_rotation (entity, self->rotation);
	self->known = TRUE;
}

static void
pose (LrgDoorComponent *self)
{
	LrgEntity3D   *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	/* it starts and stops softly */
	const gdouble  far = self->open * self->open * (3.0 - 2.0 * self->open);
	const gdouble  half = (gdouble) self->turn * far * G_PI / 360.0;
	const gfloat   s = (gfloat) lrg_det_sin (half);
	const gfloat   c = (gfloat) lrg_det_cos (half);
	const gfloat  *q = self->rotation;
	const gdouble  slide[3] = { (gdouble) self->slide[0] * far, (gdouble) self->slide[1] * far, (gdouble) self->slide[2] * far };
	gdouble        by[3];
	gfloat         at[3];
	gfloat         r[4];
	guint          k;

	if (entity == NULL || !self->known)
		return;
	rotate (q, slide, by);
	for (k = 0; k < 3; k++)
		at[k] = self->at[k] + (gfloat) by[k];
	r[0] = q[0] * c - q[2] * s;
	r[1] = q[1] * c + q[3] * s;
	r[2] = q[2] * c + q[0] * s;
	r[3] = q[3] * c - q[1] * s;
	lrg_entity3d_set_position (entity, at);
	lrg_entity3d_set_rotation (entity, r);
}

/* Middle of the closed door in the world, and the way through it. */
static gboolean
find_way (LrgDoorComponent *self,
          gdouble          *out_middle,
          gdouble          *out_through)
{
	LrgEntity3D   *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgEntity3D   *parent = entity != NULL ? lrg_entity3d_get_parent (entity) : NULL;
	const gdouble  half[3] = { 0.5 * (gdouble) self->width, 0.0, 0.0 };
	const gdouble  ahead[3] = { 0.0, 0.0, 1.0 };
	gdouble        way[3];
	gdouble        flat;
	gfloat         one[3];
	gfloat         two[3];
	guint          k;

	rotate (self->rotation, half, way);
	for (k = 0; k < 3; k++)
		one[k] = self->at[k] + (gfloat) way[k];
	rotate (self->rotation, ahead, way);
	for (k = 0; k < 3; k++)
		two[k] = one[k] + (gfloat) way[k];
	if (parent != NULL)
	{
		const gfloat a[3] = { one[0], one[1], one[2] };
		const gfloat b[3] = { two[0], two[1], two[2] };

		lrg_entity3d_transform_point (parent, a, one);
		lrg_entity3d_transform_point (parent, b, two);
	}
	for (k = 0; k < 3; k++)
	{
		out_middle[k] = (gdouble) one[k];
		out_through[k] = (gdouble) two[k] - (gdouble) one[k];
	}
	out_through[1] = 0.0;
	flat = sqrt (out_through[0] * out_through[0] + out_through[2] * out_through[2]);
	/* a hatch in a floor has no way through along the ground */
	if (!(flat > 1e-6))
		return FALSE;
	out_through[0] /= flat;
	out_through[2] /= flat;
	return TRUE;
}

/* ==========================================================================
 * Who comes
 * ========================================================================== */

static gboolean
is_for (LrgDoorComponent     *self,
        const LrgLifeReading *who)
{
	g_auto(GStrv) names = g_strsplit (self->opens_for != NULL ? self->opens_for : "", ";", -1);
	guint         i;

	for (i = 0; names[i] != NULL; i++)
	{
		const gchar *name = g_strstrip (names[i]);

		if (strcmp (name, "*") == 0 || g_strcmp0 (name, who->species) == 0 || (*name != '\0' && g_strcmp0 (name, who->name) == 0))
			return TRUE;
	}
	return FALSE;
}

/* Looks at all who are near: opens for those who may and wait, sends the others away, and
 * says whether somebody stands in it. */
static gboolean
look_round (LrgDoorComponent *self,
            LrgLife          *life,
            gdouble           step)
{
	g_autoptr(GArray) ids = NULL;
	g_autoptr(GArray) refused = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(GArray) had = NULL;
	gdouble           middle[3];
	gdouble           through[3];
	gboolean          in_it = FALSE;
	guint             i;

	if (!find_way (self, middle, through))
		return FALSE;
	ids = lrg_life_list (life);
	for (i = 0; i < ids->len; i++)
	{
		const guint    id = g_array_index (ids, guint, i);
		LrgLifeReading who;
		gdouble        here[3];
		gdouble        side;
		gdouble        beyond;
		gdouble        far;

		if (!lrg_life_read (life, id, &who))
			continue;
		here[0] = who.position[0] - middle[0];
		here[1] = who.position[1] - middle[1];
		here[2] = who.position[2] - middle[2];
		far = sqrt (here[0] * here[0] + here[2] * here[2]);
		/* one on another floor is not at this door */
		if (fabs (here[1]) > 3.0 || far > MAX ((gdouble) self->reach, (gdouble) self->width))
			continue;
		in_it = in_it || far < 0.75 * (gdouble) self->width;
		if (!who.alive || !(who.pace > 0.0) || far > (gdouble) self->reach)
			continue;
		side = here[0] * through[0] + here[2] * through[2];
		beyond = (who.goal[0] - middle[0]) * through[0] + (who.goal[2] - middle[2]) * through[2];
		if (!(side * beyond < 0.0))
			continue;
		if (!self->locked && is_for (self, &who))
		{
			self->wanted = TRUE;
			self->left = (gdouble) self->stays;
			if (self->open < 0.8)
				_lrg_life_hold (life, id, 2.0 * step, FALSE);
		}
		else if (self->open < 0.8)
		{
			_lrg_life_hold (life, id, 2.0 * step, TRUE);
			g_array_append_val (refused, id);
		}
	}
	/* who stands there knocks once */
	had = g_steal_pointer (&self->refused);
	self->refused = g_array_ref (refused);
	for (i = 0; i < refused->len; i++)
	{
		const guint id = g_array_index (refused, guint, i);
		guint       k;

		for (k = 0; had != NULL && k < had->len; k++)
			if (g_array_index (had, guint, k) == id)
				break;
		if (had == NULL || k == had->len)
			g_signal_emit (self, signals[SIGNAL_REFUSED], 0, id);
	}
	return in_it;
}

static void
lrg_door_component_fixed_update (LrgComponent *component,
                                 gfloat        step)
{
	LrgDoorComponent   *self = LRG_DOOR_COMPONENT (component);
	LrgWorld3D         *world = lrg_component_get_world3d (component);
	LrgLifeComponent   *life = NULL;
	g_autoptr(LrgLife)  lives = NULL;
	const gdouble       dt = (gdouble) step;
	const gdouble       had = self->open;
	gboolean            in_it = FALSE;

	if (world == NULL || !(step > 0.0f) || !isfinite (step))
		return;
	learn (self);
	life = lrg_life_component_find (world);
	/* a handler may take away what there is */
	g_object_ref (self);
	if (life != NULL)
	{
		lives = g_object_ref (lrg_life_component_get_life (life));
		in_it = look_round (self, lives, dt);
	}
	if (self->locked)
		self->wanted = FALSE;
	else if (self->wanted && self->open >= 1.0 && self->stays > 0.0f && !in_it)
	{
		self->left -= dt;
		if (!(self->left > 0.0))
			self->wanted = FALSE;
	}
	/* it closes on nobody */
	if (self->wanted || !in_it)
	{
		const gdouble by = self->seconds > 0.0f ? dt / (gdouble) self->seconds : 1.0;

		self->open = CLAMP (self->open + (self->wanted ? by : -by), 0.0, 1.0);
	}
	if (self->open != had)
	{
		pose (self);
		if (self->open >= 1.0)
			g_signal_emit (self, signals[SIGNAL_OPENED], 0);
		else if (self->open <= 0.0)
			g_signal_emit (self, signals[SIGNAL_CLOSED], 0);
	}
	g_object_unref (self);
}

gboolean
lrg_door_component_open (LrgDoorComponent *self)
{
	g_return_val_if_fail (LRG_IS_DOOR_COMPONENT (self), FALSE);

	if (self->locked)
		return FALSE;
	self->wanted = TRUE;
	self->left = (gdouble) self->stays;
	return TRUE;
}

void
lrg_door_component_close (LrgDoorComponent *self)
{
	g_return_if_fail (LRG_IS_DOOR_COMPONENT (self));
	self->wanted = FALSE;
}

gdouble
lrg_door_component_get_openness (LrgDoorComponent *self)
{
	g_return_val_if_fail (LRG_IS_DOOR_COMPONENT (self), 0.0);
	return self->open;
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

static void
lrg_door_component_save_state (LrgSimStateful *stateful,
                               LrgStateBuffer *buffer)
{
	LrgDoorComponent *self = LRG_DOOR_COMPONENT (stateful);

	lrg_state_buffer_write_double (buffer, self->open);
	lrg_state_buffer_write_double (buffer, self->left);
	lrg_state_buffer_write_uint8 (buffer, (guint8) ((self->wanted ? 1 : 0) | (self->locked ? 2 : 0)));
}

static gboolean
lrg_door_component_load_state (LrgSimStateful  *stateful,
                               LrgStateBuffer  *buffer,
                               GError         **error)
{
	LrgDoorComponent *self = LRG_DOOR_COMPONENT (stateful);
	const gdouble     open = lrg_state_buffer_read_double (buffer);
	const gdouble     left = lrg_state_buffer_read_double (buffer);
	const guint8      flags = lrg_state_buffer_read_uint8 (buffer);

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!(open >= 0.0 && open <= 1.0) || !(fabs (left) <= 1e9) || flags > 3)
	{
		g_set_error_literal (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE, "this is no state of a door");
		return FALSE;
	}
	learn (self);
	self->open = open;
	self->left = left;
	self->wanted = (flags & 1) != 0;
	self->locked = (flags & 2) != 0;
	pose (self);
	return TRUE;
}

static void
lrg_door_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->save_state = lrg_door_component_save_state;
	iface->load_state = lrg_door_component_load_state;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_door_component_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgDoorComponent *self = LRG_DOOR_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_TURN:
		g_value_set_float (value, self->turn);
		break;
	case PROP_SLIDE_X:
		g_value_set_float (value, self->slide[0]);
		break;
	case PROP_SLIDE_Y:
		g_value_set_float (value, self->slide[1]);
		break;
	case PROP_SLIDE_Z:
		g_value_set_float (value, self->slide[2]);
		break;
	case PROP_WIDTH:
		g_value_set_float (value, self->width);
		break;
	case PROP_SECONDS:
		g_value_set_float (value, self->seconds);
		break;
	case PROP_STAYS:
		g_value_set_float (value, self->stays);
		break;
	case PROP_REACH:
		g_value_set_float (value, self->reach);
		break;
	case PROP_LOCKED:
		g_value_set_boolean (value, self->locked);
		break;
	case PROP_OPENS_FOR:
		g_value_set_string (value, self->opens_for);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_door_component_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgDoorComponent *self = LRG_DOOR_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_TURN:
		self->turn = g_value_get_float (value);
		break;
	case PROP_SLIDE_X:
		self->slide[0] = g_value_get_float (value);
		break;
	case PROP_SLIDE_Y:
		self->slide[1] = g_value_get_float (value);
		break;
	case PROP_SLIDE_Z:
		self->slide[2] = g_value_get_float (value);
		break;
	case PROP_WIDTH:
		self->width = g_value_get_float (value);
		break;
	case PROP_SECONDS:
		self->seconds = g_value_get_float (value);
		break;
	case PROP_STAYS:
		self->stays = g_value_get_float (value);
		break;
	case PROP_REACH:
		self->reach = g_value_get_float (value);
		break;
	case PROP_LOCKED:
		self->locked = g_value_get_boolean (value);
		break;
	case PROP_OPENS_FOR:
		(void) g_set_str (&self->opens_for, g_value_get_string (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

/* What it leaves is a closed door; the next one may stand elsewhere. */
static void
lrg_door_component_detached_entity (LrgComponent *component,
                                    LrgEntity3D  *entity)
{
	LrgDoorComponent *self = LRG_DOOR_COMPONENT (component);

	if (self->known && self->open > 0.0 && entity != NULL)
	{
		lrg_entity3d_set_position (entity, self->at);
		lrg_entity3d_set_rotation (entity, self->rotation);
	}
	self->known = FALSE;
	self->wanted = FALSE;
	self->open = 0.0;
	g_clear_pointer (&self->refused, g_array_unref);
}

static void
lrg_door_component_finalize (GObject *object)
{
	g_free (LRG_DOOR_COMPONENT (object)->opens_for);
	g_clear_pointer (&LRG_DOOR_COMPONENT (object)->refused, g_array_unref);
	G_OBJECT_CLASS (lrg_door_component_parent_class)->finalize (object);
}

static void
lrg_door_component_class_init (LrgDoorComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);

	object_class->get_property = lrg_door_component_get_property;
	object_class->set_property = lrg_door_component_set_property;
	object_class->finalize = lrg_door_component_finalize;
	component_class->fixed_update = lrg_door_component_fixed_update;
	component_class->detached_entity = lrg_door_component_detached_entity;

	/**
	 * LrgDoorComponent:turn:
	 *
	 * How far it turns about the Y of its entity, degrees.
	 *
	 * Since: 0.43
	 */
	props[PROP_TURN] = g_param_spec_float ("turn", NULL, "Degrees that it turns", -360.0f, 360.0f, 90.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgDoorComponent:slide-x:
	 *
	 * How far it slides along its own X, m.  A sliding door has a turn of 0.
	 *
	 * Since: 0.43
	 */
	props[PROP_SLIDE_X] = g_param_spec_float ("slide-x", NULL, "How far it slides along its X, m", -100.0f, 100.0f, 0.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgDoorComponent:slide-y:
	 *
	 * The same along its Y: a gate that is drawn up.
	 *
	 * Since: 0.43
	 */
	props[PROP_SLIDE_Y] = g_param_spec_float ("slide-y", NULL, "How far it slides along its Y, m", -100.0f, 100.0f, 0.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgDoorComponent:slide-z:
	 *
	 * The same along its Z.
	 *
	 * Since: 0.43
	 */
	props[PROP_SLIDE_Z] = g_param_spec_float ("slide-z", NULL, "How far it slides along its Z, m", -100.0f, 100.0f, 0.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgDoorComponent:width:
	 *
	 * How wide it is, m, from its origin along its X.
	 *
	 * Since: 0.43
	 */
	props[PROP_WIDTH] = g_param_spec_float ("width", NULL, "How wide it is, m", 0.1f, 100.0f, 0.9f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgDoorComponent:seconds:
	 *
	 * How long it takes to open, s.
	 *
	 * Since: 0.43
	 */
	props[PROP_SECONDS] = g_param_spec_float ("seconds", NULL, "How long it takes to open, s", 0.0f, 1000.0f, 0.8f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgDoorComponent:stays:
	 *
	 * How long it stays open after the last one, s; 0: until it is closed.
	 *
	 * Since: 0.43
	 */
	props[PROP_STAYS] = g_param_spec_float ("stays", NULL, "How long it stays open, s; 0 for ever", 0.0f, 1e6f, 2.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgDoorComponent:reach:
	 *
	 * How near to its middle somebody opens it, m.
	 *
	 * Since: 0.43
	 */
	props[PROP_REACH] = g_param_spec_float ("reach", NULL, "How near somebody opens it, m", 0.0f, 100.0f, 1.5f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgDoorComponent:locked:
	 *
	 * Whether it is locked.  One that is open closes first.
	 *
	 * Since: 0.43
	 */
	props[PROP_LOCKED] = g_param_spec_boolean ("locked", NULL, "Whether it is locked", FALSE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgDoorComponent:opens-for:
	 *
	 * Who opens it: species and names of creatures with ; between them, or * for all.  A dog
	 * stands before a door that is for persons.
	 *
	 * Since: 0.43
	 */
	props[PROP_OPENS_FOR] = g_param_spec_string ("opens-for", NULL, "Who opens it (species and names, ; between, * for all)", "person", G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, props);

	/**
	 * LrgDoorComponent::opened:
	 * @self: an #LrgDoorComponent
	 *
	 * It is wide open.
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_OPENED] = g_signal_new ("opened", LRG_TYPE_DOOR_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	/**
	 * LrgDoorComponent::closed:
	 * @self: an #LrgDoorComponent
	 *
	 * It has fallen shut.
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_CLOSED] = g_signal_new ("closed", LRG_TYPE_DOOR_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	/**
	 * LrgDoorComponent::refused:
	 * @self: an #LrgDoorComponent
	 * @id: the creature in the #LrgLife of the level
	 *
	 * Somebody wants to go through who may not, or it is locked.
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_REFUSED] = g_signal_new ("refused", LRG_TYPE_DOOR_COMPONENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
}

static void
lrg_door_component_init (LrgDoorComponent *self)
{
	self->turn = 90.0f;
	self->width = 0.9f;
	self->seconds = 0.8f;
	self->stays = 2.0f;
	self->reach = 1.5f;
	self->opens_for = g_strdup ("person");
	self->rotation[3] = 1.0f;
}

LrgDoorComponent *
lrg_door_component_new (void)
{
	return g_object_new (LRG_TYPE_DOOR_COMPONENT, NULL);
}
