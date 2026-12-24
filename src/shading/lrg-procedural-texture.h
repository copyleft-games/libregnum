/* lrg-procedural-texture.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgProceduralTexture - a surface described by a graph of nodes and
 * evaluated on the CPU.
 *
 * The graph takes the position, normal, uv, named mesh layers, curvature
 * and a per-instance random number of a surface point through noise,
 * patterns, colour ramps and maths into one output node, and gives the
 * colour, roughness, metallic, height, normal and emission there.  The
 * same graph fills texture images, paints the vertex colours of an
 * #LrgMeshData, displaces it, or answers a path tracer point by point.
 *
 * It is the CPU sibling of #LrgShaderGraph: the document format is the
 * same (`version`, `name`, `nodes`, `links`), and every node the two
 * share has the same name, ports, defaults and meaning, including
 * colours in display space on `pbr_output`.  A graph that uses only
 * shared nodes loads into both.
 *
 * Detail is band-limited.  Every value carries how much it changes across
 * one pixel (or one mesh edge), starting from the footprint of the point,
 * and noise octaves, stripes, bricks, ramps and steps finer than that
 * fade to their average instead of aliasing.
 *
 * Everything is headless.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../graphics/lrg-material.h"
#include "../scene/lrg-mesh-data.h"

G_BEGIN_DECLS

/**
 * LRG_PROCEDURAL_TEXTURE_MAX_NODES:
 *
 * Most nodes one graph may hold.
 *
 * Since: 0.34
 */
#define LRG_PROCEDURAL_TEXTURE_MAX_NODES (256)

/**
 * LRG_PROCEDURAL_TEXTURE_MAX_STOPS:
 *
 * Most stops of one colour ramp.
 *
 * Since: 0.34
 */
#define LRG_PROCEDURAL_TEXTURE_MAX_STOPS (32)

/**
 * LRG_PROCEDURAL_POINT_MAX_LAYERS:
 *
 * Most named layers one #LrgProceduralPoint carries.
 *
 * Since: 0.34
 */
#define LRG_PROCEDURAL_POINT_MAX_LAYERS (8)

/**
 * LRG_PROCEDURAL_TEXTURE_ERROR:
 *
 * Error domain of #LrgProceduralTexture.
 *
 * Since: 0.34
 */
#define LRG_PROCEDURAL_TEXTURE_ERROR (lrg_procedural_texture_error_quark ())

