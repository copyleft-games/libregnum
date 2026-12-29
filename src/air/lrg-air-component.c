/* lrg-air-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirComponent: chooses the box and the cells of a level's grid, gives the
 * level the components that work on it, watches what they cost and saves what
 * they know.
 */

#include "config.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../bond/lrg-bond-component-private.h"
#include "../liquid/lrg-liquid-component.h"
#include "../liquid/lrg-liquid-component-private.h"
#include "../liquid/lrg-liquid-renderer.h"
#include "../liquid/lrg-liquid-flow-private.h"
#include "../save/lrg-saveable.h"
#include "../save/lrg-save-context.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-air-component-private.h"
#include "lrg-air-devices-private.h"
#include "lrg-air-flow-component-private.h"
#include "lrg-air-gas-private.h"
#include "lrg-air-layers-private.h"
#include "lrg-air-names-private.h"
#include "lrg-air-pane-component-private.h"
#include "../depth/lrg-hull-component.h"
#include "lrg-air-save-private.h"
#include "lrg-air-share-private.h"
#include "lrg-air-sound-private.h"

#define WORLD_KEY "lrg-air-component"
#define RUNS_KEY "lrg-air-component-runs"      /* the one whose parts are there */
#define MOST_THRIFT 3u

typedef struct
{
	gfloat cell;
	gfloat live_cell;            /* of the waves */
	gfloat reach;
	guint  responses;
	guint  sources;
	gfloat smoke[3];             /* m, 0 for none */
	guint  smoke_level;
	guint  pace;                 /* frames the smoke takes for a step */
} Settings;

static const Settings settings_of[] = {
	{ 0.0f, 0.0f, 0.0f, 0, 0, { 0.0f, 0.0f, 0.0f }, 0, 1 },
	{ 0.25f, 0.5f, 10.0f, 4, 24, { 0.0f, 0.0f, 0.0f }, 0, 1 },
	{ 0.125f, 0.5f, 10.0f, 6, 32, { 8.0f, 4.0f, 8.0f }, 1, 2 },
	{ 0.125f, 0.25f, 12.0f, 8, 48, { 6.0f, 4.0f, 6.0f }, 0, 1 },
	{ 0.125f, 0.25f, 16.0f, 12, 96, { 8.0f, 4.0f, 8.0f }, 0, 1 }
};

struct _LrgAirComponent
{
	LrgComponent          parent_instance;

	LrgAirQuality         quality;
	gfloat                size[3];
	gfloat                cell;            /* 0: by the quality */
	gfloat                budget;          /* ms */
	gboolean              with_sound;
	gboolean              with_flow;
	gboolean              with_smoke;
	gboolean              follow_all;
	gfloat                wind_speed;
	gfloat                wind_heading;
	gfloat                temperature;
	gfloat                humidity;
	guint                 seed;            /* of the gusts */
	gchar                *microphone;
	LrgAirEars            ears;
	gchar                *head;            /* whose ears, or NULL */
	gchar                *responses;
	gchar                *save_id;
	guint                 loading;         /* begin_load() calls */
	LrgSaveContext       *loaded;          /* to be read when all else is */
	gchar                *loaded_id;       /* its section there */
	GArray               *kept;            /* the air of the rooms, for another quality */
	gchar                *kept_walls;      /* and how warm their walls are */

	LrgWorld3D           *world;           /* while it is in it */
	LrgAirSoundComponent *sound;           /* ref; */
	LrgAirFlowComponent  *flow;            /* ref */
	gboolean              own_sound;       /* made here */
	gboolean              own_flow;
	gboolean              offline;
	guint                 smoke_level;     /* that its smoke was given */
	gboolean              told;            /* that another one runs */
	gboolean              background;      /* the grid is made beside the game */

	gdouble               sum[4];          /* ms since @frames was 0 */
	gdouble               cost[4];         /* a frame */
	guint                 frames;
	guint                 thrift;
	guint                 easy;            /* half seconds well within the budget */
};

static void lrg_air_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgAirComponent, lrg_air_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_air_component_saveable_init))

enum
{
	PROP_0,
	PROP_QUALITY,
	PROP_SIZE_X,
	PROP_SIZE_Y,
	PROP_SIZE_Z,
	PROP_CELL,
	PROP_BUDGET,
	PROP_SOUND,
	PROP_FLOW,
	PROP_SMOKE,
	PROP_FOLLOW_ALL,
	PROP_WIND_SPEED,
	PROP_WIND_HEADING,
	PROP_TEMPERATURE,
	PROP_HUMIDITY,
	PROP_SEED,
	PROP_MICROPHONE,
	PROP_EARS,
	PROP_HEAD,
	PROP_RESPONSES,
	PROP_BACKGROUND,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

GType
lrg_air_quality_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_AIR_QUALITY_OFF, "LRG_AIR_QUALITY_OFF", "off" },
			{ LRG_AIR_QUALITY_LOW, "LRG_AIR_QUALITY_LOW", "low" },
			{ LRG_AIR_QUALITY_MEDIUM, "LRG_AIR_QUALITY_MEDIUM", "medium" },
			{ LRG_AIR_QUALITY_HIGH, "LRG_AIR_QUALITY_HIGH", "high" },
			{ LRG_AIR_QUALITY_ULTRA, "LRG_AIR_QUALITY_ULTRA", "ultra" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgAirQuality", values));
	}
	return (GType) type;
}

/* ==========================================================================
 * What it makes
 * ========================================================================== */

/* Settings that can change while it runs. */
static void
apply (LrgAirComponent *self)
{
	const Settings *s = &settings_of[self->quality];

	if (self->own_flow)
		g_object_set (self->flow, "wind-speed", self->wind_speed, "wind-heading", self->wind_heading, "temperature", self->temperature,
		              "humidity", self->humidity, "seed", self->seed, "follow-all", self->follow_all, NULL);
	if (self->own_sound)
		g_object_set (self->sound, "microphone", self->microphone, "max-sources", s->sources, "ears", self->ears,
		              "head", self->head, NULL);
}

static void
drop (LrgAirComponent *self)
{
	g_autoptr(LrgAirSoundComponent) sound = g_steal_pointer (&self->sound);
	g_autoptr(LrgAirFlowComponent)  flow = g_steal_pointer (&self->flow);
	const gboolean                  own_sound = self->own_sound;
	const gboolean                  own_flow = self->own_flow;
	LrgEntity3D                    *entity;

	/* taking them out tells whoever listens, who may set something here */
	self->own_sound = self->own_flow = FALSE;
	self->frames = 0;
	self->thrift = 0;
	self->easy = 0;
	memset (self->sum, 0, sizeof self->sum);
	memset (self->cost, 0, sizeof self->cost);
	/* the box of a level is that of the one that runs */
	if (self->world != NULL && g_object_get_data (G_OBJECT (self->world), RUNS_KEY) == self)
	{
		g_object_set_data (G_OBJECT (self->world), RUNS_KEY, NULL);
		_lrg_air_share_set_box (self->world, NULL, NULL, 0.0f);
		_lrg_air_share_set_live (self->world, FALSE);
		_lrg_air_share_set_offline (self->world, FALSE);
	}
	entity = sound != NULL ? lrg_component_get_entity (LRG_COMPONENT (sound)) : NULL;
	if (own_sound && entity != NULL)
		(void) lrg_entity3d_remove_component (entity, LRG_COMPONENT (sound));
	entity = flow != NULL ? lrg_component_get_entity (LRG_COMPONENT (flow)) : NULL;
	if (own_flow && entity != NULL)
		(void) lrg_entity3d_remove_component (entity, LRG_COMPONENT (flow));
}

