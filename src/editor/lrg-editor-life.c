/* lrg-editor-life.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "lrg-editor-life-private.h"
#include "../electric/lrg-electric-part.h"
#include "../level/lrg-level.h"
#include "../level/lrg-level-instantiate.h"
#include "../level/lrg-node-visual.h"
#include "../substance/lrg-climate.h"
#include "../substance/lrg-substance-private.h"
#include "../life/lrg-creature-component.h"
#include "../life/lrg-life-component.h"
#include "../life/lrg-life-private.h"
#include "../life/lrg-place-component.h"
#include "../life/lrg-region-component.h"
#include "../life/lrg-routine.h"
#include "../world3d/lrg-entity3d.h"

/* ==========================================================================
 * Things to add
 * ========================================================================== */

#define GREEN { 0.33f, 0.52f, 0.25f, 1.0f }
#define BLUE  { 0.25f, 0.45f, 0.62f, 1.0f }
#define WOOD  { 0.55f, 0.40f, 0.26f, 1.0f }
#define LINEN { 0.86f, 0.84f, 0.78f, 1.0f }

/* An animal is what its prefab in data/creatures/bodies is.  Discs are what lies on the
 * ground: they stand out of it far enough to be seen and to be stepped over. */
static const EditorLifeItem items[] = {
	{ "life", "Life (whole level)", "Life", "What creatures are part of: time, weather and scents. life3d", 0.0f,
	  "life3d:", { 0 }, { 0 } },
	{ "life-region", "Region of Animals", "Region", "Animals that are counted far away and there when somebody comes. region3d", 0.0f,
	  "region3d:radius=500;animals=deer: 20", { 0 }, { 0 } },
	{ NULL, NULL, NULL, NULL, 0.0f, NULL, { 0 }, { 0 } },
	{ "life-person", "Person", "Person", "Somebody with needs and a day to spend", 0.0f, "creature3d:species=person|person3d:", { 0 }, { 0 } },
	{ "life-deer", "Deer", "Deer", "Grazes, and runs from wolves and people", 0.0f,
	  "creature3d:species=deer;facing=90|gait3d:|person3d:person-path=deer;wait=FALSE;body-mass=60", { 0 }, { 0 } },
	{ "life-wolf", "Wolf", "Wolf", "Hunts deer by its nose", 0.0f,
	  "creature3d:species=wolf;facing=90|gait3d:|person3d:person-path=wolf;wait=FALSE;body-mass=40", { 0 }, { 0 } },
	{ "life-dog", "Dog", "Dog", "Belongs to somebody, and barks", 0.0f,
	  "creature3d:species=dog;facing=90|gait3d:|person3d:person-path=dog;wait=FALSE;body-mass=25", { 0 }, { 0 } },
	{ NULL, NULL, NULL, NULL, 0.0f, NULL, { 0 }, { 0 } },
	{ "life-grass", "Grass to Graze", "Grass", "Food of deer and cows that grows again", 0.01f,
	  "place3d:kind=grass;radius=10;seats=0;amount=100;most=100;grows=5", { 10.0f, -1.0f, 0.02f }, GREEN },
	{ "life-water", "Water to Drink", "Pond", "Where everybody drinks", 0.02f, "place3d:kind=water;radius=3;seats=0", { 3.0f, -1.0f, 0.04f }, BLUE },
	{ "life-food", "Food for People", "Table", "What a person eats, for one at a time", 0.4f, "place3d:kind=food;radius=1.2;seats=4", { 1.4f, 0.8f, 0.8f }, WOOD },
	{ "life-bed", "Bed", "Bed", "Where one of them sleeps", 0.25f, "place3d:kind=bed;radius=1;seats=1", { 0.9f, 0.5f, 2.0f }, LINEN },
	{ "life-work", "Workplace", "Workplace", "Where a routine sends somebody to work", 0.45f, "place3d:kind=work;radius=1.2;seats=1", { 1.2f, 0.9f, 0.6f }, WOOD },
	{ "life-shelter", "Shelter", "Shelter", "Where they go in rain and cold: put it under a roof", 0.0f, "place3d:kind=shelter;radius=3;seats=0", { 0 }, { 0 } },
	{ "life-door", "Door", "Door", "Opens for people who want through", 1.05f, "door3d:", { 0.9f, 2.1f, 0.05f }, WOOD }
};

const EditorLifeItem *
editor_life_items (guint *out_n)
{
	*out_n = G_N_ELEMENTS (items);
	return items;
}

static const EditorLifeItem *
item_of (const gchar *id)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (items); i++)
		if (items[i].id != NULL && g_strcmp0 (items[i].id, id) == 0)
			return &items[i];
	return NULL;
}

gboolean
editor_life_has_item (const gchar *id)
{
	return item_of (id) != NULL;
}

static gboolean
find_life (LrgNode  *node,
           gpointer  data)
{
	LrgNode **found = data;

	if (lrg_node_find_component (node, "life3d") != NULL)
		*found = node;
	return *found == NULL;
}

LrgNode *
editor_life_find_node (LrgEditor *editor,
                       guint     *out_component)
{
	LrgLevel *level = lrg_editor_get_level (editor);
	LrgNode  *found = NULL;
	guint     i;

	if (level != NULL && lrg_level_get_root (level) != NULL)
		lrg_node_foreach (lrg_level_get_root (level), find_life, &found);
	for (i = 0; found != NULL && out_component != NULL && i < lrg_node_get_components (found)->len; i++)
		if (g_strcmp0 (lrg_component_desc_get_type_name (g_ptr_array_index (lrg_node_get_components (found), i)), "life3d") == 0)
		{
			*out_component = i;
			break;
		}
	return found;
}

static LrgNode *
make_node (const EditorLifeItem *item)
{
	LrgNode *node = editor_air_make_node (item->name, item->parts, item->box, item->color);

	/* the table cannot hold it: a semicolon ends a value there */
	if (strcmp (item->id, "life") == 0)
	{
		g_auto(GValue) bodies = G_VALUE_INIT;

		g_value_init (&bodies, G_TYPE_STRING);
		g_value_set_static_string (&bodies, "deer; wolf; dog");
		lrg_component_desc_set_value (lrg_node_find_component (node, "life3d"), "bodies", &bodies);
	}
	return node;
}

