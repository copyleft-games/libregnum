/* lrg-air-grid-world.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirGrid: the shapes of an LrgWorld3D.  Every component that is a surface
 * has a part here with a mark of what it showed; when the mark is another one
 * its shapes are made anew, when only its place is, they are moved.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-grid-private.h"
#include "../core/lrg-asset-manager.h"
#include "../core/lrg-math3d.h"
#include "../destruction/lrg-destructible-mesh.h"
#include "../graphics/lrg-gltf-geometry.h"
#include "../graphics/lrg-material.h"
#include "lrg-air-report-private.h"
#include "../graphics/lrg-terrain-asset-private.h"
#include "../graphics/lrg-uv-unwrap.h"
#include "lrg-air-surface-component-private.h"
#include "../substance/lrg-made-of-private.h"
#include "../substance/lrg-substance-parts.h"
#include "../landscape/lrg-landscape-component.h"
#include "../lighting/lrg-trace-private.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-fracture.h"
#include "../scene/lrg-mesh-data.h"
#include "../scene/lrg-obj-writer.h"
#include "../voxel/lrg-voxel-components.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-destructible-component.h"
#include "../world3d/components/lrg-destructible-mesh-component.h"
#include "../world3d/components/lrg-joint-component.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-mesh-renderer-component-private.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/components/lrg-terrain-component.h"

typedef struct
{
	LrgComponent *component;     /* ref */
	gchar        *mark;          /* what it showed */
	guint64       version;       /* of the place of its entity */
	guint         generation;
	GArray       *shapes;        /* guint */
	GArray       *numbers;       /* guint: which piece each shape is */
	gulong        handler;       /* on the terrain */
	GObject      *watched;       /* ref */
	guint         chunks[2];     /* that it had */
	gint          touched[4];    /* its samples that changed: from x, z to x, z; empty when from > to */
	gulong        noted;         /* handler on the component */
	gboolean      stale;         /* a property of it changed */
	gconstpointer surface;       /* the LrgAirSurfaceComponent it had, only to compare */
	guint         surface_version;
	guint         looks;         /* since it was looked at closely */
	guint         said;          /* of the parts of materials, when it was */
} Part;

/* Looks between two close ones at a component that told of no change. */
#define CLOSE_LOOK 30u

typedef struct
{
	LrgAirGrid *grid;
	GHashTable *known;
	guint       generation;
	guint       changed;
} Sync;

void
_lrg_air_world_part_free (gpointer data)
{
	Part *part = data;

	if (part->watched != NULL)
	{
		g_signal_handler_disconnect (part->watched, part->handler);
		g_object_unref (part->watched);
	}
	g_signal_handler_disconnect (part->component, part->noted);
	g_object_unref (part->component);
	g_free (part->mark);
	g_array_unref (part->shapes);
	g_array_unref (part->numbers);
	g_free (part);
}

static void
on_component_changed (GObject    *component,
                      GParamSpec *pspec,
                      Part       *part)
{
	(void) component;
	(void) pspec;
	part->stale = TRUE;
}

/* ==========================================================================
 * Materials
 * ========================================================================== */

/* The surface that counts for an entity: its own or the nearest above. */
static LrgAirSurfaceComponent *
surface_of (LrgEntity3D *entity)
{
	for (; entity != NULL; entity = lrg_entity3d_get_parent (entity))
	{
		LrgComponent *c = lrg_entity3d_get_component (entity, LRG_TYPE_AIR_SURFACE_COMPONENT);

		if (c != NULL && lrg_component_get_enabled (c))
			return LRG_AIR_SURFACE_COMPONENT (c);
	}
	return NULL;
}

/* What it is made of, for whom sound or heat is on; NULL when neither is, when nobody says
 * it, or when somebody said what the air should take it for. */
static LrgMadeOf *
made_of (LrgEntity3D            *entity,
         LrgAirSurfaceComponent *surface,
         gboolean               *out_sound,
         gboolean               *out_warmth)
{
	*out_sound = *out_warmth = FALSE;
	if (lrg_substance_parts_get_generation () == 0)
		return NULL;
	if (surface != NULL)
	{
		g_autoptr(LrgAirMaterial) said = lrg_air_surface_component_ref_material (surface);

		if (said != NULL && !_lrg_air_surface_component_is_made (surface))
			return NULL;
	}
	*out_sound = lrg_substance_part_is_on (G_OBJECT (entity), "sound");
	*out_warmth = lrg_substance_part_is_on (G_OBJECT (entity), "heat");
	return *out_sound || *out_warmth ? lrg_made_of_find (entity) : NULL;
}

LrgAirMaterial *
_lrg_air_material_of_entity (LrgEntity3D    *entity,
                             const gchar    *more,
                             LrgAirGuessKind *out_kind)
{
	LrgAirSurfaceComponent   *surface = surface_of (entity);
	g_autoptr(LrgAirMaterial) material = surface != NULL ? lrg_air_surface_component_ref_material (surface) : NULL;
	const gchar              *name = lrg_entity3d_get_name (entity);
	LrgAirGuessKind           kind = LRG_AIR_GUESS_SAID;
	g_autoptr(LrgMadeOf)      made = NULL;
	gboolean                  sound;
	gboolean                  warmth;

	if (material == NULL)
	{
		/* what it is made of says more than what it is called */
		if (lrg_air_material_find_preset (more) != NULL)
		{
			material = lrg_air_material_new_guess (more);
			kind = LRG_AIR_GUESS_MATERIAL;
		}
		else
		{
			material = lrg_air_material_new_guess (name);
			kind = lrg_air_material_find_preset (name) != NULL ? LRG_AIR_GUESS_NAME : LRG_AIR_GUESS_NOTHING;
		}
	}
	else if (out_kind != NULL && !_lrg_air_surface_component_is_known (surface))
		kind = LRG_AIR_GUESS_NOTHING;          /* a word that means nothing here */
	made = made_of (entity, surface, &sound, &warmth);
	if (made != NULL)
	{
		g_autoptr(LrgAirMaterial) guess = g_steal_pointer (&material);

		material = lrg_made_of_make_air_material (made, guess, sound, warmth);
		kind = LRG_AIR_GUESS_SAID;
	}
	if (out_kind != NULL)
		*out_kind = kind;
	return g_steal_pointer (&material);
}

