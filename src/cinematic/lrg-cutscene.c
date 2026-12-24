/* lrg-cutscene.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCutscene: settings (one table drives the properties and the file),
 * roles, choices and the `.rcutscene` format.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "lrg-cutscene.h"
#include "lrg-cutscene-private.h"

#define FORMAT_VERSION (1)

struct _LrgCutscene
{
	GObject parent_instance;

	LrgCutsceneSettings  s;
	LrgSequence         *sequence;
	gboolean             load_failed;
	gboolean             from_path;  /* sequence was read from sequence-path */
	gchar               *base_dir;
	gchar               *path;       /* the file it came from */
	GHashTable          *roles;      /* binding -> LrgCutsceneRole* */
	GPtrArray           *choices;    /* LrgCutsceneChoice* */
};

G_DEFINE_FINAL_TYPE (LrgCutscene, lrg_cutscene, G_TYPE_OBJECT)

/* ==========================================================================
 * Enumerations
 * ========================================================================== */

GType
lrg_cutscene_handback_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_CUTSCENE_HANDBACK_LEAVE, "LRG_CUTSCENE_HANDBACK_LEAVE", "leave" },
			{ LRG_CUTSCENE_HANDBACK_RESTORE, "LRG_CUTSCENE_HANDBACK_RESTORE", "restore" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static ("LrgCutsceneHandback", values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

GType
lrg_cutscene_mark_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_CUTSCENE_MARK_WARP, "LRG_CUTSCENE_MARK_WARP", "warp" },
			{ LRG_CUTSCENE_MARK_BLEND, "LRG_CUTSCENE_MARK_BLEND", "blend" },
			{ LRG_CUTSCENE_MARK_WALK, "LRG_CUTSCENE_MARK_WALK", "walk" },
			{ LRG_CUTSCENE_MARK_HIDDEN, "LRG_CUTSCENE_MARK_HIDDEN", "hidden" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static ("LrgCutsceneMark", values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

GType
lrg_cutscene_hold_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GFlagsValue values[] = {
			{ LRG_CUTSCENE_HOLD_NONE, "LRG_CUTSCENE_HOLD_NONE", "none" },
			{ LRG_CUTSCENE_HOLD_AI, "LRG_CUTSCENE_HOLD_AI", "ai" },
			{ LRG_CUTSCENE_HOLD_NAVIGATION, "LRG_CUTSCENE_HOLD_NAVIGATION", "navigation" },
			{ LRG_CUTSCENE_HOLD_PHYSICS, "LRG_CUTSCENE_HOLD_PHYSICS", "physics" },
			{ LRG_CUTSCENE_HOLD_ANIMATION, "LRG_CUTSCENE_HOLD_ANIMATION", "animation" },
			{ LRG_CUTSCENE_HOLD_ALL, "LRG_CUTSCENE_HOLD_ALL", "all" },
			{ 0, NULL, NULL }
		};
		GType t = g_flags_register_static ("LrgCutsceneHold", values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

typedef enum
{
	KIND_STRING,
	KIND_INT,
	KIND_BOOL,
	KIND_FLOAT,
	KIND_HANDBACK,
	KIND_MARK
} Kind;

typedef struct
{
	const gchar *name;
	const gchar *blurb;
	Kind         kind;
	gsize        offset;
	gfloat       min, max, def;
} Def;

#define AT(field) G_STRUCT_OFFSET (LrgCutsceneSettings, field)

/* What each one does is told in docs/modules/cinematic/cutscene.org. */
static const Def defs[] = {
	{ "name", "What it is registered and sent by", KIND_STRING, AT (name), 0, 0, 0 },
	{ "sequence-path", "The .rseq file", KIND_STRING, AT (sequence_path), 0, 0, 0 },
	{ "anchor", "Query of the entity the sequence plays relative to", KIND_STRING, AT (anchor), 0, 0, 0 },
	{ "freeze-tags", "Entities whose AI stops, by tag, separated by commas", KIND_STRING, AT (freeze_tags), 0, 0, 0 },
	{ "protect-tags", "Entities that must not be hurt, by tag, separated by commas", KIND_STRING, AT (protect_tags),
	  0, 0, 0 },
	{ "clear-tag", "Entities kept out of the area, by tag", KIND_STRING, AT (clear_tag), 0, 0, 0 },
	{ "duck-buses", "Mixer buses made quieter, separated by commas", KIND_STRING, AT (duck_buses), 0, 0, 0 },
	{ "priority", "Higher ones interrupt lower ones", KIND_INT, AT (priority), -1000000, 1000000, 0 },
	{ "handback", "Where actors are afterwards", KIND_HANDBACK, AT (handback), 0, 0,
	  LRG_CUTSCENE_HANDBACK_LEAVE },
	{ "mark", "How actors get to their first pose", KIND_MARK, AT (mark), 0, 0, LRG_CUTSCENE_MARK_WARP },
	{ "queue", "Wait for a running cutscene instead of not playing", KIND_BOOL, AT (queue), 0, 0, TRUE },
	{ "skippable", "Whether the player may skip it", KIND_BOOL, AT (skippable), 0, 0, TRUE },
	{ "block-input", "Take the player's controls", KIND_BOOL, AT (block_input), 0, 0, TRUE },
	{ "hide-hud", "Hide the HUD", KIND_BOOL, AT (hide_hud), 0, 0, TRUE },
	{ "camera-blends", "Blend overlapping camera cuts", KIND_BOOL, AT (camera_blends), 0, 0, TRUE },
	{ "protect-actors", "Actors must not be hurt", KIND_BOOL, AT (protect_actors), 0, 0, TRUE },
	{ "blend-in", "Seconds from the gameplay camera into the first shot, 0 cuts", KIND_FLOAT, AT (blend_in),
	  0, 60, 0 },
	{ "blend-out", "Seconds from the last shot to the gameplay camera, 0 cuts", KIND_FLOAT, AT (blend_out),
	  0, 60, 0 },
	{ "pose-blend-in", "Seconds from the gameplay animation into the first pose", KIND_FLOAT, AT (pose_blend_in),
	  0, 60, 0 },
	{ "pose-blend-out", "Seconds from the last pose into the gameplay animation", KIND_FLOAT, AT (pose_blend_out),
	  0, 60, 0 },
	{ "mark-time", "Seconds an actor glides to its mark", KIND_FLOAT, AT (mark_time), 0, 60, 0.5f },
	{ "walk-speed", "Units per second an actor walks to its mark", KIND_FLOAT, AT (walk_speed), 0.01f, 1000, 1.5f },
	{ "walk-timeout", "Longest wait for actors to arrive", KIND_FLOAT, AT (walk_timeout), 0, 600, 5 },
	{ "skip-after", "Seconds before it can be skipped", KIND_FLOAT, AT (skip_after), 0, 3600, 0 },
	{ "skip-fade", "Seconds of fade around a skip", KIND_FLOAT, AT (skip_fade), 0, 10, 0 },
	{ "time-scale", "Speed of the world meanwhile", KIND_FLOAT, AT (time_scale), 0, 100, 1 },
	{ "letterbox", "Aspect the picture is masked to, 0 for no bars", KIND_FLOAT, AT (letterbox), 0, 16, 0 },
	{ "letterbox-time", "Seconds the bars take to come and go", KIND_FLOAT, AT (letterbox_time), 0, 10, 0.4f },
	{ "fade-in", "Seconds it opens from black", KIND_FLOAT, AT (fade_in), 0, 60, 0 },
	{ "fade-out", "Seconds it closes to black, and the game opens again", KIND_FLOAT, AT (fade_out), 0, 60, 0 },
	{ "duck-gain", "Gain of the ducked buses, 1 leaves them", KIND_FLOAT, AT (duck_gain), 0, 4, 1 },
	{ "duck-time", "Seconds the ducking takes", KIND_FLOAT, AT (duck_time), 0, 60, 0.3f },
	{ "clear-radius", "Radius kept free of clear-tag entities, 0 for none", KIND_FLOAT, AT (clear_radius),
	  0, 10000, 0 },
	{ "preload-lead", "Seconds a cut is announced before it comes", KIND_FLOAT, AT (preload_lead), 0, 600, 2 },
	{ "camera-hears", "Positional sound is heard from the cutscene's camera", KIND_BOOL, AT (camera_hears), 0, 0, FALSE }
};

#define PROP_SEQUENCE (G_N_ELEMENTS (defs) + 1)

static gpointer
slot (LrgCutscene *self,
      guint        i)
{
	return G_STRUCT_MEMBER_P (&self->s, defs[i].offset);
}

static GType
def_enum (const Def *d)
{
	return (d->kind == KIND_HANDBACK) ? LRG_TYPE_CUTSCENE_HANDBACK : LRG_TYPE_CUTSCENE_MARK;
}

static void
lrg_cutscene_get_property (GObject    *object,
                           guint       prop_id,
                           GValue     *value,
                           GParamSpec *pspec)
{
	LrgCutscene *self = LRG_CUTSCENE (object);

	if (prop_id == PROP_SEQUENCE)
	{
		g_value_set_object (value, self->sequence);
		return;
	}
	if (prop_id < 1 || prop_id > G_N_ELEMENTS (defs))
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	switch (defs[prop_id - 1].kind)
	{
	case KIND_STRING:   g_value_set_string (value, *(gchar **) slot (self, prop_id - 1)); break;
	case KIND_INT:      g_value_set_int (value, *(gint *) slot (self, prop_id - 1)); break;
	case KIND_BOOL:     g_value_set_boolean (value, *(gboolean *) slot (self, prop_id - 1)); break;
	case KIND_FLOAT:    g_value_set_float (value, *(gfloat *) slot (self, prop_id - 1)); break;
	case KIND_HANDBACK:
	case KIND_MARK:
	default:            g_value_set_enum (value, *(gint *) slot (self, prop_id - 1)); break;
	}
}

static void
lrg_cutscene_set_property (GObject      *object,
                           guint         prop_id,
                           const GValue *value,
                           GParamSpec   *pspec)
{
	LrgCutscene *self = LRG_CUTSCENE (object);

	if (prop_id == PROP_SEQUENCE)
	{
		lrg_cutscene_set_sequence (self, g_value_get_object (value));
		return;
	}
	if (prop_id < 1 || prop_id > G_N_ELEMENTS (defs))
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	switch (defs[prop_id - 1].kind)
	{
	case KIND_STRING:
	{
		gchar            **s = slot (self, prop_id - 1);
		g_autofree gchar  *old = *s;

		*s = g_value_dup_string (value);
		if (*s != NULL && **s == '\0')
			g_clear_pointer (s, g_free);
		if (defs[prop_id - 1].offset == AT (sequence_path) && g_strcmp0 (old, *s) != 0)
		{
			/* What the old file held is not it any more */
			self->load_failed = FALSE;
			if (self->from_path)
				lrg_cutscene_set_sequence (self, NULL);
		}
		break;
	}
	case KIND_INT:   *(gint *) slot (self, prop_id - 1) = g_value_get_int (value); break;
	case KIND_BOOL:  *(gboolean *) slot (self, prop_id - 1) = g_value_get_boolean (value); break;
	case KIND_FLOAT: *(gfloat *) slot (self, prop_id - 1) = g_value_get_float (value); break;
	case KIND_HANDBACK:
	case KIND_MARK:
	default:         *(gint *) slot (self, prop_id - 1) = g_value_get_enum (value); break;
	}
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static LrgCutsceneRole *
role_new (void)
{
	LrgCutsceneRole *r = g_new0 (LrgCutsceneRole, 1);

	r->hold = LRG_CUTSCENE_HOLD_ALL;
	r->handback = -1;
	r->mark = -1;
	return r;
}

static void
role_free (gpointer data)
{
	LrgCutsceneRole *r = data;

	g_free (r->query);
	g_free (r);
}

static void
option_free (gpointer data)
{
	LrgCutsceneOption *o = data;

	g_free (o->text);
	g_free (o->action);
	g_free (o->target);
	g_free (o);
}

static void
choice_free (gpointer data)
{
	LrgCutsceneChoice *c = data;

	g_free (c->id);
	g_free (c->prompt);
	g_ptr_array_unref (c->options);
	g_free (c);
}

static void
lrg_cutscene_finalize (GObject *object)
{
	LrgCutscene *self = LRG_CUTSCENE (object);
	guint        i;

	for (i = 0; i < G_N_ELEMENTS (defs); i++)
	{
		if (defs[i].kind == KIND_STRING)
			g_free (*(gchar **) slot (self, i));
	}
	g_clear_object (&self->sequence);
	g_free (self->base_dir);
	g_free (self->path);
	g_hash_table_unref (self->roles);
	g_ptr_array_unref (self->choices);

	G_OBJECT_CLASS (lrg_cutscene_parent_class)->finalize (object);
}

static void
lrg_cutscene_class_init (LrgCutsceneClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	guint              i;

	object_class->finalize = lrg_cutscene_finalize;
	object_class->get_property = lrg_cutscene_get_property;
	object_class->set_property = lrg_cutscene_set_property;

	for (i = 0; i < G_N_ELEMENTS (defs); i++)
	{
		const Def  *d = &defs[i];
		GParamSpec *spec;

		switch (d->kind)
		{
		case KIND_STRING:
			spec = g_param_spec_string (d->name, NULL, d->blurb, NULL, rw);
			break;
		case KIND_INT:
			spec = g_param_spec_int (d->name, NULL, d->blurb, (gint) d->min, (gint) d->max, (gint) d->def, rw);
			break;
		case KIND_BOOL:
			spec = g_param_spec_boolean (d->name, NULL, d->blurb, d->def != 0.0f, rw);
			break;
		case KIND_FLOAT:
			spec = g_param_spec_float (d->name, NULL, d->blurb, d->min, d->max, d->def, rw);
			break;
		case KIND_HANDBACK:
		case KIND_MARK:
		default:
			spec = g_param_spec_enum (d->name, NULL, d->blurb, def_enum (d), (gint) d->def, rw);
			break;
		}
		g_object_class_install_property (object_class, i + 1, spec);
	}

	/**
	 * LrgCutscene:sequence:
	 *
	 * The sequence; until one is set or loaded, %NULL.
	 *
	 * Since: 0.34
	 */
	g_object_class_install_property (object_class, PROP_SEQUENCE,
	                                 g_param_spec_object ("sequence", NULL, "The sequence", LRG_TYPE_SEQUENCE, rw));
}

static void
lrg_cutscene_init (LrgCutscene *self)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (defs); i++)
	{
		switch (defs[i].kind)
		{
		case KIND_STRING: break;
		case KIND_FLOAT:  *(gfloat *) slot (self, i) = defs[i].def; break;
		case KIND_INT:
		case KIND_BOOL:
		case KIND_HANDBACK:
		case KIND_MARK:
		default:          *(gint *) slot (self, i) = (gint) defs[i].def; break;
		}
	}
	self->roles = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, role_free);
	self->choices = g_ptr_array_new_with_free_func (choice_free);
}

LrgCutscene *
lrg_cutscene_new (LrgSequence *sequence)
{
	LrgCutscene *self;

	g_return_val_if_fail (sequence == NULL || LRG_IS_SEQUENCE (sequence), NULL);

	self = g_object_new (LRG_TYPE_CUTSCENE, NULL);
	self->sequence = (sequence != NULL) ? g_object_ref (sequence) : NULL;
	return self;
}

const gchar *
lrg_cutscene_get_name (LrgCutscene *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE (self), NULL);

	return (self->s.name != NULL) ? self->s.name : self->path;
}

LrgSequence *
lrg_cutscene_get_sequence (LrgCutscene *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE (self), NULL);

	if (self->sequence == NULL && self->s.sequence_path != NULL && !self->load_failed)
	{
		g_autofree gchar  *path = _lrg_cutscene_resolve_path (self, self->s.sequence_path);
		g_autoptr(GError)  error = NULL;

		self->sequence = lrg_sequence_new_from_file (path, &error);
		if (self->sequence == NULL)
		{
			g_warning ("LrgCutscene: %s", error->message);
			self->load_failed = TRUE;
		}
		self->from_path = self->sequence != NULL;
	}
	return self->sequence;
}

