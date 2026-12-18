/* destruction-builder.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A build-and-destroy loop with libregnum's building and destruction
 * modules joined by LrgBuildingDestruction: every piece placed on a
 * build grid becomes a load-bearing member of one destructible
 * structure. The demo builds a hut (floor, four walls, roof) and a
 * watchtower (decks on posts) piece by piece, tries a deck where it
 * would float (the bridge's support rule, plugged into the placement
 * system, refuses it: the ghost is red), fires a cannon at the hut,
 * lets what lost its support fall, and repairs the damage in place: a
 * repaired piece keeps its part of the mesh, so the "mesh parts" figure
 * on screen grows only by the destroyed pieces that are placed again.
 *
 * The build grid holds one building per cell, so every build layer has
 * a grid of its own: floors and decks on the even levels, walls and
 * posts on the odd ones.
 *
 * Keys: mouse moves the placement ghost, left click places, 1-5 pick the
 * piece (floor, wall, roof, deck, post), Q/E rotate, [ and ] change the
 * level, X demolishes the piece under the ghost, F fires the cannon
 * where the mouse points, R repairs and rebuilds, right mouse drag /
 * arrows orbit, wheel zooms, Esc quits.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>

static const gchar *license_text =
	"destruction-builder - libregnum build-and-destroy example\n"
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

#define STEP (1.0 / 60.0)
#define GRID_W (16)        /* cells along world X */
#define GRID_H (12)        /* cells along world Z */
#define N_LEVELS (7)       /* floor, walls, floor, walls, floor, walls, floor */
#define SLAB (0.2)         /* thickness of floors, roofs and decks */
#define WALL (2.4)         /* height of walls and posts */

/* the scripted demo, in fixed-step frames */
#define FRAME_BUILD (10)       /* the first piece is placed */
#define FRAMES_PER_PIECE (6)   /* one piece every tenth of a second */
#define FRAME_PROBE (150)      /* the ghost tries a spot where a piece would float */
#define FRAME_SHOT (200)       /* the cannon fires */
#define FRAME_HIT (220)        /* the ball arrives */
#define FRAME_REPAIR (340)     /* the player repairs and rebuilds */
#define FRAME_END (460)        /* what the self-test runs to */

/* the pieces of the build menu */
typedef enum
{
	DEF_FLOOR,
	DEF_WALL,
	DEF_ROOF,
	DEF_DECK,
	DEF_POST,
	N_DEFS
} DefKind;

static const gchar *def_ids[N_DEFS] = { "floor", "wall", "roof", "deck", "post" };

/* surface and cut colours per piece */
static const guint8 def_surface[N_DEFS][4] = {
	{ 168, 166, 160, 255 },  /* floor: concrete */
	{ 172, 92, 70, 255 },    /* wall: brick */
	{ 150, 110, 70, 255 },   /* roof: wood */
	{ 160, 124, 82, 255 },   /* deck: wood */
	{ 126, 128, 134, 255 }   /* post: stone */
};
static const guint8 def_interior[N_DEFS][4] = {
	{ 120, 118, 112, 255 },
	{ 128, 62, 48, 255 },
	{ 196, 160, 110, 255 },
	{ 200, 166, 116, 255 },
	{ 92, 94, 100, 255 }
};

/* one placement of the script (and what is rebuilt after a hit) */
typedef struct
{
	guint       level;
	DefKind     def;
	gint        x;
	gint        y;
	LrgRotation rotation;
} Placement;

/* The hut stands on cells (2..5, 4..7): a 4 x 4 floor, four walls of
 * 3 x 1 cells as a pinwheel (each covers three cells of one side, the
 * next wall's end closes the corner) and a roof. The watchtower stands
 * on cells (10..12, 5..7): three storeys of a 3 x 3 deck on four posts,
 * and a deck on top. */
static const Placement plan[] = {
	{ 0, DEF_FLOOR, 2, 4, LRG_ROTATION_0 },
	{ 1, DEF_WALL, 2, 4, LRG_ROTATION_0 },
	{ 1, DEF_WALL, 5, 4, LRG_ROTATION_90 },
	{ 1, DEF_WALL, 3, 7, LRG_ROTATION_180 },
	{ 1, DEF_WALL, 2, 5, LRG_ROTATION_270 },
	{ 2, DEF_ROOF, 2, 4, LRG_ROTATION_0 },
	{ 0, DEF_DECK, 10, 5, LRG_ROTATION_0 },
	{ 1, DEF_POST, 10, 5, LRG_ROTATION_0 },
	{ 1, DEF_POST, 12, 5, LRG_ROTATION_0 },
	{ 1, DEF_POST, 12, 7, LRG_ROTATION_0 },
	{ 1, DEF_POST, 10, 7, LRG_ROTATION_0 },
	{ 2, DEF_DECK, 10, 5, LRG_ROTATION_0 },
	{ 3, DEF_POST, 10, 5, LRG_ROTATION_0 },
	{ 3, DEF_POST, 12, 5, LRG_ROTATION_0 },
	{ 3, DEF_POST, 12, 7, LRG_ROTATION_0 },
	{ 3, DEF_POST, 10, 7, LRG_ROTATION_0 },
	{ 4, DEF_DECK, 10, 5, LRG_ROTATION_0 },
	{ 5, DEF_POST, 10, 5, LRG_ROTATION_0 },
	{ 5, DEF_POST, 12, 5, LRG_ROTATION_0 },
	{ 5, DEF_POST, 12, 7, LRG_ROTATION_0 },
	{ 5, DEF_POST, 10, 7, LRG_ROTATION_0 },
	{ 6, DEF_DECK, 10, 5, LRG_ROTATION_0 }
};

