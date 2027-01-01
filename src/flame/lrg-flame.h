/* lrg-flame.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFlame: burning gas in a box of cells of a few centimetres.  Fuel gas comes out of
 * burners, mixes with air, burns where both are, swells by the heat, rises, sways and puffs;
 * soot glows in it and leaves it as smoke.  It runs on the graphics card and is only for
 * looks: what decides a game stays with LrgFireSystem and LrgHeating.
 *
 * docs/modules/flame/ has the laws, the checks and the costs.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../graphics/lrg-gpu-compute.h"
#include "../graphics/lrg-light-set.h"
#include "../substance/lrg-substance.h"

G_BEGIN_DECLS

/**
 * LrgFlameKind:
 * @LRG_FLAME_KIND_WOOD: yellow, some smoke
 * @LRG_FLAME_KIND_DAMP_WOOD: the same with thick white smoke
 * @LRG_FLAME_KIND_GAS: propane: blue at its foot, yellow above
 * @LRG_FLAME_KIND_METHANE: much the same with hardly any smoke
 * @LRG_FLAME_KIND_ALCOHOL: pale and blue, no smoke
 * @LRG_FLAME_KIND_PETROL: yellow, with dark smoke
 * @LRG_FLAME_KIND_OIL: orange, with black smoke
 * @LRG_FLAME_KIND_RUBBER: dull orange in thick black smoke
 * @LRG_FLAME_KIND_PLASTIC: the same for plastic and foam
 *
 * What burns.
 *
 * Since: 0.54
 */
typedef enum
{
	LRG_FLAME_KIND_WOOD,
	LRG_FLAME_KIND_DAMP_WOOD,
	LRG_FLAME_KIND_GAS,
	LRG_FLAME_KIND_METHANE,
	LRG_FLAME_KIND_ALCOHOL,
	LRG_FLAME_KIND_PETROL,
	LRG_FLAME_KIND_OIL,
	LRG_FLAME_KIND_RUBBER,
	LRG_FLAME_KIND_PLASTIC
} LrgFlameKind;

LRG_AVAILABLE_IN_ALL
GType lrg_flame_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FLAME_KIND (lrg_flame_kind_get_type ())

typedef struct _LrgFlameFuel LrgFlameFuel;

/**
 * LrgFlameFuel:
 * @heat: J/kg that its gas gives as it burns
 * @smoke: kg of smoke for each kg that burns
 * @glow: how much soot glows within the flame, against that of wood: 0 for a blue flame
 * @color: (array fixed-size=3): what salts give to it, linear; 0 for none
 * @smoke_color: (array fixed-size=3): what its smoke scatters, linear
 * @mist: m2 of light that each kg of the unburnt gas stops: 0 for one that is not seen, 5 to 10
 *   for oil in fine drops, which is also heavier than air (0.55)
 *
 * A gas that burns.
 *
 * Since: 0.54
 */
struct _LrgFlameFuel
{
	gdouble heat;
	gdouble smoke;
	gdouble glow;
	gfloat  color[3];
	gfloat  smoke_color[3];
	gdouble mist;
};

/**
 * lrg_flame_fuel_init:
 * @self: (out caller-allocates): a fuel
 * @kind: which
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_fuel_init (LrgFlameFuel *self,
                          LrgFlameKind  kind);

/**
 * lrg_flame_fuel_init_smoke:
 * @self: (out caller-allocates): a fuel
 * @color: (array fixed-size=3): of the smoke, linear
 * @share: kg of what is seen in each kg of the gas, up to 0.5
 *
 * Gas that does not burn (its heat is 0): that of a smoke grenade, of dry ice, of dust that hangs
 * in the air.  The rate of a burner is that of all of the gas.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_fuel_init_smoke (LrgFlameFuel *self,
                                const gfloat *color,
                                gdouble       share);

/**
 * lrg_flame_fuel_init_from_substance:
 * @self: (out caller-allocates): a fuel
 * @substance: what burns
 * @moisture: kg of water in each kg of it when it is dry
 * @out_kind: (out) (optional): the kind that is nearest to it, for its sound and embers
 *
 * The gas that a material gives when it is hot, by its `burning-heat`, `soot-share`,
 * `smoke-color` and class.  How its flames glow follows from the soot.  Water takes from the heat
 * and makes the smoke white and thick; wood with more than a third of its weight smoulders.
 *
 * Returns: whether it burns at all; if not, @self is that of wood
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flame_fuel_init_from_substance (LrgFlameFuel *self,
                                             LrgSubstance *substance,
                                             gdouble       moisture,
                                             LrgFlameKind *out_kind);

typedef struct _LrgFlameState LrgFlameState;

/**
 * LrgFlameState:
 * @watts: heat that is set free
 * @height: m above the floor of the box up to which there are flames
 * @middle: (array fixed-size=3): the middle of the light of it
 * @smoke: kg/s that leave through the top and the sides
 * @out_watts: heat that leaves with it
 * @out_middle: (array fixed-size=3): the middle of where the smoke leaves, in the world
 * @out_height: m above the floor of the box, where it leaves in the mean
 * @out_top: how much of it leaves through the top, 0 to 1
 *
 * What a flame does, some steps ago.
 *
 * Since: 0.54
 */
