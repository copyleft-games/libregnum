/* lrg-editor-air.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-air-private.h"
#include "lrg-editor-blast-private.h"
#include "lrg-editor-life-private.h"
#include "lrg-editor-ground-private.h"
#include "lrg-editor-vehicle-private.h"
#include "lrg-editor-power-private.h"
#include "lrg-editor-math.h"
#include "../air/lrg-air-devices.h"
#include "../air/lrg-air-pane-component.h"
#include "../depth/lrg-hull-wall.h"
#include "../substance/lrg-fastening.h"
#include "../substance/lrg-substance-library.h"
#include "../air/lrg-air-material.h"
#include "../air/lrg-blast.h"
#include "../air/lrg-shot-profile.h"
#include "../audio/lrg-hrtf.h"
#include "../core/lrg-engine.h"
#include "../core/lrg-registry.h"
#include "../level/lrg-level.h"
#include "../level/lrg-level-instantiate.h"
#include "../level/lrg-level-serializer.h"
#include "../level/lrg-node-physics.h"
#include "../level/lrg-node-visual.h"
#include "../liquid/lrg-liquid.h"
#include "../liquid/lrg-liquid-matter.h"
#include "../substance/lrg-climate.h"
#include "../substance/lrg-substance-library.h"
#include "../ui/lrg-property-source.h"

/* ==========================================================================
 * Things to add
 * ========================================================================== */

typedef struct
{
	const gchar *id;
	gfloat       height;             /* m over the ground it is put at */
	const gchar *parts;              /* "type:a=b;c=d|type:..." */
	gfloat       box[3];             /* a cube or, with [1] < 0, a cylinder of radius [0] and height [2]; 0 for nothing to see */
	gfloat       color[4];
} Recipe;

static const EditorAirItem items[] = {
	{ "air", "Air (whole level)", "Air", "Sound, wind, gas and smoke through the level: air3d around all there is" },
	{ "-", NULL, NULL, NULL },
	{ "air-sound", "Sound in the Air", "Sound", "An audio source that is heard through rooms and doors" },
	{ "air-listener", "Listener", "Listener", "Where the level is heard from" },
	{ "vr-head", "Head with a Headset", "Head", "Follows the headset of the player, and hears; put it below what stands for the floor of their room" },
	{ "air-gun", "Gun", "Gun", "Muzzle blast, bullet, impact, casing and smoke along its -Z" },
	{ "air-charge", "Charge", "Charge", "An explosive that waits to be set off" },
	{ "air-pane", "Window Pane", "Pane", "Glass that wind, blasts and bullets break" },
	{ "-", NULL, NULL, NULL },
	{ "air-fan", "Fan", "Fan", "Stirs the air of its room along its -Z" },
	{ "air-supply", "Supply Vent", "Supply Vent", "Blows air from outside into the room" },
	{ "air-exhaust", "Exhaust Vent", "Exhaust Vent", "Takes air from the room to the outside" },
	{ "air-tank", "Gas Tank", "Tank", "A bottle under pressure, closed" },
	{ "air-leak", "Gas Leak", "Leak", "A pipe that leaks methane" },
	{ "air-heater", "Heater", "Heater", "Warms its room with 2 kW" },
	{ "air-smoke", "Smoke", "Smoke", "Something that smokes and is warm" },
	{ "-", NULL, NULL, NULL },
	{ "liquid", "Liquid (flowing)", "Water", "A box in which water flows over floors and down stairs" },
	{ "liquid-tap", "Tap", "Tap", "0.2 litres a second" },
	{ "liquid-drain", "Drain", "Drain", "Takes a litre a second away" },
	{ "-", NULL, NULL, NULL },
	{ "bond", "Air and Liquid Joined", "Bond", "Trapped air, floods that push it out, evaporation: everything below needs one" },
	{ "vessel-tank", "Tank with Water", "Tank", "Closed, half full" },
	{ "vessel-bell", "Diving Bell", "Bell", "Open below: its air holds the water back" },
	{ "vessel-kettle", "Kettle", "Kettle", "Two litres on 2 kW" },
	{ "pipe", "Pipe", "Pipe", "From here to a point beside it; each end in a vessel or in what is there" },
	{ "pipe-pump", "Pump", "Pump", "Two litres a second, 20 m high" },
	{ "hatch", "Water on a Door", "Hatch", "A door that water presses on" },
	{ "dew", "Pane that Steams Up", "Pane", "Single glass that becomes white with dew" },
	{ "bubbles", "Leak under Water", "Bubbles", "Propane that comes up in bubbles" },
	{ "spill", "Burning Oil", "Oil", "20 kg of crude oil, on a floor or on water, that burns" },
	{ "sea-column", "Sea with its Depth", "Sea", "Salt and warmth of the sea, and the pressure they make" },
	{ "hull", "Hull (ship or base)", "Hull", "What the rooms and walls below it are part of: creaks, leaks, floods" },
	{ "hull-room", "Hull Room", "Room", "A cabin of a hull; put it below the hull" },
	{ "hull-tank", "Ballast Tank", "Ballast Tank", "A tank with a flood port, a vent and compressed air; put it below the hull" },
	{ "hull-wall", "Hull Wall", "Wall", "2 x 2 m of steel that bears the sea; put it below the hull" },
	{ "hull-hatch", "Hatch", "Hatch", "A round door that holds 15 bar until it does not; put it below the hull" },
	{ "ocean", "Ocean", "Ocean", "Open water to the horizon at this height, with waves, swell and tide" },
	{ "ocean-raft", "Raft", "Raft", "A foam raft; put raft-part3d entities below it to build it" },
	{ "ocean-swimmer", "Swimmer", "Swimmer", "Somebody who walks, swims, dives and climbs" }
};

static const Recipe recipes[] = {
	{ "air", 0.0f, "air3d:quality=medium", { 0 }, { 0 } },
	{ "air-sound", 1.0f, "audio-source:air-level=80", { 0 }, { 0 } },
	{ "air-listener", 1.7f, "audio-listener:", { 0 }, { 0 } },
	{ "vr-head", 1.7f, "vr-head:|audio-listener:", { 0 }, { 0 } },
	{ "air-gun", 1.5f, "air-gun3d:profile=pistol-9mm", { 0 }, { 0 } },
	{ "air-charge", 0.0f, "air-charge3d:mass=0.15;explosive=tnt|air-surface3d:solid=FALSE", { 0.1f, 0.05f, 0.1f }, { 0.55f, 0.5f, 0.35f, 1.0f } },
	{ "air-pane", 1.5f, "air-surface3d:material=glass|air-pane3d:size-x=1;size-y=1;size-z=0.01;thickness=0.004", { 1.0f, 1.0f, 0.01f },
	  { 0.75f, 0.87f, 0.92f, 0.35f } },
	{ "air-fan", 1.0f, "air-vent3d:kind=fan;flow=0.5;radius=0.2", { 0 }, { 0 } },
	{ "air-supply", 2.2f, "air-vent3d:kind=supply;flow=0.05;pressure=100;radius=0.1", { 0 }, { 0 } },
	{ "air-exhaust", 2.2f, "air-vent3d:kind=exhaust;flow=0.03;pressure=30;radius=0.06", { 0 }, { 0 } },
	{ "air-tank", 0.45f, "air-tank3d:gas=air;volume=0.012;pressure=2e7;hole=0.004|air-surface3d:material=metal", { 0.09f, -1.0f, 0.8f }, { 0.75f, 0.7f, 0.2f, 1.0f } },
	{ "air-leak", 0.5f, "air-source3d:species=methane;rate=1", { 0 }, { 0 } },
	{ "air-heater", 0.4f, "air-source3d:species=water-vapour;rate=0;watts=2000|air-surface3d:material=metal", { 0.6f, 0.5f, 0.15f }, { 0.85f, 0.83f, 0.8f, 1.0f } },
	{ "air-smoke", 0.1f, "air-smoke3d:soot=0.5;watts=500", { 0 }, { 0 } },
	{ "liquid", 1.5f, "liquid3d:liquid=water;size-x=10;size-y=4;size-z=10;cell=0.25", { 0 }, { 0 } },
	{ "liquid-tap", 1.0f, "liquid-source3d:rate=0.0002;radius=0.01", { 0 }, { 0 } },
	{ "liquid-drain", 0.0f, "liquid-source3d:rate=-0.001;radius=0.1", { 0 }, { 0 } },
	{ "bond", 0.0f, "bond3d:", { 0 }, { 0 } },
	{ "vessel-tank", 0.0f, "vessel3d:area=1;height=1.5;fill=0.75|air-surface3d:solid=FALSE", { 0.564f, -1.0f, 1.5f }, { 0.55f, 0.65f, 0.72f, 0.35f } },
	{ "vessel-bell", 0.0f, "vessel3d:area=2;height=2.2;open-bottom=TRUE|air-surface3d:solid=FALSE", { 0.798f, -1.0f, 2.2f }, { 0.75f, 0.62f, 0.30f, 0.5f } },
	{ "vessel-kettle", 0.9f, "vessel3d:area=0.025;height=0.18;fill=0.08;watts=2000;open-top=TRUE|air-surface3d:solid=FALSE", { 0.089f, -1.0f, 0.18f },
	  { 0.7f, 0.7f, 0.72f, 1.0f } },
	{ "pipe", 1.0f, "pipe3d:diameter=0.05;to-x=2", { 0 }, { 0 } },
	{ "pipe-pump", 0.2f, "pipe3d:diameter=0.05;to-y=3;check=TRUE;pump-pressure=2e5;pump-flow=0.002", { 0 }, { 0 } },
	{ "hatch", 1.0f, "hatch3d:size-x=0.9;size-y=2;size-z=0.05", { 0.9f, 2.0f, 0.05f }, { 0.5f, 0.52f, 0.5f, 1.0f } },
	{ "dew", 1.5f, "dew3d:area=1", { 1.0f, 1.0f, 0.01f }, { 0.75f, 0.87f, 0.92f, 0.25f } },
	{ "bubbles", 0.0f, "bond-source3d:what=propane;rate=2;bubble=0.006", { 0 }, { 0 } },
	{ "spill", 0.1f, "bond-source3d:what=crude-oil;mass=20;lit=TRUE", { 0 }, { 0 } },
	{ "sea-column", 0.0f, "sea-column3d:size=2000", { 0 }, { 0 } },
	{ "hull", 0.0f, "hull3d:material=mild-steel;thickness=0.01", { 0 }, { 0 } },
	{ "hull-room", 0.0f, "hull-room3d:kind=cabin;size-x=2;size-y=2;size-z=3", { 0 }, { 0 } },
	{ "hull-tank", 0.0f, "hull-room3d:kind=tank;size-x=1;size-y=1;size-z=1;port=0.02;vent=0.002;water=1", { 0 }, { 0 } },
	{ "hull-wall", 0.0f, "hull-part3d:shape=plate;size-x=2;size-y=2;size-z=0.02;thickness=0.02", { 2.0f, 2.0f, 0.02f }, { 0.6f, 0.62f, 0.58f, 1.0f } },
	{ "hull-hatch", 0.0f, "hull-part3d:shape=disc;size-x=0.8;size-y=0.8;size-z=0.04;thickness=0.03;clamped=FALSE;holds=1500000", { 0.8f, 0.8f, 0.04f },
	  { 0.75f, 0.2f, 0.1f, 1.0f } },
	{ "ocean", 0.0f, "ocean3d:wind-speed=7;depth=30", { 0 }, { 0 } },
	{ "ocean-raft", 0.3f, "raft3d:friction=0.7|raft-part3d:kind=foam;size-x=3;size-y=0.4;size-z=2", { 3.0f, 0.4f, 2.0f }, { 0.85f, 0.83f, 0.75f, 1.0f } },
	{ "ocean-swimmer", 0.0f, "swimmer3d:training=0.3", { 0 }, { 0 } }
};

const EditorAirItem *
editor_air_items (guint *out_n)
{
	*out_n = G_N_ELEMENTS (items);
	return items;
}

gboolean
editor_air_has_item (const gchar *id)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (recipes); i++)
		if (g_strcmp0 (recipes[i].id, id) == 0)
			return TRUE;
	return FALSE;
}

static GType
type_of (const gchar *name)
{
	LrgRegistry *registry = lrg_engine_get_registry (lrg_engine_get_default ());

	/* an editor that never played has no registry yet */
	if (registry == NULL && lrg_engine_startup (lrg_engine_get_default (), NULL))
		registry = lrg_engine_get_registry (lrg_engine_get_default ());
	return registry != NULL ? lrg_registry_lookup (registry, name) : G_TYPE_INVALID;
}

static GParamSpec *
spec_of (const gchar *type,
         const gchar *property)
{
	const GType             gtype = type_of (type);
	g_autoptr(GTypeClass)   klass = gtype != G_TYPE_INVALID && G_TYPE_IS_OBJECT (gtype) ? g_type_class_ref (gtype) : NULL;

	/* a type that is registered keeps its class */
	return klass != NULL ? g_object_class_find_property (G_OBJECT_CLASS (klass), property) : NULL;
}

/* Calls back for each "a=b" of @values with a value of the type the property has. */
typedef void (*ValueFunc) (const gchar *key, const GValue *value, gpointer data);

static void
each_value (const gchar *type,
            const gchar *values,
            ValueFunc    func,
            gpointer     data)
{
	g_auto(GStrv) pairs = g_strsplit (values, ";", -1);
	guint         i;

	for (i = 0; pairs[i] != NULL; i++)
	{
		gchar          *eq = strchr (pairs[i], '=');
		GParamSpec     *spec;
		g_auto(GValue)  value = G_VALUE_INIT;

		if (eq == NULL)
			continue;
		*eq = '\0';
		spec = spec_of (type, pairs[i]);
		if (spec != NULL)
			g_value_init (&value, G_PARAM_SPEC_VALUE_TYPE (spec));
		/* these are tables of the editor: what is wrong in them is wrong for everybody */
		if (spec == NULL || !lrg_property_value_from_string (&value, eq + 1) || g_param_value_validate (spec, &value))
			g_warning ("%s has no %s that can be \"%s\"", type, pairs[i], eq + 1);
		else
			func (pairs[i], &value, data);
	}
}

static void
into_desc (const gchar  *key,
           const GValue *value,
           gpointer      data)
{
	lrg_component_desc_set_value (data, key, value);
}

static LrgComponentDesc *
make_desc (const gchar *type,
           const gchar *values)
{
	LrgComponentDesc *desc = lrg_component_desc_new (type);

	each_value (type, values, into_desc, desc);
	return desc;
}

typedef struct
{
	gfloat min[3];
	gfloat max[3];
} Extent;

static gboolean
measure_node (LrgNode  *node,
              gpointer  data)
{
	Extent *all = data;
	gfloat  own[2][3];
	gfloat  m[16];
	gfloat  lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
	gfloat  hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	guint   corner;
	guint   k;

	if (lrg_node_get_is_2d (node) || !lrg_editor_node_get_local_bounds (node, own[0], own[1]))
		return TRUE;
	lrg_editor_node_get_world_matrix (node, m);
	for (corner = 0; corner < 8; corner++)
	{
		const gfloat in[3] = { own[corner & 1u][0], own[corner >> 1 & 1u][1], own[corner >> 2][2] };
		gfloat       p[3];

		lrg_editor_math_transform_point (m, in, p);
		for (k = 0; k < 3; k++)
		{
			lo[k] = MIN (lo[k], p[k]);
			hi[k] = MAX (hi[k], p[k]);
		}
	}
	/* a ground to stand on says nothing of how large the place is */
	if (hi[1] - lo[1] < 1.0f && (hi[0] - lo[0]) * (hi[2] - lo[2]) > 2500.0f)
		return TRUE;
	for (k = 0; k < 3; k++)
	{
		all->min[k] = MIN (all->min[k], lo[k]);
		all->max[k] = MAX (all->max[k], hi[k]);
	}
	return TRUE;
}

/* The box a level's nodes take, for an air that is put round it. */
static void
measure_level (LrgEditor *editor,
               gfloat    *min,
               gfloat    *max)
{
	LrgLevel *level = lrg_editor_get_level (editor);
	Extent    all = { { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT }, { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT } };
	guint     k;

	if (level != NULL && lrg_level_get_root (level) != NULL)
		lrg_node_foreach (lrg_level_get_root (level), measure_node, &all);
	for (k = 0; k < 3; k++)
	{
		const gboolean any = all.min[0] <= all.max[0];

		min[k] = any ? all.min[k] - 1.0f : k == 1 ? 0.0f : -8.0f;
		max[k] = any ? all.max[k] + 1.0f : k == 1 ? 6.0f : 8.0f;
	}
}

static LrgNode *
make_air (const gfloat *min,
          const gfloat *max,
          const gchar  *quality)
{
	LrgNode                    *node = lrg_node_new ("Air");
	g_autofree gchar           *text = NULL;
	g_autoptr(LrgComponentDesc) desc = NULL;
	gchar                       n[3][G_ASCII_DTOSTR_BUF_SIZE];
	guint                       k;

	for (k = 0; k < 3; k++)
		g_ascii_formatd (n[k], sizeof n[k], "%.4g", ceil (CLAMP (max[k] - min[k], 2.0f, k == 1 ? 1024.0f : 4096.0f)));
	text = g_strdup_printf ("quality=%s;size-x=%s;size-y=%s;size-z=%s", quality, n[0], n[1], n[2]);
	desc = make_desc ("air3d", text);
	lrg_node_add_component (node, desc);
	/* it stands in the middle of the bottom */
	lrg_node_set_location_xyz (node, 0.5f * (min[0] + max[0]), min[1], 0.5f * (min[2] + max[2]));
	return node;
}

static LrgNode *
find_air (LrgNode *node)
{
	GPtrArray *children;
	guint      i;

	if (lrg_node_find_component (node, "air3d") != NULL)
		return node;
	children = lrg_node_get_children (node);
	for (i = 0; i < children->len; i++)
	{
		LrgNode *found = find_air (g_ptr_array_index (children, i));

		if (found != NULL)
			return found;
	}
	return NULL;
}