/* a deck one storey up in front of the gap between hut and tower,
 * touching nothing (it meets the tower's deck along an edge only): what
 * the demo's ghost tries after the base is built. The grid would take
 * it (free cells); the support rule refuses it. */
static const Placement floating = { 2, DEF_DECK, 7, 8, LRG_ROTATION_0 };

/* where the cannon stands and what it aims at: the middle of the hut's
 * south wall (cells 3..5 of row 7, 1.4 m up, its outer face) */
static const gdouble cannon_at[3] = { 4.5, 1.2, 15.0 };
static const gdouble cannon_target[3] = { 4.5, 1.4, 8.3 };

/* the scene */
typedef struct
{
	LrgDynamicsWorld       *dynamics;
	LrgDestructionWorld    *destruction;
	LrgBuildingDestruction *bridge;
	LrgPlacementSystem     *placement;
	LrgBuildGrid           *grids[N_LEVELS];
	LrgBuildingDef         *defs[N_DEFS];
	GArray                 *lost;          /* Placement: destroyed pieces, to rebuild */
	guint                   destroyed;     /* pieces destroyed so far */
	guint                   repaired;      /* pieces repaired in place so far */
	guint                   placed;        /* script: placements made */
	gboolean                ball;          /* the cannonball is in the air */
	gdouble                 ball_pos[3];
	const gchar            *caption;
} Game;

/* def_kind_of:
 * Which menu piece a building is. */
static DefKind
def_kind_of (Game                *g,
             LrgBuildingInstance *instance)
{
	LrgBuildingDef *def = lrg_building_instance_get_definition (instance);
	guint           i;

	for (i = 0; i < N_DEFS; i++)
		if (g->defs[i] == def)
			return (DefKind) i;
	return DEF_FLOOR;
}

/* on_piece_joined:
 * A piece joined the structure: paint its part in its piece's colours. */
static void
on_piece_joined (LrgBuildingDestruction *bridge,
                 LrgBuildingInstance    *instance,
                 gpointer                user_data)
{
	Game                     *g = user_data;
	LrgDestructibleStructure *st = lrg_building_destruction_get_structure (bridge);
	DefKind                   kind = def_kind_of (g, instance);
	guint                     part;

	part = lrg_destructible_structure_get_member_part (st, lrg_building_destruction_get_member_name (bridge, instance));
	if (part != LRG_STRESS_SOLVER_NONE)
		lrg_destructible_mesh_set_colors (lrg_destructible_structure_get_mesh (st), part, def_surface[kind],
		                                  def_interior[kind]);
}

/* on_piece_destroyed:
 * A piece was shot away or fell: its cells are free again; remember
 * what stood there so that R can build it again. */
static void
on_piece_destroyed (LrgBuildingDestruction *bridge,
                    LrgBuildingInstance    *instance,
                    guint                   level,
                    gpointer                user_data)
{
	Game      *g = user_data;
	Placement  p;

	/* the building is no piece any more, but it still knows its cell
	 * and rotation; the signal says which level it stood on */
	p.level = level;
	p.def = def_kind_of (g, instance);
	p.x = lrg_building_instance_get_grid_x (instance);
	p.y = lrg_building_instance_get_grid_y (instance);
	p.rotation = lrg_building_instance_get_rotation (instance);
	g_array_append_val (g->lost, p);
	g->destroyed++;
}

/* on_piece_repaired:
 * A piece was repaired in place: the same part of the mesh, whole again
 * (it keeps its colours, nothing has to be painted). */
static void
on_piece_repaired (LrgBuildingDestruction *bridge,
                   LrgBuildingInstance    *instance,
                   gpointer                user_data)
{
	((Game *) user_data)->repaired++;
}

/* mesh_parts:
 * The parts of the structure's mesh: one per member that ever joined.
 * A repair does not add one. */
static guint
mesh_parts (Game *g)
{
	return lrg_destructible_mesh_get_part_count (
		lrg_destructible_structure_get_mesh (lrg_building_destruction_get_structure (g->bridge)));
}

