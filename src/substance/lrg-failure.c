/* lrg-failure.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The ways to fail that are known, who of them wins, a panel of layers, the
 * balance of energy, and the pieces.  The ways themselves are in
 * lrg-failure-ways.c.
 */

#include "config.h"

#include <string.h>

#include "lrg-failure-private.h"
#include "lrg-failure-ways-private.h"
#include "lrg-failure-settings-private.h"

#define MAX_LAYERS (64u)
#define ROOM       (293.15)

/* ==========================================================================
 * Types
 * ========================================================================== */

#define DEFINE_ENUM(Name, name, ...) \
GType \
name##_get_type (void) \
{ \
	static gsize type = 0; \
	if (g_once_init_enter (&type)) \
	{ \
		static const GEnumValue values[] = { __VA_ARGS__, { 0, NULL, NULL } }; \
		g_once_init_leave (&type, g_enum_register_static (#Name, values)); \
	} \
	return (GType) type; \
}

DEFINE_ENUM (LrgLoadKind, lrg_load_kind,
             { LRG_LOAD_PROJECTILE, "LRG_LOAD_PROJECTILE", "projectile" },
             { LRG_LOAD_BLOW, "LRG_LOAD_BLOW", "blow" },
             { LRG_LOAD_PRESSURE, "LRG_LOAD_PRESSURE", "pressure" },
             { LRG_LOAD_BLAST, "LRG_LOAD_BLAST", "blast" },
             { LRG_LOAD_HEAT, "LRG_LOAD_HEAT", "heat" },
             { LRG_LOAD_SQUEEZE, "LRG_LOAD_SQUEEZE", "squeeze" })

DEFINE_ENUM (LrgLoadNose, lrg_load_nose,
             { LRG_LOAD_NOSE_FLAT, "LRG_LOAD_NOSE_FLAT", "flat" },
             { LRG_LOAD_NOSE_ROUND, "LRG_LOAD_NOSE_ROUND", "round" },
             { LRG_LOAD_NOSE_POINTED, "LRG_LOAD_NOSE_POINTED", "pointed" })

DEFINE_ENUM (LrgFailureWay, lrg_failure_way,
             { LRG_FAILURE_WAY_NOTHING, "LRG_FAILURE_WAY_NOTHING", "nothing" },
             { LRG_FAILURE_WAY_DENT, "LRG_FAILURE_WAY_DENT", "dent" },
             { LRG_FAILURE_WAY_HOLE, "LRG_FAILURE_WAY_HOLE", "hole" },
             { LRG_FAILURE_WAY_CRACK, "LRG_FAILURE_WAY_CRACK", "crack" },
             { LRG_FAILURE_WAY_SHATTER, "LRG_FAILURE_WAY_SHATTER", "shatter" },
             { LRG_FAILURE_WAY_CRATER, "LRG_FAILURE_WAY_CRATER", "crater" },
             { LRG_FAILURE_WAY_SPLINTER, "LRG_FAILURE_WAY_SPLINTER", "splinter" },
             { LRG_FAILURE_WAY_TEAR, "LRG_FAILURE_WAY_TEAR", "tear" },
             { LRG_FAILURE_WAY_BUCKLE, "LRG_FAILURE_WAY_BUCKLE", "buckle" },
             { LRG_FAILURE_WAY_MELT, "LRG_FAILURE_WAY_MELT", "melt" },
             { LRG_FAILURE_WAY_CHAR, "LRG_FAILURE_WAY_CHAR", "char" },
             { LRG_FAILURE_WAY_OTHER, "LRG_FAILURE_WAY_OTHER", "other" })

DEFINE_ENUM (LrgFailurePieceKind, lrg_failure_piece_kind,
             { LRG_FAILURE_PIECE_CHIP, "LRG_FAILURE_PIECE_CHIP", "chip" },
             { LRG_FAILURE_PIECE_SPLINTER, "LRG_FAILURE_PIECE_SPLINTER", "splinter" },
             { LRG_FAILURE_PIECE_SHARD, "LRG_FAILURE_PIECE_SHARD", "shard" },
             { LRG_FAILURE_PIECE_PLUG, "LRG_FAILURE_PIECE_PLUG", "plug" },
             { LRG_FAILURE_PIECE_DUST, "LRG_FAILURE_PIECE_DUST", "dust" })

LrgLoad *
lrg_load_copy (const LrgLoad *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_load_free (LrgLoad *self)
{
	g_free (self);
}

G_DEFINE_BOXED_TYPE (LrgLoad, lrg_load, lrg_load_copy, lrg_load_free)

LrgFailureMark *
lrg_failure_mark_copy (const LrgFailureMark *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_failure_mark_free (LrgFailureMark *self)
{
	g_free (self);
}

G_DEFINE_BOXED_TYPE (LrgFailureMark, lrg_failure_mark, lrg_failure_mark_copy, lrg_failure_mark_free)

static LrgFailureCase *
failure_case_copy (LrgFailureCase *self)
{
	return g_memdup2 (self, sizeof *self);
}

G_DEFINE_BOXED_TYPE (LrgFailureCase, lrg_failure_case, failure_case_copy, g_free)

static LrgFailurePiece *
failure_piece_copy (LrgFailurePiece *self)
{
	return g_memdup2 (self, sizeof *self);
}

G_DEFINE_BOXED_TYPE (LrgFailurePiece, lrg_failure_piece, failure_piece_copy, g_free)

/* ==========================================================================
 * Loads
 * ========================================================================== */

void
lrg_load_init (LrgLoad     *self,
               LrgLoadKind  kind)
{
	g_return_if_fail (self != NULL);
	memset (self, 0, sizeof *self);
	self->kind = kind;
	self->nose = LRG_LOAD_NOSE_ROUND;
}

void
lrg_load_init_projectile (LrgLoad     *self,
                          LrgLoadNose  nose,
                          gdouble      mass,
                          gdouble      diameter,
                          gdouble      speed,
                          gdouble      strength)
{
	g_return_if_fail (self != NULL);
	lrg_load_init (self, LRG_LOAD_PROJECTILE);
	self->nose = nose;
	self->mass = mass;
	self->diameter = diameter;
	self->speed = speed;
	self->strength = strength;
}

gdouble
lrg_load_get_energy (const LrgLoad *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	if (self->kind != LRG_LOAD_PROJECTILE && self->kind != LRG_LOAD_BLOW)
		return 0.0;
	return 0.5 * self->mass * self->speed * self->speed;
}

/* next to nothing is round it any more */
#define SHELL (0.02)

gboolean
lrg_load_is_bare (const LrgLoad *self)
{
	g_return_val_if_fail (self != NULL, FALSE);
	return self->core_mass > 0.0 && self->mass - self->core_mass <= SHELL * self->mass;
}

void
lrg_load_follow (LrgLoad              *self,
                 const LrgFailureMark *mark)
{
	g_return_if_fail (self != NULL && mark != NULL);

	/* a nose that has flattened has no hole in it any more */
	if (mark->diameter_out > 1.1 * self->diameter)
		self->hollow = 0.0;
	self->mass = mark->mass_out;
	self->speed = mark->speed_out;
	self->diameter = MAX (mark->diameter_out, 1e-6);
	self->length = mark->length_out;
	if (!mark->bare)
	{
		self->core_mass = MIN (self->core_mass * (1.0 - mark->broken), self->mass);
		return;
	}
	self->core_mass = self->mass;
	self->core_diameter = self->diameter;
	self->core_length = self->length;
	self->strength = self->core_strength;
	self->hollow = 0.0;
	/* what is left of a broken one has no point */
	self->nose = mark->broken > 0.3 ? LRG_LOAD_NOSE_ROUND : LRG_LOAD_NOSE_POINTED;
}

/* what can be reckoned with: nothing negative, nothing endless */
static void
clean_load (const LrgLoad *in,
            LrgLoad       *out)
{
	*out = *in;
	out->mass = failure_sane (in->mass, 0.0, 1e9);
	out->diameter = failure_sane (in->diameter, 1e-6, 1e4);
	out->speed = failure_sane (in->speed, 0.0, 1e5);
	out->length = failure_sane (in->length, 0.0, 1e4);
	out->angle = failure_sane (fabs (in->angle), 0.0, 0.499 * G_PI);
	out->strength = failure_sane (in->strength, 0.0, 1e13);
	out->pressure = isfinite (in->pressure) ? CLAMP (in->pressure, -1e12, 1e12) : 0.0;
	out->duration = failure_sane (in->duration, 0.0, 1e12);
	out->flux = failure_sane (in->flux, 0.0, 1e12);
	out->force = failure_sane (in->force, 0.0, 1e15);
	out->yaw = failure_sane (in->yaw, 0.0, G_PI);
	out->hollow = failure_sane (in->hollow, 0.0, out->diameter);
	out->core_mass = failure_sane (in->core_mass, 0.0, out->mass);
	out->core_diameter = failure_sane (in->core_diameter, 1e-6, MAX (out->diameter, 1e-6));
	out->core_length = failure_sane (in->core_length, 0.0, 1e4);
	out->core_strength = failure_sane (in->core_strength, 0.0, 1e13);
	out->core_hardness = failure_sane (in->core_hardness, 0.0, 1e13);
	out->heat = failure_sane (in->heat, 0.0, 1e12);
	out->blast = failure_sane (in->blast, 0.0, 1e12);
	if (!(out->length > 0.0))
		out->length = out->mass / (1e4 * 0.25 * G_PI * out->diameter * out->diameter);
}

/* What comes turned shows more of itself: to a layer it is as wide as a disc of what one
 * sees of it, and as much shorter.  Returns that area by the one of its front. */
static gdouble
turn_load (LrgLoad *load)
{
	const gdouble front = 0.25 * G_PI * load->diameter * load->diameter;
	const gdouble side = MAX (0.9 * load->length * load->diameter, front);
	gdouble       much;

	if (load->kind != LRG_LOAD_PROJECTILE || !(load->yaw > 0.0))
		return 1.0;
	much = MAX (hypot (front * cos (load->yaw), side * sin (load->yaw)) / front, 1.0);
	load->diameter *= sqrt (much);
	load->length /= much;
	/* it is not its point that meets it */
	if (load->nose == LRG_LOAD_NOSE_POINTED && sin (load->yaw) > 0.5)
		load->nose = LRG_LOAD_NOSE_ROUND;
	return much;
}

/* ==========================================================================
 * The ways to fail
 * ========================================================================== */

typedef struct
{
	gint            ref_count;
	gchar          *name;
	LrgFailureFunc  func;
	gpointer        user_data;
	GDestroyNotify  destroy;
} Way;

/* A list never changes once it is out: whoever strikes holds on to the one there
 * was, and nothing waits for anybody. */
static GMutex     lock;
static GPtrArray *ways;      /* Way */

static void
way_unref (gpointer data)
{
	Way *self = data;

	if (!g_atomic_int_dec_and_test (&self->ref_count))
		return;
	if (self->destroy != NULL)
		self->destroy (self->user_data);
	g_free (self->name);
	g_free (self);
}

static Way *
way_new (const gchar    *name,
         LrgFailureFunc  func,
         gpointer        user_data,
         GDestroyNotify  destroy)
{
	Way *self = g_new0 (Way, 1);

	self->ref_count = 1;
	self->name = g_strndup (name, LRG_FAILURE_NAME_SIZE - 1);
	self->func = func;
	self->user_data = user_data;
	self->destroy = destroy;
	return self;
}

static GPtrArray *
builtin_ways (void)
{
	GPtrArray            *list = g_ptr_array_new_with_free_func (way_unref);
	const FailureBuiltin *builtin;

	for (builtin = _lrg_failure_get_builtins (); builtin->name != NULL; builtin++)
		g_ptr_array_add (list, way_new (builtin->name, builtin->func, NULL, NULL));
	return list;
}

/* with the lock */
static GPtrArray *
current_ways (void)
{
	if (ways == NULL)
		ways = builtin_ways ();
	return ways;
}

static GPtrArray *
ref_ways (void)
{
	GPtrArray *list;

	g_mutex_lock (&lock);
	list = g_ptr_array_ref (current_ways ());
	g_mutex_unlock (&lock);
	return list;
}

/* The list without @name, and @way, taken, in its place. */
static gboolean
change_ways (const gchar *name,
             Way         *way)
{
	GPtrArray *old;
	GPtrArray *list = g_ptr_array_new_with_free_func (way_unref);
	gboolean   found = FALSE;
	guint      i;

	g_mutex_lock (&lock);
	old = current_ways ();
	for (i = 0; i < old->len; i++)
	{
		Way *each = g_ptr_array_index (old, i);

		if (strncmp (each->name, name, LRG_FAILURE_NAME_SIZE - 1) == 0)
		{
			found = TRUE;
			if (way != NULL)
				g_ptr_array_add (list, way);
			way = NULL;
			continue;
		}
		g_atomic_int_inc (&each->ref_count);
		g_ptr_array_add (list, each);
	}
	if (way != NULL)
		g_ptr_array_add (list, way);
	ways = list;
	g_mutex_unlock (&lock);
	/* the destroy function of a game may register something */
	g_ptr_array_unref (old);
	return found;
}

void
lrg_failure_register (const gchar    *name,
                      LrgFailureFunc  func,
                      gpointer        user_data,
                      GDestroyNotify  destroy)
{
	g_return_if_fail (name != NULL && *name != '\0');
	g_return_if_fail (func != NULL);
	(void) change_ways (name, way_new (name, func, user_data, destroy));
}

gboolean
lrg_failure_unregister (const gchar *name)
{
	g_return_val_if_fail (name != NULL, FALSE);
	return change_ways (name, NULL);
}

void
lrg_failure_restore (void)
{
	GPtrArray *old;

	g_mutex_lock (&lock);
	old = ways;
	ways = NULL;
	g_mutex_unlock (&lock);
	g_clear_pointer (&old, g_ptr_array_unref);
}

gchar **
lrg_failure_list (void)
{
	g_autoptr(GPtrArray) list = ref_ways ();
	gchar              **names = g_new0 (gchar *, list->len + 1u);
	guint                i;

	for (i = 0; i < list->len; i++)
		names[i] = g_strdup (((const Way *) g_ptr_array_index (list, i))->name);
	return names;
}

gdouble
lrg_failure_case_ask (const LrgFailureCase *self,
                      const gchar          *property,
                      gdouble               rate,
                      gdouble               otherwise)
{
	gdouble value = NAN;

	g_return_val_if_fail (self != NULL && property != NULL, otherwise);
	if (self->layer != NULL && self->layer->ask != NULL)
		value = self->layer->ask (self->layer->substance, property, self->layer->temperature, self->layer->wetness, rate);
	if (!isfinite (value))
		return otherwise;
	if (self->settings != NULL && (g_str_has_suffix (property, "-strength") || strcmp (property, "hardness") == 0
	                               || strcmp (property, "toughness") == 0 || strcmp (property, "locked-stress") == 0))
		value *= _lrg_failure_settings_strength (self->settings);
	return value;
}

gdouble
lrg_failure_case_get_constant (const LrgFailureCase *self,
                               const gchar          *name)
{
	g_return_val_if_fail (self != NULL && name != NULL, NAN);
	return lrg_failure_settings_get_constant (self->settings, name);
}

/* ==========================================================================
 * The balance
 * ========================================================================== */

static void
clean_length (gdouble *value,
              gdouble  most)
{
	*value = failure_sane (*value, 0.0, most);
}

/* Whatever a way to fail says, no energy and no mass comes from nowhere. */
static void
settle (const LrgFailureCase *about,
        LrgFailureMark       *mark)
{
	const LrgLoad *load = &about->load;
	const gboolean moves = load->kind == LRG_LOAD_PROJECTILE || load->kind == LRG_LOAD_BLOW;
	const gdouble  thick = about->layer->thickness;
	const gdouble  wide = MIN (about->width, about->height);
	const gdouble  area = about->width * about->height;
	const gdouble  all = failure_sane (lrg_failure_case_ask (about, "density", 0.0, 1000.0), 0.0, 1e6) * area * thick;
	gdouble        left;

	clean_length (&mark->depth, 1e4);
	clean_length (&mark->radius, 0.5 * wide);
	clean_length (&mark->exit_radius, 0.5 * wide);
	clean_length (&mark->open_radius, MAX (mark->radius, mark->exit_radius));
	clean_length (&mark->dent_depth, wide);
	clean_length (&mark->dent_radius, 0.5 * wide);
	clean_length (&mark->crater_radius, 0.5 * wide);
	clean_length (&mark->crater_depth, thick);
	clean_length (&mark->scab_radius, 0.5 * wide);
	clean_length (&mark->scab_depth, thick);
	clean_length (&mark->crack_length, 0.75 * MAX (about->width, about->height));
	clean_length (&mark->split_length, MAX (about->width, about->height));
	clean_length (&mark->split_width, wide);
	clean_length (&mark->fragment_size, wide);
	clean_length (&mark->opening, area);
	clean_length (&mark->piece_size, wide);
	mark->cracks = MIN (mark->cracks, 200u);
	mark->rings = MIN (mark->rings, 20u);
	mark->petals = MIN (mark->petals, 24u);
	mark->limit = failure_sane (mark->limit, 0.0, 1e9);
	mark->name[LRG_FAILURE_NAME_SIZE - 1] = '\0';

	/* no more flies off than there is */
	clean_length (&mark->front_mass, all);
	clean_length (&mark->back_mass, all - mark->front_mass);
	clean_length (&mark->front_speed, 1e5);
	clean_length (&mark->back_speed, 1e5);

	if (!moves)
	{
		mark->mass_out = mark->speed_out = 0.0;
		mark->energy_in = failure_sane (mark->energy_in, 0.0, 1e30);
	}
	else
	{
		mark->mass_out = failure_sane (mark->mass_out, 0.0, load->mass);
		mark->speed_out = failure_sane (mark->speed_out, 0.0, load->speed);
		mark->energy_in = lrg_load_get_energy (load);
	}
	mark->turn = failure_sane (mark->turn, 0.0, G_PI);
	clean_length (&mark->diameter_out, 1e4);
	clean_length (&mark->length_out, 1e4);
	mark->energy_out = 0.5 * mark->mass_out * mark->speed_out * mark->speed_out;
	left = MAX (mark->energy_in - mark->energy_out, 0.0);
	mark->energy_projectile = failure_sane (mark->energy_projectile, 0.0, left);
	left -= mark->energy_projectile;
	mark->energy_pieces = 0.5 * (mark->front_mass * mark->front_speed * mark->front_speed + mark->back_mass * mark->back_speed * mark->back_speed);
	if (mark->energy_pieces > left)
	{
		const gdouble share = sqrt (left / mark->energy_pieces);

		mark->front_speed *= share;
		mark->back_speed *= share;
		mark->energy_pieces = left;
	}
	mark->energy_layer = MAX (left - mark->energy_pieces, 0.0);
	if (moves)
		mark->push = load->mass * load->speed - mark->mass_out * mark->speed_out * cos (mark->turn);
	else
		mark->push = failure_sane (mark->push, 0.0, 1e15);
}

static void
begin_mark (const LrgFailureCase *about,
            LrgFailureMark       *mark)
{
	memset (mark, 0, sizeof *mark);
	mark->mass_out = about->load.mass;
	mark->speed_out = about->load.speed;
	mark->diameter_out = about->load.diameter;
	mark->length_out = about->load.length;
}

/* Whether @mark says more of what happens than @best.  Of the ways there is enough
 * energy for the cheapest does; where there is for none, one that leaves a trace. */
static gboolean
is_likelier (const LrgFailureMark *mark,
             const LrgFailureMark *best,
             gdouble               energy)
{
	const gboolean may = mark->cost <= energy;
	const gboolean might = best->cost <= energy;

	if (may != might)
		return may;
	if (!may && (mark->way == LRG_FAILURE_WAY_NOTHING) != (best->way == LRG_FAILURE_WAY_NOTHING))
		return mark->way != LRG_FAILURE_WAY_NOTHING;
	return mark->cost < best->cost;
}

/* What happens to one layer: of all ways that apply the likeliest. */
static void
strike_layer (GPtrArray            *list,
              const LrgFailureCase *about,
              LrgFailureMark       *best)
{
	gboolean found = FALSE;
	guint    i;

	begin_mark (about, best);
	for (i = 0; i < list->len; i++)
	{
		const Way     *way = g_ptr_array_index (list, i);
		LrgFailureMark mark;

		begin_mark (about, &mark);
		if (!way->func (about, &mark, way->user_data) || !(mark.cost >= 0.0))
			continue;
		if (found && !is_likelier (&mark, best, lrg_load_get_energy (&about->load)))
			continue;
		found = TRUE;
		*best = mark;
		g_strlcpy (best->name, way->name, sizeof best->name);
	}
	if (!found)
		best->through = about->load.kind == LRG_LOAD_PROJECTILE;      /* nobody knows: as air */
	settle (about, best);
}

/* What presses on the front of @about's bullet, Pa: what the layer bears of something that
 * comes through, less in a sheet that bends away, and what has to be thrown aside. */
static gdouble
find_pressure (const LrgFailureCase *about)
{
	gboolean      crushes;
	/* stone: S = 82.6 fc^-0.544 (Frew, Hanchak, Green and Forrestal 1998) */
	const gdouble bears = _lrg_failure_get_bearing (about, 82.6, -0.544, &crushes);
	const gdouble sheet = CLAMP (about->path / (0.75 * about->load.diameter), 0.0, 1.0);
	const gdouble density = failure_sane (lrg_failure_case_ask (about, "density", 0.0, 1000.0), 0.0, 1e6);

	return sheet * (bears + 0.15 * density * about->load.speed * about->load.speed);
}

/* The core of a bullet alone.  What lies behind a short one pushes it; what is round a
 * long one does not (Børvik et al. 2009: a bullet and its bare core have the same limit). */
static void
strike_core (GPtrArray            *list,
             const LrgFailureCase *about,
             LrgFailureMark       *mark)
{
	const LrgLoad *load = &about->load;
	const gdouble  shell = MAX (load->mass - load->core_mass, 0.0);
	const gdouble  long_as = load->core_length > 0.0 ? load->core_length : load->core_diameter;
	/* lead that flows away has pushed for about as long as the core is wide */
	const gdouble  behind = shell * MAX (1.0 - long_as / MAX (0.6 * load->length, 1e-9), 0.0)
	                        * MIN (0.75 * load->core_diameter / MAX (about->path, 1e-9), 1.0);
	const gdouble  face = lrg_failure_case_ask (about, "hardness", 0.0, 0.0);
	const gdouble  low = _lrg_failure_settings_k (about->settings, FAILURE_K_CORE_BREAKS);
	const gdouble  high = _lrg_failure_settings_k (about->settings, FAILURE_K_CORE_CRUMBLES);
	LrgFailureCase alone = *about;
	gdouble        broken = 0.0;
	gdouble        ratio;

	if (load->core_hardness > 0.0 && face > 0.0)
	{
		/* as hard as it is, and harder the faster it comes; a thin skin has no time for it */
		ratio = face / load->core_hardness * CLAMP (0.6 + 0.4 * load->speed / 800.0, 0.6, 1.4);
		broken = CLAMP ((ratio - low) / MAX (high - low, 1e-6), 0.0, 1.0) * CLAMP (about->path / (0.5 * load->core_diameter), 0.0, 1.0);
	}
	/* rubble pushes with less of its weight, on a wider front, and flattens */
	alone.load.mass = (load->core_mass + behind) * (1.0 - 0.3 * broken);
	alone.load.diameter = load->core_diameter * (1.0 + 0.4 * broken);
	alone.load.length = long_as / ((1.0 + 0.4 * broken) * (1.0 + 0.4 * broken));
	alone.load.nose = broken > 0.3 ? LRG_LOAD_NOSE_ROUND : lrg_load_is_bare (load) ? load->nose : LRG_LOAD_NOSE_POINTED;
	/* a nose that is held in all round bears more than a rod: by its hardness, which is
	 * three times its strength for that reason; it is not held in quite as well (a guess) */
	alone.load.strength = broken > 0.3 ? 0.5 * load->core_strength : load->core_hardness > 0.0 ? 0.6 * load->core_hardness : load->core_strength;
	alone.load.core_mass = alone.load.hollow = 0.0;
	strike_layer (list, &alone, mark);
	mark->bare = TRUE;
	mark->broken = broken;
	mark->mass_out = MIN (mark->mass_out, load->core_mass) * (1.0 - 0.6 * broken);
	if (broken <= 0.0 && mark->diameter_out <= 1.001 * load->core_diameter)
		mark->length_out = long_as;
	/* the shell bursts on the face: a splash of lead as wide as the bullet */
	if (shell > SHELL * load->mass)
	{
		if (mark->way == LRG_FAILURE_WAY_NOTHING)
			mark->way = LRG_FAILURE_WAY_DENT;
		mark->crater_radius = MAX (mark->crater_radius, 0.55 * load->diameter);
		mark->crater_depth = MAX (mark->crater_depth, MIN (0.05 * load->diameter, 0.5 * about->layer->thickness));
		mark->energy_projectile += 0.5 * shell * load->speed * load->speed;
	}
	settle (about, mark);
}

/* A bullet with a hard core: whole, or its core alone when the layer tears off what is
 * round it, whichever gets further. */
static void
strike_with_parts (GPtrArray            *list,
                   const LrgFailureCase *about,
                   LrgFailureMark       *best)
{
	const LrgLoad *load = &about->load;
	LrgFailureMark bare;

	if (load->kind != LRG_LOAD_PROJECTILE || !(load->core_mass > 0.0))
	{
		strike_layer (list, about, best);
		return;
	}
	if (lrg_load_is_bare (load))
	{
		strike_core (list, about, best);
		return;
	}
	strike_layer (list, about, best);
	if (!(find_pressure (about) > _lrg_failure_settings_k (about->settings, FAILURE_K_SHELL_HOLDS) * load->strength))
		return;
	strike_core (list, about, &bare);
	if (bare.through != best->through ? bare.through : bare.through ? bare.speed_out >= best->speed_out : bare.depth >= best->depth)
		*best = bare;
	else
		/* all of it goes on together, and what broke in it is broken */
		best->broken = bare.broken;
}

/* ==========================================================================
 * Panels
 * ========================================================================== */

struct _LrgFailurePanel
{
	gdouble  width;
	gdouble  height;
	gboolean held;
	gboolean backed;
	GArray  *layers;      /* LrgFailureLayer */
	LrgFailureSettings *settings;    /* nullable */
};

LrgFailurePanel *
lrg_failure_panel_new (gdouble  width,
                       gdouble  height,
                       gboolean held)
{
	LrgFailurePanel *self = g_new0 (LrgFailurePanel, 1);

	self->width = failure_sane (width, 1e-4, 1e6);
	self->height = failure_sane (height, 1e-4, 1e6);
	self->held = held;
	self->layers = g_array_new (FALSE, TRUE, sizeof (LrgFailureLayer));
	return self;
}

LrgFailurePanel *
lrg_failure_panel_copy (const LrgFailurePanel *self)
{
	LrgFailurePanel *copy;

	if (self == NULL)
		return NULL;
	copy = g_memdup2 (self, sizeof *self);
	copy->layers = g_array_copy (self->layers);
	if (copy->settings != NULL)
		g_object_ref (copy->settings);
	return copy;
}

void
lrg_failure_panel_free (LrgFailurePanel *self)
{
	if (self == NULL)
		return;
	g_array_unref (self->layers);
	g_clear_object (&self->settings);
	g_free (self);
}

G_DEFINE_BOXED_TYPE (LrgFailurePanel, lrg_failure_panel, lrg_failure_panel_copy, lrg_failure_panel_free)

void
lrg_failure_panel_set_settings (LrgFailurePanel    *self,
                                LrgFailureSettings *settings)
{
	g_return_if_fail (self != NULL && (settings == NULL || LRG_IS_FAILURE_SETTINGS (settings)));
	g_set_object (&self->settings, settings);
}

void
lrg_failure_panel_set_backed (LrgFailurePanel *self,
                              gboolean         backed)
{
	g_return_if_fail (self != NULL);
	self->backed = backed;
}

guint
lrg_failure_panel_add_layer (LrgFailurePanel     *self,
                             LrgSubstanceAskFunc  ask,
                             gpointer             substance,
                             gdouble              thickness,
                             gdouble              gap)
{
	LrgFailureLayer layer = { NULL, NULL, 0.0, 0.0, ROOM, 0.0 };

	g_return_val_if_fail (self != NULL && ask != NULL, 0);
	g_return_val_if_fail (self->layers->len < MAX_LAYERS, self->layers->len - 1u);
	layer.ask = ask;
	layer.substance = substance;
	layer.thickness = failure_sane (thickness, 0.0, 1e5);
	layer.gap = failure_sane (gap, 0.0, 1e6);
	g_array_append_val (self->layers, layer);
	return self->layers->len - 1u;
}

void
lrg_failure_panel_set_state (LrgFailurePanel *self,
                             guint            layer,
                             gdouble          thickness,
                             gdouble          temperature,
                             gdouble          wetness)
{
	LrgFailureLayer *it;

	g_return_if_fail (self != NULL && layer < self->layers->len);
	it = &g_array_index (self->layers, LrgFailureLayer, layer);
	it->thickness = failure_sane (thickness, 0.0, 1e5);
	it->temperature = temperature > 0.0 && temperature < 1e6 ? temperature : ROOM;
	it->wetness = failure_sane (wetness, 0.0, 100.0);
}

guint
lrg_failure_panel_get_n_layers (const LrgFailurePanel *self)
{
	g_return_val_if_fail (self != NULL, 0);
	return self->layers->len;
}

const LrgFailureLayer *
lrg_failure_panel_get_layer (const LrgFailurePanel *self,
                             guint                  layer)
{
	g_return_val_if_fail (self != NULL, NULL);
	return layer < self->layers->len ? &g_array_index (self->layers, LrgFailureLayer, layer) : NULL;
}

static GPrivate given;       /* const LrgFailureMark *: of whoever strikes on this thread */

void
_lrg_failure_give (const LrgFailureMark *mark)
{
	g_private_set (&given, (gpointer) mark);
}

GArray *
lrg_failure_panel_strike (const LrgFailurePanel *self,
                          const LrgLoad         *load)
{
	GArray              *marks = g_array_new (FALSE, TRUE, sizeof (LrgFailureMark));
	g_autoptr(GPtrArray) list = NULL;
	LrgLoad              now;
	gdouble              much;
	gdouble              wide;
	guint                i;

	g_return_val_if_fail (self != NULL && load != NULL, marks);
	list = ref_ways ();
	clean_load (load, &now);
	much = turn_load (&now);
	wide = much > 1.0 ? now.diameter : load->diameter;
	for (i = 0; i < self->layers->len; i++)
	{
		const LrgFailureLayer *layer = &g_array_index (self->layers, LrgFailureLayer, i);
		const gboolean         last = i + 1u == self->layers->len;
		LrgFailureCase         about;
		LrgFailureMark         mark;

		about.layer = layer;
		about.load = now;
		about.width = self->width;
		about.height = self->height;
		about.held = self->held;
		about.backed = last ? self->backed : layer->gap <= 0.0;
		about.path = layer->thickness / cos (now.angle);
		about.index = i;
		about.settings = self->settings;
		if (layer->thickness > 0.0 && g_private_get (&given) != NULL)
		{
			/* it is known what happened to the first one */
			mark = *(const LrgFailureMark *) g_private_get (&given);
			g_private_set (&given, NULL);
			settle (&about, &mark);
		}
		else if (layer->thickness > 0.0)
			strike_with_parts (list, &about, &mark);
		else
		{
			/* rusted away */
			begin_mark (&about, &mark);
			mark.through = TRUE;
			settle (&about, &mark);
		}
		g_array_append_val (marks, mark);
		if (much > 1.0)
		{
			/* across it and along it, not as the layer saw it */
			LrgFailureMark *told = &g_array_index (marks, LrgFailureMark, i);

			told->diameter_out /= sqrt (much);
			told->length_out *= much;
		}
		if (!mark.through)
			break;
		if (now.kind == LRG_LOAD_PROJECTILE || now.kind == LRG_LOAD_BLOW)
		{
			if (!(mark.mass_out > 0.0) || !(mark.speed_out > 0.0) || mark.turn > 0.5 * G_PI)
				break;
			lrg_load_follow (&now, &mark);
			/* what is a flat disc now has a flat front */
			if (mark.diameter_out > 1.3 * wide)
				now.nose = LRG_LOAD_NOSE_FLAT;
		}
	}
	return marks;
}

/* ==========================================================================
 * Pieces
 * ========================================================================== */

/* The pieces of one side.  Sizes follow N (> m) ~ m^-0.6, as shot and crushed
 * stone does; the biggest is @size across. */
static void
make_side (GArray                *pieces,
           const LrgFailureMark  *mark,
           const LrgFailureLayer *layer,
           gdouble                density,
           gboolean               back,
           guint                  most,
           guint64               *luck)
{
	const gdouble mass = back ? mark->back_mass : mark->front_mass;
	const gdouble speed = back ? mark->back_speed : mark->front_speed;
	const gdouble round = back ? MAX (mark->scab_radius, mark->exit_radius) : MAX (mark->crater_radius, mark->radius);
	const gdouble deep = back ? MAX (mark->scab_depth, 0.25 * layer->thickness) : MAX (mark->crater_depth, 0.25 * layer->thickness);
	const guint   first = pieces->len;
	gdouble       size = MAX (mark->piece_size, 1e-5);
	gdouble       left = mass;
	gdouble       energy = 0.0;
	guint         i;

	if (!(mass > 0.0))
		return;
	if (mark->way == LRG_FAILURE_WAY_SHATTER)
		size = MAX (mark->fragment_size, size);
	for (i = 0; i < most && left > 1e-9 * mass; i++)
	{
		LrgFailurePiece piece;
		const gdouble   rank = (i + 0.3 + 0.7 * failure_unit (luck));
		const gdouble   share = pow (rank, -1.0 / 1.8);       /* of length: m^-0.6 */
		const gdouble   along = 2.0 * G_PI * failure_unit (luck);
		const gdouble   out = round * sqrt (failure_unit (luck));
		gdouble         flat;
		gdouble         steep;
		gdouble         v;

		memset (&piece, 0, sizeof piece);
		if (back && mark->way == LRG_FAILURE_WAY_HOLE && g_strcmp0 (mark->name, "plug") == 0)
		{
			piece.kind = LRG_FAILURE_PIECE_PLUG;
			piece.size[0] = piece.size[1] = 2.0 * mark->radius;
			piece.size[2] = layer->thickness;
			piece.mass = left;
		}
		else if (mark->way == LRG_FAILURE_WAY_SPLINTER)
		{
			piece.kind = LRG_FAILURE_PIECE_SPLINTER;
			piece.size[0] = MAX (mark->split_length, size) * share * (0.5 + 0.5 * failure_unit (luck));
			piece.size[1] = size * share * (0.4 + 0.6 * failure_unit (luck));
			piece.size[2] = piece.size[1] * (0.3 + 0.5 * failure_unit (luck));
		}
		else if (mark->way == LRG_FAILURE_WAY_SHATTER || mark->way == LRG_FAILURE_WAY_CRACK)
		{
			piece.kind = LRG_FAILURE_PIECE_SHARD;
			piece.size[0] = size * share;
			piece.size[1] = piece.size[0] * (0.35 + 0.5 * failure_unit (luck));
			piece.size[2] = MIN (layer->thickness, piece.size[1]);
		}
		else
		{
			piece.kind = LRG_FAILURE_PIECE_CHIP;
			piece.size[0] = size * share;
			piece.size[1] = piece.size[0] * (0.6 + 0.3 * failure_unit (luck));
			piece.size[2] = piece.size[0] * (0.3 + 0.3 * failure_unit (luck));
		}
		if (piece.kind != LRG_FAILURE_PIECE_PLUG)
			/* half of its box: they are wedges and flakes */
			piece.mass = MIN (0.5 * density * piece.size[0] * piece.size[1] * piece.size[2], left);
		if (!(piece.mass > 0.0))
			break;
		left -= piece.mass;
		if (piece.kind == LRG_FAILURE_PIECE_PLUG)
			flat = 0.0, steep = 1.0;
		else
		{
			/* what breaks out in front flies back in a wide cone, what is
			 * driven out behind in a narrow one; what sat further out flies
			 * flatter */
			const gdouble wide = (back ? 0.6 : 1.1) * MIN (0.35 + 0.65 * out / MAX (round, 1e-9), 1.0);

			flat = sin (wide);
			steep = cos (wide);
			piece.position[0] = out * cos (along);
			piece.position[1] = out * sin (along);
		}
		piece.position[2] = back ? layer->thickness - 0.5 * MIN (deep, layer->thickness) * failure_unit (luck)
		                         : 0.5 * MIN (deep, layer->thickness) * failure_unit (luck);
		/* small ones are faster */
		v = piece.kind == LRG_FAILURE_PIECE_PLUG ? 1.0 : (0.5 + failure_unit (luck)) * pow (rank, 0.2);
		piece.velocity[0] = v * flat * cos (along);
		piece.velocity[1] = v * flat * sin (along);
		piece.velocity[2] = back ? v * steep : -v * steep;
		energy += 0.5 * piece.mass * v * v;
		g_array_append_val (pieces, piece);
	}
	if (left > 1e-9 * mass)
	{
		LrgFailurePiece dust;

		memset (&dust, 0, sizeof dust);
		dust.kind = LRG_FAILURE_PIECE_DUST;
		dust.mass = left;
		dust.size[0] = dust.size[1] = dust.size[2] = MIN (1e-4, size);
		dust.position[2] = back ? layer->thickness : 0.0;
		dust.velocity[2] = back ? 1.0 : -1.0;
		energy += 0.5 * left;
		g_array_append_val (pieces, dust);
	}
	else if (pieces->len > first)
		g_array_index (pieces, LrgFailurePiece, pieces->len - 1u).mass += left;
	/* together they have what the mark says */
	{
		const gdouble want = 0.5 * mass * speed * speed;
		const gdouble scale = energy > 0.0 ? sqrt (want / energy) : 0.0;

		for (i = first; i < pieces->len; i++)
		{
			LrgFailurePiece *piece = &g_array_index (pieces, LrgFailurePiece, i);

			piece->velocity[0] *= scale;
			piece->velocity[1] *= scale;
			piece->velocity[2] *= scale;
		}
	}
}

GArray *
lrg_failure_mark_make_pieces (const LrgFailureMark  *self,
                              const LrgFailureLayer *layer,
                              guint64                seed,
                              guint                  most)
{
	GArray         *pieces = g_array_new (FALSE, TRUE, sizeof (LrgFailurePiece));
	LrgFailureCase  about;
	gdouble         density;
	gdouble         all;
	guint           front;

	g_return_val_if_fail (self != NULL && layer != NULL, pieces);
	memset (&about, 0, sizeof about);
	about.layer = layer;
	density = failure_sane (lrg_failure_case_ask (&about, "density", 0.0, 1000.0), 1e-3, 1e6);
	all = self->front_mass + self->back_mass;
	if (!(all > 0.0))
		return pieces;
	most = MIN (most, 100000u);
	front = self->front_mass > 0.0 ? (guint) CLAMP (most * self->front_mass / all, MIN (4.0, (gdouble) most / 2.0), most) : 0u;
	make_side (pieces, self, layer, density, FALSE, front, &seed);
	make_side (pieces, self, layer, density, TRUE, most - front, &seed);
	return pieces;
}
