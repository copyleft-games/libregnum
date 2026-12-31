/* lrg-blowout-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What decides (how much comes, whether it burns, how hot its steel is, where its oil lands) is
 * worked out here on the processor.  The column, its flames and the drops are only seen.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-net-private.h"
#include "../air/lrg-air-flow-component-private.h"
#include "../air/lrg-air-flow-private.h"
#include "../air/lrg-air-surface-component.h"
#include "../core/lrg-detmath-private.h"
#include "../core/lrg-prewarm.h"
#include "../core/lrg-prewarmable.h"
#include "../destruction/lrg-destruction-private.h"
#include "../flame/lrg-flame-level-private.h"
#include "../graphics/lrg-hash-noise-private.h"
#include "../graphics/lrg-material.h"
#include "../liquid/lrg-liquid-component.h"
#include "../replay/lrg-replay.h"
#include "../scene/lrg-mesh-data.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-blowout-component.h"
#include "lrg-blowout-component-private.h"
#include "lrg-save-by-state-private.h"

#define BARREL     0.158987     /* m3 */
#define DROPS      1400u
#define DAY        86400.0
/* kg/(m2 s) that a large pool of crude oil burns (Babrauskas 1983) */
#define POOL_BURNS 0.040

typedef struct
{
	gfloat at[3];
	gfloat velocity[3];
	gfloat size;                 /* m, as it is drawn */
	gfloat falls;                /* m/s, at last */
	gfloat burns;                /* s that it still does */
} Drop;

struct _LrgBlowoutComponent
{
	LrgComponent parent_instance;

	LrgBlowoutSpec  spec;
	LrgBlowoutState state;
	gfloat          span[2];     /* m, across and up */
	gfloat          cell;
	gfloat          loudness;
	gfloat          brightness;
	gfloat          shine;
	gdouble         wet;         /* kg of water since the last step */
	gdouble         pool;        /* kg of oil that lie round it and may burn */
	guint32         steps;
	guint           round;
	gchar          *save_id;
	GWeakRef        air;
	guint           air_wait;

	/* what is only seen */
	GArray                   *drops;     /* Drop */
	guint32                   made;
	gfloat                    owed;
	LrgEntity3D              *looks[2];  /* dark ones, and ones that burn */
	LrgMeshRendererComponent *meshes[2];
};

static void lrg_blowout_component_stateful_init (LrgSimStatefulInterface *iface);
static void lrg_blowout_component_prewarmable_init (LrgPrewarmableInterface *iface);
static void saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgBlowoutComponent, lrg_blowout_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_blowout_component_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_PREWARMABLE, lrg_blowout_component_prewarmable_init))

enum
{
	PROP_0,
	PROP_BARRELS,
	PROP_GAS,
	PROP_BORE,
	PROP_STORE,
	PROP_METAL,
	PROP_LIT,
	PROP_WIDE,
	PROP_HIGH,
	PROP_CELL,
	PROP_LOUDNESS,
	PROP_BRIGHTNESS,
	PROP_SHINE,
	N_PROPS
};

