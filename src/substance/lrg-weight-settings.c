/* lrg-weight-settings.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <stddef.h>
#include <string.h>
#include <yaml-glib.h>

#include "lrg-weight-settings.h"
#include "lrg-weight-settings-private.h"
#include "lrg-substance-parts.h"
#include "../world3d/lrg-world3d.h"

#define LEVEL_KEY "lrg-weight-settings"

struct _LrgWeightSettings
{
	LrgComponent parent_instance;

	WeightRules  rules;
	guint        version;
};

G_DEFINE_FINAL_TYPE (LrgWeightSettings, lrg_weight_settings, LRG_TYPE_COMPONENT)
G_DEFINE_QUARK (lrg-weight-settings-error-quark, lrg_weight_settings_error)

enum
{
	PROP_0,
	PROP_WEIGHT,
	PROP_TOUCHING,
	PROP_MOVING,
	PROP_PUSHING,
	PROP_IMPACTS,
	PROP_SINKING,
	PROP_WEIGHT_SCALE,
	PROP_FRICTION_SCALE,
	PROP_BOUNCE_SCALE,
	PROP_ROLLING_SCALE,
	PROP_BOUNCE_FROM,
	PROP_WET_FROM,
	PROP_MOVING_DAMPING,
	PROP_MOVING_SPEED,
	PROP_REST_ANGLE,
	PROP_PUSH_SCALE,
	PROP_PUSH_SLIPPERY,
	PROP_PUSH_USUAL,
	PROP_PUSH_ROUGH,
	PROP_PUSH_BRACED,
	PROP_KEEP_UP,
	PROP_BEARS,
	N_PROPS
};

/* where the value of a property is, by its number */
static const gsize places[N_PROPS] = {
	0,
	offsetof (WeightRules, weight),
	offsetof (WeightRules, touching),
	offsetof (WeightRules, moving),
	offsetof (WeightRules, pushing),
	offsetof (WeightRules, impacts),
	offsetof (WeightRules, sinking),
	offsetof (WeightRules, weight_scale),
	offsetof (WeightRules, friction_scale),
	offsetof (WeightRules, bounce_scale),
	offsetof (WeightRules, rolling_scale),
	offsetof (WeightRules, bounce_from),
	offsetof (WeightRules, wet_from),
	offsetof (WeightRules, moving_damping),
	offsetof (WeightRules, moving_speed),
	offsetof (WeightRules, rest_angle),
	offsetof (WeightRules, push_scale),
	offsetof (WeightRules, push_slippery),
	offsetof (WeightRules, push_usual),
	offsetof (WeightRules, push_rough),
	offsetof (WeightRules, push_braced),
	offsetof (WeightRules, keep_up),
	offsetof (WeightRules, bears)
};

static GParamSpec *properties[N_PROPS];
/* settings may be swapped for others: numbers are never used twice */
static guint       versions = 1;

GType
lrg_weight_switch_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_WEIGHT_SWITCH_AS_LEVEL, "LRG_WEIGHT_SWITCH_AS_LEVEL", "as-level" },
			{ LRG_WEIGHT_SWITCH_ON, "LRG_WEIGHT_SWITCH_ON", "on" },
			{ LRG_WEIGHT_SWITCH_OFF, "LRG_WEIGHT_SWITCH_OFF", "off" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgWeightSwitch", values));
	}
	return type;
}

static void
lrg_weight_settings_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	const guint8 *rules = (const guint8 *) &LRG_WEIGHT_SETTINGS (object)->rules;

	if (prop_id == PROP_0 || prop_id >= N_PROPS)
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	else if (G_IS_PARAM_SPEC_BOOLEAN (pspec))
		g_value_set_boolean (value, *(const gboolean *) (gconstpointer) (rules + places[prop_id]));
	else
		g_value_set_double (value, *(const gdouble *) (gconstpointer) (rules + places[prop_id]));
}

