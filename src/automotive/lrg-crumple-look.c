/* lrg-crumple-look.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every mesh of a car that lies where the frame has moved is drawn from a copy, each vertex
 * carried along by lrg_crumple_follow().  A mesh is copied when the frame first moves under
 * it, so a car without a crash draws the shared ones.  What it says about places is as the car
 * was built: a door that is open is bent as it would be shut, and turns on its hinges.
 *
 * Sheet metal does not get shorter, it folds.  Between the nodes, which are a hand or two
 * apart, folds are added that are the deeper the shorter the frame got there.  Their depth is
 * by the length that has to go somewhere; where they are is made up.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <raylib.h>

#include "lrg-crumple-look-private.h"
#include "lrg-mesh-fine-private.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-mesh-simplify.h"
#include "../scene/lrg-mesh-data.h"
#include "../world3d/components/lrg-mesh-renderer-component-private.h"

#define EDGE     (0.035f)     /* m: longer edges are halved */
#define MOST_VERTICES 60000
#define LEAST    (0.0015)     /* m: a frame that moved less looks the same */
#define STEP     (0.012)      /* m: how the normals are found */
#define FOLD     (0.11)       /* m from one fold to the next */
#define DEEPEST  (0.022)      /* m to each side */
#define ROOM     (0.015)      /* m between a tire and the sheet that it pushed away */
#define AROUND   (0.06)       /* m beside a tire over which the sheet comes back */
#define MOST_WHEELS 16

typedef struct
{
	GrlMesh          *mesh;
	gfloat           *rest;       /* positions and then normals, as made */
	guint             n;
	LrgBoundingBox3D  bounds;
	gboolean          stale;      /* its buffers are older than its arrays */
} Part;

typedef struct
{
	LrgCrumpleLook           *of;
	LrgMeshRendererComponent *renderer;    /* weak */
	GrlModel                 *model;       /* the whole one, to see that it is still that */
	GArray                   *parts;       /* Part */
	gfloat                    to[16];      /* from its own frame to the car's, as built */
	gfloat                    back[16];
	gboolean                  given;
	gboolean                  failed;
	guint                     done;        /* the change of the frame that it shows */
	guint64                   revision;
	LrgMeshData              *data;        /* for those who read triangles */
	guint64                   data_revision;
} Piece;

struct _LrgCrumpleLook
{
	GPtrArray *pieces;         /* Piece */
	gdouble   *moved;          /* of each node, as it is drawn */
	guint      n_nodes;
	guint      changes;
	LrgCrumpleWheel wheels[MOST_WHEELS];
	guint      n_wheels;
};

static void
drop_parts (Piece *piece)
{
	guint i;

	for (i = 0; i < piece->parts->len; i++)
	{
		Part *part = &g_array_index (piece->parts, Part, i);

		g_clear_object (&part->mesh);
		g_free (part->rest);
	}
	g_array_set_size (piece->parts, 0);
	g_clear_object (&piece->model);
	g_clear_pointer (&piece->data, lrg_mesh_data_free);
}

static void
piece_free (gpointer data)
{
	Piece *piece = data;

	if (piece->given && piece->renderer != NULL)
		_lrg_mesh_renderer_component_set_live (piece->renderer, NULL, NULL);
	g_clear_weak_pointer (&piece->renderer);
	drop_parts (piece);
	g_array_unref (piece->parts);
	g_free (piece);
}

/* ==========================================================================
 * What the renderer asks
 * ========================================================================== */

static void
send (Part *part)
{
	Mesh *mesh = (Mesh *) grl_mesh_get_handle (part->mesh);

	if (!part->stale || mesh->vboId == NULL)
		return;
	UpdateMeshBuffer (*mesh, 0, mesh->vertices, (gint) (part->n * 12), 0);
	UpdateMeshBuffer (*mesh, 2, mesh->normals, (gint) (part->n * 12), 0);
	part->stale = FALSE;
}

