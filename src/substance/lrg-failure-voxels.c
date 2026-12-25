/* lrg-failure-voxels.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-made-of-private.h"
#include "lrg-failure-voxels-private.h"
#include "lrg-substance-library.h"

#define KEY     "lrg-failure-voxels"
#define FAR     (10.0)       /* m */
#define SAMPLES (4u)         /* along each edge of a block */
#define MOST    (64)         /* blocks along an edge of what one hit is looked for in */

struct _LrgFailureVoxels
{
	GObject               parent_instance;
	LrgVoxelDestructible *blocks;      /* ref */
	GHashTable           *made;        /* block -> LrgSubstance, ref */
	LrgWorld3D           *world;       /* weak */
};

G_DEFINE_FINAL_TYPE (LrgFailureVoxels, lrg_failure_voxels, G_TYPE_OBJECT)

static void
lrg_failure_voxels_dispose (GObject *object)
{
	LrgFailureVoxels *self = LRG_FAILURE_VOXELS (object);

	g_clear_object (&self->blocks);
	g_clear_weak_pointer (&self->world);
	G_OBJECT_CLASS (lrg_failure_voxels_parent_class)->dispose (object);
}

static void
lrg_failure_voxels_finalize (GObject *object)
{
	g_hash_table_unref (LRG_FAILURE_VOXELS (object)->made);
	G_OBJECT_CLASS (lrg_failure_voxels_parent_class)->finalize (object);
}

static void
lrg_failure_voxels_class_init (LrgFailureVoxelsClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_failure_voxels_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_failure_voxels_finalize;
}

static void
lrg_failure_voxels_init (LrgFailureVoxels *self)
{
	self->made = g_hash_table_new_full (NULL, NULL, NULL, g_object_unref);
}

LrgFailureVoxels *
lrg_failure_voxels_new (LrgVoxelDestructible *blocks)
{
	LrgFailureVoxels *self;

	g_return_val_if_fail (LRG_IS_VOXEL_DESTRUCTIBLE (blocks), NULL);
	self = g_object_new (LRG_TYPE_FAILURE_VOXELS, NULL);
	self->blocks = g_object_ref (blocks);
	return self;
}

gboolean
lrg_failure_voxels_set_block (LrgFailureVoxels  *self,
                              guint16            block,
                              const gchar       *made_of,
                              GError           **error)
{
	LrgSubstance *substance;

	g_return_val_if_fail (LRG_IS_FAILURE_VOXELS (self) && block != 0, FALSE);
	if (made_of == NULL)
	{
		g_hash_table_remove (self->made, GUINT_TO_POINTER ((guint) block));
		return TRUE;
	}
	substance = lrg_substance_library_get (lrg_substance_library_get_default (), made_of, error);
	if (substance == NULL)
		return FALSE;
	g_hash_table_replace (self->made, GUINT_TO_POINTER ((guint) block), g_object_ref (substance));
	return TRUE;
}

void
lrg_failure_voxels_join (LrgFailureVoxels *self,
                         LrgWorld3D       *world)
{
	g_return_if_fail (LRG_IS_FAILURE_VOXELS (self) && (world == NULL || LRG_IS_WORLD3D (world)));
	if (self->world != NULL && g_object_get_data (G_OBJECT (self->world), KEY) == self)
		g_object_set_data (G_OBJECT (self->world), KEY, NULL);
	g_set_weak_pointer (&self->world, world);
	if (world != NULL)
		g_object_set_data_full (G_OBJECT (world), KEY, g_object_ref (self), g_object_unref);
}

static guint16
block_at (LrgFailureVoxels *self,
          const gdouble    *p)
{
	LrgVoxelWorld *world = lrg_voxel_destructible_get_world (self->blocks);
	const gdouble  size = lrg_voxel_world_get_voxel_size (world);

	return lrg_voxel_world_get_voxel (world, (gint) floor (p[0] / size), (gint) floor (p[1] / size), (gint) floor (p[2] / size));
}

LrgFailureVoxels *
_lrg_failure_voxels_at (LrgWorld3D   *world,
                        const gfloat *point,
                        const gfloat *direction)
{
	LrgFailureVoxels *self = g_object_get_data (G_OBJECT (world), KEY);
	gdouble           p[3];
	guint             k;

	if (self == NULL)
		return NULL;
	for (k = 0; k < 3; k++)
		p[k] = point[k] + 2e-3 * direction[k];
	return block_at (self, p) != 0 ? self : NULL;
}