enum
{
	SIGNAL_CAUGHT,
	SIGNAL_WENT_OUT,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

/* ==========================================================================
 * Drops, which are only seen
 * ========================================================================== */

static void
make_looks (LrgBlowoutComponent *self,
            LrgWorld3D          *world)
{
	guint i;

	for (i = 0; i < 2u; i++)
	{
		g_autoptr(LrgMaterial)            material = lrg_material_new ();
		g_autoptr(LrgAirSurfaceComponent) surface = lrg_air_surface_component_new (NULL);

		lrg_material_set_double_sided (material, TRUE);
		if (i == 0)
		{
			lrg_material_set_base_color (material, 0.030f, 0.020f, 0.012f, 1.0f);
			lrg_material_set_roughness (material, 0.25f);
		}
		else
		{
			lrg_material_set_shading_model (material, LRG_SHADING_MODEL_UNLIT);
			lrg_material_set_blend_mode (material, LRG_MATERIAL_BLEND_ADDITIVE);
			lrg_material_set_depth_write (material, FALSE);
			lrg_material_set_base_color (material, 1.0f, 0.75f, 0.22f, 1.0f);
			lrg_material_set_emission_color (material, 5.0f, 1.9f, 0.35f);
		}
		self->looks[i] = lrg_entity3d_new_with_name ("OilDrops");
		self->meshes[i] = lrg_mesh_renderer_component_new ();
		g_object_set (self->meshes[i], "cast-shadows", FALSE, NULL);
		lrg_mesh_renderer_component_set_material (self->meshes[i], G_OBJECT (material));
		lrg_air_surface_component_set_solid (surface, FALSE);
		lrg_entity3d_add_component (self->looks[i], LRG_COMPONENT (self->meshes[i]));
		lrg_entity3d_add_component (self->looks[i], LRG_COMPONENT (surface));
		lrg_entity3d_set_visible (self->looks[i], FALSE);
		lrg_world3d_add_entity (world, self->looks[i]);
	}
}

static void
drop_looks (LrgBlowoutComponent *self)
{
	guint i;

	for (i = 0; i < 2u; i++)
	{
		if (self->looks[i] != NULL && lrg_entity3d_get_world (self->looks[i]) != NULL)
			(void) lrg_world3d_remove_entity (lrg_entity3d_get_world (self->looks[i]), self->looks[i]);
		g_clear_object (&self->meshes[i]);
		g_clear_object (&self->looks[i]);
	}
	g_array_set_size (self->drops, 0);
}

static void
add_streak (GArray       *points,
            GArray       *corners,
            const Drop   *one,
            gfloat        dt)
{
	static const guint32 two[12] = { 0, 1, 2, 2, 1, 3, 4, 5, 6, 6, 5, 7 };
	const guint32        first = points->len / 3u;
	const gfloat         r = 0.5f * one->size;
	gfloat               back[3];
	guint                i, k;

	for (k = 0; k < 3; k++)
		back[k] = one->at[k] - 0.6f * dt * one->velocity[k];
	back[1] -= one->size;
	for (i = 0; i < 2u; i++)
	{
		const gfloat x = i == 0 ? r : 0.0f, z = i == 0 ? 0.0f : r;
		const gfloat leaf[12] = {
			one->at[0] - x, one->at[1], one->at[2] - z, one->at[0] + x, one->at[1], one->at[2] + z, back[0] - x, back[1], back[2] - z, back[0] + x, back[1], back[2] + z
		};

		g_array_append_vals (points, leaf, 12);
	}
	for (i = 0; i < 12u; i++)
	{
		const guint32 c = first + two[i];

		g_array_append_val (corners, c);
	}
}

static gfloat
luck (LrgBlowoutComponent *self,
      guint                which)
{
	return lrg_hash_unit (lrg_hash_2d (self->made, which, 71));
}

/* Large drops leave the column all the way up; each flies on by itself. */
static void
rain (LrgBlowoutComponent *self,
      const LrgBlowoutJet *jet,
      const gfloat        *m,
      const gfloat        *wind,
      gfloat               dt)
{
	GArray *points[2], *corners[2];
	guint   i, k;

	self->owed += (gfloat) MIN (90.0 * (1.0 - jet->mist) * jet->oil + 60.0 * MIN (jet->oil, 4.0), 700.0) * dt;
	for (; self->owed >= 1.0f; self->owed -= 1.0f, self->made++)
	{
		const gfloat round = 6.2832f * luck (self, 1), out = 0.16f * sqrtf (luck (self, 2));
		const gfloat fast = (gfloat) jet->speed * (0.35f + 0.55f * luck (self, 3));
		const gfloat own[3] = { out * cosf (round), 1.0f, out * sinf (round) };
		Drop         one;

		if (self->drops->len >= DROPS)
		{
			self->owed = 0.0f;
			break;
		}
		for (k = 0; k < 3; k++)
		{
			one.velocity[k] = fast * (own[0] * m[k] + own[1] * m[4u + k] + own[2] * m[8u + k]);
			one.at[k] = m[12u + k] + one.velocity[k] * dt * luck (self, 4);
		}
		one.size = 0.005f + 0.013f * luck (self, 5) * luck (self, 5);
		one.falls = 6.0f + 4.0f * luck (self, 6);
		one.burns = self->state.lit ? 0.4f + 3.0f * luck (self, 7) : 0.0f;
		g_array_append_val (self->drops, one);
	}
	for (i = 0; i < 2u; i++)
	{
		points[i] = g_array_new (FALSE, FALSE, sizeof (gfloat));
		corners[i] = g_array_new (FALSE, FALSE, sizeof (guint32));
	}
	for (i = self->drops->len; i-- > 0u;)
	{
		Drop  *one = &g_array_index (self->drops, Drop, i);
		gfloat away[3], speed = 0.0f;

		for (k = 0; k < 3; k++)
		{
			away[k] = one->velocity[k] - wind[k];
			speed += away[k] * away[k];
		}
		speed = sqrtf (speed);
		/* the drag that lets it fall as fast as it does in the end.  Within the column the air goes along:
		 * a fifth of it there is a guess */
		for (k = 0; k < 3; k++)
		{
			const gfloat drag = 9.81f * speed / (one->falls * one->falls) * (one->velocity[1] > 4.0f ? 0.2f : 1.0f);

			one->velocity[k] -= away[k] * MIN (drag * dt, 0.5f);
		}
		one->velocity[1] -= 9.81f * dt;
		for (k = 0; k < 3; k++)
			one->at[k] += one->velocity[k] * dt;
		one->burns -= dt;
		if (one->at[1] < m[13] - 1.2f)
		{
			g_array_remove_index_fast (self->drops, i);
			continue;
		}
		add_streak (points[one->burns > 0.0f ? 1 : 0], corners[one->burns > 0.0f ? 1 : 0], one, dt);
	}
	for (i = 0; i < 2u; i++)
	{
		lrg_entity3d_set_visible (self->looks[i], corners[i]->len > 0);
		if (corners[i]->len > 0)
		{
			g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new_from_triangles ((const gfloat *) (gpointer) points[i]->data, points[i]->len, (const guint32 *) (gpointer) corners[i]->data,
			                                                                corners[i]->len, NULL);

			if (mesh != NULL)
				lrg_mesh_renderer_component_set_mesh_data (self->meshes[i], mesh);
		}
		g_array_unref (points[i]);
		g_array_unref (corners[i]);
	}
}

/* ==========================================================================
 * A step
 * ========================================================================== */

/* Oil that falls back goes to the flood of the level, if there is one, and to the pool round it. */
static void
let_fall (LrgBlowoutComponent *self,
          LrgWorld3D          *world,
          const LrgBlowoutJet *jet,
          const gfloat        *at,
          const gfloat        *wind,
          gdouble              dt)
{
	const gdouble falls = (1.0 - jet->mist) * jet->oil * (self->state.lit ? 0.6 : 1.0) * dt;
	const guint64 dice = lrg_destruction_mix64 (0x6f696cull + self->steps);
	const gdouble a = (gdouble) (dice & 0xffffu) / 65536.0, b = (gdouble) ((dice >> 16) & 0xffffu) / 65536.0;
	/* spread as wide as a fifth of its height, and as far off as the wind takes drops of 7 m/s in the
	 * time that they fall */
	const gdouble round = 2.0 * LRG_DET_PI * a, far = (0.6 + 0.2 * jet->height) * sqrt (b), long_ = jet->height / 7.0;
	const gfloat  there[3] = { at[0] + (gfloat) (far * lrg_det_cos (round) + long_ * (gdouble) wind[0]), at[1] + 0.3f, at[2] + (gfloat) (far * lrg_det_sin (round) + long_ * (gdouble) wind[2]) };
	LrgComponent *found = NULL;
	g_autoptr(GPtrArray) floods = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_COMPONENT);
	guint         i;

