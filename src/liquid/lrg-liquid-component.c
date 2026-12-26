/* lrg-liquid-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidComponent: grid, flow, buoyancy and surface, wired to a world.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <rlgl.h>

#include "lrg-liquid-component.h"
#include "lrg-liquid-renderer.h"
#include "lrg-liquid-component-private.h"
#include "../graphics/lrg-water-surface-private.h"
#include "lrg-liquid-air-private.h"
#include "lrg-liquid-flow-private.h"
#include "lrg-liquid-private.h"
#include "../air/lrg-air-grid-private.h"
#include "../graphics/lrg-light-set.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../world3d/components/lrg-water-component.h"
#include "../voxel/lrg-voxel-components.h"
#include "../save/lrg-saveable.h"
#include "../save/lrg-save-context.h"

/* ==========================================================================
 * LrgLiquidSourceComponent
 * ========================================================================== */

struct _LrgLiquidSourceComponent
{
	LrgComponent parent_instance;

	gfloat   rate;
	gfloat   radius;
	gfloat   velocity[3];
	gfloat   volume;
	gfloat   fill;
	gboolean jet;
	gchar   *liquid;
	gfloat   temperature;
	gchar   *matter;
	gfloat   matter_rate;
	gfloat   heat;
};

G_DEFINE_FINAL_TYPE (LrgLiquidSourceComponent, lrg_liquid_source_component, LRG_TYPE_COMPONENT)

enum
{
	SOURCE_0,
	SOURCE_RATE,
	SOURCE_RADIUS,
	SOURCE_VELOCITY_X,
	SOURCE_VELOCITY_Y,
	SOURCE_VELOCITY_Z,
	SOURCE_VOLUME,
	SOURCE_FILL,
	SOURCE_JET,
	SOURCE_LIQUID,
	SOURCE_TEMPERATURE,
	SOURCE_MATTER,
	SOURCE_MATTER_RATE,
	SOURCE_HEAT,
	N_SOURCE_PROPS
};

static GParamSpec *source_props[N_SOURCE_PROPS];

static gfloat *
source_field (LrgLiquidSourceComponent *self,
              guint                     prop_id)
{
	switch (prop_id)
	{
	case SOURCE_RATE: return &self->rate;
	case SOURCE_RADIUS: return &self->radius;
	case SOURCE_VELOCITY_X:
	case SOURCE_VELOCITY_Y:
	case SOURCE_VELOCITY_Z: return &self->velocity[prop_id - SOURCE_VELOCITY_X];
	case SOURCE_VOLUME: return &self->volume;
	case SOURCE_FILL: return &self->fill;
	case SOURCE_TEMPERATURE: return &self->temperature;
	case SOURCE_MATTER_RATE: return &self->matter_rate;
	case SOURCE_HEAT: return &self->heat;
	default: return NULL;
	}
}