/**
 * LrgProceduralTextureError:
 * @LRG_PROCEDURAL_TEXTURE_ERROR_PARSE: the document is malformed
 * @LRG_PROCEDURAL_TEXTURE_ERROR_IO: a file could not be read or written
 * @LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_NODE: a node id or node type does
 *   not exist
 * @LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_PORT: a port does not exist on its
 *   node
 * @LRG_PROCEDURAL_TEXTURE_ERROR_DUPLICATE_ID: a node id is already used
 * @LRG_PROCEDURAL_TEXTURE_ERROR_CYCLE: links form a cycle
 * @LRG_PROCEDURAL_TEXTURE_ERROR_TYPE_MISMATCH: a link or an input value
 *   has too few components for its port
 * @LRG_PROCEDURAL_TEXTURE_ERROR_MISSING_INPUT: a required input has no link
 *   or value
 * @LRG_PROCEDURAL_TEXTURE_ERROR_NO_OUTPUT: the graph has no output node
 * @LRG_PROCEDURAL_TEXTURE_ERROR_MULTIPLE_OUTPUTS: the graph has more than
 *   one output node
 * @LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM: a parameter is missing or
 *   has an invalid value
 * @LRG_PROCEDURAL_TEXTURE_ERROR_LIMIT: too many nodes, stops, layers or
 *   pixels
 *
 * Error codes of %LRG_PROCEDURAL_TEXTURE_ERROR.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PROCEDURAL_TEXTURE_ERROR_PARSE,
	LRG_PROCEDURAL_TEXTURE_ERROR_IO,
	LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_NODE,
	LRG_PROCEDURAL_TEXTURE_ERROR_UNKNOWN_PORT,
	LRG_PROCEDURAL_TEXTURE_ERROR_DUPLICATE_ID,
	LRG_PROCEDURAL_TEXTURE_ERROR_CYCLE,
	LRG_PROCEDURAL_TEXTURE_ERROR_TYPE_MISMATCH,
	LRG_PROCEDURAL_TEXTURE_ERROR_MISSING_INPUT,
	LRG_PROCEDURAL_TEXTURE_ERROR_NO_OUTPUT,
	LRG_PROCEDURAL_TEXTURE_ERROR_MULTIPLE_OUTPUTS,
	LRG_PROCEDURAL_TEXTURE_ERROR_INVALID_PARAM,
	LRG_PROCEDURAL_TEXTURE_ERROR_LIMIT
} LrgProceduralTextureError;

LRG_AVAILABLE_IN_ALL
GType lrg_procedural_texture_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PROCEDURAL_TEXTURE_ERROR (lrg_procedural_texture_error_get_type ())

/**
 * lrg_procedural_texture_error_quark:
 *
 * Returns: the error domain of #LrgProceduralTexture
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GQuark lrg_procedural_texture_error_quark (void);

/**
 * LrgProceduralChannel:
 * @LRG_PROCEDURAL_CHANNEL_COLOR: albedo and alpha, display encoded
 * @LRG_PROCEDURAL_CHANNEL_NORMAL: tangent-space normal, from the height and
 *   the output node's `normal`; red along +u, green along +v (down the
 *   image), as the engine's lit shader reads it
 * @LRG_PROCEDURAL_CHANNEL_ROUGHNESS: roughness, grey
 * @LRG_PROCEDURAL_CHANNEL_METALLIC: metallic, grey
 * @LRG_PROCEDURAL_CHANNEL_OCCLUSION: ambient occlusion, grey
 * @LRG_PROCEDURAL_CHANNEL_HEIGHT: height clamped to 0 .. 1, grey
 * @LRG_PROCEDURAL_CHANNEL_EMISSION: emitted colour, display encoded
 * @LRG_PROCEDURAL_CHANNEL_ORM: occlusion, roughness and metallic in red,
 *   green and blue, the packing of %LRG_MATERIAL_SLOT_ORM
 *
 * What an image of a procedural texture shows.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PROCEDURAL_CHANNEL_COLOR,
	LRG_PROCEDURAL_CHANNEL_NORMAL,
	LRG_PROCEDURAL_CHANNEL_ROUGHNESS,
	LRG_PROCEDURAL_CHANNEL_METALLIC,
	LRG_PROCEDURAL_CHANNEL_OCCLUSION,
	LRG_PROCEDURAL_CHANNEL_HEIGHT,
	LRG_PROCEDURAL_CHANNEL_EMISSION,
	LRG_PROCEDURAL_CHANNEL_ORM
} LrgProceduralChannel;

LRG_AVAILABLE_IN_ALL
GType lrg_procedural_channel_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PROCEDURAL_CHANNEL (lrg_procedural_channel_get_type ())

/**
 * LrgProceduralPreset:
 * @LRG_PROCEDURAL_PRESET_FELT: pressed wool felt: a matte, fibrous nap
 * @LRG_PROCEDURAL_PRESET_RIBBON: ribbed (grosgrain) ribbon, ribs along u
 * @LRG_PROCEDURAL_PRESET_BILL: keratin of a bill, beak, hoof or claw
 * @LRG_PROCEDURAL_PRESET_FEATHER: feather tint by the position along the
 *   barb (layer `barb`, 0 at the shaft and 1 at the edge, else |2u - 1|)
 *   and along the shaft (layer `shaft`, 0 at the root and 1 at the tip,
 *   else v), with a variation per instance
 * @LRG_PROCEDURAL_PRESET_SKIN: skin with pores, blotches and redness
 * @LRG_PROCEDURAL_PRESET_METAL: brushed metal, worn on convex edges
 * @LRG_PROCEDURAL_PRESET_STONE: speckled, cracked stone
 * @LRG_PROCEDURAL_PRESET_WOOD: wood cut from a trunk along Y
 *
 * The graphs that come with the engine.  Their parameters are listed by
 * lrg_procedural_texture_list_parameters().
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PROCEDURAL_PRESET_FELT,
	LRG_PROCEDURAL_PRESET_RIBBON,
	LRG_PROCEDURAL_PRESET_BILL,
	LRG_PROCEDURAL_PRESET_FEATHER,
	LRG_PROCEDURAL_PRESET_SKIN,
	LRG_PROCEDURAL_PRESET_METAL,
	LRG_PROCEDURAL_PRESET_STONE,
	LRG_PROCEDURAL_PRESET_WOOD
} LrgProceduralPreset;

LRG_AVAILABLE_IN_ALL
GType lrg_procedural_preset_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PROCEDURAL_PRESET (lrg_procedural_preset_get_type ())

/* ==========================================================================
 * LrgProceduralPoint
 * ========================================================================== */

