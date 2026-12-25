/* lrg-hull-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHullComponent.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-component.h"
#include "../air/lrg-air-material.h"
#include "../air/lrg-air-net-private.h"
#include "../air/lrg-air-sound-bus.h"
#include "../air/lrg-air-sound-private.h"
#include "../air/lrg-air-sound-component.h"
#include "../air/lrg-air-surface-component.h"
#include "../air/lrg-air-synth-private.h"
#include "../air/lrg-air-flow-component-private.h"
#include "../air/lrg-air-flow-private.h"
#include "../bond/lrg-bond-component.h"
#include "../bond/lrg-bond-private.h"
#include "../core/lrg-math3d.h"
#include "../liquid/lrg-liquid-component.h"
#include "../liquid/lrg-liquid-flow.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "lrg-hull-component-private.h"
#include "lrg-hull-sound.h"
#include "lrg-sea-column-component.h"

#define HULLS_KEY    "lrg-hulls"
#define AIR_SPEED    343.0
#define MOST_JOBS    12u           /* sounds that wait to be made */
#define HISS         0.5           /* s of a piece of the rush of a jet */
#define MOST_HISSES  4u

/* Where threads put what they have made.  It outlives the hull when one of them
 * is still at work. */
typedef struct
{
	gint         refs;
	gint         gone;                 /* nobody takes anything any more */
	GAsyncQueue *queue;                /* SoundJob */
} Shelf;

/* A sound that a thread makes. */
typedef struct
{
	LrgHullWall     wall;
	LrgHullEvent    event;
	LrgImplosion    hollow;
	LrgHullJet      jet;
	gint            what;              /* 0 a wall, 1 a hollow, 2 a jet */
	gdouble         density;
	gdouble         sound_speed;
	gfloat          gains[8];
	gboolean        filtered;
	gdouble         loud;
	gfloat          at[3];             /* where it is heard to come from */
	gdouble         time;
	gfloat         *samples;
	guint           n;
	Shelf          *shelf;
} SoundJob;

/* A wave on its way through the water. */
typedef struct
{
	gfloat  at[3];
	gdouble time;
	gdouble peak;                      /* Pa at 1 m */
	gdouble impulse;                   /* Pa s at 1 m */
	gdouble speed;
	gdouble reached;                   /* m */
	gfloat  radius;                    /* of the hollow */
	guint   part;                      /* whose own wall has gone, in this hull */
} Wave;

typedef struct
{
	guint   part;
	gdouble when;
} Cloud;

enum
{
	LOOK_WATER,
	LOOK_RUNS,
	LOOK_CRACKS,
	LOOK_PIECES,
	N_LOOKS
};

struct _LrgHullComponent
{
	LrgComponent       parent_instance;

	/* for walls that say nothing themselves */
	gchar             *material;
	gfloat             thickness;
	gboolean           material_given;    /* somebody said it */
	gboolean           thickness_given;
	gfloat             spacing;
	gfloat             rib_height;
	gfloat             rib_thickness;
	gfloat             creep;
	gfloat             noise;
	gfloat             clearance;
	gboolean           fatigue;
	gfloat             fatigue_rate;
	guint              seed;
	gboolean           sound;
	gboolean           draw;
	gboolean           background;
	gfloat             strain_scale;

	LrgHull           *hull;
	gulong             told;
	gboolean           stale;
	GPtrArray         *room_parts;     /* LrgHullRoomComponent by number - 1 */
	GPtrArray         *walls;          /* LrgHullPartComponent by number - 1 */
	GArray            *valves;         /* Valves, one a room */
	LrgLiquidFloating *floats;
	gdouble            surface;
	gboolean           warned;
	GBytes            *saved;

	LrgEntity3D       *look[N_LOOKS];  /* what draws water, cracks and pieces, no references kept by the level */
	HullSpray         *spray;
	gdouble            drawn;          /* the levels that are drawn, added up */
	gfloat             cracked;        /* the same of cracks */
	gboolean           had_runs;
	gdouble            wave;           /* s since the water moved */
	guint              turn;           /* the wall that may be drawn anew first */
	gdouble            taken;          /* kg from the sea that is outside */
	BondBooks          carried;        /* what hulls before this one had let in and out: only the parts
	                                    * that have left */
	LrgBond           *bond;           /* whose ledger counts it, or NULL */
	LrgHullComponent  *around;         /* the hull it is in, only in a step; NULL */
	guint              around_room;
	gboolean           full;           /* the water around it stands up to a ceiling: what presses on
	                                    * that is in the height it has */
	gdouble            over;           /* Pa the air over the water has more than the column says */
	GWeakRef           air;            /* LrgAirFlowComponent */
	guint              air_wait;
	guint              bond_wait;
	GArray            *clouds;         /* Cloud: hollows whose walls have not met yet */

	Shelf             *shelf;
	guint              waiting;
	gdouble            hissed;
	GArray            *waves;          /* Wave */
	gdouble            time;
	gdouble            step;           /* s, of the last one */
	gboolean           decided;        /* something to tell the guests */
	GArray            *news;           /* LrgHullEvent: the same */
};

typedef struct
{
	guint vent;
	guint blow[8];                     /* one for each bottle */
	guint n_blow;
	guint out;                         /* pumps */
	guint in;
	gdouble key[3];                    /* what they were set to */
} Valves;

G_DEFINE_FINAL_TYPE (LrgHullComponent, lrg_hull_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_MATERIAL,
	PROP_THICKNESS,
	PROP_SPACING,
	PROP_RIB_HEIGHT,
	PROP_RIB_THICKNESS,
	PROP_CREEP,
	PROP_NOISE,
	PROP_FATIGUE,
	PROP_FATIGUE_RATE,
	PROP_SEED,
	PROP_SOUND,
	PROP_DRAW,
	PROP_BACKGROUND,
	PROP_STRAIN_SCALE,
	PROP_CLEARANCE,
	PROP_DEPTH,
	PROP_LOAD,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];
static guint       signal_event;

/* ==========================================================================
 * All hulls of a level
 * ========================================================================== */

static GPtrArray *
hulls_of (LrgWorld3D *world)
{
	GPtrArray *all = g_object_get_data (G_OBJECT (world), HULLS_KEY);

	if (all == NULL)
	{
		all = g_ptr_array_new ();
		g_object_set_data_full (G_OBJECT (world), HULLS_KEY, all, (GDestroyNotify) g_ptr_array_unref);
	}
	return all;
}

static guint
own_body (LrgHullComponent *self)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *body = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT) : NULL;

	return body != NULL ? lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body)) : G_MAXUINT;
}

static gdouble
size_of (LrgHullComponent *self)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; self->hull != NULL && i < self->hull->rooms->len; i++)
		sum += ((HullRoom *) g_ptr_array_index (self->hull->rooms, i))->volume;
	return sum;
}

/* The room a point is in, 0 for none: of a boat in the hold of a ship that is the boat's.
 * With @of the room that hull is in, which has to be larger than it. */
static guint
room_around (LrgWorld3D        *world,
             const gfloat      *point,
             LrgHullComponent  *of,
             LrgHullComponent **out_hull)
{
	GPtrArray    *all = hulls_of (world);
	const gdouble own = of != NULL ? size_of (of) : 0.0;
	gdouble       best = G_MAXDOUBLE;
	guint         found = 0;
	guint         i;

	*out_hull = NULL;
	for (i = 0; i < all->len; i++)
	{
		LrgHullComponent *self = g_ptr_array_index (all, i);
		const guint       number = self->hull != NULL && self != of ? lrg_hull_sample (self->hull, point, NULL, NULL) : 0;
		gdouble           volume;

		if (number == 0)
			continue;
		volume = ((HullRoom *) g_ptr_array_index (self->hull->rooms, number - 1u))->volume;
		if (volume >= best || volume <= own)
			continue;
		best = volume;
		found = number;
		*out_hull = self;
	}
	return found;
}

/* An LrgBuoyancyInsideFunc: what is in a ship has the ship's water around it. */
static gboolean
is_inside (guint            body,
           const gfloat    *point,
           LrgLiquidSample *out,
           gpointer         data)
{
	GPtrArray        *all = hulls_of (data);
	LrgHullComponent *self = NULL;
	const HullRoom   *room;
	LrgSeaState       top;
	guint             number;
	guint             i;

	for (i = 0; i < all->len && body != G_MAXUINT && self == NULL; i++)
		if (own_body (g_ptr_array_index (all, i)) == body)
			self = g_ptr_array_index (all, i);
	number = room_around (data, point, self, &self);
	if (number == 0)
		return FALSE;
	room = g_ptr_array_index (self->hull->rooms, number - 1u);
	lrg_sea_column_sample (self->hull->sea, 0.0, &top);
	memset (out, 0, sizeof *out);
	out->floor = (gfloat) room->bottom;
	out->surface = (gfloat) MAX (room->level, room->bottom);
	out->density = (gfloat) top.density;
	out->viscosity = 1.4e-3f;
	if (own_body (self) != G_MAXUINT && lrg_world3d_get_physics (data) != NULL)
		(void) lrg_dynamics_world_get_linear_velocity (lrg_world3d_get_physics (data), own_body (self), out->velocity, NULL);
	return TRUE;
}

static void
join_sea (LrgHullComponent *self,
          LrgWorld3D       *world)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);

	if (self->floats != NULL && physics != self->floats->physics)
		g_clear_pointer (&self->floats, _lrg_liquid_floating_leave);
	if (self->floats == NULL && physics != NULL)
	{
		self->floats = _lrg_liquid_floating_join (physics);
		_lrg_buoyancy_set_inside_func (self->floats->buoyancy, is_inside, world);
	}
}

/* The same for the air of the level: what is breathed, and moves a fire, in a ship
 * is what its room has. */
static gboolean
air_inside (const gfloat *point,
            LrgAirSample *out,
            gpointer      data)
{
	LrgHullComponent *self;

	if (room_around (data, point, NULL, &self) == 0)
		return FALSE;
	(void) lrg_hull_sample (self->hull, point, out, NULL);
	/* its number means nothing to the rooms of the level */
	out->room = 0;
	out->outside = FALSE;
	if (own_body (self) != G_MAXUINT && lrg_world3d_get_physics (data) != NULL)
		(void) lrg_dynamics_world_get_linear_velocity (lrg_world3d_get_physics (data), own_body (self), out->velocity, NULL);
	return TRUE;
}

/* What the hull has, for the ledger of the level. */
static void
add_books (BondBooks *books,
           gpointer   data)
{
	const LrgHullComponent *self = data;
	const LrgHull          *hull = self->hull;
	guint                   i;
	guint                   k;

	if (hull == NULL)
		return;
	books->water_left += self->carried.water_left - hull->sea_water;
	books->energy_left += self->carried.energy_left + hull->given;
	for (k = 0; k < LRG_AIR_N_SPECIES; k++)
		books->gas_left[k] += self->carried.gas_left[k] + hull->sea_gas[k];
	for (i = 0; i < hull->rooms->len; i++)
	{
		const HullRoom *room = g_ptr_array_index (hull->rooms, i);

		books->water += room->water;
		books->energy += room->energy;
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
			books->gas[k] += room->mass[k];
	}
}

