/* lrg-destructible-tilemap.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructibleTilemap.
 *
 * Every solid cell of the layer is a node of an LrgStressSolver at the
 * cell centre, in metres with y up (row r of a map h rows high sits at
 * y = (h - 1 - r + 0.5) * cell height), mass = density x cell area x
 * depth. Edge neighbours are bonded with area = edge length x depth and
 * the weaker material's limits. The bottom row and `anchor` tiles are
 * anchors. A changed structure is solved at the next step: the most
 * overloaded bonds break (a few per step, so collapse is progressive),
 * then every island without an anchor falls, tile by tile, as box
 * bodies that carry their tile picture.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-destructible-tilemap.h"
#include "lrg-destructible.h"
#include "lrg-destructible-private.h"
#include "lrg-destruction-world.h"
#include "lrg-damage-event.h"
#include "../tilemap/lrg-tilemap-layer.h"
#include "../tilemap/lrg-tileset.h"
#include "../physics/lrg-rigid-body.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-destruction-body2d-private.h"
#include <graylib.h>

#define STATE_MAGIC   (0x4c524454u)   /* "LRDT" */
#define NO_NODE       (G_MAXUINT)

typedef struct
{
	LrgRigidBody *body;
	guint         tile;     /* 1-based id with transform bits */
	gdouble       age;
} Debris;

struct _LrgDestructibleTilemap
{
	GObject                 parent_instance;

	gchar                  *id;
	LrgTilemap             *tilemap;
	LrgTilemapLayer        *layer;
	LrgDestructionMaterial *material;
	GHashTable             *presets;      /* name -> material */
	LrgDestructibleState    state;
	gint                    w;
	gint                    h;
	guint32                *original;     /* cell values of the intact picture */
	gdouble                *health;       /* per cell */
	gdouble                *max_health;
	guint                  *node_of;      /* cell -> node */
	GArray                 *cell_of;      /* node -> cell (guint) */
	LrgStressSolver        *solver;
	gboolean                dirty;
	guint                   broken;
	LrgPhysicsWorld        *physics;
	GPtrArray              *debris;       /* Debris* */
	GArray                 *cracks;       /* cell pairs of broken bonds, across rebuilds */
	LrgRigidBody          **solid;        /* per cell: the standing tile's static box */

	gdouble                 units_per_meter;
	gdouble                 depth;
	gdouble                 strength_scale;
	gdouble                 debris_lifetime;
	guint                   max_debris;
	gboolean                structural;
	gboolean                collision;
};

enum
{
	PROP_0,
	PROP_UNITS_PER_METER,
	PROP_DEPTH,
	PROP_STRENGTH_SCALE,
	PROP_DEBRIS_LIFETIME,
	PROP_MAX_DEBRIS,
	PROP_STRUCTURAL,
	PROP_COLLISION,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void lrg_destructible_tilemap_destructible_init (LrgDestructibleInterface *iface);
static void lrg_destructible_tilemap_sim_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgDestructibleTilemap, lrg_destructible_tilemap, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL,
                                                      lrg_destructible_tilemap_sim_stateful_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DESTRUCTIBLE,
                                                      lrg_destructible_tilemap_destructible_init))

/* ==========================================================================
 * Tiles and materials
 * ========================================================================== */

static LrgTileset *
tileset (LrgDestructibleTilemap *self)
{
	return lrg_tilemap_get_tileset (self->tilemap);
}

static guint
cell_tile (LrgDestructibleTilemap *self,
           gint                    x,
           gint                    y)
{
	return lrg_tilemap_layer_get_tile_id (self->layer, (guint) x, (guint) y);
}

/* tile data of the intact tile at a cell (the stage tile has its own) */
static const gchar *
tile_data (LrgDestructibleTilemap *self,
           guint                   cell,
           const gchar            *key)
{
	guint id = self->original[cell] & 0x1fffffffu;

	if (id == 0 || tileset (self) == NULL)
		return NULL;
	return lrg_tileset_get_tile_data (tileset (self), id - 1, key);
}

static gdouble
tile_double (LrgDestructibleTilemap *self,
             guint                   cell,
             const gchar            *key,
             gdouble                 fallback)
{
	const gchar *v = tile_data (self, cell, key);
	gchar       *end = NULL;
	gdouble      d;

	if (v == NULL)
		return fallback;
	d = g_ascii_strtod (v, &end);
	return end != v && isfinite (d) ? d : fallback;
}

static gboolean
tile_bool (LrgDestructibleTilemap *self,
           guint                   cell,
           const gchar            *key)
{
	const gchar *v = tile_data (self, cell, key);

	return v != NULL && (g_ascii_strcasecmp (v, "true") == 0 || g_strcmp0 (v, "1") == 0);
}

static LrgDestructionMaterial *
cell_material (LrgDestructibleTilemap *self,
               guint                   cell)
{
	const gchar            *name = tile_data (self, cell, "material");
	LrgDestructionMaterial *m;

	if (name == NULL)
		return self->material;
	m = g_hash_table_lookup (self->presets, name);
	if (m == NULL)
	{
		m = lrg_destruction_material_new_preset (name, NULL);
		if (m == NULL)
			m = g_object_ref (self->material);
		g_hash_table_insert (self->presets, g_strdup (name), m);
	}
	return m;
}

static gdouble
cell_w (LrgDestructibleTilemap *self)
{
	return lrg_tilemap_get_cell_width (self->tilemap) / self->units_per_meter;
}

static gdouble
cell_h (LrgDestructibleTilemap *self)
{
	return lrg_tilemap_get_cell_height (self->tilemap) / self->units_per_meter;
}

/* full_health:
 * A cell's hit points: its tile's `health` data, else its material's
 * health for one cell of the current size and depth. */
static gdouble
full_health (LrgDestructibleTilemap *self,
             guint                   cell)
{
	gdouble vol = cell_w (self) * cell_h (self) * self->depth;

	return MAX (tile_double (self, cell, "health", lrg_destruction_material_health_for_volume (cell_material (self, cell), vol)),
	            1e-9);
}

/* rescale_health:
 * After units or depth change: every cell keeps its share of health. */
static void
rescale_health (LrgDestructibleTilemap *self)
{
	gint i;

	for (i = 0; i < self->w * self->h; i++)
	{
		gdouble share = self->max_health[i] > 0.0 ? self->health[i] / self->max_health[i] : 0.0;

		self->max_health[i] = full_health (self, (guint) i);
		self->health[i] = share * self->max_health[i];
	}
}

/* ==========================================================================
 * Debris
 * ========================================================================== */