static void
lrg_liquid_source_component_get_property (GObject    *object,
                                          guint       prop_id,
                                          GValue     *value,
                                          GParamSpec *pspec)
{
	gfloat *field = source_field (LRG_LIQUID_SOURCE_COMPONENT (object), prop_id);

	if (prop_id == SOURCE_JET)
		g_value_set_boolean (value, LRG_LIQUID_SOURCE_COMPONENT (object)->jet);
	else if (prop_id == SOURCE_LIQUID)
		g_value_set_string (value, LRG_LIQUID_SOURCE_COMPONENT (object)->liquid);
	else if (prop_id == SOURCE_MATTER)
		g_value_set_string (value, LRG_LIQUID_SOURCE_COMPONENT (object)->matter);
	else if (field != NULL)
		g_value_set_float (value, *field);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_liquid_source_component_set_property (GObject      *object,
                                          guint         prop_id,
                                          const GValue *value,
                                          GParamSpec   *pspec)
{
	gfloat *field = source_field (LRG_LIQUID_SOURCE_COMPONENT (object), prop_id);

	if (prop_id == SOURCE_JET)
	{
		LRG_LIQUID_SOURCE_COMPONENT (object)->jet = g_value_get_boolean (value);
		g_object_notify_by_pspec (object, pspec);
	}
	else if (prop_id == SOURCE_LIQUID || prop_id == SOURCE_MATTER)
	{
		LrgLiquidSourceComponent *self = LRG_LIQUID_SOURCE_COMPONENT (object);
		gchar                   **name = prop_id == SOURCE_LIQUID ? &self->liquid : &self->matter;
		g_autoptr(LrgLiquid)       liquid = NULL;
		g_autoptr(LrgLiquidMatter) matter = NULL;

		g_free (*name);
		*name = g_value_dup_string (value);
		if (*name != NULL && **name != '\0')
		{
			if (prop_id == SOURCE_LIQUID && (liquid = lrg_liquid_new_preset (*name)) == NULL)
				g_warning ("LrgLiquidSourceComponent: there is no liquid '%s', what is in the box comes out", *name);
			else if (prop_id == SOURCE_MATTER && (matter = lrg_liquid_matter_new_preset (*name)) == NULL)
				g_warning ("LrgLiquidSourceComponent: there is no matter '%s', nothing is given", *name);
		}
		g_object_notify_by_pspec (object, pspec);
	}
	else if (field == NULL)
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	else if (*field != g_value_get_float (value))
	{
		*field = g_value_get_float (value);
		g_object_notify_by_pspec (object, pspec);
	}
}

static void
lrg_liquid_source_component_finalize (GObject *object)
{
	g_free (LRG_LIQUID_SOURCE_COMPONENT (object)->liquid);
	g_free (LRG_LIQUID_SOURCE_COMPONENT (object)->matter);
	G_OBJECT_CLASS (lrg_liquid_source_component_parent_class)->finalize (object);
}

static void
lrg_liquid_source_component_class_init (LrgLiquidSourceComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->get_property = lrg_liquid_source_component_get_property;
	object_class->set_property = lrg_liquid_source_component_set_property;
	object_class->finalize = lrg_liquid_source_component_finalize;

	/**
	 * LrgLiquidSourceComponent:rate:
	 *
	 * What comes in, m3/s; negative for a drain.  Change it to open or close.
	 * It comes whatever presses against it: into a room that is shut and full
	 * too, where a #LrgPipeComponent with a pressure would stop.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_RATE] = g_param_spec_float ("rate", NULL, "Cubic metres of liquid a second (m3/s); below 0 a drain", -1000.0f, 1000.0f, 0.0f, rw);

	/**
	 * LrgLiquidSourceComponent:radius:
	 *
	 * How wide it is, in metres.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_RADIUS] = g_param_spec_float ("radius", NULL, "Metres", 0.0f, 1000.0f, 0.2f, rw);

	/**
	 * LrgLiquidSourceComponent:velocity-x:
	 *
	 * Velocity it comes in with.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_VELOCITY_X] = g_param_spec_float ("velocity-x", NULL, "m/s", -100.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgLiquidSourceComponent:velocity-y:
	 *
	 * Velocity it comes in with, upward.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_VELOCITY_Y] = g_param_spec_float ("velocity-y", NULL, "m/s", -100.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgLiquidSourceComponent:velocity-z:
	 *
	 * Velocity it comes in with.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_VELOCITY_Z] = g_param_spec_float ("velocity-z", NULL, "m/s", -100.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgLiquidSourceComponent:volume:
	 *
	 * m3 that are there at once when the level begins.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_VOLUME] = g_param_spec_float ("volume", NULL, "Cubic metres at the start", 0.0f, 1e9f, 0.0f, rw);

	/**
	 * LrgLiquidSourceComponent:fill:
	 *
	 * When the level begins everything joined to this place is full to this
	 * height above the entity, in metres: a pool, a bath, a flooded cellar.
	 * 0 for nothing.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_FILL] = g_param_spec_float ("fill", NULL, "Height of the surface at the start", 0.0f, 1e4f, 0.0f, rw);

	/**
	 * LrgLiquidSourceComponent:jet:
	 *
	 * Whether it is a jet of the #LrgLiquidParticlesComponent whose box it is
	 * in, with its radius and velocity; a rate of 0 closes it.  In no such
	 * box as much of it comes out on the floor.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_JET] = g_param_spec_boolean ("jet", NULL, "Comes out as particles", FALSE,
	                                                 G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	/**
	 * LrgLiquidSourceComponent:liquid:
	 *
	 * What it gives, a preset of #LrgLiquid; empty: the liquid of the box.  A
	 * #LrgLiquidSourceComponent:jet can be of any, and with
	 * #LrgLiquidSourceComponent:volume a ball of it is there when the level
	 * begins.  On floors it is a film if it is lighter and does not mix; any
	 * other counts as the liquid of the box.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_LIQUID] = g_param_spec_string ("liquid", NULL, "What comes out, empty: as in the box", NULL, rw);

	/**
	 * LrgLiquidSourceComponent:temperature:
	 *
	 * How warm a jet is, in kelvin; 0: as its liquid's numbers are for.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "Kelvin, 0: the liquid's own", 0.0f, 1e5f, 0.0f, rw);

	/**
	 * LrgLiquidSourceComponent:matter:
	 *
	 * What it puts into the liquid around it, that of an
	 * #LrgLiquidParticlesComponent or on the floors of an #LrgLiquidComponent: a preset of #LrgLiquidMatter: a wound, a sack of salt, mud that is
	 * stirred up.  It needs no #LrgLiquidSourceComponent:rate.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_MATTER] = g_param_spec_string ("matter", NULL, "Salt, dye, ink, mud, sand, or none", NULL, rw);

	/**
	 * LrgLiquidSourceComponent:matter-rate:
	 *
	 * Kilograms a second of #LrgLiquidSourceComponent:matter.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_MATTER_RATE] = g_param_spec_float ("matter-rate", NULL, "Kilograms a second", 0.0f, 1e6f, 0.0f, rw);

	/**
	 * LrgLiquidSourceComponent:heat:
	 *
	 * Watts it gives the liquid around it, below 0 takes: a flame, a heating coil, ice.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_HEAT] = g_param_spec_float ("heat", NULL, "Watts", -1e9f, 1e9f, 0.0f, rw);
	g_object_class_install_properties (object_class, N_SOURCE_PROPS, source_props);
}

static void
lrg_liquid_source_component_init (LrgLiquidSourceComponent *self)
{
	self->radius = 0.2f;
}

LrgLiquidSourceComponent *
lrg_liquid_source_component_new (gfloat rate,
                                 gfloat radius)
{
	return g_object_new (LRG_TYPE_LIQUID_SOURCE_COMPONENT, "rate", rate, "radius", radius, NULL);
}

/* ==========================================================================
 * LrgLiquidComponent
 * ========================================================================== */

/* The floors of a large level take seconds to read, so a thread does it.  What
 * is in here is the thread's alone until @done. */
typedef struct
{
	gint            refs;
	gint            done;
	gint            dropped;     /* nobody waits for it any more */
	gboolean        queued;
	LrgAirGrid     *grid;        /* whose cells are to be read, or NULL */
	LrgAirSnapshot *snapshot;
	guint           level;
	LrgLiquid      *liquid;
	gfloat         min[3];
	gfloat         max[3];
	LrgLiquidFlow *flow;
} Making;

struct _LrgLiquidComponent
{
	LrgComponent     parent_instance;

	gchar           *liquid;
	gfloat           size[3];
	gfloat           cell;
	gboolean         follow;
	gboolean         floating;
	gfloat           water_depth;
	gfloat           manning;
	gfloat           rain;
	gfloat           warmth[5];     /* of what is there, then of the air and what goes there, and of the floors */
	gboolean         warm_new;
	gboolean         capture;

	Making          *making;        /* a flow that a thread works on */
	LrgWorld3D      *home;          /* weak: the level the flow is of */
	gchar           *save_id;
	LrgAirGrid      *grid;
	gboolean         shared;
	guint            level;
	guint64          serial;
	LrgLiquidFlow   *flow;
	LrgLiquidFloating *floats;      /* shared with others in the world */
	LiquidAir       *air;           /* wind, sound, what is closed to the air */
	gchar           *saved;         /* what a saved game had on these floors */
	GHashTable      *sources;       /* LrgLiquidSourceComponent -> number + 1 */
	LrgWaterSurface *surface;
	gfloat           min[3];
	gfloat           max[3];
	gfloat           unrest;        /* m/s, of late */
	gdouble          time;          /* single precision stands still after hours */
};

static void lrg_liquid_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgLiquidComponent, lrg_liquid_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_liquid_component_saveable_init))

enum
{
	PROP_0,
	PROP_LIQUID,
	PROP_SIZE_X,
	PROP_SIZE_Y,
	PROP_SIZE_Z,
	PROP_CELL,
	PROP_FOLLOW,
	PROP_FLOATING,
	PROP_WATER_DEPTH,
	PROP_MANNING,
	PROP_RAIN,
	PROP_CAPTURE,
	PROP_TEMPERATURE,
	PROP_AIR_TEMPERATURE,
	PROP_AIR_TRANSFER,
	PROP_WALL_TEMPERATURE,
	PROP_WALL_TRANSFER,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

LrgLiquidFloating *
_lrg_liquid_floating_join (LrgDynamicsWorld *physics)
{
	LrgLiquidFloating *self = g_object_get_data (G_OBJECT (physics), "lrg-liquid-floating");

	if (self == NULL)
	{
		self = g_new0 (LrgLiquidFloating, 1);
		self->physics = physics;
		self->buoyancy = lrg_buoyancy_new (physics);
		self->basins = g_hash_table_new_full (NULL, NULL, NULL, g_object_unref);
		g_object_set_data (G_OBJECT (physics), "lrg-liquid-floating", self);
	}
	self->users++;
	return self;
}

LrgBuoyancy *
_lrg_liquid_floating_peek (LrgDynamicsWorld *physics)
{
	LrgLiquidFloating *self = g_object_get_data (G_OBJECT (physics), "lrg-liquid-floating");

	return self != NULL ? self->buoyancy : NULL;
}

void
_lrg_liquid_floating_leave (LrgLiquidFloating *self)
{
	if (--self->users > 0)
		return;
	g_object_set_data (G_OBJECT (self->physics), "lrg-liquid-floating", NULL);
	g_hash_table_unref (self->basins);
	/* somebody may still hold it; it must not go on lifting */
	g_object_run_dispose (G_OBJECT (self->buoyancy));
	g_object_unref (self->buoyancy);
	g_free (self);
}

/* Buoyancy hears the physics and not the entity, so it has to ask. */
static gboolean
is_there (gpointer data)
{
	LrgEntity3D *entity = lrg_component_get_entity (data);

	return entity != NULL && lrg_component_get_enabled (data) && lrg_entity3d_is_active_in_hierarchy (entity);
}

static void
join_floating (LrgLiquidComponent *self)
{
	lrg_buoyancy_add_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->flow));
	_lrg_buoyancy_ask_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->flow), is_there, self);
}