static void
game_init (Game *g)
{
	const gfloat      up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat      gravity[3] = { 0.0f, -9.81f, 0.0f };
	const gchar      *materials[N_DEFS] = { "concrete", "brick", "wood", "wood", "stone" };
	guint             ground;
	guint             i;

	memset (g, 0, sizeof *g);
	g->dynamics = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (g->dynamics, gravity, NULL);
	lrg_dynamics_world_add_plane (g->dynamics, up, 0.0f, &ground, NULL);
	g->destruction = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (g->destruction, g->dynamics);
	g->lost = g_array_new (FALSE, FALSE, sizeof (Placement));
	g->caption = "";

	/* the bridge: 1 m cells from the world origin; at most two pieces
	 * join the structure per fixed step */
	g->bridge = lrg_building_destruction_new (g->destruction, "base");
	lrg_building_destruction_set_origin (g->bridge, 0.0, 0.0, 0.0);
	lrg_building_destruction_set_cell_size (g->bridge, 1.0);
	lrg_building_destruction_set_max_joins_per_step (g->bridge, 2);
	g_signal_connect (g->bridge, "piece-joined", G_CALLBACK (on_piece_joined), g);
	g_signal_connect (g->bridge, "piece-destroyed", G_CALLBACK (on_piece_destroyed), g);
	g_signal_connect (g->bridge, "piece-repaired", G_CALLBACK (on_piece_repaired), g);

	/* one grid per build layer. Even levels hold slabs, odd levels what
	 * stands on them: a slab level's base is the top of the walls
	 * below, a wall level's base the top of its slab. */
	for (i = 0; i < N_LEVELS; i++)
	{
		gdouble storey = (gdouble) (i / 2) * (SLAB + WALL);

		g->grids[i] = lrg_build_grid_new (GRID_W, GRID_H, 1.0);
		lrg_building_destruction_add_grid (g->bridge, g->grids[i], i, NULL);
		lrg_building_destruction_set_level_base (g->bridge, i, (i % 2) == 0 ? storey : storey + SLAB);
	}

	/* the build menu: a building definition (the footprint in cells)
	 * and the piece it is built as */
	for (i = 0; i < N_DEFS; i++)
	{
		g_autoptr(LrgBuildingPiece) piece = NULL;

		g->defs[i] = lrg_building_def_new (def_ids[i]);
		switch ((DefKind) i)
		{
		case DEF_FLOOR:
		case DEF_ROOF:
			lrg_building_def_set_size (g->defs[i], 4, 4);
			piece = lrg_building_piece_new (LRG_BUILDING_PIECE_FLOOR);
			piece->height = SLAB;
			piece->chunks = 12;
			break;
		case DEF_DECK:
			lrg_building_def_set_size (g->defs[i], 3, 3);
			piece = lrg_building_piece_new (LRG_BUILDING_PIECE_FLOOR);
			piece->height = SLAB;
			piece->chunks = 6;
			break;
		case DEF_WALL:
			lrg_building_def_set_size (g->defs[i], 3, 1);
			piece = lrg_building_piece_new (LRG_BUILDING_PIECE_BLOCK);
			piece->height = WALL;
			piece->chunks = 12;
			break;
		case DEF_POST:
		default:
			lrg_building_def_set_size (g->defs[i], 1, 1);
			piece = lrg_building_piece_new (LRG_BUILDING_PIECE_PILLAR);
			piece->height = WALL;
			piece->thickness = 0.5;
			piece->chunks = 3;
			break;
		}
		lrg_building_piece_set_material (piece, materials[i]);
		piece->seed = 3 + i;
		lrg_building_destruction_set_piece (g->bridge, def_ids[i], piece, NULL);
		lrg_building_destruction_add_def (g->bridge, g->defs[i]);
	}

	/* the placement system keeps the build cursor: definition, cell,
	 * rotation and whether the piece may go there. The bridge plugs its
	 * support rule into it (game_can_place () binds the level the
	 * cursor is on), so "valid" means: the grid takes the piece and the
	 * piece would rest on something. */
	g->placement = lrg_placement_system_new (g->grids[0]);
	lrg_building_destruction_bind_placement (g->bridge, g->placement, 0);
}

static void
game_clear (Game *g)
{
	guint i;

	if (g->bridge != NULL)
		lrg_destructible_mesh_release_gpu (
			lrg_destructible_structure_get_mesh (lrg_building_destruction_get_structure (g->bridge)));
	g_clear_object (&g->placement);
	g_clear_object (&g->bridge);
	for (i = 0; i < N_LEVELS; i++)
		g_clear_object (&g->grids[i]);
	for (i = 0; i < N_DEFS; i++)
		g_clear_object (&g->defs[i]);
	g_clear_pointer (&g->lost, g_array_unref);
	g_clear_object (&g->destruction);
	g_clear_object (&g->dynamics);
}

/* game_can_place:
 * The two rules of a placement, both answered by the placement system:
 * the level's grid takes the piece (free cells, inside the grid) and,
 * through the bridge's binding, the piece would rest on something. One
 * placement system serves every level: its grid and the level the
 * support rule asks about follow the cursor. Leaves the system in
 * placement mode. */
static gboolean
game_can_place (Game            *g,
                const Placement *p)
{
	lrg_placement_system_set_grid (g->placement, g->grids[p->level]);
	lrg_building_destruction_bind_placement (g->bridge, g->placement, p->level);
	if (!lrg_placement_system_start_placement (g->placement, g->defs[p->def]))
		return FALSE;
	lrg_placement_system_set_rotation (g->placement, p->rotation);
	lrg_placement_system_set_grid_position (g->placement, p->x, p->y);
	return lrg_placement_system_is_valid (g->placement);
}

