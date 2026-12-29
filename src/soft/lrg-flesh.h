/* lrg-flesh.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFlesh: fat and muscle between the bones and the skin of somebody.  They come later
 * than the bones, swing, are pressed flat and take a part of a fall.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../animation/lrg-rig.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-ragdoll.h"
#include "../substance/lrg-anatomy.h"
#include "lrg-soft-world.h"

G_BEGIN_DECLS

typedef struct _LrgFleshPad LrgFleshPad;

/**
 * LrgFleshPad:
 * @region: (transfer none): the region of the #LrgAnatomy: "belly", "thigh.L", "cheek.R"
 * @bone: number of the bone it sits on
 * @rest: (array fixed-size=3): the skin over its middle, on the body as it was made
 * @normal: (array fixed-size=3): out of the body there
 * @fat: m of fat
 * @muscle: m of muscle, and of what lies behind the wall of the belly
 * @area: m2 of skin
 * @mass: kg of flesh below it
 * @frequency: Hz it swings with along the skin
 * @dies: 1/s its swing dies away with
 * @moved: (array fixed-size=3): m the skin is from its place, on the body as it was made
 * @pressed: share of its thickness that is gone: 0 to 1
 * @force: N something presses it with
 * @touches: whether something touches it
 *
 * One column of flesh, from the bone to the skin.
 *
 * Since: 0.45
 */
struct _LrgFleshPad
{
	const gchar *region;
	guint        bone;
	gfloat       rest[3];
	gfloat       normal[3];
	gfloat       fat;
	gfloat       muscle;
	gfloat       area;
	gfloat       mass;
	gfloat       frequency;
	gfloat       dies;
	gfloat       moved[3];
	gfloat       pressed;
	gfloat       force;
	gboolean     touches;
};

LRG_AVAILABLE_IN_ALL
GType lrg_flesh_pad_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FLESH_PAD (lrg_flesh_pad_get_type ())

