/* lrg-substance-parts.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSubstanceParts: switches, factors and settings of the parts of the material
 * system, and who is asked for them in which order.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-coat-private.h"
#include "../automotive/lrg-vehicle-systems-private.h"
#include "../firearm/lrg-firearm-systems-private.h"
#include "../flame/lrg-flame-level-private.h"
#include "../foot/lrg-foot-systems-private.h"
#include "../groom/lrg-groom-motion-private.h"
#include "lrg-ballistics-private.h"
#include "lrg-substance-parts.h"
#include "lrg-make-level-private.h"
#include "lrg-strike-private.h"
#include "lrg-substance-private.h"
#include "lrg-weight-settings-private.h"
#include "../lrg-log.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"

typedef struct
{
	GQuark   name;
	gchar   *text;        /* as it was written */
	gboolean told;        /* that it makes no sense */
} Setting;

typedef struct
{
	GQuark              part;
	LrgSubstanceSwitch  state;
	gdouble             factor;       /* NaN: unsaid */
	GArray             *settings;     /* Setting */
} Entry;

struct _LrgSubstanceParts
{
	GObject    parent_instance;
	GPtrArray *entries;       /* Entry */
};

G_DEFINE_FINAL_TYPE (LrgSubstanceParts, lrg_substance_parts, G_TYPE_OBJECT)

/* A constant of a law. */
typedef struct
{
	GQuark   name;
	gchar   *unit;
	gchar   *meaning;
	gdouble  real;
} KnownSetting;

typedef struct
{
	GQuark     name;
	gchar     *meaning;       /* NULL: only its settings are known */
	gchar     *cost;          /* nullable */
	GPtrArray *settings;      /* KnownSetting */
} KnownPart;

static GRecMutex          lock;            /* of what is known and of what is said: workers ask, too */
static GPtrArray         *known;
static guint              generation;      /* atomic */
static LrgSubstanceParts *of_game;         /* atomic; stays once it is there */
static LrgSubstanceParts *of_project;

GType
lrg_substance_switch_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SUBSTANCE_SWITCH_UNSAID, "LRG_SUBSTANCE_SWITCH_UNSAID", "unsaid" },
			{ LRG_SUBSTANCE_SWITCH_OFF, "LRG_SUBSTANCE_SWITCH_OFF", "off" },
			{ LRG_SUBSTANCE_SWITCH_ON, "LRG_SUBSTANCE_SWITCH_ON", "on" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSubstanceSwitch", values));
	}
	return type;
}

static void
changed (void)
{
	g_atomic_int_inc (&generation);
}

guint
lrg_substance_parts_get_generation (void)
{
	return g_atomic_int_get (&generation);
}

/* Takes the lock.  What ensure_known() asks the type system for is made before that: a
 * class that is made on another thread may ask for a part and wait here for the lock. */
static void
enter (void)
{
	static gsize once = 0;

	if (g_once_init_enter (&once))
	{
		g_type_class_unref (g_type_class_ref (LRG_TYPE_WEIGHT_SETTINGS));
		g_once_init_leave (&once, 1);
	}
	g_rec_mutex_lock (&lock);
}

/* ==========================================================================
 * The parts there are
 * ========================================================================== */

static const struct
{
	const gchar *name;
	const gchar *meaning;
	const gchar *aliases;
} engine_parts[] = {
	{ "weight", "things weigh what they are made of", "mass" },
	{ "friction", "two that touch rub and bounce by both their materials", "pairs touch" },
	{ "breaking", "what a load does: bend, dent, crack, tear, shatter", "failure fail outcomes" },
	{ "drops", "beads and films of liquid on surfaces", "beads wetting" },
	{ "soaking", "things take up water, drip and dry", "wetness soak drying" },
	{ "decay", "rust and rot", "ageing aging rust rot corrosion" },
	{ "heat", "warmth goes through things; they soften, melt, char", "melting temperature" },
	{ "joints", "glue, nails, screws and seams hold as much as they can", "fastening fastenings glue" },
	{ "change", "one material becomes another: clay brick, dough bread", "changing" },
	{ "loose", "sand, soil and snow slide, bear and keep footprints", "heap heaps sand" },
	{ "sound", "walls swallow, throw back and let through sound by what they are made of", "acoustics muffling hearing" },
	{ "wounds", "a bullet goes through clothes and body layer by layer", "wound wounded" },
	{ "bleeding", "wounds bleed: clothes soak, floors get pools", "blood bleed gore" },
	{ "bending", "what is bent goes by real laws: rubber stretches in a curve, wood crumples, tempered glass has a pressed skin", "sections laws" },
	{ "ballistics", "what flies keeps its balance or turns over, and glances off what it meets at a slant", "ricochet ricochets glancing yaw keyholing bullets" },
	{ "striking", "two that strike each other share one blow; nails and stakes can be driven", "strike strikes blows hammering nailing" },
	{ "coats", "hair, fur, wool and feathers keep water out or let it in, clump, get heavy, drip and dry", "coat fur feathers wool plumage" },
	{ "strands", "hair, manes and tails near by swing, rub and lie on what is near: a few strands are worked out, the others follow", "hair mane tail guides" },
	{ "soft", "what gives springs back or stays bent: rods, springs, cushions, balls", "springs spring rods cushions elastic softbody" },
	{ "dynamics", "what tumbles keeps its spin, and two that rub push each other at one place", "gyroscopic tumbling" },
	{ "living", "people brace, stumble, catch themselves and get up", "balance ragdolls stumbling" },
	{ "flesh", "the soft parts of people come after their bones, are pressed flat and soften falls", "fat muscles belly cheeks wobble" }
};

/* What each costs a game, for whoever switches it on: from the tables "Speed" and "Cost"
 * under docs/modules/substance/. */
