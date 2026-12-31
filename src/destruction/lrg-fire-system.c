/* lrg-fire-system.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFireSystem: fire and heat spreading through the destructibles of a
 * destruction world.
 *
 * The model, in short. Space is cut into cubic cells; only cells near
 * heat exist, kept in one array sorted by a packed integer key, so every
 * pass visits them in the same order on every machine. A cell has a
 * temperature, an amount of fuel (J) found by asking the destructibles
 * what stands in its box, and a burning flag.
 *
 * Each step a cell's temperature is advanced with a backward-Euler
 * update against its six neighbours' temperatures of the step before:
 *
 *     T' = (T + dt (sum_n r_n T_n + c T_ambient + q)) / (1 + dt (sum_n r_n + c))
 *
 * r_n is the exchange rate through one face (the smaller conductivity of
 * the two cells, times a direction weight: more upward and downwind),
 * c the cooling rate towards ambient and q the heating of a burning
 * cell in K/s. The update is a weighted mean of the old temperature and
 * the cell's equilibrium, so it cannot overshoot for any dt: no
 * sub-stepping is needed. Because every cell reads only last step's
 * temperatures, the result does not depend on the order cells are
 * visited in.
 *
 * No libm transcendentals, no wall clock, no random numbers and no
 * hash-table iteration are used by the simulation: only + - * / and
 * comparisons on doubles, which are exact IEEE operations (the build
 * keeps -ffp-contract=off). Drawing code at the end of the file is not
 * simulation and uses libm freely.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <graylib.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-fire-system.h"
#include "lrg-fire-system-private.h"
#include "lrg-destructible.h"
#include "lrg-destructible-mesh.h"
#include "lrg-damage-event.h"
#include "../physics/lrg-fracture.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../lrg-log.h"
#include "../substance/lrg-made-of-private.h"

/* ==========================================================================
 * Constants
 * ========================================================================== */

/* a cell key packs three signed 21-bit cell coordinates, X highest, so
 * sorting keys sorts by X, then Y, then Z */
#define KEY_BITS        (21)
#define KEY_OFFSET      (G_GINT64_CONSTANT (1) << (KEY_BITS - 1))
#define KEY_MASK        ((G_GINT64_CONSTANT (1) << KEY_BITS) - 1)
#define KEY_NONE        (G_MININT64)

#define NO_INDEX        (G_MAXUINT32)

/* "LRFR", then a layout version: a state of another object or another
 * layout is refused */
#define STATE_MAGIC     (0x4c524652u)
#define STATE_VERSION   (1u)

/* the top 16 bits of the seed of every damage event the system queues;
 * with the instigator it tells the system's own events from foreign
 * thermal events when the world reports them back */
#define SEED_TAG        (G_GUINT64_CONSTANT (0xf17e))

/* a heat source reaches at most this many cells from its centre */
#define MAX_REACH_CELLS (32)

/* a non-flammable material makes a cell "solid" (its conductivity
 * counts) when it fills at least this share of it */
#define SOLID_FRACTION  (0.25)
/* flammable matter counts as fuel from this share of a cell on */
#define FUEL_FRACTION   (1.0e-3)
/* a cell this close to ambient (K) is cold: it can be dropped */
#define COLD_EPSILON    (1.0)

/* limits a loaded state must respect */
#define MAX_LOADED_CELLS   (1u << 24)
#define MAX_LOADED_STRINGS (1u << 20)

/* the six face neighbours: +X -X +Y -Y +Z -Z (index ^ 1 is the opposite) */
static const gint neighbour_offsets[6][3] = {
	{ 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }
};

/* ==========================================================================
 * Types
 * ========================================================================== */

/* one grid cell */
typedef struct
{
	gint64  key;
	gdouble temperature;   /* K */
	gdouble next;          /* scratch: the temperature after this step */
	gdouble fuel;          /* J left */
	gdouble fuel_max;      /* J when found (0: never held fuel) */
	gdouble burn_time;     /* s it has burnt; below 0: how far flames crept over it, -1 .. 0 */
	gdouble burned;        /* J burnt since the last damage tick */
	gdouble last_time;     /* the system time of its last step */
	gdouble step_dt;       /* scratch: the time this step advances it by */
	guint32 owner;         /* index into owners, or NO_INDEX */
	guint32 material;      /* index into materials, or NO_INDEX (air) */
	guint8  burning;
	guint8  stepped;       /* scratch: advanced by the running step */
	guint8  dead;          /* scratch: to be dropped by the running step */
} Cell;

/* what a step reports once it is over */
typedef struct
{
	gint64   key;
	guint32  owner;
	gboolean ignited;      /* else burned out */
} FireEvent;

/* what discovery found in one cell's box */
typedef struct
{
	LrgFireSystem *self;
	gdouble        flammable_volume;  /* m^3 of everything that burns */
	gdouble        best_fuel_volume;  /* the largest flammable share ... */
	gdouble        best_fuel_density; /* ... its fuel density */
	const gchar   *best_fuel_name;    /* ... its material */
	const gchar   *best_fuel_owner;   /* ... and its destructible */
	gdouble        fuel_energy;       /* J: sum of volume x fuel density */
	gdouble        best_solid_volume; /* the largest share that does not burn */
	const gchar   *best_solid_name;
} Matter;

struct _LrgFireSystem
{
	GObject              parent_instance;

	LrgDestructionWorld *world;
	gulong               applied_handler;

	/* settings (all part of the saved state) */
	gdouble              cell_size;
	gdouble              ambient;
	gdouble              wind[3];
	gdouble              wind_gain;
	gdouble              updraft;
	gdouble              air_conductivity;
	gdouble              cooling_rate;
	gdouble              air_cooling_rate;
	gdouble              heat_capacity;
	gdouble              solid_inertia;
	gdouble              max_temperature;
	gdouble              spread_threshold;
	gdouble              damage_interval;
	gdouble              damage_fraction;
	gdouble              thermal_heat;
	gdouble              explosion_heat;
	guint64              instigator;
	gboolean             heat_from_thermal;
	gboolean             heat_from_explosions;
	guint                budget;
	guint                max_cells;
	GHashTable          *overrides;     /* name -> LrgFireProfile, lookups only */

	/* simulation state */
	gdouble              time;
	gdouble              damage_timer;
	guint64              damage_counter;
	gint64               cursor;        /* the key the next budgeted step starts at */
	GArray              *cells;         /* Cell, ascending key */
	GArray              *burnt;         /* gint64 keys of burnt-out cells, ascending */
	GPtrArray           *owners;        /* destructible ids cells refer to, append-only */
	GPtrArray           *materials;     /* material names cells refer to, append-only */
	GArray              *profiles;      /* LrgFireProfile per materials entry (derived) */
	GArray              *solids;        /* MadeOfSolid per materials entry (derived) */

	/* not state */
	LrgFireFuelFunc      fuel_func;
	gpointer             fuel_data;
	GDestroyNotify       fuel_destroy;
	LrgFireAirFunc       air_func;
	gpointer             air_data;
	GDestroyNotify       air_destroy;
	GArray              *events;        /* FireEvent of the running step */
	GArray              *pending;       /* gint64 keys to create */
	gboolean             stepping;

	/* drawing */
	gdouble              anim_time;
	Texture2D            texture;
};

static void lrg_fire_system_sim_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_TYPE_WITH_CODE (LrgFireSystem, lrg_fire_system, G_TYPE_OBJECT,
                         G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL,
                                                lrg_fire_system_sim_stateful_init))

enum
{
	PROP_0,
	PROP_WORLD,
	PROP_CELL_SIZE,
	PROP_AMBIENT_TEMPERATURE,
	PROP_WIND_GAIN,
	PROP_UPDRAFT,
	PROP_AIR_CONDUCTIVITY,
	PROP_COOLING_RATE,
	PROP_AIR_COOLING_RATE,
	PROP_HEAT_CAPACITY,
	PROP_SOLID_INERTIA,
	PROP_MAX_TEMPERATURE,
	PROP_SPREAD_THRESHOLD,
	PROP_DAMAGE_INTERVAL,
	PROP_DAMAGE_FRACTION,
	PROP_THERMAL_HEAT,
	PROP_EXPLOSION_HEAT,
	PROP_INSTIGATOR,
	PROP_HEAT_FROM_THERMAL,
	PROP_HEAT_FROM_EXPLOSIONS,
	PROP_BUDGET,
	PROP_MAX_CELLS,
	N_PROPS
};