static void
lrg_weight_settings_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgWeightSettings *self = LRG_WEIGHT_SETTINGS (object);
	guint8            *rules = (guint8 *) &self->rules;

	if (prop_id == PROP_0 || prop_id >= N_PROPS)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	if (G_IS_PARAM_SPEC_BOOLEAN (pspec))
		*(gboolean *) (gpointer) (rules + places[prop_id]) = g_value_get_boolean (value);
	else
		*(gdouble *) (gpointer) (rules + places[prop_id]) = g_value_get_double (value);
	self->version = ++versions;
}

static void
lrg_weight_settings_world_entered (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	/* the first one of a level counts */
	if (g_object_get_data (G_OBJECT (world), LEVEL_KEY) == NULL)
		g_object_set_data (G_OBJECT (world), LEVEL_KEY, component);
}

static void
lrg_weight_settings_world_exited (LrgComponent *component,
                                  LrgWorld3D   *world)
{
	if (g_object_get_data (G_OBJECT (world), LEVEL_KEY) == component)
		g_object_set_data (G_OBJECT (world), LEVEL_KEY, NULL);
}

static void
lrg_weight_settings_class_init (LrgWeightSettingsClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_weight_settings_get_property;
	object_class->set_property = lrg_weight_settings_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_weight_settings_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_weight_settings_world_exited;

	/**
	 * LrgWeightSettings:weight:
	 *
	 * Things that say what they are made of weigh it.
	 *
	 * Since: 0.36
	 */
	properties[PROP_WEIGHT] = g_param_spec_boolean ("weight", NULL, "Things that say what they are made of weigh it", FALSE, rw);
	/**
	 * LrgWeightSettings:touching:
	 *
	 * They touch by their materials: friction, bounce, rolling.
	 *
	 * Since: 0.36
	 */
	properties[PROP_TOUCHING] = g_param_spec_boolean ("touching", NULL, "They touch by their materials: friction, bounce, rolling", FALSE, rw);
	/**
	 * LrgWeightSettings:moving:
	 *
	 * Liquid and loose fillings move inside of them.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MOVING] = g_param_spec_boolean ("moving", NULL, "Liquid and loose fillings move inside of them", FALSE, rw);
	/**
	 * LrgWeightSettings:pushing:
	 *
	 * People and whoever has a pusher3d push things by their strength.
	 *
	 * Since: 0.36
	 */
	properties[PROP_PUSHING] = g_param_spec_boolean ("pushing", NULL, "People and whoever has a pusher3d push things by their strength", FALSE, rw);
	/**
	 * LrgWeightSettings:impacts:
	 *
	 * Blows sound by what they are made of.
	 *
	 * Since: 0.36
	 */
	properties[PROP_IMPACTS] = g_param_spec_boolean ("impacts", NULL, "Blows sound by what they are made of", FALSE, rw);
	/**
	 * LrgWeightSettings:sinking:
	 *
	 * What stands on something soft sinks into it, while they touch by their materials.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SINKING] = g_param_spec_boolean ("sinking", NULL, "What stands on something soft sinks into it", FALSE, rw);
	/**
	 * LrgWeightSettings:weight-scale:
	 *
	 * Times as heavy as in nature.
	 *
	 * Since: 0.36
	 */
	properties[PROP_WEIGHT_SCALE] =
		g_param_spec_double ("weight-scale", NULL, "Times as heavy as in nature", 0.001, 1000.0, 1.0, rw);
	/**
	 * LrgWeightSettings:friction-scale:
	 *
	 * Times the friction of the pair.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FRICTION_SCALE] =
		g_param_spec_double ("friction-scale", NULL, "Times the friction of the pair", 0.0, 100.0, 1.0, rw);
	/**
	 * LrgWeightSettings:bounce-scale:
	 *
	 * Times the speed that comes back of a blow; never more than all of it.
	 *
	 * Since: 0.36
	 */
	properties[PROP_BOUNCE_SCALE] =
		g_param_spec_double ("bounce-scale", NULL, "Times the speed that comes back of a blow; never more than all of it", 0.0, 100.0, 1.0, rw);
	/**
	 * LrgWeightSettings:rolling-scale:
	 *
	 * Times the resistance of rolling.
	 *
	 * Since: 0.36
	 */
	properties[PROP_ROLLING_SCALE] =
		g_param_spec_double ("rolling-scale", NULL, "Times the resistance of rolling", 0.0, 1000.0, 1.0, rw);
	/**
	 * LrgWeightSettings:bounce-from:
	 *
	 * m/s below which nothing bounces.
	 *
	 * Since: 0.36
	 */
	properties[PROP_BOUNCE_FROM] =
		g_param_spec_double ("bounce-from", NULL, "m/s below which nothing bounces", 0.0, 100.0, 0.5, rw);
	/**
	 * LrgWeightSettings:wet-from:
	 *
	 * kg of water on a square metre of surface with which that is quite wet: a tenth of a
	 * millimetre.  Tyres lose their grip between 0.025 and 0.23 mm (Kulakowski and Harwood,
	 * ASTM STP 1031, 1990).  What drinks is as wet outside as it is full.
	 *
	 * Since: 0.36
	 */
	properties[PROP_WET_FROM] =
		g_param_spec_double ("wet-from", NULL, "kg of water on a square metre with which a surface is quite wet", 0.0001, 1000.0, 0.1, rw);
	/**
	 * LrgWeightSettings:moving-damping:
	 *
	 * Times as fast as a liquid in a smooth tank calms down, which follows from its
	 * viscosity and the size of the tank (Miles; Stephens, Leonard and Perry, NASA TN
	 * D-1367, 1962).  Ribs, baffles and foam make it ten times as much and more.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MOVING_DAMPING] =
		g_param_spec_double ("moving-damping", NULL, "Times as fast as a liquid in a smooth tank calms down", 0.0, 1000.0, 1.0, rw);
	/**
	 * LrgWeightSettings:moving-speed:
	 *
	 * How fast liquids swing by nature; not faster.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MOVING_SPEED] =
		g_param_spec_double ("moving-speed", NULL, "How fast liquids swing by nature; not faster", 0.1, 1.0, 1.0, rw);
	/**
	 * LrgWeightSettings:rest-angle:
	 *
	 * Degrees at which loose stuff slides whose material does not say.
	 *
	 * Since: 0.36
	 */
	properties[PROP_REST_ANGLE] =
		g_param_spec_double ("rest-angle", NULL, "Degrees at which loose stuff slides whose material does not say", 0.0, 89.0, 35.0, rw);
	/**
	 * LrgWeightSettings:push-scale:
	 *
	 * Times as strong as people are.
	 *
	 * Since: 0.36
	 */
	properties[PROP_PUSH_SCALE] =
		g_param_spec_double ("push-scale", NULL, "Times as strong as people are", 0.0, 1000.0, 1.0, rw);
	/**
	 * LrgWeightSettings:push-slippery:
	 *
	 * N one person pushes with on a slippery floor.
	 *
	 * Since: 0.36
	 */
	properties[PROP_PUSH_SLIPPERY] =
		g_param_spec_double ("push-slippery", NULL, "N one person pushes with on a slippery floor", 0.0, 1e6, 100.0, rw);
	/**
	 * LrgWeightSettings:push-usual:
	 *
	 * N on a usual floor.
	 *
	 * Since: 0.36
	 */
	properties[PROP_PUSH_USUAL] =
		g_param_spec_double ("push-usual", NULL, "N on a usual floor", 0.0, 1e6, 200.0, rw);
	/**
	 * LrgWeightSettings:push-rough:
	 *
	 * N on a rough floor.
	 *
	 * Since: 0.36
	 */
	properties[PROP_PUSH_ROUGH] =
		g_param_spec_double ("push-rough", NULL, "N on a rough floor", 0.0, 1e6, 300.0, rw);
	/**
	 * LrgWeightSettings:push-braced:
	 *
	 * N with shoulder or back, braced.
	 *
	 * Since: 0.36
	 */
	properties[PROP_PUSH_BRACED] =
		g_param_spec_double ("push-braced", NULL, "N with shoulder or back, braced", 0.0, 1e6, 500.0, rw);
	/**
	 * LrgWeightSettings:keep-up:
	 *
	 * Share of its mass or size by which a weight has to change before its body does.
	 *
	 * Since: 0.36
	 */
	properties[PROP_KEEP_UP] =
		g_param_spec_double ("keep-up", NULL, "Share of its mass or size by which a weight has to change before its body does", 0.0, 1.0, 0.001, rw);
	/**
	 * LrgWeightSettings:bears:
	 *
	 * How many times its own mass a thing that stands bears, itself counted, before it is
	 * helped: beyond that the solver takes it for heavier, or a safe would sink through a
	 * cardboard box and a high stack would lean until it falls.
	 * 0: never.
	 *
	 * Since: 0.36
	 */
	properties[PROP_BEARS] =
		g_param_spec_double ("bears", NULL, "Times its own mass a thing bears without help of the solver; 0: no help", 0.0, 1e6, 2.0, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_weight_settings_init (LrgWeightSettings *self)
{
	self->rules.weight_scale = 1.0;
	self->rules.friction_scale = 1.0;
	self->rules.bounce_scale = 1.0;
	self->rules.rolling_scale = 1.0;
	self->rules.bounce_from = 0.5;
	self->rules.wet_from = 0.1;
	self->rules.moving_damping = 1.0;
	self->rules.moving_speed = 1.0;
	self->rules.rest_angle = 35.0;
	self->rules.push_scale = 1.0;
	self->rules.push_slippery = 100.0;
	self->rules.push_usual = 200.0;
	self->rules.push_rough = 300.0;
	self->rules.push_braced = 500.0;
	self->rules.keep_up = 0.001;
	self->rules.bears = 2.0;
	self->version = ++versions;
}

LrgWeightSettings *
lrg_weight_settings_new (void)
{
	return g_object_new (LRG_TYPE_WEIGHT_SETTINGS, NULL);
}

LrgWeightSettings *
lrg_weight_settings_get_project (void)
{
	static LrgWeightSettings *project = NULL;

	if (project == NULL)
		project = lrg_weight_settings_new ();
	return project;
}

LrgWeightSettings *
lrg_weight_settings_get (LrgWorld3D *world)
{
	LrgWeightSettings *level;

	g_return_val_if_fail (world == NULL || LRG_IS_WORLD3D (world), NULL);
	level = world != NULL ? g_object_get_data (G_OBJECT (world), LEVEL_KEY) : NULL;
	return level != NULL && lrg_component_get_enabled (LRG_COMPONENT (level)) ? level : lrg_weight_settings_get_project ();
}

/* ==========================================================================
 * The common switches of all parts of the material system
 * ========================================================================== */

/* which part of "materials:" a switch or a number of ours is; those of a factor are
 * multiplied by it, the others are taken when they are said */
static const struct
{
	guint        prop;
	const gchar *part;
	const gchar *setting;     /* NULL: the switch itself; "factor": times it */
	const gchar *unit;
	const gchar *meaning;
} common[] = {
	{ PROP_WEIGHT, "weight", NULL, NULL, NULL },
	{ PROP_WEIGHT_SCALE, "weight", "factor", NULL, NULL },
	{ PROP_KEEP_UP, "weight", "keep-up", "1", "share by which a weight has to change before its body does" },
	{ PROP_BEARS, "weight", "bears", "1", "times its own mass a thing bears without help of the solver; 0: no help" },
	{ PROP_TOUCHING, "friction", NULL, NULL, NULL },
	{ PROP_FRICTION_SCALE, "friction", "factor", NULL, NULL },
	{ PROP_BOUNCE_SCALE, "friction", "bounce", "1", "times the speed that comes back of a blow" },
	{ PROP_ROLLING_SCALE, "friction", "rolling", "1", "times the resistance of rolling" },
	{ PROP_BOUNCE_FROM, "friction", "bounce-from", "m/s", "below it nothing bounces" },
	{ PROP_WET_FROM, "friction", "wet-from", "kg/m2", "water with which a surface is quite wet" },
	{ PROP_MOVING, "fillings", NULL, NULL, "liquid and loose fillings move inside of things" },
	{ PROP_MOVING_DAMPING, "fillings", "damping", "1", "times as fast as a liquid in a smooth tank calms down" },
	{ PROP_MOVING_SPEED, "fillings", "speed", "1", "how fast liquids swing by nature, 0.1 to 1" },
	{ PROP_REST_ANGLE, "fillings", "rest-angle", "1", "degrees at which loose stuff slides whose material does not say" },
	{ PROP_PUSHING, "pushing", NULL, NULL, "whoever walks pushes things with a person's strength" },
	{ PROP_PUSH_SCALE, "pushing", "factor", NULL, NULL },
	{ PROP_PUSH_SLIPPERY, "pushing", "slippery", "N", "one person on a slippery floor" },
	{ PROP_PUSH_USUAL, "pushing", "usual", "N", "on a usual floor" },
	{ PROP_PUSH_ROUGH, "pushing", "rough", "N", "on a rough floor" },
	{ PROP_PUSH_BRACED, "pushing", "braced", "N", "with shoulder or back, braced" },
	{ PROP_IMPACTS, "impacts", NULL, NULL, "blows sound by what things are made of" },
	{ PROP_SINKING, "sinking", NULL, NULL, "what stands on something soft sinks into it, with friction on" }
};

void
_lrg_weight_settings_register_parts (void)
{
	static gint done = FALSE;     /* atomic; twice does no harm */
	guint        i;

	/* whoever is told of a part asks for all others, which leads here again */
	if (!g_atomic_int_compare_and_exchange (&done, FALSE, TRUE))
		return;
	/* the defaults are those of the properties */
	g_type_class_unref (g_type_class_ref (LRG_TYPE_WEIGHT_SETTINGS));
	for (i = 0; i < G_N_ELEMENTS (common); i++)
	{
		if (common[i].setting == NULL && common[i].meaning != NULL)
			lrg_substance_part_register (common[i].part, common[i].meaning);
		else if (common[i].setting != NULL && common[i].meaning != NULL)
			lrg_substance_part_register_setting (common[i].part, common[i].setting, common[i].unit,
			                                     G_PARAM_SPEC_DOUBLE (properties[common[i].prop])->default_value, common[i].meaning);
	}
}

LrgWeightSettings *
_lrg_weight_settings_new_for (LrgWorld3D  *world,
                              LrgEntity3D *entity)
{
	LrgWeightSettings *level = lrg_weight_settings_get (world);
	GObject           *thing = entity != NULL ? G_OBJECT (entity) : world != NULL ? G_OBJECT (world) : NULL;
	LrgWeightSettings *mine;
	WeightRules        rules = level->rules;
	guint              i;

	_lrg_weight_settings_register_parts ();
	for (i = 0; i < G_N_ELEMENTS (common); i++)
	{
		guint8 *place = (guint8 *) &rules + places[common[i].prop];

		if (common[i].setting == NULL)
		{
			const LrgSubstanceSwitch state = lrg_substance_part_get_state (thing, common[i].part);

			if (state != LRG_SUBSTANCE_SWITCH_UNSAID)
				*(gboolean *) (gpointer) place = state == LRG_SUBSTANCE_SWITCH_ON;
		}
		else
		{
			const GParamSpecDouble *range = G_PARAM_SPEC_DOUBLE (properties[common[i].prop]);
			gdouble                *number = (gdouble *) (gpointer) place;
			gdouble                 value;

			if (g_str_equal (common[i].setting, "factor"))
				value = *number * lrg_substance_part_get_factor (thing, common[i].part);
			else
			{
				value = lrg_substance_part_get_setting (thing, common[i].part, common[i].setting);
				if (value == range->default_value)
					value = *number;
			}
			if (isfinite (value))
				*number = CLAMP (value, range->minimum, range->maximum);
		}
	}
	if (memcmp (&rules, &level->rules, sizeof rules) == 0)
		return g_object_ref (level);
	mine = lrg_weight_settings_new ();
	mine->rules = rules;
	return mine;
}

guint64
_lrg_weight_settings_get_said (LrgWorld3D *world)
{
	return (guint64) lrg_weight_settings_get (world)->version << 32 | lrg_substance_parts_get_generation ();
}

const WeightRules *
_lrg_weight_settings_get_rules (LrgWeightSettings *self)
{
	static LrgWeightSettings *nature = NULL;

	if (self != NULL)
		return &self->rules;
	if (nature == NULL)
		nature = lrg_weight_settings_new ();
	return &nature->rules;
}

guint
_lrg_weight_settings_get_version (LrgWeightSettings *self)
{
	return self->version;
}

void
lrg_weight_settings_reset (LrgWeightSettings *self)
{
	g_autoptr(LrgWeightSettings) fresh = NULL;

	g_return_if_fail (LRG_IS_WEIGHT_SETTINGS (self));
	fresh = lrg_weight_settings_new ();
	self->rules = fresh->rules;
	self->version = ++versions;
}

gboolean
lrg_weight_settings_load (LrgWeightSettings  *self,
                          const gchar        *text,
                          gssize              length,
                          GError            **error)
{
	g_autoptr(YamlParser)        parser = yaml_parser_new ();
	g_autoptr(GError)            local = NULL;
	g_autoptr(LrgWeightSettings) fresh = NULL;
	YamlNode                    *root;
	YamlNode                    *block = NULL;
	YamlMapping                 *map;
	guint                        i;

	g_return_val_if_fail (LRG_IS_WEIGHT_SETTINGS (self) && text != NULL, FALSE);
	if (!yaml_parser_load_from_data (parser, text, length, &local))
	{
		g_set_error (error, LRG_WEIGHT_SETTINGS_ERROR, LRG_WEIGHT_SETTINGS_ERROR_PARSE, "%s", local->message);
		return FALSE;
	}
	fresh = lrg_weight_settings_new ();
	root = yaml_parser_get_root (parser);
	if (root != NULL && yaml_node_get_node_type (root) == YAML_NODE_MAPPING)
	{
		block = yaml_mapping_get_member (yaml_node_get_mapping (root), "weight");
		/* beside name and version, or under "project:" as those are */
		if (block == NULL)
		{
			YamlNode *project = yaml_mapping_get_member (yaml_node_get_mapping (root), "project");

			if (project != NULL && yaml_node_get_node_type (project) == YAML_NODE_MAPPING)
				block = yaml_mapping_get_member (yaml_node_get_mapping (project), "weight");
		}
	}
	/* a project that says nothing has it off */
	map = block != NULL && yaml_node_get_node_type (block) == YAML_NODE_MAPPING ? yaml_node_get_mapping (block) : NULL;
	if (block != NULL && map == NULL)
	{
		g_set_error_literal (error, LRG_WEIGHT_SETTINGS_ERROR, LRG_WEIGHT_SETTINGS_ERROR_PARSE, "weight: there have to be names and values below it");
		return FALSE;
	}
	for (i = 0; map != NULL && i < yaml_mapping_get_size (map); i++)
	{
		const gchar *key = yaml_mapping_get_key (map, i);
		YamlNode    *node = yaml_mapping_get_value (map, i);
		const gchar *value = node != NULL && yaml_node_get_node_type (node) == YAML_NODE_SCALAR ? yaml_node_get_string (node) : NULL;
		GParamSpec  *pspec = key != NULL ? g_object_class_find_property (G_OBJECT_GET_CLASS (fresh), key) : NULL;
		gboolean     good = FALSE;

		if (pspec == NULL || pspec->owner_type != LRG_TYPE_WEIGHT_SETTINGS)
		{
			g_set_error (error, LRG_WEIGHT_SETTINGS_ERROR, LRG_WEIGHT_SETTINGS_ERROR_UNKNOWN, "weight: there is no setting \"%s\"", key != NULL ? key : "");
			return FALSE;
		}
		if (value != NULL && G_IS_PARAM_SPEC_BOOLEAN (pspec))
		{
			const gboolean on = g_ascii_strcasecmp (value, "on") == 0 || g_ascii_strcasecmp (value, "true") == 0 || g_ascii_strcasecmp (value, "yes") == 0;

			good = on || g_ascii_strcasecmp (value, "off") == 0 || g_ascii_strcasecmp (value, "false") == 0 || g_ascii_strcasecmp (value, "no") == 0;
			if (good)
				g_object_set (fresh, key, on, NULL);
		}
		else if (value != NULL)
		{
			GParamSpecDouble *range = G_PARAM_SPEC_DOUBLE (pspec);
			gchar            *end;
			const gdouble     number = g_ascii_strtod (value, &end);

			good = end != value && *end == '\0' && number >= range->minimum && number <= range->maximum;
			if (good)
				g_object_set (fresh, key, number, NULL);
		}
		if (!good)
		{
			g_set_error (error, LRG_WEIGHT_SETTINGS_ERROR, LRG_WEIGHT_SETTINGS_ERROR_RANGE, "weight: %s cannot be \"%s\"", key, value != NULL ? value : "");
			return FALSE;
		}
	}
	self->rules = fresh->rules;
	self->version = ++versions;
	return TRUE;
}

gboolean
lrg_weight_settings_load_project (const gchar  *path,
                                  GError      **error)
{
	g_autofree gchar *text = NULL;
	gsize             length = 0;

	g_return_val_if_fail (path != NULL, FALSE);
	if (!g_file_get_contents (path, &text, &length, error))
		return FALSE;
	return lrg_weight_settings_load (lrg_weight_settings_get_project (), text, (gssize) length, error);
}

gchar *
lrg_weight_settings_to_text (LrgWeightSettings *self)
{
	g_autoptr(LrgWeightSettings) nature = NULL;
	GString                     *text = g_string_new ("weight:\n");
	guint                        i;

	g_return_val_if_fail (LRG_IS_WEIGHT_SETTINGS (self), g_string_free (text, FALSE));
	nature = lrg_weight_settings_new ();
	for (i = 1; i < N_PROPS; i++)
	{
		const guint8 *mine = (const guint8 *) &self->rules + places[i];
		const guint8 *usual = (const guint8 *) &nature->rules + places[i];
		gchar         number[G_ASCII_DTOSTR_BUF_SIZE];

		if (G_IS_PARAM_SPEC_BOOLEAN (properties[i]))
			g_string_append_printf (text, "  %s: %s\n", properties[i]->name, *(const gboolean *) (gconstpointer) mine ? "on" : "off");
		else if (*(const gdouble *) (gconstpointer) mine != *(const gdouble *) (gconstpointer) usual)
			g_string_append_printf (text, "  %s: %s\n", properties[i]->name, g_ascii_dtostr (number, sizeof number, *(const gdouble *) (gconstpointer) mine));
	}
	return g_string_free (text, FALSE);
}

gdouble
lrg_weight_settings_get_push_force (LrgWeightSettings *self,
                                    gdouble            traction,
                                    gboolean           braced,
                                    gdouble            body_mass)
{
	const WeightRules *r = _lrg_weight_settings_get_rules (self);
	gdouble            force;

	g_return_val_if_fail (self == NULL || LRG_IS_WEIGHT_SETTINGS (self), 0.0);
	if (!(traction > 0.0) || !(body_mass > 0.0))
		return 0.0;
	if (braced)
		force = r->push_braced;
	else if (traction < 0.3)
		force = r->push_slippery;
	else if (traction < 0.6)
		force = r->push_slippery + (traction - 0.3) / 0.3 * (r->push_usual - r->push_slippery);
	else
		force = r->push_usual + (MIN (traction, 0.9) - 0.6) / 0.3 * (r->push_rough - r->push_usual);
	/* strong ones are heavy, too: their shoes hold as much more */
	return r->push_scale * MIN (force, traction * body_mass * 9.80665);
}

gboolean
_lrg_weight_settings_enter_project (const gchar  *path,
                                    GError      **error)
{
	static gchar     *entered = NULL;
	g_autofree gchar *text = NULL;
	gsize             length = 0;
	const gboolean    first = entered == NULL;

	if (g_strcmp0 (path, entered) == 0)
		return TRUE;
	if (!g_file_get_contents (path, &text, &length, error))
		return FALSE;
	g_free (entered);
	entered = g_strdup (path);
	/* most have none: then there is nothing to read */
	if (first && strstr (text, "weight:") == NULL)
		return TRUE;
	return lrg_weight_settings_load (lrg_weight_settings_get_project (), text, (gssize) length, error);
}
