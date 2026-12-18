/* destruction-procgen.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A first-person game in a generated, destructible compound: three
 * buildings from lrg_procgen_building_generate() inside a perimeter wall
 * (with a gate and a few barricades) built from an LrgProcgenGrid by
 * lrg_procgen_structure_build(). The game is an LrgFPSTemplate whose
 * `destruction-world` and `weapon-damage` properties are set: the
 * template's own fire path queues the weapon's damage events and steps
 * the destruction world, so the only game code about shooting is a fire
 * rate. Everything comes from one seed (--seed N).
 *
 * Keys: WASD move, mouse look, left click fires, 1-4 pick the weapon
 * (rocket, rifle, shotgun, grenade), Esc quits.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>

static const gchar *license_text =
	"destruction-procgen - libregnum generated destructible compound example\n"
	"Copyright (C) 2026  Zach Podbielniak\n\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

#define STEP          (1.0 / 60.0)
#define YARD_CELL     (0.5f)     /* side of a yard cell in m */
#define YARD_W        (80)       /* yard columns: 40 m */
#define YARD_H        (64)       /* yard rows: 32 m */
#define YARD_X        (-20.0f)   /* world x of the yard's corner */
#define YARD_Z        (-16.0f)   /* world z of the yard's corner */
#define N_BUILDINGS   (3)
#define N_FLASHES     (16)
#define FLASH_TICKS   (14)
#define PLAYER_RADIUS (0.4f)

/* ==========================================================================
 * The compound: physics, destruction and the generated structures
 * ========================================================================== */

typedef struct
{
	LrgDynamicsWorld    *dynamics;
	LrgDestructionWorld *destruction;
	GPtrArray           *meshes;      /* LrgDestructibleMesh: the buildings, then the yard walls */
	LrgProcgenGrid      *yard;        /* the perimeter's grid */
	guint64              seed;
} Compound;

/* Where a building may stand: a corner in the world and the largest
 * footprint that fits there, in building cells of 0.5 m. */
typedef struct
{
	gfloat x;
	gfloat z;
	guint  max_w;
	guint  max_d;
} Slot;

static const Slot slots[N_BUILDINGS] = {
	{ -17.0f, -5.0f, 18, 16 },   /* west */
	{ -4.5f, 4.0f, 18, 16 },     /* north, facing the gate */
	{ 8.0f, -6.0f, 18, 16 }      /* east */
};

/* compound_clear:
 * Frees the compound (GPU meshes first: call it before the window goes). */
static void
compound_clear (Compound *c)
{
	guint i;

	for (i = 0; c->meshes != NULL && i < c->meshes->len; i++)
		lrg_destructible_mesh_release_gpu (g_ptr_array_index (c->meshes, i));
	g_clear_object (&c->destruction);
	g_clear_pointer (&c->meshes, g_ptr_array_unref);
	g_clear_object (&c->yard);
	g_clear_object (&c->dynamics);
}

/* compound_paint:
 * Vertex colours by what a part is: tiled roofs on top storeys, lighter
 * slabs between storeys, pale partitions. Walls keep their material's
 * colour. */
static void
compound_paint (LrgDestructibleMesh *mesh)
{
	static const guint8 roof[4] = { 0xa8, 0x56, 0x44, 0xff };
	static const guint8 roof_in[4] = { 0x86, 0x7e, 0x76, 0xff };
	static const guint8 slab[4] = { 0xa6, 0xa4, 0x9e, 0xff };
	static const guint8 slab_in[4] = { 0x7c, 0x7a, 0x76, 0xff };
	static const guint8 partition[4] = { 0xd8, 0xd2, 0xc4, 0xff };
	static const guint8 partition_in[4] = { 0xb4, 0xae, 0xa2, 0xff };
	guint               storeys = lrg_procgen_structure_get_storey_count (mesh);
	guint               n = lrg_destructible_mesh_get_part_count (mesh);
	guint               p;

	for (p = 0; p < n; p++)
	{
		LrgProcgenStructurePart part;

		if (!lrg_procgen_structure_get_part_cells (mesh, p, &part))
			continue;
		if (part.kind == LRG_PROCGEN_STRUCTURE_PART_ROOF)
		{
			if (part.storey + 1 == storeys)
				lrg_destructible_mesh_set_colors (mesh, p, roof, roof_in);
			else
				lrg_destructible_mesh_set_colors (mesh, p, slab, slab_in);
		}
		else if (part.tag == LRG_PROCGEN_BUILDING_CELL_PARTITION)
		{
			lrg_destructible_mesh_set_colors (mesh, p, partition, partition_in);
		}
	}
}

/* compound_init:
 * Generates the compound of @seed: the buildings (their sizes, storeys
 * and plans all drawn from the seed), then the yard: a grid with a ring
 * wall, a gate in the south side and a few barricades clear of the
 * buildings, turned into walls by lrg_procgen_structure_build(). */