static void
debris_free (LrgDestructibleTilemap *self,
             Debris                 *d)
{
	if (d->body != NULL && self->physics != NULL)
		lrg_physics_world_remove_body (self->physics, d->body);
	g_clear_object (&d->body);
	g_free (d);
}

static void
clear_debris (LrgDestructibleTilemap *self)
{
	guint i;

	for (i = 0; i < self->debris->len; i++)
		debris_free (self, g_ptr_array_index (self->debris, i));
	g_ptr_array_set_size (self->debris, 0);
}

/* drop_solid:
 * Takes a standing tile's static box out of the world. */
static void
drop_solid (LrgDestructibleTilemap *self,
            guint                   cell)
{
	if (self->solid[cell] == NULL)
		return;
	if (self->physics != NULL)
		lrg_physics_world_remove_body (self->physics, self->solid[cell]);
	g_clear_object (&self->solid[cell]);
}

/* sync_solids:
 * One static box per standing tile (none without a world or with
 * collision off), so debris and players stand on the walls. */
static void
sync_solids (LrgDestructibleTilemap *self)
{
	gint x;
	gint y;

	for (y = 0; y < self->h; y++)
		for (x = 0; x < self->w; x++)
		{
			guint        cell = (guint) (y * self->w + x);
			gboolean     want = self->physics != NULL && self->collision && cell_tile (self, x, y) != 0 &&
			                    self->health[cell] > 0.0;
			GrlRectangle r;

			if (!want)
			{
				drop_solid (self, cell);
				continue;
			}
			if (self->solid[cell] != NULL)
				continue;
			lrg_tilemap_get_cell_bounds (self->tilemap, x, y, &r);
			self->solid[cell] = lrg_rigid_body_new (LRG_RIGID_BODY_STATIC);
			/* the standing boxes follow the cells: not world state */
			lrg_rigid_body_set_transient (self->solid[cell], TRUE);
			lrg_rigid_body_set_box_shape (self->solid[cell], r.width, r.height);
			lrg_rigid_body_set_position (self->solid[cell], r.x + r.width * 0.5f, r.y + r.height * 0.5f);
			lrg_rigid_body_set_friction (self->solid[cell],
			                             (gfloat) lrg_destruction_material_get_friction (cell_material (self, cell)));
			lrg_physics_world_add_body (self->physics, self->solid[cell]);
		}
}

/* spawn_debris:
 * A box body the size of the cell at its centre, carrying @tile. */
static void
spawn_debris (LrgDestructibleTilemap *self,
              gint                    x,
              gint                    y,
              guint                   tile,
              const gdouble          *velocity)
{
	GrlRectangle            r;
	Debris                 *d;
	LrgDestructionMaterial *m = cell_material (self, (guint) (y * self->w + x));

	if (self->physics == NULL || self->max_debris == 0 || tile == 0)
		return;
	lrg_tilemap_get_cell_bounds (self->tilemap, x, y, &r);
	d = g_new0 (Debris, 1);
	d->tile = tile;
	d->body = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
	/* falling tiles are this destructible's state (saved below) */
	lrg_rigid_body_set_transient (d->body, TRUE);
	/* a hair smaller than the cell, so neighbours do not start jammed */
	lrg_rigid_body_set_box_shape (d->body, r.width * 0.96f, r.height * 0.96f);
	lrg_rigid_body_set_mass (d->body, (gfloat) MAX (lrg_destruction_material_get_density (m) * cell_w (self) * cell_h (self) *
	                                                self->depth, 1e-3));
	lrg_rigid_body_set_friction (d->body, (gfloat) lrg_destruction_material_get_friction (m));
	lrg_rigid_body_set_restitution (d->body, (gfloat) lrg_destruction_material_get_restitution (m));
	lrg_rigid_body_set_position (d->body, r.x + r.width * 0.5f, r.y + r.height * 0.5f);
	if (velocity != NULL)
		lrg_rigid_body_set_velocity (d->body, (gfloat) velocity[0], (gfloat) velocity[1]);
	lrg_physics_world_add_body (self->physics, d->body);
	g_ptr_array_add (self->debris, d);
	while (self->debris->len > self->max_debris)
	{
		debris_free (self, g_ptr_array_index (self->debris, 0));
		g_ptr_array_remove_index (self->debris, 0);
	}
}

/* ==========================================================================
 * The stress graph
 * ========================================================================== */

