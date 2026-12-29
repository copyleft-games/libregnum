/* lrg-substance-property.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The registry of properties, and what the engine itself puts into it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-substance-private.h"

#define CHUNK        (128u)
#define MAX_CHUNKS   (64u)
#define MAX_PROPERTY (CHUNK * MAX_CHUNKS)

/* One name.  What it points at is changed as a whole and never freed: a reader on
 * another thread may be looking at it.  There is one definition a name, or two
 * when a file knew the name before the code did. */
typedef struct
{
	LrgSubstanceProperty *definition;
	SubstanceRule        *rule;
	gboolean              of_file;        /* with the lock held */
} Slot;

static GRWLock     lock;
static GHashTable *by_name;             /* name -> handle */
static Slot       *chunks[MAX_CHUNKS];  /* never move */
static guint       count;
static guint       generation;
static GPtrArray  *retired;             /* definitions a declaration took the place of */
static GThread    *builder;             /* who registers those of the engine */

G_DEFINE_BOXED_TYPE (LrgSubstanceProperty, lrg_substance_property, lrg_substance_property_copy, lrg_substance_property_free)
G_DEFINE_QUARK (lrg-substance-error-quark, lrg_substance_error)

GType
lrg_substance_error_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SUBSTANCE_ERROR_NOT_FOUND, "LRG_SUBSTANCE_ERROR_NOT_FOUND", "not-found" },
			{ LRG_SUBSTANCE_ERROR_PARSE, "LRG_SUBSTANCE_ERROR_PARSE", "parse" },
			{ LRG_SUBSTANCE_ERROR_UNIT, "LRG_SUBSTANCE_ERROR_UNIT", "unit" },
			{ LRG_SUBSTANCE_ERROR_RANGE, "LRG_SUBSTANCE_ERROR_RANGE", "range" },
			{ LRG_SUBSTANCE_ERROR_CIRCLE, "LRG_SUBSTANCE_ERROR_CIRCLE", "circle" },
			{ LRG_SUBSTANCE_ERROR_IO, "LRG_SUBSTANCE_ERROR_IO", "io" },
			{ LRG_SUBSTANCE_ERROR_EXISTS, "LRG_SUBSTANCE_ERROR_EXISTS", "exists" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSubstanceError", values));
	}
	return type;
}

GType
lrg_substance_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SUBSTANCE_KIND_NUMBER, "LRG_SUBSTANCE_KIND_NUMBER", "number" },
			{ LRG_SUBSTANCE_KIND_COLOR, "LRG_SUBSTANCE_KIND_COLOR", "color" },
			{ LRG_SUBSTANCE_KIND_TEXT, "LRG_SUBSTANCE_KIND_TEXT", "text" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSubstanceKind", values));
	}
	return type;
}

LrgSubstanceProperty *
lrg_substance_property_new (const gchar *name,
                            const gchar *unit,
                            const gchar *meaning)
{
	LrgSubstanceProperty *self;

	g_return_val_if_fail (name != NULL, NULL);
	self = g_new0 (LrgSubstanceProperty, 1);
	self->name = g_strdup (name);
	self->unit = g_strdup (unit != NULL ? unit : "1");
	self->meaning = g_strdup (meaning != NULL ? meaning : "");
	self->group = g_strdup ("other");
	self->minimum = self->usual_minimum = -G_MAXDOUBLE;
	self->maximum = self->usual_maximum = G_MAXDOUBLE;
	self->fallback = NAN;
	self->declared = TRUE;
	return self;
}

LrgSubstanceProperty *
lrg_substance_property_copy (const LrgSubstanceProperty *self)
{
	LrgSubstanceProperty *copy;

	g_return_val_if_fail (self != NULL, NULL);
	copy = g_memdup2 (self, sizeof *self);
	copy->name = g_strdup (self->name);
	copy->unit = g_strdup (self->unit);
	copy->meaning = g_strdup (self->meaning);
	copy->group = g_strdup (self->group);
	copy->aliases = g_strdup (self->aliases);
	copy->rule = g_strdup (self->rule);
	return copy;
}

void
lrg_substance_property_free (LrgSubstanceProperty *self)
{
	if (self == NULL)
		return;
	g_free (self->name);
	g_free (self->unit);
	g_free (self->meaning);
	g_free (self->group);
	g_free (self->aliases);
	g_free (self->rule);
	g_free (self);
}

/* Of files and properties: what reads the same in a path, a rule and a sentence. */
gboolean
_lrg_substance_name_is_good (const gchar *name)
{
	const gchar *c;

	if (name == NULL || !g_ascii_isalnum (*name) || strlen (name) > SUBSTANCE_MAX_NAME)
		return FALSE;
	for (c = name; *c != '\0'; c++)
		if (!g_ascii_isalnum (*c) && *c != '-' && *c != '_' && *c != '.')
			return FALSE;
	return TRUE;
}

static Slot *
slot_of (guint property)
{
	Slot *chunk;

	if (property == 0 || property > (guint) g_atomic_int_get (&count))
		return NULL;
	chunk = g_atomic_pointer_get (&chunks[(property - 1) / CHUNK]);
	return chunk != NULL ? &chunk[(property - 1) % CHUNK] : NULL;
}

