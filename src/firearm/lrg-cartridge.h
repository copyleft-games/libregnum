/* lrg-cartridge.h - what is put into a gun
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A cartridge is told by what is published of it: the bullet, the case, and the pressure and
 * the speed out of a test barrel.  How it burns is worked out from those.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-projectile.h"
#include "../scene/lrg-mesh-data.h"

G_BEGIN_DECLS

/**
 * LRG_FIREARM_ERROR:
 *
 * Errors of cartridges and firearms.
 *
 * Since: 0.52
 */
#define LRG_FIREARM_ERROR (lrg_firearm_error_quark ())

/**
 * LrgFirearmError:
 * @LRG_FIREARM_ERROR_SPEC: there can be no such thing
 * @LRG_FIREARM_ERROR_FILE: a file that cannot be read
 *
 * Since: 0.52
 */
typedef enum
{
	LRG_FIREARM_ERROR_SPEC,
	LRG_FIREARM_ERROR_FILE
} LrgFirearmError;

LRG_AVAILABLE_IN_ALL
GQuark lrg_firearm_error_quark (void);

/**
 * LrgCartridgeKind:
 * @LRG_CARTRIDGE_KIND_9X19: 9x19 mm, full metal jacket of 7.45 g
 * @LRG_CARTRIDGE_KIND_45_ACP: .45 ACP, full metal jacket of 14.9 g
 * @LRG_CARTRIDGE_KIND_357_MAGNUM: .357 Magnum, 10.2 g
 * @LRG_CARTRIDGE_KIND_5_56X45: 5.56x45 mm, 4.0 g
 * @LRG_CARTRIDGE_KIND_7_62X51: 7.62x51 mm, 9.5 g
 * @LRG_CARTRIDGE_KIND_12_GAUGE: 12 gauge, nine pellets of 8.4 mm
 * @LRG_CARTRIDGE_KIND_50_BMG: .50 BMG, 42.8 g
 *
 * Cartridges that lrg_cartridge_spec_init() knows.
 *
 * Since: 0.52
 */
typedef enum
{
	LRG_CARTRIDGE_KIND_9X19,
	LRG_CARTRIDGE_KIND_45_ACP,
	LRG_CARTRIDGE_KIND_357_MAGNUM,
	LRG_CARTRIDGE_KIND_5_56X45,
	LRG_CARTRIDGE_KIND_7_62X51,
	LRG_CARTRIDGE_KIND_12_GAUGE,
	LRG_CARTRIDGE_KIND_50_BMG
} LrgCartridgeKind;

LRG_AVAILABLE_IN_ALL
GType lrg_cartridge_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CARTRIDGE_KIND (lrg_cartridge_kind_get_type ())

/**
 * LrgCartridgeRim:
 * @LRG_CARTRIDGE_RIM_NONE: a groove for the extractor and no rim that stands out
 * @LRG_CARTRIDGE_RIM_WIDE: a rim, for revolvers and shotguns
 *
 * What the case is held and pulled out by.
 *
 * Since: 0.52
 */
typedef enum
{
	LRG_CARTRIDGE_RIM_NONE,
	LRG_CARTRIDGE_RIM_WIDE
} LrgCartridgeRim;

LRG_AVAILABLE_IN_ALL
GType lrg_cartridge_rim_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CARTRIDGE_RIM (lrg_cartridge_rim_get_type ())

typedef struct _LrgCartridgeSpec LrgCartridgeSpec;

/**
 * LrgCartridgeSpec:
 * @bore: m, inside of the barrel, over the grooves
 * @bullet_mass: kg of all that is shot out, pellets with their wad
 * @n_pellets: how many; 1 for a bullet
 * @seated: m of the bullet that sit in the case: that far it goes before the barrel ends
 *   it at its base
 * @case_length: m
 * @case_width: m, across its body
 * @case_mass: kg of the empty case
 * @rim: what it is pulled out by
 * @room: m³ behind the bullet
 * @gas: kg of gas it makes
 * @pressure: Pa, the highest there is in a test barrel
 * @speed: m/s out of that
 * @barrel: m, how long that is, from the breech face to the muzzle
 * @grip: Pa that it takes to press the bullet into the barrel
 * @varies: how much the charge differs from one to the next: the standard deviation, by it
 *
 * One cartridge, by published numbers.  @gas is what sets recoil, flash and heat; it is
 * fitted to those numbers like the rest, and nothing to load a cartridge by.
 *
 * Since: 0.52
 */
struct _LrgCartridgeSpec
{
	gdouble         bore;
	gdouble         bullet_mass;
	guint           n_pellets;
	gdouble         seated;
	gdouble         case_length;
	gdouble         case_width;
	gdouble         case_mass;
	LrgCartridgeRim rim;
	gdouble         room;
	gdouble         gas;
	gdouble         pressure;
	gdouble         speed;
	gdouble         barrel;
	gdouble         grip;
	gdouble         varies;
};

