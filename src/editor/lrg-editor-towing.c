/* lrg-editor-towing.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ropes, winches, anchors and couplings in the editor: their fields and presets, what will
 * not work, and lines to see where they lead.  They belong to the vehicles, see
 * lrg-editor-vehicle.c, which asks here.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-math.h"
#include "lrg-editor-selection.h"
#include "lrg-editor-server.h"
#include "lrg-editor-vehicle-private.h"
#include "../level/lrg-level.h"
#include "../world3d/components/lrg-rigid-body-component.h"

#define ROPE (29.3)       /* m that are on a common winch, lrg_winch_spec_init() */

static const gchar *const types[] = { "tow-anchor3d", "tow-line3d", "vehicle-winch3d", "coupling3d", NULL };

gboolean
editor_towing_is_type (const gchar *type)
{
	return type != NULL && g_strv_contains (types, type);
}

const gchar * const *
editor_towing_types (void)
{
	return types;
}

static const EditorAirField fields[] = {
	{ "tow-anchor3d", "kind", "What holds", "Anchor", NULL },
	{ "tow-anchor3d", "soil", "Ground", "Anchor", NULL },
	{ "tow-anchor3d", "width", "Trunk, or length of the log (m, 0: usual)", "Size", "range:0,100,0.05" },
	{ "tow-anchor3d", "depth", "Depth in the ground (m, 0: usual)", "Size", "range:0,20,0.05" },
	{ "tow-anchor3d", "thickness", "Thickness of the log (m, 0: usual)", "Size", "range:0,10,0.01" },
	{ "tow-anchor3d", "height", "Rope is up the tree by (m, 0: usual)", "Size", "range:0,20,0.05" },
	{ "tow-anchor3d", "mass", "Rock (kg, 0: usual)", "Size", "range:0,1000000,50" },
	{ "tow-anchor3d", "pickets", "Pickets (0: usual)", "Size", "range:0,1000,1" },
	{ "tow-line3d", "kind", "What it is", "Rope", NULL },
	{ "tow-line3d", "hooked", "Hooked on", "Rope", NULL },
	{ "tow-line3d", "length", "Length (m, 0: as far as it goes)", "Rope", "range:0,1000,0.1" },
	{ "tow-line3d", "strength", "Breaks at (N, 0: usual)", "Rope", "range:0,1000000000,500" },
	{ "tow-line3d", "stretch", "Longer by when it breaks (share, 0: usual)", "Rope", "range:0,2,0.01" },
	{ "tow-line3d", "falls", "There and back (1: once)", "Rope", "range:1,16,1" },
	{ "tow-line3d", "tighten", "Tightened with (N)", "Rope", "range:0,1000000000,100" },
	{ "tow-line3d", "radius", "Seen as thick as (m, half)", "Look", "range:0.0001,1,0.001" },
	{ "tow-line3d", "target-guid", "Leads to (empty: a place in the level)", "Ends", NULL },
	{ "tow-line3d", "from-x", "From x (m)", "Ends", "range:-10000,10000,0.01" },
	{ "tow-line3d", "from-y", "From y (m)", "Ends", "range:-10000,10000,0.01" },
	{ "tow-line3d", "from-z", "From z (m)", "Ends", "range:-10000,10000,0.01" },
	{ "tow-line3d", "to-x", "To x (m)", "Ends", "range:-10000,10000,0.01" },
	{ "tow-line3d", "to-y", "To y (m)", "Ends", "range:-10000,10000,0.01" },
	{ "tow-line3d", "to-z", "To z (m)", "Ends", "range:-10000,10000,0.01" },
	{ "vehicle-winch3d", "pull", "Made for (N, 0: 35600)", "Winch", "range:0,10000000,500" },
	{ "vehicle-winch3d", "hydraulic", "Turned by oil", "Winch", NULL },
	{ "vehicle-winch3d", "gets-hot", "Gets too hot", "Winch", NULL },
	{ "vehicle-winch3d", "rope-kind", "Rope is of", "Rope", NULL },
	{ "vehicle-winch3d", "rope-length", "Rope on its drum (m, 0: usual)", "Rope", "range:0,500,1" },
	{ "vehicle-winch3d", "falls", "There and back (2: a pulley)", "Rope", "range:1,16,1" },
	{ "vehicle-winch3d", "radius", "Seen as thick as (m, half)", "Look", "range:0.0001,1,0.001" },
	{ "vehicle-winch3d", "hooked", "Hooked on", "At First", NULL },
	{ "vehicle-winch3d", "drive", "Winds in (1) or out (-1)", "At First", "range:-1,1,0.5" },
	{ "vehicle-winch3d", "free", "Drum turns freely", "At First", NULL },
	{ "vehicle-winch3d", "target-guid", "Leads to (empty: a place in the level)", "Ends", NULL },
	{ "vehicle-winch3d", "from-x", "From x (m)", "Ends", "range:-10000,10000,0.01" },
	{ "vehicle-winch3d", "from-y", "From y (m)", "Ends", "range:-10000,10000,0.01" },
	{ "vehicle-winch3d", "from-z", "From z (m)", "Ends", "range:-10000,10000,0.01" },
	{ "vehicle-winch3d", "to-x", "To x (m)", "Ends", "range:-10000,10000,0.01" },
	{ "vehicle-winch3d", "to-y", "To y (m)", "Ends", "range:-10000,10000,0.01" },
	{ "vehicle-winch3d", "to-z", "To z (m)", "Ends", "range:-10000,10000,0.01" },
	{ "coupling3d", "locked", "Holds, or closes when near", "Coupling", NULL },
	{ "coupling3d", "strength", "Breaks at (N, 0: usual)", "Coupling", "range:0,1000000000,1000" },
	{ "coupling3d", "plug", "Lamps are connected", "Coupling", NULL },
	{ "coupling3d", "kind", "Kind, where no file says it", "Without Files", NULL },
	{ "coupling3d", "brake-kind", "Trailer brakes by, where no file says it", "Without Files", NULL },
	{ "coupling3d", "own-places", "The ends below count, not the files", "Ends", NULL },
	{ "coupling3d", "target-guid", "Trailer", "Coupling", NULL },
	{ "coupling3d", "from-x", "From x (m)", "Ends", "range:-10000,10000,0.01" },
	{ "coupling3d", "from-y", "From y (m)", "Ends", "range:-10000,10000,0.01" },
	{ "coupling3d", "from-z", "From z (m)", "Ends", "range:-10000,10000,0.01" },
	{ "coupling3d", "to-x", "To x (m)", "Ends", "range:-10000,10000,0.01" },
	{ "coupling3d", "to-y", "To y (m)", "Ends", "range:-10000,10000,0.01" },
	{ "coupling3d", "to-z", "To z (m)", "Ends", "range:-10000,10000,0.01" }
};