static void
stop_floating (LrgLiquidComponent *self)
{
	if (self->floats == NULL)
		return;
	if (self->flow != NULL)
		lrg_buoyancy_remove_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->flow));
	g_clear_pointer (&self->floats, _lrg_liquid_floating_leave);
}

static void
making_unref (Making *m)
{
	if (!g_atomic_int_dec_and_test (&m->refs))
		return;
	g_clear_object (&m->grid);
	g_clear_pointer (&m->snapshot, lrg_air_snapshot_unref);
	g_clear_object (&m->flow);
	lrg_liquid_free (m->liquid);
	g_free (m);
}

/* Reads the cells, unless the grid is somebody else's, and then the floors. */
static void
make (Making *m)
{
	if (m->grid != NULL)
	{
		if (g_atomic_int_get (&m->dropped))
			return;
		lrg_air_grid_update (m->grid);
		m->snapshot = lrg_air_grid_ref_snapshot (m->grid);
	}
	if (g_atomic_int_get (&m->dropped))
		return;
	m->flow = lrg_liquid_flow_new (m->liquid, m->snapshot, m->level, m->min, m->max);
	g_atomic_int_set (&m->done, 1);
}

/* One at a time for the whole program: each has a team of its own, and levels
 * that are dropped and loaded again would pile up. */
static GMutex making_lock;
static GCond  making_done;

static void
make_queued (gpointer data,
             gpointer user_data)
{
	Making *m = data;

	make (m);
	g_mutex_lock (&making_lock);
	g_cond_broadcast (&making_done);
	g_mutex_unlock (&making_lock);
	making_unref (m);
}

static GThreadPool *
making_pool (void)
{
	static gsize pool = 0;

	if (g_once_init_enter (&pool))
		g_once_init_leave (&pool, (gsize) g_thread_pool_new (make_queued, NULL, 1, FALSE, NULL));
	return (GThreadPool *) pool;
}

/* A thread that still works stops at the next moment it can, and frees what it
 * made: whoever drops a level does not wait.  Its reference to a grid of our own
 * can be the last one then: drop_grid(). */
static void
forget_making (LrgLiquidComponent *self)
{
	if (self->making == NULL)
		return;
	g_atomic_int_set (&self->making->dropped, 1);
	g_clear_pointer (&self->making, making_unref);
}

/* The grid of our own holds the components it was read from.  A thread that still
 * works on it, or just gives it back, would be the one to free them, with their
 * models, away from the thread of the level: so they are let go of here. */
static void
drop_grid (LrgLiquidComponent *self)
{
	if (self->grid != NULL && !self->shared)
		_lrg_air_grid_let_go_of_world (self->grid);
	g_clear_object (&self->grid);
}

static void
reset (LrgLiquidComponent *self)
{
	forget_making (self);
	self->warm_new = TRUE;
	if (self->sources == NULL)
		return;         /* disposed of */
	if (self->floats != NULL && self->flow != NULL)
		lrg_buoyancy_remove_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->flow));
	_lrg_liquid_air_leave (self->air, lrg_component_get_world3d (LRG_COMPONENT (self)));
	g_clear_object (&self->flow);
	if (!self->shared)
		drop_grid (self);
	g_hash_table_remove_all (self->sources);
}

static LrgLiquid *
get_liquid (LrgLiquidComponent *self)
{
	LrgLiquid *liquid = lrg_liquid_new_preset (self->liquid);

	if (liquid == NULL)
	{
		g_warning ("LrgLiquidComponent: there is no liquid '%s'", self->liquid);
		g_free (self->liquid);
		self->liquid = g_strdup ("water");
		liquid = lrg_liquid_new_preset (NULL);
	}
	return liquid;
}

/* Cells in the box: so many take 0.7 GB and some seconds. */
#define MOST_CELLS   (16777216.0)
#define MOST_COLUMNS (4194304.0)
/* and so many no longer than a frame may: they are read at once, so that what
 * is played again is the same again */
#define AT_ONCE      (131072.0)

static gdouble
count_cells (const gfloat *size,
             gdouble       cell)
{
	return ceil (size[0] / cell) * ceil (size[1] / cell) * ceil (size[2] / cell);
}

static gfloat
fit_cell (const gfloat *size,
          gfloat        cell)
{
	gdouble c = cell;

	/* a grid has 1024 bricks of 8 cells a side, and its cells are half as large */
	while (count_cells (size, c) > MOST_CELLS || ceil (size[0] / c) * ceil (size[2] / c) > MOST_COLUMNS ||
	       MAX (MAX (size[0], size[1]), size[2]) / (4.0 * c) > 1023.0)
		c *= 1.1;
	return (gfloat) c;
}

/* Begins with the floors; with @now they are there afterwards. */
static void
begin_making (LrgLiquidComponent *self,
              LrgWorld3D         *world,
              LrgEntity3D        *entity,
              gboolean            now)
{
	Making *m;
	gfloat  position[3];
	guint   k;

	lrg_entity3d_get_world_position (entity, position);
	if (!liquid_is_finite3 (position) || fabsf (position[0]) + fabsf (position[1]) + fabsf (position[2]) > 1e6f)
		return;
	for (k = 0; k < 3; k++)
	{
		self->min[k] = position[k] - 0.5f * self->size[k];
		self->max[k] = position[k] + 0.5f * self->size[k];
	}
	m = g_new0 (Making, 1);
	m->refs = 1;
	m->liquid = get_liquid (self);
	memcpy (m->min, self->min, sizeof m->min);
	memcpy (m->max, self->max, sizeof m->max);
	if (self->grid == NULL)
	{
		const gfloat          cell = fit_cell (self->size, self->cell);
		g_autoptr(GPtrArray)  voxels = lrg_world3d_get_components_of_type (world, LRG_TYPE_VOXEL_WORLD_COMPONENT);

		if (cell > self->cell * 1.001f)
			g_warning ("LrgLiquidComponent: a box of %g x %g x %g m is worked on in cells of %g m, not %g", self->size[0],
			           self->size[1], self->size[2], cell, self->cell);
		self->grid = lrg_air_grid_new (self->min, self->size, 0.5f * cell);
		self->level = 1;
		lrg_air_grid_set_skip_movers (self->grid, TRUE);
		_lrg_air_grid_set_only_cells (self->grid);
		lrg_air_grid_sync_world (self->grid, world);
		m->grid = g_object_ref (self->grid);
		/* blocks are read where the game changes them */
		now |= voxels->len > 0 || count_cells (self->size, cell) < AT_ONCE;
	}
	else
	{
		m->snapshot = lrg_air_grid_ref_snapshot (self->grid);
		now |= count_cells (self->size, lrg_air_snapshot_get_cell_size (m->snapshot, self->level)) < AT_ONCE;
	}
	m->level = self->level;
	self->making = m;
	if (now)
	{
		make (m);
		return;
	}
	g_atomic_int_inc (&m->refs);
	m->queued = TRUE;
	(void) g_thread_pool_push (making_pool (), m, NULL);
}