void
lrg_cutscene_set_sequence (LrgCutscene *self,
                           LrgSequence *sequence)
{
	g_return_if_fail (LRG_IS_CUTSCENE (self));
	g_return_if_fail (sequence == NULL || LRG_IS_SEQUENCE (sequence));

	self->from_path = FALSE;
	if (g_set_object (&self->sequence, sequence))
		g_object_notify (G_OBJECT (self), "sequence");
}

/* ==========================================================================
 * Roles and choices
 * ========================================================================== */

static LrgCutsceneRole *
ensure_role (LrgCutscene *self,
             const gchar *binding)
{
	LrgCutsceneRole *r = g_hash_table_lookup (self->roles, binding);

	if (r == NULL)
	{
		r = role_new ();
		g_hash_table_insert (self->roles, g_strdup (binding), r);
	}
	return r;
}

void
lrg_cutscene_bind (LrgCutscene *self,
                   const gchar *binding,
                   const gchar *query)
{
	LrgCutsceneRole *r;

	g_return_if_fail (LRG_IS_CUTSCENE (self));
	g_return_if_fail (binding != NULL);

	r = ensure_role (self, binding);
	g_free (r->query);
	r->query = g_strdup (query);
}

void
lrg_cutscene_set_role_hold (LrgCutscene     *self,
                            const gchar     *binding,
                            LrgCutsceneHold  hold)
{
	g_return_if_fail (LRG_IS_CUTSCENE (self));
	g_return_if_fail (binding != NULL);

	ensure_role (self, binding)->hold = (guint) hold & LRG_CUTSCENE_HOLD_ALL;
}