const EditorAirField *
editor_towing_field (const gchar *type,
                     const gchar *property)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		if (g_strcmp0 (fields[i].type, type) == 0 && g_strcmp0 (fields[i].property, property) == 0)
			return &fields[i];
	return NULL;
}

static const EditorAirPreset presets[] = {
	{ "tow-anchor3d", "Tree", "kind=tree" },
	{ "tow-anchor3d", "Rock of 2 t", "kind=rock;mass=2000" },
	{ "tow-anchor3d", "Pickets, two", "kind=pickets;pickets=2" },
	{ "tow-anchor3d", "Pickets, six", "kind=pickets;pickets=6" },
	{ "tow-anchor3d", "Buried log", "kind=deadman" },
	{ "tow-anchor3d", "Holds anything", "kind=firm" },
	{ "tow-line3d", "Kinetic rope 9 m", "kind=kinetic;length=9;falls=1;tighten=0;strength=0;stretch=0;radius=0.012" },
	{ "tow-line3d", "Towing strap 5 m", "kind=strap;length=5;falls=1;tighten=0;strength=0;stretch=0;radius=0.02" },
	{ "tow-line3d", "Chain 3 m", "kind=chain;length=3;falls=1;tighten=0;strength=0;stretch=0;radius=0.008" },
	{ "tow-line3d", "Towing bar", "kind=bar;length=0;falls=1;tighten=0;strength=0;stretch=0;radius=0.025" },
	{ "tow-line3d", "Lashing, tightened by hand", "kind=lashing;length=0;falls=1;tighten=2500;strength=0;stretch=0;radius=0.015" },
	{ "vehicle-winch3d", "Off-road, 3.6 t", "pull=35600;hydraulic=FALSE;rope-kind=steel;rope-length=0;falls=1" },
	{ "vehicle-winch3d", "Off-road, 3.6 t, synthetic rope", "pull=35600;hydraulic=FALSE;rope-kind=synthetic;rope-length=0;falls=1" },
	{ "vehicle-winch3d", "Truck, 9 t, by oil", "pull=90000;hydraulic=TRUE;rope-kind=steel;rope-length=0;falls=1" },
	{ "vehicle-winch3d", "With a pulley", "falls=2" }
};

