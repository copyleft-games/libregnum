/* lrg-life.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Who lives, where, and in which order they are served.  No clock of the computer, no
 * chance but a hash of the seed, and no table is ever walked: the same steps give the same
 * bytes on every machine.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "lrg-life-private.h"

#define STATE_VERSION 1u
#define MOST_EYES     64u
#define BREATHES_OUT  2.0          /* s between two puffs of scent */
#define ROTS          10.0         /* days until a carcass is gone, a guess */

static const gchar *const known_kinds[N_KNOWN_KINDS] = {
	"water", "bed", "shelter", "work", "hunger", "thirst", "cold", "heat"
};

/* What everybody fears unless its species says otherwise. */
static const struct { const gchar *kind; gfloat fear; } dreadful[] = {
	{ "fire", 0.8f }, { "gas", 0.7f }, { "blast", 1.0f }, { "shot", 1.0f }, { "shock", 1.0f }, { "live-wire", 0.0f }, { "deep-water", 0.3f }
};

enum
{
	SIGNAL_ACTION,
	SIGNAL_DIED,
	SIGNAL_BIT,
	SIGNAL_CALLED,
	SIGNAL_TOLD,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void lrg_life_stateful_init (LrgSimStatefulInterface *iface);
static void lrg_life_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgLife, lrg_life, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_life_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_life_saveable_init))
G_DEFINE_QUARK (lrg-life-error-quark, lrg_life_error)

#define DEFINE_ENUM(func, name, ...) \
	GType \
	func (void) \
	{ \
		static gsize type = 0; \
		if (g_once_init_enter (&type)) \
		{ \
			static const GEnumValue values[] = { __VA_ARGS__, { 0, NULL, NULL } }; \
			g_once_init_leave (&type, g_enum_register_static (g_intern_static_string (name), values)); \
		} \
		return type; \
	}
#define V(value, nick) { value, #value, nick }

DEFINE_ENUM (lrg_life_error_get_type, "LrgLifeError",
             V (LRG_LIFE_ERROR_NAME, "name"), V (LRG_LIFE_ERROR_SPECIES, "species"), V (LRG_LIFE_ERROR_VALUE, "value"),
             V (LRG_LIFE_ERROR_FULL, "full"), V (LRG_LIFE_ERROR_STATE, "state"))
DEFINE_ENUM (lrg_life_need_get_type, "LrgLifeNeed",
             V (LRG_LIFE_NEED_FOOD, "food"), V (LRG_LIFE_NEED_WATER, "water"), V (LRG_LIFE_NEED_SLEEP, "sleep"),
             V (LRG_LIFE_NEED_WARMTH, "warmth"), V (LRG_LIFE_NEED_SAFETY, "safety"), V (LRG_LIFE_NEED_COMPANY, "company"),
             V (LRG_LIFE_NEED_DUTY, "duty"))
DEFINE_ENUM (lrg_life_action_get_type, "LrgLifeAction",
             V (LRG_LIFE_ACTION_STAND, "stand"), V (LRG_LIFE_ACTION_WANDER, "wander"), V (LRG_LIFE_ACTION_EAT, "eat"),
             V (LRG_LIFE_ACTION_DRINK, "drink"), V (LRG_LIFE_ACTION_SLEEP, "sleep"), V (LRG_LIFE_ACTION_SHELTER, "shelter"),
             V (LRG_LIFE_ACTION_WATCH, "watch"), V (LRG_LIFE_ACTION_FLEE, "flee"), V (LRG_LIFE_ACTION_HIDE, "hide"),
             V (LRG_LIFE_ACTION_JOIN, "join"), V (LRG_LIFE_ACTION_HUNT, "hunt"), V (LRG_LIFE_ACTION_WORK, "work"),
             V (LRG_LIFE_ACTION_GO, "go"))

GType
lrg_life_sense_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GFlagsValue values[] = {
			V (LRG_LIFE_SENSE_NONE, "none"), V (LRG_LIFE_SENSE_SIGHT, "sight"), V (LRG_LIFE_SENSE_HEARING, "hearing"),
			V (LRG_LIFE_SENSE_SMELL, "smell"), V (LRG_LIFE_SENSE_TOUCH, "touch"), V (LRG_LIFE_SENSE_WORD, "word"), { 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_flags_register_static (g_intern_static_string ("LrgLifeSense"), values));
	}
	return type;
}

/* ==========================================================================
 * Small things that all parts use
 * ========================================================================== */

static gboolean
is_place (const gdouble *p)
{
	return fabs (p[0]) <= 1e7 && fabs (p[1]) <= 1e7 && fabs (p[2]) <= 1e7;
}

/* The same for a saved one: who lives at the border may have gone over it. */
static gboolean
was_place (const gdouble *p)
{
	return fabs (p[0]) <= 2e7 && fabs (p[1]) <= 2e7 && fabs (p[2]) <= 2e7;
}

static void
free_creature (gpointer data)
{
	Creature *c = data;

	g_free (c->name);
	g_free (c);
}

Creature *
_lrg_life_find_creature (LrgLife *self,
                         guint    id)
{
	return g_hash_table_lookup (self->by_id, GUINT_TO_POINTER (id));
}

Place *
_lrg_life_find_place (LrgLife *self,
                      guint    id)
{
	/* numbers only go up along the list */
	guint low = 0;
	guint high = self->places->len;

	while (low < high)
	{
		const guint mid = (low + high) / 2;

		if (LIFE_PLACE (self, mid)->id < id)
			low = mid + 1;
		else
			high = mid;
	}
	return low < self->places->len && LIFE_PLACE (self, low)->id == id ? LIFE_PLACE (self, low) : NULL;
}

/* Worked out when it is asked for, and again after any change of a diet or a fear. */
const Bond *
_lrg_life_get_bond (LrgLife *self,
                    guint    species,
                    guint    kind)
{
	static const Bond none = { 0.0f, FALSE };
	Kind             *is = &g_array_index (self->species, Kind, species);
	const guint       revision = _lrg_species_get_revision ();

	if (is->revision != revision)
	{
		g_array_set_size (is->bonds, 0);
		is->revision = revision;
	}
	while (is->bonds->len < self->kinds->len)
	{
		const gchar  *text = g_ptr_array_index (self->kinds, is->bonds->len);
		const gdouble said = lrg_species_get_fear (is->species, text);
		Bond          bond;
		guint         i;

		bond.fear = 0.0f;
		bond.eats = lrg_species_eats (is->species, text);
		if (said >= 0.0)
			bond.fear = (gfloat) said;
		else
		{
			LrgSpecies *other = lrg_life_get_species (self, text);

			for (i = 0; i < G_N_ELEMENTS (dreadful); i++)
				if (strcmp (dreadful[i].kind, text) == 0)
					bond.fear = dreadful[i].fear;
			/* who is eaten knows it */
			if (other != NULL && other != is->species && lrg_species_eats (other, lrg_species_get_name (is->species)))
				bond.fear = 1.0f;
		}
		g_array_append_val (is->bonds, bond);
	}
	return kind >= 1 && kind <= is->bonds->len ? &g_array_index (is->bonds, Bond, kind - 1) : &none;
}

gdouble
_lrg_life_get_dread (LrgLife        *self,
                     const Creature *c,
                     guint           kind,
                     guint           who)
{
	gdouble fear = (gdouble) _lrg_life_get_bond (self, c->species, kind)->fear;
	guint   i;

	for (i = 0; i < c->n_dreads; i++)
		if (c->dreads[i].kind == kind)
			fear = MAX (fear, c->dreads[i].fear);
	return _lrg_life_mix_fear (self, c, who, fear);
}

gdouble
_lrg_life_chance (LrgLife *self,
                  guint    a,
                  guint64  b,
                  guint    c)
{
	/* splitmix64 */
	guint64 x = ((guint64) self->seed << 32 | a) + b * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15) + (guint64) c * G_GUINT64_CONSTANT (0xd1b54a32d192ed03);

	x = (x ^ (x >> 30)) * G_GUINT64_CONSTANT (0xbf58476d1ce4e5b9);
	x = (x ^ (x >> 27)) * G_GUINT64_CONSTANT (0x94d049bb133111eb);
	x ^= x >> 31;
	return (gdouble) (x >> 11) * (1.0 / 9007199254740992.0);
}

gboolean
_lrg_life_is_between (LrgLife       *self,
                      const gdouble *a,
                      const gdouble *b)
{
	const gdouble far = life_far (a, b);
	gdouble       way[3];
	gdouble       found;
	guint         k;

	if (self->look == NULL || !(far > 0.01))
		return FALSE;
	for (k = 0; k < 3; k++)
		way[k] = (b[k] - a[k]) / far;
	found = self->look (a, way, far, self->look_data);
	return found >= 0.0 && found < far - 1e-6;
}

void
_lrg_life_tell (LrgLife  *self,
                NewsKind  kind,
                guint     id,
                guint     other,
                gdouble   number,
                guint     what)
{
	News news;

	memset (&news, 0, sizeof news);
	news.kind = kind;
	news.id = id;
	news.other = other;
	news.number = number;
	news.what = what;
	g_array_append_val (self->news, news);
}

/* It fears a kind from now on. */
static void
learn (LrgLife  *self,
       Creature *c,
       guint     kind,
       gdouble   fear)
{
	Dread *least = NULL;
	guint  i;

	(void) self;
	for (i = 0; i < c->n_dreads; i++)
	{
		if (c->dreads[i].kind == kind)
		{
			c->dreads[i].fear = MAX (c->dreads[i].fear, fear);
			return;
		}
		if (least == NULL || c->dreads[i].fear < least->fear)
			least = &c->dreads[i];
	}
	if (c->n_dreads < LIFE_DREADS)
		least = &c->dreads[c->n_dreads++];
	least->kind = kind;
	least->fear = fear;
}

void
_lrg_life_lose_health (LrgLife       *self,
                       Creature      *c,
                       gdouble        share,
                       guint          kind,
                       guint          who,
                       const gdouble *from)
{
	if (!c->alive)
		return;
	c->health = CLAMP (c->health - share, 0.0, 1.0);
	if (share > 0.0 && kind > N_KNOWN_KINDS)
	{
		learn (self, c, kind, CLAMP (0.5 + share, 0.0, 1.0));
		_lrg_life_change_opinion (self, c, who, -0.3 - share);
		_lrg_life_perceive (self, c, kind, who, LRG_LIFE_SENSE_TOUCH, from != NULL ? from : c->at, 1.0);
	}
	if (c->health > 0.0)
		return;
	c->alive = FALSE;
	c->pace = 0.0;
	c->place = 0;
	c->target = 0;
	c->on_duty = FALSE;
	c->herd = c->id;
	memset (c->aside, 0, sizeof c->aside);
	c->busy = FALSE;
	c->n_percepts = 0;
	memset (c->velocity, 0, sizeof c->velocity);
	_lrg_life_tell (self, NEWS_DIED, c->id, who, 0.0, kind);
	/* what is left of it */
	if (self->places->len < LRG_LIFE_MOST && self->next_id < G_MAXUINT32)
	{
		const gdouble *numbers = LIFE_NUMBERS (self, c);
		Place          place;

		memset (&place, 0, sizeof place);
		place.id = self->next_id++;
		place.kind = g_array_index (self->species, Kind, c->species).kind;
		memcpy (place.at, c->at, sizeof place.at);
		place.radius = 0.5 * numbers[SPECIES_LENGTH] + 0.5;
		place.amount = LIFE_EDIBLE * numbers[SPECIES_MASS];
		place.most = place.amount;
		place.grows = -place.amount / ROTS;
		place.carcass = TRUE;
		g_array_append_val (self->places, place);
	}
}

