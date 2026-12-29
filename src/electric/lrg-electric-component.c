/* lrg-electric-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The wiring of a level.  Its parts are taken up in the order of the level, so they
 * have the same names and numbers wherever it is loaded.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-component.h"
#include "../air/lrg-air-flow-component.h"
#include "../air/lrg-air-gas.h"
#include "../air/lrg-air-layers.h"
#include "../destruction/lrg-destruction-world.h"
#include "../destruction/lrg-fire-component.h"
#include "../lrg-log.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-wiring-private.h"
#include "../world3d/lrg-world3d-revision-private.h"
#include "lrg-electric-leaks-private.h"
#include "lrg-electric-part-private.h"
#include "lrg-shock-component-private.h"
#include "lrg-control-component-private.h"

#define LEAST_SPARK 3e-4        /* J that light gas: 0.28 mJ for methane, 0.25 for propane */

/* All that says which parts the level has, and what they are plugged into */
typedef struct
{
	guint64 tree;
	guint64 switches;
	guint64 parts;
	guint64 joins;
	guint64 logic;
} Basis;

struct _LrgElectricComponent
{
	LrgComponent parent_instance;

	LrgWiring   *wiring;
	LrgWorld3D  *home;            /* weak: whose parts it has */
	LrgDestructionWorld *destruction;   /* weak: whom it listens to */
	gboolean     shaken;          /* something broke or was hit since the last step */
	guint        things;          /* how many can break: nobody tells when one is taken away */
	gboolean     stepping;
	GPtrArray   *parts;           /* nullable: what list_parts() found in this step */
	Basis        gathered;        /* gather() has done with this; as long as it is so, */
	GPtrArray   *wires;           /* these are its cables, and these its parts that want */
	GPtrArray   *steppers;        /* to hear of each step.  Not held: see is_gathered() */
	gfloat       ambient;
	gfloat       soil;
	LrgElectricLeaks *leaks;      /* where it is wet */
	gboolean     deterministic;
	gchar       *save_id;
	gchar       *saved;           /* waits for the parts to be there */
	gchar       *saved_controls;
};

static void lrg_electric_component_saveable_init (LrgSaveableInterface *iface);
static void lrg_electric_component_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgElectricComponent, lrg_electric_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_electric_component_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_electric_component_stateful_init))

enum
{
	PROP_0,
	PROP_AMBIENT,
	PROP_SOIL,
	PROP_DETERMINISTIC,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

static gboolean
is_on (LrgComponent *c)
{
	LrgEntity3D *entity = lrg_component_get_entity (c);

	return lrg_component_get_enabled (c) && entity != NULL && lrg_entity3d_is_active_in_hierarchy (entity);
}

LrgElectricComponent *
lrg_electric_component_find (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);

	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_ELECTRIC_COMPONENT);
	for (i = 0; i < all->len; i++)
		if (is_on (g_ptr_array_index (all, i)))
			return g_ptr_array_index (all, i);
	return NULL;
}

LrgWiring *
lrg_electric_component_get_wiring (LrgElectricComponent *self)
{
	g_return_val_if_fail (LRG_IS_ELECTRIC_COMPONENT (self), NULL);
	return self->wiring;
}

/* ==========================================================================
 * Its parts
 * ========================================================================== */

/* What a part is called: as its entity, and from the second of that name on with a
 * number.  One that comes back has the name it had. */
static gchar *
name_part (LrgElectricComponent     *self,
           LrgElectricPartComponent *part)
{
	const gchar *entity = lrg_entity3d_get_name (lrg_component_get_entity (LRG_COMPONENT (part)));
	const gchar *want = entity != NULL && *entity != '\0' ? entity : "part";
	const gchar *had = _lrg_electric_part_get_name (part);
	const gsize  size = strlen (want);
	gchar       *name;
	guint        i;

	if (had != NULL && strncmp (had, want, size) == 0 && (had[size] == '\0' || had[size] == '#') && lrg_wiring_find (self->wiring, had) == 0)
		return g_strdup (had);
	name = g_strdup (want);
	for (i = 2; lrg_wiring_find (self->wiring, name) != 0; i++)
	{
		g_free (name);
		name = g_strdup_printf ("%s#%u", want, i);
	}
	return name;
}

/* What the wiring calls the thing that @text names by a path or GUID, or NULL. */
static gchar *
find_name (LrgElectricComponent *self,
           LrgWorld3D           *world,
           const gchar          *text)
{
	g_autofree gchar *base = g_strdup (text);
	g_autofree gchar *rest = NULL;
	LrgEntity3D      *entity;
	gchar            *dot;
	guint             round;

	if (text == NULL || *text == '\0' || lrg_wiring_find (self->wiring, text) != 0)
		return NULL;
	dot = strrchr (base, '.');
	if (dot != NULL && (strcmp (dot, ".in") == 0 || strcmp (dot, ".out") == 0))
	{
		rest = g_strdup (dot);
		*dot = '\0';
	}
	if (lrg_wiring_find (self->wiring, base) != 0)
		return NULL;
	/* the path of an entity, or that of a circuit3d and a part of its file */
	for (round = 0; round < 2; round++)
	{
		entity = lrg_world3d_find_by_path (world, base);
		if (entity == NULL)
			entity = lrg_world3d_find_by_guid (world, base);
		if (entity != NULL)
		{
			LrgComponent *part = lrg_entity3d_get_component (entity, LRG_TYPE_ELECTRIC_PART_COMPONENT);
			const gchar  *name = part != NULL ? _lrg_electric_part_get_name (LRG_ELECTRIC_PART_COMPONENT (part)) : NULL;

			return name != NULL ? g_strconcat (name, rest != NULL ? rest : "", NULL) : NULL;
		}
		dot = strrchr (base, '/');
		if (dot == NULL)
			return NULL;
		{
			gchar *more = g_strconcat (dot, rest != NULL ? rest : "", NULL);

			g_free (rest);
			rest = more;
			*dot = '\0';
		}
	}
	return NULL;
}

/* What the net calls what @entity and @rest of a name mean, or NULL. */
static gchar *
name_signal (LrgEntity3D *entity,
             const gchar *rest)
{
	LrgComponent *control = lrg_entity3d_get_component (entity, LRG_TYPE_CONTROL_PART_COMPONENT);
	LrgComponent *part = lrg_entity3d_get_component (entity, LRG_TYPE_ELECTRIC_PART_COMPONENT);
	const gchar  *name = NULL;

	if (control != NULL && (*rest == '\0' || strcmp (rest, ".raw") == 0))
		name = _lrg_control_part_get_name (LRG_CONTROL_PART_COMPONENT (control));
	else if (part != NULL && *rest != '\0')
		name = _lrg_electric_part_get_name (LRG_ELECTRIC_PART_COMPONENT (part));
	return name != NULL ? g_strconcat (name, rest, NULL) : NULL;
}

