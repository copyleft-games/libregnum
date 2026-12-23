/* lrg-instance-set.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgInstanceSet implementation.
 */

#include "lrg-groom-private.h"

struct _LrgInstanceSet
{
	GObject    parent_instance;

	GPtrArray *prototypes;   /* LrgMeshData */
	GArray    *matrices;     /* gfloat, 16 per instance */
	GArray    *colors;       /* gfloat, 4 per instance */
	GArray    *which;        /* guint per instance */
};

G_DEFINE_FINAL_TYPE (LrgInstanceSet, lrg_instance_set, G_TYPE_OBJECT)

static void
lrg_instance_set_finalize (GObject *object)
{
	LrgInstanceSet *self = LRG_INSTANCE_SET (object);

	g_ptr_array_unref (self->prototypes);
	g_array_unref (self->matrices);
	g_array_unref (self->colors);
	g_array_unref (self->which);
	G_OBJECT_CLASS (lrg_instance_set_parent_class)->finalize (object);
}

static void
lrg_instance_set_class_init (LrgInstanceSetClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_instance_set_finalize;
}

static void
lrg_instance_set_init (LrgInstanceSet *self)
{
	self->prototypes = g_ptr_array_new_with_free_func ((GDestroyNotify) lrg_mesh_data_free);
	self->matrices = g_array_new (FALSE, FALSE, 16 * sizeof (gfloat));
	self->colors = g_array_new (FALSE, FALSE, 4 * sizeof (gfloat));
	self->which = g_array_new (FALSE, FALSE, sizeof (guint));
}

LrgInstanceSet *
lrg_instance_set_new (void)
{
	return (LrgInstanceSet *) g_object_new (LRG_TYPE_INSTANCE_SET, NULL);
}

guint
lrg_instance_set_add_prototype (LrgInstanceSet    *self,
                                const LrgMeshData *mesh)
{
	g_return_val_if_fail (LRG_IS_INSTANCE_SET (self) && mesh != NULL, 0);
	g_ptr_array_add (self->prototypes, lrg_mesh_data_copy (mesh));
	return self->prototypes->len - 1;
}

guint
lrg_instance_set_get_n_prototypes (LrgInstanceSet *self)
{
	g_return_val_if_fail (LRG_IS_INSTANCE_SET (self), 0);
	return self->prototypes->len;
}

const LrgMeshData *
lrg_instance_set_get_prototype (LrgInstanceSet *self,
                                guint           index)
{
	g_return_val_if_fail (LRG_IS_INSTANCE_SET (self), NULL);
	return index < self->prototypes->len ? (const LrgMeshData *) g_ptr_array_index (self->prototypes, index) : NULL;
}

guint
lrg_instance_set_add (LrgInstanceSet *self,
                      const gfloat   *matrix,
                      const gfloat   *color,
                      guint           prototype)
{
	static const gfloat white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };

	g_return_val_if_fail (LRG_IS_INSTANCE_SET (self) && matrix != NULL, 0);
	g_array_append_vals (self->matrices, matrix, 1);
	g_array_append_vals (self->colors, color != NULL ? color : white, 1);
	g_array_append_val (self->which, prototype);
	return self->which->len - 1;
}

guint
lrg_instance_set_get_count (LrgInstanceSet *self)
{
	g_return_val_if_fail (LRG_IS_INSTANCE_SET (self), 0);
	return self->which->len;
}

const gfloat *
lrg_instance_set_get_matrices (LrgInstanceSet *self,
                               gsize          *n_floats)
{
	if (n_floats != NULL)
		*n_floats = 0;
	g_return_val_if_fail (LRG_IS_INSTANCE_SET (self), NULL);
	if (n_floats != NULL)
		*n_floats = (gsize) self->matrices->len * 16;
	return self->matrices->len > 0 ? (const gfloat *) (gpointer) self->matrices->data : NULL;
}

const gfloat *
lrg_instance_set_get_colors (LrgInstanceSet *self,
                             gsize          *n_floats)
{
	if (n_floats != NULL)
		*n_floats = 0;
	g_return_val_if_fail (LRG_IS_INSTANCE_SET (self), NULL);
	if (n_floats != NULL)
		*n_floats = (gsize) self->colors->len * 4;
	return self->colors->len > 0 ? (const gfloat *) (gpointer) self->colors->data : NULL;
}

guint
lrg_instance_set_get_prototype_index (LrgInstanceSet *self,
                                      guint           index)
{
	g_return_val_if_fail (LRG_IS_INSTANCE_SET (self), 0);
	g_return_val_if_fail (index < self->which->len, 0);
	return g_array_index (self->which, guint, index);
}

LrgMeshData *
lrg_instance_set_to_mesh (LrgInstanceSet *self)
{
	LrgMeshData *out;
	guint64      n_vertices = 0;
	guint64      n_triangles = 0;
	guint        p;
	guint        i;

	g_return_val_if_fail (LRG_IS_INSTANCE_SET (self), NULL);
	out = lrg_mesh_data_new ();
	for (i = 0; i < self->which->len; i++)
	{
		const LrgMeshData *mesh = lrg_instance_set_get_prototype (self, g_array_index (self->which, guint, i));

		if (mesh != NULL)
		{
			n_vertices += lrg_mesh_data_get_n_vertices (mesh);
			n_triangles += lrg_mesh_data_get_n_triangles (mesh);
		}
	}
	if (n_vertices > GROOM_MAX_VERTICES || n_triangles > 2 * (guint64) GROOM_MAX_VERTICES)
	{
		g_warning ("Instances of %" G_GUINT64_FORMAT " vertices are too many for one mesh", n_vertices);
		return out;
	}
	lrg_mesh_data_reserve (out, (guint) n_vertices, (guint) n_triangles);

	for (p = 0; p < self->prototypes->len; p++)
	{
		const LrgMeshData *mesh = (const LrgMeshData *) g_ptr_array_index (self->prototypes, p);
		guint              n_parts = MAX (lrg_mesh_data_get_n_submeshes (mesh), 1);
		guint              s;

		/* a submesh at a time, so its instances stay one draw */
		for (s = 0; s < n_parts; s++)
		{
			g_autoptr(LrgMeshData) part = n_parts > 1 ? lrg_mesh_data_extract_submesh (mesh, s) : lrg_mesh_data_copy (mesh);

			for (i = 0; i < self->which->len; i++)
			{
				const gfloat *c = &((const gfloat *) (gpointer) self->colors->data)[(gsize) i * 4];
				guint         first = lrg_mesh_data_get_n_vertices (out);

				if (g_array_index (self->which, guint, i) != p)
					continue;
				lrg_mesh_data_append (out, part, &((const gfloat *) (gpointer) self->matrices->data)[(gsize) i * 16]);
				if (c[0] != 1.0f || c[1] != 1.0f || c[2] != 1.0f || c[3] != 1.0f)
				{
					gfloat *colors = lrg_mesh_data_edit_colors (out);
					guint   v;
					guint   k;

					for (v = first; v < lrg_mesh_data_get_n_vertices (out); v++)
						for (k = 0; k < 4; k++)
							colors[(gsize) v * 4 + k] *= c[k];
				}
			}
		}
	}
	return out;
}