void
lrg_cutscene_set_role_handback (LrgCutscene         *self,
                                const gchar         *binding,
                                LrgCutsceneHandback  handback)
{
	g_return_if_fail (LRG_IS_CUTSCENE (self));
	g_return_if_fail (binding != NULL);

	ensure_role (self, binding)->handback = (gint) handback;
}

void
lrg_cutscene_set_role_mark (LrgCutscene     *self,
                            const gchar     *binding,
                            LrgCutsceneMark  mark)
{
	g_return_if_fail (LRG_IS_CUTSCENE (self));
	g_return_if_fail (binding != NULL);

	ensure_role (self, binding)->mark = (gint) mark;
}

void
lrg_cutscene_set_role_required (LrgCutscene *self,
                                const gchar *binding,
                                gboolean     required)
{
	g_return_if_fail (LRG_IS_CUTSCENE (self));
	g_return_if_fail (binding != NULL);

	ensure_role (self, binding)->required = !!required;
}

void
lrg_cutscene_add_choice (LrgCutscene *self,
                         const gchar *id,
                         const gchar *prompt,
                         gfloat       seconds,
                         gboolean     hold)
{
	LrgCutsceneChoice *c;

	g_return_if_fail (LRG_IS_CUTSCENE (self));
	g_return_if_fail (id != NULL);

	/* One that is there is changed in place: a director may have it open */
	c = _lrg_cutscene_get_choice (self, id);
	if (c == NULL)
	{
		c = g_new0 (LrgCutsceneChoice, 1);
		c->id = g_strdup (id);
		c->options = g_ptr_array_new_with_free_func (option_free);
		g_ptr_array_add (self->choices, c);
	}
	g_ptr_array_set_size (c->options, 0);
	g_free (c->prompt);
	c->prompt = g_strdup (prompt);
	c->seconds = (isfinite (seconds) && seconds > 0.0f) ? seconds : 0.0f;
	c->hold = !!hold;
	c->fallback = -1;
}

