/* lrg-sprayer-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-net-private.h"
#include "../air/lrg-air-flow-component-private.h"
#include "../air/lrg-air-pulse.h"
#include "../air/lrg-air-sound-bus.h"
#include "../audio/lrg-audio-dsp-private.h"
#include "../automotive/lrg-smoke-draw-private.h"
#include "../core/lrg-detmath-private.h"
#include "../core/lrg-prewarm.h"
#include "../core/lrg-prewarmable.h"
#include "../destruction/lrg-fire-component.h"
#include "../destruction/lrg-fire-system-private.h"
#include "../flame/lrg-flame-component-private.h"
#include "../flame/lrg-open-air.h"
#include "../flame/lrg-room-fire-private.h"
#include "../physics/lrg-dynamics.h"
#include "../replay/lrg-replay.h"
#include "../replay/lrg-sim-stateful.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-blowout-component-private.h"
#include "lrg-save-by-state-private.h"
#include "lrg-sprayer-component.h"

#define PIECES    24u          /* of its way */
#define MOUTH     (0.03f)      /* m, the radius of what comes out */
#define BEGINS    (0.12f)      /* m before the nozzle: whoever holds it is not in the way */
#define DROPS     1600u         /* that are seen at most */

/* what is seen of it: nothing else knows of these */
typedef struct
{
	gfloat at[3];
	gfloat speed[3];
	gfloat radius;
	gfloat grows;              /* m/s */
	gfloat falls;              /* m/s2 */
	gfloat drags;              /* 1/s */
	gfloat age;
	gfloat life;
	gfloat flies;              /* s until it is where the way ends */
	gfloat thick;
	gfloat dark;
	gfloat seed;
	guint8 lands;              /* 0 is gone there, 1 spreads, 2 stays */
} Drop;

/* The way of the middle of it */
typedef struct
{
	gfloat   points[PIECES + 1u][3];
	gfloat   along[PIECES + 1u];     /* m */
	guint    n;
	gboolean hits;
} Way;

struct _LrgSprayerComponent
{
	LrgComponent parent_instance;

	LrgSprayerPreset preset;
	LrgQuenchAgent   agent;
	gdouble          rate;     /* kg/s */
	gdouble          left;     /* kg, below 0 for ever */
	gfloat           speed;
	gfloat           spread;   /* degrees */
	gfloat           reach;
	gfloat           loudness;
	gboolean         on;
	guint            told;     /* which properties somebody set: a preset leaves them */
	guint            after;    /* steps that it still looks what became of its fires */
	gdouble          owed;     /* cells of a fire3d that it has had enough for */
	gchar           *save_id;
	GWeakRef         flow;     /* LrgAirFlowComponent */
	guint            flow_wait;

	GArray          *drops;    /* Drop */
	SmokeDraw       *draw;
	guint64          rng;
	gdouble          hiss;     /* s in the level when the next piece of its sound begins */
};

static void lrg_sprayer_component_stateful_init (LrgSimStatefulInterface *iface);
static void lrg_sprayer_component_prewarmable_init (LrgPrewarmableInterface *iface);
static void saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgSprayerComponent, lrg_sprayer_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_sprayer_component_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE, lrg_sprayer_component_prewarmable_init))

enum
{
	PROP_0,
	PROP_PRESET,
	PROP_AGENT,
	PROP_RATE,
	PROP_LEFT,
	PROP_SPEED,
	PROP_SPREAD,
	PROP_REACH,
	PROP_LOUDNESS,
	PROP_ON,
	N_PROPS
};

