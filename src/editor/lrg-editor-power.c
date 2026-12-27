/* lrg-editor-power.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-math.h"
#include "lrg-editor-power-private.h"
#include "lrg-editor-server.h"
#include "../electric/lrg-control-component.h"
#include "../electric/lrg-control-component-private.h"
#include "../electric/lrg-control-net.h"
#include "../electric/lrg-electric-component.h"
#include "../electric/lrg-electric-part.h"
#include "../electric/lrg-shock.h"
#include "../electric/lrg-appliance-component.h"
#include "../electric/lrg-electric-part-private.h"
#include "../level/lrg-level.h"
#include "../level/lrg-level-instantiate.h"
#include "../machine/lrg-machine-component.h"
#include "../machine/lrg-machine-parts.h"
#include "../machine/lrg-motor-component.h"
#include "../substance/lrg-substance.h"
#include "../substance/lrg-substance-library.h"
#include "../substance/lrg-substance-private.h"
#include "../world3d/lrg-entity3d.h"

/* K that the copper of a cable in PVC may have for ever: IEC 60364-5-52 */
#define WARM_ENOUGH 343.15
/* of the volts that may be lost on the way: IEC 60364-5-52, annex G, for all but lamps */
#define LOSS_ENOUGH 0.05
/* so little that something made for more will not work as it should */
#define VOLTS_ENOUGH 0.9

/* ==========================================================================
 * Things to add
 * ========================================================================== */

#define GREY  { 0.62f, 0.64f, 0.66f, 1.0f }
#define WHITE { 0.92f, 0.92f, 0.90f, 1.0f }
#define DARK  { 0.22f, 0.24f, 0.27f, 1.0f }
#define GREEN { 0.24f, 0.42f, 0.32f, 1.0f }

static const EditorPowerItem items[] = {
	{ "electric", "Electricity (whole level)", "Electricity", "What cables, lamps and switches are part of: electric3d",
	  0.0f, "electric3d:", { 0 }, { 0 } },
	{ "power-mains", "Mains", "Mains", "230 V from the street", 1.5f, "power-source3d:volts=230;ohms=0.25", { 0.3f, 0.4f, 0.15f }, GREY },
	{ "power-battery", "Battery", "Battery", "12 V, 60 Ah: a car's", 0.1f, "battery3d:volts=12;watt-hours=720;ohms=0.01", { 0.24f, 0.2f, 0.18f }, DARK },
	{ "power-transformer", "Transformer", "Transformer", "230 V to 12 V", 0.2f, "transformer3d:ratio=0.0522;watts=2", { 0.15f, 0.1f, 0.1f }, GREY },
	{ NULL, NULL, NULL, NULL, 0.0f, NULL, { 0 }, { 0 } },
	{ "power-breaker", "Breaker", "Breaker", "Opens by itself above 16 A", 1.5f, "breaker3d:kind=breaker;amps=16", { 0.05f, 0.09f, 0.07f }, WHITE },
	{ "power-residual", "Residual-Current Device", "Residual Device", "Opens when 30 mA go another way than back: through somebody", 1.5f,
	  "breaker3d:kind=residual;amps=0.03", { 0.07f, 0.09f, 0.07f }, WHITE },
	{ "power-fuse", "Fuse", "Fuse", "Melts above 16 A", 1.5f, "breaker3d:kind=fuse;amps=16", { 0.04f, 0.08f, 0.05f }, WHITE },
	{ "power-box", "Fuse Box (from a file)", "Fuse Box", "Whatever its .rcircuit file has in it", 1.5f, "circuit3d:", { 0.4f, 0.5f, 0.12f }, GREY },
	{ "power-switch", "Light Switch", "Switch", "Off at first", 1.1f, "switch3d:closed=FALSE", { 0.08f, 0.08f, 0.02f }, WHITE },
	{ "power-socket", "Socket", "Socket", "To plug in, or a box where cables meet", 0.3f, "socket3d:", { 0.08f, 0.08f, 0.02f }, WHITE },
	{ NULL, NULL, NULL, NULL, 0.0f, NULL, { 0 }, { 0 } },
	{ "power-lamp", "Lamp", "Lamp", "60 W, as bright as its current makes it", 2.4f,
	  "appliance3d:kind=lamp;watts=60|light:range=8;intensity=1.5|lamp3d:", { 0.12f, 0.12f, 0.12f }, { 1.0f, 0.92f, 0.75f, 1.0f } },
	{ "power-heater", "Electric Heater", "Heater", "2 kW", 0.3f, "appliance3d:kind=heater;watts=2000", { 0.6f, 0.5f, 0.12f }, WHITE },
	{ "power-fan", "Electric Fan", "Fan", "50 W; stirs the air of a level that has some", 1.0f,
	  "appliance3d:kind=device;watts=50;power-factor=0.8|air-vent3d:kind=fan;flow=0.5;radius=0.2", { 0.4f, 0.4f, 0.12f }, GREY },
	{ "power-device", "Device", "Device", "Anything with a plug: 100 W", 0.8f, "appliance3d:kind=device;watts=100", { 0.4f, 0.3f, 0.3f }, DARK },
	{ "power-person", "Somebody Who Can Be Shocked", "Somebody", "Hands and feet that touch what is live", 0.0f, "shock3d:", { 0 }, { 0 } },
	{ NULL, NULL, NULL, NULL, 0.0f, NULL, { 0 }, { 0 } },
	{ "logic-button", "Button", "Button", "On or off as the game sets it", 1.1f, "control3d:kind=input", { 0.06f, 0.06f, 0.03f }, { 0.75f, 0.2f, 0.15f, 1.0f } },
	{ "logic-latch", "Start and Stop", "Run", "On from its first input, off from its second", 1.5f, "control3d:kind=latch", { 0 }, { 0 } },
	{ "logic-delay", "Time Switch", "Time Switch", "Follows its input, and stays on for 30 s after", 1.5f, "control3d:kind=delay;seconds=0;seconds-off=30", { 0 }, { 0 } },
	{ "logic-blink", "Blinker", "Blinker", "A second on, a second off", 1.5f, "control3d:kind=blink", { 0 }, { 0 } },
	{ "sensor-motion", "Motion Sensor", "Motion Sensor", "On while something moves in front of it, along its -Z", 2.4f,
	  "sensor3d:senses=motion;value=0.3", { 0.06f, 0.08f, 0.05f }, WHITE },
	{ "sensor-light", "Dusk Sensor", "Dusk Sensor", "On when it is dark", 2.6f, "sensor3d:senses=light;value=0.05;band=0.05;below=TRUE", { 0.05f, 0.05f, 0.05f }, WHITE },
	{ "sensor-water", "Float Switch", "Float Switch", "On when water is 10 cm over it, until it has gone", 0.0f, "sensor3d:senses=water;value=0.1;band=0.1",
	  { 0.08f, 0.06f, 0.08f }, { 0.85f, 0.45f, 0.1f, 1.0f } },
	{ "sensor-heat", "Thermostat", "Thermostat", "On below 20 °C, off from 21 °C", 1.5f, "sensor3d:senses=heat;value=293.15;band=1;below=TRUE",
	  { 0.08f, 0.08f, 0.03f }, WHITE },
	{ "sensor-weight", "Pressure Plate", "Pressure Plate", "On when 20 kg stand on it", 0.02f,
	  "sensor3d:senses=weight;value=20;band=5|collider3d:kind=box;half-extent-x=0.5;half-extent-y=0.02;half-extent-z=0.5|rigid-body3d:body-kind=static",
	  { 1.0f, 0.04f, 1.0f }, GREY },
	{ NULL, NULL, NULL, NULL, 0.0f, NULL, { 0 }, { 0 } },
	{ "machine", "Machines (whole level)", "Machines", "What shafts and gears are part of: machine3d", 0.0f, "machine3d:", { 0 }, { 0 } },
	{ "machine-motor", "Motor", "Motor", "1.5 kW, 2900 turns a minute", 0.3f, "motor3d:", { 0.3f, 0.25f, 0.25f }, GREEN },
	{ "machine-generator", "Generator with its Engine", "Generator", "5 kW, 230 V, with an engine on its shaft", 0.4f,
	  "generator3d:|shaft3d:inertia=0.5;friction=0.5;drive=60;drive-rpm=1650", { 0.9f, 0.6f, 0.5f }, GREEN },
	{ "machine-shaft", "Shaft", "Shaft", "Something that turns", 0.5f, "shaft3d:inertia=0.1;friction=0.05", { 0.05f, -1.0f, 0.6f }, GREY },
	{ "machine-flywheel", "Flywheel", "Flywheel", "20 kg m2: keeps going", 0.8f, "shaft3d:inertia=20;friction=0.2", { 0.6f, -1.0f, 0.12f }, DARK },
	{ "machine-gearbox", "Gearbox", "Gearbox", "Ten turns in, one out; name the shafts it joins", 0.5f, "gearbox3d:kind=gear;ratio=0.1;efficiency=0.95", { 0.3f, 0.3f, 0.3f }, GREY },
	{ "machine-belt", "Belt", "Belt", "Slips above 40 N m; name the shafts it joins", 0.5f, "gearbox3d:kind=belt;efficiency=0.95;most=40", { 0 }, { 0 } },
	{ "machine-clutch", "Clutch", "Clutch", "Lets go of a shaft; without a second one it is a brake", 0.5f, "gearbox3d:kind=clutch;most=50", { 0 }, { 0 } },
	{ "machine-winch", "Winch", "Winch", "Winds in a rope: a joint3d of kind distance on its entity", 2.5f, "winch3d:radius=0.1|shaft3d:inertia=0.1", { 0.1f, -1.0f, 0.4f }, GREY }
};

