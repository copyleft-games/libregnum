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
#include <string.h>

#include "../liquid/lrg-liquid-component.h"
#include "../liquid/lrg-liquid-flow-private.h"
#include "../save/lrg-saveable.h"
#include "../save/lrg-save-context.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-air-component.h"
#include "lrg-air-flow-component-private.h"
#include "lrg-air-pane-component-private.h"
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
} Settings;

static const Settings settings_of[] = {
	{ 0.0f, 0.0f, 0.0f, 0, 0, { 0.0f, 0.0f, 0.0f }, 0 },
	{ 0.25f, 0.5f, 10.0f, 4, 24, { 0.0f, 0.0f, 0.0f }, 0 },
	{ 0.125f, 0.5f, 10.0f, 6, 32, { 8.0f, 4.0f, 8.0f }, 1 },
	{ 0.125f, 0.25f, 12.0f, 8, 48, { 6.0f, 4.0f, 6.0f }, 0 },
	{ 0.125f, 0.25f, 16.0f, 12, 96, { 8.0f, 4.0f, 8.0f }, 0 }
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
	gchar                *microphone;
	gchar                *responses;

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
	PROP_MICROPHONE,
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
		              "humidity", self->humidity, "follow-all", self->follow_all, NULL);
	if (self->own_sound)
		g_object_set (self->sound, "microphone", self->microphone, "max-sources", s->sources, NULL);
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
	}
	entity = sound != NULL ? lrg_component_get_entity (LRG_COMPONENT (sound)) : NULL;
	if (own_sound && entity != NULL)
		(void) lrg_entity3d_remove_component (entity, LRG_COMPONENT (sound));
	entity = flow != NULL ? lrg_component_get_entity (LRG_COMPONENT (flow)) : NULL;
	if (own_flow && entity != NULL)
		(void) lrg_entity3d_remove_component (entity, LRG_COMPONENT (flow));
}