LrgNode *
editor_air_make_node (const gchar  *name,
                      const gchar  *components,
                      const gfloat *box,
                      const gfloat *color)
{
	LrgNode       *node = lrg_node_new (name);
	g_auto(GStrv)  parts = g_strsplit (components, "|", -1);
	guint          i;

	for (i = 0; parts[i] != NULL; i++)
	{
		gchar                      *colon = strchr (parts[i], ':');
		g_autoptr(LrgComponentDesc) desc = NULL;

		*colon = '\0';
		desc = make_desc (parts[i], colon + 1);
		lrg_node_add_component (node, desc);
	}
	if (box[0] > 0.0f)
	{
		const gboolean           round = box[1] < 0.0f;
		g_autoptr(LrgNodeVisual) visual = lrg_node_visual_new (LRG_NODE_VISUAL_PRIMITIVE);
		g_autoptr(LrgMaterial3D) material = lrg_material3d_new_with_color (color[0], color[1], color[2], color[3]);

		lrg_node_visual_set_primitive (visual, round ? LRG_PRIMITIVE_CYLINDER : LRG_PRIMITIVE_CUBE);
		lrg_node_visual_set_material (visual, material);
		if (round)
		{
			lrg_node_visual_set_param_double (visual, "radius", box[0]);
			lrg_node_visual_set_param_double (visual, "height", box[2]);
		}
		else
		{
			lrg_node_visual_set_param_double (visual, "size_x", box[0]);
			lrg_node_visual_set_param_double (visual, "size_y", box[1]);
			lrg_node_visual_set_param_double (visual, "size_z", box[2]);
		}
		lrg_node_set_visual (node, visual);
	}
	return node;
}

LrgNode *
editor_air_create (LrgEditor    *editor,
                   const gchar  *id,
                   const gfloat *at,
                   LrgNode      *parent)
{
	const Recipe       *recipe = NULL;
	const gchar        *name = NULL;
	g_autoptr(LrgNode)  node = NULL;
	guint               i;

	for (i = 0; i < G_N_ELEMENTS (recipes); i++)
		if (g_strcmp0 (recipes[i].id, id) == 0)
			recipe = &recipes[i];
	for (i = 0; i < G_N_ELEMENTS (items); i++)
		if (g_strcmp0 (items[i].id, id) == 0)
			name = items[i].name;
	if (recipe == NULL || lrg_editor_get_level (editor) == NULL)
		return NULL;
	if (strcmp (id, "air") == 0)
	{
		gfloat min[3];
		gfloat max[3];

		measure_level (editor, min, max);
		node = make_air (min, max, "medium");
		parent = NULL;
	}
	else
	{
		node = editor_air_make_node (name, recipe->parts, recipe->box, recipe->color);
		lrg_node_set_location_xyz (node, at[0], at[1] + (parent == NULL ? recipe->height : 0.0f), at[2]);
	}
	if (strcmp (id, "air-pane") == 0)
	{
		/* bullets and shards need something to hit */
		g_autoptr(LrgNodePhysics)      physics = lrg_node_physics_new (LRG_DYNAMICS_BODY_STATIC);
		g_autoptr(LrgNodePhysicsShape) shape = lrg_node_physics_shape_new (LRG_COLLIDER3D_BOX);

		lrg_node_physics_shape_set_half_extents (shape, 0.5f, 0.5f, 0.005f);
		lrg_node_physics_add_shape (physics, shape);
		lrg_node_set_physics (node, physics);
	}
	lrg_editor_insert_node (editor, node, parent, -1);
	return node;         /* the level holds it */
}

/* ==========================================================================
 * Properties
 * ========================================================================== */

#define MATERIALS "@materials"
#define GUNS      "@guns"
#define LIQUIDS   "@liquids"
#define POURED    "@poured"
#define MATTERS   "@matters"
#define HULLS     "@hulls"
#define STUFFS    "@stuffs"
#define COATS     "@coats"
#define CLIMATES  "@climates"
#define HEADS     "@heads"
#define GASES     "@gases"
#define JOINTS    "@joints"
#define SUBSTANCES "@substances"

