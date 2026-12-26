/* lrg-condition-store.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <gio/gio.h>

#include "lrg-condition-private.h"
#include "lrg-condition-store.h"
#include "lrg-substance-parts.h"

#define MAGIC       "LRGC"
#define VERSION     2
#define SWEEP       32        /* updates in which all things are looked at */
#define ASKED       2.0       /* s that a thing stays ready after somebody asked for it */
#define CHECK_AGE   600.0     /* s until it is worth asking whether time has undone it */
#define LOG_LENGTH  4096
/* What is unpacked at most: a small file can say that it is a large one.  Of another
 * player, who may be anybody, much less is taken. */
#define MOST_BYTES  (256u << 20)
#define MOST_NEWS   (16u << 20)
/* pieces of the histories of all places, and things that are remembered: they take more
 * memory than the bytes they are written in */
#define MOST_PIECES (1u << 21)
#define MOST_MEMOS  (1u << 22)

/* What is remembered of a thing.  It stays when the thing is not there. */
typedef struct
{
	guint32 size;
	gfloat  seen;         /* s since the store began */
	guint16 best;         /* the finest detail somebody saw it in since */
	guint8  keep;
	guint8  bytes[];
} Memo;

typedef struct
{
	LrgCondition *condition;
	gdouble       changed;     /* the last time something happened */
	gdouble       faded;       /* when @fade was last moved */
	gfloat        fade;
	guint         want;        /* detail */
	guint32       bytes;       /* of the condition, when it was last looked at */
	gboolean      touched;     /* it is not what the memo says any more */
	gboolean      moved;       /* it cannot be told what it would be without this */
	gboolean      unsettled;   /* the players have not been told how it came out */
	gdouble       asked;       /* when somebody looked last: it stays a moment */
} Awake;

typedef struct
{
	guint32              id;
	guint32              traits;      /* number of its nature */
	guint16              place;
	gfloat               position[3];
	gfloat               area;
	gfloat               shelter;
	gboolean             remembered;  /* there is a memo */
	guint32              slot;        /* in the list of those awake, + 1 */
	gdouble              born;
	LrgConditionSurface *surface;
	Awake               *awake;
} Thing;

/* What things are made of and what is remembered of them; many share one. */
typedef struct
{
	LrgConditionTraits    traits;
	LrgConditionSettings *own;        /* NULL: those of the store */
	LrgConditionSettings *settings;   /* as the parts have them; NULL: nothing is on */
	gboolean              general;    /* it is as the game as a whole has it */
	guint                 users;      /* things that are of it; without any its place is free */
} Nature;

/* How a thing is held: rows of heights, as lrg_condition_set_pose() makes them. */
typedef struct
{
	guint  n;
	gfloat rows[];
} Pose;

typedef struct
{
	guint64 serial;
	gfloat  position[3];
	guint32 id;            /* 0 with @everywhere */
	gboolean everywhere;
	GBytes  *bytes;
} News;

struct _LrgConditionStore
{
	GObject            parent_instance;
	LrgConditionKinds *kinds;
	gdouble            start;
	gdouble            now;
	GArray            *things;       /* Thing, in no order */
	GHashTable        *index;        /* id: number in @things + 1 */
	GArray            *awake;        /* guint32 ids */
	GHashTable        *dripped;      /* id: gdouble, kg that fell off since somebody asked */
	GHashTable        *memos;        /* id: Memo */
	GPtrArray         *places;       /* LrgConditionHistory */
	GArray            *natures;      /* Nature, each once */
	GHashTable        *poses;        /* id: Pose, of those that are not as they were made */
	LrgConditionSettings *settings;  /* NULL: the usual ones */
	guint              generation;   /* of the parts, when they were asked last */
	GArray            *eyes;         /* gfloat, those of the last update */
	GQueue             news;         /* News */
	guint64            serial;
	guint64            loaded;       /* the serial of the last load: who has less has another world */
	gsize              memory;
	gsize              kept;         /* of @memory, what is never forgotten */
	gsize              awake_bytes;
	gdouble            blur;     /* above 1 when too much is awake: seen as from further off */
	gdouble            budget;       /* bytes; below 0 as the settings say */
	gdouble            spots_most;
	guint              spots;
	guint              woken;        /* spots of things met again in this update */
	guint              sweep;
	guint              check;
	guint              turn;
	guint64            coarsened;
	guint64            forgotten;
	guint64            explained;
	gboolean           replica;      /* it follows a host: it has no news of its own */
};

G_DEFINE_FINAL_TYPE (LrgConditionStore, lrg_condition_store, G_TYPE_OBJECT)

static void
news_free (gpointer data)
{
	News *news = data;

	g_bytes_unref (news->bytes);
	g_free (news);
}

static void
nature_clear (gpointer data)
{
	g_clear_object (&((Nature *) data)->own);
	g_clear_object (&((Nature *) data)->settings);
}

static void
thing_clear (Thing *thing)
{
	if (thing->awake != NULL)
	{
		lrg_condition_free (thing->awake->condition);
		g_free (thing->awake);
	}
	g_clear_object (&thing->surface);
}

static void
lrg_condition_store_finalize (GObject *object)
{
	LrgConditionStore *self = LRG_CONDITION_STORE (object);
	guint              i;

	for (i = 0; i < self->things->len; i++)
		thing_clear (&g_array_index (self->things, Thing, i));
	g_array_unref (self->things);
	g_hash_table_unref (self->index);
	g_array_unref (self->awake);
	g_hash_table_unref (self->memos);
	g_ptr_array_unref (self->places);
	g_array_unref (self->natures);
	g_hash_table_unref (self->poses);
	g_clear_pointer (&self->dripped, g_hash_table_unref);
	g_clear_object (&self->settings);
	g_array_unref (self->eyes);
	g_queue_clear_full (&self->news, news_free);
	g_clear_object (&self->kinds);
	G_OBJECT_CLASS (lrg_condition_store_parent_class)->finalize (object);
}

static void
lrg_condition_store_class_init (LrgConditionStoreClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_condition_store_finalize;
}

static void
lrg_condition_store_init (LrgConditionStore *self)
{
	self->things = g_array_new (FALSE, FALSE, sizeof (Thing));
	self->index = g_hash_table_new (g_direct_hash, g_direct_equal);
	self->awake = g_array_new (FALSE, FALSE, sizeof (guint32));
	self->memos = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_free);
	self->places = g_ptr_array_new_with_free_func (g_object_unref);
	self->natures = g_array_new (FALSE, FALSE, sizeof (Nature));
	g_array_set_clear_func (self->natures, nature_clear);
	self->poses = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_free);
	self->eyes = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_queue_init (&self->news);
	self->budget = self->spots_most = -1.0;
	self->blur = 1.0;
}

LrgConditionStore *
lrg_condition_store_new (LrgConditionKinds *kinds,
                         gdouble            time)
{
	LrgConditionStore *self;

	g_return_val_if_fail (LRG_IS_CONDITION_KINDS (kinds), NULL);

	self = g_object_new (LRG_TYPE_CONDITION_STORE, NULL);
	self->kinds = g_object_ref (kinds);
	self->start = self->now = isfinite (time) ? CLAMP (time, -1e12, 1e12) : 0.0;
	(void) lrg_condition_store_add_place (self);
	return self;
}

LrgConditionKinds *
lrg_condition_store_get_kinds (LrgConditionStore *self)
{
	g_return_val_if_fail (LRG_IS_CONDITION_STORE (self), NULL);
	return self->kinds;
}

void
lrg_condition_store_set_budget (LrgConditionStore *self,
                                gsize              bytes,
                                guint              spots)
{
	g_return_if_fail (LRG_IS_CONDITION_STORE (self));
	self->budget = (gdouble) bytes;
	self->spots_most = MAX (spots, 1);
}

static const LrgConditionNumbers *
numbers_of (const LrgConditionStore *self)
{
	return _lrg_condition_numbers (self->settings);
}

static gdouble
budget_of (const LrgConditionStore *self)
{
	return self->budget >= 0.0 ? self->budget : numbers_of (self)->budget_bytes;
}

static gdouble
spots_of (const LrgConditionStore *self)
{
	return self->spots_most >= 0.0 ? self->spots_most : numbers_of (self)->budget_spots;
}

/* What is remembered of a thing, and how; NULL when nothing is. */
static LrgConditionSettings *
settings_of (const LrgConditionStore *self,
             const Thing             *thing)
{
	return g_array_index (self->natures, Nature, thing->traits).settings;
}

/* Asks again what is on, for things that go by what the game as a whole says; whoever
 * added one for an object of its own adds it again. */
static void
ask_parts (LrgConditionStore *self,
           gboolean           all)
{
	guint i;

	if (!all && self->generation == lrg_substance_parts_get_generation ())
		return;
	self->generation = lrg_substance_parts_get_generation ();
	for (i = 0; i < self->natures->len; i++)
	{
		Nature                          *nature = &g_array_index (self->natures, Nature, i);
		g_autoptr(LrgConditionSettings)  now = NULL;

		if (!nature->general)
			continue;
		now = _lrg_condition_settings_for (nature->own != NULL ? nature->own : self->settings, NULL);
		if (!_lrg_condition_settings_equal (now, nature->settings))
			g_set_object (&nature->settings, now);
	}
	for (i = 0; i < self->things->len; i++)
	{
		const Thing *thing = &g_array_index (self->things, Thing, i);

		if (thing->awake != NULL && settings_of (self, thing) != NULL)
			lrg_condition_set_settings (thing->awake->condition, settings_of (self, thing));
	}
}

void
lrg_condition_store_set_settings (LrgConditionStore    *self,
                                  LrgConditionSettings *settings)
{
	g_return_if_fail (LRG_IS_CONDITION_STORE (self));
	g_return_if_fail (settings == NULL || LRG_IS_CONDITION_SETTINGS (settings));

	g_set_object (&self->settings, settings);
	ask_parts (self, TRUE);
}

LrgConditionSettings *
lrg_condition_store_get_settings (LrgConditionStore *self)
{
	g_return_val_if_fail (LRG_IS_CONDITION_STORE (self), NULL);
	return self->settings;
}

/* ==========================================================================
 * Memory
 * ========================================================================== */

static gpointer
key_of (guint32 id)
{
	return GUINT_TO_POINTER (id);
}