/* Everything there is to be, as soon as the level is there. */
static gboolean
ensure (LrgAirComponent *self)
{
	const Settings *s = &settings_of[self->quality];
	LrgEntity3D    *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat          min[3];

	if (self->world == NULL || entity == NULL || self->quality == LRG_AIR_QUALITY_OFF || !lrg_component_get_enabled (LRG_COMPONENT (self)))
		return FALSE;
	/* somebody may have taken one of them out of the level */
	if ((self->sound != NULL && lrg_component_get_world3d (LRG_COMPONENT (self->sound)) != self->world)
	    || (self->flow != NULL && lrg_component_get_world3d (LRG_COMPONENT (self->flow)) != self->world))
		drop (self);
	if (self->sound != NULL || self->flow != NULL)
		return TRUE;
	if (!self->with_sound && !self->with_flow)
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
	lrg_entity3d_get_world_position (entity, min);
	min[0] -= 0.5f * self->size[0];
	min[2] -= 0.5f * self->size[2];
	_lrg_air_share_set_box (self->world, min, self->size, self->cell > 0.0f ? self->cell : s->cell);
	_lrg_air_share_set_live (self->world, self->background && !self->offline);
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
	}
	if (self->with_sound)
	{
		self->sound = lrg_air_sound_component_find (self->world);
		self->own_sound = self->sound == NULL;
		if (self->own_sound)
		{
			self->sound = lrg_air_sound_component_new ();
			g_object_set (self->sound, "live-cell", s->live_cell, "reach", s->reach, "max-responses", s->responses,
			              "responses", self->responses, NULL);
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

gboolean
lrg_air_component_prepare (LrgAirComponent *self)
{
	g_autoptr(GPtrArray) panes = NULL;
	g_autoptr(GPtrArray) liquids = NULL;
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
	liquids = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_LIQUID_COMPONENT);
	for (i = 0; i < liquids->len; i++)
	{
		LrgComponent *liquid = g_ptr_array_index (liquids, i);

		if (lrg_component_get_enabled (liquid) && lrg_component_get_entity (liquid) != NULL
		    && lrg_entity3d_is_active_in_hierarchy (lrg_component_get_entity (liquid)))
			(void) lrg_liquid_component_prepare (LRG_LIQUID_COMPONENT (liquid));
	}
	_lrg_air_share_set_live (self->world, self->background && !self->offline);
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
		_lrg_air_flow_component_set_pace (self->flow, 1u + self->thrift);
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
	if (!self->offline || self->flow == NULL)
		return;
	/* the wind of the last step, before it is used again */
	flow = lrg_air_flow_component_get_flow (self->flow);
	if (flow != NULL)
		lrg_air_flow_finish (flow);
	if (lrg_air_flow_component_get_smoke (self->flow) != NULL)
		lrg_air_smoke_finish (lrg_air_flow_component_get_smoke (self->flow));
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

	/* a new one for an entity without would not be found again */
	const gchar *guid = entity != NULL ? lrg_entity3d_get_guid (entity) : NULL;

	return guid != NULL ? guid : "air";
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

/* What a pane is called in a saved game: the GUID that its level gave it, or
 * the place in the level of one that has none. */
static gchar *
name_of_pane (GPtrArray *panes,
              guint      i)
{
	LrgEntity3D *entity = lrg_component_get_entity (g_ptr_array_index (panes, i));
	const gchar *guid = entity != NULL ? lrg_entity3d_get_guid (entity) : NULL;

	return guid != NULL ? g_strdup (guid) : g_strdup_printf ("#%u", i);
}

static gboolean
lrg_air_component_save (LrgSaveable     *saveable,
                        LrgSaveContext  *context,
                        GError         **error)
{
	LrgAirComponent     *self = LRG_AIR_COMPONENT (saveable);
	g_autoptr(GPtrArray) panes = NULL;
	g_autoptr(GPtrArray) liquids = NULL;
	g_autoptr(GString)   broken = g_string_new (NULL);
	LrgAirFlow          *flow = self->flow != NULL ? lrg_air_flow_component_get_flow (self->flow) : NULL;
	guint                n = 0;
	guint                i;

	(void) error;
	if (self->world == NULL)
		return TRUE;
	if (flow != NULL && lrg_air_flow_get_grid (flow) != NULL)
	{
		g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));

		for (i = 0; i < lrg_air_snapshot_get_n_rooms (snap); i++)
		{
			const LrgAirRoom *room = lrg_air_snapshot_get_room (snap, i);
			LrgAirSample      air;
			gfloat            v[5 + LRG_AIR_N_SPECIES];
			g_autofree gchar *key = NULL;
			guint             k;

			if (room->outside || !find_inside (snap, room, v) || !lrg_air_gas_get_room (lrg_air_flow_get_gas (flow), room->id, &air))
				continue;
			v[3] = (gfloat) air.pressure;
			v[4] = air.temperature;
			for (k = 0; k < LRG_AIR_N_SPECIES; k++)
				v[5u + k] = air.content[k];
			key = g_strdup_printf ("room-%u", n++);
			write_floats (context, key, v, G_N_ELEMENTS (v));
		}
	}
	lrg_save_context_write_uint (context, "rooms", n);
	panes = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_AIR_PANE_COMPONENT);
	for (i = 0; i < panes->len; i++)
		if (_lrg_air_pane_component_is_broken (g_ptr_array_index (panes, i)))
		{
			g_autofree gchar *name = name_of_pane (panes, i);

			g_string_append_printf (broken, "%s%s", broken->len > 0 ? " " : "", name);
		}
	lrg_save_context_write_string (context, "broken-panes", broken->str);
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