/**
 * LrgProceduralLayerValue: (skip)
 * @name: the quark of the layer's name
 * @values: its values, missing components 0
 * @n_components: 1 to 4
 *
 * One named layer of an #LrgProceduralPoint.
 *
 * Since: 0.34
 */
typedef struct
{
	GQuark name;
	gfloat values[4];
	guint  n_components;
} LrgProceduralLayerValue;

typedef struct _LrgProceduralPoint LrgProceduralPoint;

/**
 * LrgProceduralPoint:
 * @position: the point, in the space the texture is attached to (usually
 *   object space, so the pattern moves with the object)
 * @normal: unit surface normal
 * @uv: texture coordinate
 * @color: linear vertex colour (white)
 * @view_dir: unit direction from the surface to the eye; all zero uses
 *   @normal
 * @curvature: signed mean curvature in 1 / length, positive where the
 *   surface is convex
 * @random: the instance's random number, 0 .. 1
 * @time: seconds, for the `time` node
 * @footprint: size of a pixel on the surface, in the units of @position;
 *   0 evaluates every detail
 * @uv_footprint: size of a pixel in uv
 * @dpdu: change of @position per unit of u, all zero when unknown; only
 *   lrg_procedural_texture_evaluate_normal() uses it, to follow height
 *   that depends on the uv
 * @dpdv: change of @position per unit of v
 * @n_layers: number of @layers in use
 * @layers: (skip): named layers, see lrg_procedural_point_set_layer()
 *
 * The surface point a texture is evaluated at.  Start from
 * lrg_procedural_point_init() and set what you know.
 *
 * Since: 0.34
 */
struct _LrgProceduralPoint
{
	gfloat position[3];
	gfloat normal[3];
	gfloat uv[2];
	gfloat color[4];
	gfloat view_dir[3];
	gfloat curvature;
	gfloat random;
	gfloat time;
	gfloat footprint;
	gfloat uv_footprint;
	gfloat dpdu[3];
	gfloat dpdv[3];
	guint  n_layers;
	/*< private >*/
	LrgProceduralLayerValue layers[LRG_PROCEDURAL_POINT_MAX_LAYERS];
};

#define LRG_TYPE_PROCEDURAL_POINT (lrg_procedural_point_get_type ())

/**
 * lrg_procedural_point_get_type:
 *
 * Returns: the #GType of #LrgProceduralPoint
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GType lrg_procedural_point_get_type (void) G_GNUC_CONST;

/**
 * lrg_procedural_point_init:
 * @self: (out caller-allocates): a point
 *
 * Sets @self to the origin with the normal +Y, a white colour, no layers
 * and no footprint.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_procedural_point_init (LrgProceduralPoint *self);

/**
 * lrg_procedural_point_new:
 *
 * Returns: (transfer full): a point set by lrg_procedural_point_init()
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgProceduralPoint * lrg_procedural_point_new (void);

/**
 * lrg_procedural_point_copy:
 * @self: an #LrgProceduralPoint
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgProceduralPoint * lrg_procedural_point_copy (const LrgProceduralPoint *self);

/**
 * lrg_procedural_point_free:
 * @self: (nullable): an #LrgProceduralPoint
 *
 * Frees a point made by lrg_procedural_point_new() or
 * lrg_procedural_point_copy().
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_procedural_point_free (LrgProceduralPoint *self);

/**
 * lrg_procedural_point_set_layer:
 * @self: an #LrgProceduralPoint
 * @name: layer name, as a `layer` node asks for it
 * @values: (array length=n_components): the values
 * @n_components: 1 to 4
 *
 * Gives the point a value for the named layer.
 *
 * Returns: %FALSE when the point already carries
 *   %LRG_PROCEDURAL_POINT_MAX_LAYERS other layers
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_point_set_layer (LrgProceduralPoint *self,
                                         const gchar        *name,
                                         const gfloat       *values,
                                         guint               n_components);

/**
 * lrg_procedural_point_set_from_mesh:
 * @self: (inout): an #LrgProceduralPoint
 * @mesh: a mesh
 * @triangle: a triangle of @mesh
 * @u: weight of the triangle's second vertex
 * @v: weight of the triangle's third vertex
 *
 * Fills the position, normal, uv, colour, uv directions and layers (up to
 * %LRG_PROCEDURAL_POINT_MAX_LAYERS, in the mesh's order) of a point of a
 * mesh, for example what a ray hit.  A one-component layer named
 * `curvature` or `random` also sets that member.  The other members keep
 * their values.
 *
 * Returns: %FALSE when @triangle does not exist or names a vertex the mesh
 *   does not have
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_point_set_from_mesh (LrgProceduralPoint *self,
                                             const LrgMeshData  *mesh,
                                             guint               triangle,
                                             gfloat              u,
                                             gfloat              v);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgProceduralPoint, lrg_procedural_point_free)

/* ==========================================================================
 * LrgProceduralSample
 * ========================================================================== */

