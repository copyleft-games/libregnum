/* lrg-ground-renderer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Draws an LrgGround: ruts, heaps and holes, each soil as it looks, and the prints that
 * treads leave in it.  It only looks at the ground and never changes it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../graphics/lrg-light-set.h"
#include "../lighting/lrg-shadow-renderer.h"
#include "lrg-ground.h"

G_BEGIN_DECLS

/**
 * LrgGroundTread:
 * @LRG_GROUND_TREAD_SMOOTH: none: a slick, a roller, a runner
 * @LRG_GROUND_TREAD_ROAD: ribs round the tire and fine cuts across, as on cars
 * @LRG_GROUND_TREAD_BLOCKS: blocks in staggered rows, for all terrain
 * @LRG_GROUND_TREAD_LUGS: tall bars that meet in a V, as on tractors
 * @LRG_GROUND_TREAD_BARS: straight bars across, as of a crawler
 *
 * What a wheel prints into the ground.
 *
 * Since: 0.47
 */
typedef enum
{
	LRG_GROUND_TREAD_SMOOTH,
	LRG_GROUND_TREAD_ROAD,
	LRG_GROUND_TREAD_BLOCKS,
	LRG_GROUND_TREAD_LUGS,
	LRG_GROUND_TREAD_BARS
} LrgGroundTread;

LRG_AVAILABLE_IN_ALL
GType lrg_ground_tread_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GROUND_TREAD (lrg_ground_tread_get_type ())

typedef struct _LrgGroundLook LrgGroundLook;

/**
 * LrgGroundLook:
 * @grain: whose grain it has: the stones of gravel, the crumbs of loam
 * @color: (array fixed-size=3): red, green and blue as on the screen, 0 to 1, dry and as it
 *   lies by nature
 * @torn: times the colour where it lies loose: what comes up is moist and darker
 * @packed: times the colour where it is pressed as tight as it can be
 * @roughness: 0 to 1, dry
 * @wetness: 0 to 1, how much water is in it: it is darker and shines
 * @relief: how high its grain stands, 1: as it is
 * @clods: 0 to 1, how much of it lies in lumps when it is loose
 * @holds: 0 to 1, how well a print stays in it
 * @dust: 0 to 1, how much of what is thrown stays in the air
 *
 * How a soil looks.
 *
 * Since: 0.47
 */
struct _LrgGroundLook
{
	LrgGroundSoilKind grain;
	gfloat            color[3];
	gfloat            torn;
	gfloat            packed;
	gfloat            roughness;
	gfloat            wetness;
	gfloat            relief;
	gfloat            clods;
	gfloat            holds;
	gfloat            dust;
};

