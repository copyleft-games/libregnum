/* lrg-failure.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What happens to a thing under a load: from what it is made of, how thick it is,
 * how it is held and what hits, presses or heats it, to a dent, a hole, a crater,
 * cracks, splinters; with what is left of a projectile and what flies off.  There is
 * no scene in it, and no material is known by name: numbers alone decide.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-failure-settings.h"
#include "lrg-substance-ask.h"

G_BEGIN_DECLS

/**
 * LrgLoadKind:
 * @LRG_LOAD_PROJECTILE: something small and fast
 * @LRG_LOAD_BLOW: something blunt: a hammer, a ball, a body
 * @LRG_LOAD_PRESSURE: a pressure that stays
 * @LRG_LOAD_BLAST: a pressure that is there at once and falls to nothing
 * @LRG_LOAD_HEAT: heat on the front
 * @LRG_LOAD_SQUEEZE: a force along the panel, on its edges
 *
 * Kinds of #LrgLoad.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_LOAD_PROJECTILE,
	LRG_LOAD_BLOW,
	LRG_LOAD_PRESSURE,
	LRG_LOAD_BLAST,
	LRG_LOAD_HEAT,
	LRG_LOAD_SQUEEZE
} LrgLoadKind;

LRG_AVAILABLE_IN_ALL
GType lrg_load_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LOAD_KIND (lrg_load_kind_get_type ())

/**
 * LrgLoadNose:
 * @LRG_LOAD_NOSE_FLAT: a punch
 * @LRG_LOAD_NOSE_ROUND: a ball, a pistol bullet
 * @LRG_LOAD_NOSE_POINTED: a cone or an ogive
 *
 * The front of a projectile.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_LOAD_NOSE_FLAT,
	LRG_LOAD_NOSE_ROUND,
	LRG_LOAD_NOSE_POINTED
} LrgLoadNose;

LRG_AVAILABLE_IN_ALL
GType lrg_load_nose_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LOAD_NOSE (lrg_load_nose_get_type ())

typedef struct _LrgLoad LrgLoad;

/**
 * LrgLoad:
 * @kind: what kind of load
 * @nose: its front, of a projectile or blow
 * @mass: kg
 * @diameter: m
 * @length: m; 0 for that of a cylinder of 10 g/cm3
 * @speed: m/s
 * @angle: from the normal of the panel, radians, 0 is straight on
 * @strength: Pa its own body begins to flow at; 0 for one that never does.  A
 *   jacketed lead core has some 1e8, a hardened steel core 2e9
 * @pressure: Pa above that behind, of a pressure or blast (its peak)
 * @duration: s, of a blast (until it is zero) or of heat
 * @flux: W/m2 of heat that goes in
 * @force: N for each metre of edge, of a squeeze
 * @seed: the same one gives the same cracks and pieces
 * @yaw: radians a projectile is turned by against its way: 0 nose first, a right angle
 *   across.  What is struck then meets more of it: more drag, less depth, a longer hole
 * @axis: (array fixed-size=3): where its nose points, in the frame of whoever is
 *   struck; all 0 when nobody knows, and holes stay round
 * @hollow: m across a hole in its nose, by which it opens in what is soft; 0 for none.
 *   Since 0.53, like all that follow
 * @core_mass: kg of something hard in it that goes on alone when the rest stays behind; 0
 *   for none.  As much as @mass: there is nothing else
 * @core_diameter: m
 * @core_length: m
 * @core_strength: Pa it bears when it is pressed
 * @core_hardness: Pa: on what is harder it breaks
 * @heat: J of what burns in it, once it hits something hard: an incendiary; 0 for none
 * @blast: J of what bursts in it then
 *
 * What comes at a thing.
 *
 * Since: 0.38
 */
