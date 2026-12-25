/* lrg-air-report.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirReport.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../world3d/components/lrg-audio-listener-component.h"
#include "../world3d/components/lrg-audio-source-component.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-terrain-component.h"
#include "../world3d/lrg-bounding-box3d.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-air-charge-component.h"
#include "lrg-air-component.h"
#include "lrg-air-component-private.h"
#include "lrg-air-devices.h"
#include "lrg-air-grid-private.h"
#include "lrg-air-gun-component.h"
#include "lrg-air-pane-component-private.h"
#include "../bond/lrg-bond-component.h"
#include "lrg-air-report-private.h"
#include "lrg-air-share-private.h"
#include "lrg-air-smoke-component.h"
#include "lrg-air-surface-component.h"

#define SPEECH_BAND  4u                 /* 1 kHz */
#define TOO_LONG     2.5                /* times what rooms are built for */
#define WAVE_BYTES   16u                /* the largest buffer of LrgAirWave on the card, for a cell */
#define WAVE_TOTAL   64u                /* all of them */
#define MOST_MEMORY  (G_GUINT64_CONSTANT (6) << 30)

struct _LrgAirReport
{
	GObject         parent_instance;

	GPtrArray      *findings;
	GPtrArray      *guesses;
	LrgAirSnapshot *snapshot;
	GPtrArray      *things;             /* LrgEntity3D of the level, until the end */
	LrgAirGrid     *grid;               /* likewise */
	gboolean        has_flow;
	gboolean        full;               /* there is a box */
	gfloat          min[3];
	gfloat          max[3];
};

G_DEFINE_FINAL_TYPE (LrgAirReport, lrg_air_report, G_TYPE_OBJECT)
G_DEFINE_BOXED_TYPE (LrgAirFinding, lrg_air_finding, lrg_air_finding_copy, lrg_air_finding_free)
G_DEFINE_BOXED_TYPE (LrgAirGuess, lrg_air_guess, lrg_air_guess_copy, lrg_air_guess_free)

GType
lrg_air_guess_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_AIR_GUESS_SAID, "LRG_AIR_GUESS_SAID", "said" },
			{ LRG_AIR_GUESS_MATERIAL, "LRG_AIR_GUESS_MATERIAL", "material" },
			{ LRG_AIR_GUESS_NAME, "LRG_AIR_GUESS_NAME", "name" },
			{ LRG_AIR_GUESS_NOTHING, "LRG_AIR_GUESS_NOTHING", "nothing" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgAirGuessKind", values));
	}
	return (GType) type;
}

GType
lrg_air_finding_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_AIR_FINDING_NO_AIR, "LRG_AIR_FINDING_NO_AIR", "no-air" },
			{ LRG_AIR_FINDING_TWO_AIRS, "LRG_AIR_FINDING_TWO_AIRS", "two-airs" },
			{ LRG_AIR_FINDING_OUTSIDE, "LRG_AIR_FINDING_OUTSIDE", "outside" },
			{ LRG_AIR_FINDING_IN_WALL, "LRG_AIR_FINDING_IN_WALL", "in-wall" },
			{ LRG_AIR_FINDING_BARE, "LRG_AIR_FINDING_BARE", "bare" },
			{ LRG_AIR_FINDING_UNKNOWN, "LRG_AIR_FINDING_UNKNOWN", "unknown" },
			{ LRG_AIR_FINDING_TOO_LARGE, "LRG_AIR_FINDING_TOO_LARGE", "too-large" },
			{ LRG_AIR_FINDING_SILENT, "LRG_AIR_FINDING_SILENT", "silent" },
			{ LRG_AIR_FINDING_NOT_CLOSED, "LRG_AIR_FINDING_NOT_CLOSED", "not-closed" },
			{ LRG_AIR_FINDING_NOT_JOINED, "LRG_AIR_FINDING_NOT_JOINED", "not-joined" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgAirFindingKind", values));
	}
	return (GType) type;
}

LrgAirFinding *
lrg_air_finding_copy (const LrgAirFinding *finding)
{
	LrgAirFinding *copy;

	g_return_val_if_fail (finding != NULL, NULL);
	copy = g_memdup2 (finding, sizeof *finding);
	copy->guid = g_strdup (finding->guid);
	copy->text = g_strdup (finding->text);
	return copy;
}

void
lrg_air_finding_free (LrgAirFinding *finding)
{
	if (finding == NULL)
		return;
	g_free (finding->guid);
	g_free (finding->text);
	g_free (finding);
}