static gboolean
lrg_air_component_load (LrgSaveable     *saveable,
                        LrgSaveContext  *context,
                        GError         **error)
{
	LrgAirComponent     *self = LRG_AIR_COMPONENT (saveable);
	const gchar         *text;
	g_autoptr(GPtrArray) panes = NULL;
	g_autoptr(GPtrArray) liquids = NULL;
	g_auto(GStrv)        names = NULL;
	LrgAirFlow          *flow;
	guint                n = MIN ((guint) lrg_save_context_read_uint (context, "rooms", 0), 65535u);
	guint                i;
	guint                k;

	(void) error;
	if (self->world == NULL)
		return TRUE;
	/* holes first: they make other rooms */
	text = lrg_save_context_read_string (context, "broken-panes", "");
	panes = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_AIR_PANE_COMPONENT);
	names = g_strsplit (text, " ", -1);
	for (i = 0; i < panes->len; i++)
	{
		g_autofree gchar *name = name_of_pane (panes, i);

		_lrg_air_pane_component_set_broken (g_ptr_array_index (panes, i), g_strv_contains ((const gchar *const *) names, name));
	}
	(void) lrg_air_component_prepare (self);
	flow = self->flow != NULL ? lrg_air_flow_component_get_flow (self->flow) : NULL;
	if (flow != NULL && lrg_air_flow_get_grid (flow) != NULL)
	{
		g_autoptr(LrgAirSnapshot) snap = NULL;

		(void) lrg_air_grid_sync_world (lrg_air_flow_get_grid (flow), self->world);
		while (lrg_air_grid_update (lrg_air_flow_get_grid (flow)))
			;
		snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));
		/* it takes the new rooms */
		lrg_air_flow_step (flow, 0.0);
		for (i = 0; i < n; i++)
		{
			g_autofree gchar *key = g_strdup_printf ("room-%u", i);
			gfloat            v[5 + LRG_AIR_N_SPECIES];
			LrgAirSample      air;
			guint             room;

			/* a file may be damaged: no room holds more than a gun does */
			if (!read_floats (context, key, v, G_N_ELEMENTS (v)) || v[3] < 0.0f || v[3] > 1e9f || v[4] < 1.0f || v[4] > 1e5f)
				continue;
			room = lrg_air_snapshot_get_room_at (snap, v);
			if (room == 0)
				continue;
			memset (&air, 0, sizeof air);
			air.pressure = v[3];
			air.temperature = v[4];
			for (k = 0; k < LRG_AIR_N_SPECIES; k++)
			{
				air.content[k] = MAX (v[5u + k], 0.0f);
				air.density += air.content[k];
			}
			(void) lrg_air_gas_fill (lrg_air_flow_get_gas (flow), room, &air);
		}
		lrg_air_flow_step (flow, 0.0);
	}
	liquids = lrg_world3d_get_components_of_type (self->world, LRG_TYPE_LIQUID_COMPONENT);
	for (i = 0; i < liquids->len; i++)
	{
		g_autofree gchar *key = g_strdup_printf ("liquid-%u", i);

		text = lrg_save_context_read_string (context, key, NULL);
		if (text != NULL)
			_lrg_liquid_component_restore (g_ptr_array_index (liquids, i), text);
	}
	return TRUE;
}