struct _LrgLoad
{
	LrgLoadKind kind;
	LrgLoadNose nose;
	gdouble     mass;
	gdouble     diameter;
	gdouble     length;
	gdouble     speed;
	gdouble     angle;
	gdouble     strength;
	gdouble     pressure;
	gdouble     duration;
	gdouble     flux;
	gdouble     force;
	guint64     seed;
	gdouble     yaw;
	gdouble     axis[3];
	gdouble     hollow;
	gdouble     core_mass;
	gdouble     core_diameter;
	gdouble     core_length;
	gdouble     core_strength;
	gdouble     core_hardness;
	gdouble     heat;
	gdouble     blast;
};

LRG_AVAILABLE_IN_ALL
GType lrg_load_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LOAD (lrg_load_get_type ())

/**
 * lrg_load_copy:
 * @self: (nullable): an #LrgLoad
 *
 * Returns: (transfer full) (nullable): the same load, %NULL for %NULL
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgLoad * lrg_load_copy (const LrgLoad *self);

/**
 * lrg_load_free:
 * @self: (nullable) (transfer full): an #LrgLoad
 *
 * Frees it; %NULL does nothing.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_load_free (LrgLoad *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgLoad, lrg_load_free)

/**
 * lrg_load_init_projectile:
 * @self: (out caller-allocates): an #LrgLoad
 * @nose: its front
 * @mass: kg
 * @diameter: m
 * @speed: m/s
 * @strength: Pa its body flows at, 0 for one that does not
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_load_init_projectile (LrgLoad     *self,
                               LrgLoadNose  nose,
                               gdouble      mass,
                               gdouble      diameter,
                               gdouble      speed,
                               gdouble      strength);

/**
 * lrg_load_init:
 * @self: (out caller-allocates): an #LrgLoad
 * @kind: what kind
 *
 * All else is zero.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_load_init (LrgLoad     *self,
                    LrgLoadKind  kind);

/**
 * lrg_load_get_energy:
 * @self: an #LrgLoad
 *
 * Returns: J of motion, 0 for loads that do not move
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_load_get_energy (const LrgLoad *self);

/**
 * lrg_load_is_bare:
 * @self: an #LrgLoad
 *
 * Returns: whether it is a core that nothing is round any more
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_load_is_bare (const LrgLoad *self);

/**
 * LrgFailureWay:
 * @LRG_FAILURE_WAY_NOTHING: it holds, and springs back
 * @LRG_FAILURE_WAY_DENT: it stays bent
 * @LRG_FAILURE_WAY_HOLE: a hole, by pushing the material aside or a plug out
 * @LRG_FAILURE_WAY_CRACK: cracks, and it still hangs together
 * @LRG_FAILURE_WAY_SHATTER: it falls to pieces
 * @LRG_FAILURE_WAY_CRATER: pieces broke out of the front, perhaps of the back too
 * @LRG_FAILURE_WAY_SPLINTER: fibres broke and split along the grain
 * @LRG_FAILURE_WAY_TEAR: it was pulled apart
 * @LRG_FAILURE_WAY_BUCKLE: it gave way sideways
 * @LRG_FAILURE_WAY_MELT: it melted
 * @LRG_FAILURE_WAY_CHAR: it charred
 * @LRG_FAILURE_WAY_OTHER: a way of the game's own, see the name
 *
 * How a layer gave way.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_FAILURE_WAY_NOTHING,
	LRG_FAILURE_WAY_DENT,
	LRG_FAILURE_WAY_HOLE,
	LRG_FAILURE_WAY_CRACK,
	LRG_FAILURE_WAY_SHATTER,
	LRG_FAILURE_WAY_CRATER,
	LRG_FAILURE_WAY_SPLINTER,
	LRG_FAILURE_WAY_TEAR,
	LRG_FAILURE_WAY_BUCKLE,
	LRG_FAILURE_WAY_MELT,
	LRG_FAILURE_WAY_CHAR,
	LRG_FAILURE_WAY_OTHER
} LrgFailureWay;

LRG_AVAILABLE_IN_ALL
GType lrg_failure_way_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FAILURE_WAY (lrg_failure_way_get_type ())

typedef struct _LrgFailureLayer LrgFailureLayer;

/**
 * LrgFailureLayer:
 * @ask: (scope forever): who knows its numbers
 * @substance: (nullable): given to @ask
 * @thickness: m
 * @gap: m of air behind it, before the next one
 * @temperature: K
 * @wetness: kg of water by kg of dry material
 *
 * One layer of a panel.
 *
 * Since: 0.38
 */