/* After its hull was made anew or loaded: what it has more or less than in @before has
 * come from outside or gone there, and the sums of the ledger are what they were. */
static void
carry_books (LrgHullComponent *self,
             const BondBooks  *before)
{
	BondBooks now;
	guint     k;

	memset (&now, 0, sizeof now);
	add_books (&now, self);
	self->carried.water_left += before->water + before->water_left - now.water - now.water_left;
	self->carried.energy_left += before->energy + before->energy_left - now.energy - now.energy_left;
	for (k = 0; k < LRG_AIR_N_SPECIES; k++)
		self->carried.gas_left[k] += before->gas[k] + before->gas_left[k] - now.gas[k] - now.gas_left[k];
}

static void
leave_books (LrgHullComponent *self)
{
	if (self->bond != NULL)
		_lrg_bond_set_books (self->bond, self, NULL);
	g_clear_object (&self->bond);
}

/* The air over the water around it: that of the open is ordinary, that of a hall is what
 * the hall has, and presses on the water and the hull as it does. */
static void
look_out (LrgHullComponent    *self,
          LrgAirFlowComponent *air)
{
	LrgAirSample over;
	gfloat       mouth[3];
	gdouble      volume = 0.0;
	gdouble      own = 0.0;
	const gdouble was = self->over;
	guint        i;

	if (self->around != NULL)
	{
		const HullRoom *room = g_ptr_array_index (self->around->hull->rooms, self->around_room - 1u);

		memset (&over, 0, sizeof over);
		over.pressure = room->pressure;
		over.temperature = (gfloat) room->temperature;
		for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		{
			over.content[i] = (gfloat) (room->mass[i] / MAX (room->space, 1e-9));
			over.density += over.content[i];
		}
		volume = room->space;
	}
	else if (_lrg_hull_find_mouth (self->hull, mouth), self->bond != NULL)
		volume = _lrg_bond_look_over (self->bond, mouth, &over);
	else if (air != NULL && lrg_air_flow_component_get_flow (air) != NULL)
	{
		LrgAirGas                 *gas = lrg_air_flow_get_gas (lrg_air_flow_component_get_flow (air));
		g_autoptr(LrgAirSnapshot)  place = gas != NULL ? _lrg_air_gas_ref_snapshot (gas) : NULL;
		AirMix                     mix;

		/* deep water is no room to that gas */
		mouth[1] = MAX (mouth[1], (gfloat) self->surface + 0.5f);
		if (place != NULL && _lrg_air_gas_get_mix (gas, lrg_air_snapshot_get_room_at (place, mouth), &mix) && mix.total > 0.0)
		{
			memset (&over, 0, sizeof over);
			over.pressure = mix.pressure;
			over.temperature = (gfloat) mix.temperature;
			over.density = (gfloat) mix.density;
			for (i = 0; i < LRG_AIR_N_SPECIES; i++)
				over.content[i] = (gfloat) (mix.mass[i] / mix.volume);
			/* it does not feel the hull */
			volume = G_MAXDOUBLE;
		}
	}
	if (!(volume > 0.0))
	{
		_lrg_hull_set_outside (self->hull, NULL);
		self->over = 0.0;
		return;
	}
	_lrg_hull_set_outside (self->hull, &over);
	/* the hull and the hall settle together: what one step moves is seen in the next, and in a
	 * hall that is smaller than the hull that would swing up */
	own = size_of (self);
	self->over = volume < 1e6 ? was + (self->hull->over - was) * volume / (volume + own) : self->hull->over;
	self->hull->over = self->full ? 0.0 : self->over;
}

/* Joins the air and the ledger of the level, and gives them the air that has left
 * the ship, or takes what it drew. */
static void
join_air (LrgHullComponent *self,
          LrgWorld3D       *world)
{
	LrgAirFlowComponent *air = _lrg_air_flow_component_seek (&self->air, &self->air_wait, world);
	LrgBondComponent    *home;
	gdouble              all;
	guint                kind;
	guint                k;

	if (air != NULL && lrg_air_flow_component_get_flow (air) != NULL)
		_lrg_air_flow_set_inside_func (lrg_air_flow_component_get_flow (air), air_inside, world);
	/* it is looked for twice a second */
	if (self->bond_wait > 0)
		self->bond_wait--;
	else
	{
		LrgBond *bond;

		self->bond_wait = 30;
		home = lrg_bond_component_find (world);
		bond = home != NULL ? lrg_bond_component_get_bond (home) : NULL;
		if (bond != self->bond)
		{
			leave_books (self);
			if (bond != NULL)
			{
				self->bond = g_object_ref (bond);
				_lrg_bond_set_books (bond, self, add_books);
			}
			memset (self->hull->breaths, 0, sizeof self->hull->breaths);
		}
	}
	for (kind = 0; kind < HULL_N_BREATHS; kind++)
	{
		HullBreath *breath = &self->hull->breaths[kind];
		gfloat      content[LRG_AIR_N_SPECIES];
		gdouble     r;
		gdouble     cv;
		gdouble     left = 0.0;

		all = 0.0;
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
		{
			all += breath->mass[k];
			content[k] = (gfloat) breath->mass[k];
		}
		/* bubbles ten grams at a time */
		if (all < (kind == HULL_BREATH_BUBBLES ? 0.01 : 1e-6) && self->bond != NULL)
			continue;
		if (self->around != NULL)
			left = 1.0 - _lrg_hull_pass (self->around->hull, self->around_room, 0.0, breath->mass, breath->energy, kind == HULL_BREATH_IN);
		else if (self->bond != NULL)
		{
			_lrg_air_heat_capacity (content, 300.0, &r, &cv);
			left = 1.0 - _lrg_bond_pass_gas (self->bond, breath->at, breath->mass, CLAMP (breath->energy / (cv + r), 50.0, 3000.0), kind == HULL_BREATH_IN);
		}
		/* what a small room had not is owed to it */
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
			breath->mass[k] *= left;
		breath->energy *= left;
		breath->most = 0.0;
	}
	look_out (self, air);
}

static void
leave_sea (LrgHullComponent *self,
           LrgWorld3D       *world)
{
	if (world != NULL)
	{
		GPtrArray *all = hulls_of (world);

		(void) g_ptr_array_remove (all, self);
		if (all->len == 0 && self->floats != NULL)
			_lrg_buoyancy_set_inside_func (self->floats->buoyancy, NULL, NULL);
		if (all->len == 0)
		{
			g_autoptr(LrgAirFlowComponent) air = g_weak_ref_get (&self->air);

			if (air != NULL && lrg_air_flow_component_get_flow (air) != NULL)
				_lrg_air_flow_set_inside_func (lrg_air_flow_component_get_flow (air), NULL, NULL);
		}
	}
	leave_books (self);
	g_clear_pointer (&self->floats, _lrg_liquid_floating_leave);
}

/* The height of the sea above it: waves and all where bodies float in it. */
static gdouble
find_surface (LrgHullComponent *self,
              LrgWorld3D       *world,
              const gfloat     *at)
{
	LrgSeaColumnComponent *column = lrg_sea_column_component_find (world);
	LrgLiquidSample        s;

	if (column != NULL)
		lrg_hull_set_sea (self->hull, lrg_sea_column_component_get_column (column));
	self->full = FALSE;
	/* what is in the hold of a ship has the water of the hold around it */
	self->around_room = room_around (world, at, self, &self->around);
	if (self->around != NULL)
	{
		const HullRoom *room = g_ptr_array_index (self->around->hull->rooms, self->around_room - 1u);

		return room->level > room->bottom ? room->level : room->bottom - 1.0;
	}
	if (self->floats != NULL && _lrg_buoyancy_sample_sea (self->floats->buoyancy, at, &s, &self->full))
	{
		if (column == NULL && fabs (s.density - self->hull->density) > 1.0 && s.density > 100.0f)
		{
			g_autoptr(LrgSeaColumn) like = NULL;

			/* a lake, or oil: the salt that weighs as much, as far as salt goes */
			like = lrg_sea_column_new (CLAMP ((s.density - 999.7) / 0.78, 0.0, 42.0), 283.15, 277.15, 500.0, HULL_AIR, self->hull->gravity);
			lrg_hull_set_sea (self->hull, like);
		}
		return s.surface;
	}
	if (column != NULL)
	{
		gfloat p[3];

		lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (column)), p);
		return p[1];
	}
	/* a lake that does not go on here is no water */
	return self->floats != NULL && self->floats->basins != NULL && g_hash_table_size (self->floats->basins) > 0 ? -1e6 : 0.0;
}

/* ==========================================================================
 * Made from entities
 * ========================================================================== */

typedef struct
{
	GPtrArray *rooms;
	GPtrArray *walls;
} Found;

static void
look_below (LrgEntity3D *entity,
            Found       *found)
{
	g_autoptr(GPtrArray) children = lrg_entity3d_get_children (entity);
	guint      i;

	for (i = 0; children != NULL && i < children->len; i++)
	{
		LrgEntity3D  *child = g_ptr_array_index (children, i);
		LrgComponent *c;

		/* a hull in a hull is one of its own */
		if (lrg_entity3d_get_component (child, LRG_TYPE_HULL_COMPONENT) != NULL)
			continue;
		c = lrg_entity3d_get_component (child, LRG_TYPE_HULL_ROOM_COMPONENT);
		if (c != NULL && lrg_component_get_enabled (c) && lrg_entity3d_get_active (child))
			g_ptr_array_add (found->rooms, c);
		c = lrg_entity3d_get_component (child, LRG_TYPE_HULL_PART_COMPONENT);
		if (c != NULL && lrg_component_get_enabled (c) && lrg_entity3d_get_active (child))
			g_ptr_array_add (found->walls, c);
		look_below (child, found);
	}
}

static const gchar *
name_of (gpointer component)
{
	LrgEntity3D *entity = lrg_component_get_entity (component);

	return entity != NULL ? lrg_entity3d_get_name (entity) : NULL;
}

/* The room beside a wall, a little way from it, further and further. */
static guint
room_beside (LrgHull      *hull,
             const gfloat *m,
             gfloat        sign,
             gfloat        thick)
{
	guint i;

	for (i = 1; i <= 6; i++)
	{
		const gfloat way = sign * (0.5f * thick + 0.05f * (gfloat) i);
		const gfloat p[3] = { m[12] + way * m[8], m[13] + way * m[9], m[14] + way * m[10] };
		const guint  room = lrg_hull_sample (hull, p, NULL, NULL);

		if (room != 0)
			return room;
	}
	return LRG_HULL_SEA;
}

static guint
room_called (LrgHull     *hull,
             const gchar *name)
{
	const guint room = lrg_hull_find_room (hull, name);

	if (room == 0 && g_ascii_strcasecmp (name, "sea") != 0)
		g_warning ("hull3d: there is no room \"%s\"; it is the sea", name);
	return room;
}

static void on_event (LrgHull          *hull,
                      LrgHullEvent     *event,
                      LrgHullComponent *self);

