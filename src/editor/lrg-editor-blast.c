/* lrg-editor-blast.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-air-private.h"
#include "lrg-editor-bench-private.h"
#include "lrg-editor-blast-private.h"
#include "lrg-editor-fire-private.h"
#include "lrg-editor-math.h"
#include "lrg-editor-selection.h"
#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-private.h"
#include "../level/lrg-level.h"
#include "../level/lrg-node-physics.h"
#include "../level/lrg-node-visual.h"

#define BALL        (1.75)       /* m for a kg^(1/3): as lrg_snuff_blast() has it */
#define MOST_FLY    (260u)       /* pieces that the engine follows, and the lightest of them: */
#define LIGHTEST    (2e-5)       /* kg, both as lrg-casing-level.c has them */
#define HARM        (79.0)       /* J, 58 foot-pounds: from there on US rules call a piece dangerous */
#define SOMEBODY    (0.5)        /* m2 that a standing person shows: a guess */
#define PANE        (1.0)        /* m2 */
#define FAR         (1e4)        /* m for a kg^(1/3): nothing is asked for beyond */
#define AN_HOUR     (3600.0)
#define NEAR_WALL   (16.0)       /* m */
#define ROOF_OVER   (30.0)       /* m */
#define MOST_THROW  (100.0f)     /* m/s */

static const gchar *const types[EDITOR_BLAST_N_KINDS] = { "air-charge3d", "grenade3d", "smoke3d", "blowout3d" };

#define GRENADE_BODY(m) "body-kind=dynamic;mass=" m ";friction=0.6;restitution=0.25;linear-damping=0.05;angular-damping=1.8"

/* Bodies, colours and fuses are those of the prefabs in data/explosives/ */
static const EditorBlastPreset presets[] = {
	{ "frag", "Frag", "grenade3d", "kind=fragmentation;fuse=4;impact=false", GRENADE_BODY ("0.4"), "kind=capsule;radius=0.032;half-height=0.006" },
	{ "smoke", "Smoke", "grenade3d", "kind=smoke;fuse=4;impact=false;color=#dbdbdb", GRENADE_BODY ("0.54"), "kind=capsule;radius=0.031;half-height=0.026" },
	{ "smoke-red", "Red", "grenade3d", "kind=smoke;fuse=4;impact=false;color=#c8302a", GRENADE_BODY ("0.54"), "kind=capsule;radius=0.031;half-height=0.026" },
	{ "smoke-green", "Green", "grenade3d", "kind=smoke;fuse=4;impact=false;color=#3aa045", GRENADE_BODY ("0.54"), "kind=capsule;radius=0.031;half-height=0.026" },
	{ "flash", "Flash", "grenade3d", "kind=flash;fuse=1.6;impact=false", GRENADE_BODY ("0.24"), "kind=capsule;radius=0.031;half-height=0.026" },
	{ "thermite", "Thermite", "grenade3d", "kind=thermite;fuse=2;impact=false", GRENADE_BODY ("0.9"), "kind=capsule;radius=0.031;half-height=0.026" },
	{ "incendiary", "Fire Bottle", "grenade3d", "kind=incendiary;fuse=6;impact=true", GRENADE_BODY ("0.75"), "kind=capsule;radius=0.037;half-height=0.055" },
	{ "charge-1kg", "1 kg", "air-charge3d", "mass=1;explosive=tnt;on-ground=true;fuse=-1;walls=16", NULL, NULL },
	{ "charge-10kg", "10 kg", "air-charge3d", "mass=10;explosive=tnt;on-ground=true;fuse=-1;walls=32", NULL, NULL },
	{ "charge-100kg", "100 kg", "air-charge3d", "mass=100;explosive=tnt;on-ground=true;fuse=-1;walls=60", NULL, NULL },
	{ "well", "Well", "blowout3d", "barrels=5000;gas=100;bore=0.18;store=0;metal=900;lit=true;shine=0.1", NULL, NULL }
};

const EditorBlastPreset *
editor_blast_presets (guint *out_n)
{
	*out_n = G_N_ELEMENTS (presets);
	return presets;
}

/* ==========================================================================
 * In the level
 * ========================================================================== */

const gchar *
editor_blast_type_of (EditorBlastKind kind)
{
	return types[MIN ((guint) kind, EDITOR_BLAST_N_KINDS - 1u)];
}

LrgComponentDesc *
editor_blast_desc (LrgNode         *node,
                   EditorBlastKind *out_kind)
{
	guint i;

	for (i = 0; node != NULL && i < EDITOR_BLAST_N_KINDS; i++)
	{
		LrgComponentDesc *desc = lrg_node_find_component (node, types[i]);

		if (desc == NULL)
			continue;
		if (out_kind != NULL)
			*out_kind = (EditorBlastKind) i;
		return desc;
	}
	return NULL;
}

static gboolean
collect (LrgNode  *node,
         gpointer  user_data)
{
	if (editor_blast_desc (node, NULL) != NULL)
		g_ptr_array_add (user_data, node);
	return TRUE;
}

GPtrArray *
editor_blast_in_level (LrgEditor *editor)
{
	GPtrArray *all = g_ptr_array_new ();
	LrgLevel  *level = lrg_editor_get_level (editor);

	if (level != NULL && lrg_level_get_root (level) != NULL)
		lrg_node_foreach (lrg_level_get_root (level), collect, all);
	return all;
}

LrgNode *
editor_blast_of (LrgNode *node)
{
	g_autoptr(GPtrArray) below = g_ptr_array_new ();

	/* all of the level is not a thing that goes off */
	if (node == NULL || lrg_node_get_parent (node) == NULL)
		return NULL;
	lrg_node_foreach (node, collect, below);
	if (below->len > 0)
		return g_ptr_array_index (below, 0);
	while (node != NULL && editor_blast_desc (node, NULL) == NULL)
		node = lrg_node_get_parent (node);
	return node;
}

static const gchar *
name_of (LrgNode *node)
{
	return lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "It";
}

/* ==========================================================================
 * On paper
 * ========================================================================== */

/* editor_air_number() knows no switches */
static gboolean
is_on (LrgComponentDesc *desc,
       const gchar      *property,
       gboolean          otherwise)
{
	return lrg_component_desc_get_value (desc, property) != NULL ? editor_fire_is_on (desc, property) : otherwise;
}

