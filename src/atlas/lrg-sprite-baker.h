/* lrg-sprite-baker.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSpriteBaker: renders a 3D model and its animations from several
 * directions into pixel art frames, and those into an LrgSpriteSheet with
 * one animation per clip and direction.  One scale and one foot pivot for
 * every frame, a representative colour per pixel instead of an average,
 * light in bands, outlines, one palette for all frames.  Everything runs
 * on the CPU, without a window.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <gio/gio.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../animation/lrg-animation-clip.h"
#include "../animation/lrg-skeleton.h"
#include "../graphics/lrg-gltf-geometry.h"
#include "../graphics/lrg-material.h"
#include "../pixelart/lrg-palette.h"
#include "../pixelart/lrg-pixel-cleanup.h"
#include "../scene/lrg-mesh-data.h"
#include "../voxel/lrg-voxel-model.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-sprite-sheet.h"

G_BEGIN_DECLS

/**
 * LRG_SPRITE_BAKER_MAX_DIRECTIONS:
 *
 * The most directions a bake has (64).
 *
 * Since: 0.34
 */
#define LRG_SPRITE_BAKER_MAX_DIRECTIONS (64)

/**
 * LRG_SPRITE_BAKER_MAX_FRAME_SIZE:
 *
 * The largest width and height of one frame in pixels (1024).
 *
 * Since: 0.34
 */
#define LRG_SPRITE_BAKER_MAX_FRAME_SIZE (1024)

/**
 * LRG_SPRITE_BAKER_ERROR:
 *
 * Error domain of #LrgSpriteBaker.
 *
 * Since: 0.34
 */
#define LRG_SPRITE_BAKER_ERROR (lrg_sprite_baker_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_sprite_baker_error_quark (void);

/**
 * LrgSpriteBakerError:
 * @LRG_SPRITE_BAKER_ERROR_EMPTY: there is no source, or it has no triangles
 * @LRG_SPRITE_BAKER_ERROR_CLIP: the source does not have a clip that was asked for
 * @LRG_SPRITE_BAKER_ERROR_SIZE: the model does not fit the frame at the
 *   given pixels per unit, or the sheet would be too large
 * @LRG_SPRITE_BAKER_ERROR_PALETTE: a palette is malformed
 * @LRG_SPRITE_BAKER_ERROR_SOURCE: a model could not be read
 *
 * Errors of #LrgSpriteBaker.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_SPRITE_BAKER_ERROR_EMPTY,
	LRG_SPRITE_BAKER_ERROR_CLIP,
	LRG_SPRITE_BAKER_ERROR_SIZE,
	LRG_SPRITE_BAKER_ERROR_PALETTE,
	LRG_SPRITE_BAKER_ERROR_SOURCE
} LrgSpriteBakerError;

LRG_AVAILABLE_IN_ALL
GType lrg_sprite_baker_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SPRITE_BAKER_ERROR (lrg_sprite_baker_error_get_type ())

/**
 * LrgSpriteBakerView:
 * @LRG_SPRITE_BAKER_VIEW_SIDE: from the side, pitch 0 (platformers)
 * @LRG_SPRITE_BAKER_VIEW_THREE_QUARTER: pitch 40 degrees (role-playing games
 *   seen from above)
 * @LRG_SPRITE_BAKER_VIEW_ISOMETRIC: pitch 30 degrees, where a ground square
 *   becomes a 2:1 diamond.  Four directions run along the tile axes (45, 135,
 *   225 and 315 degrees)
 * @LRG_SPRITE_BAKER_VIEW_TOP_DOWN: straight down, pitch 90 degrees
 * @LRG_SPRITE_BAKER_VIEW_CUSTOM: the pitch of #LrgSpriteBaker:pitch
 *
 * How high the camera stands.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_SPRITE_BAKER_VIEW_SIDE,
	LRG_SPRITE_BAKER_VIEW_THREE_QUARTER,
	LRG_SPRITE_BAKER_VIEW_ISOMETRIC,
	LRG_SPRITE_BAKER_VIEW_TOP_DOWN,
	LRG_SPRITE_BAKER_VIEW_CUSTOM
} LrgSpriteBakerView;

LRG_AVAILABLE_IN_ALL
GType lrg_sprite_baker_view_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SPRITE_BAKER_VIEW (lrg_sprite_baker_view_get_type ())

/**
 * LrgSpriteBakerPoseFunc:
 * @clip: the clip's source name
 * @time: seconds into the clip
 * @user_data: the data given to lrg_sprite_baker_set_pose_func()
 *
 * Makes the model as it is at one moment.  Called on the thread of
 * lrg_sprite_baker_bake(), several times for each moment.  Poses that keep
 * their vertex count and order get pixel-locked motion.
 *
 * Returns: (transfer full) (nullable): the mesh, %NULL for nothing
 *
 * Since: 0.34
 */
