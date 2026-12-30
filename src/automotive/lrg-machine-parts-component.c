/* lrg-machine-parts-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The parts of a machine that follow others.  Only pictures are moved here, after the
 * bodies, joints, wheels and tracks have their places for the frame.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "../core/lrg-data-folders-private.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-look-private.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-machine-parts-component.h"
#include "lrg-machine-parts-private.h"
#include "lrg-motor-vehicle-component.h"
#include "lrg-track-drive-component.h"

#define MOST_CIRCLES 24u
#define MOST_SHOES   400u
#define MOST_SOURCES 4u
#define LEANS        0.28f          /* rad of a lever that is all the way over */
#define FINAL_DRIVE  4.0f           /* a shaft turns that much faster than its wheels; a guess */

/* A node of the machine.  Weak: a game may take a part away. */
typedef struct
{
	LrgEntity3D *entity;
} Ref;

typedef struct
{
	Ref barrel;
	Ref rod;
} Rod;

/* Four bars: a rocker on one part, a link on another, and the pin where they meet */
typedef struct
{
	Ref    rocker;
	Ref    link;
	gfloat arm;                     /* m from the rocker's pin to the meeting pin */
	gfloat bar;                     /* m from the link's pin to it */
	gfloat rocker_way;              /* rad of both as modelled */
	gfloat link_way;
	gfloat side;                    /* of the line between the two pins on which they meet */
} Link;

typedef struct
{
	guint  side;                    /* 0 left */
	guint  n;                       /* circles */
	Ref    wheels[MOST_CIRCLES];
	gfloat rolls[MOST_CIRCLES];     /* rad for each m that the chain goes */
	gfloat stands[MOST_CIRCLES][4]; /* how the wheel stands before it turns */
	gfloat x[MOST_CIRCLES], y[MOST_CIRCLES], radius[MOST_CIRCLES];
	gfloat out_x[MOST_CIRCLES], out_y[MOST_CIRCLES];
	gfloat begins[MOST_CIRCLES], arc[MOST_CIRCLES], line[MOST_CIRCLES];
	gfloat length;
	gfloat pitch;
	gfloat offset;
	gfloat z;
	guint  count;
	Ref    node;
	Ref   *shoes;                   /* @count of them; the first is that of the model */
	gdouble was;                    /* m that it had gone when it was laid */
	gboolean laid;
} Chain;

typedef struct
{
	Ref    node;
	Ref    hubs[2];
	gfloat at[3];
} Axle;

typedef struct
{
	Ref      node;
	Ref      to;
	gfloat   point[3];              /* in the frame of @to */
	gfloat   length;
	gboolean aims;
	gboolean turns;
} Stretched;

/* What a lever shows: a number of some part, from -1 to 1 */
typedef struct
{
	Ref          part;
	const gchar *name;              /* of the property, interned */
	gfloat       sign;
} Source;

typedef struct
{
	Ref    node;
	Source from[2][MOST_SOURCES];   /* ahead, to the right */
	guint  n[2];
} Lever;

struct _LrgMachinePartsComponent
{
	LrgComponent parent_instance;

	gchar       *file;
	LrgWorld3D  *home;
	gboolean     tried;
	gboolean     read;

	GArray      *rods;
	GArray      *links;
	GArray      *chains;
	GArray      *axles;
	GArray      *stretched;
	GArray      *levers;
};