enum
{
	SIGNAL_QUENCHES,
	SIGNAL_FLARES_UP,
	SIGNAL_EMPTY,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

GType
lrg_sprayer_preset_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SPRAYER_PRESET_NONE, "LRG_SPRAYER_PRESET_NONE", "none" },
			{ LRG_SPRAYER_PRESET_WATER, "LRG_SPRAYER_PRESET_WATER", "water" },
			{ LRG_SPRAYER_PRESET_POWDER, "LRG_SPRAYER_PRESET_POWDER", "powder" },
			{ LRG_SPRAYER_PRESET_CO2, "LRG_SPRAYER_PRESET_CO2", "co2" },
			{ LRG_SPRAYER_PRESET_FOAM, "LRG_SPRAYER_PRESET_FOAM", "foam" },
			{ LRG_SPRAYER_PRESET_HOSE, "LRG_SPRAYER_PRESET_HOSE", "hose" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgSprayerPreset", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

/* What data sheets of hand extinguishers say, rounded: 6 l of water 20 to 30 s and 6 m far; the
 * others by how long theirs last (15 to 25 s) and how far one stands off with them */
static void
furnish (LrgSprayerComponent *self,
         LrgSprayerPreset     preset)
{
	static const struct
	{
		LrgQuenchAgent agent;
		gdouble        rate, left;
		gfloat         speed, spread, reach;
	} presets[] = {
		{ LRG_QUENCH_AGENT_WATER_JET, 0.2, -1.0, 10.0f, 3.0f, 6.0f },
		{ LRG_QUENCH_AGENT_WATER_JET, 0.2, 6.0, 10.0f, 2.0f, 6.0f },
		{ LRG_QUENCH_AGENT_POWDER, 0.4, 6.0, 14.0f, 7.0f, 5.0f },
		{ LRG_QUENCH_AGENT_CO2, 0.3, 5.0, 12.0f, 9.0f, 2.5f },
		{ LRG_QUENCH_AGENT_FOAM, 0.25, 6.0, 9.0f, 4.0f, 5.0f },
		{ LRG_QUENCH_AGENT_WATER_JET, 5.0, -1.0, 25.0f, 1.5f, 28.0f }
	};

	self->preset = preset;
	if (!(self->told & (1u << PROP_AGENT)))
		self->agent = presets[preset].agent;
	if (!(self->told & (1u << PROP_RATE)))
		self->rate = presets[preset].rate;
	if (!(self->told & (1u << PROP_LEFT)))
		self->left = presets[preset].left;
	if (!(self->told & (1u << PROP_SPEED)))
		self->speed = presets[preset].speed;
	if (!(self->told & (1u << PROP_SPREAD)))
		self->spread = presets[preset].spread;
	if (!(self->told & (1u << PROP_REACH)))
		self->reach = presets[preset].reach;
}

static gfloat
apart (const gfloat *a,
       const gfloat *b)
{
	return sqrtf ((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* Gas and dust go straight on, what is heavy falls. */
static gboolean
is_heavy (LrgQuenchAgent agent)
{
	return agent != LRG_QUENCH_AGENT_POWDER && agent != LRG_QUENCH_AGENT_CO2;
}

/* The body of whoever holds it, or G_MAXUINT */
static guint
holder_of (LrgEntity3D *entity)
{
	guint i;

	for (i = 0; i < 6u && entity != NULL; i++, entity = lrg_entity3d_get_parent (entity))
	{
		LrgComponent *body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);

		if (body != NULL)
			return lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body));
	}
	return G_MAXUINT;
}

/* Until it hits something or has fallen apart */
static void
trace (LrgSprayerComponent *self,
       LrgWorld3D          *world,
       LrgEntity3D         *entity,
       Way                 *way)
{
	LrgDynamicsWorld *physics = lrg_world3d_ensure_physics (world);
	const guint       holder = holder_of (entity);
	const gfloat      dt = self->reach / (MAX (self->speed, 0.1f) * (gfloat) PIECES);
	gfloat            ahead[3], from[3], v[3];
	guint             i, k;

	memset (way, 0, sizeof *way);
	lrg_entity3d_get_forward (entity, ahead);
	lrg_entity3d_get_world_position (entity, from);
	for (k = 0; k < 3; k++)
	{
		way->points[0][k] = from[k] + BEGINS * ahead[k];
		v[k] = self->speed * ahead[k];
	}
	way->n = 1;
	for (i = 0; i < PIECES && !way->hits; i++)
	{
		gfloat   *to = way->points[i + 1u], step[3], length;
		LrgRayHit hit;

		for (k = 0; k < 3; k++)
			step[k] = v[k] * dt;
		if (is_heavy (self->agent))
		{
			step[1] -= 0.5f * 9.81f * dt * dt;
			v[1] -= 9.81f * dt;
		}
		if (physics != NULL && lrg_dynamics_world_raycast (physics, way->points[i], step, 1.0f, G_MAXUINT32, holder, &hit))
		{
			way->hits = TRUE;
			for (k = 0; k < 3; k++)
				step[k] *= hit.fraction;
		}
		for (k = 0; k < 3; k++)
			to[k] = way->points[i][k] + step[k];
		length = apart (to, way->points[i]);
		way->along[i + 1u] = way->along[i] + length;
		way->n++;
		if (way->along[i + 1u] >= self->reach)
			break;
	}
}

/* Whether nothing stands between a point of the way and a fire, but for what is at the fire */
static gboolean
is_free (LrgWorld3D   *world,
         const gfloat *from,
         const gfloat *to,
         gfloat        round,
         guint         holder)
{
	LrgDynamicsWorld *physics = lrg_world3d_ensure_physics (world);
	const gfloat      line[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
	const gfloat      length = apart (from, to);
	LrgRayHit         hit;

	if (physics == NULL || length <= round + 0.14f)
		return TRUE;
	return !lrg_dynamics_world_raycast (physics, from, line, (length - round - 0.12f) / length, G_MAXUINT32, holder, &hit);
}

/* The nearest that the way comes to a point; where that is, and how wide the cone is there */
static gfloat
get_nearest (const Way    *way,
             gfloat        slope,
             const gfloat *point,
             gfloat       *out_at,
             gfloat       *out_wide)
{
	gfloat best = G_MAXFLOAT;
	guint  i, k;

	for (i = 0; i + 1u < way->n; i++)
	{
		const gfloat *a = way->points[i], *b = way->points[i + 1u];
		gfloat        at[3], line = 0.0f, dot = 0.0f, t, wide, far;

		for (k = 0; k < 3; k++)
		{
			line += (b[k] - a[k]) * (b[k] - a[k]);
			dot += (b[k] - a[k]) * (point[k] - a[k]);
		}
		t = line > 1e-12f ? CLAMP (dot / line, 0.0f, 1.0f) : 0.0f;
		for (k = 0; k < 3; k++)
			at[k] = a[k] + t * (b[k] - a[k]);
		wide = MOUTH + slope * (way->along[i] + t * (way->along[i + 1u] - way->along[i]));
		far = apart (at, point) - wide;
		if (far < best)
		{
			best = far;
			memcpy (out_at, at, sizeof at);
			*out_wide = wide;
		}
	}
	return best;
}

/* How much of what is sprayed reaches a fire, 0 to 1 */
static gdouble
get_share (LrgSprayerComponent *self,
           LrgWorld3D          *world,
           const Way           *way,
           guint                holder,
           gfloat               slope,
           LrgFlameComponent   *flame,
           const LrgQuenchFire *fire,
           gdouble              across)
{
	const gfloat round = MAX (0.5f * (gfloat) across, 0.05f);
	const gdouble high = MAX (0.235 * lrg_det_pow (1e-3 * MAX (fire->watts, 1.0), 0.4) - 1.02 * across, 0.0);
	gfloat       foot[3], best = G_MAXFLOAT, wide = MOUTH, from[3] = { 0.0f, 0.0f, 0.0f };
	guint        i;
	gdouble      touch;

	(void) self;
	lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (flame)), foot);
	/* it has to get to its foot, or to the lowest part of the flames */
	for (i = 0; i < 3; i++)
	{
		const gfloat aim[3] = { foot[0], foot[1] + 0.15f * (gfloat) i * (gfloat) MIN (high, 3.0), foot[2] };
		gfloat       at[3] = { 0.0f, 0.0f, 0.0f }, w = MOUTH;
		const gfloat far = get_nearest (way, slope, aim, at, &w);

		if (far < best - 1e-4f)
		{
			best = far;
			wide = w;
			memcpy (from, at, sizeof at);
		}
	}
	touch = CLAMP ((gdouble) (round - best) / (2.0 * (gdouble) MIN (wide, round)), 0.0, 1.0);
	if (!(touch > 0.0) || !is_free (world, from, foot, round, holder))
		return 0.0;
	return touch * MIN ((gdouble) (round * round) / (gdouble) (wide * wide), 1.0);
}

