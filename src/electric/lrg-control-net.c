/* lrg-control-net.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Control logic.  The order in which blocks are reckoned follows only from the order in
 * which they were added and from what they ask, so it is the same everywhere.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-control-net.h"
#include "lrg-wiring-private.h"

#define STATE_VERSION 1u
#define MAX_BLOCKS    65535u
#define MAX_INPUTS    64u
#define ON            0.5         /* from here on it is on */
#define SLACK         1e-9        /* s that sums of steps may be off */
#define MOST          1e15        /* numbers of blocks and settings */

typedef struct _Block Block;

typedef struct
{
	gchar    *name;                   /* without the ! */
	gboolean  not;
	Block    *block;                  /* NULL: ask the meters */
} Ask;

struct _Block
{
	gchar          *name;
	LrgControlPart  is;               /* its texts are owned */
	GArray         *asks;             /* Ask of its inputs */
	Ask             needs;            /* name NULL: nothing */
	/* what it remembers */
	gdouble         value;            /* its number */
	gdouble         set;              /* of an input: what it was given */
	gdouble         time;             /* s since what it waits for began */
	gboolean        was;              /* its first input in the last step */
	gboolean        known;            /* whether there was one */
	/* while the order is made */
	guint           mark;             /* 0 not seen, 1 on the way, 2 done */
	guint           next;             /* the ask to look at */
};

struct _LrgControlNet
{
	GObject              parent_instance;

	GPtrArray           *blocks;      /* Block, in the order of adding */
	GHashTable          *names;       /* name of a block -> it */
	GPtrArray           *order;       /* Block; NULL: has to be made */
	LrgControlMeterFunc  meter;
	gpointer             meter_data;
	GDestroyNotify       meter_destroy;
	gboolean             stepping;
	gboolean             told;        /* somebody else reckons */
	guint64              changes;     /* another number once blocks came or went */
};

enum
{
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void lrg_control_net_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgControlNet, lrg_control_net, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_control_net_stateful_init))

G_DEFINE_QUARK (lrg-control-error-quark, lrg_control_error)

GType
lrg_control_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_CONTROL_KIND_INPUT, "LRG_CONTROL_KIND_INPUT", "input" },
			{ LRG_CONTROL_KIND_AND, "LRG_CONTROL_KIND_AND", "and" },
			{ LRG_CONTROL_KIND_OR, "LRG_CONTROL_KIND_OR", "or" },
			{ LRG_CONTROL_KIND_XOR, "LRG_CONTROL_KIND_XOR", "xor" },
			{ LRG_CONTROL_KIND_LATCH, "LRG_CONTROL_KIND_LATCH", "latch" },
			{ LRG_CONTROL_KIND_TOGGLE, "LRG_CONTROL_KIND_TOGGLE", "toggle" },
			{ LRG_CONTROL_KIND_DELAY, "LRG_CONTROL_KIND_DELAY", "delay" },
			{ LRG_CONTROL_KIND_PULSE, "LRG_CONTROL_KIND_PULSE", "pulse" },
			{ LRG_CONTROL_KIND_BLINK, "LRG_CONTROL_KIND_BLINK", "blink" },
			{ LRG_CONTROL_KIND_ABOVE, "LRG_CONTROL_KIND_ABOVE", "above" },
			{ LRG_CONTROL_KIND_BELOW, "LRG_CONTROL_KIND_BELOW", "below" },
			{ LRG_CONTROL_KIND_COUNTER, "LRG_CONTROL_KIND_COUNTER", "counter" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgControlKind", values));
	}
	return type;
}

void
lrg_control_part_init (LrgControlPart *part,
                       LrgControlKind  kind)
{
	g_return_if_fail (part != NULL);

	memset (part, 0, sizeof *part);
	part->kind = kind;
	part->least = ON;
	if (kind == LRG_CONTROL_KIND_DELAY || kind == LRG_CONTROL_KIND_PULSE || kind == LRG_CONTROL_KIND_BLINK)
		part->seconds = 1.0;
	if (kind == LRG_CONTROL_KIND_BLINK)
		part->seconds_off = 1.0;
}

/* ==========================================================================
 * Blocks
 * ========================================================================== */

static void
ask_clear (gpointer data)
{
	g_clear_pointer (&((Ask *) data)->name, g_free);
}