gint
lrg_cutscene_add_option (LrgCutscene *self,
                         const gchar *choice,
                         const gchar *text,
                         const gchar *action,
                         const gchar *target)
{
	LrgCutsceneChoice *c;
	LrgCutsceneOption *o;

	g_return_val_if_fail (LRG_IS_CUTSCENE (self), -1);
	g_return_val_if_fail (choice != NULL, -1);

	c = _lrg_cutscene_get_choice (self, choice);
	if (c == NULL)
		return -1;
	o = g_new0 (LrgCutsceneOption, 1);
	o->text = g_strdup (text);
	o->action = g_strdup (action);
	o->target = (target != NULL && *target != '\0') ? g_strdup (target) : NULL;
	g_ptr_array_add (c->options, o);
	return (gint) c->options->len - 1;
}

void
lrg_cutscene_set_choice_default (LrgCutscene *self,
                                 const gchar *choice,
                                 gint         option)
{
	LrgCutsceneChoice *c;

	g_return_if_fail (LRG_IS_CUTSCENE (self));
	g_return_if_fail (choice != NULL);

	c = _lrg_cutscene_get_choice (self, choice);
	if (c != NULL)
		c->fallback = MAX (option, -1);
}

/* ==========================================================================
 * For the director
 * ========================================================================== */

const LrgCutsceneSettings *
_lrg_cutscene_get_settings (LrgCutscene *self)
{
	return &self->s;
}

const LrgCutsceneRole *
_lrg_cutscene_get_role (LrgCutscene *self,
                        const gchar *binding,
                        const gchar *display_name)
{
	static const LrgCutsceneRole  none = { NULL, LRG_CUTSCENE_HOLD_ALL, -1, -1, FALSE };
	const LrgCutsceneRole        *r = g_hash_table_lookup (self->roles, binding);

	if (r == NULL && display_name != NULL)
		r = g_hash_table_lookup (self->roles, display_name);
	return (r != NULL) ? r : &none;
}

LrgCutsceneChoice *
_lrg_cutscene_get_choice (LrgCutscene *self,
                          const gchar *id)
{
	guint i;

	for (i = 0; i < self->choices->len; i++)
	{
		LrgCutsceneChoice *c = g_ptr_array_index (self->choices, i);

		if (g_strcmp0 (c->id, id) == 0)
			return c;
	}
	return NULL;
}

gboolean
_lrg_cutscene_has_target (LrgCutscene *self,
                          const gchar *target)
{
	guint i, j;

	for (i = 0; i < self->choices->len; i++)
	{
		const LrgCutsceneChoice *c = g_ptr_array_index (self->choices, i);

		for (j = 0; j < c->options->len; j++)
		{
			if (g_strcmp0 (((LrgCutsceneOption *) g_ptr_array_index (c->options, j))->target, target) == 0)
				return TRUE;
		}
	}
	return FALSE;
}

const gchar *
_lrg_cutscene_get_path (LrgCutscene *self)
{
	return self->path;
}

gchar *
_lrg_cutscene_resolve_path (LrgCutscene *self,
                            const gchar *path)
{
	if (g_path_is_absolute (path) || self->base_dir == NULL)
		return g_strdup (path);
	return g_build_filename (self->base_dir, path, NULL);
}