enum
{
	SIGNAL_IGNITED,
	SIGNAL_BURNED_OUT,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

/* ==========================================================================
 * Small helpers
 * ========================================================================== */

/* mix64:
 * splitmix64's finaliser: a well distributed 64-bit value from @x. Used
 * for event seeds and (in drawing) per-cell flicker offsets. */
static guint64
mix64 (guint64 x)
{
	x += G_GUINT64_CONSTANT (0x9e3779b97f4a7c15);
	x = (x ^ (x >> 30)) * G_GUINT64_CONSTANT (0xbf58476d1ce4e5b9);
	x = (x ^ (x >> 27)) * G_GUINT64_CONSTANT (0x94d049bb133111eb);
	return x ^ (x >> 31);
}

/* key_pack:
 * The key of cell (x, y, z); FALSE when a coordinate does not fit 21
 * signed bits (about a million cells from the origin). */
static gboolean
key_pack (gint64  x,
          gint64  y,
          gint64  z,
          gint64 *key)
{
	if (x < -KEY_OFFSET || x >= KEY_OFFSET || y < -KEY_OFFSET || y >= KEY_OFFSET ||
	    z < -KEY_OFFSET || z >= KEY_OFFSET)
		return FALSE;
	*key = ((x + KEY_OFFSET) << (2 * KEY_BITS)) | ((y + KEY_OFFSET) << KEY_BITS) | (z + KEY_OFFSET);
	return TRUE;
}

/* key_unpack:
 * The cell coordinates of @key. */
static void
key_unpack (gint64  key,
            gint64 *c)
{
	c[0] = ((key >> (2 * KEY_BITS)) & KEY_MASK) - KEY_OFFSET;
	c[1] = ((key >> KEY_BITS) & KEY_MASK) - KEY_OFFSET;
	c[2] = (key & KEY_MASK) - KEY_OFFSET;
}

/* key_valid:
 * Whether @key is one key_pack() can make (a loaded state is checked
 * with it). */
static gboolean
key_valid (gint64 key)
{
	return key >= 0 && (key >> (3 * KEY_BITS)) == 0;
}

/* key_center:
 * The world position of the centre of cell @key. */
static void
key_center (LrgFireSystem *self,
            gint64         key,
            gdouble       *out)
{
	gint64 c[3];
	guint  k;

	key_unpack (key, c);
	for (k = 0; k < 3; k++)
		out[k] = ((gdouble) c[k] + 0.5) * self->cell_size;
}

/* position_key:
 * The key of the cell holding world @position; FALSE when it is not
 * finite or outside the grid. floor() is exact, so the same position
 * gives the same cell everywhere. */
static gboolean
position_key (LrgFireSystem *self,
              const gdouble *position,
              gint64        *key)
{
	gint64 c[3];
	guint  k;

	for (k = 0; k < 3; k++)
	{
		gdouble v = floor (position[k] / self->cell_size);

		if (!isfinite (v) || v < (gdouble) -KEY_OFFSET || v >= (gdouble) KEY_OFFSET)
			return FALSE;
		c[k] = (gint64) v;
	}
	return key_pack (c[0], c[1], c[2], key);
}

#define cell_at(self, i) (&g_array_index ((self)->cells, Cell, (i)))

/* cell_lower_bound:
 * The index of the first cell whose key is not below @key (the array's
 * length when there is none). */
static guint
cell_lower_bound (LrgFireSystem *self,
                  gint64         key)
{
	guint lo = 0;
	guint hi = self->cells->len;

	while (lo < hi)
	{
		guint mid = lo + (hi - lo) / 2;

		if (cell_at (self, mid)->key < key)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo;
}

/* cell_find:
 * The cell with @key, or NULL. */
static Cell *
cell_find (LrgFireSystem *self,
           gint64         key)
{
	guint i = cell_lower_bound (self, key);

	return i < self->cells->len && cell_at (self, i)->key == key ? cell_at (self, i) : NULL;
}

/* keys_lower_bound:
 * The index of the first key of sorted @keys that is not below @key. */
static guint
keys_lower_bound (GArray *keys,
                  gint64  key)
{
	guint lo = 0;
	guint hi = keys->len;

	while (lo < hi)
	{
		guint mid = lo + (hi - lo) / 2;

		if (g_array_index (keys, gint64, mid) < key)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo;
}

/* is_burnt:
 * Whether the cell @key burnt out earlier. */
static gboolean
is_burnt (LrgFireSystem *self,
          gint64         key)
{
	guint i = keys_lower_bound (self->burnt, key);

	return i < self->burnt->len && g_array_index (self->burnt, gint64, i) == key;
}

/* mark_burnt:
 * Remembers that the cell @key burnt out (kept sorted, no duplicates). */
static void
mark_burnt (LrgFireSystem *self,
            gint64         key)
{
	guint i = keys_lower_bound (self->burnt, key);

	if (i < self->burnt->len && g_array_index (self->burnt, gint64, i) == key)
		return;
	g_array_insert_val (self->burnt, i, key);
}

/* intern:
 * The index of @text in the append-only string table @table, added when
 * new. The tables are short (a level's materials, the destructibles
 * that caught fire), so a linear search is enough. */
static guint32
intern (GPtrArray   *table,
        const gchar *text)
{
	guint i;

	for (i = 0; i < table->len; i++)
		if (strcmp ((const gchar *) g_ptr_array_index (table, i), text) == 0)
			return i;
	g_ptr_array_add (table, g_strdup (text));
	return table->len - 1;
}

/* resolve_profile:
 * The profile in use for material @name: the override, else the preset
 * (which is "does not burn" for unknown names). Returns whether it is
 * an override. */
static gboolean
resolve_profile (LrgFireSystem  *self,
                 const gchar    *name,
                 LrgFireProfile *out,
                 MadeOfSolid    *solid)
{
	const LrgFireProfile *over = name != NULL ? g_hash_table_lookup (self->overrides, name) : NULL;
	g_autoptr(LrgFireProfile) preset = NULL;
	g_autoptr(LrgMadeOf)      made = NULL;
	gdouble                   speed = 0.0;
	gdouble                   creep = 0.0;

	memset (solid, 0, sizeof *solid);
	if (over == NULL && (made = _lrg_made_of_new_from_name (name, &speed, &creep)) != NULL)
	{
		/* a level says what it is made of; what the game said of that material counts */
		over = g_hash_table_lookup (self->overrides, lrg_substance_get_name (lrg_made_of_get_main (made)));
		if (over == NULL)
		{
			preset = lrg_made_of_make_fire_profile (made);
			*out = *preset;
			(void) _lrg_made_of_fill_solid (made, solid);
			solid->speed = speed;
			solid->creep = creep;
			return FALSE;
		}
	}
	if (over != NULL)
	{
		*out = *over;
		return TRUE;
	}
	preset = lrg_fire_profile_new_preset (name);
	*out = *preset;
	return FALSE;
}

/* resolve_profiles:
 * Fills the per-material profile table from entry @from on. */
static void
resolve_profiles (LrgFireSystem *self,
                  guint          from)
{
	guint i;

	g_array_set_size (self->profiles, self->materials->len);
	g_array_set_size (self->solids, self->materials->len);
	for (i = from; i < self->materials->len; i++)
		resolve_profile (self, (const gchar *) g_ptr_array_index (self->materials, i),
		                 &g_array_index (self->profiles, LrgFireProfile, i), &g_array_index (self->solids, MadeOfSolid, i));
}

/* refresh_profiles:
 * Rebuilds the per-material profile table after the material table was
 * replaced or the overrides changed. */
static void
refresh_profiles (LrgFireSystem *self)
{
	resolve_profiles (self, 0);
}

/* intern_material:
 * The index of material @name, with its profile resolved. A long fire
 * finds hundreds of names of things that dry and thin: only the new one
 * is looked up. */
static guint32
intern_material (LrgFireSystem *self,
                 const gchar   *name)
{
	guint32 i = intern (self->materials, name);

	if (self->profiles->len < self->materials->len)
		resolve_profiles (self, self->profiles->len);
	return i;
}

/* cell_profile:
 * The profile of the cell's material, or NULL for air. */
static const LrgFireProfile *
cell_profile (LrgFireSystem *self,
              const Cell    *c)
{
	return c->material != NO_INDEX ? &g_array_index (self->profiles, LrgFireProfile, c->material) : NULL;
}

/* cell_solid:
 * How the matter of the cell takes heat when a level says what it is
 * made of (its "heat" is on), or NULL: then it goes by its profile. */
static const MadeOfSolid *
cell_solid (LrgFireSystem *self,
            const Cell    *c)
{
	const MadeOfSolid *solid = c->material != NO_INDEX ? &g_array_index (self->solids, MadeOfSolid, c->material) : NULL;

	return solid != NULL && solid->inertia > 0.0 ? solid : NULL;
}

/* ==========================================================================
 * Fuel discovery: what stands in a cell's box
 * ========================================================================== */

/* matter_add:
 * Adds @volume m^3 of material @name, owned by destructible @owner, to
 * what was found in a cell. */
static void
matter_add (Matter      *m,
            const gchar *name,
            const gchar *owner,
            gdouble      volume)
{
	LrgFireProfile p;
	MadeOfSolid    solid;
	guint          i;

	if (name == NULL || !(volume > 0.0))
		return;
	/* what a level says is a long name, and is looked up once */
	for (i = 0; i < m->self->profiles->len && strcmp (name, g_ptr_array_index (m->self->materials, i)) != 0; i++)
		;
	if (i < m->self->profiles->len)
		p = g_array_index (m->self->profiles, LrgFireProfile, i);
	else
		resolve_profile (m->self, name, &p, &solid);
	if (lrg_fire_profile_burns (&p))
	{
		m->flammable_volume += volume;
		m->fuel_energy += volume * p.fuel_density;
		/* strictly larger: the first of equal shares wins, and shares
		 * come in registration order */
		if (volume > m->best_fuel_volume)
		{
			m->best_fuel_volume = volume;
			m->best_fuel_density = p.fuel_density;
			m->best_fuel_name = name;
			m->best_fuel_owner = owner;
		}
	}
	else if (volume > m->best_solid_volume)
	{
		m->best_solid_volume = volume;
		m->best_solid_name = name;
	}
}

/* name_of:
 * What a material burns as: what its entity is made of when a level says
 * so and heat is on there, else its own name. */
static const gchar *
name_of (LrgDestructionMaterial *material,
         gdouble                *volume)
{
	gdouble      share = 1.0;
	const gchar *made = _lrg_made_of_burns_as (G_OBJECT (material), &share);

	if (made != NULL)
		*volume *= share;

	return made != NULL ? made : lrg_destruction_material_get_name (material);
}

/* box_overlap:
 * The volume two boxes share (0 when they do not meet). */
static gdouble
box_overlap (const gdouble *alo,
             const gdouble *ahi,
             const gdouble *blo,
             const gdouble *bhi)
{
	gdouble v = 1.0;
	guint   k;

	for (k = 0; k < 3; k++)
	{
		gdouble lo = MAX (alo[k], blo[k]);
		gdouble hi = MIN (ahi[k], bhi[k]);

		if (!(hi > lo))
			return 0.0;
		v *= hi - lo;
	}
	return v;
}

/* matter_from_mesh:
 * A fractured mesh: every chunk that is not gone (standing or fallen)
 * counts where it is now, with its own part's material, so a house of
 * timber and stone parts gives wood cells and stone cells.
 *
 * A chunk's world box is its source-frame box moved by the chunk
 * matrix, which places the chunk's centred mesh (vertices relative to
 * its centre of mass). The share of that box inside the cell is scaled
 * by how much of its box the chunk really fills (volume / box volume),
 * so a thin diagonal chunk is not counted as a solid block. */
static void
matter_from_mesh (Matter              *m,
                  LrgDestructibleMesh *mesh,
                  const gchar         *owner,
                  const gdouble       *lo,
                  const gdouble       *hi)
{
	guint n_parts = lrg_destructible_mesh_get_part_count (mesh);
	guint part;

	for (part = 0; part < n_parts; part++)
	{
		LrgDestructionMaterial *material = lrg_destructible_mesh_get_part_material (mesh, part);
		gdouble                 volume = 0.0;
		guint                   first = 0;
		guint                   count = 0;
		guint                   i;

		if (material == NULL || lrg_destructible_mesh_is_part_removed (mesh, part) ||
		    !lrg_destructible_mesh_get_part_chunks (mesh, part, &first, &count))
			continue;
		for (i = first; i < first + count; i++)
		{
			const LrgFractureChunk *chunk;
			gfloat                  mat[16];
			gfloat                  bmin[3];
			gfloat                  bmax[3];
			gfloat                  com[3];
			gdouble                 wlo[3];
			gdouble                 whi[3];
			gdouble                 box_volume;
			gdouble                 shared;
			guint                   corner;
			guint                   k;

			/* a gone chunk has no matrix */
			if (!lrg_destructible_mesh_get_chunk_matrix (mesh, i, mat))
				continue;
			chunk = lrg_destructible_mesh_get_chunk (mesh, i, NULL);
			if (chunk == NULL)
				continue;
			lrg_fracture_chunk_get_bounds (chunk, bmin, bmax);
			lrg_fracture_chunk_get_center_of_mass (chunk, com);

			/* the world box of the eight transformed corners */
			for (k = 0; k < 3; k++)
			{
				wlo[k] = G_MAXDOUBLE;
				whi[k] = -G_MAXDOUBLE;
			}
			for (corner = 0; corner < 8; corner++)
			{
				gdouble p[3];

				p[0] = (gdouble) ((corner & 1) ? bmax[0] : bmin[0]) - (gdouble) com[0];
				p[1] = (gdouble) ((corner & 2) ? bmax[1] : bmin[1]) - (gdouble) com[1];
				p[2] = (gdouble) ((corner & 4) ? bmax[2] : bmin[2]) - (gdouble) com[2];
				for (k = 0; k < 3; k++)
				{
					/* column-major: element (row k, column j) is mat[j * 4 + k] */
					gdouble w = (gdouble) mat[k] * p[0] + (gdouble) mat[4 + k] * p[1] +
					            (gdouble) mat[8 + k] * p[2] + (gdouble) mat[12 + k];

					wlo[k] = MIN (wlo[k], w);
					whi[k] = MAX (whi[k], w);
				}
			}
			shared = box_overlap (wlo, whi, lo, hi);
			if (!(shared > 0.0))
				continue;
			box_volume = (whi[0] - wlo[0]) * (whi[1] - wlo[1]) * (whi[2] - wlo[2]);
			if (box_volume > 0.0)
			{
				gdouble fill = (gdouble) lrg_fracture_chunk_get_volume (chunk) / box_volume;

				shared *= CLAMP (fill, 0.0, 1.0);
			}
			volume += shared;
		}
		{
			const gchar *name = name_of (material, &volume);

			matter_add (m, name, owner, volume);
		}
	}
}

/* matter_from_occupancy:
 * Any other destructible: what it says stands in the box
 * (lrg_destructible_get_occupancy(): solid tiles, pixels and voxels, the
 * ground under a height surface, the inside of a closed mesh) and the
 * material most of that is made of. A hole reads as air, so fire has no
 * fuel there and does not cross it as if the wall were whole. A 2D
 * destructible has no depth: the share of the box's XY rectangle it
 * covers fills the cell's whole Z range. A destructible that does not
 * implement the query is its bounds box, as before. */
static void
matter_from_occupancy (Matter          *m,
                       LrgDestructible *d,
                       const gchar     *owner,
                       const gdouble   *lo,
                       const gdouble   *hi)
{
	LrgDestructionMaterial *material = NULL;
	gdouble                 fraction = lrg_destructible_get_occupancy (d, lo, hi, &material);
	const gchar            *name;

	if (material == NULL)
		return;
	fraction *= (hi[0] - lo[0]) * (hi[1] - lo[1]) * (hi[2] - lo[2]);
	name = name_of (material, &fraction);
	matter_add (m, name, owner, fraction);
}

/* matter_from_things:
 * What a level says is made of something and is no destructible. */
static void
matter_from_things (Matter        *m,
                    const gdouble *lo,
                    const gdouble *hi)
{
	const GArray *things = _lrg_made_of_get_things (G_OBJECT (m->self->world));
	guint         i;

	for (i = 0; things != NULL && i < things->len; i++)
	{
		const MadeOfThing *thing = &g_array_index (things, MadeOfThing, i);

		matter_add (m, thing->name, thing->owner, thing->fills * box_overlap (thing->low, thing->high, lo, hi));
	}
}

/* discover:
 * Fills the material, owner and fuel of cell @c from what stands in its
 * box. The temperature and the other fields are not touched. */
static void
discover (LrgFireSystem *self,
          Cell          *c)
{
	Matter  m;
	gint64  coords[3];
	gdouble lo[3];
	gdouble hi[3];
	gdouble cell_volume = self->cell_size * self->cell_size * self->cell_size;
	guint   k;

	c->material = NO_INDEX;
	c->owner = NO_INDEX;
	c->fuel = 0.0;
	c->fuel_max = 0.0;

	key_unpack (c->key, coords);
	for (k = 0; k < 3; k++)
	{
		lo[k] = (gdouble) coords[k] * self->cell_size;
		hi[k] = (gdouble) (coords[k] + 1) * self->cell_size;
	}

	memset (&m, 0, sizeof (m));
	m.self = self;

	/* the game's own answer first */
	{
		const gchar *name = NULL;
		const gchar *owner = NULL;
		gdouble      fraction = 0.0;

		if (self->fuel_func != NULL &&
		    self->fuel_func (self, lo, hi, &name, &fraction, &owner, self->fuel_data))
		{
			if (isfinite (fraction))
				matter_add (&m, name, owner, CLAMP (fraction, 0.0, 1.0) * cell_volume);
		}
		else
		{
			/* every destructible whose bounds meet the box, in
			 * registration order */
			g_autoptr(GPtrArray) found = lrg_destruction_world_query_box (self->world, lo, hi);
			guint                i;

			for (i = 0; i < found->len; i++)
			{
				LrgDestructible *d = g_ptr_array_index (found, i);
				const gchar     *id = lrg_destructible_get_destructible_id (d);

				/* a prepared mesh is read chunk by chunk here: unlike the
				 * interface's one material for a box, that keeps every
				 * part's own material and counts fallen chunks where
				 * they lie; everything else answers for itself */
				if (LRG_IS_DESTRUCTIBLE_MESH (d) &&
				    lrg_destructible_mesh_is_prepared (LRG_DESTRUCTIBLE_MESH (d)))
					matter_from_mesh (&m, LRG_DESTRUCTIBLE_MESH (d), id, lo, hi);
				else
					matter_from_occupancy (&m, d, id, lo, hi);
			}
			matter_from_things (&m, lo, hi);
		}
	}

	if (m.flammable_volume >= FUEL_FRACTION * cell_volume && m.best_fuel_name != NULL)
	{
		/* overlapping destructibles can claim more than the cell holds */
		gdouble scale = m.flammable_volume > cell_volume ? cell_volume / m.flammable_volume : 1.0;

		c->material = intern_material (self, m.best_fuel_name);
		if (m.best_fuel_owner != NULL)
			c->owner = intern (self->owners, m.best_fuel_owner);
		c->fuel_max = m.fuel_energy * scale;
		/* what burnt out before does not burn again */
		c->fuel = is_burnt (self, c->key) ? 0.0 : c->fuel_max;
	}
	else if (m.best_solid_volume >= SOLID_FRACTION * cell_volume && m.best_solid_name != NULL)
		c->material = intern_material (self, m.best_solid_name);
}

/* cell_ensure:
 * The cell with @key, made (at ambient temperature, with its matter
 * discovered) when missing. NULL when the grid is full. The returned
 * pointer is valid until the next insertion or removal. */
static Cell *
cell_ensure (LrgFireSystem *self,
             gint64         key)
{
	guint i = cell_lower_bound (self, key);
	Cell  c;

	if (i < self->cells->len && cell_at (self, i)->key == key)
		return cell_at (self, i);
	if (self->cells->len >= self->max_cells)
		return NULL;

	memset (&c, 0, sizeof (c));
	c.key = key;
	c.temperature = self->ambient;
	c.last_time = self->time;
	discover (self, &c);
	g_array_insert_val (self->cells, i, c);
	return cell_at (self, i);
}

/* ==========================================================================
 * Heat sources
 * ========================================================================== */

/* heat_sphere:
 * Raises every cell whose centre lies within @radius of @position (and
 * the cell holding @position) to at least @peak K; with @falloff the
 * rise above ambient falls linearly to nothing at the radius. Returns
 * the number of cells heated. */
static guint
heat_sphere (LrgFireSystem *self,
             const gdouble *position,
             gdouble        radius,
             gdouble        peak,
             gboolean       falloff)
{
	gint64  centre_key;
	gint64  centre[3];
	gint64  reach;
	gint64  dx;
	gint64  dy;
	gint64  dz;
	guint   heated = 0;

	if (!position_key (self, position, &centre_key))
		return 0;
	peak = MIN (peak, self->max_temperature);
	if (!(peak > self->ambient))
		return 0;
	key_unpack (centre_key, centre);
	reach = (gint64) MIN (ceil (radius / self->cell_size), (gdouble) MAX_REACH_CELLS);

	for (dx = -reach; dx <= reach; dx++)
	for (dy = -reach; dy <= reach; dy++)
	for (dz = -reach; dz <= reach; dz++)
	{
		gint64   key;
		gdouble  centre_pos[3];
		gdouble  d2;
		gdouble  target = peak;
		gboolean home = dx == 0 && dy == 0 && dz == 0;
		Cell    *c;

		if (!key_pack (centre[0] + dx, centre[1] + dy, centre[2] + dz, &key))
			continue;
		key_center (self, key, centre_pos);
		d2 = (centre_pos[0] - position[0]) * (centre_pos[0] - position[0]) +
		     (centre_pos[1] - position[1]) * (centre_pos[1] - position[1]) +
		     (centre_pos[2] - position[2]) * (centre_pos[2] - position[2]);
		if (!home && d2 > radius * radius)
			continue;
		if (falloff && !home)
		{
			/* sqrt is an exact IEEE operation: deterministic */
			gdouble f = 1.0 - sqrt (d2) / radius;

			target = self->ambient + (peak - self->ambient) * CLAMP (f, 0.0, 1.0);
		}
		/* no cell for a rise too small to matter */
		if (!(target > self->ambient + COLD_EPSILON))
			continue;
		c = cell_ensure (self, key);
		if (c == NULL)
			continue;
		if (target > c->temperature)
			c->temperature = target;
		heated++;
	}
	return heated;
}

/* on_event_applied:
 * The world delivered an event: thermal events and explosions are heat
 * sources. The system's own damage events come back here too and are
 * skipped, or a fire would feed itself. */
static void
on_event_applied (LrgDestructionWorld  *world,
                  const LrgDamageEvent *event,
                  guint                 changed,
                  gpointer              user_data)
{
	LrgFireSystem *self = LRG_FIRE_SYSTEM (user_data);
	gdouble        gain;

	if (event->type == LRG_DAMAGE_TYPE_THERMAL)
	{
		if ((event->seed >> 48) == SEED_TAG && event->instigator == self->instigator)
			return;
		if (!self->heat_from_thermal)
			return;
		gain = self->thermal_heat;
	}
	else if (event->kind == LRG_DAMAGE_KIND_EXPLOSION || event->type == LRG_DAMAGE_TYPE_BLAST)
	{
		if (!self->heat_from_explosions)
			return;
		gain = self->explosion_heat;
	}
	else
		return;

	if (!(event->energy > 0.0) || !(gain > 0.0))
		return;
	heat_sphere (self, event->position, event->radius, self->ambient + event->energy * gain, TRUE);
}

/* ==========================================================================
 * The step
 * ========================================================================== */

/* cell_conductivity:
 * How fast heat moves through the cell: its material's, or the air's. */
static gdouble
cell_conductivity (LrgFireSystem *self,
                   const Cell    *c)
{
	const LrgFireProfile *p = cell_profile (self, c);

	return p != NULL ? p->conductivity : self->air_conductivity;
}

/* smoulder_limit:
 * A burning cell cooled below this goes out: half-way between ambient
 * and the ignition temperature. */
static gdouble
smoulder_limit (LrgFireSystem        *self,
                const LrgFireProfile *p)
{
	return self->ambient + 0.5 * (p->ignition_temperature - self->ambient);
}

/* Flames and hot gas, of what a level says is made of something: heat goes over by
 * W/(m2 K) of the air that streams along (as in the tests of ASTM E1321) and by the glow
 * of flames that one can see through (a guess, by the 25 to 35 kW/m2 measured in flames
 * that stand against a wall). */
#define STREAMS   (15.0)
#define GLOWS     (0.2 * 5.670374e-8)
#define FACE      (0.9 * 5.670374e-8)
/* what a face beside a flame gets of that, and one below it (guesses) */
#define BESIDE    (0.3)
#define BENEATH   (0.15)
/* W2/m3: what a flame gives the face before its foot, as it creeps against the air. Fitted
 * to the plywood of Quintiere and Harkleroad (NBSIR 84-2943, table 2) with the point of
 * ignition the library has; their materials have 2 to 14 (kW)2/m3. */
#define CREEPS    (6.0e6)
/* m/s: slower than this no flame creeps, it goes out: the mean of the least speed of the
 * fourteen boards, plastics and carpets of that table */
#define CREEPS_LEAST (0.32e-3)
/* W/m: the same for what is thin and warm all through; half of what de Ris (1969) has,
 * which is above what is measured on paper (a guess) */
#define CREEPS_THIN  (139.0)

/* solid_flux:
 * W/m2 that a face at @t gets, less what it loses to the room. */
static gdouble
solid_flux (LrgFireSystem *self,
            const gdouble *hot,
            const gdouble *share,
            gdouble        t)
{
	const gdouble t0 = self->ambient;
	gdouble       sum = -STREAMS * (t - t0) - FACE * (t * t * t * t - t0 * t0 * t0 * t0);
	guint         n;

	for (n = 0; n < 6; n++)
		if (hot[n] > t)
			sum += share[n] * (STREAMS * (hot[n] - t) + GLOWS * (hot[n] * hot[n] * hot[n] * hot[n] - t * t * t * t));
	return sum;
}

/* solid_creep:
 * m/s at which flames creep over a face at @t that catches fire at @ignition (Quintiere
 * and Harkleroad 1984, V = phi / (k rho c (Tig - Ts)^2); for what is thin de Ris 1969). */
static gdouble
solid_creep (const MadeOfSolid *solid,
             gdouble            ignition,
             gdouble            t)
{
	const gdouble left = MAX (ignition - t, 1.0);

	return MAX (CREEPS / (solid->inertia * left * left), CREEPS_THIN / (solid->holds * left));
}

/* solid_burns:
 * 1/s: share of a cell that is burnt.  What is so thin that it burns out at a place before
 * the flames have crossed the cell burns as long as they need for that, and it. */
static gdouble
solid_burns (LrgFireSystem     *self,
             const MadeOfSolid *solid,
             gdouble            ignition)
{
	const gdouble v = solid->creep * solid_creep (solid, ignition, self->ambient);

	return v >= CREEPS_LEAST ? solid->burns / (1.0 + solid->burns * self->cell_size / v) : solid->burns;
}

/* advance_solid:
 * The same for matter of a level that is made of something and does not burn (yet):
 * its face gets as warm as that of a thick wall does, r^2 = 4 q^2 t / (pi k rho c), or of
 * a thin sheet, r = q t / (rho c d), whichever is more.  Flames beside it creep over it;
 * how far they are is kept in burn_time, below 0. */
static void
advance_solid (LrgFireSystem     *self,
               Cell              *c,
               gdouble            dt,
               const gdouble     *weights,
               const MadeOfSolid *solid)
{
	const LrgFireProfile *p = cell_profile (self, c);
	const gboolean        burns = p != NULL && c->fuel > 0.0 && lrg_fire_profile_burns (p);
	const gdouble         t0 = self->ambient;
	gdouble               hot[6];
	gdouble               share[6];
	gdouble               flux;
	gdouble               rise = c->temperature - t0;
	gdouble               next;
	gdouble               a;
	gdouble               b;
	gint64                coords[3];
	gboolean              flames = FALSE;
	guint                 n;

	dt *= solid->speed;
	key_unpack (c->key, coords);
	for (n = 0; n < 6; n++)
	{
		const Cell *other = NULL;
		gint64      nkey;

		hot[n] = 0.0;
		share[n] = 0.0;
		if (key_pack (coords[0] + neighbour_offsets[n][0], coords[1] + neighbour_offsets[n][1],
		              coords[2] + neighbour_offsets[n][2], &nkey))
			other = cell_find (self, nkey);
		if (other == NULL)
			continue;
		flames = flames || other->burning;
		/* flames on the same thing count in how fast they creep, but for those below it,
		 * which stand before it; and two solids side by side do not shine at each other */
		if (other->burning ? (other->owner == c->owner && c->owner != NO_INDEX && n != 3) : cell_solid (self, other) != NULL)
			continue;
		hot[n] = other->temperature;
		/* what the wind and the updraft of this fire do to the heat between two cells */
		share[n] = (n == 3 ? 1.0 : n == 2 ? BENEATH : BESIDE) * weights[n ^ 1] / (n == 3 ? 1.0 + self->updraft : n == 2 ? MAX (1.0 - self->updraft, 0.1) : 1.0);
	}

	flux = solid_flux (self, hot, share, c->temperature);
	if (rise < 0.0)
		next = MIN (rise + MAX (flux, 0.0) * dt / solid->holds - 2.0 * flux * flux * dt / (G_PI * solid->inertia * MIN (rise, -1.0)), 0.0);
	else
	{
		const gdouble thick = 4.0 * flux * flux * dt / (G_PI * solid->inertia);
		const gdouble thin = rise + flux * dt / solid->holds;

		next = flux > 0.0 ? MAX (sqrt (rise * rise + thick), thin) : MIN (sqrt (MAX (rise * rise - thick, 0.0)), MAX (thin, 0.0));
		/* not beyond where it gets as much as it loses, however long the step */
		if ((flux > 0.0) != (solid_flux (self, hot, share, t0 + next) > 0.0))
		{
			a = rise;
			b = next;
			for (n = 0; n < 40; n++)
			{
				const gdouble mid = 0.5 * (a + b);

				if ((solid_flux (self, hot, share, t0 + mid) > 0.0) == (flux > 0.0))
					a = mid;
				else
					b = mid;
			}
			next = a;
		}
	}
	c->next = MIN (t0 + next, self->max_temperature);

	if (!burns || !flames || p == NULL)
		return;
	a = solid->creep * solid_creep (solid, p->ignition_temperature, c->temperature);
	/* one that went out before begins anew */
	c->burn_time = MIN (c->burn_time, 0.0);
	if (a >= CREEPS_LEAST)
		c->burn_time -= a * dt / self->cell_size;
	if (c->burn_time <= -1.0)
	{
		c->burn_time = 0.0;
		c->next = MAX (c->next, p->ignition_temperature);
	}
}

/* advance_temperature:
 * Pass 1 for one cell: its temperature after @dt from last step's
 * temperatures (see the file comment for the formula), stored in
 * c->next. */
static void
advance_temperature (LrgFireSystem *self,
                     Cell          *c,
                     gdouble        dt,
                     const gdouble *weights)
{
	const LrgFireProfile *p = cell_profile (self, c);
	gdouble               k_self = cell_conductivity (self, c);
	gdouble               rate_sum = 0.0;
	gdouble               heat_sum = 0.0;
	gdouble               cooling;
	gdouble               q = 0.0;
	const MadeOfSolid    *solid = cell_solid (self, c);
	gint64                coords[3];
	guint                 n;

	if (solid != NULL && !c->burning)
	{
		advance_solid (self, c, dt, weights, solid);
		return;
	}
	key_unpack (c->key, coords);
	for (n = 0; n < 6; n++)
	{
		gint64      nkey;
		const Cell *other = NULL;
		gdouble     t_other = self->ambient;
		gdouble     k_other = self->air_conductivity;
		gdouble     rate;

		/* a neighbour without a cell is air at ambient temperature */
		if (key_pack (coords[0] + neighbour_offsets[n][0], coords[1] + neighbour_offsets[n][1],
		              coords[2] + neighbour_offsets[n][2], &nkey))
			other = cell_find (self, nkey);
		if (other != NULL)
		{
			t_other = other->temperature;
			k_other = cell_conductivity (self, other);
		}
		/* heat flows from the hotter cell: towards the neighbour
		 * (direction n) when this cell is hotter, from it (the
		 * opposite direction, n ^ 1) otherwise. Both cells of a pair
		 * pick the same weight, so what one loses the other gains. */
		rate = MIN (k_self, k_other) * (t_other > c->temperature ? weights[n ^ 1] : weights[n]);
		rate_sum += rate;
		heat_sum += rate * t_other;
	}

	/* air loses heat to the sky faster than matter does */
	cooling = p != NULL ? self->cooling_rate : self->air_cooling_rate;

	if (c->burning && p != NULL)
	{
		/* burning: the fuel used this step and the heating it gives.
		 * The heating is an intensity (K/s), not an amount: a thin
		 * beam in a cell burns as hot as a full block, only its fuel
		 * energy (and with it the damage it does) is smaller. */
		gdouble want = solid != NULL ? c->fuel_max * solid_burns (self, solid, p->ignition_temperature) * solid->speed * dt : c->fuel_max * p->burn_rate * p->flammability * dt;
		gdouble burn = MIN (want, c->fuel);

		if (self->air_func != NULL && burn > 0.0)
		{
			gdouble at[3];

			for (n = 0; n < 3; n++)
				at[n] = ((gdouble) coords[n] + 0.5) * self->cell_size;
			burn *= CLAMP (self->air_func (self, at, burn, c->temperature, self->air_data), 0.0, 1.0);
		}

		q = p->heat_release * p->burn_rate * p->flammability * p->fuel_density / self->heat_capacity;
		if (want > 0.0)
			q *= burn / want;
		c->fuel -= burn;
		c->burned += burn;
		c->burn_time = MAX (c->burn_time, 0.0) + dt;
	}
	else if (p != NULL)
	{
		/* matter that does not burn warms up slowly: its thermal
		 * inertia stretches the time, not the equilibrium */
		dt /= self->solid_inertia;
	}

	c->next = (c->temperature + dt * (heat_sum + cooling * self->ambient + q)) /
	          (1.0 + dt * (rate_sum + cooling));
	if (c->next > self->max_temperature)
		c->next = self->max_temperature;
}

/* compare_keys:
 * Ascending gint64. */
static gint
compare_keys (gconstpointer a,
              gconstpointer b)
{
	gint64 ka = *(const gint64 *) a;
	gint64 kb = *(const gint64 *) b;

	return ka < kb ? -1 : (ka > kb ? 1 : 0);
}

/* push_event:
 * Notes an ignition or a burn-out to report when the step is over. */
static void
push_event (LrgFireSystem *self,
            const Cell    *c,
            gboolean       ignited)
{
	FireEvent e;

	e.key = c->key;
	e.owner = c->owner;
	e.ignited = ignited;
	g_array_append_val (self->events, e);
}

/* damage_tick:
 * Every burning cell checks that its matter is still there, and every
 * cell that burnt fuel since the last tick queues one thermal event
 * carrying the damaging share of that energy. Cells are served in
 * sorted order, so the world's queue gets the events in the same order
 * everywhere. */
static void
damage_tick (LrgFireSystem *self)
{
	guint i;

	self->damage_counter++;
	for (i = 0; i < self->cells->len; i++)
	{
		Cell              *c = cell_at (self, i);
		const MadeOfSolid *solid;
		gdouble            energy;

		if (c->burning)
		{
			Cell probe = *c;

			/* its matter broke away or turned to dust: nothing left
			 * to burn here. discover() may add to the string tables
			 * but never to the cell array, so @c stays valid. */
			discover (self, &probe);
			c = cell_at (self, i);
			if (!(probe.fuel_max > 0.0))
			{
				c->fuel = 0.0;
				c->burning = FALSE;
				push_event (self, c, FALSE);
			}
		}

		solid = cell_solid (self, c);
		if (c->burned > 0.0 && c->owner != NO_INDEX && solid != NULL && solid->fuel > 0.0)
		{
			gdouble at[3];

			/* a thing that burns gets thinner */
			key_center (self, c->key, at);
			_lrg_made_of_burn (G_OBJECT (self->world), g_ptr_array_index (self->owners, c->owner), at, self->cell_size,
			                   c->burned / solid->fuel);
		}
		energy = c->burned * self->damage_fraction;
		c->burned = 0.0;
		if (energy > 0.0)
		{
			LrgDamageEvent    ev;
			g_autoptr(GError) error = NULL;

			memset (&ev, 0, sizeof (ev));
			ev.kind = LRG_DAMAGE_KIND_EXPLOSION;
			ev.type = LRG_DAMAGE_TYPE_THERMAL;
			ev.falloff = LRG_DAMAGE_FALLOFF_LINEAR;
			key_center (self, c->key, ev.position);
			/* reaches the matter of this cell and a little of its
			 * neighbours'; no push (impulse 0): heat does not shove */
			ev.radius = self->cell_size;
			ev.energy = energy;
			ev.instigator = self->instigator;
			ev.seed = (SEED_TAG << 48) |
			          (mix64 ((guint64) c->key ^ mix64 (self->damage_counter)) >> 16);
			if (!lrg_destruction_world_queue_damage (self->world, &ev, &error))
				lrg_debug (LRG_LOG_DOMAIN_DESTRUCTION, "fire: damage event refused: %s", error->message);
		}
	}
}

void
lrg_fire_system_step (LrgFireSystem *self,
                      gdouble        dt)
{
	g_autoptr(GArray) report = NULL;
	gdouble           weights[6];
	guint             n;
	guint             count;
	guint             start;
	guint             i;
	gint64            next_cursor = KEY_NONE;
	gboolean          any_dead = FALSE;

	g_return_if_fail (LRG_IS_FIRE_SYSTEM (self));
	g_return_if_fail (isfinite (dt) && dt >= 0.0);
	g_return_if_fail (!self->stepping);

	self->stepping = TRUE;
	self->time += dt;
	g_array_set_size (self->events, 0);
	g_array_set_size (self->pending, 0);

	/* the direction weights of this step: heat moves faster upward (the
	 * updraft) and downwind, slower downward and upwind */
	for (n = 0; n < 6; n++)
	{
		gdouble w = 1.0 + self->updraft * (gdouble) neighbour_offsets[n][1] +
		            self->wind_gain * (self->wind[0] * (gdouble) neighbour_offsets[n][0] +
		                               self->wind[1] * (gdouble) neighbour_offsets[n][1] +
		                               self->wind[2] * (gdouble) neighbour_offsets[n][2]);

		weights[n] = CLAMP (w, 0.1, 3.0);
	}

	/* which cells this step advances: all of them, or the budget's
	 * worth starting at the cursor and wrapping round */
	n = self->cells->len;
	count = self->budget == 0 || self->budget >= n ? n : self->budget;
	start = 0;
	if (count < n)
	{
		start = cell_lower_bound (self, self->cursor);
		if (start >= n)
			start = 0;
		next_cursor = cell_at (self, (start + count) % n)->key;
	}

	/* pass 1: every stepped cell's new temperature from the old ones.
	 * A cell that waited for its turn is advanced by all the time since. */
	for (i = 0; i < count; i++)
	{
		Cell *c = cell_at (self, (start + i) % n);

		c->step_dt = self->time - c->last_time;
		if (c->step_dt < 0.0)
			c->step_dt = 0.0;
		c->last_time = self->time;
		c->stepped = TRUE;
		advance_temperature (self, c, c->step_dt, weights);
	}

	/* pass 2: commit, then ignition and burn-out */
	for (i = 0; i < count; i++)
	{
		Cell                 *c = cell_at (self, (start + i) % n);
		const LrgFireProfile *p = cell_profile (self, c);

		c->temperature = c->next;
		c->stepped = FALSE;

		if (c->burning)
		{
			if (!(c->fuel > 0.0))
			{
				/* the fuel is used up */
				c->fuel = 0.0;
				c->burning = FALSE;
				push_event (self, c, FALSE);
			}
			else if (p == NULL || c->temperature < smoulder_limit (self, p))
			{
				/* cooled out (water, a cold wind): the fuel stays */
				c->burning = FALSE;
			}
		}
		else if (p != NULL && c->fuel > 0.0 && lrg_fire_profile_burns (p) &&
		         c->temperature >= p->ignition_temperature)
		{
			c->burning = TRUE;
			push_event (self, c, TRUE);
		}
	}

	/* pass 3, with every temperature committed: spreading and dropping */
	for (i = 0; i < count; i++)
	{
		Cell    *c = cell_at (self, (start + i) % n);
		gboolean hot = c->temperature > self->ambient + self->spread_threshold;
		gboolean cold = !c->burning && c->temperature - self->ambient < COLD_EPSILON &&
		                self->ambient - c->temperature < COLD_EPSILON;
		gboolean near_heat = FALSE;
		gint64   coords[3];
		guint    k;

		if (!hot && !cold)
			continue;
		key_unpack (c->key, coords);
		for (k = 0; k < 6; k++)
		{
			const Cell *other;
			gint64      nkey;

			if (!key_pack (coords[0] + neighbour_offsets[k][0], coords[1] + neighbour_offsets[k][1],
			               coords[2] + neighbour_offsets[k][2], &nkey))
				continue;
			other = cell_find (self, nkey);
			/* a hot cell needs its neighbours to pass heat on to */
			if (hot && other == NULL)
				g_array_append_val (self->pending, nkey);
			if (other != NULL && other->temperature > self->ambient + self->spread_threshold)
				near_heat = TRUE;
		}

		/* a cold cell that does not burn is dropped, unless it holds
		 * partly burnt fuel (that must be remembered) or sits beside a
		 * hot cell (it is warming up, however slowly: dropping it
		 * would make it again at ambient every step, and stone would
		 * never get warm); one whose fuel is gone is remembered as
		 * burnt out */
		if (cold && !near_heat)
		{
			if (c->fuel_max > 0.0 && !(c->fuel > 0.0))
			{
				mark_burnt (self, c->key);
				c->dead = TRUE;
			}
			else if (c->fuel >= c->fuel_max)
				c->dead = TRUE;
			any_dead = any_dead || c->dead;
		}
	}
	self->cursor = next_cursor;

	/* drop the dead cells in one compacting pass (the order is kept) */
	if (any_dead)
	{
		guint out = 0;

		for (i = 0; i < self->cells->len; i++)
		{
			if (cell_at (self, i)->dead)
				continue;
			if (out != i)
				*cell_at (self, out) = *cell_at (self, i);
			out++;
		}
		g_array_set_size (self->cells, out);
	}

	/* make the wanted neighbours, in sorted order (a cell wanted by
	 * several neighbours is made once: cell_ensure() finds it) */
	if (self->pending->len > 0)
	{
		g_array_sort (self->pending, compare_keys);
		for (i = 0; i < self->pending->len; i++)
			cell_ensure (self, g_array_index (self->pending, gint64, i));
		g_array_set_size (self->pending, 0);
	}

	/* the damage clock; one tick a step at most (a long step still
	 * hands over all the energy burnt, in one event per cell) */
	self->damage_timer += dt;
	if (self->damage_timer >= self->damage_interval)
	{
		if (self->damage_interval > 0.0)
		{
			self->damage_timer -= self->damage_interval;
			if (self->damage_timer >= self->damage_interval)
				self->damage_timer = 0.0;
		}
		else
			self->damage_timer = 0.0;
		damage_tick (self);
	}

	/* report over a snapshot: a handler may ignite, extinguish or clear */
	report = g_array_sized_new (FALSE, FALSE, sizeof (FireEvent), self->events->len);
	g_array_append_vals (report, self->events->data, self->events->len);
	g_array_set_size (self->events, 0);
	self->stepping = FALSE;

	if (report->len > 0)
	{
		/* the owner ids as they are now: the table may grow in handlers */
		g_autoptr(GPtrArray) ids = g_ptr_array_new_with_free_func (g_free);

		for (i = 0; i < report->len; i++)
		{
			guint32 owner = g_array_index (report, FireEvent, i).owner;

			g_ptr_array_add (ids, owner != NO_INDEX ?
			                 g_strdup ((const gchar *) g_ptr_array_index (self->owners, owner)) : NULL);
		}
		g_object_ref (self);
		for (i = 0; i < report->len; i++)
		{
			const FireEvent *e = &g_array_index (report, FireEvent, i);
			gdouble          pos[3];

			key_center (self, e->key, pos);
			g_signal_emit (self, signals[e->ignited ? SIGNAL_IGNITED : SIGNAL_BURNED_OUT], 0,
			               pos[0], pos[1], pos[2], (const gchar *) g_ptr_array_index (ids, i));
		}
		g_object_unref (self);
	}
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgFireSystem *
lrg_fire_system_new (LrgDestructionWorld *world)
{
	g_return_val_if_fail (LRG_IS_DESTRUCTION_WORLD (world), NULL);
	return g_object_new (LRG_TYPE_FIRE_SYSTEM, "world", world, NULL);
}

LrgDestructionWorld *
lrg_fire_system_get_world (LrgFireSystem *self)
{
	g_return_val_if_fail (LRG_IS_FIRE_SYSTEM (self), NULL);
	return self->world;
}

gboolean
lrg_fire_system_set_profile (LrgFireSystem         *self,
                             const gchar           *material_name,
                             const LrgFireProfile  *profile,
                             GError               **error)
{
	g_return_val_if_fail (LRG_IS_FIRE_SYSTEM (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (material_name == NULL || *material_name == '\0' || !g_utf8_validate (material_name, -1, NULL))
	{
		g_set_error_literal (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
		                     "fire system: a profile needs a material name");
		return FALSE;
	}
	if (profile == NULL)
		g_hash_table_remove (self->overrides, material_name);
	else
	{
		if (!lrg_fire_profile_validate (profile, error))
			return FALSE;
		g_hash_table_replace (self->overrides, g_strdup (material_name), lrg_fire_profile_copy (profile));
	}
	refresh_profiles (self);
	return TRUE;
}

gboolean
lrg_fire_system_get_profile (LrgFireSystem  *self,
                             const gchar    *material_name,
                             LrgFireProfile *out)
{
	g_return_val_if_fail (LRG_IS_FIRE_SYSTEM (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	{
		MadeOfSolid solid;

		return resolve_profile (self, material_name, out, &solid);
	}
}

void
lrg_fire_system_set_fuel_func (LrgFireSystem   *self,
                               LrgFireFuelFunc  func,
                               gpointer         user_data,
                               GDestroyNotify   destroy)
{
	g_return_if_fail (LRG_IS_FIRE_SYSTEM (self));

	if (self->fuel_destroy != NULL)
		self->fuel_destroy (self->fuel_data);
	self->fuel_func = func;
	self->fuel_data = user_data;
	self->fuel_destroy = destroy;
}

void
lrg_fire_system_set_air_func (LrgFireSystem  *self,
                              LrgFireAirFunc  func,
                              gpointer        user_data,
                              GDestroyNotify  destroy)
{
	g_return_if_fail (LRG_IS_FIRE_SYSTEM (self));

	if (self->air_destroy != NULL)
		self->air_destroy (self->air_data);
	self->air_func = func;
	self->air_data = user_data;
	self->air_destroy = destroy;
}

void
lrg_fire_system_set_ambient_temperature (LrgFireSystem *self,
                                         gdouble        temperature)
{
	g_return_if_fail (LRG_IS_FIRE_SYSTEM (self));
	g_return_if_fail (isfinite (temperature) && temperature >= 0.0 && temperature <= 10000.0);

	if (self->ambient == temperature)
		return;
	self->ambient = temperature;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_AMBIENT_TEMPERATURE]);
}

gdouble
lrg_fire_system_get_ambient_temperature (LrgFireSystem *self)
{
	g_return_val_if_fail (LRG_IS_FIRE_SYSTEM (self), 0.0);
	return self->ambient;
}

void
lrg_fire_system_set_wind (LrgFireSystem *self,
                          const gdouble *wind)
{
	g_return_if_fail (LRG_IS_FIRE_SYSTEM (self));

	if (wind == NULL)
	{
		memset (self->wind, 0, sizeof (self->wind));
		return;
	}
	g_return_if_fail (isfinite (wind[0]) && isfinite (wind[1]) && isfinite (wind[2]));
	memcpy (self->wind, wind, sizeof (self->wind));
}

void
lrg_fire_system_get_wind (LrgFireSystem *self,
                          gdouble       *out)
{
	g_return_if_fail (LRG_IS_FIRE_SYSTEM (self));
	g_return_if_fail (out != NULL);
	memcpy (out, self->wind, sizeof (self->wind));
}

void
lrg_fire_system_set_budget (LrgFireSystem *self,
                            guint          max_cells)
{
	g_return_if_fail (LRG_IS_FIRE_SYSTEM (self));

	if (self->budget == max_cells)
		return;
	self->budget = max_cells;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_BUDGET]);
}

guint
lrg_fire_system_get_budget (LrgFireSystem *self)
{
	g_return_val_if_fail (LRG_IS_FIRE_SYSTEM (self), 0);
	return self->budget;
}

guint
lrg_fire_system_ignite (LrgFireSystem *self,
                        const gdouble *position,
                        gdouble        radius,
                        gdouble        temperature)
{
	g_return_val_if_fail (LRG_IS_FIRE_SYSTEM (self), 0);
	g_return_val_if_fail (position != NULL, 0);
	g_return_val_if_fail (!self->stepping, 0);

	if (!isfinite (radius) || radius < 0.0 || !isfinite (temperature))
		return 0;
	return heat_sphere (self, position, radius, temperature, FALSE);
}

gdouble
lrg_fire_system_add_heat (LrgFireSystem *self,
                          const gdouble *position,
                          gdouble        joules)
{
	gint64  key;
	gdouble by_kelvin;
	gdouble rise;
	Cell   *c;

	g_return_val_if_fail (LRG_IS_FIRE_SYSTEM (self), 0.0);
	g_return_val_if_fail (position != NULL, 0.0);
	g_return_val_if_fail (!self->stepping, 0.0);

	/* no cell is made for a rise too small to matter */
	by_kelvin = self->heat_capacity * self->cell_size * self->cell_size * self->cell_size;
	if (!isfinite (joules) || !(joules > 0.0) || !position_key (self, position, &key) ||
	    (cell_find (self, key) == NULL && joules < COLD_EPSILON * by_kelvin))
		return 0.0;
	c = cell_ensure (self, key);
	if (c == NULL)
		return 0.0;
	/* what is not burning and solid takes longer to warm: see lrg_fire_system_step() */
	if (!c->burning && cell_profile (self, c) != NULL)
		by_kelvin *= self->solid_inertia;
	rise = CLAMP (self->max_temperature - c->temperature, 0.0, joules / by_kelvin);
	c->temperature += rise;
	return rise * by_kelvin;
}

guint
lrg_fire_system_extinguish (LrgFireSystem *self,
                            const gdouble *position,
                            gdouble        radius,
                            gdouble        cooling)
{
	gint64 home;
	guint  out = 0;
	guint  i;

	g_return_val_if_fail (LRG_IS_FIRE_SYSTEM (self), 0);
	g_return_val_if_fail (position != NULL, 0);
	g_return_val_if_fail (!self->stepping, 0);

	if (!isfinite (radius) || radius < 0.0 || !isfinite (cooling) || cooling < 0.0)
		return 0;
	if (!position_key (self, position, &home))
		home = KEY_NONE;

	/* only cells that exist can be cooled: one pass over them */
	for (i = 0; i < self->cells->len; i++)
	{
		Cell                 *c = cell_at (self, i);
		const LrgFireProfile *p = cell_profile (self, c);
		gdouble               pos[3];
		gdouble               d2;

		key_center (self, c->key, pos);
		d2 = (pos[0] - position[0]) * (pos[0] - position[0]) +
		     (pos[1] - position[1]) * (pos[1] - position[1]) +
		     (pos[2] - position[2]) * (pos[2] - position[2]);
		if (c->key != home && d2 > radius * radius)
			continue;
		c->temperature = MAX (self->ambient, c->temperature - cooling);
		if (c->burning && (p == NULL || c->temperature < smoulder_limit (self, p)))
		{
			c->burning = FALSE;
			out++;
		}
	}
	return out;
}

guint
lrg_fire_system_get_cell_count (LrgFireSystem *self)
{
	g_return_val_if_fail (LRG_IS_FIRE_SYSTEM (self), 0);
	return self->cells->len;
}

guint
lrg_fire_system_get_burning_count (LrgFireSystem *self)
{
	guint i;
	guint n = 0;

	g_return_val_if_fail (LRG_IS_FIRE_SYSTEM (self), 0);
	for (i = 0; i < self->cells->len; i++)
		n += cell_at (self, i)->burning ? 1 : 0;
	return n;
}

guint
lrg_fire_system_get_burnt_count (LrgFireSystem *self)
{
	g_return_val_if_fail (LRG_IS_FIRE_SYSTEM (self), 0);
	return self->burnt->len;
}

void
lrg_fire_system_foreach_cell (LrgFireSystem   *self,
                              LrgFireCellFunc  func,
                              gpointer         user_data)
{
	guint i;

	g_return_if_fail (LRG_IS_FIRE_SYSTEM (self));
	g_return_if_fail (func != NULL);

	for (i = 0; i < self->cells->len; i++)
	{
		const Cell *c = cell_at (self, i);
		gdouble     pos[3];

		key_center (self, c->key, pos);
		func (pos, c->temperature, c->fuel_max > 0.0 ? c->fuel / c->fuel_max : 0.0, c->burning, user_data);
	}
}

void
_lrg_fire_system_foreach_burning (LrgFireSystem      *self,
                                  LrgFireBurningFunc  func,
                                  gpointer            user_data)
{
	guint i;

	for (i = 0; i < self->cells->len; i++)
	{
		const Cell *c = cell_at (self, i);
		gdouble     pos[3];

		if (!c->burning)
			continue;
		key_center (self, c->key, pos);
		func (pos, c->material != NO_INDEX ? g_ptr_array_index (self->materials, c->material) : NULL, c->fuel_max > 0.0 ? c->fuel / c->fuel_max : 0.0, user_data);
	}
}

gdouble
lrg_fire_system_sample_temperature (LrgFireSystem *self,
                                    const gdouble *position)
{
	gint64      key;
	const Cell *c;

	g_return_val_if_fail (LRG_IS_FIRE_SYSTEM (self), 0.0);
	g_return_val_if_fail (position != NULL, 0.0);

	if (!position_key (self, position, &key))
		return self->ambient;
	c = cell_find (self, key);
	return c != NULL ? c->temperature : self->ambient;
}

guint
lrg_fire_system_get_hottest (LrgFireSystem *self,
                             guint          max,
                             gdouble       *positions,
                             gdouble       *temperatures)
{
	g_autofree guint *best = NULL;
	guint             found = 0;
	guint             i;
	guint             j;

	g_return_val_if_fail (LRG_IS_FIRE_SYSTEM (self), 0);

	if (max == 0)
		return 0;
	/* an insertion sort into the @max best: strictly hotter moves ahead,
	 * so equal cells stay in sorted cell order */
	best = g_new (guint, max);
	for (i = 0; i < self->cells->len; i++)
	{
		const Cell *c = cell_at (self, i);

		if (!c->burning)
			continue;
		for (j = found; j > 0 && cell_at (self, best[j - 1])->temperature < c->temperature; j--)
			if (j < max)
				best[j] = best[j - 1];
		if (j < max)
		{
			best[j] = i;
			if (found < max)
				found++;
		}
	}
	for (i = 0; i < found; i++)
	{
		const Cell *c = cell_at (self, best[i]);

		if (positions != NULL)
			key_center (self, c->key, positions + 3 * i);
		if (temperatures != NULL)
			temperatures[i] = c->temperature;
	}
	return found;
}

void
lrg_fire_system_clear (LrgFireSystem *self)
{
	g_return_if_fail (LRG_IS_FIRE_SYSTEM (self));
	g_return_if_fail (!self->stepping);

	g_array_set_size (self->cells, 0);
	g_array_set_size (self->burnt, 0);
	g_ptr_array_set_size (self->owners, 0);
	g_ptr_array_set_size (self->materials, 0);
	g_array_set_size (self->profiles, 0);
	self->time = 0.0;
	self->damage_timer = 0.0;
	self->damage_counter = 0;
	self->cursor = KEY_NONE;
}

/* ==========================================================================
 * LrgSimStateful
 * ========================================================================== */

static const gchar *
fire_get_state_id (LrgSimStateful *stateful)
{
	return "fire-system";
}

/* compare_names:
 * strcmp order of two strings in a GPtrArray. */
static gint
compare_names (gconstpointer a,
               gconstpointer b)
{
	return strcmp (*(const gchar *const *) a, *(const gchar *const *) b);
}

/* write_profile / read_profile:
 * A profile's fields in declaration order. */
static void
write_profile (LrgStateBuffer       *buffer,
               const LrgFireProfile *p)
{
	lrg_state_buffer_write_double (buffer, p->flammability);
	lrg_state_buffer_write_double (buffer, p->ignition_temperature);
	lrg_state_buffer_write_double (buffer, p->fuel_density);
	lrg_state_buffer_write_double (buffer, p->burn_rate);
	lrg_state_buffer_write_double (buffer, p->heat_release);
	lrg_state_buffer_write_double (buffer, p->conductivity);
	lrg_state_buffer_write_uint32 (buffer, ((guint32) p->flame_color[0] << 24) | ((guint32) p->flame_color[1] << 16) |
	                                       ((guint32) p->flame_color[2] << 8) | (guint32) p->flame_color[3]);
	lrg_state_buffer_write_uint32 (buffer, ((guint32) p->smoke_color[0] << 24) | ((guint32) p->smoke_color[1] << 16) |
	                                       ((guint32) p->smoke_color[2] << 8) | (guint32) p->smoke_color[3]);
}

static void
read_profile (LrgStateBuffer *buffer,
              LrgFireProfile *p)
{
	guint32 flame;
	guint32 smoke;

	memset (p, 0, sizeof (*p));
	p->flammability = lrg_state_buffer_read_double (buffer);
	p->ignition_temperature = lrg_state_buffer_read_double (buffer);
	p->fuel_density = lrg_state_buffer_read_double (buffer);
	p->burn_rate = lrg_state_buffer_read_double (buffer);
	p->heat_release = lrg_state_buffer_read_double (buffer);
	p->conductivity = lrg_state_buffer_read_double (buffer);
	flame = lrg_state_buffer_read_uint32 (buffer);
	smoke = lrg_state_buffer_read_uint32 (buffer);
	p->flame_color[0] = (guint8) (flame >> 24); p->flame_color[1] = (guint8) (flame >> 16);
	p->flame_color[2] = (guint8) (flame >> 8);  p->flame_color[3] = (guint8) flame;
	p->smoke_color[0] = (guint8) (smoke >> 24); p->smoke_color[1] = (guint8) (smoke >> 16);
	p->smoke_color[2] = (guint8) (smoke >> 8);  p->smoke_color[3] = (guint8) smoke;
}

/* the doubles among the settings, in the order they are saved; one table
 * so the writer, the reader and the checks cannot disagree */
typedef struct
{
	goffset offset;
	gdouble min;
	gdouble max;
} SettingField;

#define FIELD(member, lo, hi) { G_STRUCT_OFFSET (LrgFireSystem, member), (lo), (hi) }
static const SettingField setting_fields[] = {
	FIELD (cell_size, 0.01, 1000.0),
	FIELD (ambient, 0.0, 10000.0),
	FIELD (wind[0], -1.0e6, 1.0e6),
	FIELD (wind[1], -1.0e6, 1.0e6),
	FIELD (wind[2], -1.0e6, 1.0e6),
	FIELD (wind_gain, 0.0, 100.0),
	FIELD (updraft, 0.0, 1.0),
	FIELD (air_conductivity, 0.0, 1000.0),
	FIELD (cooling_rate, 0.0, 1000.0),
	FIELD (air_cooling_rate, 0.0, 1000.0),
	FIELD (heat_capacity, 1.0e-3, 1.0e12),
	FIELD (solid_inertia, 1.0, 1.0e6),
	FIELD (max_temperature, 0.0, 100000.0),
	FIELD (spread_threshold, 1.0, 100000.0),
	FIELD (damage_interval, 0.0, 1.0e6),
	FIELD (damage_fraction, 0.0, 1.0e6),
	FIELD (thermal_heat, 0.0, 1.0e6),
	FIELD (explosion_heat, 0.0, 1.0e6),
};
#undef FIELD

static void
fire_save_state (LrgSimStateful *stateful,
                 LrgStateBuffer *buffer)
{
	LrgFireSystem        *self = LRG_FIRE_SYSTEM (stateful);
	g_autoptr(GPtrArray)  names = g_ptr_array_new ();
	GHashTableIter        iter;
	gpointer              key;
	guint                 i;

	lrg_state_buffer_write_uint32 (buffer, STATE_MAGIC);
	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);

	/* settings */
	for (i = 0; i < G_N_ELEMENTS (setting_fields); i++)
		lrg_state_buffer_write_double (buffer, G_STRUCT_MEMBER (gdouble, self, setting_fields[i].offset));
	lrg_state_buffer_write_uint64 (buffer, self->instigator);
	lrg_state_buffer_write_boolean (buffer, self->heat_from_thermal);
	lrg_state_buffer_write_boolean (buffer, self->heat_from_explosions);
	lrg_state_buffer_write_uint32 (buffer, self->budget);
	lrg_state_buffer_write_uint32 (buffer, self->max_cells);

	/* the profile overrides, by name: a hash table has no order of its
	 * own, so its keys are sorted first */
	g_hash_table_iter_init (&iter, self->overrides);
	while (g_hash_table_iter_next (&iter, &key, NULL))
		g_ptr_array_add (names, key);
	g_ptr_array_sort (names, compare_names);
	lrg_state_buffer_write_uint32 (buffer, names->len);
	for (i = 0; i < names->len; i++)
	{
		const gchar *name = g_ptr_array_index (names, i);

		lrg_state_buffer_write_string (buffer, name);
		write_profile (buffer, g_hash_table_lookup (self->overrides, name));
	}

	/* clocks */
	lrg_state_buffer_write_double (buffer, self->time);
	lrg_state_buffer_write_double (buffer, self->damage_timer);
	lrg_state_buffer_write_uint64 (buffer, self->damage_counter);
	lrg_state_buffer_write_int64 (buffer, self->cursor);

	/* the string tables cells index */
	lrg_state_buffer_write_uint32 (buffer, self->owners->len);
	for (i = 0; i < self->owners->len; i++)
		lrg_state_buffer_write_string (buffer, g_ptr_array_index (self->owners, i));
	lrg_state_buffer_write_uint32 (buffer, self->materials->len);
	for (i = 0; i < self->materials->len; i++)
		lrg_state_buffer_write_string (buffer, g_ptr_array_index (self->materials, i));

	/* cells, field by field (never the struct: it has padding and
	 * scratch members) */
	lrg_state_buffer_write_uint32 (buffer, self->cells->len);
	for (i = 0; i < self->cells->len; i++)
	{
		const Cell *c = cell_at (self, i);

		lrg_state_buffer_write_int64 (buffer, c->key);
		lrg_state_buffer_write_double (buffer, c->temperature);
		lrg_state_buffer_write_double (buffer, c->fuel);
		lrg_state_buffer_write_double (buffer, c->fuel_max);
		lrg_state_buffer_write_double (buffer, c->burn_time);
		lrg_state_buffer_write_double (buffer, c->burned);
		lrg_state_buffer_write_double (buffer, c->last_time);
		lrg_state_buffer_write_uint32 (buffer, c->owner);
		lrg_state_buffer_write_uint32 (buffer, c->material);
		lrg_state_buffer_write_boolean (buffer, c->burning);
	}

	/* what burnt out */
	lrg_state_buffer_write_uint32 (buffer, self->burnt->len);
	for (i = 0; i < self->burnt->len; i++)
		lrg_state_buffer_write_int64 (buffer, g_array_index (self->burnt, gint64, i));
}

/* fail_state:
 * Sets the "inconsistent state" error; always returns FALSE. */
static gboolean
fail_state (GError      **error,
            const gchar  *what)
{
	g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "fire system state: %s", what);
	return FALSE;
}

/* read_strings:
 * A counted table of UTF-8 strings into a new array; NULL on failure. */
static GPtrArray *
read_strings (LrgStateBuffer  *buffer,
              GError         **error)
{
	g_autoptr(GPtrArray) table = g_ptr_array_new_with_free_func (g_free);
	guint32              n = lrg_state_buffer_read_uint32 (buffer);
	guint                i;

	if (!lrg_state_buffer_check (buffer, error))
		return NULL;
	if (n > MAX_LOADED_STRINGS || n > lrg_state_buffer_get_remaining (buffer))
	{
		fail_state (error, "impossible string count");
		return NULL;
	}
	for (i = 0; i < n; i++)
	{
		gchar *s = lrg_state_buffer_read_string (buffer);

		if (!lrg_state_buffer_check (buffer, error))
		{
			g_free (s);
			return NULL;
		}
		if (s == NULL || *s == '\0' || !g_utf8_validate (s, -1, NULL))
		{
			g_free (s);
			fail_state (error, "a name is empty or not UTF-8");
			return NULL;
		}
		g_ptr_array_add (table, s);
	}
	return g_steal_pointer (&table);
}

static gboolean
fire_load_state (LrgSimStateful  *stateful,
                 LrgStateBuffer  *buffer,
                 GError         **error)
{
	LrgFireSystem          *self = LRG_FIRE_SYSTEM (stateful);
	g_autoptr(GHashTable)   overrides = NULL;
	g_autoptr(GPtrArray)    owners = NULL;
	g_autoptr(GPtrArray)    materials = NULL;
	g_autoptr(GArray)       cells = NULL;
	g_autoptr(GArray)       burnt = NULL;
	gdouble                 settings[G_N_ELEMENTS (setting_fields)];
	guint64                 instigator;
	gboolean                from_thermal;
	gboolean                from_explosions;
	guint32                 budget;
	guint32                 max_cells;
	gdouble                 time;
	gdouble                 damage_timer;
	guint64                 damage_counter;
	gint64                  cursor;
	guint32                 n;
	guint                   i;

	/* everything is read into locals and checked; the object is only
	 * touched after the last check, so a bad state changes nothing */
	if (lrg_state_buffer_read_uint32 (buffer) != STATE_MAGIC ||
	    lrg_state_buffer_read_uint32 (buffer) != STATE_VERSION)
	{
		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
		return fail_state (error, "not a fire system state of this version");
	}

	/* settings */
	for (i = 0; i < G_N_ELEMENTS (setting_fields); i++)
		settings[i] = lrg_state_buffer_read_double (buffer);
	instigator = lrg_state_buffer_read_uint64 (buffer);
	from_thermal = lrg_state_buffer_read_boolean (buffer);
	from_explosions = lrg_state_buffer_read_boolean (buffer);
	budget = lrg_state_buffer_read_uint32 (buffer);
	max_cells = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS (setting_fields); i++)
	{
		if (!isfinite (settings[i]) || settings[i] < setting_fields[i].min ||
		    settings[i] > setting_fields[i].max)
			return fail_state (error, "a setting is out of range");
	}
	if (max_cells == 0)
		return fail_state (error, "a setting is out of range");

	/* profile overrides: names strictly ascending (so no duplicates) */
	overrides = g_hash_table_new_full (g_str_hash, g_str_equal, g_free,
	                                   (GDestroyNotify) lrg_fire_profile_free);
	n = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (n > MAX_LOADED_STRINGS || n > lrg_state_buffer_get_remaining (buffer))
		return fail_state (error, "impossible profile count");
	{
		g_autofree gchar *previous = NULL;

		for (i = 0; i < n; i++)
		{
			g_autofree gchar *name = lrg_state_buffer_read_string (buffer);
			LrgFireProfile    p;

			read_profile (buffer, &p);
			if (!lrg_state_buffer_check (buffer, error))
				return FALSE;
			if (name == NULL || *name == '\0' || !g_utf8_validate (name, -1, NULL) ||
			    (previous != NULL && strcmp (previous, name) >= 0) ||
			    !lrg_fire_profile_validate (&p, NULL))
				return fail_state (error, "inconsistent profile record");
			g_free (previous);
			previous = g_strdup (name);
			g_hash_table_insert (overrides, g_steal_pointer (&name), lrg_fire_profile_copy (&p));
		}
	}

	/* clocks */
	time = lrg_state_buffer_read_double (buffer);
	damage_timer = lrg_state_buffer_read_double (buffer);
	damage_counter = lrg_state_buffer_read_uint64 (buffer);
	cursor = lrg_state_buffer_read_int64 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!isfinite (time) || time < 0.0 || !isfinite (damage_timer) || damage_timer < 0.0 ||
	    (cursor != KEY_NONE && !key_valid (cursor)))
		return fail_state (error, "inconsistent clocks");

