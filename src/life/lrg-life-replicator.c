/* lrg-life-replicator.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLifeReplicator and LrgLifeReplica.
 *
 * The state of one creature is little endian, as LrgStateBuffer writes: "LCRE" (u32), the
 * version (u8), its species and its name (strings), f32 velocity x, y, z, f32 heading x, z,
 * u8 how well it is (0 to 100), u8 what it can be seen to do, u8 flags (1 alive, 2 busy).
 * Where it is stands in the page.
 *
 * What it can be seen to do is not what it does: one that walks to its food, to its prey or
 * to its friend is one that walks.  Nothing else of it leaves the server.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../replay/lrg-state-buffer.h"
#include "lrg-life-private.h"
#include "lrg-life-replicator.h"

#define REPLICA_KEY   "lrg-life-replica"
#define MAGIC         0x4552434cu          /* LCRE */
#define VERSION       1u                   /* another one for each change of what is sent */
#define PAGE          "(ta(ttddday)at)"
#define FLAG_ALIVE    (1u << 0)
#define FLAG_BUSY     (1u << 1)
#define MOST_NAME     1024u
#define MOST_UNKNOWN  64u                  /* species that are warned of */
#define FASTEST       1000.0               /* m/s */
#define SOUND         0.7                  /* healthier than that it does not limp */

/* The guests go on as they were told last, so little has to be sent of who goes straight. */
#define OFF_BY        0.1                  /* m */
#define FASTER_BY     0.15                 /* m/s */
#define TURNED_BY     0.995                /* cosine: 6 degrees */
#define STILL         0.05                 /* m/s: slower than that it stands */
#define AGAIN         (0.5 * LIFE_UNTOLD)  /* s: one that goes is told of in any case */

typedef struct
{
	gdouble  at[3];
	gdouble  velocity[3];
	gdouble  heading[2];
	guint    health;
	guint    action;
	guint    flags;
	gdouble  ago;              /* s */
	guint    pass;             /* the last update in which it was there */
} Sent;

struct _LrgLifeReplicator
{
	GObject           parent_instance;

	LrgLife          *life;
	LrgMmoReplicator *pages;
	gchar            *zone;
	guint64           first;
	guint             pass;
	GHashTable       *sent;    /* id -> Sent */
	GHashTable       *hidden;  /* ids */
};

G_DEFINE_FINAL_TYPE (LrgLifeReplicator, lrg_life_replicator, G_TYPE_OBJECT)

struct _LrgLifeReplica
{
	GObject     parent_instance;

	LrgLife    *life;
	guint64     first;
	guint64     sequence;
	GHashTable *here;          /* number there -> number here */
	GHashTable *there;         /* and back */
	GHashTable *made;          /* numbers here of those that it has put there itself */
	GHashTable *unknown;       /* species */
	GHashTable *last;          /* number there -> Seen, as it was told last */
};

G_DEFINE_FINAL_TYPE (LrgLifeReplica, lrg_life_replica, G_TYPE_OBJECT)

/* ==========================================================================
 * The server
 * ========================================================================== */

/* What somebody who looks at it can tell of what it does */
static guint
find_visible (const Creature *c)
{
	switch (c->action)
	{
	case LRG_LIFE_ACTION_EAT:
	case LRG_LIFE_ACTION_DRINK:
	case LRG_LIFE_ACTION_SLEEP:
	case LRG_LIFE_ACTION_SHELTER:
	case LRG_LIFE_ACTION_HIDE:
	case LRG_LIFE_ACTION_WORK:
		return c->busy ? c->action : LRG_LIFE_ACTION_STAND;
	case LRG_LIFE_ACTION_WATCH:
	case LRG_LIFE_ACTION_FLEE:
		/* its head is up in both */
		return LRG_LIFE_ACTION_WATCH;
	default:
		return LRG_LIFE_ACTION_STAND;
	}
}

static void
look (const Creature *c,
      Sent           *out)
{
	guint k;

	memset (out, 0, sizeof *out);
	for (k = 0; k < 3; k++)
	{
		out->at[k] = c->at[k];
		out->velocity[k] = CLAMP (c->velocity[k], -FASTEST, FASTEST);
	}
	out->heading[0] = c->heading[0];
	out->heading[1] = c->heading[2];
	/* a limp is seen, a scratch is not */
	out->health = !c->alive ? 0u : c->health >= SOUND ? 100u : MAX ((guint) (c->health * 20.0 + 0.5) * 5u, 5u);
	out->action = c->alive ? find_visible (c) : LRG_LIFE_ACTION_STAND;
	out->flags = (c->alive ? FLAG_ALIVE : 0u) | (out->action != LRG_LIFE_ACTION_STAND && c->busy ? FLAG_BUSY : 0u);
}