static const struct
{
	const gchar *name;
	const gchar *cost;
} engine_costs[] = {
	{ "weight", "1 to 3 us once for a thing, then 0.02 us a step; 0.3 us a step while it gets wetter or lighter" },
	{ "friction", "up to 1 us a step for each body that lies on something" },
	{ "fillings", "1.4 us a step for a tank that swings, 3.4 for a round one" },
	{ "pushing", "a look at each thing that somebody walks against" },
	{ "sinking", "a little more for each contact with something soft" },
	{ "impacts", "a sound for each blow that is loud enough, where air-contacts3d lets blows sound" },
	{ "breaking", "3 to 10 us for a blow that leaves nothing; a new scar takes 3 to 8 ms, on another thread" },
	{ "drops", "for a wet arm or bottle near by 2 to 3 ms on the processor and 1 to 6 ms on the card; a dry thing nothing" },
	{ "soaking", "20 to 100 us a step for a thing that is wet and near, next to nothing for others; up to 1.3 kB for each" },
	{ "decay", "nothing until somebody looks; then some 0.3 ms for a year of a finely kept thing" },
	{ "heat", "as much as soaking, for things that are not as warm as the air" },
	{ "joints", "1.3 us a step for a joint of four nails; a strap that swings 0.35 ms, at rest 1 us" },
	{ "change", "0.2 ms for each tenth of a second of its time while a loaf bakes, else nothing" },
	{ "loose", "0.2 ms a step for a heap of 100 x 100 columns while it slides, at rest nothing" },
	{ "sound", "7 to 14 us once for each wall, when the air of a level is made and when what it is made of changes; then nothing" },
	{ "wounds", "0.2 to 0.6 ms for a bullet through somebody; without one nothing" },
	{ "bleeding", "for a person who bleeds near by 25 us a step of the level, their cloth on a thread, and some 0.2 ms of the processor to draw what is stained and the floor" },
	{ "bending", "nothing in a level that runs; a plate or a beam that is worked out takes up to twice as long" },
	{ "ballistics", "2 us for 100 m of a bullet its spin holds, some 350 for one that turns over; 1 to 50 us for each thing it glances off; nothing while nobody shoots" },
	{ "striking", "5 to 13 us for a blow between two things, 40 for one on a nail, a millisecond more when somebody hears it; a look at what is near each nail" },
	{ "coats", "20 us a step for a wet coat of 256 spots, 80 for 1024; a dry one next to nothing; what looks different is drawn anew, 0.1 to 1 ms for a patch" },
	{ "strands", "120 guides 0.2 ms a step on the thread of the level and 5 to 9 ms on another; five heads close together 0.9 ms and 45 to 50 ms on five others, for which it waits when they are late; less beyond 3 m; 0.3 to 0.7 s once; what follows them is moved on the card" },
	{ "soft", "some 90 us a step for a strand of 16 pieces that moves, 2 ms for a cushion of 100 cubes that a crate lands on, 5 for a pillow, 8 to 13 for a mattress or an air bed that somebody falls on, shared by up to eight threads; 0.2 to 0.4 us for a spring; what is at rest next to nothing" },
	{ "dynamics", "0.15 us a step for each body that turns, but for balls" },
	{ "living", "a look at what is near them; some 80 us a step for each who is pushed, stumbles or gets up, solver and all; 3 standing at rest" },
	{ "flesh", "some 120 us a step for somebody who moves and is seen, 210 for one who lies on a floor in physics, and near by 0.6 ms a picture to move and shade their skin; 12 ms once; who stands unseen nothing; a blanket or strands of hair on somebody 2 to 15 ms a step, by how fine they are" }
};

static KnownPart *
know (GQuark name)
{
	KnownPart *part;
	guint      i;

	for (i = 0; i < known->len; i++)
	{
		part = g_ptr_array_index (known, i);
		if (part->name == name)
			return part;
	}
	part = g_new0 (KnownPart, 1);
	part->name = name;
	part->settings = g_ptr_array_new ();
	g_ptr_array_add (known, part);
	return part;
}

/* With the lock held. */
static void
ensure_known (void)
{
	guint i;

	if (known != NULL)
		return;
	known = g_ptr_array_new ();
	for (i = 0; i < G_N_ELEMENTS (engine_parts); i++)
		know (g_quark_from_static_string (engine_parts[i].name))->meaning = g_strdup (engine_parts[i].meaning);
	_lrg_make_know_parts ();
	_lrg_ballistics_know ();
	_lrg_strike_know ();
	_lrg_coat_know ();
	_lrg_groom_motion_know ();
	_lrg_vehicle_systems_know ();
	_lrg_foot_systems_know ();
	_lrg_firearm_systems_know ();
	_lrg_flame_systems_know ();
	/* a file may name them before anything has a weight */
	_lrg_weight_settings_register_parts ();
	for (i = 0; i < G_N_ELEMENTS (engine_costs); i++)
		g_set_str (&know (g_quark_from_static_string (engine_costs[i].name))->cost, engine_costs[i].cost);
}

static const KnownPart *
find_known (GQuark name)
{
	guint i;

	ensure_known ();
	for (i = 0; i < known->len; i++)
		if (((KnownPart *) g_ptr_array_index (known, i))->name == name)
			return g_ptr_array_index (known, i);
	return NULL;
}

static const KnownSetting *
find_known_setting (GQuark part,
                    GQuark setting)
{
	const KnownPart *p = find_known (part);
	guint            i;

	for (i = 0; p != NULL && i < p->settings->len; i++)
		if (((KnownSetting *) g_ptr_array_index (p->settings, i))->name == setting)
			return g_ptr_array_index (p->settings, i);
	return NULL;
}

void
lrg_substance_part_register (const gchar *part,
                             const gchar *meaning)
{
	g_return_if_fail (_lrg_substance_name_is_good (part) && strcmp (part, LRG_SUBSTANCE_PARTS_ALL) != 0);
	g_return_if_fail (meaning != NULL);
	enter ();
	ensure_known ();
	g_set_str (&know (g_quark_from_string (part))->meaning, meaning);
	g_rec_mutex_unlock (&lock);
}