static void
steer (LrgHullComponent *self,
       guint             number,
       gdouble           flood,
       gdouble           blow,
       gdouble           pump)
{
	Valves *v;
	guint   i;

	if (self->hull == NULL || number == 0 || number > self->valves->len)
		return;
	v = &g_array_index (self->valves, Valves, number - 1u);
	lrg_hull_set_opening (self->hull, v->vent, flood);
	for (i = 0; i < v->n_blow; i++)
		lrg_hull_set_opening (self->hull, v->blow[i], blow);
	lrg_hull_set_pump (self->hull, v->out, MAX (pump, 0.0));
	lrg_hull_set_pump (self->hull, v->in, MAX (-pump, 0.0));
}

void
_lrg_hull_component_steer_room (LrgHullComponent   *self,
                                guint               number,
                                const HullRoomPlan *plan)
{
	steer (self, number, plan->flood, plan->blow, plan->pump);
	self->decided = TRUE;
}

gboolean
_lrg_hull_component_get_room_kind (LrgHullComponent *self,
                                   guint             number,
                                   LrgHullRoomKind  *out)
{
	if (number == 0 || number > self->room_parts->len)
		return FALSE;
	g_object_get (g_ptr_array_index (self->room_parts, number - 1u), "kind", out, NULL);
	return TRUE;
}

void
_lrg_hull_component_get_ribs (LrgHullComponent *self,
                              LrgHullWall      *wall)
{
	wall->spacing = self->spacing;
	wall->rib_height = self->rib_height;
	wall->rib_thickness = self->rib_thickness;
}

gdouble
_lrg_hull_component_get_pump_rate (LrgHullComponent *self)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < self->valves->len && self->hull != NULL; i++)
	{
		const guint     out = g_array_index (self->valves, Valves, i).out;
		LrgHullRoomKind kind;

		if (out > 0 && _lrg_hull_component_get_room_kind (self, i + 1u, &kind) && kind == LRG_HULL_ROOM_TANK)
			sum += ((HullPump *) g_ptr_array_index (self->hull->pumps, out - 1u))->most;
	}
	return sum;
}

/* The highest and lowest place of a room, in the hull. */
static void
ends_of (const HullRoomPlan *plan,
         const gfloat       *m,
         gfloat             *out_low,
         gfloat             *out_high)
{
	gfloat lo[3];
	gfloat hi[3];

	lrg_physics_shape_get_world_bounds (plan->shape, m, lo, hi);
	memcpy (out_low, m + 12, 3 * sizeof (gfloat));
	memcpy (out_high, m + 12, 3 * sizeof (gfloat));
	out_low[1] = lo[1] + 0.01f * (hi[1] - lo[1]);
	out_high[1] = hi[1] - 0.01f * (hi[1] - lo[1]);
}

/* What was in the rooms and walls of the same name before. */
static void
inherit (LrgHull *from,
         LrgHull *to)
{
	guint i;
	guint k;

	for (i = 0; i < to->rooms->len; i++)
	{
		HullRoom       *now = g_ptr_array_index (to->rooms, i);
		const guint     was = lrg_hull_find_room (from, now->name);
		const HullRoom *old = was > 0 ? g_ptr_array_index (from->rooms, was - 1u) : NULL;

		if (old == NULL || (old->shape == NULL) != (now->shape == NULL))
			continue;
		now->water = old->water / old->volume * now->volume;
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
			now->mass[k] = old->mass[k] / old->volume * now->volume;
		now->energy = old->energy / old->volume * now->volume;
		_lrg_hull_room_settle (to, now, TRUE);
	}
	for (i = 0; i < to->parts->len; i++)
	{
		HullPart       *now = g_ptr_array_index (to->parts, i);
		const guint     was = lrg_hull_find_part (from, now->name);
		const HullPart *old = was > 0 ? g_ptr_array_index (from->parts, was - 1u) : NULL;

		if (old == NULL || old->wall.shape != now->wall.shape)
			continue;
		now->health = old->health;
		now->dent = old->dent;
		now->broken = old->broken;
		now->heard = old->heard;
		now->patch = old->patch;
		now->tired = old->tired;
		now->n_holes = old->n_holes;
		memcpy (now->holes, old->holes, sizeof now->holes);
		memcpy (now->cracks, old->cracks, sizeof now->cracks);
		now->splits = old->splits;
		now->split_share = old->split_share;
		now->split_from = old->split_from;
		now->fold = old->fold;
		now->folding = old->folding;
		now->driven = old->driven;
		now->drive = old->drive;
		memcpy (now->drive_way, old->drive_way, sizeof now->drive_way);
	}
}

static void
let_go (LrgHullComponent *self)
{
	guint i;

	for (i = 0; i < self->room_parts->len; i++)
		_lrg_hull_room_component_join (g_ptr_array_index (self->room_parts, i), NULL, 0);
	for (i = 0; i < self->walls->len; i++)
		_lrg_hull_part_component_join (g_ptr_array_index (self->walls, i), NULL, 0);
	g_ptr_array_set_size (self->room_parts, 0);
	g_ptr_array_set_size (self->walls, 0);
	g_array_set_size (self->valves, 0);
}

/* FALSE when there is something saved that is not of this hull. */
static gboolean
build (LrgHullComponent *self)
{
	LrgEntity3D      *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgWorld3D       *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	g_autoptr(LrgHull) old = NULL;
	Found             found;
	gfloat            home[16];
	guint             bottles[8];
	guint             n_bottles = 0;
	BondBooks         before;
	gdouble           owed = 0.0;
	gboolean          fits = TRUE;
	guint             i;
	guint             k;

	if (entity == NULL || world == NULL)
		return TRUE;
	self->stale = FALSE;
	memset (&before, 0, sizeof before);
	add_books (&before, self);
	let_go (self);
	old = g_steal_pointer (&self->hull);
	if (old != NULL)
		g_clear_signal_handler (&self->told, old);
	self->hull = lrg_hull_new ();
	g_object_set (self->hull, "creep", (gdouble) self->creep, "noise", (gdouble) self->noise, "fatigue", self->fatigue,
	              "fatigue-rate", (gdouble) self->fatigue_rate, "seed", self->seed, "clearance", (gdouble) self->clearance, NULL);
	if (old != NULL)
		lrg_hull_set_sea (self->hull, lrg_hull_get_sea (old));
	lrg_math3d_identity (home);
	lrg_hull_set_pose (self->hull, NULL, self->surface);

	found.rooms = g_ptr_array_new ();
	found.walls = g_ptr_array_new ();
	look_below (entity, &found);
	for (i = 0; i < found.rooms->len; i++)
	{
		LrgHullRoomComponent *room = g_ptr_array_index (found.rooms, i);
		HullRoomPlan          plan;
		LrgAirSample          air;
		gfloat                m[16];
		guint                 number = 0;

		if (!_lrg_hull_room_component_plan (room, &plan))
			continue;
		if (_lrg_hull_entity_place (lrg_component_get_entity (LRG_COMPONENT (room)), entity, m))
		{
			lrg_air_sample_init_standard (&air, plan.pressure, plan.temperature, plan.kind == LRG_HULL_ROOM_BOTTLE ? 0.0 : 0.5);
			if (plan.shape == NULL)
				number = lrg_hull_add_bottle (self->hull, name_of (room), m + 12, plan.volume, &air);
			else
				number = lrg_hull_add_room (self->hull, name_of (room), plan.shape, m, &air, plan.water);
		}
		if (number == 0)
			g_warning ("hull3d: \"%s\" is no room", name_of (room));
		else
		{
			const Valves none = { 0, { 0 }, 0, 0, 0, { 0.0, 0.0, 0.0 } };

			g_ptr_array_add (self->room_parts, g_object_ref (room));
			g_array_append_val (self->valves, none);
			_lrg_hull_room_component_join (room, self, number);
			if (plan.shape == NULL && n_bottles < G_N_ELEMENTS (bottles))
				bottles[n_bottles++] = number;
		}
		g_clear_object (&plan.shape);
	}
	/* plumbing, once all bottles are there */
	for (i = 0; i < self->room_parts->len; i++)
	{
		LrgHullRoomComponent *room = g_ptr_array_index (self->room_parts, i);
		Valves               *v = &g_array_index (self->valves, Valves, i);
		HullRoomPlan          plan;
		gfloat                m[16];
		gfloat                low[3];
		gfloat                high[3];

		if (!_lrg_hull_room_component_plan (room, &plan) || plan.shape == NULL
		    || !_lrg_hull_entity_place (lrg_component_get_entity (LRG_COMPONENT (room)), entity, m))
		{
			g_clear_object (&plan.shape);
			continue;
		}
		ends_of (&plan, m, low, high);
		if (plan.port > 0.0)
			lrg_hull_set_opening (self->hull, lrg_hull_add_opening (self->hull, "port", i + 1u, LRG_HULL_SEA, low, plan.port, 0.0), 1.0);
		if (plan.kind == LRG_HULL_ROOM_TANK && plan.vent > 0.0)
			v->vent = lrg_hull_add_opening (self->hull, "vent", i + 1u, LRG_HULL_SEA, high, plan.vent, 0.0);
		for (k = 0; k < n_bottles && plan.kind == LRG_HULL_ROOM_TANK && plan.valve > 0.0; k++)
			v->blow[v->n_blow++] = lrg_hull_add_opening (self->hull, "blow", bottles[k], i + 1u, high, plan.valve, 0.0);
		if (plan.pump_rate > 0.0)
		{
			v->out = lrg_hull_add_pump (self->hull, "out", i + 1u, LRG_HULL_SEA, low, plan.pump_rate, plan.pump_pressure, FALSE);
			v->in = lrg_hull_add_pump (self->hull, "in", LRG_HULL_SEA, i + 1u, low, plan.pump_rate, plan.pump_pressure, FALSE);
		}
		steer (self, i + 1u, plan.flood, plan.blow, plan.pump);
		g_clear_object (&plan.shape);
	}
	for (i = 0; i < found.walls->len; i++)
	{
		LrgHullPartComponent *part = g_ptr_array_index (found.walls, i);
		HullPartPlan          plan;
		gfloat                m[16];
		guint                 from;
		guint                 to;
		guint                 number;

		if (!_lrg_hull_part_component_plan (part, &plan) || !_lrg_hull_part_component_place (part, entity, m))
			continue;
		/* by hand first, the part's and the hull's, then what it is made of */
		if (self->material_given)
			plan.made = FALSE;
		if (!plan.own_material && !plan.made && !lrg_hull_material_init_preset (&plan.wall.material, self->material))
			g_warning ("hull3d: there is no material \"%s\"; it is mild steel now", self->material);
		if (!plan.own_thickness)
			plan.wall.thickness = plan.made && plan.made_thickness > 0.0 && !self->thickness_given ? plan.made_thickness : self->thickness;
		if (!plan.own_ribs)
			_lrg_hull_component_get_ribs (self, &plan.wall);
		if (plan.wall.shape == LRG_HULL_PLATE || plan.wall.shape == LRG_HULL_DISC)
		{
			from = room_beside (self->hull, m, -1.0f, (gfloat) plan.wall.thickness);
			to = room_beside (self->hull, m, 1.0f, (gfloat) plan.wall.thickness);
		}
		else
		{
			from = LRG_HULL_SEA;
			to = lrg_hull_sample (self->hull, m + 12, NULL, NULL);
		}
		if (plan.from != NULL)
			from = room_called (self->hull, plan.from);
		if (plan.to != NULL)
			to = room_called (self->hull, plan.to);
		if (from == to)
		{
			g_warning ("hull3d: \"%s\" has the same on both sides; it bears nothing", name_of (part));
			continue;
		}
		number = lrg_hull_add_part (self->hull, name_of (part), &plan.wall, m, from, to, plan.holds);
		if (number == 0)
		{
			g_warning ("hull3d: \"%s\" is no wall", name_of (part));
			continue;
		}
		((HullPart *) g_ptr_array_index (self->hull->parts, number - 1u))->share = plan.half ? 0.5 : 1.0;
		lrg_hull_set_door (self->hull, number, plan.open);
		if (plan.broken)
			lrg_hull_damage (self->hull, number, 1.0);
		g_ptr_array_add (self->walls, g_object_ref (part));
		_lrg_hull_part_component_join (part, self, number);
	}
	g_ptr_array_unref (found.rooms);
	g_ptr_array_unref (found.walls);
	if (old != NULL)
	{
		inherit (old, self->hull);
		/* what is still to be told to the sea and the air outside */
		owed = old->sea_water - self->taken;
		memcpy (self->hull->breaths, old->breaths, sizeof self->hull->breaths);
	}
	self->taken = self->hull->sea_water - owed;
	self->told = g_signal_connect (self->hull, "event", G_CALLBACK (on_event), self);
	_lrg_hull_set_told (self->hull, _lrg_air_net_is_guest (world));
	if (self->saved != NULL)
	{
		fits = _lrg_hull_load (self->hull, self->saved);
		if (fits)
			self->taken = self->hull->sea_water;
		else
			g_warning ("hull3d: what was saved is of another hull");
		g_clear_pointer (&self->saved, g_bytes_unref);
	}
	if (old != NULL)
		carry_books (self, &before);
	if (self->room_parts->len == 0 && !self->warned)
	{
		self->warned = TRUE;
		g_warning ("hull3d: \"%s\" has no hull-room3d below it", lrg_entity3d_get_name (entity) != NULL ? lrg_entity3d_get_name (entity) : "");
	}
	return fits;
}