static Thing *
thing_of (LrgConditionStore *self,
          guint32            id)
{
	const guint at = GPOINTER_TO_UINT (g_hash_table_lookup (self->index, key_of (id)));

	return at != 0 ? &g_array_index (self->things, Thing, at - 1) : NULL;
}

static void
thing_remembers (LrgConditionStore *self,
                 guint32            id,
                 gboolean           remembered)
{
	Thing *thing = thing_of (self, id);

	if (thing != NULL)
		thing->remembered = remembered;
}

static Memo *
memo_of (LrgConditionStore *self,
         guint32            id)
{
	return g_hash_table_lookup (self->memos, key_of (id));
}

static void
memo_drop (LrgConditionStore *self,
           guint32            id)
{
	Memo *memo = memo_of (self, id);

	if (memo == NULL)
		return;
	self->memory -= sizeof (Memo) + memo->size;
	if (memo->keep != 0)
		self->kept -= sizeof (Memo) + memo->size;
	g_hash_table_remove (self->memos, key_of (id));
	thing_remembers (self, id, FALSE);
}

static Memo *
memo_put (LrgConditionStore *self,
          guint32            id,
          const guint8      *bytes,
          gsize              size,
          gdouble            seen,
          guint              best,
          gboolean           keep)
{
	Memo *memo = g_malloc (sizeof (Memo) + size);

	memo->size = (guint32) size;
	memo->seen = (gfloat) (seen - self->start);
	memo->best = (guint16) MIN (best, G_MAXUINT16);
	memo->keep = keep ? 1 : 0;
	memcpy (memo->bytes, bytes, size);
	memo_drop (self, id);
	g_hash_table_insert (self->memos, key_of (id), memo);
	self->memory += sizeof (Memo) + size;
	if (keep)
		self->kept += sizeof (Memo) + size;
	thing_remembers (self, id, TRUE);
	return memo;
}

static LrgCondition *
memo_read (LrgConditionStore   *self,
           const Memo          *memo,
           LrgConditionSurface *surface,
           gdouble              area)
{
	g_autoptr(GBytes) bytes = g_bytes_new_static (memo->bytes, memo->size);

	return lrg_condition_new_from_bytes (self->kinds, surface, area, bytes, NULL);
}

/* One of those awake: it is always there. */
static Thing *
awake_one (LrgConditionStore *self,
           guint              at)
{
	Thing *thing = thing_of (self, g_array_index (self->awake, guint32, at));

	g_assert (thing != NULL && thing->awake != NULL);
	return thing;
}

static LrgConditionHistory *
history_of (LrgConditionStore *self,
            const Thing       *thing)
{
	return self->places->pdata[thing->place];
}

static void
thing_advance (LrgConditionStore *self,
               const Thing       *thing,
               LrgCondition      *condition)
{
	LrgConditionFlows flows = { 0.0, 0.0, 0.0, 0.0 };
	gdouble          *dripped;

	if (settings_of (self, thing) == NULL)
		return;
	/* only the one that is kept: what somebody looked at has not happened */
	dripped = self->dripped != NULL && thing->awake != NULL && thing->awake->condition == condition ? g_hash_table_lookup (self->dripped, key_of (thing->id)) : NULL;
	lrg_condition_advance (condition, &g_array_index (self->natures, Nature, thing->traits).traits,
	                       history_of (self, thing), thing->shelter, self->now, dripped != NULL ? &flows : NULL);
	if (dripped != NULL)
		*dripped += flows.dripped;
	self->spots += _lrg_condition_take_work (condition);
}

gdouble
_lrg_condition_store_take_dripped (LrgConditionStore *self,
                                   guint32            id)
{
	gdouble *dripped;
	gdouble  kg;

	if (self->dripped == NULL)
		self->dripped = g_hash_table_new_full (NULL, NULL, NULL, g_free);
	dripped = g_hash_table_lookup (self->dripped, key_of (id));
	if (dripped == NULL)
	{
		dripped = g_new0 (gdouble, 1);
		g_hash_table_insert (self->dripped, key_of (id), dripped);
	}
	kg = *dripped;
	*dripped = 0.0;
	return kg;
}

/* What belongs to a condition besides what was remembered. */
static void
thing_dress (LrgConditionStore *self,
             const Thing       *thing,
             LrgCondition      *condition)
{
	const Pose *pose = g_hash_table_lookup (self->poses, key_of (thing->id));

	lrg_condition_set_seed (condition, thing->id);
	lrg_condition_set_settings (condition, settings_of (self, thing));
	if (pose != NULL)
		_lrg_condition_set_rows (condition, pose->rows, pose->n);
}

/* What it would be if nothing had ever happened to it. */
static LrgCondition *
thing_as_new (LrgConditionStore *self,
              const Thing       *thing)
{
	LrgCondition *condition;

	if (thing->surface != NULL)
		condition = lrg_condition_new_on (self->kinds, thing->surface, thing->born);
	else
		condition = lrg_condition_new (self->kinds, thing->area, thing->born);
	thing_dress (self, thing, condition);
	return condition;
}

/* The finest that is remembered. */
static guint
kept_most (const LrgConditionStore *self)
{
	return (guint) numbers_of (self)->finest_kept;
}

/* What is remembered, brought to now. */
static LrgCondition *
thing_recall (LrgConditionStore *self,
              const Thing       *thing)
{
	const Memo   *memo = memo_of (self, thing->id);
	LrgCondition *condition = NULL;

	if (memo != NULL)
		condition = memo_read (self, memo, thing->surface, thing->area);
	if (condition == NULL)
		condition = thing_as_new (self, thing);
	thing_dress (self, thing, condition);
	thing_advance (self, thing, condition);
	return condition;
}

static void
log_news (LrgConditionStore *self,
          const Thing       *thing,
          GByteArray        *bytes)
{
	News *news;

	if (self->replica)
	{
		g_byte_array_unref (bytes);
		return;
	}
	news = g_new0 (News, 1);
	news->serial = ++self->serial;
	news->everywhere = thing == NULL;
	if (thing != NULL)
	{
		memcpy (news->position, thing->position, sizeof news->position);
		news->id = thing->id;
	}
	news->bytes = g_byte_array_free_to_bytes (bytes);
	g_queue_push_tail (&self->news, news);
	while (self->news.length > LOG_LENGTH)
		news_free (g_queue_pop_head (&self->news));
}

/* Nobody can tell it from a thing nothing happened to. */
static gboolean
thing_is_explained (LrgConditionStore  *self,
                    const Thing        *thing,
                    const LrgCondition *condition)
{
	g_autoptr(LrgCondition) other = thing_as_new (self, thing);

	thing_advance (self, thing, other);
	return _lrg_condition_is_like (condition, other, 2.0);
}

/* Remembers what is awake, when something has happened to it.  Never finer than
 * somebody has seen it. */
static void
thing_commit (LrgConditionStore *self,
              Thing             *thing)
{
	Awake *awake = thing->awake;
	Memo  *memo;

	if (awake == NULL || !awake->touched)
		return;
	awake->touched = FALSE;
	memo = memo_of (self, thing->id);
	if (!awake->moved && (memo == NULL || memo->keep == 0) && thing_is_explained (self, thing, awake->condition))
	{
		if (memo != NULL)
			self->explained++;
		memo_drop (self, thing->id);
		return;
	}
	{
		g_autoptr(GBytes) bytes = NULL;
		const guint       detail = lrg_condition_get_detail (awake->condition);
		const guint       best = MAX (memo != NULL ? memo->best : 1, awake->want);
		const guint       kept = MIN (MAX (best, 1), kept_most (self));

		if (detail > kept)
		{
			g_autoptr(LrgCondition) coarse = lrg_condition_copy (awake->condition);

			lrg_condition_set_detail (coarse, kept);
			bytes = lrg_condition_to_bytes (coarse);
		}
		else
		{
			bytes = lrg_condition_to_bytes (awake->condition);
		}
		(void) memo_put (self, thing->id, g_bytes_get_data (bytes, NULL), g_bytes_get_size (bytes), self->now, best,
		                 memo != NULL && memo->keep != 0);
	}
}

static void log_settled (LrgConditionStore *self,
                         Thing             *thing);

/* The awake ones are in a list; a hole is filled with the last. */
static void
thing_sleep (LrgConditionStore *self,
             Thing             *thing)
{
	const guint at = thing->slot - 1;

	if (thing->awake == NULL)
		return;
	if (thing->awake->unsettled)
		log_settled (self, thing);
	thing_commit (self, thing);
	self->awake_bytes -= thing->awake->bytes;
	lrg_condition_free (thing->awake->condition);
	g_clear_pointer (&thing->awake, g_free);
	thing->slot = 0;
	if (at + 1 < self->awake->len)
	{
		Thing *last = awake_one (self, self->awake->len - 1);

		g_array_index (self->awake, guint32, at) = last->id;
		last->slot = at + 1;
	}
	g_array_set_size (self->awake, self->awake->len - 1);
}

static void
thing_wake (LrgConditionStore *self,
            Thing             *thing,
            guint              want)
{
	Awake *awake = g_new0 (Awake, 1);

	awake->condition = thing_recall (self, thing);
	awake->asked = awake->changed = -G_MAXDOUBLE;
	self->spots += _lrg_condition_has_spots (awake->condition) ? 8 * lrg_condition_get_detail (awake->condition) : 16;
	self->woken += _lrg_condition_has_spots (awake->condition) ? MAX (lrg_condition_get_detail (awake->condition), want) : 16;
	awake->want = want;
	awake->fade = 1.0f;
	awake->faded = self->now;
	if (lrg_condition_get_detail (awake->condition) != want)
		lrg_condition_set_detail (awake->condition, want);
	thing->awake = awake;
	g_array_append_val (self->awake, thing->id);
	thing->slot = self->awake->len;
}

/* ==========================================================================
 * Places and things
 * ========================================================================== */

guint
lrg_condition_store_add_place (LrgConditionStore *self)
{
	g_return_val_if_fail (LRG_IS_CONDITION_STORE (self), 0);

	if (self->places->len > G_MAXUINT16)
		return 0;
	g_ptr_array_add (self->places, lrg_condition_history_new (self->start));
	return self->places->len - 1;
}

LrgConditionHistory *
lrg_condition_store_get_history (LrgConditionStore *self,
                                 guint              place)
{
	g_return_val_if_fail (LRG_IS_CONDITION_STORE (self), NULL);
	return place < self->places->len ? self->places->pdata[place] : NULL;
}