struct _LrgFailureLayer
{
	LrgSubstanceAskFunc ask;
	gpointer            substance;
	gdouble             thickness;
	gdouble             gap;
	gdouble             temperature;
	gdouble             wetness;
};

typedef struct _LrgFailureCase LrgFailureCase;

/**
 * LrgFailureCase:
 * @layer: the layer it is about
 * @load: what comes at it, after the layers before
 * @width: m of the panel
 * @height: m of the panel
 * @held: its edges cannot turn or move; otherwise they lie on something
 * @backed: something solid is behind it: ground, a thick wall
 * @path: m through the layer along the flight
 * @index: which layer it is
 * @settings: (nullable): factors and constants; %NULL for the real ones
 *
 * What a way to fail is asked about.
 *
 * Since: 0.38
 */
struct _LrgFailureCase
{
	const LrgFailureLayer *layer;
	LrgLoad                load;
	gdouble                width;
	gdouble                height;
	gboolean               held;
	gboolean               backed;
	gdouble                path;
	guint                  index;
	LrgFailureSettings    *settings;
};

LRG_AVAILABLE_IN_ALL
GType lrg_failure_case_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FAILURE_CASE (lrg_failure_case_get_type ())

/**
 * lrg_failure_case_ask:
 * @self: an #LrgFailureCase
 * @property: a name: a common one, or one of the game's own
 * @rate: of loading, 1/s, 0 for slowly
 * @otherwise: when nobody knows it
 *
 * A number of the layer's material in the state the layer is in.  Strengths, hardness
 * and toughness come with the "strength" of the settings.
 *
 * Returns: the number
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_failure_case_ask (const LrgFailureCase *self,
                              const gchar          *property,
                              gdouble               rate,
                              gdouble               otherwise);

/**
 * lrg_failure_case_get_constant:
 * @self: an #LrgFailureCase
 * @name: a constant of the laws
 *
 * Returns: its value here, %NAN when there is none of that name
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_failure_case_get_constant (const LrgFailureCase *self,
                                       const gchar          *name);

/**
 * LRG_FAILURE_NAME_SIZE:
 *
 * Bytes of the name of a way to fail, with the zero.
 *
 * Since: 0.38
 */
#define LRG_FAILURE_NAME_SIZE (24)

typedef struct _LrgFailureMark LrgFailureMark;