typedef struct _LrgProceduralSample LrgProceduralSample;

/**
 * LrgProceduralSample:
 * @color: linear albedo and alpha (what #LrgMeshData stores and a path
 *   tracer multiplies with)
 * @emission: linear emitted colour
 * @normal: unit normal of the output node's `normal` input; the point's
 *   normal when nothing is linked.  It does not contain the height: see
 *   lrg_procedural_texture_evaluate_normal()
 * @roughness: 0 .. 1
 * @metallic: 0 .. 1
 * @occlusion: 0 .. 1
 * @height: height, usually 0 .. 1, not clamped
 * @alpha_clip: the alpha below which the surface is cut away
 *
 * What a procedural texture gives at one point.
 *
 * Since: 0.34
 */
struct _LrgProceduralSample
{
	gfloat color[4];
	gfloat emission[3];
	gfloat normal[3];
	gfloat roughness;
	gfloat metallic;
	gfloat occlusion;
	gfloat height;
	gfloat alpha_clip;
};

#define LRG_TYPE_PROCEDURAL_SAMPLE (lrg_procedural_sample_get_type ())

/**
 * lrg_procedural_sample_get_type:
 *
 * Returns: the #GType of #LrgProceduralSample
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GType lrg_procedural_sample_get_type (void) G_GNUC_CONST;

/**
 * lrg_procedural_sample_copy:
 * @self: an #LrgProceduralSample
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgProceduralSample * lrg_procedural_sample_copy (const LrgProceduralSample *self);

/**
 * lrg_procedural_sample_free:
 * @self: (nullable): an #LrgProceduralSample
 *
 * Frees a copy.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_procedural_sample_free (LrgProceduralSample *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgProceduralSample, lrg_procedural_sample_free)

/* ==========================================================================
 * LrgProceduralTexture
 * ========================================================================== */

#define LRG_TYPE_PROCEDURAL_TEXTURE (lrg_procedural_texture_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgProceduralTexture, lrg_procedural_texture, LRG, PROCEDURAL_TEXTURE, GObject)

/* --- node library -------------------------------------------------------- */

/**
 * lrg_procedural_texture_list_node_types:
 *
 * Returns: (transfer full) (array zero-terminated=1): every node type
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GStrv lrg_procedural_texture_list_node_types (void);

/**
 * lrg_procedural_texture_node_type_get_inputs:
 * @type: a node type
 *
 * Returns: (transfer full) (nullable) (array zero-terminated=1): the names
 *   of its inputs, or %NULL for an unknown type
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GStrv lrg_procedural_texture_node_type_get_inputs (const gchar *type);

/**
 * lrg_procedural_texture_node_type_get_outputs:
 * @type: a node type
 *
 * Returns: (transfer full) (nullable) (array zero-terminated=1): the names
 *   of its outputs, or %NULL for an unknown type
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GStrv lrg_procedural_texture_node_type_get_outputs (const gchar *type);

/**
 * lrg_procedural_texture_node_type_get_params:
 * @type: a node type
 *
 * Returns: (transfer full) (nullable) (array zero-terminated=1): the names
 *   of its parameters, or %NULL for an unknown type
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GStrv lrg_procedural_texture_node_type_get_params (const gchar *type);

/* --- construction and format --------------------------------------------- */

