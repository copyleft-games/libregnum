/* lrg-anatomy.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAnatomy: a body as a small set of volumes that follow its skeleton: skin, fat,
 * muscle, bones, large vessels and organs, coarse and by published proportions.
 * LrgOutfit: what is worn over it, layer by layer.  A shot goes through both and
 * leaves an LrgWoundTrack.  For games; no medical use.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../animation/lrg-rig.h"
#include "lrg-failure.h"
#include "lrg-layers.h"
#include "lrg-wound-settings.h"

G_BEGIN_DECLS

/**
 * LRG_ANATOMY_ERROR:
 *
 * Error domain of files of bodies and outfits.
 *
 * Since: 0.38
 */
#define LRG_ANATOMY_ERROR (lrg_anatomy_error_quark ())

/**
 * LrgAnatomyError:
 * @LRG_ANATOMY_ERROR_PARSE: a file that makes no sense; the message says where
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_ANATOMY_ERROR_PARSE
} LrgAnatomyError;

/**
 * lrg_anatomy_error_quark:
 *
 * Returns: the domain of errors in files of bodies and clothes
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GQuark lrg_anatomy_error_quark (void);

/**
 * LrgTissue:
 * @LRG_TISSUE_NONE: outside
 * @LRG_TISSUE_SKIN: skin
 * @LRG_TISSUE_FAT: fat below it
 * @LRG_TISSUE_MUSCLE: muscle, and all that has no name here
 * @LRG_TISSUE_BONE: hard bone
 * @LRG_TISSUE_ARTERY: a large artery
 * @LRG_TISSUE_VEIN: a large vein
 * @LRG_TISSUE_HEART: the heart
 * @LRG_TISSUE_LUNG: a lung: mostly air
 * @LRG_TISSUE_LIVER: the liver, and what bleeds like it
 * @LRG_TISSUE_BRAIN: the brain
 *
 * What a bullet can meet in a body.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_TISSUE_NONE,
	LRG_TISSUE_SKIN,
	LRG_TISSUE_FAT,
	LRG_TISSUE_MUSCLE,
	LRG_TISSUE_BONE,
	LRG_TISSUE_ARTERY,
	LRG_TISSUE_VEIN,
	LRG_TISSUE_HEART,
	LRG_TISSUE_LUNG,
	LRG_TISSUE_LIVER,
	LRG_TISSUE_BRAIN
} LrgTissue;

LRG_AVAILABLE_IN_ALL
GType lrg_tissue_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TISSUE (lrg_tissue_get_type ())

/**
 * LRG_N_TISSUES:
 *
 * How many kinds of #LrgTissue there are, with none.
 *
 * Since: 0.38
 */
#define LRG_N_TISSUES (11)

/* ------------------------------------------------------------------ */
/* What is worn                                                        */
/* ------------------------------------------------------------------ */

#define LRG_TYPE_OUTFIT (lrg_outfit_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgOutfit, lrg_outfit, LRG, OUTFIT, GObject)

/**
 * lrg_outfit_new:
 *
 * Returns: (transfer full): nothing on
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgOutfit * lrg_outfit_new (void);

/**
 * lrg_outfit_new_from_data:
 * @data: YAML text, a `.outfit.yaml`
 * @length: bytes, or -1
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): what is worn
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgOutfit * lrg_outfit_new_from_data (const gchar  *data,
                                      gssize        length,
                                      GError      **error);

/**
 * lrg_outfit_new_from_file:
 * @path: (type filename): an `.outfit.yaml`
 * @error: (nullable): return location for an error
 *
 * Returns: (transfer full) (nullable): what is worn
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgOutfit * lrg_outfit_new_from_file (const gchar  *path,
                                      GError      **error);

/**
 * lrg_outfit_add:
 * @self: an #LrgOutfit
 * @name: what it is called: "shirt"
 * @layers: its materials from the outside in, as lrg_layers_new_from_text() reads them:
 *   "waxed-cotton 0.5 mm, cotton 0.2 mm"
 * @covers: the regions of the body it covers, with blanks between; "upper-arm*" is both
 *   sides, "*" all
 * @part: (nullable): the part of the #LrgPerson that shows it; %NULL when it is not seen
 * @error: (nullable): return location for a #GError
 *
 * Puts something on, over all that is there.
 *
 * Returns: its number, 0 for what is on the skin; -1 with @error set
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gint lrg_outfit_add (LrgOutfit    *self,
                     const gchar  *name,
                     const gchar  *layers,
                     const gchar  *covers,
                     const gchar  *part,
                     GError      **error);

/**
 * lrg_outfit_get_n:
 * @self: an #LrgOutfit
 *
 * Returns: how many garments
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_outfit_get_n (LrgOutfit *self);

LRG_AVAILABLE_IN_ALL
const gchar * lrg_outfit_get_name (LrgOutfit *self,
                                   guint      garment);

LRG_AVAILABLE_IN_ALL
const gchar * lrg_outfit_get_part (LrgOutfit *self,
                                   guint      garment);

LRG_AVAILABLE_IN_ALL
LrgLayers * lrg_outfit_get_layers (LrgOutfit *self,
                                   guint      garment);

/**
 * lrg_outfit_covers:
 * @self: an #LrgOutfit
 * @garment: a number
 * @region: a region of a body
 *
 * Returns: whether it lies over it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_outfit_covers (LrgOutfit   *self,
                            guint        garment,
                            const gchar *region);

/* ------------------------------------------------------------------ */
/* What a shot did                                                     */
/* ------------------------------------------------------------------ */