/* ==========================================================================
 * What there is
 * ========================================================================== */

static void
sample_wind (const gdouble *point,
             gdouble       *out,
             gpointer       user_data)
{
	lrg_outdoors_sample_wind (LRG_LIFE (user_data)->outdoors, point, 1.0, out);
}

static gdouble
relay_look (const gdouble *from,
            const gdouble *way,
            gdouble        far,
            gpointer       user_data)
{
	LrgLife *self = user_data;

	return self->look != NULL ? self->look (from, way, far, self->look_data) : far;
}

static void on_jumped (LrgWorldClock *clock, gdouble seconds, gpointer user_data);

LrgLife *
lrg_life_new (LrgOutdoors *outdoors)
{
	LrgLife *self;

	g_return_val_if_fail (outdoors == NULL || LRG_IS_OUTDOORS (outdoors), NULL);

	self = g_object_new (LRG_TYPE_LIFE, NULL);
	if (outdoors != NULL)
		self->outdoors = g_object_ref (outdoors);
	else
	{
		g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();

		self->outdoors = lrg_outdoors_new (clock);
	}
	g_signal_connect_object (lrg_outdoors_get_clock (self->outdoors), "jumped", G_CALLBACK (on_jumped), self, G_CONNECT_DEFAULT);
	return self;
}

LrgOutdoors *
lrg_life_get_outdoors (LrgLife *self)
{
	g_return_val_if_fail (LRG_IS_LIFE (self), NULL);
	return self->outdoors;
}

LrgScentField *
lrg_life_get_scent (LrgLife *self)
{
	g_return_val_if_fail (LRG_IS_LIFE (self), NULL);
	return self->scent;
}

void
lrg_life_set_seed (LrgLife *self,
                   guint32  seed)
{
	g_return_if_fail (LRG_IS_LIFE (self));
	self->seed = seed;
}

void
lrg_life_set_look (LrgLife        *self,
                   LrgLookFunc     look,
                   gpointer        user_data,
                   GDestroyNotify  destroy)
{
	GDestroyNotify had;
	gpointer       had_data;

	g_return_if_fail (LRG_IS_LIFE (self));

	had = self->look_destroy;
	had_data = self->look_data;
	self->look = look;
	self->look_data = user_data;
	self->look_destroy = destroy;
	lrg_outdoors_set_look (self->outdoors, look != NULL ? relay_look : NULL, self, NULL);
	lrg_scent_field_set_look (self->scent, look != NULL ? relay_look : NULL, self, NULL);
	if (had != NULL)
		had (had_data);
}

void
lrg_life_set_light (LrgLife          *self,
                    LrgLifeLightFunc  light,
                    gpointer          user_data,
                    GDestroyNotify    destroy)
{
	GDestroyNotify had;
	gpointer       had_data;

	g_return_if_fail (LRG_IS_LIFE (self));

	had = self->light_destroy;
	had_data = self->light_data;
	self->light = light;
	self->light_data = user_data;
	self->light_destroy = destroy;
	if (had != NULL)
		had (had_data);
}

void
lrg_life_set_eyes (LrgLife       *self,
                   const gdouble *points,
                   guint          n_numbers)
{
	g_return_if_fail (LRG_IS_LIFE (self));
	g_return_if_fail (points != NULL || n_numbers == 0);
	g_return_if_fail (n_numbers % 3 == 0 && n_numbers <= MOST_EYES * 3);

	g_array_set_size (self->eyes, 0);
	if (n_numbers > 0)
		g_array_append_vals (self->eyes, points, n_numbers);
}

guint
lrg_life_find_kind (LrgLife     *self,
                    const gchar *kind)
{
	guint id;

	g_return_val_if_fail (LRG_IS_LIFE (self), 0);
	g_return_val_if_fail (kind != NULL && *kind != '\0', 0);

	id = GPOINTER_TO_UINT (g_hash_table_lookup (self->kind_ids, kind));
	if (id == 0)
	{
		gchar *text = g_strdup (kind);

		g_ptr_array_add (self->kinds, text);
		id = self->kinds->len;
		g_hash_table_insert (self->kind_ids, text, GUINT_TO_POINTER (id));
	}
	return id;
}

static gint
find_species (LrgLife     *self,
              const gchar *name)
{
	guint i;

	for (i = 0; i < self->species->len; i++)
		if (strcmp (lrg_species_get_name (g_array_index (self->species, Kind, i).species), name) == 0)
			return (gint) i;
	return -1;
}

gboolean
lrg_life_add_species (LrgLife     *self,
                      LrgSpecies  *species,
                      GError     **error)
{
	const gchar *name;
	Kind         kind;
	gint         had;
	guint        i;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);
	g_return_val_if_fail (LRG_IS_SPECIES (species), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	name = lrg_species_get_name (species);
	had = find_species (self, name);
	if (had >= 0 && g_array_index (self->species, Kind, had).species == species)
		return TRUE;
	for (i = 0; had < 0 && i < N_KNOWN_KINDS; i++)
		if (strcmp (known_kinds[i], name) == 0)
			had = 0;
	if (had >= 0)
	{
		g_set_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_NAME, "there is another \"%s\"", name);
		return FALSE;
	}
	memset (&kind, 0, sizeof kind);
	kind.species = g_object_ref (species);
	kind.kind = lrg_life_find_kind (self, name);
	kind.bonds = g_array_new (FALSE, FALSE, sizeof (Bond));
	g_array_append_val (self->species, kind);
	/* the others may be eaten by it */
	for (i = 0; i < self->species->len; i++)
		g_array_set_size (g_array_index (self->species, Kind, i).bonds, 0);
	return TRUE;
}

LrgSpecies *
lrg_life_get_species (LrgLife     *self,
                      const gchar *name)
{
	gint i;

	g_return_val_if_fail (LRG_IS_LIFE (self), NULL);
	g_return_val_if_fail (name != NULL, NULL);

	i = find_species (self, name);
	return i >= 0 ? g_array_index (self->species, Kind, i).species : NULL;
}

guint
lrg_life_add (LrgLife        *self,
              const gchar    *species,
              const gchar    *name,
              const gdouble  *position,
              GError        **error)
{
	LrgWarmBody body;
	Creature   *c;
	gdouble     around;
	gint        is;

	g_return_val_if_fail (LRG_IS_LIFE (self), 0);
	g_return_val_if_fail (species != NULL && position != NULL, 0);
	g_return_val_if_fail (error == NULL || *error == NULL, 0);

	is = find_species (self, species);
	if (is < 0)
	{
		g_set_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_SPECIES, "there is no species \"%s\"", species);
		return 0;
	}
	if (name != NULL && (*name == '\0' || lrg_life_find (self, name) != 0))
	{
		g_set_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_NAME, "\"%s\" is taken, or no name", name);
		return 0;
	}
	if (!is_place (position))
	{
		g_set_error_literal (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_VALUE, "that is nowhere");
		return 0;
	}
	if (self->creatures->len >= LRG_LIFE_MOST || self->next_id == G_MAXUINT32)
	{
		g_set_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_FULL, "there are %u already", self->creatures->len);
		return 0;
	}
	c = g_new0 (Creature, 1);
	c->id = self->next_id++;
	c->herd = c->id;
	c->species = (guint32) is;
	c->name = g_strdup (name);
	c->alive = TRUE;
	memcpy (c->at, position, sizeof c->at);
	memcpy (c->told_at, position, sizeof c->told_at);
	memcpy (c->home, position, sizeof c->home);
	memcpy (c->goal, position, sizeof c->goal);
	around = 2.0 * LRG_DET_PI * _lrg_life_chance (self, c->id, 0, 6);
	c->heading[0] = lrg_det_cos (around);
	c->heading[2] = lrg_det_sin (around);
	_lrg_species_get_warm_body (g_array_index (self->species, Kind, is).species, &body);
	lrg_warmth_init (&c->warmth, &body);
	lrg_conditions_init (&c->there);
	/* not all are hungry at the same hour */
	c->unfed = 0.5 * LIFE_NUMBERS (self, c)[SPECIES_HUNGRY] * _lrg_life_chance (self, c->id, 0, 7);
	c->undrunk = 0.5 * LIFE_NUMBERS (self, c)[SPECIES_THIRSTY] * _lrg_life_chance (self, c->id, 0, 8);
	c->sleepless = 0.3 * LIFE_NUMBERS (self, c)[SPECIES_SLEEPS] * _lrg_life_chance (self, c->id, 0, 9);
	c->health = 1.0;
	c->breath = 1.0;
	c->busy = TRUE;
	c->bit = 1e6;
	g_ptr_array_add (self->creatures, c);
	g_hash_table_insert (self->by_id, GUINT_TO_POINTER (c->id), c);
	return c->id;
}

/* Its place among those that are away, or -1. */
static gint
find_away (LrgLife *self,
           guint    id)
{
	guint i;

	for (i = 0; i < self->away->len; i++)
		if (LIFE_AWAY (self, i)->id == id)
			return (gint) i;
	return -1;
}

/* Takes one out of the sight of the others; @for_ever: and out of their minds.  The
 * list still holds it. */
static void
leave (LrgLife *self,
       guint    id,
       gboolean for_ever)
{
	guint i;

	lrg_scent_field_forget (self->scent, id);
	g_hash_table_remove (self->by_id, GUINT_TO_POINTER (id));
	for (i = 0; i < self->creatures->len; i++)
	{
		Creature *other = LIFE_CREATURE (self, i);
		guint     k;
		guint     n = 0;

		if (other->target == id)
			other->target = 0;
		for (k = 0; k < other->n_percepts; k++)
			if (other->percepts[k].who != id)
				other->percepts[n++] = other->percepts[k];
		other->n_percepts = n;
		if (for_ever)
			_lrg_life_forget_who (other, id);
	}
	for (i = 0; for_ever && i < self->away->len; i++)
		_lrg_life_forget_who (LIFE_AWAY (self, i), id);
}

gboolean
lrg_life_remove (LrgLife *self,
                 guint    id)
{
	Creature *c;
	gint      away;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);

	c = _lrg_life_find_creature (self, id);
	away = c == NULL ? find_away (self, id) : -1;
	if (c == NULL && away < 0)
		return FALSE;
	if (c != NULL)
		g_ptr_array_remove (self->creatures, c);
	else
		g_ptr_array_remove_index (self->away, (guint) away);
	leave (self, id, TRUE);
	return TRUE;
}

/* Puts one into a list that is in the order of the numbers. */
static void
file (GPtrArray *list,
      Creature  *c)
{
	guint at = list->len;

	while (at > 0 && ((Creature *) g_ptr_array_index (list, at - 1))->id > c->id)
		at--;
	g_ptr_array_insert (list, (gint) at, c);
}

gboolean
lrg_life_send_away (LrgLife *self,
                    guint    id)
{
	Creature *c;
	guint     at;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);

	c = _lrg_life_find_creature (self, id);
	if (c == NULL || !c->alive || self->away->len >= G_MAXUINT16)
		return FALSE;
	if (!g_ptr_array_find (self->creatures, c, &at))
		return FALSE;
	file (self->away, g_ptr_array_steal_index (self->creatures, at));
	leave (self, id, FALSE);
	c->left = lrg_world_clock_get_ticks (lrg_outdoors_get_clock (self->outdoors));
	c->n_percepts = 0;
	c->target = 0;
	c->place = 0;
	c->busy = FALSE;
	c->on_duty = FALSE;
	c->sent = FALSE;
	c->guided = FALSE;
	c->pace = 0.0;
	c->herd = c->id;
	c->action = LRG_LIFE_ACTION_STAND;
	memset (c->velocity, 0, sizeof c->velocity);
	memset (c->aside, 0, sizeof c->aside);
	return TRUE;
}