LrgAirGuess *
lrg_air_guess_copy (const LrgAirGuess *guess)
{
	LrgAirGuess *copy;

	g_return_val_if_fail (guess != NULL, NULL);
	copy = g_memdup2 (guess, sizeof *guess);
	copy->guid = g_strdup (guess->guid);
	copy->name = g_strdup (guess->name);
	copy->material = g_strdup (guess->material);
	return copy;
}

void
lrg_air_guess_free (LrgAirGuess *guess)
{
	if (guess == NULL)
		return;
	g_free (guess->guid);
	g_free (guess->name);
	g_free (guess->material);
	g_free (guess);
}

gfloat
lrg_air_room_get_reverberation (const LrgAirRoom *room,
                                guint             band)
{
	g_return_val_if_fail (room != NULL && band < LRG_AIR_N_BANDS, 0.0f);

	if (room->outside || room->absorption[band] <= 0.0f)
		return 0.0f;
	return 0.161f * room->volume / room->absorption[band];
}

/* ==========================================================================
 * Looking
 * ========================================================================== */

static void G_GNUC_PRINTF (6, 7)
found (LrgAirReport      *self,
       LrgAirFindingKind  kind,
       gboolean           serious,
       LrgEntity3D       *entity,
       const gfloat      *point,
       const gchar       *format,
       ...)
{
	LrgAirFinding *f = g_new0 (LrgAirFinding, 1);
	va_list        args;

	f->kind = kind;
	f->serious = serious;
	f->guid = entity != NULL ? g_strdup (lrg_entity3d_ensure_guid (entity)) : NULL;
	if (point != NULL)
		memcpy (f->point, point, sizeof f->point);
	else if (entity != NULL)
		lrg_entity3d_get_world_position (entity, f->point);
	va_start (args, format);
	f->text = g_strdup_vprintf (format, args);
	va_end (args);
	g_ptr_array_add (self->findings, f);
}

static const gchar *
name_of (LrgEntity3D *entity)
{
	const gchar *name = lrg_entity3d_get_name (entity);

	return name != NULL && *name != '\0' ? name : "(no name)";
}

/* The box around what an entity shows, or else what can be hit of it, in its own
 * space.  lrg_entity3d_get_world_bounds() is the ball around a collider, which
 * for a long wall holds the whole house. */
static gboolean
get_shape (LrgEntity3D *entity,
           gfloat      *lo,
           gfloat      *hi)
{
	LrgComponent    *c = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	LrgBoundingBox3D box;
	guint            k;

	if (c != NULL && lrg_mesh_renderer_component_get_local_bounds (LRG_MESH_RENDERER_COMPONENT (c), &box))
	{
		lo[0] = box.min.x;
		lo[1] = box.min.y;
		lo[2] = box.min.z;
		hi[0] = box.max.x;
		hi[1] = box.max.y;
		hi[2] = box.max.z;
		return TRUE;
	}
	c = lrg_entity3d_get_component (entity, LRG_TYPE_COLLIDER_COMPONENT3D);
	if (c != NULL && lrg_collider_component3d_get_kind (LRG_COLLIDER_COMPONENT3D (c)) == LRG_COLLIDER3D_BOX)
	{
		gfloat half[3];
		gfloat offset[3];

		lrg_collider_component3d_get_half_extents (LRG_COLLIDER_COMPONENT3D (c), half);
		lrg_collider_component3d_get_offset (LRG_COLLIDER_COMPONENT3D (c), offset);
		for (k = 0; k < 3; k++)
		{
			lo[k] = offset[k] - half[k];
			hi[k] = offset[k] + half[k];
		}
		return TRUE;
	}
	if (!lrg_entity3d_get_local_bounds (entity, &box))
		return FALSE;
	lo[0] = box.min.x;
	lo[1] = box.min.y;
	lo[2] = box.min.z;
	hi[0] = box.max.x;
	hi[1] = box.max.y;
	hi[2] = box.max.z;
	return TRUE;
}

static gboolean
is_solid (LrgEntity3D *entity)
{
	for (; entity != NULL; entity = lrg_entity3d_get_parent (entity))
	{
		LrgComponent *c = lrg_entity3d_get_component (entity, LRG_TYPE_AIR_SURFACE_COMPONENT);

		if (c != NULL && lrg_component_get_enabled (c))
			return lrg_air_surface_component_get_solid (LRG_AIR_SURFACE_COMPONENT (c));
	}
	return TRUE;
}