static void
put_time (GByteArray *out,
          gdouble     time)
{
	_lrg_condition_put_uint (out, _lrg_condition_zigzag ((gint64) floor (time * 100.0 + 0.5)));
}

static gboolean
get_time (const guint8 **data,
          const guint8  *end,
          gdouble       *time)
{
	guint64 v;

	if (!_lrg_condition_get_uint (data, end, &v))
		return FALSE;
	*time = (gdouble) _lrg_condition_unzigzag (v) / 100.0;
	return fabs (*time) <= 1e12;
}

static GByteArray *
message (gchar what)
{
	GByteArray *out = g_byte_array_sized_new (32);

	g_byte_array_append (out, (const guint8 *) &what, 1);
	return out;
}

void
lrg_condition_store_set_weather (LrgConditionStore         *self,
                                 guint                      place,
                                 const LrgConditionWeather *weather)
{
	LrgConditionHistory *history;
	LrgConditionWeather  now;
	GByteArray          *out;
	guint                i;

	g_return_if_fail (LRG_IS_CONDITION_STORE (self));
	g_return_if_fail (weather != NULL);

	history = lrg_condition_store_get_history (self, place);
	if (history == NULL)
		return;
	lrg_condition_history_set (history, self->now, weather);
	lrg_condition_history_get_weather (history, &now);
	out = message ('W');
	put_time (out, self->now);
	_lrg_condition_put_uint (out, place);
	_lrg_condition_put_float (out, now.temperature);
	_lrg_condition_put_float (out, now.humidity);
	_lrg_condition_put_float (out, now.wind);
	_lrg_condition_put_float (out, now.rain);
	for (i = 0; i < LRG_CONDITION_N_EXTRA; i++)
		_lrg_condition_put_float (out, now.extra[i]);
	log_news (self, NULL, out);
}

/* A thing is not of it any more.  Its place in the list is taken by the next new one: a
 * thing that is told anew again and again would fill the memory else. */
static void
nature_leave (LrgConditionStore *self,
              guint              number)
{
	Nature *nature = &g_array_index (self->natures, Nature, number);

	if (--nature->users > 0)
		return;
	nature_clear (nature);
	nature->general = FALSE;
}

/* The number of what is all the same, for one more user. */
static guint
nature_number (LrgConditionStore        *self,
               const LrgConditionTraits *traits,
               LrgConditionSettings     *own,
               LrgConditionSettings     *settings,
               gboolean                  general)
{
	Nature nature = { 0 };
	guint  hole = self->natures->len;
	guint  i;

	for (i = 0; i < self->natures->len; i++)
	{
		Nature *known = &g_array_index (self->natures, Nature, i);

		if (known->users == 0)
		{
			hole = i;
			continue;
		}
		/* those of the game as a whole ask their own settings again when the parts change, so
		 * for them it must be the same object */
		if (known->general == general && (known->own == own || (!general && _lrg_condition_settings_equal (known->own, own)))
		    && _lrg_condition_settings_equal (known->settings, settings) && memcmp (&known->traits, traits, sizeof *traits) == 0)
		{
			known->users++;
			return i;
		}
	}
	nature.traits = *traits;
	nature.own = own != NULL ? g_object_ref (own) : NULL;
	nature.settings = g_object_ref (settings);
	nature.general = general;
	nature.users = 1;
	if (hole == self->natures->len)
		g_array_append_val (self->natures, nature);
	else
		g_array_index (self->natures, Nature, hole) = nature;
	return hole;
}

void
lrg_condition_store_add (LrgConditionStore       *self,
                         guint32                  id,
                         const LrgConditionThing *given)
{
	g_autoptr(LrgConditionSettings) settings = NULL;
	Thing   *thing;
	guint    nature;
	guint16  place;
	gfloat   shelter;
	gboolean moved = FALSE;
	guint    i;

	g_return_if_fail (LRG_IS_CONDITION_STORE (self));
	g_return_if_fail (given != NULL);
	g_return_if_fail (given->surface == NULL || LRG_IS_CONDITION_SURFACE (given->surface));
	g_return_if_fail (given->settings == NULL || LRG_IS_CONDITION_SETTINGS (given->settings));
	g_return_if_fail (given->owner == NULL || G_IS_OBJECT (given->owner));

	thing = thing_of (self, id);
	/* what nobody switched on takes nothing; what was remembered stays, for when it is on
	 * again */
	settings = _lrg_condition_settings_for (given->settings != NULL ? given->settings : self->settings, given->owner);
	if (settings == NULL)
	{
		if (thing != NULL)
			lrg_condition_store_remove (self, id, FALSE);
		return;
	}
	nature = nature_number (self, &given->traits, given->settings, settings, given->owner == NULL);
	/* what it is held against is what was made of the same words before */
	place = (guint16) (given->place < self->places->len ? given->place : 0);
	shelter = isfinite (given->shelter) ? (gfloat) CLAMP (given->shelter, 0.0, 1.0) : 0.0f;
	if (thing == NULL)
	{
		Thing none = { 0 };

		none.id = id;
		none.remembered = memo_of (self, id) != NULL;
		g_array_append_val (self->things, none);
		g_hash_table_insert (self->index, key_of (id), GUINT_TO_POINTER (self->things->len));
		thing = &g_array_index (self->things, Thing, self->things->len - 1);
	}
	else if (place == thing->place && shelter == thing->shelter && given->surface == thing->surface && nature == thing->traits)
	{
		nature_leave (self, nature);
	}
	else
	{
		/* what it went through where it was is worked out there */
		if (thing->awake == NULL)
			thing_wake (self, thing, thing->surface != NULL ? kept_most (self) : 1);
		else
			thing_advance (self, thing, thing->awake->condition);
		thing->awake->touched = TRUE;
		moved = TRUE;
	}
	for (i = 0; i < 3; i++)
		thing->position[i] = isfinite (given->position[i]) ? given->position[i] : 0.0f;
	thing->place = place;
	thing->shelter = shelter;
	if (moved)
		nature_leave (self, thing->traits);
	thing->traits = nature;
	thing->born = isfinite (given->born) ? CLAMP (given->born, -1e12, 1e12) : self->now;
	thing->area = isfinite (given->area) ? (gfloat) CLAMP (given->area, 1e-9, 1e12) : 1.0f;
	/* and held against what it would be had it always been here */
	if (moved && given->surface == thing->surface)
	{
		thing_sleep (self, thing);
	}
	else if (moved)
	{
		thing->awake->moved = TRUE;
		thing_sleep (self, thing);
	}
	g_set_object (&thing->surface, given->surface);
	if (thing->surface != NULL)
		thing->area = (gfloat) lrg_condition_surface_get_area (thing->surface);
}

void
lrg_condition_store_set_pose (LrgConditionStore *self,
                              guint32            id,
                              const gfloat      *matrices,
                              guint              n_parts,
                              const gfloat      *gravity)
{
	Thing *thing;
	Pose  *pose;

	g_return_if_fail (LRG_IS_CONDITION_STORE (self));

	thing = thing_of (self, id);
	if (thing == NULL)
		return;
	n_parts = matrices != NULL ? MIN (n_parts, 256) : 0;
	if (n_parts == 0)
	{
		g_hash_table_remove (self->poses, key_of (id));
	}
	else
	{
		g_autofree gfloat *rows = _lrg_condition_rows_new (matrices, n_parts, gravity);

		pose = g_hash_table_lookup (self->poses, key_of (id));
		if (pose == NULL || pose->n != n_parts)
		{
			pose = g_malloc (sizeof (Pose) + 4 * sizeof (gfloat) * n_parts);
			pose->n = n_parts;
			g_hash_table_insert (self->poses, key_of (id), pose);
		}
		memcpy (pose->rows, rows, 4 * sizeof (gfloat) * n_parts);
	}
	pose = g_hash_table_lookup (self->poses, key_of (id));
	if (thing->awake != NULL)
		_lrg_condition_set_rows (thing->awake->condition, pose != NULL ? pose->rows : NULL, pose != NULL ? pose->n : 0);
}

void
lrg_condition_store_move (LrgConditionStore *self,
                          guint32            id,
                          const gfloat      *position)
{
	Thing *thing;
	guint  i;

	g_return_if_fail (LRG_IS_CONDITION_STORE (self));
	g_return_if_fail (position != NULL);

	thing = thing_of (self, id);
	for (i = 0; thing != NULL && i < 3; i++)
		if (isfinite (position[i]))
			thing->position[i] = position[i];
}

void
lrg_condition_store_remove (LrgConditionStore *self,
                            guint32            id,
                            gboolean           forget)
{
	Thing *thing;
	guint  at;

	g_return_if_fail (LRG_IS_CONDITION_STORE (self));

	thing = thing_of (self, id);
	if (thing != NULL)
	{
		thing_sleep (self, thing);
		at = GPOINTER_TO_UINT (g_hash_table_lookup (self->index, key_of (id))) - 1;
		nature_leave (self, thing->traits);
		thing_clear (thing);
		g_hash_table_remove (self->index, key_of (id));
		g_hash_table_remove (self->poses, key_of (id));
		if (at + 1 < self->things->len)
		{
			*thing = g_array_index (self->things, Thing, self->things->len - 1);
			g_hash_table_insert (self->index, key_of (thing->id), GUINT_TO_POINTER (at + 1));
		}
		g_array_set_size (self->things, self->things->len - 1);
	}
	if (forget)
		memo_drop (self, id);
}

gboolean
lrg_condition_store_set_keep (LrgConditionStore *self,
                              guint32            id,
                              gboolean           keep)
{
	Thing *thing;
	Memo  *memo;

	g_return_val_if_fail (LRG_IS_CONDITION_STORE (self), FALSE);

	thing = thing_of (self, id);
	if (thing != NULL)
		thing_commit (self, thing);
	memo = memo_of (self, id);
	if (memo == NULL)
		return FALSE;
	if (keep && memo->keep == 0)
		self->kept += sizeof (Memo) + memo->size;
	else if (!keep && memo->keep != 0)
		self->kept -= sizeof (Memo) + memo->size;
	memo->keep = keep ? 1 : 0;
	return TRUE;
}

/* ==========================================================================
 * Time
 * ========================================================================== */

/* How finely the nearest player sees it: two spots to a pixel, in steps of four, down
 * to %LRG_CONDITION_COARSE; 0 when all of it is less than four pixels wide.  Who draws
 * it that far away asks lrg_condition_store_look() now and then. */
