/* lrg-vehicle-damage.h - Dents, parts that come off and damage that changes handling
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * An LrgVehicleDamage is the damage model of one LrgVehicle. It is an
 * LrgDestructible, so an LrgDestructionWorld routes blasts, shots and
 * crashes to the vehicle like to a wall. It holds
 *
 *  - a body shell, an LrgDeformableMesh that dents where it is hit;
 *  - named parts (bumpers, hood, doors, roof, engine, fuel tank, one per
 *    wheel): boxes in the body frame with a health in joules. A part
 *    whose health runs out can come off as a debris body, disable the
 *    vehicle (the engine) or blow up (the fuel tank);
 *  - the handling the damage leaves: engine power, top speed, brakes,
 *    grip per wheel, steering range, a steering pull and drag, pushed
 *    into the vehicle and its wheels against remembered baselines, so a
 *    repair gives back exactly the vehicle of before.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-vehicle.h"
#include "../destruction/lrg-destruction-types.h"
#include "../destruction/lrg-destruction-material.h"
#include "../destruction/lrg-damage-event.h"
#include "../destruction/lrg-deformable-mesh.h"

G_BEGIN_DECLS

/**
 * LRG_VEHICLE_DAMAGE_MAX_WHEELS:
 *
 * The most wheels an #LrgVehicleHandling describes (and
 * lrg_vehicle_damage_add_default_parts() gives a part to).
 *
 * Since: 0.17
 */
#define LRG_VEHICLE_DAMAGE_MAX_WHEELS (8)

/**
 * LRG_VEHICLE_DAMAGE_MAX_PARTS:
 *
 * The most parts one #LrgVehicleDamage holds.
 *
 * Since: 0.17
 */
#define LRG_VEHICLE_DAMAGE_MAX_PARTS (64)

/**
 * LrgVehiclePartFlags:
 * @LRG_VEHICLE_PART_NONE: a part that only loses health (the roof)
 * @LRG_VEHICLE_PART_DETACHABLE: at 0 health the part leaves the vehicle
 *   (#LrgVehicleDamage::part-detached, a debris body when the world has
 *   a dynamics world)
 * @LRG_VEHICLE_PART_CRITICAL: at 0 health the vehicle is disabled (the
 *   engine)
 * @LRG_VEHICLE_PART_FUEL: at 0 health an explosion is queued, once (the
 *   fuel tank)
 * @LRG_VEHICLE_PART_WHEEL: the part is the wheel whose index is given to
 *   lrg_vehicle_damage_add_part(); its health drives that wheel's grip
 *
 * What a part does besides losing health.
 *
 * Since: 0.17
 */
typedef enum /*< flags >*/
{
	LRG_VEHICLE_PART_NONE       = 0,
	LRG_VEHICLE_PART_DETACHABLE = 1 << 0,
	LRG_VEHICLE_PART_CRITICAL   = 1 << 1,
	LRG_VEHICLE_PART_FUEL       = 1 << 2,
	LRG_VEHICLE_PART_WHEEL      = 1 << 3
} LrgVehiclePartFlags;

/**
 * LrgVehicleHandling:
 * @engine_power: factor on the vehicle's acceleration (1 = undamaged, 0 =
 *   a dead engine)
 * @top_speed: factor on the maximum speed (never below 0.3: a dead
 *   vehicle still rolls)
 * @brake: factor on the braking deceleration
 * @steering_range: factor on the maximum steering angle
 * @steering_pull: an offset added to the steering input (-1 .. 1), with
 *   the sign of lrg_vehicle_set_steering(): negative pulls towards the
 *   vehicle's -X side, which #LrgVehicle calls left (the side of wheels
 *   with a negative X offset), positive towards +X
 * @drag: extra drag from missing panels as a fraction (0 = none); the
 *   maximum speed is divided by 1 + @drag
 * @n_wheels: how many entries of @wheel_grip are set
 * @wheel_grip: factor on each wheel's friction, by wheel index (1 for a
 *   wheel without a part)
 *
 * What the damage leaves of a vehicle's handling: plain multipliers and
 * offsets derived only from the parts' health
 * (lrg_vehicle_damage_get_handling()). A plain boxed struct.
 *
 * Since: 0.17
 */