/* What is drawn or hit, with its material and the box around it all. */
static GPtrArray *
collect_things (LrgAirReport *self,
                LrgWorld3D   *world)
{
	static GType (*const types[]) (void) = { lrg_mesh_renderer_component_get_type, lrg_terrain_component_get_type,
		                                     lrg_collider_component3d_get_type };
	g_autoptr(GHashTable) seen = g_hash_table_new (NULL, NULL);
	GPtrArray            *things = g_ptr_array_new ();
	gfloat                all[2][3] = { { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT }, { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT } };
	guint                 t;
	guint                 i;
	guint                 k;

	memcpy (self->min, all[0], sizeof self->min);
	memcpy (self->max, all[1], sizeof self->max);
	for (t = 0; t < G_N_ELEMENTS (types); t++)
	{
		g_autoptr(GPtrArray) list = lrg_world3d_get_components_of_type (world, types[t] ());

		for (i = 0; i < list->len; i++)
		{
			LrgComponent              *c = g_ptr_array_index (list, i);
			LrgEntity3D               *entity = lrg_component_get_entity (c);
			g_autoptr(LrgAirMaterial)  material = NULL;
			g_autofree gchar          *hint = NULL;
			gfloat                     own[2][3];
			LrgAirGuess               *guess;
			LrgAirGuessKind            kind;

			if (entity == NULL || !lrg_component_get_enabled (c) || !lrg_entity3d_is_active_in_hierarchy (entity) || !is_solid (entity)
			    || !g_hash_table_add (seen, entity))
				continue;
			if (t == 0)
				hint = _lrg_air_name_of_material (LRG_MESH_RENDERER_COMPONENT (c));
			material = _lrg_air_material_of_entity (entity, t == 1 ? "terrain" : hint, &kind);
			guess = g_new0 (LrgAirGuess, 1);
			guess->guid = g_strdup (lrg_entity3d_ensure_guid (entity));
			guess->name = g_strdup (lrg_entity3d_get_name (entity));
			guess->material = g_strdup (lrg_air_material_get_name (material));
			guess->kind = kind;
			g_ptr_array_add (self->guesses, guess);
			g_ptr_array_add (things, entity);
			if (get_shape (entity, own[0], own[1]))
			{
				gfloat         lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
				gfloat         hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
				gfloat         m[16];
				gboolean       ground;
				guint          corner;

				lrg_entity3d_get_world_matrix (entity, m);
				for (corner = 0; corner < 8; corner++)
					for (k = 0; k < 3; k++)
					{
						const gfloat p = m[k] * own[corner & 1u][0] + m[4u + k] * own[corner >> 1 & 1u][1] + m[8u + k] * own[corner >> 2][2]
						                 + m[12u + k];

						lo[k] = MIN (lo[k], p);
						hi[k] = MAX (hi[k], p);
					}
				/* a ground to stand on says nothing of how large the place is */
				ground = hi[1] - lo[1] < 1.0f && (hi[0] - lo[0]) * (hi[2] - lo[2]) > 2500.0f;

				for (k = 0; k < 3; k++)
				{
					all[0][k] = MIN (all[0][k], lo[k]);
					all[1][k] = MAX (all[1][k], hi[k]);
					if (ground)
						continue;
					self->min[k] = MIN (self->min[k], lo[k]);
					self->max[k] = MAX (self->max[k], hi[k]);
				}
			}
		}
	}
	/* nothing but a ground */
	if (self->min[0] > self->max[0])
	{
		memcpy (self->min, all[0], sizeof self->min);
		memcpy (self->max, all[1], sizeof self->max);
	}
	self->full = self->min[0] <= self->max[0];
	for (k = 0; k < 3; k++)
	{
		self->min[k] = self->full ? self->min[k] - 1.0f : 0.0f;
		self->max[k] = self->full ? self->max[k] + 1.0f : 0.0f;
	}
	return things;
}

/* A grid of the box that things take, by custom 0.125 m fine. */
static LrgAirGrid *
grid_around_all (LrgAirReport *self)
{
	LrgAirGrid *grid;
	gdouble     volume = 1.0;
	gfloat      size[3];
	guint       k;

	if (!self->full)
		return NULL;
	for (k = 0; k < 3; k++)
	{
		size[k] = MIN (self->max[k] - self->min[k], 4096.0f);
		volume *= size[k];
	}
	grid = lrg_air_grid_new (self->min, size, volume < 2e4 ? 0.125f : volume < 1e6 ? 0.25f : 1.0f);
	lrg_air_grid_set_skip_movers (grid, TRUE);
	return grid;
}

/* The box of an LrgAirFlowComponent, or of an LrgAirSoundComponent, which is
 * around its entity and not above it. */