/* What it found shut it tries again after its time, wherever it was meanwhile. */
static void
open_again (Creature *c,
            gdouble   hours)
{
	guint k;

	for (k = 0; k < LIFE_SHUT; k++)
	{
		c->shut_for[k] = MAX (c->shut_for[k] - hours, 0.0);
		if (!(c->shut_for[k] > 0.0))
			c->shut[k] = 0;
	}
}

gboolean
lrg_life_call_back (LrgLife       *self,
                    guint          id,
                    const gdouble *position)
{
	const gdouble *numbers;
	LrgWarmBody    body;
	Creature      *c;
	gdouble        hours;
	gint           at;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);
	g_return_val_if_fail (position != NULL, FALSE);

	at = find_away (self, id);
	if (at < 0 || !is_place (position) || self->creatures->len >= LRG_LIFE_MOST)
		return FALSE;
	c = g_ptr_array_steal_index (self->away, (guint) at);
	file (self->creatures, c);
	g_hash_table_insert (self->by_id, GUINT_TO_POINTER (id), c);
	hours = MAX ((gdouble) (lrg_world_clock_get_ticks (lrg_outdoors_get_clock (self->outdoors)) - c->left) / 3.6e9, 0.0);
	c->left = 0;
	_lrg_life_fade (self, c, hours);
	/* it has looked after itself; its wounds have not healed for that */
	numbers = LIFE_NUMBERS (self, c);
	c->unfed = MIN (c->unfed + hours, 0.5 * numbers[SPECIES_HUNGRY]);
	c->undrunk = MIN (c->undrunk + hours, 0.5 * numbers[SPECIES_THIRSTY]);
	c->sleepless = MIN (c->sleepless + hours, 0.3 * numbers[SPECIES_SLEEPS]);
	open_again (c, hours);
	c->breath = 1.0;
	c->winded = FALSE;
	c->waited = 0.0;
	c->lived = 0.0;
	c->thoughts = 0;
	_lrg_species_get_warm_body (g_array_index (self->species, Kind, c->species).species, &body);
	lrg_warmth_init (&c->warmth, &body);
	lrg_conditions_init (&c->there);
	memcpy (c->at, position, sizeof c->at);
	memcpy (c->told_at, position, sizeof c->told_at);
	memcpy (c->home, position, sizeof c->home);
	memcpy (c->goal, position, sizeof c->goal);
	return TRUE;
}

gboolean
lrg_life_is_away (LrgLife *self,
                  guint    id)
{
	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);

	return find_away (self, id) >= 0;
}

guint
lrg_life_find (LrgLife     *self,
               const gchar *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_LIFE (self), 0);
	g_return_val_if_fail (name != NULL, 0);

	for (i = 0; i < self->creatures->len; i++)
		if (g_strcmp0 (LIFE_CREATURE (self, i)->name, name) == 0)
			return LIFE_CREATURE (self, i)->id;
	for (i = 0; i < self->away->len; i++)
		if (g_strcmp0 (LIFE_AWAY (self, i)->name, name) == 0)
			return LIFE_AWAY (self, i)->id;
	return 0;
}

GArray *
lrg_life_list (LrgLife *self)
{
	GArray *out;
	guint   i;

	g_return_val_if_fail (LRG_IS_LIFE (self), NULL);

	out = g_array_new (FALSE, FALSE, sizeof (guint));
	for (i = 0; i < self->creatures->len; i++)
		g_array_append_val (out, LIFE_CREATURE (self, i)->id);
	return out;
}

guint
lrg_life_count (LrgLife     *self,
                const gchar *species)
{
	gint  is;
	guint n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_LIFE (self), 0);

	is = species != NULL ? find_species (self, species) : 0;
	if (is < 0)
		return 0;
	for (i = 0; i < self->creatures->len; i++)
		if (LIFE_CREATURE (self, i)->alive && (species == NULL || LIFE_CREATURE (self, i)->species == (guint32) is))
			n++;
	return n;
}

GArray *
lrg_life_list_herd (LrgLife *self,
                    guint    id)
{
	GArray         *out;
	const Creature *c;
	guint           i;

	g_return_val_if_fail (LRG_IS_LIFE (self), NULL);

	out = g_array_new (FALSE, FALSE, sizeof (guint));
	c = _lrg_life_find_creature (self, id);
	for (i = 0; c != NULL && c->alive && i < self->creatures->len; i++)
		if (LIFE_CREATURE (self, i)->alive && LIFE_CREATURE (self, i)->herd == c->herd)
			g_array_append_val (out, LIFE_CREATURE (self, i)->id);
	return out;
}

gboolean
lrg_life_read (LrgLife        *self,
               guint           id,
               LrgLifeReading *out)
{
	const Creature *c;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	c = _lrg_life_find_creature (self, id);
	if (c == NULL)
		return FALSE;
	memset (out, 0, sizeof *out);
	out->species = lrg_species_get_name (g_array_index (self->species, Kind, c->species).species);
	out->name = c->name;
	memcpy (out->position, c->at, sizeof out->position);
	memcpy (out->velocity, c->velocity, sizeof out->velocity);
	memcpy (out->heading, c->heading, sizeof out->heading);
	memcpy (out->needs, c->needs, sizeof out->needs);
	out->need = c->need;
	out->action = c->action;
	out->busy = c->busy;
	memcpy (out->goal, c->goal, sizeof out->goal);
	out->pace = c->pace;
	out->target = c->target;
	out->place = c->place;
	out->herd = c->herd;
	out->routine = c->routine != 0 ? lrg_routine_get_name (g_ptr_array_index (self->routines, c->routine - 1)) : NULL;
	out->task = c->on_duty ? g_ptr_array_index (self->kinds, c->task - 1) : NULL;
	out->alive = c->alive;
	out->health = c->health;
	out->breath = c->breath;
	out->unfed = c->unfed;
	out->undrunk = c->undrunk;
	out->warmth = c->warmth;
	out->there = c->there;
	return TRUE;
}

gboolean
lrg_life_put (LrgLife       *self,
              guint          id,
              const gdouble *position,
              const gdouble *velocity,
              const gdouble *heading)
{
	Creature     *c;
	const gdouble *way;
	gdouble       far;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);
	g_return_val_if_fail (position != NULL, FALSE);

	/* whom somebody here moves he need not be told of */
	if (self->told && is_place (position))
		_lrg_life_show (self, id);
	c = _lrg_life_find_creature (self, id);
	if (c == NULL || !is_place (position) || (velocity != NULL && !is_place (velocity)) || (heading != NULL && !is_place (heading)))
		return FALSE;
	c->guided = TRUE;
	memcpy (c->at, position, sizeof c->at);
	memcpy (c->told_at, position, sizeof c->told_at);
	if (velocity != NULL)
		memcpy (c->velocity, velocity, sizeof c->velocity);
	else
		memset (c->velocity, 0, sizeof c->velocity);
	way = heading != NULL ? heading : c->velocity;
	far = sqrt (way[0] * way[0] + way[2] * way[2]);
	if (far > (heading != NULL ? 1e-6 : 0.05))
	{
		c->heading[0] = way[0] / far;
		c->heading[2] = way[2] / far;
	}
	return TRUE;
}

void
_lrg_life_set_level (LrgLife *self,
                     guint    id,
                     gdouble  y)
{
	Creature *c = _lrg_life_find_creature (self, id);

	if (c != NULL && fabs (y) <= 1e7)
		c->at[1] = y;
}

void
_lrg_life_set_heading (LrgLife       *self,
                       guint          id,
                       const gdouble *heading)
{
	Creature *c = _lrg_life_find_creature (self, id);

	if (c != NULL)
		memcpy (c->heading, heading, sizeof c->heading);
}

void
_lrg_life_set_guided (LrgLife  *self,
                      guint     id,
                      gboolean  guided)
{
	Creature *c = _lrg_life_find_creature (self, id);

	if (c != NULL)
		c->guided = guided;
}

void
lrg_life_set_water (LrgLife *self,
                    guint    id,
                    gdouble  share)
{
	Creature *c;

	g_return_if_fail (LRG_IS_LIFE (self));
	g_return_if_fail (share >= 0.0 && share <= 1.0);

	c = _lrg_life_find_creature (self, id);
	if (c != NULL)
		c->water = share;
}

gboolean
lrg_life_set_need (LrgLife     *self,
                   guint        id,
                   LrgLifeNeed  need,
                   gdouble      hours)
{
	Creature *c;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);

	c = _lrg_life_find_creature (self, id);
	if (c == NULL || self->told || !(hours >= 0.0 && hours <= 1e6))
		return FALSE;
	if (need == LRG_LIFE_NEED_FOOD)
		c->unfed = hours;
	else if (need == LRG_LIFE_NEED_WATER)
		c->undrunk = hours;
	else if (need == LRG_LIFE_NEED_SLEEP)
		c->sleepless = hours;
	else
		return FALSE;
	return TRUE;
}

gboolean
lrg_life_hurt (LrgLife       *self,
               guint          id,
               gdouble        share,
               const gchar   *kind,
               guint          who,
               const gdouble *from)
{
	Creature *c;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);
	g_return_val_if_fail (isfinite (share), FALSE);
	g_return_val_if_fail (from == NULL || is_place (from), FALSE);

	c = _lrg_life_find_creature (self, id);
	if (c == NULL || !c->alive)
		return FALSE;
	/* a guest cannot hurt anybody */
	if (self->told)
		return TRUE;
	_lrg_life_lose_health (self, c, share, kind != NULL && *kind != '\0' ? lrg_life_find_kind (self, kind) : 0, who, from);
	return c->alive;
}

gboolean
lrg_life_send (LrgLife       *self,
               guint          id,
               const gdouble *goal,
               gdouble        pace)
{
	Creature *c;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);

	c = _lrg_life_find_creature (self, id);
	if (c == NULL || self->told || !c->alive || !(pace >= 0.0 && pace <= 1000.0) || (goal != NULL && !is_place (goal)))
		return FALSE;
	c->sent = goal != NULL;
	c->sent_pace = pace > 0.0 ? pace : LIFE_NUMBERS (self, c)[SPECIES_WALK];
	if (goal != NULL)
		memcpy (c->sent_to, goal, sizeof c->sent_to);
	return TRUE;
}

guint
lrg_life_get_percepts (LrgLife        *self,
                       guint           id,
                       LrgLifePercept *out,
                       guint           most)
{
	const Creature *c;
	guint           order[LIFE_PERCEPTS];
	guint           i;
	guint           k;

	g_return_val_if_fail (LRG_IS_LIFE (self), 0);
	g_return_val_if_fail (out != NULL || most == 0, 0);

	c = _lrg_life_find_creature (self, id);
	if (c == NULL)
		return 0;
	/* the most feared first, then the surest, then as they came */
	for (i = 0; i < c->n_percepts; i++)
	{
		for (k = i; k > 0; k--)
		{
			const LifePercept *a = &c->percepts[order[k - 1]];
			const LifePercept *b = &c->percepts[i];

			if (a->fear > b->fear || (a->fear == b->fear && a->certainty >= b->certainty))
				break;
			order[k] = order[k - 1];
		}
		order[k] = i;
	}
	for (i = 0; i < c->n_percepts && i < most; i++)
	{
		const LifePercept *p = &c->percepts[order[i]];

		memset (&out[i], 0, sizeof out[i]);
		out[i].who = p->who;
		out[i].kind = g_ptr_array_index (self->kinds, p->kind - 1);
		out[i].how = p->how;
		memcpy (out[i].position, p->at, sizeof out[i].position);
		out[i].certainty = p->certainty;
		out[i].fear = p->fear;
		out[i].age = p->age;
	}
	return c->n_percepts;
}

