/* lrg-mesh-painter.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshPainter - paints the texture of a mesh in 3D: brush strokes over
 * the surface, images projected from a camera or stuck on like a decal.
 *
 * A brush is a ball in the mesh's space, not a disc in the texture, so a
 * stroke crosses uv seams and stretched charts without a break.  The
 * texels around each chart are filled with the nearest painted ones, so
 * filtering does not pull the background in at the seams.
 *
 * The texture is an #LrgImageDocument: layers with opacity and blend
 * modes, and undo per stroke.  Painting goes to its active layer.
 *
 * Works without a window.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../imageedit/lrg-image-document.h"
#include "lrg-mesh-data.h"
#include "lrg-mesh-surface.h"

G_BEGIN_DECLS

/**
 * LRG_MESH_PAINTER_MAX_SIZE:
 *
 * Largest width and height of the texture of an #LrgMeshPainter.
 *
 * Since: 0.34
 */
#define LRG_MESH_PAINTER_MAX_SIZE (16384)

#define LRG_TYPE_MESH_PAINTER (lrg_mesh_painter_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMeshPainter, lrg_mesh_painter, LRG, MESH_PAINTER, GObject)

/**
 * lrg_mesh_painter_new:
 * @mesh: the mesh (copied), with uvs
 * @width: width of the texture, 1 .. %LRG_MESH_PAINTER_MAX_SIZE
 * @height: height of the texture
 * @error: (nullable): return location for a #GError
 *
 * Prepares a mesh for painting.  Uvs may repeat the texture, and several
 * places may share a texel (mirrored uvs): painting either changes it.
 *
 * Every stroke keeps a copy of its layer for undo.  Up to 1024 x 1024 the
 * document remembers 64 of them, above that as many as fit in 512 MiB, but
 * two at least; lrg_image_document_set_undo_limit() changes that.
 *
 * Returns: (transfer full) (nullable): the painter with one transparent
 *   layer, or %NULL without triangles or uvs, or when the uvs repeat the
 *   texture too often (%LRG_MESH_DATA_ERROR_LIMIT)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshPainter * lrg_mesh_painter_new (const LrgMeshData  *mesh,
                                       guint               width,
                                       guint               height,
                                       GError            **error);

/**
 * lrg_mesh_painter_get_document:
 * @self: an #LrgMeshPainter
 *
 * Gets the layers.  Add, order, hide and blend them there; painting goes
 * to the active one.  Keep every layer as large as the document.
 *
 * Returns: (transfer none): the document
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgImageDocument * lrg_mesh_painter_get_document (LrgMeshPainter *self);

/**
 * lrg_mesh_painter_get_surface:
 * @self: an #LrgMeshPainter
 *
 * Returns: (transfer none): the surface, for picking what is under the
 *   mouse
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshSurface * lrg_mesh_painter_get_surface (LrgMeshPainter *self);

/**
 * lrg_mesh_painter_get_image:
 * @self: an #LrgMeshPainter
 *
 * Flattens the visible layers.
 *
 * Returns: (transfer none): the texture; it changes with the next call
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_mesh_painter_get_image (LrgMeshPainter *self);

/**
 * lrg_mesh_painter_get_coverage:
 * @self: an #LrgMeshPainter
 *
 * Returns: the part of the texture the mesh uses, 0 .. 1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_mesh_painter_get_coverage (LrgMeshPainter *self);

/**
 * lrg_mesh_painter_take_dirty_rect:
 * @self: an #LrgMeshPainter
 * @x: (out) (optional): left edge
 * @y: (out) (optional): top edge
 * @width: (out) (optional): width
 * @height: (out) (optional): height
 *
 * Tells which part of the texture painting has changed since the last
 * call, for a partial upload.
 *
 * Returns: %FALSE (outputs 0) when nothing changed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_painter_take_dirty_rect (LrgMeshPainter *self,
                                           gint           *x,
                                           gint           *y,
                                           gint           *width,
                                           gint           *height);

/* ==========================================================================
 * Brush
 * ========================================================================== */

