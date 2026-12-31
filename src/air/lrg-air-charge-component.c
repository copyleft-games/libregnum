/* lrg-air-charge-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../explosive/lrg-casing-private.h"
#include "../substance/lrg-substance-parts.h"
#include "../explosive/lrg-snuff-private.h"
#include "../flame/lrg-flame-level-private.h"
#include "lrg-air-charge-component.h"
#include "lrg-air-flow-component-private.h"
#include "lrg-air-flow-private.h"
#include "lrg-air-grid.h"
#include "lrg-air-pane-component-private.h"
#include "lrg-air-share-private.h"
#include "lrg-air-sound-bus.h"
#include "lrg-air-pulse.h"
#include "lrg-air-surface-component.h"
#include "../audio/lrg-audio-dsp-private.h"
#include "../world3d/lrg-world3d.h"
#include "../core/lrg-detmath-private.h"
#include "../graphics/lrg-material.h"
#include "../ground/lrg-ground-component.h"
#include "../particles/lrg-particle-system.h"
#include "../world3d/components/lrg-light-component.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "lrg-air-net-private.h"
#include "lrg-air-save-private.h"

#define CELL (0.25f)       /* m, of its own grid */
#define WIDE (32.0f)       /* m: from here on of twice that, or it takes seconds */
#define LIFT (0.1f)        /* m a charge on the ground is held over it, to see */

struct _LrgAirChargeComponent
{
	LrgComponent    parent_instance;
	gdouble         mass;
	gchar          *explosive;
	gboolean        on_ground;
	gdouble         fuse;
	gdouble         damage;
	gdouble         walls;
	gdouble         echo;

	gboolean        started;
	gboolean        restored;        /* a saved game has said what the fuse does */
	gboolean        by_fuse;         /* lit by the property, for as long as "fuse" says */
	gboolean        armed;
	gboolean        gone;
	gdouble         delay;           /* s, until the clock is known */
	gdouble         when;            /* on the level's fixed clock */
	AirShare       *share;
	LrgAirSnapshot *snapshot;        /* the game's */
	LrgBlastField  *field;
	GArray         *panes;           /* Doomed */
	LrgEntity3D    *flash;
	gdouble         flash_until;
	gchar          *casing;
	gdouble         jet;
	guint           flame_round;
};

/* A pane that the wave breaks when it gets there. */
typedef struct
{
	LrgAirPaneComponent *pane;       /* ref */
	gdouble              when;
	gdouble              pressure;   /* along the axis through it */
	gfloat               velocity[3];
} Doomed;

G_DEFINE_FINAL_TYPE (LrgAirChargeComponent, lrg_air_charge_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_MASS,
	PROP_EXPLOSIVE,
	PROP_ON_GROUND,
	PROP_FUSE,
	PROP_DAMAGE,
	PROP_WALLS,
	PROP_ECHO,
	PROP_LIT,
	PROP_CASING,
	PROP_JET,
	N_PROPS
};

