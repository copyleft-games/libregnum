/* lrg-fire-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * All fire3d of a level share what hangs on its world: the fire, and who steps it.  The
 * first component of a step does so; it knows the next step has begun when its own turn
 * comes again.
 */

#include "config.h"

#include <math.h>

#include "lrg-fire-component.h"
#include "lrg-fire-system-private.h"
#include "../air/lrg-air-flow-component-private.h"
#include "../air/lrg-air-follow.h"
#include "../flame/lrg-flame-level-private.h"
#include "../substance/lrg-substance-library.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"

typedef struct
{
	LrgFireSystem *fire;
	gboolean       given;         /* by the game, which steps it */
	GPtrArray     *members;       /* not owned */
	guint          round;
	gdouble        air_power;     /* that it was joined to the air with */
	GWeakRef       air;           /* LrgAirFlow, which it was joined to */
	GWeakRef       air_seen;      /* LrgAirFlowComponent, as _lrg_air_flow_component_seek() has it */
	guint          air_wait;
	guint          flame_round;
	gboolean       flames;        /* they are burning gas */
	GHashTable    *fuels;         /* name of a material: FireFuel */
} Shared;

struct _LrgFireComponent
{
	LrgComponent parent_instance;

	gdouble  temperature;
	gdouble  radius;
	gdouble  cell_size;
	gdouble  air_power;
	gboolean lit;
	gboolean draws;
	LrgFlameKind flame_kind;
	guint    round;
};

G_DEFINE_FINAL_TYPE (LrgFireComponent, lrg_fire_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_TEMPERATURE,
	PROP_RADIUS,
	PROP_LIT,
	PROP_DRAWS,
	PROP_CELL_SIZE,
	PROP_AIR_POWER,
	PROP_FLAME_KIND
};

static GQuark
shared_quark (void)
{
	static GQuark quark = 0;

	if (quark == 0)
		quark = g_quark_from_static_string ("lrg-fire-of-level");
	return quark;
}

static void
shared_free (gpointer data)
{
	Shared *shared = data;

	g_clear_object (&shared->fire);
	g_ptr_array_unref (shared->members);
	g_clear_pointer (&shared->fuels, g_hash_table_unref);
	g_weak_ref_clear (&shared->air);
	g_weak_ref_clear (&shared->air_seen);
	g_free (shared);
}

static Shared *
shared_of (LrgWorld3D *world,
           gboolean    make)
{
	Shared *shared = g_object_get_qdata (G_OBJECT (world), shared_quark ());

	if (shared == NULL && make)
	{
		shared = g_new0 (Shared, 1);
		shared->members = g_ptr_array_new ();
		g_weak_ref_init (&shared->air, NULL);
		g_weak_ref_init (&shared->air_seen, NULL);
		g_object_set_qdata_full (G_OBJECT (world), shared_quark (), shared, shared_free);
	}
	return shared;
}

LrgFireSystem *
lrg_fire_component_find (LrgWorld3D *world)
{
	Shared *shared;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	shared = shared_of (world, FALSE);
	return shared != NULL ? shared->fire : NULL;
}

void
lrg_fire_component_share (LrgWorld3D    *world,
                          LrgFireSystem *fire)
{
	Shared *shared;

	g_return_if_fail (LRG_IS_WORLD3D (world));
	g_return_if_fail (fire == NULL || LRG_IS_FIRE_SYSTEM (fire));
	shared = shared_of (world, fire != NULL);
	if (shared == NULL)
		return;
	g_set_object (&shared->fire, fire);
	shared->given = fire != NULL;
	shared->air_power = 0.0;
}

static void
join (LrgFireComponent *self,
      LrgWorld3D       *world)
{
	Shared *shared = shared_of (world, TRUE);

	if (!g_ptr_array_find (shared->members, self, NULL))
		g_ptr_array_add (shared->members, self);
	if (shared->fire == NULL)
		shared->fire = g_object_new (LRG_TYPE_FIRE_SYSTEM, "world", lrg_world3d_get_destruction (world), "cell-size", self->cell_size, NULL);
}

/* Joins the fire to the air of the level, with what the first of the fires that has some
 * says; again when that is another number or another air. */