LrgNode *
editor_life_create (LrgEditor    *editor,
                    const gchar  *id,
                    const gfloat *at,
                    LrgNode      *parent)
{
	const EditorLifeItem *item = item_of (id);
	g_autoptr(LrgNode)    node = NULL;

	if (item == NULL || lrg_editor_get_level (editor) == NULL)
		return NULL;
	lrg_editor_begin_group (editor, "Add to the Living World");
	/* a door opens for anybody only where somebody lives */
	if (strcmp (id, "life") != 0 && editor_life_find_node (editor, NULL) == NULL)
	{
		g_autoptr(LrgNode) whole = make_node (&items[0]);

		lrg_editor_insert_node (editor, whole, NULL, -1);
	}
	node = make_node (item);
	lrg_node_set_location_xyz (node, at[0], at[1] + (parent == NULL ? item->height : 0.0f), at[2]);
	lrg_editor_insert_node (editor, node, parent, -1);
	lrg_editor_end_group (editor);
	return node;         /* the level holds it */
}

/* ==========================================================================
 * Properties
 * ========================================================================== */

static const gchar *const types[] = { "life3d", "creature3d", "place3d", "region3d", "door3d", "gait3d", "fighter3d", NULL };

gboolean
editor_life_is_type (const gchar *type)
{
	return type != NULL && g_strv_contains (types, type);
}

/* @climates is known to editor_air_field_hint () */
static const EditorAirField fields[] = {
	{ "life3d", "date", "First day", "Time", NULL },
	{ "life3d", "hour", "Begins at (h)", "Time", "range:0,23.99,0.25" },
	{ "life3d", "day-length", "A day takes (s)", "Time", "range:1,8640000,60" },
	{ "life3d", "climate", "Climate", "Weather", "@climates" },
	{ "life3d", "wind", "Wind along x and z (m/s)", "Weather", NULL },
	{ "life3d", "changing", "Weather changes", "Weather", NULL },
	{ "life3d", "seed", "What chance goes by", "Life", NULL },
	{ "life3d", "species", "Files of species", "Life", NULL },
	{ "life3d", "bodies", "Bodies of bred animals", "Life", NULL },
	{ "life3d", "eyes", "Players, empty for the camera", "Life", NULL },
	{ "life3d", "deterministic", "Same on every machine", "Life", NULL },
	{ "life3d", "animals-near", "Animals are there within (m)", "Regions", "range:0,100000,10" },
	{ "life3d", "animals-far", "and only counted beyond (m)", "Regions", "range:1,1000000,10" },
	{ "life3d", "animals-most", "At most", "Regions", NULL },
	{ "life3d", "hunted-share", "Hunters eat of the counted", "Regions", "range:0,1,0.05" },
	{ "creature3d", "species", "Species", "Creature", NULL },
	{ "creature3d", "species-path", "or its file", "Creature", NULL },
	{ "creature3d", "routine", "Routine", "Creature", NULL },
	{ "creature3d", "routine-path", "or its file", "Creature", NULL },
	{ "creature3d", "guided", "The game moves it", "Creature", NULL },
	{ "creature3d", "lift", "Origin over its feet (m)", "Creature", "range:-100,100,0.05" },
	{ "creature3d", "facing", "Model is turned by (°)", "Creature", "range:-360,360,15" },
	{ "creature3d", "turns", "Turns to where it looks", "Creature", NULL },
	{ "place3d", "kind", "What it is for", "Place", NULL },
	{ "place3d", "radius", "Radius (m)", "Place", "range:0.01,10000,0.1" },
	{ "place3d", "seats", "For how many, 0 for any", "Place", NULL },
	{ "place3d", "owner", "Only for", "Place", NULL },
	{ "place3d", "turns-on", "Switches on while used", "Place", NULL },
	{ "place3d", "amount", "Holds (kg), -1 without end", "Food", NULL },
	{ "place3d", "most", "At most (kg)", "Food", NULL },
	{ "place3d", "grows", "Grows a day (kg)", "Food", NULL },
	{ "region3d", "radius", "Radius (m)", "Region", "range:1,1000000,10" },
	{ "region3d", "animals", "Animals (deer: 40; wolf: 4)", "Region", NULL },
	{ "region3d", "named", "With a name (Bambi: deer)", "Region", NULL },
	{ "region3d", "food", "What grows there", "Food", NULL },
	{ "region3d", "amount", "There is (kg), -1 for the most", "Food", NULL },
	{ "region3d", "most", "At most (kg), 0 for a meadow", "Food", NULL },
	{ "region3d", "grows", "Grows a day (kg), -1 for a meadow", "Food", NULL },
	{ "door3d", "turn", "Turns by (°)", "Door", "range:-360,360,5" },
	{ "door3d", "slide-x", "Slides along x (m)", "Door", "range:-100,100,0.05" },
	{ "door3d", "slide-y", "Slides along y (m)", "Door", "range:-100,100,0.05" },
	{ "door3d", "slide-z", "Slides along z (m)", "Door", "range:-100,100,0.05" },
	{ "door3d", "width", "Width (m)", "Door", "range:0.1,100,0.05" },
	{ "door3d", "seconds", "Takes to open (s)", "Door", "range:0,1000,0.1" },
	{ "door3d", "stays", "Stays open (s), 0 for ever", "Door", "range:0,1000000,0.5" },
	{ "door3d", "reach", "Opens from (m)", "Door", "range:0,100,0.1" },
	{ "door3d", "locked", "Locked", "Door", NULL },
	{ "door3d", "opens-for", "Opens for", "Door", NULL },
	{ "gait3d", "posture", "While it stands", "Gait", NULL },
	{ "gait3d", "limp-front-left", "Limps, front left", "Gait", "range:0,1,0.05" },
	{ "gait3d", "limp-front-right", "Limps, front right", "Gait", "range:0,1,0.05" },
	{ "gait3d", "limp-back-left", "Limps, back left", "Gait", "range:0,1,0.05" },
	{ "gait3d", "limp-back-right", "Limps, back right", "Gait", "range:0,1,0.05" },
	{ "gait3d", "falls", "Falls when it dies", "Gait", NULL },
	{ "gait3d", "ground-mask", "Layers it stands on", "Gait", NULL },
	{ "fighter3d", "team", "Team", "Fighter", NULL },
	{ "fighter3d", "foes", "Fights also (wolf, player)", "Fighter", NULL },
	{ "fighter3d", "reaction", "Acts after (s)", "Fighter", "range:0,10,0.05" },
	{ "fighter3d", "courage", "Courage", "Fighter", "range:0,1,0.05" },
	{ "fighter3d", "patience", "Searches for (s)", "Fighter", "range:0,36000,1" },
	{ "fighter3d", "range", "Shoots up to (m)", "Fighter", "range:0,5000,10" }
};

