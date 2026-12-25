/* lrg-voxel-renderer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelRenderer - draws an #LrgVoxelWorld: one set of GPU meshes per
 * chunk, re-meshed when the world reports changes (or fed meshes made
 * elsewhere, e.g. by the streamer's workers), frustum and distance
 * culled, opaque first and transparent chunks back to front, with any
 * shader (an #LrgLightSet's for lighting, fog and shadows) and the
 * registry's texture atlas.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-types.h"
#include "lrg-voxel-world.h"
#include "lrg-voxel-mesher.h"
#include "lrg-voxel-wetness.h"
#include "lrg-voxel-mesh-data.h"
#include "lrg-voxel-grid.h"

G_BEGIN_DECLS

#define LRG_TYPE_VOXEL_RENDERER (lrg_voxel_renderer_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelRenderer, lrg_voxel_renderer, LRG, VOXEL_RENDERER, GObject)

/**
 * LrgVoxelRendererStats:
 * @chunks: chunks with a mesh
 * @vertices: vertices over every chunk mesh
 * @triangles: triangles over every chunk mesh
 * @gpu_meshes: GPU mesh parts uploaded
 * @pending: chunks waiting to be meshed by lrg_voxel_renderer_update()
 * @drawn: chunk meshes drawn by the last draw
 * @culled: chunks culled by the last draw
 * @meshed_last_update: chunks meshed by the last update
 *
 * Renderer statistics (lrg_voxel_renderer_get_stats()).
 *
 * Since: 0.15
 */
typedef struct
{
	guint   chunks;
	guint64 vertices;
	guint64 triangles;
	guint   gpu_meshes;
	guint   pending;
	guint   drawn;
	guint   culled;
	guint   meshed_last_update;
} LrgVoxelRendererStats;