static void
ensure_flow (LrgLiquidComponent *self,
             LrgWorld3D         *world,
             LrgEntity3D        *entity,
             gboolean            now)
{
	Making *m;

	/* what flowed in another level is not in this one */
	if (self->home != world)
	{
		if (self->home != NULL || self->flow != NULL || self->making != NULL)
			reset (self);
		g_set_weak_pointer (&self->home, world);
	}
	if (self->flow != NULL || !(self->size[0] > 0.0f && self->size[1] > 0.0f && self->size[2] > 0.0f))
		return;
	if (self->making == NULL)
		begin_making (self, world, entity, now);
	m = self->making;
	if (m == NULL)
		return;
	if (now && m->queued)
	{
		g_mutex_lock (&making_lock);
		while (!g_atomic_int_get (&m->done))
			g_cond_wait (&making_done, &making_lock);
		g_mutex_unlock (&making_lock);
	}
	if (!g_atomic_int_get (&m->done))
		return;
	self->flow = g_steal_pointer (&m->flow);
	forget_making (self);
	self->serial = lrg_air_snapshot_get_serial (lrg_liquid_flow_get_snapshot (self->flow));
	lrg_liquid_flow_set_roughness (self->flow, self->manning);
	lrg_liquid_flow_set_rain (self->flow, self->rain);
	lrg_liquid_setup_surface (lrg_liquid_flow_get_liquid (self->flow), self->surface);
	if (self->floats != NULL)
		join_floating (self);
}

/* Whether a place is in the box of 3D liquid of the level, which has the jets. */
static gboolean
in_particles (LrgWorld3D   *world,
              const gfloat *p)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_PARTICLES_COMPONENT);
	guint                i;
	guint                k;

	for (i = 0; i < all->len; i++)
	{
		LrgComponent *c = g_ptr_array_index (all, i);
		LrgEntity3D  *entity = lrg_component_get_entity (c);
		gfloat        size[3];
		gfloat        at[3];

		if (entity == NULL || !lrg_component_get_enabled (c) || !lrg_entity3d_is_active_in_hierarchy (entity))
			continue;
		g_object_get (c, "size-x", &size[0], "size-y", &size[1], "size-z", &size[2], NULL);
		lrg_entity3d_get_world_position (entity, at);
		for (k = 0; k < 3; k++)
			if (!(fabsf (p[k] - at[k]) <= 0.5f * size[k]))
				break;
		if (k == 3)
			return TRUE;
	}
	return FALSE;
}

/* What a jet of particles brings, m3/s: its rate only opens and shuts it. */
static gfloat
jet_rate (const LrgLiquidSourceComponent *source,
          gfloat                          rate)
{
	const gfloat *v = source->velocity;

	return rate > 0.0f ? (gfloat) G_PI * source->radius * source->radius * sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) : rate;
}

/* Whether a source gives something that floats on the liquid of the box. */
static gboolean
is_film (LrgLiquidComponent       *self,
         LrgLiquidSourceComponent *source)
{
	g_autoptr(LrgLiquid) what = NULL;
	const LrgLiquid     *own = lrg_liquid_flow_get_liquid (self->flow);

	if (source->liquid == NULL || *source->liquid == '\0' || g_strcmp0 (source->liquid, self->liquid) == 0)
		return FALSE;
	what = lrg_liquid_new_preset (source->liquid);
	return what != NULL && !lrg_liquid_mixes_with (what, own) && what->density < own->density;
}

/* Tells the flow only what changed. */
static void
set_rate (LrgLiquidComponent       *self,
          LrgLiquidSourceComponent *source,
          gfloat                    rate)
{
	const guint number = GPOINTER_TO_UINT (g_hash_table_lookup (self->sources, source));
	gfloat     *last = g_object_get_data (G_OBJECT (source), "lrg-liquid-rate");

	if (number == 0 || last == NULL || *last == rate)
		return;
	*last = rate;
	lrg_liquid_flow_set_source_rate (self->flow, number - 1, rate);
}

/* Springs, baths and drains in the box. */
static void
ensure_sources (LrgLiquidComponent *self,
                LrgWorld3D         *world)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_SOURCE_COMPONENT);
	GHashTableIter       iter;
	gpointer             key;
	gpointer             value;
	guint                i;

	/* what was taken out of the level gives nothing any more */
	g_hash_table_iter_init (&iter, self->sources);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		if (g_ptr_array_find (all, key, NULL))
			continue;
		_lrg_liquid_flow_drop_source (self->flow, GPOINTER_TO_UINT (value) - 1);
		g_hash_table_iter_remove (&iter);
	}

	for (i = 0; i < all->len; i++)
	{
		LrgLiquidSourceComponent *s = g_ptr_array_index (all, i);
		LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (s));
		gfloat                    p[3];
		gfloat                    rate;
		guint                     number;

		if (entity == NULL)
			continue;
		lrg_entity3d_get_world_position (entity, p);
		if (is_film (self, s) || p[0] < self->min[0] || p[0] > self->max[0] || p[1] < self->min[1] || p[1] > self->max[1] ||
		    p[2] < self->min[2] || p[2] > self->max[2])
		{
			/* one that was here pours no more where it was */
			set_rate (self, s, 0.0f);
			continue;
		}
		rate = lrg_component_get_enabled (LRG_COMPONENT (s)) && lrg_entity3d_is_active_in_hierarchy (entity) ? s->rate : 0.0f;
		number = GPOINTER_TO_UINT (g_hash_table_lookup (self->sources, s));
		/* a jet comes out as particles; where nobody has any, for they cost too much
		 * or are switched off, the same liquid comes out on the floor */
		if (s->jet)
		{
			if (in_particles (world, p))
			{
				if (number == 0)
					continue;
				rate = 0.0f;
			}
			else
				rate = jet_rate (s, rate);
		}
		/* a bath that is not there yet is not full either */
		if (number == 0 && !(lrg_component_get_enabled (LRG_COMPONENT (s)) && lrg_entity3d_is_active_in_hierarchy (entity)))
			continue;
		if (number == 0)
		{
			gfloat *last = g_new (gfloat, 1);

			*last = rate;
			number = lrg_liquid_flow_add_source (self->flow, p, s->radius, rate, s->velocity) + 1;
			g_hash_table_insert (self->sources, g_object_ref (s), GUINT_TO_POINTER (number));
			g_object_set_data_full (G_OBJECT (s), "lrg-liquid-rate", last, g_free);
			if (s->fill > 0.0f)
				lrg_liquid_flow_fill (self->flow, p, p[1] + s->fill);
			if (s->volume > 0.0f)
				lrg_liquid_flow_add_volume (self->flow, p, s->radius, s->volume, s->velocity);
		}
		else
		{
			lrg_liquid_flow_set_source_point (self->flow, number - 1, p);
			_lrg_liquid_flow_shape_source (self->flow, number - 1, s->radius, s->velocity);
			set_rate (self, s, rate);
		}
	}
}