/* ==========================================================================
 * Sound
 * ========================================================================== */

static void
shelf_unref (Shelf *shelf)
{
	if (!g_atomic_int_dec_and_test (&shelf->refs))
		return;
	g_async_queue_unref (shelf->queue);
	g_free (shelf);
}

static void
job_free (SoundJob *job)
{
	g_free (job->samples);
	shelf_unref (job->shelf);
	g_free (job);
}

static void
clear_shelf (Shelf *shelf)
{
	SoundJob *job;

	while ((job = g_async_queue_try_pop (shelf->queue)) != NULL)
		job_free (job);
}

/* Passes samples through octave gains; it gets as much longer as the filter is. */
static gfloat *
filter (const gfloat *in,
        guint         n,
        const gfloat *gains,
        guint        *out_n)
{
	gdouble mag[LRG_SYNTH_FIR / 2 + 1];
	gdouble fir[LRG_SYNTH_FIR];
	gfloat  taps[LRG_SYNTH_FIR];
	gfloat *out = g_new0 (gfloat, n + LRG_SYNTH_FIR);
	guint   i;
	guint   k;

	for (i = 0; i <= LRG_SYNTH_FIR / 2; i++)
	{
		const gdouble f = MAX ((gdouble) i / LRG_SYNTH_FIR * LRG_SYNTH_RATE, 20.0);
		const gdouble band = CLAMP (log2 (f / 62.5), 0.0, 7.0);
		const guint   low = MIN ((guint) band, 6u);

		mag[i] = exp ((1.0 - (band - low)) * log (MAX (gains[low], 1e-6f)) + (band - low) * log (MAX (gains[low + 1u], 1e-6f)));
	}
	lrg_synth_minimum_phase (mag, 0.0, fir);
	for (i = 0; i < LRG_SYNTH_FIR; i++)
		taps[i] = (gfloat) fir[i];
	for (i = 0; i < n; i++)
	{
		const gfloat x = in[i];

		if (x == 0.0f)
			continue;
		for (k = 0; k < LRG_SYNTH_FIR; k++)
			out[i + k] += x * taps[k];
	}
	*out_n = n + LRG_SYNTH_FIR;
	return out;
}

static void
make_sound (gpointer data,
            gpointer unused)
{
	SoundJob *job = data;
	Shelf    *shelf = job->shelf;
	guint     i;

	g_atomic_int_inc (&shelf->refs);
	if (!g_atomic_int_get (&shelf->gone))
	{
		if (job->what == 0)
			job->samples = lrg_hull_wall_make_sound (&job->wall, job->event.kind, job->event.energy, job->event.load, job->density,
			                                         job->sound_speed, job->event.seed, &job->n);
		else if (job->what == 1)
			job->samples = lrg_implosion_synthesize (&job->hollow, LRG_AIR_PULSE_RATE, &job->n);
		else
		{
			job->samples = lrg_hull_jet_make_noise (&job->jet, 1.5 * HISS, job->event.seed, &job->n);
			/* pieces that fade into each other */
			for (i = 0; i < job->n; i++)
			{
				const gdouble t = (gdouble) i / LRG_AIR_PULSE_RATE / (0.5 * HISS);

				job->samples[i] *= (gfloat) sqrt (CLAMP (MIN (t, 3.0 - t), 0.0, 1.0));
			}
		}
		if (job->samples != NULL && job->filtered)
		{
			gfloat *through = filter (job->samples, job->n, job->gains, &job->n);

			g_free (job->samples);
			job->samples = through;
		}
		for (i = 0; i < job->n && job->loud != 1.0; i++)
			job->samples[i] = (gfloat) (job->samples[i] * job->loud);
	}
	/* whoever sees that the hull is gone after this takes it away again */
	g_async_queue_push (shelf->queue, job);
	if (g_atomic_int_get (&shelf->gone))
		clear_shelf (shelf);
	shelf_unref (shelf);
}

static void
emit_job (LrgHullComponent *self,
          SoundJob         *job)
{
	LrgWorld3D *world = lrg_component_get_world3d (LRG_COMPONENT (self));

	if (job->samples != NULL && job->n > 0 && world != NULL)
	{
		g_autoptr(LrgAirPulse) pulse = lrg_air_pulse_new (job->what == 1 ? LRG_AIR_PULSE_BLAST : LRG_AIR_PULSE_OTHER, job->samples, job->n,
		                                                  job->at, MAX (job->time, lrg_world3d_get_fixed_time (world)));

		lrg_air_sound_bus_emit (lrg_air_sound_bus_get (world), pulse);
	}
	job_free (job);
}

static void
take_sounds (LrgHullComponent *self)
{
	SoundJob *job;

	while ((job = g_async_queue_try_pop (self->shelf->queue)) != NULL)
	{
		self->waiting--;
		emit_job (self, job);
	}
}

static gboolean
find_ears (LrgWorld3D *world,
           gfloat     *out)
{
	LrgAirSoundComponent *sound = lrg_air_sound_component_find (world);
	LrgEntity3D          *entity;

	if (sound != NULL && _lrg_air_sound_component_get_head (sound, out))
		return TRUE;
	if (lrg_air_sound_bus_get_listener (lrg_air_sound_bus_get (world), out))
		return TRUE;
	entity = lrg_world3d_get_audio_listener (world);
	if (entity == NULL)
		return FALSE;
	lrg_entity3d_get_world_position (entity, out);
	return TRUE;
}

/* Whether a point is in water, and in which room of the hull. */
static gboolean
is_wet (LrgHullComponent *self,
        const gfloat     *point,
        guint            *out_room)
{
	gboolean under;

	*out_room = lrg_hull_sample (self->hull, point, NULL, &under);
	return under;
}

/* The skin between a room and the sea that lets most through. */
static const HullPart *
skin_of (LrgHull *hull,
         guint    room)
{
	const HullPart *best = NULL;
	guint           i;

	for (i = 0; i < hull->parts->len; i++)
	{
		const HullPart *p = g_ptr_array_index (hull->parts, i);

		if ((p->from == LRG_HULL_SEA && p->to == room) || (p->to == LRG_HULL_SEA && p->from == room))
			if (best == NULL || p->wall.thickness * p->wall.material.density < best->wall.thickness * best->wall.material.density)
				best = p;
	}
	return best;
}

/* What walls do to a sound from one room to another, 0 for outside. */
static gboolean
get_between (LrgHullComponent *self,
             const guint      *room,
             const gboolean   *wet,
             gfloat           *out_gains)
{
	const gdouble z[2][2] = { { 1.204, 343.0 }, { 1027.0, 1490.0 } };      /* air, water */
	guint         i;
	guint         k;

	for (k = 0; k < 8; k++)
		out_gains[k] = 1.0f;
	if (room[0] == room[1])
		return FALSE;
	for (i = 0; i < 2; i++)
	{
		/* into it, or out of it: through one skin; from room to room through the
		 * bulkhead, or as through one */
		const guint     in = room[i];
		const HullPart *wall = NULL;
		const gdouble   density[2] = { z[wet[0] ? 1 : 0][0], z[wet[1] ? 1 : 0][0] };
		const gdouble   speed[2] = { z[wet[0] ? 1 : 0][1], z[wet[1] ? 1 : 0][1] };

		if (in == 0)
			continue;
		if (room[0] != 0 && room[1] != 0)
		{
			guint j;

			for (j = 0; j < self->hull->parts->len && wall == NULL; j++)
			{
				const HullPart *p = g_ptr_array_index (self->hull->parts, j);

				if ((p->from == room[0] && p->to == room[1]) || (p->from == room[1] && p->to == room[0]))
					wall = p;
			}
			/* an open or a torn one lets it through as it is */
			if (wall != NULL && (wall->broken || wall->open > 0.2))
				return TRUE;
			if (i == 1)
				break;
		}
		if (wall == NULL)
			wall = skin_of (self->hull, in);
		if (wall == NULL || wall->broken)
			continue;
		for (k = 0; k < 8; k++)
			out_gains[k] *= (gfloat) lrg_hull_wall_get_transmission (&wall->wall, 62.5 * (1u << k), density, speed);
	}
	return TRUE;
}

gboolean
lrg_hull_component_get_passage (LrgHullComponent *self,
                                const gfloat     *from,
                                const gfloat     *to,
                                gfloat           *out_gains)
{
	gboolean wet[2];
	guint    room[2];
	guint    k;

	g_return_val_if_fail (LRG_IS_HULL_COMPONENT (self) && from != NULL && to != NULL && out_gains != NULL, FALSE);
	if (self->hull == NULL)
	{
		for (k = 0; k < 8; k++)
			out_gains[k] = 1.0f;
		return FALSE;
	}
	wet[0] = is_wet (self, from, &room[0]);
	wet[1] = is_wet (self, to, &room[1]);
	return get_between (self, room, wet, out_gains);
}

/* From the sea to somebody in the hull. */
static gboolean
get_from_sea (LrgHullComponent *self,
              const gfloat     *ears,
              gfloat           *out_gains)
{
	gboolean wet[2] = { TRUE, FALSE };
	guint    room[2] = { 0, 0 };

	wet[1] = is_wet (self, ears, &room[1]);
	return get_between (self, room, wet, out_gains);
}