/**
 * lrg_procedural_texture_new:
 *
 * Returns: (transfer full): an empty graph
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgProceduralTexture * lrg_procedural_texture_new (void);

/**
 * lrg_procedural_texture_new_preset:
 * @preset: a built-in graph
 *
 * Returns: (transfer full): a new copy of the graph, free to change
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgProceduralTexture * lrg_procedural_texture_new_preset (LrgProceduralPreset preset);

/**
 * lrg_procedural_texture_new_from_file:
 * @path: a YAML file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the graph, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgProceduralTexture * lrg_procedural_texture_new_from_file (const gchar  *path,
                                                             GError      **error);

/**
 * lrg_procedural_texture_new_from_data:
 * @data: YAML text
 * @length: length of @data, or -1 when nul-terminated
 * @error: return location for a #GError
 *
 * Reads the format of lrg_shader_graph_new_from_data().  Beyond it, an
 * entry of `inputs:` may name its source instead of a value
 * (`t: grain.out`) or be a `"#rrggbb"` colour, and a `ramp` node has a
 * `stops` parameter.  Broken structure is an error here; cycles and type
 * mismatches are reported by lrg_procedural_texture_prepare().
 *
 * Returns: (transfer full) (nullable): the graph, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgProceduralTexture * lrg_procedural_texture_new_from_data (const gchar  *data,
                                                             gssize        length,
                                                             GError      **error);

/**
 * lrg_procedural_texture_to_data:
 * @self: an #LrgProceduralTexture
 *
 * Returns: (transfer full): the YAML text of the graph and its settings
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_procedural_texture_to_data (LrgProceduralTexture *self);

/**
 * lrg_procedural_texture_save_to_file:
 * @self: an #LrgProceduralTexture
 * @path: the file to write
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_save_to_file (LrgProceduralTexture  *self,
                                              const gchar           *path,
                                              GError               **error);

/* --- settings ------------------------------------------------------------ */

/**
 * lrg_procedural_texture_get_name:
 * @self: an #LrgProceduralTexture
 *
 * Returns: (transfer none): the name ("untitled" by default)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_procedural_texture_get_name (LrgProceduralTexture *self);

/**
 * lrg_procedural_texture_set_name:
 * @self: an #LrgProceduralTexture
 * @name: the name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_procedural_texture_set_name (LrgProceduralTexture *self,
                                      const gchar          *name);

/**
 * lrg_procedural_texture_get_seed:
 * @self: an #LrgProceduralTexture
 *
 * Returns: the seed mixed into every node's own seed (0)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_procedural_texture_get_seed (LrgProceduralTexture *self);

/**
 * lrg_procedural_texture_set_seed:
 * @self: an #LrgProceduralTexture
 * @seed: any number; another seed gives another piece of the same material
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_procedural_texture_set_seed (LrgProceduralTexture *self,
                                      guint                 seed);

/**
 * lrg_procedural_texture_get_height_scale:
 * @self: an #LrgProceduralTexture
 *
 * Returns: the distance a height of 1 stands for (0.01)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_procedural_texture_get_height_scale (LrgProceduralTexture *self);

/**
 * lrg_procedural_texture_set_height_scale:
 * @self: an #LrgProceduralTexture
 * @height_scale: distance, in the units of positions, of a height of 1;
 *   used for normals and displacement
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_procedural_texture_set_height_scale (LrgProceduralTexture *self,
                                              gfloat                height_scale);

/**
 * lrg_procedural_texture_get_plane_size:
 * @self: an #LrgProceduralTexture
 *
 * Returns: the edge length of the square an image covers (1)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_procedural_texture_get_plane_size (LrgProceduralTexture *self);

/**
 * lrg_procedural_texture_set_plane_size:
 * @self: an #LrgProceduralTexture
 * @plane_size: edge length, in the units of positions, of the square an
 *   image covers.  Images show the plane z = 0 seen from +Z: u runs along
 *   +X and v (down the image) along -Y
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_procedural_texture_set_plane_size (LrgProceduralTexture *self,
                                            gfloat                plane_size);

/**
 * lrg_procedural_texture_get_tileable:
 * @self: an #LrgProceduralTexture
 *
 * Returns: whether images repeat without a seam (%FALSE)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_get_tileable (LrgProceduralTexture *self);

/**
 * lrg_procedural_texture_set_tileable:
 * @self: an #LrgProceduralTexture
 * @tileable: whether opposite edges of an image must meet
 *
 * A tileable image dissolves its first quarter in u and v into the piece
 * of the pattern that lies past the opposite edge.  Patterns that repeat
 * by themselves (bricks, stripes and weaves with whole counts) are not
 * changed by it.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_procedural_texture_set_tileable (LrgProceduralTexture *self,
                                          gboolean              tileable);

/**
 * lrg_procedural_texture_get_samples:
 * @self: an #LrgProceduralTexture
 *
 * Returns: the samples per pixel along each axis of an image (1)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_procedural_texture_get_samples (LrgProceduralTexture *self);

/**
 * lrg_procedural_texture_set_samples:
 * @self: an #LrgProceduralTexture
 * @samples: 1 to 8; the footprint already filters most detail, so 1 or 2
 *   is enough
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_procedural_texture_set_samples (LrgProceduralTexture *self,
                                         guint                 samples);

/* --- graph --------------------------------------------------------------- */