	self->pool += falls;
	/* it burns off as fast as it is wide, a centimetre deep */
	if (self->state.lit)
		self->pool = MAX (self->pool - POOL_BURNS * self->pool / (0.01 * self->spec.density) * dt, 0.0);
	for (i = 0; i < floods->len && found == NULL; i++)
		found = g_ptr_array_index (floods, i);
	if (found != NULL && falls > 0.0)
	{
		LrgLiquidFlow *flow = lrg_liquid_component_get_flow (LRG_LIQUID_COMPONENT (found));

		if (flow != NULL)
			(void) lrg_liquid_flow_add_volume (flow, there, 0.5f, (gfloat) (falls / self->spec.density), NULL);
	}
}

static void
give_gas (LrgBlowoutComponent *self,
          FlameLevel          *level,
          const LrgBlowoutJet *jet,
          const gfloat        *m)
{
	const gdouble all = jet->oil * jet->mist + jet->gas;
	FlameGiver    giver;
	gdouble       wide;
	guint         k;

	memset (&giver, 0, sizeof giver);
	giver.key = self;
	giver.kind = LRG_FLAME_KIND_OIL;
	giver.own = TRUE;
	lrg_flame_fuel_init (&giver.fuel, LRG_FLAME_KIND_OIL);
	giver.fuel.heat = all > 0.0 ? jet->watts / all : giver.fuel.heat;
	/* 3 / (2 rho d) m2 for a kg of drops */
	giver.fuel.mist = MIN (1.5 / (self->spec.density * jet->drop), 12.0);
	/* a jet has more air in it than a pool */
	giver.fuel.smoke = 0.014;
	/* as wide as air with the push of the jet would be */
	wide = sqrt (jet->push / (LRG_DET_PI * 1.2)) / MAX (jet->speed, 1.0);
	giver.radius = (gfloat) MAX (wide, 0.05);
	giver.watts = giver.most = jet->watts;
	giver.cell = self->cell;
	giver.bright = self->brightness;
	giver.shine = self->shine;
	giver.loud = self->loudness;
	giver.span[0] = giver.span[2] = self->span[0] > 0.0f ? self->span[0] : (gfloat) CLAMP (0.75 * jet->flame, 6.0, 60.0);
	giver.span[1] = self->span[1] > 0.0f ? self->span[1] : (gfloat) CLAMP (1.35 * jet->flame, 10.0, 100.0);
	giver.blows = TRUE;
	giver.unlit = !self->state.lit;
	for (k = 0; k < 3; k++)
	{
		giver.at[k] = m[12u + k];
		giver.velocity[k] = m[4u + k] * (gfloat) jet->speed;
	}
	_lrg_flame_level_give (level, &giver);
	if (!self->state.lit || self->pool < 5.0)
		return;
	/* and the pool round its foot */
	{
		const gdouble area = MIN (self->pool / (0.01 * self->spec.density), 400.0);

		giver.key = &self->pool;
		giver.radius = (gfloat) sqrt (area / LRG_DET_PI);
		giver.watts = POOL_BURNS * area * giver.fuel.heat;
		giver.most = giver.watts;
		giver.blows = FALSE;
		giver.loud = 0.0f;
		_lrg_flame_level_give (level, &giver);
	}
}