/**
 * lrg_flesh_pad_copy:
 * @self: an #LrgFleshPad
 *
 * Returns: (transfer full): another one like it
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgFleshPad * lrg_flesh_pad_copy (const LrgFleshPad *self);

/**
 * lrg_flesh_pad_free:
 * @self: (transfer full): an #LrgFleshPad
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_flesh_pad_free (LrgFleshPad *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgFleshPad, lrg_flesh_pad_free)

#define LRG_TYPE_FLESH (lrg_flesh_get_type ())

/**
 * LrgFlesh:
 *
 * Columns of fat and muscle over the bones of somebody.  Each swings as the lowest swing of
 * a layer that is fast to the bone and free at the skin, pulls at its neighbours, and is
 * pressed by whatever comes nearer to the bone than the skin is.  Its mass is a part of that
 * of the body and never added to it.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFlesh, lrg_flesh, LRG, FLESH, GObject)

/**
 * lrg_flesh_new:
 * @rig: the bones of a person
 * @mass: kg of all of the body
 * @female: 0 for a man's body, 1 for a woman's
 * @error: (nullable): return location for a #GError
 *
 * How thick fat is follows from sex and body mass index, by what was measured of some 2000
 * people; how thick muscle is from where #LrgAnatomy has the bones.
 *
 * Returns: (transfer full) (nullable): a new #LrgFlesh, or %NULL when the bones are none of
 *   a person's
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgFlesh * lrg_flesh_new (LrgRig   *rig,
                          gdouble   mass,
                          gdouble   female,
                          GError  **error);

/**
 * lrg_flesh_get_fat_thickness:
 * @place: "belly", "thigh", "calf", "hip", "seat", "arm", "forearm", "chest" or "cheek"
 * @bmi: kg by m2
 * @female: 0 for a man, 1 for a woman
 *
 * Returns: m of fat under the skin that people of that build have there, on average; 0 for
 *   a place it does not know
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_flesh_get_fat_thickness (const gchar *place,
                                     gdouble      bmi,
                                     gdouble      female);

/**
 * lrg_flesh_list_settings:
 *
 * Returns: (transfer none) (array zero-terminated=1): the names of all constants
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_flesh_list_settings (void);

/**
 * lrg_flesh_describe_setting:
 * @name: a constant
 * @out_unit: (out) (optional) (transfer none): its unit
 * @out_real: (out) (optional): its value in nature, which it has at first
 *
 * Returns: (transfer none) (nullable): what it means, and where it is from; %NULL when
 *   there is none of that name
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_flesh_describe_setting (const gchar  *name,
                                          const gchar **out_unit,
                                          gdouble      *out_real);

/**
 * lrg_flesh_set_setting:
 * @self: an #LrgFlesh
 * @name: a constant
 * @value: in its unit
 *
 * Returns: %FALSE when there is none of that name
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flesh_set_setting (LrgFlesh    *self,
                                const gchar *name,
                                gdouble      value);

/**
 * lrg_flesh_get_setting:
 * @self: an #LrgFlesh
 * @name: a constant
 *
 * Returns: its value, %NAN when there is none of that name
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_flesh_get_setting (LrgFlesh    *self,
                               const gchar *name);

/**
 * lrg_flesh_set_tension:
 * @self: an #LrgFlesh
 * @region: (nullable): a region, with `*` for any letters: "thigh.*"; %NULL: all
 * @tension: 0 limp to 1 as tense as can be
 *
 * A tensed muscle is stiffer; fat is not.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_flesh_set_tension (LrgFlesh    *self,
                            const gchar *region,
                            gdouble      tension);

/**
 * lrg_flesh_get_n_pads:
 * @self: an #LrgFlesh
 *
 * Returns: how many columns there are
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
guint lrg_flesh_get_n_pads (LrgFlesh *self);

/**
 * lrg_flesh_get_pad:
 * @self: an #LrgFlesh
 * @pad: 0 to one less than there are
 * @out_pad: (out caller-allocates): how it is now
 *
 * Returns: %FALSE when there is no such column
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flesh_get_pad (LrgFlesh    *self,
                            guint        pad,
                            LrgFleshPad *out_pad);

/**
 * lrg_flesh_get_pad_position:
 * @self: an #LrgFlesh
 * @pad: 0 to one less than there are
 * @out_position: (out caller-allocates) (array fixed-size=3): the skin over its middle, in the
 *   world, as the last step left it
 *
 * Returns: %FALSE when there is no such column
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flesh_get_pad_position (LrgFlesh *self,
                                     guint     pad,
                                     gfloat   *out_position);

/**
 * lrg_flesh_find_pad:
 * @self: an #LrgFlesh
 * @rest: (array fixed-size=3): a place on the body as it was made
 *
 * Returns: the nearest column
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
guint lrg_flesh_find_pad (LrgFlesh     *self,
                          const gfloat *rest);

/**
 * lrg_flesh_get_mass:
 * @self: an #LrgFlesh
 *
 * Returns: kg of flesh that can swing; they are a part of the mass of the body
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_flesh_get_mass (LrgFlesh *self);

/**
 * lrg_flesh_set_ragdoll:
 * @self: an #LrgFlesh
 * @ragdoll: (nullable): the body in physics, in its world, of the bones of the same rig
 *
 * While there is one, it is the bones: flesh is swung by its parts and pushes them, and what
 * lies on the ground lies on its flesh.  The hard shapes of the parts become smaller for that
 * time, to what is left of a limb when its flesh is pressed as flat as it gets.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_flesh_set_ragdoll (LrgFlesh   *self,
                            LrgRagdoll *ragdoll);

/**
 * lrg_flesh_set_soft_world:
 * @self: an #LrgFlesh
 * @world: (nullable): the cushions, mattresses and balls it may lie on
 *
 * Against them flesh is pressed for its looks: how deep somebody sinks in is worked out by
 * @world with the bones, whose shapes are then as large as without flesh.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_flesh_set_soft_world (LrgFlesh     *self,
                               LrgSoftWorld *world);

/**
 * lrg_flesh_step:
 * @self: an #LrgFlesh
 * @palette: (array length=n_bones) (nullable): 16 numbers for each bone, a column after the
 *   other: from the body as it was made to the world; %NULL with a ragdoll
 * @n_bones: how many
 * @world: (nullable): the bodies that may press it; those of a ragdoll are taken from its own
 * @dt: s since the last time
 *
 * With a ragdoll it belongs right before each step of the world: what flesh gives its bones
 * and the bodies that press it goes in there.  Without one flesh only follows and looks so:
 * nobody is pushed by it.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_flesh_step (LrgFlesh         *self,
                     const gfloat     *palette,
                     guint             n_bones,
                     LrgDynamicsWorld *world,
                     gdouble           dt);

/**
 * lrg_flesh_settle:
 * @self: an #LrgFlesh
 *
 * Puts all of it where it belongs, at rest: after somebody was set down elsewhere.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_flesh_settle (LrgFlesh *self);

/**
 * lrg_flesh_is_quiet:
 * @self: an #LrgFlesh
 *
 * Returns: whether nothing touches it and nothing swings by more than a tenth of a
 *   millimetre
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flesh_is_quiet (LrgFlesh *self);

/**
 * lrg_flesh_hit:
 * @self: an #LrgFlesh
 * @at: (array fixed-size=3): where, on the body as it was made
 * @impulse: (array fixed-size=3): N s, along the axes of the body as it was made
 *
 * A blow by something that is no body in physics, a bullet or a stick: a wave goes through
 * the flesh.  Of itself this moves nobody: what the flesh swings with comes from the bone and
 * goes back to it.  Push the ragdoll by the same impulse, as lrg_living_body_push() does:
 * then the flesh has its share of it first, the bone all of it in the end, and none of it is
 * there twice.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_flesh_hit (LrgFlesh     *self,
                    const gfloat *at,
                    const gfloat *impulse);

/**
 * lrg_flesh_add_presser:
 * @self: an #LrgFlesh
 * @shape: a capsule for a hand, a box for a strap, anything
 * @matrix: (array fixed-size=16): its place in the world, by columns, without a scale
 *
 * Something that presses it and is no body in physics: the hand of somebody who is animated,
 * a strap, a seat belt.
 *
 * Returns: a number for it, never 0
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
guint lrg_flesh_add_presser (LrgFlesh        *self,
                             LrgPhysicsShape *shape,
                             const gfloat    *matrix);

/**
 * lrg_flesh_move_presser:
 * @self: an #LrgFlesh
 * @presser: its number
 * @matrix: (array fixed-size=16): where it is now
 *
 * Returns: %FALSE when it is gone
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flesh_move_presser (LrgFlesh     *self,
                                 guint         presser,
                                 const gfloat *matrix);

/**
 * lrg_flesh_get_presser_push:
 * @self: an #LrgFlesh
 * @presser: its number
 * @out_push: (out caller-allocates) (array fixed-size=3): N on it in the last step
 *
 * Returns: %FALSE when it is gone
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flesh_get_presser_push (LrgFlesh *self,
                                     guint     presser,
                                     gfloat   *out_push);

/**
 * lrg_flesh_remove_presser:
 * @self: an #LrgFlesh
 * @presser: its number
 *
 * Returns: %FALSE when it was gone
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flesh_remove_presser (LrgFlesh *self,
                                   guint     presser);

/**
 * lrg_flesh_move_points:
 * @self: an #LrgFlesh
 * @rest: (array length=n_floats): x, y and z of places on or over the skin of the body as it
 *   was made: skin, clothes, cards of a beard
 * @out_moved: (out caller-allocates) (array length=n_floats): where flesh has them, still on
 *   the body as it was made: bones come after it
 * @n_floats: three for each place
 * @swell: 1: also as much fatter or thinner than the engine's own body, of 75 kg at 1.76 m, as
 *   this one is; 0: the mesh is drawn that way already
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_flesh_move_points (LrgFlesh     *self,
                            const gfloat *rest,
                            gfloat       *out_moved,
                            guint         n_floats,
                            gdouble       swell);

/**
 * lrg_flesh_save:
 * @self: an #LrgFlesh
 *
 * Returns: (transfer full): how all of it is, as bytes
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_flesh_save (LrgFlesh *self);

/**
 * lrg_flesh_load:
 * @self: an #LrgFlesh of the same bones and build
 * @data: from lrg_flesh_save()
 * @error: (nullable): return location for a #GError
 *
 * Returns: %FALSE with @error set when these are not its bytes; then nothing has changed
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flesh_load (LrgFlesh  *self,
                         GBytes    *data,
                         GError   **error);

G_END_DECLS