/* The number of an entity's material; @more is another name to guess from. */
static guint
material_of (Sync        *sync,
             LrgEntity3D *entity,
             const gchar *more)
{
	g_autoptr(LrgAirMaterial) material = _lrg_air_material_of_entity (entity, more, NULL);

	return lrg_air_grid_add_material (sync->grid, material);
}

gchar *
_lrg_air_name_of_material (LrgMeshRendererComponent *mr)
{
	GObject *material = lrg_mesh_renderer_component_get_effective_material (mr);
	gchar   *name = NULL;

	if (material == NULL)
		return NULL;
	if (LRG_IS_MATERIAL (material))
		return g_strdup (lrg_material_get_name (LRG_MATERIAL (material)));
	if (g_object_class_find_property (G_OBJECT_GET_CLASS (material), "name") != NULL)
		g_object_get (material, "name", &name, NULL);
	return name;
}

/* ==========================================================================
 * Parts
 * ========================================================================== */

/* Whether an entity, or one it hangs on, is a free body of the physics.  What
 * hangs on a joint is not: a door or a shutter is a wall that turns. */
static gboolean
moves_by_itself (LrgEntity3D *entity)
{
	for (; entity != NULL; entity = lrg_entity3d_get_parent (entity))
	{
		LrgComponent *body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);

		if (body != NULL && lrg_component_get_enabled (body) &&
		    lrg_rigid_body_component_get_body_kind (LRG_RIGID_BODY_COMPONENT (body)) == LRG_DYNAMICS_BODY_DYNAMIC)
		{
			LrgComponent *joint = lrg_entity3d_get_component (entity, LRG_TYPE_JOINT_COMPONENT);

			return joint == NULL || !lrg_component_get_enabled (joint) || lrg_joint_component_get_broken (LRG_JOINT_COMPONENT (joint));
		}
	}
	return FALSE;
}

/* Whether the air sees @component; with @visible only when it is drawn. */
static gboolean
is_shown (Sync         *sync,
          LrgComponent *component,
          gboolean      visible)
{
	LrgEntity3D            *entity = lrg_component_get_entity (component);
	LrgAirSurfaceComponent *surface;

	if (entity == NULL || !lrg_component_get_enabled (component) || !lrg_entity3d_is_active_in_hierarchy (entity)
	    || (visible && !lrg_entity3d_is_visible_in_hierarchy (entity)))
		return FALSE;
	if (_lrg_air_grid_get_skip_movers (sync->grid) && moves_by_itself (entity))
		return FALSE;
	surface = surface_of (entity);
	return surface == NULL || lrg_air_surface_component_get_solid (surface);
}

static void
drop_shapes (Sync *sync,
             Part *part)
{
	guint i;

	for (i = 0; i < part->shapes->len; i++)
		lrg_air_grid_remove_shape (sync->grid, g_array_index (part->shapes, guint, i));
	g_array_set_size (part->shapes, 0);
	g_array_set_size (part->numbers, 0);
}

/* The part of @component when that shows what it did: nothing was set, and its
 * surface is the same.  To describe a component takes a microsecond or two, and
 * a level has thousands; what tells nobody (a material that gets another name)
 * is found by the close look that is due now and then. */
static Part *
same_part (Sync         *sync,
           LrgComponent *component)
{
	Part                   *part = g_hash_table_lookup (sync->known, component);
	LrgAirSurfaceComponent *surface;

	if (part == NULL)
		return NULL;
	surface = surface_of (lrg_component_get_entity (component));
	if (part->stale || surface != part->surface
	    || (surface != NULL && _lrg_air_surface_component_get_version (surface) != part->surface_version)
	    || part->said != lrg_substance_parts_get_generation () || ++part->looks >= CLOSE_LOOK)
	{
		part->said = lrg_substance_parts_get_generation ();
		part->looks = 0;
		part->surface = surface;
		part->surface_version = surface != NULL ? _lrg_air_surface_component_get_version (surface) : 0;
		return NULL;
	}
	part->generation = sync->generation;
	return part;
}

/* The part of @component.  Sets @out_new when it shows something else than
 * before (@mark, taken) and has no shapes now. */
static Part *
part_of (Sync         *sync,
         LrgComponent *component,
         gchar        *mark,
         gboolean     *out_new)
{
	Part *part = g_hash_table_lookup (sync->known, component);

	if (part == NULL)
	{
		part = g_new0 (Part, 1);
		part->component = g_object_ref (component);
		part->shapes = g_array_new (FALSE, FALSE, sizeof (guint));
		part->numbers = g_array_new (FALSE, FALSE, sizeof (guint));
		part->noted = g_signal_connect (component, "notify", G_CALLBACK (on_component_changed), part);
		/* not all of a level in the same step */
		part->looks = g_hash_table_size (sync->known) % CLOSE_LOOK;
		g_hash_table_insert (sync->known, component, part);
	}
	part->generation = sync->generation;
	part->said = lrg_substance_parts_get_generation ();
	part->stale = FALSE;
	*out_new = g_strcmp0 (part->mark, mark) != 0;
	if (*out_new)
	{
		drop_shapes (sync, part);
		sync->changed++;
	}
	g_free (part->mark);
	part->mark = mark;
	return part;
}

static void
keep_shape (Part *part,
            guint shape,
            guint number)
{
	if (shape == LRG_AIR_NO_SHAPE)
		return;
	g_array_append_val (part->shapes, shape);
	g_array_append_val (part->numbers, number);
}

/* Moves the shapes of @part to where its entity is. */
static void
follow_entity (Sync         *sync,
               Part         *part,
               const gfloat *matrix)
{
	guint64 version = lrg_entity3d_get_world_version (lrg_component_get_entity (part->component));
	guint   i;

	if (version == part->version)
		return;
	part->version = version;
	for (i = 0; i < part->shapes->len; i++)
		lrg_air_grid_set_shape_matrix (sync->grid, g_array_index (part->shapes, guint, i), matrix);
	sync->changed += part->shapes->len > 0 ? 1u : 0u;
}