static void
add_moment (LrgLife       *self,
            const gchar   *kind,
            guint          who,
            const gdouble *position,
            gdouble        loudness,
            gdouble        size)
{
	Moment moment;

	/* more than anybody can tell apart in a step */
	if (self->moments->len >= 256)
		return;
	memset (&moment, 0, sizeof moment);
	moment.kind = lrg_life_find_kind (self, kind);
	moment.who = who;
	memcpy (moment.at, position, sizeof moment.at);
	moment.loudness = loudness;
	moment.size = size;
	g_array_append_val (self->moments, moment);
}

void
lrg_life_make_noise (LrgLife       *self,
                     const gchar   *kind,
                     guint          who,
                     const gdouble *position,
                     gdouble        loudness)
{
	g_return_if_fail (LRG_IS_LIFE (self));
	g_return_if_fail (kind != NULL && *kind != '\0');
	g_return_if_fail (position != NULL && is_place (position));
	g_return_if_fail (fabs (loudness) <= 1e6);

	add_moment (self, kind, who, position, loudness, 0.0);
}

void
lrg_life_show (LrgLife       *self,
               const gchar   *kind,
               const gdouble *position,
               gdouble        size)
{
	g_return_if_fail (LRG_IS_LIFE (self));
	g_return_if_fail (kind != NULL && *kind != '\0');
	g_return_if_fail (position != NULL && is_place (position));
	g_return_if_fail (size > 0.0 && size <= 1e6);

	add_moment (self, kind, 0, position, 0.0, size);
}

static Thing *
find_thing (LrgLife *self,
            guint    id)
{
	guint i;

	for (i = 0; i < self->things->len; i++)
		if (LIFE_THING (self, i)->id == id)
			return LIFE_THING (self, i);
	return NULL;
}

guint
lrg_life_set_thing (LrgLife       *self,
                    guint          id,
                    const gchar   *kind,
                    const gdouble *position,
                    gdouble        size,
                    gdouble        loudness,
                    gdouble        scent)
{
	Thing *thing;
	Thing  now;

	g_return_val_if_fail (LRG_IS_LIFE (self), 0);
	g_return_val_if_fail (kind != NULL && position != NULL, 0);

	if (*kind == '\0' || !is_place (position) || !(size > 0.0 && size <= 1e6) || !(loudness >= 0.0 && loudness <= 300.0) || !(scent >= 0.0 && scent <= 1e6))
		return 0;
	thing = id != 0 ? find_thing (self, id) : NULL;
	if ((id != 0 && thing == NULL) || (id == 0 && (self->things->len >= LRG_LIFE_MOST || self->next_id == G_MAXUINT32)))
		return 0;
	memset (&now, 0, sizeof now);
	now.id = id != 0 ? id : self->next_id++;
	now.kind = lrg_life_find_kind (self, kind);
	memcpy (now.at, position, sizeof now.at);
	now.size = size;
	now.loudness = loudness;
	now.scent = scent;
	if (thing != NULL)
		*thing = now;
	else
		g_array_append_val (self->things, now);
	return now.id;
}

gboolean
lrg_life_remove_thing (LrgLife *self,
                       guint    id)
{
	Thing *thing;
	guint  i;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);

	thing = find_thing (self, id);
	if (thing == NULL)
		return FALSE;
	g_array_remove_index (self->things, (guint) (thing - LIFE_THING (self, 0)));
	for (i = 0; i < self->creatures->len; i++)
		_lrg_life_forget_who (LIFE_CREATURE (self, i), id);
	return TRUE;
}

/* ==========================================================================
 * Places
 * ========================================================================== */

void
lrg_life_place_init (LrgLifePlace  *self,
                     const gchar   *kind,
                     const gdouble *position)
{
	g_return_if_fail (self != NULL && position != NULL);

	memset (self, 0, sizeof *self);
	self->kind = kind;
	memcpy (self->position, position, sizeof self->position);
	self->radius = 2.0;
	self->amount = -1.0;
	self->most = -1.0;
}

guint
lrg_life_add_place (LrgLife             *self,
                    const LrgLifePlace  *place,
                    GError             **error)
{
	Place now;

	g_return_val_if_fail (LRG_IS_LIFE (self), 0);
	g_return_val_if_fail (place != NULL, 0);
	g_return_val_if_fail (error == NULL || *error == NULL, 0);

	if (place->kind == NULL || *place->kind == '\0' || !is_place (place->position) || !(place->radius > 0.0 && place->radius <= 1e6) ||
	    !(place->amount <= 1e12) || (place->amount >= 0.0 && !(place->most >= place->amount && place->most <= 1e12)) || !(fabs (place->grows) <= 1e12) ||
	    (place->owner != NULL && *place->owner == '\0') || (place->name != NULL && *place->name == '\0'))
	{
		g_set_error_literal (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_VALUE, "there can be no such place");
		return 0;
	}
	if (self->places->len >= LRG_LIFE_MOST || self->next_id == G_MAXUINT32)
	{
		g_set_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_FULL, "there are %u places already", self->places->len);
		return 0;
	}
	memset (&now, 0, sizeof now);
	now.id = self->next_id++;
	now.kind = lrg_life_find_kind (self, place->kind);
	now.owner = place->owner != NULL ? lrg_life_find_kind (self, place->owner) : 0;
	now.name = place->name != NULL ? lrg_life_find_kind (self, place->name) : 0;
	now.seats = place->seats;
	memcpy (now.at, place->position, sizeof now.at);
	now.radius = place->radius;
	now.amount = place->amount >= 0.0 ? place->amount : -1.0;
	now.most = place->amount >= 0.0 ? place->most : -1.0;
	now.grows = place->amount >= 0.0 ? place->grows : 0.0;
	g_array_append_val (self->places, now);
	return now.id;
}

static void
drop_place (LrgLife *self,
            guint    index)
{
	const guint id = LIFE_PLACE (self, index)->id;
	guint       i;

	g_array_remove_index (self->places, index);
	for (i = 0; i < self->creatures->len; i++)
	{
		if (LIFE_CREATURE (self, i)->place == id)
		{
			LIFE_CREATURE (self, i)->place = 0;
			LIFE_CREATURE (self, i)->busy = FALSE;
		}
		_lrg_life_forget_place (LIFE_CREATURE (self, i), id);
	}
}

gboolean
lrg_life_remove_place (LrgLife *self,
                       guint    id)
{
	Place *place;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);

	place = _lrg_life_find_place (self, id);
	if (place == NULL)
		return FALSE;
	drop_place (self, (guint) (place - LIFE_PLACE (self, 0)));
	return TRUE;
}

guint
lrg_life_find_place (LrgLife     *self,
                     const gchar *name)
{
	guint kind;
	guint i;

	g_return_val_if_fail (LRG_IS_LIFE (self), 0);
	g_return_val_if_fail (name != NULL, 0);

	kind = GPOINTER_TO_UINT (g_hash_table_lookup (self->kind_ids, name));
	for (i = 0; kind != 0 && i < self->places->len; i++)
		if (LIFE_PLACE (self, i)->name == kind)
			return LIFE_PLACE (self, i)->id;
	return 0;
}

gboolean
lrg_life_move_place (LrgLife       *self,
                     guint          id,
                     const gdouble *position)
{
	Place *place;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);
	g_return_val_if_fail (position != NULL, FALSE);

	place = _lrg_life_find_place (self, id);
	if (place == NULL || !is_place (position))
		return FALSE;
	memcpy (place->at, position, sizeof place->at);
	return TRUE;
}

guint
_lrg_life_count_busy (LrgLife *self,
                      guint    place)
{
	guint n = 0;
	guint i;

	for (i = 0; place != 0 && i < self->creatures->len; i++)
		n += LIFE_CREATURE (self, i)->place == place && LIFE_CREATURE (self, i)->busy && LIFE_CREATURE (self, i)->alive ? 1 : 0;
	return n;
}

void
_lrg_life_hold (LrgLife  *self,
                guint     id,
                gdouble   seconds,
                gboolean  locked)
{
	Creature *c = _lrg_life_find_creature (self, id);

	if (c == NULL)
		return;
	c->held = seconds;
	if (!locked)
		return;
	/* it tries again in an hour, or goes elsewhere */
	if (c->place != 0)
		(void) lrg_life_refuse_place (self, id, c->place, 1.0);
	else if (c->action == LRG_LIFE_ACTION_WANDER)
		memcpy (c->goal, c->at, sizeof c->goal);
}

gboolean
lrg_life_refuse_place (LrgLife *self,
                       guint    id,
                       guint    place,
                       gdouble  hours)
{
	Creature *c;
	guint     at = 0;
	guint     k;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);

	c = _lrg_life_find_creature (self, id);
	if (c == NULL || _lrg_life_find_place (self, place) == NULL || !(hours > 0.0 && hours < 1e6))
		return FALSE;
	/* the one it has already, or the one that is over first */
	for (k = 1; k < LIFE_SHUT; k++)
		if (c->shut[at] != place && (c->shut[k] == place || c->shut_for[k] < c->shut_for[at]))
			at = k;
	c->shut[at] = place;
	c->shut_for[at] = hours;
	if (c->place == place)
	{
		c->place = 0;
		c->busy = FALSE;
		c->pace = 0.0;
	}
	return TRUE;
}

gboolean
lrg_life_add_routine (LrgLife     *self,
                      LrgRoutine  *routine,
                      GError     **error)
{
	guint i;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);
	g_return_val_if_fail (LRG_IS_ROUTINE (routine), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	for (i = 0; i < self->routines->len; i++)
	{
		if (g_ptr_array_index (self->routines, i) == (gpointer) routine)
			return TRUE;
		if (strcmp (lrg_routine_get_name (g_ptr_array_index (self->routines, i)), lrg_routine_get_name (routine)) == 0)
		{
			g_set_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_NAME, "there is another routine \"%s\"", lrg_routine_get_name (routine));
			return FALSE;
		}
	}
	g_ptr_array_add (self->routines, g_object_ref (routine));
	return TRUE;
}

gboolean
lrg_life_set_routine (LrgLife     *self,
                      guint        id,
                      const gchar *routine)
{
	Creature *c;
	guint     i;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);

	c = _lrg_life_find_creature (self, id);
	if (c == NULL)
		return FALSE;
	for (i = 0; routine != NULL && i < self->routines->len; i++)
		if (strcmp (lrg_routine_get_name (g_ptr_array_index (self->routines, i)), routine) == 0)
			break;
	if (routine != NULL && i == self->routines->len)
		return FALSE;
	c->routine = routine != NULL ? i + 1 : 0;
	c->on_duty = FALSE;
	c->due = FALSE;
	c->task = 0;
	return TRUE;
}