/**
 * lrg_cartridge_spec_init:
 * @spec: (out caller-allocates): a cartridge
 * @kind: which
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_cartridge_spec_init (LrgCartridgeSpec *spec,
                              LrgCartridgeKind  kind);

/**
 * lrg_cartridge_spec_check:
 * @spec: a cartridge
 * @error: return location for an error
 *
 * Returns: whether there can be such a one (%LRG_FIREARM_ERROR_SPEC)
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cartridge_spec_check (const LrgCartridgeSpec  *spec,
                                   GError                 **error);

#define LRG_TYPE_CARTRIDGE (lrg_cartridge_get_type ())

/**
 * LrgCartridge:
 *
 * A kind of cartridge.  It never changes once it is made, so all of a magazine may be the
 * same one.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCartridge, lrg_cartridge, LRG, CARTRIDGE, GObject)

/**
 * lrg_cartridge_new:
 * @spec: a cartridge
 * @error: return location for an error
 *
 * Looks for the way it burns that gives the published pressure, and the published speed as
 * nearly as there is one.  That takes some milliseconds.
 *
 * Returns: (transfer full) (nullable): the cartridge, or %NULL when there can be no such one
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgCartridge * lrg_cartridge_new (const LrgCartridgeSpec  *spec,
                                  GError                 **error);

/**
 * lrg_cartridge_with_bullet:
 * @self: an #LrgCartridge
 * @grains: what its bullet shall weigh, each pellet of many; 0 for as much as now
 * @speed: m/s out of its test barrel; 0 for what follows from the weight
 * @error: return location for an error
 *
 * The same cartridge with a heavier, lighter, faster or slower bullet.  Without @speed the
 * charge burns so that the highest pressure stays what it is, as loads of one cartridge are
 * made: a heavier bullet comes out slower, with about the same energy.
 *
 * Returns: (transfer full) (nullable): the cartridge, or %NULL when there can be no such one
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
LrgCartridge * lrg_cartridge_with_bullet (LrgCartridge  *self,
                                          gdouble        grains,
                                          gdouble        speed,
                                          GError       **error);

/**
 * lrg_cartridge_new_from_data:
 * @data: the text of a *.cartridge.yaml
 * @length: its length, or -1
 * @source: (nullable): what errors call it
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the cartridge, or %NULL (%LRG_FIREARM_ERROR)
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgCartridge * lrg_cartridge_new_from_data (const gchar  *data,
                                            gssize        length,
                                            const gchar  *source,
                                            GError      **error);

/**
 * lrg_cartridge_new_from_file:
 * @path: a *.cartridge.yaml
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the cartridge, or %NULL
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgCartridge * lrg_cartridge_new_from_file (const gchar  *path,
                                            GError      **error);

/**
 * lrg_cartridge_find:
 * @name: a kind that the engine knows (`45-acp`), a file, or the name of one in a folder
 *   `cartridges` of the project or the engine (`45-acp-jhp`)
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the cartridge, or %NULL
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgCartridge * lrg_cartridge_find (const gchar  *name,
                                   GError      **error);

/**
 * lrg_cartridge_list:
 *
 * The kinds that #LrgCartridgeKind has are not in it.
 *
 * Returns: (transfer full) (array zero-terminated=1): names of files that
 *   lrg_cartridge_find() knows
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_cartridge_list (void);

/**
 * lrg_cartridge_get_projectile:
 * @self: an #LrgCartridge
 *
 * Returns: (transfer none) (nullable): what it shoots, when its file says it
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgProjectile * lrg_cartridge_get_projectile (LrgCartridge *self);

/**
 * lrg_cartridge_get_name:
 * @self: an #LrgCartridge
 *
 * Returns: (nullable): what its file calls it
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_cartridge_get_name (LrgCartridge *self);

/**
 * lrg_cartridge_get_spec:
 * @self: an #LrgCartridge
 * @out: (out caller-allocates): what it is like
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_cartridge_get_spec (LrgCartridge     *self,
                             LrgCartridgeSpec *out);

/**
 * LrgCartridgePiece:
 * @LRG_CARTRIDGE_PIECE_CASE: the metal of the case; of a shell its head
 * @LRG_CARTRIDGE_PIECE_HULL: the plastic of a shell, folded shut in front
 * @LRG_CARTRIDGE_PIECE_OPEN: the same after it was fired
 * @LRG_CARTRIDGE_PIECE_BULLET: what looks out of the case
 * @LRG_CARTRIDGE_PIECE_TIP: the paint on the front of a bullet, that says what it is (Since: 0.55)
 * @LRG_CARTRIDGE_PIECE_LINK: what holds it to the next one of a belt, which is on its right
 *   (Since: 0.55)
 *
 * What a cartridge is seen as.
 *
 * Since: 0.52
 */