gboolean
_lrg_air_component_get_box (LrgAirComponent *self,
                            gfloat          *min,
                            gfloat          *size,
                            gfloat          *cell)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	if (entity == NULL || self->quality == LRG_AIR_QUALITY_OFF || !lrg_component_get_enabled (LRG_COMPONENT (self))
	    || (!self->with_sound && !self->with_flow))
		return FALSE;
	lrg_entity3d_get_world_position (entity, min);
	min[0] -= 0.5f * self->size[0];
	min[2] -= 0.5f * self->size[2];
	memcpy (size, self->size, sizeof self->size);
	*cell = self->cell > 0.0f ? self->cell : settings_of[self->quality].cell;
	return TRUE;
}

/* Everything there is to be, as soon as the level is there. */
static gboolean
ensure (LrgAirComponent *self)
{
	const Settings *s = &settings_of[self->quality];
	LrgEntity3D    *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat          min[3];
	gfloat          size[3];
	gfloat          cell;

	if (self->world == NULL || entity == NULL || self->quality == LRG_AIR_QUALITY_OFF || !lrg_component_get_enabled (LRG_COMPONENT (self)))
		return FALSE;
	/* somebody may have taken one of them out of the level */
	if ((self->sound != NULL && lrg_component_get_world3d (LRG_COMPONENT (self->sound)) != self->world)
	    || (self->flow != NULL && lrg_component_get_world3d (LRG_COMPONENT (self->flow)) != self->world))
		drop (self);
	if (self->sound != NULL || self->flow != NULL)
		return TRUE;
	if (!_lrg_air_component_get_box (self, min, size, &cell))
		return FALSE;
	if (g_object_get_data (G_OBJECT (self->world), RUNS_KEY) != NULL)
	{
		if (!self->told)
			g_warning ("LrgAirComponent: a level has one air: \"%s\" waits until the other one is gone or off",
			           lrg_entity3d_get_name (entity) != NULL ? lrg_entity3d_get_name (entity) : "");
		self->told = TRUE;
		return FALSE;
	}
	g_object_set_data (G_OBJECT (self->world), RUNS_KEY, self);
	_lrg_air_share_set_box (self->world, min, size, cell);
	_lrg_air_share_set_live (self->world, self->background && !self->offline);
	_lrg_air_share_set_offline (self->world, self->offline);
	if (self->with_flow)
	{
		self->flow = lrg_air_flow_component_find (self->world);
		self->own_flow = self->flow == NULL;
		if (self->own_flow)
		{
			self->flow = lrg_air_flow_component_new ();
			self->smoke_level = s->smoke_level;
			if (self->with_smoke && s->smoke[0] > 0.0f)
				g_object_set (self->flow, "smoke-size-x", s->smoke[0], "smoke-size-y", s->smoke[1], "smoke-size-z", s->smoke[2],
				              "smoke-level", s->smoke_level, "smoke", TRUE, NULL);
			lrg_entity3d_add_component (entity, LRG_COMPONENT (self->flow));
		}
		else
			g_object_ref (self->flow);
		_lrg_air_flow_component_set_pace (self->flow, self->offline ? 1u : s->pace);
	}
	if (self->with_sound)
	{
		self->sound = lrg_air_sound_component_find (self->world);
		self->own_sound = self->sound == NULL;
		if (self->own_sound)
		{
			self->sound = lrg_air_sound_component_new ();
			g_object_set (self->sound, "live-cell", s->live_cell, "reach", s->reach, "max-responses", s->responses,
			              "responses-path", self->responses, NULL);
			lrg_entity3d_add_component (entity, LRG_COMPONENT (self->sound));
		}
		else
			g_object_ref (self->sound);
		lrg_air_sound_set_offline (lrg_air_sound_component_get_sound (self->sound), self->offline);
	}
	apply (self);
	return TRUE;
}

/* The processor would take 35 ms for each step of the cells that a graphics card
 * does in two: live it gets cells of twice the size, an eighth as many. */
static void
fit_smoke (LrgAirComponent *self)
{
	const Settings *s = &settings_of[self->quality];
	LrgAirSmoke    *smoke = self->own_flow && self->with_smoke && s->smoke[0] > 0.0f ? lrg_air_flow_component_get_smoke (self->flow) : NULL;
	guint           level = s->smoke_level;

	if (smoke == NULL)
		return;
	if (!self->offline && lrg_air_smoke_get_backend (smoke) == LRG_AIR_BACKEND_CPU)
		level = MIN (level + 1u, 2u);
	if (level == self->smoke_level)
		return;
	self->smoke_level = level;
	g_object_set (self->flow, "smoke-level", level, NULL);
	(void) lrg_air_flow_component_get_smoke (self->flow);
}

/* What was in the rooms before another quality was chosen. */
static void
give_back (LrgAirComponent *self)
{
	if (self->kept == NULL || self->flow == NULL || lrg_air_flow_component_get_flow (self->flow) == NULL)
		return;
	_lrg_air_flow_write_rooms (lrg_air_flow_component_get_flow (self->flow), (const gfloat *) (gpointer) self->kept->data,
	                           self->kept->len / AIR_ROOM_FLOATS);
	_lrg_air_flow_write_walls (lrg_air_flow_component_get_flow (self->flow), (const gfloat *) (gpointer) self->kept->data,
	                           self->kept->len / AIR_ROOM_FLOATS, self->kept_walls);
	g_clear_pointer (&self->kept, g_array_unref);
	g_clear_pointer (&self->kept_walls, g_free);
}

gboolean
lrg_air_component_prepare (LrgAirComponent *self)
{
	g_autoptr(GPtrArray) panes = NULL;
	g_autoptr(GPtrArray) liquids = NULL;
	g_autoptr(GPtrArray) hulls = NULL;
	guint                i;

	g_return_val_if_fail (LRG_IS_AIR_COMPONENT (self), FALSE);

	if (!ensure (self))
		return FALSE;
	/* this is the time to wait */
	_lrg_air_share_set_live (self->world, FALSE);
	if (self->flow != NULL)
		(void) lrg_air_flow_component_get_flow (self->flow);
	/* its programs and textures, or its threads, take a while the first time */
	if (self->flow != NULL)
		(void) lrg_air_flow_component_get_smoke (self->flow);
	fit_smoke (self);
	if (self->sound != NULL)
		lrg_air_sound_component_sync (self->sound);
	panes = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_AIR_PANE_COMPONENT);
	for (i = 0; i < panes->len; i++)
		_lrg_air_pane_component_prepare (g_ptr_array_index (panes, i));
	hulls = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_HULL_COMPONENT);
	for (i = 0; i < hulls->len; i++)
		(void) lrg_hull_component_prepare (g_ptr_array_index (hulls, i));
	liquids = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_LIQUID_COMPONENT);
	for (i = 0; i < liquids->len; i++)
	{
		LrgComponent *liquid = g_ptr_array_index (liquids, i);

		if (lrg_component_get_enabled (liquid) && lrg_component_get_entity (liquid) != NULL
		    && lrg_entity3d_is_active_in_hierarchy (lrg_component_get_entity (liquid)))
			(void) lrg_liquid_component_prepare (LRG_LIQUID_COMPONENT (liquid));
	}
	g_clear_pointer (&liquids, g_ptr_array_unref);
	/* a third of a second of shaders */
	liquids = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_LIQUID_PARTICLES_COMPONENT);
	for (i = 0; i < liquids->len; i++)
	{
		LrgComponent *liquid = g_ptr_array_index (liquids, i);

		if (lrg_component_get_enabled (liquid) && lrg_component_get_entity (liquid) != NULL
		    && lrg_entity3d_is_active_in_hierarchy (lrg_component_get_entity (liquid)))
			_lrg_liquid_particles_component_prepare (LRG_LIQUID_PARTICLES_COMPONENT (liquid));
	}
	_lrg_air_share_set_live (self->world, self->background && !self->offline);
	give_back (self);
	return TRUE;
}

/* ==========================================================================
 * The budget
 * ========================================================================== */

