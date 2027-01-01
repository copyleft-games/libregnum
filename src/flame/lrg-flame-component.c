/* lrg-flame-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-net-private.h"
#include "../substance/lrg-substance-library.h"
#include "../substance/lrg-substance-parts.h"
#include "../core/lrg-detmath-private.h"
#include "../core/lrg-prewarm.h"
#include "../core/lrg-prewarmable.h"
#include "../destruction/lrg-destruction-private.h"
#include "../destruction/lrg-fire-component.h"
#include "../destruction/lrg-fire-system-private.h"
#include "../physics/lrg-dynamics.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../air/lrg-air-flow-component-private.h"
#include "../air/lrg-air-flow-private.h"
#include "../air/lrg-air-gas.h"
#include "../replay/lrg-replay.h"
#include "../replay/lrg-sim-stateful.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "lrg-flame-component-private.h"
#include "lrg-open-air.h"
#include "lrg-room-fire-private.h"
#include "lrg-flame-level-private.h"

struct _LrgFlameComponent
{
	LrgComponent parent_instance;

	LrgFlameKind kind;
	gdouble      watts;
	gfloat       burning;        /* share of it, now */
	gfloat       radius;
	gfloat       length;
	gfloat       cell;
	gfloat       brightness;
	gfloat       shine;
	gfloat       loudness;
	gfloat       embers;
	gboolean     lit;
	gchar       *material;
	gdouble      moisture;
	gchar       *salt;
	gboolean     stale;          /* fuel is to be made anew from these */
	gboolean     given;          /* fuel is what lrg_flame_component_set_fuel() said */
	gboolean     own;            /* its fuel is not that of its kind */
	LrgFlameKind own_kind;
	LrgFlameFuel fuel;
	guint        round;

	/* what decides, on the processor */
	gboolean     catches;
	gboolean     chars;
	gfloat       plain[4];       /* colour of what it is on, before it burnt */
	gfloat       black;          /* how black that is now, 0 to 1 */
	GWeakRef     skin;           /* LrgMeshRendererComponent */
	gdouble      growth;
	gdouble      mass;
	LrgBurnSpec  spec;
	LrgBurnState state;
	gboolean     begun;          /* the state was made from lit */
	gdouble      gives;          /* W, in the step before */
	gdouble      air;            /* share of its gas there was air for */
	gdouble      flux;           /* W/m2 on it */
	guint        wait;           /* steps until it looks round again */
	gdouble      owed;           /* brands that are still to be thrown */
	gdouble      thrown;         /* and those that were */
	gchar       *save_id;

	/* who fights it: with nobody all of it is as if it were not there */
	LrgQuenchFuel  fuel_class;
	LrgQuenchState quench;
	gboolean       fought;
	gdouble        spilt;        /* kg of burning liquid that is still to come down */
	guint          puddles;      /* that it made */

	GWeakRef     flow;           /* LrgAirFlowComponent */
	guint        flow_wait;
};

#define LOOKS_EVERY 12u          /* steps; how hot it is round it changes slowly */
#define SEES        (12.0)       /* m */
#define PUDDLES_MOST 6u
#define PUDDLE_KG    (0.12)

static void lrg_flame_component_stateful_init (LrgSimStatefulInterface *iface);
static void lrg_flame_component_saveable_init (LrgSaveableInterface    *iface);
static void lrg_flame_component_prewarmable_init (LrgPrewarmableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgFlameComponent, lrg_flame_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_flame_component_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_flame_component_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE, lrg_flame_component_prewarmable_init))

enum
{
	PROP_0,
	PROP_KIND,
	PROP_WATTS,
	PROP_BURNING,
	PROP_RADIUS,
	PROP_LENGTH,
	PROP_LIT,
	PROP_CELL,
	PROP_BRIGHTNESS,
	PROP_SHINE,
	PROP_LOUDNESS,
	PROP_EMBERS,
	PROP_MATERIAL,
	PROP_MOISTURE,
	PROP_SALT,
	PROP_CATCHES,
	PROP_GROWTH,
	PROP_MASS,
	PROP_PHASE,
	PROP_CHARS,
	PROP_FUEL_CLASS,
	N_PROPS
};

enum
{
	SIGNAL_CAUGHT,
	SIGNAL_WENT_OUT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static GParamSpec *properties[N_PROPS];

static void set_lit (LrgFlameComponent *self,
                     gboolean           lit);

/* The light of a salt in a flame, linear: by its name after the lines that it has in every
 * textbook of flame tests, how strong is a guess; or any colour as #rrggbb. */
static gboolean
read_salt (const gchar *text,
           gfloat      *out)
{
	static const struct { const gchar *name; gfloat color[3]; } salts[] = {
		{ "sodium", { 1.0f, 0.55f, 0.02f } }, { "calcium", { 1.0f, 0.25f, 0.04f } }, { "strontium", { 1.0f, 0.03f, 0.04f } },
		{ "lithium", { 1.0f, 0.02f, 0.12f } }, { "potassium", { 0.50f, 0.18f, 0.85f } }, { "barium", { 0.45f, 1.0f, 0.12f } },
		{ "copper", { 0.05f, 0.85f, 0.45f } }, { "boron", { 0.18f, 1.0f, 0.10f } }
	};
	guint i, k;

	if (text == NULL || *text == '\0')
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS (salts); i++)
		if (g_ascii_strcasecmp (text, salts[i].name) == 0)
		{
			memcpy (out, salts[i].color, sizeof salts[i].color);
			return TRUE;
		}
	if (text[0] == '#' && strlen (text) == 7u && strspn (text + 1, "0123456789abcdefABCDEF") == 6u)
	{
		const guint64 all = g_ascii_strtoull (text + 1, NULL, 16);

		for (k = 0; k < 3; k++)
		{
			const gfloat c = (gfloat) ((all >> (16u - 8u * k)) & 0xffu) / 255.0f;

			out[k] = c * c;
		}
		return TRUE;
	}
	g_log ("Libregnum-Flame", G_LOG_LEVEL_WARNING, "flame3d: no salt is called \"%s\"", text);
	return FALSE;
}

/* What burns, from the name of a material, its water and the salts in it. */
static void
make_fuel (LrgFlameComponent *self)
{
	g_autoptr(GError) error = NULL;
	LrgSubstance     *substance = NULL;
	gfloat            color[3];

	self->stale = FALSE;
	(void) lrg_burn_spec_init (&self->spec, NULL, self->watts, 0.0);
	if (self->given)
	{
		self->spec.heat = self->fuel.heat;
		return;
	}
	self->own = FALSE;
	self->own_kind = self->kind;
	lrg_flame_fuel_init (&self->fuel, self->kind);
	/* how long its mass lasts goes by what burns: petrol has three times the heat of wood */
	self->spec.heat = self->fuel.heat;
	if (self->material != NULL && *self->material != '\0')
	{
		substance = lrg_substance_library_get (lrg_substance_library_get_default (), self->material, &error);
		if (substance == NULL)
			g_log ("Libregnum-Flame", G_LOG_LEVEL_WARNING, "flame3d: %s", error->message);
		else if (lrg_flame_fuel_init_from_substance (&self->fuel, substance, self->moisture, &self->own_kind))
			self->own = TRUE;
		else
			g_log ("Libregnum-Flame", G_LOG_LEVEL_WARNING, "flame3d: %s does not burn", self->material);
		if (self->own)
			(void) lrg_burn_spec_init (&self->spec, substance, self->watts, self->moisture);
	}
	if (read_salt (self->salt, color))
	{
		guint k;

		for (k = 0; k < 3; k++)
			self->fuel.color[k] = color[k];
		self->own = TRUE;
	}
}