/* How many burn round each point of the way */
typedef struct
{
	const Way *way;
	gfloat     round[PIECES + 1u];
	guint      n[PIECES + 1u];
} Cells;

static void
count_cell (const gdouble *position,
            const gchar   *material,
            gdouble        fuel_fraction,
            gpointer       user_data)
{
	Cells       *cells = user_data;
	const gfloat there[3] = { (gfloat) position[0], (gfloat) position[1], (gfloat) position[2] };
	guint        i;

	(void) material;
	(void) fuel_fraction;
	for (i = 0; i < cells->way->n; i++)
		if (apart (there, cells->way->points[i]) <= cells->round[i])
			cells->n[i]++;
}

/* The one that burns nearest to a point */
typedef struct
{
	const gdouble *from;
	gdouble        within;
	gdouble        far;
	gdouble        at[3];
} Nearest;

static void
find_nearest (const gdouble *position,
              const gchar   *material,
              gdouble        fuel_fraction,
              gpointer       user_data)
{
	Nearest      *best = user_data;
	const gdouble way[3] = { position[0] - best->from[0], position[1] - best->from[1], position[2] - best->from[2] };
	const gdouble far = sqrt (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);

	(void) material;
	(void) fuel_fraction;
	if (far > best->within || far >= best->far)
		return;
	best->far = far;
	memcpy (best->at, position, sizeof best->at);
}

/* What burns cell by cell where it lands, or on its way there: where the most of it is.  Returns how
 * many went out. */
static guint
fight_cells (LrgSprayerComponent *self,
             LrgWorld3D          *world,
             const Way           *way,
             gfloat               slope,
             gdouble              rate,
             gdouble              dt)
{
	LrgFireSystem *fires = lrg_fire_component_find (world);
	LrgQuenchFire  fire;
	Cells          cells;
	gdouble        size, least, takes, at[3];
	guint          i, k, best = 0, n = 0;

	if (fires == NULL || !(rate > 0.0) || lrg_fire_system_get_burning_count (fires) == 0)
		return 0;
	g_object_get (fires, "cell-size", &size, NULL);
	memset (&cells, 0, sizeof cells);
	cells.way = way;
	/* the cell that it hits, and those beside it that it splashes */
	for (i = 0; i < way->n; i++)
		cells.round[i] = MAX (MOUTH + slope * way->along[i], (gfloat) size);
	_lrg_fire_system_foreach_burning (fires, count_cell, &cells);
	for (i = 1; i < way->n; i++)
		if (cells.n[i] > cells.n[best])
			best = i;
	if (cells.n[best] == 0)
	{
		self->owed = 0.0;
		return 0;
	}
	for (k = 0; k < 3; k++)
		at[k] = (gdouble) way->points[best][k];
	lrg_quench_fire_init (&fire, LRG_QUENCH_FUEL_SOLIDS, (gdouble) cells.n[best] * BURNING_CELL_WATTS, 0.0);
	least = lrg_quench_get_critical (&fire, self->agent);
	if (self->agent == LRG_QUENCH_AGENT_POWDER || self->agent == LRG_QUENCH_AGENT_CO2)
	{
		/* a cloud has them all at once, as soon as it is thick enough */
		self->owed += MAX (rate / least - 1.0, 0.0) * dt / 0.7;
		if (self->owed < 1.0)
			return 0;
		self->owed = 0.0;
		return lrg_fire_system_extinguish (fires, at, (gdouble) cells.round[best], 5000.0);
	}
	/* A cell has no memory of how wet it is: so they go out one after the other, from where it lands,
	 * each when as much has come for it as a flame3d of its size would take. */
	if (self->agent == LRG_QUENCH_AGENT_SAND)
		takes = 30.0;
	else
		takes = 0.21;
	self->owed += MAX (rate - least, 0.0) * dt / (takes * fire.area / (gdouble) cells.n[best]);
	/* what falls where nothing burns is not kept for later */
	self->owed = MIN (self->owed, 64.0);
	while (self->owed >= 1.0)
	{
		Nearest next = { at, (gdouble) cells.round[best], G_MAXDOUBLE, { 0.0, 0.0, 0.0 } };

		_lrg_fire_system_foreach_burning (fires, find_nearest, &next);
		if (next.far == G_MAXDOUBLE)
			break;
		self->owed -= 1.0;
		n += lrg_fire_system_extinguish (fires, next.at, 0.0, 5000.0);
	}
	return n;
}