enum
{
	SIGNAL_EXPLODED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

/* the walls around, once: later only what changed is read */
static void
look_around (LrgAirChargeComponent *self,
             LrgWorld3D            *world,
             const gfloat          *at)
{
	gfloat reach = (gfloat) self->walls;
	gfloat min[3];
	gfloat size[3];

	if (self->snapshot != NULL || self->walls <= 0.0)
		return;
	if (self->share == NULL)
	{
		min[0] = at[0] - reach;
		min[1] = at[1] - MIN (reach, 3.0f);
		min[2] = at[2] - reach;
		size[0] = size[2] = 2.0f * reach;
		size[1] = MIN (reach, 3.0f) + 0.5f * reach;
		self->share = _lrg_air_share_join (world, min, size, reach > WIDE ? 2.0f * CELL : CELL, TRUE);
	}
	/* also in the same moment: its own shape has just gone */
	_lrg_air_share_sync (self->share, TRUE);
}

static void
doomed_clear (gpointer data)
{
	g_clear_object (&((Doomed *) data)->pane);
}

/* Which panes of the level will break, and when. */
static void
doom_panes (LrgAirChargeComponent *self,
            LrgWorld3D            *world,
            const gfloat          *at,
            gdouble                tnt)
{
	g_autoptr(GPtrArray) panes = lrg_world3d_get_components_of_type (world, LRG_TYPE_AIR_PANE_COMPONENT);
	guint64              luck = lrg_dsp_rng_seed ((guint64) (self->when * 48000.0) + 1u);
	guint                i;
	guint                k;

	self->panes = g_array_new (FALSE, TRUE, sizeof (Doomed));
	g_array_set_clear_func (self->panes, doomed_clear);
	for (i = 0; i < panes->len; i++)
	{
		LrgAirPaneComponent *pane = g_ptr_array_index (panes, i);
		const gdouble        throw = lrg_dsp_rng_unit (&luck);
		g_autoptr(GPtrArray) waves = NULL;
		LrgBlastWave        *wave;
		gfloat               middle[3];
		gfloat               normal[3];
		gfloat               front[3];
		gfloat               way[3];
		gfloat               far = 0.0f;
		gfloat               across = 0.0f;
		gdouble              area;
		gdouble              weaker;
		LrgBlastWave         open;
		Doomed               doomed;

		if (!lrg_component_get_enabled (LRG_COMPONENT (pane))
		    || !_lrg_air_pane_component_describe (pane, middle, normal, &area, &weaker))
			continue;
		for (k = 0; k < 3; k++)
		{
			way[k] = middle[k] - at[k];
			across += way[k] * normal[k];
		}
		/* most of a town is far off: what holds in the open holds here */
		far = sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
		(void) lrg_blast_wave_init (&open, tnt, MAX (far - 0.25f, 0.01f), self->on_ground ? LRG_BLAST_BURST_GROUND : LRG_BLAST_BURST_AIR);
		if (throw >= lrg_blast_get_window_probability (open.peak * weaker, area))
			continue;
		/* on the side the wave comes from: it is a wall itself until it goes */
		for (k = 0; k < 3; k++)
			front[k] = middle[k] - normal[k] * (across > 0.0f ? 0.2f : -0.2f);
		waves = lrg_blast_field_get_waves (self->field, front);
		if (waves->len == 0)
			continue;
		wave = g_ptr_array_index (waves, 0);
		/* the measured chance is that of ordinary glass */
		if (throw >= lrg_blast_get_window_probability (wave->peak * weaker, area))
			continue;
		doomed.pane = g_object_ref (pane);
		doomed.when = wave->arrival;
		doomed.pressure = across > 0.0f ? wave->reflected : -wave->reflected;
		/* what the push makes of 10 kg in a square metre, less what breaking
		 * takes */
		for (k = 0; k < 3; k++)
			doomed.velocity[k] = way[k] / MAX (far, 0.1f) * (gfloat) CLAMP (0.7 * wave->reflected_impulse / 10.0, 0.0, 40.0);
		g_array_append_val (self->panes, doomed);
	}
}

/* What it does to the air: a wind that cloth and people feel, soot and heat. */
static void
stir (LrgAirChargeComponent *self,
      LrgWorld3D            *world,
      const gfloat          *at,
      gdouble                tnt)
{
	LrgAirFlowComponent *air = lrg_air_flow_component_find (world);
	LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	const gdouble        size = cbrt (tnt);
	const gdouble        over = lrg_blast_field_get_room_pressure (self->field, at) / 101325.0;
	LrgAirSample         here;
	LrgBlastWave         wave;
	gdouble              strength;
	gdouble              joules = 0.3 * 4.6e6 * tnt;        /* what the fireball keeps in the open: an estimate */

	if (flow == NULL)
		return;
	if (!lrg_air_flow_sample (flow, at, &here) || here.outside)
		;
	else if (over <= 0.0)
		/* all of the heat of detonation, which leaves by a door */
		joules = 4.6e6 * tnt;
	else
	{
		/* in a closed room the gas ends at the pressure that was measured in
		 * such: p V / (gamma - 1), more heat, for what is left of the charge
		 * burns with the air */
		g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));
		const LrgAirRoom         *room = lrg_air_snapshot_find_room (snap, here.room);

		if (room != NULL)
			joules = over * 101325.0 * room->volume / 0.4;
	}
	(void) lrg_blast_wave_init (&wave, tnt, 5.0 * size, self->on_ground ? LRG_BLAST_BURST_GROUND : LRG_BLAST_BURST_AIR);
	strength = wave.peak / 101325.0;
	/* the air behind the front, by Rankine and Hugoniot */
	_lrg_air_flow_blast (flow, at, (gfloat) (5.0 * size),
	                     (gfloat) MIN (343.2 * 5.0 / 7.0 * strength / sqrt (1.0 + 6.0 / 7.0 * strength), 300.0),
	                     (gfloat) MAX (2.0 * wave.duration, 0.02));
	_lrg_air_flow_component_burst (air, at, (gfloat) (1.75 * size), NULL, (gfloat) (0.05 * tnt), (gfloat) joules);
	/* its hot gas pushes smoke away, and draws some of it back as it cools: 22 m3 for a kg, 3 of them
	 * for good */
	if (lrg_air_flow_component_get_smoke (air) != NULL && _lrg_flames_are_on (G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self)))))
	{
		lrg_air_smoke_burst (lrg_air_flow_component_get_smoke (air), at, (gfloat) (1.2 * size), (gfloat) (22.0 * tnt), 0.08f);
		lrg_air_smoke_burst (lrg_air_flow_component_get_smoke (air), at, (gfloat) (1.75 * size), (gfloat) (-19.0 * tnt), (gfloat) (1.2 * MAX (size, 0.5)));
	}
}