static const LrgMeshData *
live_get_mesh (gpointer data)
{
	Piece *piece = data;
	guint  i;

	if (piece->data != NULL && piece->data_revision == piece->revision)
		return piece->data;
	g_clear_pointer (&piece->data, lrg_mesh_data_free);
	for (i = 0; i < piece->parts->len; i++)
	{
		g_autoptr(LrgMeshData) one = lrg_mesh_data_new_from_mesh (g_array_index (piece->parts, Part, i).mesh, NULL);

		if (one == NULL)
			continue;
		if (piece->data == NULL)
			piece->data = g_steal_pointer (&one);
		else
			lrg_mesh_data_append (piece->data, one, NULL);
	}
	piece->data_revision = piece->revision;
	return piece->data;
}

static guint64
live_get_revision (gpointer data)
{
	return ((Piece *) data)->revision;
}

static gboolean
live_get_bounds (gpointer          data,
                 LrgBoundingBox3D *out)
{
	const Piece *piece = data;
	guint        i;

	if (piece->parts->len == 0)
		return FALSE;
	*out = g_array_index (piece->parts, Part, 0).bounds;
	for (i = 1; i < piece->parts->len; i++)
	{
		const LrgBoundingBox3D *box = &g_array_index (piece->parts, Part, i).bounds;

		out->min.x = MIN (out->min.x, box->min.x);
		out->min.y = MIN (out->min.y, box->min.y);
		out->min.z = MIN (out->min.z, box->min.z);
		out->max.x = MAX (out->max.x, box->max.x);
		out->max.y = MAX (out->max.y, box->max.y);
		out->max.z = MAX (out->max.z, box->max.z);
	}
	return TRUE;
}

static guint
live_get_n_parts (gpointer data)
{
	return ((Piece *) data)->parts->len;
}

static gboolean
live_get_part (gpointer           data,
               guint              index,
               GrlMesh          **mesh,
               guint             *material_slot,
               LrgBoundingBox3D  *bounds)
{
	Part *part = &g_array_index (((Piece *) data)->parts, Part, index);

	send (part);
	*mesh = part->mesh;
	*material_slot = 0;
	*bounds = part->bounds;
	return TRUE;
}

static const LrgMeshLive live = { live_get_mesh, live_get_revision, live_get_bounds, live_get_n_parts, live_get_part };

/* ==========================================================================
 * Bending
 * ========================================================================== */

/* Out of the way of the tires that are where the sheet was. */
static void
make_room (const LrgCrumpleLook *self,
           gdouble              *point)
{
	guint i;

	for (i = 0; i < self->n_wheels; i++)
	{
		const LrgCrumpleWheel *wheel = &self->wheels[i];
		const gdouble          x = point[0] - wheel->at[0], y = point[1] - wheel->at[1];
		const gdouble          beside = fabs (point[2] - wheel->at[2]) - wheel->half_width;
		const gdouble          far = sqrt (x * x + y * y);
		const gdouble          deep = wheel->radius + ROOM - far;
		gdouble                share;

		if (deep <= 0.0 || beside >= AROUND || far < 1e-6)
			continue;
		share = 1.0 - MAX (beside, 0.0) / AROUND;
		share *= share * (3.0 - 2.0 * share);
		point[0] += x / far * deep * share;
		point[1] += y / far * deep * share;
	}
}