G_DEFINE_FINAL_TYPE (LrgMachinePartsComponent, lrg_machine_parts_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_FILE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==== nodes ==== */

static void
set_ref (Ref         *ref,
         LrgEntity3D *entity)
{
	if (ref->entity != NULL)
		g_object_remove_weak_pointer (G_OBJECT (ref->entity), (gpointer *) &ref->entity);
	ref->entity = entity;
	if (entity != NULL)
		g_object_add_weak_pointer (G_OBJECT (entity), (gpointer *) &ref->entity);
}

/* The arrays do not move once they are filled, so weak pointers into them hold */
static void
drop_parts (LrgMachinePartsComponent *self)
{
	guint i, k;

	for (i = 0; i < self->rods->len; i++)
	{
		set_ref (&g_array_index (self->rods, Rod, i).barrel, NULL);
		set_ref (&g_array_index (self->rods, Rod, i).rod, NULL);
	}
	for (i = 0; i < self->links->len; i++)
	{
		set_ref (&g_array_index (self->links, Link, i).rocker, NULL);
		set_ref (&g_array_index (self->links, Link, i).link, NULL);
	}
	for (i = 0; i < self->chains->len; i++)
	{
		Chain *is = &g_array_index (self->chains, Chain, i);

		for (k = 0; k < is->n; k++)
			set_ref (&is->wheels[k], NULL);
		for (k = 0; is->shoes != NULL && k < is->count; k++)
		{
			LrgEntity3D *shoe = is->shoes[k].entity;

			set_ref (&is->shoes[k], NULL);
			/* those that we made go again */
			if (k > 0 && shoe != NULL && lrg_entity3d_get_parent (shoe) != NULL)
				lrg_entity3d_remove_child (lrg_entity3d_get_parent (shoe), shoe);
		}
		g_clear_pointer (&is->shoes, g_free);
		set_ref (&is->node, NULL);
	}
	for (i = 0; i < self->axles->len; i++)
	{
		set_ref (&g_array_index (self->axles, Axle, i).node, NULL);
		for (k = 0; k < 2u; k++)
			set_ref (&g_array_index (self->axles, Axle, i).hubs[k], NULL);
	}
	for (i = 0; i < self->stretched->len; i++)
	{
		set_ref (&g_array_index (self->stretched, Stretched, i).node, NULL);
		set_ref (&g_array_index (self->stretched, Stretched, i).to, NULL);
	}
	for (i = 0; i < self->levers->len; i++)
	{
		Lever *is = &g_array_index (self->levers, Lever, i);

		set_ref (&is->node, NULL);
		for (k = 0; k < 2u * MOST_SOURCES; k++)
			set_ref (&is->from[k / MOST_SOURCES][k % MOST_SOURCES].part, NULL);
	}
	g_array_set_size (self->levers, 0);
	g_array_set_size (self->rods, 0);
	g_array_set_size (self->links, 0);
	g_array_set_size (self->chains, 0);
	g_array_set_size (self->axles, 0);
	g_array_set_size (self->stretched, 0);
	self->tried = self->read = FALSE;
}

/* ==== the file ==== */

static gchar *
find_file (const gchar *path)
{
	g_autoptr(GPtrArray) folders = NULL;
	g_autofree gchar    *name = NULL;
	guint                i;

	if (strpbrk (path, "./\\") != NULL)
		return g_strdup (path);
	folders = _lrg_data_folders ("LRG_VEHICLE_PATH", "vehicles");
	name = g_strconcat (path, ".machine.yaml", NULL);
	for (i = 0; i < folders->len; i++)
	{
		g_autofree gchar *file = g_build_filename (g_ptr_array_index (folders, i), path, name, NULL);

		if (g_file_test (file, G_FILE_TEST_IS_REGULAR))
			return g_steal_pointer (&file);
	}
	return g_strdup (name);
}

static YamlSequence *
get_list (YamlMapping *map,
          const gchar *key)
{
	YamlNode *node = yaml_mapping_get_member (map, key);

	return node != NULL && yaml_node_get_node_type (node) == YAML_NODE_SEQUENCE ? yaml_node_get_sequence (node) : NULL;
}

/* Item @index of a list of maps, NULL after the last one or where it is no map */
static YamlMapping *
get_item (YamlSequence *list,
          guint         index)
{
	YamlNode *node = list != NULL && index < yaml_sequence_get_length (list) ? yaml_sequence_get_element (list, index) : NULL;

	return node != NULL && yaml_node_get_node_type (node) == YAML_NODE_MAPPING ? yaml_node_get_mapping (node) : NULL;
}

static guint
get_length (YamlSequence *list)
{
	return list != NULL ? yaml_sequence_get_length (list) : 0;
}

static gfloat
get_number (YamlMapping *map,
            const gchar *key)
{
	const gdouble is = yaml_mapping_has_member (map, key) ? yaml_mapping_get_double_member (map, key) : 0.0;

	return fabs (is) < 1e6 ? (gfloat) is : 0.0f;
}

static gboolean
get_point (YamlMapping *map,
           const gchar *key,
           gfloat      *out)
{
	YamlSequence *list = get_list (map, key);
	guint         i;

	if (get_length (list) != 3)
		return FALSE;
	for (i = 0; i < 3u; i++)
	{
		const gdouble is = yaml_node_get_double (yaml_sequence_get_element (list, i));

		if (!(fabs (is) < 1e6))
			return FALSE;
		out[i] = (gfloat) is;
	}
	return TRUE;
}

static LrgEntity3D *
find_node (LrgMachinePartsComponent *self,
           const gchar              *name)
{
	LrgEntity3D *root = lrg_component_get_entity (LRG_COMPONENT (self));

	return name != NULL ? lrg_entity3d_find_child (root, name, TRUE) : NULL;
}

static LrgEntity3D *
get_node (LrgMachinePartsComponent *self,
          YamlMapping              *map,
          const gchar              *key)
{
	return yaml_mapping_has_member (map, key) ? find_node (self, yaml_mapping_get_string_member (map, key)) : NULL;
}

/* Works out the arcs on the circles and the lines between them */
static gboolean
measure_way (Chain *is)
{
	guint i;

	for (i = 0; i < is->n; i++)
	{
		const guint  k = (i + 1) % is->n;
		const gfloat far = hypotf (is->x[k] - is->x[i], is->y[k] - is->y[i]);
		const gfloat lean = (is->radius[i] - is->radius[k]) / far;
		gfloat       dx, dy, up;

		if (!(far > 1e-3f) || !(fabsf (lean) < 0.999f))
			return FALSE;
		dx = (is->x[k] - is->x[i]) / far;
		dy = (is->y[k] - is->y[i]) / far;
		up = sqrtf (1.0f - lean * lean);
		is->out_x[i] = dx * lean - dy * up;
		is->out_y[i] = dy * lean + dx * up;
		is->line[i] = far * up;
	}
	is->length = 0.0f;
	for (i = 0; i < is->n; i++)
	{
		const guint k = (i + is->n - 1) % is->n;
		gfloat      turn;

		is->begins[i] = atan2f (is->out_y[k], is->out_x[k]);
		turn = is->begins[i] - atan2f (is->out_y[i], is->out_x[i]);
		if (turn < 0.0f)
			turn += 2.0f * (gfloat) G_PI;
		/* nearly all round: it only touches this one */
		is->arc[i] = turn > 6.2f ? 0.0f : turn * is->radius[i];
		is->length += is->arc[i] + is->line[i];
	}
	return is->length > 0.0f;
}

/* Where a pin is that has gone so far from the start of the arc on the first circle */
static void
walk (const Chain *is,
      gfloat       gone,
      gfloat      *out)
{
	guint i;

	for (i = 0; ; i++)
	{
		if (gone <= is->arc[i])
		{
			out[0] = is->x[i] + is->radius[i] * cosf (is->begins[i] - gone / is->radius[i]);
			out[1] = is->y[i] + is->radius[i] * sinf (is->begins[i] - gone / is->radius[i]);
			return;
		}
		gone -= is->arc[i];
		if (gone <= is->line[i] || i + 1u == is->n)
		{
			out[0] = is->x[i] + is->radius[i] * is->out_x[i] + is->out_y[i] * gone;
			out[1] = is->y[i] + is->radius[i] * is->out_y[i] - is->out_x[i] * gone;
			return;
		}
		gone -= is->line[i];
	}
}

/* As many shoes as the chain has, each a copy of the one below its node */
static void
make_shoes (Chain *is)
{
	LrgEntity3D  *first = is->node.entity != NULL && lrg_entity3d_get_n_children (is->node.entity) > 0 ? lrg_entity3d_get_child (is->node.entity, 0) : NULL;
	LrgComponent *look = first != NULL ? lrg_entity3d_get_component (first, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	guint         i;

	if (look == NULL)
		return;
	is->shoes = g_new0 (Ref, is->count);
	set_ref (&is->shoes[0], first);
	for (i = 1; i < is->count; i++)
	{
		g_autoptr(LrgEntity3D)              shoe = lrg_entity3d_new ();
		g_autoptr(LrgMeshRendererComponent) copy = lrg_mesh_renderer_component_new ();
		LrgMeshRendererComponent           *of = LRG_MESH_RENDERER_COMPONENT (look);
		const LrgMeshData                  *mesh = lrg_mesh_renderer_component_get_mesh_data (of);
		LrgAssetManager                    *assets = lrg_mesh_renderer_component_get_asset_manager (of);

		if (assets != NULL)
			lrg_mesh_renderer_component_set_asset_manager (copy, assets);
		if (mesh != NULL)
			lrg_mesh_renderer_component_set_mesh_data (copy, mesh);
		else
			lrg_mesh_renderer_component_set_mesh_asset (copy, lrg_mesh_renderer_component_get_mesh_asset (of));
		lrg_mesh_renderer_component_set_material (copy, lrg_mesh_renderer_component_get_material (of));
		lrg_entity3d_add_component (shoe, LRG_COMPONENT (copy));
		lrg_entity3d_add_child (is->node.entity, shoe);
		set_ref (&is->shoes[i], shoe);
	}
}

static void
read_chain (LrgMachinePartsComponent *self,
            YamlMapping              *map,
            Chain                    *is)
{
	YamlSequence *circles = get_list (map, "circles");
	const gfloat  teeth = get_number (map, "teeth"), count = get_number (map, "count");
	guint         i;

	is->side = g_strcmp0 (yaml_mapping_has_member (map, "side") ? yaml_mapping_get_string_member (map, "side") : NULL, "right") == 0 ? 1 : 0;
	is->n = 0;
	is->pitch = get_number (map, "pitch");
	is->offset = get_number (map, "offset");
	is->z = get_number (map, "z");
	if (get_length (circles) < 2 || get_length (circles) > MOST_CIRCLES || !(is->pitch > 1e-3f) || !(teeth >= 1.0f) || !(count >= 2.0f) || count > (gfloat) MOST_SHOES)
	{
		g_warning ("machine-parts3d: a track needs 2 to %u circles, a pitch, teeth and 2 to %u shoes", MOST_CIRCLES, MOST_SHOES);
		return;
	}
	is->count = (guint) count;
	for (i = 0; i < get_length (circles); i++)
	{
		YamlMapping *circle = get_item (circles, i);

		if (circle == NULL || !(get_number (circle, "radius") > 1e-3f))
		{
			is->n = 0;
			break;
		}
		is->x[i] = get_number (circle, "x");
		is->y[i] = get_number (circle, "y");
		is->radius[i] = get_number (circle, "radius");
		is->n = i + 1u;
	}
	if (is->n < 2 || !measure_way (is))
	{
		g_warning ("machine-parts3d: the circles of a track cannot have a chain round them");
		is->n = 0;
		return;
	}
	for (i = 0; i < is->n; i++)
	{
		LrgEntity3D *wheel = get_node (self, get_item (circles, i), "node");

		if (wheel == NULL)
			continue;
		set_ref (&is->wheels[i], wheel);
		lrg_entity3d_get_rotation (wheel, is->stands[i]);
		is->rolls[i] = i == 0 ? -2.0f * (gfloat) G_PI / (teeth * is->pitch) : -1.0f / is->radius[i];
		/* one that was turned round for its side has its z the other way */
		if (1.0f - 2.0f * (is->stands[i][0] * is->stands[i][0] + is->stands[i][1] * is->stands[i][1]) < 0.0f)
			is->rolls[i] = -is->rolls[i];
	}
	set_ref (&is->node, get_node (self, map, "node"));
	make_shoes (is);
}

/* "lift-cylinder-barrel.lever", ".left" of the machine itself, "-..." the other way round */
static guint
read_sources (LrgMachinePartsComponent *self,
              YamlSequence             *list,
              Source                   *out)
{
	guint i, n = 0;

	if (get_length (list) > MOST_SOURCES)
		g_warning ("machine-parts3d: a lever shows no more than %u things a way", MOST_SOURCES);
	for (i = 0; i < get_length (list) && n < MOST_SOURCES; i++)
	{
		const gchar      *text = yaml_node_get_string (yaml_sequence_get_element (list, i));
		const gchar      *dot = text != NULL ? strrchr (text, '.') : NULL;
		g_autofree gchar *name = NULL;
		LrgEntity3D      *part;

		if (dot == NULL)
			continue;
		out[n].sign = text[0] == '-' ? -1.0f : 1.0f;
		text += text[0] == '-' ? 1 : 0;
		name = g_strndup (text, (gsize) (dot - text));
		part = name[0] == '\0' ? lrg_component_get_entity (LRG_COMPONENT (self)) : find_node (self, name);
		if (part == NULL)
			continue;
		out[n].name = g_intern_string (dot + 1);
		set_ref (&out[n].part, part);
		n++;
	}
	return n;
}

static void
read_file (LrgMachinePartsComponent *self)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	g_autoptr(GError)     error = NULL;
	g_autofree gchar     *path = NULL;
	YamlNode             *root;
	YamlMapping          *map;
	YamlSequence         *list;
	guint                 i, k;

	self->tried = TRUE;
	if (self->file == NULL || self->file[0] == '\0')
		return;
	path = find_file (self->file);
	if (!yaml_parser_load_from_file (parser, path, &error))
	{
		g_warning ("machine-parts3d: %s: %s", path, error->message);
		return;
	}
	root = yaml_parser_get_root (parser);
	if (root == NULL || yaml_node_get_node_type (root) != YAML_NODE_MAPPING)
	{
		g_warning ("machine-parts3d: %s has no parts in it", path);
		return;
	}
	map = yaml_node_get_mapping (root);

	/* all sizes first, for the weak pointers */
	g_array_set_size (self->rods, get_length (get_list (map, "cylinders")));
	g_array_set_size (self->links, get_length (get_list (map, "links")));
	g_array_set_size (self->chains, get_length (get_list (map, "tracks")));
	g_array_set_size (self->axles, get_length (get_list (map, "axles")));
	g_array_set_size (self->stretched, get_length (get_list (map, "stretched")));
	g_array_set_size (self->levers, get_length (get_list (map, "levers")));

	list = get_list (map, "cylinders");
	for (i = 0; i < self->rods->len; i++)
	{
		Rod         *is = &g_array_index (self->rods, Rod, i);
		YamlMapping *item = get_item (list, i);

		if (item == NULL)
			continue;
		set_ref (&is->barrel, get_node (self, item, "barrel"));
		set_ref (&is->rod, get_node (self, item, "rod"));
	}
	list = get_list (map, "links");
	for (i = 0; i < self->links->len; i++)
	{
		Link        *is = &g_array_index (self->links, Link, i);
		YamlMapping *item = get_item (list, i);
		gfloat       a[3], b[3], m[3];

		if (item == NULL || !get_point (item, "rocker-at", a) || !get_point (item, "link-at", b) || !get_point (item, "meets", m))
			continue;
		is->arm = hypotf (m[0] - a[0], m[1] - a[1]);
		is->bar = hypotf (m[0] - b[0], m[1] - b[1]);
		is->rocker_way = atan2f (m[1] - a[1], m[0] - a[0]);
		is->link_way = atan2f (m[1] - b[1], m[0] - b[0]);
		is->side = (b[0] - a[0]) * (m[1] - a[1]) - (b[1] - a[1]) * (m[0] - a[0]) < 0.0f ? -1.0f : 1.0f;
		set_ref (&is->rocker, get_node (self, item, "rocker"));
		set_ref (&is->link, get_node (self, item, "link"));
	}
	list = get_list (map, "tracks");
	for (i = 0; i < self->chains->len; i++)
	{
		YamlMapping *item = get_item (list, i);

		if (item != NULL)
			read_chain (self, item, &g_array_index (self->chains, Chain, i));
	}
	list = get_list (map, "axles");
	for (i = 0; i < self->axles->len; i++)
	{
		Axle         *is = &g_array_index (self->axles, Axle, i);
		YamlMapping  *item = get_item (list, i);
		YamlSequence *hubs = item != NULL ? get_list (item, "hubs") : NULL;

		if (item == NULL || !get_point (item, "at", is->at) || get_length (hubs) != 2)
			continue;
		set_ref (&is->node, get_node (self, item, "node"));
		for (k = 0; k < 2u; k++)
			set_ref (&is->hubs[k], find_node (self, yaml_node_get_string (yaml_sequence_get_element (hubs, k))));
	}
	list = get_list (map, "stretched");
	for (i = 0; i < self->stretched->len; i++)
	{
		Stretched   *is = &g_array_index (self->stretched, Stretched, i);
		YamlMapping *item = get_item (list, i);
		LrgEntity3D *to;

		if (item == NULL || !get_point (item, "to", is->point))
			continue;
		is->length = get_number (item, "length");
		is->aims = yaml_mapping_has_member (item, "aims") && yaml_mapping_get_boolean_member (item, "aims");
		is->turns = yaml_mapping_has_member (item, "turns") && yaml_mapping_get_boolean_member (item, "turns");
		to = get_node (self, item, "to-node");
		set_ref (&is->node, get_node (self, item, "node"));
		set_ref (&is->to, to);
		/* the file has the point in the machine; what it is on stands there unturned */
		for (k = 0; k < self->axles->len; k++)
		{
			const Axle *axle = &g_array_index (self->axles, Axle, k);
			guint       n;

			if (to != NULL && axle->node.entity == to)
				for (n = 0; n < 3u; n++)
					is->point[n] -= axle->at[n];
		}
		/* the same for a part that is stretched itself, as the spring on a walking beam */
		for (k = 0; k < self->stretched->len; k++)
		{
			YamlMapping *other = get_item (list, k);
			gfloat       from[3];
			guint        n;

			if (to != NULL && other != NULL && get_node (self, other, "node") == to && get_point (other, "from", from))
				for (n = 0; n < 3u; n++)
					is->point[n] -= from[n];
		}
	}
	list = get_list (map, "levers");
	for (i = 0; i < self->levers->len; i++)
	{
		Lever       *is = &g_array_index (self->levers, Lever, i);
		YamlMapping *item = get_item (list, i);

		if (item == NULL)
			continue;
		set_ref (&is->node, get_node (self, item, "node"));
		is->n[0] = read_sources (self, get_list (item, "ahead"), is->from[0]);
		is->n[1] = read_sources (self, get_list (item, "side"), is->from[1]);
	}
	self->read = TRUE;
}

/* ==== poses ==== */

static void
turn_about_z (gfloat  angle,
              gfloat *out)
{
	out[0] = out[1] = 0.0f;
	out[2] = sinf (0.5f * angle);
	out[3] = cosf (0.5f * angle);
}

static void
pose_link (const Link *is)
{
	LrgEntity3D *rocker = is->rocker.entity, *link = is->link.entity;
	LrgEntity3D *on;
	gfloat       a[3], b[3], world[3], q[4], far, reach, high, m[3];

	if (rocker == NULL || link == NULL || (on = lrg_entity3d_get_parent (rocker)) == NULL || lrg_entity3d_get_parent (link) == NULL)
		return;
	lrg_entity3d_get_position (rocker, a);
	if (lrg_entity3d_get_component (rocker, LRG_TYPE_RIGID_BODY_COMPONENT) == NULL)
	{
		/* where two circles cross, seen from what the rocker is on */
		lrg_entity3d_get_world_position (link, world);
		lrg_entity3d_inverse_transform_point (on, world, b);
		far = hypotf (b[0] - a[0], b[1] - a[1]);
		if (!(far > 1e-4f))
			return;
		reach = (is->arm * is->arm - is->bar * is->bar + far * far) / (2.0f * far);
		high = is->side * sqrtf (MAX (is->arm * is->arm - reach * reach, 0.0f));
		m[0] = a[0] + ((b[0] - a[0]) * reach - (b[1] - a[1]) * high) / far;
		m[1] = a[1] + ((b[1] - a[1]) * reach + (b[0] - a[0]) * high) / far;
		turn_about_z (atan2f (m[1] - a[1], m[0] - a[0]) - is->rocker_way, q);
		lrg_entity3d_set_rotation (rocker, q);
	}
	/* the pin at its end, as the rocker stands now */
	m[0] = is->arm * cosf (is->rocker_way);
	m[1] = is->arm * sinf (is->rocker_way);
	m[2] = 0.0f;
	lrg_entity3d_transform_point (rocker, m, world);
	lrg_entity3d_inverse_transform_point (lrg_entity3d_get_parent (link), world, m);
	lrg_entity3d_get_position (link, b);
	turn_about_z (atan2f (m[1] - b[1], m[0] - b[0]) - is->link_way, q);
	lrg_entity3d_set_rotation (link, q);
}

static void
pose_chain (Chain   *is,
            gdouble  gone)
{
	const gfloat first = is->length > 0.0f ? (gfloat) fmod ((gdouble) is->offset + gone, (gdouble) is->length) : 0.0f;
	gfloat       from[2], to[2];
	guint        i;

	if (is->n == 0 || (is->laid && gone == is->was))
		return;
	is->laid = TRUE;
	is->was = gone;
	for (i = 0; i < is->n; i++)
	{
		const gdouble angle = fmod (gone * (gdouble) is->rolls[i], 2.0 * G_PI);
		const gfloat  s = (gfloat) sin (0.5 * angle), c = (gfloat) cos (0.5 * angle);
		const gfloat *q = is->stands[i];
		const gfloat  turned[4] = { q[0] * c + q[1] * s, q[1] * c - q[0] * s, q[2] * c + q[3] * s, q[3] * c - q[2] * s };

		if (is->wheels[i].entity != NULL)
			lrg_entity3d_set_rotation (is->wheels[i].entity, turned);
	}
	if (is->shoes == NULL)
		return;
	for (i = 0; i <= is->count; i++)
	{
		gfloat pin = fmodf (first + (gfloat) i * is->pitch, is->length);

		if (pin < 0.0f)
			pin += is->length;
		walk (is, pin, to);
		if (i > 0 && is->shoes[i - 1u].entity != NULL)
		{
			const gfloat at[3] = { 0.5f * (from[0] + to[0]), 0.5f * (from[1] + to[1]), is->z };
			gfloat       q[4];

			turn_about_z (atan2f (to[1] - from[1], to[0] - from[0]), q);
			lrg_entity3d_set_position (is->shoes[i - 1u].entity, at);
			lrg_entity3d_set_rotation (is->shoes[i - 1u].entity, q);
		}
		memcpy (from, to, sizeof from);
	}
}

/* Between its hubs, which the wheels have put */
static void
pose_axle (const Axle *is)
{
	gfloat hubs[2][3], at[3], q[4] = { 0.0f, 0.0f, 0.0f, 1.0f }, lean;
	guint  i;

	if (is->node.entity == NULL || is->hubs[0].entity == NULL || is->hubs[1].entity == NULL)
		return;
	for (i = 0; i < 2u; i++)
		lrg_entity3d_get_position (is->hubs[i].entity, hubs[i]);
	lrg_entity3d_get_position (is->node.entity, at);
	at[1] = 0.5f * (hubs[0][1] + hubs[1][1]);
	lean = atan2f (hubs[0][1] - hubs[1][1], hubs[1][2] - hubs[0][2]);
	q[0] = sinf (0.5f * lean);
	q[3] = cosf (0.5f * lean);
	lrg_entity3d_set_position (is->node.entity, at);
	lrg_entity3d_set_rotation (is->node.entity, q);
}

static void
pose_stretched (LrgMachinePartsComponent *self,
                const Stretched          *is,
                gfloat                    turned)
{
	gfloat at[3], to[3], scale[3] = { 1.0f, 1.0f, 1.0f }, far;

	if (is->node.entity == NULL || is->to.entity == NULL)
		return;
	lrg_entity3d_get_world_position (is->node.entity, at);
	lrg_entity3d_transform_point (is->to.entity, is->point, to);
	far = sqrtf ((to[0] - at[0]) * (to[0] - at[0]) + (to[1] - at[1]) * (to[1] - at[1]) + (to[2] - at[2]) * (to[2] - at[2]));
	if (is->length > 1e-3f && far > 1e-3f)
		scale[is->aims ? 0 : 1] = far / is->length;
	if (is->aims)
	{
		/* its z along that of the machine: a shaft that turned has no better one */
		lrg_entity3d_set_rotation (is->node.entity, (const gfloat[4]) { 0.0f, 0.0f, 0.0f, 1.0f });
		_lrg_entity3d_look (is->node.entity, to);
		if (is->turns)
		{
			gfloat       q[4];
			const gfloat s = sinf (0.5f * turned), c = cosf (0.5f * turned);

			lrg_entity3d_get_rotation (is->node.entity, q);
			lrg_entity3d_set_rotation (is->node.entity, (const gfloat[4]) { q[0] * c + q[3] * s, q[1] * c + q[2] * s, q[2] * c - q[1] * s, q[3] * c - q[0] * s });
		}
	}
	lrg_entity3d_set_scale (is->node.entity, scale);
	(void) self;
}

/* The mean of what a lever shows one way */
static gfloat
sum_sources (const Source *from,
             guint         n)
{
	gfloat sum = 0.0f;
	guint  i, k;

	for (i = 0; i < n; i++)
	{
		g_autoptr(GPtrArray) all = from[i].part.entity != NULL ? lrg_entity3d_get_components (from[i].part.entity) : NULL;

		for (k = 0; all != NULL && k < all->len; k++)
		{
			GObject *component = g_ptr_array_index (all, k);
			gfloat   is = 0.0f;

			if (g_object_class_find_property (G_OBJECT_GET_CLASS (component), from[i].name) == NULL)
				continue;
			g_object_get (component, from[i].name, &is, NULL);
			sum += from[i].sign * is;
			break;
		}
	}
	return n > 0 && isfinite (sum) ? CLAMP (sum / (gfloat) n, -1.0f, 1.0f) : 0.0f;
}

static void
pose_lever (const Lever *is)
{
	const gfloat ahead = sum_sources (is->from[0], is->n[0]), side = sum_sources (is->from[1], is->n[1]);
	const gfloat far = MAX (hypotf (ahead, side), 1e-6f), half = 0.5f * LEANS * MIN (far, 1.0f);

	if (is->node.entity != NULL)
		lrg_entity3d_set_rotation (is->node.entity, (const gfloat[4]) { sinf (half) * side / far, 0.0f, -sinf (half) * ahead / far, cosf (half) });
}

/* rad that the shafts turned, by the wheels; nearly the same for all of a car with locks */
static gfloat
get_turned (LrgMachinePartsComponent *self)
{
	LrgComponent    *car = lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (self)), LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	LrgMotorVehicle *vehicle = car != NULL ? lrg_motor_vehicle_component_get_vehicle (LRG_MOTOR_VEHICLE_COMPONENT (car)) : NULL;
	LrgMotorWheel    wheels[2];

	if (vehicle == NULL || !lrg_motor_vehicle_get_wheel (vehicle, 0, 0, &wheels[0]) || !lrg_motor_vehicle_get_wheel (vehicle, 0, 1, &wheels[1]))
		return 0.0f;
	return (gfloat) fmod (0.5 * (wheels[0].turned + wheels[1].turned) * (gdouble) FINAL_DRIVE, 2.0 * G_PI);
}