/**
 * LrgFailureMark:
 * @name: (array fixed-size=24) (element-type gchar): which registered way it was
 * @way: what kind of thing that is
 * @cost: J it takes to get through or break it this way; of all ways that apply
 *   the one that takes least is what happens; where no way has enough energy, one
 *   that leaves a trace
 * @limit: m/s a projectile needs to get through, 0 for other loads
 * @through: there is a way through: a projectile came out, or it burst
 * @stuck: the projectile stays in it
 * @depth: m the projectile got into it, or that melted or charred
 * @radius: m of the hole in front, 0 without
 * @exit_radius: m of the hole behind
 * @open_radius: m of what one can look through; rubber closes again
 * @petals: tongues the edge of the hole is bent into
 * @dent_depth: m the panel stays bent along the load
 * @dent_radius: m from the middle where that ends
 * @crater_radius: m of what broke out in front
 * @crater_depth: m
 * @scab_radius: m of what broke out behind
 * @scab_depth: m
 * @cracks: radial cracks
 * @crack_length: m of each, from the middle
 * @rings: cracks round the middle
 * @split_length: m along the grain it is split or splintered behind
 * @split_width: m across it
 * @fragment_size: m, the typical piece when it shatters
 * @opening: m2 that burst open under pressure
 * @front_mass: kg that flew off the front
 * @front_speed: m/s of it, the root of the mean square
 * @back_mass: kg that flew off behind
 * @back_speed: m/s of it
 * @piece_size: m, a typical piece of those
 * @mass_out: kg left of the projectile
 * @speed_out: m/s it goes on with; of one that came back too
 * @turn: radians its way is turned by; more than a right angle: it came back
 * @diameter_out: m across it now
 * @length_out: m
 * @energy_in: J that came
 * @energy_layer: J that bending, breaking and heating the layer took
 * @energy_projectile: J that bending the projectile took
 * @energy_pieces: J of motion in what flew off
 * @energy_out: J of motion in the projectile afterwards
 * @push: N s the layer was pushed with along the flight
 * @bare: what is left of the projectile is its core, or that was all there was of it.
 *   Since 0.53
 * @broken: how much of the core broke, 0 to 1.  Since 0.53
 *
 * What a load did to a layer.  The energies after @energy_in add up to it.
 *
 * Since: 0.38
 */
struct _LrgFailureMark
{
	gchar         name[LRG_FAILURE_NAME_SIZE];
	LrgFailureWay way;
	gdouble       cost;
	gdouble       limit;
	gboolean      through;
	gboolean      stuck;
	gdouble       depth;
	gdouble       radius;
	gdouble       exit_radius;
	gdouble       open_radius;
	guint         petals;
	gdouble       dent_depth;
	gdouble       dent_radius;
	gdouble       crater_radius;
	gdouble       crater_depth;
	gdouble       scab_radius;
	gdouble       scab_depth;
	guint         cracks;
	gdouble       crack_length;
	guint         rings;
	gdouble       split_length;
	gdouble       split_width;
	gdouble       fragment_size;
	gdouble       opening;
	gdouble       front_mass;
	gdouble       front_speed;
	gdouble       back_mass;
	gdouble       back_speed;
	gdouble       piece_size;
	gdouble       mass_out;
	gdouble       speed_out;
	gdouble       turn;
	gdouble       diameter_out;
	gdouble       length_out;
	gdouble       energy_in;
	gdouble       energy_layer;
	gdouble       energy_projectile;
	gdouble       energy_pieces;
	gdouble       energy_out;
	gdouble       push;
	gboolean      bare;
	gdouble       broken;
};

LRG_AVAILABLE_IN_ALL
GType lrg_failure_mark_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FAILURE_MARK (lrg_failure_mark_get_type ())

/**
 * lrg_load_follow:
 * @self: a projectile that has met something
 * @mark: what came of it
 *
 * Makes it what goes on after that: slower, lighter, flatter, or only its core.  Its @angle,
 * @yaw and @nose stay; who knows more about them says so.
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
void lrg_load_follow (LrgLoad              *self,
                      const LrgFailureMark *mark);

/**
 * lrg_failure_mark_copy:
 * @self: (nullable): an #LrgFailureMark
 *
 * Returns: (transfer full) (nullable): the same mark, %NULL for %NULL
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgFailureMark * lrg_failure_mark_copy (const LrgFailureMark *self);

/**
 * lrg_failure_mark_free:
 * @self: (nullable) (transfer full): an #LrgFailureMark
 *
 * Frees it; %NULL does nothing.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_mark_free (LrgFailureMark *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgFailureMark, lrg_failure_mark_free)

/**
 * LrgFailureFunc:
 * @about: what is asked about
 * @mark: empty but for the projectile, which goes on as it came; to be filled
 * @user_data: the data given with it
 *
 * A way to fail.  It looks at numbers and says whether it can happen here, what it
 * would take (#LrgFailureMark.cost) and what it would leave.  It has to give the
 * same for the same case, and may be called from any thread.  What it says is put
 * right where it breaks the balance of energy.
 *
 * Returns: %FALSE when it does not apply
 *
 * Since: 0.38
 */
