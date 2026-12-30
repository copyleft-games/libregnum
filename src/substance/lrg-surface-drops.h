/* lrg-surface-drops.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSurfaceDrops: thousands of small drops and a thin film on the mesh of a
 * thing that moves, is skinned or is cloth.  They sit until they are too heavy or
 * the surface tilts too far, run, take others along, leave a trail that breaks
 * into beads, hang at the lowest places and fall.  No liquid is lost: the
 * totals say where all of it is.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../air/lrg-air-flow.h"
#include "../liquid/lrg-liquid.h"
#include "../scene/lrg-mesh-data.h"
#include "lrg-substance-ask.h"

G_BEGIN_DECLS

/**
 * LRG_SURFACE_DROPS_MAX:
 *
 * The most drops one #LrgSurfaceDrops holds.
 *
 * Since: 0.38
 */
#define LRG_SURFACE_DROPS_MAX (65536)

#define LRG_TYPE_SURFACE_DROPS (lrg_surface_drops_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSurfaceDrops, lrg_surface_drops, LRG, SURFACE_DROPS, GObject)

typedef struct _LrgSurfaceDrop LrgSurfaceDrop;

/**
 * LrgSurfaceDrop:
 * @position: (array fixed-size=3): the middle of what it covers; of one that
 *   falls, its own
 * @normal: (array fixed-size=3): away from the surface
 * @velocity: (array fixed-size=3): m/s, with that of the surface
 * @direction: (array fixed-size=3): along the surface, the way it is drawn out
 * @volume: m3
 * @radius: of what it covers, in metres
 * @height: metres
 * @angle: where it meets the surface, in degrees
 * @stretch: how much longer than wide it is, 1 for a round one
 * @lean: how far it sags to one side: 0 upright, 1 about to slide
 * @stain: kg/m3 of what it has taken along
 * @age: seconds
 * @number: no other drop has it
 *
 * A drop as it is now.
 *
 * Since: 0.38
 */
struct _LrgSurfaceDrop
{
	gfloat  position[3];
	gfloat  normal[3];
	gfloat  velocity[3];
	gfloat  direction[3];
	gfloat  volume;
	gfloat  radius;
	gfloat  height;
	gfloat  angle;
	gfloat  stretch;
	gfloat  lean;
	gfloat  stain;
	gfloat  age;
	guint32 number;
};

typedef struct _LrgSurfaceDropsTotals LrgSurfaceDropsTotals;

/**
 * LrgSurfaceDropsTotals:
 * @added: all that was ever put on, m3; dew too
 * @dew: how much of @added came out of the air, m3
 * @drops: in drops on the surface, m3
 * @film: in the film between them, m3
 * @falling: in drops that fall, m3
 * @drunk: what the material took, m3
 * @dried: what went into the air, m3
 * @left: what landed elsewhere, went into a bath, or flew too far, m3
 * @stain_added: kg of dirt, dye or salt that came with it
 * @stain: of that, what the liquid still carries, kg
 * @crust: kg that lie on the surface or in the material since the liquid dried or
 *   was drunk
 * @residue: kg of the liquid's own dry matter among them, see
 *   lrg_surface_drops_set_solids()
 * @stain_left: kg that went with @left, or to a condition
 *
 * Where the liquid is.  @added is the sum of all from @drops to @left.  Of dry
 * matter @stain_added and @residue came, and @stain, @crust and @stain_left say
 * where that is.
 *
 * Since: 0.38
 */
struct _LrgSurfaceDropsTotals
{
	gdouble added;
	gdouble dew;
	gdouble drops;
	gdouble film;
	gdouble falling;
	gdouble drunk;
	gdouble dried;
	gdouble left;
	gdouble stain_added;
	gdouble stain;
	gdouble crust;
	gdouble residue;
	gdouble stain_left;
};