/* One name of control logic, where the net does not know it: a path or a GUID, with a
 * meter behind it, or with a part of the file of a circuit3d. */
static gchar *
find_signal (LrgElectricComponent *self,
             LrgWorld3D           *world,
             const gchar          *text)
{
	LrgControlNet *net = lrg_wiring_get_controls (self->wiring);
	gchar         *cut;
	gchar         *base;
	gchar         *out = NULL;
	guint          round;

	if (*text == '\0' || lrg_control_net_get (net, text, NULL))
		return NULL;
	base = g_strdup (text);
	/* as it is, without a meter, without the part of a file */
	for (round = 0; out == NULL && round < 3; round++)
	{
		LrgEntity3D *entity;

		if (round > 0)
		{
			cut = strrchr (base, round == 1 ? '.' : '/');
			if (cut == NULL)
				continue;
			*cut = '\0';
		}
		entity = lrg_world3d_find_by_path (world, base);
		if (entity == NULL)
			entity = lrg_world3d_find_by_guid (world, base);
		if (entity != NULL)
			out = name_signal (entity, text + strlen (base));
	}
	g_free (base);
	return out;
}

/* The same for names with commas between; NULL when they are right as they are. */
static gchar *
find_signals (LrgElectricComponent *self,
              LrgWorld3D           *world,
              const gchar          *text)
{
	g_auto(GStrv) names = text != NULL ? g_strsplit (text, ",", -1) : NULL;
	GString      *out;
	gboolean      changed = FALSE;
	guint         i;

	if (names == NULL)
		return NULL;
	out = g_string_new (NULL);
	for (i = 0; names[i] != NULL; i++)
	{
		const gchar      *name = g_strstrip (names[i]);
		g_autofree gchar *found = NULL;

		if (i > 0)
			g_string_append (out, ", ");
		if (*name == '!')
		{
			g_string_append_c (out, '!');
			for (name++; g_ascii_isspace (*name); name++)
				;
		}
		found = find_signal (self, world, name);
		changed = changed || found != NULL;
		g_string_append (out, found != NULL ? found : name);
	}
	return g_string_free (out, !changed);
}

/* A name for a block that is not taken, as name_part() does it. */
static gchar *
name_control (LrgControlNet           *net,
              LrgControlPartComponent *part)
{
	const gchar   *entity = lrg_entity3d_get_name (lrg_component_get_entity (LRG_COMPONENT (part)));
	const gchar   *want = entity != NULL && *entity != '\0' ? entity : "control";
	const gchar   *had = _lrg_control_part_get_name (part);
	const gsize    size = strlen (want);
	LrgControlPart there;
	gchar         *name;
	guint          i;

	if (had != NULL && strncmp (had, want, size) == 0 && (had[size] == '\0' || had[size] == '#') && !lrg_control_net_get_part (net, had, &there))
		return g_strdup (had);
	name = g_strdup (want);
	for (i = 2; lrg_control_net_get_part (net, name, &there); i++)
	{
		g_free (name);
		name = g_strdup_printf ("%s#%u", want, i);
	}
	return name;
}

/* Takes up control logic, and what names of it mean when anything is new. */
static void
gather_controls (LrgElectricComponent *self,
                 LrgWorld3D           *world,
                 GPtrArray            *parts,
                 gboolean              changed)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_CONTROL_PART_COMPONENT);
	LrgControlNet       *net = lrg_wiring_get_controls (self->wiring);
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		LrgControlPartComponent *part = g_ptr_array_index (all, i);

		if (!is_on (LRG_COMPONENT (part)))
			_lrg_control_part_leave (part);
		else if (!_lrg_control_part_is_in (part, net))
		{
			g_autofree gchar *name = NULL;

			_lrg_control_part_leave (part);
			name = name_control (net, part);
			_lrg_control_part_join (part, net, name);
			changed = TRUE;
		}
		else if (_lrg_control_part_take_changed (part))
			changed = TRUE;
	}
	if (!changed)
		return;
	for (i = 0; i < all->len; i++)
	{
		const gchar      *name = _lrg_control_part_get_name (g_ptr_array_index (all, i));
		g_autofree gchar *inputs = NULL;
		g_autofree gchar *needs = NULL;
		LrgControlPart    now;

		if (!is_on (g_ptr_array_index (all, i)) || !lrg_control_net_get_part (net, name, &now))
			continue;
		inputs = find_signals (self, world, now.inputs);
		needs = find_signals (self, world, now.needs);
		if (inputs == NULL && needs == NULL)
			continue;
		if (inputs != NULL)
			now.inputs = inputs;
		if (needs != NULL)
			now.needs = needs;
		(void) lrg_control_net_change (net, name, &now, NULL);
	}
	for (i = 0; i < parts->len; i++)
	{
		const guint       id = lrg_electric_part_component_get_id (g_ptr_array_index (parts, i));
		g_autofree gchar *found = NULL;
		LrgWiringPart     now;

		if (!lrg_wiring_get (self->wiring, id, &now))
			continue;
		found = find_signals (self, world, now.control);
		if (found != NULL)
			(void) lrg_wiring_set_control (self->wiring, id, found);
	}
}

static void
find_basis (LrgElectricComponent *self,
            LrgWorld3D           *world,
            Basis                *out)
{
	out->tree = _lrg_world3d_get_tree_revision (world);
	out->switches = _lrg_component_get_switch_revision ();
	out->parts = _lrg_electric_part_get_changes ();
	out->joins = _lrg_wiring_get_changes (self->wiring);
	out->logic = _lrg_control_net_get_changes (lrg_wiring_get_controls (self->wiring));
}

/* Whether nothing came, went, was switched off or plugged in anew since the last look:
 * then its lists hold, and all that is in them is there. */
static gboolean
is_gathered (LrgElectricComponent *self)
{
	Basis now;

	if (self->home == NULL)
		return FALSE;
	find_basis (self, self->home, &now);
	return now.tree == self->gathered.tree && now.switches == self->gathered.switches && now.parts == self->gathered.parts &&
	       now.joins == self->gathered.joins && now.logic == self->gathered.logic;
}