const EditorPowerItem *
editor_power_items (guint *out_n)
{
	*out_n = G_N_ELEMENTS (items);
	return items;
}

static const EditorPowerItem *
item_of (const gchar *id)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (items); i++)
		if (items[i].id != NULL && g_strcmp0 (items[i].id, id) == 0)
			return &items[i];
	return NULL;
}

gboolean
editor_power_has_item (const gchar *id)
{
	return item_of (id) != NULL;
}

typedef struct
{
	const gchar *type;
	gboolean     found;
} Search;

static gboolean
has_type (LrgNode  *node,
          gpointer  data)
{
	Search *search = data;

	search->found = lrg_node_find_component (node, search->type) != NULL;
	return !search->found;
}

static gboolean
level_has (LrgEditor   *editor,
           const gchar *type)
{
	LrgLevel *level = lrg_editor_get_level (editor);
	Search    search = { type, FALSE };

	if (level != NULL && lrg_level_get_root (level) != NULL)
		lrg_node_foreach (lrg_level_get_root (level), has_type, &search);
	return search.found;
}

/* What a part does nothing without. */
static void
add_whole (LrgEditor   *editor,
           const gchar *id,
           const gchar *type)
{
	const EditorPowerItem *item = item_of (id);
	g_autoptr(LrgNode)     node = NULL;

	if (level_has (editor, type))
		return;
	node = editor_air_make_node (item->name, item->parts, item->box, item->color);
	lrg_editor_insert_node (editor, node, NULL, -1);
}

LrgNode *
editor_power_create (LrgEditor    *editor,
                     const gchar  *id,
                     const gfloat *at,
                     LrgNode      *parent)
{
	const EditorPowerItem *item = item_of (id);
	const gboolean         turns = g_str_has_prefix (id, "machine");
	g_autoptr(LrgNode)     node = NULL;

	if (item == NULL || lrg_editor_get_level (editor) == NULL)
		return NULL;
	lrg_editor_begin_group (editor, "Add to the Electricity");
	if (turns && strcmp (id, "machine") != 0)
		add_whole (editor, "machine", "machine3d");
	if ((!turns && strcmp (id, "electric") != 0) || strcmp (id, "machine-motor") == 0 || strcmp (id, "machine-generator") == 0)
		add_whole (editor, "electric", "electric3d");
	node = editor_air_make_node (item->name, item->parts, item->box, item->color);
	lrg_node_set_location_xyz (node, at[0], at[1] + (parent == NULL ? item->height : 0.0f), at[2]);
	lrg_editor_insert_node (editor, node, parent, -1);
	lrg_editor_end_group (editor);
	return node;         /* the level holds it */
}

/* ==========================================================================
 * Properties
 * ========================================================================== */

/* the parts a cable can go to, then what is no part of a circuit */
static const gchar *const types[] = {
	"power-source3d", "battery3d", "switch3d", "breaker3d", "socket3d", "transformer3d", "circuit3d", "appliance3d", "motor3d", "generator3d",
	"wire3d", "electric3d", "control3d", "sensor3d", "shock3d", "machine3d", "shaft3d", "gearbox3d", "winch3d", NULL
};
#define N_JOINABLE 10u

gboolean
editor_power_is_type (const gchar *type)
{
	return type != NULL && g_strv_contains (types, type);
}

gboolean
editor_power_is_joinable (LrgNode *node)
{
	guint i;

	for (i = 0; i < N_JOINABLE; i++)
		if (lrg_node_find_component (node, types[i]) != NULL)
			return TRUE;
	return FALSE;
}