/**
 * LrgWoundOutcome:
 * @LRG_WOUND_OUTCOME_STOPPED: what is worn stopped it
 * @LRG_WOUND_OUTCOME_BRUISE: it was too slow for the skin
 * @LRG_WOUND_OUTCOME_GRAZE: along the skin, never deep
 * @LRG_WOUND_OUTCOME_LODGED: it is in there
 * @LRG_WOUND_OUTCOME_THROUGH: it came out again
 * @LRG_WOUND_OUTCOME_CLOSED: a blow broke something under skin that held: it bleeds inside
 *   only.  Since: 0.50.1
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_WOUND_OUTCOME_STOPPED,
	LRG_WOUND_OUTCOME_BRUISE,
	LRG_WOUND_OUTCOME_GRAZE,
	LRG_WOUND_OUTCOME_LODGED,
	LRG_WOUND_OUTCOME_THROUGH,
	LRG_WOUND_OUTCOME_CLOSED
} LrgWoundOutcome;

LRG_AVAILABLE_IN_ALL
GType lrg_wound_outcome_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WOUND_OUTCOME (lrg_wound_outcome_get_type ())

/**
 * LRG_WOUND_NAME_SIZE:
 *
 * Bytes of a name in an #LrgWoundTrack, with the zero.
 *
 * Since: 0.38
 */
#define LRG_WOUND_NAME_SIZE (32)

typedef struct _LrgWoundTrack LrgWoundTrack;

/**
 * LrgWoundTrack:
 * @outcome: how it went
 * @region: (array fixed-size=32) (element-type gchar): where: "upper-arm.L"
 * @bone_in: number of the bone of the rig the way in moves with, -1 without a rig
 * @bone_out: the same of the way out
 * @entry: (array fixed-size=3): where it went in, in the world
 * @entry_rest: (array fixed-size=3): the same on the body as it was made
 * @entry_normal: (array fixed-size=3): out of the body there, on the body as it was made
 * @exit: (array fixed-size=3): where it came out, or stopped
 * @exit_rest: (array fixed-size=3): the same on the body as it was made
 * @exit_normal: (array fixed-size=3): out of the body there, on the body as it was made
 * @direction: (array fixed-size=3): the way it flew, on the body as it was made at @entry
 * @speed_in: m/s it came with
 * @speed_skin: m/s after what is worn, at the skin
 * @speed_out: m/s behind all of it; 0 when it stayed
 * @depth: m from the way in to the end or the way out
 * @through: (array fixed-size=11): m of each #LrgTissue on its way
 * @energy_worn: J that what is worn took, on both sides
 * @energy_body: J that the body took
 * @energy_out: J it left with
 * @hole_in: m, radius of the hole in the skin where it went in
 * @hole_out: m, the same where it came out; 0 without
 * @yaw_out: radians it was turned by at the end
 * @dent: m a vest was pressed in where it stopped the shot
 * @garments_in: how many pieces of clothing have a hole in front
 * @garments_out: and behind
 * @stopped_by: number of the garment that stopped it, -1
 * @broke: the bullet broke up
 * @bone_hit: it went into bone
 * @artery: (array fixed-size=32) (element-type gchar): name of the largest that was hit, or ""
 * @artery_radius: m of it
 * @artery_opening: m2 that are open in arteries
 * @vein: (array fixed-size=32) (element-type gchar): name of the largest that was hit, or ""
 * @vein_opening: m2 that are open in veins
 * @torn: m2 of the wall of the way through muscle, fat and skin
 * @organ_torn: m2 through liver, lung and the like
 * @trunk: it bleeds into chest, belly or head
 * @mass_out: kg of the bullet that are left
 * @lie_in: (array fixed-size=3): m from the middle of the way in to where its end is, on
 *   the body as it was made, when the bullet did not come nose first; else 0
 * @lie_out: (array fixed-size=3): the same where it came out
 *
 * The way of a bullet through somebody.  @energy_worn, @energy_body and @energy_out add
 * up to what it came with.
 *
 * Since: 0.38
 */