/* Takes up what is new or has changed, and lets go of what is off. */
static void
gather (LrgElectricComponent *self,
        LrgWorld3D           *world)
{
	g_autoptr(GPtrArray) parts = lrg_world3d_get_components_of_type (world, LRG_TYPE_ELECTRIC_PART_COMPONENT);
	gboolean             changed = FALSE;
	Basis                basis;
	guint                i;

	find_basis (self, world, &basis);
	if (self->home != world)
		g_set_weak_pointer (&self->home, world);
	for (i = 0; i < parts->len; i++)
	{
		LrgElectricPartComponent *part = g_ptr_array_index (parts, i);

		if (!is_on (LRG_COMPONENT (part)))
		{
			_lrg_electric_part_release (part);
		}
		else if (!_lrg_electric_part_is_in (part, self->wiring))
		{
			g_autofree gchar *name = NULL;

			/* first out of where it is, or its name is taken by itself */
			_lrg_electric_part_leave (part);
			name = name_part (self, part);
			_lrg_electric_part_join (part, self->wiring, name);
			changed = TRUE;
			g_clear_pointer (&self->parts, g_ptr_array_unref);
		}
		/* the wiring knows names; what was set may be a path or a GUID */
		if (_lrg_electric_part_take_plugged (part))
		{
			const LrgWireLaid none = { FALSE, 0, 0.0 };

			changed = TRUE;
			if (LRG_IS_WIRE_COMPONENT (part))
				_lrg_wire_set_laid (LRG_WIRE_COMPONENT (part), &none);
		}
	}
	for (i = 0; changed && i < parts->len; i++)
	{
		const guint       id = lrg_electric_part_component_get_id (g_ptr_array_index (parts, i));
		g_autofree gchar *from = NULL;
		g_autofree gchar *to = NULL;
		LrgWiringPart     now;

		if (!lrg_wiring_get (self->wiring, id, &now))
			continue;
		from = find_name (self, world, now.from);
		to = find_name (self, world, now.to);
		if (from != NULL || to != NULL)
			(void) _lrg_wiring_join (self->wiring, id, from != NULL ? from : now.from, to != NULL ? to : now.to);
	}
	gather_controls (self, world, parts, changed);
	/* what is worth a look in each step.  If this has changed anything itself, the next
	 * step looks again. */
	g_ptr_array_set_size (self->wires, 0);
	g_ptr_array_set_size (self->steppers, 0);
	for (i = 0; i < parts->len; i++)
	{
		LrgElectricPartComponent *part = g_ptr_array_index (parts, i);

		if (!_lrg_electric_part_has_id_in (part, self->wiring))
			continue;
		if (LRG_IS_WIRE_COMPONENT (part))
			g_ptr_array_add (self->wires, part);
		if (LRG_ELECTRIC_PART_COMPONENT_GET_CLASS (part)->stepped != NULL)
			g_ptr_array_add (self->steppers, part);
	}
	self->gathered = basis;
}

/* The air of the level, or NULL. */
static LrgAirFlow *
find_air (LrgElectricComponent *self)
{
	LrgAirComponent     *air = self->home != NULL ? lrg_air_component_find (self->home) : NULL;
	LrgAirFlowComponent *flow = air != NULL ? lrg_air_component_get_flow_component (air) : NULL;

	if (flow == NULL && self->home != NULL)
		flow = lrg_air_flow_component_find (self->home);

	return flow != NULL ? lrg_air_flow_component_get_flow (flow) : NULL;
}

static void forget_struck (LrgElectricComponent *self);

/* Nothing flows any more. */
static void
let_go (LrgElectricComponent *self)
{
	g_autoptr(GPtrArray) parts = NULL;
	guint                i;

	forget_struck (self);
	_lrg_electric_leaks_clear (self->leaks);
	if (self->home == NULL)
		return;
	parts = lrg_world3d_get_components_of_type (self->home, LRG_TYPE_SHOCK_COMPONENT);
	for (i = 0; i < parts->len; i++)
		_lrg_shock_component_release (g_ptr_array_index (parts, i), self->wiring);
	g_clear_pointer (&parts, g_ptr_array_unref);
	parts = lrg_world3d_get_components_of_type (self->home, LRG_TYPE_ELECTRIC_PART_COMPONENT);
	for (i = 0; i < parts->len; i++)
		if (lrg_electric_part_component_get_wiring (g_ptr_array_index (parts, i)) == self->wiring)
			_lrg_electric_part_release (g_ptr_array_index (parts, i));
	g_clear_pointer (&parts, g_ptr_array_unref);
	parts = lrg_world3d_get_components_of_type (self->home, LRG_TYPE_CONTROL_PART_COMPONENT);
	for (i = 0; i < parts->len; i++)
		if (_lrg_control_part_is_in (g_ptr_array_index (parts, i), lrg_wiring_get_controls (self->wiring)))
			_lrg_control_part_leave (g_ptr_array_index (parts, i));
	g_clear_weak_pointer (&self->home);
}

LrgElectricPartComponent *
lrg_electric_component_find_part (LrgElectricComponent *self,
                                  guint                 id)
{
	g_autoptr(GPtrArray) parts = NULL;
	const gchar         *name;
	guint                i;

	g_return_val_if_fail (LRG_IS_ELECTRIC_COMPONENT (self), NULL);

	name = lrg_wiring_get_name (self->wiring, id);
	if (name == NULL || self->home == NULL)
		return NULL;
	parts = lrg_world3d_get_components_of_type (self->home, LRG_TYPE_ELECTRIC_PART_COMPONENT);
	for (i = 0; i < parts->len; i++)
	{
		LrgElectricPartComponent *part = g_ptr_array_index (parts, i);
		const gchar              *own = _lrg_electric_part_get_name (part);

		if (own == NULL || lrg_electric_part_component_get_wiring (part) != self->wiring)
			continue;
		if (strcmp (own, name) == 0 || (LRG_IS_CIRCUIT_COMPONENT (part) && g_str_has_prefix (name, own) && name[strlen (own)] == '/'))
			return part;
	}
	return NULL;
}

gdouble
lrg_electric_component_get_leak (LrgElectricComponent     *self,
                                 LrgElectricPartComponent *part)
{
	const gchar *name;

	g_return_val_if_fail (LRG_IS_ELECTRIC_COMPONENT (self), 0.0);
	g_return_val_if_fail (LRG_IS_ELECTRIC_PART_COMPONENT (part), 0.0);

	name = _lrg_electric_part_get_name (part);
	return name != NULL && lrg_electric_part_component_get_wiring (part) == self->wiring ? _lrg_electric_leaks_get (self->leaks, name) : 0.0;
}

gboolean
lrg_electric_component_get_water_volts (LrgElectricComponent *self,
                                        const gfloat         *at,
                                        gdouble              *volts)
{
	guint pool;

	g_return_val_if_fail (LRG_IS_ELECTRIC_COMPONENT (self), FALSE);
	g_return_val_if_fail (at != NULL && volts != NULL, FALSE);

	*volts = 0.0;
	pool = self->home != NULL ? _lrg_electric_leaks_find (self->leaks, self->home, at) : G_MAXUINT;
	if (pool == G_MAXUINT)
		return FALSE;
	*volts = lrg_circuit_get_volts (lrg_wiring_get_circuit (self->wiring), _lrg_electric_leaks_get_node (self->leaks, pool), LRG_CIRCUIT_EARTH) +
	         _lrg_electric_leaks_get_volts (self->leaks, pool, at);
	return TRUE;
}