static void
start_thing (EditorBlastThing *out,
             EditorBlastKind   kind)
{
	memset (out, 0, sizeof *out);
	out->kind = kind;
	out->explosive = "tnt";
	out->casing = "";
	out->burst = LRG_BLAST_BURST_GROUND;
	out->walls = 16.0;
	out->fuse = -1.0;
	lrg_blowout_spec_init (&out->well);
}

/* What a grenade3d puts on its entity when the level begins */
static void
fill_grenade (EditorBlastThing *out)
{
	switch (out->grenade)
	{
	case LRG_GRENADE_KIND_FRAGMENTATION:
		out->mass = 0.18;
		out->explosive = "comp-b";
		out->casing = "hand-grenade";
		break;
	case LRG_GRENADE_KIND_FLASH:
		out->mass = 0.0045;
		out->burst = LRG_BLAST_BURST_AIR;
		break;
	case LRG_GRENADE_KIND_SMOKE:
		out->rate = 5.0;
		out->lasts = 60.0;
		break;
	default:
		break;
	}
}

gboolean
editor_blast_read (LrgNode          *node,
                   EditorBlastThing *out)
{
	EditorBlastKind   kind = EDITOR_BLAST_CHARGE;
	LrgComponentDesc *desc = editor_blast_desc (node, &kind);

	start_thing (out, kind);
	if (desc == NULL)
		return FALSE;
	switch (kind)
	{
	case EDITOR_BLAST_CHARGE:
		out->mass = editor_air_number (desc, "mass");
		out->explosive = editor_air_word (desc, "explosive", "tnt");
		out->casing = editor_air_word (desc, "casing", "");
		out->burst = is_on (desc, "on-ground", TRUE) ? LRG_BLAST_BURST_GROUND : LRG_BLAST_BURST_AIR;
		out->walls = editor_air_number (desc, "walls");
		out->fuse = editor_air_number (desc, "fuse");
		break;
	case EDITOR_BLAST_GRENADE:
	{
		g_autoptr(GEnumClass) kinds = g_type_class_ref (LRG_TYPE_GRENADE_KIND);
		const GEnumValue     *is = g_enum_get_value_by_nick (kinds, editor_air_word (desc, "kind", "fragmentation"));

		out->grenade = is != NULL ? (LrgGrenadeKind) is->value : LRG_GRENADE_KIND_FRAGMENTATION;
		out->fuse = editor_air_number (desc, "fuse");
		fill_grenade (out);
		break;
	}
	case EDITOR_BLAST_SMOKE:
		out->rate = editor_air_number (desc, "rate");
		out->lasts = editor_air_number (desc, "lasts");
		break;
	default:
		out->well.rate = editor_air_number (desc, "barrels") * 0.158987 / 86400.0;
		out->well.gas = editor_air_number (desc, "gas");
		out->well.bore = editor_air_number (desc, "bore");
		out->well.store = editor_air_number (desc, "store");
		out->well.metal = editor_air_number (desc, "metal");
		out->lit = is_on (desc, "lit", FALSE);
		break;
	}
	return TRUE;
}

const gchar *
editor_blast_say_kind (const EditorBlastThing *thing)
{
	static const gchar *const grenades[] = { "frag grenade", "smoke grenade", "flash grenade", "thermite grenade", "fire bottle" };

	switch (thing->kind)
	{
	case EDITOR_BLAST_CHARGE:  return *thing->casing != '\0' && strcmp (thing->casing, "none") != 0 ? "charge in a casing" : "charge";
	case EDITOR_BLAST_GRENADE: return grenades[MIN ((guint) thing->grenade, G_N_ELEMENTS (grenades) - 1u)];
	case EDITOR_BLAST_SMOKE:   return "smoke";
	default:                   return "well";
	}
}

gdouble
editor_blast_reach (gdouble       tnt,
                    LrgBlastBurst burst,
                    gdouble       pascal)
{
	const gdouble size = cbrt (tnt);
	gdouble       near = 0.02 * size, far = FAR * size;
	LrgBlastWave  wave;
	guint         i;

	if (!(tnt > 0.0) || !(pascal > 0.0))
		return 0.0;
	(void) lrg_blast_wave_init (&wave, tnt, far, burst);
	if (wave.peak > pascal)
		return INFINITY;
	for (i = 0; i < 48u; i++)
	{
		const gdouble middle = sqrt (near * far);

		(void) lrg_blast_wave_init (&wave, tnt, middle, burst);
		if (wave.peak > pascal)
			near = middle;
		else
			far = middle;
	}
	return near;
}

/* Pa at which half of all panes of a square metre break, as the engine breaks them */
static gdouble
pressure_for_panes (void)
{
	gdouble low = 10.0, high = 1e6;
	guint   i;

	for (i = 0; i < 48u; i++)
	{
		const gdouble middle = sqrt (low * high);

		if (lrg_blast_get_window_probability (middle, PANE) < 0.5)
			low = middle;
		else
			high = middle;
	}
	return high;
}

gdouble
editor_blast_panes_to (gdouble       tnt,
                       LrgBlastBurst burst)
{
	return editor_blast_reach (tnt, burst, pressure_for_panes ());
}

/* m to which a piece still has HARM */
static gdouble
harm_of (const LrgFragment *piece)
{
	const gdouble needs = sqrt (2.0 * HARM / MAX (piece->mass, 1e-12));

	return piece->speed > needs ? piece->reach * log (piece->speed / needs) : 0.0;
}