static gboolean
compound_init (Compound  *c,
               guint64    seed,
               GError   **error)
{
	g_autoptr(LrgRandomStream) rng = lrg_random_stream_new (seed, G_GUINT64_CONSTANT (0x79617264)); /* "yard" */
	const gfloat               up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat               gravity[3] = { 0.0f, -9.81f, 0.0f };
	LrgProcgenStructureOptions so;
	LrgDestructibleMesh       *walls;
	guint                      ground;
	guint                      barricades;
	guint                      i;
	/* building footprints in yard cells, for keeping barricades clear */
	gint                       taken[N_BUILDINGS][4];

	memset (c, 0, sizeof *c);
	c->seed = seed;
	c->dynamics = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (c->dynamics, gravity, NULL);
	lrg_dynamics_world_add_plane (c->dynamics, up, 0.0f, &ground, NULL);
	c->destruction = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (c->destruction, c->dynamics);
	c->meshes = g_ptr_array_new_with_free_func (g_object_unref);

	for (i = 0; i < N_BUILDINGS; i++)
	{
		LrgProcgenBuildingOptions bo;
		LrgDestructibleMesh      *building;
		g_autofree gchar         *id = g_strdup_printf ("building-%u", i + 1);

		lrg_procgen_building_options_init (&bo);
		/* 6 to 9 m wide, 5 to 8 m deep, one to three storeys */
		bo.width = 12 + 2 * lrg_random_stream_bounded (rng, 4);
		bo.depth = 10 + 2 * lrg_random_stream_bounded (rng, 4);
		bo.storeys = 1 + lrg_random_stream_bounded (rng, 3);
		bo.window_chance = 0.45f + 0.1f * (gfloat) lrg_random_stream_bounded (rng, 4);
		bo.max_span = 8;
		bo.origin[0] = slots[i].x + 0.5f * (gfloat) lrg_random_stream_bounded (rng, 1 + (slots[i].max_w - bo.width) / 2);
		bo.origin[1] = 0.0f;
		bo.origin[2] = slots[i].z + 0.5f * (gfloat) lrg_random_stream_bounded (rng, 1 + (slots[i].max_d - bo.depth) / 2);
		/* game-like strength: real masonry shrugs off a lost corner */
		bo.strength_scale = 0.3;
		building = lrg_procgen_building_generate (id, seed * G_GUINT64_CONSTANT (1000003) + i, &bo, error);
		if (building == NULL)
			return FALSE;
		g_object_set (building, "max-breaks", 6u, NULL);
		compound_paint (building);
		g_ptr_array_add (c->meshes, building);
		if (!lrg_destruction_world_add (c->destruction, LRG_DESTRUCTIBLE (building), error))
			return FALSE;

		taken[i][0] = (gint) floorf ((bo.origin[0] - YARD_X) / YARD_CELL) - 3;
		taken[i][1] = (gint) floorf ((bo.origin[2] - YARD_Z) / YARD_CELL) - 3;
		taken[i][2] = taken[i][0] + (gint) bo.width + 6;
		taken[i][3] = taken[i][1] + (gint) bo.depth + 6;
	}

	/* the yard: floor inside a ring of wall, a 2 m gate in the south
	 * side (row 0), barricades of 2 to 4 m */
	c->yard = lrg_procgen_grid_new (YARD_W, YARD_H);
	lrg_procgen_grid_fill (c->yard, LRG_PROCGEN_CELL_WALL);
	lrg_procgen_grid_fill_rect (c->yard, 1, 1, YARD_W - 2, YARD_H - 2, LRG_PROCGEN_CELL_FLOOR);
	lrg_procgen_grid_fill_rect (c->yard, YARD_W / 2 - 2, 0, 4, 1, LRG_PROCGEN_CELL_FLOOR);
	barricades = 5 + lrg_random_stream_bounded (rng, 4);
	for (i = 0; i < barricades; i++)
	{
		gboolean along_x = lrg_random_stream_bounded (rng, 2) == 0;
		gint     length = 4 + (gint) lrg_random_stream_bounded (rng, 5);
		gint     bw = along_x ? length : 1;
		gint     bh = along_x ? 1 : length;
		gint     bx = 3 + (gint) lrg_random_stream_bounded (rng, (guint32) (YARD_W - 6 - bw));
		gint     by = 3 + (gint) lrg_random_stream_bounded (rng, (guint32) (YARD_H - 6 - bh));
		gboolean clear = TRUE;
		guint    k;

		/* not on a building (or its doorstep), not in the lane from the
		 * gate past the player's start to the middle of the yard */
		for (k = 0; k < N_BUILDINGS; k++)
			clear = clear && (bx + bw <= taken[k][0] || bx >= taken[k][2] || by + bh <= taken[k][1] || by >= taken[k][3]);
		clear = clear && (bx + bw <= YARD_W / 2 - 8 || bx >= YARD_W / 2 + 8 || by >= 36);
		if (clear)
			lrg_procgen_grid_fill_rect (c->yard, bx, by, bw, bh, LRG_PROCGEN_CELL_WALL);
	}
	lrg_procgen_structure_options_init (&so);
	so.cell_size = YARD_CELL;
	so.wall_height = 2.2f;
	so.origin[0] = YARD_X;
	so.origin[2] = YARD_Z;
	so.max_run = 8;
	so.strength_scale = 0.4;
	so.seed = (guint) seed + 17u;
	walls = lrg_procgen_structure_build (c->yard, "yard-walls", &so, error);
	if (walls == NULL)
		return FALSE;
	g_ptr_array_add (c->meshes, walls);
	return lrg_destruction_world_add (c->destruction, LRG_DESTRUCTIBLE (walls), error);
}