/* ==========================================================================
 * Time
 * ========================================================================== */

static void
on_opened (LrgWiring   *wiring,
           guint        id,
           const gchar *name,
           gpointer     data)
{
	LrgElectricPartComponent *part = lrg_electric_component_find_part (data, id);

	(void) wiring;
	if (part == NULL)
		return;
	g_object_ref (part);
	_lrg_electric_part_opened (part, name);
	g_object_unref (part);
}

/* Puts joules into what is at a place: into the fire of the level, for that is where
 * things light, and what this does not take into the air of the room.  Gas needs next to
 * nothing.  What neither takes is gone. */
static void
give_heat (LrgElectricComponent *self,
           const gfloat         *at,
           gdouble               joules,
           gboolean              flame)
{
	const gdouble  there[3] = { at[0], at[1], at[2] };
	LrgFireSystem *fire = self->home != NULL ? lrg_fire_component_find (self->home) : NULL;
	LrgAirFlow    *flow = find_air (self);
	LrgAirSample   sample;
	gdouble        rest = joules;

	if (fire != NULL)
		rest -= lrg_fire_system_add_heat (fire, there, joules);
	if (flow == NULL || !lrg_air_flow_sample (flow, at, &sample) || sample.outside || sample.room == 0)
		return;
	if (rest > 0.0)
		lrg_air_gas_heat (lrg_air_flow_get_gas (flow), sample.room, rest);
	if (!flame || joules < LEAST_SPARK)
		return;
	if (lrg_air_flow_get_layers (flow) != NULL)
		(void) lrg_air_layers_ignite (lrg_air_flow_get_layers (flow), sample.room, there[1]);
	else
		(void) lrg_air_gas_ignite (lrg_air_flow_get_gas (flow), sample.room);
}

static void
on_harmed (LrgWiring    *wiring,
           guint         id,
           const gchar  *name,
           LrgWiringHarm harm,
           gpointer      data)
{
	LrgElectricPartComponent *part = lrg_electric_component_find_part (data, id);

	(void) wiring;
	(void) name;
	if (part == NULL)
		return;
	g_object_ref (part);
	_lrg_electric_part_harmed (part, harm);
	g_object_unref (part);
}

/* A block of the net went on or off: the part of the level it is may tell that. */
static void
on_changed (LrgControlNet *net,
            const gchar   *name,
            gdouble        value,
            gpointer       data)
{
	LrgElectricComponent *self = data;
	g_autoptr(GPtrArray)  all = self->home != NULL ? lrg_world3d_get_components_of_type (self->home, LRG_TYPE_CONTROL_PART_COMPONENT) : NULL;
	guint                 i;

	for (i = 0; all != NULL && i < all->len; i++)
	{
		LrgControlPartComponent *part = g_ptr_array_index (all, i);

		if (g_strcmp0 (_lrg_control_part_get_name (part), name) != 0 || !_lrg_control_part_is_in (part, net))
			continue;
		g_object_ref (part);
		_lrg_control_part_emit (part, value);
		g_object_unref (part);
		return;
	}
}

/* Sensors look at the level as it is now. */
static void
look_around (LrgElectricComponent *self,
             LrgWorld3D           *world)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_SENSOR_COMPONENT);
	LrgAirFlow          *flow = all->len > 0 && !self->deterministic ? find_air (self) : NULL;
	guint                i;

	for (i = 0; i < all->len; i++)
		if (is_on (g_ptr_array_index (all, i)))
			_lrg_sensor_look (g_ptr_array_index (all, i), world, flow, self->deterministic, (gdouble) self->ambient);
}

static void
on_spark (LrgWiring   *wiring,
          guint        id,
          const gchar *name,
          gdouble      where,
          gdouble      joules,
          gpointer     data)
{
	LrgElectricPartComponent *part = lrg_electric_component_find_part (data, id);
	LrgEntity3D              *entity = part != NULL ? lrg_component_get_entity (LRG_COMPONENT (part)) : NULL;
	gfloat                    at[3];

	(void) wiring;
	(void) name;
	if (entity == NULL)
		return;
	if (LRG_IS_WIRE_COMPONENT (part))
		_lrg_wire_get_at (LRG_WIRE_COMPONENT (part), where, at);
	else
		lrg_entity3d_get_world_position (entity, at);
	g_object_ref (part);
	give_heat (data, at, joules, TRUE);
	_lrg_electric_part_spark (part, at, joules);
	g_object_unref (part);
}

static GPtrArray *
hold (GPtrArray *parts)
{
	GPtrArray *out = g_ptr_array_new_full (parts->len, g_object_unref);
	guint      i;

	for (i = 0; i < parts->len; i++)
		g_ptr_array_add (out, g_object_ref (g_ptr_array_index (parts, i)));
	return out;
}

/* The parts of the level that are in the wiring, held on to. */
static GPtrArray *
list_parts (LrgElectricComponent *self)
{
	GPtrArray           *out;
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	/* A step asks several times.  What joins makes gather() forget the list, and one
	 * that left since makes it anew here. */
	if (self->parts != NULL && self->home != NULL)
	{
		for (i = 0; i < self->parts->len; i++)
			if (!_lrg_electric_part_has_id_in (g_ptr_array_index (self->parts, i), self->wiring))
				break;
		if (i == self->parts->len)
			return g_ptr_array_ref (self->parts);
	}
	g_clear_pointer (&self->parts, g_ptr_array_unref);
	out = g_ptr_array_new_with_free_func (g_object_unref);
	all = self->home != NULL ? lrg_world3d_get_components_of_type (self->home, LRG_TYPE_ELECTRIC_PART_COMPONENT) : NULL;
	for (i = 0; all != NULL && i < all->len; i++)
		if (_lrg_electric_part_has_id_in (g_ptr_array_index (all, i), self->wiring))
			g_ptr_array_add (out, g_object_ref (g_ptr_array_index (all, i)));
	if (self->stepping && self->home != NULL)
		self->parts = g_ptr_array_ref (out);
	return out;
}