gboolean
lrg_life_get_place (LrgLife      *self,
                    guint         id,
                    LrgLifePlace *out)
{
	const Place *place;

	g_return_val_if_fail (LRG_IS_LIFE (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	place = _lrg_life_find_place (self, id);
	if (place == NULL)
		return FALSE;
	memset (out, 0, sizeof *out);
	out->kind = g_ptr_array_index (self->kinds, place->kind - 1);
	memcpy (out->position, place->at, sizeof out->position);
	out->radius = place->radius;
	out->seats = place->seats;
	out->amount = place->amount;
	out->most = place->most;
	out->grows = place->grows;
	out->name = place->name != 0 ? g_ptr_array_index (self->kinds, place->name - 1) : NULL;
	out->owner = place->owner != 0 ? g_ptr_array_index (self->kinds, place->owner - 1) : NULL;
	return TRUE;
}

GArray *
lrg_life_list_places (LrgLife *self)
{
	GArray *out;
	guint   i;

	g_return_val_if_fail (LRG_IS_LIFE (self), NULL);

	out = g_array_new (FALSE, FALSE, sizeof (guint));
	for (i = 0; i < self->places->len; i++)
		g_array_append_val (out, LIFE_PLACE (self, i)->id);
	return out;
}

guint
lrg_life_count_users (LrgLife *self,
                      guint    id)
{
	guint n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_LIFE (self), 0);

	for (i = 0; id != 0 && i < self->creatures->len; i++)
		if (LIFE_CREATURE (self, i)->alive && LIFE_CREATURE (self, i)->place == id)
			n++;
	return n;
}

/* ==========================================================================
 * The step
 * ========================================================================== */

/* How long until it thinks again, s. */
static gdouble
find_turn (LrgLife        *self,
           const Creature *c)
{
	gdouble nearest = G_MAXDOUBLE;
	guint   i;

	if (self->eyes->len == 0)
		return 0.25;
	for (i = 0; i + 2 < self->eyes->len; i += 3)
		nearest = MIN (nearest, life_far (c->at, &g_array_index (self->eyes, gdouble, i)));
	return nearest <= 100.0 ? 0.25 : nearest <= 400.0 ? 1.0 : 4.0;
}

static void
step_scent (LrgLife *self,
            gdouble  dt,
            gdouble  aged)
{
	gdouble rain = 0.0;
	guint   i;

	self->scent_waited += dt;
	self->scent_aged += aged;
	if (self->scent_waited < BREATHES_OUT)
		return;
	/* what falls on whoever is the wettest: a roof over the first one is no dry day */
	for (i = 0; i < self->creatures->len; i++)
	{
		const Creature *c = LIFE_CREATURE (self, i);
		const gdouble  *numbers = LIFE_NUMBERS (self, c);

		rain = MAX (rain, c->there.rain);
		if (c->alive && numbers[SPECIES_SCENT] > 0.0)
			lrg_scent_field_emit (self->scent, g_array_index (self->species, Kind, c->species).kind, c->id, c->at, 0.5 * numbers[SPECIES_HEIGHT],
			                      numbers[SPECIES_SCENT] * self->scent_waited);
	}
	for (i = 0; i < self->things->len; i++)
	{
		const Thing *thing = LIFE_THING (self, i);

		if (thing->scent > 0.0)
			lrg_scent_field_emit (self->scent, thing->kind, thing->id, thing->at, 0.5, thing->scent * self->scent_waited);
	}
	lrg_scent_field_step (self->scent, rain, self->scent_waited, self->scent_aged);
	self->scent_waited = 0.0;
	self->scent_aged = 0.0;
}

static void
step_places (LrgLife *self,
             gdouble  aged)
{
	guint i;

	for (i = 0; i < self->places->len;)
	{
		Place *place = LIFE_PLACE (self, i);

		if (place->grows != 0.0)
			place->amount = CLAMP (place->amount + place->grows * aged / 86400.0, 0.0, place->most);
		if (place->carcass && place->amount <= 0.0)
			drop_place (self, i);
		else
			i++;
	}
}

/* The clock was put ahead: a night slept through.  Things grow and memories fade by all of
 * it.  Creatures have looked after themselves meanwhile, as those that were away do; one that
 * was hungry before still is. */
static void
on_jumped (LrgWorldClock *clock,
           gdouble        seconds,
           gpointer       user_data)
{
	LrgLife      *self = user_data;
	const gdouble hours = seconds / 3600.0;
	guint         i;

	(void) clock;
	if (!(seconds > 0.0))
		return;
	step_places (self, seconds);
	self->scent_aged += seconds;
	for (i = 0; i < self->creatures->len; i++)
	{
		Creature      *c = LIFE_CREATURE (self, i);
		const gdouble *numbers = LIFE_NUMBERS (self, c);

		if (!c->alive)
			continue;
		_lrg_life_fade (self, c, hours);
		open_again (c, hours);
		/* nobody runs all night from what it saw in the evening */
		if (seconds > 600.0)
			c->n_percepts = 0;
		c->unfed = MAX (c->unfed, MIN (c->unfed + hours, 0.5 * numbers[SPECIES_HUNGRY]));
		c->undrunk = MAX (c->undrunk, MIN (c->undrunk + hours, 0.5 * numbers[SPECIES_THIRSTY]));
		if (hours >= numbers[SPECIES_SLEEPS])
			c->sleepless = MIN (c->sleepless, 0.3 * numbers[SPECIES_SLEEPS]);
	}
}

/* What a handler adds to the news is told after the next step.  One that loads a state has
 * news of its own from then on, and the rest of the old ones is of another world. */
static void
tell_all (LrgLife *self)
{
	const guint loads = self->loads;
	guint       left;

	for (left = self->news->len; left > 0 && self->news->len > 0 && self->loads == loads; left--)
	{
		const News one = g_array_index (self->news, News, 0);

		g_array_remove_index (self->news, 0);
		if (one.kind == NEWS_ACTION)
			g_signal_emit (self, signals[SIGNAL_ACTION], 0, one.id, (LrgLifeAction) one.what);
		else if (one.kind == NEWS_DIED)
			g_signal_emit (self, signals[SIGNAL_DIED], 0, one.id, one.other, one.what != 0 ? g_ptr_array_index (self->kinds, one.what - 1) : "");
		else if (one.kind == NEWS_BIT)
			g_signal_emit (self, signals[SIGNAL_BIT], 0, one.id, one.other, one.number);
		else if (one.kind == NEWS_TOLD)
			g_signal_emit (self, signals[SIGNAL_TOLD], 0, one.id, one.other, g_ptr_array_index (self->kinds, one.what - 1));
		else
			g_signal_emit (self, signals[SIGNAL_CALLED], 0, one.id);
	}
}

/* ==========================================================================
 * A guest
 * ========================================================================== */

#define JUMPS   5.0          /* m: one that is farther off than that is put where it is */
#define NEARS   6.0          /* 1/s: how fast one gets from where it is seen to where it is */

void
_lrg_life_hide (LrgLife *self,
                guint    id)
{
	Creature *c = _lrg_life_find_creature (self, id);
	guint     at;

	if (c == NULL || c->guided || !g_ptr_array_find (self->creatures, c, &at))
		return;
	file (self->away, g_ptr_array_steal_index (self->creatures, at));
	leave (self, id, FALSE);
	c->left = lrg_world_clock_get_ticks (lrg_outdoors_get_clock (self->outdoors));
	c->untold = TRUE;
	memset (c->velocity, 0, sizeof c->velocity);
}

void
_lrg_life_show (LrgLife *self,
                guint    id)
{
	const gint at = find_away (self, id);
	Creature  *c = at >= 0 ? LIFE_AWAY (self, at) : NULL;

	/* one that the game sent away stays there */
	if (c == NULL || !c->untold || self->creatures->len >= LRG_LIFE_MOST)
		return;
	(void) g_ptr_array_steal_index (self->away, (guint) at);
	file (self->creatures, c);
	g_hash_table_insert (self->by_id, GUINT_TO_POINTER (id), c);
	c->untold = FALSE;
	c->left = 0;
}

void
_lrg_life_set_told (LrgLife  *self,
                    gboolean  told)
{
	guint i;

	self->told = told;
	if (told)
		for (i = self->creatures->len; i > 0; i--)
		{
			Creature *c = LIFE_CREATURE (self, i - 1);

			/* who is guided by hand is shown again when that goes on */
			c->guided = FALSE;
			_lrg_life_hide (self, c->id);
		}
	else
	{
		for (i = self->away->len; i > 0; i--)
			_lrg_life_show (self, LIFE_AWAY (self, i - 1)->id);
		for (i = 0; i < self->creatures->len; i++)
		{
			Creature *c = LIFE_CREATURE (self, i);

			/* they think anew */
			c->thoughts = 0;
			c->busy = FALSE;
			c->pace = 0.0;
			memcpy (c->goal, c->at, sizeof c->goal);
		}
	}
}

gboolean
_lrg_life_is_told (LrgLife *self)
{
	return self->told;
}

const gchar *
_lrg_life_get_species_of (LrgLife *self,
                          guint    id)
{
	const Creature *c = _lrg_life_find_creature (self, id);
	const gint      away = c == NULL ? find_away (self, id) : -1;

	if (away >= 0)
		c = LIFE_AWAY (self, away);
	return c != NULL ? lrg_species_get_name (g_array_index (self->species, Kind, c->species).species) : NULL;
}

void
_lrg_life_be_told (LrgLife        *self,
                   guint           id,
                   const LifeTold *is,
                   gboolean        fresh)
{
	Creature *c = _lrg_life_find_creature (self, id);

	if (c == NULL)
		return;
	if (!c->guided)
	{
		memcpy (c->told_at, is->at, sizeof c->told_at);
		memcpy (c->velocity, is->velocity, sizeof c->velocity);
		memcpy (c->heading, is->heading, sizeof c->heading);
		c->told_for = 0.0;
		if (fresh || life_far (c->at, c->told_at) > JUMPS)
			memcpy (c->at, c->told_at, sizeof c->at);
		memcpy (c->goal, c->told_at, sizeof c->goal);
	}
	if (c->alive && !is->alive && !fresh)
		_lrg_life_tell (self, NEWS_DIED, id, 0, 0.0, 0);
	else if (is->alive && c->action != is->action)
		_lrg_life_tell (self, NEWS_ACTION, id, 0, 0.0, is->action);
	c->alive = is->alive;
	c->health = is->health;
	c->action = is->action;
	c->busy = is->busy;
}

static void
go_as_told (Creature *c,
            gdouble   dt)
{
	const gdouble share = MIN (NEARS * dt, 1.0);
	guint         k;

	if (c->guided)
		return;
	c->told_for += dt;
	/* the server is silent: it would run through the next wall */
	if (c->told_for > LIFE_UNTOLD)
		memset (c->velocity, 0, sizeof c->velocity);
	for (k = 0; k < 3; k++)
	{
		c->told_at[k] += c->velocity[k] * dt;
		c->at[k] += c->velocity[k] * dt;
		c->at[k] += (c->told_at[k] - c->at[k]) * share;
	}
}

void
lrg_life_step (LrgLife *self,
               gdouble  dt)
{
	gdouble aged;
	guint   i;
	guint   k;

	g_return_if_fail (LRG_IS_LIFE (self));
	g_return_if_fail (dt > 0.0 && dt <= 1.0);

	g_object_ref (self);
	aged = lrg_world_clock_advance (lrg_outdoors_get_clock (self->outdoors), dt);
	self->steps++;
	if (self->told)
	{
		for (i = 0; i < self->creatures->len; i++)
			go_as_told (LIFE_CREATURE (self, i), dt);
		g_array_set_size (self->moments, 0);
		tell_all (self);
		g_object_unref (self);
		return;
	}
	step_places (self, aged);
	for (i = 0; i < self->creatures->len; i++)
	{
		Creature *c = LIFE_CREATURE (self, i);
		guint     every;

		if (!c->alive)
			continue;
		for (k = 0; k < self->moments->len; k++)
			_lrg_life_notice_moment (self, c, &g_array_index (self->moments, Moment, k));
		c->waited += dt;
		c->lived += aged;
		every = MAX ((guint) (find_turn (self, c) / dt + 0.5), 1);
		/* they take turns, and one that was just startled thinks at once */
		if ((self->steps + c->id) % every == 0 || c->thoughts == 0 || (self->moments->len > 0 && _lrg_life_get_fear (c) > 0.4))
		{
			const gdouble waited = c->waited;
			const gdouble lived = c->lived;

			c->waited = 0.0;
			c->lived = 0.0;
			_lrg_life_live (self, c, waited, lived);
			if (c->alive)
			{
				_lrg_life_notice (self, c, waited);
				_lrg_life_recall (self, c, lived / 3600.0);
				_lrg_life_decide (self, c, waited, lived);
			}
			c->thoughts++;
		}
		if (c->alive)
			_lrg_life_go (self, c, dt);
	}
	g_array_set_size (self->moments, 0);
	step_scent (self, dt, aged);
	tell_all (self);
	g_object_unref (self);
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

/* All the numbers of a creature, in one order for both ways. */
static guint
list_numbers (Creature  *c,
              gdouble  **out)
{
	guint n = 0;
	guint k;

#define ONE(x) out[n++] = &(x)
#define THREE(x) for (k = 0; k < 3; k++) out[n++] = &(x)[k]
	THREE (c->at);
	THREE (c->velocity);
	THREE (c->heading);
	THREE (c->home);
	THREE (c->goal);
	THREE (c->sent_to);
	THREE (c->there.wind);
	ONE (c->warmth.core);
	ONE (c->warmth.wet);
	ONE (c->warmth.burned);
	ONE (c->warmth.water);
	ONE (c->warmth.effort);
	ONE (c->warmth.skin);
	ONE (c->there.temperature);
	ONE (c->there.humidity);
	ONE (c->there.rain);
	ONE (c->there.sun);
	ONE (c->there.clouds);
	ONE (c->there.cover);
	ONE (c->there.indoors);
	ONE (c->there.water);
	ONE (c->water);
	ONE (c->unfed);
	ONE (c->undrunk);
	ONE (c->sleepless);
	ONE (c->health);
	ONE (c->breath);
	ONE (c->doing);
	ONE (c->pace);
	ONE (c->sent_pace);
	ONE (c->waited);
	ONE (c->lived);
	ONE (c->walked);
	ONE (c->bit);
	for (k = 0; k < LIFE_SHUT; k++)
		ONE (c->shut_for[k]);
	ONE (c->held);
	ONE (c->aside[0]);
	ONE (c->aside[1]);
	for (k = 0; k < LRG_LIFE_N_NEEDS; k++)
		ONE (c->needs[k]);
#undef ONE
#undef THREE
	return n;
}

#define MOST_NUMBERS 64u

static const gchar *
lrg_life_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "life";
}

static void
write_three (LrgStateBuffer *buffer,
             const gdouble  *p)
{
	guint k;

	for (k = 0; k < 3; k++)
		lrg_state_buffer_write_double (buffer, p[k]);
}

static void
write_creature (LrgStateBuffer *buffer,
                Creature       *c)
{
	gdouble  *numbers[MOST_NUMBERS];
	guint     n = list_numbers (c, numbers);
	guint     k;

	lrg_state_buffer_write_uint32 (buffer, c->id);
	lrg_state_buffer_write_uint32 (buffer, c->species);
	lrg_state_buffer_write_string (buffer, c->name != NULL ? c->name : "");
	lrg_state_buffer_write_uint8 (buffer, (guint8) ((c->guided ? 1 : 0) | (c->alive ? 2 : 0) | (c->winded ? 4 : 0) | (c->busy ? 8 : 0) | (c->sent ? 16 : 0) | (c->on_duty ? 32 : 0) | (c->due ? 64 : 0)));
	lrg_state_buffer_write_uint32 (buffer, c->need);
	lrg_state_buffer_write_uint32 (buffer, c->action);
	lrg_state_buffer_write_uint32 (buffer, c->target);
	lrg_state_buffer_write_uint32 (buffer, c->place);
	lrg_state_buffer_write_uint32 (buffer, c->herd);
	lrg_state_buffer_write_uint32 (buffer, c->routine);
	lrg_state_buffer_write_uint32 (buffer, c->task);
	for (k = 0; k < LIFE_SHUT; k++)
		lrg_state_buffer_write_uint32 (buffer, c->shut[k]);
	lrg_state_buffer_write_uint32 (buffer, c->thoughts);
	for (k = 0; k < n; k++)
		lrg_state_buffer_write_double (buffer, *numbers[k]);
	lrg_state_buffer_write_uint32 (buffer, c->n_percepts);
	for (k = 0; k < c->n_percepts; k++)
	{
		const LifePercept *p = &c->percepts[k];

		lrg_state_buffer_write_uint32 (buffer, p->kind);
		lrg_state_buffer_write_uint32 (buffer, p->who);
		lrg_state_buffer_write_uint32 (buffer, p->how);
		lrg_state_buffer_write_uint32 (buffer, p->fresh);
		write_three (buffer, p->at);
		lrg_state_buffer_write_double (buffer, p->certainty);
		lrg_state_buffer_write_double (buffer, p->fear);
		lrg_state_buffer_write_double (buffer, p->age);
	}
	lrg_state_buffer_write_uint32 (buffer, c->n_dreads);
	for (k = 0; k < c->n_dreads; k++)
	{
		lrg_state_buffer_write_uint32 (buffer, c->dreads[k].kind);
		lrg_state_buffer_write_double (buffer, c->dreads[k].fear);
	}
	lrg_state_buffer_write_uint32 (buffer, c->n_memories);
	for (k = 0; k < c->n_memories; k++)
	{
		const LifeMemory *m = &c->memories[k];

		lrg_state_buffer_write_uint32 (buffer, m->kind);
		lrg_state_buffer_write_uint32 (buffer, m->who);
		lrg_state_buffer_write_uint32 (buffer, m->place);
		lrg_state_buffer_write_uint8 (buffer, m->told ? 1 : 0);
		write_three (buffer, m->at);
		lrg_state_buffer_write_double (buffer, m->strength);
		lrg_state_buffer_write_double (buffer, m->age);
	}
	lrg_state_buffer_write_uint32 (buffer, c->n_ties);
	for (k = 0; k < c->n_ties; k++)
	{
		lrg_state_buffer_write_uint32 (buffer, c->ties[k].who);
		lrg_state_buffer_write_double (buffer, c->ties[k].opinion);
	}
	lrg_state_buffer_write_uint64 (buffer, (guint64) c->left);
}

static void
lrg_life_save_state (LrgSimStateful *stateful,
                     LrgStateBuffer *buffer)
{
	LrgLife *self = LRG_LIFE (stateful);
	guint    i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->seed);
	lrg_state_buffer_write_uint32 (buffer, self->next_id);
	lrg_state_buffer_write_uint64 (buffer, self->steps);
	lrg_state_buffer_write_double (buffer, self->scent_waited);
	lrg_state_buffer_write_double (buffer, self->scent_aged);
	lrg_state_buffer_write_uint32 (buffer, self->species->len);
	for (i = 0; i < self->species->len; i++)
		lrg_state_buffer_write_uint32 (buffer, g_array_index (self->species, Kind, i).kind);
	lrg_state_buffer_write_uint32 (buffer, self->routines->len);
	for (i = 0; i < self->routines->len; i++)
		lrg_state_buffer_write_string (buffer, lrg_routine_get_name (g_ptr_array_index (self->routines, i)));
	lrg_state_buffer_write_uint32 (buffer, self->kinds->len);
	for (i = 0; i < self->kinds->len; i++)
		lrg_state_buffer_write_string (buffer, g_ptr_array_index (self->kinds, i));
	lrg_state_buffer_write_uint32 (buffer, self->creatures->len);
	for (i = 0; i < self->creatures->len; i++)
		write_creature (buffer, LIFE_CREATURE (self, i));
	lrg_state_buffer_write_uint32 (buffer, self->away->len);
	for (i = 0; i < self->away->len; i++)
		write_creature (buffer, LIFE_AWAY (self, i));
	lrg_state_buffer_write_uint32 (buffer, self->places->len);
	for (i = 0; i < self->places->len; i++)
	{
		const Place *p = LIFE_PLACE (self, i);

		lrg_state_buffer_write_uint32 (buffer, p->id);
		lrg_state_buffer_write_uint32 (buffer, p->kind);
		lrg_state_buffer_write_uint32 (buffer, p->owner);
		lrg_state_buffer_write_uint32 (buffer, p->name);
		lrg_state_buffer_write_uint32 (buffer, p->seats);
		write_three (buffer, p->at);
		lrg_state_buffer_write_double (buffer, p->radius);
		lrg_state_buffer_write_double (buffer, p->amount);
		lrg_state_buffer_write_double (buffer, p->most);
		lrg_state_buffer_write_double (buffer, p->grows);
		lrg_state_buffer_write_uint8 (buffer, p->carcass ? 1 : 0);
	}
	lrg_state_buffer_write_uint32 (buffer, self->things->len);
	for (i = 0; i < self->things->len; i++)
	{
		const Thing *t = LIFE_THING (self, i);

		lrg_state_buffer_write_uint32 (buffer, t->id);
		lrg_state_buffer_write_uint32 (buffer, t->kind);
		write_three (buffer, t->at);
		lrg_state_buffer_write_double (buffer, t->size);
		lrg_state_buffer_write_double (buffer, t->loudness);
		lrg_state_buffer_write_double (buffer, t->scent);
	}
	lrg_state_buffer_write_uint32 (buffer, self->moments->len);
	for (i = 0; i < self->moments->len; i++)
	{
		const Moment *m = &g_array_index (self->moments, Moment, i);

		lrg_state_buffer_write_uint32 (buffer, m->kind);
		lrg_state_buffer_write_uint32 (buffer, m->who);
		write_three (buffer, m->at);
		lrg_state_buffer_write_double (buffer, m->loudness);
		lrg_state_buffer_write_double (buffer, m->size);
	}
	/* what happened between two steps, or was not told to the end */
	lrg_state_buffer_write_uint32 (buffer, self->news->len);
	for (i = 0; i < self->news->len; i++)
	{
		const News *one = &g_array_index (self->news, News, i);

		lrg_state_buffer_write_uint32 (buffer, (guint32) one->kind);
		lrg_state_buffer_write_uint32 (buffer, one->id);
		lrg_state_buffer_write_uint32 (buffer, one->other);
		lrg_state_buffer_write_uint32 (buffer, one->what);
		lrg_state_buffer_write_double (buffer, one->number);
	}
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_outdoors_get_clock (self->outdoors)), buffer);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->scent), buffer);
}