/* Carbon dioxide takes the place of the air there */
static void
fill (LrgSprayerComponent *self,
      LrgWorld3D          *world,
      LrgEntity3D         *entity,
      const Way           *way,
      gdouble              kg)
{
	const gfloat        *end = way->points[way->n > 2u ? way->n - 2u : 0u];
	LrgAirFlowComponent *air = _lrg_air_flow_component_seek (&self->flow, &self->flow_wait, world);

	/* it comes out at some 200 K and has mixed with a little air by then */
	if (air != NULL && lrg_air_flow_component_get_flow (air) != NULL && _lrg_room_fire_release (lrg_air_flow_component_get_flow (air), end, LRG_AIR_CARBON_DIOXIDE, kg, 240.0))
		return;
	if (lrg_substance_part_get_state (G_OBJECT (entity), LRG_FLAME_SYSTEM_AIR_OUTDOORS) == LRG_SUBSTANCE_SWITCH_ON)
		lrg_open_air_take (lrg_open_air_of (world), end, 0.4, 0.55 * kg, 0.0);
}

/* ==========================================================================
 * What is seen and heard
 * ========================================================================== */

static gfloat
luck (LrgSprayerComponent *self)
{
	return (gfloat) lrg_dsp_rng_unit (&self->rng);
}

static void
add_drop (LrgSprayerComponent *self,
          const Drop          *drop)
{
	if (self->drops->len < DROPS)
		g_array_append_vals (self->drops, drop, 1);
}

/* Those that leave the nozzle in this step */
static void
throw_drops (LrgSprayerComponent *self,
             const Way           *way,
             gfloat               slope,
             gfloat               dt)
{
	static const struct
	{
		guint  n;
		gfloat radius, grows, falls, drags, thick, dark, stays;
		guint8 lands;
	} looks[] = {
		{ 14u, 0.034f, 0.05f, 9.81f, 0.0f, 0.50f, 0.12f, 0.35f, 3u },     /* a jet, which splashes */
		{ 14u, 0.075f, 0.50f, 9.81f, 0.0f, 0.20f, 0.05f, 0.20f, 3u },     /* drops */
		{ 7u, 0.080f, 0.55f, 0.10f, 1.2f, 1.00f, -0.2f, 2.2f, 1u },     /* powder hangs in the air */
		{ 6u, 0.070f, 0.45f, 0.60f, 1.6f, 0.60f, -0.8f, 0.7f, 1u },     /* snow of carbon dioxide */
		{ 11u, 0.050f, 0.08f, 9.81f, 0.0f, 3.00f, -0.7f, 6.0f, 2u },     /* foam lies where it falls */
		{ 8u, 0.045f, 0.10f, 9.81f, 0.0f, 3.00f, 0.45f, 0.0f, 0u },     /* sand */
		{ 0u, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0u }
	};
	const guint  look = (guint) self->agent;
	const gfloat *a = way->points[0], *b = way->points[1];
	const gfloat  far = way->along[way->n - 1u], first = MAX (way->along[1], 1e-4f);
	/* a hose throws more than a bottle */
	const gfloat  large = CLAMP (powf ((gfloat) self->rate / 0.25f, 0.3f), 0.6f, 2.5f);
	guint         i, k;

	if (way->n < 2u)
		return;
	for (i = 0; i < looks[look].n; i++)
	{
		const gfloat late = ((gfloat) i + luck (self)) / (gfloat) looks[look].n * dt;
		Drop         drop;

		memset (&drop, 0, sizeof drop);
		for (k = 0; k < 3; k++)
		{
			const gfloat ahead = (b[k] - a[k]) / first;

			drop.speed[k] = self->speed * (ahead * (0.97f + 0.06f * luck (self)) + 0.7f * slope * (2.0f * luck (self) - 1.0f));
			drop.at[k] = a[k] + drop.speed[k] * late;
		}
		drop.radius = looks[look].radius * large * (0.7f + 0.6f * luck (self));
		drop.grows = looks[look].grows * large;
		drop.falls = looks[look].falls;
		drop.drags = looks[look].drags;
		drop.flies = MAX (far / MAX (self->speed, 0.1f) - late, 0.0f);
		/* what is slowed down by the air takes longer */
		if (drop.drags > 0.0f)
			drop.flies = drop.drags * drop.flies < 0.95f ? -logf (1.0f - drop.drags * drop.flies) / drop.drags : 3.0f / drop.drags;
		drop.life = drop.flies + looks[look].stays * (0.6f + 0.8f * luck (self));
		drop.lands = looks[look].lands;
		drop.thick = looks[look].thick;
		drop.dark = looks[look].dark;
		drop.seed = 64.0f * luck (self);
		add_drop (self, &drop);
	}
}

/* Steam over a fire that water gets to */
static void
throw_steam (LrgSprayerComponent *self,
             const gfloat        *at,
             gfloat               wide,
             gdouble              steam,
             gfloat               dt)
{
	Drop drop;

	/* a kg/s of it is as thick as sixty puffs a second */
	if ((gdouble) luck (self) > CLAMP (60.0 * steam, 0.05, 0.35) * 60.0 * (gdouble) dt)
		return;
	memset (&drop, 0, sizeof drop);
	drop.at[0] = at[0] + wide * (luck (self) - 0.5f);
	drop.at[1] = at[1] + 0.1f + 0.3f * luck (self);
	drop.at[2] = at[2] + wide * (luck (self) - 0.5f);
	drop.speed[0] = 0.4f * (luck (self) - 0.5f);
	drop.speed[1] = 1.2f + 0.8f * luck (self);
	drop.speed[2] = 0.4f * (luck (self) - 0.5f);
	drop.radius = CLAMP (0.35f * wide, 0.08f, 0.5f);
	drop.grows = 0.35f;
	drop.drags = 0.35f;
	drop.life = drop.flies = 1.6f + 1.2f * luck (self);
	drop.thick = 0.16f;
	drop.dark = -0.3f;
	drop.seed = 64.0f * luck (self);
	drop.lands = 1u;
	add_drop (self, &drop);
}