/* What strikes in the level breaks cables at once: what it was is not kept. */
static void
on_struck (LrgDestructionWorld  *destruction,
           const LrgDamageEvent *event,
           guint                 changed,
           gpointer              data)
{
	LrgElectricComponent *self = data;
	g_autoptr(GPtrArray)  parts = NULL;
	guint                 i;

	(void) destruction;
	(void) changed;
	self->shaken = TRUE;
	/* a handler of what is told may take this away */
	g_object_ref (self);
	parts = list_parts (self);
	for (i = 0; i < parts->len; i++)
		if (LRG_IS_WIRE_COMPONENT (g_ptr_array_index (parts, i)))
		{
			const guint harm = _lrg_wire_strike (g_ptr_array_index (parts, i), event);

			if (harm != 0)
				_lrg_electric_part_harmed (g_ptr_array_index (parts, i), harm);
		}
	g_object_unref (self);
}

static void
on_shaken (LrgElectricComponent *self)
{
	self->shaken = TRUE;
}

static void
forget_struck (LrgElectricComponent *self)
{
	if (self->destruction != NULL)
		(void) g_signal_handlers_disconnect_by_data (self->destruction, self);
	g_clear_weak_pointer (&self->destruction);
}

/* From now on what strikes something in the level is told to the cables. */
static void
hear_blows (LrgElectricComponent *self)
{
	if (self->destruction != NULL || self->home == NULL)
		return;
	g_set_weak_pointer (&self->destruction, lrg_world3d_get_destruction (self->home));
	g_signal_connect (self->destruction, "event-applied", G_CALLBACK (on_struck), self);
	g_signal_connect_swapped (self->destruction, "state-changed", G_CALLBACK (on_shaken), self);
	g_signal_connect_swapped (self->destruction, "debris-spawned", G_CALLBACK (on_shaken), self);
}

/* What the level does to cables before the current is reckoned. */
static void
look_at_wires (LrgElectricComponent *self)
{
	g_autoptr(GPtrArray)     parts = NULL;
	g_autoptr(LrgFireSystem) fire = lrg_fire_component_find (self->home);
	g_autoptr(LrgAirFlow)    air = self->deterministic ? NULL : find_air (self);
	gboolean                 shaken = self->shaken;
	gboolean                 more = FALSE;
	const gboolean           known = is_gathered (self);
	guint                    i;

	/* who hears of a torn cable may take the fire and the air away */
	if (fire != NULL)
		g_object_ref (fire);
	if (air != NULL)
		g_object_ref (air);

	if (self->destruction != NULL && lrg_destruction_world_get_count (self->destruction) != self->things)
	{
		more = lrg_destruction_world_get_count (self->destruction) > self->things;
		self->things = lrg_destruction_world_get_count (self->destruction);
		shaken = TRUE;
	}
	self->shaken = FALSE;
	/* most of the time nothing moves, burns or breaks.  A look tells nobody anything, so
	 * nothing has to be held for it. */
	if (known && !shaken && fire == NULL && air == NULL)
	{
		if (self->wires->len > 0)
			hear_blows (self);
		for (i = 0; i < self->wires->len; i++)
		{
			LrgElectricPartComponent *part = g_ptr_array_index (self->wires, i);

			(void) lrg_wiring_set_ambient (self->wiring, lrg_electric_part_component_get_id (part), (gdouble) self->ambient);
			if (!_lrg_wire_is_calm (LRG_WIRE_COMPONENT (part)))
				break;
		}
		if (i == self->wires->len)
			return;
	}
	parts = known ? hold (self->wires) : list_parts (self);
	for (i = 0; i < parts->len; i++)
	{
		LrgElectricPartComponent *part = g_ptr_array_index (parts, i);
		guint                     harm;

		if (!LRG_IS_WIRE_COMPONENT (part) || lrg_electric_part_component_get_wiring (part) != self->wiring || self->home == NULL)
			continue;
		hear_blows (self);
		(void) lrg_wiring_set_ambient (self->wiring, lrg_electric_part_component_get_id (part),
		                               fire != NULL || air != NULL ? _lrg_wire_get_warmth (LRG_WIRE_COMPONENT (part), fire, air, (gdouble) self->ambient)
		                                                           : (gdouble) self->ambient);
		harm = _lrg_wire_look (LRG_WIRE_COMPONENT (part), shaken, more);
		if (harm != 0)
			_lrg_electric_part_harmed (part, harm);
	}
}

/* Insulation that burns heats what is along it, one place after another: a little at all
 * of them at once would be too little to warm any. */
static void
burn_wires (LrgElectricComponent *self,
            gdouble               seconds)
{
	g_autoptr(GPtrArray) parts = NULL;
	guint                i;

	if (is_gathered (self))
	{
		gdouble fire = 0.0;

		for (i = 0; i < self->wires->len && !(fire > 0.0); i++)
			(void) _lrg_wiring_get_harm (self->wiring, lrg_electric_part_component_get_id (g_ptr_array_index (self->wires, i)), NULL, &fire);
		if (!(fire > 0.0))
			return;
	}
	parts = list_parts (self);

	for (i = 0; i < parts->len; i++)
	{
		LrgElectricPartComponent *part = g_ptr_array_index (parts, i);
		gdouble                   fire = 0.0;
		LrgWiringHeat             heat;
		gfloat                    at[3];

		if (!LRG_IS_WIRE_COMPONENT (part) || lrg_electric_part_component_get_wiring (part) != self->wiring ||
		    !_lrg_wiring_get_harm (self->wiring, lrg_electric_part_component_get_id (part), NULL, &fire) || !(fire > 0.0))
			continue;
		lrg_wiring_get_heat (self->wiring, &heat);
		_lrg_wire_get_at (LRG_WIRE_COMPONENT (part), 0.125 * (0.5 + (gdouble) ((guint) fmod (heat.burnt / (fire * seconds), 8.0))), at);
		give_heat (self, at, fire * seconds, TRUE);
	}
}

/* Lets parts know what the step has brought.  What one does may take others away. */
static void
tell (LrgElectricComponent *self)
{
	g_autoptr(GPtrArray) parts = is_gathered (self) ? hold (self->steppers) : list_parts (self);
	guint                i;

	for (i = 0; i < parts->len; i++)
	{
		LrgElectricPartComponent      *part = g_ptr_array_index (parts, i);
		LrgElectricPartComponentClass *klass = LRG_ELECTRIC_PART_COMPONENT_GET_CLASS (part);

		if (klass->stepped != NULL && lrg_electric_part_component_get_wiring (part) == self->wiring)
			klass->stepped (part, self->wiring);
	}
}

/* The people of the level that are in the wiring, held on to. */
static GPtrArray *
list_people (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_SHOCK_COMPONENT);
	GPtrArray           *out = g_ptr_array_new_with_free_func (g_object_unref);
	guint                i;

	for (i = 0; i < all->len; i++)
		if (is_on (g_ptr_array_index (all, i)))
			g_ptr_array_add (out, g_object_ref (g_ptr_array_index (all, i)));
	return out;
}