/**
 * lrg_voxel_renderer_new:
 * @world: the #LrgVoxelWorld to draw (referenced)
 *
 * Creates a renderer with a mesher over the world's registry, automatic
 * meshing of changed chunks (8 per update), no view-distance limit and
 * raylib's default shader. It follows the world: unloaded chunks lose
 * their meshes, changed chunks are queued.
 *
 * Returns: (transfer full): a new #LrgVoxelRenderer
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelRenderer *
lrg_voxel_renderer_new (LrgVoxelWorld *world);

/**
 * lrg_voxel_renderer_get_world:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: (transfer none): the world
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorld *
lrg_voxel_renderer_get_world (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_get_mesher:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: (transfer none): the mesher automatic meshing uses (change its
 *   settings, then lrg_voxel_renderer_remesh_all())
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelMesher *
lrg_voxel_renderer_get_mesher (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_set_auto_mesh:
 * @self: an #LrgVoxelRenderer
 * @auto_mesh: whether lrg_voxel_renderer_update() takes the world's dirty
 *   chunks and meshes them
 *
 * Turn it off when something else meshes (the streamer does, on worker
 * threads) and hands meshes over with lrg_voxel_renderer_set_chunk_mesh().
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_set_auto_mesh (LrgVoxelRenderer *self,
                                  gboolean          auto_mesh);

/**
 * lrg_voxel_renderer_get_auto_mesh:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: whether automatic meshing is on
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_renderer_get_auto_mesh (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_set_mesh_budget:
 * @self: an #LrgVoxelRenderer
 * @chunks: the most chunks one update meshes (at least 1)
 *
 * Bounds the work of one update; the nearest pending chunks go first.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_set_mesh_budget (LrgVoxelRenderer *self,
                                    guint             chunks);

/**
 * lrg_voxel_renderer_get_mesh_budget:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: the per-update meshing budget
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_renderer_get_mesh_budget (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_set_mesh_workers:
 * @self: an #LrgVoxelRenderer
 * @workers: threads that mesh chunks; 0 meshes inside update (the default)
 *
 * With workers, an update no longer meshes on the calling thread: it
 * copies each pending chunk and its 26 neighbours into a private snapshot
 * (ids, states, light, density), hands it to a thread pool that meshes it
 * with a copy of the registry and the renderer's mesher settings, and
 * installs finished meshes at the next updates, nearest chunks first.
 * The calling thread then only copies chunks and uploads meshes, so a
 * burst of new chunks no longer stalls the frame. At most two chunks per
 * worker are in flight; the mesh budget bounds how many results one
 * update installs.
 *
 * A chunk edited while its mesh is on its way is meshed again and the
 * older result is dropped; an unloaded chunk's result is dropped. Meshes
 * are identical to the synchronous ones. Changing the count waits for
 * the running jobs and queues their chunks again.
 *
 * Since: 0.21
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_set_mesh_workers (LrgVoxelRenderer *self,
                                     guint             workers);

/**
 * lrg_voxel_renderer_get_mesh_workers:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: the mesh worker count (0: synchronous)
 *
 * Since: 0.21
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_renderer_get_mesh_workers (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_set_occlusion_culling:
 * @self: an #LrgVoxelRenderer
 * @culling: skip chunks the eye cannot see through open cells
 *
 * Visibility culling for caves and terrain: when a chunk is meshed the
 * renderer also records which of its six faces see each other through
 * cells that are not opaque (opaque blocks are the ones that hide a
 * neighbour's face). Each draw then walks from the eye's chunk outwards,
 * never back towards the eye, leaving a chunk only through a face that the
 * face it came in by can see, within the frustum and the view distance.
 * Chunks the walk does not reach are not drawn: the caves under a
 * mountain, the inside of a hill seen from outside. The test is
 * conservative (chunks not meshed yet and unloaded ones count as open),
 * so it hides nothing that could be seen. Shadow casters are not culled
 * (the sun sees other chunks than the eye). Turning it on with no mesh
 * workers re-meshes everything to learn the connectivity; with workers it
 * is learnt as chunks are meshed. Off by default.
 *
 * Since: 0.22
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_set_occlusion_culling (LrgVoxelRenderer *self,
                                          gboolean          culling);

/**
 * LRG_VOXEL_RENDERER_MAX_LOD:
 *
 * The most level-of-detail levels of lrg_voxel_renderer_set_lod() (each
 * halves the resolution).
 *
 * Since: 0.22.1
 */
#define LRG_VOXEL_RENDERER_MAX_LOD (3)