static void
move_drops (LrgSprayerComponent *self,
            gfloat               dt)
{
	guint i, k;

	for (i = self->drops->len; i-- > 0u;)
	{
		Drop          *drop = &g_array_index (self->drops, Drop, i);
		const gboolean flew = drop->age < drop->flies;

		drop->age += dt;
		if (drop->age >= drop->life)
		{
			g_array_remove_index_fast (self->drops, i);
			continue;
		}
		if (flew && drop->age >= drop->flies)
		{
			/* it is where the way ends */
			if (drop->lands == 3u)
			{
				for (k = 0; k < 3; k++)
					drop->speed[k] = 0.06f * drop->speed[k] + 2.6f * (luck (self) - (k == 1u ? 0.15f : 0.5f));
				drop->radius *= 1.4f;
				drop->grows = 0.5f;
				drop->thick *= 0.35f;
				continue;
			}
			for (k = 0; k < 3; k++)
				drop->speed[k] = (drop->lands == 1u ? 0.12f : 0.0f) * drop->speed[k] + (drop->lands == 1u ? 0.9f * (luck (self) - 0.5f) : 0.0f);
			drop->falls = 0.0f;
			drop->grows *= drop->lands == 1u ? 0.7f : 0.25f;
			if (drop->lands == 2u)
				drop->radius *= 1.8f;
		}
		drop->speed[1] -= drop->falls * dt;
		for (k = 0; k < 3; k++)
		{
			drop->speed[k] /= 1.0f + drop->drags * dt;
			drop->at[k] += drop->speed[k] * dt;
		}
		drop->radius += drop->grows * dt;
	}
}

/* A piece of its hiss, half a second long, softly in and out */
static void
make_hiss (LrgSprayerComponent *self,
           LrgWorld3D          *world,
           const gfloat        *at)
{
	const gdouble now = lrg_world3d_get_fixed_time (world);
	const guint   n = LRG_AIR_PULSE_RATE / 2;
	/* Pa at 1 m: 70 dB for a bottle of water, 90 for powder, 95 for carbon dioxide, a hose between
	 * them (guesses by ear) */
	const gdouble loud = (self->agent == LRG_QUENCH_AGENT_CO2 ? 1.1 : self->agent == LRG_QUENCH_AGENT_POWDER ? 0.6 : self->agent == LRG_QUENCH_AGENT_SAND ? 0.03 : 0.06) * sqrt (self->rate / 0.25) * (gdouble) self->loudness;
	/* water rushes lower than gas hisses */
	const gdouble slow = is_heavy (self->agent) ? 0.25 : 0.7, floor_ = is_heavy (self->agent) ? 0.02 : 0.12;

	if (!(loud > 0.0))
		return;
	if (self->hiss < now - 0.5)
		self->hiss = now;
	while (self->hiss <= now)
	{
		g_autofree gfloat    *samples = g_new (gfloat, n);
		g_autoptr(LrgAirPulse) pulse = NULL;
		gdouble               a = 0.0, b = 0.0;
		guint                 i;

		for (i = 0; i < n; i++)
		{
			const gdouble white = 2.0 * lrg_dsp_rng_unit (&self->rng) - 1.0;

			a += slow * (white - a);
			b += floor_ * (a - b);
			samples[i] = (gfloat) (2.5 * loud * (a - b) * sin (G_PI * ((gdouble) i + 0.5) / (gdouble) n));
		}
		pulse = lrg_air_pulse_new (LRG_AIR_PULSE_OTHER, samples, n, at, self->hiss);
		lrg_air_sound_bus_emit (lrg_air_sound_bus_get (world), pulse);
		self->hiss += 0.25;
	}
}

static void
lrg_sprayer_component_collect_render (LrgComponent  *component,
                                      LrgRenderList *list)
{
	LrgSprayerComponent *self = LRG_SPRAYER_COMPONENT (component);
	guint                i;

	if (self->drops->len == 0)
		return;
	_lrg_smoke_draw_begin (self->draw);
	for (i = 0; i < self->drops->len; i++)
	{
		const Drop *drop = &g_array_index (self->drops, Drop, i);
		SmokePuff   puff;

		memset (&puff, 0, sizeof puff);
		memcpy (puff.place, drop->at, sizeof puff.place);
		puff.radius = drop->radius;
		puff.thick = drop->thick * (drop->lands == 0u ? 1.0f : MIN ((drop->life - drop->age) / (0.5f * drop->life), 1.0f));
		puff.dark = drop->dark;
		puff.seed = drop->seed;
		_lrg_smoke_draw_add (self->draw, &puff);
	}
	_lrg_smoke_draw_collect (self->draw, component, list, 150.0f);
}

/* ==========================================================================
 * A step
 * ========================================================================== */

/* Something that is told when all is done */
typedef struct
{
	LrgEntity3D *on;           /* a reference, or NULL */
	guint        signal;
} News;

static void
free_news (gpointer data)
{
	News *news = data;

	g_clear_object (&news->on);
}

static void
add_news (GArray      *all,
          LrgEntity3D *on,
          guint        signal)
{
	const News news = { on != NULL ? g_object_ref (on) : NULL, signal };

	g_array_append_val (all, news);
}