LrgSubstance *
_lrg_failure_voxels_find_made (LrgFailureVoxels *self,
                               const gfloat     *point,
                               const gfloat     *direction)
{
	gdouble       p[3];
	guint16       block;
	guint         k;
	LrgSubstance *made;

	for (k = 0; k < 3; k++)
		p[k] = point[k] + 2e-3 * direction[k];
	block = block_at (self, p);
	if (block == 0)
		return NULL;
	made = g_hash_table_lookup (self->made, GUINT_TO_POINTER ((guint) block));
	if (made == NULL)
	{
		g_autoptr(LrgMadeOf) of = _lrg_made_of_find_block (lrg_voxel_destructible_get_world (self->blocks), block, "breaking");

		made = of != NULL ? lrg_made_of_get_main (of) : NULL;
	}
	return made != NULL ? g_object_ref (made) : NULL;
}

/* Takes out of the blocks what @mark says broke out of a layer that begins at @from and is
 * @thick along @way: a bowl in front, one behind, the hole between them. */
static void
take_out (LrgFailureVoxels     *self,
          const LrgFailureMark *mark,
          const gdouble        *from,
          const gdouble        *way,
          gdouble               thick)
{
	LrgVoxelWorld *world = lrg_voxel_destructible_get_world (self->blocks);
	const gdouble  size = lrg_voxel_world_get_voxel_size (world);
	const gdouble  deep = mark->through ? thick : MIN (mark->depth, thick);
	const gdouble  wide = MAX (MAX (mark->crater_radius, mark->scab_radius), MAX (mark->radius, mark->exit_radius));
	const gdouble  far = mark->through || mark->scab_depth > 0.0 ? thick : MAX (deep, mark->crater_depth);
	gint           low[3];
	gint           high[3];
	gint           x;
	gint           y;
	gint           z;
	guint          k;

	if (!(wide > 0.0))
		return;
	for (k = 0; k < 3; k++)
	{
		const gdouble a = MIN (from[k], from[k] + far * way[k]) - wide;
		const gdouble b = MAX (from[k], from[k] + far * way[k]) + wide;

		low[k] = (gint) floor (a / size);
		high[k] = MIN ((gint) floor (b / size), low[k] + MOST);
	}
	for (z = low[2]; z <= high[2]; z++)
		for (y = low[1]; y <= high[1]; y++)
			for (x = low[0]; x <= high[0]; x++)
			{
				const gdouble health = lrg_voxel_destructible_get_health (self->blocks, x, y, z);
				guint         gone = 0;
				guint         i;

				if (!(health > 0.0))
					continue;
				for (i = 0; i < SAMPLES * SAMPLES * SAMPLES; i++)
				{
					const gdouble p[3] = { (x + (i % SAMPLES + 0.5) / SAMPLES) * size - from[0], (y + (i / SAMPLES % SAMPLES + 0.5) / SAMPLES) * size - from[1],
					                       (z + (i / (SAMPLES * SAMPLES) + 0.5) / SAMPLES) * size - from[2] };
					const gdouble t = p[0] * way[0] + p[1] * way[1] + p[2] * way[2];
					const gdouble r = sqrt (MAX (p[0] * p[0] + p[1] * p[1] + p[2] * p[2] - t * t, 0.0));

					gone += (t >= 0.0 && t <= deep && r < mark->radius)
					                || (mark->crater_depth > 0.0 && t >= 0.0 && t < mark->crater_depth && r < mark->crater_radius * (1.0 - t / mark->crater_depth))
					                || (mark->scab_depth > 0.0 && t <= thick && thick - t < mark->scab_depth
					                    && r < mark->scab_radius * (1.0 - (thick - t) / mark->scab_depth))
					            ? 1u : 0u;
				}
				if (gone > 0)
					(void) lrg_voxel_destructible_damage_voxel (self->blocks, x, y, z, health * gone / (gdouble) (SAMPLES * SAMPLES * SAMPLES));
			}
	/* what is finer than the samples counts too: a bullet hole in a block of a metre */
	if (wide < size / SAMPLES)
	{
		const gdouble p[3] = { from[0] + 1e-3 * size * way[0], from[1] + 1e-3 * size * way[1], from[2] + 1e-3 * size * way[2] };
		const gint    v[3] = { (gint) floor (p[0] / size), (gint) floor (p[1] / size), (gint) floor (p[2] / size) };
		const gdouble volume = G_PI * (mark->radius * mark->radius * deep + mark->crater_radius * mark->crater_radius * mark->crater_depth / 3.0
		                               + mark->scab_radius * mark->scab_radius * mark->scab_depth / 3.0);

		(void) lrg_voxel_destructible_damage_voxel (self->blocks, v[0], v[1], v[2],
		                                            lrg_voxel_destructible_get_health (self->blocks, v[0], v[1], v[2]) * MIN (volume / (size * size * size), 1.0));
	}
}