typedef LrgMeshData * (*LrgSpriteBakerPoseFunc) (const gchar *clip,
                                                 gdouble      time,
                                                 gpointer     user_data);

#define LRG_TYPE_SPRITE_BAKER (lrg_sprite_baker_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSpriteBaker, lrg_sprite_baker, LRG, SPRITE_BAKER, GObject)

/**
 * lrg_sprite_baker_new:
 *
 * Creates a baker without a source: 64x64 frames, eight directions from the
 * three-quarter view, three light bands, an outer outline, 24 colours.
 * The options are properties.
 *
 * Returns: (transfer full): a new #LrgSpriteBaker
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSpriteBaker * lrg_sprite_baker_new (void);

/* ==========================================================================
 * Source: each call replaces the source set before
 * ========================================================================== */

/**
 * lrg_sprite_baker_set_model_file:
 * @self: an #LrgSpriteBaker
 * @path: (type filename): a .glb, .gltf, .obj, .vox, .qb or .rvoxel file
 * @error: return location for a #GError
 *
 * Takes the model of a file.  glTF files bring their materials, base colour
 * and emissive textures, skins, morph targets and animations.  OBJ files
 * bring their shape only: colour it with
 * lrg_sprite_baker_set_slot_material().
 *
 * Returns: %FALSE and an error when the file cannot be read; the source set
 *   before then stays
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sprite_baker_set_model_file (LrgSpriteBaker  *self,
                                          const gchar     *path,
                                          GError         **error);

/**
 * lrg_sprite_baker_set_gltf:
 * @self: an #LrgSpriteBaker
 * @geometry: a glTF file's geometry; the bake poses it
 *
 * Takes a loaded glTF file.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_baker_set_gltf (LrgSpriteBaker  *self,
                                LrgGltfGeometry *geometry);

/**
 * lrg_sprite_baker_set_model:
 * @self: an #LrgSpriteBaker
 * @model: a model whose meshes still have their data in CPU memory
 * @error: return location for a #GError
 *
 * Takes a model as it is now, without animations.  Its materials' colours
 * are used, and their textures when a graphics context exists.
 *
 * Returns: %FALSE and an error when @model has no CPU data
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sprite_baker_set_model (LrgSpriteBaker  *self,
                                     GrlModel        *model,
                                     GError         **error);

/**
 * lrg_sprite_baker_set_mesh_data:
 * @self: an #LrgSpriteBaker
 * @mesh: a mesh (copied)
 * @skeleton: (nullable): the skeleton its joints index
 *
 * Takes a mesh.  Vertex colours are the base colour; a three component
 * vertex layer called "emission" (linear) glows; material slots get their
 * look from lrg_sprite_baker_set_slot_material().  With a @skeleton the clips
 * added with lrg_sprite_baker_add_animation_clip() pose it (a copy of
 * the skeleton is used).
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_baker_set_mesh_data (LrgSpriteBaker    *self,
                                     const LrgMeshData *mesh,
                                     LrgSkeleton       *skeleton);

/**
 * lrg_sprite_baker_set_voxel_model:
 * @self: an #LrgSpriteBaker
 * @model: a voxel model
 * @skeleton: (nullable): a skeleton for its parts, such as that of
 *   lrg_voxel_rig_build_skeleton()
 *
 * Takes a voxel model with its palette, emissive entries included.  Without
 * a @skeleton its flipbook frames are the clip "frames".
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_baker_set_voxel_model (LrgSpriteBaker *self,
                                       LrgVoxelModel  *model,
                                       LrgSkeleton    *skeleton);

/**
 * lrg_sprite_baker_set_entity:
 * @self: an #LrgSpriteBaker
 * @entity: an entity, with or without a world
 *
 * Takes an entity and everything below it that is visible: mesh renderers
 * (meshes, model files, primitives), skinned models, voxel models and
 * grooms, with their materials.  Clips are looked up in the skinned models' files; the
 * other parts keep their place.  Positions are relative to @entity.
 *
 * The parts are read by this call, so later changes are not seen.
 *
 * Returns: the number of parts found
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_sprite_baker_set_entity (LrgSpriteBaker *self,
                                   LrgEntity3D    *entity);

/**
 * lrg_sprite_baker_set_pose_func:
 * @self: an #LrgSpriteBaker
 * @func: (scope notified) (closure user_data) (destroy destroy): makes the
 *   model at a moment
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Takes a model made by code: procedural animation, simulations.  Clips need
 * a frame count and a rate or duration, see lrg_sprite_baker_add_clip().
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_baker_set_pose_func (LrgSpriteBaker         *self,
                                     LrgSpriteBakerPoseFunc  func,
                                     gpointer                user_data,
                                     GDestroyNotify          destroy);

/**
 * lrg_sprite_baker_set_slot_material:
 * @self: an #LrgSpriteBaker
 * @slot: a material slot (glTF: material index)
 * @material: (nullable): its material, %NULL for the source's own
 *
 * Gives a slot another look: base colour, emission, alpha cutoff, albedo and
 * emission texture files, unlit shading.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_baker_set_slot_material (LrgSpriteBaker *self,
                                         guint           slot,
                                         LrgMaterial    *material);

/**
 * lrg_sprite_baker_set_slot_image:
 * @self: an #LrgSpriteBaker
 * @slot: a material slot
 * @image: (nullable): its base colour texture, first row at v = 0
 *
 * Gives a slot a texture from memory.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_baker_set_slot_image (LrgSpriteBaker *self,
                                      guint           slot,
                                      GrlImage       *image);

/**
 * lrg_sprite_baker_set_slot_priority:
 * @self: an #LrgSpriteBaker
 * @slot: a material slot
 * @priority: 1 by default
 *
 * How strongly a slot claims a pixel it shares with others.  Eyes, or any
 * detail smaller than a pixel, survive at small sizes with 2 to 8.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_baker_set_slot_priority (LrgSpriteBaker *self,
                                         guint           slot,
                                         gfloat          priority);

/* ==========================================================================
 * Clips and directions
 * ========================================================================== */