struct _LrgWoundTrack
{
	LrgWoundOutcome outcome;
	gchar           region[LRG_WOUND_NAME_SIZE];
	gint            bone_in;
	gint            bone_out;
	gfloat          entry[3];
	gfloat          entry_rest[3];
	gfloat          entry_normal[3];
	gfloat          exit[3];
	gfloat          exit_rest[3];
	gfloat          exit_normal[3];
	gfloat          direction[3];
	gdouble         speed_in;
	gdouble         speed_skin;
	gdouble         speed_out;
	gdouble         depth;
	gdouble         through[LRG_N_TISSUES];
	gdouble         energy_worn;
	gdouble         energy_body;
	gdouble         energy_out;
	gdouble         hole_in;
	gdouble         hole_out;
	gdouble         yaw_out;
	gdouble         dent;
	guint           garments_in;
	guint           garments_out;
	gint            stopped_by;
	gboolean        broke;
	gboolean        bone_hit;
	gchar           artery[LRG_WOUND_NAME_SIZE];
	gdouble         artery_radius;
	gdouble         artery_opening;
	gchar           vein[LRG_WOUND_NAME_SIZE];
	gdouble         vein_opening;
	gdouble         torn;
	gdouble         organ_torn;
	gboolean        trunk;
	gdouble         mass_out;
	gfloat          lie_in[3];
	gfloat          lie_out[3];
};

LRG_AVAILABLE_IN_ALL
GType lrg_wound_track_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WOUND_TRACK (lrg_wound_track_get_type ())

/**
 * lrg_wound_track_copy:
 * @self: an #LrgWoundTrack
 *
 * Returns: (transfer full): the same again
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgWoundTrack * lrg_wound_track_copy (const LrgWoundTrack *self);

/**
 * lrg_wound_track_free:
 * @self: (transfer full): an #LrgWoundTrack
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_wound_track_free (LrgWoundTrack *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgWoundTrack, lrg_wound_track_free)

/**
 * lrg_wound_track_describe:
 * @self: an #LrgWoundTrack
 *
 * Returns: (transfer full): what happened, in a sentence with numbers
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_wound_track_describe (const LrgWoundTrack *self);

/* ------------------------------------------------------------------ */
/* The body                                                            */
/* ------------------------------------------------------------------ */

#define LRG_TYPE_ANATOMY (lrg_anatomy_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAnatomy, lrg_anatomy, LRG, ANATOMY, GObject)

