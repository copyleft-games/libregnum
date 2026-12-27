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

#include "../lrg-log.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-electric-part-private.h"

struct _LrgElectricComponent
{
	LrgComponent parent_instance;

	LrgWiring   *wiring;
	LrgWorld3D  *home;            /* weak: whose parts it has */
	gfloat       ambient;
	gchar       *save_id;
	gchar       *saved;           /* waits for the parts to be there */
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

/* Takes up what is new or has changed, and lets go of what is off. */
static void
gather (LrgElectricComponent *self,
        LrgWorld3D           *world)
{
	g_autoptr(GPtrArray) parts = lrg_world3d_get_components_of_type (world, LRG_TYPE_ELECTRIC_PART_COMPONENT);
	gboolean             changed = FALSE;
	guint                i;

	if (self->home != world)
		g_set_weak_pointer (&self->home, world);
	for (i = 0; i < parts->len; i++)
	{
		LrgElectricPartComponent *part = g_ptr_array_index (parts, i);

		if (!is_on (LRG_COMPONENT (part)))
		{
			if (lrg_electric_part_component_get_wiring (part) != NULL)
				_lrg_electric_part_leave (part);
		}
		else if (!_lrg_electric_part_is_in (part, self->wiring))
		{
			g_autofree gchar *name = NULL;

			/* first out of where it is, or its name is taken by itself */
			_lrg_electric_part_leave (part);
			name = name_part (self, part);
			_lrg_electric_part_join (part, self->wiring, name);
			changed = TRUE;
		}
		/* the wiring knows names; what was set may be a path or a GUID */
		if (_lrg_electric_part_take_plugged (part))
			changed = TRUE;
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
			(void) lrg_wiring_join (self->wiring, id, from != NULL ? from : now.from, to != NULL ? to : now.to);
	}
}

/* Nothing flows any more. */
static void
let_go (LrgElectricComponent *self)
{
	g_autoptr(GPtrArray) parts = NULL;
	guint                i;

	if (self->home == NULL)
		return;
	parts = lrg_world3d_get_components_of_type (self->home, LRG_TYPE_ELECTRIC_PART_COMPONENT);
	for (i = 0; i < parts->len; i++)
		if (lrg_electric_part_component_get_wiring (g_ptr_array_index (parts, i)) == self->wiring)
			_lrg_electric_part_leave (g_ptr_array_index (parts, i));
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
	/* a handler of what opens may take this away, and the wiring with it */
	g_object_ref (self);
	lrg_wiring_step (self->wiring, (gdouble) step);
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

	if (world != NULL && lrg_electric_component_find (world) == self)
		gather (self, world);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->wiring), buffer);
}

static gboolean
lrg_electric_component_load_state (LrgSimStateful  *stateful,
                                   LrgStateBuffer  *buffer,
                                   GError         **error)
{
	LrgElectricComponent *self = LRG_ELECTRIC_COMPONENT (stateful);
	LrgWorld3D           *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	g_autoptr(GPtrArray)  parts = NULL;
	guint                 i;

	/* each part has to know its name, to find its number in what comes */
	if (world != NULL && lrg_electric_component_find (world) == self)
		gather (self, world);
	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->wiring), buffer, error))
		return FALSE;
	parts = world != NULL ? lrg_world3d_get_components_of_type (world, LRG_TYPE_ELECTRIC_PART_COMPONENT) : NULL;
	for (i = 0; parts != NULL && i < parts->len; i++)
		if (lrg_electric_part_component_get_wiring (g_ptr_array_index (parts, i)) == self->wiring)
			_lrg_electric_part_refind (g_ptr_array_index (parts, i));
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

	if (prop_id != PROP_AMBIENT)
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	else if (lrg_wiring_set_ambient (self->wiring, 0, (gdouble) g_value_get_float (value)))
		self->ambient = g_value_get_float (value);
}

static void
lrg_electric_component_finalize (GObject *object)
{
	LrgElectricComponent *self = LRG_ELECTRIC_COMPONENT (object);

	g_clear_weak_pointer (&self->home);
	(void) g_signal_handlers_disconnect_by_data (self->wiring, self);
	g_object_unref (self->wiring);
	g_free (self->save_id);
	g_free (self->saved);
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
	g_object_class_install_properties (object_class, N_PROPS, props);
}

static void
lrg_electric_component_init (LrgElectricComponent *self)
{
	self->wiring = lrg_wiring_new ();
	self->ambient = 293.15f;
	g_signal_connect (self->wiring, "opened", G_CALLBACK (on_opened), self);
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgElectricComponent *
lrg_electric_component_new (void)
{
	return g_object_new (LRG_TYPE_ELECTRIC_COMPONENT, NULL);
}