/* compound_hash:
 * One number for everything that was generated. */
static guint64
compound_hash (Compound *c)
{
	guint64 h = lrg_procgen_grid_hash (c->yard);
	guint   i;

	for (i = 0; i < c->meshes->len; i++)
		h = h * G_GUINT64_CONSTANT (0x100000001b3) ^ lrg_procgen_structure_hash (g_ptr_array_index (c->meshes, i));
	return h;
}

/* compound_count:
 * Chunks of all structures in @state. */
static guint
compound_count (Compound                 *c,
                LrgDestructionChunkState  state)
{
	guint total = 0;
	guint i;

	for (i = 0; i < c->meshes->len; i++)
		total += lrg_destructible_mesh_count_chunks (g_ptr_array_index (c->meshes, i), state);
	return total;
}

/* ==========================================================================
 * The game: an LrgFPSTemplate
 * ========================================================================== */

typedef struct
{
	const gchar *name;
	const gchar *preset;
	gdouble      energy_scale;   /* see game_set_weapon() */
	guint        cooldown;       /* ticks between shots */
} Weapon;

static const Weapon weapons[] = {
	{ "rocket", "rocket", 1.0, 30 },
	{ "rifle", "rifle", 60.0, 6 },
	{ "shotgun", "shotgun", 60.0, 40 },
	{ "grenade", "grenade", 1.0, 45 }
};

/* A blast or bullet strike to draw for a few ticks. */
typedef struct
{
	gdouble position[3];
	gdouble radius;
	guint   age;
	gboolean used;
} Flash;

/* A view: where the camera is and what the script does. */
typedef struct
{
	const gchar *name;
	gboolean     raised;      /* the overview camera instead of the player's eyes */
	gboolean     shots;       /* the scripted rockets */
} View;

static const View views[] = {
	{ "overview", TRUE, FALSE },
	{ "first-person", FALSE, FALSE },
	{ "rockets", FALSE, TRUE },
	{ "aftermath", TRUE, TRUE }
};

/* The scripted shots: at @tick the player turns to a point of building
 * @building and fires a rocket. The point is given inside the building's
 * bounds: @u across its width (x) and @w across its depth (z), both 0..1,
 * and @y metres up; the rocket goes off on whatever it meets first. */
typedef struct
{
	guint  tick;
	guint  building;
	gfloat u;
	gfloat y;
	gfloat w;
} Shot;

static const Shot shots[] = {
	{ 20, 1, 0.25f, 1.2f, 0.5f },    /* the north building's ground storey ... */
	{ 55, 1, 0.80f, 1.2f, 0.5f },
	{ 90, 1, 0.50f, 4.4f, 0.5f },    /* ... and upstairs (or over a bungalow) */
	{ 125, 2, 0.5f, 1.2f, 0.25f },   /* the east building's near corner */
	{ 160, 2, 0.5f, 1.2f, 0.80f },
	{ 195, 0, 0.5f, 1.2f, 0.30f }    /* the west building */
};

#define PROCGEN_TYPE_GAME (procgen_game_get_type ())
G_DECLARE_FINAL_TYPE (ProcgenGame, procgen_game, PROCGEN, GAME, LrgFPSTemplate)

struct _ProcgenGame
{
	LrgFPSTemplate  parent_instance;

	Compound        compound;
	gboolean        built;
	LrgLightSet    *lights;
	const View     *view;
	guint           weapon;
	guint           cooldown;        /* ticks until the next shot */
	guint           tick;            /* fixed updates run */
	guint           shots_fired;     /* damage events queued so far */
	gboolean        frozen;          /* the screenshot tick is reached */
	Flash           flashes[N_FLASHES];
	guint           next_flash;
	RenderTexture2D target;          /* what a screenshot run draws into */
	gboolean        has_target;
};

G_DEFINE_FINAL_TYPE (ProcgenGame, procgen_game, LRG_TYPE_FPS_TEMPLATE)

/* the command line (read by the game's hooks) */
static gint64   opt_seed = 1;
static gchar   *opt_view = NULL;
static gchar   *opt_screenshot = NULL;
static gint     opt_frames = 240;
static gint     opt_width = 1920;
static gint     opt_height = 1080;