/**
 * lrg_anatomy_new:
 *
 * The engine's own: a grown up person of 1.76 m and 75 kg.
 *
 * Returns: (transfer full): a new #LrgAnatomy
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgAnatomy * lrg_anatomy_new (void);

/**
 * lrg_anatomy_new_from_data:
 * @data: YAML text, an `.anatomy.yaml`
 * @length: bytes, or -1
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): a new #LrgAnatomy
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgAnatomy * lrg_anatomy_new_from_data (const gchar  *data,
                                        gssize        length,
                                        GError      **error);

/**
 * lrg_anatomy_new_from_file:
 * @path: (type filename): an `.anatomy.yaml`
 * @error: (nullable): return location for an error
 *
 * Returns: (transfer full) (nullable): a body
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgAnatomy * lrg_anatomy_new_from_file (const gchar  *path,
                                        GError      **error);

/**
 * lrg_anatomy_get_default_data:
 *
 * Returns: (transfer none): the file of lrg_anatomy_new(), to begin one's own with
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_anatomy_get_default_data (void);

/**
 * lrg_anatomy_fit:
 * @self: an #LrgAnatomy
 * @rig: the bones of somebody
 *
 * Lays its volumes along the bones of @rig: each keeps its place beside its bone, and
 * is as much larger as the bone is longer.  Volumes whose bones it does not have go.
 *
 * Returns: how many volumes found their bone
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_anatomy_fit (LrgAnatomy *self,
                       LrgRig     *rig);

/**
 * lrg_anatomy_get_mass:
 * @self: an #LrgAnatomy
 *
 * Returns: kg
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_anatomy_get_mass (LrgAnatomy *self);

/**
 * lrg_anatomy_get_height:
 * @self: an #LrgAnatomy
 *
 * Returns: m
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_anatomy_get_height (LrgAnatomy *self);

/**
 * lrg_anatomy_get_tissue_at:
 * @self: an #LrgAnatomy
 * @rest: (array fixed-size=3): a place on the body as it was made
 * @region: (out) (optional) (transfer none): which region it is in
 *
 * Returns: what is there
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgTissue lrg_anatomy_get_tissue_at (LrgAnatomy   *self,
                                     const gfloat *rest,
                                     const gchar **region);

/**
 * lrg_anatomy_shoot:
 * @self: an #LrgAnatomy
 * @outfit: (nullable): what is worn
 * @settings: (nullable): constants of the laws
 * @palette: (nullable) (array): 16 numbers for each bone of the rig it was fitted to, a
 *   column after the other: from the body as it was made to the world; %NULL when it
 *   stands there as it was made
 * @n_bones: how many
 * @from: (array fixed-size=3): where the bullet is, m
 * @direction: (array fixed-size=3): where it flies
 * @load: the bullet: mass, diameter, length, front, strength and speed
 *
 * Sends a bullet through.  One that comes out of an arm may go into the chest: each way
 * in is a track of its own.
 *
 * Returns: (transfer full) (element-type LrgWoundTrack): the tracks, the first one
 *   first; empty for a miss
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GArray * lrg_anatomy_shoot (LrgAnatomy       *self,
                            LrgOutfit        *outfit,
                            LrgWoundSettings *settings,
                            const gfloat     *palette,
                            guint             n_bones,
                            const gfloat     *from,
                            const gfloat     *direction,
                            const LrgLoad    *load);

/**
 * lrg_anatomy_injure:
 * @self: an #LrgAnatomy
 * @region: where: "head", "chest", "thigh.L"
 * @severity: how bad, 0 to 1: 1 is an injury that is called serious
 * @out: (out caller-allocates): the wound, for lrg_bleeding_add_wound() or
 *   lrg_wound_component_add_track()
 *
 * What a blow does, of a wheel, a dashboard or a floor.  The skin of a head splits, and
 * bleeds outside.  In a chest ribs break, and in a limb its bone, under skin that holds
 * (%LRG_WOUND_OUTCOME_CLOSED).  A thigh loses up to 1.2 l into itself, as trauma courses
 * teach, other limbs by their size, a trunk 0.6 l.
 *
 * Returns: %FALSE when there is no such region, or @severity is not above 0
 *
 * Since: 0.50.1
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_anatomy_injure (LrgAnatomy    *self,
                             const gchar   *region,
                             gdouble        severity,
                             LrgWoundTrack *out);

/**
 * lrg_load_go_through_liquid:
 * @self: a bullet; it comes out slower, and lighter when it broke
 * @settings: (nullable): constants of the laws
 * @density: kg/m3 of the liquid
 * @length: m of it
 * @yaw: (inout) (optional): radians it is turned by; some 0.02 in the air
 *
 * lrg_load_go_through_tissue() for something that only has to be thrown aside: a rifle bullet
 * turns and breaks within half a metre of water, a slow heavy one goes on.
 *
 * Returns: m it got; less than @length when it is slower than 30 m/s there
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_load_go_through_liquid (LrgLoad          *self,
                                    LrgWoundSettings *settings,
                                    gdouble           density,
                                    gdouble           length,
                                    gdouble          *yaw);

/**
 * lrg_load_get_backface:
 * @self: a bullet that armour stops
 * @weight: kg/m2 of the armour
 *
 * How deep the armour is pushed into clay behind it (backface signature; NIJ 0101.06 allows
 * 44 mm).  The bullet shares its momentum with a disc of the armour, 7 cm wide of a soft one and
 * 14 of a plate; what energy is left makes a cone whose shape stays the same, so its depth goes
 * by the third root.  Fitted to 36 mm for 9 mm at 448 m/s on 5.6 kg/m2.
 *
 * Returns: m
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_load_get_backface (const LrgLoad *self,
                               gdouble        weight);

/**
 * lrg_load_go_through_tissue:
 * @self: a bullet; it comes out slower, and lighter when it broke
 * @settings: (nullable): constants of the laws
 * @tissue: what it goes through
 * @length: m of it
 * @yaw: (inout): radians it is turned by; some 0.02 in the air, never 0
 *
 * The law alone, without a body: F = A (Cd rho v^2 / 2 + S), with an area that grows as
 * it turns.  #LRG_TISSUE_MUSCLE is 10 % gelatine.
 *
 * Returns: m it got; less than @length when it stopped
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_load_go_through_tissue (LrgLoad          *self,
                                    LrgWoundSettings *settings,
                                    LrgTissue         tissue,
                                    gdouble           length,
                                    gdouble          *yaw);

G_END_DECLS