typedef gboolean (*LrgFailureFunc) (const LrgFailureCase *about,
                                    LrgFailureMark       *mark,
                                    gpointer              user_data);

/**
 * lrg_failure_register:
 * @name: a short name; that of one that is there replaces it
 * @func: (scope notified) (closure user_data) (destroy destroy): the way to fail
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 *
 * Adds a way to fail.  The built-in ones came in by this door too: "hole", "plug",
 * "splinter", "bone", "crater", "star", "soft", "fibre", "bend", "press", "blast", "heat",
 * "squeeze".
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_register (const gchar    *name,
                           LrgFailureFunc  func,
                           gpointer        user_data,
                           GDestroyNotify  destroy);

/**
 * lrg_failure_unregister:
 * @name: the name of a way to fail
 *
 * Takes it away; a built-in one that was replaced or removed comes back with
 * lrg_failure_restore().
 *
 * Returns: whether it was there
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_failure_unregister (const gchar *name);

/**
 * lrg_failure_restore:
 *
 * The built-in ways to fail and no others.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_restore (void);

/**
 * lrg_failure_list:
 *
 * Returns: (transfer full) (array zero-terminated=1): the names, in the order they
 *   are asked
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_failure_list (void);

/**
 * LrgFailurePanel:
 *
 * A panel or lump: layers one behind the other, how large and how held.
 *
 * Since: 0.38
 */
typedef struct _LrgFailurePanel LrgFailurePanel;

LRG_AVAILABLE_IN_ALL
GType lrg_failure_panel_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FAILURE_PANEL (lrg_failure_panel_get_type ())