/* What hills and woods far off send back: noise as low as the wave is long, that swells and dies.
 * Its strength and its seconds are guesses. */
static LrgAirPulse *
make_echo (LrgAirChargeComponent *self,
           const gfloat          *at,
           const gfloat          *ear,
           gdouble                tnt)
{
	const gdouble      distance = MAX (sqrt ((at[0] - ear[0]) * (at[0] - ear[0]) + (at[1] - ear[1]) * (at[1] - ear[1]) + (at[2] - ear[2]) * (at[2] - ear[2])), 1.0);
	const gdouble      dies = 0.55 * MAX (cbrt (tnt), 0.5);
	const guint        n = (guint) (MIN (5.0 * dies, 8.0) * LRG_AIR_PULSE_RATE);
	g_autofree gfloat *p = g_new (gfloat, n);
	LrgBlastWave       wave;
	LrgAirPulse       *sound;
	LrgParticleRng     chance;
	gdouble            low = 0.0, lower = 0.0, slow = 0.0, swell = 1.0, wanted = 1.0, take, power = 0.0, much;
	guint              i;

	(void) lrg_blast_wave_init (&wave, tnt, distance, LRG_BLAST_BURST_GROUND);
	lrg_particle_rng_seed (&chance, 0x6563686fu + (guint64) (self->mass * 1000.0));
	take = 1.0 - exp (-2.0 * G_PI * CLAMP (1.2 / MAX (wave.duration, 1e-4), 60.0, 400.0) / LRG_AIR_PULSE_RATE);
	for (i = 0; i < n; i++)
	{
		const gdouble t = (gdouble) i / LRG_AIR_PULSE_RATE;

		/* one slope after the other gives its share */
		if (i % (LRG_AIR_PULSE_RATE / 9u) == 0)
			wanted = (gdouble) lrg_particle_rng_range (&chance, 0.25f, 1.6f);
		swell += (wanted - swell) * 12.0 / LRG_AIR_PULSE_RATE;
		low += take * ((gdouble) lrg_particle_rng_range (&chance, -1.0f, 1.0f) - low);
		lower += take * (low - lower);
		/* nothing below 30 Hz */
		slow += (lower - slow) * 2.0 * G_PI * 30.0 / LRG_AIR_PULSE_RATE;
		p[i] = (gfloat) ((lower - slow) * swell * (1.0 - exp (-t / 0.05)) * exp (-t / dies) * MIN (1.0, (gdouble) (n - i) / 2400.0));
		if (t < dies)
			power += (gdouble) (p[i] * p[i]);
	}
	/* its loud part against the front, where it is heard */
	much = 0.10 * self->echo * wave.peak * distance / MAX (sqrt (power / (dies * LRG_AIR_PULSE_RATE)), 1e-9);
	for (i = 0; i < n; i++)
		p[i] *= (gfloat) much;
	sound = lrg_air_pulse_new (LRG_AIR_PULSE_BLAST, p, n, at, self->when);
	lrg_air_pulse_set_grounded (sound, TRUE);
	return sound;
}