/* Whether nothing stands between two places, but for what is at them */
static gboolean
is_free (LrgWorld3D   *world,
         const gfloat *from,
         const gfloat *to,
         gfloat        round_from,
         gfloat        round_to)
{
	LrgDynamicsWorld *physics = lrg_world3d_ensure_physics (world);
	const gfloat      way[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
	const gfloat      length = sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
	const gfloat      near = round_from + 0.12f, far = round_to + 0.12f;
	gfloat            start[3];
	LrgRayHit         hit;
	guint             k;

	if (physics == NULL || length <= near + far + 0.02f)
		return TRUE;
	for (k = 0; k < 3; k++)
		start[k] = from[k] + way[k] * near / length;
	return !lrg_dynamics_world_raycast (physics, start, way, (length - near - far) / length, G_MAXUINT32, G_MAXUINT, &hit);
}

/* What lies about and burns, cell by cell, seen from one place */
typedef struct
{
	const gfloat *at;
	gdouble       radius;
	gdouble       sum;
} Cells;

static void
feel_cell (const gdouble *position,
           const gchar   *material,
           gdouble        fuel_fraction,
           gpointer       user_data)
{
	Cells        *cells = user_data;
	const gdouble way[3] = { position[0] - (gdouble) cells->at[0], position[1] - (gdouble) cells->at[1], position[2] - (gdouble) cells->at[2] };
	const gdouble apart = sqrt (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);

	(void) material;
	if (apart < SEES)
		cells->sum += lrg_burn_get_flux (BURNING_CELL_WATTS * CLAMP (4.0 * fuel_fraction, 0.15, 1.0), MAX (apart - cells->radius, 0.05));
}

/* The burning wood that a fire throws up comes down with the wind, and some of it still glows.
 * Where it lies on something, that is nearer to burning. */
static void
throw_brands (LrgFlameComponent *self,
              LrgWorld3D        *world,
              LrgFireSystem     *cells,
              LrgAirFlow        *flow,
              const gfloat      *at,
              gdouble            dt)
{
	g_autoptr(GPtrArray) all = NULL;
	const LrgFlameKind   kind = self->own ? self->own_kind : self->kind;
	gfloat               over[3] = { at[0], at[1] + 3.0f, at[2] }, wind[3] = { 0.0f, 0.0f, 0.0f };
	LrgAirSample         sample;
	gdouble              high;

	if (kind != LRG_FLAME_KIND_WOOD || !(self->embers > 0.0f) || !(self->gives > 2e4))
		return;
	/* one in thirty of the sparks that are seen: a guess */
	self->owed += 1e-5 * self->gives * (gdouble) self->embers * dt;
	if (self->owed < 1.0)
		return;
	if (flow != NULL)
		(void) (_lrg_air_flow_sample_coarse (flow, over, &sample) && memcpy (wind, sample.velocity, sizeof wind));
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_FLAME_COMPONENT);
	/* about twice as high as the flames, and down with 2.5 m/s, as thin pieces of bark do (guesses) */
	high = 2.0 * MAX (0.235 * lrg_det_pow (1e-3 * self->gives, 0.4) - 2.04 * (gdouble) self->radius, 0.3);
	while (self->owed >= 1.0)
	{
		const guint64 luck = lrg_destruction_mix64 ((guint64) self->thrown + 0x9e3779b97f4a7c15u * (guint64) (gint64) (1000.0f * (at[0] + 7.0f * at[2])));
		const gdouble a = (gdouble) (luck & 0xffffu) / 65536.0, b = (gdouble) ((luck >> 16) & 0xffffu) / 65536.0, c = (gdouble) ((luck >> 32) & 0xffffu) / 65536.0;
		const gdouble seconds = high * (0.4 + 1.2 * a) / 2.5;
		gfloat        falls[3], down[3] = { 0.0f, -40.0f, 0.0f };
		LrgRayHit     hit;
		guint         i;

		self->owed -= 1.0;
		self->thrown += 1.0;
		falls[0] = at[0] + (gfloat) (seconds * (gdouble) wind[0] + 1.4 * seconds * (b - 0.5));
		falls[1] = at[1] + (gfloat) high;
		falls[2] = at[2] + (gfloat) (seconds * (gdouble) wind[2] + 1.4 * seconds * (c - 0.5));
		for (i = 0; i < all->len; i++)
		{
			LrgFlameComponent *other = g_ptr_array_index (all, i);
			LrgEntity3D       *entity = lrg_component_get_entity (LRG_COMPONENT (other));
			gfloat             there[3], above[3];

			if (other == self || entity == NULL || !other->catches || !other->begun || other->state.phase != LRG_BURN_PHASE_COLD)
				continue;
			lrg_entity3d_get_world_position (entity, there);
			if ((falls[0] - there[0]) * (falls[0] - there[0]) + (falls[2] - there[2]) * (falls[2] - there[2]) > (other->radius + 0.15f) * (other->radius + 0.15f) || there[1] > falls[1])
				continue;
			above[0] = there[0];
			above[1] = falls[1];
			above[2] = there[2];
			/* three on dry pine light it, or so (a guess); wet it takes many */
			if (is_free (world, there, above, other->radius, 0.0f))
				other->state.dose = MIN (other->state.dose + 0.35 * 125e3 / MAX (other->spec.response, 1.0), 1.0);
		}
		if (cells != NULL && lrg_dynamics_world_raycast (lrg_world3d_ensure_physics (world), falls, down, 1.0f, G_MAXUINT32, G_MAXUINT, &hit))
		{
			const gdouble on[3] = { (gdouble) falls[0], (gdouble) (falls[1] + down[1] * hit.fraction), (gdouble) falls[2] };

			(void) lrg_fire_system_ignite (cells, on, 0.0, 700.0);
		}
	}
}

/* W/m2 that the other fires and the hot smoke of its room shine on it */
static gdouble
feel_heat (LrgFlameComponent *self,
           LrgWorld3D        *world,
           LrgFireSystem     *cells,
           LrgAirFlow        *flow,
           const gfloat      *at)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_FLAME_COMPONENT);
	gdouble              sum = flow != NULL ? _lrg_room_fire_get_flux (flow, at) : 0.0;
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		LrgFlameComponent *other = g_ptr_array_index (all, i);
		LrgEntity3D       *entity = lrg_component_get_entity (LRG_COMPONENT (other));
		gfloat             there[3];
		gdouble            apart, high, one;

		if (other == self || entity == NULL || !(other->gives > 0.0))
			continue;
		lrg_entity3d_get_world_position (entity, there);
		/* its flames stand above it: their middle is half as high as Heskestad has them */
		high = MAX (0.235 * lrg_det_pow (1e-3 * other->gives, 0.4) - 2.04 * (gdouble) other->radius, 0.0);
		there[1] += (gfloat) (0.5 * high);
		apart = sqrt (((gdouble) there[0] - (gdouble) at[0]) * ((gdouble) there[0] - (gdouble) at[0]) + ((gdouble) there[1] - (gdouble) at[1]) * ((gdouble) there[1] - (gdouble) at[1])
		              + ((gdouble) there[2] - (gdouble) at[2]) * ((gdouble) there[2] - (gdouble) at[2]));
		if (apart > SEES)
			continue;
		one = lrg_burn_get_flux (other->gives, MAX (apart - (gdouble) self->radius, 0.05));
		if (one > 200.0 && is_free (world, at, there, self->radius, other->radius))
			sum += one;
	}
	if (cells != NULL)
	{
		Cells seen = { at, (gdouble) self->radius, 0.0 };

		_lrg_fire_system_foreach_burning (cells, feel_cell, &seen);
		sum += MIN (seen.sum, 60e3);
	}
	return MIN (sum, 200e3);
}