static void
work_out_pieces (EditorBlastThing *thing)
{
	g_autofree LrgFragment *all = NULL;
	LrgCasing               casing;
	gdouble                 near = 0.05, far = 0.0;
	guint                   n, i, k;

	(void) lrg_casing_init (&casing, thing->casing);
	if (!(casing.mass > 0.0) || !(thing->mass > 0.0))
		return;
	all = g_new (LrgFragment, MOST_FLY);
	n = lrg_casing_break (&casing, thing->explosive, thing->mass, 1, all, MOST_FLY, &thing->pieces);
	thing->piece_speed = lrg_casing_get_speed (&casing, thing->explosive, thing->mass);
	for (i = 0; i < n && all[i].mass >= LIGHTEST; i++)
		far = MAX (far, harm_of (&all[i]));
	thing->flying = i;
	thing->heaviest = n > 0 ? all[0].mass : 0.0;
	thing->harms_to = n > 0 ? harm_of (&all[0]) : 0.0;
	/* they thin out as they fly, and fewer of them can still harm */
	for (k = 0; k < 32u && far > near; k++)
	{
		const gdouble middle = 0.5 * (near + far);
		guint         left = 0;

		for (i = 0; i < thing->flying; i++)
			left += harm_of (&all[i]) >= middle ? 1u : 0u;
		if (left * SOMEBODY / (4.0 * G_PI * middle * middle) >= 1.0)
			near = middle;
		else
			far = middle;
	}
	thing->likely_to = near > 0.05 ? near : 0.0;
}

/* m to which a flash still blinds or deafens somebody who looks at it */
static gdouble
flash_reach (gboolean blinds)
{
	gdouble near = 0.3, far = 200.0;
	guint   i;

	for (i = 0; i < 40u; i++)
	{
		const gdouble middle = 0.5 * (near + far);
		gdouble       blind, deaf;

		lrg_grenade_get_flash (middle, 0.0, &blind, &deaf);
		if ((blinds ? blind : deaf) > 0.0)
			near = middle;
		else
			far = middle;
	}
	return near;
}

/* When the steel of a burning well can light it again, and until when it can afterwards */
static void
work_out_steel (const LrgBlowoutSpec *well,
                gdouble              *hot_after,
                gdouble              *cools_in)
{
	const gdouble   dt = 2.0, limit = well->lights + 180.0;
	LrgBlowoutState state;
	gdouble         t;

	*hot_after = INFINITY;
	*cools_in = 0.0;
	lrg_blowout_state_init (&state);
	state.lit = TRUE;
	for (t = dt; t <= AN_HOUR && state.lit; t += dt)
	{
		(void) lrg_blowout_step (&state, well, dt);
		if (!isfinite (*hot_after) && state.kelvin > limit)
			*hot_after = t;
	}
	if (!isfinite (*hot_after))
		return;
	/* nothing blew it out as the state knows it, so it does not light while it is only looked at */
	state.lit = FALSE;
	for (t = 0.0; t < 24.0 * AN_HOUR && state.kelvin > limit; t += dt)
		(void) lrg_blowout_step (&state, well, dt);
	*cools_in = t;
}

void
editor_blast_work_out (EditorBlastThing *thing)
{
	if (thing->mass > 0.0)
	{
		thing->tnt = thing->mass * lrg_blast_get_equivalence (thing->explosive);
		thing->ball = BALL * cbrt (thing->tnt);
		thing->windows = editor_blast_panes_to (thing->tnt, thing->burst);
		work_out_pieces (thing);
	}
	if (thing->kind == EDITOR_BLAST_GRENADE && thing->grenade == LRG_GRENADE_KIND_FLASH)
	{
		thing->blinds_to = flash_reach (TRUE);
		thing->deafens_to = flash_reach (FALSE);
	}
	if (thing->kind == EDITOR_BLAST_WELL)
	{
		LrgBlowoutState state;
		LrgSnuffFire    fire;

		lrg_blowout_state_init (&state);
		lrg_blowout_get_jet (&thing->well, &state, &thing->jet);
		work_out_steel (&thing->well, &thing->hot_after, &thing->cools_in);
		lrg_snuff_fire_init (&fire, thing->jet.watts, thing->well.bore);
		fire.lights = thing->well.lights;
		thing->tnt_needed = thing->jet.watts > 0.0 ? lrg_snuff_get_charge (&fire, EDITOR_BLAST_WELL_AWAY, LRG_BLAST_BURST_GROUND) : 0.0;
	}
}

typedef struct
{
	GArray                 *out;
	const EditorBlastThing *thing;
	LrgNode                *own;
	gfloat                  at[3];
} Around;

static gboolean
find_fires (LrgNode  *node,
            gpointer  user_data)
{
	Around           *to = user_data;
	LrgComponentDesc *flame = lrg_node_find_component (node, "flame3d");
	LrgComponentDesc *well = lrg_node_find_component (node, types[EDITOR_BLAST_WELL]);
	EditorBlastFire   one;
	LrgSnuffFire      fire;
	gfloat            at[3];
	guint             k;

	if (node == to->own || (flame == NULL && well == NULL))
		return TRUE;
	memset (&one, 0, sizeof one);
	one.node = node;
	one.hot_after = INFINITY;
	if (flame != NULL)
	{
		EditorFireThing burns;

		editor_fire_read (flame, &burns);
		one.type = "flame3d";
		one.lit = editor_fire_is_on (flame, "lit");
		lrg_snuff_fire_init (&fire, burns.watts, MAX (2.0 * burns.radius, burns.length));
	}
	else
	{
		EditorBlastThing gushes;
		LrgBlowoutState  state;
		gdouble          cools;

		(void) editor_blast_read (node, &gushes);
		one.type = types[EDITOR_BLAST_WELL];
		one.lit = gushes.lit;
		lrg_blowout_state_init (&state);
		lrg_blowout_get_jet (&gushes.well, &state, &gushes.jet);
		work_out_steel (&gushes.well, &one.hot_after, &cools);
		lrg_snuff_fire_init (&fire, gushes.jet.watts, gushes.well.bore);
	}
	if (!(fire.watts > 0.0))
		return TRUE;
	lrg_editor_node_get_world_position (node, at);
	for (k = 0; k < 3; k++)
		one.distance += (gdouble) ((at[k] - to->at[k]) * (at[k] - to->at[k]));
	one.distance = sqrt (one.distance);
	(void) lrg_snuff_blast (&fire, to->thing->tnt, one.distance, to->thing->burst, &one.what);
	one.needs = lrg_snuff_get_charge (&fire, one.distance, to->thing->burst);
	g_array_append_val (to->out, one);
	return TRUE;
}

static gint
nearest_first (gconstpointer a,
               gconstpointer b)
{
	const gdouble x = ((const EditorBlastFire *) a)->distance, y = ((const EditorBlastFire *) b)->distance;

	return x < y ? -1 : x > y ? 1 : 0;
}