const EditorAirPreset *
editor_towing_presets (const gchar *type,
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

/* editor_air_number() has no answer for a switch: no boolean turns into a double */
static gboolean
is_on (LrgComponentDesc *desc,
       const gchar      *property,
       gboolean          otherwise)
{
	const GValue *stored = lrg_component_desc_get_value (desc, property);

	if (stored == NULL)
		return otherwise;
	if (G_VALUE_HOLDS_BOOLEAN (stored))
		return g_value_get_boolean (stored);
	return G_VALUE_HOLDS_STRING (stored) && g_value_get_string (stored) != NULL
	       && (g_ascii_strcasecmp (g_value_get_string (stored), "true") == 0 || strcmp (g_value_get_string (stored), "1") == 0);
}

/* ==== where they lead ==== */

/* the first node upwards that has a body; NULL for none */
static LrgNode *
holder_of (LrgNode *node)
{
	for (; node != NULL; node = lrg_node_get_parent (node))
		if (lrg_node_get_physics (node) != NULL || lrg_node_find_component (node, "rigid-body3d") != NULL)
			return node;
	return NULL;
}

static LrgNode *
target_of (LrgNode          *node,
           LrgComponentDesc *desc)
{
	const gchar *guid = editor_air_word (desc, "target-guid", "");
	LrgNode     *root = node;

	if (*guid == '\0')
		return NULL;
	while (lrg_node_get_parent (root) != NULL)
		root = lrg_node_get_parent (root);
	return lrg_node_find_by_guid (root, guid);
}

static void
place_of (LrgNode          *node,
          LrgComponentDesc *desc,
          const gchar      *which,
          gfloat           *out)
{
	static const gchar *const from[3] = { "from-x", "from-y", "from-z" }, *const to[3] = { "to-x", "to-y", "to-z" };
	const gchar *const       *names = strcmp (which, "from") == 0 ? from : to;
	gfloat                    at[3], m[16];
	guint                     k;

	for (k = 0; k < 3; k++)
		at[k] = (gfloat) editor_air_number (desc, names[k]);
	if (node == NULL)
	{
		memcpy (out, at, sizeof at);
		return;
	}
	lrg_editor_node_get_world_matrix (node, m);
	lrg_editor_math_transform_point (m, at, out);
}

static gdouble
apart (const gfloat *a,
       const gfloat *b)
{
	return sqrt ((gdouble) ((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])));
}

typedef struct
{
	LrgDebugDraw *draw;
} Drawing;