/* The share of oxygen that there is in the open at @at.  What it burns goes up with its smoke, so
 * it is missing over it and downwind, not where it is itself. */
static gdouble
breathe (LrgFlameComponent *self,
         LrgWorld3D        *world,
         const gfloat      *at,
         gdouble            watts,
         gdouble            dt)
{
	LrgOpenAir   *air = lrg_open_air_of (world);
	const gdouble share = lrg_open_air_get_share (air, at);

	if (watts > 0.0)
	{
		const gdouble high = MAX (0.235 * lrg_det_pow (1e-3 * watts, 0.4) - 2.04 * (gdouble) self->radius, 0.2);
		gfloat        over[3] = { at[0], at[1] + (gfloat) high + 2.0f * self->radius, at[2] };

		/* 13.1 MJ for each kg of oxygen, of which 0.277 are in a m3; McCaffrey: 1.9 kW^0.2 m/s
		 * where the flames end */
		lrg_open_air_take (air, over, 0.5 * (gdouble) self->radius + 0.12 * high, watts * dt / 13.1e6 / 0.277, 1.9 * lrg_det_pow (1e-3 * watts, 0.2));
	}
	/* flames go out at 13 % of 21; below that nothing burns */
	return CLAMP ((share - 0.62) / 0.38, 0.0, 1.0);
}

/* The mesh that burns: on the same entity, or on the nearest above it */
static LrgMeshRendererComponent *
find_skin (LrgFlameComponent *self)
{
	LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgMeshRendererComponent *mesh = g_weak_ref_get (&self->skin);
	guint                     i;

	if (mesh != NULL)
	{
		/* the entity holds it */
		g_object_unref (mesh);
		return mesh;
	}
	for (i = 0; i < 3 && entity != NULL; i++, entity = lrg_entity3d_get_parent (entity))
	{
		mesh = LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT));
		if (mesh != NULL)
		{
			g_weak_ref_set (&self->skin, mesh);
			lrg_mesh_renderer_component_get_color (mesh, self->plain);
			return mesh;
		}
	}
	return NULL;
}

/* What burns gets black: by how much of it has burnt, and at once where flames are.  Only seen. */
static void
blacken (LrgFlameComponent *self)
{
	LrgMeshRendererComponent *mesh;
	gfloat                    black = (gfloat) self->state.grown;
	gfloat                    keeps;

	if (self->mass > 0.0)
		black = MAX (black, (gfloat) MIN (4.0 * self->state.burnt / self->mass, 1.0));
	/* a face that is about to catch fire is brown */
	black = MAX (black, 0.35f * (gfloat) (self->state.phase == LRG_BURN_PHASE_COLD ? self->state.dose * self->state.dose : 1.0));
	if (fabsf (black - self->black) < 0.01f)
		return;
	mesh = find_skin (self);
	if (mesh == NULL)
		return;
	/* what was black stays so when it is put out */
	self->black = MAX (black, self->state.phase == LRG_BURN_PHASE_COLD ? self->black : 0.0f);
	keeps = 1.0f - 0.94f * self->black;
	lrg_mesh_renderer_component_set_color (mesh, self->plain[0] * keeps, self->plain[1] * keeps, self->plain[2] * keeps, self->plain[3]);
}

static LrgQuenchFuel
class_of (LrgFlameComponent *self)
{
	if (self->fuel_class != LRG_QUENCH_FUEL_AUTO)
		return self->fuel_class;
	switch (self->own ? self->own_kind : self->kind)
	{
	case LRG_FLAME_KIND_GAS:
	case LRG_FLAME_KIND_METHANE:
		return LRG_QUENCH_FUEL_GAS;
	case LRG_FLAME_KIND_ALCOHOL:
	case LRG_FLAME_KIND_PETROL:
		return LRG_QUENCH_FUEL_LIQUID;
	case LRG_FLAME_KIND_OIL:
		return g_strcmp0 (self->material, "tallow") == 0 ? LRG_QUENCH_FUEL_FAT : LRG_QUENCH_FUEL_OIL;
	default:
		return LRG_QUENCH_FUEL_SOLIDS;
	}
}

gboolean
_lrg_flame_component_as_fought (LrgFlameComponent *self,
                                LrgQuenchFire     *out_fire,
                                gdouble           *out_wide)
{
	const gdouble thick = 2.0 * (gdouble) self->radius, wide = MAX (thick, (gdouble) self->length);

	if (!lrg_component_get_enabled (LRG_COMPONENT (self)) || !self->begun)
		return FALSE;
	lrg_quench_fire_init (out_fire, class_of (self), self->spec.watts, thick);
	/* long ones are as large as their slit */
	if (wide > thick && out_fire->fuel != LRG_QUENCH_FUEL_SOLIDS)
		out_fire->area = wide * thick;
	out_fire->flux = self->flux;
	*out_wide = wide;
	return TRUE;
}

const LrgQuenchState *
_lrg_flame_component_peek_fought (LrgFlameComponent *self)
{
	return &self->quench;
}

/* Whether it burns, or would if it had air or nobody fought it */
static gboolean
is_alight (LrgFlameComponent *self)
{
	if (self->begun && (self->catches || self->growth > 0.0 || self->mass > 0.0))
		return self->state.phase == LRG_BURN_PHASE_BURNING || self->state.phase == LRG_BURN_PHASE_STARVED;
	return self->lit;
}

static void
begin_fight (LrgFlameComponent *self)
{
	if (self->fought)
		return;
	self->fought = TRUE;
	/* what does not burn gets wet all the same */
	self->quench.down = self->quench.dead = !is_alight (self);
}

/* Burning liquid that water has thrown out: puddles beside it */
static void
spill (LrgFlameComponent *self,
       LrgWorld3D        *world,
       const gfloat      *at,
       gdouble            kg)
{
	LrgDynamicsWorld *physics = lrg_world3d_ensure_physics (world);

	self->spilt += kg;
	while (self->spilt >= PUDDLE_KG && self->puddles < PUDDLES_MOST)
	{
		const guint64                luck = lrg_destruction_mix64 ((guint64) self->puddles + 0x9e3779b97f4a7c15u * (guint64) (gint64) (1000.0f * (at[0] + 7.0f * at[2])));
		const gdouble                round = 2.0 * LRG_DET_PI * ((gdouble) self->puddles + 0.6 * (gdouble) (luck & 0xffffu) / 65536.0) / (gdouble) PUDDLES_MOST;
		const gdouble                far = MAX ((gdouble) self->radius, 0.5 * (gdouble) self->length) + 0.3 + 0.8 * (gdouble) ((luck >> 16) & 0xffffu) / 65536.0;
		g_autoptr(LrgEntity3D)       puddle = lrg_entity3d_new_with_name ("BurningPuddle");
		g_autoptr(LrgFlameComponent) flame = lrg_flame_component_new (self->own ? self->own_kind : self->kind, 9e4);
		gfloat                       there[3] = { at[0] + (gfloat) (far * lrg_det_cos (round)), at[1] + 0.4f, at[2] + (gfloat) (far * lrg_det_sin (round)) };
		const gfloat                 down[3] = { 0.0f, -6.0f, 0.0f };
		LrgRayHit                    hit;

		self->spilt -= PUDDLE_KG;
		self->puddles++;
		/* not through a wall */
		if (!is_free (world, at, there, self->radius, 0.0f))
			continue;
		if (physics != NULL && lrg_dynamics_world_raycast (physics, there, down, 1.0f, G_MAXUINT32, G_MAXUINT, &hit))
			there[1] -= 6.0f * hit.fraction;
		else
			there[1] = at[1];
		/* some twenty seconds of it, no longer hot enough to spit */
		g_object_set (flame, "radius", 0.25f, "mass", PUDDLE_KG, "fuel-class", LRG_QUENCH_FUEL_LIQUID, NULL);
		flame->puddles = PUDDLES_MOST;
		lrg_entity3d_add_component (puddle, LRG_COMPONENT (flame));
		lrg_entity3d_set_position (puddle, there);
		lrg_world3d_add_entity (world, puddle);
	}
	if (self->puddles >= PUDDLES_MOST)
		self->spilt = 0.0;
}