static gboolean
water_is_gone (gpointer key,
               gpointer value,
               gpointer user_data)
{
	gpointer *what = user_data;     /* the components there are, and who floats */

	if (g_ptr_array_find (what[0], key, NULL))
		return FALSE;
	lrg_buoyancy_remove_field (what[1], LRG_LIQUID_FIELD (value));
	return TRUE;
}

static void
ensure_buoyancy (LrgLiquidComponent *self,
                 LrgWorld3D         *world)
{
	LrgDynamicsWorld    *physics = lrg_world3d_get_physics (world);
	g_autoptr(GPtrArray) waters = NULL;
	gpointer             what[2];
	guint                i;

	if (self->floats != NULL && (!self->floating || physics != self->floats->physics))
		stop_floating (self);
	if (physics == NULL || !self->floating)
		return;
	if (self->floats == NULL)
	{
		self->floats = _lrg_liquid_floating_join (physics);
		if (self->flow != NULL)
			join_floating (self);
	}
	waters = lrg_world3d_get_components_of_type (world, LRG_TYPE_WATER_COMPONENT);
	what[0] = waters;
	what[1] = self->floats->buoyancy;
	g_hash_table_foreach_remove (self->floats->basins, water_is_gone, what);
	for (i = 0; i < waters->len; i++)
	{
		LrgWaterComponent *water = g_ptr_array_index (waters, i);

		if (g_hash_table_lookup (self->floats->basins, water) == NULL)
		{
			g_autoptr(LrgLiquid) liquid = get_liquid (self);
			LrgLiquidBasin      *basin = lrg_liquid_basin_new_from_water (liquid, water, self->water_depth);

			lrg_buoyancy_add_field (self->floats->buoyancy, LRG_LIQUID_FIELD (basin));
			g_hash_table_insert (self->floats->basins, water, basin);
		}
	}
}

/* A component that is switched off, or whose entity leaves, lets go of the
 * bodies: buoyancy hears the physics, not the entity. */
static void
on_enabled (LrgLiquidComponent *self)
{
	if (lrg_component_get_enabled (LRG_COMPONENT (self)))
		return;
	_lrg_liquid_air_leave (self->air, lrg_component_get_world3d (LRG_COMPONENT (self)));
	stop_floating (self);
}

static void
lrg_liquid_component_world_exited (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	_lrg_liquid_air_leave (LRG_LIQUID_COMPONENT (component)->air, world);
	stop_floating (LRG_LIQUID_COMPONENT (component));
}

/* Before anything is there, so that what a level begins with is as warm. */
static void
follow_warmth (LrgLiquidComponent *self)
{
	if (!self->warm_new)
		return;
	self->warm_new = FALSE;
	if (self->warmth[0] > 0.0f)
		lrg_liquid_flow_set_added (self->flow, self->warmth[0], NULL);
	if (self->warmth[2] > 0.0f || self->warmth[4] > 0.0f)
		lrg_liquid_flow_set_surroundings (self->flow, self->warmth[1], self->warmth[2], self->warmth[3], self->warmth[4]);
}

/* Mud, heat and oil of the sources over liquid. */
static void
bring_matter (LrgLiquidComponent *self,
              LrgWorld3D         *world,
              gfloat              step)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_SOURCE_COMPONENT);
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		LrgLiquidSourceComponent *s = g_ptr_array_index (all, i);
		LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (s));
		const gboolean            film = is_film (self, s);
		g_autoptr(LrgLiquidMatter) matter = NULL;
		gfloat                    p[3];
		guint                     k;

		if (entity == NULL || (!film && s->heat == 0.0f && !(s->matter_rate > 0.0f)) ||
		    !lrg_component_get_enabled (LRG_COMPONENT (s)) || !lrg_entity3d_is_active_in_hierarchy (entity))
			continue;
		lrg_entity3d_get_world_position (entity, p);
		if (p[0] < self->min[0] || p[0] > self->max[0] || p[1] < self->min[1] || p[1] > self->max[1] ||
		    p[2] < self->min[2] || p[2] > self->max[2] || (s->jet && in_particles (world, p)))
			continue;
		if (film)
		{
			g_autoptr(LrgLiquid) oil = lrg_liquid_new_preset (s->liquid);
			const gboolean       first = g_object_get_data (G_OBJECT (s), "lrg-liquid-poured") == NULL;
			const gdouble        volume = MAX ((gdouble) (s->jet ? jet_rate (s, s->rate) : s->rate), 0.0) * step + (first ? s->volume : 0.0);

			/* what finds no water yet waits for it */
			if (volume > 0.0 && lrg_liquid_flow_add_film (self->flow, oil, p, s->radius, volume) > 0.0)
				g_object_set_data (G_OBJECT (s), "lrg-liquid-poured", s);
		}
		if (s->heat != 0.0f)
			(void) lrg_liquid_flow_give_heat (self->flow, p, s->radius, (gdouble) s->heat * step);
		if (!(s->matter_rate > 0.0f) || s->matter == NULL || *s->matter == '\0')
			continue;
		/* a loaded flood has kinds of its own, in the order they came */
		matter = lrg_liquid_matter_new_preset (s->matter);
		k = matter != NULL ? lrg_liquid_flow_add_matter (self->flow, matter) : G_MAXUINT;
		if (k != G_MAXUINT)
			(void) lrg_liquid_flow_give_matter (self->flow, p, s->radius, k, (gdouble) s->matter_rate * step);
	}
}

/* Doors, holes, and what else changed since. */
static void
look_at_level (LrgLiquidComponent *self,
               LrgWorld3D         *world)
{
	g_autoptr(LrgAirSnapshot) snapshot = NULL;

	if (self->follow && !self->shared)
	{
		lrg_air_grid_sync_world (self->grid, world);
		lrg_air_grid_update (self->grid);
	}
	if (!self->follow && !self->shared)
		return;
	snapshot = lrg_air_grid_ref_snapshot (self->grid);
	if (snapshot == NULL || lrg_air_snapshot_get_serial (snapshot) == self->serial)
		return;
	self->serial = lrg_air_snapshot_get_serial (snapshot);
	lrg_liquid_flow_set_snapshot (self->flow, snapshot);
}