const EditorAirField *
editor_life_field (const gchar *type,
                   const gchar *property)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		if (g_strcmp0 (fields[i].type, type) == 0 && g_strcmp0 (fields[i].property, property) == 0)
			return &fields[i];
	return NULL;
}

static const EditorAirPreset presets[] = {
	{ "life3d", "Summer morning", "date=2026-06-15;hour=6;climate=country;wind=2 0" },
	{ "life3d", "Autumn storm", "date=2026-10-28;hour=15;climate=country;wind=11 4;changing=TRUE" },
	{ "life3d", "Winter night", "date=2026-01-15;hour=22;climate=country;wind=3 1" },
	{ "life3d", "A day in 20 minutes", "day-length=1200" },
	{ "life3d", "A day in 2 hours", "day-length=7200" },
	{ "life3d", "A day takes a day", "day-length=86400" },
	{ "creature3d", "Deer", "species=deer;facing=90" },
	{ "creature3d", "Wolf", "species=wolf;facing=90" },
	{ "creature3d", "Dog", "species=dog;facing=90" },
	{ "creature3d", "Cow", "species=cow" },
	{ "creature3d", "Person", "species=person;facing=0" },
	{ "creature3d", "Worker", "species=person;routine=worker;facing=0" },
	{ "creature3d", "Baker", "species=person;routine=baker;facing=0" },
	{ "creature3d", "Farmer", "species=person;routine=farmer;facing=0" },
	{ "creature3d", "Night guard", "species=person;routine=night-guard;facing=0" },
	{ "place3d", "Meadow", "kind=grass;radius=20;seats=0;amount=400;most=400;grows=20" },
	{ "place3d", "Pond", "kind=water;radius=5;seats=0;amount=-1" },
	{ "place3d", "Trough", "kind=water;radius=1.5;seats=4;amount=200;most=200;grows=0" },
	{ "place3d", "Dinner table", "kind=food;radius=1.2;seats=4;amount=-1" },
	{ "place3d", "Bed", "kind=bed;radius=1;seats=1;amount=-1" },
	{ "place3d", "Workplace", "kind=work;radius=1.2;seats=1;amount=-1" },
	{ "place3d", "Under a roof", "kind=shelter;radius=3;seats=0;amount=-1" },
	{ "region3d", "Meadow with deer", "radius=500;food=grass;animals=deer: 20" },
	{ "region3d", "Pasture with cows", "radius=300;food=grass;animals=cow: 15" },
	{ "door3d", "Front door", "turn=90;slide-x=0;slide-y=0;slide-z=0;width=0.9;opens-for=person" },
	{ "door3d", "Sliding door", "turn=0;slide-x=0.95;slide-y=0;slide-z=0;width=1;opens-for=*" },
	{ "door3d", "Gate", "turn=100;width=3;seconds=2;reach=3;opens-for=person" }
};