/* game_set_weapon:
 * Sets the template's weapon-damage from a preset. The bullets are real
 * loads (3.3 kJ for the rifle), which hardly mark a brick wall, so the
 * rifle and the shotgun are scaled up to something a game wants: say
 * so when you do the same. */
static void
game_set_weapon (ProcgenGame *self,
                 guint        index)
{
	g_autoptr(LrgWeaponDamage) damage = lrg_weapon_damage_new_preset (weapons[index].preset, NULL);

	damage->energy *= weapons[index].energy_scale;
	g_object_set (self, "weapon-damage", damage, NULL);
	self->weapon = index;
}

/* game_build:
 * Generates the compound and hands its destruction world to the
 * template: from here on the template's fire path damages it. */
static gboolean
game_build (ProcgenGame  *self,
            guint64       seed,
            GError      **error)
{
	if (!compound_init (&self->compound, seed, error))
	{
		compound_clear (&self->compound);
		return FALSE;
	}
	self->built = TRUE;
	g_object_set (self, "destruction-world", self->compound.destruction, NULL);
	game_set_weapon (self, 0);
	/* inside the gate, looking north at the middle building */
	lrg_fps_template_set_position (LRG_FPS_TEMPLATE (self), 0.0f, 0.0f, -11.0f);
	lrg_game_3d_template_set_yaw (LRG_GAME_3D_TEMPLATE (self), 0.0f);
	lrg_game_3d_template_set_pitch (LRG_GAME_3D_TEMPLATE (self), 6.0f);
	return TRUE;
}

/* game_on_environment_hit:
 * The template queued a damage event: remember it for a flash. */
static void
game_on_environment_hit (ProcgenGame          *self,
                         const LrgDamageEvent *event,
                         gpointer              user_data)
{
	Flash *flash = &self->flashes[self->next_flash];

	self->next_flash = (self->next_flash + 1) % N_FLASHES;
	memcpy (flash->position, event->position, sizeof flash->position);
	flash->radius = event->kind == LRG_DAMAGE_KIND_EXPLOSION ? event->radius * 0.6 : 0.25;
	flash->age = 0;
	flash->used = TRUE;
	self->shots_fired++;
}

/* game_on_fire:
 * The only shooting code of the game: a fire rate and endless
 * ammunition. The parent's handler does the rest (it emits `fired` and,
 * because a destruction world is set, fires the weapon at it). */
static gboolean
game_on_fire (LrgFPSTemplate *template,
              gboolean        is_primary)
{
	ProcgenGame *self = PROCGEN_GAME (template);

	if (!is_primary || self->cooldown > 0)
		return FALSE;
	if (lrg_fps_template_get_ammo (template) <= 0)
		lrg_fps_template_set_ammo (template, 30);
	self->cooldown = weapons[self->weapon].cooldown;
	return LRG_FPS_TEMPLATE_CLASS (procgen_game_parent_class)->on_fire (template, is_primary);
}

/* game_update_movement:
 * The template moves the player; a ray through the physics world along
 * the step keeps the player out of what still stands (and lets them
 * through the holes). */
static void
game_update_movement (LrgFPSTemplate *template,
                      gdouble         delta)
{
	ProcgenGame *self = PROCGEN_GAME (template);
	gfloat       ox;
	gfloat       oy;
	gfloat       oz;
	gfloat       nx;
	gfloat       ny;
	gfloat       nz;
	gfloat       len;

	lrg_fps_template_get_position (template, &ox, &oy, &oz);
	LRG_FPS_TEMPLATE_CLASS (procgen_game_parent_class)->update_movement (template, delta);
	lrg_fps_template_get_position (template, &nx, &ny, &nz);
	len = sqrtf ((nx - ox) * (nx - ox) + (nz - oz) * (nz - oz));
	if (self->built && len > 1e-5f)
	{
		/* at knee height, the step plus the player's radius */
		const gfloat from[3] = { ox, oy + 0.5f, oz };
		const gfloat along[3] = { (nx - ox) / len, 0.0f, (nz - oz) / len };
		LrgRayHit    hit;

		if (lrg_dynamics_world_raycast (self->compound.dynamics, from, along, len + PLAYER_RADIUS, LRG_PHYSICS_LAYERS_ALL,
		                                G_MAXUINT, &hit))
			lrg_fps_template_set_position (template, ox, ny, oz);
	}
}

/* game_script:
 * The scripted shots of the current view at this tick. */