static void
lrg_air_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_air_component_get_save_id;
	iface->save = lrg_air_component_save;
	iface->load = lrg_air_component_load;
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
	g_free (self->microphone);
	g_free (self->responses);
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
	case PROP_MICROPHONE:   g_value_set_string (value, self->microphone); break;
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
	case PROP_MICROPHONE:
		g_free (self->microphone);
		self->microphone = g_value_dup_string (value);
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
	component_class->fixed_update = lrg_air_component_fixed_update;
	component_class->late_update = lrg_air_component_late_update;
	component_class->world_entered = lrg_air_component_world_entered;
	component_class->world_exited = lrg_air_component_world_exited;

	/**
	 * LrgAirComponent:quality:
	 *
	 * How much is worked out; off at first.
	 *
	 * Since: 0.34
	 */
	properties[PROP_QUALITY] = g_param_spec_enum ("quality", NULL, "How much is worked out", LRG_TYPE_AIR_QUALITY, LRG_AIR_QUALITY_OFF, rw);

	/**
	 * LrgAirComponent:size-x:
	 *
	 * Metres along x that have air, about the entity.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "m along x", 1.0f, 4096.0f, 64.0f, rw);

	/**
	 * LrgAirComponent:size-y:
	 *
	 * Metres up from the entity.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIZE_Y] = g_param_spec_float ("size-y", NULL, "m up", 1.0f, 1024.0f, 16.0f, rw);

	/**
	 * LrgAirComponent:size-z:
	 *
	 * Metres along z.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "m along z", 1.0f, 4096.0f, 64.0f, rw);

	/**
	 * LrgAirComponent:cell:
	 *
	 * The finest cells of the grid in metres, 0 for those of the quality.  A
	 * large box gets larger ones all the same: rooms are searched in at most
	 * some 17 million cells of twice the size.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "Finest cell in m, 0 by quality", 0.0f, 1.0f, 0.0f, rw);

	/**
	 * LrgAirComponent:budget:
	 *
	 * Milliseconds of a frame it may take the thread of the game.  When it
	 * takes more it leaves things out (lrg_air_component_get_thrift()), and
	 * takes them up again when there is time.  0 for no limit.
	 *
	 * Since: 0.34
	 */
	properties[PROP_BUDGET] = g_param_spec_float ("budget", NULL, "ms a frame, 0 for no limit", 0.0f, 1000.0f, 4.0f, rw);

	/**
	 * LrgAirComponent:sound:
	 *
	 * Whether sound travels through the level.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SOUND] = g_param_spec_boolean ("sound", NULL, "Sound through the level", TRUE, rw);

	/**
	 * LrgAirComponent:flow:
	 *
	 * Whether there is wind, and gas in rooms.
	 *
	 * Since: 0.34
	 */
	properties[PROP_FLOW] = g_param_spec_boolean ("flow", NULL, "Wind and gas", TRUE, rw);

	/**
	 * LrgAirComponent:smoke:
	 *
	 * Whether there is smoke that can be seen, from medium quality on.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SMOKE] = g_param_spec_boolean ("smoke", NULL, "Smoke that can be seen", TRUE, rw);

	/**
	 * LrgAirComponent:follow-all:
	 *
	 * Whether all cloth, hair, trees, grass, water, rain and particles follow
	 * the wind (#LrgAirFlowComponent:follow-all).
	 *
	 * Since: 0.34
	 */
	properties[PROP_FOLLOW_ALL] = g_param_spec_boolean ("follow-all", NULL, "Everything soft follows the wind", TRUE, rw);

	/**
	 * LrgAirComponent:wind-speed:
	 *
	 * Of the weather, m/s in 10 m.
	 *
	 * Since: 0.34
	 */
	properties[PROP_WIND_SPEED] = g_param_spec_float ("wind-speed", NULL, "m/s at 10 m", 0.0f, 150.0f, 0.0f, rw);

	/**
	 * LrgAirComponent:wind-heading:
	 *
	 * Where it blows to, degrees from x to z.
	 *
	 * Since: 0.34
	 */
	properties[PROP_WIND_HEADING] = g_param_spec_float ("wind-heading", NULL, "Degrees from x to z", -36000.0f, 36000.0f, 0.0f, rw);

	/**
	 * LrgAirComponent:temperature:
	 *
	 * Kelvin outside.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "K outside", 50.0f, 2000.0f, 293.15f, rw);

	/**
	 * LrgAirComponent:humidity:
	 *
	 * Relative humidity outside.
	 *
	 * Since: 0.34
	 */
	properties[PROP_HUMIDITY] = g_param_spec_float ("humidity", NULL, "Relative humidity", 0.0f, 1.0f, 0.5f, rw);

	/**
	 * LrgAirComponent:microphone:
	 *
	 * #LrgAirSoundComponent:microphone.
	 *
	 * Since: 0.34
	 */
	properties[PROP_MICROPHONE] = g_param_spec_string ("microphone", NULL, "What records", NULL, rw);

	/**
	 * LrgAirComponent:responses:
	 *
	 * A file of baked responses (#LrgAirSoundComponent:responses).
	 *
	 * Since: 0.34
	 */
	properties[PROP_RESPONSES] = g_param_spec_string ("responses", NULL, "Baked responses (.rair)", NULL, rw);

	/**
	 * LrgAirComponent:background:
	 *
	 * Whether another thread works out what doors, holes and blocks do to the
	 * rooms, so that no frame waits for it: sound, wind and gas know of a door
	 * two steps later, in a very large level some more.  A large level that was
	 * not prepared (lrg_air_component_prepare()) has no walls and no rooms until
	 * its grid is made.  Without it, and offline, every step waits.
	 *
	 * Since: 0.34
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
		_lrg_air_share_set_live (self->world, self->background && !offline);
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