typedef enum
{
	LRG_CARTRIDGE_PIECE_CASE,
	LRG_CARTRIDGE_PIECE_HULL,
	LRG_CARTRIDGE_PIECE_OPEN,
	LRG_CARTRIDGE_PIECE_BULLET,
	LRG_CARTRIDGE_PIECE_TIP,
	LRG_CARTRIDGE_PIECE_LINK
} LrgCartridgePiece;

LRG_AVAILABLE_IN_ALL
GType lrg_cartridge_piece_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CARTRIDGE_PIECE (lrg_cartridge_piece_get_type ())

/**
 * lrg_cartridge_make_mesh:
 * @self: an #LrgCartridge
 * @piece: which piece of it
 *
 * Turned on a lathe by its sizes: the head is at the origin, and it looks along -Z, as
 * guns do.  A fired case is hollow.
 *
 * Returns: (transfer full) (nullable): the mesh; %NULL for a piece that it does not have
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_cartridge_make_mesh (LrgCartridge      *self,
                                       LrgCartridgePiece  piece);

typedef struct _LrgInteriorSetup LrgInteriorSetup;

/**
 * LrgInteriorSetup:
 * @barrel: m from the breech face to the muzzle
 * @port: m from the breech face to a hole that gas is taken from; 0 for none
 * @gap: m² that gas gets away through between cylinder and barrel
 * @strength: 1 for a cartridge as it should be; less for one that is damp or badly made
 * @drag: Pa more that the bullet rubs with: a fouled or a rough barrel
 * @block: kg that stand in the barrel before the bullet: water, sand, a bullet that stuck
 * @wall: K of the inside of the barrel
 *
 * What a cartridge is fired in.  lrg_interior_setup_init() gives a clean, cold barrel.
 *
 * Since: 0.52
 */
struct _LrgInteriorSetup
{
	gdouble barrel;
	gdouble port;
	gdouble gap;
	gdouble strength;
	gdouble drag;
	gdouble block;
	gdouble wall;
};

/**
 * lrg_interior_setup_init:
 * @setup: (out caller-allocates): a barrel
 * @barrel: m from the breech face to the muzzle
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_interior_setup_init (LrgInteriorSetup *setup,
                              gdouble           barrel);

typedef struct _LrgInteriorShot LrgInteriorShot;

/**
 * LrgInteriorShot:
 * @speed: m/s that the bullet leaves with; 0 when it stuck
 * @time: s from the primer until then
 * @peak: Pa, the highest pressure
 * @port: Pa at the port as the bullet goes by, 0 without one
 * @port_time: s from then until the muzzle is open: that long gas is pressed through it
 * @muzzle: Pa behind the bullet as it leaves: what makes the blast
 * @hot: K of the gas then
 * @burnt: 0 to 1 of the charge that burnt inside; the rest burns before the muzzle
 * @heat: J that the barrel has taken
 * @stuck: whether the bullet is still in the barrel
 * @where: m from the breech face to its base when it is
 * @push: N s that the gun is pushed back with, by the bullet and the gas after it
 *
 * What came of it.
 *
 * Since: 0.52
 */
struct _LrgInteriorShot
{
	gdouble  speed;
	gdouble  time;
	gdouble  peak;
	gdouble  port;
	gdouble  port_time;
	gdouble  muzzle;
	gdouble  hot;
	gdouble  burnt;
	gdouble  heat;
	gboolean stuck;
	gdouble  where;
	gdouble  push;
};

typedef struct _LrgInteriorPoint LrgInteriorPoint;

/**
 * LrgInteriorPoint:
 * @time: s
 * @pressure: Pa
 * @travel: m that the bullet has gone
 * @speed: m/s
 *
 * A moment of a shot inside the barrel.
 *
 * Since: 0.52
 */
struct _LrgInteriorPoint
{
	gdouble time;
	gdouble pressure;
	gdouble travel;
	gdouble speed;
};

/**
 * lrg_interior_fire:
 * @cartridge: an #LrgCartridge
 * @setup: what it is fired in
 * @out: (out caller-allocates): what came of it
 *
 * The same always gives the same, on every machine.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_interior_fire (LrgCartridge           *cartridge,
                        const LrgInteriorSetup *setup,
                        LrgInteriorShot        *out);

/**
 * lrg_interior_get_curve:
 * @cartridge: an #LrgCartridge
 * @setup: what it is fired in
 * @most: how many points at the most
 *
 * The pressure over time, as a test barrel records it.
 *
 * Returns: (transfer full) (element-type LrgInteriorPoint): points evenly in time
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
GArray * lrg_interior_get_curve (LrgCartridge           *cartridge,
                                 const LrgInteriorSetup *setup,
                                 guint                   most);

G_END_DECLS