/* A step of the fight against it.  Returns how much of @want, what it would give by itself, it
 * gives. */
static gdouble
fight (LrgFlameComponent *self,
       LrgWorld3D        *world,
       LrgAirFlow        *flow,
       const gfloat      *at,
       gdouble            want,
       gdouble            dt)
{
	LrgQuenchFire fire;
	LrgQuenching  what;
	gdouble       wide;
	gboolean      was_dead = self->quench.dead;

	if (!_lrg_flame_component_as_fought (self, &fire, &wide))
		return 1.0;
	if (want > 0.0)
		fire.watts = want;
	/* embers and hot fat do not light in air that is too thin */
	if (self->quench.down && flow != NULL && _lrg_room_fire_ask (flow, at) < 0.6)
		self->quench.gas = MAX (self->quench.gas, 0.5);
	(void) lrg_quench_step (&self->quench, &fire, dt, &what);
	if (what.steam > 0.0 && flow != NULL)
		_lrg_room_fire_release (flow, at, LRG_AIR_WATER_VAPOUR, what.steam * dt, 373.0);
	if (what.spilt > 0.0)
		spill (self, world, at, what.spilt * dt);
	if (self->quench.dead && !was_dead)
	{
		const gdouble burnt = self->state.burnt;

		self->lit = FALSE;
		lrg_burn_state_init (&self->state, FALSE);
		self->state.burnt = burnt;
	}
	else if (was_dead && !(self->quench.cool > 0.0) && !(self->quench.cover > 0.0) && self->quench.foam < 1e-3 && self->quench.gas < 1e-3)
	{
		/* dry again */
		lrg_quench_state_init (&self->quench);
		self->fought = FALSE;
	}
	return what.flames;
}

/* How much of it burns in this step.  W */
static gdouble
live (LrgFlameComponent *self,
      LrgWorld3D        *world,
      const gfloat      *at,
      gdouble            dt)
{
	LrgAirFlowComponent *air = _lrg_air_flow_component_seek (&self->flow, &self->flow_wait, world);
	LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	const gboolean       lives = self->catches || self->growth > 0.0 || self->mass > 0.0;
	LrgFireSystem       *cells;
	LrgAirSample         sample;
	gfloat               near[3];
	gdouble              want, flux;
	LrgQuenchEvent       event = LRG_QUENCH_EVENT_NONE;

	if (!self->begun)
	{
		lrg_burn_state_init (&self->state, self->lit && !(self->growth > 0.0));
		if (self->lit)
			(void) lrg_burn_light (&self->state);
		self->begun = TRUE;
	}
	self->spec.watts = self->watts * (gdouble) self->burning;
	self->spec.growth = self->growth;
	self->spec.mass = self->mass;
	cells = _lrg_flames_are_on (G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self)))) ? lrg_fire_component_find (world) : NULL;
	if (self->wait == 0)
	{
		self->wait = LOOKS_EVERY;
		if (lives || self->fought)
			self->flux = feel_heat (self, world, cells, flow, at);
		/* and what can burn there, burns */
		if (cells != NULL && self->gives > 1e3)
		{
			const gdouble here[3] = { (gdouble) at[0], (gdouble) at[1], (gdouble) at[2] };

			(void) lrg_fire_system_ignite (cells, here, MIN ((gdouble) self->radius, 2.0), 1000.0);
		}
	}
	self->wait--;
	throw_brands (self, world, cells, flow, at, dt);
	if (lives)
	{
		want = lrg_burn_want (&self->state, &self->spec, self->flux);
	}
	else
		want = self->lit ? self->spec.watts : 0.0;
	flux = self->flux;
	if (self->fought)
	{
		const gdouble share = fight (self, world, flow, at, want, dt);

		event = self->quench.event;
		if (event == LRG_QUENCH_EVENT_DOWN || event == LRG_QUENCH_EVENT_AGAIN)
			self->lit = event == LRG_QUENCH_EVENT_AGAIN;
		want *= share;
		/* what is wet or covered does not get hot */
		flux *= (1.0 - self->quench.cool) * (1.0 - self->quench.cover) * (1.0 - self->quench.foam);
	}
	self->air = 1.0;
	if (flow != NULL && want > 0.0)
		self->air = _lrg_room_fire_burn (flow, at, want * dt, self->fuel.smoke * 13.1e6 / MAX (self->fuel.heat, 1e6), lives);
	else if (flow != NULL && lives)
		self->air = _lrg_room_fire_ask (flow, at);
	if (want > 0.0 && lrg_substance_part_get_state (G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self))), LRG_FLAME_SYSTEM_AIR_OUTDOORS) == LRG_SUBSTANCE_SWITCH_ON
	    && !(flow != NULL && _lrg_room_fire_find (flow, at, TRUE, near, &sample)))
		self->air *= breathe (self, world, at, want * self->air, dt);
	if (event == LRG_QUENCH_EVENT_DOWN || event == LRG_QUENCH_EVENT_AGAIN)
	{
		self->gives = want * self->air;
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_PHASE]);
		if (event == LRG_QUENCH_EVENT_AGAIN)
			g_signal_emit (self, signals[SIGNAL_CAUGHT], 0);
		else
			g_signal_emit (self, signals[SIGNAL_WENT_OUT], 0, FALSE);
		return self->gives;
	}
	/* embers that somebody has put the flames out of use up next to nothing */
	if (lives && !(self->fought && self->quench.down && !self->quench.dead))
	{
		const LrgBurnPhase was = self->state.phase;

		if (lrg_burn_step (&self->state, &self->spec, flux, self->air, dt))
		{
			const gboolean now = self->state.phase == LRG_BURN_PHASE_BURNING;

			self->lit = now;
			/* it burns in spite of the water */
			if (now && self->fought && self->quench.dead)
			{
				lrg_quench_state_init (&self->quench);
				self->fought = FALSE;
			}
			self->gives = want * self->air;
			g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_PHASE]);
			if (now)
				g_signal_emit (self, signals[SIGNAL_CAUGHT], 0);
			else if (was == LRG_BURN_PHASE_BURNING)
				g_signal_emit (self, signals[SIGNAL_WENT_OUT], 0, self->state.phase == LRG_BURN_PHASE_OUT);
		}
	}
	/* what glows without flames burns nothing that is seen */
	return lives && self->state.phase != LRG_BURN_PHASE_BURNING ? 0.0 : want * self->air;
}

