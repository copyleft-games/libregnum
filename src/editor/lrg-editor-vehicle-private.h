/* lrg-editor-vehicle-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Vehicles in the editor, without any window: what the Vehicle panel, the inspector,
 * the Create menu and the vehicle.* methods share.  Everything that changes the level
 * is one undo step.
 */

#pragma once

#include "lrg-editor.h"
#include "lrg-editor-air-private.h"
#include "../automotive/lrg-motor-vehicle-component.h"
#include "../automotive/lrg-motor-vehicle-def.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

/* ----- Things to add ----- */

typedef struct
{
	gchar *id;                   /* "vehicle-hatchback", "surface-ice"; NULL between groups */
	gchar *label;
	gchar *what;                 /* a few words */
	gchar *prefab;               /* of a car that comes as one; NULL for the others */
} EditorVehicleItem;

/* The cars of the vehicle folders as they are now, an empty chassis and the surfaces.
 * Returns: (transfer full) (element-type EditorVehicleItem) */
G_GNUC_INTERNAL GPtrArray * editor_vehicle_items    (void);
G_GNUC_INTERNAL gboolean    editor_vehicle_has_item (const gchar *id);
/* Adds one.  The meshes of a car are looked for in the project, so the first of a kind
 * brings its folders along into @project_dir/vehicles; nothing there is overwritten. */
G_GNUC_INTERNAL LrgNode *   editor_vehicle_create   (LrgEditor    *editor,
                                                     const gchar  *project_dir,
                                                     const gchar  *id,
                                                     const gfloat *at,
                                                     LrgNode      *parent,
                                                     GError      **error);

/* Whether a component belongs to vehicles. */
G_GNUC_INTERNAL gboolean                editor_vehicle_is_type (const gchar *type);
G_GNUC_INTERNAL const EditorAirField *  editor_vehicle_field   (const gchar *type,
                                                                const gchar *property);
G_GNUC_INTERNAL const EditorAirPreset * editor_vehicle_presets (const gchar *type,
                                                                guint       *out_n);
/* The names that `vehicle-path` can have without being a file: (transfer full) */
G_GNUC_INTERNAL gchar **                editor_vehicle_names   (void);
/* The names that `aids` can list, NULL at the end. */
G_GNUC_INTERNAL const gchar * const *   editor_vehicle_aids    (void);

/* ----- One vehicle ----- */

/* The turns a minute that a curve of @spec goes from and to: from idling, or from standing
 * for an electric one, to where it is cut. */
G_GNUC_INTERNAL void editor_vehicle_revs (const LrgMotorVehicleSpec *spec,
                                          gdouble                   *low,
                                          gdouble                   *high);

/* The most N m at @rpm of all that drives @spec; @motor (nullable) is the part of its
 * electric motor, 0 without one. */
G_GNUC_INTERNAL gdouble editor_vehicle_torque (const LrgMotorVehicleSpec *spec,
                                               gdouble                    rpm,
                                               gdouble                   *motor);

/* @node, or the nearest above it, with a motor-vehicle3d; NULL for none. */
G_GNUC_INTERNAL LrgNode *   editor_vehicle_of        (LrgNode *node);
/* All nodes of the level with one: (transfer container) */
G_GNUC_INTERNAL GPtrArray * editor_vehicle_in_level  (LrgEditor *editor);
G_GNUC_INTERNAL LrgComponentDesc * editor_vehicle_desc (LrgNode *node,
                                                        guint   *out_index);
/* What the vehicle's file says; @out_file: nullable, the file it is. */
G_GNUC_INTERNAL LrgMotorVehicleDef * editor_vehicle_load (LrgEditor    *editor,
                                                          const gchar  *project_dir,
                                                          LrgNode      *node,
                                                          gchar       **out_file,
                                                          GError      **error);
/* "front-left", or "2-left" for an axle between the first and the last. */
G_GNUC_INTERNAL gchar *     editor_vehicle_wheel_name (guint axle,
                                                       guint n_axles,
                                                       guint side);
/* "the front wheels" and so on. */
G_GNUC_INTERNAL const gchar * editor_vehicle_layout  (const LrgMotorVehicleSpec *spec);
/* m of its hubs over the origin of the vehicle, and the radius of its tires */
G_GNUC_INTERNAL gdouble     editor_vehicle_hub_height (const LrgMotorAxleSpec *axle,
                                                       gdouble                *out_radius);

/* ----- What is simulated ----- */

/* Whether a system is on for the vehicle as the game will have it, and who says so: "the
 * vehicle", "its preset", "a thing above it", "the level", "the project", or "" when
 * nobody says anything, which is off.  @out_own: nullable, what the vehicle says itself. */
G_GNUC_INTERNAL gboolean    editor_vehicle_decide     (LrgEditor           *editor,
                                                       const gchar         *project_dir,
                                                       LrgNode             *node,
                                                       const gchar         *system,
                                                       const gchar        **out_who,
                                                       LrgSubstanceSwitch  *out_own);
