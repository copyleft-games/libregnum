/* destruction-replication.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Authoritative destruction replication in one process, split screen.
 *
 * Left: the server's world. A house, a tower, a garden wall and a voxel
 * bunker are shelled there; an LrgMmoDestructionReplicator watches that
 * world.
 * Right: a client's own copy of the same level, fed only through the
 * pages the replicator builds for it, over a simulated line with
 * latency, loss and a byte budget (a page is simply asked for again
 * until its acknowledgement arrives). The client's copy follows a moment
 * later. Client A stands by the house and has a small interest radius:
 * the garden wall is out of its range and stays whole on its screen.
 * A second client joins late (J, or automatically at --join-frame): the
 * right view switches to it, and it catches up from snapshots. A
 * snapshot is self-contained: the bunker's carries its edited voxel
 * chunks, a fractured mesh's its rubble's debris records and exact
 * poses, so the late joiner equals the server as soon as its snapshots
 * are in, while the rubble still lies there.
 * A third client, C, shows the stronger property (0.18.1): a snapshot of
 * a fractured mesh also carries the dynamics world's contact state of
 * its rubble. C joins over a local link (M, or --mirror-frame) while the
 * rubble is still tumbling, takes the snapshots of that frame and no
 * page after them, and is the server's copy on every frame from its join
 * on: in flight, sliding, coming to rest, frozen and removed.
 *
 * Each side lists every destructible's revision and whether its state
 * checksum equals the server's, the pages and bytes that flowed, and
 * how many events and snapshots they carried.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>

static const gchar *license_text =
	"destruction-replication - libregnum authoritative destruction replication example\n"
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

#define STEP        (1.0 / 60.0)
#define ZONE        "town"
#define N_THINGS    (3)
#define REQUEST_EVERY (6)     /* frames between a client's page requests (10 Hz) */

#define BUNKER_ID   "bunker"
#define VOXEL_SIZE  (0.5f)    /* metres a voxel */

static const gchar *const thing_ids[N_THINGS] = { "house", "tower", "garden-wall" };

/* the bunker's voxel box (voxel coordinates): 8 x 6 x 4 voxels of half a
 * metre in front of the house's left half */
static const gint bunker_lo[3] = { -14, 0, 13 };
static const gint bunker_hi[3] = { -7, 5, 16 };
/* the box that is drawn and compared: the bunker and where its pieces
 * can come to lie */
static const gint bunker_view_lo[3] = { -22, 0, 5 };
static const gint bunker_view_hi[3] = { 1, 9, 24 };

/* ==========================================================================
 * The level: built the same way on the server and on every client
 * ========================================================================== */

typedef struct
{
	LrgDynamicsWorld     *dynamics;
	LrgDestructionWorld  *world;
	LrgDestructibleMesh  *things[N_THINGS];
	LrgVoxelWorld        *voxels;      /* the bunker's voxels */
	LrgVoxelDestructible *bunker;
	guint16               block_stone;
} Scene;

/* add_box:
 * One fractured box part: @half extents, centred at (x, y, z). */
static void
add_box (LrgDestructibleMesh    *mesh,
         LrgDestructionMaterial *material,
         gfloat                  hx,
         gfloat                  hy,
         gfloat                  hz,
         gfloat                  x,
         gfloat                  y,
         gfloat                  z,
         guint                   chunks,
         guint                   seed)
{
	g_autoptr(LrgFracture) f = lrg_fracture_new ();
	g_autoptr(GError)      error = NULL;
	const gfloat           half[3] = { hx, hy, hz };
	gfloat                 m[16];

	if (!lrg_fracture_set_box (f, half, &error))
		g_error ("box: %s", error->message);
	g_object_set (f, "pattern", LRG_FRACTURE_PATTERN_VORONOI, "chunk-count", chunks, "seed", seed,
	              "seed-mode", LRG_FRACTURE_SEED_GRID, "grid-jitter", 0.35f, NULL);
	if (!lrg_fracture_build (f, &error))
		g_error ("fracture: %s", error->message);
	lrg_math3d_identity (m);
	m[12] = x;
	m[13] = y;
	m[14] = z;
	if (lrg_destructible_mesh_add_part (mesh, f, material, m, &error) == LRG_STRESS_SOLVER_NONE)
		g_error ("part: %s", error->message);
}

/* scene_init:
 * A brick house (four walls and a concrete roof, 8 x 6 x 6 m), a stone
 * tower east of it, a garden wall to the west and a voxel bunker in
 * front, on a ground plane. Every seed is fixed, so two scenes are the
 * same level. */
static void
scene_init (Scene *scene)
{
	g_autoptr(LrgDestructionMaterial) brick = lrg_destruction_material_new_preset ("brick", NULL);
	g_autoptr(LrgDestructionMaterial) concrete = lrg_destruction_material_new_preset ("concrete", NULL);
	g_autoptr(LrgDestructionMaterial) stone = lrg_destruction_material_new_preset ("stone", NULL);
	const gfloat                      up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat                      gravity[3] = { 0.0f, -9.81f, 0.0f };
	const guint8                      roof[4] = { 0xb4, 0x5a, 0x46, 0xff };
	const guint8                      roof_in[4] = { 0x8a, 0x80, 0x78, 0xff };
	guint                             plane = 0;
	guint                             i;

	memset (scene, 0, sizeof (*scene));
	/* the rubble lies for the materials' own 20 s: a snapshot carries
	 * each piece's debris record, so a client that joins while it lies
	 * there holds the server's state at once */
	scene->dynamics = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (scene->dynamics, gravity, NULL);
	/* rough ground: rubble comes to rest instead of sliding on */
	lrg_dynamics_world_set_material (scene->dynamics, 0.0f, 0.9f, NULL);
	lrg_dynamics_world_add_plane (scene->dynamics, up, 0.0f, &plane, NULL);
	scene->world = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (scene->world, scene->dynamics);

	/* the house: walls 0.3 m thick whose faces lie on each other, so the
	 * parts bond; the roof rests on the wall tops */
	scene->things[0] = lrg_destructible_mesh_new (thing_ids[0]);
	add_box (scene->things[0], brick, 4.0f, 3.0f, 0.15f, 0.0f, 3.0f, 2.85f, 36, 11);
	add_box (scene->things[0], brick, 4.0f, 3.0f, 0.15f, 0.0f, 3.0f, -2.85f, 36, 12);
	add_box (scene->things[0], brick, 0.15f, 3.0f, 2.7f, -3.85f, 3.0f, 0.0f, 24, 13);
	add_box (scene->things[0], brick, 0.15f, 3.0f, 2.7f, 3.85f, 3.0f, 0.0f, 24, 14);
	add_box (scene->things[0], concrete, 4.0f, 0.125f, 3.0f, 0.0f, 6.125f, 0.0f, 20, 15);
	lrg_destructible_mesh_set_colors (scene->things[0], 4, roof, roof_in);
	g_object_set (scene->things[0], "strength-scale", 0.5, "max-breaks", 6u, NULL);

	scene->things[1] = lrg_destructible_mesh_new (thing_ids[1]);
	add_box (scene->things[1], stone, 0.8f, 4.0f, 0.8f, 8.0f, 4.0f, 0.0f, 22, 21);
	g_object_set (scene->things[1], "strength-scale", 0.1, NULL);

	scene->things[2] = lrg_destructible_mesh_new (thing_ids[2]);
	add_box (scene->things[2], brick, 0.15f, 1.2f, 3.0f, -12.0f, 1.2f, 0.0f, 24, 31);
	g_object_set (scene->things[2], "strength-scale", 0.2, NULL);

	for (i = 0; i < N_THINGS; i++)
	{
		g_autoptr(GError) error = NULL;

		if (!lrg_destruction_world_add (scene->world, LRG_DESTRUCTIBLE (scene->things[i]), &error))
			g_error ("add: %s", error->message);
	}

	/* the bunker: stone voxels on a strip of bedrock just under the
	 * ground. Its holes are edits of the voxel world. The level is built
	 * with set_voxel() and left like that (every chunk of it is marked
	 * modified): a snapshot carries the chunks the bunker's destructible
	 * edited and no others (0.18.1; 0.18.0 sent every modified chunk and
	 * the marks had to be cleared here) */
	{
		LrgVoxelBlockRegistry *registry;
		g_autoptr(GError)      error = NULL;
		guint16                bedrock;
		gint                   x;
		gint                   y;
		gint                   z;

		scene->voxels = lrg_voxel_world_new ();
		lrg_voxel_world_set_voxel_size (scene->voxels, VOXEL_SIZE);
		registry = lrg_voxel_world_get_registry (scene->voxels);
		scene->block_stone = lrg_voxel_block_registry_add (registry, "stone", NULL);
		bedrock = lrg_voxel_block_registry_add (registry, "bedrock", NULL);
		for (x = bunker_view_lo[0]; x <= bunker_view_hi[0]; x++)
			for (z = bunker_view_lo[2]; z <= bunker_view_hi[2]; z++)
				lrg_voxel_world_set_voxel (scene->voxels, x, -1, z, bedrock);
		for (x = bunker_lo[0]; x <= bunker_hi[0]; x++)
			for (y = bunker_lo[1]; y <= bunker_hi[1]; y++)
				for (z = bunker_lo[2]; z <= bunker_hi[2]; z++)
				{
					/* hollow, with a doorway in its front wall */
					gboolean shell = x == bunker_lo[0] || x == bunker_hi[0] || z == bunker_lo[2] ||
					                 z == bunker_hi[2] || y == bunker_hi[1];
					gboolean door = z == bunker_hi[2] && y <= 3 && x >= -12 && x <= -11;

					if (shell && !door)
						lrg_voxel_world_set_voxel (scene->voxels, x, y, z, scene->block_stone);
				}

		scene->bunker = lrg_voxel_destructible_new (BUNKER_ID, scene->voxels, stone);
		lrg_voxel_destructible_set_block_indestructible (scene->bunker, bedrock, TRUE);
		if (!lrg_destruction_world_add (scene->world, LRG_DESTRUCTIBLE (scene->bunker), &error))
			g_error ("add: %s", error->message);
	}
}