/**
 * lrg_mesh_painter_set_padding:
 * @self: an #LrgMeshPainter
 * @padding: texels to fill around each chart (default 8)
 *
 * Sets how far paint reaches past the edge of the charts.  Bilinear
 * filtering needs 1 texel, each mipmap level doubles that.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_painter_set_padding (LrgMeshPainter *self,
                                   guint           padding);

/**
 * lrg_mesh_painter_get_padding:
 * @self: an #LrgMeshPainter
 *
 * Returns: texels filled around each chart
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_painter_get_padding (LrgMeshPainter *self);

/**
 * lrg_mesh_painter_set_brush_radius:
 * @self: an #LrgMeshPainter
 * @radius: radius in the units of the mesh, above 0
 *
 * Sets the size of the brush.  The default is a tenth of the mesh's
 * largest side.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_painter_set_brush_radius (LrgMeshPainter *self,
                                        gfloat          radius);

/**
 * lrg_mesh_painter_get_brush_radius:
 * @self: an #LrgMeshPainter
 *
 * Returns: the radius of the brush
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_mesh_painter_get_brush_radius (LrgMeshPainter *self);

/**
 * lrg_mesh_painter_set_brush_hardness:
 * @self: an #LrgMeshPainter
 * @hardness: part of the radius with full paint: 0 fades from the middle,
 *   1 has a hard edge (default 0.5)
 *
 * Sets how soft the edge of the brush is.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_painter_set_brush_hardness (LrgMeshPainter *self,
                                          gfloat          hardness);

/**
 * lrg_mesh_painter_get_brush_hardness:
 * @self: an #LrgMeshPainter
 *
 * Returns: the hardness of the brush
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_mesh_painter_get_brush_hardness (LrgMeshPainter *self);

/**
 * lrg_mesh_painter_set_brush_color:
 * @self: an #LrgMeshPainter
 * @r: red, 0 .. 1, as shown on screen (sRGB)
 * @g: green
 * @b: blue
 * @opacity: opacity of a whole stroke; going over the same place twice in
 *   one stroke does not add up
 *
 * Sets the paint.  The default is opaque white.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_painter_set_brush_color (LrgMeshPainter *self,
                                       gfloat          r,
                                       gfloat          g,
                                       gfloat          b,
                                       gfloat          opacity);

/**
 * lrg_mesh_painter_set_brush_image:
 * @self: an #LrgMeshPainter
 * @image: (nullable): the stamp, %NULL for the round brush
 *
 * Makes the brush stamp an image, tinted with the brush colour, on the
 * plane of the surface.  It is 2 x the radius wide and high and its top
 * points along the mesh's up axis.  Hardness is not used.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_painter_set_brush_image (LrgMeshPainter *self,
                                       GrlImage       *image);

/**
 * lrg_mesh_painter_set_brush_spacing:
 * @self: an #LrgMeshPainter
 * @spacing: distance between dabs along a stroke, in radii (default 0.25)
 *
 * Sets how dense the dabs of a stroke are.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_painter_set_brush_spacing (LrgMeshPainter *self,
                                         gfloat          spacing);

/**
 * lrg_mesh_painter_get_brush_spacing:
 * @self: an #LrgMeshPainter
 *
 * Returns: the distance between dabs, in radii
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_mesh_painter_get_brush_spacing (LrgMeshPainter *self);

/**
 * lrg_mesh_painter_set_max_angle:
 * @self: an #LrgMeshPainter
 * @degrees: 0 .. 180 (default 90)
 *
 * Leaves out surface turned further than this from the surface under the
 * brush, or from the projector of an image: it keeps paint off the other
 * side of a thin part.  180 paints everything in reach.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_painter_set_max_angle (LrgMeshPainter *self,
                                     gfloat          degrees);

/**
 * lrg_mesh_painter_get_max_angle:
 * @self: an #LrgMeshPainter
 *
 * Returns: the angle in degrees
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_mesh_painter_get_max_angle (LrgMeshPainter *self);

/**
 * lrg_mesh_painter_set_erase:
 * @self: an #LrgMeshPainter
 * @erase: whether strokes remove paint from the layer
 *
 * Turns the brush into an eraser.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_painter_set_erase (LrgMeshPainter *self,
                                 gboolean        erase);

/**
 * lrg_mesh_painter_get_erase:
 * @self: an #LrgMeshPainter
 *
 * Returns: whether strokes erase
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_painter_get_erase (LrgMeshPainter *self);

/* ==========================================================================
 * Strokes
 * ========================================================================== */