void
_lrg_blowout_component_wet (LrgBlowoutComponent *self,
                            gdouble              kg)
{
	self->wet += kg;
}

/* With the water of hoses besides that which the game says */
static gboolean
step_core (LrgBlowoutComponent *self,
           gdouble              dt)
{
	const gdouble said = self->state.water;
	gboolean      again;

	self->state.water += self->wet / dt;
	self->wet = 0.0;
	again = lrg_blowout_step (&self->state, &self->spec, dt);
	self->state.water = said;
	return again;
}

/* what the host of a match said of it */
static void
hear (LrgBlowoutComponent *self,
      gfloat               step)
{
	AirNetTold told;

	while (_lrg_air_net_next_thing (LRG_COMPONENT (self), step, &told))
	{
		const gboolean was = self->state.lit;

		if (_lrg_air_net_load (self, told.state) && was != self->state.lit)
		{
			g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_LIT]);
			if (was)
				g_signal_emit (self, signals[SIGNAL_WENT_OUT], 0);
			else
				g_signal_emit (self, signals[SIGNAL_CAUGHT], 0, FALSE);
		}
		_lrg_air_net_told_clear (&told);
	}
}

static void
lrg_blowout_component_fixed_update (LrgComponent *component,
                                    gfloat        step)
{
	LrgBlowoutComponent           *self = LRG_BLOWOUT_COMPONENT (component);
	LrgWorld3D                    *world = lrg_component_get_world3d (component);
	LrgEntity3D                   *entity = lrg_component_get_entity (component);
	g_autoptr(LrgBlowoutComponent) keep = NULL;
	LrgAirFlowComponent           *air;
	LrgAirFlow                    *flow;
	FlameLevel                    *level;
	LrgBlowoutJet                  jet;
	LrgAirSample                   sample;
	gfloat                         m[16], over[3], wind[3] = { 0.0f, 0.0f, 0.0f };
	gboolean                       again;

	if (world == NULL || entity == NULL)
		return;
	keep = g_object_ref (self);
	hear (self, step);
	if (lrg_component_get_world3d (component) != world || lrg_component_get_entity (component) != entity)
		return;
	level = _lrg_flame_level_of (world, TRUE);
	_lrg_flame_level_turn (level, &self->round, step);
	if (!lrg_component_get_enabled (component))
		return;
	if (self->looks[0] == NULL)
		make_looks (self, world);
	lrg_entity3d_get_world_matrix (entity, m);
	over[0] = m[12];
	over[1] = m[13] + 6.0f;
	over[2] = m[14];
	air = _lrg_air_flow_component_seek (&self->air, &self->air_wait, world);
	flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	if (flow != NULL && _lrg_air_flow_sample_coarse (flow, over, &sample))
		memcpy (wind, sample.velocity, sizeof wind);
	self->steps++;
	again = step_core (self, (gdouble) step);
	if (again)
	{
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_LIT]);
		g_signal_emit (self, signals[SIGNAL_CAUGHT], 0, TRUE);
		if (lrg_component_get_world3d (component) != world || lrg_component_get_entity (component) != entity)
			return;
	}
	lrg_blowout_get_jet (&self->spec, &self->state, &jet);
	if (jet.oil > 0.0)
	{
		let_fall (self, world, &jet, m + 12, wind, (gdouble) step);
		give_gas (self, level, &jet, m);
	}
	rain (self, &jet, m, wind, step);
}