	/* string tables */
	owners = read_strings (buffer, error);
	if (owners == NULL)
		return FALSE;
	materials = read_strings (buffer, error);
	if (materials == NULL)
		return FALSE;

	/* cells: keys strictly ascending, indices inside the tables, sane
	 * numbers */
	n = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (n > MAX_LOADED_CELLS || n > max_cells || n > lrg_state_buffer_get_remaining (buffer))
		return fail_state (error, "impossible cell count");
	cells = g_array_sized_new (FALSE, TRUE, sizeof (Cell), n);
	for (i = 0; i < n; i++)
	{
		Cell c;

		memset (&c, 0, sizeof (c));
		c.key = lrg_state_buffer_read_int64 (buffer);
		c.temperature = lrg_state_buffer_read_double (buffer);
		c.fuel = lrg_state_buffer_read_double (buffer);
		c.fuel_max = lrg_state_buffer_read_double (buffer);
		c.burn_time = lrg_state_buffer_read_double (buffer);
		c.burned = lrg_state_buffer_read_double (buffer);
		c.last_time = lrg_state_buffer_read_double (buffer);
		c.owner = lrg_state_buffer_read_uint32 (buffer);
		c.material = lrg_state_buffer_read_uint32 (buffer);
		c.burning = lrg_state_buffer_read_boolean (buffer) ? 1 : 0;
		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
		if (!key_valid (c.key) || (i > 0 && c.key <= g_array_index (cells, Cell, i - 1).key) ||
		    !isfinite (c.temperature) || c.temperature < 0.0 ||
		    !isfinite (c.fuel) || c.fuel < 0.0 || !isfinite (c.fuel_max) || c.fuel > c.fuel_max ||
		    !isfinite (c.burn_time) || c.burn_time < -1.0 || !isfinite (c.burned) || c.burned < 0.0 ||
		    !isfinite (c.last_time) || c.last_time < 0.0 || c.last_time > time ||
		    (c.owner != NO_INDEX && c.owner >= owners->len) ||
		    (c.material != NO_INDEX && c.material >= materials->len) ||
		    (c.burning && c.material == NO_INDEX))
			return fail_state (error, "inconsistent cell record");
		g_array_append_val (cells, c);
	}