typedef struct
{
	gdouble engine_power;
	gdouble top_speed;
	gdouble brake;
	gdouble steering_range;
	gdouble steering_pull;
	gdouble drag;
	guint   n_wheels;
	gdouble wheel_grip[LRG_VEHICLE_DAMAGE_MAX_WHEELS];
} LrgVehicleHandling;

#define LRG_TYPE_VEHICLE_HANDLING (lrg_vehicle_handling_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_vehicle_handling_get_type (void) G_GNUC_CONST;

/**
 * lrg_vehicle_handling_copy:
 * @self: a handling
 *
 * Returns: (transfer full): a copy; free with lrg_vehicle_handling_free()
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleHandling *
lrg_vehicle_handling_copy (const LrgVehicleHandling *self);

/**
 * lrg_vehicle_handling_free:
 * @self: (nullable): a handling
 *
 * Frees a copy.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_vehicle_handling_free (LrgVehicleHandling *self);

#define LRG_TYPE_VEHICLE_DAMAGE (lrg_vehicle_damage_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVehicleDamage, lrg_vehicle_damage, LRG, VEHICLE_DAMAGE, GObject)

/* ==========================================================================
 * Construction
 * ========================================================================== */

/**
 * lrg_vehicle_damage_new:
 * @id: a stable id, unique within the #LrgDestructionWorld
 * @vehicle: the vehicle this damage model belongs to
 * @body: (nullable): the body shell, in the body frame (see
 *   lrg_vehicle_damage_set_body_offset()), or %NULL for a vehicle with
 *   parts only. Do not add @body to a destruction world yourself: the
 *   damage model feeds it
 * @material: (nullable): the material of the parts (default: the "metal"
 *   preset)
 *
 * Creates the damage model of @vehicle with the game's own shell mesh.
 * It starts without parts: call lrg_vehicle_damage_add_default_parts()
 * or lrg_vehicle_damage_add_part().
 *
 * Returns: (transfer full): a new #LrgVehicleDamage
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleDamage *
lrg_vehicle_damage_new (const gchar            *id,
                        LrgVehicle             *vehicle,
                        LrgDeformableMesh      *body,
                        LrgDestructionMaterial *material);

/**
 * lrg_vehicle_damage_new_box_body:
 * @id: a stable id, unique within the #LrgDestructionWorld
 * @vehicle: the vehicle this damage model belongs to
 * @material: (nullable): the material of shell and parts (default: the
 *   "metal" preset)
 * @half_extents: (array fixed-size=3) (nullable): half the shell's
 *   width (X), height (Y) and length (Z) in metres, or %NULL to derive
 *   them from the vehicle's wheels (the track and wheelbase plus an
 *   overhang; 0.9 x 0.55 x 2.0 for a vehicle without wheels)
 * @subdivisions: quads along each edge of each face (1 .. 64; 12 dents
 *   smoothly)
 * @error: (nullable): return location for an error
 *
 * For games without art: builds a subdivided box shell that dents like
 * sheet metal on its frame (an effective 6 mm plate; it never tears),
 * stands its bottom at the vehicle's position
 * (body offset 0, half height, 0) and adds the default parts.
 *
 * Returns: (transfer full) (nullable): a new #LrgVehicleDamage, or %NULL
 *   with %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleDamage *
lrg_vehicle_damage_new_box_body (const gchar             *id,
                                 LrgVehicle              *vehicle,
                                 LrgDestructionMaterial  *material,
                                 const gfloat            *half_extents,
                                 guint                    subdivisions,
                                 GError                 **error);

/**
 * lrg_vehicle_damage_get_vehicle:
 * @self: an #LrgVehicleDamage
 *
 * Returns: (transfer none): the vehicle
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgVehicle *
lrg_vehicle_damage_get_vehicle (LrgVehicleDamage *self);

/**
 * lrg_vehicle_damage_get_body:
 * @self: an #LrgVehicleDamage
 *
 * The dented shell, for drawing (lrg_deformable_mesh_draw(), or its
 * positions, normals and indices). The shell is one mesh: it has no way
 * to hide the region of a part that came off, so a game that wants a
 * hole there draws the shell from the arrays and skips the triangles
 * inside the boxes of detached parts (lrg_vehicle_damage_get_part_box(),
 * as `examples/vehicle-damage.c` does).
 *
 * Returns: (transfer none) (nullable): the shell, or %NULL without one
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgDeformableMesh *
lrg_vehicle_damage_get_body (LrgVehicleDamage *self);

/**
 * lrg_vehicle_damage_set_body_offset:
 * @self: an #LrgVehicleDamage
 * @offset: (array fixed-size=3): where the body frame's origin sits in
 *   the vehicle's frame (Y up, Z forward, origin at
 *   lrg_vehicle_get_position()), in metres
 *
 * The body frame is the frame of the shell mesh and of every part box.
 * Its X axis follows #LrgVehicle: wheel 0 of
 * lrg_vehicle_setup_standard_wheels(), which that function calls front
 * left, is at -X, and `left_door` is the door at -X. (Drawn in a
 * right-handed world with Y up and +Z forward, -X is on the driver's
 * right: the names are the vehicle's, not the renderer's.)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_vehicle_damage_set_body_offset (LrgVehicleDamage *self,
                                    const gfloat     *offset);

/**
 * lrg_vehicle_damage_get_body_offset:
 * @self: an #LrgVehicleDamage
 * @offset: (out caller-allocates) (array fixed-size=3): the body
 *   frame's origin in the vehicle's frame
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_vehicle_damage_get_body_offset (LrgVehicleDamage *self,
                                    gfloat           *offset);

/**
 * lrg_vehicle_damage_sync_pose:
 * @self: an #LrgVehicleDamage
 *
 * Reads the vehicle's position and rotation and moves the shell (and so
 * the bounds a destruction world finds the vehicle by) there. Damage
 * always reads the pose itself; call this once per fixed step after
 * lrg_vehicle_update() so that the world's spatial index and the drawn
 * shell follow the vehicle.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_vehicle_damage_sync_pose (LrgVehicleDamage *self);

/**
 * lrg_vehicle_damage_get_transform:
 * @self: an #LrgVehicleDamage
 * @matrix: (out caller-allocates) (array fixed-size=16): the rigid
 *   body-frame-to-world matrix, column-major, from the vehicle's pose
 *   now
 *
 * The rotation is yaw about Y, then pitch about X, then roll about Z
 * (lrg_vehicle_get_rotation()), so forward (+Z) points along
 * lrg_vehicle_get_forward_vector().
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_vehicle_damage_get_transform (LrgVehicleDamage *self,
                                  gfloat           *matrix);

/* ==========================================================================
 * Parts
 * ========================================================================== */