/* Whether a guest that goes on by @before has it right still */
static gboolean
is_right (const Sent *before,
          const Sent *now)
{
	gdouble off = 0.0;
	gdouble faster = 0.0;
	gdouble speed = 0.0;
	guint   k;

	if (before->health != now->health || before->action != now->action || before->flags != now->flags)
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		const gdouble by = now->at[k] - before->at[k] - before->velocity[k] * before->ago;

		off += by * by;
		faster += (now->velocity[k] - before->velocity[k]) * (now->velocity[k] - before->velocity[k]);
		speed += before->velocity[k] * before->velocity[k];
	}
	if (off > OFF_BY * OFF_BY || faster > FASTER_BY * FASTER_BY || (speed > STILL * STILL && before->ago >= AGAIN))
		return FALSE;
	return before->heading[0] * now->heading[0] + before->heading[1] * now->heading[1] >= TURNED_BY;
}

static GBytes *
write_creature (LrgLifeReplicator *self,
                const Creature    *c,
                const Sent        *now)
{
	g_autoptr(LrgStateBuffer) out = lrg_state_buffer_new ();
	guint                     k;

	lrg_state_buffer_write_uint32 (out, MAGIC);
	lrg_state_buffer_write_uint8 (out, VERSION);
	lrg_state_buffer_write_string (out, lrg_species_get_name (g_array_index (self->life->species, Kind, c->species).species));
	lrg_state_buffer_write_string (out, c->name != NULL ? c->name : "");
	for (k = 0; k < 3; k++)
		lrg_state_buffer_write_float (out, (gfloat) now->velocity[k]);
	for (k = 0; k < 2; k++)
		lrg_state_buffer_write_float (out, (gfloat) now->heading[k]);
	lrg_state_buffer_write_uint8 (out, (guint8) now->health);
	lrg_state_buffer_write_uint8 (out, (guint8) now->action);
	lrg_state_buffer_write_uint8 (out, (guint8) now->flags);
	return lrg_state_buffer_to_bytes (out);
}