/* What parts share comes first; NULL there means any of them. */
static const EditorAirField fields[] = {
	{ NULL, "from", "Fed by", "Connection", NULL },
	{ NULL, "to", "Leads to", "Connection", NULL },
	{ NULL, "control", "Switched by", "Connection", NULL },
	{ NULL, "closed", "Closed", "Connection", NULL },
	{ NULL, "volts", "Volts (V)", "Electric", "range:0,1000000,1" },
	{ NULL, "watts", "Power (W)", "Electric", "range:0,100000000,10" },
	{ NULL, "amps", "Current (A)", "Electric", "range:0,100000,1" },
	{ NULL, "ohms", "Resistance (Ω)", "Electric", "range:0,1000000,0.01" },
	{ NULL, "hertz", "Frequency (Hz), 0 for DC", "Electric", "range:0,1000,1" },
	{ NULL, "power-factor", "Power factor", "Electric", "range:0.01,1,0.01" },
	{ NULL, "watertight", "Watertight", "Electric", NULL },
	{ NULL, "earthed", "One pole earthed", "Electric", NULL },
	{ NULL, "earth-ohms", "Its electrode (Ω)", "Electric", "range:0,100000,1" },
	{ "battery3d", "watt-hours", "Holds (Wh)", "Electric", "range:0,100000000,10" },
	{ "battery3d", "level", "Full (0 to 1)", "Electric", "range:0,1,0.01" },
	{ "transformer3d", "ratio", "Volts out by in", "Electric", "range:0.0001,10000,0.01" },
	{ "wire3d", "length", "Length (m), 0 as it lies", "Cable", "range:0,100000,0.1" },
	{ "wire3d", "slack", "Slack", "Cable", "range:0,10,0.01" },
	{ "wire3d", "area", "Conductor (mm²)", "Cable", "range:0.01,10000,0.5" },
	{ "wire3d", "cores", "Conductors", "Cable", "range:1,3,1" },
	{ "wire3d", "conductor", "Metal", "Cable", "@substances" },
	{ "wire3d", "insulation", "Insulation, none is bare", "Cable", "@substances" },
	{ "wire3d", "cooling", "Cooling, 1 on a wall", "Cable", "range:0.01,100,0.05" },
	{ "wire3d", "breaks", "Can break", "Cable", NULL },
	{ "electric3d", "ambient", "Around the cables (K)", "Level", "range:1,2000,1" },
	{ "electric3d", "soil", "Ground (Ω m)", "Level", "range:0.01,1000000,10" },
	{ "electric3d", "deterministic", "Same on every machine", "Level", NULL },
	{ "control3d", "inputs", "Asks", "Logic", NULL },
	{ "control3d", "seconds", "Seconds, -1 as usual", "Logic", "range:-1,1000000,0.1" },
	{ "control3d", "seconds-off", "Seconds off, -1 as usual", "Logic", "range:-1,1000000,0.1" },
	{ "control3d", "value", "Value", "Logic", NULL },
	{ "sensor3d", "value", "On from", "Logic", NULL },
	{ "sensor3d", "below", "On below it instead", "Logic", NULL },
	{ "sensor3d", "range", "Sees (m)", "Logic", "range:0,10000,0.5" },
	{ "sensor3d", "angle", "Cone (°)", "Logic", "range:0,360,5" },
	{ "motor3d", "rpm", "Speed at full load (turns/min)", "Machine", "range:0,1000000,10" },
	{ "motor3d", "efficiency", "Efficiency", "Machine", "range:0.01,1,0.01" },
	{ "motor3d", "inertia", "Rotor (kg m²)", "Machine", "range:0,1000000,0.001" },
	{ "motor3d", "shaft", "Turns the shaft of", "Machine", NULL },
	{ "generator3d", "rpm", "Speed at full load (turns/min)", "Machine", "range:0,1000000,10" },
	{ "generator3d", "efficiency", "Efficiency", "Machine", "range:0.01,1,0.01" },
	{ "generator3d", "inertia", "Rotor (kg m²)", "Machine", "range:0,1000000,0.001" },
	{ "generator3d", "shaft", "Turned by the shaft of", "Machine", NULL },
	{ "shaft3d", "inertia", "Inertia (kg m²)", "Machine", "range:0,1000000,0.1" },
	{ "shaft3d", "rpm", "Speed (turns/min)", "Machine", NULL },
	{ "shaft3d", "friction", "Friction (N m)", "Machine", "range:0,1000000,0.1" },
	{ "shaft3d", "load", "Work takes (N m)", "Machine", "range:0,1000000,1" },
	{ "shaft3d", "load-rpm", "at (turns/min)", "Machine", "range:0,1000000,10" },
	{ "shaft3d", "drive", "Driven by (N m)", "Machine", NULL },
	{ "shaft3d", "drive-rpm", "up to (turns/min)", "Machine", NULL },
	{ "shaft3d", "throttle", "Throttle", "Machine", "range:0,1,0.05" },
	{ "gearbox3d", "ratio", "Turns out by in", "Machine", NULL },
	{ "gearbox3d", "most", "Slips above (N m), 0 never", "Machine", "range:0,1000000,1" },
	{ "gearbox3d", "engaged", "Engaged", "Machine", "range:0,1,0.05" },
	{ "gearbox3d", "efficiency", "Efficiency", "Machine", "range:0.01,1,0.01" },
	{ "winch3d", "radius", "Drum (m)", "Machine", "range:0.001,100,0.01" },
	{ "winch3d", "least", "Rope left out (m)", "Machine", "range:0,10000,0.1" },
	{ "shock3d", "shoes", "Soles (Ω)", "Body", "range:0,1000000000,100" }
};

const EditorAirField *
editor_power_field (const gchar *type,
                    const gchar *property)
{
	const EditorAirField *any = NULL;
	guint                 i;

	if (!editor_power_is_type (type))
		return NULL;
	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		if (g_strcmp0 (fields[i].property, property) == 0)
		{
			if (g_strcmp0 (fields[i].type, type) == 0)
				return &fields[i];
			/* a gearbox has a from as well, and means a shaft */
			if (fields[i].type == NULL && g_strv_contains (types, type) && strcmp (type, "gearbox3d") != 0)
				any = &fields[i];
		}
	return any;
}