static void
scene_clear (Scene    *scene,
             gboolean  gpu)
{
	guint i;

	for (i = 0; i < N_THINGS; i++)
	{
		if (scene->things[i] != NULL && gpu)
			lrg_destructible_mesh_release_gpu (scene->things[i]);
	}
	if (scene->bunker != NULL && gpu)
		lrg_voxel_destructible_release_gpu (scene->bunker);
	g_clear_object (&scene->world);
	for (i = 0; i < N_THINGS; i++)
		g_clear_object (&scene->things[i]);
	g_clear_object (&scene->bunker);
	g_clear_object (&scene->voxels);
	g_clear_object (&scene->dynamics);
}

/* scene_step:
 * One fixed step: physics, then the destruction world. */
static void
scene_step (Scene *scene)
{
	lrg_dynamics_world_step (scene->dynamics, (gfloat) STEP, NULL, NULL);
	lrg_destruction_world_step (scene->world, STEP);
}

static guint64
thing_checksum (Scene *scene,
                guint  i)
{
	return lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (scene->things[i]));
}

/* bunker_equal:
 * Whether two scenes hold the same bunker: the destructible's own state
 * (damage map, pieces in flight) and the voxels it stands for. */
static gboolean
bunker_equal (Scene *a,
              Scene *b)
{
	return lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (a->bunker)) ==
	       lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (b->bunker)) &&
	       lrg_voxel_world_checksum (a->voxels) == lrg_voxel_world_checksum (b->voxels);
}

/* bunker_u32:
 * A little-endian u32 of a snapshot. */
static guint32
bunker_u32 (const guint8 *data,
            gsize         at)
{
	return (guint32) data[at] | ((guint32) data[at + 1] << 8) | ((guint32) data[at + 2] << 16) |
	       ((guint32) data[at + 3] << 24);
}

/* bunker_snapshot:
 * What the bunker's snapshot weighs now (the block a late joiner is
 * sent): all of it, the destructible's own state in it (the damage map
 * and the pieces in flight) and its chunk block, which names @chunks
 * edited chunks. @old_bytes is the same snapshot as 0.18.0 wrote it:
 * the voxel world's whole state in place of the chunk block, that is
 * every one of its @old_chunks modified chunks in the chunk's storage
 * form (lrg_voxel_chunk_to_bytes()). */
static void
bunker_snapshot (Scene *scene,
                 gsize *bytes,
                 gsize *state_bytes,
                 gsize *chunk_bytes,
                 guint *chunks,
                 gsize *old_bytes,
                 guint *old_chunks)
{
	g_autoptr(GBytes) snapshot = lrg_destructible_save_snapshot (LRG_DESTRUCTIBLE (scene->bunker));
	g_autoptr(GArray) modified = lrg_voxel_world_get_modified_chunks (scene->voxels);
	gsize             size = 0;
	const guint8     *data = g_bytes_get_data (snapshot, &size);
	gsize             world = 8 + 4;   /* the world state's edit counter and chunk count */
	guint             i;

	/* magic, version, then two length-prefixed blocks */
	*bytes = size;
	*state_bytes = bunker_u32 (data, 8);
	*chunk_bytes = bunker_u32 (data, 12 + *state_bytes);
	*chunks = lrg_voxel_destructible_get_edited_chunk_count (scene->bunker);
	for (i = 0; i + 2 < modified->len; i += 3)
	{
		LrgVoxelChunk    *chunk = lrg_voxel_world_get_chunk (scene->voxels, g_array_index (modified, gint, i),
		                                                     g_array_index (modified, gint, i + 1),
		                                                     g_array_index (modified, gint, i + 2));
		g_autoptr(GBytes) form = lrg_voxel_chunk_to_bytes (chunk, FALSE);

		/* three coordinates, a length, the chunk */
		world += 12 + 4 + g_bytes_get_size (form);
	}
	*old_bytes = size - *chunk_bytes + world;
	*old_chunks = modified->len / 3;
}

/* bunker_voxels:
 * How many stone voxels stand (or lie) in the bunker's view box. */
static guint
bunker_voxels (Scene *scene)
{
	guint n = 0;
	gint  x;
	gint  y;
	gint  z;

	for (x = bunker_view_lo[0]; x <= bunker_view_hi[0]; x++)
		for (y = bunker_view_lo[1]; y <= bunker_view_hi[1]; y++)
			for (z = bunker_view_lo[2]; z <= bunker_view_hi[2]; z++)
				if (lrg_voxel_world_get_voxel (scene->voxels, x, y, z) != 0)
					n++;
	return n;
}

/* debris_alive:
 * Loose pieces of the fractured meshes still managed in a scene. */
static guint
debris_alive (Scene *scene)
{
	return lrg_debris_manager_get_piece_count (lrg_destruction_world_get_debris_manager (scene->world));
}

/* debris_moving:
 * Loose pieces whose bodies are awake: rubble in flight, sliding or
 * rocking. */
static guint
debris_moving (Scene *scene)
{
	LrgDebrisManager  *debris = lrg_destruction_world_get_debris_manager (scene->world);
	g_autoptr(GArray)  ids = lrg_debris_manager_get_piece_ids (debris);
	guint              n = 0;
	guint              i;

	for (i = 0; i < ids->len; i++)
	{
		gboolean sleeping = TRUE;

		if (lrg_dynamics_world_get_sleeping (scene->dynamics,
		                                     lrg_debris_manager_get_piece_body (debris, g_array_index (ids, guint, i)),
		                                     &sleeping, NULL) && !sleeping)
			n++;
	}
	return n;
}

