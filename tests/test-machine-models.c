/* test-machine-models.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The bulldozer, the excavator and the 4x4 of data/vehicles: their files load, what
 * their .machine.yaml says is where the model has it, cylinders reach at both ends of
 * travel, and no part stands in another one.
 *
 * Shapes are measured as distance fields, so nothing here needs a window.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <yaml-glib.h>
#include <libregnum.h>

#define STEP     (1.0f / 60.0f)
#define PLACES   (24)      /* of a joint between its limits */
#define TOUCH    (0.015f)  /* m: closer than this is a fit and no fault */
#define AT_PIN   (0.24f)   /* m: ears, bushings and pins stand in each other there */

typedef struct
{
	gchar       *name;
	gchar       *asset;    /* NULL: nothing to be seen */
	LrgEntity3D *entity;
	LrgSdfShape *shape;    /* made when first asked for */
	gfloat      *points;   /* of its surface, in its own frame */
	guint        n_points;
} Part;

typedef struct
{
	gchar      *folder;    /* data/vehicles */
	GPtrArray  *parts;
	YamlParser *parser;
	YamlMapping *map;
	LrgWorld3D *world;
} Model;

static const gchar *const machines[] = { "bulldozer", "excavator", "offroader", "truck6x6", "truck6x4", "trailer-semi", "trailer-drawbar" };

static void
part_free (gpointer data)
{
	Part *part = data;

	g_free (part->name);
	g_free (part->asset);
	g_clear_object (&part->shape);
	g_free (part->points);
	g_free (part);
}

/* The word after a key on a line of a prefab, up to what ends it. */
static gchar *
word_after (const gchar *line,
            const gchar *key)
{
	const gchar *from = strstr (line, key);

	if (from == NULL)
		return NULL;
	from += strlen (key);
	return g_strndup (from, strcspn (from, ",}] \n"));
}

static Part *
find_part (Model       *model,
           const gchar *name)
{
	guint i;

	for (i = 0; i < model->parts->len; i++)
	{
		Part *part = g_ptr_array_index (model->parts, i);

		if (g_strcmp0 (part->name, name) == 0)
			return part;
	}
	g_error ("there is no node %s", name);
	return NULL;
}