static const EditorAirPreset presets[] = {
	{ "power-source3d", "Mains, 230 V", "volts=230;ohms=0.25;hertz=50" },
	{ "power-source3d", "Mains, 120 V", "volts=120;ohms=0.1;hertz=60" },
	{ "power-source3d", "Small generator, 2 kW", "volts=230;ohms=2.5;hertz=50" },
	{ "power-source3d", "Overhead line, 10 kV", "volts=10000;ohms=1;hertz=50" },
	{ "power-source3d", "Solar panel in the sun", "volts=36;ohms=0.8;hertz=0;earthed=FALSE" },
	{ "power-source3d", "Fence charger", "volts=5000;ohms=500;hertz=50" },
	{ "battery3d", "Torch, 2 x AA", "volts=3;ohms=0.3;watt-hours=7;level=1" },
	{ "battery3d", "Car, 60 Ah", "volts=12;ohms=0.01;watt-hours=720;level=1" },
	{ "battery3d", "House, 10 kWh", "volts=48;ohms=0.02;watt-hours=10000;level=1" },
	{ "breaker3d", "Lights, 10 A", "kind=breaker;amps=10;curve=b" },
	{ "breaker3d", "Sockets, 16 A", "kind=breaker;amps=16;curve=b" },
	{ "breaker3d", "Motors, 16 A slow", "kind=breaker;amps=16;curve=d" },
	{ "breaker3d", "Fuse 16 A", "kind=fuse;amps=16" },
	{ "breaker3d", "Residual 30 mA", "kind=residual;amps=0.03" },
	{ "breaker3d", "Residual 300 mA, against fire", "kind=residual;amps=0.3" },
	{ "transformer3d", "Halogen lamps, 230 to 12 V", "ratio=0.0522;volts=230;watts=2" },
	{ "transformer3d", "In a village, 10 kV to 230 V", "ratio=0.023;volts=10000;watts=300;ohms=0.01" },
	{ "appliance3d", "Bulb 60 W", "kind=lamp;volts=230;watts=60" },
	{ "appliance3d", "LED lamp 8 W", "kind=device;volts=230;watts=8;power-factor=0.6" },
	{ "appliance3d", "Floodlight 500 W", "kind=lamp;volts=230;watts=500" },
	{ "appliance3d", "Kettle 2 kW", "kind=heater;volts=230;watts=2000" },
	{ "appliance3d", "Cooker 7 kW", "kind=heater;volts=230;watts=7000" },
	{ "appliance3d", "Refrigerator", "kind=device;volts=230;watts=120;power-factor=0.7" },
	{ "appliance3d", "Computer", "kind=device;volts=230;watts=300;power-factor=0.95" },
	{ "appliance3d", "Cellar pump 750 W", "kind=device;volts=230;watts=750;power-factor=0.8" },
	{ "wire3d", "Lights, 1.5 mm²", "area=1.5;cores=3;conductor=copper;insulation=pvc;cooling=1" },
	{ "wire3d", "Sockets, 2.5 mm²", "area=2.5;cores=3;conductor=copper;insulation=pvc;cooling=1" },
	{ "wire3d", "Cooker, 6 mm²", "area=6;cores=3;conductor=copper;insulation=pvc;cooling=1" },
	{ "wire3d", "Old and too thin, 0.5 mm²", "area=0.5;cores=2;conductor=copper;insulation=pvc;cooling=0.55" },
	{ "wire3d", "Overhead, bare aluminium 50 mm²", "area=50;cores=1;conductor=aluminium;insulation=;cooling=1" },
	{ "wire3d", "Fence, bare steel", "area=5;cores=1;conductor=mild-steel;insulation=;cooling=1" },
	{ "sensor3d", "Somebody walks by", "senses=motion;value=0.3;band=0;below=FALSE;range=12;angle=110" },
	{ "sensor3d", "Dusk", "senses=light;value=0.05;band=0.05;below=TRUE" },
	{ "sensor3d", "Water, 10 cm", "senses=water;value=0.1;band=0.1;below=FALSE" },
	{ "sensor3d", "Fire alarm, 60 °C", "senses=heat;value=333.15;band=5;below=FALSE" },
	{ "sensor3d", "Frost guard, 5 °C", "senses=heat;value=278.15;band=2;below=TRUE" },
	{ "sensor3d", "Somebody stands on it", "senses=weight;value=20;band=5;below=FALSE" },
	{ "control3d", "Stairs, 2 minutes", "kind=pulse;seconds=120" },
	{ "control3d", "Alarm light", "kind=blink;seconds=0.5;seconds-off=0.5" },
	{ "control3d", "After-run of a fan, 5 minutes", "kind=delay;seconds=0;seconds-off=300" },
	{ "motor3d", "Drill, 600 W", "volts=230;watts=600;rpm=10000;efficiency=0.6;inertia=0.0002" },
	{ "motor3d", "Workshop, 1.5 kW", "volts=230;watts=1500;rpm=2900;efficiency=0.85;inertia=0.005" },
	{ "motor3d", "Hoist, 5.5 kW", "volts=400;watts=5500;rpm=1450;efficiency=0.88;inertia=0.03" },
	{ "generator3d", "Emergency set, 5 kW", "volts=230;watts=5000;rpm=1500;hertz=50;regulated=TRUE" },
	{ "generator3d", "Bicycle dynamo, 3 W", "volts=6;watts=3;rpm=3000;hertz=0;regulated=FALSE;earthed=FALSE;efficiency=0.5;inertia=0.00001" },
	{ "shaft3d", "Engine, 10 kW", "drive=70;drive-rpm=1650;throttle=1;inertia=0.5;friction=0.5" },
	{ "shaft3d", "Hand crank", "drive=10;drive-rpm=90;inertia=0.02" },
	{ "shaft3d", "Water wheel", "drive=3000;drive-rpm=12;inertia=2000;friction=20" },
	{ "shaft3d", "Fan or pump, 750 W", "load=2.5;load-rpm=2900;law=fan;inertia=0.01" },
	{ "shaft3d", "Circular saw", "load=5;load-rpm=2900;law=constant;inertia=0.02" },
	{ "gearbox3d", "Gears, 10 to 1", "kind=gear;ratio=0.1;efficiency=0.95;most=0" },
	{ "gearbox3d", "V-belt", "kind=belt;ratio=0.5;efficiency=0.95;most=40" },
	{ "gearbox3d", "Hoist worm, 40 to 1", "kind=gear;ratio=0.025;efficiency=0.7;most=0" },
	{ "shock3d", "Barefoot", "shoes=0" },
	{ "shock3d", "Rubber boots", "shoes=1000000" }
};

const EditorAirPreset *
editor_power_presets (const gchar *type,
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
	return first;
}

/* ==========================================================================
 * Cables
 * ========================================================================== */

typedef struct
{
	const gchar *name;
	guint        n;
} Count;

static gboolean
count_name (LrgNode  *node,
            gpointer  data)
{
	Count *count = data;

	if (g_strcmp0 (lrg_node_get_name (node), count->name) == 0)
		count->n++;
	return TRUE;
}

/* How from= and to= call a node: by its name if that says enough and has none of the
 * signs that mean something there. */
static const gchar *
call_node (LrgEditor *editor,
           LrgNode   *node)
{
	Count count = { lrg_node_get_name (node), 0 };

	if (count.name == NULL || *count.name == '\0' || strpbrk (count.name, "./#,!") != NULL)
		return lrg_node_get_guid (node);
	lrg_node_foreach (lrg_level_get_root (lrg_editor_get_level (editor)), count_name, &count);
	return count.n == 1 ? count.name : lrg_node_get_guid (node);
}