static void
join_air (Shared     *shared,
          LrgWorld3D *world)
{
	LrgAirFlowComponent   *air;
	LrgAirFlow            *flow;
	g_autoptr(LrgAirFlow)  joined = NULL;
	gdouble                power = 0.0;
	guint                  i;

	for (i = 0; i < shared->members->len && !(power > 0.0); i++)
	{
		LrgFireComponent *member = g_ptr_array_index (shared->members, i);

		if (lrg_component_get_enabled (LRG_COMPONENT (member)))
			power = member->air_power;
	}
	if (!(power > 0.0))
	{
		/* only what was joined here is taken away again: a game may have done it itself */
		if (shared->air_power > 0.0)
			lrg_fire_system_set_air_func (shared->fire, NULL, NULL, NULL);
		shared->air_power = 0.0;
		return;
	}
	air = _lrg_air_flow_component_seek (&shared->air_seen, &shared->air_wait, world);
	flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	joined = g_weak_ref_get (&shared->air);
	if (flow == NULL || (flow == joined && power == shared->air_power))
		return;
	lrg_air_flow_add_fire (flow, shared->fire, power);
	g_weak_ref_set (&shared->air, flow);
	shared->air_power = power;
}

/* W that a m2 of fire gives, as wood and furniture burn (SFPE: 150 to 500 kW, quoted) */
#define WATTS_FOR_M2 (2.5e5)

typedef struct
{
	FlameLevel *level;
	gdouble     cell;
	LrgFlameKind kind;
	GHashTable *fuels;
} FlameCells;

/* What the gas of a material is */
typedef struct
{
	gboolean     known;
	LrgFlameKind kind;
	LrgFlameFuel fuel;
} FireFuel;

/* Materials of the game's own that the library does not know burn as the flame-kind says. */
static const FireFuel *
fuel_of (GHashTable  *fuels,
         const gchar *material)
{
	FireFuel     *out = g_hash_table_lookup (fuels, material);
	LrgSubstance *substance;

	if (out != NULL)
		return out;
	out = g_new0 (FireFuel, 1);
	substance = lrg_substance_library_get (lrg_substance_library_get_default (), material, NULL);
	out->known = substance != NULL && lrg_flame_fuel_init_from_substance (&out->fuel, substance, 0.0, &out->kind);
	g_hash_table_insert (fuels, g_strdup (material), out);
	return out;
}

/* a cell that burns gives gas */
static void
give_cell (const gdouble *position,
           const gchar   *material,
           gdouble        fuel_fraction,
           gpointer       user_data)
{
	FlameCells     *cells = user_data;
	const FireFuel *fuel = material != NULL ? fuel_of (cells->fuels, material) : NULL;
	FlameGiver      giver;
	guint       k;

	memset (&giver, 0, sizeof giver);
	giver.key = cells;
	giver.kind = cells->kind;
	if (fuel != NULL && fuel->known)
	{
		giver.kind = fuel->kind;
		giver.own = TRUE;
		giver.fuel = fuel->fuel;
	}
	for (k = 0; k < 3; k++)
		giver.at[k] = (gfloat) position[k];
	giver.radius = (gfloat) (0.5 * cells->cell);
	giver.most = WATTS_FOR_M2 * cells->cell * cells->cell;
	/* it dies down as it runs out */
	giver.watts = giver.most * CLAMP (4.0 * fuel_fraction, 0.15, 1.0);
	giver.bright = giver.shine = giver.loud = giver.embers = 1.0f;
	_lrg_flame_level_give (cells->level, &giver);
}