/* Water does nothing to the flames of a well, but it cools the steel that would light them again. */
static void
cool_wells (LrgWorld3D *world,
            const Way  *way,
            gfloat      slope,
            gdouble     kg)
{
	g_autoptr(GPtrArray) wells = lrg_world3d_get_components_of_type (world, LRG_TYPE_BLOWOUT_COMPONENT);
	guint                i;

	for (i = 0; i < wells->len; i++)
	{
		LrgEntity3D *on = lrg_component_get_entity (LRG_COMPONENT (g_ptr_array_index (wells, i)));
		gfloat       there[3], at[3] = { 0.0f, 0.0f, 0.0f }, wide = MOUTH, far;

		if (on == NULL)
			continue;
		lrg_entity3d_get_world_position (on, there);
		/* its steel is below the mouth, some metre high */
		there[1] -= 0.4f;
		far = get_nearest (way, slope, there, at, &wide);
		if (far < 0.6f)
			_lrg_blowout_component_wet (g_ptr_array_index (wells, i), kg * (gdouble) MIN (0.36f / (wide * wide), 1.0f));
	}
}

static void
spray (LrgSprayerComponent *self,
       LrgWorld3D          *world,
       LrgEntity3D         *entity,
       gdouble              kg,
       gdouble              dt,
       GArray              *news)
{
	const gfloat           slope = (gfloat) (lrg_det_sin ((gdouble) self->spread * LRG_DET_PI / 180.0) / lrg_det_cos ((gdouble) self->spread * LRG_DET_PI / 180.0));
	const guint            holder = holder_of (entity);
	const gboolean         wets = self->agent <= LRG_QUENCH_AGENT_WATER_SPRAY;
	g_autoptr(GPtrArray)   flames = lrg_world3d_get_components_of_type (world, LRG_TYPE_FLAME_COMPONENT);
	g_autofree gdouble    *shares = g_new0 (gdouble, flames->len + 1u);
	gdouble                sum = 0.0, all;
	Way                    way;
	guint                  i;

	trace (self, world, entity, &way);
	for (i = 0; i < flames->len; i++)
	{
		LrgFlameComponent *flame = g_ptr_array_index (flames, i);
		LrgQuenchFire      fire;
		gdouble            across;
		gfloat             there[3];

		if (lrg_component_get_entity (LRG_COMPONENT (flame)) == NULL || !_lrg_flame_component_as_fought (flame, &fire, &across))
			continue;
		lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (flame)), there);
		/* most are too far off */
		if (apart (there, way.points[0]) > 2.0f * self->reach + (gfloat) across + 3.0f)
			continue;
		shares[i] = get_share (self, world, &way, holder, slope, flame, &fire, across);
		sum += shares[i];
	}
	/* what one fire gets another does not */
	all = 1.0 / MAX (sum, 1.0);
	for (i = 0; i < flames->len; i++)
	{
		LrgFlameComponent    *flame = g_ptr_array_index (flames, i);
		const LrgQuenchState *how = _lrg_flame_component_peek_fought (flame);
		LrgQuenchFire         fire;
		gdouble               across;

		if (!(shares[i] > 0.0) || !_lrg_flame_component_as_fought (flame, &fire, &across))
			continue;
		if (how->event == LRG_QUENCH_EVENT_DOWN)
			add_news (news, lrg_component_get_entity (LRG_COMPONENT (flame)), SIGNAL_QUENCHES);
		else if (how->event == LRG_QUENCH_EVENT_FLARES)
			add_news (news, lrg_component_get_entity (LRG_COMPONENT (flame)), SIGNAL_FLARES_UP);
		if (kg > 0.0)
		{
			lrg_flame_component_quench (flame, self->agent, shares[i] * all * kg);
			/* over burning liquids it is lost in the flames */
			if (wets && fire.fuel == LRG_QUENCH_FUEL_SOLIDS && !how->dead && (how->cool < 1.0 || !how->down))
			{
				gfloat at[3];

				lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (flame)), at);
				throw_steam (self, at, 0.6f, shares[i] * kg / dt, (gfloat) dt);
			}
		}
	}
	if (!(kg > 0.0))
		return;
	if (fight_cells (self, world, &way, slope, MAX (1.0 - sum, 0.0) * kg / dt, dt) > 0)
		add_news (news, NULL, SIGNAL_QUENCHES);
	if (self->agent == LRG_QUENCH_AGENT_CO2)
		fill (self, world, entity, &way, kg);
	if (wets)
		cool_wells (world, &way, slope, kg);
	throw_drops (self, &way, slope, (gfloat) dt);
	make_hiss (self, world, way.points[0]);
}

/* what the host of a match said of it */
static void
hear (LrgSprayerComponent *self,
      gfloat               step)
{
	AirNetTold told;

	while (_lrg_air_net_next_thing (LRG_COMPONENT (self), step, &told))
	{
		const gboolean was = self->on;

		if (_lrg_air_net_load (self, told.state) && was != self->on)
		{
			g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ON]);
			if (was && self->left == 0.0)
				g_signal_emit (self, signals[SIGNAL_EMPTY], 0);
		}
		_lrg_air_net_told_clear (&told);
	}
}

static void
lrg_sprayer_component_fixed_update (LrgComponent *component,
                                    gfloat        step)
{
	LrgSprayerComponent           *self = LRG_SPRAYER_COMPONENT (component);
	LrgWorld3D                    *world = lrg_component_get_world3d (component);
	LrgEntity3D                   *entity = lrg_component_get_entity (component);
	g_autoptr(LrgSprayerComponent) keep = NULL;
	g_autoptr(GArray)              news = NULL;
	gdouble                        kg = 0.0;
	gboolean                       empty = FALSE;
	guint                          i;

	if (world == NULL || entity == NULL || !(step > 0.0f))
		return;
	keep = g_object_ref (self);
	hear (self, step);
	if (lrg_component_get_world3d (component) != world || lrg_component_get_entity (component) != entity)
		return;
	move_drops (self, step);
	if (self->on && lrg_component_get_enabled (component))
	{
		kg = self->rate * (gdouble) step;
		self->after = 3u;
		if (self->left >= 0.0)
		{
			kg = MIN (kg, self->left);
			self->left -= kg;
			/* what a gauge cannot tell from nothing */
			if (self->left <= 1e-9)
			{
				self->left = 0.0;
				self->on = FALSE;
				empty = TRUE;
			}
		}
	}
	else if (self->after == 0)
		return;
	else
		self->after--;
	news = g_array_new (FALSE, FALSE, sizeof (News));
	g_array_set_clear_func (news, free_news);
	spray (self, world, entity, kg, (gdouble) step, news);
	/* who hears of it may take anything away, this too */
	for (i = 0; i < news->len; i++)
	{
		const News one = g_array_index (news, News, i);

		g_signal_emit (self, signals[one.signal], 0, one.on);
	}
	if (empty)
	{
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ON]);
		g_signal_emit (self, signals[SIGNAL_EMPTY], 0);
	}
}

