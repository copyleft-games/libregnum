/* lrg-substance.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSubstance: a table of values that others may read at any time, and the
 * laws that make other numbers of them.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../lrg-log.h"
#include "lrg-laminate.h"
#include "lrg-make-private.h"
#include "lrg-substance-private.h"

#define WATER_DENSITY    (998.2)
#define WATER_TENSION    (0.0728)
#define WATER_DISPERSION (0.0218)

struct _LrgSubstance
{
	GObject        parent_instance;

	GWeakRef       library;
	gchar         *name;
	SubstanceData *data;          /* atomic; replaced, never changed */
	guint          generation;    /* atomic: of the registry when it was made */

	const gchar   *title;         /* atomic; interned */

	GMutex         lock;          /* of what follows */
	SubstanceDoc  *doc;

	GRecMutex            parts_lock;    /* of what follows */
	LrgLaminate         *laminate;      /* of what it is put together from; NULL: not asked for */
	guint64              laminate_of;   /* stamp of its table */
};

G_DEFINE_FINAL_TYPE (LrgSubstance, lrg_substance, G_TYPE_OBJECT)

enum
{
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

GType
lrg_substance_origin_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SUBSTANCE_ORIGIN_UNKNOWN, "LRG_SUBSTANCE_ORIGIN_UNKNOWN", "unknown" },
			{ LRG_SUBSTANCE_ORIGIN_GIVEN, "LRG_SUBSTANCE_ORIGIN_GIVEN", "given" },
			{ LRG_SUBSTANCE_ORIGIN_TAKEN_OVER, "LRG_SUBSTANCE_ORIGIN_TAKEN_OVER", "taken-over" },
			{ LRG_SUBSTANCE_ORIGIN_WORKED_OUT, "LRG_SUBSTANCE_ORIGIN_WORKED_OUT", "worked-out" },
			{ LRG_SUBSTANCE_ORIGIN_GUESSED, "LRG_SUBSTANCE_ORIGIN_GUESSED", "guessed" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSubstanceOrigin", values));
	}
	return type;
}

GType
lrg_substance_axis_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SUBSTANCE_AXIS_TEMPERATURE, "LRG_SUBSTANCE_AXIS_TEMPERATURE", "temperature" },
			{ LRG_SUBSTANCE_AXIS_WETNESS, "LRG_SUBSTANCE_AXIS_WETNESS", "wetness" },
			{ LRG_SUBSTANCE_AXIS_RATE, "LRG_SUBSTANCE_AXIS_RATE", "rate" },
			{ LRG_SUBSTANCE_AXIS_FREQUENCY, "LRG_SUBSTANCE_AXIS_FREQUENCY", "frequency" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSubstanceAxis", values));
	}
	return type;
}

static void
lrg_substance_finalize (GObject *object)
{
	LrgSubstance *self = LRG_SUBSTANCE (object);

	g_weak_ref_clear (&self->library);
	_lrg_substance_data_free (self->data);
	_lrg_substance_doc_unref (self->doc);
	g_free (self->name);
	g_mutex_clear (&self->lock);
	g_clear_object (&self->laminate);
	g_rec_mutex_clear (&self->parts_lock);
	G_OBJECT_CLASS (lrg_substance_parent_class)->finalize (object);
}