GArray *
editor_blast_fires (LrgEditor              *editor,
                    LrgNode                *node,
                    const EditorBlastThing *thing)
{
	Around    to = { g_array_new (FALSE, FALSE, sizeof (EditorBlastFire)), thing, node, { 0.0f, 0.0f, 0.0f } };
	LrgLevel *level = lrg_editor_get_level (editor);

	if (!(thing->tnt > 0.0) || level == NULL || lrg_level_get_root (level) == NULL)
		return to.out;
	lrg_editor_node_get_world_position (node, to.at);
	lrg_node_foreach (lrg_level_get_root (level), find_fires, &to);
	g_array_sort (to.out, nearest_first);
	return to.out;
}

/* ==========================================================================
 * Making one
 * ========================================================================== */

static guint
index_of (LrgNode     *node,
          const gchar *type)
{
	guint index = G_MAXUINT;

	if (!g_ptr_array_find (lrg_node_get_components (node), lrg_node_find_component (node, type), &index))
		return G_MAXUINT;
	return index;
}

/* Gives it the component when it has none, and the values */
static void
put (LrgEditor   *editor,
     LrgNode     *node,
     const gchar *type,
     const gchar *name,
     const gchar *values)
{
	const EditorAirPreset preset = { type, name, values };

	if (lrg_node_find_component (node, type) == NULL)
	{
		g_autoptr(LrgComponentDesc) desc = lrg_component_desc_new (type);

		lrg_editor_add_component (editor, node, desc);
	}
	(void) editor_air_apply_preset (editor, node, index_of (node, type), &preset);
}

gboolean
editor_blast_give (LrgEditor    *editor,
                   LrgNode      *node,
                   const gchar  *thing,
                   GError      **error)
{
	const EditorBlastPreset *preset = NULL;
	LrgComponentDesc        *desc;
	guint                    i;

	if (node == NULL || lrg_node_get_parent (node) == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Select a node first: the one that shall go off");
		return FALSE;
	}
	for (i = 0; i < G_N_ELEMENTS (presets) && preset == NULL; i++)
		if (g_strcmp0 (presets[i].name, thing) == 0)
			preset = &presets[i];
	if (preset == NULL)
	{
		g_autoptr(GString) all = g_string_new (NULL);

		for (i = 0; i < G_N_ELEMENTS (presets); i++)
			g_string_append_printf (all, "%s%s", i == 0 ? "" : i + 1u == G_N_ELEMENTS (presets) ? " or " : ", ", presets[i].name);
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS, "'thing' must be %s, not '%s'", all->str, thing);
		return FALSE;
	}
	lrg_editor_begin_group (editor, "Make It Explosive");
	/* a thing is one of them: what was a grenade is none when it is a well */
	for (i = 0; i < EDITOR_BLAST_N_KINDS; i++)
		if (strcmp (types[i], preset->type) != 0 && lrg_node_find_component (node, types[i]) != NULL)
			(void) lrg_editor_remove_component (editor, node, index_of (node, types[i]));
	put (editor, node, preset->type, preset->name, preset->values);
	/* a bare charge, also where there was a shell */
	desc = lrg_node_find_component (node, types[EDITOR_BLAST_CHARGE]);
	if (desc != NULL && lrg_component_desc_get_value (desc, "casing") != NULL)
		(void) lrg_editor_set_component_value (editor, node, index_of (node, types[EDITOR_BLAST_CHARGE]), "casing", NULL, FALSE);
	/* what is thrown needs a body; one that there is stays as somebody made it */
	if (preset->body != NULL && lrg_node_get_physics (node) == NULL)
	{
		if (lrg_node_find_component (node, "rigid-body3d") == NULL)
			put (editor, node, "rigid-body3d", preset->name, preset->body);
		if (lrg_node_find_component (node, "collider3d") == NULL)
			put (editor, node, "collider3d", preset->name, preset->shape);
	}
	lrg_editor_end_group (editor);
	return TRUE;
}

/* ==========================================================================
 * What will not work
 * ========================================================================== */

/* Something that stands still, as a box along the axes of the level */
typedef struct
{
	LrgNode  *node;
	gfloat    min[3];
	gfloat    max[3];
	gboolean  bears;             /* bodies: it has a shape; else it is only seen */
	gboolean  vague;             /* ground, meshes: it may be anywhere */
} Solid;

static void
add_box (GArray       *out,
         LrgNode      *node,
         const gfloat *offset,
         const gfloat *half,
         gboolean      bears)
{
	Solid  one = { node, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, bears, FALSE };
	gfloat m[16];
	guint  k, i;

	lrg_editor_node_get_world_matrix (node, m);
	for (k = 0; k < 3; k++)
	{
		gfloat middle = m[12u + k], reach = 0.0f;

		for (i = 0; i < 3; i++)
		{
			middle += m[4u * i + k] * offset[i];
			reach += fabsf (m[4u * i + k]) * half[i];
		}
		one.min[k] = middle - reach;
		one.max[k] = middle + reach;
	}
	g_array_append_val (out, one);
}

static void
add_vague (GArray  *out,
           LrgNode *node)
{
	Solid one = { node, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, TRUE, TRUE };

	g_array_append_val (out, one);
}

static gboolean
is_dynamic (LrgNode *node)
{
	LrgComponentDesc *body = lrg_node_find_component (node, "rigid-body3d");

	if (body != NULL)
		return g_strcmp0 (editor_air_word (body, "body-kind", "dynamic"), "dynamic") == 0;
	return lrg_node_get_physics (node) != NULL && lrg_node_physics_get_body_kind (lrg_node_get_physics (node)) == LRG_DYNAMICS_BODY_DYNAMIC;
}

static gdouble
size_of (LrgNodeVisual *visual,
         const gchar   *name)
{
	return lrg_node_visual_get_param_double (visual, name, 1.0);
}