/* The gas of a buried charge is out of sight, and dark when it comes up: a guess */
static void
show_flash (LrgAirChargeComponent *self,
            LrgWorld3D            *world,
            const gfloat          *at,
            gdouble                tnt)
{
	g_autoptr(LrgLightComponent)        light = lrg_light_component_new_with_kind (LRG_LIGHT3D_POINT);
	g_autoptr(LrgMeshRendererComponent) fire = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_UV_SPHERE);
	g_autoptr(LrgMaterial)              glow = lrg_material_new ();
	g_autoptr(LrgAirSurfaceComponent)   surface = lrg_air_surface_component_new (NULL);
	gfloat                              size = (gfloat) cbrt (tnt);

	if (!(size > 0.0f))
		return;
	/* some metre for a kilogram, for some 50 ms: estimates */
	self->flash = lrg_entity3d_new_with_name ("Explosion");
	lrg_light_component_set_color (light, 1.0f, 0.8f, 0.5f);
	lrg_light_component_set_range (light, 40.0f * size);
	lrg_light_component_set_intensity (light, 14.0f * size);
	lrg_light_component_set_cast_shadows (light, FALSE);
	g_object_set (fire, "radius", 1.0f * size, "cast-shadows", FALSE, NULL);
	/* it shines by itself: no light falls on it */
	lrg_material_set_shading_model (glow, LRG_SHADING_MODEL_UNLIT);
	lrg_material_set_base_color (glow, 1.0f, 0.93f, 0.72f, 1.0f);
	lrg_mesh_renderer_component_set_material (fire, G_OBJECT (glow));
	/* nor is it a wall round the charge */
	lrg_air_surface_component_set_solid (surface, FALSE);
	lrg_entity3d_add_component (self->flash, LRG_COMPONENT (surface));
	lrg_entity3d_add_component (self->flash, LRG_COMPONENT (light));
	/* burning gas is drawn as that where the system is on */
	if (!_lrg_flames_are_on (G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self)))))
		lrg_entity3d_add_component (self->flash, LRG_COMPONENT (fire));
	lrg_entity3d_set_position (self->flash, at);
	lrg_world3d_add_entity (world, self->flash);
	self->flash_until = self->when + 0.05 * MAX (cbrt (tnt), 0.7);
}

static void
end_flash (LrgAirChargeComponent *self,
           LrgWorld3D            *world)
{
	if (self->flash == NULL)
		return;
	(void) lrg_world3d_remove_entity (world, self->flash);
	g_clear_object (&self->flash);
}

/* The crater, where the level has ground that gives.  What is buried pushes the air from the
 * surface, and with less: @at and @tnt are those of its wave afterwards, and @shows how much of
 * its fire is seen. */
static gboolean
dig_crater (LrgAirChargeComponent *self,
            LrgWorld3D            *world,
            gfloat                *at,
            gdouble               *tnt,
            gdouble               *shows)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_GROUND_COMPONENT);
	guint                i;

	for (i = 0; all != NULL && i < all->len; i++)
	{
		LrgGroundComponent *is = g_ptr_array_index (all, i);
		LrgGround          *ground = lrg_ground_component_get_ground (is);
		gdouble             middle[3] = { (gdouble) at[0], (gdouble) at[1], (gdouble) at[2] };
		const gdouble       root = lrg_det_cbrt (*tnt);
		gdouble             surface;

		if (ground == NULL)
			continue;
		surface = lrg_ground_get_height (ground, middle[0], middle[2]);
		/* one that lies there is a ball with its middle above */
		if (self->on_ground && middle[1] > surface - 0.02)
			middle[1] += 0.053 * root;
		if (!lrg_ground_component_blast (is, middle, *tnt, NULL))
			continue;
		if (middle[1] < surface)
		{
			/* how much of the wave gets out is a guess: a third from 0.5 m/kg^(1/3) */
			*shows = CLAMP (1.0 - 5.0 * (surface - middle[1]) / root, 0.0, 1.0);
			*tnt *= lrg_det_exp (-2.2 * (surface - middle[1]) / root);
			at[1] = (gfloat) surface + (self->on_ground ? 0.0f : LIFT);
		}
		return TRUE;
	}
	return FALSE;
}