	/* burnt keys: strictly ascending */
	n = lrg_state_buffer_read_uint32 (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (n > MAX_LOADED_CELLS || n > lrg_state_buffer_get_remaining (buffer))
		return fail_state (error, "impossible burnt count");
	burnt = g_array_sized_new (FALSE, FALSE, sizeof (gint64), n);
	for (i = 0; i < n; i++)
	{
		gint64 key = lrg_state_buffer_read_int64 (buffer);

		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
		if (!key_valid (key) || (i > 0 && key <= g_array_index (burnt, gint64, i - 1)))
			return fail_state (error, "inconsistent burnt record");
		g_array_append_val (burnt, key);
	}

	/* all good: take it over */
	for (i = 0; i < G_N_ELEMENTS (setting_fields); i++)
		G_STRUCT_MEMBER (gdouble, self, setting_fields[i].offset) = settings[i];
	self->instigator = instigator;
	self->heat_from_thermal = from_thermal;
	self->heat_from_explosions = from_explosions;
	self->budget = budget;
	self->max_cells = max_cells;
	self->time = time;
	self->damage_timer = damage_timer;
	self->damage_counter = damage_counter;
	self->cursor = cursor;
	g_hash_table_unref (self->overrides);
	self->overrides = g_steal_pointer (&overrides);
	g_ptr_array_unref (self->owners);
	self->owners = g_steal_pointer (&owners);
	g_ptr_array_unref (self->materials);
	self->materials = g_steal_pointer (&materials);
	g_array_unref (self->cells);
	self->cells = g_steal_pointer (&cells);
	g_array_unref (self->burnt);
	self->burnt = g_steal_pointer (&burnt);
	refresh_profiles (self);
	return TRUE;
}

static void
lrg_fire_system_sim_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = fire_get_state_id;
	iface->save_state = fire_save_state;
	iface->load_state = fire_load_state;
}