gboolean
lrg_failure_voxels_strike (LrgFailureVoxels   *self,
                           const LrgLoad      *load,
                           LrgFailureSettings *settings,
                           const gdouble      *point,
                           const gdouble      *direction,
                           LrgFailureMark     *mark,
                           gdouble            *way_out)
{
	LrgVoxelWorld *world;
	LrgLoad        now;
	LrgFailureMark sum;
	const gboolean keeps = settings == NULL || lrg_failure_settings_is_on (settings, LRG_FAILURE_PART_SCARS);
	gdouble        way[3];
	gdouble        length;
	gdouble        size;
	gdouble        t = 0.0;
	gdouble        out = 0.0;
	gboolean       any = FALSE;
	guint          k;

	g_return_val_if_fail (LRG_IS_FAILURE_VOXELS (self) && load != NULL && point != NULL && direction != NULL, FALSE);
	now = *load;
	memset (&sum, 0, sizeof sum);
	sum.through = TRUE;
	sum.mass_out = load->mass;
	sum.speed_out = load->speed;
	sum.diameter_out = load->diameter;
	sum.length_out = load->length;
	sum.energy_in = sum.energy_out = lrg_load_get_energy (load);
	length = sqrt (direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	world = lrg_voxel_destructible_get_world (self->blocks);
	size = lrg_voxel_world_get_voxel_size (world);
	if (length > 1e-12 && isfinite (length) && isfinite (point[0] + point[1] + point[2]) && size > 0.0)
	{
		const gdouble step = MIN (0.05 * size, 0.05);

		for (k = 0; k < 3; k++)
			way[k] = direction[k] / length;
		while (t < FAR)
		{
			gdouble       p[3];
			gdouble       from;
			guint16       block;
			LrgSubstance *made;

			for (k = 0; k < 3; k++)
				p[k] = point[k] + (t + 0.5 * step) * way[k];
			block = block_at (self, p);
			if (block == 0)
			{
				t += step;
				continue;
			}
			/* as far as it is of the same */
			from = t;
			do
			{
				t += step;
				for (k = 0; k < 3; k++)
					p[k] = point[k] + (t + 0.5 * step) * way[k];
			}
			while (t < FAR && block_at (self, p) == block);
			made = g_hash_table_lookup (self->made, GUINT_TO_POINTER ((guint) block));
			if (made == NULL)
			{
				/* nobody said it here: what its file says */
				g_autoptr(LrgMadeOf) of = _lrg_made_of_find_block (world, block, "breaking");

				made = of != NULL ? lrg_made_of_get_main (of) : NULL;
			}
			any = TRUE;
			if (made == NULL)
			{
				sum.through = FALSE;
				sum.energy_layer += lrg_load_get_energy (&now);
				sum.speed_out = sum.energy_out = 0.0;
				break;
			}
			{
				g_autoptr(LrgFailurePanel)  panel = lrg_failure_panel_new (2.0, 2.0, TRUE);
				g_autoptr(GArray)           marks = NULL;
				const LrgFailureMark       *one;
				gdouble                     at[3];

				(void) lrg_failure_panel_add_layer (panel, (LrgSubstanceAskFunc) lrg_substance_ask, made, t - from, 0.0);
				lrg_failure_panel_set_settings (panel, settings);
				/* another block right behind it holds it */
				lrg_failure_panel_set_backed (panel, block_at (self, p) != 0);
				now.angle = 0.0;
				marks = lrg_failure_panel_strike (panel, &now);
				one = &g_array_index (marks, LrgFailureMark, 0);
				for (k = 0; k < 3; k++)
					at[k] = point[k] + from * way[k];
				if (keeps)
					take_out (self, one, at, way, t - from);
				{
					const LrgFailureMark before = sum;

					sum = *one;
					sum.energy_in = before.energy_in;
					sum.energy_layer += before.energy_layer;
					sum.energy_projectile += before.energy_projectile;
					sum.energy_pieces += before.energy_pieces;
					sum.front_mass += before.front_mass;
					sum.back_mass += before.back_mass;
					sum.depth += before.depth;
					sum.push += before.push;
				}
				out = t;
				if (!one->through || !(one->speed_out > 0.0) || !(one->mass_out > 0.0))
					break;
				now.mass = one->mass_out;
				now.speed = one->speed_out;
				now.diameter = MAX (one->diameter_out, 1e-6);
				now.length = one->length_out;
			}
		}
	}
	if (mark != NULL)
		*mark = sum;
	for (k = 0; way_out != NULL && k < 3; k++)
		way_out[k] = point[k] + (length > 1e-12 && isfinite (length) ? out * direction[k] / length : 0.0);
	return any;
}