static void
lrg_substance_class_init (LrgSubstanceClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_substance_finalize;

	/**
	 * LrgSubstance::changed:
	 * @self: the material
	 *
	 * Its values are others now: the file was changed, or lrg_substance_set() was
	 * called.  Comes from the thread that noticed.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_CHANGED] = g_signal_new ("changed", LRG_TYPE_SUBSTANCE, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_substance_init (LrgSubstance *self)
{
	g_weak_ref_init (&self->library, NULL);
	g_mutex_init (&self->lock);
	g_rec_mutex_init (&self->parts_lock);
}

/* ==========================================================================
 * Old tables
 *
 * A reader notes the epoch it came in and goes again; whoever replaces a table raises
 * the epoch and frees what was replaced before the oldest reader came.  Readers never
 * wait, and what waits for them is as much as is replaced while one of them is inside,
 * which is less than a microsecond.
 * ========================================================================== */

typedef struct _Reader Reader;

struct _Reader
{
	gsize   epoch;       /* atomic; 0: not inside */
	guint   depth;       /* of this thread alone */
	gint    taken;       /* atomic */
	Reader *next;        /* they are never freed, but used again by other threads */
};

typedef struct
{
	SubstanceData *data;
	gsize          epoch;      /* who came in this one or later cannot have it */
} Waiting;

static void give_back (gpointer data);

static GPrivate         at_the_end = G_PRIVATE_INIT (give_back);
static __thread Reader *my_reader;             /* the same, quicker to get */
static Reader          *readers;               /* atomic */
static gsize            epoch = 1;              /* atomic */
static GMutex           waiting_lock;
static GArray          *waiting;

static void
give_back (gpointer data)
{
	/* whoever runs after this in the thread that ends takes another one */
	my_reader = NULL;
	g_atomic_int_set (&((Reader *) data)->taken, FALSE);
}

static Reader *
take_reader (void)
{
	Reader *reader;

	for (reader = g_atomic_pointer_get (&readers); reader != NULL; reader = reader->next)
		if (g_atomic_int_compare_and_exchange (&reader->taken, FALSE, TRUE))
			break;
	if (reader == NULL)
	{
		reader = g_new0 (Reader, 1);
		reader->taken = TRUE;
		do
			reader->next = g_atomic_pointer_get (&readers);
		while (!g_atomic_pointer_compare_and_exchange (&readers, reader->next, reader));
	}
	my_reader = reader;
	g_private_set (&at_the_end, reader);
	return reader;
}

gpointer
_lrg_substance_enter (void)
{
	Reader *reader = my_reader;

	if (G_UNLIKELY (reader == NULL))
		reader = take_reader ();
	/* in one order for all with the loads and stores of the tables: either the writer
	 * sees that somebody is inside, or he who is sees the new table */
	if (reader->depth++ == 0)
		__atomic_store_n (&reader->epoch, __atomic_load_n (&epoch, __ATOMIC_ACQUIRE), __ATOMIC_SEQ_CST);
	return reader;
}

void
_lrg_substance_leave (gpointer data)
{
	Reader *reader = data;

	if (--reader->depth == 0)
		__atomic_store_n (&reader->epoch, 0, __ATOMIC_RELEASE);
}

/* Takes @data, which no substance points at any more. */
static void
retire (SubstanceData *data)
{
	Waiting       mine;
	gsize         oldest = G_MAXSIZE;
	const Reader *reader;
	guint         i;

	mine.data = data;
	mine.epoch = __atomic_add_fetch (&epoch, 1, __ATOMIC_SEQ_CST);
	g_mutex_lock (&waiting_lock);
	if (waiting == NULL)
		waiting = g_array_new (FALSE, FALSE, sizeof (Waiting));
	g_array_append_val (waiting, mine);
	for (reader = g_atomic_pointer_get (&readers); reader != NULL; reader = reader->next)
	{
		const gsize since = __atomic_load_n (&reader->epoch, __ATOMIC_SEQ_CST);

		if (since != 0)
			oldest = MIN (oldest, since);
	}
	for (i = waiting->len; i > 0; i--)
	{
		const Waiting *old = &g_array_index (waiting, Waiting, i - 1);

		if (old->epoch > oldest)
			continue;
		_lrg_substance_data_free (old->data);
		g_array_remove_index_fast (waiting, i - 1);
	}
	g_mutex_unlock (&waiting_lock);
}

guint
_lrg_substance_get_n_waiting (void)
{
	guint n;

	g_mutex_lock (&waiting_lock);
	n = waiting != NULL ? waiting->len : 0;
	g_mutex_unlock (&waiting_lock);
	return n;
}

LrgSubstance *
_lrg_substance_new (LrgSubstanceLibrary *library,
                    SubstanceDoc        *doc,
                    SubstanceData       *data)
{
	LrgSubstance *self = g_object_new (LRG_TYPE_SUBSTANCE, NULL);

	g_weak_ref_set (&self->library, library);
	self->name = g_strdup (doc->name);
	self->doc = _lrg_substance_doc_ref (doc);
	self->title = g_intern_string (doc->title);
	self->data = data;
	self->generation = _lrg_substance_property_get_generation ();
	return self;
}

gboolean
_lrg_substance_replace (LrgSubstance  *self,
                        SubstanceDoc  *doc,
                        SubstanceData *data)
{
	const guint    generation = _lrg_substance_property_get_generation ();
	SubstanceDoc  *old_doc = NULL;
	SubstanceData *old;
	gboolean       differs;

	g_mutex_lock (&self->lock);
	if (doc != self->doc)
	{
		old_doc = self->doc;
		self->doc = _lrg_substance_doc_ref (doc);
		g_atomic_pointer_set (&self->title, g_intern_string (doc->title));
	}
	differs = data->stamp != self->data->stamp;
	old = data;
	if (differs)
	{
		old = __atomic_exchange_n (&self->data, data, __ATOMIC_SEQ_CST);
		_lrg_substance_note_change ();
	}
	g_atomic_int_set (&self->generation, generation);
	g_mutex_unlock (&self->lock);
	if (differs)
		retire (old);
	else
		_lrg_substance_data_free (old);
	_lrg_substance_doc_unref (old_doc);
	return differs;
}

SubstanceDoc *
_lrg_substance_ref_doc (LrgSubstance *self)
{
	SubstanceDoc *doc;

	g_mutex_lock (&self->lock);
	doc = _lrg_substance_doc_ref (self->doc);
	g_mutex_unlock (&self->lock);
	return doc;
}

LrgSubstanceLibrary *
_lrg_substance_ref_library (LrgSubstance *self)
{
	return g_weak_ref_get (&self->library);
}

/* Properties that were declared since it was read are looked up now; it happens
 * once, by whoever asks first. */
static void
renew (LrgSubstance *self)
{
	const guint                    generation = _lrg_substance_property_get_generation ();
	g_autoptr(LrgSubstanceLibrary) library = g_weak_ref_get (&self->library);

	if (library != NULL)
		_lrg_substance_library_renew (library, self);
	/* whether that went well or not, it is not tried again for the same reason */
	g_atomic_int_set (&self->generation, generation);
}

const SubstanceData *
_lrg_substance_get_data (LrgSubstance *self)
{
	if (G_UNLIKELY ((guint) g_atomic_int_get (&self->generation) != _lrg_substance_property_get_generation ()))
		renew (self);
	return __atomic_load_n (&self->data, __ATOMIC_SEQ_CST);
}

static guint changes = 1;     /* atomic */

void
_lrg_substance_note_change (void)
{
	g_atomic_int_inc (&changes);
}

guint
_lrg_substance_get_changes (void)
{
	return g_atomic_int_get (&changes);
}

void
_lrg_substance_emit_changed (LrgSubstance *self)
{
	_lrg_substance_note_change ();
	g_signal_emit (self, signals[SIGNAL_CHANGED], 0);
}

static inline const SubstanceValue *
value_of (const SubstanceData *data,
          guint                property)
{
	return property < data->n_slots && data->slots[property] != 0 ? &data->values[data->slots[property] - 1u] : NULL;
}

typedef struct
{
	const SubstanceData *data;
	const gdouble       *at;
	LrgSubstance        *self;
} Asked;

static gdouble value_at (LrgSubstance         *self,
                         const SubstanceData  *data,
                         const SubstanceValue *v,
                         const gdouble        *at);

static gdouble
ask_at (guint    property,
        gpointer user_data)
{
	const Asked          *asked = user_data;
	const SubstanceValue *v = value_of (asked->data, property);

	if (asked->data->parts != NULL)
		return lrg_substance_get_at (asked->self, property, asked->at[0], asked->at[1], asked->at[2]);
	return v != NULL ? value_at (asked->self, asked->data, v, asked->at) : NAN;
}

static gdouble
value_at (LrgSubstance         *self,
          const SubstanceData  *data,
          const SubstanceValue *v,
          const gdouble        *at)
{
	Asked asked = { data, at, self };

	if (v->kind != LRG_SUBSTANCE_KIND_NUMBER)
		return NAN;
	if (v->rule != NULL)
		return _lrg_substance_rule_run (v->rule, ask_at, &asked);
	return v->base * _lrg_substance_value_curves (v, at);
}

/* What is put together from others knows what follows from them; what its own file, or
 * that of a material it is based on, says of the whole wins, what is only usual in its
 * class does not. */
static gboolean
ask_parts (LrgSubstance         *self,
           const SubstanceData  *data,
           const SubstanceValue *v,
           const gchar          *property,
           gdouble               temperature,
           gdouble               wetness,
           gdouble               rate,
           gdouble              *out_value)
{
	if (data->parts == NULL || property == NULL ||
	    (v != NULL && (v->origin == LRG_SUBSTANCE_ORIGIN_GIVEN || v->origin == LRG_SUBSTANCE_ORIGIN_TAKEN_OVER ||
	                   (v->rule != NULL && !_lrg_laminate_works_out (property)))))
		return FALSE;
	if (v == NULL && !_lrg_laminate_works_out (property))
	{
		/* a law that makes it of others holds for the whole as well: how fast warmth goes
		 * through follows from what conducts and what holds it, and is no mean */
		const guint    number = lrg_substance_property_find (property);
		SubstanceRule *rule = number != 0 ? _lrg_substance_property_get_rule (number) : NULL;
		const gdouble  at[SUBSTANCE_AXES] = { temperature, wetness, rate, NAN };
		Asked          asked = { data, at, self };

		*out_value = rule != NULL ? _lrg_substance_rule_run (rule, ask_at, &asked) : NAN;
		if (isfinite (*out_value))
			return TRUE;
	}
	g_rec_mutex_lock (&self->parts_lock);
	if (self->laminate_of != data->stamp)
	{
		g_autofree gchar  *text = g_strconcat ("type: material\n", data->parts, NULL);
		g_autoptr(GError)  error = NULL;

		self->laminate_of = data->stamp;
		g_clear_object (&self->laminate);
		self->laminate = lrg_laminate_new_from_data (text, -1, NULL, NULL, &error);
		if (self->laminate == NULL)
			lrg_warning (LRG_LOG_DOMAIN_CORE, "Materials: %s: what it is put together from: %s", self->name, error->message);
	}
	*out_value = self->laminate != NULL ? lrg_laminate_ask (self->laminate, property, temperature, wetness, rate) : NAN;
	g_rec_mutex_unlock (&self->parts_lock);
	return isfinite (*out_value);
}

static const gchar *
name_of (guint property)
{
	const LrgSubstanceProperty *p = lrg_substance_property_get (property);

	return p != NULL ? p->name : NULL;
}

/* ==========================================================================
 * Asking
 * ========================================================================== */

const gchar *
lrg_substance_get_name (LrgSubstance *self)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NULL);
	return self->name;
}