static gboolean
draw_node (LrgNode  *node,
           gpointer  data)
{
	static const GrlColor rope = { 240, 170, 60, 255 }, hold = { 120, 220, 120, 255 };
	Drawing              *to = data;
	GPtrArray            *components = lrg_node_get_components (node);
	guint                 i;

	for (i = 0; i < components->len; i++)
	{
		LrgComponentDesc *desc = g_ptr_array_index (components, i);
		const gchar      *type = lrg_component_desc_get_type_name (desc);
		LrgNode          *target;
		gfloat            a[3], b[3];
		GrlVector3        from, end;

		if (!editor_towing_is_type (type))
			continue;
		target = target_of (node, desc);
		if (strcmp (type, "tow-anchor3d") == 0)
		{
			const GrlVector3 up = { 0.0f, 1.0f, 0.0f };
			gfloat           m[16];

			lrg_editor_node_get_world_matrix (node, m);
			from.x = m[12];
			from.y = m[13];
			from.z = m[14];
			lrg_debug_draw_circle (to->draw, &from, &up, 0.3f, &hold, 0.0f);
			lrg_debug_draw_text (to->draw, &from, editor_air_word (desc, "kind", "tree"), &hold, 0.0f);
			continue;
		}
		if (*editor_air_word (desc, "target-guid", "") != '\0' && target == NULL)
			continue;
		if (strcmp (type, "coupling3d") == 0 && target == NULL)
			continue;
		place_of (node, desc, "from", a);
		place_of (target, desc, "to", b);
		from.x = a[0];
		from.y = a[1];
		from.z = a[2];
		end.x = b[0];
		end.y = b[1];
		end.z = b[2];
		lrg_debug_draw_line (to->draw, &from, &end, &rope, 0.0f);
		lrg_debug_draw_sphere (to->draw, &from, 0.04f, &rope, 0.0f);
		lrg_debug_draw_sphere (to->draw, &end, 0.04f, &rope, 0.0f);
	}
	return TRUE;
}

void
editor_towing_draw (LrgEditor    *editor,
                    LrgDebugDraw *draw)
{
	LrgLevel *level = lrg_editor_get_level (editor);
	Drawing   to = { draw };

	if (level != NULL && lrg_level_get_root (level) != NULL)
		(void) lrg_node_foreach (lrg_level_get_root (level), draw_node, &to);
}

/* ==== what will not work ==== */

typedef struct
{
	LrgEditor   *editor;
	const gchar *project_dir;
	GArray      *out;
} Checking;

static void
check_coupling (Checking         *is,
                LrgNode          *node,
                LrgComponentDesc *desc,
                LrgNode          *trailer)
{
	const gchar                  *name = lrg_node_get_name (node);
	LrgNode                      *ahead = editor_vehicle_of (node), *behind = editor_vehicle_of (trailer);
	g_autoptr(LrgMotorVehicleDef) tows = ahead != NULL ? editor_vehicle_load (is->editor, is->project_dir, ahead, NULL, NULL) : NULL;
	g_autoptr(LrgMotorVehicleDef) towed = behind != NULL ? editor_vehicle_load (is->editor, is->project_dir, behind, NULL, NULL) : NULL;
	const gboolean                own = is_on (desc, "own-places", FALSE);
	LrgCouplingSpec               spec;
	LrgCouplingKind               kind;
	gfloat                        a[3], b[3], m[16], at[3], there[3];
	gdouble                       off;

	if (behind == NULL)
		editor_vehicle_find_fault (is->out, EDITOR_VEHICLE_INFO, "no-trailer-file", node, "%s tows %s, which is no motor-vehicle3d: it has no brakes and no lamps", name, lrg_node_get_name (trailer));
	if (!own && ((tows != NULL && !lrg_motor_vehicle_def_get_tows (tows, at, &kind)) || tows == NULL))
	{
		editor_vehicle_find_fault (is->out, EDITOR_VEHICLE_WARNING, "no-hitch", node, "The file of %s does not say where its hitch is (tows: {hitch: [x, y, z]}), so from-x to from-z count", name);
		tows = NULL;
	}
	if (!own && (towed == NULL || !lrg_motor_vehicle_def_get_towed (towed, there, &spec)))
	{
		if (behind != NULL)
			editor_vehicle_find_fault (is->out, EDITOR_VEHICLE_WARNING, "no-hitch", trailer, "The file of %s does not say where it is towed (towed: {hitch: [x, y, z]}), so to-x to to-z count",
			                           lrg_node_get_name (trailer));
		towed = NULL;
	}
	if (own || tows == NULL || towed == NULL)
		return;
	if (kind != spec.kind)
		editor_vehicle_find_fault (is->out, EDITOR_VEHICLE_WARNING, "hitch-kinds", node, "%s and %s have couplings of different kinds; that of the trailer counts", name, lrg_node_get_name (trailer));
	lrg_editor_node_get_world_matrix (ahead, m);
	lrg_editor_math_transform_point (m, at, a);
	lrg_editor_node_get_world_matrix (behind, m);
	lrg_editor_math_transform_point (m, there, b);
	off = apart (a, b);
	if (off > spec.reach && is_on (desc, "locked", TRUE))
		editor_vehicle_find_fault (is->out, EDITOR_VEHICLE_WARNING, "hitch-apart", node, "The hitch of %s is %.2f m from %s, and it closes from %.2f m: move the trailer by %.2f, %.2f, %.2f", name, off,
		                           lrg_node_get_name (behind), spec.reach, (gdouble) (a[0] - b[0]), (gdouble) (a[1] - b[1]), (gdouble) (a[2] - b[2]));
}