gboolean
lrg_machine_parts_component_pose (LrgMachinePartsComponent *self)
{
	LrgEntity3D *entity;
	guint        i;

	g_return_val_if_fail (LRG_IS_MACHINE_PARTS_COMPONENT (self), FALSE);
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	if (entity == NULL)
		return FALSE;
	if (!self->tried)
		read_file (self);
	if (!self->read)
		return FALSE;
	/* links before rods: a rod may be on a rocker */
	for (i = 0; i < self->links->len; i++)
		pose_link (&g_array_index (self->links, Link, i));
	for (i = 0; i < self->levers->len; i++)
		pose_lever (&g_array_index (self->levers, Lever, i));
	for (i = 0; i < self->axles->len; i++)
		pose_axle (&g_array_index (self->axles, Axle, i));
	for (i = 0; i < self->rods->len; i++)
	{
		const Rod *is = &g_array_index (self->rods, Rod, i);
		gfloat     from[3], to[3];

		if (is->barrel.entity == NULL || is->rod.entity == NULL)
			continue;
		lrg_entity3d_get_world_position (is->barrel.entity, from);
		lrg_entity3d_get_world_position (is->rod.entity, to);
		_lrg_entity3d_look (is->barrel.entity, to);
		_lrg_entity3d_look (is->rod.entity, from);
	}
	if (self->stretched->len > 0)
	{
		const gfloat turned = get_turned (self);

		for (i = 0; i < self->stretched->len; i++)
			pose_stretched (self, &g_array_index (self->stretched, Stretched, i), turned);
	}
	if (self->chains->len > 0)
	{
		LrgComponent  *tracks = lrg_entity3d_get_component (entity, LRG_TYPE_TRACK_DRIVE_COMPONENT);
		LrgTrackDrive *drive = tracks != NULL ? lrg_track_drive_component_get_drive (LRG_TRACK_DRIVE_COMPONENT (tracks)) : NULL;

		for (i = 0; i < self->chains->len; i++)
		{
			Chain          *is = &g_array_index (self->chains, Chain, i);
			LrgTrackReading now;

			memset (&now, 0, sizeof now);
			if (drive != NULL)
				(void) lrg_track_drive_read (drive, is->side, &now);
			pose_chain (is, now.way);
		}
	}
	return TRUE;
}