const gchar *
lrg_substance_get_title (LrgSubstance *self)
{
	const gchar *title;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NULL);
	title = g_atomic_pointer_get (&self->title);
	return title != NULL ? title : self->name;
}

const gchar *
lrg_substance_get_class_name (LrgSubstance *self)
{
	const gchar *name;
	gpointer     reader;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NULL);
	reader = _lrg_substance_enter ();
	name = _lrg_substance_get_data (self)->class_name;
	_lrg_substance_leave (reader);
	return name;
}

const gchar * const *
lrg_substance_get_lineage (LrgSubstance *self)
{
	const gchar **lineage;
	gpointer      reader;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NULL);
	reader = _lrg_substance_enter ();
	lineage = _lrg_substance_get_data (self)->lineage;
	_lrg_substance_leave (reader);
	return (const gchar * const *) lineage;
}

gchar *
lrg_substance_get_path (LrgSubstance *self)
{
	gchar *path;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NULL);
	g_mutex_lock (&self->lock);
	path = g_strdup (self->doc->path);
	g_mutex_unlock (&self->lock);
	return path;
}

gdouble
lrg_substance_get (LrgSubstance *self,
                   guint         property)
{
	const SubstanceData  *data;
	const SubstanceValue *v;
	gpointer              reader;
	gdouble               out;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NAN);
	reader = _lrg_substance_enter ();
	data = _lrg_substance_get_data (self);
	v = value_of (data, property);
	if (data->parts != NULL && ask_parts (self, data, v, name_of (property), NAN, NAN, NAN, &out))
		;
	else if (data->parts != NULL && v != NULL && v->rule != NULL)
		out = lrg_substance_get_at (self, property, NAN, NAN, NAN);
	else
		out = v != NULL ? v->plain : NAN;
	_lrg_substance_leave (reader);
	return out;
}