static void
lrg_blowout_component_world_exited (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	(void) world;
	drop_looks (LRG_BLOWOUT_COMPONENT (component));
}

gboolean
lrg_blowout_component_light (LrgBlowoutComponent *self)
{
	LrgBlowoutJet jet;

	g_return_val_if_fail (LRG_IS_BLOWOUT_COMPONENT (self), FALSE);
	lrg_blowout_get_jet (&self->spec, &self->state, &jet);
	if (self->state.lit || !(jet.oil > 0.0))
		return FALSE;
	self->state.lit = TRUE;
	self->state.dead = -1.0;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_LIT]);
	g_signal_emit (self, signals[SIGNAL_CAUGHT], 0, FALSE);
	return TRUE;
}

gboolean
lrg_blowout_component_put_out (LrgBlowoutComponent *self)
{
	g_return_val_if_fail (LRG_IS_BLOWOUT_COMPONENT (self), FALSE);
	if (!self->state.lit)
		return FALSE;
	self->state.lit = FALSE;
	self->state.dead = 0.0;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_LIT]);
	g_signal_emit (self, signals[SIGNAL_WENT_OUT], 0);
	return TRUE;
}

gboolean
_lrg_blowout_component_describe (LrgBlowoutComponent *self,
                                 LrgSnuffFire        *out)
{
	LrgBlowoutJet jet;

	if (!self->state.lit || !lrg_component_get_enabled (LRG_COMPONENT (self)))
		return FALSE;
	lrg_blowout_get_jet (&self->spec, &self->state, &jet);
	lrg_snuff_fire_init (out, jet.watts, self->spec.bore);
	out->hottest = self->state.kelvin;
	out->lights = self->spec.lights;
	return jet.watts > 0.0;
}

void
lrg_blowout_component_cool (LrgBlowoutComponent *self,
                            gdouble              water)
{
	g_return_if_fail (LRG_IS_BLOWOUT_COMPONENT (self));
	self->state.water = isfinite (water) ? MAX (water, 0.0) : 0.0;
}