static gboolean
get_box (LrgComponent *c,
         gboolean      around,
         gfloat       *min,
         gfloat       *size,
         gfloat       *cell)
{
	guint k;

	if (c == NULL || lrg_component_get_entity (c) == NULL)
		return FALSE;
	g_object_get (c, "size-x", &size[0], "size-y", &size[1], "size-z", &size[2], "cell", cell, NULL);
	lrg_entity3d_get_world_position (lrg_component_get_entity (c), min);
	for (k = 0; k < 3; k++)
		if (around || k != 1)
			min[k] -= 0.5f * size[k];
	return TRUE;
}

/* A grid as the level's air will have it, without that air. */
static LrgAirGrid *
grid_like (LrgAirReport    *self,
           LrgWorld3D      *world,
           LrgAirComponent *air)
{
	LrgAirGrid *grid;
	gfloat      min[3];
	gfloat      size[3];
	gfloat      cell;

	if ((air == NULL || !_lrg_air_component_get_box (air, min, size, &cell))
	    && !get_box ((LrgComponent *) lrg_air_flow_component_find (world), FALSE, min, size, &cell)
	    && !get_box ((LrgComponent *) lrg_air_sound_component_find (world), TRUE, min, size, &cell))
		return grid_around_all (self);
	_lrg_air_share_tame_place (min, min);
	grid = lrg_air_grid_new (min, size, _lrg_air_share_fit_cell (size, cell));
	lrg_air_grid_set_skip_movers (grid, TRUE);
	return grid;
}

/* The grid of the level's air, or one that is made to look at. */
static void
look_at_grid (LrgAirReport    *self,
              LrgWorld3D      *world,
              LrgAirComponent *air)
{
	LrgAirSoundComponent  *sound = lrg_air_sound_component_find (world);
	LrgAirFlowComponent   *flow;
	g_autoptr(LrgAirGrid)  grid = NULL;
	guint                  k;

	if (air != NULL)
		(void) lrg_air_component_prepare (air);
	sound = sound != NULL ? sound : lrg_air_sound_component_find (world);
	flow = lrg_air_flow_component_find (world);
	if (flow != NULL && lrg_air_flow_component_get_flow (flow) != NULL)
		grid = g_object_ref (lrg_air_flow_get_grid (lrg_air_flow_component_get_flow (flow)));
	else if (sound != NULL)
	{
		lrg_air_sound_component_sync (sound);
		if (lrg_air_sound_component_get_grid (sound) != NULL)
			grid = g_object_ref (lrg_air_sound_component_get_grid (sound));
	}
	if (grid == NULL)
		grid = grid_around_all (self);
	if (grid == NULL)
		return;
	(void) lrg_air_grid_sync_world (grid, world);
	/* rooms that a wall parts are found one call later */
	for (k = 0; k < 4 && lrg_air_grid_update (grid); k++)
		;
	self->snapshot = lrg_air_grid_ref_snapshot (grid);
}

/* 0: in the air, 1: in something solid, 2: beside the grid */
static guint
where_is (LrgAirReport *self,
          const gfloat *p)
{
	gfloat origin[3];
	guint  n[3];
	gfloat h;
	guint  k;

	if (self->snapshot == NULL || lrg_air_snapshot_get_room_at (self->snapshot, p) != 0)
		return 0;
	lrg_air_snapshot_get_origin (self->snapshot, origin);
	lrg_air_snapshot_get_n_cells (self->snapshot, 0, n);
	h = lrg_air_snapshot_get_cell_size (self->snapshot, 0);
	for (k = 0; k < 3; k++)
		if (p[k] < origin[k] || p[k] >= origin[k] + h * (gfloat) n[k])
			return 2;
	return 1;
}

static gboolean
are_related (LrgEntity3D *a,
             LrgEntity3D *b)
{
	return a == b || lrg_entity3d_is_ancestor_of (a, b) || lrg_entity3d_is_ancestor_of (b, a);
}