/* Puts a sound that comes through water where it is heard at the right time and as
 * loud: sound goes four times as fast there, and whoever plays it reckons with
 * air. */
static void
through_water (SoundJob     *job,
               const gfloat *ears)
{
	const gfloat near = (gfloat) (AIR_SPEED / 1490.0);
	guint        k;

	for (k = 0; k < 3; k++)
		job->at[k] = ears[k] + near * (job->at[k] - ears[k]);
	job->loud *= near;
}

/* The ears of a diver take in some 40 dB less of a pressure than in air.  Who plays
 * the sound knows that when there is a liquid3d, and reckons with a sound that has
 * come down from the air, which is twice as strong below; otherwise it is done
 * here. */
static void
dive (LrgWorld3D *world,
      SoundJob   *job)
{
	LrgAirSoundComponent *plays = lrg_air_sound_component_find (world);
	g_autoptr(LrgLiquid)  water = NULL;
	LrgLiquidHearing      hearing;
	guint                 k;

	if (plays != NULL && _lrg_air_sound_component_is_under (plays))
	{
		job->loud *= 0.5;
		return;
	}
	water = lrg_liquid_new_preset ("sea-water");
	lrg_liquid_get_hearing (water, TRUE, TRUE, &hearing);
	for (k = 0; k < 8; k++)
		job->gains[k] = (job->filtered ? job->gains[k] : 1.0f) * hearing.ear_gain[k];
	job->filtered = TRUE;
}

static void
start_job (LrgHullComponent *self,
           SoundJob         *job)
{
	static GMutex       lock;
	static GThreadPool *pool = NULL;

	job->shelf = self->shelf;
	g_atomic_int_inc (&self->shelf->refs);
	if (self->waiting >= MOST_JOBS)
	{
		job_free (job);
		return;
	}
	if (!self->background)
	{
		make_sound (job, NULL);
		self->waiting++;
		take_sounds (self);
		return;
	}
	g_mutex_lock (&lock);
	if (pool == NULL)
		pool = g_thread_pool_new (make_sound, NULL, 2, FALSE, NULL);
	g_mutex_unlock (&lock);
	self->waiting++;
	(void) g_thread_pool_push (pool, job, NULL);
}

/* What a listener gets of a sound at @at, which is already in job->at. */
static void
hear (LrgHullComponent *self,
      SoundJob         *job,
      const gfloat     *ears)
{
	guint          room;
	const gboolean wet = is_wet (self, ears, &room);

	if (wet)
	{
		job->density = 1027.0;
		job->sound_speed = 1490.0;
		dive (lrg_component_get_world3d (LRG_COMPONENT (self)), job);
		through_water (job, ears);
	}
	else
	{
		job->density = 1.204;
		job->sound_speed = AIR_SPEED;
	}
}

static void
sound_of (LrgHullComponent   *self,
          LrgWorld3D         *world,
          const LrgHullEvent *event)
{
	const HullPart *part = event->part > 0 && event->part <= self->hull->parts->len
	                       ? g_ptr_array_index (self->hull->parts, event->part - 1u) : NULL;
	SoundJob       *job;
	gfloat          ears[3];

	if (!self->sound || part == NULL || event->kind == LRG_HULL_EVENT_LEAK || event->kind == LRG_HULL_EVENT_FLOODED || event->kind == LRG_HULL_EVENT_JAM || !find_ears (world, ears))
		return;
	job = g_new0 (SoundJob, 1);
	job->wall = part->wall;
	job->event = *event;
	/* a wall that tears rings with a little of what was in it */
	if (event->kind == LRG_HULL_EVENT_BURST || event->kind == LRG_HULL_EVENT_IMPLODE || event->kind == LRG_HULL_EVENT_CRACK
	    || event->kind == LRG_HULL_EVENT_DELAMINATE)
		job->event.energy = 0.01 * event->energy;
	job->loud = 1.0;
	job->time = lrg_world3d_get_fixed_time (world);
	_lrg_hull_to_world (self->hull, event->position, job->at);
	hear (self, job, ears);
	/* in another room it comes through steel and bulkheads */
	{
		guint room;
		(void) is_wet (self, ears, &room);
		if (room != event->room && room != 0)
			job->loud *= 0.3;
		/* in the open above the surface nothing is left of it */
		if (room == 0 && ears[1] > self->surface)
			job->loud *= 5e-4;
	}
	start_job (self, job);
}

/* The rush of the largest jets, piece by piece. */
static void
hiss (LrgHullComponent *self,
      LrgWorld3D       *world)
{
	g_autoptr(GArray) jets = NULL;
	gfloat            ears[3];
	guint             round;
	guint             room;

	if (!self->sound || self->time < self->hissed || !find_ears (world, ears))
		return;
	self->hissed = self->time + HISS;
	jets = lrg_hull_get_jets (self->hull);
	/* compressed air rushes through its valves as fast as sound */
	for (round = 0; round < self->hull->links->len; round++)
	{
		const HullLink *l = &g_array_index (self->hull->links, HullLink, round);
		LrgHullJet      air;

		if (!l->one_way || !(l->gas[0] > 0.0) || !(self->step > 0.0))
			continue;
		memset (&air, 0, sizeof air);
		air.room = (guint) (l->b + 1);
		_lrg_hull_to_world (self->hull, l->at, air.position);
		air.area = (gfloat) l->area;
		air.speed = 330.0f;
		air.rate = (gfloat) (l->gas[0] / self->step);
		air.force = air.rate * air.speed;
		g_array_append_val (jets, air);
	}
	(void) is_wet (self, ears, &room);
	for (round = 0; round < MOST_HISSES; round++)
	{
		LrgHullJet *best = NULL;
		SoundJob   *job;
		guint       i;

		for (i = 0; i < jets->len; i++)
		{
			LrgHullJet *jet = &g_array_index (jets, LrgHullJet, i);

			if (jet->room > 0 && !jet->under && jet->force > 0.0f && (best == NULL || jet->force * jet->speed > best->force * best->speed))
				best = jet;
		}
		/* a tenth of a watt is no more than a tap */
		if (best == NULL || best->force * best->speed < 0.1f)
			break;
		job = g_new0 (SoundJob, 1);
		job->what = 2;
		job->jet = *best;
		job->loud = room == best->room ? 1.0 : 0.05;
		job->time = lrg_world3d_get_fixed_time (world);
		job->event.seed = (guint64) (self->time * 1000.0) * 31u + round;
		memcpy (job->at, best->position, sizeof job->at);
		hear (self, job, ears);
		start_job (self, job);
		best->force = 0.0f;
	}
}

/* ==========================================================================
 * Waves through the water
 * ========================================================================== */

void
_lrg_hull_component_blow (LrgHullComponent   *self,
                          const LrgHullEvent *event)
{
	LrgWorld3D       *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgSeaState       sea;
	Wave              wave;
	LrgImplosion      hollow;
	g_autofree gfloat *samples = NULL;
	SoundJob         *job;
	gfloat            ears[3];
	gfloat            at[3];
	guint             n;
	guint             i;

	_lrg_hull_to_world (self->hull, event->position, at);
	lrg_sea_column_sample (self->hull->sea, MAX (self->surface - at[1], 0.0), &sea);
	lrg_implosion_init (&hollow, event->volume, sea.pressure, event->gas);
	hollow.density = sea.density;
	hollow.sound_speed = sea.sound_speed;
	hollow.distance = MAX (2.0 * hollow.radius, 1.0);
	/* 4 kHz are enough for how hard it pushes */
	samples = lrg_implosion_synthesize (&hollow, 4000, &n);
	if (samples == NULL)
		return;
	memset (&wave, 0, sizeof wave);
	memcpy (wave.at, at, sizeof at);
	/* it begins when the walls meet */
	wave.time = self->time + (event->duration > 0.0 ? event->duration : hollow.collapse_time);
	wave.peak = hollow.peak;
	for (i = 0; i < n; i++)
		wave.impulse += MAX (samples[i], 0.0f) / 4000.0;
	wave.speed = sea.sound_speed;
	wave.radius = (gfloat) hollow.radius;
	wave.part = event->part;
	if (self->waves->len < 32u)
		g_array_append_val (self->waves, wave);

	if (!self->sound || !find_ears (world, ears))
		return;
	job = g_new0 (SoundJob, 1);
	job->what = 1;
	job->hollow = hollow;
	job->loud = 1.0;
	job->time = lrg_world3d_get_fixed_time (world) + MAX (event->duration - hollow.collapse_time, 0.0);
	/* what is left of the front where it is heard */
	job->hollow.distance = MAX (sqrt ((ears[0] - at[0]) * (ears[0] - at[0]) + (ears[1] - at[1]) * (ears[1] - at[1]) + (ears[2] - at[2]) * (ears[2] - at[2])),
	                            hollow.radius);
	job->event = *event;
	memcpy (job->at, at, sizeof at);
	{
		guint          room;
		const gboolean wet = is_wet (self, ears, &room);
		GPtrArray     *all = hulls_of (world);

		if (room != 0)
			job->filtered = get_from_sea (self, ears, job->gains);
		else if (!wet)
			job->loud *= 5e-4;
		/* somebody in another ship hears it through that one's skin */
		for (i = 0; i < all->len && room == 0; i++)
		{
			LrgHullComponent *other = g_ptr_array_index (all, i);

			if (other != self && other->hull != NULL && lrg_hull_sample (other->hull, ears, NULL, NULL) != 0)
			{
				job->filtered = get_from_sea (other, ears, job->gains);
				job->loud = 1.0;
				break;
			}
		}
		if (wet)
			dive (world, job);
		/* it starts where the water is: for one in the ship that folds, at once */
		through_water (job, ears);
	}
	start_job (self, job);
}