/* what the host of a match said of it */
static void
hear (LrgFlameComponent *self,
      gfloat             step)
{
	AirNetTold told;

	while (_lrg_air_net_next_thing (LRG_COMPONENT (self), step, &told))
	{
		const LrgBurnPhase was = lrg_flame_component_get_phase (self);
		LrgBurnPhase       now;

		if (_lrg_air_net_load (self, told.state) && (now = lrg_flame_component_get_phase (self)) != was)
		{
			g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_PHASE]);
			if (now == LRG_BURN_PHASE_BURNING)
				g_signal_emit (self, signals[SIGNAL_CAUGHT], 0);
			else if (was == LRG_BURN_PHASE_BURNING)
				g_signal_emit (self, signals[SIGNAL_WENT_OUT], 0, now == LRG_BURN_PHASE_OUT);
		}
		_lrg_air_net_told_clear (&told);
	}
}

static void
lrg_flame_component_fixed_update (LrgComponent *component,
                                  gfloat        step)
{
	LrgFlameComponent *self = LRG_FLAME_COMPONENT (component);
	LrgWorld3D        *world = lrg_component_get_world3d (component);
	LrgEntity3D       *entity = lrg_component_get_entity (component);
	FlameLevel        *level = world != NULL ? _lrg_flame_level_of (world, TRUE) : NULL;
	FlameGiver         giver;
	gfloat             m[16];
	guint              k;

	if (level == NULL || entity == NULL)
		return;
	hear (self, step);
	if (lrg_component_get_world3d (component) != world || lrg_component_get_entity (component) != entity)
		return;
	_lrg_flame_level_turn (level, &self->round, step);
	if (!lrg_component_get_enabled (component))
	{
		self->gives = 0.0;
		return;
	}
	lrg_entity3d_get_world_matrix (entity, m);
	memset (&giver, 0, sizeof giver);
	giver.key = self;
	if (self->stale)
		make_fuel (self);
	giver.kind = self->own ? self->own_kind : self->kind;
	giver.radius = self->radius;
	giver.most = self->watts;
	giver.watts = self->gives = live (self, world, m + 12, (gdouble) step);
	/* what flares up needs a larger box: that for the most that can come of it */
	if (self->fought && self->gives > 1.5 * self->watts)
		giver.most = MAX (6.0 * self->watts, self->gives);
	if (self->chars && self->begun)
		blacken (self);
	/* who heard of it may have taken it away */
	if (lrg_component_get_world3d (component) != world || lrg_component_get_entity (component) != entity)
		return;
	giver.cell = self->cell;
	giver.bright = self->brightness;
	giver.shine = self->shine;
	giver.loud = self->loudness;
	giver.embers = self->embers;
	giver.own = self->own;
	if (self->own)
		giver.fuel = self->fuel;
	for (k = 0; k < 3; k++)
	{
		giver.at[k] = m[12u + k];
		giver.along[k] = 0.5f * self->length * m[k];
	}
	_lrg_flame_level_give (level, &giver);
}

static void
set_lit (LrgFlameComponent *self,
         gboolean           lit)
{
	self->lit = lit;
	if (self->fought)
	{
		if (lit)
			lrg_quench_state_init (&self->quench);
		self->fought = !lit;
		self->quench.down = self->quench.dead = !lit;
	}
	if (!self->begun)
		return;
	if (lit)
		(void) lrg_burn_light (&self->state);
	else if (self->state.phase != LRG_BURN_PHASE_OUT)
	{
		const gdouble burnt = self->state.burnt;

		/* what was burnt stays so, and it may catch fire again */
		lrg_burn_state_init (&self->state, FALSE);
		self->state.burnt = burnt;
	}
}

gboolean
lrg_flame_component_light (LrgFlameComponent *self)
{
	g_return_val_if_fail (LRG_IS_FLAME_COMPONENT (self), FALSE);
	if (self->begun && self->state.phase == LRG_BURN_PHASE_OUT)
		return FALSE;
	set_lit (self, TRUE);
	return TRUE;
}

void
lrg_flame_component_put_out (LrgFlameComponent *self)
{
	g_return_if_fail (LRG_IS_FLAME_COMPONENT (self));
	set_lit (self, FALSE);
	self->gives = 0.0;
}

gboolean
_lrg_flame_component_describe (LrgFlameComponent *self,
                               gdouble           *watts,
                               gdouble           *wide)
{
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)) || !(self->gives > 0.0))
		return FALSE;
	*watts = self->gives;
	*wide = MAX (2.0 * (gdouble) self->radius, (gdouble) self->length);
	return TRUE;
}

void
_lrg_flame_component_blow_out (LrgFlameComponent *self)
{
	const gboolean burnt = self->lit || self->state.phase == LRG_BURN_PHASE_BURNING;

	lrg_flame_component_put_out (self);
	if (burnt)
		g_signal_emit (self, signals[SIGNAL_WENT_OUT], 0, FALSE);
}

void
lrg_flame_component_quench (LrgFlameComponent *self,
                            LrgQuenchAgent     agent,
                            gdouble            kg)
{
	g_return_if_fail (LRG_IS_FLAME_COMPONENT (self));
	g_return_if_fail ((guint) agent < LRG_QUENCH_N_AGENTS);
	if (!(kg > 0.0) || !isfinite (kg))
		return;
	begin_fight (self);
	lrg_quench_give (&self->quench, agent, kg);
}

void
lrg_flame_component_cover (LrgFlameComponent *self,
                           gdouble            share)
{
	g_return_if_fail (LRG_IS_FLAME_COMPONENT (self));
	if (!self->fought && !(share > 0.0))
		return;
	begin_fight (self);
	lrg_quench_cover (&self->quench, share);
}

gboolean
lrg_flame_component_get_fought (LrgFlameComponent *self,
                                LrgQuenchState    *out_state)
{
	g_return_val_if_fail (LRG_IS_FLAME_COMPONENT (self), FALSE);
	if (out_state != NULL)
		*out_state = self->quench;
	return self->fought;
}

LrgBurnPhase
lrg_flame_component_get_phase (LrgFlameComponent *self)
{
	g_return_val_if_fail (LRG_IS_FLAME_COMPONENT (self), LRG_BURN_PHASE_COLD);
	/* no flames, but embers or fat that light again */
	if (self->fought && self->quench.down && !self->quench.dead)
		return LRG_BURN_PHASE_STARVED;
	if (!self->begun || !(self->catches || self->growth > 0.0 || self->mass > 0.0))
		return self->lit ? LRG_BURN_PHASE_BURNING : LRG_BURN_PHASE_COLD;
	return self->state.phase;
}

