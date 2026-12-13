/* lrg-fracture-geometry-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The polyhedron geometry under LrgFracture, in doubles: closed sets of
 * polygon faces, cut by planes (any closed solid, convex or not: the cut
 * is closed by cap triangles built from the cut's boundary loops, holes
 * included), split into connected components, triangulated by ear
 * clipping, decomposed into convex parts, and compared for shared
 * (bonded) faces. Also the generalized winding number of a point.
 *
 * Exactness rule: a point where a cut crosses an edge is computed from
 * the edge's endpoints in a canonical order, so the two faces sharing
 * the edge get bit-identical points. Faces therefore always share their
 * corners bit for bit, which is what loop chaining and component
 * detection match on.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* A corner of a face: position and texture coordinate. */
typedef struct
{
	gdouble p[3];
	gdouble uv[2];
} LrgFxCorner;

/* A planar, convex or concave (cap triangles are convex) polygon face. */
typedef struct
{
	GArray  *corners;     /* LrgFxCorner, counter-clockwise seen from outside */
	gdouble  normal[3];   /* unit, outward */
	guint32  material;
	gboolean interior;    /* made by a cut */
} LrgFxFace;

/* An empty face array (LrgFxFace, clears its corners). */
G_GNUC_INTERNAL
GArray *
lrg_fx_faces_new (void);

/* A deep copy of a face array. */
G_GNUC_INTERNAL
GArray *
lrg_fx_faces_copy (GArray *faces);

/* Appends a face with @n corners; the normal is computed (Newell). */
G_GNUC_INTERNAL
void
lrg_fx_faces_add (GArray            *faces,
                  const LrgFxCorner *corners,
                  guint              n,
                  guint32            material,
                  gboolean           interior);

/*
 * Keeps the part of the closed solid @faces strictly behind the plane
 * dot (n, x) < d - eps (points within eps of the plane count as cut
 * away), and closes every cut with cap triangles of @material whose
 * outward normal is @n. Returns 1 when the solid changed, 0 when nothing
 * was beyond the plane, -1 when the cut's boundary did not close into
 * loops (degenerate input): @faces is then unchanged. *cap_area gets the
 * caps' area.
 */
G_GNUC_INTERNAL
gint
lrg_fx_clip (GArray        *faces,
             const gdouble *n,
             gdouble        d,
             gdouble        eps,
             guint32        material,
             gdouble       *cap_area);

/*
 * lrg_fx_clip(), retried with the plane moved away by small deterministic
 * offsets (up to four times) when a cut does not close. Returns as
 * lrg_fx_clip() does; -1 only when every try failed.
 */
G_GNUC_INTERNAL
gint
lrg_fx_clip_robust (GArray        *faces,
                    const gdouble *n,
                    gdouble        d,
                    gdouble        eps,
                    guint32        material,
                    gdouble       *cap_area);

/* Splits @faces into its connected pieces (faces joined through shared
 * edges). Returns a GPtrArray of face arrays (largest first, ties in
 * first-face order). */
G_GNUC_INTERNAL
GPtrArray *
lrg_fx_components (GArray *faces);

/* Triangulates every face (ear clipping; collinear corners are kept so
 * edges stay shared). Returns triangles as faces of three corners. */
G_GNUC_INTERNAL
GArray *
lrg_fx_triangulate (GArray *faces);

/*
 * Ear-clips one polygon given as 2D points (with @n_loops loops: the
 * first counter-clockwise, the others clockwise holes). Appends index
 * triples into @tris (guint, into the concatenated loops). Returns FALSE
 * for a degenerate polygon.
 */
G_GNUC_INTERNAL
gboolean
lrg_fx_triangulate_loops (const gdouble *xy,
                          const guint   *loop_sizes,
                          guint          n_loops,
                          GArray        *tris);

/* Maps every corner through the row-major 3x3 matrix @m, recomputes the
 * normals and re-projects the interior faces' texture coordinates (one
 * unit per metre on the face plane). */
G_GNUC_INTERNAL
void
lrg_fx_faces_transform (GArray        *faces,
                        const gdouble *m);

/* Volume of a closed face set (divergence theorem). */
G_GNUC_INTERNAL
gdouble
lrg_fx_volume (GArray *faces);

/*
 * Decomposes the closed solid into convex pieces, splitting along the
 * planes of faces that something sticks out in front of by more than
 * @tolerance, until every piece is convex within it, @max_parts pieces
 * exist or no split helps (the remaining piece is then used as is).
 * Returns a GPtrArray of GArray (gdouble triples: each piece's distinct
 * corners).
 */
G_GNUC_INTERNAL
GPtrArray *
lrg_fx_convex_parts (GArray  *faces,
                     gdouble  tolerance,
                     guint    max_parts);

/*
 * The area where an interior face of @a and an interior face of @b lie on
 * the same plane facing each other, and the area-weighted centroid and
 * @a's normal there. Returns the area (0 when they do not touch).
 */
G_GNUC_INTERNAL
gdouble
lrg_fx_shared_area (GArray        *a,
                    GArray        *b,
                    gdouble        eps,
                    gdouble       *centroid,
                    gdouble       *normal);

/* The generalized winding number of @p for a closed indexed triangle
 * mesh: about 1 inside, about 0 outside. */
G_GNUC_INTERNAL
gdouble
lrg_fx_winding_number (const gfloat  *positions,
                       const guint32 *indices,
                       guint          n_indices,
                       const gdouble *p);

G_END_DECLS