static guint
detail_seen (const Thing  *thing,
             const gfloat *eyes,
             gsize         n_eyes,
             const LrgConditionNumbers *numbers,
             gdouble       blur)
{
	gfloat  nearest = G_MAXFLOAT;
	gdouble spots;
	gdouble d;
	guint   detail = 1;
	gsize   i;

	for (i = 0; i < n_eyes; i++)
	{
		const gfloat x = eyes[3 * i] - thing->position[0];
		const gfloat y = eyes[3 * i + 1] - thing->position[1];
		const gfloat z = eyes[3 * i + 2] - thing->position[2];

		nearest = MIN (nearest, x * x + y * y + z * z);
	}
	d = MAX (sqrt (nearest) - 0.3 * sqrt (thing->area), 0.1) * numbers->pixel / numbers->spots_by_pixel * blur;
	spots = thing->area / (d * d);
	if (spots < LRG_CONDITION_COARSE)
		return 0;
	if (thing->surface == NULL)
		return 1;
	while (detail * 4 <= spots && detail < LRG_CONDITION_MAX_CELLS)
		detail *= 4;
	if (detail > numbers->finest)
		return (guint) numbers->finest;
	/* hardly less than all is all: to change it would only blur it */
	return 2 * detail > lrg_condition_surface_get_n_cells (thing->surface) ? LRG_CONDITION_MAX_CELLS : detail;
}

/* What is near moves; what is far, or alike everywhere, changes slowly to the eye. */
static gdouble
pace_of (const LrgConditionStore *self,
         const Awake             *awake)
{
	const LrgConditionNumbers *numbers = numbers_of (self);
	const guint                detail = lrg_condition_get_detail (awake->condition);

	if (!_lrg_condition_has_spots (awake->condition))
		return numbers->far_step;
	/* water runs and drips for seconds; then it creeps */
	if (self->now - awake->changed > numbers->quiet_time)
		return numbers->quiet_step;
	return detail > 1024 ? numbers->near_step : detail > 64 ? MIN (2.5 * numbers->near_step, numbers->far_step) : numbers->far_step;
}

/* Another detail, for what somebody comes to or goes from. */
static void
thing_set_detail (LrgConditionStore *self,
                  Thing             *thing,
                  guint              detail)
{
	Awake      *awake = thing->awake;
	const guint has = lrg_condition_get_detail (awake->condition);

	if (detail < has)
	{
		/* before it goes coarse, remember it as it was seen */
		thing_commit (self, thing);
		awake->want = detail;
		lrg_condition_set_detail (awake->condition, detail);
		return;
	}
	awake->want = detail;
	if (!awake->touched && memo_of (self, thing->id) != NULL)
	{
		/* the memory is finer than what is shown from afar */
		lrg_condition_free (awake->condition);
		awake->condition = thing_recall (self, thing);
		self->spots += 8 * lrg_condition_get_detail (awake->condition);
		self->woken += detail;
	}
	lrg_condition_set_detail (awake->condition, detail);
	awake->fade = 0.0f;
	awake->faded = self->now;
}

typedef struct
{
	guint32 id;
	gfloat  worth;
} Worth;

static gint
by_worth (gconstpointer a,
          gconstpointer b)
{
	const Worth *x = a;
	const Worth *y = b;

	if (x->worth != y->worth)
		return x->worth > y->worth ? -1 : 1;
	return x->id < y->id ? -1 : x->id > y->id;
}

/* Too much is remembered: what was not seen for long and takes most goes first, a
 * step at a time: a quarter of the spots, then one record, at last nothing. */
static void
keep_to_budget (LrgConditionStore *self)
{
	g_autoptr(GArray) order = NULL;
	GHashTableIter    iter;
	gpointer          key;
	gpointer          value;
	const gdouble     budget = budget_of (self);
	guint             i;

	/* where all of it is to be kept there is nothing to look for in each frame */
	if ((gdouble) self->memory <= budget || self->memory == self->kept)
		return;
	order = g_array_new (FALSE, FALSE, sizeof (Worth));
	g_hash_table_iter_init (&iter, self->memos);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		const Memo *memo = value;
		Worth       worth;

		if (memo->keep != 0)
			continue;
		worth.id = GPOINTER_TO_UINT (key);
		worth.worth = (gfloat) ((self->now - self->start - memo->seen + 60.0) * (sizeof (Memo) + memo->size));
		g_array_append_val (order, worth);
	}
	g_array_sort (order, by_worth);
	for (i = 0; i < order->len && i < 256 && (gdouble) self->memory > 0.9 * budget; i++)
	{
		const guint32            id = g_array_index (order, Worth, i).id;
		const Memo              *memo = memo_of (self, id);
		const gdouble            seen = memo->seen + self->start;
		const Thing             *thing = thing_of (self, id);
		g_autoptr(LrgCondition)  condition = NULL;
		guint                    detail;

		condition = memo_read (self, memo, thing != NULL ? thing->surface : NULL, thing != NULL ? thing->area : 1.0);
		detail = condition != NULL && thing != NULL && thing->surface != NULL ? lrg_condition_get_detail (condition) : 1;
		if (memo->best <= 1 || memo->size < 24 || condition == NULL)
		{
			memo_drop (self, id);
			self->forgotten++;
			continue;
		}
		{
			g_autoptr(GBytes) bytes = NULL;
			const guint       less = _lrg_condition_coarser (detail);

			lrg_condition_set_detail (condition, less);
			bytes = lrg_condition_to_bytes (condition);
			(void) memo_put (self, id, g_bytes_get_data (bytes, NULL), g_bytes_get_size (bytes), seen, less, FALSE);
			self->coarsened++;
		}
	}
}

/* What came out of it, for the players who worked it out alone. */
static void
log_settled (LrgConditionStore *self,
             Thing             *thing)
{
	g_autoptr(LrgCondition) coarse = NULL;
	g_autoptr(GBytes)       bytes = NULL;
	GByteArray             *out;

	if (self->replica)
		return;
	coarse = lrg_condition_copy (thing->awake->condition);
	lrg_condition_set_detail (coarse, MIN (lrg_condition_get_detail (coarse), LRG_CONDITION_COARSE));
	bytes = lrg_condition_to_bytes (coarse);
	out = message ('C');
	_lrg_condition_put_uint (out, thing->id);
	_lrg_condition_put_uint (out, g_bytes_get_size (bytes));
	g_byte_array_append (out, g_bytes_get_data (bytes, NULL), (guint) g_bytes_get_size (bytes));
	log_news (self, thing, out);
}

static void
count_bytes (LrgConditionStore *self,
             Awake             *awake)
{
	self->awake_bytes -= awake->bytes;
	awake->bytes = (guint32) lrg_condition_get_memory (awake->condition);
	self->awake_bytes += awake->bytes;
}

static void
update_awake (LrgConditionStore *self,
              Thing             *thing,
              const gfloat      *eyes,
              gsize              n_eyes)
{
	Awake        *awake = thing->awake;
	guint         has = lrg_condition_get_detail (awake->condition);
	const guint   sees = n_eyes > 0 ? detail_seen (thing, eyes, n_eyes, numbers_of (self), self->blur) : 0;
	const gdouble passed = self->now - awake->faded;
	guint         most = thing->surface != NULL ? lrg_condition_surface_get_n_cells (thing->surface) : 1;
	guint         want = MIN (MAX (sees, 1), most);
	Memo         *memo;

	if (settings_of (self, thing) == NULL)
	{
		/* switched off since */
		thing_sleep (self, thing);
		return;
	}
	/* one step of hysteresis, so that who walks to and fro changes nothing */
	if (want < has && want * 4 >= has && has < most && want > 1)
		want = has;
	if ((awake->touched || awake->unsettled) && self->now - awake->changed >= numbers_of (self)->settle_time)
	{
		if (lrg_condition_get_time (awake->condition) < self->now)
			thing_advance (self, thing, awake->condition);
		if (awake->unsettled)
			log_settled (self, thing);
		awake->unsettled = FALSE;
		thing_commit (self, thing);
	}
	/* a thing nothing happened to is worked out when somebody asks for it */
	if ((sees == 0 || !thing->remembered) && self->now - awake->asked > ASKED && !awake->touched && !awake->unsettled)
	{
		thing_sleep (self, thing);
		return;
	}
	memo = memo_of (self, thing->id);
	if (memo != NULL && sees > 0)
	{
		memo->seen = (gfloat) (self->now - self->start);
		memo->best = (guint16) MAX (memo->best, MIN (has, kept_most (self)));
	}

	if (want > has)
	{
		/* when many come into sight at once they get their detail one after the other */
		if (self->woken < numbers_of (self)->budget_waking)
			thing_set_detail (self, thing, want);
	}
	else if (want < has)
	{
		awake->fade = (gfloat) MAX (awake->fade - passed / numbers_of (self)->fade_time, 0.0);
		if (awake->fade <= 0.0f)
		{
			/* down by one step, which is what was shown last */
			has = MAX (_lrg_condition_coarser (has), want);
			thing_set_detail (self, thing, has);
			awake->fade = 1.0f;
		}
	}
	else
	{
		awake->fade = (gfloat) MIN (awake->fade + passed / numbers_of (self)->fade_time, 1.0);
	}
	awake->faded = self->now;
	count_bytes (self, awake);

	has = lrg_condition_get_detail (awake->condition);
	if (self->now - lrg_condition_get_time (awake->condition) >= pace_of (self, awake))
	{
		thing_advance (self, thing, awake->condition);
		self->spots += _lrg_condition_has_spots (awake->condition) ? has : 1;
	}
}

/* Asks of one thing in each update whether anybody could still tell that something
 * happened to it.  Water dries; the memory of it can go. */