/* A thing that needs air around it. */
static void
check_place (LrgAirReport *self,
             GPtrArray    *things,
             LrgEntity3D  *entity,
             const gchar  *what,
             gboolean      has_air)
{
	gfloat p[3];
	guint  where;
	guint  i;

	lrg_entity3d_get_world_position (entity, p);
	where = where_is (self, p);
	if (where == 2 && has_air)
		found (self, LRG_AIR_FINDING_OUTSIDE, TRUE, entity, NULL,
		       "%s \"%s\" is outside the box of the air: there it is open land. Make the box larger or move it.", what, name_of (entity));
	if (where != 1)
		return;
	/* a radio is solid itself; that is not meant */
	for (i = 0; i < things->len; i++)
	{
		LrgEntity3D *other = g_ptr_array_index (things, i);
		gfloat       own[2][3];
		gfloat       in[3];

		if (are_related (entity, other) || !get_shape (other, own[0], own[1]))
			continue;
		lrg_entity3d_inverse_transform_point (other, p, in);
		if (in[0] < own[0][0] || in[0] > own[1][0] || in[1] < own[0][1] || in[1] > own[1][1] || in[2] < own[0][2] || in[2] > own[1][2])
			continue;
		found (self, LRG_AIR_FINDING_IN_WALL, TRUE, entity, NULL,
		       "%s \"%s\" is inside \"%s\", which is solid. Move it into the open.", what, name_of (entity), name_of (other));
		return;
	}
}

static void
check_rooms (LrgAirReport *self)
{
	guint i;

	for (i = 0; i < lrg_air_snapshot_get_n_rooms (self->snapshot); i++)
	{
		const LrgAirRoom *room = lrg_air_snapshot_get_room (self->snapshot, i);
		const gfloat      rings = lrg_air_room_get_reverberation (room, SPEECH_BAND);
		gdouble           built;

		if (room->outside || room->volume < 5.0f)
			continue;
		/* DIN 18041:2016, group A3, for teaching and talking: 0.32 lg V - 0.17 */
		built = MAX (0.32 * log10 (room->volume) - 0.17, 0.2);
		if (rings > TOO_LONG * built)
			found (self, LRG_AIR_FINDING_BARE, FALSE, NULL, room->center,
			       "A room of %.0f m\302\263 rings for %.1f s at 1 kHz; rooms to talk in are built for %.1f s. Carpet, "
			       "curtains or furniture would take the echo away.", (gdouble) room->volume, (gdouble) rings, built);
	}
}

static void
check_materials (LrgAirReport *self)
{
	g_autoptr(GString) names = g_string_new (NULL);
	guint              unknown = 0;
	guint              i;

	for (i = 0; i < self->guesses->len; i++)
	{
		const LrgAirGuess *guess = g_ptr_array_index (self->guesses, i);

		if (guess->kind != LRG_AIR_GUESS_NOTHING)
			continue;
		if (unknown++ < 4)
			g_string_append_printf (names, "%s%s", names->len > 0 ? ", " : "", guess->name != NULL ? guess->name : "(no name)");
	}
	if (unknown > 0)
		found (self, LRG_AIR_FINDING_UNKNOWN, FALSE, NULL, self->min,
		       "Nothing says what %u of %u things are made of, or says it in a word that is not known, so they count as plaster: %s%s.", unknown, self->guesses->len, names->str,
		       unknown > 4 ? " and others" : "");
}

static void
check_size (LrgAirReport  *self,
            LrgGpuCompute *compute)
{
	guint   n[3];
	guint64 cells;
	gfloat  h = lrg_air_snapshot_get_cell_size (self->snapshot, 0);

	lrg_air_snapshot_get_n_cells (self->snapshot, 0, n);
	cells = (guint64) n[0] * n[1] * n[2];
	if (compute != NULL && cells * WAVE_BYTES > lrg_gpu_compute_get_max_buffer_size (compute))
		found (self, LRG_AIR_FINDING_TOO_LARGE, TRUE, NULL, self->min,
		       "%.1f million cells of %.4g cm are more than %s takes in one piece (%.1f). A smaller box or cells twice as large, or a bake "
		       "on the processor.", (gdouble) cells * 1e-6, 100.0 * h, lrg_gpu_compute_get_renderer (compute),
		       (gdouble) (lrg_gpu_compute_get_max_buffer_size (compute) / WAVE_BYTES) * 1e-6);
	else if (cells * WAVE_TOTAL > MOST_MEMORY)
		found (self, LRG_AIR_FINDING_TOO_LARGE, TRUE, NULL, self->min,
		       "%.1f million cells of %.4g cm need %.1f GiB for a bake. A smaller box or cells twice as large.", (gdouble) cells * 1e-6,
		       100.0 * h, (gdouble) (cells * WAVE_TOTAL) / 1073741824.0);
}

/* The largest hole between two rooms right beside something of @area whose
 * middle is @middle, smaller than that thing; 0 for none.  A hole that is larger
 * is a way somebody meant. */
