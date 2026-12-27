/* lrg-life-explain.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Why a creature does what it does, in words.  It reads what the last thought has left
 * behind and changes nothing, so it may be asked at any time.
 */

#include "config.h"

#include <math.h>

#include "lrg-life-private.h"

static gdouble
find_way (const gdouble *a,
          const gdouble *b)
{
	return sqrt ((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]));
}

static const gchar *
word_of (LrgLife *self,
         guint    kind)
{
	return kind >= 1 && kind <= self->kinds->len ? g_ptr_array_index (self->kinds, kind - 1) : NULL;
}

/* "Bella", or "a deer" when it has no name. */
static void
add_creature (LrgLife *self,
              GString *out,
              guint    id,
              guint    kind)
{
	const Creature *c = _lrg_life_find_creature (self, id);
	const gchar    *word = word_of (self, kind);

	if (c != NULL && c->name != NULL)
		g_string_append (out, c->name);
	else if (c != NULL)
		g_string_append_printf (out, "a %s", lrg_species_get_name (g_array_index (self->species, Kind, c->species).species));
	else
		g_string_append_printf (out, "a %s", word != NULL ? word : "thing");
}

static const gchar *
word_for_sense (guint how)
{
	/* the surest one */
	if (how & LRG_LIFE_SENSE_TOUCH)
		return "felt";
	if (how & LRG_LIFE_SENSE_SIGHT)
		return "seen";
	if (how & LRG_LIFE_SENSE_HEARING)
		return "heard";
	if (how & LRG_LIFE_SENSE_SMELL)
		return "smelled";
	if (how & LRG_LIFE_SENSE_WORD)
		return "told of";
	return "remembered";
}

/* What it fears most, how it knows, and where that was. */
static void
add_fright (LrgLife        *self,
            GString        *out,
            const Creature *c,
            const gchar    *joint)
{
	const LifePercept *worst = NULL;
	guint              i;

	for (i = 0; i < c->n_percepts; i++)
		if (c->percepts[i].fear > 0.0 && (worst == NULL || c->percepts[i].fear > worst->fear))
			worst = &c->percepts[i];
	if (worst == NULL)
		return;
	g_string_append (out, joint);
	add_creature (self, out, worst->who, worst->kind);
	g_string_append_printf (out, ", %s %.0f m away", word_for_sense (worst->how), find_way (worst->at, c->at));
	if (worst->age >= 1.0)
		g_string_append_printf (out, " %.0f s ago", worst->age);
	g_string_append_printf (out, " (fear %.2f)", worst->fear);
}

/* "at Pond", "on its way to Pond, 40 m" */
static void
add_place (LrgLife        *self,
           GString        *out,
           const Creature *c)
{
	const Place *place = c->place != 0 ? _lrg_life_find_place (self, c->place) : NULL;
	const gchar *name = place != NULL ? word_of (self, place->name) : NULL;

	if (place == NULL)
	{
		if (!c->busy)
			g_string_append_printf (out, ", %.0f m to go", find_way (c->goal, c->at));
		return;
	}
	if (name == NULL)
		name = word_of (self, place->kind);
	if (c->busy)
		g_string_append_printf (out, ", at %s", name);
	else
		g_string_append_printf (out, ", on its way to %s, %.0f m", name, find_way (c->goal, c->at));
}

/* Whether it wanders for something, as wants () in lrg-life-mind.c had it. */
static gboolean
looks (LrgLife        *self,
       const Creature *c,
       guint           need)
{
	gdouble least = ACTS;

	if (c->due)
		least = MAX (least, lrg_routine_get_break (g_ptr_array_index (self->routines, c->routine - 1), need));
	return c->needs[need] > least;
}