/**
 * lrg_sprite_baker_get_source_clips:
 * @self: an #LrgSpriteBaker
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of the clips
 *   the source has
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_sprite_baker_get_source_clips (LrgSpriteBaker *self);

/**
 * lrg_sprite_baker_add_clip:
 * @self: an #LrgSpriteBaker
 * @name: the name in the sheet
 * @source: (nullable): the source's clip; %NULL for @name
 * @n_frames: frames to take, 0 for the clip's length times @fps
 * @fps: frames per second of playback, 0 to spread @n_frames over the
 *   clip's length (10 when @n_frames is 0 too)
 * @loop: whether it repeats.  A repeating clip leaves out its last moment,
 *   which is the first one again
 *
 * Adds a clip.  The frames are spread evenly over the source's clip
 * whatever @fps is.  A clip of a pose function lasts @n_frames / @fps.
 * Without any clip a bake makes one animation called "pose" of the
 * model at rest.
 *
 * Returns: %FALSE when the name is taken
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sprite_baker_add_clip (LrgSpriteBaker *self,
                                    const gchar    *name,
                                    const gchar    *source,
                                    guint           n_frames,
                                    gfloat          fps,
                                    gboolean        loop);

/**
 * lrg_sprite_baker_add_animation_clip:
 * @self: an #LrgSpriteBaker
 * @name: (nullable): the name in the sheet, %NULL for the clip's
 * @clip: a clip for the source's skeleton
 * @n_frames: as in lrg_sprite_baker_add_clip()
 * @fps: as in lrg_sprite_baker_add_clip()
 *
 * Adds a clip for a source with a skeleton.  It repeats when its loop mode
 * says so.
 *
 * Returns: %FALSE when the name is taken
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sprite_baker_add_animation_clip (LrgSpriteBaker   *self,
                                              const gchar      *name,
                                              LrgAnimationClip *clip,
                                              guint             n_frames,
                                              gfloat            fps);

/**
 * lrg_sprite_baker_clear_clips:
 * @self: an #LrgSpriteBaker
 *
 * Removes every clip.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_baker_clear_clips (LrgSpriteBaker *self);

/**
 * lrg_sprite_baker_set_directions:
 * @self: an #LrgSpriteBaker
 * @n_directions: how many, 1 .. %LRG_SPRITE_BAKER_MAX_DIRECTIONS
 *
 * Divides the circle evenly.  Direction 0 faces the camera ("s", south, down
 * the screen); they continue counterclockwise seen from above: south-east,
 * east (right), north.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_baker_set_directions (LrgSpriteBaker *self,
                                      guint           n_directions);

/**
 * lrg_sprite_baker_set_direction_angles:
 * @self: an #LrgSpriteBaker
 * @degrees: (array length=n_angles): 0 south (to the camera), 90 east
 *   (right), 180 north, 270 west
 * @n_angles: how many, 1 .. %LRG_SPRITE_BAKER_MAX_DIRECTIONS
 *
 * Sets the directions one by one; { 90 } is the profile of a platformer.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_baker_set_direction_angles (LrgSpriteBaker *self,
                                            const gfloat   *degrees,
                                            guint           n_angles);

/**
 * lrg_sprite_baker_get_n_directions:
 * @self: an #LrgSpriteBaker
 *
 * Returns: the number of directions
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_sprite_baker_get_n_directions (LrgSpriteBaker *self);

/**
 * lrg_sprite_baker_get_direction_angle:
 * @self: an #LrgSpriteBaker
 * @direction: a direction
 *
 * Returns: its angle, 0 .. 360 degrees
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_sprite_baker_get_direction_angle (LrgSpriteBaker *self,
                                             guint           direction);

/**
 * lrg_sprite_baker_get_direction_name:
 * @self: an #LrgSpriteBaker
 * @direction: a direction
 *
 * The direction's part of an animation's name: one of the sixteen compass
 * points ("s", "se", "ese", ...), the angle in degrees for others ("040").
 *
 * Returns: (transfer full) (nullable): the name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_sprite_baker_get_direction_name (LrgSpriteBaker *self,
                                             guint           direction);

/* ==========================================================================
 * Look
 * ========================================================================== */