/* A number of a saved state: anything that is not finite, or beyond reason, spoils it. */
static gdouble
read_number (LrgStateBuffer *buffer,
             gboolean       *sane)
{
	const gdouble x = lrg_state_buffer_read_double (buffer);

	if (!(fabs (x) <= 1e15))
		*sane = FALSE;
	return x;
}

static void
read_three (LrgStateBuffer *buffer,
            gdouble        *out,
            gboolean       *sane)
{
	guint k;

	for (k = 0; k < 3; k++)
		out[k] = read_number (buffer, sane);
	if (!was_place (out))
		*sane = FALSE;
}

/* A count of things that take at least @least bytes each. */
static guint
read_count (LrgStateBuffer *buffer,
            guint           most,
            gsize           least,
            gboolean       *sane)
{
	const guint32 n = lrg_state_buffer_read_uint32 (buffer);

	if (n > most || (gsize) n * least > lrg_state_buffer_get_remaining (buffer))
		*sane = FALSE;
	return *sane ? n : 0;
}

static Creature *
read_creature (LrgStateBuffer *buffer,
               guint           n_species,
               guint           n_kinds,
               guint           n_routines,
               gboolean       *sane)
{
	Creature *c = g_new0 (Creature, 1);
	gdouble  *numbers[MOST_NUMBERS];
	guint     n = list_numbers (c, numbers);
	guint8    flags;
	guint     k;

	c->id = lrg_state_buffer_read_uint32 (buffer);
	c->species = lrg_state_buffer_read_uint32 (buffer);
	c->name = lrg_state_buffer_read_string (buffer);
	if (c->name != NULL && *c->name == '\0')
		g_clear_pointer (&c->name, g_free);
	flags = lrg_state_buffer_read_uint8 (buffer);
	c->guided = (flags & 1) != 0;
	c->alive = (flags & 2) != 0;
	c->winded = (flags & 4) != 0;
	c->busy = (flags & 8) != 0;
	c->sent = (flags & 16) != 0;
	c->on_duty = (flags & 32) != 0;
	c->due = (flags & 64) != 0;
	c->need = lrg_state_buffer_read_uint32 (buffer);
	c->action = lrg_state_buffer_read_uint32 (buffer);
	c->target = lrg_state_buffer_read_uint32 (buffer);
	c->place = lrg_state_buffer_read_uint32 (buffer);
	c->herd = lrg_state_buffer_read_uint32 (buffer);
	c->routine = lrg_state_buffer_read_uint32 (buffer);
	c->task = lrg_state_buffer_read_uint32 (buffer);
	for (k = 0; k < LIFE_SHUT; k++)
		c->shut[k] = lrg_state_buffer_read_uint32 (buffer);
	c->thoughts = lrg_state_buffer_read_uint32 (buffer);
	for (k = 0; k < n; k++)
		*numbers[k] = read_number (buffer, sane);
	for (k = 0; k < LIFE_SHUT; k++)
		if (!(c->shut_for[k] >= 0.0) || !(c->held >= 0.0))
			*sane = FALSE;
	if (flags > 127 || c->routine > n_routines || c->task > n_kinds || (c->on_duty && (c->task == 0 || c->routine == 0)) || (c->due && c->routine == 0) || c->id == 0 || c->herd == 0 || !(c->aside[0] * c->aside[0] + c->aside[1] * c->aside[1] < 1.0 + 1e-6) || c->species >= n_species || c->need >= LRG_LIFE_N_NEEDS || c->action > LRG_LIFE_ACTION_GO || !was_place (c->at) ||
	    !was_place (c->velocity) || !was_place (c->goal) || !was_place (c->home) || !was_place (c->sent_to) || !(c->health >= 0.0 && c->health <= 1.0) ||
	    !(c->breath >= 0.0 && c->breath <= 1.0) || !(c->unfed >= 0.0) || !(c->undrunk >= 0.0) || !(c->sleepless >= 0.0) || !(c->warmth.core > 0.0) ||
	    !(c->warmth.wet >= 0.0 && c->warmth.wet <= 1.0) || !(c->there.temperature > 0.0) || !(c->water >= 0.0 && c->water <= 1.0) || !(c->waited >= 0.0) ||
	    !(c->lived >= 0.0) || !(c->pace >= 0.0) || !(fabs (c->heading[0] * c->heading[0] + c->heading[2] * c->heading[2] - 1.0) < 1e-6))
		*sane = FALSE;
	c->n_percepts = read_count (buffer, LIFE_PERCEPTS, 64, sane);
	for (k = 0; k < c->n_percepts; k++)
	{
		LifePercept *p = &c->percepts[k];

		p->kind = lrg_state_buffer_read_uint32 (buffer);
		p->who = lrg_state_buffer_read_uint32 (buffer);
		p->how = lrg_state_buffer_read_uint32 (buffer);
		p->fresh = lrg_state_buffer_read_uint32 (buffer);
		read_three (buffer, p->at, sane);
		p->certainty = read_number (buffer, sane);
		p->fear = read_number (buffer, sane);
		p->age = read_number (buffer, sane);
		if (p->kind == 0 || p->kind > n_kinds || p->how > 31 || p->fresh > 31 || !(p->certainty >= 0.0 && p->certainty <= 1.0) || !(p->fear >= 0.0 && p->fear <= 1.0) || !(p->age >= 0.0))
			*sane = FALSE;
	}
	c->n_dreads = read_count (buffer, LIFE_DREADS, 12, sane);
	for (k = 0; k < c->n_dreads; k++)
	{
		c->dreads[k].kind = lrg_state_buffer_read_uint32 (buffer);
		c->dreads[k].fear = read_number (buffer, sane);
		if (c->dreads[k].kind == 0 || c->dreads[k].kind > n_kinds || !(c->dreads[k].fear >= 0.0 && c->dreads[k].fear <= 1.0))
			*sane = FALSE;
	}
	c->n_memories = read_count (buffer, LIFE_MEMORIES, 53, sane);
	for (k = 0; k < c->n_memories; k++)
	{
		LifeMemory *m = &c->memories[k];
		guint8      told;

		m->kind = lrg_state_buffer_read_uint32 (buffer);
		m->who = lrg_state_buffer_read_uint32 (buffer);
		m->place = lrg_state_buffer_read_uint32 (buffer);
		told = lrg_state_buffer_read_uint8 (buffer);
		m->told = told != 0;
		read_three (buffer, m->at, sane);
		m->strength = read_number (buffer, sane);
		m->age = read_number (buffer, sane);
		if (m->kind == 0 || m->kind > n_kinds || told > 1 || !(m->strength >= 0.0 && m->strength <= 1.0) || !(m->age >= 0.0))
			*sane = FALSE;
	}
	c->n_ties = read_count (buffer, LIFE_TIES, 12, sane);
	for (k = 0; k < c->n_ties; k++)
	{
		c->ties[k].who = lrg_state_buffer_read_uint32 (buffer);
		c->ties[k].opinion = read_number (buffer, sane);
		if (c->ties[k].who == 0 || !(fabs (c->ties[k].opinion) <= 1.0))
			*sane = FALSE;
	}
	c->left = (gint64) lrg_state_buffer_read_uint64 (buffer);
	if (c->left < 0)
		*sane = FALSE;
	return c;
}