static void
lrg_liquid_component_fixed_update (LrgComponent *component,
                                   gfloat        step)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (component);
	LrgEntity3D        *entity = lrg_component_get_entity (component);
	LrgWorld3D         *world = lrg_component_get_world3d (component);

	if (entity == NULL || world == NULL)
		return;
	ensure_flow (self, world, entity, FALSE);
	ensure_buoyancy (self, world);
	_lrg_liquid_air_step (self->air, world, self->flow, self->floats != NULL ? self->floats->buoyancy : NULL, self->grid, step);
	if (self->flow == NULL)
		return;
	follow_warmth (self);
	ensure_sources (self, world);
	bring_matter (self, world, step);
	/* after what a level begins with */
	if (self->saved != NULL)
	{
		/* onto the floors as they are by now: the game may have broken a wall
		 * while it was loaded */
		if (!self->shared && self->follow)
			look_at_level (self, world);
		(void) _lrg_liquid_flow_from_text (self->flow, self->saved);
		g_clear_pointer (&self->saved, g_free);
	}
	lrg_liquid_flow_advance (self->flow, step);
}

static void
lrg_liquid_component_update (LrgComponent *component,
                             gfloat        delta)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (component);
	LrgWorld3D         *world = lrg_component_get_world3d (component);

	if (delta > 0.0f)
		self->time += delta;
	if (self->flow == NULL || world == NULL)
		return;
	look_at_level (self, world);
}

/* What the draw callback needs (the list owns it). */
typedef struct
{
	LrgWaterSurface *surface;
	gfloat           time;
	gboolean         capture;
	gfloat           eye[3];
} LiquidDraw;

static void
liquid_draw_free (gpointer data)
{
	LiquidDraw *d = data;

	g_object_unref (d->surface);
	g_free (d);
}

static void
draw_liquid (const LrgRenderItem *item,
             LrgRenderCategory    category,
             gpointer             pass_data)
{
	LiquidDraw            *d = item->user_data;
	LrgWaterSurface       *surface = d->surface;
	LrgWorld3DRenderer    *renderer = LRG_IS_WORLD3D_RENDERER (pass_data) ? LRG_WORLD3D_RENDERER (pass_data) : NULL;
	LrgLightSet           *lights = renderer != NULL ? lrg_world3d_renderer_get_light_set (renderer) : NULL;
	g_autoptr(LrgLightSet) previous = NULL;

	if (category != LRG_RENDER_CATEGORY_TRANSPARENT)
		return;
	if (renderer != NULL && lrg_world3d_renderer_is_depth_pass (renderer))
	{
		lrg_water_surface_draw_depth (surface, d->time);
		return;
	}
	rlDrawRenderBatchActive ();
	if (renderer != NULL)
	{
		gfloat   sun[3];
		GrlColor glint = { 255, 242, 217, 255 };

		lrg_world3d_renderer_get_sun_direction (renderer, sun);
		lrg_water_surface_set_sun (surface, sun, &glint);
	}
	if (d->capture)
		lrg_water_surface_capture_scene (surface);
	else
		lrg_water_surface_drop_scene (surface);
	if (lrg_light_set_get_bound () != NULL)
		previous = g_object_ref (lrg_light_set_get_bound ());
	if (lights != NULL)
		lrg_light_set_bind (lights);
	lrg_water_surface_draw (surface, d->eye, d->time);
	rlDrawRenderBatchActive ();
	if (previous != NULL)
		lrg_light_set_bind (previous);
	else
		lrg_light_set_unbind ();
}

/* The rest of an item whose bounds are known. */
static void
collect (LrgRenderItem   *item,
         LrgWaterSurface *surface,
         gfloat           time,
         gboolean         capture,
         LrgRenderList   *list)
{
	LiquidDraw *d = g_new0 (LiquidDraw, 1);

	d->surface = g_object_ref (surface);
	d->time = time;
	d->capture = capture;
	lrg_render_list_get_eye (list, d->eye);
	item->draw_func = draw_liquid;
	item->user_data = d;
	item->user_data_destroy = liquid_draw_free;
	lrg_render_list_add (list, item);
}

void
_lrg_liquid_collect_surface (LrgComponent    *component,
                             LrgEntity3D     *entity,
                             LrgWaterSurface *surface,
                             gfloat           time,
                             LrgRenderList   *list)
{
	LrgRenderItem    item;
	LrgBoundingBox3D local = { { -1e5f, -1e5f, -1e5f }, { 1e5f, 1e5f, 1e5f } };

	lrg_render_item_init_for_entity (&item, entity, component);
	memset (item.world_matrix, 0, sizeof item.world_matrix);
	item.world_matrix[0] = item.world_matrix[5] = item.world_matrix[10] = item.world_matrix[15] = 1.0f;
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED);
	item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | 0x202u;
	lrg_render_item_set_local_bounds (&item, &local);
	if (lrg_render_list_accepts (list, &item))
		collect (&item, surface, time, TRUE, list);
}

static void
lrg_liquid_component_collect_render (LrgComponent  *component,
                                     LrgRenderList *list)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (component);
	LrgEntity3D        *entity = lrg_component_get_entity (component);
	LrgRenderItem       item;
	LrgBoundingBox3D    local;

	if (entity == NULL || self->flow == NULL || lrg_liquid_flow_get_n_wet (self->flow, NULL) == 0)
		return;
	/* a pond hardly ripples, what runs through a house is never smooth */
	if (lrg_liquid_flow_update_surface (self->flow, self->surface))
	{
		const gfloat speed = MIN ((gfloat) _lrg_liquid_flow_get_unrest (self->flow), 3.0f);

		self->unrest += 0.05f * (speed - self->unrest);
		lrg_water_surface_set_ripples (self->surface, 0.05f + 0.3f * self->unrest, 1.5f, 0.1f + 0.2f * self->unrest);
	}
	lrg_render_item_init_for_entity (&item, entity, component);
	memset (item.world_matrix, 0, sizeof item.world_matrix);
	item.world_matrix[0] = item.world_matrix[5] = item.world_matrix[10] = item.world_matrix[15] = 1.0f;
	local.min.x = self->min[0];
	local.min.y = self->min[1];
	local.min.z = self->min[2];
	local.max.x = self->max[0];
	local.max.y = self->max[1];
	local.max.z = self->max[2];
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED |
	                                   LRG_RENDER_ITEM_FLAG_DRAWS_DEPTH);
	item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | 0x201u;
	lrg_render_item_set_local_bounds (&item, &local);
	if (!lrg_render_list_accepts (list, &item))
		return;
	{
		gfloat          eye[3];
		LrgLiquidSample s;

		lrg_render_list_get_eye (list, eye);
		_lrg_water_surface_set_under (self->surface, lrg_liquid_field_sample (LRG_LIQUID_FIELD (self->flow), eye, &s) && eye[1] < s.surface
		                                             && eye[1] > s.floor);
	}
	collect (&item, self->surface, (gfloat) self->time, self->capture, list);
}

static gboolean
lrg_liquid_component_get_bounds (LrgComponent     *component,
                                 LrgBoundingBox3D *out_local)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (component);

	out_local->min.x = -0.5f * self->size[0];
	out_local->min.y = -0.5f * self->size[1];
	out_local->min.z = -0.5f * self->size[2];
	out_local->max.x = 0.5f * self->size[0];
	out_local->max.y = 0.5f * self->size[1];
	out_local->max.z = 0.5f * self->size[2];
	return self->size[0] > 0.0f;
}