static void
explode (LrgAirChargeComponent *self,
         LrgWorld3D            *world,
         LrgEntity3D           *entity)
{
	LrgAirSoundBus           *bus = lrg_air_sound_bus_get (world);
	LrgComponent             *body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	gdouble                   tnt = self->mass * lrg_blast_get_equivalence (self->explosive);
	g_autoptr(LrgAirSnapshot) place = NULL;
	g_autoptr(GPtrArray)      sounds = NULL;
	gfloat                    at[3];
	gfloat                    ear[3];
	gboolean                  on_ground;
	gdouble                   worth;
	gdouble                   shows = 1.0;
	guint                     i;

	self->armed = FALSE;
	self->gone = TRUE;
	lrg_entity3d_get_world_position (entity, at);
	worth = tnt;
	on_ground = dig_crater (self, world, at, &tnt, &shows) || self->on_ground;
	if (self->on_ground)
		at[1] += LIFT;
	/* first: its own shape would be a wall all round it */
	lrg_entity3d_set_visible (entity, FALSE);
	look_around (self, world, at);
	if (self->snapshot != NULL)
		place = lrg_air_snapshot_ref (self->snapshot);
	else if (self->share != NULL)
		place = lrg_air_grid_ref_snapshot (_lrg_air_share_get_grid (self->share));
	self->field = lrg_blast_field_new (place);
	if (body != NULL)
		lrg_blast_field_ignore_body (self->field, lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body)));
	lrg_blast_field_add_charge (self->field, at, tnt, on_ground ? LRG_BLAST_BURST_GROUND : LRG_BLAST_BURST_AIR, self->when);

	/* only TNT is as strong as TNT */
	if (g_strcmp0 (self->explosive, "tnt") != 0 && self->explosive != NULL && *self->explosive != '\0'
	    && lrg_blast_get_equivalence (self->explosive) == 1.0)
		g_warning ("LrgAirChargeComponent: no explosive is called \"%s\", it counts as TNT", self->explosive);

	/* nobody has said where to listen: as from ten metres */
	if (!lrg_air_sound_bus_get_listener (bus, ear))
	{
		memcpy (ear, at, sizeof ear);
		ear[0] += 10.0f;
	}
	sounds = lrg_blast_field_make_sounds (self->field, ear);
	for (i = 0; i < sounds->len; i++)
		lrg_air_sound_bus_emit (bus, g_ptr_array_index (sounds, i));
	if (self->echo > 0.0)
	{
		g_autoptr(LrgAirPulse) echo = make_echo (self, at, ear, tnt);

		lrg_air_sound_bus_emit (bus, echo);
	}
	show_flash (self, world, at, tnt * shows);
	_lrg_air_net_tell_blast (world, entity, self->when);
	/* the host says which panes go */
	if (!_lrg_air_net_is_guest (world))
		doom_panes (self, world, at, tnt);
	stir (self, world, at, tnt);
	/* the host says which fires go out */
	(void) _lrg_snuff_level (world, entity, self->field, at, tnt, on_ground ? LRG_BLAST_BURST_GROUND : LRG_BLAST_BURST_AIR, shows, !_lrg_air_net_is_guest (world));
	if (self->casing != NULL && !_lrg_air_net_is_guest (world) && lrg_substance_part_get_state (G_OBJECT (entity), LRG_EXPLOSIVE_SYSTEM_FRAGMENTS) != LRG_SUBSTANCE_SWITCH_OFF)
	{
		LrgCasing casing;
		gfloat    turn[4];

		(void) lrg_casing_init (&casing, self->casing);
		lrg_entity3d_get_world_rotation (entity, turn);
		(void) _lrg_casing_throw (world, &casing, self->explosive, self->mass, at, turn, body != NULL ? lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body)) : G_MAXUINT,
		                          self->when, (guint64) (self->when * 48000.0) + 77u);
		if (lrg_component_get_entity (LRG_COMPONENT (self)) != entity || lrg_entity3d_get_world (entity) != world)
			return;
	}
	if (self->jet > 0.0 && !_lrg_air_net_is_guest (world) && lrg_substance_part_get_state (G_OBJECT (entity), LRG_EXPLOSIVE_SYSTEM_FRAGMENTS) != LRG_SUBSTANCE_SWITCH_OFF)
	{
		gfloat turn[4];

		lrg_entity3d_get_world_rotation (entity, turn);
		(void) _lrg_casing_throw_jet (world, self->jet, at, turn, body != NULL ? lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body)) : G_MAXUINT, self->when);
		if (lrg_component_get_entity (LRG_COMPONENT (self)) != entity || lrg_entity3d_get_world (entity) != world)
			return;
	}
	g_signal_emit (self, signals[SIGNAL_EXPLODED], 0, worth, self->when);
}