static gboolean
check_node (LrgNode  *node,
            gpointer  data)
{
	Checking    *is = data;
	GPtrArray   *components = lrg_node_get_components (node);
	const gchar *name = lrg_node_get_name (node);
	guint        i;

	for (i = 0; i < components->len; i++)
	{
		LrgComponentDesc *desc = g_ptr_array_index (components, i);
		const gchar      *type = lrg_component_desc_get_type_name (desc);
		LrgNode          *holder = holder_of (node), *target;
		gfloat            a[3], b[3];
		gdouble           way, rope;

		if (!editor_towing_is_type (type))
			continue;
		if (strcmp (type, "tow-anchor3d") == 0)
		{
			if (holder != NULL)
				editor_vehicle_find_fault (is->out, EDITOR_VEHICLE_WARNING, "anchor-body", node, "%s has a body or is below one: a rope pulls at that, and the anchor is not asked", name);
			continue;
		}
		if (holder == NULL)
		{
			editor_vehicle_find_fault (is->out, EDITOR_VEHICLE_ERROR, "tow-no-body", node, "The %s of %s pulls at nothing: put it on something that has a body, or below that", type, name);
			continue;
		}
		target = target_of (node, desc);
		if (target == NULL && (*editor_air_word (desc, "target-guid", "") != '\0' || strcmp (type, "coupling3d") == 0))
		{
			editor_vehicle_find_fault (is->out, EDITOR_VEHICLE_ERROR, "tow-no-target", node, "The %s of %s leads to nothing: no node has the GUID in target-guid", type, name);
			continue;
		}
		if (target != NULL && holder_of (target) == holder)
		{
			editor_vehicle_find_fault (is->out, EDITOR_VEHICLE_ERROR, "tow-same", node, "Both ends of the %s of %s are on %s", type, name, lrg_node_get_name (holder));
			continue;
		}
		if (strcmp (type, "coupling3d") == 0)
		{
			if (holder_of (target) == NULL)
				editor_vehicle_find_fault (is->out, EDITOR_VEHICLE_ERROR, "tow-no-body", target, "%s has no body, so it cannot be towed", lrg_node_get_name (target));
			else
				check_coupling (is, node, desc, target);
			continue;
		}
		place_of (node, desc, "from", a);
		place_of (target, desc, "to", b);
		way = apart (a, b) * MAX (editor_air_number (desc, "falls"), 1.0);
		if (strcmp (type, "vehicle-winch3d") == 0)
		{
			rope = editor_air_number (desc, "rope-length") > 0.0 ? editor_air_number (desc, "rope-length") : ROPE;
			if (way > rope && is_on (desc, "hooked", FALSE))
				editor_vehicle_find_fault (is->out, EDITOR_VEHICLE_ERROR, "rope-short", node, "It is %.1f m to where the winch of %s is hooked on, and it has %.1f m of rope", way, name, rope);
			continue;
		}
		rope = editor_air_number (desc, "length");
		if (rope > 0.0 && way > 1.02 * rope && editor_air_number (desc, "tighten") <= 0.0 && is_on (desc, "hooked", TRUE))
			editor_vehicle_find_fault (is->out, EDITOR_VEHICLE_WARNING, "rope-short", node, "The rope of %s is %.2f m long and has to reach %.2f m: it begins with a jerk, or breaks", name, rope, way);
	}
	return TRUE;
}