static gboolean
find_solids (LrgNode  *node,
             gpointer  user_data)
{
	static const gchar *const ground[] = {
		"terrain3d", "landscape3d", "ground3d", "destructible3d", "destructible-mesh3d", "destructible-terrain3d"
	};
	static const gfloat       none[3] = { 0.0f, 0.0f, 0.0f };
	GArray                   *out = user_data;
	LrgNodePhysics           *physics = lrg_node_get_physics (node);
	LrgNodeVisual            *visual = lrg_node_get_visual (node);
	LrgComponentDesc         *collider = lrg_node_find_component (node, "collider3d");
	gfloat                    offset[3], half[3];
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (ground); i++)
		if (lrg_node_find_component (node, ground[i]) != NULL)
			add_vague (out, node);
	if (is_dynamic (node))
		return TRUE;
	for (i = 0; physics != NULL && i < lrg_node_physics_get_shapes (physics)->len; i++)
	{
		LrgNodePhysicsShape *shape = g_ptr_array_index (lrg_node_physics_get_shapes (physics), i);

		if (lrg_node_physics_shape_get_trigger (shape))
			continue;
		if (lrg_node_physics_shape_get_kind (shape) != LRG_COLLIDER3D_BOX)
		{
			add_vague (out, node);
			continue;
		}
		lrg_node_physics_shape_get_offset (shape, offset);
		lrg_node_physics_shape_get_half_extents (shape, half);
		add_box (out, node, offset, half, TRUE);
	}
	if (collider != NULL && !is_on (collider, "trigger", FALSE))
	{
		if (g_strcmp0 (editor_air_word (collider, "kind", "box"), "box") != 0)
			add_vague (out, node);
		else
		{
			static const gchar *const offsets[3] = { "offset-x", "offset-y", "offset-z" }, *const halves[3] = { "half-extent-x", "half-extent-y", "half-extent-z" };

			for (i = 0; i < 3; i++)
			{
				offset[i] = (gfloat) editor_air_number (collider, offsets[i]);
				half[i] = (gfloat) editor_air_number (collider, halves[i]);
			}
			add_box (out, node, offset, half, TRUE);
		}
	}
	/* walls may be what is seen */
	if (visual != NULL && lrg_node_visual_get_kind (visual) == LRG_NODE_VISUAL_PRIMITIVE && lrg_node_visual_get_primitive (visual) == LRG_PRIMITIVE_CUBE)
	{
		half[0] = (gfloat) (0.5 * size_of (visual, "size_x"));
		half[1] = (gfloat) (0.5 * size_of (visual, "size_y"));
		half[2] = (gfloat) (0.5 * size_of (visual, "size_z"));
		add_box (out, node, none, half, FALSE);
	}
	return TRUE;
}

/* Whether @box is over or under @at */
static gboolean
is_in_line (const Solid  *box,
            const gfloat *at)
{
	return !box->vague && at[0] > box->min[0] && at[0] < box->max[0] && at[2] > box->min[2] && at[2] < box->max[2];
}

/* What is over @at; NULL for the sky */
static LrgNode *
find_roof (GArray       *solids,
           LrgNode      *own,
           const gfloat *at)
{
	guint i;

	for (i = 0; i < solids->len; i++)
	{
		const Solid *box = &g_array_index (solids, Solid, i);

		if (box->node != own && is_in_line (box, at) && box->min[1] > at[1] + 0.3f && (gdouble) (box->min[1] - at[1]) < ROOF_OVER)
			return box->node;
	}
	return NULL;
}

/* On how many of four sides something stands that is as high as @at */
static guint
count_walls (GArray       *solids,
             LrgNode      *own,
             const gfloat *at)
{
	guint side, i, n = 0;

	for (side = 0; side < 4u; side++)
	{
		const guint  along = side < 2u ? 0u : 2u, across = 2u - along;
		const gfloat way = side % 2u == 0 ? 1.0f : -1.0f;

		for (i = 0; i < solids->len; i++)
		{
			const Solid *box = &g_array_index (solids, Solid, i);
			const gfloat far = way > 0.0f ? box->min[along] - at[along] : at[along] - box->max[along];

			if (box->vague || box->node == own || far < 0.0f || (gdouble) far > NEAR_WALL || at[across] < box->min[across] || at[across] > box->max[across])
				continue;
			/* a kerb is no wall */
			if (box->max[1] < at[1] + 1.0f || box->min[1] > at[1] + 0.5f)
				continue;
			n++;
			break;
		}
	}
	return n;
}

/* A node that looks like a floor under @at and bears nothing */
static gboolean
find_seen_floor (GArray       *solids,
                 LrgNode      *own,
                 const gfloat *at,
                 LrgNode     **out)
{
	guint i;

	*out = NULL;
	for (i = 0; i < solids->len; i++)
	{
		const Solid *box = &g_array_index (solids, Solid, i);

		if (box->node == own)
			continue;
		if (box->vague || (box->bears && is_in_line (box, at) && box->min[1] < at[1]))
			return TRUE;
		if (is_in_line (box, at) && box->min[1] < at[1])
			*out = box->node;
	}
	return FALSE;
}

static void
clear_finding (gpointer data)
{
	g_free (((EditorVehicleFinding *) data)->text);
}

static gint
worst_first (gconstpointer a,
             gconstpointer b)
{
	return (gint) ((const EditorVehicleFinding *) b)->weight - (gint) ((const EditorVehicleFinding *) a)->weight;
}

static void
check_grenade (GArray       *out,
               LrgNode      *node,
               const gfloat *at,
               GArray       *solids)
{
	const gchar   *name = name_of (node);
	const gboolean body = lrg_node_find_component (node, "rigid-body3d") != NULL || lrg_node_get_physics (node) != NULL;
	const gboolean shape = lrg_node_find_component (node, "collider3d") != NULL ||
	                       (lrg_node_get_physics (node) != NULL && lrg_node_physics_get_shapes (lrg_node_get_physics (node))->len > 0);
	LrgNode       *seen;

	if (!body)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "body", node, "%s has no rigid-body3d: it cannot be thrown and hangs in the air", name);
	else if (!shape)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "collider", node, "%s has no collider3d: it falls through every floor", name);
	if (!body || !shape || find_seen_floor (solids, node, at, &seen))
		return;
	if (seen != NULL)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "floor", seen, "%s has no shapes to lie on, so %s falls through it: give it physics: {body: static, shapes: [...]}", name_of (seen), name);
	else
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "floor", node, "Nothing solid is under %s: it falls for ever", name);
}