/**
 * lrg_ground_look_init:
 * @look: (out caller-allocates): a look
 * @kind: of which soil
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_look_init (LrgGroundLook     *look,
                           LrgGroundSoilKind  kind);

#define LRG_TYPE_GROUND_RENDERER (lrg_ground_renderer_get_type ())

/**
 * LrgGroundRenderer:
 *
 * Draws what was done to an #LrgGround.  Implements #LrgPrewarmable.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroundRenderer, lrg_ground_renderer, LRG, GROUND_RENDERER, GObject)

/**
 * lrg_ground_renderer_new:
 * @ground: what to draw
 *
 * Each soil gets the look of the kind it is most like.  Needs no window.
 *
 * Returns: (transfer full): a renderer
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGroundRenderer * lrg_ground_renderer_new (LrgGround *ground);

/**
 * lrg_ground_renderer_get_ground:
 * @self: an #LrgGroundRenderer
 *
 * Returns: (transfer none): what it draws
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGround * lrg_ground_renderer_get_ground (LrgGroundRenderer *self);

/**
 * lrg_ground_renderer_set_look:
 * @self: an #LrgGroundRenderer
 * @soil: which soil of the ground
 * @look: how it looks; what is out of its range is brought into it
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_renderer_set_look (LrgGroundRenderer   *self,
                                   guint                soil,
                                   const LrgGroundLook *look);

/**
 * lrg_ground_renderer_get_look:
 * @self: an #LrgGroundRenderer
 * @soil: which soil of the ground
 * @out: (out caller-allocates): how it looks
 *
 * Returns: whether there is such a soil
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_renderer_get_look (LrgGroundRenderer *self,
                                       guint              soil,
                                       LrgGroundLook     *out);

/**
 * lrg_ground_renderer_set_image:
 * @self: an #LrgGroundRenderer
 * @soil: which soil of the ground
 * @image: (nullable): a picture of it from above that can lie side by side with itself;
 *   %NULL: none
 * @size: m that a side of it is
 *
 * Gives a soil a picture for its colour, which the colour of its look is multiplied with.
 * The picture is copied, 512 by 512.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_renderer_set_image (LrgGroundRenderer *self,
                                    guint              soil,
                                    GrlImage          *image,
                                    gfloat             size);

/**
 * lrg_ground_renderer_set_wetness:
 * @self: an #LrgGroundRenderer
 * @wetness: 0 to 1, what rain adds to the water in all soils
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_renderer_set_wetness (LrgGroundRenderer *self,
                                      gfloat             wetness);

/**
 * lrg_ground_renderer_set_rain:
 * @self: an #LrgGroundRenderer
 * @rain: mm/h that fall now
 * @time: s, that goes on while it is to move
 *
 * The rings that drops make in water on ground with weather.  Nothing else: how wet the
 * ground is, it has from the #LrgGround.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_renderer_set_rain (LrgGroundRenderer *self,
                                   gfloat             rain,
                                   gdouble            time);

/**
 * lrg_ground_renderer_set_field:
 * @self: an #LrgGroundRenderer
 * @x: m, middle of a rectangle
 * @z: m
 * @half_x: half its length, m; 0: there is none
 * @half_z: half its width, m
 *
 * Within the rectangle all of the ground is drawn, touched or not.  So nothing else has to
 * be drawn there.  It takes 45 kB for each tile that it reaches and at most 4096 tiles; more
 * than that is cut off.  Before 0.48 the tiles at its edge were drawn as a whole.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_renderer_set_field (LrgGroundRenderer *self,
                                    gdouble            x,
                                    gdouble            z,
                                    gdouble            half_x,
                                    gdouble            half_z);

/**
 * lrg_ground_renderer_set_flat_from:
 * @self: an #LrgGroundRenderer
 * @distance: m from the eye; less than 0: as far as the cut reaches, which is so at first
 *
 * From there on ruts are drawn as shades on a flat ground, for that what is drawn around
 * them does not have to be cut there.  0 is for a terrain that knows nothing of
 * lrg_ground_renderer_get_cut_glsl().  A field is never flat.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_renderer_set_flat_from (LrgGroundRenderer *self,
                                        gfloat             distance);

/**
 * lrg_ground_renderer_set_origin:
 * @self: an #LrgGroundRenderer
 * @x: m
 * @y: m
 * @z: m
 *
 * What is drawn at 0, for worlds that are larger than floats are exact.  The same as
 * lrg_light_set_set_origin().
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_renderer_set_origin (LrgGroundRenderer *self,
                                     gdouble            x,
                                     gdouble            y,
                                     gdouble            z);

/**
 * lrg_ground_renderer_add_print:
 * @self: an #LrgGroundRenderer
 * @from: (array fixed-size=2): m, x and z of the middle of the wheel's print in the last step
 * @to: (array fixed-size=2): m, the same now
 * @ahead: (array fixed-size=2): x and z of where the wheel points, of length 1
 * @length: m that the wheel stands on
 * @width: m
 * @along: m that the wheel has rolled until now, so that its print goes on where it was
 * @tread: what it prints
 * @depth: m that the tread stands out
 *
 * Lays the print of a tread on the ground between two places, over what was printed there
 * before.  It is finer than a column and only to be seen: the ground knows nothing of it.
 * A print goes when the ground there rises or falls away.  Before
 * lrg_ground_renderer_update().
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_renderer_add_print (LrgGroundRenderer *self,
                                    const gdouble     *from,
                                    const gdouble     *to,
                                    const gdouble     *ahead,
                                    gdouble            length,
                                    gdouble            width,
                                    gdouble            along,
                                    LrgGroundTread     tread,
                                    gdouble            depth);

/**
 * lrg_ground_renderer_clear_prints:
 * @self: an #LrgGroundRenderer
 *
 * Takes away all prints.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_renderer_clear_prints (LrgGroundRenderer *self);

/**
 * lrg_ground_renderer_update:
 * @self: an #LrgGroundRenderer
 * @lights: (nullable): where the sun is, for the shadows in ruts
 * @eye: (array fixed-size=3): m, where the eye is
 *
 * Looks what of the ground is another since the last time and sends that to the graphics
 * chip.  Once for each picture, before anything is drawn.  When nothing has changed it
 * costs nothing.  Works without a window, and then sends nothing.
 *
 * Returns: how many tiles were worked on
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_ground_renderer_update (LrgGroundRenderer *self,
                                  LrgLightSet       *lights,
                                  const gdouble     *eye);

/**
 * lrg_ground_renderer_set_budget:
 * @self: an #LrgGroundRenderer
 * @tiles: how many tiles lrg_ground_renderer_update() works on at most; 64 at first
 *
 * What is left waits for the next picture, the farthest first.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_renderer_set_budget (LrgGroundRenderer *self,
                                     guint              tiles);

/**
 * lrg_ground_renderer_draw:
 * @self: an #LrgGroundRenderer
 * @lights: what lights it, after lrg_light_set_apply()
 *
 * Draws all tiles that are in the view, with the matrices that rlgl has: between
 * BeginMode3D() and EndMode3D().
 *
 * Returns: how many tiles were drawn
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_ground_renderer_draw (LrgGroundRenderer *self,
                                LrgLightSet       *lights);

/**
 * lrg_ground_renderer_draw_depth:
 * @self: an #LrgGroundRenderer
 * @shadows: (nullable): whose pass is open; %NULL: it is a pass for the depth before the
 *   picture, which gets normals as colours
 *
 * Draws the same tiles for a shadow map.
 *
 * Returns: how many tiles were drawn
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_ground_renderer_draw_depth (LrgGroundRenderer *self,
                                      LrgShadowRenderer *shadows);

/**
 * lrg_ground_renderer_get_cut_glsl:
 *
 * What a shader of the terrain needs to leave out the ground that this draws:
 * `bool lrg_ground_cut (vec3 p)` tells that for a place in draw space.  Put it before
 * `main()`, and `if (lrg_ground_cut (fragPosition)) discard;` first into it; in the shaders
 * for shadows and depth too.  It is for GLSL 3.30 and ES 3.00.
 *
 * Returns: (transfer none): GLSL
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_ground_renderer_get_cut_glsl (void);

/**
 * lrg_ground_renderer_bind_cut:
 * @self: (nullable): an #LrgGroundRenderer; %NULL: nothing is cut
 * @program: the id of a shader with lrg_ground_renderer_get_cut_glsl() in it
 * @unit: a free unit for a texture
 *
 * Gives the shader what it needs, before each draw with it.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_renderer_bind_cut (LrgGroundRenderer *self,
                                   guint              program,
                                   gint               unit);

/**
 * lrg_ground_renderer_get_n_tiles:
 * @self: an #LrgGroundRenderer
 *
 * Returns: how many tiles there are to draw, in the view or not
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
guint lrg_ground_renderer_get_n_tiles (LrgGroundRenderer *self);

/**
 * lrg_ground_renderer_get_tile:
 * @self: an #LrgGroundRenderer
 * @index: which, in the order of z and then x
 * @out_column: (out) (optional): the number of its first column along x
 * @out_row: (out) (optional): the same along z
 * @out_whole: (out) (optional): whether all of it is drawn: all of it is in the field.  Else it is
 *   drawn only where something was done to it, and a little beyond
 *
 * Which tiles are drawn, for a terrain that rather makes holes into its mesh.
 *
 * Returns: whether there is one
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_renderer_get_tile (LrgGroundRenderer *self,
                                       guint              index,
                                       gint              *out_column,
                                       gint              *out_row,
                                       gboolean          *out_whole);

/**
 * lrg_ground_renderer_get_vertex:
 * @self: an #LrgGroundRenderer
 * @index: which tile
 * @i: 0 to 32, along x; 32 is the first of the next tile
 * @k: 0 to 32, along z
 * @out_position: (out caller-allocates) (array fixed-size=3): m
 * @out_normal: (out caller-allocates) (array fixed-size=3) (optional): its normal, of
 *   length 1
 * @out_done: (out) (optional): 0 to 1, how near something was done to the ground; it is
 *   drawn from somewhere between 0.17 and 0.72 on
 *
 * What it draws, as of the last lrg_ground_renderer_update().
 *
 * Returns: whether there is such a vertex
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_renderer_get_vertex (LrgGroundRenderer *self,
                                         guint              index,
                                         guint              i,
                                         guint              k,
                                         gdouble           *out_position,
                                         gfloat            *out_normal,
                                         gfloat            *out_done);

/**
 * lrg_ground_renderer_get_print:
 * @self: an #LrgGroundRenderer
 * @x: m
 * @z: m
 * @out_along: (out) (optional): m along the tread
 * @out_across: (out) (optional): m from its middle
 * @out_tread: (out) (optional): what is printed there
 *
 * Returns: m, how deep a print is at the nearest column; 0: there is none
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_ground_renderer_get_print (LrgGroundRenderer *self,
                                      gdouble            x,
                                      gdouble            z,
                                      gfloat            *out_along,
                                      gfloat            *out_across,
                                      LrgGroundTread    *out_tread);

/**
 * lrg_ground_renderer_get_work:
 * @self: an #LrgGroundRenderer
 * @out_tiles: (out) (optional): tiles that were made anew, in all or in part
 * @out_columns: (out) (optional): columns of them
 *
 * What lrg_ground_renderer_update() has done since it was made.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_renderer_get_work (LrgGroundRenderer *self,
                                   guint64           *out_tiles,
                                   guint64           *out_columns);

/**
 * lrg_ground_renderer_release_gpu:
 * @self: an #LrgGroundRenderer
 *
 * Gives back all that it has on the graphics chip, before the window closes.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_renderer_release_gpu (LrgGroundRenderer *self);

G_END_DECLS