static void
lrg_liquid_component_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_LIQUID: g_value_set_string (value, self->liquid); break;
	case PROP_SIZE_X:
	case PROP_SIZE_Y:
	case PROP_SIZE_Z: g_value_set_float (value, self->size[prop_id - PROP_SIZE_X]); break;
	case PROP_CELL: g_value_set_float (value, self->cell); break;
	case PROP_FOLLOW: g_value_set_boolean (value, self->follow); break;
	case PROP_FLOATING: g_value_set_boolean (value, self->floating); break;
	case PROP_WATER_DEPTH: g_value_set_float (value, self->water_depth); break;
	case PROP_MANNING: g_value_set_float (value, self->manning); break;
	case PROP_RAIN: g_value_set_float (value, self->rain); break;
	case PROP_CAPTURE: g_value_set_boolean (value, self->capture); break;
	case PROP_TEMPERATURE:
	case PROP_AIR_TEMPERATURE:
	case PROP_AIR_TRANSFER:
	case PROP_WALL_TEMPERATURE:
	case PROP_WALL_TRANSFER: g_value_set_float (value, self->warmth[prop_id - PROP_TEMPERATURE]); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_liquid_component_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_LIQUID:
		/* what is as it was keeps its water */
		if (g_strcmp0 (self->liquid, g_value_get_string (value)) == 0)
			break;
		g_free (self->liquid);
		self->liquid = g_value_dup_string (value);
		reset (self);
		break;
	case PROP_SIZE_X:
	case PROP_SIZE_Y:
	case PROP_SIZE_Z:
		if (self->size[prop_id - PROP_SIZE_X] == g_value_get_float (value))
			break;
		self->size[prop_id - PROP_SIZE_X] = g_value_get_float (value);
		reset (self);
		break;
	case PROP_CELL:
		if (self->cell == g_value_get_float (value) || !isfinite (g_value_get_float (value)))
			break;
		self->cell = g_value_get_float (value);
		reset (self);
		break;
	case PROP_FOLLOW: self->follow = g_value_get_boolean (value); break;
	case PROP_FLOATING: self->floating = g_value_get_boolean (value); break;
	case PROP_WATER_DEPTH:
		self->water_depth = g_value_get_float (value);
		if (self->floats != NULL)
		{
			GHashTableIter iter;
			gpointer       basin;

			g_hash_table_iter_init (&iter, self->floats->basins);
			while (g_hash_table_iter_next (&iter, NULL, &basin))
				_lrg_liquid_basin_set_depth (basin, self->water_depth);
		}
		break;
	case PROP_MANNING:
		self->manning = g_value_get_float (value);
		if (self->flow != NULL)
			lrg_liquid_flow_set_roughness (self->flow, self->manning);
		break;
	case PROP_RAIN:
		self->rain = g_value_get_float (value);
		if (self->flow != NULL)
			lrg_liquid_flow_set_rain (self->flow, self->rain);
		break;
	case PROP_CAPTURE: self->capture = g_value_get_boolean (value); break;
	case PROP_TEMPERATURE:
	case PROP_AIR_TEMPERATURE:
	case PROP_AIR_TRANSFER:
	case PROP_WALL_TEMPERATURE:
	case PROP_WALL_TRANSFER:
		self->warmth[prop_id - PROP_TEMPERATURE] = g_value_get_float (value);
		self->warm_new = TRUE;
		break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_liquid_component_dispose (GObject *object)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (object);

	forget_making (self);
	g_clear_weak_pointer (&self->home);
	g_clear_pointer (&self->air, _lrg_liquid_air_free);
	stop_floating (self);
	g_clear_object (&self->flow);
	drop_grid (self);
	g_clear_object (&self->surface);
	g_clear_pointer (&self->sources, g_hash_table_unref);
	G_OBJECT_CLASS (lrg_liquid_component_parent_class)->dispose (object);
}

static void
lrg_liquid_component_finalize (GObject *object)
{
	g_free (LRG_LIQUID_COMPONENT (object)->liquid);
	g_free (LRG_LIQUID_COMPONENT (object)->saved);
	g_free (LRG_LIQUID_COMPONENT (object)->save_id);
	G_OBJECT_CLASS (lrg_liquid_component_parent_class)->finalize (object);
}