/**
 * lrg_mesh_painter_begin_stroke:
 * @self: an #LrgMeshPainter
 *
 * Starts a stroke on the active layer.  Its first paint records the layer
 * for undo; one that never meets the mesh is no step.  A stroke
 * still running is ended first.
 *
 * Returns: %FALSE when the active layer is locked, moved or has another size
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_painter_begin_stroke (LrgMeshPainter *self);

/**
 * lrg_mesh_painter_stroke_to:
 * @self: an #LrgMeshPainter
 * @point: (array fixed-size=3): where to paint; moved to the nearest
 *   surface
 * @pressure: 0 .. 1, scales the opacity
 *
 * Continues the stroke: the first call makes one dab, later ones a row of
 * dabs along the surface from the last point.  The layer shows the result
 * at once.  Does nothing outside a stroke.
 *
 * Returns: whether any texel was in reach
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_painter_stroke_to (LrgMeshPainter *self,
                                     const gfloat   *point,
                                     gfloat          pressure);

/**
 * lrg_mesh_painter_stroke_ray:
 * @self: an #LrgMeshPainter
 * @origin: (array fixed-size=3): the eye
 * @direction: (array fixed-size=3): through the mouse pointer
 * @pressure: 0 .. 1, scales the opacity
 *
 * Continues the stroke where a ray meets the mesh.  When it misses, the
 * stroke is interrupted: the next hit starts afresh instead of drawing a
 * line across the gap.
 *
 * Returns: whether the ray hit and any texel was in reach
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_painter_stroke_ray (LrgMeshPainter *self,
                                      const gfloat   *origin,
                                      const gfloat   *direction,
                                      gfloat          pressure);

/**
 * lrg_mesh_painter_end_stroke:
 * @self: an #LrgMeshPainter
 *
 * Ends the stroke.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_painter_end_stroke (LrgMeshPainter *self);

/* ==========================================================================
 * Whole surfaces and images
 *
 * Each is one step of undo and respects the active layer's lock.
 * ========================================================================== */

/**
 * lrg_mesh_painter_fill:
 * @self: an #LrgMeshPainter
 * @submesh: the submesh to fill, or -1 for the whole mesh
 *
 * Paints the brush colour everywhere (or erases everywhere).
 *
 * Returns: %FALSE when the active layer cannot be painted
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_painter_fill (LrgMeshPainter *self,
                                gint            submesh);

/**
 * lrg_mesh_painter_paint_vertex_colors:
 * @self: an #LrgMeshPainter
 *
 * Paints the mesh's vertex colours into the active layer.
 *
 * Returns: %FALSE without vertex colours, or when the active layer cannot
 *   be painted
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_painter_paint_vertex_colors (LrgMeshPainter *self);

/**
 * lrg_mesh_painter_project_image:
 * @self: an #LrgMeshPainter
 * @image: the picture
 * @view_projection: (array fixed-size=16): projection x view of the camera
 *   the picture belongs to, column-major, clip z in -1 .. 1
 *   (lrg_math3d_perspective(), lrg_math3d_ortho())
 * @opacity: 0 .. 1
 * @through: whether to paint surface the camera cannot see as well
 *
 * Projects a picture onto the mesh like a slide: the picture fills the
 * camera's view.  Its alpha is kept.  Paint fades out over the last 15
 * degrees before lrg_mesh_painter_set_max_angle(), where a projection
 * would smear.
 *
 * Returns: %FALSE when the active layer cannot be painted or the matrix
 *   cannot be inverted
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_painter_project_image (LrgMeshPainter *self,
                                         GrlImage       *image,
                                         const gfloat   *view_projection,
                                         gfloat          opacity,
                                         gboolean        through);

/**
 * lrg_mesh_painter_project_decal:
 * @self: an #LrgMeshPainter
 * @image: the picture
 * @center: (array fixed-size=3): the middle of the decal
 * @normal: (array fixed-size=3): out of the surface, towards the viewer
 * @up: (array fixed-size=3): roughly to the top of the picture
 * @width: width in the units of the mesh
 * @height: height
 * @depth: how far before and behind @center surface is painted
 * @opacity: 0 .. 1
 *
 * Projects a picture straight onto the surface, as a sticker.
 *
 * Returns: %FALSE when the active layer cannot be painted or the
 *   placement has no size
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_painter_project_decal (LrgMeshPainter *self,
                                         GrlImage       *image,
                                         const gfloat   *center,
                                         const gfloat   *normal,
                                         const gfloat   *up,
                                         gfloat          width,
                                         gfloat          height,
                                         gfloat          depth,
                                         gfloat          opacity);

G_END_DECLS