void
lrg_substance_part_register_setting (const gchar *part,
                                     const gchar *setting,
                                     const gchar *unit,
                                     gdouble      real,
                                     const gchar *meaning)
{
	KnownPart     *p;
	KnownSetting  *s = NULL;
	SubstanceUnit  parsed;
	GQuark         name;
	guint          i;

	g_return_if_fail (_lrg_substance_name_is_good (part) && strcmp (part, LRG_SUBSTANCE_PARTS_ALL) != 0);
	g_return_if_fail (_lrg_substance_name_is_good (setting) && strcmp (setting, "on") != 0 && strcmp (setting, "factor") != 0);
	g_return_if_fail (unit == NULL || *unit == '\0' || _lrg_substance_unit_parse (unit, &parsed, NULL));
	g_return_if_fail (meaning != NULL);
	name = g_quark_from_string (setting);
	enter ();
	ensure_known ();
	p = know (g_quark_from_string (part));
	for (i = 0; i < p->settings->len && s == NULL; i++)
		if (((KnownSetting *) g_ptr_array_index (p->settings, i))->name == name)
			s = g_ptr_array_index (p->settings, i);
	if (s == NULL)
	{
		s = g_new0 (KnownSetting, 1);
		s->name = name;
		g_ptr_array_add (p->settings, s);
	}
	g_set_str (&s->unit, unit != NULL && *unit != '\0' ? unit : "1");
	g_set_str (&s->meaning, meaning);
	s->real = real;
	g_rec_mutex_unlock (&lock);
	changed ();
}

gchar **
lrg_substance_part_list (void)
{
	g_autoptr(GStrvBuilder) names = g_strv_builder_new ();
	guint                   i;

	enter ();
	ensure_known ();
	for (i = 0; i < known->len; i++)
		g_strv_builder_add (names, g_quark_to_string (((KnownPart *) g_ptr_array_index (known, i))->name));
	g_rec_mutex_unlock (&lock);
	return g_strv_builder_end (names);
}

gchar **
lrg_substance_part_list_settings (const gchar *part)
{
	g_autoptr(GStrvBuilder)  names = g_strv_builder_new ();
	const KnownPart         *p;
	guint                    i;

	g_return_val_if_fail (part != NULL, NULL);
	enter ();
	/* before a name is looked up: it may not be a word yet */
	ensure_known ();
	p = find_known (g_quark_try_string (part));
	for (i = 0; p != NULL && i < p->settings->len; i++)
		g_strv_builder_add (names, g_quark_to_string (((KnownSetting *) g_ptr_array_index (p->settings, i))->name));
	g_rec_mutex_unlock (&lock);
	return g_strv_builder_end (names);
}

gchar *
lrg_substance_part_describe (const gchar *part,
                             const gchar *setting)
{
	gchar *text = NULL;

	g_return_val_if_fail (part != NULL, NULL);
	enter ();
	/* before a name is looked up: it may not be a word yet */
	ensure_known ();
	if (setting == NULL)
	{
		const KnownPart *p = find_known (g_quark_try_string (part));

		text = p != NULL ? g_strdup (p->meaning) : NULL;
	}
	else
	{
		const KnownSetting *s = find_known_setting (g_quark_try_string (part), g_quark_try_string (setting));

		if (s != NULL)
		{
			g_autofree gchar *number = lrg_substance_format_number (s->real, s->unit);

			text = g_strdup_printf ("%s (%s)", s->meaning, number);
		}
	}
	g_rec_mutex_unlock (&lock);
	return text;
}

void
lrg_substance_part_set_cost (const gchar *part,
                             const gchar *cost)
{
	g_return_if_fail (_lrg_substance_name_is_good (part) && strcmp (part, LRG_SUBSTANCE_PARTS_ALL) != 0);
	enter ();
	ensure_known ();
	g_set_str (&know (g_quark_from_string (part))->cost, cost);
	g_rec_mutex_unlock (&lock);
}

gchar *
lrg_substance_part_describe_cost (const gchar *part)
{
	const KnownPart *p;
	gchar           *text;

	g_return_val_if_fail (part != NULL, NULL);
	enter ();
	/* before a name is looked up: it may not be a word yet */
	ensure_known ();
	p = find_known (g_quark_try_string (part));
	text = p != NULL ? g_strdup (p->cost) : NULL;
	g_rec_mutex_unlock (&lock);
	return text;
}

/* A name in a file that nobody registered: kept, for a game may do so later. */
static void
hint (const gchar *part)
{
	const gchar *meant = NULL;
	guint        nearest = 3;
	guint        i;

	if (strcmp (part, LRG_SUBSTANCE_PARTS_ALL) == 0)
		return;
	enter ();
	if (find_known (g_quark_from_string (part)) == NULL)
	{
		g_auto(GStrv)     names = lrg_substance_part_list ();
		g_autofree gchar *all = g_strjoinv (", ", names);

		for (i = 0; i < G_N_ELEMENTS (engine_parts); i++)
		{
			g_auto(GStrv) words = g_strsplit (engine_parts[i].aliases, " ", -1);

			if (g_strv_contains ((const gchar * const *) words, part))
				meant = engine_parts[i].name;
		}
		for (i = 0; meant == NULL && names[i] != NULL; i++)
			if (_lrg_substance_distance (part, names[i]) < nearest)
			{
				meant = names[i];
				break;
			}
		lrg_message (LRG_LOG_DOMAIN_CORE, "materials: nobody knows the part \"%s\"%s%s%s; there are %s", part, meant != NULL ? ", did you mean \"" : "",
		             meant != NULL ? meant : "", meant != NULL ? "\"?" : "", all);
	}
	g_rec_mutex_unlock (&lock);
}

/* ==========================================================================
 * What one of them says
 * ========================================================================== */

static void
clear_setting (gpointer data)
{
	g_free (((Setting *) data)->text);
}

static void
free_entry (gpointer data)
{
	Entry *self = data;

	g_array_unref (self->settings);
	g_free (self);
}

static GPtrArray *
new_entries (void)
{
	return g_ptr_array_new_with_free_func (free_entry);
}

static Entry *
find_entry (GPtrArray *entries,
            GQuark     part)
{
	guint i;

	for (i = 0; i < entries->len; i++)
		if (((Entry *) g_ptr_array_index (entries, i))->part == part)
			return g_ptr_array_index (entries, i);
	return NULL;
}