/**
 * lrg_voxel_renderer_set_lod:
 * @self: an #LrgVoxelRenderer
 * @levels: level-of-detail levels (0 = off, at most
 *   %LRG_VOXEL_RENDERER_MAX_LOD)
 * @ring: chunks per ring: chunks horizontally farther than @ring chunks
 *   from the eye's chunk use level 1, farther than 2 @ring level 2, ...
 *
 * Far chunks are meshed downsampled: at level n, 2^n voxels per side
 * become one (the most common block wins), so a level-1 chunk has about a
 * quarter of the faces. Downsampled meshes come from the chunk alone with
 * closed borders (rings never show holes, at the price of a few faces
 * between levels) and carry no light, block states or smooth surfaces;
 * at a distance they are not missed. When the eye moves to another chunk
 * the chunks whose level changed are meshed again. Works with mesh
 * workers and without, as #LrgVoxelStreamer's level of detail does for a
 * streamed world. Off by default.
 *
 * Since: 0.22.1
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_set_lod (LrgVoxelRenderer *self,
                            guint             levels,
                            guint             ring);

/**
 * lrg_voxel_renderer_get_lod:
 * @self: an #LrgVoxelRenderer
 * @out_levels: (out) (optional): the levels
 * @out_ring: (out) (optional): chunks per ring
 *
 * Since: 0.22.1
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_get_lod (LrgVoxelRenderer *self,
                            guint            *out_levels,
                            guint            *out_ring);

/**
 * lrg_voxel_renderer_get_chunk_lod:
 * @self: an #LrgVoxelRenderer
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 *
 * Returns: the level of detail of a chunk's installed meshes (0 without
 *   meshes)
 *
 * Since: 0.22.1
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_renderer_get_chunk_lod (LrgVoxelRenderer *self,
                                  gint              cx,
                                  gint              cy,
                                  gint              cz);

/**
 * lrg_voxel_renderer_get_drawn_triangles:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: the triangles the last lrg_voxel_renderer_draw() submitted
 *   (opaque and transparent; shadow casters are not counted)
 *
 * Since: 0.22
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_voxel_renderer_get_drawn_triangles (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_get_occlusion_culling:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: whether visibility culling is on
 *
 * Since: 0.22
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_renderer_get_occlusion_culling (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_is_chunk_visible:
 * @self: an #LrgVoxelRenderer
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 *
 * Whether the last colour pass's visibility walk reached a chunk (always
 * %TRUE with culling off or before the first draw). Games can skip their
 * own drawing (entities, effects) in chunks the eye cannot see.
 *
 * Returns: whether the chunk may be visible
 *
 * Since: 0.22
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_renderer_is_chunk_visible (LrgVoxelRenderer *self,
                                     gint              cx,
                                     gint              cy,
                                     gint              cz);

/**
 * lrg_voxel_renderer_is_meshing_idle:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: %TRUE when no chunk waits to be meshed, is being meshed or
 *   has a mesh waiting to be installed, and the world has no dirty chunk
 *
 * Since: 0.21
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_renderer_is_meshing_idle (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_set_view_distance:
 * @self: an #LrgVoxelRenderer
 * @distance: the farthest chunk distance drawn in world units, or 0 for
 *   no limit
 *
 * Chunks whose box is farther from the eye are not drawn.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_set_view_distance (LrgVoxelRenderer *self,
                                      gfloat            distance);

/**
 * lrg_voxel_renderer_get_view_distance:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: the view distance (0 = unlimited)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_voxel_renderer_get_view_distance (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_set_origin:
 * @self: an #LrgVoxelRenderer
 * @x: render origin X in world units
 * @y: render origin Y
 * @z: render origin Z
 *
 * Sets the world position that maps to (0, 0, 0) in render space, for
 * camera-relative rendering far from the world origin. Each chunk is
 * drawn with the translation (chunk corner - origin), computed in double
 * and only then rounded to float, so vertices stay precise wherever the
 * camera is; culling, the view distance and transparent sorting use
 * the same shifted boxes.
 *
 * The caller places its 3D camera (position and target) at
 * (camera - origin) and gives everything else drawn in the same 3D mode
 * (lights, shadow cascades, other models) in render space too. Move the
 * origin to the camera every frame, or only when the camera has
 * wandered some distance from it; the default (0, 0, 0) is plain
 * world-space drawing.
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_set_origin (LrgVoxelRenderer *self,
                               gdouble           x,
                               gdouble           y,
                               gdouble           z);

/**
 * lrg_voxel_renderer_get_origin:
 * @self: an #LrgVoxelRenderer
 * @out_x: (out) (optional): render origin X
 * @out_y: (out) (optional): render origin Y
 * @out_z: (out) (optional): render origin Z
 *
 * Gets the render origin set by lrg_voxel_renderer_set_origin().
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_get_origin (LrgVoxelRenderer *self,
                               gdouble          *out_x,
                               gdouble          *out_y,
                               gdouble          *out_z);

/**
 * lrg_voxel_renderer_get_chunk_offset:
 * @self: an #LrgVoxelRenderer
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 * @out_offset: (out caller-allocates) (array fixed-size=3): the
 *   translation in render space
 *
 * The translation of chunk (@cx, @cy, @cz)'s model matrix: its corner in
 * world units minus the render origin, computed in double and rounded to
 * float once. The chunk need not be loaded. Headless (no GPU work).
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_get_chunk_offset (LrgVoxelRenderer *self,
                                     gint              cx,
                                     gint              cy,
                                     gint              cz,
                                     gfloat           *out_offset);

/**
 * lrg_voxel_renderer_set_texture_array:
 * @self: an #LrgVoxelRenderer
 * @texture_array: whether chunks draw from a texture array
 *
 * Texture-array mode cuts the block registry's atlas into the layers of
 * a `GL_TEXTURE_2D_ARRAY` (one per tile, plus a white one for untextured
 * faces) and meshes with lrg_voxel_mesher_set_texture_array(), so
 * textured faces greedy-merge with repeating UVs: far fewer vertices
 * than one quad per textured block face.
 *
 * The array is bound to texture unit %LRG_LIGHT_SET_ALBEDO_ARRAY_UNIT as
 * the `sampler2DArray albedoArray`, and the layer rides
 * `vertexTexCoord2.x`. With no shader set the renderer uses a built-in
 * unlit one; lrg_light_set_get_shader() samples the array while the
 * renderer sets its `albedoArrayOn` uniform. A custom shader must do the
 * same (see the light set's library). When this GL has no texture arrays
 * (or the atlas does not fit) the renderer warns once and keeps the
 * atlas; lrg_voxel_renderer_get_texture_array() then returns %FALSE.
 *
 * Changing the mode re-meshes every chunk. Off by default.
 *
 * Since: 0.20
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_set_texture_array (LrgVoxelRenderer *self,
                                      gboolean          texture_array);

/**
 * lrg_voxel_renderer_get_texture_array:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: whether texture-array mode is on and usable
 *
 * Since: 0.20
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_renderer_get_texture_array (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_set_alpha_cutoff:
 * @self: an #LrgVoxelRenderer
 * @cutoff: 0 .. 1: in the opaque pass, texels less opaque than this are
 *   discarded (0 keeps every one)
 *
 * Cutout blocks (leaves, plants, grates) draw in the opaque pass and
 * write depth: without the discard their clear texels hide whatever is
 * drawn after them behind (a far hillside showed the sky's colour
 * through a plant). The renderer sets the shader's `alphaCutoff` uniform
 * to this for the opaque pass and to 0 after it, so the transparent pass
 * and other draws with the same shader blend as before. The built-in
 * array shader and lrg_light_set_get_shader() have the uniform; a custom
 * shader should too. Default 0.5.
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_set_alpha_cutoff (LrgVoxelRenderer *self,
                                     gfloat            cutoff);

/**
 * lrg_voxel_renderer_get_alpha_cutoff:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: the opaque pass's alpha cutoff
 *
 * Since: 0.30
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_voxel_renderer_get_alpha_cutoff (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_set_animation_time:
 * @self: an #LrgVoxelRenderer
 * @seconds: the animation clock, or NAN (any value that is not finite)
 *   to follow the window's clock again
 *
 * The clock scrolling textures run on (0.27): in texture-array mode a
 * flowing fluid's surface moves the way the fluid runs, a still one
 * drifts, and a falling column pours down (see
 * lrg_voxel_mesh_data_add_vertex_scrolled()). By default it is the
 * window's clock (GetTime()); a game passes its own to stop the water
 * when it pauses, or a constant to freeze it. The built-in array shader
 * and the light set's lit shader read it (`lrgScrollTime`, wrapped every
 * 256 seconds without a visible seam); in atlas mode nothing scrolls.
 *
 * Since: 0.27
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_set_animation_time (LrgVoxelRenderer *self,
                                       gdouble           seconds);

/**
 * lrg_voxel_renderer_get_animation_time:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: the scroll clock in seconds (the window's when none was set)
 *
 * Since: 0.27
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_voxel_renderer_get_animation_time (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_collect_fluid_emitters:
 * @self: an #LrgVoxelRenderer
 * @x: voxel-space X of the centre
 * @y: voxel-space Y of the centre
 * @z: voxel-space Z of the centre
 * @radius: how far from the centre (in voxels) an emitter may be
 *
 * Gathers the fluid emitters (lrg_voxel_mesh_data_get_fluid_emitters())
 * of the full-detail chunk meshes the renderer holds, within @radius of
 * the centre, moved into voxel space. Chunks drawn at a lower level of
 * detail have none. #LrgVoxelFluidFx reads them a few times a second.
 *
 * Returns: (transfer full) (element-type LrgVoxelFluidEmitter): the
 *   emitters, in no set order
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
GArray *
lrg_voxel_renderer_collect_fluid_emitters (LrgVoxelRenderer *self,
                                           gdouble           x,
                                           gdouble           y,
                                           gdouble           z,
                                           gdouble           radius);

/**
 * lrg_voxel_renderer_set_shader:
 * @self: an #LrgVoxelRenderer
 * @shader: (nullable): the shader every chunk draws with; %NULL for
 *   raylib's default (unlit vertex colours)
 *
 * Pass lrg_light_set_get_shader() for lit drawing (sun, point and spot
 * lights, fog, shadows); call lrg_light_set_apply() each frame as usual.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_set_shader (LrgVoxelRenderer *self,
                               GrlShader        *shader);

/**
 * lrg_voxel_renderer_get_shader:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: (transfer none) (nullable): the shader
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
GrlShader *
lrg_voxel_renderer_get_shader (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_update:
 * @self: an #LrgVoxelRenderer
 * @eye_x: camera X in world space (meshing priority)
 * @eye_y: camera Y
 * @eye_z: camera Z
 *
 * Takes the world's dirty chunks (with automatic meshing on) and meshes
 * up to the budget, nearest to the eye first. Call once a frame on the
 * world's thread. Headless (no GPU work). The eye is in world space
 * (not render space); far from the origin prefer
 * lrg_voxel_renderer_update_d(), which this wraps.
 *
 * Returns: the number of chunks meshed
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_renderer_update (LrgVoxelRenderer *self,
                           gfloat            eye_x,
                           gfloat            eye_y,
                           gfloat            eye_z);

/**
 * lrg_voxel_renderer_update_d:
 * @self: an #LrgVoxelRenderer
 * @eye_x: camera X in world space (meshing priority)
 * @eye_y: camera Y
 * @eye_z: camera Z
 *
 * lrg_voxel_renderer_update() with a double-precision eye. The eye is in
 * world space, not render space.
 *
 * Returns: the number of chunks meshed
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_renderer_update_d (LrgVoxelRenderer *self,
                             gdouble           eye_x,
                             gdouble           eye_y,
                             gdouble           eye_z);

/**
 * lrg_voxel_renderer_remesh_all:
 * @self: an #LrgVoxelRenderer
 *
 * Queues every loaded chunk for meshing (after mesher or registry
 * changes).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_remesh_all (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_set_chunk_mesh:
 * @self: an #LrgVoxelRenderer
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 * @opaque: (nullable): opaque mesh in chunk-local voxel units
 * @transparent: (nullable): transparent mesh
 *
 * Installs a chunk's meshes made elsewhere (both referenced, uploaded on
 * the next draw). Two empty or %NULL meshes remove the chunk's meshes.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_set_chunk_mesh (LrgVoxelRenderer *self,
                                   gint              cx,
                                   gint              cy,
                                   gint              cz,
                                   LrgVoxelMeshData *opaque,
                                   LrgVoxelMeshData *transparent);

/**
 * lrg_voxel_renderer_get_chunk_mesh:
 * @self: an #LrgVoxelRenderer
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 * @out_opaque: (out) (transfer none) (optional) (nullable): opaque mesh
 * @out_transparent: (out) (transfer none) (optional) (nullable):
 *   transparent mesh
 *
 * Returns: %TRUE when the chunk has meshes
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_renderer_get_chunk_mesh (LrgVoxelRenderer  *self,
                                   gint               cx,
                                   gint               cy,
                                   gint               cz,
                                   LrgVoxelMeshData **out_opaque,
                                   LrgVoxelMeshData **out_transparent);

/**
 * lrg_voxel_renderer_draw:
 * @self: an #LrgVoxelRenderer
 *
 * Draws the opaque pass then the transparent pass. Must be called inside
 * a 3D mode (the view and projection are read from it for culling and
 * sorting). Uploads meshes that changed. Draws nothing without a
 * graphics context.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_draw (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_draw_opaque:
 * @self: an #LrgVoxelRenderer
 *
 * Draws only opaque and cutout geometry (and the smooth surface).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_draw_opaque (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_draw_transparent:
 * @self: an #LrgVoxelRenderer
 *
 * Draws transparent and liquid geometry, chunks back to front, with
 * alpha blending and depth writes off.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_draw_transparent (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_draw_grid:
 * @self: an #LrgVoxelRenderer
 * @grid: a moving voxel grid over the same registry
 * @transparent: %FALSE for its opaque faces (draw them with the world's
 *   opaque pass), %TRUE for its transparent ones (after the world's
 *   transparent pass)
 *
 * Draws a grid at its pose with the world's material, shader and
 * texture array, inside the caller's 3D mode. The grid is meshed with
 * the renderer's mesher when its serial changed since it was last drawn
 * (on this thread: grids are small) and its GPU meshes are kept on the
 * grid.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_draw_grid (LrgVoxelRenderer *self,
                              LrgVoxelGrid     *grid,
                              gboolean          transparent);

/**
 * lrg_voxel_renderer_draw_casters:
 * @self: an #LrgVoxelRenderer
 * @shader: (nullable): the shader to draw with (a shadow pass's caster
 *   shader); %NULL keeps the renderer's
 *
 * Draws the opaque geometry with another shader, culled by the current
 * 3D mode's frustum (a shadow cascade's): call it between
 * lrg_shadow_renderer_begin_pass() and end_pass(). Chunks are placed
 * relative to the render origin (lrg_voxel_renderer_set_origin()), so
 * the cascade's light camera must be in render space too. Visibility
 * culling does not apply here; with shadow sky culling on
 * (lrg_voxel_renderer_set_shadow_sky_culling()), chunks no sky light
 * reaches are skipped (counted as culled in the statistics).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_draw_casters (LrgVoxelRenderer *self,
                                 GrlShader        *shader);

/**
 * lrg_voxel_renderer_set_shadow_sky_culling:
 * @self: an #LrgVoxelRenderer
 * @enabled: whether lrg_voxel_renderer_draw_casters() skips chunks no
 *   sky light reaches
 *
 * Deep underground chunks cannot cast a shadow onto anything sunlit, yet
 * a shadow pass draws them once per cascade. With this on,
 * lrg_voxel_renderer_draw_casters() skips every chunk for which
 * lrg_voxel_renderer_is_chunk_sky_dark() is %TRUE. Off by default.
 *
 * The sky light of each chunk is read from the world's light channel
 * (an #LrgVoxelLighting writes it) whenever the renderer meshes the
 * chunk; relighting marks chunks dirty, so the knowledge follows light
 * changes. Turning it on needs no remeshing: every mesh pass records it.
 *
 * Since: 0.23
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_set_shadow_sky_culling (LrgVoxelRenderer *self,
                                           gboolean          enabled);

/**
 * lrg_voxel_renderer_get_shadow_sky_culling:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: whether shadow casters are culled by sky light
 *
 * Since: 0.23
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_renderer_get_shadow_sky_culling (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_is_chunk_sky_dark:
 * @self: an #LrgVoxelRenderer
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 *
 * Whether no sky light reaches near a chunk, the test shadow sky
 * culling skips casters by (whether or not it is on): the chunk and its
 * six face neighbours were all meshed with light data in which no cell
 * has sky light. A chunk that is not loaded, not meshed yet or has no
 * light data counts as lit, so a solid chunk at a cliff face (its side
 * neighbour holds sunlit air) still casts. A world in which no chunk
 * has sky light at all (no lighting attached, not computed yet, or no
 * sun) reports no chunk as dark.
 *
 * Returns: %TRUE when the chunk would be skipped as a shadow caster
 *
 * Since: 0.23
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_renderer_is_chunk_sky_dark (LrgVoxelRenderer *self,
                                      gint              cx,
                                      gint              cy,
                                      gint              cz);

/**
 * lrg_voxel_renderer_release_gpu:
 * @self: an #LrgVoxelRenderer
 *
 * Frees every GPU mesh and the atlas texture, keeping the CPU meshes
 * (call before closing the window if the renderer outlives it).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_release_gpu (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_get_stats:
 * @self: an #LrgVoxelRenderer
 * @out_stats: (out caller-allocates): the statistics
 *
 * Fills renderer statistics.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_get_stats (LrgVoxelRenderer      *self,
                              LrgVoxelRendererStats *out_stats);

/**
 * LrgVoxelRendererMeshFunc:
 * @mesh: (type GrlMesh): one uploaded part of a chunk's mesh, in the
 *   chunk's own voxel units (place it with @matrix)
 * @transparent: whether it is the chunk's transparent pass
 * @matrix: (array fixed-size=16): the chunk's model matrix (column-major:
 *   the voxel size as scale, the chunk's corner minus the render origin
 *   as translation)
 * @lo: (array fixed-size=3): the chunk's box minimum in render space
 *   (world space while the render origin is 0)
 * @hi: (array fixed-size=3): the chunk's box maximum in render space
 * @user_data: data given to lrg_voxel_renderer_foreach_mesh()
 *
 * Called for each GPU mesh part.
 *
 * Since: 0.15
 */