/* Writes it into the vehicle's own material-parts3d.  UNSAID takes it out again. */
G_GNUC_INTERNAL gboolean    editor_vehicle_set_system (LrgEditor           *editor,
                                                       const gchar         *project_dir,
                                                       LrgNode             *node,
                                                       const gchar         *system,
                                                       LrgSubstanceSwitch   state,
                                                       GError             **error);
G_GNUC_INTERNAL gboolean    editor_vehicle_set_preset (LrgEditor           *editor,
                                                       LrgNode             *node,
                                                       LrgVehiclePreset     preset);
G_GNUC_INTERNAL LrgVehiclePreset editor_vehicle_get_preset (LrgNode *node);

/* ----- What will not work ----- */

typedef enum
{
	EDITOR_VEHICLE_INFO,
	EDITOR_VEHICLE_WARNING,
	EDITOR_VEHICLE_ERROR
} EditorVehicleWeight;

typedef struct
{
	EditorVehicleWeight weight;
	const gchar        *kind;
	gchar              *text;
	gchar               guid[64];
} EditorVehicleFinding;

/* The worst first.  @node: nullable, then all vehicles of the level.
 * Returns: (transfer full) (element-type EditorVehicleFinding) */
G_GNUC_INTERNAL GArray *    editor_vehicle_check      (LrgEditor   *editor,
                                                       const gchar *project_dir,
                                                       LrgNode     *node);

/* Adds one; @node: nullable. */
G_GNUC_INTERNAL void        editor_vehicle_find_fault (GArray              *out,
                                                       EditorVehicleWeight  weight,
                                                       const gchar         *kind,
                                                       LrgNode             *node,
                                                       const gchar         *format,
                                                       ...) G_GNUC_PRINTF (5, 6);

/* ----- lrg-editor-towing.c: tow-line3d, vehicle-winch3d, tow-anchor3d, coupling3d ----- */

G_GNUC_INTERNAL gboolean                editor_towing_is_type (const gchar *type);
/* their four names, NULL at the end */
G_GNUC_INTERNAL const gchar * const *   editor_towing_types   (void);

typedef struct
{
	const gchar *id;             /* "towing-winch" */
	const gchar *label;
	const gchar *name;           /* of the node; NULL: it is no node of its own */
	const gchar *what;
	const gchar *parts;          /* as editor_air_make_node() takes it */
} EditorTowingItem;

G_GNUC_INTERNAL const EditorTowingItem * editor_towing_items (guint *out_n);
/* An anchor is put at @at.  A rope, winch or coupling goes on @parent, or the active node of
 * the selection when that is NULL, and leads to what else is selected.
 * Returns: (transfer none): the new node; for a coupling the vehicle that has it now */
G_GNUC_INTERNAL LrgNode *               editor_towing_create  (LrgEditor    *editor,
                                                               const gchar  *project_dir,
                                                               const gchar  *id,
                                                               const gfloat *at,
                                                               LrgNode      *parent,
                                                               GError      **error);
G_GNUC_INTERNAL const EditorAirField *  editor_towing_field   (const gchar *type,
                                                               const gchar *property);
G_GNUC_INTERNAL const EditorAirPreset * editor_towing_presets (const gchar *type,
                                                               guint       *out_n);
/* a line for each of them in the level, and a ring for an anchor */
G_GNUC_INTERNAL void                    editor_towing_draw    (LrgEditor    *editor,
                                                               LrgDebugDraw *draw);
/* adds to @out what will not work of those on @below and under it */
G_GNUC_INTERNAL void                    editor_towing_check   (LrgEditor    *editor,
                                                               const gchar  *project_dir,
                                                               LrgNode      *below,
                                                               GArray       *out);

/* ----- lrg-editor-drivers.c: drive-line3d, motor-driver3d, machine-operator3d ----- */

G_GNUC_INTERNAL gboolean                editor_drivers_is_type   (const gchar *type);
G_GNUC_INTERNAL const EditorAirField *  editor_drivers_field     (const gchar *type,
                                                                  const gchar *property);
G_GNUC_INTERNAL const EditorAirPreset * editor_drivers_presets   (const gchar *type,
                                                                  guint       *out_n);
/* each line with its edges, and where the machines work */
G_GNUC_INTERNAL void                    editor_drivers_draw      (LrgEditor    *editor,
                                                                  LrgDebugDraw *draw);
/* adds to @out what will not work of those on @below and under it */
G_GNUC_INTERNAL void                    editor_drivers_check     (LrgNode      *below,
                                                                  GArray       *out);
/* a line through four nodes that can be moved; (transfer full) */
G_GNUC_INTERNAL LrgNode *               editor_drivers_make_line (void);

/* ----- While it plays ----- */

/* The vehicle of a node in a world that plays; NULL for none. */
G_GNUC_INTERNAL LrgMotorVehicleComponent * editor_vehicle_playing (LrgWorld3D  *world,
                                                                   const gchar *guid);

G_END_DECLS