/**
 * LrgSurfaceDropsRuleFunc:
 * @self: an #LrgSurfaceDrops
 * @drop: a drop
 * @rest: (array fixed-size=3): where on the thing it is, in its rest pose
 * @dt: seconds
 * @force: (inout) (array fixed-size=3): what pulls at it, N; add to it
 * @grip: (inout): the force it holds against, N
 * @drag: (inout): what slows it down, N s/m
 * @user_data: what was given with the function
 *
 * A way in which something acts on drops.  Weight, wind, the edge that clings,
 * friction and hairs are such rules too, and a game's own come after them.
 *
 * Returns: m3 that go away from the drop now, into the material
 *
 * Since: 0.38
 */
typedef gdouble (*LrgSurfaceDropsRuleFunc) (LrgSurfaceDrops      *self,
                                            const LrgSurfaceDrop *drop,
                                            const gfloat         *rest,
                                            gdouble               dt,
                                            gfloat               *force,
                                            gfloat               *grip,
                                            gfloat               *drag,
                                            gpointer              user_data);

typedef struct _LrgSurfaceDropsPull LrgSurfaceDropsPull;

/**
 * LrgSurfaceDropsPull:
 * @x: what pulls at a drop, N
 * @y: N
 * @z: N
 * @grip: the force it holds against, N
 * @drag: what slows it down, N s/m
 * @drunk: m3 that go away from it now, into the material: 0 at first
 *
 * What acts on a drop so far; a #LrgSurfaceDropsPullFunc changes it.
 *
 * Since: 0.38
 */
struct _LrgSurfaceDropsPull
{
	gfloat  x;
	gfloat  y;
	gfloat  z;
	gfloat  grip;
	gfloat  drag;
	gdouble drunk;
};

/**
 * LrgSurfaceDropsPullFunc:
 * @self: an #LrgSurfaceDrops
 * @drop: a drop
 * @rest_x: where on the thing it is, in its rest pose
 * @rest_y: the same
 * @rest_z: the same
 * @dt: seconds
 * @pull: what acts on it, to be changed
 * @user_data: what was given with the function
 *
 * #LrgSurfaceDropsRuleFunc for scripts.
 *
 * Since: 0.38
 */
typedef void (*LrgSurfaceDropsPullFunc) (LrgSurfaceDrops      *self,
                                         const LrgSurfaceDrop *drop,
                                         gfloat                rest_x,
                                         gfloat                rest_y,
                                         gfloat                rest_z,
                                         gdouble               dt,
                                         LrgSurfaceDropsPull  *pull,
                                         gpointer              user_data);

/**
 * LrgSurfaceDropsDrinkFunc:
 * @rest: (array fixed-size=3): where on the thing, in its rest pose
 * @radius: of the patch, m
 * @amount: kg that could go in there now
 * @user_data: what was given with the function
 *
 * Something takes in what lies on it.  lrg_condition_add() has room for as much
 * as it returns.
 *
 * Returns: kg it takes, no more than @amount
 *
 * Since: 0.38
 */
typedef gdouble (*LrgSurfaceDropsDrinkFunc) (const gfloat *rest,
                                             gdouble       radius,
                                             gdouble       amount,
                                             gpointer      user_data);

/**
 * LrgSurfaceDropsLandFunc:
 * @from: (array fixed-size=3): where a falling drop is
 * @to: (array fixed-size=3): where it will be
 * @volume: m3
 * @velocity: (array fixed-size=3): m/s
 * @user_data: what was given with the function
 *
 * Asks whether a drop that falls meets something on its way.  Whoever says so
 * takes it: pours it on a floor, puts it on another #LrgSurfaceDrops, or lets
 * it be heard.
 *
 * Returns: %TRUE when it is gone from here
 *
 * Since: 0.38
 */
typedef gboolean (*LrgSurfaceDropsLandFunc) (const gfloat *from,
                                             const gfloat *to,
                                             gdouble       volume,
                                             const gfloat *velocity,
                                             gpointer      user_data);

/**
 * LrgSurfaceDropsShelterFunc:
 * @point: (array fixed-size=3): on the surface, in the world
 * @way: (array fixed-size=3): of the rain, one metre long
 * @user_data: what was given with the function
 *
 * Returns: %TRUE when something keeps the rain off that point
 *
 * Since: 0.38
 */
typedef gboolean (*LrgSurfaceDropsShelterFunc) (const gfloat *point,
                                                const gfloat *way,
                                                gpointer      user_data);