LrgCutscene *
_lrg_cutscene_copy_with_sequence (LrgCutscene *self,
                                  LrgSequence *sequence,
                                  const gchar *name)
{
	LrgCutscene    *copy = lrg_cutscene_new (sequence);
	GHashTableIter  iter;
	gpointer        key, value;
	guint           i, j;

	for (i = 0; i < G_N_ELEMENTS (defs); i++)
	{
		if (defs[i].kind == KIND_STRING)
			*(gchar **) slot (copy, i) = g_strdup (*(gchar **) slot (self, i));
		else   /* gint, gboolean and gfloat are all four bytes */
			memcpy (slot (copy, i), slot (self, i), sizeof (gint));
	}
	g_free (copy->s.name);
	copy->s.name = g_strdup (name);
	g_clear_pointer (&copy->s.sequence_path, g_free);
	copy->base_dir = g_strdup (self->base_dir);

	g_hash_table_iter_init (&iter, self->roles);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		LrgCutsceneRole *r = ensure_role (copy, key);

		*r = *(LrgCutsceneRole *) value;
		r->query = g_strdup (r->query);
	}
	for (i = 0; i < self->choices->len; i++)
	{
		const LrgCutsceneChoice *c = g_ptr_array_index (self->choices, i);

		lrg_cutscene_add_choice (copy, c->id, c->prompt, c->seconds, c->hold);
		for (j = 0; j < c->options->len; j++)
		{
			const LrgCutsceneOption *o = g_ptr_array_index (c->options, j);

			lrg_cutscene_add_option (copy, c->id, o->text, o->action, o->target);
		}
		lrg_cutscene_set_choice_default (copy, c->id, c->fallback);
	}
	return copy;
}

/* ==========================================================================
 * Reading
 * ========================================================================== */

static YamlMapping *
mapping_of (YamlNode *node)
{
	return (node != NULL && yaml_node_get_node_type (node) == YAML_NODE_MAPPING) ? yaml_node_get_mapping (node) : NULL;
}

static YamlSequence *
sequence_of (YamlNode *node)
{
	return (node != NULL && yaml_node_get_node_type (node) == YAML_NODE_SEQUENCE) ? yaml_node_get_sequence (node) : NULL;
}

/* One mapping of a file, and what to call it when something is wrong there */
typedef struct
{
	YamlMapping *map;
	const gchar *file;
	const gchar *where;   /* "", "role 'hero': " */
} Part;

static void complain (const Part  *p,
                      const gchar *format,
                      ...) G_GNUC_PRINTF (2, 3);

/* A mistake in a file costs that one setting, not the cutscene, but it has
 * to be told: nothing else shows it. */
static void
complain (const Part  *p,
          const gchar *format,
          ...)
{
	g_autofree gchar *text = NULL;
	va_list           args;

	va_start (args, format);
	text = g_strdup_vprintf (format, args);
	va_end (args);
	g_warning ("LrgCutscene: %s: %s%s", p->file, p->where, text);
}

/* Tells of the keys that are not in @known (%NULL-terminated).  @settings:
 * those in defs are fine, too. */
static void
check_keys (const Part         *p,
            const gchar *const *known,
            gboolean            settings)
{
	guint i, j;

	for (i = 0; i < yaml_mapping_get_size (p->map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (p->map, i);
		g_autofree gchar *name = g_strdelimit (g_strdup (key), "_", '-');
		gboolean          found = g_strv_contains (known, key);

		for (j = 0; settings && !found && j < G_N_ELEMENTS (defs); j++)
			found = strcmp (name, defs[j].name) == 0;
		if (!found)
			complain (p, "there is no key '%s'", key);
	}
}

static const gchar *
scalar (const Part  *p,
        const gchar *key)
{
	YamlNode *node = yaml_mapping_get_member (p->map, key);

	if (node == NULL || yaml_node_get_node_type (node) == YAML_NODE_NULL)
		return NULL;
	if (yaml_node_get_node_type (node) != YAML_NODE_SCALAR)
	{
		complain (p, "'%s' is a list or a mapping, not one value", key);
		return NULL;
	}
	return yaml_node_get_scalar (node);
}

static gboolean
read_bool (const Part  *p,
           const gchar *key,
           gboolean     def)
{
	static const gchar *const words[] = { "false", "true", "no", "yes", "off", "on", "0", "1" };
	const gchar              *text = scalar (p, key);
	guint                     i;

	if (text == NULL || *text == '\0')
		return def;
	for (i = 0; i < G_N_ELEMENTS (words); i++)
	{
		if (g_ascii_strcasecmp (text, words[i]) == 0)
			return (i & 1) != 0;
	}
	complain (p, "'%s: %s' is neither true nor false", key, text);
	return def;
}

static gfloat
read_float (const Part  *p,
            const gchar *key,
            gfloat       def)
{
	const gchar *text = scalar (p, key);
	gchar       *end = NULL;
	gdouble      v;

	if (text == NULL || *text == '\0')
		return def;
	v = g_ascii_strtod (text, &end);
	if (end != text && *end == '\0' && isfinite (v))
		return (gfloat) v;
	complain (p, "'%s: %s' is not a number", key, text);
	return def;
}

/* @def for none or an unknown nick */
static gint
read_enum (const Part  *p,
           const gchar *key,
           GType        type,
           gint         def)
{
	g_autoptr(GEnumClass)  klass = g_type_class_ref (type);
	const gchar           *text = scalar (p, key);
	GEnumValue            *v;

	if (text == NULL || *text == '\0')
		return def;
	v = g_enum_get_value_by_nick (klass, text);
	if (v != NULL)
		return v->value;
	complain (p, "'%s: %s' is not known", key, text);
	return def;
}

/* "ai, physics" or [ai, physics]; all of it for none or only unknown ones */
static guint
read_hold (const Part *p)
{
	g_autoptr(GFlagsClass)  klass = g_type_class_ref (LRG_TYPE_CUTSCENE_HOLD);
	g_autoptr(GString)      text = g_string_new (NULL);
	g_auto(GStrv)           words = NULL;
	YamlSequence           *list = sequence_of (yaml_mapping_get_member (p->map, "hold"));
	guint                   out = 0, known = 0, unknown = 0, i;

	if (list == NULL)
	{
		const gchar *one = scalar (p, "hold");

		if (one == NULL)
			return LRG_CUTSCENE_HOLD_ALL;
		g_string_append (text, one);
	}
	for (i = 0; list != NULL && i < yaml_sequence_get_length (list); i++)
	{
		YamlNode *node = yaml_sequence_get_element (list, i);

		if (yaml_node_get_node_type (node) == YAML_NODE_SCALAR)
			g_string_append_printf (text, "%s,", yaml_node_get_scalar (node));
		else
			complain (p, "'hold' has something that is no word");
	}
	words = g_strsplit_set (text->str, ", |", -1);
	for (i = 0; words[i] != NULL; i++)
	{
		GFlagsValue *v = g_flags_get_value_by_nick (klass, words[i]);

		if (*words[i] == '\0')
			continue;
		if (v != NULL)
		{
			out |= v->value;
			known++;
			continue;
		}
		complain (p, "'hold' does not know '%s'", words[i]);
		unknown++;
	}
	return (known == 0 && unknown > 0) ? (guint) LRG_CUTSCENE_HOLD_ALL : out;
}

/* "blend-in" -> "blend_in", as the engine's files are written */
static gchar *
file_key (const gchar *name)
{
	return g_strdelimit (g_strdup (name), "-", '_');
}

static void
read_settings (LrgCutscene *self,
               const Part  *p)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (defs); i++)
	{
		const Def        *d = &defs[i];
		g_autofree gchar *file = file_key (d->name);
		const gchar      *key = file;
		const gchar      *text;
		gfloat            number;

		if (yaml_mapping_get_member (p->map, key) == NULL)
			key = d->name;
		if (yaml_mapping_get_member (p->map, key) == NULL)
			continue;
		switch (d->kind)
		{
		case KIND_STRING:
			text = scalar (p, key);
			if (text != NULL)
				g_object_set (self, d->name, text, NULL);
			break;
		case KIND_BOOL:
			*(gboolean *) slot (self, i) = read_bool (p, key, d->def != 0.0f);
			break;
		case KIND_INT:
			number = read_float (p, key, d->def);
			*(gint *) slot (self, i) = (gint) CLAMP (number, d->min, d->max);
			break;
		case KIND_FLOAT:
			number = read_float (p, key, d->def);
			*(gfloat *) slot (self, i) = CLAMP (number, d->min, d->max);
			break;
		case KIND_HANDBACK:
		case KIND_MARK:
		default:
			*(gint *) slot (self, i) = read_enum (p, key, def_enum (d), (gint) d->def);
			break;
		}
	}
}