gboolean
lrg_sprayer_component_get_landing (LrgSprayerComponent *self,
                                   gfloat              *out_point)
{
	LrgWorld3D  *world;
	LrgEntity3D *entity;
	Way          way;

	g_return_val_if_fail (LRG_IS_SPRAYER_COMPONENT (self), FALSE);
	g_return_val_if_fail (out_point != NULL, FALSE);
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	memset (out_point, 0, 3u * sizeof *out_point);
	if (world == NULL || entity == NULL)
		return FALSE;
	trace (self, world, entity, &way);
	memcpy (out_point, way.points[way.n - 1u], 3u * sizeof *out_point);
	return way.hits;
}

/* ==========================================================================
 * State
 * ========================================================================== */

#define STATE_VERSION 1u

static const gchar *
get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "sprayer3d";
}

static void
save_state (LrgSimStateful *stateful,
            LrgStateBuffer *buffer)
{
	LrgSprayerComponent *self = LRG_SPRAYER_COMPONENT (stateful);

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint8 (buffer, self->on ? 1u : 0u);
	lrg_state_buffer_write_uint8 (buffer, (guint8) self->after);
	lrg_state_buffer_write_double (buffer, self->left);
	lrg_state_buffer_write_double (buffer, self->owed);
}

static gboolean
load_state (LrgSimStateful  *stateful,
            LrgStateBuffer  *buffer,
            GError         **error)
{
	LrgSprayerComponent *self = LRG_SPRAYER_COMPONENT (stateful);
	const guint32        version = lrg_state_buffer_read_uint32 (buffer);
	const guint8         on = lrg_state_buffer_read_uint8 (buffer);
	const guint8         after = lrg_state_buffer_read_uint8 (buffer);
	const gdouble        left = lrg_state_buffer_read_double (buffer);
	const gdouble        owed = lrg_state_buffer_read_double (buffer);

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || on > 1u || after > 3u || !(fabs (left) <= 1e9) || !(owed >= 0.0) || owed > 64.0)
	{
		g_set_error (error, LRG_REPLAY_ERROR, version == STATE_VERSION ? LRG_REPLAY_ERROR_PARSE : LRG_REPLAY_ERROR_VERSION, "this is no state of a sprayer3d");
		return FALSE;
	}
	self->on = on != 0;
	self->after = after;
	self->left = left;
	self->owed = owed;
	return TRUE;
}

static void
lrg_sprayer_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = get_state_id;
	iface->save_state = save_state;
	iface->load_state = load_state;
}

SAVE_BY_STATE (LrgSprayerComponent, LRG_SPRAYER_COMPONENT, "sprayer3d")

/* ==========================================================================
 * GObject
 * ========================================================================== */

static gboolean
prewarm (LrgPrewarmable *prewarmable)
{
	return _lrg_smoke_draw_prewarm (LRG_SPRAYER_COMPONENT (prewarmable)->draw);
}

static void
lrg_sprayer_component_prewarmable_init (LrgPrewarmableInterface *iface)
{
	iface->prewarm = prewarm;
}