void
editor_towing_check (LrgEditor   *editor,
                     const gchar *project_dir,
                     LrgNode     *below,
                     GArray      *out)
{
	Checking is = { editor, project_dir, out };

	(void) lrg_node_foreach (below, check_node, &is);
}

/* ==== things to add ==== */

static const EditorTowingItem items[] = {
	{ "towing-tree", "Tree to Hook on", "Tree", "Holds a rope as well as its roots do", "tow-anchor3d:kind=tree" },
	{ "towing-rock", "Rock to Hook on", "Rock", "2 t: holds until it slides", "tow-anchor3d:kind=rock;mass=2000" },
	{ "towing-pickets", "Pickets", "Pickets", "Six of them in the ground, one behind the other", "tow-anchor3d:kind=pickets;pickets=6" },
	{ "towing-log", "Buried Log", "Buried Log", "Holds the most where nothing grows", "tow-anchor3d:kind=deadman" },
	{ "towing-strap", "Towing Strap", "Strap", "From the selected vehicle to what is selected with it", "tow-line3d:kind=strap" },
	{ "towing-rope", "Kinetic Rope", "Rope", "Stretches and pulls out what is stuck", "tow-line3d:kind=kinetic" },
	{ "towing-winch", "Winch", "Winch", "3.6 t, on the selected vehicle; its rope goes to what is selected with it", "vehicle-winch3d:rope-kind=synthetic" },
	{ "towing-coupling", "Coupling", NULL, "Hitches the trailer that is selected with a vehicle, and moves it there", "coupling3d:locked=TRUE" }
};

const EditorTowingItem *
editor_towing_items (guint *out_n)
{
	*out_n = G_N_ELEMENTS (items);
	return items;
}

/* what is selected besides what is below @holder, the first; NULL for none */
static LrgNode *
selected_beside (LrgEditor *editor,
                 LrgNode   *holder)
{
	g_autoptr(GPtrArray) roots = lrg_editor_get_selected_roots (editor);
	guint                i;

	for (i = 0; roots != NULL && i < roots->len; i++)
		if (g_ptr_array_index (roots, i) != holder && holder_of (g_ptr_array_index (roots, i)) != holder)
			return g_ptr_array_index (roots, i);
	return NULL;
}

/* moves a trailer to where its hitch is that of @puller, when the files of both say where */
static void
bring_to_hitch (LrgEditor   *editor,
                const gchar *project_dir,
                LrgNode     *puller,
                LrgNode     *trailer)
{
	g_autoptr(LrgMotorVehicleDef) tows = editor_vehicle_load (editor, project_dir, puller, NULL, NULL);
	g_autoptr(LrgMotorVehicleDef) towed = editor_vehicle_load (editor, project_dir, trailer, NULL, NULL);
	LrgCouplingSpec               spec;
	LrgCouplingKind               kind;
	LrgNode                      *above = lrg_node_get_parent (trailer);
	const gfloat                  origin[3] = { 0.0f, 0.0f, 0.0f };
	gfloat                        at[3], there[3], a[3], b[3], place[3], m[16];
	guint                         k;

	/* below a node that is turned a way in the level is another one: leave it */
	if (tows == NULL || towed == NULL || (above != NULL && lrg_node_get_parent (above) != NULL)
	    || !lrg_motor_vehicle_def_get_tows (tows, at, &kind) || !lrg_motor_vehicle_def_get_towed (towed, there, &spec))
		return;
	lrg_editor_node_get_world_matrix (puller, m);
	lrg_editor_math_transform_point (m, at, a);
	lrg_editor_node_get_world_matrix (trailer, m);
	lrg_editor_math_transform_point (m, there, b);
	lrg_editor_math_transform_point (m, origin, place);
	for (k = 0; k < 3; k++)
		place[k] += a[k] - b[k];
	lrg_editor_transform_node (editor, trailer, place, NULL, NULL, FALSE);
}