LrgNode *
editor_power_connect (LrgEditor               *editor,
                      LrgNode                 *from,
                      LrgNode                 *to,
                      const EditorPowerCable  *cable,
                      GError                 **error)
{
	static const gfloat          nothing[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	LrgNode                     *ends[2];
	g_autoptr(LrgNode)           node = NULL;
	g_autoptr(LrgComponentDesc)  desc = NULL;
	g_autoptr(LrgComponentDesc)  drawn = NULL;
	gfloat                       m[16];
	guint                        i;

	ends[0] = from;
	ends[1] = to;
	for (i = 0; i < 2; i++)
		if (!editor_power_is_joinable (ends[i]))
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
			             "A cable cannot end at '%s': it has no part of a circuit, such as a socket3d", lrg_node_get_name (ends[i]));
			return NULL;
		}
	if (from == to)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "A cable has to lead to something else");
		return NULL;
	}
	node = editor_air_make_node (cable->name != NULL ? cable->name : "Cable", "wire3d:", nothing, nothing);
	desc = lrg_component_desc_copy (g_ptr_array_index (lrg_node_get_components (node), 0));
	lrg_node_remove_component_at (node, 0);
	lrg_component_desc_set_string (desc, "from", call_node (editor, from));
	lrg_component_desc_set_string (desc, "to", call_node (editor, to));
	lrg_component_desc_set_double (desc, "area", cable->area);
	lrg_component_desc_set_int (desc, "cores", cable->cores);
	lrg_node_add_component (node, desc);
	/* it is drawn by that */
	drawn = lrg_component_desc_new ("mesh-renderer");
	lrg_node_add_component (node, drawn);
	lrg_editor_node_get_world_matrix (from, m);
	lrg_node_set_location_xyz (node, m[12], m[13], m[14]);
	for (i = 0; i < cable->n_via; i++)
	{
		const gfloat       *at = cable->via + 3u * i;
		g_autofree gchar   *name = g_strdup_printf ("Point %u", i + 1);
		g_autoptr(LrgNode)  point = lrg_node_new (name);

		lrg_node_set_location_xyz (point, at[0] - m[12], at[1] - m[13], at[2] - m[14]);
		lrg_node_add_child (node, point);
	}
	lrg_editor_begin_group (editor, "Connect");
	if (!level_has (editor, "electric3d"))
		add_whole (editor, "electric", "electric3d");
	lrg_editor_insert_node (editor, node, NULL, -1);
	lrg_editor_end_group (editor);
	return node;
}

gdouble
editor_power_choose_cable (gdouble  amps,
                           gdouble  volts,
                           gdouble  length,
                           gdouble  share,
                           gdouble  cooling,
                           gdouble *out_bears,
                           gdouble *out_loses)
{
	/* sizes of IEC 60228, from the least that IEC 60364-5-52 allows in a building */
	static const gdouble   areas[] = { 1.5, 2.5, 4.0, 6.0, 10.0, 16.0, 25.0, 35.0, 50.0, 70.0, 95.0, 120.0, 150.0, 185.0, 240.0, 300.0 };
	LrgSubstance          *copper = lrg_substance_library_get (lrg_substance_library_get_default (), "copper", NULL);
	gdouble                 ohm_metres;
	LrgWiringPart           part;
	guint                   i;

	*out_bears = *out_loses = 0.0;
	if (copper == NULL)
		return 0.0;
	ohm_metres = lrg_substance_get_at (copper, lrg_substance_property_find ("resistivity"), WARM_ENOUGH, NAN, NAN);
	lrg_wiring_part_init (&part, LRG_WIRING_KIND_CABLE);
	part.cooling = cooling;
	for (i = 0; i < G_N_ELEMENTS (areas); i++)
	{
		part.area = areas[i];
		*out_bears = lrg_wiring_get_ampacity (&part, 293.15, WARM_ENOUGH);
		*out_loses = amps * 2.0 * length * ohm_metres * 1e6 / areas[i];
		if (*out_bears >= amps && *out_loses <= share * volts)
			return areas[i];
	}
	return 0.0;
}

/* ==========================================================================
 * Looking at a level
 * ========================================================================== */

static void
part_clear (gpointer data)
{
	EditorPowerPart *part = data;

	g_free (part->name);
	g_free (part->from);
	g_free (part->to);
	g_free (part->control);
}

static void
block_clear (gpointer data)
{
	g_free (((EditorPowerBlock *) data)->name);
}

static void
shaft_clear (gpointer data)
{
	g_free (((EditorPowerShaft *) data)->name);
}

static void
finding_clear (gpointer data)
{
	g_free (((EditorPowerFinding *) data)->text);
}

static GArray *
new_array (gsize          size,
           GDestroyNotify clear)
{
	GArray *array = g_array_new (FALSE, TRUE, (guint) size);

	g_array_set_clear_func (array, clear);
	return array;
}

void
editor_power_look_free (EditorPowerLook *look)
{
	g_hash_table_unref (look->names);
	g_array_unref (look->parts);
	g_array_unref (look->blocks);
	g_array_unref (look->shafts);
	g_array_unref (look->findings);
	g_free (look);
}

#define PART(look, i) (&g_array_index ((look)->parts, EditorPowerPart, (i)))

static void G_GNUC_PRINTF (5, 6)
find_fault (EditorPowerLook   *look,
            EditorPowerWeight  weight,
            const gchar       *kind,
            const gchar       *guid,
            const gchar       *format,
            ...)
{
	EditorPowerFinding finding;
	va_list            args;

	memset (&finding, 0, sizeof finding);
	finding.weight = weight;
	finding.kind = kind;
	g_strlcpy (finding.guid, guid != NULL ? guid : "", sizeof finding.guid);
	va_start (args, format);
	finding.text = g_strdup_vprintf (format, args);
	va_end (args);
	g_array_append_val (look->findings, finding);
}

static gint
worst_first (gconstpointer a,
             gconstpointer b)
{
	return (gint) ((const EditorPowerFinding *) b)->weight - (gint) ((const EditorPowerFinding *) a)->weight;
}

static void
place_of (LrgComponent *component,
          gchar        *guid,
          gsize         size,
          gfloat       *at)
{
	LrgEntity3D *entity = lrg_component_get_entity (component);

	if (entity == NULL)
		return;
	g_strlcpy (guid, lrg_entity3d_get_guid (entity) != NULL ? lrg_entity3d_get_guid (entity) : "", size);
	if (at != NULL)
		lrg_entity3d_get_world_position (entity, at);
}

/* @length of @name, or all of it with -1. */
static gint
index_of (EditorPowerLook *look,
          const gchar     *name,
          gssize           length)
{
	g_autofree gchar *cut = length >= 0 ? g_strndup (name, (gsize) length) : NULL;

	/* one more than the index, for 0 is nothing */
	return GPOINTER_TO_INT (g_hash_table_lookup (look->names, cut != NULL ? cut : name)) - 1;
}

/* The part that "Main", "Main.in" or "Main.out" means. */
static gint
part_called (EditorPowerLook *look,
             const gchar     *name)
{
	gint i;

	if (name == NULL || *name == '\0')
		return -1;
	i = index_of (look, name, -1);
	if (i < 0 && g_str_has_suffix (name, ".in"))
		i = index_of (look, name, (gssize) strlen (name) - 3);
	else if (i < 0 && g_str_has_suffix (name, ".out"))
		i = index_of (look, name, (gssize) strlen (name) - 4);
	return i;
}