static void
lrg_liquid_component_class_init (LrgLiquidComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_liquid_component_dispose;
	object_class->finalize = lrg_liquid_component_finalize;
	object_class->get_property = lrg_liquid_component_get_property;
	object_class->set_property = lrg_liquid_component_set_property;
	component_class->fixed_update = lrg_liquid_component_fixed_update;
	component_class->update = lrg_liquid_component_update;
	component_class->collect_render = lrg_liquid_component_collect_render;
	component_class->get_bounds = lrg_liquid_component_get_bounds;
	component_class->world_exited = lrg_liquid_component_world_exited;

	/**
	 * LrgLiquidComponent:liquid:
	 *
	 * A preset of #LrgLiquid.
	 *
	 * Since: 0.36
	 */
	props[PROP_LIQUID] = g_param_spec_string ("liquid", NULL, "What flows", "water", rw);

	/**
	 * LrgLiquidComponent:size-x:
	 *
	 * Size of the box around the entity in which liquid flows, m.  0 for
	 * none: bodies still float in drawn water.
	 *
	 * Since: 0.36
	 */
	props[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "Size of the box", 0.0f, 4096.0f, 0.0f, rw);

	/**
	 * LrgLiquidComponent:size-y:
	 *
	 * Its height.
	 *
	 * Since: 0.36
	 */
	props[PROP_SIZE_Y] = g_param_spec_float ("size-y", NULL, "Height of the box", 0.0f, 4096.0f, 0.0f, rw);

	/**
	 * LrgLiquidComponent:size-z:
	 *
	 * Its depth.
	 *
	 * Since: 0.36
	 */
	props[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Depth of the box", 0.0f, 4096.0f, 0.0f, rw);

	/**
	 * LrgLiquidComponent:cell:
	 *
	 * Edge of a cell in metres.
	 *
	 * Since: 0.36
	 */
	props[PROP_CELL] = g_param_spec_float ("cell", NULL, "Edge of a cell", 0.02f, 8.0f, 0.25f, rw);

	/**
	 * LrgLiquidComponent:follow:
	 *
	 * Whether doors and destruction change where the liquid goes.
	 *
	 * Since: 0.36
	 */
	props[PROP_FOLLOW] = g_param_spec_boolean ("follow", NULL, "Follow changes of the level", TRUE, rw);

	/**
	 * LrgLiquidComponent:floating:
	 *
	 * Whether liquid acts on the bodies of the world.
	 *
	 * Since: 0.36
	 */
	props[PROP_FLOATING] = g_param_spec_boolean ("floating", NULL, "Bodies float", TRUE, rw);

	/**
	 * LrgLiquidComponent:water-depth:
	 *
	 * How deep the water of #LrgWaterComponent is, m, for the bodies in it.
	 *
	 * Since: 0.36
	 */
	props[PROP_WATER_DEPTH] = g_param_spec_float ("water-depth", NULL, "Depth of drawn water", 0.0f, 1e5f, 50.0f, rw);

	/**
	 * LrgLiquidComponent:roughness:
	 *
	 * Manning's n of the floors (lrg_liquid_flow_set_roughness()).
	 *
	 * Since: 0.36
	 */
	props[PROP_MANNING] = g_param_spec_float ("roughness", NULL, "Manning's n of the floors", 0.0f, 1.0f, 0.012f, rw);

	/**
	 * LrgLiquidComponent:rain:
	 *
	 * Rain on every floor under the open sky, mm an hour.
	 *
	 * Since: 0.36
	 */
	props[PROP_RAIN] = g_param_spec_float ("rain", NULL, "Rain in mm an hour", 0.0f, 1e5f, 0.0f, rw);

	/**
	 * LrgLiquidComponent:capture:
	 *
	 * Whether the frame is copied, for reflection and to look through the
	 * surface.
	 *
	 * Since: 0.36
	 */
	props[PROP_CAPTURE] = g_param_spec_boolean ("capture", NULL, "See through the surface", TRUE, rw);

	/**
	 * LrgLiquidComponent:temperature:
	 *
	 * How warm the liquid is that is there at the start and that sources give
	 * without one of their own, in kelvin; 0: as its numbers are for.
	 *
	 * Since: 0.36
	 */
	props[PROP_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "Kelvin, 0: the liquid's own", 0.0f, 1e5f, 0.0f, rw);

	/**
	 * LrgLiquidComponent:air-temperature:
	 *
	 * Of the air above it, in kelvin.
	 *
	 * Since: 0.36
	 */
	props[PROP_AIR_TEMPERATURE] = g_param_spec_float ("air-temperature", NULL, "Kelvin", 0.0f, 1e5f, 293.15f, rw);

	/**
	 * LrgLiquidComponent:air-transfer:
	 *
	 * Heat that goes into the air, W/(m2 K); 0: none.
	 *
	 * Since: 0.36
	 */
	props[PROP_AIR_TRANSFER] = g_param_spec_float ("air-transfer", NULL, "W/(m2 K), 0: keeps its heat", 0.0f, 1e6f, 0.0f, rw);

	/**
	 * LrgLiquidComponent:wall-temperature:
	 *
	 * Of the floors, in kelvin.
	 *
	 * Since: 0.36
	 */
	props[PROP_WALL_TEMPERATURE] = g_param_spec_float ("wall-temperature", NULL, "Kelvin", 0.0f, 1e5f, 293.15f, rw);

	/**
	 * LrgLiquidComponent:wall-transfer:
	 *
	 * Heat that goes into the floors, W/(m2 K); 0: none.
	 *
	 * Since: 0.36
	 */
	props[PROP_WALL_TRANSFER] = g_param_spec_float ("wall-transfer", NULL, "W/(m2 K), 0: keeps its heat", 0.0f, 1e6f, 0.0f, rw);
	g_object_class_install_properties (object_class, N_PROPS, props);
}

static void
lrg_liquid_component_init (LrgLiquidComponent *self)
{
	self->liquid = g_strdup ("water");
	self->cell = 0.25f;
	self->follow = TRUE;
	self->floating = TRUE;
	self->water_depth = 50.0f;
	self->manning = 0.012f;
	self->warmth[1] = self->warmth[3] = 293.15f;
	self->capture = TRUE;
	self->surface = lrg_water_surface_new ();
	self->air = _lrg_liquid_air_new ();
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
	self->sources = g_hash_table_new_full (NULL, NULL, g_object_unref, NULL);
	lrg_water_surface_set_ripples (self->surface, 0.05f, 1.5f, 0.1f);
}

LrgLiquidComponent *
lrg_liquid_component_new (const gchar *liquid,
                          gfloat       size_x,
                          gfloat       size_y,
                          gfloat       size_z)
{
	return g_object_new (LRG_TYPE_LIQUID_COMPONENT, "liquid", liquid != NULL ? liquid : "water", "size-x", size_x,
	                     "size-y", size_y, "size-z", size_z, NULL);
}

void
lrg_liquid_component_set_grid (LrgLiquidComponent *self,
                               LrgAirGrid         *grid,
                               guint               level)
{
	g_return_if_fail (LRG_IS_LIQUID_COMPONENT (self));
	g_return_if_fail (grid == NULL || LRG_IS_AIR_GRID (grid));
	g_return_if_fail (level < LRG_AIR_N_LEVELS);
	reset (self);
	g_set_object (&self->grid, grid);
	self->shared = grid != NULL;
	self->level = level;
}

void
_lrg_liquid_component_restore (gpointer     component,
                               const gchar *text)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (component);

	g_free (self->saved);
	self->saved = g_strdup (text);
}

gchar *
_lrg_liquid_component_save (gpointer component)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (component);

	/* what was loaded and has not reached the floors yet is still it */
	if (self->saved != NULL)
		return g_strdup (self->saved);
	return self->flow != NULL ? _lrg_liquid_flow_to_text (self->flow) : NULL;
}

/* ==========================================================================
 * LrgSaveable
 * ========================================================================== */

static const gchar *
lrg_liquid_component_get_save_id (LrgSaveable *saveable)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (saveable);
	LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "liquid";
	g_free (self->save_id);
	self->save_id = g_strconcat ("liquid-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_liquid_component_save (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	g_autofree gchar *text = _lrg_liquid_component_save (saveable);

	(void) error;
	if (text != NULL)
		lrg_save_context_write_string (context, "floors", text);
	return TRUE;
}

static gboolean
lrg_liquid_component_load (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	const gchar *text = lrg_save_context_read_string (context, "floors", NULL);

	(void) error;
	if (text != NULL)
		_lrg_liquid_component_restore (saveable, text);
	return TRUE;
}

static void
lrg_liquid_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_liquid_component_get_save_id;
	iface->save = lrg_liquid_component_save;
	iface->load = lrg_liquid_component_load;
}

gboolean
lrg_liquid_component_prepare (LrgLiquidComponent *self)
{
	LrgEntity3D *entity;
	LrgWorld3D  *world;

	g_return_val_if_fail (LRG_IS_LIQUID_COMPONENT (self), FALSE);
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	if (entity == NULL || world == NULL)
		return FALSE;
	ensure_flow (self, world, entity, TRUE);
	if (self->flow == NULL)
		return FALSE;
	ensure_sources (self, world);
	return TRUE;
}

LrgLiquidFlow *
lrg_liquid_component_get_flow (LrgLiquidComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_COMPONENT (self), NULL);
	return self->flow;
}

LrgBuoyancy *
lrg_liquid_component_get_buoyancy (LrgLiquidComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_COMPONENT (self), NULL);
	return self->floats != NULL ? self->floats->buoyancy : NULL;
}

LrgWaterSurface *
lrg_liquid_component_get_surface (LrgLiquidComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_COMPONENT (self), NULL);
	return self->surface;
}