const EditorAirPreset *
editor_life_presets (const gchar *type,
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
 * A look
 * ========================================================================== */

static EditorLifeLook *
new_look (void)
{
	EditorLifeLook *look = g_new0 (EditorLifeLook, 1);

	look->creatures = g_array_new (FALSE, TRUE, sizeof (EditorLifeCreature));
	look->places = g_array_new (FALSE, TRUE, sizeof (EditorLifePlace));
	look->regions = g_array_new (FALSE, TRUE, sizeof (EditorLifeRegion));
	look->puffs = g_array_new (FALSE, TRUE, sizeof (EditorLifeScent));
	look->marks = g_array_new (FALSE, TRUE, sizeof (EditorLifeScent));
	look->findings = g_array_new (FALSE, TRUE, sizeof (EditorLifeFinding));
	look->texts = g_string_chunk_new (4096);
	look->blocks = g_ptr_array_new_with_free_func (g_free);
	return look;
}

void
editor_life_look_free (EditorLifeLook *look)
{
	g_array_unref (look->creatures);
	g_array_unref (look->places);
	g_array_unref (look->regions);
	g_array_unref (look->puffs);
	g_array_unref (look->marks);
	g_array_unref (look->findings);
	g_string_chunk_free (look->texts);
	g_ptr_array_unref (look->blocks);
	g_free (look);
}

static const gchar *
keep (EditorLifeLook *look,
      const gchar    *text)
{
	return text != NULL ? g_string_chunk_insert_const (look->texts, text) : NULL;
}

static gpointer
block (EditorLifeLook *look,
       gsize           size)
{
	gpointer all = size > 0 ? g_malloc0 (size) : NULL;

	if (all != NULL)
		g_ptr_array_add (look->blocks, all);
	return all;
}

static void G_GNUC_PRINTF (5, 6)
find_fault (EditorLifeLook   *look,
            EditorLifeWeight  weight,
            const gchar      *kind,
            const gchar      *guid,
            const gchar      *format,
            ...)
{
	EditorLifeFinding finding;
	g_autofree gchar *text = NULL;
	va_list           args;

	va_start (args, format);
	text = g_strdup_vprintf (format, args);
	va_end (args);
	finding.weight = weight;
	finding.kind = kind;
	finding.guid = keep (look, guid != NULL ? guid : "");
	finding.text = keep (look, text);
	g_array_append_val (look->findings, finding);
}

static gint
worst_first (gconstpointer a,
             gconstpointer b)
{
	return (gint) ((const EditorLifeFinding *) b)->weight - (gint) ((const EditorLifeFinding *) a)->weight;
}

static const gchar *
guid_of (LrgComponent *component)
{
	LrgEntity3D *entity = lrg_component_get_entity (component);
	const gchar *guid = entity != NULL ? lrg_entity3d_get_guid (entity) : NULL;

	return guid != NULL ? guid : "";
}

/* Its name, or its kind and number: "deer 12". */
static const gchar *
name_of (EditorLifeLook *look,
         LrgLife        *life,
         guint           id)
{
	const Creature   *c = _lrg_life_find_creature (life, id);
	g_autofree gchar *name = NULL;

	if (c == NULL)
		return NULL;
	if (c->name != NULL)
		return keep (look, c->name);
	name = g_strdup_printf ("%s %u", lrg_species_get_name (g_array_index (life->species, Kind, c->species).species), id);
	return keep (look, name);
}

static const gchar *
place_name (EditorLifeLook *look,
            LrgLife        *life,
            guint           id)
{
	LrgLifePlace place;

	return id != 0 && lrg_life_get_place (life, id, &place) ? keep (look, place.name != NULL ? place.name : place.kind) : NULL;
}

static void
read_creature (EditorLifeLook *look,
               LrgLife        *life,
               guint           id,
               const gchar    *guid)
{
	const Creature    *c = _lrg_life_find_creature (life, id);
	EditorLifeCreature is;
	LrgLifePercept     percepts[LIFE_PERCEPTS];
	LrgLifeMemory      memories[LIFE_MEMORIES];
	LrgLifeTie         ties[LIFE_TIES];
	g_autofree gchar  *why = lrg_life_explain (life, id);
	const gdouble     *numbers;
	guint              i;

	memset (&is, 0, sizeof is);
	if (c == NULL || !lrg_life_read (life, id, &is.now))
		return;
	numbers = LIFE_NUMBERS (life, c);
	is.id = id;
	is.guid = keep (look, guid != NULL ? guid : "");
	is.name = name_of (look, life, id);
	is.why = keep (look, why);
	is.now.species = keep (look, is.now.species);
	is.now.name = keep (look, is.now.name);
	is.now.routine = keep (look, is.now.routine);
	is.now.task = keep (look, is.now.task);
	is.place = place_name (look, life, is.now.place);
	is.leader = is.now.herd != 0 && is.now.herd != id ? name_of (look, life, is.now.herd) : NULL;
	is.sight = numbers[SPECIES_SIGHT];
	is.field = numbers[SPECIES_FIELD];
	is.height = numbers[SPECIES_HEIGHT];
	is.length = numbers[SPECIES_LENGTH];
	memcpy (is.home, c->home, sizeof is.home);
	is.n_percepts = lrg_life_get_percepts (life, id, percepts, G_N_ELEMENTS (percepts));
	is.percepts = block (look, is.n_percepts * sizeof *is.percepts);
	for (i = 0; i < is.n_percepts; i++)
	{
		is.percepts[i].is = percepts[i];
		is.percepts[i].is.kind = keep (look, percepts[i].kind);
		is.percepts[i].name = name_of (look, life, percepts[i].who);
		if (is.percepts[i].name == NULL)
			is.percepts[i].name = is.percepts[i].is.kind;
	}
	is.n_memories = lrg_life_get_memories (life, id, memories, G_N_ELEMENTS (memories));
	is.memories = block (look, is.n_memories * sizeof *is.memories);
	for (i = 0; i < is.n_memories; i++)
	{
		is.memories[i].is = memories[i];
		is.memories[i].is.kind = keep (look, memories[i].kind);
		is.memories[i].name = name_of (look, life, memories[i].who);
		is.memories[i].place = place_name (look, life, memories[i].place);
	}
	is.n_ties = lrg_life_get_ties (life, id, ties, G_N_ELEMENTS (ties));
	is.ties = block (look, is.n_ties * sizeof *is.ties);
	for (i = 0; i < is.n_ties; i++)
	{
		is.ties[i].name = name_of (look, life, ties[i].who);
		if (is.ties[i].name == NULL)
			is.ties[i].name = "somebody gone";
		is.ties[i].opinion = ties[i].opinion;
	}
	g_array_append_val (look->creatures, is);
}

static void
read_places (EditorLifeLook *look,
             LrgLife        *life,
             LrgWorld3D     *world)
{
	g_autoptr(GArray)     ids = lrg_life_list_places (life);
	g_autoptr(GPtrArray)  all = lrg_world3d_get_components_of_type (world, LRG_TYPE_PLACE_COMPONENT);
	g_autoptr(GHashTable) guids = g_hash_table_new (NULL, NULL);
	guint                 i;

	for (i = 0; i < all->len; i++)
		g_hash_table_insert (guids, GUINT_TO_POINTER (lrg_place_component_get_id (g_ptr_array_index (all, i))), (gpointer) guid_of (g_ptr_array_index (all, i)));
	for (i = 0; i < ids->len; i++)
	{
		const guint     id = g_array_index (ids, guint, i);
		const gchar    *guid = g_hash_table_lookup (guids, GUINT_TO_POINTER (id));
		EditorLifePlace place;

		memset (&place, 0, sizeof place);
		if (!lrg_life_get_place (life, id, &place.is))
			continue;
		place.id = id;
		place.is.kind = keep (look, place.is.kind);
		place.is.name = keep (look, place.is.name);
		place.is.owner = keep (look, place.is.owner);
		place.name = place.is.name != NULL ? place.is.name : place.is.kind;
		place.guid = keep (look, guid != NULL ? guid : "");
		place.users = lrg_life_count_users (life, id);
		g_array_append_val (look->places, place);
	}
}

static void
read_regions (EditorLifeLook *look,
              LrgEcology     *land,
              LrgLife        *life,
              LrgWorld3D     *world)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_REGION_COMPONENT);
	guint                i;
	guint                k;

	for (i = 0; land != NULL && i < lrg_ecology_get_n_regions (land); i++)
	{
		EditorLifeRegion region;

		memset (&region, 0, sizeof region);
		region.guid = "";
		if (!lrg_ecology_read_region (land, i, &region.is))
			continue;
		for (k = 0; k < all->len; k++)
			if (g_strcmp0 (lrg_region_component_get_region (g_ptr_array_index (all, k)), region.is.name) == 0)
				region.guid = keep (look, guid_of (g_ptr_array_index (all, k)));
		region.near_by = lrg_ecology_is_near (land, region.is.name);
		region.herds = block (look, life->species->len * sizeof *region.herds);
		for (k = 0; k < life->species->len; k++)
		{
			const gchar *species = lrg_species_get_name (g_array_index (life->species, Kind, k).species);
			const guint  n = lrg_ecology_count (land, region.is.name, species);

			if (n == 0)
				continue;
			region.herds[region.n_herds].species = keep (look, species);
			region.herds[region.n_herds].n = n;
			region.herds[region.n_herds++].fed = lrg_ecology_get_fed (land, region.is.name, species);
		}
		region.is.name = keep (look, region.is.name);
		region.is.food = keep (look, region.is.food);
		g_array_append_val (look->regions, region);
	}
}