static void
check_one (GArray      *out,
           LrgEditor   *editor,
           const gchar *project_dir,
           LrgNode     *node,
           GArray      *solids)
{
	const gchar     *name = name_of (node);
	const gchar     *who = NULL;
	EditorBlastThing thing;
	LrgNode         *roof;
	LrgCasing        casing;
	gfloat           at[3];

	if (!editor_blast_read (node, &thing))
		return;
	lrg_editor_node_get_world_position (node, at);
	roof = find_roof (solids, node, at);
	if (thing.kind == EDITOR_BLAST_GRENADE)
		check_grenade (out, node, at, solids);
	if (thing.kind == EDITOR_BLAST_CHARGE)
	{
		if (g_strcmp0 (thing.explosive, "tnt") != 0 && *thing.explosive != '\0' && lrg_blast_get_equivalence (thing.explosive) == 1.0)
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "explosive", node, "%s: no explosive is called '%s', it counts as TNT", name, thing.explosive);
		if (!lrg_casing_init (&casing, thing.casing))
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "casing", node, "%s: no casing is called '%s', so no pieces fly", name, thing.casing);
		if (!(thing.walls > 0.0) && count_walls (solids, node, at) >= 3u)
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "walls", node,
			                           "%s stands between walls, but its walls are 0: the wave goes through them as in the open, and no pressure stays in the room", name);
	}
	(void) lrg_casing_init (&casing, thing.casing);
	if (casing.mass > 0.0 && editor_bench_decide (editor, project_dir, node, LRG_EXPLOSIVE_SYSTEM_FRAGMENTS, &who) == LRG_SUBSTANCE_SWITCH_OFF)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "fragments", node, "%s has a casing, but the switch fragments is off: no piece of it flies", name);
	if (thing.mass > 0.0 && editor_bench_decide (editor, project_dir, node, LRG_FLAME_SYSTEM_FLAMES, &who) != LRG_SUBSTANCE_SWITCH_ON)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "flames", node,
		                           "%s: the switch flames is not on, so its fire is a plain ball, and smoke and cells of a fire3d stay as they are: write materials: {flames: on} into the level", name);
	if (thing.kind == EDITOR_BLAST_WELL)
	{
		g_autoptr(GPtrArray) floods = editor_fire_in_level (editor, "liquid3d");

		if (roof != NULL)
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "roof", node, "%s gushes against %s: its column and its flames do not know of roofs and go through", name, name_of (roof));
		if (!(thing.well.rate > 0.0) || !(thing.well.bore > 0.0))
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "barrels", node, "Nothing comes out of %s: say its barrels", name);
		if (floods->len == 0)
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_INFO, "liquid", node, "There is no liquid3d that takes the oil of %s: what falls back is not seen on the ground", name);
	}
}

GArray *
editor_blast_check (LrgEditor   *editor,
                    const gchar *project_dir,
                    LrgNode     *node)
{
	GArray           *out = g_array_new (FALSE, TRUE, sizeof (EditorVehicleFinding));
	g_autoptr(GArray) solids = g_array_new (FALSE, FALSE, sizeof (Solid));
	LrgLevel         *level = lrg_editor_get_level (editor);

	g_array_set_clear_func (out, clear_finding);
	if (level != NULL && lrg_level_get_root (level) != NULL)
		lrg_node_foreach (lrg_level_get_root (level), find_solids, solids);
	if (node != NULL)
		check_one (out, editor, project_dir, node, solids);
	else
	{
		g_autoptr(GPtrArray) all = editor_blast_in_level (editor);
		guint                i;

		for (i = 0; i < all->len; i++)
			check_one (out, editor, project_dir, g_ptr_array_index (all, i), solids);
	}
	g_array_sort (out, worst_first);
	return out;
}

/* ==========================================================================
 * blast.*
 * ========================================================================== */

/* the node that a method means: the one it names, the selected one, or the only thing there is */
static LrgNode *
named (LrgEditor   *editor,
       JsonObject  *params,
       GError     **error)
{
	g_autoptr(GPtrArray) all = NULL;
	const gchar         *ref;
	LrgNode             *node;

	if (!sp_str (params, "node", FALSE, &ref, error))
		return NULL;
	if (ref != NULL)
	{
		node = lrg_editor_find_node (editor, ref);
		if (node == NULL)
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
		return node;
	}
	node = lrg_editor_selection_get_primary (lrg_editor_get_selection (editor));
	if (node != NULL && lrg_node_get_parent (node) != NULL)
		return node;
	all = editor_blast_in_level (editor);
	if (all->len == 1)
		return g_ptr_array_index (all, 0);
	g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
	             all->len == 0 ? "Nothing in this level explodes, smokes or gushes: blast.give makes it so" : "Which? Name the node: there are %u of them", all->len);
	return NULL;
}

/* the same, and it has to be one of them */
static LrgNode *
named_thing (LrgEditor   *editor,
             JsonObject  *params,
             GError     **error)
{
	LrgNode *node = named (editor, params, error);
	LrgNode *thing = editor_blast_of (node);

	if (node != NULL && thing == NULL)
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "'%s' has no air-charge3d, grenade3d, smoke3d or blowout3d: blast.give gives it one", name_of (node));
	return thing;
}

static void
set_number (JsonObject  *o,
            const gchar *key,
            gdouble      v)
{
	/* a millionth is plenty, and JSON has no numbers that are none */
	if (isfinite (v))
		json_object_set_double_member (o, key, round (v * 1e6) / 1e6);
}