gdouble
lrg_substance_get_at (LrgSubstance *self,
                      guint         property,
                      gdouble       temperature,
                      gdouble       wetness,
                      gdouble       rate)
{
	const gdouble         at[SUBSTANCE_AXES] = { temperature, wetness, rate, NAN };
	const SubstanceData  *data;
	const SubstanceValue *v;
	gpointer              reader;
	gdouble               out;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NAN);
	reader = _lrg_substance_enter ();
	data = _lrg_substance_get_data (self);
	v = value_of (data, property);
	if (data->parts == NULL || !ask_parts (self, data, v, name_of (property), temperature, wetness, rate, &out))
		out = v != NULL ? value_at (self, data, v, at) : NAN;
	_lrg_substance_leave (reader);
	return out;
}

gdouble
lrg_substance_get_along (LrgSubstance     *self,
                         guint             property,
                         LrgSubstanceAxis  axis,
                         gdouble           x)
{
	gdouble               at[SUBSTANCE_AXES] = { NAN, NAN, NAN, NAN };
	const SubstanceData  *data;
	const SubstanceValue *v;
	gpointer              reader;
	gdouble               out;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self) && (guint) axis < SUBSTANCE_AXES, NAN);
	at[axis] = x;
	reader = _lrg_substance_enter ();
	data = _lrg_substance_get_data (self);
	v = value_of (data, property);
	if (data->parts != NULL && axis != LRG_SUBSTANCE_AXIS_FREQUENCY)
		out = lrg_substance_get_at (self, property, at[0], at[1], at[2]);
	else
		out = v != NULL ? value_at (self, data, v, at) : NAN;
	_lrg_substance_leave (reader);
	return out;
}