/* The front goes on and meets walls and bodies. */
static void
spread (LrgHullComponent *self,
        LrgWorld3D       *world)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);
	GPtrArray        *all = hulls_of (world);
	guint             w;

	for (w = self->waves->len; w > 0; w--)
	{
		Wave         *wave = &g_array_index (self->waves, Wave, w - 1u);
		const gdouble from = wave->reached;
		const gdouble to = (self->time - wave->time) * wave->speed;
		guint         h;
		guint         i;
		guint         k;

		if (to <= from)
			continue;
		wave->reached = to;
		for (h = 0; h < all->len; h++)
		{
			LrgHullComponent *other = g_ptr_array_index (all, h);

			if (other->hull == NULL)
				continue;
			for (i = 0; i < other->hull->parts->len; i++)
			{
				const HullPart *p = g_ptr_array_index (other->hull->parts, i);
				gfloat          at[3];
				gdouble         r = 0.0;
				gdouble         wet;

				if (p->broken || (other == self && i + 1u == wave->part))
					continue;
				_lrg_hull_to_world (other->hull, p->matrix + 12, at);
				for (k = 0; k < 3; k++)
					r += (at[k] - wave->at[k]) * (at[k] - wave->at[k]);
				r = MAX (sqrt (r), wave->radius);
				if (r < from || r >= to)
					continue;
				/* only what stands in water */
				(void) _lrg_hull_side_pressure (other->hull, (gint) p->from - 1, at[1], 0.1, &wet);
				if (wet < 0.5)
					(void) _lrg_hull_side_pressure (other->hull, (gint) p->to - 1, at[1], 0.1, &wet);
				if (wet > 0.5)
					lrg_hull_hit (other->hull, i + 1u, wave->peak / r, wave->impulse / r);
			}
		}
		if (physics != NULL)
		{
			g_autoptr(GArray) ids = lrg_dynamics_world_get_body_ids (physics);

			for (i = 0; i < ids->len; i++)
			{
				const guint         id = g_array_index (ids, guint, i);
				LrgDynamicsBodyKind kind;
				LrgLiquidSample     water;
				gfloat              lo[3];
				gfloat              hi[3];
				gfloat              push[3];
				gdouble             r = 0.0;
				gdouble             across;

				if (!lrg_dynamics_world_get_body_kind (physics, id, &kind, NULL) || kind != LRG_DYNAMICS_BODY_DYNAMIC || id == own_body (self)
				    || !lrg_dynamics_world_get_body_aabb (physics, id, lo, hi, NULL))
					continue;
				for (k = 0; k < 3; k++)
				{
					push[k] = 0.5f * (lo[k] + hi[k]) - wave->at[k];
					r += push[k] * push[k];
				}
				r = MAX (sqrt (r), wave->radius);
				if (!(r >= from && r < to) || self->floats == NULL)
					continue;
				for (k = 0; k < 3; k++)
					lo[k] = 0.5f * (lo[k] + hi[k]);
				if (!_lrg_buoyancy_sample (self->floats->buoyancy, lo, &water) || lo[1] > water.surface)
					continue;
				/* A wave much longer than the thing presses on all sides of it, and
				 * what is left is that of the water that swings along: three halves of
				 * what the water in its place would get. */
				across = pow (MAX (lrg_physics_shape_get_volume (lrg_dynamics_world_get_shape (physics, id)), 0.0f), 1.0 / 3.0);
				for (k = 0; k < 3; k++)
					push[k] = (gfloat) (push[k] / r * 1.5 * wave->impulse / r * across * across * MIN (across / r, 1.0));
				(void) lrg_dynamics_world_apply_impulse (physics, id, push, NULL, NULL);
			}
		}
		if (to > 1000.0)
			g_array_remove_index_fast (self->waves, w - 1u);
	}
}

/* ==========================================================================
 * A step
 * ========================================================================== */

static void
on_event (LrgHull          *hull,
          LrgHullEvent     *event,
          LrgHullComponent *self)
{
	LrgWorld3D *world = lrg_component_get_world3d (LRG_COMPONENT (self));

	(void) hull;
	if (world == NULL)
		return;
	if (event->kind == LRG_HULL_EVENT_IMPLODE)
	{
		const Cloud cloud = { event->part, self->time + event->duration };

		g_array_append_val (self->clouds, cloud);
		_lrg_hull_component_blow (self, event);
	}
	sound_of (self, world, event);
	if (event->kind >= LRG_HULL_EVENT_LEAK)
	{
		self->decided = TRUE;
		g_array_append_val (self->news, *event);
	}
	g_signal_emit (self, signal_event, 0, event);
}

/* What stands in a jet is pushed. */
static void
push_with_jets (LrgHullComponent *self,
                LrgWorld3D       *world,
                gdouble           dt)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);
	const guint       own = own_body (self);
	g_autoptr(GArray) jets = NULL;
	guint             i;
	guint             k;

	if (physics == NULL)
		return;
	jets = lrg_hull_get_jets (self->hull);
	for (i = 0; i < jets->len; i++)
	{
		const LrgHullJet   *jet = &g_array_index (jets, LrgHullJet, i);
		LrgRayHit           hit;
		LrgDynamicsBodyKind kind;
		gfloat              push[3];

		/* half a newton moves nothing that matters; under water it is spent soon */
		if (jet->room == 0 || jet->force < 0.5f
		    || !lrg_dynamics_world_raycast (physics, jet->position, jet->direction, jet->under ? 0.5f : 12.0f, G_MAXUINT32, own, &hit)
		    || !lrg_dynamics_world_get_body_kind (physics, hit.body, &kind, NULL) || kind != LRG_DYNAMICS_BODY_DYNAMIC)
			continue;
		for (k = 0; k < 3; k++)
			push[k] = (gfloat) (jet->direction[k] * MIN (jet->force, 1e6f) * dt);
		(void) lrg_dynamics_world_apply_impulse (physics, hit.body, push, hit.point, NULL);
	}
}

static LrgEntity3D *
make_look (LrgEntity3D *home,
           guint        which)
{
	static const struct
	{
		const gchar *name;
		gfloat       color[4];
		gfloat       roughness;
		gfloat       metallic;
	} looks[N_LOOKS] = {
		{ "Water in the hull", { 0.05f, 0.13f, 0.14f, 0.78f }, 0.05f, 0.0f },
		{ "Water that runs down", { 0.42f, 0.52f, 0.55f, 0.30f }, 0.04f, 0.0f },
		{ "Cracks", { 1.0f, 1.0f, 1.0f, 1.0f }, 0.45f, 0.0f },
		{ "Pieces", { 1.0f, 1.0f, 1.0f, 1.0f }, 0.55f, 0.0f }
	};
	g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new_with_name (looks[which].name);
	g_autoptr(LrgMeshRendererComponent) mesh = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	const gfloat                       *c = looks[which].color;

	g_object_set (mesh, "roughness", looks[which].roughness, "metallic", looks[which].metallic, "double-sided", TRUE, "cast-shadows", which == LOOK_PIECES, NULL);
	lrg_mesh_renderer_component_set_color (mesh, c[0], c[1], c[2], c[3]);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (mesh));
	/* to the air and its sound it is no wall */
	{
		g_autoptr(LrgAirSurfaceComponent) surface = lrg_air_surface_component_new (NULL);

		lrg_air_surface_component_set_solid (surface, FALSE);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (surface));
	}
	lrg_entity3d_set_visible (entity, FALSE);
	lrg_entity3d_add_child (home, entity);
	return g_object_ref (entity);
}

static void
show_mesh (LrgHullComponent *self,
           guint             which,
           LrgMeshData      *mesh,
           gfloat            smooth)
{
	const gboolean some = !lrg_mesh_data_is_empty (mesh);

	if (some && self->look[which] == NULL)
		self->look[which] = make_look (lrg_component_get_entity (LRG_COMPONENT (self)), which);
	if (some)
	{
		if (smooth > 0.0f)
			lrg_mesh_data_compute_normals (mesh, smooth);
		else
			_lrg_hull_smooth (mesh);
		lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (self->look[which], LRG_TYPE_MESH_RENDERER_COMPONENT)), mesh);
	}
	if (self->look[which] != NULL)
		lrg_entity3d_set_visible (self->look[which], some);
	lrg_mesh_data_free (mesh);
}

static void
show (LrgHullComponent *self)
{
	gdouble  sum = 0.0;
	gfloat   cracks = 0.0f;
	gboolean runs = FALSE;
	gboolean moves;
	guint    may = 1;
	guint    i;
	guint    k;

	/* One wall a step gets a new mesh, each in its turn, and two while a shell falls
	 * in: when all of a ship is lost at once some of it is seen a hundredth of a
	 * second late */
	for (i = 0; i < self->hull->parts->len; i++)
		if (((HullPart *) g_ptr_array_index (self->hull->parts, i))->folding)
			may = 2;
	for (i = 0; i < self->walls->len; i++)
	{
		const guint which = (self->turn + i) % self->walls->len;

		if (_lrg_hull_part_component_show (g_ptr_array_index (self->walls, which), self->hull, self->strain_scale, may > 0) && may > 0)
		{
			may--;
			self->turn = which + 1u;
		}
	}
	for (i = 0; i < self->clouds->len;)
	{
		const Cloud *cloud = &g_array_index (self->clouds, Cloud, i);

		if (self->time < cloud->when)
		{
			i++;
			continue;
		}
		if (self->draw && cloud->part > 0 && cloud->part <= self->hull->parts->len)
			_lrg_hull_spray_implode (self->spray, self->hull, g_ptr_array_index (self->hull->parts, cloud->part - 1u));
		g_array_remove_index_fast (self->clouds, i);
	}
	if (!self->draw)
		return;
	_lrg_hull_spray_step (self->spray, self->hull, (gfloat) self->step, TRUE);
	for (i = 0; i < self->hull->rooms->len; i++)
	{
		const HullRoom *room = g_ptr_array_index (self->hull->rooms, i);

		if (room->shape != NULL && room->water > 0.5)
			sum += (i + 1.0) * (room->level - self->hull->pose[13]) + self->hull->pose[1] * 7.0 + self->hull->pose[9] * 13.0 + 1.0;
	}
	for (i = 0; i < self->hull->parts->len; i++)
	{
		const HullPart *part = g_ptr_array_index (self->hull->parts, i);

		for (k = 0; k < HULL_CRACKS && !part->broken; k++)
			if (_lrg_hull_crack_length (&part->cracks[k]) > 0.0)
			{
				cracks += 1.0f + (gfloat) (_lrg_hull_crack_length (&part->cracks[k]) + 300.0 * _lrg_hull_crack_gap (part, &part->cracks[k]));
				runs = runs || _lrg_hull_crack_leaks (part, &part->cracks[k]);
			}
	}
	/* water that is beaten moves all the time, thirty times a second */
	self->wave += self->step;
	moves = self->wave > 1.0 / 31.0;
	if (moves)
		self->wave = 0.0;
	if (fabs (sum - self->drawn) > 5e-4 || (sum != 0.0 && runs && moves))
	{
		show_mesh (self, LOOK_WATER, _lrg_hull_make_water (self->hull, self->spray, self->time), 0.0f);
		self->drawn = sum;
	}
	if ((runs && moves) || (!runs && self->had_runs))
		show_mesh (self, LOOK_RUNS, _lrg_hull_make_runs (self->hull, self->time), 0.0f);
	self->had_runs = runs;
	if (fabsf (cracks - self->cracked) > 0.01f)
	{
		show_mesh (self, LOOK_CRACKS, _lrg_hull_make_cracks_mesh (self->hull, self->strain_scale), 0.0f);
		self->cracked = cracks;
	}
	if (_lrg_hull_spray_get_n_pieces (self->spray) > 0 || self->look[LOOK_PIECES] != NULL)
		show_mesh (self, LOOK_PIECES, _lrg_hull_spray_make_pieces (self->spray, self->hull), 0.0f);
}

/* What came in is missing outside, where the outside has an end: a liquid3d that
 * is no larger than a harbour or a tank. */