static void
let_go (LrgConditionStore *self)
{
	guint i;

	for (i = 0; i < 8 && self->things->len > 0; i++)
	{
		g_autoptr(LrgCondition) condition = NULL;
		const Thing            *thing;
		const Memo             *memo;

		self->check = (self->check + 1) % self->things->len;
		thing = &g_array_index (self->things, Thing, self->check);
		memo = memo_of (self, thing->id);
		if (memo == NULL || memo->keep != 0 || settings_of (self, thing) == NULL || (thing->awake != NULL && thing->awake->touched))
			continue;
		condition = memo_read (self, memo, NULL, thing->area);
		if (condition != NULL && self->now - lrg_condition_get_time (condition) < CHECK_AGE)
			continue;
		if (condition != NULL)
		{
			g_autoptr(LrgCondition) new = lrg_condition_new (self->kinds, thing->area, thing->born);

			/* as one record first: that tells nearly always, and costs nothing */
			thing_dress (self, thing, condition);
			thing_dress (self, thing, new);
			thing_advance (self, thing, condition);
			thing_advance (self, thing, new);
			if (!_lrg_condition_is_like (condition, new, 2.0))
				break;
			g_clear_pointer (&condition, lrg_condition_free);
			condition = thing_recall (self, thing);
			self->spots += lrg_condition_get_detail (condition);
		}
		if (condition == NULL || thing_is_explained (self, thing, condition))
		{
			self->explained++;
			memo_drop (self, thing->id);
		}
		break;
	}
}

void
lrg_condition_store_update (LrgConditionStore *self,
                            gdouble            time,
                            const gfloat      *eyes,
                            gsize              n_floats)
{
	const gsize                n_eyes = n_floats / 3;
	const LrgConditionNumbers *numbers;
	gdouble                    most;
	guint                      n;
	guint                      i;

	g_return_if_fail (LRG_IS_CONDITION_STORE (self));
	g_return_if_fail (eyes != NULL || n_floats == 0);

	ask_parts (self, FALSE);
	numbers = numbers_of (self);
	most = spots_of (self);

	if (isfinite (time) && time > self->now)
		self->now = MIN (time, 1e12);
	self->spots = self->woken = 0;
	g_array_set_size (self->eyes, 0);
	if (n_eyes > 0)
		g_array_append_vals (self->eyes, eyes, (guint) (3 * n_eyes));

	/* those awake, as many as there is time for; the next update begins with the rest */
	n = MIN (self->awake->len, MAX (self->awake->len / 6, 128));
	for (i = 0; i < n && self->awake->len > 0 && self->spots < most; i++)
	{
		/* backwards: one that falls asleep is replaced by one that was seen */
		self->turn = self->turn == 0 || self->turn > self->awake->len ? self->awake->len - 1 : self->turn - 1;
		update_awake (self, awake_one (self, self->turn), eyes, n_eyes);
	}

	/* a part of the others: is somebody near? */
	if (n_eyes > 0 && self->things->len > 0)
	{
		const guint part = self->things->len / SWEEP + 1;

		for (i = 0; i < part && self->spots < most && self->woken < numbers->budget_waking; i++)
		{
			Thing *thing;
			guint  sees;

			self->sweep = (self->sweep + 1) % self->things->len;
			thing = &g_array_index (self->things, Thing, self->sweep);
			if (thing->awake != NULL || !thing->remembered || settings_of (self, thing) == NULL)
				continue;
			sees = detail_seen (thing, eyes, n_eyes, numbers_of (self), self->blur);
			if (sees > 0)
				thing_wake (self, thing, thing->surface != NULL ? MIN (sees, lrg_condition_surface_get_n_cells (thing->surface)) : 1);
		}
	}
	/* many players in many places: rather all of it a little coarser than too much */
	if (self->awake_bytes > numbers->awake_share * budget_of (self))
		self->blur = MIN (self->blur * 1.05, 64.0);
	else if (self->awake_bytes < numbers->awake_share * budget_of (self) / 2)
		self->blur = MAX (self->blur / 1.002, 1.0);
	let_go (self);
	keep_to_budget (self);
}

const LrgCondition *
lrg_condition_store_look (LrgConditionStore *self,
                          guint32            id)
{
	Thing *thing;

	g_return_val_if_fail (LRG_IS_CONDITION_STORE (self), NULL);

	ask_parts (self, FALSE);
	thing = thing_of (self, id);
	if (thing == NULL || settings_of (self, thing) == NULL)
		return NULL;
	if (thing->awake == NULL)
		thing_wake (self, thing, 1);
	thing->awake->asked = self->now;
	if (self->now - lrg_condition_get_time (thing->awake->condition) >= pace_of (self, thing->awake))
		thing_advance (self, thing, thing->awake->condition);
	return thing->awake->condition;
}

gdouble
lrg_condition_store_get_fade (LrgConditionStore *self,
                              guint32            id)
{
	const Thing *thing;

	g_return_val_if_fail (LRG_IS_CONDITION_STORE (self), 1.0);

	thing = thing_of (self, id);
	return thing != NULL && thing->awake != NULL ? thing->awake->fade : 1.0;
}

/* ==========================================================================
 * Things that happen
 * ========================================================================== */

/* Gets a thing ready to be changed: at least as fine as what is remembered. */
static Thing *
thing_to_change (LrgConditionStore *self,
                 guint32            id)
{
	Thing       *thing = thing_of (self, id);
	const Memo  *memo;
	guint        fine;
	guint        sees = 0;

	if (thing == NULL || settings_of (self, thing) == NULL)
		return NULL;
	memo = memo_of (self, id);
	/* who stands before it sees where it lands */
	if (self->eyes->len > 0)
		sees = detail_seen (thing, (const gfloat *) (gconstpointer) self->eyes->data, self->eyes->len / 3, numbers_of (self), self->blur);
	fine = MAX (LRG_CONDITION_COARSE, MAX (sees, memo != NULL ? MIN (memo->best, kept_most (self)) : 1));
	fine = thing->surface != NULL ? _lrg_condition_surface_detail (thing->surface, fine) : 1;
	if (thing->awake == NULL)
	{
		thing_wake (self, thing, 1);
	}
	else if (!(thing->awake->touched) && lrg_condition_get_detail (thing->awake->condition) < fine)
	{
		lrg_condition_free (thing->awake->condition);
		thing->awake->condition = thing_recall (self, thing);
	}
	else
	{
		thing_advance (self, thing, thing->awake->condition);
	}
	if (lrg_condition_get_detail (thing->awake->condition) < fine)
	{
		if (memo != NULL && !thing->awake->touched)
		{
			lrg_condition_free (thing->awake->condition);
			thing->awake->condition = thing_recall (self, thing);
		}
		lrg_condition_set_detail (thing->awake->condition, fine);
	}
	thing->awake->want = MAX (thing->awake->want, MIN (sees, fine));
	thing->awake->touched = thing->awake->unsettled = TRUE;
	thing->awake->changed = self->now;
	return thing;
}

/* What is switched off does not happen, and nobody is told. */
static gboolean
is_on (LrgConditionStore *self,
       guint32            id,
       gint               channel,
       gint               layer)
{
	const Thing          *thing;
	LrgConditionSettings *settings;

	ask_parts (self, FALSE);
	thing = thing_of (self, id);
	if (thing == NULL)
		return FALSE;
	settings = settings_of (self, thing);
	return settings != NULL && (channel < 0 || _lrg_condition_settings_channel (settings, self->kinds, (guint) channel))
	       && (layer < 0 || _lrg_condition_settings_layer (settings, self->kinds, (guint) layer));
}

static void
put_where (GByteArray   *out,
           const gfloat *position,
           gdouble       radius)
{
	const gboolean there = position != NULL && isfinite (position[0]) && isfinite (position[1]) && isfinite (position[2]);
	guint          i;

	/* millimetres; 0 is everywhere */
	_lrg_condition_put_uint (out, there && radius > 0.0 ? (guint64) CLAMP (ceil (radius * 1000.0), 1.0, 1e9) : 0);
	if (there && radius > 0.0)
		for (i = 0; i < 3; i++)
			_lrg_condition_put_uint (out, _lrg_condition_zigzag ((gint64) floor (CLAMP (position[i], -1e6f, 1e6f) * 1000.0 + 0.5)));
}

static gboolean
get_where (const guint8 **data,
           const guint8  *end,
           gfloat        *position,
           gdouble       *radius)
{
	guint64 v;
	guint   i;

	if (!_lrg_condition_get_uint (data, end, &v))
		return FALSE;
	*radius = (gdouble) v / 1000.0;
	if (v == 0)
		return TRUE;
	for (i = 0; i < 3; i++)
	{
		if (!_lrg_condition_get_uint (data, end, &v))
			return FALSE;
		position[i] = (gfloat) ((gdouble) _lrg_condition_unzigzag (v) / 1000.0);
	}
	return TRUE;
}

gdouble
lrg_condition_store_happen (LrgConditionStore *self,
                            guint32            id,
                            guint              channel,
                            const gfloat      *position,
                            gdouble            radius,
                            gdouble            amount)
{
	GByteArray *out;
	Thing      *thing;
	gdouble     found;

	g_return_val_if_fail (LRG_IS_CONDITION_STORE (self), 0.0);

	if (!isfinite (amount) || amount == 0.0 || lrg_condition_kinds_get_channel (self->kinds, channel) == NULL
	    || !is_on (self, id, (gint) channel, -1))
		return 0.0;
	thing = thing_to_change (self, id);
	if (thing == NULL)
		return 0.0;
	found = lrg_condition_add (thing->awake->condition, channel, position, radius, amount);
	out = message ('A');
	_lrg_condition_put_uint (out, id);
	_lrg_condition_put_uint (out, channel);
	put_where (out, position, radius);
	_lrg_condition_put_float (out, amount);
	log_news (self, thing, out);
	return found;
}

void
lrg_condition_store_add_layer (LrgConditionStore *self,
                               guint32            id,
                               guint              kind,
                               const gfloat      *position,
                               gdouble            radius,
                               gdouble            amount,
                               gdouble            wet)
{
	GByteArray *out;
	Thing      *thing;

	g_return_if_fail (LRG_IS_CONDITION_STORE (self));

	if (!(amount > 0.0) || !isfinite (amount) || lrg_condition_kinds_get_layer (self->kinds, kind) == NULL
	    || !is_on (self, id, -1, (gint) kind))
		return;
	thing = thing_to_change (self, id);
	if (thing == NULL)
		return;
	wet = isfinite (wet) ? CLAMP (wet, 0.0, 1.0) : 0.0;
	lrg_condition_add_layer (thing->awake->condition, kind, position, radius, amount, wet);
	out = message ('L');
	_lrg_condition_put_uint (out, id);
	_lrg_condition_put_uint (out, kind);
	put_where (out, position, radius);
	_lrg_condition_put_float (out, amount);
	_lrg_condition_put_uint (out, (guint64) (wet * 127.0 + 0.5));
	log_news (self, thing, out);
}