/**
 * lrg_vehicle_damage_add_part:
 * @self: an #LrgVehicleDamage
 * @name: the part's name, unique within @self
 * @min: (array fixed-size=3): the part's box minimum in the body frame
 * @max: (array fixed-size=3): the box maximum (each component above
 *   @min's)
 * @health: the effective damage in J the part takes before it fails
 *   (> 0)
 * @flags: what happens when it fails
 * @wheel_index: for %LRG_VEHICLE_PART_WHEEL, the index of the vehicle's
 *   wheel (below %LRG_VEHICLE_DAMAGE_MAX_WHEELS); ignored otherwise
 * @error: (nullable): return location for an error
 *
 * Adds a damage zone. The energy of an event that reaches the box
 * (at the box's point nearest the event), after the material's
 * multiplier and hardness, lowers the part's health. Parts are
 * configuration, not state: add them all before the first damage and
 * before a state is saved.
 *
 * Returns: the part's index, or -1 with
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT (bad box, health or wheel
 *   index, too many parts) or %LRG_DESTRUCTION_ERROR_DUPLICATE
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gint
lrg_vehicle_damage_add_part (LrgVehicleDamage     *self,
                             const gchar          *name,
                             const gdouble        *min,
                             const gdouble        *max,
                             gdouble               health,
                             LrgVehiclePartFlags   flags,
                             guint                 wheel_index,
                             GError              **error);

/**
 * lrg_vehicle_damage_add_default_parts:
 * @self: an #LrgVehicleDamage
 *
 * Adds the usual zones, laid out in the shell's bounding box (a 1.8 x
 * 1.1 x 4 m box without a shell): `front_bumper`, `rear_bumper`, `hood`,
 * `left_door`, `right_door` (detachable), `roof`, `engine` (critical),
 * `fuel_tank` (fuel) and `wheel_0` .. one per wheel of the vehicle
 * (detachable wheels, boxed round the wheel's offset). Names already
 * taken are skipped.
 *
 * Returns: the number of parts added
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_vehicle_damage_add_default_parts (LrgVehicleDamage *self);

/**
 * lrg_vehicle_damage_get_n_parts:
 * @self: an #LrgVehicleDamage
 *
 * Returns: the number of parts
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_vehicle_damage_get_n_parts (LrgVehicleDamage *self);

/**
 * lrg_vehicle_damage_get_part_name:
 * @self: an #LrgVehicleDamage
 * @index: a part index
 *
 * Returns: (transfer none) (nullable): the name, or %NULL past the end
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_vehicle_damage_get_part_name (LrgVehicleDamage *self,
                                  guint             index);

/**
 * lrg_vehicle_damage_find_part:
 * @self: an #LrgVehicleDamage
 * @name: a part name
 *
 * Returns: the part's index, or -1
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gint
lrg_vehicle_damage_find_part (LrgVehicleDamage *self,
                              const gchar      *name);

/**
 * lrg_vehicle_damage_get_part_health:
 * @self: an #LrgVehicleDamage
 * @name: a part name
 *
 * Returns: the health left in J (0 for a failed part), or -1 for an
 *   unknown name
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_vehicle_damage_get_part_health (LrgVehicleDamage *self,
                                    const gchar      *name);

/**
 * lrg_vehicle_damage_get_part_max_health:
 * @self: an #LrgVehicleDamage
 * @name: a part name
 *
 * Returns: the health of the undamaged part in J, or -1 for an unknown
 *   name
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_vehicle_damage_get_part_max_health (LrgVehicleDamage *self,
                                        const gchar      *name);

/**
 * lrg_vehicle_damage_get_part_fraction:
 * @self: an #LrgVehicleDamage
 * @index: a part index
 *
 * Returns: health / maximum health (0 .. 1), or -1 past the end
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_vehicle_damage_get_part_fraction (LrgVehicleDamage *self,
                                      guint             index);

/**
 * lrg_vehicle_damage_get_part_flags:
 * @self: an #LrgVehicleDamage
 * @index: a part index
 *
 * Returns: the part's flags (%LRG_VEHICLE_PART_NONE past the end)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgVehiclePartFlags
lrg_vehicle_damage_get_part_flags (LrgVehicleDamage *self,
                                   guint             index);

/**
 * lrg_vehicle_damage_get_part_box:
 * @self: an #LrgVehicleDamage
 * @index: a part index
 * @min: (out caller-allocates) (array fixed-size=3): the box minimum in
 *   the body frame
 * @max: (out caller-allocates) (array fixed-size=3): the box maximum
 *
 * Returns: %TRUE for a part, %FALSE past the end (@min and @max zeroed)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_vehicle_damage_get_part_box (LrgVehicleDamage *self,
                                 guint             index,
                                 gdouble          *min,
                                 gdouble          *max);

/**
 * lrg_vehicle_damage_get_part_transform:
 * @self: an #LrgVehicleDamage
 * @index: a part index
 * @matrix: (out caller-allocates) (array fixed-size=16): the rigid
 *   matrix that takes a box centred on the origin to the part's place
 *   in the world, column-major
 * @half_extents: (out caller-allocates) (array fixed-size=3): half the
 *   box's size
 *
 * Where a part is now: once detached, where its debris body lies (while
 * that body lives); otherwise its place on the vehicle, at the
 * vehicle's pose now. A game without a dynamics world reads this in
 * #LrgVehicleDamage::part-detached to spawn its own loose part.
 *
 * Returns: %TRUE for a part, %FALSE past the end
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_vehicle_damage_get_part_transform (LrgVehicleDamage *self,
                                       guint             index,
                                       gfloat           *matrix,
                                       gfloat           *half_extents);

/**
 * lrg_vehicle_damage_is_part_detached:
 * @self: an #LrgVehicleDamage
 * @index: a part index
 *
 * Returns: %TRUE once a detachable part left the vehicle
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_vehicle_damage_is_part_detached (LrgVehicleDamage *self,
                                     guint             index);

/**
 * lrg_vehicle_damage_damage_part:
 * @self: an #LrgVehicleDamage
 * @name: a part name
 * @amount: effective damage in J (> 0), taken as is: no material
 *   multiplier, no falloff
 *
 * Damages one part directly (a scripted failure, a wear model, a
 * cheat). Everything a failing part does happens: it detaches, disables
 * the vehicle or queues the fuel explosion.
 *
 * Returns: %TRUE when the part exists and lost health
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_vehicle_damage_damage_part (LrgVehicleDamage *self,
                                const gchar      *name,
                                gdouble           amount);

/**
 * lrg_vehicle_damage_get_total_integrity:
 * @self: an #LrgVehicleDamage
 *
 * Returns: the summed health of every part over the summed maximum
 *   (1 = undamaged, 0 = every part failed; 1 without parts)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_vehicle_damage_get_total_integrity (LrgVehicleDamage *self);

/**
 * lrg_vehicle_damage_is_disabled:
 * @self: an #LrgVehicleDamage
 *
 * Returns: %TRUE when a critical part (the engine) has no health left
 *   or the shell tore apart
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_vehicle_damage_is_disabled (LrgVehicleDamage *self);

/**
 * lrg_vehicle_damage_is_fuel_exploded:
 * @self: an #LrgVehicleDamage
 *
 * Returns: %TRUE once the fuel tank blew up (until a repair)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_vehicle_damage_is_fuel_exploded (LrgVehicleDamage *self);

/* ==========================================================================
 * Handling
 * ========================================================================== */