static void
lrg_sprayer_component_get_property (GObject    *object,
                                    guint       id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgSprayerComponent *self = LRG_SPRAYER_COMPONENT (object);

	switch (id)
	{
	case PROP_PRESET:   g_value_set_enum (value, (gint) self->preset); break;
	case PROP_AGENT:    g_value_set_enum (value, (gint) self->agent); break;
	case PROP_RATE:     g_value_set_double (value, self->rate); break;
	case PROP_LEFT:     g_value_set_double (value, self->left); break;
	case PROP_SPEED:    g_value_set_float (value, self->speed); break;
	case PROP_SPREAD:   g_value_set_float (value, self->spread); break;
	case PROP_REACH:    g_value_set_float (value, self->reach); break;
	case PROP_LOUDNESS: g_value_set_float (value, self->loudness); break;
	case PROP_ON:       g_value_set_boolean (value, self->on); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_sprayer_component_set_property (GObject      *object,
                                    guint         id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgSprayerComponent *self = LRG_SPRAYER_COMPONENT (object);

	switch (id)
	{
	case PROP_PRESET:   furnish (self, (LrgSprayerPreset) g_value_get_enum (value)); return;
	case PROP_AGENT:    self->agent = (LrgQuenchAgent) g_value_get_enum (value); break;
	case PROP_RATE:     self->rate = g_value_get_double (value); break;
	case PROP_LEFT:     self->left = g_value_get_double (value); break;
	case PROP_SPEED:    self->speed = g_value_get_float (value); break;
	case PROP_SPREAD:   self->spread = g_value_get_float (value); break;
	case PROP_REACH:    self->reach = g_value_get_float (value); break;
	case PROP_LOUDNESS: self->loudness = g_value_get_float (value); break;
	case PROP_ON:       self->on = g_value_get_boolean (value) && self->left != 0.0; break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
		return;
	}
	self->told |= 1u << id;
}

static void
lrg_sprayer_component_finalize (GObject *object)
{
	LrgSprayerComponent *self = LRG_SPRAYER_COMPONENT (object);

	g_array_unref (self->drops);
	g_clear_pointer (&self->draw, _lrg_smoke_draw_free);
	g_weak_ref_clear (&self->flow);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_sprayer_component_parent_class)->finalize (object);
}

static void
lrg_sprayer_component_class_init (LrgSprayerComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_sprayer_component_get_property;
	object_class->set_property = lrg_sprayer_component_set_property;
	object_class->finalize = lrg_sprayer_component_finalize;
	LRG_COMPONENT_CLASS (klass)->fixed_update = lrg_sprayer_component_fixed_update;
	LRG_COMPONENT_CLASS (klass)->collect_render = lrg_sprayer_component_collect_render;

	/**
	 * LrgSprayerComponent:preset:
	 *
	 * Sets all other properties but those that somebody has set.
	 *
	 * Since: 0.55
	 */
	properties[PROP_PRESET] = g_param_spec_enum ("preset", NULL, "What it is like", LRG_TYPE_SPRAYER_PRESET, LRG_SPRAYER_PRESET_NONE, rw);
	/**
	 * LrgSprayerComponent:agent:
	 *
	 * What comes out.  A blanket does not: for that there is lrg_flame_component_cover().
	 *
	 * Since: 0.55
	 */
	properties[PROP_AGENT] = g_param_spec_enum ("agent", NULL, "What comes out", LRG_TYPE_QUENCH_AGENT, LRG_QUENCH_AGENT_WATER_JET, rw);
	/**
	 * LrgSprayerComponent:rate:
	 *
	 * kg/s.
	 *
	 * Since: 0.55
	 */
	properties[PROP_RATE] = g_param_spec_double ("rate", NULL, "kg/s", 0.0, 1e4, 0.2, rw);
	/**
	 * LrgSprayerComponent:left:
	 *
	 * kg that are still in it, less than 0 for without end.
	 *
	 * Since: 0.55
	 */
	properties[PROP_LEFT] = g_param_spec_double ("left", NULL, "kg, less than 0 for without end", -1.0, 1e6, -1.0, rw);
	/**
	 * LrgSprayerComponent:speed:
	 *
	 * m/s with which it comes out: what is heavy falls the earlier the slower it is.
	 *
	 * Since: 0.55
	 */
	properties[PROP_SPEED] = g_param_spec_float ("speed", NULL, "m/s", 0.5f, 100.0f, 10.0f, rw);
	/**
	 * LrgSprayerComponent:spread:
	 *
	 * Degrees between its middle and its edge.
	 *
	 * Since: 0.55
	 */
	properties[PROP_SPREAD] = g_param_spec_float ("spread", NULL, "Degrees from its middle to its edge", 0.0f, 60.0f, 3.0f, rw);
	/**
	 * LrgSprayerComponent:reach:
	 *
	 * m along its way, after which it has fallen apart.
	 *
	 * Since: 0.55
	 */
	properties[PROP_REACH] = g_param_spec_float ("reach", NULL, "m", 0.1f, 200.0f, 6.0f, rw);
	/**
	 * LrgSprayerComponent:loudness:
	 *
	 * Of its hiss, 1 as such things are, 0 for silence.  An `air-sound3d` lets it be heard.
	 *
	 * Since: 0.55
	 */
	properties[PROP_LOUDNESS] = g_param_spec_float ("loudness", NULL, "Of its hiss", 0.0f, 100.0f, 1.0f, rw);
	/**
	 * LrgSprayerComponent:on:
	 *
	 * Whether it sprays now.  An empty one does not go on.
	 *
	 * Since: 0.55
	 */
	properties[PROP_ON] = g_param_spec_boolean ("on", NULL, "Whether it sprays", FALSE, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgSprayerComponent::quenches:
	 * @sprayer: the component
	 * @entity: (nullable): what has no flames any more, or %NULL for cells of a `fire3d`
	 *
	 * The last flame of something that it sprays went out.  Embers may still light it again:
	 * lrg_flame_component_get_phase() says #LRG_BURN_PHASE_STARVED then.
	 *
	 * Since: 0.55
	 */
	signals[SIGNAL_QUENCHES] = g_signal_new ("quenches", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LRG_TYPE_ENTITY3D);
	/**
	 * LrgSprayerComponent::flares-up:
	 * @sprayer: the component
	 * @entity: what burns
	 *
	 * What it throws on that fire makes it worse: water on fat, on petrol, on metal.
	 *
	 * Since: 0.55
	 */
	signals[SIGNAL_FLARES_UP] = g_signal_new ("flares-up", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LRG_TYPE_ENTITY3D);
	/**
	 * LrgSprayerComponent::empty:
	 * @sprayer: the component
	 *
	 * Nothing is left in it.
	 *
	 * Since: 0.55
	 */
	signals[SIGNAL_EMPTY] = g_signal_new ("empty", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_sprayer_component_init (LrgSprayerComponent *self)
{
	furnish (self, LRG_SPRAYER_PRESET_NONE);
	self->loudness = 1.0f;
	self->drops = g_array_new (FALSE, FALSE, sizeof (Drop));
	self->draw = _lrg_smoke_draw_new ();
	_lrg_smoke_draw_set_as_surfaces (self->draw);
	self->rng = lrg_dsp_rng_seed (0x7370726179ull);
	g_weak_ref_init (&self->flow, NULL);
	lrg_prewarm_track (LRG_PREWARMABLE (self));
}

LrgSprayerComponent *
lrg_sprayer_component_new (LrgSprayerPreset preset)
{
	return g_object_new (LRG_TYPE_SPRAYER_COMPONENT, "preset", preset, NULL);
}