/* ==========================================================================
 * The line: latency, loss, a budget
 * ========================================================================== */

/* one message in flight */
typedef struct
{
	guint    due;          /* the frame it arrives at */
	GBytes  *page;         /* server -> client: a page; NULL for an acknowledgement */
	guint64  sequence;     /* client -> server: the acknowledged sequence */
} Packet;

typedef struct
{
	const gchar              *name;
	Scene                     scene;
	LrgMmoDestructionReplica *replica;
	guint64                   viewer;
	gdouble                   position[3];   /* where the player stands */
	gdouble                   radius;        /* interest radius */
	gboolean                  connected;
	GArray                   *down;          /* Packet: pages on their way */
	GArray                   *up;            /* Packet: acknowledgements on their way */
	guint                     pages_received;
	guint                     pages_lost;
	gsize                     bytes_received;
	gsize                     last_page_bytes;
	guint                     last_page_frame;
} Client;

typedef struct
{
	Scene                        scene;      /* the authoritative world */
	LrgMmoDestructionReplicator *replicator;
	Client                       clients[3]; /* A (from the start), B (joins late), C (joins mid-collapse) */
	guint                        frame;
	/* C, the mirror: joins at mirror_frame (0: only on request) over a
	 * local link and never asks for a page again */
	guint                        mirror_frame;
	gboolean                     mirror_joined;
	guint                        mirror_joined_at;   /* the frame of its snapshots */
	guint                        mirror_moving_at_join;
	guint                        mirror_frames;      /* frames since, all compared */
	guint                        mirror_moving_frames; /* of those: with rubble moving */
	guint                        mirror_parted_at;   /* first frame it differed (0: never) */
	guint                        latency;    /* frames, each way */
	guint                        loss;       /* percent */
	guint                        budget;     /* bytes a page */
	guint32                      rng;        /* the line's own generator */
	guint                        shells;
} Session;

static void
packet_clear (gpointer data)
{
	g_clear_pointer (&((Packet *) data)->page, g_bytes_unref);
}

/* line_roll:
 * A number 0 .. 99 from the line's generator (an LCG: the run is the
 * same every time). */
static guint
line_roll (Session *s)
{
	s->rng = s->rng * 1664525u + 1013904223u;
	return (s->rng >> 16) % 100u;
}

static void
client_init (Client      *client,
             const gchar *name,
             guint64      viewer,
             gdouble      x,
             gdouble      z,
             gdouble      radius)
{
	memset (client, 0, sizeof (*client));
	client->name = name;
	client->viewer = viewer;
	client->position[0] = x;
	client->position[2] = z;
	client->radius = radius;
	client->down = g_array_new (FALSE, TRUE, sizeof (Packet));
	client->up = g_array_new (FALSE, TRUE, sizeof (Packet));
	g_array_set_clear_func (client->down, packet_clear);
}

/* client_connect:
 * The client loads the level (its own copy, intact) and starts asking
 * for pages. */
static void
client_connect (Client *client)
{
	if (client->connected)
		return;
	scene_init (&client->scene);
	/* a replica never originates damage: debris landing on the client
	 * must not hurt anything there. The server's contact damage reaches
	 * it as events and snapshots like every other damage */
	g_object_set (client->scene.world, "contact-damage", FALSE, NULL);
	client->replica = lrg_mmo_destruction_replica_new (client->scene.world, ZONE);
	client->connected = TRUE;
}

static void
client_clear (Client   *client,
              gboolean  gpu)
{
	g_clear_object (&client->replica);
	if (client->connected)
		scene_clear (&client->scene, gpu);
	g_clear_pointer (&client->down, g_array_unref);
	g_clear_pointer (&client->up, g_array_unref);
	client->connected = FALSE;
}

static void
session_init (Session *s,
              guint    latency,
              guint    loss,
              guint    budget)
{
	memset (s, 0, sizeof (*s));
	scene_init (&s->scene);
	s->replicator = lrg_mmo_destruction_replicator_new (s->scene.world, ZONE);
	s->latency = latency;
	s->loss = loss;
	s->budget = budget;
	s->rng = 20261218u;
	/* A stands in front of the house and sees 9 m: the house and the
	 * tower, not the garden wall. B stands further west and sees 40 m */
	client_init (&s->clients[0], "client A", 1, 2.0, 6.0, 9.0);
	client_init (&s->clients[1], "client B (joined late)", 2, -10.0, 9.5, 40.0);
	/* C stands where B does and sees everything */
	client_init (&s->clients[2], "client C (joined mid-collapse)", 3, -10.0, 9.5, 40.0);
	client_connect (&s->clients[0]);
	lrg_mmo_destruction_replicator_set_focus (s->replicator, 1, "house");
	lrg_mmo_destruction_replicator_set_focus (s->replicator, 2, "house");
}

static void
session_clear (Session  *s,
               gboolean  gpu)
{
	client_clear (&s->clients[0], gpu);
	client_clear (&s->clients[1], gpu);
	client_clear (&s->clients[2], gpu);
	g_clear_object (&s->replicator);
	scene_clear (&s->scene, gpu);
}

/* shell:
 * A shell bursts on the server: queued, applied by the next step. */
static void
shell (Session *s,
       gdouble  x,
       gdouble  y,
       gdouble  z,
       gdouble  radius,
       gdouble  energy)
{
	const gdouble             p[3] = { x, y, z };
	g_autoptr(LrgDamageEvent) event = lrg_damage_event_new_explosion (p, radius, energy);

	if (event == NULL)
		return;
	event->seed = 0x5eed0000u + s->shells++;
	event->instigator = 77;
	lrg_destruction_world_queue_damage (s->scene.world, event, NULL);
}

/* script:
 * The scripted bombardment: the house's front, its corner, the tower,
 * the bunker, the garden wall, the house again. */
static void
script (Session *s)
{
	switch (s->frame)
	{
	case 40:  shell (s, -2.0, 1.4, 3.1, 2.2, 6.0e6); break;
	case 100: shell (s, 3.4, 2.0, 3.1, 2.4, 7.0e6); break;
	case 150: shell (s, 8.0, 5.6, 0.9, 1.8, 4.0e6); break;
	case 175: shell (s, -3.9, 1.7, 8.4, 1.7, 3.0e6); break;
	case 200: shell (s, -11.8, 1.0, 0.5, 2.0, 5.0e6); break;
	case 250: shell (s, 0.5, 4.6, 3.1, 2.4, 7.0e6); break;
	default:
		break;
	}
}

/* serve_client:
 * One client's share of a frame: deliver what is due on the line, ask
 * for a page every REQUEST_EVERY frames. */
