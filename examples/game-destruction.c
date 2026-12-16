/* game-destruction.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Destructible environments with libregnum's destruction module: a town
 * block whose two-storey building (brick walls with window openings,
 * concrete floor slabs, glass panes), wooden fence and stone pillars
 * are pre-fractured LrgDestructibleMesh structures carried by one stress
 * graph each. Blasts and hammer blows wear chunks away; whatever loses
 * its support falls as one cluster and splits apart where it lands.
 *
 * Keys: right mouse drag / arrows orbit, wheel zooms, left click fires
 * the current tool where the mouse points, 1-4 pick the tool (rocket,
 * sledgehammer, cannonball, cutter), Tab toggles the stress overlay,
 * R restores everything, Esc quits.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>

static const gchar *license_text =
	"game-destruction - libregnum destructible environments example\n"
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
#define TOUR_FRAMES (300)  /* frames each view gets in --tour (5 s) */
#define SELF_TEST_TOUR_FRAMES (90)  /* the self-test's shorter tour stops */

typedef enum
{
	TOOL_ROCKET,
	TOOL_HAMMER,
	TOOL_CANNON,
	TOOL_CUTTER,
	N_TOOLS
} Tool;

static const gchar *tool_names[N_TOOLS] = { "rocket", "sledgehammer", "cannonball", "cutter" };

/* the scene */
typedef struct
{
	LrgDynamicsWorld    *dynamics;
	LrgDestructionWorld *destruction;
	GPtrArray           *meshes;        /* LrgDestructibleMesh */
	LrgDestructibleStructure *house;    /* the building's named members */
	LrgDestructibleMesh *building;      /* the house's mesh */
	LrgDestructionMaterial *brick;
	gdouble              east_x;        /* the house's east face (the annex is built on it) */
	LrgDestructibleMesh *fence;
	LrgDestructibleMesh *pillars;
	LrgDestructibleMesh *barrier;
	LrgTerrain          *terrain;
	LrgDestructibleTerrain *ground;
	LrgDeformableMesh   *car;
	guint                car_body;
	gboolean             stress_overlay;
} Town;

/* ==========================================================================
 * Solids: unions of axis-aligned cells, closed and outward wound
 * ========================================================================== */

/* add_quad:
 * One outward quad (two triangles) with per-face texture coordinates. */
static void
add_quad (GArray       *pos,
          GArray       *uv,
          GArray       *idx,
          const gfloat *a,
          const gfloat *b,
          const gfloat *c,
          const gfloat *d)
{
	guint32 base = pos->len / 3;
	gfloat  t[8] = { 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f };
	guint32 tri[6] = { base, base + 1, base + 2, base, base + 2, base + 3 };

	g_array_append_vals (pos, a, 3);
	g_array_append_vals (pos, b, 3);
	g_array_append_vals (pos, c, 3);
	g_array_append_vals (pos, d, 3);
	g_array_append_vals (uv, t, 8);
	g_array_append_vals (idx, tri, 6);
}

/* cell_solid:
 * A closed solid made of the filled cells of an nx x ny x nz grid with
 * cell size (sx, sy, sz), origin at (0, 0, 0): one quad per cell face
 * that borders empty space. */
static LrgFracture *
cell_solid (const guint8 *cells,
            guint         nx,
            guint         ny,
            guint         nz,
            gfloat        sx,
            gfloat        sy,
            gfloat        sz)
{
	g_autoptr(GArray) pos = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray) uv = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray) idx = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GError) error = NULL;
	LrgFracture      *f = lrg_fracture_new ();
	guint             x;
	guint             y;
	guint             z;

#define FILLED(i, j, k) ((i) >= 0 && (j) >= 0 && (k) >= 0 && (guint) (i) < nx && (guint) (j) < ny && \
                         (guint) (k) < nz && cells[(i) + nx * ((j) + ny * (k))])
	for (z = 0; z < nz; z++)
	for (y = 0; y < ny; y++)
	for (x = 0; x < nx; x++)
	{
		gfloat x0 = x * sx;
		gfloat x1 = (x + 1) * sx;
		gfloat y0 = y * sy;
		gfloat y1 = (y + 1) * sy;
		gfloat z0 = z * sz;
		gfloat z1 = (z + 1) * sz;

		if (!FILLED ((gint) x, (gint) y, (gint) z))
			continue;
		if (!FILLED ((gint) x + 1, (gint) y, (gint) z))
		{
			gfloat a[3] = { x1, y0, z0 }, b[3] = { x1, y1, z0 }, c[3] = { x1, y1, z1 }, d[3] = { x1, y0, z1 };
			add_quad (pos, uv, idx, a, b, c, d);
		}
		if (!FILLED ((gint) x - 1, (gint) y, (gint) z))
		{
			gfloat a[3] = { x0, y0, z0 }, b[3] = { x0, y0, z1 }, c[3] = { x0, y1, z1 }, d[3] = { x0, y1, z0 };
			add_quad (pos, uv, idx, a, b, c, d);
		}
		if (!FILLED ((gint) x, (gint) y + 1, (gint) z))
		{
			gfloat a[3] = { x0, y1, z0 }, b[3] = { x0, y1, z1 }, c[3] = { x1, y1, z1 }, d[3] = { x1, y1, z0 };
			add_quad (pos, uv, idx, a, b, c, d);
		}
		if (!FILLED ((gint) x, (gint) y - 1, (gint) z))
		{
			gfloat a[3] = { x0, y0, z0 }, b[3] = { x1, y0, z0 }, c[3] = { x1, y0, z1 }, d[3] = { x0, y0, z1 };
			add_quad (pos, uv, idx, a, b, c, d);
		}
		if (!FILLED ((gint) x, (gint) y, (gint) z + 1))
		{
			gfloat a[3] = { x0, y0, z1 }, b[3] = { x1, y0, z1 }, c[3] = { x1, y1, z1 }, d[3] = { x0, y1, z1 };
			add_quad (pos, uv, idx, a, b, c, d);
		}
		if (!FILLED ((gint) x, (gint) y, (gint) z - 1))
		{
			gfloat a[3] = { x0, y0, z0 }, b[3] = { x0, y1, z0 }, c[3] = { x1, y1, z0 }, d[3] = { x1, y0, z0 };
			add_quad (pos, uv, idx, a, b, c, d);
		}
	}