static const gchar *
kind_name (EditorLifeLook *look,
           LrgLife        *life,
           guint           kind)
{
	return kind >= 1 && kind <= life->kinds->len ? keep (look, g_ptr_array_index (life->kinds, kind - 1u)) : "";
}

static void
read_scents (EditorLifeLook *look,
             LrgLife        *life)
{
	LrgScentField *scent = lrg_life_get_scent (life);
	guint          n_puffs;
	guint          n_marks;
	guint          i;
	guint          k;

	lrg_scent_field_get_counts (scent, &n_puffs, &n_marks);
	for (i = 0; i < n_puffs + n_marks; i++)
	{
		const gboolean  air = i < n_puffs;
		EditorLifeScent one;
		guint           kind = 0;
		gdouble         at[3] = { 0.0, 0.0, 0.0 };
		gdouble         width = 0.0;
		gdouble         strength = 0.0;

		if (air ? !lrg_scent_field_get_puff (scent, i, &kind, at, &width, &strength)
		        : !lrg_scent_field_get_mark (scent, i - n_puffs, &kind, NULL, at, &strength))
			continue;
		one.kind = kind_name (look, life, kind);
		for (k = 0; k < 3; k++)
			one.at[k] = (gfloat) at[k];
		one.width = (gfloat) width;
		one.strength = (gfloat) strength;
		g_array_append_val (air ? look->puffs : look->marks, one);
	}
}

EditorLifeLook *
editor_life_read (LrgWorld3D *world)
{
	static const gdouble  middle[3] = { 0.0, 0.0, 0.0 };
	LrgLifeComponent     *whole = lrg_life_component_find (world);
	EditorLifeLook       *look = new_look ();
	g_autoptr(GPtrArray)  all = lrg_world3d_get_components_of_type (world, LRG_TYPE_CREATURE_COMPONENT);
	g_autoptr(GHashTable) guids = g_hash_table_new (NULL, NULL);
	g_autoptr(GArray)     ids = NULL;
	LrgLife              *life;
	LrgWorldClock        *clock;
	guint                 i;

	look->has_life = whole != NULL;
	if (whole == NULL)
		return look;
	life = lrg_life_component_get_life (whole);
	clock = lrg_life_component_get_clock (whole);
	lrg_world_clock_get_date (clock, &look->year, &look->month, &look->day);
	look->hours = lrg_world_clock_get_hours (clock);
	look->weekday = lrg_world_clock_get_weekday (clock);
	look->day_length = lrg_world_clock_get_day_length (clock);
	look->paused = lrg_world_clock_get_paused (clock);
	lrg_outdoors_sample (lrg_life_get_outdoors (life), middle, 1.5, &look->weather);
	for (i = 0; i < all->len; i++)
		if (lrg_creature_component_get_life (g_ptr_array_index (all, i)) == life)
			g_hash_table_insert (guids, GUINT_TO_POINTER (lrg_creature_component_get_id (g_ptr_array_index (all, i))),
			                     (gpointer) guid_of (g_ptr_array_index (all, i)));
	ids = lrg_life_list (life);
	for (i = 0; i < ids->len; i++)
		read_creature (look, life, g_array_index (ids, guint, i), g_hash_table_lookup (guids, GUINT_TO_POINTER (g_array_index (ids, guint, i))));
	read_places (look, life, world);
	read_regions (look, lrg_life_component_get_ecology (whole), life, world);
	read_scents (look, life);
	return look;
}

const EditorLifeCreature *
editor_life_look_find (EditorLifeLook *look,
                       const gchar    *ref)
{
	guint64 id = 0;
	guint   i;

	if (look == NULL || ref == NULL || *ref == '\0')
		return NULL;
	if (*ref == '#')
		(void) g_ascii_string_to_unsigned (ref + 1, 10, 1, G_MAXUINT32, &id, NULL);
	for (i = 0; i < look->creatures->len; i++)
	{
		const EditorLifeCreature *c = &g_array_index (look->creatures, EditorLifeCreature, i);

		if (id != 0 ? c->id == id : strcmp (c->name, ref) == 0 || strcmp (c->guid, ref) == 0)
			return c;
	}
	return NULL;
}

/* ==========================================================================
 * What is wrong
 * ========================================================================== */

typedef struct
{
	EditorLifeLook *look;
	const gchar    *dir;         /* of the level */
	const gchar    *project;     /* nullable */
	LrgLife        *known;       /* has the species that files of the level bring */
	gdouble         hour;
} Strip;

/* Where a file of a component is, as the level looks for it; NULL for nowhere. */
static gchar *
find_file (Strip       *strip,
           const gchar *ref)
{
	const gchar *folders[3] = { strip->dir, strip->project, "." };
	guint        i;

	if (g_path_is_absolute (ref))
		return g_file_test (ref, G_FILE_TEST_IS_REGULAR) ? g_strdup (ref) : NULL;
	for (i = 0; i < G_N_ELEMENTS (folders); i++)
	{
		gchar *path = folders[i] != NULL ? g_build_filename (folders[i], ref, NULL) : NULL;

		if (path != NULL && g_file_test (path, G_FILE_TEST_IS_REGULAR))
			return path;
		g_free (path);
	}
	return NULL;
}

static void
forget_value (LrgComponentDesc *desc,
              const gchar      *property)
{
	(void) lrg_component_desc_remove (desc, property);
}

static LrgSpecies *
load_species (Strip        *strip,
              const gchar  *name,
              const gchar  *file,
              GError      **error)
{
	g_autofree gchar *path = NULL;

	if (file == NULL || *file == '\0')
	{
		LrgSpecies *had = name != NULL ? lrg_life_get_species (strip->known, name) : NULL;

		return had != NULL ? g_object_ref (had) : lrg_species_new_named (name != NULL ? name : "", error);
	}
	path = find_file (strip, file);
	if (path == NULL)
	{
		g_set_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT, "there is no file \"%s\"", file);
		return NULL;
	}
	return lrg_species_new_from_file (path, error);
}

/* A creature that says wrongly what it is or does: it is told, and taken out of the
 * copy, where it would only be warned of again and again. */