static void
save_time (LrgAirComponent *self)
{
	const Settings *s = &settings_of[self->quality];

	/* first the detailed air, which is most of it, takes longer steps; then
	 * fewer places have a sound of their own */
	if (self->flow != NULL)
		_lrg_air_flow_component_set_pace (self->flow, (self->offline ? 1u : s->pace) + self->thrift);
	if (self->own_sound)
		g_object_set (self->sound, "max-responses", self->thrift >= 2u ? MAX (s->responses / 2u, 2u) : s->responses, NULL);
}

static void
count_cost (LrgAirComponent *self,
            gdouble          sound)
{
	gdouble all;
	gdouble rooms = 0.0;
	gdouble smoke = 0.0;
	guint   i;

	self->sum[0] += _lrg_air_share_take_cost (self->world);
	if (self->flow != NULL)
		_lrg_air_flow_component_take_cost (self->flow, &rooms, &smoke);
	self->sum[1] += rooms;
	self->sum[2] += smoke;
	self->sum[3] += sound;
	if (++self->frames < 30)
		return;
	for (i = 0, all = 0.0; i < 4; i++)
	{
		self->cost[i] = self->sum[i] / self->frames;
		self->sum[i] = 0.0;
		all += self->cost[i];
	}
	self->frames = 0;
	if (self->budget <= 0.0f || self->offline)
		return;
	self->easy = all < 0.5 * self->budget ? self->easy + 1u : 0u;
	if (all > self->budget && self->thrift < MOST_THRIFT)
	{
		self->thrift++;
		save_time (self);
	}
	else if (self->easy >= 10 && self->thrift > 0)
	{
		self->thrift--;
		self->easy = 0;
		save_time (self);
	}
}

static void
lrg_air_component_fixed_update (LrgComponent *component,
                                gfloat        step)
{
	LrgAirComponent *self = LRG_AIR_COMPONENT (component);
	LrgAirFlow      *flow;

	(void) step;
	if (!ensure (self))
		return;
	fit_smoke (self);
	give_back (self);
	if (!self->offline || self->flow == NULL)
		return;
	/* the wind of the last step, before it is used again */
	flow = lrg_air_flow_component_get_flow (self->flow);
	if (flow != NULL)
		lrg_air_flow_finish (flow);
	if (lrg_air_flow_component_get_smoke (self->flow) != NULL)
		lrg_air_smoke_finish (lrg_air_flow_component_get_smoke (self->flow));
}

/* The first frames of a fast screen have no fixed step yet, and what begins to
 * sound in them has to find the air of the level. */
static void
lrg_air_component_update (LrgComponent *component,
                          gfloat        delta)
{
	(void) delta;
	(void) ensure (LRG_AIR_COMPONENT (component));
}

static void
lrg_air_component_late_update (LrgComponent *component,
                               gfloat        delta)
{
	LrgAirComponent *self = LRG_AIR_COMPONENT (component);

	(void) delta;
	if (self->world != NULL && (self->sound != NULL || self->flow != NULL))
		count_cost (self, self->sound != NULL ? _lrg_air_sound_component_take_cost (self->sound) : 0.0);
}

static void
on_enabled (LrgAirComponent *self)
{
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		drop (self);
}

static void
lrg_air_component_world_entered (LrgComponent *component,
                                 LrgWorld3D   *world)
{
	LrgAirComponent *self = LRG_AIR_COMPONENT (component);

	self->world = world;
	if (lrg_air_component_find (world) == NULL)
		g_object_set_data (G_OBJECT (world), WORLD_KEY, self);
}

static void
lrg_air_component_world_exited (LrgComponent *component,
                                LrgWorld3D   *world)
{
	LrgAirComponent *self = LRG_AIR_COMPONENT (component);

	drop (self);
	g_clear_pointer (&self->kept, g_array_unref);
	g_clear_pointer (&self->kept_walls, g_free);
	self->told = FALSE;
	self->world = NULL;
	if (lrg_air_component_find (world) == self)
	{
		g_autoptr(GPtrArray) others = lrg_world3d_get_components_of_type (world, LRG_TYPE_AIR_COMPONENT);
		LrgAirComponent     *next = NULL;
		guint                i;

		/* another one that waited; not one that is leaving too */
		for (i = 0; i < others->len && next == NULL; i++)
			if (LRG_AIR_COMPONENT (g_ptr_array_index (others, i))->world == world)
				next = g_ptr_array_index (others, i);
		g_object_set_data (G_OBJECT (world), WORLD_KEY, next);
	}
}

/* ==========================================================================
 * Saved games
 * ========================================================================== */

static const gchar *
lrg_air_component_get_save_id (LrgSaveable *saveable)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));
	gchar       *id = entity != NULL ? lrg_entity3d_get_path (entity) : NULL;

	/* not its GUID: a level written by hand gets another one with each load */
	g_free (LRG_AIR_COMPONENT (saveable)->save_id);
	LRG_AIR_COMPONENT (saveable)->save_id = g_strconcat ("air:", id, NULL);
	g_free (id);
	return LRG_AIR_COMPONENT (saveable)->save_id;
}

static void
write_floats (LrgSaveContext *context,
              const gchar    *key,
              const gfloat   *v,
              guint           n)
{
	g_autoptr(GString) text = g_string_new (NULL);
	gchar              one[G_ASCII_DTOSTR_BUF_SIZE];
	guint              i;

	for (i = 0; i < n; i++)
		g_string_append_printf (text, "%s%s", i > 0 ? " " : "", g_ascii_formatd (one, sizeof one, "%.9g", v[i]));
	lrg_save_context_write_string (context, key, text->str);
}

static gboolean
read_floats (LrgSaveContext *context,
             const gchar    *key,
             gfloat         *v,
             guint           n)
{
	const gchar *text = lrg_save_context_read_string (context, key, NULL);
	guint        i;

	for (i = 0; i < n && text != NULL; i++)
	{
		gchar *end = NULL;

		v[i] = (gfloat) g_ascii_strtod (text, &end);
		if (end == text || !isfinite (v[i]))
			return FALSE;
		text = end;
	}
	return i == n;
}

/* A point of a room: the middle of its air, which for an L may lie in a wall,
 * else some other place in its box. */
static gboolean
find_inside (LrgAirSnapshot   *snap,
             const LrgAirRoom *room,
             gfloat           *out)
{
	guint i;
	guint k;

	memcpy (out, room->center, 3 * sizeof (gfloat));
	for (i = 1; i < 2000 && lrg_air_snapshot_get_room_at (snap, out) != room->id; i++)
	{
		/* evenly spread: Halton */
		static const guint base[3] = { 2, 3, 5 };

		for (k = 0; k < 3; k++)
		{
			gfloat part = 1.0f;
			gfloat at = 0.0f;
			guint  j;

			for (j = i; j > 0; j /= base[k])
			{
				part /= (gfloat) base[k];
				at += part * (gfloat) (j % base[k]);
			}
			out[k] = room->min[k] + at * (room->max[k] - room->min[k]);
		}
	}
	return lrg_air_snapshot_get_room_at (snap, out) == room->id;
}

GArray *
_lrg_air_flow_read_rooms (LrgAirFlow *flow)
{
	GArray                   *out = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(LrgAirSnapshot) snap = NULL;
	guint                     i;
	guint                     k;

	if (flow == NULL || lrg_air_flow_get_grid (flow) == NULL)
		return out;
	snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));
	for (i = 0; i < lrg_air_snapshot_get_n_rooms (snap); i++)
	{
		const LrgAirRoom *room = lrg_air_snapshot_get_room (snap, i);
		LrgAirSample      air;
		gfloat            v[AIR_ROOM_FLOATS];

		if (room->outside || !find_inside (snap, room, v) || !lrg_air_gas_get_room (lrg_air_flow_get_gas (flow), room->id, &air))
			continue;
		v[3] = (gfloat) air.pressure;
		v[4] = air.temperature;
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
			v[5u + k] = air.content[k];
		g_array_append_vals (out, v, AIR_ROOM_FLOATS);
	}
	return out;
}