/**
 * lrg_vehicle_damage_get_handling:
 * @self: an #LrgVehicleDamage
 * @out: (out caller-allocates): the handling the parts' health leaves
 *
 * A pure function of the parts' health and detached flags: no clock, no
 * history. Every factor is exactly 1 (pull and drag exactly 0) for an
 * undamaged vehicle.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_vehicle_damage_get_handling (LrgVehicleDamage   *self,
                                 LrgVehicleHandling *out);

/**
 * lrg_vehicle_damage_capture_baseline:
 * @self: an #LrgVehicleDamage
 *
 * Remembers the vehicle's acceleration, maximum speed, braking and
 * maximum steering angle and each wheel's friction as the undamaged
 * values lrg_vehicle_damage_apply_handling() scales. Called by the
 * first apply; call it again after changing those values yourself (an
 * upgrade, a new tyre), while the vehicle is undamaged or after
 * lrg_vehicle_damage_reset_handling().
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_vehicle_damage_capture_baseline (LrgVehicleDamage *self);

/**
 * lrg_vehicle_damage_apply_handling:
 * @self: an #LrgVehicleDamage
 *
 * Pushes lrg_vehicle_damage_get_handling() into the vehicle through its
 * public setters: acceleration x engine power, maximum speed x top
 * speed / (1 + drag), braking x brake, maximum steering angle x
 * steering range and each wheel's friction x its grip. Every value is
 * the remembered baseline times the factor, never the current value
 * times it, so calling this any number of times gives the same vehicle
 * and a repaired one has exactly its old values. The steering pull has
 * no setter to go to: steer through lrg_vehicle_damage_set_steering().
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_vehicle_damage_apply_handling (LrgVehicleDamage *self);

/**
 * lrg_vehicle_damage_reset_handling:
 * @self: an #LrgVehicleDamage
 *
 * Writes the remembered baselines back into the vehicle and its wheels
 * (whatever the damage) and forgets them. Does nothing before the first
 * apply or capture.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_vehicle_damage_reset_handling (LrgVehicleDamage *self);

/**
 * lrg_vehicle_damage_set_steering:
 * @self: an #LrgVehicleDamage
 * @steering: the driver's steering input (-1 .. 1)
 *
 * lrg_vehicle_set_steering() with the damage's steering pull added
 * (clamped to -1 .. 1): a car that lost a wheel turns towards it with
 * the steering held straight.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_vehicle_damage_set_steering (LrgVehicleDamage *self,
                                 gdouble           steering);

/* ==========================================================================
 * Collisions and repair
 * ========================================================================== */