static void
build_graph (LrgDestructibleTilemap *self)
{
	gdouble cw = cell_w (self);
	gdouble ch = cell_h (self);
	gint    x;
	gint    y;

	/* bonds already broken by overload stay broken in the new graph:
	 * remember them by their cells */
	{
		guint nb = lrg_stress_solver_get_bond_count (self->solver);
		guint b;

		if (self->cracks == NULL)
			self->cracks = g_array_new (FALSE, FALSE, sizeof (guint));
		g_array_set_size (self->cracks, 0);
		for (b = 0; b < nb; b++)
		{
			guint na;
			guint nn;

			if (!lrg_stress_solver_is_bond_broken (self->solver, b) ||
			    !lrg_stress_solver_get_bond_nodes (self->solver, b, &na, &nn) || na >= self->cell_of->len ||
			    nn >= self->cell_of->len)
				continue;
			g_array_append_val (self->cracks, g_array_index (self->cell_of, guint, na));
			g_array_append_val (self->cracks, g_array_index (self->cell_of, guint, nn));
		}
	}
	lrg_stress_solver_clear (self->solver);
	g_array_set_size (self->cell_of, 0);
	for (y = 0; y < self->h; y++)
		for (x = 0; x < self->w; x++)
		{
			guint   cell = (guint) (y * self->w + x);
			gdouble pos[3] = { (x + 0.5) * cw, (self->h - 1 - y + 0.5) * ch, 0.0 };
			gdouble mass;

			self->node_of[cell] = NO_NODE;
			if ((self->original[cell] & 0x1fffffffu) == 0)
				continue;
			mass = lrg_destruction_material_get_density (cell_material (self, cell)) * cw * ch * self->depth;
			self->node_of[cell] = lrg_stress_solver_add_node (self->solver, pos, MAX (mass, 1e-6),
			                                                  MAX (mass, 1e-6) * (cw * cw + ch * ch) / 12.0,
			                                                  y == self->h - 1 || tile_bool (self, cell, "anchor"));
			g_array_append_val (self->cell_of, cell);
		}
	/* bonds: right and down neighbours */
	for (y = 0; y < self->h; y++)
		for (x = 0; x < self->w; x++)
		{
			guint a = self->node_of[y * self->w + x];
			gint  d;

			if (a == NO_NODE)
				continue;
			for (d = 0; d < 2; d++)
			{
				gint                    nx = x + (d == 0 ? 1 : 0);
				gint                    ny = y + (d == 1 ? 1 : 0);
				guint                   b;
				gdouble                 c[3];
				gdouble                 n[3] = { d == 0 ? 1.0 : 0.0, d == 1 ? -1.0 : 0.0, 0.0 };
				gdouble                 area = (d == 0 ? ch : cw) * self->depth;
				LrgDestructionMaterial *ma;
				LrgDestructionMaterial *mb;

				if (nx >= self->w || ny >= self->h)
					continue;
				b = self->node_of[ny * self->w + nx];
				if (b == NO_NODE)
					continue;
				ma = cell_material (self, (guint) (y * self->w + x));
				mb = cell_material (self, (guint) (ny * self->w + nx));
				c[0] = (x + 0.5) * cw + (d == 0 ? 0.5 * cw : 0.0);
				c[1] = (self->h - 1 - y + 0.5) * ch - (d == 1 ? 0.5 * ch : 0.0);
				c[2] = 0.0;
				lrg_stress_solver_add_bond (self->solver, a, b, c, n, area,
				                            MIN (lrg_destruction_material_get_tensile_strength (ma),
				                                 lrg_destruction_material_get_tensile_strength (mb)),
				                            MIN (lrg_destruction_material_get_compressive_strength (ma),
				                                 lrg_destruction_material_get_compressive_strength (mb)),
				                            MIN (lrg_destruction_material_get_shear_strength (ma),
				                                 lrg_destruction_material_get_shear_strength (mb)));
			}
		}
	/* cells broken since are gone from it (a rebuild after damage) */
	for (y = 0; y < self->h * self->w; y++)
		if (self->node_of[y] != NO_NODE && self->health[y] <= 0.0)
		{
			lrg_stress_solver_remove_node (self->solver, self->node_of[y]);
			self->node_of[y] = NO_NODE;
		}
	/* ... and break them again */
	{
		guint nb = lrg_stress_solver_get_bond_count (self->solver);
		guint b;
		guint c;

		for (c = 0; self->cracks != NULL && c + 1 < self->cracks->len; c += 2)
			for (b = 0; b < nb; b++)
			{
				guint na;
				guint nn;
				guint ca = g_array_index (self->cracks, guint, c);
				guint cb = g_array_index (self->cracks, guint, c + 1);

				if (lrg_stress_solver_get_bond_nodes (self->solver, b, &na, &nn) &&
				    g_array_index (self->cell_of, guint, na) == ca && g_array_index (self->cell_of, guint, nn) == cb)
				{
					lrg_stress_solver_break_bond (self->solver, b);
					break;
				}
			}
	}
	g_object_set (self->solver, "strength-scale", self->strength_scale, NULL);
}

/* break_cell:
 * A tile is gone: the destroyed tile (or empty) is left, its node goes,
 * a debris body carries the picture. */
static void
break_cell (LrgDestructibleTilemap *self,
            guint                   cell,
            const gdouble          *velocity,
            gboolean                fell)
{
	gint  x = (gint) (cell % (guint) self->w);
	gint  y = (gint) (cell / (guint) self->w);
	guint shown = lrg_tilemap_layer_get_tile (self->layer, (guint) x, (guint) y);
	guint left = fell ? 0 : (guint) CLAMP (tile_double (self, cell, "destroyed_tile", 0.0), 0.0, (gdouble) 0x1fffffff);

	self->health[cell] = 0.0;
	drop_solid (self, cell);
	if (self->node_of[cell] != NO_NODE)
		lrg_stress_solver_remove_node (self->solver, self->node_of[cell]);
	self->node_of[cell] = NO_NODE;
	lrg_tilemap_layer_set_tile (self->layer, (guint) x, (guint) y, left);
	spawn_debris (self, x, y, shown, velocity);
	self->broken++;
	self->dirty = TRUE;
	self->state = LRG_DESTRUCTIBLE_STATE_DAMAGED;
}

/* hurt:
 * Takes @amount from a cell: stage swap at half health, break at zero. */
static gboolean
hurt (LrgDestructibleTilemap *self,
      guint                   cell,
      gdouble                 amount,
      const gdouble          *velocity)
{
	gint   x = (gint) (cell % (guint) self->w);
	gint   y = (gint) (cell / (guint) self->w);
	gdouble stage;

	if (amount <= 0.0 || self->health[cell] <= 0.0 || cell_tile (self, x, y) == 0 ||
	    tile_bool (self, cell, "indestructible"))
		return FALSE;
	self->health[cell] = MAX (self->health[cell] - amount, 0.0);
	self->state = LRG_DESTRUCTIBLE_STATE_DAMAGED;
	if (self->health[cell] <= 0.0)
	{
		break_cell (self, cell, velocity, FALSE);
		return TRUE;
	}
	stage = CLAMP (tile_double (self, cell, "damaged_tile", 0.0), 0.0, (gdouble) 0x1fffffff);
	if (stage >= 1.0 && self->health[cell] <= 0.5 * self->max_health[cell])
	{
		/* keep the cell's flip bits */
		guint bits = lrg_tilemap_layer_get_tile (self->layer, (guint) x, (guint) y) & ~0x1fffffffu;

		lrg_tilemap_layer_set_tile (self->layer, (guint) x, (guint) y, (guint) stage | bits);
	}
	return FALSE;
}

/* settle:
 * One round of the structure: solve, break the most overloaded bonds,
 * drop unsupported islands. Returns TRUE while something changed. */