void
_lrg_air_flow_write_rooms (LrgAirFlow   *flow,
                           const gfloat *numbers,
                           guint         n_rooms)
{
	g_autoptr(LrgAirSnapshot) snap = NULL;
	guint                     i;
	guint                     k;

	if (lrg_air_flow_get_grid (flow) == NULL)
		return;
	snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));
	for (i = 0; i < n_rooms; i++)
	{
		const gfloat *v = numbers + i * AIR_ROOM_FLOATS;
		LrgAirSample  air;
		guint         room;

		/* a file or a host may be damaged: no room holds more than a gun does */
		if (!(v[3] >= 0.0f && v[3] <= 1e9f && v[4] >= 1.0f && v[4] <= 1e5f))
			continue;
		room = lrg_air_snapshot_get_room_at (snap, v);
		if (room == 0)
			continue;
		memset (&air, 0, sizeof air);
		air.pressure = v[3];
		air.temperature = v[4];
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
		{
			air.content[k] = v[5u + k] > 0.0f ? MIN (v[5u + k], 1e5f) : 0.0f;
			air.density += air.content[k];
		}
		_lrg_air_gas_put_air (lrg_air_flow_get_gas (flow), room, &air);
	}
	/* the layers would write what they had back over it */
	if (lrg_air_flow_get_layers (flow) != NULL)
		lrg_air_layers_take_from_gas (lrg_air_flow_get_layers (flow));
	lrg_air_flow_step (flow, 0.0);
}

/* The numbers that rooms have now, 0 for one that is no room any more. */
static guint *
find_rooms (LrgAirFlow   *flow,
            const gfloat *numbers,
            guint         n_rooms)
{
	g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));
	guint                    *out = g_new0 (guint, n_rooms + 1u);
	guint                     i;

	for (i = 0; i < n_rooms; i++)
		out[i] = lrg_air_snapshot_get_room_at (snap, numbers + i * AIR_ROOM_FLOATS);
	return out;
}

gchar *
_lrg_air_flow_read_walls (LrgAirFlow   *flow,
                          const gfloat *numbers,
                          guint         n_rooms)
{
	g_autofree guint *rooms = NULL;

	if (flow == NULL || lrg_air_flow_get_grid (flow) == NULL)
		return g_strdup ("");
	rooms = find_rooms (flow, numbers, n_rooms);
	return _lrg_air_gas_walls_to_text (lrg_air_flow_get_gas (flow), rooms, n_rooms);
}

void
_lrg_air_flow_write_walls (LrgAirFlow   *flow,
                           const gfloat *numbers,
                           guint         n_rooms,
                           const gchar  *text)
{
	g_autofree guint *rooms = NULL;

	if (flow == NULL || lrg_air_flow_get_grid (flow) == NULL || text == NULL)
		return;
	rooms = find_rooms (flow, numbers, n_rooms);
	_lrg_air_gas_walls_from_text (lrg_air_flow_get_gas (flow), rooms, n_rooms, text);
}

/* The key of something of a thing of the level.  When it is read there may be no
 * such GUID in the saved game: then the thing had the same name (@ids, NULL to
 * write). */
static gchar *
key_of (const gchar    *what,
        LrgComponent   *component,
        LrgSaveContext *context,
        AirNames       *names)
{
	LrgEntity3D      *entity = lrg_component_get_entity (component);
	gchar            *key = g_strdup_printf ("%s-%s", what, lrg_entity3d_ensure_guid (entity));
	const gchar      *name = _lrg_air_names_get (names, entity);
	g_autofree gchar *called = g_strdup_printf ("id-%s", name != NULL ? name : "");
	const gchar      *guid;

	if (context == NULL || lrg_save_context_has_key (context, key))
		return key;
	guid = lrg_save_context_read_string (context, called, NULL);
	if (guid == NULL)
		return key;
	g_free (key);
	return g_strdup_printf ("%s-%s", what, guid);
}

/* Gusts, smoke, shards, and what tanks, charges and guns are at. */
static void
save_things (LrgAirComponent *self,
             LrgSaveContext  *context,
             LrgAirFlow      *flow,
             AirNames        *names)
{
	static const struct { const gchar *key; GType (*type) (void); } kinds[] = {
		{ "shards", lrg_air_pane_component_get_type }, { "tank", lrg_air_tank_component_get_type },
		{ "charge", lrg_air_charge_component_get_type }, { "gun", lrg_air_gun_component_get_type }
	};
	GHashTableIter iter;
	gpointer       entity;
	gpointer       name;
	guint          i;
	guint          k;

	g_hash_table_iter_init (&iter, names->by_entity);
	while (g_hash_table_iter_next (&iter, &entity, &name))
	{
		g_autofree gchar *key = g_strdup_printf ("id-%s", (const gchar *) name);

		lrg_save_context_write_string (context, key, lrg_entity3d_ensure_guid (entity));
	}
	if (flow != NULL)
	{
		gdouble drift[3];

		_lrg_air_wind_get_drift (lrg_air_flow_get_wind (flow), drift);
		lrg_save_context_write_double (context, "gusts-x", drift[0]);
		lrg_save_context_write_double (context, "gusts-y", drift[1]);
		lrg_save_context_write_double (context, "gusts-z", drift[2]);
		if (lrg_air_flow_component_get_smoke (self->flow) != NULL)
		{
			g_autofree gchar *text = _lrg_air_smoke_to_text (lrg_air_flow_component_get_smoke (self->flow));

			if (text != NULL)
				lrg_save_context_write_string (context, "smoke", text);
		}
	}
	for (k = 0; k < G_N_ELEMENTS (kinds); k++)
	{
		g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (self->world, kinds[k].type ());

		for (i = 0; i < all->len; i++)
		{
			LrgComponent     *c = g_ptr_array_index (all, i);
			g_autofree gchar *key = key_of (kinds[k].key, c, NULL, names);

			if (k == 0)
			{
				g_autoptr(GArray) shards = _lrg_air_pane_component_get_shards (LRG_AIR_PANE_COMPONENT (c));

				if (shards->len > 0)
					write_floats (context, key, (const gfloat *) (gpointer) shards->data, shards->len);
			}
			else if (k == 1)
			{
				LrgAirSample air;
				gfloat       v[2 + LRG_AIR_N_SPECIES];

				(void) lrg_air_tank_component_get_content (LRG_AIR_TANK_COMPONENT (c), &air);
				v[0] = (gfloat) air.pressure;
				v[1] = air.temperature;
				memcpy (v + 2, air.content, sizeof air.content);
				write_floats (context, key, v, G_N_ELEMENTS (v));
			}
			else if (k == 2)
			{
				gboolean gone;
				gdouble  left;
				gfloat   v[2];

				_lrg_air_charge_component_get_state (LRG_AIR_CHARGE_COMPONENT (c), &gone, &left);
				v[0] = gone ? 1.0f : 0.0f;
				v[1] = (gfloat) left;
				write_floats (context, key, v, 2);
			}
			else
			{
				AirGunState       gun;
				g_autofree gchar *text = NULL;

				_lrg_air_gun_component_get_state (LRG_AIR_GUN_COMPONENT (c), &gun);
				text = g_strdup_printf ("%u %u %u %" G_GUINT64_FORMAT, gun.rounds, gun.count, gun.first, gun.luck);
				lrg_save_context_write_string (context, key, text);
			}
		}
	}
}