void
lrg_blowout_component_get_spec (LrgBlowoutComponent *self,
                                LrgBlowoutSpec      *out)
{
	g_return_if_fail (LRG_IS_BLOWOUT_COMPONENT (self) && out != NULL);
	*out = self->spec;
}

void
lrg_blowout_component_get_state (LrgBlowoutComponent *self,
                                 LrgBlowoutState     *out)
{
	g_return_if_fail (LRG_IS_BLOWOUT_COMPONENT (self) && out != NULL);
	*out = self->state;
}

void
lrg_blowout_component_set_state (LrgBlowoutComponent   *self,
                                 const LrgBlowoutState *state)
{
	g_return_if_fail (LRG_IS_BLOWOUT_COMPONENT (self) && state != NULL);
	if (!isfinite (state->out) || !isfinite (state->kelvin) || !isfinite (state->water) || !isfinite (state->dead) || state->out < 0.0 || state->kelvin < 1.0)
		return;
	self->state = *state;
	self->state.lit = state->lit != FALSE;
	self->state.kelvin = MIN (state->kelvin, 1400.0);
}

/* ==========================================================================
 * State
 * ========================================================================== */

#define STATE_VERSION 1u

static const gchar *
get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "blowout3d";
}

static void
save_state (LrgSimStateful *stateful,
            LrgStateBuffer *buffer)
{
	LrgBlowoutComponent *self = LRG_BLOWOUT_COMPONENT (stateful);

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint8 (buffer, self->state.lit ? 1u : 0u);
	lrg_state_buffer_write_uint32 (buffer, self->steps);
	lrg_state_buffer_write_double (buffer, self->state.out);
	lrg_state_buffer_write_double (buffer, self->state.kelvin);
	lrg_state_buffer_write_double (buffer, self->state.water);
	lrg_state_buffer_write_double (buffer, self->state.dead);
	lrg_state_buffer_write_double (buffer, self->pool);
}

static gboolean
load_state (LrgSimStateful  *stateful,
            LrgStateBuffer  *buffer,
            GError         **error)
{
	LrgBlowoutComponent *self = LRG_BLOWOUT_COMPONENT (stateful);
	const guint32        version = lrg_state_buffer_read_uint32 (buffer);
	const guint8         lit = lrg_state_buffer_read_uint8 (buffer);
	const guint32        steps = lrg_state_buffer_read_uint32 (buffer);
	gdouble              values[5];
	gboolean             good = version == STATE_VERSION && lit < 2u;
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (values); i++)
		good = fabs (values[i] = lrg_state_buffer_read_double (buffer)) <= 1e12 && good;
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!good || values[0] < 0.0 || values[1] < 293.0 || values[1] > 1400.0 || values[2] < 0.0 || values[4] < 0.0)
	{
		g_set_error (error, LRG_REPLAY_ERROR, version == STATE_VERSION ? LRG_REPLAY_ERROR_PARSE : LRG_REPLAY_ERROR_VERSION, "this is no state of a blowout3d");
		return FALSE;
	}
	self->state.lit = lit != 0;
	self->steps = steps;
	self->state.out = values[0];
	self->state.kelvin = values[1];
	self->state.water = values[2];
	self->state.dead = values[3];
	self->pool = values[4];
	return TRUE;
}

static void
lrg_blowout_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = get_state_id;
	iface->save_state = save_state;
	iface->load_state = load_state;
}

SAVE_BY_STATE (LrgBlowoutComponent, LRG_BLOWOUT_COMPONENT, "blowout3d")

/* ==========================================================================
 * GObject
 * ========================================================================== */

static gboolean
prewarm (LrgPrewarmable *prewarmable)
{
	LrgWorld3D *world = lrg_component_get_world3d (LRG_COMPONENT (prewarmable));

	return world == NULL || _lrg_flame_level_prewarm (_lrg_flame_level_of (world, TRUE));
}

static void
lrg_blowout_component_prewarmable_init (LrgPrewarmableInterface *iface)
{
	iface->prewarm = prewarm;
}