typedef void (*LrgVoxelRendererMeshFunc) (gpointer      mesh,
                                          gboolean      transparent,
                                          const gfloat *matrix,
                                          const gfloat *lo,
                                          const gfloat *hi,
                                          gpointer      user_data);

/**
 * lrg_voxel_renderer_foreach_mesh:
 * @self: an #LrgVoxelRenderer
 * @func: (scope call) (closure user_data): called per mesh part
 * @user_data: data for @func
 *
 * Hands every chunk's GPU mesh parts (uploading changed chunks first) to
 * another renderer, in chunk key order: #LrgVoxelWorldComponent submits
 * them as world3d render items this way. Without a graphics context
 * nothing is uploaded and nothing is called.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_foreach_mesh (LrgVoxelRenderer         *self,
                                 LrgVoxelRendererMeshFunc  func,
                                 gpointer                  user_data);

/**
 * lrg_voxel_renderer_set_glow:
 * @self: an #LrgVoxelRenderer
 * @glow: how bright blocks that emit light are drawn, 0 (default: like any
 *   other) .. 64; 2 to 4 suits a picture that goes through #LrgBloom
 *
 * Blocks that emit light in their state (lamps that are on, lava, a burning
 * furnace) shine: @glow times the colour of the bright parts of their
 * pictures is added to their light, in linear light, so they come out
 * brighter than white in a float target.  Weaker emitters shine less.
 *
 * Needs the texture array (lrg_voxel_renderer_set_texture_array()) and the
 * light set's shader.  The first value above 0 meshes the world again.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_set_glow (LrgVoxelRenderer *self,
                             gfloat            glow);

/**
 * lrg_voxel_renderer_get_glow:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: how bright blocks that emit light are drawn, 0 for off
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_voxel_renderer_get_glow (LrgVoxelRenderer *self);

/**
 * lrg_voxel_renderer_set_wetness:
 * @self: an #LrgVoxelRenderer
 * @wetness: (nullable): the rain on the world's surfaces, or %NULL (default)
 *
 * Draws opaque blocks wet, with puddles, as @wetness says.  Needs the
 * texture array, the light set's shader and a driver with 29 texture units
 * for a fragment shader; without one of them the world stays dry.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_renderer_set_wetness (LrgVoxelRenderer *self,
                                LrgVoxelWetness  *wetness);

/**
 * lrg_voxel_renderer_get_wetness:
 * @self: an #LrgVoxelRenderer
 *
 * Returns: (transfer none) (nullable): the rain on the world's surfaces
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWetness *
lrg_voxel_renderer_get_wetness (LrgVoxelRenderer *self);

G_END_DECLS