static gboolean
lrg_life_load_state (LrgSimStateful  *stateful,
                     LrgStateBuffer  *buffer,
                     GError         **error)
{
	LrgLife                  *self = LRG_LIFE (stateful);
	LrgSimStateful           *clock = LRG_SIM_STATEFUL (lrg_outdoors_get_clock (self->outdoors));
	g_autoptr(GPtrArray)      kinds = g_ptr_array_new_with_free_func (g_free);
	g_autoptr(GPtrArray)      creatures = g_ptr_array_new_with_free_func (free_creature);
	g_autoptr(GPtrArray)      away = g_ptr_array_new_with_free_func (free_creature);
	g_autoptr(GHashTable)     by_id = g_hash_table_new (NULL, NULL);
	g_autoptr(GHashTable)     kind_ids = g_hash_table_new (g_str_hash, g_str_equal);
	g_autoptr(GArray)         places = g_array_new (FALSE, FALSE, sizeof (Place));
	g_autoptr(GArray)         things = g_array_new (FALSE, FALSE, sizeof (Thing));
	g_autoptr(GArray)         news = g_array_new (FALSE, FALSE, sizeof (News));
	g_autoptr(GArray)         moments = g_array_new (FALSE, FALSE, sizeof (Moment));
	g_autoptr(GArray)         order = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(LrgStateBuffer) before = NULL;
	gboolean                  sane = lrg_state_buffer_read_uint32 (buffer) == STATE_VERSION;
	const guint32             seed = lrg_state_buffer_read_uint32 (buffer);
	const guint32             next_id = lrg_state_buffer_read_uint32 (buffer);
	const guint64             steps = lrg_state_buffer_read_uint64 (buffer);
	const gdouble             scent_waited = read_number (buffer, &sane);
	const gdouble             scent_aged = read_number (buffer, &sane);
	guint32                   last = 0;
	guint                     n;
	guint                     i;
	guint                     k;

	if (self->told)
	{
		g_set_error_literal (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE, "a server says who lives here");
		return FALSE;
	}
	if (!(scent_waited >= 0.0 && scent_waited < 3600.0 && scent_aged >= 0.0))
		sane = FALSE;
	n = read_count (buffer, 1u << 16, 4, &sane);
	for (i = 0; i < n; i++)
	{
		const guint32 kind = lrg_state_buffer_read_uint32 (buffer);

		g_array_append_val (order, kind);
	}
	n = read_count (buffer, 1u << 16, 4, &sane);
	sane = sane && n == self->routines->len;
	for (i = 0; i < n && sane; i++)
	{
		g_autofree gchar *text = lrg_state_buffer_read_string (buffer);

		sane = g_strcmp0 (text, lrg_routine_get_name (g_ptr_array_index (self->routines, i))) == 0;
	}
	n = read_count (buffer, 1u << 20, 4, &sane);
	for (i = 0; i < n && sane; i++)
	{
		gchar *text = lrg_state_buffer_read_string (buffer);

		if (text == NULL || *text == '\0' || g_hash_table_contains (kind_ids, text))
		{
			g_free (text);
			sane = FALSE;
			break;
		}
		g_ptr_array_add (kinds, text);
		g_hash_table_insert (kind_ids, text, GUINT_TO_POINTER (kinds->len));
	}
	/* the same species in the same order */
	if (order->len != self->species->len || kinds->len < N_KNOWN_KINDS)
		sane = FALSE;
	for (i = 0; sane && i < N_KNOWN_KINDS; i++)
		sane = strcmp (g_ptr_array_index (kinds, i), known_kinds[i]) == 0;
	for (i = 0; sane && i < order->len; i++)
	{
		const guint32 kind = g_array_index (order, guint32, i);

		sane = kind >= 1 && kind <= kinds->len && strcmp (g_ptr_array_index (kinds, kind - 1), lrg_species_get_name (g_array_index (self->species, Kind, i).species)) == 0;
	}
	n = read_count (buffer, LRG_LIFE_MOST, 100, &sane);
	for (i = 0; i < n && sane; i++)
	{
		Creature *c = read_creature (buffer, self->species->len, kinds->len, self->routines->len, &sane);

		g_ptr_array_add (creatures, c);
		if (c->id <= last || c->id >= next_id)
			sane = FALSE;
		last = c->id;
		g_hash_table_insert (by_id, GUINT_TO_POINTER (c->id), c);
	}
	n = read_count (buffer, G_MAXUINT16, 100, &sane);
	for (i = 0, last = 0; i < n && sane; i++)
	{
		Creature *c = read_creature (buffer, self->species->len, kinds->len, self->routines->len, &sane);

		g_ptr_array_add (away, c);
		if (c->id <= last || c->id >= next_id || !c->alive || g_hash_table_contains (by_id, GUINT_TO_POINTER (c->id)))
			sane = FALSE;
		last = c->id;
	}
	n = read_count (buffer, LRG_LIFE_MOST, 77, &sane);
	for (i = 0, last = 0; i < n && sane; i++)
	{
		Place p;

		memset (&p, 0, sizeof p);
		p.id = lrg_state_buffer_read_uint32 (buffer);
		p.kind = lrg_state_buffer_read_uint32 (buffer);
		p.owner = lrg_state_buffer_read_uint32 (buffer);
		p.name = lrg_state_buffer_read_uint32 (buffer);
		p.seats = lrg_state_buffer_read_uint32 (buffer);
		read_three (buffer, p.at, &sane);
		p.radius = read_number (buffer, &sane);
		p.amount = read_number (buffer, &sane);
		p.most = read_number (buffer, &sane);
		p.grows = read_number (buffer, &sane);
		p.carcass = lrg_state_buffer_read_uint8 (buffer) != 0;
		if (p.id <= last || p.id >= next_id || p.kind == 0 || p.kind > kinds->len || p.owner > kinds->len || p.name > kinds->len || !(p.radius > 0.0) || (p.amount >= 0.0 ? !(p.most >= p.amount) : p.amount != -1.0 || p.grows != 0.0))
			sane = FALSE;
		last = p.id;
		g_array_append_val (places, p);
	}
	n = read_count (buffer, LRG_LIFE_MOST, 56, &sane);
	for (i = 0; i < n && sane; i++)
	{
		Thing t;

		memset (&t, 0, sizeof t);
		t.id = lrg_state_buffer_read_uint32 (buffer);
		t.kind = lrg_state_buffer_read_uint32 (buffer);
		read_three (buffer, t.at, &sane);
		t.size = read_number (buffer, &sane);
		t.loudness = read_number (buffer, &sane);
		t.scent = read_number (buffer, &sane);
		if (t.id == 0 || t.id >= next_id || t.kind == 0 || t.kind > kinds->len || !(t.size > 0.0) || !(t.loudness >= 0.0) || !(t.scent >= 0.0))
			sane = FALSE;
		for (k = 0; k < i && sane; k++)
			sane = g_array_index (things, Thing, k).id != t.id;
		g_array_append_val (things, t);
	}
	n = read_count (buffer, 256, 48, &sane);
	for (i = 0; i < n && sane; i++)
	{
		Moment m;

		memset (&m, 0, sizeof m);
		m.kind = lrg_state_buffer_read_uint32 (buffer);
		m.who = lrg_state_buffer_read_uint32 (buffer);
		read_three (buffer, m.at, &sane);
		m.loudness = read_number (buffer, &sane);
		m.size = read_number (buffer, &sane);
		if (m.kind == 0 || m.kind > kinds->len || !(m.size >= 0.0))
			sane = FALSE;
		g_array_append_val (moments, m);
	}
	n = read_count (buffer, 16u * LRG_LIFE_MOST, 24, &sane);
	for (i = 0; i < n && sane; i++)
	{
		const guint32 kind = lrg_state_buffer_read_uint32 (buffer);
		News          one;

		memset (&one, 0, sizeof one);
		one.kind = (NewsKind) MIN (kind, (guint32) NEWS_TOLD);
		one.id = lrg_state_buffer_read_uint32 (buffer);
		one.other = lrg_state_buffer_read_uint32 (buffer);
		one.what = lrg_state_buffer_read_uint32 (buffer);
		one.number = read_number (buffer, &sane);
		if (kind > NEWS_TOLD || one.id == 0 || one.what > (one.kind == NEWS_ACTION ? (guint) LRG_LIFE_ACTION_GO : kinds->len) || (one.kind == NEWS_TOLD && one.what == 0))
			sane = FALSE;
		g_array_append_val (news, one);
	}
	if (!sane || !lrg_state_buffer_check (buffer, NULL))
	{
		g_set_error_literal (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE, "this is no state of a life with these species and routines");
		return FALSE;
	}
	/* the clock and the scent take theirs whole or not at all; should the second refuse,
	 * the first goes back */
	before = lrg_state_buffer_new ();
	lrg_sim_stateful_save_state (clock, before);
	if (!lrg_sim_stateful_load_state (clock, buffer, error))
		return FALSE;
	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->scent), buffer, error))
	{
		lrg_state_buffer_rewind (before);
		(void) lrg_sim_stateful_load_state (clock, before, NULL);
		return FALSE;
	}
	self->seed = seed;
	self->next_id = next_id;
	self->steps = steps;
	self->scent_waited = scent_waited;
	self->scent_aged = scent_aged;
	g_hash_table_unref (self->kind_ids);
	g_ptr_array_unref (self->kinds);
	g_hash_table_unref (self->by_id);
	g_ptr_array_unref (self->creatures);
	g_ptr_array_unref (self->away);
	g_array_unref (self->places);
	g_array_unref (self->things);
	g_array_unref (self->moments);
	g_array_unref (self->news);
	self->news = g_steal_pointer (&news);
	self->loads++;
	self->kinds = g_steal_pointer (&kinds);
	self->kind_ids = g_steal_pointer (&kind_ids);
	self->creatures = g_steal_pointer (&creatures);
	self->away = g_steal_pointer (&away);
	self->by_id = g_steal_pointer (&by_id);
	self->places = g_steal_pointer (&places);
	self->things = g_steal_pointer (&things);
	self->moments = g_steal_pointer (&moments);
	for (i = 0; i < self->species->len; i++)
	{
		Kind *kind = &g_array_index (self->species, Kind, i);

		kind->kind = g_array_index (order, guint32, i);
		g_array_set_size (kind->bonds, 0);
	}
	return TRUE;
}

