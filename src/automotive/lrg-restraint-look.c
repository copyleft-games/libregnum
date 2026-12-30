/* lrg-restraint-look.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A belt that is pulled tight takes the shortest way over a body.  Cut the body with the plane
 * of the belt: that way is the convex hull of the cut, from one end of the belt to the other.
 * So the belt lies on the clothes as they are drawn, whoever sits there, and never in them.
 *
 * An airbag is a cushion as deep as its gas makes it.  Whoever lies in it presses it in: how far
 * they are in front of each place of it is noted on a grid, and the cloth stays on its own side.
 * Its folds and how it hangs when it is empty are made up.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include <raylib.h>
#include <rlgl.h>

#include "lrg-restraint-look-private.h"
#include "../animation/lrg-rig-private.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-material.h"
#include "../person/lrg-person-component-private.h"
#include "../person/lrg-person.h"
#include "../world3d/lrg-entity3d.h"

#define HALF_WIDTH (0.024f)   /* m; webbing is 46 to 50 mm wide */
#define ABOVE      (0.005f)   /* m between the belt and the clothes */
#define ALONG      64         /* places along a belt */
#define RINGS      26         /* of the airbag, from its middle at the back to that in front */
#define SPOKES     48
#define CELLS      28         /* of the grid that people press into the airbag, each way */
#define FLAT_DEPTH 0.05f      /* m, of an airbag that is pressed to its base; a guess by eye */
#define STRETCH    0.45f      /* how steep the cloth is beside a dent; a guess by eye */
#define SIDES      24         /* places along each raised side of a seat */
#define FREE       (1e6f)
#define TOO_FAR    (40.0f)    /* m from the eye at which nothing is worked out anew */
#define LIMP_DEPTH (0.10f)    /* an empty airbag is that share as deep, of cloth on cloth */

/* A mesh whose vertices move */
typedef struct
{
	GrlMesh          *mesh;
	gfloat           *at, *normals, *uv;
	guint16          *faces;
	guint             n, n_faces;
	LrgBoundingBox3D  box;
	gboolean          stale;
} Skin;

/* A corner of somebody's clothes that belts or airbags touch */
typedef struct
{
	gfloat  at[3];
	guint16 joints[4];
	gfloat  weights[4];
	guint8  kind;
} Corner;

enum
{
	KIND_CHEST = 1,           /* the belt over the shoulder lies on it */
	KIND_LAP   = 2,           /* the other one does */
	KIND_BAG   = 4,           /* the airbag meets it */
	KIND_ARM   = 8            /* it meets this only when it comes from the front */
};

typedef struct
{
	Skin    belt;             /* both parts of it, one after the other */
	Skin    bag;
	Skin    buckle;
	gpointer known;           /* whose corners: an LrgPerson, only compared */
	GArray  *corners;         /* Corner */
	gfloat  *points;          /* where they are, 3 numbers each */
	guint    n_points;
} Seat;

struct _LrgRestraintLook
{
	Seat         seats[LRG_OCCUPANT_SEAT_LAST];
	LrgMaterial *webbing, *cloth, *plastic;
};

/* ==========================================================================
 * Meshes that move
 * ========================================================================== */

static void
skin_clear (Skin *self)
{
	g_clear_object (&self->mesh);
	g_clear_pointer (&self->at, g_free);
	g_clear_pointer (&self->normals, g_free);
	g_clear_pointer (&self->uv, g_free);
	g_clear_pointer (&self->faces, g_free);
	self->n = self->n_faces = 0;
}

static void
skin_make (Skin  *self,
           guint  n,
           guint  n_faces)
{
	skin_clear (self);
	self->n = n;
	self->n_faces = n_faces;
	self->at = g_new0 (gfloat, 3 * n);
	self->normals = g_new0 (gfloat, 3 * n);
	self->uv = g_new0 (gfloat, 2 * n);
	self->faces = g_new0 (guint16, 3 * n_faces);
}