/* What is wet, and who touches what, before the current is reckoned. */
static void
wet (LrgElectricComponent *self,
     LrgWorld3D           *world,
     gdouble               step)
{
	g_autoptr(GPtrArray) parts = NULL;
	g_autoptr(GPtrArray) people = NULL;
	guint                i;

	/* a handler of what the look at cables told may have taken this away */
	if (self->home != world)
		return;
	parts = _lrg_electric_leaks_is_due (self->leaks, step) ? list_parts (self) : NULL;
	people = list_people (world);
	{
		/* who is off lets go */
		g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_SHOCK_COMPONENT);

		for (i = 0; i < all->len; i++)
			if (!is_on (g_ptr_array_index (all, i)))
				_lrg_shock_component_release (g_ptr_array_index (all, i), self->wiring);
	}
	if (_lrg_electric_leaks_step (self->leaks, world, parts, (gdouble) self->soil, step))
		for (i = 0; i < people->len; i++)
			_lrg_shock_component_look (g_ptr_array_index (people, i), self->wiring, self->leaks, world, parts, (gdouble) self->soil);
	for (i = 0; i < people->len; i++)
		_lrg_shock_component_prepare (g_ptr_array_index (people, i), self->wiring, self->leaks);
}

/* What went through people. */
static void
shock (LrgElectricComponent *self,
       LrgWorld3D           *world,
       gdouble               step)
{
	g_autoptr(GPtrArray) people = list_people (world);
	guint                i;

	for (i = 0; i < people->len && self->home == world; i++)
		_lrg_shock_component_finish (g_ptr_array_index (people, i), self->wiring, self->leaks, step);
}

static void
lrg_electric_component_fixed_update (LrgComponent *component,
                                     gfloat        step)
{
	LrgElectricComponent *self = LRG_ELECTRIC_COMPONENT (component);
	LrgWorld3D           *world = lrg_component_get_world3d (component);

	if (world == NULL || !(step > 0.0f) || !isfinite (step))
		return;
	if (!is_on (component) || lrg_electric_component_find (world) != self)
	{
		let_go (self);
		return;
	}
	if (self->home != world || !is_gathered (self))
		gather (self, world);
	if (self->saved != NULL)
	{
		g_autoptr(GError) error = NULL;
		g_auto(GStrv)     unfit = NULL;

		if (!lrg_wiring_load (self->wiring, self->saved, &unfit, &error))
			g_warning ("LrgElectricComponent: %s; it stays as it is", error->message);
		if (unfit != NULL)
		{
			g_autofree gchar *list = g_strjoinv (", ", unfit);

			g_warning ("LrgElectricComponent: not in both the saved game and this level, and left as it was: %s", list);
		}
		g_clear_pointer (&self->saved, g_free);
	}
	if (self->saved_controls != NULL)
	{
		g_autoptr(GError) error = NULL;

		if (!lrg_control_net_load (lrg_wiring_get_controls (self->wiring), self->saved_controls, &error))
			g_warning ("LrgElectricComponent: %s; it stays as it is", error->message);
		g_clear_pointer (&self->saved_controls, g_free);
	}
	/* a handler of what opens may take this away, and the wiring with it */
	g_object_ref (self);
	self->stepping = TRUE;
	look_at_wires (self);
	wet (self, world, (gdouble) step);
	if (self->home == world)
		look_around (self, world);
	lrg_wiring_step (self->wiring, (gdouble) step);
	if (self->home != NULL)
		shock (self, world, (gdouble) step);
	if (self->home != NULL)
	{
		burn_wires (self, (gdouble) step);
		tell (self);
	}
	self->stepping = FALSE;
	g_clear_pointer (&self->parts, g_ptr_array_unref);
	g_object_unref (self);
}

static void
on_enabled (LrgElectricComponent *self)
{
	/* a disabled one has no steps in which it could let go */
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		let_go (self);
}

static void
lrg_electric_component_world_exited (LrgComponent *component,
                                     LrgWorld3D   *world)
{
	(void) world;
	let_go (LRG_ELECTRIC_COMPONENT (component));
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

static const gchar *
lrg_electric_component_get_save_id (LrgSaveable *saveable)
{
	LrgElectricComponent *self = LRG_ELECTRIC_COMPONENT (saveable);
	LrgEntity3D          *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "electric";
	g_free (self->save_id);
	self->save_id = g_strconcat ("electric-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_electric_component_save (LrgSaveable     *saveable,
                             LrgSaveContext  *context,
                             GError         **error)
{
	LrgElectricComponent *self = LRG_ELECTRIC_COMPONENT (saveable);
	LrgWorld3D           *world = lrg_component_get_world3d (LRG_COMPONENT (saveable));
	g_autofree gchar     *text = NULL;

	(void) error;
	if (self->saved != NULL)
		text = g_strdup (self->saved);
	else
	{
		if (world != NULL && lrg_electric_component_find (world) == self)
			gather (self, world);
		text = lrg_wiring_save (self->wiring);
	}
	lrg_save_context_write_string (context, "wiring", text);
	g_free (text);
	text = self->saved_controls != NULL ? g_strdup (self->saved_controls) : lrg_control_net_save (lrg_wiring_get_controls (self->wiring));
	lrg_save_context_write_string (context, "controls", text);
	return TRUE;
}

static gboolean
lrg_electric_component_load (LrgSaveable     *saveable,
                             LrgSaveContext  *context,
                             GError         **error)
{
	const gchar *text = lrg_save_context_read_string (context, "wiring", NULL);

	(void) error;
	if (text != NULL)
		(void) g_set_str (&LRG_ELECTRIC_COMPONENT (saveable)->saved, text);
	/* one from before there was control logic has none */
	text = lrg_save_context_read_string (context, "controls", NULL);
	if (text != NULL)
		(void) g_set_str (&LRG_ELECTRIC_COMPONENT (saveable)->saved_controls, text);
	return TRUE;
}

static void
lrg_electric_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_electric_component_get_save_id;
	iface->save = lrg_electric_component_save;
	iface->load = lrg_electric_component_load;
}

static const gchar *
lrg_electric_component_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "electric";
}