gdouble
lrg_substance_ask (gpointer     self,
                   const gchar *property,
                   gdouble      temperature,
                   gdouble      wetness,
                   gdouble      rate)
{
	const guint number = property != NULL ? lrg_substance_property_find (property) : 0;

	g_return_val_if_fail (property != NULL, NAN);
	if (number == 0 && LRG_IS_SUBSTANCE (self))
	{
		/* a name only parts know: "first-crack", "bending-stiffness" */
		const SubstanceData *data = _lrg_substance_get_data (self);
		gdouble              value;

		return ask_parts (self, data, NULL, property, temperature, wetness, rate, &value) ? value : NAN;
	}
	return lrg_substance_get_at (self, number, temperature, wetness, rate);
}

const gchar *
lrg_substance_get_text (LrgSubstance *self,
                        guint         property)
{
	const SubstanceValue *v;
	gpointer              reader;
	const gchar          *out;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NULL);
	reader = _lrg_substance_enter ();
	v = value_of (_lrg_substance_get_data (self), property);
	out = v != NULL && v->kind == LRG_SUBSTANCE_KIND_TEXT ? v->text : NULL;
	_lrg_substance_leave (reader);
	return out;
}

gboolean
lrg_substance_get_color (LrgSubstance *self,
                         guint         property,
                         gfloat       *out_color)
{
	const SubstanceValue *v;
	gpointer              reader;
	gboolean              is_color;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self) && out_color != NULL, FALSE);
	reader = _lrg_substance_enter ();
	v = value_of (_lrg_substance_get_data (self), property);
	is_color = v != NULL && v->kind == LRG_SUBSTANCE_KIND_COLOR;
	if (is_color)
		memcpy (out_color, v->color, sizeof v->color);
	_lrg_substance_leave (reader);
	return is_color;
}

