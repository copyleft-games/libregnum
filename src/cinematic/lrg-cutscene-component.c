/* lrg-cutscene-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCutsceneComponent: a cutscene in the level, and what starts it.
 */

#include "config.h"

#include <math.h>

#include "lrg-cutscene-component.h"
#include "lrg-cutscene-director.h"
#include "../core/lrg-math3d.h"
#include "../world3d/components/lrg-trigger-component.h"

struct _LrgCutsceneComponent
{
	LrgComponent parent_instance;

	gchar       *path;
	LrgCutscene *cutscene;
	gboolean     load_failed;
	gboolean     autoplay;
	gboolean     once;
	gboolean     anchored;
	gboolean     played;
	gchar       *role;

	LrgTriggerComponent *trigger;   /* owned while connected */
	gulong               entered_id;
	GWeakRef             visitor;
	gboolean             wanted;    /* starts in late update */
	gboolean             warned;
};

G_DEFINE_FINAL_TYPE (LrgCutsceneComponent, lrg_cutscene_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_CUTSCENE_PATH,
	PROP_CUTSCENE,
	PROP_AUTOPLAY,
	PROP_ONCE,
	PROP_ANCHORED,
	PROP_VISITOR_ROLE,
	PROP_PLAYED,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * The trigger
 * ========================================================================== */

static void
on_entered (LrgTriggerComponent *trigger,
            LrgEntity3D         *visitor,
            gpointer             user_data)
{
	LrgCutsceneComponent *self = LRG_CUTSCENE_COMPONENT (user_data);

	(void) trigger;
	if ((self->once && self->played) || !lrg_component_get_enabled (LRG_COMPONENT (self)))
		return;
	g_weak_ref_set (&self->visitor, visitor);
	self->wanted = TRUE;
}

static void
drop_trigger (LrgCutsceneComponent *self)
{
	if (self->trigger != NULL)
		g_clear_signal_handler (&self->entered_id, self->trigger);
	g_clear_object (&self->trigger);
}

/* The trigger may be added after us. */
static void
find_trigger (LrgCutsceneComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *found;

	if (self->trigger != NULL || entity == NULL)
		return;
	found = lrg_entity3d_get_component (entity, LRG_TYPE_TRIGGER_COMPONENT);
	if (found == NULL)
		return;
	self->trigger = g_object_ref (LRG_TRIGGER_COMPONENT (found));
	self->entered_id = g_signal_connect (self->trigger, "entered", G_CALLBACK (on_entered), self);
}

/* ==========================================================================
 * LrgComponent
 * ========================================================================== */

static void
lrg_cutscene_component_world_entered (LrgComponent *component,
                                      LrgWorld3D   *world)
{
	LrgCutsceneComponent *self = LRG_CUTSCENE_COMPONENT (component);

	(void) world;
	find_trigger (self);
	/* Now, not when the player walks into it */
	lrg_cutscene_component_get_cutscene (self);
	if (self->autoplay && !(self->once && self->played))
		self->wanted = TRUE;
}

static void
lrg_cutscene_component_world_exited (LrgComponent *component,
                                     LrgWorld3D   *world)
{
	LrgCutsceneComponent *self = LRG_CUTSCENE_COMPONENT (component);

	(void) world;
	drop_trigger (self);
	self->wanted = FALSE;
}

/* The game has made its moves of this frame; the picture is still to come. */
static void
lrg_cutscene_component_late_update (LrgComponent *component,
                                    gfloat        delta)
{
	LrgCutsceneComponent *self = LRG_CUTSCENE_COMPONENT (component);
	LrgWorld3D           *world = lrg_component_get_world3d (component);

	(void) delta;
	find_trigger (self);
	/* Without a director yet, wait for one: levels load first */
	if (!self->wanted || world == NULL)
		return;
	if (lrg_cutscene_director_get_for_world (world) == NULL)
	{
		if (!self->warned)
			g_message ("LrgCutsceneComponent: the world has no LrgCutsceneDirector to play '%s'",
			           self->path != NULL ? self->path : "a cutscene");
		self->warned = TRUE;
		return;
	}
	self->wanted = FALSE;
	lrg_cutscene_component_play (self);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_cutscene_component_dispose (GObject *object)
{
	LrgCutsceneComponent *self = LRG_CUTSCENE_COMPONENT (object);

	drop_trigger (self);
	g_clear_object (&self->cutscene);
	G_OBJECT_CLASS (lrg_cutscene_component_parent_class)->dispose (object);
}

static void
lrg_cutscene_component_finalize (GObject *object)
{
	LrgCutsceneComponent *self = LRG_CUTSCENE_COMPONENT (object);

	g_weak_ref_clear (&self->visitor);
	g_free (self->path);
	g_free (self->role);
	G_OBJECT_CLASS (lrg_cutscene_component_parent_class)->finalize (object);
}

static void
lrg_cutscene_component_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgCutsceneComponent *self = LRG_CUTSCENE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_CUTSCENE_PATH: g_value_set_string (value, self->path); break;
	case PROP_CUTSCENE:      g_value_set_object (value, self->cutscene); break;
	case PROP_AUTOPLAY:      g_value_set_boolean (value, self->autoplay); break;
	case PROP_ONCE:          g_value_set_boolean (value, self->once); break;
	case PROP_ANCHORED:      g_value_set_boolean (value, self->anchored); break;
	case PROP_VISITOR_ROLE:  g_value_set_string (value, self->role); break;
	case PROP_PLAYED:        g_value_set_boolean (value, self->played); break;
	default:                 G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); break;
	}
}