/* Where a point of the car is now, with the folds of the sheet itself across @normal. */
static void
carry (const LrgCrumpleLook *self,
       LrgCrumple           *frame,
       const gdouble        *point,
       const gdouble        *normal,
       gdouble              *out)
{
	gdouble off[3], near[3], beside[3], shorter = 0.0, wave;
	guint   k, axis;

	lrg_crumple_follow (frame, point, off);
	for (k = 0; k < 3; k++)
		out[k] = point[k] + off[k];
	if (off[0] * off[0] + off[1] * off[1] + off[2] * off[2] > 1e-6)
	{
		/* how much shorter it gets along the car and across it, here */
		for (axis = 0; axis < 3; axis += 2)
		{
			gdouble by;

			memcpy (beside, point, sizeof beside);
			beside[axis] += 0.05;
			lrg_crumple_follow (frame, beside, near);
			by = (off[axis] - near[axis]) / 0.05;
			shorter = MAX (shorter, by * (1.0 - fabs (normal[axis])));
		}
		if (shorter > 0.02)
		{
			/* a sine of this depth is that much longer than its base: (pi depth / fold)^2 */
			wave = MIN (FOLD / G_PI * sqrt (MIN (shorter, 1.0)), DEEPEST);
			/* folds that are not straight: a sheet gives where it is weakest */
			wave *= sin (2.0 * G_PI * (point[0] + 0.35 * point[2]) / FOLD + 1.7 * sin (5.1 * point[2] + 3.3 * point[1]))
			      * (0.65 + 0.35 * sin (9.0 * point[2] - 6.0 * point[1] + 2.0 * point[0]));
			for (k = 0; k < 3; k++)
				out[k] += normal[k] * wave;
		}
	}
	make_room (self, out);
}

static void
turn (const gfloat  *m,
      const gdouble *v,
      gdouble       *out)
{
	guint k;

	for (k = 0; k < 3; k++)
		out[k] = (gdouble) m[k] * v[0] + (gdouble) m[4 + k] * v[1] + (gdouble) m[8 + k] * v[2];
}

static gdouble
make_unit (gdouble *v)
{
	const gdouble size = sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);

	if (size > 1e-12)
	{
		v[0] /= size;
		v[1] /= size;
		v[2] /= size;
	}
	return size;
}