static void
lrg_fire_component_fixed_update (LrgComponent *component,
                                 gfloat        step)
{
	LrgFireComponent *self = LRG_FIRE_COMPONENT (component);
	LrgWorld3D       *world = lrg_component_get_world3d (component);
	LrgEntity3D      *entity = lrg_component_get_entity (component);
	Shared           *shared;
	g_autoptr(LrgFireSystem) fire = NULL;

	if (world == NULL || entity == NULL || !(step > 0.0f) || !lrg_component_get_enabled (component))
		return;
	join (self, world);
	shared = shared_of (world, TRUE);
	fire = g_object_ref (shared->fire);
	if (self->round == shared->round)
	{
		/* it had its turn: this is another step */
		shared->round++;
		join_air (shared, world);
		if (!shared->given)
			lrg_fire_system_step (fire, step);
		if (_lrg_flames_are_on (G_OBJECT (entity)))
		{
			FlameCells cells = { _lrg_flame_level_of (world, TRUE), 0.0, self->flame_kind, NULL };

			if (shared->fuels == NULL)
				shared->fuels = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
			cells.fuels = shared->fuels;
			_lrg_flame_level_turn (cells.level, &shared->flame_round, step);
			g_object_get (fire, "cell-size", &cells.cell, NULL);
			shared->flames = _lrg_flame_level_works (cells.level);
			if (shared->flames)
				_lrg_fire_system_foreach_burning (fire, give_cell, &cells);
		}
		else
			shared->flames = FALSE;
		/* who heard what caught fire may have taken this away, and the fire with it */
		if (lrg_component_get_world3d (component) != world || shared->fire != fire)
			return;
	}
	self->round = shared->round;
	if (self->lit)
	{
		gfloat  at[3];
		gdouble where[3];

		lrg_entity3d_get_world_position (entity, at);
		where[0] = at[0];
		where[1] = at[1];
		where[2] = at[2];
		(void) lrg_fire_system_ignite (fire, where, self->radius, self->temperature);
	}
}

typedef struct
{
	LrgFireSystem *fire;
	gfloat         eye[3];
} FireDraw;

static void
fire_draw_free (gpointer data)
{
	g_object_unref (((FireDraw *) data)->fire);
	g_free (data);
}

static void
draw_fire (const LrgRenderItem *item,
           LrgRenderCategory    category,
           gpointer             pass_data)
{
	FireDraw              *d = item->user_data;
	g_autoptr(GrlVector3)  eye = grl_vector3_new (d->eye[0], d->eye[1], d->eye[2]);

	(void) category;
	(void) pass_data;
	lrg_fire_system_draw (d->fire, eye);
}

static void
lrg_fire_component_collect_render (LrgComponent  *component,
                                   LrgRenderList *list)
{
	LrgFireComponent *self = LRG_FIRE_COMPONENT (component);
	LrgWorld3D       *world = lrg_component_get_world3d (component);
	Shared           *shared = world != NULL ? shared_of (world, FALSE) : NULL;
	LrgRenderItem     item;
	FireDraw         *d;
	guint             i;

	/* gas that burns is drawn with the smoke of the level */
	if (shared == NULL || shared->fire == NULL || shared->flames || !self->draws || lrg_fire_system_get_cell_count (shared->fire) == 0)
		return;
	/* the first that draws does so for all */
	for (i = 0; i < shared->members->len; i++)
	{
		LrgFireComponent *other = g_ptr_array_index (shared->members, i);

		if (other->draws && lrg_component_get_enabled (LRG_COMPONENT (other)))
			break;
	}
	if (i == shared->members->len || g_ptr_array_index (shared->members, i) != self)
		return;
	lrg_render_item_init_for_entity (&item, lrg_component_get_entity (component), component);
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED);
	item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | 0x203u;
	if (!lrg_render_list_accepts (list, &item))
		return;
	lrg_fire_system_set_time (shared->fire, lrg_world3d_get_time (world));
	d = g_new0 (FireDraw, 1);
	d->fire = g_object_ref (shared->fire);
	lrg_render_list_get_eye (list, d->eye);
	item.draw_func = draw_fire;
	item.user_data = d;
	item.user_data_destroy = fire_draw_free;
	lrg_render_list_add (list, &item);
}

static void
leave (LrgFireComponent *self,
       LrgWorld3D       *world)
{
	Shared *shared = world != NULL ? shared_of (world, FALSE) : NULL;

	if (shared == NULL || !g_ptr_array_remove (shared->members, self))
		return;
	/* with the last of them the level has no fire any more */
	if (shared->members->len == 0 && !shared->given)
	{
		g_clear_object (&shared->fire);
		shared->air_power = 0.0;
	}
}

static void
lrg_fire_component_world_exited (LrgComponent *component,
                                 LrgWorld3D   *world)
{
	leave (LRG_FIRE_COMPONENT (component), world);
}