static void
lrg_electric_component_save_state (LrgSimStateful *stateful,
                                   LrgStateBuffer *buffer)
{
	LrgElectricComponent *self = LRG_ELECTRIC_COMPONENT (stateful);
	LrgWorld3D           *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	g_autoptr(GPtrArray)  parts = NULL;
	LrgPower              power;
	guint32               n = 0;
	guint                 i;

	if (world != NULL && lrg_electric_component_find (world) == self)
		gather (self, world);
	/* what appliances have given to their things: these work with that until the next
	 * step, whatever is switched before it */
	parts = list_parts (self);
	for (i = 0; i < parts->len; i++)
		if (LRG_IS_APPLIANCE_COMPONENT (g_ptr_array_index (parts, i)) &&
		    lrg_appliance_component_get_power (g_ptr_array_index (parts, i), &power))
			n++;
	lrg_state_buffer_write_uint32 (buffer, n);
	for (i = 0; i < parts->len; i++)
		if (LRG_IS_APPLIANCE_COMPONENT (g_ptr_array_index (parts, i)) &&
		    lrg_appliance_component_get_power (g_ptr_array_index (parts, i), &power))
		{
			lrg_state_buffer_write_string (buffer, _lrg_electric_part_get_name (g_ptr_array_index (parts, i)));
			lrg_state_buffer_write_double (buffer, power.volts);
			lrg_state_buffer_write_double (buffer, power.share);
			lrg_state_buffer_write_double (buffer, power.watts);
			lrg_state_buffer_write_double (buffer, power.speed);
			lrg_state_buffer_write_double (buffer, power.light);
			lrg_state_buffer_write_double (buffer, power.kelvin);
		}
	/* and how cables were laid */
	lrg_state_buffer_write_boolean (buffer, self->shaken);
	lrg_state_buffer_write_uint32 (buffer, self->things);
	n = 0;
	for (i = 0; i < parts->len; i++)
		if (LRG_IS_WIRE_COMPONENT (g_ptr_array_index (parts, i)) && _lrg_wire_get_laid (g_ptr_array_index (parts, i))->known)
			n++;
	lrg_state_buffer_write_uint32 (buffer, n);
	for (i = 0; i < parts->len; i++)
		if (LRG_IS_WIRE_COMPONENT (g_ptr_array_index (parts, i)) && _lrg_wire_get_laid (g_ptr_array_index (parts, i))->known)
		{
			const LrgWireLaid *laid = _lrg_wire_get_laid (g_ptr_array_index (parts, i));

			lrg_state_buffer_write_string (buffer, _lrg_electric_part_get_name (g_ptr_array_index (parts, i)));
			lrg_state_buffer_write_uint32 (buffer, laid->held);
			lrg_state_buffer_write_double (buffer, laid->laid);
		}
	/* what is wet, and who touches it */
	_lrg_electric_leaks_save (self->leaks, buffer);
	{
		g_autoptr(GPtrArray) people = world != NULL ? list_people (world) : g_ptr_array_new ();

		lrg_state_buffer_write_uint32 (buffer, people->len);
		for (i = 0; i < people->len; i++)
			_lrg_shock_component_save (g_ptr_array_index (people, i), buffer);
	}
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->wiring), buffer);
}

static gboolean
is_power (const LrgPower *power)
{
	const gdouble numbers[] = { power->volts, power->share, power->watts, power->speed, power->light, power->kelvin };
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
		if (!isfinite (numbers[i]) || numbers[i] < 0.0)
			return FALSE;
	return TRUE;
}

static gboolean
lrg_electric_component_load_state (LrgSimStateful  *stateful,
                                   LrgStateBuffer  *buffer,
                                   GError         **error)
{
	LrgElectricComponent *self = LRG_ELECTRIC_COMPONENT (stateful);
	LrgWorld3D           *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	g_autoptr(GPtrArray)  parts = NULL;
	g_autoptr(GPtrArray)  names = NULL;
	g_autoptr(GArray)     powers = NULL;
	g_autoptr(GHashTable) wires = NULL;
	g_autoptr(GPtrArray)  people = NULL;
	LrgElectricLeaks     *leaks;
	gboolean              shaken;
	guint                 things;
	guint32               n;
	guint                 k;
	guint                 i;

	/* each part has to know its name, to find its number in what comes */
	if (world != NULL && lrg_electric_component_find (world) == self)
		gather (self, world);
	names = g_ptr_array_new_with_free_func (g_free);
	powers = g_array_new (FALSE, FALSE, sizeof (LrgPower));
	n = lrg_state_buffer_read_uint32 (buffer);
	for (i = 0; i < n && lrg_state_buffer_check (buffer, NULL); i++)
	{
		LrgPower power;

		g_ptr_array_add (names, lrg_state_buffer_read_string (buffer));
		power.volts = lrg_state_buffer_read_double (buffer);
		power.share = lrg_state_buffer_read_double (buffer);
		power.watts = lrg_state_buffer_read_double (buffer);
		power.speed = lrg_state_buffer_read_double (buffer);
		power.light = lrg_state_buffer_read_double (buffer);
		power.kelvin = lrg_state_buffer_read_double (buffer);
		if (!is_power (&power))
		{
			g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_STATE, "The state of an appliance is damaged");
			return FALSE;
		}
		g_array_append_val (powers, power);
	}
	shaken = lrg_state_buffer_read_boolean (buffer);
	things = lrg_state_buffer_read_uint32 (buffer);
	wires = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	n = lrg_state_buffer_read_uint32 (buffer);
	for (i = 0; i < n && lrg_state_buffer_check (buffer, NULL); i++)
	{
		gchar       *name = lrg_state_buffer_read_string (buffer);
		LrgWireLaid *laid = g_new0 (LrgWireLaid, 1);

		laid->known = TRUE;
		laid->held = lrg_state_buffer_read_uint32 (buffer);
		laid->laid = lrg_state_buffer_read_double (buffer);
		if (name == NULL || !isfinite (laid->laid) || laid->laid < 0.0)
		{
			g_free (name);
			g_free (laid);
			g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_STATE, "The state of a cable is damaged");
			return FALSE;
		}
		g_hash_table_insert (wires, name, laid);
	}
	leaks = _lrg_electric_leaks_load (self->wiring, buffer);
	people = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_shock_state_free);
	n = leaks != NULL ? lrg_state_buffer_read_uint32 (buffer) : 0;
	for (i = 0; leaks != NULL && i < n; i++)
	{
		LrgShockState *state = _lrg_shock_state_load (buffer);

		if (state == NULL)
			g_clear_pointer (&leaks, _lrg_electric_leaks_free);
		else
			g_ptr_array_add (people, state);
	}
	if (leaks == NULL)
	{
		g_set_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_STATE, "The state of what is wet is damaged");
		return FALSE;
	}
	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->wiring), buffer, error))
	{
		_lrg_electric_leaks_free (leaks);
		return FALSE;
	}
	_lrg_electric_leaks_free (self->leaks);
	self->leaks = leaks;
	if (world != NULL)
	{
		g_autoptr(GPtrArray) there = list_people (world);

		for (i = 0; i < there->len; i++)
			_lrg_shock_component_take (g_ptr_array_index (there, i), i < people->len ? g_ptr_array_index (people, i) : NULL, self->wiring);
	}
	self->shaken = shaken;
	self->things = things;
	parts = world != NULL ? lrg_world3d_get_components_of_type (world, LRG_TYPE_ELECTRIC_PART_COMPONENT) : NULL;
	for (i = 0; parts != NULL && i < parts->len; i++)
		if (lrg_electric_part_component_get_wiring (g_ptr_array_index (parts, i)) == self->wiring)
		{
			LrgElectricPartComponent *part = g_ptr_array_index (parts, i);
			const gchar              *name = _lrg_electric_part_get_name (part);
			const LrgWireLaid         none = { FALSE, 0, 0.0 };
			const LrgWireLaid        *laid = name != NULL ? g_hash_table_lookup (wires, name) : NULL;

			_lrg_electric_part_refind (part);
			if (LRG_IS_WIRE_COMPONENT (part))
			{
				_lrg_wire_set_laid (LRG_WIRE_COMPONENT (part), laid != NULL ? laid : &none);
				/* what strikes them before the next step counts, too */
				hear_blows (self);
			}
		}
	{
		g_autoptr(GPtrArray) controls = world != NULL ? lrg_world3d_get_components_of_type (world, LRG_TYPE_CONTROL_PART_COMPONENT) : g_ptr_array_new ();

		for (i = 0; i < controls->len; i++)
			_lrg_control_part_forget_changed (g_ptr_array_index (controls, i));
	}
	/* an appliance that is not in the state had no power yet */
	for (i = 0; parts != NULL && i < parts->len; i++)
		if (LRG_IS_APPLIANCE_COMPONENT (g_ptr_array_index (parts, i)) &&
		    lrg_electric_part_component_get_wiring (g_ptr_array_index (parts, i)) == self->wiring)
		{
			for (k = 0; k < powers->len && g_strcmp0 (_lrg_electric_part_get_name (g_ptr_array_index (parts, i)), g_ptr_array_index (names, k)) != 0; k++)
				;
			_lrg_appliance_put_power (g_ptr_array_index (parts, i), k < powers->len ? &g_array_index (powers, LrgPower, k) : NULL);
		}
	return TRUE;
}