static void
serve_client (Session *s,
              Client  *client)
{
	guint i;

	if (!client->connected)
		return;

	/* acknowledgements that reached the server (an acknowledgement of a
	 * page that is no longer pending is refused, harmlessly) */
	for (i = 0; i < client->up->len;)
	{
		Packet *packet = &g_array_index (client->up, Packet, i);

		if (packet->due > s->frame)
		{
			i++;
			continue;
		}
		lrg_mmo_destruction_replicator_acknowledge (s->replicator, client->viewer, packet->sequence, NULL);
		g_array_remove_index (client->up, i);
	}

	/* pages that reached the client: apply (a page seen before is a
	 * no-op), then acknowledge over the same bad line */
	for (i = 0; i < client->down->len;)
	{
		Packet           *packet = &g_array_index (client->down, Packet, i);
		g_autoptr(GError) error = NULL;
		guint64           sequence = 0;

		if (packet->due > s->frame)
		{
			i++;
			continue;
		}
		client->pages_received++;
		client->bytes_received += g_bytes_get_size (packet->page);
		client->last_page_bytes = g_bytes_get_size (packet->page);
		client->last_page_frame = s->frame;
		if (!lrg_mmo_destruction_replica_apply_bytes (client->replica, packet->page, &sequence, &error))
			g_printerr ("%s refused a page: %s\n", client->name, error->message);
		else if (line_roll (s) >= s->loss)
		{
			Packet ack = { 0, NULL, 0 };

			ack.due = s->frame + s->latency;
			ack.sequence = sequence;
			g_array_append_val (client->up, ack);
		}
		g_array_remove_index (client->down, i);
	}

	/* the request: the server builds the viewer's next page, or hands
	 * out the pending one again when its acknowledgement has not come */
	if (s->frame % REQUEST_EVERY == (guint) (client->viewer % REQUEST_EVERY))
	{
		g_autoptr(GError)   error = NULL;
		g_autoptr(GVariant) page = NULL;

		page = lrg_mmo_destruction_replicator_build_page (s->replicator, client->viewer,
		                                                  client->position[0], client->position[1],
		                                                  client->position[2], client->radius,
		                                                  s->budget, NULL, &error);
		if (page == NULL)
		{
			g_printerr ("build_page: %s\n", error->message);
			return;
		}
		if (line_roll (s) < s->loss)
		{
			client->pages_lost++;
			return;
		}
		{
			Packet packet = { 0, NULL, 0 };

			packet.due = s->frame + s->latency;
			packet.page = g_variant_get_data_as_bytes (page);
			g_array_append_val (client->down, packet);
		}
	}
}

static guint in_sync (Session *s,
                      Client  *client,
                      guint   *in_range);

/* mirror_join:
 * C connects over a local link: no latency, no loss, no budget to speak
 * of. It is handed pages until one carries nothing, which is this very
 * frame, and from then on it asks for none. What it holds is the
 * server's world of this frame: every destructible's state, the rubble's
 * debris records and exact poses, and the dynamics world's contact state
 * of the rubble that is still moving. */
static void
mirror_join (Session *s)
{
	Client *c = &s->clients[2];
	guint   grace = 0;
	guint   guard;

	if (s->mirror_joined)
		return;
	client_connect (c);
	/* a joiner is to get states, not the last hits: for a short while
	 * after a hit (the event grace) the replicator would still send a new
	 * viewer the hit's events, to be applied to a copy that never saw the
	 * collapse begin. The grace is switched off for C's pages only */
	g_object_get (s->replicator, "event-grace", &grace, NULL);
	g_object_set (s->replicator, "event-grace", 0u, NULL);
	for (guard = 0; guard < 64; guard++)
	{
		g_autoptr(GError)   error = NULL;
		g_autoptr(GVariant) page = NULL;
		g_autoptr(GBytes)   wire = NULL;
		gboolean            more = FALSE;
		guint64             sequence = 0;
		guint64             snapshots_before = 0;
		guint64             snapshots_after = 0;
		guint64             events_before = 0;
		guint64             events_after = 0;

		page = lrg_mmo_destruction_replicator_build_page (s->replicator, c->viewer, c->position[0], c->position[1],
		                                                  c->position[2], c->radius, LRG_MMO_DESTRUCTION_MAX_BUDGET,
		                                                  &more, &error);
		if (page == NULL)
		{
			g_printerr ("build_page: %s\n", error->message);
			break;
		}
		wire = g_variant_get_data_as_bytes (page);
		lrg_mmo_destruction_replica_get_counters (c->replica, NULL, &events_before, &snapshots_before, NULL);
		if (!lrg_mmo_destruction_replica_apply_bytes (c->replica, wire, &sequence, &error))
		{
			g_printerr ("%s refused a page: %s\n", c->name, error->message);
			break;
		}
		lrg_mmo_destruction_replica_get_counters (c->replica, NULL, &events_after, &snapshots_after, NULL);
		c->pages_received++;
		c->bytes_received += g_bytes_get_size (wire);
		c->last_page_bytes = g_bytes_get_size (wire);
		c->last_page_frame = s->frame;
		lrg_mmo_destruction_replicator_acknowledge (s->replicator, c->viewer, sequence, NULL);
		if (!more && events_after == events_before && snapshots_after == snapshots_before)
			break;
	}
	g_object_set (s->replicator, "event-grace", grace, NULL);
	s->mirror_joined = TRUE;
	s->mirror_joined_at = s->frame;
	s->mirror_moving_at_join = debris_moving (&s->scene);
}

/* session_step:
 * One frame of the whole session: the server simulates and notes what
 * moved; the line carries pages and acknowledgements; every client
 * simulates its own copy (pieces fall there too, between corrections). */
static void
session_step (Session *s)
{
	guint i;

	script (s);
	scene_step (&s->scene);
	/* after every step the server notes what moved without being hit:
	 * a destructible whose pieces are in flight gets a new revision, and
	 * viewers are sent its state as it is now. A hit on something at
	 * rest still travels first as its 128-byte event (the replicator's
	 * event grace): the client sees the hit at once and simulates the
	 * collapse on its own copy until a snapshot corrects it */
	lrg_mmo_destruction_replicator_refresh (s->replicator);

	for (i = 0; i < 2; i++)
	{
		serve_client (s, &s->clients[i]);
		if (s->clients[i].connected)
			scene_step (&s->clients[i].scene);
	}

	/* C: once it has joined it only simulates, frame for frame with the
	 * server, and is compared with it every frame. The frame it joins it
	 * takes the server's world as it is after this frame's step */
	if (s->mirror_joined)
	{
		guint in_range = 0;

		scene_step (&s->clients[2].scene);
		s->mirror_frames++;
		if (debris_moving (&s->scene) > 0)
			s->mirror_moving_frames++;
		if (s->mirror_parted_at == 0 && in_sync (s, &s->clients[2], &in_range) != in_range)
			s->mirror_parted_at = s->frame;
	}
	else if (s->mirror_frame > 0 && s->frame == s->mirror_frame)
	{
		mirror_join (s);
	}
	s->frame++;
}

/* in_sync:
 * How many of the destructibles in a client's range have the server's
 * state checksum (the bunker: and the server's voxels). */
static guint
in_sync (Session *s,
         Client  *client,
         guint   *in_range)
{
	guint n = 0;
	guint i;

	*in_range = 0;
	for (i = 0; i < N_THINGS; i++)
	{
		gdouble lo[3];
		gdouble hi[3];
		gdouble d2 = 0.0;
		guint   k;

		lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (s->scene.things[i]), lo, hi);
		for (k = 0; k < 3; k++)
		{
			gdouble d = client->position[k] < lo[k] ? lo[k] - client->position[k]
			            : (client->position[k] > hi[k] ? client->position[k] - hi[k] : 0.0);

			d2 += d * d;
		}
		if (d2 > client->radius * client->radius)
			continue;
		(*in_range)++;
		if (thing_checksum (&s->scene, i) == thing_checksum (&client->scene, i))
			n++;
	}
	/* the bunker's bounds are its whole voxel world: always in range */
	(*in_range)++;
	if (bunker_equal (&s->scene, &client->scene))
		n++;
	return n;
}

/* ==========================================================================
 * Self-test: the session without a window
 * ========================================================================== */