static void
cross (const gdouble *a,
       const gdouble *b,
       gdouble       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

static void
bend_part (Piece      *piece,
           Part       *part,
           LrgCrumple *frame)
{
	Mesh         *mesh = (Mesh *) grl_mesh_get_handle (part->mesh);
	const gfloat *normals = part->rest + (gsize) part->n * 3;
	guint         i, k;

	for (i = 0; i < part->n; i++)
	{
		const gfloat *was = part->rest + (gsize) i * 3, *stood = normals + (gsize) i * 3;
		gfloat       *at = mesh->vertices + (gsize) i * 3, *stands = mesh->normals + (gsize) i * 3;
		gfloat        in_car[3], place[3];
		gdouble       point[3], normal[3], now[3], off = 0.0;

		lrg_math3d_transform_point (piece->to, was, in_car);
		for (k = 0; k < 3; k++)
		{
			point[k] = (gdouble) in_car[k];
			normal[k] = (gdouble) stood[k];
		}
		turn (piece->to, normal, now);
		memcpy (normal, now, sizeof normal);
		make_unit (normal);
		carry (piece->of, frame, point, normal, now);
		for (k = 0; k < 3; k++)
			off += fabs (now[k] - point[k]);
		if (off < 1e-5)
		{
			memcpy (at, was, 3 * sizeof *at);
			memcpy (stands, stood, 3 * sizeof *stands);
		}
		else
		{
			/* two steps along the surface say where it looks now */
			gdouble u[3], v[3], a[3], b[3], to_a[3], to_b[3], out[3];
			const gdouble any[3] = { fabs (normal[1]) > 0.8 ? 1.0 : 0.0, fabs (normal[1]) > 0.8 ? 0.0 : 1.0, 0.0 };

			cross (any, normal, u);
			make_unit (u);
			cross (normal, u, v);
			for (k = 0; k < 3; k++)
			{
				place[k] = (gfloat) now[k];
				a[k] = point[k] + u[k] * STEP;
				b[k] = point[k] + v[k] * STEP;
			}
			carry (piece->of, frame, a, normal, to_a);
			carry (piece->of, frame, b, normal, to_b);
			for (k = 0; k < 3; k++)
			{
				to_a[k] -= now[k];
				to_b[k] -= now[k];
			}
			cross (to_a, to_b, out);
			lrg_math3d_transform_point (piece->back, place, at);
			if (make_unit (out) > 1e-9)
			{
				turn (piece->back, out, a);
				make_unit (a);
				for (k = 0; k < 3; k++)
					stands[k] = (gfloat) a[k];
			}
		}
		if (i == 0)
		{
			part->bounds.min.x = part->bounds.max.x = at[0];
			part->bounds.min.y = part->bounds.max.y = at[1];
			part->bounds.min.z = part->bounds.max.z = at[2];
		}
		part->bounds.min.x = MIN (part->bounds.min.x, at[0]);
		part->bounds.min.y = MIN (part->bounds.min.y, at[1]);
		part->bounds.min.z = MIN (part->bounds.min.z, at[2]);
		part->bounds.max.x = MAX (part->bounds.max.x, at[0]);
		part->bounds.max.y = MAX (part->bounds.max.y, at[1]);
		part->bounds.max.z = MAX (part->bounds.max.z, at[2]);
	}
	part->stale = TRUE;
}

/* Whether the frame has moved anywhere that @model lies. */
static gboolean
is_moved (Piece      *piece,
          GrlModel   *model,
          LrgCrumple *frame)
{
	const Model *from = (const Model *) grl_model_get_handle (model);
	gint         i, j;

	for (i = 0; from != NULL && i < from->meshCount; i++)
	{
		const Mesh *mesh = &from->meshes[i];

		for (j = 0; mesh->vertices != NULL && j < mesh->vertexCount; j++)
		{
			gfloat  in_car[3];
			gdouble point[3], off[3];

			lrg_math3d_transform_point (piece->to, mesh->vertices + (gsize) j * 3, in_car);
			point[0] = (gdouble) in_car[0];
			point[1] = (gdouble) in_car[1];
			point[2] = (gdouble) in_car[2];
			lrg_crumple_follow (frame, point, off);
			if (fabs (off[0]) + fabs (off[1]) + fabs (off[2]) > LEAST)
				return TRUE;
		}
	}
	return FALSE;
}

static gboolean
copy_model (Piece    *piece,
            GrlModel *model)
{
	const Model *from = (const Model *) grl_model_get_handle (model);
	gint         i;

	drop_parts (piece);
	piece->model = (GrlModel *) g_object_ref (model);
	for (i = 0; from != NULL && i < from->meshCount; i++)
	{
		const Mesh       *is = &from->meshes[i];
		Part              part = { NULL };
		Mesh              mesh;
		g_autoptr(GError) error = NULL;

		if (is->vertexCount <= 0 || is->vertexCount > 65535 || is->vertices == NULL || is->normals == NULL)
			return FALSE;
		_lrg_mesh_copy_fine (is, EDGE, MOST_VERTICES, &mesh);
		part.n = (guint) mesh.vertexCount;
		part.rest = g_new (gfloat, (gsize) part.n * 6);
		memcpy (part.rest, mesh.vertices, (gsize) part.n * 12);
		memcpy (part.rest + (gsize) part.n * 3, mesh.normals, (gsize) part.n * 12);
		part.mesh = lrg_mesh_simplify_wrap_raylib_mesh (&mesh, &error);
		if (part.mesh == NULL)
		{
			g_debug ("LrgCrumpleLook: %s", error->message);
			g_free (part.rest);
			return FALSE;
		}
		g_array_append_val (piece->parts, part);
	}
	return piece->parts->len > 0;
}

static void
bend_piece (Piece      *piece,
            LrgCrumple *frame)
{
	GrlModel *model;
	guint     i;

	if (piece->renderer == NULL || piece->failed)
		return;
	model = lrg_mesh_renderer_component_get_model (piece->renderer);
	if (model == NULL)
		return;
	if (model != piece->model)
	{
		if (!piece->given && !is_moved (piece, model, frame))
		{
			piece->done = piece->of->changes;
			return;
		}
		if (!copy_model (piece, model))
		{
			piece->failed = TRUE;
			drop_parts (piece);
			if (piece->given)
				_lrg_mesh_renderer_component_set_live (piece->renderer, NULL, NULL);
			piece->given = FALSE;
			return;
		}
	}
	for (i = 0; i < piece->parts->len; i++)
		bend_part (piece, &g_array_index (piece->parts, Part, i), frame);
	piece->revision++;
	piece->done = piece->of->changes;
	if (!piece->given)
		_lrg_mesh_renderer_component_set_live (piece->renderer, &live, piece);
	piece->given = TRUE;
}

/* ==========================================================================
 * Of the vehicle
 * ========================================================================== */

static void
find_pieces (LrgCrumpleLook     *self,
             LrgEntity3D        *entity,
             const gfloat       *to,
             LrgCrumpleLookSkip  skip,
             gpointer            data)
{
	LrgComponent *renderer = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	guint         i;

	if (renderer != NULL)
	{
		Piece *piece = g_new0 (Piece, 1);

		memcpy (piece->to, to, sizeof piece->to);
		if (lrg_math3d_invert (to, piece->back))
		{
			piece->of = self;
			piece->revision = 1;
			piece->parts = g_array_new (FALSE, FALSE, sizeof (Part));
			g_set_weak_pointer (&piece->renderer, LRG_MESH_RENDERER_COMPONENT (renderer));
			g_ptr_array_add (self->pieces, piece);
		}
		else
			g_free (piece);
	}
	for (i = 0; i < lrg_entity3d_get_n_children (entity); i++)
	{
		LrgEntity3D *child = lrg_entity3d_get_child (entity, i);
		gfloat       own[16], all[16];

		if (skip != NULL && skip (child, data))
			continue;
		lrg_entity3d_get_local_matrix (child, own);
		lrg_math3d_multiply (to, own, all);
		find_pieces (self, child, all, skip, data);
	}
}

LrgCrumpleLook *
_lrg_crumple_look_new (LrgEntity3D        *car,
                       LrgCrumpleLookSkip  skip,
                       gpointer            data)
{
	static const gfloat same[16] = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };
	LrgCrumpleLook     *self = g_new0 (LrgCrumpleLook, 1);

	self->pieces = g_ptr_array_new_with_free_func (piece_free);
	find_pieces (self, car, same, skip, data);
	return self;
}