static Entry *
ensure_entry (GPtrArray   *entries,
              const gchar *part)
{
	const GQuark name = g_quark_from_string (part);
	Entry       *entry = find_entry (entries, name);

	if (entry != NULL)
		return entry;
	entry = g_new0 (Entry, 1);
	entry->part = name;
	entry->factor = NAN;
	entry->settings = g_array_new (FALSE, TRUE, sizeof (Setting));
	g_array_set_clear_func (entry->settings, clear_setting);
	g_ptr_array_add (entries, entry);
	return entry;
}

static Setting *
find_setting (Entry  *entry,
              GQuark  name)
{
	guint i;

	for (i = 0; i < entry->settings->len; i++)
		if (g_array_index (entry->settings, Setting, i).name == name)
			return &g_array_index (entry->settings, Setting, i);
	return NULL;
}

static void
put_setting (Entry       *entry,
             const gchar *setting,
             const gchar *text)
{
	const GQuark  name = g_quark_from_string (setting);
	Setting      *there = find_setting (entry, name);
	Setting       fresh = { name, NULL, FALSE };

	if (there == NULL)
	{
		g_array_append_val (entry->settings, fresh);
		there = &g_array_index (entry->settings, Setting, entry->settings->len - 1);
	}
	g_set_str (&there->text, text);
	there->told = FALSE;
}

/* The number of @text in the unit @setting has; one nobody registered has none. */
static gboolean
read_setting (GQuark        part,
              GQuark        setting,
              const gchar  *text,
              gdouble      *out,
              GError      **error)
{
	const KnownSetting *s;
	g_autofree gchar   *unit = NULL;
	SubstanceUnit       any;
	gchar              *end = NULL;

	enter ();
	s = find_known_setting (part, setting);
	unit = s != NULL ? g_strdup (s->unit) : NULL;
	g_rec_mutex_unlock (&lock);
	if (unit != NULL)
		return lrg_substance_parse_number (text, unit, out, error);
	/* when it is registered the unit is looked at; now it has to be a number, and one of
	 * some unit if there is more */
	*out = g_ascii_strtod (text, &end);
	end += strspn (end, " \t");
	if (!g_ascii_isdigit (text[strspn (text, "+-. ")]) || !isfinite (*out) || (*end != '\0' && !_lrg_substance_unit_parse (end, &any, NULL)))
	{
		*out = NAN;
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "\"%.40s\" is no number", text);
		return FALSE;
	}
	return TRUE;
}

static void
lrg_substance_parts_finalize (GObject *object)
{
	g_ptr_array_unref (LRG_SUBSTANCE_PARTS (object)->entries);
	G_OBJECT_CLASS (lrg_substance_parts_parent_class)->finalize (object);
}

enum
{
	PARTS_PROP_0,
	PARTS_PROP_TEXT,
	PARTS_N_PROPS
};

static GParamSpec *parts_properties[PARTS_N_PROPS];

static void
lrg_substance_parts_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	if (prop_id == PARTS_PROP_TEXT)
		g_value_take_string (value, lrg_substance_parts_get_text (LRG_SUBSTANCE_PARTS (object)));
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_substance_parts_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	g_autoptr(GError) error = NULL;

	if (prop_id != PARTS_PROP_TEXT)
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	else if (!lrg_substance_parts_set_text (LRG_SUBSTANCE_PARTS (object), g_value_get_string (value), &error))
		lrg_warning (LRG_LOG_DOMAIN_CORE, "%s", error->message);
}

static void
lrg_substance_parts_class_init (LrgSubstancePartsClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_substance_parts_finalize;
	object_class->get_property = lrg_substance_parts_get_property;
	object_class->set_property = lrg_substance_parts_set_property;

	/**
	 * LrgSubstanceParts:text:
	 *
	 * All that is said, as in lrg_substance_parts_set_text().  Not notified when the
	 * other functions change something.
	 *
	 * Since: 0.38
	 */
	parts_properties[PARTS_PROP_TEXT] = g_param_spec_string ("text", NULL, "Parts of the material system: weight, decay: 10, heat: off", "",
	                                                         G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, PARTS_N_PROPS, parts_properties);
}

static void
lrg_substance_parts_init (LrgSubstanceParts *self)
{
	self->entries = new_entries ();
}

LrgSubstanceParts *
lrg_substance_parts_new (void)
{
	return g_object_new (LRG_TYPE_SUBSTANCE_PARTS, NULL);
}

void
lrg_substance_parts_set (LrgSubstanceParts  *self,
                         const gchar        *part,
                         LrgSubstanceSwitch  state)
{
	g_return_if_fail (LRG_IS_SUBSTANCE_PARTS (self));
	g_return_if_fail (_lrg_substance_name_is_good (part));
	g_rec_mutex_lock (&lock);
	ensure_entry (self->entries, part)->state = state;
	g_rec_mutex_unlock (&lock);
	changed ();
}

LrgSubstanceSwitch
lrg_substance_parts_get (LrgSubstanceParts *self,
                         const gchar       *part)
{
	const Entry *entry;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_PARTS (self) && part != NULL, LRG_SUBSTANCE_SWITCH_UNSAID);
	entry = find_entry (self->entries, g_quark_try_string (part));
	return entry != NULL ? entry->state : LRG_SUBSTANCE_SWITCH_UNSAID;
}

void
lrg_substance_parts_set_factor (LrgSubstanceParts *self,
                                const gchar       *part,
                                gdouble            factor)
{
	g_return_if_fail (LRG_IS_SUBSTANCE_PARTS (self));
	g_return_if_fail (_lrg_substance_name_is_good (part));
	g_return_if_fail (isnan (factor) || (factor >= 0.0 && isfinite (factor)));
	g_rec_mutex_lock (&lock);
	ensure_entry (self->entries, part)->factor = factor;
	g_rec_mutex_unlock (&lock);
	changed ();
}