static gboolean
settle (LrgDestructibleTilemap *self)
{
	g_autoptr(GArray) broken = g_array_new (FALSE, FALSE, sizeof (guint));
	guint             n;
	guint             i;
	gboolean          changed = FALSE;

	if (!self->structural)
		return FALSE;
	lrg_stress_solver_solve (self->solver);
	if (lrg_stress_solver_break_overloaded (self->solver, broken) > 0)
		changed = TRUE;
	lrg_stress_solver_update_islands (self->solver);
	n = self->cell_of->len;
	for (i = 0; i < n; i++)
	{
		guint cell = g_array_index (self->cell_of, guint, i);

		if (self->node_of[cell] != i || lrg_stress_solver_is_node_removed (self->solver, i))
			continue;
		if (!lrg_stress_solver_is_island_supported (self->solver, lrg_stress_solver_get_island (self->solver, i)))
		{
			break_cell (self, cell, NULL, TRUE);
			changed = TRUE;
		}
	}
	return changed;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_destructible_tilemap_dispose (GObject *object)
{
	LrgDestructibleTilemap *self = LRG_DESTRUCTIBLE_TILEMAP (object);

	if (self->debris != NULL)
		clear_debris (self);
	if (self->solid != NULL)
	{
		gint i;

		for (i = 0; i < self->w * self->h; i++)
			drop_solid (self, (guint) i);
	}
	g_clear_object (&self->physics);
	g_clear_object (&self->layer);
	g_clear_object (&self->tilemap);
	G_OBJECT_CLASS (lrg_destructible_tilemap_parent_class)->dispose (object);
}

static void
lrg_destructible_tilemap_finalize (GObject *object)
{
	LrgDestructibleTilemap *self = LRG_DESTRUCTIBLE_TILEMAP (object);

	g_clear_pointer (&self->debris, g_ptr_array_unref);
	g_clear_pointer (&self->presets, g_hash_table_unref);
	g_clear_pointer (&self->cell_of, g_array_unref);
	g_clear_pointer (&self->cracks, g_array_unref);
	g_clear_object (&self->solver);
	g_clear_object (&self->material);
	g_free (self->original);
	g_free (self->health);
	g_free (self->max_health);
	g_free (self->node_of);
	g_free (self->solid);
	g_free (self->id);
	G_OBJECT_CLASS (lrg_destructible_tilemap_parent_class)->finalize (object);
}

static void
lrg_destructible_tilemap_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgDestructibleTilemap *self = LRG_DESTRUCTIBLE_TILEMAP (object);

	switch (prop_id)
	{
	case PROP_UNITS_PER_METER:
		g_value_set_double (value, self->units_per_meter);
		break;
	case PROP_DEPTH:
		g_value_set_double (value, self->depth);
		break;
	case PROP_STRENGTH_SCALE:
		g_value_set_double (value, self->strength_scale);
		break;
	case PROP_DEBRIS_LIFETIME:
		g_value_set_double (value, self->debris_lifetime);
		break;
	case PROP_MAX_DEBRIS:
		g_value_set_uint (value, self->max_debris);
		break;
	case PROP_STRUCTURAL:
		g_value_set_boolean (value, self->structural);
		break;
	case PROP_COLLISION:
		g_value_set_boolean (value, self->collision);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_destructible_tilemap_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgDestructibleTilemap *self = LRG_DESTRUCTIBLE_TILEMAP (object);

	switch (prop_id)
	{
	case PROP_UNITS_PER_METER:
		self->units_per_meter = g_value_get_double (value);
		break;
	case PROP_DEPTH:
		self->depth = g_value_get_double (value);
		break;
	case PROP_STRENGTH_SCALE:
		self->strength_scale = g_value_get_double (value);
		if (self->solver != NULL)
			g_object_set (self->solver, "strength-scale", self->strength_scale, NULL);
		/* weaker bonds matter once something broke; the intact picture
		 * stands as authored */
		if (self->state != LRG_DESTRUCTIBLE_STATE_INTACT)
			self->dirty = TRUE;
		return;
	case PROP_DEBRIS_LIFETIME:
		self->debris_lifetime = g_value_get_double (value);
		return;
	case PROP_MAX_DEBRIS:
		self->max_debris = g_value_get_uint (value);
		return;
	case PROP_STRUCTURAL:
		self->structural = g_value_get_boolean (value);
		if (self->state != LRG_DESTRUCTIBLE_STATE_INTACT)
			self->dirty = TRUE;
		return;
	case PROP_COLLISION:
		self->collision = g_value_get_boolean (value);
		if (self->solid != NULL)
			sync_solids (self);
		return;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	/* units and depth change health, masses and areas: a new graph; the
	 * structure itself did not change, so no check is due */
	if (self->layer != NULL)
	{
		gboolean dirty = self->dirty;

		rescale_health (self);
		build_graph (self);
		self->dirty = dirty;
	}
}

static void
lrg_destructible_tilemap_class_init (LrgDestructibleTilemapClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GParamFlags   rw = G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_destructible_tilemap_dispose;
	object_class->finalize = lrg_destructible_tilemap_finalize;
	object_class->get_property = lrg_destructible_tilemap_get_property;
	object_class->set_property = lrg_destructible_tilemap_set_property;

	/**
	 * LrgDestructibleTilemap:units-per-meter:
	 *
	 * Map units in a metre (32 for a map whose 32-pixel tiles are a
	 * metre): converts cells to the metres the stress solver and the
	 * materials work in. Changing it rebuilds the graph.
	 *
	 * Since: 0.16
	 */
	properties[PROP_UNITS_PER_METER] = g_param_spec_double ("units-per-meter", NULL, NULL, 1e-6, 1e6, 1.0, rw);
	/**
	 * LrgDestructibleTilemap:depth:
	 *
	 * The tiles' thickness in metres (into the screen): mass and bond
	 * area scale with it. Changing it rebuilds the graph.
	 *
	 * Since: 0.16
	 */
	properties[PROP_DEPTH] = g_param_spec_double ("depth", NULL, NULL, 1e-6, 1e6, 1.0, rw);
	/**
	 * LrgDestructibleTilemap:strength-scale:
	 *
	 * Multiplies every bond limit (below 1 collapses sooner).
	 *
	 * Since: 0.16
	 */
	properties[PROP_STRENGTH_SCALE] = g_param_spec_double ("strength-scale", NULL, NULL, 1e-9, 1e9, 1.0, rw);
	/**
	 * LrgDestructibleTilemap:debris-lifetime:
	 *
	 * Seconds a debris tile lives (0: until restore).
	 *
	 * Since: 0.16
	 */
	properties[PROP_DEBRIS_LIFETIME] = g_param_spec_double ("debris-lifetime", NULL, NULL, 0.0, 1e6, 10.0, rw);
	/**
	 * LrgDestructibleTilemap:max-debris:
	 *
	 * The most debris tiles at once; the oldest go first.
	 *
	 * Since: 0.16
	 */
	properties[PROP_MAX_DEBRIS] = g_param_spec_uint ("max-debris", NULL, NULL, 0, 100000, 256, rw);
	/**
	 * LrgDestructibleTilemap:structural:
	 *
	 * Whether the stress graph runs (off: only hit tiles break).
	 *
	 * Since: 0.16
	 */
	properties[PROP_STRUCTURAL] = g_param_spec_boolean ("structural", NULL, NULL, TRUE, rw);
	/**
	 * LrgDestructibleTilemap:collision:
	 *
	 * Whether standing tiles get a static box each in the physics world
	 * (so debris lands on the walls), removed as they break.
	 *
	 * Since: 0.16
	 */
	properties[PROP_COLLISION] = g_param_spec_boolean ("collision", NULL, NULL, TRUE, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_destructible_tilemap_init (LrgDestructibleTilemap *self)
{
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
	self->solver = lrg_stress_solver_new ();
	self->cell_of = g_array_new (FALSE, FALSE, sizeof (guint));
	self->debris = g_ptr_array_new ();
	self->presets = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_object_unref);
	self->units_per_meter = 1.0;
	self->depth = 1.0;
	self->strength_scale = 1.0;
	self->debris_lifetime = 10.0;
	self->max_debris = 256;
	self->structural = TRUE;
	self->collision = TRUE;
	/* y up in the graph; a step's breaks are few, so collapse shows */
	g_object_set (self->solver, "max-breaks", 4u, "iterations", 64u, NULL);
}

void
lrg_destructible_tilemap_rebuild (LrgDestructibleTilemap *self)
{
	gint x;
	gint y;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_TILEMAP (self));
	clear_debris (self);
	for (y = 0; y < self->h; y++)
		for (x = 0; x < self->w; x++)
		{
			guint cell = (guint) (y * self->w + x);

			self->original[cell] = lrg_tilemap_layer_get_tile (self->layer, (guint) x, (guint) y);
			self->max_health[cell] = full_health (self, cell);
			self->health[cell] = (self->original[cell] & 0x1fffffffu) != 0 ? self->max_health[cell] : 0.0;
		}
	self->broken = 0;
	self->state = LRG_DESTRUCTIBLE_STATE_INTACT;
	build_graph (self);
	sync_solids (self);
	/* the intact picture stands as authored: no first-step collapse of
	 * what the designer drew floating */
	self->dirty = FALSE;
}

LrgDestructibleTilemap *
lrg_destructible_tilemap_new (const gchar            *id,
                              LrgTilemap             *tilemap,
                              guint                   layer,
                              LrgDestructionMaterial *material)
{
	LrgDestructibleTilemap *self;
	LrgTilemapLayer        *l;
	gsize                   n;

	g_return_val_if_fail (id != NULL && *id != '\0', NULL);
	g_return_val_if_fail (LRG_IS_TILEMAP (tilemap), NULL);
	g_return_val_if_fail (material == NULL || LRG_IS_DESTRUCTION_MATERIAL (material), NULL);

	if (layer >= lrg_tilemap_get_layer_count (tilemap) ||
	    lrg_tilemap_get_orientation (tilemap) != LRG_TILEMAP_ORIENTATION_ORTHOGONAL)
		return NULL;
	l = lrg_tilemap_get_layer (tilemap, layer);
	if (l == NULL || lrg_tilemap_layer_get_width (l) == 0 || lrg_tilemap_layer_get_height (l) == 0)
		return NULL;
	self = g_object_new (LRG_TYPE_DESTRUCTIBLE_TILEMAP, NULL);
	self->id = g_strdup (id);
	self->tilemap = g_object_ref (tilemap);
	self->layer = g_object_ref (l);
	self->material = material != NULL ? g_object_ref (material) : lrg_destruction_material_new_preset ("stone", NULL);
	self->w = (gint) lrg_tilemap_layer_get_width (l);
	self->h = (gint) lrg_tilemap_layer_get_height (l);
	n = (gsize) self->w * self->h;
	self->original = g_new0 (guint32, n);
	self->health = g_new0 (gdouble, n);
	self->max_health = g_new0 (gdouble, n);
	self->node_of = g_new (guint, n);
	self->solid = g_new0 (LrgRigidBody *, n);
	lrg_destructible_tilemap_rebuild (self);
	return self;
}

LrgTilemap *
lrg_destructible_tilemap_get_tilemap (LrgDestructibleTilemap *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TILEMAP (self), NULL);
	return self->tilemap;
}

gdouble
lrg_destructible_tilemap_get_health (LrgDestructibleTilemap *self,
                                     gint                    x,
                                     gint                    y)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TILEMAP (self), 0.0);
	if (x < 0 || y < 0 || x >= self->w || y >= self->h)
		return 0.0;
	return self->health[y * self->w + x];
}