static void
lrg_fire_component_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgFireComponent *self = LRG_FIRE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_TEMPERATURE: g_value_set_double (value, self->temperature); break;
	case PROP_RADIUS:      g_value_set_double (value, self->radius); break;
	case PROP_LIT:         g_value_set_boolean (value, self->lit); break;
	case PROP_DRAWS:       g_value_set_boolean (value, self->draws); break;
	case PROP_CELL_SIZE:   g_value_set_double (value, self->cell_size); break;
	case PROP_AIR_POWER:   g_value_set_double (value, self->air_power); break;
	case PROP_FLAME_KIND:  g_value_set_enum (value, (gint) self->flame_kind); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_fire_component_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgFireComponent *self = LRG_FIRE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_TEMPERATURE: self->temperature = g_value_get_double (value); break;
	case PROP_RADIUS:      self->radius = g_value_get_double (value); break;
	case PROP_LIT:         self->lit = g_value_get_boolean (value); break;
	case PROP_DRAWS:       self->draws = g_value_get_boolean (value); break;
	case PROP_CELL_SIZE:   self->cell_size = g_value_get_double (value); break;
	case PROP_AIR_POWER:   self->air_power = g_value_get_double (value); break;
	case PROP_FLAME_KIND:  self->flame_kind = (LrgFlameKind) g_value_get_enum (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_fire_component_class_init (LrgFireComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_fire_component_get_property;
	object_class->set_property = lrg_fire_component_set_property;
	component_class->fixed_update = lrg_fire_component_fixed_update;
	component_class->collect_render = lrg_fire_component_collect_render;
	component_class->world_exited = lrg_fire_component_world_exited;

	/**
	 * LrgFireComponent:temperature:
	 *
	 * K, of its flames: 1100 for wood, 1300 for oil.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_TEMPERATURE, g_param_spec_double ("temperature", NULL, "Kelvin", 0.0, 5000.0, 1200.0, flags));
	/**
	 * LrgFireComponent:radius:
	 *
	 * Metres; a radius of 0 is the one cell it is in.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_RADIUS, g_param_spec_double ("radius", NULL, "Metres", 0.0, 100.0, 0.3, flags));
	/**
	 * LrgFireComponent:lit:
	 *
	 * Whether it keeps its place hot.  What it has lit burns on without it.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_LIT, g_param_spec_boolean ("lit", NULL, "Burns", TRUE, flags));
	/**
	 * LrgFireComponent:draws:
	 *
	 * Whether the fire of the level is drawn, with lrg_fire_system_draw().
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_DRAWS, g_param_spec_boolean ("draws", NULL, "Draws the fire of the level", TRUE, flags));
	/**
	 * LrgFireComponent:cell-size:
	 *
	 * Metres; that of the first one in a level counts.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_CELL_SIZE, g_param_spec_double ("cell-size", NULL, "Metres of a cell", 0.05, 10.0, 0.5, flags));
	/**
	 * LrgFireComponent:air-power:
	 *
	 * With an `air-flow3d` in the level, lrg_air_flow_add_fire() with so much; 0 for a fire
	 * that the air does not know.  The first in a level that has some counts, and it may
	 * change while the fire burns.
	 *
	 * Since: 0.38
	 */
	g_object_class_install_property (object_class, PROP_AIR_POWER, g_param_spec_double ("air-power", NULL, "Watts into the air for a watt of its grid", 0.0, 100.0, 0.0, flags));
	/**
	 * LrgFireComponent:flame-kind:
	 *
	 * What its flames look like and how they smoke, with the switch `flames`, where a material
	 * of the game's own burns that the library does not know; that of the
	 * component that steps the fire of the level counts for all of it.
	 *
	 * Since: 0.54
	 */
	g_object_class_install_property (object_class, PROP_FLAME_KIND, g_param_spec_enum ("flame-kind", NULL, "What burns, for its flames", LRG_TYPE_FLAME_KIND, LRG_FLAME_KIND_WOOD, flags));
}

static void
lrg_fire_component_init (LrgFireComponent *self)
{
	self->temperature = 1200.0;
	self->radius = 0.3;
	self->cell_size = 0.5;
	self->lit = TRUE;
	self->draws = TRUE;
}

LrgFireComponent *
lrg_fire_component_new (void)
{
	return g_object_new (LRG_TYPE_FIRE_COMPONENT, NULL);
}