static gboolean
check_creature (Strip            *strip,
                LrgNode          *node,
                LrgComponentDesc *desc)
{
	const gchar          *name = editor_air_word (desc, "species", NULL);
	const gchar          *file = editor_air_word (desc, "species-path", NULL);
	const gchar          *routine = editor_air_word (desc, "routine", NULL);
	const gchar          *day = editor_air_word (desc, "routine-path", NULL);
	g_autoptr(LrgSpecies) species = NULL;
	g_autoptr(LrgRoutine) does = NULL;
	g_autoptr(GError)     error = NULL;

	if ((name == NULL || *name == '\0') && (file == NULL || *file == '\0'))
	{
		find_fault (strip->look, EDITOR_LIFE_ERROR, "no-species", lrg_node_get_guid (node), "%s does not say what it is: name its species", lrg_node_get_name (node));
		return FALSE;
	}
	species = load_species (strip, name, file, &error);
	if (species == NULL)
	{
		find_fault (strip->look, EDITOR_LIFE_ERROR, "no-species", lrg_node_get_guid (node), "%s: %s", lrg_node_get_name (node), error->message);
		return FALSE;
	}
	if (day != NULL && *day != '\0')
	{
		g_autofree gchar *path = find_file (strip, day);

		if (path != NULL)
			does = lrg_routine_new_from_file (path, &error);
		else
			g_set_error (&error, G_FILE_ERROR, G_FILE_ERROR_NOENT, "there is no file \"%s\"", day);
	}
	else if (routine != NULL && *routine != '\0')
		does = lrg_routine_new_named (routine, &error);
	if (error != NULL)
	{
		find_fault (strip->look, EDITOR_LIFE_ERROR, "no-routine", lrg_node_get_guid (node), "%s has no routine: %s", lrg_node_get_name (node), error->message);
		forget_value (desc, "routine");
		forget_value (desc, "routine-path");
	}
	return TRUE;
}

static void
check_whole (Strip            *strip,
             LrgNode          *node,
             LrgComponentDesc *desc)
{
	static const gchar *const plain[] = { "bodies", "eyes" };
	const gchar              *date = editor_air_word (desc, "date", "2026-06-15");
	const gchar              *wind = editor_air_word (desc, "wind", "");
	const gchar              *climate = editor_air_word (desc, "climate", "country");
	g_auto(GStrv)             files = g_strsplit (editor_air_word (desc, "species", ""), ";", -1);
	g_autoptr(LrgWorldClock)  clock = lrg_world_clock_new ();
	g_autoptr(GString)        good = g_string_new (NULL);
	const gchar *const       *climates = lrg_climate_list_names ();
	gchar                    *end = NULL;
	gdouble                   x;
	gdouble                   z;
	guint                     year = 0;
	guint                     month = 0;
	guint                     day = 0;
	guint                     i;
	g_auto(GValue)            value = G_VALUE_INIT;

	/* no animal needs its body for this, and nobody looks */
	for (i = 0; i < G_N_ELEMENTS (plain); i++)
		forget_value (desc, plain[i]);
	if (sscanf (date, "%4u-%2u-%2u", &year, &month, &day) != 3 || !lrg_world_clock_set_date (clock, year, month, day, 0.0))
	{
		find_fault (strip->look, EDITOR_LIFE_ERROR, "no-date", lrg_node_get_guid (node), "\"%s\" is no day: write it as 2026-06-15", date);
		forget_value (desc, "date");
	}
	x = g_ascii_strtod (wind, &end);
	z = g_ascii_strtod (end, NULL);
	if (!(fabs (x) <= 100.0) || !(fabs (z) <= 100.0))
	{
		find_fault (strip->look, EDITOR_LIFE_ERROR, "no-wind", lrg_node_get_guid (node), "\"%s\" is no wind: write it as 3 -1, in metres a second along x and z", wind);
		forget_value (desc, "wind");
	}
	if (!g_strv_contains (climates, climate))
	{
		find_fault (strip->look, EDITOR_LIFE_ERROR, "no-climate", lrg_node_get_guid (node), "There is no climate \"%s\"", climate);
		forget_value (desc, "climate");
	}
	for (i = 0; files[i] != NULL; i++)
	{
		g_autoptr(GError)     error = NULL;
		g_autoptr(LrgSpecies) species = NULL;
		g_autofree gchar     *path = NULL;

		if (*g_strstrip (files[i]) == '\0')
			continue;
		species = load_species (strip, NULL, files[i], &error);
		if (species == NULL)
		{
			find_fault (strip->look, EDITOR_LIFE_ERROR, "no-species", lrg_node_get_guid (node), "%s", error->message);
			continue;
		}
		(void) lrg_life_add_species (strip->known, species, NULL);
		path = find_file (strip, files[i]);
		g_string_append_printf (good, "%s%s", good->len > 0 ? ";" : "", path);
	}
	g_value_init (&value, G_TYPE_STRING);
	g_value_set_string (&value, good->str);
	lrg_component_desc_set_value (desc, "species", &value);
	if (strip->hour >= 0.0)
	{
		g_auto(GValue) hour = G_VALUE_INIT;

		g_value_init (&hour, G_TYPE_FLOAT);
		g_value_set_float (&hour, (gfloat) MIN (strip->hour, 23.9999));
		lrg_component_desc_set_value (desc, "hour", &hour);
	}
}

/* "deer: 40; wolf: 4" and "Bambi: deer": what is no such list is taken out. */
static void
check_region (Strip            *strip,
              LrgNode          *node,
              LrgComponentDesc *desc)
{
	static const gchar *const lists[2] = { "animals", "named" };
	guint                     k;
	guint                     i;

	for (k = 0; k < 2; k++)
	{
		g_auto(GStrv)      all = g_strsplit (editor_air_word (desc, lists[k], ""), ";", -1);
		g_autoptr(GString) good = g_string_new (NULL);
		g_auto(GValue)     value = G_VALUE_INIT;

		for (i = 0; all[i] != NULL; i++)
		{
			g_auto(GStrv)         parts = g_strsplit (g_strstrip (all[i]), ":", 2);
			g_autoptr(LrgSpecies) species = NULL;
			guint64               n = 0;

			if (*all[i] == '\0')
				continue;
			if (parts[1] == NULL || *g_strstrip (parts[0]) == '\0' || *g_strstrip (parts[1]) == '\0'
			    || (k == 0 && !g_ascii_string_to_unsigned (parts[1], 10, 0, 1000000, &n, NULL)))
			{
				find_fault (strip->look, EDITOR_LIFE_ERROR, "no-list", lrg_node_get_guid (node), "%s: \"%s\" should be as \"%s\"", lrg_node_get_name (node), all[i],
				            k == 0 ? "deer: 40" : "Bambi: deer");
				continue;
			}
			species = load_species (strip, parts[k], NULL, NULL);
			if (species == NULL)
			{
				find_fault (strip->look, EDITOR_LIFE_ERROR, "no-species", lrg_node_get_guid (node), "%s: there is no species called \"%s\"", lrg_node_get_name (node), parts[k]);
				continue;
			}
			g_string_append_printf (good, "%s%s: %s", good->len > 0 ? "; " : "", parts[0], parts[1]);
		}
		g_value_init (&value, G_TYPE_STRING);
		g_value_set_string (&value, good->str);
		lrg_component_desc_set_value (desc, lists[k], &value);
	}
}