gboolean
lrg_life_replicator_update (LrgLifeReplicator  *self,
                            gdouble             seconds,
                            GError            **error)
{
	GHashTableIter iter;
	gpointer       id;
	gpointer       value;
	gboolean       ok = TRUE;
	guint          i;

	g_return_val_if_fail (LRG_IS_LIFE_REPLICATOR (self), FALSE);
	g_return_val_if_fail (seconds >= 0.0 && isfinite (seconds), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	self->pass++;
	g_hash_table_iter_init (&iter, self->sent);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		((Sent *) value)->ago += seconds;
	/* who is gone makes room first */
	for (i = 0; i < self->life->creatures->len; i++)
	{
		const Creature *c = LIFE_CREATURE (self->life, i);
		Sent           *before = g_hash_table_lookup (self->sent, GUINT_TO_POINTER (c->id));

		if (before != NULL && !g_hash_table_contains (self->hidden, GUINT_TO_POINTER (c->id)))
			before->pass = self->pass;
	}
	g_hash_table_iter_init (&iter, self->sent);
	while (g_hash_table_iter_next (&iter, &id, &value))
		if (((Sent *) value)->pass != self->pass)
		{
			lrg_mmo_replicator_remove (self->pages, self->first + GPOINTER_TO_UINT (id));
			g_hash_table_iter_remove (&iter);
		}
	for (i = 0; i < self->life->creatures->len; i++)
	{
		const Creature    *c = LIFE_CREATURE (self->life, i);
		const Sent        *before = g_hash_table_lookup (self->sent, GUINT_TO_POINTER (c->id));
		g_autoptr(GBytes)  state = NULL;
		Sent               now;

		if (before == NULL && g_hash_table_contains (self->hidden, GUINT_TO_POINTER (c->id)))
			continue;
		look (c, &now);
		if (before != NULL && is_right (before, &now))
			continue;
		state = write_creature (self, c, &now);
		if (!lrg_mmo_replicator_upsert (self->pages, self->first + c->id, self->zone, now.at[0], now.at[1], now.at[2], state, ok ? error : NULL))
		{
			/* the others are told of all the same, and this one is tried again */
			ok = FALSE;
			continue;
		}
		now.pass = self->pass;
		g_hash_table_insert (self->sent, GUINT_TO_POINTER (c->id), g_memdup2 (&now, sizeof now));
	}
	return ok;
}

void
lrg_life_replicator_set_hidden (LrgLifeReplicator *self,
                                guint              id,
                                gboolean           hidden)
{
	g_return_if_fail (LRG_IS_LIFE_REPLICATOR (self));

	if (hidden)
		(void) g_hash_table_add (self->hidden, GUINT_TO_POINTER (id));
	else
		(void) g_hash_table_remove (self->hidden, GUINT_TO_POINTER (id));
}

static void
lrg_life_replicator_dispose (GObject *object)
{
	LrgLifeReplicator *self = LRG_LIFE_REPLICATOR (object);
	GHashTableIter     iter;
	gpointer           id;

	if (self->pages != NULL)
	{
		g_hash_table_iter_init (&iter, self->sent);
		while (g_hash_table_iter_next (&iter, &id, NULL))
			lrg_mmo_replicator_remove (self->pages, self->first + GPOINTER_TO_UINT (id));
		g_hash_table_remove_all (self->sent);
	}
	g_clear_object (&self->pages);
	g_clear_object (&self->life);
	G_OBJECT_CLASS (lrg_life_replicator_parent_class)->dispose (object);
}

static void
lrg_life_replicator_finalize (GObject *object)
{
	LrgLifeReplicator *self = LRG_LIFE_REPLICATOR (object);

	g_free (self->zone);
	g_hash_table_unref (self->sent);
	g_hash_table_unref (self->hidden);
	G_OBJECT_CLASS (lrg_life_replicator_parent_class)->finalize (object);
}

static void
lrg_life_replicator_class_init (LrgLifeReplicatorClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_life_replicator_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_life_replicator_finalize;
}

static void
lrg_life_replicator_init (LrgLifeReplicator *self)
{
	self->sent = g_hash_table_new_full (NULL, NULL, NULL, g_free);
	self->hidden = g_hash_table_new (NULL, NULL);
}

LrgLifeReplicator *
lrg_life_replicator_new (LrgLife          *life,
                         LrgMmoReplicator *pages,
                         const gchar      *zone,
                         guint64           first_id)
{
	LrgLifeReplicator *self;

	g_return_val_if_fail (LRG_IS_LIFE (life), NULL);
	g_return_val_if_fail (LRG_IS_MMO_REPLICATOR (pages), NULL);
	g_return_val_if_fail (zone != NULL, NULL);
	g_return_val_if_fail (first_id <= G_MAXUINT64 - G_MAXUINT32, NULL);

	self = g_object_new (LRG_TYPE_LIFE_REPLICATOR, NULL);
	self->life = g_object_ref (life);
	self->pages = g_object_ref (pages);
	self->zone = g_strdup (zone);
	self->first = first_id;
	return self;
}

/* ==========================================================================
 * The guest
 * ========================================================================== */

typedef struct
{
	guint32   number;          /* there */
	gchar    *species;
	gchar    *name;            /* NULL for none */
	LifeTold  is;
} Seen;

static void
news_free (gpointer data)
{
	Seen *news = data;

	g_free (news->species);
	g_free (news->name);
	g_free (news);
}

/* Whether an ID is one of a creature; which one */
static gboolean
is_ours (LrgLifeReplica *self,
         guint64         entity_id,
         guint32        *out)
{
	if (entity_id <= self->first || entity_id - self->first > G_MAXUINT32)
		return FALSE;
	*out = (guint32) (entity_id - self->first);
	return TRUE;
}

static gboolean
is_text (const gchar *text)
{
	return text != NULL && strlen (text) <= MOST_NAME && g_utf8_validate (text, -1, NULL);
}

static Seen *
read_creature (GVariant  *state,
               GError   **error)
{
	gsize                     size = 0;
	const guint8             *data = g_variant_get_fixed_array (state, &size, 1);
	g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_data (data, size);
	Seen                    *news = g_new0 (Seen, 1);
	gboolean                  ok = lrg_state_buffer_read_uint32 (in) == MAGIC;
	const guint               version = lrg_state_buffer_read_uint8 (in);
	guint                     health;
	guint                     flags;
	gdouble                   length;
	guint                     k;

	if (ok && version != VERSION && lrg_state_buffer_check (in, NULL))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "The creature has version %u, this is version %u", version, VERSION);
		news_free (news);
		return NULL;
	}
	news->species = lrg_state_buffer_read_string (in);
	news->name = lrg_state_buffer_read_string (in);
	for (k = 0; k < 3; k++)
	{
		news->is.velocity[k] = (gdouble) lrg_state_buffer_read_float (in);
		ok = ok && fabs (news->is.velocity[k]) <= FASTEST;
	}
	news->is.heading[0] = (gdouble) lrg_state_buffer_read_float (in);
	news->is.heading[2] = (gdouble) lrg_state_buffer_read_float (in);
	health = lrg_state_buffer_read_uint8 (in);
	news->is.action = lrg_state_buffer_read_uint8 (in);
	flags = lrg_state_buffer_read_uint8 (in);
	length = sqrt (news->is.heading[0] * news->is.heading[0] + news->is.heading[2] * news->is.heading[2]);
	/* a species becomes the name of a file */
	if (!ok || !lrg_state_buffer_check (in, NULL) || lrg_state_buffer_get_remaining (in) != 0 || !is_text (news->species) ||
	    *news->species == '\0' || strpbrk (news->species, "/\\") != NULL || !is_text (news->name) || !(length > 0.9 && length < 1.1) ||
	    health > 100 || news->is.action > LRG_LIFE_ACTION_GO || (flags & ~(FLAG_ALIVE | FLAG_BUSY)) != 0 || ((flags & FLAG_ALIVE) != 0) != (health > 0))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "This is no creature, or a damaged one");
		news_free (news);
		return NULL;
	}
	news->is.heading[0] /= length;
	news->is.heading[2] /= length;
	news->is.health = 0.01 * (gdouble) health;
	news->is.alive = (flags & FLAG_ALIVE) != 0;
	news->is.busy = (flags & FLAG_BUSY) != 0;
	if (*news->name == '\0')
		g_clear_pointer (&news->name, g_free);
	return news;
}