/**
 * lrg_failure_panel_new:
 * @width: m
 * @height: m
 * @held: its edges cannot turn or move; otherwise they lie on something
 *
 * Returns: (transfer full): a panel without layers
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgFailurePanel * lrg_failure_panel_new (gdouble  width,
                                         gdouble  height,
                                         gboolean held);

/**
 * lrg_failure_panel_copy:
 * @self: (nullable): an #LrgFailurePanel
 *
 * The settings are shared with @self, and so is whatever its layers ask.
 *
 * Returns: (transfer full) (nullable): a panel of the same layers, %NULL for %NULL
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgFailurePanel * lrg_failure_panel_copy (const LrgFailurePanel *self);

/**
 * lrg_failure_panel_free:
 * @self: (nullable) (transfer full): an #LrgFailurePanel
 *
 * Frees it; %NULL does nothing.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_panel_free (LrgFailurePanel *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgFailurePanel, lrg_failure_panel_free)

/**
 * lrg_failure_panel_set_backed:
 * @self: an #LrgFailurePanel
 * @backed: something solid is right behind the last layer
 *
 * Nothing breaks out of the back of what lies on the ground.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_panel_set_backed (LrgFailurePanel *self,
                                   gboolean         backed);

/**
 * lrg_failure_panel_set_settings:
 * @self: an #LrgFailurePanel
 * @settings: (nullable): factors and constants; its switches say nothing here
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_panel_set_settings (LrgFailurePanel    *self,
                                     LrgFailureSettings *settings);

/**
 * lrg_failure_panel_add_layer:
 * @self: an #LrgFailurePanel
 * @ask: (scope forever): who knows its numbers; it has to outlive the panel
 * @substance: (nullable): given to @ask
 * @thickness: m
 * @gap: m of air behind it
 *
 * Adds a layer behind the others, dry and at 293.15 K.
 *
 * Returns: its index
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_failure_panel_add_layer (LrgFailurePanel     *self,
                                   LrgSubstanceAskFunc  ask,
                                   gpointer             substance,
                                   gdouble              thickness,
                                   gdouble              gap);

/**
 * lrg_failure_panel_set_state:
 * @self: an #LrgFailurePanel
 * @layer: an index
 * @thickness: m that are left of it
 * @temperature: K
 * @wetness: kg of water by kg of dry material
 *
 * What a layer has been through.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_panel_set_state (LrgFailurePanel *self,
                                  guint            layer,
                                  gdouble          thickness,
                                  gdouble          temperature,
                                  gdouble          wetness);

/**
 * lrg_failure_panel_get_n_layers:
 * @self: an #LrgFailurePanel
 *
 * Returns: how many layers it has
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_failure_panel_get_n_layers (const LrgFailurePanel *self);

/**
 * lrg_failure_panel_get_layer:
 * @self: an #LrgFailurePanel
 * @layer: an index
 *
 * Returns: (transfer none) (nullable): the layer
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const LrgFailureLayer * lrg_failure_panel_get_layer (const LrgFailurePanel *self,
                                                     guint                  layer);

/**
 * lrg_failure_panel_strike:
 * @self: an #LrgFailurePanel
 * @load: what comes at it
 *
 * What happens: one #LrgFailureMark for each layer the load got to, the first one
 * first.  Each layer gets what the ones before let through.  The panel does not
 * change; whoever keeps the marks decides what a second hit meets.
 *
 * Returns: (transfer full) (element-type LrgFailureMark): the marks
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GArray * lrg_failure_panel_strike (const LrgFailurePanel *self,
                                   const LrgLoad         *load);

/**
 * LrgFailurePieceKind:
 * @LRG_FAILURE_PIECE_CHIP: as long as wide
 * @LRG_FAILURE_PIECE_SPLINTER: long, along the grain
 * @LRG_FAILURE_PIECE_SHARD: flat, with sharp edges
 * @LRG_FAILURE_PIECE_PLUG: a disc that was punched out
 * @LRG_FAILURE_PIECE_DUST: all that is too small to be one of its own
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_FAILURE_PIECE_CHIP,
	LRG_FAILURE_PIECE_SPLINTER,
	LRG_FAILURE_PIECE_SHARD,
	LRG_FAILURE_PIECE_PLUG,
	LRG_FAILURE_PIECE_DUST
} LrgFailurePieceKind;

LRG_AVAILABLE_IN_ALL
GType lrg_failure_piece_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FAILURE_PIECE_KIND (lrg_failure_piece_kind_get_type ())

typedef struct _LrgFailurePiece LrgFailurePiece;

/**
 * LrgFailurePiece:
 * @kind: what it looks like
 * @mass: kg
 * @size: (array fixed-size=3): m, along the grain (or any way in the panel), across it, through the panel
 * @position: (array fixed-size=3): m from where it was hit: along the grain,
 *   across it, and into the panel
 * @velocity: (array fixed-size=3): m/s, the same axes
 *
 * Something that flew off.
 *
 * Since: 0.38
 */
struct _LrgFailurePiece
{
	LrgFailurePieceKind kind;
	gdouble             mass;
	gdouble             size[3];
	gdouble             position[3];
	gdouble             velocity[3];
};

LRG_AVAILABLE_IN_ALL
GType lrg_failure_piece_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FAILURE_PIECE (lrg_failure_piece_get_type ())

/**
 * lrg_failure_mark_make_pieces:
 * @self: an #LrgFailureMark
 * @layer: the layer it is on
 * @seed: the same one gives the same pieces
 * @most: how many at most; the rest of the mass is one of
 *   %LRG_FAILURE_PIECE_DUST on each side
 *
 * What flew off, piece by piece: many small ones and few large ones.  Their mass
 * is @front_mass and @back_mass of the mark, their energy @energy_pieces.
 *
 * Returns: (transfer full) (element-type LrgFailurePiece): the pieces
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GArray * lrg_failure_mark_make_pieces (const LrgFailureMark  *self,
                                       const LrgFailureLayer *layer,
                                       guint64                seed,
                                       guint                  most);

G_END_DECLS