/* With the lock held for writing; takes @definition and @rule.  0 when full. */
static guint
put (LrgSubstanceProperty *definition,
     SubstanceRule        *rule)
{
	guint property = GPOINTER_TO_UINT (g_hash_table_lookup (by_name, definition->name));
	Slot *slot;

	if (property == 0)
	{
		const guint n = count;

		if (n == MAX_PROPERTY)
			return 0;
		if (chunks[n / CHUNK] == NULL)
			g_atomic_pointer_set (&chunks[n / CHUNK], g_new0 (Slot, CHUNK));
		slot = &chunks[n / CHUNK][n % CHUNK];
		slot->definition = definition;
		slot->rule = rule;
		property = n + 1;
		g_hash_table_insert (by_name, definition->name, GUINT_TO_POINTER (property));
		/* only now can others see it */
		g_atomic_int_set (&count, property);
		return property;
	}
	slot = slot_of (property);
	g_ptr_array_add (retired, slot->definition);
	g_atomic_pointer_set (&slot->rule, rule);
	g_atomic_pointer_set (&slot->definition, definition);
	return property;
}

static void register_builtins (void);

static void
ensure (void)
{
	static gsize once = 0;

	if (g_once_init_enter (&once))
	{
		by_name = g_hash_table_new (g_str_hash, g_str_equal);
		retired = g_ptr_array_new ();
		register_builtins ();
		g_once_init_leave (&once, 1);
	}
}

static guint
find (const gchar *name)
{
	guint property;

	g_rw_lock_reader_lock (&lock);
	property = GPOINTER_TO_UINT (g_hash_table_lookup (by_name, name));
	g_rw_lock_reader_unlock (&lock);
	return property;
}

static guint
intern (const gchar *name)
{
	LrgSubstanceProperty *definition;
	guint                 property = find (name);

	if (property != 0 || !_lrg_substance_name_is_good (name))
		return property;
	definition = lrg_substance_property_new (name, NULL, "a property of this game");
	definition->declared = FALSE;
	g_rw_lock_writer_lock (&lock);
	property = GPOINTER_TO_UINT (g_hash_table_lookup (by_name, name));
	if (property != 0)
		lrg_substance_property_free (definition);
	else if ((property = put (definition, NULL)) == 0)
		lrg_substance_property_free (definition);
	g_rw_lock_writer_unlock (&lock);
	return property;
}

guint
_lrg_substance_property_intern (const gchar *name)
{
	/* a rule of the engine's own may name one that comes further down in the table */
	if (g_atomic_pointer_get (&builder) != g_thread_self ())
		ensure ();
	return intern (name);
}

static gboolean
same (const LrgSubstanceProperty *a,
      const LrgSubstanceProperty *b)
{
	return a->kind == b->kind && strcmp (a->unit, b->unit) == 0 && a->minimum == b->minimum && a->maximum == b->maximum &&
	       (a->fallback == b->fallback || (isnan (a->fallback) && isnan (b->fallback))) && g_strcmp0 (a->rule, b->rule) == 0 &&
	       a->worked_out == b->worked_out;
}

static guint
declare (const LrgSubstanceProperty  *wanted,
         gboolean                     of_file,
         GError                     **error)
{
	LrgSubstanceProperty        *definition;
	const LrgSubstanceProperty  *there;
	g_autoptr(SubstanceRule)     rule = NULL;
	SubstanceUnit                unit;
	guint                        property;

	if (!_lrg_substance_name_is_good (wanted->name))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE,
		             "\"%.80s\" is no name of a property: letters, digits and dashes, %u at most", wanted->name != NULL ? wanted->name : "",
		             SUBSTANCE_MAX_NAME);
		return 0;
	}
	if (wanted->unit != NULL && *wanted->unit != '\0' && !_lrg_substance_unit_parse (wanted->unit, &unit, error))
	{
		g_prefix_error (error, "property %s: ", wanted->name);
		return 0;
	}
	if (!(wanted->minimum <= wanted->maximum))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "property %s: its least value is above its largest", wanted->name);
		return 0;
	}
	if (wanted->rule != NULL && (rule = _lrg_substance_rule_new (wanted->rule, error)) == NULL)
	{
		g_prefix_error (error, "property %s: ", wanted->name);
		return 0;
	}
	if (wanted->worked_out && rule == NULL)
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "property %s: it is worked out, but there is no rule", wanted->name);
		return 0;
	}
	definition = lrg_substance_property_copy (wanted);
	definition->declared = TRUE;
	if (definition->unit == NULL || *definition->unit == '\0')
		g_set_str (&definition->unit, "1");
	if (definition->meaning == NULL)
		definition->meaning = g_strdup ("");
	if (definition->group == NULL)
		definition->group = g_strdup ("other");
	if (definition->kind != LRG_SUBSTANCE_KIND_NUMBER)
		g_set_str (&definition->unit, "");
	g_rw_lock_writer_lock (&lock);
	property = GPOINTER_TO_UINT (g_hash_table_lookup (by_name, definition->name));
	there = property != 0 ? slot_of (property)->definition : NULL;
	if (there != NULL && there->declared && !(of_file && slot_of (property)->of_file && !(same (there, definition) &&
	                                          strcmp (there->meaning, definition->meaning) == 0)))
	{
		if (!same (there, definition))
		{
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_EXISTS,
			             "there is a property %s already, in %s: \"%s\"; take another name", there->name,
			             *there->unit != '\0' ? there->unit : "words", there->meaning);
			property = 0;
		}
		lrg_substance_property_free (definition);
	}
	else
	{
		/* the key of the table stays the name that was there first */
		property = put (definition, rule);
		if (property == 0)
		{
			g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "there are %u properties; no more fit", MAX_PROPERTY);
			lrg_substance_property_free (definition);
		}
		else
		{
			g_steal_pointer (&rule);
			slot_of (property)->of_file = of_file;
			g_atomic_int_inc (&generation);
		}
	}
	g_rw_lock_writer_unlock (&lock);
	return property;
}