#define CHECK(cond) \
	G_STMT_START { \
		if (!(cond)) \
		{ \
			g_printerr ("self-test: failed: %s (line %d)\n", #cond, __LINE__); \
			session_clear (&s, FALSE); \
			return 1; \
		} \
	} G_STMT_END

static gint
self_test (void)
{
	Session s;
	guint64 pages = 0;
	guint64 events = 0;
	guint64 snapshots = 0;
	guint64 encodings = 0;
	guint64 bytes = 0;
	guint64 applied_events = 0;
	guint64 applied_snapshots = 0;
	guint   in_range = 0;
	guint   intact;
	guint   caught = 0;
	guint   i;

	/* a bad line: 0.2 s each way, one packet in five lost, 16 KiB pages */
	session_init (&s, 12, 20, 16384);
	/* C joins at frame 262: the last shell burst 12 frames ago and what
	 * it broke off the house is in the air */
	s.mirror_frame = 262;
	intact = bunker_voxels (&s.scene);
	for (i = 0; i < 300; i++)
		session_step (&s);
	/* C took snapshots only, of rubble that was moving, and holds the
	 * server's world on the frame it joined and on every frame since */
	{
		guint64 c_events = 99;
		guint64 c_snapshots = 0;

		CHECK (s.mirror_joined && s.mirror_joined_at == 262);
		CHECK (s.mirror_moving_at_join >= 4);
		lrg_mmo_destruction_replica_get_counters (s.clients[2].replica, NULL, &c_events, &c_snapshots, NULL);
		CHECK (c_events == 0);
		CHECK (c_snapshots == N_THINGS + 1);
		CHECK (in_sync (&s, &s.clients[2], &in_range) == in_range);
		CHECK (in_range == 4);
		CHECK (s.mirror_parted_at == 0);
		CHECK (debris_alive (&s.clients[2].scene) == debris_alive (&s.scene));
	}
	/* the shelling did something, and the client saw it happen */
	CHECK (lrg_mmo_destruction_replicator_get_revision (s.replicator, "house") > 0);
	CHECK (lrg_mmo_destruction_replica_get_revision (s.clients[0].replica, "house") > 0);
	CHECK (lrg_destructible_mesh_count_chunks (s.clients[0].scene.things[0], LRG_DESTRUCTION_CHUNK_ATTACHED) <
	       lrg_destructible_mesh_get_chunk_count (s.clients[0].scene.things[0]));
	CHECK (bunker_voxels (&s.scene) < intact);
	CHECK (lrg_mmo_destruction_replica_get_revision (s.clients[0].replica, BUNKER_ID) > 0);

	/* everything comes to rest; the client converges on what it can see
	 * while the rubble still lies there (it is cleared after 20 s) */
	for (i = 0; i < 400; i++)
		session_step (&s);
	CHECK (debris_alive (&s.scene) > 0);
	CHECK (in_sync (&s, &s.clients[0], &in_range) == in_range);
	CHECK (in_range == 3);
	CHECK (bunker_voxels (&s.clients[0].scene) == bunker_voxels (&s.scene));
	/* the garden wall is out of A's range: broken on the server, whole here */
	CHECK (thing_checksum (&s.scene, 2) != thing_checksum (&s.clients[0].scene, 2));
	CHECK (lrg_mmo_destruction_replica_get_revision (s.clients[0].replica, "garden-wall") == 0);

	/* B joins now, long after the last shell, into a town full of
	 * rubble. Its snapshots arrive within a second or two over the bad
	 * line, and the frame the last one is in, B holds the server's world:
	 * every state checksum, the bunker's voxels, and as much rubble with
	 * the same ages (a snapshot carries the debris records and the edited
	 * voxel chunks) */
	client_connect (&s.clients[1]);
	for (i = 0; i < 240 && caught == 0; i++)
	{
		guint k;
		guint have = 0;

		session_step (&s);
		for (k = 0; k < N_THINGS; k++)
			if (lrg_mmo_destruction_replica_get_revision (s.clients[1].replica, thing_ids[k]) ==
			    lrg_mmo_destruction_replicator_get_revision (s.replicator, thing_ids[k]))
				have++;
		if (lrg_mmo_destruction_replica_get_revision (s.clients[1].replica, BUNKER_ID) ==
		    lrg_mmo_destruction_replicator_get_revision (s.replicator, BUNKER_ID))
			have++;
		if (have == N_THINGS + 1)
			caught = i + 1;
	}
	CHECK (caught > 0);
	CHECK (in_sync (&s, &s.clients[1], &in_range) == in_range);
	CHECK (in_range == 4);
	CHECK (bunker_voxels (&s.clients[1].scene) == bunker_voxels (&s.scene));
	CHECK (bunker_voxels (&s.clients[1].scene) < intact);
	CHECK (debris_alive (&s.scene) > 0);
	CHECK (debris_alive (&s.clients[1].scene) == debris_alive (&s.scene));
	/* and it stays that way without waiting for the rubble to go */
	for (i = 0; i < 200; i++)
	{
		session_step (&s);
		CHECK (in_sync (&s, &s.clients[1], &in_range) == in_range);
	}
	CHECK (debris_alive (&s.scene) > 0);
	lrg_mmo_destruction_replica_get_counters (s.clients[1].replica, NULL, &applied_events, &applied_snapshots, NULL);
	CHECK (applied_snapshots >= 4);

	/* C, all the while: not one page after its join, and never a frame
	 * off the server, through the rubble's motion (a second and more of
	 * it) and its rest */
	{
		guint64 c_events = 99;
		guint64 c_snapshots = 0;

		lrg_mmo_destruction_replica_get_counters (s.clients[2].replica, NULL, &c_events, &c_snapshots, NULL);
		CHECK (c_events == 0 && c_snapshots == N_THINGS + 1);
		CHECK (s.mirror_parted_at == 0);
		CHECK (s.mirror_frames >= 600);
		CHECK (s.mirror_moving_frames >= 60);
		CHECK (in_sync (&s, &s.clients[2], &in_range) == in_range && in_range == 4);
		CHECK (debris_alive (&s.clients[2].scene) == debris_alive (&s.scene));
	}

	lrg_mmo_destruction_replicator_get_counters (s.replicator, &pages, &events, &snapshots, &encodings, &bytes);
	CHECK (pages > 0 && events > 0 && snapshots > 0 && encodings > 0 && bytes > 0);
	g_print ("self-test: %" G_GUINT64_FORMAT " pages, %" G_GUINT64_FORMAT " bytes, %" G_GUINT64_FORMAT
	         " events, %" G_GUINT64_FORMAT " snapshots (%" G_GUINT64_FORMAT " encodings); the late joiner was in sync "
	         "%u frames after it connected, with %u pieces of rubble alive\n",
	         pages, bytes, events, snapshots, encodings, caught, debris_alive (&s.scene));
	g_print ("self-test: client C joined at frame %u with %u pieces of rubble moving, got no page after that and was "
	         "in sync on every one of the %u frames since (%u of them with rubble moving)\n",
	         s.mirror_joined_at, s.mirror_moving_at_join, s.mirror_frames, s.mirror_moving_frames);
	session_clear (&s, FALSE);
	g_print ("self-test: ok\n");
	return 0;
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

/* draw_bunker:
 * The bunker's voxels as cubes (it is a few hundred of them: no mesher
 * needed), then its pieces in flight, each voxel of a piece through the
 * piece's body transform. */
static void
draw_bunker (Scene *scene)
{
	const Color stone = { 150, 148, 142, 255 };
	const Color edge = { 92, 90, 86, 255 };
	const Color loose = { 178, 150, 112, 255 };
	guint       n = lrg_voxel_destructible_get_body_count (scene->bunker);
	guint       i;
	gint        x;
	gint        y;
	gint        z;

	rlDrawRenderBatchActive ();
	for (x = bunker_view_lo[0]; x <= bunker_view_hi[0]; x++)
		for (y = bunker_view_lo[1]; y <= bunker_view_hi[1]; y++)
			for (z = bunker_view_lo[2]; z <= bunker_view_hi[2]; z++)
			{
				Vector3 at = { ((gfloat) x + 0.5f) * VOXEL_SIZE, ((gfloat) y + 0.5f) * VOXEL_SIZE,
				               ((gfloat) z + 0.5f) * VOXEL_SIZE };

				if (lrg_voxel_world_get_voxel (scene->voxels, x, y, z) == 0)
					continue;
				DrawCube (at, VOXEL_SIZE, VOXEL_SIZE, VOXEL_SIZE, stone);
				DrawCubeWires (at, VOXEL_SIZE, VOXEL_SIZE, VOXEL_SIZE, edge);
			}
	for (i = 0; i < n; i++)
	{
		LrgVoxelBody   *body = lrg_voxel_destructible_get_body (scene->bunker, i);
		LrgVoxelVolume *volume = lrg_voxel_body_get_volume (body);
		gfloat          m[16];
		gfloat          center[3];
		guint           sx;
		guint           sy;
		guint           sz;

		/* body space is in world units, centred on the volume's centre */
		lrg_voxel_body_get_transform (body, m);
		lrg_voxel_body_get_center (body, center);
		lrg_voxel_volume_get_size (volume, &sx, &sy, &sz);
		rlDrawRenderBatchActive ();
		rlPushMatrix ();
		rlMultMatrixf (m);
		for (x = 0; x < (gint) sx; x++)
			for (y = 0; y < (gint) sy; y++)
				for (z = 0; z < (gint) sz; z++)
				{
					Vector3 at = { ((gfloat) x + 0.5f - center[0]) * VOXEL_SIZE,
					               ((gfloat) y + 0.5f - center[1]) * VOXEL_SIZE,
					               ((gfloat) z + 0.5f - center[2]) * VOXEL_SIZE };

					if (lrg_voxel_volume_get (volume, x, y, z) == 0)
						continue;
					DrawCube (at, VOXEL_SIZE, VOXEL_SIZE, VOXEL_SIZE, loose);
					DrawCubeWires (at, VOXEL_SIZE, VOXEL_SIZE, VOXEL_SIZE, edge);
				}
		rlDrawRenderBatchActive ();
		rlPopMatrix ();
	}
	rlDrawRenderBatchActive ();
}

/* draw_scene:
 * One world into the current render target, seen from an orbit camera. */
static void
draw_scene (Scene        *scene,
            LrgLightSet  *lights,
            gfloat        yaw,
            gfloat        pitch,
            gfloat        distance,
            const gfloat *target,
            const Client *client)
{
	Camera3D camera = { 0 };
	guint    i;

	camera.target = (Vector3) { target[0], target[1], target[2] };
	camera.position = (Vector3) { target[0] + distance * cosf (pitch) * sinf (yaw),
	                              target[1] + distance * sinf (pitch),
	                              target[2] + distance * cosf (pitch) * cosf (yaw) };
	camera.up = (Vector3) { 0.0f, 1.0f, 0.0f };
	camera.fovy = 50.0f;
	camera.projection = CAMERA_PERSPECTIVE;

	ClearBackground ((Color) { 168, 196, 222, 255 });
	lrg_light_set_apply (lights, camera.position.x, camera.position.y, camera.position.z);
	BeginMode3D (camera);
	DrawPlane ((Vector3) { 0.0f, -0.01f, 0.0f }, (Vector2) { 120.0f, 120.0f }, (Color) { 104, 128, 84, 255 });
	for (i = 0; i < N_THINGS; i++)
		lrg_destructible_mesh_draw (scene->things[i]);
	draw_bunker (scene);
	if (client != NULL)
	{
		/* where the player stands and how far the server lets it see */
		Vector3 at = { (gfloat) client->position[0], 0.03f, (gfloat) client->position[2] };

		rlDrawRenderBatchActive ();
		DrawCircle3D (at, (gfloat) client->radius, (Vector3) { 1.0f, 0.0f, 0.0f }, 90.0f, (Color) { 250, 220, 90, 255 });
		DrawCylinder (at, 0.25f, 0.25f, 1.8f, 12, (Color) { 250, 220, 90, 255 });
	}
	EndMode3D ();
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError)         error = NULL;
	g_autoptr(GrlWindow)      window = NULL;
	g_autoptr(LrgLightSet)    lights = NULL;
	g_autofree gchar         *opt_screenshot = NULL;
	gint                      opt_frames = 120;
	gint                      opt_width = 1920;
	gint                      opt_height = 1080;
	gint                      opt_latency = 300;
	gint                      opt_loss = 15;
	gint                      opt_budget = 16384;
	gint                      opt_join = 760;
	gint                      opt_mirror = 0;
	gboolean                  opt_self_test = FALSE;
	gboolean                  opt_license = FALSE;
	gboolean                  opt_bunker = FALSE;
	gfloat                    target[3] = { 0.0f, 2.5f, 0.0f };
	RenderTexture2D           left;
	RenderTexture2D           right;
	RenderTexture2D           canvas;
	Session                   s;
	guint                     shown = 0;        /* the client on the right */
	gfloat                    yaw = 0.55f;
	gfloat                    pitch = 0.32f;
	gfloat                    distance = 24.0f;
	guint                     i;
	GOptionEntry entries[] = {
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot,
		  "Run fixed steps, save a PNG after --frames frames and exit", "PATH" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames, "Frames before --screenshot (default 120)", "N" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &opt_width, "Window width (default 1920)", "W" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &opt_height, "Window height (default 1080)", "H" },
		{ "latency", 'l', 0, G_OPTION_ARG_INT, &opt_latency, "One-way latency of the line in ms (default 300)", "MS" },
		{ "loss", 0, 0, G_OPTION_ARG_INT, &opt_loss, "Packets lost, percent (default 15)", "PCT" },
		{ "budget", 'b', 0, G_OPTION_ARG_INT, &opt_budget, "Byte budget of a page (default 16384)", "BYTES" },
		{ "join-frame", 'j', 0, G_OPTION_ARG_INT, &opt_join,
		  "Frame at which client B joins and the right view switches to it (default 760; 0: only with J)", "N" },
		{ "mirror-frame", 'm', 0, G_OPTION_ARG_INT, &opt_mirror,
		  "Frame at which client C joins over a local link, takes its snapshots and no page after them, and the right "
		  "view switches to it (default 0: only with M; 262 is mid-collapse)", "N" },
		{ "bunker-view", 0, 0, G_OPTION_ARG_NONE, &opt_bunker, "Start with the camera close on the voxel bunker (B toggles)", NULL },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test, "Run the session headless and check it", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
		{ NULL }
	};

	context = g_option_context_new ("- authoritative destruction replication");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Left: the server's world. Right: a client's copy, fed through budgeted pages\n"
		"over a line with latency and loss. Space: fire a shell at the house.\n"
		"J: switch the right view between client A and the late joiner B.\n"
		"M: client C joins now, mid-collapse, over a local link (snapshots once, no page\n"
		"after them) and is shown: in sync on every frame since, rubble moving or not.\n"
		"B: move the camera to the voxel bunker and back. Left/Right/Up/Down: orbit.\n\n"
		"Examples:\n"
		"  destruction-replication\n"
		"  destruction-replication --latency 500 --loss 30 --budget 4096\n"
		"  destruction-replication --frames 112 --screenshot lagging.png\n"
		"  destruction-replication --frames 740 --screenshot converged.png\n"
		"  destruction-replication --frames 900 --screenshot late-joiner.png\n"
		"  destruction-replication --mirror-frame 262 --frames 272 --screenshot moving.png\n"
		"  destruction-replication --frames 900 --bunker-view --screenshot voxel.png\n"
		"  destruction-replication --self-test\n");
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
	opt_budget = CLAMP (opt_budget, LRG_MMO_DESTRUCTION_MIN_BUDGET, LRG_MMO_DESTRUCTION_MAX_BUDGET);
	opt_loss = CLAMP (opt_loss, 0, 90);
	opt_latency = CLAMP (opt_latency, 0, 5000);

	session_init (&s, (guint) (opt_latency * 60 / 1000), (guint) opt_loss, (guint) opt_budget);
	s.mirror_frame = (guint) MAX (opt_mirror, 0);

	window = grl_window_new (opt_width, opt_height, "libregnum - destruction replication");
	grl_window_set_target_fps (window, 60);
	left = LoadRenderTexture (opt_width / 2, opt_height);
	right = LoadRenderTexture (opt_width / 2, opt_height);
	canvas = LoadRenderTexture (opt_width, opt_height);
	SetTextureFilter (canvas.texture, TEXTURE_FILTER_BILINEAR);
	lights = lrg_light_set_new ();
	{
		GrlColor   amb = { 104, 108, 120, 255 };
		GrlColor   sun = { 255, 244, 224, 255 };
		GrlVector3 dir = { -0.45f, -0.8f, -0.4f };

		lrg_light_set_set_ambient (lights, &amb);
		lrg_light_set_set_directional (lights, &dir, &sun);
	}

	while (!grl_window_should_close (window))
	{
		Client       *client;
		guint         in_range = 0;
		guint         synced;
		guint64       pages = 0;
		guint64       events = 0;
		guint64       snapshots = 0;
		guint64       encodings = 0;
		guint64       bytes = 0;

		/* input (interactive runs only) */
		if (opt_screenshot == NULL)
		{
			if (IsKeyDown (KEY_LEFT))
				yaw -= 0.02f;
			if (IsKeyDown (KEY_RIGHT))
				yaw += 0.02f;
			if (IsKeyDown (KEY_UP))
				pitch = MIN (pitch + 0.01f, 1.3f);
			if (IsKeyDown (KEY_DOWN))
				pitch = MAX (pitch - 0.01f, 0.08f);
			if (IsKeyPressed (KEY_SPACE))
				shell (&s, -3.0 + 0.06 * line_roll (&s), 1.0 + 0.04 * line_roll (&s), 3.1, 2.2, 6.0e6);
			if (IsKeyPressed (KEY_J))
				shown = (shown == 1) ? 0 : 1;
			if (IsKeyPressed (KEY_M))
			{
				/* C joins now if it has not, and is shown */
				mirror_join (&s);
				shown = (shown == 2) ? 0 : 2;
			}
			if (IsKeyPressed (KEY_B))
				opt_bunker = !opt_bunker;
		}
		/* the camera's target: the town, or the bunker from close by */
		if (opt_bunker)
		{
			target[0] = -5.25f;
			target[1] = 1.2f;
			target[2] = 7.25f;
			distance = 11.0f;
		}
		else
		{
			target[0] = 0.0f;
			target[1] = 2.5f;
			target[2] = 0.0f;
			distance = 24.0f;
		}
		if (opt_join > 0 && s.frame == (guint) opt_join)
			shown = 1;
		if (shown == 1)
			client_connect (&s.clients[1]);

		session_step (&s);
		/* C is shown from the frame it joined (the step above) */
		if (s.mirror_frame > 0 && s.mirror_joined && s.mirror_joined_at + 1 == s.frame)
			shown = 2;
		client = &s.clients[shown];

		/* meshes of a scene that has just been created get the light
		 * shader (setting it again costs nothing) */
		if (lrg_light_set_get_shader (lights) != NULL)
		{
			guint c;

			for (i = 0; i < N_THINGS; i++)
			{
				lrg_destructible_mesh_set_shader (s.scene.things[i], lrg_light_set_get_shader (lights));
				for (c = 0; c < 3; c++)
					if (s.clients[c].connected)
						lrg_destructible_mesh_set_shader (s.clients[c].scene.things[i],
						                                  lrg_light_set_get_shader (lights));
			}
		}

		BeginTextureMode (left);
		draw_scene (&s.scene, lights, yaw, pitch, distance, target, NULL);
		EndTextureMode ();
		BeginTextureMode (right);
		draw_scene (&client->scene, lights, yaw, pitch, distance, target, client);
		EndTextureMode ();

		/* everything is composed on a canvas of the requested size and
		 * the canvas is fitted into the window, so the picture (and a
		 * --screenshot) is the same whatever size the window manager
		 * gives the window */
		BeginTextureMode (canvas);
		ClearBackground (BLACK);
		/* render textures are upside down: draw them flipped */
		DrawTextureRec (left.texture, (Rectangle) { 0, 0, (gfloat) left.texture.width, -(gfloat) left.texture.height },
		                (Vector2) { 0, 0 }, WHITE);
		DrawTextureRec (right.texture, (Rectangle) { 0, 0, (gfloat) right.texture.width, -(gfloat) right.texture.height },
		                (Vector2) { (gfloat) (opt_width / 2), 0 }, WHITE);
		DrawRectangle (opt_width / 2 - 2, 0, 4, opt_height, (Color) { 20, 20, 20, 255 });

		/* --- the server's side --- */
		lrg_mmo_destruction_replicator_get_counters (s.replicator, &pages, &events, &snapshots, &encodings, &bytes);
		DrawRectangle (16, 16, 700, 16 + 26 * 7, (Color) { 0, 0, 0, 150 });
		DrawText ("SERVER   the authoritative world", 28, 26, 20, (Color) { 255, 214, 102, 255 });
		for (i = 0; i < N_THINGS; i++)
			DrawText (TextFormat ("%-12s revision %4u   %3u of %3u chunks standing", thing_ids[i],
			                      (guint) lrg_mmo_destruction_replicator_get_revision (s.replicator, thing_ids[i]),
			                      lrg_destructible_mesh_count_chunks (s.scene.things[i], LRG_DESTRUCTION_CHUNK_ATTACHED),
			                      lrg_destructible_mesh_get_chunk_count (s.scene.things[i])),
			          28, 26 + 26 * (gint) (i + 1), 20, RAYWHITE);
		DrawText (TextFormat ("%-12s revision %4u   %3u voxels, %u in flight", BUNKER_ID,
		                      (guint) lrg_mmo_destruction_replicator_get_revision (s.replicator, BUNKER_ID),
		                      bunker_voxels (&s.scene), lrg_voxel_destructible_get_body_count (s.scene.bunker)),
		          28, 26 + 26 * 4, 20, RAYWHITE);
		DrawText (TextFormat ("pages built %u   %u KiB   shells fired %u   rubble alive %u", (guint) pages,
		                      (guint) (bytes / 1024), s.shells, debris_alive (&s.scene)),
		          28, 26 + 26 * 5, 20, RAYWHITE);
		DrawText (TextFormat ("sent: %u events, %u snapshots (%u encoded)", (guint) events, (guint) snapshots,
		                      (guint) encodings), 28, 26 + 26 * 6, 20, RAYWHITE);
		/* the bunker's snapshot, in the bunker view: what a late joiner
		 * is sent for it now, against what 0.18.0 sent */
		if (opt_bunker)
		{
			gsize snap_bytes = 0;
			gsize snap_state = 0;
			gsize snap_chunks = 0;
			gsize snap_old = 0;
			guint n_chunks = 0;
			guint n_old = 0;

			bunker_snapshot (&s.scene, &snap_bytes, &snap_state, &snap_chunks, &n_chunks, &snap_old, &n_old);
			DrawRectangle (16, 16 + 16 + 26 * 7 + 8, 700, 16 + 26 * 3, (Color) { 0, 0, 0, 150 });
			DrawText (TextFormat ("BUNKER SNAPSHOT   %u bytes", (guint) snap_bytes), 28, 232 + 8, 20,
			          (Color) { 255, 214, 102, 255 });
			DrawText (TextFormat ("state %u B + edited chunks: %u, %u B", (guint) snap_state, n_chunks,
			                      (guint) snap_chunks), 28, 232 + 8 + 26, 20, RAYWHITE);
			DrawText (TextFormat ("as 0.18.0 wrote it (all %u modified chunks): %u bytes", n_old, (guint) snap_old),
			          28, 232 + 8 + 26 * 2, 20, RAYWHITE);
		}

		/* --- the client's side --- */
		{
			gint    x0 = opt_width / 2 + 16;
			guint64 c_pages = 0;
			guint64 c_events = 0;
			guint64 c_snapshots = 0;

			synced = in_sync (&s, client, &in_range);
			lrg_mmo_destruction_replica_get_counters (client->replica, &c_pages, &c_events, &c_snapshots, NULL);
			DrawRectangle (x0, 16, shown == 2 ? 928 : 800, 16 + 26 * 8, (Color) { 0, 0, 0, 150 });
			if (shown == 2)
				DrawText (TextFormat ("%s   local link: the snapshots of frame %u, no page since", client->name,
				                      s.mirror_joined_at), x0 + 12, 26, 20, (Color) { 255, 214, 102, 255 });
			else
				DrawText (TextFormat ("%s   line: %d ms each way, %d%% loss, %d-byte pages", client->name, opt_latency,
				                      opt_loss, opt_budget), x0 + 12, 26, 20, (Color) { 255, 214, 102, 255 });
			for (i = 0; i < N_THINGS; i++)
			{
				guint64  have = lrg_mmo_destruction_replica_get_revision (client->replica, thing_ids[i]);
				guint64  want = lrg_mmo_destruction_replicator_get_revision (s.replicator, thing_ids[i]);
				gboolean same = thing_checksum (&s.scene, i) == thing_checksum (&client->scene, i);
				gdouble  lo[3];
				gdouble  hi[3];
				gdouble  d2 = 0.0;
				guint    k;

				lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (s.scene.things[i]), lo, hi);
				for (k = 0; k < 3; k++)
				{
					gdouble d = client->position[k] < lo[k] ? lo[k] - client->position[k]
					            : (client->position[k] > hi[k] ? client->position[k] - hi[k] : 0.0);

					d2 += d * d;
				}
				if (d2 > client->radius * client->radius)
					DrawText (TextFormat ("%-12s revision %4u of %4u   out of interest range", thing_ids[i],
					                      (guint) have, (guint) want),
					          x0 + 12, 26 + 26 * (gint) (i + 1), 20, (Color) { 170, 170, 170, 255 });
				else
					DrawText (TextFormat ("%-12s revision %4u of %4u   checksum %s", thing_ids[i], (guint) have,
					                      (guint) want, same ? "EQUAL" : "behind"),
					          x0 + 12, 26 + 26 * (gint) (i + 1), 20,
					          same ? (Color) { 120, 230, 130, 255 } : (Color) { 255, 120, 100, 255 });
			}
			{
				gboolean same = bunker_equal (&s.scene, &client->scene);

				DrawText (TextFormat ("%-12s revision %4u of %4u   voxels %s (%u)", BUNKER_ID,
				                      (guint) lrg_mmo_destruction_replica_get_revision (client->replica, BUNKER_ID),
				                      (guint) lrg_mmo_destruction_replicator_get_revision (s.replicator, BUNKER_ID),
				                      same ? "EQUAL" : "behind", bunker_voxels (&client->scene)),
				          x0 + 12, 26 + 26 * 4, 20,
				          same ? (Color) { 120, 230, 130, 255 } : (Color) { 255, 120, 100, 255 });
			}
			DrawText (TextFormat ("pages received %u (%u lost)   %u KiB   last page %u bytes   rubble %u",
			                      client->pages_received, client->pages_lost, (guint) (client->bytes_received / 1024),
			                      (guint) client->last_page_bytes, debris_alive (&client->scene)),
			          x0 + 12, 26 + 26 * 5, 20, RAYWHITE);
			DrawText (TextFormat ("applied: %u events, %u snapshots", (guint) c_events, (guint) c_snapshots),
			          x0 + 12, 26 + 26 * 6, 20, RAYWHITE);
			if (shown == 2)
			{
				/* the stronger property: not "equal once it rests" but
				 * equal on every frame since the join, rubble moving */
				gboolean never = s.mirror_parted_at == 0 && synced == in_range;

				DrawRectangle (x0, 16 + 16 + 26 * 8, 928, 26 * 2 + 8, (Color) { 0, 0, 0, 150 });
				DrawText (never ? TextFormat ("IN SYNC ON EVERY FRAME SINCE THE JOIN: %u frames, %u with rubble moving",
				                              s.mirror_frames, s.mirror_moving_frames)
				                : TextFormat ("PARTED from the server at frame %u", s.mirror_parted_at),
				          x0 + 12, 26 + 26 * 7, 20,
				          never ? (Color) { 120, 230, 130, 255 } : (Color) { 255, 120, 100, 255 });
				DrawText (TextFormat ("rubble moving: %u pieces at the join, %u now (server %u)", s.mirror_moving_at_join,
				                      debris_moving (&client->scene), debris_moving (&s.scene)),
				          x0 + 12, 26 + 26 * 8 + 6, 20, RAYWHITE);
				DrawText ("the snapshots carried the rubble's contact state: nothing to correct",
				          x0 + 12, 26 + 26 * 9 + 6, 20, (Color) { 200, 200, 200, 255 });
			}
			else
			{
				DrawText (synced == in_range
				          ? TextFormat ("IN SYNC: all %u destructibles in range equal the server", in_range)
				          : TextFormat ("CATCHING UP: %u of %u in range equal the server", synced, in_range),
				          x0 + 12, 26 + 26 * 7, 20,
				          synced == in_range ? (Color) { 120, 230, 130, 255 } : (Color) { 255, 120, 100, 255 });
			}
		}

		/* the caption */
		DrawRectangle (0, opt_height - 76, opt_width, 76, (Color) { 0, 0, 0, 170 });
		DrawText ("Authoritative destruction replication. Left: the server shells a town. Right: a client's own copy, "
		          "fed only by budgeted pages over a slow, lossy line.",
		          16, opt_height - 66, 20, RAYWHITE);
		DrawText (shown == 2
		          ? "Client C took one frame's snapshots while the rubble was falling and no page since: they carry the "
		            "rubble's contact state, so C's own simulation is the server's."
		          : opt_screenshot == NULL
		          ? "A page carries damage events or state snapshots for what lies in the client's interest range "
		            "(yellow circle).   Space: shell   J: late joiner   M: mid-collapse joiner   B: bunker   arrows: orbit"
		          : "A page carries damage events or state snapshots for what lies in the client's interest range "
		            "(yellow circle); the rest stays as the level shipped.",
		          16, opt_height - 36, 20, (Color) { 200, 200, 200, 255 });
		EndTextureMode ();

		grl_window_begin_drawing (window);
		ClearBackground (BLACK);
		{
			gfloat sw = (gfloat) GetScreenWidth ();
			gfloat sh = (gfloat) GetScreenHeight ();
			gfloat scale = MIN (sw / (gfloat) opt_width, sh / (gfloat) opt_height);
			gfloat w = (gfloat) opt_width * scale;
			gfloat h = (gfloat) opt_height * scale;

			DrawTexturePro (canvas.texture,
			                (Rectangle) { 0, 0, (gfloat) canvas.texture.width, -(gfloat) canvas.texture.height },
			                (Rectangle) { (sw - w) * 0.5f, (sh - h) * 0.5f, w, h }, (Vector2) { 0, 0 }, 0.0f, WHITE);
		}
		grl_window_end_drawing (window);

		if (opt_screenshot != NULL && (gint) s.frame >= opt_frames)
		{
			Image image = LoadImageFromTexture (canvas.texture);

			ImageFlipVertical (&image);
			if (!ExportImage (image, opt_screenshot))
				g_printerr ("destruction-replication: could not write %s\n", opt_screenshot);
			UnloadImage (image);
			break;
		}
	}

	UnloadRenderTexture (left);
	UnloadRenderTexture (right);
	UnloadRenderTexture (canvas);
	session_clear (&s, TRUE);
	return 0;
}