/* " !Float " -> "Float", turned over; FALSE when there is no name in it */
static gboolean
read_ask (const gchar *text,
          Ask         *out)
{
	g_autofree gchar *own = g_strstrip (g_strdup (text));
	const gchar      *at = own;

	memset (out, 0, sizeof *out);
	if (*at == '!')
	{
		out->not = TRUE;
		for (at++; g_ascii_isspace (*at); at++)
			;
	}
	if (*at == '\0' || *at == '!')
		return FALSE;
	out->name = g_strdup (at);
	return TRUE;
}

static void
block_free (gpointer data)
{
	Block *block = data;

	g_free (block->name);
	g_free ((gchar *) block->is.inputs);
	g_free ((gchar *) block->is.needs);
	g_array_unref (block->asks);
	ask_clear (&block->needs);
	g_free (block);
}

static gboolean
is_from (gdouble value,
         gdouble least,
         gdouble most)
{
	return isfinite (value) && value >= least && value <= most;
}

static void
forget (Block *block)
{
	block->value = 0.0;
	block->time = 0.0;
	block->was = FALSE;
	block->known = FALSE;
}

/* A block of what @part says, or NULL and why not. */
static Block *
make_block (const gchar          *name,
            const LrgControlPart *part,
            GError              **error)
{
	static const guint8 least[] = { 0, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1 };
	static const guint8 most[] = { 0, MAX_INPUTS, MAX_INPUTS, MAX_INPUTS, 2, 2, 1, 1, 1, 2, 2, 2 };
	const gchar        *fault = NULL;
	Block              *block;
	guint               i;

	if (name == NULL || *name == '\0' || *name == '!' || g_ascii_isspace (*name) || g_ascii_isspace (name[strlen (name) - 1]) ||
	    strchr (name, ',') != NULL || !g_utf8_validate (name, -1, NULL))
	{
		g_set_error (error, LRG_CONTROL_ERROR, LRG_CONTROL_ERROR_NAME, "A block needs a name without commas that does not begin with \"!\"");
		return NULL;
	}
	block = g_new0 (Block, 1);
	block->asks = g_array_new (FALSE, FALSE, sizeof (Ask));
	g_array_set_clear_func (block->asks, ask_clear);
	block->name = g_strdup (name);
	block->is = *part;
	block->is.inputs = g_strdup (part->inputs);
	block->is.needs = g_strdup (part->needs);
	if ((guint) part->kind > LRG_CONTROL_KIND_COUNTER)
		fault = "there is no such kind of block";
	else if (!is_from (part->value, -MOST, MOST) || !is_from (part->least, -MOST, MOST))
		fault = "a value is no number, or too large";
	else if (!is_from (part->band, 0.0, MOST))
		fault = "its band is no number, or less than 0";
	else if (!is_from (part->seconds, 0.0, MOST) || !is_from (part->seconds_off, 0.0, MOST))
		fault = "its time is no number, or less than 0";
	else if (part->kind == LRG_CONTROL_KIND_BLINK && !(part->seconds + part->seconds_off > 0.0))
		fault = "it cannot blink without any time";
	else if ((part->inputs != NULL && !g_utf8_validate (part->inputs, -1, NULL)) || (part->needs != NULL && !g_utf8_validate (part->needs, -1, NULL)))
		fault = "a name in it is no UTF-8";
	if (fault == NULL && part->needs != NULL && *part->needs != '\0' && (strchr (part->needs, ',') != NULL || !read_ask (part->needs, &block->needs)))
		fault = "it needs one name";
	if (fault == NULL && part->inputs != NULL && *part->inputs != '\0')
	{
		g_auto(GStrv) texts = g_strsplit (part->inputs, ",", -1);

		for (i = 0; fault == NULL && texts[i] != NULL; i++)
		{
			Ask ask;

			if (!read_ask (texts[i], &ask))
				fault = "an input has no name";
			else
				g_array_append_val (block->asks, ask);
		}
	}
	if (fault == NULL && block->asks->len < least[part->kind])
		fault = "it needs an input";
	if (fault == NULL && block->asks->len > most[part->kind])
		fault = "it has too many inputs";
	if (fault == NULL)
	{
		block->set = block->value = part->kind == LRG_CONTROL_KIND_INPUT ? part->value : 0.0;
		return block;
	}
	g_set_error (error, LRG_CONTROL_ERROR, LRG_CONTROL_ERROR_VALUE, "\"%s\" cannot be: %s", name, fault);
	block_free (block);
	return NULL;
}