guint
lrg_substance_property_register (const LrgSubstanceProperty  *self,
                                 GError                     **error)
{
	g_return_val_if_fail (self != NULL, 0);
	g_return_val_if_fail (error == NULL || *error == NULL, 0);
	ensure ();
	return declare (self, FALSE, error);
}

guint
_lrg_substance_property_declare_of_file (const LrgSubstanceProperty  *wanted,
                                         GError                     **error)
{
	ensure ();
	return declare (wanted, TRUE, error);
}

guint
lrg_substance_property_find (const gchar *name)
{
	g_return_val_if_fail (name != NULL, 0);
	ensure ();
	return find (name);
}

const LrgSubstanceProperty *
lrg_substance_property_get (guint property)
{
	Slot *slot;

	ensure ();
	slot = slot_of (property);
	return slot != NULL ? g_atomic_pointer_get (&slot->definition) : NULL;
}

SubstanceRule *
_lrg_substance_property_get_rule (guint property)
{
	Slot *slot = slot_of (property);

	return slot != NULL ? g_atomic_pointer_get (&slot->rule) : NULL;
}

guint
lrg_substance_property_get_count (void)
{
	ensure ();
	return g_atomic_int_get (&count);
}

guint
_lrg_substance_property_get_generation (void)
{
	return g_atomic_int_get (&generation);
}

guint
_lrg_substance_distance (const gchar *a,
                         const gchar *b)
{
	const gsize n = strlen (a);
	const gsize m = strlen (b);
	guint       row[SUBSTANCE_MAX_NAME + 1];
	gsize       i;
	gsize       k;

	if (n > SUBSTANCE_MAX_NAME || m > SUBSTANCE_MAX_NAME)
		return G_MAXUINT;
	for (k = 0; k <= m; k++)
		row[k] = (guint) k;
	for (i = 1; i <= n; i++)
	{
		guint corner = row[0];

		row[0] = (guint) i;
		for (k = 1; k <= m; k++)
		{
			const guint above = row[k];
			const guint swap = corner + (g_ascii_tolower (a[i - 1]) == g_ascii_tolower (b[k - 1]) ? 0u : 1u);

			row[k] = MIN (swap, 1u + MIN (above, row[k - 1]));
			corner = above;
		}
	}
	return row[m];
}

const gchar *
lrg_substance_property_suggest (const gchar *name)
{
	const gchar      *best = NULL;
	guint             nearest = G_MAXUINT;
	g_autofree gchar *plain = NULL;
	guint             n;
	guint             i;

	g_return_val_if_fail (name != NULL, NULL);
	if (strlen (name) > SUBSTANCE_MAX_NAME)
		return NULL;
	plain = g_ascii_strdown (name, -1);
	g_strdelimit (plain, "_ ", '-');
	n = lrg_substance_property_get_count ();
	for (i = 1; i <= n; i++)
	{
		const LrgSubstanceProperty *p = lrg_substance_property_get (i);
		guint                       d;

		if (p == NULL || !p->declared)
			continue;
		if (p->aliases != NULL)
		{
			g_auto(GStrv) words = g_strsplit (p->aliases, " ", -1);

			if (g_strv_contains ((const gchar * const *) words, plain))
				return p->name;
		}
		d = _lrg_substance_distance (plain, p->name);
		if (d < nearest)
		{
			nearest = d;
			best = p->name;
		}
	}
	/* "taste" is no misspelt "paste": a third of the letters at most, and two */
	return best != NULL && nearest <= MIN (2u, (guint) strlen (plain) / 4u) ? best : NULL;
}

/* ==========================================================================
 * What the engine knows
 * ========================================================================== */

typedef struct
{
	const gchar *name;
	const gchar *unit;           /* "" a text, "#" a colour */
	gdouble      least;
	gdouble      most;
	gdouble      usual_least;
	gdouble      usual_most;
	gdouble      fallback;
	const gchar *rule;           /* "!" before it: a law; "=" before that: always worked out */
	const gchar *meaning;
	const gchar *aliases;
} Row;