/* ==========================================================================
 * Drawing (not simulation: libm and the render clock are fine here)
 * ========================================================================== */

/* unit_hash:
 * A number in [0, 1) from a cell key and a salt: the same cell always
 * flickers the same way. */
static gfloat
unit_hash (gint64  key,
           guint64 salt)
{
	return (gfloat) (mix64 ((guint64) key ^ (salt * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15))) >> 40) /
	       (gfloat) (1 << 24);
}

/* one camera-facing quad to draw */
typedef struct
{
	gfloat  pos[3];
	gfloat  size;
	guint8  rgba[4];
	gfloat  distance2;  /* to the camera, for sorting smoke */
} Puff;

/* compare_far_first:
 * Farther puffs first. */
static gint
compare_far_first (gconstpointer a,
                   gconstpointer b)
{
	gfloat da = ((const Puff *) a)->distance2;
	gfloat db = ((const Puff *) b)->distance2;

	return da > db ? -1 : (da < db ? 1 : 0);
}

/* emit_puffs:
 * Draws @puffs as textured quads spanned by the camera's right and up
 * vectors. */
static void
emit_puffs (LrgFireSystem *self,
            GArray        *puffs,
            const gfloat  *right,
            const gfloat  *up)
{
	guint i;

	if (puffs->len == 0)
		return;
	rlSetTexture (self->texture.id);
	rlBegin (RL_QUADS);
	for (i = 0; i < puffs->len; i++)
	{
		const Puff *p = &g_array_index (puffs, Puff, i);
		gfloat      h = p->size * 0.5f;
		gfloat      r[3];
		gfloat      u[3];
		guint       k;

		for (k = 0; k < 3; k++)
		{
			r[k] = right[k] * h;
			u[k] = up[k] * h;
		}
		rlColor4ub (p->rgba[0], p->rgba[1], p->rgba[2], p->rgba[3]);
		rlTexCoord2f (0.0f, 1.0f);
		rlVertex3f (p->pos[0] - r[0] - u[0], p->pos[1] - r[1] - u[1], p->pos[2] - r[2] - u[2]);
		rlTexCoord2f (1.0f, 1.0f);
		rlVertex3f (p->pos[0] + r[0] - u[0], p->pos[1] + r[1] - u[1], p->pos[2] + r[2] - u[2]);
		rlTexCoord2f (1.0f, 0.0f);
		rlVertex3f (p->pos[0] + r[0] + u[0], p->pos[1] + r[1] + u[1], p->pos[2] + r[2] + u[2]);
		rlTexCoord2f (0.0f, 0.0f);
		rlVertex3f (p->pos[0] - r[0] + u[0], p->pos[1] - r[1] + u[1], p->pos[2] - r[2] + u[2]);
	}
	rlEnd ();
	rlSetTexture (0);
}