static void
load_things (LrgAirComponent *self,
             LrgSaveContext  *context,
             LrgAirFlow      *flow,
             AirNames        *names)
{
	g_autoptr(GPtrArray) panes = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_AIR_PANE_COMPONENT);
	g_autoptr(GPtrArray) tanks = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_AIR_TANK_COMPONENT);
	g_autoptr(GPtrArray) charges = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_AIR_CHARGE_COMPONENT);
	g_autoptr(GPtrArray) guns = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_AIR_GUN_COMPONENT);
	guint                i;
	guint                k;

	if (flow != NULL && lrg_save_context_has_key (context, "gusts-x"))
	{
		gdouble drift[3];

		drift[0] = lrg_save_context_read_double (context, "gusts-x", 0.0);
		drift[1] = lrg_save_context_read_double (context, "gusts-y", 0.0);
		drift[2] = lrg_save_context_read_double (context, "gusts-z", 0.0);
		_lrg_air_wind_set_drift (lrg_air_flow_get_wind (flow), drift);
	}
	if (flow != NULL)
	{
		const gchar *text = lrg_save_context_read_string (context, "smoke", NULL);
		LrgAirSmoke *smoke = lrg_air_flow_component_get_smoke (self->flow);

		/* none was worth saving: what burns now did not then */
		if (smoke != NULL && text == NULL)
			_lrg_air_smoke_clear (smoke);
		else if (smoke != NULL && !_lrg_air_smoke_from_text (smoke, text))
			g_warning ("LrgAirComponent: the smoke of a saved game cannot be read");
	}
	for (i = 0; i < panes->len; i++)
	{
		LrgAirPaneComponent *pane = g_ptr_array_index (panes, i);
		g_autofree gchar    *key = key_of ("shards", LRG_COMPONENT (pane), context, names);
		const gchar         *text = lrg_save_context_read_string (context, key, NULL);
		g_autofree gfloat   *v = NULL;
		guint                n = 1;
		guint                j;

		for (j = 0; text != NULL && text[j] != '\0'; j++)
			n += text[j] == ' ';
		if (text == NULL || n % AIR_SHARD_FLOATS != 0)
			n = 0;
		v = g_new0 (gfloat, n + 1u);
		if (n > 0 && !read_floats (context, key, v, n))
			n = 0;
		_lrg_air_pane_component_set_shards (pane, v, n / AIR_SHARD_FLOATS);
	}
	for (i = 0; i < tanks->len; i++)
	{
		g_autofree gchar *key = key_of ("tank", g_ptr_array_index (tanks, i), context, names);
		gfloat            v[2 + LRG_AIR_N_SPECIES];
		LrgAirSample      air;

		if (!read_floats (context, key, v, G_N_ELEMENTS (v)) || v[0] < 0.0f || v[1] < 1.0f)
			continue;
		memset (&air, 0, sizeof air);
		air.pressure = v[0];
		air.temperature = v[1];
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
		{
			air.content[k] = MAX (v[2u + k], 0.0f);
			air.density += air.content[k];
		}
		_lrg_air_tank_component_set_content (g_ptr_array_index (tanks, i), &air);
	}
	for (i = 0; i < charges->len; i++)
	{
		g_autofree gchar *key = key_of ("charge", g_ptr_array_index (charges, i), context, names);
		gfloat            v[2];

		if (read_floats (context, key, v, 2))
			_lrg_air_charge_component_set_state (g_ptr_array_index (charges, i), v[0] > 0.5f, v[1]);
	}
	for (i = 0; i < guns->len; i++)
	{
		g_autofree gchar *key = key_of ("gun", g_ptr_array_index (guns, i), context, names);
		const gchar      *text = lrg_save_context_read_string (context, key, NULL);
		AirGunState       gun;

		if (text != NULL && sscanf (text, "%u %u %u %" G_GUINT64_FORMAT, &gun.rounds, &gun.count, &gun.first, &gun.luck) == 4)
			_lrg_air_gun_component_set_state (g_ptr_array_index (guns, i), &gun);
	}
}

/* What each room has at which height, where the rooms have layers: smoke that hung
 * under a ceiling and gas that lay on a floor still do. */
static void
save_layers (LrgSaveContext *context,
             LrgAirFlow     *flow,
             const GArray   *rooms)
{
	LrgAirLayers             *layers = flow != NULL ? lrg_air_flow_get_layers (flow) : NULL;
	g_autoptr(LrgAirSnapshot) snap = NULL;
	gfloat                    v[1u + LRG_AIR_MOST_LAYERS * AIR_PROFILE_FLOATS];
	guint                     i;

	if (layers == NULL || lrg_air_flow_get_grid (flow) == NULL)
		return;
	snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));
	for (i = 0; i < rooms->len / AIR_ROOM_FLOATS; i++)
	{
		g_autofree gchar *key = g_strdup_printf ("layers-%u", i);
		const gfloat     *at = &g_array_index (rooms, gfloat, i * AIR_ROOM_FLOATS);
		const guint       n = _lrg_air_layers_get_profile (layers, lrg_air_snapshot_get_room_at (snap, at), v + 1);

		if (n == 0)
			continue;
		v[0] = (gfloat) n;
		write_floats (context, key, v, 1u + n * AIR_PROFILE_FLOATS);
	}
}

static void
load_layers (LrgSaveContext *context,
             LrgAirFlow     *flow,
             guint           n_rooms)
{
	LrgAirLayers             *layers = lrg_air_flow_get_layers (flow);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	gfloat                    v[1u + LRG_AIR_MOST_LAYERS * AIR_PROFILE_FLOATS];
	guint                     i;

	if (layers == NULL)
		return;
	snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));
	for (i = 0; i < n_rooms; i++)
	{
		g_autofree gchar *key = g_strdup_printf ("layers-%u", i);
		g_autofree gchar *room = g_strdup_printf ("room-%u", i);
		gfloat            at[AIR_ROOM_FLOATS];
		guint             n;

		if (!read_floats (context, room, at, AIR_ROOM_FLOATS) || !read_floats (context, key, v, 1)
		    || !(v[0] >= 1.0f && v[0] <= (gfloat) LRG_AIR_MOST_LAYERS))
			continue;
		n = (guint) v[0];
		if (read_floats (context, key, v, 1u + n * AIR_PROFILE_FLOATS))
			(void) _lrg_air_layers_set_profile (layers, lrg_air_snapshot_get_room_at (snap, at), v + 1, n);
	}
	lrg_air_flow_step (flow, 0.0);
}