static gint
compare_numbers (gconstpointer a,
                 gconstpointer b)
{
	const guint32 x = *(const guint32 *) a;
	const guint32 y = *(const guint32 *) b;

	return x < y ? -1 : x > y;
}

/* The number here of one that is there from now on; 0 when it cannot be */
static guint
take_in (LrgLifeReplica *self,
         const Seen    *news)
{
	guint id = news->name != NULL ? lrg_life_find (self->life, news->name) : 0;

	if (id != 0 && !g_hash_table_contains (self->there, GUINT_TO_POINTER (id)) &&
	    g_strcmp0 (_lrg_life_get_species_of (self->life, id), news->species) == 0)
		_lrg_life_show (self->life, id);
	else
	{
		g_autoptr(GError) error = NULL;

		if (lrg_life_get_species (self->life, news->species) == NULL)
		{
			g_autoptr(LrgSpecies) species = NULL;

			if (g_hash_table_contains (self->unknown, news->species))
				return 0;
			species = lrg_species_new_named (news->species, &error);
			if (species == NULL || !lrg_life_add_species (self->life, species, &error))
			{
				if (g_hash_table_size (self->unknown) < MOST_UNKNOWN)
				{
					g_warning ("LrgLifeReplica: %s", error->message);
					(void) g_hash_table_add (self->unknown, g_strdup (news->species));
				}
				return 0;
			}
		}
		/* its name is taken by another here: it is there without one */
		id = lrg_life_add (self->life, news->species, id == 0 ? news->name : NULL, news->is.at, NULL);
		if (id == 0)
			return 0;
		(void) g_hash_table_add (self->made, GUINT_TO_POINTER (id));
	}
	g_hash_table_insert (self->here, GUINT_TO_POINTER (news->number), GUINT_TO_POINTER (id));
	g_hash_table_insert (self->there, GUINT_TO_POINTER (id), GUINT_TO_POINTER (news->number));
	return id;
}

static void
unbind (LrgLifeReplica *self,
        guint32         number,
        guint           id)
{
	(void) g_hash_table_remove (self->here, GUINT_TO_POINTER (number));
	(void) g_hash_table_remove (self->there, GUINT_TO_POINTER (id));
	(void) g_hash_table_remove (self->made, GUINT_TO_POINTER (id));
}

/* The number here of one of the server, 0 for none: the game or its level may have taken
 * it away here. */