LrgSubstanceOrigin
lrg_substance_get_origin (LrgSubstance *self,
                          guint         property)
{
	const SubstanceData  *data;
	const SubstanceValue *v;
	gpointer              reader;
	LrgSubstanceOrigin    out;
	gdouble               value;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), LRG_SUBSTANCE_ORIGIN_UNKNOWN);
	reader = _lrg_substance_enter ();
	data = _lrg_substance_get_data (self);
	v = value_of (data, property);
	out = v != NULL ? v->origin : LRG_SUBSTANCE_ORIGIN_UNKNOWN;
	if (data->parts != NULL && ask_parts (self, data, v, name_of (property), NAN, NAN, NAN, &value))
		out = LRG_SUBSTANCE_ORIGIN_WORKED_OUT;
	_lrg_substance_leave (reader);
	return out;
}

gboolean
lrg_substance_is_guess (LrgSubstance *self,
                        guint         property)
{
	const SubstanceValue *v;
	gpointer              reader;
	gboolean              out;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), FALSE);
	reader = _lrg_substance_enter ();
	v = value_of (_lrg_substance_get_data (self), property);
	out = v != NULL && v->guess;
	/* what follows from its parts is no guess of its class */
	if (out && _lrg_substance_get_data (self)->parts != NULL)
		out = lrg_substance_get_origin (self, property) != LRG_SUBSTANCE_ORIGIN_WORKED_OUT || v->origin == LRG_SUBSTANCE_ORIGIN_WORKED_OUT;
	_lrg_substance_leave (reader);
	return out;
}

const gchar *
lrg_substance_get_source (LrgSubstance *self,
                          guint         property)
{
	const SubstanceValue *v;
	gpointer              reader;
	const gchar          *out;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NULL);
	reader = _lrg_substance_enter ();
	v = value_of (_lrg_substance_get_data (self), property);
	out = v != NULL ? v->source : NULL;
	_lrg_substance_leave (reader);
	return out;
}

const gchar *
lrg_substance_get_giver (LrgSubstance *self,
                         guint         property)
{
	const SubstanceValue *v;
	gpointer              reader;
	const gchar          *out;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NULL);
	reader = _lrg_substance_enter ();
	v = value_of (_lrg_substance_get_data (self), property);
	out = v != NULL ? v->from : NULL;
	_lrg_substance_leave (reader);
	return out;
}

static gboolean
changes_with (const SubstanceData *data,
              guint                property,
              LrgSubstanceAxis     axis)
{
	const SubstanceValue *v = value_of (data, property);
	const guint          *inputs;
	guint                 n;
	guint                 i;

	if (v == NULL)
		return FALSE;
	if (v->rule == NULL)
		return v->curves[axis] != NULL;
	inputs = _lrg_substance_rule_get_inputs (v->rule, &n);
	for (i = 0; i < n; i++)
		if (changes_with (data, inputs[i], axis))
			return TRUE;
	return FALSE;
}

gboolean
lrg_substance_has_curve (LrgSubstance     *self,
                         guint             property,
                         LrgSubstanceAxis  axis)
{
	gpointer reader;
	gboolean has;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self) && (guint) axis < SUBSTANCE_AXES, FALSE);
	reader = _lrg_substance_enter ();
	has = changes_with (_lrg_substance_get_data (self), property, axis);
	_lrg_substance_leave (reader);
	return has;
}