static gdouble
gap_beside (LrgAirReport *self,
            const gfloat *middle,
            gdouble       area,
            guint         room_a,
            guint         room_b)
{
	const gdouble near = 0.75 * sqrt (area) + 2.0 * (gdouble) lrg_air_snapshot_get_cell_size (self->snapshot, 0);
	gdouble       most = 0.0;
	guint         i;
	guint         k;

	for (i = 0; i < lrg_air_snapshot_get_n_openings (self->snapshot); i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (self->snapshot, i);
		gdouble              far = 0.0;

		if (!((o->room_a == room_a && o->room_b == room_b) || (o->room_a == room_b && o->room_b == room_a)))
			continue;
		for (k = 0; k < 3; k++)
		{
			const gdouble d = (gdouble) (middle[k] - CLAMP (middle[k], o->min[k], o->max[k]));

			far += d * d;
		}
		if (far < near * near && (gdouble) o->area < area)
			most = MAX (most, (gdouble) o->area);
	}
	return most;
}

static void
check_panes (LrgAirReport *self,
             LrgWorld3D   *world)
{
	g_autoptr(GPtrArray) panes = lrg_world3d_get_components_of_type (world, LRG_TYPE_AIR_PANE_COMPONENT);
	guint                i;
	guint                k;

	for (i = 0; i < panes->len; i++)
	{
		gfloat  middle[3];
		gfloat  normal[3];
		gfloat  p[2][3];
		gdouble area;
		gdouble weaker;
		guint   room[2];

		if (!lrg_component_get_enabled (g_ptr_array_index (panes, i))
		    || !_lrg_air_pane_component_describe (g_ptr_array_index (panes, i), middle, normal, &area, &weaker))
			continue;
		for (k = 0; k < 3; k++)
		{
			p[0][k] = middle[k] - 0.4f * normal[k];
			p[1][k] = middle[k] + 0.4f * normal[k];
		}
		room[0] = lrg_air_snapshot_get_room_at (self->snapshot, p[0]);
		room[1] = lrg_air_snapshot_get_room_at (self->snapshot, p[1]);
		if (room[0] != 0 && room[0] == room[1])
		{
			LrgEntity3D *entity = lrg_component_get_entity (g_ptr_array_index (panes, i));

			found (self, LRG_AIR_FINDING_NOT_CLOSED, TRUE, entity, NULL,
			       "The pane \"%s\" parts nothing: the same air is on both sides, so no pressure can break it. Is there a gap beside it?",
			       name_of (entity));
		}
		else if (room[0] != 0 && room[1] != 0)
		{
			LrgEntity3D  *entity = lrg_component_get_entity (g_ptr_array_index (panes, i));
			const gdouble gap = gap_beside (self, middle, area, room[0], room[1]);

			if (gap > 0.0)
				found (self, LRG_AIR_FINDING_NOT_CLOSED, FALSE, entity, NULL,
				       "Beside the pane \"%s\" is a gap of %.2f m2: wind and sound go through the closed window. Is its frame solid?",
				       name_of (entity), gap);
		}
	}
}

/* Vessels, pipes and what else needs an LrgBondComponent. */
static void
check_bond (LrgAirReport *self,
            LrgWorld3D   *world)
{
	static GType (*const types[]) (void) = {
		lrg_vessel_component_get_type, lrg_pipe_component_get_type, lrg_hatch_component_get_type, lrg_dew_component_get_type,
		lrg_bond_source_component_get_type
	};
	const gboolean       joined = lrg_bond_component_find (world) != NULL;
	g_autoptr(GPtrArray) pipes = lrg_world3d_get_components_of_type (world, LRG_TYPE_PIPE_COMPONENT);
	guint                need = 0;
	guint                i;
	guint                k;

	for (k = 0; k < G_N_ELEMENTS (types) && !joined; k++)
	{
		g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, types[k] ());

		need += all->len;
	}
	if (need > 0)
		found (self, LRG_AIR_FINDING_NOT_JOINED, TRUE, NULL, self->min,
		       "%u things here (vessels, pipes, hatches, panes, spills) join air and liquid, and the level has no bond3d that does it.", need);
	for (i = 0; i < pipes->len; i++)
	{
		LrgEntity3D *entity = lrg_component_get_entity (g_ptr_array_index (pipes, i));

		if (entity == NULL || !lrg_component_get_enabled (g_ptr_array_index (pipes, i)))
			continue;
		for (k = 0; k < 2; k++)
		{
			g_autofree gchar *name = NULL;
			LrgEntity3D      *end;

			g_object_get (g_ptr_array_index (pipes, i), k == 0 ? "from" : "to", &name, NULL);
			if (name == NULL || *name == '\0')
				continue;
			end = lrg_world3d_find_by_name (world, name);
			if (end == NULL || lrg_entity3d_get_component (end, LRG_TYPE_VESSEL_COMPONENT) == NULL)
				found (self, LRG_AIR_FINDING_NOT_JOINED, TRUE, entity, NULL,
				       "The pipe \"%s\" %s in \"%s\", and there is no vessel of that name.", name_of (entity), k == 0 ? "begins" : "ends", name);
		}
	}
}