gboolean
lrg_substance_parts_set_setting (LrgSubstanceParts  *self,
                                 const gchar        *part,
                                 const gchar        *setting,
                                 const gchar        *value,
                                 GError            **error)
{
	Entry  *entry;
	gdouble v;
	guint   i;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_PARTS (self), FALSE);
	g_return_val_if_fail (_lrg_substance_name_is_good (part) && _lrg_substance_name_is_good (setting), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	if (value != NULL && !read_setting (g_quark_from_string (part), g_quark_from_string (setting), value, &v, error))
	{
		g_prefix_error (error, "materials: %s: %s: ", part, setting);
		return FALSE;
	}
	g_rec_mutex_lock (&lock);
	entry = ensure_entry (self->entries, part);
	if (value != NULL)
		put_setting (entry, setting, value);
	else
		for (i = entry->settings->len; i > 0; i--)
			if (g_array_index (entry->settings, Setting, i - 1).name == g_quark_from_string (setting))
				g_array_remove_index (entry->settings, i - 1);
	g_rec_mutex_unlock (&lock);
	changed ();
	return TRUE;
}

/* ---- text and files ---- */

/* on, off and what else people write for it; FALSE when it is none of them */
static gboolean
read_state (const gchar        *text,
            LrgSubstanceSwitch *out)
{
	static const gchar *const on[] = { "on", "true", "yes", NULL };
	static const gchar *const off[] = { "off", "false", "no", NULL };
	g_autofree gchar         *plain = g_ascii_strdown (text, -1);

	if (g_strv_contains (on, plain))
		*out = LRG_SUBSTANCE_SWITCH_ON;
	else if (g_strv_contains (off, plain))
		*out = LRG_SUBSTANCE_SWITCH_OFF;
	else if (strcmp (plain, "unsaid") == 0)
		*out = LRG_SUBSTANCE_SWITCH_UNSAID;
	else
		return FALSE;
	return TRUE;
}

static gboolean
refuse (GError      **error,
        const gchar  *part,
        const gchar  *what,
        const gchar  *text)
{
	g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE,
	             "materials: %s: %s \"%.40s\"; write %s: on, off, a factor like 2, or { factor: 2, ... }", part, what, text, part);
	return FALSE;
}

static gboolean
read_factor (const gchar *text,
             gdouble     *out)
{
	return lrg_substance_parse_number (text, "1", out, NULL) && *out >= 0.0;
}

static gboolean
read_part (Entry        *entry,
           const gchar  *part,
           YamlNode     *node,
           GError      **error)
{
	YamlMapping *map;
	guint        i;

	entry->state = LRG_SUBSTANCE_SWITCH_ON;
	if (node == NULL || yaml_node_is_null (node))
		return TRUE;
	if (yaml_node_get_node_type (node) == YAML_NODE_SCALAR)
	{
		const gchar *text = yaml_node_get_scalar (node);

		if (text == NULL || *text == '\0' || read_state (text, &entry->state) || read_factor (text, &entry->factor))
			return TRUE;
		return refuse (error, part, "this is not understood:", text);
	}
	if (yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
		return refuse (error, part, "this is not understood:", "[...]");
	map = yaml_node_get_mapping (node);
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		YamlNode         *value = yaml_mapping_get_value (map, i);
		const gchar      *text = value != NULL && yaml_node_get_node_type (value) == YAML_NODE_SCALAR ? yaml_node_get_scalar (value) : NULL;
		g_autofree gchar *place = g_strdup_printf ("%s: %s", part, key != NULL ? key : "");
		gdouble           v;

		if (text == NULL || *text == '\0')
			return refuse (error, part, "there is no value at", key != NULL ? key : "");
		if (strcmp (key, "on") == 0)
		{
			if (!read_state (text, &entry->state))
				return refuse (error, part, "on: is on or off, not", text);
		}
		else if (strcmp (key, "factor") == 0)
		{
			if (!read_factor (text, &entry->factor))
				return refuse (error, part, "factor: is a number, 0 or more, not", text);
		}
		else if (!_lrg_substance_name_is_good (key))
			return refuse (error, part, "this is no name of a setting:", key);
		else
		{
			if (!read_setting (entry->part, g_quark_from_string (key), text, &v, error))
			{
				g_prefix_error (error, "materials: %s: ", place);
				return FALSE;
			}
			put_setting (entry, key, text);
		}
	}
	return TRUE;
}

gboolean
lrg_substance_parts_load_yaml (LrgSubstanceParts  *self,
                               YamlNode           *node,
                               GError            **error)
{
	g_autoptr(GPtrArray) entries = NULL;
	YamlMapping         *map;
	guint                i;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_PARTS (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	entries = new_entries ();
	if (node != NULL && !yaml_node_is_null (node))
	{
		if (yaml_node_get_node_type (node) == YAML_NODE_SCALAR)
		{
			if (!read_part (ensure_entry (entries, LRG_SUBSTANCE_PARTS_ALL), LRG_SUBSTANCE_PARTS_ALL, node, error))
				return FALSE;
		}
		else if (yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
		{
			g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE,
			                     "materials: this is a list; write { weight: on, decay: 10 }");
			return FALSE;
		}
		else
		{
			map = yaml_node_get_mapping (node);
			for (i = 0; i < yaml_mapping_get_size (map); i++)
			{
				const gchar *part = yaml_mapping_get_key (map, i);

				if (!_lrg_substance_name_is_good (part))
				{
					g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE,
					             "materials: \"%.40s\" is no name of a part; write { weight: on, decay: 10 }", part != NULL ? part : "");
					return FALSE;
				}
				if (!read_part (ensure_entry (entries, part), part, yaml_mapping_get_value (map, i), error))
					return FALSE;
				hint (part);
			}
		}
	}
	if (entries->len == 0 && self->entries->len == 0)
		return TRUE;
	{
		/* the old ones are freed by who came in with the new ones */
		GPtrArray *old = self->entries;

		g_rec_mutex_lock (&lock);
		self->entries = g_steal_pointer (&entries);
		g_rec_mutex_unlock (&lock);
		g_ptr_array_unref (old);
	}
	changed ();
	return TRUE;
}