void
lrg_fire_system_set_time (LrgFireSystem *self,
                          gdouble        time)
{
	g_return_if_fail (LRG_IS_FIRE_SYSTEM (self));
	g_return_if_fail (isfinite (time));
	self->anim_time = time;
}

/* add_flames:
 * Tongues of flame and puffs of smoke of @size over @centre, @heat 0 to 1. */
static void
add_flames (LrgFireSystem    *self,
            GArray           *flames,
            GArray           *smoke,
            gint64            key,
            const gdouble    *centre,
            gfloat            size,
            gfloat            heat,
            const guint8     *flame_color,
            const guint8     *smoke_color,
            const GrlVector3 *camera_position)
{
	const gfloat t = (gfloat) self->anim_time;
	guint        j;

	/* three tongues of flame per cell or puddle, each rising and shrinking
	 * in its own loop; a white-hot core at the foot of each */
	for (j = 0; j < 3; j++)
	{
		gfloat phase = fmodf (t * (1.1f + 0.5f * unit_hash (key, 10 + j)) + unit_hash (key, 20 + j), 1.0f);
		gfloat jx = (unit_hash (key, 30 + j) - 0.5f) * size * 0.7f;
		gfloat jz = (unit_hash (key, 40 + j) - 0.5f) * size * 0.7f;
		gfloat sway = sinf (t * 5.0f + 6.2831853f * unit_hash (key, 50 + j)) * size * 0.08f;
		gfloat fade = 1.0f - phase;
		Puff   f;

		f.pos[0] = (gfloat) centre[0] + jx + sway;
		f.pos[1] = (gfloat) centre[1] + size * (0.1f + 1.3f * phase * heat);
		f.pos[2] = (gfloat) centre[2] + jz;
		f.size = size * (1.5f - 0.9f * phase) * (0.7f + 0.3f * heat);
		f.rgba[0] = flame_color[0];
		f.rgba[1] = flame_color[1];
		f.rgba[2] = flame_color[2];
		f.rgba[3] = (guint8) ((gfloat) flame_color[3] * fade * (0.45f + 0.4f * heat));
		f.distance2 = 0.0f;
		g_array_append_val (flames, f);

		if (phase < 0.45f)
		{
			f.size *= 0.5f;
			f.rgba[0] = 255;
			f.rgba[1] = (guint8) MIN (255, flame_color[1] + 90);
			f.rgba[2] = (guint8) MIN (255, flame_color[2] + 110);
			f.rgba[3] = (guint8) (200.0f * heat * (1.0f - phase / 0.45f));
			g_array_append_val (flames, f);
		}
	}

	/* two smoke puffs rising, growing and thinning, pushed by the wind */
	for (j = 0; j < 2; j++)
	{
		gfloat phase = fmodf (t * 0.22f + unit_hash (key, 60 + j) + 0.5f * (gfloat) j, 1.0f);
		gfloat rise = size * (1.2f + 5.0f * phase);
		gfloat alpha = (1.0f - phase) * MIN (1.0f, phase * 5.0f);
		Puff   s;

		s.pos[0] = (gfloat) centre[0] + (unit_hash (key, 70 + j) - 0.5f) * size +
		           (gfloat) self->wind[0] * phase * 1.5f;
		s.pos[1] = (gfloat) centre[1] + rise;
		s.pos[2] = (gfloat) centre[2] + (unit_hash (key, 80 + j) - 0.5f) * size +
		           (gfloat) self->wind[2] * phase * 1.5f;
		s.size = size * (1.6f + 3.0f * phase);
		memcpy (s.rgba, smoke_color, 3);
		s.rgba[3] = (guint8) ((gfloat) smoke_color[3] * alpha * 0.55f);
		s.distance2 = 0.0f;
		if (camera_position != NULL)
		{
			gfloat dx = s.pos[0] - camera_position->x;
			gfloat dy = s.pos[1] - camera_position->y;
			gfloat dz = s.pos[2] - camera_position->z;

			s.distance2 = dx * dx + dy * dy + dz * dz;
		}
		g_array_append_val (smoke, s);
	}
}