gdouble
lrg_flame_component_get_heat (LrgFlameComponent *self,
                              gdouble           *out_flux,
                              gdouble           *out_air,
                              gdouble           *out_burnt)
{
	g_return_val_if_fail (LRG_IS_FLAME_COMPONENT (self), 0.0);
	if (out_flux != NULL)
		*out_flux = self->flux;
	if (out_air != NULL)
		*out_air = self->air;
	if (out_burnt != NULL)
		*out_burnt = self->state.burnt;
	return self->gives;
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

/* 2 is what somebody fights, or fought; all others are still written as 1 */
#define STATE_VERSION 2u
#define NUMBERS       9u
#define FOUGHT        (LRG_QUENCH_N_AGENTS + 9u)

/* those of @quench, and what is still to come down */
static void
list_fought (LrgQuenchState  *quench,
             gdouble         *spilt,
             gdouble        **out)
{
	guint i;

	for (i = 0; i < LRG_QUENCH_N_AGENTS; i++)
		out[i] = &quench->gets[i];
	out[i++] = &quench->cool;
	out[i++] = &quench->foam;
	out[i++] = &quench->cover;
	out[i++] = &quench->back;
	out[i++] = &quench->gas;
	out[i++] = &quench->hot;
	out[i++] = &quench->splash;
	out[i++] = &quench->waits;
	out[i] = spilt;
}

static void
list_numbers (LrgFlameComponent *self,
              gdouble          **out)
{
	out[0] = &self->state.dose;
	out[1] = &self->state.grown;
	out[2] = &self->state.burnt;
	out[3] = &self->state.starved;
	out[4] = &self->gives;
	out[5] = &self->air;
	out[6] = &self->flux;
	out[7] = &self->owed;
	out[8] = &self->thrown;
}

static const gchar *
lrg_flame_component_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "flame3d";
}

static void
lrg_flame_component_save_state (LrgSimStateful *stateful,
                                LrgStateBuffer *buffer)
{
	LrgFlameComponent *self = LRG_FLAME_COMPONENT (stateful);
	gdouble           *numbers[NUMBERS];
	const gboolean     more = self->fought || self->puddles > 0 || self->spilt > 0.0;
	guint              i;

	list_numbers (self, numbers);
	lrg_state_buffer_write_uint32 (buffer, more ? STATE_VERSION : 1u);
	lrg_state_buffer_write_uint8 (buffer, (guint8) ((self->lit ? 1u : 0u) | (self->begun ? 2u : 0u) | ((guint) self->state.phase << 2)));
	lrg_state_buffer_write_uint32 (buffer, self->wait);
	for (i = 0; i < NUMBERS; i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
	if (more)
	{
		gdouble *fought[FOUGHT];

		list_fought (&self->quench, &self->spilt, fought);
		lrg_state_buffer_write_uint8 (buffer, (guint8) ((self->fought ? 1u : 0u) | (self->quench.down ? 2u : 0u) | (self->quench.dead ? 4u : 0u) | (self->quench.wild ? 8u : 0u) | ((guint) self->quench.event << 4)));
		lrg_state_buffer_write_uint32 (buffer, self->puddles);
		for (i = 0; i < FOUGHT; i++)
			lrg_state_buffer_write_double (buffer, *fought[i]);
	}
}

static gboolean
lrg_flame_component_load_state (LrgSimStateful  *stateful,
                                LrgStateBuffer  *buffer,
                                GError         **error)
{
	LrgFlameComponent *self = LRG_FLAME_COMPONENT (stateful);
	const guint32      version = lrg_state_buffer_read_uint32 (buffer);
	const guint8       flags = lrg_state_buffer_read_uint8 (buffer);
	const guint32      wait = lrg_state_buffer_read_uint32 (buffer);
	gdouble            values[NUMBERS];
	gdouble           *numbers[NUMBERS];
	gboolean           known = version == 1u || version == STATE_VERSION;
	gboolean           good = known && flags < 16u && wait <= LOOKS_EVERY;
	LrgQuenchState     quench;
	gdouble            spilt = 0.0;
	guint8             how = 0;
	guint32            puddles = 0;
	guint              i;

	for (i = 0; i < NUMBERS; i++)
		good = isfinite (values[i] = lrg_state_buffer_read_double (buffer)) && values[i] >= 0.0 && good;
	lrg_quench_state_init (&quench);
	if (version == STATE_VERSION)
	{
		gdouble *fought[FOUGHT];

		list_fought (&quench, &spilt, fought);
		how = lrg_state_buffer_read_uint8 (buffer);
		puddles = lrg_state_buffer_read_uint32 (buffer);
		for (i = 0; i < FOUGHT; i++)
			good = isfinite (*fought[i] = lrg_state_buffer_read_double (buffer)) && *fought[i] >= 0.0 && good;
		good = good && how < 64u && puddles <= PUDDLES_MOST && quench.cool <= 1.0 && quench.foam <= 1.0 && quench.cover <= 1.0 && quench.back <= 1.0;
		quench.down = (how & 2u) != 0;
		quench.dead = (how & 4u) != 0;
		quench.wild = (how & 8u) != 0;
		quench.event = (LrgQuenchEvent) (how >> 4);
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	/* doses and shares go from 0 to 1, and each brand that is owed is thrown in one step */
	if (!good || values[0] > 1.0 || values[1] > 1.0 || values[5] > 1.0 || values[2] > 1e9 || values[3] > 1e9 || values[4] > 1e12 || values[6] > 1e9 || values[7] > 1e4 || values[8] > 1e12 || spilt > 1e6)
	{
		g_set_error (error, LRG_REPLAY_ERROR, known ? LRG_REPLAY_ERROR_PARSE : LRG_REPLAY_ERROR_VERSION, "this is no state of a flame3d");
		return FALSE;
	}
	list_numbers (self, numbers);
	for (i = 0; i < NUMBERS; i++)
		*numbers[i] = values[i];
	self->lit = (flags & 1u) != 0;
	self->begun = (flags & 2u) != 0;
	self->state.phase = (LrgBurnPhase) (flags >> 2);
	self->wait = wait;
	self->quench = quench;
	self->fought = (how & 1u) != 0;
	self->spilt = spilt;
	self->puddles = puddles;
	return TRUE;
}

static void
lrg_flame_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_flame_component_get_state_id;
	iface->save_state = lrg_flame_component_save_state;
	iface->load_state = lrg_flame_component_load_state;
}

static const gchar *
lrg_flame_component_get_save_id (LrgSaveable *saveable)
{
	LrgFlameComponent *self = LRG_FLAME_COMPONENT (saveable);
	LrgEntity3D       *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "flame";
	g_free (self->save_id);
	self->save_id = g_strconcat ("flame-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_flame_component_save (LrgSaveable     *saveable,
                          LrgSaveContext  *context,
                          GError         **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(GBytes)         bytes = NULL;
	g_autofree gchar         *text = NULL;
	gconstpointer             data;
	gsize                     size;

	(void) error;
	lrg_flame_component_save_state (LRG_SIM_STATEFUL (saveable), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	data = g_bytes_get_data (bytes, &size);
	text = g_base64_encode (data, size);
	lrg_save_context_write_string (context, "flame", text);
	return TRUE;
}

static gboolean
lrg_flame_component_load (LrgSaveable     *saveable,
                          LrgSaveContext  *context,
                          GError         **error)
{
	const gchar              *text = lrg_save_context_read_string (context, "flame", NULL);
	g_autoptr(LrgStateBuffer) buffer = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	guchar                   *data;
	gsize                     size;

	if (text == NULL)
		return TRUE;
	data = g_base64_decode (text, &size);
	bytes = g_bytes_new_take (data, size);
	buffer = lrg_state_buffer_new_from_bytes (bytes);
	return lrg_flame_component_load_state (LRG_SIM_STATEFUL (saveable), buffer, error);
}

static void
lrg_flame_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_flame_component_get_save_id;
	iface->save = lrg_flame_component_save;
	iface->load = lrg_flame_component_load;
}

LrgFlame *
lrg_flame_component_get_flame (LrgFlameComponent *self)
{
	LrgWorld3D *world;
	FlameLevel *level;

	g_return_val_if_fail (LRG_IS_FLAME_COMPONENT (self), NULL);
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	level = world != NULL ? _lrg_flame_level_of (world, FALSE) : NULL;
	return level != NULL ? _lrg_flame_level_find (level, self) : NULL;
}

void
lrg_flame_component_set_fuel (LrgFlameComponent  *self,
                              const LrgFlameFuel *fuel)
{
	g_return_if_fail (LRG_IS_FLAME_COMPONENT (self));
	self->given = self->own = fuel != NULL && fuel->heat > 1e5;
	self->own_kind = self->kind;
	self->stale = !self->given;
	if (self->given)
		self->fuel = *fuel;
}

void
lrg_flame_component_set_detail (LrgWorld3D *world,
                                gfloat      detail)
{
	g_return_if_fail (LRG_IS_WORLD3D (world));
	g_return_if_fail (isfinite (detail));
	_lrg_flame_level_set_detail (_lrg_flame_level_of (world, TRUE), detail);
}

gfloat
lrg_flame_component_get_detail (LrgWorld3D *world)
{
	FlameLevel *level;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), 1.0f);
	level = _lrg_flame_level_of (world, FALSE);
	return level != NULL ? _lrg_flame_level_get_detail (level) : 1.0f;
}