/* What lives, and what is in its way and hides it, is all that is left of a node. */
static gboolean
strip_node (LrgNode  *node,
            gpointer  data)
{
	static const gchar *const stay[] = { "life3d", "creature3d", "place3d", "region3d", "door3d", "rigid-body3d", "collider3d", NULL };
	Strip                    *strip = data;
	GPtrArray                *components = lrg_node_get_components (node);
	LrgNodeVisual            *visual = lrg_node_get_visual (node);
	guint                     i;

	/* a body may take its shape from what is seen */
	if (visual != NULL && lrg_node_visual_get_kind (visual) != LRG_NODE_VISUAL_PRIMITIVE)
		lrg_node_set_visual (node, NULL);
	for (i = components->len; i-- > 0;)
	{
		LrgComponentDesc *desc = g_ptr_array_index (components, i);
		const gchar      *type = lrg_component_desc_get_type_name (desc);
		gboolean          stays = type != NULL && g_strv_contains (stay, type);

		if (stays && strcmp (type, "creature3d") == 0)
			stays = check_creature (strip, node, desc);
		else if (stays && strcmp (type, "region3d") == 0)
			check_region (strip, node, desc);
		if (!stays)
			lrg_node_remove_component_at (node, i);
	}
	return TRUE;
}

/* The life3d comes first: it brings species that the others name. */
static gboolean
strip_whole (LrgNode  *node,
             gpointer  data)
{
	LrgComponentDesc *desc = lrg_node_find_component (node, "life3d");

	if (desc != NULL)
		check_whole (data, node, desc);
	return TRUE;
}

static gboolean
has_place (EditorLifeLook *look,
           const gchar    *kind)
{
	guint i;

	for (i = 0; i < look->places->len; i++)
	{
		const EditorLifePlace *place = &g_array_index (look->places, EditorLifePlace, i);

		if (g_strcmp0 (place->is.kind, kind) == 0 || g_strcmp0 (place->is.name, kind) == 0)
			return TRUE;
	}
	return FALSE;
}

/* Whether a kind can be eaten somewhere: at a place, in a region, or it runs about. */
static gboolean
has_food (EditorLifeLook *look,
          const gchar    *kind)
{
	guint i;
	guint k;

	if (has_place (look, kind))
		return TRUE;
	for (i = 0; i < look->creatures->len; i++)
		if (strcmp (g_array_index (look->creatures, EditorLifeCreature, i).now.species, kind) == 0)
			return TRUE;
	for (i = 0; i < look->regions->len; i++)
	{
		const EditorLifeRegion *region = &g_array_index (look->regions, EditorLifeRegion, i);

		if (g_strcmp0 (region->is.food, kind) == 0)
			return TRUE;
		for (k = 0; k < region->n_herds; k++)
			if (strcmp (region->herds[k].species, kind) == 0)
				return TRUE;
	}
	return FALSE;
}

/* The places that a routine names in a week and that the level has not. */
static void
judge_routine (EditorLifeLook           *look,
               LrgLife                  *life,
               const EditorLifeCreature *c)
{
	const Creature           *raw = _lrg_life_find_creature (life, c->id);
	LrgRoutine               *routine = raw != NULL && raw->routine != 0 ? g_ptr_array_index (life->routines, raw->routine - 1u) : NULL;
	g_autoptr(LrgWorldClock)  clock = NULL;
	g_autoptr(GHashTable)     said = NULL;
	guint                     i;

	if (routine == NULL)
		return;
	clock = lrg_world_clock_new ();
	said = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	(void) lrg_world_clock_set_date (clock, look->year, look->month, look->day, 0.0);
	/* a quarter of an hour is as fine as anybody plans */
	for (i = 0; i < 7u * 24u * 4u; i++)
	{
		LrgRoutineHour hour;
		const gchar   *place;

		if (lrg_routine_look_up (routine, clock, &hour))
		{
			place = hour.place != NULL ? hour.place : strcmp (hour.task, "free") == 0 || strcmp (hour.task, "eat") == 0 || strcmp (hour.task, "drink") == 0 ? NULL
			        : strcmp (hour.task, "sleep") == 0 ? "bed" : strcmp (hour.task, "shelter") == 0 ? "shelter" : "work";
			if (place != NULL && !has_place (look, place) && g_hash_table_add (said, g_strdup (place)))
				find_fault (look, EDITOR_LIFE_WARNING, "no-place", c->guid, "%s is to %s, and there is no place of the kind \"%s\"", c->name, hour.task, place);
		}
		lrg_world_clock_skip (clock, 900.0);
	}
}