static gint
serious_first (gconstpointer a,
               gconstpointer b)
{
	const LrgAirFinding *fa = *(const LrgAirFinding *const *) a;
	const LrgAirFinding *fb = *(const LrgAirFinding *const *) b;

	return fa->serious != fb->serious ? (fa->serious ? -1 : 1) : (gint) fa->kind - (gint) fb->kind;
}

/* The components that switch the air on; the first of them counts. */
static GPtrArray *
find_airs (LrgWorld3D *world)
{
	GPtrArray *airs = lrg_world3d_get_components_of_type (world, LRG_TYPE_AIR_COMPONENT);
	guint      i = 0;

	while (i < airs->len)
	{
		LrgAirQuality quality;

		g_object_get (g_ptr_array_index (airs, i), "quality", &quality, NULL);
		if (quality == LRG_AIR_QUALITY_OFF || !lrg_component_get_enabled (g_ptr_array_index (airs, i)))
			g_ptr_array_remove_index (airs, i);
		else
			i++;
	}
	return airs;
}

/* What is wrong, when the snapshot is there. */
static void
judge (LrgAirReport  *self,
       LrgWorld3D    *world,
       LrgGpuCompute *compute)
{
	static const struct { GType (*type) (void); const gchar *what; } users[] = {
		{ lrg_audio_source_component_get_type, "The sound" }, { lrg_air_gun_component_get_type, "The gun" },
		{ lrg_air_charge_component_get_type, "The charge" }, { lrg_air_smoke_component_get_type, "The smoke" },
		{ lrg_air_vent_component_get_type, "The vent" }, { lrg_air_tank_component_get_type, "The tank" },
		{ lrg_air_source_component_get_type, "The source" }, { lrg_audio_listener_component_get_type, "The listener" }
	};
	g_autoptr(GPtrArray) airs = find_airs (world);
	const gboolean       has_air = airs->len > 0 || lrg_air_sound_component_find (world) != NULL
	                               || lrg_air_flow_component_find (world) != NULL;
	guint                need = 0;
	guint                i;
	guint                t;

	for (t = 0; t < G_N_ELEMENTS (users); t++)
	{
		g_autoptr(GPtrArray) list = lrg_world3d_get_components_of_type (world, users[t].type ());

		for (i = 0; i < list->len; i++)
		{
			LrgComponent *c = g_ptr_array_index (list, i);
			LrgEntity3D  *entity = lrg_component_get_entity (c);
			gfloat        level = 1.0f;

			if (entity == NULL || !lrg_component_get_enabled (c))
				continue;
			if (t == 0)
				g_object_get (c, "air-level", &level, NULL);
			if (level <= 0.0f)
			{
				if (has_air)
					found (self, LRG_AIR_FINDING_SILENT, FALSE, entity, NULL,
					       "The sound \"%s\" does not go through the air. Set its air level: about 80 dB for a voice.", name_of (entity));
				continue;
			}
			/* somebody who listens needs nothing */
			need += users[t].type != lrg_audio_listener_component_get_type;
			check_place (self, self->things, entity, users[t].what, has_air);
		}
	}
	if (!has_air && need > 0)
		found (self, LRG_AIR_FINDING_NO_AIR, TRUE, NULL, self->min,
		       "%u things here need air and the level has none. Add air3d with a quality.", need);
	if (airs->len > 1)
		found (self, LRG_AIR_FINDING_TWO_AIRS, TRUE, lrg_component_get_entity (g_ptr_array_index (airs, 1)), NULL,
		       "%u entities switch the air on. One is enough, and only the first counts.", airs->len);
	if (self->snapshot != NULL)
	{
		check_rooms (self);
		check_size (self, compute);
		check_panes (self, world);
	}
	check_materials (self);
	check_bond (self, world);
	g_ptr_array_sort (self->findings, serious_first);
	/* they are the level's, which may go now */
	g_clear_pointer (&self->things, g_ptr_array_unref);
}

LrgAirReport *
lrg_air_report_new (LrgWorld3D    *world,
                    LrgGpuCompute *compute)
{
	LrgAirReport        *self;
	g_autoptr(GPtrArray) airs = NULL;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);

	self = g_object_new (LRG_TYPE_AIR_REPORT, NULL);
	airs = find_airs (world);
	self->things = collect_things (self, world);
	look_at_grid (self, world, airs->len > 0 ? g_ptr_array_index (airs, 0) : NULL);
	self->has_flow = lrg_air_flow_component_find (world) != NULL;
	judge (self, world, compute);
	return self;
}