/* Puts what it is now on the graphics card. */
static gboolean
skin_send (Skin *self)
{
	static const gfloat  one[9] = { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f };
	static const guint16 face[3] = { 0, 1, 2 };
	Mesh                *mesh;
	Mesh                 made;
	guint                i, k;

	if (!IsWindowReady ())
		return FALSE;
	if (self->stale || self->mesh == NULL)
	{
		self->box.min.x = self->box.min.y = self->box.min.z = FREE;
		self->box.max.x = self->box.max.y = self->box.max.z = -FREE;
		for (i = 0; i < self->n; i++)
			for (k = 0; k < 3; k++)
			{
				gfloat *low = &self->box.min.x + k, *high = &self->box.max.x + k;

				*low = MIN (*low, self->at[3 * i + k]);
				*high = MAX (*high, self->at[3 * i + k]);
			}
	}
	if (self->mesh == NULL)
	{
		memset (&made, 0, sizeof made);
		made.vertexCount = (int) self->n;
		made.triangleCount = (int) self->n_faces;
		made.vertices = RL_MALLOC (3 * sizeof (float) * self->n);
		made.normals = RL_MALLOC (3 * sizeof (float) * self->n);
		made.texcoords = RL_MALLOC (2 * sizeof (float) * self->n);
		made.indices = RL_MALLOC (3 * sizeof (unsigned short) * self->n_faces);
		memcpy (made.vertices, self->at, 3 * sizeof (float) * self->n);
		memcpy (made.normals, self->normals, 3 * sizeof (float) * self->n);
		memcpy (made.texcoords, self->uv, 2 * sizeof (float) * self->n);
		memcpy (made.indices, self->faces, 3 * sizeof (unsigned short) * self->n_faces);
		/* graylib takes no raylib mesh as it is: a triangle is made and filled with ours */
		self->mesh = grl_mesh_new_custom (one, 3, NULL, face, 3);
		if (self->mesh == NULL)
		{
			UnloadMesh (made);
			return FALSE;
		}
		mesh = (Mesh *) grl_mesh_get_handle (self->mesh);
		UnloadMesh (*mesh);
		*mesh = made;
		UploadMesh (mesh, true);
		self->stale = FALSE;
	}
	else if (self->stale)
	{
		const gint size = (gint) (3 * sizeof (float) * self->n);

		mesh = (Mesh *) grl_mesh_get_handle (self->mesh);
		memcpy (mesh->vertices, self->at, (gsize) size);
		memcpy (mesh->normals, self->normals, (gsize) size);
		UpdateMeshBuffer (*mesh, RL_DEFAULT_SHADER_ATTRIB_LOCATION_POSITION, self->at, size, 0);
		UpdateMeshBuffer (*mesh, RL_DEFAULT_SHADER_ATTRIB_LOCATION_NORMAL, self->normals, size, 0);
		self->stale = FALSE;
	}
	return TRUE;
}

static void
make_unit (gfloat *v)
{
	const gfloat size = sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);

	if (size > 1e-9f)
	{
		v[0] /= size;
		v[1] /= size;
		v[2] /= size;
	}
}