#undef FILLED
	if (!lrg_fracture_set_mesh (f, pos->len / 3, (const gfloat *) pos->data, (const gfloat *) uv->data,
	                            idx->len, (const guint32 *) idx->data, NULL, &error))
		g_error ("solid: %s", error->message);
	return f;
}

/* box_solid:
 * A plain box of size (w, h, d) with a corner at the origin. */
static LrgFracture *
box_solid (gfloat w,
           gfloat h,
           gfloat d)
{
	const guint8 one = 1;

	return cell_solid (&one, 1, 1, 1, w, h, d);
}

/* wall_with_windows:
 * A wall @cols x @rows cells of @cw x @ch metres, @thick deep, in the XY
 * plane, with the cells flagged in @holes left open (windows, a door). */
static LrgFracture *
wall_with_windows (guint         cols,
                   guint         rows,
                   gfloat        cw,
                   gfloat        ch,
                   gfloat        thick,
                   const guint8 *holes)
{
	g_autofree guint8 *cells = g_new (guint8, cols * rows);
	guint              i;

	for (i = 0; i < cols * rows; i++)
		cells[i] = holes != NULL && holes[i] ? 0 : 1;
	return cell_solid (cells, cols, rows, 1, cw, ch, thick);
}

/* place:
 * A rigid matrix: rotation about Y by @yaw, then translation. */
static void
place (gfloat  x,
       gfloat  y,
       gfloat  z,
       gfloat  yaw,
       gfloat *m)
{
	lrg_math3d_identity (m);
	m[0] = cosf (yaw);
	m[2] = -sinf (yaw);
	m[8] = sinf (yaw);
	m[10] = cosf (yaw);
	m[12] = x;
	m[13] = y;
	m[14] = z;
}

/* fractured:
 * Builds @f with a pattern and chunk count (and a child level). */
static LrgFracture *
fractured (LrgFracture        *f,
           LrgFracturePattern  pattern,
           guint               chunks,
           guint               seed,
           gboolean            children)
{
	g_autoptr(GError) error = NULL;

	g_object_set (f, "pattern", pattern, "chunk-count", chunks, "seed", seed, "seed-mode",
	              LRG_FRACTURE_SEED_GRID, "grid-jitter", 0.35f, "child-chunk-count", 5u, NULL);
	if (!lrg_fracture_build (f, &error))
		g_error ("fracture: %s", error->message);
	if (children && !lrg_fracture_build_hierarchy (f, 1, &error))
		g_error ("fracture children: %s", error->message);
	return f;
}

/* add_part:
 * Adds a fractured part to a destructible and drops our reference. */
static void
add_part (LrgDestructibleMesh    *mesh,
          LrgFracture            *f,
          LrgDestructionMaterial *material,
          const gfloat           *m)
{
	g_autoptr(GError) error = NULL;

	if (lrg_destructible_mesh_add_part (mesh, f, material, m, &error) == LRG_STRESS_SOLVER_NONE)
		g_error ("part: %s", error->message);
	g_object_unref (f);
}

/* add_member:
 * Adds a fractured, named member to a structure and drops our reference. */
static void
add_member (LrgDestructibleStructure *house,
            const gchar              *name,
            LrgFracture              *f,
            LrgDestructionMaterial   *material,
            const gfloat             *m)
{
	g_autoptr(GError) error = NULL;

	if (!lrg_destructible_structure_add_member (house, name, f, material, m, &error))
		g_error ("member %s: %s", name, error->message);
	g_object_unref (f);
}

/* ==========================================================================
 * The town
 * ========================================================================== */

#define BW (8.0f)     /* building width (x) */
#define BD (6.0f)     /* building depth (z) */
#define SH (3.0f)     /* storey height */
#define WT (0.3f)     /* wall thickness */
#define SL (0.25f)    /* slab thickness */

/* build_building:
 * Two storeys: four brick walls with windows (and a door) per storey,
 * a concrete slab over each, and glass in the upper windows: named
 * members of one LrgDestructibleStructure ("ground-front" .. "roof",
 * "pane-1" .. "pane-4"). */