gboolean
lrg_destructible_tilemap_damage_tile (LrgDestructibleTilemap *self,
                                      gint                    x,
                                      gint                    y,
                                      gdouble                 amount)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TILEMAP (self), FALSE);
	if (x < 0 || y < 0 || x >= self->w || y >= self->h || !isfinite (amount))
		return FALSE;
	return hurt (self, (guint) (y * self->w + x), amount, NULL);
}

guint
lrg_destructible_tilemap_get_broken_count (LrgDestructibleTilemap *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TILEMAP (self), 0);
	return self->broken;
}

LrgStressSolver *
lrg_destructible_tilemap_get_solver (LrgDestructibleTilemap *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TILEMAP (self), NULL);
	return self->solver;
}

gboolean
lrg_destructible_tilemap_get_node_cell (LrgDestructibleTilemap *self,
                                        guint                   node,
                                        gint                   *x,
                                        gint                   *y)
{
	guint cell;

	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TILEMAP (self), FALSE);
	g_return_val_if_fail (x != NULL && y != NULL, FALSE);
	if (node >= self->cell_of->len)
		return FALSE;
	cell = g_array_index (self->cell_of, guint, node);
	*x = (gint) (cell % (guint) self->w);
	*y = (gint) (cell / (guint) self->w);
	return TRUE;
}

void
lrg_destructible_tilemap_set_physics (LrgDestructibleTilemap *self,
                                      LrgPhysicsWorld        *world)
{
	g_return_if_fail (LRG_IS_DESTRUCTIBLE_TILEMAP (self));
	g_return_if_fail (world == NULL || LRG_IS_PHYSICS_WORLD (world));
	if (world == self->physics)
		return;
	clear_debris (self);
	{
		gint i;

		for (i = 0; i < self->w * self->h; i++)
			drop_solid (self, (guint) i);
	}
	g_set_object (&self->physics, world);
	sync_solids (self);
}

guint
lrg_destructible_tilemap_get_debris_count (LrgDestructibleTilemap *self)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTIBLE_TILEMAP (self), 0);
	return self->debris->len;
}