static const struct
{
	const gchar *group;
	Row          rows[32];
} table[] = {
	{ "general", {
		{ "class", "", 0, 0, 0, 0, NAN, NULL, "what kind of thing it is: metal, wood, stone, ...", "kind family" },
		{ "density", "kg/m3", 1e-3, 1e6, 5, 23000, 1000.0, NULL, "dry, with its pores", "weight mass specific-weight" },
		{ "porosity", "1", 0, 0.9999, 0, 0.995, NAN, NULL, "share of it that is air", "pores" },
		{ "layers", "1", 1, 1000, 1, 100, 1.0, NULL, "how many layers are glued upon each other", NULL },
		{ "grain-size", "m", 1e-9, 10, 1e-7, 0.2, NAN, NULL, "of the grains of loose stuff and stone", NULL },
	} },
	{ "strength", {
		{ "stiffness", "Pa", 1e-3, 1e14, 100, 1.3e12, NAN, NULL, "Young's modulus, along the grain, as long as it is hardly bent", "youngs-modulus young-modulus modulus elastic-modulus elasticity e-modulus" },
		{ "stretched-stiffness", "Pa", 1e-3, 1e14, 100, 1.3e12, NAN, "stiffness", "the same just before it tears: skin and rubber stiffen", "linear-modulus" },
		{ "poisson-ratio", "1", -1, 0.5, -0.5, 0.5, 0.3, NULL, "how much thinner it gets when it is pulled", "poisson poissons-ratio" },
		{ "shear-stiffness", "Pa", 1e-3, 1e14, 30, 6e11, NAN, "!stiffness / (2 * (1 + poisson-ratio))", "shear modulus", "shear-modulus g-modulus" },
		{ "bulk-stiffness", "Pa", 1e-3, 1e15, 30, 1e12, NAN, "!stiffness / (3 * (1 - 2 * poisson-ratio))", "how it resists being pressed from all sides", "bulk-modulus" },
		{ "yield-strength", "Pa", 1e-3, 1e13, 100, 1.2e10, NAN, NULL, "where it stays bent", "yield elastic-limit" },
		{ "tensile-strength", "Pa", 1e-3, 1e13, 100, 1.2e10, NAN, NULL, "where it breaks when pulled, along the grain", "strength ultimate-strength uts tension-strength" },
		{ "compressive-strength", "Pa", 1e-3, 1e13, 100, 1.2e10, NAN, NULL, "where it is crushed", "compression-strength crushing-strength" },
		{ "shear-strength", "Pa", 1e-3, 1e13, 100, 1e10, NAN, "0.6 * tensile-strength", "where it shears off", NULL },
		{ "bending-strength", "Pa", 1e-3, 1e13, 100, 1.2e10, NAN, "tensile-strength", "where a bent bar of it breaks", "flexural-strength modulus-of-rupture" },
		{ "strain-at-break", "1", 0, 1000, 1e-4, 15, NAN, NULL, "how far it stretches; below 0.01: brittle", "elongation stretch ductility elongation-at-break" },
		{ "toughness", "Pa m^1/2", 1e-3, 1e12, 10, 5e8, NAN, NULL, "critical stress intensity, what a crack needs to run", "fracture-toughness k1c kic" },
		{ "break-energy", "J/m2", 1e-6, 1e12, 0.1, 5e6, NAN, "!toughness ^ 2 / stiffness", "to make a crack one square metre larger", "fracture-energy" },
		{ "tear-rate", "1/s", 0, 1e12, 1e-3, 1e6, NAN, NULL, "speed by width of what goes in from which it tears harder, by the root of that; none: as hard however fast", NULL },
		{ "hardness", "Pa", 1e-3, 1e13, 100, 1.2e11, NAN, NULL, "the pressure under a point that is pushed in", "brinell vickers" },
		{ "fatigue-strength", "Pa", 1e-3, 1e13, 100, 5e9, NAN, NULL, "what it bears ten million times", "endurance-limit" },
		{ "damping", "1", 0, 10, 1e-6, 3, NAN, NULL, "loss factor: how fast it stops ringing", "loss-factor loss" },
		{ "bounce", "1", 0, 1, 0, 1, NAN, NULL, "speed after a small hit on something hard by that before", "restitution bounciness" },
		{ "grain-ratio", "1", 1e-4, 1, 0.005, 1, 1.0, NULL, "strength across the grain by that along it; 1: the same every way", NULL },
		{ "grain-stiffness", "1", 1e-4, 1, 0.005, 1, NAN, "grain-ratio", "stiffness across the grain by that along it", NULL },
		{ "brittle-below", "K", 1, 1e5, 50, 600, NAN, NULL, "colder than this it breaks without bending", NULL },
		{ "fibre-share", "1", 0, 1, 0, 1, NAN, NULL, "share of its volume that is fibre", NULL },
		{ "fibre-density", "kg/m3", 1, 1e5, 500, 8000, NAN, NULL, "of the fibre alone", NULL },
		{ "locked-stress", "Pa", 0, 1e13, 0, 1e9, NAN, NULL, "stress shut in when it was made, as in tempered glass", "residual-stress" },
		{ "strength-scatter", "1", 0.1, 1e4, 1, 200, NAN, NULL, "Weibull's modulus: how much alike pieces of it are", "weibull-modulus" },
		{ "strength-by-decade", "1", 0, 1, 0, 0.3, NAN, NULL, "share of its strength lost for each ten times longer it is loaded", NULL },
	} },
	{ "filling", {
		{ "loft", "m3/kg", 1e-6, 1e3, 0.002, 1, NAN, NULL, "room that a kilogram takes when it is shaken up, under 14.8 Pa", "fill-power" },
		{ "loft-power", "1", 0.1, 20, 1, 5, NAN, NULL, "what it presses back with grows as its density to this power; 3 for straight fibres (van Wyk)", NULL },
		{ "loft-lost", "1", 0, 0.95, 0, 0.6, NAN, NULL, "share of its height that is gone after it was pressed flat, until it is shaken", NULL },
		{ "lumps", "1", 0, 1, 0, 1, NAN, NULL, "share of that which shaking does not bring back", NULL },
		{ "press-loss", "1", 0, 1, 0, 0.95, NAN, NULL, "share of the work that is gone when it is pressed and let go", "hysteresis" },
		{ "slow-share", "1", 0, 0.95, 0, 0.9, NAN, NULL, "share of a dent that comes and goes slowly", NULL },
		{ "slow-time", "s", 0, 1e9, 0.01, 1e5, NAN, NULL, "how long two thirds of that take", "recovery-time" },
		{ "tear-strength", "N", 0, 1e9, 0.5, 1e4, NAN, NULL, "what a sheet with a slit bears before it tears on", "tear-force" },
	} },
	{ "surface", {
		{ "friction", "1", 0, 100, 0.001, 3, 0.5, NULL, "sliding on something hard and dry; see pairs", "friction-coefficient" },
		{ "friction-wet", "1", 0, 100, 0.001, 3, NAN, "0.7 * friction", "the same with a film of water between them", "wet-friction" },
		{ "friction-at-rest", "1", 0, 100, 0.001, 4, NAN, "1.2 * friction", "until it begins to slide", "static-friction" },
		{ "wear", "1", 0, 1, 1e-9, 0.1, NAN, NULL, "Archard's number: volume lost by load, way and hardness", NULL },
		{ "roughness-depth", "m", 0, 1, 1e-10, 0.05, NAN, NULL, "from valley to top of its surface", "roughness" },
		{ "refraction", "1", 1, 10, 1.0, 4.1, NAN, NULL, "refractive index", "refractive-index ior" },
		{ "color", "#", 0, 0, 0, 0, NAN, NULL, "what it looks like from afar", "colour" },
		{ "dust-color", "#", 0, 0, 0, 0, NAN, NULL, "of what comes off it", "dust-colour" },
		{ "look", "", 0, 0, 0, 0, NAN, NULL, "the picture material it is drawn with", "texture material" },
		{ "break-pattern", "", 0, 0, 0, 0, NAN, NULL, "voronoi, slice, radial, splinter or brick", NULL },
		{ "chunk-size", "m", 1e-3, 1e3, 0.005, 2, NAN, NULL, "of the pieces it breaks into", NULL },
		{ "sound-family", "", 0, 0, 0, 0, NAN, NULL, "stone, wood, metal, glass, dirt or none", NULL },
	} },
	{ "heat", {
		{ "conductivity", "W/(m K)", 0, 1e5, 0.003, 2500, NAN, NULL, "how well it conducts heat", "thermal-conductivity heat-conductivity" },
		{ "heat-capacity", "J/(kg K)", 1, 1e6, 100, 5000, 1000.0, NULL, "to warm a kilogram by a degree", "specific-heat" },
		{ "expansion", "1/K", -1, 1, -2e-5, 5e-4, NAN, NULL, "how much longer it gets by a degree", "thermal-expansion" },
		{ "expansion-across", "1/K", -1, 1, -2e-5, 5e-4, NAN, NULL, "the same across the grain", NULL },
		{ "softening-point", "K", 1, 1e5, 200, 4000, NAN, NULL, "from here on it has no strength to speak of", "softens-at glass-transition" },
		{ "melting-point", "K", 1, 1e5, 200, 4300, NAN, NULL, "where it is liquid", "melts-at" },
		{ "melting-heat", "J/kg", 0, 1e9, 1e3, 3e6, NAN, NULL, "to melt a kilogram that is hot enough", "latent-heat heat-of-fusion" },
		{ "melts-into", "", 0, 0, 0, 0, NAN, NULL, "name of an LrgLiquid, or none", NULL },
		{ "melt-viscosity", "Pa s", 0, 1e15, 1e-4, 1e12, NAN, NULL, "of what it melts into, when no liquid is named", NULL },
		{ "melt-density", "kg/m3", 1, 1e6, 500, 20000, NAN, NULL, "the same", NULL },
		{ "melt-tension", "N/m", 0, 100, 0.01, 3, NAN, NULL, "surface tension of the same", NULL },
		{ "emissivity", "1", 0, 1, 0.01, 1, 0.9, NULL, "how much heat it sends out and takes in as light", NULL },
		{ "heat-diffusivity", "m2/s", 0, 1, 1e-9, 2e-3, NAN, "=!conductivity / (density * heat-capacity)", "how fast warmth goes through", "thermal-diffusivity" },
		{ "heat-effusivity", "J/(m2 K s^1/2)", 0, 1e9, 1, 1e5, NAN, "=!sqrt(conductivity * density * heat-capacity)", "how cold it feels to a hand", "thermal-effusivity" },
	} },
	{ "fire", {
		{ "ignition-point", "K", 1, 1e5, 300, 2500, NAN, NULL, "burns from here on; not given: does not burn", "ignition-temperature" },
		{ "burning-heat", "J/kg", 0, 1e9, 1e5, 1.5e8, NAN, NULL, "what a kilogram gives when it burns", "heat-of-combustion calorific-value" },
		{ "burning-rate", "kg/(m2 s)", 0, 100, 1e-4, 0.2, NAN, NULL, "what a burning face loses", "mass-loss-rate" },
		{ "char-share", "1", 0, 1, 0, 1, 0.0, NULL, "of its mass that stays as char", "char-yield" },
		{ "ash-share", "1", 0, 1, 0, 1, NAN, NULL, "of its mass that stays when all is burnt", "ash" },
		{ "burning-gain", "1", 0, 100, 1, 4, NAN, NULL, "kg of oxide by kg of a metal that burns to it; above 1: it burns as metals do", NULL },
		{ "oxide-smoke-share", "1", 0, 1, 0, 1, NAN, NULL, "of that oxide that goes off as smoke", NULL },
		{ "soot-share", "1", 0, 1, 0, 0.3, NAN, NULL, "of its mass that goes off as soot", NULL },
		{ "slag-share", "1", 0, 1, 0, 1, NAN, NULL, "of its mass that stays as slag when it melts", NULL },
		{ "flame-color", "#", 0, 0, 0, 0, NAN, NULL, "of its flames", NULL },
		{ "smoke-color", "#", 0, 0, 0, 0, NAN, NULL, "of its smoke", NULL },
	} },
	{ "water", {
		{ "water-capacity", "1", 0, 1000, 0, 60, 0.0, NULL, "kg it holds by kg of it", "absorbency water-content" },
		{ "water-uptake", "kg/(m2 s^1/2)", 0, 1000, 0, 10, 0.0, NULL, "sorptivity: how fast it drinks", "sorptivity" },
		{ "water-angle", "degrees", 0, 180, 0, 170, NAN, NULL, "contact angle of water, advancing", "contact-angle" },
		{ "water-angle-spread", "degrees", 0, 180, 0, 120, NAN, NULL, "advancing less receding angle: what holds a drop", "hysteresis contact-angle-hysteresis" },
		{ "surface-energy-apolar", "J/m2", 0, 10, 0.005, 0.1, 0.03, NULL, "the part of its surface energy that oil feels too", NULL },
		{ "swelling", "1", 0, 100, 0, 5, 0.0, NULL, "volume gained when full of water", NULL },
		{ "corrosion-rate", "m/s", 0, 1, 0, 1e-10, 0.0, NULL, "lost from a face outdoors inland in the first year", "rust-rate" },
		{ "corrosion-rate-sea", "m/s", 0, 1, 0, 1e-9, NAN, "4.5 * corrosion-rate", "the same under sea water", NULL },
		{ "electrode-potential", "V", -5, 5, -1.7, 0.4, NAN, NULL, "in sea water, against calomel; the lower of two is eaten", "galvanic-potential" },
		{ "rot-rate", "1/s", 0, 1, 0, 1e-6, 0.0, NULL, "share of its mass lost when damp, warm and in air", "decay-rate" },
	} },
	{ "coat", {
		{ "fibre-radius", "m", 0, 1, 1e-7, 3e-4, NAN, NULL, "of a hair, or of a barbule of a feather", NULL },
		{ "fibre-count", "1/m2", 0, 1e14, 1e4, 3e9, NAN, NULL, "hairs on a square metre of skin", NULL },
		{ "fibre-length", "m", 0, 1e3, 1e-3, 2, NAN, NULL, "of a hair of it", NULL },
		{ "fibre-spacing", "1", 1, 1e6, 1, 30, NAN, NULL, "from the middle of one to that of the next, by how thick they are", NULL },
		{ "fibre-soaks", "1", 0, 100, 0, 1, NAN, NULL, "kg of water a quite dry kg of the fibre itself takes in when it lies in water", NULL },
		{ "fibre-stiffness", "Pa", 1e-3, 1e14, 1e8, 1e11, NAN, NULL, "Young's modulus of a single one in a room", NULL },
		{ "fibre-stiffness-wet", "Pa", 1e-3, 1e14, 1e8, 1e11, NAN, NULL, "the same in water", NULL },
		{ "water-diffusivity", "m2/s", 0, 1, 1e-16, 1e-9, NAN, NULL, "how fast water moves in the fibre", NULL },
		{ "coat-depth", "m", 0, 1e3, 1e-3, 0.3, NAN, NULL, "how thick it lies on the skin", NULL },
		{ "coat-wet-depth", "1", 0, 1, 0.05, 1, NAN, NULL, "share of that which is left when it is wet", NULL },
		{ "coat-mass", "kg/m2", 0, 1e6, 0.01, 10, NAN, NULL, "of its fibres; else by their number, length and thickness", NULL },
		{ "coat-gap", "m", 0, 1, 1e-6, 1e-2, NAN, NULL, "how wide the weak places are through which water comes first", NULL },
		{ "water-angle-bare", "degrees", 0, 180, 0, 170, NAN, NULL, "contact angle of water when its grease is washed out, advancing", NULL },
		{ "water-angle-bare-spread", "degrees", 0, 180, 0, 120, NAN, NULL, "advancing less receding angle of the same", NULL },
	} },
	{ "burning", {
		{ "bound-water", "1", 0, 10, 0, 10, 0.0, NULL, "kg of water by kg of dry material that its density and its other numbers have in them", NULL },
		{ "bound-water-heat", "J/kg", 0, 1e8, 2.2e6, 4e6, NAN, NULL, "to drive a kilogram of its bound water off, boiling with it", NULL },
		{ "pyrolysis-heat", "J/kg", -1e8, 1e9, -2e6, 5e6, NAN, NULL, "to take a hot kilogram apart into gas and char", NULL },
		{ "pyrolysis-energy", "J/mol", 1, 1e7, 5e4, 5e5, NAN, NULL, "Arrhenius' energy of that", NULL },
		{ "oxide-growth", "m2/s", 0, 1, 0, 1e-6, NAN, NULL, "of the oxide heat makes: half its thickness squared in a second", NULL },
		{ "oxide-refraction", "1", 1, 10, 1.3, 4, NAN, NULL, "refractive index of that oxide", NULL },
		{ "oxide-absorption", "1", 0, 10, 0, 3, NAN, NULL, "its extinction coefficient", NULL },
	} },
	{ "rust", {
		{ "corrosion-slowing", "1", 0.01, 4, 0.2, 1, NAN, NULL, "loss goes with time to that power (ISO 9224)", NULL },
		{ "corrosion-salt-share", "1", 0, 1, 0, 1, NAN, NULL, "of its corrosion-rate that is by salt (ISO 9223)", NULL },
		{ "corrosion-sulphur-power", "1", 0, 5, 0, 2, NAN, NULL, "with sulphur dioxide to that power", NULL },
		{ "corrosion-sulphur-damp", "1", 0, 1, 0, 0.2, NAN, NULL, "and by each % of humidity, as an exponent", NULL },
		{ "corrosion-salt-power", "1", 0, 5, 0, 2, NAN, NULL, "with salt to that power", NULL },
		{ "corrosion-salt-damp", "1", 0, 1, 0, 0.2, NAN, NULL, "and by each % of humidity", NULL },
		{ "corrosion-salt-warm", "1/K", -1, 1, -0.1, 0.2, NAN, NULL, "and by each degree over 10 C", NULL },
		{ "corrosion-cold", "1/K", -1, 1, -0.1, 0.3, NAN, NULL, "the part by sulphur, for each degree up to 10 C", NULL },
		{ "corrosion-hot", "1/K", -1, 1, -0.1, 0.3, NAN, NULL, "and how it falls for each degree over that", NULL },
		{ "pitting-rate", "m/s", 0, 1, 0, 1e-9, NAN, NULL, "how deep the deepest pit is after a year in the warm sea", NULL },
		{ "pitting-point", "K", 1, 1e5, 250, 400, NAN, NULL, "below it there are no pits", "critical-pitting-temperature" },
		{ "pitting-air-share", "1", 0, 1, 0, 1, NAN, NULL, "how much of that salty air makes of it", NULL },
		{ "rust-gain", "1", 0, 100, 1, 4, NAN, NULL, "kg of rust or patina for a kg of metal", NULL },
		{ "rust-washes", "1", 0, 1, 0, 1, NAN, NULL, "share of it that rain takes along", NULL },
		{ "rust-turns", "m", 0, 1, 1e-7, 1e-2, NAN, NULL, "so much metal lost until its rust has the old colour", NULL },
		{ "rust-color", "#", 0, 0, 0, 0, NAN, NULL, "of young rust or patina", "rust-colour patina-color" },
		{ "old-rust-color", "#", 0, 0, 0, 0, NAN, NULL, "of old rust or patina", "old-rust-colour old-patina-color" },
	} },
	{ "years", {
		{ "rot-delay", "s", 0, 1e12, 0, 1e10, NAN, NULL, "damp and warm for so long before rot shows", NULL },
		{ "borer-rate", "1/s", 0, 1, 0, 1e-6, NAN, NULL, "share of it that shipworms eat in the warm sea", NULL },
		{ "sun-dose", "J/m2", 1, 1e15, 1e7, 1e12, NAN, NULL, "sunlight until it stretches half as far", NULL },
		{ "sun-energy", "J/mol", 0, 1e7, 0, 3e5, NAN, NULL, "Arrhenius' energy of that", NULL },
		{ "ageing-life", "s", 1, 1e15, 1e6, 1e12, NAN, NULL, "at 23 C in the air until it stretches half as far", "shelf-life" },
		{ "ageing-energy", "J/mol", 0, 1e7, 2e4, 3e5, NAN, NULL, "Arrhenius' energy of that", NULL },
		{ "fade-dose", "J/m2", 1, 1e15, 1e8, 1e13, NAN, NULL, "sunlight until most of its colour is gone", NULL },
		{ "faded-color", "#", 0, 0, 0, 0, NAN, NULL, "what it fades to", "faded-colour" },
		{ "chalking-rate", "m/s", 0, 1, 0, 1e-10, NAN, NULL, "what a full sun takes off paint or bare wood", NULL },
		{ "creep-rate", "m/s", 0, 1, 0, 1e-9, NAN, NULL, "how fast rust goes under a coat of it from a scratch", NULL },
		{ "rain-loss", "1", 0, 1, 0, 1e-2, NAN, NULL, "metres of it that a metre of clean rain takes", NULL },
		{ "frost-loss", "m", 0, 1, 0, 1e-3, NAN, NULL, "what comes off when it freezes full of water", NULL },
		{ "carbonation-rate", "m", 0, 1, 0, 0.03, NAN, NULL, "how deep air takes the lye out of it in a first year", NULL },
		{ "chloride-diffusivity", "m2/s", 0, 1, 0, 1e-9, NAN, NULL, "how fast salt goes into it", NULL },
	} },
	{ "sound", {
		{ "sound-speed", "m/s", 0, 1e6, 1, 2e4, NAN, "=!sqrt(stiffness / density)", "along a thin bar of it", "speed-of-sound" },
		{ "sound-impedance", "kg/(m2 s)", 0, 1e12, 1, 2e8, NAN, "=!sqrt(stiffness * density)", "what a wave in it meets", "impedance acoustic-impedance" },
		{ "sound-absorption", "1", 0, 1, 0, 1, 0.05, NULL, "share of sound a usual wall or layer of it swallows, at 1 kHz or by frequency", "absorption" },
		{ "sound-scattering", "1", 0, 1, 0, 1, 0.1, NULL, "share it throws back every way", NULL },
	} },
	{ "electricity", {
		{ "resistivity", "ohm m", 0, 1e30, 1e-9, 1e24, NAN, NULL, "electric resistance of a metre cube", "electrical-resistivity" },
		{ "magnetic-permeability", "1", 0, 1e7, 0.99, 1e5, 1.0, NULL, "relative; far above 1: a magnet holds it", "permeability magnetic" },
		{ "working-temperature", "K", 1, 1e5, 300, 1500, NAN, NULL, "round a wire: it lasts 20 years at it", NULL },
		{ "short-circuit-temperature", "K", 1, 1e5, 350, 2000, NAN, NULL, "round a wire: the most that is allowed for 5 seconds", NULL },
	} },
	{ "loose", {
		{ "rest-angle", "degrees", 0, 90, 5, 60, NAN, NULL, "slope of a heap of it", "angle-of-repose" },
		{ "cohesion", "Pa", 0, 1e9, 0, 1e6, NAN, NULL, "what holds its grains together", NULL },
	} }
};