gdouble
lrg_condition_store_wipe (LrgConditionStore *self,
                          guint32            id,
                          const gfloat      *position,
                          gdouble            radius,
                          gdouble            amount)
{
	GByteArray *out;
	Thing      *thing;
	gdouble     off;

	g_return_val_if_fail (LRG_IS_CONDITION_STORE (self), 0.0);

	if (!(amount > 0.0) || !isfinite (amount))
		return 0.0;
	thing = thing_to_change (self, id);
	if (thing == NULL)
		return 0.0;
	off = lrg_condition_wipe (thing->awake->condition, position, radius, amount);
	out = message ('O');
	_lrg_condition_put_uint (out, id);
	put_where (out, position, radius);
	_lrg_condition_put_float (out, amount);
	log_news (self, thing, out);
	return off;
}

/* ==========================================================================
 * Saves
 * ========================================================================== */

static void
put_name (GByteArray  *out,
          const gchar *name)
{
	const gsize n = name != NULL ? MIN (strlen (name), 255) : 0;

	_lrg_condition_put_uint (out, n);
	if (n > 0)
		g_byte_array_append (out, (const guint8 *) name, (guint) n);
}

static gchar *
get_name (const guint8 **data,
          const guint8  *end)
{
	guint64 n;
	gchar  *name;

	if (!_lrg_condition_get_uint (data, end, &n) || n > 255 || (guint64) (end - *data) < n)
		return NULL;
	name = g_strndup ((const gchar *) *data, n);
	*data += n;
	return name;
}

static void
put_double (GByteArray *out,
            gdouble     value)
{
	guint64 bits;

	memcpy (&bits, &value, 8);
	bits = GUINT64_TO_LE (bits);
	g_byte_array_append (out, (const guint8 *) &bits, 8);
}

static gboolean
get_double (const guint8 **data,
            const guint8  *end,
            gdouble       *value)
{
	guint64 bits;

	if (end - *data < 8)
		return FALSE;
	memcpy (&bits, *data, 8);
	*data += 8;
	bits = GUINT64_FROM_LE (bits);
	memcpy (value, &bits, 8);
	return isfinite (*value);
}

static void
put_kinds (GByteArray        *out,
           LrgConditionKinds *kinds)
{
	const guint n = _lrg_condition_kinds_n_channels (kinds);
	const guint m = _lrg_condition_kinds_n_layers (kinds);
	guint       i;

	_lrg_condition_put_uint (out, n);
	for (i = 0; i < n; i++)
	{
		const LrgConditionChannel *def = lrg_condition_kinds_get_channel (kinds, i);

		put_name (out, def->name);
		put_name (out, def->unit);
		put_double (out, def->minimum);
		put_double (out, def->maximum);
		put_double (out, def->initial);
		put_double (out, def->precision);
		_lrg_condition_put_uint (out, (def->is_level ? 1 : 0) | (def->thins ? 2 : 0));
	}
	_lrg_condition_put_uint (out, m);
	for (i = 0; i < m; i++)
	{
		const LrgConditionLayerKind *kind = lrg_condition_kinds_get_layer (kinds, i);

		put_name (out, kind->name);
		put_double (out, kind->precision);
		put_double (out, kind->moisture);
		put_double (out, kind->wash);
		put_double (out, kind->wash_dry);
		put_double (out, kind->seal);
	}
}

/* The kinds as they were when it was saved. */
static LrgConditionKinds *
get_kinds (const guint8 **data,
           const guint8  *end)
{
	g_autoptr(LrgConditionKinds) kinds = _lrg_condition_kinds_new_empty ();
	guint64                      n;
	guint64                      flags;
	guint                        i;

	if (!_lrg_condition_get_uint (data, end, &n) || n > LRG_CONDITION_MAX_CHANNELS)
		return NULL;
	for (i = 0; i < n; i++)
	{
		LrgConditionChannel def = { 0 };
		g_autofree gchar   *name = get_name (data, end);
		g_autofree gchar   *unit = name != NULL ? get_name (data, end) : NULL;

		if (unit == NULL || !get_double (data, end, &def.minimum) || !get_double (data, end, &def.maximum)
		    || !get_double (data, end, &def.initial) || !get_double (data, end, &def.precision)
		    || !_lrg_condition_get_uint (data, end, &flags))
			return NULL;
		def.name = name;
		def.unit = unit;
		def.is_level = (flags & 1) != 0;
		def.thins = (flags & 2) != 0;
		if (lrg_condition_kinds_add_channel (kinds, &def, NULL, NULL, NULL, NULL) != (gint) i)
			return NULL;
	}
	if (!_lrg_condition_get_uint (data, end, &n) || n > LRG_CONDITION_MAX_CHANNELS)
		return NULL;
	for (i = 0; i < n; i++)
	{
		LrgConditionLayerKind kind = { 0 };
		g_autofree gchar     *name = get_name (data, end);

		if (name == NULL || !get_double (data, end, &kind.precision) || !get_double (data, end, &kind.moisture)
		    || !get_double (data, end, &kind.wash) || !get_double (data, end, &kind.wash_dry)
		    || !get_double (data, end, &kind.seal))
			return NULL;
		kind.name = name;
		if (lrg_condition_kinds_add_layer (kinds, &kind, NULL) != (gint) i)
			return NULL;
	}
	return g_steal_pointer (&kinds);
}

static GBytes *
squeeze (GByteArray *plain,
         gboolean    expand,
         gsize       most)
{
	g_autoptr(GConverter)    converter = NULL;
	g_autoptr(GByteArray)    in = plain;
	g_autoptr(GByteArray)    out = g_byte_array_new ();
	gsize                    at = 0;
	guint8                   buffer[16384];

	if (expand)
		converter = G_CONVERTER (g_zlib_decompressor_new (G_ZLIB_COMPRESSOR_FORMAT_RAW));
	else
		converter = G_CONVERTER (g_zlib_compressor_new (G_ZLIB_COMPRESSOR_FORMAT_RAW, 6));
	for (;;)
	{
		gsize            read = 0;
		gsize            written = 0;
		GConverterResult result = g_converter_convert (converter, in->data + at, in->len - at, buffer, sizeof buffer,
		                                               G_CONVERTER_INPUT_AT_END, &read, &written, NULL);

		if (result == G_CONVERTER_ERROR || out->len + written > most)
			return NULL;
		at += read;
		g_byte_array_append (out, buffer, (guint) written);
		if (result == G_CONVERTER_FINISHED)
			break;
	}
	return g_byte_array_free_to_bytes (g_steal_pointer (&out));
}

static gint
by_id (gconstpointer a,
       gconstpointer b)
{
	const guint32 x = *(const guint32 *) a;
	const guint32 y = *(const guint32 *) b;

	return x < y ? -1 : x > y;
}

static gboolean
is_near (const gfloat *a,
         const gfloat *b,
         gdouble       radius)
{
	const gdouble x = a[0] - b[0];
	const gdouble y = a[1] - b[1];
	const gdouble z = a[2] - b[2];

	return x * x + y * y + z * z <= radius * radius;
}

/* Any one byte that is another gives another sum (FNV-1a). */
static guint32
sum_of (const guint8 *data,
        gsize         size)
{
	guint32 sum = 2166136261u;
	gsize   i;

	for (i = 0; i < size; i++)
		sum = (sum ^ data[i]) * 16777619u;
	return sum;
}

/* Squeezes what write_plain() gave; that may be on another thread.  NULL for what nobody
 * could read again: more than @most bytes, or what write_plain() refused. */
static GBytes *
wrap (GByteArray *plain,
      gsize       most)
{
	g_autoptr(GBytes) small = NULL;
	GByteArray       *out;
	const guint8     *data;
	const guint8      version = VERSION;
	gsize             size;
	guint32           sum;

	if (plain == NULL)
		return NULL;
	if (plain->len > most)
	{
		g_byte_array_unref (plain);
		return NULL;
	}
	small = squeeze (plain, FALSE, G_MAXUINT32 - 64u);
	if (small == NULL)
		return NULL;
	out = g_byte_array_new ();
	data = g_bytes_get_data (small, &size);
	sum = GUINT32_TO_LE (sum_of (data, size));
	g_byte_array_append (out, (const guint8 *) MAGIC, 4);
	g_byte_array_append (out, &version, 1);
	g_byte_array_append (out, (const guint8 *) &sum, 4);
	g_byte_array_append (out, data, (guint) size);
	return g_byte_array_free_to_bytes (out);
}

static GByteArray *
write_plain (LrgConditionStore *self,
             const gfloat      *eye,
             gdouble            radius)
{
	g_autoptr(GArray) ids = g_array_new (FALSE, FALSE, sizeof (guint32));
	GByteArray       *plain = g_byte_array_sized_new ((guint) MIN (self->memory + self->memory / 4 + 4096, 64u << 20));
	GHashTableIter    iter;
	gpointer          key;
	guint32           last = 0;
	guint             pieces = 0;
	guint             i;

	for (i = 0; i < self->awake->len; i++)
		thing_commit (self, awake_one (self, i));
	g_hash_table_iter_init (&iter, self->memos);
	while (g_hash_table_iter_next (&iter, &key, NULL))
	{
		const guint32 id = GPOINTER_TO_UINT (key);
		const Thing  *thing = thing_of (self, id);

		/* what is off is not saved */
		if (thing != NULL && settings_of (self, thing) == NULL)
			continue;
		if (eye == NULL || (thing != NULL && is_near (thing->position, eye, radius)))
			g_array_append_val (ids, id);
	}
	g_array_sort (ids, by_id);
	for (i = 0; i < self->places->len; i++)
		pieces += lrg_condition_history_get_n_spells (self->places->pdata[i]);
	if (pieces > MOST_PIECES || ids->len > MOST_MEMOS)
	{
		g_byte_array_unref (plain);
		return NULL;
	}

	put_double (plain, self->start);
	put_double (plain, self->now);
	_lrg_condition_put_uint (plain, self->serial);
	put_kinds (plain, self->kinds);
	_lrg_condition_put_uint (plain, self->places->len);
	for (i = 0; i < self->places->len; i++)
		_lrg_condition_history_write (self->places->pdata[i], plain);
	_lrg_condition_put_uint (plain, ids->len);
	for (i = 0; i < ids->len; i++)
	{
		const guint32 id = g_array_index (ids, guint32, i);
		const Memo   *memo = memo_of (self, id);

		_lrg_condition_put_uint (plain, id - last);
		_lrg_condition_put_uint (plain, (guint64) memo->size << 1 | memo->keep);
		_lrg_condition_put_uint (plain, memo->best);
		/* in minutes: only for what to forget first */
		_lrg_condition_put_uint (plain, (guint64) MAX (memo->seen / 60.0f, 0.0f));
		g_byte_array_append (plain, memo->bytes, memo->size);
		last = id;
	}
	return plain;
}