static void
lrg_electric_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_electric_component_get_state_id;
	iface->save_state = lrg_electric_component_save_state;
	iface->load_state = lrg_electric_component_load_state;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_electric_component_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	if (prop_id == PROP_AMBIENT)
		g_value_set_float (value, LRG_ELECTRIC_COMPONENT (object)->ambient);
	else if (prop_id == PROP_SOIL)
		g_value_set_float (value, LRG_ELECTRIC_COMPONENT (object)->soil);
	else if (prop_id == PROP_DETERMINISTIC)
		g_value_set_boolean (value, LRG_ELECTRIC_COMPONENT (object)->deterministic);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_electric_component_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgElectricComponent *self = LRG_ELECTRIC_COMPONENT (object);

	if (prop_id == PROP_DETERMINISTIC)
		self->deterministic = g_value_get_boolean (value);
	else if (prop_id == PROP_SOIL)
		self->soil = g_value_get_float (value);
	else if (prop_id != PROP_AMBIENT)
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	else if (lrg_wiring_set_ambient (self->wiring, 0, (gdouble) g_value_get_float (value)))
		self->ambient = g_value_get_float (value);
}

static void
lrg_electric_component_finalize (GObject *object)
{
	LrgElectricComponent *self = LRG_ELECTRIC_COMPONENT (object);

	g_clear_weak_pointer (&self->home);
	g_clear_pointer (&self->parts, g_ptr_array_unref);
	forget_struck (self);
	(void) g_signal_handlers_disconnect_by_data (self->wiring, self);
	(void) g_signal_handlers_disconnect_by_data (lrg_wiring_get_controls (self->wiring), self);
	_lrg_electric_leaks_free (self->leaks);
	g_ptr_array_unref (self->wires);
	g_ptr_array_unref (self->steppers);
	g_object_unref (self->wiring);
	g_free (self->save_id);
	g_free (self->saved);
	g_free (self->saved_controls);
	G_OBJECT_CLASS (lrg_electric_component_parent_class)->finalize (object);
}

static void
lrg_electric_component_class_init (LrgElectricComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);

	object_class->get_property = lrg_electric_component_get_property;
	object_class->set_property = lrg_electric_component_set_property;
	object_class->finalize = lrg_electric_component_finalize;
	component_class->fixed_update = lrg_electric_component_fixed_update;
	component_class->world_exited = lrg_electric_component_world_exited;

	/**
	 * LrgElectricComponent:ambient:
	 *
	 * How warm it is around cables, K.
	 *
	 * Since: 0.42
	 */
	props[PROP_AMBIENT] = g_param_spec_float ("ambient", NULL, "K around the cables", 1.0f, 5000.0f, 293.15f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgElectricComponent:soil:
	 *
	 * How badly the ground conducts, ohm metres: about 100 for damp loam, 30 for wet
	 * clay, 1000 and more for dry sand and rock. Pools and people stand on it.
	 *
	 * Since: 0.42
	 */
	props[PROP_SOIL] = g_param_spec_float ("soil", NULL, "Ohm metres of the ground", 1.0f, 1e6f, 100.0f, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgElectricComponent:deterministic:
	 *
	 * Whether the same input gives the same bytes on every machine, for rollback and
	 * replays: the air of a level, which is reckoned beside the game, then warms no
	 * cables. Fire does.
	 *
	 * Since: 0.42
	 */
	props[PROP_DETERMINISTIC] = g_param_spec_boolean ("deterministic", NULL, "Whether it takes nothing from the air, for rollback", FALSE, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, props);
}

static void
lrg_electric_component_init (LrgElectricComponent *self)
{
	self->wires = g_ptr_array_new ();
	self->steppers = g_ptr_array_new ();
	self->wiring = lrg_wiring_new ();
	self->ambient = 293.15f;
	self->soil = 100.0f;
	self->leaks = _lrg_electric_leaks_new (self->wiring);
	g_signal_connect (self->wiring, "opened", G_CALLBACK (on_opened), self);
	g_signal_connect (self->wiring, "harmed", G_CALLBACK (on_harmed), self);
	g_signal_connect (self->wiring, "spark", G_CALLBACK (on_spark), self);
	g_signal_connect (lrg_wiring_get_controls (self->wiring), "changed", G_CALLBACK (on_changed), self);
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgElectricComponent *
lrg_electric_component_new (void)
{
	return g_object_new (LRG_TYPE_ELECTRIC_COMPONENT, NULL);
}