static void
read_role (LrgCutscene *self,
           Part        *p)
{
	static const gchar *const  keys[] = { "binding", "is", "hold", "handback", "mark", "required", NULL };
	const gchar               *binding = scalar (p, "binding");
	g_autofree gchar          *where = NULL;
	LrgCutsceneRole           *r;

	if (binding == NULL)
	{
		complain (p, "a role has no 'binding'");
		return;
	}
	p->where = where = g_strdup_printf ("role '%s': ", binding);
	check_keys (p, keys, FALSE);
	lrg_cutscene_bind (self, binding, scalar (p, "is"));
	r = ensure_role (self, binding);
	r->hold = read_hold (p);
	r->handback = read_enum (p, "handback", LRG_TYPE_CUTSCENE_HANDBACK, -1);
	r->mark = read_enum (p, "mark", LRG_TYPE_CUTSCENE_MARK, -1);
	r->required = read_bool (p, "required", FALSE);
	p->where = "";
}

static void
read_choice (LrgCutscene *self,
             Part        *p)
{
	static const gchar *const  keys[] = { "id", "prompt", "seconds", "hold", "default", "options", NULL };
	static const gchar *const  option_keys[] = { "text", "action", "target", NULL };
	const gchar               *id = scalar (p, "id");
	g_autofree gchar          *where = NULL;
	YamlNode                  *node = yaml_mapping_get_member (p->map, "options");
	YamlSequence              *options = sequence_of (node);
	gfloat                     fallback;
	guint                      i;

	if (id == NULL)
	{
		complain (p, "a choice has no 'id'");
		return;
	}
	p->where = where = g_strdup_printf ("choice '%s': ", id);
	check_keys (p, keys, FALSE);
	lrg_cutscene_add_choice (self, id, scalar (p, "prompt"), read_float (p, "seconds", 0.0f),
	                         read_bool (p, "hold", TRUE));
	fallback = read_float (p, "default", -1.0f);
	lrg_cutscene_set_choice_default (self, id, (gint) CLAMP (fallback, -1.0f, 1e6f));
	if (node != NULL && options == NULL)
		complain (p, "'options' is not a list");
	for (i = 0; options != NULL && i < yaml_sequence_get_length (options); i++)
	{
		Part o = *p;

		o.map = mapping_of (yaml_sequence_get_element (options, i));
		if (o.map == NULL)
		{
			complain (p, "option %u is not a mapping", i);
			continue;
		}
		check_keys (&o, option_keys, FALSE);
		lrg_cutscene_add_option (self, id, scalar (&o, "text"), scalar (&o, "action"), scalar (&o, "target"));
	}
	p->where = "";
}

/* Hands every mapping of the list @key to @read. */
static void
read_list (LrgCutscene *self,
           const Part  *p,
           const gchar *key,
           void       (*read) (LrgCutscene *self, Part *p))
{
	YamlNode     *node = yaml_mapping_get_member (p->map, key);
	YamlSequence *seq = sequence_of (node);
	guint         i;

	if (node != NULL && seq == NULL)
		complain (p, "'%s' is not a list", key);
	for (i = 0; seq != NULL && i < yaml_sequence_get_length (seq); i++)
	{
		Part one = *p;

		one.map = mapping_of (yaml_sequence_get_element (seq, i));
		if (one.map != NULL)
			read (self, &one);
		else
			complain (p, "'%s' has something that is not a mapping", key);
	}
}