/* Opens a machine without its meshes, which would take a minute, and remembers which there are. */
static void
open_model (Model       *model,
            const gchar *name)
{
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *data = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", NULL);
	g_autofree gchar             *file = g_strconcat (name, ".rprefab", NULL);
	g_autofree gchar             *path = g_build_filename (data, name, file, NULL);
	g_autofree gchar             *yaml = g_strconcat (name, ".machine.yaml", NULL);
	g_autofree gchar             *moves = g_build_filename (data, name, yaml, NULL);
	g_autofree gchar             *text = NULL;
	g_autofree gchar             *bare = NULL;
	g_autofree gchar             *level_text = NULL;
	g_autoptr(GString)            out = g_string_new (NULL);
	g_auto(GStrv)                 lines = NULL;
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = NULL;
	guint                         i;
	gint                          fd;

	model->folder = g_steal_pointer (&data);
	model->parts = g_ptr_array_new_with_free_func (part_free);
	g_assert_true (g_file_get_contents (path, &text, NULL, &error));
	g_assert_no_error (error);
	lines = g_strsplit (text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
	{
		gchar *node = word_after (lines[i], "- name: ");

		if (g_str_has_prefix (lines[i], "#"))
		{
			g_free (node);
			continue;
		}
		if (node != NULL)
		{
			Part *part = g_new0 (Part, 1);

			part->name = node;
			g_ptr_array_add (model->parts, part);
		}
		if (strstr (lines[i], " visual: ") == NULL)
			g_string_append_printf (out, "%s\n", lines[i]);
		else if (strstr (lines[i], ".mesh.yaml") != NULL)
			((Part *) g_ptr_array_index (model->parts, model->parts->len - 1))->asset = word_after (lines[i], "asset: vehicles/");
	}
	fd = g_file_open_tmp ("lrg-machine-XXXXXX.rprefab", &bare, &error);
	g_assert_no_error (error);
	g_close (fd, NULL);
	g_assert_true (g_file_set_contents (bare, out->str, -1, NULL));
	level_text = g_strdup_printf ("type: level\nname: yard\nnodes:\n"
	                              "  - name: Ground\n    transform: {location: [0, -0.5, 0]}\n"
	                              "    physics: {body: static, shapes: [{kind: box, half_extents: [900, 0.5, 60]}]}\n"
	                              "  - name: Machine\n    prefab: {source: %s, storage: reference}\n", bare);
	level = lrg_level_serializer_load_from_data (serializer, level_text, -1, &error);
	g_assert_no_error (error);
	model->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (model->world);
	g_assert_true (lrg_level_instantiate_3d (level, model->world, NULL, &error));
	g_assert_no_error (error);
	(void) g_unlink (bare);
	for (i = 0; i < model->parts->len; i++)
	{
		Part *part = g_ptr_array_index (model->parts, i);

		/* the instance has its name from the level */
		part->entity = lrg_world3d_find_by_name (model->world, i == 0 ? "Machine" : part->name);
		if (part->entity == NULL)
			g_error ("%s has no entity", part->name);
	}
	model->parser = yaml_parser_new ();
	g_assert_true (yaml_parser_load_from_file (model->parser, moves, &error));
	g_assert_no_error (error);
	model->map = yaml_node_get_mapping (yaml_parser_get_root (model->parser));
	g_assert_nonnull (model->map);
	g_assert_cmpstr (yaml_mapping_get_string_member (model->map, "name"), ==, name);
}

static void
close_model (Model *model)
{
	g_clear_object (&model->world);
	g_clear_object (&model->parser);
	g_clear_pointer (&model->parts, g_ptr_array_unref);
	g_clear_pointer (&model->folder, g_free);
}

/* --- reading ------------------------------------------------------------- */

static guint
count_of (YamlMapping *map,
          const gchar *key)
{
	return yaml_mapping_has_member (map, key) ? yaml_sequence_get_length (yaml_mapping_get_sequence_member (map, key)) : 0;
}

static YamlMapping *
item_of (YamlMapping *map,
         const gchar *key,
         guint        index)
{
	return yaml_node_get_mapping (yaml_sequence_get_element (yaml_mapping_get_sequence_member (map, key), index));
}

static void
numbers_of (YamlMapping *map,
            const gchar *key,
            gfloat      *out,
            guint        n)
{
	YamlSequence *list = yaml_mapping_get_sequence_member (map, key);
	guint         i;

	g_assert_nonnull (list);
	g_assert_cmpuint (yaml_sequence_get_length (list), ==, n);
	for (i = 0; i < n; i++)
		out[i] = (gfloat) yaml_node_get_double (yaml_sequence_get_element (list, i));
}

static Part *
part_of (Model       *model,
         YamlMapping *map,
         const gchar *key)
{
	return find_part (model, yaml_mapping_get_string_member (map, key));
}

/* --- places -------------------------------------------------------------- */

static void
to_world (LrgEntity3D  *entity,
          const gfloat *in,
          gfloat       *out)
{
	gfloat m[16];
	guint  i;

	lrg_entity3d_get_world_matrix (entity, m);
	for (i = 0; i < 3; i++)
		out[i] = m[i] * in[0] + m[4 + i] * in[1] + m[8 + i] * in[2] + m[12 + i];
}

/* no part of these models is scaled, so the inverse of the turn is its transpose */
static void
from_world (const gfloat *m,
            const gfloat *in,
            gfloat       *out)
{
	guint i;

	for (i = 0; i < 3; i++)
		out[i] = m[i * 4] * (in[0] - m[12]) + m[i * 4 + 1] * (in[1] - m[13]) + m[i * 4 + 2] * (in[2] - m[14]);
}

static gfloat
between (const gfloat *a,
         const gfloat *b)
{
	return sqrtf ((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* A node stands at a point that its file gives in the frame of the machine. */
static void
assert_at (Part         *part,
           const gfloat *point)
{
	gfloat at[3];

	lrg_entity3d_get_world_position (part->entity, at);
	if (between (at, point) > 1.5e-3f)
		g_error ("%s is at %.4f %.4f %.4f and not at %.4f %.4f %.4f", part->name, (gdouble) at[0], (gdouble) at[1], (gdouble) at[2],
		         (gdouble) point[0], (gdouble) point[1], (gdouble) point[2]);
}

/* Turns a child so that its +X, as it was modelled, looks at a point again. */
static void
look_at (LrgEntity3D  *entity,
         const gfloat *point,
         const gfloat *pin)
{
	LrgEntity3D *parent = lrg_entity3d_get_parent (entity);
	gfloat       m[16], at[3], x[3], y[3], z[3], q[4], turn[9], length, dot, trace;
	guint        i;

	/* in the frame of what it stands on */
	lrg_entity3d_get_world_matrix (parent, m);
	from_world (m, point, x);
	lrg_entity3d_get_position (entity, at);
	for (i = 0; i < 3; i++)
		x[i] -= at[i];
	length = sqrtf (x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
	for (i = 0; i < 3; i++)
		x[i] /= length;
	dot = x[0] * pin[0] + x[1] * pin[1] + x[2] * pin[2];
	for (i = 0; i < 3; i++)
		z[i] = pin[i] - dot * x[i];
	length = sqrtf (z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
	for (i = 0; i < 3; i++)
		z[i] /= length;
	y[0] = z[1] * x[2] - z[2] * x[1];
	y[1] = z[2] * x[0] - z[0] * x[2];
	y[2] = z[0] * x[1] - z[1] * x[0];
	/* rows of the turn, and its quaternion by the largest of its four numbers */
	for (i = 0; i < 3; i++)
	{
		turn[i * 3] = x[i];
		turn[i * 3 + 1] = y[i];
		turn[i * 3 + 2] = z[i];
	}
	trace = turn[0] + turn[4] + turn[8];
	if (trace > 0.0f)
	{
		q[3] = sqrtf (1.0f + trace) / 2.0f;
		q[0] = (turn[7] - turn[5]) / (4.0f * q[3]);
		q[1] = (turn[2] - turn[6]) / (4.0f * q[3]);
		q[2] = (turn[3] - turn[1]) / (4.0f * q[3]);
	}
	else
	{
		const guint a = turn[0] >= turn[4] && turn[0] >= turn[8] ? 0 : turn[4] >= turn[8] ? 1 : 2;
		const guint b = (a + 1) % 3, c = (a + 2) % 3;

		q[a] = sqrtf (1.0f + turn[a * 4] - turn[b * 4] - turn[c * 4]) / 2.0f;
		q[b] = (turn[b * 3 + a] + turn[a * 3 + b]) / (4.0f * q[a]);
		q[c] = (turn[c * 3 + a] + turn[a * 3 + c]) / (4.0f * q[a]);
		q[3] = (turn[c * 3 + b] - turn[b * 3 + c]) / (4.0f * q[a]);
	}
	lrg_entity3d_set_rotation (entity, q);
}

/* Turns a joint from the pose of the model. */
static void
set_joint (Model       *model,
           YamlMapping *joint,
           gfloat       angle)
{
	gfloat axis[3], q[4];

	numbers_of (joint, "axis", axis, 3);
	q[0] = axis[0] * sinf (angle / 2.0f);
	q[1] = axis[1] * sinf (angle / 2.0f);
	q[2] = axis[2] * sinf (angle / 2.0f);
	q[3] = cosf (angle / 2.0f);
	lrg_entity3d_set_rotation (part_of (model, joint, "node")->entity, q);
}

/* Lays rockers and links where they meet, then lets barrels and rods look at each other. */
static void
follow (Model *model)
{
	guint i;

	for (i = 0; i < count_of (model->map, "links"); i++)
	{
		YamlMapping *link = item_of (model->map, "links", i);
		LrgEntity3D *rocker = part_of (model, link, "rocker")->entity;
		LrgEntity3D *bar = part_of (model, link, "link")->entity;
		gfloat       a[3], b[3], a0[3], b0[3], m0[3], meets[3], q[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		gfloat       ra, rb, far, along, aside, side, was, is, parent[4];

		numbers_of (link, "rocker-at", a0, 3);
		numbers_of (link, "link-at", b0, 3);
		numbers_of (link, "meets", m0, 3);
		ra = between (a0, m0);
		rb = between (b0, m0);
		/* the side on which they meet is that of the model */
		side = (b0[0] - a0[0]) * (m0[1] - a0[1]) - (b0[1] - a0[1]) * (m0[0] - a0[0]) > 0.0f ? 1.0f : -1.0f;
		lrg_entity3d_get_world_position (rocker, a);
		lrg_entity3d_get_world_position (bar, b);
		far = between (a, b);
		along = (far * far + ra * ra - rb * rb) / (2.0f * far);
		aside = ra * ra - along * along;
		g_assert_cmpfloat (aside, >, 0.0f);
		aside = side * sqrtf (aside);
		meets[0] = a[0] + (b[0] - a[0]) / far * along - (b[1] - a[1]) / far * aside;
		meets[1] = a[1] + (b[1] - a[1]) / far * along + (b[0] - a[0]) / far * aside;
		/* all of it turns about Z: by how much more than what it stands on */
		was = atan2f (m0[1] - a0[1], m0[0] - a0[0]);
		is = atan2f (meets[1] - a[1], meets[0] - a[0]);
		lrg_entity3d_get_world_rotation (lrg_entity3d_get_parent (rocker), parent);
		is -= was + 2.0f * atan2f (parent[2], parent[3]);
		q[2] = sinf (is / 2.0f);
		q[3] = cosf (is / 2.0f);
		lrg_entity3d_set_rotation (rocker, q);
		was = atan2f (m0[1] - b0[1], m0[0] - b0[0]);
		is = atan2f (meets[1] - b[1], meets[0] - b[0]);
		lrg_entity3d_get_world_rotation (lrg_entity3d_get_parent (bar), parent);
		is -= was + 2.0f * atan2f (parent[2], parent[3]);
		q[2] = sinf (is / 2.0f);
		q[3] = cosf (is / 2.0f);
		lrg_entity3d_set_rotation (bar, q);
	}
	for (i = 0; i < count_of (model->map, "cylinders"); i++)
	{
		YamlMapping *cylinder = item_of (model->map, "cylinders", i);
		LrgEntity3D *barrel = part_of (model, cylinder, "barrel")->entity;
		LrgEntity3D *rod = part_of (model, cylinder, "rod")->entity;
		gfloat       a[3], b[3], pin[3];

		numbers_of (cylinder, "pin", pin, 3);
		lrg_entity3d_get_world_position (barrel, a);
		lrg_entity3d_get_world_position (rod, b);
		look_at (barrel, b, pin);
		look_at (rod, a, pin);
	}
}

/* All joints in the middle of their travel. */
static void
go_to_middle (Model *model)
{
	guint i;

	for (i = 0; i < count_of (model->map, "joints"); i++)
	{
		YamlMapping *joint = item_of (model->map, "joints", i);
		gfloat       limits[2] = { 0.0f, 0.0f };

		if (yaml_mapping_has_member (joint, "limits"))
			numbers_of (joint, "limits", limits, 2);
		set_joint (model, joint, (limits[0] + limits[1]) / 2.0f);
	}
	follow (model);
}

/* --- shapes -------------------------------------------------------------- */

static LrgSdfShape *
shape_of (Model *model,
          Part  *part)
{
	if (part->shape == NULL && part->asset != NULL)
	{
		g_autoptr(GError)        error = NULL;
		g_autofree gchar        *recipe = g_build_filename (model->folder, part->asset, NULL);
		g_autofree gchar        *stem = g_strndup (recipe, strlen (recipe) - strlen (".mesh.yaml"));
		g_autofree gchar        *path = g_strconcat (stem, ".shape.yaml", NULL);
		g_autoptr(LrgMeshRecipe) reads = lrg_mesh_recipe_new_from_file (recipe, &error);

		g_assert_no_error (error);
		g_assert_nonnull (reads);
		part->shape = lrg_sdf_shape_new_from_file (path, &error);
		g_assert_no_error (error);
	}
	return part->shape;
}

/* Points of the surface of a part. */
static void
sample (Model *model,
        Part  *part)
{
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgMeshData) mesh = NULL;
	const gfloat          *from;
	gsize                  n;
	guint                  cells;

	if (part->points != NULL || shape_of (model, part) == NULL)
		return;
	/* thin parts fall through a coarse grid */
	for (cells = 56; mesh == NULL && cells <= 448; cells *= 2)
	{
		g_clear_error (&error);
		mesh = lrg_sdf_shape_to_mesh (part->shape, cells, &error);
	}
	if (mesh == NULL)
		g_error ("%s: %s", part->asset, error->message);
	from = lrg_mesh_data_get_positions (mesh, &n);
	part->n_points = lrg_mesh_data_get_n_vertices (mesh);
	part->points = g_memdup2 (from, sizeof (gfloat) * 3 * part->n_points);
}

/* The joint, cylinder, rocker, link or axle that a part moves with: parts of one of them are one piece. */
static LrgEntity3D *
piece_of (GHashTable  *moving,
          LrgEntity3D *entity)
{
	LrgEntity3D *up;

	while (!g_hash_table_contains (moving, entity) && (up = lrg_entity3d_get_parent (entity)) != NULL)
		entity = up;
	up = g_hash_table_lookup (moving, entity);
	return up != NULL ? up : entity;
}

/* How deep the surface of one part goes into another one, away from pins, in metres. */
static gfloat
goes_into (Model        *model,
           Part         *a,
           const gfloat *place,
           Part         *b,
           const GArray *pins,
           gfloat       *where)
{
	gfloat m[16], n[16], low[3], high[3], asked[3] = { 0.0f, 0.0f, 0.0f }, clear = 0.0f, deepest = 0.0f;
	guint  i, k;

	sample (model, a);
	(void) shape_of (model, b);
	if (place != NULL)
		memcpy (m, place, sizeof m);
	else
		lrg_entity3d_get_world_matrix (a->entity, m);
	lrg_entity3d_get_world_matrix (b->entity, n);
	(void) lrg_sdf_shape_get_bounds (b->shape, low, high);
	/* most pairs are far apart: a ball about each says so */
	{
		gfloat from[3], to[3], here[3], there[3], reach = 0.0f;

		(void) lrg_sdf_shape_get_bounds (a->shape, from, to);
		for (k = 0; k < 3; k++)
		{
			from[k] = (from[k] + to[k]) / 2.0f;
			to[k] = (low[k] + high[k]) / 2.0f;
		}
		for (k = 0; k < 3; k++)
		{
			here[k] = m[k] * from[0] + m[4 + k] * from[1] + m[8 + k] * from[2] + m[12 + k];
			there[k] = n[k] * to[0] + n[4 + k] * to[1] + n[8 + k] * to[2] + n[12 + k];
		}
		reach = between (to, high);
		(void) lrg_sdf_shape_get_bounds (a->shape, low, high);
		reach += between (from, high);
		(void) lrg_sdf_shape_get_bounds (b->shape, low, high);
		if (between (here, there) > reach)
			return 0.0f;
	}
	for (i = 0; i < a->n_points; i++)
	{
		const gfloat *p = a->points + i * 3;
		gfloat        at[3], in[3], far;
		gboolean      at_pin = FALSE;

		for (k = 0; k < 3; k++)
			at[k] = m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k];
		from_world (n, at, in);
		if (in[0] < low[0] || in[1] < low[1] || in[2] < low[2] || in[0] > high[0] || in[1] > high[1] || in[2] > high[2])
			continue;
		/* what is near a point well outside is outside too; not all fields are exact, so
		 * only half of the way is trusted */
		if (between (in, asked) < clear * 0.5f)
			continue;
		far = -lrg_sdf_shape_distance (b->shape, in);
		clear = MAX (-far, 0.0f);
		memcpy (asked, in, sizeof asked);
		if (far <= deepest)
			continue;
		for (k = 0; k < pins->len / 3 && !at_pin; k++)
			at_pin = between (at, &g_array_index (pins, gfloat, k * 3)) < AT_PIN;
		if (at_pin)
			continue;
		deepest = far;
		memcpy (where, at, sizeof at);
	}
	return deepest;
}

/* --- the way of a chain --------------------------------------------------- */

typedef struct
{
	guint  n;
	gfloat x[16], y[16], radius[16];
	gfloat out_x[16], out_y[16];     /* outward, on the line that leaves a circle */
	gfloat begins[16], arc[16], line[16];
	gfloat length;
} Way;

/* Reads the circles, and works out the arcs on them and the lines between them. */
static void
read_way (Way         *way,
          YamlMapping *track)
{
	guint i;

	memset (way, 0, sizeof *way);
	way->n = count_of (track, "circles");
	g_assert_cmpuint (way->n, <=, G_N_ELEMENTS (way->x));
	for (i = 0; i < way->n; i++)
	{
		YamlMapping *circle = item_of (track, "circles", i);

		way->x[i] = (gfloat) yaml_mapping_get_double_member (circle, "x");
		way->y[i] = (gfloat) yaml_mapping_get_double_member (circle, "y");
		way->radius[i] = (gfloat) yaml_mapping_get_double_member (circle, "radius");
	}
	for (i = 0; i < way->n; i++)
	{
		const guint  k = (i + 1) % way->n;
		const gfloat far = hypotf (way->x[k] - way->x[i], way->y[k] - way->y[i]);
		const gfloat dx = (way->x[k] - way->x[i]) / far, dy = (way->y[k] - way->y[i]) / far;
		const gfloat lean = (way->radius[i] - way->radius[k]) / far;
		const gfloat up = sqrtf (1.0f - lean * lean);

		way->out_x[i] = dx * lean - dy * up;
		way->out_y[i] = dy * lean + dx * up;
		way->line[i] = far * up;
	}
	for (i = 0; i < way->n; i++)
	{
		const guint k = (i + way->n - 1) % way->n;
		gfloat      turn;

		way->begins[i] = atan2f (way->out_y[k], way->out_x[k]);
		turn = way->begins[i] - atan2f (way->out_y[i], way->out_x[i]);
		while (turn < 0.0f)
			turn += 2.0f * (gfloat) G_PI;
		way->arc[i] = turn > 6.2f ? 0.0f : turn * way->radius[i];
		way->length += way->arc[i] + way->line[i];
	}
}

/* Where a pin is that has gone so far from the start of the arc on the first circle. */
static void
walk (const Way *way,
      gfloat     gone,
      gfloat    *out)
{
	guint i;

	gone = fmodf (gone, way->length);
	for (i = 0; i < way->n; i++)
	{
		if (gone <= way->arc[i])
		{
			out[0] = way->x[i] + way->radius[i] * cosf (way->begins[i] - gone / way->radius[i]);
			out[1] = way->y[i] + way->radius[i] * sinf (way->begins[i] - gone / way->radius[i]);
			return;
		}
		gone -= way->arc[i];
		if (gone <= way->line[i] || i == way->n - 1)
		{
			out[0] = way->x[i] + way->radius[i] * way->out_x[i] + way->out_y[i] * gone;
			out[1] = way->y[i] + way->radius[i] * way->out_y[i] - way->out_x[i] * gone;
			return;
		}
		gone -= way->line[i];
	}
}

/* --- tests --------------------------------------------------------------- */

static void
test_files (gconstpointer data)
{
	const gchar *name = data;
	Model        model;
	guint        i, seen = 0;

	open_model (&model, name);
	for (i = 0; i < model.parts->len; i++)
	{
		Part  *part = g_ptr_array_index (model.parts, i);
		gfloat low[3], high[3];

		if (shape_of (&model, part) == NULL)
			continue;
		seen++;
		if (!lrg_sdf_shape_get_bounds (part->shape, low, high))
			g_error ("%s has no bounds: the mesher would not find it", part->asset);
	}
	g_assert_cmpuint (seen, >, 40);
	g_assert_cmpfloat (yaml_mapping_get_double_member (model.map, "mass"), >, 1000.0);
	for (i = 0; i < count_of (model.map, "tracks"); i++)
	{
		YamlMapping      *track = item_of (model.map, "tracks", i);
		const gchar      *shoe = yaml_mapping_get_string_member (track, "shoe");
		g_autofree gchar *path = g_build_filename (model.folder, "..", shoe, NULL);

		g_assert_true (g_file_test (path, G_FILE_TEST_EXISTS));
		(void) part_of (&model, track, "node");
	}
	close_model (&model);
}

static void
test_pivots (gconstpointer data)
{
	Model model;
	guint i, k;

	open_model (&model, data);
	for (i = 0; i < count_of (model.map, "joints"); i++)
	{
		YamlMapping *joint = item_of (model.map, "joints", i);
		Part        *node = part_of (&model, joint, "node");
		gfloat       at[3];

		numbers_of (joint, "at", at, 3);
		assert_at (node, at);
		g_assert_true (lrg_entity3d_get_parent (node->entity) == part_of (&model, joint, "on")->entity);
	}
	for (i = 0; i < count_of (model.map, "cylinders"); i++)
	{
		YamlMapping *cylinder = item_of (model.map, "cylinders", i);
		Part        *barrel = part_of (&model, cylinder, "barrel"), *rod = part_of (&model, cylinder, "rod");
		gfloat       from[3], to[3], ahead[3] = { 0.0f, 0.0f, 0.0f }, look[3];

		numbers_of (cylinder, "from", from, 3);
		numbers_of (cylinder, "to", to, 3);
		assert_at (barrel, from);
		assert_at (rod, to);
		g_assert_true (lrg_entity3d_get_parent (barrel->entity) == part_of (&model, cylinder, "on")->entity);
		g_assert_true (lrg_entity3d_get_parent (rod->entity) == part_of (&model, cylinder, "to-node")->entity);
		/* each looks at the other as modelled */
		ahead[0] = between (from, to);
		to_world (barrel->entity, ahead, look);
		g_assert_cmpfloat (between (look, to), <, 2e-3f);
		to_world (rod->entity, ahead, look);
		g_assert_cmpfloat (between (look, from), <, 2e-3f);
	}
	for (i = 0; i < count_of (model.map, "links"); i++)
	{
		YamlMapping *link = item_of (model.map, "links", i);
		gfloat       at[3];

		numbers_of (link, "rocker-at", at, 3);
		assert_at (part_of (&model, link, "rocker"), at);
		numbers_of (link, "link-at", at, 3);
		assert_at (part_of (&model, link, "link"), at);
	}
	for (i = 0; i < count_of (model.map, "tracks"); i++)
	{
		YamlMapping *track = item_of (model.map, "tracks", i);

		for (k = 0; k < count_of (track, "circles"); k++)
		{
			YamlMapping *circle = item_of (track, "circles", k);
			const gfloat at[3] = { (gfloat) yaml_mapping_get_double_member (circle, "x"), (gfloat) yaml_mapping_get_double_member (circle, "y"),
				                   (gfloat) yaml_mapping_get_double_member (track, "z") };

			assert_at (part_of (&model, circle, "node"), at);
		}
	}
	for (i = 0; i < count_of (model.map, "axles"); i++)
	{
		YamlMapping *axle = item_of (model.map, "axles", i);
		gfloat       at[3];

		numbers_of (axle, "at", at, 3);
		assert_at (part_of (&model, axle, "node"), at);
	}
	for (i = 0; i < count_of (model.map, "stretched"); i++)
	{
		YamlMapping *item = item_of (model.map, "stretched", i);
		gfloat       at[3], to[3];

		numbers_of (item, "from", at, 3);
		numbers_of (item, "to", to, 3);
		assert_at (part_of (&model, item, "node"), at);
		g_assert_cmpfloat_with_epsilon (between (at, to), yaml_mapping_get_double_member (item, "length"), 1e-3f);
	}
	close_model (&model);
}

/* The rod and the barrel of a cylinder at one length: neither runs into the other's pin, and the rod stays in. */
static void
check_length (Model       *model,
              YamlMapping *cylinder,
              gfloat      *shortest,
              gfloat      *longest)
{
	Part  *barrel = part_of (model, cylinder, "barrel"), *rod = part_of (model, cylinder, "rod");
	gfloat a[3], b[3], low[3], high[3], in[3], out[3], may[2], far;

	lrg_entity3d_get_world_position (barrel->entity, a);
	lrg_entity3d_get_world_position (rod->entity, b);
	far = between (a, b);
	*shortest = MIN (*shortest, far);
	*longest = MAX (*longest, far);
	numbers_of (cylinder, "length", may, 2);
	if (far < may[0] - 2e-3f || far > may[1] + 2e-3f)
		g_error ("%s is %.4f long and may be %.4f to %.4f", yaml_mapping_get_string_member (cylinder, "name"), (gdouble) far, (gdouble) may[0], (gdouble) may[1]);
	(void) lrg_sdf_shape_get_bounds (shape_of (model, barrel), low, high);
	(void) lrg_sdf_shape_get_bounds (shape_of (model, rod), in, out);
	g_assert_cmpfloat (high[0], <, far);                     /* the gland before the eye of the rod */
	g_assert_cmpfloat (far - out[0], >, low[0]);             /* the piston above the bottom */
	g_assert_cmpfloat (high[0] - (far - out[0]), >, 0.08f);  /* and still held */
}

static void
test_reach (gconstpointer data)
{
	Model model;
	guint i, k, n;

	open_model (&model, data);
	for (i = 0; i < count_of (model.map, "joints"); i++)
	{
		YamlMapping *joint = item_of (model.map, "joints", i);
		const gchar *node = yaml_mapping_get_string_member (joint, "node");
		gfloat       limits[2], shortest[16], longest[16];
		gboolean     moved = FALSE;

		if (!yaml_mapping_has_member (joint, "limits"))
			continue;
		numbers_of (joint, "limits", limits, 2);
		g_assert_cmpfloat (limits[0], <, 0.0f);
		g_assert_cmpfloat (limits[1], >, 0.0f);
		for (k = 0; k < G_N_ELEMENTS (longest); k++)
		{
			shortest[k] = G_MAXFLOAT;
			longest[k] = 0.0f;
		}
		for (n = 0; n <= PLACES; n++)
		{
			set_joint (&model, joint, limits[0] + (limits[1] - limits[0]) * n / PLACES);
			follow (&model);
			for (k = 0; k < count_of (model.map, "cylinders"); k++)
				check_length (&model, item_of (model.map, "cylinders", k), &shortest[k], &longest[k]);
		}
		/* at the ends of the travel the cylinder is at its own ends */
		for (k = 0; k < count_of (model.map, "cylinders"); k++)
		{
			YamlMapping *cylinder = item_of (model.map, "cylinders", k);
			gfloat       may[2];

			numbers_of (cylinder, "length", may, 2);
			if (g_strcmp0 (yaml_mapping_get_string_member (cylinder, "moves"), node) != 0)
				continue;
			moved = TRUE;
			g_test_message ("%s: %s from %.3f to %.3f m", node, yaml_mapping_get_string_member (cylinder, "name"), (gdouble) shortest[k], (gdouble) longest[k]);
			g_assert_cmpfloat_with_epsilon (shortest[k], may[0], 2e-3f);
			g_assert_cmpfloat_with_epsilon (longest[k], may[1], 2e-3f);
		}
		g_assert_true (moved);
		set_joint (&model, joint, 0.0f);
		follow (&model);
	}
	/* an axle has no joint: it goes up and down */
	for (i = 0; i < count_of (model.map, "axles"); i++)
	{
		YamlMapping *axle = item_of (model.map, "axles", i);
		Part        *node = part_of (&model, axle, "node");
		const gfloat down = (gfloat) yaml_mapping_get_double_member (axle, "down"), up = (gfloat) yaml_mapping_get_double_member (axle, "up");
		gfloat       at[3], y, shortest = G_MAXFLOAT, longest = 0.0f;

		lrg_entity3d_get_position (node->entity, at);
		y = at[1];
		for (n = 0; n <= PLACES; n++)
		{
			at[1] = y - down + (down + up) * n / PLACES;
			lrg_entity3d_set_position (node->entity, at);
			follow (&model);
			for (k = 0; k < count_of (model.map, "cylinders"); k++)
				check_length (&model, item_of (model.map, "cylinders", k), &shortest, &longest);
		}
		at[1] = y;
		lrg_entity3d_set_position (node->entity, at);
	}
	close_model (&model);
}

typedef struct
{
	GHashTable *moving;    /* what moves, and what it moves with */
	GHashTable *sleeves;   /* the rod of a barrel and the barrel of a rod */
	GPtrArray  *pins;      /* entities that stand on a pin */
	GPtrArray  *hinges;    /* joints that turn about Z: their bearings are far out */
	GHashTable *long_ones; /* arms and shafts, with a pin at their far end too */
	GHashTable *scaled;    /* springs: they are only modelled for one length */
} Moves;

static void
read_moves (Model *model,
            Moves *moves)
{
	guint i, k;

	moves->moving = g_hash_table_new (NULL, NULL);
	moves->sleeves = g_hash_table_new (NULL, NULL);
	moves->scaled = g_hash_table_new (NULL, NULL);
	moves->long_ones = g_hash_table_new (NULL, NULL);
	moves->pins = g_ptr_array_new ();
	moves->hinges = g_ptr_array_new ();
	for (i = 0; i < count_of (model->map, "joints"); i++)
	{
		YamlMapping *joint = item_of (model->map, "joints", i);
		LrgEntity3D *node = part_of (model, joint, "node")->entity;
		gfloat       axis[3];

		numbers_of (joint, "axis", axis, 3);
		g_hash_table_insert (moves->moving, node, node);
		if (yaml_mapping_has_member (joint, "limits"))
			g_ptr_array_add (axis[2] > 0.5f ? moves->hinges : moves->pins, node);
	}
	for (i = 0; i < count_of (model->map, "cylinders"); i++)
	{
		YamlMapping *cylinder = item_of (model->map, "cylinders", i);
		LrgEntity3D *barrel = part_of (model, cylinder, "barrel")->entity, *rod = part_of (model, cylinder, "rod")->entity;

		g_hash_table_insert (moves->moving, barrel, barrel);
		g_hash_table_insert (moves->moving, rod, rod);
		g_hash_table_insert (moves->sleeves, barrel, rod);
		g_hash_table_insert (moves->sleeves, rod, barrel);
		g_ptr_array_add (moves->pins, barrel);
		g_ptr_array_add (moves->pins, rod);
	}
	for (i = 0; i < count_of (model->map, "links"); i++)
	{
		YamlMapping *link = item_of (model->map, "links", i);
		LrgEntity3D *rocker = part_of (model, link, "rocker")->entity, *bar = part_of (model, link, "link")->entity;

		g_hash_table_insert (moves->moving, rocker, rocker);
		g_hash_table_insert (moves->moving, bar, bar);
		g_ptr_array_add (moves->pins, rocker);
		g_ptr_array_add (moves->pins, bar);
	}
	for (i = 0; i < count_of (model->map, "axles"); i++)
	{
		YamlMapping  *axle = item_of (model->map, "axles", i);
		LrgEntity3D  *node = part_of (model, axle, "node")->entity;
		YamlSequence *hubs = yaml_mapping_get_sequence_member (axle, "hubs");

		g_hash_table_insert (moves->moving, node, node);
		for (k = 0; k < yaml_sequence_get_length (hubs); k++)
			g_hash_table_insert (moves->moving, find_part (model, yaml_node_get_string (yaml_sequence_get_element (hubs, k)))->entity, node);
	}
	for (i = 0; i < count_of (model->map, "stretched"); i++)
	{
		YamlMapping *item = item_of (model->map, "stretched", i);
		LrgEntity3D *node = part_of (model, item, "node")->entity;

		g_hash_table_insert (moves->moving, node, node);
		if (yaml_mapping_has_member (item, "aims"))
		{
			g_ptr_array_add (moves->pins, node);
			g_hash_table_insert (moves->long_ones, node, GINT_TO_POINTER (i + 1));
		}
		else
			g_hash_table_add (moves->scaled, node);
	}
}

static void
clear_moves (Moves *moves)
{
	g_clear_pointer (&moves->moving, g_hash_table_unref);
	g_clear_pointer (&moves->sleeves, g_hash_table_unref);
	g_clear_pointer (&moves->scaled, g_hash_table_unref);
	g_clear_pointer (&moves->long_ones, g_hash_table_unref);
	g_clear_pointer (&moves->pins, g_ptr_array_unref);
	g_clear_pointer (&moves->hinges, g_ptr_array_unref);
}

/* Says which parts stand in each other as the machine is now, and how many. */
static guint
count_faults (Model       *model,
              const Moves *moves,
              gboolean     modelled,
              const gchar *pose)
{
	g_autoptr(GArray) pins = g_array_new (FALSE, FALSE, sizeof (gfloat));
	guint             i, k, pairs = 0, faults = 0;
	gfloat            at[3];

	for (i = 0; i < moves->pins->len; i++)
	{
		LrgEntity3D *node = g_ptr_array_index (moves->pins, i);
		const guint  item = GPOINTER_TO_UINT (g_hash_table_lookup (moves->long_ones, node));

		lrg_entity3d_get_world_position (node, at);
		g_array_append_vals (pins, at, 3);
		if (item > 0)
		{
			const gfloat end[3] = { (gfloat) yaml_mapping_get_double_member (item_of (model->map, "stretched", item - 1), "length"), 0.0f, 0.0f };

			to_world (node, end, at);
			g_array_append_vals (pins, at, 3);
		}
	}
	for (i = 0; i < moves->hinges->len; i++)
		for (k = 0; k <= 30; k++)
		{
			const gfloat along[3] = { 0.0f, 0.0f, -1.5f + 0.1f * k };

			to_world (g_ptr_array_index (moves->hinges, i), along, at);
			g_array_append_vals (pins, at, 3);
		}
	for (i = 0; i < model->parts->len; i++)
	{
		Part        *a = g_ptr_array_index (model->parts, i);
		LrgEntity3D *with = piece_of (moves->moving, a->entity);

		if (a->asset == NULL || (!modelled && g_hash_table_contains (moves->scaled, with)))
			continue;
		for (k = 0; k < model->parts->len; k++)
		{
			Part        *b = g_ptr_array_index (model->parts, k);
			LrgEntity3D *other = piece_of (moves->moving, b->entity);
			gfloat       deep, where[3];

			if (b->asset == NULL || with == other || g_hash_table_lookup (moves->sleeves, with) == other || (!modelled && g_hash_table_contains (moves->scaled, other)))
				continue;
			pairs++;
			deep = goes_into (model, a, NULL, b, pins, where);
			if (deep < TOUCH)
				continue;
			faults++;
			g_printerr ("%s: %s goes %.3f m into %s at %.2f %.2f %.2f\n", pose, a->name, (gdouble) deep, b->name, (gdouble) where[0], (gdouble) where[1], (gdouble) where[2]);
		}
	}
	g_test_message ("%s: %u pairs of parts", pose, pairs);
	g_assert_cmpuint (pairs, >, 100);
	return faults;
}

/* Lifts all axles with their wheels, and lets arms and shafts look at them. */
static void
lift_axles (Model  *model,
            gfloat  by)
{
	guint i, k;

	for (i = 0; i < count_of (model->map, "axles"); i++)
	{
		YamlMapping  *axle = item_of (model->map, "axles", i);
		LrgEntity3D  *node = part_of (model, axle, "node")->entity;
		YamlSequence *hubs = yaml_mapping_get_sequence_member (axle, "hubs");
		gfloat        at[3];

		numbers_of (axle, "at", at, 3);
		at[1] += by;
		lrg_entity3d_set_position (node, at);
		for (k = 0; k < yaml_sequence_get_length (hubs); k++)
		{
			LrgEntity3D *hub = find_part (model, yaml_node_get_string (yaml_sequence_get_element (hubs, k)))->entity;
			gfloat       to[3];

			lrg_entity3d_get_position (hub, to);
			to[1] = at[1];
			lrg_entity3d_set_position (hub, to);
		}
	}
	for (i = 0; i < count_of (model->map, "stretched"); i++)
	{
		YamlMapping *item = item_of (model->map, "stretched", i);
		const gfloat side[3] = { 0.0f, 0.0f, 1.0f };
		gfloat       to[3];

		if (!yaml_mapping_has_member (item, "aims"))
			continue;
		numbers_of (item, "to", to, 3);
		to[1] += by;
		look_at (part_of (model, item, "node")->entity, to, side);
	}
	follow (model);
}

static void
test_apart (gconstpointer data)
{
	Model model;
	Moves moves;
	guint i, k, faults;

	open_model (&model, data);
	read_moves (&model, &moves);
	faults = count_faults (&model, &moves, TRUE, "as modelled");
	if (count_of (model.map, "joints") > 0)
	{
		go_to_middle (&model);
		faults += count_faults (&model, &moves, FALSE, "in the middle");
		/* and with every joint at one of its ends */
		for (i = 0; i < 1u << count_of (model.map, "joints"); i++)
		{
			g_autofree gchar *pose = g_strdup_printf ("ends %u", i);
			gboolean          again = FALSE;

			for (k = 0; k < count_of (model.map, "joints"); k++)
			{
				YamlMapping *joint = item_of (model.map, "joints", k);
				gfloat       limits[2] = { 0.0f, 0.0f };

				if (yaml_mapping_has_member (joint, "limits"))
					numbers_of (joint, "limits", limits, 2);
				else if ((i & 1u << k) != 0)
					again = TRUE;    /* it goes all round and has no ends */
				set_joint (&model, joint, limits[(i & 1u << k) != 0 ? 1 : 0]);
			}
			if (again)
				continue;
			follow (&model);
			faults += count_faults (&model, &moves, FALSE, pose);
		}
	}
	for (i = 0; i < count_of (model.map, "axles"); i++)
	{
		YamlMapping *axle = item_of (model.map, "axles", i);

		if (i > 0)
			continue;
		lift_axles (&model, (gfloat) yaml_mapping_get_double_member (axle, "up"));
		faults += count_faults (&model, &moves, FALSE, "axles up");
		lift_axles (&model, -(gfloat) yaml_mapping_get_double_member (axle, "down"));
		faults += count_faults (&model, &moves, FALSE, "axles down");
		lift_axles (&model, 0.0f);
		for (k = 0; k < 2; k++)
		{
			const gfloat half = (k == 0 ? 0.58f : -0.58f) / 2.0f;
			const gfloat turn[4] = { 0.0f, sinf (half), 0.0f, cosf (half) };

			lrg_entity3d_set_rotation (find_part (&model, "hub-front-left")->entity, turn);
			lrg_entity3d_set_rotation (find_part (&model, "hub-front-right")->entity, turn);
			faults += count_faults (&model, &moves, FALSE, k == 0 ? "steered left" : "steered right");
		}
	}
	g_assert_cmpuint (faults, ==, 0);
	clear_moves (&moves);
	close_model (&model);
}

static void
test_chain (gconstpointer data)
{
	g_autoptr(GArray) none = g_array_new (FALSE, FALSE, sizeof (gfloat));
	Model             model;
	Way               way;
	Part              shoe = { 0 };
	guint             i, k, n, faults = 0;

	open_model (&model, data);
	g_assert_cmpuint (count_of (model.map, "tracks"), ==, 2);
	for (i = 0; i < 2; i++)
	{
		YamlMapping *track = item_of (model.map, "tracks", i);
		const guint  count = (guint) yaml_mapping_get_int_member (track, "count");
		const gfloat pitch = (gfloat) yaml_mapping_get_double_member (track, "pitch");
		const gfloat offset = (gfloat) yaml_mapping_get_double_member (track, "offset");
		gfloat       a[2], b[2], lowest = G_MAXFLOAT, tightest = G_MAXFLOAT, chord;
		gfloat       m[16] = { 0.0f };

		if (shoe.asset == NULL)
			shoe.asset = g_strdup (yaml_mapping_get_string_member (track, "shoe") + strlen ("vehicles/"));
		read_way (&way, track);
		/* the sprocket comes first, and a tooth of it is one shoe */
		g_assert_true (g_str_has_prefix (yaml_mapping_get_string_member (item_of (track, "circles", 0), "node"), "sprocket-"));
		g_assert_cmpfloat_with_epsilon (2.0f * way.radius[0] * sinf ((gfloat) G_PI / (gfloat) yaml_mapping_get_int_member (track, "teeth")), pitch, 1e-3f);
		/* a whole number of shoes goes round */
		g_assert_cmpfloat_with_epsilon (way.length, count * pitch, 1e-3f);
		sample (&model, &shoe);
		/* shoes go by the length of the way, so on a circle they are chords of it and no
		 * shorter than on the smallest one that a shoe can lie on */
		for (k = 0; k < way.n; k++)
			if (way.arc[k] > pitch)
				tightest = MIN (tightest, way.radius[k]);
		chord = 2.0f * tightest * sinf (pitch / (2.0f * tightest));
		g_assert_cmpfloat (pitch - chord, <, 0.004f);
		m[10] = m[15] = 1.0f;
		m[14] = (gfloat) yaml_mapping_get_double_member (track, "z");
		for (n = 0; n < count; n++)
		{
			gfloat far, where[3];

			walk (&way, offset + n * pitch, a);
			walk (&way, offset + (n + 1) * pitch, b);
			far = hypotf (b[0] - a[0], b[1] - a[1]);
			g_assert_cmpfloat (far, >, chord - 1e-4f);
			g_assert_cmpfloat (far, <, 1.0001f * pitch);
			m[0] = m[5] = (b[0] - a[0]) / far;
			m[1] = (b[1] - a[1]) / far;
			m[4] = -m[1];
			m[12] = (a[0] + b[0]) / 2.0f;
			m[13] = (a[1] + b[1]) / 2.0f;
			for (k = 0; k < shoe.n_points; k++)
				lowest = MIN (lowest, m[1] * shoe.points[k * 3] + m[5] * shoe.points[k * 3 + 1] + m[13]);
			for (k = 0; k < model.parts->len; k++)
			{
				Part  *part = g_ptr_array_index (model.parts, k);
				gfloat deep;

				if (part->asset == NULL)
					continue;
				deep = goes_into (&model, &shoe, m, part, none, where);
				if (deep < TOUCH)
					continue;
				faults++;
				g_printerr ("shoe %u goes %.3f m into %s at %.2f %.2f %.2f\n", n, (gdouble) deep, part->name, (gdouble) where[0], (gdouble) where[1], (gdouble) where[2]);
			}
		}
		/* it stands on the ground */
		g_assert_cmpfloat_with_epsilon (lowest, 0.0f, 0.004f);
	}
	g_assert_cmpuint (faults, ==, 0);
	g_clear_object (&shoe.shape);
	g_free (shoe.points);
	g_free (shoe.asset);
	close_model (&model);
}

/* What digs is where the file says: the edge lies on the surface of its part, and it is the end of it. */
static void
test_tools (gconstpointer data)
{
	Model model;
	guint i;

	open_model (&model, data);
	g_assert_cmpuint (count_of (model.map, "tools"), >, 0);
	for (i = 0; i < count_of (model.map, "tools"); i++)
	{
		YamlMapping *tool = item_of (model.map, "tools", i);
		Part        *node = part_of (&model, tool, "node");
		gfloat       ends[2][3], m[16], in[3], nearest;
		guint        k, j;

		numbers_of (tool, "edge-from", ends[0], 3);
		numbers_of (tool, "edge-to", ends[1], 3);
		g_assert_cmpfloat (ends[0][2], <, 0.0f);
		g_assert_cmpfloat_with_epsilon (ends[0][2], -ends[1][2], 1e-4f);
		for (k = 0; k < 2; k++)
		{
			nearest = G_MAXFLOAT;
			for (j = 0; j < model.parts->len; j++)
			{
				Part *part = g_ptr_array_index (model.parts, j);

				if (part->asset == NULL || (part != node && lrg_entity3d_get_parent (part->entity) != node->entity))
					continue;
				lrg_entity3d_get_world_matrix (part->entity, m);
				from_world (m, ends[k], in);
				nearest = MIN (nearest, fabsf (lrg_sdf_shape_distance (shape_of (&model, part), in)));
			}
			g_test_message ("%s: the edge is %.3f m from its part", node->name, (gdouble) nearest);
			g_assert_cmpfloat (nearest, <, 0.03f);
		}
	}
	close_model (&model);
}

/* The 4x4 stands on its wheels where the model has them, drives, and climbs in low range. */
static void
test_drives (void)
{
	Model                     model;
	LrgMotorVehicleComponent *is;
	LrgMotorVehicle          *vehicle;
	g_autofree gchar         *folder = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", NULL);
	static const gchar *const hubs[] = { "hub-front-left", "hub-front-right", "hub-rear-left", "hub-rear-right" };
	gfloat                    was[4][3], at[3], speed;
	guint                     i, steps;

	g_setenv ("LRG_VEHICLE_PATH", folder, TRUE);
	open_model (&model, "offroader");
	is = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (find_part (&model, "offroader")->entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	g_assert_nonnull (is);
	for (i = 0; i < 4; i++)
		lrg_entity3d_get_position (find_part (&model, hubs[i])->entity, was[i]);
	for (i = 0; i < 240; i++)
		lrg_world3d_step (model.world, STEP);
	vehicle = lrg_motor_vehicle_component_get_vehicle (is);
	g_assert_nonnull (vehicle);
	for (i = 0; i < 4; i++)
	{
		lrg_entity3d_get_position (find_part (&model, hubs[i])->entity, at);
		g_test_message ("%s: %.3f %.3f %.3f, in the model %.3f %.3f %.3f", hubs[i], (gdouble) at[0], (gdouble) at[1], (gdouble) at[2], (gdouble) was[i][0], (gdouble) was[i][1], (gdouble) was[i][2]);
		g_assert_cmpfloat (between (at, was[i]), <, 0.03f);
	}
	g_assert_true (lrg_motor_vehicle_set_low (vehicle, TRUE));
	g_object_set (is, "throttle", 0.6f, NULL);
	for (i = 0; i < 300; i++)
		lrg_world3d_step (model.world, STEP);
	g_object_get (is, "speed", &speed, NULL);
	g_test_message ("in low range %.1f km/h after 5 s", (gdouble) speed * 3.6);
	g_assert_cmpfloat (speed, >, 2.0f);
	g_object_set (is, "throttle", 0.0f, "brake", 0.8f, NULL);
	for (steps = 0; steps < 600; steps++)
		lrg_world3d_step (model.world, STEP);
	g_object_get (is, "speed", &speed, NULL);
	g_assert_cmpfloat (fabsf (speed), <, 0.05f);
	lrg_entity3d_get_world_position (find_part (&model, "offroader")->entity, at);
	g_assert_cmpfloat (fabsf (at[1]), <, 0.05f);
	close_model (&model);
	g_unsetenv ("LRG_VEHICLE_PATH");
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GError) error = NULL;
	guint             i;
	gint              failed;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), &error));
	g_assert_no_error (error);
	for (i = 0; i < G_N_ELEMENTS (machines); i++)
	{
		static const struct { const gchar *name; GTestDataFunc run; } tests[] = {
			{ "files", test_files }, { "pivots", test_pivots }, { "reach", test_reach }, { "apart", test_apart }, { "chain", test_chain }, { "tools", test_tools }
		};
		guint k;

		for (k = 0; k < G_N_ELEMENTS (tests); k++)
		{
			g_autofree gchar *path = g_strdup_printf ("/machine-models/%s/%s", machines[i], tests[k].name);

			/* the 4x4 has neither chains nor tools */
			if (i < 2 || k < 4)
				g_test_add_data_func (path, machines[i], tests[k].run);
		}
	}
	g_test_add_func ("/machine-models/offroader/drives", test_drives);
	failed = g_test_run ();
	lrg_engine_shutdown (lrg_engine_get_default ());
	return failed;
}