/* The components by the names that the wiring has for them. */
static GHashTable *
components_by_name (LrgWorld3D *world,
                    LrgWiring  *wiring)
{
	GHashTable          *table = g_hash_table_new (g_str_hash, g_str_equal);
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_ELECTRIC_PART_COMPONENT);
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		LrgElectricPartComponent *part = g_ptr_array_index (all, i);

		if (_lrg_electric_part_get_name (part) != NULL && lrg_electric_part_component_get_wiring (part) == wiring)
			(void) g_hash_table_insert (table, (gpointer) _lrg_electric_part_get_name (part), part);
	}
	return table;
}

/* That of a part, or of the circuit3d whose file it is from: "Fuse Box/kitchen". */
static gpointer
component_of (GHashTable  *table,
              const gchar *name)
{
	gpointer found = g_hash_table_lookup (table, name);

	if (found == NULL && strrchr (name, '/') != NULL)
	{
		g_autofree gchar *box = g_strndup (name, (gsize) (strrchr (name, '/') - name));

		return component_of (table, box);
	}
	return found;
}

static void
read_parts (EditorPowerLook      *look,
            LrgElectricComponent *electric,
            LrgWorld3D           *world)
{
	LrgWiring        *wiring = lrg_electric_component_get_wiring (electric);
	guint             n = 0;
	g_autofree guint *ids = lrg_wiring_list (wiring, &n);
	g_autoptr(GHashTable) components = components_by_name (world, wiring);
	gfloat            ambient = 293.15f;
	guint             i;
	guint             k;

	g_object_get (electric, "ambient", &ambient, NULL);
	for (i = 0; i < n; i++)
	{
		LrgElectricPartComponent *component = component_of (components, lrg_wiring_get_name (wiring, ids[i]));
		EditorPowerPart           part;

		memset (&part, 0, sizeof part);
		if (!lrg_wiring_get (wiring, ids[i], &part.is) || !lrg_wiring_read (wiring, ids[i], &part.now))
			continue;
		part.fed_by = -1;
		if (component != NULL)
			place_of (LRG_COMPONENT (component), part.guid, sizeof part.guid, part.at);
		if (part.is.kind == LRG_WIRING_KIND_CABLE)
		{
			part.most = lrg_wiring_get_ampacity (&part.is, ambient, MAX (WARM_ENOUGH, ambient + 1.0));
			if (LRG_IS_WIRE_COMPONENT (component))
				for (k = 0; k < EDITOR_POWER_WAY; k++)
					_lrg_wire_get_at (LRG_WIRE_COMPONENT (component), (gdouble) k / (EDITOR_POWER_WAY - 1u), part.way[part.n_way++]);
		}
		else if (part.is.kind == LRG_WIRING_KIND_FUSE || part.is.kind == LRG_WIRING_KIND_BREAKER)
			part.most = part.is.amps;
		/* the texts belong to the wiring, which goes on */
		part.name = g_strdup (lrg_wiring_get_name (wiring, ids[i]));
		part.is.from = part.from = g_strdup (part.is.from);
		part.is.to = part.to = g_strdup (part.is.to);
		part.is.control = part.control = g_strdup (part.is.control);
		part.is.conductor = part.is.insulation = NULL;
		if (part.is.kind == LRG_WIRING_KIND_CABLE)
			look->lost += part.now.watts;
		else if (part.is.kind == LRG_WIRING_KIND_LAMP || part.is.kind == LRG_WIRING_KIND_LOAD || part.is.kind == LRG_WIRING_KIND_HEATER ||
		         (part.is.kind == LRG_WIRING_KIND_MOTOR && part.now.watts > 0.0))
			look->taken += part.now.watts;
		g_array_append_val (look->parts, part);
		(void) g_hash_table_insert (look->names, part.name, GINT_TO_POINTER (look->parts->len));
	}
	/* what feeds each: its from, or what leads to it */
	for (i = 0; i < look->parts->len; i++)
		PART (look, i)->fed_by = part_called (look, PART (look, i)->from);
	for (i = 0; i < look->parts->len; i++)
	{
		const gint to = part_called (look, PART (look, i)->to);

		if (to >= 0 && to != (gint) i && PART (look, to)->fed_by < 0)
			PART (look, to)->fed_by = (gint) i;
	}
}

static void
read_blocks (EditorPowerLook      *look,
             LrgElectricComponent *electric,
             LrgWorld3D           *world)
{
	LrgControlNet        *net = lrg_wiring_get_controls (lrg_electric_component_get_wiring (electric));
	g_auto(GStrv)         names = lrg_control_net_list (net);
	g_autoptr(GPtrArray)  own = lrg_world3d_get_components_of_type (world, LRG_TYPE_CONTROL_PART_COMPONENT);
	g_autoptr(GEnumClass) kinds = g_type_class_ref (LRG_TYPE_CONTROL_KIND);
	guint                 i;
	guint                 k;

	for (i = 0; names[i] != NULL; i++)
	{
		EditorPowerBlock block;
		LrgControlPart   part;

		memset (&block, 0, sizeof block);
		/* what a sensor measures is shown with the sensor */
		if (g_str_has_suffix (names[i], ".raw") || !lrg_control_net_get_part (net, names[i], &part))
			continue;
		block.kind = g_enum_get_value (kinds, part.kind)->value_nick;
		(void) lrg_control_net_get (net, names[i], &block.value);
		for (k = 0; k < own->len; k++)
		{
			LrgControlPartComponent *component = g_ptr_array_index (own, k);

			if (g_strcmp0 (_lrg_control_part_get_name (component), names[i]) != 0)
				continue;
			place_of (LRG_COMPONENT (component), block.guid, sizeof block.guid, NULL);
			if (LRG_IS_SENSOR_COMPONENT (component))
				block.kind = "sensor";
		}
		block.name = g_strdup (names[i]);
		g_array_append_val (look->blocks, block);
	}
}

static void
read_shafts (EditorPowerLook *look,
             LrgWorld3D      *world)
{
	GType types_of[3];
	guint t;
	guint i;

	types_of[0] = LRG_TYPE_SHAFT_COMPONENT;
	types_of[1] = LRG_TYPE_GEARBOX_COMPONENT;
	types_of[2] = LRG_TYPE_MOTOR_COMPONENT;
	for (t = 0; t < 3; t++)
	{
		g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, types_of[t]);

		for (i = 0; i < all->len; i++)
		{
			gpointer         component = g_ptr_array_index (all, i);
			LrgEntity3D     *entity = lrg_component_get_entity (component);
			EditorPowerShaft shaft;

			memset (&shaft, 0, sizeof shaft);
			if (t == 0 ? !lrg_shaft_component_read (component, &shaft.now)
			           : t == 1 ? !lrg_gearbox_component_read (component, &shaft.now) : !lrg_motor_component_read_drive (component, &shaft.now))
				continue;
			shaft.kind = t == 0 ? "shaft" : t == 1 ? "gearbox" : LRG_IS_GENERATOR_COMPONENT (component) ? "generator" : "motor";
			shaft.name = g_strdup (entity != NULL ? lrg_entity3d_get_name (entity) : "");
			place_of (component, shaft.guid, sizeof shaft.guid, shaft.at);
			g_array_append_val (look->shafts, shaft);
		}
	}
}