/**
 * lrg_sprite_baker_set_light_direction:
 * @self: an #LrgSpriteBaker
 * @x: to the right of the screen
 * @y: up the screen
 * @z: to the viewer
 *
 * Where the light comes from.  It stays with the screen, so a character is
 * lit the same way whichever way it turns.  (-0.5, 0.75, 0.6) at first.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_baker_set_light_direction (LrgSpriteBaker *self,
                                           gfloat          x,
                                           gfloat          y,
                                           gfloat          z);

/**
 * lrg_sprite_baker_set_pivot:
 * @self: an #LrgSpriteBaker
 * @x: X in model units
 * @y: Y
 * @z: Z
 *
 * The point the model turns around, which is on the same pixel in every
 * frame.  Until this is called it is the model's origin when that is
 * between its feet, otherwise the middle of its bounds on the ground.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_baker_set_pivot (LrgSpriteBaker *self,
                                 gfloat          x,
                                 gfloat          y,
                                 gfloat          z);

/**
 * lrg_sprite_baker_unset_pivot:
 * @self: an #LrgSpriteBaker
 *
 * Goes back to finding the pivot.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sprite_baker_unset_pivot (LrgSpriteBaker *self);

/**
 * lrg_sprite_baker_set_palette:
 * @self: an #LrgSpriteBaker
 * @palette: (nullable): the colours, at most 256 (copied), %NULL to go back
 *   to extracting #LrgSpriteBaker:palette-size of them
 * @error: return location for a #GError
 *
 * Restricts every frame to given colours.  See-through ones and the
 * transparent index are not used.
 *
 * Returns: %FALSE when @palette has no colour to use, or too many
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sprite_baker_set_palette (LrgSpriteBaker  *self,
                                       LrgPalette      *palette,
                                       GError         **error);

/* ==========================================================================
 * Baking and results
 * ========================================================================== */