static const EditorAirField fields[] = {
	{ "air3d", "quality", "Quality", "Air", NULL },
	{ "air3d", "budget", "Budget (ms a frame)", "Air", "range:0,20,0.5" },
	{ "air3d", "sound", "Sound", "Air", NULL },
	{ "air3d", "flow", "Wind and gas", "Air", NULL },
	{ "air3d", "smoke", "Smoke", "Air", NULL },
	{ "air3d", "follow-all", "All follows the wind", "Air", NULL },
	{ "air3d", "size-x", "Width x (m)", "Box", "range:1,4096,1" },
	{ "air3d", "size-y", "Height y (m)", "Box", "range:1,1024,1" },
	{ "air3d", "size-z", "Depth z (m)", "Box", "range:1,4096,1" },
	{ "air3d", "cell", "Cell (m, 0: by quality)", "Box", "range:0,1,0.0625" },
	{ "air3d", "wind-speed", "Wind at 10 m (m/s)", "Weather", "range:0,150,0.5" },
	{ "air3d", "wind-heading", "Wind goes to (\302\260 from x to z)", "Weather", "range:-360,360,5" },
	{ "air3d", "temperature", "Outside (K)", "Weather", "range:50,2000,1" },
	{ "air3d", "humidity", "Humidity (0 to 1)", "Weather", "range:0,1,0.05" },
	{ "air3d", "seed", "Seed of the gusts", "Weather", NULL },
	{ "air3d", "microphone", "Heard by", "Sound", "enum-strings:ear,body-camera,phone,measuring" },
	{ "air3d", "ears", "Ears", "Sound", NULL },
	{ "air3d", "head", "Whose ears, if binaural", "Sound", HEADS },
	{ "air3d", "responses-path", "Baked responses (.rair)", "Sound", NULL },
	{ "air-sound3d", "size-x", "Width x (m)", "Box", "range:1,4096,1" },
	{ "air-sound3d", "size-y", "Height y (m)", "Box", "range:1,1024,1" },
	{ "air-sound3d", "size-z", "Depth z (m)", "Box", "range:1,4096,1" },
	{ "air-sound3d", "cell", "Cell (m)", "Box", "range:0.02,1,0.0625" },
	{ "air-sound3d", "live-cell", "Cell of live waves (m, 0: none)", "Waves", "range:0,2,0.125" },
	{ "air-sound3d", "reach", "Waves go (m)", "Waves", "range:3,100,1" },
	{ "air-sound3d", "responses-path", "Baked responses (.rair)", "Waves", NULL },
	{ "air-sound3d", "max-responses", "Rooms at a time", "Limits", "range:1,32,1" },
	{ "air-sound3d", "max-sources", "Sounds at a time", "Limits", NULL },
	{ "air-sound3d", "draughts", "Openings that rush", "Limits", NULL },
	{ "air-sound3d", "bus", "Mixer bus", "Ear", NULL },
	{ "air-sound3d", "full-scale", "Loudest (dB)", "Ear", "range:40,200,1" },
	{ "air-sound3d", "ears", "Ears", "Ear", NULL },
	{ "air-sound3d", "head", "Whose ears, if binaural", "Ear", HEADS },
	{ "air-sound3d", "microphone", "Heard by", "Ear", "enum-strings:ear,body-camera,phone,measuring" },
	{ "air-flow3d", "size-x", "Width x (m)", "Box", "range:1,4096,1" },
	{ "air-flow3d", "size-y", "Height y (m)", "Box", "range:1,1024,1" },
	{ "air-flow3d", "size-z", "Depth z (m)", "Box", "range:1,4096,1" },
	{ "air-flow3d", "cell", "Cell (m)", "Box", "range:0.02,4,0.0625" },
	{ "air-flow3d", "live", "Follows doors", "Box", NULL },
	{ "air-flow3d", "wind-speed", "Wind at 10 m (m/s)", "Weather", "range:0,150,0.5" },
	{ "air-flow3d", "wind-heading", "Wind goes to (\302\260 from x to z)", "Weather", "range:-360,360,5" },
	{ "air-flow3d", "roughness", "Roughness of the land (m)", "Weather", "range:0.0003,3,0.01" },
	{ "air-flow3d", "turbulence", "Gusts (1: usual)", "Weather", "range:0,3,0.1" },
	{ "air-flow3d", "seed", "Seed of the gusts", "Weather", NULL },
	{ "air-flow3d", "pressure", "Pressure outside (Pa)", "Weather", NULL },
	{ "air-flow3d", "temperature", "Outside (K)", "Weather", "range:50,2000,1" },
	{ "air-flow3d", "humidity", "Humidity (0 to 1)", "Weather", "range:0,1,0.05" },
	{ "air-flow3d", "gravity", "Gravity (m/s\302\262)", "Weather", "range:0,1000,0.1" },
	{ "air-flow3d", "layers", "Air by height in rooms", "Layers", NULL },
	{ "air-flow3d", "layer-thickness", "Layer (m thick)", "Layers", "range:0.25,100,0.05" },
	{ "air-flow3d", "push-bodies", "Pushes bodies", "Forces", NULL },
	{ "air-flow3d", "follow-all", "All follows the wind", "Forces", NULL },
	{ "air-flow3d", "smoke", "Smoke", "Smoke", NULL },
	{ "air-flow3d", "smoke-size-x", "Smoke box x (m)", "Smoke", "range:1,256,1" },
	{ "air-flow3d", "smoke-size-y", "Smoke box y (m)", "Smoke", "range:1,256,1" },
	{ "air-flow3d", "smoke-size-z", "Smoke box z (m)", "Smoke", "range:1,256,1" },
	{ "air-flow3d", "smoke-level", "Coarser by (0 to 2)", "Smoke", "range:0,2,1" },
	{ "air-follow3d", "follow", "Follows the wind", "Wind", NULL },
	{ "air-follow3d", "children", "With all below", "Wind", NULL },
	{ "air-follow3d", "strength", "Share of the wind", "Wind", "range:0,10,0.1" },
	{ "air-surface3d", "material", "Material", "Surface", MATERIALS },
	{ "air-surface3d", "solid", "Air stops at it", "Surface", NULL },
	{ "air-gun3d", "profile", "Weapon", "Gun", GUNS },
	{ "air-gun3d", "profile-path", "Its own data (.yaml)", "Gun", NULL },
	{ "air-gun3d", "range", "Bullets fly (m)", "Gun", "range:1,100000,10" },
	{ "air-gun3d", "damage", "Damage (1: as in life)", "Gun", "range:0,100,0.1" },
	{ "air-gun3d", "spread", "Strays (\302\260)", "Gun", "range:0,45,0.1" },
	{ "air-gun3d", "max-casings", "Casings that lie about", "Gun", "range:0,4096,10" },
	{ "air-gun3d", "flash", "Muzzle flash", "Gun", NULL },
	{ "air-gun3d", "firing", "Fires from the start", "Gun", NULL },
	{ "air-charge3d", "mass", "Mass (kg)", "Charge", "range:0.000001,1000000,0.01" },
	{ "air-charge3d", "explosive", "Explosive", "Charge", "enum-strings:tnt,c4,petn,comp-b,anfo,black-powder" },
	{ "air-charge3d", "on-ground", "On the ground", "Charge", NULL },
	{ "air-charge3d", "fuse", "Fuse (s, below 0: waits)", "Charge", "range:-1,3600,0.5" },
	{ "air-charge3d", "damage", "Damage (1: as in life)", "Charge", "range:0,100,0.1" },
	{ "air-charge3d", "walls", "Walls count to (m)", "Charge", "range:0,100,1" },
	{ "air-charge3d", "lit", "Lit from the start", "Charge", NULL },
	{ "air-pane3d", "size-x", "Size x (m)", "Pane", "range:0.001,100,0.05" },
	{ "air-pane3d", "size-y", "Size y (m)", "Pane", "range:0.001,100,0.05" },
	{ "air-pane3d", "size-z", "Size z (m)", "Pane", "range:0.001,100,0.05" },
	{ "air-pane3d", "thickness", "Glass (m thick)", "Pane", "range:0.0001,1,0.001" },
	{ "air-pane3d", "strength", "Strength (MPa)", "Pane", "range:0.01,10000,1" },
	{ "air-pane3d", "shards", "Shards", "Pane", "range:0,400,1" },
	{ "air-pane3d", "broken", "Broken from the start", "Pane", NULL },
	{ "air-smoke3d", "soot", "Soot (g/s)", "Smoke", "range:0,10000,0.1" },
	{ "air-smoke3d", "watts", "Heat (W)", "Smoke", "range:0,100000000,100" },
	{ "air-smoke3d", "radius", "Radius (m)", "Smoke", "range:0.01,10,0.05" },
	{ "air-smoke3d", "speed", "Blown up with (m/s)", "Smoke", "range:0,300,0.5" },
	{ "air-vent3d", "kind", "Kind", "Vent", NULL },
	{ "air-vent3d", "flow", "Flow (m\302\263/s)", "Vent", "range:0,10000,0.01" },
	{ "air-vent3d", "pressure", "Stalls at (Pa)", "Vent", "range:0.1,1000000,10" },
	{ "air-vent3d", "radius", "Radius (m)", "Vent", "range:0.01,50,0.01" },
	{ "air-vent3d", "depth", "Takes air behind it at (m)", "Vent", "range:0,1000,0.1" },
	{ "air-vent3d", "running", "Running", "Vent", NULL },
	{ "air-tank3d", "gas", "Gas", "Tank", GASES },
	{ "air-tank3d", "volume", "Volume (m\302\263)", "Tank", "range:0.000001,1000000,0.001" },
	{ "air-tank3d", "pressure", "Pressure, absolute (Pa)", "Tank", "range:0,1000000000,100000" },
	{ "air-tank3d", "temperature", "Temperature (K)", "Tank", "range:1,5000,1" },
	{ "air-tank3d", "hole", "Valve or hole (m across)", "Tank", "range:0,100,0.001" },
	{ "air-tank3d", "open", "Open", "Tank", NULL },
	{ "air-source3d", "species", "Gas", "Source", NULL },
	{ "air-source3d", "rate", "Rate (g/s)", "Source", "range:0,1000000,0.1" },
	{ "air-source3d", "watts", "Heat (W)", "Source", "range:-100000000,100000000,100" },
	{ "air-source3d", "temperature", "Temperature (K)", "Source", "range:1,5000,1" },
	{ "air-source3d", "running", "Running", "Source", NULL },
	{ "sea-column3d", "salinity", "Salt (35: ocean)", "Sea", "range:0,42,1" },
	{ "sea-column3d", "surface-temperature", "At the surface (K)", "Sea", "range:271.15,313.15,0.5" },
	{ "sea-column3d", "deep-temperature", "Far down (K)", "Sea", "range:271.15,313.15,0.5" },
	{ "sea-column3d", "thermocline", "Gets cold within (m)", "Sea", "range:0,10000,10" },
	{ "sea-column3d", "size", "Size of the sea (m, 0: none)", "Sea", "range:0,1000000,100" },
	{ "sea-column3d", "depth", "To the bottom (m)", "Sea", "range:0.1,12000,10" },
	{ "hull3d", "material", "Material", "Walls", HULLS },
	{ "hull3d", "thickness", "Thickness (m)", "Walls", "range:0.00001,10,0.001" },
	{ "hull3d", "spacing", "Frames each (m, 0: none)", "Walls", "range:0,1000,0.05" },
	{ "hull3d", "rib-height", "Frame, height (m)", "Walls", "range:0,100,0.01" },
	{ "hull3d", "rib-thickness", "Frame, thickness (m)", "Walls", "range:0,10,0.001" },
	{ "hull3d", "creep", "Gives in slowly (0: only at its limit)", "Failure", "range:0,1000,0.1" },
	{ "hull3d", "noise", "Creaks", "Failure", "range:0,100,0.1" },
	{ "hull3d", "fatigue", "Dives add up", "Failure", NULL },
	{ "hull3d", "fatigue-rate", "A dive counts for", "Failure", "range:0,1000000000,1" },
	{ "hull3d", "seed", "Seed", "Failure", NULL },
	{ "hull3d", "clearance", "Room round doors before they jam (m)", "Failure", "range:0,1,0.001" },
	{ "hull3d", "sound", "Is heard", "Look and sound", NULL },
	{ "hull3d", "draw", "Water is drawn", "Look and sound", NULL },
	{ "hull3d", "strain-scale", "Drawn strain over real strain", "Look and sound", "range:0,1000,1" },
	{ "hull-room3d", "kind", "Kind", "Room", NULL },
	{ "hull-room3d", "shape", "Shape", "Room", NULL },
	{ "hull-room3d", "size-x", "Size x (m)", "Room", "range:0.01,10000,0.1" },
	{ "hull-room3d", "size-y", "Size y (m)", "Room", "range:0.01,10000,0.1" },
	{ "hull-room3d", "size-z", "Size z (m)", "Room", "range:0.01,10000,0.1" },
	{ "hull-room3d", "volume", "Volume of a bottle (m\302\263)", "Room", "range:0.00001,1000000,0.01" },
	{ "hull-room3d", "water", "Water in it (0 to 1)", "Contents", "range:0,1,0.05" },
	{ "hull-room3d", "pressure", "Pressure, absolute (Pa)", "Contents", "range:0,1000000000,100000" },
	{ "hull-room3d", "temperature", "Temperature (K)", "Contents", "range:1,5000,1" },
	{ "hull-room3d", "port", "Flood port (m\302\262, 0: none)", "Valves and pump", "range:0,1000,0.005" },
	{ "hull-room3d", "vent", "Vent (m\302\262)", "Valves and pump", "range:0,1000,0.0005" },
	{ "hull-room3d", "valve", "Compressed air (m\302\262)", "Valves and pump", "range:0,1,0.00001" },
	{ "hull-room3d", "pump-rate", "Pump (m\302\263/s, 0: none)", "Valves and pump", "range:0,1000,0.001" },
	{ "hull-room3d", "pump-pressure", "Pump stalls at (Pa)", "Valves and pump", "range:1,1000000000,100000" },
	{ "hull-room3d", "flood", "Vent open", "Valves and pump", "range:0,1,0.1" },
	{ "hull-room3d", "blow", "Air on", "Valves and pump", "range:0,1,0.1" },
	{ "hull-room3d", "pump", "Pump runs (below 0: in)", "Valves and pump", "range:-1,1,0.1" },
	{ "hull-part3d", "shape", "Shape", "Wall", NULL },
	{ "hull-part3d", "material", "Material (empty: the hull's)", "Wall", HULLS },
	{ "hull-part3d", "size-x", "Size x (m, 0: as drawn)", "Wall", "range:0,10000,0.1" },
	{ "hull-part3d", "size-y", "Size y (m)", "Wall", "range:0,10000,0.1" },
	{ "hull-part3d", "size-z", "Size z (m)", "Wall", "range:0,10000,0.1" },
	{ "hull-part3d", "thickness", "Thickness (m, 0: the hull's)", "Wall", "range:0,10,0.001" },
	{ "hull-part3d", "spacing", "Ribs each (m, 0: the hull's)", "Wall", "range:-1,1000,0.05" },
	{ "hull-part3d", "rib-height", "Rib, height (m)", "Wall", "range:0,100,0.01" },
	{ "hull-part3d", "rib-thickness", "Rib, thickness (m)", "Wall", "range:0,10,0.001" },
	{ "hull-part3d", "quality", "Workmanship (1: good)", "Wall", "range:0.01,10,0.05" },
	{ "hull-part3d", "out-of-round", "Out of round by (m, 0: usual)", "Wall", "range:0,100,0.001" },
	{ "hull-part3d", "clamped", "Welded in", "Wall", NULL },
	{ "hull-part3d", "holds", "Holds (Pa, 0: worked out)", "Wall", "range:0,10000000000,100000" },
	{ "hull-part3d", "from", "Room before it (empty: look)", "Between", NULL },
	{ "hull-part3d", "to", "Room behind it (empty: look)", "Between", NULL },
	{ "hull-part3d", "open", "Open (0 to 1)", "Between", "range:0,1,0.1" },
	{ "hull-part3d", "broken", "Torn open from the start", "Between", NULL },
	{ "hull-part3d", "bends", "Is seen to bend", "Look", NULL },
	{ "hull-part3d", "half", "A dome, not a ball", "Look", NULL },
	{ "hull-mount3d", "kind", "Kind", "On the wall", NULL },
	{ "hull-mount3d", "to-x", "Other end x (m)", "On the wall", "range:-1000,1000,0.05" },
	{ "hull-mount3d", "to-y", "Other end y (m)", "On the wall", "range:-1000,1000,0.05" },
	{ "hull-mount3d", "to-z", "Other end z (m)", "On the wall", "range:-1000,1000,0.05" },
	{ "hull-mount3d", "radius", "Radius (m)", "On the wall", "range:0.0001,10,0.001" },
	{ "hull-mount3d", "holds", "Comes off after (m, 0: never)", "On the wall", "range:0,100,0.005" },
	{ "ship3d", "mass", "Mass without water in it (kg)", "Ship", "range:0.01,10000000000,100" },
	{ "ship3d", "center-x", "Weight at x (m)", "Ship", "range:-10000,10000,0.05" },
	{ "ship3d", "center-y", "Weight at y (m, below 0: upright)", "Ship", "range:-10000,10000,0.05" },
	{ "ship3d", "center-z", "Weight at z (m)", "Ship", "range:-10000,10000,0.05" },
	{ "ship3d", "propeller", "Propeller (m across)", "Drive", "range:0,100,0.05" },
	{ "ship3d", "turns", "Turns a second", "Drive", "range:0,1000,0.5" },
	{ "ship3d", "fins", "Rudder and planes (m\302\262 each)", "Drive", "range:0,10000,0.05" },
	{ "ship3d", "stern", "They are behind it by (m)", "Drive", "range:-10000,10000,0.1" },
	{ "ship3d", "capacity", "Battery (J, 0: endless)", "Drive", "range:0,1000000000000000,1000000" },
	{ "ship3d", "hold-depth", "Keeps its depth", "Depth", NULL },
	{ "ship3d", "target-depth", "At (m)", "Depth", "range:0,12000,1" },
	{ "liquid3d", "liquid", "Liquid", "Liquid", LIQUIDS },
	{ "liquid3d", "size-x", "Width x (m)", "Box", "range:0,4096,1" },
	{ "liquid3d", "size-y", "Height y (m)", "Box", "range:0,4096,1" },
	{ "liquid3d", "size-z", "Depth z (m)", "Box", "range:0,4096,1" },
	{ "liquid3d", "cell", "Cell (m)", "Box", "range:0.02,8,0.0625" },
	{ "liquid3d", "follow", "Follows doors", "Box", NULL },
	{ "liquid3d", "floating", "Bodies float", "Liquid", NULL },
	{ "liquid3d", "water-depth", "Depth of drawn water (m)", "Liquid", "range:0,100000,1" },
	{ "liquid3d", "roughness", "Roughness of floors (Manning n)", "Liquid", "range:0,1,0.001" },
	{ "liquid3d", "rain", "Rain (mm an hour)", "Liquid", "range:0,100000,1" },
	{ "liquid3d", "capture", "See through it", "Liquid", NULL },
	{ "liquid3d", "temperature", "Temperature (K, 0: its own)", "Heat", "range:0,3000,1" },
	{ "liquid3d", "air-temperature", "Air (K)", "Heat", "range:0,3000,1" },
	{ "liquid3d", "air-transfer", "Into the air (W/m\302\262K)", "Heat", "range:0,10000,1" },
	{ "liquid3d", "wall-temperature", "Floors (K)", "Heat", "range:0,3000,1" },
	{ "liquid3d", "wall-transfer", "Into floors (W/m\302\262K)", "Heat", "range:0,10000,10" },
	{ "liquid-source3d", "rate", "Flow (m\302\263/s, below 0: drain)", "Source", "range:-1000,1000,0.0001" },
	{ "liquid-source3d", "radius", "Radius (m)", "Source", "range:0,1000,0.01" },
	{ "liquid-source3d", "velocity-x", "Speed x (m/s)", "Source", "range:-100,100,0.1" },
	{ "liquid-source3d", "velocity-y", "Speed y (m/s)", "Source", "range:-100,100,0.1" },
	{ "liquid-source3d", "velocity-z", "Speed z (m/s)", "Source", "range:-100,100,0.1" },
	{ "liquid-source3d", "volume", "At the start (m\302\263)", "Source", "range:0,1000000000,0.1" },
	{ "liquid-source3d", "fill", "Filled up to (m)", "Source", "range:0,10000,0.1" },
	{ "liquid-source3d", "jet", "As a 3D jet", "Source", NULL },
	{ "liquid-source3d", "liquid", "Liquid (empty: the same)", "Brings", POURED },
	{ "liquid-source3d", "temperature", "Temperature of a jet (K, 0: its own)", "Brings", "range:0,3000,1" },
	{ "liquid-source3d", "matter", "Matter", "Brings", MATTERS },
	{ "liquid-source3d", "matter-rate", "Matter (kg/s)", "Brings", "range:0,1000,0.001" },
	{ "liquid-source3d", "heat", "Heat (W, below 0: cools)", "Brings", "range:-1000000,1000000,100" },
	{ "liquid-particles3d", "liquid", "Liquid", "Liquid", LIQUIDS },
	{ "liquid-particles3d", "fill", "Filled up to (m)", "Liquid", "range:0,1024,0.05" },
	{ "liquid-particles3d", "size-x", "Width x (m)", "Box", "range:0,1024,0.1" },
	{ "liquid-particles3d", "size-y", "Height y (m)", "Box", "range:0,1024,0.1" },
	{ "liquid-particles3d", "size-z", "Depth z (m)", "Box", "range:0,1024,0.1" },
	{ "liquid-particles3d", "cell", "Cell (m)", "Box", "range:0.001,1,0.005" },
	{ "liquid-particles3d", "max-particles", "Most particles", "Box", "range:1,4000000,1024" },
	{ "liquid-particles3d", "open", "Open at the sides", "Box", NULL },
	{ "liquid-particles3d", "min-fall", "Takes falls from (m)", "Liquid", "range:0,1000,0.1" },
	{ "liquid-particles3d", "bodies", "Carries and pushes bodies", "Liquid", NULL },
	{ "liquid-particles3d", "temperature", "Temperature (K, 0: its own)", "Heat", "range:0,3000,1" },
	{ "liquid-particles3d", "air-temperature", "Air (K)", "Heat", "range:0,3000,1" },
	{ "liquid-particles3d", "air-transfer", "Into the air (W/m\302\262K)", "Heat", "range:0,10000,1" },
	{ "liquid-particles3d", "wall-temperature", "Walls (K)", "Heat", "range:0,3000,1" },
	{ "liquid-particles3d", "wall-transfer", "Into walls (W/m\302\262K)", "Heat", "range:0,10000,10" },
	{ "liquid-particles3d", "smoothing", "Smooth over (cells)", "Look", "range:0,20,0.1" },
	{ "liquid-particles3d", "foam", "Foam", "Look", "range:0,1,0.05" },
	{ "liquid-particles3d", "advancing-angle", "Wets walls at (degrees, 0: does not cling)", "Wetting", "range:0,180,1" },
	{ "liquid-particles3d", "receding-angle", "Lets go at (degrees)", "Wetting", "range:0,180,1" },
	{ "coat-water3d", "material", "Material", "Coat", SUBSTANCES },
	{ "coat-water3d", "spots", "Spots", "Coat", "range:16,16384,16" },
	{ "coat-water3d", "body-mass", "Of the animal (kg)", "Coat", "range:0.001,1000,1" },
	{ "coat-water3d", "rain", "Rain (mm an hour)", "Comes and goes", "range:0,10000,1" },
	{ "surface-drops3d", "liquid", "Liquid", "Drops", LIQUIDS },
	{ "surface-drops3d", "advancing-angle", "Moves on at (degrees)", "Drops", "range:0,178,1" },
	{ "surface-drops3d", "receding-angle", "Lets go at (degrees)", "Drops", "range:0,178,1" },
	{ "surface-drops3d", "unevenness", "Unevenness", "Drops", "range:0,1,0.05" },
	{ "surface-drops3d", "patches", "Differs from patch to patch", "Drops", "range:0,1,0.05" },
	{ "surface-drops3d", "patch-size", "Patches (m)", "Drops", "range:0.001,10,0.005" },
	{ "surface-drops3d", "thickness", "Material (m thick)", "Drops", "range:0,1000,0.0005" },
	{ "surface-drops3d", "solids", "Leaves when dry (kg/m\302\263)", "Drops", "range:0,20000,10" },
	{ "surface-drops3d", "rain", "Rain (mm an hour)", "Comes and goes", "range:0,10000,1" },
	{ "surface-drops3d", "sweat", "Sweat (litres an hour, a person)", "Comes and goes", "range:0,100,0.1" },
	{ "surface-drops3d", "film", "Wet at first (mm)", "Comes and goes", "range:0,10,0.05" },
	{ "surface-drops3d", "uptake", "Drinks (kg/m\302\262 s\302\275)", "Comes and goes", "range:0,100,0.01" },
	{ "surface-drops3d", "capacity", "Holds (kg/m\302\262)", "Comes and goes", "range:0,10000,0.1" },
	{ "surface-drops3d", "surface-temperature", "Surface (K, 0: as the air)", "Air", "range:0,3000,1" },
	{ "surface-drops3d", "air-temperature", "Air (K)", "Air", "range:1,3000,1" },
	{ "surface-drops3d", "humidity", "Humidity", "Air", "range:0,1,0.01" },
	{ "surface-drops3d", "transfer", "Air carries steam (m/s, 0: none)", "Air", "range:0,10,0.001" },
	{ "surface-drops3d", "spacing", "Film points apart (m)", "Detail", "range:0,1000,0.001" },
	{ "surface-drops3d", "max-drops", "Most drops", "Detail", "range:1,65536,256" },
	{ "surface-drops3d", "submesh", "Part of the mesh (-1: all)", "Detail", "range:-1,1000,1" },
	{ "surface-drops3d", "smallest", "Smallest drop drawn (pixels)", "Detail", "range:0.1,1000,0.5" },
	{ "surface-drops3d", "sleeps", "Works less unseen", "Detail", NULL },
	{ "surface-drops3d", "shelter", "Roofs keep rain off", "Comes and goes", NULL },
	{ "surface-drops3d", "splashes", "Takes splashes of particles", "Comes and goes", NULL },
	{ "wound3d", "outfit-path", "Wears", "Body", NULL },
	{ "wound3d", "anatomy-path", "Anatomy", "Body", NULL },
	{ "wound3d", "body-mass", "Mass (kg)", "Body", "range:0,1000,1" },
	{ "wound3d", "flinch", "Gives way", "Body", "range:0,10,0.1" },
	{ "wound3d", "falls", "Sinks down", "Body", NULL },
	{ "wound3d", "level", "How much", "Seen", NULL },
	{ "wound3d", "color", "Colour", "Seen", NULL },
	{ "wound3d", "drops", "Drops, spatter", "Seen", NULL },
	{ "wound3d", "soaking", "Soaked clothes", "Seen", NULL },
	{ "wound3d", "pools", "Pools on floors", "Seen", NULL },
	{ "wound3d", "smears", "Prints, smears", "Seen", NULL },
	{ "wound3d", "most-people", "Fine pictures", "Limits (0: as usual)", "range:0,1000,1" },
	{ "wound3d", "most-pools", "Tiles that flow", "Limits (0: as usual)", "range:0,4096,8" },
	{ "wound3d", "most-stains", "Stains of drops", "Limits (0: as usual)", "range:0,65536,256" },
	{ "wound3d", "most-drops", "Drops in the air", "Limits (0: as usual)", "range:0,65536,64" },
	{ "living3d", "strength", "Strength (1: healthy)", "Body", "range:0,10,0.05" },
	{ "living3d", "female", "Man's (0) or woman's (1)", "Body", "range:0,1,0.1" },
	{ "living3d", "load", "On the back (kg)", "Load", "range:0,200,1" },
	{ "living3d", "load-back", "Behind the chest (m)", "Load", "range:-1,1,0.05" },
	{ "living3d", "drama", "Makes of a hit (-1: as the level says)", "Behaviour, no physics", "range:-1,3,0.1" },
	{ "living3d", "rises", "Gets up again", "Behaviour, no physics", NULL },
	{ "living3d", "always", "In physics all the time", "When", NULL },
	{ "flesh3d", "female", "Man's (0) or woman's (1) fat", "Build", "range:0,1,0.1" },
	{ "flesh3d", "build-mass", "Fat of somebody of (kg, 0: as heavy as they are)", "Build", "range:0,300,1" },
	{ "flesh3d", "swell", "Drawn as thick as that (0: the mesh is already)", "Build", "range:0,1,0.1" },
	{ "flesh3d", "tension", "Muscles tensed (-1: as they work)", "Muscles", "range:-1,1,0.05" },
	{ "headwear3d", "wears", "What (hat:cap, FILE#NAME, none; empty: as their file)", "On the head", NULL },
	{ "headwear3d", "fit", "Room on all sides", "On the head", "range:-0.02,0.1,0.001" },
	{ "headwear3d", "tilt", "Turned (degrees x y z)", "On the head", NULL },
	{ "headwear3d", "place", "Moved (m x y z)", "On the head", NULL },
	{ "headwear3d", "grip", "Held by its fit (N, -1: as made)", "Held", "range:-1,100,0.5" },
	{ "headwear3d", "strap", "Held by its strap (N, 0: open, -1: as made)", "Held", "range:-1,3000,10" },
	{ "headwear3d", "hat-hair", "Hair stays pressed (s)", "Hair", "range:0,600,5" },
	{ "wounds3d", "level", "How much", "Seen", NULL },
	{ "wounds3d", "color", "Colour", "Seen", NULL },
	{ "wounds3d", "drops", "Drops, spatter", "Seen", NULL },
	{ "wounds3d", "soaking", "Soaked clothes", "Seen", NULL },
	{ "wounds3d", "pools", "Pools on floors", "Seen", NULL },
	{ "wounds3d", "smears", "Prints, smears", "Seen", NULL },
	{ "wounds3d", "ground", "Else made of", "Floors", NULL },
	{ "wounds3d", "ground-height", "Ground at (m)", "Floors", "range:-1000,1000,0.1" },
	{ "wounds3d", "joint-x", "Joints, x (m)", "Floors", "range:0,100,0.01" },
	{ "wounds3d", "joint-z", "Joints, z (m)", "Floors", "range:0,100,0.01" },
	{ "wounds3d", "joint-width", "Joint wide (m)", "Floors", "range:0,0.1,0.001" },
	{ "wounds3d", "most-people", "Fine pictures", "Limits (0: as usual)", "range:0,1000,1" },
	{ "wounds3d", "most-pools", "Tiles that flow", "Limits (0: as usual)", "range:0,4096,8" },
	{ "wounds3d", "most-stains", "Stains of drops", "Limits (0: as usual)", "range:0,65536,256" },
	{ "wounds3d", "most-drops", "Drops in the air", "Limits (0: as usual)", "range:0,65536,64" },
	{ "bond3d", "push-bodies", "Presses on hatches, carries bells", "Bond", NULL },
	{ "bond3d", "sounds", "Bubbles and leaks are heard", "Bond", NULL },
	{ "vessel3d", "area", "Across (m\302\262)", "Vessel", "range:0.0001,1000000,0.01" },
	{ "vessel3d", "height", "Height inside (m)", "Vessel", "range:0.001,10000,0.05" },
	{ "vessel3d", "open-top", "No lid", "Vessel", NULL },
	{ "vessel3d", "open-bottom", "No bottom (a bell)", "Vessel", NULL },
	{ "vessel3d", "wall", "Through its wall (W/(m\302\262 K))", "Vessel", "range:0,100000,0.5" },
	{ "vessel3d", "carries", "Its body has weight and lift", "Vessel", NULL },
	{ "vessel3d", "liquid", "Liquid", "At the start", LIQUIDS },
	{ "vessel3d", "fill", "Filled up to (m)", "At the start", "range:0,10000,0.05" },
	{ "vessel3d", "temperature", "Of the liquid (K)", "At the start", "range:100,3000,1" },
	{ "vessel3d", "gas", "Gas over it", "At the start", GASES },
	{ "vessel3d", "pressure", "Pressure, absolute (Pa, -1: as around)", "At the start", "range:-1,1000000000,1000" },
	{ "vessel3d", "shows", "Entity that is the liquid", "Look", NULL },
	{ "vessel3d", "watts", "Burner (W)", "Heat", "range:-1000000000,1000000000,100" },
	{ "pipe3d", "from", "Begins in the vessel (name)", "Ends", NULL },
	{ "pipe3d", "to", "Ends in the vessel (name)", "Ends", NULL },
	{ "pipe3d", "to-x", "End x (m from here)", "Ends", "range:-100000,100000,0.1" },
	{ "pipe3d", "to-y", "End y (m from here)", "Ends", "range:-100000,100000,0.1" },
	{ "pipe3d", "to-z", "End z (m from here)", "Ends", "range:-100000,100000,0.1" },
	{ "pipe3d", "diameter", "Across (m)", "Pipe", "range:0.0001,100,0.005" },
	{ "pipe3d", "length", "Length (m, 0: straight)", "Pipe", "range:0,1000000,0.5" },
	{ "pipe3d", "crest", "Goes over (m above its higher end)", "Pipe", "range:0,10000,0.1" },
	{ "pipe3d", "tall", "Height of a hole in a wall (m)", "Pipe", "range:0,100,0.05" },
	{ "pipe3d", "roughness", "Roughness (m)", "Pipe", "range:0,0.1,0.00001" },
	{ "pipe3d", "loss", "Loss of bends (0: usual)", "Pipe", "range:0,1000000,0.5" },
	{ "pipe3d", "primed", "Full at the start", "Pipe", NULL },
	{ "pipe3d", "open", "Valve (0 to 1)", "Valve and pump", "range:0,1,0.05" },
	{ "pipe3d", "check", "One way only", "Valve and pump", NULL },
	{ "pipe3d", "pump-pressure", "Pump stalls at (Pa, 0: none)", "Valve and pump", "range:0,1000000000,1000" },
	{ "pipe3d", "pump-flow", "Pump moves (m\302\263/s)", "Valve and pump", "range:0,1000000,0.0001" },
	{ "hatch3d", "size-x", "Width (m)", "Hatch", "range:0.01,1000,0.05" },
	{ "hatch3d", "size-y", "Height (m)", "Hatch", "range:0.01,1000,0.05" },
	{ "hatch3d", "size-z", "Thickness (m)", "Hatch", "range:0,100,0.01" },
	{ "dew3d", "area", "Area (m\302\262)", "Pane", "range:0.0001,100000,0.1" },
	{ "dew3d", "conductance", "Through the pane (W/(m\302\262 K))", "Pane", "range:0,1000000,1" },
	{ "dew3d", "capacity", "Warms with (J/(m\302\262 K))", "Pane", "range:1,1000000000,100" },
	{ "dew3d", "depth", "Air on both sides at (m)", "Pane", "range:0.01,100,0.05" },
	{ "dew3d", "show", "Seen on the mesh", "Pane", NULL },
	{ "ageing3d", "material", "Made of", "Thing", STUFFS },
	{ "ageing3d", "thickness", "Thickness when new (m)", "Thing", "range:0.000001,100,0.001" },
	{ "ageing3d", "faces", "Sides that are attacked", "Thing", "range:1,2,1" },
	{ "ageing3d", "area", "Area (m\302\262, 0: its largest side)", "Thing", "range:0,1000000,0.1" },
	{ "ageing3d", "climate", "Where it stands", "Years", CLIMATES },
	{ "ageing3d", "years", "Years old at the start", "Years", "range:0,100000,1" },
	{ "ageing3d", "years-per-second", "Years in a second", "Years", "range:0,10000,0.01" },
	{ "ageing3d", "coat", "Coat", "Years", COATS },
	{ "ageing3d", "coat-thickness", "Coat (m)", "Years", "range:0,1,0.00001" },
	{ "ageing3d", "fall", "Melt runs off after (m, 0: stays)", "Heat", "range:0,1000,0.05" },
	{ "ageing3d", "tints", "Colours what is drawn", "Look", NULL },
	{ "fire3d", "lit", "Burns", "Fire", NULL },
	{ "fire3d", "temperature", "Temperature (K)", "Fire", "range:0,5000,10" },
	{ "fire3d", "radius", "Radius (m)", "Fire", "range:0,100,0.05" },
	{ "fire3d", "cell-size", "Cell (m; the first in a level counts)", "Fire", "range:0.05,10,0.05" },
	{ "fire3d", "air-power", "Into the air (0: none, 0.2 for wood)", "Fire", "range:0,100,0.05" },
	{ "fire3d", "draws", "Is drawn", "Look", NULL },
	{ "bond-source3d", "what", "Gas or liquid", "Leak", "enum-strings:air,propane,methane,oxygen,carbon-dioxide,helium,water,oil,petrol,ethanol,crude-oil" },
	{ "bond-source3d", "mass", "At the start (kg)", "Leak", "range:0,100000000,0.1" },
	{ "bond-source3d", "rate", "Goes on (g/s)", "Leak", "range:0,1000000000,0.1" },
	{ "bond-source3d", "temperature", "Temperature (K)", "Leak", "range:50,3000,1" },
	{ "bond-source3d", "bubble", "Bubbles across (m)", "Leak", "range:0.00001,1,0.001" },
	{ "bond-source3d", "lit", "A flame is held to it", "Leak", NULL },
	{ "bond-source3d", "shows", "Entity that is the slick", "Look", NULL },
	{ "bond-source3d", "flames", "Entity that is there while it burns", "Look", NULL },
	{ "ocean3d", "wind-speed", "Wind (m/s)", "Wind and waves", "range:0,80,0.5" },
	{ "ocean3d", "wind-heading", "Wind goes to (\302\260 from x to z)", "Wind and waves", "range:-360,360,5" },
	{ "ocean3d", "follow-wind", "Takes the wind of the air", "Wind and waves", NULL },
	{ "ocean3d", "fetch", "Open water upwind (m)", "Wind and waves", "range:1,100000000,1000" },
	{ "ocean3d", "hours", "Has blown for (h, below 0: for ever)", "Wind and waves", "range:-1,100000,1" },
	{ "ocean3d", "growth", "Grows faster than in nature (times)", "Wind and waves", "range:0,1000000,1" },
	{ "ocean3d", "spectrum", "Spectrum", "Wind and waves", NULL },
	{ "ocean3d", "peakedness", "Peak (gamma)", "Wind and waves", "range:1,10,0.1" },
	{ "ocean3d", "seed", "Seed", "Wind and waves", NULL },
	{ "ocean3d", "swell-height", "Height (m)", "Swell", "range:0,30,0.1" },
	{ "ocean3d", "swell-period", "Period (s)", "Swell", "range:1,60,0.5" },
	{ "ocean3d", "swell-direction", "Travels to (degrees)", "Swell", "range:-360,360,5" },
	{ "ocean3d", "depth", "Depth (m)", "Water", "range:0.1,20000,1" },
	{ "ocean3d", "ground", "The level is its ground", "Water", NULL },
	{ "ocean3d", "current-x", "Current x (m/s)", "Water", "range:-20,20,0.1" },
	{ "ocean3d", "current-z", "Current z (m/s)", "Water", "range:-20,20,0.1" },
	{ "ocean3d", "algae", "Algae (mg/m\302\263)", "Water", "range:0,500,0.1" },
	{ "ocean3d", "sediment", "Sand and mud (g/m\302\263)", "Water", "range:0,100000,0.5" },
	{ "ocean3d", "floating", "Bodies float", "Water", NULL },
	{ "ocean3d", "tide-range", "Low to high (m)", "Tide", "range:0,20,0.1" },
	{ "ocean3d", "tide-period", "Period (s)", "Tide", "range:1,10000000,60" },
	{ "ocean3d", "tide-phase", "Begins at (0 high, 0.5 low)", "Tide", "range:0,1,0.05" },
	{ "ocean3d", "tide-current-x", "Stream x (m/s)", "Tide", "range:-20,20,0.1" },
	{ "ocean3d", "tide-current-z", "Stream z (m/s)", "Tide", "range:-20,20,0.1" },
	{ "ocean3d", "quality", "Drawn", "Quality", "range:0,1,0.05" },
	{ "ocean3d", "near-cells", "Wakes: cells", "Quality", NULL },
	{ "ocean3d", "near-cell", "Wakes: cell (m)", "Quality", "range:0.02,32,0.05" },
	{ "ocean3d", "surf-cells", "Surf: cells", "Quality", NULL },
	{ "ocean3d", "surf-cell", "Surf: cell (m)", "Quality", "range:0.02,32,0.05" },
	{ "ocean3d", "lens-drops", "Drops on the lens", "Quality", NULL },
	{ "swimmer3d", "mass", "Weighs (kg)", "Body", "range:10,300,1" },
	{ "swimmer3d", "height", "Height (m)", "Body", "range:0.8,2.4,0.01" },
	{ "swimmer3d", "fat", "Fat (share)", "Body", "range:0.03,0.6,0.01" },
	{ "swimmer3d", "training", "Training (0 can swim, 1 free diver)", "Body", "range:0,1,0.05" },
	{ "swimmer3d", "walk-speed", "Runs (m/s)", "Body", "range:0,20,0.1" },
	{ "swimmer3d", "hold-breath", "Holds the breath", "Body", NULL },
	{ "swimmer3d", "clothes", "Clothes (kg)", "Worn and carried", "range:0,50,0.1" },
	{ "swimmer3d", "clothes-air", "Air in them (m\302\263)", "Worn and carried", "range:0,0.1,0.001" },
	{ "swimmer3d", "neoprene", "Diving suit (m thick)", "Worn and carried", "range:0,0.03,0.001" },
	{ "swimmer3d", "fins", "Fins", "Worn and carried", NULL },
	{ "swimmer3d", "load", "Load (kg)", "Worn and carried", "range:0,500,0.5" },
	{ "swimmer3d", "load-volume", "Its volume (m\302\263)", "Worn and carried", "range:0,0.5,0.001" },
	{ "swimmer3d", "bottle", "Bottle (m\302\263)", "Worn and carried", "range:0,1,0.001" },
	{ "swimmer3d", "bottle-pressure", "In it (Pa)", "Worn and carried", "range:0,100000000,100000" },
	{ "swimmer3d", "water-temperature", "Temperature (K)", "Water", "range:250,400,1" },
	{ "raft3d", "well-length", "Length x (m)", "Well", "range:0,100,0.1" },
	{ "raft3d", "well-width", "Width z (m)", "Well", "range:0,100,0.1" },
	{ "raft3d", "well-height", "Sides (m high)", "Well", "range:0,20,0.05" },
	{ "raft3d", "well-floor", "Floor at (m)", "Well", "range:-50,50,0.05" },
	{ "raft3d", "scuppers", "Holes (m\302\262)", "Well", "range:0,100,0.001" },
	{ "raft3d", "pump", "Pump (m\302\263/s)", "Well", "range:0,100,0.001" },
	{ "raft3d", "friction", "Friction", "Deck", "range:0,10,0.05" },
	{ "raft-part3d", "kind", "Kind", "Part", NULL },
	{ "raft-part3d", "size-x", "Size x (m)", "Part", "range:0.01,100,0.1" },
	{ "raft-part3d", "size-y", "Size y (m)", "Part", "range:0.01,100,0.05" },
	{ "raft-part3d", "size-z", "Size z (m)", "Part", "range:0.01,100,0.05" },
	{ "raft-part3d", "density", "Density (kg/m\302\263, 0: of its kind)", "Part", "range:0,25000,10" },
	{ "fastening3d", "law", "What holds", "Joint", JOINTS },
	{ "fastening3d", "file-path", "Its file (.fastening.yaml)", "Joint", NULL },
	{ "fastening3d", "near-material", "Its own entity is of (empty: by its weight)", "Materials", SUBSTANCES },
	{ "fastening3d", "far-material", "The other is of (empty: by its weight)", "Materials", SUBSTANCES },
	{ "fastening3d", "near-thickness", "Thickness under the heads (m)", "Materials", "range:0,100,0.001" },
	{ "fastening3d", "far-thickness", "Thickness it goes into (m)", "Materials", "range:0,100,0.001" },
	{ "fastening3d", "grain-near", "Its grain (\302\260 from the columns)", "Materials", "range:-360,360,5" },
	{ "fastening3d", "grain-far", "The other's grain (\302\260)", "Materials", "range:-360,360,5" },
	{ "fastening3d", "into-end", "Into the end of a board", "Materials", NULL },
	{ "fastening3d", "target-guid", "Held to (empty: the level)", "Joint", NULL },
	{ "fastening3d", "columns", "In a row", "Layout", "range:1,256,1" },
	{ "fastening3d", "rows", "Rows", "Layout", "range:1,256,1" },
	{ "fastening3d", "width", "Width (m)", "Layout", "range:0.0001,1000,0.01" },
	{ "fastening3d", "height", "Height (m)", "Layout", "range:0.0001,1000,0.01" },
	{ "fastening3d", "anchor-x", "Middle x (m)", "Layout", "range:-1000,1000,0.01" },
	{ "fastening3d", "anchor-y", "Middle y (m)", "Layout", "range:-1000,1000,0.01" },
	{ "fastening3d", "anchor-z", "Middle z (m)", "Layout", "range:-1000,1000,0.01" },
	{ "fastening3d", "axis-x", "Driven along x", "Layout", "range:-1,1,0.1" },
	{ "fastening3d", "axis-y", "Driven along y", "Layout", "range:-1,1,0.1" },
	{ "fastening3d", "axis-z", "Driven along z", "Layout", "range:-1,1,0.1" },
	{ "fastening3d", "diameter", "Diameter (m, 0: usual)", "Size", "range:0,1,0.0005" },
	{ "fastening3d", "length", "Length (m, 0: usual)", "Size", "range:0,10,0.005" },
	{ "fastening3d", "hole", "Hole (m, 0: it fits)", "Size", "range:0,1,0.0005" },
	{ "fastening3d", "edge-distance", "To the edge of the wood (m, 0: far)", "Size", "range:0,100,0.005" },
	{ "fastening3d", "end-distance", "To the end of the board (m, 0: far)", "Size", "range:0,100,0.005" },
	{ "fastening3d", "quality", "Workmanship (1: good)", "Life", "range:0,10,0.1" },
	{ "fastening3d", "time-scale", "Ages faster by", "Life", "range:0,1000000000,1" },
	{ "fastening3d", "sounds", "Creaks and cracks", "Life", NULL },
	{ "driven3d", "made-of", "Made of (empty: nail wire)", "Nail", SUBSTANCES },
	{ "driven3d", "diameter", "Diameter (m)", "Nail", "range:0.0001,1,0.0001" },
	{ "driven3d", "length", "Length (m)", "Nail", "range:0.001,10,0.005" },
	{ "driven3d", "head", "Head (m across; 0: none, -1: usual)", "Nail", "range:-1,1,0.001" },
	{ "driven3d", "point", "Point (m long; -1: usual)", "Nail", "range:-1,1,0.001" },
	{ "driven3d", "depth", "In already (m)", "Nail", "range:0,10,0.005" },
	{ "driven3d", "near-guid", "Goes into (empty: what is above it)", "Into", NULL },
	{ "driven3d", "near-material", "That is of (empty: by its weight)", "Into", SUBSTANCES },
	{ "driven3d", "near-thickness", "Thickness of it (m)", "Into", "range:0,100,0.001" },
	{ "driven3d", "target-guid", "And then into (empty: nothing)", "Into", NULL },
	{ "driven3d", "far-material", "That is of (empty: by its weight)", "Into", SUBSTANCES },
	{ "driven3d", "far-thickness", "Thickness of it (m)", "Into", "range:0,100,0.001" },
	{ "driven3d", "into-end", "Into the end of a board", "Into", NULL },
	{ "driven3d", "hole", "Drilled before (m across, 0: no)", "Into", "range:0,1,0.0005" },
	{ "driven3d", "edge-distance", "To the edge of the wood (m, 0: far)", "Into", "range:0,100,0.005" },
	{ "driven3d", "end-distance", "To the end of the board (m, 0: far)", "Into", "range:0,100,0.005" },
	{ "driven3d", "holds", "Holds the two when it is home", "Life", NULL },
	{ "driven3d", "sounds", "Is heard", "Life", NULL },
	{ "rod3d", "material", "Material (empty: by its entity)", "Rod", SUBSTANCES },
	{ "rod3d", "radius", "Radius (m)", "Rod", "range:0.000001,10,0.0005" },
	{ "rod3d", "end-radius", "Radius at its end (m, 0: the same)", "Rod", "range:0,10,0.0005" },
	{ "rod3d", "flat", "Width by thickness", "Rod", "range:1,1000,0.5" },
	{ "rod3d", "boxed", "Cut square", "Rod", NULL },
	{ "rod3d", "turn", "Turned about its line (degrees)", "Rod", "range:-180,180,5" },
	{ "rod3d", "bending-share", "Hard to bend by that of a solid one", "Rod", "range:0.0001,100,0.05" },
	{ "rod3d", "start", "Its start is", "Way", "enum-strings:clamped,pinned,free" },
	{ "rod3d", "end", "Its end is", "Way", "enum-strings:clamped,pinned,free" },
	{ "rod3d", "target-guid", "Its end is held by (empty: the level)", "Way", NULL },
	{ "rod3d", "from-x", "From x (m)", "Way", "range:-10000,10000,0.01" },
	{ "rod3d", "from-y", "From y (m)", "Way", "range:-10000,10000,0.01" },
	{ "rod3d", "from-z", "From z (m)", "Way", "range:-10000,10000,0.01" },
	{ "rod3d", "to-x", "To x (m)", "Way", "range:-10000,10000,0.01" },
	{ "rod3d", "to-y", "To y (m)", "Way", "range:-10000,10000,0.01" },
	{ "rod3d", "to-z", "To z (m)", "Way", "range:-10000,10000,0.01" },
	{ "rod3d", "strands", "How many", "Tuft", "range:1,4096,1" },
	{ "rod3d", "spread", "Their starts lie within (m)", "Tuft", "range:0,100,0.005" },
	{ "rod3d", "fan", "Fan out by", "Tuft", "range:-1,1000,0.1" },
	{ "rod3d", "curl", "Curls by (m)", "Tuft", "range:0,10,0.001" },
	{ "rod3d", "curl-turns", "Turns of a curl", "Tuft", "range:0,1000,0.5" },
	{ "rod3d", "segments", "Pieces it is cut into", "Motion", "range:1,512,1" },
	{ "rod3d", "collides", "Touches others", "Motion", NULL },
	{ "rod3d", "touches-itself", "Its strands touch each other", "Motion", NULL },
	{ "spring3d", "kind", "Kind", "Spring", "enum-strings:coil,leaf,torsion" },
	{ "spring3d", "material", "Material (empty: hard steel)", "Spring", SUBSTANCES },
	{ "spring3d", "wire", "Wire, or leaf, is thick (m)", "Spring", "range:0.00001,10,0.0005" },
	{ "spring3d", "width", "Coil, or leaf, is wide (m)", "Spring", "range:0.0001,100,0.005" },
	{ "spring3d", "turns", "Turns that work", "Spring", "range:0.5,10000,0.5" },
	{ "spring3d", "leaves", "Leaves", "Spring", "range:1,50,1" },
	{ "spring3d", "reach", "Length of a leaf (m)", "Spring", "range:0.001,100,0.05" },
	{ "spring3d", "length", "Length without load (m, 0: as it is)", "Spring", "range:0,100000,0.01" },
	{ "spring3d", "guided", "Runs on a rod", "Spring", NULL },
	{ "spring3d", "target-guid", "Goes to (empty: the level)", "Way", NULL },
	{ "spring3d", "from-x", "From x (m)", "Way", "range:-10000,10000,0.01" },
	{ "spring3d", "from-y", "From y (m)", "Way", "range:-10000,10000,0.01" },
	{ "spring3d", "from-z", "From z (m)", "Way", "range:-10000,10000,0.01" },
	{ "spring3d", "to-x", "To x (m)", "Way", "range:-10000,10000,0.01" },
	{ "spring3d", "to-y", "To y (m)", "Way", "range:-10000,10000,0.01" },
	{ "spring3d", "to-z", "To z (m)", "Way", "range:-10000,10000,0.01" },
	{ "softbody3d", "material", "Material (empty: by its entity)", "Body", SUBSTANCES },
	{ "softbody3d", "shape", "Shape", "Body", "enum-strings:box,ball,mesh" },
	{ "softbody3d", "size-x", "Size x (m)", "Body", "range:0.001,1000,0.05" },
	{ "softbody3d", "size-y", "Size y (m)", "Body", "range:0.001,1000,0.05" },
	{ "softbody3d", "size-z", "Size z (m)", "Body", "range:0.001,1000,0.05" },
	{ "softbody3d", "held", "Held at", "Body", "enum-strings:none,bottom,top,all" },
	{ "softbody3d", "skin", "Skin (m, 0: solid)", "Gas", "range:0,10,0.0005" },
	{ "softbody3d", "pressure", "Pressure in it (Pa)", "Gas", "range:0,1000000000,1000" },
	{ "softbody3d", "leak", "Loses (share in a second)", "Gas", "range:0,1000,0.01" },
	{ "softbody3d", "cell", "Edge of a cube (m, 0: by its size)", "Motion", "range:0,100,0.01" },
	{ "softbody3d", "touches-itself", "Its sides touch each other", "Motion", NULL },
	{ "softbody3d", "tears", "Breaks where something goes in", "Motion", NULL },
	{ "rope3d", "material", "Material (empty: by its entity)", "Rope", SUBSTANCES },
	{ "rope3d", "radius", "Radius (m)", "Rope", "range:0.0001,1,0.001" },
	{ "rope3d", "length", "Length (m, 0: a little slack)", "Rope", "range:0,10000,0.1" },
	{ "rope3d", "target-guid", "Its end is held by (empty: the level)", "Way", NULL },
	{ "rope3d", "from-x", "From x (m)", "Way", "range:-10000,10000,0.01" },
	{ "rope3d", "from-y", "From y (m)", "Way", "range:-10000,10000,0.01" },
	{ "rope3d", "from-z", "From z (m)", "Way", "range:-10000,10000,0.01" },
	{ "rope3d", "to-x", "To x (m)", "Way", "range:-10000,10000,0.01" },
	{ "rope3d", "to-y", "To y (m)", "Way", "range:-10000,10000,0.01" },
	{ "rope3d", "to-z", "To z (m)", "Way", "range:-10000,10000,0.01" },
	{ "rope3d", "segments", "Pieces it is cut into", "Motion", "range:2,256,1" },
	{ "rope3d", "damping", "Speed kept in a second", "Motion", "range:0,1,0.05" },
	{ "rope3d", "friction", "Sliding stopped in a step", "Motion", "range:0,1,0.05" },
	{ "rope3d", "collides", "Lies on bodies", "Motion", NULL },
	{ "cushion3d", "shape", "Shape", "Cushion", "enum-strings:pillow,box" },
	{ "cushion3d", "size-x", "Size x (m)", "Cushion", "range:0.01,100,0.05" },
	{ "cushion3d", "size-y", "Height (m)", "Cushion", "range:0.005,100,0.01" },
	{ "cushion3d", "size-z", "Size z (m)", "Cushion", "range:0.01,100,0.05" },
	{ "cushion3d", "held", "Held at", "Cushion", "enum-strings:none,bottom,top,all" },
	{ "cushion3d", "filling", "Filled with", "Filling", SUBSTANCES },
	{ "cushion3d", "mass", "Filling (kg, 0: by its size)", "Filling", "range:0,1000,0.05" },
	{ "cushion3d", "layers", "Layers from below: name height, ...", "Filling", NULL },
	{ "cushion3d", "spring-material", "Springs of", "Springs", SUBSTANCES },
	{ "cushion3d", "wire", "Wire (m)", "Springs", "range:0.0001,0.1,0.0001" },
	{ "cushion3d", "coil-width", "Width of a coil (m)", "Springs", "range:0.001,1,0.005" },
	{ "cushion3d", "turns", "Turns", "Springs", "range:0.5,100,0.5" },
	{ "cushion3d", "springs-by-area", "Springs on a square metre", "Springs", "range:0.1,10000,10" },
	{ "cushion3d", "cover", "Cover of", "Cover", SUBSTANCES },
	{ "cushion3d", "cover-thickness", "Thickness (m)", "Cover", "range:0.00001,0.05,0.0001" },
	{ "cushion3d", "seam", "Its seam bears (N/m, 0: a lockstitch)", "Cover", "range:0,1000000,500" },
	{ "cushion3d", "cell", "Edge of a cube (m, 0: by its size)", "Motion", "range:0,100,0.01" },
	{ "cushion3d", "sounds", "Is heard", "Motion", NULL },
	{ "inflatable3d", "shape", "Shape", "Body", "enum-strings:box,ball" },
	{ "inflatable3d", "material", "Skin of", "Body", SUBSTANCES },
	{ "inflatable3d", "size-x", "Size x (m)", "Body", "range:0.01,100,0.05" },
	{ "inflatable3d", "size-y", "Height (m)", "Body", "range:0.01,100,0.05" },
	{ "inflatable3d", "size-z", "Size z (m)", "Body", "range:0.01,100,0.05" },
	{ "inflatable3d", "held", "Held at", "Body", "enum-strings:none,bottom,top,all" },
	{ "inflatable3d", "skin", "Thickness of its skin (m)", "Skin", "range:0.000001,0.1,0.0001" },
	{ "inflatable3d", "gives", "Its gas stretches it by (share)", "Skin", "range:0,10,0.01" },
	{ "inflatable3d", "skin-keeps", "Its skin is worth (Pa)", "Skin", "range:0,10000000,500" },
	{ "inflatable3d", "skin-eats", "A bounce takes (Pa)", "Skin", "range:0,10000000,500" },
	{ "inflatable3d", "pressure", "Pressure at first (Pa)", "Gas", "range:0,10000000,500" },
	{ "inflatable3d", "hole-area", "Hole (m2)", "Gas", "range:0,1,0.00001" },
	{ "inflatable3d", "gas-density", "Density of its gas (kg/m3)", "Gas", "range:0,1000,0.01" },
	{ "inflatable3d", "drag", "Drag coefficient", "Motion", "range:0,10,0.05" },
	{ "inflatable3d", "cell", "Edge of a cube (m, 0: by its size)", "Motion", "range:0,100,0.01" },
	{ "inflatable3d", "sounds", "Is heard", "Motion", NULL },
	{ "strap3d", "material", "Material (empty: polyester)", "Strap", SUBSTANCES },
	{ "strap3d", "width", "Width (m)", "Strap", "range:0.000001,10,0.005" },
	{ "strap3d", "thickness", "Thickness (m; as wide: round)", "Strap", "range:0.000001,10,0.0005" },
	{ "strap3d", "turn", "Turned about its line (degrees)", "Strap", "range:-180,180,5" },
	{ "strap3d", "stiffness-share", "Stiffness by that of its threads", "Strap", "range:0.000001,10,0.05" },
	{ "strap3d", "strength-share", "Strength by that of its threads", "Strap", "range:0.000001,10,0.05" },
	{ "strap3d", "mass-share", "Mass by that of its threads", "Strap", "range:0.000001,10,0.05" },
	{ "strap3d", "target-guid", "Goes to (empty: the level)", "Way", NULL },
	{ "strap3d", "over-guid", "Goes over", "Way", NULL },
	{ "strap3d", "edge-radius", "Edges it goes over are round by (m)", "Way", "range:0.00001,100,0.001" },
	{ "strap3d", "from-x", "From x (m)", "Way", "range:-10000,10000,0.01" },
	{ "strap3d", "from-y", "From y (m)", "Way", "range:-10000,10000,0.01" },
	{ "strap3d", "from-z", "From z (m)", "Way", "range:-10000,10000,0.01" },
	{ "strap3d", "to-x", "To x (m)", "Way", "range:-10000,10000,0.01" },
	{ "strap3d", "to-y", "To y (m)", "Way", "range:-10000,10000,0.01" },
	{ "strap3d", "to-z", "To z (m)", "Way", "range:-10000,10000,0.01" },
	{ "strap3d", "length", "Length without load (m, 0: by the preload)", "Load", "range:0,100000,0.01" },
	{ "strap3d", "preload", "Drawn tight with (N)", "Load", "range:0,10000000,100" },
	{ "strap3d", "frayed", "Share that is frayed", "Load", "range:0,1,0.05" },
	{ "strap3d", "frayed-at", "Frayed at (0 to 1)", "Load", "range:0,1,0.05" },
	{ "strap3d", "segments", "Pieces it is cut into", "Motion", "range:4,128,1" },
	{ "strap3d", "lively", "Swings by itself", "Motion", NULL },
	{ "strap3d", "collides", "Slaps against boxes", "Motion", NULL },
	{ "strap3d", "shaking", "Shaken by (m/s\302\262)", "Motion", "range:0,100000,1" },
	{ "strap3d", "shaking-low", "Shaken from (Hz)", "Motion", "range:0.5,5000,1" },
	{ "strap3d", "shaking-high", "Shaken to (Hz)", "Motion", "range:0.5,5000,1" },
	{ "strap3d", "sounds", "Hums, creaks and snaps", "Sound", NULL },
	{ "strap3d", "panel-size", "Wall it pulls at (m, 0: by its box)", "Sound", "range:0,1000,0.1" },
	{ "strap3d", "panel-thickness", "That wall's thickness (m)", "Sound", "range:0.0001,10,0.001" },
	{ "strap3d", "panel-material", "That wall is of", "Sound", SUBSTANCES },
	{ "change3d", "rule-path", "Rule (.change.yaml)", "Change", NULL },
	{ "change3d", "shape", "Shape (0 plate, 1 layer, 2 bar, 3 ball)", "Shape", "range:0,3,1" },
	{ "change3d", "size", "Thickness (m)", "Shape", "range:0.000001,1000,0.005" },
	{ "change3d", "cells", "Cells through it", "Shape", "range:1,64,1" },
	{ "change3d", "dry-mass", "Mass without water (kg, 0: by its weight)", "Shape", "range:0,1000000000,0.1" },
	{ "change3d", "temperature", "Surroundings (K, 0: the air there)", "Surroundings", "range:0,100000,5" },
	{ "change3d", "film", "Heat from there (W/(m\302\262 K))", "Surroundings", "range:0,10000000,5" },
	{ "change3d", "emissivity", "Radiates (0 to 1)", "Surroundings", "range:0,1,0.05" },
	{ "change3d", "vapour", "Vapour there (Pa, below 0: wrapped up)", "Surroundings", NULL },
	{ "change3d", "below-temperature", "Below it (K, 0: nothing)", "Surroundings", "range:0,100000,5" },
	{ "change3d", "below-film", "Heat from below (W/(m\302\262 K))", "Surroundings", "range:0,10000000,5" },
	{ "change3d", "to-air", "Steam and gas go into the air", "Surroundings", NULL },
	{ "change3d", "mixing", "Kneaded with (W/kg)", "Change", NULL },
	{ "change3d", "press", "Pressed with (Pa)", "Change", NULL },
	{ "change3d", "time-scale", "Faster by", "Change", "range:0,1000000000,1" },
	{ "change3d", "colors", "Shows its colour and glow", "Look", NULL },
	{ "change3d", "grows", "Gets higher as it rises", "Look", NULL },
	{ "heap3d", "material", "Material", "Heap", SUBSTANCES },
	{ "heap3d", "size-x", "Room along x (m)", "Heap", "range:0.01,5000,0.5" },
	{ "heap3d", "size-z", "Room along z (m)", "Heap", "range:0.01,5000,0.5" },
	{ "heap3d", "cell", "Cell (m)", "Heap", "range:0.001,100,0.01" },
	{ "heap3d", "depth", "Depth at first (m)", "Heap", "range:0,1000,0.05" },
	{ "heap3d", "wetness", "Water (kg by kg)", "Heap", "range:0,100,0.01" },
	{ "heap3d", "walls", "Walls all round", "Heap", NULL }
};

