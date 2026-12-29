/* lrg-groom-coat.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroomCoat - hair, fur and feathers grown on a skin: strands that can
 * follow the skin's movement and be turned into meshes, card textures,
 * instances and materials.  A coat never changes after it was made.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../substance/lrg-coat-water.h"
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../graphics/lrg-material.h"
#include "../scene/lrg-mesh-data.h"
#include "../shading/lrg-procedural-texture.h"
#include "lrg-feather.h"
#include "lrg-groom-layer.h"
#include "lrg-instance-set.h"

G_BEGIN_DECLS

#define LRG_TYPE_GROOM_COAT (lrg_groom_coat_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroomCoat, lrg_groom_coat, LRG, GROOM_COAT, GObject)

/**
 * lrg_groom_coat_get_n_layers:
 * @self: an #LrgGroomCoat
 *
 * Returns: the number of layers that grew (the groom's enabled ones)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_groom_coat_get_n_layers (LrgGroomCoat *self);

/**
 * lrg_groom_coat_get_layer_name:
 * @self: an #LrgGroomCoat
 * @layer: a layer of the coat
 *
 * Returns: (transfer none) (nullable): its name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_groom_coat_get_layer_name (LrgGroomCoat *self,
                                             guint         layer);

/**
 * lrg_groom_coat_get_layer_kind:
 * @self: an #LrgGroomCoat
 * @layer: a layer of the coat
 *
 * Returns: what the layer is made of
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroomKind lrg_groom_coat_get_layer_kind (LrgGroomCoat *self,
                                            guint         layer);

/**
 * lrg_groom_coat_get_n_strands:
 * @self: an #LrgGroomCoat
 * @layer: a layer of the coat
 *
 * Returns: how many hairs or feathers the layer has
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_groom_coat_get_n_strands (LrgGroomCoat *self,
                                    guint         layer);

/**
 * lrg_groom_coat_get_strand:
 * @self: an #LrgGroomCoat
 * @layer: a layer of the coat
 * @strand: a strand of the layer
 * @n_floats: (out) (optional): 3 per point
 *
 * Gets the line of a hair, or of a feather's shaft, from its (sunken) root
 * to its tip.  The first n strands of an even coat are evenly spread for
 * every n.
 *
 * Returns: (array length=n_floats) (transfer none) (nullable): the points
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_groom_coat_get_strand (LrgGroomCoat *self,
                                          guint         layer,
                                          guint         strand,
                                          gsize        *n_floats);

/**
 * lrg_groom_coat_set_layer_texture:
 * @self: an #LrgGroomCoat
 * @layer: a layer of the coat
 * @texture: (nullable): what colours its strands, %NULL for the colours of
 *   the groom
 *
 * Colours the meshes, instances and feather cards built from now on (an
 * #LrgGroomComponent builds them when it first draws the coat).  Beside
 * the usual values of a mesh the graph reads three layers: `shaft`, 0 at
 * the root and 1 at the tip; `barb`, 0 at a feather's shaft and 1 at the
 * edge of its vane (0 on hair); and `random`, one number per strand (per
 * variant on instances and cards).  The colour the strand would have had
 * is the vertex colour.  %LRG_PROCEDURAL_PRESET_FEATHER is made for this.
 * The texture is not copied and must not change while meshes are built.
 * Cards of hair keep the groom's colours.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_coat_set_layer_texture (LrgGroomCoat         *self,
                                       guint                 layer,
                                       LrgProceduralTexture *texture);

/**
 * lrg_groom_coat_get_layer_texture:
 * @self: an #LrgGroomCoat
 * @layer: a layer of the coat
 *
 * Returns: (transfer none) (nullable): what colours the layer's strands
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgProceduralTexture * lrg_groom_coat_get_layer_texture (LrgGroomCoat *self,
                                                         guint         layer);

/**
 * lrg_groom_coat_pose:
 * @self: an #LrgGroomCoat
 * @skin: the skin the coat grew on in another pose: the same vertices and
 *   triangles, moved
 * @error: (nullable): return location for a #GError
 *
 * Moves every strand with the skin at its root.
 *
 * Returns: (transfer full) (nullable): the posed coat, or %NULL when the
 *   skin does not match
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroomCoat * lrg_groom_coat_pose (LrgGroomCoat       *self,
                                    const LrgMeshData  *skin,
                                    GError            **error);

/**
 * lrg_groom_coat_to_mesh:
 * @self: an #LrgGroomCoat
 * @detail: how finely
 *
 * Builds the coat's mesh: a submesh and a material slot per layer, named
 * after it, with positions, normals, uv, tangents (along the strand) and
 * linear colours.
 *
 * uv2 holds how the vertex moves in wind: its bend (length times the
 * square of the way to the tip) and the strand's phase; see
 * lrg_groom_sway_mesh().  When the skin has joints and weights, every
 * strand gets those of its root and is skinned with the body.
 *
 * %LRG_GROOM_DETAIL_CARD needs the texture of lrg_groom_coat_bake_texture()
 * on each layer's slot.
 *
 * A layer of more than 134 million vertices, or one with which the mesh
 * would get that many, is left out with a warning.
 *
 * Returns: (transfer full): the mesh
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_groom_coat_to_mesh (LrgGroomCoat   *self,
                                      LrgGroomDetail  detail);

/**
 * lrg_groom_coat_layer_to_mesh:
 * @self: an #LrgGroomCoat
 * @layer: a layer of the coat
 * @detail: how finely
 *
 * Builds the mesh of one layer (one submesh, slot 0).  It is empty, with a
 * warning, when the layer takes more than 134 million vertices.
 *
 * Returns: (transfer full) (nullable): the mesh
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_groom_coat_layer_to_mesh (LrgGroomCoat   *self,
                                            guint           layer,
                                            LrgGroomDetail  detail);

/**
 * lrg_groom_coat_layer_to_wet_mesh:
 * @self: an #LrgGroomCoat
 * @layer: a layer of the coat
 * @detail: how finely
 * @water: where it is wet; its surface is the skin the coat grew on
 *
 * lrg_groom_coat_layer_to_mesh() as water makes it look: hairs gathered into locks,
 * lying down, darker.  The alpha of the colours is 1 where it is dry and 0.6 where it
 * shines most, for the shader of #LrgGroomComponent.
 *
 * Returns: (transfer full) (nullable): the mesh
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_groom_coat_layer_to_wet_mesh (LrgGroomCoat   *self,
                                                guint           layer,
                                                LrgGroomDetail  detail,
                                                LrgCoatWater   *water);

/**
 * lrg_groom_coat_layer_to_instances:
 * @self: an #LrgGroomCoat
 * @layer: a feather layer of the coat
 * @detail: how finely the feathers are modelled
 *
 * Gives a feather layer as placed copies of its few different feathers:
 * far smaller than the mesh, for renderers and path tracers that take
 * instances.  Instances are rigid, so a feather is laid along its spine
 * but does not bend with the body; that takes the mesh.  With
 * %LRG_GROOM_DETAIL_CARD the prototypes' uvs fit the layer's texture.
 *
 * Returns: (transfer full) (nullable): the instances, %NULL for a layer of
 *   hair or fur (every strand of those is different)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgInstanceSet * lrg_groom_coat_layer_to_instances (LrgGroomCoat   *self,
                                                    guint           layer,
                                                    LrgGroomDetail  detail);

/**
 * lrg_groom_coat_bake_texture:
 * @self: an #LrgGroomCoat
 * @layer: a layer of the coat
 * @width: pixels from root to tip (16 .. 4096, clamped)
 * @row_height: pixels across one feather or lock (8 .. 1024, clamped, and
 *   4096 for all rows together); the image has a row of them for each
 *   variant
 *
 * Draws the RGBA texture of a layer's cards, from its full feathers or
 * from locks of its hair.  Works without a window.
 *
 * Returns: (transfer full) (nullable): the image
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_groom_coat_bake_texture (LrgGroomCoat *self,
                                        guint         layer,
                                        guint         width,
                                        guint         row_height);

/**
 * lrg_groom_coat_create_material:
 * @self: an #LrgGroomCoat
 * @layer: a layer of the coat
 * @detail: the detail the material is for
 *
 * Makes a material for the layer's slot: two-sided, with the layer's
 * roughness.  For %LRG_GROOM_DETAIL_CARD it is cut out by the baked
 * texture, which needs an open window; without one the material is made
 * without it.
 *
 * Returns: (transfer full) (nullable): the material
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMaterial * lrg_groom_coat_create_material (LrgGroomCoat   *self,
                                              guint           layer,
                                              LrgGroomDetail  detail);

/**
 * lrg_groom_coat_tint_skin:
 * @self: an #LrgGroomCoat
 * @skin: the skin the coat grew on (or a pose of it)
 *
 * Paints the vertex colours of @skin like the roots of what grows there,
 * a little darker, so gaps between strands show a coat and not bare skin.
 *
 * Returns: %FALSE when @skin has another number of vertices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_groom_coat_tint_skin (LrgGroomCoat *self,
                                   LrgMeshData  *skin);

/**
 * LRG_GROOM_STRAP_SLOT:
 *
 * Triangles of what is worn in the material slot of this name press no hair: the strap of a
 * helmet.
 *
 * Since: 0.45
 */