static gboolean
lrg_air_component_save (LrgSaveable     *saveable,
                        LrgSaveContext  *context,
                        GError         **error)
{
	LrgAirComponent     *self = LRG_AIR_COMPONENT (saveable);
	g_autoptr(GPtrArray) panes = NULL;
	g_autoptr(GPtrArray) liquids = NULL;
	g_autoptr(GPtrArray) hulls = NULL;
	g_autoptr(AirNames)  names = NULL;
	g_autoptr(GArray)    rooms = NULL;
	g_autofree gchar    *walls = NULL;
	LrgAirFlow          *flow = self->flow != NULL ? lrg_air_flow_component_get_flow (self->flow) : NULL;
	guint                i;

	(void) error;
	if (self->world == NULL)
		return TRUE;
	names = _lrg_air_names_new (self->world);
	/* between two qualities the air is not in the rooms */
	rooms = self->kept != NULL ? g_array_ref (self->kept) : _lrg_air_flow_read_rooms (flow);
	for (i = 0; i < rooms->len / AIR_ROOM_FLOATS; i++)
	{
		g_autofree gchar *key = g_strdup_printf ("room-%u", i);

		write_floats (context, key, &g_array_index (rooms, gfloat, i * AIR_ROOM_FLOATS), AIR_ROOM_FLOATS);
	}
	lrg_save_context_write_uint (context, "rooms", rooms->len / AIR_ROOM_FLOATS);
	walls = self->kept != NULL ? g_strdup (self->kept_walls)
	                           : _lrg_air_flow_read_walls (flow, (const gfloat *) (gpointer) rooms->data, rooms->len / AIR_ROOM_FLOATS);
	if (walls != NULL && *walls != '\0')
		lrg_save_context_write_string (context, "walls", walls);
	save_layers (context, flow, rooms);
	panes = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_AIR_PANE_COMPONENT);
	for (i = 0; i < panes->len; i++)
	{
		g_autofree gchar *key = key_of ("broken", g_ptr_array_index (panes, i), NULL, names);

		lrg_save_context_write_boolean (context, key, _lrg_air_pane_component_is_broken (g_ptr_array_index (panes, i)));
	}
	save_things (self, context, flow, names);
	if (lrg_bond_component_find (self->world) != NULL)
	{
		g_autofree gchar *text = _lrg_bond_component_save (lrg_bond_component_find (self->world));

		lrg_save_context_write_string (context, "bond", text);
	}
	hulls = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_HULL_COMPONENT);
	for (i = 0; i < hulls->len; i++)
	{
		g_autofree gchar *key = key_of ("hull", g_ptr_array_index (hulls, i), NULL, names);
		g_autoptr(GBytes) state = lrg_hull_component_make_state (g_ptr_array_index (hulls, i));

		if (state != NULL)
		{
			g_autofree gchar *text = g_base64_encode (g_bytes_get_data (state, NULL), g_bytes_get_size (state));

			lrg_save_context_write_string (context, key, text);
		}
	}
	liquids = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_LIQUID_COMPONENT);
	for (i = 0; i < liquids->len; i++)
	{
		g_autofree gchar *key = g_strdup_printf ("liquid-%u", i);
		g_autofree gchar *text = _lrg_liquid_component_save (g_ptr_array_index (liquids, i));

		if (text != NULL)
			lrg_save_context_write_string (context, key, text);
	}
	return TRUE;
}

static void
load_now (LrgAirComponent *self,
          LrgSaveContext  *context)
{
	const gchar         *text;
	g_autoptr(GPtrArray) panes = NULL;
	g_autoptr(GPtrArray) liquids = NULL;
	g_autoptr(GPtrArray) hulls = NULL;
	g_autoptr(AirNames)  names = NULL;
	LrgAirFlow          *flow;
	guint                n = MIN ((guint) lrg_save_context_read_uint (context, "rooms", 0), 65535u);
	guint                i;

	if (self->world == NULL)
		return;
	names = _lrg_air_names_new (self->world);
	/* holes first: they make other rooms */
	panes = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_AIR_PANE_COMPONENT);
	for (i = 0; i < panes->len; i++)
	{
		g_autofree gchar *key = key_of ("broken", g_ptr_array_index (panes, i), context, names);

		_lrg_air_pane_component_set_broken (g_ptr_array_index (panes, i), lrg_save_context_read_boolean (context, key, FALSE));
	}
	(void) lrg_air_component_prepare (self);
	flow = self->flow != NULL ? lrg_air_flow_component_get_flow (self->flow) : NULL;
	if (flow != NULL && lrg_air_flow_get_grid (flow) != NULL)
	{
		g_autoptr(GArray) rooms = g_array_new (FALSE, FALSE, sizeof (gfloat));

		(void) lrg_air_grid_sync_world (lrg_air_flow_get_grid (flow), self->world);
		while (lrg_air_grid_update (lrg_air_flow_get_grid (flow)))
			;
		/* it takes the new rooms */
		lrg_air_flow_step (flow, 0.0);
		for (i = 0; i < n; i++)
		{
			g_autofree gchar *key = g_strdup_printf ("room-%u", i);
			gfloat            v[AIR_ROOM_FLOATS];

			/* the walls count them: a damaged one stays in its place as one of
			 * no pressure, which is not taken */
			if (!read_floats (context, key, v, G_N_ELEMENTS (v)))
			{
				memset (v, 0, sizeof v);
				v[3] = -1.0f;
			}
			g_array_append_vals (rooms, v, G_N_ELEMENTS (v));
		}
		_lrg_air_flow_write_rooms (flow, (const gfloat *) (gpointer) rooms->data, rooms->len / AIR_ROOM_FLOATS);
		_lrg_air_flow_write_walls (flow, (const gfloat *) (gpointer) rooms->data, rooms->len / AIR_ROOM_FLOATS,
		                           lrg_save_context_read_string (context, "walls", NULL));
		load_layers (context, flow, n);
	}
	g_clear_pointer (&self->kept, g_array_unref);
	g_clear_pointer (&self->kept_walls, g_free);
	load_things (self, context, flow, names);
	text = lrg_save_context_read_string (context, "bond", NULL);
	if (text != NULL && lrg_bond_component_find (self->world) != NULL)
		_lrg_bond_component_restore (lrg_bond_component_find (self->world), text);
	hulls = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_HULL_COMPONENT);
	for (i = 0; i < hulls->len; i++)
	{
		g_autofree gchar *key = key_of ("hull", g_ptr_array_index (hulls, i), context, names);
		const gchar      *packed = lrg_save_context_read_string (context, key, NULL);

		if (packed != NULL)
		{
			gsize             size;
			guchar           *data = g_base64_decode (packed, &size);
			g_autoptr(GBytes) state = g_bytes_new_take (data, size);

			if (!lrg_hull_component_apply_state (g_ptr_array_index (hulls, i), state))
				g_warning ("LrgAirComponent: the saved hull is another one, or damaged; it stays as it is");
		}
	}
	liquids = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_LIQUID_COMPONENT);
	for (i = 0; i < liquids->len; i++)
	{
		g_autofree gchar *key = g_strdup_printf ("liquid-%u", i);

		text = lrg_save_context_read_string (context, key, NULL);
		if (text != NULL)
			_lrg_liquid_component_restore (g_ptr_array_index (liquids, i), text);
	}
}

static gboolean
lrg_air_component_load (LrgSaveable     *saveable,
                        LrgSaveContext  *context,
                        GError         **error)
{
	LrgAirComponent *self = LRG_AIR_COMPONENT (saveable);

	(void) error;
	if (self->loading == 0)
		load_now (self, context);
	else
	{
		/* rooms are what doors and walls make them, and those may be loaded
		 * after this: all at the end */
		g_set_object (&self->loaded, context);
		g_free (self->loaded_id);
		self->loaded_id = g_strdup (lrg_air_component_get_save_id (saveable));
	}
	return TRUE;
}

static void
lrg_air_component_begin_load (LrgSaveable *saveable)
{
	LrgAirComponent *self = LRG_AIR_COMPONENT (saveable);

	if (self->loading++ == 0)
		g_clear_object (&self->loaded);
}

static void
lrg_air_component_end_load (LrgSaveable *saveable)
{
	LrgAirComponent           *self = LRG_AIR_COMPONENT (saveable);
	g_autoptr(LrgSaveContext)  context = NULL;
	gboolean                   within;

	if (self->loading == 0 || --self->loading > 0 || self->loaded == NULL)
		return;
	context = g_steal_pointer (&self->loaded);
	/* a game that saves without a manager may have no sections */
	within = lrg_save_context_has_section (context, self->loaded_id) && lrg_save_context_enter_section (context, self->loaded_id);
	g_object_ref (self);
	load_now (self, context);
	if (within)
		lrg_save_context_leave_section (context);
	g_object_unref (self);
}

static void
lrg_air_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_air_component_get_save_id;
	iface->save = lrg_air_component_save;
	iface->load = lrg_air_component_load;
	iface->begin_load = lrg_air_component_begin_load;
	iface->end_load = lrg_air_component_end_load;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_air_component_finalize (GObject *object)
{
	LrgAirComponent *self = LRG_AIR_COMPONENT (object);

	g_clear_object (&self->sound);
	g_clear_object (&self->flow);
	g_clear_object (&self->loaded);
	g_free (self->loaded_id);
	g_clear_pointer (&self->kept, g_array_unref);
	g_clear_pointer (&self->kept_walls, g_free);
	g_free (self->microphone);
	g_free (self->head);
	g_free (self->responses);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_air_component_parent_class)->finalize (object);
}