/**
 * lrg_procedural_texture_add_node:
 * @self: an #LrgProceduralTexture
 * @type: a node type
 * @id: (nullable): a unique id (letters, digits and `_`, not starting with
 *   a digit), or %NULL for `<type><n>`
 * @error: return location for a #GError
 *
 * Returns: (transfer none) (nullable): the id of the node, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_procedural_texture_add_node (LrgProceduralTexture  *self,
                                               const gchar           *type,
                                               const gchar           *id,
                                               GError               **error);

/**
 * lrg_procedural_texture_remove_node:
 * @self: an #LrgProceduralTexture
 * @id: a node id
 *
 * Removes a node and its links.
 *
 * Returns: %FALSE when there is no such node
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_remove_node (LrgProceduralTexture *self,
                                             const gchar          *id);

/**
 * lrg_procedural_texture_get_node_ids:
 * @self: an #LrgProceduralTexture
 *
 * Returns: (transfer full) (array zero-terminated=1): the node ids, in the
 *   order they were added
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GStrv lrg_procedural_texture_get_node_ids (LrgProceduralTexture *self);

/**
 * lrg_procedural_texture_get_node_type:
 * @self: an #LrgProceduralTexture
 * @id: a node id
 *
 * Returns: (transfer none) (nullable): the type of the node, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_procedural_texture_get_node_type (LrgProceduralTexture *self,
                                                    const gchar          *id);

/**
 * lrg_procedural_texture_connect:
 * @self: an #LrgProceduralTexture
 * @from_node: the source node
 * @from_port: an output of @from_node
 * @to_node: the target node
 * @to_port: an input of @to_node
 * @error: return location for a #GError
 *
 * Links an output to an input, replacing the link the input had.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_connect (LrgProceduralTexture  *self,
                                         const gchar           *from_node,
                                         const gchar           *from_port,
                                         const gchar           *to_node,
                                         const gchar           *to_port,
                                         GError               **error);

/**
 * lrg_procedural_texture_disconnect:
 * @self: an #LrgProceduralTexture
 * @to_node: a node
 * @to_port: an input of @to_node
 *
 * Returns: %TRUE when a link was removed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_disconnect (LrgProceduralTexture *self,
                                            const gchar          *to_node,
                                            const gchar          *to_port);

/**
 * lrg_procedural_texture_set_input_value:
 * @self: an #LrgProceduralTexture
 * @id: a node id
 * @port: an input of the node
 * @values: (nullable) (array length=n_values): the value while nothing is
 *   linked
 * @n_values: 1 to 4, or 0 for the default of the node type; one number
 *   fills every component
 *
 * Returns: %FALSE when the node or the port does not exist
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_set_input_value (LrgProceduralTexture *self,
                                                 const gchar          *id,
                                                 const gchar          *port,
                                                 const gfloat         *values,
                                                 guint                 n_values);

/**
 * lrg_procedural_texture_set_node_param:
 * @self: an #LrgProceduralTexture
 * @id: a node id
 * @key: a text parameter of the node, such as `name` or `mode`
 * @value: (nullable): the text, or %NULL for the default
 *
 * Returns: %FALSE when the node has no such text parameter, or @value is
 *   not one of its choices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_set_node_param (LrgProceduralTexture *self,
                                                const gchar          *id,
                                                const gchar          *key,
                                                const gchar          *value);

/**
 * lrg_procedural_texture_set_node_values:
 * @self: an #LrgProceduralTexture
 * @id: a node id
 * @key: a numeric parameter of the node, such as `seed` or `octaves`
 * @values: (nullable) (array length=n_values): the numbers
 * @n_values: 1 to 4, or 0 for the default
 *
 * Returns: %FALSE when the node has no such numeric parameter
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_set_node_values (LrgProceduralTexture *self,
                                                 const gchar          *id,
                                                 const gchar          *key,
                                                 const gfloat         *values,
                                                 guint                 n_values);

/**
 * lrg_procedural_texture_set_ramp:
 * @self: an #LrgProceduralTexture
 * @id: a `ramp` node
 * @positions: (array length=n_stops): where the stops are, in any order
 * @colors: (array): 4 floats (display-space RGBA) per stop
 * @n_stops: 1 to %LRG_PROCEDURAL_TEXTURE_MAX_STOPS
 *
 * Replaces the stops of a colour ramp.
 *
 * Returns: %FALSE when @id is no ramp or @n_stops is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_set_ramp (LrgProceduralTexture *self,
                                          const gchar          *id,
                                          const gfloat         *positions,
                                          const gfloat         *colors,
                                          guint                 n_stops);

/**
 * lrg_procedural_texture_list_parameters:
 * @self: an #LrgProceduralTexture
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of the
 *   graph's `parameter` nodes, each once
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GStrv lrg_procedural_texture_list_parameters (LrgProceduralTexture *self);

/**
 * lrg_procedural_texture_get_parameter:
 * @self: an #LrgProceduralTexture
 * @name: name of a parameter
 * @out_values: (out caller-allocates) (array fixed-size=4): its value,
 *   unused components 0
 *
 * Returns: the number of components, 0 for an unknown name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_procedural_texture_get_parameter (LrgProceduralTexture *self,
                                            const gchar          *name,
                                            gfloat               *out_values);

/**
 * lrg_procedural_texture_set_parameter:
 * @self: an #LrgProceduralTexture
 * @name: name of a parameter
 * @values: (array length=n_values): the value; colours in display space
 * @n_values: the component count of the parameter's type; `color` also
 *   takes 3, with an alpha of 1
 *
 * Changes a value the graph exposes by name.
 *
 * Returns: %FALSE for an unknown name or a wrong count
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_set_parameter (LrgProceduralTexture *self,
                                               const gchar          *name,
                                               const gfloat         *values,
                                               guint                 n_values);

/* --- evaluation ---------------------------------------------------------- */