static void
take_from_sea (LrgHullComponent *self,
               LrgWorld3D       *world)
{
	const gdouble        owed = self->hull->sea_water - self->taken;
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	/* a litre at a time */
	if (fabs (owed) < 1.0)
		return;
	if (self->around != NULL)
	{
		self->taken += _lrg_hull_pass (self->around->hull, self->around_room, fabs (owed), NULL, 0.0, owed > 0.0) * owed;
		return;
	}
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_COMPONENT);
	for (i = 0; i < all->len; i++)
	{
		LrgLiquidFlow  *flow = lrg_liquid_component_get_flow (g_ptr_array_index (all, i));
		LrgLiquidSample s;
		gdouble         done;
		gfloat          at[3] = { self->hull->pose[12], self->hull->pose[13], self->hull->pose[14] };

		if (flow == NULL)
			continue;
		if (lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), at, &s) && s.surface > s.floor)
			at[1] = s.surface;
		else if (owed > 0.0)
			continue;
		else
			/* pumped out onto dry ground */
			s.density = lrg_liquid_flow_get_liquid (flow)->density;
		done = lrg_liquid_flow_add_volume (flow, at, 1.0f, (gfloat) (-owed / s.density), NULL);
		/* what a puddle has not is owed */
		self->taken -= done * s.density;
		if (done != 0.0 || owed > 0.0)
			return;
	}
	self->taken = self->hull->sea_water;
}

static void
lrg_hull_component_collect_render (LrgComponent  *component,
                                   LrgRenderList *list)
{
	LrgHullComponent *self = LRG_HULL_COMPONENT (component);

	if (self->hull != NULL && self->draw)
		_lrg_hull_spray_collect (self->spray, component, self->hull, list);
}

static void
take_pose (LrgHullComponent *self,
           LrgWorld3D       *world)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat       m[16];
	guint        j;
	guint        k;

	lrg_entity3d_get_world_matrix (entity, m);
	for (k = 0; k < 3; k++)
	{
		const gfloat length = sqrtf (m[4 * k] * m[4 * k] + m[4 * k + 1] * m[4 * k + 1] + m[4 * k + 2] * m[4 * k + 2]);

		if (!(length > 1e-9f && length < 1e9f) || !(fabsf (m[12 + k]) < 1e7f))
			return;
		for (j = 0; j < 3; j++)
			m[4 * k + j] /= length;
	}
	self->surface = find_surface (self, world, m + 12);
	lrg_hull_set_pose (self->hull, m, self->surface);
}

static void
lrg_hull_component_fixed_update (LrgComponent *component,
                                 gfloat        step)
{
	LrgHullComponent *self = LRG_HULL_COMPONENT (component);
	LrgWorld3D       *world = lrg_component_get_world3d (component);
	gboolean          guest;

	if (world == NULL || lrg_component_get_entity (component) == NULL || !(step > 0.0f))
		return;
	join_sea (self, world);
	if (self->hull == NULL || self->stale)
		(void) build (self);
	if (self->hull == NULL)
		return;
	self->time += step;
	take_pose (self, world);
	guest = _lrg_air_net_is_guest (world);
	_lrg_hull_set_told (self->hull, guest);
	if (guest)
	{
		GBytes      *state;
		LrgHullEvent event;

		while (_lrg_air_net_next_hull (world, lrg_component_get_entity (component), lrg_world3d_get_fixed_time (world) + step, &state, &event))
		{
			if (g_bytes_get_size (state) > 0)
				(void) lrg_hull_component_apply_state (self, state);
			g_bytes_unref (state);
			/* what was heard there is heard here; creaks are everybody's own */
			if (event.kind >= LRG_HULL_EVENT_LEAK)
				on_event (self->hull, &event, self);
		}
	}
	g_object_ref (self);
	lrg_hull_step (self->hull, step);
	self->step = step;
	/* who heard of it may have taken the ship away */
	world = lrg_component_get_world3d (component);
	if (world != NULL && self->hull != NULL)
	{
		self->around_room = room_around (world, self->hull->pose + 12, self, &self->around);
		spread (self, world);
		push_with_jets (self, world, step);
		take_sounds (self);
		hiss (self, world);
		take_from_sea (self, world);
		join_air (self, world);
		self->around = NULL;
		show (self);
		if (self->decided && !guest)
		{
			g_autoptr(GBytes) state = lrg_hull_component_make_state (self);
			g_autoptr(GBytes) none = g_bytes_new (NULL, 0);
			LrgHullEvent      quiet;
			guint             i;

			/* a valve that was turned is no event, but a state */
			memset (&quiet, 0, sizeof quiet);
			for (i = 0; state != NULL && i < MAX (self->news->len, 1u); i++)
				_lrg_air_net_tell_hull (world, lrg_component_get_entity (component), lrg_world3d_get_fixed_time (world),
				                        i + 1u >= self->news->len ? state : none,
				                        i < self->news->len ? &g_array_index (self->news, LrgHullEvent, i) : &quiet);
		}
		self->decided = FALSE;
		g_array_set_size (self->news, 0);
	}
	g_object_unref (self);
}

static void
lrg_hull_component_world_entered (LrgComponent *component,
                                  LrgWorld3D   *world)
{
	GPtrArray *all = hulls_of (world);

	if (!g_ptr_array_find (all, component, NULL))
		g_ptr_array_add (all, component);
	LRG_HULL_COMPONENT (component)->stale = TRUE;
}

static void
drop_looks (LrgHullComponent *self)
{
	guint i;

	for (i = 0; i < N_LOOKS; i++)
	{
		if (self->look[i] != NULL && lrg_entity3d_get_parent (self->look[i]) != NULL)
			lrg_entity3d_remove_child (lrg_entity3d_get_parent (self->look[i]), self->look[i]);
		g_clear_object (&self->look[i]);
	}
	self->drawn = 0.0;
	self->cracked = 0.0f;
}

static void
lrg_hull_component_world_exited (LrgComponent *component,
                                 LrgWorld3D   *world)
{
	LrgHullComponent *self = LRG_HULL_COMPONENT (component);

	leave_sea (self, world);
	let_go (self);
	g_array_set_size (self->waves, 0);
	self->stale = TRUE;
}

/* ==========================================================================
 * The object
 * ========================================================================== */

LrgHullComponent *
lrg_hull_component_new (void)
{
	return g_object_new (LRG_TYPE_HULL_COMPONENT, NULL);
}

LrgHullComponent *
lrg_hull_component_find (LrgWorld3D   *world,
                         const gfloat *point)
{
	LrgHullComponent *found;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	if (point == NULL)
		return hulls_of (world)->len > 0 ? g_ptr_array_index (hulls_of (world), 0) : NULL;
	(void) room_around (world, point, NULL, &found);
	return found;
}

gboolean
lrg_hull_component_prepare (LrgHullComponent *self)
{
	LrgWorld3D *world;

	g_return_val_if_fail (LRG_IS_HULL_COMPONENT (self), FALSE);
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	if (world == NULL || lrg_component_get_entity (LRG_COMPONENT (self)) == NULL)
		return FALSE;
	join_sea (self, world);
	if (self->hull == NULL || self->stale)
		(void) build (self);
	if (self->hull != NULL)
		take_pose (self, world);
	return self->hull != NULL && lrg_hull_get_n_rooms (self->hull) > 0;
}

void
lrg_hull_component_rebuild (LrgHullComponent *self)
{
	g_return_if_fail (LRG_IS_HULL_COMPONENT (self));
	self->stale = TRUE;
}

LrgHull *
lrg_hull_component_get_hull (LrgHullComponent *self)
{
	g_return_val_if_fail (LRG_IS_HULL_COMPONENT (self), NULL);
	return self->hull;
}

gboolean
lrg_hull_component_move_point (LrgHullComponent *self,
                               const gfloat     *point,
                               gfloat           *out)
{
	const HullPart *best = NULL;
	gfloat          nearest = 0.5f;
	gfloat          u = 0.0f;
	gfloat          v = 0.0f;
	HullBend        bend;
	gfloat          move[3];
	gfloat          rest[3];
	guint           i;
	guint           k;

	g_return_val_if_fail (LRG_IS_HULL_COMPONENT (self) && point != NULL && out != NULL, FALSE);
	memmove (out, point, 3 * sizeof (gfloat));
	for (i = 0; self->hull != NULL && i < self->hull->parts->len; i++)
	{
		const HullPart *part = g_ptr_array_index (self->hull->parts, i);
		gfloat          at[2];
		const gfloat    away = _lrg_hull_find_on (part, point, &at[0], &at[1]);

		if (away < nearest)
		{
			nearest = away;
			best = part;
			u = at[0];
			v = at[1];
		}
	}
	if (best == NULL)
		return FALSE;
	_lrg_hull_bend_init (&bend, best, self->strain_scale, best->share < 0.75);
	_lrg_hull_bend_at (&bend, u, v, move);
	/* less what it was never round by */
	bend.in = bend.ring = bend.shorter = bend.dent = bend.fold = 0.0f;
	memset (bend.shift, 0, sizeof bend.shift);
	bend.oval = best->wall.shape != LRG_HULL_CYLINDER || best->broken ? 0.0f
	            : (gfloat) (best->wall.out_of_round > 0.0 ? best->wall.out_of_round : 0.005 * best->wall.radius / MAX (best->wall.quality, 0.1));
	_lrg_hull_bend_at (&bend, u, v, rest);
	for (k = 0; k < 3; k++)
	{
		const gfloat *m = best->matrix;

		out[k] = point[k] + m[k] * (move[0] - rest[0]) + m[4 + k] * (move[1] - rest[1]) + m[8 + k] * (move[2] - rest[2]);
	}
	return TRUE;
}

GBytes *
lrg_hull_component_make_state (LrgHullComponent *self)
{
	g_return_val_if_fail (LRG_IS_HULL_COMPONENT (self), NULL);
	return self->hull != NULL ? _lrg_hull_save (self->hull) : NULL;
}

gboolean
lrg_hull_component_apply_state (LrgHullComponent *self,
                                GBytes           *state)
{
	BondBooks before;

	g_return_val_if_fail (LRG_IS_HULL_COMPONENT (self) && state != NULL, FALSE);
	if (self->hull == NULL || self->stale)
	{
		/* once it is made */
		g_clear_pointer (&self->saved, g_bytes_unref);
		self->saved = g_bytes_ref (state);
		if (lrg_component_get_world3d (LRG_COMPONENT (self)) == NULL)
			return TRUE;
		return build (self);
	}
	memset (&before, 0, sizeof before);
	add_books (&before, self);
	if (!_lrg_hull_load (self->hull, state))
		return FALSE;
	/* the water and the air around it have been saved with what was missing there */
	self->taken = self->hull->sea_water;
	carry_books (self, &before);
	return TRUE;
}

static void
lrg_hull_component_dispose (GObject *object)
{
	LrgHullComponent *self = LRG_HULL_COMPONENT (object);

	leave_sea (self, NULL);
	let_go (self);
	drop_looks (self);
	if (self->hull != NULL)
		g_clear_signal_handler (&self->told, self->hull);
	g_clear_object (&self->hull);
	g_clear_pointer (&self->saved, g_bytes_unref);
	G_OBJECT_CLASS (lrg_hull_component_parent_class)->dispose (object);
}