/* blast.list: what explodes, smokes or gushes in the level, and what blast.give can make */
static JsonNode *
m_list (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	g_autoptr(GPtrArray) all = editor_blast_in_level (lrg_editor_server_get_editor (server));
	JsonObject          *o = json_object_new ();
	JsonArray           *a = json_array_new ();
	guint                i;

	(void) params;
	(void) user_data;
	(void) error;
	for (i = 0; i < all->len; i++)
	{
		LrgNode          *node = g_ptr_array_index (all, i);
		JsonObject       *r = json_object_new ();
		EditorBlastThing  thing;

		(void) editor_blast_read (node, &thing);
		json_object_set_string_member (r, "node", lrg_node_get_guid (node));
		json_object_set_string_member (r, "name", lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "");
		json_object_set_string_member (r, "type", editor_blast_type_of (thing.kind));
		json_object_set_string_member (r, "what", editor_blast_say_kind (&thing));
		if (thing.kind == EDITOR_BLAST_GRENADE)
			json_object_set_string_member (r, "kind", sp_nick (LRG_TYPE_GRENADE_KIND, (gint) thing.grenade));
		if (thing.mass > 0.0)
			set_number (r, "tnt", thing.mass * lrg_blast_get_equivalence (thing.explosive));
		if (thing.kind == EDITOR_BLAST_GRENADE || (thing.kind == EDITOR_BLAST_CHARGE && thing.fuse >= 0.0))
			set_number (r, "fuse", thing.fuse);
		if (thing.rate > 0.0)
			set_number (r, "rate", thing.rate);
		if (thing.kind == EDITOR_BLAST_WELL)
			json_object_set_boolean_member (r, "lit", thing.lit);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "in_level", a);
	a = json_array_new ();
	for (i = 0; i < G_N_ELEMENTS (presets); i++)
		json_array_add_string_element (a, presets[i].name);
	json_object_set_array_member (o, "things", a);
	return sp_node (o);
}

static void
say_blast (JsonObject             *o,
           const EditorBlastThing *thing)
{
	guint                 i, n;
	const LrgBlastEffect *effects = lrg_blast_list_effects (&n);
	JsonArray            *a = json_array_new ();

	set_number (o, "mass", thing->mass);
	json_object_set_string_member (o, "explosive", thing->explosive);
	set_number (o, "tnt", thing->tnt);
	json_object_set_boolean_member (o, "on_ground", thing->burst == LRG_BLAST_BURST_GROUND);
	set_number (o, "ball", thing->ball);
	set_number (o, "windows", thing->windows);
	set_number (o, "eardrums", editor_blast_reach (thing->tnt, thing->burst, lrg_blast_get_effect_pressure ("eardrum-1")));
	set_number (o, "lungs", editor_blast_reach (thing->tnt, thing->burst, lrg_blast_get_effect_pressure ("lung")));
	for (i = 0; i < n; i++)
	{
		JsonObject *r = json_object_new ();

		json_object_set_string_member (r, "name", effects[i].name);
		set_number (r, "kpa", 1e-3 * effects[i].peak);
		set_number (r, "to", editor_blast_reach (thing->tnt, thing->burst, effects[i].peak));
		json_object_set_string_member (r, "text", effects[i].text);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "effects", a);
	if (thing->pieces > 0)
	{
		JsonObject *r = json_object_new ();

		json_object_set_string_member (r, "casing", thing->casing);
		json_object_set_int_member (r, "count", thing->pieces);
		json_object_set_int_member (r, "followed", thing->flying);
		set_number (r, "speed", thing->piece_speed);
		set_number (r, "heaviest_g", 1e3 * thing->heaviest);
		set_number (r, "likely_to", thing->likely_to);
		set_number (r, "harms_to", thing->harms_to);
		json_object_set_object_member (o, "pieces", r);
	}
}

static void
say_well (JsonObject             *o,
          const EditorBlastThing *thing)
{
	const LrgBlowoutJet *jet = &thing->jet;

	json_object_set_boolean_member (o, "lit", thing->lit);
	set_number (o, "oil_kg_s", jet->oil);
	set_number (o, "gas_kg_s", jet->gas);
	set_number (o, "speed", jet->speed);
	set_number (o, "height", jet->height);
	set_number (o, "flames", jet->flame);
	set_number (o, "mist", jet->mist);
	set_number (o, "megawatts", 1e-6 * jet->watts);
	set_number (o, "hot_after", thing->hot_after);
	set_number (o, "cools_in", thing->cools_in);
	/* none when 10 t would not do */
	if (thing->tnt_needed > 0.0)
		set_number (o, "tnt_from_3m", thing->tnt_needed);
}

static void
say_fires (JsonObject   *o,
           const GArray *fires,
           gdouble       tnt)
{
	JsonArray *a = json_array_new ();
	guint      i;

	for (i = 0; i < fires->len; i++)
	{
		const EditorBlastFire *fire = &g_array_index (fires, EditorBlastFire, i);
		JsonObject            *r = json_object_new ();

		json_object_set_string_member (r, "node", lrg_node_get_guid (fire->node));
		json_object_set_string_member (r, "name", name_of (fire->node));
		json_object_set_string_member (r, "type", fire->type);
		json_object_set_boolean_member (r, "lit", fire->lit);
		set_number (r, "distance", fire->distance);
		json_object_set_boolean_member (r, "out", fire->what.out);
		set_number (r, "speed", fire->what.speed);
		set_number (r, "needs_speed", fire->what.needs_speed);
		set_number (r, "way", fire->what.way);
		set_number (r, "needs_way", fire->what.needs_way);
		if (fire->needs > 0.0)
		{
			set_number (r, "needs_tnt", fire->needs);
			/* below 0: it lacks so much */
			set_number (r, "spare_tnt", tnt - fire->needs);
		}
		set_number (r, "again_after", fire->hot_after);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "fires", a);
}