/* game_place:
 * Places a piece when both rules allow it. The building goes onto the
 * level's grid; the bridge follows the grid and queues it to join the
 * structure. (Placed on the grid directly rather than with
 * lrg_placement_system_confirm(), which keeps a reference of its own to
 * the building it creates.) */
static gboolean
game_place (Game            *g,
            const Placement *p)
{
	g_autoptr(LrgBuildingInstance) instance = NULL;
	gboolean                       ok = game_can_place (g, p);

	lrg_placement_system_cancel (g->placement);
	if (!ok)
		return FALSE;
	instance = lrg_building_instance_new (g->defs[p->def], p->x, p->y);
	lrg_building_instance_set_rotation (instance, p->rotation);
	return lrg_build_grid_place_building (g->grids[p->level], instance);
}

/* game_demolish:
 * Takes the piece on a cell away with the placement system; the bridge
 * sees the grid's signal and drops the member in place. */
static void
game_demolish (Game  *g,
               guint  level,
               gint   x,
               gint   y)
{
	lrg_placement_system_set_grid (g->placement, g->grids[level]);
	lrg_placement_system_demolish_at (g->placement, x, y);
}

/* game_fire:
 * The cannonball arrives: a blast where it hits. */
static void
game_fire (Game          *g,
           const gdouble *at)
{
	g_autoptr(LrgDamageEvent) ev = lrg_damage_event_new_explosion (at, 2.5, 1.0e6);

	lrg_destruction_world_apply_damage (g->destruction, ev, NULL);
}

/* game_repair:
 * Repairs every damaged piece that stands, lowest level first (in
 * place: the piece keeps its part of the mesh, so the mesh does not
 * grow), then builds the destroyed pieces again, in the order they were lost
 * (supporting pieces fall last, so the list is tried until nothing
 * more can be placed). Returns the pieces repaired or rebuilt. */
static guint
game_repair (Game *g)
{
	guint    done = 0;
	guint    level;
	guint    i;
	gboolean progress = TRUE;

	for (level = 0; level < N_LEVELS; level++)
	{
		g_autoptr(GPtrArray) all = lrg_build_grid_get_all_buildings (g->grids[level]);

		for (i = 0; i < all->len; i++)
		{
			LrgBuildingInstance *instance = g_ptr_array_index (all, i);

			if (lrg_building_destruction_is_joined (g->bridge, instance) &&
			    lrg_building_destruction_get_integrity (g->bridge, instance) < 1.0 &&
			    lrg_building_destruction_repair (g->bridge, instance, NULL))
				done++;
		}
	}
	while (progress && g->lost->len > 0)
	{
		progress = FALSE;
		for (i = 0; i < g->lost->len; i++)
		{
			Placement p = g_array_index (g->lost, Placement, i);

			if (game_place (g, &p))
			{
				g_array_remove_index (g->lost, i);
				progress = TRUE;
				done++;
				break;
			}
		}
	}
	return done;
}

/* game_step:
 * One fixed step: physics, destruction, then the bridge (destroyed
 * pieces leave, queued pieces join). */
static void
game_step (Game *g)
{
	lrg_dynamics_world_step (g->dynamics, (gfloat) STEP, NULL, NULL);
	lrg_destruction_world_step (g->destruction, STEP);
	lrg_building_destruction_step (g->bridge);
}

/* game_script:
 * The demo's events at a fixed-step frame: build piece by piece, fire,
 * repair. Returns the placement whose ghost shows (NULL: none). */
static const Placement *
game_script (Game  *g,
             guint  frame)
{
	const Placement *ghost = NULL;

	/* building: one piece every FRAMES_PER_PIECE frames; until then the
	 * next piece shows as the ghost */
	if (g->placed < G_N_ELEMENTS (plan))
	{
		guint due = FRAME_BUILD + g->placed * FRAMES_PER_PIECE;

		g->caption = "build mode: every piece placed on the grid joins the structure and bonds to what it touches";
		if (frame >= due)
		{
			game_place (g, &plan[g->placed]);
			g->placed++;
		}
		if (g->placed < G_N_ELEMENTS (plan))
			ghost = &plan[g->placed];
		return ghost;
	}

	if (frame < FRAME_PROBE)
		g->caption = "built: a hut and a watchtower, one destructible structure";
	else if (frame < FRAME_SHOT)
	{
		/* the cursor tries a deck in mid-air */
		g->caption = "a deck that would float: the grid has room, the support rule says no (red ghost)";
		ghost = &floating;
	}
	else if (frame < FRAME_HIT)
	{
		/* the ball flies from the cannon to the wall */
		gdouble t = (gdouble) (frame - FRAME_SHOT) / (gdouble) (FRAME_HIT - FRAME_SHOT);
		guint   a;

		g->caption = "a cannon fires at the hut";
		g->ball = TRUE;
		for (a = 0; a < 3; a++)
			g->ball_pos[a] = cannon_at[a] + t * (cannon_target[a] - cannon_at[a]);
		/* a little arc */
		g->ball_pos[1] += 1.2 * 4.0 * t * (1.0 - t);
	}
	else if (frame == FRAME_HIT)
	{
		g->ball = FALSE;
		game_fire (g, cannon_target);
		g->caption = "hit: the wall is gone, its grid cells are free, what it carried falls";
	}
	else if (frame == FRAME_REPAIR)
	{
		game_repair (g);
		g->caption = "repaired: damaged pieces restored in place (no new mesh part), destroyed pieces placed again";
	}
	return ghost;
}