gboolean
lrg_control_net_add (LrgControlNet         *self,
                     const gchar           *name,
                     const LrgControlPart  *part,
                     GError               **error)
{
	Block *block;

	g_return_val_if_fail (LRG_IS_CONTROL_NET (self), FALSE);
	g_return_val_if_fail (part != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	g_return_val_if_fail (!self->stepping, FALSE);

	if (name != NULL && g_hash_table_contains (self->names, name))
	{
		g_set_error (error, LRG_CONTROL_ERROR, LRG_CONTROL_ERROR_NAME, "There is a \"%s\" already", name);
		return FALSE;
	}
	if (self->blocks->len >= MAX_BLOCKS)
	{
		g_set_error (error, LRG_CONTROL_ERROR, LRG_CONTROL_ERROR_FULL, "There are %u blocks already", MAX_BLOCKS);
		return FALSE;
	}
	block = make_block (name, part, error);
	if (block == NULL)
		return FALSE;
	g_ptr_array_add (self->blocks, block);
	g_hash_table_insert (self->names, block->name, block);
	g_clear_pointer (&self->order, g_ptr_array_unref);
	self->changes++;
	return TRUE;
}

gboolean
lrg_control_net_change (LrgControlNet         *self,
                        const gchar           *name,
                        const LrgControlPart  *part,
                        GError               **error)
{
	Block *old;
	Block *block;
	guint  at;

	g_return_val_if_fail (LRG_IS_CONTROL_NET (self), FALSE);
	g_return_val_if_fail (part != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	g_return_val_if_fail (!self->stepping, FALSE);

	old = name != NULL ? g_hash_table_lookup (self->names, name) : NULL;
	if (old == NULL)
	{
		g_set_error (error, LRG_CONTROL_ERROR, LRG_CONTROL_ERROR_NAME, "There is no \"%s\"", name != NULL ? name : "");
		return FALSE;
	}
	block = make_block (name, part, error);
	if (block == NULL)
		return FALSE;
	if (block->is.kind == old->is.kind)
	{
		block->value = old->value;
		block->time = old->time;
		block->was = old->was;
		block->known = old->known;
	}
	(void) g_ptr_array_find (self->blocks, old, &at);
	(void) g_hash_table_remove (self->names, name);
	g_clear_pointer (&self->order, g_ptr_array_unref);
	self->changes++;
	block_free (old);
	g_ptr_array_index (self->blocks, at) = block;
	g_hash_table_insert (self->names, block->name, block);
	return TRUE;
}

gboolean
lrg_control_net_remove (LrgControlNet *self,
                        const gchar   *name)
{
	Block *block;

	g_return_val_if_fail (LRG_IS_CONTROL_NET (self), FALSE);
	g_return_val_if_fail (!self->stepping, FALSE);

	block = name != NULL ? g_hash_table_lookup (self->names, name) : NULL;
	if (block == NULL)
		return FALSE;
	(void) g_hash_table_remove (self->names, name);
	g_clear_pointer (&self->order, g_ptr_array_unref);
	self->changes++;
	(void) g_ptr_array_remove (self->blocks, block);
	return TRUE;
}

gboolean
lrg_control_net_get_part (LrgControlNet  *self,
                          const gchar    *name,
                          LrgControlPart *part)
{
	const Block *block;

	g_return_val_if_fail (LRG_IS_CONTROL_NET (self), FALSE);
	g_return_val_if_fail (part != NULL, FALSE);

	block = name != NULL ? g_hash_table_lookup (self->names, name) : NULL;
	if (block == NULL)
		return FALSE;
	*part = block->is;
	return TRUE;
}

gchar **
lrg_control_net_list (LrgControlNet *self)
{
	gchar **out;
	guint   i;

	g_return_val_if_fail (LRG_IS_CONTROL_NET (self), NULL);

	out = g_new0 (gchar *, self->blocks->len + 1);
	for (i = 0; i < self->blocks->len; i++)
		out[i] = g_strdup (((Block *) g_ptr_array_index (self->blocks, i))->name);
	return out;
}

/* ==========================================================================
 * The order
 * ========================================================================== */

static Ask *
nth_ask (Block *block,
         guint  n)
{
	if (n < block->asks->len)
		return &g_array_index (block->asks, Ask, n);
	return n == block->asks->len && block->needs.name != NULL ? &block->needs : NULL;
}

/* Each after those it asks.  What is met again on the way closes a ring: it is not gone
 * into, so its number there is still that of the step before.  Without recursion, as a
 * chain may be as long as there are blocks. */
static void
make_order (LrgControlNet *self)
{
	g_autoptr(GPtrArray) way = NULL;
	guint                i;
	guint                k;

	if (self->order != NULL)
		return;
	way = g_ptr_array_new ();
	self->order = g_ptr_array_sized_new (self->blocks->len);
	for (i = 0; i < self->blocks->len; i++)
	{
		Block *block = g_ptr_array_index (self->blocks, i);
		Ask   *ask;

		block->mark = 0;
		block->next = 0;
		for (k = 0; (ask = nth_ask (block, k)) != NULL; k++)
			ask->block = g_hash_table_lookup (self->names, ask->name);
	}
	for (i = 0; i < self->blocks->len; i++)
	{
		Block *first = g_ptr_array_index (self->blocks, i);

		if (first->mark != 0)
			continue;
		first->mark = 1;
		g_ptr_array_add (way, first);
		while (way->len > 0)
		{
			Block *block = g_ptr_array_index (way, way->len - 1);
			Ask   *ask = nth_ask (block, block->next++);

			if (ask == NULL)
			{
				block->mark = 2;
				g_ptr_array_add (self->order, block);
				g_ptr_array_set_size (way, (gint) way->len - 1);
			}
			else if (ask->block != NULL && ask->block->mark == 0)
			{
				ask->block->mark = 1;
				g_ptr_array_add (way, ask->block);
			}
		}
	}
}

/* ==========================================================================
 * Numbers
 * ========================================================================== */

static gboolean
read_plain (LrgControlNet *self,
            const Ask     *ask,
            gdouble       *out)
{
	gdouble value = 0.0;

	*out = 0.0;
	if (ask->block != NULL)
		value = ask->block->value;
	else if (self->meter == NULL || !self->meter (ask->name, &value, self->meter_data))
		return FALSE;
	*out = isfinite (value) ? CLAMP (value, -MOST, MOST) : 0.0;
	return TRUE;
}

/* What an input is; turned over it is 0 or 1. */
static gdouble
read_value (LrgControlNet *self,
            const Ask     *ask)
{
	gdouble value;

	(void) read_plain (self, ask, &value);
	return !ask->not ? value : value >= ON ? 0.0 : 1.0;
}

static gdouble
nth_value (LrgControlNet *self,
           const Block   *block,
           guint          n)
{
	return n < block->asks->len ? read_value (self, &g_array_index (block->asks, Ask, n)) : 0.0;
}

static void
reckon (LrgControlNet *self,
        Block         *block,
        gdouble        seconds)
{
	const gboolean first = nth_value (self, block, 0) >= ON;
	const gboolean second = nth_value (self, block, 1) >= ON;
	const gboolean comes = first && !block->was && block->known;
	const gboolean on = block->value >= ON;
	guint          n = 0;
	guint          i;

	if (block->needs.name != NULL && !(read_value (self, &block->needs) >= block->is.least))
	{
		forget (block);
		return;
	}
	switch (block->is.kind)
	{
	case LRG_CONTROL_KIND_AND:
	case LRG_CONTROL_KIND_OR:
	case LRG_CONTROL_KIND_XOR:
		for (i = 0; i < block->asks->len; i++)
			n += nth_value (self, block, i) >= ON ? 1 : 0;
		block->value = block->is.kind == LRG_CONTROL_KIND_AND ? n == block->asks->len : block->is.kind == LRG_CONTROL_KIND_OR ? n > 0 : n % 2 == 1;
		break;
	case LRG_CONTROL_KIND_LATCH:
		block->value = !second && (first || on);
		break;
	case LRG_CONTROL_KIND_TOGGLE:
		block->value = !second && (comes ? !on : on);
		break;
	case LRG_CONTROL_KIND_DELAY:
		/* it waits as long as its input is not what it is itself */
		block->time = first != on ? block->time + seconds : 0.0;
		if (first != on && block->time + SLACK >= (first ? block->is.seconds : block->is.seconds_off))
		{
			block->value = first;
			block->time = 0.0;
		}
		break;
	case LRG_CONTROL_KIND_PULSE:
		if (on)
			block->time += seconds;
		if (on && block->time + SLACK >= block->is.seconds)
			block->value = 0.0;
		if (comes && block->value < ON)
		{
			block->value = 1.0;
			block->time = 0.0;
		}
		break;
	case LRG_CONTROL_KIND_BLINK:
		if (block->asks->len > 0 && !first)
		{
			block->value = 0.0;
			block->time = 0.0;
			break;
		}
		block->value = block->time + SLACK < block->is.seconds;
		block->time = fmod (block->time + seconds, block->is.seconds + block->is.seconds_off);
		/* a sum that is a hair short of the whole is the whole */
		if (block->time + SLACK >= block->is.seconds + block->is.seconds_off)
			block->time = 0.0;
		break;
	case LRG_CONTROL_KIND_ABOVE:
	case LRG_CONTROL_KIND_BELOW:
		{
			const gdouble with = block->asks->len > 1 ? nth_value (self, block, 1) : block->is.value;
			const gdouble by = (nth_value (self, block, 0) - with) * (block->is.kind == LRG_CONTROL_KIND_ABOVE ? 1.0 : -1.0);

			block->value = by >= 0.0 || (on && by >= -block->is.band);
			break;
		}
	case LRG_CONTROL_KIND_COUNTER:
		if (second)
			block->value = 0.0;
		else if (comes && block->value < MOST)
			block->value += 1.0;
		break;
	case LRG_CONTROL_KIND_INPUT:
	default:
		block->value = block->set;
		break;
	}
	block->was = first;
	block->known = TRUE;
}

typedef struct
{
	gchar   *name;
	gdouble  value;
} Change;

static void
change_clear (gpointer data)
{
	g_free (((Change *) data)->name);
}

void
lrg_control_net_step (LrgControlNet *self,
                      gdouble        seconds)
{
	g_autoptr(GArray) changes = NULL;
	guint             i;

	g_return_if_fail (LRG_IS_CONTROL_NET (self));
	g_return_if_fail (isfinite (seconds) && seconds >= 0.0);
	/* a meter may not let time pass within a step */
	g_return_if_fail (!self->stepping);

	if (self->told)
		return;
	make_order (self);
	self->stepping = TRUE;
	for (i = 0; i < self->order->len; i++)
	{
		Block        *block = g_ptr_array_index (self->order, i);
		const gdouble before = block->value;

		reckon (self, block, seconds);
		if ((before >= ON) != (block->value >= ON) || (block->is.kind == LRG_CONTROL_KIND_COUNTER && before != block->value))
		{
			const Change change = { g_strdup (block->name), block->value };

			if (changes == NULL)
			{
				changes = g_array_new (FALSE, FALSE, sizeof (Change));
				g_array_set_clear_func (changes, change_clear);
			}
			g_array_append_val (changes, change);
		}
	}
	self->stepping = FALSE;
	/* last, as whoever hears it may change anything */
	if (changes == NULL)
		return;
	g_object_ref (self);
	for (i = 0; i < changes->len; i++)
		g_signal_emit (self, signals[SIGNAL_CHANGED], 0, g_array_index (changes, Change, i).name, g_array_index (changes, Change, i).value);
	g_object_unref (self);
}

/* ==========================================================================
 * Asking and changing
 * ========================================================================== */

void
lrg_control_net_set_meter_func (LrgControlNet       *self,
                                LrgControlMeterFunc  func,
                                gpointer             user_data,
                                GDestroyNotify       destroy)
{
	GDestroyNotify old;
	gpointer       old_data;

	g_return_if_fail (LRG_IS_CONTROL_NET (self));
	g_return_if_fail (!self->stepping);

	old = self->meter_destroy;
	old_data = self->meter_data;
	self->meter = func;
	self->meter_data = user_data;
	self->meter_destroy = destroy;
	if (old != NULL)
		old (old_data);
}

gchar **
lrg_control_net_get_loose (LrgControlNet *self)
{
	g_autoptr(GPtrArray) out = g_ptr_array_new_with_free_func (g_free);
	guint                i;
	guint                k;

	g_return_val_if_fail (LRG_IS_CONTROL_NET (self), NULL);

	make_order (self);
	for (i = 0; i < self->blocks->len; i++)
	{
		Block *block = g_ptr_array_index (self->blocks, i);
		Ask   *ask;

		for (k = 0; (ask = nth_ask (block, k)) != NULL; k++)
		{
			gdouble value;

			if (!read_plain (self, ask, &value))
				g_ptr_array_add (out, g_strdup_printf ("%s: %s", block->name, ask->name));
		}
	}
	g_ptr_array_add (out, NULL);
	return (gchar **) g_ptr_array_free (g_steal_pointer (&out), FALSE);
}

gboolean
lrg_control_net_set (LrgControlNet *self,
                     const gchar   *name,
                     gdouble        value)
{
	Block *block;

	g_return_val_if_fail (LRG_IS_CONTROL_NET (self), FALSE);

	block = name != NULL ? g_hash_table_lookup (self->names, name) : NULL;
	if (self->told || block == NULL || block->is.kind != LRG_CONTROL_KIND_INPUT || !is_from (value, -MOST, MOST))
		return FALSE;
	block->set = block->is.value = value;
	return TRUE;
}

void
_lrg_control_net_set_told (LrgControlNet *self,
                           gboolean       told)
{
	guint i;

	/* what its inputs were before is not known: whatever is on has not just come on */
	for (i = 0; self->told && !told && i < self->blocks->len; i++)
	{
		Block *block = g_ptr_array_index (self->blocks, i);

		block->known = FALSE;
		block->time = 0.0;
	}
	self->told = told;
}

/* What a block is on the host */
void
_lrg_control_net_tell (LrgControlNet *self,
                       const gchar   *name,
                       gdouble        value)
{
	Block   *block = g_hash_table_lookup (self->names, name);
	gdouble  before;

	if (block == NULL || !is_from (value, -MOST, MOST))
		return;
	before = block->value;
	block->value = value;
	if (block->is.kind == LRG_CONTROL_KIND_INPUT)
		block->set = block->is.value = value;
	if ((before >= ON) != (value >= ON) || (block->is.kind == LRG_CONTROL_KIND_COUNTER && before != value))
	{
		g_autofree gchar *own = g_strdup (name);

		g_signal_emit (self, signals[SIGNAL_CHANGED], 0, own, value);
	}
}

guint64
_lrg_control_net_get_changes (LrgControlNet *self)
{
	return self->changes;
}

gconstpointer
_lrg_control_net_find (LrgControlNet *self,
                       const gchar   *name,
                       gboolean      *not)
{
	gconstpointer found = NULL;
	Ask           ask;

	if (name != NULL && read_ask (name, &ask))
	{
		found = g_hash_table_lookup (self->names, ask.name);
		*not = ask.not;
		ask_clear (&ask);
	}
	return found;
}

gboolean
_lrg_control_net_is_found_on (LrgControlNet *self,
                              gconstpointer  found,
                              gboolean       not)
{
	Ask     ask = { 0 };
	gdouble value;

	ask.block = (Block *) found;
	(void) read_plain (self, &ask, &value);
	return (value >= ON) != not;
}

gboolean
lrg_control_net_get (LrgControlNet *self,
                     const gchar   *name,
                     gdouble       *value)
{
	gdouble  number = 0.0;
	gboolean there = FALSE;
	Ask      ask;

	g_return_val_if_fail (LRG_IS_CONTROL_NET (self), FALSE);

	if (name != NULL && read_ask (name, &ask))
	{
		ask.block = g_hash_table_lookup (self->names, ask.name);
		there = read_plain (self, &ask, &number);
		if (there && ask.not)
			number = number >= ON ? 0.0 : 1.0;
		ask_clear (&ask);
	}
	if (value != NULL)
		*value = number;
	return there;
}

gboolean
lrg_control_net_is_on (LrgControlNet *self,
                       const gchar   *name)
{
	gdouble value;

	return lrg_control_net_get (self, name, &value) && value >= ON;
}

/* ==========================================================================
 * Saved games
 * ========================================================================== */

#define SAVE_TYPE "a{s(udddbb)}"

gchar *
lrg_control_net_save (LrgControlNet *self)
{
	GVariantBuilder     builder;
	g_autoptr(GVariant) all = NULL;
	guint               i;

	g_return_val_if_fail (LRG_IS_CONTROL_NET (self), NULL);

	g_variant_builder_init (&builder, G_VARIANT_TYPE (SAVE_TYPE));
	for (i = 0; i < self->blocks->len; i++)
	{
		const Block *block = g_ptr_array_index (self->blocks, i);

		g_variant_builder_add (&builder, "{s(udddbb)}", block->name, (guint32) block->is.kind, block->value, block->set, block->time, block->was, block->known);
	}
	all = g_variant_ref_sink (g_variant_builder_end (&builder));
	return g_variant_print (all, TRUE);
}

typedef struct
{
	guint32  kind;
	gdouble  value;
	gdouble  set;
	gdouble  time;
	gboolean was;
	gboolean known;
} Saved;

static gboolean
is_sane (const Saved *s)
{
	return s->kind <= LRG_CONTROL_KIND_COUNTER && is_from (s->value, -MOST, MOST) && is_from (s->set, -MOST, MOST) && is_from (s->time, 0.0, 2.0 * MOST);
}

static void
put_back (Block       *block,
          const Saved *s)
{
	block->value = s->value;
	block->set = s->set;
	if (block->is.kind == LRG_CONTROL_KIND_INPUT)
		block->is.value = s->set;
	block->time = s->time;
	block->was = s->was;
	block->known = s->known;
}

gboolean
lrg_control_net_load (LrgControlNet  *self,
                      const gchar    *text,
                      GError        **error)
{
	g_autoptr(GVariant) all = NULL;
	g_autoptr(GError)   local = NULL;
	GVariantIter        iter;
	const gchar        *name;
	Saved               s;
	gboolean            sane = TRUE;

	g_return_val_if_fail (LRG_IS_CONTROL_NET (self), FALSE);
	g_return_val_if_fail (text != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	g_return_val_if_fail (!self->stepping, FALSE);

	all = g_variant_parse (G_VARIANT_TYPE (SAVE_TYPE), text, NULL, NULL, &local);
	if (all != NULL)
	{
		g_variant_iter_init (&iter, all);
		while (sane && g_variant_iter_next (&iter, "{&s(udddbb)}", &name, &s.kind, &s.value, &s.set, &s.time, &s.was, &s.known))
			sane = is_sane (&s);
	}
	if (all == NULL || !sane)
	{
		g_set_error (error, LRG_CONTROL_ERROR, LRG_CONTROL_ERROR_STATE, "What was saved of the control logic is damaged%s%s", local != NULL ? ": " : "",
		             local != NULL ? local->message : "");
		return FALSE;
	}
	g_variant_iter_init (&iter, all);
	while (g_variant_iter_next (&iter, "{&s(udddbb)}", &name, &s.kind, &s.value, &s.set, &s.time, &s.was, &s.known))
	{
		Block *block = g_hash_table_lookup (self->names, name);

		if (block != NULL && (guint32) block->is.kind == s.kind)
			put_back (block, &s);
	}
	return TRUE;
}

/* ==========================================================================
 * LrgSimStateful
 * ========================================================================== */

static const gchar *
lrg_control_net_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "control-net";
}

static void
lrg_control_net_save_state (LrgSimStateful *stateful,
                            LrgStateBuffer *buffer)
{
	LrgControlNet *self = LRG_CONTROL_NET (stateful);
	guint          i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->blocks->len);
	for (i = 0; i < self->blocks->len; i++)
	{
		const Block *block = g_ptr_array_index (self->blocks, i);

		lrg_state_buffer_write_string (buffer, block->name);
		lrg_state_buffer_write_uint8 (buffer, (guint8) block->is.kind);
		lrg_state_buffer_write_string (buffer, block->is.inputs);
		lrg_state_buffer_write_double (buffer, block->is.value);
		lrg_state_buffer_write_double (buffer, block->is.band);
		lrg_state_buffer_write_double (buffer, block->is.seconds);
		lrg_state_buffer_write_double (buffer, block->is.seconds_off);
		lrg_state_buffer_write_string (buffer, block->is.needs);
		lrg_state_buffer_write_double (buffer, block->is.least);
		lrg_state_buffer_write_double (buffer, block->value);
		lrg_state_buffer_write_double (buffer, block->set);
		lrg_state_buffer_write_double (buffer, block->time);
		lrg_state_buffer_write_boolean (buffer, block->was);
		lrg_state_buffer_write_boolean (buffer, block->known);
	}
}

static gboolean
lrg_control_net_load_state (LrgSimStateful  *stateful,
                            LrgStateBuffer  *buffer,
                            GError         **error)
{
	LrgControlNet        *self = LRG_CONTROL_NET (stateful);
	const guint32         version = lrg_state_buffer_read_uint32 (buffer);
	const guint32         n = lrg_state_buffer_read_uint32 (buffer);
	g_autoptr(GPtrArray)  blocks = g_ptr_array_new_with_free_func (block_free);
	g_autoptr(GHashTable) names = g_hash_table_new (g_str_hash, g_str_equal);
	gboolean              sane = version == STATE_VERSION && n <= MAX_BLOCKS && !self->stepping;
	guint                 i;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	for (i = 0; sane && i < n; i++)
	{
		g_autofree gchar *name = lrg_state_buffer_read_string (buffer);
		g_autofree gchar *inputs = NULL;
		g_autofree gchar *needs = NULL;
		LrgControlPart    part;
		Saved             s;
		Block            *block;

		part.kind = (LrgControlKind) lrg_state_buffer_read_uint8 (buffer);
		part.inputs = inputs = lrg_state_buffer_read_string (buffer);
		part.value = lrg_state_buffer_read_double (buffer);
		part.band = lrg_state_buffer_read_double (buffer);
		part.seconds = lrg_state_buffer_read_double (buffer);
		part.seconds_off = lrg_state_buffer_read_double (buffer);
		part.needs = needs = lrg_state_buffer_read_string (buffer);
		part.least = lrg_state_buffer_read_double (buffer);
		s.kind = (guint32) part.kind;
		s.value = lrg_state_buffer_read_double (buffer);
		s.set = lrg_state_buffer_read_double (buffer);
		s.time = lrg_state_buffer_read_double (buffer);
		s.was = lrg_state_buffer_read_boolean (buffer);
		s.known = lrg_state_buffer_read_boolean (buffer);
		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
		block = is_sane (&s) ? make_block (name, &part, NULL) : NULL;
		sane = block != NULL && !g_hash_table_contains (names, block->name);
		if (block == NULL)
			break;
		put_back (block, &s);
		g_ptr_array_add (blocks, block);
		if (sane)
			g_hash_table_insert (names, block->name, block);
	}
	if (!sane)
	{
		g_set_error (error, LRG_CONTROL_ERROR, LRG_CONTROL_ERROR_STATE, "The state of control logic is damaged, or of version %u and not %u", version, STATE_VERSION);
		return FALSE;
	}
	g_clear_pointer (&self->order, g_ptr_array_unref);
	self->changes++;
	g_hash_table_unref (self->names);
	g_ptr_array_unref (self->blocks);
	self->names = g_steal_pointer (&names);
	self->blocks = g_steal_pointer (&blocks);
	return TRUE;
}

static void
lrg_control_net_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_control_net_get_state_id;
	iface->save_state = lrg_control_net_save_state;
	iface->load_state = lrg_control_net_load_state;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_control_net_finalize (GObject *object)
{
	LrgControlNet *self = LRG_CONTROL_NET (object);

	if (self->meter_destroy != NULL)
		self->meter_destroy (self->meter_data);
	g_clear_pointer (&self->order, g_ptr_array_unref);
	self->changes++;
	g_hash_table_unref (self->names);
	g_ptr_array_unref (self->blocks);
	G_OBJECT_CLASS (lrg_control_net_parent_class)->finalize (object);
}

static void
lrg_control_net_class_init (LrgControlNetClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_control_net_finalize;

	/**
	 * LrgControlNet::changed:
	 * @self: the net
	 * @name: the block
	 * @value: its number now
	 *
	 * A block went on or off, or a counter counted. Emitted after all of a step is
	 * done; anything may be changed in a handler.
	 *
	 * Since: 0.42
	 */
	signals[SIGNAL_CHANGED] = g_signal_new ("changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_STRING,
	                                        G_TYPE_DOUBLE);
}

static void
lrg_control_net_init (LrgControlNet *self)
{
	self->blocks = g_ptr_array_new_with_free_func (block_free);
	self->names = g_hash_table_new (g_str_hash, g_str_equal);
}

LrgControlNet *
lrg_control_net_new (void)
{
	return g_object_new (LRG_TYPE_CONTROL_NET, NULL);
}