LrgNode *
editor_towing_create (LrgEditor    *editor,
                      const gchar  *project_dir,
                      const gchar  *id,
                      const gfloat *at,
                      LrgNode      *parent,
                      GError      **error)
{
	static const gfloat     none[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	const EditorTowingItem *item = NULL;
	LrgNode                *holder, *other;
	g_autoptr(LrgNode)      node = NULL;
	g_autofree gchar       *parts = NULL;
	guint                   i;

	for (i = 0; i < G_N_ELEMENTS (items); i++)
		if (g_strcmp0 (items[i].id, id) == 0)
			item = &items[i];
	if (item == NULL || lrg_editor_get_level (editor) == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, item == NULL ? "There is no towing part '%s'" : "Open a level first, to put '%s' into it", id);
		return NULL;
	}
	if (g_str_has_prefix (item->parts, "tow-anchor3d"))
	{
		static const gfloat trunk[3] = { 0.2f, -1.0f, 3.0f }, stone[3] = { 1.1f, 0.7f, 1.0f }, stake[3] = { 0.03f, -1.0f, 0.8f };
		static const gfloat bark[4] = { 0.36f, 0.26f, 0.17f, 1.0f }, grey[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
		const gfloat       *box = strcmp (id, "towing-tree") == 0 ? trunk : strcmp (id, "towing-rock") == 0 ? stone : strcmp (id, "towing-pickets") == 0 ? stake : none;

		node = editor_air_make_node (item->name, item->parts, none, none);
		if (box != none)
		{
			g_autoptr(LrgNode) look = editor_air_make_node ("look", "", box, box == stone ? grey : bark);

			/* a box has its middle, and the place of an anchor is on the ground */
			lrg_node_set_location_xyz (look, 0.0f, 0.5f * (box[1] < 0.0f ? box[2] : box[1]), 0.0f);
			lrg_node_add_child (node, look);
		}
		lrg_node_set_location_xyz (node, at[0], at[1], at[2]);
		lrg_editor_begin_group (editor, "Add an Anchor");
		lrg_editor_insert_node (editor, node, parent, -1);
		lrg_editor_end_group (editor);
		return node;         /* the level holds it */
	}
	holder = holder_of (parent != NULL ? parent : lrg_editor_selection_get_primary (lrg_editor_get_selection (editor)));
	if (holder == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Select the vehicle that gets the %s first", item->label);
		return NULL;
	}
	other = selected_beside (editor, holder);
	if (strcmp (id, "towing-coupling") == 0)
	{
		g_autoptr(LrgNode) made = NULL;

		if (other == NULL || holder_of (other) == NULL)
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Select the trailer, and %s last: both are needed for a coupling", lrg_node_get_name (holder));
			return NULL;
		}
		other = holder_of (other);
		parts = g_strdup_printf ("%s;target-guid=%s", item->parts, lrg_node_get_guid (other));
		made = editor_air_make_node ("made", parts, none, none);
		lrg_editor_begin_group (editor, "Couple a Trailer");
		bring_to_hitch (editor, project_dir, holder, other);
		lrg_editor_add_component (editor, holder, lrg_node_find_component (made, "coupling3d"));
		lrg_editor_end_group (editor);
		return holder;
	}
	/* one that leads to nothing yet is not hooked on */
	parts = other != NULL ? g_strdup_printf ("%s;hooked=TRUE;target-guid=%s", item->parts, lrg_node_get_guid (other)) : g_strdup_printf ("%s;hooked=FALSE", item->parts);
	node = editor_air_make_node (item->name, parts, none, none);
	lrg_editor_begin_group (editor, "Add a Rope or Winch");
	lrg_editor_insert_node (editor, node, holder, -1);
	lrg_editor_end_group (editor);
	return node;
}