LrgAirReport *
_lrg_air_report_begin (LrgWorld3D *world)
{
	LrgAirReport        *self = g_object_new (LRG_TYPE_AIR_REPORT, NULL);
	g_autoptr(GPtrArray) airs = find_airs (world);

	self->things = collect_things (self, world);
	self->grid = grid_like (self, world, airs->len > 0 ? g_ptr_array_index (airs, 0) : NULL);
	self->has_flow = lrg_air_flow_component_find (world) != NULL;
	if (airs->len > 0 && !self->has_flow)
		g_object_get (g_ptr_array_index (airs, 0), "flow", &self->has_flow, NULL);
	if (self->grid != NULL)
		(void) lrg_air_grid_sync_world (self->grid, world);
	return self;
}

gboolean
_lrg_air_report_turn (LrgAirReport *self)
{
	if (self->grid == NULL)
		return TRUE;
	if (lrg_air_grid_is_updating (self->grid))
		return FALSE;
	/* takes what is done, and goes on when there is more: rooms that a wall parts
	 * are found one call later */
	(void) lrg_air_grid_update_in_background (self->grid, 0);
	return _lrg_air_grid_is_settled (self->grid);
}

void
_lrg_air_report_end (LrgAirReport *self,
                     LrgWorld3D   *world)
{
	guint k;

	if (self->grid != NULL)
	{
		for (k = 0; k < 4 && !_lrg_air_grid_is_settled (self->grid); k++)
			(void) lrg_air_grid_update (self->grid);
		self->snapshot = lrg_air_grid_ref_snapshot (self->grid);
		g_clear_object (&self->grid);
	}
	judge (self, world, NULL);
}

gboolean
_lrg_air_report_has_flow (LrgAirReport *self)
{
	return self->has_flow;
}

/* ==========================================================================
 * Reading it
 * ========================================================================== */

guint
lrg_air_report_get_n_findings (LrgAirReport *self)
{
	g_return_val_if_fail (LRG_IS_AIR_REPORT (self), 0);
	return self->findings->len;
}

const LrgAirFinding *
lrg_air_report_get_finding (LrgAirReport *self,
                            guint         index)
{
	g_return_val_if_fail (LRG_IS_AIR_REPORT (self), NULL);
	return index < self->findings->len ? g_ptr_array_index (self->findings, index) : NULL;
}

guint
lrg_air_report_get_n_guesses (LrgAirReport *self)
{
	g_return_val_if_fail (LRG_IS_AIR_REPORT (self), 0);
	return self->guesses->len;
}

const LrgAirGuess *
lrg_air_report_get_guess (LrgAirReport *self,
                          guint         index)
{
	g_return_val_if_fail (LRG_IS_AIR_REPORT (self), NULL);
	return index < self->guesses->len ? g_ptr_array_index (self->guesses, index) : NULL;
}

gboolean
lrg_air_report_get_box (LrgAirReport *self,
                        gfloat       *out_min,
                        gfloat       *out_max)
{
	g_return_val_if_fail (LRG_IS_AIR_REPORT (self) && out_min != NULL && out_max != NULL, FALSE);
	memcpy (out_min, self->min, sizeof self->min);
	memcpy (out_max, self->max, sizeof self->max);
	return self->full;
}

LrgAirSnapshot *
lrg_air_report_ref_snapshot (LrgAirReport *self)
{
	g_return_val_if_fail (LRG_IS_AIR_REPORT (self), NULL);
	return self->snapshot != NULL ? lrg_air_snapshot_ref (self->snapshot) : NULL;
}

static void
lrg_air_report_finalize (GObject *object)
{
	LrgAirReport *self = LRG_AIR_REPORT (object);

	g_ptr_array_unref (self->findings);
	g_ptr_array_unref (self->guesses);
	g_clear_pointer (&self->snapshot, lrg_air_snapshot_unref);
	g_clear_pointer (&self->things, g_ptr_array_unref);
	/* waits for its thread, which stops at once */
	g_clear_object (&self->grid);
	G_OBJECT_CLASS (lrg_air_report_parent_class)->finalize (object);
}

static void
lrg_air_report_class_init (LrgAirReportClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_air_report_finalize;
}

static void
lrg_air_report_init (LrgAirReport *self)
{
	self->findings = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_air_finding_free);
	self->guesses = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_air_guess_free);
}