static void
lrg_air_component_get_property (GObject    *object,
                                guint       prop_id,
                                GValue     *value,
                                GParamSpec *pspec)
{
	LrgAirComponent *self = LRG_AIR_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_QUALITY:      g_value_set_enum (value, (gint) self->quality); break;
	case PROP_SIZE_X:       g_value_set_float (value, self->size[0]); break;
	case PROP_SIZE_Y:       g_value_set_float (value, self->size[1]); break;
	case PROP_SIZE_Z:       g_value_set_float (value, self->size[2]); break;
	case PROP_CELL:         g_value_set_float (value, self->cell); break;
	case PROP_BUDGET:       g_value_set_float (value, self->budget); break;
	case PROP_SOUND:        g_value_set_boolean (value, self->with_sound); break;
	case PROP_FLOW:         g_value_set_boolean (value, self->with_flow); break;
	case PROP_SMOKE:        g_value_set_boolean (value, self->with_smoke); break;
	case PROP_FOLLOW_ALL:   g_value_set_boolean (value, self->follow_all); break;
	case PROP_WIND_SPEED:   g_value_set_float (value, self->wind_speed); break;
	case PROP_WIND_HEADING: g_value_set_float (value, self->wind_heading); break;
	case PROP_TEMPERATURE:  g_value_set_float (value, self->temperature); break;
	case PROP_HUMIDITY:     g_value_set_float (value, self->humidity); break;
	case PROP_SEED:         g_value_set_uint (value, self->seed); break;
	case PROP_MICROPHONE:   g_value_set_string (value, self->microphone); break;
	case PROP_EARS:         g_value_set_enum (value, (gint) self->ears); break;
	case PROP_HEAD:         g_value_set_string (value, self->head); break;
	case PROP_RESPONSES:    g_value_set_string (value, self->responses); break;
	case PROP_BACKGROUND:   g_value_set_boolean (value, self->background); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_component_set_property (GObject      *object,
                                guint         prop_id,
                                const GValue *value,
                                GParamSpec   *pspec)
{
	LrgAirComponent *self = LRG_AIR_COMPONENT (object);

	switch (prop_id)
	{
	/* these make it all anew with the next step, when they change */
	case PROP_QUALITY:
		if (self->quality == (LrgAirQuality) g_value_get_enum (value))
			break;
		/* what is in the rooms is the game's, whatever a player chooses; and what is
		 * still kept from the last change has not been in this air yet */
		if (self->kept == NULL && self->flow != NULL && self->own_flow && lrg_air_flow_component_get_flow (self->flow) != NULL)
		{
			LrgAirFlow *flow = lrg_air_flow_component_get_flow (self->flow);

			self->kept = _lrg_air_flow_read_rooms (flow);
			self->kept_walls = _lrg_air_flow_read_walls (flow, (const gfloat *) (gpointer) self->kept->data,
			                                             self->kept->len / AIR_ROOM_FLOATS);
		}
		self->quality = (LrgAirQuality) g_value_get_enum (value);
		drop (self);
		break;
	case PROP_SIZE_X:
		if (self->size[0] == g_value_get_float (value))
			break;
		self->size[0] = g_value_get_float (value);
		drop (self);
		break;
	case PROP_SIZE_Y:
		if (self->size[1] == g_value_get_float (value))
			break;
		self->size[1] = g_value_get_float (value);
		drop (self);
		break;
	case PROP_SIZE_Z:
		if (self->size[2] == g_value_get_float (value))
			break;
		self->size[2] = g_value_get_float (value);
		drop (self);
		break;
	case PROP_CELL:
		if (self->cell == g_value_get_float (value))
			break;
		self->cell = g_value_get_float (value);
		drop (self);
		break;
	case PROP_SOUND:
		if (self->with_sound == g_value_get_boolean (value))
			break;
		self->with_sound = g_value_get_boolean (value);
		drop (self);
		break;
	case PROP_FLOW:
		if (self->with_flow == g_value_get_boolean (value))
			break;
		self->with_flow = g_value_get_boolean (value);
		drop (self);
		break;
	case PROP_SMOKE:
		if (self->with_smoke == g_value_get_boolean (value))
			break;
		self->with_smoke = g_value_get_boolean (value);
		drop (self);
		break;
	case PROP_RESPONSES:
		if (g_strcmp0 (self->responses, g_value_get_string (value)) == 0)
			break;
		g_free (self->responses);
		self->responses = g_value_dup_string (value);
		drop (self);
		break;
	/* and these only change it */
	case PROP_BUDGET:       self->budget = g_value_get_float (value); break;
	case PROP_BACKGROUND:
		self->background = g_value_get_boolean (value);
		if (self->world != NULL && g_object_get_data (G_OBJECT (self->world), RUNS_KEY) == self)
			_lrg_air_share_set_live (self->world, self->background && !self->offline);
		break;
	case PROP_FOLLOW_ALL:   self->follow_all = g_value_get_boolean (value); apply (self); break;
	case PROP_WIND_SPEED:   self->wind_speed = g_value_get_float (value); apply (self); break;
	case PROP_WIND_HEADING: self->wind_heading = g_value_get_float (value); apply (self); break;
	case PROP_TEMPERATURE:  self->temperature = g_value_get_float (value); apply (self); break;
	case PROP_HUMIDITY:     self->humidity = g_value_get_float (value); apply (self); break;
	case PROP_SEED:         self->seed = g_value_get_uint (value); apply (self); break;
	case PROP_MICROPHONE:
		g_free (self->microphone);
		self->microphone = g_value_dup_string (value);
		apply (self);
		break;
	case PROP_EARS:         self->ears = (LrgAirEars) g_value_get_enum (value); apply (self); break;
	case PROP_HEAD:
		g_free (self->head);
		self->head = g_value_dup_string (value);
		apply (self);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_component_class_init (LrgAirComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_air_component_finalize;
	object_class->get_property = lrg_air_component_get_property;
	object_class->set_property = lrg_air_component_set_property;
	component_class->update = lrg_air_component_update;
	component_class->fixed_update = lrg_air_component_fixed_update;
	component_class->late_update = lrg_air_component_late_update;
	component_class->world_entered = lrg_air_component_world_entered;
	component_class->world_exited = lrg_air_component_world_exited;

	/**
	 * LrgAirComponent:quality:
	 *
	 * How much is worked out; off at first.  Another one, for a player who
	 * chooses it, makes the grid, the waves and the smoke anew.  What is in the
	 * air of the rooms stays; switched off in between it stands still.
	 *
	 * Since: 0.36
	 */
	properties[PROP_QUALITY] = g_param_spec_enum ("quality", NULL, "How much is worked out", LRG_TYPE_AIR_QUALITY, LRG_AIR_QUALITY_OFF, rw);

	/**
	 * LrgAirComponent:size-x:
	 *
	 * Metres along x that have air, about the entity.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "m along x", 1.0f, 4096.0f, 64.0f, rw);

	/**
	 * LrgAirComponent:size-y:
	 *
	 * Metres up from the entity.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SIZE_Y] = g_param_spec_float ("size-y", NULL, "m up", 1.0f, 1024.0f, 16.0f, rw);

	/**
	 * LrgAirComponent:size-z:
	 *
	 * Metres along z.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "m along z", 1.0f, 4096.0f, 64.0f, rw);

	/**
	 * LrgAirComponent:cell:
	 *
	 * The finest cells of the grid in metres, 0 for those of the quality.  A
	 * large box gets larger ones all the same: rooms are searched in at most
	 * some 17 million cells of twice the size.
	 *
	 * Since: 0.36
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "Finest cell in m, 0 by quality", 0.0f, 1.0f, 0.0f, rw);

	/**
	 * LrgAirComponent:budget:
	 *
	 * Milliseconds of a frame it may take the thread of the game.  When it
	 * takes more it leaves things out (lrg_air_component_get_thrift()), and
	 * takes them up again when there is time.  0 for no limit.
	 *
	 * Since: 0.36
	 */
	properties[PROP_BUDGET] = g_param_spec_float ("budget", NULL, "ms a frame, 0 for no limit", 0.0f, 1000.0f, 4.0f, rw);

	/**
	 * LrgAirComponent:sound:
	 *
	 * Whether sound travels through the level.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SOUND] = g_param_spec_boolean ("sound", NULL, "Sound through the level", TRUE, rw);

	/**
	 * LrgAirComponent:flow:
	 *
	 * Whether there is wind, and gas in rooms.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FLOW] = g_param_spec_boolean ("flow", NULL, "Wind and gas", TRUE, rw);

	/**
	 * LrgAirComponent:smoke:
	 *
	 * Whether there is smoke that can be seen, from medium quality on.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SMOKE] = g_param_spec_boolean ("smoke", NULL, "Smoke that can be seen", TRUE, rw);

	/**
	 * LrgAirComponent:follow-all:
	 *
	 * Whether all cloth, hair, trees, grass, water, rain and particles follow
	 * the wind (#LrgAirFlowComponent:follow-all).
	 *
	 * Since: 0.36
	 */
	properties[PROP_FOLLOW_ALL] = g_param_spec_boolean ("follow-all", NULL, "Everything soft follows the wind", TRUE, rw);

	/**
	 * LrgAirComponent:wind-speed:
	 *
	 * Of the weather, m/s in 10 m.
	 *
	 * Since: 0.36
	 */
	properties[PROP_WIND_SPEED] = g_param_spec_float ("wind-speed", NULL, "m/s at 10 m", 0.0f, 150.0f, 0.0f, rw);

	/**
	 * LrgAirComponent:wind-heading:
	 *
	 * Where it blows to, degrees from x to z.
	 *
	 * Since: 0.36
	 */
	properties[PROP_WIND_HEADING] = g_param_spec_float ("wind-heading", NULL, "Degrees from x to z", -36000.0f, 36000.0f, 0.0f, rw);

	/**
	 * LrgAirComponent:temperature:
	 *
	 * Kelvin outside.
	 *
	 * Since: 0.36
	 */
	properties[PROP_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "K outside", 50.0f, 2000.0f, 293.15f, rw);

	/**
	 * LrgAirComponent:humidity:
	 *
	 * Relative humidity outside.
	 *
	 * Since: 0.36
	 */
	properties[PROP_HUMIDITY] = g_param_spec_float ("humidity", NULL, "Relative humidity", 0.0f, 1.0f, 0.5f, rw);

	/**
	 * LrgAirComponent:seed:
	 *
	 * Of the gusts.  The same seed blows the same gusts on every machine and every
	 * time, a different one others.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SEED] = g_param_spec_uint ("seed", NULL, "Of the gusts", 0, G_MAXUINT, 1, rw);

	/**
	 * LrgAirComponent:microphone:
	 *
	 * #LrgAirSoundComponent:microphone.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MICROPHONE] = g_param_spec_string ("microphone", NULL, "What records", NULL, rw);

	/**
	 * LrgAirComponent:ears:
	 *
	 * #LrgAirSoundComponent:ears: "binaural" for a level that is meant for
	 * headphones.  What the player chose (lrg_audio_manager_set_listening()) counts
	 * more.
	 *
	 * Since: 0.41
	 */
	properties[PROP_EARS] = g_param_spec_enum ("ears", NULL, "What hears", LRG_TYPE_AIR_EARS, LRG_AIR_EARS_HEADPHONES, rw);

	/**
	 * LrgAirComponent:head:
	 *
	 * #LrgAirSoundComponent:head.
	 *
	 * Since: 0.41
	 */
	properties[PROP_HEAD] = g_param_spec_string ("head", NULL, "Whose ears", NULL, rw);

	/**
	 * LrgAirComponent:responses-path:
	 *
	 * A file of baked responses (#LrgAirSoundComponent:responses-path).
	 *
	 * Since: 0.36
	 */
	properties[PROP_RESPONSES] = g_param_spec_string ("responses-path", NULL, "Baked responses (.rair)", NULL, rw);

	/**
	 * LrgAirComponent:background:
	 *
	 * Whether another thread works out what doors, holes and blocks do to the
	 * rooms, so that no frame waits for it: sound, wind and gas know of a door
	 * two steps later, in a very large level some more.  A large level that was
	 * not prepared (lrg_air_component_prepare()) has no walls and no rooms until
	 * its grid is made.  Without it, and offline, every step waits.
	 *
	 * Since: 0.36
	 */
	properties[PROP_BACKGROUND] = g_param_spec_boolean ("background", NULL, "Work out the grid beside the game", TRUE, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_air_component_init (LrgAirComponent *self)
{
	self->size[0] = self->size[2] = 64.0f;
	self->size[1] = 16.0f;
	self->budget = 4.0f;
	self->background = TRUE;
	self->with_sound = self->with_flow = self->with_smoke = self->follow_all = TRUE;
	self->temperature = 293.15f;
	self->humidity = 0.5f;
	self->seed = 1;
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgAirComponent *
lrg_air_component_new (LrgAirQuality quality)
{
	return g_object_new (LRG_TYPE_AIR_COMPONENT, "quality", quality, NULL);
}

LrgAirComponent *
lrg_air_component_find (LrgWorld3D *world)
{
	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	return g_object_get_data (G_OBJECT (world), WORLD_KEY);
}

LrgAirSoundComponent *
lrg_air_component_get_sound_component (LrgAirComponent *self)
{
	g_return_val_if_fail (LRG_IS_AIR_COMPONENT (self), NULL);
	return self->sound;
}

LrgAirFlowComponent *
lrg_air_component_get_flow_component (LrgAirComponent *self)
{
	g_return_val_if_fail (LRG_IS_AIR_COMPONENT (self), NULL);
	return self->flow;
}

void
lrg_air_component_set_offline (LrgAirComponent *self,
                               gboolean         offline)
{
	g_return_if_fail (LRG_IS_AIR_COMPONENT (self));

	self->offline = offline;
	if (self->world != NULL && g_object_get_data (G_OBJECT (self->world), RUNS_KEY) == self)
	{
		_lrg_air_share_set_live (self->world, self->background && !offline);
		_lrg_air_share_set_offline (self->world, offline);
	}
	if (self->sound != NULL)
		lrg_air_sound_set_offline (lrg_air_sound_component_get_sound (self->sound), offline);
	if (offline)
	{
		self->thrift = 0;
		save_time (self);
	}
}

gdouble
lrg_air_component_get_cost (LrgAirComponent *self,
                            gdouble         *out_grid,
                            gdouble         *out_flow,
                            gdouble         *out_smoke,
                            gdouble         *out_sound)
{
	g_return_val_if_fail (LRG_IS_AIR_COMPONENT (self), 0.0);

	if (out_grid != NULL)
		*out_grid = self->cost[0];
	if (out_flow != NULL)
		*out_flow = self->cost[1];
	if (out_smoke != NULL)
		*out_smoke = self->cost[2];
	if (out_sound != NULL)
		*out_sound = self->cost[3];
	return self->cost[0] + self->cost[1] + self->cost[2] + self->cost[3];
}

guint
lrg_air_component_get_thrift (LrgAirComponent *self)
{
	g_return_val_if_fail (LRG_IS_AIR_COMPONENT (self), 0);
	return self->thrift;
}