/* ----- What is wrong ----- */

static const gchar *
end_guid (EditorPowerLook *look,
          const gchar     *loose)
{
	/* "Lamp: Missing" */
	const gchar *colon = strstr (loose, ": ");
	const gint   i = colon != NULL ? index_of (look, loose, colon - loose) : -1;
	guint        k;

	if (i >= 0)
		return PART (look, i)->guid;
	for (k = 0; colon != NULL && k < look->blocks->len; k++)
	{
		const EditorPowerBlock *block = &g_array_index (look->blocks, EditorPowerBlock, k);

		if (strncmp (block->name, loose, (gsize) (colon - loose)) == 0 && block->name[colon - loose] == '\0')
			return block->guid;
	}
	return NULL;
}

static void
judge_part (EditorPowerLook *look,
            guint            index,
            GPtrArray       *opened)
{
	const EditorPowerPart *part = PART (look, index);
	const LrgWiringKind    kind = part->is.kind;
	const gboolean         uses = kind == LRG_WIRING_KIND_LAMP || kind == LRG_WIRING_KIND_LOAD || kind == LRG_WIRING_KIND_HEATER;
	gint                   up;
	guint                  steps = 0;

	if (kind == LRG_WIRING_KIND_CABLE)
	{
		const EditorPowerPart *guard = NULL;

		if (part->now.harm != 0)
			find_fault (look, EDITOR_POWER_ERROR, "burnt", part->guid, "%s did not last: too much current went through it", part->name);
		else if (part->most > 0.0 && part->now.amps > part->most)
			find_fault (look, EDITOR_POWER_ERROR, "too-thin", part->guid,
			            "%.1f A go through %s, whose %.3g mm² bear %.0f A: it gets hot, and burns in the end", part->now.amps, part->name,
			            part->is.area, part->most);
		/* towards the source, until something guards it */
		for (up = part->fed_by; up >= 0 && steps < look->parts->len; up = PART (look, up)->fed_by, steps++)
		{
			const EditorPowerPart *above = PART (look, up);

			if (above->is.kind == LRG_WIRING_KIND_FUSE || above->is.kind == LRG_WIRING_KIND_BREAKER)
			{
				guard = above;
				break;
			}
			if (above->is.kind == LRG_WIRING_KIND_SOURCE || above->is.kind == LRG_WIRING_KIND_BATTERY || above->is.kind == LRG_WIRING_KIND_TRANSFORMER)
			{
				find_fault (look, EDITOR_POWER_WARNING, "unguarded", part->guid,
				            "No breaker and no fuse is between %s and %s: a short would burn it", above->name, part->name);
				break;
			}
		}
		if (guard != NULL && part->most > 0.0 && guard->is.amps > part->most * 1.01)
			find_fault (look, EDITOR_POWER_WARNING, "guard-too-large", part->guid,
			            "%s lets %.0f A through for ever, and %s bears %.0f A", guard->name, guard->is.amps, part->name, part->most);
		return;
	}
	if (g_ptr_array_find_with_equal_func (opened, part->name, g_str_equal, NULL))
	{
		find_fault (look, EDITOR_POWER_ERROR, "opened", part->guid, "%s opened by itself: %s", part->name,
		            kind == LRG_WIRING_KIND_RESIDUAL ? "current goes another way than back" : "too much current, or a short");
		return;
	}
	if (!uses)
		return;
	if (part->now.broken)
		find_fault (look, EDITOR_POWER_ERROR, "broken", part->guid, "%s is broken: it had more volts than it is made for", part->name);
	else if (part->fed_by < 0)
		find_fault (look, EDITOR_POWER_WARNING, "unfed", part->guid, "Nothing leads to %s", part->name);
	else if (part->now.closed && part->now.volts > 0.02 * part->is.volts && part->now.volts < VOLTS_ENOUGH * part->is.volts)
		find_fault (look, EDITOR_POWER_WARNING, "few-volts", part->guid, "%s is made for %.0f V and has %.0f V: too much is lost on the way",
		            part->name, part->is.volts, part->now.volts);
	else if (part->now.volts > 1.1 * part->is.volts)
		find_fault (look, EDITOR_POWER_ERROR, "many-volts", part->guid, "%s is made for %.0f V and has %.0f V", part->name, part->is.volts,
		            part->now.volts);
}

static void
judge (EditorPowerLook      *look,
       LrgElectricComponent *electric,
       LrgWorld3D           *world,
       GPtrArray            *opened)
{
	gboolean feeds = FALSE;
	guint    i;

	if (electric == NULL)
	{
		g_autoptr(GPtrArray) parts = lrg_world3d_get_components_of_type (world, LRG_TYPE_ELECTRIC_PART_COMPONENT);
		g_autoptr(GPtrArray) logic = lrg_world3d_get_components_of_type (world, LRG_TYPE_CONTROL_PART_COMPONENT);

		if (parts->len + logic->len > 0)
			find_fault (look, EDITOR_POWER_ERROR, "no-electric", NULL,
			            "%u things need electricity, and the level has no electric3d that is switched on", parts->len + logic->len);
	}
	else
	{
		LrgWiring           *wiring = lrg_electric_component_get_wiring (electric);
		g_auto(GStrv)        loose = lrg_wiring_get_loose (wiring);
		g_auto(GStrv)        asked = lrg_control_net_get_loose (lrg_wiring_get_controls (wiring));
		g_autoptr(GPtrArray) sensors = lrg_world3d_get_components_of_type (world, LRG_TYPE_SENSOR_COMPONENT);

		for (i = 0; loose[i] != NULL; i++)
			find_fault (look, EDITOR_POWER_ERROR, "loose", end_guid (look, loose[i]), "Nothing has the name in \"%s\"", loose[i]);
		for (i = 0; asked[i] != NULL; i++)
			find_fault (look, EDITOR_POWER_ERROR, "loose", end_guid (look, asked[i]), "Nothing has the name in \"%s\"", asked[i]);
		for (i = 0; i < look->parts->len; i++)
		{
			judge_part (look, i, opened);
			feeds = feeds || PART (look, i)->is.kind == LRG_WIRING_KIND_SOURCE || PART (look, i)->is.kind == LRG_WIRING_KIND_BATTERY ||
			        PART (look, i)->is.kind == LRG_WIRING_KIND_MOTOR;
		}
		if (look->parts->len > 0 && !feeds)
			find_fault (look, EDITOR_POWER_ERROR, "no-source", NULL, "There is no source: no mains, no battery, no generator");
		for (i = 0; i < sensors->len; i++)
		{
			gdouble  value = 0.0;
			gboolean below = FALSE;
			gchar    guid[64] = "";

			g_object_get (g_ptr_array_index (sensors, i), "value", &value, "below", &below, NULL);
			place_of (g_ptr_array_index (sensors, i), guid, sizeof guid, NULL);
			if (value <= 0.0 && !below)
				find_fault (look, EDITOR_POWER_WARNING, "always-on", guid, "%s is always on: it is on from %g up",
				            lrg_entity3d_get_name (lrg_component_get_entity (g_ptr_array_index (sensors, i))), value);
		}
	}
	if (!look->has_machine)
	{
		g_autoptr(GPtrArray) motors = lrg_world3d_get_components_of_type (world, LRG_TYPE_MOTOR_COMPONENT);
		g_autoptr(GPtrArray) shafts = lrg_world3d_get_components_of_type (world, LRG_TYPE_SHAFT_COMPONENT);

		if (motors->len + shafts->len > 0)
			find_fault (look, EDITOR_POWER_ERROR, "no-machine", NULL,
			            "%u motors and shafts cannot turn: the level has no machine3d that is switched on", motors->len + shafts->len);
	}
}