gboolean
editor_air_is_type (const gchar *type)
{
	static const gchar *const others[] = { "audio-source", "bond3d", "vessel3d", "pipe3d", "hatch3d", "dew3d", "bond-source3d",
		                                      "sea-column3d", "ship3d", "ocean3d", "swimmer3d", "raft3d", "raft-part3d", "fastening3d", "driven3d", "strap3d", "rod3d", "spring3d", "softbody3d", "cushion3d", "inflatable3d", "rope3d", "change3d", "heap3d", "ageing3d", "fire3d", NULL };

	return type != NULL && (g_str_has_prefix (type, "air") || g_str_has_prefix (type, "liquid") || g_str_has_prefix (type, "hull") ||
	                        g_strv_contains (others, type));
}

const EditorAirField *
editor_air_field (const gchar *type,
                  const gchar *property)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		if (g_strcmp0 (fields[i].type, type) == 0 && g_strcmp0 (fields[i].property, property) == 0)
			return &fields[i];
	if (editor_ground_is_type (type))
		return editor_ground_field (type, property);
	if (editor_vehicle_is_type (type))
		return editor_vehicle_field (type, property);
	return editor_life_is_type (type) ? editor_life_field (type, property) : editor_power_field (type, property);
}

gchar *
editor_air_field_hint (const EditorAirField *field)
{
	const gchar *const *names = NULL;
	g_autofree gchar   *list = NULL;

	if (field->hint == NULL || *field->hint != '@')
		return g_strdup (field->hint);
	if (strcmp (field->hint, MATERIALS) == 0)
		names = lrg_air_material_list_presets ();
	else if (strcmp (field->hint, GUNS) == 0)
		names = lrg_shot_profile_list_presets ();
	else if (strcmp (field->hint, LIQUIDS) == 0)
		names = lrg_liquid_list_presets ();
	/* one entry more: none */
	else if (strcmp (field->hint, POURED) == 0 || strcmp (field->hint, MATTERS) == 0)
	{
		names = strcmp (field->hint, POURED) == 0 ? lrg_liquid_list_presets () : lrg_liquid_matter_list_presets ();
		list = g_strjoinv (",", (gchar **) names);
		return g_strconcat ("enum-strings:,", list, NULL);
	}
	else if (strcmp (field->hint, HULLS) == 0)
		names = lrg_hull_material_list_presets ();
	else if (strcmp (field->hint, JOINTS) == 0 || strcmp (field->hint, SUBSTANCES) == 0)
	{
		/* those of the game are among them; empty is a choice */
		g_auto(GStrv) known = strcmp (field->hint, JOINTS) == 0 ? lrg_fastening_list_laws () : lrg_substance_library_list (lrg_substance_library_get_default ());

		list = g_strjoinv (",", known);
		return g_strconcat ("enum-strings:", strcmp (field->hint, JOINTS) == 0 ? "" : ",", list, NULL);
	}
	else if (strcmp (field->hint, HEADS) == 0)
	{
		/* those that are installed; empty is a choice, and a path can be typed into the file */
		g_auto(GStrv) all = lrg_hrtf_list_names ();

		list = g_strjoinv (",", all);
		return g_strconcat ("enum-strings:,", list, NULL);
	}
	else if (strcmp (field->hint, STUFFS) == 0)
	{
		g_auto(GStrv) all = lrg_substance_library_list (lrg_substance_library_get_default ());

		list = g_strjoinv (",", all);
		return g_strconcat ("enum-strings:", list, NULL);
	}
	else if (strcmp (field->hint, COATS) == 0)
		/* those of the library that are put on others; any name can be typed into the file */
		return g_strdup ("enum-strings:,paint,zinc,grease,bitumen,wax,tin,nickel");
	else if (strcmp (field->hint, CLIMATES) == 0)
		names = lrg_climate_list_names ();
	else
		return g_strdup ("enum-strings:air,nitrogen,oxygen,carbon-dioxide,water-vapour,carbon-monoxide,methane,propane,hydrogen-sulphide,"
		                 "chlorine,helium,petrol-vapour,ethanol-vapour");
	list = g_strjoinv (",", (gchar **) names);
	return g_strconcat ("enum-strings:", list, NULL);
}