/* blast.info {node? | mass, explosive?, casing?, on_ground?}: what it does on paper */
static JsonNode *
m_info (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditor        *editor = lrg_editor_server_get_editor (server);
	EditorBlastThing  thing;
	const gchar      *explosive, *casing;
	LrgNode          *node = NULL;
	JsonObject       *o;
	gboolean          given = sp_has (params, "mass"), ground;

	(void) user_data;
	start_thing (&thing, EDITOR_BLAST_CHARGE);
	if (sp_has (params, "node") || !given)
	{
		node = named_thing (editor, params, error);
		if (node == NULL)
			return NULL;
		(void) editor_blast_read (node, &thing);
	}
	given = given || sp_has (params, "explosive") || sp_has (params, "casing") || sp_has (params, "on_ground");
	ground = thing.burst == LRG_BLAST_BURST_GROUND;
	if (given && !(thing.mass > 0.0) && node != NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS, "'%s' is a %s: it has no charge that could be another", name_of (node), editor_blast_say_kind (&thing));
		return NULL;
	}
	if (!sp_num (params, "mass", 1e-6, 1e6, &thing.mass, error) || !sp_str (params, "explosive", FALSE, &explosive, error) ||
	    !sp_str (params, "casing", FALSE, &casing, error) || !sp_bool (params, "on_ground", &ground, error))
		return NULL;
	thing.burst = ground ? LRG_BLAST_BURST_GROUND : LRG_BLAST_BURST_AIR;
	if (explosive != NULL)
	{
		if (strcmp (explosive, "tnt") != 0 && lrg_blast_get_equivalence (explosive) == 1.0)
		{
			(void) sp_bad (error, "explosive", "tnt, c4, petn, comp-b, anfo or black-powder");
			return NULL;
		}
		thing.explosive = explosive;
	}
	if (casing != NULL)
	{
		LrgCasing known;

		if (!lrg_casing_init (&known, casing))
		{
			(void) sp_bad (error, "casing", "none, hand-grenade or shell-105");
			return NULL;
		}
		thing.casing = casing;
	}
	editor_blast_work_out (&thing);
	o = json_object_new ();
	if (node != NULL)
	{
		json_object_set_string_member (o, "node", lrg_node_get_guid (node));
		json_object_set_string_member (o, "name", name_of (node));
	}
	json_object_set_string_member (o, "type", editor_blast_type_of (thing.kind));
	json_object_set_string_member (o, "what", editor_blast_say_kind (&thing));
	if (thing.kind == EDITOR_BLAST_GRENADE)
		json_object_set_string_member (o, "kind", sp_nick (LRG_TYPE_GRENADE_KIND, (gint) thing.grenade));
	if (thing.fuse >= 0.0 && node != NULL)
		set_number (o, "fuse", thing.fuse);
	if (thing.mass > 0.0)
		say_blast (o, &thing);
	if (thing.blinds_to > 0.0)
	{
		set_number (o, "blinds_to", thing.blinds_to);
		set_number (o, "deafens_to", thing.deafens_to);
	}
	if (thing.rate > 0.0)
	{
		set_number (o, "rate", thing.rate);
		if (thing.lasts > 0.0)
			set_number (o, "lasts", thing.lasts);
	}
	if (thing.kind == EDITOR_BLAST_WELL)
		say_well (o, &thing);
	if (node != NULL && thing.mass > 0.0)
	{
		g_autoptr(GArray) fires = editor_blast_fires (editor, node, &thing);

		say_fires (o, fires, thing.tnt);
	}
	return sp_node (o);
}

/* blast.give {node?, thing} */
static JsonNode *
m_give (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditor   *editor = lrg_editor_server_get_editor (server);
	LrgNode     *node;
	const gchar *thing;
	JsonObject  *o;

	(void) user_data;
	if (!sp_str (params, "thing", TRUE, &thing, error))
		return NULL;
	node = named (editor, params, error);
	if (node == NULL || !editor_blast_give (editor, node, thing, error))
		return NULL;
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "thing", thing);
	return sp_node (o);
}

/* blast.run {node?, throw?, burns?, seconds?}: a job */
static JsonNode *
m_run (LrgEditorServer  *server,
       JsonObject       *params,
       gpointer          user_data,
       GError          **error)
{
	LrgEditor        *editor = lrg_editor_server_get_editor (server);
	g_autoptr(GError) local = NULL;
	LrgEditorJob     *job;
	LrgNode          *node;
	gdouble           seconds = -1.0, burns = 0.0;
	gfloat            velocity[3] = { 0.0f, 0.0f, 0.0f };
	gboolean          thrown = FALSE;

	(void) user_data;
	if (!sp_num (params, "seconds", 0.1, EDITOR_BLAST_MOST_SECONDS, &seconds, error) || !sp_num (params, "burns", 0.0, EDITOR_BLAST_MOST_BURNS, &burns, error) ||
	    !sp_vec (params, "throw", 3, velocity, &thrown, error))
		return NULL;
	if (velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2] > MOST_THROW * MOST_THROW)
	{
		(void) sp_bad (error, "throw", "a speed of 100 m/s at most: a good throw is 18");
		return NULL;
	}
	node = named_thing (editor, params, error);
	if (node == NULL)
		return NULL;
	job = editor_blast_run (editor, lrg_editor_server_get_project_dir (server), node, thrown ? velocity : NULL, burns, seconds, &local);
	return editor_job_reply (job, local, error);
}

/* blast.problems {node?} */
static JsonNode *
m_problems (LrgEditorServer  *server,
            JsonObject       *params,
            gpointer          user_data,
            GError          **error)
{
	static const gchar *const weights[] = { "info", "warning", "error" };
	LrgEditor         *editor = lrg_editor_server_get_editor (server);
	LrgNode           *node = NULL;
	g_autoptr(GArray)  findings = NULL;
	JsonObject        *o;
	JsonArray         *a;
	guint              i;

	(void) user_data;
	if (sp_has (params, "node"))
	{
		node = named_thing (editor, params, error);
		if (node == NULL)
			return NULL;
	}
	findings = editor_blast_check (editor, lrg_editor_server_get_project_dir (server), node);
	a = json_array_new ();
	for (i = 0; i < findings->len; i++)
	{
		const EditorVehicleFinding *finding = &g_array_index (findings, EditorVehicleFinding, i);
		JsonObject                 *r = json_object_new ();

		json_object_set_string_member (r, "severity", weights[finding->weight]);
		json_object_set_string_member (r, "kind", finding->kind);
		json_object_set_string_member (r, "text", finding->text);
		json_object_set_string_member (r, "node", finding->guid);
		json_array_add_object_element (a, r);
	}
	o = json_object_new ();
	json_object_set_array_member (o, "findings", a);
	return sp_node (o);
}

void
editor_server_register_blast (LrgEditorServer *self)
{
	lrg_editor_server_register_method (self, "blast.list", m_list, NULL, NULL);
	lrg_editor_server_register_method (self, "blast.info", m_info, NULL, NULL);
	lrg_editor_server_register_method (self, "blast.give", m_give, NULL, NULL);
	lrg_editor_server_register_method (self, "blast.run", m_run, NULL, NULL);
	lrg_editor_server_register_method (self, "blast.problems", m_problems, NULL, NULL);
}