void
lrg_destructible_tilemap_draw_debris (LrgDestructibleTilemap *self)
{
	LrgTileset *ts;
	GrlTexture *tex;
	guint       i;

	g_return_if_fail (LRG_IS_DESTRUCTIBLE_TILEMAP (self));
	ts = tileset (self);
	tex = ts != NULL ? lrg_tileset_get_texture (ts) : NULL;
	if (tex == NULL)
		return;
	for (i = 0; i < self->debris->len; i++)
	{
		Debris      *d = g_ptr_array_index (self->debris, i);
		GrlRectangle src;
		GrlRectangle dst;
		GrlVector2   origin;
		GrlColor     white = { 255, 255, 255, 255 };
		gfloat       x;
		gfloat       y;
		gfloat       cw = (gfloat) lrg_tilemap_get_cell_width (self->tilemap);
		gfloat       ch = (gfloat) lrg_tilemap_get_cell_height (self->tilemap);

		if (!lrg_tileset_get_tile_rect_to (ts, (d->tile & 0x1fffffffu) - 1, &src))
			continue;
		lrg_rigid_body_get_position (d->body, &x, &y);
		dst.x = x;
		dst.y = y;
		dst.width = cw;
		dst.height = ch;
		origin.x = cw * 0.5f;
		origin.y = ch * 0.5f;
		grl_draw_texture_pro (tex, &src, &dst, &origin, lrg_rigid_body_get_rotation (d->body) * (gfloat) (180.0 / G_PI),
		                      &white);
	}
}

/* ==========================================================================
 * LrgDestructible
 * ========================================================================== */

static const gchar *
tm_get_id (LrgDestructible *d)
{
	return LRG_DESTRUCTIBLE_TILEMAP (d)->id;
}

static LrgDestructionDimension
tm_get_dimension (LrgDestructible *d)
{
	return LRG_DESTRUCTION_DIMENSION_2D;
}

static void
tm_get_bounds (LrgDestructible *d,
               gdouble         *min,
               gdouble         *max)
{
	LrgDestructibleTilemap *self = LRG_DESTRUCTIBLE_TILEMAP (d);
	GrlRectangle            a;
	GrlRectangle            b;

	lrg_tilemap_get_cell_bounds (self->tilemap, 0, 0, &a);
	lrg_tilemap_get_cell_bounds (self->tilemap, self->w - 1, self->h - 1, &b);
	min[0] = MIN (a.x, b.x);
	min[1] = MIN (a.y, b.y);
	min[2] = -1.0;
	max[0] = MAX (a.x + a.width, b.x + b.width);
	max[1] = MAX (a.y + a.height, b.y + b.height);
	max[2] = 1.0;
}

static LrgDestructionMaterial *
tm_get_material (LrgDestructible *d)
{
	return LRG_DESTRUCTIBLE_TILEMAP (d)->material;
}

static LrgDestructibleState
tm_get_state (LrgDestructible *d)
{
	return LRG_DESTRUCTIBLE_TILEMAP (d)->state;
}

/* Every tile whose centre the event reaches takes the event's energy at
 * that centre (after its material's hardness and multipliers) as hit
 * points; broken tiles fly off with the event's impulse. Positions are
 * map units; the energy falloff is applied in map units too. */
static gboolean
tm_apply_damage (LrgDestructible       *d,
                 const LrgDamageEvent  *event,
                 LrgDamageResult       *result,
                 GError               **error)
{
	LrgDestructibleTilemap *self = LRG_DESTRUCTIBLE_TILEMAP (d);
	gint                    x;
	gint                    y;
	gint                    cx;
	gint                    cy;
	gint                    rx;
	gint                    ry;
	gfloat                  cw = (gfloat) lrg_tilemap_get_cell_width (self->tilemap);
	gfloat                  ch = (gfloat) lrg_tilemap_get_cell_height (self->tilemap);

	/* cells round the event, clamped so far-off or huge events cannot
	 * overflow (orthogonal maps: the cell is a division) */
	cx = (gint) CLAMP (floor (event->position[0] / MAX (cw, 1e-6f)), -1.0, (gdouble) self->w);
	cy = (gint) CLAMP (floor (event->position[1] / MAX (ch, 1e-6f)), -1.0, (gdouble) self->h);
	rx = (gint) CLAMP (ceil (MAX (event->radius, 0.0) / MAX (cw, 1e-6f)) + 1.0, 1.0, (gdouble) self->w + 1.0);
	ry = (gint) CLAMP (ceil (MAX (event->radius, 0.0) / MAX (ch, 1e-6f)) + 1.0, 1.0, (gdouble) self->h + 1.0);
	for (y = MAX (cy - ry, 0); y <= MIN (cy + ry, self->h - 1); y++)
		for (x = MAX (cx - rx, 0); x <= MIN (cx + rx, self->w - 1); x++)
		{
			guint        cell = (guint) (y * self->w + x);
			GrlRectangle r;
			gdouble      p[3];
			gdouble      energy;
			gdouble      eff;
			gdouble      imp[3];
			gdouble      vel[3];
			gdouble      m;

			if (self->health[cell] <= 0.0 || cell_tile (self, x, y) == 0)
				continue;
			lrg_tilemap_get_cell_bounds (self->tilemap, x, y, &r);
			p[0] = r.x + r.width * 0.5;
			p[1] = r.y + r.height * 0.5;
			p[2] = 0.0;
			energy = lrg_damage_event_energy_at (event, p);
			eff = lrg_destruction_material_effective_damage (cell_material (self, cell), event->type, energy);
			if (eff <= 0.0)
				continue;
			lrg_damage_event_impulse_at (event, p, imp);
			m = MAX (lrg_destruction_material_get_density (cell_material (self, cell)) * cell_w (self) * cell_h (self) *
			         self->depth, 1e-6);
			/* m/s into map units per second */
			vel[0] = imp[0] / m * self->units_per_meter;
			vel[1] = imp[1] / m * self->units_per_meter;
			vel[2] = 0.0;
			result->hit = TRUE;
			if (result->pieces_damaged == 0)
			{
				memcpy (result->hit_point, p, sizeof (p));
				result->hit_normal[1] = -1.0;
			}
			result->energy_absorbed += MIN (eff, self->health[cell]);
			result->pieces_damaged++;
			if (hurt (self, cell, eff, vel))
			{
				result->pieces_broken++;
				result->volume_removed += cell_w (self) * cell_h (self) * self->depth;
			}
		}
	return TRUE;
}

static void
tm_step (LrgDestructible *d,
         gdouble          dt)
{
	LrgDestructibleTilemap *self = LRG_DESTRUCTIBLE_TILEMAP (d);
	guint                   i = 0;

	/* one structural round a step while something changes */
	if (self->dirty)
		self->dirty = settle (self);
	while (i < self->debris->len)
	{
		Debris *db = g_ptr_array_index (self->debris, i);

		db->age += dt;
		if (self->debris_lifetime > 0.0 && db->age > self->debris_lifetime)
		{
			debris_free (self, db);
			g_ptr_array_remove_index (self->debris, i);
			continue;
		}
		i++;
	}
}

