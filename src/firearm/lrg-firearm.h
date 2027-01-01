/* lrg-firearm.h - a kind of gun, as a file says it
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-action.h"
#include "lrg-barrel.h"
#include "lrg-cartridge.h"
#include "lrg-trajectory.h"

G_BEGIN_DECLS

/**
 * LrgFirearmMotion:
 * @LRG_FIREARM_MOTION_SLIDE: 0 closed, 1 all the way back
 * @LRG_FIREARM_MOTION_BARREL: 0 forward, 1 as far back as it goes along
 * @LRG_FIREARM_MOTION_UNLOCK: 0 locked, 1 tilted or turned open
 * @LRG_FIREARM_MOTION_HAMMER: 0 at the primer, 1 cocked
 * @LRG_FIREARM_MOTION_TRIGGER: 0 to 1
 * @LRG_FIREARM_MOTION_DRUM: turns
 * @LRG_FIREARM_MOTION_MAGAZINE: 0 in, 1 out
 * @LRG_FIREARM_MOTION_CATCH: 1 while it is held open
 * @LRG_FIREARM_MOTION_HANDLE: 0 forward, 1 pulled back: a handle that only hands move (Since: 0.55)
 * @LRG_FIREARM_MOTION_COVER: 0 shut, 1 open: the cover over a belt, while hands lay one in or take
 *   it out (Since: 0.55)
 *
 * What moves a part of a model.
 *
 * Since: 0.52
 */
typedef enum
{
	LRG_FIREARM_MOTION_SLIDE,
	LRG_FIREARM_MOTION_BARREL,
	LRG_FIREARM_MOTION_UNLOCK,
	LRG_FIREARM_MOTION_HAMMER,
	LRG_FIREARM_MOTION_TRIGGER,
	LRG_FIREARM_MOTION_DRUM,
	LRG_FIREARM_MOTION_MAGAZINE,
	LRG_FIREARM_MOTION_CATCH,
	LRG_FIREARM_MOTION_HANDLE,
	LRG_FIREARM_MOTION_COVER
} LrgFirearmMotion;

LRG_AVAILABLE_IN_ALL
GType lrg_firearm_motion_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FIREARM_MOTION (lrg_firearm_motion_get_type ())

typedef struct _LrgFirearmPart LrgFirearmPart;

/**
 * LrgFirearmPart:
 * @node: the name of the entity in the model
 * @motion: what moves it
 * @move: (array fixed-size=3): m that it goes from where it is, for all of @motion
 * @turn: (array fixed-size=3): radians that it turns, about its own origin
 * @strip: (array fixed-size=3): m that it lies away from there when the gun is taken apart
 * @step: 1 for what comes off first, 2 for what comes after that; 0 for what stays
 *
 * A part of a model that moves.
 *
 * Since: 0.52
 */
struct _LrgFirearmPart
{
	const gchar     *node;
	LrgFirearmMotion motion;
	gdouble          move[3];
	gdouble          turn[3];
	gdouble          strip[3];
	guint            step;
};

typedef struct _LrgFirearmHandling LrgFirearmHandling;

/**
 * LrgFirearmHandling:
 * @mass: kg, with an empty magazine
 * @above: m that the barrel is above the hand, or above the shoulder with a stock
 * @behind: m that its middle of mass is before the hand
 * @inertia: kg m² about an axis across
 * @sight: m that the sight is above the barrel
 * @zero: m at which it hits where it looks
 * @butt: m from the hand to the end of its stock
 * @hands: 1 or 2
 * @stock: whether it goes to the shoulder
 *
 * How it lies in the hands.
 *
 * Since: 0.52
 */
struct _LrgFirearmHandling
{
	gdouble  mass;
	gdouble  above;
	gdouble  behind;
	gdouble  inertia;
	gdouble  sight;
	gdouble  zero;
	gdouble  butt;
	guint    hands;
	gboolean stock;
};

#define LRG_TYPE_FIREARM (lrg_firearm_get_type ())