void
lrg_flame_component_set_offline (LrgWorld3D *world,
                                 gboolean    offline)
{
	g_return_if_fail (LRG_IS_WORLD3D (world));
	_lrg_flame_level_set_offline (_lrg_flame_level_of (world, TRUE), offline);
}

static void
lrg_flame_component_get_property (GObject    *object,
                                  guint       id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgFlameComponent *self = LRG_FLAME_COMPONENT (object);

	switch (id)
	{
	case PROP_KIND:       g_value_set_enum (value, (gint) self->kind); break;
	case PROP_WATTS:      g_value_set_double (value, self->watts); break;
	case PROP_BURNING:    g_value_set_float (value, self->burning); break;
	case PROP_RADIUS:     g_value_set_float (value, self->radius); break;
	case PROP_LENGTH:     g_value_set_float (value, self->length); break;
	case PROP_LIT:        g_value_set_boolean (value, self->lit); break;
	case PROP_CELL:       g_value_set_float (value, self->cell); break;
	case PROP_BRIGHTNESS: g_value_set_float (value, self->brightness); break;
	case PROP_SHINE:      g_value_set_float (value, self->shine); break;
	case PROP_LOUDNESS:   g_value_set_float (value, self->loudness); break;
	case PROP_EMBERS:     g_value_set_float (value, self->embers); break;
	case PROP_MATERIAL:   g_value_set_string (value, self->material); break;
	case PROP_MOISTURE:   g_value_set_double (value, self->moisture); break;
	case PROP_SALT:       g_value_set_string (value, self->salt); break;
	case PROP_CATCHES:    g_value_set_boolean (value, self->catches); break;
	case PROP_CHARS:      g_value_set_boolean (value, self->chars); break;
	case PROP_GROWTH:     g_value_set_double (value, self->growth); break;
	case PROP_MASS:       g_value_set_double (value, self->mass); break;
	case PROP_FUEL_CLASS: g_value_set_enum (value, (gint) self->fuel_class); break;
	case PROP_PHASE:      g_value_set_enum (value, (gint) lrg_flame_component_get_phase (self)); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_flame_component_set_property (GObject      *object,
                                  guint         id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgFlameComponent *self = LRG_FLAME_COMPONENT (object);

	switch (id)
	{
	case PROP_KIND:       self->kind = (LrgFlameKind) g_value_get_enum (value); self->stale = TRUE; break;
	case PROP_WATTS:      self->watts = g_value_get_double (value); break;
	case PROP_BURNING:    self->burning = g_value_get_float (value); break;
	case PROP_RADIUS:     self->radius = g_value_get_float (value); break;
	case PROP_LENGTH:     self->length = g_value_get_float (value); break;
	case PROP_LIT:        set_lit (self, g_value_get_boolean (value)); break;
	case PROP_CELL:       self->cell = g_value_get_float (value); break;
	case PROP_BRIGHTNESS: self->brightness = g_value_get_float (value); break;
	case PROP_SHINE:      self->shine = g_value_get_float (value); break;
	case PROP_LOUDNESS:   self->loudness = g_value_get_float (value); break;
	case PROP_EMBERS:     self->embers = g_value_get_float (value); break;
	case PROP_MATERIAL:   g_free (self->material); self->material = g_value_dup_string (value); self->stale = TRUE; break;
	case PROP_MOISTURE:   self->moisture = g_value_get_double (value); self->stale = TRUE; break;
	case PROP_SALT:       g_free (self->salt); self->salt = g_value_dup_string (value); self->stale = TRUE; break;
	case PROP_CATCHES:    self->catches = g_value_get_boolean (value); break;
	case PROP_CHARS:      self->chars = g_value_get_boolean (value); break;
	case PROP_GROWTH:     self->growth = g_value_get_double (value); break;
	case PROP_MASS:       self->mass = g_value_get_double (value); break;
	case PROP_FUEL_CLASS: self->fuel_class = (LrgQuenchFuel) g_value_get_enum (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_flame_component_finalize (GObject *object)
{
	LrgFlameComponent *self = LRG_FLAME_COMPONENT (object);

	g_free (self->material);
	g_free (self->salt);
	g_free (self->save_id);
	g_weak_ref_clear (&self->flow);
	g_weak_ref_clear (&self->skin);
	G_OBJECT_CLASS (lrg_flame_component_parent_class)->finalize (object);
}

/* what nobody has put into a level yet has nothing to prepare */
static gboolean
lrg_flame_component_prewarm (LrgPrewarmable *prewarmable)
{
	LrgWorld3D *world = lrg_component_get_world3d (LRG_COMPONENT (prewarmable));

	return world == NULL || _lrg_flame_level_prewarm (_lrg_flame_level_of (world, TRUE));
}

static void
lrg_flame_component_prewarmable_init (LrgPrewarmableInterface *iface)
{
	iface->prewarm = lrg_flame_component_prewarm;
}

static void
lrg_flame_component_class_init (LrgFlameComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_flame_component_get_property;
	object_class->set_property = lrg_flame_component_set_property;
	object_class->finalize = lrg_flame_component_finalize;
	LRG_COMPONENT_CLASS (klass)->fixed_update = lrg_flame_component_fixed_update;

	/**
	 * LrgFlameComponent:kind:
	 *
	 * What burns: colour, soot and smoke go by it.
	 *
	 * Since: 0.54
	 */
	properties[PROP_KIND] = g_param_spec_enum ("kind", NULL, "What burns", LRG_TYPE_FLAME_KIND, LRG_FLAME_KIND_WOOD, rw);
	/**
	 * LrgFlameComponent:watts:
	 *
	 * Heat that it gives when all of it burns: 80 for a candle, 20000 for a log in a fire,
	 * 2000000 for a car.  Its box is made for that.
	 *
	 * Since: 0.54
	 */
	properties[PROP_WATTS] = g_param_spec_double ("watts", NULL, "W, when all of it burns", 0.0, 1e10, 20000.0, rw);
	/**
	 * LrgFlameComponent:burning:
	 *
	 * How much of it burns now, 0 to 1: for fires that grow and die down.
	 *
	 * Since: 0.54
	 */
	properties[PROP_BURNING] = g_param_spec_float ("burning", NULL, "Share that burns now", 0.0f, 1.0f, 1.0f, rw);
	/**
	 * LrgFlameComponent:radius:
	 *
	 * m, of a round one, or half as thick as a long one is.
	 *
	 * Since: 0.54
	 */
	properties[PROP_RADIUS] = g_param_spec_float ("radius", NULL, "m", 0.003f, 50.0f, 0.1f, rw);
	/**
	 * LrgFlameComponent:length:
	 *
	 * m along the X of its entity, for a log or a slit; 0 for a round one.
	 *
	 * Since: 0.54
	 */
	properties[PROP_LENGTH] = g_param_spec_float ("length", NULL, "m along X", 0.0f, 50.0f, 0.0f, rw);
	/**
	 * LrgFlameComponent:lit:
	 *
	 * Whether it burns.
	 *
	 * Since: 0.54
	 */
	properties[PROP_LIT] = g_param_spec_boolean ("lit", NULL, "Whether it burns", TRUE, rw);
	/**
	 * LrgFlameComponent:cell:
	 *
	 * m, how fine its flames are worked out; 0 for a twelfth of the width of the fire, or
	 * coarser where that would be too many.
	 *
	 * Since: 0.54
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "m of a cell, 0: by itself", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgFlameComponent:brightness:
	 *
	 * How bright its flames are drawn, 1 as they are.
	 *
	 * Since: 0.54
	 */
	properties[PROP_BRIGHTNESS] = g_param_spec_float ("brightness", NULL, "Of its flames", 0.0f, 100.0f, 1.0f, rw);
	/**
	 * LrgFlameComponent:shine:
	 *
	 * How much it lights the level: 1 by its heat, 0 for no light.
	 *
	 * Since: 0.54
	 */
	properties[PROP_SHINE] = g_param_spec_float ("shine", NULL, "Of its light on the level", 0.0f, 100.0f, 1.0f, rw);
	/**
	 * LrgFlameComponent:loudness:
	 *
	 * How loud it is, 1 as such a fire is, 0 for silence.  An `air-sound3d` lets it be heard.
	 *
	 * Since: 0.54
	 */
	properties[PROP_LOUDNESS] = g_param_spec_float ("loudness", NULL, "Of its sound", 0.0f, 100.0f, 1.0f, rw);
	/**
	 * LrgFlameComponent:embers:
	 *
	 * How many embers fly up, 1 for as many as such a fire has; gas and liquids have none.
	 *
	 * Since: 0.54
	 */
	properties[PROP_EMBERS] = g_param_spec_float ("embers", NULL, "How many embers", 0.0f, 20.0f, 1.0f, rw);
	/**
	 * LrgFlameComponent:material:
	 *
	 * The material that burns, by its name in the library (`pine`, `rubber`, `tallow`): heat, soot
	 * and smoke follow from it, and #LrgFlameComponent:kind does not count.  Empty for a kind.
	 *
	 * Since: 0.54
	 */
	properties[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "Name of the material that burns", NULL, rw);
	/**
	 * LrgFlameComponent:moisture:
	 *
	 * kg of water in each kg of that material when it is dry: 0.12 for seasoned wood, whose
	 * numbers have it in them already, 0.5 and more for green wood on top of that.
	 *
	 * Since: 0.54
	 */
	properties[PROP_MOISTURE] = g_param_spec_double ("moisture", NULL, "kg of water by kg, over what it has as a rule", 0.0, 3.0, 0.0, rw);
	/**
	 * LrgFlameComponent:salt:
	 *
	 * What colours the flame: `sodium`, `calcium`, `strontium`, `lithium`, `potassium`, `barium`,
	 * `copper`, `boron`, or a colour as `#rrggbb`.  Empty for none.
	 *
	 * Since: 0.54
	 */
	properties[PROP_SALT] = g_param_spec_string ("salt", NULL, "Salt that colours it, or #rrggbb", NULL, rw);
	/**
	 * LrgFlameComponent:catches:
	 *
	 * Whether it catches fire by what other fires and hot smoke shine on it, as its material does.
	 * With #LrgFlameComponent:lit unset it is a thing that does not burn yet.
	 *
	 * Since: 0.54
	 */
	properties[PROP_CATCHES] = g_param_spec_boolean ("catches", NULL, "Catches fire from what is hot", FALSE, rw);
	/**
	 * LrgFlameComponent:growth:
	 *
	 * s from its first flame until all of it burns: 75 for foam and curtains, 150 for a chair,
	 * 300 for solid wood (NFPA 204: ultra fast, fast, medium).  0 for at once.
	 *
	 * Since: 0.54
	 */
	properties[PROP_GROWTH] = g_param_spec_double ("growth", NULL, "s until all of it burns", 0.0, 36000.0, 0.0, rw);
	/**
	 * LrgFlameComponent:mass:
	 *
	 * kg that can burn: then it dies down and is out.  0 for without end.
	 *
	 * Since: 0.54
	 */
	properties[PROP_MASS] = g_param_spec_double ("mass", NULL, "kg that can burn", 0.0, 1e9, 0.0, rw);
	/**
	 * LrgFlameComponent:chars:
	 *
	 * Whether the mesh of its entity, or of the one above it, gets black as it burns.
	 *
	 * Since: 0.54
	 */
	properties[PROP_CHARS] = g_param_spec_boolean ("chars", NULL, "Its mesh gets black", FALSE, rw);
	/**
	 * LrgFlameComponent:fuel-class:
	 *
	 * What it is to who fights it.  %LRG_QUENCH_FUEL_AUTO goes by its kind or material: `tallow` is fat,
	 * other oil is diesel.  A pan in a kitchen is `fat`.
	 *
	 * Since: 0.55
	 */
	properties[PROP_FUEL_CLASS] = g_param_spec_enum ("fuel-class", NULL, "What it is to who fights it", LRG_TYPE_QUENCH_FUEL, LRG_QUENCH_FUEL_AUTO, rw);
	/**
	 * LrgFlameComponent:phase:
	 *
	 * What it does now.
	 *
	 * Since: 0.54
	 */
	properties[PROP_PHASE] = g_param_spec_enum ("phase", NULL, "What it does", LRG_TYPE_BURN_PHASE, LRG_BURN_PHASE_BURNING, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);
	/**
	 * LrgFlameComponent::caught:
	 * @self: a thing
	 *
	 * It burns: by what shone on it, or again because air came back.
	 *
	 * Since: 0.54
	 */
	signals[SIGNAL_CAUGHT] = g_signal_new ("caught", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	/**
	 * LrgFlameComponent::went-out:
	 * @self: a thing
	 * @burnt: whether nothing is left of it; else it had no air
	 *
	 * Since: 0.54
	 */
	signals[SIGNAL_WENT_OUT] = g_signal_new ("went-out", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_BOOLEAN);
}

static void
lrg_flame_component_init (LrgFlameComponent *self)
{
	self->watts = 20000.0;
	self->stale = TRUE;
	self->air = 1.0;
	lrg_quench_state_init (&self->quench);
	g_weak_ref_init (&self->flow, NULL);
	g_weak_ref_init (&self->skin, NULL);
	lrg_prewarm_track (LRG_PREWARMABLE (self));
	self->burning = 1.0f;
	self->radius = 0.1f;
	self->lit = TRUE;
	self->brightness = 1.0f;
	self->shine = 1.0f;
	self->loudness = 1.0f;
	self->embers = 1.0f;
}

LrgFlameComponent *
lrg_flame_component_new (LrgFlameKind kind,
                         gdouble      watts)
{
	return g_object_new (LRG_TYPE_FLAME_COMPONENT, "kind", kind, "watts", CLAMP (watts, 0.0, 1e10), NULL);
}