static const EditorAirPreset presets[] = {
	{ "air3d", "Quiet house", "quality=medium;wind-speed=2;temperature=283" },
	{ "air3d", "Breezy day", "quality=medium;wind-speed=6;temperature=288" },
	{ "air3d", "Storm", "quality=high;wind-speed=24;temperature=280;humidity=0.9" },
	{ "air3d", "Winter", "quality=medium;wind-speed=4;temperature=263;humidity=0.7" },
	{ "air3d", "Old computers", "quality=low;budget=2" },
	{ "air-gun3d", "Pistol 9 mm", "profile=pistol-9mm;spread=0.3" },
	{ "air-gun3d", "Revolver .357", "profile=revolver-357;spread=0.3" },
	{ "air-gun3d", "Rifle 5.56", "profile=rifle-556;spread=0.05" },
	{ "air-gun3d", "Shotgun 12", "profile=shotgun-12;spread=0" },
	{ "air-gun3d", "Suppressed pistol", "profile=pistol-9mm-suppressed;spread=0.3" },
	{ "air-charge3d", "Firecracker (1 g)", "mass=0.001;explosive=black-powder" },
	{ "air-charge3d", "Hand grenade (150 g)", "mass=0.15;explosive=comp-b;fuse=4" },
	{ "air-charge3d", "Door charge (500 g)", "mass=0.5;explosive=c4;on-ground=FALSE" },
	{ "air-charge3d", "Car bomb (200 kg)", "mass=200;explosive=anfo;walls=60" },
	{ "air-pane3d", "New window 4 mm", "thickness=0.004;strength=45" },
	{ "air-pane3d", "Old window 3 mm", "thickness=0.003;strength=20" },
	{ "air-pane3d", "Shop window 8 mm", "thickness=0.008;strength=45;shards=60" },
	{ "air-pane3d", "Toughened 6 mm", "thickness=0.006;strength=120;shards=120" },
	{ "air-smoke3d", "Cigarette", "soot=0.01;watts=5;radius=0.02" },
	{ "air-smoke3d", "Candle that went out", "soot=0.05;watts=20;radius=0.03" },
	{ "air-smoke3d", "Smoke grenade", "soot=2;watts=1000;radius=0.15;speed=2" },
	{ "air-smoke3d", "Burning armchair", "soot=2;watts=300000;radius=0.5" },
	{ "air-vent3d", "Table fan", "kind=fan;flow=0.5;radius=0.15" },
	{ "air-vent3d", "Ceiling fan", "kind=fan;flow=3;radius=0.6" },
	{ "air-vent3d", "Bathroom fan", "kind=exhaust;flow=0.03;pressure=30;radius=0.05" },
	{ "air-vent3d", "Kitchen hood", "kind=exhaust;flow=0.15;pressure=250;radius=0.08" },
	{ "air-vent3d", "Office supply", "kind=supply;flow=0.05;pressure=200;radius=0.1" },
	{ "air-vent3d", "Fan in a wall", "kind=through;flow=0.3;pressure=60;radius=0.15;depth=0.6" },
	{ "air-tank3d", "Diver's bottle", "gas=air;volume=0.012;pressure=2e7;hole=0.004" },
	{ "air-tank3d", "Oxygen 50 l", "gas=oxygen;volume=0.05;pressure=2e7;hole=0.004" },
	{ "air-tank3d", "Helium balloon gas", "gas=helium;volume=0.02;pressure=2e7;hole=0.004" },
	{ "air-tank3d", "Fire extinguisher (CO2 gas)", "gas=carbon-dioxide;volume=0.0067;pressure=5.7e6;hole=0.006" },
	{ "air-source3d", "Gas pipe that leaks", "species=methane;rate=1;watts=0" },
	{ "air-source3d", "Radiator 1 kW", "species=water-vapour;rate=0;watts=1000" },
	{ "air-source3d", "A person at rest", "species=carbon-dioxide;rate=0.01;watts=100" },
	{ "air-source3d", "Shower", "species=water-vapour;rate=1;watts=0;temperature=313" },
	{ "air-surface3d", "Concrete", "material=concrete" },
	{ "air-surface3d", "Plaster", "material=plaster" },
	{ "air-surface3d", "Wood", "material=wood" },
	{ "air-surface3d", "Carpet", "material=carpet" },
	{ "air-surface3d", "Curtain", "material=curtain;solid=TRUE" },
	{ "air-surface3d", "No wall for the air", "solid=FALSE" },
	{ "fastening3d", "Four nails 3.1 x 80", "law=nail;columns=2;rows=2;diameter=0.0031;length=0.08" },
	{ "fastening3d", "Two screws 5 x 80", "law=screw;columns=2;rows=1;diameter=0.005;length=0.08" },
	{ "fastening3d", "Bolt M12", "law=bolt;columns=1;rows=1;diameter=0.012" },
	{ "fastening3d", "Weld, 10 cm", "law=weld;columns=4;rows=1;width=0.1" },
	{ "fastening3d", "White glue, 10 x 10 cm", "law=glue;columns=4;rows=4;width=0.1;height=0.1" },
	{ "driven3d", "Common nail 3.1 x 80", "made-of=nail-wire;diameter=0.0031;length=0.08;head=-1;point=-1;depth=0.01" },
	{ "driven3d", "Large nail 5 x 150", "made-of=nail-wire;diameter=0.005;length=0.15;head=-1;point=-1;depth=0.015" },
	{ "driven3d", "Masonry nail 3.5 x 50", "made-of=hard-steel;diameter=0.0035;length=0.05;head=-1;point=-1;depth=0.005" },
	{ "driven3d", "Stake of oak 4 x 60 cm", "made-of=oak;diameter=0.04;length=0.6;head=0;point=0.08;depth=0.05;near-material=soil;near-thickness=2" },
	{ "fastening3d", "Frozen to it", "law=ice;columns=4;rows=4" },
	{ "rod3d", "Steel wire 4 mm", "material=mild-steel;radius=0.002;segments=16" },
	{ "rod3d", "Slat of oak 5 x 50 mm", "material=oak;radius=0.0025;flat=10;boxed=TRUE;end=pinned" },
	{ "rod3d", "Fishing rod", "material=glass-fibre;radius=0.006;end-radius=0.0008;segments=24" },
	{ "rod3d", "Tuft of hair", "material=hair;radius=0.00004;strands=60;spread=0.03;segments=12;curl=0.003" },
	{ "spring3d", "Mattress spring", "kind=coil;wire=0.002;width=0.06;turns=5" },
	{ "spring3d", "Wheel spring of a car", "kind=coil;wire=0.012;width=0.11;turns=6;length=0.35;guided=TRUE" },
	{ "spring3d", "Leaf spring of a cart", "kind=leaf;wire=0.007;width=0.06;leaves=5;reach=0.6" },
	{ "softbody3d", "Cushion", "material=soft-foam;shape=box;size-x=0.45;size-y=0.12;size-z=0.45" },
	{ "softbody3d", "Rubber ball", "material=soft-rubber;shape=ball;size-x=0.07" },
	{ "softbody3d", "Beach ball", "material=pvc;shape=ball;size-x=0.4;skin=0.0003;pressure=2000" },
	{ "rope3d", "Hemp rope 16 mm", "material=hemp-rope;radius=0.008;segments=24" },
	{ "rope3d", "Washing line 4 mm", "material=nylon;radius=0.002;segments=32" },
	{ "cushion3d", "Pillow of down", "shape=pillow;filling=down;mass=0.55;size-x=0.62;size-y=0.17;size-z=0.46" },
	{ "cushion3d", "Pillow of feathers, cheap", "shape=pillow;filling=feathers;mass=0.9;size-x=0.75;size-y=0.16;size-z=0.5" },
	{ "cushion3d", "Pillow of polyester", "shape=pillow;filling=polyester-filling;mass=0.6;size-x=0.62;size-y=0.18;size-z=0.46" },
	{ "cushion3d", "Seat cushion of foam", "shape=box;layers=seat-foam;size-x=0.5;size-y=0.1;size-z=0.5" },
	{ "cushion3d", "Seat of a sofa, springs", "shape=box;layers=springs 0.12, seat-foam 0.06, polyester-filling;size-x=0.6;size-y=0.2;size-z=0.6;held=bottom" },
	{ "cushion3d", "Mattress of springs, 90 x 200 cm", "shape=box;layers=springs 0.15, seat-foam 0.04, wool-filling;size-x=0.9;size-y=0.2;size-z=2" },
	{ "cushion3d", "Mattress of foam, 90 x 200 cm", "shape=box;layers=seat-foam 0.14, memory-foam;size-x=0.9;size-y=0.2;size-z=2" },
	{ "inflatable3d", "Basketball", "shape=ball;material=ball-rubber;size-x=0.235;cell=0.03;skin=0.0031;pressure=55000;gives=0;skin-keeps=5516;skin-eats=32200" },
	{ "inflatable3d", "Air bed", "shape=box;size-x=0.8;size-y=0.2;size-z=1.9;pressure=3000" },
	{ "inflatable3d", "Balloon of helium", "shape=ball;material=soft-rubber;size-x=0.28;skin=0.000015;pressure=2500;gives=0.1;gas-density=0.166;drag=0.47" },
	{ "strap3d", "Cargo strap 50 mm, 5 t", "width=0.05;thickness=0.0025;stiffness-share=0.4;strength-share=0.4;mass-share=0.7;preload=2500" },
	{ "strap3d", "Cargo strap 25 mm, half torn", "width=0.025;thickness=0.002;frayed=0.5;preload=1000" },
	{ "strap3d", "Steel cable 10 mm", "material=high-tensile-steel;width=0.01;thickness=0.01;stiffness-share=0.35;strength-share=1.5;mass-share=0.6;preload=1000" },
	{ "strap3d", "Hemp rope 20 mm", "material=hemp-rope;width=0.02;thickness=0.02;stiffness-share=1;strength-share=1;mass-share=1" },
	{ "change3d", "Roll in the oven", "shape=3;size=0.06;cells=16;temperature=493;film=20;time-scale=60" },
	{ "change3d", "Loaf on a stone", "shape=1;size=0.06;cells=40;temperature=493;film=20;below-temperature=493;time-scale=60;grows=TRUE" },
	{ "change3d", "Blade in the fire", "shape=0;size=0.005;cells=6;temperature=1150;film=60" },
	{ "change3d", "Blade in water", "shape=0;size=0.005;cells=6;temperature=293;film=6000" },
	{ "heap3d", "Sandpit", "material=sand;depth=0.4;walls=TRUE;cell=0.05" },
	{ "heap3d", "New snow, 30 cm", "material=fresh-snow;depth=0.3;size-x=10;size-z=10;cell=0.05" },
	{ "heap3d", "Damp earth", "material=soil;wetness=0.15;depth=0.3" },
	{ "ageing3d", "Rusty plate, 4 mm", "material=mild-steel;thickness=0.004;climate=sea;years=20;tints=TRUE" },
	{ "ageing3d", "Painted railing", "material=mild-steel;thickness=0.003;climate=town;years=15;coat=paint;tints=TRUE" },
	{ "ageing3d", "Copper roof", "material=copper;thickness=0.0007;faces=1;climate=town;years=40;tints=TRUE" },
	{ "ageing3d", "Oak board in the rain", "material=oak;thickness=0.04;climate=country;years=25;tints=TRUE" },
	{ "fire3d", "Brazier", "temperature=1150;radius=0.3" },
	{ "fire3d", "Burning oil", "temperature=1350;radius=0.6" },
	{ "fire3d", "Hearth that warms its room", "temperature=1100;radius=0.3;air-power=0.05" },
	{ "hull3d", "Diving boat, 10 mm steel", "material=mild-steel;thickness=0.01;spacing=0.5;rib-height=0.08;rib-thickness=0.01" },
	{ "hull3d", "Attack boat, 30 mm HY-80", "material=hy-80;thickness=0.03;spacing=0.6;rib-height=0.2;rib-thickness=0.025" },
	{ "hull3d", "Deep sea, 76 mm titanium", "material=titanium;thickness=0.076;spacing=0" },
	{ "hull-room3d", "Cabin", "kind=cabin;port=0;water=0" },
	{ "hull-room3d", "Ballast tank", "kind=tank;port=0.02;vent=0.002;water=1" },
	{ "hull-room3d", "Trim tank with a pump", "kind=tank;port=0;vent=0;valve=0;pump-rate=0.004;water=0.5" },
	{ "hull-room3d", "Bottle, 300 l at 200 bar", "kind=bottle;volume=0.3;pressure=2e7" },
	{ "hull-part3d", "Bulkhead", "shape=plate;thickness=0.02;clamped=TRUE;holds=0" },
	{ "hull-part3d", "Hatch for 15 bar", "shape=disc;thickness=0.03;clamped=FALSE;holds=1500000" },
	{ "hull-part3d", "Acrylic window 60 mm", "shape=disc;material=acrylic;thickness=0.06;clamped=FALSE;holds=0" },
	{ "liquid3d", "Puddles in a house", "liquid=water;size-x=12;size-y=4;size-z=12;cell=0.125" },
	{ "liquid3d", "Flood outdoors", "liquid=water;size-x=64;size-y=8;size-z=64;cell=0.5" },
	{ "liquid3d", "Oil", "liquid=oil;cell=0.125" },
	{ "liquid3d", "Lava", "liquid=lava;cell=0.25;floating=TRUE" },
	{ "liquid3d", "Lava that sets", "liquid=lava;cell=0.25;temperature=1450;air-transfer=30;wall-transfer=20;wall-temperature=400" },
	{ "liquid-source3d", "Tap (0.2 l/s)", "rate=0.0002;radius=0.01" },
	{ "liquid-source3d", "Garden hose (0.5 l/s)", "rate=0.0005;radius=0.01;velocity-x=4;jet=TRUE" },
	{ "liquid-source3d", "Burst main (50 l/s)", "rate=0.05;radius=0.2;velocity-y=3" },
	{ "liquid-source3d", "Drain (1 l/s)", "rate=-0.001;radius=0.1" },
	{ "liquid-source3d", "Jug of oil", "rate=0.0001;radius=0.01;velocity-y=-0.4;jet=TRUE;liquid=oil" },
	{ "liquid-source3d", "Spoon of honey", "rate=0.00001;radius=0.005;velocity-y=-0.06;jet=TRUE;liquid=honey" },
	{ "liquid-source3d", "Mud that is stirred up (0.1 kg/s)", "rate=0;radius=0.3;matter=mud;matter-rate=0.1" },
	{ "liquid-source3d", "Heating coil 2 kW", "rate=0;radius=0.1;heat=2000" },
	{ "liquid-particles3d", "Aquarium", "liquid=water;size-x=1;size-y=0.6;size-z=0.5;fill=0.5;cell=0.02;max-particles=300000" },
	{ "liquid-particles3d", "Jar of honey", "liquid=honey;size-x=0.12;size-y=0.12;size-z=0.12;fill=0.06;cell=0.004" },
	{ "liquid-particles3d", "Lava that sets", "liquid=lava;size-x=4;size-y=2;size-z=4;cell=0.05;air-transfer=30;wall-transfer=300;temperature=1450" },
	{ "vessel3d", "Kettle on a stove", "area=0.025;height=0.18;fill=0.08;watts=2000;open-top=TRUE" },
	{ "vessel3d", "Oil drum, full", "area=0.26;height=0.85;fill=0.8;liquid=petrol" },
	{ "vessel3d", "Pressure tank (water, 4 bar)", "area=0.2;height=1.2;fill=0.8;pressure=400000" },
	{ "vessel3d", "Diving bell", "area=2;height=2.2;open-bottom=TRUE" },
	{ "vessel3d", "Glass upside down", "area=0.003;height=0.12;open-bottom=TRUE" },
	{ "vessel3d", "Pan of hot oil", "area=0.05;height=0.08;fill=0.02;liquid=oil;temperature=450;watts=2000;open-top=TRUE" },
	{ "pipe3d", "Garden hose", "diameter=0.0127;roughness=0.0000015" },
	{ "pipe3d", "Siphon", "diameter=0.02;crest=0.5;primed=TRUE" },
	{ "pipe3d", "Bilge pump", "diameter=0.025;check=TRUE;pump-pressure=40000;pump-flow=0.001" },
	{ "pipe3d", "Fire main, iron", "diameter=0.1;roughness=0.00026" },
	{ "dew3d", "Single glass", "conductance=250;capacity=7500" },
	{ "dew3d", "Double glazing", "conductance=3;capacity=7500" },
	{ "dew3d", "Mirror on a wall", "conductance=2;capacity=10000" },
	{ "bond-source3d", "Gas pipe under water", "what=methane;rate=10;bubble=0.01" },
	{ "bond-source3d", "Diver who breathes out", "what=air;rate=0.5;bubble=0.02" },
	{ "bond-source3d", "Burning petrol (5 l)", "what=petrol;mass=3.7;lit=TRUE" },
	{ "ocean3d", "Calm lagoon", "wind-speed=2;swell-height=0;depth=5;algae=0.05" },
	{ "ocean3d", "Breeze", "wind-speed=7;swell-height=0.5;depth=50" },
	{ "ocean3d", "Bay, 10 km wide", "wind-speed=10;fetch=10000;swell-height=0;depth=15;algae=2;sediment=1" },
	{ "ocean3d", "Gale", "wind-speed=20;swell-height=3;swell-period=12;depth=200" },
	{ "raft-part3d", "Barrel, 200 l", "kind=barrel;size-x=0.9;size-y=0.58;size-z=0.58" },
	{ "raft-part3d", "Log, 4 m", "kind=log;size-x=4;size-y=0.35;size-z=0.35" },
	{ "raft-part3d", "Planks, 1 m2", "kind=plank;size-x=1;size-y=0.05;size-z=1" },
	{ "swimmer3d", "Life vest", "load=1;load-volume=0.016" },
	{ "swimmer3d", "Diver", "neoprene=0.005;fins=TRUE;bottle=0.012;load=22;load-volume=0.014" }
};