static void
game_script (ProcgenGame *self)
{
	guint i;

	if (self->view == NULL || !self->view->shots)
		return;
	for (i = 0; i < G_N_ELEMENTS (shots); i++)
	{
		LrgDestructible *building;
		gdouble          lo[3];
		gdouble          hi[3];
		gfloat           x;
		gfloat           y;
		gfloat           z;
		gdouble          dx;
		gdouble          dy;
		gdouble          dz;
		gfloat           yaw;

		if (shots[i].tick != self->tick)
			continue;
		/* from the eye (1.7 m) to the point in the building's bounds:
		 * yaw 0 looks along +z and grows towards +x, a positive pitch
		 * looks up (the template's camera convention) */
		building = g_ptr_array_index (self->compound.meshes, shots[i].building);
		lrg_destructible_get_bounds (building, lo, hi);
		lrg_fps_template_get_position (LRG_FPS_TEMPLATE (self), &x, &y, &z);
		dx = lo[0] + (hi[0] - lo[0]) * shots[i].u - x;
		dy = shots[i].y - (y + 1.7);
		dz = lo[2] + (hi[2] - lo[2]) * shots[i].w - z;
		yaw = (gfloat) (atan2 (dx, dz) * 180.0 / G_PI);
		lrg_game_3d_template_set_yaw (LRG_GAME_3D_TEMPLATE (self), yaw < 0.0f ? yaw + 360.0f : yaw);
		lrg_game_3d_template_set_pitch (LRG_GAME_3D_TEMPLATE (self),
		                                (gfloat) (atan2 (dy, sqrt (dx * dx + dz * dz)) * 180.0 / G_PI));
		self->cooldown = 0;
		LRG_FPS_TEMPLATE_GET_CLASS (self)->on_fire (LRG_FPS_TEMPLATE (self), TRUE);
	}
	/* afterwards: look back at the middle of the compound */
	if (self->tick == shots[G_N_ELEMENTS (shots) - 1].tick + 10)
	{
		lrg_game_3d_template_set_yaw (LRG_GAME_3D_TEMPLATE (self), 8.0f);
		lrg_game_3d_template_set_pitch (LRG_GAME_3D_TEMPLATE (self), 8.0f);
	}
}

/* game_fixed_update:
 * One fixed step: the script, the physics, then the parent's fixed
 * update, in which the template steps the destruction world
 * (step-destruction is on by default). */
static void
game_fixed_update (LrgGameTemplate *template,
                   gdouble          delta)
{
	ProcgenGame *self = PROCGEN_GAME (template);
	guint        i;

	if (!self->built || self->frozen)
		return;
	game_script (self);
	lrg_dynamics_world_step (self->compound.dynamics, (gfloat) delta, NULL, NULL);
	LRG_GAME_TEMPLATE_CLASS (procgen_game_parent_class)->fixed_update (template, delta);

	self->tick++;
	if (self->cooldown > 0)
		self->cooldown--;
	for (i = 0; i < N_FLASHES; i++)
	{
		if (self->flashes[i].used && ++self->flashes[i].age > FLASH_TICKS)
			self->flashes[i].used = FALSE;
	}
	/* a screenshot run stops the world at its tick: the picture is of
	 * exactly that step however long a frame took to draw */
	if (opt_screenshot != NULL && self->tick >= (guint) opt_frames)
		self->frozen = TRUE;
}