GBytes *
lrg_condition_store_save (LrgConditionStore *self)
{
	g_return_val_if_fail (LRG_IS_CONDITION_STORE (self), NULL);
	return wrap (write_plain (self, NULL, 0.0), MOST_BYTES);
}

static void
save_on_thread (GTask        *task,
                gpointer      source,
                gpointer      data,
                GCancellable *cancellable)
{
	GBytes *bytes = wrap (data != NULL ? g_byte_array_ref (data) : NULL, MOST_BYTES);

	if (bytes == NULL)
		g_task_return_new_error (task, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_FULL, "more is remembered than a save can hold");
	else
		g_task_return_pointer (task, bytes, (GDestroyNotify) g_bytes_unref);
}

static void
plain_free (gpointer data)
{
	if (data != NULL)
		g_byte_array_unref (data);
}

void
lrg_condition_store_save_async (LrgConditionStore   *self,
                                GCancellable        *cancellable,
                                GAsyncReadyCallback  callback,
                                gpointer             user_data)
{
	g_autoptr(GTask) task = NULL;

	g_return_if_fail (LRG_IS_CONDITION_STORE (self));

	task = g_task_new (self, cancellable, callback, user_data);
	g_task_set_source_tag (task, lrg_condition_store_save_async);
	/* as it is now; what takes long needs nothing of the store */
	g_task_set_task_data (task, write_plain (self, NULL, 0.0), plain_free);
	g_task_run_in_thread (task, save_on_thread);
}

GBytes *
lrg_condition_store_save_finish (LrgConditionStore  *self,
                                 GAsyncResult       *result,
                                 GError            **error)
{
	g_return_val_if_fail (g_task_is_valid (result, self), NULL);
	return g_task_propagate_pointer (G_TASK (result), error);
}

GBytes *
lrg_condition_store_write_around (LrgConditionStore *self,
                                  const gfloat      *eye,
                                  gdouble            radius,
                                  guint64           *since)
{
	GBytes *bytes;

	g_return_val_if_fail (LRG_IS_CONDITION_STORE (self), NULL);
	g_return_val_if_fail (eye != NULL, NULL);
	bytes = wrap (write_plain (self, eye, isfinite (radius) ? radius : 1e9), MOST_NEWS);
	if (bytes == NULL)
		g_warning ("more is remembered around a player than can be sent: take a smaller radius");
	else if (since != NULL)
		*since = self->serial;
	return bytes;
}

/* Numbers of channels as they were to what they are; adds those that are missing. */
static gboolean
map_kinds (LrgConditionStore *self,
           LrgConditionKinds *old,
           guint             *channels,
           guint             *layers)
{
	gboolean same = TRUE;
	guint    i;

	for (i = 0; i < _lrg_condition_kinds_n_channels (old); i++)
	{
		LrgConditionChannel def = *lrg_condition_kinds_get_channel (old, i);
		gint                at = lrg_condition_kinds_find_channel (self->kinds, def.name);

		if (at < 0)
		{
			def.law = LRG_CONDITION_LAW_NONE;
			at = lrg_condition_kinds_add_channel (self->kinds, &def, NULL, NULL, NULL, NULL);
		}
		channels[i] = at < 0 ? G_MAXUINT : (guint) at;
		same &= at == (gint) i && lrg_condition_kinds_get_channel (self->kinds, i)->precision == def.precision
		        && lrg_condition_kinds_get_channel (self->kinds, i)->initial == def.initial;
	}
	for (i = 0; i < _lrg_condition_kinds_n_layers (old); i++)
	{
		const LrgConditionLayerKind *kind = lrg_condition_kinds_get_layer (old, i);
		gint                         at = lrg_condition_kinds_find_layer (self->kinds, kind->name);

		if (at < 0)
			at = lrg_condition_kinds_add_layer (self->kinds, kind, NULL);
		layers[i] = at < 0 ? G_MAXUINT : (guint) at;
		same &= at == (gint) i && lrg_condition_kinds_get_layer (self->kinds, i)->precision == kind->precision;
	}
	return same;
}

typedef struct
{
	guint32 id;
	Memo   *memo;
} Read;

static void
read_free (gpointer data)
{
	g_free (((Read *) data)->memo);
}

/* Nothing has happened to anything, at @now: what comes next is of another world. */
static void
forget_all (LrgConditionStore *self,
            gdouble            start,
            gdouble            now)
{
	guint i;

	while (self->awake->len > 0)
	{
		Thing *thing = awake_one (self, self->awake->len - 1);

		/* neither remembered nor told to anybody */
		thing->awake->touched = thing->awake->unsettled = FALSE;
		thing_sleep (self, thing);
	}
	g_hash_table_remove_all (self->memos);
	self->memory = self->kept = 0;
	self->start = start;
	self->now = now;
	for (i = 0; i < self->things->len; i++)
	{
		Thing *thing = &g_array_index (self->things, Thing, i);

		thing->remembered = FALSE;
		/* it was there then, or it would stand still until its time comes */
		thing->born = MIN (thing->born, now);
	}
	/* what is on its way is of the world that was; who has it gets all of this one */
	g_queue_clear_full (&self->news, news_free);
	g_queue_init (&self->news);
	self->loaded = ++self->serial;
}

gdouble
_lrg_condition_store_get_time (LrgConditionStore *self)
{
	return self->now;
}

void
_lrg_condition_store_forget (LrgConditionStore *self,
                             gdouble            time)
{
	guint i;

	time = isfinite (time) ? CLAMP (time, -1e12, 1e12) : self->now;
	forget_all (self, time, time);
	for (i = 0; i < self->places->len; i++)
	{
		g_object_unref (self->places->pdata[i]);
		self->places->pdata[i] = lrg_condition_history_new (time);
	}
}

static gboolean
read_all (LrgConditionStore  *self,
          GBytes             *bytes,
          gboolean            instead,
          gsize               most,
          GError            **error)
{
	g_autoptr(GBytes)            plain = NULL;
	g_autoptr(LrgConditionKinds) old = NULL;
	g_autoptr(GPtrArray)         places = g_ptr_array_new_with_free_func (g_object_unref);
	g_autoptr(GArray)            memos = g_array_new (FALSE, TRUE, sizeof (Read));
	const guint8                *data;
	const guint8                *end;
	const gchar                 *wrong = "it is broken";
	gsize                        size;
	gdouble                      start;
	gdouble                      now;
	guint64                      serial;
	guint64                      n;
	guint64                      v;
	guint32                      id = 0;
	guint                        pieces = 0;
	guint                        channels[LRG_CONDITION_MAX_CHANNELS];
	guint                        layers[LRG_CONDITION_MAX_CHANNELS];
	gboolean                     same;
	guint                        i;

	g_array_set_clear_func (memos, read_free);
	data = g_bytes_get_data (bytes, &size);
	if (size < 10 || memcmp (data, MAGIC, 4) != 0)
	{
		wrong = "it is none";
		goto broken;
	}
	if (data[4] != VERSION)
	{
		wrong = "it is of another version";
		goto broken;
	}
	{
		GByteArray *in;
		guint32     sum;

		memcpy (&sum, data + 5, 4);
		if (GUINT32_FROM_LE (sum) != sum_of (data + 9, size - 9))
			goto broken;
		in = g_byte_array_new ();
		g_byte_array_append (in, data + 9, (guint) (size - 9));
		plain = squeeze (in, TRUE, most);
	}
	if (plain == NULL)
		goto broken;
	data = g_bytes_get_data (plain, &size);
	end = data + size;
	if (!get_double (&data, end, &start) || !get_double (&data, end, &now) || !(now >= start) || fabs (now) > 1e12
	    || fabs (start) > 1e12 || !_lrg_condition_get_uint (&data, end, &serial))
		goto broken;
	old = get_kinds (&data, end);
	if (old == NULL || !_lrg_condition_get_uint (&data, end, &n) || n > G_MAXUINT16 + 1u || n == 0)
		goto broken;
	for (i = 0; i < n; i++)
	{
		LrgConditionHistory *history = lrg_condition_history_new (0.0);

		g_ptr_array_add (places, history);
		if (!_lrg_condition_history_read (history, &data, end))
			goto broken;
		pieces += lrg_condition_history_get_n_spells (history);
		if (pieces > MOST_PIECES)
			goto broken;
	}
	if (!_lrg_condition_get_uint (&data, end, &n) || n > MOST_MEMOS)
		goto broken;
	for (i = 0; i < n; i++)
	{
		guint64                 length;
		guint64                 best;
		guint64                 seen;
		Read                    read;
		g_autoptr(LrgCondition) check = NULL;

		if (!_lrg_condition_get_uint (&data, end, &v) || !_lrg_condition_get_uint (&data, end, &length)
		    || !_lrg_condition_get_uint (&data, end, &best) || !_lrg_condition_get_uint (&data, end, &seen)
		    || (length >> 1) > (guint64) (end - data) || (i > 0 && v == 0) || v > G_MAXUINT32 - id)
			goto broken;
		id += (guint32) v;
		read.id = id;
		read.memo = g_malloc (sizeof (Memo) + (gsize) (length >> 1));
		read.memo->size = (guint32) (length >> 1);
		read.memo->keep = (guint8) (length & 1);
		read.memo->best = (guint16) MIN (best, kept_most (self));
		read.memo->seen = (gfloat) MIN ((gdouble) seen * 60.0, 1e12);
		memcpy (read.memo->bytes, data, read.memo->size);
		data += read.memo->size;
		g_array_append_val (memos, read);
		{
			g_autoptr(GBytes) one = g_bytes_new_static (read.memo->bytes, read.memo->size);

			check = lrg_condition_new_from_bytes (old, NULL, 1.0, one, NULL);
		}
		if (check == NULL)
			goto broken;
	}
	if (data != end)
		goto broken;

	/* it is good: from here on nothing fails */
	if (instead)
	{
		/* it goes on from there: a broken file must not bring it to its end */
		self->serial = MAX (self->serial, MIN (serial, (guint64) G_MAXINT64));
		forget_all (self, start, now);
	}
	while (self->awake->len > 0)
		thing_sleep (self, awake_one (self, self->awake->len - 1));
	for (i = 0; i < places->len; i++)
		if (i < self->places->len)
			g_set_object ((LrgConditionHistory **) &self->places->pdata[i], places->pdata[i]);
		else
			g_ptr_array_add (self->places, g_object_ref (places->pdata[i]));
	same = map_kinds (self, old, channels, layers);
	for (i = 0; i < memos->len; i++)
	{
		const Read *read = &g_array_index (memos, Read, i);
		gdouble     seen = read->memo->seen + start;

		if (same)
		{
			(void) memo_put (self, read->id, read->memo->bytes, read->memo->size, seen, read->memo->best, read->memo->keep != 0);
		}
		else
		{
			g_autoptr(GBytes) one = g_bytes_new_static (read->memo->bytes, read->memo->size);
			g_autoptr(GBytes) other = _lrg_condition_translate (one, old, self->kinds, channels, layers);

			if (other != NULL)
				(void) memo_put (self, read->id, g_bytes_get_data (other, NULL), g_bytes_get_size (other), seen, read->memo->best,
				                 read->memo->keep != 0);
		}
	}
	return TRUE;

broken:
	g_set_error (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_CORRUPT, "the memory of a world cannot be read: %s", wrong);
	return FALSE;
}