/**
 * LrgFirearm:
 *
 * A kind of gun: action, barrel, cartridge, bullet, how it lies in the hands, and how its
 * model moves.  It never changes once it is made; what happens to one gun is in its
 * #LrgAction, #LrgBarrelHeat and #LrgFirearmDirt.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFirearm, lrg_firearm, LRG, FIREARM, GObject)

/**
 * lrg_firearm_new_from_data:
 * @data: the text of a *.firearm.yaml
 * @length: its length, or -1
 * @source: (nullable): what errors call it; files that it names are looked for beside it
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the gun, or %NULL (%LRG_FIREARM_ERROR)
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgFirearm * lrg_firearm_new_from_data (const gchar  *data,
                                        gssize        length,
                                        const gchar  *source,
                                        GError      **error);

/**
 * lrg_firearm_new_from_file:
 * @path: a *.firearm.yaml
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the gun, or %NULL
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgFirearm * lrg_firearm_new_from_file (const gchar  *path,
                                        GError      **error);

/**
 * lrg_firearm_find:
 * @name: a file, or the name of one in a folder `firearms` of the project or the engine
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the gun, or %NULL
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgFirearm * lrg_firearm_find (const gchar  *name,
                               GError      **error);

/**
 * lrg_firearm_with_cartridge:
 * @self: an #LrgFirearm
 * @cartridge: another cartridge of the same size
 * @error: return location for an error
 *
 * The same gun with other cartridges: it shoots the bullet of @cartridge, and its action
 * moves by the pressure of that.
 *
 * Returns: (transfer full) (nullable): the gun, or %NULL when they do not go into its
 *   chamber (%LRG_FIREARM_ERROR_SPEC)
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgFirearm * lrg_firearm_with_cartridge (LrgFirearm    *self,
                                         LrgCartridge  *cartridge,
                                         GError       **error);

/**
 * lrg_firearm_list:
 *
 * Returns: (transfer full) (array zero-terminated=1): names that lrg_firearm_find() knows
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_firearm_list (void);

/**
 * lrg_firearm_get_name:
 * @self: an #LrgFirearm
 *
 * Returns: (nullable): what its file calls it
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_firearm_get_name (LrgFirearm *self);

/**
 * lrg_firearm_get_cartridge:
 * @self: an #LrgFirearm
 *
 * Returns: (transfer none): what it fires
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgCartridge * lrg_firearm_get_cartridge (LrgFirearm *self);

/**
 * lrg_firearm_get_action:
 * @self: an #LrgFirearm
 * @out: (out caller-allocates): its moving parts
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_firearm_get_action (LrgFirearm    *self,
                             LrgActionSpec *out);

/**
 * lrg_firearm_get_barrel:
 * @self: an #LrgFirearm
 * @out: (out caller-allocates): its barrel
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_firearm_get_barrel (LrgFirearm    *self,
                             LrgBarrelSpec *out);

/**
 * lrg_firearm_get_bullet:
 * @self: an #LrgFirearm
 * @out: (out caller-allocates): one bullet, or one pellet
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_firearm_get_bullet (LrgFirearm        *self,
                             LrgTrajectoryBody *out);

/**
 * lrg_firearm_get_handling:
 * @self: an #LrgFirearm
 * @out: (out caller-allocates): how it lies in the hands
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_firearm_get_handling (LrgFirearm         *self,
                               LrgFirearmHandling *out);

/**
 * lrg_firearm_get_sound:
 * @self: an #LrgFirearm
 *
 * Returns: the preset of #LrgShotProfile, or the file of one, that it sounds like
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_firearm_get_sound (LrgFirearm *self);

/**
 * lrg_firearm_get_tracer_every:
 * @self: an #LrgFirearm
 *
 * Returns: 1 when all of its bullets are alike, 5 when every fifth has the tracer that its file
 *   gives to bullets
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
guint lrg_firearm_get_tracer_every (LrgFirearm *self);

/**
 * lrg_firearm_is_tracer:
 * @self: an #LrgFirearm
 * @left: how many cartridges come after it
 *
 * They are counted from the end of a belt or magazine, so that it is known of each before it
 * is fired.
 *
 * Returns: whether the bullet of that cartridge has a tracer
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_firearm_is_tracer (LrgFirearm *self,
                                guint       left);

/**
 * lrg_firearm_get_part:
 * @self: an #LrgFirearm
 * @index: which
 * @out: (out caller-allocates): a part of its model; @node belongs to @self
 *
 * Returns: %FALSE after the last one
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_firearm_get_part (LrgFirearm     *self,
                               guint           index,
                               LrgFirearmPart *out);

/**
 * lrg_firearm_get_motion:
 * @self: an #LrgFirearm
 * @motion: what
 * @reading: where the parts of an action of this gun are
 *
 * Returns: 0 to 1, or turns, as #LrgFirearmMotion says
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_firearm_get_motion (LrgFirearm             *self,
                                LrgFirearmMotion        motion,
                                const LrgActionReading *reading);

G_END_DECLS