static void
game_pre_update (LrgGameTemplate *template,
                 gdouble          delta)
{
	ProcgenGame *self = PROCGEN_GAME (template);
	guint        i;

	/* scripted runs take no input (the parent still places the camera) */
	for (i = 0; opt_screenshot == NULL && i < G_N_ELEMENTS (weapons); i++)
	{
		if (IsKeyPressed (KEY_ONE + (gint) i))
			game_set_weapon (self, i);
	}
	LRG_GAME_TEMPLATE_CLASS (procgen_game_parent_class)->pre_update (template, delta);
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

static void
game_pre_draw (LrgGameTemplate *template)
{
	ProcgenGame *self = PROCGEN_GAME (template);
	LrgCamera3D *camera = lrg_game_3d_template_get_camera (LRG_GAME_3D_TEMPLATE (self));
	gfloat       x;
	gfloat       y;
	gfloat       z;

	lrg_fps_template_get_position (LRG_FPS_TEMPLATE (self), &x, &y, &z);
	y += 1.7f;
	if (self->view != NULL && self->view->raised && camera != NULL)
	{
		/* the overview: from above the gate, down into the compound */
		x = 0.0f;
		y = 26.0f;
		z = -38.0f;
		lrg_camera3d_set_position_xyz (camera, x, y, z);
		lrg_camera3d_set_target_xyz (camera, 0.0f, 1.0f, 0.0f);
		lrg_camera3d_set_fovy (camera, 50.0f);
	}
	/* a screenshot is drawn into a texture of the size asked for: the
	 * picture then does not depend on the size the window manager gave
	 * the window */
	if (self->has_target)
		BeginTextureMode (self->target);
	ClearBackground ((Color) { 150, 186, 222, 255 });
	if (self->lights != NULL)
		lrg_light_set_apply (self->lights, x, y, z);
	LRG_GAME_TEMPLATE_CLASS (procgen_game_parent_class)->pre_draw (template);
}

static void
game_draw_world (LrgGame3DTemplate *template)
{
	ProcgenGame *self = PROCGEN_GAME (template);
	guint        i;

	/* the ground, and the yard a little lighter */
	DrawPlane ((Vector3) { 0.0f, -0.01f, 0.0f }, (Vector2) { 300.0f, 300.0f }, (Color) { 104, 126, 84, 255 });
	DrawPlane ((Vector3) { 0.0f, 0.0f, 0.0f }, (Vector2) { -2.0f * YARD_X, -2.0f * YARD_Z }, (Color) { 150, 140, 120, 255 });
	rlDrawRenderBatchActive ();
	if (!self->built)
		return;
	for (i = 0; i < self->compound.meshes->len; i++)
		lrg_destructible_mesh_draw (g_ptr_array_index (self->compound.meshes, i));

	/* blasts and strikes: a ball that grows and fades */
	for (i = 0; i < N_FLASHES; i++)
	{
		const Flash *flash = &self->flashes[i];
		gfloat       t;

		if (!flash->used)
			continue;
		t = (gfloat) flash->age / (gfloat) FLASH_TICKS;
		DrawSphere ((Vector3) { (gfloat) flash->position[0], (gfloat) flash->position[1], (gfloat) flash->position[2] },
		            (gfloat) flash->radius * (0.3f + 0.7f * t),
		            (Color) { 255, (guchar) (200.0f - 110.0f * t), 70, (guchar) (210.0f * (1.0f - t)) });
	}
}

static void
game_draw_hud (LrgFPSTemplate *template)
{
	ProcgenGame *self = PROCGEN_GAME (template);

	if (!self->built)
		return;
	DrawRectangle (12, 12, 1400, 76, (Color) { 0, 0, 0, 130 });
	DrawText (TextFormat ("generated compound, seed %" G_GINT64_FORMAT ": %u buildings + yard walls   chunks: %u standing  %u falling  %u gone",
	                      opt_seed, (guint) N_BUILDINGS,
	                      compound_count (&self->compound, LRG_DESTRUCTION_CHUNK_ATTACHED),
	                      compound_count (&self->compound, LRG_DESTRUCTION_CHUNK_FALLING),
	                      compound_count (&self->compound, LRG_DESTRUCTION_CHUNK_GONE)),
	          24, 22, 22, RAYWHITE);
	DrawText (TextFormat ("FPS template weapon: %s (1-4)   shots at the environment: %u   click: fire   WASD + mouse: move",
	                      weapons[self->weapon].name, self->shots_fired),
	          24, 52, 22, RAYWHITE);
}

static void
game_draw_crosshair (LrgFPSTemplate *template)
{
	ProcgenGame *self = PROCGEN_GAME (template);

	/* no crosshair over the overview */
	if (self->view != NULL && self->view->raised)
		return;
	if (self->has_target)
	{
		/* the parent centres its crosshair on the window, not on the
		 * texture a screenshot is drawn into */
		gint cx = self->target.texture.width / 2;
		gint cy = self->target.texture.height / 2;

		DrawRectangle (cx - 12, cy - 1, 9, 2, RAYWHITE);
		DrawRectangle (cx + 4, cy - 1, 9, 2, RAYWHITE);
		DrawRectangle (cx - 1, cy - 12, 2, 9, RAYWHITE);
		DrawRectangle (cx - 1, cy + 4, 2, 9, RAYWHITE);
		return;
	}
	LRG_FPS_TEMPLATE_CLASS (procgen_game_parent_class)->draw_crosshair (template);
}

static void
game_post_draw (LrgGameTemplate *template)
{
	ProcgenGame *self = PROCGEN_GAME (template);

	LRG_GAME_TEMPLATE_CLASS (procgen_game_parent_class)->post_draw (template);
	if (!self->has_target)
		return;

	/* the frame went into the texture: show it in the window (textures
	 * are stored bottom up, hence the negative source height) */
	EndTextureMode ();
	DrawTexturePro (self->target.texture,
	                (Rectangle) { 0.0f, 0.0f, (gfloat) self->target.texture.width, -(gfloat) self->target.texture.height },
	                (Rectangle) { 0.0f, 0.0f, (gfloat) GetScreenWidth (), (gfloat) GetScreenHeight () },
	                (Vector2) { 0.0f, 0.0f }, 0.0f, WHITE);
	if (self->frozen)
	{
		Image image = LoadImageFromTexture (self->target.texture);

		ImageFlipVertical (&image);
		if (!ExportImage (image, opt_screenshot))
			g_printerr ("destruction-procgen: could not write %s\n", opt_screenshot);
		UnloadImage (image);
		lrg_game_template_quit (template);
	}
}

/* ==========================================================================
 * Lifecycle
 * ========================================================================== */

static void
game_configure (LrgGameTemplate *template)
{
	LRG_GAME_TEMPLATE_CLASS (procgen_game_parent_class)->configure (template);
	lrg_game_template_set_title (template, "libregnum - generated destructible compound");
	lrg_game_template_set_window_size (template, opt_width, opt_height);
	lrg_game_3d_template_set_fov (LRG_GAME_3D_TEMPLATE (template), 70.0f);
	lrg_fps_template_set_head_bob_enabled (LRG_FPS_TEMPLATE (template), FALSE);
	/* screenshots are scripted: the mouse does not turn the player */
	if (opt_screenshot != NULL)
		lrg_game_3d_template_set_mouse_look_enabled (LRG_GAME_3D_TEMPLATE (template), FALSE);
}

static void
game_post_startup (LrgGameTemplate *template)
{
	ProcgenGame      *self = PROCGEN_GAME (template);
	g_autoptr(GError) error = NULL;
	guint             i;

	LRG_GAME_TEMPLATE_CLASS (procgen_game_parent_class)->post_startup (template);
	if (!game_build (self, (guint64) opt_seed, &error))
	{
		g_printerr ("destruction-procgen: %s\n", error->message);
		lrg_game_template_quit (template);
		return;
	}
	if (opt_screenshot != NULL)
	{
		lrg_game_3d_template_set_mouse_look_enabled (LRG_GAME_3D_TEMPLATE (template), FALSE);
		self->target = LoadRenderTexture (opt_width, opt_height);
		self->has_target = IsRenderTextureValid (self->target);
	}

	/* a sun in the south-west and a sky-blue ambient */
	self->lights = lrg_light_set_new ();
	{
		GrlColor   ambient = { 132, 138, 152, 255 };
		GrlColor   sun = { 255, 244, 224, 255 };
		/* the way the light travels: down, north and a little east, so
		 * the faces seen from the gate are lit */
		GrlVector3 direction = { 0.28f, -0.72f, 0.63f };

		lrg_light_set_set_ambient (self->lights, &ambient);
		lrg_light_set_set_directional (self->lights, &direction, &sun);
	}
	if (lrg_light_set_get_shader (self->lights) != NULL)
	{
		for (i = 0; i < self->compound.meshes->len; i++)
			lrg_destructible_mesh_set_shader (g_ptr_array_index (self->compound.meshes, i),
			                                  lrg_light_set_get_shader (self->lights));
	}
}

static void
game_shutdown (LrgGameTemplate *template)
{
	ProcgenGame *self = PROCGEN_GAME (template);

	/* GPU meshes and the light shader go before the window does */
	g_object_set (self, "destruction-world", NULL, NULL);
	if (self->built)
		compound_clear (&self->compound);
	self->built = FALSE;
	g_clear_object (&self->lights);
	if (self->has_target)
		UnloadRenderTexture (self->target);
	self->has_target = FALSE;
	LRG_GAME_TEMPLATE_CLASS (procgen_game_parent_class)->shutdown (template);
}

static void
procgen_game_finalize (GObject *object)
{
	ProcgenGame *self = PROCGEN_GAME (object);

	if (self->built)
		compound_clear (&self->compound);
	g_clear_object (&self->lights);
	G_OBJECT_CLASS (procgen_game_parent_class)->finalize (object);
}

static void
procgen_game_class_init (ProcgenGameClass *klass)
{
	LrgGameTemplateClass   *template_class = LRG_GAME_TEMPLATE_CLASS (klass);
	LrgGame3DTemplateClass *template_3d_class = LRG_GAME_3D_TEMPLATE_CLASS (klass);
	LrgFPSTemplateClass    *fps_class = LRG_FPS_TEMPLATE_CLASS (klass);

	G_OBJECT_CLASS (klass)->finalize = procgen_game_finalize;
	template_class->configure = game_configure;
	template_class->post_startup = game_post_startup;
	template_class->shutdown = game_shutdown;
	template_class->pre_update = game_pre_update;
	template_class->fixed_update = game_fixed_update;
	template_class->pre_draw = game_pre_draw;
	template_class->post_draw = game_post_draw;
	template_3d_class->draw_world = game_draw_world;
	fps_class->on_fire = game_on_fire;
	fps_class->update_movement = game_update_movement;
	fps_class->draw_hud = game_draw_hud;
	fps_class->draw_crosshair = game_draw_crosshair;
}

static void
procgen_game_init (ProcgenGame *self)
{
	self->view = &views[1];
	g_signal_connect (self, "environment-hit", G_CALLBACK (game_on_environment_hit), NULL);
}

/* ==========================================================================
 * Self-test (headless)
 * ========================================================================== */

#define CHECK(cond) \
	G_STMT_START { \
		if (!(cond)) \
		{ \
			g_printerr ("self-test: failed: %s (line %d)\n", #cond, __LINE__); \
			return 1; \
		} \
	} G_STMT_END

static gint
self_test (void)
{
	g_autoptr(ProcgenGame) game = g_object_new (PROCGEN_TYPE_GAME, NULL);
	g_autoptr(GError)      error = NULL;
	LrgGameTemplateClass  *klass = LRG_GAME_TEMPLATE_GET_CLASS (game);
	Compound               same;
	Compound               other;
	guint64                hash;
	guint                  total;
	guint                  i;

	/* the compound of seed 1: three buildings and the yard walls, all
	 * standing after a second */
	CHECK (game_build (game, 1, &error));
	CHECK (game->compound.meshes->len == N_BUILDINGS + 1);
	CHECK (lrg_destruction_world_get_count (game->compound.destruction) == N_BUILDINGS + 1);
	total = compound_count (&game->compound, LRG_DESTRUCTION_CHUNK_ATTACHED);
	CHECK (total > 300);
	for (i = 0; i < 60; i++)
		klass->fixed_update (LRG_GAME_TEMPLATE (game), STEP);
	CHECK (lrg_destruction_world_get_tick (game->compound.destruction) == 60);
	CHECK (compound_count (&game->compound, LRG_DESTRUCTION_CHUNK_ATTACHED) == total);

	/* the scripted rockets, fired through the template's own fire path:
	 * every shot queues one event, and the buildings come apart */
	game->view = &views[2];
	game->tick = 0;
	for (i = 0; i < 420; i++)
		klass->fixed_update (LRG_GAME_TEMPLATE (game), STEP);
	CHECK (game->shots_fired == G_N_ELEMENTS (shots));
	CHECK (lrg_destruction_world_get_pending_count (game->compound.destruction) == 0);
	CHECK (compound_count (&game->compound, LRG_DESTRUCTION_CHUNK_GONE) > 0);
	CHECK (compound_count (&game->compound, LRG_DESTRUCTION_CHUNK_ATTACHED) < total - 40);
	g_print ("self-test: %u chunks, %u standing, %u falling, %u gone after %u rockets\n", total,
	         compound_count (&game->compound, LRG_DESTRUCTION_CHUNK_ATTACHED),
	         compound_count (&game->compound, LRG_DESTRUCTION_CHUNK_FALLING),
	         compound_count (&game->compound, LRG_DESTRUCTION_CHUNK_GONE), game->shots_fired);

	/* the same seed generates the same compound, another seed another */
	hash = compound_hash (&game->compound);
	CHECK (compound_init (&same, 1, &error));
	CHECK (compound_hash (&same) == hash);
	compound_clear (&same);
	CHECK (compound_init (&other, 2, &error));
	CHECK (compound_hash (&other) != hash);
	compound_clear (&other);

	/* a weapon change goes through the template's property */
	game_set_weapon (game, 1);
	{
		g_autoptr(LrgWeaponDamage) got = NULL;

		g_object_get (game, "weapon-damage", &got, NULL);
		CHECK (got != NULL && got->kind == LRG_DAMAGE_KIND_PROJECTILE);
	}
	g_print ("self-test: ok\n");
	return 0;
}

/* ==========================================================================
 * main
 * ========================================================================== */

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError)         error = NULL;
	g_autoptr(ProcgenGame)    game = NULL;
	gboolean                  opt_self_test = FALSE;
	gboolean                  opt_license = FALSE;
	gint                      status;
	guint                     i;
	GOptionEntry entries[] = {
		{ "seed", 'S', 0, G_OPTION_ARG_INT64, &opt_seed, "Seed of the compound (default 1)", "N" },
		{ "view", 'v', 0, G_OPTION_ARG_STRING, &opt_view,
		  "Camera and script: overview, first-person (default), rockets, aftermath", "NAME" },
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot,
		  "Run fixed steps, save a PNG after --frames steps and exit", "PATH" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames, "Steps before --screenshot (default 240)", "N" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &opt_width, "Window width (default 1920)", "W" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &opt_height, "Window height (default 1080)", "H" },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test, "Generate, shoot and check headless", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
		{ NULL }
	};

	context = g_option_context_new ("- a generated destructible compound");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  destruction-procgen\n"
		"  destruction-procgen --seed 7\n"
		"  destruction-procgen --view overview --frames 30 --screenshot overview.png\n"
		"  destruction-procgen --view rockets --frames 330 --screenshot rockets.png\n"
		"  destruction-procgen --seed 2 --view aftermath --frames 400 --screenshot aftermath.png\n"
		"  destruction-procgen --self-test\n");
	if (!g_option_context_parse (context, &argc, &argv, &error))
	{
		g_printerr ("%s\n", error->message);
		return 1;
	}
	if (opt_license)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (opt_self_test)
		return self_test ();

	game = g_object_new (PROCGEN_TYPE_GAME, NULL);
	for (i = 0; opt_view != NULL && i < G_N_ELEMENTS (views); i++)
	{
		if (g_strcmp0 (views[i].name, opt_view) == 0)
		{
			game->view = &views[i];
			break;
		}
	}
	if (opt_view != NULL && i == G_N_ELEMENTS (views))
	{
		g_printerr ("destruction-procgen: unknown view %s\n", opt_view);
		return 1;
	}
	if (opt_frames < 1)
		opt_frames = 1;
	status = lrg_game_template_run (LRG_GAME_TEMPLATE (game), argc, argv);
	g_free (opt_view);
	g_free (opt_screenshot);
	return status;
}