/**
 * lrg_sprite_baker_bake:
 * @self: an #LrgSpriteBaker
 * @name: the sheet's name
 * @cancellable: (nullable): a #GCancellable
 * @error: return location for a #GError
 *
 * Renders every direction of every clip.  Frames are in the order clip,
 * direction, time; the animations are called "clip-direction" (with one
 * direction just "clip") and also exist as #LrgSpriteAnimation clips; each
 * region's pivot is the pivot's pixel.  The same input gives the same pixels
 * whatever the number of threads.
 *
 * The baker cannot be changed, nor bake again, from a "progress" handler or a
 * pose function; use @cancellable to stop.  A sheet has at most 8192x8192
 * pixels in all (%LRG_SPRITE_BAKER_ERROR_SIZE), which take about 4.5 GiB
 * of memory to bake.
 *
 * A texture that a material names but that cannot be read does not stop the
 * bake: the material keeps its plain colour, and does not glow when it is the
 * emissive texture.  lrg_sprite_baker_get_warnings() names it.
 *
 * Returns: (transfer full) (nullable): the sheet, %NULL on error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSpriteSheet * lrg_sprite_baker_bake (LrgSpriteBaker  *self,
                                        const gchar     *name,
                                        GCancellable    *cancellable,
                                        GError         **error);

/**
 * lrg_sprite_baker_get_animation_name:
 * @self: an #LrgSpriteBaker
 * @clip: clip index, in the order added
 * @direction: a direction
 *
 * Returns: (transfer full) (nullable): the name of the animation in the
 *   sheet
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_sprite_baker_get_animation_name (LrgSpriteBaker *self,
                                             guint           clip,
                                             guint           direction);

/**
 * lrg_sprite_baker_get_image:
 * @self: an #LrgSpriteBaker
 *
 * Returns: (transfer none) (nullable): the last bake's sheet image
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_sprite_baker_get_image (LrgSpriteBaker *self);

/**
 * lrg_sprite_baker_get_normal_image:
 * @self: an #LrgSpriteBaker
 *
 * Returns: (transfer none) (nullable): the last bake's normals, laid out as
 *   the colours: red to the right, green up, blue to the viewer.  %NULL
 *   unless #LrgSpriteBaker:normal-map was set
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_sprite_baker_get_normal_image (LrgSpriteBaker *self);

/**
 * lrg_sprite_baker_get_emissive_image:
 * @self: an #LrgSpriteBaker
 *
 * Returns: (transfer none) (nullable): the last bake's glowing pixels on
 *   transparency, laid out as the colours.  %NULL unless
 *   #LrgSpriteBaker:emissive-map was set
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_sprite_baker_get_emissive_image (LrgSpriteBaker *self);

/**
 * lrg_sprite_baker_get_palette:
 * @self: an #LrgSpriteBaker
 *
 * Returns: (transfer full) (nullable): the colours of the last bake, %NULL
 *   when it was not reduced to a palette
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPalette * lrg_sprite_baker_get_palette (LrgSpriteBaker *self);

/**
 * lrg_sprite_baker_get_layout:
 * @self: an #LrgSpriteBaker
 * @width: (out) (optional): a frame's width
 * @height: (out) (optional): a frame's height
 * @pivot_x: (out) (optional): the pivot, pixels from the frame's left edge
 * @pivot_y: (out) (optional): the pivot, pixels from the frame's top edge
 *
 * The frames of the last bake.
 *
 * Returns: their pixels per model unit, 0 before a bake
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_sprite_baker_get_layout (LrgSpriteBaker *self,
                                    gint           *width,
                                    gint           *height,
                                    gint           *pivot_x,
                                    gint           *pivot_y);

/**
 * lrg_sprite_baker_save:
 * @self: an #LrgSpriteBaker
 * @sheet: the sheet the last bake returned; its texture path is set
 * @png_path: (type filename) (nullable): where the image goes, %NULL to
 *   choose a name beside the sheet; the other images go next to it as
 *   "NAME-normal.png" and "NAME-emissive.png"
 * @sheet_path: (type filename) (nullable): where the sheet goes: ".rsprite"
 *   keeps the pivots, anything else is the YAML of
 *   lrg_sprite_sheet_save_to_file().  It names the image relative to its own
 *   folder.  Only one of the two paths may be %NULL
 * @error: return location for a #GError
 *
 * Writes the last bake.
 *
 * Without a @png_path "hero.rsprite" gets "hero.png", or "hero-sheet.png",
 * "hero-sheet-2.png" and so on when a file of that name (or of the names of
 * the other images) exists that is not the earlier output of the same sheet.
 * Saving again replaces that output.  lrg_sprite_baker_get_image_path() tells
 * the name.
 *
 * A given @png_path is written to even when the file exists, but never when
 * the model reads its colours from it, and the other images do not replace
 * files that a bake did not write: these are %G_IO_ERROR_EXISTS, with nothing
 * written.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sprite_baker_save (LrgSpriteBaker  *self,
                                LrgSpriteSheet  *sheet,
                                const gchar     *png_path,
                                const gchar     *sheet_path,
                                GError         **error);

/**
 * lrg_sprite_baker_get_image_path:
 * @self: an #LrgSpriteBaker
 *
 * Returns: (transfer none) (nullable) (type filename): where the last
 *   lrg_sprite_baker_save() put the image, %NULL before it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_sprite_baker_get_image_path (LrgSpriteBaker *self);

/**
 * lrg_sprite_baker_get_normal_image_path:
 * @self: an #LrgSpriteBaker
 *
 * Returns: (transfer none) (nullable) (type filename): where the last
 *   lrg_sprite_baker_save() put the normals, %NULL when there were none
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_sprite_baker_get_normal_image_path (LrgSpriteBaker *self);

/**
 * lrg_sprite_baker_get_emissive_image_path:
 * @self: an #LrgSpriteBaker
 *
 * Returns: (transfer none) (nullable) (type filename): where the last
 *   lrg_sprite_baker_save() put the glowing pixels, %NULL when there were
 *   none
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_sprite_baker_get_emissive_image_path (LrgSpriteBaker *self);

/**
 * lrg_sprite_baker_get_warnings:
 * @self: an #LrgSpriteBaker
 *
 * What the last lrg_sprite_baker_bake() had to do without, such as textures
 * that cannot be read.  They are logged too.
 *
 * Returns: (transfer none) (array zero-terminated=1): the messages, empty
 *   when all is well
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_sprite_baker_get_warnings (LrgSpriteBaker *self);

G_END_DECLS