static void
lrg_blowout_component_get_property (GObject    *object,
                                    guint       id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgBlowoutComponent *self = LRG_BLOWOUT_COMPONENT (object);

	switch (id)
	{
	case PROP_BARRELS:    g_value_set_double (value, self->spec.rate * DAY / BARREL); break;
	case PROP_GAS:        g_value_set_double (value, self->spec.gas); break;
	case PROP_BORE:       g_value_set_double (value, self->spec.bore); break;
	case PROP_STORE:      g_value_set_double (value, self->spec.store); break;
	case PROP_METAL:      g_value_set_double (value, self->spec.metal); break;
	case PROP_LIT:        g_value_set_boolean (value, self->state.lit); break;
	case PROP_WIDE:       g_value_set_float (value, self->span[0]); break;
	case PROP_HIGH:       g_value_set_float (value, self->span[1]); break;
	case PROP_CELL:       g_value_set_float (value, self->cell); break;
	case PROP_LOUDNESS:   g_value_set_float (value, self->loudness); break;
	case PROP_BRIGHTNESS: g_value_set_float (value, self->brightness); break;
	case PROP_SHINE:      g_value_set_float (value, self->shine); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_blowout_component_set_property (GObject      *object,
                                    guint         id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgBlowoutComponent *self = LRG_BLOWOUT_COMPONENT (object);

	switch (id)
	{
	case PROP_BARRELS:    self->spec.rate = g_value_get_double (value) * BARREL / DAY; break;
	case PROP_GAS:        self->spec.gas = g_value_get_double (value); break;
	case PROP_BORE:       self->spec.bore = g_value_get_double (value); break;
	case PROP_STORE:      self->spec.store = g_value_get_double (value); break;
	case PROP_METAL:      self->spec.metal = g_value_get_double (value); break;
	case PROP_LIT:
		self->state.lit = g_value_get_boolean (value);
		self->state.dead = -1.0;
		break;
	case PROP_WIDE:       self->span[0] = g_value_get_float (value); break;
	case PROP_HIGH:       self->span[1] = g_value_get_float (value); break;
	case PROP_CELL:       self->cell = g_value_get_float (value); break;
	case PROP_LOUDNESS:   self->loudness = g_value_get_float (value); break;
	case PROP_BRIGHTNESS: self->brightness = g_value_get_float (value); break;
	case PROP_SHINE:      self->shine = g_value_get_float (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	}
}

static void
lrg_blowout_component_finalize (GObject *object)
{
	LrgBlowoutComponent *self = LRG_BLOWOUT_COMPONENT (object);

	drop_looks (self);
	g_array_unref (self->drops);
	g_weak_ref_clear (&self->air);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_blowout_component_parent_class)->finalize (object);
}

static void
lrg_blowout_component_class_init (LrgBlowoutComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_blowout_component_get_property;
	object_class->set_property = lrg_blowout_component_set_property;
	object_class->finalize = lrg_blowout_component_finalize;
	LRG_COMPONENT_CLASS (klass)->fixed_update = lrg_blowout_component_fixed_update;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_blowout_component_world_exited;

	/**
	 * LrgBlowoutComponent:barrels:
	 *
	 * Of oil a day; one is 159 litres.
	 *
	 * Since: 0.55
	 */
	properties[PROP_BARRELS] = g_param_spec_double ("barrels", NULL, "Barrels of oil a day", 0.0, 1e6, 5000.0, rw);
	/**
	 * LrgBlowoutComponent:gas:
	 *
	 * m3 of gas for each m3 of oil, at the pressure of the air: 0 to 1000. It is what drives the
	 * oil out fast, and tears it into mist.
	 *
	 * Since: 0.55
	 */
	properties[PROP_GAS] = g_param_spec_double ("gas", NULL, "m3 of gas for each m3 of oil", 0.0, 10000.0, 100.0, rw);
	/**
	 * LrgBlowoutComponent:bore:
	 *
	 * m, inner width of the pipe.
	 *
	 * Since: 0.55
	 */
	properties[PROP_BORE] = g_param_spec_double ("bore", NULL, "m", 0.01, 2.0, 0.18, rw);
	/**
	 * LrgBlowoutComponent:store:
	 *
	 * m3 of oil that will come before it has no pressure left; 0 for no end.
	 *
	 * Since: 0.55
	 */
	properties[PROP_STORE] = g_param_spec_double ("store", NULL, "m3 of oil in all", 0.0, 1e12, 0.0, rw);
	/**
	 * LrgBlowoutComponent:metal:
	 *
	 * kg of steel at its mouth: more takes longer to get hot, and to cool.
	 *
	 * Since: 0.55
	 */
	properties[PROP_METAL] = g_param_spec_double ("metal", NULL, "kg of steel", 1.0, 1e6, 900.0, rw);
	/**
	 * LrgBlowoutComponent:lit:
	 *
	 * Whether it burns.
	 *
	 * Since: 0.55
	 */
	properties[PROP_LIT] = g_param_spec_boolean ("lit", NULL, "Whether it burns", FALSE, rw);
	/**
	 * LrgBlowoutComponent:wide:
	 *
	 * m across that its gas is worked out for; 0 for what its flames need.
	 *
	 * Since: 0.55
	 */
	properties[PROP_WIDE] = g_param_spec_float ("wide", NULL, "m", 0.0f, 200.0f, 0.0f, rw);
	/**
	 * LrgBlowoutComponent:high:
	 *
	 * m up that its gas is worked out for; 0 for what its flames need.
	 *
	 * Since: 0.55
	 */
	properties[PROP_HIGH] = g_param_spec_float ("high", NULL, "m", 0.0f, 300.0f, 0.0f, rw);
	/**
	 * LrgBlowoutComponent:cell:
	 *
	 * m, the edge of a cell of its gas; 0 for one that the card can do.
	 *
	 * Since: 0.55
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "m", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgBlowoutComponent:loudness:
	 *
	 * Of its roar, 1 as made.
	 *
	 * Since: 0.55
	 */
	properties[PROP_LOUDNESS] = g_param_spec_float ("loudness", NULL, "Of its roar", 0.0f, 100.0f, 1.0f, rw);
	/**
	 * LrgBlowoutComponent:brightness:
	 *
	 * Of its flames, 1 as made.
	 *
	 * Since: 0.55
	 */
	properties[PROP_BRIGHTNESS] = g_param_spec_float ("brightness", NULL, "Of its flames", 0.0f, 100.0f, 1.0f, rw);
	/**
	 * LrgBlowoutComponent:shine:
	 *
	 * Of the light that its flames throw on the level: 1 suits a night, 0.1 a day.
	 *
	 * Since: 0.55
	 */
	properties[PROP_SHINE] = g_param_spec_float ("shine", NULL, "Of the light on the level", 0.0f, 100.0f, 1.0f, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgBlowoutComponent::caught:
	 * @well: the component
	 * @again: whether its own hot steel lit it
	 *
	 * It burns from now on.
	 *
	 * Since: 0.55
	 */
	signals[SIGNAL_CAUGHT] = g_signal_new ("caught", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_BOOLEAN);
	/**
	 * LrgBlowoutComponent::went-out:
	 * @well: the component
	 *
	 * Its flames are gone; the oil still comes.
	 *
	 * Since: 0.55
	 */
	signals[SIGNAL_WENT_OUT] = g_signal_new ("went-out", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_blowout_component_init (LrgBlowoutComponent *self)
{
	lrg_blowout_spec_init (&self->spec);
	lrg_blowout_state_init (&self->state);
	self->loudness = self->brightness = self->shine = 1.0f;
	self->drops = g_array_new (FALSE, FALSE, sizeof (Drop));
	g_weak_ref_init (&self->air, NULL);
	lrg_prewarm_track (LRG_PREWARMABLE (self));
}

LrgBlowoutComponent *
lrg_blowout_component_new (gdouble barrels)
{
	return g_object_new (LRG_TYPE_BLOWOUT_COMPONENT, "barrels", isfinite (barrels) ? CLAMP (barrels, 0.0, 1e6) : 0.0, NULL);
}