/* ensure_blob:
 * A soft round blob, made once. */
static gboolean
ensure_blob (LrgFireSystem *self)
{
	Image image;

	if (self->texture.id != 0)
		return TRUE;
	image = GenImageGradientRadial (64, 64, 0.0f, (Color) { 255, 255, 255, 255 }, (Color) { 255, 255, 255, 0 });
	self->texture = LoadTextureFromImage (image);
	UnloadImage (image);
	if (self->texture.id == 0)
		return FALSE;
	SetTextureFilter (self->texture, TEXTURE_FILTER_BILINEAR);
	return TRUE;
}

/* draw_puffs:
 * All of them, with the camera of the pass. */
static void
draw_puffs (LrgFireSystem    *self,
            GArray           *flames,
            GArray           *smoke,
            const GrlVector3 *camera_position)
{
	Matrix view;
	gfloat right[3];
	gfloat up[3];

	if (flames->len == 0)
		return;
	if (camera_position != NULL)
		g_array_sort (smoke, compare_far_first);

	/* the view matrix rows are the camera basis in world space */
	rlDrawRenderBatchActive ();
	view = rlGetMatrixModelview ();
	right[0] = view.m0; right[1] = view.m4; right[2] = view.m8;
	up[0] = view.m1;    up[1] = view.m5;    up[2] = view.m9;

	/* smoke blends over the scene, flames add light on top; neither
	 * writes depth, so they never cut holes into each other */
	rlDisableDepthMask ();
	rlDisableBackfaceCulling ();
	BeginBlendMode (BLEND_ALPHA);
	emit_puffs (self, smoke, right, up);
	EndBlendMode ();
	BeginBlendMode (BLEND_ADDITIVE);
	emit_puffs (self, flames, right, up);
	EndBlendMode ();
	rlDrawRenderBatchActive ();
	rlEnableBackfaceCulling ();
	rlEnableDepthMask ();
}

void
lrg_fire_system_draw (LrgFireSystem    *self,
                      const GrlVector3 *camera_position)
{
	g_autoptr(GArray) flames = NULL;
	g_autoptr(GArray) smoke = NULL;
	guint             i;

	g_return_if_fail (LRG_IS_FIRE_SYSTEM (self));

	if (!IsWindowReady () || self->cells->len == 0 || !ensure_blob (self))
		return;
	flames = g_array_new (FALSE, FALSE, sizeof (Puff));
	smoke = g_array_new (FALSE, FALSE, sizeof (Puff));
	for (i = 0; i < self->cells->len; i++)
	{
		const Cell           *c = cell_at (self, i);
		const LrgFireProfile *p = cell_profile (self, c);
		gdouble               centre[3];

		if (!c->burning || p == NULL)
			continue;
		key_center (self, c->key, centre);
		/* how fierce: 0 at ignition, 1 at 600 K above it */
		add_flames (self, flames, smoke, c->key, centre, (gfloat) self->cell_size,
		            (gfloat) CLAMP ((c->temperature - p->ignition_temperature) / 600.0, 0.25, 1.0), p->flame_color, p->smoke_color, camera_position);
	}
	draw_puffs (self, flames, smoke, camera_position);
}

void
_lrg_fire_system_draw_pools (LrgFireSystem     *self,
                             const LrgFirePool *pools,
                             guint              n,
                             const GrlVector3  *camera_position)
{
	/* petrol, diesel and oil burn yellow, with black smoke */
	static const guint8 flame_color[4] = { 255, 150, 50, 255 }, smoke_color[4] = { 22, 21, 20, 190 };
	g_autoptr(GArray)   flames = NULL;
	g_autoptr(GArray)   smoke = NULL;
	guint               i;

	if (!IsWindowReady () || n == 0 || !ensure_blob (self))
		return;
	flames = g_array_new (FALSE, FALSE, sizeof (Puff));
	smoke = g_array_new (FALSE, FALSE, sizeof (Puff));
	for (i = 0; i < n; i++)
	{
		/* many small fires over a wide one, as the seeds of a sunflower lie, higher in the middle */
		const gfloat r = pools[i].radius;
		const guint  fires = (guint) CLAMP (r * r / (0.13f * 0.13f), 1.0f, 40.0f);
		const gint64 key = (gint64) (pools[i].at[0] * 1000.0f) * 73856093 ^ (gint64) (pools[i].at[2] * 1000.0f) * 19349663;
		guint        j;

		for (j = 0; j < fires; j++)
		{
			const gfloat  away = fires > 1 ? 0.85f * r * sqrtf (((gfloat) j + 0.5f) / (gfloat) fires) : 0.0f;
			const gfloat  turn = 2.3999632f * (gfloat) j;
			const gfloat  size = CLAMP (2.6f * r / sqrtf ((gfloat) fires), 0.14f, 1.5f) * (1.35f - 0.6f * away / MAX (r, 1e-3f));
			const gdouble centre[3] = { (gdouble) (pools[i].at[0] + away * cosf (turn)), (gdouble) (pools[i].at[1] + 0.42f * size),
				                    (gdouble) (pools[i].at[2] + away * sinf (turn)) };

			add_flames (self, flames, smoke, key + (gint64) j * 83492791, centre, size, 1.0f, flame_color, smoke_color, camera_position);
		}
	}
	draw_puffs (self, flames, smoke, camera_position);
}