EditorPowerLook *
editor_power_read (LrgWorld3D *world,
                   GPtrArray  *opened)
{
	LrgElectricComponent *electric = lrg_electric_component_find (world);
	EditorPowerLook      *look = g_new0 (EditorPowerLook, 1);

	look->names = g_hash_table_new (g_str_hash, g_str_equal);
	look->parts = new_array (sizeof (EditorPowerPart), part_clear);
	look->blocks = new_array (sizeof (EditorPowerBlock), block_clear);
	look->shafts = new_array (sizeof (EditorPowerShaft), shaft_clear);
	look->findings = new_array (sizeof (EditorPowerFinding), finding_clear);
	look->has_electric = electric != NULL;
	look->has_machine = lrg_machine_component_find (world) != NULL;
	if (electric != NULL)
	{
		read_parts (look, electric, world);
		read_blocks (look, electric, world);
	}
	if (look->has_machine)
		read_shafts (look, world);
	if (opened != NULL)
		judge (look, electric, world, opened);
	return look;
}

/* A block that has to ask others and names none; the world would only warn of it. */
static gboolean
asks_nobody (LrgComponentDesc *desc)
{
	const gchar *kind = editor_air_word (desc, "kind", "input");
	const gchar *inputs = editor_air_word (desc, "inputs", "");

	return g_strcmp0 (lrg_component_desc_get_type_name (desc), "control3d") == 0 && strcmp (kind, "input") != 0 && strcmp (kind, "blink") != 0
	       && strspn (inputs, " ,") == strlen (inputs);
}

/* Leaves nothing in a node but what has to do with electricity, and lights.  @data: a
 * GPtrArray of the nodes with blocks that ask nobody. */
static gboolean
strip_node (LrgNode  *node,
            gpointer  data)
{
	GPtrArray *components = lrg_node_get_components (node);
	guint      i;

	lrg_node_set_visual (node, NULL);
	lrg_node_set_physics (node, NULL);
	for (i = components->len; i-- > 0;)
	{
		const gchar *type = lrg_component_desc_get_type_name (g_ptr_array_index (components, i));

		if ((!editor_power_is_type (type) && g_strcmp0 (type, "light") != 0) || g_strcmp0 (type, "shock3d") == 0 || g_strcmp0 (type, "winch3d") == 0)
			lrg_node_remove_component_at (node, i);
		else if (asks_nobody (g_ptr_array_index (components, i)))
		{
			lrg_node_remove_component_at (node, i);
			g_ptr_array_add (data, g_object_ref (node));
		}
	}
	return TRUE;
}

static void
on_opened (LrgWiring   *wiring,
           guint        id,
           const gchar *name,
           gpointer     data)
{
	g_ptr_array_add (data, g_strdup (name));
}

static EditorPowerLook *
look_at (LrgEditor    *editor,
         const gchar  *project_dir,
         gdouble       seconds,
         GError      **error)
{
	g_autofree gchar      *dir = NULL;
	g_autoptr(LrgLevel)    level = editor_air_copy_level (editor, project_dir, &dir, error);
	g_autoptr(LrgWorld3D)  world = NULL;
	g_autoptr(GPtrArray)   idle = g_ptr_array_new_with_free_func (g_object_unref);
	g_autoptr(GPtrArray)   opened = g_ptr_array_new_with_free_func (g_free);
	LrgElectricComponent  *electric;
	EditorPowerLook       *look;
	guint                  steps;

	if (level == NULL)
		return NULL;
	if (lrg_level_get_root (level) != NULL)
		lrg_node_foreach (lrg_level_get_root (level), strip_node, idle);
	world = lrg_world3d_new ();
	if (!lrg_level_instantiate_3d_with_base_dir (level, world, NULL, dir, error))
		return NULL;
	electric = lrg_electric_component_find (world);
	if (electric != NULL)
		g_signal_connect (lrg_electric_component_get_wiring (electric), "opened", G_CALLBACK (on_opened), opened);
	for (steps = (guint) MAX (ceil (seconds * 60.0), 2.0); steps > 0; steps--)
		lrg_world3d_step (world, 1.0f / 60.0f);
	look = editor_power_read (world, opened);
	look->seconds = seconds;
	for (steps = 0; steps < idle->len; steps++)
		find_fault (look, EDITOR_POWER_WARNING, "no-inputs", lrg_node_get_guid (g_ptr_array_index (idle, steps)),
		            "%s asks nobody: name its inputs", lrg_node_get_name (g_ptr_array_index (idle, steps)));
	g_array_sort (look->findings, worst_first);
	if (electric != NULL)
		g_signal_handlers_disconnect_by_data (lrg_electric_component_get_wiring (electric), opened);
	return look;
}

EditorPowerLook *
editor_power_look (LrgEditor    *editor,
                   const gchar  *project_dir,
                   gdouble       seconds,
                   GError      **error)
{
	EditorPowerLook *look;
	SubstanceNotes   notes;

	/* the panel does this by itself: whose materials count is not for it to say */
	_lrg_substance_library_keep_notes (&notes);
	look = look_at (editor, project_dir, seconds, error);
	_lrg_substance_library_return_notes (&notes);
	return look;
}

const EditorPowerPart *
editor_power_look_find (EditorPowerLook *look,
                        const gchar     *guid)
{
	guint i;

	for (i = 0; guid != NULL && *guid != '\0' && i < look->parts->len; i++)
		if (strcmp (PART (look, i)->guid, guid) == 0)
			return PART (look, i);
	return NULL;
}