const EditorAirPreset *
editor_air_presets (const gchar *type,
                    guint       *out_n)
{
	const EditorAirPreset *first = NULL;
	guint                  i;

	*out_n = 0;
	for (i = 0; i < G_N_ELEMENTS (presets); i++)
		if (g_strcmp0 (presets[i].type, type) == 0)
		{
			if (first == NULL)
				first = &presets[i];
			(*out_n)++;
		}
	if (first == NULL && editor_ground_is_type (type))
		return editor_ground_presets (type, out_n);
	if (first == NULL && editor_vehicle_is_type (type))
		return editor_vehicle_presets (type, out_n);
	return first != NULL ? first : editor_life_is_type (type) ? editor_life_presets (type, out_n) : editor_power_presets (type, out_n);
}

typedef struct
{
	LrgEditor *editor;
	LrgNode   *node;
	guint      component;
	gboolean   any;
} Applying;

static void
into_node (const gchar  *key,
           const GValue *value,
           gpointer      data)
{
	Applying *to = data;

	to->any = lrg_editor_set_component_value (to->editor, to->node, to->component, key, value, FALSE) || to->any;
}

gboolean
editor_air_apply_preset (LrgEditor             *editor,
                         LrgNode               *node,
                         guint                  component,
                         const EditorAirPreset *preset)
{
	GPtrArray        *components = lrg_node_get_components (node);
	Applying          to = { editor, node, component, FALSE };
	g_autofree gchar *label = g_strdup_printf ("Preset \"%s\"", preset->name);

	if (component >= components->len
	    || g_strcmp0 (lrg_component_desc_get_type_name (g_ptr_array_index (components, component)), preset->type) != 0)
		return FALSE;
	lrg_editor_begin_group (editor, label);
	each_value (preset->type, preset->values, into_node, &to);
	lrg_editor_end_group (editor);
	return to.any;
}