/* A number that is @object's alone.  Its address is that of another one once it
 * is gone.  0 for none. */
static guint64
number_of (gpointer object)
{
	static GQuark  quark = 0;
	static guint64 last = 0;
	guint64       *number;

	if (object == NULL)
		return 0;
	if (quark == 0)
		quark = g_quark_from_static_string ("lrg-air-number");
	number = g_object_get_qdata (G_OBJECT (object), quark);
	if (number == NULL)
	{
		number = g_new (guint64, 1);
		*number = ++last;
		g_object_set_qdata_full (G_OBJECT (object), quark, number, g_free);
	}
	return *number;
}

/* What a component's material depends on besides its shape. */
static gchar *
surface_mark (LrgEntity3D *entity)
{
	LrgAirSurfaceComponent   *surface = surface_of (entity);
	g_autoptr(LrgAirMaterial) material = surface != NULL ? lrg_air_surface_component_ref_material (surface) : NULL;
	g_autoptr(LrgMadeOf)      made = NULL;
	gboolean                  sound;
	gboolean                  warmth;

	made = made_of (entity, surface, &sound, &warmth);
	if (made != NULL)
	{
		g_autofree gchar *mark = _lrg_made_of_mark (made);

		return g_strdup_printf ("made:%d%d:%s", sound, warmth, mark);
	}
	/* one of the same name can have other numbers: whose it is and how often it
	 * was set says so */
	return material != NULL ? g_strdup_printf ("%s:%" G_GUINT64_FORMAT ":%u", lrg_air_material_get_name (material), number_of (surface),
	                                           _lrg_air_surface_component_get_version (surface))
	                        : g_strdup ("?");
}

/* ==========================================================================
 * Kinds of components
 * ========================================================================== */

static gchar *
find_file (LrgMeshRendererComponent *mr)
{
	const gchar     *asset = lrg_mesh_renderer_component_get_mesh_asset (mr);
	LrgAssetManager *manager = lrg_mesh_renderer_component_get_asset_manager (mr);
	gchar           *path = NULL;

	if (asset == NULL || *asset == '\0')
		return NULL;
	/* the level looked beside itself and in its project */
	if (_lrg_mesh_renderer_component_get_mesh_file (mr) != NULL)
		return g_strdup (_lrg_mesh_renderer_component_get_mesh_file (mr));
	if (manager != NULL)
		path = lrg_asset_manager_resolve_reference (manager, asset);
	return path != NULL ? path : g_file_test (asset, G_FILE_TEST_IS_REGULAR) ? g_strdup (asset) : NULL;
}

/* Adds one mesh, each part of it with the material of its name. */
static void
add_mesh_data (Sync              *sync,
               Part              *part,
               LrgEntity3D       *entity,
               const LrgMeshData *mesh,
               const gfloat      *matrix,
               const gchar       *hint)
{
	gsize              n_floats = 0;
	gsize              n_indices = 0;
	const gfloat      *positions = lrg_mesh_data_get_positions (mesh, &n_floats);
	const guint32     *indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	guint              material = material_of (sync, entity, hint);
	guint              n_parts = lrg_mesh_data_get_n_submeshes (mesh);
	g_autofree guint8 *each = NULL;

	if (positions == NULL || indices == NULL || n_indices < 3u)
		return;
	if (n_parts > 1)
	{
		g_autofree guint8 *by_part = g_new (guint8, n_parts);
		guint              i;

		for (i = 0; i < n_parts; i++)
		{
			const gchar      *name = NULL;
			const gchar      *slot_name = NULL;
			g_autofree gchar *both = NULL;
			guint             slot = 0;

			lrg_mesh_data_get_submesh (mesh, i, &name, &slot, NULL, NULL);
			slot_name = lrg_mesh_data_get_material_slot_name (mesh, slot);
			both = g_strdup_printf ("%s %s", slot_name != NULL ? slot_name : "", name != NULL ? name : "");
			by_part[i] = (guint8) material_of (sync, entity, both);
		}
		each = g_new (guint8, n_indices / 3u);
		for (i = 0; i < n_indices / 3u; i++)
			each[i] = by_part[MIN (lrg_mesh_data_get_triangle_submesh (mesh, i), n_parts - 1u)];
	}
	keep_shape (part, lrg_air_grid_add_mesh (sync->grid, positions, n_floats, indices, n_indices, matrix, material, each), 0);
}