/* @file: what to call it in warnings */
static LrgCutscene *
read_cutscene (const gchar  *data,
               gssize        length,
               const gchar  *base_dir,
               const gchar  *file,
               GError      **error)
{
	static const gchar *const  keys[] = { "type", "version", "sequence", "roles", "choices", NULL };
	g_autoptr(LrgCutscene)     self = NULL;
	g_autoptr(YamlParser)      parser = NULL;
	g_autoptr(GError)          local = NULL;
	Part                       p = { NULL, file, "" };
	const gchar               *type;
	const gchar               *version;
	guint64                    number = 0;

	parser = yaml_parser_new ();
	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		g_set_error (error, LRG_SEQUENCE_ERROR, LRG_SEQUENCE_ERROR_PARSE, "%s", local->message);
		return NULL;
	}
	p.map = mapping_of (yaml_parser_get_root (parser));
	type = (p.map != NULL) ? scalar (&p, "type") : NULL;
	if (g_strcmp0 (type, "cutscene") != 0)
	{
		g_set_error (error, LRG_SEQUENCE_ERROR, LRG_SEQUENCE_ERROR_INVALID, "type is '%s', not 'cutscene'",
		             type != NULL ? type : "missing");
		return NULL;
	}
	version = scalar (&p, "version");
	if (version != NULL && !g_ascii_string_to_unsigned (version, 10, 1, G_MAXUINT32, &number, NULL))
	{
		g_set_error (error, LRG_SEQUENCE_ERROR, LRG_SEQUENCE_ERROR_INVALID, "'version: %s' is not a format version",
		             version);
		return NULL;
	}
	if (number > FORMAT_VERSION)
	{
		g_set_error (error, LRG_SEQUENCE_ERROR, LRG_SEQUENCE_ERROR_VERSION, "format version %s is newer than %d",
		             version, FORMAT_VERSION);
		return NULL;
	}

	self = lrg_cutscene_new (NULL);
	self->base_dir = g_strdup (base_dir);
	check_keys (&p, keys, TRUE);
	read_settings (self, &p);
	if (self->s.sequence_path == NULL)
		self->s.sequence_path = g_strdup (scalar (&p, "sequence"));
	read_list (self, &p, "roles", read_role);
	read_list (self, &p, "choices", read_choice);
	return g_steal_pointer (&self);
}

LrgCutscene *
lrg_cutscene_new_from_data (const gchar  *data,
                            gssize        length,
                            const gchar  *base_dir,
                            GError      **error)
{
	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return read_cutscene (data, length, base_dir, "(data)", error);
}

LrgCutscene *
lrg_cutscene_new_from_file (const gchar  *path,
                            GError      **error)
{
	g_autoptr(LrgCutscene) self = NULL;
	g_autoptr(LrgSequence) sequence = NULL;
	g_autofree gchar      *text = NULL;
	g_autofree gchar      *dir = NULL;
	g_autoptr(GError)      local = NULL;
	gsize                  len = 0;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	dir = g_path_get_dirname (path);
	if (g_str_has_suffix (path, ".rseq"))
	{
		sequence = lrg_sequence_new_from_file (path, error);
		if (sequence == NULL)
			return NULL;
		self = lrg_cutscene_new (sequence);
		self->base_dir = g_strdup (dir);
		self->path = g_strdup (path);
		self->s.sequence_path = g_path_get_basename (path);
		self->from_path = TRUE;
		return g_steal_pointer (&self);
	}

	if (!g_file_get_contents (path, &text, &len, &local))
	{
		g_set_error (error, LRG_SEQUENCE_ERROR, LRG_SEQUENCE_ERROR_IO, "%s", local->message);
		return NULL;
	}
	self = read_cutscene (text, (gssize) len, dir, path, &local);
	if (self == NULL)
	{
		g_set_error (error, LRG_SEQUENCE_ERROR, local->code, "%s: %s", path, local->message);
		return NULL;
	}
	self->path = g_strdup (path);
	if (self->s.sequence_path != NULL)
	{
		g_autofree gchar *full = _lrg_cutscene_resolve_path (self, self->s.sequence_path);

		self->sequence = lrg_sequence_new_from_file (full, error);
		if (self->sequence == NULL)
			return NULL;
		self->from_path = TRUE;
	}
	return g_steal_pointer (&self);
}

/* ==========================================================================
 * Writing
 * ========================================================================== */

static void
put_string (YamlMapping *map,
            const gchar *key,
            const gchar *value)
{
	if (value != NULL)
		yaml_mapping_set_string_member (map, key, value);
}

/* Shortest text that reads back as the same float */
static void
put_float (YamlMapping *map,
           const gchar *key,
           gfloat       value)
{
	gchar text[G_ASCII_DTOSTR_BUF_SIZE];

	g_ascii_formatd (text, sizeof text, "%.6g", (gdouble) value);
	if ((gfloat) g_ascii_strtod (text, NULL) != value)
		g_ascii_formatd (text, sizeof text, "%.9g", (gdouble) value);
	yaml_mapping_set_double_member (map, key, g_ascii_strtod (text, NULL));
}

static const gchar *
enum_nick (GType type,
           gint  value)
{
	g_autoptr(GEnumClass)  klass = g_type_class_ref (type);
	GEnumValue            *v = g_enum_get_value (klass, value);

	return (v != NULL) ? v->value_nick : NULL;
}

static YamlNode *
role_to_node (const gchar           *binding,
              const LrgCutsceneRole *r)
{
	YamlNode    *node = yaml_node_new_mapping (NULL);
	YamlMapping *map = yaml_node_get_mapping (node);

	put_string (map, "binding", binding);
	put_string (map, "is", r->query);
	if (r->hold != LRG_CUTSCENE_HOLD_ALL)
	{
		g_autoptr(GString)     hold = g_string_new (NULL);
		g_autoptr(GFlagsClass) klass = g_type_class_ref (LRG_TYPE_CUTSCENE_HOLD);
		guint                  bit;

		for (bit = 1; bit < (guint) LRG_CUTSCENE_HOLD_ALL; bit <<= 1)
		{
			if (r->hold & bit)
				g_string_append_printf (hold, "%s%s", hold->len > 0 ? "," : "",
				                        g_flags_get_first_value (klass, bit)->value_nick);
		}
		put_string (map, "hold", hold->len > 0 ? hold->str : "none");
	}
	if (r->handback >= 0)
		put_string (map, "handback", enum_nick (LRG_TYPE_CUTSCENE_HANDBACK, r->handback));
	if (r->mark >= 0)
		put_string (map, "mark", enum_nick (LRG_TYPE_CUTSCENE_MARK, r->mark));
	if (r->required)
		yaml_mapping_set_boolean_member (map, "required", TRUE);
	return node;
}