static void
lrg_air_charge_component_fixed_update (LrgComponent *component,
                                       gfloat        step)
{
	LrgAirChargeComponent *self = LRG_AIR_CHARGE_COMPONENT (component);
	LrgEntity3D           *entity = lrg_component_get_entity (component);
	LrgWorld3D            *world = entity != NULL ? lrg_entity3d_get_world (entity) : NULL;
	gdouble                time;
	guint                  i;
	g_autoptr(LrgAirChargeComponent) keep = NULL;
	g_autoptr(LrgEntity3D)           keep_entity = NULL;
	g_autoptr(LrgWorld3D)            keep_world = NULL;

	if (world == NULL)
		return;
	/* whoever hears of it, or of a pane, may take all of them away */
	keep = g_object_ref (self);
	keep_entity = g_object_ref (entity);
	keep_world = g_object_ref (world);
	time = lrg_world3d_get_fixed_time (world);
	/* its ball of fire goes on, also where nothing else burns */
	if (self->gone && time < self->when + 12.0 && _lrg_flame_level_of (world, FALSE) != NULL)
		_lrg_flame_level_turn (_lrg_flame_level_of (world, FALSE), &self->flame_round, step);
	if (!self->started)
	{
		gfloat at[3];

		/* the slow part, while the level begins */
		self->started = TRUE;
		lrg_entity3d_get_world_position (entity, at);
		look_around (self, world, at);
		if (self->fuse >= 0.0 && !self->restored && !self->armed && !self->gone)
		{
			self->armed = TRUE;
			self->delay = self->fuse;
		}
	}
	if (_lrg_air_net_is_guest (world))
		self->armed = !self->gone && _lrg_air_net_next_blast (world, entity, time + step, &self->when);
	else if (self->armed && self->delay >= 0.0)
	{
		self->when = time + self->delay;
		self->delay = -1.0;
	}
	if (self->armed && self->when < time + step)
	{
		explode (self, world, entity);
		if (lrg_component_get_entity (component) != entity || lrg_entity3d_get_world (entity) != world)
			return;
	}
	if (self->flash != NULL && time >= self->flash_until)
		end_flash (self, world);
	for (i = self->panes != NULL ? self->panes->len : 0; i > 0; i--)
	{
		Doomed doomed = g_array_index (self->panes, Doomed, i - 1u);

		if (doomed.when >= time + step)
			continue;
		g_object_ref (doomed.pane);
		g_array_remove_index_fast (self->panes, i - 1u);
		_lrg_air_pane_component_shatter (doomed.pane, doomed.pressure, doomed.velocity);
		g_object_unref (doomed.pane);
		if (lrg_component_get_entity (component) != entity || lrg_entity3d_get_world (entity) != world || self->panes == NULL)
			return;
		i = MIN (i, self->panes->len + 1u);
	}
	if (self->field != NULL &&
	    !lrg_blast_field_advance (self->field, lrg_world3d_ensure_physics (world),
	                              lrg_world3d_has_destruction (world) && !_lrg_air_net_is_guest (world)
	                              ? lrg_world3d_get_destruction (world) : NULL,
	                              time + step, self->damage, (guint64) (self->when * 48000.0)))
	{
		g_clear_object (&self->field);
		g_clear_pointer (&self->share, _lrg_air_share_leave);
	}
}

static void
lrg_air_charge_component_world_exited (LrgComponent *component,
                                       LrgWorld3D   *world)
{
	LrgAirChargeComponent *self = LRG_AIR_CHARGE_COMPONENT (component);

	end_flash (self, world);
	g_clear_object (&self->field);
	g_clear_pointer (&self->panes, g_array_unref);
	g_clear_pointer (&self->share, _lrg_air_share_leave);
	self->started = FALSE;
	self->restored = FALSE;
}

static void
lrg_air_charge_component_finalize (GObject *object)
{
	LrgAirChargeComponent *self = LRG_AIR_CHARGE_COMPONENT (object);

	g_clear_object (&self->flash);
	g_clear_object (&self->field);
	g_clear_pointer (&self->panes, g_array_unref);
	g_clear_pointer (&self->share, _lrg_air_share_leave);
	g_clear_pointer (&self->snapshot, lrg_air_snapshot_unref);
	g_free (self->explosive);
	g_free (self->casing);
	G_OBJECT_CLASS (lrg_air_charge_component_parent_class)->finalize (object);
}