/**
 * lrg_procedural_texture_prepare:
 * @self: an #LrgProceduralTexture
 * @error: return location for a #GError
 *
 * Checks the graph and compiles it.  Evaluation does this when needed;
 * call it to learn about mistakes early.  A graph may be evaluated from
 * any number of threads at once while nobody changes it.
 *
 * Returns: %FALSE when the graph has an error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_prepare (LrgProceduralTexture  *self,
                                         GError               **error);

/**
 * lrg_procedural_texture_uses_curvature:
 * @self: an #LrgProceduralTexture
 *
 * Returns: whether the output depends on the curvature of the point, so a
 *   caller can skip computing it (%FALSE for a graph with an error)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_uses_curvature (LrgProceduralTexture *self);

/**
 * lrg_procedural_texture_uses_height:
 * @self: an #LrgProceduralTexture
 *
 * Returns: whether the output node's `height` is linked
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_uses_height (LrgProceduralTexture *self);

/**
 * lrg_procedural_texture_list_layers:
 * @self: an #LrgProceduralTexture
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of the mesh
 *   layers the graph reads, each once
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GStrv lrg_procedural_texture_list_layers (LrgProceduralTexture *self);

/**
 * lrg_procedural_texture_evaluate:
 * @self: an #LrgProceduralTexture
 * @point: where
 * @out_sample: (out caller-allocates): the surface there
 * @error: return location for a #GError
 *
 * Returns: %FALSE when the graph has an error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_evaluate (LrgProceduralTexture      *self,
                                          const LrgProceduralPoint  *point,
                                          LrgProceduralSample       *out_sample,
                                          GError                   **error);

/**
 * lrg_procedural_texture_evaluate_normal:
 * @self: an #LrgProceduralTexture
 * @point: where
 * @out_normal: (out caller-allocates) (array fixed-size=3): the unit normal
 * @error: return location for a #GError
 *
 * The output's normal tilted by the slope of the height (bump mapping
 * without a texture).  Costs three evaluations of the height.
 *
 * Returns: %FALSE when the graph has an error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_evaluate_normal (LrgProceduralTexture      *self,
                                                 const LrgProceduralPoint  *point,
                                                 gfloat                    *out_normal,
                                                 GError                   **error);

/* --- images and meshes --------------------------------------------------- */