/**
 * lrg_surface_drops_new:
 * @mesh: the surface, in its rest pose; with joints and weights when it is
 *   skinned
 * @liquid: (nullable): what the drops are of, %NULL for water
 * @spacing: how far apart the points may be that keep the film, in metres:
 *   coarser meshes are divided; 0 leaves the mesh as it is
 * @max_drops: the most drops there will be
 * @error: return location for a #GError
 *
 * Makes a dry surface.
 *
 * Returns: (transfer full) (nullable): a new #LrgSurfaceDrops, %NULL for a mesh
 *   without triangles
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSurfaceDrops * lrg_surface_drops_new (const LrgMeshData  *mesh,
                                         const LrgLiquid    *liquid,
                                         gfloat              spacing,
                                         guint               max_drops,
                                         GError            **error);

/**
 * lrg_surface_drops_get_liquid:
 * @self: an #LrgSurfaceDrops
 *
 * Returns: (transfer none): what the drops are of
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const LrgLiquid * lrg_surface_drops_get_liquid (LrgSurfaceDrops *self);

/**
 * lrg_surface_drops_set_matrix:
 * @self: an #LrgSurfaceDrops
 * @matrix: (array fixed-size=16): from the mesh to the world, column-major
 *
 * Where the thing is at the end of the next lrg_surface_drops_advance().  How it
 * moves follows from that, and drops are left behind, flung off or shaken down.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_matrix (LrgSurfaceDrops *self,
                                   const gfloat    *matrix);

/**
 * lrg_surface_drops_set_skin:
 * @self: an #LrgSurfaceDrops
 * @palette: (array) (nullable): 16 floats a bone, column-major, from the rest
 *   pose to the pose; %NULL for the rest pose
 * @n_bones: how many
 *
 * The pose at the end of the next lrg_surface_drops_advance(), for a mesh with
 * joints and weights.  Only the corners under drops are looked at.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_skin (LrgSurfaceDrops *self,
                                 const gfloat    *palette,
                                 guint            n_bones);

/**
 * lrg_surface_drops_set_positions:
 * @self: an #LrgSurfaceDrops
 * @positions: (array) (nullable): x, y and z of each vertex of the mesh it was
 *   made with; %NULL for the rest pose
 * @n_vertices: how many
 *
 * Where cloth, or anything else that bends, is at the end of the next
 * lrg_surface_drops_advance().
 *
 * Returns: %FALSE when there are not as many as the mesh has
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_surface_drops_set_positions (LrgSurfaceDrops *self,
                                          const gfloat    *positions,
                                          guint            n_vertices);

/**
 * lrg_surface_drops_jump:
 * @self: an #LrgSurfaceDrops
 *
 * The thing was put somewhere else: the way there is no movement.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_jump (LrgSurfaceDrops *self);

/**
 * lrg_surface_drops_set_angles:
 * @self: an #LrgSurfaceDrops
 * @advancing: contact angle of the liquid before it moves on, in degrees
 * @receding: before it draws back; the smaller, the longer the trail
 *
 * How the liquid wets the surface.  Clean skin some 60 to 90 and 30 to 50, wax
 * and oiled skin 105 and 95, window glass 45 and 15.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_angles (LrgSurfaceDrops *self,
                                   gdouble          advancing,
                                   gdouble          receding);

/**
 * lrg_surface_drops_set_angles_at:
 * @self: an #LrgSurfaceDrops
 * @center: (array fixed-size=3): in the rest pose of the mesh
 * @radius: metres
 * @advancing: degrees
 * @receding: degrees
 *
 * A place that wets in another way: oil on skin, wax on paint, a clean spot on
 * a dirty window.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_angles_at (LrgSurfaceDrops *self,
                                      const gfloat    *center,
                                      gdouble          radius,
                                      gdouble          advancing,
                                      gdouble          receding);

/**
 * lrg_surface_drops_set_patches:
 * @self: an #LrgSurfaceDrops
 * @size: how large patches are, in metres: 0.02 on skin
 * @spread: 0 for the same everywhere, as at first; 1: clean places are wetted whole
 *
 * No skin is as greasy here as there, no window as dirty.  In some patches angles are
 * smaller than lrg_surface_drops_set_angles() says, by up to @spread, and a film stays
 * there wet and shining while beside it there are beads.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_patches (LrgSurfaceDrops *self,
                                    gdouble          size,
                                    gdouble          spread);

/**
 * lrg_surface_drops_set_unevenness:
 * @self: an #LrgSurfaceDrops
 * @unevenness: 0 for a perfect surface, 0.25 at first: by how much of itself the
 *   grip differs from spot to spot
 *
 * Nothing is as clean here as there: it makes drops stop, go and wander.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_unevenness (LrgSurfaceDrops *self,
                                       gdouble          unevenness);

/**
 * lrg_surface_drops_set_substance:
 * @self: an #LrgSurfaceDrops
 * @ask: (scope call) (closure substance): asked for water-angle,
 *   water-angle-spread, water-uptake, water-capacity and density
 * @substance: (nullable): what it is asked about
 * @thickness: of the material, for how much it can hold, in metres
 *
 * Takes from a material how it wets and how it drinks.  `water-angle` is that
 * before water moves on, less `water-angle-spread` that before it draws back.  What
 * is not known stays as it was.  lrg_surface_drops_set_material() does it for a
 * name of the library.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_substance (LrgSurfaceDrops     *self,
                                      LrgSubstanceAskFunc  ask,
                                      gpointer             substance,
                                      gdouble              thickness);

/**
 * lrg_surface_drops_set_soaking:
 * @self: an #LrgSurfaceDrops
 * @uptake: sorptivity, kg/(m2 s^1/2); 0 for what is tight
 * @capacity: kg/m2 it holds
 *
 * How fast the material drinks, and how much.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_soaking (LrgSurfaceDrops *self,
                                    gdouble          uptake,
                                    gdouble          capacity);

/**
 * lrg_surface_drops_set_drink:
 * @self: an #LrgSurfaceDrops
 * @func: (scope notified) (closure user_data) (destroy destroy) (nullable): who
 *   keeps what the material drinks; %NULL: this surface does
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Hands what is drunk to somebody else, as the condition of the thing.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_drink (LrgSurfaceDrops          *self,
                                  LrgSurfaceDropsDrinkFunc  func,
                                  gpointer                  user_data,
                                  GDestroyNotify            destroy);

/**
 * lrg_surface_drops_set_solids:
 * @self: an #LrgSurfaceDrops
 * @solids: kg of dry matter in a cubic metre of the liquid: some 220 of blood, 35 of
 *   sea water, 0 of water, as at first
 *
 * What the liquid leaves behind when it dries or is drunk, beside what it has taken
 * along.  Drops that run over it later take some of it with them.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_solids (LrgSurfaceDrops *self,
                                   gdouble          solids);

/**
 * lrg_surface_drops_get_solids:
 * @self: an #LrgSurfaceDrops
 *
 * Returns: kg/m3, see lrg_surface_drops_set_solids()
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surface_drops_get_solids (LrgSurfaceDrops *self);

/**
 * lrg_surface_drops_set_constant:
 * @self: an #LrgSurfaceDrops
 * @name: "run-speed", "grip", "moving-grip", "slip", "edge-friction", "tear", "holes", "wind-drag", "wind-grip",
 *   "splash" or "wash"
 * @value: %NAN for the real one
 *
 * Changes a constant of the laws.  In a level they are settings of the part `drops`
 * (lrg_substance_part_describe() tells what each means).
 *
 * Returns: %FALSE when there is none of that name
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_surface_drops_set_constant (LrgSurfaceDrops *self,
                                         const gchar     *name,
                                         gdouble          value);

/**
 * lrg_surface_drops_get_constant:
 * @self: an #LrgSurfaceDrops
 * @name: as in lrg_surface_drops_set_constant()
 *
 * Returns: its value, %NAN when there is none of that name
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surface_drops_get_constant (LrgSurfaceDrops *self,
                                        const gchar     *name);

/**
 * lrg_surface_drops_set_shelter:
 * @self: an #LrgSurfaceDrops
 * @func: (scope notified) (closure user_data) (destroy destroy) (nullable): who
 *   knows what stands before it; %NULL: nothing does
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Keeps rain off by a roof, a tree or somebody else.  The thing's own parts shelter
 * each other without this: a chest under a chin stays drier.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_shelter (LrgSurfaceDrops            *self,
                                    LrgSurfaceDropsShelterFunc  func,
                                    gpointer                    user_data,
                                    GDestroyNotify              destroy);

/**
 * lrg_surface_drops_set_guides:
 * @self: an #LrgSurfaceDrops
 * @guides: (array) (nullable): x, y, z of the way a hair or seam runs at each
 *   vertex, in the rest pose, and how strongly it holds: 0 not at all, 1 as the
 *   edge of a drop itself
 * @n_vertices: how many
 *
 * Hair, seams and grooves: drops run along them more easily than across.
 *
 * Returns: %FALSE when there are not as many as the mesh has
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_surface_drops_set_guides (LrgSurfaceDrops *self,
                                       const gfloat    *guides,
                                       guint            n_vertices);

/**
 * lrg_surface_drops_add_rule:
 * @self: an #LrgSurfaceDrops
 * @name: what it is called; one of that name is replaced.  "weight", "wind",
 *   "grip", "friction" and "guides" are there at first
 * @func: (scope notified) (closure user_data) (destroy destroy) (nullable): what
 *   it does, %NULL takes it away
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Adds a way in which something acts on drops: a magnet, a charge, a moss that
 * drinks, a spell.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_add_rule (LrgSurfaceDrops         *self,
                                 const gchar             *name,
                                 LrgSurfaceDropsRuleFunc  func,
                                 gpointer                 user_data,
                                 GDestroyNotify           destroy);

/**
 * lrg_surface_drops_add_pull:
 * @self: an #LrgSurfaceDrops
 * @name: as in lrg_surface_drops_add_rule()
 * @func: (scope notified) (closure user_data) (destroy destroy): what it does
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * lrg_surface_drops_add_rule() in a form that Python, JavaScript and others can give
 * a function to.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_add_pull (LrgSurfaceDrops         *self,
                                 const gchar             *name,
                                 LrgSurfaceDropsPullFunc  func,
                                 gpointer                 user_data,
                                 GDestroyNotify           destroy);

/**
 * lrg_surface_drops_set_gravity:
 * @self: an #LrgSurfaceDrops
 * @gravity: (array fixed-size=3): m/s2
 *
 * Which way is down.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_gravity (LrgSurfaceDrops *self,
                                    const gfloat    *gravity);

/**
 * lrg_surface_drops_set_wind:
 * @self: an #LrgSurfaceDrops
 * @func: (scope notified) (closure user_data) (destroy destroy) (nullable):
 *   velocity of the air at a point, %NULL for still air
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Lets the air push drops along the surface.  The way of the thing through still
 * air counts as well.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_wind (LrgSurfaceDrops    *self,
                                 LrgAirVelocityFunc  func,
                                 gpointer            user_data,
                                 GDestroyNotify      destroy);

/**
 * lrg_surface_drops_set_air:
 * @self: an #LrgSurfaceDrops
 * @difference: kg/m3 of vapour right at the wet surface less those in the air:
 *   above 0 it dries, below 0 dew settles on it
 * @transfer: m/s: how fast air carries it: 0.003 in a still room, 0.02 in wind
 *
 * Lets the surface dry, or sweat like a cold bottle.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_air (LrgSurfaceDrops *self,
                                gdouble          difference,
                                gdouble          transfer);

/**
 * lrg_surface_drops_get_vapour_difference:
 * @surface_temperature: kelvin
 * @air_temperature: kelvin
 * @humidity: of the air, 0 to 1
 *
 * What lrg_surface_drops_set_air() wants, for water.
 *
 * Returns: kg/m3
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surface_drops_get_vapour_difference (gdouble surface_temperature,
                                                 gdouble air_temperature,
                                                 gdouble humidity);

/**
 * lrg_surface_drops_set_bath:
 * @self: an #LrgSurfaceDrops
 * @level: the height of the liquid the thing is in; -%G_MAXFLOAT for none
 *
 * What is below the level is in the liquid.  What comes out of it takes a film
 * along, the thicker the faster (Landau, Levich and Derjaguin); so does a wall when
 * the level goes down.  That liquid
 * counts as added, and what goes in as left.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_bath (LrgSurfaceDrops *self,
                                 gfloat           level);

/**
 * lrg_surface_drops_set_land:
 * @self: an #LrgSurfaceDrops
 * @func: (scope notified) (closure user_data) (destroy destroy) (nullable): who
 *   is asked where falling drops land; %NULL: they fall for four seconds
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Says where drops land that have fallen off.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_land (LrgSurfaceDrops         *self,
                                 LrgSurfaceDropsLandFunc  func,
                                 gpointer                 user_data,
                                 GDestroyNotify           destroy);

/**
 * lrg_surface_drops_add:
 * @self: an #LrgSurfaceDrops
 * @point: (array fixed-size=3): in the world
 * @reach: how far from it the surface may be, in metres
 * @volume: m3
 * @velocity: (array fixed-size=3) (nullable): that it brings along, m/s
 * @stain: kg/m3 of what is in it
 *
 * Puts a drop on the nearest place.
 *
 * Returns: %FALSE when nothing is as near, and nothing was added
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_surface_drops_add (LrgSurfaceDrops *self,
                                const gfloat    *point,
                                gfloat           reach,
                                gdouble          volume,
                                const gfloat    *velocity,
                                gfloat           stain);

/**
 * lrg_surface_drops_add_shot:
 * @self: an #LrgSurfaceDrops
 * @from: (array fixed-size=3): in the world
 * @to: (array fixed-size=3): in the world
 * @volume: m3
 * @velocity: (array fixed-size=3): m/s
 * @stain: kg/m3 of what is in it
 *
 * Puts a drop where its way meets the surface.
 *
 * Returns: %FALSE when it does not
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_surface_drops_add_shot (LrgSurfaceDrops *self,
                                     const gfloat    *from,
                                     const gfloat    *to,
                                     gdouble          volume,
                                     const gfloat    *velocity,
                                     gfloat           stain);

/**
 * lrg_surface_drops_add_falling:
 * @self: an #LrgSurfaceDrops
 * @position: (array fixed-size=3): in the world
 * @velocity: (array fixed-size=3) (nullable): m/s
 * @volume: m3
 * @stain: kg/m3 of what is in it
 *
 * Lets a drop fall: from a tap, a branch, a cloth that is wrung.  It is drawn as it
 * falls, may land on the surface, and else goes to lrg_surface_drops_set_land().
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_add_falling (LrgSurfaceDrops *self,
                                    const gfloat    *position,
                                    const gfloat    *velocity,
                                    gdouble          volume,
                                    gfloat           stain);

/**
 * lrg_surface_drops_add_film:
 * @self: an #LrgSurfaceDrops
 * @center: (array fixed-size=3) (nullable): in the rest pose; %NULL: all of it
 * @radius: metres
 * @thickness: metres
 * @stain: kg/m3 of what is in it
 *
 * Wets the surface.
 *
 * Returns: m3 that were added
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surface_drops_add_film (LrgSurfaceDrops *self,
                                    const gfloat    *center,
                                    gfloat           radius,
                                    gdouble          thickness,
                                    gfloat           stain);

/**
 * lrg_surface_drops_add_rain:
 * @self: an #LrgSurfaceDrops
 * @velocity: (array fixed-size=3): of the drops, m/s
 * @rate: kg/(m2 s) through a plane across their way; 0.0028 are 10 mm an hour
 * @dt: seconds
 *
 * Rain, spray or a shower on all that faces it.  Drops have the sizes Marshall
 * and Palmer (1948) counted; those that hit hard splash (Mundo and others 1995).
 * What stands in the way of others shelters them (lrg_surface_drops_set_shelter()).
 *
 * Returns: m3 that arrived
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surface_drops_add_rain (LrgSurfaceDrops *self,
                                    const gfloat    *velocity,
                                    gdouble          rate,
                                    gdouble          dt);

/**
 * lrg_surface_drops_add_sweat:
 * @self: an #LrgSurfaceDrops
 * @rate: kg/(m2 s): 0.0003 for a litre an hour from all of a person
 * @pores: how many a square metre give enough to be seen, some 200000
 * @dt: seconds
 *
 * Sweat comes out of the same pores all the time.
 *
 * Returns: m3 that came out
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surface_drops_add_sweat (LrgSurfaceDrops *self,
                                     gdouble          rate,
                                     gdouble          pores,
                                     gdouble          dt);

/**
 * lrg_surface_drops_wipe:
 * @self: an #LrgSurfaceDrops
 * @center: (array fixed-size=3) (nullable): in the world; %NULL: all of it
 * @radius: metres
 *
 * Takes drops and film off, as a cloth does.
 *
 * Returns: m3 that came off; they count as left
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surface_drops_wipe (LrgSurfaceDrops *self,
                                const gfloat    *center,
                                gfloat           radius);

/**
 * lrg_surface_drops_wipe_along:
 * @self: an #LrgSurfaceDrops
 * @from_near: (array fixed-size=3): in the world, one end of a blade before it moved
 * @from_far: (array fixed-size=3): its other end then
 * @to_near: (array fixed-size=3): the first end after it moved
 * @to_far: (array fixed-size=3): the other end then
 * @reach: metres that the surface may be away from what the blade swept
 * @leaves: 0 a new blade; 1 one that leaves all: the share that it passes over
 *
 * What a blade does that moves along the surface, such as that of a wiper: drops and film
 * between where it was and where it is are pushed along to its far end and stay there. On a
 * surface that is round, sweep in short steps. What finds no surface at that end has left.
 *
 * Returns: m3 that were pushed
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surface_drops_wipe_along (LrgSurfaceDrops *self,
                                      const gfloat    *from_near,
                                      const gfloat    *from_far,
                                      const gfloat    *to_near,
                                      const gfloat    *to_far,
                                      gfloat           reach,
                                      gdouble          leaves);

/**
 * lrg_surface_drops_advance:
 * @self: an #LrgSurfaceDrops
 * @dt: seconds, in one go up to half a second
 *
 * Lets everything move.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_advance (LrgSurfaceDrops *self,
                                gdouble          dt);

/**
 * lrg_surface_drops_get_drops:
 * @self: an #LrgSurfaceDrops
 * @out_n: (out): how many
 *
 * Returns: (transfer none) (array length=out_n) (nullable): the drops on the
 *   surface, good until something changes
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const LrgSurfaceDrop * lrg_surface_drops_get_drops (LrgSurfaceDrops *self,
                                                    guint           *out_n);

/**
 * lrg_surface_drops_get_falling:
 * @self: an #LrgSurfaceDrops
 * @out_n: (out): how many
 *
 * Returns: (transfer none) (array length=out_n) (nullable): the drops that
 *   fall, good until something changes
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const LrgSurfaceDrop * lrg_surface_drops_get_falling (LrgSurfaceDrops *self,
                                                      guint           *out_n);

/**
 * lrg_surface_drops_get_totals:
 * @self: an #LrgSurfaceDrops
 * @out: (out caller-allocates): where the liquid is
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_get_totals (LrgSurfaceDrops       *self,
                                   LrgSurfaceDropsTotals *out);

/**
 * lrg_surface_drops_get_film_at:
 * @self: an #LrgSurfaceDrops
 * @rest: (array fixed-size=3): in the rest pose
 * @out_soaked: (out) (optional): kg/m2 the material has drunk there
 *
 * Returns: how thick the film is at the nearest point that keeps it, in metres
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surface_drops_get_film_at (LrgSurfaceDrops *self,
                                       const gfloat    *rest,
                                       gdouble         *out_soaked);

/**
 * lrg_surface_drops_get_area:
 * @self: an #LrgSurfaceDrops
 *
 * Returns: of the surface in its rest pose, m2
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surface_drops_get_area (LrgSurfaceDrops *self);

G_END_DECLS