/**
 * lrg_vehicle_damage_report_collision:
 * @self: an #LrgVehicleDamage
 * @world_point: (array fixed-size=3): where the vehicle was hit
 * @world_normal: (array fixed-size=3): the direction the blow pushes,
 *   from the other object into the vehicle (any length; a zero vector
 *   aims at the vehicle's centre)
 * @relative_speed: the closing speed in m/s
 * @other_mass: the other object's mass in kg; 0 or less for something
 *   that does not move (a wall)
 *
 * Turns a crash into an impact event: momentum = reduced mass x speed
 * (m M / (m + M); the vehicle's own mass against a wall), energy =
 * half of momentum x speed, reach #LrgVehicleDamage:impact-radius. In a
 * destruction world the event is queued (it is delivered at the next
 * lrg_destruction_world_step() and also reaches whatever else stands
 * there); outside one it is applied at once. Crashes slower than
 * #LrgVehicleDamage:min-collision-speed are ignored. The game detects
 * the crash (the arcade #LrgVehicle has no collision detection of its
 * own) and calls this once per crash: when two vehicles of one world
 * crash, report it on one of them only. The world hands the event to
 * both (they both stand within its reach), each takes the energy at its
 * own nearest point, and a shell always dents inwards whichever way the
 * event points.
 *
 * Returns: %TRUE when an event was queued or applied
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_vehicle_damage_report_collision (LrgVehicleDamage *self,
                                     const gdouble    *world_point,
                                     const gdouble    *world_normal,
                                     gdouble           relative_speed,
                                     gdouble           other_mass);

/**
 * lrg_vehicle_damage_repair_part:
 * @self: an #LrgVehicleDamage
 * @name: a part name
 *
 * Gives one part its full health back and puts it back on the vehicle
 * (its debris piece is removed). Repairing the fuel tank re-arms its
 * explosion. The shell keeps its dents.
 *
 * Returns: %TRUE when the part exists
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_vehicle_damage_repair_part (LrgVehicleDamage *self,
                                const gchar      *name);

/**
 * lrg_vehicle_damage_repair_all:
 * @self: an #LrgVehicleDamage
 *
 * Repairs every part, straightens the shell and, when handling was
 * applied before, applies it again (which now writes the exact
 * baselines). The same as lrg_destructible_restore() plus the handling.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_vehicle_damage_repair_all (LrgVehicleDamage *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgVehicleHandling, lrg_vehicle_handling_free)

G_END_DECLS