static void
tm_restore (LrgDestructible *d)
{
	LrgDestructibleTilemap *self = LRG_DESTRUCTIBLE_TILEMAP (d);
	gint                    x;
	gint                    y;

	for (y = 0; y < self->h; y++)
		for (x = 0; x < self->w; x++)
			lrg_tilemap_layer_set_tile (self->layer, (guint) x, (guint) y, self->original[y * self->w + x]);
	lrg_destructible_tilemap_rebuild (self);
}

static void
tm_attach (LrgDestructible     *d,
           LrgDestructionWorld *world)
{
}

static void
tm_detach (LrgDestructible     *d,
           LrgDestructionWorld *world)
{
}

/* tm_occupancy:
 * The matter of a tilemap is its standing tiles: cells of the layer that
 * hold a tile and have health left. Broken tiles are flying debris
 * bodies and are not counted. Exact for an orthogonal map: the share of
 * the box's XY rectangle covered by standing cells (Z is ignored). The
 * material is that of the cell covering most of the rectangle (the
 * first such cell in row order on ties). Cells are found by division,
 * as apply_damage does, so only orthogonal maps are answered exactly;
 * for the other orientations each cell counts by its bounding box. */
static gdouble
tm_occupancy (LrgDestructible         *d,
              const gdouble           *min,
              const gdouble           *max,
              LrgDestructionMaterial **material)
{
	LrgDestructibleTilemap *self = LRG_DESTRUCTIBLE_TILEMAP (d);
	GrlRectangle            origin;
	gdouble                 cw = (gdouble) lrg_tilemap_get_cell_width (self->tilemap);
	gdouble                 ch = (gdouble) lrg_tilemap_get_cell_height (self->tilemap);
	gdouble                 area = (max[0] - min[0]) * (max[1] - min[1]);
	gdouble                 covered = 0.0;
	gdouble                 best = 0.0;
	gint                    x0;
	gint                    x1;
	gint                    y0;
	gint                    y1;
	gint                    x;
	gint                    y;

	*material = NULL;
	if (self->w <= 0 || self->h <= 0 || !(cw > 0.0) || !(ch > 0.0) || !(area > 0.0))
		return 0.0;

	/* the cells the rectangle can reach, one more on every side for the
	 * orientations whose rows are shifted, clamped to the map */
	lrg_tilemap_get_cell_bounds (self->tilemap, 0, 0, &origin);
	x0 = (gint) CLAMP (floor ((min[0] - (gdouble) origin.x) / cw) - 1.0, 0.0, (gdouble) (self->w - 1));
	x1 = (gint) CLAMP (floor ((max[0] - (gdouble) origin.x) / cw) + 1.0, 0.0, (gdouble) (self->w - 1));
	y0 = (gint) CLAMP (floor ((min[1] - (gdouble) origin.y) / ch) - 1.0, 0.0, (gdouble) (self->h - 1));
	y1 = (gint) CLAMP (floor ((max[1] - (gdouble) origin.y) / ch) + 1.0, 0.0, (gdouble) (self->h - 1));
	for (y = y0; y <= y1; y++)
		for (x = x0; x <= x1; x++)
		{
			guint        cell = (guint) (y * self->w + x);
			GrlRectangle r;
			gdouble      sx;
			gdouble      sy;

			if (self->health[cell] <= 0.0 || cell_tile (self, x, y) == 0)
				continue;
			lrg_tilemap_get_cell_bounds (self->tilemap, x, y, &r);
			sx = MIN (max[0], (gdouble) r.x + (gdouble) r.width) - MAX (min[0], (gdouble) r.x);
			sy = MIN (max[1], (gdouble) r.y + (gdouble) r.height) - MAX (min[1], (gdouble) r.y);
			if (!(sx > 0.0) || !(sy > 0.0))
				continue;
			covered += sx * sy;
			if (sx * sy > best)
			{
				best = sx * sy;
				*material = cell_material (self, cell);
			}
		}
	return covered / area;
}

static void
lrg_destructible_tilemap_destructible_init (LrgDestructibleInterface *iface)
{
	iface->get_destructible_id = tm_get_id;
	iface->get_dimension = tm_get_dimension;
	iface->get_bounds = tm_get_bounds;
	iface->get_material = tm_get_material;
	iface->get_state = tm_get_state;
	iface->apply_damage = tm_apply_damage;
	iface->step = tm_step;
	iface->restore = tm_restore;
	iface->attach = tm_attach;
	iface->detach = tm_detach;
	iface->occupancy = tm_occupancy;
}

/* ==========================================================================
 * LrgSimStateful: changed cells (value, health), then the solver
 * ========================================================================== */

static const gchar *
tm_state_id (LrgSimStateful *s)
{
	return LRG_DESTRUCTIBLE_TILEMAP (s)->id;
}

static void
tm_save_state (LrgSimStateful *s,
               LrgStateBuffer *buf)
{
	LrgDestructibleTilemap *self = LRG_DESTRUCTIBLE_TILEMAP (s);
	guint                   n = (guint) (self->w * self->h);
	guint                   changed = 0;
	guint                   i;

	for (i = 0; i < n; i++)
		if (self->health[i] != (((self->original[i] & 0x1fffffffu) != 0) ? self->max_health[i] : 0.0) ||
		    lrg_tilemap_layer_get_tile (self->layer, i % (guint) self->w, i / (guint) self->w) != self->original[i])
			changed++;
	lrg_state_buffer_write_uint32 (buf, STATE_MAGIC);
	lrg_state_buffer_write_uint32 (buf, (guint32) self->w);
	lrg_state_buffer_write_uint32 (buf, (guint32) self->h);
	lrg_state_buffer_write_uint32 (buf, (guint32) self->state);
	lrg_state_buffer_write_uint32 (buf, self->broken);
	lrg_state_buffer_write_uint32 (buf, self->dirty ? 1u : 0u);
	lrg_state_buffer_write_uint32 (buf, changed);
	for (i = 0; i < n; i++)
	{
		guint32 v = lrg_tilemap_layer_get_tile (self->layer, i % (guint) self->w, i / (guint) self->w);

		if (self->health[i] == (((self->original[i] & 0x1fffffffu) != 0) ? self->max_health[i] : 0.0) &&
		    v == self->original[i])
			continue;
		lrg_state_buffer_write_uint32 (buf, i);
		lrg_state_buffer_write_uint32 (buf, v);
		lrg_state_buffer_write_double (buf, self->health[i]);
	}
	/* the falling tiles, then the graph */
	lrg_state_buffer_write_uint32 (buf, self->debris->len);
	for (i = 0; i < self->debris->len; i++)
	{
		Debris *d = g_ptr_array_index (self->debris, i);
		gfloat  bw = 0.0f;
		gfloat  bh = 0.0f;

		lrg_rigid_body_get_shape_bounds (d->body, &bw, &bh);
		lrg_state_buffer_write_uint32 (buf, d->tile);
		lrg_state_buffer_write_double (buf, d->age);
		lrg_state_buffer_write_float (buf, bw);
		lrg_state_buffer_write_float (buf, bh);
		lrg_body2d_write (buf, d->body);
	}
	lrg_stress_solver_save_state (self->solver, buf);
}