static YamlNode *
choice_to_node (const LrgCutsceneChoice *c)
{
	YamlNode            *node = yaml_node_new_mapping (NULL);
	YamlMapping         *map = yaml_node_get_mapping (node);
	g_autoptr(YamlNode)  options = yaml_node_new_sequence (NULL);
	guint                i;

	put_string (map, "id", c->id);
	put_string (map, "prompt", c->prompt);
	if (c->seconds > 0.0f)
		put_float (map, "seconds", c->seconds);
	if (!c->hold)
		yaml_mapping_set_boolean_member (map, "hold", FALSE);
	if (c->fallback >= 0)
		yaml_mapping_set_int_member (map, "default", c->fallback);
	for (i = 0; i < c->options->len; i++)
	{
		const LrgCutsceneOption *o = g_ptr_array_index (c->options, i);
		g_autoptr(YamlNode)      one = yaml_node_new_mapping (NULL);

		put_string (yaml_node_get_mapping (one), "text", o->text);
		put_string (yaml_node_get_mapping (one), "action", o->action);
		put_string (yaml_node_get_mapping (one), "target", o->target);
		yaml_sequence_add_element (yaml_node_get_sequence (options), one);
	}
	yaml_mapping_set_member (map, "options", options);
	return node;
}

gchar *
lrg_cutscene_to_data (LrgCutscene  *self,
                      GError      **error)
{
	g_autoptr(YamlNode)      root = NULL;
	g_autoptr(YamlDocument)  doc = NULL;
	g_autoptr(YamlGenerator) gen = NULL;
	g_autoptr(GError)        local = NULL;
	YamlMapping             *map;
	gchar                   *text;
	guint                    i;

	g_return_val_if_fail (LRG_IS_CUTSCENE (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (self->s.sequence_path == NULL && self->sequence != NULL)
		g_message ("LrgCutscene: '%s' has no sequence-path: its sequence is not in the file",
		           lrg_cutscene_get_name (self) != NULL ? lrg_cutscene_get_name (self) : "");
	root = yaml_node_new_mapping (NULL);
	map = yaml_node_get_mapping (root);
	put_string (map, "type", "cutscene");
	yaml_mapping_set_int_member (map, "version", FORMAT_VERSION);

	/* Only what differs from the defaults */
	for (i = 0; i < G_N_ELEMENTS (defs); i++)
	{
		const Def        *d = &defs[i];
		g_autofree gchar *key = file_key (d->name);

		switch (d->kind)
		{
		case KIND_STRING:
			put_string (map, key, *(gchar **) slot (self, i));
			break;
		case KIND_FLOAT:
			if (*(gfloat *) slot (self, i) != d->def)
				put_float (map, key, *(gfloat *) slot (self, i));
			break;
		case KIND_INT:
			if (*(gint *) slot (self, i) != (gint) d->def)
				yaml_mapping_set_int_member (map, key, *(gint *) slot (self, i));
			break;
		case KIND_BOOL:
			if (*(gboolean *) slot (self, i) != (d->def != 0.0f))
				yaml_mapping_set_boolean_member (map, key, *(gboolean *) slot (self, i));
			break;
		case KIND_HANDBACK:
		case KIND_MARK:
		default:
			if (*(gint *) slot (self, i) != (gint) d->def)
				put_string (map, key, enum_nick (def_enum (d), *(gint *) slot (self, i)));
			break;
		}
	}

	if (g_hash_table_size (self->roles) > 0)
	{
		g_autoptr(YamlNode)  roles = yaml_node_new_sequence (NULL);
		g_autoptr(GList)     keys = g_list_sort (g_hash_table_get_keys (self->roles), (GCompareFunc) g_strcmp0);
		GList               *l;

		for (l = keys; l != NULL; l = l->next)
		{
			g_autoptr(YamlNode) one = role_to_node (l->data, g_hash_table_lookup (self->roles, l->data));

			yaml_sequence_add_element (yaml_node_get_sequence (roles), one);
		}
		yaml_mapping_set_member (map, "roles", roles);
	}
	if (self->choices->len > 0)
	{
		g_autoptr(YamlNode) choices = yaml_node_new_sequence (NULL);

		for (i = 0; i < self->choices->len; i++)
		{
			g_autoptr(YamlNode) one = choice_to_node (g_ptr_array_index (self->choices, i));

			yaml_sequence_add_element (yaml_node_get_sequence (choices), one);
		}
		yaml_mapping_set_member (map, "choices", choices);
	}

	doc = yaml_document_new_with_root (root);
	gen = yaml_generator_new ();
	yaml_generator_set_document (gen, doc);
	text = yaml_generator_to_data (gen, NULL, &local);
	if (text == NULL)
		g_set_error (error, LRG_SEQUENCE_ERROR, LRG_SEQUENCE_ERROR_IO, "%s",
		             local != NULL ? local->message : "YAML generation failed");
	return text;
}

gboolean
lrg_cutscene_save_to_file (LrgCutscene  *self,
                           const gchar  *path,
                           GError      **error)
{
	g_autofree gchar  *text = NULL;
	g_autoptr(GError)  local = NULL;

	g_return_val_if_fail (LRG_IS_CUTSCENE (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);

	text = lrg_cutscene_to_data (self, error);
	if (text == NULL)
		return FALSE;
	if (!g_file_set_contents (path, text, -1, &local))
	{
		g_set_error (error, LRG_SEQUENCE_ERROR, LRG_SEQUENCE_ERROR_IO, "%s", local->message);
		return FALSE;
	}
	return TRUE;
}