/* ==== the component ==== */

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *before,
                        LrgDynamicsWorld *now)
{
	(void) client;
	(void) before;
	(void) now;
}

static void
client_interpolate (GObject          *client,
                    LrgDynamicsWorld *physics,
                    gfloat            alpha)
{
	(void) physics;
	(void) alpha;
	if (lrg_component_get_enabled (LRG_COMPONENT (client)))
		(void) lrg_machine_parts_component_pose (LRG_MACHINE_PARTS_COMPONENT (client));
}

static const LrgPhysicsClientClass parts_client = {
	client_physics_changed,
	NULL,
	NULL,
	client_interpolate
};

static void
lrg_machine_parts_component_world_entered (LrgComponent *component,
                                           LrgWorld3D   *world)
{
	LrgMachinePartsComponent *self = LRG_MACHINE_PARTS_COMPONENT (component);

	self->home = world;
	/* after the wheels, which are put with the joints */
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT + 1, &parts_client);
}

static void
lrg_machine_parts_component_world_exited (LrgComponent *component,
                                          LrgWorld3D   *world)
{
	LrgMachinePartsComponent *self = LRG_MACHINE_PARTS_COMPONENT (component);

	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	self->home = NULL;
	drop_parts (self);
}

static void
lrg_machine_parts_component_get_property (GObject    *object,
                                          guint       prop_id,
                                          GValue     *value,
                                          GParamSpec *pspec)
{
	if (prop_id == PROP_FILE)
		g_value_set_string (value, LRG_MACHINE_PARTS_COMPONENT (object)->file);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_machine_parts_component_set_property (GObject      *object,
                                          guint         prop_id,
                                          const GValue *value,
                                          GParamSpec   *pspec)
{
	LrgMachinePartsComponent *self = LRG_MACHINE_PARTS_COMPONENT (object);

	if (prop_id != PROP_FILE)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	g_free (self->file);
	self->file = g_value_dup_string (value);
	drop_parts (self);
}

static void
lrg_machine_parts_component_dispose (GObject *object)
{
	drop_parts (LRG_MACHINE_PARTS_COMPONENT (object));
	G_OBJECT_CLASS (lrg_machine_parts_component_parent_class)->dispose (object);
}

static void
lrg_machine_parts_component_finalize (GObject *object)
{
	LrgMachinePartsComponent *self = LRG_MACHINE_PARTS_COMPONENT (object);

	g_free (self->file);
	g_array_unref (self->rods);
	g_array_unref (self->links);
	g_array_unref (self->chains);
	g_array_unref (self->axles);
	g_array_unref (self->stretched);
	g_array_unref (self->levers);
	G_OBJECT_CLASS (lrg_machine_parts_component_parent_class)->finalize (object);
}

static void
lrg_machine_parts_component_class_init (LrgMachinePartsComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);

	object_class->get_property = lrg_machine_parts_component_get_property;
	object_class->set_property = lrg_machine_parts_component_set_property;
	object_class->dispose = lrg_machine_parts_component_dispose;
	object_class->finalize = lrg_machine_parts_component_finalize;
	component_class->world_entered = lrg_machine_parts_component_world_entered;
	component_class->world_exited = lrg_machine_parts_component_world_exited;

	/**
	 * LrgMachinePartsComponent:file:
	 *
	 * Path of a `.machine.yaml`, or the name of a machine in the folder `vehicles`.
	 *
	 * Since: 0.47
	 */
	properties[PROP_FILE] = g_param_spec_string ("file", NULL, "How its parts move (.machine.yaml, or a name)", NULL, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_machine_parts_component_init (LrgMachinePartsComponent *self)
{
	self->rods = g_array_new (FALSE, TRUE, sizeof (Rod));
	self->links = g_array_new (FALSE, TRUE, sizeof (Link));
	self->chains = g_array_new (FALSE, TRUE, sizeof (Chain));
	self->axles = g_array_new (FALSE, TRUE, sizeof (Axle));
	self->stretched = g_array_new (FALSE, TRUE, sizeof (Stretched));
	self->levers = g_array_new (FALSE, TRUE, sizeof (Lever));
}

gboolean
_lrg_machine_parts_component_get_chain (LrgMachinePartsComponent *self,
                                        gfloat                   *pitch,
                                        guint                    *shoes)
{
	guint i;

	for (i = 0; i < self->chains->len; i++)
	{
		const Chain *is = &g_array_index (self->chains, Chain, i);

		if (is->n == 0)
			continue;
		*pitch = is->pitch;
		*shoes = is->count;
		return TRUE;
	}
	return FALSE;
}

LrgMachinePartsComponent *
lrg_machine_parts_component_new (const gchar *file)
{
	return g_object_new (LRG_TYPE_MACHINE_PARTS_COMPONENT, "file", file, NULL);
}