gboolean
lrg_condition_store_load (LrgConditionStore  *self,
                          GBytes             *bytes,
                          GError            **error)
{
	g_return_val_if_fail (LRG_IS_CONDITION_STORE (self), FALSE);
	g_return_val_if_fail (bytes != NULL, FALSE);
	return read_all (self, bytes, TRUE, MOST_BYTES, error);
}

/* ==========================================================================
 * Other players
 * ========================================================================== */

GBytes *
lrg_condition_store_write_news (LrgConditionStore *self,
                                const gfloat      *eye,
                                gdouble            radius,
                                guint64           *since)
{
	GByteArray *out = NULL;
	const News *first;
	GList      *l;

	g_return_val_if_fail (LRG_IS_CONDITION_STORE (self), NULL);
	g_return_val_if_fail (eye != NULL && since != NULL, NULL);

	first = g_queue_peek_head (&self->news);
	if (*since < self->loaded)
	{
		/* another world was loaded: he forgets what he knows, or what is not in it would
		 * stay with him for ever */
		g_autoptr(GBytes) all = lrg_condition_store_write_around (self, eye, radius, since);

		if (all == NULL)
			return NULL;
		out = message ('F');
		g_byte_array_append (out, g_bytes_get_data (all, NULL), (guint) g_bytes_get_size (all));
		return g_byte_array_free_to_bytes (out);
	}
	if (*since >= self->serial)
		return NULL;
	if (first == NULL || *since + 1 < first->serial)
	{
		/* he has missed too much */
		return lrg_condition_store_write_around (self, eye, radius, since);
	}
	/* what is new is at the end */
	for (l = self->news.tail; l != NULL && ((News *) l->data)->serial > *since; l = l->prev)
		;
	for (l = l != NULL ? l->next : self->news.head; l != NULL; l = l->next)
	{
		const News *news = l->data;
		gsize       size;
		const void *data = g_bytes_get_data (news->bytes, &size);

		if (!news->everywhere && !is_near (news->position, eye, radius))
			continue;
		if (out == NULL)
			out = g_byte_array_new ();
		g_byte_array_append (out, data, (guint) size);
	}
	*since = self->serial;
	return out != NULL ? g_byte_array_free_to_bytes (out) : NULL;
}

/* The host says how it came out.  Who has the same but for a little keeps his own,
 * which is finer. */
static void
settle (LrgConditionStore *self,
        guint32            id,
        GBytes            *bytes)
{
	Thing                  *thing = thing_of (self, id);
	g_autoptr(LrgCondition) his = NULL;
	g_autoptr(LrgCondition) mine = NULL;

	if (thing == NULL || settings_of (self, thing) == NULL)
	{
		/* for when it is there, or on */
		if (thing != NULL && thing->awake != NULL)
		{
			thing->awake->touched = FALSE;
			thing_sleep (self, thing);
		}
		(void) memo_put (self, id, g_bytes_get_data (bytes, NULL), g_bytes_get_size (bytes), self->now, LRG_CONDITION_COARSE, FALSE);
		return;
	}
	his = lrg_condition_new_from_bytes (self->kinds, thing->surface, thing->area, bytes, NULL);
	if (his == NULL)
		return;
	/* it may stay here for long: it goes by the settings of this game, and as it is held */
	thing_dress (self, thing, his);
	thing_advance (self, thing, his);
	if (thing->awake == NULL)
		thing_wake (self, thing, 1);
	else
		thing_advance (self, thing, thing->awake->condition);
	if (!thing->awake->touched && memo_of (self, id) != NULL)
		mine = thing_recall (self, thing);
	else
		mine = lrg_condition_copy (thing->awake->condition);
	lrg_condition_set_detail (mine, MIN (lrg_condition_get_detail (mine), lrg_condition_get_detail (his)));
	if (_lrg_condition_is_close (mine, his, 0.05))
		return;
	lrg_condition_free (thing->awake->condition);
	thing->awake->condition = g_steal_pointer (&his);
	thing->awake->touched = TRUE;
	thing->awake->changed = self->now;
}

gboolean
lrg_condition_store_apply (LrgConditionStore  *self,
                           GBytes             *bytes,
                           GError            **error)
{
	const guint8 *data;
	const guint8 *end;
	gsize         size;

	g_return_val_if_fail (LRG_IS_CONDITION_STORE (self), FALSE);
	g_return_val_if_fail (bytes != NULL, FALSE);

	self->replica = TRUE;
	data = g_bytes_get_data (bytes, &size);
	end = data + size;
	if (size >= 4 && memcmp (data, MAGIC, 4) == 0)
		return read_all (self, bytes, FALSE, MOST_NEWS, error);
	if (size >= 1 && *data == 'F')
	{
		g_autoptr(GBytes) all = g_bytes_new_from_bytes (bytes, 1, size - 1);

		return read_all (self, all, TRUE, MOST_NEWS, error);
	}
	while (data < end)
	{
		const gchar what = (gchar) *data++;
		guint64     id;
		guint64     channel = 0;
		guint64     v;
		gfloat      position[3];
		gdouble     radius;
		gdouble     amount;

		if (what == 'W')
		{
			LrgConditionWeather weather;
			LrgConditionHistory *history;
			gdouble             time;
			guint               i;

			if (!get_time (&data, end, &time) || !_lrg_condition_get_uint (&data, end, &v)
			    || !_lrg_condition_get_float (&data, end, &weather.temperature)
			    || !_lrg_condition_get_float (&data, end, &weather.humidity)
			    || !_lrg_condition_get_float (&data, end, &weather.wind) || !_lrg_condition_get_float (&data, end, &weather.rain))
				goto broken;
			for (i = 0; i < LRG_CONDITION_N_EXTRA; i++)
				if (!_lrg_condition_get_float (&data, end, &weather.extra[i]))
					goto broken;
			history = v <= G_MAXUINT16 ? lrg_condition_store_get_history (self, (guint) v) : NULL;
			if (history != NULL)
				lrg_condition_history_set (history, time, &weather);
			continue;
		}
		if (!_lrg_condition_get_uint (&data, end, &id) || id > G_MAXUINT32)
			goto broken;
		if (what == 'C')
		{
			g_autoptr(GBytes) one = NULL;

			if (!_lrg_condition_get_uint (&data, end, &v) || v > (guint64) (end - data))
				goto broken;
			one = g_bytes_new (data, v);
			data += v;
			{
				g_autoptr(LrgCondition) check = lrg_condition_new_from_bytes (self->kinds, NULL, 1.0, one, error);

				if (check == NULL)
					return FALSE;
			}
			settle (self, (guint32) id, one);
			continue;
		}
		if ((what == 'A' || what == 'L') && (!_lrg_condition_get_uint (&data, end, &channel) || channel >= LRG_CONDITION_MAX_CHANNELS))
			goto broken;
		if ((what != 'A' && what != 'L' && what != 'O') || !get_where (&data, end, position, &radius)
		    || !_lrg_condition_get_float (&data, end, &amount))
			goto broken;
		if (what == 'A')
		{
			(void) lrg_condition_store_happen (self, (guint32) id, (guint) channel, radius > 0.0 ? position : NULL, radius, amount);
		}
		else if (what == 'O')
		{
			(void) lrg_condition_store_wipe (self, (guint32) id, radius > 0.0 ? position : NULL, radius, amount);
		}
		else
		{
			if (!_lrg_condition_get_uint (&data, end, &v) || v > 127)
				goto broken;
			lrg_condition_store_add_layer (self, (guint32) id, (guint) channel, radius > 0.0 ? position : NULL, radius, amount,
			                               (gdouble) v / 127.0);
		}
	}
	return TRUE;

broken:
	g_set_error_literal (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_CORRUPT, "news of things that cannot be read");
	return FALSE;
}

void
lrg_condition_store_get_stats (LrgConditionStore *self,
                               LrgConditionStats *stats)
{
	guint i;

	g_return_if_fail (LRG_IS_CONDITION_STORE (self));
	g_return_if_fail (stats != NULL);

	memset (stats, 0, sizeof *stats);
	stats->things = self->things->len;
	stats->awake = self->awake->len;
	stats->remembered = g_hash_table_size (self->memos);
	/* a hash table of GLib has a power of two of places, of 12 bytes for small keys
	 * and of 20 with pointers */
	stats->thing_bytes = (sizeof (Thing) + 20) * (gsize) self->things->len;
	stats->memory_bytes = self->memory + 20 * (gsize) stats->remembered;
	for (i = 0; i < self->awake->len; i++)
	{
		const Thing *thing = awake_one (self, i);

		stats->awake_bytes += sizeof (Awake) + sizeof (guint32) + lrg_condition_get_memory (thing->awake->condition);
	}
	for (i = 0; i < self->places->len; i++)
		stats->place_bytes += _lrg_condition_history_memory (self->places->pdata[i]);
	stats->spots = self->spots;
	stats->coarsened = self->coarsened;
	stats->forgotten = self->forgotten;
	stats->explained = self->explained;
}