static void
sync_renderer (Sync         *sync,
               LrgComponent *component)
{
	LrgMeshRendererComponent *mr = LRG_MESH_RENDERER_COMPONENT (component);
	LrgEntity3D              *entity = lrg_component_get_entity (component);
	const LrgMeshData        *data;
	GrlModel                 *model;
	g_autofree gchar         *surface = NULL;
	g_autofree gchar         *hint = NULL;
	const gchar              *asset;
	LrgPrimitiveType          primitive;
	gfloat                    params[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	gfloat                    matrix[16];
	gboolean                  fresh;
	Part                     *part;

	/* a breakable one that broke is drawn piece by piece: see below */
	if (!is_shown (sync, component, TRUE))
		return;
	part = same_part (sync, component);
	if (part != NULL)
	{
		if (part->version != lrg_entity3d_get_world_version (entity))
		{
			lrg_entity3d_get_world_matrix (entity, matrix);
			follow_entity (sync, part, matrix);
		}
		return;
	}
	data = lrg_mesh_renderer_component_get_mesh_data (mr);
	model = lrg_mesh_renderer_component_get_model (mr);
	asset = lrg_mesh_renderer_component_get_mesh_asset (mr);
	primitive = lrg_mesh_renderer_component_get_primitive (mr);
	if (data == NULL && asset == NULL)
		_lrg_trace_primitive_params (mr, primitive, params);
	surface = surface_mark (entity);
	hint = _lrg_air_name_of_material (mr);
	part = part_of (sync, component,
	                g_strdup_printf ("%" G_GUINT64_FORMAT ":%s:%" G_GUINT64_FORMAT ":%d:%g:%g:%g:%s:%s",
	                                 data != NULL ? _lrg_mesh_renderer_component_get_mesh_data_serial (mr) : 0,
	                                 asset != NULL ? asset : "", data == NULL && asset == NULL ? number_of (model) : 0,
	                                 (gint) primitive, (gdouble) params[0], (gdouble) params[1], (gdouble) params[2], surface,
	                                 hint != NULL ? hint : ""),
	                &fresh);
	lrg_entity3d_get_world_matrix (entity, matrix);
	if (fresh)
	{
		part->version = lrg_entity3d_get_world_version (entity);
		if (data != NULL)
			add_mesh_data (sync, part, entity, data, matrix, hint);
		else if (asset != NULL && *asset != '\0')
		{
			g_autofree gchar *file = find_file (mr);
			g_autofree gchar *low = file != NULL ? g_ascii_strdown (file, -1) : NULL;

			if (low != NULL && (g_str_has_suffix (low, ".glb") || g_str_has_suffix (low, ".gltf")))
			{
				g_autoptr(LrgGltfGeometry) geo = lrg_gltf_geometry_new_from_file (file, NULL);
				guint                      i;

				for (i = 0; geo != NULL && i < lrg_gltf_geometry_get_primitive_count (geo); i++)
				{
					guint             nv = 0;
					guint             ni = 0;
					const gfloat     *positions = lrg_gltf_geometry_get_positions (geo, i, &nv);
					const guint32    *indices = lrg_gltf_geometry_get_indices (geo, i, &ni);
					gint              m = lrg_gltf_geometry_get_primitive_material (geo, i);
					const gchar      *slot = m >= 0 ? lrg_gltf_geometry_get_material_name (geo, (guint) m) : NULL;
					const gchar      *node = lrg_gltf_geometry_get_primitive_node_name (geo, i);
					g_autofree gchar *both = g_strdup_printf ("%s %s %s", hint != NULL ? hint : "", slot != NULL ? slot : "",
					                                          node != NULL ? node : "");

					keep_shape (part, lrg_air_grid_add_mesh (sync->grid, positions, (gsize) nv * 3u, indices, ni, matrix,
					                                         material_of (sync, entity, both), NULL), i);
				}
			}
			else if (low != NULL && g_str_has_suffix (low, ".obj"))
			{
				g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new_from_obj (file, NULL);

				if (mesh != NULL)
					add_mesh_data (sync, part, entity, mesh, matrix, hint);
			}
			else if (model != NULL)
			{
				g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new_from_model (model, NULL);

				if (mesh != NULL)
					add_mesh_data (sync, part, entity, mesh, matrix, hint);
			}
		}
		else if (model != NULL && primitive == LRG_PRIMITIVE_MESH)
		{
			g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new_from_model (model, NULL);

			if (mesh != NULL)
				add_mesh_data (sync, part, entity, mesh, matrix, hint);
		}
		else
		{
			g_autoptr(LrgUvMesh)   uv = lrg_uv_mesh_new_primitive (primitive, params);
			g_autoptr(LrgMeshData) mesh = uv != NULL ? lrg_mesh_data_new_from_uv_mesh (uv) : NULL;

			if (mesh != NULL)
				add_mesh_data (sync, part, entity, mesh, matrix, hint);
		}
	}
	follow_entity (sync, part, matrix);
}

/* Colliders count where nothing is drawn: an invisible wall, a ground. */
static void
sync_collider (Sync         *sync,
               LrgComponent *component)
{
	LrgColliderComponent3D *collider = LRG_COLLIDER_COMPONENT3D (component);
	LrgEntity3D            *entity = lrg_component_get_entity (component);
	LrgComponent           *body;
	LrgCollider3DKind       kind;
	g_autofree gchar       *surface = NULL;
	gfloat                  half[3];
	gfloat                  offset[3];
	gfloat                  euler[3];
	gfloat                  radians[3];
	gfloat                  local[16];
	gfloat                  world[16];
	gfloat                  matrix[16];
	gfloat                  quat[4];
	const gfloat            one[3] = { 1.0f, 1.0f, 1.0f };
	const gfloat            slab[3] = { 2000.0f, 500.0f, 2000.0f };
	gfloat                  radius;
	gfloat                  height;
	gboolean                fresh;
	Part                   *part;
	guint                   i;

	if (!is_shown (sync, component, FALSE) || lrg_collider_component3d_get_trigger (collider)
	    || lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) != NULL
	    || lrg_entity3d_get_component (entity, LRG_TYPE_TERRAIN_COMPONENT) != NULL)
		return;
	part = same_part (sync, component);
	if (part != NULL && part->version == lrg_entity3d_get_world_version (entity))
		return;
	/* what moves by itself without being drawn is a person or a car */
	body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	if (body != NULL
	    && lrg_rigid_body_component_get_body_kind (LRG_RIGID_BODY_COMPONENT (body)) != LRG_DYNAMICS_BODY_STATIC)
		return;
	kind = lrg_collider_component3d_get_kind (collider);
	/* their triangles are inside the physics; planes have no size */
	if (kind == LRG_COLLIDER3D_CONVEX || kind == LRG_COLLIDER3D_MESH)
		return;
	lrg_collider_component3d_get_half_extents (collider, half);
	lrg_collider_component3d_get_offset (collider, offset);
	lrg_collider_component3d_get_rotation (collider, euler);
	radius = lrg_collider_component3d_get_radius (collider);
	height = lrg_collider_component3d_get_half_height (collider);
	surface = surface_mark (entity);
	part = part_of (sync, component,
	                g_strdup_printf ("%d:%g:%g:%g:%g:%g:%g:%g:%g:%g:%g:%g:%s", (gint) kind, (gdouble) half[0], (gdouble) half[1],
	                                 (gdouble) half[2], (gdouble) radius, (gdouble) height, (gdouble) offset[0],
	                                 (gdouble) offset[1], (gdouble) offset[2], (gdouble) euler[0], (gdouble) euler[1],
	                                 (gdouble) euler[2], surface),
	                &fresh);
	if (!fresh && part->version == lrg_entity3d_get_world_version (entity))
		return;
	for (i = 0; i < 3; i++)
		radians[i] = euler[i] * (gfloat) (G_PI / 180.0);
	lrg_math3d_euler_to_quat (radians, quat);
	lrg_math3d_compose_quat (offset, quat, one, local);
	lrg_entity3d_get_world_matrix (entity, world);
	lrg_math3d_multiply (world, local, matrix);
	if (kind == LRG_COLLIDER3D_PLANE)
	{
		/* solid below its own +Y as far as a level goes */
		const gfloat down[3] = { 0.0f, -slab[1], 0.0f };
		const gfloat still[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		gfloat       below[16];
		gfloat       whole[16];

		lrg_math3d_compose_quat (down, still, one, below);
		lrg_math3d_multiply (matrix, below, whole);
		memcpy (matrix, whole, sizeof whole);
	}
	if (fresh)
	{
		guint material = material_of (sync, entity, NULL);

		part->version = lrg_entity3d_get_world_version (entity);
		if (kind == LRG_COLLIDER3D_BOX)
			keep_shape (part, lrg_air_grid_add_box (sync->grid, half, matrix, material), 0);
		else if (kind == LRG_COLLIDER3D_PLANE)
			keep_shape (part, lrg_air_grid_add_box (sync->grid, slab, matrix, material), 1);
		else
		{
			gfloat                 params[4] = { radius, 0.0f, 0.0f, 0.0f };
			g_autoptr(LrgUvMesh)   uv = NULL;
			g_autoptr(LrgMeshData) mesh = NULL;

			if (kind != LRG_COLLIDER3D_SPHERE)
				params[1] = 2.0f * (kind == LRG_COLLIDER3D_CAPSULE ? height + radius : height);
			uv = lrg_uv_mesh_new_primitive (kind == LRG_COLLIDER3D_SPHERE ? LRG_PRIMITIVE_UV_SPHERE : LRG_PRIMITIVE_CYLINDER,
			                                params);
			mesh = uv != NULL ? lrg_mesh_data_new_from_uv_mesh (uv) : NULL;
			if (mesh != NULL)
				add_mesh_data (sync, part, entity, mesh, matrix, NULL);
		}
		return;
	}
	follow_entity (sync, part, matrix);
}

static void
on_terrain_changed (LrgTerrainAsset *asset,
                    gint             kind,
                    guint            layer,
                    guint            x,
                    guint            z,
                    guint            width,
                    guint            height,
                    gpointer         data)
{
	Part *part = data;

	if (kind != LRG_TERRAIN_EDIT_HEIGHTS && kind != LRG_TERRAIN_EDIT_HOLES)
		return;
	part->touched[0] = MIN (part->touched[0], (gint) MIN (x, (guint) G_MAXINT));
	part->touched[1] = MIN (part->touched[1], (gint) MIN (z, (guint) G_MAXINT));
	part->touched[2] = MAX (part->touched[2], (gint) MIN ((guint64) x + width, (guint64) G_MAXINT));
	part->touched[3] = MAX (part->touched[3], (gint) MIN ((guint64) z + height, (guint64) G_MAXINT));
}

static void
touch_nothing (Part *part)
{
	part->touched[0] = part->touched[1] = G_MAXINT;
	part->touched[2] = part->touched[3] = -1;
}

/* One piece of a terrain, without the skirts, when some of it is under or in the
 * grid: a level of kilometres can have a small box of air. */
static void
add_chunk (Sync            *sync,
           Part            *part,
           LrgTerrainAsset *asset,
           guint            x,
           guint            z,
           guint            number,
           const gfloat    *matrix,
           guint            material)
{
	const guint         res = lrg_terrain_asset_get_resolution (asset);
	guint               n_grid = (res + 1u) * (res + 1u);
	g_autofree guint32 *indices = NULL;
	gfloat              lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
	gfloat              hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	gfloat              min[3];
	gfloat              max[3];
	TerrainChunkMesh    mesh;
	guint               shape;
	guint               n = 0;
	guint               i;
	guint               k;

	if (!_lrg_terrain_asset_build_chunk (asset, x, z, 0, &mesh))
		return;
	for (i = 0; i < 8; i++)
		for (k = 0; k < 3; k++)
		{
			const gfloat at = matrix[k] * ((i & 1u) ? mesh.max[0] : mesh.min[0]) + matrix[4u + k] * ((i & 2u) ? mesh.max[1] : mesh.min[1])
			                  + matrix[8u + k] * ((i & 4u) ? mesh.max[2] : mesh.min[2]) + matrix[12u + k];

			lo[k] = MIN (lo[k], at);
			hi[k] = MAX (hi[k], at);
		}
	_lrg_air_grid_get_box (sync->grid, min, max);
	/* below a hill the ground is solid, so its height does not count */
	if (hi[0] < min[0] || lo[0] > max[0] || hi[2] < min[2] || lo[2] > max[2])
	{
		_lrg_terrain_chunk_mesh_clear (&mesh);
		return;
	}
	n_grid = MIN (n_grid, mesh.n_vertices);
	indices = g_new (guint32, MAX (mesh.n_indices, 1u));
	for (i = 0; i + 2u < mesh.n_indices; i += 3u)
	{
		if (mesh.indices[i] >= n_grid || mesh.indices[i + 1u] >= n_grid || mesh.indices[i + 2u] >= n_grid)
			continue;
		indices[n++] = mesh.indices[i];
		indices[n++] = mesh.indices[i + 1u];
		indices[n++] = mesh.indices[i + 2u];
	}
	shape = lrg_air_grid_add_mesh (sync->grid, mesh.positions, (gsize) n_grid * 3u, indices, n, matrix, material, NULL);
	_lrg_air_grid_set_ground (sync->grid, shape);
	keep_shape (part, shape, number);
	_lrg_terrain_chunk_mesh_clear (&mesh);
}

static void
sync_terrain (Sync         *sync,
              LrgComponent *component)
{
	LrgEntity3D      *entity = lrg_component_get_entity (component);
	LrgTerrainAsset  *asset;
	LrgBoundingBox3D  box;
	g_autofree gchar *surface = NULL;
	gfloat            matrix[16];
	guint             material;
	guint             nx = 0;
	guint             nz = 0;
	guint             res;
	guint             x;
	guint             z;
	guint             i;
	gboolean          fresh;
	Part             *part;

	if (!is_shown (sync, component, TRUE))
		return;
	/* asking for the bounds loads the file */
	(void) lrg_component_get_bounds (component, &box);
	asset = lrg_terrain_component_get_asset (LRG_TERRAIN_COMPONENT (component));
	if (asset == NULL)
		return;
	surface = surface_mark (entity);
	/* what lies in the box changes with where it stands */
	part = part_of (sync, component,
	                g_strdup_printf ("%p:%" G_GUINT64_FORMAT ":%s", (gpointer) asset, lrg_entity3d_get_world_version (entity), surface),
	                &fresh);
	if (!fresh && part->touched[0] > part->touched[2])
		return;
	lrg_entity3d_get_world_matrix (entity, matrix);
	material = material_of (sync, entity, "terrain");
	lrg_terrain_asset_get_chunks (asset, &nx, &nz);
	res = MAX (lrg_terrain_asset_get_resolution (asset), 1u);
	if (part->watched != (GObject *) asset)
	{
		if (part->watched != NULL)
		{
			g_signal_handler_disconnect (part->watched, part->handler);
			g_object_unref (part->watched);
		}
		part->watched = G_OBJECT (g_object_ref (asset));
		part->handler = g_signal_connect (asset, "region-changed", G_CALLBACK (on_terrain_changed), part);
		fresh = TRUE;
	}
	/* another size: the numbers mean other pieces */
	if (nx != part->chunks[0] || nz != part->chunks[1])
		fresh = TRUE;
	part->chunks[0] = nx;
	part->chunks[1] = nz;
	if (fresh)
		drop_shapes (sync, part);
	for (z = 0; z < nz; z++)
		for (x = 0; x < nx; x++)
		{
			const guint number = x + z * nx;

			/* neighbours share their edges and look one sample further for normals */
			if (!fresh && ((gint64) (x + 1u) * res + 1 < part->touched[0] || (gint64) x * res - 1 > part->touched[2]
			               || (gint64) (z + 1u) * res + 1 < part->touched[1] || (gint64) z * res - 1 > part->touched[3]))
				continue;
			for (i = 0; !fresh && i < part->numbers->len; i++)
				if (g_array_index (part->numbers, guint, i) == number)
				{
					lrg_air_grid_remove_shape (sync->grid, g_array_index (part->shapes, guint, i));
					g_array_remove_index_fast (part->numbers, i);
					g_array_remove_index_fast (part->shapes, i);
					break;
				}
			add_chunk (sync, part, asset, x, z, number, matrix, material);
		}
	touch_nothing (part);
	sync->changed++;
}

/* The ground of a landscape under the grid, a sample every half metre, or, when
 * that is more, every cell; at most 2048 along a side. */
static void
sync_landscape (Sync         *sync,
                LrgComponent *component)
{
	LrgLandscapeComponent    *land = LRG_LANDSCAPE_COMPONENT (component);
	LrgEntity3D              *entity = lrg_component_get_entity (component);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	g_autoptr(LrgMeshData)    mesh = NULL;
	g_autofree gchar         *surface = NULL;
	g_autofree gchar         *path = NULL;
	g_autofree gfloat        *heights = NULL;
	gfloat                    origin[3];
	guint                     cells[3];
	gfloat                    step;
	guint                     nx;
	guint                     nz;
	guint                     x;
	guint                     z;
	guint                     shape;
	gboolean                  fresh;
	Part                     *part;

	if (!is_shown (sync, component, TRUE))
		return;
	surface = surface_mark (entity);
	/* another file is another ground */
	g_object_get (land, "landscape-path", &path, NULL);
	part = part_of (sync, component,
	                g_strdup_printf ("land:%" G_GUINT64_FORMAT ":%s:%s", lrg_entity3d_get_world_version (entity), surface,
	                                 path != NULL ? path : ""),
	                &fresh);
	if (!fresh)
		return;
	snap = lrg_air_grid_ref_snapshot (sync->grid);
	lrg_air_snapshot_get_origin (snap, origin);
	lrg_air_snapshot_get_n_cells (snap, 0, cells);
	/* finer than the cells helps nobody */
	step = MAX (0.5f, lrg_air_snapshot_get_cell_size (snap, 0));
	step = MAX (step, (gfloat) MAX (cells[0], cells[2]) * lrg_air_snapshot_get_cell_size (snap, 0) / 2048.0f);
	nx = (guint) ceilf ((gfloat) cells[0] * lrg_air_snapshot_get_cell_size (snap, 0) / step) + 3u;
	nz = (guint) ceilf ((gfloat) cells[2] * lrg_air_snapshot_get_cell_size (snap, 0) / step) + 3u;
	mesh = lrg_mesh_data_new ();
	lrg_mesh_data_reserve (mesh, nx * nz, nx * nz * 2u);
	heights = g_new (gfloat, (gsize) nx * nz);
	for (z = 0; z < nz; z++)
		for (x = 0; x < nx; x++)
		{
			gfloat px = origin[0] + step * ((gfloat) x - 1.0f);
			gfloat pz = origin[2] + step * ((gfloat) z - 1.0f);
			gfloat y = 0.0f;

			heights[z * nx + x] = lrg_landscape_component_height_at (land, px, pz, &y) ? y : G_MAXFLOAT;
			lrg_mesh_data_add_vertex (mesh, px, heights[z * nx + x] < G_MAXFLOAT ? y : 0.0f, pz);
		}
	for (z = 0; z + 1u < nz; z++)
		for (x = 0; x + 1u < nx; x++)
		{
			guint a = z * nx + x;

			if (heights[a] == G_MAXFLOAT || heights[a + 1u] == G_MAXFLOAT || heights[a + nx] == G_MAXFLOAT
			    || heights[a + nx + 1u] == G_MAXFLOAT)
				continue;
			lrg_mesh_data_add_triangle (mesh, a, a + nx, a + 1u);
			lrg_mesh_data_add_triangle (mesh, a + 1u, a + nx, a + nx + 1u);
		}
	{
		gsize          n_floats = 0;
		gsize          n_indices = 0;
		const gfloat  *positions = lrg_mesh_data_get_positions (mesh, &n_floats);
		const guint32 *indices = lrg_mesh_data_get_indices (mesh, &n_indices);

		shape = lrg_air_grid_add_mesh (sync->grid, positions, n_floats, indices, n_indices, NULL,
		                               material_of (sync, entity, "grass"), NULL);
	}
	_lrg_air_grid_set_ground (sync->grid, shape);
	keep_shape (part, shape, 0);
}

static void
sync_voxels (Sync         *sync,
             LrgComponent *component)
{
	LrgVoxelWorld *world = lrg_voxel_world_component_get_world (LRG_VOXEL_WORLD_COMPONENT (component));
	gboolean       fresh;
	Part          *part;

	if (world == NULL || !is_shown (sync, component, TRUE))
		return;
	part = part_of (sync, component, lrg_substance_parts_get_generation () != 0
	                                       ? g_strdup_printf ("voxels:%p:%d%d", (gpointer) world, lrg_substance_part_is_on (G_OBJECT (lrg_component_get_entity (component)), "sound"),
	                                                          lrg_substance_part_is_on (G_OBJECT (lrg_component_get_entity (component)), "heat"))
	                                       : g_strdup_printf ("voxels:%p", (gpointer) world), &fresh);
	if (fresh)
		keep_shape (part, lrg_air_grid_add_voxels (sync->grid, world), 0);
}

/* ==========================================================================
 * Broken things
 * ========================================================================== */

typedef const LrgFractureChunk * (*PieceFunc) (LrgComponent *component,
                                               guint         index,
                                               gfloat       *matrix);

static const LrgFractureChunk *
body_piece (LrgComponent *component,
            guint         index,
            gfloat       *matrix)
{
	LrgDestructibleComponent *dc = LRG_DESTRUCTIBLE_COMPONENT (component);
	LrgFracture              *fracture = lrg_destructible_component_get_fracture (dc);
	LrgWorld3D               *world = lrg_component_get_world3d (component);
	LrgDynamicsWorld         *physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;

	if (fracture == NULL || physics == NULL
	    || !lrg_dynamics_world_get_transform (physics, lrg_destructible_component_get_chunk_body (dc, index), matrix, NULL))
		return NULL;
	return lrg_fracture_get_chunk (fracture, index);
}

static const LrgFractureChunk *
rubble_piece (LrgComponent *component,
              guint         index,
              gfloat       *matrix)
{
	LrgDestructibleMeshComponent *dc = LRG_DESTRUCTIBLE_MESH_COMPONENT (component);
	LrgDestructibleMesh          *mesh = lrg_destructible_mesh_component_get_destructible (dc);
	guint                         n = lrg_destructible_mesh_get_chunk_count (mesh);
	const LrgFractureChunk       *chunk;
	guint                         part = 0;

	if (index < n)
	{
		chunk = lrg_destructible_mesh_get_chunk (mesh, index, &part);
		return chunk != NULL && part == lrg_destructible_mesh_component_get_part (dc)
		       && lrg_destructible_mesh_get_chunk_matrix (mesh, index, matrix) ? chunk : NULL;
	}
	chunk = lrg_destructible_mesh_get_shard (mesh, index - n, &part, matrix);
	return part == lrg_destructible_mesh_component_get_part (dc) ? chunk : NULL;
}

/* Whether a piece is free to move, for grids that leave such things out. */
static gboolean
piece_moves (LrgComponent *component,
             guint         index)
{
	LrgWorld3D         *world = lrg_component_get_world3d (component);
	LrgDynamicsWorld   *physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
	LrgDynamicsBodyKind kind;
	guint               body = 0;

	if (physics == NULL)
		return FALSE;
	if (LRG_IS_DESTRUCTIBLE_COMPONENT (component))
		body = lrg_destructible_component_get_chunk_body (LRG_DESTRUCTIBLE_COMPONENT (component), index);
	else
	{
		LrgDestructibleMesh *mesh = lrg_destructible_mesh_component_get_destructible (LRG_DESTRUCTIBLE_MESH_COMPONENT (component));

		/* shards always fly */
		if (index >= lrg_destructible_mesh_get_chunk_count (mesh))
			return TRUE;
		if (lrg_destructible_mesh_get_chunk_state (mesh, index) == LRG_DESTRUCTION_CHUNK_ATTACHED)
			return FALSE;
		return TRUE;
	}
	return lrg_dynamics_world_get_body_kind (physics, body, &kind, NULL) && kind == LRG_DYNAMICS_BODY_DYNAMIC;
}

/* Pieces come, go and fall one by one. */
static void
sync_pieces (Sync         *sync,
             LrgComponent *component,
             guint         n,
             PieceFunc     get)
{
	LrgEntity3D              *entity = lrg_component_get_entity (component);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	g_autoptr(GHashTable)     have = g_hash_table_new (NULL, NULL);
	g_autofree gchar         *name = NULL;
	gfloat                    least;
	gboolean                  fresh;
	guint                     material;
	Part                     *part;
	guint                     i;

	name = lrg_substance_parts_get_generation () != 0 ? surface_mark (entity) : NULL;
	part = part_of (sync, component, name != NULL && g_str_has_prefix (name, "made:") ? g_strdup_printf ("pieces:%s", name) : g_strdup ("pieces"), &fresh);
	g_clear_pointer (&name, g_free);
	if (g_object_class_find_property (G_OBJECT_GET_CLASS (component), "material") != NULL)
		g_object_get (component, "material", &name, NULL);
	material = material_of (sync, entity, name);
	snap = lrg_air_grid_ref_snapshot (sync->grid);
	/* what is smaller than a cell hides nothing */
	least = lrg_air_snapshot_get_cell_size (snap, 0);
	least = least * least * least;
	for (i = 0; i < part->numbers->len; i++)
		g_hash_table_insert (have, GUINT_TO_POINTER (g_array_index (part->numbers, guint, i) + 1u),
		                     GUINT_TO_POINTER (g_array_index (part->shapes, guint, i)));
	g_array_set_size (part->numbers, 0);
	g_array_set_size (part->shapes, 0);
	for (i = 0; i < n; i++)
	{
		gfloat                  matrix[16];
		const LrgFractureChunk *chunk = get (component, i, matrix);
		guint                   shape;

		if (chunk == NULL || lrg_fracture_chunk_get_volume (chunk) < least)
			continue;
		if (_lrg_air_grid_get_skip_movers (sync->grid) && piece_moves (component, i))
			continue;
		shape = GPOINTER_TO_UINT (g_hash_table_lookup (have, GUINT_TO_POINTER (i + 1u)));
		if (shape != LRG_AIR_NO_SHAPE)
		{
			lrg_air_grid_set_shape_matrix (sync->grid, shape, matrix);
			g_hash_table_remove (have, GUINT_TO_POINTER (i + 1u));
		}
		else
		{
			guint              np = 0;
			guint              ni = 0;
			const gfloat      *positions = lrg_fracture_chunk_get_positions (chunk, &np);
			const guint32     *indices = lrg_fracture_chunk_get_indices (chunk, &ni);
			g_autofree gfloat *moved = g_memdup2 (positions, (gsize) np * sizeof (gfloat));
			gfloat             com[3];
			guint              k;

			/* a piece turns about its centre of mass */
			lrg_fracture_chunk_get_center_of_mass (chunk, com);
			for (k = 0; k < np; k++)
				moved[k] -= com[k % 3u];
			shape = lrg_air_grid_add_mesh (sync->grid, moved, np, indices, ni, matrix, material, NULL);
			sync->changed++;
		}
		keep_shape (part, shape, i);
	}
	{
		GHashTableIter iter;
		gpointer       value;

		g_hash_table_iter_init (&iter, have);
		while (g_hash_table_iter_next (&iter, NULL, &value))
		{
			lrg_air_grid_remove_shape (sync->grid, GPOINTER_TO_UINT (value));
			sync->changed++;
		}
	}
}

static void
sync_broken (Sync         *sync,
             LrgComponent *component)
{
	LrgDestructibleComponent *dc = LRG_DESTRUCTIBLE_COMPONENT (component);

	if (lrg_component_get_entity (component) != NULL && lrg_destructible_component_is_broken (dc))
		sync_pieces (sync, component, lrg_destructible_component_get_chunk_count (dc), body_piece);
}

static void
sync_rubble (Sync         *sync,
             LrgComponent *component)
{
	LrgDestructibleMesh *mesh
		= lrg_destructible_mesh_component_get_destructible (LRG_DESTRUCTIBLE_MESH_COMPONENT (component));

	if (lrg_component_get_entity (component) != NULL && mesh != NULL)
		sync_pieces (sync, component, lrg_destructible_mesh_get_chunk_count (mesh) + lrg_destructible_mesh_get_shard_count (mesh),
		             rubble_piece);
}

/* ==========================================================================
 * All of it
 * ========================================================================== */

guint
_lrg_air_world_sync (LrgAirGrid *grid,
                     LrgWorld3D *world,
                     GHashTable *known)
{
	const struct
	{
		GType type;
		void  (*func) (Sync         *sync,
		               LrgComponent *component);
	} kinds[] = {
		{ LRG_TYPE_MESH_RENDERER_COMPONENT, sync_renderer },
		{ LRG_TYPE_COLLIDER_COMPONENT3D, sync_collider },
		{ LRG_TYPE_TERRAIN_COMPONENT, sync_terrain },
		{ LRG_TYPE_LANDSCAPE_COMPONENT, sync_landscape },
		{ LRG_TYPE_VOXEL_WORLD_COMPONENT, sync_voxels },
		{ LRG_TYPE_DESTRUCTIBLE_COMPONENT, sync_broken },
		{ LRG_TYPE_DESTRUCTIBLE_MESH_COMPONENT, sync_rubble }
	};
	static guint         generation = 0;
	g_autoptr(GPtrArray) all = NULL;
	g_autofree guint8   *which = NULL;
	GType                last = G_TYPE_INVALID;
	guint                last_kind = 0;
	GHashTableIter iter;
	gpointer       value;
	Sync           sync;
	guint          i;
	guint          k;

	sync.grid = grid;
	sync.known = known;
	sync.generation = (guint) g_atomic_int_add (&generation, 1) + 1u;
	sync.changed = 0;
	/* one walk through the level for all kinds, which then come in order */
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_COMPONENT);
	which = g_new (guint8, all->len + 1u);
	for (i = 0; i < all->len; i++)
	{
		const GType type = G_OBJECT_TYPE (g_ptr_array_index (all, i));

		if (type != last)
		{
			last = type;
			for (last_kind = 0; last_kind < G_N_ELEMENTS (kinds) && !g_type_is_a (type, kinds[last_kind].type); last_kind++)
				;
		}
		which[i] = (guint8) last_kind;
	}
	for (k = 0; k < G_N_ELEMENTS (kinds); k++)
		for (i = 0; i < all->len; i++)
			if (which[i] == k)
				kinds[k].func (&sync, g_ptr_array_index (all, i));
	/* gone, or not shown any more */
	g_hash_table_iter_init (&iter, known);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		Part *part = value;

		if (part->generation == sync.generation)
			continue;
		sync.changed += part->shapes->len > 0 ? 1u : 0u;
		drop_shapes (&sync, part);
		g_hash_table_iter_remove (&iter);
	}
	return sync.changed;
}