gboolean
lrg_substance_parts_set_text (LrgSubstanceParts  *self,
                              const gchar        *text,
                              GError            **error)
{
	g_autoptr(YamlParser)  parser = NULL;
	g_autoptr(GError)      local = NULL;
	g_autofree gchar      *plain = NULL;
	g_autofree gchar      *block = NULL;
	LrgSubstanceSwitch     state;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_PARTS (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	plain = g_strstrip (g_strdup (text != NULL ? text : ""));
	if (*plain == '\0')
		return lrg_substance_parts_load_yaml (self, NULL, error);
	if (!g_utf8_validate (plain, -1, NULL) || strlen (plain) > 65536)
	{
		g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "materials: this is no text, or too much of it");
		return FALSE;
	}
	/* "on" alone is all of them, as in a file */
	if (*plain == '{' || *plain == '[')
		block = g_steal_pointer (&plain);
	else if (read_state (plain, &state))
		block = g_strdup_printf ("{ " LRG_SUBSTANCE_PARTS_ALL ": %s }", plain);
	else
		block = g_strdup_printf ("{ %s }", plain);
	parser = yaml_parser_new ();
	if (!yaml_parser_load_from_data (parser, block, -1, &local))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "materials: \"%.80s\" cannot be read; write weight, decay: 10, heat: off",
		             text);
		return FALSE;
	}
	return lrg_substance_parts_load_yaml (self, yaml_parser_get_root (parser), error);
}

static const gchar *
word_of (LrgSubstanceSwitch state)
{
	return state == LRG_SUBSTANCE_SWITCH_ON ? "on" : state == LRG_SUBSTANCE_SWITCH_OFF ? "off" : "unsaid";
}

static gboolean
says_nothing (const Entry *entry)
{
	return entry->state == LRG_SUBSTANCE_SWITCH_UNSAID && isnan (entry->factor) && entry->settings->len == 0;
}

/* on, off or a factor alone; NULL when it takes { } */
static gchar *
short_form (const Entry *entry)
{
	gchar number[G_ASCII_DTOSTR_BUF_SIZE];

	if (entry->settings->len > 0 || (!isnan (entry->factor) && entry->state != LRG_SUBSTANCE_SWITCH_ON))
		return NULL;
	if (!isnan (entry->factor))
		return g_strdup (g_ascii_formatd (number, sizeof number, "%.12g", entry->factor));
	return g_strdup (word_of (entry->state));
}

YamlMapping *
lrg_substance_parts_to_yaml (LrgSubstanceParts *self)
{
	YamlMapping *map;
	guint        i;
	guint        k;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_PARTS (self), NULL);
	map = yaml_mapping_new ();
	for (i = 0; i < self->entries->len; i++)
	{
		const Entry            *entry = g_ptr_array_index (self->entries, i);
		const gchar            *part = g_quark_to_string (entry->part);
		g_autofree gchar       *brief = NULL;
		g_autoptr(YamlMapping)  long_form = NULL;

		if (says_nothing (entry))
			continue;
		brief = short_form (entry);
		if (brief != NULL)
		{
			yaml_mapping_set_string_member (map, part, brief);
			continue;
		}
		long_form = yaml_mapping_new ();
		yaml_mapping_set_string_member (long_form, "on", word_of (entry->state));
		if (!isnan (entry->factor))
			yaml_mapping_set_double_member (long_form, "factor", entry->factor);
		for (k = 0; k < entry->settings->len; k++)
		{
			const Setting *s = &g_array_index (entry->settings, Setting, k);

			yaml_mapping_set_string_member (long_form, g_quark_to_string (s->name), s->text);
		}
		yaml_mapping_set_mapping_member (map, part, long_form);
	}
	if (yaml_mapping_get_size (map) > 0)
		return map;
	yaml_mapping_unref (map);
	return NULL;
}

gchar *
lrg_substance_parts_get_text (LrgSubstanceParts *self)
{
	GString *out;
	guint    i;
	guint    k;

	g_return_val_if_fail (LRG_IS_SUBSTANCE_PARTS (self), NULL);
	out = g_string_new (NULL);
	for (i = 0; i < self->entries->len; i++)
	{
		const Entry      *entry = g_ptr_array_index (self->entries, i);
		g_autofree gchar *brief = NULL;

		if (says_nothing (entry))
			continue;
		brief = short_form (entry);
		g_string_append_printf (out, "%s%s: ", out->len > 0 ? ", " : "", g_quark_to_string (entry->part));
		if (brief != NULL)
		{
			g_string_append (out, brief);
			continue;
		}
		g_string_append_printf (out, "{ on: %s", word_of (entry->state));
		if (!isnan (entry->factor))
		{
			gchar number[G_ASCII_DTOSTR_BUF_SIZE];

			g_string_append_printf (out, ", factor: %s", g_ascii_formatd (number, sizeof number, "%.12g", entry->factor));
		}
		for (k = 0; k < entry->settings->len; k++)
		{
			const Setting *s = &g_array_index (entry->settings, Setting, k);

			g_string_append_printf (out, ", %s: ", g_quark_to_string (s->name));
			_lrg_substance_append_text (out, s->text, TRUE);
		}
		g_string_append (out, " }");
	}
	return g_string_free (out, FALSE);
}

/* ==========================================================================
 * Whose it is
 * ========================================================================== */

static G_DEFINE_QUARK (lrg-substance-parts, own)
static G_DEFINE_QUARK (lrg-substance-parts-of-file, own_of_file)

/* On the thread of the world; made when somebody has something to say. */
LrgSubstanceParts *
lrg_substance_parts_get_default (void)
{
	if (g_once_init_enter_pointer (&of_game))
		g_once_init_leave_pointer (&of_game, lrg_substance_parts_new ());
	return of_game;
}

LrgSubstanceParts *
lrg_substance_parts_peek (GObject *thing)
{
	g_return_val_if_fail (G_IS_OBJECT (thing), NULL);
	return g_object_get_qdata (thing, own_quark ());
}

LrgSubstanceParts *
lrg_substance_parts_ensure (GObject *thing)
{
	LrgSubstanceParts *self;

	g_return_val_if_fail (G_IS_OBJECT (thing), NULL);
	self = g_object_get_qdata (thing, own_quark ());
	if (self == NULL)
	{
		self = lrg_substance_parts_new ();
		g_object_set_qdata_full (thing, own_quark (), self, g_object_unref);
	}
	return self;
}