/* worst_integrity:
 * The lowest integrity of the pieces that stand (1 when none). */
static gdouble
worst_integrity (Game *g)
{
	gdouble worst = 1.0;
	guint   level;
	guint   i;

	for (level = 0; level < N_LEVELS; level++)
	{
		g_autoptr(GPtrArray) all = lrg_build_grid_get_all_buildings (g->grids[level]);

		for (i = 0; i < all->len; i++)
		{
			LrgBuildingInstance *instance = g_ptr_array_index (all, i);

			if (lrg_building_destruction_has_instance (g->bridge, instance))
				worst = MIN (worst, lrg_building_destruction_get_integrity (g->bridge, instance));
		}
	}
	return worst;
}

/* ==========================================================================
 * Self-test: the scripted demo without a window
 * ========================================================================== */

static gint
self_test (void)
{
	Game    g;
	guint   frame;
	guint   pieces_built = 0;
	guint   pieces_hit = 0;
	guint   parts_hit = 0;
	guint   lost_hit = 0;
	gdouble worst_hit = 1.0;
	gint    result = 0;

	game_init (&g);
	for (frame = 0; frame < FRAME_END; frame++)
	{
		const Placement *ghost = game_script (&g, frame);

		game_step (&g);
		if (frame == FRAME_PROBE)
		{
			/* the floating deck: the grid alone would take it, the
			 * placement system (with the bridge's rule) refuses it,
			 * and a piece of the plan is still accepted where it is
			 * supported */
			gboolean grid_ok = lrg_build_grid_can_place (g.grids[floating.level], g.defs[floating.def], floating.x,
			                                             floating.y, floating.rotation);
			gboolean valid = ghost != NULL && game_can_place (&g, ghost);
			Placement beside = { 0, DEF_POST, 14, 1, LRG_ROTATION_0 };
			gboolean  ground_ok;

			lrg_placement_system_cancel (g.placement);
			ground_ok = game_can_place (&g, &beside);
			lrg_placement_system_cancel (g.placement);
			if (ghost != &floating || !grid_ok || valid || !ground_ok)
			{
				g_printerr ("self-test: the floating deck was not refused (grid %d, valid %d, ground %d)\n", grid_ok,
				            valid, ground_ok);
				result = 1;
			}
		}
		if (frame == FRAME_SHOT - 1)
		{
			/* everything was built, joined and stands whole */
			pieces_built = lrg_building_destruction_get_piece_count (g.bridge);
			if (pieces_built != G_N_ELEMENTS (plan) || lrg_building_destruction_get_pending_count (g.bridge) != 0 ||
			    worst_integrity (&g) < 1.0 || g.destroyed != 0)
			{
				g_printerr ("self-test: the base was not built whole (%u pieces, %u destroyed)\n", pieces_built,
				            g.destroyed);
				result = 1;
			}
		}
		if (frame == FRAME_REPAIR - 1)
		{
			pieces_hit = lrg_building_destruction_get_piece_count (g.bridge);
			worst_hit = worst_integrity (&g);
			parts_hit = mesh_parts (&g);
			lost_hit = g.lost->len;
		}
	}

	/* the shot destroyed the south wall (its cells were free) and
	 * damaged what stood round it */
	if (g.destroyed == 0 || pieces_hit >= pieces_built || worst_hit >= 1.0)
	{
		g_printerr ("self-test: the shot destroyed nothing (%u destroyed, %u pieces, worst %.2f)\n", g.destroyed,
		            pieces_hit, worst_hit);
		result = 1;
	}
	/* the repair gave the whole base back, and it stands */
	if (lrg_building_destruction_get_piece_count (g.bridge) != G_N_ELEMENTS (plan) || g.lost->len != 0 ||
	    lrg_building_destruction_get_pending_count (g.bridge) != 0 || worst_integrity (&g) < 1.0)
	{
		g_printerr ("self-test: the repair did not give the base back (%u pieces, %u lost, worst %.2f)\n",
		            lrg_building_destruction_get_piece_count (g.bridge), g.lost->len, worst_integrity (&g));
		result = 1;
	}
	/* the repair restored pieces in place: the mesh has one part more
	 * for every destroyed piece that was placed again, none for the
	 * repaired ones */
	if (g.repaired == 0 || mesh_parts (&g) != parts_hit + lost_hit)
	{
		g_printerr ("self-test: the repair grew the mesh (%u repaired, %u parts before, %u after, %u rebuilt)\n",
		            g.repaired, parts_hit, mesh_parts (&g), lost_hit);
		result = 1;
	}
	game_clear (&g);
	if (result == 0)
		g_print ("self-test: ok\n");
	return result;
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

/* draw_ground:
 * The build area: a plane with the grid's cell lines on it. */
static void
draw_ground (void)
{
	Color line = { 70, 92, 58, 255 };
	gint  i;

	DrawPlane ((Vector3) { GRID_W * 0.5f, -0.01f, GRID_H * 0.5f }, (Vector2) { 80.0f, 80.0f },
	           (Color) { 96, 122, 72, 255 });
	DrawPlane ((Vector3) { GRID_W * 0.5f, 0.0f, GRID_H * 0.5f }, (Vector2) { (gfloat) GRID_W, (gfloat) GRID_H },
	           (Color) { 112, 136, 84, 255 });
	for (i = 0; i <= GRID_W; i++)
		DrawLine3D ((Vector3) { (gfloat) i, 0.01f, 0.0f }, (Vector3) { (gfloat) i, 0.01f, (gfloat) GRID_H }, line);
	for (i = 0; i <= GRID_H; i++)
		DrawLine3D ((Vector3) { 0.0f, 0.01f, (gfloat) i }, (Vector3) { (gfloat) GRID_W, 0.01f, (gfloat) i }, line);
}

/* draw_ghost:
 * The piece a placement would build: its box from the bridge, green
 * when the placement is allowed, red when not. */
static void
draw_ghost (Game            *g,
            const Placement *p,
            gboolean         allowed)
{
	gdouble lo[3];
	gdouble hi[3];
	Vector3 centre;
	Vector3 size;
	Color   fill = allowed ? (Color) { 90, 220, 120, 110 } : (Color) { 235, 60, 50, 150 };
	Color   edge = allowed ? (Color) { 200, 255, 210, 255 } : (Color) { 255, 190, 180, 255 };

	lrg_building_destruction_get_piece_bounds (g->bridge, g->defs[p->def], p->x, p->y, p->rotation, p->level, lo, hi);
	centre = (Vector3) { (gfloat) (0.5 * (lo[0] + hi[0])), (gfloat) (0.5 * (lo[1] + hi[1])),
	                     (gfloat) (0.5 * (lo[2] + hi[2])) };
	size = (Vector3) { (gfloat) (hi[0] - lo[0]), (gfloat) (hi[1] - lo[1]), (gfloat) (hi[2] - lo[2]) };
	DrawCubeV (centre, size, fill);
	DrawCubeWiresV (centre, size, edge);
}

/* draw_cannon:
 * A barrel on a block, and the ball while it flies. */
static void
draw_cannon (Game *g)
{
	Vector3 base = { (gfloat) cannon_at[0], 0.4f, (gfloat) cannon_at[2] };

	DrawCubeV (base, (Vector3) { 1.0f, 0.8f, 1.4f }, (Color) { 92, 66, 44, 255 });
	DrawCylinderEx ((Vector3) { base.x, 1.0f, base.z + 0.5f }, (Vector3) { base.x, 1.3f, base.z - 1.4f }, 0.26f, 0.2f,
	                16, (Color) { 46, 48, 54, 255 });
	if (g->ball)
		DrawSphere ((Vector3) { (gfloat) g->ball_pos[0], (gfloat) g->ball_pos[1], (gfloat) g->ball_pos[2] }, 0.22f,
		            (Color) { 24, 24, 28, 255 });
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
	g_autoptr(GrlWindow)      window = NULL;
	g_autoptr(LrgCamera3D)    camera = NULL;
	g_autoptr(LrgLightSet)    lights = NULL;
	g_autoptr(LrgSkyDome)     sky = NULL;
	g_autofree gchar         *opt_screenshot = NULL;
	gint                      opt_frames = 120;
	gint                      opt_width = 1920;
	gint                      opt_height = 1080;
	gboolean                  opt_self_test = FALSE;
	gboolean                  opt_license = FALSE;
	gboolean                  opt_demo = FALSE;
	gboolean                  opt_unlit = FALSE;
	Game                      game;
	Placement                 cursor = { 0, DEF_FLOOR, 0, 0, LRG_ROTATION_0 };
	gfloat                    target[3] = { 7.5f, 2.8f, 6.5f };
	gfloat                    yaw = 0.5f;
	gfloat                    pitch = 0.36f;
	gfloat                    distance = 19.0f;
	guint                     frame = 0;
	gboolean                  shader_set = FALSE;
	RenderTexture2D           shot = { 0 };
	GOptionEntry entries[] = {
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot,
		  "Run the scripted demo in fixed steps, save a PNG after --frames frames and exit", "PATH" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames, "Frames before --screenshot (default 120)", "N" },
		{ "demo", 'd', 0, G_OPTION_ARG_NONE, &opt_demo, "Play the scripted demo (build, shot, repair), then hand over",
		  NULL },
		{ "width", 0, 0, G_OPTION_ARG_INT, &opt_width, "Window width (default 1920)", "W" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &opt_height, "Window height (default 1080)", "H" },
		{ "unlit", 0, 0, G_OPTION_ARG_NONE, &opt_unlit, "Draw without the light set", NULL },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test, "Run the scripted demo headless and check it", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
		{ NULL }
	};

	context = g_option_context_new ("- build, destroy, repair");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  destruction-builder                  build by hand on an empty site\n"
		"  destruction-builder --demo           watch the hut and the tower being built, shot and repaired\n"
		"  destruction-builder --frames 32 --screenshot build.png\n"
		"  destruction-builder --frames 146 --screenshot built.png\n"
		"  destruction-builder --frames 180 --screenshot unsupported.png\n"
		"  destruction-builder --frames 300 --screenshot hit.png\n"
		"  destruction-builder --frames 440 --screenshot repaired.png\n"
		"  destruction-builder --self-test\n");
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
	if (opt_screenshot != NULL)
		opt_demo = TRUE;

	game_init (&game);
	if (!opt_demo)
		game.caption = "build mode: click to place; pieces need the ground or another piece to rest on";

	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (opt_width, opt_height, "libregnum - destruction builder");
	grl_window_set_target_fps (window, 60);
	if (opt_screenshot != NULL)
		shot = LoadRenderTexture (opt_width, opt_height);
	camera = lrg_camera3d_new ();
	lrg_camera3d_set_fovy (camera, 50.0f);
	lights = lrg_light_set_new ();
	sky = lrg_sky_dome_new ();
	lrg_sky_dome_set_time_of_day (sky, 10.0f);
	{
		GrlVector3 sun;
		GrlColor   sun_color;
		GrlColor   amb = { 104, 108, 122, 255 };
		GrlVector3 dir;

		lrg_sky_dome_get_sun_direction (sky, &sun);
		lrg_sky_dome_get_sun_color (sky, &sun_color);
		dir.x = -sun.x;
		dir.y = -sun.y;
		dir.z = -sun.z;
		lrg_light_set_set_ambient (lights, &amb);
		lrg_light_set_set_directional (lights, &dir, &sun_color);
	}

	while (!grl_window_should_close (window))
	{
		LrgDestructibleMesh *mesh = lrg_destructible_structure_get_mesh (
			lrg_building_destruction_get_structure (game.bridge));
		const Placement     *ghost = NULL;
		gboolean             ghost_ok = TRUE;
		gfloat               eye[3];
		GrlVector3           cam;
		GrlColor             horizon;
		gboolean             scripted = opt_demo && frame <= FRAME_REPAIR;

		eye[0] = target[0] + distance * cosf (pitch) * sinf (yaw);
		eye[1] = target[1] + distance * sinf (pitch);
		eye[2] = target[2] + distance * cosf (pitch) * cosf (yaw);

		if (scripted)
		{
			ghost = game_script (&game, frame);
			if (ghost != NULL)
			{
				/* the ghost is green when the piece could be placed now */
				ghost_ok = game_can_place (&game, ghost);
				lrg_placement_system_cancel (game.placement);
			}
		}
		else if (opt_screenshot == NULL)
		{
			Camera3D rc = { 0 };
			Ray      ray;
			gdouble  base;
			guint    i;

			/* the camera */
			if (IsMouseButtonDown (MOUSE_BUTTON_RIGHT))
			{
				Vector2 md = GetMouseDelta ();

				yaw += md.x * 0.005f;
				pitch = CLAMP (pitch + md.y * 0.005f, 0.05f, 1.45f);
			}
			if (IsKeyDown (KEY_LEFT))
				yaw -= 0.02f;
			if (IsKeyDown (KEY_RIGHT))
				yaw += 0.02f;
			distance = CLAMP (distance * (1.0f - 0.1f * GetMouseWheelMove ()), 4.0f, 80.0f);

			/* the build menu */
			for (i = 0; i < N_DEFS; i++)
				if (IsKeyPressed (KEY_ONE + (gint) i))
					cursor.def = (DefKind) i;
			if (IsKeyPressed (KEY_E))
				cursor.rotation = (LrgRotation) (((gint) cursor.rotation + 90) % 360);
			if (IsKeyPressed (KEY_Q))
				cursor.rotation = (LrgRotation) (((gint) cursor.rotation + 270) % 360);
			if (IsKeyPressed (KEY_RIGHT_BRACKET) && cursor.level + 1 < N_LEVELS)
				cursor.level++;
			if (IsKeyPressed (KEY_LEFT_BRACKET) && cursor.level > 0)
				cursor.level--;

			/* the cursor: where the mouse ray meets the level's base */
			rc.position = (Vector3) { eye[0], eye[1], eye[2] };
			rc.target = (Vector3) { target[0], target[1], target[2] };
			rc.up = (Vector3) { 0.0f, 1.0f, 0.0f };
			rc.fovy = 50.0f;
			rc.projection = CAMERA_PERSPECTIVE;
			ray = GetScreenToWorldRay (GetMousePosition (), rc);
			base = lrg_building_destruction_get_level_base (game.bridge, cursor.level);
			if (ray.direction.y < -1.0e-4f)
			{
				gdouble t = (base - ray.position.y) / ray.direction.y;

				lrg_building_destruction_world_to_cell (game.bridge, ray.position.x + t * ray.direction.x,
				                                        ray.position.z + t * ray.direction.z, &cursor.x, &cursor.y);
			}
			ghost = &cursor;
			ghost_ok = game_can_place (&game, &cursor);
			lrg_placement_system_cancel (game.placement);

			if (IsMouseButtonPressed (MOUSE_BUTTON_LEFT) && ghost_ok)
				game_place (&game, &cursor);
			if (IsKeyPressed (KEY_X))
				game_demolish (&game, cursor.level, cursor.x, cursor.y);
			if (IsKeyPressed (KEY_R))
				game_repair (&game);
			if (IsKeyPressed (KEY_F))
			{
				/* the cannon fires where the mouse points */
				LrgRayHit hit;
				gfloat    o[3];
				gfloat    d[3];

				o[0] = ray.position.x; o[1] = ray.position.y; o[2] = ray.position.z;
				d[0] = ray.direction.x * 200.0f; d[1] = ray.direction.y * 200.0f; d[2] = ray.direction.z * 200.0f;
				if (lrg_dynamics_world_raycast (game.dynamics, o, d, 1.0f, LRG_PHYSICS_LAYERS_ALL, G_MAXUINT, &hit))
				{
					gdouble p[3] = { hit.point[0], hit.point[1], hit.point[2] };

					game_fire (&game, p);
				}
			}
		}

		game_step (&game);

		/* the structure joins the world with its first piece: light it
		 * once it is there */
		if (!shader_set && !opt_unlit && lrg_light_set_get_shader (lights) != NULL)
		{
			lrg_destructible_mesh_set_shader (mesh, lrg_light_set_get_shader (lights));
			shader_set = TRUE;
		}

		lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
		lrg_camera3d_set_target_xyz (camera, target[0], target[1], target[2]);
		lrg_sky_dome_get_horizon_color (sky, &horizon);

		grl_window_begin_drawing (window);
		/* a screenshot is drawn into a texture of exactly the size asked
		 * for: a headless display may give the window a smaller one */
		if (opt_screenshot != NULL)
			BeginTextureMode (shot);
		lrg_light_set_apply (lights, eye[0], eye[1], eye[2]);
		ClearBackground ((Color) { horizon.r, horizon.g, horizon.b, 255 });
		lrg_camera_begin (LRG_CAMERA (camera));
		cam.x = eye[0];
		cam.y = eye[1];
		cam.z = eye[2];
		lrg_sky_dome_draw (sky, &cam);
		draw_ground ();
		draw_cannon (&game);
		rlDrawRenderBatchActive ();
		lrg_destructible_mesh_draw (mesh);
		if (ghost != NULL)
		{
			/* translucent: after the opaque pieces */
			rlDrawRenderBatchActive ();
			draw_ghost (&game, ghost, ghost_ok);
		}
		lrg_camera_end (LRG_CAMERA (camera));

		/* the caption and the numbers. "mesh parts" is what a repair
		 * must not grow: one part per member that ever joined. */
		{
			const gchar *numbers = TextFormat ("pieces %u   joining %u   destroyed %u   to rebuild %u   "
			                                   "weakest piece %d%%   repaired in place %u   mesh parts %u",
			                                   lrg_building_destruction_get_piece_count (game.bridge),
			                                   lrg_building_destruction_get_pending_count (game.bridge),
			                                   game.destroyed, game.lost->len,
			                                   (gint) (100.0 * worst_integrity (&game) + 0.5), game.repaired,
			                                   mesh_parts (&game));
			gint         wide = MAX (MAX (MeasureText (game.caption, 22), MeasureText (numbers, 20)), 1100);

			DrawRectangle (12, 12, wide + 24, 96, (Color) { 0, 0, 0, 140 });
			DrawText (game.caption, 24, 20, 22, RAYWHITE);
			DrawText (numbers, 24, 50, 20, RAYWHITE);
		}
		if (scripted || opt_screenshot != NULL)
			DrawText ("scripted demo: build, a placement that is refused, cannon shot, repair", 24, 78, 18,
			          (Color) { 200, 200, 200, 255 });
		else
			DrawText (TextFormat ("%s  level %u  rot %d   click: place  1-5: piece  Q/E: rotate  [ ]: level  "
			                      "X: demolish  F: fire  R: repair",
			                      def_ids[cursor.def], cursor.level, (gint) cursor.rotation),
			          24, 78, 18, (Color) { 200, 200, 200, 255 });

		if (opt_screenshot != NULL && (gint) frame + 1 >= opt_frames)
		{
			Image image;

			EndTextureMode ();
			/* a render texture's rows run bottom to top */
			image = LoadImageFromTexture (shot.texture);
			ImageFlipVertical (&image);
			if (!ExportImage (image, opt_screenshot))
				g_printerr ("destruction-builder: could not write %s\n", opt_screenshot);
			UnloadImage (image);
			grl_window_end_drawing (window);
			break;
		}
		if (opt_screenshot != NULL)
			EndTextureMode ();
		grl_window_end_drawing (window);
		frame++;
	}

	if (opt_screenshot != NULL)
		UnloadRenderTexture (shot);
	game_clear (&game);
	return 0;
}