static guint
find_bound (LrgLifeReplica *self,
            guint32         number)
{
	const guint id = GPOINTER_TO_UINT (g_hash_table_lookup (self->here, GUINT_TO_POINTER (number)));

	if (id == 0 || _lrg_life_find_creature (self->life, id) != NULL)
		return id;
	unbind (self, number, id);
	return 0;
}

void
_lrg_life_replica_make_room (LrgLife     *life,
                             const gchar *name)
{
	LrgLifeReplica *self = g_object_get_data (G_OBJECT (life), REPLICA_KEY);
	const guint     id = self != NULL && name != NULL ? lrg_life_find (life, name) : 0;

	if (id == 0 || !g_hash_table_contains (self->made, GUINT_TO_POINTER (id)))
		return;
	unbind (self, GPOINTER_TO_UINT (g_hash_table_lookup (self->there, GUINT_TO_POINTER (id))), id);
	(void) lrg_life_remove (life, id);
}

void
_lrg_life_replica_put_back (LrgLife     *life,
                            const gchar *name)
{
	LrgLifeReplica    *self = g_object_get_data (G_OBJECT (life), REPLICA_KEY);
	g_autoptr(GArray)  numbers = NULL;
	GHashTableIter     iter;
	gpointer           value;
	guint              i;

	if (self == NULL)
		return;
	numbers = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_hash_table_iter_init (&iter, self->last);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		if (name == NULL || g_strcmp0 (((const Seen *) value)->name, name) == 0)
			g_array_append_val (numbers, ((const Seen *) value)->number);
	/* each gets the number that it would have had when they were told of in their order */
	g_array_sort (numbers, compare_numbers);
	for (i = 0; i < numbers->len; i++)
	{
		const guint32 number = g_array_index (numbers, guint32, i);
		const Seen   *news = g_hash_table_lookup (self->last, GUINT_TO_POINTER (number));
		guint         id;

		if (find_bound (self, number) != 0)
			continue;
		id = take_in (self, news);
		if (id != 0)
			_lrg_life_be_told (life, id, &news->is, TRUE);
	}
}

static void
take_out (LrgLifeReplica *self,
          guint32         number)
{
	const guint id = GPOINTER_TO_UINT (g_hash_table_lookup (self->here, GUINT_TO_POINTER (number)));

	(void) g_hash_table_remove (self->last, GUINT_TO_POINTER (number));
	if (id == 0)
		return;
	(void) g_hash_table_remove (self->here, GUINT_TO_POINTER (number));
	(void) g_hash_table_remove (self->there, GUINT_TO_POINTER (id));
	if (g_hash_table_remove (self->made, GUINT_TO_POINTER (id)))
		(void) lrg_life_remove (self->life, id);
	else
		_lrg_life_hide (self->life, id);
}

gboolean
lrg_life_replica_apply (LrgLifeReplica  *self,
                        GVariant        *page,
                        GError         **error)
{
	g_autoptr(GVariantIter) updates = NULL;
	g_autoptr(GVariantIter) removed = NULL;
	g_autoptr(GPtrArray)    all = NULL;
	guint64                 sequence;
	guint64                 entity_id;
	guint64                 revision;
	gdouble                 at[3];
	GVariant               *state;
	guint32                 number;
	guint                   i;

	g_return_val_if_fail (LRG_IS_LIFE_REPLICA (self), FALSE);
	g_return_val_if_fail (page != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type (page, G_VARIANT_TYPE (PAGE)) || !g_variant_is_normal_form (page))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "This is no page of an LrgMmoReplicator");
		return FALSE;
	}
	g_variant_get (page, PAGE, &sequence, &updates, &removed);
	all = g_ptr_array_new_with_free_func (news_free);
	while (g_variant_iter_next (updates, "(ttddd@ay)", &entity_id, &revision, &at[0], &at[1], &at[2], &state))
	{
		g_autoptr(GVariant)  held = state;
		Seen               *news;

		if (!is_ours (self, entity_id, &number))
			continue;
		news = read_creature (held, error);
		if (news == NULL)
			return FALSE;
		g_ptr_array_add (all, news);
		news->number = number;
		memcpy (news->is.at, at, sizeof at);
		if (!(fabs (at[0]) <= 1e7 && fabs (at[1]) <= 1e7 && fabs (at[2]) <= 1e7))
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "A creature is nowhere");
			return FALSE;
		}
	}
	if (sequence <= self->sequence)
		return TRUE;
	self->sequence = sequence;
	while (g_variant_iter_next (removed, "t", &entity_id))
		if (is_ours (self, entity_id, &number))
			take_out (self, number);
	for (i = 0; i < all->len; i++)
	{
		Seen     *news = g_ptr_array_index (all, i);
		guint     id = find_bound (self, news->number);
		gboolean  fresh = FALSE;

		if (id == 0)
		{
			id = take_in (self, news);
			fresh = TRUE;
		}
		if (id != 0)
			_lrg_life_be_told (self->life, id, &news->is, fresh);
	}
	/* kept for a body that comes into the level later */
	g_ptr_array_set_free_func (all, NULL);
	for (i = 0; i < all->len; i++)
	{
		Seen *news = g_ptr_array_index (all, i);

		g_hash_table_replace (self->last, GUINT_TO_POINTER (news->number), news);
	}
	return TRUE;
}