/**
 * lrg_procedural_texture_render_image:
 * @self: an #LrgProceduralTexture
 * @channel: what to show
 * @width: width in pixels
 * @height: height in pixels
 * @error: return location for a #GError
 *
 * Renders the square of lrg_procedural_texture_set_plane_size() as a
 * texture whose uv run from 0 to 1.
 *
 * Returns: (transfer full) (nullable): an RGBA8 image, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_procedural_texture_render_image (LrgProceduralTexture  *self,
                                                LrgProceduralChannel   channel,
                                                guint                  width,
                                                guint                  height,
                                                GError               **error);

/**
 * lrg_procedural_texture_save_material:
 * @self: an #LrgProceduralTexture
 * @directory: an existing directory
 * @width: width of the maps in pixels
 * @height: height of the maps in pixels
 * @error: return location for a #GError
 *
 * Writes `<name>-albedo.png`, `<name>-normal.png` (when the graph has a
 * height or a normal), `<name>-orm.png` and `<name>-emission.png` (when
 * something glows) into @directory and gives a material that refers to
 * them by path.  The graph is evaluated once for all of them.
 *
 * The `blend` and `cull` parameters of the output node become the
 * material's, and a constant `alpha_clip` its alpha cutoff (a cutout
 * material, unless `blend` says otherwise).  An `unlit_output` gives an
 * unlit material with its colour in the albedo map and no other maps.
 *
 * Returns: (transfer full) (nullable): the material, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMaterial * lrg_procedural_texture_save_material (LrgProceduralTexture  *self,
                                                    const gchar           *directory,
                                                    guint                  width,
                                                    guint                  height,
                                                    GError               **error);

/**
 * lrg_procedural_texture_apply_to_mesh:
 * @self: an #LrgProceduralTexture
 * @mesh: the mesh to colour
 * @random: the instance's random number, 0 .. 1; a mesh layer named
 *   `random` wins over it
 * @surface_layers: whether to also write the one-component layers
 *   `roughness`, `metallic`, `occlusion` and `height`
 * @error: return location for a #GError
 *
 * Evaluates the texture at every vertex and replaces the linear vertex
 * colours.  The mean length of a vertex's edges is its footprint, so
 * detail the mesh cannot carry is averaged.  A layer named `curvature` is
 * used when the mesh has one; otherwise the curvature is computed when the
 * graph needs it.
 *
 * Returns: %FALSE when the graph has an error or a triangle of @mesh names a
 *   vertex it does not have; @mesh is then unchanged
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_apply_to_mesh (LrgProceduralTexture  *self,
                                               LrgMeshData           *mesh,
                                               gfloat                 random,
                                               gboolean               surface_layers,
                                               GError               **error);

/**
 * lrg_procedural_texture_render_mesh_image:
 * @self: an #LrgProceduralTexture
 * @mesh: a mesh whose uvs give every place a texel of its own
 *   (#LrgUvUnwrap's, or a profile's); uvs outside 0 .. 1 are left out
 * @channel: what to show
 * @width: width in pixels
 * @height: height in pixels
 * @padding: how many texels around the uv charts repeat their edge
 * @error: return location for a #GError
 *
 * Bakes the texture as the surface of @mesh shows it into an image for
 * its uvs: more detail than lrg_procedural_texture_apply_to_mesh() has
 * vertices for, and for renderers and files that take textures.  Each
 * texel is evaluated once, with its size on the surface as the footprint.
 * %LRG_PROCEDURAL_CHANNEL_NORMAL is relative to the mesh's normals.
 *
 * Returns: (transfer full) (nullable): an RGBA8 image, transparent outside
 *   the charts and their padding, or %NULL when the graph has an error, the
 *   mesh no uvs or a triangle a vertex that does not exist
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_procedural_texture_render_mesh_image (LrgProceduralTexture  *self,
                                                     const LrgMeshData     *mesh,
                                                     LrgProceduralChannel   channel,
                                                     guint                  width,
                                                     guint                  height,
                                                     guint                  padding,
                                                     GError               **error);

/**
 * lrg_procedural_texture_displace_mesh:
 * @self: an #LrgProceduralTexture
 * @mesh: the mesh to displace
 * @random: the instance's random number, 0 .. 1
 * @midlevel: the height that does not move the surface
 * @error: return location for a #GError
 *
 * Moves every vertex along its normal by (height - @midlevel) times
 * lrg_procedural_texture_set_height_scale().  Vertices at the same place
 * (uv seams, hard edges) move together, along the mean of their triangles'
 * normals, so the surface does not open.
 * Compute the normals again afterwards.
 *
 * Returns: %FALSE on an error; @mesh is then unchanged
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_displace_mesh (LrgProceduralTexture  *self,
                                               LrgMeshData           *mesh,
                                               gfloat                 random,
                                               gfloat                 midlevel,
                                               GError               **error);

/**
 * lrg_procedural_texture_compute_curvature:
 * @mesh: a mesh
 * @layer: (nullable): name of the layer to write, or %NULL for `curvature`
 *
 * Writes the signed mean curvature of every vertex (1 / length, positive
 * on convex edges) into a one-component layer.  Vertices at the same place
 * share one value.
 *
 * Returns: %FALSE when the mesh has no triangles, or one that names a vertex
 *   it does not have
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procedural_texture_compute_curvature (LrgMeshData *mesh,
                                                   const gchar *layer);

G_END_DECLS