gchar *
lrg_substance_describe (LrgSubstance *self,
                        guint         property)
{
	const SubstanceValue       *v;
	const LrgSubstanceProperty *p;
	GString                    *out;
	gpointer                    reader;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NULL);
	p = lrg_substance_property_get (property);
	reader = _lrg_substance_enter ();
	v = value_of (_lrg_substance_get_data (self), property);
	if (p != NULL && _lrg_substance_get_data (self)->parts != NULL && lrg_substance_get_origin (self, property) == LRG_SUBSTANCE_ORIGIN_WORKED_OUT &&
	    (v == NULL || v->origin != LRG_SUBSTANCE_ORIGIN_WORKED_OUT))
	{
		g_autofree gchar *number = lrg_substance_format_number (lrg_substance_get (self, property), p->unit);

		_lrg_substance_leave (reader);
		return g_strconcat (number, ", worked out from its parts", NULL);
	}
	if (v == NULL || p == NULL)
	{
		_lrg_substance_leave (reader);
		return g_strdup ("not known");
	}
	out = g_string_new (NULL);
	if (v->text != NULL)
		g_string_append (out, v->text);
	else
	{
		g_autofree gchar *number = lrg_substance_format_number (v->plain, p->unit);

		g_string_append (out, number);
	}
	switch (v->origin)
	{
	case LRG_SUBSTANCE_ORIGIN_TAKEN_OVER: g_string_append_printf (out, ", taken over from %s", v->from != NULL ? v->from : "?"); break;
	case LRG_SUBSTANCE_ORIGIN_WORKED_OUT: g_string_append (out, ", worked out"); break;
	case LRG_SUBSTANCE_ORIGIN_GUESSED:
		if (v->from != NULL)
			g_string_append_printf (out, ", usual for %s", v->from);
		else
			g_string_append (out, ", usual for anything");
		break;
	case LRG_SUBSTANCE_ORIGIN_GIVEN:
	case LRG_SUBSTANCE_ORIGIN_UNKNOWN:
	default: break;
	}
	if (v->source != NULL)
		g_string_append_printf (out, " (%s)", v->source);
	if (v->guess && (v->source == NULL || g_ascii_strncasecmp (v->source, "guess", 5) != 0))
		g_string_append (out, ", a guess");
	_lrg_substance_leave (reader);
	return g_string_free (out, FALSE);
}

/* ==========================================================================
 * Changing and saving
 * ========================================================================== */

gchar *
lrg_substance_to_data (LrgSubstance *self)
{
	g_autoptr(SubstanceDoc) doc = NULL;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NULL);
	doc = _lrg_substance_ref_doc (self);
	return _lrg_substance_doc_to_data (doc);
}

gboolean
lrg_substance_save (LrgSubstance  *self,
                    const gchar   *path,
                    GError       **error)
{
	g_autofree gchar  *data = NULL;
	g_autoptr(GError)  local = NULL;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self) && path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
	data = lrg_substance_to_data (self);
	if (g_file_set_contents (path, data, -1, &local))
		return TRUE;
	g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_IO, "%s: %s", path, local->message);
	return FALSE;
}

/* ==========================================================================
 * Laws
 * ========================================================================== */

/* The handles of what the laws need, resolved once. */
static guint
handle (const gchar *name,
        gsize       *slot)
{
	if (g_once_init_enter (slot))
		g_once_init_leave (slot, lrg_substance_property_find (name));
	return (guint) *slot;
}

#define ASK(self, name) \
	(G_GNUC_EXTENSION ({ static gsize slot_ = 0; lrg_substance_get ((self), handle ((name), &slot_)); }))

gdouble
lrg_substance_get_wet_density (LrgSubstance *self,
                               gdouble       wetness)
{
	gdouble dry;
	gdouble most;
	gdouble swelling;
	gdouble full;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NAN);
	dry = ASK (self, "density");
	if (!(wetness > 0.0))
		return dry;
	most = ASK (self, "water-capacity");
	swelling = ASK (self, "swelling");
	/* it takes all it holds to swell fully; what is more clings outside */
	full = most > 0.0 ? MIN (wetness / most, 1.0) : 0.0;
	return dry * (1.0 + wetness) / (1.0 + full * (isfinite (swelling) ? swelling : 0.0));
}

gdouble
lrg_substance_get_wall_mass (LrgSubstance *self,
                             gdouble       thickness,
                             gdouble       wetness)
{
	gdouble dry;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NAN);
	dry = ASK (self, "density");
	return thickness > 0.0 ? dry * thickness * (1.0 + (wetness > 0.0 ? wetness : 0.0)) : 0.0;
}