guint
lrg_life_replica_find (LrgLifeReplica *self,
                       guint64         entity_id)
{
	guint32 number;
	guint   id;

	g_return_val_if_fail (LRG_IS_LIFE_REPLICA (self), 0);

	if (!is_ours (self, entity_id, &number))
		return 0;
	id = GPOINTER_TO_UINT (g_hash_table_lookup (self->here, GUINT_TO_POINTER (number)));
	return id != 0 && _lrg_life_find_creature (self->life, id) != NULL ? id : 0;
}

guint64
lrg_life_replica_get_entity (LrgLifeReplica *self,
                             guint           id)
{
	guint32 number;

	g_return_val_if_fail (LRG_IS_LIFE_REPLICA (self), 0);

	number = GPOINTER_TO_UINT (g_hash_table_lookup (self->there, GUINT_TO_POINTER (id)));
	return number != 0 && _lrg_life_find_creature (self->life, id) != NULL ? self->first + number : 0;
}

static void
lrg_life_replica_dispose (GObject *object)
{
	LrgLifeReplica *self = LRG_LIFE_REPLICA (object);

	if (self->life != NULL)
	{
		GHashTableIter iter;
		gpointer       id;

		/* the others are its own again, and go on where they are */
		g_hash_table_iter_init (&iter, self->made);
		while (g_hash_table_iter_next (&iter, &id, NULL))
			(void) lrg_life_remove (self->life, GPOINTER_TO_UINT (id));
		_lrg_life_set_told (self->life, FALSE);
		g_object_set_data (G_OBJECT (self->life), REPLICA_KEY, NULL);
	}
	g_clear_object (&self->life);
	G_OBJECT_CLASS (lrg_life_replica_parent_class)->dispose (object);
}

static void
lrg_life_replica_finalize (GObject *object)
{
	LrgLifeReplica *self = LRG_LIFE_REPLICA (object);

	g_hash_table_unref (self->here);
	g_hash_table_unref (self->there);
	g_hash_table_unref (self->made);
	g_hash_table_unref (self->unknown);
	g_hash_table_unref (self->last);
	G_OBJECT_CLASS (lrg_life_replica_parent_class)->finalize (object);
}

static void
lrg_life_replica_class_init (LrgLifeReplicaClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_life_replica_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_life_replica_finalize;
}

static void
lrg_life_replica_init (LrgLifeReplica *self)
{
	self->here = g_hash_table_new (NULL, NULL);
	self->there = g_hash_table_new (NULL, NULL);
	self->made = g_hash_table_new (NULL, NULL);
	self->unknown = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	self->last = g_hash_table_new_full (NULL, NULL, NULL, news_free);
}

LrgLifeReplica *
lrg_life_replica_new (LrgLife *life,
                      guint64  first_id)
{
	LrgLifeReplica *self;

	g_return_val_if_fail (LRG_IS_LIFE (life), NULL);
	g_return_val_if_fail (g_object_get_data (G_OBJECT (life), REPLICA_KEY) == NULL, NULL);
	g_return_val_if_fail (first_id <= G_MAXUINT64 - G_MAXUINT32, NULL);

	self = g_object_new (LRG_TYPE_LIFE_REPLICA, NULL);
	self->life = g_object_ref (life);
	self->first = first_id;
	g_object_set_data (G_OBJECT (life), REPLICA_KEY, self);
	_lrg_life_set_told (life, TRUE);
	return self;
}