static gboolean
tm_load_state (LrgSimStateful  *s,
               LrgStateBuffer  *buf,
               GError         **error)
{
	LrgDestructibleTilemap *self = LRG_DESTRUCTIBLE_TILEMAP (s);
	guint                   n = (guint) (self->w * self->h);
	g_autofree guint32     *cells = NULL;
	g_autofree guint32     *values = NULL;
	g_autofree gdouble     *hp = NULL;
	g_autoptr(GArray)       debris = NULL;
	g_autoptr(GArray)       tiles = NULL;
	g_autoptr(GArray)       ages = NULL;
	guint32                 n_debris;
	guint32                 magic;
	guint32                 w;
	guint32                 h;
	guint32                 state;
	guint32                 broken;
	guint32                 dirty;
	guint32                 changed;
	guint                   i;

	magic = lrg_state_buffer_read_uint32 (buf);
	w = lrg_state_buffer_read_uint32 (buf);
	h = lrg_state_buffer_read_uint32 (buf);
	state = lrg_state_buffer_read_uint32 (buf);
	broken = lrg_state_buffer_read_uint32 (buf);
	dirty = lrg_state_buffer_read_uint32 (buf);
	changed = lrg_state_buffer_read_uint32 (buf);
	if (!lrg_state_buffer_check (buf, NULL) || magic != STATE_MAGIC || w != (guint32) self->w || h != (guint32) self->h ||
	    state > LRG_DESTRUCTIBLE_STATE_DESTROYED || dirty > 1 || changed > n)
		goto corrupt;
	cells = g_new (guint32, MAX (changed, 1u));
	values = g_new (guint32, MAX (changed, 1u));
	hp = g_new (gdouble, MAX (changed, 1u));
	for (i = 0; i < changed; i++)
	{
		cells[i] = lrg_state_buffer_read_uint32 (buf);
		values[i] = lrg_state_buffer_read_uint32 (buf);
		hp[i] = lrg_state_buffer_read_double (buf);
		if (!lrg_state_buffer_check (buf, NULL) || cells[i] >= n || (i > 0 && cells[i] <= cells[i - 1]) ||
		    !isfinite (hp[i]) || hp[i] < 0.0)
			goto corrupt;
	}
	/* the falling tiles */
	n_debris = lrg_state_buffer_read_uint32 (buf);
	if (!lrg_state_buffer_check (buf, NULL) || n_debris > 100000)
		goto corrupt;
	debris = g_array_new (FALSE, FALSE, sizeof (gfloat));
	tiles = g_array_new (FALSE, FALSE, sizeof (guint32));
	ages = g_array_new (FALSE, FALSE, sizeof (gdouble));
	for (i = 0; i < n_debris; i++)
	{
		guint32 tile = lrg_state_buffer_read_uint32 (buf);
		gdouble age = lrg_state_buffer_read_double (buf);
		gfloat  f[2 + LRG_BODY2D_FLOATS];

		f[0] = lrg_state_buffer_read_float (buf);
		f[1] = lrg_state_buffer_read_float (buf);
		if (!lrg_state_buffer_check (buf, NULL) || !isfinite (age) || !(f[0] > 0.0f) || !(f[1] > 0.0f) ||
		    !isfinite (f[0]) || !isfinite (f[1]) || !lrg_body2d_read (buf, f + 2))
			goto corrupt;
		g_array_append_val (tiles, tile);
		g_array_append_val (ages, age);
		g_array_append_vals (debris, f, 2 + LRG_BODY2D_FLOATS);
	}
	/* the solver part last: the graph is always the intact picture's,
	 * and a solver refuses a bad state without changing anything */
	if (!lrg_stress_solver_load_state (self->solver, buf, error))
		return FALSE;

	/* apply: back to the intact picture, then the saved changes */
	clear_debris (self);
	for (i = 0; i < n; i++)
	{
		lrg_tilemap_layer_set_tile (self->layer, i % (guint) self->w, i / (guint) self->w, self->original[i]);
		self->health[i] = (self->original[i] & 0x1fffffffu) != 0 ? self->max_health[i] : 0.0;
	}
	for (i = 0; i < changed; i++)
	{
		lrg_tilemap_layer_set_tile (self->layer, cells[i] % (guint) self->w, cells[i] / (guint) self->w, values[i]);
		self->health[cells[i]] = hp[i];
	}
	/* nodes follow the cells (the graph was built over the intact one) */
	for (i = 0; i < self->cell_of->len; i++)
	{
		guint cell = g_array_index (self->cell_of, guint, i);

		self->node_of[cell] = lrg_stress_solver_is_node_removed (self->solver, i) ? NO_NODE : i;
	}
	/* the falling tiles, recreated as they were (none without a world) */
	for (i = 0; self->physics != NULL && i < n_debris; i++)
	{
		const gfloat *f = &g_array_index (debris, gfloat, (gsize) i * (2 + LRG_BODY2D_FLOATS));
		Debris       *d = g_new0 (Debris, 1);

		d->tile = g_array_index (tiles, guint32, i);
		d->age = g_array_index (ages, gdouble, i);
		d->body = lrg_rigid_body_new (LRG_RIGID_BODY_DYNAMIC);
		lrg_rigid_body_set_box_shape (d->body, f[0], f[1]);
		lrg_body2d_apply (d->body, f + 2);
		lrg_physics_world_add_body (self->physics, d->body);
		g_ptr_array_add (self->debris, d);
	}
	self->state = (LrgDestructibleState) state;
	self->broken = broken;
	self->dirty = dirty != 0;
	sync_solids (self);
	return TRUE;

corrupt:
	g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT,
	                     "tilemap destruction state is invalid or truncated");
	return FALSE;
}

static void
lrg_destructible_tilemap_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = tm_state_id;
	iface->save_state = tm_save_state;
	iface->load_state = tm_load_state;
}