void
_lrg_substance_parts_set_of_file (GObject           *thing,
                                  LrgSubstanceParts *parts)
{
	LrgSubstanceParts *there = thing != NULL ? g_object_get_qdata (thing, own_of_file_quark ()) : of_project;

	if (there == parts)
		return;
	if (thing != NULL)
		g_object_set_qdata_full (thing, own_of_file_quark (), parts != NULL ? g_object_ref (parts) : NULL, g_object_unref);
	else
	{
		LrgSubstanceParts *old = of_project;

		g_rec_mutex_lock (&lock);
		of_project = parts != NULL ? g_object_ref (parts) : NULL;
		g_rec_mutex_unlock (&lock);
		g_clear_object (&old);
	}
	changed ();
}

LrgSubstanceParts *
_lrg_substance_parts_get_of_file (GObject *thing)
{
	return thing != NULL ? g_object_get_qdata (thing, own_of_file_quark ()) : of_project;
}

typedef enum { ASK_STATE, ASK_FACTOR, ASK_SETTING } Asking;

typedef struct
{
	Asking             asking;
	GQuark             part;
	GQuark             setting;
	LrgSubstanceSwitch state;
	gdouble            number;
} Question;

/* With the lock held: TRUE when @self has the answer. */
static gboolean
answer (LrgSubstanceParts *self,
        Question          *q)
{
	const GQuark names[2] = { q->part, g_quark_from_static_string (LRG_SUBSTANCE_PARTS_ALL) };
	guint        i;

	if (self == NULL || self->entries->len == 0)
		return FALSE;
	for (i = 0; i < 2; i++)
	{
		Entry *entry = find_entry (self->entries, names[i]);

		if (entry == NULL)
			continue;
		if (q->asking == ASK_STATE && entry->state != LRG_SUBSTANCE_SWITCH_UNSAID)
		{
			q->state = entry->state;
			return TRUE;
		}
		if (q->asking == ASK_FACTOR && !isnan (entry->factor))
		{
			q->number = entry->factor;
			return TRUE;
		}
		if (q->asking == ASK_SETTING && i == 0)
		{
			Setting           *s = find_setting (entry, q->setting);
			g_autoptr(GError)  error = NULL;

			if (s == NULL)
				continue;
			if (read_setting (q->part, q->setting, s->text, &q->number, &error))
				return TRUE;
			/* it was written before anybody knew its unit */
			if (!s->told)
				lrg_warning (LRG_LOG_DOMAIN_CORE, "materials: %s: %s: %s; its real value is taken", g_quark_to_string (q->part),
				             g_quark_to_string (q->setting), error->message);
			s->told = TRUE;
		}
	}
	return FALSE;
}

static gboolean
answer_of (GObject  *thing,
           Question *q)
{
	return answer (g_object_get_qdata (thing, own_quark ()), q) || answer (g_object_get_qdata (thing, own_of_file_quark ()), q);
}

static gboolean
ask_along (GObject  *thing,
           Question *q)
{
	LrgWorld3D *world = NULL;

	if (LRG_IS_ENTITY3D (thing))
	{
		LrgEntity3D *entity;

		world = lrg_entity3d_get_world (LRG_ENTITY3D (thing));
		for (entity = LRG_ENTITY3D (thing); entity != NULL; entity = lrg_entity3d_get_parent (entity))
			if (answer_of (G_OBJECT (entity), q))
				return TRUE;
	}
	else if (thing != NULL && answer_of (thing, q))
		return TRUE;
	if (world != NULL && answer_of (G_OBJECT (world), q))
		return TRUE;
	return answer (g_atomic_pointer_get (&of_game), q) || answer (of_project, q);
}

/* From any thread, while the thread of the world may say something else. */
static gboolean
ask (GObject  *thing,
     Question *q)
{
	gboolean told;

	/* a setting is read by its unit, for which enter() is needed */
	if (q->asking == ASK_SETTING)
		enter ();
	else
		g_rec_mutex_lock (&lock);
	told = ask_along (thing, q);
	g_rec_mutex_unlock (&lock);
	return told;
}

LrgSubstanceSwitch
lrg_substance_part_get_state (GObject     *thing,
                              const gchar *part)
{
	Question q = { ASK_STATE, 0, 0, LRG_SUBSTANCE_SWITCH_UNSAID, NAN };

	g_return_val_if_fail (thing == NULL || G_IS_OBJECT (thing), LRG_SUBSTANCE_SWITCH_UNSAID);
	g_return_val_if_fail (part != NULL, LRG_SUBSTANCE_SWITCH_UNSAID);
	q.part = g_quark_from_string (part);
	ask (thing, &q);
	return q.state;
}

gboolean
lrg_substance_part_is_on (GObject     *thing,
                          const gchar *part)
{
	return lrg_substance_part_get_state (thing, part) == LRG_SUBSTANCE_SWITCH_ON;
}

gdouble
lrg_substance_part_get_factor (GObject     *thing,
                               const gchar *part)
{
	Question q = { ASK_FACTOR, 0, 0, LRG_SUBSTANCE_SWITCH_UNSAID, 1.0 };

	g_return_val_if_fail (thing == NULL || G_IS_OBJECT (thing), 1.0);
	g_return_val_if_fail (part != NULL, 1.0);
	q.part = g_quark_from_string (part);
	ask (thing, &q);
	return q.number;
}

gdouble
lrg_substance_part_get_setting (GObject     *thing,
                                const gchar *part,
                                const gchar *setting)
{
	Question            q = { ASK_SETTING, 0, 0, LRG_SUBSTANCE_SWITCH_UNSAID, NAN };
	const KnownSetting *s;

	g_return_val_if_fail (thing == NULL || G_IS_OBJECT (thing), NAN);
	g_return_val_if_fail (part != NULL && setting != NULL, NAN);
	q.part = g_quark_from_string (part);
	q.setting = g_quark_from_string (setting);
	if (ask (thing, &q))
		return q.number;
	enter ();
	s = find_known_setting (q.part, q.setting);
	q.number = s != NULL ? s->real : NAN;
	g_rec_mutex_unlock (&lock);
	return q.number;
}