static void
lrg_cutscene_component_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgCutsceneComponent *self = LRG_CUTSCENE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_CUTSCENE_PATH:
		if (g_strcmp0 (self->path, g_value_get_string (value)) == 0)
			return;
		g_free (self->path);
		self->path = g_value_dup_string (value);
		self->load_failed = FALSE;
		g_clear_object (&self->cutscene);
		break;
	case PROP_CUTSCENE:
		lrg_cutscene_component_set_cutscene (self, g_value_get_object (value));
		return;
	case PROP_AUTOPLAY:     self->autoplay = g_value_get_boolean (value); break;
	case PROP_ONCE:         self->once = g_value_get_boolean (value); break;
	case PROP_ANCHORED:     self->anchored = g_value_get_boolean (value); break;
	case PROP_VISITOR_ROLE:
		g_free (self->role);
		self->role = g_value_dup_string (value);
		break;
	case PROP_PLAYED:       self->played = g_value_get_boolean (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	g_object_notify_by_pspec (object, pspec);
}

static void
lrg_cutscene_component_class_init (LrgCutsceneComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->dispose = lrg_cutscene_component_dispose;
	object_class->finalize = lrg_cutscene_component_finalize;
	object_class->get_property = lrg_cutscene_component_get_property;
	object_class->set_property = lrg_cutscene_component_set_property;

	component_class->world_entered = lrg_cutscene_component_world_entered;
	component_class->world_exited = lrg_cutscene_component_world_exited;
	component_class->late_update = lrg_cutscene_component_late_update;

	/**
	 * LrgCutsceneComponent:cutscene-path:
	 *
	 * A `.rcutscene` or `.rseq` file, or the name of a cutscene the game
	 * registered with the director.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CUTSCENE_PATH] =
		g_param_spec_string ("cutscene-path", NULL, "The file, or a registered name", NULL, rw);

	/**
	 * LrgCutsceneComponent:cutscene:
	 *
	 * The cutscene, set in code or loaded from
	 * #LrgCutsceneComponent:cutscene-path.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CUTSCENE] =
		g_param_spec_object ("cutscene", NULL, "The cutscene", LRG_TYPE_CUTSCENE, rw);

	/**
	 * LrgCutsceneComponent:autoplay:
	 *
	 * Whether it starts when the entity enters the world.
	 *
	 * Since: 0.34
	 */
	properties[PROP_AUTOPLAY] =
		g_param_spec_boolean ("autoplay", NULL, "Start with the level", FALSE, rw);

	/**
	 * LrgCutsceneComponent:once:
	 *
	 * Whether the trigger starts it the first time only.
	 *
	 * Since: 0.34
	 */
	properties[PROP_ONCE] =
		g_param_spec_boolean ("once", NULL, "Start the first time only", TRUE, rw);

	/**
	 * LrgCutsceneComponent:anchored:
	 *
	 * Whether it plays relative to this entity: its position is the
	 * sequence's origin and its heading the sequence's +Z.
	 *
	 * Since: 0.34
	 */
	properties[PROP_ANCHORED] =
		g_param_spec_boolean ("anchored", NULL, "Play relative to this entity", FALSE, rw);

	/**
	 * LrgCutsceneComponent:visitor-role:
	 *
	 * The role whoever enters the trigger gets, such as "player"; unset to
	 * leave the director's roles alone.
	 *
	 * Since: 0.34
	 */
	properties[PROP_VISITOR_ROLE] =
		g_param_spec_string ("visitor-role", NULL, "Role of whoever enters", NULL, rw);

	/**
	 * LrgCutsceneComponent:played:
	 *
	 * Whether it was started; keep it in a save game.
	 *
	 * Since: 0.34
	 */
	properties[PROP_PLAYED] =
		g_param_spec_boolean ("played", NULL, "Whether it was started", FALSE, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_cutscene_component_init (LrgCutsceneComponent *self)
{
	self->once = TRUE;
	g_weak_ref_init (&self->visitor, NULL);
}

LrgCutsceneComponent *
lrg_cutscene_component_new (void)
{
	return g_object_new (LRG_TYPE_CUTSCENE_COMPONENT, NULL);
}

LrgCutscene *
lrg_cutscene_component_get_cutscene (LrgCutsceneComponent *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_COMPONENT (self), NULL);

	/* A name without a file's ending is the director's to know */
	if (self->cutscene == NULL && self->path != NULL && !self->load_failed &&
	    (g_str_has_suffix (self->path, ".rcutscene") || g_str_has_suffix (self->path, ".rseq")))
	{
		g_autoptr(GError) error = NULL;

		self->cutscene = lrg_cutscene_new_from_file (self->path, &error);
		if (self->cutscene == NULL)
		{
			g_warning ("LrgCutsceneComponent: %s", error->message);
			self->load_failed = TRUE;
		}
	}
	return self->cutscene;
}

void
lrg_cutscene_component_set_cutscene (LrgCutsceneComponent *self,
                                     LrgCutscene          *cutscene)
{
	g_return_if_fail (LRG_IS_CUTSCENE_COMPONENT (self));
	g_return_if_fail (cutscene == NULL || LRG_IS_CUTSCENE (cutscene));

	if (g_set_object (&self->cutscene, cutscene))
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_CUTSCENE]);
}