static void
cross (const gfloat *a,
       const gfloat *b,
       gfloat       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

static gfloat
dot (const gfloat *a,
     const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* Corners get the mean of their faces. */
static void
skin_smooth (Skin *self)
{
	guint i, j, k;

	memset (self->normals, 0, 3 * sizeof (gfloat) * self->n);
	for (i = 0; i < self->n_faces; i++)
	{
		const guint16 *face = self->faces + 3 * i;
		gfloat         a[3], b[3], n[3];

		for (k = 0; k < 3; k++)
		{
			a[k] = self->at[3 * face[1] + k] - self->at[3 * face[0] + k];
			b[k] = self->at[3 * face[2] + k] - self->at[3 * face[0] + k];
		}
		cross (a, b, n);
		for (j = 0; j < 3; j++)
			for (k = 0; k < 3; k++)
				self->normals[3 * face[j] + k] += n[k];
	}
	for (i = 0; i < self->n; i++)
		make_unit (self->normals + 3 * i);
}

/* ==========================================================================
 * Whoever sits there
 * ========================================================================== */

/* What of a body a bone moves. */
static guint8
get_kind (const LrgRigBone *bones,
          guint             bone)
{
	gint at = (gint) bone;

	while (at >= 0)
	{
		const gchar *name = bones[at].name;

		if (g_str_has_prefix (name, "clavicle"))
			return (gint) bone == at ? KIND_CHEST | KIND_BAG : KIND_ARM;
		if (g_str_has_prefix (name, "neck") || g_str_has_prefix (name, "head"))
			return KIND_BAG;
		if (g_str_has_prefix (name, "chest") || g_str_has_prefix (name, "spine"))
			return KIND_CHEST | KIND_LAP | KIND_BAG;
		if ((g_str_has_prefix (name, "upper_leg") || g_str_has_prefix (name, "skirt")) && (gint) bone == at)
			return KIND_LAP;
		if (g_str_has_prefix (name, "hips"))
			return (gint) bone == at ? KIND_CHEST | KIND_LAP | KIND_BAG : 0;
		at = bones[at].parent;
	}
	return 0;
}

static void
learn_corners (Seat      *seat,
               LrgPerson *person)
{
	const LrgRigBone *bones;
	guint             n_bones, part, i, k;

	seat->known = person;
	if (seat->corners == NULL)
		seat->corners = g_array_new (FALSE, FALSE, sizeof (Corner));
	g_array_set_size (seat->corners, 0);
	bones = _lrg_rig_get_bones (lrg_person_get_rig (person), &n_bones);
	for (part = 0; part < lrg_person_get_n_parts (person); part++)
	{
		const LrgMeshData *mesh = lrg_person_get_part_mesh (person, part, 1);
		const gfloat      *at, *weights;
		const guint16     *joints;
		gsize              n, n_joints, n_weights;

		if (mesh == NULL)
			continue;
		at = lrg_mesh_data_get_vertices (mesh, NULL);
		n = lrg_mesh_data_get_n_vertices (mesh);
		joints = lrg_mesh_data_get_joints (mesh, &n_joints);
		weights = lrg_mesh_data_get_weights (mesh, &n_weights);
		if (at == NULL || joints == NULL || weights == NULL || n_joints < 4 * n || n_weights < 4 * n)
			continue;
		for (i = 0; i < n; i++)
		{
			Corner corner;
			gfloat share[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

			corner.kind = 0;
			for (k = 0; k < 4; k++)
			{
				const guint joint = joints[4 * i + k];
				guint8      kind;

				corner.joints[k] = (guint16) MIN (joint, n_bones - 1);
				corner.weights[k] = joint < n_bones ? weights[4 * i + k] : 0.0f;
				kind = get_kind (bones, corner.joints[k]);
				share[0] += (kind & KIND_CHEST) != 0 ? corner.weights[k] : 0.0f;
				share[1] += (kind & KIND_LAP) != 0 ? corner.weights[k] : 0.0f;
				share[2] += (kind & KIND_BAG) != 0 ? corner.weights[k] : 0.0f;
				share[3] += (kind & KIND_ARM) != 0 ? corner.weights[k] : 0.0f;
			}
			corner.kind = (guint8) ((share[0] > 0.6f ? KIND_CHEST : 0) | (share[1] > 0.6f ? KIND_LAP : 0) | (share[2] > 0.6f ? KIND_BAG : 0) |
			                        (share[3] > 0.6f ? KIND_ARM : 0));
			if (corner.kind == 0)
				continue;
			memcpy (corner.at, at + 3 * i, sizeof corner.at);
			g_array_append_val (seat->corners, corner);
		}
	}
	g_free (seat->points);
	seat->points = g_new (gfloat, 3 * MAX (seat->corners->len, 1));
}

/* Where they are drawn, in the space of the car. */
static gboolean
find_corners (Seat               *seat,
              LrgPersonComponent *sitter,
              const gfloat       *from_world)
{
	LrgEntity3D            *entity = sitter != NULL ? lrg_component_get_entity (LRG_COMPONENT (sitter)) : NULL;
	LrgPerson              *person = sitter != NULL ? lrg_person_component_get_person (sitter) : NULL;
	const gfloat           *palette;
	g_autofree gfloat      *bones = NULL;
	gfloat                  to[16];
	guint                   n, i, j, k;

	seat->n_points = 0;
	if (entity == NULL || person == NULL)
		return FALSE;
	palette = _lrg_person_component_get_palette (sitter, &n);
	if (palette == NULL || n == 0)
		return FALSE;
	if (seat->known != person)
		learn_corners (seat, person);
	lrg_math3d_multiply (from_world, lrg_entity3d_peek_world_matrix (entity), to);
	bones = g_new (gfloat, 16 * n);
	for (i = 0; i < n; i++)
		lrg_math3d_multiply (to, palette + 16 * i, bones + 16 * i);
	for (i = 0; i < seat->corners->len; i++)
	{
		const Corner *corner = &g_array_index (seat->corners, Corner, i);
		gfloat       *out = seat->points + 3 * i;

		out[0] = out[1] = out[2] = 0.0f;
		for (j = 0; j < 4; j++)
		{
			const gfloat *m = bones + 16 * (guint) MIN (corner->joints[j], n - 1);

			if (corner->weights[j] <= 0.0f)
				continue;
			for (k = 0; k < 3; k++)
				out[k] += corner->weights[j] * (m[k] * corner->at[0] + m[4 + k] * corner->at[1] + m[8 + k] * corner->at[2] + m[12 + k]);
		}
	}
	seat->n_points = seat->corners->len;
	return seat->n_points > 0;
}

/* ==========================================================================
 * The belt
 * ========================================================================== */

typedef struct
{
	gfloat u, v;
} Flat;

static gint
compare_flat (gconstpointer a,
              gconstpointer b)
{
	const Flat *one = a, *two = b;

	return one->u < two->u ? -1 : one->u > two->u ? 1 : one->v < two->v ? -1 : one->v > two->v;
}

gboolean
_lrg_restraint_find_way (const gfloat *points,
                         guint         n_points,
                         const gfloat *from,
                         const gfloat *to,
                         const gfloat *over,
                         gfloat        half,
                         gfloat        above,
                         guint         n_out,
                         gfloat       *out_at,
                         gfloat       *out_normals,
                         gfloat       *out_across)
{
	g_autoptr(GArray) flat = g_array_new (FALSE, FALSE, sizeof (Flat));
	g_autofree Flat  *way = g_new (Flat, n_out);
	gfloat            u[3], v[3], side[3], length, whole = 0.0f, gone = 0.0f;
	guint             i, k, n = 0, at = 0, turn;
	Flat              end = { 0.0f, 0.0f };

	for (k = 0; k < 3; k++)
	{
		u[k] = to[k] - from[k];
		v[k] = over[k] - from[k];
	}
	length = sqrtf (dot (u, u));
	if (length < 0.05f || n_out < 2)
		return FALSE;
	make_unit (u);
	{
		const gfloat along = dot (v, u);

		for (k = 0; k < 3; k++)
			v[k] -= along * u[k];
	}
	make_unit (v);
	cross (u, v, side);
	make_unit (side);
	memcpy (out_across, side, 3 * sizeof (gfloat));

	g_array_append_val (flat, end);
	end.u = length;
	g_array_append_val (flat, end);
	for (i = 0; i < n_points; i++)
	{
		gfloat way_to[3];
		Flat   here;

		for (k = 0; k < 3; k++)
			way_to[k] = points[3 * i + k] - from[k];
		if (fabsf (dot (way_to, side)) > half)
			continue;
		here.u = dot (way_to, u);
		here.v = dot (way_to, v) + above;
		if (here.u > 0.0f && here.u < length && here.v > 0.0f)
			g_array_append_val (flat, here);
	}
	g_array_sort (flat, compare_flat);

	/* the upper hull, in place */
	for (i = 0; i < flat->len; i++)
	{
		Flat *hull = (Flat *) flat->data;
		Flat  here = hull[i];

		while (n >= 2 && (hull[n - 1].u - hull[n - 2].u) * (here.v - hull[n - 2].v) - (hull[n - 1].v - hull[n - 2].v) * (here.u - hull[n - 2].u) >= 0.0f)
			n--;
		hull[n++] = here;
	}
	for (i = 1; i < n; i++)
		whole += hypotf (g_array_index (flat, Flat, i).u - g_array_index (flat, Flat, i - 1).u, g_array_index (flat, Flat, i).v - g_array_index (flat, Flat, i - 1).v);

	/* evenly along it */
	for (i = 0; i < n_out; i++)
	{
		const gfloat want = whole * (gfloat) i / (gfloat) (n_out - 1);
		const Flat  *hull = (const Flat *) flat->data;
		gfloat       piece, share;

		while (at + 2 < n && gone + hypotf (hull[at + 1].u - hull[at].u, hull[at + 1].v - hull[at].v) < want)
		{
			gone += hypotf (hull[at + 1].u - hull[at].u, hull[at + 1].v - hull[at].v);
			at++;
		}
		piece = hypotf (hull[at + 1].u - hull[at].u, hull[at + 1].v - hull[at].v);
		share = piece > 1e-9f ? CLAMP ((want - gone) / piece, 0.0f, 1.0f) : 0.0f;
		way[i].u = hull[at].u + share * (hull[at + 1].u - hull[at].u);
		way[i].v = hull[at].v + share * (hull[at + 1].v - hull[at].v);
	}
	/* webbing does not bend as sharply as corners of a mesh; outwards only */
	for (turn = 0; turn < 3; turn++)
	{
		gfloat last = way[0].v;

		for (i = 1; i + 1 < n_out; i++)
		{
			const gfloat mean = 0.5f * (last + way[i + 1].v);

			last = way[i].v;
			way[i].v = MAX (way[i].v, mean);
		}
	}
	for (i = 0; i < n_out; i++)
	{
		const Flat *a = &way[i > 0 ? i - 1 : 0], *b = &way[MIN (i + 1, n_out - 1)];
		gfloat      du = b->u - a->u, dv = b->v - a->v;
		const gfloat size = MAX (hypotf (du, dv), 1e-9f);

		du /= size;
		dv /= size;
		for (k = 0; k < 3; k++)
		{
			out_at[3 * i + k] = from[k] + way[i].u * u[k] + way[i].v * v[k];
			out_normals[3 * i + k] = du * v[k] - dv * u[k];
		}
	}
	return TRUE;
}

/* A strap has two corners at each place, on both sides of its middle. */
static void
lay_strap (Skin         *skin,
           guint         strap,
           const gfloat *at,
           const gfloat *normals,
           const gfloat *across)
{
	guint i, k, j;

	for (i = 0; i < ALONG; i++)
		for (j = 0; j < 2; j++)
		{
			const guint c = 2 * ALONG * strap + 2 * i + j;

			for (k = 0; k < 3; k++)
			{
				skin->at[3 * c + k] = at[3 * i + k] + (j == 0 ? -HALF_WIDTH : HALF_WIDTH) * across[k];
				skin->normals[3 * c + k] = normals[3 * i + k];
			}
		}
	skin->stale = TRUE;
}

static void
make_belt (Skin *skin)
{
	guint strap, i, f = 0;

	skin_make (skin, 4 * ALONG, 4 * (ALONG - 1));
	for (strap = 0; strap < 2; strap++)
		for (i = 0; i < ALONG; i++)
		{
			const guint c = 2 * ALONG * strap + 2 * i;

			skin->uv[2 * c + 1] = skin->uv[2 * c + 3] = (gfloat) i / 8.0f;
			skin->uv[2 * c + 2] = 1.0f;
			if (i + 1 == ALONG)
				continue;
			skin->faces[f++] = (guint16) c;
			skin->faces[f++] = (guint16) (c + 1);
			skin->faces[f++] = (guint16) (c + 2);
			skin->faces[f++] = (guint16) (c + 1);
			skin->faces[f++] = (guint16) (c + 3);
			skin->faces[f++] = (guint16) (c + 2);
		}
}

static void
to_floats (const gdouble *in,
           gfloat        *out)
{
	out[0] = (gfloat) in[0];
	out[1] = (gfloat) in[1];
	out[2] = (gfloat) in[2];
}

/* The points of one kind, one after the other. */
static guint
pick (const Seat *seat,
      guint8      kind,
      gfloat     *out)
{
	guint i, n = 0;

	for (i = 0; i < seat->n_points; i++)
		if ((g_array_index (seat->corners, Corner, i).kind & kind) != 0)
			memcpy (out + 3 * n++, seat->points + 3 * i, 3 * sizeof (gfloat));
	return n;
}

/* The raised sides of a seat, which a belt goes over: those of data/vehicles. */
static guint
add_sides (const LrgOccupantSpec *spec,
           gfloat                *out)
{
	guint i, n = 0;

	for (i = 0; i < 2 * SIDES; i++)
	{
		out[3 * n] = (gfloat) spec->hip[0] - 0.20f + 0.55f * (gfloat) (i / 2) / (gfloat) (SIDES - 1);
		out[3 * n + 1] = (gfloat) spec->hip[1] + 0.045f;
		out[3 * n + 2] = (gfloat) spec->hip[2] + ((i & 1) != 0 ? 0.262f : -0.262f);
		n++;
	}
	return n;
}

static void
put_belt (Seat                     *seat,
          const LrgOccupantSpec    *spec,
          const LrgOccupantReading *now,
          gboolean                  worn)
{
	g_autofree gfloat *points = g_new (gfloat, 3 * (seat->n_points + 2 * SIDES));
	gfloat             at[3 * ALONG], normals[3 * ALONG], across[3];
	gfloat             upper[3], outer[3], buckle[3], over[3];
	guint              n;

	if (seat->belt.n == 0)
		make_belt (&seat->belt);
	to_floats (spec->belt_upper, upper);
	to_floats (spec->belt_outer, outer);
	to_floats (spec->belt_buckle, buckle);
	if (worn)
	{
		/* over the breastbone, and low over the hips */
		to_floats (now->chest, over);
		over[0] += 0.30f;
		n = pick (seat, KIND_CHEST, points);
		n += add_sides (spec, points + 3 * n);
		if (_lrg_restraint_find_way (points, n, upper, buckle, over, HALF_WIDTH, ABOVE, ALONG, at, normals, across))
			lay_strap (&seat->belt, 0, at, normals, across);
		to_floats (now->pelvis, over);
		over[0] += 0.20f;
		over[1] += 0.11f;
		n = pick (seat, KIND_LAP, points);
		n += add_sides (spec, points + 3 * n);
		if (_lrg_restraint_find_way (points, n, outer, buckle, over, HALF_WIDTH, ABOVE, ALONG, at, normals, across))
			lay_strap (&seat->belt, 1, at, normals, across);
	}
	else
	{
		/* along the pillar, twice */
		memcpy (over, upper, sizeof over);
		over[0] += 0.3f;
		over[1] -= 0.3f;
		if (_lrg_restraint_find_way (NULL, 0, upper, outer, over, HALF_WIDTH, ABOVE, ALONG, at, normals, across))
		{
			lay_strap (&seat->belt, 0, at, normals, across);
			lay_strap (&seat->belt, 1, at, normals, across);
		}
	}
}

/* The ring the belt comes out of, and the buckle: two small boxes. */
static void
put_buckle (Skin                  *skin,
            const LrgOccupantSpec *spec)
{
	static const gfloat half[2][3] = { { 0.012f, 0.018f, 0.032f }, { 0.018f, 0.045f, 0.028f } };
	guint               box, side, corner, k, c = 0, f = 0;

	skin_make (skin, 48, 24);
	for (box = 0; box < 2; box++)
	{
		gfloat middle[3];

		to_floats (box == 0 ? spec->belt_upper : spec->belt_buckle, middle);
		if (box == 1)
			middle[1] -= 0.03f;
		for (side = 0; side < 6; side++)
		{
			const guint  axis = side / 2, a = (axis + 1) % 3, b = (axis + 2) % 3;
			const gfloat out = (side & 1) != 0 ? 1.0f : -1.0f;

			for (corner = 0; corner < 4; corner++)
			{
				gfloat *at = skin->at + 3 * (c + corner);

				for (k = 0; k < 3; k++)
					at[k] = middle[k];
				at[axis] += out * half[box][axis];
				at[a] += ((corner & 1) != 0 ? 1.0f : -1.0f) * half[box][a];
				at[b] += ((corner & 2) != 0 ? 1.0f : -1.0f) * half[box][b];
				skin->normals[3 * (c + corner) + axis] = out;
			}
			skin->faces[f++] = (guint16) c;
			skin->faces[f++] = (guint16) (c + (out > 0.0f ? 1 : 2));
			skin->faces[f++] = (guint16) (c + (out > 0.0f ? 2 : 1));
			skin->faces[f++] = (guint16) (c + 1);
			skin->faces[f++] = (guint16) (c + (out > 0.0f ? 3 : 2));
			skin->faces[f++] = (guint16) (c + (out > 0.0f ? 2 : 3));
			c += 4;
		}
	}
	skin->stale = TRUE;
}

/* ==========================================================================
 * The airbag
 * ========================================================================== */

static void
make_bag (Skin *skin)
{
	guint ring, spoke, f = 0;

	skin_make (skin, RINGS * (SPOKES + 1), 2 * (RINGS - 1) * SPOKES);
	for (ring = 0; ring < RINGS; ring++)
		for (spoke = 0; spoke <= SPOKES; spoke++)
		{
			const guint c = ring * (SPOKES + 1) + spoke;

			skin->uv[2 * c] = (gfloat) spoke / (gfloat) SPOKES * 4.0f;
			skin->uv[2 * c + 1] = (gfloat) ring / (gfloat) (RINGS - 1) * 2.0f;
			if (ring + 1 == RINGS || spoke == SPOKES)
				continue;
			skin->faces[f++] = (guint16) c;
			skin->faces[f++] = (guint16) (c + SPOKES + 1);
			skin->faces[f++] = (guint16) (c + 1);
			skin->faces[f++] = (guint16) (c + 1);
			skin->faces[f++] = (guint16) (c + SPOKES + 1);
			skin->faces[f++] = (guint16) (c + SPOKES + 2);
		}
}

static void
put_bag (Seat                     *seat,
         const LrgOccupantSpec    *spec,
         const LrgOccupantReading *now)
{
	const gfloat rise = (gfloat) spec->bag_rise;
	const gfloat out[3] = { -cosf (rise), sinf (rise), 0.0f }, up[3] = { sinf (rise), cosf (rise), 0.0f };
	const gfloat age = (gfloat) (now->bag_age / spec->bag_time), full = (gfloat) now->bag_fill;
	/* the gas unfolds it; later there is cloth left that is too large for what is in it */
	const gfloat open = age < 1.0f ? sqrtf (MAX (age, 0.02f)) : 1.0f;
	const gfloat limp = age < 1.0f ? 0.0f : CLAMP ((0.75f - full) / 0.75f, 0.0f, 1.0f);
	const gfloat radius = (gfloat) spec->bag_radius * (0.25f + 0.75f * open);
	const gfloat depth = (gfloat) spec->bag_depth * MAX (full, LIMP_DEPTH);
	const gfloat reach = (gfloat) spec->bag_radius * 1.3f;
	const gfloat step = STRETCH * 2.0f * reach / (gfloat) CELLS;
	gfloat       pressed[CELLS][CELLS];
	guint        i, j, k, ring, spoke;

	if (seat->bag.n == 0)
		make_bag (&seat->bag);

	/* how far from its base the nearest of them is, before each place of it */
	for (i = 0; i < CELLS; i++)
		for (j = 0; j < CELLS; j++)
			pressed[i][j] = FREE;
	for (i = 0; i < seat->n_points; i++)
	{
		const gfloat *at = seat->points + 3 * i;
		const guint8  kind = g_array_index (seat->corners, Corner, i).kind;
		gfloat        way[3], y, z, high;
		gint          a, b, da, db;

		if ((kind & (KIND_BAG | KIND_ARM)) == 0)
			continue;
		for (k = 0; k < 3; k++)
			way[k] = at[k] - (gfloat) spec->bag_at[k];
		high = dot (way, out);
		y = dot (way, up);
		z = way[2];
		/* what is beside it pushes it aside, not in */
		if (high < ((kind & KIND_ARM) != 0 ? 0.6f * depth : 0.0f) || fabsf (y) >= reach || fabsf (z) >= reach)
			continue;
		a = (gint) ((y / reach * 0.5f + 0.5f) * (gfloat) CELLS);
		b = (gint) ((z / reach * 0.5f + 0.5f) * (gfloat) CELLS);
		for (da = -1; da <= 1; da++)
			for (db = -1; db <= 1; db++)
				if (a + da >= 0 && a + da < CELLS && b + db >= 0 && b + db < CELLS)
					pressed[a + da][b + db] = MIN (pressed[a + da][b + db], high);
	}
	/* cloth is stretched over what presses into it, over all of its face: once there and once
	 * back gives each place the least of all others and the way to them */
	for (i = 0; i < CELLS; i++)
		for (j = 0; j < CELLS; j++)
		{
			if (i > 0)
				pressed[i][j] = MIN (pressed[i][j], pressed[i - 1][j] + step);
			if (j > 0)
				pressed[i][j] = MIN (pressed[i][j], pressed[i][j - 1] + step);
		}
	for (i = CELLS; i-- > 0;)
		for (j = CELLS; j-- > 0;)
		{
			if (i + 1 < CELLS)
				pressed[i][j] = MIN (pressed[i][j], pressed[i + 1][j] + step);
			if (j + 1 < CELLS)
				pressed[i][j] = MIN (pressed[i][j], pressed[i][j + 1] + step);
		}

	for (ring = 0; ring < RINGS; ring++)
	{
		/* 0 at its base, pi in the middle of its face; more of them where it bends */
		const gfloat angle = (gfloat) G_PI * (gfloat) ring / (gfloat) (RINGS - 1);
		const gfloat across = powf (MAX (sinf (angle), 0.0f), 0.8f);
		const gfloat height = 0.5f - 0.5f * (cosf (angle) >= 0.0f ? 1.0f : -1.0f) * powf (fabsf (cosf (angle)), 0.9f);

		for (spoke = 0; spoke <= SPOKES; spoke++)
		{
			const gfloat about = 2.0f * (gfloat) G_PI * (gfloat) (spoke % SPOKES) / (gfloat) SPOKES;
			/* pulled in where it is sewn, which shows as folds towards the seam */
			const gfloat fold = sinf (11.0f * about + 0.7f) + 0.6f * sinf (17.0f * about + 2.1f);
			gfloat       r = radius * across * (1.0f + (0.006f + 0.035f * limp) * fold * across);
			gfloat       y = r * cosf (about), z = r * sinf (about), high = depth * height;
			gfloat       a, b, hold;
			gint         ia, ib;

			high += (0.004f + 0.022f * limp) * across * (sinf (23.0f * y + 9.0f * z) + sinf (31.0f * z - 13.0f * y + 1.0f)) * (height > 0.5f ? 1.0f : 0.2f);
			/* empty, it hangs down from what holds it */
			y -= limp * 0.30f * (radius + y) * across;
			high += limp * 0.05f * MAX (0.0f, -y / radius) * (gfloat) spec->bag_radius;
			high = MAX (high, 0.0f);

			a = CLAMP ((y / reach * 0.5f + 0.5f) * (gfloat) CELLS - 0.5f, 0.0f, (gfloat) CELLS - 1.001f);
			b = CLAMP ((z / reach * 0.5f + 0.5f) * (gfloat) CELLS - 0.5f, 0.0f, (gfloat) CELLS - 1.001f);
			ia = (gint) a;
			ib = (gint) b;
			a -= (gfloat) ia;
			b -= (gfloat) ib;
			hold = (1.0f - a) * ((1.0f - b) * pressed[ia][ib] + b * pressed[ia][ib + 1]) + a * ((1.0f - b) * pressed[ia + 1][ib] + b * pressed[ia + 1][ib + 1]);
			hold -= 0.006f;
			if (high > hold)
				/* pressed out it is still two layers of cloth with some gas between them */
				high = MAX (hold, MIN (high, FLAT_DEPTH * height));
			for (k = 0; k < 3; k++)
				seat->bag.at[3 * (ring * (SPOKES + 1) + spoke) + k] = (gfloat) spec->bag_at[k] + high * out[k] + y * up[k] + (k == 2 ? z : 0.0f);
		}
	}
	skin_smooth (&seat->bag);
	/* one place, two corners */
	for (ring = 0; ring < RINGS; ring++)
	{
		gfloat *one = seat->bag.normals + 3 * ring * (SPOKES + 1), *two = one + 3 * SPOKES;

		for (k = 0; k < 3; k++)
			one[k] += two[k];
		make_unit (one);
		memcpy (two, one, 3 * sizeof (gfloat));
	}
	for (spoke = 0; spoke <= SPOKES; spoke++)
		for (k = 0; k < 3; k++)
		{
			seat->bag.normals[3 * spoke + k] = -out[k];
			seat->bag.normals[3 * ((RINGS - 1) * (SPOKES + 1) + spoke) + k] = out[k];
		}
	seat->bag.stale = TRUE;
}

/* ==========================================================================
 * Into the picture
 * ========================================================================== */

static LrgMaterial *
make_material (gfloat r,
               gfloat g,
               gfloat b,
               gfloat rough,
               gfloat sheen)
{
	LrgMaterial *material = lrg_material_new ();

	lrg_material_set_metallic (material, 0.0f);
	lrg_material_set_roughness (material, rough);
	lrg_material_set_sheen (material, sheen);
	lrg_material_set_double_sided (material, TRUE);
	lrg_material_set_cull_mode (material, LRG_MATERIAL_CULL_NONE);
	lrg_material_set_base_color (material, r, g, b, 1.0f);
	return material;
}

static void
add_item (LrgComponent  *car,
          Skin          *skin,
          LrgMaterial   *material,
          LrgRenderList *list)
{
	LrgRenderItem item;

	if (!skin_send (skin))
		return;
	lrg_render_item_init_for_entity (&item, lrg_component_get_entity (car), car);
	item.kind = LRG_RENDER_ITEM_MESH;
	item.mesh = skin->mesh;
	item.material = material;
	lrg_material_get_base_color (material, item.color);
	item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED | LRG_RENDER_ITEM_FLAG_RECEIVE_SHADOW | LRG_RENDER_ITEM_FLAG_CAST_SHADOW);
	item.sort_key = ((guint64) item.kind << 56) | ((guint64) (guintptr) skin->mesh & G_GUINT64_CONSTANT (0x00ffffffffffffff));
	lrg_render_item_set_local_bounds (&item, &skin->box);
	if (lrg_render_list_accepts (list, &item))
		lrg_render_list_add (list, &item);
}

LrgRestraintLook *
_lrg_restraint_look_new (void)
{
	return g_new0 (LrgRestraintLook, 1);
}

void
_lrg_restraint_look_free (LrgRestraintLook *self)
{
	guint i;

	if (self == NULL)
		return;
	for (i = 0; i < LRG_OCCUPANT_SEAT_LAST; i++)
	{
		skin_clear (&self->seats[i].belt);
		skin_clear (&self->seats[i].bag);
		skin_clear (&self->seats[i].buckle);
		g_clear_pointer (&self->seats[i].corners, g_array_unref);
		g_free (self->seats[i].points);
	}
	g_clear_object (&self->webbing);
	g_clear_object (&self->cloth);
	g_clear_object (&self->plastic);
	g_free (self);
}

void
_lrg_restraint_look_collect (LrgRestraintLook         *self,
                             LrgComponent             *car,
                             LrgOccupant              *occupant,
                             LrgOccupantSeat           seat,
                             const LrgOccupantReading *now,
                             LrgPersonComponent       *sitter,
                             LrgRenderList            *list)
{
	Seat           *of = &self->seats[seat];
	const gfloat   *m = lrg_entity3d_peek_world_matrix (lrg_component_get_entity (car));
	LrgOccupantSpec spec;
	gfloat          eye[3], back[16];

	/* everything here is for the graphics card */
	if (m == NULL || !IsWindowReady () || !lrg_math3d_invert (m, back))
		return;
	if (self->webbing == NULL)
	{
		self->webbing = make_material (0.030f, 0.031f, 0.034f, 0.62f, 0.25f);
		self->cloth = make_material (0.60f, 0.595f, 0.58f, 0.92f, 0.20f);
		self->plastic = make_material (0.02f, 0.02f, 0.022f, 0.45f, 0.0f);
	}
	lrg_occupant_get_spec (occupant, &spec);
	lrg_render_list_get_eye (list, eye);
	if (of->belt.n == 0 || hypotf (eye[0] - m[12], eye[2] - m[14]) < TOO_FAR)
	{
		const gboolean there = find_corners (of, sitter, back);

		put_belt (of, &spec, now, there && lrg_occupant_get_belted (occupant));
		if (now->bag_fired && spec.bag_volume > 0.0)
			put_bag (of, &spec, now);
	}
	if (of->buckle.n == 0)
		put_buckle (&of->buckle, &spec);
	add_item (car, &of->belt, self->webbing, list);
	add_item (car, &of->buckle, self->plastic, list);
	if (now->bag_fired && spec.bag_volume > 0.0 && of->bag.n > 0)
		add_item (car, &of->bag, self->cloth, list);
}