static void
lrg_air_charge_component_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgAirChargeComponent *self = LRG_AIR_CHARGE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MASS:      g_value_set_double (value, self->mass); break;
	case PROP_EXPLOSIVE: g_value_set_string (value, self->explosive); break;
	case PROP_CASING:    g_value_set_string (value, self->casing); break;
	case PROP_JET:       g_value_set_double (value, self->jet); break;
	case PROP_ON_GROUND: g_value_set_boolean (value, self->on_ground); break;
	case PROP_FUSE:      g_value_set_double (value, self->fuse); break;
	case PROP_DAMAGE:    g_value_set_double (value, self->damage); break;
	case PROP_WALLS:     g_value_set_double (value, self->walls); break;
	case PROP_ECHO:      g_value_set_double (value, self->echo); break;
	case PROP_LIT:       g_value_set_boolean (value, self->armed || self->gone); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_charge_component_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgAirChargeComponent *self = LRG_AIR_CHARGE_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MASS:      self->mass = g_value_get_double (value); break;
	case PROP_EXPLOSIVE:
		g_free (self->explosive);
		self->explosive = g_value_dup_string (value);
		break;
	case PROP_JET:       self->jet = g_value_get_double (value); break;
	case PROP_CASING:
	{
		LrgCasing known;

		if (!lrg_casing_init (&known, g_value_get_string (value)))
			g_log ("Libregnum-Air", G_LOG_LEVEL_WARNING, "air-charge3d: no casing is called \"%s\"", g_value_get_string (value));
		g_free (self->casing);
		self->casing = g_value_dup_string (value);
		break;
	}
	case PROP_ON_GROUND: self->on_ground = g_value_get_boolean (value); break;
	case PROP_FUSE:
		self->fuse = g_value_get_double (value);
		/* a level may say "lit" first; it burns from the next step on */
		if (self->armed && self->by_fuse && self->delay >= 0.0)
			self->delay = MAX (self->fuse, 0.0);
		break;
	case PROP_DAMAGE:    self->damage = g_value_get_double (value); break;
	case PROP_WALLS:     self->walls = g_value_get_double (value); break;
	case PROP_ECHO:      self->echo = g_value_get_double (value); break;
	case PROP_LIT:
		if (g_value_get_boolean (value) && !self->armed)
			self->by_fuse = lrg_air_charge_component_detonate (self, MAX (self->fuse, 0.0));
		else if (!g_value_get_boolean (value))
			self->armed = FALSE;
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_charge_component_class_init (LrgAirChargeComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);

	object_class->finalize = lrg_air_charge_component_finalize;
	object_class->get_property = lrg_air_charge_component_get_property;
	object_class->set_property = lrg_air_charge_component_set_property;
	component_class->fixed_update = lrg_air_charge_component_fixed_update;
	component_class->world_exited = lrg_air_charge_component_world_exited;

	/**
	 * LrgAirChargeComponent:mass:
	 *
	 * Of the explosive, in kg.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MASS] = g_param_spec_double ("mass", NULL, "Mass of the explosive, in kg", 1e-6, 1e6, 0.15,
	                                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirChargeComponent:casing:
	 *
	 * A name of lrg_casing_init(): "hand-grenade", "shell-105".  Its pieces fly, hit and wound as
	 * bullets do, unless the part `fragments` is off.
	 *
	 * Since: 0.55
	 */
	properties[PROP_CASING] = g_param_spec_string ("casing", NULL, "What it is in", NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirChargeComponent:jet:
	 *
	 * A shaped charge: metres of armour steel that its jet goes through, along -Z of its node; 0
	 * for none.  See lrg_casing_init_jet().  The part `fragments` switches it off.
	 *
	 * Since: 0.55
	 */
	properties[PROP_JET] = g_param_spec_double ("jet", NULL, "m of armour steel that its jet goes through", 0.0, 2.0, 0.0, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirChargeComponent:explosive:
	 *
	 * What it is: a name of lrg_blast_get_equivalence().
	 *
	 * Since: 0.36
	 */
	properties[PROP_EXPLOSIVE] = g_param_spec_string ("explosive", NULL, "What it is", "tnt",
	                                                  G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirChargeComponent:on-ground:
	 *
	 * Whether it lies on the ground, which sends its wave back up at once.
	 * An entity below a `ground3d` is buried in it, whatever this says.
	 *
	 * Since: 0.36
	 */
	properties[PROP_ON_GROUND] = g_param_spec_boolean ("on-ground", NULL, "Whether it lies on the ground", TRUE,
	                                                   G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirChargeComponent:fuse:
	 *
	 * Seconds after the level begins until it goes off; below 0 it waits for
	 * lrg_air_charge_component_detonate().
	 *
	 * Since: 0.36
	 */
	properties[PROP_FUSE] = g_param_spec_double ("fuse", NULL, "Seconds until it goes off; below 0 it waits", -1.0, 1e9, -1.0,
	                                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirChargeComponent:damage:
	 *
	 * Joules of damage for each joule that meets a destructible.  Panes break
	 * by pressure whatever it is.
	 *
	 * Since: 0.36
	 */
	properties[PROP_DAMAGE] = g_param_spec_double ("damage", NULL, "Damage for the energy of the wave", 0.0, 1e6, 1.0,
	                                               G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirChargeComponent:walls:
	 *
	 * How far around it walls count, in m; 0 for open ground.  Beyond, the
	 * wave goes on as in the open.  Above 32 m they are seen in cells of
	 * 50 cm instead of 25.
	 *
	 * Since: 0.36
	 */
	properties[PROP_WALLS] = g_param_spec_double ("walls", NULL, "How far around it walls count, in m", 0.0, 100.0, 16.0,
	                                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirChargeComponent:echo:
	 *
	 * How much comes back from hills and woods that the level has no walls for: a rumble
	 * after the bang.  0 for none, 1 for a valley.
	 *
	 * Since: 0.47
	 */
	properties[PROP_ECHO] = g_param_spec_double ("echo", NULL, "Rumble from hills and woods after the bang", 0.0, 1.0, 0.0,
	                                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgAirChargeComponent:lit:
	 *
	 * Whether it is about to go off or has.  Setting it lights the fuse, one of 0 s
	 * when #LrgAirChargeComponent:fuse is less; taking it back puts it out.
	 *
	 * Since: 0.36
	 */
	properties[PROP_LIT] = g_param_spec_boolean ("lit", NULL, "Whether its fuse burns", FALSE,
	                                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgAirChargeComponent::exploded:
	 * @charge: the charge
	 * @tnt: its worth in kg of TNT
	 * @time: when, on the level's fixed clock
	 *
	 * It has gone off: smoke, shaking cameras, score.
	 *
	 * Since: 0.36
	 */
	signals[SIGNAL_EXPLODED] = g_signal_new ("exploded", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                         G_TYPE_NONE, 2, G_TYPE_DOUBLE, G_TYPE_DOUBLE);
}

static void
lrg_air_charge_component_init (LrgAirChargeComponent *self)
{
	self->mass = 0.15;
	self->explosive = g_strdup ("tnt");
	self->on_ground = TRUE;
	self->fuse = -1.0;
	self->damage = 1.0;
	self->walls = 16.0;
	self->delay = -1.0;
}

LrgAirChargeComponent *
lrg_air_charge_component_new (gdouble      mass,
                              const gchar *explosive)
{
	g_return_val_if_fail (mass > 0.0, NULL);
	return g_object_new (LRG_TYPE_AIR_CHARGE_COMPONENT, "mass", mass, "explosive", explosive != NULL ? explosive : "tnt", NULL);
}

gboolean
lrg_air_charge_component_detonate (LrgAirChargeComponent *self,
                                   gdouble                delay)
{
	g_return_val_if_fail (LRG_IS_AIR_CHARGE_COMPONENT (self), FALSE);

	if (self->gone || _lrg_air_net_is_guest (lrg_component_get_world3d (LRG_COMPONENT (self))))
		return FALSE;
	self->armed = TRUE;
	self->by_fuse = FALSE;
	self->delay = MAX (delay, 0.0);
	return TRUE;
}

void
_lrg_air_charge_component_get_state (LrgAirChargeComponent *self,
                                     gboolean              *out_gone,
                                     gdouble               *out_left)
{
	LrgWorld3D *world = lrg_component_get_world3d (LRG_COMPONENT (self));

	*out_gone = self->gone;
	*out_left = -1.0;
	if (self->armed)
		*out_left = self->delay >= 0.0 ? self->delay : MAX (self->when - (world != NULL ? lrg_world3d_get_fixed_time (world) : 0.0), 0.0);
	/* a fuse that begins with the level */
	else if (!self->gone && !self->started && !self->restored)
		*out_left = self->fuse;
}

void
_lrg_air_charge_component_set_state (LrgAirChargeComponent *self,
                                     gboolean               gone,
                                     gdouble                left)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgWorld3D  *world = lrg_component_get_world3d (LRG_COMPONENT (self));

	/* a wave that is on its way in the game that is left */
	g_clear_object (&self->field);
	g_clear_pointer (&self->panes, g_array_unref);
	if (world != NULL)
		end_flash (self, world);
	if (entity != NULL && self->gone != gone)
		lrg_entity3d_set_visible (entity, !gone);
	self->gone = gone;
	self->armed = !gone && left >= 0.0;
	self->by_fuse = FALSE;
	self->delay = left;
	/* one that was put out must not begin again with the level; what else
	 * the first step does is still to come */
	self->restored = TRUE;
	self->started = self->started || gone;
}

void
lrg_air_charge_component_set_snapshot (LrgAirChargeComponent *self,
                                       LrgAirSnapshot        *snapshot)
{
	LrgAirSnapshot *old;

	g_return_if_fail (LRG_IS_AIR_CHARGE_COMPONENT (self));

	old = self->snapshot;
	self->snapshot = snapshot != NULL ? lrg_air_snapshot_ref (snapshot) : NULL;
	g_clear_pointer (&old, lrg_air_snapshot_unref);
}

LrgBlastField *
lrg_air_charge_component_get_field (LrgAirChargeComponent *self)
{
	g_return_val_if_fail (LRG_IS_AIR_CHARGE_COMPONENT (self), NULL);
	return self->field;
}