gdouble
editor_air_number (LrgComponentDesc *desc,
                   const gchar      *property)
{
	const GValue  *stored = lrg_component_desc_get_value (desc, property);
	GParamSpec    *spec = spec_of (lrg_component_desc_get_type_name (desc), property);
	g_auto(GValue) number = G_VALUE_INIT;

	g_value_init (&number, G_TYPE_DOUBLE);
	if (stored != NULL && G_VALUE_HOLDS_STRING (stored))
		return g_value_get_string (stored) != NULL ? g_ascii_strtod (g_value_get_string (stored), NULL) : 0.0;
	if (stored != NULL && g_value_transform (stored, &number))
		return g_value_get_double (&number);
	if (spec != NULL)
	{
		g_auto(GValue) own = G_VALUE_INIT;

		g_value_init (&own, G_PARAM_SPEC_VALUE_TYPE (spec));
		g_param_value_set_default (spec, &own);
		if (g_value_transform (&own, &number))
			return g_value_get_double (&number);
	}
	return 0.0;
}

const gchar *
editor_air_word (LrgComponentDesc *desc,
                 const gchar      *property,
                 const gchar      *otherwise)
{
	const GValue *stored = lrg_component_desc_get_value (desc, property);

	if (stored == NULL)
		return otherwise;
	if (G_VALUE_HOLDS_STRING (stored) && g_value_get_string (stored) != NULL)
		return g_value_get_string (stored);
	if (G_VALUE_HOLDS_ENUM (stored))
	{
		g_autoptr(GEnumClass) klass = g_type_class_ref (G_VALUE_TYPE (stored));
		const GEnumValue     *v = g_enum_get_value (klass, g_value_get_enum (stored));

		return v != NULL ? v->value_nick : otherwise;
	}
	return otherwise;
}

/* ==========================================================================
 * Looking at a level
 * ========================================================================== */

static gboolean
drop_scripts (LrgNode  *node,
              gpointer  user_data)
{
	while (lrg_node_get_scripts (node)->len > 0)
		lrg_node_remove_script_at (node, 0);
	return TRUE;
}

LrgLevel *
editor_air_copy_level (LrgEditor    *editor,
                       const gchar  *project_dir,
                       gchar       **out_dir,
                       GError      **error)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = NULL;
	g_autofree gchar             *data = lrg_editor_serialize (editor);

	if (type_of ("air3d") == G_TYPE_INVALID && !lrg_engine_startup (lrg_engine_get_default (), error))
		return NULL;
	/* as when it is played: beside the level, then in the project it is in */
	if (lrg_editor_get_path (editor) != NULL)
		*out_dir = g_path_get_dirname (lrg_editor_get_path (editor));
	else if (project_dir != NULL)
		*out_dir = g_strdup (project_dir);
	else
		*out_dir = g_get_current_dir ();
	lrg_level_serializer_set_project_root (serializer, project_dir);
	level = lrg_level_serializer_load_from_data (serializer, data, -1, error);
	if (level == NULL)
		return NULL;
	if (lrg_level_get_root (level) != NULL)
		lrg_node_foreach (lrg_level_get_root (level), drop_scripts, NULL);
	/* the level's mixer would replace the one in use */
	lrg_level_set_audio_mixer (level, NULL);
	/* nothing of the air is in the sky, which takes a tenth of a second to light a
	 * level and seconds to paint */
	lrg_level_set_environment (level, NULL);
	return g_steal_pointer (&level);
}

/* What the look of something says when its names do not. */
static const gchar *
guess_by_look (LrgNode *node)
{
	LrgNodeVisual *visual = lrg_node_get_visual (node);
	LrgMaterial3D *material = visual != NULL ? lrg_node_visual_get_material (visual) : NULL;
	gfloat         c[4] = { 1.0f, 1.0f, 1.0f, 1.0f };

	if (material == NULL)
		return NULL;
	lrg_material3d_get_color (material, &c[0], &c[1], &c[2], &c[3]);
	return c[3] < 0.7f ? "glass" : NULL;
}

static gint
surface_index (LrgNode *node)
{
	GPtrArray *components = lrg_node_get_components (node);
	guint      i;

	for (i = 0; i < components->len; i++)
		if (g_strcmp0 (lrg_component_desc_get_type_name (g_ptr_array_index (components, i)), "air-surface3d") == 0)
			return (gint) i;
	return -1;
}

gboolean
editor_air_set_material (LrgEditor   *editor,
                         LrgNode     *node,
                         const gchar *material)
{
	const gint     index = surface_index (node);
	g_auto(GValue) value = G_VALUE_INIT;

	if (index < 0)
	{
		g_autoptr(LrgComponentDesc) desc = lrg_component_desc_new ("air-surface3d");

		lrg_component_desc_set_string (desc, "material", material);
		lrg_editor_add_component (editor, node, desc);
		return TRUE;
	}
	g_value_init (&value, G_TYPE_STRING);
	g_value_set_string (&value, material);
	return lrg_editor_set_component_value (editor, node, (guint) index, "material", &value, FALSE);
}

gboolean
editor_air_breathe (LrgEditor    *editor,
                    LrgAirReport *report,
                    const gchar  *quality,
                    gboolean      changed,
                    guint        *out_named,
                    guint        *out_plain)
{
	LrgLevel *level = lrg_editor_get_level (editor);
	LrgNode  *root = level != NULL ? lrg_level_get_root (level) : NULL;
	LrgNode  *air = root != NULL ? find_air (root) : NULL;
	gboolean  any = FALSE;
	gfloat    min[3];
	gfloat    max[3];
	guint     i;

	*out_named = *out_plain = 0;
	if (root == NULL)
		return FALSE;
	lrg_editor_begin_group (editor, "Make the Level Breathe");
	for (i = 0; i < lrg_air_report_get_n_guesses (report); i++)
	{
		const LrgAirGuess *guess = lrg_air_report_get_guess (report, i);
		LrgNode           *node = guess->guid != NULL ? lrg_editor_find_node (editor, guess->guid) : NULL;
		const gchar       *material = guess->material;

		if (guess->kind == LRG_AIR_GUESS_SAID || node == NULL)
			continue;
		if (changed)
		{
			const gint index = surface_index (node);

			if (index >= 0 && *editor_air_word (g_ptr_array_index (lrg_node_get_components (node), index), "material", "") != '\0')
				continue;
		}
		if (guess->kind == LRG_AIR_GUESS_NOTHING)
		{
			material = guess_by_look (node);
			if (material == NULL)
			{
				/* it stays without a word, so that everybody sees that nobody knows */
				(*out_plain)++;
				continue;
			}
		}
		any = editor_air_set_material (editor, node, material) || any;
		(*out_named)++;
	}
	if (air == NULL)
	{
		g_autoptr(LrgNode) node = NULL;

		if (!lrg_air_report_get_box (report, min, max))
			measure_level (editor, min, max);
		node = make_air (min, max, quality);
		lrg_editor_insert_node (editor, node, NULL, 0);
		any = TRUE;
	}
	else
	{
		/* one that is off is what was meant to be switched on */
		GPtrArray *components = lrg_node_get_components (air);

		for (i = 0; i < components->len; i++)
		{
			g_auto(GValue)  value = G_VALUE_INIT;
			GParamSpec     *spec = spec_of ("air3d", "quality");

			if (g_strcmp0 (lrg_component_desc_get_type_name (g_ptr_array_index (components, i)), "air3d") != 0
			    || strcmp (editor_air_word (g_ptr_array_index (components, i), "quality", "off"), "off") != 0 || spec == NULL)
				continue;
			g_value_init (&value, G_PARAM_SPEC_VALUE_TYPE (spec));
			if (lrg_property_value_from_string (&value, quality))
				any = lrg_editor_set_component_value (editor, air, i, "quality", &value, FALSE) || any;
			break;
		}
	}
	lrg_editor_end_group (editor);
	return any;
}

/* ==========================================================================
 * In the viewport
 * ========================================================================== */

typedef struct
{
	gfloat at[3];
	gfloat right[3];
	gfloat up[3];
	gfloat ahead[3];
	gfloat m[16];
} Place;

static void
place_of (LrgNode *node,
          Place   *p)
{
	guint k;
	guint i;

	lrg_editor_node_get_world_matrix (node, p->m);
	memcpy (p->at, p->m + 12, sizeof p->at);
	for (i = 0; i < 3; i++)
	{
		gfloat *out = i == 0 ? p->right : i == 1 ? p->up : p->ahead;
		gfloat  length = 0.0f;

		for (k = 0; k < 3; k++)
			length += p->m[4u * i + k] * p->m[4u * i + k];
		length = sqrtf (MAX (length, 1e-12f)) * (i == 2 ? -1.0f : 1.0f);
		for (k = 0; k < 3; k++)
			out[k] = p->m[4u * i + k] / length;
	}
}

static GrlVector3
vec (const gfloat *p)
{
	GrlVector3 v;

	v.x = p[0];
	v.y = p[1];
	v.z = p[2];
	return v;
}

static void
along (const gfloat *from,
       const gfloat *way,
       gfloat        length,
       gfloat       *out)
{
	guint k;

	for (k = 0; k < 3; k++)
		out[k] = from[k] + way[k] * length;
}

static GrlColor
tint (guint8   r,
      guint8   g,
      guint8   b,
      gboolean selected)
{
	GrlColor c;

	c.r = r;
	c.g = g;
	c.b = b;
	c.a = selected ? 255 : 120;
	return c;
}

static void
arrow (LrgDebugDraw   *draw,
       const gfloat   *from,
       const gfloat   *way,
       gfloat          length,
       const GrlColor *color)
{
	gfloat     to[3];
	GrlVector3 a = vec (from);
	GrlVector3 b;

	along (from, way, length, to);
	b = vec (to);
	lrg_debug_draw_arrow (draw, &a, &b, CLAMP (0.2f * length, 0.03f, 0.5f), color, 0.0f);
}

static void
ring (LrgDebugDraw   *draw,
      const gfloat   *at,
      const gfloat   *normal,
      gfloat          radius,
      const GrlColor *color)
{
	GrlVector3 c = vec (at);
	GrlVector3 n = vec (normal);

	lrg_debug_draw_circle (draw, &c, &n, radius, color, 0.0f);
}

static void G_GNUC_PRINTF (4, 5)
label (LrgDebugDraw   *draw,
       const gfloat   *at,
       const GrlColor *color,
       const gchar    *format,
       ...)
{
	g_autofree gchar *text = NULL;
	va_list           args;
	GrlVector3        p = vec (at);

	va_start (args, format);
	text = g_strdup_vprintf (format, args);
	va_end (args);
	p.y += 0.15f;
	lrg_debug_draw_text (draw, &p, text, color, 0.0f);
}

/* The box of a part, in the level: that of air stands on its entity, others have it in
 * their middle. */
static gboolean
box_of (LrgComponentDesc *desc,
        const gfloat     *at,
        gfloat           *min,
        gfloat           *max)
{
	const gchar *type = lrg_component_desc_get_type_name (desc);
	gfloat       size[3];
	guint        k;

	if (g_strcmp0 (type, "air3d") != 0 && g_strcmp0 (type, "air-flow3d") != 0 && g_strcmp0 (type, "air-sound3d") != 0
	    && g_strcmp0 (type, "liquid3d") != 0 && g_strcmp0 (type, "liquid-particles3d") != 0)
		return FALSE;
	size[0] = (gfloat) editor_air_number (desc, "size-x");
	size[1] = (gfloat) editor_air_number (desc, "size-y");
	size[2] = (gfloat) editor_air_number (desc, "size-z");
	for (k = 0; k < 3; k++)
	{
		min[k] = at[k] - 0.5f * size[k];
		if (k == 1 && (strcmp (type, "air3d") == 0 || strcmp (type, "air-flow3d") == 0))
			min[k] = at[k];
		max[k] = min[k] + size[k];
	}
	return size[0] > 0.0f && size[1] > 0.0f && size[2] > 0.0f;
}

gboolean
editor_air_is_part (LrgNode *node)
{
	GPtrArray *components = lrg_node_get_components (node);
	guint      i;

	for (i = 0; i < components->len; i++)
	{
		const gchar *type = lrg_component_desc_get_type_name (g_ptr_array_index (components, i));

		if (editor_air_is_type (type) && strcmp (type, "air-surface3d") != 0 && strcmp (type, "audio-source") != 0)
			return TRUE;
	}
	return FALSE;
}