struct _LrgFlameState
{
	gdouble watts;
	gdouble height;
	gdouble middle[3];
	gdouble smoke;
	gdouble out_watts;
	gdouble out_height;
	gdouble out_top;
	gdouble out_middle[3];
};

#define LRG_TYPE_FLAME (lrg_flame_get_type ())

/**
 * LrgFlame:
 *
 * A box with fire in it.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFlame, lrg_flame, LRG, FLAME, GObject)

/**
 * lrg_flame_new:
 * @corner: (array fixed-size=3): the smallest corner, the floor below it
 * @size: (array fixed-size=3): m; made up to multiples of 8 cells, 192 along a side at most
 * @cell: m, 0.01 to 1: a tenth of the width of the fire or less
 * @compute: the graphics card
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): a box of still air (#LRG_GPU_COMPUTE_ERROR)
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
LrgFlame * lrg_flame_new (const gfloat   *corner,
                          const gfloat   *size,
                          gfloat          cell,
                          LrgGpuCompute  *compute,
                          GError        **error);

/**
 * lrg_flame_get_box:
 * @self: an #LrgFlame
 * @out_min: (out caller-allocates) (array fixed-size=3): smallest corner
 * @out_max: (out caller-allocates) (array fixed-size=3): largest corner
 * @out_cell: (out) (optional): m
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_get_box (LrgFlame *self,
                        gfloat   *out_min,
                        gfloat   *out_max,
                        gfloat   *out_cell);

/**
 * lrg_flame_move:
 * @self: an #LrgFlame
 * @cells: (array fixed-size=3): how many cells the box goes along each axis
 *
 * The box goes after a fire that is carried.  The gas in it stays where it is in the world: what
 * the box leaves behind is lost, and still air (or the wind) is what it finds.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_move (LrgFlame   *self,
                     const gint *cells);

/**
 * lrg_flame_set_fuel:
 * @self: an #LrgFlame
 * @fuel: what burns in all of it
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_set_fuel (LrgFlame           *self,
                         const LrgFlameFuel *fuel);

/**
 * lrg_flame_set_burner:
 * @self: an #LrgFlame
 * @id: a number of your own; the same one again changes it
 * @point: (array fixed-size=3): the middle of it, in the world
 * @radius: m
 * @velocity: (array fixed-size=3) (nullable): m/s that it comes out with; %NULL for what the
 *   gas needs to get out
 * @rate: kg/s of gas; 0 takes the burner away
 *
 * A place that gas comes from: 64 at most.
 *
 * Returns: %FALSE when there is no room for another one
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flame_set_burner (LrgFlame     *self,
                               guint         id,
                               const gfloat *point,
                               gfloat        radius,
                               const gfloat *velocity,
                               gdouble       rate);

/**
 * lrg_flame_set_solid:
 * @self: an #LrgFlame
 * @id: a number of your own; the same one again changes it
 * @matrix: (array fixed-size=16) (nullable): where it is, column-major; %NULL takes it away
 * @half: (array fixed-size=3): m, half its size along its own axes
 * @round: 0 for a box, 1 for a cylinder along its own Y, 2 for a ball
 *
 * Something that flames go round: 128 at most.
 *
 * Returns: %FALSE when there is no room for another one
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flame_set_solid (LrgFlame     *self,
                              guint         id,
                              const gfloat *matrix,
                              const gfloat *half,
                              guint         round);

/**
 * lrg_flame_set_wind:
 * @self: an #LrgFlame
 * @velocity: (array fixed-size=3): m/s, at 2 m above the ground
 *
 * Takes effect at once in all of the box, as a gust does that is larger than it.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_set_wind (LrgFlame     *self,
                         const gfloat *velocity);

/**
 * lrg_flame_clear:
 * @self: an #LrgFlame
 * @point: (array fixed-size=3): the middle of it
 * @radius: m that are free of smoke in the end
 * @seconds: until then
 * @keeps: the share of the smoke in it that is still seen afterwards: 1 for all
 *
 * What smokes is thrown aside: the air within is clear, and what was there lies in a shell round it,
 * but for what was mixed with so much air that nobody sees it any more.
 * The wind and what still smokes close it again.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_clear (LrgFlame     *self,
                      const gfloat *point,
                      gfloat        radius,
                      gfloat        seconds,
                      gfloat        keeps);

/**
 * lrg_flame_push:
 * @self: an #LrgFlame
 * @point: (array fixed-size=3): the middle of it
 * @radius: m
 * @speed: m/s at @radius, outwards; below 0 inwards
 * @joules: heat that goes into the air there
 *
 * Something bursts: a push from a point, in the next step.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_push (LrgFlame     *self,
                     const gfloat *point,
                     gfloat        radius,
                     gfloat        speed,
                     gdouble       joules);

/**
 * lrg_flame_wake:
 * @self: an #LrgFlame
 * @from: (array fixed-size=3): where it came from in this step
 * @to: (array fixed-size=3): and where it is
 * @radius: metres, of the bullet
 *
 * As lrg_air_smoke_wake(): a bullet leaves a clear thread in the smoke.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_wake (LrgFlame     *self,
                     const gfloat *from,
                     const gfloat *to,
                     gfloat        radius);

/**
 * lrg_flame_set_lit:
 * @self: an #LrgFlame
 * @lit: whether the gas burns
 *
 * What comes out of the burners may do so without a flame: gas and oil from a pipe that nobody has
 * lit yet.  When it is lit, the flame runs from the burners through what is there already.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_set_lit (LrgFlame *self,
                        gboolean  lit);

/**
 * lrg_flame_step:
 * @self: an #LrgFlame
 * @dt: s, at most 0.1
 *
 * Goes on in time; on the thread that draws.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_step (LrgFlame *self,
                     gfloat    dt);

/**
 * lrg_flame_get_state:
 * @self: an #LrgFlame
 * @out: (out caller-allocates): what it does
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_get_state (LrgFlame      *self,
                          LrgFlameState *out);

/**
 * lrg_flame_read:
 * @self: an #LrgFlame
 * @n_cells: (out caller-allocates) (array fixed-size=3): cells along x, y, z
 *
 * All of it, x first: velocity in m/s (3), kelvin over the air, fuel (1 burns with all the air
 * that is as heavy as that), air that is left (0 to 1), soot by weight; waits for the card.
 *
 * Returns: (transfer full) (array): 7 numbers a cell, freed with g_free()
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_flame_read (LrgFlame *self,
                         guint    *n_cells);

/**
 * lrg_flame_set_offline:
 * @self: an #LrgFlame
 * @offline: whether to wait for the card in each step
 *
 * For films and tests, which come out the same each time then.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_set_offline (LrgFlame *self,
                            gboolean  offline);

/**
 * lrg_flame_set_look:
 * @self: an #LrgFlame
 * @brightness: 1 as it is; others for the taste of a game
 * @detail: 0 to 1: how much finer than a cell the flames are drawn
 * @steps: samples along a line of sight, 16 to 256
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_set_look (LrgFlame *self,
                         gfloat    brightness,
                         gfloat    detail,
                         guint     steps);

/**
 * lrg_flame_render:
 * @self: an #LrgFlame
 * @depth_texture: GL id of the scene's depth
 * @width: of the image in pixels
 * @height: of the image
 * @view: (array fixed-size=16): view matrix, column-major
 * @projection: (array fixed-size=16): projection matrix
 * @lights: (nullable): the sun with its shadows, for the smoke
 * @ambient: (array fixed-size=3): light from all round, linear
 * @error: return location for an error
 *
 * Blends it over the image that is bound, up to the surfaces of @depth_texture.
 *
 * Returns: %FALSE when it could not
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flame_render (LrgFlame      *self,
                           guint          depth_texture,
                           gint           width,
                           gint           height,
                           const gfloat  *view,
                           const gfloat  *projection,
                           LrgLightSet   *lights,
                           const gfloat  *ambient,
                           GError       **error);

G_END_DECLS