gchar *
lrg_life_explain (LrgLife *self,
                  guint    id)
{
	/* in the order of LrgLifeNeed */
	static const gchar *const wants[LRG_LIFE_N_NEEDS] = { "hungry", "thirsty", "tired", "cold, hot or wet", "afraid", "alone", "on duty" };
	static const gchar *const looks_for[LRG_LIFE_N_NEEDS] = { "food", "water", "a place to sleep", "shelter", "safety", "its like", "its place" };
	const Creature           *c;
	GString                  *out;
	guint                     need;

	g_return_val_if_fail (LRG_IS_LIFE (self), NULL);

	c = _lrg_life_find_creature (self, id);
	if (c == NULL)
		return NULL;
	if (!c->alive)
		return g_strdup ("is dead");
	out = g_string_new (NULL);
	need = MIN (c->need, LRG_LIFE_N_NEEDS - 1u);
	switch ((LrgLifeAction) c->action)
	{
	case LRG_LIFE_ACTION_FLEE:
		g_string_append (out, "runs away");
		add_fright (self, out, c, " from ");
		break;
	case LRG_LIFE_ACTION_HIDE:
		g_string_append_printf (out, "keeps still, for it is %s", c->winded ? "out of breath" : "hurt");
		add_fright (self, out, c, "; it fears ");
		break;
	case LRG_LIFE_ACTION_WATCH:
		g_string_append (out, "looks and listens");
		add_fright (self, out, c, ": ");
		break;
	case LRG_LIFE_ACTION_HUNT:
		g_string_append (out, "goes after ");
		add_creature (self, out, c->target, 0);
		if (need == LRG_LIFE_NEED_SAFETY)
			g_string_append (out, ", which it has a grudge against");
		else
			g_string_append_printf (out, ", for it is hungry (%.2f)", c->needs[need]);
		g_string_append_printf (out, ", %.0f m", find_way (c->goal, c->at));
		break;
	case LRG_LIFE_ACTION_JOIN:
		g_string_append (out, "goes to ");
		add_creature (self, out, c->target, 0);
		g_string_append_printf (out, ", for it is alone (%.2f)", c->needs[need]);
		break;
	case LRG_LIFE_ACTION_GO:
		if (c->busy)
			g_string_append (out, "waits where it was sent");
		else
			g_string_append_printf (out, "goes where it was sent, %.0f m", find_way (c->goal, c->at));
		break;
	case LRG_LIFE_ACTION_WANDER:
		if (looks (self, c, need))
		{
			/* a need that found nothing to still it */
			g_string_append_printf (out, "looks for %s, for it is %s (%.2f)", looks_for[need], wants[need], c->needs[need]);
			break;
		}
		g_string_append (out, "goes about");
		break;
	case LRG_LIFE_ACTION_STAND:
		g_string_append (out, "stands about, for nothing is urgent");
		break;
	default:
		if (c->on_duty)
		{
			const gchar *task = word_of (self, c->task);

			g_string_append_printf (out, "does what \"%s\" says: %s", lrg_routine_get_name (g_ptr_array_index (self->routines, c->routine - 1)),
			                        task != NULL ? task : "work");
		}
		else
		{
			static const gchar *const verbs[] = { "eats", "drinks", "sleeps", "shelters" };
			const guint               verb = CLAMP (c->action, LRG_LIFE_ACTION_EAT, LRG_LIFE_ACTION_SHELTER) - LRG_LIFE_ACTION_EAT;

			g_string_append_printf (out, "%s%s, for it is %s (%.2f)", c->busy ? "" : "soon ", verbs[verb], wants[need], c->needs[need]);
		}
		add_place (self, out, c);
		break;
	}
	if (c->herd != 0 && c->herd != c->id && (c->action == LRG_LIFE_ACTION_WANDER || c->action == LRG_LIFE_ACTION_STAND))
	{
		g_string_append (out, ", with ");
		add_creature (self, out, c->herd, 0);
	}
	if (c->health < 0.5 && c->action != LRG_LIFE_ACTION_HIDE)
		g_string_append (out, "; it is badly hurt");
	if (c->winded && c->action != LRG_LIFE_ACTION_HIDE)
		g_string_append (out, "; it is out of breath");
	return g_string_free (out, FALSE);
}