/* ==========================================================================
 * The project file
 * ========================================================================== */

void
_lrg_substance_parts_read_project (const gchar *manifest)
{
	g_autofree gchar *text = NULL;

	if (manifest != NULL)
		g_file_get_contents (manifest, &text, NULL, NULL);
	_lrg_substance_parts_enter_project (text, manifest);
}

void
_lrg_substance_parts_enter_project (const gchar *text,
                                    const gchar *called)
{
	static gchar                 *known_text;
	g_autoptr(YamlParser)         parser = NULL;
	g_autoptr(LrgSubstanceParts)  parts = NULL;
	g_autoptr(GError)             error = NULL;
	YamlNode                     *root;
	YamlNode                     *node = NULL;

	/* nearly every project says nothing of materials: then nothing is parsed */
	if (text == NULL || strstr (text, "materials") == NULL)
	{
		g_clear_pointer (&known_text, g_free);
		_lrg_substance_parts_set_of_file (NULL, NULL);
		return;
	}
	if (g_strcmp0 (text, known_text) == 0)
		return;
	g_set_str (&known_text, text);
	parser = yaml_parser_new ();
	if (yaml_parser_load_from_data (parser, text, -1, NULL))
	{
		root = yaml_parser_get_root (parser);
		if (root != NULL && yaml_node_get_node_type (root) == YAML_NODE_MAPPING)
			node = yaml_mapping_get_member (yaml_node_get_mapping (root), "materials");
	}
	if (node != NULL)
	{
		parts = lrg_substance_parts_new ();
		if (!lrg_substance_parts_load_yaml (parts, node, &error))
		{
			lrg_warning (LRG_LOG_DOMAIN_CORE, "%s: %s; no part is switched by it", called, error->message);
			g_clear_object (&parts);
		}
	}
	_lrg_substance_parts_set_of_file (NULL, parts);
}

/* ==========================================================================
 * LrgSubstancePartsComponent
 * ========================================================================== */

struct _LrgSubstancePartsComponent
{
	LrgComponent       parent_instance;
	LrgSubstanceParts *said;
	gchar             *text;        /* as it was written, also when it makes no sense */
};

G_DEFINE_FINAL_TYPE (LrgSubstancePartsComponent, lrg_substance_parts_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_PARTS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* A component that is switched off says nothing. */
static void
speak (LrgSubstancePartsComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	if (entity == NULL)
		return;
	if (lrg_component_get_enabled (LRG_COMPONENT (self)))
		_lrg_substance_parts_set_of_file (G_OBJECT (entity), self->said);
	/* a second one may have taken its place */
	else if (_lrg_substance_parts_get_of_file (G_OBJECT (entity)) == self->said)
		_lrg_substance_parts_set_of_file (G_OBJECT (entity), NULL);
}

static void
lrg_substance_parts_component_attached (LrgComponent *component,
                                        LrgEntity3D  *entity)
{
	speak (LRG_SUBSTANCE_PARTS_COMPONENT (component));
}

static void
lrg_substance_parts_component_detached (LrgComponent *component,
                                        LrgEntity3D  *entity)
{
	if (_lrg_substance_parts_get_of_file (G_OBJECT (entity)) == LRG_SUBSTANCE_PARTS_COMPONENT (component)->said)
		_lrg_substance_parts_set_of_file (G_OBJECT (entity), NULL);
}

static void
lrg_substance_parts_component_get_property (GObject    *object,
                                            guint       prop_id,
                                            GValue     *value,
                                            GParamSpec *pspec)
{
	switch (prop_id)
	{
	case PROP_PARTS:
		g_value_set_string (value, LRG_SUBSTANCE_PARTS_COMPONENT (object)->text);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_substance_parts_component_set_property (GObject      *object,
                                            guint         prop_id,
                                            const GValue *value,
                                            GParamSpec   *pspec)
{
	LrgSubstancePartsComponent *self = LRG_SUBSTANCE_PARTS_COMPONENT (object);
	g_autoptr(GError)           error = NULL;

	switch (prop_id)
	{
	case PROP_PARTS:
		g_free (self->text);
		self->text = g_value_dup_string (value);
		if (!lrg_substance_parts_set_text (self->said, self->text, &error))
			lrg_warning (LRG_LOG_DOMAIN_CORE, "material-parts3d: %s", error->message);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_substance_parts_component_finalize (GObject *object)
{
	LrgSubstancePartsComponent *self = LRG_SUBSTANCE_PARTS_COMPONENT (object);

	g_clear_object (&self->said);
	g_free (self->text);
	G_OBJECT_CLASS (lrg_substance_parts_component_parent_class)->finalize (object);
}

static void
lrg_substance_parts_component_class_init (LrgSubstancePartsComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);

	object_class->finalize = lrg_substance_parts_component_finalize;
	object_class->get_property = lrg_substance_parts_component_get_property;
	object_class->set_property = lrg_substance_parts_component_set_property;
	component_class->attached_entity = lrg_substance_parts_component_attached;
	component_class->detached_entity = lrg_substance_parts_component_detached;

	/**
	 * LrgSubstancePartsComponent:parts:
	 *
	 * As in lrg_substance_parts_set_text(): "weight, decay: 10, heat: off".
	 *
	 * Since: 0.38
	 */
	properties[PROP_PARTS] = g_param_spec_string ("parts", NULL, "Parts of the material system: weight, decay: 10, heat: off", NULL,
	                                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_substance_parts_component_init (LrgSubstancePartsComponent *self)
{
	self->said = lrg_substance_parts_new ();
	g_signal_connect (self, "notify::enabled", G_CALLBACK (speak), NULL);
}

LrgSubstancePartsComponent *
lrg_substance_parts_component_new (const gchar *parts)
{
	return g_object_new (LRG_TYPE_SUBSTANCE_PARTS_COMPONENT, "parts", parts, NULL);
}