gdouble
lrg_substance_get_sound_loss (LrgSubstance *self,
                              gdouble       thickness,
                              gdouble       frequency)
{
	gdouble mass;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NAN);
	mass = lrg_substance_get_wall_mass (self, thickness, 0.0);
	if (!(mass > 0.0) || !(frequency > 0.0))
		return isnan (mass) ? NAN : 0.0;
	return MAX (20.0 * log10 (mass * frequency) - 47.0, 0.0);
}

gdouble
lrg_substance_get_sound_speed (LrgSubstance *self,
                               gboolean      block)
{
	gdouble poisson;
	gdouble room;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NAN);
	if (!block)
		return ASK (self, "sound-speed");
	poisson = ASK (self, "poisson-ratio");
	room = (1.0 + poisson) * (1.0 - 2.0 * poisson);
	/* what cannot be pressed together carries it as fast as water does */
	if (!(room > 0.003))
		return MAX (1500.0, ASK (self, "sound-speed"));
	return ASK (self, "sound-speed") * sqrt ((1.0 - poisson) / room);
}

gdouble
lrg_substance_get_bar_note (LrgSubstance *self,
                            gdouble       length,
                            gdouble       thickness)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NAN);
	if (!(length > 0.0) || !(thickness > 0.0))
		return NAN;
	/* 22.373 / (2 pi sqrt (12)) */
	return 1.02792 * thickness / (length * length) * ASK (self, "sound-speed");
}

gdouble
lrg_substance_get_plate_note (LrgSubstance *self,
                              gdouble       width,
                              gdouble       height,
                              gdouble       thickness)
{
	gdouble poisson;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NAN);
	if (!(width > 0.0) || !(height > 0.0) || !(thickness > 0.0))
		return NAN;
	poisson = ASK (self, "poisson-ratio");
	/* pi / 2 sqrt (D / m), D = E h^3 / 12 (1 - v^2) */
	return 0.5 * G_PI * (1.0 / (width * width) + 1.0 / (height * height)) * thickness * ASK (self, "sound-speed")
	       / sqrt (12.0 * (1.0 - poisson * poisson));
}

gdouble
lrg_substance_get_lift (LrgSubstance    *self,
                        const LrgLiquid *liquid,
                        gdouble          wetness)
{
	return (liquid != NULL ? liquid->density : WATER_DENSITY) - lrg_substance_get_wet_density (self, wetness);
}

gdouble
lrg_substance_get_water_mark (LrgSubstance    *self,
                              const LrgLiquid *liquid,
                              gdouble          wetness)
{
	const gdouble outside = liquid != NULL ? liquid->density : WATER_DENSITY;
	const gdouble inside = lrg_substance_get_wet_density (self, wetness);

	if (!(outside > 0.0))
		return NAN;
	return isnan (inside) ? NAN : MIN (inside / outside, 1.0);
}

gdouble
lrg_substance_get_liquid_angle (LrgSubstance    *self,
                                const LrgLiquid *liquid)
{
	gdouble water;
	gdouble apolar;
	gdouble polar;      /* roots of the two parts of its surface energy */
	gdouble tension;
	gdouble dispersion;
	gdouble cosine;

	g_return_val_if_fail (LRG_IS_SUBSTANCE (self), NAN);
	water = ASK (self, "water-angle");
	if (liquid == NULL || isnan (water))
		return water;
	apolar = sqrt (ASK (self, "surface-energy-apolar"));
	/* what water does not get from the one part it gets from the other */
	polar = (0.5 * WATER_TENSION * (1.0 + cos (water * G_PI / 180.0)) - apolar * sqrt (WATER_DISPERSION)) / sqrt (WATER_TENSION - WATER_DISPERSION);
	polar = MAX (polar, 0.0);
	tension = liquid->surface_tension;
	dispersion = CLAMP (liquid->dispersion_tension, 0.0f, liquid->surface_tension);
	if (!(tension > 0.0))
		return 0.0;
	if (dispersion <= 0.0)
		dispersion = MIN (tension, WATER_DISPERSION);
	cosine = 2.0 * (apolar * sqrt (dispersion) + polar * sqrt (tension - dispersion)) / tension - 1.0;
	return acos (CLAMP (cosine, -1.0, 1.0)) * 180.0 / G_PI;
}