void
_lrg_crumple_look_free (LrgCrumpleLook *self)
{
	if (self == NULL)
		return;
	g_ptr_array_unref (self->pieces);
	g_free (self->moved);
	g_free (self);
}

static void
get_moved (LrgCrumple *frame,
           guint       node,
           gdouble    *out)
{
	gdouble first[3];
	guint   k;

	lrg_crumple_get_node (frame, node, out, first, NULL);
	for (k = 0; k < 3; k++)
		out[k] -= first[k];
}

void
_lrg_crumple_look_set (LrgCrumpleLook        *self,
                       LrgCrumple            *frame,
                       const LrgCrumpleWheel *wheels,
                       guint                  n_wheels)
{
	const guint n = lrg_crumple_get_n_nodes (frame);
	gboolean    other = FALSE;
	guint       i, k;

	if (!IsWindowReady ())
		return;
	if (n != self->n_nodes)
	{
		g_free (self->moved);
		self->moved = g_new0 (gdouble, (gsize) n * 3);
		self->n_nodes = n;
	}
	for (i = 0; i < n && !other; i++)
	{
		gdouble now[3];

		get_moved (frame, i, now);
		for (k = 0; k < 3; k++)
			other = other || fabs (now[k] - self->moved[i * 3 + k]) > LEAST;
	}
	if (other)
	{
		for (i = 0; i < n; i++)
			get_moved (frame, i, self->moved + i * 3);
		self->n_wheels = MIN (n_wheels, MOST_WHEELS);
		if (self->n_wheels > 0)
			memcpy (self->wheels, wheels, self->n_wheels * sizeof *wheels);
		self->changes++;
	}
	/* also a mesh that was read after the crash */
	for (i = 0; i < self->pieces->len; i++)
	{
		Piece *piece = g_ptr_array_index (self->pieces, i);

		if (piece->done != self->changes)
			bend_piece (piece, frame);
	}
}