static void
lrg_life_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_life_get_state_id;
	iface->save_state = lrg_life_save_state;
	iface->load_state = lrg_life_load_state;
}

static const gchar *
lrg_life_get_save_id (LrgSaveable *saveable)
{
	(void) saveable;
	return "life";
}

static gboolean
lrg_life_save (LrgSaveable     *saveable,
               LrgSaveContext  *context,
               GError         **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autofree gchar         *text = NULL;
	const guint8             *data;
	gsize                     size;

	(void) error;
	/* a server has all of it: nothing here is worth being kept */
	if (LRG_LIFE (saveable)->told)
		return TRUE;
	lrg_life_save_state (LRG_SIM_STATEFUL (saveable), buffer);
	data = lrg_state_buffer_get_data (buffer, &size);
	text = g_base64_encode (data, size);
	lrg_save_context_write_string (context, "life", text);
	return TRUE;
}

static gboolean
lrg_life_load (LrgSaveable     *saveable,
               LrgSaveContext  *context,
               GError         **error)
{
	const gchar              *text = lrg_save_context_read_string (context, "life", NULL);
	g_autofree guchar        *data = NULL;
	g_autoptr(LrgStateBuffer) buffer = NULL;
	gsize                     size = 0;

	/* an older save, or that of a guest: what the level has stays; so it does on a guest */
	if (text == NULL || LRG_LIFE (saveable)->told)
		return TRUE;
	data = g_base64_decode (text, &size);
	buffer = lrg_state_buffer_new_from_data (data, size);
	return lrg_life_load_state (LRG_SIM_STATEFUL (saveable), buffer, error);
}

static void
lrg_life_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_life_get_save_id;
	iface->save = lrg_life_save;
	iface->load = lrg_life_load;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
clear_kind (gpointer data)
{
	Kind *kind = data;

	g_object_unref (kind->species);
	g_array_unref (kind->bonds);
}

static void
lrg_life_finalize (GObject *object)
{
	LrgLife *self = LRG_LIFE (object);

	/* others may hold the weather and the scent */
	if (self->look != NULL)
		lrg_outdoors_set_look (self->outdoors, NULL, NULL, NULL);
	lrg_scent_field_set_wind_func (self->scent, NULL, NULL, NULL);
	lrg_scent_field_set_look (self->scent, NULL, NULL, NULL);
	g_object_unref (self->scent);
	g_clear_object (&self->outdoors);
	if (self->look_destroy != NULL)
		self->look_destroy (self->look_data);
	if (self->light_destroy != NULL)
		self->light_destroy (self->light_data);
	g_hash_table_unref (self->by_id);
	g_ptr_array_unref (self->away);
	g_ptr_array_unref (self->creatures);
	g_array_unref (self->species);
	g_ptr_array_unref (self->routines);
	g_hash_table_unref (self->kind_ids);
	g_ptr_array_unref (self->kinds);
	g_array_unref (self->places);
	g_array_unref (self->things);
	g_array_unref (self->moments);
	g_array_unref (self->news);
	g_array_unref (self->eyes);
	G_OBJECT_CLASS (lrg_life_parent_class)->finalize (object);
}

static void
lrg_life_class_init (LrgLifeClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_life_finalize;

	/**
	 * LrgLife::action-changed:
	 * @self: an #LrgLife
	 * @id: a creature
	 * @action: the #LrgLifeAction that it does now
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_ACTION] = g_signal_new ("action-changed", LRG_TYPE_LIFE, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT, LRG_TYPE_LIFE_ACTION);

	/**
	 * LrgLife::died:
	 * @self: an #LrgLife
	 * @id: a creature
	 * @who: the creature that killed it, or 0
	 * @cause: of what: a species, "hunger", "thirst", "cold", "heat", what the game said, or ""
	 *
	 * It stays, dead, until it is removed.
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_DIED] = g_signal_new ("died", LRG_TYPE_LIFE, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_UINT, G_TYPE_UINT, G_TYPE_STRING);

	/**
	 * LrgLife::bit:
	 * @self: an #LrgLife
	 * @id: the creature that bit
	 * @whom: the one that was bitten
	 * @share: how much of its health that cost
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_BIT] = g_signal_new ("bit", LRG_TYPE_LIFE, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_UINT, G_TYPE_UINT, G_TYPE_DOUBLE);

	/**
	 * LrgLife::told:
	 * @self: an #LrgLife
	 * @id: who hears it
	 * @from: who tells it
	 * @kind: what it is about
	 *
	 * News has passed from one to the other: see lrg_life_get_memories().
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_TOLD] = g_signal_new ("told", LRG_TYPE_LIFE, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_UINT, G_TYPE_UINT, G_TYPE_STRING);

	/**
	 * LrgLife::called:
	 * @self: an #LrgLife
	 * @id: the creature that cries out, for a species with a "call"
	 *
	 * Since: 0.43
	 */
	signals[SIGNAL_CALLED] = g_signal_new ("called", LRG_TYPE_LIFE, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
}

static void
lrg_life_init (LrgLife *self)
{
	guint i;

	self->scent = lrg_scent_field_new ();
	lrg_scent_field_set_wind_func (self->scent, sample_wind, self, NULL);
	self->kinds = g_ptr_array_new_with_free_func (g_free);
	self->kind_ids = g_hash_table_new (g_str_hash, g_str_equal);
	self->routines = g_ptr_array_new_with_free_func (g_object_unref);
	self->species = g_array_new (FALSE, FALSE, sizeof (Kind));
	g_array_set_clear_func (self->species, clear_kind);
	self->creatures = g_ptr_array_new_with_free_func (free_creature);
	self->away = g_ptr_array_new_with_free_func (free_creature);
	self->by_id = g_hash_table_new (NULL, NULL);
	self->places = g_array_new (FALSE, FALSE, sizeof (Place));
	self->things = g_array_new (FALSE, FALSE, sizeof (Thing));
	self->moments = g_array_new (FALSE, FALSE, sizeof (Moment));
	self->news = g_array_new (FALSE, FALSE, sizeof (News));
	self->eyes = g_array_new (FALSE, FALSE, sizeof (gdouble));
	self->next_id = 1;
	for (i = 0; i < N_KNOWN_KINDS; i++)
		(void) lrg_life_find_kind (self, known_kinds[i]);
}