static LrgDestructibleStructure *
build_building (Town   *t,
                gfloat  ox,
                gfloat  oz)
{
	static const gchar *const storeys[2] = { "ground", "upper" };
	g_autoptr(LrgDestructionMaterial) concrete = lrg_destruction_material_new_preset ("concrete", NULL);
	g_autoptr(LrgDestructionMaterial) glass = lrg_destruction_material_new_preset ("glass", NULL);
	LrgDestructionMaterial           *brick = t->brick;
	LrgDestructibleStructure         *house = lrg_destructible_structure_new ("building");
	LrgDestructibleMesh              *b = lrg_destructible_structure_get_mesh (house);
	/* the long walls: 16 x 6 cells of 0.5 m (8 x 3 m); short ones 12 x 6 */
	static const guint8 front_ground[16 * 6] = {
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,1,1,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,1,1,0,0,0,0,0,0,0,
		0,0,1,1,0,0,0,1,1,0,0,0,1,1,0,0,
		0,0,1,1,0,0,0,1,1,0,0,0,1,1,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
	};
	static const guint8 front_upper[16 * 6] = {
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,1,1,0,0,1,1,1,1,0,0,1,1,0,0,
		0,0,1,1,0,0,1,1,1,1,0,0,1,1,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
	};
	static const guint8 side[12 * 6] = {
		0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,1,1,0,0,1,1,0,0,0,
		0,0,0,1,1,0,0,1,1,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0,
		0,0,0,0,0,0,0,0,0,0,0,0
	};
	gfloat m[16];
	guint  s;

	/* the long walls are inside the short ones' ends: 8 m long, the short
	 * walls 6 - 2 * 0.3 m between them, so no two parts overlap */
	for (s = 0; s < 2; s++)
	{
		gfloat            y = s * (SH + SL);
		g_autofree gchar *front = g_strdup_printf ("%s-front", storeys[s]);
		g_autofree gchar *back = g_strdup_printf ("%s-back", storeys[s]);
		g_autofree gchar *west = g_strdup_printf ("%s-west", storeys[s]);
		g_autofree gchar *east = g_strdup_printf ("%s-east", storeys[s]);

		place (ox, y, oz, 0.0f, m);
		add_member (house, front, fractured (wall_with_windows (16, 6, 0.5f, 0.5f, WT, s == 0 ? front_ground : front_upper),
		                                     LRG_FRACTURE_PATTERN_BRICK, 40, 11 + s, TRUE), brick, m);
		place (ox, y, oz + BD - WT, 0.0f, m);
		add_member (house, back, fractured (wall_with_windows (16, 6, 0.5f, 0.5f, WT, front_upper),
		                                    LRG_FRACTURE_PATTERN_BRICK, 40, 21 + s, TRUE), brick, m);
		/* the side walls: built along +x, turned to run along +z */
		place (ox + WT, y, oz + WT, (gfloat) -G_PI_2, m);
		add_member (house, west, fractured (wall_with_windows (12, 6, (BD - 2.0f * WT) / 12.0f, 0.5f, WT, side),
		                                    LRG_FRACTURE_PATTERN_BRICK, 28, 31 + s, TRUE), brick, m);
		place (ox + BW, y, oz + WT, (gfloat) -G_PI_2, m);
		add_member (house, east, fractured (wall_with_windows (12, 6, (BD - 2.0f * WT) / 12.0f, 0.5f, WT, side),
		                                    LRG_FRACTURE_PATTERN_BRICK, 28, 41 + s, TRUE), brick, m);
		/* the slab over the storey */
		place (ox, y + SH, oz, 0.0f, m);
		add_member (house, s == 0 ? "first-floor" : "roof",
		            fractured (box_solid (BW, SL, BD), LRG_FRACTURE_PATTERN_VORONOI, 36, 51 + s, TRUE), concrete, m);
	}
	/* glass in the upper front windows (thin panes centred in the wall) */
	{
		static const gfloat wx[4] = { 1.0f, 3.0f, 4.0f, 6.0f };
		static const gfloat ww[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
		guint               i;

		for (i = 0; i < 4; i++)
		{
			g_autofree gchar *pane = g_strdup_printf ("pane-%u", i + 1);

			place (ox + wx[i], SH + SL + 1.0f, oz + 0.12f, 0.0f, m);
			add_member (house, pane, fractured (box_solid (ww[i], 1.0f, 0.06f), LRG_FRACTURE_PATTERN_RADIAL, 18,
			                                    61 + i, FALSE), glass, m);
		}
	}
	{
		const guint8 roof[4] = { 0xb4, 0x5a, 0x46, 0xff };
		const guint8 roof_in[4] = { 0x8a, 0x80, 0x78, 0xff };
		const guint8 pane[4] = { 0xa8, 0xd4, 0xe6, 0xff };
		const guint8 pane_in[4] = { 0xd8, 0xee, 0xf6, 0xff };
		guint        p;

		for (p = 0; p < lrg_destructible_mesh_get_part_count (b); p++)
		{
			LrgDestructionMaterial *mat = lrg_destructible_mesh_get_part_material (b, p);

			if (mat == glass)
				lrg_destructible_mesh_set_colors (b, p, pane, pane_in);
			else if (p == lrg_destructible_structure_get_member_part (house, "roof"))
				lrg_destructible_mesh_set_colors (b, p, roof, roof_in);
		}
	}
	g_object_set (b, "strength-scale", 0.2, "max-breaks", 6u, NULL);
	return house;
}

/* Annex: a pier beside the house and a roof slab from the house's
 * east wall to the pier, built onto the standing house (the annex view). */
#define ANNEX_LEN    (2.6f)   /* from the east face to the pier's far side */
#define ANNEX_TOP    (2.6f)   /* the pier's top, the roof's underside */
#define ANNEX_ROOF   (0.2f)  /* roof thickness */
#define ANNEX_WIDTH  (1.6f)   /* roof width (z) */
#define ANNEX_PIER   (0.6f)   /* pier side */

/* annex_add:
 * Adds the annex's pier ("annex-pier") or roof ("annex-roof") to the
 * standing house: it joins the stress graph at once, bonded to what its
 * faces lie on (the pier to the ground, the roof to the house's east
 * wall and the pier's top). */
static void
annex_add (Town     *t,
           gboolean  roof)
{
	g_autoptr(LrgDestructionMaterial) concrete = lrg_destruction_material_new_preset ("concrete", NULL);
	gfloat                            x = (gfloat) t->east_x;
	gfloat                            m[16];

	if (!roof)
	{
		place (x + ANNEX_LEN - ANNEX_PIER, 0.0f, -0.5f * ANNEX_PIER, 0.0f, m);
		add_member (t->house, "annex-pier", fractured (box_solid (ANNEX_PIER, ANNEX_TOP, ANNEX_PIER),
		                                               LRG_FRACTURE_PATTERN_VORONOI, 3, 101, FALSE), concrete, m);
	}
	else
	{
		place (x, ANNEX_TOP, -0.5f * ANNEX_WIDTH, 0.0f, m);
		add_member (t->house, "annex-roof", fractured (box_solid (ANNEX_LEN, ANNEX_ROOF, ANNEX_WIDTH),
		                                               LRG_FRACTURE_PATTERN_VORONOI, 8, 102, FALSE), concrete, m);
	}
}

/* town_restore:
 * Every destructible whole again. Restoring undoes damage, not edits:
 * the annex's members are taken out of the house here. */
static void
town_restore (Town *t)
{
	lrg_destructible_structure_remove_member (t->house, "annex-pier");
	lrg_destructible_structure_remove_member (t->house, "annex-roof");
	lrg_destruction_world_restore_all (t->destruction);
}

/* worst_member:
 * The house member with the largest share of its chunks no longer
 * standing; returns that share (0 .. 1). */
static gdouble
worst_member (Town         *t,
              const gchar **name)
{
	g_auto(GStrv) members = lrg_destructible_structure_list_members (t->house);
	gdouble       worst = 0.0;
	guint         i;

	*name = NULL;
	for (i = 0; members[i] != NULL; i++)
	{
		guint   part = lrg_destructible_structure_get_member_part (t->house, members[i]);
		guint   first = 0;
		guint   count = 0;
		gdouble down;

		if (!lrg_destructible_mesh_get_part_chunks (t->building, part, &first, &count) || count == 0)
			continue;
		down = 1.0 - (gdouble) lrg_destructible_structure_count_member_chunks (t->house, members[i],
		                                                                      LRG_DESTRUCTION_CHUNK_ATTACHED) / count;
		if (down > worst)
		{
			worst = down;
			/* the name lives as long as the member: look it up there */
			*name = lrg_destructible_structure_get_part_member (t->house, part);
		}
	}
	return worst;
}

/* build_fence:
 * Wooden posts and two rails, splintering along the grain. */
static LrgDestructibleMesh *
build_fence (gfloat ox,
             gfloat oz)
{
	g_autoptr(LrgDestructionMaterial) wood = lrg_destruction_material_new_preset ("wood", NULL);
	LrgDestructibleMesh              *f = lrg_destructible_mesh_new ("fence");
	const gfloat                      along[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat                      up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat                            m[16];
	guint                             i;

	for (i = 0; i < 6; i++)
	{
		LrgFracture *post = box_solid (0.15f, 1.2f, 0.15f);

		lrg_fracture_set_grain_axis (post, up);
		place (ox + i * 2.0f, 0.0f, oz, 0.0f, m);
		add_part (f, fractured (post, LRG_FRACTURE_PATTERN_SPLINTER, 4, 70 + i, FALSE), wood, m);
	}
	for (i = 0; i < 2; i++)
	{
		LrgFracture *rail = box_solid (10.0f, 0.12f, 0.06f);

		lrg_fracture_set_grain_axis (rail, along);
		place (ox + 0.075f, 0.45f + i * 0.5f, oz + 0.15f, 0.0f, m);
		add_part (f, fractured (rail, LRG_FRACTURE_PATTERN_SPLINTER, 10, 80 + i, FALSE), wood, m);
	}
	g_object_set (f, "strength-scale", 0.02, NULL);
	return f;
}

/* build_pillars:
 * Three stone pillars carrying a lintel: a small ruin. */
static LrgDestructibleMesh *
build_pillars (gfloat ox,
               gfloat oz)
{
	g_autoptr(LrgDestructionMaterial) stone = lrg_destruction_material_new_preset ("stone", NULL);
	LrgDestructibleMesh              *p = lrg_destructible_mesh_new ("pillars");
	gfloat                            m[16];
	guint                             i;

	for (i = 0; i < 3; i++)
	{
		place (ox + i * 2.5f, 0.0f, oz, 0.0f, m);
		add_part (p, fractured (box_solid (0.6f, 3.5f, 0.6f), LRG_FRACTURE_PATTERN_VORONOI, 8, 90 + i, TRUE),
		          stone, m);
	}
	place (ox - 0.2f, 3.5f, oz - 0.1f, 0.0f, m);
	add_part (p, fractured (box_solid (6.0f, 0.6f, 0.8f), LRG_FRACTURE_PATTERN_VORONOI, 12, 95, TRUE), stone, m);
	g_object_set (p, "strength-scale", 0.08, NULL);
	return p;
}

/* build_terrain:
 * 8 x 8 flat chunks of 16 m round the town (material 0 grass; craters
 * scorch to material 1). */
static LrgTerrain *
build_terrain (void)
{
	LrgTerrain *terrain = lrg_terrain_new (32, 16.0f);
	gfloat      heights[33 * 33];
	guint       mats[32 * 32];
	gint        cx;
	gint        cz;

	memset (heights, 0, sizeof heights);
	memset (mats, 0, sizeof mats);
	for (cz = -4; cz < 4; cz++)
		for (cx = -4; cx < 4; cx++)
			lrg_terrain_set_chunk (terrain, cx, cz, heights, G_N_ELEMENTS (heights), mats, NULL, NULL);
	return terrain;
}

/* build_car:
 * A 4 x 1.4 x 2 m car body of 2 mm steel on a 1200 kg dynamic box. */
static LrgDeformableMesh *
build_car (LrgDynamicsWorld *dyn,
           guint            *body)
{
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (2.0f, 0.7f, 1.0f);
	LrgDeformableMesh         *car = lrg_deformable_mesh_new ("car", NULL);
	const gfloat               half[3] = { 2.0f, 0.7f, 1.0f };
	const gfloat               at[3] = { -22.0f, 0.75f, -8.5f };
	const guint8               paint[4] = { 40, 90, 170, 255 };

	lrg_deformable_mesh_set_box (car, half, 10, NULL);
	g_object_set (car, "thickness", 0.002, "dent-radius", 0.5, NULL);
	lrg_deformable_mesh_set_color (car, paint);
	lrg_dynamics_world_add_body (dyn, box, LRG_DYNAMICS_BODY_DYNAMIC, 1200.0f, at, NULL, body, NULL);
	lrg_deformable_mesh_set_body (car, *body);
	return car;
}

/* build_barrier:
 * A concrete barrier block in the car's path. */
static LrgDestructibleMesh *
build_barrier (void)
{
	g_autoptr(LrgDestructionMaterial) concrete = lrg_destruction_material_new_preset ("concrete", NULL);
	LrgDestructibleMesh              *b = lrg_destructible_mesh_new ("barrier");
	gfloat                            m[16];

	place (-11.0f, 0.0f, -9.75f, 0.0f, m);
	add_part (b, fractured (box_solid (0.8f, 1.0f, 2.5f), LRG_FRACTURE_PATTERN_VORONOI, 10, 7, TRUE),
	          concrete, m);
	g_object_set (b, "strength-scale", 0.3, NULL);
	return b;
}

static void
town_init (Town *t)
{
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat g[3] = { 0.0f, -9.81f, 0.0f };
	guint        ground;
	guint        i;

	memset (t, 0, sizeof *t);
	t->dynamics = lrg_dynamics_world_new ();
	lrg_dynamics_world_set_gravity (t->dynamics, g, NULL);
	/* a safety floor far below the terrain's heightfields */
	lrg_dynamics_world_add_plane (t->dynamics, up, -20.0f, &ground, NULL);
	t->destruction = lrg_destruction_world_new ();
	lrg_destruction_world_set_dynamics (t->destruction, t->dynamics);
	t->meshes = g_ptr_array_new_with_free_func (g_object_unref);

	t->brick = lrg_destruction_material_new_preset ("brick", NULL);
	t->house = build_building (t, -4.0f, -3.0f);
	t->building = g_object_ref (lrg_destructible_structure_get_mesh (t->house));
	{
		gdouble lo[3];
		gdouble hi[3];

		/* before it stands: the whole of every member */
		lrg_destructible_get_bounds (LRG_DESTRUCTIBLE (t->building), lo, hi);
		t->east_x = hi[0];
	}
	t->fence = build_fence (-5.0f, 6.0f);
	t->pillars = build_pillars (8.0f, -1.0f);
	t->barrier = build_barrier ();
	g_ptr_array_add (t->meshes, t->building);
	g_ptr_array_add (t->meshes, t->fence);
	g_ptr_array_add (t->meshes, t->pillars);
	g_ptr_array_add (t->meshes, t->barrier);
	for (i = 0; i < t->meshes->len; i++)
	{
		g_autoptr(GError) error = NULL;

		if (!lrg_destruction_world_add (t->destruction, g_ptr_array_index (t->meshes, i), &error))
			g_error ("add: %s", error->message);
	}
	/* the ground digs craters; the car dents */
	t->terrain = build_terrain ();
	t->ground = lrg_destructible_terrain_new ("ground", t->terrain, NULL);
	g_object_set (t->ground, "scorch-material", 1, "crater-scale", 0.7, "max-depth", 1.2, NULL);
	lrg_destruction_world_add (t->destruction, LRG_DESTRUCTIBLE (t->ground), NULL);
	t->car = build_car (t->dynamics, &t->car_body);
	lrg_destruction_world_add (t->destruction, LRG_DESTRUCTIBLE (t->car), NULL);
}

static void
town_clear (Town *t)
{
	guint i;

	for (i = 0; t->meshes != NULL && i < t->meshes->len; i++)
		lrg_destructible_mesh_release_gpu (g_ptr_array_index (t->meshes, i));
	if (t->car != NULL)
		lrg_deformable_mesh_release_gpu (t->car);
	if (t->terrain != NULL)
		lrg_terrain_unload (t->terrain);
	g_clear_object (&t->destruction);
	g_clear_object (&t->car);
	g_clear_object (&t->ground);
	g_clear_object (&t->terrain);
	g_clear_pointer (&t->meshes, g_ptr_array_unref);
	g_clear_object (&t->house);
	g_clear_object (&t->brick);
	g_clear_object (&t->dynamics);
}

/* town_step:
 * One fixed step: physics, then the destruction world (queued damage,
 * stress, falling clusters, debris). */
static void
town_step (Town *t)
{
	lrg_dynamics_world_step (t->dynamics, (gfloat) STEP, NULL, NULL);
	lrg_destruction_world_step (t->destruction, STEP);
}

/* fire:
 * The tool's damage event at @p (from the direction @dir). */
static void
fire (Town          *t,
      Tool           tool,
      const gdouble *p,
      const gdouble *dir)
{
	g_autoptr(LrgDamageEvent) ev = NULL;

	switch (tool)
	{
	case TOOL_ROCKET:
		ev = lrg_damage_event_new_explosion (p, 2.2, 6.0e6);
		break;
	case TOOL_HAMMER:
		ev = lrg_damage_event_new_impact (p, dir, 4000.0, 8.0, 0.6);
		break;
	case TOOL_CANNON:
		ev = lrg_damage_event_new_projectile (p, dir, 40.0, 300.0, 0.4, 1.5);
		break;
	case TOOL_CUTTER:
	case N_TOOLS:
	default:
		ev = lrg_damage_event_new_slice (p, dir, 3.0, 2.0e6);
		break;
	}
	if (ev != NULL)
		lrg_destruction_world_queue_damage (t->destruction, ev, NULL);
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

/* draw_stress:
 * Every unbroken bond as a line between its nodes, green (idle) to red
 * (at its limit). */
static void
draw_stress (LrgDestructibleMesh *mesh)
{
	LrgStressSolver *s = lrg_destructible_mesh_get_stress_solver (mesh);
	guint            i;

	if (s == NULL)
		return;
	for (i = 0; i < lrg_stress_solver_get_bond_count (s); i++)
	{
		guint   a;
		guint   b;
		gdouble pa[3];
		gdouble pb[3];
		gdouble load;
		gfloat  k;

		if (lrg_stress_solver_is_bond_broken (s, i))
			continue;
		lrg_stress_solver_get_bond_nodes (s, i, &a, &b);
		lrg_stress_solver_get_node_position (s, a, pa);
		lrg_stress_solver_get_node_position (s, b, pb);
		load = lrg_stress_solver_get_bond_load (s, i);
		k = (gfloat) CLAMP (sqrt (load), 0.0, 1.0);
		DrawLine3D ((Vector3) { (gfloat) pa[0], (gfloat) pa[1], (gfloat) pa[2] },
		            (Vector3) { (gfloat) pb[0], (gfloat) pb[1], (gfloat) pb[2] },
		            (Color) { (guint8) (40 + 215 * k), (guint8) (220 - 180 * k), 40, 255 });
	}
}

/* view_preset:
 * Named camera placements and scripted events for screenshots. */
typedef struct
{
	const gchar *name;
	gfloat       target[3];
	gfloat       yaw;
	gfloat       pitch;
	gfloat       distance;
	gboolean     stress;
} View;

static const View views[] = {
	{ "overview", { 1.0f, 1.5f, 1.0f }, 3.75f, 0.40f, 27.0f, FALSE },
	{ "building", { -1.0f, 2.8f, -2.0f }, 3.75f, 0.28f, 17.0f, FALSE },
	{ "collapse", { -1.0f, 2.2f, -2.0f }, 3.85f, 0.32f, 17.0f, FALSE },
	{ "glass",    { -1.5f, 4.6f, -3.0f }, 3.30f, 0.10f, 6.5f, FALSE },
	{ "fence",    { 0.0f, 0.8f, 6.0f }, 0.35f, 0.35f, 9.0f, FALSE },
	{ "pillars",  { 10.5f, 2.0f, -0.7f }, 3.45f, 0.25f, 11.0f, FALSE },
	{ "stress",   { -1.0f, 2.8f, -2.0f }, 3.75f, 0.28f, 17.0f, TRUE },
	{ "debris",   { -2.5f, 0.8f, -3.0f }, 3.95f, 0.55f, 12.0f, FALSE },
	{ "crater",   { 14.0f, 0.0f, 10.0f }, 3.6f, 0.62f, 14.0f, FALSE },
	{ "deform",   { -12.0f, 0.8f, -9.0f }, 3.55f, 0.35f, 9.0f, FALSE },
	{ "annex",    { 4.6f, 2.4f, 0.0f }, 0.90f, 0.20f, 14.0f, FALSE },
};

static const View *
find_view (const gchar *name)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (views); i++)
		if (g_strcmp0 (views[i].name, name) == 0)
			return &views[i];
	return NULL;
}

/* script:
 * The events a view fires at a given frame (screenshots are fixed-step,
 * so the same frames always give the same picture). */
static void
script (Town        *t,
        const gchar *view,
        guint        frame)
{
	const gdouble down[3] = { 0.0, -1.0, 0.0 };
	const gdouble in[3] = { 0.0, 0.0, 1.0 };

	if (g_strcmp0 (view, "building") == 0 || g_strcmp0 (view, "collapse") == 0 ||
	    g_strcmp0 (view, "stress") == 0 || g_strcmp0 (view, "debris") == 0)
	{
		/* a rocket into the front-left corner, then one into the side */
		if (frame == 10)
		{
			const gdouble p[3] = { -3.8, 1.0, -3.0 };
			fire (t, TOOL_ROCKET, p, down);
		}
		if (frame == 40 && g_strcmp0 (view, "stress") != 0)
		{
			const gdouble p[3] = { -4.0, 1.2, 0.0 };
			fire (t, TOOL_ROCKET, p, down);
		}
		/* the collapse view takes the rest of the front out: walls
		 * under their own weight hold on what is left of a foot */
		if (g_strcmp0 (view, "collapse") == 0)
		{
			const gdouble feet[3][3] = { { 0.0, 1.0, -3.2 }, { 3.8, 1.0, -3.0 }, { 4.0, 1.2, 0.0 } };
			guint         k;

			for (k = 0; k < 3; k++)
				if (frame == 60 + 15 * k)
					fire (t, TOOL_ROCKET, feet[k], down);
		}
	}
	else if (g_strcmp0 (view, "glass") == 0 && frame == 10)
	{
		const gdouble p[3] = { -2.0, 4.8, -3.0 };
		fire (t, TOOL_HAMMER, p, in);
	}
	else if (g_strcmp0 (view, "fence") == 0 && frame == 10)
	{
		const gdouble p[3] = { 0.0, 0.8, 6.1 };
		fire (t, TOOL_CANNON, p, in);
	}
	else if (g_strcmp0 (view, "pillars") == 0 && frame == 10)
	{
		const gdouble p[3] = { 10.8, 1.0, -0.7 };
		fire (t, TOOL_ROCKET, p, down);
	}
	else if (g_strcmp0 (view, "crater") == 0 && (frame == 10 || frame == 30 || frame == 50))
	{
		const gdouble p[3] = { 12.0 + 0.2 * frame, 0.2, 8.0 + 0.1 * frame };
		fire (t, TOOL_ROCKET, p, down);
	}
	else if (g_strcmp0 (view, "annex") == 0)
	{
		/* an annex built onto the standing house: the pier, then the
		 * roof (bonded to the house's east wall and the pier's top); then
		 * the pier is taken away: the roof's bond to the wall cannot carry
		 * it alone, it breaks off and falls, and the house stands */
		if (frame == 20)
			annex_add (t, FALSE);
		else if (frame == 40)
			annex_add (t, TRUE);
		else if (frame == 120)
			lrg_destructible_structure_remove_member (t->house, "annex-pier");
	}
	else if (g_strcmp0 (view, "deform") == 0 && frame == 10)
	{
		/* the car drives into the barrier at 50 km/h */
		const gfloat v[3] = { 14.0f, 0.0f, 0.0f };

		lrg_dynamics_world_set_linear_velocity (t->dynamics, t->car_body, v, NULL);
	}
}

/* ==========================================================================
 * Self-test (headless)
 * ========================================================================== */

static gint
self_test (void)
{
	Town  t;
	guint frame;
	guint attached;
	guint v;

	town_init (&t);
	attached = lrg_destructible_mesh_count_chunks (t.building, LRG_DESTRUCTION_CHUNK_ATTACHED);
	for (frame = 0; frame < 240; frame++)
	{
		script (&t, "collapse", frame);
		town_step (&t);
	}
	g_print ("building: %u chunks, %u standing after the blasts, %u falling, %u gone, %u clusters\n",
	         lrg_destructible_mesh_get_chunk_count (t.building),
	         lrg_destructible_mesh_count_chunks (t.building, LRG_DESTRUCTION_CHUNK_ATTACHED),
	         lrg_destructible_mesh_count_chunks (t.building, LRG_DESTRUCTION_CHUNK_FALLING),
	         lrg_destructible_mesh_count_chunks (t.building, LRG_DESTRUCTION_CHUNK_GONE),
	         lrg_destructible_mesh_get_cluster_count (t.building));
	if (lrg_destructible_mesh_count_chunks (t.building, LRG_DESTRUCTION_CHUNK_ATTACHED) >= attached)
	{
		g_printerr ("self-test: nothing broke\n");
		town_clear (&t);
		return 1;
	}

	/* the --tour sequence, shorter: every view's script from its frame 0
	 * after a restore, which must stand the building up whole again */
	for (v = 0; v < G_N_ELEMENTS (views); v++)
	{
		town_restore (&t);
		if (lrg_destructible_mesh_count_chunks (t.building, LRG_DESTRUCTION_CHUNK_ATTACHED) != attached)
		{
			g_printerr ("self-test: tour: the restore before %s left the building broken\n", views[v].name);
			town_clear (&t);
			return 1;
		}
		for (frame = 0; frame < SELF_TEST_TOUR_FRAMES; frame++)
		{
			script (&t, views[v].name, frame);
			town_step (&t);
		}
	}
	g_print ("tour: %u views, each restored whole\n", (guint) G_N_ELEMENTS (views));

	/* the house's members: the annex joins the standing house and its
	 * roof stands on the pier and the house's wall; without the pier the
	 * roof comes down and the house stands */
	town_restore (&t);
	for (frame = 0; frame < 200; frame++)
	{
		script (&t, "annex", frame);
		town_step (&t);
		if (frame == 100 &&
		    lrg_destructible_structure_count_member_chunks (t.house, "annex-roof", LRG_DESTRUCTION_CHUNK_ATTACHED) == 0)
		{
			g_printerr ("self-test: annex: the roof did not stand on the pier and the house\n");
			town_clear (&t);
			return 1;
		}
	}
	g_print ("annex: %u members, roof %u/%u chunks still up without the pier\n",
	         lrg_destructible_structure_get_member_count (t.house),
	         lrg_destructible_structure_count_member_chunks (t.house, "annex-roof", LRG_DESTRUCTION_CHUNK_ATTACHED),
	         lrg_fracture_get_chunk_count (lrg_destructible_mesh_get_part_fracture (
	             t.building, lrg_destructible_structure_get_member_part (t.house, "annex-roof"))));
	if (lrg_destructible_structure_has_member (t.house, "annex-pier") ||
	    lrg_destructible_structure_count_member_chunks (t.house, "ground-east", LRG_DESTRUCTION_CHUNK_ATTACHED) == 0)
	{
		g_printerr ("self-test: annex: the pier did not leave or the house fell\n");
		town_clear (&t);
		return 1;
	}
	town_restore (&t);
	if (lrg_destructible_structure_get_member_count (t.house) != 14 ||
	    lrg_destructible_mesh_count_chunks (t.building, LRG_DESTRUCTION_CHUNK_ATTACHED) != attached)
	{
		g_printerr ("self-test: annex: the restore did not give back the house\n");
		town_clear (&t);
		return 1;
	}
	town_clear (&t);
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
	g_autoptr(GrlWindow)      window = NULL;
	g_autoptr(LrgCamera3D)    camera = NULL;
	g_autoptr(LrgLightSet)    lights = NULL;
	g_autoptr(LrgSkyDome)     sky = NULL;
	g_autofree gchar         *opt_view = NULL;
	g_autofree gchar         *opt_screenshot = NULL;
	gint                      opt_frames = 120;
	gint                      opt_width = 1920;
	gint                      opt_height = 1080;
	gboolean                  opt_self_test = FALSE;
	gboolean                  opt_license = FALSE;
	gboolean                  opt_unlit = FALSE;
	gboolean                  opt_tour = FALSE;
	Town                      town;
	Tool                      tool = TOOL_ROCKET;
	const View               *view;
	gfloat                    target[3];
	gfloat                    yaw;
	gfloat                    pitch;
	gfloat                    distance;
	guint                     frame = 0;
	guint                     view_frame = 0;  /* frames since the view started */
	guint                     tour_index = 0;
	guint                     i;
	GOptionEntry entries[] = {
		{ "view", 'v', 0, G_OPTION_ARG_STRING, &opt_view,
		  "Camera and scripted events: overview, building, collapse, glass, fence, pillars, stress, debris, crater, deform, annex", "NAME" },
		{ "screenshot", 's', 0, G_OPTION_ARG_FILENAME, &opt_screenshot,
		  "Run fixed steps, save a PNG after --frames frames and exit", "PATH" },
		{ "frames", 'f', 0, G_OPTION_ARG_INT, &opt_frames, "Frames before --screenshot (default 120)", "N" },
		{ "width", 0, 0, G_OPTION_ARG_INT, &opt_width, "Window width (default 1920)", "W" },
		{ "height", 0, 0, G_OPTION_ARG_INT, &opt_height, "Window height (default 1080)", "H" },
		{ "unlit", 0, 0, G_OPTION_ARG_NONE, &opt_unlit, "Draw without the light set", NULL },
		{ "tour", 't', 0, G_OPTION_ARG_NONE, &opt_tour,
		  "Visit every view in turn with its scripted events (5 s each, restored between views)", NULL },
		{ "self-test", 0, 0, G_OPTION_ARG_NONE, &opt_self_test, "Run the collapse headless and check it", NULL },
		{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license and exit", NULL },
		{ NULL }
	};

	context = g_option_context_new ("- destructible environments");
	g_option_context_add_main_entries (context, entries, NULL);
	g_option_context_set_description (context,
		"Examples:\n"
		"  game-destruction\n"
		"  game-destruction --view collapse --frames 150 --screenshot collapse.png\n"
		"  game-destruction --view stress --frames 30 --screenshot stress.png\n"
		"  game-destruction --tour\n"
		"  game-destruction --tour --frames 1600 --screenshot tour.png\n"
		"  game-destruction --self-test\n");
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

	/* a tour starts at the first view (--view is ignored) */
	view = opt_tour ? &views[0] : find_view (opt_view != NULL ? opt_view : "overview");
	if (view == NULL)
	{
		g_printerr ("game-destruction: unknown view %s\n", opt_view);
		return 1;
	}
	memcpy (target, view->target, sizeof target);
	yaw = view->yaw;
	pitch = view->pitch;
	distance = view->distance;

	town_init (&town);
	town.stress_overlay = view->stress;

	SetConfigFlags (FLAG_MSAA_4X_HINT);
	window = grl_window_new (opt_width, opt_height, "libregnum - destruction");
	grl_window_set_target_fps (window, 60);
	camera = lrg_camera3d_new ();
	lrg_camera3d_set_fovy (camera, 50.0f);
	lights = lrg_light_set_new ();
	sky = lrg_sky_dome_new ();
	lrg_sky_dome_set_time_of_day (sky, 11.0f);
	if (!opt_unlit && lrg_light_set_get_shader (lights) != NULL)
	{
		for (i = 0; i < town.meshes->len; i++)
			lrg_destructible_mesh_set_shader (g_ptr_array_index (town.meshes, i), lrg_light_set_get_shader (lights));
		lrg_deformable_mesh_set_shader (town.car, lrg_light_set_get_shader (lights));
		lrg_terrain_set_shader (town.terrain, lrg_light_set_get_shader (lights));
	}
	/* grass and scorched earth */
	{
		GrlColor             grass = { 96, 122, 72, 255 };
		GrlColor             burnt = { 52, 44, 36, 255 };
		g_autoptr(GrlImage)  gi = grl_image_new_color (4, 4, &grass);
		g_autoptr(GrlImage)  bi = grl_image_new_color (4, 4, &burnt);
		g_autoptr(GrlTexture) gt = grl_texture_new_from_image (gi);
		g_autoptr(GrlTexture) bt = grl_texture_new_from_image (bi);

		lrg_terrain_set_material_texture (town.terrain, 0, gt);
		lrg_terrain_set_material_texture (town.terrain, 1, bt);
	}
	{
		GrlVector3 sun;
		GrlColor   sun_color;
		GrlColor   amb = { 92, 96, 110, 255 };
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
		gfloat     eye[3];
		GrlVector3 cam;
		GrlColor   horizon;

		/* input (interactive runs only; a tour is hands off) */
		if (opt_screenshot == NULL && !opt_tour)
		{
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
			distance = CLAMP (distance * (1.0f - 0.1f * GetMouseWheelMove ()), 3.0f, 80.0f);
			for (i = 0; i < N_TOOLS; i++)
				if (IsKeyPressed (KEY_ONE + (gint) i))
					tool = (Tool) i;
			if (IsKeyPressed (KEY_TAB))
				town.stress_overlay = !town.stress_overlay;
			if (IsKeyPressed (KEY_R))
				town_restore (&town);
			if (IsMouseButtonPressed (MOUSE_BUTTON_LEFT))
			{
				Camera3D  rc = { 0 };
				Ray       ray;
				LrgRayHit hit;
				gfloat    o[3];
				gfloat    d[3];

				eye[0] = target[0] + distance * cosf (pitch) * sinf (yaw);
				eye[1] = target[1] + distance * sinf (pitch);
				eye[2] = target[2] + distance * cosf (pitch) * cosf (yaw);
				rc.position = (Vector3) { eye[0], eye[1], eye[2] };
				rc.target = (Vector3) { target[0], target[1], target[2] };
				rc.up = (Vector3) { 0.0f, 1.0f, 0.0f };
				rc.fovy = 50.0f;
				rc.projection = CAMERA_PERSPECTIVE;
				ray = GetScreenToWorldRay (GetMousePosition (), rc);
				/* the ray's length is the reach: 200 m */
				o[0] = ray.position.x; o[1] = ray.position.y; o[2] = ray.position.z;
				d[0] = ray.direction.x * 200.0f; d[1] = ray.direction.y * 200.0f; d[2] = ray.direction.z * 200.0f;
				if (lrg_dynamics_world_raycast (town.dynamics, o, d, 1.0f, LRG_PHYSICS_LAYERS_ALL, G_MAXUINT, &hit))
				{
					gdouble p[3] = { hit.point[0], hit.point[1], hit.point[2] };
					gdouble dd[3] = { ray.direction.x, ray.direction.y, ray.direction.z };

					fire (&town, tool, p, dd);
				}
			}
		}
		else
			script (&town, view->name, view_frame);

		town_step (&town);

		eye[0] = target[0] + distance * cosf (pitch) * sinf (yaw);
		eye[1] = target[1] + distance * sinf (pitch);
		eye[2] = target[2] + distance * cosf (pitch) * cosf (yaw);
		lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
		lrg_camera3d_set_target_xyz (camera, target[0], target[1], target[2]);
		lrg_sky_dome_get_horizon_color (sky, &horizon);

		lrg_terrain_upload (town.terrain, NULL);
		grl_window_begin_drawing (window);
		lrg_light_set_apply (lights, eye[0], eye[1], eye[2]);
		ClearBackground ((Color) { horizon.r, horizon.g, horizon.b, 255 });
		lrg_camera_begin (LRG_CAMERA (camera));
		cam.x = eye[0];
		cam.y = eye[1];
		cam.z = eye[2];
		lrg_sky_dome_draw (sky, &cam);
		lrg_terrain_draw (town.terrain);
		lrg_deformable_mesh_draw (town.car);
		for (i = 0; i < town.meshes->len; i++)
			lrg_destructible_mesh_draw (g_ptr_array_index (town.meshes, i));
		if (town.stress_overlay)
		{
			/* the bonds over the chunks: lines drawn without depth test */
			rlDrawRenderBatchActive ();
			rlDisableDepthTest ();
			for (i = 0; i < town.meshes->len; i++)
				draw_stress (g_ptr_array_index (town.meshes, i));
			rlDrawRenderBatchActive ();
			rlEnableDepthTest ();
		}
		lrg_camera_end (LRG_CAMERA (camera));

		DrawRectangle (12, 12, 640, 64, (Color) { 0, 0, 0, 120 });
		DrawText (TextFormat ("tool %s (1-4)  building: %u standing  %u falling  %u gone  debris %u",
		                      tool_names[tool],
		                      lrg_destructible_mesh_count_chunks (town.building, LRG_DESTRUCTION_CHUNK_ATTACHED),
		                      lrg_destructible_mesh_count_chunks (town.building, LRG_DESTRUCTION_CHUNK_FALLING),
		                      lrg_destructible_mesh_count_chunks (town.building, LRG_DESTRUCTION_CHUNK_GONE),
		                      lrg_debris_manager_get_piece_count (
		                          lrg_destruction_world_get_debris_manager (town.destruction))),
		          24, 22, 18, RAYWHITE);
		if (opt_tour)
			DrawText (TextFormat ("tour: %s (%u/%u)   Esc: quit", view->name, tour_index + 1,
			                      (guint) G_N_ELEMENTS (views)), 24, 46, 18, RAYWHITE);
		else
			DrawText ("click: fire   Tab: stress overlay   R: restore   right drag: orbit", 24, 46, 18, RAYWHITE);
		{
			const gchar *worst = NULL;
			gdouble      down = worst_member (&town, &worst);

			/* the house's members (LrgDestructibleStructure) */
			DrawRectangle (12, 80, 640, 28, (Color) { 0, 0, 0, 120 });
			if (worst != NULL)
				DrawText (TextFormat ("house: %u members   worst: %s %d%% down",
				                      lrg_destructible_structure_get_member_count (town.house), worst,
				                      (gint) (100.0 * down + 0.5)), 24, 86, 18, RAYWHITE);
			else
				DrawText (TextFormat ("house: %u members, all standing",
				                      lrg_destructible_structure_get_member_count (town.house)), 24, 86, 18, RAYWHITE);
		}

		if (opt_screenshot != NULL && (gint) frame + 1 >= opt_frames)
		{
			Image image;

			rlDrawRenderBatchActive ();
			image = LoadImageFromScreen ();
			if (!ExportImage (image, opt_screenshot))
				g_printerr ("game-destruction: could not write %s\n", opt_screenshot);
			UnloadImage (image);
			grl_window_end_drawing (window);
			break;
		}
		grl_window_end_drawing (window);
		frame++;
		view_frame++;

		/* the tour: after TOUR_FRAMES the town is restored and the next
		 * view starts its script from frame 0 with its own camera */
		if (opt_tour && view_frame >= TOUR_FRAMES)
		{
			tour_index = (tour_index + 1) % G_N_ELEMENTS (views);
			view = &views[tour_index];
			town_restore (&town);
			memcpy (target, view->target, sizeof target);
			yaw = view->yaw;
			pitch = view->pitch;
			distance = view->distance;
			town.stress_overlay = view->stress;
			view_frame = 0;
		}
	}

	town_clear (&town);
	return 0;
}