#define LRG_GROOM_STRAP_SLOT "strap"

/**
 * lrg_groom_coat_new_under:
 * @self: an #LrgGroomCoat of a head
 * @worn: a hat, a helmet or a band, where it sits on that head
 * @middle: (array fixed-size=3): the middle of the skull
 * @tucks: keep what would come out below, as a hood does
 *
 * Presses hair under what is worn.  It lies on the head as it was combed, comes out below the
 * rim and through holes, and falls from there; hair that begins below the rim goes round it.
 * Strands keep their length.  Its material slot %LRG_GROOM_STRAP_SLOT presses nothing.  An #LrgHeadwear does this for a person by itself.
 *
 * Returns: (transfer full): a new coat of the same strands
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgGroomCoat * lrg_groom_coat_new_under (LrgGroomCoat      *self,
                                         const LrgMeshData *worn,
                                         const gfloat      *middle,
                                         gboolean           tucks);

/**
 * lrg_groom_sway_mesh:
 * @mesh: a mesh made from a coat, its positions are written
 * @rest: (nullable): the same mesh at rest, %NULL to move @mesh from where
 *   it is
 * @wind: (array fixed-size=3): wind in the mesh's space; a length of 1
 *   moves a tip sideways by 0.7 of its strand's length
 * @gusts: how unsteady it is, 0 .. 1
 * @time: seconds
 *
 * Bends a coat's mesh in the wind on the CPU, for offline frames and
 * renderers without the shader of #LrgGroomComponent, which uses the same
 * formula.  Normals are left as they are.
 *
 * Returns: %FALSE when the meshes differ or have no uv2
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_groom_sway_mesh (LrgMeshData       *mesh,
                              const LrgMeshData *rest,
                              const gfloat      *wind,
                              gfloat             gusts,
                              gfloat             time);

G_END_DECLS