guint
lrg_cutscene_component_play (LrgCutsceneComponent *self)
{
	static const gfloat     ahead[3] = { 0.0f, 0.0f, 1.0f };
	LrgWorld3D             *world;
	LrgEntity3D            *entity;
	LrgCutsceneDirector    *director;
	LrgCutscene            *cutscene;
	g_autoptr(LrgEntity3D)  visitor = NULL;
	guint                   id;

	g_return_val_if_fail (LRG_IS_CUTSCENE_COMPONENT (self), 0);

	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	director = (world != NULL) ? lrg_cutscene_director_get_for_world (world) : NULL;
	if (director == NULL)
		return 0;
	visitor = g_weak_ref_get (&self->visitor);
	if (visitor != NULL && self->role != NULL && *self->role != '\0')
		lrg_cutscene_director_set_role (director, self->role, visitor);

	cutscene = lrg_cutscene_component_get_cutscene (self);
	if (cutscene == NULL && self->path != NULL && !self->load_failed)
	{
		/* a registered one: remember it, so that it can be anchored too */
		cutscene = lrg_cutscene_director_lookup (director, self->path);
		if (cutscene == NULL)
			g_warning ("LrgCutsceneComponent: no cutscene '%s'", self->path);
	}
	if (cutscene == NULL)
		return 0;
	if (self->anchored)
	{
		gfloat p[3], q[4], d[3];

		lrg_entity3d_get_world_position (entity, p);
		lrg_entity3d_get_world_rotation (entity, q);
		lrg_math3d_quat_rotate_vector (q, ahead, d);
		id = lrg_cutscene_director_play_at (director, cutscene, p, atan2f (d[0], d[2]) * 180.0f / (gfloat) G_PI);
	}
	else
		id = lrg_cutscene_director_play (director, cutscene);
	if (id != 0 && !self->played)
	{
		self->played = TRUE;
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_PLAYED]);
	}
	return id;
}