static void
draw_part (LrgComponentDesc *desc,
           const Place      *p,
           LrgDebugDraw     *draw,
           gboolean          selected)
{
	const gchar *type = lrg_component_desc_get_type_name (desc);
	const gfloat upward[3] = { 0.0f, 1.0f, 0.0f };
	gfloat       min[3];
	gfloat       max[3];

	if (type == NULL)
		return;
	if (box_of (desc, p->at, min, max))
	{
		const gboolean wet = g_str_has_prefix (type, "liquid");
		const GrlColor c = wet ? tint (70, 130, 255, selected) : tint (110, 230, 230, selected);
		GrlVector3     a = vec (min);
		GrlVector3     b = vec (max);

		lrg_debug_draw_box (draw, &a, &b, &c, 0.0f);
		if (strcmp (type, "air3d") == 0 || strcmp (type, "air-flow3d") == 0)
		{
			const gdouble angle = editor_air_number (desc, "wind-heading") * G_PI / 180.0;
			const gfloat  speed = (gfloat) editor_air_number (desc, "wind-speed");
			const gfloat  way[3] = { (gfloat) cos (angle), 0.0f, (gfloat) sin (angle) };
			const gfloat  top[3] = { 0.5f * (min[0] + max[0]), max[1], 0.5f * (min[2] + max[2]) };

			if (speed > 0.0f)
			{
				arrow (draw, top, way, CLAMP (0.3f * speed, 0.5f, 6.0f), &c);
				if (selected)
					label (draw, top, &c, "wind %.3g m/s", (gdouble) speed);
			}
		}
	}
	else if (strcmp (type, "audio-listener") == 0)
	{
		/* a head as large as one, its nose, and its ears in the colours of the sides */
		const GrlColor c = tint (205, 214, 244, selected);
		const GrlColor sides[2] = { tint (137, 180, 250, selected), tint (166, 227, 161, selected) };
		GrlVector3     middle = vec (p->at);
		guint          i;

		lrg_debug_draw_sphere (draw, &middle, 0.09f, &c, 0.0f);
		arrow (draw, p->at, p->ahead, selected ? 0.6f : 0.3f, &c);
		for (i = 0; i < 2; i++)
		{
			gfloat at[3];

			along (p->at, p->right, i == 0 ? -0.1f : 0.1f, at);
			ring (draw, at, p->right, 0.035f, &sides[i]);
			if (selected)
				arrow (draw, at, p->right, i == 0 ? -0.15f : 0.15f, &sides[i]);
		}
	}
	else if (strcmp (type, "air-gun3d") == 0)
	{
		const GrlColor c = tint (255, 170, 60, selected);
		const gfloat   stray = (gfloat) tan (editor_air_number (desc, "spread") * G_PI / 180.0);
		const gfloat   far = MIN ((gfloat) editor_air_number (desc, "range"), 20.0f);
		gfloat         end[3];

		arrow (draw, p->at, p->ahead, 0.4f, &c);
		if (selected)
		{
			GrlVector3 a = vec (p->at);
			GrlVector3 b;

			along (p->at, p->ahead, far, end);
			b = vec (end);
			lrg_debug_draw_line (draw, &a, &b, &c, 0.0f);
			if (stray > 0.0f)
				ring (draw, end, p->ahead, stray * far, &c);
			label (draw, p->at, &c, "%s", editor_air_word (desc, "profile", "pistol-9mm"));
		}
	}
	else if (strcmp (type, "air-vent3d") == 0)
	{
		const GrlColor c = tint (120, 255, 160, selected);
		const gfloat   radius = (gfloat) editor_air_number (desc, "radius");
		const gfloat   flow = (gfloat) editor_air_number (desc, "flow");
		const gchar   *kind = editor_air_word (desc, "kind", "fan");
		const gfloat   back[3] = { -p->ahead[0], -p->ahead[1], -p->ahead[2] };
		const gfloat   speed = flow / (gfloat) (G_PI * radius * radius);

		ring (draw, p->at, p->ahead, radius, &c);
		if (strcmp (kind, "exhaust") == 0)
		{
			gfloat from[3];

			along (p->at, p->ahead, 0.6f, from);
			arrow (draw, from, back, 0.55f, &c);
		}
		else
			/* to where the jet has half of its speed: 13.7 roots of the area */
			arrow (draw, p->at, p->ahead, selected ? 13.7f * radius * 1.77f : 0.6f, &c);
		if (strcmp (kind, "through") == 0)
		{
			GrlVector3 a = vec (p->at);
			GrlVector3 b;
			gfloat     from[3];

			along (p->at, back, (gfloat) editor_air_number (desc, "depth"), from);
			b = vec (from);
			lrg_debug_draw_line (draw, &a, &b, &c, 0.0f);
			ring (draw, from, p->ahead, 0.5f * radius, &c);
		}
		if (selected)
			label (draw, p->at, &c, "%.3g m\302\263/s, %.2g m/s", (gdouble) flow, (gdouble) speed);
	}
	else if (strcmp (type, "air-tank3d") == 0)
	{
		const GrlColor c = tint (255, 230, 90, selected);
		GrlVector3     a = vec (p->at);

		lrg_debug_draw_sphere (draw, &a, cbrtf ((gfloat) (editor_air_number (desc, "volume") * 0.75 / G_PI)), &c, 0.0f);
		if (selected)
			label (draw, p->at, &c, "%.0f bar %s, %.3g l", editor_air_number (desc, "pressure") * 1e-5, editor_air_word (desc, "gas", "air"),
			       1000.0 * editor_air_number (desc, "volume"));
	}
	else if (strcmp (type, "air-source3d") == 0)
	{
		const GrlColor c = tint (200, 255, 90, selected);

		ring (draw, p->at, upward, 0.12f, &c);
		arrow (draw, p->at, upward, 0.35f, &c);
		if (selected)
			label (draw, p->at, &c, "%.3g g/s %s, %.3g W", editor_air_number (desc, "rate"), editor_air_word (desc, "species", "methane"),
			       editor_air_number (desc, "watts"));
	}
	else if (strcmp (type, "air-pane3d") == 0)
	{
		const GrlColor c = tint (150, 220, 255, selected);
		GrlVector3     half;

		half.x = 0.5f * (gfloat) editor_air_number (desc, "size-x");
		half.y = 0.5f * (gfloat) editor_air_number (desc, "size-y");
		half.z = 0.5f * (gfloat) editor_air_number (desc, "size-z");
		lrg_debug_draw_oriented_box (draw, p->m, &half, &c, 0.0f);
		if (selected)
		{
			gfloat size[3] = { 2.0f * half.x, 2.0f * half.y, 2.0f * half.z };
			guint  thin = size[0] < size[1] ? (size[0] < size[2] ? 0 : 2) : (size[1] < size[2] ? 1 : 2);

			label (draw, p->at, &c, "breaks at %.2g kPa",
			       1e-3 * lrg_air_pane_get_strength (size[(thin + 1u) % 3u], size[(thin + 2u) % 3u], editor_air_number (desc, "thickness"),
			                                         1e6 * editor_air_number (desc, "strength")));
		}
	}
	else if (strcmp (type, "hull-room3d") == 0 || strcmp (type, "hull-part3d") == 0)
	{
		const gboolean room = strcmp (type, "hull-room3d") == 0;
		const GrlColor c = room ? tint (90, 200, 190, selected) : tint (255, 170, 80, selected);
		const gchar   *shape = editor_air_word (desc, "shape", room ? "box" : "plate");
		GrlVector3     half;

		half.x = 0.5f * (gfloat) editor_air_number (desc, "size-x");
		half.y = 0.5f * (gfloat) editor_air_number (desc, "size-y");
		half.z = 0.5f * (gfloat) (strcmp (shape, "box") == 0 || strcmp (shape, "plate") == 0 || strcmp (shape, "disc") == 0
		                          ? editor_air_number (desc, "size-z") : editor_air_number (desc, "size-x"));
		if (strcmp (shape, "sphere") == 0)
			half.y = half.x;
		if (room && strcmp (editor_air_word (desc, "kind", "cabin"), "bottle") == 0)
		{
			ring (draw, p->at, p->up, 0.15f, &c);
			if (selected)
				label (draw, p->at, &c, "%.3g m3 at %.0f bar", editor_air_number (desc, "volume"), 1e-5 * editor_air_number (desc, "pressure"));
		}
		else
		{
			lrg_debug_draw_oriented_box (draw, p->m, &half, &c, 0.0f);
			if (selected && room)
				label (draw, p->at, &c, "%s, %.0f %% water", editor_air_word (desc, "kind", "cabin"), 100.0 * editor_air_number (desc, "water"));
		}
	}
	else if (strcmp (type, "air-smoke3d") == 0)
	{
		const GrlColor c = tint (200, 200, 200, selected);

		ring (draw, p->at, p->up, (gfloat) editor_air_number (desc, "radius"), &c);
		arrow (draw, p->at, p->up, 0.5f, &c);
	}
	else if (strcmp (type, "vessel3d") == 0)
	{
		const GrlColor c = tint (90, 200, 230, selected);
		const GrlColor w = tint (60, 110, 255, selected);
		const gfloat   r = sqrtf ((gfloat) (editor_air_number (desc, "area") / G_PI));
		const gfloat   high = (gfloat) editor_air_number (desc, "height");
		const gfloat   fill = MIN ((gfloat) editor_air_number (desc, "fill"), high);
		gfloat         q[3];
		guint          i;

		/* it stands upright whatever its node does */
		if (editor_air_number (desc, "open-bottom") == 0.0)
			ring (draw, p->at, upward, r, &c);
		along (p->at, upward, high, q);
		if (editor_air_number (desc, "open-top") == 0.0)
			ring (draw, q, upward, r, &c);
		for (i = 0; i < 4; i++)
		{
			gfloat     a[3] = { p->at[0], p->at[1], p->at[2] };
			gfloat     b[3];
			GrlVector3 va;
			GrlVector3 vb;

			a[i / 2u * 2u] += i & 1u ? r : -r;
			along (a, upward, high, b);
			va = vec (a);
			vb = vec (b);
			lrg_debug_draw_line (draw, &va, &vb, &c, 0.0f);
		}
		if (fill > 0.0f)
		{
			along (p->at, upward, fill, q);
			ring (draw, q, upward, 0.98f * r, &w);
		}
		if (selected)
			label (draw, p->at, &c, "%.3g l, %.3g l of %s", 1e3 * editor_air_number (desc, "area") * (gdouble) high,
			       1e3 * editor_air_number (desc, "area") * (gdouble) fill, editor_air_word (desc, "liquid", "water"));
	}
	else if (strcmp (type, "pipe3d") == 0)
	{
		const GrlColor c = tint (90, 200, 230, selected);
		const gfloat   crest = (gfloat) editor_air_number (desc, "crest");
		const gfloat   r = 0.5f * (gfloat) editor_air_number (desc, "diameter");
		const gfloat   way[3] = { (gfloat) editor_air_number (desc, "to-x"), (gfloat) editor_air_number (desc, "to-y"),
			                      (gfloat) editor_air_number (desc, "to-z") };
		gfloat         point[4][3];
		gfloat         ahead[3];
		gfloat         far = 0.0f;
		guint          i;
		guint          k;

		for (k = 0; k < 3; k++)
		{
			point[0][k] = p->at[k];
			point[3][k] = p->at[k] + p->m[k] * way[0] + p->m[4u + k] * way[1] + p->m[8u + k] * way[2];
			ahead[k] = point[3][k] - point[0][k];
			far += ahead[k] * ahead[k];
		}
		far = sqrtf (far);
		memcpy (point[1], point[0], sizeof point[1]);
		memcpy (point[2], point[3], sizeof point[2]);
		if (crest > 0.0f)
			point[1][1] = point[2][1] = MAX (point[0][1], point[3][1]) + crest;
		for (i = 0; i < 3; i++)
		{
			GrlVector3 a = vec (point[i]);
			GrlVector3 b = vec (point[i + 1u]);

			lrg_debug_draw_line (draw, &a, &b, &c, 0.0f);
		}
		for (k = 0; k < 3 && far > 1e-4f; k++)
			ahead[k] /= far;
		if (far > 1e-4f)
		{
			ring (draw, point[0], ahead, MAX (r, 0.03f), &c);
			ring (draw, point[3], ahead, MAX (r, 0.03f), &c);
			along (point[3], ahead, -0.3f, point[1]);
			arrow (draw, point[1], ahead, 0.3f, &c);
		}
		if (selected)
			label (draw, p->at, &c, "%s \342\206\222 %s, %.3g cm", editor_air_word (desc, "from", "here"), editor_air_word (desc, "to", "there"),
			       200.0 * (gdouble) r);
	}
	else if (strcmp (type, "hatch3d") == 0 || strcmp (type, "dew3d") == 0)
	{
		const GrlColor c = tint (90, 200, 230, selected);

		if (strcmp (type, "hatch3d") == 0)
		{
			GrlVector3 half;

			half.x = 0.5f * (gfloat) editor_air_number (desc, "size-x");
			half.y = 0.5f * (gfloat) editor_air_number (desc, "size-y");
			half.z = 0.5f * (gfloat) editor_air_number (desc, "size-z");
			lrg_debug_draw_oriented_box (draw, p->m, &half, &c, 0.0f);
			if (selected)
				label (draw, p->at, &c, "%.0f N with water up to its top on one side",
				       0.5 * 998.2 * 9.81 * 8.0 * (gdouble) (half.x * half.y * half.y));
		}
		else
		{
			const gfloat inside[3] = { -p->ahead[0], -p->ahead[1], -p->ahead[2] };

			/* to the room it is seen from */
			arrow (draw, p->at, inside, (gfloat) editor_air_number (desc, "depth"), &c);
		}
	}
	else if (strcmp (type, "bond-source3d") == 0)
	{
		const GrlColor c = tint (90, 200, 230, selected);

		ring (draw, p->at, upward, 0.12f, &c);
		if (selected)
			label (draw, p->at, &c, "%.3g kg, %.3g g/s of %s", editor_air_number (desc, "mass"), editor_air_number (desc, "rate"),
			       editor_air_word (desc, "what", "air"));
	}
	else if (strcmp (type, "liquid-source3d") == 0)
	{
		const GrlColor c = tint (70, 130, 255, selected);
		const gfloat   rate = (gfloat) editor_air_number (desc, "rate");
		gfloat         v[3];
		gfloat         speed;

		v[0] = (gfloat) editor_air_number (desc, "velocity-x");
		v[1] = (gfloat) editor_air_number (desc, "velocity-y");
		v[2] = (gfloat) editor_air_number (desc, "velocity-z");
		speed = sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
		ring (draw, p->at, upward, MAX ((gfloat) editor_air_number (desc, "radius"), 0.03f), &c);
		if (speed > 0.0f)
		{
			const gfloat way[3] = { v[0] / speed, v[1] / speed, v[2] / speed };

			arrow (draw, p->at, way, CLAMP (0.2f * speed, 0.3f, 3.0f), &c);
		}
		else if (rate != 0.0f)
		{
			const gfloat down[3] = { 0.0f, -1.0f, 0.0f };

			arrow (draw, p->at, down, 0.35f, &c);
		}
		if (selected)
			label (draw, p->at, &c, "%.3g l/s", 1000.0 * (gdouble) rate);
	}
}

/* How far a charge or a grenade gets, and how high a well gushes */
static void
draw_blast (LrgNode      *node,
            const Place  *p,
            LrgDebugDraw *draw,
            gboolean      selected)
{
	static const gfloat upward[3] = { 0.0f, 1.0f, 0.0f };
	const GrlColor      c = tint (255, 80, 60, selected);
	const GrlColor      hot = tint (255, 170, 60, selected);
	EditorBlastThing    thing;
	gdouble             tnt;
	guint               i;

	if (!editor_blast_read (node, &thing) || thing.kind == EDITOR_BLAST_SMOKE)
		return;
	ring (draw, p->at, upward, 0.15f, &c);
	if (thing.kind == EDITOR_BLAST_WELL)
	{
		LrgBlowoutState state;
		LrgBlowoutJet   jet;
		gfloat          top[3];
		GrlVector3      a = vec (p->at);
		GrlVector3      b;

		lrg_blowout_state_init (&state);
		lrg_blowout_get_jet (&thing.well, &state, &jet);
		along (p->at, p->up, (gfloat) (thing.lit ? jet.lift + jet.flame : jet.height), top);
		b = vec (top);
		lrg_debug_draw_line (draw, &a, &b, &c, 0.0f);
		if (selected && jet.oil > 0.0)
			label (draw, top, &c, thing.lit ? "flames of %.0f m" : "oil, %.0f m high", thing.lit ? jet.flame : jet.height);
		return;
	}
	tnt = thing.mass * lrg_blast_get_equivalence (thing.explosive);
	if (!selected || !(tnt > 0.0))
		return;
	{
		const gdouble             ears = lrg_blast_get_effect_pressure ("eardrum-1");
		const gdouble             reach[3] = { 1.75 * cbrt (tnt), editor_blast_reach (tnt, thing.burst, ears), editor_blast_panes_to (tnt, thing.burst) };
		static const gchar *const what[3] = { "ball of fire", "eardrums", "half of all windows" };

		for (i = 0; i < 3; i++)
		{
			gfloat edge[3];

			ring (draw, p->at, upward, (gfloat) reach[i], i == 0 ? &hot : &c);
			memcpy (edge, p->at, sizeof edge);
			edge[0] += (gfloat) reach[i];
			label (draw, edge, i == 0 ? &hot : &c, "%s, %.1f m", what[i], reach[i]);
		}
	}
}

void
editor_air_draw_node (LrgNode      *node,
                      LrgDebugDraw *draw,
                      gboolean      selected)
{
	GPtrArray *components = lrg_node_get_components (node);
	Place      p;
	guint      i;

	place_of (node, &p);
	for (i = 0; i < components->len; i++)
		draw_part (g_ptr_array_index (components, i), &p, draw, selected);
	draw_blast (node, &p, draw, selected);
}

static void
add_handle (GArray       *out,
            guint         component,
            const gchar  *property,
            const gfloat *from,
            const gfloat *axis,
            gfloat        value,
            gfloat        factor)
{
	EditorAirHandle h;

	h.component = component;
	h.property = property;
	h.factor = factor;
	memcpy (h.from, from, sizeof h.from);
	memcpy (h.axis, axis, sizeof h.axis);
	along (from, axis, value / factor, h.at);
	g_array_append_val (out, h);
}

GArray *
editor_air_handles (LrgNode *node)
{
	static const gchar *const sizes[3] = { "size-x", "size-y", "size-z" };
	static const gfloat       axes[3][3] = { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } };
	GArray                   *out = g_array_new (FALSE, FALSE, sizeof (EditorAirHandle));
	GPtrArray                *components = lrg_node_get_components (node);
	Place                     p;
	guint                     i;
	guint                     k;

	place_of (node, &p);
	for (i = 0; i < components->len; i++)
	{
		LrgComponentDesc *desc = g_ptr_array_index (components, i);
		const gchar      *type = lrg_component_desc_get_type_name (desc);
		gfloat            min[3];
		gfloat            max[3];

		if (type == NULL)
			continue;
		if (box_of (desc, p.at, min, max))
		{
			for (k = 0; k < 3; k++)
			{
				/* on the middle of a side; pulled, both sides move */
				gfloat   from[3] = { p.at[0], 0.5f * (min[1] + max[1]), p.at[2] };
				gboolean stands = k == 1 && min[1] == p.at[1];

				if (stands)
					from[1] = min[1];
				add_handle (out, i, sizes[k], from, axes[k], max[k] - min[k], stands ? 1.0f : 2.0f);
			}
		}
		else if (strcmp (type, "air-pane3d") == 0)
		{
			for (k = 0; k < 3; k++)
			{
				const gfloat *axis = k == 0 ? p.right : k == 1 ? p.up : p.ahead;
				const gfloat  size = (gfloat) editor_air_number (desc, sizes[k]);
				gfloat        scale = 0.0f;
				guint         j;

				for (j = 0; j < 3; j++)
					scale += p.m[4u * k + j] * p.m[4u * k + j];
				scale = sqrtf (scale);
				/* nobody pulls glass thicker by hand */
				if (size > 0.05f && scale > 0.0f)
					add_handle (out, i, sizes[k], p.at, axis, size, 2.0f / scale);
			}
		}
		else if (strcmp (type, "air-vent3d") == 0)
		{
			add_handle (out, i, "radius", p.at, p.right, (gfloat) editor_air_number (desc, "radius"), 1.0f);
			if (strcmp (editor_air_word (desc, "kind", "fan"), "through") == 0)
			{
				const gfloat back[3] = { -p.ahead[0], -p.ahead[1], -p.ahead[2] };

				add_handle (out, i, "depth", p.at, back, (gfloat) editor_air_number (desc, "depth"), 1.0f);
			}
		}
		else if (strcmp (type, "air-smoke3d") == 0 || strcmp (type, "liquid-source3d") == 0)
			add_handle (out, i, "radius", p.at, p.right, (gfloat) editor_air_number (desc, "radius"), 1.0f);
		else if (strcmp (type, "vessel3d") == 0)
		{
			add_handle (out, i, "height", p.at, axes[1], (gfloat) editor_air_number (desc, "height"), 1.0f);
			add_handle (out, i, "fill", p.at, axes[1], (gfloat) editor_air_number (desc, "fill"), 1.0f);
		}
		else if (strcmp (type, "hatch3d") == 0)
		{
			add_handle (out, i, "size-x", p.at, p.right, (gfloat) editor_air_number (desc, "size-x"), 2.0f);
			add_handle (out, i, "size-y", p.at, p.up, (gfloat) editor_air_number (desc, "size-y"), 2.0f);
		}
		else if (strcmp (type, "air-charge3d") == 0)
			add_handle (out, i, "walls", p.at, axes[0], (gfloat) editor_air_number (desc, "walls"), 1.0f);
	}
	return out;
}