static void
judge (EditorLifeLook *look,
       LrgWorld3D     *world,
       LrgEditor      *editor)
{
	LrgLifeComponent     *whole = lrg_life_component_find (world);
	LrgLife              *life;
	g_autoptr(GHashTable) judged = g_hash_table_new (g_str_hash, g_str_equal);
	g_autoptr(GPtrArray)  all = NULL;
	guint                 people = 0;
	guint                 beds = 0;
	guint                 i;
	guint                 k;

	if (whole == NULL)
	{
		g_autoptr(GPtrArray) creatures = lrg_world3d_get_components_of_type (world, LRG_TYPE_CREATURE_COMPONENT);

		if (creatures->len > 0)
			find_fault (look, EDITOR_LIFE_ERROR, "no-life", guid_of (g_ptr_array_index (creatures, 0)),
			            "%u creatures do nothing: the level has no life3d that is switched on", creatures->len);
		return;
	}
	life = lrg_life_component_get_life (whole);
	for (i = 0; i < look->creatures->len; i++)
	{
		const EditorLifeCreature *c = &g_array_index (look->creatures, EditorLifeCreature, i);
		const gchar *const       *food;

		judge_routine (look, life, c);
		people += strcmp (c->now.species, "person") == 0 ? 1u : 0u;
		/* those of a region eat and drink in its numbers */
		if (*c->guid == '\0' || !g_hash_table_add (judged, (gpointer) c->now.species))
			continue;
		food = lrg_species_get_food (lrg_life_get_species (life, c->now.species));
		for (k = 0; food != NULL && food[k] != NULL && !has_food (look, food[k]); k++)
			;
		if (food == NULL || food[k] == NULL)
		{
			g_autofree gchar *list = food != NULL ? g_strjoinv (" or ", (gchar **) food) : g_strdup ("anything");

			find_fault (look, EDITOR_LIFE_WARNING, "no-food", c->guid, "%s will starve: there is no %s in the level", c->name, *list != '\0' ? list : "food");
		}
		if (!has_place (look, "water"))
			find_fault (look, EDITOR_LIFE_WARNING, "no-water", c->guid, "%s will die of thirst: there is no place of the kind \"water\"", c->name);
	}
	for (i = 0; i < look->places->len; i++)
	{
		const EditorLifePlace *place = &g_array_index (look->places, EditorLifePlace, i);

		if (strcmp (place->is.kind, "bed") == 0)
			beds += place->is.seats == 0 ? 10000u : place->is.seats;
		if (place->is.owner != NULL && editor_life_look_find (look, place->is.owner) == NULL && lrg_life_get_species (life, place->is.owner) == NULL)
			find_fault (look, EDITOR_LIFE_WARNING, "no-owner", place->guid, "%s belongs to \"%s\", whom nobody here is", place->name, place->is.owner);
	}
	if (beds > 0 && people > beds)
		find_fault (look, EDITOR_LIFE_INFO, "few-beds", NULL, "%u people have %u beds: some sleep where they are", people, beds);
	for (i = 0; i < look->regions->len; i++)
	{
		const EditorLifeRegion *region = &g_array_index (look->regions, EditorLifeRegion, i);

		gdouble                 eaten = 0.0;

		for (k = 0; k < region->n_herds; k++)
		{
			LrgSpecies *species = lrg_life_get_species (life, region->herds[k].species);

			if (species != NULL && region->is.food != NULL && lrg_species_eats (species, region->is.food))
				eaten += (gdouble) region->herds[k].n * lrg_species_get_number (species, "ration");
		}
		if (eaten > region->is.grows)
			find_fault (look, EDITOR_LIFE_WARNING, "hungry-region", region->guid, "The animals of %s eat %.4g kg of %s a day, and only %.4g kg grow", region->is.name, eaten,
			            region->is.food, region->is.grows);
	}
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_PLACE_COMPONENT);
	for (i = 0; i < all->len; i++)
	{
		g_autofree gchar *list = NULL;
		g_auto(GStrv)     names = NULL;

		g_object_get (g_ptr_array_index (all, i), "turns-on", &list, NULL);
		names = g_strsplit (list != NULL ? list : "", ";", -1);
		for (k = 0; names[k] != NULL; k++)
		{
			LrgEntity3D *entity = *g_strstrip (names[k]) != '\0' ? lrg_world3d_find_by_name (world, names[k]) : NULL;
			LrgNode     *node = entity != NULL ? lrg_editor_find_node (editor, lrg_entity3d_get_guid (entity)) : NULL;

			if (*names[k] != '\0' && (node == NULL || (lrg_node_find_component (node, "switch3d") == NULL && lrg_node_find_component (node, "breaker3d") == NULL
			                                           && lrg_node_find_component (node, "appliance3d") == NULL)))
				find_fault (look, EDITOR_LIFE_WARNING, "no-switch", guid_of (g_ptr_array_index (all, i)), "It turns on \"%s\", which is nothing that can be switched", names[k]);
		}
	}
}

static EditorLifeLook *
look_at (LrgEditor    *editor,
         const gchar  *project_dir,
         gdouble       hour,
         gdouble       seconds,
         GError      **error)
{
	g_autofree gchar          *dir = NULL;
	g_autoptr(LrgLevel)        level = editor_air_copy_level (editor, project_dir, &dir, error);
	g_autoptr(LrgWorld3D)      world = NULL;
	g_autoptr(LrgWorldClock)   clock = NULL;
	g_autoptr(LrgOutdoors)     outdoors = NULL;
	g_autoptr(LrgLife)         known = NULL;
	g_autoptr(EditorLifeLook)  faults = NULL;
	EditorLifeLook            *look;
	Strip                      strip;
	guint                      steps;

	if (level == NULL)
		return NULL;
	clock = lrg_world_clock_new ();
	outdoors = lrg_outdoors_new (clock);
	known = lrg_life_new (outdoors);
	/* it is known what is wrong before there is anything to read */
	faults = new_look ();
	strip.look = faults;
	strip.dir = dir;
	strip.project = project_dir;
	strip.known = known;
	strip.hour = hour;
	if (lrg_level_get_root (level) != NULL)
	{
		lrg_node_foreach (lrg_level_get_root (level), strip_whole, &strip);
		lrg_node_foreach (lrg_level_get_root (level), strip_node, &strip);
	}
	world = lrg_world3d_new ();
	if (!lrg_level_instantiate_3d_with_base_dir (level, world, NULL, dir, error))
		return NULL;
	lrg_world3d_ensure_physics (world);
	/* one more: in the first the level gets its bodies, and nobody lives yet */
	for (steps = (guint) MAX (ceil (seconds * 60.0), 2.0) + 1u; steps > 0; steps--)
		lrg_world3d_step (world, 1.0f / 60.0f);
	look = editor_life_read (world);
	look->seconds = seconds;
	for (steps = 0; steps < faults->findings->len; steps++)
	{
		const EditorLifeFinding *finding = &g_array_index (faults->findings, EditorLifeFinding, steps);

		find_fault (look, finding->weight, finding->kind, finding->guid, "%s", finding->text);
	}
	judge (look, world, editor);
	g_array_sort (look->findings, worst_first);
	return look;
}

EditorLifeLook *
editor_life_look (LrgEditor    *editor,
                  const gchar  *project_dir,
                  gdouble       hour,
                  gdouble       seconds,
                  GError      **error)
{
	EditorLifeLook *look;
	SubstanceNotes  notes;

	/* the level may be of a project that is closed by now, whose materials went with it */
	_lrg_substance_library_keep_notes (&notes);
	look = look_at (editor, project_dir, hour, seconds, error);
	_lrg_substance_library_return_project (&notes);
	return look;
}