static void
lrg_hull_component_finalize (GObject *object)
{
	LrgHullComponent *self = LRG_HULL_COMPONENT (object);

	g_atomic_int_set (&self->shelf->gone, 1);
	clear_shelf (self->shelf);
	shelf_unref (self->shelf);
	g_ptr_array_unref (self->room_parts);
	g_ptr_array_unref (self->walls);
	g_array_unref (self->valves);
	g_array_unref (self->waves);
	g_array_unref (self->news);
	g_array_unref (self->clouds);
	_lrg_hull_spray_free (self->spray);
	g_free (self->material);
	g_weak_ref_clear (&LRG_HULL_COMPONENT (object)->air);
	G_OBJECT_CLASS (lrg_hull_component_parent_class)->finalize (object);
}

static void
lrg_hull_component_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgHullComponent *self = LRG_HULL_COMPONENT (object);
	gdouble           most = 0.0;
	guint             i;

	switch (prop_id)
	{
	case PROP_MATERIAL:      g_value_set_string (value, self->material); break;
	case PROP_THICKNESS:     g_value_set_float (value, self->thickness); break;
	case PROP_SPACING:       g_value_set_float (value, self->spacing); break;
	case PROP_RIB_HEIGHT:    g_value_set_float (value, self->rib_height); break;
	case PROP_RIB_THICKNESS: g_value_set_float (value, self->rib_thickness); break;
	case PROP_CREEP:         g_value_set_float (value, self->creep); break;
	case PROP_NOISE:         g_value_set_float (value, self->noise); break;
	case PROP_FATIGUE:       g_value_set_boolean (value, self->fatigue); break;
	case PROP_FATIGUE_RATE:  g_value_set_float (value, self->fatigue_rate); break;
	case PROP_SEED:          g_value_set_uint (value, self->seed); break;
	case PROP_SOUND:         g_value_set_boolean (value, self->sound); break;
	case PROP_DRAW:          g_value_set_boolean (value, self->draw); break;
	case PROP_BACKGROUND:    g_value_set_boolean (value, self->background); break;
	case PROP_STRAIN_SCALE:  g_value_set_float (value, self->strain_scale); break;
	case PROP_CLEARANCE:     g_value_set_float (value, self->clearance); break;
	case PROP_DEPTH:
		g_value_set_float (value, self->hull != NULL ? (gfloat) (self->surface - self->hull->pose[13]) : 0.0f);
		break;
	case PROP_LOAD:
		for (i = 0; self->hull != NULL && i < self->hull->parts->len; i++)
			most = MAX (most, ((HullPart *) g_ptr_array_index (self->hull->parts, i))->load);
		g_value_set_float (value, (gfloat) most);
		break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_hull_component_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgHullComponent *self = LRG_HULL_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && isnan (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_MATERIAL:
		g_free (self->material);
		self->material = g_value_dup_string (value);
		self->material_given = self->material != NULL && *self->material != '\0';
		break;
	case PROP_THICKNESS:
		self->thickness = g_value_get_float (value);
		self->thickness_given = TRUE;
		break;
	case PROP_SPACING:       self->spacing = g_value_get_float (value); break;
	case PROP_RIB_HEIGHT:    self->rib_height = g_value_get_float (value); break;
	case PROP_RIB_THICKNESS: self->rib_thickness = g_value_get_float (value); break;
	case PROP_CREEP:         self->creep = g_value_get_float (value); break;
	case PROP_NOISE:         self->noise = g_value_get_float (value); break;
	case PROP_FATIGUE:       self->fatigue = g_value_get_boolean (value); break;
	case PROP_FATIGUE_RATE:  self->fatigue_rate = g_value_get_float (value); break;
	case PROP_SEED:          self->seed = g_value_get_uint (value); break;
	case PROP_SOUND:         self->sound = g_value_get_boolean (value); return;
	case PROP_BACKGROUND:    self->background = g_value_get_boolean (value); return;
	case PROP_STRAIN_SCALE:  self->strain_scale = g_value_get_float (value); return;
	case PROP_CLEARANCE:
		self->clearance = g_value_get_float (value);
		if (self->hull != NULL)
			g_object_set (self->hull, "clearance", (gdouble) self->clearance, NULL);
		return;
	case PROP_DRAW:
		self->draw = g_value_get_boolean (value);
		if (!self->draw)
			drop_looks (self);
		return;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	self->stale = TRUE;
}

static void
lrg_hull_component_class_init (LrgHullComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_hull_component_dispose;
	object_class->finalize = lrg_hull_component_finalize;
	object_class->get_property = lrg_hull_component_get_property;
	object_class->set_property = lrg_hull_component_set_property;
	component_class->fixed_update = lrg_hull_component_fixed_update;
	component_class->collect_render = lrg_hull_component_collect_render;
	component_class->world_entered = lrg_hull_component_world_entered;
	component_class->world_exited = lrg_hull_component_world_exited;

	/**
	 * LrgHullComponent:material:
	 *
	 * A preset of #LrgHullMaterial for walls that name none.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "Preset of its walls", "mild-steel", flags);

	/**
	 * LrgHullComponent:thickness:
	 *
	 * Metres, for walls that say nothing.
	 *
	 * Since: 0.36
	 */
	properties[PROP_THICKNESS] = g_param_spec_float ("thickness", NULL, "Metres of its walls", 1e-5f, 10.0f, 0.01f, flags);

	/**
	 * LrgHullComponent:spacing:
	 *
	 * Metres between the frames of its cylinders, 0 for none.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SPACING] = g_param_spec_float ("spacing", NULL, "Metres between frames", 0.0f, 1000.0f, 0.5f, flags);

	/**
	 * LrgHullComponent:rib-height:
	 *
	 * Metres of a frame away from the skin.
	 *
	 * Since: 0.36
	 */
	properties[PROP_RIB_HEIGHT] = g_param_spec_float ("rib-height", NULL, "Metres of a frame", 0.0f, 100.0f, 0.08f, flags);

	/**
	 * LrgHullComponent:rib-thickness:
	 *
	 * Metres of a frame along the skin.
	 *
	 * Since: 0.36
	 */
	properties[PROP_RIB_THICKNESS] = g_param_spec_float ("rib-thickness", NULL, "Metres of a frame along the skin", 0.0f, 10.0f, 0.01f, flags);

	/**
	 * LrgHullComponent:creep:
	 *
	 * How fast it gives in near its limit, see #LrgHull:creep.
	 *
	 * Since: 0.36
	 */
	properties[PROP_CREEP] = g_param_spec_float ("creep", NULL, "Speed of slow failure", 0.0f, 1000.0f, 1.0f, flags);

	/**
	 * LrgHullComponent:noise:
	 *
	 * How often it creaks, see #LrgHull:noise.
	 *
	 * Since: 0.36
	 */
	properties[PROP_NOISE] = g_param_spec_float ("noise", NULL, "Creaks, 1 for the usual number", 0.0f, 100.0f, 1.0f, flags);

	/**
	 * LrgHullComponent:fatigue:
	 *
	 * Whether dives add up.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FATIGUE] = g_param_spec_boolean ("fatigue", NULL, "Whether dives add up", FALSE, flags);

	/**
	 * LrgHullComponent:fatigue-rate:
	 *
	 * For how many dives one counts.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FATIGUE_RATE] = g_param_spec_float ("fatigue-rate", NULL, "Dives that one counts for", 0.0f, 1e9f, 1.0f, flags);

	/**
	 * LrgHullComponent:seed:
	 *
	 * Which welds crack first, and when it creaks.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SEED] = g_param_spec_uint ("seed", NULL, "For what is random", 0, G_MAXUINT, 1, flags);

	/**
	 * LrgHullComponent:sound:
	 *
	 * Whether it is heard, on the #LrgAirSoundBus of the level.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SOUND] = g_param_spec_boolean ("sound", NULL, "Whether it is heard", TRUE, flags);

	/**
	 * LrgHullComponent:draw:
	 *
	 * Whether water in its rooms, jets, mist, cracks, bubbles and pieces are
	 * drawn.
	 *
	 * Since: 0.36
	 */
	properties[PROP_DRAW] = g_param_spec_boolean ("draw", NULL, "Whether its water is drawn", TRUE, flags);

	/**
	 * LrgHullComponent:background:
	 *
	 * Whether threads make its sounds, which are then some hundredths of a
	 * second late.  Off for films that have to come out the same each time.
	 *
	 * Since: 0.36
	 */
	properties[PROP_BACKGROUND] = g_param_spec_boolean ("background", NULL, "Whether threads make its sounds", TRUE, flags);

	/**
	 * LrgHullComponent:strain-scale:
	 *
	 * How much larger than it is the elastic way of walls is drawn: it is
	 * millimetres.
	 *
	 * Since: 0.36
	 */
	properties[PROP_STRAIN_SCALE] = g_param_spec_float ("strain-scale", NULL, "Drawn strain over real strain", 0.0f, 1000.0f, 1.0f, flags);

	/**
	 * LrgHullComponent:clearance:
	 *
	 * Metres round doors and hatches before they jam, see #LrgHull:clearance.
	 *
	 * Since: 0.36
	 */
	properties[PROP_CLEARANCE] = g_param_spec_float ("clearance", NULL, "Metres round doors before they jam", 0.0f, 1e6f, 0.006f, flags);

	/**
	 * LrgHullComponent:depth:
	 *
	 * Metres of its entity below the surface.
	 *
	 * Since: 0.36
	 */
	properties[PROP_DEPTH] = g_param_spec_float ("depth", NULL, "Metres below the surface", -G_MAXFLOAT, G_MAXFLOAT, 0.0f,
	                                             G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgHullComponent:load:
	 *
	 * What its weakest wall bears, 0 to 1.
	 *
	 * Since: 0.36
	 */
	properties[PROP_LOAD] = g_param_spec_float ("load", NULL, "Largest load of a wall", 0.0f, G_MAXFLOAT, 0.0f,
	                                            G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgHullComponent::event:
	 * @self: the hull
	 * @event: what happened, its position in the space of the hull
	 *
	 * It creaks, leaks, bursts or folds up.
	 *
	 * Since: 0.36
	 */
	signal_event = g_signal_new ("event", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                             G_TYPE_NONE, 1, LRG_TYPE_HULL_EVENT | G_SIGNAL_TYPE_STATIC_SCOPE);
}

static void
lrg_hull_component_init (LrgHullComponent *self)
{
	g_weak_ref_init (&self->air, NULL);
	self->material = g_strdup ("mild-steel");
	self->thickness = 0.01f;
	self->spacing = 0.5f;
	self->rib_height = 0.08f;
	self->rib_thickness = 0.01f;
	self->creep = self->noise = self->fatigue_rate = self->strain_scale = 1.0f;
	self->clearance = 0.006f;
	self->seed = 1;
	self->sound = self->draw = self->background = self->stale = TRUE;
	self->room_parts = g_ptr_array_new_with_free_func (g_object_unref);
	self->walls = g_ptr_array_new_with_free_func (g_object_unref);
	self->valves = g_array_new (FALSE, TRUE, sizeof (Valves));
	self->waves = g_array_new (FALSE, TRUE, sizeof (Wave));
	self->news = g_array_new (FALSE, TRUE, sizeof (LrgHullEvent));
	self->clouds = g_array_new (FALSE, TRUE, sizeof (Cloud));
	self->spray = _lrg_hull_spray_new ();
	self->shelf = g_new0 (Shelf, 1);
	self->shelf->refs = 1;
	self->shelf->queue = g_async_queue_new ();
}