void
lrg_fire_system_release_gpu (LrgFireSystem *self)
{
	g_return_if_fail (LRG_IS_FIRE_SYSTEM (self));

	if (self->texture.id != 0 && IsWindowReady ())
		UnloadTexture (self->texture);
	memset (&self->texture, 0, sizeof (self->texture));
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_fire_system_set_property (GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	LrgFireSystem *self = LRG_FIRE_SYSTEM (object);

	switch (prop_id)
	{
	case PROP_WORLD:
		self->world = g_value_dup_object (value);
		break;
	case PROP_CELL_SIZE:
		/* cells of another size mean another grid: start empty */
		if (self->cell_size != g_value_get_double (value))
		{
			self->cell_size = g_value_get_double (value);
			if (self->cells != NULL)
				lrg_fire_system_clear (self);
		}
		break;
	case PROP_AMBIENT_TEMPERATURE:
		lrg_fire_system_set_ambient_temperature (self, g_value_get_double (value));
		break;
	case PROP_WIND_GAIN:
		self->wind_gain = g_value_get_double (value);
		break;
	case PROP_UPDRAFT:
		self->updraft = g_value_get_double (value);
		break;
	case PROP_AIR_CONDUCTIVITY:
		self->air_conductivity = g_value_get_double (value);
		break;
	case PROP_COOLING_RATE:
		self->cooling_rate = g_value_get_double (value);
		break;
	case PROP_AIR_COOLING_RATE:
		self->air_cooling_rate = g_value_get_double (value);
		break;
	case PROP_HEAT_CAPACITY:
		self->heat_capacity = g_value_get_double (value);
		break;
	case PROP_SOLID_INERTIA:
		self->solid_inertia = g_value_get_double (value);
		break;
	case PROP_MAX_TEMPERATURE:
		self->max_temperature = g_value_get_double (value);
		break;
	case PROP_SPREAD_THRESHOLD:
		self->spread_threshold = g_value_get_double (value);
		break;
	case PROP_DAMAGE_INTERVAL:
		self->damage_interval = g_value_get_double (value);
		break;
	case PROP_DAMAGE_FRACTION:
		self->damage_fraction = g_value_get_double (value);
		break;
	case PROP_THERMAL_HEAT:
		self->thermal_heat = g_value_get_double (value);
		break;
	case PROP_EXPLOSION_HEAT:
		self->explosion_heat = g_value_get_double (value);
		break;
	case PROP_INSTIGATOR:
		self->instigator = g_value_get_uint64 (value);
		break;
	case PROP_HEAT_FROM_THERMAL:
		self->heat_from_thermal = g_value_get_boolean (value);
		break;
	case PROP_HEAT_FROM_EXPLOSIONS:
		self->heat_from_explosions = g_value_get_boolean (value);
		break;
	case PROP_BUDGET:
		lrg_fire_system_set_budget (self, g_value_get_uint (value));
		break;
	case PROP_MAX_CELLS:
		self->max_cells = g_value_get_uint (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_fire_system_get_property (GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	LrgFireSystem *self = LRG_FIRE_SYSTEM (object);

	switch (prop_id)
	{
	case PROP_WORLD:
		g_value_set_object (value, self->world);
		break;
	case PROP_CELL_SIZE:
		g_value_set_double (value, self->cell_size);
		break;
	case PROP_AMBIENT_TEMPERATURE:
		g_value_set_double (value, self->ambient);
		break;
	case PROP_WIND_GAIN:
		g_value_set_double (value, self->wind_gain);
		break;
	case PROP_UPDRAFT:
		g_value_set_double (value, self->updraft);
		break;
	case PROP_AIR_CONDUCTIVITY:
		g_value_set_double (value, self->air_conductivity);
		break;
	case PROP_COOLING_RATE:
		g_value_set_double (value, self->cooling_rate);
		break;
	case PROP_AIR_COOLING_RATE:
		g_value_set_double (value, self->air_cooling_rate);
		break;
	case PROP_HEAT_CAPACITY:
		g_value_set_double (value, self->heat_capacity);
		break;
	case PROP_SOLID_INERTIA:
		g_value_set_double (value, self->solid_inertia);
		break;
	case PROP_MAX_TEMPERATURE:
		g_value_set_double (value, self->max_temperature);
		break;
	case PROP_SPREAD_THRESHOLD:
		g_value_set_double (value, self->spread_threshold);
		break;
	case PROP_DAMAGE_INTERVAL:
		g_value_set_double (value, self->damage_interval);
		break;
	case PROP_DAMAGE_FRACTION:
		g_value_set_double (value, self->damage_fraction);
		break;
	case PROP_THERMAL_HEAT:
		g_value_set_double (value, self->thermal_heat);
		break;
	case PROP_EXPLOSION_HEAT:
		g_value_set_double (value, self->explosion_heat);
		break;
	case PROP_INSTIGATOR:
		g_value_set_uint64 (value, self->instigator);
		break;
	case PROP_HEAT_FROM_THERMAL:
		g_value_set_boolean (value, self->heat_from_thermal);
		break;
	case PROP_HEAT_FROM_EXPLOSIONS:
		g_value_set_boolean (value, self->heat_from_explosions);
		break;
	case PROP_BUDGET:
		g_value_set_uint (value, self->budget);
		break;
	case PROP_MAX_CELLS:
		g_value_set_uint (value, self->max_cells);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_fire_system_constructed (GObject *object)
{
	LrgFireSystem *self = LRG_FIRE_SYSTEM (object);

	G_OBJECT_CLASS (lrg_fire_system_parent_class)->constructed (object);

	if (self->world != NULL)
		self->applied_handler = g_signal_connect (self->world, "event-applied",
		                                          G_CALLBACK (on_event_applied), self);
}

static void
lrg_fire_system_dispose (GObject *object)
{
	LrgFireSystem *self = LRG_FIRE_SYSTEM (object);

	if (self->world != NULL && self->applied_handler != 0)
		g_signal_handler_disconnect (self->world, self->applied_handler);
	self->applied_handler = 0;
	g_clear_object (&self->world);
	if (self->air_destroy != NULL)
		self->air_destroy (self->air_data);
	self->air_func = NULL;
	self->air_data = NULL;
	self->air_destroy = NULL;
	if (self->fuel_destroy != NULL)
		self->fuel_destroy (self->fuel_data);
	self->fuel_func = NULL;
	self->fuel_data = NULL;
	self->fuel_destroy = NULL;

	G_OBJECT_CLASS (lrg_fire_system_parent_class)->dispose (object);
}

static void
lrg_fire_system_finalize (GObject *object)
{
	LrgFireSystem *self = LRG_FIRE_SYSTEM (object);

	/* the texture needs a GL context: lrg_fire_system_release_gpu()
	 * before the window closes; here it is only forgotten */
	g_clear_pointer (&self->overrides, g_hash_table_unref);
	g_clear_pointer (&self->cells, g_array_unref);
	g_clear_pointer (&self->burnt, g_array_unref);
	g_clear_pointer (&self->owners, g_ptr_array_unref);
	g_clear_pointer (&self->materials, g_ptr_array_unref);
	g_clear_pointer (&self->profiles, g_array_unref);
	g_clear_pointer (&self->solids, g_array_unref);
	g_clear_pointer (&self->events, g_array_unref);
	g_clear_pointer (&self->pending, g_array_unref);

	G_OBJECT_CLASS (lrg_fire_system_parent_class)->finalize (object);
}

static void
lrg_fire_system_class_init (LrgFireSystemClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->set_property = lrg_fire_system_set_property;
	object_class->get_property = lrg_fire_system_get_property;
	object_class->constructed = lrg_fire_system_constructed;
	object_class->dispose = lrg_fire_system_dispose;
	object_class->finalize = lrg_fire_system_finalize;

	/**
	 * LrgFireSystem:world:
	 *
	 * The destruction world whose destructibles burn. The fire system
	 * holds a reference on it.
	 *
	 * Since: 0.17
	 */
	properties[PROP_WORLD] =
		g_param_spec_object ("world", "World", "The destruction world", LRG_TYPE_DESTRUCTION_WORLD,
		                     G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgFireSystem:cell-size:
	 *
	 * The edge of a grid cell in m. Changing it removes every cell
	 * (lrg_fire_system_clear()).
	 *
	 * Since: 0.17
	 */
	properties[PROP_CELL_SIZE] =
		g_param_spec_double ("cell-size", "Cell size", "m", 0.01, 1000.0, 0.5, rw);

	/**
	 * LrgFireSystem:ambient-temperature:
	 *
	 * The temperature in K everything cools towards.
	 *
	 * Since: 0.17
	 */
	properties[PROP_AMBIENT_TEMPERATURE] =
		g_param_spec_double ("ambient-temperature", "Ambient temperature", "K", 0.0, 10000.0, 293.15,
		                     rw | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgFireSystem:wind-gain:
	 *
	 * How much each m/s of wind along a direction adds to that
	 * direction's heat exchange rate (and takes from the opposite
	 * one).
	 *
	 * Since: 0.17
	 */
	properties[PROP_WIND_GAIN] =
		g_param_spec_double ("wind-gain", "Wind gain", "1 / (m/s)", 0.0, 100.0, 0.2, rw);

	/**
	 * LrgFireSystem:updraft:
	 *
	 * 0 .. 1: how much faster heat moves upward (and slower downward)
	 * than sideways. 0.4: 1.4x up, 0.6x down.
	 *
	 * Since: 0.17
	 */
	properties[PROP_UPDRAFT] =
		g_param_spec_double ("updraft", "Updraft", "0 .. 1", 0.0, 1.0, 0.4, rw);

	/**
	 * LrgFireSystem:air-conductivity:
	 *
	 * How fast heat moves through cells without matter, in 1/s (the
	 * same unit as #LrgFireProfile.conductivity). Higher values let
	 * flames leap wider gaps.
	 *
	 * Since: 0.17
	 */
	properties[PROP_AIR_CONDUCTIVITY] =
		g_param_spec_double ("air-conductivity", "Air conductivity", "1/s", 0.0, 1000.0, 0.3, rw);

	/**
	 * LrgFireSystem:cooling-rate:
	 *
	 * The share of a matter cell's excess over ambient it loses each
	 * second, apart from what it passes to its neighbours.
	 *
	 * Since: 0.17
	 */
	properties[PROP_COOLING_RATE] =
		g_param_spec_double ("cooling-rate", "Cooling rate", "1/s", 0.0, 1000.0, 0.1, rw);

	/**
	 * LrgFireSystem:air-cooling-rate:
	 *
	 * The same for cells of air: hot air leaves.
	 *
	 * Since: 0.17
	 */
	properties[PROP_AIR_COOLING_RATE] =
		g_param_spec_double ("air-cooling-rate", "Air cooling rate", "1/s", 0.0, 1000.0, 0.5, rw);

	/**
	 * LrgFireSystem:heat-capacity:
	 *
	 * The heat in J that warms a cubic metre of a burning cell by one
	 * K. A burning cell heats at heat release x burn rate x
	 * flammability x fuel density / heat capacity K/s.
	 *
	 * Since: 0.17
	 */
	properties[PROP_HEAT_CAPACITY] =
		g_param_spec_double ("heat-capacity", "Heat capacity", "J/(m^3 K)", 1.0e-3, 1.0e12, 400.0, rw);

	/**
	 * LrgFireSystem:solid-inertia:
	 *
	 * How many times slower than air a cell of matter that is not
	 * burning changes temperature. It delays ignition (the fire front
	 * moves about a cell every solid-inertia / 2.6 s along wood) and
	 * leaves equilibrium temperatures alone.
	 *
	 * Since: 0.17
	 */
	properties[PROP_SOLID_INERTIA] =
		g_param_spec_double ("solid-inertia", "Solid inertia", "factor", 1.0, 1.0e6, 4.0, rw);

	/**
	 * LrgFireSystem:max-temperature:
	 *
	 * No cell gets hotter than this, in K.
	 *
	 * Since: 0.17
	 */
	properties[PROP_MAX_TEMPERATURE] =
		g_param_spec_double ("max-temperature", "Maximum temperature", "K", 0.0, 100000.0, 1500.0, rw);

	/**
	 * LrgFireSystem:spread-threshold:
	 *
	 * A cell this many K over ambient makes its missing neighbours.
	 * Lower values follow faint heat further and make more cells.
	 *
	 * Since: 0.17
	 */
	properties[PROP_SPREAD_THRESHOLD] =
		g_param_spec_double ("spread-threshold", "Spread threshold", "K", 1.0, 100000.0, 40.0, rw);

	/**
	 * LrgFireSystem:damage-interval:
	 *
	 * Seconds between the damage events of a burning cell. 0: every
	 * step.
	 *
	 * Since: 0.17
	 */
	properties[PROP_DAMAGE_INTERVAL] =
		g_param_spec_double ("damage-interval", "Damage interval", "s", 0.0, 1.0e6, 0.5, rw);

	/**
	 * LrgFireSystem:damage-fraction:
	 *
	 * The share of the energy a cell burnt since its last damage event
	 * that the event carries as thermal damage (J). Materials then
	 * apply their own thermal multiplier and hardness. Raise it for
	 * fires that eat through structures faster.
	 *
	 * Since: 0.17
	 */
	properties[PROP_DAMAGE_FRACTION] =
		g_param_spec_double ("damage-fraction", "Damage fraction", "share", 0.0, 1.0e6, 1.0e-3, rw);

	/**
	 * LrgFireSystem:thermal-heat:
	 *
	 * K of heating per J of a foreign thermal damage event at its
	 * centre (falling linearly to nothing at its radius).
	 *
	 * Since: 0.17
	 */
	properties[PROP_THERMAL_HEAT] =
		g_param_spec_double ("thermal-heat", "Thermal heat", "K/J", 0.0, 1.0e6, 0.5, rw);

	/**
	 * LrgFireSystem:explosion-heat:
	 *
	 * K of heating per J of an explosion (or any blast-type event) at
	 * its centre.
	 *
	 * Since: 0.17
	 */
	properties[PROP_EXPLOSION_HEAT] =
		g_param_spec_double ("explosion-heat", "Explosion heat", "K/J", 0.0, 1.0e6, 0.01, rw);

	/**
	 * LrgFireSystem:instigator:
	 *
	 * The #LrgDamageEvent.instigator of the damage events the fire
	 * queues (who gets the blame; 0 = unknown).
	 *
	 * Since: 0.17
	 */
	properties[PROP_INSTIGATOR] =
		g_param_spec_uint64 ("instigator", "Instigator", "Instigator of the fire's damage events",
		                     0, G_MAXUINT64, 0, rw);

	/**
	 * LrgFireSystem:heat-from-thermal:
	 *
	 * Whether thermal damage events applied by the world (a
	 * flamethrower, a fire spell) heat the grid.
	 *
	 * Since: 0.17
	 */
	properties[PROP_HEAT_FROM_THERMAL] =
		g_param_spec_boolean ("heat-from-thermal", "Heat from thermal events",
		                      "Thermal damage events are heat sources", TRUE, rw);

	/**
	 * LrgFireSystem:heat-from-explosions:
	 *
	 * Whether explosions applied by the world heat the grid.
	 *
	 * Since: 0.17
	 */
	properties[PROP_HEAT_FROM_EXPLOSIONS] =
		g_param_spec_boolean ("heat-from-explosions", "Heat from explosions",
		                      "Explosions are heat sources", TRUE, rw);

	/**
	 * LrgFireSystem:budget:
	 *
	 * The most cells a step advances; 0 for no limit. See
	 * lrg_fire_system_set_budget().
	 *
	 * Since: 0.17
	 */
	properties[PROP_BUDGET] =
		g_param_spec_uint ("budget", "Budget", "Cells per step", 0, G_MAXUINT, 0,
		                   rw | G_PARAM_EXPLICIT_NOTIFY);

	/**
	 * LrgFireSystem:max-cells:
	 *
	 * The most cells the grid holds. At the limit no new cells are
	 * made: the fire stops growing until cells cool and are dropped.
	 *
	 * Since: 0.17
	 */
	properties[PROP_MAX_CELLS] =
		g_param_spec_uint ("max-cells", "Maximum cells", "Cells", 1, MAX_LOADED_CELLS, 65536, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgFireSystem::ignited:
	 * @self: the fire system
	 * @x: the cell centre's X
	 * @y: the cell centre's Y
	 * @z: the cell centre's Z
	 * @destructible_id: (nullable): the id of the destructible that
	 *   burns there
	 *
	 * A cell started to burn. Emitted at the end of
	 * lrg_fire_system_step(), in sorted cell order.
	 *
	 * Since: 0.17
	 */
	signals[SIGNAL_IGNITED] =
		g_signal_new ("ignited", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 4,
		              G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_STRING);

	/**
	 * LrgFireSystem::burned-out:
	 * @self: the fire system
	 * @x: the cell centre's X
	 * @y: the cell centre's Y
	 * @z: the cell centre's Z
	 * @destructible_id: (nullable): the id of the destructible that
	 *   burnt there
	 *
	 * A cell's fuel is used up, or its matter is gone. (A cell put out
	 * by cooling does not emit this: it can burn again.) Emitted at the
	 * end of lrg_fire_system_step().
	 *
	 * Since: 0.17
	 */
	signals[SIGNAL_BURNED_OUT] =
		g_signal_new ("burned-out", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 4,
		              G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_STRING);
}

static void
lrg_fire_system_init (LrgFireSystem *self)
{
	self->cell_size = 0.5;
	self->ambient = 293.15;
	self->wind_gain = 0.2;
	self->updraft = 0.4;
	self->air_conductivity = 0.3;
	self->cooling_rate = 0.1;
	self->air_cooling_rate = 0.5;
	self->heat_capacity = 400.0;
	self->solid_inertia = 4.0;
	self->max_temperature = 1500.0;
	self->spread_threshold = 40.0;
	self->damage_interval = 0.5;
	self->damage_fraction = 1.0e-3;
	self->thermal_heat = 0.5;
	self->explosion_heat = 0.01;
	self->heat_from_thermal = TRUE;
	self->heat_from_explosions = TRUE;
	self->max_cells = 65536;
	self->cursor = KEY_NONE;

	self->overrides = g_hash_table_new_full (g_str_hash, g_str_equal, g_free,
	                                         (GDestroyNotify) lrg_fire_profile_free);
	self->cells = g_array_new (FALSE, TRUE, sizeof (Cell));
	self->burnt = g_array_new (FALSE, FALSE, sizeof (gint64));
	self->owners = g_ptr_array_new_with_free_func (g_free);
	self->materials = g_ptr_array_new_with_free_func (g_free);
	self->profiles = g_array_new (FALSE, TRUE, sizeof (LrgFireProfile));
	self->solids = g_array_new (FALSE, TRUE, sizeof (MadeOfSolid));
	self->events = g_array_new (FALSE, FALSE, sizeof (FireEvent));
	self->pending = g_array_new (FALSE, FALSE, sizeof (gint64));
}