static void
register_builtins (void)
{
	guint g;
	guint i;

	g_atomic_pointer_set (&builder, g_thread_self ());
	for (g = 0; g < G_N_ELEMENTS (table); g++)
		for (i = 0; i < G_N_ELEMENTS (table[g].rows) && table[g].rows[i].name != NULL; i++)
		{
			const Row                       *row = &table[g].rows[i];
			const gchar                     *rule = row->rule;
			g_autoptr(LrgSubstanceProperty)  p = lrg_substance_property_new (row->name, row->unit, row->meaning);
			g_autoptr(GError)                error = NULL;

			g_set_str (&p->group, table[g].group);
			p->aliases = g_strdup (row->aliases);
			if (*row->unit == '\0')
				p->kind = LRG_SUBSTANCE_KIND_TEXT;
			else if (*row->unit == '#')
			{
				p->kind = LRG_SUBSTANCE_KIND_COLOR;
				g_set_str (&p->unit, "");
			}
			else
			{
				p->minimum = row->least;
				p->maximum = row->most;
				p->usual_minimum = row->usual_least;
				p->usual_maximum = row->usual_most;
				p->fallback = row->fallback;
			}
			if (rule != NULL && *rule == '=')
			{
				p->worked_out = TRUE;
				rule++;
			}
			if (rule != NULL && *rule == '!')
			{
				p->exact = TRUE;
				rule++;
			}
			p->rule = g_strdup (rule);
			if (declare (p, FALSE, &error) == 0)
				g_error ("LrgSubstance: %s", error->message);
		}
	g_atomic_pointer_set (&builder, NULL);
}
